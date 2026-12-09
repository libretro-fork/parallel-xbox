/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_SECTOR_CACHE_CORE_H
#define XEMU_DOA3_SECTOR_CACHE_CORE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define DOA3_SECTOR_BYTES 2048u
#define DOA3_SECTOR_SLOTS 8192u
#define DOA3_SECTOR_META 65536u
#define DOA3_SECTOR_TAGS 256u
#define DOA3_SECTOR_MAP_OFFSET 88u
#define DOA3_SECTOR_MAP_DIRECT 0u
#define DOA3_SECTOR_MAP_FOLD UINT32_C(0x314d3146)
#define DOA3_SECTOR_MAP_INVALID UINT32_MAX
#define DOA3_SECTOR_EXTENT (DOA3_SECTOR_META + DOA3_SECTOR_SLOTS * DOA3_SECTOR_BYTES)
typedef struct Doa3SectorCore {
    uint8_t *guest;
    uint16_t pins[DOA3_SECTOR_SLOTS];
    unsigned loans;
    uint32_t first, count, mapping;
    bool active;
} Doa3SectorCore;
static inline uint32_t doa3_sector_u32(const uint8_t *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static inline void doa3_sector_put32(uint8_t *p,uint32_t v)
{for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static inline bool doa3_sector_mapping_valid(uint32_t mapping)
{return mapping==DOA3_SECTOR_MAP_DIRECT||mapping==DOA3_SECTOR_MAP_FOLD;}
static inline unsigned doa3_sector_slot(const Doa3SectorCore *c,uint64_t sector)
{
 if(c->mapping==DOA3_SECTOR_MAP_DIRECT)return (unsigned)sector&(DOA3_SECTOR_SLOTS-1);
 uint32_t block=(uint32_t)(sector>>9);block^=block>>16;block^=block>>8;block^=block>>4;
 return (unsigned)((block&15)*512+(sector&511));
}
/* Even adjacent folded block slots are separate borrow domains. */
static inline size_t doa3_sector_span(const Doa3SectorCore *c,uint64_t sector,size_t n)
{
 size_t left=c->mapping==DOA3_SECTOR_MAP_FOLD?512-(sector&511):DOA3_SECTOR_SLOTS-(sector&(DOA3_SECTOR_SLOTS-1));
 return n<left?n:left;
}
static inline bool doa3_sector_range(const Doa3SectorCore *c,uint64_t offset,size_t size)
{
    return c->active && doa3_sector_mapping_valid(c->mapping) && size && !(offset%DOA3_SECTOR_BYTES) &&
        !(size%DOA3_SECTOR_BYTES) && offset/DOA3_SECTOR_BYTES>=c->first &&
        offset/DOA3_SECTOR_BYTES-c->first<c->count &&
        size/DOA3_SECTOR_BYTES<=c->count-(offset/DOA3_SECTOR_BYTES-c->first);
}
static inline uint8_t *doa3_sector_tag(Doa3SectorCore *c,unsigned slot)
{return c->guest+DOA3_SECTOR_TAGS+slot*4;}
static inline bool doa3_sector_bind(Doa3SectorCore *c,uint8_t *guest,size_t bytes,
                                   uint32_t first,uint32_t count,
                                   const uint8_t identity[128],bool restore)
{
    if(c->loans)return false;
    c->active=false;c->guest=NULL;c->mapping=DOA3_SECTOR_MAP_INVALID;
    if(!guest||!identity||bytes!=DOA3_SECTOR_EXTENT||!count||first>UINT32_MAX-count)return false;
    uint32_t mapping=doa3_sector_u32(identity+DOA3_SECTOR_MAP_OFFSET);
    if(!doa3_sector_mapping_valid(mapping))return false;
    Doa3SectorCore selected={.mapping=mapping};
    if(restore) {
        if(memcmp(guest,identity,128))return false;
        for(unsigned slot=0;slot<DOA3_SECTOR_SLOTS;slot++) {
            uint32_t tag=doa3_sector_u32(guest+DOA3_SECTOR_TAGS+slot*4);
            if(tag && (tag-1<first || tag-1-first>=count || doa3_sector_slot(&selected,tag-1)!=slot))return false;
        }
    } else {
        memset(guest,0,DOA3_SECTOR_META);
        memcpy(guest,identity,128);
    }
    memset(c->pins,0,sizeof(c->pins));c->guest=guest;c->first=first;c->count=count;c->mapping=mapping;c->active=true;return true;
}
/* Caller owns a fixed-size view token. A miss does not alter pins or tags. */
static inline const uint8_t *doa3_sector_acquire(Doa3SectorCore *c,uint64_t offset,
                                               size_t size,unsigned *slot,unsigned *count)
{
    if(!doa3_sector_range(c,offset,size))return NULL;
    uint64_t sector=offset/DOA3_SECTOR_BYTES;
    unsigned first=doa3_sector_slot(c,sector),n=(unsigned)(size/DOA3_SECTOR_BYTES);
    if(doa3_sector_span(c,sector,n)!=n)return NULL;
    for(unsigned i=0;i<n;i++)if(c->pins[first+i]==UINT16_MAX ||
        doa3_sector_u32(doa3_sector_tag(c,first+i))!=sector+i+1)return NULL;
    for(unsigned i=0;i<n;i++)c->pins[first+i]++;
    c->loans++;*slot=first;*count=n;
    return c->guest+DOA3_SECTOR_META+first*DOA3_SECTOR_BYTES;
}
static inline bool doa3_sector_release(Doa3SectorCore *c,unsigned slot,unsigned count)
{
    if(!c->loans||!count||slot>=DOA3_SECTOR_SLOTS||count>DOA3_SECTOR_SLOTS-slot)return false;
    for(unsigned i=0;i<count;i++)if(!c->pins[slot+i])return false;
    for(unsigned i=0;i<count;i++)c->pins[slot+i]--;
    c->loans--;return true;
}
static inline void doa3_sector_fill(Doa3SectorCore *c,uint64_t offset,const void *data,size_t size)
{
    if(!doa3_sector_range(c,offset,size)||!data)return;
    uint64_t sector=offset/DOA3_SECTOR_BYTES;const uint8_t *src=data;
    for(size_t i=0;i<size/DOA3_SECTOR_BYTES;i++,sector++) {
        unsigned slot=doa3_sector_slot(c,sector);
        if(c->pins[slot])continue;
        /* Invalidate, copy, then publish. Pinned payloads are never overwritten. */
        doa3_sector_put32(doa3_sector_tag(c,slot),0);
        memcpy(c->guest+DOA3_SECTOR_META+slot*DOA3_SECTOR_BYTES,src+i*DOA3_SECTOR_BYTES,DOA3_SECTOR_BYTES);
        doa3_sector_put32(doa3_sector_tag(c,slot),(uint32_t)sector+1);
    }
}
static inline bool doa3_sector_disable(Doa3SectorCore *c)
{if(c->loans)return false;c->active=false;c->guest=NULL;c->mapping=DOA3_SECTOR_MAP_INVALID;return true;}
#endif
