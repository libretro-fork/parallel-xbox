/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Freestanding Linux i386: execute only project-owned gate bytes and stubs. */
typedef unsigned u32;
static volatile u32 snapshot[9];
static u32 host_stack __attribute__((used));
/* HELPERS */
static int system_call(u32 n, u32 a, u32 b, u32 c)
{
    int result;
    __asm__ volatile("int $0x80" : "=a"(result) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return result;
}
static void finish(int failure)
{
    static const char pass[] = "PASS 6144 actual x86 hair gates: native/paused, rates, registers and stack\n";
    static const char fail[] = "FAIL actual x86 hair gate execution\n";
    system_call(4, 1, (u32)(failure ? fail : pass), failure ? sizeof(fail)-1 : sizeof(pass)-1);
    system_call(1, failure, 0, 0);
    __builtin_unreachable();
}
static void copy(u32 target, const unsigned char *source, u32 size)
{
    for (u32 i = 0; i < size; i++) ((volatile unsigned char *)target)[i] = source[i];
}
extern void invoke(u32 paused);
__asm__(
".text\n"
"invoke: pushal\n movl %esp,host_stack\n movl 36(%esp),%eax\n"
"cmpl $0,%eax\n"
"movl $0x12345678,%eax\n movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n"
"movl $0x456789ab,%ebx\n movl $0x56789abc,%ebp\n movl $0x6789abcd,%esi\n"
"movl $0x789abcde,%edi\n movl $0x500000,%esp\n jmp *entry_address\n"
"capture: pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"movl host_stack,%esp\n popal\n ret\n");
static const u32 entry_address __attribute__((used)) = 0x42595;
static const unsigned char solve_stub[] = {0x68, 0x9b, 0x25, 0x04, 0x00, 0xe9};
static const unsigned char draw_stub[] = {0x68, 0xaf, 0x28, 0x04, 0x00, 0xe9};
extern void capture(void);
void _start(void)
{
    u32 mapping[6] = {0x10000, 0x500000, 7, 0x32, (u32)-1, 0};
    if ((u32)system_call(90, (u32)mapping, 0, 0) != mapping[0]) finish(1);
    /* INSTALL */
    copy(0x4259b, solve_stub, sizeof(solve_stub));
    *(volatile u32 *)0x425a1 = (u32)capture - 0x425a5;
    copy(0x428af, draw_stub, sizeof(draw_stub));
    *(volatile u32 *)0x428b5 = (u32)capture - 0x428b9;
    for (u32 rate = 60; rate <= 120; rate += 30) {
        *(volatile unsigned char *)0x2fd55c = rate;
        *(volatile unsigned char *)0x48e613 = rate != 60;
        for (u32 paused = 0; paused != 2; paused++) {
            for (u32 counter = 0; counter != 1024; counter++) {
                *(volatile u32 *)0x1c3360 = counter;
                invoke(paused);
                u32 skip = paused || (rate == 90 && counter % 3 == 0) ||
                           (rate == 120 && counter % 2 != 0);
                if (snapshot[8] != (skip ? 0x428afU : 0x4259bU) ||
                    snapshot[3] + 4 != 0x500000 || snapshot[0] != 0x789abcde ||
                    snapshot[1] != 0x6789abcd || snapshot[2] != 0x56789abc ||
                    snapshot[4] != 0x456789ab || snapshot[5] != 0x3456789a ||
                    snapshot[6] != 0x23456789 || snapshot[7] != 0x12345678) finish(1);
            }
        }
    }
    finish(0);
}
