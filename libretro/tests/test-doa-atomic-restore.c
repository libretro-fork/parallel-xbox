/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "patches/doa3/xemu-doa3-retain-meta.h"
/* Actual transaction and structural/meta codecs, explicit native proof,
 * CPU/block/payload adapters. No emulated kernel ownership claim here. */
typedef struct CPUX86State {unsigned dummy;} CPUX86State;
typedef struct CPUState {bool stopped;CPUX86State env;} CPUState;
typedef struct DriveInfo {unsigned dummy;} DriveInfo;
typedef struct BlockBackend {unsigned dummy;} BlockBackend;
typedef bool (*Doa3UpperRead)(void*,uint32_t,void*,size_t);
typedef struct Doa3StartupMemory {CPUState *cpu;} Doa3StartupMemory;
typedef struct Doa3UpperLayout {uint32_t cache_physical,motion_physical,motion_bytes;} Doa3UpperLayout;
static CPUState cpu,*first_cpu=&cpu,*current_cpu;static DriveInfo drive;static BlockBackend disc;
static struct {uint64_t ram_size;} machine;
#define MACHINE(x) (&machine)
#define qdev_get_machine() 0
#define X86_CPU(x) (x)
#define IF_IDE 1
enum {UNTRIED,ALLOCATING,RESTORED,FAILED};
enum {RETAIN_META_OFFSET=0x9b2000,RETAIN_BANKS_BYTES=0x800000};
static struct {
 bool requested,eligible,asset_suspended,inflight,constructor,resetting,session,settled,booted,patched,retiring_valid;
 uint32_t ram,physical,motion_bytes,cache_physical,state_version;Doa3UpperLayout retiring;
} motion_runtime;
static struct {bool enabled,required;uint32_t actual_ram_bytes,state,physical;} reservation;
static struct {uint32_t physical;bool claimed;Doa3RetainMeta meta;} retain_runtime;
static struct {uint64_t generation;} doa3_retire_clock;
static bool doa3_mm_requested,doa3_mm_ready_state,doa3_mm_pending_state,xemu_doa3_retain_hooks;
static uint32_t xemu_doa3_mm_init_entry;
static bool locked,running,pending,file_pending,ready_pending,retain_pending,compatible,ngb_empty;
static bool kernel_ok,recipe_ok,bindings_ok,owner_ok,metadata_ok,payload_ok,current_ok,acquire_ok;
static unsigned controls,refs,payload_calls,cache_translates,cache_bad_at,mutation,flushes;
static unsigned prepare_mutation,flush_mutation,compat_mutation,compat_calls;static Doa3MotionState *external_motion;
static uint64_t ngb_generation,media_id;static uint32_t old_physical;static bool old_empty;
static uint8_t page[4096],retain_payload_scratch[64];
static uint64_t expected_index=0x1234,expected_fixed=0x5678;
static bool bql_locked(void){return locked;}
static bool runstate_is_running(void){return running;}
static bool xemu_doa3_motion_restore_requested(void)
{return motion_runtime.requested&&motion_runtime.eligible&&motion_runtime.ram==0x08000000;}
static bool xemu_doa3_retire_pending(void){return pending;}
static bool xemu_doa3_file_pending(void){return file_pending;}
static bool xemu_doa3_ready_motion_pending(void){return ready_pending;}
static bool xemu_doa3_retain_pending(void){return retain_pending;}
static uint64_t xemu_ngb_retire_generation(void){return ngb_generation;}
static void mutate(unsigned which)
{
 switch(which){case 1:doa3_retire_clock.generation++;break;case 2:ngb_generation++;break;
 case 3:motion_runtime.requested=false;break;case 4:media_id++;break;case 5:current_ok=false;break;
 case 6:running=true;break;case 7:cpu.stopped=false;break;case 8:retain_pending=true;break;
 case 9:motion_runtime.asset_suspended=false;break;case 10:reservation.enabled=false;break;
 case 11:machine.ram_size=0x04000000;break;case 12:reservation.actual_ram_bytes=0x04000000;break;
 case 13:motion_runtime.eligible=false;break;case 14:motion_runtime.ram=0x04000000;break;
 case 15:external_motion->cache_physical=0x06000000;external_motion->cache_bytes=LR_DOA3_CACHE_ALLOCATION;
  external_motion->flags|=DOA3_MOTION_CACHE_ALLOCATED;break;}
}
bool lr_doa3_cache_state(LRDoa3CacheState*out){*out=(LRDoa3CacheState){0};return true;}
bool lr_doa3_cache_compatible(const LRDoa3CacheState*c){assert(c);if(!compat_calls++)mutate(compat_mutation);return compatible;}
#include "doa-idle.inc"
static void unpublished(void){assert(motion_runtime.physical==old_physical&&ngb_empty==old_empty);}
static bool ngb_empty_mm_doa_prepare(uint64_t*out){unpublished();mutate(prepare_mutation);*out=ngb_generation;return true;}
static bool ngb_empty_mm_doa_commit_ready(uint64_t g){unpublished();return ngb_generation==g;}
static void ngb_empty_mm_doa_commit(void){unpublished();ngb_empty=false;}
static DriveInfo*drive_get(int t,int bus,int unit){assert(t==1&&!bus&&unit==1);return &drive;}
static BlockBackend*blk_by_legacy_dinfo(DriveInfo*d){assert(d==&drive);return &disc;}
static bool lr_disk_retain_metadata_owner(BlockBackend*d,uint64_t*out)
{assert(d==&disc&&refs==1);if(!acquire_ok)return false;refs++;*out=media_id;return true;}
static bool lr_disk_metadata_owner_current(BlockBackend*d,uint64_t id)
{assert(d==&disc&&refs==2);return current_ok&&id==media_id;}
static void blk_unref(BlockBackend*d){assert(d==&disc&&refs==2);refs--;}
static void tb_flush__exclusive_or_serial(void){unpublished();flushes++;mutate(flush_mutation);}
static bool doa3_mm_context(CPUX86State*e){assert(e==&cpu.env);return true;}
static bool doa3_mm_read(void*p,uint32_t a,void*b,size_t n)
{(void)p;(void)a;(void)b;(void)n;return false;}
static bool doa3_kernel_layout_attest(Doa3UpperRead read,void*m,const Doa3UpperLayout*o)
{assert(read==doa3_mm_read&&((Doa3StartupMemory*)m)->cpu==&cpu&&o);unpublished();assert(flushes);return kernel_ok;}
static bool doa3_motion_recipe(Doa3UpperRead read,void*m,uint32_t p,bool patched)
{assert(read==doa3_mm_read&&m&&p&&patched);unpublished();return recipe_ok;}
static bool doa3_motion_bindings(Doa3UpperRead read,void*m,uint32_t p)
{assert(read==doa3_mm_read&&m&&p);unpublished();return bindings_ok;}
static bool doa3_mm_allocation_valid(Doa3UpperRead read,void*m,uint32_t p,uint32_t n)
{assert(read==doa3_mm_read&&m&&p&&n==LR_DOA3_CACHE_ALLOCATION);unpublished();return owner_ok;}
static bool translate(CPUX86State*e,uint32_t va,bool write,uint32_t*out)
{assert(e==&cpu.env&&write);unpublished();cache_translates++;*out=va-0x80000000+(cache_translates==cache_bad_at?4096:0);return true;}
static bool physical_ram(uint32_t p,size_t n){assert(p>=0x04000000&&n==4096);return true;}
#define DOA3_RETAIN_RUNTIME_SOURCES(cpu_arg) ((void)(cpu_arg),owner_ok)
static bool retain_owner_maps(CPUState*c,uint32_t p,unsigned n)
{assert(c==&cpu&&p&&n==DOA3_RETAIN_BYTES);unpublished();return owner_ok;}
static bool retain_read(void*c,uint32_t va,void*out,unsigned n)
{assert(c==&cpu&&va==0x87fff000&&n==4096);unpublished();if(!metadata_ok)return false;memcpy(out,page,n);return true;}
static bool payload_validate(bool(*read)(void*,uint32_t,void*,unsigned),void*c,uint32_t va,
 const Doa3RetainProfile*p,void*scratch,size_t n,uint64_t*index,uint64_t*fixed)
{
 assert(read==retain_read&&c==&cpu&&va==0x87e4d000&&p&&scratch&&n==64);unpublished();payload_calls++;
 mutate(mutation);
 *index=expected_index;*fixed=expected_fixed;return payload_ok;
}
#define doa3_retain_payload_validate payload_validate
static void ngb_handoff_cancel(__typeof__(doa3_retire_clock)*c){c->generation++;}
#include "patches/doa3/xemu-doa3-motion-restore-transaction.inc"
static void reset(LRDoa3CacheState*c,Doa3MotionState*m,bool cache)
{
 memset(&motion_runtime,0,sizeof(motion_runtime));memset(&reservation,0,sizeof(reservation));
 memset(&retain_runtime,0,sizeof(retain_runtime));motion_runtime.requested=motion_runtime.eligible=true;
 motion_runtime.asset_suspended=motion_runtime.settled=true;motion_runtime.ram=0x08000000;
 reservation.enabled=true;reservation.actual_ram_bytes=0x08000000;machine.ram_size=0x08000000;
 cpu.stopped=locked=compatible=ngb_empty=kernel_ok=recipe_ok=bindings_ok=owner_ok=metadata_ok=payload_ok=current_ok=acquire_ok=true;
 running=pending=file_pending=ready_pending=retain_pending=false;first_cpu=&cpu;current_cpu=NULL;
 doa3_mm_requested=doa3_mm_ready_state=doa3_mm_pending_state=xemu_doa3_retain_hooks=false;xemu_doa3_mm_init_entry=0;
 refs=1;payload_calls=cache_translates=cache_bad_at=mutation=flushes=prepare_mutation=flush_mutation=compat_mutation=compat_calls=0;external_motion=m;
 doa3_retire_clock.generation=3;ngb_generation=7;media_id=8;old_physical=0;old_empty=true;
 *c=(LRDoa3CacheState){.version=LR_DOA3_CACHE_VERSION,.profile_id=0x54430001,.disc_bytes=0x100000,
  .flags=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RAW_NATIVE};
 *m=(Doa3MotionState){.version=2,.flags=7,.motion_physical=0x0764d000,.motion_bytes=0x9b3000,.profile_id=0x54430001};
 if(cache){c->flags=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_CHD|LR_DOA3_CACHE_KERNEL_MM|LR_DOA3_CACHE_RESERVED;
  c->raw_sha1[0]=1;c->sha1[0]=2;c->physical_base=0x05000000;c->allocation_size=LR_DOA3_CACHE_ALLOCATION;
  m->flags|=DOA3_MOTION_CACHE_ALLOCATED;m->cache_physical=c->physical_base;m->cache_bytes=c->allocation_size;}
 const Doa3RetainProfile*p=doa3_retain_profile(293);assert(p);
 Doa3RetainMeta meta={.version=1,.state=DOA3_RETAIN_META_READY,.owner_physical=m->motion_physical,
  .owner_bytes=m->motion_bytes,.profile_id=0x54430001,.asset_id=p->id,.bytes=p->bytes,
  .index_bytes=p->index_bytes,.source_fnv64=p->source_fnv64,.index_fnv64=0x1234,.fixed_fnv64=0x5678};
 assert(doa3_retain_meta_encode(page,sizeof(page),&meta));expected_index=0x1234;expected_fixed=0x5678;
}
static void refused(LRDoa3CacheState*c,Doa3MotionState*m)
{
 uint32_t bytes=motion_runtime.motion_bytes,cache=motion_runtime.cache_physical;
 uint32_t reserved=reservation.physical,retained=retain_runtime.physical;bool ready=doa3_mm_ready_state;
 assert(!xemu_doa3_motion_restore_transaction(c,m));controls++;
 assert(ngb_empty==old_empty&&motion_runtime.physical==old_physical&&
  motion_runtime.motion_bytes==bytes&&motion_runtime.cache_physical==cache&&
  reservation.physical==reserved&&retain_runtime.physical==retained&&doa3_mm_ready_state==ready&&refs==1);controls++;
}
int main(void)
{
 LRDoa3CacheState c;Doa3MotionState m;
 for(unsigned fault=0;fault<28;fault++){
  reset(&c,&m,false);switch(fault){case 0:payload_ok=false;break;case 1:expected_index++;break;
  case 2:expected_fixed++;break;case 3:page[0]^=1;break;case 4:metadata_ok=false;break;
  case 5:owner_ok=false;break;case 6:kernel_ok=false;break;case 7:recipe_ok=false;break;
  case 8:bindings_ok=false;break;case 9:compatible=false;break;case 10:acquire_ok=false;break;
  case 11:motion_runtime.requested=false;break;case 12:running=true;break;case 13:cpu.stopped=false;break;
  case 14:doa3_retire_clock.generation=UINT64_MAX-1;break;case 15:retain_pending=true;break;case 16:m.profile_id=0;break;
  case 17:reservation.enabled=false;break;case 18:reservation.actual_ram_bytes=0x04000000;break;
  case 19:machine.ram_size=0x04000000;break;case 20:motion_runtime.eligible=false;break;
  case 21:motion_runtime.ram=0x04000000;break;case 22:locked=false;break;case 23:first_cpu=NULL;break;
  case 24:current_cpu=&cpu;break;case 25:m.version=3;break;case 26:m.motion_bytes++;break;case 27:m.flags|=0x100;break;}
  refused(&c,&m);
 }
 for(unsigned change=1;change<=10;change++){reset(&c,&m,false);mutation=change;refused(&c,&m);assert(payload_calls==1);controls++;}
 for(unsigned phase=0;phase<3;phase++)for(unsigned change=1;change<=14;change++){
  reset(&c,&m,false);if(phase==2)compat_mutation=change;else if(phase)flush_mutation=change;else prepare_mutation=change;refused(&c,&m);
 }
 const unsigned faults[]={1,2048,LR_DOA3_CACHE_ALLOCATION/4096};
 for(unsigned i=0;i<3;i++){reset(&c,&m,true);cache_bad_at=faults[i];refused(&c,&m);assert(!payload_calls);controls++;}
 for(unsigned cache=0;cache<2;cache++){
  reset(&c,&m,cache);assert(xemu_doa3_motion_restore_transaction(&c,&m));controls++;
  assert(!ngb_empty&&motion_runtime.physical==m.motion_physical&&motion_runtime.motion_bytes==m.motion_bytes&&
   !motion_runtime.asset_suspended&&motion_runtime.requested&&doa3_mm_requested&&doa3_mm_ready_state&&
   !xemu_doa3_mm_init_entry&&retain_runtime.physical==m.motion_physical&&retain_runtime.claimed&&
   reservation.physical==m.cache_physical&&refs==1&&payload_calls==1);controls++;
 }
 for(unsigned bad=0;bad<2;bad++){
  reset(&c,&m,false);ngb_empty=old_empty=false;motion_runtime.physical=old_physical=0x07000000;
  motion_runtime.motion_bytes=0x9b3000;motion_runtime.booted=true;doa3_mm_requested=doa3_mm_ready_state=true;
  retain_runtime.physical=0x07000000;retain_runtime.claimed=true;
  if(bad){payload_ok=false;refused(&c,&m);}
  else{assert(xemu_doa3_motion_restore_transaction(&c,&m));controls++;
   assert(motion_runtime.physical==m.motion_physical&&retain_runtime.physical==m.motion_physical&&refs==1);controls++;}
 }
 reset(&c,&m,false);mutation=15;assert(xemu_doa3_motion_restore_transaction(&c,&m));controls++;
 assert(m.cache_physical==0x06000000&&!reservation.physical&&!motion_runtime.cache_physical);controls++;
 /* Original outer-v3 8 MiB ownership must use the same atomic transaction
  * without retained metadata or stale retained host hooks. */
 for(unsigned cache=0;cache<2;cache++) {
  reset(&c,&m,cache);m.version=1;m.motion_physical=0x07800000;m.motion_bytes=0x800000;
  assert(xemu_doa3_motion_restore_transaction(&c,&m));controls++;
  assert(motion_runtime.state_version==1&&motion_runtime.motion_bytes==0x800000&&
         !retain_runtime.physical&&!retain_runtime.claimed&&!xemu_doa3_retain_hooks&&
         !payload_calls&&!ngb_empty&&refs==1);controls++;
 }
 for(unsigned fault=0;fault<3;fault++) {
  reset(&c,&m,false);m.version=1;m.motion_physical=0x07800000;m.motion_bytes=0x800000;
  if(fault==0)kernel_ok=false;
  if(fault==1)recipe_ok=false;
  if(fault==2)bindings_ok=false;
  refused(&c,&m);
 }
 printf("PASS %u atomic motion restore controls\n",controls);return 0;
}
