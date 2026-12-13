/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Fresh native BIN ownership and map-only alias evidence. No payload reads. */
#ifndef XEMU_DOA3_FILE_BIN_OWNER_H
#define XEMU_DOA3_FILE_BIN_OWNER_H
#include "xemu-doa3-ready-motion-map.h"
#include "xemu-doa3-file-memory.h"
/* Caller passes fresh terminal/source/thread/stack evidence at initial/entry.
 * Return passes existing saved numerical segments plus fresh return proof;
 * append_range=false never skips fresh owner/map/alias checks. */
static inline bool doa3_file_bin_owner(Doa3ReadyMapTracker*t,
 const Doa3UpperLayout*owners,unsigned bank,unsigned asset,uint32_t destination,
 NonmotionMemoryProof*p,bool append_range)
{
 if(!t||t->failed||!owners||!p||bank>=4||(asset!=292&&asset!=612)||
  p->count>NMM_MAX||!t->cpu.epoch||p->epoch!=t->cpu.epoch)return false;
 Doa3ReadyMotionOwnerReceipt receipt;NonmotionMemoryProof q=*p;uint32_t low,bin;
 const unsigned rounded=asset==292?77824u:75776u;
 if(!doa3_ready_motion_owner_attest(t,owners,&receipt)||
  !doa3_ready_motion_word(t,0x4889b8+bank*28,&low)||
  !doa3_ready_motion_word(t,0x4889bc+bank*28,&bin)||
  bin!=low+0x200000||bin!=destination)return false;
 const uint32_t first=bin-0x80000000u;
 for(unsigned off=0;off<0x18000;off+=4096){uint32_t pa;uintptr_t host;
  if(!doa3_ready_map_translate(t,bin+off,true,&pa)||pa!=first+off||
   !doa3_ready_map_resolve(t,pa,4096,true,&host))return false;
 }
 /* All owner11 segments must be genuine selected BIN map-only bytes. */
 for(unsigned i=0;i<q.count;i++){
  const NonmotionMemorySegment*v=&q.segments[i];
  if(v->owner==11){if(v->write||v->source||v->va<bin||
    (uint64_t)v->va+v->bytes>(uint64_t)bin+0x18000||v->pa!=v->va-0x80000000u)return false;}
  else if(doa3_ready_map_overlap(first,0x18000,v->pa,v->bytes))return false;
 }
 /* Require actual prefix coverage; no hostboolean grants allocation authority.
  * Append only missing tail, not another24duplicatepayloadsegments. */
 uint32_t cursor=bin,limit=bin+(append_range?rounded:0x18000u);
 while(cursor<limit){uint32_t next=cursor;
  for(unsigned i=0;i<q.count;i++){const NonmotionMemorySegment*v=&q.segments[i];
   if(v->owner==11&&v->va<=cursor&&(uint64_t)v->va+v->bytes>next)next=v->va+v->bytes;
  }if(next==cursor)return false;cursor=next;
 }
 if(append_range&&!nmm_range(t,&q,bin+rounded,0x18000-rounded,11,false,false))return false;
 for(unsigned i=0;i<4;i++){uint32_t other;
  if(!doa3_ready_motion_word(t,0x4889b8+i*28,&other))return false;
  if(i!=bank&&doa3_ready_map_overlap(first,0x18000,other-0x80000000u,0x298000))return false;
 }
 if(doa3_ready_map_overlap(first,0x18000,0x4000000,0x12000)||
  doa3_ready_map_overlap(first,0x18000,owners->motion_physical,owners->motion_bytes)||
  (owners->cache_physical&&doa3_ready_map_overlap(first,0x18000,owners->cache_physical,0x1010000)))return false;
 if(!doa3_ready_motion_owner_receipt(t,owners,&receipt))return false;
 for(unsigned i=0;i<t->count;i++)if(doa3_ready_map_overlap(first,0x18000,
  t->protected_pages[i].physical,4096))return false;
 q.epoch=t->cpu.epoch;*p=q;return true;
}
#endif
