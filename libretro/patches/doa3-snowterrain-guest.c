/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Snow contact sampling: native terrain units, no persistent phase allocation.
 */
typedef unsigned int U;
typedef unsigned char B;
#define BYTE(a) (*(volatile B *)(a))
#define WORD(a) (*(volatile U *)(a))
/* 0 delegates, 1 skips, 2 uses current poses, 3 samples the preceding midpoint.
 */
__attribute__((used, noinline)) static U terrain_turn(void)
{
    U fps = BYTE(0x2fd55c), step = WORD(0x2fd558), area = BYTE(0x48e611);
    if (!((fps == 90 && step == 0x3f2aaaab) ||
          (fps == 120 && step == 0x3f000000)) ||
        area > 1 || BYTE(0x484d74 + area) != 0x44 ||
        WORD(0x1c3390) != 0x1c0800 || BYTE(0x8688f8) || BYTE(0x47e795) ||
        BYTE(0x4bc6aa) || (BYTE(0x47e727) == 3 && BYTE(0x4bc680)))
        return 0;
    U present = WORD(0x1c3360);
    if (fps == 120)
        return present & 1 ? 1 : 2;
    U phase = present % 3;
    return phase == 1 ? 1 : phase == 2 ? 3 : 2;
}
__attribute__((used, noinline)) static U terrain_half_history(void)
{
    volatile float pose[30][4];
    const volatile float *raw = (const volatile float *)0x47e7d0;
    const float *half = (const float *)0x1ed480;
    for (U n = 0; n < 30; n++) {
        for (U axis = 0; axis < 3; axis++) {
            __asm__ volatile("flds %1; fadds %2; fmuls %3; fstps %0"
                             : "=m"(pose[n][axis])
                             : "m"(raw[n * 8 + axis]),
                               "m"(raw[n * 8 + 4 + axis]), "m"(*half)
                             : "st");
        }
        *(volatile U *)&pose[n][3] = *(const volatile U *)&raw[n * 8 + 3];
    }
    for (U n = 0; n < 30; n++) {
        volatile U *bank = (volatile U *)(0x90daa0 + n * 32);
        U old[4];
        for (U a = 0; a < 4; a++)
            old[a] = bank[a];
        U j = n % 15;
        if (j == 0) {
            for (U axis = 0; axis < 3; axis++) {
                __asm__ volatile("flds %1; fadds %2; fmuls %3; fstps %0"
                                 : "=m"(((volatile float *)bank)[axis])
                                 : "m"(pose[n][axis]), "m"(pose[n + 1][axis]),
                                   "m"(*half)
                                 : "st");
            }
        } else if (j == 1) {
            const volatile float *p = pose[n], *q = pose[n - 1];
            volatile float *d = (volatile float *)bank;
            volatile float zdiff, scaledx;
            /* Match the original 14443E..144495 x87 spill ordering exactly. */
            __asm__ volatile("flds 0(%2); fsubs 0(%3); flds 4(%2); fsubs 4(%3);"
                             "flds 8(%2); fsubs 8(%3); fstps %0; fxch %%st(1); "
                             "fmuls %5; fstps %1;"
                             "fmuls %5; flds %0; fmuls %5; flds %1; fadds "
                             "0(%2); fstps 0(%4);"
                             "fxch %%st(1); fadds 4(%2); fstps 4(%4); fadds "
                             "8(%2); fstps 8(%4)"
                             : "=m"(zdiff), "=m"(scaledx)
                             : "r"(p), "r"(q), "r"(d), "m"(*half)
                             : "memory", "st", "st(1)", "st(2)");
        } else {
            for (U a = 0; a < 4; a++)
                bank[a] = *(const volatile U *)&pose[n][a];
        }
        for (U a = 0; a < 4; a++)
            bank[4 + a] = old[a];
    }
    return 1;
}
__attribute__((used, noinline)) U terrain_history(void)
{
    U turn = terrain_turn();
    if (turn == 1)
        return 1;
    if (turn == 3) {
        /* The authored initializer copies both raw pose records verbatim.
         * Sampling an earlier midpoint before a new producer step would move
         * this freshly seeded history backwards and invent a contact. */
        const volatile U *raw = (const volatile U *)0x47e7d0;
        const volatile U *bank = (const volatile U *)0x90daa0;
        U n = 0;
        while (n < 240 && raw[n] == bank[n])
            n++;
        if (n != 240)
            return terrain_half_history();
    }
    return ((U(*)(void))0x1443c0)();
}
__attribute__((used, noinline)) U terrain_update(void)
{
    if (terrain_turn() == 1)
        return 0;
    return ((U(*)(void))0x13f470)();
}
