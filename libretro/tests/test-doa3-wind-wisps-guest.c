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
static void restore_stub(U address, U counter)
{
    B code[77] = { 0xff, 0x05 };
    put32(code + 2, counter);
    U n = 6;
    for (U i = 0; i < 10; i++) {
        code[n++] = 0xc6;
        code[n++] = 0x05;
        put32(code + n, 0x152e2f + i);
        n += 4;
        code[n++] = native[i];
    }
    code[n++] = 0xc3;
    CHECK(n == sizeof(code));
    copy((B *)address, code, n);
}
static void saved_return_bridge(U helper, U skip)
{
    B code[32];
    U n = 0;
    if (skip) {
        code[n++] = 0xb8;
        put32(code + n, 1);
        n += 4;
        code[n++] = 0x31;
        code[n++] = 0xd2;
        code[n++] = 0xb9;
        put32(code + n, 2);
        n += 4;
    }
    code[n++] = 0x68;
    put32(code + n, 0x300130);
    n += 4;
    code[n++] = 0x68;
    put32(code + n, 0x152e34);
    n += 4;
    code[n++] = 0xe9;
    put32(code + n, helper - (0x300100 + n + 4));
    n += 4;
    copy((B *)0x300100, code, n);
    *(B *)0x300130 = 0xc3;
    ((void (*)(void))0x300100)();
}

int probe(void)
{
    U map[] = { 0x10000, 0xd00000, 7, 0x32, -1u, 0 };
    CHECK(syscall3(90, (int)map, 0, 0) == 0x10000);
    const B emit[] = { 0xff, 0x05, 0, 0, 0x30, 0, 0xc3 },
            update[] = { 0xff, 0x05, 4, 0, 0x30, 0, 0xc3 };
    copy((B *)0x15040b, emit, sizeof(emit));
    copy((B *)0x150683, update, sizeof(update));
    *(B *)0x152e39 = 0xc3;
    for (U mode = 0; mode < 2; mode++) {
        for (U i = 0; i < 3; i++)
            copy((B *)helpers[i].address, helpers[i].code[mode], helpers[i].n);
        copy((B *)0x152e2f, source, 10);
        U rate = 90 + 30 * mode;
        for (U start = 0; start < 256; start++) {
            *(U *)0x300000 = 0;
            *(U *)0x300004 = 0;
            for (U j = 0; j < rate * 10; j++) {
                *(U *)0x1c3360 = start + j;
                ((void (*)(void))0x152e2f)();
            }
            CHECK(*(U *)0x300000 == 600 && *(U *)0x300004 == 600);
        }
    }
    output("PASS nominal i386 wisp phase counts\n");
    /* Restore while either original callee is suspended inside the helper. */
    for (U where = 0; where < 2; where++) {
        copy((B *)0x15040b, emit, sizeof(emit));
        copy((B *)0x150683, update, sizeof(update));
        restore_stub(where ? 0x150683 : 0x15040b, where ? 0x300004 : 0x300000);
        copy((B *)0x152e2f, source, 10);
        *(U *)0x1c3360 = 0;
        *(U *)0x300000 = 0;
        *(U *)0x300004 = 0;
        ((void (*)(void))0x152e2f)();
        CHECK(*(U *)0x300000 == 1 && *(U *)0x300004 == 1);
        for (U j = 0; j < 10; j++)
            CHECK(*((B *)0x152e2f + j) == native[j]);
    }
    copy((B *)0x15040b, emit, sizeof(emit));
    copy((B *)0x150683, update, sizeof(update));
    /* Old saved PC at the second CALL survives both install and restore. */
    for (U installed = 0; installed < 2; installed++) {
        copy((B *)0x152e2f, installed ? source : native, 10);
        *(U *)0x300000 = 1;
        *(U *)0x300004 = 0;
        ((void (*)(void))0x152e34)();
        CHECK(*(U *)0x300000 == 1 && *(U *)0x300004 == 1);
    }
    /* Resume an accepted or rejected helper with OFF already restored. */
    for (U skip = 0; skip < 2; skip++) {
        copy((B *)0x152e2f, native, 10);
        *(U *)0x300000 = 0;
        *(U *)0x300004 = 0;
        saved_return_bridge(skip ? 0xf0c81 : 0xf0e81, skip);
        CHECK(*(U *)0x300000 == (skip ? 0 : 1) &&
              *(U *)0x300004 == (skip ? 0 : 1));
    }
    output("PASS real i386 Forest wind wisps: native cadence and "
           "saved-PC/install/restore paths\n");
    return 0;
}
void _start(void)
{
    int result = probe();
    syscall3(1, result, 0, 0);
}
