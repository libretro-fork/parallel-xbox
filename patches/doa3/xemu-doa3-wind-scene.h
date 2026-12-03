/* Verified USA stage3D visual scene clock, using its existing fraction. */
#ifndef XEMU_DOA3_WIND_SCENE_H
#define XEMU_DOA3_WIND_SCENE_H
typedef struct Doa3WindSceneWrite {
    uint32_t address;
    unsigned size;
    uint8_t bytes[17];
} Doa3WindSceneWrite;
typedef struct Doa3WindScenePlan {
    unsigned count;
    Doa3WindSceneWrite writes[6];
} Doa3WindScenePlan;
static const struct {
    uint32_t address;
    unsigned size;
    uint8_t bytes[15];
} doa3_wind_scene_helpers[] = {
    { 0xf5ba1,
      15,
      { 0xd9, 0xe8, 0xdf, 0xf1, 0x77, 0x4c, 0xd9, 0xe8, 0xde, 0xe9, 0xe9, 0xd2,
        0x02, 0x00, 0x00 } },
    { 0xf5bf3,
      11,
      { 0xd9, 0x1d, 0xa4, 0x60, 0x87, 0x00, 0x83, 0x04, 0x24, 0x0a, 0xc3 } },
    { 0xf5e82,
      11,
      { 0xff, 0x05, 0xb8, 0x6a, 0x87, 0x00, 0xe9, 0x66, 0xfd, 0xff, 0xff } },
    { 0xf4991,
      11,
      { 0xd9, 0x05, 0xa4, 0x60, 0x87, 0x00, 0xe9, 0x45, 0x4b, 0x00, 0x00 } },
    { 0xf94e1,
      11,
      { 0xd8, 0x05, 0x58, 0xd5, 0x2f, 0x00, 0xe9, 0xb5, 0xc6, 0xff, 0xff } },
};
static const uint8_t doa3_wind_scene_source[2][17] = {
    { 0xff, 0x05, 0xb8, 0x6a, 0x87, 0x00, 0xc7, 0x05, 0xa4, 0x60, 0x87, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x5e },
    { 0x2e, 0xe8, 0x24, 0x45, 0xff, 0xff, 0xc7, 0x05, 0xa4, 0x60, 0x87, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x5e }
};
static bool doa3_wind_scene_mode(Doa3Read read, void *opaque, bool *enabled)
{
    uint8_t source[17];
    if (!read(opaque, 0x100467, source, 17))
        return false;
    bool native = !memcmp(source, doa3_wind_scene_source[0], 17);
    bool high = !memcmp(source, doa3_wind_scene_source[1], 17);
    if (!native && !high)
        return false;
    for (unsigned i = 0; i < 5; i++) {
        uint8_t bytes[15];
        if (!read(opaque, doa3_wind_scene_helpers[i].address, bytes,
                  doa3_wind_scene_helpers[i].size))
            return false;
        bool padding = true;
        for (unsigned b = 0; b < doa3_wind_scene_helpers[i].size; b++)
            padding &= bytes[b] == 0x90;
        if (memcmp(bytes, doa3_wind_scene_helpers[i].bytes,
                   doa3_wind_scene_helpers[i].size) &&
            (high || !padding))
            return false;
    }
    *enabled = high;
    return true;
}
static bool doa3_wind_scene_target(Doa3Read read, void *opaque, unsigned fps,
                                   bool *enable)
{
    *enable = false;
    if (fps != 0 && fps != 60 && fps != 90 && fps != 120)
        return false;
    uint8_t area, stage, bytes[4];
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1))
        return false;
    if (stage != 0x3d || (fps != 90 && fps != 120))
        return true;
    if (!read(opaque, 0x2fd558, bytes, 4) ||
        doa3_fps_u32(bytes) != (fps == 90 ? 0x3f2aaaab : 0x3f000000) ||
        !read(opaque, 0x8760a4, bytes, 4))
        return true;
    /* The original 0.3-speed path can leave a fraction of 1.2. One carry
     * suffices after adding either selected normal high-rate timestep. */
    *enable = doa3_fps_u32(bytes) <= 0x3fa00000;
    return true;
}
static bool doa3_wind_scene_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address, size;
        uint64_t hash;
    } spans[] = {
        { 0x1003fc, 125, UINT64_C(0xfef99ed2b39810fe) },
        { 0xf5ba0, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xf5bf2, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xf5e81, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xf4990, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xf94e0, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0xfe000, 62, UINT64_C(0x6474c14db7b3ee85) },
        { 0xfe38d, 64, UINT64_C(0x3248bda1113ef3c3) },
    };
    bool enabled;
    if (!doa3_wind_scene_mode(read, opaque, &enabled))
        return false;
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        uint8_t bytes[125];
        if (!read(opaque, spans[i].address, bytes, spans[i].size))
            return false;
        if (spans[i].address == 0x1003fc)
            memcpy(bytes + 107, doa3_wind_scene_source[0], 17);
        if (doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    }
    return true;
}
static bool doa3_wind_scene_plan(Doa3Read read, void *opaque, unsigned fps,
                                 Doa3WindScenePlan *plan)
{
    plan->count = 0;
    bool from, to;
    if (!doa3_wind_scene_mode(read, opaque, &from) ||
        !doa3_wind_scene_target(read, opaque, fps, &to))
        return false;
    if (from == to)
        return true;
    if (to)
        for (unsigned i = 0; i < 5; i++) {
            Doa3WindSceneWrite *write = &plan->writes[plan->count++];
            write->address = doa3_wind_scene_helpers[i].address;
            write->size = doa3_wind_scene_helpers[i].size;
            memcpy(write->bytes, doa3_wind_scene_helpers[i].bytes, write->size);
        }
    Doa3WindSceneWrite *source = &plan->writes[plan->count++];
    source->address = 0x100467;
    source->size = 17;
    memcpy(source->bytes, doa3_wind_scene_source[to], 17);
    return true;
}
#endif
