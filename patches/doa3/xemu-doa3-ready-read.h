/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_READY_READ_H
#define XEMU_DOA3_READY_READ_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
/* Exact bounded transport/LE primitives extracted from the private planner.
 * No source admission, guest ownership, allocation or write policy. A valid
 * non-NULL read callback/output remains the caller contract. */
typedef bool (*Doa3ReadyRead)(void*,uint32_t,void*,unsigned);
static inline uint32_t doa3_ready_u32(const uint8_t*p)
{return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static inline bool doa3_ready_read(Doa3ReadyRead r,void*o,uint32_t a,void*p,unsigned n)
{return n && a<=UINT32_MAX-(n-1) && r(o,a,p,n);}
static inline bool doa3_ready_word(Doa3ReadyRead r,void*o,uint32_t a,unsigned n,uint32_t*v)
{uint8_t b[4]={0};if(n>4||!doa3_ready_read(r,o,a,b,n))return false;*v=doa3_ready_u32(b);return true;}
#endif
