/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../patches/doa3/xemu-doa3-ready-memory.h"
#include "../../patches/doa3/xemu-doa3-kernel-owners.h"
#include "../../patches/doa3/xemu-doa3-motion-bank.h"
/* Asset-free composition fixture: existing kernel/source helpers are tested
 * independently; their seam here still reads through the actual owner reader.
 * Private native-state validation additionally runs the unmodified helpers. */
static bool kernel_ok=true,recipe_ok=true;static unsigned recipe_count,kernel_calls;
static bool kernel_fixture(Doa3UpperRead r,void*p,const Doa3UpperLayout*o)
{uint32_t v;kernel_calls++;return kernel_ok&&doa3_kernel_layout_valid(o)&&o->motion_physical==0x6000000&&o->motion_bytes==0x9b3000&&doa3_boot_word(r,p,0x83ff0000,&v)&&doa3_boot_word(r,p,0xc0300800,&v);}
static bool recipe_fixture(Doa3MotionBankRead r,void*p,uint32_t a,Doa3MotionBankPlan*out)
{uint8_t b;out->count=recipe_count;return recipe_ok&&a==0x86000000&&r(p,0x81c00,&b,1);}
#define doa3_kernel_layout_attest kernel_fixture
#define doa3_motion_bank_plan recipe_fixture
#ifndef READY_MOTION_MAP_HEADER
#define READY_MOTION_MAP_HEADER "../../patches/doa3/xemu-doa3-ready-motion-map.h"
#endif
#include READY_MOTION_MAP_HEADER
#include "data/doa3-ready-motion-map-raw-reference.h"
static uint8_t*ram;static unsigned checks;static uint32_t deny=UINT32_MAX,badhost=UINT32_MAX,fail=UINT32_MAX;
static uint64_t transcript;
static void event(uint32_t tag,uint32_t a,unsigned n,bool w){const uint32_t words[]={tag,a,n,w};for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++)transcript=(transcript^(uint8_t)(words[i]>>(j*8)))*UINT64_C(1099511628211);}
static void put(uint32_t a,uint32_t v){for(unsigned i=0;i<4;i++)ram[a+i]=v>>(i*8);}
static uint32_t get(uint32_t a){return doa3_boot_u32(ram+a);}
static bool read_pa(void*p,uint32_t a,void*out,unsigned n){(void)p;event(1,a,n,false);if((uint64_t)a+n>0x8000000||(a<=fail&&(uint64_t)a+n>fail))return false;memcpy(out,ram+a,n);return true;}
static bool resolve(void*p,uint32_t a,unsigned n,bool w,uintptr_t*h){(void)p;event(2,a,n,w);if((uint64_t)a+n>0x8000000||(a<=deny&&(uint64_t)a+n>deny))return false;*h=0x10000000u+a+((a&~4095u)==badhost?4096:0);return true;}
static Doa3ReadyMapCPU cpu={0x80010031,0xf000,0x10,2,0,0,32,0x8000000,11};
static Doa3UpperLayout layout={0,0x6000000,0x9b3000};
static Doa3ReadyMapLoan loan={0x30000000,(void*)1,22,11,0x200000,0};
static void setup(void){memset(ram,0,0x8000000);for(unsigned i=0;i<32;i++){put(0xf000+i*4,i*0x400000+0x83);put(0xf800+i*4,i*0x400000+0x83);}put(0xfc00,0xf003);
 for(unsigned i=0;i<4;i++){uint32_t low=0x1000000+i*0x300000;put(0x488a28+i*4,0x86000000+i*0x200000);put(0x4889b8+i*28,0x80000000+low);put(0x4889bc+i*28,0x80200000+low);put(0x4889c0+i*28,0x80218000+low);for(unsigned k=0;k<0x298;k++)put(0x3ff0000+((low>>12)+k)*4,low+k*4096+3+(k==0x297?0x200:0));}
 kernel_ok=recipe_ok=true;recipe_count=0;deny=badhost=fail=UINT32_MAX;loan=(Doa3ReadyMapLoan){0x30000000,(void*)1,22,11,0x200000,0};layout=(Doa3UpperLayout){0,0x6000000,0x9b3000};}
static bool track(Doa3ReadyMapTracker*t){uint8_t b[4];return doa3_ready_map_init(t,&cpu,read_pa,resolve,NULL,0x10000000)&&doa3_ready_map_virtual(t,0x7e720,b,4)&&doa3_ready_map_virtual(t,0x4a10c0,b,4)&&doa3_ready_map_virtual(t,0x2000000,b,4);}
static void check(unsigned bank,unsigned asset,bool expected){Doa3ReadyMapTracker t,reference;Doa3ReadyMapPlan p,old,r;memset(&p,0xa5,sizeof(p));memcpy(&old,&p,sizeof(p));r=p;transcript=UINT64_C(14695981039346656037);bool ok=track(&t)&&doa3_ready_motion_map_plan(&t,&layout,bank,asset,22,0x200000,&loan,&p);uint64_t digest=transcript;transcript=UINT64_C(14695981039346656037);bool prior=track(&reference)&&reference_raw_plan(&reference,&layout,bank,asset,22,0x200000,&loan,&r);(void)digest;assert(ok==prior&&!memcmp(&p,&r,sizeof(p)));/* Bulk metadata calls deliberately change failed-proof read prefixes. */if(ok)assert(t.count==reference.count&&!memcmp(t.protected_pages,reference.protected_pages,t.count*sizeof(t.protected_pages[0])));assert(ok==expected);if(!ok)assert(!memcmp(&p,&old,sizeof(p)));else{assert(p.count==1&&p.segments[0].physical==layout.motion_physical+bank*0x200000&&p.segments[0].bytes==loan.bytes&&p.size_value==loan.bytes&&p.size_store.physical==0x4a10c0&&p.loan.owner==loan.owner);}checks++;}
int main(void){ram=calloc(1,0x8000000);assert(ram);setup();
 for(unsigned i=0;i<sizeof(doa3_retain_profiles)/sizeof(doa3_retain_profiles[0]);i++){loan.bytes=(doa3_retain_profiles[i].bytes+2047)&~2047u;for(unsigned b=0;b<4;b++)check(b,doa3_retain_profiles[i].id,true);}
 loan.bytes=(doa3_retain_profile(262)->bytes+2047)&~2047u;check(0,262,true);
 kernel_ok=false;check(0,262,false);kernel_ok=true;recipe_ok=false;check(0,262,false);recipe_ok=true;recipe_count=3;check(0,262,false);recipe_count=0;
 for(unsigned i=0;i<4;i++){uint32_t a=0x488a28+i*4,v=get(a);put(a,v+4096);check(0,262,false);put(a,v);a=0x4889b8+i*28;v=get(a);put(a,v+4096);check(0,262,false);put(a,v);for(unsigned k=0;k<0x298;k++){a=0x3ff0000+(0x1000+i*0x300+k)*4;v=get(a);put(a,v^0x200);check(0,262,false);put(a,v);}}
 for(unsigned b=0;b<4;b++)for(unsigned k=0;k<512;k++){deny=0x6000000+b*0x200000+k*4096;check(b,262,false);deny=UINT32_MAX;badhost=0x6000000+b*0x200000+k*4096;check(b,262,false);badhost=UINT32_MAX;}
 /* Exact kernel aliases and actual self-directory cannot be fake mirrors. */
 put(0xf83c,0x130003);for(unsigned i=0;i<1024;i++)put(0x130000+i*4,0x3c00000+i*4096+3);put(0x130000+0x3f0*4,0x2000003);check(0,262,false);put(0xf83c,0x3c00083);
 put(0xfc00,0x140003);put(0x140000+0x300*4,0x150003);check(0,262,false);put(0xfc00,0xf003);
 loan.bytes++;check(0,262,false);loan.bytes--;loan.snapshot++;check(0,262,false);loan.snapshot--;loan.owner=NULL;check(0,262,false);loan.owner=(void*)1;loan.host=0x16000000;check(0,262,false);loan.host=0x30000000;check(4,262,false);check(0,9999,false);
 /* Fresh protected source/PTE/stack evidence inside selected bank refuses. */
 Doa3ReadyMapTracker t;Doa3ReadyMapPlan p;uint8_t v;assert(track(&t));assert(doa3_ready_map_physical(&t,0x6001000,&v,1));assert(!doa3_ready_motion_map_plan(&t,&layout,0,262,22,0x200000,&loan,&p));checks++;
 /* Selected bank ordinary 4K translations: every page must be present/RW
  * and physically exact; its own PT cannot alias destination payload. */
 put(0xf860,0x180003);for(unsigned i=0;i<1024;i++)put(0x180000+i*4,0x6000000+i*4096+3);
 for(unsigned k=0;k<512;k++){uint32_t a=0x180000+k*4,old=get(a);const uint32_t masks[]={1,2,0x1000};for(unsigned j=0;j<3;j++){put(a,old^masks[j]);check(0,262,false);put(a,old);}}
 check(0,262,true);
 put(0xf860,0x6000003);for(unsigned i=0;i<1024;i++)put(0x6000000+i*4,0x6000000+i*4096+3);check(0,262,false);put(0xf860,0x6000083);
 /* The size DWORD must not alias code, stack, selected/other bank, retained
  * canonical storage, bookkeeping, or its own translation table. */
 put(0xf004,0x190003);for(unsigned i=0;i<1024;i++)put(0x190000+i*4,0x400000+i*4096+3);
 const uint32_t aliases[]={0x7e000,0x2000000,0x6000000,0x6200000,0x6800000,0x4000000,0x190000};
 for(unsigned i=0;i<sizeof(aliases)/sizeof(aliases[0]);i++){put(0x190000+0xa1*4,aliases[i]+3);check(0,262,false);}put(0xf004,0x400083);
 loan.media_id++;check(0,262,false);loan.media_id--;loan.offset++;check(0,262,false);loan.offset--;
 layout.cache_physical=0x6100000;check(0,262,false);layout.cache_physical=0;
 puts("upper motion mapping/profile/owner composition controls PASS");printf("checks=%u\n",checks);free(ram);return 0;}
