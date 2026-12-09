/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_RETAIN_META_H
#define XEMU_DOA3_RETAIN_META_H
#include "xemu-doa3-retain-state.h"
#include "xemu-doa3-retain-profiles.h"
#include <string.h>
#define DOA3_RETAIN_META_VERSION 1u
#define DOA3_RETAIN_META_EMPTY 0u
#define DOA3_RETAIN_META_READY 1u
#define DOA3_RETAIN_META_PAGE_BYTES 4096u
#define DOA3_RETAIN_META_HEADER_BYTES 96u
#define DOA3_RETAIN_META_MAGIC UINT32_C(0x31524d44)
typedef struct {
    uint64_t dvd_media_id, hdd_media_id, hdd_write_epoch, process_cookie;
} Doa3RetainContext;
typedef struct {
    uint32_t version, state, owner_physical, owner_bytes, profile_id;
    uint32_t asset_id, bytes, index_bytes;
    uint64_t source_fnv64, index_fnv64, fixed_fnv64;
    Doa3RetainContext context;
} Doa3RetainMeta;
/* Context is opaque to this structural codec. A mismatch disables NEW borrows
 * in the runtime; it never invalidates or frees an already READY payload whose
 * interior pointers may still be held by restored controllers. */
static inline bool doa3_retain_context_matches(const Doa3RetainContext *a,
                                               const Doa3RetainContext *b)
{
    return a && b && a->dvd_media_id == b->dvd_media_id &&
           a->hdd_media_id == b->hdd_media_id &&
           a->hdd_write_epoch == b->hdd_write_epoch &&
           a->process_cookie == b->process_cookie;
}
static inline bool doa3_retain_meta_valid(const Doa3RetainMeta *m)
{
    const Doa3RetainProfile *p;
    if (!m || m->version != DOA3_RETAIN_META_VERSION ||
        m->profile_id != DOA3_RETAIN_PROFILE ||
        !doa3_retain_extent(m->owner_physical, m->owner_bytes,
                            DOA3_RETAIN_BYTES)) {
        return false;
    }
    if (m->state == DOA3_RETAIN_META_EMPTY) {
        return !m->asset_id && !m->bytes && !m->index_bytes &&
               !m->source_fnv64 && !m->index_fnv64 && !m->fixed_fnv64;
    }
    if (m->state != DOA3_RETAIN_META_READY ||
        !(p = doa3_retain_profile(m->asset_id))) {
        return false;
    }
    return m->bytes == p->bytes && m->index_bytes == p->index_bytes &&
           m->source_fnv64 == p->source_fnv64;
}
static inline uint32_t doa3_retain_meta_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static inline uint64_t doa3_retain_meta_u64(const uint8_t *p)
{
    return doa3_retain_meta_u32(p) | (uint64_t)doa3_retain_meta_u32(p + 4)
                                         << 32;
}
static inline void doa3_retain_meta_put32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}
static inline void doa3_retain_meta_put64(uint8_t *p, uint64_t v)
{
    for (unsigned i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}
/* Full page with zero reserved bytes. These helpers attest metadata only;
 * kernel ownership and original-source payload attestation remain mandatory. */
static inline bool doa3_retain_meta_encode(uint8_t *out, size_t n,
                                           const Doa3RetainMeta *m)
{
    uint8_t h[DOA3_RETAIN_META_HEADER_BYTES] = { 0 };
    if (!out || n != DOA3_RETAIN_META_PAGE_BYTES || !doa3_retain_meta_valid(m))
        return false;
    const uint32_t words[9] = {
        DOA3_RETAIN_META_MAGIC, m->version,    m->state,    m->owner_physical,
        m->owner_bytes,         m->profile_id, m->asset_id, m->bytes,
        m->index_bytes
    };
    const uint64_t longs[7] = {
        m->source_fnv64,          m->index_fnv64,
        m->fixed_fnv64,           m->context.dvd_media_id,
        m->context.hdd_media_id,  m->context.hdd_write_epoch,
        m->context.process_cookie
    };
    for (unsigned i = 0; i < 9; i++)
        doa3_retain_meta_put32(h + 4 * i, words[i]);
    for (unsigned i = 0; i < 7; i++)
        doa3_retain_meta_put64(h + 40 + 8 * i, longs[i]);
    memcpy(out, h, sizeof(h));
    memset(out + sizeof(h), 0, DOA3_RETAIN_META_PAGE_BYTES - sizeof(h));
    return true;
}
static inline bool doa3_retain_meta_decode(const uint8_t *in, size_t n,
                                           Doa3RetainMeta *out)
{
    Doa3RetainMeta m = { 0 };
    if (!in || !out || n != DOA3_RETAIN_META_PAGE_BYTES ||
        doa3_retain_meta_u32(in) != DOA3_RETAIN_META_MAGIC ||
        doa3_retain_meta_u32(in + 36))
        return false;
    for (unsigned i = DOA3_RETAIN_META_HEADER_BYTES; i < n; i++)
        if (in[i])
            return false;
    m.version = doa3_retain_meta_u32(in + 4);
    m.state = doa3_retain_meta_u32(in + 8);
    m.owner_physical = doa3_retain_meta_u32(in + 12);
    m.owner_bytes = doa3_retain_meta_u32(in + 16);
    m.profile_id = doa3_retain_meta_u32(in + 20);
    m.asset_id = doa3_retain_meta_u32(in + 24);
    m.bytes = doa3_retain_meta_u32(in + 28);
    m.index_bytes = doa3_retain_meta_u32(in + 32);
    m.source_fnv64 = doa3_retain_meta_u64(in + 40);
    m.index_fnv64 = doa3_retain_meta_u64(in + 48);
    m.fixed_fnv64 = doa3_retain_meta_u64(in + 56);
    m.context.dvd_media_id = doa3_retain_meta_u64(in + 64);
    m.context.hdd_media_id = doa3_retain_meta_u64(in + 72);
    m.context.hdd_write_epoch = doa3_retain_meta_u64(in + 80);
    m.context.process_cookie = doa3_retain_meta_u64(in + 88);
    if (!doa3_retain_meta_valid(&m))
        return false;
    *out = m;
    return true;
}
#endif
