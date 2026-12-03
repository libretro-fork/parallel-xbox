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
#include "../../patches/doa3/xemu-doa3-bubble.h"
static uint8_t memory[0x900000];static uint32_t fail_address;static unsigned read_calls;
static bool read_memory(void*o,uint32_t a,void*b,unsigned n){(void)o;read_calls++;if((fail_address&&a<=fail_address&&fail_address-a<n)||a>sizeof(memory)||n>sizeof(memory)-a||(a&4095)+n>4096)return false;memcpy(b,memory+a,n);return true;}
static unsigned apply(const Doa3BubblePlan*p){unsigned n=0;assert(p->count<=DOA3_BUBBLE_WRITES);for(unsigned i=0;i<p->count;i++){const Doa3BubbleWrite*w=&p->writes[i];assert(w->size<=15&&w->code);n+=w->size;memcpy(memory+w->address,w->bytes,w->size);}assert(n<=DOA3_BUBBLE_BYTES);return n;}
int main(int argc,char**argv){
 if(argc<2){puts("SKIP private USA source controls: provide own XBE");return 0;}
 FILE*f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);uint8_t*x=malloc(n);assert(x&&fread(x,1,n,f)==(unsigned long)n);fclose(f);uint32_t b=doa3_fps_u32(x+0x104),t=doa3_fps_u32(x+0x120)-b,c=doa3_fps_u32(x+0x11c);for(unsigned i=0;i<c;i++){uint8_t*s=x+t+56*i;uint32_t a=doa3_fps_u32(s+4),z=doa3_fps_u32(s+16),o=doa3_fps_u32(s+12);if(a<sizeof(memory)&&z<=sizeof(memory)-a)memcpy(memory+a,x+o,z);}free(x);
 Doa3BubblePlan p;bool prep,installed,hooked;unsigned cases=0;
 assert(doa3_bubble_supported(read_memory,0));
 for(unsigned k=0;k<11;k++){memory[0x159d15+k]^=1;assert(doa3_bubble_supported(read_memory,0));memory[0x159d15+k]^=1;cases++;}
 assert(doa3_bubble_preparing(read_memory,0,120,&prep)&&!prep);
 assert(doa3_bubble_plan(read_memory,0,120,&p)&&!p.count);
 assert(doa3_debris_helpers[0].address==0xc8e59);
 {Doa3DebrisPlan d;assert(doa3_debris_plan(read_memory,0,120,&d));for(unsigned i=0;i<d.count;i++)memcpy(memory+d.writes[i].address,d.writes[i].bytes,d.writes[i].size);}
 assert(doa3_bubble_preparing(read_memory,0,120,&prep)&&prep);
 assert(doa3_bubble_plan(read_memory,0,0,&p)&&!p.count);
 assert(doa3_bubble_plan(read_memory,0,120,&p));assert(apply(&p)==DOA3_BUBBLE_BYTES);
 assert(doa3_bubble_profile(read_memory,0,&installed,&hooked)&&installed&&hooked);
 read_calls=0;assert(doa3_bubble_profile(read_memory,0,&installed,&hooked));unsigned profile_reads=read_calls;
 for(unsigned fps=0;fps<=120;fps+=30)if(fps!=30){read_calls=0;prep=true;assert(doa3_bubble_preparing(read_memory,0,fps,&prep)&&!prep&&read_calls==profile_reads);cases++;}
 assert(!doa3_bubble_preparing(read_memory,0,45,&prep));cases++;

 for(unsigned k=0;k<11;k++){memory[0x159d15+k]^=1;assert(doa3_bubble_supported(read_memory,0));memory[0x159d15+k]^=1;cases++;}
 for(unsigned fps=0;fps<=120;fps+=30)if(fps!=30){assert(doa3_bubble_plan(read_memory,0,fps,&p)&&!p.count);cases++;}
 assert(!doa3_bubble_plan(read_memory,0,45,&p));cases++;
 for(unsigned i=0;i<sizeof(doa3_bubble_source)/sizeof(doa3_bubble_source[0]);i++)for(unsigned k=0;k<doa3_bubble_source[i].size;k++){
 uint32_t a=doa3_bubble_source[i].address+k;memory[a]^=1;assert(!doa3_bubble_supported(read_memory,0));memory[a]^=1;cases++;}
 for(unsigned i=0;i<sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]);i++)for(unsigned k=0;k<16;k++){
 uint32_t a=doa3_bubble_helpers[i].address-16+k;memory[a]^=1;assert(!doa3_bubble_supported(read_memory,0));memory[a]^=1;cases++;}
 for(unsigned i=0;i<sizeof(doa3_bubble_source)/sizeof(doa3_bubble_source[0]);i++){
 fail_address=doa3_bubble_source[i].address;assert(!doa3_bubble_plan(read_memory,0,120,&p));fail_address=0;cases++;}
 for(unsigned i=0;i<sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]);i++){
 fail_address=doa3_bubble_helpers[i].address;assert(!doa3_bubble_plan(read_memory,0,120,&p));fail_address=doa3_bubble_helpers[i].address-16;assert(!doa3_bubble_plan(read_memory,0,120,&p));fail_address=0;cases+=2;}
 for(unsigned i=0;i<sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]);i++)for(unsigned k=0;k<doa3_bubble_helpers[i].size;k++){
 uint32_t a=doa3_bubble_helpers[i].address+k;memory[a]^=1;assert(!doa3_bubble_profile(read_memory,0,&installed,&hooked));memory[a]^=1;cases++;}
 for(unsigned i=0;i<sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]);i++){
 const unsigned a=doa3_bubble_sites[i].address,n=doa3_bubble_sites[i].size;
 memcpy(memory+a,doa3_bubble_sites[i].original,n);
 assert(doa3_bubble_supported(read_memory,0));
 assert(doa3_bubble_plan(read_memory,0,120,&p)&&p.count==1&&apply(&p)==n);cases++;
 }
 /* Restoring the debris caller does not remove its retained shared callee. */
 for(unsigned i=0;i<sizeof(doa3_debris_sites)/sizeof(doa3_debris_sites[0]);i++)memcpy(memory+doa3_debris_sites[i].address,doa3_debris_sites[i].original,doa3_debris_sites[i].size);
 assert(doa3_bubble_supported(read_memory,0));assert(doa3_bubble_plan(read_memory,0,120,&p)&&!p.count);cases++;
 /* Every byte of the shared immutable callee is owned, not merely its entry. */
 for(unsigned i=0;i<sizeof(doa3_debris_helpers)/sizeof(doa3_debris_helpers[0]);i++)for(unsigned k=0;k<doa3_debris_helpers[i].size;k++){
 uint32_t a=doa3_debris_helpers[i].address+k;memory[a]^=1;assert(!doa3_bubble_supported(read_memory,0));
 assert(!doa3_bubble_preparing(read_memory,0,0,&prep));assert(!doa3_bubble_preparing(read_memory,0,120,&prep));memory[a]^=1;cases+=3;}
 for(unsigned i=0;i<sizeof(doa3_debris_helpers)/sizeof(doa3_debris_helpers[0]);i++)memset(memory+doa3_debris_helpers[i].address,0x90,doa3_debris_helpers[i].size);
 for(unsigned i=0;i<sizeof(doa3_debris_sites)/sizeof(doa3_debris_sites[0]);i++)memcpy(memory+doa3_debris_sites[i].address,doa3_debris_sites[i].original,doa3_debris_sites[i].size);
 assert(doa3_debris_supported(read_memory,0));assert(!doa3_bubble_profile(read_memory,0,&installed,&hooked));cases++;
 assert(!doa3_bubble_preparing(read_memory,0,0,&prep));assert(!doa3_bubble_preparing(read_memory,0,120,&prep));cases+=2;

 {Doa3DebrisPlan d;assert(doa3_debris_plan(read_memory,0,120,&d));for(unsigned i=0;i<d.count;i++)memcpy(memory+d.writes[i].address,d.writes[i].bytes,d.writes[i].size);}
 assert(doa3_bubble_supported(read_memory,0));
 {uint32_t a=doa3_bubble_helpers[0].address;memset(memory+a,0x90,doa3_bubble_helpers[0].size);assert(!doa3_bubble_supported(read_memory,0));cases++;}
 printf("PASS %u DOATEC bubble source/profile/refusal controls\n",cases);return 0;
}
