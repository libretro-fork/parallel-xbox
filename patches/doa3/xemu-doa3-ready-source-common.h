/* Pure original-USA/4627 provenance; RAM-only reader at the owning CPU instruction boundary; caller holds
 * stable metadata/mapping ownership (a globally paused VM is not required).
 * Does not attest destination ownership, black visibility or host media. */
#ifndef XEMU_DOA3_READY_SOURCE_COMMON_H
#define XEMU_DOA3_READY_SOURCE_COMMON_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "xemu-doa3-ready-read.h"
typedef Doa3ReadyRead Doa3ReadySourceRead;
typedef struct Doa3ReadySourceSpan { uint32_t address,bytes;uint64_t hash; } Doa3ReadySourceSpan;
static const Doa3ReadySourceSpan doa3_ready_source_spans[]={
 {0x168e00u,528u,UINT64_C(0x279aca71c02ce457)},
 {0x16be40u,107u,UINT64_C(0x257a52781244b575)},
 {0x16b940u,131u,UINT64_C(0x41f217d9beb66d21)},
 {0x16c160u,79u,UINT64_C(0x6a7608e4ff78842d)},
 {0x16c2b0u,416u,UINT64_C(0x05ceb86b30b711e5)},
 {0x16c780u,96u,UINT64_C(0xab531a4d4625e035)},
 {0x16c970u,145u,UINT64_C(0xe335c017c40e796b)},
 {0x16ca10u,265u,UINT64_C(0xc09a62f684814f91)},
 {0x16d0f0u,145u,UINT64_C(0xbd74ec86744eb30b)},
 {0x16d190u,21u,UINT64_C(0x735d31c95279ddfc)},
 {0x1717e0u,321u,UINT64_C(0xf3950766e5fcb970)},
 {0x171510u,129u,UINT64_C(0xceb1c282cc5b42b6)},
 {0x3bef68u,104u,UINT64_C(0x026619fc9f57825a)},
 {0x80020912u,222u,UINT64_C(0x8dff939045c65c35)},
 {0x800209f0u,502u,UINT64_C(0xbd6000a6c1d76d6a)},
 {0x80020d17u,144u,UINT64_C(0x8fc02836a5652e9a)},
 {0x8001841du,294u,UINT64_C(0x6117244519c03ddc)},
 {0x80018619u,38u,UINT64_C(0x07e00fb413776a27)},
};
static inline uint32_t drs32(const uint8_t*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static inline unsigned drs16(const uint8_t*p){return p[0]|(unsigned)p[1]<<8;}
static inline bool drsp(uint32_t a,unsigned n){return a>=0x10000u&&!(a&3u)&&a<=UINT32_MAX-n;}
static inline bool drsr(Doa3ReadySourceRead r,void*o,uint32_t a,void*b,unsigned n){return n&&n<=256&&a>=0x10000&&a<=UINT32_MAX-n&&r(o,a,b,n);}
static inline bool drsw(Doa3ReadySourceRead r,void*o,uint32_t a,uint32_t*v){uint8_t b[4];if(!drsr(r,o,a,b,4))return false;*v=drs32(b);return true;}
static inline bool drseq(Doa3ReadySourceRead r,void*o,uint32_t a,const char*s,unsigned n){uint8_t b[128];return n<=128&&drsr(r,o,a,b,n)&&!memcmp(b,s,n);}
static inline bool doa3_ready_source_guards(Doa3ReadySourceRead r,void*o){
 uint8_t b[128];if(!drsr(r,o,0x80010a10u,b,8)||memcmp(b,"\1\0\0\0\23\22\1\0",8))return false;
 for(unsigned i=0;i<sizeof(doa3_ready_source_spans)/sizeof(doa3_ready_source_spans[0]);i++){
  const Doa3ReadySourceSpan*s=&doa3_ready_source_spans[i];uint64_t h=UINT64_C(14695981039346656037);
  for(unsigned j=0;j<s->bytes;){unsigned n=s->bytes-j;if(n>128)n=128;
   if(!drsr(r,o,s->address+j,b,n))return false;
   for(unsigned k=0;k<n;k++){h=(h^b[k])*UINT64_C(1099511628211);}j+=n;
  }if(h!=s->hash)return false;
 }return true;
}
/* Asset-free fixtures replace immutable byte transport only, not algorithms. */
#ifndef DOA3_READY_SOURCE_GUARDS
#define DOA3_READY_SOURCE_GUARDS(r,o) doa3_ready_source_guards(r,o)
#endif
static inline uint32_t drsh(const char*s,unsigned n){uint32_t h=0;for(unsigned i=0;i<n;i++)h=h*3u+(h>>1)+((uint8_t)s[i]|32u);return h%11;}
static inline bool drsfind(Doa3ReadySourceRead r,void*o,uint32_t dir,const char*name,unsigned len,uint32_t*out){
 uint32_t p,seen[32],result=0;unsigned count=0;bool found=false;
 if(!drsp(dir,44)||!drsw(r,o,dir+4*drsh(name,len),&p))return false;
 while(p){uint8_t b[32],n[32];if(count==32||!drsp(p,32))return false;
  for(unsigned i=0;i<count;i++){if(seen[i]==p)return false;}seen[count++]=p;
  if(!drsr(r,o,p,b,32))return false;
  unsigned l=drs16(b+8);if(l==len){if(l>32||!drsr(r,o,drs32(b+12),n,l))return false;
   bool same=true;for(unsigned i=0;i<l;i++){if((n[i]|32u)!=((uint8_t)name[i]|32u))same=false;}
   if(same){if(found)return false;found=true;result=p+32;}
  }p=drs32(b);
 }if(!found)return false;*out=result;return true;
}
static inline bool drsns(Doa3ReadySourceRead r,void*o,uint32_t*cd,uint32_t*mount){
 uint32_t dos,root,link,dir,dev,t,fast;uint8_t b[12];
 if(!drsw(r,o,0x8003abac,&dos)||!drsw(r,o,0x8003abb0,&root)||!drsfind(r,o,dos,"D:",2,&link)||
 !drsw(r,o,link-8,&t)||t!=0x80010d54u||!drsr(r,o,link,b,12))return false;
 uint32_t target=drs32(b),name=drs32(b+8);
 if(drs16(b+4)!=14||drs16(b+6)<14||!drseq(r,o,name,"\\Device\\CdRom0",14)||
 !drsw(r,o,0x8003ac0c,&fast)||fast!=target||!drsfind(r,o,root,"Device",6,&dir)||
 !drsw(r,o,dir-8,&t)||t!=0x80010d38u||!drsfind(r,o,dir,"CdRom0",6,&dev)||dev!=target||
 !drsw(r,o,dev-8,&t)||t!=0x80010a44u||!drsp(dev,0x48)||!drsr(r,o,dev,b,4)||drs16(b)!=3||
 !drsw(r,o,dev+12,&t)||!drsp(t,0x48))return false;
 *cd=dev;*mount=t;return true;
}
static inline bool drsdevice(Doa3ReadySourceRead r,void*o){
 if(!drseq(r,o,0xb24fe0,"WX",3))return false;
 for(unsigned i=0;i<32;i++){uint8_t b[16];if(!drsr(r,o,0xb25260+16*i,b,16))return false;
  if(b[4]=='W'&&b[5]=='X'){uint32_t p=drs32(b),v;return p==0x3bef68&&drsw(r,o,p+0x60,&v)&&!v;}
 }return false;
}
static inline bool drscache(Doa3ReadySourceRead r,void*o){
 uint32_t cb;if(!drsw(r,o,0xb25610,&cb))return false;if(!cb)return true;if(cb!=0x16d190)return false;
 for(unsigned i=0;i<16;i++){uint8_t b[48];if(!drsr(r,o,0xc057c0+48*i,b,48))return false;
  if(!drs32(b))continue;
  /* +2C is native scratch reset to +28 on each lookup, not an endpoint. */
  uint32_t prefix=drs32(b+0x18),count=drs32(b+0x24),p=drs32(b+0x28);uint8_t pre[4];
  if(!drsr(r,o,prefix,pre,4))return false;
  /* Unknown prefix splitting could also concatenate to the same full path. */
  unsigned letter=pre[0]|32u;
  if(letter<'a'||letter>'z'||pre[1]!=':'||pre[2])return false;
  if(letter!='d')continue;
  if(count>64)return false;
  uint32_t seen[64];
  for(unsigned j=0;j<count;j++){uint8_t e[32];if(!drsp(p,32))return false;
   for(unsigned k=0;k<j;k++){if(seen[k]==p)return false;}seen[j]=p;
   if(!drsr(r,o,p,e,32))return false;
   static const char n[]="\\loadfile.afs";uint8_t name[sizeof(n)];bool same=true;
   if(!drsr(r,o,drs32(e+12),name,sizeof(name)))return false;
   for(unsigned k=0;k<sizeof(n);k++){if((name[k]|32u)!=((uint8_t)n[k]|32u))same=false;}
   if(same&&drs32(e))return false;
   p=drs32(e+8);
  }
 }return true;
}
#endif
