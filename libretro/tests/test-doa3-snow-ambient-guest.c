/* Execute generated guest instructions on an actual i386 CPU path. */
typedef unsigned U;
typedef unsigned char B;
static int syscall3(int call, int a, int b, int c)
{
    int result;
    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(call), "b"(a), "c"(b), "d"(c)
                     : "memory");
    return result;
}
static void output(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    syscall3(4, 1, (int)s, n);
}
static void fail(int line)
{
    char n[12];
    int i = 11;
    n[i--] = '\n';
    do {
        n[i--] = '0' + line % 10;
        line /= 10;
    } while (line);
    output("FAIL ");
    syscall3(4, 1, (int)(n + i + 1), 11 - i);
    syscall3(1, 1, 0, 0);
}
#define CHECK(x)            \
    do {                    \
        if (!(x))           \
            fail(__LINE__); \
    } while (0)
static U u(const B *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (U)p[3] << 24;
}
static void copy(B *to, const B *from, U n)
{
    while (n--)
        *to++ = *from++;
}
static U bits(float f)
{
    union {
        float f;
        U u;
    } v;
    v.f = f;
    return v.u;
}
static float absolute(float f)
{
    return f < 0 ? -f : f;
}
/* HELPERS */
/* SOURCE */
int probe(void)
{
    U map[] = { 0x10000, 0xd00000, 7, 0x32, -1u, 0 };
    CHECK(syscall3(90, (int)map, 0, 0) == 0x10000);
    const B rng[] = { 0xb8, 0x78, 0x56, 0x34, 0x12, 0xff,
                      0x05, 0,    0,    0x30, 0,    0xc3 };
    const B accepted[] = { 0xff, 0x05, 4, 0, 0x30, 0, 0xc3 };
    copy((B *)0x159d10, rng, sizeof(rng));
    copy((B *)0xf7150, accepted, sizeof(accepted));
    *(B *)0xf71aa = 0xc3;
    for (U mode = 0; mode < 2; mode++) {
        for (U i = 0; i < 6; i++)
            copy((B *)helpers[i].address, helpers[i].code[mode], helpers[i].n);
        copy((B *)0xf714b, source, 5);
        copy((B *)0xf7193, threshold, 6);
        *(B *)0xf7199 = 0xc3;
        U rate = 90 + 30 * mode;
        *(float *)0x2fd558 = 60.0f / rate;
        *(float *)0x1ed558 = .02f;
        for (U start = 0; start < 32; start++) {
            *(U *)0x300000 = 0;
            *(U *)0x300004 = 0;
            for (U j = 0; j < rate * 10; j++) {
                *(U *)0x1c3360 = start + j;
                U a = 0, c = 0x789abcde, d = 0xdeadbeef;
                __asm__ volatile("call *%3"
                                 : "+a"(a), "+c"(c), "+d"(d)
                                 : "r"(0xf714b)
                                 : "memory", "cc");
                CHECK(a == 0x12345678 && c == 0x789abcde && d == 0xdeadbeef);
            }
            CHECK(*(U *)0x300000 == rate * 10);
            CHECK(*(U *)0x300004 == 600);
        }
        float value = ((float (*)(void))0xf7193)();
        CHECK(absolute(value - (.02f * (60.0f / rate))) < .00000001f);
        unsigned short status;
        __asm__ volatile("fnstsw %0" : "=a"(status));
        CHECK((status & 0x3800) == 0);
    }
    output("PASS real i386 snow RNG preservation, native opportunity clock, "
           "threshold scaling and x87 stack\n");
    return 0;
}
void _start(void)
{
    int result = probe();
    syscall3(1, result, 0, 0);
}
