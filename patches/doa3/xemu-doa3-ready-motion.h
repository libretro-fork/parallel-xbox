/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_READY_MOTION_H
#define XEMU_DOA3_READY_MOTION_H
#include "xemu-doa3-ready-read.h"
typedef Doa3ReadyRead Doa3ReadyFileRead;
enum {DOA3_READY_LOADING_LATE=1,DOA3_READY_LOADING_EARLY=2};
#include "xemu-doa3-ready-flow.h"
#include "xemu-doa3-retain-profiles.h"
/* Read-only native MOT caller/loading witness. This is NOT a copy plan, native
 * allocation witness, source hash verification or permission to skip fixup. */
typedef struct {
 uint32_t pc,sp,cr3,worker_item,motion_physical,motion_bytes;uint64_t epoch;
} Doa3ReadyMotionContext;
typedef struct {
 Doa3ReadyMotionContext context;
 uint32_t asset,bank,character,category,destination,bank_word;
 uint32_t file_bytes,rounded_bytes,index_bytes,main_fiber,main_sp,loading_profile;
 uint64_t source_fnv64;
 uint8_t frame[48],keys[4][8];
} Doa3ReadyMotionProof;
static const struct {uint32_t address,bytes;uint64_t hash;} doa3_ready_motion_call_sources[]={
 /* Generated immutable original-USA consumed bytes; no owned padding. */
 {0x80090,128,UINT64_C(0xe75bc75fd0e21252)},
 {0x80110,24,UINT64_C(0xad4647ee4e821643)},
 {0x7e720,128,UINT64_C(0xce03fa0f0ce39b22)},
 {0x7e7a0,46,UINT64_C(0x278ee4b32df55c2c)},
 {0x80070,28,UINT64_C(0x7e601d1c109b980c)},
 {0x7e860,88,UINT64_C(0x968dde9879643667)},
 {0x7e030,55,UINT64_C(0xdf06960e52475051)},
 {0x80744,86,UINT64_C(0x89007e72fa7aa68d)},

};
static inline bool doa3_ready_motion_call_guards(Doa3ReadyFileRead read,void*o)
{
 if(!doa3_retain_sources(read,o)||!doa3_ready_flow_attest(read,o))return false;
 for(unsigned i=0;i<sizeof(doa3_ready_motion_call_sources)/sizeof(*doa3_ready_motion_call_sources);i++){
  uint8_t b[128];uint64_t h=UINT64_C(14695981039346656037);
  if(!doa3_ready_read(read,o,doa3_ready_motion_call_sources[i].address,b,doa3_ready_motion_call_sources[i].bytes))return false;
  for(unsigned j=0;j<doa3_ready_motion_call_sources[i].bytes;j++)h=(h^b[j])*UINT64_C(1099511628211);
  if(h!=doa3_ready_motion_call_sources[i].hash)return false;
 }return true;
}
static inline bool doa3_ready_motion_loading(Doa3ReadyFileRead read,void*o,Doa3ReadyMotionProof*p)
{
 uint32_t v;
 if(!doa3_ready_word(read,o,0x48a528,1,&v)||v!=3||
    !doa3_ready_word(read,o,0x480b70,1,&v)||v!=1||
    !doa3_ready_word(read,o,0x4a0474,4,&v)||v!=5||
    !doa3_ready_word(read,o,0x4a1048,1,&v)||v!=1||
    !doa3_ready_word(read,o,0x5e5c4c,4,&v)||v!=17||
    !doa3_ready_word(read,o,0x5e5a08+17*32,4,&v)||!(v&1)||(v&32)||
    !doa3_ready_word(read,o,0x5e5a08+17*32+12,4,&v)||v!=0x80200||
    !doa3_ready_word(read,o,0x5e5a28,4,&v)||v!=1||
    !doa3_ready_word(read,o,0x5e5a34,4,&v)||v!=0x79ce0||
    !doa3_ready_word(read,o,0x5e5a30,4,&p->main_fiber)||!p->main_fiber||
    (p->main_fiber&3)||p->main_fiber>UINT32_MAX-16||
    !doa3_ready_word(read,o,p->main_fiber+12,4,&p->main_sp)||!p->main_sp||
    (p->main_sp&3)||p->main_sp>UINT32_MAX-80)return false;
 static const uint32_t off[]={20,32,40,52},want[]={0x9e560,0x9e595,0x5e5a28,1};
 for(unsigned i=0;i<4;i++)if(!doa3_ready_word(read,o,p->main_sp+off[i],4,&v)||v!=want[i])return false;
 if(!doa3_ready_word(read,o,p->main_sp+48,4,&v))return false;
 if(v==0x74cee){p->loading_profile=DOA3_READY_LOADING_EARLY;
  if(!doa3_ready_word(read,o,p->main_sp+76,4,&v)||v!=0x77c30)return false;
 }else if(v==0x7e532){p->loading_profile=DOA3_READY_LOADING_LATE;
  if(!doa3_ready_word(read,o,p->main_sp+56,4,&v)||v!=0x77ee9)return false;
  static const uint32_t hidden[]={0x484c9a,0x484d02,0x484c24};
  for(unsigned i=0;i<3;i++)if(!doa3_ready_word(read,o,hidden[i],1,&v)||v)return false;
  if(!doa3_ready_word(read,o,0x4705c2,1,&v)||v!=255)return false;
 }else return false;
 for(unsigned i=5;i<=14;i++)if(!doa3_ready_word(read,o,0x5e5a08+i*32,4,&v)||((v&1)&&!(v&32)))return false;
 return true;
}
static inline bool doa3_ready_motion_caller(Doa3ReadyFileRead read,void*o,
 const Doa3ReadyMotionContext*c,Doa3ReadyMotionProof*out)
{
 Doa3ReadyMotionProof p;uint32_t v;
 if(!read||!c||!out||c->pc!=0x7e720||!c->epoch||!c->cr3||(c->cr3&4095)||
    (c->sp&3)||c->sp>UINT32_MAX-sizeof(p.frame)||
    !c->motion_physical||(c->motion_physical&4095)||c->motion_physical<0x04012000||
    (c->motion_bytes!=0x800000&&c->motion_bytes!=0x9b3000)||
    c->motion_physical>0x08000000-c->motion_bytes||!doa3_ready_motion_call_guards(read,o))return false;
 memset(&p,0,sizeof(p));p.context=*c;
 if(!doa3_ready_read(read,o,c->sp,p.frame,sizeof(p.frame))||
    !doa3_ready_read(read,o,0x4a1062,p.keys,sizeof(p.keys)))return false;
 p.asset=doa3_ready_u32(p.frame+4);const Doa3RetainProfile*f=doa3_retain_profile(p.asset);
 if(!f||doa3_ready_u32(p.frame)!=0x8007f||doa3_ready_u32(p.frame+12)!=0x800b9||
    doa3_ready_u32(p.frame+16)!=p.asset||doa3_ready_u32(p.frame+28)!=0x80783)return false;
 p.bank_word=doa3_ready_u32(p.frame+40);p.bank=p.bank_word&255;
 p.character=p.frame[36];p.category=p.frame[44];p.destination=doa3_ready_u32(p.frame+8);
 if(p.bank>=4||p.character>=26||p.category>=4||c->worker_item!=0x4a1062+p.bank*8||
    p.keys[p.bank][0]!=2||p.keys[p.bank][1]!=p.character||p.keys[p.bank][3]!=p.category||
    doa3_retain_ids[p.category][p.character]!=p.asset||
    p.destination!=doa3_ready_u32(p.frame+20)||
    p.destination!=0x80000000u+c->motion_physical+p.bank*0x200000||
    !doa3_ready_word(read,o,0x488a28+p.bank*4,4,&v)||v!=p.destination||
    !doa3_ready_word(read,o,0x4a10c8,4,&v)||v!=0x80070)return false;
 static const uint32_t table[]={0x30856a,0x3085d2,0x3086a2,0x30870a};
 if(!doa3_ready_word(read,o,table[p.category]+p.character*4,2,&v)||v!=p.asset||
    !doa3_ready_motion_loading(read,o,&p))return false;
 p.file_bytes=f->bytes;p.rounded_bytes=(f->bytes+2047u)&~2047u;
 p.index_bytes=f->index_bytes;p.source_fnv64=f->source_fnv64;
 if(!p.file_bytes||p.rounded_bytes>0x200000)return false;
 *out=p;return true;
}
#endif
