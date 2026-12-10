/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_READY_MOTION_MAP_H
#define XEMU_DOA3_READY_MOTION_MAP_H
#include "xemu-doa3-ready-memory.h"
#include "xemu-doa3-kernel-owners.h"
#include "xemu-doa3-motion-bank.h"
#include "xemu-doa3-retain-profiles.h"
/* Read-only proof, same CPU-owner/BQL boundary as the caller/source
 * proof and pinned RAW loan. No initialization, host state import, writes or
 * native consumer retirement is performed. Every proof read is tracked. */
static inline bool doa3_ready_motion_upper_read(void *opaque,uint32_t a,void *out,unsigned n)
{
 Doa3ReadyMapTracker*t=opaque;
 if(!n||a>UINT32_MAX-(n-1))return false;
 /* Kernel and native PFN database MUST be genuine physical aliases. The
  * self-PD view is also bound to the actual CR3 frame, never a fake mirror. */
 for(unsigned off=0;off<n;){uint32_t va=a+off,pa;unsigned k=4096-(va&4095);if(k>n-off)k=n-off;
  if(!doa3_ready_map_translate(t,va,false,&pa))return false;
  if((va>=0x80000000u&&va<0x88000000u&&pa!=va-0x80000000u)||
     (va>=0xc0300000u&&va<0xc0301000u&&pa!=0xf000+(va&4095)))return false;
  off+=k;
 }
 return doa3_ready_map_virtual(t,a,out,n);
}
static inline bool doa3_ready_motion_upper_size_read(void*o,uint32_t a,void*b,size_t n)
{return n&&n<=UINT_MAX&&doa3_ready_motion_upper_read(o,a,b,(unsigned)n);}
static inline bool doa3_ready_motion_word(Doa3ReadyMapTracker*t,uint32_t a,uint32_t*v)
{return doa3_ready_word(doa3_ready_motion_upper_read,t,a,4,v);}
static inline bool doa3_ready_motion_owner(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o)
{
 Doa3MotionBankPlan recipe;
 if(!t||t->failed||t->cpu.ram_bytes!=0x8000000||!o||!o->motion_physical||
    !doa3_kernel_layout_attest(doa3_ready_motion_upper_size_read,t,o)||
    !doa3_motion_bank_plan(doa3_ready_motion_upper_read,t,0x80000000u+o->motion_physical,&recipe)||recipe.count)return false;
 uint32_t low[4];
 for(unsigned i=0;i<4;i++){uint32_t v;
  if(!doa3_ready_motion_word(t,0x488a28+i*4,&v)||v!=0x80000000u+o->motion_physical+i*0x200000||
     !doa3_ready_motion_word(t,0x4889b8+i*28,&low[i])||(low[i]&4095)||low[i]<0x80001000u||low[i]>0x84000000u-0x298000||
     !doa3_ready_motion_word(t,0x4889bc+i*28,&v)||v!=low[i]+0x200000||
     !doa3_ready_motion_word(t,0x4889c0+i*28,&v)||v!=low[i]+0x218000)return false;
  for(unsigned j=0;j<i;j++)if(doa3_ready_map_overlap(low[i],0x298000,low[j],0x298000))return false;
  uint32_t first=(low[i]-0x80000000u)>>12;
  for(unsigned k=0;k<0x298;k++)if(!doa3_ready_motion_word(t,0x83ff0000+(first+k)*4,&v)||
    (v&0xfffff000)!=(first+k)*4096||(v&~UINT32_C(0xfffff260))!=3||!!(v&0x200)!=(k==0x297))return false;
 }
 return !t->failed;
}
/* media/source_offset come from the mandatory fresh Stage source attestor;
 * this mapping proof cannot itself establish DVD namespace/media identity.
 * Runtime must also establish exact native main-call/loading frame, unchanged
 * post-retain PC/SP, !retain_pending and motion lifecycle readiness. */
static inline bool doa3_ready_motion_map_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 unsigned bank,unsigned asset,uint64_t media,uint64_t source_offset,const Doa3ReadyMapLoan*loan,Doa3ReadyMapPlan*out)
{
 const Doa3RetainProfile*profile=doa3_retain_profile(asset);uint32_t global_pa;uintptr_t global_host;
 if(!t||t->failed||!o||!out||!loan||bank>=4||!profile||!profile->bytes||profile->bytes>0x200000||
    !media||!loan->owner||!loan->host||loan->snapshot!=t->cpu.epoch||loan->media_id!=media||loan->offset!=source_offset||
    loan->bytes!=((profile->bytes+2047u)&~2047u)||loan->bytes>0x200000||loan->host>UINTPTR_MAX-loan->bytes||
    doa3_ready_map_overlap(loan->host,loan->bytes,t->ram_host,t->cpu.ram_bytes)||!t->count||
    !doa3_ready_motion_owner(t,o))return false;
 uint32_t first=o->motion_physical+bank*0x200000,va=0x80000000u+first;
 /* Whole selected bank, not merely the requested prefix, is an exact RW
  * canonical native owner. Collect ALL translator pages before alias tests. */
 for(unsigned off=0;off<0x200000;off+=4096){uint32_t pa;uintptr_t host;
  if(!doa3_ready_map_translate(t,va+off,true,&pa)||pa!=first+off||!doa3_ready_map_resolve(t,pa,4096,true,&host))return false;
 }
 if(!doa3_ready_map_translate(t,0x4a10c0,true,&global_pa)||
    !doa3_ready_map_resolve(t,global_pa,4,true,&global_host))return false;
 Doa3ReadyMapOwner excluded[6];unsigned count=0;
 excluded[count++]=(Doa3ReadyMapOwner){0x4000000,0x12000};
 for(unsigned i=0;i<4;i++)if(i!=bank)excluded[count++]=(Doa3ReadyMapOwner){o->motion_physical+i*0x200000,0x200000};
 if(o->motion_bytes>0x800000)excluded[count++]=(Doa3ReadyMapOwner){o->motion_physical+0x800000,o->motion_bytes-0x800000};
 if(o->cache_physical)excluded[count++]=(Doa3ReadyMapOwner){o->cache_physical,0x1010000};
 if(doa3_ready_map_overlap(global_pa,4,first,0x200000))return false;
 for(unsigned i=0;i<count;i++)if(doa3_ready_map_overlap(first,0x200000,excluded[i].physical,excluded[i].bytes)||
   doa3_ready_map_overlap(global_pa,4,excluded[i].physical,excluded[i].bytes))return false;
 for(unsigned i=0;i<t->count;i++){const Doa3ReadyMapProtected*q=&t->protected_pages[i];
  if(doa3_ready_map_overlap(first,0x200000,q->physical,4096)||
    ((global_pa&~4095u)==q->physical&&(q->role!=2||q->va!=0x4a1000)))return false;
 }
 uintptr_t host;if(!doa3_ready_map_resolve(t,first,loan->bytes,true,&host))return false;
 Doa3ReadyMapPlan p;memset(&p,0,sizeof(p));p.epoch=t->cpu.epoch;p.loan=*loan;p.count=1;
 p.segments[0]=(Doa3ReadyMapSegment){first,loan->bytes,0,host};
 p.size_store=(Doa3ReadyMapSegment){global_pa,4,UINT32_MAX,global_host};p.size_value=loan->bytes;
 *out=p;return true;
}
#endif
