/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Frozen pre-extraction RAW mapper. No git-history dependency in CI. */
#include "doa3-ready-motion-owner-reference.h"
static inline bool reference_raw_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,
 unsigned bank,unsigned asset,uint64_t media,uint64_t source_offset,const Doa3ReadyMapLoan*loan,Doa3ReadyMapPlan*out)
{
 const Doa3RetainProfile*profile=doa3_retain_profile(asset);uint32_t global_pa;uintptr_t global_host;
 if(!t||t->failed||!o||!out||!loan||bank>=4||!profile||!profile->bytes||profile->bytes>0x200000||
    !media||!loan->owner||!loan->host||loan->snapshot!=t->cpu.epoch||loan->media_id!=media||loan->offset!=source_offset||
    loan->bytes!=((profile->bytes+2047u)&~2047u)||loan->bytes>0x200000||loan->host>UINTPTR_MAX-loan->bytes||
    doa3_ready_map_overlap(loan->host,loan->bytes,t->ram_host,t->cpu.ram_bytes)||!t->count||
    !reference_motion_owner(t,o))return false;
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
