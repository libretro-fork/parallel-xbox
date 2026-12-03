/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef bool (*Doa3Read)(void *,uint32_t,void *,unsigned);
#include "../../patches/doa3/xemu-doa3-packet-read.h"
static uint8_t memory[12288],seen[12288];
static unsigned calls,fail_call,fail_byte,deny_page,alias,visited;
static bool read_fixture(void *opaque,uint32_t a,void *b,unsigned n)
{
 (void)opaque;calls++;
 if(calls==fail_call||(uint64_t)a+n>sizeof(memory)||n>4096-(a&4095))return false;
 unsigned page=a/4096;
 if(page==deny_page)return false; /* Unmapped/ROM/device/short admission refusal. */
 if(alias&&page==1&&(visited&1))return false;
 visited|=1u<<page;
 for(unsigned i=0;i<n;i++)if(a+i==fail_byte)return false;
 memcpy(b,memory+a,n);memset(seen+a,1,n);return true;
}
static bool read_top(void *opaque,uint32_t a,void *b,unsigned n)
{(void)opaque;calls++;assert((uint64_t)a+n<=(UINT64_C(1)<<32));assert(n<=4096-(a&4095));for(unsigned i=0;i<n;i++)((uint8_t*)b)[i]=(uint8_t)(a+i);return true;}
static void reset(void){calls=fail_call=alias=visited=0;fail_byte=deny_page=~0u;memset(seen,0,sizeof(seen));}
int main(void)
{
 unsigned cases=0,combined=0,split=0;
 for(unsigned i=0;i<sizeof(memory);i++)memory[i]=(uint8_t)(i*17+3);
 for(unsigned a=4080;a<=4128;a++)for(unsigned n=1;n<=15;n++) {
  uint8_t b[31];reset();assert(doa3_packet_read(read_fixture,0,a,n,b));
  assert(!memcmp(b,memory+a-16,16+n));unsigned expected=(a-16)/4096==(a+n-1)/4096?1:2;
  assert(calls==expected);combined+=expected==1;split+=expected==2;
  for(unsigned i=0;i<sizeof(seen);i++)assert(seen[i]==(i>=a-16&&i<a+n));
  for(unsigned k=0;k<16+n;k++){reset();fail_byte=a-16+k;assert(!doa3_packet_read(read_fixture,0,a,n,b));}
  for(unsigned k=1;k<=expected;k++){reset();fail_call=k;assert(!doa3_packet_read(read_fixture,0,a,n,b));}
  for(unsigned page=(a-16)/4096;page<=(a+n-1)/4096;page++){reset();deny_page=page;assert(!doa3_packet_read(read_fixture,0,a,n,b));}
  if(expected==2){reset();alias=1;assert(!doa3_packet_read(read_fixture,0,a,n,b));}
  reset();assert(doa3_packet_read(read_fixture,0,a,n,b));memory[a]^=1;
  assert(doa3_packet_read(read_fixture,0,a,n,b));assert(b[16]==memory[a]);memory[a]^=1;
  fail_call=calls+1;assert(!doa3_packet_read(read_fixture,0,a,n,b));cases++;
 }
 uint8_t b[31];reset();assert(!doa3_packet_read(read_fixture,0,15,1,b));assert(!doa3_packet_read(read_fixture,0,100,0,b));assert(!doa3_packet_read(read_fixture,0,100,16,b));assert(!doa3_packet_read(read_fixture,0,UINT32_MAX,15,b));assert(!calls);
 assert(doa3_packet_read(read_top,0,UINT32_C(0xfffffff1),15,b));assert(calls==1);for(unsigned i=0;i<31;i++)assert(b[i]==(uint8_t)(UINT32_C(0xffffffe1)+i));
 printf("PASS %u packet spans: %u single-page/%u split, exact byte coverage, fresh changes/read faults, per-page refusal and alias\n",cases,combined,split);
 return 0;
}
