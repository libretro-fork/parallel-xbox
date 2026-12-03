/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_OSCILLATOR_H
#define XEMU_DOA3_OSCILLATOR_H
#include "xemu-doa3-genra.h"
#include "xemu-doa3-oscillator-code.h"
#include "xemu-doa3-packet-read.h"
typedef struct Doa3OscillatorWrite {uint32_t address;unsigned size;bool code;uint8_t bytes[15];} Doa3OscillatorWrite;
typedef struct Doa3OscillatorPlan {unsigned count;Doa3OscillatorWrite writes[DOA3_OSCILLATOR_WRITES];} Doa3OscillatorPlan;
static inline bool doa3_oscillator_profile(Doa3Read read,void*o,bool*installed)
{
 bool native=true,owned=true;
 for(unsigned i=0;i<sizeof(doa3_oscillator_helpers)/sizeof(doa3_oscillator_helpers[0]);i++) {
  uint32_t a=doa3_oscillator_helpers[i].address;unsigned n=doa3_oscillator_helpers[i].size;uint8_t b[31];
  if(!doa3_packet_read(read,o,a,n,b)||memcmp(b,doa3_oscillator_prefixes[i],16))return false;
  for(unsigned k=0;k<n;k++)native&=b[16+k]==0x90;
  owned&=!memcmp(b+16,doa3_oscillator_helpers[i].bytes,n);
 }
 for(unsigned i=0;i<1;i++) {
  uint8_t b[6];if(!read(o,doa3_oscillator_sites[i].address,b,6))return false;
  native&=!memcmp(b,doa3_oscillator_sites[i].native,6);owned&=!memcmp(b,doa3_oscillator_sites[i].owned,6);
 }
 *installed=owned;return native||owned;
}
static inline void doa3_oscillator_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 for(unsigned i=0;i<1;i++)for(unsigned k=0;k<6;k++) {
  uint32_t at=doa3_oscillator_sites[i].address+k;if(at>=a&&at-a<n)b[at-a]=doa3_oscillator_sites[i].native[k];
 }
}
static inline bool doa3_oscillator_owner(Doa3Read read,void*o,bool*active)
{
 uint8_t area,stage,state;*active=false;
 if(!read(o,0x480b70,&state,1)||state>4||!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1))return false;
 /* Immutable preparation may precede phase2; guest runtime scope stays phase2. */
 *active=state==1&&stage==0x49;
 return true;
}
static inline bool doa3_oscillator_supported(Doa3Read read,void*o)
{
 bool installed,active,genra;
 if(!doa3_oscillator_profile(read,o,&installed)||!doa3_oscillator_owner(read,o,&active)||!doa3_genra_supported(read,o)||!doa3_genra_profile(read,o,&genra)||(installed&&!genra))return false;
 for(unsigned i=0;i<sizeof(doa3_oscillator_source)/sizeof(doa3_oscillator_source[0]);i++) {
  uint8_t b[128];unsigned n=doa3_oscillator_source[i].size;uint32_t a=doa3_oscillator_source[i].address;
  if(!read(o,a,b,n))return false;
  doa3_oscillator_canonical(a,b,n);doa3_genra_canonical(a,b,n);
  if(doa3_fps_fingerprint(b,n)!=doa3_oscillator_source[i].hash)return false;
 }
 return true;
}
static inline bool doa3_oscillator_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed,active,genra;*preparing=false;
 if(fps&&fps!=60&&fps!=90&&fps!=120)return false;
 if(!doa3_oscillator_profile(read,o,&installed)||!doa3_oscillator_owner(read,o,&active)||!doa3_genra_profile(read,o,&genra))return false;
 *preparing=active&&genra&&(fps==90||fps==120)&&!installed;return true;
}
static inline bool doa3_oscillator_plan(Doa3Read read,void*o,unsigned fps,Doa3OscillatorPlan*p)
{
 bool preparing;p->count=0;
 if(!doa3_oscillator_supported(read,o)||!doa3_oscillator_preparing(read,o,fps,&preparing))return false;
 if(!preparing)return true;
 for(unsigned i=0;i<sizeof(doa3_oscillator_helpers)/sizeof(doa3_oscillator_helpers[0]);i++) {
  Doa3OscillatorWrite*w=&p->writes[p->count++];w->address=doa3_oscillator_helpers[i].address;w->size=doa3_oscillator_helpers[i].size;w->code=true;memcpy(w->bytes,doa3_oscillator_helpers[i].bytes,w->size);
 }
 for(unsigned i=0;i<1;i++) {
  Doa3OscillatorWrite*w=&p->writes[p->count++];w->address=doa3_oscillator_sites[i].address;w->size=6;w->code=true;memcpy(w->bytes,doa3_oscillator_sites[i].owned,6);
 }
 return true;
}
#endif
