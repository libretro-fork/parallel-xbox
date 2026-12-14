/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "patches/ngb/xemu-ngb-handoff.h"
static unsigned controls;
static void same(const NgbHandoffClock*a,const NgbHandoffClock*b)
{assert(a->generation==b->generation&&a->armed==b->armed&&ngb_handoff_equal(&a->prepared,&b->prepared));}
int main(void)
{
 const uint32_t owners[][3]={{0,0,0},{0x7f50000,0xb0000,0},{0,0x764d000,0x9b3000},{0x6ff0000,0,0}};
 const uint32_t providers[]={0x5443000d,0x54430001};
 for(unsigned p=0;p<2;p++)for(unsigned o=0;o<4;o++)for(unsigned flags=0;flags<32;flags++) {
  NgbHandoffClock clock={.generation=7};NgbHandoffTicket out={.generation=99,.provider=3,.owner={1,2,3}},old=out;
  bool present=flags&1,quiet=flags&2,proof=flags&4;
  if(flags&8)clock.generation=0;
  if(flags&16)clock.generation=UINT64_MAX;
  NgbHandoffClock before=clock;
  enum NgbHandoffResult result=ngb_handoff_prepare(&clock,present,providers[p],owners[o],quiet,proof,&out);
  bool success=present&&quiet&&proof&&clock.generation&&clock.generation!=UINT64_MAX;
  assert(result==(success?NGB_HANDOFF_PREPARED:present?NGB_HANDOFF_REFUSED:NGB_HANDOFF_ABSENT));
  if(!success){same(&clock,&before);assert(ngb_handoff_equal(&out,&old));}
  else {assert(clock.armed&&ngb_handoff_equal(&clock.prepared,&out));assert(out.provider==providers[p]);
   NgbHandoffTicket untouched=old;NgbHandoffClock armed=clock;
   assert(ngb_handoff_prepare(&clock,false,providers[p],owners[o],true,true,&untouched)==NGB_HANDOFF_REFUSED);
   same(&clock,&armed);assert(ngb_handoff_equal(&untouched,&old));
   assert(ngb_handoff_prepare(&clock,true,providers[p],owners[o],true,true,&untouched)==NGB_HANDOFF_REFUSED);
   same(&clock,&armed);assert(ngb_handoff_equal(&untouched,&old));}
  controls++;
 }
 for(unsigned p=0;p<2;p++)for(unsigned o=0;o<4;o++)for(unsigned fault=0;fault<15;fault++) {
  NgbHandoffClock clock={.generation=17};NgbHandoffTicket ticket;
  assert(ngb_handoff_prepare(&clock,true,providers[p],owners[o],true,true,&ticket)==NGB_HANDOFF_PREPARED);
  NgbHandoffTicket submitted=ticket;uint32_t owner[3];memcpy(owner,owners[o],sizeof(owner));
  bool present=true,quiet=true,proof=true;uint32_t provider=providers[p];
  if(fault==1)submitted.generation++;
  if(fault==2)submitted.provider^=1;
  if(fault>=3&&fault<=5)submitted.owner[fault-3]^=4096;
  if(fault==6)owner[0]^=4096;
  if(fault==7)provider^=1;
  if(fault==8)present=false;
  if(fault==9)quiet=false;
  if(fault==10)proof=false;
  if(fault==11)ngb_handoff_cancel(&clock);
  if(fault==12){ngb_handoff_cancel(&clock);assert(ngb_handoff_prepare(&clock,true,provider,owner,true,true,&submitted)==NGB_HANDOFF_PREPARED);submitted=ticket;}
  if(fault==13)owner[1]^=4096;
  if(fault==14)owner[2]^=4096;
  NgbHandoffClock before=clock;
  bool result=ngb_handoff_finish(&clock,&submitted,present,provider,owner,quiet,proof);
  assert(result==(fault==0));
  if(!result)same(&clock,&before);
  else {assert(!clock.armed&&clock.generation==18);assert(!ngb_handoff_finish(&clock,&ticket,true,provider,owner,true,true));}
  controls++;
 }
 NgbHandoffClock clock={.generation=UINT64_MAX-1};NgbHandoffTicket ticket,before;
 uint32_t owner[3]={0};
 assert(ngb_handoff_prepare(&clock,true,1,owner,true,true,&ticket)==NGB_HANDOFF_PREPARED);
 assert(ngb_handoff_finish(&clock,&ticket,true,1,owner,true,true));assert(clock.generation==UINT64_MAX);
 before=ticket;assert(ngb_handoff_prepare(&clock,true,1,owner,true,true,&ticket)==NGB_HANDOFF_REFUSED);assert(ngb_handoff_equal(&before,&ticket));
 ngb_handoff_cancel(&clock);assert(clock.generation==UINT64_MAX);controls++;
 printf("PASS %u actual handoff protocol controls; owner/pool proofs supplied by caller\n",controls);
}
