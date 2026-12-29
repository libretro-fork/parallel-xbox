/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define ROUND_UP(x,a) (((x)+(a)-1)&~((uint64_t)(a)-1))
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define NV2A_VERTEXSHADER_ATTRIBUTES 16
#define NV2A_PROF_GEOM_BUFFER_UPDATE_1 0
#define DIRTY_MEMORY_NV2A 0
#define VK_FINISH_REASON_NEED_BUFFER_SPACE 0
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define RAMSIZE 131072u
#define ARENASIZE 65536u
typedef uint64_t hwaddr,VkDeviceSize;
#define VERTEX_COW_SHARED 0x8000u
/* TYPES */
typedef struct {uint8_t *mapped;VkDeviceSize buffer_offset,buffer_size;} StorageBuffer;
typedef struct {hwaddr addr,size;} Span;
typedef struct {
 StorageBuffer vertex_arena[2];bool vertex_arena_coherent[2],vertex_arena_used;unsigned vertex_arena_pending,vertex_arena_cur;uint32_t vertex_arena_reader[2];VkDeviceSize vertex_arena_dirty_start[2];
 Span vertex_attr_span[16];int vertex_attribute_to_description_location[16];hwaddr vertex_attribute_offsets[16];
 VertexCowCacheEntry vertex_cow_cache[512];uint16_t vertex_cow_page[4096];unsigned vertex_cow_recent[4],vertex_cow_tail[2],vertex_cow_cache_rr;uint32_t vertex_arena_epoch[2],submit_count,settled_submit;unsigned slot;
 struct{struct{uint64_t nonCoherentAtomSize;} limits;} device_props;
 uint64_t vertex_stale_bitmap[1];
 struct{uint32_t serial;} ahead;
} PGRAPHVkState;
typedef struct{PGRAPHVkState *vk_renderer_state;} PGRAPHState;
typedef struct{PGRAPHState pgraph;uint8_t *vram_ptr;void *vram;} NV2AState;
static bool vertex_ahead_can_use(NV2AState *,const VertexCowCacheEntry *,size_t,size_t);
static bool vertex_ahead_copied(NV2AState *,hwaddr,VkDeviceSize,VkDeviceSize,unsigned);
static bool late_dirty;static PGRAPHVkState r;static NV2AState d={{&r},NULL,&late_dirty};static uint8_t ram[RAMSIZE],arena[2][ARENASIZE],mirror[RAMSIZE];
static struct {const uint8_t *data;size_t size;uint8_t expected[ARENASIZE];} readers[32];static unsigned nreaders;
static unsigned copies,finishes,settles,downloads;static size_t copied;static bool rotate_download,writeback_download,cpu_write_download;
static uint32_t seed=0x1f09a28b;
static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static bool vertex_ahead_can_use(NV2AState *s,const VertexCowCacheEntry *e,size_t a,size_t b){(void)s;(void)e;(void)a;(void)b;return true;}
static bool vertex_ahead_copied(NV2AState *s,hwaddr a,VkDeviceSize n,VkDeviceSize o,unsigned slot){(void)s;(void)a;(void)n;(void)o;(void)slot;return false;}
static void check_readers(void){for(unsigned i=0;i<nreaders;i++)assert(!memcmp(readers[i].data,readers[i].expected,readers[i].size));}
static void pgraph_vk_vertex_cow_cache_invalidate(PGRAPHVkState *,hwaddr,VkDeviceSize);
static void pgraph_vk_download_surfaces_in_range_if_dirty(PGRAPHState *pg,hwaddr lo,VkDeviceSize size){
 assert(pg==&d.pgraph&&lo+size<=RAMSIZE);downloads++;
 if(rotate_download){r.slot^=1;rotate_download=false;}
 if(cpu_write_download){ram[lo]^=0x73;late_dirty=true;cpu_write_download=false;}
 if(writeback_download){ram[lo]^=0xa7;pgraph_vk_vertex_cow_cache_invalidate(&r,lo,1);writeback_download=false;}
}
static bool pgraph_vk_vertex_range_dirty(NV2AState *s,hwaddr addr,hwaddr size,bool again){assert(s==&d&&again&&addr+size<=RAMSIZE&&size);bool found=late_dirty;late_dirty=false;return found;}
static void pgraph_vk_finish(PGRAPHState *pg,int reason){assert(pg==&d.pgraph&&reason==0);check_readers();finishes++;r.vertex_arena_used=false;}
static void pgraph_vk_settle_all_slots(PGRAPHState *pg){assert(pg==&d.pgraph);check_readers();nreaders=0;settles++;}
static void pgraph_vk_update_vertex_ram_buffer(PGRAPHState *pg,hwaddr addr,void *data,VkDeviceSize size){assert(pg==&d.pgraph&&data==ram+addr&&addr+size<=RAMSIZE);memcpy(mirror+addr,data,size);}
static void bitmap_set(uint64_t *bits,size_t start,size_t count){assert(start+count<=RAMSIZE/4096);for(size_t i=start;i<start+count;i++)*bits|=UINT64_C(1)<<i;}
static void nv2a_profile_inc_counter(unsigned n){assert(n==0);}
static unsigned polls;static uint32_t poll_to;static void poll_completed_draw_submissions(PGRAPHVkState *s){assert(s==&r);polls++;if((int32_t)(poll_to-s->settled_submit)>0)s->settled_submit=poll_to;}
static void *counted_copy(void *out,const void *in,size_t len){copies++;copied+=len;return memcpy(out,in,len);}
#define memcpy counted_copy
/* PRODUCTION */
#undef memcpy
static void reset(void){
 check_readers();nreaders=0;memset(&r,0,sizeof(r));memset(arena,0xcd,sizeof(arena));memset(mirror,0xcc,sizeof(mirror));
 r.device_props.limits.nonCoherentAtomSize=256;for(unsigned s=0;s<2;s++){r.vertex_arena[s]=(StorageBuffer){arena[s],0,ARENASIZE};r.vertex_arena_coherent[s]=true;r.vertex_arena_dirty_start[s]=UINT64_MAX;}
 for(unsigned a=0;a<16;a++)r.vertex_attribute_to_description_location[a]=-1;
 for(size_t i=0;i<RAMSIZE;i++)ram[i]=(uint8_t)rnd();
 poll_to=0;d.vram_ptr=ram;copies=copied=finishes=settles=downloads=0;rotate_download=writeback_download=cpu_write_download=late_dirty=false;
}
static VertexCowDispatch snapshot(hwaddr addr,VkDeviceSize size,hwaddr lo,bool dirty){
 r.vertex_attr_span[0]=(Span){addr,size};r.vertex_attribute_to_description_location[0]=0;r.vertex_attribute_offsets[0]=lo;
 VertexCowDispatch out={0};vertex_cow_snapshot(&d.pgraph,addr,size,dirty,&out);check_readers();
 if(out.cow){const uint8_t *p=r.vertex_arena[out.slot].mapped+out.arena_offset;assert(out.lo<=addr&&addr+size-out.lo<=ARENASIZE);/* the array's begin is in the arena too */assert(out.arena_offset+addr-out.lo>=addr-lo);assert(!memcmp(p+(addr-out.lo),ram+addr,size));}
 else assert(!memcmp(mirror+addr,ram+addr,size));
 return out;
}
static void hold(VertexCowDispatch out,hwaddr end){
 if(!out.cow)return;
 assert(nreaders<ARRAY_SIZE(readers));size_t size=end-out.lo;readers[nreaders].data=r.vertex_arena[out.slot].mapped+out.arena_offset;readers[nreaders].size=size;memcpy(readers[nreaders].expected,readers[nreaders].data,size);nreaders++;r.vertex_arena_pending=0;r.vertex_arena_used=true;r.vertex_arena_reader[out.slot]=r.submit_count+1;
}
int main(void){
 reset();r.vertex_arena_coherent[0]=false;VertexCowDispatch a=snapshot(4096,4096,0,true);assert(r.vertex_arena_dirty_start[0]==4096&&copied==4096);hold(a,8192);r.vertex_arena_dirty_start[0]=UINT64_MAX;size_t before=copied;uint64_t stale=*r.vertex_stale_bitmap;
 VertexCowDispatch b=snapshot(4096,8192,0,false);assert(r.vertex_arena_dirty_start[0]==8192);assert(b.arena_offset==a.arena_offset&&b.slot==a.slot&&copied-before==4096&&*r.vertex_stale_bitmap==stale);hold(b,12288);
 before=copied;VertexCowDispatch c=snapshot(4096,16384,0,false);assert(c.arena_offset==a.arena_offset&&copied-before==8192);hold(c,20480);
 before=copied;(void)snapshot(8192,4096,0,false);assert(copied==before); /* contained reuse */
 ram[4096]^=0x19;before=copied;VertexCowDispatch changed=snapshot(4096,16384,0,true);assert(changed.arena_offset!=a.arena_offset&&copied-before==16384);hold(changed,20480);
 reset();(void)snapshot(4096,4096,0,true);assert(r.vertex_arena_dirty_start[0]==UINT64_MAX);
 /* Dirt in an artificial binding prefix outside this draw's fetches
  * must stay pending, not force a read or be cleared by revalidation. */
 reset();a=snapshot(4096,4096,0,true);hold(a,8192);ram[100]^=0x61;late_dirty=true;before=copied;b=snapshot(8192,4096,0,false);assert(b.arena_offset==a.arena_offset&&copied-before==4096&&late_dirty);hold(b,12288);
 /* The non-coherent boundary is enforced even when the entry otherwise fits. */
 reset();r.vertex_arena_coherent[0]=false;r.device_props.limits.nonCoherentAtomSize=8192;a=snapshot(4096,4096,13,true);hold(a,8192);before=copied;b=snapshot(4096,8192,13,false);assert(b.arena_offset!=a.arena_offset&&copied-before==8192);
 reset();r.vertex_arena_coherent[0]=false;a=snapshot(4096,4096,0,true);hold(a,8192);before=copied;b=snapshot(4096,8192,0,false);assert(b.arena_offset==a.arena_offset&&copied-before==4096);
 /* Atoms larger than the old 256-byte alignment must not share a fresh
  * snapshot's flush atom with an existing immutable reader. */
 for(unsigned atom=512;atom<=8192;atom*=2){reset();r.vertex_arena_coherent[0]=false;r.device_props.limits.nonCoherentAtomSize=atom;a=snapshot(4096,4096,300,true);hold(a,8192);r.vertex_arena_dirty_start[0]=UINT64_MAX;b=snapshot(16384,4096,16384,true);assert(b.arena_offset%atom==0&&r.vertex_arena_dirty_start[0]==b.arena_offset);hold(b,20480);}
 /* Download callbacks may invalidate the prefix or rotate to another slot. */
 reset();a=snapshot(4096,4096,0,true);hold(a,8192);writeback_download=true;before=copied;b=snapshot(4096,8192,0,false);assert(b.arena_offset!=a.arena_offset&&copied-before==8192);
 reset();a=snapshot(4096,4096,0,true);hold(a,8192);cpu_write_download=true;before=copied;b=snapshot(4096,8192,0,false);assert(b.arena_offset!=a.arena_offset&&copied-before==8192&&(*r.vertex_stale_bitmap&(UINT64_C(1)<<2)));
 reset();a=snapshot(4096,4096,0,true);hold(a,8192);rotate_download=true;before=copied;b=snapshot(4096,8192,0,false);assert(r.slot==1&&b.slot==a.slot&&b.arena_offset==a.arena_offset&&copied-before==4096);
 /* Pending snapshots cannot be recycled merely because earlier GPU work
  * settled: this draw has not bound them yet. */
 reset();r.vertex_arena[0].buffer_size=r.vertex_arena[1].buffer_size=8192;
 a=snapshot(0,4096,0,true);b=snapshot(8192,4096,8192,true);assert(r.vertex_arena_pending);
 c=snapshot(16384,4096,16384,true);VertexCowDispatch e=snapshot(24576,4096,24576,true);
 assert(c.cow&&c.slot==1&&e.cow&&e.slot==1&&!finishes&&!settles);
 VertexCowDispatch fallback=snapshot(40960,4096,40960,true);assert(!fallback.cow&&r.vertex_arena[0].buffer_offset==8192&&r.vertex_arena_epoch[0]==1);
 assert(!memcmp(arena[0]+a.arena_offset,ram,4096)&&!memcmp(arena[0]+b.arena_offset,ram+8192,4096));
 hold(a,4096);hold(b,12288);hold(c,20480);hold(e,28672);pgraph_vk_finish(&d.pgraph,0);pgraph_vk_settle_all_slots(&d.pgraph);
 (void)snapshot(32768,4096,32768,true);assert(r.vertex_arena_epoch[0]==2);
 reset();r.vertex_arena[0].buffer_size=r.vertex_arena[1].buffer_size=4096;fallback=snapshot(4096,8192,0,true);assert(!fallback.cow&&finishes&&settles);
 reset();r.vertex_cow_tail[0]=513;assert(!vertex_cow_extendable(&r,0,4096,r.vertex_arena_cur));r.vertex_cow_tail[0]=0;assert(!vertex_cow_extendable(&r,0,4096,r.vertex_arena_cur));
 /* Crossing the recycle threshold must not submit or wait for readers.
  * Known completion permits epoch reset; unproved readers keep their bytes
  * and use the remaining capacity. Current draw references always forbid reset. */
 unsigned pressure_cases=0;
 for(unsigned slot=0;slot<2;slot++)for(unsigned wrap=0;wrap<2;wrap++)
 for(int delta=-2;delta<=2;delta++)for(unsigned pending=0;pending<2;pending++)
 for(unsigned used=0;used<2;used++)for(unsigned coherent=0;coherent<2;coherent++){
  reset();r.vertex_arena_cur=slot;r.vertex_arena_coherent[slot]=coherent;
  uint32_t serial=wrap?0:100;r.submit_count=serial;r.settled_submit=serial+(uint32_t)delta;
  r.vertex_arena[slot].buffer_offset=49152;r.vertex_arena_pending=pending;r.vertex_arena_used=used;
  memset(arena[slot],0x57,49152);
  VertexCowDispatch out=snapshot(65536,4096,65536,true);
  bool recycle=delta>=0&&!pending&&!used;
  assert(out.cow&&out.slot==slot&&out.arena_offset==(recycle?0u:49152u));
  assert(!finishes&&!settles&&r.vertex_arena_epoch[slot]==(unsigned)recycle&&r.vertex_arena_epoch[slot^1]==(unsigned)recycle);
  if(!recycle)for(unsigned i=0;i<49152;i++)assert(arena[slot][i]==0x57);
  assert(!memcmp(arena[slot]+out.arena_offset,ram+65536,4096));pressure_cases++;
 }
 printf("PASS: %u opportunistic recycle schedules, rollover, current-draw guards, live-prefix preservation and zero threshold waits\n",pressure_cases);
 /* Actual exhaustion with unproved readers retains the existing fallback. */
 reset();r.submit_count=7;r.settled_submit=6;r.vertex_arena_reader[0]=r.vertex_arena_reader[1]=7;r.vertex_arena[0].buffer_size=r.vertex_arena[1].buffer_size=8192;r.vertex_arena[0].buffer_offset=r.vertex_arena[1].buffer_offset=4096;
 memset(arena[0],0x57,4096);fallback=snapshot(16384,8192,16384,true);
 assert(!fallback.cow&&finishes==1&&settles==1&&!r.vertex_arena_epoch[0]);
 for(unsigned i=0;i<4096;i++)assert(arena[0][i]==0x57);
 assert(!memcmp(mirror+16384,ram+16384,8192));
 /* Spill preserves both live prefixes and uses the destination memory type's
  * atom alignment. Cache reuse must retain the selected arena and epoch. */
 unsigned spill_cases=0;
 for(unsigned slot=0;slot<2;slot++)for(unsigned coherent=0;coherent<2;coherent++)
 for(unsigned atom=256;atom<=8192;atom*=2)for(unsigned pending=0;pending<2;pending++){
  reset();r.vertex_arena_cur=slot;r.submit_count=2;r.settled_submit=1;r.vertex_arena_reader[slot^1]=2;
  r.vertex_arena[slot].buffer_offset=ARENASIZE;r.vertex_arena[slot^1].buffer_offset=513;
  r.vertex_arena_coherent[slot^1]=coherent;r.device_props.limits.nonCoherentAtomSize=atom;
  r.vertex_arena_pending=pending?1u<<slot:0;r.vertex_arena_used=!pending;
  r.vertex_arena_epoch[slot]=7;r.vertex_arena_epoch[slot^1]=11;
  memset(arena[slot],0x57,ARENASIZE);memset(arena[slot^1],0x63,513);
  VertexCowDispatch out=snapshot(65536,4096,65536,true);
  unsigned align=coherent?256:atom;size_t want=ROUND_UP(513,align);
  assert(out.cow&&out.slot==(slot^1)&&out.arena_offset==want&&!finishes&&!settles);
  assert(r.vertex_arena[slot].buffer_offset==ARENASIZE&&r.vertex_arena[slot^1].buffer_offset==want+4096);
  for(unsigned i=0;i<ARENASIZE;i++)assert(arena[slot][i]==0x57);
  for(unsigned i=0;i<513;i++)assert(arena[slot^1][i]==0x63);
  assert(!memcmp(arena[slot^1]+want,ram+65536,4096));
  assert(r.vertex_arena_dirty_start[slot^1]==(coherent?UINT64_MAX:want)&&r.vertex_arena_dirty_start[slot]==UINT64_MAX);
  VertexCowCacheEntry *entry=vertex_cow_lookup(&r,65536,69632);assert(entry&&entry->slot==(slot^1)&&entry->epoch==11);
  before=copied;out=snapshot(65536,4096,65536,false);assert(out.cow&&out.slot==(slot^1)&&copied==before);
  hold(out,69632);before=copied;
  out=snapshot(65536,8192,65536,false);
  bool extend=coherent||((want+4096)%atom==0);
  assert(out.cow&&out.slot==(slot^1)&&!finishes&&!settles);
  assert(copied-before==(extend?4096u:8192u));
  assert((out.arena_offset==want)==extend);
  assert(!memcmp(arena[slot^1]+out.arena_offset,ram+65536,8192));check_readers();
  assert(r.vertex_arena_epoch[slot]==7&&r.vertex_arena_epoch[slot^1]==11);spill_cases++;
 }
 /* Frame after frame of vertices that change, the GPU two submissions behind:
  * the arenas take turns, and nothing waits. What a submission that has not
  * run reads stays as it was, and an arena is not taken from under it. */
 for(unsigned lag=1;lag<=2;lag++){
  static struct{const uint8_t *data;uint8_t expected[4096];uint32_t serial;} held[64];unsigned nheld=0,turns=0,last=0;
  reset();
  for(unsigned n=0;n<4000;n++){
   hwaddr addr=(n%24)*4096;ram[addr+n%4096]^=0x35;
   VertexCowDispatch out=snapshot(addr,4096,addr,true);assert(out.cow&&!finishes&&!settles);
   const uint8_t *at=arena[out.slot]+out.arena_offset;turns+=out.slot!=last;last=out.slot;
   r.vertex_arena_pending=0;r.vertex_arena_used=true;r.vertex_arena_reader[out.slot]=r.submit_count+1;
   assert(nheld<ARRAY_SIZE(held));held[nheld].data=at;memcpy(held[nheld].expected,at,4096);held[nheld++].serial=r.submit_count+1;
   for(unsigned i=0;i<nheld;i++)assert(!memcmp(held[i].data,held[i].expected,4096));
   if(n%5==4){r.submit_count++;r.vertex_arena_used=false;poll_to=r.submit_count-lag;
    unsigned kept=0;for(unsigned i=0;i<nheld;i++)if((int32_t)(held[i].serial-poll_to)>0){if(kept!=i)held[kept]=held[i];kept++;}nheld=kept;}
  }
  assert(turns>200);
 }
 puts("PASS: the arenas take turns behind a GPU two submissions late, without a wait");
 printf("PASS: %u cross-arena spill schedules, live prefixes, mixed coherence/atom alignment, cache reuse, suffix-only growth and zero exhaustion waits when spare space fits\n",spill_cases);
 /* A prefix in the other arena must still be invalidated by a writeback
  * or a CPU write observed during download before any suffix reuse. */
 for(unsigned cpu_write=0;cpu_write<2;cpu_write++){
  reset();r.submit_count=2;r.settled_submit=1;r.vertex_arena[0].buffer_offset=ARENASIZE;r.vertex_arena_used=true;r.vertex_arena_cur=0;
  a=snapshot(4096,4096,0,true);assert(a.cow&&a.slot==1);hold(a,8192);
  cpu_write_download=cpu_write;writeback_download=!cpu_write;before=copied;
  b=snapshot(4096,8192,0,false);assert(b.cow&&b.slot==1&&b.arena_offset!=a.arena_offset&&copied-before==8192);
  check_readers();
 }
 /* Selector adversaries: stale epochs, overwritten entries, wrong base/slot,
  * allocation holes, capacity, and atom boundaries. No array scan is needed. */
 for(unsigned n=0;n<100000;n++){
  memset(&r,0,sizeof(r));unsigned slot=rnd()%2,key=1+rnd()%512;r.slot=slot;r.vertex_cow_tail[slot]=key;r.vertex_arena_coherent[slot]=(rnd()&1)!=0;
  r.device_props.limits.nonCoherentAtomSize=1u<<(rnd()%11);r.vertex_arena[slot].buffer_size=ARENASIZE;
  VertexCowCacheEntry *e=&r.vertex_cow_cache[key-1];e->valid=(rnd()&7)!=0;e->slot=(rnd()&7)?slot:slot^1;e->epoch=rnd()%3;r.vertex_arena_epoch[slot]=rnd()%3;e->addr=13+rnd()%3;e->arena_offset=rnd()%1024;e->size=1+rnd()%10000;
  r.vertex_arena[slot].buffer_offset=e->arena_offset+e->size+((rnd()&7)?0:1);VkDeviceSize want=1+rnd()%70000;hwaddr lo=13+rnd()%3;
  bool eligible=e->valid&&e->slot==slot&&e->epoch==r.vertex_arena_epoch[slot]&&e->addr<=lo&&e->addr+e->size>=lo&&lo+want>e->addr+e->size&&e->arena_offset+e->size==r.vertex_arena[slot].buffer_offset&&e->arena_offset+lo+want-e->addr<=ARENASIZE&&(r.vertex_arena_coherent[slot]||r.vertex_arena[slot].buffer_offset%r.device_props.limits.nonCoherentAtomSize==0);
  assert(vertex_cow_extendable(&r,lo,want,slot)==(eligible?e:NULL));
 }
 reset();
 for(unsigned n=0;n<10000;n++){
  if(nreaders==ARRAY_SIZE(readers)){check_readers();nreaders=0;r.vertex_arena_used=false;}
  if(n%97==0)r.vertex_arena_cur^=1;
  hwaddr addr=(1+rnd()%12)*4096;VkDeviceSize size=(1+rnd()%4)*4096;hwaddr lo=rnd()&1?addr:rnd()%(addr+1);
  bool dirty=(rnd()&3)==0;if(dirty)ram[addr+rnd()%size]^=0x5d;
  VertexCowDispatch out=snapshot(addr,size,lo,dirty);hold(out,addr+size);
 }
 check_readers();assert(finishes&&settles&&r.vertex_arena_epoch[0]);printf("PASS: immutable reader snapshots, tail-only growth, dirty/writeback/rotation fallbacks, coherent/atom-aligned gates, 100000 selector cases and 10000 live snapshot cases\n");
}
