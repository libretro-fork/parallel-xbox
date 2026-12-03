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


static float p[13], ref[13];
static float force[3] = { .0007f, .0003f, .0001f };
static float out[3];
__attribute__((naked, noinline)) static void invoke(void)
{
    __asm__ volatile(
        "pushl %ebp;movl %esp,%ebp;subl $32,%esp;pushl %esi;movl $p,%esi;"
        "flds p+16;call X;fstps p+16;"
        "flds p+20;call Y;fstps p+20;"
        "flds p+24;call Z;fstps p+24;"
        "popl %esi;leave;ret");
}
static void reference(U fps, U phase, U birth)
{
    if (fps == 90)
        phase %= 3;
    for (U a = 0; a < 3; a++) {
        U native = fps == 60, y = a == 1,
          bridge = fps == 90 && phase == 1 && !birth;
        U kick = native || birth ||
                 (fps == 120 ? (phase % 2 == y) :
                               (phase == 1 || phase == (y ? 2 : 0)));
        if (bridge) {
            float half = .5f;
            float *pos = &ref[a], *f = &force[a], *dt = (float *)0x2fd558;
            if (y)
                __asm__ volatile("flds %1;fmuls %2;fmuls %3;fsubrs %0;fstps %0"
                                 : "+m"(*pos)
                                 : "m"(*f), "m"(*dt), "m"(half)
                                 : "st");
            else
                __asm__ volatile("flds %1;fmuls %2;fmuls %3;fadds %0;fstps %0"
                                 : "+m"(*pos)
                                 : "m"(*f), "m"(*dt), "m"(half)
                                 : "st");
        }
        if (kick)
            __asm__ volatile("flds %0;fsubs %1;fstps %0"
                             : "+m"(ref[4 + a])
                             : "m"(force[a])
                             : "st");
    }
}
static int probe(void)
{
    U args[6] = { 0x10000, 0x1000000, 7, 0x32, (U)-1, 0 };
    CHECK((U)syscall3(90, (int)args, 0, 0) == 0x10000);
    INSTALL
    *(U *)0x207a14 = bits(force[0]);
    *(U *)0x207724 = bits(force[1]);
    *(U *)0x1ed798 = bits(force[2]);
    *(U *)0x1ed480 = bits(.5f);
    *(U *)0x1c3390 = 0x1c0800;
    *(B *)0x48e611 = 0;
    *(B *)0x484d74 = 0x44;
    U count = 0;
    for (U fps = 60; fps <= 120; fps += 30)
        for (U phase = 0; phase < 12; phase++)
            for (U birth = 0; birth < 2; birth++)
                for (U seed = 0; seed < 100; seed++) {
                    *(B *)0x2fd55c = fps;
                    *(U *)0x2fd558 = bits(60.f / fps);
                    *(U *)0x1c3360 = phase;
                    for (U i = 0; i < 13; i++)
                        p[i] = ref[i] = (float)(seed + i) * .001f;
                    p[4] = ref[4] = birth ? 0.f : .003f;
                    p[12] = ref[12] = birth ? 0.f : 1.f;
                    reference(fps, phase, birth);
                    invoke();
                    for (U i = 0; i < 13; i++)
                        if (bits(p[i]) != bits(ref[i])) {
                            number(fps);
                            number(phase);
                            number(birth);
                            number(i);
                            number(bits(p[i]));
                            number(bits(ref[i]));
                            fail(__LINE__);
                        }
                    count++;
                }
    output("actual scattered force/bridge/birth cases ");
    number(count);
    return 0;
}
void _start(void)
{
    syscall3(1, probe(), 0, 0);
}
