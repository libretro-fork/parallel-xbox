/* Verified USA Ice Cave stage0x37 ice animation clock. The authored asset contains
 * 42 discrete frames and retains its native animation cycle. */
#ifndef XEMU_DOA3_RETICLE_H
#define XEMU_DOA3_RETICLE_H
#define DOA3_RETICLE_WRITES 28u

typedef struct Doa3ReticleWrite {
    uint32_t address, value;
    unsigned size;
    bool code;
} Doa3ReticleWrite;
typedef struct Doa3ReticlePlan {
    unsigned count;
    Doa3ReticleWrite writes[DOA3_RETICLE_WRITES];
} Doa3ReticlePlan;

static const struct {
    uint32_t address, native;
    unsigned kind;
} doa3_reticle_sites[] = {
    { 0xf59c3, 0x00290566, 0 }, /* Replay: add 41 modulo 42. */
    { 0xf59cd, 0x0000002a, 1 }, { 0xf59ee, 0x0000002a, 1 },
    { 0xf6478, 0x0000002a, 1 }, /* Random initial phase. */
    { 0xf661c, 0x00002ab9, 2 }, /* Original MOV ECX,42 becomes one CALL. */
    { 0xf6620, 0xdff1f700, 3 }, /* Last CALL byte; original DIV/FNSTSW retained.
                                 */
    { 0xf59e6, 0xb70f4066, 5 }, { 0xf59fa, 0xb70f4066, 5 },
    { 0xf5a10, 0xb70f4066, 5 }, { 0xf5a26, 0xb70f4066, 5 },
    { 0xf5a3c, 0xb70f4066, 5 }, { 0xf5a52, 0xb70f4066, 5 },
};

static uint32_t doa3_reticle_word(unsigned site, unsigned rate)
{
    if (rate == 60)
        return doa3_reticle_sites[site].native;
    unsigned step = rate == 90 ? 4 : 3;
    switch (doa3_reticle_sites[site].kind) {
    case 0:
        return 0x00000566 | (252 - step) << 16;
    case 1:
        return 252;
    case 2:
        return UINT32_C(0x007400e8);
    case 3:
        return UINT32_C(0xdff1f700);
    default:
        /* add al,step replaces inc ax. Input is below252; even step4 cannot
         * overflow the byte, and the following divide reduces modulo252. */
        return 0xb70f0004 | step << 8;
    }
}

/* Keep every original downstream instruction boundary. The helper owns
 * its return plus the original16-byte argument area and jumps straight to
 * the asset lookup; restoring native source while suspended cannot replay
 * the DIV/status/store block. Its saved high phase remains untouched. */
static const struct {
    uint32_t address;
    unsigned size;
    uint8_t bytes[15];
} doa3_reticle_helpers[] = {
    { 0xfda21,
      14,
      { 0x6a, 0x06, 0x59, 0xf7, 0xf1, 0x89, 0xc2, 0xdf, 0xe0, 0xe9, 0x42, 0x01,
        0x00, 0x00 } },
    { 0xfdb71,
      12,
      { 0x83, 0xc4, 0x14, 0xf6, 0xc4, 0x44, 0x68, 0x32, 0x66, 0x0f, 0x00,
        0xc3 } },
};
static bool doa3_reticle_helpers_known(Doa3Read read, void *opaque,
                                       bool *installed)
{
    bool native = true, body = true;
    for (unsigned i = 0; i < 2; i++) {
        uint8_t bytes[15];
        if (!read(opaque, doa3_reticle_helpers[i].address, bytes,
                  doa3_reticle_helpers[i].size))
            return false;
        for (unsigned j = 0; j < doa3_reticle_helpers[i].size; j++)
            native &= bytes[j] == 0x90;
        body &= !memcmp(bytes, doa3_reticle_helpers[i].bytes,
                        doa3_reticle_helpers[i].size);
    }
    *installed = body;
    return native || body;
}
static bool doa3_reticle_rate(Doa3Read read, void *opaque, unsigned *rate)
{
    bool helpers;
    if (!doa3_reticle_helpers_known(read, opaque, &helpers))
        return false;
    unsigned candidates = 7;
    for (unsigned i = 0;
         i < sizeof(doa3_reticle_sites) / sizeof(doa3_reticle_sites[0]); i++) {
        uint8_t bytes[4];
        if (!read(opaque, doa3_reticle_sites[i].address, bytes, 4))
            return false;
        uint32_t value = doa3_fps_u32(bytes);
        for (unsigned mode = 0; mode < 3; mode++)
            if (value != doa3_reticle_word(i, 60 + mode * 30))
                candidates &= ~(1u << mode);
    }
    if (candidates != 1 && candidates != 2 && candidates != 4)
        return false;
    if (candidates != 1 && !helpers)
        return false;
    *rate = candidates == 1 ? 60 : candidates == 2 ? 90 : 120;
    return true;
}

static bool doa3_reticle_supported(Doa3Read read, void *opaque)
{
    static const struct {
        uint32_t address, size;
        uint64_t hash;
    } spans[] = {
        { 0xf59a0, 202, UINT64_C(0xf7627b869240f403) },
        { 0xf6450, 56, UINT64_C(0x6a723fcc891b01ed) },
        { 0xf6510, 355, UINT64_C(0x7f39ec944ee46e89) },
    };
    unsigned rate;
    if (!doa3_reticle_rate(read, opaque, &rate))
        return false;
    for (unsigned i = 0; i < 2; i++) {
        uint8_t ret;
        if (!read(opaque, doa3_reticle_helpers[i].address - 1, &ret, 1) ||
            ret != 0xc3)
            return false;
    }
    for (unsigned s = 0; s < 3; s++) {
        uint8_t bytes[355];
        if (!read(opaque, spans[s].address, bytes, spans[s].size))
            return false;
        for (unsigned i = 0;
             i < sizeof(doa3_reticle_sites) / sizeof(doa3_reticle_sites[0]);
             i++) {
            uint32_t address = doa3_reticle_sites[i].address;
            if (address < spans[s].address ||
                address + 4 > spans[s].address + spans[s].size)
                continue;
            uint32_t native = doa3_reticle_sites[i].native;
            for (unsigned b = 0; b < 4; b++)
                bytes[address - spans[s].address + b] = native >> (8 * b);
        }
        if (doa3_fps_fingerprint(bytes, spans[s].size) != spans[s].hash)
            return false;
    }
    return true;
}

static bool doa3_reticle_plan(Doa3Read read, void *opaque, unsigned selected,
                              Doa3ReticlePlan *plan)
{
    plan->count = 0;
    unsigned from;
    uint8_t area, stage;
    if ((selected != 0 && selected != 60 && selected != 90 &&
         selected != 120) ||
        !doa3_reticle_rate(read, opaque, &from) ||
        !read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1))
        return false;
    unsigned to =
        stage == 0x37 && (selected == 90 || selected == 120) ? selected : 60;
    if (from == to)
        return true;
    uint16_t phases[6];
    for (unsigned i = 0; i < 6; i++) {
        uint8_t bytes[2];
        if (!read(opaque, 0x37e1d6 + 16 * i, bytes, 2))
            return false;
        phases[i] = bytes[0] | (uint16_t)bytes[1] << 8;
        if (phases[i] >= (from == 60 ? 42 : 252))
            return false;
    }
    for (unsigned i = 0;
         i < sizeof(doa3_reticle_sites) / sizeof(doa3_reticle_sites[0]); i++) {
        uint32_t value = doa3_reticle_word(i, to);
        if (value != doa3_reticle_word(i, from))
            plan->writes[plan->count++] =
                (Doa3ReticleWrite){ doa3_reticle_sites[i].address, value, 4,
                                    true };
    }
    if (to != 60)
        for (unsigned h = 0; h < 2; h++)
            for (unsigned offset = 0; offset < doa3_reticle_helpers[h].size;
                 offset += 4) {
                unsigned n = doa3_reticle_helpers[h].size - offset;
                if (n > 4)
                    n = 4;
                uint8_t current[4];
                if (!read(opaque, doa3_reticle_helpers[h].address + offset,
                          current, n)) {
                    plan->count = 0;
                    return false;
                }
                if (memcmp(current, doa3_reticle_helpers[h].bytes + offset,
                           n)) {
                    uint32_t value = 0;
                    for (unsigned b = 0; b < n; b++)
                        value |=
                            (uint32_t)doa3_reticle_helpers[h].bytes[offset + b]
                            << (8 * b);
                    plan->writes[plan->count++] = (Doa3ReticleWrite){
                        doa3_reticle_helpers[h].address + offset, value, n, true
                    };
                }
            }
    if ((from == 60) != (to == 60))
        for (unsigned i = 0; i < 6; i++)
            plan->writes[plan->count++] = (Doa3ReticleWrite){
                0x37e1d6 + 16 * i, from == 60 ? phases[i] * 6u : phases[i] / 6u,
                2, false
            };
    return true;
}
#endif
