/*
 * What of its block of constants a SPIR-V module reads
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_SPV_READS_H
#define HW_XBOX_NV2A_PGRAPH_SPV_READS_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define SPV_READS 12

/* Ascending, apart, multiples of 16 bytes but for the block's end */
typedef struct SpvReads {
    unsigned n;
    struct {
        uint32_t at, bytes;
    } r[SPV_READS];
} SpvReads;

/* The parts of the module's one uniform block, size bytes long, that it can
 * read: those it names, and all of an array or of the block where it is not
 * plain which. A few it does not read may be among them, never the other way
 * round. */
void spv_block_reads(const uint32_t *words, size_t num_words, size_t size,
                     SpvReads *out);

/* Without these bytes, which a shader that can read them does not for now:
 * whole units of 16 of them. Stays as it is where that takes more ranges than
 * there is room for. */
void spv_reads_without(SpvReads *reads, size_t at, size_t bytes);

/* Most ranges are a matrix or two: no calls for those, 16 bytes at a time */
#define SPV_READS_SHORT 256

/* The block's bytes that count, from one place to another */
static inline void spv_reads_copy(const SpvReads *reads, void *to,
                                  const void *from)
{
    unsigned i;

    for (i = 0; i < reads->n; i++) {
        uint8_t *t = (uint8_t *)to + reads->r[i].at;
        const uint8_t *f = (const uint8_t *)from + reads->r[i].at;
        size_t bytes = reads->r[i].bytes, k;

        if (bytes > SPV_READS_SHORT || bytes % 16) {
            memcpy(t, f, bytes);
            continue;
        }
        for (k = 0; k < bytes; k += 16) {
            memcpy(t + k, f + k, 16);
        }
    }
}

/* Whether any of these bytes of the block counts */
static inline int spv_reads_any(const SpvReads *reads, size_t at, size_t bytes)
{
    unsigned i;

    for (i = 0; i < reads->n; i++) {
        if (at < (size_t)reads->r[i].at + reads->r[i].bytes &&
            at + bytes > reads->r[i].at) {
            return 1;
        }
    }
    return 0;
}

#endif
