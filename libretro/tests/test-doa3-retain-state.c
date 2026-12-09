/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "patches/doa3/xemu-doa3-retain-state.h"
static unsigned controls;
static LRDoa3CacheState cache_source(bool chd, bool reserved)
{
    LRDoa3CacheState c = {0};
    c.version = LR_DOA3_CACHE_VERSION;
    c.flags = LR_DOA3_CACHE_CONFIGURED | (chd ? LR_DOA3_CACHE_CHD |
               LR_DOA3_CACHE_KERNEL_MM : LR_DOA3_CACHE_RAW_NATIVE);
    c.profile_id = DOA3_RETAIN_PROFILE;
    c.disc_bytes = UINT64_C(0x123456789); c.partition_base = 0x10000;
    if (chd) { memset(c.raw_sha1, 0x41, 20); memset(c.sha1, 0x92, 20); }
    if (reserved) {
        c.flags |= LR_DOA3_CACHE_RESERVED; c.physical_base = 0x06ff0000;
        c.allocation_size = LR_DOA3_CACHE_ALLOCATION;
    }
    return c;
}
static Doa3MotionState motion_source(unsigned flags)
{
    Doa3MotionState m = {0}; m.version = 2; m.flags = flags;
    m.profile_id = DOA3_RETAIN_PROFILE;
    if (flags & DOA3_RETAIN_ALLOCATED) {
        m.motion_physical = 0x05000000; m.motion_bytes = DOA3_RETAIN_BYTES;
    }
    if (flags & DOA3_RETAIN_CACHE_ALLOCATED) {
        m.cache_physical = 0x06ff0000; m.cache_bytes = LR_DOA3_CACHE_ALLOCATION;
    }
    return m;
}
static void pack(uint8_t *b, const Doa3MotionState *m)
{
    const uint32_t v[] = {m->version, m->flags, m->motion_physical,
        m->motion_bytes, m->cache_physical, m->cache_bytes, m->profile_id,
        m->reserved};
    for (unsigned i = 0; i < 8; i++) doa3_xram_put(b + 4*i, v[i], 4);
}
static void invalid(const LRDoa3CacheState *c, const Doa3MotionState *m)
{
    uint8_t bytes[120], old[120], record[32]; Doa3MotionState out, before;
    memset(bytes, 0xa6, sizeof(bytes)); memcpy(old, bytes, sizeof(old));
    memset(&out, 0x97, sizeof(out)); before = out; pack(record, m);
    assert(!doa3_retain_state_valid(c, m));
    assert(!doa3_retain_state_encode(bytes, sizeof(bytes), c, m));
    assert(!memcmp(bytes, old, sizeof(bytes)));
    assert(!doa3_retain_prefix_encode(bytes, sizeof(bytes), c, m));
    assert(!memcmp(bytes, old, sizeof(bytes)));
    assert(!doa3_retain_state_decode(record, sizeof(record), c, &out));
    assert(!memcmp(&out, &before, sizeof(out))); controls++;
}
static void layout_fail(unsigned version, unsigned reserved, uint64_t stream,
    const uint8_t *data, size_t size, bool configured, bool actual128)
{
    size_t at = 0x9876; LRDoa3CacheState c, oldc; Doa3MotionState m, oldm;
    memset(&c, 0xb7, sizeof(c)); oldc = c;
    memset(&m, 0x98, sizeof(m)); oldm = m;
    assert(!doa3_retain_state_layout(version, reserved, stream, data, size,
                                    configured, actual128, &at, &c, &m));
    assert(at == 0x9876 && !memcmp(&c, &oldc, sizeof(c)) &&
           !memcmp(&m, &oldm, sizeof(m))); controls++;
}
static void roundtrip(LRDoa3CacheState c, Doa3MotionState m)
{
    uint8_t bytes[176] = {0}, record[32], old[120];
    Doa3MotionState decoded = {0}, result; LRDoa3CacheState cache; size_t at;
    assert(doa3_retain_state_valid(&c, &m));
    assert(doa3_retain_state_encode(record, sizeof(record), &c, &m));
    assert(record[0] == 2 && record[1] == 0 && record[2] == 0 && record[3] == 0);
    assert(doa3_retain_state_decode(record, sizeof(record), &c, &decoded));
    assert(!memcmp(&m, &decoded, sizeof(m)));
    assert(doa3_retain_prefix_encode(bytes + 40, 120, &c, &m));
    assert(doa3_xram_get(bytes + 128, 4) == 2); /* motion version at40+88 */
    assert(doa3_retain_state_layout(4, 120, 16, bytes, sizeof(bytes), true,
                                    true, &at, &cache, &result));
    assert(at == 160 && !memcmp(&result, &m, sizeof(m)));    /* Neither epoch may reinterpret the other, even though prefix sizes match. */
    size_t old_at = 0x8765;
    LRDoa3CacheState old_out, old_before;
    Doa3MotionState old_result = result;
    memset(&old_out, 0x62, sizeof(old_out)); old_before = old_out;
    assert(!doa3_motion_state_layout(4, 120, 16, bytes, sizeof(bytes), true,
                                    true, &old_at, &old_out, &result));
    assert(old_at == 0x8765 && !memcmp(&old_out, &old_before, sizeof(old_out)) &&
           !memcmp(&result, &old_result, sizeof(result)));
    assert(!doa3_motion_state_valid(&c, &m));
    Doa3MotionState legacy = m;
    legacy.version = DOA3_MOTION_STATE_VERSION;
    if (legacy.flags & DOA3_MOTION_ALLOCATED) legacy.motion_bytes = DOA3_MOTION_BYTES;
    assert(doa3_motion_state_valid(&c, &legacy));
    assert(!doa3_retain_state_valid(&c, &legacy));
    uint8_t legacy_bytes[176] = {0};
    assert(doa3_motion_prefix_encode(legacy_bytes + 40, 120, &c, &legacy));
    assert(doa3_motion_state_layout(3, 120, 16, legacy_bytes, sizeof(legacy_bytes),
                                    true, true, &old_at, &old_out, &result));
    assert(old_at == 160 && !memcmp(&result, &legacy, sizeof(legacy)));
    layout_fail(4, 120, 16, legacy_bytes, sizeof(legacy_bytes), true, true);
    controls += 4;
    assert(cache.flags == c.flags && cache.physical_base == c.physical_base &&
           cache.allocation_size == c.allocation_size);
    for (unsigned n = 0; n < sizeof(bytes); n++)
        layout_fail(4, 120, 16, bytes, n, true, true);
    layout_fail(1, 120, 16, bytes, sizeof(bytes), true, true);
    layout_fail(2, 120, 16, bytes, sizeof(bytes), true, true);
    layout_fail(3, 120, 16, bytes, sizeof(bytes), true, true);
    layout_fail(4, 88, 16, bytes, sizeof(bytes), true, true);
    layout_fail(4, 121, 16, bytes, sizeof(bytes), true, true);
    layout_fail(4, 120, 0, bytes, sizeof(bytes), true, true);
    layout_fail(4, 120, UINT64_MAX, bytes, sizeof(bytes), true, true);
    layout_fail(4, 120, 16, bytes, sizeof(bytes), false, true);
    layout_fail(4, 120, 16, bytes, sizeof(bytes), true, false);
    layout_fail(4, 120, 16, NULL, sizeof(bytes), true, true);
    bytes[128] ^= 1; layout_fail(4, 120, 16, bytes, sizeof(bytes), true, true);
    bytes[128] ^= 1;
    const unsigned corrupt[] = {40, 48, 64, 68, 152, 156};
    for (unsigned i = 0; i < sizeof(corrupt)/sizeof(corrupt[0]); i++) {
        bytes[corrupt[i]] ^= 0x80;
        layout_fail(4, 120, 16, bytes, sizeof(bytes), true, true);
        bytes[corrupt[i]] ^= 0x80;
    }
    for (unsigned n = 0; n < 120; n++) {
        memset(old, 0x47, sizeof(old));
        assert(!doa3_retain_prefix_encode(old, n, &c, &m));
        for (unsigned j = 0; j < sizeof(old); j++) assert(old[j] == 0x47);
        controls++;
    }
    for (unsigned n = 0; n < 32; n++) {
        memset(&decoded, 0x69, sizeof(decoded)); result = decoded;
        assert(!doa3_retain_state_decode(record, n, &c, &decoded));
        assert(!memcmp(&decoded, &result, sizeof(decoded))); controls++;
    }
}
int main(void)
{
    assert(sizeof(Doa3MotionState) == 32);
    assert(DOA3_RETAIN_BYTES == DOA3_MOTION_BYTES +
           DOA3_RETAIN_PAYLOAD_BYTES + DOA3_RETAIN_META_BYTES);
    for (unsigned chd = 0; chd < 2; chd++) for (unsigned reserved = 0;
         reserved <= chd; reserved++) for (unsigned flags = 0; flags < 32; flags++) {
        LRDoa3CacheState c = cache_source(chd, reserved);
        Doa3MotionState m = motion_source(flags);
        bool expected = !(flags & ~15u) && (flags & 1) &&
            (!(flags & 4) || (flags & 2)) && (chd || !(flags & 8)) &&
            (!reserved || (flags & 8));
        if (expected) roundtrip(c, m); else invalid(&c, &m);
    }
    LRDoa3CacheState c = cache_source(true, true);
    Doa3MotionState m = motion_source(15), bad;
#define BAD(field,value) do { bad=m;bad.field=(value);invalid(&c,&bad); } while(0)
    for (unsigned bit=4; bit<32; bit++) { bad=m;bad.flags|=UINT32_C(1)<<bit;invalid(&c,&bad); }
    BAD(version,0); BAD(version,1); BAD(profile_id,0); BAD(reserved,1);
    BAD(flags,0); BAD(flags,2); BAD(flags,5); BAD(flags,~0u);
    BAD(motion_physical,0); BAD(motion_physical,0x04011000);
    BAD(motion_physical,0x0764e000); BAD(motion_physical,0x05000001);
    BAD(motion_bytes,0); BAD(motion_bytes,DOA3_RETAIN_BYTES-1);
    BAD(motion_bytes,DOA3_MOTION_BYTES); BAD(motion_bytes,0x009b2000);
    BAD(motion_bytes,0x009b4000);
    BAD(cache_physical,0); BAD(cache_physical,0x04011000);
    BAD(cache_physical,0x06ff0001); BAD(cache_physical,UINT32_MAX);
    BAD(cache_bytes,0); BAD(cache_bytes,LR_DOA3_CACHE_ALLOCATION-1);
    BAD(motion_physical,m.cache_physical);
    bad=m;bad.flags=1;invalid(&c,&bad); /* unclaimed nonzero extents */
    LRDoa3CacheState wrong = c; wrong.flags &= ~LR_DOA3_CACHE_KERNEL_MM;
    invalid(&wrong,&m); wrong=c;wrong.physical_base-=4096;invalid(&wrong,&m);
    wrong=c;wrong.allocation_size-=4096;invalid(&wrong,&m);
    wrong=cache_source(false,false);invalid(&wrong,&m); /* RAW never cache-owned */
    m=motion_source(3);c=cache_source(false,false);
    for (uint32_t a=0x04000000;a<=0x08001000;a+=4096) {
        m.motion_physical=a;
        bool expected=a>=0x04012000&&a<=0x0764d000;
        assert(doa3_retain_state_valid(&c,&m)==expected);controls++;
    }
    c=cache_source(true,false);m=motion_source(11);
    for(uint32_t a=0x04000000;a<=0x08001000;a+=4096) {
        m.cache_physical=a;
        bool extent=a>=0x04012000&&a<=0x06ff0000;
        bool overlap=(uint64_t)a<0x059b3000&&0x05000000<(uint64_t)a+0x1010000;
        assert(doa3_retain_state_valid(&c,&m)==(extent&&!overlap));controls++;
    }
    /* Adjacent extents are valid; no forbidden widening of cache view policy. */
    m=motion_source(11);m.motion_physical=0x05000000;m.cache_physical=0x059b3000;
    roundtrip(c,m);m.motion_physical=0x069c3000;m.cache_physical=0x059b3000;
    roundtrip(c,m);
    puts("PASS retained-motion v4 asset-free typed/layout/extent/overlap/atomic codec");
    printf("controls %u\n",controls);return 0;
}
