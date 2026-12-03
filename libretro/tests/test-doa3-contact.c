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
#include "../../patches/doa3/xemu-doa3-contact.h"
static uint8_t memory[0x900000];static uint32_t fail_address;
static bool read_memory(void*o,uint32_t a,void*b,unsigned n){(void)o;if(a==fail_address||a>sizeof(memory)||n>sizeof(memory)-a||(a&4095)+n>4096)return false;memcpy(b,memory+a,n);return true;}
static void word(uint32_t a,uint32_t v){for(unsigned i=0;i<4;i++)memory[a+i]=v>>(8*i);}
static unsigned apply(const Doa3ContactPlan*p){unsigned n=0;assert(p->count<=DOA3_CONTACT_WRITES);for(unsigned i=0;i<p->count;i++){const Doa3ContactWrite*w=&p->writes[i];assert(w->size<=15&&w->code);n+=w->size;memcpy(memory+w->address,w->bytes,w->size);}assert(n<=DOA3_CONTACT_BYTES);return n;}
int main(int argc,char**argv){
 if(argc<2){puts("SKIP private USA source controls: provide own XBE");return 0;}
 FILE*f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);uint8_t*x=malloc(n);assert(x&&fread(x,1,n,f)==(unsigned long)n);fclose(f);uint32_t b=doa3_fps_u32(x+0x104),t=doa3_fps_u32(x+0x120)-b,c=doa3_fps_u32(x+0x11c);for(unsigned i=0;i<c;i++){uint8_t*s=x+t+56*i;uint32_t a=doa3_fps_u32(s+4),z=doa3_fps_u32(s+16),o=doa3_fps_u32(s+12);if(a<sizeof(memory)&&z<=sizeof(memory)-a)memcpy(memory+a,x+o,z);}free(x);
 Doa3ContactPlan p;bool prep,installed,hooked;unsigned cases=0;
 assert(doa3_contact_supported(read_memory,0));
 assert(doa3_contact_preparing(read_memory,0,120,&prep)&&prep);
 assert(doa3_contact_plan(read_memory,0,0,&p)&&!p.count);
 assert(doa3_contact_plan(read_memory,0,120,&p));assert(apply(&p)==DOA3_CONTACT_BYTES);
 assert(doa3_contact_profile(read_memory,0,&installed,&hooked)&&installed&&hooked);
 for(unsigned fps=0;fps<=120;fps+=30)if(fps!=30){assert(doa3_contact_plan(read_memory,0,fps,&p)&&!p.count);cases++;}
 assert(!doa3_contact_plan(read_memory,0,45,&p));cases++;
 for(unsigned i=0;i<sizeof(doa3_contact_source)/sizeof(doa3_contact_source[0]);i++)for(unsigned k=0;k<doa3_contact_source[i].size;k++){
 uint32_t a=doa3_contact_source[i].address+k;memory[a]^=1;assert(!doa3_contact_supported(read_memory,0));memory[a]^=1;cases++;}
 for(unsigned i=0;i+1<DOA3_CONTACT_WRITES;i++)for(unsigned k=0;k<doa3_contact_helpers[i].size;k++){
 uint32_t a=doa3_contact_helpers[i].address+k;memory[a]^=1;assert(!doa3_contact_profile(read_memory,0,&installed,&hooked));memory[a]^=1;cases++;}
 for(unsigned i=0;i+1<DOA3_CONTACT_WRITES;i++){uint32_t a=doa3_contact_helpers[i].address;fail_address=a;assert(!doa3_contact_plan(read_memory,0,120,&p)&&!p.count);fail_address=0;cases++;}
 /* Owned CALL with a native or partial helper epoch always refuses. */
 uint32_t a=doa3_contact_helpers[0].address;memset(memory+a,0x90,doa3_contact_helpers[0].size);assert(!doa3_contact_profile(read_memory,0,&installed,&hooked));cases++;
 memcpy(memory+a,doa3_contact_helpers[0].bytes,doa3_contact_helpers[0].size);
 /* Native restored CALL may retain complete helpers for suspended PCs. */
 word(0x93303,0x8d180u-0x93307u);assert(doa3_contact_supported(read_memory,0));assert(doa3_contact_plan(read_memory,0,90,&p)&&p.count==1&&apply(&p)==4);cases++;
 printf("PASS %u contact source/profile/refusal controls\n",cases);return 0;
}
