/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "patches/doa3/xemu-doa3-retain-meta.h"
#include <assert.h>
#include <stdio.h>
static unsigned checks;
static uint8_t page[4096], saved[4096];
static void rejected(Doa3RetainMeta m)
{
    memset(page, 0xa5, sizeof(page));
    memcpy(saved, page, sizeof(page));
    assert(!doa3_retain_meta_valid(&m));
    assert(!doa3_retain_meta_encode(page, sizeof(page), &m));
    assert(!memcmp(page, saved, sizeof(page)));
    checks++;
}
static void decode_rejected(void)
{
    Doa3RetainMeta out, before;
    memset(&out, 0xa5, sizeof(out));
    before = out;
    assert(!doa3_retain_meta_decode(page, sizeof(page), &out));
    assert(!memcmp(&out, &before, sizeof(out)));
    checks++;
}
int main(void)
{
    Doa3RetainMeta m = { 0 }, out, bad;
    const Doa3RetainProfile *p = doa3_retain_profile(262);
    m.version = 1;
    m.state = DOA3_RETAIN_META_EMPTY;
    m.owner_physical = 0x06000000;
    m.owner_bytes = DOA3_RETAIN_BYTES;
    m.profile_id = DOA3_RETAIN_PROFILE;
    m.context = (Doa3RetainContext){ UINT64_C(0x0123456789abcdef),
                                     UINT64_C(0xfedcba9876543210), 31, 42 };
    assert(doa3_retain_meta_encode(page, sizeof(page), &m));
    assert(doa3_retain_meta_decode(page, sizeof(page), &out));
    assert(doa3_retain_context_matches(&m.context, &out.context));
    bad = m;
    bad.asset_id = 262;
    rejected(bad);
    bad = m;
    bad.bytes = 4;
    rejected(bad);
    bad = m;
    bad.index_bytes = 4;
    rejected(bad);
    bad = m;
    bad.source_fnv64 = 1;
    rejected(bad);
    bad = m;
    bad.index_fnv64 = 1;
    rejected(bad);
    bad = m;
    bad.fixed_fnv64 = 1;
    rejected(bad);
    for (unsigned i = 0; i < DOA3_RETAIN_PROFILE_COUNT; i++) {
        p = &doa3_retain_profiles[i];
        m.state = DOA3_RETAIN_META_READY;
        m.asset_id = p->id;
        m.bytes = p->bytes;
        m.index_bytes = p->index_bytes;
        m.source_fnv64 = p->source_fnv64;
        m.index_fnv64 = UINT64_C(0x123456789abcdef0);
        m.fixed_fnv64 = UINT64_C(0xfedcba9876543210);
        assert(doa3_retain_meta_encode(page, sizeof(page), &m));
        assert(doa3_retain_meta_decode(page, sizeof(page), &out));
        assert(out.asset_id == p->id && out.index_fnv64 == m.index_fnv64 &&
               out.fixed_fnv64 == m.fixed_fnv64);
        bad = m;
        bad.bytes ^= 4;
        rejected(bad);
        bad = m;
        bad.index_bytes ^= 4;
        rejected(bad);
        bad = m;
        bad.source_fnv64 ^= 1;
        rejected(bad);
        checks++;
    }
    assert(doa3_retain_meta_encode(page, sizeof(page), &m));
    memcpy(saved, page, sizeof(page));
    /* Reserved bytes and every magic bit must refuse, preserving output. */
    for (unsigned i = 36; i < 40; i++)
        for (unsigned b = 0; b < 8; b++) {
            memcpy(page, saved, sizeof(page));
            page[i] ^= (uint8_t)(1u << b);
            decode_rejected();
        }
    for (unsigned i = 96; i < 4096; i++) {
        memcpy(page, saved, sizeof(page));
        page[i] = 1;
        decode_rejected();
    }
    for (unsigned i = 0; i < 4; i++)
        for (unsigned b = 0; b < 8; b++) {
            memcpy(page, saved, sizeof(page));
            page[i] ^= (uint8_t)(1u << b);
            decode_rejected();
        }
    for (uint32_t base = 0x04000000; base < 0x08000000; base += 4096) {
        bad = m;
        bad.owner_physical = base;
        bool valid = base >= DOA3_RETAIN_LOW &&
                     base <= DOA3_RETAIN_HIGH - DOA3_RETAIN_BYTES;
        assert(doa3_retain_meta_valid(&bad) == valid);
        checks++;
    }
    bad = m;
    bad.owner_physical++;
    rejected(bad);
    bad = m;
    bad.owner_physical = 0xfffff000;
    rejected(bad);
    bad = m;
    bad.owner_bytes = 0x800000;
    rejected(bad);
    bad = m;
    bad.profile_id ^= 1;
    rejected(bad);
    bad = m;
    bad.version = 0;
    rejected(bad);
    bad = m;
    bad.version = 2;
    rejected(bad);
    bad = m;
    bad.state = 2;
    rejected(bad);
    bad = m;
    bad.state = 0xffffffff;
    rejected(bad);
    bad = m;
    bad.asset_id = 1032;
    rejected(bad);
    /* Live context mismatch is deliberately not structural corruption. */
    uint64_t *fields[] = { &m.context.dvd_media_id, &m.context.hdd_media_id,
                           &m.context.hdd_write_epoch,
                           &m.context.process_cookie };
    for (unsigned i = 0; i < 4; i++) {
        Doa3RetainContext previous = m.context;
        *fields[i] ^= 1;
        assert(!doa3_retain_context_matches(&previous, &m.context));
        assert(doa3_retain_meta_encode(page, sizeof(page), &m));
        assert(doa3_retain_meta_decode(page, sizeof(page), &out));
        assert(doa3_retain_context_matches(&out.context, &m.context));
        checks++;
    }
    memset(page, 0xa5, sizeof(page));
    memcpy(saved, page, sizeof(page));
    assert(!doa3_retain_meta_encode(page, 4095, &m));
    assert(!memcmp(page, saved, sizeof(page)));
    assert(!doa3_retain_meta_encode(page, 4097, &m));
    assert(!memcmp(page, saved, sizeof(page)));
    assert(!doa3_retain_meta_decode(page, 4095, &out));
    assert(!doa3_retain_meta_decode(page, 4097, &out));
    assert(!doa3_retain_context_matches(NULL, &m.context));
    printf("retain metadata PASS %u controls\n", checks);
    return 0;
}
