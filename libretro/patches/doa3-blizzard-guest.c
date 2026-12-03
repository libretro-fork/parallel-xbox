/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Native Snow blizzard force units; high-rate positions, no persistent phase.
 */
typedef unsigned int U;
typedef unsigned char B;
#define BYTE(a) (*(volatile B *)(a))
#define WORD(a) (*(volatile U *)(a))
/* Public terrain owner: returns zero only for native/unsupported contexts. */
#define TERRAIN_SCOPE_ENTRY 0x1622b3u
/* 0 native, 1 hold force, 2 native force, 3 native force with midpoint bridge.
 * X/Z kick before drift; Y drifts before its kick. At90 the middle draw
 * straddles a native boundary, so bridge each half of that draw explicitly. */
__attribute__((used, noinline)) static U blizzard_action(U axis)
{
    U turn = ((U(*)(void))TERRAIN_SCOPE_ENTRY)();
    if (!turn)
        return 0;
    U y = axis == 1;
    if (BYTE(0x2fd55c) == 120)
        return turn == 2 - y ? 2 : 1;
    if (turn == 1)
        return 3;
    return turn == 2 + y ? 2 : 1;
}
/* The source's radial-distance stack slot at callerESP+10 is dead after
 * 145316, until1453C1 overwrites it with SIN. A reserved non-finite high-byte
 * sentinel carries only this draw's birth flag through the three force helpers.
 * Original live values in that window are finite distances or prior sine
 * samples. Respawn sets VX exactly+0 and phase0; full initialization starts
 * VX>0. The marker is overwritten before every original subsequent read. */
__attribute__((used, naked, noinline)) static void blizzard_force(void)
{
    __asm__ volatile(
        "pushfl;pushal;movl 36(%esp),%edx;testl %edx,%edx;jnz 2f;"
        "movb $0,67(%esp);cmpw $0,0x30(%esi);jne 2f;cmpl $0,0x10(%esi);jne 2f;"
        "decb 67(%esp);"
        "2:movzbl 67(%esp),%edi;"
        "pushl 36(%esp);call blizzard_action;leal 4(%esp),%esp;"
        "testl %eax,%eax;jz 5f;cmpl $255,%edi;je 5f;cmpl $1,%eax;je 6f;cmpl "
        "$3,%eax;jne 5f;"
        "movl 40(%esp),%ebx;movl 36(%esp),%edx;leal (%esi,%edx,4),%edx;"
        "flds (%ebx);fmuls 0x2fd558;fmuls 0x1ed480;cmpl $1,36(%esp);je 3f;"
        "fadds (%edx);jmp 4f;3:fsubrs (%edx);4:fstps (%edx);"
        "5:movl 40(%esp),%ebx;fsubs (%ebx);"
        /* A single6-byte CS CALL retains the original end/return boundary. */
        "6:popal;popfl;leal 8(%esp),%esp;ret");
}
__attribute__((used, naked, noinline)) void blizzard_x(void)
{
    __asm__ volatile("pushl $0x207a14;pushl $0;jmp blizzard_force");
}
__attribute__((used, naked, noinline)) void blizzard_y(void)
{
    __asm__ volatile("pushl $0x207724;pushl $1;jmp blizzard_force");
}
__attribute__((used, naked, noinline)) void blizzard_z(void)
{
    __asm__ volatile("pushl $0x1ed798;pushl $2;jmp blizzard_force");
}
