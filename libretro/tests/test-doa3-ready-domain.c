/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "xemu-doa3-ready-memory.h"
#define HF_CPL_MASK 3
#define HF_CS32_MASK 4
#define R_CS 0
#define X86_CPU(c) (c)
#define MACHINE(c) (c)
#define PGRAPH_CPU_PAGES 32768
#define PGRAPH_CPU_PAGE_BITS 12
#define PGRAPH_CPU_WORD_BITS 32
#define PGRAPH_RENDERER_SWITCH_PHASE_IDLE 0
#define CONFIG_DISPLAY_RENDERER_VULKAN 2
#define retro_atomic_thread_fence_acquire() ((void)0)
#define retro_atomic_load_relaxed_int(p) (*(p))
#define retro_atomic_load_acquire_int(p) (*(p))
typedef struct {uint32_t cr[5],eflags,hflags;struct{uint32_t base;}segs[1];}CPUX86State;
typedef struct {CPUX86State env;}CPUState;
typedef struct {uint64_t ram_size;}Machine;
typedef struct {bool held;}QemuMutex;
typedef struct MemoryRegion{unsigned refs;bool isram,rom,device;uint8_t*host;}MemoryRegion;
typedef struct{MemoryRegion*mr;uint64_t size,offset_within_region;bool readonly;}MemoryRegionSection;
typedef struct{void*device;}VkFixture;
typedef struct{struct{int ahead[1024];}cpu;int renderer_switch_phase;VkFixture*vk_renderer_state;}PGRAPHState;
typedef struct{unsigned type;}PGRAPHRenderer;
typedef struct{struct{QemuMutex lock;unsigned unlocked_work;int thread_running,park_requests;}pfifo;int exiting;MemoryRegion*vram;PGRAPHState pgraph;}NV2AState;
static Machine machine={0x8000000};static MemoryRegion mainram,other;static CPUState cpu,*current_cpu=&cpu;static NV2AState d,*g_nv2a=&d;static PGRAPHRenderer renderer={2};static bool bql=true,self=true,lockbusy,readonly,wrongmr,hostalias;static uint32_t denied=UINT32_MAX,dsp=UINT32_MAX;static unsigned reads,released;
static Machine*qdev_get_machine(void){return &machine;}static void*get_system_memory(void){return NULL;}
static bool bql_locked(void){return bql;}static bool qemu_cpu_is_self(CPUState*c){return c==&cpu&&self;}
static uint64_t int128_get64(uint64_t x){return x;}
static MemoryRegionSection memory_region_find(void*o,uint32_t a,unsigned n){(void)o;MemoryRegion*m=wrongmr?&other:&mainram;m->refs++;return(MemoryRegionSection){m,(a<=denied&&(uint64_t)a+n>denied)?0:n,a+(hostalias?4096:0),readonly};}
static void memory_region_unref(MemoryRegion*m){assert(m&&m->refs);m->refs--;}
static bool memory_region_is_ram(MemoryRegion*m){return m->isram;}static bool memory_region_is_rom(MemoryRegion*m){return m->rom;}static bool memory_region_is_ram_device(MemoryRegion*m){return m->device;}static void*memory_region_get_ram_ptr(MemoryRegion*m){return m->host;}
static void lr_disk_release_read_view(void*o){assert(o==(void*)1);released++;}
static bool physical_read(uint32_t a,void*out,unsigned n){assert((uint64_t)a+n<=0x8000000);reads++;memcpy(out,mainram.host+a,n);return true;}
static int qemu_mutex_trylock(QemuMutex*m){if(lockbusy||m->held)return 1;m->held=true;return 0;}static void qemu_mutex_unlock(QemuMutex*m){assert(m->held);m->held=false;}
static const PGRAPHRenderer*pgraph_renderer(PGRAPHState*p){assert(p==&d.pgraph);return &renderer;}
static bool lr_dsp_ownership_match(MemoryRegion*m,uint32_t a,unsigned n){assert(m==&mainram);return a<=dsp&&(uint64_t)a+n>dsp;}
#include "memory-runtime.inc"
#include "domain.inc"
static void reset(void){assert(!mainram.refs&&!other.refs&&!d.pfifo.lock.held);memset(&d,0,sizeof(d));d.vram=&mainram;d.pfifo.thread_running=1;static VkFixture vk;vk.device=(void*)1;d.pgraph.vk_renderer_state=&vk;renderer.type=2;bql=self=true;lockbusy=readonly=wrongmr=hostalias=false;denied=dsp=UINT32_MAX;mainram.isram=true;mainram.rom=mainram.device=false;cpu.env=(CPUX86State){.cr={0x80010031,0,0,0xf000,0x10},.hflags=4};}
int main(void){mainram.host=calloc(1,0x8000000);assert(mainram.host);other=mainram;other.refs=0;reset();Doa3ReadyDomainMemory c={0};uint8_t out[4];Doa3ReadyMapPlan p={0};
 assert(ready_domain_memory_init(&c,&cpu,1)&&d.pfifo.lock.held&&mainram.refs==1);assert(ready_memory_physical(&c.memory,0x200000,out,4));p.count=1;p.segments[0].physical=0x400000;p.segments[0].bytes=8192;p.size_store.physical=0x4a10c0;p.size_store.bytes=4;assert(ready_domain_plan_clear(&c,&p));ready_domain_memory_close(&c);assert(!d.pfifo.lock.held&&!mainram.refs);
 for(unsigned k=0;k<12;k++){reset();switch(k){case 0:lockbusy=true;break;case 1:d.pfifo.unlocked_work=1;break;case 2:d.exiting=1;break;case 3:d.pfifo.thread_running=0;break;case 4:d.pfifo.park_requests=1;break;case 5:d.pgraph.renderer_switch_phase=1;break;case 6:renderer.type=1;break;case 7:d.pgraph.vk_renderer_state=NULL;break;case 8:d.pgraph.vk_renderer_state->device=NULL;break;case 9:d.vram=&other;break;case 10:bql=false;break;case 11:self=false;break;}assert(!ready_domain_memory_init(&c,&cpu,2)&&!d.pfifo.lock.held&&!mainram.refs);}
 reset();assert(ready_domain_memory_init(&c,&cpu,3));unsigned old=reads;dsp=0x200000;assert(!ready_memory_physical(&c.memory,0x200000,out,4)&&reads==old);ready_domain_memory_close(&c);
 reset();assert(ready_domain_memory_init(&c,&cpu,4));old=reads;d.pgraph.cpu.ahead[0x200000/4096/32]=1<<(0x200000/4096%32);assert(!ready_memory_physical(&c.memory,0x200000,out,4)&&reads==old);ready_domain_memory_close(&c);
 reset();assert(ready_domain_memory_init(&c,&cpu,5));assert(ready_memory_physical(&c.memory,0x200000,out,4));d.pgraph.cpu.ahead[0x400000/4096/32]=1<<(0x400000/4096%32);assert(!ready_domain_plan_clear(&c,&p));d.pgraph.cpu.ahead[0x400000/4096/32]=0;dsp=0x4a10c0;assert(!ready_domain_plan_clear(&c,&p));dsp=0x200000;assert(!ready_domain_plan_clear(&c,&p));ready_domain_memory_close(&c);
 for(unsigned k=0;k<5;k++){reset();switch(k){case 0:mainram.rom=true;break;case 1:mainram.device=true;break;case 2:mainram.isram=false;break;case 3:hostalias=true;break;case 4:denied=0;break;}assert(!ready_memory_init(&c.memory,&cpu,6)&&!mainram.refs&&!other.refs);}
 reset();assert(ready_memory_init(&c.memory,&cpu,7));uintptr_t host;readonly=true;assert(!ready_memory_ram(&c.memory,0x200000,4,true,&host));readonly=false;hostalias=true;assert(!ready_memory_ram(&c.memory,0x200000,4,false,&host));hostalias=false;wrongmr=true;assert(!ready_memory_ram(&c.memory,0x200000,4,false,&host));wrongmr=false;c.memory.loan.owner=(void*)1;ready_memory_close(&c.memory);assert(released==1&&!mainram.refs);
 reset();assert(ready_domain_memory_init(&c,&cpu,8));self=false;old=reads;assert(!ready_memory_physical(&c.memory,0x200000,out,4)&&reads==old);ready_domain_memory_close(&c);reset();
 Doa3ReadyMemory m;assert(ready_memory_init(&m,&cpu,9));memset(mainram.host+0xf000,0,4096);mainram.host[0xf000]=0x83;assert(ready_memory_read(&m,0x20000,out,4));ready_memory_close(&m);
 free(mainram.host);puts("Actual canonical RAM/domain transport: lifecycle, no-wait pre-read refusal, source-loan cleanup and writable aliases PASS");return 0;}
