/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Bounded canonical ordinary-RAM transport. Include in xbe-runtime after its
 * existing physical_read helper; no admission/counters or guest writes.
 * References and tracker records last for one CPU-owner/BQL boundary only. */
#include "xemu-doa3-ready-memory.h"
typedef struct {
    CPUState *cpu;MemoryRegion *ram;uintptr_t ram_host;
    Doa3ReadyMapTracker tracker;Doa3ReadyMapLoan loan;
} Doa3ReadyMemory;
static bool ready_memory_backend_read(void *opaque,uint32_t pa,void *out,unsigned n)
{
    (void)opaque;return physical_read(pa,out,n);
}
static bool ready_memory_ram(void *opaque,uint32_t pa,unsigned n,bool write,uintptr_t *host)
{
    Doa3ReadyMemory *m=opaque;
    MemoryRegionSection s=memory_region_find(get_system_memory(),pa,n);
    bool ok=s.mr==m->ram && s.mr && memory_region_is_ram(s.mr) &&
        !memory_region_is_rom(s.mr) && !memory_region_is_ram_device(s.mr) &&
        (!write || !s.readonly) && int128_get64(s.size)>=n;
    if(ok) {
        uintptr_t h=(uintptr_t)memory_region_get_ram_ptr(s.mr)+s.offset_within_region;
        ok=m->ram_host<=UINTPTR_MAX-pa && h==m->ram_host+pa;
        if(ok)*host=h;
    }
    if(s.mr)memory_region_unref(s.mr);
    return ok;
}
static bool ready_memory_init(Doa3ReadyMemory *m,CPUState *cpu,uint64_t epoch)
{
    CPUX86State *e=&X86_CPU(cpu)->env;
    uint64_t ram=MACHINE(qdev_get_machine())->ram_size;
    if(ram!=0x4000000 && ram!=0x8000000)return false;
    memset(m,0,sizeof(*m));m->cpu=cpu;
    MemoryRegionSection s=memory_region_find(get_system_memory(),0,ram);
    if(!s.mr || !memory_region_is_ram(s.mr) || memory_region_is_rom(s.mr) ||
       memory_region_is_ram_device(s.mr) || s.offset_within_region ||
       int128_get64(s.size)<ram) {
        if(s.mr)memory_region_unref(s.mr);
        return false;
    }
    m->ram=s.mr; /* Retain the query reference through this whole boundary. */
    m->ram_host=(uintptr_t)memory_region_get_ram_ptr(m->ram);
    Doa3ReadyMapCPU c={.cr0=e->cr[0],.cr3=e->cr[3],.cr4=e->cr[4],
        .eflags=e->eflags,.cs_base=e->segs[R_CS].base,.cpl=e->hflags&HF_CPL_MASK,
        .code_bits=(e->hflags&HF_CS32_MASK)?32:16,.ram_bytes=ram,.epoch=epoch};
    if(doa3_ready_map_init(&m->tracker,&c,ready_memory_backend_read,
                         ready_memory_ram,m,m->ram_host))return true;
    memory_region_unref(m->ram);m->ram=NULL;return false;
}
static void ready_memory_close(Doa3ReadyMemory *m)
{
    if(m->loan.owner)lr_disk_release_read_view(m->loan.owner);
    if(m->ram)memory_region_unref(m->ram);
    m->loan.owner=NULL;m->ram=NULL;
}

/* All proof reads share the pure tracker's fixed128 protected-page records.
 * Saturation refuses; no read bypasses its PT/source/kernel/PFN tracking. */
static bool ready_memory_read(void *opaque,uint32_t va,void *out,unsigned n)
{Doa3ReadyMemory*m=opaque;return doa3_ready_map_virtual(&m->tracker,va,out,n);}
static inline bool ready_memory_physical(void *opaque,uint32_t pa,void *out,unsigned n)
{Doa3ReadyMemory*m=opaque;return doa3_ready_map_physical(&m->tracker,pa,out,n);}
