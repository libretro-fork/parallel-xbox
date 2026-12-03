/* Scoped state49 linear radial feedback; retained immutable epoch through OFF. */
#ifndef XEMU_DOA3_RADIAL_H
#define XEMU_DOA3_RADIAL_H
#include "xemu-doa3-oscillator.h"
#include "xemu-doa3-radial-code.h"
/* Included after the oscillator owner: its complete profile protects the
 * overlapping source identity at EBAE7 before canonicalization. */
typedef struct Doa3RadialWrite { uint32_t address; unsigned size; bool code; uint8_t bytes[15]; } Doa3RadialWrite;
typedef struct Doa3RadialPlan { unsigned count; Doa3RadialWrite writes[DOA3_RADIAL_WRITES]; } Doa3RadialPlan;
static inline bool doa3_radial_profile(Doa3Read read,void*o,bool*installed)
{
 bool native=true,owned=true;
 for(unsigned i=0;i<sizeof(doa3_radial_sites)/sizeof(doa3_radial_sites[0]);i++) {
  uint8_t b[5];unsigned n=doa3_radial_sites[i].size;
  if(!read(o,doa3_radial_sites[i].address,b,n))return false;
  native&=!memcmp(b,doa3_radial_sites[i].native,n);
  owned&=!memcmp(b,doa3_radial_sites[i].owned,n);
 }
 for(unsigned i=0;i<DOA3_RADIAL_HELPERS;i++) {
  uint8_t b[31];uint32_t a=doa3_radial_helpers[i].address;unsigned n=doa3_radial_helpers[i].size;
  if(!doa3_packet_read(read,o,a,n,b)||memcmp(b,doa3_radial_prefixes[i],16))return false;
  for(unsigned k=0;k<n;k++)native&=b[16+k]==0x90;
  owned&=!memcmp(b+16,doa3_radial_helpers[i].bytes,n);
 }
 *installed=owned;return native||owned;
}
static inline void doa3_radial_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 for(unsigned i=0;i<sizeof(doa3_radial_sites)/sizeof(doa3_radial_sites[0]);i++)for(unsigned k=0;k<doa3_radial_sites[i].size;k++) {
  uint32_t v=doa3_radial_sites[i].address+k;if(v>=a&&v-a<n)b[v-a]=doa3_radial_sites[i].native[k];
 }
 /* Some guarded ranges include terminal padding; only a complete profile
  * admits these helpers, and their native identity is uniformly NOP. */
 for(unsigned i=0;i<DOA3_RADIAL_HELPERS;i++)for(unsigned k=0;k<doa3_radial_helpers[i].size;k++) {
  uint32_t v=doa3_radial_helpers[i].address+k;if(v>=a&&v-a<n)b[v-a]=0x90;
 }
}
static inline bool doa3_radial_clock_valid(Doa3Read read,void*o,bool installed)
{
 uint8_t b[4];if(!read(o,0x492338,b,4))return false;uint32_t v=doa3_fps_u32(b);
 if(!(v&0x80000000u))return true;
 if(!installed||(v&~0x800001ffu)||(v&31u)>18||((v>>5)&7u)>5||((v&0x100u)&&(v&31u)!=18))return false;
 for(unsigned i=0;i<3;i++) {
  if(!read(o,(uint32_t[]){0x492328,0x492334,0x49233c}[i],b,4))return false;
  if(doa3_fps_u32(b)!=(i==2?3u:0u))return false;
 }
 for(unsigned i=0;i<3;i++) {
  static const uint32_t address[3]={0x492340,0x492344,0x492388};
  static const uint32_t value[3]={0,0x3f800000u,0};
  if(!read(o,address[i],b,4)||doa3_fps_u32(b)!=value[i])return false;
 }
   /* The only alternate generic curve consumer walks this disjoint pool.
  * Capacity0 is pre-initialization; a nonempty pool has a fixed authored base. */
 if(!read(o,0x4937c8,b,4)||doa3_fps_u32(b)>16)return false;
 if(doa3_fps_u32(b)&&(!read(o,0x4937d0,b,4)||doa3_fps_u32(b)!=0x4923c8))return false;
 if(!read(o,0x492374,b,4)||doa3_fps_u32(b))return false;
 if(!read(o,0x492370,b,4)||(doa3_fps_u32(b)!=0&&doa3_fps_u32(b)!=UINT32_MAX))return false;
 if(!read(o,0x49238c,b,2)||b[0]>220||b[1]>220)return false;
 return true;
}
static inline bool doa3_radial_supported(Doa3Read read,void*o)
{
 bool installed;if(!doa3_oscillator_supported(read,o)||!doa3_radial_profile(read,o,&installed)||!doa3_radial_clock_valid(read,o,installed))return false;
 for(unsigned i=0;i<sizeof(doa3_radial_source)/sizeof(doa3_radial_source[0]);i++) {
  uint8_t b[128];unsigned n=doa3_radial_source[i].size;uint32_t a=doa3_radial_source[i].address;
  if(!read(o,a,b,n))return false;
  doa3_genra_canonical(a,b,n);doa3_oscillator_canonical(a,b,n);doa3_radial_canonical(a,b,n);
  if(doa3_fps_fingerprint(b,n)!=doa3_radial_source[i].hash)return false;
 }
 return true;
}
static inline bool doa3_radial_preparing(Doa3Read read,void*o,unsigned fps,bool*preparing)
{
 bool installed;uint8_t area,stage;
 if(!doa3_radial_profile(read,o,&installed)||!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1))return false;
 *preparing=(fps==90||fps==120)&&stage==0x49&&!installed;return true;
}
static inline bool doa3_radial_plan(Doa3Read read,void*o,bool install,Doa3RadialPlan*p)
{
 bool installed;p->count=0;if(!doa3_radial_supported(read,o)||!doa3_radial_profile(read,o,&installed))return false;
 if(installed||!install)return true;
 uint8_t area,stage;if(!read(o,0x48e611,&area,1)||area>1||!read(o,0x484d74+area,&stage,1)||stage!=0x49)return false;
 for(unsigned i=0;i<DOA3_RADIAL_HELPERS;i++) {
  Doa3RadialWrite*w=&p->writes[p->count++];w->address=doa3_radial_helpers[i].address;w->size=doa3_radial_helpers[i].size;w->code=true;memcpy(w->bytes,doa3_radial_helpers[i].bytes,w->size);
 }
 for(unsigned i=0;i<sizeof(doa3_radial_sites)/sizeof(doa3_radial_sites[0]);i++) {
  Doa3RadialWrite*w=&p->writes[p->count++];w->address=doa3_radial_sites[i].address;w->size=doa3_radial_sites[i].size;w->code=true;memcpy(w->bytes,doa3_radial_sites[i].owned,w->size);
 }
 return true;
}
#endif
