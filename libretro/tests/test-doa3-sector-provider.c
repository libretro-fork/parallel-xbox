/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <stdlib.h>
#include "block/libretro-read-view.h"
#define LR_DISK_REQS 8
#define LR_CHD_MAX_READ (1024*1024)
static unsigned external_depth;
static int external_enter(void){external_depth++;return 1;}
static void external_leave(int *held){assert(*held&&external_depth);external_depth--;}
#define LR_DSP_EXTERNAL_GUARD int external_loan __attribute__((cleanup(external_leave)))=external_enter()
#define MEMTXATTRS_UNSPECIFIED 0
#define LR_MEDIUM_FILE 1
#define LR_MEDIUM_CHD 5
#define QTAILQ_FOREACH(v,h,l) for(v=*(h);v;v=v->next)
#define g_ascii_strcasecmp strcasecmp
typedef uint64_t hwaddr;
typedef struct {uint64_t base,len;}ScatterGatherEntry;
typedef struct QEMUSGList {ScatterGatherEntry *sg;int nsg;void *as;}QEMUSGList;
typedef void BlockCompletionFunc(void *,int);
typedef struct BlockAIOCB{BlockCompletionFunc *cb;void *arg;int ret;bool busy;}BlockAIOCB;
typedef struct {bool media_cd;}DriveInfo;
typedef struct BlockBackend{DriveInfo*dinfo;struct{int kind;void*chd;bool writable;uint64_t base;int64_t length;}m;uint64_t media_id;struct BlockBackend*next;}BlockBackend;
typedef struct MemoryRegion{bool ram,rom,device;unsigned refs;}MemoryRegion;
static uint8_t guest[0x08000000],disc[1024*1024],source[8][4096];
static MemoryRegion region={true,false,false,0};static int address_space_memory;
static BlockBackend medium,*lr_disks=&medium;static DriveInfo dinfo={true};
static unsigned backend,dirty,read_notifications,write_notifications,releases,short_map;
static bool publish_legacy_marker_on_read;
static uint64_t dirty_bytes,read_bytes,write_bytes;
static BlockAIOCB queue[8];
static BlockAIOCB *lr_disk_submit(BlockBackend*b,int ret,BlockCompletionFunc*cb,void*a){(void)b;for(unsigned i=0;i<8;i++)if(!queue[i].busy){queue[i]=(BlockAIOCB){cb,a,ret,true};return queue+i;}assert(0);return NULL;}
static void poll_one(void){for(unsigned i=0;i<8;i++)if(queue[i].busy){BlockAIOCB q=queue[i];queue[i].busy=false;q.cb(q.arg,q.ret);return;}assert(0);}
static void release_source(void*o){(void)o;releases++;}static LRReadViewOwner source_owner={release_source};
static BlockAIOCB *lr_disk_aio_read_view_uncached(BlockBackend*b,int64_t off,size_t size,const void**data,void**owner,BlockCompletionFunc*cb,void*a){assert(size<=4096);unsigned i=backend++%8;for(size_t n=0;n<size;n++)source[i][n]=(uint8_t)((off>>20)^n);*data=source[i];*owner=&source_owner;return lr_disk_submit(b,0,cb,a);}
static const uint8_t *lr_disk_view(BlockBackend*b,int64_t off,size_t size){(void)size;return b->m.kind==LR_MEDIUM_FILE?disc+off:NULL;}
static bool lr_chd_identity(void*c,uint8_t raw[20],uint8_t all[20]){if(!c)return false;memset(raw,1,20);memset(all,2,20);return true;}
static int lr_disk_read_metadata(BlockBackend*b,uint64_t off,void*out,size_t n){(void)b;if(off>sizeof(disc)||n>sizeof(disc)-off)return -EIO;memcpy(out,disc+off,n);return 0;}
static MemoryRegion *address_space_translate(void*a,hwaddr p,hwaddr*off,hwaddr*len,bool write,int attrs){(void)a;(void)write;(void)attrs;*off=p;if(short_map)*len=short_map;return &region;}
static bool memory_region_is_ram(MemoryRegion*m){return m->ram;}static bool memory_region_is_rom(MemoryRegion*m){return m->rom;}static bool memory_region_is_ram_device(MemoryRegion*m){return m->device;}
static uint64_t memory_region_size(MemoryRegion*m){(void)m;return sizeof(guest);}static void *memory_region_get_ram_ptr(MemoryRegion*m){(void)m;return guest;}
static void memory_region_ref(MemoryRegion*m){m->refs++;}static void memory_region_unref(MemoryRegion*m){assert(m->refs);m->refs--;}
static void memory_region_set_dirty(MemoryRegion*m,hwaddr off,hwaddr len){assert(m==&region&&off+len<=sizeof(guest));dirty++;dirty_bytes+=len;}
static void lr_dsp_ownership_callback(void*o,MemoryRegion*m,hwaddr off,hwaddr len,bool write){(void)o;assert(external_depth);assert(m==&region&&off+len<=sizeof(guest));if(write){write_notifications++;write_bytes+=len;}else {read_notifications++;read_bytes+=len;if(publish_legacy_marker_on_read&&off==0x04000000&&len==65536){memset(guest+off+88,0,4);publish_legacy_marker_on_read=false;}}}
/* PRODUCTION */
static void put(uint8_t*p,uint32_t v){doa3_sector_put32(p,v);}
static void init_disc(void){
 memset(disc,0,sizeof(disc));uint8_t*v=disc+65536;memcpy(v,"MICROSOFT*XBOX*MEDIA",20);memcpy(v+2028,v,20);put(v+20,40);put(v+24,128);
 uint8_t*n=disc+40*2048;n[2]=16;put(n+4,50);put(n+8,2048);n[13]=11;memcpy(n+14,"default.xbe",11);
 n+=64;put(n+4,100);put(n+8,32*1024*1024);n[13]=12;memcpy(n+14,"loadfile.afs",12);
 n=disc+50*2048;memcpy(n,"XBEH",4);put(n+0x104,0x10000);put(n+0x118,0x10200);put(n+0x208,0x54430001);
 medium.dinfo=&dinfo;medium.m.kind=LR_MEDIUM_CHD;medium.m.chd=(void*)1;medium.m.length=100*1024*1024;medium.media_id=1;
}
static unsigned completions;static const void *out;static void *owner;
static void complete(void*a,int ret){(void)a;assert(!ret);completions++;}
static void drop(void){assert(owner);((LRReadViewOwner*)owner)->release(owner);owner=NULL;}
static void selective_fill_tests(void)
{
 init_disc();assert(lr_doa3_cache_configure(true));
 assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 const void *a,*b;void *oa,*ob;uint64_t w,d,r;unsigned nr;
 /* Partial hit plus hole: the original 4KiB miss remains deferred, but only
  * the missing sector is dirtied/copied; the retained tag is not rewritten. */
 assert(lr_disk_aio_read_view(&medium,200*2048,2048,&a,&oa,complete,NULL));poll_one();((LRReadViewOwner*)oa)->release(oa);
 w=write_bytes;d=dirty_bytes;r=read_bytes;
 assert(lr_disk_aio_read_view(&medium,200*2048,4096,&a,&oa,complete,NULL));
 assert(write_bytes==w&&dirty_bytes==d);poll_one();
 assert(write_bytes-w==2052&&dirty_bytes-d==2052&&read_bytes-r==16);
 ((LRReadViewOwner*)oa)->release(oa);
 /* Two misses outstanding before either callback: second completion sees
  * the first one's matching sector and materializes just its unique hole. */
 w=write_bytes;d=dirty_bytes;
 assert(lr_disk_aio_read_view(&medium,300*2048,4096,&a,&oa,complete,NULL));
 assert(lr_disk_aio_read_view(&medium,301*2048,4096,&b,&ob,complete,NULL));
 poll_one();assert(write_bytes-w==4104);poll_one();
 assert(write_bytes-w==6156&&dirty_bytes-d==6156);
 ((LRReadViewOwner*)oa)->release(oa);((LRReadViewOwner*)ob)->release(ob);
 /* Crossing the payload wrap cannot produce a contiguous hit. Once both
  * sectors exist, its second backend completion must perform no writes. */
 assert(lr_disk_aio_read_view(&medium,8191*2048,4096,&a,&oa,complete,NULL));poll_one();((LRReadViewOwner*)oa)->release(oa);
 w=write_bytes;d=dirty_bytes;r=read_bytes;nr=read_notifications;
 assert(lr_disk_aio_read_view(&medium,8191*2048,4096,&a,&oa,complete,NULL));poll_one();
 assert(write_bytes==w&&dirty_bytes==d&&read_bytes-r==8&&read_notifications-nr==2);
 ((LRReadViewOwner*)oa)->release(oa);
 /* All eight hit tokens are borrowed. Backend fallback for already-valid
  * bytes must not dirty them; pinned collision data must also remain intact. */
 const void *v[8];void *o[8];
 for(unsigned k=0;k<8;k++){assert(lr_disk_aio_read_view(&medium,200*2048,2048,&v[k],&o[k],complete,NULL));poll_one();}
 w=write_bytes;d=dirty_bytes;
 assert(lr_disk_aio_read_view(&medium,200*2048,2048,&a,&oa,complete,NULL));poll_one();
 assert(write_bytes==w&&dirty_bytes==d);((LRReadViewOwner*)oa)->release(oa);
 assert(lr_disk_aio_read_view(&medium,(200+17*512)*2048,2048,&a,&oa,complete,NULL));poll_one();
 assert(write_bytes==w&&dirty_bytes==d);((LRReadViewOwner*)oa)->release(oa);
 for(unsigned k=0;k<8;k++)((LRReadViewOwner*)o[k])->release(o[k]);
 /* Once unpinned, the same collision performs the normal full replacement. */
 assert(lr_disk_aio_read_view(&medium,(200+17*512)*2048,2048,&a,&oa,complete,NULL));poll_one();
 assert(write_bytes-w==2052&&dirty_bytes-d==2052);((LRReadViewOwner*)oa)->release(oa);
 /* Stale outstanding completion must neither compare tags nor write data. */
 assert(lr_disk_aio_read_view(&medium,400*2048,4096,&a,&oa,complete,NULL));
 w=write_bytes;d=dirty_bytes;r=read_bytes;doa3_cache_media_changed(&medium);medium.media_id++;
 poll_one();assert(write_bytes==w&&dirty_bytes==d&&read_bytes==r);((LRReadViewOwner*)oa)->release(oa);
 assert(lr_doa3_cache_configure(false));
 puts("PASS selective fill:partial hole,overlapping misses,wrapped valid fallback,8 borrowed views,pinned collision,stale epoch,exact dirty/ownership bytes");
}
static void mapping_restore_tests(void)
{
 init_disc();assert(lr_doa3_cache_configure(true));
 assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 uint8_t *cache=guest+0x04000000,*saved=malloc(DOA3_SECTOR_EXTENT);assert(saved);
 assert(doa3_sector_u32(cache+88)==DOA3_SECTOR_MAP_FOLD);
 LRDoa3CacheState state;assert(lr_doa3_cache_state(&state));
 uint8_t header[128];doa3_cache_header(&state,header,DOA3_SECTOR_MAP_DIRECT);
 Doa3SectorCore legacy={0};
 assert(doa3_sector_bind(&legacy,cache,DOA3_SECTOR_EXTENT,doa3_cache.first,doa3_cache.count,header,false));
 doa3_sector_fill(&legacy,8292*2048,source[0],2048);
 memcpy(saved,cache,DOA3_SECTOR_EXTENT);uint64_t w=write_bytes,d=dirty_bytes;
 /* DSP ownership synchronization publishes the actual legacy marker. Decode
  * before the READ callback would incorrectly reject this valid saved image. */
 doa3_sector_put32(cache+88,0xdeadbeef);publish_legacy_marker_on_read=true;
 assert(lr_doa3_cache_restore(&state)&&doa3_cache.core.mapping==DOA3_SECTOR_MAP_DIRECT);
 assert(!publish_legacy_marker_on_read&&!memcmp(saved,cache,DOA3_SECTOR_EXTENT)&&write_bytes==w&&dirty_bytes==d);
 const void *a;void *oa;unsigned old=backend;
 assert(lr_disk_aio_read_view(&medium,8292*2048,2048,&a,&oa,complete,NULL));poll_one();
 assert(backend==old);((LRReadViewOwner*)oa)->release(oa);
 /* Only the marker changes: direct placement cannot be accepted as folded. */
 doa3_sector_put32(cache+88,DOA3_SECTOR_MAP_FOLD);
 assert(!lr_doa3_cache_restore(&state)&&!doa3_cache.core.active);
 assert(doa3_cache.core.mapping==DOA3_SECTOR_MAP_INVALID&&!doa3_cache.core.guest);
 assert(write_bytes==w&&dirty_bytes==d);
 assert(lr_doa3_cache_state(&state)&&(state.flags&LR_DOA3_CACHE_RESERVED));
 memcpy(cache,saved,DOA3_SECTOR_EXTENT);doa3_sector_put32(cache+88,0xdeadbeef);
 assert(!lr_doa3_cache_restore(&state)&&!doa3_cache.core.active);
 assert(doa3_cache.core.mapping==DOA3_SECTOR_MAP_INVALID&&!doa3_cache.core.guest);
 assert(write_bytes==w&&dirty_bytes==d);
 memcpy(cache,saved,DOA3_SECTOR_EXTENT);
 assert(lr_doa3_cache_restore(&state)&&!memcmp(cache,saved,DOA3_SECTOR_EXTENT));
 assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 assert(doa3_cache.core.mapping==DOA3_SECTOR_MAP_FOLD&&doa3_sector_u32(cache+88)==DOA3_SECTOR_MAP_FOLD);
 assert(lr_doa3_cache_configure(false)&&doa3_cache.core.mapping==DOA3_SECTOR_MAP_INVALID);
 free(saved);puts("PASS production mapping:legacy full-RAM-exact restore,old hit,new-bind marker,wrong slot/unknown fail closed,reservation retained");
}
static void composite_tests(void)
{
 init_disc();assert(lr_doa3_cache_configure(true));assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 const void *a,*b;void *oa,*ob;unsigned old;size_t n;uint8_t expected[4096];
 ScatterGatherEntry entry={0x1000,4096};QEMUSGList sg={&entry,1,NULL};
 /* Fold blocks15->16 are physically NONCONTIGUOUS (8191->512). */
 assert(lr_disk_aio_read_view(&medium,8191*2048,4096,&a,&oa,complete,NULL));poll_one();memcpy(expected,a,4096);((LRReadViewOwner*)oa)->release(oa);
 old=backend;uint64_t w=write_bytes,d=dirty_bytes;unsigned before=completions;
 assert(lr_disk_aio_read_view_dma(&medium,8191*2048,4096,&a,&oa,complete,NULL,&sg));
 assert(completions==before&&backend==old&&lr_doa3_cache_is_composite(oa)&&doa3_cache.core.loans==2);
 poll_one();assert(completions==before+1&&write_bytes==w&&dirty_bytes==d);
 n=4096;assert(lr_doa3_cache_read_slice(oa,a,0,&n)==a&&n==2048&&!memcmp(a,expected,2048));
 n=2048;b=lr_doa3_cache_read_slice(oa,a,2048,&n);assert(b&&n==2048&&!memcmp(b,expected+2048,2048));
 assert(b!=(const uint8_t*)a+2048);
 n=1;assert(!lr_doa3_cache_read_slice(oa,a,4096,&n));
 n=4097;assert(!lr_doa3_cache_read_slice(oa,a,0,&n));
 n=1;assert(!lr_doa3_cache_read_slice(oa,(const uint8_t*)a+1,0,&n));
 n=7;assert(lr_doa3_cache_read_slice((void*)1,expected,5,&n)==expected+5&&n==7);
 /* PIO remains a contiguous backend request; both cached spans stay pinned. */
 assert(lr_disk_aio_read_view(&medium,8191*2048,4096,&b,&ob,complete,NULL));poll_one();assert(backend==old+1);
 ((LRReadViewOwner*)ob)->release(ob);assert(doa3_cache.core.loans==2&&write_bytes==w);
 ((LRReadViewOwner*)oa)->release(oa);assert(!doa3_cache.core.loans&&!lr_doa3_cache_is_composite(oa));
 n=1;assert(!lr_doa3_cache_read_slice(oa,a,0,&n));
 /* Missing second span must roll back the first pin before normal fallback. */
 unsigned first=doa3_sector_slot(&doa3_cache.core,8191),second=doa3_sector_slot(&doa3_cache.core,8192);
 doa3_sector_put32(doa3_sector_tag(&doa3_cache.core,second),0);
 w=write_bytes;d=dirty_bytes;
 assert(lr_disk_aio_read_view_dma(&medium,8191*2048,4096,&a,&oa,complete,NULL,&sg));
 assert(!a&&!oa&&!doa3_cache.core.loans&&!doa3_cache.core.pins[first]);
 poll_one();assert(write_bytes-w==2052&&dirty_bytes-d==2052);((LRReadViewOwner*)oa)->release(oa);
 assert(lr_disk_aio_read_view_dma(&medium,8191*2048,4096,&a,&oa,complete,NULL,&sg));poll_one();
 assert(lr_doa3_cache_is_composite(oa)&&doa3_cache.core.pins[first]&&doa3_cache.core.pins[second]);
 doa3_cache_media_changed(&medium);n=4096;assert(lr_doa3_cache_read_slice(oa,a,0,&n)==a&&n==2048);
 ((LRReadViewOwner*)oa)->release(oa);assert(!doa3_cache.core.loans);
 assert(lr_doa3_cache_configure(false));
 puts("PASS composite:one deferred provider,noncontiguous spans,slice bounds,PIO unchanged,atomic rollback,both pin lifetimes,media invalidation");
}
int main(void){
 init_disc();assert(lr_doa3_cache_configure(true));assert(lr_doa3_cache_backend_eligible());LRDoa3CacheState pre,saved;
 assert(lr_doa3_cache_state(&pre)&&pre.physical_base==0&&pre.flags==(LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_CHD));assert(lr_doa3_cache_compatible(&pre));
 assert(!lr_doa3_cache_register(0x04000001,LR_DOA3_CACHE_ALLOCATION));region.rom=true;assert(!lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));region.rom=false;
 region.device=true;assert(!lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));region.device=false;short_map=4096;assert(!lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));short_map=0;
 assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));assert(lr_doa3_cache_state(&saved));assert(saved.flags&LR_DOA3_CACHE_RESERVED);
 uint64_t written=write_bytes,dirtied=dirty_bytes;unsigned old=backend;assert(lr_disk_aio_read_view(&medium,100*2048,4096,&out,&owner,complete,NULL));assert(!completions&&!lr_doa3_cache_state(&pre));poll_one();assert(completions==1&&backend==old+1);assert(write_bytes-written==4096+8&&dirty_bytes-dirtied==4096+8);drop();
 uint64_t read_before=read_bytes;written=write_bytes;dirtied=dirty_bytes;
 assert(lr_disk_aio_read_view(&medium,100*2048,4096,&out,&owner,complete,NULL));assert(completions==1&&backend==old+1);assert(!lr_doa3_cache_disable());poll_one();assert(completions==2);assert(((const uint8_t*)out)[0]==0);assert(out>= (const void*)(guest+0x04010000)&&out< (const void*)(guest+0x05010000));assert(read_bytes-read_before==4096+8&&write_bytes==written&&dirty_bytes==dirtied);drop();
 assert(lr_doa3_cache_disable());assert(lr_doa3_cache_state(&pre)&&(pre.flags&LR_DOA3_CACHE_CONFIGURED)&&!pre.physical_base);assert(lr_doa3_cache_compatible(&saved));assert(lr_doa3_cache_restore(&saved));
 assert(lr_disk_aio_read_view(&medium,100*2048,4096,&out,&owner,complete,NULL));poll_one();assert(backend==old+1);drop();
 LRDoa3CacheState mm=saved;mm.flags|=LR_DOA3_CACHE_KERNEL_MM;
 assert(lr_doa3_cache_compatible(&mm));assert(lr_doa3_cache_restore(&mm));
 LRDoa3CacheState queried;assert(lr_doa3_cache_state(&queried)&&!(queried.flags&LR_DOA3_CACHE_KERNEL_MM));
 LRDoa3CacheState oldversion=saved;oldversion.version=1;assert(!lr_doa3_cache_compatible(&oldversion));
 LRDoa3CacheState unknown=saved;unknown.flags|=32;assert(!lr_doa3_cache_compatible(&unknown));
 LRDoa3CacheState wrong=saved;wrong.raw_sha1[0]^=1;assert(!lr_doa3_cache_compatible(&wrong));wrong=saved;wrong.flags^=LR_DOA3_CACHE_CHD|LR_DOA3_CACHE_RAW_NATIVE;assert(!lr_doa3_cache_compatible(&wrong));
 /* Pinned collisions fall back; media replacement disables hits, not payload ownership. */
 assert(lr_disk_aio_read_view(&medium,100*2048,2048,&out,&owner,complete,NULL));poll_one();void *pin=owner;
 assert(lr_disk_aio_read_view(&medium,(100+17*512)*2048,2048,&out,&owner,complete,NULL));poll_one();drop();owner=pin;drop();
 medium.media_id++;doa3_cache_media_changed(&medium);assert(!lr_doa3_cache_state(&pre));assert(lr_disk_aio_read_view(&medium,100*2048,2048,&out,&owner,complete,NULL));poll_one();drop();
 assert(lr_doa3_cache_configure(true));assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 ScatterGatherEntry entries[2]={{0x100000,2048},{0x04010000,2048}};QEMUSGList sg={entries,2,&address_space_memory};
 unsigned before=backend;assert(lr_disk_aio_read_view_dma(&medium,100*2048,4096,&out,&owner,complete,NULL,&sg));
 assert(!doa3_cache.core.active);poll_one();drop();assert(backend==before+1);
 assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 assert(lr_disk_aio_read_view(&medium,100*2048,4096,&out,&owner,complete,NULL));poll_one();drop();
 assert(lr_disk_aio_read_view(&medium,100*2048,4096,&out,&owner,complete,NULL));poll_one();
 assert(!lr_doa3_cache_mapped_destination_safe(guest+0x04010000,2048));drop();
 assert(lr_doa3_cache_mapped_destination_safe(guest+0x04010000,2048));
 assert(!lr_doa3_cache_mapped_destination_safe((void*)(UINTPTR_MAX-3),8));
 assert(lr_doa3_cache_disable());medium.m.chd=NULL;medium.m.kind=LR_MEDIUM_FILE;assert(lr_doa3_cache_configure(true)&&!lr_doa3_cache_backend_eligible());assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));old=dirty;
 assert(lr_disk_aio_read_view(&medium,100*2048,2048,&out,&owner,complete,NULL));poll_one();drop();assert(dirty==old&&!doa3_cache.core.active); LRDoa3CacheState rawmm;assert(lr_doa3_cache_state(&rawmm));rawmm.flags&=~LR_DOA3_CACHE_RESERVED;rawmm.physical_base=rawmm.allocation_size=0;assert(lr_doa3_cache_compatible(&rawmm));rawmm.flags|=LR_DOA3_CACHE_KERNEL_MM;assert(!lr_doa3_cache_compatible(&rawmm));
 assert(lr_doa3_cache_configure(false));assert(!region.refs);
 selective_fill_tests();mapping_restore_tests();composite_tests();
 puts("PASS actual provider/API: deferred miss/hit, real guest storage, pins/collision, state mode/restore, identity refusal, RAM admission, media invalidation and mapped ISO bypass");return 0;
}
