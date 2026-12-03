/* Snow blizzard force clock; native velocity units across OFF and saves. */
#ifndef XEMU_DOA3_BLIZZARD_H
#define XEMU_DOA3_BLIZZARD_H
#include "xemu-doa3-snowfall.h"
enum {
    DOA3_BLIZZARD_NATIVE_BYTES = 18,
    DOA3_BLIZZARD_BYTES = 551,
    DOA3_BLIZZARD_WRITES = 58
};
typedef struct Doa3BlizzardWrite {
    uint32_t address;
    unsigned size;
    uint8_t bytes[15];
} Doa3BlizzardWrite;
typedef struct Doa3BlizzardPlan {
    unsigned count;
    Doa3BlizzardWrite writes[DOA3_BLIZZARD_WRITES];
} Doa3BlizzardPlan;
static bool doa3_blizzard_supported(Doa3Read read, void *opaque)
{
    bool high;
    if (!doa3_blizzard_mode(read, opaque, &high) ||
        !doa3_snowfall_supported(read, opaque))
        return false;
    static const struct {
        uint32_t address, value;
    } constants[] = { { 0x207a14, 0x3a378034 }, { 0x207724, 0x399d4952 },
                      { 0x1ed798, 0x38d1b717 }, { 0x207a18, 0xbd99999a },
                      { 0x2077e8, 0xbcf5c28f }, { 0x207660, 0xbba3d70a },
                      { 0x1ed480, 0x3f000000 } };
    for (unsigned i = 0; i < sizeof(constants) / sizeof(constants[0]); i++) {
        uint8_t b[4];
        if (!read(opaque, constants[i].address, b, 4) ||
            doa3_fps_u32(b) != constants[i].value)
            return false;
    }
    return true;
}
static bool doa3_blizzard_plan(Doa3Read read, void *opaque, unsigned fps,
                               Doa3BlizzardPlan *plan)
{
    memset(plan, 0, sizeof(*plan));
    if (!doa3_blizzard_supported(read, opaque))
        return false;
    bool high = fps == 90 || fps == 120;
    if (high) {
        uint8_t area, stage, aux;
        if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
            !read(opaque, 0x484d74 + area, &stage, 1) ||
            !read(opaque, 0x8688f8, &aux, 1))
            return false;
        high = stage == 0x44 && !aux;
    }
    if (high)
        for (unsigned i = 0; i < sizeof(doa3_blizzard_helpers) /
                                     sizeof(doa3_blizzard_helpers[0]);
             i++) {
            Doa3BlizzardWrite *w = &plan->writes[plan->count++];
            w->address = doa3_blizzard_helpers[i].address;
            w->size = doa3_blizzard_helpers[i].size;
            memcpy(w->bytes, doa3_blizzard_helpers[i].bytes, w->size);
        }
    for (unsigned i = 0; i < 3; i++) {
        Doa3BlizzardWrite *w = &plan->writes[plan->count++];
        w->address = doa3_blizzard_sites[i].address;
        w->size = 6;
        memcpy(w->bytes,
               high ? doa3_blizzard_sites[i].owned :
                      doa3_blizzard_sites[i].native,
               6);
    }
    return true;
}
#endif
