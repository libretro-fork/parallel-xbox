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
/* Caller-local metadata cache, only while the same no-wait domain is held.
 * Every upper PFN is consumed by the unchanged free/busy partition proof.
 * At most one clipped 4KiB page is fetched through the canonical notified tracker; no
 * payload, physical host pointer or fact survives this attest invocation. */
typedef struct {Doa3ReadyMapTracker*t;uint32_t base;unsigned bytes;uint8_t data[4096];} Doa3ReadyMotionPFNReader;
static inline bool doa3_ready_motion_pfn_read(void*opaque,uint32_t a,void*out,size_t n)
{
 Doa3ReadyMotionPFNReader*r=opaque;
 const uint32_t first=0x83ff0000u+DOA3_UPPER_FIRST_PFN*4u,end=0x83ff0000u+DOA3_UPPER_END_PFN*4u;
 if(n==4&&a>=first&&a<=end-4&&!(a&3)){
  if(!r->bytes||a<r->base||a>r->base+r->bytes-4){
   uint32_t base=a&~4095u,limit=base+4096;if(base<first)base=first;if(limit>end)limit=end;unsigned bytes=limit-base;
   r->bytes=0;
   if(!doa3_ready_motion_upper_read(r->t,base,r->data,bytes))return false;
   r->base=base;r->bytes=bytes;
  }
  memcpy(out,r->data+(a-r->base),4);return true;
 }
 return doa3_ready_motion_upper_size_read(r->t,a,out,n);
}
static inline bool doa3_ready_motion_owner(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o)
{
 Doa3MotionBankPlan recipe;
 Doa3ReadyMotionPFNReader reader={.t=t};
 if(!t||t->failed||t->cpu.ram_bytes!=0x8000000||!o||!o->motion_physical||
    !doa3_kernel_layout_attest(doa3_ready_motion_pfn_read,&reader,o)||
    !doa3_motion_bank_plan(doa3_ready_motion_upper_read,t,0x80000000u+o->motion_physical,&recipe)||recipe.count)return false;
 uint32_t low[4];
 for(unsigned i=0;i<4;i++){uint32_t v;
  if(!doa3_ready_motion_word(t,0x488a28+i*4,&v)||v!=0x80000000u+o->motion_physical+i*0x200000||
     !doa3_ready_motion_word(t,0x4889b8+i*28,&low[i])||(low[i]&4095)||low[i]<0x80001000u||low[i]>0x84000000u-0x298000||
     !doa3_ready_motion_word(t,0x4889bc+i*28,&v)||v!=low[i]+0x200000||
     !doa3_ready_motion_word(t,0x4889c0+i*28,&v)||v!=low[i]+0x218000)return false;
  for(unsigned j=0;j<i;j++)if(doa3_ready_map_overlap(low[i],0x298000,low[j],0x298000))return false;
  uint32_t first=(low[i]-0x80000000u)>>12;
  uint8_t pfns[0x298*4];
  if(!doa3_ready_motion_upper_read(t,0x83ff0000+first*4,pfns,sizeof(pfns)))return false;
  for(unsigned k=0;k<0x298;k++){v=doa3_ready_u32(pfns+k*4);if(
    (v&0xfffff000)!=(first+k)*4096||(v&~UINT32_C(0xfffff260))!=3||!!(v&0x200)!=(k==0x297))return false;}
 }
 return !t->failed;
}
/* A receipt is local proof metadata, never a saved capability. Runtime must
 * keep the SAME nonreentrant held callback domain through consumption; release,
 * ownership mutation, yield or any callback escaping that domain invalidates it.
 * Tracker evidence may grow, and all final map/alias checks still execute. */
typedef struct {
 const Doa3ReadyMapTracker *tracker;uint64_t epoch;Doa3UpperLayout owners;
 uintptr_t ram_host;uint32_t cr3,ram_bytes;Doa3ReadyRead read;Doa3ReadyMapRAM ram;void*opaque;
} Doa3ReadyMotionOwnerReceipt;
static inline bool doa3_ready_motion_owner_attest(Doa3ReadyMapTracker*t,
 const Doa3UpperLayout*o,Doa3ReadyMotionOwnerReceipt*out)
{
 if(!out||!doa3_ready_motion_owner(t,o))return false;
 *out=(Doa3ReadyMotionOwnerReceipt){t,t->cpu.epoch,*o,t->ram_host,t->cpu.cr3,t->cpu.ram_bytes,t->read,t->ram,t->opaque};return true;
}
static inline bool doa3_ready_motion_owner_receipt(Doa3ReadyMapTracker*t,
 const Doa3UpperLayout*o,const Doa3ReadyMotionOwnerReceipt*r)
{
 return t&&!t->failed&&o&&r&&r->tracker==t&&r->epoch&&r->epoch==t->cpu.epoch&&
  r->ram_host==t->ram_host&&r->cr3==t->cpu.cr3&&r->ram_bytes==t->cpu.ram_bytes&&
  r->read==t->read&&r->ram==t->ram&&r->opaque==t->opaque&&
  r->owners.cache_physical==o->cache_physical&&r->owners.motion_physical==o->motion_physical&&
  r->owners.motion_bytes==o->motion_bytes;
}
/* Destination-only proof: source bytes need not exist yet. The zero loan in
 * this result is not a source capability and never authorizes a payload copy.
 * Caller/loading/source provenance and the final callback domain are separate
 * fresh prerequisites at the actual publication boundary. */
static inline bool doa3_ready_motion_destination_plan_owned(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 const Doa3ReadyMotionOwnerReceipt*receipt,
 unsigned bank,unsigned asset,Doa3ReadyMapPlan*out)
{
 const Doa3RetainProfile*profile=doa3_retain_profile(asset);uint32_t global_pa;uintptr_t global_host;
 if(!t||t->failed||!o||!out||bank>=4||!profile||!profile->bytes||profile->bytes>0x200000||!t->count||
    !doa3_ready_motion_owner_receipt(t,o,receipt))return false;
 uint32_t bytes=(profile->bytes+2047u)&~2047u;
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
 uintptr_t host;if(!doa3_ready_map_resolve(t,first,bytes,true,&host))return false;
 Doa3ReadyMapPlan p;memset(&p,0,sizeof(p));p.epoch=t->cpu.epoch;p.count=1;
 p.segments[0]=(Doa3ReadyMapSegment){first,bytes,0,host};
 p.size_store=(Doa3ReadyMapSegment){global_pa,4,UINT32_MAX,global_host};p.size_value=bytes;
 *out=p;return true;
}
static inline bool doa3_ready_motion_destination_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 unsigned bank,unsigned asset,Doa3ReadyMapPlan*out)
{
 const Doa3RetainProfile*profile=doa3_retain_profile(asset);
 if(!t||t->failed||!o||!out||bank>=4||!profile||!profile->bytes||profile->bytes>0x200000||!t->count)return false;
 Doa3ReadyMotionOwnerReceipt receipt;
 return doa3_ready_motion_owner_attest(t,o,&receipt)&&
  doa3_ready_motion_destination_plan_owned(t,o,&receipt,bank,asset,out);
}

/* Keep RAW source validation before ALL guest ownership/translation reads.
 * A decoded vector is never represented by this contiguous RAW loan. */
static inline bool doa3_ready_motion_map_plan_impl(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 const Doa3ReadyMotionOwnerReceipt*receipt,
 unsigned bank,unsigned asset,uint64_t media,uint64_t source_offset,const Doa3ReadyMapLoan*loan,Doa3ReadyMapPlan*out)
{
 const Doa3RetainProfile*profile=doa3_retain_profile(asset);
 if(!t||t->failed||!o||!out||!loan||bank>=4||!profile||!profile->bytes||profile->bytes>0x200000||
    !media||!loan->owner||!loan->host||loan->snapshot!=t->cpu.epoch||loan->media_id!=media||loan->offset!=source_offset||
    loan->bytes!=((profile->bytes+2047u)&~2047u)||loan->bytes>0x200000||loan->host>UINTPTR_MAX-loan->bytes||
    doa3_ready_map_overlap(loan->host,loan->bytes,t->ram_host,t->cpu.ram_bytes)||!t->count)return false;
 Doa3ReadyMapPlan p;
 if(receipt?!doa3_ready_motion_destination_plan_owned(t,o,receipt,bank,asset,&p):
             !doa3_ready_motion_destination_plan(t,o,bank,asset,&p))return false;
 p.loan=*loan;*out=p;return true;
}
static inline bool doa3_ready_motion_map_plan_owned(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 const Doa3ReadyMotionOwnerReceipt*receipt,unsigned bank,unsigned asset,uint64_t media,
 uint64_t source_offset,const Doa3ReadyMapLoan*loan,Doa3ReadyMapPlan*out)
{return receipt&&doa3_ready_motion_map_plan_impl(t,o,receipt,bank,asset,media,source_offset,loan,out);}
static inline bool doa3_ready_motion_map_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 unsigned bank,unsigned asset,uint64_t media,uint64_t source_offset,const Doa3ReadyMapLoan*loan,Doa3ReadyMapPlan*out)
{return doa3_ready_motion_map_plan_impl(t,o,NULL,bank,asset,media,source_offset,loan,out);}
#endif
