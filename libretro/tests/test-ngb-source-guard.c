/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "patches/ngb/xemu-ngb-source-guard.h"
static uint8_t data[257],original[257];
static unsigned reads,fail_at,controls;
static bool read_code(void *p,uint32_t at,void *out,size_t n)
{
 assert(p==data&&n&&n<=64);reads++;
 if(reads==fail_at||at<0x11000||at-0x11000>sizeof(data)||n>sizeof(data)-(at-0x11000))return false;
 memcpy(out,data+(at-0x11000),n);return true;
}
static uint64_t reference(const uint8_t*b,size_t n)
{uint64_t h=UINT64_C(0xcbf29ce484222325);for(size_t i=0;i<n;i++)h=(h^b[i])*UINT64_C(0x100000001b3);return h;}
static void check(const NgbSourceSpan*s,bool reduced,bool expected)
{reads=0;assert(ngb_source_match(read_code,data,s,reduced)==expected);controls++;}
int main(void)
{
 for(unsigned at=0;at<sizeof(data);at++)original[at]=(uint8_t)(at*73+19);
 for(unsigned offset=0;offset<=sizeof(data)-4;offset++) {
  memcpy(data,original,sizeof(data));
  const uint32_t operand=0x1234abcd;
  for(unsigned i=0;i<4;i++)data[offset+i]=(uint8_t)(operand>>(8*i));
  NgbSourceSpan s={0x11000,sizeof(data),reference(data,sizeof(data)),offset,operand};
  uint8_t canonical[257];memcpy(canonical,data,sizeof(data));fail_at=0;
  check(&s,false,true);
  memset(data+offset,0,4);check(&s,true,true);check(&s,false,false);
  if(offset==62) {
   for(unsigned i=0;i<sizeof(data);i++) {
    memcpy(data,canonical,sizeof(data));data[i]^=1;check(&s,false,false);
    memcpy(data,canonical,sizeof(data));memset(data+offset,0,4);data[i]^=1;check(&s,true,false);
   }
   for(unsigned mode=0;mode<2;mode++)for(unsigned fault=1;fault<=5;fault++) {
    memcpy(data,canonical,sizeof(data));if(mode)memset(data+offset,0,4);
    fail_at=fault;check(&s,mode,false);
   }
   fail_at=0;
  }
 }
 NgbSourceSpan s={0x11000,sizeof(data),reference(data,sizeof(data)),0,0};
 assert(!ngb_source_match(NULL,data,&s,false));controls++;
 assert(!ngb_source_match(read_code,data,NULL,false));controls++;
 s.bytes=0;check(&s,false,false);s.bytes=4097;check(&s,false,false);
 s.bytes=257;s.address=UINT32_MAX-16;check(&s,false,false);
 s.address=0x11000;s.operand=1;s.operand_offset=254;check(&s,true,false);
 s.bytes=3;s.operand_offset=0;check(&s,true,false);
 printf("PASS %u production source-guard controls\n",controls);
}
