/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef bool (*Doa3Read)(void*,uint32_t,void*,unsigned);
static uint32_t doa3_fps_u32(const uint8_t*b){return (uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static uint64_t doa3_fps_fingerprint(const uint8_t*b,unsigned n){uint64_t h=UINT64_C(14695981039346656037);for(unsigned i=0;i<n;i++)h=(h^b[i])*UINT64_C(1099511628211);return h;}
#include "../../patches/doa3/xemu-doa3-mode4.h"
static uint8_t memory[0x500000];
static uint32_t reject;
static bool read_memory(void*o,uint32_t a,void*b,unsigned n){(void)o;if(a==reject||a>sizeof(memory)||n>sizeof(memory)-a||(a&4095)+n>4096)return false;memcpy(b,memory+a,n);return true;}
static void word(uint32_t a,uint32_t v){for(unsigned i=0;i<4;i++)memory[a+i]=v>>(8*i);}
static uint32_t value(uint32_t a){return doa3_fps_u32(memory+a);}
static void native(void){memset(memory,0,sizeof(memory));for(unsigned i=0;i<sizeof(doa3_mode4_reset_helpers)/sizeof(doa3_mode4_reset_helpers[0]);i++){memset(memory+doa3_mode4_reset_helpers[i].address,0x90,doa3_mode4_reset_helpers[i].size);memory[doa3_mode4_reset_helpers[i].address-1]=0xc3;}memcpy(memory+0x2ad85,doa3_mode4_reset_callers[0],6);for(unsigned i=0;i<sizeof(doa3_mode4_helpers)/sizeof(doa3_mode4_helpers[0]);i++){memset(memory+doa3_mode4_helpers[i].address,0x90,doa3_mode4_helpers[i].size);memory[doa3_mode4_helpers[i].address-1]=0xc3;}memory[DOA3_MODE4_MARKER-1]=0xc3;word(DOA3_MODE4_MARKER,0x90909090);for(unsigned i=0;i<3;i++)memcpy(memory+doa3_mode4_callers[i].address,doa3_mode4_callers[i].bytes[0],6);}
static void scene(unsigned i){uint32_t c=DOA3_MODE4_BASE+i*DOA3_MODE4_STRIDE;memory[0x480b70]=1;word(0x4a0474,0);word(0x3c7ed8,i);memory[c+0xaf4]=1;memory[c+0xaf7]=4;word(c+0x73c,0x24f6e4);word(c+0x7fc,60);word(c+0x800,18);}
static unsigned apply(const Doa3Mode4Plan*p){unsigned sum=0;for(unsigned i=0;i<p->count;i++){const Doa3Mode4Write*w=&p->writes[i];assert(w->size<=15);memcpy(memory+w->address,w->bytes,w->size);sum+=w->size;}assert(sum<=DOA3_MODE4_BYTES);return sum;}
int main(int argc,char**argv){
 Doa3Mode4Plan p;uint32_t mask;bool installed;unsigned cases=0;
 native();scene(0);bool preparing;
 assert(doa3_mode4_reset_preparing(read_memory,0,120,&preparing)&&preparing);
 assert(doa3_mode4_reset_plan(read_memory,0,true,&p));assert(apply(&p)==DOA3_MODE4_RESET_BYTES&&DOA3_MODE4_RESET_BYTES==91);
 assert(doa3_mode4_reset_profile(read_memory,0,&installed)&&installed);
 assert(doa3_mode4_reset_preparing(read_memory,0,120,&preparing)&&!preparing);
 assert(value(DOA3_MODE4_MARKER)==0x90909090&&value(DOA3_MODE4_BASE+0x7fc)==60);
 assert(doa3_mode4_reset_plan(read_memory,0,false,&p)&&!p.count);
 assert(doa3_mode4_plan(read_memory,0,120,&p));assert(apply(&p)==305);
 memory[0x2ad85]^=1;assert(!doa3_mode4_profile(read_memory,0,&mask,&installed));memory[0x2ad85]^=1;
 for(unsigned i=0;i<sizeof(doa3_mode4_reset_helpers)/sizeof(doa3_mode4_reset_helpers[0]);i++){uint32_t a=doa3_mode4_reset_helpers[i].address;memory[a]^=1;assert(!doa3_mode4_reset_profile(read_memory,0,&installed));memory[a]^=1;cases++;}
 native();scene(0);assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);
 assert(doa3_mode4_reset_preparing(read_memory,0,0,&preparing)&&preparing);
 assert(doa3_mode4_reset_plan(read_memory,0,true,&p));assert(apply(&p)==91);cases++;
 for(unsigned camera=0;camera<5;camera++)for(unsigned rate=90;rate<=120;rate+=30){
  native();scene(camera);assert(doa3_mode4_profile(read_memory,0,&mask,&installed)&&!mask&&!installed);
  assert(doa3_mode4_plan(read_memory,0,rate,&p));assert(apply(&p)==DOA3_MODE4_BYTES && DOA3_MODE4_BYTES==305);
  uint32_t c=DOA3_MODE4_BASE+camera*DOA3_MODE4_STRIDE;
  assert(value(c+0x7fc)==360&&value(c+0x800)==108);
  assert(doa3_mode4_profile(read_memory,0,&mask,&installed)&&mask==(1u<<camera)&&installed);
  assert(doa3_mode4_plan(read_memory,0,0,&p));apply(&p);assert(value(c+0x800)==108);
  assert(doa3_mode4_profile(read_memory,0,&mask,&installed)&&mask==(1u<<camera));
  memory[c+0xaf7]=1;assert(doa3_mode4_plan(read_memory,0,0,&p));apply(&p);
  assert(value(c+0x7fc)==60&&value(c+0x800)==18);
  assert(doa3_mode4_profile(read_memory,0,&mask,&installed)&&!mask&&installed);cases++;
 }
 native();scene(0);assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);
 word(DOA3_MODE4_BASE+0x7fc,6);memory[DOA3_MODE4_BASE+0xaf7]=1;
 assert(doa3_mode4_plan(read_memory,0,0,&p));apply(&p);assert(value(DOA3_MODE4_BASE+0x7fc)==1&&value(DOA3_MODE4_BASE+0x800)==18);cases++;
 native();for(unsigned i=0;i<5;i++){scene(i);assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);}
 assert(doa3_mode4_profile(read_memory,0,&mask,&installed)&&mask==31);
 for(unsigned i=0;i<5;i++)memory[DOA3_MODE4_BASE+i*DOA3_MODE4_STRIDE+0xaf7]=1;
 assert(doa3_mode4_plan(read_memory,0,0,&p));assert(apply(&p)==DOA3_MODE4_RETAINED_BYTES && DOA3_MODE4_RETAINED_BYTES==62);assert(doa3_mode4_profile(read_memory,0,&mask,&installed)&&!mask);cases++;
 native();scene(0);memory[DOA3_MODE4_BASE+0x806]=1;bool eligible;assert(doa3_mode4_scene(read_memory,0,&eligible,&mask)&&!eligible);assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);assert(value(DOA3_MODE4_MARKER)==0x90909090);cases++;
 native();scene(0);assert(doa3_mode4_plan(read_memory,0,120,&p));
 const uint32_t scripts[]={0x24f6e4,0x24fa7c,0,0xffffffff};
 for(unsigned i=0;i<sizeof(scripts)/sizeof(scripts[0]);i++){native();scene(0);word(DOA3_MODE4_BASE+0x73c,scripts[i]);reject=DOA3_MODE4_BASE+0x73c;assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);assert(value(DOA3_MODE4_BASE+0x7fc)==360);cases++;}reject=0;
 native();scene(0);
 const uint32_t reads[]={0x480b70,0x4a0474,0x3c7ed8,DOA3_MODE4_BASE+0xaf4,DOA3_MODE4_BASE+0x806,DOA3_MODE4_BASE+0x7fc,DOA3_MODE4_BASE+0x800};
 for(unsigned k=0;k<sizeof(reads)/sizeof(reads[0]);k++){reject=reads[k];assert(!doa3_mode4_plan(read_memory,0,120,&p));cases++;}reject=0;
 for(unsigned i=0;i<sizeof(doa3_mode4_helpers)/sizeof(doa3_mode4_helpers[0]);i++){uint32_t a=doa3_mode4_helpers[i].address;memory[a]^=1;assert(!doa3_mode4_plan(read_memory,0,120,&p));memory[a]^=1;cases++;}
 assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);
 for(unsigned i=0;i<3;i++){uint32_t a=doa3_mode4_callers[i].address;memcpy(memory+a,doa3_mode4_callers[i].bytes[0],6);assert(!doa3_mode4_plan(read_memory,0,0,&p));memcpy(memory+a,doa3_mode4_callers[i].bytes[1],6);cases++;}
 if(argc>1){
  FILE*f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);uint8_t*x=malloc(n);assert(x&&fread(x,1,n,f)==(unsigned long)n);fclose(f);memset(memory,0,sizeof(memory));uint32_t base=doa3_fps_u32(x+0x104),count=doa3_fps_u32(x+0x11c),table=doa3_fps_u32(x+0x120)-base;
  for(unsigned i=0;i<count;i++){uint8_t*s=x+table+56*i;uint32_t va=doa3_fps_u32(s+4),raw=doa3_fps_u32(s+12),size=doa3_fps_u32(s+16);if(va<sizeof(memory)&&size<=sizeof(memory)-va)memcpy(memory+va,x+raw,size);}free(x);
  assert(doa3_mode4_supported(read_memory,0));scene(0);assert(doa3_mode4_plan(read_memory,0,120,&p));apply(&p);assert(doa3_mode4_supported(read_memory,0));
  for(unsigned i=0;i<sizeof(doa3_mode4_source)/sizeof(doa3_mode4_source[0]);i++)for(unsigned j=0;j<doa3_mode4_source[i].size;j++){uint32_t a=doa3_mode4_source[i].address+j;memory[a]^=1;assert(!doa3_mode4_supported(read_memory,0));memory[a]^=1;cases++;}
 }
 printf("PASS %u mode4 plan/source/lifecycle controls\n",cases);return 0;
}
