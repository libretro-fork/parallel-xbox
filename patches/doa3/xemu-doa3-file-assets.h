/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_FILE_ASSETS_H
#define XEMU_DOA3_FILE_ASSETS_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
/* Exact USA sprite rows selected by original517C0/6A9E0 and two separately
 * bound category-zero BIN rows. No wildcard IDs, arbitrary lengths, streaming,
 * or payload data are admitted. */
typedef bool (*Doa3FileAssetRead)(void*,uint32_t,void*,unsigned);
typedef struct {
 uint32_t asset,character,kind,descriptor,bytes;uint64_t offset;uint32_t caller;
} Doa3FileAsset;
static const Doa3FileAsset doa3_file_assets[]={
 {123u,0u,0u,7u,6144u,UINT64_C(18655232),0x806b1u},
 {154u,1u,0u,8u,6144u,UINT64_C(26802176),0x806b1u},
 {197u,2u,0u,9u,8192u,UINT64_C(35307520),0x806b1u},
 {233u,3u,0u,10u,6144u,UINT64_C(44140544),0x806b1u},
 {264u,4u,0u,11u,8192u,UINT64_C(52533248),0x806b1u},
 {295u,5u,0u,12u,8192u,UINT64_C(60473344),0x806b1u},
 {368u,6u,0u,13u,8192u,UINT64_C(82036736),0x806b1u},
 {406u,7u,0u,14u,8192u,UINT64_C(88246272),0x806b1u},
 {449u,8u,0u,15u,6144u,UINT64_C(96335872),0x806b1u},
 {484u,9u,0u,16u,6144u,UINT64_C(103569408),0x806b1u},
 {516u,11u,0u,17u,8192u,UINT64_C(112568320),0x806b1u},
 {535u,12u,0u,18u,8192u,UINT64_C(121391104),0x806b1u},
 {576u,13u,0u,19u,6144u,UINT64_C(132978688),0x806b1u},
 {615u,14u,0u,20u,8192u,UINT64_C(141438976),0x806b1u},
 {671u,18u,0u,21u,8192u,UINT64_C(157894656),0x806b1u},
 {685u,19u,0u,22u,8192u,UINT64_C(165801984),0x806b1u},
 {704u,20u,0u,23u,8192u,UINT64_C(174333952),0x806b1u},
 {731u,24u,0u,24u,8192u,UINT64_C(184770560),0x806b1u},
 {84u,0u,1u,42u,69632u,UINT64_C(14798848),0x80719u},
 {85u,1u,1u,43u,69632u,UINT64_C(14868480),0x80719u},
 {86u,2u,1u,44u,69632u,UINT64_C(14938112),0x80719u},
 {87u,3u,1u,45u,69632u,UINT64_C(15007744),0x80719u},
 {88u,4u,1u,46u,69632u,UINT64_C(15077376),0x80719u},
 {89u,5u,1u,47u,69632u,UINT64_C(15147008),0x80719u},
 {90u,6u,1u,48u,69632u,UINT64_C(15216640),0x80719u},
 {91u,7u,1u,49u,69632u,UINT64_C(15286272),0x80719u},
 {92u,8u,1u,50u,69632u,UINT64_C(15355904),0x80719u},
 {93u,9u,1u,51u,69632u,UINT64_C(15425536),0x80719u},
 {94u,11u,1u,52u,69632u,UINT64_C(15495168),0x80719u},
 {95u,12u,1u,53u,69632u,UINT64_C(15564800),0x80719u},
 {96u,13u,1u,54u,69632u,UINT64_C(15634432),0x80719u},
 {97u,14u,1u,55u,69632u,UINT64_C(15704064),0x80719u},
 {98u,19u,1u,56u,69632u,UINT64_C(15773696),0x80719u},
 {99u,20u,1u,57u,69632u,UINT64_C(15843328),0x80719u},
 {100u,24u,1u,58u,69632u,UINT64_C(15912960),0x80719u},
 {292u,5u,2u,0u,77824u,UINT64_C(58552320),0x8062cu},
 {612u,14u,2u,0u,75776u,UINT64_C(139171840),0x8062cu},
};
static const struct {uint32_t address,bytes;uint64_t hash;} doa3_file_asset_guards[]={
 {0x517c0u,38u,UINT64_C(0x3fa32ad94bee0e07)},
 {0x6a9e0u,180u,UINT64_C(0xfca18b1a45be180f)},
 {0x8066cu,208u,UINT64_C(0xcd7b9f1084de5913)},
 {0x301618u,8u,UINT64_C(0x5dae598e7c004ab1)},
 {0x3015c4u,25u,UINT64_C(0xa2d5afe9a0933c9b)},
 {0x3015e0u,25u,UINT64_C(0xde322a6fced7cf87)},

};
static const struct {uint32_t address,bytes;uint64_t hash;} doa3_file_bin_asset_guards[]={
 {0x7e8c0u,101u,UINT64_C(0x9d0754bfa086c1a3)},
 {0x7e928u,20u,UINT64_C(0xd877a23c95493ee8)},
 {0x308568u,104u,UINT64_C(0x39a8be0dc685aa9c)},
 {0x7e9c0u,187u,UINT64_C(0xe9599c6d516fcadc)},
 {0x80500u,39u,UINT64_C(0x4b081f0dde1ed65c)},
 {0x805d1u,155u,UINT64_C(0x815e49e39e455579)},
 {0x80070u,28u,UINT64_C(0x7e601d1c109b980c)},
 {0x7dd20u,30u,UINT64_C(0x5d272d762353ab41)},
 {0x7dd40u,555u,UINT64_C(0x8c6aff1054e2e6cf)},
 {0x7df6cu,75u,UINT64_C(0xbffbf46612272199)},
 {0x7e860u,88u,UINT64_C(0x968dde9879643667)},
 {0x9e552u,74u,UINT64_C(0xb3925a4f58d477be)},
};
static inline const Doa3FileAsset*doa3_file_asset_id(uint32_t id)
{
 for(unsigned i=0;i<sizeof(doa3_file_assets)/sizeof(*doa3_file_assets);i++)if(doa3_file_assets[i].asset==id)return &doa3_file_assets[i];
 return NULL;
}
static inline const Doa3FileAsset*doa3_file_asset(uint32_t id,uint32_t caller)
{
 const Doa3FileAsset*p=doa3_file_asset_id(id);return p&&p->caller==caller?p:NULL;
}
static inline uint32_t doa3_file_asset_u32(const uint8_t*b)
{return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static inline bool doa3_file_asset_word(Doa3FileAssetRead read,void*o,uint32_t a,uint32_t*out)
{uint8_t b[4];if(!read(o,a,b,4))return false;*out=doa3_file_asset_u32(b);return true;}
static inline bool doa3_file_asset_sources(Doa3FileAssetRead read,void*o)
{
 if(!read)return false;
 for(unsigned i=0;i<sizeof(doa3_file_asset_guards)/sizeof(*doa3_file_asset_guards);i++){
  uint64_t h=UINT64_C(14695981039346656037);unsigned done=0;
  while(done<doa3_file_asset_guards[i].bytes){uint8_t b[128];unsigned n=doa3_file_asset_guards[i].bytes-done;if(n>sizeof(b))n=sizeof(b);
   if(!read(o,doa3_file_asset_guards[i].address+done,b,n))return false;
   for(unsigned j=0;j<n;j++)h=(h^b[j])*UINT64_C(1099511628211);
   done+=n;
  }if(h!=doa3_file_asset_guards[i].hash)return false;
 }return true;
}
/* READ entry S preserves the original two pushed callback arguments and five
 * 6A9E0 arguments. Return selected profile transactionally; no writes. */
static inline bool doa3_file_asset_bind(Doa3FileAssetRead read,void*o,uint32_t S,
 uint32_t raw_id,uint32_t dest,uint32_t caller,const Doa3FileAsset**out)
{
 const Doa3FileAsset*p=doa3_file_asset(raw_id&65535u,caller);uint8_t b[44],id[2],flag,index;uint32_t v[11],ptr,destination;
 if(!read||!out||!p||p->kind>=2||S>UINT32_MAX-96||!dest||!doa3_file_asset_sources(read,o)||!read(o,S,b,sizeof(b)))return false;
 for(unsigned i=0;i<11;i++)v[i]=doa3_file_asset_u32(b+i*4);
 unsigned bank=v[6]&255u,character=v[7]&255u;
 if(v[0]!=0x8007f||(v[1]&65535u)!=p->asset||v[2]!=dest||v[3]!=caller||(v[4]&65535u)!=p->asset||v[5]!=dest||
    bank>=4||character!=p->character||v[8]!=p->kind||v[9]!=S+(p->kind?92u:76u)||v[10]!=S+(p->kind?88u:72u))return false;
 if(!read(o,v[9],id,2)||((uint32_t)id[0]|(uint32_t)id[1]<<8)!=p->asset||!doa3_file_asset_word(read,o,v[10],&destination)||destination!=dest)return false;
 if(!doa3_file_asset_word(read,o,0x301618+p->kind*4,&ptr)||ptr!=(p->kind?0x3015e0u:0x3015c4u)||
    !read(o,ptr+character,&index,1)||index!=p->descriptor||!read(o,0x4901ac+(p->descriptor<<6),id,2)||
    ((uint32_t)id[0]|(uint32_t)id[1]<<8)!=p->asset||!doa3_file_asset_word(read,o,(p->kind?0x49a8d4u:0x49a92cu)+bank*4,&destination)||destination!=dest)return false;
 if(p->kind&&(!read(o,0x487c9e,&flag,1)||!flag))return false;
 *out=p;return true;
}
static inline bool doa3_file_bin_asset_sources(Doa3FileAssetRead read,void*o)
{
 if(!doa3_file_asset_sources(read,o))return false;
 for(unsigned i=0;i<sizeof(doa3_file_bin_asset_guards)/sizeof(*doa3_file_bin_asset_guards);i++){
  uint64_t h=UINT64_C(14695981039346656037);unsigned done=0;
  while(done<doa3_file_bin_asset_guards[i].bytes){uint8_t b[128];unsigned n=doa3_file_bin_asset_guards[i].bytes-done;if(n>sizeof(b))n=sizeof(b);
   if(!read(o,doa3_file_bin_asset_guards[i].address+done,b,n))return false;
   for(unsigned j=0;j<n;j++)h=(h^b[j])*UINT64_C(1099511628211);
   done+=n;
  }if(h!=doa3_file_bin_asset_guards[i].hash)return false;
 }return true;
}

/* Bin READ is a distinct original selector path. `worker_item` MUST be the
 * actual entry ESI, never reconstructed from stackbank. No owner authority:
 * caller separately proves current allocation/PFN/maps/alias/thread/transaction.
 * bytes is the original rounded AFS extent, not logical .bin file length. */
typedef struct {
 uint32_t read_sp,raw_id,destination,caller,worker_item;
} Doa3FileBinContext;
static inline bool doa3_file_bin_asset_bind(Doa3FileAssetRead read,void*o,
 const Doa3FileBinContext*c,const Doa3FileAsset**out)
{
 if(!read||!c||!out||!c->destination||c->read_sp>UINT32_MAX-48)return false;
 const Doa3FileAsset*p=doa3_file_asset(c->raw_id,c->caller);
 if(!p||p->kind!=2||p->descriptor||!doa3_file_bin_asset_sources(read,o))return false;
 uint8_t b[48],item[3],id[2];uint32_t v[12],dest;
 if(!read(o,c->read_sp,b,sizeof(b)))return false;
 for(unsigned i=0;i<12;i++)v[i]=doa3_file_asset_u32(b+i*4);
 unsigned bank=v[11]&255u;
 if(v[0]!=0x8007f||v[1]!=c->raw_id||v[2]!=c->destination||v[3]!=0x8062c||
    v[4]!=c->raw_id||v[5]!=c->destination||bank>=4||
    c->worker_item!=0x4a104a+bank*6)return false;
 if(!read(o,c->worker_item,item,sizeof(item))||item[0]!=2||item[1]!=p->character||
    !read(o,0x308568+p->character*4,id,2)||
    ((uint32_t)id[0]|(uint32_t)id[1]<<8)!=c->raw_id||
    !doa3_file_asset_word(read,o,0x4889bc+bank*28,&dest)||dest!=c->destination)return false;
 /* item[2] is costume/category used by earlier7E9C0, not this category0 bin
  * selector. Do not equate it with profile.kind or invent a zero constraint. */
 *out=p;return true;
}

/* The original8007F cleanup and7E860 PUSH EBX/PUSH ESI/PUSH1 overwrite
 * READ S+0/+4/+8. Only the original caller/arguments and workerbank survive.
 * This validates a captured request association, NOT current-thread/fiber or
 * native-call authority. The live native request chain and the file-service
 * worker's fresh ownership, mappings and call protocol supply that authority.
 * `worker_item` is the numeric actual ESI captured at READ, never synthesized. */
static inline bool doa3_file_bin_asset_continue(Doa3FileAssetRead read,void*o,
 const Doa3FileBinContext*c,const Doa3FileAsset**out)
{
 if(!read||!c||!out||!c->destination||c->read_sp>UINT32_MAX-48)return false;
 const Doa3FileAsset*p=doa3_file_asset(c->raw_id,c->caller);
 if(!p||p->kind!=2||p->descriptor||!doa3_file_bin_asset_sources(read,o))return false;
 uint8_t b[36],item[3],id[2];uint32_t v[9],dest;
 if(!read(o,c->read_sp+12,b,sizeof(b)))return false;
 for(unsigned i=0;i<9;i++)v[i]=doa3_file_asset_u32(b+i*4);
 unsigned bank=v[8]&255u;
 if(v[0]!=0x8062c||v[1]!=c->raw_id||v[2]!=c->destination||bank>=4||
    c->worker_item!=0x4a104a+bank*6)return false;
 if(!read(o,c->worker_item,item,sizeof(item))||item[0]!=2||item[1]!=p->character||
    !read(o,0x308568+p->character*4,id,2)||
    ((uint32_t)id[0]|(uint32_t)id[1]<<8)!=c->raw_id||
    !doa3_file_asset_word(read,o,0x4889bc+bank*28,&dest)||dest!=c->destination)return false;
 *out=p;return true;
}

#endif
