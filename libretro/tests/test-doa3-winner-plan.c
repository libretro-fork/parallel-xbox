/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Optional original-USA source/profile test; does not distribute game code. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef bool(*Doa3Read)(void*,uint32_t,void*,unsigned);
static uint32_t doa3_fps_u32(const uint8_t*b){return b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;}
static uint64_t doa3_fps_fingerprint(const uint8_t*b,unsigned n){uint64_t h=UINT64_C(14695981039346656037);while(n--)h=(h^*b++)*UINT64_C(1099511628211);return h;}
#include "../../patches/doa3/xemu-doa3-wait.h"
static uint8_t mem[0xa00000];
static bool readmem(void*p,uint32_t a,void*b,unsigned n){(void)p;if(a>sizeof(mem)||n>sizeof(mem)-a||(a>>12)!=((a+n-1)>>12))return false;memcpy(b,mem+a,n);return true;}
static void put(uint32_t a,uint32_t v){memcpy(mem+a,&v,4);}
static unsigned apply(Doa3WaitPlan*p){unsigned n=0;for(unsigned i=0;i<p->count;i++){memcpy(mem+p->writes[i].address,p->writes[i].bytes,p->writes[i].size);n+=p->writes[i].size;}return n;}
int main(int argc,char**argv){assert(argc==2);FILE*f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);uint8_t*x=malloc(n);assert(fread(x,1,n,f)==(unsigned)n);fclose(f);unsigned sec=doa3_fps_u32(x+0x11c),off=doa3_fps_u32(x+0x120)-doa3_fps_u32(x+0x104);for(unsigned i=0;i<sec;i++){uint8_t*h=x+off+i*56;unsigned a=doa3_fps_u32(h+4),raw=doa3_fps_u32(h+12),sz=doa3_fps_u32(h+16);if(a+sz<=sizeof(mem))memcpy(mem+a,x+raw,sz);}free(x);
 assert(doa3_wait_supported(readmem,0));mem[0x480b70]=1;put(0x4a0474,3);put(0x5e5a28,0);
 bool prep=false;assert(doa3_wait_preparing(readmem,0,120,&prep)&&prep);Doa3WaitPlan p;
 assert(doa3_wait_plan(readmem,0,120,&p));assert(apply(&p)==DOA3_WAIT_BYTES-12);assert(doa3_wait_supported(readmem,0));assert(doa3_wait_preparing(readmem,0,120,&prep)&&!prep);
 assert(doa3_wait_plan(readmem,0,120,&p));assert(apply(&p)==DOA3_WAIT_MAX_BYTES);assert(doa3_wait_supported(readmem,0));assert(doa3_fps_u32(mem+0x71cb3)==(uint32_t)(DOA3_WINNER_ENTRY-0x71cb7));
 assert(doa3_wait_plan(readmem,0,90,&p)&&p.count==0);
 /* Actual saved native-yield stack contract, with retained outer CALL. */
 put(0x5e5a28,1);put(0x5e5a2c,1);put(0x5e5a30,0x700000);put(0x5e5a34,0x79ce0);put(0x70000c,0x710000);
 put(0x710014,0x9e560);put(0x710020,0x9e595);put(0x710028,0x5e5a28);put(0x71002c,100);put(0x710034,1);put(0x710038,0x71cb7);put(0x71003c,1);
 for(unsigned j=0;j<2;j++){put(0x710030,j?DOA3_WINNER_RESUME2:DOA3_WINNER_RESUME1);bool active;uint32_t t,a,r;assert(doa3_wait_context(readmem,0,&active,&t,&a,&r)&&active&&t==1&&a==1&&r==100);}
 put(0x710038,0x71cb8);{bool active;uint32_t t,a,r;assert(!doa3_wait_context(readmem,0,&active,&t,&a,&r));}put(0x710038,0x71cb7);
 assert(doa3_wait_plan(readmem,0,0,&p));assert(apply(&p)==12);assert(doa3_wait_supported(readmem,0));{bool active;uint32_t t,a,r;assert(doa3_wait_context(readmem,0,&active,&t,&a,&r)&&active);}
 /* A bare saved PC does not own the new helper generation. */
 for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++)memset(mem+doa3_winner_helpers[i].address,0x90,doa3_winner_helpers[i].size);
 assert(doa3_wait_supported(readmem,0));{bool active;uint32_t t,a,r;assert(!doa3_wait_context(readmem,0,&active,&t,&a,&r));}
 for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++)memcpy(mem+doa3_winner_helpers[i].address,doa3_winner_helpers[i].bytes,doa3_winner_helpers[i].size);
 unsigned checks=0;
 for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++)for(unsigned j=0;j<doa3_winner_helpers[i].size+16;j++){uint32_t a=doa3_winner_helpers[i].address-16+j;mem[a]^=1;assert(!doa3_wait_supported(readmem,0));mem[a]^=1;checks++;}
 const unsigned source[][2]={{0x705c0,76},{0x7e4e0,38},{0x9e552,74},{0x71cc1,63},{0x71d00,411}};
 unsigned source_checks=0;
 for(unsigned i=0;i<sizeof(source)/sizeof(source[0]);i++)for(unsigned j=0;j<source[i][1];j++){
  uint32_t a=source[i][0]+j;mem[a]^=1;assert(!doa3_wait_supported(readmem,0));mem[a]^=1;source_checks++;
 }
 printf("new predicate/yield/easing source mutations %u\n",source_checks);
 puts("PASS staged wait598, legacy and retained profiles, both real-layout resume PCs, native OFF, complete helper/prefix mutations");printf("mutations %u\n",checks);return 0;}
