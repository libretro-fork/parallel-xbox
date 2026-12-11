/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Necessary terminal-shape conditions are NOT
 * permission to call guest code, copy memory, or change scheduling.
 * Physical alias, lifetime and call authority are separate memory/protocol proofs. */
#ifndef NONMOTION_TERMINAL_CONTRACT_H
#define NONMOTION_TERMINAL_CONTRACT_H
#include "xemu-doa3-file-objects.h"
#include "xemu-doa3-file-assets.h"
typedef struct {uint32_t asset,dest,bytes;uint64_t offset;} NonmotionCandidateExpected;
typedef struct {bool verified,active;} NonmotionFmvState;
enum {NMC_TARGET=1,NMC_SCOPE=2,NMC_COUNTERS=4,NMC_TERMINAL=8,
 NMC_BUFFER=16,NMC_CALLBACK=32,NMC_ALIAS=64,NMC_STREAM=128,NMC_PENDING=256};
typedef struct {
 NonmotionObjectChain chain;uint32_t B,refusal_mask;
 uint32_t upper[13],middle[16],buffer[12];
 uint32_t sdk_depth,buffer_depth,lower_busy,apc_pending,reentry,submit_needed;
 uint32_t other_upper,other_middle,other_upper_pending,other_middle_pending,other_file_pending,alias_conflicts,unknown_owners,stream_active;
 bool candidate_conditions; /* Necessary observations only. */
} NonmotionCandidate;
static const struct {uint32_t address,bytes;uint64_t hash;} nmt_sources[]={
 {0x169bc0,101,UINT64_C(0xa6fd37fb3be23a9f)},
 {0x16ae80,218,UINT64_C(0xf1e1783745701299)},
 {0x3beeb8,48,UINT64_C(0x7a9bb588700d796c)},
 {0x16abf0,237,UINT64_C(0x7f469c992afe0c7a)},
 {0x16ace0,224,UINT64_C(0x1b8534fc953a2474)},
 {0x16aac0,50,UINT64_C(0xaa23b4e12332c0cb)},
 {0x170270,68,UINT64_C(0x489754785ab12c86)},
 {0x1728d0,50,UINT64_C(0x03c5859736e95af5)},
 {0x1711e0,43,UINT64_C(0x5993ecd01b3bee03)},
};
static inline bool nmt_word(NonmotionRead r,void*o,uint32_t a,unsigned n,uint32_t*v){uint8_t b[4]={0};if(!r(o,a,b,n))return false;*v=nmc_u32(b);return true;}
static inline bool nmt_overlap(uint32_t a,uint32_t n,uint32_t b,uint32_t m){return n&&m&&(uint64_t)a+n>b&&(uint64_t)b+m>a;}
static inline bool nonmotion_candidate_conditions(NonmotionRead read,void*o,uint32_t U,
 const NonmotionCandidateExpected*e,const NonmotionFmvState*fmv,NonmotionCandidate*out)
{
 if(!read||!e||!fmv||!out)return false;
 NonmotionCandidate v={0};
 if(!nonmotion_object_chain(read,o,U,&v.chain))return false;
 for(unsigned i=0;i<sizeof(nmt_sources)/sizeof(*nmt_sources);i++){
  uint64_t h=UINT64_C(14695981039346656037);unsigned done=0;
  while(done<nmt_sources[i].bytes){uint8_t b[128];unsigned n=nmt_sources[i].bytes-done;if(n>128)n=128;
   if(!read(o,nmt_sources[i].address+done,b,n))return false;
   for(unsigned j=0;j<n;j++)h=(h^b[j])*UINT64_C(1099511628211);
   done+=n;
  }if(h!=nmt_sources[i].hash)return false;
 }
 uint8_t ub[52],mb[64],bb[48];
 if(!read(o,U,ub,sizeof(ub))||!read(o,v.chain.M,mb,sizeof(mb)))return false;
 for(unsigned i=0;i<13;i++)v.upper[i]=nmc_u32(ub+i*4);
 for(unsigned i=0;i<16;i++)v.middle[i]=nmc_u32(mb+i*4);
 v.B=v.middle[1];
 if(!nmc_pool(v.B,0xc09500,0xc0c500,0x30)||!read(o,v.B,bb,sizeof(bb)))return false;
 for(unsigned i=0;i<12;i++)v.buffer[i]=nmc_u32(bb+i*4);
 uint32_t mode,state,phase,group;
 if(!nmt_word(read,o,0x48a528,1,&mode)||!nmt_word(read,o,0x480b70,1,&state)||
    !nmt_word(read,o,0x4a0474,4,&phase)||!nmt_word(read,o,0x4a1048,1,&group)||
    !nmt_word(read,o,0xb24fd8,4,&v.sdk_depth)||!nmt_word(read,o,0xb2562c,4,&v.buffer_depth)||
    !nmt_word(read,o,0xb2561c,4,&v.lower_busy)||!nmt_word(read,o,0xb25618,4,&v.apc_pending)||
    !nmt_word(read,o,0xb255f4,4,&v.reentry)||!nmt_word(read,o,v.chain.F+0x148,4,&v.submit_needed))return false;
 if(!doa3_file_asset_sources(read,o))return false;
 const Doa3FileAsset*profile=doa3_file_asset_id(e->asset);
 if(!profile||e->bytes!=profile->bytes||e->offset!=profile->offset||
    !e->dest||(uint64_t)e->dest+e->bytes>UINT32_MAX)v.refusal_mask|=NMC_TARGET;
 if(mode!=3||state!=1||phase!=5||group!=1||!fmv->verified||fmv->active)v.refusal_mask|=NMC_SCOPE;
 for(unsigned task=5;task<=14;task++){uint32_t flags;if(!nmt_word(read,o,0x5e5a08+task*32,4,&flags))return false;if((flags&1)&&!(flags&32))v.refusal_mask|=NMC_SCOPE;}
 if(v.sdk_depth||v.buffer_depth||v.lower_busy||v.apc_pending||v.reentry!=1)v.refusal_mask|=NMC_COUNTERS;
 uint32_t n=e->bytes/2048;
 if(ub[0]!=1||ub[1]!=2||ub[2]!=0||v.upper[1]!=v.chain.M||v.upper[2]!=v.B||
    v.upper[5]!=0||v.upper[6]!=(uint32_t)(e->offset/2048)||v.upper[7]!=n||v.upper[8]!=0||
    v.upper[9]!=e->dest||v.upper[10]!=e->bytes||v.upper[12]!=(uint32_t)(e->offset/2048)||
    mb[0]!=1||mb[1]!=2||mb[2]!=1||mb[3]!=0||v.middle[2]!=v.chain.O||
    v.middle[4]!=(uint32_t)(e->offset/2048)||v.middle[5]!=e->bytes||v.middle[7]!=e->bytes||
    v.middle[8]!=n||v.middle[9]!=e->dest||v.middle[10]!=e->bytes||v.middle[11]<n||v.middle[12]!=n||v.middle[13]!=0||
    v.chain.file_status!=1||v.chain.dest!=e->dest||v.chain.bytes!=e->bytes||v.chain.offset!=e->offset||
    v.chain.desired_offset_low!=e->offset||v.chain.sector_size!=2048||v.chain.chunk_sectors!=n||
    v.chain.file_completed!=e->bytes||v.chain.io_status!=0||v.chain.information!=e->bytes||
    v.chain.file_position!=(uint32_t)(e->offset/2048)+n||v.submit_needed)v.refusal_mask|=NMC_TERMINAL;
 if(v.buffer[0]!=0x3beeb8||v.buffer[1]!=1||v.buffer[2]!=0x215fc8||v.buffer[3]!=0||
    v.buffer[4]!=0||v.buffer[5]!=0||v.buffer[6]!=0||v.buffer[7]!=e->dest||v.buffer[8]!=e->bytes||
    v.buffer[9]!=0||v.buffer[10]!=0x16aa10||v.buffer[11]!=v.B)v.refusal_mask|=NMC_BUFFER;
 if(v.middle[14])v.refusal_mask|=NMC_CALLBACK;
 for(unsigned i=0;i<16;i++){uint32_t a=0xc07a40+i*0x138;if(a==U)continue;uint8_t b[52];if(!read(o,a,b,sizeof(b)))return false;
  if(b[0]>1)v.unknown_owners++;
  if(b[0]!=1)continue;
  v.other_upper++;if(b[1]==2)v.other_upper_pending++;
  if(nmc_u32(b+4)==v.chain.M||nmc_u32(b+8)==v.B||nmt_overlap(nmc_u32(b+0x24),nmc_u32(b+0x28),e->dest,e->bytes))v.alias_conflicts++;
 }
 for(unsigned i=0;i<40;i++){uint32_t a=0xc05ac0+i*0x40;if(a==v.chain.M)continue;uint8_t b[64];if(!read(o,a,b,sizeof(b)))return false;
  if(b[0]>1)v.unknown_owners++;
  if(b[0]!=1)continue;
  v.other_middle++;if(b[1]==2)v.other_middle_pending++;
  uint32_t otherO=nmc_u32(b+8);
  if(nmc_u32(b+4)==v.B||otherO==v.chain.O||nmt_overlap(nmc_u32(b+0x24),nmc_u32(b+0x28),e->dest,e->bytes))v.alias_conflicts++;
  if(!nmc_pool(otherO,0xb24ff0,0xb25130,8))v.unknown_owners++;
  else{uint8_t obj[8];if(!read(o,otherO,obj,8))return false;if(nmc_u32(obj+4)==v.chain.F)v.alias_conflicts++;}
 }
 for(unsigned i=0;i<40;i++){uint32_t a=0xbfa920+i*0x14c;if(a==v.chain.F)continue;uint8_t b[4];if(!read(o,a,b,4))return false;if(b[0]>1)v.unknown_owners++;if(b[0]==1&&b[1]==2)v.other_file_pending++;}
 for(unsigned i=0;i<16;i++){uint8_t active;if(!read(o,0xc04de0+i*0x9c,&active,1))return false;if(active)v.stream_active++;}
 if(v.alias_conflicts||v.unknown_owners)v.refusal_mask|=NMC_ALIAS;
 if(v.stream_active)v.refusal_mask|=NMC_STREAM;
 if(v.other_file_pending)v.refusal_mask|=NMC_PENDING;
 v.candidate_conditions=!v.refusal_mask;*out=v;return true;
}
#endif
