/* Verified USA Ice Cave stage0x37 water-surface disturbance clock and velocity units. */
#ifndef XEMU_DOA3_SNOW_AMBIENT_H
#define XEMU_DOA3_SNOW_AMBIENT_H
typedef struct Doa3SnowAmbientWrite {
    uint32_t address;
    unsigned size;
    uint8_t bytes[15];
} Doa3SnowAmbientWrite;
typedef struct Doa3SnowAmbientPlan {
    unsigned count;
    Doa3SnowAmbientWrite writes[8];
} Doa3SnowAmbientPlan;
/* RNG remains called every rendered draw. Only the accepted native-time
 * depression opportunity is gated; height and velocity are not stepped here. */
static const struct {
    uint32_t address;
    unsigned size;
    uint8_t body[2][15];
} doa3_snow_ambient_helpers[] = {
    { 0xf7845,
      11,
      { { 0xe8, 0xc6, 0x24, 0x06, 0x00, 0x60, 0xe9, 0x91, 0x06, 0x00, 0x00 },
        { 0xe8, 0xc6, 0x24, 0x06, 0x00, 0x60, 0xe9, 0x91, 0x06, 0x00,
          0x00 } } },
    { 0xf7ee1,
      15,
      { { 0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0x6a, 0x03, 0x59, 0xe9,
          0x91, 0xe4, 0xff, 0xff },
        { 0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0x6a, 0x02, 0x59, 0xe9,
          0x91, 0xe4, 0xff, 0xff } } },
    { 0xf6381,
      15,
      { { 0xf7, 0xf1, 0x85, 0xd2, 0x0f, 0x84, 0x4f, 0x05, 0x00, 0x00, 0xe9,
          0xab, 0x05, 0x00, 0x00 },
        { 0xf7, 0xf1, 0x85, 0xd2, 0x0f, 0x85, 0x4f, 0x05, 0x00, 0x00, 0xe9,
          0xab, 0x05, 0x00, 0x00 } } },
    { 0xf693b, 2, { { 0x61, 0xc3 }, { 0x61, 0xc3 } } },
    { 0xf68da,
      6,
      { { 0x61, 0x83, 0x04, 0x24, 0x5a, 0xc3 },
        { 0x61, 0x83, 0x04, 0x24, 0x5a, 0xc3 } } },
    { 0xf6673,
      13,
      { { 0xd9, 0x05, 0x58, 0xd5, 0x1e, 0x00, 0xd8, 0x0d, 0x58, 0xd5, 0x2f,
          0x00, 0xc3 },
        { 0xd9, 0x05, 0x58, 0xd5, 0x1e, 0x00, 0xd8, 0x0d, 0x58, 0xd5, 0x2f,
          0x00, 0xc3 } } },
};
static const uint8_t doa3_snow_ambient_call[2][5] = {
    { 0xe8, 0xc0, 0x2b, 0x06, 0x00 }, { 0xe8, 0xf5, 0x06, 0x00, 0x00 }
};
/* CS CALL preserves the original six-byte FLD instruction boundary. */
static const uint8_t doa3_snow_ambient_threshold[2][6] = {
    { 0xd9, 0x05, 0x58, 0xd5, 0x1e, 0x00 },
    { 0x2e, 0xe8, 0xda, 0xf4, 0xff, 0xff }
};
static bool doa3_snow_ambient_mode(Doa3Read read, void *opaque, unsigned *mode)
{
    uint8_t call[5], threshold[6];
    if (!read(opaque, 0xf714b, call, 5) || !read(opaque, 0xf7193, threshold, 6))
        return false;
    bool high = !memcmp(call, doa3_snow_ambient_call[1], 5);
    if ((!high && memcmp(call, doa3_snow_ambient_call[0], 5)) ||
        memcmp(threshold, doa3_snow_ambient_threshold[high], 6))
        return false;
    unsigned candidates = 3;
    for (unsigned i = 0; i < 6; i++) {
        uint8_t bytes[15];
        if (!read(opaque, doa3_snow_ambient_helpers[i].address, bytes,
                  doa3_snow_ambient_helpers[i].size))
            return false;
        bool native = true;
        for (unsigned j = 0; j < doa3_snow_ambient_helpers[i].size; j++)
            native &= bytes[j] == 0x90;
        bool known = native;
        for (unsigned m = 0; m < 2; m++) {
            bool match = !memcmp(bytes, doa3_snow_ambient_helpers[i].body[m],
                                 doa3_snow_ambient_helpers[i].size);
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
static bool doa3_snow_ambient_target(Doa3Read read, void *opaque, unsigned fps,
                                     unsigned *target)
{
    uint8_t area, stage, bytes[4];
    *target = 0;
    if (fps != 0 && fps != 60 && fps != 90 && fps != 120)
        return false;
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1))
        return false;
    if (stage != 0x37 || (fps != 90 && fps != 120))
        return true;
    if (!read(opaque, 0x1c3390, bytes, 4) || doa3_fps_u32(bytes) != 0x1c0800)
        return true;
    if (!read(opaque, 0x2fd558, bytes, 4) ||
        doa3_fps_u32(bytes) != (fps == 90 ? 0x3f2aaaab : 0x3f000000))
        return true;
    *target = (fps - 60) / 30;
    return true;
}
static bool doa3_snow_ambient_plan(Doa3Read read, void *opaque, unsigned fps,
                                   Doa3SnowAmbientPlan *plan)
{
    plan->count = 0;
    unsigned from, to;
    if (!doa3_snow_ambient_mode(read, opaque, &from) ||
        !doa3_snow_ambient_target(read, opaque, fps, &to))
        return false;
    if (from == to)
        return true;
    if (to)
        for (unsigned i = 0; i < 6; i++) {
            Doa3SnowAmbientWrite *w = &plan->writes[plan->count++];
            w->address = doa3_snow_ambient_helpers[i].address;
            w->size = doa3_snow_ambient_helpers[i].size;
            memcpy(w->bytes, doa3_snow_ambient_helpers[i].body[to - 1],
                   w->size);
        }
    Doa3SnowAmbientWrite *w = &plan->writes[plan->count++];
    w->address = 0xf714b;
    w->size = 5;
    memcpy(w->bytes, doa3_snow_ambient_call[to != 0], 5);
    w = &plan->writes[plan->count++];
    w->address = 0xf7193;
    w->size = 6;
    memcpy(w->bytes, doa3_snow_ambient_threshold[to != 0], 6);
    return true;
}
#endif
