/* Verified USA fixed native ticks for the original type-1 strand solver.
 * Render meshes still follow the current bone pose on every draw. */
#ifndef XEMU_DOA3_HAIR_H
#define XEMU_DOA3_HAIR_H
typedef struct Doa3HairSite {
    uint32_t address;
    unsigned size;
    uint8_t bytes[15];
} Doa3HairSite;
/* Each helper is in alignment padding following a guarded RET. The two
 * return redirects preserve both the original paused path and the stack.
 * PUSHAD/POPAD preserve the bone index and every other general register.
 * All helpers are immutable across rate switches and remain after OFF so
 * suspended guest return addresses continue to name valid instructions. */
static const Doa3HairSite doa3_hair_helpers[] = {
    {0x7e421, 15, {0x75, 0x43, 0x60, 0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0xeb, 0x67, 0x90, 0x90, 0x90}},
    {0x7e466, 10, {0xc7, 0x04, 0x24, 0xaf, 0x28, 0x04, 0x00, 0xc3, 0x90, 0x90}},
    {0x7e494, 12, {0x80, 0x3d, 0x5c, 0xd5, 0x2f, 0x00, 0x5a, 0x74, 0x26, 0xeb, 0x37, 0x90}},
    {0x7e4c3, 13, {0x6a, 0x03, 0x59, 0xf7, 0xf1, 0x85, 0xd2, 0x0f, 0x94, 0xc0, 0xeb, 0x37, 0x90}},
    {0x7e4d6, 10, {0x83, 0xe0, 0x01, 0xeb, 0x2b, 0x90, 0x90, 0x90, 0x90, 0x90}},
    {0x7e506, 10, {0x22, 0x05, 0x13, 0xe6, 0x48, 0x00, 0x61, 0x75, 0x29, 0xc3}},
    {0x7e538, 8, {0xc7, 0x04, 0x24, 0xaf, 0x28, 0x04, 0x00, 0xc3}},
};
static const uint8_t doa3_hair_caller[2][6] = {
    {0x0f, 0x85, 0x14, 0x03, 0x00, 0x00},
    {0x2e, 0xe8, 0x86, 0xbe, 0x03, 0x00},
};
/* A complete executable owner is either pristine, retained after OFF, or
 * fully installed with its call. Never accept a dangling/mixed helper set. */
static inline bool doa3_hair_profile(Doa3Read read, void *opaque)
{
    uint8_t bytes[15];
    bool native = false, installed = false;
    for (unsigned i = 0; i < sizeof(doa3_hair_helpers) / sizeof(doa3_hair_helpers[0]); i++) {
        const Doa3HairSite *site = &doa3_hair_helpers[i];
        if (!read(opaque, site->address, bytes, site->size)) return false;
        if (!memcmp(bytes, site->bytes, site->size)) {
            installed = true;
            continue;
        }
        for (unsigned j = 0; j < site->size; j++)
            if (bytes[j] != 0x90) return false;
        native = true;
    }
    if (native && installed) return false;
    return read(opaque, 0x42595, bytes, 6) &&
           (!memcmp(bytes, doa3_hair_caller[0], 6) ||
            (installed && !memcmp(bytes, doa3_hair_caller[1], 6)));
}
static inline bool doa3_hair_supported(Doa3Read read, void *opaque)
{
    static const struct { uint32_t address; unsigned size; uint64_t hash; } spans[] = {
        {0x42540, 85, UINT64_C(0x23b829869472f4c3)},
        {0x4259b, 103, UINT64_C(0x5d38f0c4c8f47c8c)},
        {0x428af, 32, UINT64_C(0x44b3620cb55f2bf4)},
        {0x1b5850, 66, UINT64_C(0x2bc8e72318ea78a8)},
        {0x7e420, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x7e465, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x7e493, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x7e4c2, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x7e4d5, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x7e505, 1, UINT64_C(0xaf647e4c8602ffd2)},
        {0x7e537, 1, UINT64_C(0xaf647e4c8602ffd2)},
    };
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++)
        if (!read(opaque, spans[i].address, bytes, spans[i].size) ||
            doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    return doa3_hair_profile(read, opaque);
}
#endif
