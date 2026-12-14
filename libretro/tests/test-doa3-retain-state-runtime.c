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
#include "file-pending-actual.inc"
bool xemu_doa3_retain_save_validate(void){assert(!running&&drain);retained_validations++;return retain_save_ok;}
bool xemu_doa3_retain_restore_validate(void){assert(!running&&drain&&loads);record('R');retained_validations++;return retain_restore_ok;}
/* This fixture exercises DOA3 transport. The NGB provider/state suite covers
 * its independent installed-owner claims and cross-title refusal. */
#include "patches/ngb/xemu-ngb-expansion-state.h"
bool ngb_ram_state_enabled(void){return false;}
bool ngb_ram_state_typed(void){return false;}
bool ngb_ram_state_pending(void){return false;}
uint64_t ngb_ram_state_disc_bytes(void){return 0;}
bool ngb_ram_state_save(NgbExpansionState *s){(void)s;assert(false);return false;}
bool ngb_ram_state_restore(const NgbExpansionState *s){(void)s;assert(false);return false;}
bool xemu_ngb_retire_pending(void){return false;}
bool xemu_doa3_retire_pending(void){return false;}
void xemu_ngb_retire_cancel(void){}
void xemu_doa3_retire_cancel(void){}
/* Native transaction is an explicit transport adapter here. Actual atomic
 * owner publication/late proof failures run in test-doa-atomic-restore.c. */
uint64_t xemu_ngb_retire_generation(void){return 1;}
uint64_t xemu_doa3_retire_generation(void){return 1;}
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
        xemu_doa3_retain_restore_validate();
}
#include "libretro-state-actual.inc"
static void reset(unsigned version,bool chd)
{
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
int main(void)
{
 uint8_t state[1024],before[1024],saved4[1024],saved3[1024],saved1[1024],saved2[1024];Error*err=NULL;bool newer;
 for(unsigned v=1;v<=4;v++) {
  reset(v,v==2);memset(state,0x97,sizeof(state));assert(lr_state_save(state,sizeof(state),&err));
  assert(doa3_xram_get(state+8,4)==v&&saves==1&&retained_validations==1&&running&&!drain);
  assert(doa3_xram_get(state+12,4)==(v>=3?120:v==2?88:0));
  assert(!memcmp(state+40+(v>=3?120:v==2?88:0),stream,sizeof(stream)));
  if(v==4)memcpy(saved4,state,sizeof(state));else if(v==3)memcpy(saved3,state,sizeof(state));
  else if(v==2)memcpy(saved2,state,sizeof(state));else memcpy(saved1,state,sizeof(state));
 }
 for(unsigned v=1;v<=4;v++) {
  reset(v,v==2);const uint8_t*p=v==4?saved4:v==3?saved3:v==2?saved2:saved1;
  assert(lr_state_load(p,sizeof(state),&newer,&err)&&running&&loads==1&&!drain);
  assert(!strcmp(order,v==4?"NERCV":v==3?"OERCV":v==2?"LKERCV":"LKERV"));
 }
 /* Independent source-lease and native-call pending domains refuse every
  * envelope before coordinator
  * state, output bytes, disk_newer, migration or VM ownership can change. */
 for(unsigned domain=0;domain<2;domain++)for(unsigned v=1;v<=4;v++) {
  reset(v,v==2);ready_pending=domain==0;file_pending=domain==1;newer=true;
  memset(state,0x6a,sizeof(state));memcpy(before,state,sizeof(state));
  const uint8_t*p=v==4?saved4:v==3?saved3:v==2?saved2:saved1;
  assert(!lr_state_save(state,sizeof(state),&err));
  assert(!lr_state_load(p,sizeof(state),&newer,&err));
  assert(errors==2&&newer&&(domain==0?ready_pending:file_pending)&&running&&!stops&&!starts&&!drain);
  assert(!loads&&!saves&&!retained_validations&&!order_n&&!lr_session&&!lr_restoring);
  assert(!memcmp(state,before,sizeof(state)));
 }
 /* A failed native allocation still has a completed, empty typed MM. */
 for(unsigned v=3;v<=4;v++) {
  reset(v,false);live_motion.flags=DOA3_MOTION_MM_READY;
  live_motion.motion_physical=live_motion.motion_bytes=0;
  assert(lr_state_save(state,sizeof(state),&err));
  assert(lr_state_load(state,sizeof(state),&newer,&err));
  assert(!strcmp(order,v==4?"NERCV":"OERCV"));
 }
 /* Motion RAM is independent of FastIO: CHD identity remainsconfigured,
  * but no16MiB sector-cache reservation is required. */
 reset(4,true);cache_requested=false;assert(lr_state_save(state,sizeof(state),&err));
 assert(doa3_xram_get(state+8,4)==4);
 assert(lr_state_load(state,sizeof(state),&newer,&err)&&!strcmp(order,"NERCV"));
 /* A reserved or unused-but-owned CHDextent staysexplicit in the v4record. */
 for(unsigned bound=0;bound<2;bound++) {
  reset(4,true);live_motion.flags|=DOA3_MOTION_CACHE_ALLOCATED;
  live_motion.cache_physical=0x06ff0000;live_motion.cache_bytes=0x1010000;
  if(bound){reservation_base=0x06ff0000;reservation_bytes=0x1010000;}
  assert(lr_state_save(state,sizeof(state),&err));
  assert(lr_state_load(state,sizeof(state),&newer,&err)&&!strcmp(order,"NERCV"));
 }
 reset(4,false);retain_pending=true;memset(state,0xa6,sizeof(state));memcpy(before,state,sizeof(state));
 assert(!lr_state_save(state,sizeof(state),&err)&&!stops&&!saves&&!memcmp(state,before,sizeof(state)));
 assert(!lr_state_load(saved4,sizeof(saved4),&newer,&err)&&!stops&&!loads&&!drain);
 for(unsigned bad=0;bad<6;bad++) {
  reset(4,false);memcpy(state,saved4,sizeof(state));
  if(bad==0)doa3_xram_put(state+8,3,4); /* outerv3 cannot reinterpret recordv2 */
  if(bad==1)doa3_xram_put(state+140,0x800000,4);
  if(bad==2)doa3_xram_put(state+12,88,4);
  if(bad==3)motion_requested=false;
  if(bad==4)compatible_ok=false;
  if(bad==5)machine.ram_size=0x04000000;
  assert(!lr_state_load(state,sizeof(state),&newer,&err)&&!stops&&!loads&&!drain);
 }
 machine.ram_size=0x08000000;
 reset(4,false);retain_save_ok=false;memset(state,0xa6,sizeof(state));memcpy(before,state,sizeof(state));
 assert(!lr_state_save(state,sizeof(state),&err)&&stops==1&&running&&!saves&&!memcmp(before,state,sizeof(state)));
 for(unsigned fault=0;fault<4;fault++) {
  reset(4,false);if(fault==0)typed_ok=false;if(fault==1)expansion_ok=false;
  if(fault==2)retain_restore_ok=false;
  if(fault==3)load_ok=false;
  assert(!lr_state_load(saved4,sizeof(saved4),&newer,&err)&&!running&&!starts&&loads==1&&!drain);
  assert(!strchr(order,'V'));
 }
 /* Legacy native/cache records must still reject post-RAM retained proof
  * failures. Allocated v3/v4 records use the separate atomic API above. */
 for(unsigned v=1;v<=2;v++) {
  reset(v,v==2);retain_restore_ok=false;
  assert(!lr_state_load(v==1?saved1:saved2,sizeof(state),&newer,&err));
  assert(loads==1&&!running&&!starts&&!drain&&!strchr(order,'V'));
 }
 reset(4,false);cache_restore_ok=false;
 assert(lr_state_load(saved4,sizeof(saved4),&newer,&err)&&running&&warnings==1&&!strcmp(order,"NERCV"));
 puts("PASS actual state transport:v1/v2/v3/v4 envelopes, old/new typed dispatch, pending no-mutation, postRAM retained validation before resume, cache-only recoverable miss");
 return 0;
}
