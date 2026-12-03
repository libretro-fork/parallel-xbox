/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_LOCOMOTION_H
#define XEMU_DOA3_LOCOMOTION_H
#include "xemu-doa3-locomotion-code.h"
static inline bool doa3_locomotion_supported(Doa3Read read,void*opaque)
{
 bool owned,retained;
 /* This validates every command-owned field before canonicalizing it below. */
 if(!doa3_command_supported(read,opaque)||!doa3_locomotion_profile(read,opaque,&owned,&retained))return false;
 static const struct {uint32_t a;unsigned n;uint64_t hash;} spans[]={
#define DOA3_LOCOMOTION_CODE(a,n,h) {a,n,h},
#include "xemu-doa3-locomotion-code.inc"
#undef DOA3_LOCOMOTION_CODE
 };
 for(unsigned i=0;i<sizeof(spans)/sizeof(spans[0]);i++){
  uint8_t b[128];if(spans[i].n>sizeof(b)||!read(opaque,spans[i].a,b,spans[i].n))return false;
  doa3_command_canonical(b,spans[i].a,spans[i].n);
  doa3_locomotion_canonical(spans[i].a,b,spans[i].n);
  if(doa3_fps_fingerprint(b,spans[i].n)!=spans[i].hash)return false;
 }
 return true;
}
static inline void doa3_locomotion_add(Doa3LocomotionPlan*p,uint32_t a,const uint8_t*b,unsigned n)
{
 Doa3LocomotionWrite*w=&p->writes[p->count++];w->address=a;w->size=n;memcpy(w->bytes,b,n);
}
static inline bool doa3_locomotion_plan(Doa3Read read,void*opaque,unsigned fps,Doa3LocomotionPlan*p)
{
 memset(p,0,sizeof(*p));if(fps&&fps!=60&&fps!=90&&fps!=120)return false;
 bool owned,retained;if(!doa3_locomotion_profile(read,opaque,&owned,&retained))return false;
 bool high=fps==90||fps==120;
 if(high&&!retained)for(unsigned i=0;i<sizeof(doa3_locomotion_helpers)/sizeof(doa3_locomotion_helpers[0]);i++)
  doa3_locomotion_add(p,doa3_locomotion_helpers[i].address,doa3_locomotion_helpers[i].bytes,doa3_locomotion_helpers[i].size);
 if(high!=owned)for(unsigned i=0;i<3;i++){
  uint32_t v=high?doa3_locomotion_callers[i].owned:doa3_locomotion_callers[i].original;uint8_t b[4];
  for(unsigned j=0;j<4;j++)b[j]=v>>(8*j);
  doa3_locomotion_add(p,doa3_locomotion_callers[i].address,b,4);
 }
 return true;
}
#endif
