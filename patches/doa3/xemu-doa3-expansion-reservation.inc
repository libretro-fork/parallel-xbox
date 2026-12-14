/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DOA3_RESERVATION_TEST
#include "qemu/osdep.h"
#include "cpu.h"
#include "hw/boards.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "exec/cpu-common.h"
#include "target/i386/tcg/helper-tcg.h"
#include "qemu/bswap.h"
#endif
#include "patches/doa3/xemu-doa3-expansion-reservation.h"
#include "patches/doa3/xemu-doa3-motion-runtime.h"

/* No guest code or allocator bookkeeping is fabricated. A real kernel call
 * owns the pages. The bounded host context is NOT serializable while in flight. */
enum { UNTRIED, ALLOCATING, RESTORED, FAILED };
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
} reservation;
static Doa3ExpansionPublisher on_reserved;

static struct { uint32_t page[64]; unsigned n; bool overflow, collect; } protected;
static void protect_page(uint32_t pa)
{
    if (!protected.collect) return;
    pa &= ~4095u;
    for (unsigned i=0;i<protected.n;i++) if (protected.page[i]==pa) return;
    if (protected.n==64) { protected.overflow=true; return; }
    protected.page[protected.n++]=pa;
}
static bool protected_page(uint32_t pa)
{
    for (unsigned i=0;i<protected.n;i++)
        if (protected.page[i]==(pa&~4095u)) return true;
    return protected.overflow;
}

static bool physical_ram(uint32_t pa,size_t n)
{
    if (pa >= 0x08000000 || n > 0x08000000u - pa) return false;
    MemoryRegionSection s = memory_region_find(get_system_memory(), pa, n);
    bool ok = s.mr && memory_region_is_ram(s.mr) &&
              !memory_region_is_rom(s.mr) && !memory_region_is_ram_device(s.mr) &&
              int128_get64(s.size) >= n;
    if (s.mr) memory_region_unref(s.mr);
    return ok;
}
static bool physical_read(uint32_t pa, void *out, size_t n)
{
    return physical_ram(pa,n) && address_space_read(&address_space_memory, pa,
                    MEMTXATTRS_UNSPECIFIED, out, n) == MEMTX_OK;
}

/* Xbox non-PAE page tables. Require RW at BOTH levels even for CPL0: debug
 * translation/writes alone do not establish guest write permission. */
static bool translate(CPUX86State *e, uint32_t va, bool write, uint32_t *pa)
{
    uint8_t b[4];
    protect_page(e->cr[3] & ~4095u);
    if (!(e->cr[0] & CR0_PG_MASK) || (e->cr[4] & CR4_PAE_MASK) ||
        !physical_read((e->cr[3] & ~4095u) + (va >> 22) * 4, b, 4)) return false;
    uint32_t pde = ldl_le_p(b), pte;
    if (!(pde & 1) || (write && !(pde & 2))) return false;
    if (pde & 128) {
        if (!(e->cr[4] & CR4_PSE_MASK)) return false;
        if (pde & 0x003fe000u) return false; /* no unmodelled PSE36 address bits */
        *pa = (pde & 0xffc00000u) | (va & 0x3fffff);
    } else {
        protect_page(pde & ~4095u);
        if (!physical_read((pde & ~4095u) + ((va >> 12) & 1023) * 4,b,4)) return false;
        pte = ldl_le_p(b);
        if (!(pte & 1) || (write && !(pte & 2))) return false;
        *pa = (pte & ~4095u) | (va & 4095);
    }
    return *pa < 0x08000000;
}

static bool read_guest(CPUX86State *e, uint32_t va, void *out, size_t n)
{
    uint8_t *p = out;
    if (n > UINT32_MAX - va) return false;
    while (n) {
        uint32_t pa;
        size_t k = MIN(n, 4096 - (va & 4095));
        if (!translate(e,va,false,&pa) || !physical_read(pa,p,k)) return false;
        protect_page(pa);
        p += k; va += k; n -= k;
    }
    return true;
}

static bool same(CPUX86State *e,uint32_t va,const uint8_t *b,size_t n)
{
    uint8_t actual[80];
    return n <= sizeof(actual) && read_guest(e,va,actual,n) && !memcmp(actual,b,n);
}

uint32_t xemu_doa3_expansion_probe(const uint8_t *h,size_t n,
                                 const uint8_t *c,size_t cn)
{
    return n >= 0x178 && cn >= 0x1dc && ldl_le_p(h) == 0x48454258 &&
        ldl_le_p(h+0x104) == 0x10000 && ldl_le_p(h+0x108) == 0xa3c &&
        ldl_le_p(h+0x10c) == 0xc21500 && ldl_le_p(h+0x118) == 0x10178 &&
        ldl_le_p(c+8) == 0x54430001 &&
        (ldl_le_p(h+0x128) == 0xa8ea060e ||
         ldl_le_p(h+0x128) == DOA3_EXPANSION_ENTRY) ? DOA3_EXPANSION_ENTRY : 0;
}

static bool identity(CPUX86State *e, uint32_t *allocator)
{
    static const uint8_t entry[] = {
        0xa1,0x14,0x59,0x21,0,0x2b,0x05,0x04,0x59,0x21,0,0x8b,0x0d,0x08,
        0x59,0x21,0,0x56,0x8d,0x44,0x08,0x0f,0x57,0x83,0xe0,0xf0,0x6a,
        0xfc,0x59,0x83,0xc0,0x04 };
    static const uint8_t wrapper[] = {
        0x55,0x8b,0xec,0x8b,0x45,0x0c,0x83,0xf8,0xff,0x8b,0x4d,0x08,
        0x74,0x0c,0x83,0x65,0x10,0,0x8b,0xd0,0x8d,0x44,0x01,0xff,0xeb,
        0x05,0x33,0xd2,0x83,0xc8,0xff,0x56,0xff,0x75,0x14,0xff,0x75,
        0x10,0x50,0x52,0x51,0xff,0x15,0x64,0xd1,0x1e,0,0x8b,0xf0,
        0x85,0xf6,0x75,0x07,0x6a,0x08,0xe8,0xf5,0x11,0,0,0x8b,0xc6,
        0x5e,0x5d,0xc2,0x10,0 };
    uint8_t h[0x178],c[0x1dc], b[4],pe[0x100];
    if (!read_guest(e,0x10000,h,sizeof(h)) ||
        !read_guest(e,0x10178,c,sizeof(c)) ||
        !xemu_doa3_expansion_probe(h,sizeof(h),c,sizeof(c)) ||
        !same(e,DOA3_EXPANSION_ENTRY,entry,sizeof(entry)) ||
        !same(e,0x163e5b,wrapper,sizeof(wrapper)) ||
        !read_guest(e,0x1ed164,b,4)) return false;
    uint32_t resolved = ldl_le_p(b);
    /* Verify the loader-resolved import against ordinal166 in the running
     * kernel's own PE export table; do not assume an address for a BIOS. */
    if (!read_guest(e,0x80010000,pe,64) || lduw_le_p(pe) != 0x5a4d) return false;
    uint32_t nt = ldl_le_p(pe+0x3c);
    if (nt > 0x1000 || !read_guest(e,0x80010000+nt,pe,sizeof(pe)) ||
        ldl_le_p(pe) != 0x4550 || lduw_le_p(pe+24) != 0x10b) return false;
    uint32_t image = ldl_le_p(pe+24+56), exports=ldl_le_p(pe+24+96);
    if (image < 4096 || image > 0x800000 || exports > image-40 ||
        !read_guest(e,0x80010000+exports,pe,40)) return false;
    uint32_t base=ldl_le_p(pe+16),count=ldl_le_p(pe+20),table=ldl_le_p(pe+28);
    if (base > 166 || count <= 166-base || table > image-4 ||
        (166-base) > (image-table-4)/4 ||
        !read_guest(e,0x80010000+table+(166-base)*4,b,4)) return false;
    uint32_t rva=ldl_le_p(b);
    if (rva >= image || resolved != 0x80010000+rva) return false;
    *allocator=resolved;
    return true;
}

void xemu_doa3_expansion_configure(bool enabled, uint32_t actual_ram_bytes)
{
    reservation.enabled=enabled;
    reservation.actual_ram_bytes=actual_ram_bytes;
}
void xemu_doa3_expansion_set_publisher(Doa3ExpansionPublisher publisher)
{
    on_reserved=publisher;
}
void xemu_doa3_expansion_set_reservation_required(bool required)
{
    reservation.required=required;
}
void xemu_doa3_expansion_reset(void)
{
    memset(&reservation,0,sizeof(reservation));
    memset(&protected,0,sizeof(protected));
}
bool xemu_doa3_expansion_pending(void)
{
    return reservation.state==ALLOCATING || xemu_doa3_kernel_pending();
}
bool xemu_doa3_expansion_enabled(void)
{
    return reservation.enabled && reservation.actual_ram_bytes==0x08000000;
}
bool xemu_doa3_expansion_active(void) { return reservation.physical != 0; }
bool xemu_doa3_expansion_reservation(uint32_t *p,uint32_t *n)
{
    if (!reservation.physical) return false;
    if (p) *p=reservation.physical;
    if (n) *n=DOA3_EXPANSION_BYTES;
    return true;
}

bool xemu_doa3_expansion_restore(uint32_t physical,uint32_t bytes)
{
    /* A header magic is not an allocator ownership proof. This API is only
     * the final mapping check for an already-approved state descriptor whose
     * kernel allocator and RAM were restored as one transaction. */
    if (reservation.state==ALLOCATING || !first_cpu) return false;
    if (!physical && !bytes) {
        reservation.physical=0;
        reservation.state=RESTORED;
        return true;
    }
    if (!reservation.enabled || reservation.actual_ram_bytes!=0x08000000 ||
        MACHINE(qdev_get_machine())->ram_size!=0x08000000 ||
        bytes!=DOA3_EXPANSION_BYTES || (physical&4095) ||
        physical<0x04000000 || physical>0x08000000-DOA3_EXPANSION_BYTES ||
        !xemu_doa3_kernel_allocation(physical,bytes)) return false;
    CPUX86State *e=&X86_CPU(first_cpu)->env;
    for (uint32_t k=0;k<bytes;k+=4096) {
        uint32_t mapped;
        if (!translate(e,0x80000000u+physical+k,true,&mapped) ||
            mapped!=physical+k || !physical_ram(mapped,4096)) return false;
    }
    reservation.physical=physical;
    reservation.state=RESTORED;
    return true;
}

static void restore_entry_context(CPUX86State *e)
{
    memcpy(e->regs,reservation.regs,sizeof(reservation.regs));
    memcpy((uint8_t *)e+offsetof(CPUX86State,fpstt),reservation.fp,sizeof(reservation.fp));
    e->hflags=(e->hflags&~HF_FPU_PC_MASK)|reservation.fp_hflags;
    /* Native SSE must re-read the real host mode after guest kernel code. */
    e->xemu_host_mxcsr=0;
    cpu_load_eflags(e,reservation.flags,~0u);
    e->eip=DOA3_EXPANSION_ENTRY-e->segs[R_CS].base;
}

void xemu_doa3_expansion_entry(CPUState *cpu,uint64_t pc)
{
    CPUX86State *e=&X86_CPU(cpu)->env;
    if (pc != DOA3_EXPANSION_ENTRY) return;
    if(reservation.state!=ALLOCATING&&xemu_doa3_motion_asset_suspended())return;
    if (reservation.state == ALLOCATING) {
        /* Wrong-context entry cannot be mistaken for allocator completion. */
        if (e->regs[R_ESP] != reservation.stack || e->cr[3] != reservation.cr3 ||
            (e->hflags & HF_CPL_MASK)) return;
        uint32_t result=e->regs[R_EAX], first=0;
        bool valid=result && !(result&4095) &&
                   result <= UINT32_MAX-DOA3_EXPANSION_BYTES;
        for (uint32_t k=0;valid && k<DOA3_EXPANSION_BYTES;k+=4096) {
            uint32_t pa=0;
            valid=translate(e,result+k,true,&pa) && !(pa&4095) &&
                  pa>=0x04000000 && pa<=0x08000000-4096;
            if (!k) first=pa;
            valid=valid && pa==first+k;
            valid=valid && physical_ram(pa,4096);
        }
        valid=valid && xemu_doa3_kernel_allocation(first,DOA3_EXPANSION_BYTES);
        /* Restore only the exact synthetic argument span, not the allocator's
         * legitimate kernel memory changes. Mapping identity must still match. */
        for (unsigned k=0;k<24;k++) {
            uint32_t pa;
            uint32_t va=reservation.stack-24+k;
            if (!translate(e,va,true,&pa) ||
                pa != reservation.stack_phys[(va>>12)!=((reservation.stack-24)>>12)] + (va&4095)) {
                /* The kernel changed the caller's stack mappings. Do not write
                 * a stale physical page whose ownership cannot be re-proven.
                 * Still restore ALL entry registers/FP/flags and leave this TB;
                 * never execute the entry using allocator-clobbered context. */
                restore_entry_context(e);
                reservation.physical=0;
                reservation.state=FAILED;
                cpu_loop_exit_noexc(cpu);
            }
        }
        for (unsigned k=0;k<24;k++) {
            uint32_t pa; translate(e,reservation.stack-24+k,true,&pa);
            address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,
                                reservation.stack_bytes+k,1);
        }
        restore_entry_context(e);
        reservation.physical=valid?first:0;
        reservation.state=RESTORED;
        if (valid && on_reserved) on_reserved(first,DOA3_EXPANSION_BYTES);
        cpu_loop_exit_noexc(cpu);
    }
    if (reservation.state != UNTRIED || !reservation.enabled ||
        !reservation.required) return;
    reservation.state=FAILED;
    if (reservation.actual_ram_bytes != 0x08000000 ||
        MACHINE(qdev_get_machine())->ram_size != 0x08000000 ||
        (e->hflags&HF_CPL_MASK) || e->segs[R_CS].base ||
        (e->hflags&(HF_CS32_MASK|HF_SS32_MASK)) != (HF_CS32_MASK|HF_SS32_MASK) ||
        e->segs[R_SS].base || e->regs[R_ESP] < 24) return;
    memset(&protected,0,sizeof(protected));
    protected.collect=true;
    uint32_t allocator;
    if (!identity(e,&allocator)) return;
    protected.collect=false;
    allocator = xemu_doa3_kernel_allocator();
    if (!allocator) return;
    uint32_t sp=e->regs[R_ESP], firstpage=(sp-24)&~4095u;
    for (unsigned k=0;k<24;k++) {
        uint32_t pa,va=sp-24+k;
        protected.collect=true;
        bool mapped=translate(e,va,true,&pa);
        protected.collect=false;
        if (!mapped || pa>=0x04000000 ||
            protected_page(pa) ||
            !physical_read(pa,reservation.stack_bytes+k,1)) return;
        unsigned page=(va>>12)!=(firstpage>>12);
        reservation.stack_phys[page]=pa&~4095u;
    }
    if ((sp-24)/4096 != (sp-1)/4096 &&
        reservation.stack_phys[0]==reservation.stack_phys[1]) return;
    uint8_t args[24];
    stl_le_p(args,DOA3_EXPANSION_ENTRY);
    stl_le_p(args+4,DOA3_EXPANSION_BYTES);
    stl_le_p(args+8,0x04000000);
    stl_le_p(args+12,0x07ffffff);
    stl_le_p(args+16,4096);
    stl_le_p(args+20,4); /* PAGE_READWRITE, no executable cache storage */
    memcpy(reservation.regs,e->regs,sizeof(reservation.regs));
    memcpy(reservation.fp,(uint8_t *)e+offsetof(CPUX86State,fpstt),sizeof(reservation.fp));
    reservation.flags=cpu_compute_eflags(e);
    reservation.fp_hflags=e->hflags&HF_FPU_PC_MASK;
    reservation.stack=sp; reservation.cr3=e->cr[3];
    for (unsigned k=0;k<24;k++) {
        uint32_t pa; translate(e,sp-24+k,true,&pa);
        address_space_write(&address_space_memory,pa,MEMTXATTRS_UNSPECIFIED,args+k,1);
    }
    reservation.state=ALLOCATING;
    e->regs[R_ESP]=sp-24;
    e->eip=allocator;
    cpu_loop_exit_noexc(cpu);
}
