/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "xemu-doa3-fps.h"
#include "xemu-doa3-hair.h"
#include "xemu-doa3-reticle.h"
#include "xemu-doa3-crowd.h"
#include "xemu-doa3-wind.h"
#include "xemu-doa3-wind-scene.h"
#include "xemu-doa3-wind-wisps.h"
#include "xemu-doa3-snow.h"
#include "xemu-doa3-snowfall.h"
#include "xemu-doa3-blizzard.h"
#include "xemu-doa3-checkpoint.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define LR_DSP_EXTERNAL_GUARD ((void)0)
#define MEMTXATTRS_UNSPECIFIED 0
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~(uint64_t)4095)
#define R_ESP 4
#define R_CS 1
#define R_FS 4
#define HF_CPL_MASK 3
static uint8_t memory[0xd00000];
typedef uint64_t hwaddr;
typedef struct MemoryRegion { uint32_t base,size; uint8_t *data; } MemoryRegion;
static uint8_t fs_data[64],tls_data[64],context_data[64],thread_data[64],stack_data[64];
static MemoryRegion regions[]={
 {0,sizeof(memory),memory},{0x80001000,sizeof(fs_data),fs_data},
 {0xd1000fc0,sizeof(tls_data),tls_data},{0xd1001000,sizeof(context_data),context_data},
 {0xd2000000,sizeof(thread_data),thread_data},{0xd1000800,sizeof(stack_data),stack_data}
};
static MemoryRegion absent;
static int address_space_memory;
static unsigned reads,source_calls,syncs;
static uint32_t failed_read=UINT32_MAX;
static bool device,short_map,source_ok=true,full_sources,bql=true,cpu_present=true;
typedef struct FakeEnv { uint32_t eip,regs[8],cr[5],hflags;
 struct {uint32_t base,limit;}segs[6]; } CPUX86State;
typedef struct CPUState { CPUX86State env; } CPUState;
static CPUState cpu;
static CPUState *qemu_get_cpu(unsigned n){assert(n==0);return cpu_present?&cpu:NULL;}
static CPUX86State *cpu_env(CPUState*c){return &c->env;}
static bool bql_locked(void){return bql;}
static void cpu_synchronize_state(CPUState*c){assert(c==&cpu);syncs++;}
static int virt_to_phys(uint32_t a,hwaddr*p){reads++;if(a==failed_read)return 1;*p=a;return 0;}
static MemoryRegion *address_space_translate(int*s,hwaddr a,hwaddr*off,hwaddr*length,bool write,int attrs)
{
 assert(!write);(void)s;(void)attrs;
 for(unsigned i=0;i<ARRAY_SIZE(regions);i++)if(a>=regions[i].base&&a-regions[i].base<regions[i].size){
  *off=a-regions[i].base;if(*length>regions[i].size-*off)*length=regions[i].size-*off;
  if(short_map)*length=0;
  return &regions[i];
 }
 return &absent;
}
static bool memory_region_is_ram(MemoryRegion*r){return r!=&absent&&!device;}
static bool memory_region_is_ram_device(MemoryRegion*r){(void)r;return device;}
static uint8_t *memory_region_get_ram_ptr(MemoryRegion*r){return r->data;}
static void lr_dsp_ownership_callback(void*p,MemoryRegion*r,hwaddr off,hwaddr size,bool write){assert(!write);(void)p;(void)r;(void)off;(void)size;}
/* GLOBALS */
static bool fixture_checkpoint_sources(void);
/* PRODUCTION */
static bool fixture_checkpoint_sources(void){source_calls++;return source_ok&&(!full_sources||doa3_checkpoint_sources());}
static void put(uint32_t a,uint32_t v)
{
 for(unsigned i=0;i<ARRAY_SIZE(regions);i++)if(a>=regions[i].base&&a-regions[i].base<=regions[i].size-4){
  unsigned n=a-regions[i].base;for(unsigned b=0;b<4;b++)regions[i].data[n+b]=v>>(8*b);return;
 }
 assert(!"fixture pointer");
}
static void setup_context(void)
{
 memset(&cpu,0,sizeof(cpu));cpu.env.eip=DOA3_CHECKPOINT_PC;cpu.env.regs[R_ESP]=0xd1000800;
 cpu.env.cr[0]=0x80010031;cpu.env.cr[3]=0xf000;cpu.env.cr[4]=0x610;
 cpu.env.segs[R_CS].limit=0xbfffffff;cpu.env.segs[R_FS].base=0x80001000;cpu.env.segs[R_FS].limit=0x27cfff;
 put(0x10000,0x48454258);put(0x10118,0x10178);put(0x10180,0x54430001);
 const uint8_t seam[]={0xe8,0xb5,0x37,0x0b,0x00,0xeb,0x93};memcpy(memory+DOA3_CHECKPOINT_PC,seam,7);
 put(0xd1000800,0xa074a);put(0xd1000804,0x165192);
 put(0x5e5c4c,UINT32_MAX);put(0x5e5c50,1);put(0x5e5c48,0xd1001008);
 put(0x80001004,0xd1001000);put(0xb228c8,(uint32_t)-9);put(0xd1000fdc,0xd1001000);
 put(0xd1001004,0xd1001008);put(0x80001028,0xd2000000);put(0xd200001c,0xd1002000);
 put(0xd1001008,0);put(0xd100100c,0xd1002000);
 device=short_map=false;failed_read=UINT32_MAX;bql=cpu_present=source_ok=true;
}
static void initialize(void)
{
 memset(memory,0,sizeof(memory));memset(fs_data,0,sizeof(fs_data));memset(tls_data,0,sizeof(tls_data));
 memset(context_data,0,sizeof(context_data));memset(thread_data,0,sizeof(thread_data));memset(stack_data,0,sizeof(stack_data));
 setup_context();full_sources=false;reads=source_calls=syncs=0;xemu_doa3_fps_invalidate();
}
static void private_xbe(const char*path)
{
 initialize();FILE*f=fopen(path,"rb");assert(f&&!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0&&!fseek(f,0,SEEK_SET));
 uint8_t*x=malloc(n);assert(x&&fread(x,1,n,f)==(size_t)n);fclose(f);
 unsigned headers=doa3_fps_u32(x+0x108);assert(headers<(unsigned)n);memcpy(memory+0x10000,x,headers);
 unsigned base=doa3_fps_u32(x+0x104),table=doa3_fps_u32(x+0x120)-base,count=doa3_fps_u32(x+0x11c);
 for(unsigned i=0;i<count;i++){const uint8_t*s=x+table+i*56;unsigned va=doa3_fps_u32(s+4),raw=doa3_fps_u32(s+12),size=doa3_fps_u32(s+16);assert(va+size<=sizeof(memory)&&raw+size<=(unsigned)n);memcpy(memory+va,x+raw,size);}free(x);
 setup_context();full_sources=true;assert(xemu_doa3_checkpoint_valid());
 struct Span{uint32_t a,n;};static const struct Span spans[]={
#define DOA3_CHECKPOINT_CODE(a,n,h) {a,n},
#include "xemu-doa3-checkpoint-code.inc"
#undef DOA3_CHECKPOINT_CODE
 };
 unsigned mutations=0;
 for(unsigned i=0;i<ARRAY_SIZE(spans);i++)for(unsigned side=0;side<2;side++){
  uint32_t a=spans[i].a+(side?spans[i].n-1:0);memory[a]^=1;xemu_doa3_fps_invalidate();
  assert(!xemu_doa3_checkpoint_valid());memory[a]^=1;mutations++;
 }
 /* Known owned instruction forms must canonicalize without hiding unknown bytes. */
 for(unsigned i=0;i<ARRAY_SIZE(doa3_camera_operands);i++)put(doa3_camera_operands[i].address,DOA3_CAMERA_HALF);
 for(unsigned i=0;i<2;i++)memory[doa3_camera_endpoints[i].address]=0xeb;
 for(unsigned i=0;i<ARRAY_SIZE(doa3_follow_helpers);i++)memcpy(memory+doa3_follow_helpers[i].address,doa3_follow_helpers[i].bytes,15);
 for(unsigned i=0;i<ARRAY_SIZE(doa3_follow_callers);i++)put(doa3_follow_callers[i].address,doa3_follow_callers[i].patched);
 for(unsigned i=0;i<ARRAY_SIZE(doa3_blend_helpers);i++)memcpy(memory+doa3_blend_helpers[i].address,doa3_blend_helpers[i].bytes,15);
 memcpy(memory+0x8c65e,doa3_select_branch[1],2);memcpy(memory+0x8c6a4,doa3_blend_caller[1],6);
 for(unsigned i=0;i<ARRAY_SIZE(doa3_hair_helpers);i++)memcpy(memory+doa3_hair_helpers[i].address,doa3_hair_helpers[i].bytes,doa3_hair_helpers[i].size);
 memcpy(memory+0x42595,doa3_hair_caller[1],6);xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid());
 /* Installing a retained vector-period CALL must not invalidate the next
  * completed-frame checkpoint and silently strand the frontend at native FPS. */
 Doa3CameraPeriodPlan period;
 assert(doa3_camera_period_plan(doa3_checkpoint_read,NULL,120,&period));
 for(unsigned i=0;i<period.count;i++)memcpy(memory+period.writes[i].address,period.writes[i].bytes,period.writes[i].size);
 xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid());
 const uint8_t period_native[]={0x8b,0x8b,0x84,0,0,0};
 memcpy(memory+0x34a90,period_native,6);
 const uint8_t dispatch_native[]={0xff,0x14,0x8d,0xb0,0x8c,0x2e,0};
 memcpy(memory+0x34a9e,dispatch_native,7);
 xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid());
 doa3_camera_period_call(memory+0x34a90);doa3_camera_period_dispatch_call(memory+0x34a9e);
 memory[doa3_camera_period_helpers[0].address]^=1;
 xemu_doa3_fps_invalidate();assert(!xemu_doa3_checkpoint_valid());
 memory[doa3_camera_period_helpers[0].address]^=1;
 xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid());
 /* A new owner must remain an accepted checkpoint after its first adoption.
  * Otherwise exit/OFF probes keep requesting a checkpoint which always refuses. */
 memory[0x480b70]=1;put(0x4a0474,0);put(0x3c7ed8,0);
 memory[DOA3_MODE4_BASE+0xaf4]=1;memory[DOA3_MODE4_BASE+0xaf7]=4;
 memory[DOA3_MODE4_BASE+0xafa]=0;memory[DOA3_MODE4_BASE+0xb02]=0;
 memory[DOA3_MODE4_BASE+0x806]=memory[DOA3_MODE4_BASE+0x807]=0;
 put(DOA3_MODE4_BASE+0x73c,0x24f6e4);put(DOA3_MODE4_BASE+0x7fc,60);put(DOA3_MODE4_BASE+0x800,18);
 Doa3Mode4Plan mode4;assert(doa3_mode4_plan(doa3_checkpoint_read,NULL,120,&mode4));
 for(unsigned i=0;i<mode4.count;i++)memcpy(memory+mode4.writes[i].address,mode4.writes[i].bytes,mode4.writes[i].size);
 xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid());
 for(unsigned i=0;i<3;i++) {
  memcpy(memory+doa3_mode4_callers[i].address,doa3_mode4_callers[i].bytes[0],6);
  xemu_doa3_fps_invalidate();assert(!xemu_doa3_checkpoint_valid());
  memcpy(memory+doa3_mode4_callers[i].address,doa3_mode4_callers[i].bytes[1],6);
 }
 memory[doa3_mode4_helpers[0].address]^=1;xemu_doa3_fps_invalidate();assert(!xemu_doa3_checkpoint_valid());memory[doa3_mode4_helpers[0].address]^=1;
 memory[DOA3_MODE4_BASE+0xaf7]=1;assert(doa3_mode4_plan(doa3_checkpoint_read,NULL,0,&mode4));
 for(unsigned i=0;i<mode4.count;i++)memcpy(memory+mode4.writes[i].address,mode4.writes[i].bytes,mode4.writes[i].size);
 xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid());
 printf("Checkpoint mode4 installed/high and retained/native epochs PASS; mixed CALL/helper controls rejected\n");
 printf("Checkpoint private USA completed-writer guards:%u mutations plus native/owned canonical forms PASS\n",mutations);
}
int main(int argc,char**argv)
{
 initialize();CPUX86State before=cpu.env;assert(xemu_doa3_checkpoint_valid());assert(!memcmp(&before,&cpu.env,sizeof(before))&&source_calls==1);
 assert(xemu_doa3_checkpoint_valid()&&source_calls==1);xemu_doa3_fps_invalidate();assert(xemu_doa3_checkpoint_valid()&&source_calls==2);
 const uint32_t pcs[]={0xa0735,0xa0737,0x1b5850,0xf6621,0xda9f9,0x12b40,0x8c65f};
 for(unsigned i=0;i<ARRAY_SIZE(pcs);i++){initialize();cpu.env.eip=pcs[i];assert(!xemu_doa3_checkpoint_valid()&&!reads&&!source_calls);}
 initialize();cpu.env.cr[3]=0x1000;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.cr[4]|=0x20;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.cr[0]&=~0x80000000u;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.segs[R_CS].base=1;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.hflags=1;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.segs[R_FS].limit=0x20;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.segs[R_FS].base=UINT32_MAX-4;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 initialize();cpu.env.regs[R_ESP]=UINT32_MAX-3;assert(!xemu_doa3_checkpoint_valid()&&!reads);
 static const struct{uint32_t a,v;}bad[]={
  {0x10000,0},{0x10118,0},{0x10180,0},{0xd1000800,0x9e756},{0xd1000804,0},
  {0x5e5c4c,1},{0x5e5c50,2},{0x5e5c48,0xd1001009},{0x80001004,0},
  {0xb228c8,0x7fffffff},{0xd1000fdc,UINT32_MAX},{0xd1001004,0xd1002000},
  {0x80001028,0},{0xd200001c,0xd1001000},{0xd100100c,0xd1003000},{0xd1001008,1}
 };
 for(unsigned i=0;i<ARRAY_SIZE(bad);i++){initialize();put(bad[i].a,bad[i].v);assert(!xemu_doa3_checkpoint_valid()&&!source_calls);}
 static const uint32_t failures[]={DOA3_CHECKPOINT_PC,0x10000,0x10118,0x10180,0xd1000800,0xd1000804,
  0x5e5c4c,0x5e5c50,0x5e5c48,0x80001004,0xb228c8,0xd1000fdc,0xd1001004,0x80001028,
  0xd200001c,0xd100100c,0xd1001008};
 for(unsigned i=0;i<ARRAY_SIZE(failures);i++){initialize();failed_read=failures[i];assert(!xemu_doa3_checkpoint_valid()&&!source_calls);}
 initialize();device=true;assert(!xemu_doa3_checkpoint_valid());
 initialize();short_map=true;assert(!xemu_doa3_checkpoint_valid());
 initialize();bql=false;assert(!xemu_doa3_checkpoint_valid()&&!reads&&!syncs);
 initialize();cpu_present=false;assert(!xemu_doa3_checkpoint_valid()&&!reads&&!syncs);
 initialize();source_ok=false;assert(!xemu_doa3_checkpoint_valid()&&source_calls==1);
 source_ok=true;assert(xemu_doa3_checkpoint_valid()&&source_calls==2);
 memory[DOA3_CHECKPOINT_PC]^=1;assert(!xemu_doa3_checkpoint_valid()&&source_calls==2);
 memory[DOA3_CHECKPOINT_PC]^=1;assert(xemu_doa3_checkpoint_valid()&&source_calls==2);
 xemu_doa3_fps_invalidate();source_ok=false;assert(!xemu_doa3_checkpoint_valid()&&source_calls==3);
 initialize();uint8_t bytes[48];assert(!doa3_read_ram(NULL,0x1cff0,bytes,48));
 assert(doa3_checkpoint_read(NULL,0x1cff0,bytes,48));
 unsigned count=reads;assert(!doa3_checkpoint_read(NULL,UINT32_MAX-3,bytes,8)&&reads==count);
 if(argc==2)private_xbe(argv[1]);
 puts("Checkpoint actual read-only wrapper,PC/root/caller/TLS/fiber/identity/cache/read faults and page-splitting PASS");
 return 0;
}
