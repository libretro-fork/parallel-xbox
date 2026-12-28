/* KO-only clock: exact sixth-native ticks, never current FPS minus old ticks. */
#ifndef XEMU_DOA3_KO_H
#define XEMU_DOA3_KO_H
#include "xemu-doa3-ko-code.h"
#include "xemu-doa3-ready.h"
#define DOA3_KO_WRITES 24
typedef struct Doa3KoWrite {uint32_t address;unsigned size;bool code;uint8_t bytes[15];} Doa3KoWrite;
typedef struct Doa3KoPlan {unsigned count;Doa3KoWrite writes[DOA3_KO_WRITES];} Doa3KoPlan;
static inline bool doa3_ko_u32(Doa3Read read,void*o,uint32_t a,uint32_t*v)
{uint8_t b[4];if(!read(o,a,b,4))return false;*v=doa3_fps_u32(b);return true;}
static inline bool doa3_ko_profile(Doa3Read read,void*o,bool*owned,bool*helpers)
{
 bool ready;if(!doa3_ready_profile(read,o,&ready))return false;
 bool first=true,hn=false,hh=false;
 for(unsigned i=0;i<sizeof(doa3_ko_sites)/sizeof(doa3_ko_sites[0]);i++){
  uint8_t b[7];unsigned n=doa3_ko_sites[i].size;
  if(!read(o,doa3_ko_sites[i].address,b,n))return false;
  if(ready&&doa3_ko_sites[i].address==0x533c3)continue;
  bool high=!memcmp(b,doa3_ko_sites[i].owned,n),native=!memcmp(b,doa3_ko_sites[i].native,n);
  if(!high&&!native)return false;
  if(first){*owned=high;first=false;}else if(*owned!=high)return false;
 }
 for(unsigned i=0;i<sizeof(doa3_ko_helpers)/sizeof(doa3_ko_helpers[0]);i++){
  uint8_t b[16];unsigned n=doa3_ko_helpers[i].size;
  if(!read(o,doa3_ko_helpers[i].address-1,b,n+1)||b[0]!=0xc3)return false;
  if(!memcmp(b+1,doa3_ko_helpers[i].bytes,n))hh=true;
  else{for(unsigned k=1;k<=n;k++)if(b[k]!=0x90)return false;hn=true;}
 }
 if((hh&&hn)||(*owned&&!hh))return false;
 *helpers=hh;return true;
}
static inline void doa3_ko_canonical(uint32_t a,uint8_t*b,unsigned n)
{
 doa3_ready_canonical(a,b,n);
 for(unsigned i=0;i<sizeof(doa3_ko_sites)/sizeof(doa3_ko_sites[0]);i++)
  for(unsigned k=0;k<doa3_ko_sites[i].size;k++){
   uint32_t v=doa3_ko_sites[i].address+k;if(v>=a&&v-a<n)b[v-a]=doa3_ko_sites[i].native[k];
  }
}
static inline bool doa3_ko_supported(Doa3Read read,void*o)
{
 bool owned=false,helpers=false;if(!doa3_ko_profile(read,o,&owned,&helpers))return false;
 for(unsigned i=0;i<sizeof(doa3_ko_source)/sizeof(doa3_ko_source[0]);i++){
  uint8_t b[128];if(!read(o,doa3_ko_source[i].address,b,doa3_ko_source[i].size))return false;
  doa3_ko_canonical(doa3_ko_source[i].address,b,doa3_ko_source[i].size);
  if(doa3_fps_fingerprint(b,doa3_ko_source[i].size)!=doa3_ko_source[i].hash)return false;
 }
 return true;
}
static inline bool doa3_ko_add(Doa3KoPlan*p,uint32_t a,const void*b,unsigned n,bool code)
{if(p->count>=DOA3_KO_WRITES||n>15)return false;Doa3KoWrite*w=&p->writes[p->count++];w->address=a;w->size=n;w->code=code;memcpy(w->bytes,b,n);return true;}
static inline bool doa3_ko_word(Doa3KoPlan*p,uint32_t a,uint32_t v)
{uint8_t b[4];for(unsigned i=0;i<4;i++)b[i]=v>>(8*i);return doa3_ko_add(p,a,b,4,false);}
static inline bool doa3_ko_plan(Doa3Read read,void*o,unsigned fps,Doa3KoPlan*p)
{
 p->count=0;bool old=false,helpers=false;uint8_t state,pending;uint32_t phase,kind,remaining=0,elapsed;
 if(!doa3_ko_profile(read,o,&old,&helpers)||!read(o,0x480b70,&state,1)||state>4||
    !doa3_ko_u32(read,o,0x4a0474,&phase)||phase>6||
    !read(o,0x4705c2,&pending,1)||!doa3_ko_u32(read,o,0x4917c8,&kind)||
    /* The counters move every frame: they are read only where they matter */
    (kind==5&&!doa3_ko_u32(read,o,0x4917cc,&remaining)))return false;
 if(fps&&fps!=60&&fps!=90&&fps!=120)return false;
 bool active=kind==5&&(int32_t)remaining>0;
 bool pending_ko=state==1&&phase==2&&pending==5;
 bool wanted=((fps==90||fps==120)&&state==1&&(phase==1||(phase==2&&(pending_ko||active))))||
             (old&&(active||pending_ko));
 if(old&&active&&remaining>360)return false;
 if(wanted&&!old&&active){
  /* The legacy counter pair carries its construction rate even if the global
   * rate changed later. No host duration or current-rate estimate is used. */
  if(!doa3_ko_u32(read,o,0x4917d0,&elapsed)||remaining>120||elapsed>120)return false;
  uint32_t origin=remaining+elapsed;
  if(origin!=60&&origin!=90&&origin!=120)return false;
  if(!doa3_ko_word(p,0x4917cc,remaining*(360/origin)))return false;
 }
 if(wanted&&!helpers)for(unsigned i=0;i<sizeof(doa3_ko_helpers)/sizeof(doa3_ko_helpers[0]);i++)
  if(!doa3_ko_add(p,doa3_ko_helpers[i].address,doa3_ko_helpers[i].bytes,doa3_ko_helpers[i].size,true))return false;
 bool ready;if(!doa3_ready_profile(read,o,&ready))return false;
 if(wanted!=old)for(unsigned i=0;i<sizeof(doa3_ko_sites)/sizeof(doa3_ko_sites[0]);i++) {
  if(ready&&doa3_ko_sites[i].address==0x533c3)continue;
  if(!doa3_ko_add(p,doa3_ko_sites[i].address,wanted?doa3_ko_sites[i].owned:doa3_ko_sites[i].native,doa3_ko_sites[i].size,doa3_ko_sites[i].code))return false;
 }
 return true;
}
#endif
