/* Exercise the actual generated i386 code; no game executable is needed. */
typedef unsigned U;
typedef unsigned char B;
static int syscall3(int call, int a, int b, int c) {
    int r;
    __asm__ volatile("int $0x80"
                     : "=a"(r)
                     : "a"(call), "b"(a), "c"(b), "d"(c)
                     : "memory");
    return r;
}
static void output(const char *s) {
    int n = 0;
    while (s[n])
        n++;
    syscall3(4, 1, (int)s, n);
}
static void fail(int line) {
    char s[12];
    int n = 11;
    s[n--] = '\n';
    do {
        s[n--] = '0' + line % 10;
        line /= 10;
    } while (line);
    output("FAIL ");
    syscall3(4, 1, (int)(s + n + 1), 11 - n);
    syscall3(1, 1, 0, 0);
}
#define CHECK(x)                                                                       \
    do {                                                                               \
        if (!(x))                                                                      \
            fail(__LINE__);                                                            \
    } while (0)
static void copy(B *d, const B *s, U n) {
    while (n--)
        *d++ = *s++;
}
static void zero(B *d, U n) {
    while (n--)
        *d++ = 0;
}
static U bits(float f) {
    union {
        float f;
        U u;
    } v;
    v.f = f;
    return v.u;
}
static float absolute(float f) { return f < 0 ? -f : f; }

/* HELPERS */
static void put32(U a, U v) { *(U *)a = v; }
static void callsite(void) {
    *(B *)0x1453c5 = 0xe8;
    put32(0x1453c6, BLIZZARD_ENTRY - (0x1453c5 + 5));
    for (U i = 0; i < 7; i++)
        *(B *)(0x1453ca + i) = 0x90;
    *(B *)0x1453d1 = 0xc3;
}
static void __attribute__((naked, noinline)) normal_call(void) {
    __asm__ volatile(
        "pushal;sub $0x30,%esp;mov $0x910000,%esi;mov 0x910100,%edi;mov "
        "0x910104,%ecx;mov 0x910108,%eax;mov %eax,40(%esp);mov $0x22334455,%ebx;mov "
        "$0x33445566,%edx;mov $0x44556677,%ebp;call NORMAL_ENTRY;mov %eax,0x910110;mov "
        "%ebx,0x910114;mov %edx,0x910118;mov %ebp,0x91011c;mov %esi,0x910120;mov "
        "%edi,0x910124;mov %ecx,0x910128;mov 40(%esp),%eax;mov %eax,0x910138;fstps "
        "0x91012c;pushfl;popl 0x910130;add $0x30,%esp;popal;ret");
}
static void __attribute__((naked, noinline)) blizzard_call(void) {
    __asm__ volatile("pushal;mov $0x910000,%esi;mov $8192,%ecx;call 0x1453c5;fstps "
                     "0x910140;fstps 0x910144;popal;ret");
}
static void scope(U rate) {
    *(B *)0x2fd55c = rate;
    put32(0x2fd558, rate == 60 ? 0x3f800000 : rate == 90 ? 0x3f2aaaab : 0x3f000000);
    *(B *)0x48e611 = 1;
    *(B *)0x484d75 = 0x44;
    put32(0x1c3390, 0x1c0800);
    *(B *)0x8688f8 = *(B *)0x47e795 = *(B *)0x4bc6aa = *(B *)0x47e727 = *(B *)0x4bc680 =
        0;
}
static U expected(U rate, U present) {
    return rate == 60 ? 1 : rate == 120 ? !(present & 1) : present % 3 != 0;
}
static int probe(void) {
    U map[6] = {0x10000, 0x9f0000, 7, 0x32, (U)-1, 0};
    CHECK(syscall3(90, (int)map, 0, 0) == 0x10000);
    /* INSTALL_HELPERS */
    static const B sine[] = {0x51, 0xdb, 0x04, 0x24, 0xd8, 0x0d, 0x90,
                             0xd7, 0x1e, 0,    0xd9, 0xfe, 0x59, 0xc3};
    static const B cosine[] = {0x51, 0xdb, 0x04, 0x24, 0xd8, 0x0d, 0x90,
                               0xd7, 0x1e, 0,    0xd9, 0xff, 0x59, 0xc3};
    copy((B *)0x153f60, sine, sizeof(sine));
    copy((B *)0x153f80, cosine, sizeof(cosine));
    *(float *)0x1ed790 = 9.58738019107841e-05f;
    for (U rate = 60; rate <= 120; rate += 30) {
        scope(rate);
        U accepted = 0;
        for (U present = 0; present < rate * 10; present++) {
            put32(0x1c3360, present);
            *(unsigned short *)0x910030 = 0;
            put32(0x910100, 12);
            put32(0x910104, (12 << 8) & 65535);
            put32(0x910108, (12 << 7) & 65535);
            normal_call();
            U inc = expected(rate, present);
            CHECK(*(unsigned short *)0x910030 == inc);
            CHECK(*(U *)0x910124 == 12 + inc);
            CHECK(*(U *)0x910128 == ((12 + inc) << 8));
            accepted += inc;
        }
        CHECK(accepted == 600);
        for (U phase = 0; phase < 65536; phase++) {
            U present = phase % 6;
            put32(0x1c3360, present);
            *(unsigned short *)0x910030 = phase;
            U edi = (U)(int)(short)phase + 28;
            put32(0x910100, edi);
            put32(0x910104, (edi << 8) & 65535);
            put32(0x910108, (edi << 7) & 65535);
            normal_call();
            U inc = expected(rate, present);
            CHECK(*(unsigned short *)0x910030 == (unsigned short)(phase + inc));
            CHECK(*(U *)0x910124 == edi + inc);
            CHECK(*(U *)0x910128 == (((edi + inc) << 8) & 65535));
            CHECK(*(U *)0x910110 == (((edi + inc) << 7) & 65535) &&
                  *(U *)0x910138 == (((edi + inc) << 7) & 65535) &&
                  *(U *)0x910114 == 0x22334455 && *(U *)0x910118 == 0x33445566 &&
                  *(U *)0x91011c == 0x44556677 && *(U *)0x910120 == 0x910000);
            U flags = *(U *)0x910130;
            CHECK((flags & 0x885) == 4);
            CHECK(!!(flags & 64) == !*(U *)0x910128);
        }
        for (U present = 0; present < 30; present++) {
            callsite();
            put32(0x1c3360, present);
            *(unsigned short *)0x910030 = 7;
            *(float *)0x910004 = 3.25f;
            blizzard_call();
            CHECK(*(unsigned short *)0x910030 == 7 + expected(rate, present));
            CHECK(*(float *)0x910140 == 3.25f);
            CHECK(*(float *)0x910144 > .7f && *(float *)0x910144 < .71f);
        }
    }
    /* Restore both native CALL and seven following source bytes while COS is suspended.
     */
    static const B restore_cos[] = {
        0x60, 0xc7, 0x05, 0xc6, 0x53, 0x14, 0x00, 0xb6, 0xeb, 0x00, 0x00, 0xc7, 0x05, 0xca, 0x53, 0x14, 0x00, 0xd9, 0x46, 0x04, 0x66, 0xc7, 0x05,
        0xce, 0x53, 0x14, 0x00, 0xff, 0x46, 0x30, 0xc3, 0x61, 0xd9, 0xe8, 0xc3};
    copy((B *)0x153f80, restore_cos, sizeof(restore_cos));
    scope(120);
    put32(0x1c3360, 0);
    callsite();
    *(unsigned short *)0x910030 = 9;
    blizzard_call();
    CHECK(*(unsigned short *)0x910030 == 10);
    CHECK(*(float *)0x910140 == 3.25f && *(float *)0x910144 == 1.f);
    CHECK(*(U *)0x1453c6 == 0xebb6);
    blizzard_call();
    CHECK(*(unsigned short *)0x910030 == 11);
    output("PASS actual scattered i386 snowfall phase: all65536 phases x60/90/120,600 "
           "opportunities/10sec, register/flags/x87 ABI, native fallback and in-flight "
           "source restoration\n");
    return 0;
}
void _start(void) { syscall3(1, probe(), 0, 0); }
