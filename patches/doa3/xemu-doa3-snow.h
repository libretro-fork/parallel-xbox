/* Verified USA Ice Cave stage0x37 water-surface grid and native-time response. */
#ifndef XEMU_DOA3_SNOW_H
#define XEMU_DOA3_SNOW_H
#include "xemu-doa3-snow-ambient.h"
#define DOA3_SNOW_POINTS 1305u
static bool doa3_snow_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address, size;
        uint64_t hash;
    } spans[] = {
        { 0xf7073, 122, UINT64_C(0x8b41f4a03accd4c0) },
        { 0xf76ee, 128, UINT64_C(0x7e8d7648fc0b9784) },
        { 0xf776e, 30, UINT64_C(0xa681dcafcdc487a7) },
        { 0xf70f0, 128, UINT64_C(0x0c2653c25e3b2639) },
        { 0xf7170, 61, UINT64_C(0x18deb08ad0d8c2fa) },
        { 0x1b5850, 66, UINT64_C(0x2bc8e72318ea78a8) },
    };
    unsigned ambient_mode;
    if (!doa3_snow_ambient_mode(read, opaque, &ambient_mode))
        return false;
    for (unsigned i = 0; i < 6; i++) {
        uint8_t ret;
        if (!read(opaque, doa3_snow_ambient_helpers[i].address - 1, &ret, 1) ||
            ret != 0xc3)
            return false;
    }
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        uint8_t bytes[128];
        if (!read(opaque, spans[i].address, bytes, spans[i].size))
            return false;
        if (spans[i].address == 0xf70f0)
            memcpy(bytes + 0x5b, doa3_snow_ambient_call[0], 5);
        if (spans[i].address == 0xf7170)
            memcpy(bytes + 0x23, doa3_snow_ambient_threshold[0], 6);
        if (doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    }
    return true;
}
static bool doa3_snow_values(Doa3Read read, void *opaque, Doa3WaveClock *clock)
{
    uint8_t area, stage, bytes[36];
    memset(clock, 0, sizeof(*clock));
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1))
        return false;
    if (stage != 0x37)
        return true;
    if (!read(opaque, 0x871100, bytes, 16) || doa3_fps_u32(bytes) != 0x3ec00000)
        return false;
    for (unsigned mode = 0; mode < 3; mode++) {
        bool match = true;
        for (unsigned i = 0; i < 3; i++)
            match &= doa3_fps_u32(bytes + 4 + 4 * i) ==
                     doa3_wave_coefficients[mode][i];
        if (match)
            clock->rate = 60 + mode * 30;
    }
    if (!clock->rate || !read(opaque, 0x488a3c + area * 12, bytes, 4))
        return false;
    uint32_t arena = doa3_fps_u32(bytes);
    if (arena > UINT32_MAX - 0x47f60 || !read(opaque, arena, bytes, 36) ||
        doa3_fps_fingerprint(bytes, 36) != UINT64_C(0x9fc19c506167d9ee))
        return false;
    uint32_t count_offset = doa3_fps_u32(bytes + 28);
    uint32_t point_offset = doa3_fps_u32(bytes + 32);
    if (!read(opaque, arena + count_offset, bytes, 4) ||
        doa3_fps_u32(bytes) != DOA3_SNOW_POINTS)
        return false;
    clock->base = arena + point_offset;
    clock->points = DOA3_SNOW_POINTS;
    if ((clock->base & 3) ||
        clock->base > UINT32_MAX - DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE)
        return false;
    clock->active = true;
    return true;
}
#endif
