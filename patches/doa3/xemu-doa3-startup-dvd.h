/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_STARTUP_DVD_H
#define XEMU_DOA3_STARTUP_DVD_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef bool (*Doa3StartupRead)(void *,uint32_t,void *,unsigned);
typedef void (*Doa3StartupWrite)(void *,uint32_t,const void *,unsigned);
typedef struct { uint32_t address; unsigned size; uint8_t bytes[9]; } Doa3StartupIntent;
typedef struct { unsigned count; Doa3StartupIntent writes[5]; } Doa3StartupPlan;
static const struct { uint32_t address; unsigned size; uint8_t original[9],owned[9]; } doa3_startup_sites[]={
{0x9c925,4,{0xa8,0xf8,0x1f,0x0},{0xb4,0xf8,0x1f,0x0}},
{0x9c949,4,{0xc0,0xf8,0x1f,0x0},{0xd0,0xf8,0x1f,0x0}},
{0x9c96c,4,{0x88,0xf8,0x1f,0x0},{0x98,0xf8,0x1f,0x0}},
{0x9dafe,5,{0xa1,0xa0,0x56,0x5e,0x0},{0xe8,0x8f,0xd8,0xf9,0xff}},
{0x3b392,9,{0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90},{0x6a,0x0,0x58,0xa3,0xa0,0x56,0x5e,0x0,0xc3}},
};
static const struct { uint32_t address; unsigned size; uint64_t hash; } doa3_startup_sources[]={
{0x9c840,128,UINT64_C(0x59a193038dc750ee)},
{0x9c8c0,128,UINT64_C(0x8c94f741438b066f)},
{0x9c940,128,UINT64_C(0x770cf2c9b2cc3584)},
{0x9c9c0,128,UINT64_C(0x7e52d831b095f29a)},
{0x9ca40,53,UINT64_C(0x428f05cdaa4b854b)},
{0x9d440,128,UINT64_C(0x2e0ede661866778e)},
{0x9d4c0,128,UINT64_C(0x160ece48148f57a1)},
{0x9d540,128,UINT64_C(0x7607e911fe73a17a)},
{0x9d5c0,128,UINT64_C(0xb0213d3173f1c128)},
{0x9d640,128,UINT64_C(0x47a77a3a68c34248)},
{0x9d6c0,128,UINT64_C(0x5a4fda628f953e17)},
{0x9d740,68,UINT64_C(0x192a7f26edd44ac7)},
{0x9d78c,128,UINT64_C(0x558e59e219c7dbd9)},
{0x9d80c,128,UINT64_C(0x4591527000cfc30c)},
{0x9d88c,26,UINT64_C(0x68d65308a5099c5c)},
{0x9d8b0,20,UINT64_C(0x374e463d1256f750)},
{0x9d8ce,24,UINT64_C(0x0941fba46da1e642)},
{0x9d8f0,67,UINT64_C(0x57785996ad31973d)},
{0x9d93e,128,UINT64_C(0x54b6a3561acb81d2)},
{0x9d9be,128,UINT64_C(0x8bf11c6dddb4826e)},
{0x9da3e,128,UINT64_C(0x458c4d0307ccf96d)},
{0x9dabe,120,UINT64_C(0xe4976d85ccf23842)},
{0x1ff888,84,UINT64_C(0x6ac939facf762243)},
{0x331190,36,UINT64_C(0xb6c0c7601086e5b9)},
{0x202c20,32,UINT64_C(0x10ba6d71b939852b)},
{0x843d3,22,UINT64_C(0xfe51fab6a64b5b4d)},
{0x22308,21,UINT64_C(0x66707c1507ce9f1a)},
{0x3b382,25,UINT64_C(0x71acd9962aff5cc2)},
{0x80203,5,UINT64_C(0xf435c8054e0b0a85)},
{0x807f2,5,UINT64_C(0x99d56777bbb3b3ea)},
{0x82050,5,UINT64_C(0xcdb40572a8fd59f3)},
{0x82172,5,UINT64_C(0x21dce9a83e2084c8)},
{0x8217b,5,UINT64_C(0x130ca72e88005bcf)},
{0x826a1,5,UINT64_C(0x1d17ae16e547fae8)},
{0x826aa,5,UINT64_C(0x51b1f59f99572a19)},
{0x82730,5,UINT64_C(0x643a1d836f5584d4)},
{0x82739,5,UINT64_C(0xcb3beb5df0b27763)},
{0x82875,5,UINT64_C(0x42a0f43c92edc022)},
{0x8287f,5,UINT64_C(0xac97bcd552e54cd2)},
{0x8290e,5,UINT64_C(0x11f2874b9742f72d)},
{0x82917,5,UINT64_C(0x5d0fca284cd18a3b)},
{0x82b69,5,UINT64_C(0xb3da5ec1cfb7dca9)},
{0x82b72,5,UINT64_C(0xbdea1f675af32804)},
{0x82c25,5,UINT64_C(0x5bad34867732fb2d)},
{0x82c2e,5,UINT64_C(0x6cf5ae82d048748f)},
{0x8372e,5,UINT64_C(0xcd8c296d78cb7b56)},
{0x83737,5,UINT64_C(0x4204834770c89331)},
{0x837f6,5,UINT64_C(0xcf0bc71539ae728e)},
{0x837ff,5,UINT64_C(0x75db10fb3744ffa2)},
{0x8397a,5,UINT64_C(0x5d9f7161b733aaa8)},
{0x83983,5,UINT64_C(0xb8118ff5d8ca3eaf)},
{0x83b58,5,UINT64_C(0xe7ee18351f1048c8)},
{0x83b61,5,UINT64_C(0x449177166aa5e287)},
{0x83c99,5,UINT64_C(0x9c99ff4d652eafe2)},
{0x83ca2,5,UINT64_C(0x96b95fdd5936664b)},
{0x83e07,5,UINT64_C(0x6af563a779248425)},
{0x83e10,5,UINT64_C(0xe2e3657345fd2f53)},
{0x840dc,5,UINT64_C(0xdab5c1abe723d2ef)},
{0x840e5,5,UINT64_C(0xf2c3fd875dc4f640)},
{0x9df63,5,UINT64_C(0xd9b61c25026171d2)},
{0x9df68,5,UINT64_C(0xb6386bb822a803a3)},
{0x9e270,5,UINT64_C(0xba96f39a5101abca)},
{0x9e360,5,UINT64_C(0x55947ffe940ee917)},
};

/* Called only before the first game entry, while the guest is stopped. The
 * supplied writer must commit ordinary mapped RAM infallibly after planning.
 * Disabling on a fresh executable performs no writes; runtime toggling is not
 * supported and never removes a retained helper from suspended guest code. */
static inline bool doa3_startup_plan(Doa3StartupRead read,void *opaque,bool enable,Doa3StartupPlan *plan)
{
 uint8_t current[5][9]; bool old=true,owned=true,retained=true;
 plan->count=0;
 uint32_t worker;
 if(!read(opaque,0x5e5688,&worker,4)||worker)return false;
 for(unsigned i=0;i<5;i++) {
  const unsigned n=doa3_startup_sites[i].size;
  if(!read(opaque,doa3_startup_sites[i].address,current[i],n))return false;
  bool o=!memcmp(current[i],doa3_startup_sites[i].original,n);
  bool p=!memcmp(current[i],doa3_startup_sites[i].owned,n);
  old &= o; owned &= p; retained &= i==4?p:o;
 }
 if(!old&&!owned&&!retained)return false;
 for(unsigned i=0;i<sizeof(doa3_startup_sources)/sizeof(doa3_startup_sources[0]);i++) {
  uint8_t bytes[128]; unsigned n=doa3_startup_sources[i].size;uint32_t a=doa3_startup_sources[i].address;
  if(!read(opaque,a,bytes,n))return false;
  for(unsigned s=0;s<5;s++)for(unsigned j=0;j<doa3_startup_sites[s].size;j++) {
   uint32_t p=doa3_startup_sites[s].address+j;
   if(p>=a&&p-a<n)bytes[p-a]=doa3_startup_sites[s].original[j];
  }
  uint64_t h=UINT64_C(14695981039346656037);
  for(unsigned j=0;j<n;j++)h=(h^bytes[j])*UINT64_C(1099511628211);
  if(h!=doa3_startup_sources[i].hash)return false;
 }
 if(!enable||owned)return true;
 /* Complete helper body first, then mounts, final hook last; no guest resume. */
 const unsigned order[5]={4,0,1,2,3};
 for(unsigned k=0;k<5;k++) {unsigned s=order[k],n=doa3_startup_sites[s].size;
  if(memcmp(current[s],doa3_startup_sites[s].owned,n)) {
   Doa3StartupIntent *w=&plan->writes[plan->count++];w->address=doa3_startup_sites[s].address;w->size=n;memcpy(w->bytes,doa3_startup_sites[s].owned,n);
  }
 }
 return true;
}
static inline bool doa3_startup_apply(Doa3StartupRead read,Doa3StartupWrite write,void *opaque,bool enable)
{
 Doa3StartupPlan plan;if(!doa3_startup_plan(read,opaque,enable,&plan))return false;
 for(unsigned i=0;i<plan.count;i++)write(opaque,plan.writes[i].address,plan.writes[i].bytes,plan.writes[i].size);
 return true;
}
#endif
