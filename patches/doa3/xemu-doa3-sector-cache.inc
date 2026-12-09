/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included after the ordinary read-view provider. Owner-thread only; all
 * payload/tag storage is the game's kernel-reserved expanded RAM extent. */
#include "xemu-doa3-sector-cache.h"
#include "xemu-doa3-sector-cache-core.h"
#include "system/address-spaces.h"
#include "system/dma.h"
typedef struct Doa3CacheView {
    LRReadViewOwner owner;
    unsigned slot,count,slot2,count2;
    bool used;
} Doa3CacheView;
typedef struct Doa3CacheMiss {
    const void *data;
    void *owner;
    const void **out_data;
    void **out_owner;
    BlockCompletionFunc *cb;
    void *opaque;
    BlockBackend *blk;
    uint64_t media_id,epoch,offset;
    size_t size;
    bool used;
} Doa3CacheMiss;
static struct {
    LRDoa3CacheState state;
    Doa3SectorCore core;
    BlockBackend *blk;
    uint64_t media_id,epoch;
    uint32_t first,count;
    MemoryRegion *mr;
    hwaddr mr_offset;
    Doa3CacheView views[LR_DISK_REQS];
    Doa3CacheMiss misses[LR_DISK_REQS];
} doa3_cache;
static bool doa3_cache_quiet(void)
{
    if(doa3_cache.core.loans)return false;
    for(unsigned i=0;i<LR_DISK_REQS;i++)if(doa3_cache.misses[i].used)return false;
    return true;
}
static void doa3_cache_unbind(void)
{
    assert(doa3_cache_quiet());
    doa3_sector_disable(&doa3_cache.core);
    if(doa3_cache.mr)memory_region_unref(doa3_cache.mr);
    doa3_cache.mr=NULL;
}
static bool doa3_cache_extent(uint32_t base,uint32_t bytes)
{return bytes==LR_DOA3_CACHE_ALLOCATION && !(base&4095) && base>=0x04000000 &&
    (uint64_t)base+bytes<=0x08000000;}
/* Bounded XDVDFS lookup, same 64-node contract as the core XBE entry probe.
 * Metadata only, during content configuration; never called from guest I/O. */
static bool doa3_cache_file(BlockBackend *blk,const char *wanted,uint32_t *sector,uint32_t *bytes)
{
    uint8_t volume[2048],node[14],name[256];
    if(lr_disk_read_metadata(blk,65536,volume,sizeof(volume)) ||
       memcmp(volume,"MICROSOFT*XBOX*MEDIA",20) ||
       memcmp(volume+2028,"MICROSOFT*XBOX*MEDIA",20))return false;
    uint64_t root=(uint64_t)doa3_sector_u32(volume+20)*2048;
    uint32_t size=doa3_sector_u32(volume+24),at=0;
    if(size<14||size>8*1024*1024||root>(uint64_t)blk->m.length||size>(uint64_t)blk->m.length-root)return false;
    for(unsigned step=0;step<64;step++) {
        if(at>size-14||lr_disk_read_metadata(blk,root+at,node,sizeof(node))||
           node[13]>size-at-14||!node[13]||lr_disk_read_metadata(blk,root+at+14,name,node[13]))return false;
        name[node[13]]=0;
        int compare=g_ascii_strcasecmp(wanted,(char*)name);
        if(!compare) {
            *sector=doa3_sector_u32(node+4);*bytes=doa3_sector_u32(node+8);
            uint64_t off=(uint64_t)*sector*2048;
            return !(node[12]&0x10)&&*bytes&&off<=(uint64_t)blk->m.length&&*bytes<=(uint64_t)blk->m.length-off;
        }
        unsigned child=node[compare<0?0:2]|(unsigned)node[compare<0?1:3]<<8;
        if(!child)return false;
        at=child*4;
    }
    return false;
}
static bool doa3_cache_title(BlockBackend *blk)
{
    uint32_t sector,bytes;uint8_t header[0x11c],cert[12];
    if(!doa3_cache_file(blk,"default.xbe",&sector,&bytes)||bytes<sizeof(header)||
       lr_disk_read_metadata(blk,(uint64_t)sector*2048,header,sizeof(header))||memcmp(header,"XBEH",4)||
       doa3_sector_u32(header+0x104)!=0x10000)return false;
    uint32_t c=doa3_sector_u32(header+0x118);
    if(c<0x10178||c-0x10000>bytes||sizeof(cert)>bytes-(c-0x10000)||
       lr_disk_read_metadata(blk,(uint64_t)sector*2048+c-0x10000,cert,sizeof(cert)))return false;
    return doa3_sector_u32(cert+8)==0x54430001;
}
static bool doa3_cache_identity(BlockBackend *blk,LRDoa3CacheState *state)
{
    memset(state,0,sizeof(*state));state->version=LR_DOA3_CACHE_VERSION;
    if(!blk||!blk->dinfo||!blk->dinfo->media_cd||blk->m.writable||blk->m.length<=0)return false;
    if(blk->m.chd) {
        if(!lr_chd_identity(blk->m.chd,state->raw_sha1,state->sha1))return false;
        state->flags=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_CHD;
    } else if(lr_disk_view(blk,0,1))state->flags=LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RAW_NATIVE;
    else return false;
    state->partition_base=blk->m.base;state->disc_bytes=blk->m.length;state->profile_id=0x54430001;
    return true;
}
static bool doa3_cache_same_disc(const LRDoa3CacheState *a,const LRDoa3CacheState *b)
{
    return a->version==b->version && (a->flags&~(LR_DOA3_CACHE_RESERVED|LR_DOA3_CACHE_KERNEL_MM))==(b->flags&~(LR_DOA3_CACHE_RESERVED|LR_DOA3_CACHE_KERNEL_MM)) &&
        a->profile_id==b->profile_id && a->partition_base==b->partition_base && a->disc_bytes==b->disc_bytes &&
        !memcmp(a->raw_sha1,b->raw_sha1,20)&&!memcmp(a->sha1,b->sha1,20);
}
bool lr_doa3_cache_disable(void)
{
    LR_DSP_EXTERNAL_GUARD;
    if(!doa3_cache_quiet())return false;
    doa3_cache_unbind();doa3_cache.state.flags&=~LR_DOA3_CACHE_RESERVED;
    doa3_cache.state.physical_base=doa3_cache.state.allocation_size=0;
    doa3_cache.state.version=LR_DOA3_CACHE_VERSION;doa3_cache.epoch++;return true;
}
bool lr_doa3_cache_configure(bool enabled)
{
    LR_DSP_EXTERNAL_GUARD;
    if(!lr_doa3_cache_disable())return false;
    memset(&doa3_cache.state,0,sizeof(doa3_cache.state));
    doa3_cache.state.version=LR_DOA3_CACHE_VERSION;doa3_cache.blk=NULL;
    if(!enabled)return true;
    BlockBackend *blk;
    QTAILQ_FOREACH(blk,&lr_disks,link) {
        LRDoa3CacheState state;uint32_t first,bytes;
        if(!doa3_cache_identity(blk,&state)||!doa3_cache_title(blk)||
           !doa3_cache_file(blk,"loadfile.afs",&first,&bytes))continue;
        doa3_cache.state=state;doa3_cache.blk=blk;doa3_cache.media_id=blk->media_id;
        doa3_cache.first=first;doa3_cache.count=bytes/2048+(bytes%2048!=0);return true;
    }
    return false;
}
static void doa3_cache_header(const LRDoa3CacheState *s,uint8_t header[128],uint32_t mapping)
{
    memset(header,0,128);memcpy(header,"DOA3XRAM",8);
    doa3_sector_put32(header+8,s->version);doa3_sector_put32(header+12,s->physical_base);
    doa3_sector_put32(header+16,s->allocation_size);doa3_sector_put32(header+20,s->profile_id);
    for(unsigned i=0;i<8;i++){header[24+i]=(uint8_t)(s->partition_base>>(8*i));header[32+i]=(uint8_t)(s->disc_bytes>>(8*i));}
    memcpy(header+40,s->raw_sha1,20);memcpy(header+60,s->sha1,20);
    doa3_sector_put32(header+80,doa3_cache.first);doa3_sector_put32(header+84,doa3_cache.count);
    doa3_sector_put32(header+DOA3_SECTOR_MAP_OFFSET,mapping);
}
static bool doa3_cache_bind(const LRDoa3CacheState *state,bool restore)
{
    if(!doa3_cache_quiet()||!doa3_cache_extent(state->physical_base,state->allocation_size))return false;
    hwaddr offset,length=state->allocation_size;
    MemoryRegion *mr=address_space_translate(&address_space_memory,state->physical_base,&offset,&length,true,MEMTXATTRS_UNSPECIFIED);
    if(!memory_region_is_ram(mr)||memory_region_is_rom(mr)||memory_region_is_ram_device(mr)||
       memory_region_size(mr)!=0x08000000||offset!=state->physical_base||
       offset+state->allocation_size>0x08000000||length<state->allocation_size)return false;
    doa3_cache_unbind();memory_region_ref(mr);doa3_cache.mr=mr;doa3_cache.mr_offset=offset;
    if(state->flags&LR_DOA3_CACHE_RAW_NATIVE)return true; /* Existing mapped ISO always wins. */
    uint8_t *guest=(uint8_t*)memory_region_get_ram_ptr(mr)+offset;
    lr_dsp_ownership_callback(NULL,mr,offset,DOA3_SECTOR_META,!restore);
    uint32_t mapping=restore?doa3_sector_u32(guest+DOA3_SECTOR_MAP_OFFSET):DOA3_SECTOR_MAP_FOLD;
    if(!doa3_sector_mapping_valid(mapping))return false;
    uint8_t header[128];doa3_cache_header(state,header,mapping);
    bool ok=doa3_sector_bind(&doa3_cache.core,guest,
                            state->allocation_size,doa3_cache.first,doa3_cache.count,header,restore);
    if(ok&&!restore)memory_region_set_dirty(mr,offset,DOA3_SECTOR_META);
    return ok;
}
bool lr_doa3_cache_backend_eligible(void)
{
    return (doa3_cache.state.flags&LR_DOA3_CACHE_CHD)&&doa3_cache.blk&&
        doa3_cache.blk->media_id==doa3_cache.media_id;
}
bool lr_doa3_cache_register(uint32_t base,uint32_t length)
{
    LR_DSP_EXTERNAL_GUARD;
    if(!(doa3_cache.state.flags&LR_DOA3_CACHE_CONFIGURED)||!doa3_cache.blk||
       doa3_cache.media_id!=doa3_cache.blk->media_id||!doa3_cache_extent(base,length))return false;
    LRDoa3CacheState state=doa3_cache.state;state.flags|=LR_DOA3_CACHE_RESERVED;
    state.physical_base=base;state.allocation_size=length;
    if(!doa3_cache_bind(&state,false))return false;
    doa3_cache.state=state;return true;
}
bool lr_doa3_cache_state(LRDoa3CacheState *state)
{
    if(!state||!doa3_cache_quiet()||
       (doa3_cache.blk&&doa3_cache.media_id!=doa3_cache.blk->media_id))return false;
    *state=doa3_cache.state;state->flags&=~LR_DOA3_CACHE_KERNEL_MM;
    state->version=LR_DOA3_CACHE_VERSION;return true;
}
bool lr_doa3_cache_compatible(const LRDoa3CacheState *state)
{
    LRDoa3CacheState live;
    if(!state||!lr_doa3_cache_state(&live)||state->version!=LR_DOA3_CACHE_VERSION ||
       state->flags&~(LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RESERVED|LR_DOA3_CACHE_RAW_NATIVE|LR_DOA3_CACHE_CHD|LR_DOA3_CACHE_KERNEL_MM))return false;
    if((state->flags&LR_DOA3_CACHE_KERNEL_MM) && !(state->flags&LR_DOA3_CACHE_CHD))return false;
    if(!doa3_cache_same_disc(state,&live))return false;
    if(state->flags&LR_DOA3_CACHE_RESERVED)return doa3_cache_extent(state->physical_base,state->allocation_size);
    return !state->physical_base&&!state->allocation_size;
}
bool lr_doa3_cache_restore(const LRDoa3CacheState *state)
{
    LR_DSP_EXTERNAL_GUARD;
    if(!lr_doa3_cache_compatible(state))return false;
    doa3_cache_unbind();doa3_cache.state=*state;
    doa3_cache.state.flags&=~LR_DOA3_CACHE_KERNEL_MM;doa3_cache.epoch++;
    if(!(state->flags&LR_DOA3_CACHE_RESERVED))return true;
    /* On bad tags, keep this allocation reserved and use the ordinary DVD. */
    return doa3_cache_bind(state,true);
}
static void doa3_cache_view_release(void *opaque)
{
    Doa3CacheView *v=opaque;assert(v->used);
    bool released=doa3_sector_release(&doa3_cache.core,v->slot,v->count);
    assert(released);(void)released;
    if(v->count2) {
        bool second_released=doa3_sector_release(&doa3_cache.core,v->slot2,v->count2);
        assert(second_released);(void)second_released;
    }
    v->used=false;
}
static void doa3_cache_media_changed(BlockBackend *blk)
{
    if(blk==doa3_cache.blk){doa3_cache.core.active=false;doa3_cache.epoch++;}
}
static bool doa3_cache_live(BlockBackend *blk)
{
    return doa3_cache.core.active && blk==doa3_cache.blk && blk->media_id==doa3_cache.media_id &&
        blk->m.chd && !blk->m.writable;
}
static void doa3_cache_miss_done(void *opaque,int ret)
{
    LR_DSP_EXTERNAL_GUARD;
    Doa3CacheMiss *m=opaque;
    if(!ret&&m->data&&m->epoch==doa3_cache.epoch&&m->media_id==m->blk->media_id&&doa3_cache_live(m->blk)&&
       doa3_sector_range(&doa3_cache.core,m->offset,m->size)) {
        size_t sectors=m->size/DOA3_SECTOR_BYTES;
        for(size_t i=0;i<sectors;) {
            unsigned slot=doa3_sector_slot(&doa3_cache.core,m->offset/DOA3_SECTOR_BYTES+i);
            size_t span=doa3_sector_span(&doa3_cache.core,m->offset/DOA3_SECTOR_BYTES+i,sectors-i);
            size_t end=i+span;
            /* Tags can be DSP-owned guest RAM. Read ownership precedes every
             * comparison; never span the direct-map wrap in one notification. */
            lr_dsp_ownership_callback(NULL,doa3_cache.mr,
                doa3_cache.mr_offset+DOA3_SECTOR_TAGS+slot*4,span*4,false);
            while(i<end) {
                uint32_t expected=(uint32_t)(m->offset/DOA3_SECTOR_BYTES+i+1);
                if(doa3_cache.core.pins[slot] ||
                   doa3_sector_u32(doa3_sector_tag(&doa3_cache.core,slot))==expected) {i++;slot++;continue;}
                unsigned run=1;
                while(i+run<end && !doa3_cache.core.pins[slot+run] &&
                    doa3_sector_u32(doa3_sector_tag(&doa3_cache.core,slot+run))!=expected+run)run++;
                hwaddr tags=doa3_cache.mr_offset+DOA3_SECTOR_TAGS+slot*4;
                hwaddr payload=doa3_cache.mr_offset+DOA3_SECTOR_META+slot*DOA3_SECTOR_BYTES;
                lr_dsp_ownership_callback(NULL,doa3_cache.mr,tags,run*4,true);
                lr_dsp_ownership_callback(NULL,doa3_cache.mr,payload,run*DOA3_SECTOR_BYTES,true);
                doa3_sector_fill(&doa3_cache.core,m->offset+i*DOA3_SECTOR_BYTES,
                    (const uint8_t*)m->data+i*DOA3_SECTOR_BYTES,run*DOA3_SECTOR_BYTES);
                memory_region_set_dirty(doa3_cache.mr,tags,run*4);
                memory_region_set_dirty(doa3_cache.mr,payload,run*DOA3_SECTOR_BYTES);
                i+=run;slot+=run;
            }
        }
    }
    *m->out_data=m->data;*m->out_owner=m->owner;
    BlockCompletionFunc *cb=m->cb;void *arg=m->opaque;m->used=false;
    cb(arg,ret);
}
BlockAIOCB *lr_disk_aio_read_view(BlockBackend *blk,int64_t offset,size_t size,
                                 const void **data,void **owner,BlockCompletionFunc *cb,void *opaque)
{
    /* No branch into guest metadata, copies or view tokens for mapped ISO. */
    if(!doa3_cache_live(blk)||offset<0||!doa3_sector_range(&doa3_cache.core,offset,size))
        return lr_disk_aio_read_view_uncached(blk,offset,size,data,owner,cb,opaque);
    LR_DSP_EXTERNAL_GUARD;
    for(unsigned i=0;i<LR_DISK_REQS;i++)if(!doa3_cache.views[i].used) {
        unsigned slot,count;
        unsigned first=doa3_sector_slot(&doa3_cache.core,offset/DOA3_SECTOR_BYTES);
        unsigned sectors=(unsigned)(size/DOA3_SECTOR_BYTES);
        if(doa3_sector_span(&doa3_cache.core,offset/DOA3_SECTOR_BYTES,sectors)!=sectors)break;
        lr_dsp_ownership_callback(NULL,doa3_cache.mr,
            doa3_cache.mr_offset+DOA3_SECTOR_TAGS+first*4,sectors*4,false);
        const uint8_t *hit=doa3_sector_acquire(&doa3_cache.core,offset,size,&slot,&count);
        if(!hit)break;
        lr_dsp_ownership_callback(NULL,doa3_cache.mr,
            doa3_cache.mr_offset+DOA3_SECTOR_META+slot*DOA3_SECTOR_BYTES,size,false);
        Doa3CacheView *v=&doa3_cache.views[i];*v=(Doa3CacheView){.owner={doa3_cache_view_release},.slot=slot,.count=count,.used=true};
        *data=hit;*owner=v;return lr_disk_submit(blk,0,cb,opaque);
    }
    for(unsigned i=0;i<LR_DISK_REQS;i++)if(!doa3_cache.misses[i].used) {
        Doa3CacheMiss *m=&doa3_cache.misses[i];*m=(Doa3CacheMiss){.out_data=data,.out_owner=owner,.cb=cb,.opaque=opaque,
            .blk=blk,.media_id=blk->media_id,.epoch=doa3_cache.epoch,.offset=offset,.size=size,.used=true};
        BlockAIOCB *acb=lr_disk_aio_read_view_uncached(blk,offset,size,&m->data,&m->owner,doa3_cache_miss_done,m);
        if(acb)return acb;
        m->used=false;break;
    }
    return lr_disk_aio_read_view_uncached(blk,offset,size,data,owner,cb,opaque);
}

/* Cache source RAM must never alias a PRD destination. Translate the complete
 * SG before acquiring a cache view; no guest destination map is borrowed. */
bool lr_doa3_cache_mapped_destination_safe(void *host,size_t bytes)
{
    if(!doa3_cache.mr||!bytes)return true;
    uintptr_t begin=(uintptr_t)memory_region_get_ram_ptr(doa3_cache.mr)+doa3_cache.mr_offset;
    uintptr_t p=(uintptr_t)host;
    if(bytes>UINTPTR_MAX-p)return false;
    bool overlap=p<begin+DOA3_SECTOR_EXTENT && begin<p+bytes;
    if(overlap){doa3_cache.core.active=false;doa3_cache.epoch++;}
    return !overlap || !doa3_cache.core.loans;
}
bool lr_doa3_cache_is_composite(void *owner)
{
    if(!doa3_cache.mr)return false;
    for(unsigned i=0;i<LR_DISK_REQS;i++)if(owner==&doa3_cache.views[i])
        return doa3_cache.views[i].used&&doa3_cache.views[i].count2;
    return false;
}
const void *lr_doa3_cache_read_slice(void *owner,const void *data,size_t position,size_t *bytes)
{
    if(!data||!bytes||!*bytes)return NULL;
    if(doa3_cache.mr)for(unsigned i=0;i<LR_DISK_REQS;i++) {
        Doa3CacheView *v=&doa3_cache.views[i];
        if(owner!=v)continue;
        if(!v->used||!doa3_cache.core.guest||!v->count||v->slot>=DOA3_SECTOR_SLOTS||
           v->count>DOA3_SECTOR_SLOTS-v->slot||v->slot2>=DOA3_SECTOR_SLOTS||
           v->count2>DOA3_SECTOR_SLOTS-v->slot2)return NULL;
        const uint8_t *first=doa3_cache.core.guest+DOA3_SECTOR_META+v->slot*DOA3_SECTOR_BYTES;
        size_t first_bytes=v->count*DOA3_SECTOR_BYTES,total=first_bytes+v->count2*DOA3_SECTOR_BYTES;
        if(data!=first||position>=total||*bytes>total-position)return NULL;
        if(position<first_bytes) {
            if(*bytes>first_bytes-position)*bytes=first_bytes-position;
            return first+position;
        }
        size_t second_offset=position-first_bytes;
        return doa3_cache.core.guest+DOA3_SECTOR_META+v->slot2*DOA3_SECTOR_BYTES+second_offset;
    }
    if(position>UINTPTR_MAX-(uintptr_t)data)return NULL;
    return (const uint8_t*)data+position;
}
static BlockAIOCB *doa3_cache_dma_composite(BlockBackend *blk,int64_t offset,size_t size,
    const void **data,void **owner,BlockCompletionFunc *cb,void *opaque)
{
    if(offset<0||size>LR_CHD_MAX_READ||!doa3_cache_live(blk)||
       !doa3_sector_range(&doa3_cache.core,offset,size))return NULL;
    uint64_t sector=(uint64_t)offset/DOA3_SECTOR_BYTES;
    size_t sectors=size/DOA3_SECTOR_BYTES,span=doa3_sector_span(&doa3_cache.core,sector,sectors);
    if(span==sectors||doa3_sector_span(&doa3_cache.core,sector+span,sectors-span)!=sectors-span)return NULL;
    LR_DSP_EXTERNAL_GUARD;
    for(unsigned i=0;i<LR_DISK_REQS;i++)if(!doa3_cache.views[i].used) {
        unsigned slot=doa3_sector_slot(&doa3_cache.core,sector),count,slot2,count2;
        lr_dsp_ownership_callback(NULL,doa3_cache.mr,
            doa3_cache.mr_offset+DOA3_SECTOR_TAGS+slot*4,span*4,false);
        const uint8_t *first=doa3_sector_acquire(&doa3_cache.core,offset,span*DOA3_SECTOR_BYTES,&slot,&count);
        if(!first)return NULL;
        slot2=doa3_sector_slot(&doa3_cache.core,sector+span);
        lr_dsp_ownership_callback(NULL,doa3_cache.mr,
            doa3_cache.mr_offset+DOA3_SECTOR_TAGS+slot2*4,(sectors-span)*4,false);
        const uint8_t *second=doa3_sector_acquire(&doa3_cache.core,offset+span*DOA3_SECTOR_BYTES,
            size-span*DOA3_SECTOR_BYTES,&slot2,&count2);
        if(!second) {
            bool rolled_back=doa3_sector_release(&doa3_cache.core,slot,count);
            assert(rolled_back);(void)rolled_back;return NULL;
        }
        lr_dsp_ownership_callback(NULL,doa3_cache.mr,
            doa3_cache.mr_offset+DOA3_SECTOR_META+slot*DOA3_SECTOR_BYTES,span*DOA3_SECTOR_BYTES,false);
        lr_dsp_ownership_callback(NULL,doa3_cache.mr,
            doa3_cache.mr_offset+DOA3_SECTOR_META+slot2*DOA3_SECTOR_BYTES,size-span*DOA3_SECTOR_BYTES,false);
        Doa3CacheView *v=&doa3_cache.views[i];
        *v=(Doa3CacheView){.owner={doa3_cache_view_release},.slot=slot,.count=count,
                            .slot2=slot2,.count2=count2,.used=true};
        *data=first;*owner=v;return lr_disk_submit(blk,0,cb,opaque);
    }
    return NULL;
}
BlockAIOCB *lr_disk_aio_read_view_dma(BlockBackend *blk,int64_t offset,size_t size,
    const void **data,void **owner,BlockCompletionFunc *cb,void *opaque,QEMUSGList *sg)
{
    *data=NULL;*owner=NULL;
    if(doa3_cache.mr && (doa3_cache.core.active||doa3_cache.core.loans)) {
        bool overlap=false;
        if(!sg||sg->nsg<1)return lr_disk_submit(blk,-EINVAL,cb,opaque);
        for(int i=0;i<sg->nsg;i++) {
            uint64_t address=sg->sg[i].base,left=sg->sg[i].len;
            if(left>UINT64_MAX-address)return lr_disk_submit(blk,-EINVAL,cb,opaque);
            while(left) {
                hwaddr mapped,n=left;
                MemoryRegion *mr=address_space_translate(sg->as,address,&mapped,&n,true,MEMTXATTRS_UNSPECIFIED);
                if(!n)return lr_disk_submit(blk,-EINVAL,cb,opaque);
                if(n>left)n=left;
                if(mr==doa3_cache.mr && mapped<doa3_cache.mr_offset+DOA3_SECTOR_EXTENT &&
                   (mapped>=doa3_cache.mr_offset || n>doa3_cache.mr_offset-mapped))overlap=true;
                address+=n;left-=n;
            }
        }
        if(overlap) {
            doa3_cache.core.active=false;doa3_cache.epoch++;
            if(doa3_cache.core.loans)return lr_disk_submit(blk,-EBUSY,cb,opaque);
            return lr_disk_aio_read_view_uncached(blk,offset,size,data,owner,cb,opaque);
        }
    }
    BlockAIOCB *composite=doa3_cache_dma_composite(blk,offset,size,data,owner,cb,opaque);
    return composite?composite:lr_disk_aio_read_view(blk,offset,size,data,owner,cb,opaque);
}
