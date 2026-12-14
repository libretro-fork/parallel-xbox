/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_COMMON_POINTERS_H
#define XEMU_NGB_COMMON_POINTERS_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define NGB_COMMON_FILE_BYTES UINT32_C(681152)
typedef bool (*NgbPointerWordRead)(void *,uint32_t,uint32_t *);
typedef struct NgbPointerCheck {
 NgbPointerWordRead source,guest;
 void *opaque;
 uint32_t base,words;
 uint64_t hash;
} NgbPointerCheck;
/* Reads only native table words, not animation data. Shared child tables are
 * visited once. No returned view, payload snapshot, or persistent host cache. */
static inline bool ngb_pointer_word(NgbPointerCheck *c,uint32_t offset,uint32_t *value)
{
 uint32_t v,actual;
 if(!c||!c->source||!value||(offset&3)||offset>NGB_COMMON_FILE_BYTES-4||
    c->words>=8192||!c->source(c->opaque,offset,&v)||v>=NGB_COMMON_FILE_BYTES)return false;
 c->words++;
 const uint32_t pair[]={offset,v};
 for(unsigned i=0;i<2;i++)for(unsigned k=0;k<4;k++) {
  c->hash^=(uint8_t)(pair[i]>>(8*k));c->hash*=UINT64_C(1099511628211);
 }
 if(c->guest&&(!c->guest(c->opaque,c->base+offset,&actual)||actual!=(v?c->base+v:0)))return false;
 *value=v;return true;
}
static inline bool ngb_common_pointer_walk(NgbPointerWordRead source,NgbPointerWordRead guest,
                                          void *opaque,uint32_t base)
{
 if(!source)return false;
 NgbPointerCheck c={source,guest,opaque,base,0,UINT64_C(14695981039346656037)};
 uint32_t roots[1024],seen[128];unsigned count=0,unique=0;
 for(;count<1024;count++) {
  if(!ngb_pointer_word(&c,count*4,&roots[count]))return false;
  if(!roots[count])break;
 }
 if(count!=942)return false;
 for(unsigned i=0;i<count;i++) {
  bool visited=false;
  for(unsigned j=0;j<unique;j++)if(seen[j]==roots[i]){visited=true;break;}
  if(visited)continue;
  if(unique>=128)return false;
  seen[unique++]=roots[i];
  for(uint32_t offset=roots[i];;offset+=4) {
   uint32_t v;if(!ngb_pointer_word(&c,offset,&v))return false;if(!v)break;
  }
 }
 return unique==126&&c.words==6613&&c.hash==UINT64_C(0x9290e7512670c1c1);
}
/* Separate wrappers keep native lower and reserved upper roles disjoint. */
static inline bool ngb_common_pointer_check(NgbPointerWordRead source,NgbPointerWordRead guest,
                                          void *opaque,uint32_t base)
{
 if(guest&&(base<0x84013000||base>0x88000000-NGB_COMMON_FILE_BYTES))return false;
 return ngb_common_pointer_walk(source,guest,opaque,base);
}
static inline bool ngb_common_native_pointers(NgbPointerWordRead source,NgbPointerWordRead guest,
                                             void *opaque,uint32_t base)
{
 return guest&&base>=0x80001000&&base<=0x84000000-NGB_COMMON_FILE_BYTES&&
        ngb_common_pointer_walk(source,guest,opaque,base);
}
static inline bool ngb_common_source_pointers(NgbPointerWordRead source,void *opaque)
{return ngb_common_pointer_check(source,NULL,opaque,0);}
static inline bool ngb_common_restored_pointers(NgbPointerWordRead source,NgbPointerWordRead guest,
                                               void *opaque,uint32_t base)
{return guest&&ngb_common_pointer_check(source,guest,opaque,base);}
#endif
