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
static void bridge(U entry, U phase, U helper)
{
    B code[64];
    U n = 0;
    code[n++] = 0x56;
    code[n++] = 0xbe;
    put32(code + n, 0x300200);
    n += 4;
    for (U i = 0; i < 4; i++) {
        code[n++] = 0x6a;
        code[n++] = 0;
    }
    if (helper) {
        code[n++] = 0x68;
        put32(code + n, 0xf6621);
        n += 4;
    }
    code[n++] = 0xb8;
    put32(code + n, phase);
    n += 4;
    code[n++] = 0x31;
    code[n++] = 0xd2;
    code[n++] = 0xb9;
    put32(code + n, 42);
    n += 4;
    code[n++] = 0xe9;
    put32(code + n, entry - (0x300100 + n + 4));
    n += 4;
    copy((B *)0x300100, code, n);
    ((void (*)(void))0x300100)();
}
static U status(U comparison)
{
    if (comparison == 0)
        __asm__ volatile("fninit;fld1;fldz;fcompp");
    else if (comparison == 1)
        __asm__ volatile("fninit;fld1;fld1;fcompp");
    else
        __asm__ volatile("fninit;fldz;fld1;fcompp");
    unsigned short sw;
    __asm__ volatile("fnstsw %0" : "=am"(sw));
    U v = (sw >> 8) & 0x44, p = 0;
    while (v) {
        p ^= v & 1;
        v >>= 1;
    }
    return !p;
}
int probe(void)
{
    U map[] = { 0x10000, 0xd00000, 7, 0x32, -1u, 0 };
    CHECK(syscall3(90, (int)map, 0, 0) == 0x10000);
    for (U h = 0; h < 2; h++)
        copy((B *)helpers[h].address, helpers[h].code, helpers[h].n);
    const B tail[] = { 0x89, 0x15, 8, 2,    0x30, 0,    0x9c, 0x58,
                       0xa3, 12,   2, 0x30, 0,    0x5e, 0xc3 };
    copy((B *)0xf6632, tail, sizeof(tail));
    for (U high = 0; high < 2; high++) {
        copy((B *)0xf661c, high ? source : native, 22);
        for (U phase = 0; phase < (high ? 252 : 42); phase++)
            for (U comparison = 0; comparison < 3; comparison++) {
                *(unsigned short *)0x300206 = phase;
                U parity = status(comparison);
                bridge(0xf661c, phase, 0);
                CHECK(*(U *)0x300208 == (high ? phase / 6 : phase));
                CHECK(*(unsigned short *)0x300206 == phase);
                CHECK(((*(U *)0x30020c >> 2) & 1) == parity);
            }
    }
    /* Resume a high helper after native source and RAM phase were restored. */
    copy((B *)0xf661c, native, 22);
    for (U phase = 0; phase < 252; phase++) {
        *(unsigned short *)0x300206 = phase / 6;
        status(0);
        bridge(0xfda21, phase, 1);
        CHECK(*(U *)0x300208 == phase / 6);
        CHECK(*(unsigned short *)0x300206 == phase / 6);
    }
    /* Original DIV remains a real instruction under either source mode. */
    for (U high = 0; high < 2; high++) {
        copy((B *)0xf661c, high ? source : native, 22);
        for (U phase = 0; phase < 42; phase++) {
            *(unsigned short *)0x300206 = phase;
            status(1);
            bridge(0xf6621, phase, 0);
            CHECK(*(U *)0x300208 == phase &&
                  *(unsigned short *)0x300206 == phase);
        }
    }
    output("PASS real i386 reticle quotient/status, retained phase and saved "
           "helper/DIV boundaries\n");
    return 0;
}
void _start(void)
{
    int result = probe();
    syscall3(1, result, 0, 0);
}
