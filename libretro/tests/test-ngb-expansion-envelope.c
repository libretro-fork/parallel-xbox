/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual ui/libretro-state.c transport, with bounded device/migration adapters.
 * Pure codecs and native kernel/PFN ownership have independent real tests. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "patches/doa3/xemu-doa3-motion-runtime.h"
#include "patches/doa3/xemu-doa3-ready-lifecycle.h"
#include "patches/ngb/xemu-ngb-empty-mm-transaction.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define DIV_ROUND_UP(a,b) (((a)+(b)-1)/(b))
#define le32_to_cpu(x) (x)
#define le64_to_cpu(x) (x)
#define cpu_to_le32(x) (x)
#define cpu_to_le64(x) (x)
#define MACHINE(x) (x)
typedef struct Error {int code;} Error;
typedef unsigned RunState;
enum {RUN_STATE_SAVE_VM=1,RUN_STATE_RESTORE_VM=2,SHUTDOWN_CAUSE_SNAPSHOT_LOAD=3,RUN_STATE_INTERNAL_ERROR=4};
typedef struct RAMBlock {unsigned bytes;} RAMBlock;
typedef struct QEMUFile {uint8_t *out;const uint8_t *in;size_t capacity,used;} QEMUFile;
typedef struct {QEMUFile *from_src_file;} MigrationIncomingState;
typedef struct {uint64_t writes;} BlockBackend;
typedef struct {unsigned unit;} DriveInfo;
static struct {uint32_t ram_size;} machine;
static MigrationIncomingState migration;
static BlockBackend disk;static DriveInfo hdd;
static LRDoa3CacheState live_cache;
static Doa3MotionState live_motion;
typedef struct CPUState {bool stopped;} CPUState;
static CPUState owned_cpu,*first_cpu=&owned_cpu,*current_cpu;
static bool bql_locked(void){return true;}
static bool running,cache_requested,expansion_enabled,motion_requested,kernel_ready;
static bool pending,retain_pending,ready_pending,file_pending,compatible_ok,disable_ok,cache_restore_ok;
static bool typed_ok,expansion_ok,retain_save_ok,retain_restore_ok,load_ok;
static uint32_t reservation_base,reservation_bytes;
static unsigned stops,starts,drain,loads,saves,errors,warnings,retained_validations;
static char order[64];static unsigned order_n;
static const uint8_t stream[16]={1,3,5,7,9,11,13,15,2,4,6,8,10,12,14,16};
bool lr_state_restoring(void);
static void record(char c){assert(order_n+1<sizeof(order));order[order_n++]=c;order[order_n]=0;}
static void error_setg(Error **errp,const char*fmt,...){(void)errp;(void)fmt;errors++;}
static void error_setg_errno(Error **errp,int e,const char*fmt,...){(void)e;error_setg(errp,fmt);}
static void warn_report(const char*fmt,...){(void)fmt;warnings++;}
static uint32_t g_random_int(void){return 0x12345678;}
static RunState runstate_get(void){return running?9:0;}
static bool runstate_is_running(void){return running;}
static void vm_stop(RunState s){assert(s==1||s==2||s==4);stops++;running=false;owned_cpu.stopped=true;}
static void vm_start(void){assert(!drain);starts++;running=true;owned_cpu.stopped=false;record('V');}
static void vm_resume(RunState s){assert(!drain);starts++;running=s!=0;owned_cpu.stopped=!running;}
static void bdrv_drain_all_begin(void){assert(!running);drain++;}
static void bdrv_drain_all_end(void){assert(drain);drain--;}
static void global_state_store(void){}
static __typeof__(machine)*qdev_get_machine(void){return &machine;}
static unsigned qemu_target_page_size(void){return 4096;}
static size_t qemu_ram_get_used_length(RAMBlock*b){return b->bytes;}
static void foreach_not_ignored_block(int(*fn)(RAMBlock*,void*),void*p){RAMBlock b={4096};fn(&b,p);}
#define IF_IDE 1
static DriveInfo*drive_get(int type,int bus,int unit){assert(type==1&&bus==0&&unit==0);return &hdd;}
static BlockBackend*blk_by_legacy_dinfo(DriveInfo*d){assert(d==&hdd);return &disk;}
static uint64_t blk_get_guest_write_generation(BlockBackend*b){return b->writes;}
static bool buffer_is_zero(const void*b,size_t n){const uint8_t*p=b;for(size_t i=0;i<n;i++)if(p[i])return false;return true;}
static void qemu_file_init_output(QEMUFile*f,uint8_t*b,size_t n){*f=(QEMUFile){.out=b,.capacity=n};}
static void qemu_file_init_input(QEMUFile*f,const uint8_t*b,size_t n){*f=(QEMUFile){.in=b,.capacity=n};}
static int qemu_savevm_state_libretro(QEMUFile*f,Error**e)
{(void)e;assert(drain&&!running&&f->capacity>=sizeof(stream));memcpy(f->out,stream,sizeof(stream));f->used=sizeof(stream);saves++;return 0;}
static size_t qemu_file_transferred(QEMUFile*f){return f->used;}
static int qemu_fclose(QEMUFile*f){(void)f;return 0;}
static MigrationIncomingState*migration_incoming_get_current(void){return &migration;}
static void qemu_system_reset(unsigned reason){assert(reason==3&&lr_state_restoring()&&!running&&drain);}
static int qemu_loadvm_state(QEMUFile*f,Error**e)
{(void)e;assert(drain&&!running&&f->in&&f->capacity==sizeof(stream));loads++;return load_ok?0:-EINVAL;}
static void migration_incoming_state_destroy(void){assert(migration.from_src_file);migration.from_src_file=NULL;}
bool lr_doa3_cache_requested(void){return cache_requested;}
bool lr_doa3_cache_state(LRDoa3CacheState*out){*out=live_cache;return true;}
bool lr_doa3_cache_compatible(const LRDoa3CacheState*s){(void)s;return compatible_ok;}
bool lr_doa3_cache_disable(void){assert(drain&&!running);return disable_ok;}
bool lr_doa3_cache_restore(const LRDoa3CacheState*s){(void)s;record('C');return cache_restore_ok;}
bool xemu_doa3_expansion_enabled(void){return expansion_enabled;}
bool xemu_doa3_expansion_pending(void){return pending;}
bool xemu_doa3_kernel_pending(void){return false;}
bool xemu_doa3_motion_pending(void){return false;}
bool xemu_doa3_motion_requested(void){return motion_requested;}
bool xemu_doa3_kernel_ready(void){return kernel_ready;}
bool xemu_doa3_expansion_reservation(uint32_t*p,uint32_t*n)
{if(!reservation_base)return false;if(p)*p=reservation_base;if(n)*n=reservation_bytes;return true;}
bool xemu_doa3_motion_state(Doa3MotionState*out){*out=live_motion;return true;}
bool xemu_doa3_motion_restore(const Doa3MotionState*s)
{assert(s->version==1&&s->motion_bytes==((s->flags&DOA3_MOTION_ALLOCATED)?0x800000u:0)&&loads&&!running&&drain);record('O');return typed_ok;}
bool xemu_doa3_motion_restore_retained(const Doa3MotionState*s)
{assert(s->version==2&&s->motion_bytes==((s->flags&DOA3_RETAIN_ALLOCATED)?0x9b3000u:0)&&loads&&!running&&drain);record('N');return typed_ok;}
bool xemu_doa3_motion_restore_legacy(void){record('L');return typed_ok;}
bool xemu_doa3_kernel_restore(bool extended){(void)extended;record('K');return typed_ok;}
bool xemu_doa3_expansion_restore(uint32_t p,uint32_t n)
{assert(!running&&drain);assert((!p&&!n)||(p==0x06ff0000&&n==0x1010000));record('E');return expansion_ok;}
bool xemu_doa3_retain_pending(void){return retain_pending;}
bool xemu_doa3_ready_motion_pending(void){return ready_pending;}
bool xemu_doa3_file_pending(void){return file_pending;}
bool xemu_doa3_fast_io_pending(void){return ready_pending||file_pending;}
bool xemu_doa3_retain_save_validate(void){assert(!running&&drain);retained_validations++;return retain_save_ok;}
bool xemu_doa3_retain_restore_validate(void){assert(!running&&drain&&loads);record('R');retained_validations++;return retain_restore_ok;}

#include "patches/ngb/xemu-ngb-expansion-state.h"
static bool ngb_enabled,ngb_typed,ngb_pending,ngb_save_ok,ngb_restore_ok;
static unsigned ngb_saves,ngb_restores;
static NgbExpansionState ngb_live;
bool ngb_ram_state_enabled(void){return ngb_enabled;}
bool ngb_ram_state_typed(void){return ngb_typed;}
bool ngb_ram_state_pending(void){return ngb_pending;}
uint64_t ngb_ram_state_disc_bytes(void){return ngb_live.disc_bytes;}
bool ngb_ram_state_save(NgbExpansionState*out)
{assert(!running&&drain);ngb_saves++;if(!ngb_enabled)return false;record('S');if(!ngb_save_ok)return false;*out=ngb_live;return true;}
bool ngb_ram_state_restore(const NgbExpansionState*s)
{assert(ngb_enabled&&!running&&drain&&loads&&ngb_xram_valid(s));ngb_restores++;record('G');return ngb_restore_ok;}
static bool handoff_ngb,handoff_doa;
static unsigned canceled_ngb,canceled_doa;
bool xemu_ngb_retire_pending(void){return handoff_ngb;}
bool xemu_doa3_retire_pending(void){return handoff_doa;}
void xemu_ngb_retire_cancel(void){canceled_ngb++;}
void xemu_doa3_retire_cancel(void){canceled_doa++;}
/* Empty-MM proof and native transaction are explicit adapters in this
 * legacy/v5 transport fixture. Their actual bodies have separate public tests. */
uint64_t xemu_ngb_retire_generation(void){return 1+canceled_ngb;}
uint64_t xemu_doa3_retire_generation(void){return 1+canceled_doa;}
bool xemu_ngb_empty_mm_active(void){return false;}
bool xemu_ngb_empty_mm_media_state(NgbEmptyMmState*out){(void)out;return false;}
bool xemu_ngb_empty_mm_save(NgbEmptyMmState*out){(void)out;return false;}
bool xemu_ngb_empty_mm_restore_idle(void){return true;}
bool xemu_ngb_empty_mm_restore(void){return false;}
bool xemu_doa3_motion_restore_requested(void){return motion_requested;}
bool xemu_doa3_motion_restore_transaction(const LRDoa3CacheState*cache,const Doa3MotionState*motion)
{
 bool valid=motion->version==2?xemu_doa3_motion_restore_retained(motion):xemu_doa3_motion_restore(motion);
 return valid&&xemu_doa3_expansion_restore(cache->physical_base,cache->allocation_size)&&
        (motion->version!=2||xemu_doa3_retain_restore_validate());
}
#include "ngb-handoff-envelope-actual.inc"
static void reset(unsigned version,bool chd)
{
 handoff_ngb=handoff_doa=false;canceled_ngb=canceled_doa=0;
 memset(&live_motion,0,sizeof(live_motion));memset(&live_cache,0,sizeof(live_cache));
 live_cache.version=LR_DOA3_CACHE_VERSION;live_cache.profile_id=0x54430001;
 live_cache.flags=LR_DOA3_CACHE_CONFIGURED|(chd?LR_DOA3_CACHE_CHD:LR_DOA3_CACHE_RAW_NATIVE);
 live_cache.disc_bytes=0x123456789;live_cache.partition_base=0x10000;
 if(chd){memset(live_cache.raw_sha1,0x41,20);memset(live_cache.sha1,0x92,20);}
 if(version==3||version==4){live_motion=(Doa3MotionState){.version=version==4?2:1,.flags=7,
  .motion_physical=0x05000000,.motion_bytes=version==4?0x9b3000:0x800000,.profile_id=0x54430001};}
 machine.ram_size=0x08000000;running=true;cache_requested=chd;expansion_enabled=motion_requested=true;
 kernel_ready=version!=1;pending=retain_pending=ready_pending=file_pending=false;
 compatible_ok=disable_ok=cache_restore_ok=typed_ok=expansion_ok=retain_save_ok=retain_restore_ok=load_ok=true;
 reservation_base=reservation_bytes=0;stops=starts=drain=loads=saves=errors=warnings=retained_validations=0;
 order_n=0;order[0]=0;lr_session=0;lr_restoring=false;
}

static void reset_ngb(unsigned flags)
{
 reset(1,false);ngb_enabled=ngb_typed=true;ngb_pending=false;ngb_save_ok=ngb_restore_ok=true;
 ngb_saves=ngb_restores=0;
 ngb_live=(NgbExpansionState){.version=1,.flags=flags,.profile=0x5443000d,.revision=5,
   .bank=0x81b6e000,.bank_bytes=0x2472000,.disc_bytes=7825162240ULL,
   .metadata_hash=UINT64_C(0x74cdd83f90cc9683)};
 if(flags&2){ngb_live.physical=0x7f50000;ngb_live.bytes=0xb0000;}
 if(flags&4){ngb_live.bank=0x81c1d000;ngb_live.bank_bytes=0x23c3000;}
 if(flags&8)ngb_live.common_slot=9;
}
int main(void)
{
 uint8_t bytes[1024],saved[1024],before[1024];Error*err=NULL;bool newer;unsigned cases=0;
 const unsigned flags[]={1,3,7,15};
 for(unsigned f=0;f<4;f++) {
  reset_ngb(flags[f]);memset(bytes,0x55,sizeof(bytes));
  assert(lr_state_save(bytes,sizeof(bytes),&err));
  assert(saves==1&&ngb_saves==1&&!retained_validations&&running&&!drain&&!strcmp(order,"S"));
  assert(ngb_xram_get(bytes+8,4)==5&&ngb_xram_get(bytes+12,4)==120&&!memcmp(bytes+160,stream,16));
  memcpy(saved,bytes,sizeof(saved));cases++;
  reset_ngb(flags[f]);assert(lr_state_load(saved,sizeof(saved),&newer,&err));
  assert(loads==1&&ngb_restores==1&&!retained_validations&&running&&!drain&&!strcmp(order,"GV"));cases++;
  assert(canceled_ngb==1&&canceled_doa==1);
  for(unsigned bad=0;bad<6;bad++) {
   reset_ngb(flags[f]);newer=true;memset(bytes,0x55,sizeof(bytes));memcpy(before,bytes,sizeof(bytes));
   if(bad==0)ngb_pending=true;
   if(bad==1)ngb_enabled=false;
   if(bad==2)machine.ram_size=0x4000000;
   if(bad==3)ngb_live.disc_bytes++;
   if(bad==4)bytes[0]=0;
   if(bad==5)ngb_restore_ok=false;
   if(bad==0){assert(!lr_state_save(bytes,sizeof(bytes),&err));assert(!memcmp(bytes,before,sizeof(bytes)));}
   memcpy(bytes,saved,sizeof(bytes));if(bad==4)bytes[40+64]^=1;
   assert(!lr_state_load(bytes,sizeof(bytes),&newer,&err));
   if(bad==5)assert(loads==1&&ngb_restores==1&&!running&&starts==0&&!drain&&!strcmp(order,"G"));
   else assert(!loads&&!ngb_restores&&running&&!stops&&!drain);
   cases++;
  }
  reset_ngb(flags[f]);ngb_save_ok=false;memset(bytes,0x55,sizeof(bytes));memcpy(before,bytes,sizeof(bytes));
  assert(!lr_state_save(bytes,sizeof(bytes),&err));assert(!memcmp(bytes,before,sizeof(bytes)));
  assert(!saves&&ngb_saves==1&&running&&!drain&&stops==1&&starts==1);cases++;
  reset_ngb(flags[f]);load_ok=false;assert(!lr_state_load(saved,sizeof(saved),&newer,&err));
  assert(loads==1&&!ngb_restores&&!running&&!starts&&!drain);cases++;
 }
 reset(1,false);ngb_enabled=ngb_typed=ngb_pending=false;
 assert(lr_state_save(bytes,sizeof(bytes),&err)&&ngb_xram_get(bytes+8,4)==1);cases++;
 reset(1,false);ngb_enabled=true;ngb_typed=ngb_pending=false;
 assert(lr_state_save(bytes,sizeof(bytes),&err)&&ngb_xram_get(bytes+8,4)==1);cases++;
 memcpy(saved,bytes,sizeof(saved));
 reset(1,false);ngb_enabled=true;ngb_typed=ngb_pending=false;
 assert(lr_state_load(saved,sizeof(saved),&newer,&err)&&loads==1&&!ngb_restores&&running);cases++;
 reset_ngb(15);ngb_enabled=false;
 assert(!lr_state_load(saved,sizeof(saved),&newer,&err)&&!loads&&running);cases++;
 reset_ngb(15);ngb_enabled=false;memset(bytes,0x55,sizeof(bytes));memcpy(before,bytes,sizeof(bytes));
 assert(!lr_state_save(bytes,sizeof(bytes),&err)&&!saves&&ngb_saves==1&&running&&!memcmp(before,bytes,sizeof(bytes)));cases++;
 reset(1,false);ngb_enabled=true;ngb_typed=false;ngb_pending=true;
 assert(!lr_state_load(saved,sizeof(saved),&newer,&err)&&!loads&&running);cases++;
 for(unsigned title=0;title<2;title++)for(unsigned stopped=0;stopped<2;stopped++) {
  reset(1,false);ngb_enabled=ngb_typed=ngb_pending=false;
  assert(lr_state_save(bytes,sizeof(bytes),&err));memcpy(saved,bytes,sizeof(saved));
  reset(1,false);ngb_enabled=ngb_typed=ngb_pending=false;running=!stopped;
  if(title)handoff_doa=true;else handoff_ngb=true;
  memset(bytes,0x55,sizeof(bytes));memcpy(before,bytes,sizeof(bytes));
  assert(!lr_state_save(bytes,sizeof(bytes),&err));
  assert(!memcmp(bytes,before,sizeof(bytes))&&!saves&&!stops&&!starts&&!drain);
  assert(running==!stopped&&!canceled_ngb&&!canceled_doa);cases++;
  assert(!lr_state_load(saved,sizeof(saved),&newer,&err));
  assert(!loads&&!stops&&!starts&&!drain&&running==!stopped&&!canceled_ngb&&!canceled_doa);cases++;
 }
 printf("PASS %u actual NGB state envelope controls; migration and ownership adapters stubbed\n",cases);
 return 0;
}
