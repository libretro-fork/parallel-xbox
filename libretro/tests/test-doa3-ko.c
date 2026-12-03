/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef bool(*Doa3Read)(void*,uint32_t,void*,unsigned);
static uint32_t doa3_fps_u32(const uint8_t*b){return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static uint64_t doa3_fps_fingerprint(const uint8_t*b,unsigned n){uint64_t h=UINT64_C(14695981039346656037);for(unsigned i=0;i<n;i++)h=(h^b[i])*UINT64_C(1099511628211);return h;}
#include "../../patches/doa3/xemu-doa3-ko.h"
static uint8_t memory[0x500000];static uint32_t fail;
static bool read_memory(void*o,uint32_t a,void*b,unsigned n){(void)o;if(a==fail||a>sizeof(memory)||n>sizeof(memory)-a||(a&4095)+n>4096)return false;memcpy(b,memory+a,n);return true;}
static void word(uint32_t a,uint32_t v){for(unsigned i=0;i<4;i++)memory[a+i]=v>>(8*i);}
static uint32_t value(uint32_t a){return doa3_fps_u32(memory+a);}
static void native(void){memset(memory,0,sizeof(memory));word(0x1ed518,0x3ecccccd);word(0x53444,0x52fa5);word(0x534a4,0x533b2);word(0x53404,0x52e39);word(0x53464,0x531e5);word(0x1ed6e4,0x3f400000);word(0x1ed598,0x3e000000);for(unsigned i=0;i<sizeof(doa3_ready_helpers)/sizeof(doa3_ready_helpers[0]);i++){memory[doa3_ready_helpers[i].address-1]=0xc3;memset(memory+doa3_ready_helpers[i].address,0x90,doa3_ready_helpers[i].size);}for(unsigned i=0;i<sizeof(doa3_ready_sites)/sizeof(doa3_ready_sites[0]);i++)memcpy(memory+doa3_ready_sites[i].address,doa3_ready_sites[i].native,doa3_ready_sites[i].size);for(unsigned i=0;i<sizeof(doa3_ko_helpers)/sizeof(doa3_ko_helpers[0]);i++){memory[doa3_ko_helpers[i].address-1]=0xc3;memset(memory+doa3_ko_helpers[i].address,0x90,doa3_ko_helpers[i].size);}for(unsigned i=0;i<sizeof(doa3_ko_sites)/sizeof(doa3_ko_sites[0]);i++)memcpy(memory+doa3_ko_sites[i].address,doa3_ko_sites[i].native,doa3_ko_sites[i].size);memory[0x480b70]=1;word(0x4a0474,1);word(0x4917c8,255);word(0x4917cc,0xffffffff);memory[0x4705c2]=255;}
static unsigned apply(const Doa3KoPlan*p){unsigned n=0;for(unsigned i=0;i<p->count;i++){const Doa3KoWrite*w=&p->writes[i];n+=w->size;memcpy(memory+w->address,w->bytes,w->size);}assert(n<=DOA3_KO_BYTES);return n;}
int main(int argc,char**argv){Doa3KoPlan p;bool owned,helpers;unsigned cases=0;
 for(unsigned origin=45;origin<=90;origin+=(origin==45?22:23))for(unsigned elapsed=0;elapsed<origin;elapsed++){
  native();word(0x4917c8,4);word(0x4917cc,origin-elapsed);word(0x4917d0,elapsed);
  Doa3ReadyPlan ready;bool preparing;
  assert(doa3_ready_preparing(read_memory,0,120,&preparing)&&preparing);
  assert(doa3_ready_plan(read_memory,0,true,&ready));unsigned bytes=0;
  for(unsigned i=0;i<ready.count;i++){bytes+=ready.writes[i].size;memcpy(memory+ready.writes[i].address,ready.writes[i].bytes,ready.writes[i].size);}
  assert(bytes==DOA3_READY_BYTES&&DOA3_READY_BYTES==184);
  assert(value(0x4917cc)==270-elapsed*(origin==45?6:origin==67?4:3));
  assert(doa3_ready_profile(read_memory,0,&owned)&&owned);
  assert(doa3_ready_plan(read_memory,0,false,&ready)&&!ready.count);
  assert(doa3_ko_profile(read_memory,0,&owned,&helpers)&&!owned&&!helpers);
  assert(doa3_ko_plan(read_memory,0,120,&p));apply(&p);
  assert(doa3_ko_profile(read_memory,0,&owned,&helpers)&&owned&&helpers);
  word(0x4a0474,3);assert(doa3_ko_plan(read_memory,0,0,&p));apply(&p);
  assert(doa3_ready_profile(read_memory,0,&owned)&&owned);cases++;
 }
 for(unsigned origin=24;origin<=48;origin+=12)for(unsigned elapsed=0;elapsed<origin;elapsed++){
  native();word(0x4917c8,20);word(0x4917cc,origin-elapsed);word(0x4917d0,elapsed);
  Doa3ReadyPlan fight;assert(doa3_ready_plan(read_memory,0,true,&fight));unsigned bytes=0;
  for(unsigned i=0;i<fight.count;i++){bytes+=fight.writes[i].size;memcpy(memory+fight.writes[i].address,fight.writes[i].bytes,fight.writes[i].size);}
  assert(bytes==DOA3_READY_BYTES&&value(0x4917cc)==144-elapsed*(origin==24?6:origin==36?4:3));
  assert(doa3_ready_plan(read_memory,0,false,&fight)&&!fight.count);cases++;
 }
 native();Doa3ReadyPlan ready;assert(doa3_ready_plan(read_memory,0,true,&ready));
 for(unsigned i=0;i<ready.count;i++)memcpy(memory+ready.writes[i].address,ready.writes[i].bytes,ready.writes[i].size);
 for(unsigned i=0;i<sizeof(doa3_ready_helpers)/sizeof(doa3_ready_helpers[0]);i++)for(unsigned j=0;j<doa3_ready_helpers[i].size;j++) {
  uint32_t a=doa3_ready_helpers[i].address+j;memory[a]^=1;assert(!doa3_ready_profile(read_memory,0,&owned));memory[a]^=1;cases++;
 }
 for(unsigned i=0;i<sizeof(doa3_ready_sites)/sizeof(doa3_ready_sites[0]);i++)for(unsigned j=0;j<doa3_ready_sites[i].size;j++) {
  uint32_t a=doa3_ready_sites[i].address+j;memory[a]^=1;assert(!doa3_ready_profile(read_memory,0,&owned));memory[a]^=1;cases++;
 }
 for(unsigned i=0;i<5;i++){memory[0x533c3+i]^=1;assert(!doa3_ready_profile(read_memory,0,&owned));memory[0x533c3+i]^=1;cases++;}
 const uint32_t ready_guards[]={0x53404,0x53464,0x1ed6e4,0x1ed598,0x1ed518,0x53444,0x534a4};
 for(unsigned i=0;i<7;i++){memory[ready_guards[i]]^=1;assert(!doa3_ready_profile(read_memory,0,&owned));memory[ready_guards[i]]^=1;cases++;}
 word(0x4917c8,4);word(0x4917cc,271);assert(!doa3_ready_plan(read_memory,0,false,&ready));cases++;
 word(0x4917c8,20);word(0x4917cc,145);assert(!doa3_ready_plan(read_memory,0,false,&ready));cases++;
 for(unsigned origin=60;origin<=120;origin+=30)for(unsigned fps=90;fps<=120;fps+=30){native();word(0x4a0474,2);word(0x4917c8,5);word(0x4917cc,origin-1);word(0x4917d0,1);memory[0x4705c2]=5;assert(doa3_ko_plan(read_memory,0,fps,&p));assert(apply(&p)==DOA3_KO_BYTES);assert(value(0x4917cc)==(origin-1)*(360/origin));assert(doa3_ko_profile(read_memory,0,&owned,&helpers)&&owned&&helpers);assert(doa3_ko_plan(read_memory,0,0,&p)&&!p.count);word(0x4917cc,0xffffffff);word(0x4917c8,255);word(0x4a0474,3);memory[0x4705c2]=255;assert(doa3_ko_plan(read_memory,0,0,&p));assert(apply(&p)==DOA3_KO_NATIVE_BYTES);assert(doa3_ko_profile(read_memory,0,&owned,&helpers)&&!owned&&helpers);cases++;}
 native();assert(doa3_ko_plan(read_memory,0,120,&p));apply(&p);word(0x4a0474,2);memory[0x4705c2]=5;assert(doa3_ko_plan(read_memory,0,0,&p)&&!p.count);cases++;
 native();const uint32_t reads[]={0x480b70,0x4a0474,0x4705c2,0x4917c8,0x4917cc,0x4917d0};for(unsigned i=0;i<6;i++){fail=reads[i];assert(!doa3_ko_plan(read_memory,0,120,&p));cases++;}fail=0;
 native();assert(doa3_ko_plan(read_memory,0,120,&p));apply(&p);for(unsigned i=0;i<sizeof(doa3_ko_sites)/sizeof(doa3_ko_sites[0]);i++){uint32_t a=doa3_ko_sites[i].address;memory[a]^=1;assert(!doa3_ko_profile(read_memory,0,&owned,&helpers));memory[a]^=1;cases++;}
 if(argc>1){FILE*f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);uint8_t*x=malloc(n);assert(x&&fread(x,1,n,f)==(unsigned long)n);fclose(f);memset(memory,0,sizeof(memory));uint32_t b=doa3_fps_u32(x+0x104),t=doa3_fps_u32(x+0x120)-b,c=doa3_fps_u32(x+0x11c);for(unsigned i=0;i<c;i++){uint8_t*s=x+t+56*i;uint32_t a=doa3_fps_u32(s+4),z=doa3_fps_u32(s+16),o=doa3_fps_u32(s+12);if(a<sizeof(memory)&&z<=sizeof(memory)-a)memcpy(memory+a,x+o,z);}free(x);assert(doa3_ko_supported(read_memory,0));memory[0x480b70]=1;word(0x4a0474,1);word(0x4917c8,255);word(0x4917cc,0xffffffff);assert(doa3_ko_plan(read_memory,0,120,&p));apply(&p);assert(doa3_ko_supported(read_memory,0));for(unsigned i=0;i<sizeof(doa3_ko_source)/sizeof(doa3_ko_source[0]);i++)for(unsigned k=0;k<doa3_ko_source[i].size;k++){uint32_t a=doa3_ko_source[i].address+k;memory[a]^=1;assert(!doa3_ko_supported(read_memory,0));memory[a]^=1;cases++;}}
 printf("PASS%u KO clock/source/lifecycle controls\n",cases);return 0;}
