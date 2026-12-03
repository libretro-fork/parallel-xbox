/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Native-unit stage 0x37 contact/splash particles. This source is compiled only when
 * regenerating the bounded guest helper; the core ships its audited bytes. */
typedef unsigned U;
typedef unsigned char B;
typedef struct Particle {
    float p[4], v[4];
    U index;
    unsigned short active, image;
} Particle;
_Static_assert(sizeof(Particle) == 40, "native particle layout");
static int high(void) __attribute__((noinline));
static int high(void)
{
    U rate = *(volatile B *)0x2fd55c, step = *(volatile U *)0x2fd558;
    U area = *(volatile B *)0x48e611;
    return *(volatile B *)0x480b70 == 1 && area < 2 &&
           *(volatile B *)(0x484d74 + area) == 0x37 &&
           *(volatile B *)0x8688f8 == 0 &&
           *(volatile U *)0x1c3390 == 0x1c0800 &&
           *(volatile U *)0x868804 == 0xf60f0 &&
           *(volatile U *)0x868850 == 0xdbf60 &&
           *(volatile U *)0x86503c == 256 &&
           ((rate == 90 && step == 0x3f2aaaab) ||
            (rate == 120 && step == 0x3f000000));
}
static float length(float *v)
{
    return ((float(__attribute__((thiscall)) *)(float *))0x1542d0)(v);
}
static void recycle(Particle *p)
{
    ((int (*)(Particle *, void *))0xdc8e0)(p, (void *)0x865c00);
}
int particle_step(void) __attribute__((used));
int particle_step(void)
{
    if (!high())
        return ((int (*)(void))0xdca40)();
    int last = *(volatile int *)0x868800;
    if (last < 0)
        return 1;
    if (last > 255)
        return ((int (*)(void))0xdca40)();
    Particle **pool = (Particle **)0x868400;
    for (int i = 0; i <= last; i++) {
        U a = (U)pool[i];
        if (a < 0x865c00 || a >= 0x868400 || (a - 0x865c00) % 40)
            return ((int (*)(void))0xdca40)();
    }
    const float dt = *(volatile float *)0x2fd558;
    const float g = *(volatile float *)0x207580;
    const float fraction = (1.0f - dt) * 0.5f;
    for (int i = 0; i <= last; i++) {
        Particle *p = pool[i];
        float next[3] = { p->v[0], p->v[1] - g * dt, p->v[2] };
        float norm = length(next);
        if (norm > .15f) {
            float scale = .15f / norm;
            for (U j = 0; j < 3; j++)
                next[j] *= scale;
        }
        float old_y = p->p[1];
        for (U j = 0; j < 3; j++)
            p->p[j] += p->v[j] * dt - (next[j] - p->v[j]) * fraction;
        if (p->p[1] < -1.0f)
            recycle(p);
        float ground = (*(float (**)(float, float))0x868804)(p->p[0], p->p[2]);
        if (ground > p->p[1] && old_y > ground) {
            float splash[3] = { p->p[0], ground + *(volatile float *)0x1ed798,
                                p->p[2] };
            int material = ((int (*)(float, float))0xd4410)(p->p[0], p->p[2]);
            if (*(volatile int *)0x865be8 && ((B(*)(int))0xd5440)(material))
                ((int (*)(float *, float))0xdbbe0)(splash, .2f);
            recycle(p);
        }
        for (U j = 0; j < 3; j++)
            p->v[j] = next[j];
    }
    return 1;
}
/* Naked wrappers preserve every original register/return boundary. */
void particle_launch(void) __attribute__((naked, used));
void particle_launch(void)
{
    __asm__ volatile(
        "pushfl\n pushal\n call high\n test %eax,%eax\n jz 1f\n"
        "mov 24(%esp),%ecx\n" /* PUSHAD saved ECX; PUSHFD remains below it. */
        "flds (%ecx)\n fdivs 0x2fd558\n fstps (%ecx)\n"
        "flds 8(%ecx)\n fdivs 0x2fd558\n fstps 8(%ecx)\n"
        "1: popal\n popfl\n push $0x1542d0\n ret\n");
}
void particle_history(void) __attribute__((naked, used));
void particle_history(void)
{
    __asm__ volatile(
        "pushfl\n pushal\n call high\n test %eax,%eax\n jz 2f\n"
        "movzbl 0x2fd55c,%ecx\n cmp $120,%ecx\n mov $2,%ecx\n je 1f\n mov "
        "$3,%ecx\n"
        "1: mov 0x1c3360,%eax\n xor %edx,%edx\n div %ecx\n cmp $2,%ecx\n"
        "je 3f\n test %edx,%edx\n jnz 2f\n jmp 4f\n"
        "3: test %edx,%edx\n jz 2f\n"
        "4: popal\n popfl\n mov $1,%eax\n ret\n"
        "2: popal\n popfl\n cmpl $0xf7680,(%esp)\n je 5f\n push $0xdcf90\n "
        "ret\n"
        "5: push $0xdbc80\n ret\n");
}
