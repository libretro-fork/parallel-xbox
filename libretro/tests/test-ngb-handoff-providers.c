/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "patches/ngb/xemu-ngb-handoff-api.h"
#include "patches/doa3/xemu-doa3-sector-cache.h"
/* Explicit adapters: these tests exercise the unmodified provider bodies,
 * not the full guest pool/source proofs or an actual kernel initialization. */
static bool old_proof,new_proof,cache_ok,semantic_requested;
static bool expansion_active,expansion_pending,fast_pending,retain_pending,kernel_ready;
static bool file_pending,ready_pending,native_pending;
static bool doa3_mm_requested,doa3_mm_ready_state,doa3_mm_pending_state;
static uint64_t xemu_doa3_mm_init_entry;
bool xemu_doa3_mm_claimed(void)
{return doa3_mm_requested||doa3_mm_ready_state||doa3_mm_pending_state||xemu_doa3_mm_init_entry;}
enum {UNTRIED=0,ALLOCATING=1};
static struct {unsigned state;uint32_t physical;} reservation;
static bool cpu_proof;
/* Separate explicit adapter; the QEMU CPU/BQL/watchpoint binder is tested
 * independently against its actual staged function body. */
static bool doa3_handoff_cpu_context(bool finishing){(void)finishing;return cpu_proof;}
static LRDoa3CacheState cache_value;
static unsigned controls,proof_calls;
static struct {
 bool session,inflight,constructor,patched,booted,resetting,settled,retiring_valid;
 uint32_t physical,motion_bytes,cache_physical,requested,eligible,ram,state_version;
 Doa3UpperLayout retiring;
} motion_runtime;
static bool xemu_doa3_motion_requested(void){return semantic_requested;}
static bool xemu_doa3_expansion_active(void){return expansion_active;}
static bool xemu_doa3_expansion_pending(void){return expansion_pending||doa3_mm_pending_state;}
static bool xemu_doa3_fast_io_pending(void){return fast_pending||file_pending;}
static bool xemu_doa3_file_pending(void){return file_pending;}
static bool xemu_doa3_ready_motion_pending(void){return ready_pending;}
static bool xemu_doa3_motion_native_pending(void){return native_pending;}
static bool xemu_doa3_retain_pending(void){return retain_pending;}
static bool xemu_doa3_kernel_ready(void){return kernel_ready;}
bool lr_doa3_cache_state(LRDoa3CacheState *out){*out=cache_value;return cache_ok;}
static bool proof_doa(Doa3UpperRead r,void*p,uint32_t ram,uint32_t pc,bool on,
                     const Doa3UpperLayout *o,Doa3KernelBootPlan *out)
{(void)r;(void)p;(void)ram;(void)pc;(void)on;(void)o;proof_calls++;memset(out,0xa5,sizeof(*out));return old_proof;}
static bool proof_ngb(Doa3UpperRead r,void*p,uint32_t ram,uint32_t pc,bool on,
                     const NgbUpperRole *o,Doa3KernelBootPlan *out)
{(void)r;(void)p;(void)ram;(void)pc;(void)on;(void)o;proof_calls++;memset(out,0xa5,sizeof(*out));return old_proof;}
static bool proof_new(Doa3UpperRead r,void*p){(void)r;(void)p;return new_proof;}
enum {NGB_ALLOCATING=2};
static bool ngb_mm_pending_state,ngb_mm_ready_state,ngb_ram_media,bootstrap,ngb_mm_cleanup_state;
static bool ngb_ram_bank_attempted,ngb_ram_reduced,ngb_ram_move_seen;
static uint32_t ngb_ram_bank_stage,ngb_ram_rollback_pointer;
static struct {unsigned state;uint32_t physical;} ngb_reservation;
static NgbUpperRole ngb_retiring;
static bool ngb_retiring_valid;
static bool ngb_ram_enable_bootstrap(void){return bootstrap;}
static bool ngb_ram_live_layout(void){return ngb_mm_ready_state||ngb_reservation.physical||ngb_mm_pending_state;}
#define doa3_kernel_layout_prepare proof_doa
#define ngb_kernel_role_prepare proof_ngb
#define ngb_handoff_canonical proof_new
/* Explicit native recipe adapter; full native proof is separate. */
static bool doa3_motion_recipe(Doa3UpperRead read,void *opaque,uint32_t physical,bool patched)
{(void)read;(void)opaque;assert(!physical&&!patched);return old_proof;}
#include "patches/doa3/xemu-doa3-handoff-provider.inc"
#include "patches/ngb/xemu-ngb-handoff-provider.inc"
static void reset(void)
{
 memset(&motion_runtime,0,sizeof(motion_runtime));motion_runtime.settled=true;
 motion_runtime.retiring_valid=true;motion_runtime.retiring.motion_physical=0x764d000;
 motion_runtime.retiring.motion_bytes=0x9b3000;
 /* Raw policy can remain set while inactive for a different title. */
 motion_runtime.requested=1;motion_runtime.ram=0x8000000;motion_runtime.state_version=9;
 semantic_requested=expansion_active=expansion_pending=fast_pending=retain_pending=kernel_ready=false;
 memset(&cache_value,0,sizeof(cache_value));cache_ok=old_proof=new_proof=true;
 ngb_mm_pending_state=ngb_mm_ready_state=ngb_mm_cleanup_state=false;xemu_doa3_mm_init_entry=0;ngb_ram_media=false;bootstrap=true;
 ngb_ram_bank_attempted=ngb_ram_reduced=ngb_ram_move_seen=false;
 ngb_ram_bank_stage=ngb_ram_rollback_pointer=0;memset(&ngb_reservation,0,sizeof(ngb_reservation));
 ngb_retiring=(NgbUpperRole){0x7f50000};ngb_retiring_valid=true;
 doa3_retire_clock=(NgbHandoffClock){.generation=1};ngb_retire_clock=(NgbHandoffClock){.generation=1};proof_calls=0;
 file_pending=ready_pending=native_pending=false;
 doa3_mm_requested=doa3_mm_ready_state=doa3_mm_pending_state=false;
 cpu_proof=true;
 memset(&reservation,0,sizeof(reservation));
}
static void target_doa(void)
{
 semantic_requested=true;motion_runtime.session=motion_runtime.resetting=true;
 motion_runtime.settled=false;memset(&motion_runtime.retiring,0,sizeof(motion_runtime.retiring));
 doa3_mm_requested=true;
}
static void fault(unsigned n)
{
 switch(n){
 case 1:motion_runtime.session=true;break;case 2:motion_runtime.inflight=true;break;
 case 3:motion_runtime.constructor=true;break;case 4:motion_runtime.physical=4096;break;
 case 5:motion_runtime.motion_bytes=4096;break;case 6:motion_runtime.cache_physical=4096;break;
 case 7:motion_runtime.patched=true;break;case 8:motion_runtime.booted=true;break;
 case 9:motion_runtime.resetting=true;break;case 10:motion_runtime.settled=false;break;
 case 11:semantic_requested=true;break;case 12:expansion_active=true;break;
 case 13:expansion_pending=true;break;case 14:fast_pending=true;break;
 case 15:retain_pending=true;break;case 16:cache_ok=false;break;
 case 17:cache_value.physical_base=4096;break;case 18:cache_value.allocation_size=4096;break;
 case 19:cache_value.flags=LR_DOA3_CACHE_RESERVED;break;case 20:old_proof=false;break;
 }
}
static enum NgbHandoffResult prepare(bool ngb,bool self,Doa3KernelBootPlan*p,NgbHandoffTicket*t)
{return ngb?xemu_ngb_retire_prepare(NULL,NULL,0x8000000,DOA3_MM_BOOT_ENTRY,true,self,p,t):
 xemu_doa3_retire_prepare(NULL,NULL,0x8000000,DOA3_MM_BOOT_ENTRY,true,p,t);}
static bool finish(bool ngb,bool self,const NgbHandoffTicket*t)
{return ngb?xemu_ngb_retire_finish(t,self,NULL,NULL):xemu_doa3_retire_finish(t,NULL,NULL);}
int main(void)
{
 for(unsigned f=0;f<=20;f++){
  reset();fault(f);Doa3KernelBootPlan p,before;memset(&p,0x5a,sizeof(p));before=p;
  NgbHandoffTicket t={.generation=99},old=t;
  enum NgbHandoffResult r=prepare(false,false,&p,&t);
  assert(r==(f?NGB_HANDOFF_REFUSED:NGB_HANDOFF_PREPARED));
  if(f){assert(!memcmp(&p,&before,sizeof(p)));assert(ngb_handoff_equal(&t,&old));}
  else{assert(finish(false,false,&t));assert(!motion_runtime.retiring_valid);
   assert(motion_runtime.requested==1&&motion_runtime.ram==0x8000000&&motion_runtime.state_version==9);
   assert(!motion_runtime.booted&&motion_runtime.settled);}
  controls++;
 }
 for(unsigned kind=0;kind<3;kind++)for(unsigned empty=0;empty<2;empty++)for(unsigned f=0;f<10;f++){
  bool ngb=kind!=0,self=kind==2;reset();
  if(kind==1)target_doa();
  if(empty){memset(&motion_runtime.retiring,0,sizeof(motion_runtime.retiring));ngb_retiring.physical=0;}
  Doa3KernelBootPlan p;NgbHandoffTicket t;
  assert(prepare(ngb,self,&p,&t)==NGB_HANDOFF_PREPARED);
  if(self)ngb_mm_pending_state=true;
  if(kind==1)doa3_mm_pending_state=true;
  if(f==1)new_proof=false;
  if(f==2){if(ngb)xemu_ngb_retire_cancel();else xemu_doa3_retire_cancel();}
  if(f==3){if(ngb)ngb_retiring.physical^=4096;else motion_runtime.retiring.motion_physical^=4096;}
  if(f==4)t.generation++;
  if(f==5){fast_pending=true;file_pending=true;}
  if(f==6)cache_ok=false;
  if(f==7){if(ngb)ngb_retiring_valid=false;else motion_runtime.retiring_valid=false;}
  if(f==8){if(ngb)ngb_mm_ready_state=true;else motion_runtime.booted=true;}
  if(f==9){if(ngb)ngb_reservation.physical=4096;else motion_runtime.resetting=true;}
  NgbUpperRole old_ngb=ngb_retiring;Doa3UpperLayout old_doa=motion_runtime.retiring;
  bool valid=ngb?ngb_retiring_valid:motion_runtime.retiring_valid;
  assert(finish(ngb,self,&t)==(f==0));
  if(f){assert(!memcmp(&old_ngb,&ngb_retiring,sizeof(old_ngb)));assert(!memcmp(&old_doa,&motion_runtime.retiring,sizeof(old_doa)));
   assert(valid==(ngb?ngb_retiring_valid:motion_runtime.retiring_valid));}
  else {assert(!(ngb?ngb_retiring_valid:motion_runtime.retiring_valid));assert(!finish(ngb,self,&t));}
  controls++;
 }
 for(unsigned self=0;self<2;self++)for(unsigned f=0;f<18;f++){
  reset();
  if(!self)target_doa();
  if(f==1){if(self)bootstrap=false;else ngb_ram_media=true;}
  if(f==2)ngb_mm_pending_state=true;
  if(f==3)ngb_mm_ready_state=true;
  if(f==4)ngb_reservation.state=NGB_ALLOCATING;
  if(f==5)ngb_reservation.physical=4096;
  if(f==6)ngb_ram_bank_attempted=true;
  if(f==7)ngb_ram_reduced=true;
  if(f==8)ngb_ram_move_seen=true;
  if(f==9)ngb_ram_bank_stage=1;
  if(f==10)ngb_ram_rollback_pointer=4096;
  if(f==11){fast_pending=true;file_pending=true;}
  if(f==12)retain_pending=true;
  if(f==13)cache_ok=false;
  if(f==14)cache_value.physical_base=4096;
  if(f==15)cache_value.allocation_size=4096;
  if(f==16)cache_value.flags=LR_DOA3_CACHE_RESERVED;
  if(f==17)old_proof=false;
  Doa3KernelBootPlan p,before;memset(&p,0x33,sizeof(p));before=p;
  NgbHandoffTicket t={.generation=88},old=t;
  assert(prepare(true,self,&p,&t)==(f?NGB_HANDOFF_REFUSED:NGB_HANDOFF_PREPARED));
  if(f){assert(!memcmp(&before,&p,sizeof(p)));assert(ngb_handoff_equal(&t,&old));}
  controls++;
 }
 for(unsigned ngb=0;ngb<2;ngb++){
  reset();ngb_retiring_valid=false;motion_runtime.retiring_valid=false;
  Doa3KernelBootPlan p;NgbHandoffTicket t={.generation=77},before=t;
  assert(prepare(ngb,false,&p,&t)==NGB_HANDOFF_ABSENT);assert(ngb_handoff_equal(&t,&before));
  if(ngb)ngb_mm_ready_state=true;else kernel_ready=true;
  assert(prepare(ngb,false,&p,&t)==NGB_HANDOFF_REFUSED);
  assert(ngb_handoff_equal(&t,&before));controls++;
 }
 for(unsigned finishing=0;finishing<2;finishing++)for(unsigned f=0;f<31;f++){
  reset();target_doa();doa3_mm_pending_state=finishing;
  switch(f){
  case 1:semantic_requested=false;break;case 2:motion_runtime.session=false;break;
  case 3:motion_runtime.resetting=false;break;case 4:motion_runtime.settled=true;break;
  case 5:motion_runtime.inflight=true;break;case 6:motion_runtime.constructor=true;break;
  case 7:motion_runtime.physical=4096;break;case 8:motion_runtime.motion_bytes=4096;break;
  case 9:motion_runtime.cache_physical=4096;break;case 10:motion_runtime.patched=true;break;
  case 11:motion_runtime.booted=true;break;case 12:motion_runtime.retiring_valid=false;break;
  case 13:motion_runtime.retiring.cache_physical=4096;break;
  case 14:motion_runtime.retiring.motion_physical=4096;break;
  case 15:motion_runtime.retiring.motion_bytes=4096;break;
  case 16:doa3_mm_requested=false;break;case 17:doa3_mm_ready_state=true;break;
  case 18:doa3_mm_pending_state=!finishing;break;
  case 19:file_pending=true;break;case 20:ready_pending=true;break;
  case 21:retain_pending=true;break;case 22:native_pending=true;break;
  case 23:reservation.state=ALLOCATING;break;case 24:expansion_active=true;break;
  case 25:cache_ok=false;break;case 26:cache_value.flags=LR_DOA3_CACHE_RESERVED;break;
  case 27:cpu_proof=false;break;
  case 28:reservation.physical=4096;break;
  case 29:reservation.state=3;break;case 30:reservation.state=UINT32_MAX;break;
  }
  bool quiet=xemu_doa3_retire_boot_quiet(finishing);
  assert(quiet==(f==0||f==25||f==26));
  assert(ngb_retire_quiet(false,finishing)==(f==0));controls++;
 }
 reset();assert(xemu_ngb_retire_pending()&&xemu_doa3_retire_pending());
 xemu_ngb_retire_cancel();xemu_doa3_retire_cancel();
 assert(xemu_ngb_retire_pending()&&xemu_doa3_retire_pending());
 ngb_retiring_valid=motion_runtime.retiring_valid=false;
 assert(!xemu_ngb_retire_pending()&&!xemu_doa3_retire_pending());controls++;
 for(unsigned fault=0;fault<6;fault++) {
  reset();motion_runtime.retiring_valid=false;
  if(fault==1)doa3_mm_requested=true;
  if(fault==2)doa3_mm_ready_state=true;
  if(fault==3)doa3_mm_pending_state=true;
  if(fault==4)xemu_doa3_mm_init_entry=1;
  if(fault==5)old_proof=false;
  assert(xemu_doa3_empty_mm_quiet()==(fault==0||fault==5));
  assert(xemu_doa3_empty_mm_native_recipe(NULL,NULL)==(fault==0));controls++;
 }
 reset();bootstrap=false;ngb_mm_cleanup_state=true;
 Doa3KernelBootPlan empty_plan;NgbHandoffTicket empty_ticket;
 assert(prepare(true,true,&empty_plan,&empty_ticket)==NGB_HANDOFF_PREPARED);
 ngb_mm_pending_state=true;
 assert(xemu_ngb_retire_finish(&empty_ticket,true,NULL,NULL)&&!ngb_retiring_valid);controls++;
 printf("PASS %u actual provider controls; guest proof and surrounding runtime explicitly adapted\n",controls);
}
