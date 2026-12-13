/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Production NGB entry code and shared production mapper against private XBE. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/ngb/xemu-ngb-fast-io.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define HF_CPL_MASK 3
#define R_CS 0
#define R_ESP 4
#define DOA3_EXPANSION_ENTRY 0x1651a5u
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define g_assert assert
#define info_report(...) ((void)0)
typedef int MemTxResult;
typedef struct {uint32_t hflags,cr[4],regs[8];struct {uint32_t base;}segs[6];} CPUX86State;
typedef struct {CPUX86State env;} CPUState;
#define X86_CPU(c) (c)
#define RAM_BYTES 0x1000000u
static uint8_t memory[RAM_BYTES],pristine[RAM_BYTES];
static int address_space_memory;
static unsigned reads,translations,writes,ram_checks,fail_read,fail_translate,fail_ram;
static uint32_t alias_va,alias_pa;
static bool late_alias,plan_done;
static unsigned malformed;
static CPUState cpu;
static uint32_t ldl_le_p(const void *p){uint32_t v;memcpy(&v,p,4);return v;}
static bool physical_read(uint32_t pa,void *out,unsigned size)
{
    if(++reads==fail_read||pa>RAM_BYTES||size>RAM_BYTES-pa)return false;
    memcpy(out,memory+pa,size);return true;
}
static bool physical_ram(uint32_t pa,unsigned size)
{
    return ++ram_checks!=fail_ram&&pa<=RAM_BYTES&&size<=RAM_BYTES-pa;
}
static bool translate(CPUX86State *e,uint32_t va,bool wr,uint32_t *pa)
{
    (void)e;(void)wr;if(++translations==fail_translate)return false;
    *pa=((!late_alias||plan_done)&&(va&~4095u)==alias_va)?alias_pa+(va&4095):va;
    return *pa<RAM_BYTES;
}
static MemTxResult address_space_write(void *space,uint32_t pa,int attr,const void *data,unsigned size)
{
    (void)space;(void)attr;assert(pa<=RAM_BYTES&&size<=RAM_BYTES-pa);
    writes++;memcpy(memory+pa,data,size);return MEMTX_OK;
}
static bool xemu_doa3_expansion_probe(const void *h,unsigned hn,const void *c,unsigned cn)
{(void)h;(void)hn;(void)c;(void)cn;return false;}
#include "../../patches/doa3/xemu-doa3-startup-runtime.inc"
#ifdef NGB_RUNTIME_PUBLIC_FIXTURE
/* Own synthetic identity and intents: this mode does not qualify game bytes. */
static bool public_probe(const uint8_t *h,unsigned hn,const uint8_t *c,unsigned cn)
{return hn>=0x178&&cn>=0x1dc&&h[0]==0x4e&&c[8]==0x7d;}
static bool public_plan(NgbFastIoRead read,void *opaque,bool enable,NgbFastIoPlan *plan)
{
    uint8_t sentinel,bytes[NGB_FAST_IO_BYTES];bool original=true,owned=true;plan->count=0;
    if(!enable)return true;
    if(!read(opaque,0x500000,&sentinel,1)||sentinel!=0x5a)return false;
    for(unsigned i=0;i<NGB_FAST_IO_SITES;i++){
        unsigned n=ngb_fast_io_sites[i].size;
        if(!read(opaque,ngb_fast_io_sites[i].address,bytes,n))return false;
        original&=!memcmp(bytes,ngb_fast_io_sites[i].original,n);
        owned&=!memcmp(bytes,ngb_fast_io_sites[i].owned,n);
    }
    if(!original&&!owned)return false;
    if(owned)return true;
    for(unsigned i=0;i<NGB_FAST_IO_SITES;i++){
        NgbFastIoIntent *p=&plan->writes[plan->count++];
        p->address=ngb_fast_io_sites[i].address;p->size=ngb_fast_io_sites[i].size;
        memcpy(p->bytes,ngb_fast_io_sites[i].owned,p->size);
    }
    return true;
}
#endif
static bool instrumented_plan(NgbFastIoRead read,void *opaque,bool enable,NgbFastIoPlan *plan)
{
#ifdef NGB_RUNTIME_PUBLIC_FIXTURE
    if(!public_plan(read,opaque,enable,plan))return false;
#else
    if(!ngb_fast_io_plan(read,opaque,enable,plan))return false;
#endif
    plan_done=true;
    if(malformed==1)plan->writes[0].size=0;
    if(malformed==2)plan->writes[0].size=NGB_FAST_IO_BYTES+1;
    if(malformed==3){plan->writes[0].address=0x31cfff;plan->writes[0].size=2;}
    if(malformed==4)plan->writes[1].address=plan->writes[0].address;
    if(malformed==5)plan->count=NGB_FAST_IO_SITES+1;
    if(malformed==6)plan->writes[0].bytes[0]^=1;
    if(malformed==7)plan->writes[0].address+=4096;
    if(malformed==8)plan->count=NGB_FAST_IO_SITES-1;

    return true;
}
#define ngb_fast_io_plan instrumented_plan
#ifdef NGB_RUNTIME_PUBLIC_FIXTURE
#define ngb_fast_io_probe public_probe
#endif
#include "../../patches/ngb/xemu-ngb-fast-io-runtime.inc"
#undef ngb_fast_io_plan
#ifdef NGB_RUNTIME_PUBLIC_FIXTURE
#undef ngb_fast_io_probe
#endif
static void reset(void)
{
    memcpy(memory,pristine,sizeof(memory));memset(&cpu,0,sizeof(cpu));
    cpu.env.cr[3]=0xf000;cpu.env.regs[R_ESP]=0x700010;
    for(unsigned i=0;i<1024;i++){uint32_t pde=0xe003;memcpy(memory+0xf000+4*i,&pde,4);}
    reads=translations=writes=ram_checks=fail_read=fail_translate=fail_ram=0;
    alias_va=alias_pa=UINT32_MAX;late_alias=plan_done=false;malformed=0;
}
static void refused(void){assert(!ngb_fast_io_entry_apply(&cpu));assert(!writes);}
static void file_read(FILE *f,uint32_t offset,void *out,unsigned size)
{assert(!fseek(f,(long)offset,SEEK_SET));assert(fread(out,1,size,f)==size);}
int main(int argc,char **argv)
{
#ifdef NGB_RUNTIME_PUBLIC_FIXTURE
    assert(argc==1);(void)argv;pristine[0x10000]=0x4e;pristine[0x1018c]=0x7d;pristine[0x500000]=0x5a;
    for(unsigned i=0;i<NGB_FAST_IO_SITES;i++)memcpy(pristine+ngb_fast_io_sites[i].address,ngb_fast_io_sites[i].original,ngb_fast_io_sites[i].size);
#else
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
    uint8_t header[0x178],section[56];file_read(f,0,header,sizeof(header));
    uint32_t count=ngb_io_u32(header+0x11c),table=ngb_io_u32(header+0x120)-0x10000;
    assert(count==16);file_read(f,0,pristine+0x10000,ngb_io_u32(header+0x108));
    for(unsigned i=0;i<count;i++){
        file_read(f,table+56*i,section,sizeof(section));
        uint32_t va=ngb_io_u32(section+4),raw=ngb_io_u32(section+12),size=ngb_io_u32(section+16);
        assert(va<=RAM_BYTES&&size<=RAM_BYTES-va);file_read(f,raw,pristine+va,size);
    }
    fclose(f);
#endif
    (void)doa3_startup_entry_apply;(void)file_read;
    reset();assert(ngb_fast_io_entry_apply(&cpu)&&writes==NGB_FAST_IO_SITES);
    unsigned nr=reads,nt=translations,nm=ram_checks,cases=0;
    for(unsigned i=1;i<=nr;i++){reset();fail_read=i;refused();cases++;}
    for(unsigned i=1;i<=nt;i++){reset();fail_translate=i;refused();cases++;}
    for(unsigned i=1;i<=nm;i++){reset();fail_ram=i;refused();cases++;}
    /* Alias failures at publication, after pristine source fingerprints passed. */
    const uint32_t protected[]={0xf000,0xe000,0x700000,0x6ff000,NGB_FAST_IO_ENTRY&~4095u,0x800000};
    const uint32_t pages[]={0x31c000,0x31d000,0x31f000,0x302000,0x303000,0x414000,0x334000,0x16b000,0x17b000,0x188000};
    for(unsigned i=0;i<sizeof(pages)/sizeof(pages[0]);i++)
        for(unsigned j=0;j<sizeof(protected)/sizeof(protected[0]);j++){
            reset();late_alias=true;alias_va=pages[i];alias_pa=protected[j];refused();assert(plan_done);cases++;
        }
    reset();late_alias=true;alias_va=0x31c000;alias_pa=0x600000;refused();assert(plan_done);
    reset();cpu.env.hflags=3;refused();reset();cpu.env.segs[R_CS].base=1;refused();
    reset();cpu.env.regs[R_ESP]=23;refused();reset();memory[0x1018c]^=1;refused();
    reset();memory[0x303430]^=1;refused();
    for(unsigned i=1;i<=8;i++){reset();malformed=i;refused();assert(plan_done);}
    /* Shared mapper ownership: source aliases, remapping, overflow and budgets. */
    reset();Doa3StartupMemory m={.cpu=&cpu};uint8_t b[2];
    assert(startup_read(&m,0x800000,b,1));alias_va=0x801000;alias_pa=0x800000;
    assert(!startup_read(&m,0x801000,b,1));
    reset();m=(Doa3StartupMemory){.cpu=&cpu};assert(startup_read(&m,0x800000,b,1));
    alias_va=0x800000;alias_pa=0x801000;assert(!startup_read(&m,0x800000,b,1));
    reset();m=(Doa3StartupMemory){.cpu=&cpu};assert(!startup_read(&m,UINT32_MAX,b,2));
    reset();m=(Doa3StartupMemory){.cpu=&cpu};
    for(unsigned i=0;i<64;i++)assert(startup_read(&m,0x800000+i*4096,b,1));
    assert(!startup_read(&m,0x840000,b,1));
    reset();m=(Doa3StartupMemory){.cpu=&cpu};
    for(unsigned i=0;i<64;i++)assert(startup_table(&m,0x100000+i*4096));
    assert(!startup_table(&m,0x140000));
    /* Re-entry to an owned image is read-only; a fresh reset plans anew. */
    reset();assert(ngb_fast_io_entry_apply(&cpu)&&writes==NGB_FAST_IO_SITES);writes=0;
    assert(ngb_fast_io_entry_apply(&cpu)&&!writes);
    reset();assert(ngb_fast_io_entry_apply(&cpu)&&writes==NGB_FAST_IO_SITES);
#ifdef NGB_RUNTIME_PUBLIC_FIXTURE
    printf("PASS NGB public production runtime/shared mapper with synthetic identity/intents: %u injected faults, protected aliases, intent bounds, source generations, budgets, owned/reset\n",cases+14);
#else
    printf("PASS NGB production runtime/shared mapper: %u injected faults, protected aliases, intent bounds, source generations, budgets, owned/reset\n",cases+14);
#endif
    return 0;
}
