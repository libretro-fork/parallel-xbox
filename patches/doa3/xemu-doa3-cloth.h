/* Verified USA Hitomi gi response, with reachable guest owners only. */
#ifndef XEMU_DOA3_CLOTH_H
#define XEMU_DOA3_CLOTH_H
#define DOA3_CLOTH_MAX_WRITES 4
#define DOA3_CLOTH_PARAMETER_BYTES 20
static const uint32_t doa3_cloth_response[3][5] = {
    { 0x3b83126e, 0x3f800000, 0x3e4ccccc, 0x3dcccccc, 0x3e4ccccc },
    { 0x3b071e7b, 0x3f397138, 0x3eaa57b3, 0x3d531fa0, 0x3de9c799 },
    { 0x3aa600a9, 0x3f124e98, 0x3edd02dd, 0x3d01b084, 0x3d963892 },
};
typedef struct Doa3ClothWrite {
    uint32_t address;
    uint8_t bytes[20];
} Doa3ClothWrite;
typedef struct Doa3ClothPlan {
    unsigned count;
    Doa3ClothWrite writes[DOA3_CLOTH_MAX_WRITES];
} Doa3ClothPlan;
static inline bool doa3_cloth_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address;
        unsigned size;
        uint64_t hash;
    } spans[] = {
        { 0x47e80, 128, UINT64_C(0x51491d46d8df1fea) },
        { 0x47f00, 128, UINT64_C(0xca3c6062273f7415) },
        { 0x47f80, 13, UINT64_C(0x65b3ed5343973bcb) },
        { 0x47bc0, 128, UINT64_C(0x00580e3b0a751a40) },
        { 0x47c40, 50, UINT64_C(0xa50cbfb22c968b5e) },
        { 0x43a60, 128, UINT64_C(0x9b5ab037b3e12f43) },
        { 0x43cb4, 59, UINT64_C(0x8d6ab85bab52665d) },
        { 0x42a90, 62, UINT64_C(0x7e00082cba6da61d) },
        { 0x42b56, 115, UINT64_C(0x366479a2e2aca18e) },
        { 0x42bc7, 96, UINT64_C(0x8647f35b2f33313d) },
        { 0x42c99, 65, UINT64_C(0x59266f35744d7fad) },
    };
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++)
        if (!read(opaque, spans[i].address, bytes, spans[i].size) ||
            doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    return true;
}

static inline bool doa3_cloth_span(uint32_t address, unsigned size)
{
    return address && !(address & 3) && address <= UINT32_MAX - size;
}

static inline bool doa3_cloth_overlap(uint32_t a, unsigned an, uint32_t b,
                                      unsigned bn)
{
    return (uint64_t)a + an > b && (uint64_t)b + bn > a;
}
/* The two fixed rest-pose anchor arrays identify this gi independently of
 * allocation address, dynamic bone pose and mutable response coefficients.
 * Hash only when a response write is needed; steady/native scans do not read
 * these arrays. No asset bytes are distributed in this helper. */
static inline bool doa3_cloth_geometry(Doa3Read read, void *opaque,
                                       uint32_t anchor, unsigned role)
{
    static const uint64_t expected[2] = { UINT64_C(0xa72de2fd6871f770),
                                          UINT64_C(0x8b9b6318a6f6fa54) };
    uint64_t hash = UINT64_C(14695981039346656037);
    uint8_t bytes[64];
    if (role >= 2 || !doa3_cloth_span(anchor, 43 * 16))
        return false;
    for (unsigned offset = 0; offset < 43 * 16;) {
        unsigned n = 43 * 16 - offset;
        if (n > sizeof(bytes))
            n = sizeof(bytes);
        if (!read(opaque, anchor + offset, bytes, n))
            return false;
        for (unsigned i = 0; i < n; i++) {
            hash ^= bytes[i];
            hash *= UINT64_C(1099511628211);
        }
        offset += n;
    }
    return hash == expected[role];
}

static inline int doa3_cloth_response_index(const uint8_t *bytes)
{
    for (unsigned row = 0; row < 3; row++) {
        bool match = true;
        for (unsigned i = 0; i < 5; i++)
            match &= doa3_fps_u32(bytes + i * 4) == doa3_cloth_response[row][i];
        if (match)
            return row;
    }
    return -1;
}

static inline bool doa3_cloth_add(Doa3ClothPlan *plan, uint32_t address,
                                  unsigned row)
{
    for (unsigned i = 0; i < plan->count; i++) {
        if (plan->writes[i].address == address)
            return true;
        if (doa3_cloth_overlap(address, 20, plan->writes[i].address, 20))
            return false;
    }
    if (plan->count == DOA3_CLOTH_MAX_WRITES)
        return false;
    Doa3ClothWrite *w = &plan->writes[plan->count++];
    w->address = address;
    for (unsigned i = 0; i < 5; i++)
        for (unsigned j = 0; j < 4; j++)
            w->bytes[i * 4 + j] = doa3_cloth_response[row][i] >> (8 * j);
    return true;
}
/* Follow the two live actor blocks and their exact two-record type5 owner
 * tables. Never retain/write an unlinked pointer. Unknown costumes or response
 * tuples are left alone; an unreadable active candidate aborts this plan. */
static inline bool doa3_cloth_plan(Doa3Read read, void *opaque, unsigned fps,
                                   Doa3ClothPlan *plan)
{
    memset(plan, 0, sizeof(*plan));
    if (fps && fps != 60 && fps != 90 && fps != 120)
        return false;
    unsigned target = fps == 90 ? 1 : fps == 120 ? 2 : 0;
    for (unsigned player = 0; player < 2; player++) {
        uint8_t binding[3], model[2];
        uint8_t header[9];
        uint8_t records[24];
        uint8_t desc[2][52];
        uint32_t actor;
        uint32_t ptr[2];
        uint32_t anchor[2];
        uint32_t nodes[2];
        if (!read(opaque, 0x484c49 + player * 0x68, binding, sizeof(binding)))
            return false;
        if (binding[0] != 14)
            continue;
        /* 47E9E/47EA1 binds the player to its model bank; 47F88 passes
         * that bank through 47BC0 to 43A60. A bank is not a player index.
         * Pin both cached model identity bytes before following its owners. */
        if (binding[2] >= 4 ||
            !read(opaque, 0x46ba44 + binding[2] * 10, model, sizeof(model)) ||
            memcmp(binding, model, sizeof(model)))
            return false;
        actor = 0x3c8408 + binding[2] * 0x215a0;
        if (!read(opaque, actor, header, sizeof(header)))
            return false;
        if (header[8] != 2)
            continue;
        if (!read(opaque, actor + 0x14c54, records, sizeof(records)))
            return false;
        bool candidate = true;
        for (unsigned i = 0; i < 2; i++) {
            ptr[i] = doa3_fps_u32(records + i * 12 + 4);
            nodes[i] = doa3_fps_u32(records + i * 12 + 8);
            candidate &= doa3_fps_u32(records + i * 12) == 43 &&
                         doa3_cloth_span(ptr[i], 52) &&
                         doa3_cloth_span(nodes[i], 43 * 64);
        }
        if (!candidate)
            continue;
        for (unsigned i = 0; i < 2; i++)
            if (!read(opaque, ptr[i], desc[i], sizeof(desc[i])))
                return false;
        if (doa3_fps_u32(desc[0]) != 0x000c0006 ||
            doa3_fps_u32(desc[1]) != 0x001b000c)
            continue;
        int row = doa3_cloth_response_index(desc[0] + 4);
        if (row < 0 || row != doa3_cloth_response_index(desc[1] + 4))
            continue;
        if ((unsigned)row == target)
            continue;
        for (unsigned i = 0; i < 2; i++) {
            anchor[i] = doa3_fps_u32(desc[i] + 28);
            candidate &= doa3_fps_u32(desc[i] + 24) == 0x3ccccccc &&
                         !doa3_fps_u32(desc[i] + 32) &&
                         !doa3_fps_u32(desc[i] + 40) &&
                         !doa3_fps_u32(desc[i] + 48);
            candidate &= doa3_cloth_span(anchor[i], 43 * 16) &&
                         doa3_cloth_span(doa3_fps_u32(desc[i] + 36), 4) &&
                         doa3_cloth_span(doa3_fps_u32(desc[i] + 44), 4);
        }
        candidate &= doa3_fps_u32(desc[0] + 44) == doa3_fps_u32(desc[1] + 44);
        candidate &= !doa3_cloth_overlap(ptr[0], 52, ptr[1], 52) &&
                     !doa3_cloth_overlap(nodes[0], 43 * 64, nodes[1], 43 * 64);
        for (unsigned i = 0; i < 2; i++)
            for (unsigned j = 0; j < 2; j++)
                candidate &=
                    !doa3_cloth_overlap(ptr[i] + 4, 20, anchor[j], 43 * 16);
        if (!candidate)
            continue;
        if (!doa3_cloth_geometry(read, opaque, anchor[0], 0) ||
            !doa3_cloth_geometry(read, opaque, anchor[1], 1))
            continue;
        for (unsigned i = 0; i < 2; i++)
            if (!doa3_cloth_add(plan, ptr[i] + 4, target))
                return false;
    }
    return true;
}
#endif
