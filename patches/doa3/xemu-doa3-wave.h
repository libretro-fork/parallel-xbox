/* Experimental LOST WORLD LOWER wave time integration. Native DA770 uses
 * v'=a*h+b*v+c*Laplacian(h), h'=h+v'. For dt=60/fps, the owned rows below
 * use float32 b^dt and stiffness fitted to the native discrete modal
 * frequencies at Laplacian eigenvalues0 and-6. The modal fixture bounds period error
 * below0.25% and damping error below0.01%; actual contours/forcing still need
 * whole-core qualification. This is not exact fractional native simulation. */
#ifndef XEMU_DOA3_WAVE_H
#define XEMU_DOA3_WAVE_H
#define DOA3_WAVE_POINTS 1681u
#define DOA3_WAVE_STRIDE 48u
#define DOA3_WAVE_BYTES (DOA3_WAVE_POINTS * DOA3_WAVE_STRIDE)
typedef struct Doa3WaveClock {
    unsigned rate, interval, points;
    bool active;
    uint32_t base;
} Doa3WaveClock;
static const uint32_t doa3_wave_coefficients[3][3] = {
    {0x3f7eb852, 0x3c23d70a, 0xb851b717},
    {0x3f7f255d, 0x3b922aac, 0xb7ba91d3},
    {0x3f7f5bf4, 0x3b24aaf1, 0xb751fa89},
};
static bool doa3_wave_supported(Doa3Read read, void *opaque)
{
    uint8_t bytes[136];
    if (!read(opaque, 0x1048a0, bytes, sizeof(bytes))) return false;
    uint32_t interval = doa3_fps_u32(bytes + 15);
    if (interval != 10 && interval != 15 && interval != 20) return false;
    bytes[15] = 10;
    bytes[16] = bytes[17] = bytes[18] = 0;
    return doa3_fps_fingerprint(bytes, sizeof(bytes)) == UINT64_C(0xa58740be05c139e6);
}
static inline bool doa3_wave_values(Doa3Read read, void *opaque, Doa3WaveClock *clock)
{
    uint8_t bytes[32], area, stage, flag;
    memset(clock, 0, sizeof(*clock));
    if (!read(opaque, 0x1048af, bytes, 4)) return false;
    clock->interval = doa3_fps_u32(bytes);
    if (clock->interval != 10 && clock->interval != 15 && clock->interval != 20) return false;
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1)) return false;
    if (stage != 0x40) return true;
    if (!read(opaque, 0x8774d0, &flag, 1)) return false;
    if (flag != 1) return true;
    if (!read(opaque, 0x87cd08, bytes, 16) || doa3_fps_u32(bytes) != 0x3e970a3d) return false;
    for (unsigned mode = 0; mode < 3; mode++) {
        bool match = true;
        for (unsigned i = 0; i < 3; i++)
            match &= doa3_fps_u32(bytes + 4 + i * 4) == doa3_wave_coefficients[mode][i];
        if (match) clock->rate = 60 + mode * 30;
    }
    if (!clock->rate || !read(opaque, 0x488a3c + area * 12, bytes, 4)) return false;
    uint32_t arena = doa3_fps_u32(bytes);
    if (arena > UINT32_MAX - 0x40558 ||
        !read(opaque, arena, bytes, 32) ||
        doa3_fps_fingerprint(bytes, 32) != UINT64_C(0x4590e42e34968f38)) return false;
    uint32_t offset = doa3_fps_u32(bytes + 16);
    uint32_t count_offset = doa3_fps_u32(bytes + 28);
    if (!read(opaque, arena + count_offset, bytes, 4) ||
        doa3_fps_u32(bytes) != DOA3_WAVE_POINTS) return false;
    clock->base = arena + offset;
    if ((clock->base & 3) || clock->base > UINT32_MAX - DOA3_WAVE_BYTES) return false;
    clock->points = DOA3_WAVE_POINTS;
    clock->active = true;
    return true;
}
static inline float doa3_wave_velocity(float value, unsigned from, unsigned to)
{
    /* Stored v is displacement per solver turn. Preserve velocity in guest
     * seconds while leaving the current contour h completely untouched. */
    return (float)((double)value * from / to);
}
static inline void doa3_wave_apply_controls(Doa3Write write, void *opaque, unsigned fps,
                                       const Doa3WaveClock *clock)
{
    unsigned rate = fps == 90 || fps == 120 ? fps : 60;
    unsigned interval = clock->active ? rate / 6 : 10;
    uint8_t bytes[12];
    if (interval != clock->interval) {
        uint8_t word[4] = {interval, 0, 0, 0};
        write(opaque, 0x1048af, word, 4);
    }
    if (!clock->active || rate == clock->rate) return;
    unsigned mode = (rate - 60) / 30;
    for (unsigned i = 0; i < 3; i++)
        for (unsigned b = 0; b < 4; b++)
            bytes[4 * i + b] = doa3_wave_coefficients[mode][i] >> (8 * b);
    write(opaque, 0x87cd0c, bytes, sizeof(bytes));
}
#endif
