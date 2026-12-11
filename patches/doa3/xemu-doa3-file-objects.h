/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Source-bound SDK object validation; not kernel/media proof.
 * No status polling, writes, handle references or payload access. */
#ifndef NONMOTION_OBJECT_CONTRACT_H
#define NONMOTION_OBJECT_CONTRACT_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef bool (*NonmotionRead)(void*,uint32_t,void*,unsigned);
typedef struct {
 uint32_t U,M,O,F,V,handle,dest,ovl,io_status,information;
 uint64_t offset;
 uint32_t desired_offset_low,bytes,sector_size,file_sectors,file_position,chunk_sectors;
 uint32_t upper_start_sector,upper_position,upper_requested,upper_completed;
 uint32_t upper_request_sector,upper_dest,upper_capacity,file_completed;
 uint32_t middle_origin,middle_bytes,middle_target,middle_chunk;
 uint8_t upper_status,middle_status,file_status;
 bool chain_bound; /* Never implies Nt FILE_OBJECT/device/media identity. */
} NonmotionObjectChain;
static const struct {uint32_t address,bytes;uint64_t hash;} nmc_sources[]={
 {0x168f70,160,UINT64_C(0xae2592c738d2a8f3)},
 {0x16be40,171,UINT64_C(0xf59825faee27aeab)},
 {0x16b940,131,UINT64_C(0x41f217d9beb66d21)},
 {0x16ca10,265,UINT64_C(0xc09a62f684814f91)},
 {0x16c1e0,197,UINT64_C(0xd9266bddea0eb0cc)},
 {0x16c6e0,71,UINT64_C(0xb294554f55324816)},
 {0x16d5d0,9,UINT64_C(0x0b6e24b358f37d01)},
 {0x1713f0,44,UINT64_C(0x21def1dd943adaf0)},
 {0x171080,60,UINT64_C(0x720a8f53e1e44cf1)},
 {0x171780,96,UINT64_C(0xf8a12e13f1c6a9ef)},
 {0x168cf0,165,UINT64_C(0xd6899df926793031)},
 {0x16bb00,536,UINT64_C(0x89cfe716f1421ff4)},
 {0x1719e0,136,UINT64_C(0x9b8bfe81d4d9b51a)},
 {0x16bd20,39,UINT64_C(0x29578800c80e471a)},
 {0x171a70,36,UINT64_C(0x6512d0dec43c52a9)},
 {0x3bef68,64,UINT64_C(0xcc25d5e1b81f0e1a)},
 {0x168a80,380,UINT64_C(0x86e700c4fb5f27c0)},
 {0x171210,400,UINT64_C(0xa0abe0b8bcfbdf10)},
};
static inline uint32_t nmc_u32(const uint8_t*b){return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static inline bool nmc_pool(uint32_t p,uint32_t lo,uint32_t hi,uint32_t step){return p>=lo&&p<hi&&(p-lo)%step==0;}
static inline bool nonmotion_object_chain(NonmotionRead read,void*o,uint32_t U,NonmotionObjectChain*out)
{
 if(!read||!out||!nmc_pool(U,0xc07a40,0xc08dc0,0x138))return false;
 for(unsigned i=0;i<sizeof(nmc_sources)/sizeof(*nmc_sources);i++){
  uint64_t h=UINT64_C(14695981039346656037);unsigned done=0;
  while(done<nmc_sources[i].bytes){uint8_t b[128];unsigned n=nmc_sources[i].bytes-done;if(n>sizeof(b))n=sizeof(b);
   if(!read(o,nmc_sources[i].address+done,b,n))return false;
   for(unsigned j=0;j<n;j++)h=(h^b[j])*UINT64_C(1099511628211);
   done+=n;
  }if(h!=nmc_sources[i].hash)return false;
 }
 NonmotionObjectChain v={0};uint8_t u[0x34],m[0x40],obj[8],f[0x14c],entry[4];v.U=U;
 if(!read(o,U,u,sizeof(u))||u[0]!=1)return false;
 v.M=nmc_u32(u+4);
 if(!nmc_pool(v.M,0xc05ac0,0xc064c0,0x40)||!read(o,v.M,m,sizeof(m))||m[0]!=1)return false;
 v.O=nmc_u32(m+8);
 if(!nmc_pool(v.O,0xb24ff0,0xb25130,8)||!read(o,v.O,obj,sizeof(obj)))return false;
 v.V=nmc_u32(obj);v.F=nmc_u32(obj+4);
 if(v.V!=0x3bef68||!read(o,v.V+0x2c,entry,4)||nmc_u32(entry)!=0x1713f0||
    !nmc_pool(v.F,0xbfa920,0xbfdd00,0x14c)||!read(o,v.F,f,sizeof(f))||f[0]!=1||nmc_u32(f+0x13c)!=v.F)return false;
 v.handle=nmc_u32(f+0x128);if(!v.handle||v.handle==UINT32_MAX)return false;
 v.dest=nmc_u32(f+4);v.ovl=v.F+0x12c;v.io_status=nmc_u32(f+0x12c);v.information=nmc_u32(f+0x130);
 v.offset=nmc_u32(f+0x134)|((uint64_t)nmc_u32(f+0x138)<<32);v.desired_offset_low=nmc_u32(f+0x140);v.bytes=nmc_u32(f+0x144);
 v.sector_size=nmc_u32(f+0xc);v.file_sectors=nmc_u32(f+0x14);v.file_position=nmc_u32(f+0x18);v.chunk_sectors=nmc_u32(f+0x20);
 v.upper_request_sector=nmc_u32(u+0x18);v.upper_dest=nmc_u32(u+0x24);v.upper_capacity=nmc_u32(u+0x28);v.file_completed=nmc_u32(f+0x1c);
 v.upper_start_sector=nmc_u32(u+0x30);v.upper_position=nmc_u32(u+0x14);v.upper_requested=nmc_u32(u+0x1c);v.upper_completed=nmc_u32(u+0x20);
 v.middle_origin=nmc_u32(m+0x10);v.middle_bytes=nmc_u32(m+0x14);v.middle_target=nmc_u32(m+0x30);v.middle_chunk=nmc_u32(m+0x20);
 v.upper_status=u[1];v.middle_status=m[1];v.file_status=f[1];v.chain_bound=true;*out=v;return true;
}
#endif
