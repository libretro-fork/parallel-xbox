/* Verified USA stage41 authored crowd animation cadence. */
#ifndef XEMU_DOA3_CROWD_H
#define XEMU_DOA3_CROWD_H
typedef struct Doa3CrowdPlan {
    unsigned count;
    struct {
        uint32_t address, value;
        unsigned size;
    } writes[6];
} Doa3CrowdPlan;

static const struct {
    uint32_t address, native;
    unsigned size, kind;
} doa3_crowd_sites[] = {
    {0x1238a2, 0x297a, 2, 0}, {0x1238ac, 10, 4, 1}, {0x1238be, 0x2075, 2, 2},
    {0x1283b6, 0x227a, 2, 0}, {0x1283c6, 10, 4, 1}, {0x1283d8, 0x0675, 2, 2},
};
static uint32_t doa3_crowd_word(unsigned i, unsigned rate)
{
    if (rate == 60)
        return doa3_crowd_sites[i].native;
    switch (doa3_crowd_sites[i].kind) {
    case 0:
        return 0x00eb; /* Same two-byte boundary: JMP to fallthrough. */
    case 1:
        return rate == 90 ? 3 : 2;
    default:
        return doa3_crowd_sites[i].native - (rate == 90 ? 1 : 0);
    }
}
static bool doa3_crowd_rate(Doa3Read read, void *opaque, unsigned *rate)
{
    unsigned candidates = 7;
    for (unsigned i = 0; i < 6; i++) {
        uint8_t bytes[4] = {0};
        if (!read(opaque, doa3_crowd_sites[i].address, bytes, doa3_crowd_sites[i].size))
            return false;
        uint32_t value = doa3_fps_u32(bytes);
        for (unsigned mode = 0; mode < 3; mode++)
            if (value != doa3_crowd_word(i, 60 + mode * 30))
                candidates &= ~(1u << mode);
    }
    if (candidates != 1 && candidates != 2 && candidates != 4)
        return false;
    *rate = candidates == 1 ? 60 : candidates == 2 ? 90 : 120;
    return true;
}
static bool doa3_crowd_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address, size;
        uint64_t hash;
    } spans[] = {
        {0x123888, 88, UINT64_C(0xde72353f734296dc)},
        {0x12839c, 68, UINT64_C(0xe59bba108bc04638)},
    };
    unsigned rate;
    if (!doa3_crowd_rate(read, opaque, &rate))
        return false;
    for (unsigned s = 0; s < 2; s++) {
        uint8_t bytes[88];
        if (!read(opaque, spans[s].address, bytes, spans[s].size))
            return false;
        for (unsigned i = 0; i < 6; i++) {
            uint32_t address = doa3_crowd_sites[i].address;
            unsigned size = doa3_crowd_sites[i].size;
            if (address < spans[s].address || address + size > spans[s].address + spans[s].size)
                continue;
            for (unsigned b = 0; b < size; b++)
                bytes[address - spans[s].address + b] = doa3_crowd_sites[i].native >> (8 * b);
        }
        if (doa3_fps_fingerprint(bytes, spans[s].size) != spans[s].hash)
            return false;
    }
    return true;
}
static bool doa3_crowd_plan(Doa3Read read, void *opaque, unsigned selected, Doa3CrowdPlan *plan)
{
    plan->count = 0;
    unsigned from;
    uint8_t area, stage, step[4];
    if ((selected != 0 && selected != 60 && selected != 90 && selected != 120) ||
        !doa3_crowd_rate(read, opaque, &from) || !read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1) || !read(opaque, 0x2fd558, step, 4))
        return false;
    bool authored_slow = doa3_fps_u32(step) == 0x3e99999a;
    unsigned to =
        stage == 0x41 && !authored_slow && (selected == 90 || selected == 120) ? selected : 60;
    if (from == to)
        return true;
    for (unsigned i = 0; i < 6; i++) {
        uint32_t value = doa3_crowd_word(i, to);
        if (value == doa3_crowd_word(i, from))
            continue;
        unsigned j = plan->count++;
        plan->writes[j].address = doa3_crowd_sites[i].address;
        plan->writes[j].value = value;
        plan->writes[j].size = doa3_crowd_sites[i].size;
    }
    return true;
}
#endif
