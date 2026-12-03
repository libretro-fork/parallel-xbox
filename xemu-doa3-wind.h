/* Verified USA normal-stage wind-history producer cadence. */
#ifndef XEMU_DOA3_WIND_H
#define XEMU_DOA3_WIND_H
/* The existing SDK Present counter also travels with savestates. A normal
 * rendered frame calls the producer once; auxiliary stage draws bypass this
 * gate. Native history contents and native lag units remain owned by the game. */
typedef struct Doa3WindWrite {
    uint32_t address;
    unsigned size;
    bool code;
    uint8_t bytes[15];
} Doa3WindWrite;
typedef struct Doa3WindPlan {
    unsigned count;
    Doa3WindWrite writes[5];
} Doa3WindPlan;
static const struct {
    uint32_t address;
    unsigned size;
    uint8_t body[2][15];
} doa3_wind_helpers[] = {
    {0x153993, 5, {{0xe9, 0xf8, 0xfa, 0xff, 0xff}, {0xe9, 0xf8, 0xfa, 0xff, 0xff}}},
    {0x1539b1,
     14,
     {{0x80, 0x3d, 0xf8, 0x88, 0x86, 0x00, 0x00, 0x75, 0xd9, 0xe9, 0xd2, 0xf8, 0xff, 0xff},
      {0x80, 0x3d, 0xf8, 0x88, 0x86, 0x00, 0x00, 0x75, 0xd9, 0xe9, 0xd2, 0xf8, 0xff, 0xff}}},
    {0x153291,
     15,
     {{0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0x6a, 0x03, 0x59, 0xe9, 0xb5, 0x05, 0x00, 0x00},
      {0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0x6a, 0x02, 0x59, 0xe9, 0xb5, 0x05, 0x00, 0x00}}},
    {0x153855,
     11,
     {{0xf7, 0xf1, 0x85, 0xd2, 0x74, 0xf9, 0xe9, 0x30, 0xfc, 0xff, 0xff},
      {0xf7, 0xf1, 0x85, 0xd2, 0x75, 0xf9, 0xe9, 0x30, 0xfc, 0xff, 0xff}}},
};
static const uint8_t doa3_wind_calls[2][4] = {{0xc6, 0x3a, 0x07, 0x00}, {0xe7, 0x3f, 0x07, 0x00}};
static bool doa3_wind_device(Doa3Read read, void *opaque)
{
    uint8_t bytes[4];
    return read(opaque, 0x1c3390, bytes, 4) && doa3_fps_u32(bytes) == 0x1c0800;
}
static bool doa3_wind_mode(Doa3Read read, void *opaque, unsigned *mode)
{
    uint8_t call[4];
    if (!read(opaque, 0xdf9c6, call, 4))
        return false;
    unsigned candidates = 3;
    for (unsigned i = 0; i < 4; i++) {
        uint8_t bytes[15];
        if (!read(opaque, doa3_wind_helpers[i].address, bytes, doa3_wind_helpers[i].size))
            return false;
        bool native = true;
        for (unsigned j = 0; j < doa3_wind_helpers[i].size; j++)
            native &= bytes[j] == 0x90;
        bool known = native;
        for (unsigned m = 0; m < 2; m++) {
            bool match = !memcmp(bytes, doa3_wind_helpers[i].body[m], doa3_wind_helpers[i].size);
            known |= match;
            if (!match)
                candidates &= ~(1u << m);
        }
        if (!known)
            return false;
    }
    if (!memcmp(call, doa3_wind_calls[0], 4)) {
        *mode = 0;
        return true;
    }
    if (memcmp(call, doa3_wind_calls[1], 4) || (candidates != 1 && candidates != 2))
        return false;
    *mode = candidates == 1 ? 1 : 2;
    return true;
}
static bool doa3_wind_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address;
        unsigned size;
        uint64_t hash;
    } spans[] = {
        {0xdf9c0, 10, UINT64_C(0x62e7e58efe9345fe)},
        {0xe072d, 5, UINT64_C(0xc63d93d5df937599)},
        {0x153490, 128, UINT64_C(0x1bbca4692e1f863c)},
        {0x153510, 128, UINT64_C(0x0cd43c691978815a)},
        {0x153590, 128, UINT64_C(0xb1afe7f347b8c8f3)},
        {0x153610, 128, UINT64_C(0x7c85d7b8ad2b7c59)},
        {0x153690, 128, UINT64_C(0x071c049bb0794e36)},
        {0x153710, 128, UINT64_C(0x99526202ed63983e)},
        {0x153790, 77, UINT64_C(0x72dceac72196678d)},
        {0x153290, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x153854, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x153992, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x1539b0, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x1b5850, 66, UINT64_C(0x2bc8e72318ea78a8)},
        {0xdfcf0, 74, UINT64_C(0x278e87df05601a01)},
    };
    unsigned mode;
    if (!doa3_wind_mode(read, opaque, &mode))
        return false;
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        uint8_t bytes[128];
        if (!read(opaque, spans[i].address, bytes, spans[i].size))
            return false;
        if (spans[i].address == 0xdf9c0)
            memcpy(bytes + 6, doa3_wind_calls[0], 4);
        if (doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    }
    return true;
}
static bool doa3_wind_plan(Doa3Read read, void *opaque, unsigned selected, Doa3WindPlan *plan)
{
    plan->count = 0;
    unsigned mode;
    uint8_t area, step[4];
    if ((selected != 0 && selected != 60 && selected != 90 && selected != 120) ||
        !doa3_wind_mode(read, opaque, &mode) || !read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x2fd558, step, 4))
        return false;
    unsigned to = doa3_wind_device(read, opaque) &&
                          doa3_fps_u32(step) != 0x3e99999a && (selected == 90 || selected == 120)
                      ? (selected - 60) / 30
                      : 0;
    if (mode == to)
        return true;
    if (to)
        for (unsigned i = 0; i < 4; i++) {
            Doa3WindWrite *write = &plan->writes[plan->count++];
            write->address = doa3_wind_helpers[i].address;
            write->size = doa3_wind_helpers[i].size;
            write->code = true;
            memcpy(write->bytes, doa3_wind_helpers[i].body[to - 1], write->size);
        }
    Doa3WindWrite *caller = &plan->writes[plan->count++];
    caller->address = 0xdf9c6;
    caller->size = 4;
    caller->code = true;
    memcpy(caller->bytes, doa3_wind_calls[to != 0], 4);
    return true;
}
#endif
