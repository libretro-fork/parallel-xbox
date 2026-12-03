/* Original USA forest-leaf and aquarium animation clocks.
 * All addresses below belong to these stage routines or to verified alignment
 * padding following a RET. A callback can restore either caller without
 * invalidating a return address inside an installed helper. */
#ifndef XEMU_DOA3_AMBIENT_H
#define XEMU_DOA3_AMBIENT_H

typedef struct Doa3AmbientSite {
    uint32_t address;
    unsigned size;
    bool fish;
    uint8_t bytes[3][15];
} Doa3AmbientSite;

/* Bob phase uses eight fractional bits. At 120 Hz subtract 128 from the
 * low byte; at 90 use CMP CL,85 / SBB CL,85. The low byte sequences from
 * zero are 128,0 and 170,85,0. A subtraction without borrow crosses a native
 * tick: increment CH, AX and the stored fin age. The original sine lookup
 * uses the unmodified phase for this draw, and the original fin lookup sees
 * AX. The subroutines change no stack layout or floating-point state.
 *
 * The leaf helper calls the game's ordinary 15-bit RNG exactly once, then
 * computes (sample * 2731) >> 15. The stock 12-bit mask remains in place.
 * At 120 the original RNG and a smaller mask provide the half-size step. */
static const Doa3AmbientSite doa3_ambient_helpers[] = {
    { 0x159d36, 10, true, { { 0x72, 0x07, 0xfe, 0xc5, 0x40, 0x66, 0x89, 0x46, 0x3e, 0xc3 } } },
    { 0x159d51, 13, true, { { 0x80, 0xf9, 0x55, 0x80, 0xd9, 0x55, 0xeb, 0xdd, 0x80, 0xe9, 0x80, 0xeb, 0xd8 } } },
    { 0x159e01, 15, false, { { 0xe8, 0x0a, 0xff, 0xff, 0xff, 0x69, 0xc0, 0xab, 0x0a, 0x00, 0x00, 0xc1, 0xe8, 0x0f, 0xc3 } } },
};

static const Doa3AmbientSite doa3_ambient_callers[] = {
    { 0x1379c6, 1, true, { { 0xff },
        { 0x8b }, { 0x8b } } },
    { 0x1379e6, 6, true, { { 0x81, 0xc1, 0x00, 0x01, 0x00, 0x00 },
        { 0x2e, 0xe8, 0x65, 0x23, 0x02, 0x00 }, { 0x2e, 0xe8, 0x6d, 0x23, 0x02, 0x00 } } },
    { 0x14ccd7, 1, false, { { 0x0f },
        { 0x0f }, { 0x07 } } },
    { 0x14cd0b, 4, false, { { 0x01, 0xd0, 0x00, 0x00 },
        { 0xf2, 0xd0, 0x00, 0x00 }, { 0x01, 0xd0, 0x00, 0x00 } } },
    { 0x14cd15, 4, false, { { 0xf7, 0xcf, 0x00, 0x00 },
        { 0xe8, 0xd0, 0x00, 0x00 }, { 0xf7, 0xcf, 0x00, 0x00 } } },
};

static bool doa3_ambient_supported(Doa3Read read, void *opaque)
{
    static const struct { uint32_t address, length; uint64_t hash; } context[] = {
        { 0x1379bf, 7, UINT64_C(0xe7a04d58eacb4cce) },
        { 0x1379c7, 31, UINT64_C(0xefecb79f865581d7) },
        { 0x1379ec, 16, UINT64_C(0x71cd01ce84a0110b) },
        { 0x14ccc5, 18, UINT64_C(0x1540a189703455dc) },
        { 0x14ccd8, 51, UINT64_C(0xb3dfeeb28a925a5c) },
        { 0x14cd0f, 6, UINT64_C(0xa28f04792ee4d367) },
        { 0x14cd19, 46, UINT64_C(0xbfaa12c283f6c54d) },
        { 0x159d34, 2, UINT64_C(0x0959f507b5e63b35) },
        { 0x159d50, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0x159e00, 1, UINT64_C(0xaf647e4c8602ffd2) },
        { 0x18ee60, 34, UINT64_C(0xa874f2552881619f) },
    };
    uint8_t bytes[64];
    for (unsigned i = 0; i < sizeof(context) / sizeof(context[0]); i++) {
        if (!read(opaque, context[i].address, bytes, context[i].length) ||
            doa3_fps_fingerprint(bytes, context[i].length) != context[i].hash)
            return false;
    }
    for (unsigned i = 0; i < sizeof(doa3_ambient_helpers) / sizeof(doa3_ambient_helpers[0]); i++) {
        const Doa3AmbientSite *site = &doa3_ambient_helpers[i];
        if (!read(opaque, site->address, bytes, site->size))
            return false;
        if (!memcmp(bytes, site->bytes[0], site->size))
            continue;
        for (unsigned j = 0; j < site->size; j++)
            if (bytes[j] != 0x90)
                return false;
    }
    for (unsigned i = 0; i < sizeof(doa3_ambient_callers) / sizeof(doa3_ambient_callers[0]); i++) {
        const Doa3AmbientSite *site = &doa3_ambient_callers[i];
        if (!read(opaque, site->address, bytes, site->size) ||
            (memcmp(bytes, site->bytes[0], site->size) &&
             memcmp(bytes, site->bytes[1], site->size) &&
             memcmp(bytes, site->bytes[2], site->size)))
            return false;
    }
    return true;
}
#endif
