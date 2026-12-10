/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_RETAIN_PROFILES_H
#define XEMU_DOA3_RETAIN_PROFILES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Exact original USA source assets. Payload hashes cover unmodified file bytes.
 * These are eligibility facts, not permission to publish guest destinations.
 * Runtime must prove source identity/size/hash, allocation/mapping ownership,
 * and no live fill/eviction before redirecting a read. No allocator or writes. */
#define DOA3_RETAIN_SLOT_BYTES UINT32_C(0x001b2000)
#define DOA3_RETAIN_INDEX_BYTES 8192u
#define DOA3_RETAIN_PROFILE_COUNT 60u
typedef bool (*Doa3RetainRead)(void *, uint32_t, void *, unsigned);
typedef struct {
    uint16_t id;
    uint32_t bytes;
    uint32_t index_bytes;
    uint64_t source_fnv64;
} Doa3RetainProfile;
static const Doa3RetainProfile doa3_retain_profiles[] = {
    {0, 1205728, 4020, UINT64_C(0x1bd06a7b94e1e7f4)},
    {2, 27840, 1604, UINT64_C(0xc0fa29c5a4db8703)},
    {3, 10024, 1604, UINT64_C(0xe3f7f59b4c908414)},
    {4, 29976, 1604, UINT64_C(0x4116aa8362e6c0fc)},
    {5, 20412, 1604, UINT64_C(0x60ab7cfb80cab446)},
    {6, 19036, 1604, UINT64_C(0x2145804b24a762a1)},
    {7, 84664, 1604, UINT64_C(0xa9e1fdccde3d876a)},
    {8, 15424, 1604, UINT64_C(0xe1efa6edffbc2393)},
    {9, 11656, 1604, UINT64_C(0x3c957748b72d5cb5)},
    {10, 11868, 1604, UINT64_C(0x60b288709f90ef8f)},
    {11, 12288, 1604, UINT64_C(0x4d9cdcd234e132ee)},
    {12, 21464, 1604, UINT64_C(0xfd73cc15e76df2bf)},
    {13, 30800, 1604, UINT64_C(0x6755bb0787f16ffb)},
    {14, 14864, 1604, UINT64_C(0x9e6cdcfca0ee00cd)},
    {15, 34936, 1604, UINT64_C(0x0e8868239df2d6e0)},
    {16, 14760, 1604, UINT64_C(0x8a019d8c75c815e3)},
    {17, 19036, 1604, UINT64_C(0x2145804b24a762a1)},
    {18, 37088, 1604, UINT64_C(0x8231c1ac75ba640a)},
    {19, 26608, 1604, UINT64_C(0x4dee2d2174fc3195)},
    {20, 15920, 1604, UINT64_C(0x4ae37dee4e95681a)},
    {121, 1030900, 4004, UINT64_C(0xc1ef58962aeb46ef)},
    {122, 340960, 4004, UINT64_C(0x5afc5e5760d4bad9)},
    {152, 1416716, 4004, UINT64_C(0xb39135b91ef8185a)},
    {153, 310800, 4004, UINT64_C(0xe05f95fa574a6a7f)},
    {195, 1313040, 4004, UINT64_C(0x0cfb835efdeb8847)},
    {196, 564084, 4004, UINT64_C(0x34bcfd4877adfa85)},
    {231, 883568, 4004, UINT64_C(0x07a5216061aaac84)},
    {232, 572568, 4004, UINT64_C(0xcadf9de6f4e97a8c)},
    {262, 1313860, 4404, UINT64_C(0x79c176b97d9ea647)},
    {263, 863508, 4404, UINT64_C(0xdcfea8c50cf4daab)},
    {293, 1325660, 4020, UINT64_C(0x2d6084d85fb918e1)},
    {294, 515244, 4004, UINT64_C(0x6e31482356f1d882)},
    {366, 858852, 4004, UINT64_C(0x42cff5478f1bb37f)},
    {367, 982556, 4004, UINT64_C(0x24cf5152bf813cc3)},
    {404, 1230184, 4004, UINT64_C(0x64c951d124ba6b84)},
    {405, 847216, 4004, UINT64_C(0x6e5c4bf94177c03e)},
    {447, 1333424, 4004, UINT64_C(0x3e38563e481430a0)},
    {448, 309040, 4004, UINT64_C(0xde68404c64bbee9f)},
    {482, 1446604, 4004, UINT64_C(0xca32b6fed94adef0)},
    {483, 560096, 4004, UINT64_C(0x718dfbc39669c87b)},
    {514, 1612568, 4404, UINT64_C(0x6ec2798f65eed2b7)},
    {515, 352624, 4404, UINT64_C(0x0a1bd4d698ce4046)},
    {533, 1268424, 4004, UINT64_C(0xae79c3e3041fd9a1)},
    {534, 707228, 4004, UINT64_C(0xa13de5b6174170c6)},
    {574, 1084924, 4004, UINT64_C(0x15032ce7612fc7d8)},
    {575, 414948, 4004, UINT64_C(0xdaceb22ce6187a1a)},
    {613, 1455652, 4004, UINT64_C(0x67d9f96689ec1a6f)},
    {614, 734496, 4004, UINT64_C(0xaef1b3dba944233a)},
    {657, 869212, 4052, UINT64_C(0xc7d9ab19c1fc6b59)},
    {658, 481352, 4004, UINT64_C(0x416f1aefab01e571)},
    {669, 544524, 4404, UINT64_C(0x3b8ad2ab974eeae2)},
    {670, 336084, 4404, UINT64_C(0xe1ad624081917978)},
    {683, 1773780, 4004, UINT64_C(0x7a0bae532c84da44)},
    {684, 1630464, 4004, UINT64_C(0x1145f125269ec3af)},
    {702, 1563920, 4004, UINT64_C(0xf876ded532987020)},
    {703, 527488, 4004, UINT64_C(0x80df27bee1655f98)},
    {721, 1773780, 4004, UINT64_C(0x7a0bae532c84da44)},
    {722, 990412, 4004, UINT64_C(0x099ad5eb679fd681)},
    {729, 1407488, 4004, UINT64_C(0x7fb2e9c324d43f42)},
    {730, 102436, 4004, UINT64_C(0x2ad0748de05ad184)},
};
/* mode0..4, character0..25: exact WORDs read by7E940. Mode4 is
 * fingerprinted but deliberately excluded from shared-slot admission. */
static const uint16_t doa3_retain_ids[5][26] = {
    {121, 152, 195, 231, 262, 293, 366, 404, 447, 482, 404, 514, 533, 574, 613, 293, 404, 657, 669, 683, 702, 293, 293, 721, 729, 0},
    {122, 153, 196, 232, 263, 294, 367, 405, 448, 483, 405, 515, 534, 575, 614, 294, 405, 658, 670, 684, 703, 294, 294, 722, 730, 0},
    {122, 1045, 1040, 1041, 1044, 1042, 367, 1039, 448, 483, 405, 515, 1043, 1038, 614, 294, 294, 658, 670, 294, 294, 294, 294, 722, 730, 0},
    {121, 152, 195, 1035, 262, 1036, 366, 1034, 447, 1033, 404, 293, 1037, 1032, 482, 293, 404, 657, 152, 293, 293, 293, 293, 721, 729, 0},
    {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 9, 12, 13, 14, 15, 7, 9, 16, 17, 18, 19, 7, 7, 722, 20, 0},
};
static const struct { uint32_t address; unsigned bytes; uint64_t fnv64; }
doa3_retain_source_spans[] = {
    {0x7e940, 120, UINT64_C(0x5e75b8522bcd2e55)},
    {0x7f1a0, 128, UINT64_C(0x0bafe10d181443fc)},
    {0x7f220, 121, UINT64_C(0x9b2e43c8a3828baf)},
    {0x7f350, 83, UINT64_C(0xc5ebb807c35aa703)},
    {0x7f480, 128, UINT64_C(0x3deb1f7aa6a1ee4f)},
    {0x7f500, 128, UINT64_C(0x466faf9684036d4c)},
    {0x7f580, 14, UINT64_C(0x5f0a8d16f680ee49)},
    {0x80744, 81, UINT64_C(0x38f91b3a39ab3252)},
    {0x308568, 128, UINT64_C(0x8d14f5b4938940f4)},
    {0x3085e8, 128, UINT64_C(0x9f7ca1b2924be39b)},
    {0x308668, 128, UINT64_C(0x498d85e8d17c22cb)},
    {0x3086e8, 128, UINT64_C(0xec56d67dcc836f12)},
    {0x308768, 8, UINT64_C(0x0e7887a2fc729a50)},
};
static inline const Doa3RetainProfile *doa3_retain_profile(unsigned id)
{
    for (unsigned i = 0; i < DOA3_RETAIN_PROFILE_COUNT; i++) {
        if (doa3_retain_profiles[i].id == id) {
            return &doa3_retain_profiles[i];
        }
    }
    return NULL;
}
static inline const Doa3RetainProfile *doa3_retain_admit(
    unsigned bank, unsigned id, const uint8_t keys[4][8])
{
    const Doa3RetainProfile *profile = doa3_retain_profile(id);
    if (!keys || bank >= 4 || !profile || keys[bank][0] != 2 ||
        keys[bank][1] >= 26 || keys[bank][3] >= 4 ||
        doa3_retain_ids[keys[bank][3]][keys[bank][1]] != id) {
        return NULL;
    }
    for (unsigned other = 0; other < 4; other++) {
        if (other != bank && keys[other][0] == 1 &&
            keys[other][1] < 26 && keys[other][3] < 4 &&
            doa3_retain_ids[keys[other][3]][keys[other][1]] == id) {
            return profile;
        }
    }
    return NULL;
}
/* Bank0 is the first player main-motion owner, not the character-select
 * category4 preload. Prefer it only in actual game mode3; other modes/banks
 * retain the existing queued-duplicate policy and its complete guards. */
static inline const Doa3RetainProfile *doa3_retain_admit_mode(
    unsigned bank, unsigned id, const uint8_t keys[4][8], unsigned actual_mode)
{
    if (actual_mode != 3 || bank != 0) {
        return doa3_retain_admit(bank, id, keys);
    }
    const Doa3RetainProfile *profile = doa3_retain_profile(id);
    return keys && profile && keys[0][0] == 2 && keys[0][1] < 26 &&
        keys[0][3] < 4 && doa3_retain_ids[keys[0][3]][keys[0][1]] == id
        ? profile : NULL;
}
static inline bool doa3_retain_sources(Doa3RetainRead read, void *opaque)
{
    uint8_t buffer[128];
    if (!read) {
        return false;
    }
    for (unsigned i = 0;
         i < sizeof(doa3_retain_source_spans) / sizeof(*doa3_retain_source_spans);
         i++) {
        uint64_t hash = UINT64_C(14695981039346656037);
        unsigned n = doa3_retain_source_spans[i].bytes;
        if (!read(opaque, doa3_retain_source_spans[i].address, buffer, n)) {
            return false;
        }
        for (unsigned j = 0; j < n; j++) {
            hash = (hash ^ buffer[j]) * UINT64_C(1099511628211);
        }
        if (hash != doa3_retain_source_spans[i].fnv64) {
            return false;
        }
    }
    return true;
}
#endif
