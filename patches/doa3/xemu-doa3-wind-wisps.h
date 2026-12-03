/* Verified USA Forest intro wind wisps, preserving native simulation ticks. */
#ifndef XEMU_DOA3_WIND_WISPS_H
#define XEMU_DOA3_WIND_WISPS_H
typedef struct Doa3WindWispsWrite {
    uint32_t address;
    unsigned size;
    uint8_t bytes[15];
} Doa3WindWispsWrite;
typedef struct Doa3WindWispsPlan {
    unsigned count;
    Doa3WindWispsWrite writes[4];
} Doa3WindWispsPlan;
/* Both native emission and timed-record integration share the same gate.
 * Rendering remains outside the gate; no record storage is repurposed.
 * The second original CALL remains at 152E34 for saved PCs. Every helper
 * return skips that instruction, even if OFF restored the source while the
 * helper was suspended. Its ADD/RET tail is also the rejected-tick route. */
static const struct {
    uint32_t address;
    unsigned size;
    uint8_t body[2][15];
} doa3_wind_wisps_helpers[] = {
    { 0xf0a61,
      15,
      { { 0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0x6a, 0x03, 0x59, 0xe9,
          0x11, 0x02, 0x00, 0x00 },
        { 0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0x6a, 0x02, 0x59, 0xe9,
          0x11, 0x02, 0x00, 0x00 } } },
    { 0xf0c81,
      15,
      { { 0xf7, 0xf1, 0x85, 0xd2, 0x0f, 0x84, 0x00, 0x02, 0x00, 0x00, 0xe9,
          0xf1, 0x01, 0x00, 0x00 },
        { 0xf7, 0xf1, 0x85, 0xd2, 0x0f, 0x85, 0x00, 0x02, 0x00, 0x00, 0xe9,
          0xf1, 0x01, 0x00, 0x00 } } },
    { 0xf0e81,
      15,
      { { 0xe8, 0x85, 0xf5, 0x05, 0x00, 0xe8, 0xf8, 0xf7, 0x05, 0x00, 0x83,
          0x04, 0x24, 0x05, 0xc3 },
        { 0xe8, 0x85, 0xf5, 0x05, 0x00, 0xe8, 0xf8, 0xf7, 0x05, 0x00, 0x83,
          0x04, 0x24, 0x05, 0xc3 } } },
};
static const uint8_t doa3_wind_wisps_source[2][10] = {
    { 0xe8, 0xd7, 0xd5, 0xff, 0xff, 0xe8, 0x4a, 0xd8, 0xff, 0xff },
    { 0xe8, 0x2d, 0xdc, 0xf9, 0xff, 0xe8, 0x4a, 0xd8, 0xff, 0xff }
};
static bool doa3_wind_wisps_mode(Doa3Read read, void *opaque, unsigned *mode)
{
    uint8_t source[10];
    if (!read(opaque, 0x152e2f, source, 10))
        return false;
    bool high = !memcmp(source, doa3_wind_wisps_source[1], 10);
    if (!high && memcmp(source, doa3_wind_wisps_source[0], 10))
        return false;
    unsigned candidates = 3;
    for (unsigned i = 0; i < 3; i++) {
        uint8_t bytes[15];
        if (!read(opaque, doa3_wind_wisps_helpers[i].address, bytes,
                  doa3_wind_wisps_helpers[i].size))
            return false;
        bool native = true;
        for (unsigned j = 0; j < doa3_wind_wisps_helpers[i].size; j++)
            native &= bytes[j] == 0x90;
        bool known = native;
        for (unsigned m = 0; m < 2; m++) {
            bool match = !memcmp(bytes, doa3_wind_wisps_helpers[i].body[m],
                                 doa3_wind_wisps_helpers[i].size);
            known |= match;
            if (!match)
                candidates &= ~(1u << m);
        }
        if (!known)
            return false;
    }
    if (high && candidates != 1 && candidates != 2)
        return false;
    *mode = high ? (candidates == 1 ? 1 : 2) : 0;
    return true;
}
static bool doa3_wind_wisps_target(Doa3Read read, void *opaque, unsigned fps,
                                   unsigned *target)
{
    uint8_t area, stage, flag, mode, bytes[4];
    *target = 0;
    if (fps != 0 && fps != 60 && fps != 90 && fps != 120)
        return false;
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1))
        return false;
    if (stage != 0x3a || (fps != 90 && fps != 120))
        return true;
    if (!read(opaque, 0x4b838a, &flag, 1) || !read(opaque, 0x48a4e5, &mode, 1))
        return false;
    if (!flag || mode != 0x32)
        return true;
    if (!read(opaque, 0x1c3390, bytes, 4) || doa3_fps_u32(bytes) != 0x1c0800)
        return true;
    if (!read(opaque, 0x2fd558, bytes, 4) ||
        doa3_fps_u32(bytes) != (fps == 90 ? 0x3f2aaaab : 0x3f000000))
        return true;
    *target = (fps - 60) / 30;
    return true;
}
static bool doa3_wind_wisps_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address, size;
        uint64_t hash;
    } spans[] = {
        { 0x152e0a, 110, UINT64_C(0x65257420e3e74359) },
        { 0x15040b, 103, UINT64_C(0x75e69c9a86302ddb) },
        { 0x1b5850, 66, UINT64_C(0x2bc8e72318ea78a8) },
        { 0xf0a60, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xf0c80, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xf0e80, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0x150683, 128, UINT64_C(0x29a575863467528a) },
        { 0x150703, 128, UINT64_C(0x95e02d202f9497a5) },
        { 0x150783, 128, UINT64_C(0xc336d113ed2bcb76) },
        { 0x150803, 128, UINT64_C(0x5ee7a67650177957) },
        { 0x150883, 128, UINT64_C(0x7534d1d6e6397e9e) },
        { 0x150903, 128, UINT64_C(0x52d5590babb1af09) },
        { 0x150983, 128, UINT64_C(0x831747a66364b88b) },
        { 0x150a03, 128, UINT64_C(0xc1397e647ad0b892) },
        { 0x150a83, 128, UINT64_C(0x88b80076110d4bb7) },
        { 0x150b03, 17, UINT64_C(0xd593d5a55a8f7d5c) },
    };
    unsigned mode;
    if (!doa3_wind_wisps_mode(read, opaque, &mode))
        return false;
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        uint8_t bytes[128];
        if (!read(opaque, spans[i].address, bytes, spans[i].size))
            return false;
        if (spans[i].address == 0x152e0a)
            memcpy(bytes + 0x25, doa3_wind_wisps_source[0], 10);
        if (doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    }
    return true;
}
static bool doa3_wind_wisps_plan(Doa3Read read, void *opaque, unsigned fps,
                                 Doa3WindWispsPlan *plan)
{
    plan->count = 0;
    unsigned from, to;
    if (!doa3_wind_wisps_mode(read, opaque, &from) ||
        !doa3_wind_wisps_target(read, opaque, fps, &to))
        return false;
    if (from == to)
        return true;
    if (to)
        for (unsigned i = 0; i < 3; i++) {
            Doa3WindWispsWrite *w = &plan->writes[plan->count++];
            w->address = doa3_wind_wisps_helpers[i].address;
            w->size = doa3_wind_wisps_helpers[i].size;
            memcpy(w->bytes, doa3_wind_wisps_helpers[i].body[to - 1], w->size);
        }
    Doa3WindWispsWrite *w = &plan->writes[plan->count++];
    w->address = 0x152e2f;
    w->size = 10;
    memcpy(w->bytes, doa3_wind_wisps_source[to != 0], 10);
    return true;
}
#endif
