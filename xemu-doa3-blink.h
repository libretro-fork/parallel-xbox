/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_BLINK_H
#define XEMU_DOA3_BLINK_H
#include "xemu-doa3-iron.h"
#include "xemu-doa3-blink-code.h"
typedef struct Doa3BlinkWrite {uint32_t address;unsigned size;bool code;uint8_t bytes[15];} Doa3BlinkWrite;
typedef struct Doa3BlinkPlan {unsigned count;Doa3BlinkWrite writes[DOA3_BLINK_WRITES];} Doa3BlinkPlan;
static inline bool doa3_blink_profile(Doa3Read read,void*o,bool*installed)
{
 bool native=true,owned=true;
 for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++) {
  uint32_t a=doa3_blink_helpers[i].address;unsigned n=doa3_blink_helpers[i].size;uint8_t b[16];
  if(!read(o,a-16,b,16)||memcmp(b,doa3_blink_prefixes[i],16)||!read(o,a,b,n))return false;
  for(unsigned k=0;k<n;k++)native&=b[k]==0x90;
  owned&=!memcmp(b,doa3_blink_helpers[i].bytes,n);
 }
 for(unsigned i=0;i<4;i++) {
  uint8_t b[5];if(!read(o,doa3_blink_sites[i].address,b,5))return false;
  native&=!memcmp(b,doa3_blink_sites[i].native,5);owned&=!memcmp(b,doa3_blink_sites[i].owned,5);
 }
 *installed=owned;return native||owned;
}
static inline void doa3_blink_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 for(unsigned i=0;i<4;i++)for(unsigned k=0;k<5;k++) {
  uint32_t at=doa3_blink_sites[i].address+k;if(at>=a&&at-a<n)b[at-a]=doa3_blink_sites[i].native[k];
 }
}
static inline bool doa3_blink_owner(Doa3Read read,void*o,bool installed,bool*active)
{
 uint8_t a,stage,b[8];*active=false;
 if(!read(o,0x48e611,&a,1)||a>1||!read(o,0x484d74+a,&stage,1))return false;
 if(stage!=0x3b)return true;
 /* Cached stage instance and its loader-assigned bank selector, never player index. */
 if(!read(o,0x8ec220,b,4)||doa3_fps_u32(b)!=0x868860||!read(o,0x8688f4,&a,1)||a>1||!read(o,0x36aff8+2*a,b,2)||b[0]!=0x3b||b[1])return false;
 for(unsigned i=0;i<8;i++) {
  if(!read(o,0x39cc98+24*i,b,8)||doa3_fps_u32(b+4)>1)return false;
  uint32_t c=doa3_fps_u32(b);
  if(c&0x80000000u) {if(!installed||(c&0x7ff80000u)||((c>>16)&7)>=6||(c&0xffff)>120)return false;}
  else if(c>242)return false;
 }
 *active=true;return true;
}
static inline bool doa3_blink_supported(Doa3Read read,void*o)
{
 bool installed,active,iron,hooked;
 if(!doa3_blink_profile(read,o,&installed)||!doa3_blink_owner(read,o,installed,&active)||!doa3_iron_profile(read,o,&iron,&hooked))return false;
 for(unsigned i=0;i<sizeof(doa3_blink_source)/sizeof(doa3_blink_source[0]);i++) {
  uint8_t b[128];unsigned n=doa3_blink_source[i].size;uint32_t a=doa3_blink_source[i].address;
  if(!read(o,a,b,n))return false;
  doa3_blink_canonical(a,b,n);doa3_iron_canonical(a,b,n);
  if(doa3_fps_fingerprint(b,n)!=doa3_blink_source[i].hash)return false;
 }
 return true;
}
static inline bool doa3_blink_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed,active;*preparing=false;
 if(fps&&fps!=60&&fps!=90&&fps!=120)return false;
 if(!doa3_blink_profile(read,o,&installed)||!doa3_blink_owner(read,o,installed,&active))return false;
 *preparing=active&&(fps==90||fps==120)&&!installed;return true;
}
static inline bool doa3_blink_plan(Doa3Read read,void*o,unsigned fps,Doa3BlinkPlan*p)
{
 bool preparing;p->count=0;
 if(!doa3_blink_supported(read,o)||!doa3_blink_preparing(read,o,fps,&preparing))return false;
 if(!preparing)return true;
 for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++) {
  Doa3BlinkWrite*w=&p->writes[p->count++];w->address=doa3_blink_helpers[i].address;w->size=doa3_blink_helpers[i].size;w->code=true;memcpy(w->bytes,doa3_blink_helpers[i].bytes,w->size);
 }
 for(unsigned i=0;i<4;i++) {
  Doa3BlinkWrite*w=&p->writes[p->count++];w->address=doa3_blink_sites[i].address;w->size=5;w->code=true;memcpy(w->bytes,doa3_blink_sites[i].owned,5);
 }
 return true;
}
#endif
