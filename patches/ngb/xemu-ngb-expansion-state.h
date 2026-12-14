/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_EXPANSION_STATE_H
#define XEMU_NGB_EXPANSION_STATE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
enum { NGB_XRAM_PREFIX_BYTES=120, NGB_XRAM_OUTER_VERSION=5,
       NGB_XRAM_MM_READY=1, NGB_XRAM_OWNED=2, NGB_XRAM_REDUCED=4,
       NGB_XRAM_COMMON_ACTIVE=8 };
typedef struct NgbExpansionState {
    uint32_t version,flags,profile,revision,physical,bytes;
    uint32_t bank,bank_bytes,common_slot;
    uint64_t disc_bytes,metadata_hash;
} NgbExpansionState;
static inline uint64_t ngb_xram_get(const uint8_t *p,unsigned n)
{uint64_t v=0;for(unsigned i=0;i<n;i++)v|=(uint64_t)p[i]<<(8*i);return v;}
static inline void ngb_xram_put(uint8_t *p,uint64_t v,unsigned n)
{for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(v>>(8*i));}
/* Claims only: kernel/source/PFN, native jobs and pointer-table attestation
 * remain mandatory runtime checks before save or CPU resume after restore.
 * No pending allocation or unsettled lower bank is representable here. */
static inline bool ngb_xram_valid(const NgbExpansionState *s)
{
 if(!s||s->version!=1||s->profile!=0x5443000d||s->revision!=5||
    !(s->flags&NGB_XRAM_MM_READY)||(s->flags&~15u)||!s->disc_bytes||
    s->disc_bytes>INT64_MAX||s->metadata_hash!=UINT64_C(0x74cdd83f90cc9683))return false;
 bool owned=s->flags&NGB_XRAM_OWNED,reduced=s->flags&NGB_XRAM_REDUCED;
 if(owned ? (s->bytes!=0xb0000||(s->physical&4095)||s->physical<0x04012000||
              s->physical>0x08000000-0xb0000) : (s->physical||s->bytes))return false;
 if(reduced&&!owned)return false;
 if((s->bank&4095)||s->bank<0x80000000||!s->bank_bytes||(s->bank_bytes&4095)||
    s->bank_bytes>0x2472000||s->bank>0x84000000-s->bank_bytes||
    (reduced&&s->bank_bytes!=0x23c3000))return false;
 if(s->flags&NGB_XRAM_COMMON_ACTIVE) {
  if(!reduced||!s->common_slot||s->common_slot>255)return false;
 } else if(s->common_slot)return false;
 return true;
}
static inline bool ngb_xram_encode(uint8_t *b,size_t n,const NgbExpansionState *s)
{
 if(!b||n<NGB_XRAM_PREFIX_BYTES||!ngb_xram_valid(s))return false;
 memset(b,0,NGB_XRAM_PREFIX_BYTES);memcpy(b,"NGBXRAM1",8);
 const uint32_t v[]={s->version,s->flags,s->profile,s->revision,s->physical,s->bytes,
                     s->bank,s->bank_bytes,s->common_slot,128};
 for(unsigned i=0;i<10;i++)ngb_xram_put(b+8+4*i,v[i],4);
 ngb_xram_put(b+48,s->disc_bytes,8);ngb_xram_put(b+56,s->metadata_hash,8);return true;
}
static inline bool ngb_xram_decode(const uint8_t *b,size_t n,NgbExpansionState *out)
{
 if(!b||!out||n<NGB_XRAM_PREFIX_BYTES||memcmp(b,"NGBXRAM1",8)||ngb_xram_get(b+44,4)!=128)return false;
 for(unsigned i=64;i<NGB_XRAM_PREFIX_BYTES;i++)if(b[i])return false;
 NgbExpansionState s={0};
 s.version=ngb_xram_get(b+8,4);s.flags=ngb_xram_get(b+12,4);
 s.profile=ngb_xram_get(b+16,4);s.revision=ngb_xram_get(b+20,4);
 s.physical=ngb_xram_get(b+24,4);s.bytes=ngb_xram_get(b+28,4);
 s.bank=ngb_xram_get(b+32,4);s.bank_bytes=ngb_xram_get(b+36,4);s.common_slot=ngb_xram_get(b+40,4);
 s.disc_bytes=ngb_xram_get(b+48,8);s.metadata_hash=ngb_xram_get(b+56,8);
 if(!ngb_xram_valid(&s))return false;
 *out=s;return true;
}
static inline bool ngb_xram_layout(unsigned version,unsigned prefix,uint64_t stream,
 const uint8_t *data,size_t size,bool enabled,bool actual128,uint64_t disc_bytes,
 size_t *at,NgbExpansionState *out)
{
 NgbExpansionState s;
 if(!at||!out||!enabled||!actual128||version!=NGB_XRAM_OUTER_VERSION||
    prefix!=NGB_XRAM_PREFIX_BYTES||!stream||size<40+NGB_XRAM_PREFIX_BYTES||
    stream>size-40-NGB_XRAM_PREFIX_BYTES||
    !ngb_xram_decode(data?data+40:NULL,size-40,&s)||s.disc_bytes!=disc_bytes)return false;
 *at=40+NGB_XRAM_PREFIX_BYTES;*out=s;return true;
}
#endif
