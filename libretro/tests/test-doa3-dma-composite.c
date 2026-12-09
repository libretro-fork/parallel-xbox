/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual disk request retirement + actual DMA + actual composite provider. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "block/libretro-read-view.h"
#include "patches/doa3/xemu-doa3-sector-cache-core.h"
#define MIN(a,b) ((a)<(b)?(a):(b))
#define container_of(p,t,m) ((t*)((char*)(p)-offsetof(t,m)))
#define LR_DISK_REQS 8
#define LR_CHD_MAX_READ (1024*1024)
#define DMA_DIRECTION_FROM_DEVICE 1
#define MEMTXATTRS_UNSPECIFIED 0
#define LR_DSP_EXTERNAL_GUARD ((void)0)
#define error_report(...) ((void)0)
typedef uint64_t hwaddr,dma_addr_t;
typedef void BlockCompletionFunc(void*,int);
typedef struct BlockAIOCB BlockAIOCB;
typedef struct {size_t aiocb_size;void(*cancel_async)(BlockAIOCB*);}AIOCBInfo;
struct BlockAIOCB{const AIOCBInfo *aiocb_info;BlockCompletionFunc *cb;void *opaque;int refcnt;};
typedef struct BlockBackend BlockBackend;
typedef void LRDiskProvider;
/* REQUEST TYPE */
struct BlockBackend{LRDiskReq req[8];int in_flight;uint64_t media_id;};
static BlockBackend disk;static int lr_disk_pending;static void *first_cpu;
static void lr_vcpu_exit(void*p){(void)p;}static inline const char *blk_name(BlockBackend*b){(void)b;return "fixture";}
typedef struct AddressSpaceMapClient{void(*cb)(void*);void*opaque;}AddressSpaceMapClient;
typedef struct {uintptr_t map_client_owner;AddressSpaceMapClient *client;}AddressSpace;
typedef struct {uint64_t base,len;}ScatterGatherEntry;
typedef struct QEMUSGList{ScatterGatherEntry *sg;int nsg;uint64_t size;AddressSpace *as;}QEMUSGList;
typedef struct {unsigned id;}MemoryRegion;
static MemoryRegion cache_region,dest_region;static AddressSpace as;
static uint8_t cache_ram[DOA3_SECTOR_EXTENT],dest[8192],source[4096];
static unsigned live,normal_refs,submissions,callbacks,dummy_callbacks,dirty,mapped,slices;
static int status;static bool blocked,late_alias,retire_on_unmap,preflight_alias;
static BlockAIOCB *active;static QEMUSGList list;
static uintptr_t sthread_get_current_thread_id(void){return 17;}
static void *blk_aio_get(const AIOCBInfo*i,BlockBackend*b,BlockCompletionFunc*cb,void*p)
{(void)b;BlockAIOCB*a=calloc(1,i->aiocb_size);assert(a);a->aiocb_info=i;a->cb=cb;a->opaque=p;a->refcnt=1;live++;return a;}
static void qemu_aio_unref(BlockAIOCB*a){assert(a->refcnt);if(!--a->refcnt){live--;free(a);}}
/* REQUEST FUNCTIONS */
static LRReadViewOwner normal_owner;
static void normal_release(void*p){assert(p==&normal_owner&&normal_refs);normal_refs--;}
static LRReadViewOwner normal_owner={normal_release};
static BlockAIOCB *lr_disk_aio_read_view(BlockBackend*b,int64_t off,size_t n,const void **data,void **owner,BlockCompletionFunc*cb,void*p)
{assert(off==16*1024*1024-2048&&n==4096);*data=source;*owner=&normal_owner;normal_refs++;submissions++;return lr_disk_submit(b,0,cb,p);}
/* VIEW TYPE */
static struct{Doa3SectorCore core;Doa3CacheView views[8];MemoryRegion*mr;uint64_t mr_offset,epoch;}doa3_cache;
static bool doa3_cache_live(BlockBackend*b){return b==&disk&&doa3_cache.core.active;}
static void lr_dsp_ownership_callback(void*p,MemoryRegion*m,hwaddr at,hwaddr n,bool write)
{(void)p;assert(m==&cache_region&&!write&&at+n<=DOA3_SECTOR_EXTENT);}
static void *memory_region_get_ram_ptr(MemoryRegion*m){assert(m==&cache_region);return cache_ram;}
static MemoryRegion *address_space_translate(AddressSpace*a,uint64_t p,hwaddr*off,hwaddr*n,bool wr,int attr)
{assert(a==&as&&*n&&wr&&!attr);*off=preflight_alias?0:p;return preflight_alias?&cache_region:&dest_region;}
#define lr_disk_aio_read_view_uncached lr_disk_aio_read_view
/* CACHE FUNCTIONS */
static size_t lr_disk_read_view_max(BlockBackend*b,uint64_t o,uint64_t n){(void)b;(void)o;(void)n;return LR_CHD_MAX_READ;}
static uint64_t lr_disk_read_identity(BlockBackend*b){return b->media_id;}
static void lr_disk_release_read_view(void*p){assert(p);((LRReadViewOwner*)p)->release(p);}
static void blk_aio_cancel(BlockAIOCB*a)
{if(a->aiocb_info){a->aiocb_info->cancel_async(a);return;}LRDiskReq*r=(LRDiskReq*)a;if(r->completing)return;r->ret=-ECANCELED;lr_disk_req_done(r);}
bool dma_abandon_read_view(BlockAIOCB*);
static void *dma_memory_map(AddressSpace*a,dma_addr_t p,dma_addr_t*n,int dir,int attr)
{assert(a==&as&&dir==1&&!attr&&!mapped&&*n&&p+*n<=sizeof(dest));if(blocked)return NULL;*n=MIN(*n,733);mapped++;slices++;return late_alias?cache_ram+100:dest+p;}
static void dma_memory_unmap(AddressSpace*a,void*p,dma_addr_t n,int dir,dma_addr_t access)
{(void)p;assert(a==&as&&dir==1&&mapped&&access<=n);mapped--;dirty+=(unsigned)access;if(retire_on_unmap){retire_on_unmap=false;assert(dma_abandon_read_view(active));free(list.sg);list.sg=NULL;list.nsg=0;list.size=0;}}
static void address_space_register_map_client(AddressSpace*a,AddressSpaceMapClient*c,void(*cb)(void*),void*p)
{assert(a==&as&&!a->client);c->cb=cb;c->opaque=p;a->client=c;}
static void address_space_unregister_map_client(AddressSpace*a,AddressSpaceMapClient*c){assert(a==&as&&a->client==c);a->client=NULL;}
#include "system/dma-read-view.inc"
static void complete(void*p,int ret){(void)p;callbacks++;status=ret;}
static void dummy(void*p,int ret){(void)p;assert(!ret);dummy_callbacks++;}
static void retire_dummies(void){for(unsigned i=0;i<8;i++)if(disk.req[i].busy)lr_disk_req_done(&disk.req[i]);}
static void setup_resident(bool resident)
{
 assert(!live&&!normal_refs&&!mapped&&!as.client);for(unsigned i=0;i<8;i++)assert(!disk.req[i].busy);
 memset(&disk,0,sizeof(disk));memset(&doa3_cache,0,sizeof(doa3_cache));memset(dest,0xcc,sizeof(dest));
 callbacks=dummy_callbacks=dirty=submissions=slices=0;status=123;blocked=late_alias=retire_on_unmap=preflight_alias=false;lr_disk_pending=0;
 as=(AddressSpace){.map_client_owner=17};for(unsigned i=0;i<8;i++)disk.req[i].blk=&disk;
 for(unsigned i=0;i<sizeof(source);i++)source[i]=(uint8_t)((i*29)^(i>>3));
 uint8_t header[128]={0};doa3_sector_put32(header+88,DOA3_SECTOR_MAP_FOLD);
 assert(doa3_sector_bind(&doa3_cache.core,cache_ram,sizeof(cache_ram),1,32768,header,false));doa3_cache.mr=&cache_region;
 doa3_sector_fill(&doa3_cache.core,8191*2048,source,4096);
 if(!resident)doa3_sector_put32(doa3_sector_tag(&doa3_cache.core,512),0);
 assert(doa3_sector_slot(&doa3_cache.core,8191)==8191&&doa3_sector_slot(&doa3_cache.core,8192)==512);
 list=(QEMUSGList){.sg=malloc(sizeof(ScatterGatherEntry)),.nsg=1,.size=4096,.as=&as};assert(list.sg);list.sg[0]=(ScatterGatherEntry){100,4096};
 active=dma_read_view_start(&disk,&list,8191*2048,2048,complete,NULL);assert(active&&disk.in_flight==1&&doa3_cache.core.loans==(resident?2u:0u));
}
static void setup(void){setup_resident(true);}
static void clean(void)
{assert(!live&&!normal_refs&&!mapped&&!doa3_cache.core.loans&&!as.client);retire_dummies();assert(!disk.in_flight&&!lr_disk_pending);free(list.sg);list.sg=NULL;}
static void saturate(void)
{for(unsigned i=0;i<7;i++)assert(lr_disk_submit(&disk,0,dummy,NULL));assert(disk.in_flight==8);}
int main(void)
{
 setup_resident(false);saturate();lr_disk_req_done(&disk.req[0]);
 assert(callbacks==1&&!status&&dirty==4096&&!memcmp(dest+100,source,4096)&&submissions==1&&!dummy_callbacks);clean();
 setup();saturate();lr_disk_req_done(&disk.req[0]);
 assert(callbacks==1&&!status&&dirty==4096&&!memcmp(dest+100,source,4096));
 assert(!dummy_callbacks&&disk.in_flight==7&&!submissions);clean();
 /* Real current request is retired while the mapping waits. Fill its freed
  * slot too: waking the held two-span loan must need ZERO new requests. */
 setup();saturate();blocked=true;lr_disk_req_done(&disk.req[0]);
 assert(as.client&&doa3_cache.core.loans==2&&!callbacks&&disk.in_flight==7);
 assert(lr_disk_submit(&disk,0,dummy,NULL));assert(disk.in_flight==8);
 blocked=false;AddressSpaceMapClient*c=as.client;as.client=NULL;c->cb(c->opaque);
 assert(callbacks==1&&!status&&dirty==4096&&!memcmp(dest+100,source,4096)&&disk.in_flight==8&&!submissions);clean();
 setup();saturate();blocked=true;lr_disk_req_done(&disk.req[0]);blk_aio_cancel(active);
 assert(callbacks==1&&status==-ECANCELED&&!dirty);clean();
 setup();saturate();blk_aio_cancel(active);assert(callbacks==1&&status==-ECANCELED&&!dirty);clean();
 setup();saturate();disk.req[0].ret=-EIO;lr_disk_req_done(&disk.req[0]);assert(callbacks==1&&status==-EIO&&!dirty);clean();
 setup();saturate();disk.media_id++;lr_disk_req_done(&disk.req[0]);assert(callbacks==1&&status==-ECANCELED&&!dirty);clean();
 setup();saturate();late_alias=true;lr_disk_req_done(&disk.req[0]);assert(callbacks==1&&status==-EINVAL&&!dirty);clean();
 setup();saturate();retire_on_unmap=true;lr_disk_req_done(&disk.req[0]);assert(!callbacks&&!list.sg&&dirty>0);clean();
 puts("PASS ACTUAL8-slot request pool+DMA+composite:noncontiguous exact copy,callback saturation,map-wait/all8busy,cancel,error,media,latealias,SG retirement,no nested submission");return 0;
}
