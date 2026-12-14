/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_EMPTY_MM_STATE_H
#define XEMU_NGB_EMPTY_MM_STATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>

/* A distinct kernel-only state. It declares an empty private pool, never an
 * enabled asset policy, allocated motion role or optical cache. The actual
 * canonical source/code/PDE/full-pool proof is mandatory after RAM restore. */
enum { NGB_EMPTY_MM_OUTER_VERSION=6, NGB_EMPTY_MM_PREFIX_BYTES=80,
       NGB_EMPTY_MM_NONE=0, NGB_EMPTY_MM_XISO=1 };
#define NGB_EMPTY_MM_KERNEL_PROFILE UINT32_C(0x584d0001)
typedef struct NgbEmptyMmState {
    uint32_t version,media_kind,title_id,certificate_bytes;
    uint64_t disc_bytes,partition_base,xbe_bytes,media_tag;
} NgbEmptyMmState;
static inline uint64_t ngb_empty_mm_get(const uint8_t *p,unsigned n)
{uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static inline void ngb_empty_mm_put(uint8_t *p,uint64_t v,unsigned n)
{for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
static inline bool ngb_empty_mm_valid(const NgbEmptyMmState *s)
{
    if(!s||s->version!=1)return false;
    if(s->media_kind==NGB_EMPTY_MM_NONE)
        return !s->title_id&&!s->certificate_bytes&&!s->disc_bytes&&
               !s->partition_base&&!s->xbe_bytes&&!s->media_tag;
    return s->media_kind==NGB_EMPTY_MM_XISO&&s->disc_bytes>=0x10800&&
        s->partition_base<=INT64_MAX&&s->disc_bytes<=(uint64_t)INT64_MAX-s->partition_base&&
        s->xbe_bytes>=0x178&&s->xbe_bytes<=s->disc_bytes&&
        s->certificate_bytes>=16&&s->certificate_bytes<=4096&&s->media_tag;
}
static inline bool ngb_empty_mm_same_media(const NgbEmptyMmState *a,const NgbEmptyMmState *b)
{
    return ngb_empty_mm_valid(a)&&ngb_empty_mm_valid(b)&&
        a->media_kind==b->media_kind&&a->title_id==b->title_id&&
        a->certificate_bytes==b->certificate_bytes&&a->disc_bytes==b->disc_bytes&&
        a->partition_base==b->partition_base&&a->xbe_bytes==b->xbe_bytes&&a->media_tag==b->media_tag;
}
static inline bool ngb_empty_mm_encode(uint8_t *b,size_t n,const NgbEmptyMmState *s)
{
    if(!b||n<NGB_EMPTY_MM_PREFIX_BYTES||!ngb_empty_mm_valid(s))return false;
    uint8_t proposed[NGB_EMPTY_MM_PREFIX_BYTES]={0};memcpy(proposed,"XBOXMM01",8);
    const uint32_t words[]={s->version,NGB_EMPTY_MM_KERNEL_PROFILE,128,
                            s->media_kind,s->title_id,s->certificate_bytes};
    for(unsigned i=0;i<6;i++)ngb_empty_mm_put(proposed+8+i*4,words[i],4);
    const uint64_t wide[]={s->disc_bytes,s->partition_base,s->xbe_bytes,s->media_tag};
    for(unsigned i=0;i<4;i++)ngb_empty_mm_put(proposed+32+i*8,wide[i],8);
    ngb_empty_mm_put(proposed+64,1,4); /* Empty pool, no allocated asset roles. */
    memcpy(b,proposed,sizeof(proposed));return true;
}
static inline bool ngb_empty_mm_decode(const uint8_t *b,size_t n,NgbEmptyMmState *out)
{
    if(!b||!out||n<NGB_EMPTY_MM_PREFIX_BYTES||memcmp(b,"XBOXMM01",8)||
       ngb_empty_mm_get(b+12,4)!=NGB_EMPTY_MM_KERNEL_PROFILE||
       ngb_empty_mm_get(b+16,4)!=128||ngb_empty_mm_get(b+64,4)!=1)return false;
    for(unsigned i=68;i<NGB_EMPTY_MM_PREFIX_BYTES;i++)if(b[i])return false;
    NgbEmptyMmState s={0};
    s.version=ngb_empty_mm_get(b+8,4);s.media_kind=ngb_empty_mm_get(b+20,4);
    s.title_id=ngb_empty_mm_get(b+24,4);s.certificate_bytes=ngb_empty_mm_get(b+28,4);
    s.disc_bytes=ngb_empty_mm_get(b+32,8);s.partition_base=ngb_empty_mm_get(b+40,8);
    s.xbe_bytes=ngb_empty_mm_get(b+48,8);s.media_tag=ngb_empty_mm_get(b+56,8);
    if(!ngb_empty_mm_valid(&s))return false;
    *out=s;return true;
}
static inline bool ngb_empty_mm_layout(unsigned version,unsigned prefix,uint64_t stream,
    const uint8_t *data,size_t size,bool actual128,const NgbEmptyMmState *media,
    size_t *at,NgbEmptyMmState *out)
{
    NgbEmptyMmState proposed;
    if(!at||!out||!actual128||version!=NGB_EMPTY_MM_OUTER_VERSION||
       prefix!=NGB_EMPTY_MM_PREFIX_BYTES||!stream||size<40+NGB_EMPTY_MM_PREFIX_BYTES||
       stream>size-40-NGB_EMPTY_MM_PREFIX_BYTES||
       !ngb_empty_mm_decode(data?data+40:NULL,size-40,&proposed)||
       !ngb_empty_mm_same_media(&proposed,media))return false;
    *out=proposed;*at=40+NGB_EMPTY_MM_PREFIX_BYTES;return true;
}
#endif
