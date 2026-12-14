/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_SOURCE_GUARD_H
#define XEMU_NGB_SOURCE_GUARD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef bool (*NgbSourceRead)(void *,uint32_t,void *,size_t);
typedef struct NgbSourceSpan {
    uint32_t address,bytes;
    uint64_t hash;
    /* Zero means immutable. Otherwise exactly four zeroed bytes may be
     * normalized to this original operand for the committed bank layout. */
    uint32_t operand_offset,operand;
} NgbSourceSpan;

static inline bool ngb_source_match(NgbSourceRead read,void *opaque,
                                   const NgbSourceSpan *span,bool reduced)
{
    if(!read||!span||!span->bytes||span->bytes>4096||
       span->address>UINT32_MAX-span->bytes||
       (span->operand && (span->bytes<4||span->operand_offset>span->bytes-4)))
        return false;
    uint8_t bytes[64];uint64_t hash=UINT64_C(0xcbf29ce484222325);
    for(uint32_t at=0;at<span->bytes;) {
        size_t n=span->bytes-at;if(n>sizeof(bytes))n=sizeof(bytes);
        if(!read(opaque,span->address+at,bytes,n))return false;
        for(unsigned i=0;i<n;i++) {
            uint32_t offset=at+i;
            if(reduced&&span->operand&&offset>=span->operand_offset&&
               offset-span->operand_offset<4) {
                if(bytes[i])return false;
                bytes[i]=(uint8_t)(span->operand>>(8*(offset-span->operand_offset)));
            }
            hash=(hash^bytes[i])*UINT64_C(0x100000001b3);
        }
        at+=(uint32_t)n;
    }
    return hash==span->hash;
}
#endif
