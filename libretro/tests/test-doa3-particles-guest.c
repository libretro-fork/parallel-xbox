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
typedef struct Particle {
    float p[4], v[4];
    U index;
    unsigned short active, image;
} Particle;
static U native_calls, history_calls[2], ripple_calls, recycles, splashes,
    material_calls;
static float splash_position[3], splash_amplitude;
static float ground = 1.3f;
static U restore_on_height, restore_on_history;
static void restore_callers(void);
static int high_ref(void)
{
    U r = *(B *)0x2fd55c, s = *(U *)0x2fd558;
    return (r == 90 && s == 0x3f2aaaab) || (r == 120 && s == 0x3f000000);
}
static float __attribute__((noinline)) test_height(float x, float z)
{
    (void)x;
    (void)z;
    if (restore_on_height) {
        restore_on_height = 0;
        restore_callers();
    }
    return ground;
}
static int __attribute__((noinline)) test_material(float x, float z)
{
    (void)x;
    (void)z;
    material_calls++;
    return 6;
}
static int __attribute__((noinline)) test_predicate(int x)
{
    return x == 6;
}
static int __attribute__((noinline)) test_splash(float *p, float a)
{
    for (U i = 0; i < 3; i++)
        splash_position[i] = p[i];
    splash_amplitude = a;
    splashes++;
    return 1;
}
static int __attribute__((noinline)) test_recycle(Particle *p, void *base)
{
    CHECK(base == (void *)0x865c00);
    recycles++;
    int last = *(int *)0x868800;
    CHECK(last >= 0 && last < 256 && p->index < 256);
    Particle **list = (Particle **)0x868400;
    Particle *tail = list[last];
    tail->index = p->index;
    list[p->index] = tail;
    p->active = 0;
    *(int *)0x868800 = last - 1;
    return 1;
}
static int __attribute__((noinline)) test_history(int p)
{
    CHECK(p == 0 || p == 1);
    if (restore_on_history) {
        restore_on_history = 0;
        restore_callers();
    }
    history_calls[p]++;
    return 1;
}
static int __attribute__((noinline)) test_ripples(void)
{
    ripple_calls++;
    return 1;
}
static float __attribute__((thiscall, naked, noinline)) test_length(float *v)
{
    (void)v;
    __asm__ volatile("flds (%ecx)\n fmul %st(0),%st(0)\n flds 4(%ecx)\n fmul "
                     "%st(0),%st(0)\n faddp\n flds 8(%ecx)\n fmul "
                     "%st(0),%st(0)\n faddp\n fsqrt\n ret\n");
}
static int __attribute__((noinline)) native_step(void)
{
    native_calls++;
    int n = *(int *)0x868800;
    for (int i = 0; i <= n; i++) {
        Particle *p = ((Particle **)0x868400)[i];
        p->p[0] += p->v[0];
        p->p[1] += p->v[1];
        p->p[2] += p->v[2];
        if (p->p[1] < -1.f)
            test_recycle(p, (void *)0x865c00);
        if (ground > p->p[1] && p->p[1] - p->v[1] > ground) {
            material_calls++;
            if (*(int *)0x865be8) {
                float a[3] = { p->p[0], ground + *(float *)0x1ed798, p->p[2] };
                test_splash(a, .2f);
            }
            test_recycle(p, (void *)0x865c00);
        }
        p->v[1] -= *(float *)0x207580;
        float norm = test_length(p->v);
        if (norm > .15f) {
            float scale = .15f / norm;
            for (U j = 0; j < 3; j++)
                p->v[j] *= scale;
        }
    }
    return 1;
}
static void jump(U a, U to)
{
    *(B *)a = 0xe9;
    *(U *)(a + 1) = to - a - 5;
}
/* HELPERS */
/* SOURCES */
static void restore_callers(void)
{
    for (U i = 0; i < sizeof(sources) / sizeof(sources[0]); i++)
        *(U *)(sources[i].a + 1) = sources[i].native - sources[i].a - 5;
}
static void install_callers(void)
{
    for (U i = 0; i < sizeof(sources) / sizeof(sources[0]); i++)
        *(U *)(sources[i].a + 1) = sources[i].target - sources[i].a - 5;
}
static void scope(U rate)
{
    *(B *)0x2fd55c = rate;
    *(U *)0x2fd558 = rate == 90  ? 0x3f2aaaab :
                     rate == 120 ? 0x3f000000 :
                                   0x3f800000;
    *(B *)0x480b70 = 1;
    *(B *)0x48e611 = 0;
    *(B *)0x484d74 = 0x37;
    *(B *)0x8688f8 = 0;
    *(U *)0x1c3390 = 0x1c0800;
    *(U *)0x868804 = 0xf60f0;
    *(U *)0x868850 = 0xdbf60;
    *(U *)0x86503c = 256;
    *(U *)0x865040 = 0xf6100;
}
static Particle *init(float x, float y, float z, float vx, float vy, float vz)
{
    Particle *p = (Particle *)0x865c00;
    zero((B *)p, 40);
    p->p[0] = x;
    p->p[1] = y;
    p->p[2] = z;
    p->v[0] = vx;
    p->v[1] = vy;
    p->v[2] = vz;
    p->active = 1;
    *(U *)0x868800 = 0;
    *(Particle **)0x868400 = p;
    *(U *)0x865be8 = 1;
    native_calls = recycles = splashes = material_calls = 0;
    return p;
}
static int step(void)
{
    return ((int (*)(void))0xf7685)();
}
static void frame_histories(void)
{
    ((void (*)(void))0xf766a)();
}
static float launch(float *v)
{
    float r;
    __asm__ volatile("call *%2"
                     : "=t"(r)
                     : "c"(v), "r"(0xde0e8)
                     : "eax", "edx", "memory", "cc");
    return r;
}
static void check_empty(void)
{
    unsigned short sw;
    __asm__ volatile("fnstsw %0" : "=am"(sw));
    CHECK((sw & 0x3841) == 0);
}
/* PRIVATE_HISTORY */
int probe(void)
{
    U map[] = { 0x10000, 0xd00000, 7, 0x32, -1u, 0 };
    CHECK(syscall3(90, (int)map, 0, 0) == 0x10000);
    __asm__ volatile("fninit");
    for (U i = 0; i < sizeof(helpers) / sizeof(helpers[0]); i++)
        copy((B *)helpers[i].a, helpers[i].bytes, helpers[i].n);
    for (U i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        *(B *)sources[i].a = 0xe8;
        *(U *)(sources[i].a + 1) = sources[i].target - sources[i].a - 5;
        *(B *)(sources[i].a + 5) = 0xc3;
    }
    *(B *)0xf766a = 0x6a;
    *(B *)0xf766b = 0;
    *(B *)0xf7671 = 0x6a;
    *(B *)0xf7672 = 1;
    *(B *)0xf7678 = 0x83;
    *(B *)0xf7679 = 0xc4;
    *(B *)0xf767a = 8;
    jump(0xdca40, (U)native_step);
    jump(0xdc8e0, (U)test_recycle);
    jump(0xf60f0, (U)test_height);
    jump(0xd4410, (U)test_material);
    jump(0xd5440, (U)test_predicate);
    jump(0xdbbe0, (U)test_splash);
    jump(0x1542d0, (U)test_length);
    jump(0xdcf90, (U)test_history);
    jump(0xdbc80, (U)test_ripples);
    *(float *)0x207580 = .0027222223579883575f;
    *(float *)0x1ed798 = .01f;
    for (U rate = 90; rate <= 120; rate += 30) {
        scope(60);
        Particle *p = init(.1f, 100.f, -.3f, .001f, .08f, -.002f);
        for (U i = 0; i < 60; i++)
            CHECK(step() == 1);
        float expected[6];
        for (U j = 0; j < 3; j++) {
            expected[j] = p->p[j];
            expected[j + 3] = p->v[j];
        }
        CHECK(native_calls == 60);
        check_empty();
        scope(rate);
        p = init(.1f, 100.f, -.3f, .001f, .08f, -.002f);
        for (U i = 0; i < rate; i++)
            CHECK(step() == 1);
        CHECK(!native_calls && !recycles && !splashes);
        for (U j = 0; j < 3; j++) {
            CHECK(absolute(p->p[j] - expected[j]) < .0005f);
            CHECK(absolute(p->v[j] - expected[j + 3]) < .000005f);
        }
        check_empty();
        /* Horizontal launch derivative is native-unit before cap/jitter;
         * vertical authored component and every original caller register remain
         * unchanged. */
        float dt = 60.f / rate, v[3] = { .03f * dt, .08f, -.04f * dt };
        float norm = launch(v);
        CHECK(absolute(v[0] - .03f) < .0000001f && bits(v[1]) == bits(.08f) &&
              absolute(v[2] + .04f) < .0000001f);
        CHECK(absolute(norm - .09433981f) < .0000001f);
        check_empty();
        for (U phase = 0; phase < 32; phase++) {
            history_calls[0] = history_calls[1] = ripple_calls = 0;
            for (U j = 0; j < rate * 10; j++) {
                *(U *)0x1c3360 = phase + j;
                frame_histories();
            }
            CHECK(history_calls[0] == 600 && history_calls[1] == 600 &&
                  ripple_calls == 600);
        }
        /* Correct old-position crossing, including strict equality boundaries.
         */
        p = init(0.f, 1.31f, 0.f, .001f, -.04f, .002f);
        CHECK(step() == 1);
        CHECK(recycles == 1 && splashes == 1 && material_calls == 1);
        CHECK(bits(splash_position[1]) == bits(ground + .01f) &&
              bits(splash_amplitude) == bits(.2f));
        p = init(0.f, ground, 0.f, 0.f, -.04f, 0.f);
        CHECK(step() == 1);
        CHECK(!recycles && !splashes);
        p = init(0.f, ground - .001f, 0.f, 0.f, -.04f, 0.f);
        CHECK(step() == 1);
        CHECK(!recycles && !splashes);
        p = init(0.f, -1.f, 0.f, 0.f, 0.f, 0.f);
        CHECK(step() == 1);
        CHECK(!recycles);
        p = init(0.f, -1.01f, 0.f, 0.f, 0.f, 0.f);
        CHECK(step() == 1);
        CHECK(recycles == 1);
        /* Radial cap remains.15 native units while high-dt projection is
         * applied at the selected resolution; no claim of bit-exact nonlinear
         * phase. */
        scope(60);
        p = init(0.f, 100.f, 0.f, .12f, 0.f, .09f);
        for (U j = 0; j < 60; j++)
            CHECK(step() == 1);
        for (U j = 0; j < 3; j++) {
            expected[j] = p->p[j];
            expected[j + 3] = p->v[j];
        }
        scope(rate);
        p = init(0.f, 100.f, 0.f, .12f, 0.f, .09f);
        for (U j = 0; j < rate; j++) {
            CHECK(step() == 1);
            CHECK(test_length(p->v) <= .1500001f);
        }
        for (U j = 0; j < 3; j++) {
            CHECK(absolute(p->p[j] - expected[j]) < .005f);
            CHECK(absolute(p->v[j] - expected[j + 3]) < .0002f);
        }
        CHECK(!native_calls && !recycles);
        check_empty();
        p = init(0.f, 100.f, 0.f, 0.f, -.15f, 0.f);
        for (U j = 0; j < rate; j++)
            CHECK(step() == 1);
        CHECK(absolute(p->p[1] - 91.f) < .0005f);
        check_empty();
        /* Authored jitter can begin above the settled cap. Quantify the changed
         * high-resolution projection phase without calling it native-bit-exact.
         */
        static const float impulses[4][3] = { { .375f, 0.f, 0.f },
                                              { 0.f, .375f, 0.f },
                                              { 0.f, -.375f, 0.f },
                                              { .2165f, .2165f, .2165f } };
        for (U k = 0; k < 4; k++) {
            scope(60);
            p = init(0.f, 100.f, 0.f, impulses[k][0], impulses[k][1],
                     impulses[k][2]);
            for (U j = 0; j < 60; j++)
                CHECK(step() == 1);
            for (U j = 0; j < 3; j++) {
                expected[j] = p->p[j];
                expected[j + 3] = p->v[j];
            }
            scope(rate);
            p = init(0.f, 100.f, 0.f, impulses[k][0], impulses[k][1],
                     impulses[k][2]);
            for (U j = 0; j < rate; j++)
                CHECK(step() == 1);
            for (U j = 0; j < 3; j++) {
                CHECK(absolute(p->p[j] - expected[j]) < .14f);
                CHECK(absolute(p->v[j] - expected[j + 3]) < .0015f);
            }
            CHECK(!recycles);
            check_empty();
        }
        /* Genuine native/special/aux contexts delegate to the untouched
         * routine. */
        scope(60);
        init(0.f, 100.f, 0.f, 0.f, 0.f, 0.f);
        CHECK(step() == 1 && native_calls == 1);
        scope(rate);
        *(U *)0x2fd558 = 0x3e99999a;
        init(0.f, 100.f, 0.f, 0.f, 0.f, 0.f);
        CHECK(step() == 1 && native_calls == 1);
        scope(rate);
        *(B *)0x8688f8 = 1;
        init(0.f, 100.f, 0.f, 0.f, 0.f, 0.f);
        CHECK(step() == 1 && native_calls == 1);
        scope(rate);
        *(U *)0x1c3390 = 0;
        init(0.f, 100.f, 0.f, 0.f, 0.f, 0.f);
        CHECK(step() == 1 && native_calls == 1);
        /* Restore source callers while the high updater is suspended in its
         * original terrain callback. Its retained body must return after the
         * CALL once, and the next invocation must follow the restored native
         * CALL. */
        scope(rate);
        install_callers();
        init(0.f, 100.f, 0.f, .001f, .02f, 0.f);
        restore_on_height = 1;
        CHECK(step() == 1 && !restore_on_height && !native_calls);
        CHECK(step() == 1 && native_calls == 1);
        scope(rate);
        install_callers();
        history_calls[0] = history_calls[1] = ripple_calls = 0;
        *(U *)0x1c3360 = rate == 90 ? 1 : 0;
        restore_on_history = 1;
        frame_histories();
        CHECK(!restore_on_history && history_calls[0] == 1 &&
              history_calls[1] == 1 && ripple_calls == 1);
        install_callers();
    }
    private_history();
    output("PASS actual i386 Snow particle dt, launch units, native "
           "histories/ripple ages, cap, collision and fallback controls\n");
    return 0;
}
void _start(void)
{
    syscall3(1, probe(), 0, 0);
}
