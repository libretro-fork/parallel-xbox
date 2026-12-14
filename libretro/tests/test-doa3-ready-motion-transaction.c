/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual adapter extraction, modeled source/map transports; no game data. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <inttypes.h>
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include "doa3-ready-chd-batch-types.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define DOA3_EXPANSION_ENTRY 0x1651a5u
#define R_ESP 4
#define R_EAX 0
#define R_CS 1
#define R_ESI 6
#define HF_CPL_MASK 3
#define HF_CS32_MASK 4
#define DOA3_EXPANSION_BYTES 0x1010000
#define DOA3_READY_LOADING_LATE 1
#define DOA3_READY_LOADING_EARLY 2
typedef struct {uint32_t regs[8],cr[5],eip,eflags,hflags;struct {uint32_t base;}segs[6];} CPUX86State;
typedef struct {CPUX86State env;} CPUState;
#define X86_CPU(c) (c)
typedef struct {int unused;} DriveInfo;
typedef struct {uint64_t media;} BlockBackend;
typedef struct {uint32_t cr0,cr3,cr4,eflags,cs_base,cpl,code_bits,ram_bytes;uint64_t epoch;}Doa3ReadyMapCPU;
typedef struct {Doa3ReadyMapCPU cpu;unsigned count;bool failed;void*opaque;bool(*read)(void*,uint32_t,void*,unsigned);struct {uint32_t physical;}protected_pages[128];}Doa3ReadyMapTracker;
typedef struct {uintptr_t host;void*owner;uint64_t media_id,snapshot,offset;uint32_t bytes;}Doa3ReadyMapLoan;
typedef struct {uint32_t physical,bytes;}Doa3ReadyMapOwner;
typedef struct {unsigned count;struct {uint32_t physical,bytes,source_offset;uintptr_t host;}segments[18],size_store;uint32_t size_value;}Doa3ReadyMapPlan;
static CPUState cpu,*current_cpu=&cpu;
static bool doa3_fast_io=true,locked=true,context_ok=true,read_ok=true,title_ok=true;
static bool code_ok=true,source_ok=true,rw_ok=true,raw_ok=true,pool_ok=true,flow_ok=true;
static struct {bool collect;} protected;
static DriveInfo dvd;
static BlockBackend blk={7};
static unsigned reads,loans,releases,logs,plans,writes,queues;
static uint8_t input[96];
static bool bql_locked(void){return locked;}
static bool doa3_mm_context(CPUX86State*e){(void)e;return context_ok;}
static uint32_t ldl_le_p(const void*p){uint32_t x;memcpy(&x,p,4);return x;}

static uint32_t xemu_doa3_expansion_probe(const void*h,unsigned hn,const void*c,unsigned cn){(void)h;(void)hn;(void)c;(void)cn;return title_ok?DOA3_EXPANSION_ENTRY:0;}

static bool physical_read(uint32_t pa,void*out,unsigned n);
static bool translate(CPUX86State*e,uint32_t a,bool write,uint32_t*p){(void)e;assert(write);*p=a;return rw_ok;}
static bool physical_ram(uint32_t a,unsigned n){(void)a;assert(n<=4096);return true;}
enum{IF_IDE};
static DriveInfo*drive_get(int t,int b,int u){assert(t==IF_IDE&&b==0&&u<=1);return &dvd;}
static BlockBackend*blk_by_legacy_dinfo(DriveInfo*d){assert(d==&dvd);return &blk;}
static uint64_t lr_disk_read_identity(BlockBackend*b){return b->media;}
static uint8_t payload[0x200000];
static bool lr_disk_retain_ready_raw_view(BlockBackend*b,uint64_t media,uint64_t off,unsigned n,const uint8_t**data,void**owner){assert(b==&blk&&media==7&&off==100&&n&&n<=0x200000);if(!raw_ok)return false;loans++;*data=payload;*owner=&blk;return true;}
static void lr_disk_release_read_view(void*owner){assert(owner==&blk);releases++;}
static unsigned batch_submits,batch_releases;static int batch_ready=1,submit_result;
static bool batch_matches=true;static uint8_t decoded[2][0x100000];static int decoded_owner[2];
static int lr_disk_submit_chd_batch(BlockBackend*b,uint64_t media,uint64_t off,unsigned n,LRDiskCHDBatch*out){
 assert(b==&blk&&media==7&&off==100&&n<=0x200000);if(submit_result)return submit_result;
 *out=(LRDiskCHDBatch){.decoded={.request={&decoded_owner[0],n>0x100000?&decoded_owner[1]:NULL},.count=n>0x100000?2:1,.offset=off,.length=n},.media_id=media,.offset=off,.length=n};batch_submits++;return 0;
}
static bool lr_disk_chd_batch_matches(BlockBackend*b,const LRDiskCHDBatch*p){assert(b==&blk&&p->media_id==7);return batch_matches;}
static int lr_disk_poll_chd_batch(const LRDiskCHDBatch*p,LRCHDSpan out[2]){
 memset(out,0,sizeof(LRCHDSpan)*2);if(batch_ready!=1)return batch_ready;
 size_t covered=0;for(unsigned i=0;i<p->decoded.count;i++){size_t n=MIN(p->length-covered,0x100000);out[i]=(LRCHDSpan){decoded[i],n,p->offset+covered};covered+=n;}return 1;
}
static void lr_disk_release_chd_batch(LRDiskCHDBatch*p){if(p->decoded.count)batch_releases++;memset(p,0,sizeof(*p));}

typedef struct {int unused;}MemoryRegion;
typedef struct {MemoryRegion*mr;uint64_t offset_within_region,size;bool readonly;}MemoryRegionSection;
static MemoryRegion ram_region;static unsigned ram_refs;static bool section_readonly,section_alias;
static struct {uint64_t ram_size;} machine={0x8000000};
#define MACHINE(p) (p)
static void*qdev_get_machine(void){return &machine;}
#undef MACHINE
#define MACHINE(p) ((typeof(machine)*)(p))
static void*get_system_memory(void){return &machine;}
static MemoryRegionSection memory_region_find(void*m,uint32_t a,uint64_t n){(void)m;assert((uint64_t)a+n<=0x8000000);ram_refs++;return (MemoryRegionSection){&ram_region,a+(section_alias?4096:0),n,section_readonly};}
static bool memory_region_is_ram(MemoryRegion*m){return m==&ram_region;}
static bool memory_region_is_rom(MemoryRegion*m){(void)m;return false;}
static bool memory_region_is_ram_device(MemoryRegion*m){(void)m;return false;}
static void*memory_region_get_ram_ptr(MemoryRegion*m){assert(m==&ram_region);return (void*)(uintptr_t)0x10000000;}
static void memory_region_unref(MemoryRegion*m){assert(m==&ram_region&&ram_refs);ram_refs--;}
static uint64_t int128_get64(uint64_t x){return x;}
static struct {bool resetting,retiring_valid,inflight,constructor,patched,booted;uint32_t physical,motion_bytes,cache_physical;}motion_runtime;
static bool xemu_doa3_expansion_reservation(uint32_t*p,uint32_t*n){*p=*n=0;return false;}
static bool doa3_ready_map_init(Doa3ReadyMapTracker*t,const Doa3ReadyMapCPU*c,bool(*read)(void*,uint32_t,void*,unsigned),bool(*ram)(void*,uint32_t,unsigned,bool,uintptr_t*),void*o,uintptr_t host){(void)read;(void)ram;(void)host;*t=(Doa3ReadyMapTracker){.cpu=*c,.opaque=o};return true;}
static bool doa3_ready_map_virtual(void*o,uint32_t a,void*out,unsigned n){Doa3ReadyMapTracker*t=o;t->count++;return t->read?t->read(t->opaque,a,out,n):physical_read(a,out,n);}
static bool doa3_ready_map_physical(void*o,uint32_t a,void*out,unsigned n){Doa3ReadyMapTracker*t=o;t->count++;return t->read?t->read(t->opaque,a,out,n):physical_read(a,out,n);}
static bool doa3_ready_map_translate(Doa3ReadyMapTracker*t,uint32_t a,bool w,uint32_t*p){(void)t;return translate(&cpu.env,a,w,p);}
static bool doa3_ready_map_resolve(Doa3ReadyMapTracker*t,uint32_t a,unsigned n,bool w,uintptr_t*h){(void)t;(void)w;*h=0x10000000+a;return physical_ram(a,n);}

#define PGRAPH_VK_SLOTS 3
#define PGRAPH_VK_AUX_SLOTS 4
#define PGRAPH_CPU_PAGES 32768
#define PGRAPH_CPU_PAGE_BITS 12
#define PGRAPH_CPU_WORD_BITS 32
#define retro_atomic_thread_fence_acquire() ((void)0)
#define NV_PFIFO_CACHE1_DMA_STATE 0
#define NV_PFIFO_CACHE1_DMA_GET 1
#define NV_PFIFO_CACHE1_DMA_PUT 2
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT 0x1ffc0000u
#define NV_PFIFO_CACHE1_DMA_STATE_ERROR 0xe0000000u
#define GET_MASK(v,m) ((v)&(m))
#define retro_atomic_load_acquire_int(p) (*(p))
#define retro_atomic_load_relaxed_int(p) (*(p))
typedef struct {int held;}QemuMutex;
typedef struct {int type;}PGRAPHRenderer;
typedef struct {
    uintptr_t device;
    bool in_command_buffer, in_aux_command_buffer;
    uint32_t submit_count, settled_submit;
    struct { bool pending; } aux[PGRAPH_VK_AUX_SLOTS];
    int aux_npending;
    uint64_t aux_submitted, aux_settled;
    bool slot_fence_pending[PGRAPH_VK_SLOTS];
    struct { bool open, recording; } readback_batch;
    int download_dirty_surfaces_pending, seed_writeback_pending;
    struct { int check_pending; } display;
} PGRAPHVkState;
typedef struct {
    struct { int ahead[PGRAPH_CPU_PAGES / 32], dl_pending; } cpu;
    int renderer_switch_phase, pending_interrupts, waiting_for_flip;
    bool reports_pending, host_flip_pending;
    int guest_wrote_regs, flush_pending, sync_pending, scanout_changed;
    int framebuffer_in_use;
    uint32_t primitive_mode;
    bool clearing, inline_array_external_committed;
    uint32_t inline_array_length, inline_elements_length;
    uint32_t inline_buffer_length, draw_arrays_length;
    void *inline_array_external;
    PGRAPHVkState *vk_renderer_state;
    PGRAPHRenderer *renderer;
} PGRAPHState;
typedef struct NV2AState {
    int exiting;
    MemoryRegion *vram;
    PGRAPHState pgraph;
    struct {
        QemuMutex lock;
        unsigned unlocked_work;
        int thread_running, park_requests, halt, fifo_kick, guest_waiting;
        uint32_t pending_interrupts;
        int guest_kicks, guest_done, frame_end_req, frame_end_done;
        int regs[3];
    } pfifo;
} NV2AState;
static NV2AState nv2a,*g_nv2a=&nv2a;
typedef enum {DOA3_READY_GPU_OK,DOA3_READY_GPU_ARGUMENT,DOA3_READY_GPU_LOCKED,DOA3_READY_GPU_OWNER,DOA3_READY_GPU_RENDERER,DOA3_READY_GPU_FIFO,DOA3_READY_GPU_PENDING,DOA3_READY_GPU_PRIMITIVE,DOA3_READY_GPU_RECORDING,DOA3_READY_GPU_INFLIGHT,DOA3_READY_GPU_AHEAD}Doa3ReadyGpuReason;
typedef struct {NV2AState*owner;}Doa3ReadyGpuLoan;
static bool gpu_accept=true,gpu_held,global_ahead,protected_ahead,gpu_fifo_refuse;
static PGRAPHVkState vk;
static uint32_t pfifo_reg_r(NV2AState*d,unsigned r){return (uint32_t)d->pfifo.regs[r];}

static unsigned gpu_releases;

static bool dsp_watched;
static bool lr_dsp_ownership_match(MemoryRegion*mr,uint32_t pa,uint32_t n){(void)pa;assert(mr==&ram_region&&n);return dsp_watched;}
static void log_message(const char*f,...){(void)f;assert(!gpu_held);logs++;}
#define info_report log_message
#include "memory-runtime.inc"
static void put(unsigned at,uint32_t x){memcpy(input+at,&x,4);}

static uint64_t synthetic_hash;
#include "xemu-doa3-retain-profiles.h"
typedef struct {uint32_t cache_physical,motion_physical,motion_bytes;}Doa3UpperLayout;
typedef struct {const Doa3ReadyMapTracker*tracker;uint64_t epoch;Doa3UpperLayout owners;uintptr_t ram_host;uint32_t cr3;}Doa3ReadyMotionOwnerReceipt;
typedef struct {uint32_t pc,sp,cr3,worker_item,motion_physical,motion_bytes;uint64_t epoch;}Doa3ReadyMotionContext;
typedef struct {Doa3ReadyMotionContext context;uint32_t asset,bank,character,category,destination,bank_word,file_bytes,rounded_bytes,index_bytes,main_fiber,main_sp,loading_profile;uint64_t source_fnv64;uint8_t frame[48],keys[4][8];}Doa3ReadyMotionProof;
typedef struct {uint64_t source_offset,source_fnv64;uint32_t file_bytes,rounded_bytes,index_bytes,profile_id,asset_id,archive,cdrom,mounted_device;}Doa3ReadyMotionSource;
static bool mot_pending,mot_caller=true,mot_source=true,mot_map=true;
static unsigned mot_map_calls,mot_caller_calls,mot_fix_frame_calls;
static bool xemu_doa3_retain_pending(void){return mot_pending;}
static bool xemu_doa3_kernel_ready(void){return true;}
static bool doa3_ready_motion_caller(bool(*rd)(void*,uint32_t,void*,unsigned),void*m,const Doa3ReadyMotionContext*c,Doa3ReadyMotionProof*p){
 uint32_t checked;mot_caller_calls++;if(!mot_caller||!rd(m,0x10000,&checked,4))return false;
 const Doa3RetainProfile*f=doa3_retain_profile(ldl_le_p(input+4));assert(f);
 *p=(Doa3ReadyMotionProof){.context=*c,.asset=f->id,.destination=ldl_le_p(input+8),.bank_word=ldl_le_p(input+40),.bank=ldl_le_p(input+40)&255,.file_bytes=f->bytes,.rounded_bytes=(f->bytes+2047u)&~2047u,.index_bytes=f->index_bytes,.source_fnv64=synthetic_hash,.loading_profile=DOA3_READY_LOADING_EARLY};memcpy(p->frame,input,48);return true;
}
static bool doa3_ready_motion_source_attest(bool(*rd)(void*,uint32_t,void*,unsigned),void*m,unsigned id,Doa3ReadyMotionSource*p){
 (void)rd;(void)m;if(!mot_source)return false;const Doa3RetainProfile*f=doa3_retain_profile(id);assert(f);
 *p=(Doa3ReadyMotionSource){.source_offset=100,.file_bytes=f->bytes,.rounded_bytes=(f->bytes+2047u)&~2047u,.index_bytes=f->index_bytes,.source_fnv64=synthetic_hash,.asset_id=id};return true;
}
static bool doa3_ready_motion_map_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,unsigned bank,unsigned id,uint64_t media,uint64_t offset,const Doa3ReadyMapLoan*l,Doa3ReadyMapPlan*p){
 assert(o->motion_physical==0x6000000&&o->motion_bytes==0x9b3000&&bank<4&&doa3_retain_profile(id));
 assert(loans>releases&&l->owner==&blk&&l->snapshot==t->cpu.epoch&&l->media_id==media&&offset==100);mot_map_calls++;
 if(!mot_map)return false;*p=(Doa3ReadyMapPlan){.count=1,.size_value=l->bytes};p->segments[0].physical=0x6000000+bank*0x200000;p->segments[0].bytes=l->bytes;p->size_store.physical=0x4a10c0;return true;
}
static bool doa3_ready_motion_destination_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,unsigned bank,unsigned id,Doa3ReadyMapPlan*p){
 (void)t;assert(o->motion_physical==0x6000000&&bank<4);if(!mot_map)return false;
 *p=(Doa3ReadyMapPlan){.count=1,.size_value=(doa3_retain_profile(id)->bytes+2047u)&~2047u};p->segments[0].physical=0x6000000+bank*0x200000;p->segments[0].bytes=p->size_value;p->size_store.physical=0x4a10c0;return true;
}
typedef struct {uintptr_t host,owner_host;void*owner;uint32_t owner_bytes;uint64_t media_id,snapshot,offset,owner_source_offset;uint32_t bytes;}Doa3ReadyDecodedSpan;
typedef struct {uint32_t physical,bytes,logical_offset;uintptr_t destination_host,source_host;}Doa3ReadyMotionCopyWrite;
typedef struct {Doa3ReadyMapPlan destination;unsigned count,asset;uint32_t logical_bytes;uint64_t source_fnv64;Doa3ReadyDecodedSpan sources[2];Doa3ReadyMotionCopyWrite writes[2];}Doa3ReadyMotionCopyPlan;
static bool doa3_ready_motion_copy_plan(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,unsigned bank,unsigned id,uint64_t media,uint64_t offset,const Doa3ReadyDecodedSpan*s,unsigned n,Doa3ReadyMotionCopyPlan*p){
 memset(p,0,sizeof(*p));if(!doa3_ready_motion_destination_plan(t,o,bank,id,&p->destination))return false;p->count=n;uint32_t covered=0;
 for(unsigned i=0;i<n;i++){assert(s[i].owner==&decoded_owner[i]&&s[i].host==(uintptr_t)decoded[i]&&s[i].media_id==media&&s[i].snapshot==t->cpu.epoch&&s[i].offset==offset+covered&&s[i].owner_source_offset==s[i].offset);p->sources[i]=s[i];p->writes[i]=(Doa3ReadyMotionCopyWrite){p->destination.segments[0].physical+covered,s[i].bytes,covered,0,s[i].host};covered+=s[i].bytes;}
 assert(covered==p->destination.size_value);return true;
}
static bool doa3_ready_motion_copy_plan_owned(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,const Doa3ReadyMotionOwnerReceipt*r,unsigned bank,unsigned id,uint64_t media,uint64_t offset,const Doa3ReadyDecodedSpan*s,unsigned n,Doa3ReadyMotionCopyPlan*p){
 assert(r->tracker==t&&r->epoch==t->cpu.epoch&&!memcmp(&r->owners,o,sizeof(*o)));return doa3_ready_motion_copy_plan(t,o,bank,id,media,offset,s,n,p);
}
static bool doa3_ready_motion_map_plan_owned(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,const Doa3ReadyMotionOwnerReceipt*r,unsigned bank,unsigned id,uint64_t media,uint64_t offset,const Doa3ReadyMapLoan*l,Doa3ReadyMapPlan*p){
 assert(r->tracker==t&&r->epoch==t->cpu.epoch&&!memcmp(&r->owners,o,sizeof(*o)));return doa3_ready_motion_map_plan(t,o,bank,id,media,offset,l,p);
}

static void setup_mot(unsigned id,unsigned bank)
{
 memset(input,0,sizeof(input));put(0,0x8007f);put(4,id);put(8,0x86000000+bank*0x200000);put(12,0x800b9);put(40,0xabcd0000|bank);
 cpu.env.regs[R_ESP]=0x100000;cpu.env.cr[3]=0xf000;cpu.env.regs[R_ESI]=0x4a1062+bank*8;
 motion_runtime.physical=0x6000000;motion_runtime.motion_bytes=0x9b3000;motion_runtime.booted=motion_runtime.patched=true;
}
#include <setjmp.h>
#define R_EBX 3
#define CONFIG_DISPLAY_RENDERER_VULKAN 1
#define CONFIG_VULKAN 1
#define PGRAPH_RENDERER_SWITCH_PHASE_IDLE 0
#define DOA3_READY_GPU_OWNER_BUSY(d) ((d)->pfifo.unlocked_work)
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
static int address_space_memory;
static bool self_cpu=true,lock_busy,owner_ok=true,fix_ok=true,loading_ok=true;
static bool cancel_on_read,cancel_on_write,cancel_preserve_cpu,mutate_count_cpu,source_controls=true;
static unsigned physical_calls,cancelled,stops,exits,write_fail;
static uint64_t generation=42;
static uint8_t copied[0x200000];static uint32_t copied_count;
static jmp_buf escaped;static PGRAPHRenderer renderer={1};
bool xemu_doa3_ready_motion_pending(void);
void xemu_doa3_ready_motion_cancel(void);
static bool qemu_cpu_is_self(CPUState*c){return c==&cpu&&self_cpu;}
static int qemu_mutex_trylock(QemuMutex*m){if(lock_busy||m->held)return 1;m->held=1;gpu_held=true;return 0;}
static void qemu_mutex_unlock(QemuMutex*m){assert(m->held&&gpu_held);m->held=0;gpu_held=false;}
static const PGRAPHRenderer*pgraph_renderer(PGRAPHState*p){return p->renderer;}
static bool lr_disk_is_xbox_disc(BlockBackend*b){return b==&blk;}
static uint64_t blk_get_guest_write_generation(BlockBackend*b){(void)b;return generation;}
static void stl_le_p(void*p,uint32_t v){memcpy(p,&v,4);}
static void cpu_loop_exit_noexc(CPUState*c){assert(c==&cpu);exits++;longjmp(escaped,1);}
static void retain_stop(CPUState*c,const char*why){(void)why;stops++;cpu_loop_exit_noexc(c);}
static bool physical_read(uint32_t a,void*out,unsigned n){
 physical_calls++;if(cancel_on_read){cancel_on_read=false;xemu_doa3_ready_motion_cancel();cancelled++;if(!cancel_preserve_cpu){cpu.env.eip=0x123456;cpu.env.regs[R_ESP]=0x654320;}}
 memset(out,0,n);uint32_t v=0;
 if(a==0x48a528)v=3;else if(a==0x480b70)v=1;else if(a==0x4a0474)v=5;
 else if(a==0x5e5c4c)v=17;else if(a==0x5e5a08+17*32)v=1;
 else if(a==0x5e5a08+17*32+12)v=0x80200;else if(a==0x4a10c8)v=0x80070;
 else if(a>=0x488a28&&a<0x488a38)v=0x86000000+(a-0x488a28)/4*0x200000;
 else if(a>=0x100000&&a+n<=0x100000+sizeof(input)){memcpy(out,input+(a-0x100000),n);return true;}
 if(n<=4)memcpy(out,&v,n);return read_ok;
}
typedef struct {uint32_t pc,sp,cr3,worker_item,bank_word,motion_physical,motion_bytes;uint64_t epoch,request_epoch;}Doa3ReadyMotionFixContext;
typedef struct {uint32_t asset,bank,destination,bank_word,fix_sp,retry_pc,retry_sp,main_fiber,main_sp,loading_profile;uint8_t frame[44];}Doa3ReadyMotionFixProof;
static bool doa3_ready_motion_call_guards(bool(*rd)(void*,uint32_t,void*,unsigned),void*m){uint32_t b;return source_controls&&rd(m,0x10000,&b,4);}
static bool doa3_ready_motion_owner(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o){(void)o;uint32_t b;return owner_ok&&doa3_ready_map_physical(t,0x3ff0000,&b,4);}
static bool doa3_ready_motion_owner_attest(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o,Doa3ReadyMotionOwnerReceipt*r){
 if(!doa3_ready_motion_owner(t,o))return false;*r=(Doa3ReadyMotionOwnerReceipt){.tracker=t,.epoch=t->cpu.epoch,.owners=*o,.cr3=t->cpu.cr3};return true;
}
static bool doa3_ready_motion_fix_frame(bool(*rd)(void*,uint32_t,void*,unsigned),void*m,const Doa3ReadyMotionProof*i,uint32_t pair,const Doa3ReadyMotionFixContext*c,Doa3ReadyMotionFixProof*p){
 mot_fix_frame_calls++;(void)pair;uint32_t b;if(!fix_ok||!rd(m,0x10000,&b,4))return false;
 assert(c->sp==i->context.sp+8&&c->bank_word==i->bank_word&&c->epoch>i->context.epoch&&c->request_epoch==i->context.epoch);
 *p=(Doa3ReadyMotionFixProof){.asset=i->asset,.bank=i->bank,.fix_sp=c->sp,.retry_sp=c->sp+8,.retry_pc=0x800b3};return true;
}
static bool doa3_ready_motion_fix_attest(bool(*rd)(void*,uint32_t,void*,unsigned),void*m,const Doa3ReadyMotionProof*i,uint32_t pair,const Doa3ReadyMotionFixContext*c,Doa3ReadyMotionFixProof*p){return loading_ok&&doa3_ready_motion_fix_frame(rd,m,i,pair,c,p);}
typedef struct {const void*domain;Doa3ReadyMotionFixContext actual;Doa3ReadyMotionFixProof frame;}Doa3ReadyMotionFrameReceipt;
static bool doa3_ready_motion_fix_frame_attest(bool(*rd)(void*,uint32_t,void*,unsigned),void*m,const Doa3ReadyMotionProof*i,uint32_t pair,const Doa3ReadyMotionFixContext*c,const void*domain,Doa3ReadyMotionFrameReceipt*r,Doa3ReadyMotionFixProof*p){
 if(!doa3_ready_motion_fix_frame(rd,m,i,pair,c,p))return false;*r=(Doa3ReadyMotionFrameReceipt){domain,*c,*p};return true;
}
static bool doa3_ready_motion_fix_loading(bool(*rd)(void*,uint32_t,void*,unsigned),void*m,const Doa3ReadyMotionProof*i,uint32_t pair,const Doa3ReadyMotionFixContext*c,const void*domain,const Doa3ReadyMotionFrameReceipt*r,Doa3ReadyMotionFixProof*p){
 (void)i;(void)pair;assert(r->domain==domain&&!memcmp(&r->actual,c,sizeof(*c)));uint32_t b;if(!loading_ok||!rd(m,0x4a0474,&b,4))return false;*p=r->frame;return true;
}
static int address_space_write(void*as,uint32_t pa,int attrs,const void*data,unsigned n){
 (void)as;(void)attrs;assert(gpu_held&&self_cpu&&!dsp_watched&&!protected_ahead&&!global_ahead);writes++;
 if(write_fail==writes)return 1;
 /* Real notified callbacks precede the source memmove. Global cancellation
  * must not release the locally held source while this call still uses it. */
 if(cancel_on_write){cancel_on_write=false;unsigned r=releases,b=batch_releases;
  xemu_doa3_ready_motion_cancel();assert(releases==r&&batch_releases==b);
  cpu.env.eip=0x123456;cpu.env.regs[R_ESP]=0x654320;}
 if(n==4){assert(pa==0x4a10c0);memcpy(&copied_count,data,4);}else{assert(pa>=0x6400000&&(uint64_t)pa+n<=0x6600000);memcpy(copied+(pa-0x6400000),data,n);}
 if(n==4&&mutate_count_cpu)cpu.env.eip=0x654321;
 return MEMTX_OK;
}
#include "domain.inc"
#include "commit.inc"

static unsigned retained_calls,native_fix_entries;static bool retained_hit;
static bool parent_file_seen,parent_file_preempt;
static bool parent_ngb_seen;
/* NGB handler transport is adapted; actual dispatcher ordering is executed. */
static void xemu_ngb_ram_apply(CPUState*c,uint64_t pc){(void)c;(void)pc;assert(!parent_ngb_seen&&!parent_file_seen);parent_ngb_seen=true;}
static unsigned parent_start_reads,parent_start_writes,parent_start_plans;
/* Explicit external-file-hook seam: the actual dispatcher must invoke it
 * before ANY ready-motion proof/publication, and its VM exit must preempt
 * every subsequent dispatch stage. Its own callee is tested separately. */
static void doa3_file_entry(CPUState*c,uint64_t pc){
 (void)pc;assert(parent_ngb_seen&&!parent_file_seen&&reads==parent_start_reads&&writes==parent_start_writes&&plans==parent_start_plans);
 parent_file_seen=true;if(parent_file_preempt)cpu_loop_exit_noexc(c);
}
static void doa3_kernel_runtime_entry(CPUState*c,uint64_t pc){(void)c;(void)pc;assert(parent_file_seen);}
static void xemu_doa3_motion_entry(CPUState*c,uint64_t pc){(void)c;(void)pc;assert(parent_file_seen);}
static void doa3_retain_entry(CPUState*c,uint64_t pc){
 assert(parent_file_seen);
 retained_calls++;if(pc==0x7e720&&retained_hit){c->env.eip=0x8007f;c->env.regs[R_ESP]+=4;c->env.regs[R_EAX]=5;cpu_loop_exit_noexc(c);}
}

#include "parent.inc"
static void parent_apply(CPUState*c,uint64_t pc){
 parent_ngb_seen=parent_file_seen=false;parent_start_reads=reads;parent_start_writes=writes;parent_start_plans=plans;
 xemu_xbe_runtime_apply(c,pc);assert(parent_file_seen);
}
static void setup(void){
 raw_ok=true;batch_ready=1;batch_matches=true;submit_result=0;cancel_on_write=mutate_count_cpu=false;
 setup_mot(262,2);cpu.env.eip=0x7e720;cpu.env.regs[R_EBX]=ldl_le_p(input+40);
 nv2a.vram=&ram_region;nv2a.pgraph.renderer=&renderer;nv2a.pgraph.vk_renderer_state=&vk;vk.device=1;nv2a.pfifo.thread_running=1;
 self_cpu=true;lock_busy=false;owner_ok=fix_ok=loading_ok=mot_caller=mot_source=mot_map=read_ok=true;
 source_controls=true;memset(nv2a.pgraph.cpu.ahead,0,sizeof(nv2a.pgraph.cpu.ahead));protected_ahead=global_ahead=dsp_watched=false;write_fail=0;writes=0;copied_count=0;memset(copied,0xa5,sizeof(copied));
 synthetic_hash=ready_motion_commit_hash(payload,doa3_retain_profile(262)->bytes);
}
static void arm(void){
 setup();CPUState saved=cpu;Doa3ReadyMotionBefore b=ready_motion_before(&cpu,0x7e720);
 assert(ready_motion_commit_prepare(&cpu,&b));assert(xemu_doa3_ready_motion_pending());
 assert(loans==releases+1&&!ram_refs&&!gpu_held&&!memcmp(&saved,&cpu,sizeof(cpu))&&!writes);
 cpu.env.eip=0x7e030;cpu.env.regs[R_ESP]+=8;
}
static void arm_chd(void){
 setup();raw_ok=false;unsigned submits=batch_submits;
 Doa3ReadyMotionBefore b=ready_motion_before(&cpu,0x7e720);
 assert(ready_motion_commit_prepare(&cpu,&b)&&batch_submits==submits+1);
 assert(ready_motion_pending.source_kind==READY_MOTION_CHD&&xemu_doa3_ready_motion_pending()&&!writes&&!gpu_held&&!ram_refs);
 cpu.env.eip=0x7e030;cpu.env.regs[R_ESP]+=8;
}
int main(void){
 for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(uint8_t)(i*13+(i>>17));
 memcpy(decoded[0],payload,0x100000);memcpy(decoded[1],payload+0x100000,0x100000);
 arm();unsigned preempt_retained=retained_calls,preempt_releases=releases;
 parent_file_preempt=true;
 if(!setjmp(escaped))parent_apply(&cpu,0x7e030);
 assert(parent_file_seen&&!writes&&retained_calls==preempt_retained&&releases==preempt_releases&&xemu_doa3_ready_motion_pending());
 parent_file_preempt=false;xemu_doa3_ready_motion_cancel();
 arm();CPUState atfix=cpu;unsigned old_retained=retained_calls,old_frames=mot_fix_frame_calls;
 if(!setjmp(escaped))parent_apply(&cpu,0x7e030);
 assert(parent_file_seen);
 assert(retained_calls==old_retained);
 assert(!stops&&!xemu_doa3_ready_motion_pending()&&loans==releases&&!ram_refs&&!gpu_held);
 assert(writes==2&&copied_count==((doa3_retain_profile(262)->bytes+2047u)&~2047u));
 assert(mot_fix_frame_calls==old_frames+1);
 assert(!memcmp(copied,payload,copied_count)&&!memcmp(&atfix,&cpu,sizeof(cpu)));
 for(unsigned n=0;n<6;n++){
  arm();unsigned oldstops=stops;lock_busy=n==0;generation+=n==1;mot_source=n!=2;dsp_watched=n==3;protected_ahead=n==4;if(protected_ahead)memset(nv2a.pgraph.cpu.ahead,255,sizeof(nv2a.pgraph.cpu.ahead));loading_ok=n!=5;
  if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
  assert(stops==oldstops&&!writes&&loans==releases&&!gpu_held&&!ram_refs);
  assert(ready_motion_pending.state==READY_MOTION_RETRY&&cpu.env.eip==0x800b3&&cpu.env.regs[R_ESP]==0x100010);
  lock_busy=false;dsp_watched=protected_ahead=false;mot_source=loading_ok=true;
  cpu.env.eip=0x7e720;cpu.env.regs[R_ESP]=0x100000;
  bool skip=ready_motion_commit_pre(&cpu,0x7e720);assert(skip&&!xemu_doa3_ready_motion_pending());
  Doa3ReadyMotionBefore b=ready_motion_before(&cpu,0x7e720);ready_motion_commit_after(&cpu,0x7e720,&b,skip);
  assert(!xemu_doa3_ready_motion_pending());
 }
 arm();owner_ok=false;mot_source=false;unsigned old=stops;
 if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
 assert(stops==old+1&&!writes&&loans==releases&&!xemu_doa3_ready_motion_pending());
 arm();lock_busy=true;cancel_on_read=true;old=stops;
 if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
 assert(cancelled==1&&stops==old&&cpu.env.eip==0x123456&&cpu.env.regs[R_ESP]==0x654320&&loans==releases&&!writes);
 arm();lock_busy=true;cancel_on_read=cancel_preserve_cpu=true;old=stops;
 if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
 assert(stops==old&&!writes&&!xemu_doa3_ready_motion_pending()&&loans==releases);cancel_preserve_cpu=false;
 for(unsigned n=1;n<=2;n++){arm();write_fail=n;old=stops;if(!setjmp(escaped))ready_motion_commit_fix(&cpu);assert(stops==old+1&&loans==releases&&!xemu_doa3_ready_motion_pending());}
 setup();self_cpu=false;unsigned before=physical_calls;Doa3ReadyMotionBefore b=ready_motion_before(&cpu,0x7e720);
 assert(!ready_motion_commit_prepare(&cpu,&b)&&physical_calls==before&&!xemu_doa3_ready_motion_pending());
 setup();mot_pending=true;b=ready_motion_before(&cpu,0x7e720);assert(!ready_motion_commit_prepare(&cpu,&b));mot_pending=false;
 setup();retained_hit=true;unsigned oldloans=loans;
 if(!setjmp(escaped))parent_apply(&cpu,0x7e720);
 assert(parent_file_seen);
 assert(!xemu_doa3_ready_motion_pending()&&loans==oldloans&&cpu.env.eip==0x8007f&&cpu.env.regs[R_EAX]==5);retained_hit=false;
 setup();Doa3ReadyDomainMemory guarded;assert(ready_domain_memory_init(&guarded,&cpu,++ready_motion_commit_epoch));
 unsigned calls=physical_calls;uint32_t word;
 dsp_watched=true;assert(!ready_domain_backend_read(&guarded,0xf000,&word,4)&&physical_calls==calls);dsp_watched=false;
 protected_ahead=true;memset(nv2a.pgraph.cpu.ahead,255,sizeof(nv2a.pgraph.cpu.ahead));assert(!ready_domain_backend_read(&guarded,0xf000,&word,4)&&physical_calls==calls);protected_ahead=false;memset(nv2a.pgraph.cpu.ahead,0,sizeof(nv2a.pgraph.cpu.ahead));
 self_cpu=false;assert(!ready_domain_backend_read(&guarded,0xf000,&word,4)&&physical_calls==calls);self_cpu=true;
 ready_domain_memory_close(&guarded);
 assert(!writes&&!queues&&!ram_refs&&!gpu_held&&loans==releases);
 arm_chd();unsigned br=batch_releases;
 /* Sector padding is copied but is not part of original logical-file FNV. */
 unsigned logical=doa3_retain_profile(262)->bytes,rounded=(logical+2047u)&~2047u;
 memset(decoded[1]+(logical-0x100000),0xe3,rounded-logical);
 assert(ready_motion_commit_fix(&cpu));
 assert(writes==3&&copied_count==rounded&&batch_releases==br+1&&!xemu_doa3_ready_motion_pending());
 assert(!memcmp(copied,decoded[0],0x100000)&&!memcmp(copied+0x100000,decoded[1],rounded-0x100000));
 for(unsigned n=0;n<5;n++){
  arm_chd();br=batch_releases;old=stops;
  if(n<2)batch_ready=n?-5:0;else if(n==2)batch_matches=false;else if(n==3)decoded[1][17]^=1;else mot_source=false;
  if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
  assert(stops==old&&!writes&&batch_releases==br+1&&ready_motion_pending.state==READY_MOTION_RETRY&&cpu.env.eip==0x800b3);
  if(n==3)decoded[1][17]^=1;
  xemu_doa3_ready_motion_cancel();
 }
 for(unsigned kind=0;kind<2;kind++){
  if(kind)arm_chd();else arm();cancel_on_write=true;br=batch_releases;old=stops;
  if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
  assert(stops==old&&writes==1&&!copied_count&&!xemu_doa3_ready_motion_pending()&&cpu.env.eip==0x123456&&cpu.env.regs[R_ESP]==0x654320);
  assert(!gpu_held&&!ram_refs&&batch_releases==br+kind);
 }
 assert(batch_submits==batch_releases&&loans==releases);
 arm_chd();mutate_count_cpu=true;
 if(!setjmp(escaped)){ready_motion_commit_fix(&cpu);assert(false);}
 assert(cpu.env.eip==0x654321&&batch_submits==batch_releases);xemu_doa3_ready_motion_cancel();
 arm_chd();cancel_on_read=true;old=stops;
 if(!setjmp(escaped))ready_motion_commit_fix(&cpu);
 assert(stops==old&&!writes&&!xemu_doa3_ready_motion_pending()&&batch_submits==batch_releases);
 puts("Actual RAW/CHD adapter: publication, separate spans/logical FNV, pending/error/source retry, cancellation between writes, ownership and retained priority PASS");
}
