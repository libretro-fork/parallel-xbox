/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_RETAIN_STATE_H
#define XEMU_DOA3_RETAIN_STATE_H
#include "xemu-doa3-motion-state.h"

#define DOA3_RETAIN_STATE_VERSION 2u
#define DOA3_RETAIN_MM_READY DOA3_MOTION_MM_READY
#define DOA3_RETAIN_ALLOCATED DOA3_MOTION_ALLOCATED
#define DOA3_RETAIN_PATCHED DOA3_MOTION_PATCHED
#define DOA3_RETAIN_CACHE_ALLOCATED DOA3_MOTION_CACHE_ALLOCATED
/* Four existing 2MiB banks, one final-storage payload slot, one metadata page. */
#define DOA3_RETAIN_BYTES UINT32_C(0x009b3000)
#define DOA3_RETAIN_PAYLOAD_BYTES UINT32_C(0x001b2000)
#define DOA3_RETAIN_META_BYTES UINT32_C(0x00001000)
#define DOA3_RETAIN_LOW DOA3_MOTION_LOW
#define DOA3_RETAIN_HIGH DOA3_MOTION_HIGH
#define DOA3_RETAIN_PROFILE DOA3_MOTION_PROFILE
enum { DOA3_RETAIN_STATE_BYTES = 32, DOA3_RETAIN_PREFIX_BYTES = 120,
       DOA3_RETAIN_OUTER_VERSION = 4 };

static inline bool doa3_retain_extent(uint32_t base, uint32_t bytes,
                                      uint32_t expected)
{
    return bytes == expected && !(base & 4095u) && base >= DOA3_RETAIN_LOW &&
           base <= DOA3_RETAIN_HIGH - expected;
}
/* Pure typed ownership claims only. Actual kernel/PFN/code and mounted-media
 * validation are separate, mandatory pre-resume/runtime responsibilities.
 * v4 always declares completed MM ownership; empty native mode stays v1/v2;
 * an old 8MiB owner stays v3. */
static inline bool doa3_retain_state_valid(const LRDoa3CacheState *cache,
                                          const Doa3MotionState *motion)
{
    if (!cache || !motion || !doa3_xram_state_valid(cache) ||
        motion->version != DOA3_RETAIN_STATE_VERSION ||
        motion->profile_id != DOA3_RETAIN_PROFILE || motion->reserved ||
        (motion->flags & ~15u) || !(motion->flags & DOA3_RETAIN_MM_READY))
        return false;
    bool allocated = motion->flags & DOA3_RETAIN_ALLOCATED;
    bool owned_cache = motion->flags & DOA3_RETAIN_CACHE_ALLOCATED;
    if ((motion->flags & DOA3_RETAIN_PATCHED) && !allocated)
        return false;
    if (allocated ? !doa3_retain_extent(motion->motion_physical,
                        motion->motion_bytes, DOA3_RETAIN_BYTES) :
                    (motion->motion_physical || motion->motion_bytes))
        return false;
    if (owned_cache ? !doa3_retain_extent(motion->cache_physical,
                        motion->cache_bytes, LR_DOA3_CACHE_ALLOCATION) :
                      (motion->cache_physical || motion->cache_bytes))
        return false;
    if (allocated && owned_cache &&
        (uint64_t)motion->motion_physical <
            (uint64_t)motion->cache_physical + motion->cache_bytes &&
        (uint64_t)motion->cache_physical <
            (uint64_t)motion->motion_physical + motion->motion_bytes)
        return false;
    if (cache->flags & LR_DOA3_CACHE_RAW_NATIVE) {
        /* RAW keeps the existing native descriptor, independently of motion MM. */
        if (cache->flags != (LR_DOA3_CACHE_CONFIGURED | LR_DOA3_CACHE_RAW_NATIVE) ||
            owned_cache)
            return false;
    } else if (!(cache->flags & LR_DOA3_CACHE_KERNEL_MM)) {
        return false;
    }
    if (cache->flags & LR_DOA3_CACHE_RESERVED) {
        if (!owned_cache || cache->physical_base != motion->cache_physical ||
            cache->allocation_size != motion->cache_bytes)
            return false;
    }
    return true;
}
static inline bool doa3_retain_state_encode(uint8_t *bytes, size_t size,
                                            const LRDoa3CacheState *cache,
                                            const Doa3MotionState *motion)
{
    if (!bytes || size < DOA3_RETAIN_STATE_BYTES ||
        !doa3_retain_state_valid(cache, motion))
        return false;
    const uint32_t words[] = {motion->version, motion->flags,
        motion->motion_physical, motion->motion_bytes, motion->cache_physical,
        motion->cache_bytes, motion->profile_id, motion->reserved};
    for (unsigned i = 0; i < 8; i++)
        doa3_xram_put(bytes + 4 * i, words[i], 4);
    return true;
}
static inline bool doa3_retain_state_decode(const uint8_t *bytes, size_t size,
                                            const LRDoa3CacheState *cache,
                                            Doa3MotionState *motion)
{
    if (!bytes || !motion || size < DOA3_RETAIN_STATE_BYTES)
        return false;
    Doa3MotionState proposed = {
        doa3_xram_get(bytes, 4), doa3_xram_get(bytes + 4, 4),
        doa3_xram_get(bytes + 8, 4), doa3_xram_get(bytes + 12, 4),
        doa3_xram_get(bytes + 16, 4), doa3_xram_get(bytes + 20, 4),
        doa3_xram_get(bytes + 24, 4), doa3_xram_get(bytes + 28, 4)};
    if (!doa3_retain_state_valid(cache, &proposed))
        return false;
    *motion = proposed;
    return true;
}
/* Encode the complete 120-byte prefix transactionally, including failures. */
static inline bool doa3_retain_prefix_encode(uint8_t *bytes, size_t size,
                                             const LRDoa3CacheState *cache,
                                             const Doa3MotionState *motion)
{
    uint8_t proposed[DOA3_RETAIN_PREFIX_BYTES];
    if (!bytes || size < sizeof(proposed) ||
        !doa3_retain_state_valid(cache, motion) ||
        !doa3_xram_state_encode(proposed, DOA3_EXPANSION_STATE_BYTES, cache) ||
        !doa3_retain_state_encode(proposed + DOA3_EXPANSION_STATE_BYTES,
                                 DOA3_RETAIN_STATE_BYTES, cache, motion))
        return false;
    memcpy(bytes, proposed, sizeof(proposed));
    return true;
}
/* Exclusively outer v4. Dispatch v1/v2/v3 to the unchanged existing codecs.
 * configured and actual128 are live policy/layout attestations supplied by the
 * caller. This does not substitute for same-disc or genuine-MM owner checks. */
static inline bool doa3_retain_state_layout(unsigned version, unsigned reserved,
    uint64_t stream_len, const uint8_t *data, size_t size, bool configured,
    bool actual128, size_t *offset, LRDoa3CacheState *cache,
    Doa3MotionState *motion)
{
    const size_t at = DOA3_STATE_HEADER_BYTES + DOA3_RETAIN_PREFIX_BYTES;
    LRDoa3CacheState proposed_cache;
    Doa3MotionState proposed_motion;
    if (!data || !offset || !cache || !motion || !configured || !actual128 ||
        version != DOA3_RETAIN_OUTER_VERSION ||
        reserved != DOA3_RETAIN_PREFIX_BYTES || size < at || !stream_len ||
        stream_len > size - at ||
        !doa3_xram_state_decode(data + DOA3_STATE_HEADER_BYTES,
                               DOA3_EXPANSION_STATE_BYTES, &proposed_cache) ||
        !doa3_retain_state_decode(data + DOA3_STATE_HEADER_BYTES +
            DOA3_EXPANSION_STATE_BYTES, DOA3_RETAIN_STATE_BYTES,
            &proposed_cache, &proposed_motion))
        return false;
    *offset = at;
    *cache = proposed_cache;
    *motion = proposed_motion;
    return true;
}
#endif
