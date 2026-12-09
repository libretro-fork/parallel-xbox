/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "patches/doa3/xemu-doa3-startup-dvd.h"
/* One CPU-stopped entry call. Identities, never retained guest payloads. */
typedef struct {
    CPUState *cpu;
    unsigned count, tables;
    struct { uint32_t va,pa; } map[64];
    uint32_t table[64];
} Doa3StartupMemory;
static bool startup_table(Doa3StartupMemory *m,uint32_t pa)
{
    pa&=~4095u;
    for(unsigned i=0;i<m->tables;i++)if(m->table[i]==pa)return true;
    if(m->tables==64)return false;
    m->table[m->tables++]=pa;return true;
}
static bool startup_read(void *opaque,uint32_t a,void *out,unsigned n)
{
    Doa3StartupMemory *m=opaque;CPUX86State *e=&X86_CPU(m->cpu)->env;
    uint8_t *b=out;
    if((uint64_t)a+n>(UINT64_C(1)<<32))return false;
    while(n) {
        uint32_t pa;uint8_t pde[4];
        unsigned k=MIN(n,4096-(a&4095));
        if(!translate(e,a,false,&pa)||!startup_table(m,e->cr[3])||
           !physical_read((e->cr[3]&~4095u)+(a>>22)*4,pde,4))return false;
        if(!(ldl_le_p(pde)&128)&&!startup_table(m,ldl_le_p(pde)))return false;
        unsigned i;
        for(i=0;i<m->count;i++) {
            if(m->map[i].va==(a&~4095u)) {
                if(m->map[i].pa!=(pa&~4095u))return false;
                break;
            }
            if(m->map[i].pa==(pa&~4095u))return false;
        }
        if(i==m->count) {
            if(i==64)return false;
            m->map[i].va=a&~4095u;m->map[i].pa=pa&~4095u;m->count++;
        }
        if(!physical_read(pa,b,k))return false;
        a+=k;b+=k;n-=k;
    }
    return true;
}
static bool doa3_startup_entry_apply(CPUState *cpu)
{
    Doa3StartupMemory m={.cpu=cpu};Doa3StartupPlan plan;
    CPUX86State *e=&X86_CPU(cpu)->env;
    uint8_t h[0x178],cert[0x1dc],stack[24];
    if((e->hflags&HF_CPL_MASK)||e->segs[R_CS].base||e->regs[R_ESP]<24||
       !startup_read(&m,0x10000,h,sizeof(h))||
       !startup_read(&m,0x10178,cert,sizeof(cert))||
       !xemu_doa3_expansion_probe(h,sizeof(h),cert,sizeof(cert))||
       !startup_read(&m,e->regs[R_ESP]-24,stack,sizeof(stack))||
       !doa3_startup_plan(startup_read,&m,true,&plan))return false;
    uint32_t physical[5];
    for(unsigned i=0;i<plan.count;i++) {
        const Doa3StartupIntent *w=&plan.writes[i];
        if((w->address&4095)+w->size>4096||!translate(e,w->address,false,&physical[i]))return false;
        for(unsigned j=0;j<m.tables;j++)if((physical[i]&~4095u)==m.table[j])return false;
        for(unsigned s=0;s<2;s++) {
            uint32_t stack_page,va=e->regs[R_ESP]-(s?1:24);
            if(!translate(e,va,false,&stack_page)||
               (physical[i]&~4095u)==(stack_page&~4095u))return false;
        }
        uint32_t entry_page;
        if(!translate(e,DOA3_EXPANSION_ENTRY,false,&entry_page)||
           (physical[i]&~4095u)==(entry_page&~4095u))return false;
        for(unsigned j=0;j<i;j++)if((uint64_t)physical[i]< (uint64_t)physical[j]+plan.writes[j].size&&
           (uint64_t)physical[j]<(uint64_t)physical[i]+w->size)return false;
    }
    /* All source, mapping and alias checks precede the first ordinary-RAM
     * store. Normal physical writes retain RAM dirtiness/TB invalidation. */
    for(unsigned i=0;i<plan.count;i++) {
        const Doa3StartupIntent *w=&plan.writes[i];
        MemTxResult r=address_space_write(&address_space_memory,physical[i],
                              MEMTXATTRS_UNSPECIFIED,w->bytes,w->size);
        g_assert(r==MEMTX_OK);
    }
    if(plan.count)info_report("DOA3 Fast I/O: DVD-backed startup archives; bulk HDD copy bypassed");
    return true;
}
