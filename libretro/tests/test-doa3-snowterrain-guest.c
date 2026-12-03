/* Exercise the actual generated i386 code; no game executable is needed. */
typedef unsigned U;
typedef unsigned char B;
static int syscall3(int call, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80"
                     : "=a"(r)
                     : "a"(call), "b"(a), "c"(b), "d"(c)
                     : "memory");
    return r;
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
#define CHECK(x)            \
    do {                    \
        if (!(x))           \
            fail(__LINE__); \
    } while (0)
static void copy(B *d, const B *s, U n)
{
    while (n--)
        *d++ = *s++;
}
static void zero(B *d, U n)
{
    while (n--)
        *d++ = 0;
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
static void number(U n)
{
    char s[16];
    U p = 15;
    s[p--] = '\n';
    do {
        s[p--] = '0' + n % 10;
        n /= 10;
    } while (n);
    syscall3(4, 1, (int)(s + p + 1), 15 - p);
}
static int mapping(U a, U n, U fd, U off)
{
    U args[6] = { a, n, 7, 0x11, fd, off };
    return syscall3(90, (int)args, 0, 0);
}


static U seed = 1;
static U next(void)
{
    seed = seed * 1664525 + 1013904223;
    return seed;
}
static U raw[240], bank[240], expected[240];

/* Independently typed native history reference; optional --xbe substitutes
 * the original pure 1443C0 routine for stronger source-equivalence controls. */
static U native_history_reference(void)
{
    volatile U *r = (volatile U *)0x47e7d0;
    for (U n = 0; n < 30; n++) {
        volatile U *d = (volatile U *)(0x90daa0 + n * 32);
        U old[4];
        for (U a = 0; a < 4; a++)
            old[a] = d[a];
        U j = n % 15;
        if (j == 0) {
            for (U a = 0; a < 3; a++) {
                long double x = *(volatile float *)&r[n * 8 + a],
                            y = *(volatile float *)&r[(n + 1) * 8 + a];
                *(volatile float *)&d[a] = (float)((x + y) * .5L);
            }
        } else if (j == 1) {
            long double x = *(volatile float *)&r[n * 8],
                        y = *(volatile float *)&r[n * 8 + 1],
                        z = *(volatile float *)&r[n * 8 + 2];
            long double qx = *(volatile float *)&r[(n - 1) * 8],
                        qy = *(volatile float *)&r[(n - 1) * 8 + 1],
                        qz = *(volatile float *)&r[(n - 1) * 8 + 2];
            volatile float scaledx = (float)((x - qx) * .5L),
                           zdiff = (float)(z - qz);
            *(volatile float *)&d[0] = (float)((long double)scaledx + x);
            *(volatile float *)&d[1] = (float)((y - qy) * .5L + y);
            *(volatile float *)&d[2] = (float)((long double)zdiff * .5L + z);
        } else
            for (U a = 0; a < 4; a++)
                d[a] = r[n * 8 + a];
        for (U a = 0; a < 4; a++)
            d[4 + a] = old[a];
    }
    return 1;
}
static void lifecycle_case(U turn, U entry)
{
    if (turn == 3) {
        U n = 0;
        while (n < 240 && raw[n] == bank[n])
            n++;
        if (n == 240)
            turn = 0;
    }

    copy((B *)0x47e7d0, (B *)raw, sizeof(raw));
    copy((B *)0x90daa0, (B *)bank, sizeof(bank));
    if (turn != 1) {
        if (turn == 3)
            for (U n = 0; n < 30; n++)
                for (U axis = 0; axis < 3; axis++) {
                    volatile float *p =
                        (volatile float *)(0x47e7d0 + n * 32 + axis * 4);
                    __asm__ volatile("flds %1;fadds %2;fmuls %3;fstps %0"
                                     : "=m"(*p)
                                     : "m"(*p), "m"(p[4]),
                                       "m"(*(float *)0x1ed480)
                                     : "st");
                }
        CHECK(((U(*)(void))0x1443c0)() == 1);
    }
    copy((B *)expected, (B *)0x90daa0, sizeof(expected));
    copy((B *)0x47e7d0, (B *)raw, sizeof(raw));
    copy((B *)0x90daa0, (B *)bank, sizeof(bank));
    CHECK(((U(*)(void))entry)() == 1);
    for (U i = 0; i < 240; i++) {
        CHECK(*(U *)(0x90daa0 + i * 4) == expected[i]);
        CHECK(*(U *)(0x47e7d0 + i * 4) == raw[i]);
    }
}
static int probe(void)
{
    U mapped[6] = { 0x10000, 0x1000000, 7, 0x32, (U)-1, 0 };
    CHECK((U)syscall3(90, (int)mapped, 0, 0) == 0x10000);
    *(U *)0x1ed480 = 0x3f000000;
    /* INSTALL_HELPERS */
    /* INSTALL_ORIGINAL */
    U (*history)(void) = (U(*)(void))0x1443c0;
    U (*half)(void) = (U(*)(void))HALF_ENTRY;
    for (U test = 0; test < 10000; test++) {
        for (U i = 0; i < 240; i++) {
            float v = (int)(next() % 1000000) / 10000.f - 50.f;
            raw[i] = bits(v);
            bank[i] = next();
        }
        for (U n = 0; n < 30; n++) {
            raw[n * 8 + 3] = 0x3f800000;
            raw[n * 8 + 7] = 0x3f800000;
        }
        copy((B *)0x47e7d0, (B *)raw, sizeof(raw));
        copy((B *)0x90daa0, (B *)bank, sizeof(bank));
        for (U n = 0; n < 30; n++)
            for (U axis = 0; axis < 3; axis++) {
                volatile float *p =
                    (volatile float *)(0x47e7d0 + n * 32 + axis * 4);
                __asm__ volatile("flds %1;fadds %2;fmuls %3;fstps %0"
                                 : "=m"(*p)
                                 : "m"(*p), "m"(p[4]), "m"(*(float *)0x1ed480)
                                 : "st");
            }
        CHECK(history() == 1);
        copy((B *)expected, (B *)0x90daa0, sizeof(expected));
        copy((B *)0x47e7d0, (B *)raw, sizeof(raw));
        copy((B *)0x90daa0, (B *)bank, sizeof(bank));
        CHECK(half() == 1);
        for (U i = 0; i < 240; i++)
            if (*(U *)(0x90daa0 + i * 4) != expected[i]) {
                output("MISMATCH test/word/expected/actual ");
                number(test);
                number(i);
                number(expected[i]);
                number(*(U *)(0x90daa0 + i * 4));
                return 1;
            }
    }

    U rates[] = { 0, 60, 90, 120 };
    U count = 0;
    *(U *)0x1c3390 = 0x1c0800;
    *(B *)0x47e727 = 3;
    *(B *)0x4bc680 = 0;
    for (U r = 0; r < 4; r++)
        for (U paused = 0; paused < 2; paused++)
            for (U phase = 0; phase < 6; phase++)
                for (U aux = 0; aux < 2; aux++)
                    for (U special = 0; special < 2; special++)
                        for (U area = 0; area < 2; area++)
                            for (U fresh = 0; fresh < 2; fresh++) {
                                U rate = rates[r];
                                *(B *)0x2fd55c = rate;
                                *(U *)0x2fd558 = rate == 90  ? 0x3f2aaaab :
                                                 rate == 120 ? 0x3f000000 :
                                                               0x3f800000;
                                *(B *)0x47e795 = paused;
                                *(U *)0x1c3360 = phase;
                                *(B *)0x8688f8 = aux;
                                *(B *)0x4bc6aa = special;
                                *(B *)0x48e611 = area;
                                *(B *)0x484d74 = 0x37;
                                *(B *)0x484d75 = 0x44;
                                if (fresh)
                                    copy((B *)bank, (B *)raw, sizeof(bank));
                                else
                                    for (U i = 0; i < 240; i++)
                                        bank[i] = next();
                                U expectedturn = 0;
                                if (!paused && !aux && !special && area == 1) {
                                    if (rate == 120)
                                        expectedturn = phase & 1 ? 1 : 2;
                                    else if (rate == 90)
                                        expectedturn = phase % 3 == 1 ? 1 :
                                                       phase % 3 == 2 ? 3 :
                                                                        2;
                                }
                                CHECK(((U(*)(void))TURN_ENTRY)() ==
                                      expectedturn);
                                lifecycle_case(expectedturn, HISTORY_ENTRY);
                                count++;
                            }
    /* A paused producer leaves a stale prior pose; repeated paused calls still
     * use current poses and never alternate midpoint/current. */
    *(B *)0x2fd55c = 90;
    *(U *)0x2fd558 = 0x3f2aaaab;
    *(B *)0x47e795 = 1;
    *(B *)0x8688f8 = 0;
    *(B *)0x4bc6aa = 0;
    *(B *)0x48e611 = 1;
    for (U p = 0; p < 100; p++) {
        *(U *)0x1c3360 = p;
        lifecycle_case(0, HISTORY_ENTRY);
        copy((B *)bank, (B *)expected, sizeof(bank));
    }

    /* Chained live FPS changes keep every history word in native units. Restore
     * the same history/raw/counter image and repeat each invocation as a load.
     */
    U sequence[] = { 60, 120, 90, 120, 60, 90 };
    U present = 11, loadbank[240];
    *(B *)0x47e795 = 0;
    *(B *)0x8688f8 = 0;
    *(B *)0x4bc6aa = 0;
    *(B *)0x48e611 = 1;
    for (U mode = 0; mode < 6; mode++)
        for (U frame = 0; frame < 24; frame++) {
            U rate = sequence[mode];
            *(B *)0x2fd55c = rate;
            *(U *)0x2fd558 = rate == 90  ? 0x3f2aaaab :
                             rate == 120 ? 0x3f000000 :
                                           0x3f800000;
            for (U n = 0; n < 30; n++)
                for (U a = 0; a < 3; a++) {
                    raw[n * 8 + 4 + a] = raw[n * 8 + a];
                    volatile float *v = (volatile float *)&raw[n * 8 + a];
                    *v += .001f;
                }
            *(U *)0x1c3360 = ++present;
            U turn = rate == 90  ? (present % 3 == 1 ? 1 :
                                    present % 3 == 2 ? 3 :
                                                       2) :
                     rate == 120 ? (present & 1 ? 1 : 2) :
                                   0;
            lifecycle_case(turn, HISTORY_ENTRY);
            copy((B *)loadbank, (B *)expected, sizeof(loadbank));
            lifecycle_case(turn, HISTORY_ENTRY);
            for (U j = 0; j < 240; j++)
                CHECK(expected[j] == loadbank[j]);
            copy((B *)bank, (B *)expected, sizeof(bank));
        }
    output("PASS original/scattered midpoint10000poses; "
           "pause/resume/native/fresh/area lifecyclecases plus144 FPS/load "
           "steps ");
    number(count);
    return 0;
}
void _start(void)
{
    syscall3(1, probe(), 0, 0);
}
