/* SPDX-License-Identifier: GPL-2.0-or-later */
#define main existing_map_main
#include "test-doa3-ready-motion-map.c"
#undef main
#include "../../patches/doa3/xemu-doa3-ready-motion-copy.h"
int main(void)
{
 ram=calloc(1,0x8000000);assert(ram);setup();
 loan.bytes=(doa3_retain_profile(262)->bytes+2047)&~2047u;
 Doa3ReadyMapTracker t,other;Doa3ReadyMotionOwnerReceipt receipt,bad;
 Doa3ReadyMapPlan p,expected,old;
 assert(track(&t)&&doa3_ready_motion_owner_attest(&t,&layout,&receipt));
 unsigned calls=kernel_calls;
 assert(doa3_ready_motion_destination_plan_owned(&t,&layout,&receipt,0,262,&p));
 assert(kernel_calls==calls);
 assert(track(&other)&&doa3_ready_motion_destination_plan(&other,&layout,0,262,&expected));
 assert(!memcmp(&p,&expected,sizeof(p)));
 assert(doa3_ready_motion_map_plan_owned(&t,&layout,&receipt,0,262,22,loan.offset,&loan,&p));
 assert(p.loan.owner==loan.owner&&kernel_calls==calls+1);
 uint32_t first_span=loan.bytes>0x100000?0x100000:loan.bytes;
 Doa3ReadyDecodedSpan spans[2]={
  {0x30000000,0x30000000,(void*)1,first_span,22,11,loan.offset,loan.offset,first_span},
  {0x40000000,0x40000000,(void*)2,loan.bytes-first_span,22,11,loan.offset+first_span,loan.offset+first_span,loan.bytes-first_span}};
 Doa3ReadyMotionCopyPlan cp;
 assert(doa3_ready_motion_copy_plan_owned(&t,&layout,&receipt,0,262,22,loan.offset,spans,loan.bytes>first_span?2:1,&cp));
 assert(kernel_calls==calls+1&&cp.writes[0].source_host==spans[0].host);
 memset(&p,0xa5,sizeof(p));old=p;
 for(unsigned i=0;i<11;i++){
  bad=receipt;
  if(i==0)bad.tracker=&other;
  if(i==1)bad.epoch++;
  if(i==2)bad.cr3+=4096;
  if(i==3)bad.ram_host+=4096;
  if(i==4)bad.owners.cache_physical=0x5000000;
  if(i==5)bad.owners.motion_physical+=4096;
  if(i==6)bad.owners.motion_bytes=0x800000;
  if(i==7)bad.read=NULL;
  if(i==8)bad.ram=NULL;
  if(i==9)bad.opaque=&other;
  if(i==10)bad.ram_bytes=0x4000000;
  assert(!doa3_ready_motion_destination_plan_owned(&t,&layout,&bad,0,262,&p));
  assert(!memcmp(&p,&old,sizeof(p)));
 }
 assert(doa3_ready_map_protect(&t,layout.motion_physical,0,1));
 assert(!doa3_ready_motion_destination_plan_owned(&t,&layout,&receipt,0,262,&p));
 assert(!memcmp(&p,&old,sizeof(p)));
 /* Actual page-clipped reader vs scalar bytes, including first/final chunks.
  * Every byte fault in a fetched chunk must refuse, never test start only. */
 const uint32_t first=0x83ff0000u+DOA3_UPPER_FIRST_PFN*4u;
 const uint32_t end=0x83ff0000u+DOA3_UPPER_END_PFN*4u;
 for(uint32_t a=first;a<end;a++)ram[a-0x80000000u]=(uint8_t)(a*19u+(a>>9));
 assert(track(&t));Doa3ReadyMotionPFNReader reader={.t=&t};uint8_t bytes[4];
 for(uint32_t a=first;a<end;a+=4){assert(doa3_ready_motion_pfn_read(&reader,a,bytes,4));assert(!memcmp(bytes,ram+(a-0x80000000u),4));uint32_t expected=a&~4095u;if(expected<first)expected=first;assert(reader.base==expected&&reader.bytes<=4096&&reader.base+reader.bytes<=end);if(a==first)assert(reader.bytes==4096-(first&4095));}
 assert(reader.base+reader.bytes==end);
 for(uint32_t address=first;address<end;address++){
  assert(track(&t));reader=(Doa3ReadyMotionPFNReader){.t=&t};
  fail=address-0x80000000u;
  assert(!doa3_ready_motion_pfn_read(&reader,address&~3u,bytes,4));fail=UINT32_MAX;
 }
 for(uint32_t address=first;address<end;address+=4){
  uint32_t physical=address-0x80000000u,v=get(physical);put(physical,v^0x200);
  assert(track(&t));reader=(Doa3ReadyMotionPFNReader){.t=&t};
  assert(doa3_ready_motion_pfn_read(&reader,address,bytes,4));assert(doa3_ready_u32(bytes)==(v^0x200));put(physical,v);
 }
 /* Whole lower PFN span must be fault-aware at every byte. */
 setup();for(unsigned i=0;i<0x298*4;i++){
  assert(track(&t));fail=0x3ff0000+0x1000*4+i;
  assert(!doa3_ready_motion_owner(&t,&layout));fail=UINT32_MAX;
 }
 free(ram);puts("owner receipt and bounded PFN reader controls PASS");return 0;
}
