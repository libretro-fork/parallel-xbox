/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "patches/ngb/xemu-ngb-expansion-state.h"
static NgbExpansionState make(unsigned flags)
{
 NgbExpansionState s={.version=1,.flags=flags,.profile=0x5443000d,.revision=5,
  .bank=0x81b6e000,.bank_bytes=0x2472000,.disc_bytes=7825162240ULL,
  .metadata_hash=UINT64_C(0x74cdd83f90cc9683)};
 if(flags&2){s.physical=0x7f50000;s.bytes=0xb0000;}
 if(flags&4){s.bank=0x81c1d000;s.bank_bytes=0x23c3000;}
 if(flags&8)s.common_slot=9;
 return s;
}
int main(void)
{
 uint8_t bytes[161],original[120];NgbExpansionState s,d,sentinel;unsigned controls=0;
 const unsigned flags[]={1,3,7,15};
 for(unsigned f=0;f<4;f++) {
  s=make(flags[f]);assert(ngb_xram_valid(&s));
  assert(ngb_xram_encode(bytes+40,121,&s));
  assert(ngb_xram_decode(bytes+40,120,&d));assert(d.flags==s.flags&&d.bank==s.bank&&d.physical==s.physical);controls++;
  size_t at=12345;
  assert(ngb_xram_layout(5,120,1,bytes,sizeof(bytes),true,true,s.disc_bytes,&at,&d)&&at==160);controls++;
  for(unsigned cut=0;cut<161;cut++) {
   at=12345;memset(&sentinel,0x55,sizeof(sentinel));d=sentinel;
   assert(!ngb_xram_layout(5,120,1,bytes,cut,true,true,s.disc_bytes,&at,&d));
   assert(at==12345&&!memcmp(&sentinel,&d,sizeof(d)));controls++;
  }
  memcpy(original,bytes+40,120);
  const unsigned ranges[][2]={{0,12},{16,24},{44,48},{56,120}};
  for(unsigned r=0;r<4;r++)for(unsigned i=ranges[r][0];i<ranges[r][1];i++)for(unsigned b=0;b<8;b++) {
   bytes[40+i]^=1u<<b;d=sentinel;
   assert(!ngb_xram_decode(bytes+40,120,&d));assert(!memcmp(&sentinel,&d,sizeof(d)));
   bytes[40+i]^=1u<<b;controls++;
  }
  assert(!memcmp(original,bytes+40,120));
  for(unsigned i=0;i<8;i++) {
   at=12345;d=sentinel;
   assert(!ngb_xram_layout(i==0?4:5,i==1?119:120,i==2?UINT64_MAX:1,
      i==3?NULL:bytes,sizeof(bytes),i!=4,i!=5,i==6?1:s.disc_bytes,&at,&d) || i==7);
   if(i!=7)assert(at==12345&&!memcmp(&sentinel,&d,sizeof(d)));
   controls++;
  }
 }
 for(unsigned flags2=0;flags2<256;flags2++) {
  s=make(flags2);assert(ngb_xram_valid(&s)==(flags2==1||flags2==3||flags2==7||flags2==15));controls++;
 }
 const uint32_t badphysical[]={0,1,0x4011000,0x7f51000,0xfffff000};
 for(unsigned i=0;i<5;i++){s=make(15);s.physical=badphysical[i];assert(!ngb_xram_valid(&s));controls++;}
 for(unsigned i=1;i<4096;i++) {
  s=make(15);s.physical+=i;assert(!ngb_xram_valid(&s));controls++;
  s=make(15);s.bank+=i;assert(!ngb_xram_valid(&s));controls++;
 }
 const uint32_t badbytes[]={0,1,0xaffff,0xb0001,0x1010000,UINT32_MAX};
 for(unsigned i=0;i<6;i++){
  s=make(15);s.bytes=badbytes[i];memset(bytes,0x55,sizeof(bytes));memcpy(original,bytes,120);
  assert(!ngb_xram_encode(bytes,120,&s));assert(!memcmp(bytes,original,120));controls++;
 }
 s=make(15);s.common_slot=256;assert(!ngb_xram_valid(&s));controls++;
 s=make(7);s.common_slot=1;assert(!ngb_xram_valid(&s));controls++;
 s=make(3);s.bank_bytes=4096;assert(ngb_xram_valid(&s));controls++;
 s=make(7);s.bank_bytes-=4096;assert(!ngb_xram_valid(&s));controls++;
 printf("PASS %u NGB typed state codec controls; no runtime ownership claim\n",controls);
 return 0;
}
