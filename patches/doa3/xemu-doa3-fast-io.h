/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_FAST_IO_H
#define XEMU_DOA3_FAST_IO_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define DOA3_STARTUP_ENTRY UINT32_C(0x1651a5)
static inline uint32_t doa3_startup_u32(const uint8_t *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
/* Exact USA executable profile shared by disc probe and entry-time guard. */
static inline uint32_t doa3_startup_probe(const uint8_t *h,size_t n,
                                         const uint8_t *c,size_t cn)
{
    return n>=0x178 && cn>=0x1dc && doa3_startup_u32(h)==0x48454258 &&
        doa3_startup_u32(h+0x104)==0x10000 && doa3_startup_u32(h+0x108)==0xa3c &&
        doa3_startup_u32(h+0x10c)==0xc21500 && doa3_startup_u32(h+0x118)==0x10178 &&
        doa3_startup_u32(c+8)==0x54430001 &&
        (doa3_startup_u32(h+0x128)==0xa8ea060e ||
         doa3_startup_u32(h+0x128)==DOA3_STARTUP_ENTRY) ? DOA3_STARTUP_ENTRY : 0;
}
void xemu_doa3_fast_io_configure(bool enabled);
#endif
