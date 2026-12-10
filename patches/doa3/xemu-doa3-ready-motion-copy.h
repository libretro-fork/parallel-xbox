/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_READY_MOTION_COPY_H
#define XEMU_DOA3_READY_MOTION_COPY_H
#include "xemu-doa3-ready-motion-map.h"

#define DOA3_READY_DECODED_SPANS 2u
#define DOA3_READY_DECODED_MAX 0x100000u
/* Populate only from actually owned READY decoder results. owner_host/bytes
 * describe the producer's borrowed allocation bounds, not a guessed mapping.
 * owner_source_offset names the logical byte at owner_host; every subview
 * must preserve that host/logical position. snapshot binds a fresh FIX
 * boundary; it is not a historical ready token.
 * Every owner remains retained through FNV, both writes and count publication.
 */
typedef struct {
    uintptr_t host, owner_host;
    void *owner;
    uint32_t owner_bytes;
    uint64_t media_id, snapshot, offset, owner_source_offset;
    uint32_t bytes;
} Doa3ReadyDecodedSpan;
typedef struct {
    uint32_t physical, bytes, logical_offset;
    uintptr_t destination_host, source_host;
} Doa3ReadyMotionCopyWrite;

typedef struct {
    Doa3ReadyMapPlan destination; /* loan is zero: never a forged RAW source */
    unsigned count, asset;
    uint32_t logical_bytes;
    uint64_t source_fnv64;
    Doa3ReadyDecodedSpan sources[DOA3_READY_DECODED_SPANS];
    Doa3ReadyMotionCopyWrite writes[DOA3_READY_DECODED_SPANS];
} Doa3ReadyMotionCopyPlan;

/* No source reads, writes, polling, retention or release. A valid plan does
 * not establish source FNV, callback no-wait ownership or caller/loading
 * provenance: runtime must establish all of them freshly before publication.
 * Each write has its own source_host, never sources[0].host + a later offset.
 */
static inline bool doa3_ready_motion_copy_plan_impl(Doa3ReadyMapTracker *t,
    const Doa3ReadyMotionOwnerReceipt *receipt,
    const Doa3UpperLayout *owners, unsigned bank, unsigned asset,
    uint64_t media, uint64_t source_offset, const Doa3ReadyDecodedSpan *spans,
    unsigned count, Doa3ReadyMotionCopyPlan *out)
{
    const Doa3RetainProfile *profile = doa3_retain_profile(asset);
    if (!t || t->failed || !owners || !out || !spans || !media ||
        !count || count > DOA3_READY_DECODED_SPANS || !profile ||
        !profile->bytes || profile->bytes > 0x200000) return false;
    uint32_t rounded = (profile->bytes + 2047u) & ~2047u, covered = 0;
    if (source_offset > UINT64_MAX - rounded) return false;
    for (unsigned i = 0; i < count; i++) {
        const Doa3ReadyDecodedSpan *s = &spans[i];
        if (!s->owner || !s->host || !s->owner_host || !s->owner_bytes ||
            !s->bytes || s->bytes > DOA3_READY_DECODED_MAX ||
            s->snapshot != t->cpu.epoch || s->media_id != media ||
            s->offset != source_offset + covered || s->bytes > rounded - covered ||
            s->owner_host > UINTPTR_MAX - s->owner_bytes ||
            s->host > UINTPTR_MAX - s->bytes || s->host < s->owner_host ||
            s->host + s->bytes > s->owner_host + s->owner_bytes ||
            s->owner_source_offset > UINT64_MAX - (s->host - s->owner_host) ||
            s->offset != s->owner_source_offset + (s->host - s->owner_host) ||
            doa3_ready_map_overlap(s->owner_host, s->owner_bytes,
                                  t->ram_host, t->cpu.ram_bytes)) return false;
        for (unsigned j = 0; j < i; j++) {
            if (s->owner == spans[j].owner ||
                doa3_ready_map_overlap(s->owner_host, s->owner_bytes,
                    spans[j].owner_host, spans[j].owner_bytes)) return false;
        }
        covered += s->bytes;
    }
    if (covered != rounded) return false;
    Doa3ReadyMotionCopyPlan p; memset(&p, 0, sizeof(p));
    if (receipt ? !doa3_ready_motion_destination_plan_owned(t, owners, receipt,
                    bank, asset, &p.destination) :
                  !doa3_ready_motion_destination_plan(t, owners, bank, asset,
                    &p.destination)) return false;
    p.count = count; p.asset = asset; p.logical_bytes = profile->bytes;
    p.source_fnv64 = profile->source_fnv64; covered = 0;
    for (unsigned i = 0; i < count; i++) {
        p.sources[i] = spans[i];
        p.writes[i] = (Doa3ReadyMotionCopyWrite){
            p.destination.segments[0].physical + covered, spans[i].bytes, covered,
            p.destination.segments[0].host + covered, spans[i].host};
        covered += spans[i].bytes;
    }
    *out = p; return true;
}
static inline bool doa3_ready_motion_copy_plan_owned(Doa3ReadyMapTracker *t,
    const Doa3UpperLayout *owners, const Doa3ReadyMotionOwnerReceipt *receipt,
    unsigned bank, unsigned asset, uint64_t media, uint64_t source_offset,
    const Doa3ReadyDecodedSpan *spans, unsigned count, Doa3ReadyMotionCopyPlan *out)
{
    return receipt && doa3_ready_motion_copy_plan_impl(t, receipt, owners, bank,
        asset, media, source_offset, spans, count, out);
}
static inline bool doa3_ready_motion_copy_plan(Doa3ReadyMapTracker *t,
    const Doa3UpperLayout *owners, unsigned bank, unsigned asset,
    uint64_t media, uint64_t source_offset, const Doa3ReadyDecodedSpan *spans,
    unsigned count, Doa3ReadyMotionCopyPlan *out)
{
    return doa3_ready_motion_copy_plan_impl(t, NULL, owners, bank, asset, media,
        source_offset, spans, count, out);
}
#endif
