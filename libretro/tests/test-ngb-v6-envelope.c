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
struct CPUState {bool stopped;};
static CPUState owned_cpu,*first_cpu=&owned_cpu,*current_cpu;
static bool locked=true;
static bool empty_active,empty_save_ok,empty_media_ok,empty_idle_ok,empty_proof_ok,old_owner;
static unsigned failure_mode,empty_restores,published,transactions;
static uint64_t ngb_generation=1,doa_generation=1;
static NgbEmptyMmState media;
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
bool lr_state_empty_restore_proof_begin(NgbEmptyRestoreTicket *);
bool lr_state_save(void *,size_t,Error **);
bool lr_state_load(const void *,size_t,bool *,Error **);
static int qemu_loadvm_state(QEMUFile*f,Error**e)
{(void)e;assert(drain&&!running&&f->in&&f->capacity==sizeof(stream));loads++;
 NgbEmptyRestoreTicket ticket,unchanged;memset(&ticket,0xa5,sizeof(ticket));unchanged=ticket;
 assert(!lr_state_empty_restore_proof_begin(&ticket)&&!memcmp(&ticket,&unchanged,sizeof(ticket)));
 if(failure_mode==4)ngb_generation++;
 if(failure_mode==9){
  uint8_t scratch[256],before[256];bool newer;
  memset(scratch,0x55,sizeof(scratch));memcpy(before,scratch,sizeof(before));
  assert(!lr_state_save(scratch,sizeof(scratch),e)&&!memcmp(scratch,before,sizeof(scratch)));
  assert(!lr_state_load(f->in,f->capacity,&newer,e)&&loads==1);
 }
 if(!load_ok){running=true;owned_cpu.stopped=false;}
 return load_ok?0:-EINVAL;}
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

static bool bql_locked(void){return locked;}
bool xemu_ngb_retire_pending(void){return false;}
bool xemu_doa3_retire_pending(void){return false;}
uint64_t xemu_ngb_retire_generation(void){return ngb_generation;}
uint64_t xemu_doa3_retire_generation(void){return doa_generation;}
void xemu_ngb_retire_cancel(void){ngb_generation++;}
void xemu_doa3_retire_cancel(void){doa_generation++;}
bool xemu_ngb_empty_mm_active(void){return empty_active;}
bool xemu_ngb_empty_mm_media_state(NgbEmptyMmState*out)
{if(!empty_media_ok)return false;*out=media;return true;}
bool xemu_ngb_empty_mm_save(NgbEmptyMmState*out)
{assert(drain&&!running);if(!empty_save_ok)return false;*out=media;return true;}
bool xemu_ngb_empty_mm_restore_idle(void){assert(drain&&!running);return empty_idle_ok;}
bool xemu_ngb_empty_mm_restore(void);
bool xemu_doa3_motion_restore_requested(void){return motion_requested;}
bool xemu_doa3_motion_restore_transaction(const LRDoa3CacheState*c,const Doa3MotionState*m)
{
 (void)c;assert(drain&&!running&&loads&&m->motion_physical==0x5000000);
 transactions++;if(!typed_ok)return false;old_owner=false;empty_active=false;published++;return true;
}
#include "ngb-v6-envelope-actual.inc"
/* Explicit native proof/commit adapter. UI flow, migration authority and
 * envelope/codecs are real. No kernel ownership is inferred from this seam. */
bool xemu_ngb_empty_mm_restore(void)
{
 empty_restores++;assert(!running&&drain&&loads&&old_owner&&!published);
 NgbEmptyRestoreTicket ticket,other;memset(&other,0x55,sizeof(other));
 if(!lr_state_empty_restore_proof_begin(&ticket))return false;
 assert(!lr_state_empty_restore_proof_begin(&other));
 if(!empty_proof_ok)return false;
 if(failure_mode==5)ngb_generation++;
 if(failure_mode==8)ticket.claim.media_tag++;
 if(!lr_state_empty_restore_commit_enter(&ticket))return false;
 old_owner=false;empty_active=true;published++;return true;
}
static void reset(unsigned version)
{
 live_cache=(LRDoa3CacheState){.version=LR_DOA3_CACHE_VERSION,.profile_id=0x54430001,
  .flags=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RAW_NATIVE,.disc_bytes=0x123456789};
 live_motion=(Doa3MotionState){.version=version==4?2:1,.flags=7,.motion_physical=0x5000000,
  .motion_bytes=version==4?0x9b3000:0x800000,.profile_id=0x54430001};
 media=(NgbEmptyMmState){.version=1,.media_kind=1,.title_id=0x5443000d,
  .certificate_bytes=0x1ec,.disc_bytes=7825162240ULL,.xbe_bytes=0x45c0,.media_tag=0x123456789};
 if(version==1)live_motion=(Doa3MotionState){0};
 machine.ram_size=0x8000000;running=true;owned_cpu.stopped=false;first_cpu=&owned_cpu;current_cpu=NULL;locked=true;
 cache_requested=false;expansion_enabled=motion_requested=true;kernel_ready=version!=1;
 pending=retain_pending=ready_pending=file_pending=false;
 compatible_ok=disable_ok=cache_restore_ok=typed_ok=expansion_ok=retain_save_ok=retain_restore_ok=load_ok=true;
 ngb_enabled=ngb_typed=ngb_pending=false;ngb_save_ok=ngb_restore_ok=true;ngb_saves=ngb_restores=0;
 reservation_base=reservation_bytes=0;stops=starts=drain=loads=saves=errors=warnings=retained_validations=0;
 order_n=0;order[0]=0;lr_session=0;lr_restoring=false;
 empty_active=version==6;empty_save_ok=empty_media_ok=empty_idle_ok=empty_proof_ok=old_owner=true;
 failure_mode=empty_restores=published=transactions=0;ngb_generation=doa_generation=1;
 lr_empty_restore=(NgbEmptyRestoreFlow){.generation=1};lr_empty_restore_drained=false;
}
int main(void)
{
 uint8_t bytes[1024],saved[1024];Error*err=NULL;bool newer;unsigned cases=0;
 reset(6);assert(lr_state_save(bytes,sizeof(bytes),&err));
 assert(saves==1&&running&&!drain&&ngb_empty_mm_get(bytes+8,4)==6&&ngb_empty_mm_get(bytes+12,4)==80);
 memcpy(saved,bytes,sizeof(saved));cases++;
 for(unsigned stopped=0;stopped<2;stopped++) {
  reset(6);running=!stopped;owned_cpu.stopped=stopped;
  assert(lr_state_load(saved,sizeof(saved),&newer,&err));
  assert(loads==1&&empty_restores==1&&published==1&&!old_owner&&empty_active&&!drain);
  assert(running==!stopped&&lr_empty_restore.phase==NGB_EMPTY_RESTORE_IDLE);cases++;
 }
 for(unsigned bad=0;bad<8;bad++) {
  reset(6);memcpy(bytes,saved,sizeof(bytes));
  switch(bad){case 0:machine.ram_size=0x4000000;break;case 1:media.media_tag++;break;
   case 2:bytes[40+64]=3;break;case 3:bytes[40+68]=1;break;
   case 4:ngb_empty_mm_put(bytes+12,79,4);break;case 5:empty_media_ok=false;break;
   case 6:pending=true;break;case 7:ngb_pending=true;break;}
  assert(!lr_state_load(bytes,sizeof(bytes),&newer,&err));
  assert(!loads&&!stops&&running&&!drain&&old_owner&&!published);cases++;
 }
 for(unsigned bad=1;bad<=8;bad++) {
  if(bad==7)continue;
  reset(6);failure_mode=bad;
  if(bad==1)empty_idle_ok=false;
  if(bad==2)load_ok=false;
  if(bad==3)empty_proof_ok=false;
  if(bad==6)locked=false;
  assert(!lr_state_load(saved,sizeof(saved),&newer,&err));
  assert(old_owner&&!published&&!drain&&lr_empty_restore.phase==NGB_EMPTY_RESTORE_IDLE);
  assert(running==(bad==1));cases++;
 }
 for(unsigned version=3;version<=4;version++) {
  reset(version);assert(lr_state_save(bytes,sizeof(bytes),&err));
  reset(version);empty_active=true;
  assert(lr_state_load(bytes,sizeof(bytes),&newer,&err));
  assert(transactions==1&&published==1&&!old_owner&&!empty_active&&running&&!retained_validations);cases++;
  reset(version);empty_active=true;typed_ok=false;
  assert(!lr_state_load(bytes,sizeof(bytes),&newer,&err));
  assert(transactions==1&&!published&&old_owner&&!running&&!drain);cases++;
  reset(version);empty_active=true;motion_requested=false;
  assert(!lr_state_load(bytes,sizeof(bytes),&newer,&err));assert(!loads&&running&&old_owner);cases++;
 }
 reset(6);disable_ok=false;
 assert(!lr_state_load(saved,sizeof(saved),&newer,&err));
 assert(!loads&&running&&old_owner&&!published&&!drain);cases++;
 reset(6);failure_mode=9;
 assert(lr_state_load(saved,sizeof(saved),&newer,&err)&&loads==1&&published==1&&running);cases++;
 reset(6);lr_empty_restore.phase=NGB_EMPTY_RESTORE_PREPARED;
 memset(bytes,0x55,sizeof(bytes));
 assert(!lr_state_save(bytes,sizeof(bytes),&err));
 assert(!lr_state_load(saved,sizeof(saved),&newer,&err));
 assert(!loads&&!stops&&running&&old_owner&&!published&&lr_empty_restore.phase==NGB_EMPTY_RESTORE_PREPARED);cases++;
 reset(6);empty_save_ok=false;memset(bytes,0x55,sizeof(bytes));
 assert(!lr_state_save(bytes,sizeof(bytes),&err)&&running&&!drain&&!saves);
 for(unsigned i=0;i<sizeof(bytes);i++)assert(bytes[i]==0x55);
 cases++;
 reset(1);assert(lr_state_save(bytes,sizeof(bytes),&err)&&ngb_empty_mm_get(bytes+8,4)==1);
 reset(1);assert(lr_state_load(bytes,sizeof(bytes),&newer,&err)&&loads==1&&running);cases++;
 reset(1);empty_active=true;
 assert(!lr_state_load(bytes,sizeof(bytes),&newer,&err)&&!loads&&!stops&&running&&old_owner);cases++;
 printf("PASS %u actual UI v6/atomic motion envelope controls with explicit migration/native adapters\n",cases);
 return 0;
}
