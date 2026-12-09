/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_RETAIN_PAYLOAD_H
#define XEMU_DOA3_RETAIN_PAYLOAD_H
#include "xemu-doa3-retain-profiles.h"
#include <string.h>
#define DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES (DOA3_RETAIN_SLOT_BYTES / 32u)
static inline uint32_t doa3_retain_payload_word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static inline uint64_t doa3_retain_payload_hash(uint64_t h, uint8_t b)
{
    return (h ^ b) * UINT64_C(1099511628211);
}
/* Save/load only. All guest writers must be stopped throughout. Caller-owned
 * disposable scratch must not alias the image or outputs; no pointer is
 * retained. */
static inline bool doa3_retain_payload_overlap(const void *a, size_t an,
                                               const void *b, size_t bn)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y ? y - x < an : x - y < bn;
}
static inline bool
doa3_retain_payload_validate(Doa3RetainRead read, void *opaque, uint32_t base,
                             const Doa3RetainProfile *p, void *scratch,
                             size_t scratch_bytes, uint64_t *index_hash,
                             uint64_t *fixed_body_hash)
{
    uint8_t buf[256], rec[176], *bits = scratch;
    uint64_t source = UINT64_C(14695981039346656037), fixed = source,
             index = source;
    const Doa3RetainProfile *known;
    if (!read || !p || !scratch || !index_hash || !fixed_body_hash ||
        index_hash == fixed_body_hash ||
        scratch_bytes < DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES || (base & 3) ||
        doa3_retain_payload_overlap(scratch, DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES,
                                    index_hash, sizeof(*index_hash)) ||
        doa3_retain_payload_overlap(scratch, DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES,
                                    fixed_body_hash,
                                    sizeof(*fixed_body_hash)) ||
        doa3_retain_payload_overlap(scratch, DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES,
                                    p, sizeof(*p)) ||
        !(known = doa3_retain_profile(p->id)) || p->bytes != known->bytes ||
        p->index_bytes != known->index_bytes ||
        p->source_fnv64 != known->source_fnv64 || p->bytes < 176 ||
        (p->bytes & 3) || p->bytes > DOA3_RETAIN_SLOT_BYTES ||
        p->index_bytes < 4 || (p->index_bytes & 3) ||
        p->index_bytes > DOA3_RETAIN_INDEX_BYTES || p->index_bytes > p->bytes ||
        (uint64_t)base + p->bytes > UINT64_C(0x100000000))
        return false;
    memset(bits, 0, DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES);
    for (uint32_t off = 0; off < p->index_bytes; off += 4) {
        uint32_t ptr, rel, w;
        if (!read(opaque, base + off, buf, 4))
            return false;
        ptr = doa3_retain_payload_word(buf);
        if (off == p->index_bytes - 4) {
            if (ptr)
                return false;
            continue;
        }
        if (ptr < base || (ptr & 3))
            return false;
        rel = ptr - base;
        if (rel < p->index_bytes || rel > p->bytes - sizeof(rec))
            return false;
        w = off / 4;
        bits[w / 8] |= (uint8_t)(1u << (w % 8));
        /* Validate each reference, including overlaps. Bitmap makes subtraction
         * unique even when many index entries reference the same record. */
        if (!read(opaque, ptr, rec, sizeof(rec)))
            return false;
        for (unsigned j = 0; j < 44; j++) {
            uint32_t v = doa3_retain_payload_word(rec + j * 4);
            if (v < base || (v & 3) || v - base >= p->bytes)
                return false;
            w = rel / 4 + j;
            bits[w / 8] |= (uint8_t)(1u << (w % 8));
        }
    }
    for (uint32_t off = 0; off < p->bytes;) {
        unsigned n = p->bytes - off;
        if (n > sizeof(buf))
            n = sizeof(buf);
        if (!read(opaque, base + off, buf, n))
            return false;
        for (unsigned j = 0; j < n; j += 4) {
            uint32_t w = (off + j) / 4, v = doa3_retain_payload_word(buf + j);
            for (unsigned k = 0; k < 4; k++) {
                fixed = doa3_retain_payload_hash(fixed, buf[j + k]);
                if (off + j + k < p->index_bytes)
                    index = doa3_retain_payload_hash(index, buf[j + k]);
            }
            if (bits[w / 8] & (1u << (w % 8))) {
                if (v < base || (v & 3) || v - base >= p->bytes)
                    return false;
                v -= base;
            }
            for (unsigned k = 0; k < 4; k++)
                source =
                    doa3_retain_payload_hash(source, (uint8_t)(v >> (k * 8)));
        }
        off += n;
    }
    if (source != p->source_fnv64)
        return false;
    *index_hash = index;
    *fixed_body_hash = fixed;
    return true;
}
#endif
