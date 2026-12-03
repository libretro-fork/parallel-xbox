/* Original USA command-parser clocks. No recipe or input history is replaced. */
#ifndef XEMU_DOA3_COMMAND_H
#define XEMU_DOA3_COMMAND_H

enum { DOA3_COMMAND_SITES = 7 };
/* Timeout, history skip, lower/upper action-age bounds, action buffering,
 * and both minimum-hold predicates use the same authored60-tick units. */
static const uint32_t doa3_command_sib[DOA3_COMMAND_SITES] = {
    0x1b6bf, 0x1b6fb, 0x1bd27, 0x1bd58, 0x1c60c, 0x1cf0f, 0x1d0ba};
static const uint32_t doa3_command_magic[DOA3_COMMAND_SITES] = {
    0x1b6c2, 0x1b6fe, 0x1bd2a, 0x1bd5b, 0x1c60f, 0x1cf12, 0x1d0bd};
static const bool doa3_command_minimum[DOA3_COMMAND_SITES] = {
    false, false, true, false, false, true, true};

/* Fixed recovery/transition gates compare the monotonic per-draw age.
 * Initial-frame predicates stay at0/1. Timed3/5-tick events still fire once,
 * and higher ages retain native real-time boundaries at each output rate. */
static const struct {
    uint32_t address;
    uint8_t value[3];
    uint64_t hash;
} doa3_command_gates[] = {
    {0x11543, {7, 12, 15}, UINT64_C(0x7e43b63db17a7e72)},
    {0x131fe, {8, 15, 20}, UINT64_C(0xbb33cf1a8d89959b)},
    {0x13b3a, {8, 15, 20}, UINT64_C(0xb49230572fb38e2a)},
    {0x13c21, {8, 15, 20}, UINT64_C(0x7893ad72c2620654)},
    {0x13c71, {8, 15, 20}, UINT64_C(0x5573e2ecbe4bcc95)},
    {0x141f4, {7, 12, 15}, UINT64_C(0x66e59f239daef380)},
    {0x14216, {5, 9, 11}, UINT64_C(0xbc971999269134c3)},
    {0x14267, {7, 12, 15}, UINT64_C(0x0d6028e278c5ce0e)},
    {0x14515, {8, 15, 20}, UINT64_C(0x998ce450e73cd703)},
    {0x15ae7, {236, 60, 120}, UINT64_C(0x3fdf0ab4411783c8)},
    {0x15d1d, {8, 15, 20}, UINT64_C(0xbc88ae9b220ffe26)},
    {0x1aebe, {8, 15, 20}, UINT64_C(0x7d3afb28505e7b92)},
    {0x1b327, {7, 12, 15}, UINT64_C(0x32e699b25d6bf883)},
    {0x1b356, {7, 12, 15}, UINT64_C(0x054ee6a2d108ebdf)},
    {0x1b380, {5, 9, 11}, UINT64_C(0x14fea4ee963b499b)},
    {0x20279, {8, 13, 17}, UINT64_C(0x32b84c8eb52be9c9)},
    {0x20350, {7, 12, 15}, UINT64_C(0xb27193774f4ef0a2)},
    {0x1530f, {3, 5, 6}, UINT64_C(0xa254dfea5ea21468)},
    {0x15759, {5, 8, 10}, UINT64_C(0x51b4c3b67dde2bc3)},
    {0x17bb0, {60, 90, 120}, UINT64_C(0x283b512f2bbc4d00)},
    {0x17f65, {60, 90, 120}, UINT64_C(0x2021a529772d7b15)},
    {0x14027, {2, 3, 4}, UINT64_C(0x34241dd4665d743a)},
    {0x2058f, {253, 10, 20}, UINT64_C(0x1325faf148c3c740)},
    {0x20621, {253, 10, 20}, UINT64_C(0xbea270c900545a93)},
    {0x207db, {253, 10, 20}, UINT64_C(0x7af29fef24b72dd0)},
    {0x129d8, {1, 2, 2}, UINT64_C(0x99055b718f4cfec1)},
    {0x12a41, {8, 15, 20}, UINT64_C(0x76721c5fb7083e8d)},
    {0x12a1a, {13, 23, 30}, UINT64_C(0x53001e68ab14dd9d)},
    {0x1f5ab, {10, 18, 24}, UINT64_C(0x63d2450caaf3ea73)},
    {0x1f5fe, {6, 11, 14}, UINT64_C(0x5dc5911c9261d98e)},
    {0x1faec, {10, 18, 24}, UINT64_C(0x18c6ebd447cb1327)},
    {0x1f9fd, {6, 9, 12}, UINT64_C(0xcce5611da620aee3)},
    /* Coordinates into the run-length ring: these are not elapsed durations. */
    {0x1f63d, {2, 2, 2}, UINT64_C(0x2836328a2944f6d5)},
    {0x1fb06, {2, 2, 2}, UINT64_C(0x8e6691cf7c40e633)},
    {0x1fa4c, {2, 2, 2}, UINT64_C(0x3ae70363fef65fa3)},
    {0x1fd18, {2, 2, 2}, UINT64_C(0xacea31e915601eeb)},
    {0x20426, {2, 4, 5}, UINT64_C(0x68c98975917062ac)},
    {0x20722, {2, 4, 5}, UINT64_C(0xea47b4af784e13e8)},
    {0x20418, {1, 3, 3}, UINT64_C(0x9811655753f325b8)},
};
enum { DOA3_COMMAND_GATES = sizeof(doa3_command_gates) / sizeof(doa3_command_gates[0]) };

static uint8_t doa3_command_gate_value(unsigned site, unsigned rate)
{
    return doa3_command_gates[site].value[rate == 120 ? 2 : rate == 90 ? 1 : 0];
}

static bool doa3_command_gates_epoch(Doa3Read read, void *opaque, unsigned rate,
                                      unsigned wide_gates, bool grace3)
{
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++) {
        uint8_t value;
        uint32_t address = doa3_command_gates[i].address;
        uint8_t expected = doa3_command_gate_value(i, i >= wide_gates ? 60 : rate);
        if (!grace3 && i < wide_gates && (address == 0x20426 || address == 0x20722))
            expected = rate == 120 ? 4 : rate == 90 ? 3 : 2;
        if (!read(opaque, address, &value, 1) || value != expected) return false;
    }
    return true;
}
static bool doa3_command_gates_profile(Doa3Read read, void *opaque, unsigned rate,
                                      unsigned wide_gates)
{
    return doa3_command_gates_epoch(read, opaque, rate, wide_gates, true);
}

/* Keep scaled skip/hold durations in the existing16-bit parser fields.
 * Hold temporaries reuse the four-byte argument slot after ESI owns its
 * pointer. Same-length stores/loads consume only the resulting low word.
 * The skip stub preserves the native MOVZX CX,AL branch and stays inertly
 * installed after OFF so a suspended guest instruction can finish safely. */
static const struct {
    uint32_t address;
    unsigned size;
    uint32_t native, wide;
    bool retained;
} doa3_command_words[] = {
    {0x1b6d4, 4, UINT32_C(0x90909090), UINT32_C(0x39ebca8b), true},
    {0x1b70b, 2, UINT32_C(0x0000c28a), UINT32_C(0x0000c7eb), false},
    {0x1cf04, 1, UINT32_C(0x00000088), UINT32_C(0x00000089), false},
    {0x1cf1f, 1, UINT32_C(0x00000088), UINT32_C(0x00000089), false},
    {0x1d035, 1, UINT32_C(0x0000008a), UINT32_C(0x0000008b), false},
    {0x1d03a, 1, UINT32_C(0x000000b6), UINT32_C(0x000000b7), false},
    {0x1d04c, 4, UINT32_C(0xc1b60f66), UINT32_C(0xc18b2e66), false},
    {0x1d0af, 1, UINT32_C(0x00000088), UINT32_C(0x00000089), false},
    {0x1d0ca, 1, UINT32_C(0x00000088), UINT32_C(0x00000089), false},
    {0x1d16d, 1, UINT32_C(0x0000008a), UINT32_C(0x0000008b), false},
    {0x1d172, 1, UINT32_C(0x000000b6), UINT32_C(0x000000b7), false},
    {0x1d185, 4, UINT32_C(0xc1b60f66), UINT32_C(0xc18b2e66), false},
    {0xa6b41, 4, UINT32_C(0x90909090), UINT32_C(0x0e6feae8), true},
    {0xa6b45, 4, UINT32_C(0x90909090), UINT32_C(0xffff3d00), true},
    {0xa6b49, 4, UINT32_C(0x90909090), UINT32_C(0x02760000), true},
    {0xa6b4d, 3, UINT32_C(0x00909090), UINT32_C(0x00c312eb), true},
    {0xa6b61, 4, UINT32_C(0x90909090), UINT32_C(0xc3ffc883), true},
    {0xa7115, 4, UINT32_C(0x002fd558), UINT32_C(0x000a6ba1), false},
    {0xa7138, 4, UINT32_C(0x002fd558), UINT32_C(0x000a6ba1), false},
    {0xa715b, 4, UINT32_C(0x002fd558), UINT32_C(0x000a6ba1), false},
    {0xa7189, 4, UINT32_C(0x002fd558), UINT32_C(0x000a6ba1), false},
    {0xa71ac, 4, UINT32_C(0x002fd558), UINT32_C(0x000a6ba1), false},
    {0xa7120, 4, UINT32_C(0x000e6a0c), UINT32_C(0xfffffa1d), false},
    {0xa7143, 4, UINT32_C(0x000e69e9), UINT32_C(0xfffff9fa), false},
    {0xa7166, 4, UINT32_C(0x000e69c6), UINT32_C(0xfffff9d7), false},
    {0xa7194, 4, UINT32_C(0x000e6998), UINT32_C(0xfffff9a9), false},
    {0xa71b7, 4, UINT32_C(0x000e6975), UINT32_C(0xfffff986), false},
    {0x1ce24, 2, UINT32_C(0x00001275), UINT32_C(0x00007feb), false},
    {0x1cea5, 4, UINT32_C(0x90909090), UINT32_C(0x74ff8566), true},
    {0x1cea9, 4, UINT32_C(0x90909090), UINT32_C(0x9cd2e98e), true},
    {0x1cead, 2, UINT32_C(0x00009090), UINT32_C(0x00000008), true},
    {0xa6b81, 4, UINT32_C(0x90909090), UINT32_C(0x02ff8366), true},
    {0xa6b85, 4, UINT32_C(0x90909090), UINT32_C(0x62ad870f), true},
    {0xa6b89, 4, UINT32_C(0x90909090), UINT32_C(0x96e9fff7), true},
    {0xa6b8d, 3, UINT32_C(0x00909090), UINT32_C(0x00fff762), true},
    {0xa6a81, 4, UINT32_C(0x90909090), UINT32_C(0x04b70f50), true},
    {0xa6a85, 4, UINT32_C(0x90909090), UINT32_C(0xf88348c1), true},
    {0xa6a89, 4, UINT32_C(0x90909090), UINT32_C(0xc019f502), true},
    {0xa6a8d, 2, UINT32_C(0x00009090), UINT32_C(0x0000c358), true},
    {0x1ce3c, 4, UINT32_C(0xc13c8366), UINT32_C(0x089c40e8), false},
    {0x1ce40, 1, UINT32_C(0x00000001), UINT32_C(0x00000000), false},
    {0x1cdd4, 4, UINT32_C(0x25400d8b), UINT32_C(0xe627e92e), false},
    {0x1cdd8, 2, UINT32_C(0x0000003c), UINT32_C(0x0000ffff), false},
    {0x1b401, 4, UINT32_C(0x90909090), UINT32_C(0x25400d8b), true},
    {0x1b405, 4, UINT32_C(0x90909090), UINT32_C(0xc033003c), true},
    {0x1b409, 4, UINT32_C(0x90909090), UINT32_C(0x0001c4e9), true},
    {0x1b40d, 1, UINT32_C(0x00000090), UINT32_C(0x00000000), true},
    {0x1b5d2, 4, UINT32_C(0x90909090), UINT32_C(0xd1048b66), true},
    {0x1b5d6, 4, UINT32_C(0x90909090), UINT32_C(0x10462b66), true},
    {0x1b5da, 4, UINT32_C(0x90909090), UINT32_C(0x000063e9), true},
    {0x1b5de, 1, UINT32_C(0x00000090), UINT32_C(0x00000000), true},
    {0x1b642, 4, UINT32_C(0x90909090), UINT32_C(0x02f88348), true},
    {0x1b646, 4, UINT32_C(0x90909090), UINT32_C(0xe901408d), true},
    {0x1b64a, 4, UINT32_C(0x90909090), UINT32_C(0x00000374), true},
    {0x1b9c2, 4, UINT32_C(0x90909090), UINT32_C(0x1454820f), true},
    {0x1b9c6, 4, UINT32_C(0x90909090), UINT32_C(0x1de90000), true},
    {0x1b9ca, 3, UINT32_C(0x00909090), UINT32_C(0x00000014), true},
    {0x8a18b, 1, UINT32_C(0x00000074), UINT32_C(0x000000eb), false},
    {0x8a1b2, 1, UINT32_C(0x00000074), UINT32_C(0x000000eb), false},
    {0x8a319, 1, UINT32_C(0x00000074), UINT32_C(0x000000eb), false},
    {0x8b188, 1, UINT32_C(0x00000074), UINT32_C(0x000000eb), false},
    {0x64ab3, 4, UINT32_C(0x90909090), UINT32_C(0xe901fe83), true},
    {0x64ab7, 4, UINT32_C(0x90909090), UINT32_C(0x00000076), true},
    {0x64b31, 4, UINT32_C(0x90909090), UINT32_C(0x34fc870f), true},
    {0x64b35, 4, UINT32_C(0x90909090), UINT32_C(0x16e90000), true},
    {0x64b39, 3, UINT32_C(0x00909090), UINT32_C(0x00000001), true},
    {0x64c52, 4, UINT32_C(0x90909090), UINT32_C(0x0b703d80), true},
    {0x64c56, 4, UINT32_C(0x90909090), UINT32_C(0xe9010048), true},
    {0x64c5a, 4, UINT32_C(0x90909090), UINT32_C(0x00000044), true},
    {0x64ca2, 4, UINT32_C(0x90909090), UINT32_C(0x338b850f), true},
    {0x64ca6, 4, UINT32_C(0x90909090), UINT32_C(0x14e90000), true},
    {0x64caa, 3, UINT32_C(0x00909090), UINT32_C(0x00000000), true},
    {0x64cc1, 4, UINT32_C(0x90909090), UINT32_C(0x7b8db60f), true},
    {0x64cc5, 4, UINT32_C(0x90909090), UINT32_C(0x8300484c), true},
    {0x64cc9, 4, UINT32_C(0x90909090), UINT32_C(0xf3e902e9), true},
    {0x64ccd, 3, UINT32_C(0x00909090), UINT32_C(0x00000001), true},
    {0x64ec3, 4, UINT32_C(0x90909090), UINT32_C(0xe901f983), true},
    {0x64ec7, 4, UINT32_C(0x90909090), UINT32_C(0x00000028), true},
    {0x64ef3, 4, UINT32_C(0x90909090), UINT32_C(0x313a870f), true},
    {0x64ef7, 4, UINT32_C(0x90909090), UINT32_C(0x35e90000), true},
    {0x64efb, 3, UINT32_C(0x00909090), UINT32_C(0x00000001), true},
    {0x65033, 4, UINT32_C(0x90909090), UINT32_C(0x4c588d8b), true},
    {0x65037, 4, UINT32_C(0x90909090), UINT32_C(0x45e90048), true},
    {0x6503b, 3, UINT32_C(0x00909090), UINT32_C(0x00000000), true},
    {0x65083, 4, UINT32_C(0x90909090), UINT32_C(0x0000f981), true},
    {0x65087, 4, UINT32_C(0x90909090), UINT32_C(0x04e93f80), true},
    {0x6508b, 3, UINT32_C(0x00909090), UINT32_C(0x00000002), true},
    {0x65292, 4, UINT32_C(0x90909090), UINT32_C(0x2d9b850f), true},
    {0x65296, 4, UINT32_C(0x90909090), UINT32_C(0x4f8b0000), true},
    {0x6529a, 4, UINT32_C(0x90909090), UINT32_C(0x0253e908), true},
    {0x6529e, 2, UINT32_C(0x00009090), UINT32_C(0x00000000), true},
    {0x654f3, 4, UINT32_C(0x90909090), UINT32_C(0x0000f981), true},
    {0x654f7, 4, UINT32_C(0x90909090), UINT32_C(0x13e93f80), true},
    {0x654fb, 3, UINT32_C(0x00909090), UINT32_C(0x00000001), true},
    {0x65611, 4, UINT32_C(0x90909090), UINT32_C(0x2a1c850f), true},
    {0x65615, 4, UINT32_C(0x90909090), UINT32_C(0xe5e90000), true},
    {0x65619, 3, UINT32_C(0x00909090), UINT32_C(0x00000015), true},
    {0x66c01, 4, UINT32_C(0x90909090), UINT32_C(0xf8b50c8b), true},
    {0x66c05, 4, UINT32_C(0x90909090), UINT32_C(0xe9004bad), true},
    {0x66c09, 4, UINT32_C(0x90909090), UINT32_C(0x000005d5), true},
    {0x671e2, 4, UINT32_C(0x90909090), UINT32_C(0x0000f981), true},
    {0x671e6, 4, UINT32_C(0x90909090), UINT32_C(0xf6e93f80), true},
    {0x671ea, 3, UINT32_C(0x00909090), UINT32_C(0x00000000), true},
    {0x672e3, 4, UINT32_C(0x90909090), UINT32_C(0x0d4a850f), true},
    {0x672e7, 4, UINT32_C(0x90909090), UINT32_C(0xc9330000), true},
    {0x672eb, 1, UINT32_C(0x00000090), UINT32_C(0x000000c3), true},
    {0x68033, 4, UINT32_C(0x90909090), UINT32_C(0xc3ffc983), true},
    {0x68931, 4, UINT32_C(0x90909090), UINT32_C(0xffc17de8), true},
    {0x68935, 4, UINT32_C(0x90909090), UINT32_C(0x0757e9ff), true},
    {0x68939, 2, UINT32_C(0x00009090), UINT32_C(0x00000000), true},
    {0x69092, 4, UINT32_C(0x90909090), UINT32_C(0x4a98850f), true},
    {0x69096, 4, UINT32_C(0x90909090), UINT32_C(0xc0850012), true},
    {0x6909a, 4, UINT32_C(0x90909090), UINT32_C(0x0002a3e9), true},
    {0x6909e, 1, UINT32_C(0x00000090), UINT32_C(0x00000000), true},
    {0x69342, 4, UINT32_C(0x90909090), UINT32_C(0x47e8840f), true},
    {0x69346, 4, UINT32_C(0x90909090), UINT32_C(0xc88b0012), true},
    {0x6934a, 4, UINT32_C(0x90909090), UINT32_C(0x000083e9), true},
    {0x6934e, 1, UINT32_C(0x00000090), UINT32_C(0x00000000), true},
    {0x693d2, 4, UINT32_C(0x90909090), UINT32_C(0x83144f2b), true},
    {0x693d6, 4, UINT32_C(0x90909090), UINT32_C(0x55e901f9), true},
    {0x693da, 3, UINT32_C(0x00909090), UINT32_C(0x00000000), true},
    {0x69432, 4, UINT32_C(0x90909090), UINT32_C(0x46f8850f), true},
    {0x69436, 4, UINT32_C(0x90909090), UINT32_C(0xe5e90012), true},
    {0x6943a, 3, UINT32_C(0x00909090), UINT32_C(0x0000000e), true},
    {0x6a322, 4, UINT32_C(0x90909090), UINT32_C(0xd55425d8), true},
    {0x6a326, 4, UINT32_C(0x90909090), UINT32_C(0x86e9001e), true},
    {0x6a32a, 3, UINT32_C(0x00909090), UINT32_C(0x00000017), true},
    {0x6bab3, 4, UINT32_C(0x90909090), UINT32_C(0xd55805d8), true},
    {0x6bab7, 4, UINT32_C(0x90909090), UINT32_C(0x13e9002f), true},
    {0x6babb, 3, UINT32_C(0x00909090), UINT32_C(0x00000008), true},
    {0x6c2d1, 4, UINT32_C(0x90909090), UINT32_C(0xe90457d9), true},
    {0x6c2d5, 4, UINT32_C(0x90909090), UINT32_C(0x00121857), true},
    {0x6d222, 4, UINT32_C(0x90909090), UINT32_C(0xff788ce8), true},
    {0x6d226, 4, UINT32_C(0x90909090), UINT32_C(0x01d7e9ff), true},
    {0x6d22a, 2, UINT32_C(0x00009090), UINT32_C(0x00000000), true},
    {0x6d403, 4, UINT32_C(0x90909090), UINT32_C(0x0727850f), true},
    {0x6d407, 4, UINT32_C(0x90909090), UINT32_C(0xc0840012), true},
    {0x6d40b, 4, UINT32_C(0x90909090), UINT32_C(0x000141e9), true},
    {0x6d40f, 1, UINT32_C(0x00000090), UINT32_C(0x00000000), true},
    {0x6d551, 4, UINT32_C(0x90909090), UINT32_C(0x048c840f), true},
    {0x6d555, 4, UINT32_C(0x90909090), UINT32_C(0x35e90000), true},
    {0x6d559, 3, UINT32_C(0x00909090), UINT32_C(0x00000004), true},
    {0x6d991, 4, UINT32_C(0x90909090), UINT32_C(0xd48025d8), true},
    {0x6d995, 4, UINT32_C(0x90909090), UINT32_C(0x85e9001e), true},
    {0x6d999, 3, UINT32_C(0x00909090), UINT32_C(0x00000001), true},
    {0x6d9e3, 4, UINT32_C(0x90909090), UINT32_C(0xd74425d8), true},
    {0x6d9e7, 4, UINT32_C(0x90909090), UINT32_C(0x33e9001e), true},
    {0x6d9eb, 3, UINT32_C(0x00909090), UINT32_C(0x00000001), true},
    {0x6db21, 4, UINT32_C(0x90909090), UINT32_C(0xd8b005d8), true},
    {0x6db25, 4, UINT32_C(0x90909090), UINT32_C(0x04e9001e), true},
    {0x6db29, 3, UINT32_C(0x00909090), UINT32_C(0x00001200), true},
    {0x92f8b, 4, UINT32_C(0x0faba0e8), UINT32_C(0xfd59a1e8), false},
    {0x92f8f, 1, UINT32_C(0x00000000), UINT32_C(0x000000ff), false},
    {0x92fe2, 4, UINT32_C(0x0fab49e8), UINT32_C(0xfda23be8), false},
    {0x92fe6, 1, UINT32_C(0x00000000), UINT32_C(0x000000ff), false},
    {0x1eabc, 4, UINT32_C(0x00244488), UINT32_C(0x022404c6), false},
    {0x1eb2c, 4, UINT32_C(0x00244488), UINT32_C(0x022404c6), false},
    {0x1ebac, 4, UINT32_C(0x00244488), UINT32_C(0x022404c6), false},
    {0x1dd71, 4, UINT32_C(0x90909090), UINT32_C(0x04b70f50), true},
    {0x1dd75, 4, UINT32_C(0x90909090), UINT32_C(0xf88348c7), true},
    {0x1dd79, 4, UINT32_C(0x90909090), UINT32_C(0xc019f502), true},
    {0x1dd7d, 2, UINT32_C(0x00009090), UINT32_C(0x0000c358), true},
    {0x1bba1, 4, UINT32_C(0x90909090), UINT32_C(0x44b70f50), true},
    {0x1bba5, 4, UINT32_C(0x90909090), UINT32_C(0x834800d5), true},
    {0x1bba9, 4, UINT32_C(0x90909090), UINT32_C(0x19f502f8), true},
    {0x1bbad, 3, UINT32_C(0x00909090), UINT32_C(0x00c358c0), true},
    {0x1f6ee, 4, UINT32_C(0xc73c8366), UINT32_C(0xffe67ee8), false},
    {0x1f6f2, 1, UINT32_C(0x00000001), UINT32_C(0x000000ff), false},
    {0x1fbba, 4, UINT32_C(0xd57c8366), UINT32_C(0xbfe1e82e), false},
    {0x1fbbe, 2, UINT32_C(0x00000100), UINT32_C(0x0000ffff), false},
    /* The common query primitive defers only the fixed one-tick epoch.
     * Ring coordinates0/2+ remain exact. Retained helpers have no calls/yields;
     * the original6-byte entry and2-byte mask branch keep their boundaries. */
    {0x59b61, 4, UINT32_C(0x90909090), UINT32_C(0x3a83669c), true},
    {0x59b65, 4, UINT32_C(0x90909090), UINT32_C(0x66037501), true},
    {0x59b69, 4, UINT32_C(0x90909090), UINT32_C(0x16e902ff), true},
    {0x59b6d, 3, UINT32_C(0x00909090), UINT32_C(0x00000010), true},
    {0x5ab86, 4, UINT32_C(0x90909090), UINT32_C(0x400d8b9d), true},
    {0x5ab8a, 4, UINT32_C(0x90909090), UINT32_C(0xc3003c25), true},
    {0x1b3c0, 4, UINT32_C(0x25400d8b), UINT32_C(0xe79be82e), false},
    {0x1b3c4, 2, UINT32_C(0x0000003c), UINT32_C(0x00000003), false},
    {0x1b498, 4, UINT32_C(0x90909090), UINT32_C(0x83666574), true},
    {0x1b49c, 4, UINT32_C(0x90909090), UINT32_C(0x7ceb02f8), true},
    {0x1b51c, 4, UINT32_C(0x90909090), UINT32_C(0xf2ebe174), true},
    {0x1b4fd, 2, UINT32_C(0x00001375), UINT32_C(0x000099eb), false},
    {0x50e21, 4, UINT32_C(0x90909090), UINT32_C(0x78e8046a), true},
    {0x50e25, 4, UINT32_C(0x90909090), UINT32_C(0x89fffca6), true},
    {0x50e29, 4, UINT32_C(0x90909090), UINT32_C(0x01e92404), true},
    {0x50e2d, 3, UINT32_C(0x00909090), UINT32_C(0x00000011), true},
    {0x51f31, 4, UINT32_C(0x90909090), UINT32_C(0x68e8056a), true},
    {0x51f35, 4, UINT32_C(0x90909090), UINT32_C(0x83fffc95), true},
    {0x51f39, 4, UINT32_C(0x90909090), UINT32_C(0xb8e904c4), true},
    {0x51f3d, 3, UINT32_C(0x00909090), UINT32_C(0x00ffffe7), true},
    {0x506f8, 4, UINT32_C(0x90909090), UINT32_C(0x24040b66), true},
    {0x506fc, 4, UINT32_C(0x90909090), UINT32_C(0xc304c483), true},
    {0x20427, 4, UINT32_C(0xffb074e8), UINT32_C(0x0309f5e8), false},
    {0x2042b, 1, UINT32_C(0x000000ff), UINT32_C(0x00000000), false},
    {0x20723, 4, UINT32_C(0xffad78e8), UINT32_C(0x0306f9e8), false},
    {0x20727, 1, UINT32_C(0x000000ff), UINT32_C(0x00000000), false},
    {0x526d1, 4, UINT32_C(0x90909090), UINT32_C(0x3c23dca1), true},
    {0x526d5, 4, UINT32_C(0x90909090), UINT32_C(0x488b6600), true},
    {0x526d9, 4, UINT32_C(0x90909090), UINT32_C(0x0532e92e), true},
    {0x526dd, 2, UINT32_C(0x00009090), UINT32_C(0x00000000), true},
    {0x527a1, 4, UINT32_C(0x90909090), UINT32_C(0x0f40fd80), true},
    {0x527a5, 4, UINT32_C(0x90909090), UINT32_C(0xfc8cf683), true},
    {0x527a9, 4, UINT32_C(0x90909090), UINT32_C(0xdfb4e9ff), true},
    {0x527ad, 2, UINT32_C(0x00009090), UINT32_C(0x0000ffff), true},
    {0x50763, 4, UINT32_C(0x90909090), UINT32_C(0x750c3b66), true},
    {0x50767, 4, UINT32_C(0x90909090), UINT32_C(0x003c2580), true},
    {0x5076b, 4, UINT32_C(0x90909090), UINT32_C(0xfffa76e9), true},
    {0x5076f, 1, UINT32_C(0x00000090), UINT32_C(0x000000ff), true},
    {0x501e6, 4, UINT32_C(0x90909090), UINT32_C(0xb2b4840f), true},
    {0x501ea, 4, UINT32_C(0x90909090), UINT32_C(0xc031fffc), true},
    {0x501ee, 1, UINT32_C(0x00000090), UINT32_C(0x000000c3), true},
    {0x20419, 4, UINT32_C(0xffb082e8), UINT32_C(0x0322b3e8), false},
    {0x2041d, 1, UINT32_C(0x000000ff), UINT32_C(0x00000000), false},
    {0x52c11, 4, UINT32_C(0x90909090), UINT32_C(0x0e337880), true},
    {0x52c15, 4, UINT32_C(0x90909090), UINT32_C(0x8885840f), true},
    {0x52c19, 4, UINT32_C(0x90909090), UINT32_C(0x81e9fffc), true},
    {0x52c1d, 3, UINT32_C(0x00909090), UINT32_C(0x00fffffb), true},
};
enum { DOA3_COMMAND_WORDS = sizeof(doa3_command_words) / sizeof(doa3_command_words[0]) };

/* High rates include an additional sample for the observed USB report phase.
 * These are complete rate-owned recipes; coordinates and authored bounds stay
 * separate from this narrow edge-query grace. */
static uint32_t doa3_command_word_value(unsigned site, unsigned rate, bool grace3)
{
    if (rate == 120 && (doa3_command_words[site].address == 0x20427 ||
                        doa3_command_words[site].address == 0x2042b ||
                        doa3_command_words[site].address == 0x20723 ||
                        doa3_command_words[site].address == 0x20727))
        return doa3_command_words[site].native;
    if (rate != 60 && grace3) {
        switch (doa3_command_words[site].address) {
        case 0xa6b81: return UINT32_C(0x03ff8366);
        case 0xa6a89: return UINT32_C(0xc019f503);
        case 0x1b642: return UINT32_C(0x03f88348);
        case 0x1eabc: return UINT32_C(0x032404c6);
        case 0x1eb2c: return UINT32_C(0x032404c6);
        case 0x1ebac: return UINT32_C(0x032404c6);
        case 0x1dd79: return UINT32_C(0xc019f503);
        case 0x1bba9: return UINT32_C(0x19f503f8);
        case 0x59b65: return UINT32_C(0x80037501);
        case 0x59b69: return UINT32_C(0x16e90202);
        case 0x1b498: return UINT32_C(0x83667872);
        case 0x1b49c: return UINT32_C(0x7ceb03f8);
        case 0x1b51c: return UINT32_C(0xf2ebe176);
        default: break;
        }
    }
    return doa3_command_words[site].wide;
}

static uint32_t doa3_command_word_epoch_value(unsigned site, unsigned rate,
                                              bool grace3, bool dispatch)
{
    if (dispatch && rate != 60) {
        if (doa3_command_words[site].address == 0x92f8b)
            return (DOA3_LOCOMOTION_COMMAND_REL << 8) | 0xe8;
        if (doa3_command_words[site].address == 0x92f8f)
            return DOA3_LOCOMOTION_COMMAND_REL >> 24;
    }
    return doa3_command_word_value(site, rate, grace3);
}
static bool doa3_command_words_epoch_mode(Doa3Read read, void *opaque, unsigned rate,
                                           unsigned wide_words, bool grace3,
                                           bool dispatch)
{
    if (dispatch && rate != 60 && !doa3_locomotion_command_ready(read, opaque)) return false;
    bool old_retained = false, new_retained = false;
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++) {
        uint8_t bytes[4] = {0};
        if (!read(opaque, doa3_command_words[i].address, bytes,
                  doa3_command_words[i].size)) return false;
        uint32_t value = doa3_fps_u32(bytes);
        uint32_t expected = rate == 60 || i >= wide_words ?
                            doa3_command_words[i].native :
                            doa3_command_word_epoch_value(i, rate, grace3, dispatch);
        if (value == expected) continue;
        if (rate != 60 || !doa3_command_words[i].retained) return false;
        uint32_t old = doa3_command_words[i].wide;
        uint32_t fresh = doa3_command_word_value(i, 120, true);
        if (value != old && (!grace3 || value != fresh)) return false;
        if (old != fresh) {
            old_retained |= value == old;
            new_retained |= value == fresh;
            if (old_retained && new_retained) return false;
        }
    }
    return true;
}
static inline bool doa3_command_words_epoch(Doa3Read read, void *opaque, unsigned rate,
                                      unsigned wide_words, bool grace3)
{
    return doa3_command_words_epoch_mode(read, opaque, rate, wide_words, grace3, false);
}
static inline bool doa3_command_words_profile(Doa3Read read, void *opaque, unsigned rate,
                                      unsigned wide_words)
{
    return doa3_command_words_epoch(read, opaque, rate, wide_words, true);
}

/* Exact factors avoid reciprocal2/3 rounding in the original x87 path.
 * The constant remains in unused RET padding after OFF for suspended reads. */
#define DOA3_COMMAND_SCALE_ADDRESS UINT32_C(0xa6ba1)
static uint32_t doa3_command_scale_value(unsigned rate)
{
    return rate == 90 ? 0x3fc00000 : rate == 120 ? 0x40000000 : 0x90909090;
}
static bool doa3_command_scale_match(Doa3Read read, void *opaque, unsigned rate)
{
    uint8_t bytes[4];
    if (!read(opaque, DOA3_COMMAND_SCALE_ADDRESS, bytes, 4)) return false;
    uint32_t value = doa3_fps_u32(bytes);
    if (value == doa3_command_scale_value(rate)) return true;
    return rate == 60 && (value == doa3_command_scale_value(90) ||
                          value == doa3_command_scale_value(120));
}

#define DOA3_COMMAND_AGE_LIMIT_ADDRESS UINT32_C(0x12c00)
static unsigned doa3_command_age_limit(unsigned rate)
{
    return rate == 90 ? 1499 : rate == 120 ? 1998 : 999;
}
static bool doa3_command_age_limit_match(Doa3Read read, void *opaque, unsigned rate)
{
    uint8_t bytes[2];
    if (!read(opaque, DOA3_COMMAND_AGE_LIMIT_ADDRESS, bytes, 2)) return false;
    return ((unsigned)bytes[0] | (unsigned)bytes[1] << 8) == doa3_command_age_limit(rate);
}

/* The original PAL branch computes floor((5*n+3)/6). The same instruction
 * boundaries can compute round(3*n/2), or exactly2*n, for native input-ring
 * ages measured at90/120 samples per second. Minimum action ages round down;
 * charged holds additionally preserve their inclusive first pressed sample.
 * Maximum windows round up to preserve both90 FPS sample phases.
 * All seven sites must agree on their current rate. */
/* Hold counts include the first pressed sample; action ages do not. */
static uint8_t doa3_command_round(unsigned site, unsigned rate)
{
    if (rate == 60 || !doa3_command_minimum[site]) return 3;
    if (site >= 5) return rate == 90 ? 0xfd : 0xff;
    return 0;
}
static bool doa3_command_rounds_current(Doa3Read read, void *opaque, unsigned rate)
{
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        uint8_t value;
        if (!read(opaque, doa3_command_sib[i] + 1, &value, 1) ||
            value != doa3_command_round(i, rate)) return false;
    }
    return true;
}

static unsigned doa3_command_rate(Doa3Read read, void *opaque)
{
    unsigned rate = 0, hold_round = 256;
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        uint8_t sib, round, bytes[4];
        if (!read(opaque, doa3_command_sib[i], &sib, 1) ||
            !read(opaque, doa3_command_magic[i], bytes, 4) ||
            !read(opaque, doa3_command_sib[i] + 1, &round, 1)) return 0;
        uint32_t magic = doa3_fps_u32(bytes);
        unsigned current = sib == 0x80 && magic == 0x2aaaaaab ? 60 :
                           sib == 0xc0 && magic == 0x2aaaaaab ? 90 :
                           sib == 0xc0 && magic == 0x38e38e39 ? 120 : 0;
        if (!current || (i && current != rate)) return 0;
        unsigned expected_round = doa3_command_round(i, current);
        if (current != 60 && i >= 5) {
            if (round != expected_round && round != 0) return 0;
            if (hold_round != 256 && round != hold_round) return 0;
            hold_round = round;
        } else if (round != expected_round) return 0;
        rate = current;
    }
    /* Complete historical profiles only: word parser, prepared metadata,
     * bounded chord predicates, native blend delays, and current controller. */
    static const struct { unsigned words, gates; bool inclusive, grace3, dispatch; } profiles[] = {
        {12, 25, false, false, false}, {27, 28, false, false, false}, {57, 28, false, false, false},
        {61, 28, false, false, false}, {155, 28, false, false, false}, {170, 36, false, false, false},
        {170, 36, true, false, false}, {182, 36, true, false, false},
        {182, 38, true, false, false}, {182, 38, true, true, false},
        {196, 38, true, true, false},
        {DOA3_COMMAND_WORDS, DOA3_COMMAND_GATES, true, true, false},
        {DOA3_COMMAND_WORDS, DOA3_COMMAND_GATES, true, true, true},
    };
    for (unsigned i = 0; i < sizeof(profiles) / sizeof(profiles[0]); i++) {
        bool legacy = profiles[i].words == 12 && rate != 60;
        if (profiles[i].words == 182 && profiles[i].grace3 && rate != 120) continue;
        if (rate != 60 && profiles[i].inclusive != (hold_round != 0)) continue;
        if (doa3_command_gates_epoch(read, opaque, rate, profiles[i].gates, profiles[i].grace3) &&
            doa3_command_words_epoch_mode(read, opaque, rate, profiles[i].words, profiles[i].grace3, profiles[i].dispatch) &&
            doa3_command_scale_match(read, opaque, legacy ? 60 : rate) &&
            doa3_command_age_limit_match(read, opaque, legacy ? 60 : rate)) return rate;
    }
    return 0;
}

/* Canonicalize byte intersections, including metadata split at RAM pages. */
static void doa3_command_canonical_field(uint8_t *code, uint32_t start, unsigned size,
                                          uint32_t address, uint32_t value, unsigned length)
{
    for (unsigned b = 0; b < length; b++)
        if (address + b >= start && address + b - start < size)
            code[address + b - start] = value >> (8 * b);
}
static void doa3_command_canonical(uint8_t *code, uint32_t start, unsigned size)
{
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        doa3_command_canonical_field(code, start, size, doa3_command_sib[i], 0x80, 1);
        doa3_command_canonical_field(code, start, size, doa3_command_sib[i] + 1, 3, 1);
        doa3_command_canonical_field(code, start, size, doa3_command_magic[i], 0x2aaaaaab, 4);
    }
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        doa3_command_canonical_field(code, start, size, doa3_command_words[i].address,
            doa3_command_words[i].native, doa3_command_words[i].size);
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++)
        doa3_command_canonical_field(code, start, size, doa3_command_gates[i].address,
            doa3_command_gate_value(i, 60), 1);
    doa3_command_canonical_field(code, start, size, DOA3_COMMAND_SCALE_ADDRESS, 0x90909090, 4);
    doa3_command_canonical_field(code, start, size, DOA3_COMMAND_AGE_LIMIT_ADDRESS, 999, 2);
}

static bool doa3_command_supported(Doa3Read read, void *opaque)
{
    static const struct { uint32_t start; unsigned size; uint64_t hash; } spans[] = {
        {0x1b6a0, 125, UINT64_C(0x35bfd8cc253c7ae7)},
        {0x1bd00, 122, UINT64_C(0xb5cf1677887ed6d2)},
        {0x1c5e0, 64, UINT64_C(0x1c66534d1472cf8d)},
        {0x1ceb0, 116, UINT64_C(0x3dd9757269c3dfe0)},
        {0x1d060, 112, UINT64_C(0x270ae26dc6d692d8)},
        {0x1cf24, 128, UINT64_C(0x4e4a29c19b0635c8)},
        {0x1cfa4, 92, UINT64_C(0x6696103e1a8d901a)},
        {0x1d000, 36, UINT64_C(0x7fe558ab58368937)},
        {0x1d024, 58, UINT64_C(0x708743055574194c)},
        {0x1d0d0, 128, UINT64_C(0x8c2c4eaff714c345)},
        {0x1d150, 72, UINT64_C(0x112f8c7ca571bb9b)},
        {0xa6b40, 128, UINT64_C(0xd7d2597faf4f38b8)},
        {0xa70e0, 128, UINT64_C(0x041fa63b8b22edf2)},
        {0xa7160, 128, UINT64_C(0x9e382cc53665aa54)},
        {0xa71e0, 78, UINT64_C(0x408e4577bf240f15)},
        {0x12bf0, 32, UINT64_C(0x75bfd8c68e2ee87c)},
        {0x18db30, 128, UINT64_C(0x1d36394f49416734)},
        {0x12780, 128, UINT64_C(0x2d801ca147788d09)},
        {0x12800, 128, UINT64_C(0x80c2a15714e61ff9)},
        {0x12880, 8, UINT64_C(0x353da650972aa545)},
        {0x1b000, 116, UINT64_C(0xcc60d5e97f7fe9e6)},
        {0x128db, 128, UINT64_C(0xe045dcb9c619829e)},
        {0x1cd00, 128, UINT64_C(0x7a617715950b3adb)},
        {0x1cd80, 128, UINT64_C(0xb31ef1de06e78548)},
        {0x1ce00, 128, UINT64_C(0x1feaad5f63d9eb12)},
        {0x1ce80, 37, UINT64_C(0xc536e957fb76feeb)},
        {0x8a100, 128, UINT64_C(0x0df24274b8840d3b)},
        {0x8a180, 128, UINT64_C(0x5d1453189dc48c30)},
        {0x8a300, 64, UINT64_C(0xf82821e6a2095397)},
        {0x8b170, 64, UINT64_C(0xe37e80eae871361a)},
        {0x886b0, 128, UINT64_C(0xb7fc97626a6ff4fd)},
        {0x88730, 128, UINT64_C(0xd19ac97fc2b46724)},
        {0x887b0, 89, UINT64_C(0x463c8a80bc03ed31)},
        {0x1cea4, 11, UINT64_C(0x29679854d83d2482)},
        {0xa6b80, 16, UINT64_C(0x34357c198506c8f6)},
        {0xa6a80, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x1b400, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x1b5d1, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x1b641, 13, UINT64_C(0x76e8edcf20e9c832)},
        {0x1b9c1, 12, UINT64_C(0x982bea2b6fe44a96)},
        {0x92f30, 128, UINT64_C(0xc37bd5af1c7c0879)},
        {0x92fb0, 80, UINT64_C(0x9da71e9d7bd23e05)},
        {0x93000, 48, UINT64_C(0xeb377b8591ef6108)},
        {0xa94c0, 58, UINT64_C(0x0034150325fd994c)},
        {0x1ed554, 4, UINT64_C(0x4b72477f9c5c2f98)},
        {0x1ed8b0, 4, UINT64_C(0x666795bdabe96980)},
        {0x64ab2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x64b30, 16, UINT64_C(0x34357c198506c8f6)},
        {0x64c51, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x64ca1, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x64cc0, 16, UINT64_C(0x34357c198506c8f6)},
        {0x64ec2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x64ef2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x65032, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x65082, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x65291, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x654f2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x65610, 16, UINT64_C(0x34357c198506c8f6)},
        {0x66c00, 16, UINT64_C(0x34357c198506c8f6)},
        {0x671e1, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x672e2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x68032, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x68930, 16, UINT64_C(0x34357c198506c8f6)},
        {0x69091, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x69341, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x693d1, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x69431, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x6a321, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x6bab2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x6c2d0, 16, UINT64_C(0x34357c198506c8f6)},
        {0x6d221, 15, UINT64_C(0xf1a21e2f239dbca2)},
        {0x6d402, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x6d550, 16, UINT64_C(0x34357c198506c8f6)},
        {0x6d990, 16, UINT64_C(0x34357c198506c8f6)},
        {0x6d9e2, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x6db20, 16, UINT64_C(0x34357c198506c8f6)},
#define DOA3_COMMAND_PURE(address, size, hash) {address, size, hash},
#include "xemu-doa3-command-pure.inc"
#undef DOA3_COMMAND_PURE
        {0x1dd70, 16, UINT64_C(0x34357c198506c8f6)},
        {0x1bba0, 16, UINT64_C(0x34357c198506c8f6)},
        {0x1b497, 9, UINT64_C(0xc780368bc72b4812)},
        {0x1b51b, 5, UINT64_C(0x58d2ce33e3ef1ef2)},
        {0x59b60, 16, UINT64_C(0x34357c198506c8f6)},
        {0x5ab85, 11, UINT64_C(0x29679854d83d2482)},
        {0x50e20, 16, UINT64_C(0x34357c198506c8f6)},
        {0x51f30, 16, UINT64_C(0x34357c198506c8f6)},
        {0x506f7, 9, UINT64_C(0xc780368bc72b4812)},
        {0x526d0, 16, UINT64_C(0x34357c198506c8f6)},
        {0x527a0, 16, UINT64_C(0x34357c198506c8f6)},
        {0x50762, 14, UINT64_C(0xf794b8f4ed3feb46)},
        {0x501e5, 11, UINT64_C(0x29679854d83d2482)},
        {0x11fd0, 48, UINT64_C(0xbc100bd9e3555a0a)},
        {0x12000, 128, UINT64_C(0x945fc71c794b953a)},
        {0x12080, 128, UINT64_C(0xa293fb8c3649e58b)},
        {0x12100, 128, UINT64_C(0x894a7ef5a77935de)},
        {0x12180, 37, UINT64_C(0x3599aac2f4307c96)},
        {0x121b0, 128, UINT64_C(0xd18f7815eb84cada)},
        {0x12230, 48, UINT64_C(0x10780168b197eab3)},
        {0x52c10, 16, UINT64_C(0x34357c198506c8f6)},
        {0x9e9a0, 96, UINT64_C(0x7b11b227ae2ebc79)},
        {0x12a80, 128, UINT64_C(0xf45d683b5e12adfc)},
        {0x12b00, 96, UINT64_C(0x01e5821e1ba58637)},
    };
    if (!doa3_command_rate(read, opaque)) return false;
    /* Every retained helper must replace only original NOP bytes. This
     * independent invariant prevents a normalized hash from hiding a helper
     * that accidentally extends into the next live getter/function. */
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        if (doa3_command_words[i].retained)
            for (unsigned b = 0; b < doa3_command_words[i].size; b++)
                if (((doa3_command_words[i].native >> (8 * b)) & 255) != 0x90) return false;
    uint8_t code[128];
    for (unsigned span = 0; span < sizeof(spans) / sizeof(spans[0]); span++) {
        uint32_t start = spans[span].start;
        unsigned size = spans[span].size;
        if (!read(opaque, start, code, size)) return false;
        doa3_command_canonical(code, start, size);
        if (doa3_fps_fingerprint(code, size) != spans[span].hash) return false;
    }
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++) {
        uint32_t start = doa3_command_gates[i].address - 24;
        if (!read(opaque, start, code, 48)) return false;
        doa3_command_canonical(code, start, 48);
        if (doa3_fps_fingerprint(code, 48) != doa3_command_gates[i].hash) return false;
    }
    return true;
}

/* Runtime action caches contain draw-count durations copied from table20.
 * Migrate their elapsed real time, rather than their fraction of an already
 * shortened legacy duration. No input edges or actor animation fields change. */
#define DOA3_COMMAND_STATE_WRITES 44
struct Doa3CommandStateWrite { uint32_t address; uint16_t value; };
typedef struct Doa3CommandStatePlan {
    unsigned count;
    struct Doa3CommandStateWrite writes[DOA3_COMMAND_STATE_WRITES];
} Doa3CommandStatePlan;
static bool doa3_command_read16(Doa3Read read, void *opaque, uint32_t a, unsigned *v)
{
    uint8_t b[2];
    if (!read(opaque, a, b, 2)) return false;
    *v = b[0] | (unsigned)b[1] << 8;
    return true;
}
static bool doa3_command_read32(Doa3Read read, void *opaque, uint32_t a, uint32_t *v)
{
    uint8_t b[4];
    if (!read(opaque, a, b, 4)) return false;
    *v = doa3_fps_u32(b);
    return true;
}
static unsigned doa3_command_duration(unsigned n, unsigned rate, bool legacy)
{
    if (n == 65535) return n;
    unsigned v = legacy ? (n * 60 + rate / 2) / rate : (n * rate + 30) / 60;
    return v > 65535 ? 65535 : v;
}
/* Parser ownership is the nominal draw-count domain even when scene setup
 * has restored the global60 tuple. Legacy dash-only saves fall back to their
 * coherent global tuple, or the same desired-step proof used by FPS repair. */
static bool doa3_command_domain(Doa3Read read, void *opaque, unsigned *domain,
                                  bool *alias)
{
    uint8_t global;
    unsigned parser = doa3_command_rate(read, opaque);
    if (!parser || !read(opaque, 0x2fd55c, &global, 1)) return false;
    *alias = false;
    if (global != 60 && global != 90 && global != 120) {
        /* No data units are adopted. A caller may still restore its complete
         * recognized code profile for a genuine native/PAL-only tuple. */
        *domain = 0;
        return true;
    }
    if (parser != 60) {
        if (global != parser && global != 60) return false;
        *domain = parser;
        *alias = global != parser;
        return true;
    }
    *domain = global;
    if (global != 60) return true;
    uint8_t first, second;
    if (!read(opaque, 0x3393bf, &first, 1) ||
        !read(opaque, 0x3393cb, &second, 1) || first != second) return false;
    if (first == 16) return true;
    if (first != 29 && first != 38) return false;
    uint8_t timer, fractional;
    uint32_t step, desired;
    if (!read(opaque, 0x480d5e, &timer, 1) ||
        !read(opaque, 0x48e613, &fractional, 1) ||
        !doa3_command_read32(read, opaque, 0x2fd558, &step) ||
        !doa3_command_read32(read, opaque, 0x30a420, &desired)) return false;
    unsigned legacy = first == 29 ? 90 : 120;
    uint32_t owned_step = legacy == 90 ? 0x3f2aaaab : 0x3f000000;
    bool reset = timer == 60 && desired == owned_step &&
        ((step == 0x3f800000 && fractional == 0) ||
         (step == owned_step && fractional == 1));
    bool retained_timer = timer == legacy && step == 0x3f800000 &&
                          desired == step && fractional == 0;
    if (!reset && !retained_timer) return false; /* A stale key alone is not proof. */
    *domain = legacy;
    *alias = true;
    return true;
}

static inline bool doa3_command_state_plan(Doa3Read read, void *opaque, unsigned to,
                                     Doa3CommandStatePlan *plan)
{
    unsigned from;
    bool alias;
    plan->count = 0;
    if (!doa3_command_domain(read, opaque, &from, &alias)) return false;
    if (!from) return true;
    if (!to) to = 60;
    if (from == to && !alias && doa3_command_rounds_current(read, opaque, from)) return true;
    if (from != to) {
        /* The cursor points at the newest entry. Quantize cumulative age,
         * then subtract boundaries, so adjacent short samples do not each
         * gain a rounding tick.999 is the original saturated/empty marker. */
        for (unsigned p = 0; p < 2; p++) {
            uint32_t ring = 0x3c23e8 + p * 0x82;
            uint8_t cursor;
            if (!read(opaque, ring + 0x80, &cursor, 1) || cursor >= 16) return false;
            unsigned elapsed = 0, converted = 0;
            for (unsigned back = 0; back < 16; back++) {
                uint32_t a = ring + ((cursor + 16 - back) & 15) * 8;
                unsigned n, next;
                if (!doa3_command_read16(read, opaque, a, &n) || n > 999) return false;
                if (n == 999) { next = 999; elapsed = converted = 0; }
                else {
                    elapsed += n;
                    unsigned boundary = (elapsed * to + from / 2) / from;
                    next = boundary - converted;
                    converted = boundary;
                    if (next > 999) next = 999;
                }
                plan->writes[plan->count++] = (struct Doa3CommandStateWrite){a, next};
            }
            const uint32_t ages[2] = {0x3c2590, 0x3c2390};
            for (unsigned i = 0; i < 2; i++) {
                unsigned n;
                if (!doa3_command_read16(read, opaque, ages[i] + 2 * p, &n)) return false;
                unsigned next = n <= 1 ? n : (n * to + from / 2) / from;
                if (n > 1 && next < 2) next = 2;
                unsigned cap = doa3_command_age_limit(to);
                if (next > cap) next = cap;
                plan->writes[plan->count++] = (struct Doa3CommandStateWrite){ages[i] + 2 * p, next};
            }
        }
    }
    const uint32_t cache[3] = {0x3c258c, 0x3c2398, 0x3c2384};
    for (unsigned p = 0; p < 2; p++) {
        unsigned owner, action;
        uint32_t actor = 0x484c48 + p * 0x68;
        uint8_t group;
        if (!read(opaque, actor + 0x33, &group, 1)) return false;
        /* Original12A8B..12A98 consumes these caches only for attacks and
         * throws. Locomotion/idle may keep a matching action ID with stale
         * durations; those fields are not live and must not refuse cadence. */
        if (group != 2 && group != 3 && group != 16) continue;
        if (!doa3_command_read16(read, opaque, 0x3c2580 + 2 * p, &owner) ||
            !doa3_command_read16(read, opaque, actor + 0x2e, &action)) return false;
        /* Zero denotes no cached attack. Descriptor actions>=0x4000 do not
         * index this asset table and must retain their own actor state. */
        if (!owner || owner != action || owner >= 0x4000) continue;
        uint8_t slot;
        uint32_t header, start, end;
        if (!read(opaque, actor + 3, &slot, 1) ||
            !doa3_command_read32(read, opaque, 0x4889bc + (slot < 4 ? slot : 0) * 28, &header) ||
            header < 0x80000000 || header > 0xfffff000 ||
            !doa3_command_read32(read, opaque, header + 80, &start) ||
            !doa3_command_read32(read, opaque, header + 84, &end)) return false;
        if (start < 0x80000000 || end <= start || end - start > 12 * 1024 + 11 ||
            owner >= (end - start) / 12) return false;
        unsigned previous[3], next[3];
        bool native_format = true, scaled_format = true, legacy_format = true;
        for (unsigned j = 0; j < 3; j++) {
            unsigned native;
            if (!doa3_command_read16(read, opaque, start + owner * 12 + j * 2, &native) ||
                !doa3_command_read16(read, opaque, cache[j] + p * 2, &previous[j])) return false;
            /* Retail tables observed here use finite durations<=600. Keep
             * oversized and sentinel assets outside live-cache migration. */
            if (native > 600) return false;
            native_format &= previous[j] == native;
            scaled_format &= previous[j] == doa3_command_duration(native, from, false);
            legacy_format &= previous[j] == doa3_command_duration(native, from, true);
            next[j] = doa3_command_duration(native, to, false);
        }
        /* Match one complete encoding, never a mixture of per-field guesses.
         * Coincident encodings imply identical totals/elapsed values, so their
         * labels cannot change the resulting migration. Countdown decrements
         * are draw ticks in the independently owned parser domain. */
        if (!native_format && !scaled_format && !legacy_format) return false;
        uint8_t phase, saved;
        unsigned remaining;
        if (!read(opaque, actor + 0x39, &phase, 1) ||
            !read(opaque, 0x3c257c + p, &saved, 1) ||
            !doa3_command_read16(read, opaque, 0x3c2558 + 2 * p, &remaining)) return false;
        if (phase == saved && phase < 3) {
            int elapsed = (int)previous[phase] - (int16_t)remaining;
            if (elapsed < 0) return false;
            int converted = ((unsigned)elapsed * to + from / 2) / from;
            int left = (int)next[phase] - converted;
            if (left < -32768 || left > 32767) return false;
            plan->writes[plan->count++] = (struct Doa3CommandStateWrite){
                0x3c2558 + 2 * p, (uint16_t)(int16_t)left};
        }
        for (unsigned j = 0; j < 3; j++)
            plan->writes[plan->count++] = (struct Doa3CommandStateWrite){cache[j] + 2 * p, next[j]};
    }
    return true;
}
static inline void doa3_command_state_apply(Doa3Write write, void *opaque,
                                       const Doa3CommandStatePlan *plan)
{
    for (unsigned i = 0; i < plan->count; i++) {
        uint8_t b[2] = {plan->writes[i].value, plan->writes[i].value >> 8};
        write(opaque, plan->writes[i].address, b, 2);
    }
}

static void doa3_command_apply_mode(Doa3Read read, Doa3Write write, void *opaque,
                                     unsigned from, unsigned to, bool dispatch)
{
    /* Also upgrade a complete older parser profile at the same rate. */
    if (from == to && doa3_command_rounds_current(read, opaque, to) &&
        doa3_command_gates_profile(read, opaque, to, DOA3_COMMAND_GATES) &&
        doa3_command_words_epoch_mode(read, opaque, to, DOA3_COMMAND_WORDS, true, dispatch) &&
        doa3_command_scale_match(read, opaque, to) &&
        doa3_command_age_limit_match(read, opaque, to)) return;
    uint8_t sib = to == 60 ? 0x80 : 0xc0;
    uint32_t magic = to == 120 ? 0x38e38e39 : 0x2aaaaaab;
    uint8_t bytes[4] = {magic, magic >> 8, magic >> 16, magic >> 24};
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        write(opaque, doa3_command_sib[i], &sib, 1);
        write(opaque, doa3_command_magic[i], bytes, sizeof(bytes));
        uint8_t round = doa3_command_round(i, to);
        write(opaque, doa3_command_sib[i] + 1, &round, 1);
    }
    unsigned limit = doa3_command_age_limit(to);
    uint8_t limit_bytes[2] = {limit, limit >> 8};
    write(opaque, DOA3_COMMAND_AGE_LIMIT_ADDRESS, limit_bytes, 2);
    uint32_t scale = doa3_command_scale_value(to == 60 ? from : to);
    uint8_t scale_bytes[4] = {scale, scale >> 8, scale >> 16, scale >> 24};
    write(opaque, DOA3_COMMAND_SCALE_ADDRESS, scale_bytes, 4);
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++) {
        uint32_t value = to != 60 || doa3_command_words[i].retained ?
                         doa3_command_word_epoch_value(i, to == 60 ? from : to, true, dispatch) :
                         doa3_command_words[i].native;
        uint8_t bytes[4] = {value, value >> 8, value >> 16, value >> 24};
        write(opaque, doa3_command_words[i].address, bytes, doa3_command_words[i].size);
    }
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++) {
        uint8_t value = doa3_command_gate_value(i, to);
        write(opaque, doa3_command_gates[i].address, &value, 1);
    }
}
static inline void doa3_command_apply(Doa3Read read, Doa3Write write, void *opaque,
                                unsigned from, unsigned to)
{
    doa3_command_apply_mode(read, write, opaque, from, to, false);
}
#endif
