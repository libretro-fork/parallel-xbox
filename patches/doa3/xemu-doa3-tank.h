/* The DOATEC tank clone has a stage countdown distinct from its dt-scaled
 * animation clock. Constructor-established bit15 marks exact sixth ticks;
 * an old save's unmarked partial cycle keeps its original remaining draws. */
#ifndef XEMU_DOA3_TANK_H
#define XEMU_DOA3_TANK_H
#include "xemu-doa3-tank-code.h"
typedef struct Doa3TankWrite { uint32_t address; unsigned size; bool code; uint8_t bytes[15]; } Doa3TankWrite;
typedef struct Doa3TankPlan { unsigned count; Doa3TankWrite writes[DOA3_TANK_WRITES]; } Doa3TankPlan;
static inline bool doa3_tank_profile(Doa3Read read,void *o,bool *installed)
{
 bool native=true,owned=true;
 for(unsigned i=0;i<sizeof(doa3_tank_sites)/sizeof(doa3_tank_sites[0]);i++) {
  uint8_t b[7];unsigned n=doa3_tank_sites[i].size;
  if(!read(o,doa3_tank_sites[i].address,b,n))return false;
  native&=!memcmp(b,doa3_tank_sites[i].native,n);
  owned&=!memcmp(b,doa3_tank_sites[i].owned,n);
 }
 for(unsigned i=0;i<sizeof(doa3_tank_helpers)/sizeof(doa3_tank_helpers[0]);i++) {
  uint8_t b[16];unsigned n=doa3_tank_helpers[i].size;
  if(!read(o,doa3_tank_helpers[i].address-16,b,16)||memcmp(b,doa3_tank_prefixes[i],16))return false;
  if(!read(o,doa3_tank_helpers[i].address,b,n))return false;
  for(unsigned k=0;k<n;k++){native&=b[k]==0x90;owned&=b[k]==doa3_tank_helpers[i].bytes[k];}
 }
 *installed=owned;return native||owned;
}
static inline void doa3_tank_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 for(unsigned i=0;i<sizeof(doa3_tank_sites)/sizeof(doa3_tank_sites[0]);i++)for(unsigned k=0;k<doa3_tank_sites[i].size;k++) {
  uint32_t v=doa3_tank_sites[i].address+k;if(v>=a&&v-a<n)b[v-a]=doa3_tank_sites[i].native[k];
 }
}
static inline bool doa3_tank_supported(Doa3Read read,void*o)
{
 bool installed;if(!doa3_tank_profile(read,o,&installed))return false;
 for(unsigned i=0;i<sizeof(doa3_tank_source)/sizeof(doa3_tank_source[0]);i++) {
  uint8_t b[128];unsigned n=doa3_tank_source[i].size;uint32_t a=doa3_tank_source[i].address;
  if(!read(o,a,b,n))return false;
  doa3_tank_canonical(a,b,n);
  if(doa3_fps_fingerprint(b,n)!=doa3_tank_source[i].hash)return false;
 }
 return true;
}
static inline bool doa3_tank_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed;uint8_t area,stage;
 if(!doa3_tank_profile(read,o,&installed)||!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1))return false;
 *preparing=(fps==90||fps==120)&&stage==0x35&&!installed;return true;
}
static inline bool doa3_tank_plan(Doa3Read read,void*o,bool install,Doa3TankPlan*p)
{
 bool installed;p->count=0;if(!doa3_tank_supported(read,o)||!doa3_tank_profile(read,o,&installed))return false;
 if(!install&&!installed)return true;
 uint8_t area,stage;
 if(!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1))return false;
 /* Other stages may reuse this pool. Source identity remains global, but
  * only the immutable active-stage35 tuple gives the timer its type. */
 if(stage!=0x35)return installed;
 uint8_t timer[2];if(!read(o,0x890bc4,timer,2))return false;
 unsigned value=timer[0]|((unsigned)timer[1]<<8);
 if(value&0x8000){if(!installed||!(value&0x7fff)||(value&0x7fff)>1080)return false;}
 else if(value>180)return false;
 if(installed)return true;
 /* No live counter conversion: old unmarked saves retain one partial cycle.
  * Only a real native constructor may establish the owned clock epoch. */
 for(unsigned i=0;i<sizeof(doa3_tank_helpers)/sizeof(doa3_tank_helpers[0]);i++) {
  Doa3TankWrite*w=&p->writes[p->count++];w->address=doa3_tank_helpers[i].address;w->size=doa3_tank_helpers[i].size;w->code=true;memcpy(w->bytes,doa3_tank_helpers[i].bytes,w->size);
 }
 for(unsigned i=0;i<sizeof(doa3_tank_sites)/sizeof(doa3_tank_sites[0]);i++) {
  Doa3TankWrite*w=&p->writes[p->count++];w->address=doa3_tank_sites[i].address;w->size=doa3_tank_sites[i].size;w->code=true;memcpy(w->bytes,doa3_tank_sites[i].owned,w->size);
 }
 return true;
}
#endif
