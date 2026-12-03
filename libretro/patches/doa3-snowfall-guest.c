/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Native-unit Snow phase forcing. Compile only with the bounded reproducer. */
typedef unsigned int U;
typedef unsigned char B;
#define BYTE(a) (*(volatile B *)(a))
#define WORD(a) (*(volatile U *)(a))
__attribute__((used, noinline)) static U phase_turn(void) {
    U fps = BYTE(0x2fd55c), step = WORD(0x2fd558), area = BYTE(0x48e611);
    if (!((fps == 90 && step == 0x3f2aaaab) || (fps == 120 && step == 0x3f000000)) ||
        area > 1 || BYTE(0x484d74 + area) != 0x44 || WORD(0x1c3390) != 0x1c0800 ||
        BYTE(0x8688f8) || BYTE(0x47e795) || BYTE(0x4bc6aa) ||
        (BYTE(0x47e727) == 3 && BYTE(0x4bc680)))
        return 1;
    U present = WORD(0x1c3360);
    return fps == 120 ? !(present & 1) : present % 3 != 0;
}
/* The suppressed INC originally preceded EDI/EAX/ECX angle construction.
 * Correct all three registers and the cached X angle at caller ESP+0x28.
 * PUSHFD/PUSHAD plus the CALL return put that cache at helper ESP+80. */
__attribute__((used, naked, noinline)) void flake_normal(void) {
    __asm__ volatile("pushfl\n\t"
                     "pushal\n\t"
                     "call phase_turn\n\t"
                     "test %eax,%eax\n\t"
                     "jz 1f\n\t"
                     "incw 0x30(%esi)\n\t"
                     "addl $1,(%esp)\n\t"
                     "addl $0x100,24(%esp)\n\t"
                     "addl $0x80,28(%esp)\n\t"
                     "andl $0xffff,28(%esp)\n\t"
                     "addl $0x80,80(%esp)\n\t"
                     "andl $0xffff,80(%esp)\n"
                     "1:\tpopal\n\t"
                     "popfl\n\t"
                     "andl $0xffff,%ecx\n\t"
                     "jmp 0x153f60");
}
/* Both authored paths compute COS, FLD Y, then INC. Execute the last two
 * instructions here and always skip their seven original bytes on return,
 * even if the source is restored while this retained helper is suspended. */
__attribute__((used, naked, noinline)) void flake_blizzard(void) {
    __asm__ volatile("call 0x153f80\n\t"
                     "flds 4(%esi)\n\t"
                     "pushfl\n\t"
                     "pushal\n\t"
                     "call phase_turn\n\t"
                     "test %eax,%eax\n\t"
                     "jz 1f\n\t"
                     "incw 0x30(%esi)\n"
                     "1:\tpopal\n\t"
                     "popfl\n\t"
                     "addl $7,(%esp)\n\t"
                     "ret");
}
