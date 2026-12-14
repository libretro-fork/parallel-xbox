/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "xemu-ngb-empty-mm-transaction.h"
static unsigned controls;
static NgbEmptyMmState claim(void)
{
 return (NgbEmptyMmState){.version=1,.media_kind=1,.title_id=0x5443000d,
  .certificate_bytes=0x1d0,.disc_bytes=0x100000,.xbe_bytes=0x3000,.media_tag=8};
}
static void begin(NgbEmptyRestoreFlow*f,NgbEmptyRestoreTicket*t)
{
 NgbEmptyMmState s=claim();*f=(NgbEmptyRestoreFlow){.generation=1};
 assert(ngb_empty_restore_begin(f,&s,2,3,t));controls++;
}
static void begin_refuses(NgbEmptyRestoreFlow*f,NgbEmptyMmState*s,uint64_t ngb,uint64_t doa)
{
 NgbEmptyRestoreFlow saved;memcpy(&saved,f,sizeof(saved));
 NgbEmptyRestoreTicket t,before;memset(&t,0xa5,sizeof(t));memcpy(&before,&t,sizeof(t));
 assert(!ngb_empty_restore_begin(f,s,ngb,doa,&t));
 assert(!memcmp(f,&saved,sizeof(saved))&&!memcmp(&t,&before,sizeof(t)));controls++;
}
int main(void)
{
 NgbEmptyRestoreFlow f;NgbEmptyRestoreTicket t,q;NgbEmptyMmState s=claim();
 begin(&f,&t);assert(f.phase==NGB_EMPTY_RESTORE_PREPARED);controls++;
 memset(&q,0xa5,sizeof(q));NgbEmptyRestoreTicket old=q;
 assert(!ngb_empty_restore_query(&f,&q)&&!memcmp(&q,&old,sizeof(q)));controls++;
 assert(!ngb_empty_restore_commit_enter(&f,&t,2,3));controls++;
 assert(ngb_empty_restore_loaded(&f,&t,2,3));controls++;
 assert(ngb_empty_restore_query(&f,&q)&&ngb_empty_restore_equal(&q,&t));controls++;
 assert(!ngb_empty_restore_loaded(&f,&t,2,3));controls++;
 assert(!ngb_empty_restore_commit_enter(&f,&t,2,3));controls++;
 assert(ngb_empty_restore_proof_enter(&f,&t,2,3));controls++;
 assert(!ngb_empty_restore_query(&f,&q)&&!ngb_empty_restore_proof_enter(&f,&t,2,3));controls++;
 assert(ngb_empty_restore_commit_enter(&f,&t,2,3));controls++;
 assert(!ngb_empty_restore_query(&f,&q)&&!ngb_empty_restore_commit_enter(&f,&t,2,3));controls++;
 uint64_t before_end=f.generation;
 ngb_empty_restore_end(&f);assert(f.phase==NGB_EMPTY_RESTORE_IDLE&&f.generation==before_end+1);controls++;
 assert(!ngb_empty_restore_loaded(&f,&t,2,3));controls++;
 assert(ngb_empty_restore_begin(&f,&s,2,3,&q)&&q.generation!=t.generation);controls++;
 assert(!ngb_empty_restore_loaded(&f,&t,2,3));controls++;
 for(unsigned fault=0;fault<14;fault++){
  begin(&f,&t);NgbEmptyRestoreTicket bad=t;
  switch(fault){case 0:bad.generation++;break;case 1:bad.ngb_generation++;break;
  case 2:bad.doa_generation++;break;case 3:bad.claim.media_tag++;break;
  case 4:bad.claim.title_id++;break;case 5:bad.claim.disc_bytes++;break;
  case 6:bad.claim.xbe_bytes++;break;case 7:bad.claim.certificate_bytes++;break;
  case 8:bad.claim.version=0;break;case 9:f.generation++;break;
  case 10:bad.claim.media_kind=2;break;case 11:bad.claim.partition_base=8;break;
  case 12:bad.claim.certificate_bytes=0;break;case 13:bad.claim.version=2;break;}
  NgbEmptyRestoreFlow before;memcpy(&before,&f,sizeof(f));
  assert(!ngb_empty_restore_loaded(&f,&bad,2,3)&&!memcmp(&f,&before,sizeof(f)));controls++;
  f.phase=NGB_EMPTY_RESTORE_PROVING;memcpy(&before,&f,sizeof(f));
  assert(!ngb_empty_restore_commit_enter(&f,&bad,2,3)&&!memcmp(&f,&before,sizeof(f)));controls++;
 }
 const uint64_t gens[]={0,1,UINT64_MAX-2,UINT64_MAX-1,UINT64_MAX};
 for(unsigned i=0;i<5;i++)for(unsigned j=0;j<5;j++)for(unsigned k=0;k<5;k++){
  f=(NgbEmptyRestoreFlow){.generation=gens[i]};
  bool allowed=gens[i]&&gens[i]<UINT64_MAX-1&&gens[j]&&gens[j]<UINT64_MAX-1&&gens[k]&&gens[k]<UINT64_MAX-1;
  if(allowed){assert(ngb_empty_restore_begin(&f,&s,gens[j],gens[k],&t));controls++;}
  else begin_refuses(&f,&s,gens[j],gens[k]);
 }
 for(unsigned phase=1;phase<8;phase++){
  f=(NgbEmptyRestoreFlow){.generation=1,.phase=phase};begin_refuses(&f,&s,2,3);
 }
 f=(NgbEmptyRestoreFlow){.generation=1};s.version=0;begin_refuses(&f,&s,2,3);s=claim();
 for(unsigned phase=0;phase<5;phase++)for(unsigned source=0;source<2;source++){
  begin(&f,&t);f.phase=phase;
  NgbEmptyRestoreFlow before;memcpy(&before,&f,sizeof(f));
  uint64_t ngb=source?2:4,doa=source?5:3;
  assert(!ngb_empty_restore_loaded(&f,&t,ngb,doa)&&!memcmp(&f,&before,sizeof(f)));controls++;
  assert(!ngb_empty_restore_commit_enter(&f,&t,ngb,doa)&&!memcmp(&f,&before,sizeof(f)));controls++;
 }
 begin(&f,&t);f.phase=NGB_EMPTY_RESTORE_LOADED;f.generation++;
 memset(&q,0xa5,sizeof(q));old=q;assert(!ngb_empty_restore_query(&f,&q)&&!memcmp(&q,&old,sizeof(q)));controls++;
 f=(NgbEmptyRestoreFlow){.generation=UINT64_MAX};ngb_empty_restore_end(&f);
 assert(f.generation==UINT64_MAX);begin_refuses(&f,&s,2,3);controls++;
 printf("PASS %u restore protocol controls\n",controls);return 0;
}
