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
static void put32(B *p, U value)
{
    for (U i = 0; i < 4; i++)
        p[i] = value >> (8 * i);
}
static void resume_bridge(U target, U helper)
{
    B code[11];
    U n = 0;
    code[n++] = 0x56;
    if (helper) {
        code[n++] = 0x68;
        put32(code + n, 0x10046d);
        n += 4;
    }
    code[n++] = 0xe9;
    put32(code + n, target - (0x300100 + n + 4));
    n += 4;
    copy((B *)0x300100, code, n);
    ((void (*)(void))0x300100)();
}
int probe(void)
{
    U map[] = { 0x10000, 0xd00000, 7, 0x32, -1u, 0 };
    CHECK(syscall3(90, (int)map, 0, 0) == 0x10000);
    for (U i = 0; i < sizeof(helpers) / sizeof(helpers[0]); i++) {
        copy((B *)helpers[i].address, helpers[i].code, helpers[i].n);
    }
    *(B *)0x100466 = 0x56;
    copy((B *)0x100467, source, 17);
    *(B *)0x100478 = 0xc3;
    float starts[] = { 0, .25f, .5f, .75f, 1.2f };
    for (U rate = 90; rate <= 120; rate += 30)
        for (U k = 0; k < 5; k++) {
            float dt = 60.f / rate, fraction = starts[k];
            U clock = 10;
            *(U *)0x2fd558 = bits(dt);
            *(U *)0x8760a4 = bits(fraction);
            *(U *)0x876ab8 = clock;
            for (U n = 0; n < rate * 10; n++) {
                long double f = (long double)fraction + (long double)dt;
                if (f >= 1) {
                    f -= 1;
                    clock++;
                }
                fraction = (float)f;
                ((void (*)(void))0x100466)();
                CHECK(*(U *)0x876ab8 == clock);
                CHECK(*(U *)0x8760a4 == bits(fraction));
            }
            unsigned short sw;
            __asm__ volatile("fnstsw %0" : "=am"(sw));
            CHECK((sw & 0x3800) == 0);
        }
    output("PASS nominal storm i386 clock\n");
    /* A helper already has a return to the original second instruction.
     * Restore OFF first and resume it with exactly that saved stack shape. */
    for (U installed = 0; installed < 2; installed++) {
        copy((B *)0x100467, installed ? source : native, 17);
        *(U *)0x876ab8 = 9;
        *(U *)0x8760a4 = bits(.25f);
        *(U *)0x2fd558 = bits(.5f);
        resume_bridge(0xf4991, 1);
        CHECK(*(U *)0x876ab8 == 9 && *(U *)0x8760a4 == bits(.75f));
        *(U *)0x876ab8 = 9;
        *(U *)0x8760a4 = bits(.75f);
        resume_bridge(0xf4991, 1);
        CHECK(*(U *)0x876ab8 == 10 && *(U *)0x8760a4 == bits(.25f));
        /* Original MOV and POP instruction boundaries remain usable. */
        *(U *)0x876ab8 = 10;
        *(U *)0x8760a4 = bits(.75f);
        resume_bridge(0x10046d, 0);
        CHECK(*(U *)0x876ab8 == 10 && *(U *)0x8760a4 == bits(0));
        *(U *)0x8760a4 = bits(.75f);
        resume_bridge(0x100477, 0);
        CHECK(*(U *)0x8760a4 == bits(.75f));
    }
    output("PASS real i386 storm visual clock fractional, carry and saved-PC "
           "restore paths\n");
    return 0;
}
__asm__(".global _start\n_start:\n call probe\n mov %eax,%ebx\n mov $1,%eax\n "
        "int $0x80\n");
