/* Get Ready/Fight UI types4/20 own exact sixth-native ticks. */
#ifndef XEMU_DOA3_READY_H
#define XEMU_DOA3_READY_H
#include "xemu-doa3-ready-code.h"
typedef struct Doa3ReadyWrite {uint32_t address;unsigned size;bool code;uint8_t bytes[15];} Doa3ReadyWrite;
typedef struct Doa3ReadyPlan {unsigned count;Doa3ReadyWrite writes[24];} Doa3ReadyPlan;
static inline bool doa3_ready_profile(Doa3Read read,void*o,bool*installed)
{
 bool native=true,owned=true;
 uint8_t constant[4];
 if(!read(o,0x1ed6e4,constant,4)||doa3_fps_u32(constant)!=0x3f400000||
    !read(o,0x1ed598,constant,4)||doa3_fps_u32(constant)!=0x3e000000||
    !read(o,0x1ed518,constant,4)||doa3_fps_u32(constant)!=0x3ecccccd)return false;
 if(!read(o,0x53404,constant,4)||doa3_fps_u32(constant)!=0x52e39||
    !read(o,0x53464,constant,4)||doa3_fps_u32(constant)!=0x531e5||
    !read(o,0x53444,constant,4)||doa3_fps_u32(constant)!=0x52fa5||
    !read(o,0x534a4,constant,4)||doa3_fps_u32(constant)!=0x533b2)return false;
 for(unsigned i=0;i<sizeof(doa3_ready_sites)/sizeof(doa3_ready_sites[0]);i++) {
  uint8_t b[7];unsigned n=doa3_ready_sites[i].size;
  if(!read(o,doa3_ready_sites[i].address,b,n))return false;
  native&=!memcmp(b,doa3_ready_sites[i].native,n);owned&=!memcmp(b,doa3_ready_sites[i].owned,n);
 }
 for(unsigned i=0;i<sizeof(doa3_ready_helpers)/sizeof(doa3_ready_helpers[0]);i++) {
  uint8_t b[16]={0};unsigned n=doa3_ready_helpers[i].size;
  if(!read(o,doa3_ready_helpers[i].address-1,b,n+1)||b[0]!=0xc3)return false;
  for(unsigned k=0;k<n;k++){native&=b[k+1]==0x90;owned&=b[k+1]==doa3_ready_helpers[i].bytes[k];}
 }
 uint8_t store[5];if(!read(o,0x533c3,store,5))return false;
 native&=!memcmp(store,doa3_ko_sites[2].native,5)||!memcmp(store,doa3_ko_sites[2].owned,5);
 owned&=!memcmp(store,doa3_ready_store,5);
 *installed=owned;return native||owned;
}
static inline void doa3_ready_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 for(unsigned i=0;i<sizeof(doa3_ready_sites)/sizeof(doa3_ready_sites[0]);i++)for(unsigned k=0;k<doa3_ready_sites[i].size;k++) {
  uint32_t v=doa3_ready_sites[i].address+k;if(v>=a&&v-a<n)b[v-a]=doa3_ready_sites[i].native[k];
 }
}
static inline bool doa3_ready_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed;if(!doa3_ready_profile(read,o,&installed))return false;
 *preparing=(fps==90||fps==120)&&!installed;return true;
}
static inline bool doa3_ready_add(Doa3ReadyPlan*p,uint32_t a,const void*b,unsigned n,bool code)
{
 if(p->count>=24||n>15)return false;
 Doa3ReadyWrite*w=&p->writes[p->count++];w->address=a;w->size=n;w->code=code;memcpy(w->bytes,b,n);return true;
}
static inline bool doa3_ready_plan(Doa3Read read,void*o,bool install,Doa3ReadyPlan*p)
{
 bool installed;p->count=0;if(!doa3_ready_profile(read,o,&installed))return false;
 uint8_t b[4];uint32_t kind,remaining,elapsed;
 if(!read(o,0x4917c8,b,4))return false;
 kind=doa3_fps_u32(b);
 if(installed) {
  if((kind==4||kind==20)&&(!read(o,0x4917cc,b,4)||
     ((int32_t)doa3_fps_u32(b)>0&&doa3_fps_u32(b)>(kind==4?270u:144u))))return false;
  return true;
 }
 if(!install)return true;
 if(kind==4||kind==20) {
  if(!read(o,0x4917cc,b,4))return false;
  remaining=doa3_fps_u32(b);
  if((int32_t)remaining>0) {
   if(!read(o,0x4917d0,b,4))return false;
   elapsed=doa3_fps_u32(b);
   if(remaining>90||elapsed>90)return false;
   uint32_t origin=remaining+elapsed,mult,limit=kind==4?270:144;
   if(origin==(kind==4?45u:24u))mult=6;
   else if(origin==(kind==4?67u:36u))mult=4;
   else if(origin==(kind==4?90u:48u))mult=3;
   else return false;
   if(elapsed*mult>=limit)return false;
   uint32_t next=limit-elapsed*mult;for(unsigned i=0;i<4;i++)b[i]=next>>(8*i);
   if(!doa3_ready_add(p,0x4917cc,b,4,false))return false;
  }
 }
 for(unsigned i=0;i<sizeof(doa3_ready_helpers)/sizeof(doa3_ready_helpers[0]);i++)
  if(!doa3_ready_add(p,doa3_ready_helpers[i].address,doa3_ready_helpers[i].bytes,doa3_ready_helpers[i].size,true))return false;
 for(unsigned i=0;i<sizeof(doa3_ready_sites)/sizeof(doa3_ready_sites[0]);i++)
  if(!doa3_ready_add(p,doa3_ready_sites[i].address,doa3_ready_sites[i].owned,doa3_ready_sites[i].size,true))return false;
 return doa3_ready_add(p,0x533c3,doa3_ready_store,5,true);
}
#endif
