/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_EXPANSION_STATE_H
#define XEMU_DOA3_EXPANSION_STATE_H
#include <string.h>
#include <limits.h>
#include "xemu-doa3-sector-cache.h"
enum { DOA3_EXPANSION_STATE_BYTES = 88, DOA3_STATE_HEADER_BYTES = 40 };
static inline bool doa3_xram_uses_layout(uint32_t flags)
{
    return (flags & (LR_DOA3_CACHE_CONFIGURED | LR_DOA3_CACHE_CHD)) ==
                   (LR_DOA3_CACHE_CONFIGURED | LR_DOA3_CACHE_CHD);
}
static inline uint64_t doa3_xram_get(const uint8_t *p, unsigned n)
{
    uint64_t v=0; for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;
}
static inline void doa3_xram_put(uint8_t *p,uint64_t v,unsigned n)
{
    for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));
}
static inline bool doa3_xram_state_valid(const LRDoa3CacheState *s)
{
    if(!s)return false;
    unsigned kind=s->flags&(LR_DOA3_CACHE_RAW_NATIVE|LR_DOA3_CACHE_CHD);
    if(s->version!=LR_DOA3_CACHE_VERSION || s->profile_id!=0x54430001 ||
       !(s->flags&LR_DOA3_CACHE_CONFIGURED) || (s->flags&~31u) ||
       (kind!=LR_DOA3_CACHE_RAW_NATIVE && kind!=LR_DOA3_CACHE_CHD) || !s->disc_bytes ||
       s->partition_base>INT64_MAX || s->disc_bytes>(uint64_t)INT64_MAX-s->partition_base)
        return false;
    if((s->flags&LR_DOA3_CACHE_KERNEL_MM) && kind!=LR_DOA3_CACHE_CHD)return false;
    if(s->flags&LR_DOA3_CACHE_RESERVED) {
        if(!(s->flags&LR_DOA3_CACHE_KERNEL_MM) || kind!=LR_DOA3_CACHE_CHD || s->allocation_size!=LR_DOA3_CACHE_ALLOCATION ||
           (s->physical_base&4095) || s->physical_base<0x04000000 ||
           s->physical_base>0x08000000-LR_DOA3_CACHE_ALLOCATION)return false;
    } else if(s->physical_base || s->allocation_size)return false;
    unsigned raw=0,sha=0;
    for(unsigned i=0;i<20;i++){raw|=s->raw_sha1[i];sha|=s->sha1[i];}
    return kind==LR_DOA3_CACHE_CHD ? raw&&sha : !raw&&!sha;
}
static inline bool doa3_xram_state_encode(uint8_t *b,size_t n,const LRDoa3CacheState *s)
{
    if(!b || n<DOA3_EXPANSION_STATE_BYTES || !doa3_xram_state_valid(s))return false;
    memcpy(b,"DOA3XRAM",8);
    const uint32_t v[]={s->version,s->flags,s->physical_base,s->allocation_size,s->profile_id,128};
    for(unsigned i=0;i<6;i++)doa3_xram_put(b+8+4*i,v[i],4);
    doa3_xram_put(b+32,s->partition_base,8);doa3_xram_put(b+40,s->disc_bytes,8);
    memcpy(b+48,s->raw_sha1,20);memcpy(b+68,s->sha1,20);return true;
}
static inline bool doa3_xram_state_decode(const uint8_t *b,size_t n,LRDoa3CacheState *s)
{
    if(!b || !s || n<DOA3_EXPANSION_STATE_BYTES || memcmp(b,"DOA3XRAM",8) ||
       doa3_xram_get(b+28,4)!=128)return false;
    LRDoa3CacheState v={0};
    v.version=doa3_xram_get(b+8,4);v.flags=doa3_xram_get(b+12,4);
    v.physical_base=doa3_xram_get(b+16,4);v.allocation_size=doa3_xram_get(b+20,4);
    v.profile_id=doa3_xram_get(b+24,4);v.partition_base=doa3_xram_get(b+32,8);
    v.disc_bytes=doa3_xram_get(b+40,8);memcpy(v.raw_sha1,b+48,20);memcpy(v.sha1,b+68,20);
    if(!doa3_xram_state_valid(&v))return false;
    *s=v;return true;
}
/* Entire envelope/mode preflight; no live RAM, device or output-state mutation
 * on failure. Version1 remains byte-for-byte its historical stream offset. */
static inline bool doa3_xram_state_layout(unsigned version,unsigned reserved,
                                         uint64_t stream_len,const uint8_t *data,
                                         size_t size,bool configured,bool actual128,
                                         size_t *offset,LRDoa3CacheState *state)
{
    if(size<DOA3_STATE_HEADER_BYTES || !stream_len || !offset || !state)return false;
    size_t at=DOA3_STATE_HEADER_BYTES;
    LRDoa3CacheState v={0};
    if(version==1) {
        if(reserved || configured)return false;
    } else if(version==2) {
        if(!configured || !actual128 || reserved!=DOA3_EXPANSION_STATE_BYTES ||
           reserved>size-at || !data ||
           !doa3_xram_state_decode(data+at,reserved,&v))return false;
        at+=reserved;
    } else return false;
    if(stream_len>size-at)return false;
    *state=v;*offset=at;return true;
}
/* Mapped ISO has no expansion allocation or modified MM layout. Save it as
 * native v1, while retaining the typed, same-media RAW wrapper written by
 * f18983a when the currently configured backend is also native RAW. */
static inline bool doa3_xram_state_backend_layout(unsigned version,unsigned reserved,
                                         uint64_t stream_len,const uint8_t *data,
                                         size_t size,uint32_t live_flags,bool actual128,
                                         size_t *offset,LRDoa3CacheState *state)
{
    if(!offset || !state)return false;
    bool configured=doa3_xram_uses_layout(live_flags);
    bool raw=live_flags==(LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RAW_NATIVE);
    size_t at;LRDoa3CacheState v;
    if(!doa3_xram_state_layout(version,reserved,stream_len,data,size,
               configured||(version==2&&raw),actual128,&at,&v))return false;
    if(version==2&&!configured&&
       (!raw||v.flags!=(LR_DOA3_CACHE_CONFIGURED|LR_DOA3_CACHE_RAW_NATIVE)))return false;
    *offset=at;*state=v;return true;
}
#endif
