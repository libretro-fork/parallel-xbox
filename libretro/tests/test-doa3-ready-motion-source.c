/* Reuse the existing asset-free namespace/device/cache transport fixture.
 * The production attestor and all provenance algorithms remain actual code. */
#ifdef READY_MOTION_SOURCE_LIBRARY
#include "../../patches/doa3/xemu-doa3-ready-motion-source.h"
#ifdef _WIN32
__declspec(dllexport)
#endif
bool ready_motion_source_call(Doa3ReadySourceRead read, void *opaque,
                              unsigned id, Doa3ReadyMotionSource *out)
{ return doa3_ready_motion_source_attest(read, opaque, id, out); }
#else
#include "test-doa3-ready-source-common-fixture.h"
#include "../../patches/doa3/xemu-doa3-ready-motion-source.h"
static unsigned motion_checks;
static void motion_setup(F *f, unsigned id)
{
    setup(f);
    for (unsigned i = 0; i < 1102; i++) { h(f, 0x130116 + 2 * i, 0); }
    /* Arbitrary preceding counts prove dynamic calculation, not tiny offsets. */
    if (id) { h(f, 0x130116, 37); }
    const Doa3RetainProfile *p = doa3_retain_profile(id);
    assert(p);
    h(f, 0x130116 + 2 * id, (p->bytes + 2047) / 2048);
}
static void motion_yes(F *f, unsigned id)
{
    Doa3ReadyMotionSource out;
    const Doa3RetainProfile *p = doa3_retain_profile(id);
    assert(doa3_ready_motion_source_attest(rd, f, id, &out));
    assert(out.asset_id == id && out.file_bytes == p->bytes);
    assert(out.rounded_bytes == ((p->bytes + 2047) & ~2047u));
    assert(out.index_bytes == p->index_bytes && out.source_fnv64 == p->source_fnv64);
    assert(out.profile_id == DOA3_READY_MOTION_SOURCE_PROFILE);
    assert(out.archive == 0x130000 && out.cdrom == 0x125020 &&
           out.mounted_device == 0x127000);
    assert(out.source_offset == UINT64_C(637192192) +
        (uint64_t)(256 + (id ? 37 : 0)) * 2048);
    motion_checks++;
}
static void motion_no(F *f, unsigned id)
{
    Doa3ReadyMotionSource out, before;
    memset(&out, 0xa5, sizeof(out)); before = out;
    assert(!doa3_ready_motion_source_attest(rd, f, id, &out));
    assert(!memcmp(&out, &before, sizeof(out)));
    motion_checks++;
}
int main(void)
{
    F *f = calloc(1, sizeof(*f)); assert(f);
    for (unsigned i = 0; i < DOA3_RETAIN_PROFILE_COUNT; i++) {
        unsigned id = doa3_retain_profiles[i].id;
        motion_setup(f, id); motion_yes(f, id);
        motion_setup(f, id);
        h(f, 0x130116 + 2 * id, 0); motion_no(f, id);
        motion_setup(f, id); w(f, 0x111000, 8); motion_no(f, id);
    }
    for (unsigned id = 0; id < 1103; id++) {
        if (!doa3_retain_profile(id)) { setup(f); motion_no(f, id); }
    }
    setup(f); motion_no(f, UINT32_MAX);
    motion_setup(f, 262); motion_yes(f, 262);
    unsigned total = f->calls;
    for (unsigned fault = 1; fault <= total; fault++) {
        motion_setup(f, 262); f->fail = fault; motion_no(f, 262);
    }
    motion_setup(f, 262); f->guards = false; motion_no(f, 262);
    const uint32_t bad[] = {0xb25260,0xb25610,0x8003ac0c,0x122018,
        0x123018,0x125018,0x12502c,0x130000,0x130008,0x13000c,
        0x130110,0x130114,0x11100c};
    for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
        motion_setup(f, 262); w(f, bad[i], 0xdeadbeef); motion_no(f, 262);
    }
    motion_setup(f, 262); put(f, 0x130010, "z", 1); motion_no(f, 262);
    motion_setup(f, 262); put(f, 0xb24fe0, "XX", 3); motion_no(f, 262);
    motion_setup(f, 262); w(f, 0x11100c, 0); motion_no(f, 262);
    motion_setup(f, 262); w(f, 0xc057e4, 65); motion_no(f, 262);
    motion_setup(f, 262); w(f, 0x111008, 0); motion_yes(f, 262);
    motion_setup(f, 262); w(f, 0xc057ec, 0xdeadbeef); motion_yes(f, 262);
    motion_setup(f, 262); w(f, 0x111008, 0x112000);
    w(f, 0x112000, 8); w(f, 0x11200c, 0x111100);
    motion_yes(f, 262); /* native count1 excludes the trailing handle */
    w(f, 0xc057e4, 2); motion_no(f, 262);
    motion_setup(f, 262); w(f, 0xc057e4, 2); motion_no(f, 262);
    motion_setup(f, 262); put(f, 0x110000, "d:\\", 4); motion_no(f, 262);
    motion_setup(f, 262); put(f, 0x111100, "\\LOADFILE.AFS", 14); motion_yes(f, 262);
    motion_setup(f, 262); w(f, 0xb25610, 0); motion_yes(f, 262);
    /* No synthesized extra source sector at an exact 2048 boundary. */
    for (unsigned i = 0; i < DOA3_RETAIN_PROFILE_COUNT; i++) {
        const Doa3RetainProfile *p = &doa3_retain_profiles[i];
        motion_setup(f, p->id);
        h(f, 0x130116 + 2 * p->id, (p->bytes + 2047) / 2048 + 1);
        motion_no(f, p->id);
    }
    free(f);
    printf("ready-motion-source %u controls PASS\n", motion_checks);
    return 0;
}
#endif
