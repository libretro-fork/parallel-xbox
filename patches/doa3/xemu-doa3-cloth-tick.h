/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Native60 integration for the original type5 nonlinear cloth solver.
 * Original matrix setup and mesh publication still execute on every draw. */
#ifndef XEMU_DOA3_CLOTH_TICK_H
#define XEMU_DOA3_CLOTH_TICK_H
#include "xemu-doa3-cloth-tick-code.h"
_Static_assert(DOA3_CLOTH_TICK_BYTES == 190, "exact bounded native preinstall");
static inline void doa3_cloth_tick_call(uint8_t b[6])
{
 uint32_t v=DOA3_CLOTH_TICK_ENTRY-0x42afa;
 b[0]=0x2e;b[1]=0xe8;for(unsigned i=0;i<4;i++)b[i+2]=v>>(8*i);
}
static inline bool doa3_cloth_tick_profile(Doa3Read read,void*o,bool*installed,bool*hooked)
{
 bool native=false,owned=false;uint8_t b[16];
 for(unsigned i=0;i+1<DOA3_CLOTH_TICK_WRITES;i++){
  uint32_t a=doa3_cloth_tick_helpers[i].address;unsigned n=doa3_cloth_tick_helpers[i].size;
  if(!read(o,a-16,b,16)||doa3_fps_fingerprint(b,16)!=doa3_cloth_tick_prefix[i]||!read(o,a,b,n))return false;
  if(!memcmp(b,doa3_cloth_tick_helpers[i].bytes,n))owned=true;
  else{for(unsigned k=0;k<n;k++)if(b[k]!=0x90)return false;native=true;}
 }
 if(native&&owned)return false;
 uint8_t call[6];doa3_cloth_tick_call(call);
 const uint8_t original[6]={0x0f,0x8e,0xe5,0x01,0,0};
 if(!read(o,0x42af4,b,6))return false;
 *hooked=!memcmp(b,call,6);*installed=owned;
 return (*hooked&&owned)||(!*hooked&&!memcmp(b,original,6));
}
static inline void doa3_cloth_tick_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 const uint8_t original[6]={0x0f,0x8e,0xe5,0x01,0,0};
 for(unsigned k=0;k<6;k++)if(0x42af4u+k>=a&&0x42af4u+k-a<n)b[0x42af4u+k-a]=original[k];
}
static inline bool doa3_cloth_tick_supported(Doa3Read read,void*o)
{
 bool installed=false,hooked=false;if(!doa3_cloth_tick_profile(read,o,&installed,&hooked))return false;
 for(unsigned i=0;i<sizeof(doa3_cloth_tick_source)/sizeof(doa3_cloth_tick_source[0]);i++){
  uint8_t b[128];uint32_t a=doa3_cloth_tick_source[i].address;unsigned n=doa3_cloth_tick_source[i].size;
  if(!read(o,a,b,n))return false;
  doa3_cloth_tick_canonical(a,b,n);
  if(doa3_fps_fingerprint(b,n)!=doa3_cloth_tick_source[i].hash)return false;
 }
 return true;
}
typedef struct Doa3ClothTickWrite{uint32_t address;unsigned size;uint8_t bytes[15];}Doa3ClothTickWrite;
typedef struct Doa3ClothTickPlan{unsigned count;Doa3ClothTickWrite writes[DOA3_CLOTH_TICK_WRITES];}Doa3ClothTickPlan;
static inline bool doa3_cloth_tick_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed=false,hooked=false;*preparing=false;
 if(!doa3_cloth_tick_supported(read,o)||!doa3_cloth_tick_profile(read,o,&installed,&hooked))return false;
 if(fps&&fps!=60&&fps!=90&&fps!=120)return false;
 *preparing=(fps==90||fps==120)&&!hooked;return true;
}
/* Caller must first complete ordinary native cleanup, including legacy gi
 * coefficients, before installing this immutable executable owner. */
static inline bool doa3_cloth_tick_plan(Doa3Read read,void*o,bool install,Doa3ClothTickPlan*p)
{
 bool installed=false,hooked=false;p->count=0;
 if(!doa3_cloth_tick_supported(read,o)||!doa3_cloth_tick_profile(read,o,&installed,&hooked))return false;
 if(!install||hooked)return true;
 if(!installed)for(unsigned i=0;i+1<DOA3_CLOTH_TICK_WRITES;i++){
  Doa3ClothTickWrite*w=&p->writes[p->count++];w->address=doa3_cloth_tick_helpers[i].address;w->size=doa3_cloth_tick_helpers[i].size;memcpy(w->bytes,doa3_cloth_tick_helpers[i].bytes,w->size);
 }
 Doa3ClothTickWrite*w=&p->writes[p->count++];w->address=0x42af4;w->size=6;doa3_cloth_tick_call(w->bytes);return true;
}
#endif
