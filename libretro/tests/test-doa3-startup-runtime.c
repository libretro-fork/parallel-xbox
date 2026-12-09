/* SPDX-License-Identifier: GPL-2.0-or-later */
#define XEMU_DOA3_STARTUP_DVD_H
#define XEMU_DOA3_FAST_IO_H
#define DOA3_STARTUP_RUNTIME_TEST
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdlib.h>
#define MIN(a,b) ((a)<(b)?(a):(b))
#define HF_CPL_MASK 3
#define R_CS 0
#define R_ESP 4
#define DOA3_STARTUP_ENTRY 0x1651a5u
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define g_assert assert
#define info_report(...) ((void)0)
typedef int MemTxResult;
typedef struct {uint32_t hflags,cr[4],regs[8];struct {uint32_t base;}segs[6];} CPUX86State;
typedef struct {CPUX86State env;} CPUState;
#define X86_CPU(c) (c)
static uint8_t memory[16*1024*1024];static int address_space_memory;
static unsigned reads,translations,writes,fail_read,fail_translate;
static uint32_t alias_va,alias_pa,invalid_pa;static bool many_pages,probe_ok=true;
static uint32_t ldl_le_p(const void*p){uint32_t n;memcpy(&n,p,4);return n;}
static bool physical_read(uint32_t pa,void*p,unsigned n){if(++reads==fail_read||pa+n>sizeof memory||(pa&~4095u)==invalid_pa)return false;memcpy(p,memory+pa,n);return true;}
static bool translate(CPUX86State*e,uint32_t va,bool wr,uint32_t*pa){(void)e;(void)wr;if(++translations==fail_translate)return false;*pa=(va&~4095u)==alias_va?alias_pa+(va&4095):va;return *pa<sizeof memory;}
static MemTxResult address_space_write(void*as,uint32_t pa,int attr,const void*p,unsigned n){(void)as;(void)attr;assert(pa+n<=sizeof memory);writes++;memcpy(memory+pa,p,n);return 0;}
static bool doa3_startup_probe(const void*h,unsigned n,const void*c,unsigned m){(void)h;(void)n;(void)c;(void)m;return probe_ok;}
typedef struct {uint32_t address;unsigned size;uint8_t bytes[9];}Doa3StartupIntent;
typedef struct {unsigned count;Doa3StartupIntent writes[5];}Doa3StartupPlan;
static const uint32_t sites[]={0x3b392,0x9c925,0x9c949,0x9c96c,0x9dafe};
static bool doa3_startup_plan(bool(*read)(void*,uint32_t,void*,unsigned),void*o,bool enable,Doa3StartupPlan*p){assert(enable);p->count=5;uint8_t b[9];for(unsigned i=0;i<5;i++){if(!read(o,sites[i],b,9))return false;p->writes[i].address=sites[i];p->writes[i].size=i==0?9:i==4?5:4;memset(p->writes[i].bytes,0xcc,p->writes[i].size);}if(many_pages)for(unsigned i=0;i<70;i++)if(!read(o,0x200000+4096*i,b,1))return false;return true;}
#include "../../patches/doa3/xemu-doa3-startup-runtime.inc"
static CPUState cpu;
static void reset(void){memset(memory,0,sizeof memory);memset(&cpu,0,sizeof cpu);cpu.env.cr[3]=0xf000;cpu.env.regs[R_ESP]=0x700010;for(unsigned i=0;i<1024;i++){uint32_t pde=0xe003;memcpy(memory+0xf000+4*i,&pde,4);}reads=translations=writes=fail_read=fail_translate=0;alias_va=alias_pa=invalid_pa=~0u;many_pages=false;probe_ok=true;}
static void refused(void){assert(!doa3_startup_entry_apply(&cpu));assert(!writes);}
int main(void){reset();assert(doa3_startup_entry_apply(&cpu)&&writes==5);unsigned nr=reads,nt=translations,cases=0;
 for(unsigned i=1;i<=nr;i++){reset();fail_read=i;refused();cases++;}
 for(unsigned i=1;i<=nt;i++){reset();fail_translate=i;refused();cases++;}
 for(unsigned i=0;i<5;i++)for(unsigned j=0;j<5;j++)if((sites[i]&~4095u)!=(sites[j]&~4095u)){reset();alias_va=sites[i]&~4095u;alias_pa=sites[j]&~4095u;refused();cases++;}
 for(unsigned i=0;i<5;i++)for(unsigned k=0;k<5;k++){reset();alias_va=sites[i]&~4095u;const uint32_t targets[]={0xf000,0xe000,0x700000,0x6ff000,DOA3_STARTUP_ENTRY&~4095u};alias_pa=targets[k];refused();cases++;}
 reset();cpu.env.hflags=3;refused();reset();cpu.env.segs[0].base=1;refused();reset();cpu.env.regs[R_ESP]=23;refused();reset();probe_ok=false;refused();reset();many_pages=true;refused();
 reset();invalid_pa=sites[0]&~4095u;refused();
 /* Same physical page cannot identify two distinct source VAs. */
 reset();Doa3StartupMemory m={.cpu=&cpu};uint8_t b[2];assert(startup_read(&m,0x800000,b,1));alias_va=0x801000;alias_pa=0x800000;assert(!startup_read(&m,0x801000,b,1));
 reset();m=(Doa3StartupMemory){.cpu=&cpu};assert(startup_read(&m,0x800000,b,1));alias_va=0x800000;alias_pa=0x801000;assert(!startup_read(&m,0x800000,b,1));
 reset();m=(Doa3StartupMemory){.cpu=&cpu};assert(!startup_read(&m,UINT32_MAX,b,2));
 printf("PASS startup host mapping/alias/stack/page-table atomic preflight (%u injected faults)\n",cases+9);return 0;}
