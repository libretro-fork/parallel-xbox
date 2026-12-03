/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "xemu-doa3-fps.h"
static uint8_t memory[0x200000];
static bool read_bytes(void *opaque,uint32_t a,void *b,unsigned n) {
 (void)opaque;
 if(a>=sizeof(memory)||n>sizeof(memory)-a||n>4096-(a&4095))return false;
 memcpy(b,memory+a,n);return true;
}
static void reset(void) {
 memset(memory,0,sizeof(memory));
 for(unsigned i=0;i<sizeof(doa3_locomotion_helpers)/sizeof(doa3_locomotion_helpers[0]);i++) {
  unsigned a=doa3_locomotion_helpers[i].address;
  memory[a-1]=0xc3;memset(memory+a,0x90,doa3_locomotion_helpers[i].size);
 }
 for(unsigned i=0;i<3;i++) {
  unsigned a=doa3_locomotion_callers[i].address;
  memory[a-1]=0xe8;
  uint32_t v=doa3_locomotion_callers[i].original;
  for(unsigned j=0;j<4;j++)memory[a+j]=v>>(8*j);
 }
}
static void apply(const Doa3LocomotionPlan *p) {
 assert(p->count<=DOA3_LOCOMOTION_WRITES);
 for(unsigned i=0;i<p->count;i++) {
  const Doa3LocomotionWrite *w=&p->writes[i];assert(w->size<=15);
  memcpy(memory+w->address,w->bytes,w->size);
 }
}
static void store(uint32_t address, uint32_t value, unsigned size)
{
 for(unsigned j=0;j<size;j++)memory[address+j]=value>>(8*j);
}
static void write_bytes(void *opaque,uint32_t a,const void *b,unsigned n)
{
 (void)opaque;assert(a+n<=sizeof(memory));memcpy(memory+a,b,n);
}
static void command_seed(unsigned rate)
{
 for(unsigned i=0;i<DOA3_COMMAND_SITES;i++) {
  memory[doa3_command_sib[i]]=rate==60?0x80:0xc0;
  memory[doa3_command_sib[i]+1]=doa3_command_round(i,rate);
  store(doa3_command_magic[i],rate==120?0x38e38e39:0x2aaaaaab,4);
 }
 for(unsigned i=0;i<DOA3_COMMAND_GATES;i++)memory[doa3_command_gates[i].address]=doa3_command_gate_value(i,rate);
 for(unsigned i=0;i<DOA3_COMMAND_WORDS;i++)store(doa3_command_words[i].address,
   rate==60?doa3_command_words[i].native:doa3_command_word_value(i,rate,true),doa3_command_words[i].size);
 store(DOA3_COMMAND_SCALE_ADDRESS,doa3_command_scale_value(rate),4);
 store(DOA3_COMMAND_AGE_LIMIT_ADDRESS,doa3_command_age_limit(rate),2);
}
static void command_profiles(void)
{
 for(unsigned rate=90;rate<=120;rate+=30) {
  Doa3LocomotionPlan p;reset();command_seed(60);
  doa3_command_apply(read_bytes,write_bytes,NULL,60,rate);
  assert(doa3_command_rate(read_bytes,NULL)==rate);
  assert(!doa3_locomotion_command_ready(read_bytes,NULL));
  assert(doa3_fps_u32(memory+0x92f8b)==0xfd59a1e8);
  assert(doa3_locomotion_plan(read_bytes,NULL,rate,&p));apply(&p);
  assert(doa3_locomotion_command_ready(read_bytes,NULL));
  doa3_command_apply_mode(read_bytes,write_bytes,NULL,rate,rate,true);
  assert(doa3_command_rate(read_bytes,NULL)==rate);
  assert(doa3_fps_u32(memory+0x92f8b)==((DOA3_LOCOMOTION_COMMAND_REL<<8)|0xe8));
  for(unsigned i=0;i<DOA3_COMMAND_WORDS;i++)if(doa3_command_words[i].retained)
   assert(doa3_fps_u32(memory+doa3_command_words[i].address)==
     (doa3_command_word_value(i,rate,true)&(doa3_command_words[i].size==4?UINT32_MAX:((1u<<(8*doa3_command_words[i].size))-1))));
  for(unsigned i=0;i<sizeof(doa3_locomotion_helpers)/sizeof(doa3_locomotion_helpers[0]);i++) {
   unsigned a=doa3_locomotion_helpers[i].address;memory[a]^=1;
   assert(!doa3_command_rate(read_bytes,NULL));memory[a]^=1;
  }
  for(unsigned i=0;i<3;i++) {
   unsigned a=doa3_locomotion_callers[i].address;
   store(a,doa3_locomotion_callers[i].original,4);
   assert(!doa3_command_rate(read_bytes,NULL));
   store(a,doa3_locomotion_callers[i].owned,4);
  }
  doa3_command_apply_mode(read_bytes,write_bytes,NULL,rate,60,true);
  assert(doa3_command_rate(read_bytes,NULL)==60);
  assert(doa3_locomotion_plan(read_bytes,NULL,0,&p));apply(&p);
  assert(!doa3_locomotion_command_ready(read_bytes,NULL));
  assert(doa3_fps_u32(memory+0x92f8b)==0x0faba0e8);
 }
 puts("PASS joint command legacy/current/OFF profiles, immutable legacy helpers and dangling-target refusals");
}
int main(void) {
 command_profiles();
 Doa3LocomotionPlan p;bool owned,retained;unsigned mutations=0;
 reset();assert(doa3_locomotion_profile(read_bytes,NULL,&owned,&retained)&&!owned&&!retained);
 assert(doa3_locomotion_plan(read_bytes,NULL,120,&p)&&p.count==DOA3_LOCOMOTION_WRITES);
 unsigned planned_bytes=0;for(unsigned i=0;i<p.count;i++)planned_bytes+=p.writes[i].size;
 assert(planned_bytes==DOA3_LOCOMOTION_BYTES);apply(&p);
 assert(doa3_locomotion_profile(read_bytes,NULL,&owned,&retained)&&owned&&retained);
 assert(doa3_locomotion_plan(read_bytes,NULL,90,&p)&&!p.count);
 assert(doa3_locomotion_plan(read_bytes,NULL,0,&p)&&p.count==3);apply(&p);
 assert(doa3_locomotion_profile(read_bytes,NULL,&owned,&retained)&&!owned&&retained);
 assert(doa3_locomotion_plan(read_bytes,NULL,60,&p)&&!p.count);
 assert(doa3_locomotion_plan(read_bytes,NULL,90,&p)&&p.count==3);apply(&p);
 for(unsigned i=0;i<sizeof(doa3_locomotion_helpers)/sizeof(doa3_locomotion_helpers[0]);i++)for(unsigned j=0;j<=doa3_locomotion_helpers[i].size;j++) {
  unsigned a=doa3_locomotion_helpers[i].address-1+j;memory[a]^=1;
  assert(!doa3_locomotion_plan(read_bytes,NULL,0,&p)&&p.count==0);
  memory[a]^=1;mutations++;
 }
 for(unsigned i=0;i<3;i++)for(unsigned j=0;j<5;j++) {
  unsigned a=doa3_locomotion_callers[i].address-1+j;memory[a]^=1;
  assert(!doa3_locomotion_plan(read_bytes,NULL,0,&p)&&p.count==0);
  memory[a]^=1;mutations++;
 }
 assert(!doa3_locomotion_plan(read_bytes,NULL,75,&p)&&p.count==0);
 /* Fresh native callers with a partial helper install must never be adopted. */
 reset();memcpy(memory+doa3_locomotion_helpers[0].address,doa3_locomotion_helpers[0].bytes,doa3_locomotion_helpers[0].size);
 assert(!doa3_locomotion_plan(read_bytes,NULL,120,&p)&&p.count==0);
 /* Canonicalization must cover every partial rel32 intersection. */
 for(unsigned i=0;i<3;i++)for(unsigned j=0;j<4;j++) {
  uint8_t b=0;doa3_locomotion_canonical(doa3_locomotion_callers[i].address+j,&b,1);
  assert(b==(uint8_t)(doa3_locomotion_callers[i].original>>(8*j)));
 }
 printf("PASS locomotion native/high/OFF plans, retained helpers and %u mutation refusals\n",mutations);
}
