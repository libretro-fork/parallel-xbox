/* Stage49 visual-only clock; owned high bit denotes exact sixth ticks. */
#ifndef XEMU_DOA3_GENRA_H
#define XEMU_DOA3_GENRA_H
#include "xemu-doa3-genra-code.h"
typedef struct Doa3GenraWrite { uint32_t address; unsigned size; bool code; uint8_t bytes[15]; } Doa3GenraWrite;
typedef struct Doa3GenraPlan { unsigned count; Doa3GenraWrite writes[DOA3_GENRA_WRITES]; } Doa3GenraPlan;
static inline bool doa3_genra_profile(Doa3Read read,void *o,bool *installed)
{
 bool native=true,owned=true;
 for(unsigned i=0;i<sizeof(doa3_genra_sites)/sizeof(doa3_genra_sites[0]);i++) {
  uint8_t b[6];unsigned n=doa3_genra_sites[i].size;
  if(!read(o,doa3_genra_sites[i].address,b,n))return false;
  native&=!memcmp(b,doa3_genra_sites[i].native,n);
  owned&=!memcmp(b,doa3_genra_sites[i].owned,n);
 }
 for(unsigned i=0;i<29;i++) {
  uint32_t address=doa3_genra_helpers[i].address;unsigned n=doa3_genra_helpers[i].size;
  uint8_t b[16];if(!read(o,address-16,b,16)||memcmp(b,doa3_genra_prefixes[i],16))return false;
  if(!read(o,address,b,n))return false;
  for(unsigned k=0;k<n;k++)native&=b[k]==0x90;
  owned&=!memcmp(b,doa3_genra_helpers[i].bytes,n);
 }
 *installed=owned;return native||owned;
}
static inline void doa3_genra_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 for(unsigned i=0;i<sizeof(doa3_genra_sites)/sizeof(doa3_genra_sites[0]);i++)for(unsigned k=0;k<doa3_genra_sites[i].size;k++) {
  uint32_t v=doa3_genra_sites[i].address+k;if(v>=a&&v-a<n)b[v-a]=doa3_genra_sites[i].native[k];
 }
}
static inline bool doa3_genra_counter_valid(Doa3Read read,void*o,bool installed)
{
 uint8_t area,stage,b[4];
 if(!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1))return false;
 /* This stage-local pool may be reused elsewhere; only stage49 types it. */
 if(stage!=0x49)return true;
 if(!read(o,DOA3_GENRA_COUNTER,b,4))return false;
 uint32_t v=doa3_fps_u32(b);
 return !(v&DOA3_GENRA_OWNED)||(installed&&(v&~DOA3_GENRA_OWNED)<DOA3_GENRA_LIMIT);
}
static inline bool doa3_genra_supported(Doa3Read read,void*o)
{
 bool installed;if(!doa3_genra_profile(read,o,&installed)||!doa3_genra_counter_valid(read,o,installed))return false;
 for(unsigned i=0;i<sizeof(doa3_genra_source)/sizeof(doa3_genra_source[0]);i++) {
  uint8_t b[128];unsigned n=doa3_genra_source[i].size;uint32_t a=doa3_genra_source[i].address;
  if(!read(o,a,b,n))return false;
  doa3_genra_canonical(a,b,n);
  if(doa3_fps_fingerprint(b,n)!=doa3_genra_source[i].hash)return false;
 }
 return true;
}
static inline bool doa3_genra_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed;uint8_t area,stage;
 if(!doa3_genra_profile(read,o,&installed)||!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1))return false;
 *preparing=(fps==90||fps==120)&&stage==0x49&&!installed;return true;
}
static inline bool doa3_genra_plan(Doa3Read read,void*o,bool install,Doa3GenraPlan*p)
{
 bool installed;p->count=0;if(!doa3_genra_supported(read,o)||!doa3_genra_profile(read,o,&installed))return false;
 if(installed||!install)return true;
 uint8_t area,stage;
 if(!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1)||stage!=0x49)return false;
 /* No host-side clock conversion. A real visual increment establishes the
  * high-bit epoch in the same writable clock; zero resets remain native. */
 for(unsigned i=0;i<sizeof(doa3_genra_helpers)/sizeof(doa3_genra_helpers[0]);i++) {
  Doa3GenraWrite*w=&p->writes[p->count++];w->address=doa3_genra_helpers[i].address;w->size=doa3_genra_helpers[i].size;w->code=true;memcpy(w->bytes,doa3_genra_helpers[i].bytes,w->size);
 }
 for(unsigned i=0;i<sizeof(doa3_genra_sites)/sizeof(doa3_genra_sites[0]);i++) {
  Doa3GenraWrite*w=&p->writes[p->count++];w->address=doa3_genra_sites[i].address;w->size=doa3_genra_sites[i].size;w->code=true;memcpy(w->bytes,doa3_genra_sites[i].owned,w->size);
 }
 return true;
}
#endif
