/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Native-call postcondition validation. Metadata only; no guest writes. */
#ifndef NONMOTION_TERMINAL_POST_H
#define NONMOTION_TERMINAL_POST_H
#include "xemu-doa3-file-objects.h"

typedef struct {
    uint8_t U[0x138], M[0x40], O[8], F[0x14c], B[0x30], depth[4];
} NmTerminalMetadata;

/* Caller supplies fresh canonical ownership/source proof at each boundary.
 * No physical pointers, payloads, or memory-region loans survive this read. */
static inline bool nm_terminal_capture(NonmotionRead read, void *opaque,
    const NonmotionObjectChain *chain, NmTerminalMetadata *out)
{
    NmTerminalMetadata value;
    if (!read || !chain || !out) return false;
    if (!nmc_pool(chain->U, 0xc07a40, 0xc08dc0, 0x138) ||
        !nmc_pool(chain->M, 0xc05ac0, 0xc064c0, 0x40) ||
        !nmc_pool(chain->O, 0xb24ff0, 0xb25130, 8) ||
        !nmc_pool(chain->F, 0xbfa920, 0xbfdd00, 0x14c)) return false;
    uint8_t pointer[4];
    if (!read(opaque, chain->M + 4, pointer, 4)) return false;
    uint32_t buffer = nmc_u32(pointer);
    if (!nmc_pool(buffer, 0xc09500, 0xc0c500, 0x30)) return false;
    if (!read(opaque, chain->U, value.U, sizeof(value.U)) ||
        !read(opaque, chain->M, value.M, sizeof(value.M)) ||
        !read(opaque, chain->O, value.O, sizeof(value.O)) ||
        !read(opaque, chain->F, value.F, sizeof(value.F)) ||
        !read(opaque, buffer, value.B, sizeof(value.B)) ||
        !read(opaque, 0xb2562c, value.depth, sizeof(value.depth))) return false;
    if (nmc_u32(value.U + 4) != chain->M ||
        nmc_u32(value.U + 8) != buffer || nmc_u32(value.M + 4) != buffer ||
        nmc_u32(value.M + 8) != chain->O || nmc_u32(value.O) != chain->V ||
        nmc_u32(value.O + 4) != chain->F ||
        nmc_u32(value.F + 0x13c) != chain->F ||
        nmc_u32(value.F + 0x128) != chain->handle ||
        nmc_u32(value.B) != 0x3beeb8) return false;
    *out = value;
    return true;
}

static inline void nm_post_u32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(value >> (i * 8));
}

/* Source-proven INTEGER-ONLY terminal route: buffer ready publication comes
 * first, then middle completion. Upper publication/release has not run yet.
 * Caller separately binds an exact known asset profile; size alone grants no authority.
 * This validates final metadata, not instruction ordering or call authority. */
static inline bool nm_terminal_post_matches(const NmTerminalMetadata *before,
    const NmTerminalMetadata *after, uint32_t bytes)
{
    if (!before || !after || (bytes != 6144 && bytes != 8192 && bytes != 69632 && bytes != 77824 && bytes != 75776) ||
        before->M[0] != 1 || before->M[1] != 2 || before->M[2] != 1 ||
        before->M[3] || nmc_u32(before->M + 0x34) ||
        nmc_u32(before->M + 0x38) || nmc_u32(before->B + 0xc) ||
        nmc_u32(before->depth)) return false;
    NmTerminalMetadata expected = *before;
    nm_post_u32(expected.B + 0xc, bytes);
    nm_post_u32(expected.M + 0x34, bytes);
    expected.M[2] = 0;
    expected.M[1] = 3;
    expected.M[3] = 0;
    return !memcmp(&expected, after, sizeof(expected));
}
#endif
