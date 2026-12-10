/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual production source checker; only CPU/guest transport is controlled. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define DOA3_RETAIN_BYTES 0x9b3000u
#define BASE 0x79000u
static uint8_t code[0x8000];
static uint32_t fail_at=UINT32_MAX;
static bool mm_ok=true,profile_ok=true,table_alias,map_alias;
static unsigned calls,padding_reads;
typedef struct {unsigned env;} CPUState;
#define X86_CPU(c) (c)
typedef struct {CPUState *cpu;unsigned count,tables;uint32_t table[64];struct{uint32_t va,pa;}map[64];} Doa3StartupMemory;
static struct{uint32_t physical;}retain_runtime={0x764d000};
static bool doa3_mm_context(unsigned *e){(void)e;return mm_ok;}
static bool startup_read(void *opaque,uint32_t a,void *out,unsigned n)
{
 Doa3StartupMemory*m=opaque;calls++;
 if(a<=fail_at&&(uint64_t)a+n>fail_at)return false;
 if(a<0x80070&&(uint64_t)a+n>0x80066)padding_reads++;
 if(a>=BASE&&(uint64_t)a+n<=BASE+sizeof(code)){
  assert(m->count<64);m->map[m->count].va=a&~4095u;
  m->map[m->count++].pa=map_alias?retain_runtime.physical:0x100000+(a&~4095u)-BASE;
  m->tables=1;m->table[0]=table_alias?retain_runtime.physical:0xf000;
  memcpy(out,code+(a-BASE),n);return true;
 }
 if((a==0x4a1062||a==0x4a10c8||a==0x488a28)&&n==4){memset(out,0,n);return true;}
 return false;
}
static bool doa3_retain_sources(bool(*read)(void*,uint32_t,void*,unsigned),void*p)
{(void)read;(void)p;return profile_ok;}
#include "source-under-test.inc"
int main(int argc,char**argv)
{
 assert(argc==2);FILE*f=fopen(argv[1],"rb");assert(f);assert(fread(code,1,sizeof(code),f)==sizeof(code));assert(!fclose(f));
 CPUState cpu={0};assert(doa3_retain_runtime_sources(&cpu));assert(!padding_reads);
 /* The original RET is guarded; ONLY its trailing10B are released. */
 unsigned checks=0;
 for(unsigned group=0;group<2;group++){
  uint32_t a=group?0x80070:0x80020;unsigned n=group?48:70;
  for(unsigned i=0;i<n;i++){
   code[a+i-BASE]^=1;assert(!doa3_retain_runtime_sources(&cpu));code[a+i-BASE]^=1;
   fail_at=a+i;assert(!doa3_retain_runtime_sources(&cpu));fail_at=UINT32_MAX;checks+=2;
  }
 }
 const uint8_t blink[]={0xb9,0x78,0,0,0,0xe9,0xd8,0xfc,4,0};
 assert(code[0x80065-BASE]==0xc3);memcpy(code+(0x80066-BASE),blink,sizeof(blink));
 assert(doa3_retain_runtime_sources(&cpu)&&!padding_reads);
 memset(code+(0x80066-BASE),0xcc,10);assert(doa3_retain_runtime_sources(&cpu));
 /* This acceptance belongs to the loader guard, NOT Blink's whole profile. */
 table_alias=true;assert(!doa3_retain_runtime_sources(&cpu));table_alias=false;
 map_alias=true;assert(!doa3_retain_runtime_sources(&cpu));map_alias=false;
 mm_ok=false;unsigned before=calls;assert(!doa3_retain_runtime_sources(&cpu)&&calls==before);mm_ok=true;
 profile_ok=false;assert(!doa3_retain_runtime_sources(&cpu));profile_ok=true;
 assert(doa3_retain_runtime_sources(&cpu));
 printf("PASS %u byte-mutation/read-fault controls; NOP/Blink/INT3 padding; MM/source/table/data-owner refusals\n",checks);
 return 0;
}
