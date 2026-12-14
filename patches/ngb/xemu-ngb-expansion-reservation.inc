/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef NGB_RESERVATION_TEST
#include "qemu/osdep.h"
#include "cpu.h"
#include "hw/boards.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "exec/cpu-common.h"
#include "target/i386/tcg/helper-tcg.h"
#include "qemu/bswap.h"
#endif
#include "xemu-ngb-expansion-reservation.h"

/* No guest code or allocator bookkeeping is fabricated. A real kernel call
 * owns the pages. The bounded host context is NOT serializable while in flight. */
enum { NGB_UNTRIED, NGB_ALLOCATING, NGB_RESTORED, NGB_FAILED };
static struct {
    bool enabled, required;
    uint32_t actual_ram_bytes;
    unsigned state;
    uint32_t physical;
    uint32_t stack, cr3, flags, fp_hflags;
    target_ulong regs[CPU_NB_REGS];
    uint8_t stack_bytes[24];
    uint64_t stack_phys[2];
    /* This contiguous CPU block contains only FP/vector state and its softfloat
     * bookkeeping, not CRs, segments, interrupt state or kernel TLS. */
    uint8_t fp[offsetof(CPUX86State, opmask_regs) -
               offsetof(CPUX86State, fpstt)];
} ngb_reservation;
static NgbExpansionPublisher ngb_on_reserved;

static struct { uint32_t page[64]; unsigned n; bool overflow, collect; } ngb_protected;
static void ngb_protect_page(uint32_t pa)
{
    if (!ngb_protected.collect) return;
    pa &= ~4095u;
    for (unsigned i=0;i<ngb_protected.n;i++) if (ngb_protected.page[i]==pa) return;
    if (ngb_protected.n==64) { ngb_protected.overflow=true; return; }
    ngb_protected.page[ngb_protected.n++]=pa;
}
static bool ngb_protected_page(uint32_t pa)
{
    for (unsigned i=0;i<ngb_protected.n;i++)
        if (ngb_protected.page[i]==(pa&~4095u)) return true;
    return ngb_protected.overflow;
}

static bool ngb_physical_ram(uint32_t pa,size_t n)
{
    if (pa >= 0x08000000 || n > 0x08000000u - pa) return false;
    MemoryRegionSection s = memory_region_find(get_system_memory(), pa, n);
    bool ok = s.mr && memory_region_is_ram(s.mr) &&
              !memory_region_is_rom(s.mr) && !memory_region_is_ram_device(s.mr) &&
              int128_get64(s.size) >= n;
    if (s.mr) memory_region_unref(s.mr);
    return ok;
}
static bool ngb_physical_read(uint32_t pa, void *out, size_t n)
{
    return ngb_physical_ram(pa,n) && address_space_read(&address_space_memory, pa,
                    MEMTXATTRS_UNSPECIFIED, out, n) == MEMTX_OK;
}

/* Xbox non-PAE page tables. Require RW at BOTH levels even for CPL0: debug
 * translation/writes alone do not establish guest write permission. */
static bool ngb_translate(CPUX86State *e, uint32_t va, bool write, uint32_t *pa)
{
    uint8_t b[4];
    ngb_protect_page(e->cr[3] & ~4095u);
    if (!(e->cr[0] & CR0_PG_MASK) || (e->cr[4] & CR4_PAE_MASK) ||
        !ngb_physical_read((e->cr[3] & ~4095u) + (va >> 22) * 4, b, 4)) return false;
    uint32_t pde = ldl_le_p(b), pte;
    if (!(pde & 1) || (write && !(pde & 2))) return false;
    if (pde & 128) {
        if (!(e->cr[4] & CR4_PSE_MASK)) return false;
        if (pde & 0x003fe000u) return false; /* no unmodelled PSE36 address bits */
        *pa = (pde & 0xffc00000u) | (va & 0x3fffff);
    } else {
        ngb_protect_page(pde & ~4095u);
        if (!ngb_physical_read((pde & ~4095u) + ((va >> 12) & 1023) * 4,b,4)) return false;
        pte = ldl_le_p(b);
        if (!(pte & 1) || (write && !(pte & 2))) return false;
        *pa = (pte & ~4095u) | (va & 4095);
    }
    return *pa < 0x08000000;
}

static bool ngb_read_guest(CPUX86State *e, uint32_t va, void *out, size_t n)
{
    uint8_t *p = out;
    if (n > UINT32_MAX - va) return false;
    while (n) {
        uint32_t pa;
        size_t k = MIN(n, 4096 - (va & 4095));
        if (!ngb_translate(e,va,false,&pa) || !ngb_physical_read(pa,p,k)) return false;
        ngb_protect_page(pa);
        p += k; va += k; n -= k;
    }
    return true;
}

static bool ngb_identity(CPUX86State *e,uint32_t *a) { return ngb_reservation_identity(e,a); }

void xemu_ngb_expansion_configure(bool enabled, uint32_t actual_ram_bytes)
{
    ngb_reservation.enabled=enabled;
    ngb_reservation.actual_ram_bytes=actual_ram_bytes;
}
void xemu_ngb_expansion_set_publisher(NgbExpansionPublisher publisher)
{
    ngb_on_reserved=publisher;
}
void xemu_ngb_expansion_set_reservation_required(bool required)
{
    ngb_reservation.required=required;
}
void xemu_ngb_expansion_reset(void)
{
    memset(&ngb_reservation,0,sizeof(ngb_reservation));
    memset(&ngb_protected,0,sizeof(ngb_protected));
}
bool xemu_ngb_expansion_pending(void)
{
    return ngb_reservation.state==NGB_ALLOCATING || xemu_ngb_kernel_pending();
}
bool xemu_ngb_expansion_enabled(void)
{
    return ngb_reservation.enabled && ngb_reservation.actual_ram_bytes==0x08000000;
}
bool xemu_ngb_expansion_active(void) { return ngb_reservation.physical != 0; }
bool xemu_ngb_expansion_reservation(uint32_t *p,uint32_t *n)
{
    if (!ngb_reservation.physical) return false;
    if (p) *p=ngb_reservation.physical;
    if (n) *n=UINT32_C(0x000b0000);
    return true;
}

bool xemu_ngb_expansion_restore(uint32_t physical,uint32_t bytes)
{
    /* A header magic is not an allocator ownership proof. This API is only
     * the final mapping check for an already-approved state descriptor whose
     * kernel allocator and RAM were restored as one transaction. */
    if (ngb_reservation.state==NGB_ALLOCATING || !first_cpu) return false;
    if (!physical && !bytes) {
        ngb_reservation.physical=0;
        ngb_reservation.state=NGB_RESTORED;
        return true;
    }
    if (!ngb_reservation.enabled || ngb_reservation.actual_ram_bytes!=0x08000000 ||
        MACHINE(qdev_get_machine())->ram_size!=0x08000000 ||
        bytes!=UINT32_C(0x000b0000) || (physical&4095) ||
        physical<0x04000000 || physical>0x08000000-UINT32_C(0x000b0000) ||
        !xemu_ngb_kernel_allocation(physical,bytes)) return false;
    CPUX86State *e=&X86_CPU(first_cpu)->env;
    for (uint32_t k=0;k<bytes;k+=4096) {
        uint32_t mapped;
        if (!ngb_translate(e,0x80000000u+physical+k,true,&mapped) ||
            mapped!=physical+k || !ngb_physical_ram(mapped,4096)) return false;
    }
    ngb_reservation.physical=physical;
    ngb_reservation.state=NGB_RESTORED;
    return true;
}

static void ngb_restore_entry_context(CPUX86State *e)
{
    memcpy(e->regs,ngb_reservation.regs,sizeof(ngb_reservation.regs));
    memcpy((uint8_t *)e+offsetof(CPUX86State,fpstt),ngb_reservation.fp,sizeof(ngb_reservation.fp));
    e->hflags=(e->hflags&~HF_FPU_PC_MASK)|ngb_reservation.fp_hflags;
    /* Native SSE must re-read the real host mode after guest kernel code. */
    e->xemu_host_mxcsr=0;
    cpu_load_eflags(e,ngb_reservation.flags,~0u);
    e->eip=UINT32_C(0x32b385)-e->segs[R_CS].base;
}

void xemu_ngb_expansion_entry(CPUState *cpu,uint64_t pc)
{
    CPUX86State *e=&X86_CPU(cpu)->env;
    if (pc != UINT32_C(0x32b385)) return;
    if (ngb_reservation.state == NGB_ALLOCATING) {
        /* Wrong-context entry cannot be mistaken for allocator completion. */
        if (e->regs[R_ESP] != ngb_reservation.stack || e->cr[3] != ngb_reservation.cr3 ||
            (e->hflags & HF_CPL_MASK)) return;
        uint32_t result=e->regs[R_EAX], first=0;
        bool valid=result && !(result&4095) &&
                   result <= UINT32_MAX-UINT32_C(0x000b0000);
        for (uint32_t k=0;valid && k<UINT32_C(0x000b0000);k+=4096) {
            uint32_t pa=0;
            valid=ngb_translate(e,result+k,true,&pa) && !(pa&4095) &&
                  pa>=0x04000000 && pa<=0x08000000-4096;
            if (!k) first=pa;
            valid=valid && pa==first+k;
            valid=valid && ngb_physical_ram(pa,4096);
        }
        valid=valid && xemu_ngb_kernel_allocation(first,UINT32_C(0x000b0000));
        /* Restore only the exact synthetic argument span, not the allocator's
         * legitimate kernel memory changes. Mapping ngb_identity must still match. */
        for (unsigned k=0;k<24;k++) {
            uint32_t pa;
            uint32_t va=ngb_reservation.stack-24+k;
            if (!ngb_translate(e,va,true,&pa) ||
                pa != ngb_reservation.stack_phys[(va>>12)!=((ngb_reservation.stack-24)>>12)] + (va&4095)) {
                /* The kernel changed the caller's stack mappings. Do not write
                 * a stale physical page whose ownership cannot be re-proven.
                 * Still restore ALL entry registers/FP/flags and leave this TB;
                 * never execute the entry using allocator-clobbered context. */
                ngb_restore_entry_context(e);
                ngb_reservation.physical=0;
                ngb_reservation.state=NGB_FAILED;
                cpu_loop_exit_noexc(cpu);
            }
        }
        for (unsigned k=0;k<24;k++) {
            uint32_t pa; ngb_translate(e,ngb_reservation.stack-24+k,true,&pa);
            address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,
                                ngb_reservation.stack_bytes+k,1);
        }
        ngb_restore_entry_context(e);
        ngb_reservation.physical=valid?first:0;
        ngb_reservation.state=NGB_RESTORED;
        if (valid && ngb_on_reserved) ngb_on_reserved(first,UINT32_C(0x000b0000));
        cpu_loop_exit_noexc(cpu);
    }
    if (ngb_reservation.state != NGB_UNTRIED || !ngb_reservation.enabled ||
        !ngb_reservation.required) return;
    ngb_reservation.state=NGB_FAILED;
    if (ngb_reservation.actual_ram_bytes != 0x08000000 ||
        MACHINE(qdev_get_machine())->ram_size != 0x08000000 ||
        (e->hflags&HF_CPL_MASK) || e->segs[R_CS].base ||
        (e->hflags&(HF_CS32_MASK|HF_SS32_MASK)) != (HF_CS32_MASK|HF_SS32_MASK) ||
        e->segs[R_SS].base || e->regs[R_ESP] < 24) return;
    memset(&ngb_protected,0,sizeof(ngb_protected));
    ngb_protected.collect=true;
    uint32_t allocator;
    if (!ngb_identity(e,&allocator)) return;
    ngb_protected.collect=false;
    allocator = xemu_ngb_kernel_allocator(); if (allocator) allocator += 0x100;
    if (!allocator) return;
    uint32_t sp=e->regs[R_ESP], firstpage=(sp-24)&~4095u;
    for (unsigned k=0;k<24;k++) {
        uint32_t pa,va=sp-24+k;
        ngb_protected.collect=true;
        bool mapped=ngb_translate(e,va,true,&pa);
        ngb_protected.collect=false;
        if (!mapped || pa>=0x04000000 ||
            ngb_protected_page(pa) ||
            !ngb_physical_read(pa,ngb_reservation.stack_bytes+k,1)) return;
        unsigned page=(va>>12)!=(firstpage>>12);
        ngb_reservation.stack_phys[page]=pa&~4095u;
    }
    if ((sp-24)/4096 != (sp-1)/4096 &&
        ngb_reservation.stack_phys[0]==ngb_reservation.stack_phys[1]) return;
    uint8_t args[24];
    stl_le_p(args,UINT32_C(0x32b385));
    stl_le_p(args+4,UINT32_C(0x000b0000));
    stl_le_p(args+8,0x04000000);
    stl_le_p(args+12,0x07ffffff);
    stl_le_p(args+16,4096);
    stl_le_p(args+20,4); /* PAGE_READWRITE, no executable cache storage */
    memcpy(ngb_reservation.regs,e->regs,sizeof(ngb_reservation.regs));
    memcpy(ngb_reservation.fp,(uint8_t *)e+offsetof(CPUX86State,fpstt),sizeof(ngb_reservation.fp));
    ngb_reservation.flags=cpu_compute_eflags(e);
    ngb_reservation.fp_hflags=e->hflags&HF_FPU_PC_MASK;
    ngb_reservation.stack=sp; ngb_reservation.cr3=e->cr[3];
    for (unsigned k=0;k<24;k++) {
        uint32_t pa; ngb_translate(e,sp-24+k,true,&pa);
        address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,args+k,1);
    }
    ngb_reservation.state=NGB_ALLOCATING;
    e->regs[R_ESP]=sp-24;
    e->eip=allocator;
    cpu_loop_exit_noexc(cpu);
}
