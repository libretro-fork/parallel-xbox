/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual runtime adapter, with bounded plan/attestation fault providers.
 * Pure source/owner guards and actual guest code have separate fixtures. */
#define XEMU_DOA3_STARTUP_DVD_H
#define XEMU_DOA3_KERNEL_BOOT_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdlib.h>
#include <limits.h>
#include <setjmp.h>
#define MIN(a,b) ((a)<(b)?(a):(b))
#define HF_CPL_MASK 3
#define HF_CS32_MASK 16
#define HF_SS32_MASK 32
#define CR0_PE_MASK 1u
#define CR0_PG_MASK 0x80000000u
#define CR0_WP_MASK 0x10000u
#define CR4_PSE_MASK 16u
#define CR4_PAE_MASK 32u
#define R_CS 0
#define R_SS 2
#define R_ESP 4
#define DOA3_EXPANSION_ENTRY 0x1651a5u
#define DOA3_UPPER_CODE 0x84011000u
#define DOA3_MM_BOOT_ENTRY 0x8001e88au
#define DOA3_MM_BOOT_FINISH 0x8001e96fu
#define DOA3_MM_BOOT_CALL 0x8001e90eu
#define DOA3_MM_BOOT_PDE_LIMIT 0x8001e934u
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define RUN_STATE_INTERNAL_ERROR 7
#define g_assert assert
#define info_report(...) ((void)0)
#define error_report(...) ((void)0)
typedef int MemTxResult;
typedef struct {uint32_t hflags,cr[5],regs[8];struct {uint32_t base;}segs[6];} CPUX86State;
typedef struct CPUState {CPUX86State env;} CPUState;
#define X86_CPU(c) (c)
static CPUState cpu,*first_cpu=&cpu;
static CPUState *current_cpu=&cpu;
static bool bql_locked(void){return true;}
static struct {uint64_t ram_size;} machine;
static __typeof__(machine) *qdev_get_machine(void){return &machine;}
#define MACHINE(x) (x)
static uint8_t memory[0x08000000];static int address_space_memory;
static unsigned reads,translations,writes,fail_read,fail_translate,exits,ram_calls,fail_ram;
static uint32_t alias_va,alias_pa,invalid_pa;
static bool plan_ok,attest_ok,source_owned,image_ok,enabled,required,stopped;
static bool doa3_mm_ready_state,doa3_mm_pending_state,doa3_mm_requested;
static uint32_t xemu_doa3_mm_init_entry;
static jmp_buf escaped;
static uint32_t ldl_le_p(const void*p){uint32_t n;memcpy(&n,p,4);return n;}
static void put(uint32_t pa,uint32_t v){assert(pa<=sizeof(memory)-4);memcpy(memory+pa,&v,4);}
static bool physical_read(uint32_t pa,void*p,unsigned n)
{if(++reads==fail_read||pa>sizeof(memory)||n>sizeof(memory)-pa||(pa&~4095u)==invalid_pa)return false;memcpy(p,memory+pa,n);return true;}
static bool physical_ram(uint32_t pa,unsigned n)
{return ++ram_calls!=fail_ram&&pa<=sizeof(memory)&&n<=sizeof(memory)-pa&&(pa&~4095u)!=invalid_pa;}
static bool translate(CPUX86State*e,uint32_t va,bool wr,uint32_t*pa)
{
    (void)e;(void)wr;if(++translations==fail_translate)return false;
    if((va&~4095u)==alias_va)*pa=alias_pa+(va&4095);
    else if(va>=0x80000000&&va<0x88000000)*pa=va-0x80000000;
    else if(va>=0xc0300000&&va<0xc0301000)*pa=0xf000+va-0xc0300000;
    else return false;
    return *pa<sizeof(memory);
}
static MemTxResult address_space_write(void*as,uint32_t pa,int attr,const void*p,unsigned n)
{(void)as;(void)attr;assert(pa<=sizeof(memory)&&n<=sizeof(memory)-pa);writes++;memcpy(memory+pa,p,n);return 0;}
static bool xemu_doa3_expansion_probe(const void*h,unsigned n,const void*c,unsigned m)
{(void)h;(void)n;(void)c;(void)m;return false;}
static bool xemu_doa3_expansion_enabled(void){return enabled;}
static void xemu_doa3_expansion_set_reservation_required(bool v){required=v;}
static void doa3_mm_set_entry(uint32_t pc){xemu_doa3_mm_init_entry=pc;}
static void cpu_loop_exit_noexc(CPUState*c){(void)c;exits++;longjmp(escaped,1);}
static void vm_stop(int state){assert(state==RUN_STATE_INTERNAL_ERROR);stopped=true;}
typedef struct {uint32_t address;unsigned size;uint8_t bytes[9];}Doa3StartupIntent;
typedef struct {unsigned count;Doa3StartupIntent writes[5];}Doa3StartupPlan;
static bool doa3_startup_plan(bool(*r)(void*,uint32_t,void*,unsigned),void*p,bool e,Doa3StartupPlan*q)
{(void)r;(void)p;(void)e;(void)q;return false;}
#include "../../patches/doa3/xemu-doa3-startup-runtime.inc"
typedef bool (*Doa3UpperRead)(void*,uint32_t,void*,size_t);
typedef struct {uint8_t image[4096],call[5],limit[4];bool reusable;}Doa3KernelBootPlan;
static uint32_t doa3_boot_u32(const uint8_t*b){return ldl_le_p(b);}
static bool probe_sources(Doa3UpperRead read,void*p)
{uint8_t b[16];if(!read(p,DOA3_MM_BOOT_ENTRY,b,16)||!read(p,0xc0300800,b,16))return false;for(unsigned i=0;i<18;i++)if(!read(p,0x84000000+i*4096,b,16))return false;return true;}
static bool doa3_kernel_boot_prepare(Doa3UpperRead read,void*p,uint32_t ram,uint32_t pc,bool admitted,Doa3KernelBootPlan*q)
{
    if(!plan_ok||!admitted||ram!=0x08000000||pc!=DOA3_MM_BOOT_ENTRY||!probe_sources(read,p))return false;
    memset(q->image,0xcc,sizeof(q->image));memset(q->call,0xe8,5);memset(q->limit,0x87,4);return true;
}
static bool doa3_kernel_boot_attest(Doa3UpperRead read,void*p)
{return attest_ok&&probe_sources(read,p);}
static bool doa3_boot_source(Doa3UpperRead read,void*p,bool owned)
{assert(owned);uint8_t b;return source_owned&&read(p,DOA3_MM_BOOT_ENTRY,&b,1);}
static bool doa3_boot_image(Doa3UpperRead read,void*p,uint8_t image[4096])
{(void)read;(void)p;if(!image_ok)return false;memset(image,0xcc,4096);return true;}
/* CPU adapter fixture keeps original owner/source fixtures separate. */
#define XEMU_DOA3_KERNEL_OWNERS_H
typedef struct {uint32_t cache_physical,motion_physical;} Doa3UpperOwners;
static bool xemu_doa3_motion_retiring(Doa3UpperOwners *o)
{(void)o;return false;}
static void xemu_doa3_motion_boot_finished(bool success){(void)success;}
static bool doa3_kernel_owners_prepare(Doa3UpperRead read,void*p,uint32_t ram,uint32_t pc,
                                     bool admitted,const Doa3UpperOwners *o,Doa3KernelBootPlan *q)
{(void)o;return doa3_kernel_boot_prepare(read,p,ram,pc,admitted,q);}
typedef struct {uint32_t cache_physical,motion_physical,motion_bytes;} Doa3UpperLayout;
static bool xemu_doa3_motion_retiring_layout(Doa3UpperLayout *o)
{Doa3UpperOwners old;if(!xemu_doa3_motion_retiring(&old))return false;
 *o=(Doa3UpperLayout){old.cache_physical,old.motion_physical,old.motion_physical?0x800000:0};return true;}
static bool doa3_kernel_layout_prepare(Doa3UpperRead read,void*p,uint32_t ram,uint32_t pc,
                                     bool admitted,const Doa3UpperLayout *o,Doa3KernelBootPlan *q)
{Doa3UpperOwners old={o->cache_physical,o->motion_physical};return doa3_kernel_owners_prepare(read,p,ram,pc,admitted,&old,q);}
#include "patches/ngb/xemu-ngb-handoff.h"
/* Typed NGB old-owner proofs have their own real pool/provider fixture.
 * These adapters exercise this actual consumer's tri-state/finish ordering. */
static enum NgbHandoffResult external_result=NGB_HANDOFF_ABSENT;
static bool external_finish_ok=true;
static unsigned external_prepares,external_finishes,external_cancels;
static bool doa3_handoff_cpu_context(bool finishing);
static void xemu_doa3_retire_cancel(void) {}
static void xemu_ngb_retire_cancel(void){external_cancels++;}
static enum NgbHandoffResult xemu_ngb_retire_prepare(Doa3UpperRead read,void*p,
    uint64_t ram,uint32_t pc,bool admitted,bool same,Doa3KernelBootPlan*q,NgbHandoffTicket*t)
{
    assert(!same);external_prepares++;
    (void)doa3_handoff_cpu_context(false);
    if(external_result!=NGB_HANDOFF_PREPARED)return external_result;
    if(!doa3_kernel_boot_prepare(read,p,(uint32_t)ram,pc,admitted,q))return NGB_HANDOFF_REFUSED;
    *t=(NgbHandoffTicket){.generation=9,.provider=0x5443000d};
    return NGB_HANDOFF_PREPARED;
}
static bool xemu_ngb_retire_finish(const NgbHandoffTicket*t,bool same,Doa3UpperRead read,void*p)
{
    uint8_t bytes[5];const uint8_t native[]={0xb8,0x67,0,0xff,3};
    assert(!same&&t->generation==9&&t->provider==0x5443000d);
    assert(doa3_handoff_cpu_context(true)&&!doa3_mm_ready_state&&doa3_mm_pending_state);
    assert(read(p,DOA3_MM_BOOT_CALL,bytes,5)&&!memcmp(bytes,native,5));
    external_finishes++;return external_finish_ok;
}
#include "../../patches/doa3/xemu-doa3-kernel-runtime.inc"
static void reset(void)
{
    external_result=NGB_HANDOFF_ABSENT;external_finish_ok=true;
    external_prepares=external_finishes=external_cancels=0;
    memset(&cpu,0,sizeof(cpu));memset(memory+0xf000,0,4096);
    memset(memory+0x1e000,0,4096);memset(memory+0x39000,0,4096);
    memset(memory+0x04011000,0,4096);
    cpu.env.hflags=HF_CS32_MASK|HF_SS32_MASK;
    cpu.env.cr[0]=CR0_PE_MASK|CR0_PG_MASK|CR0_WP_MASK;
    cpu.env.cr[3]=0xf000;cpu.env.cr[4]=CR4_PSE_MASK;
    cpu.env.regs[R_ESP]=0x800395bc;put(0x395bc,0x80015743);
    for(unsigned i=0;i<32;i++)put(0xf000+(512+i)*4,i*0x400000+0xe3);
    put(0xf000+768*4,0xf063);
    machine.ram_size=0x08000000;
    reads=translations=writes=fail_read=fail_translate=exits=ram_calls=fail_ram=0;
    alias_va=alias_pa=invalid_pa=~0u;
    plan_ok=attest_ok=source_owned=image_ok=enabled=required=true;stopped=false;
    doa3_mm_ready_state=doa3_mm_pending_state=false;doa3_mm_requested=true;
    xemu_doa3_mm_init_entry=DOA3_MM_BOOT_ENTRY;
}
static void enter(uint32_t pc)
{if(!setjmp(escaped))doa3_kernel_runtime_entry(&cpu,pc);}
static void refused(void)
{
    enter(DOA3_MM_BOOT_ENTRY);
    assert(exits==1&&!writes&&!required&&!xemu_doa3_kernel_pending()&&
           !xemu_doa3_kernel_ready()&&!xemu_doa3_mm_init_entry);
}
static void context_fault(unsigned i)
{
    if(i==0)cpu.env.hflags|=3;
    if(i==1)cpu.env.segs[R_CS].base=1;
    if(i==2)cpu.env.segs[R_SS].base=1;
    if(i==3)cpu.env.hflags&=~HF_CS32_MASK;
    if(i==4)cpu.env.hflags&=~HF_SS32_MASK;
    if(i==5)cpu.env.cr[3]=0xb000;
    if(i==6)cpu.env.cr[0]&=~CR0_PE_MASK;
    if(i==7)cpu.env.cr[0]&=~CR0_PG_MASK;
    if(i==8)cpu.env.cr[0]&=~CR0_WP_MASK;
    if(i==9)cpu.env.cr[4]&=~CR4_PSE_MASK;
    if(i==10)cpu.env.cr[4]|=CR4_PAE_MASK;
}
static void allocation_binding(void)
{
    const uint32_t first=0x5000,count=0x1010,pa=first*4096;
    reset();doa3_mm_ready_state=true;
    for(unsigned i=0;i<count*2;i++)
        put(0x03ff0000+(first+i)*4,(first+i)*4096+0x63+((i%count==count-1)?0x200:0));
    put(0x03ff0000+(first-1)*4,0xfffefffe);
    CPUX86State old=cpu.env;
    assert(xemu_doa3_kernel_allocation(pa,0x01010000));
    unsigned total=reads;assert(!writes&&!memcmp(&old,&cpu.env,sizeof(old)));
    /* Adjacent complete blocks each work, but shifting into either interior
     * or spanning their shared terminal boundary must not be accepted. */
    assert(xemu_doa3_kernel_allocation(pa+0x01010000,0x01010000));
    assert(!xemu_doa3_kernel_allocation(pa+4096,0x01010000));
    assert(!xemu_doa3_kernel_allocation(pa-4096,0x01010000));
    assert(!xemu_doa3_kernel_allocation(pa+0x00800000,0x01010000));
    const unsigned where[]={0,count/2,count-1};
    const uint32_t bad[]={0,0x200,1,2,4,8,0x1000};
    for(unsigned j=0;j<3;j++)for(unsigned k=0;k<7;k++) {
        uint32_t at=0x03ff0000+(first+where[j])*4,v=ldl_le_p(memory+at);
        put(at,k==0?0:v^bad[k]);
        assert(!xemu_doa3_kernel_allocation(pa,0x01010000));
        assert(ldl_le_p(memory+at)==(k==0?0:v^bad[k]));put(at,v);
    }
    for(unsigned i=1;i<=total;i++) {
        reads=0;fail_read=i;assert(!xemu_doa3_kernel_allocation(pa,0x01010000));
    }
    fail_read=0;
    assert(!xemu_doa3_kernel_allocation(0x04010000,0x01010000));
    assert(!xemu_doa3_kernel_allocation(0x04011000,0x01010000));
    assert(!xemu_doa3_kernel_allocation(pa+1,0x01010000));
    assert(!xemu_doa3_kernel_allocation(pa,0x0100f000));
    assert(!xemu_doa3_kernel_allocation(0x07000000,0x01010000));
    doa3_mm_ready_state=false;assert(!xemu_doa3_kernel_allocation(pa,0x01010000));
    doa3_mm_ready_state=true;doa3_mm_pending_state=true;
    assert(!xemu_doa3_kernel_allocation(pa,0x01010000));doa3_mm_pending_state=false;
    machine.ram_size=0x04000000;assert(!xemu_doa3_kernel_allocation(pa,0x01010000));
    machine.ram_size=0x08000000;
    /* Native lower boundary has no previous private PFN. */
    for(unsigned i=0;i<count;i++)put(0x03ff0000+(0x4012+i)*4,
        (0x4012+i)*4096+3+(i==count-1?0x200:0));
    assert(xemu_doa3_kernel_allocation(0x04012000,0x01010000));
    assert(!writes&&!memcmp(&old,&cpu.env,sizeof(old)));
    printf("PASS allocation binding:adjacent complete blocks,interior/straddle/free/meta/class/terminal refusals,%u read faults,native boundary,no writes\n",total);
}
int main(void)
{
    allocation_binding();
    unsigned faults=0;
    reset();assert(!doa3_startup_entry_apply(&cpu));reset();
    CPUX86State original_context=cpu.env;
    enter(DOA3_MM_BOOT_ENTRY);
    assert(!memcmp(&cpu.env,&original_context,sizeof(cpu.env)));
    assert(writes==3&&xemu_doa3_kernel_pending()&&!xemu_doa3_kernel_ready());
    assert(xemu_doa3_mm_init_entry==DOA3_MM_BOOT_FINISH&&required&&!stopped);
    unsigned nr=reads,nt=translations,nm=ram_calls;
    enter(DOA3_MM_BOOT_FINISH);
    assert(!memcmp(&cpu.env,&original_context,sizeof(cpu.env)));
    assert(writes==4&&!xemu_doa3_kernel_pending()&&xemu_doa3_kernel_ready());
    assert(xemu_doa3_kernel_allocator()==DOA3_UPPER_CODE&&!xemu_doa3_mm_init_entry&&!stopped);
    const uint8_t original[]={0xb8,0x67,0,0xff,3};
    assert(!memcmp(memory+0x1e90e,original,5));
    for(unsigned i=1;i<=nr;i++){reset();fail_read=i;refused();faults++;}
    for(unsigned i=1;i<=nt;i++){reset();fail_translate=i;refused();faults++;}
    for(unsigned i=1;i<=nm;i++){reset();fail_ram=i;refused();faults++;}
    for(unsigned i=0;i<11;i++){reset();context_fault(i);refused();faults++;}
    reset();machine.ram_size=0x04000000;refused();faults++;
    reset();enabled=false;refused();faults++;
    reset();plan_ok=false;refused();faults++;
    reset();cpu.env.regs[R_ESP]=127;refused();faults++;
    reset();cpu.env.regs[R_ESP]=UINT32_MAX;refused();faults++;
    reset();put(0x395bc,0x80015744);refused();faults++;
    const uint32_t va[]={DOA3_UPPER_CODE&~4095u,DOA3_MM_BOOT_CALL&~4095u,0x80039000};
    const uint32_t pa[]={0xf000,0x1e000,0x39000,0x04010000,0x04011000,0x2e000};
    for(unsigned i=0;i<3;i++)for(unsigned j=0;j<6;j++) {
        uint32_t normal=i==0?0x04011000:i==1?0x1e000:0x39000;
        if(pa[j]==normal)continue;
        if(i==2&&pa[j]==0x2e000)continue; /* disjoint stack remap is not an alias */
        reset();alias_va=va[i];alias_pa=pa[j];
        if(i==2)put(alias_pa+0x5bc,0x80015743);
        refused();faults++;
    }
    /* A source table may alias the immutable publication target even when
     * the synthetic translator still returns the nominal payload address. */
    reset();put(0xf000+528*4,0x04011003);refused();faults++;
    reset();put(0xf000+512*4,0x0001e003);refused();faults++;
    reset();invalid_pa=0x04011000;refused();faults++;
    for(unsigned i=0;i<13;i++) {
        reset();enter(DOA3_MM_BOOT_ENTRY);unsigned old=writes;
        if(i<11)context_fault(i);
        if(i==11)attest_ok=false;
        if(i==12){alias_va=0x8001e000;alias_pa=0x2e000;}
        enter(DOA3_MM_BOOT_FINISH);
        assert(writes==old&&stopped&&!required&&!xemu_doa3_kernel_ready());
        assert(!xemu_doa3_kernel_pending()&&!xemu_doa3_mm_init_entry);faults++;
    }
    reset();xemu_doa3_mm_init_entry=0;enter(DOA3_MM_BOOT_ENTRY);assert(!writes&&!exits);
    reset();assert(xemu_doa3_kernel_restore(true)&&xemu_doa3_kernel_ready());
    assert(!xemu_doa3_mm_init_entry);
    for(unsigned i=0;i<16;i++) {
        reset();doa3_mm_ready_state=true;
        if(i<11)context_fault(i);
        if(i==11)attest_ok=false;
        if(i==12)enabled=false;
        if(i==13)machine.ram_size=0x04000000;
        if(i==14)doa3_mm_requested=false;
        if(i==15)fail_read=1;
        assert(!xemu_doa3_kernel_restore(true)&&!xemu_doa3_kernel_ready()&&!writes);faults++;
    }
    /* Known extension text+image cannot be hidden behind a false layout bit,
     * including by supplying a wrong CPU root/privilege context. */
    for(unsigned i=0;i<12;i++) {
        reset();memset(memory+0x04011000,0xcc,4096);doa3_mm_ready_state=true;
        if(i<11)context_fault(i);
        assert(!xemu_doa3_kernel_restore(false)&&!xemu_doa3_kernel_ready()&&!writes);faults++;
    }
    reset();source_owned=false;memset(memory+0x04011000,0xcc,4096);
    assert(xemu_doa3_kernel_restore(false)&&!xemu_doa3_kernel_ready());
    assert(xemu_doa3_mm_init_entry==DOA3_MM_BOOT_ENTRY&&!writes);
    reset();source_owned=true;image_ok=false;
    assert(xemu_doa3_kernel_restore(false)&&!xemu_doa3_kernel_ready()&&!writes);
    reset();doa3_mm_pending_state=true;
    assert(!xemu_doa3_kernel_restore(true)&&!xemu_doa3_kernel_restore(false));
    reset();first_cpu=NULL;assert(!xemu_doa3_kernel_restore(true));first_cpu=&cpu;
    reset();external_result=NGB_HANDOFF_REFUSED;enter(DOA3_MM_BOOT_ENTRY);
    assert(external_prepares==1&&!writes&&!doa3_mm_pending_state&&!doa3_mm_ready_state&&!external_cancels);
    reset();external_result=NGB_HANDOFF_PREPARED;enter(DOA3_MM_BOOT_ENTRY);
    assert(external_prepares==1&&writes==3&&doa3_mm_pending_state);
    enter(DOA3_MM_BOOT_FINISH);
    assert(external_finishes==1&&doa3_mm_ready_state&&!doa3_mm_pending_state&&!stopped);
    reset();external_result=NGB_HANDOFF_PREPARED;cpu.env.regs[R_ESP]=127;enter(DOA3_MM_BOOT_ENTRY);
    assert(external_prepares==1&&external_cancels==1&&!writes&&!doa3_mm_pending_state);
    reset();external_result=NGB_HANDOFF_PREPARED;external_finish_ok=false;
    enter(DOA3_MM_BOOT_ENTRY);enter(DOA3_MM_BOOT_FINISH);
    assert(external_finishes==1&&stopped&&!doa3_mm_ready_state&&!doa3_mm_pending_state);
    printf("PASS actual kernel host adapter:atomic admission,%u injected refusals,pending/retirement,stop-on-bad-finish,typed restore/concealment,4external-handoffcontrols\n",faults);
    return 0;
}
