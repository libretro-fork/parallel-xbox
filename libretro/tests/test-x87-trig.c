/*
 * The sine and cosine of FSIN and FCOS (target/i386/tcg/x87-trig.h): how far
 * off they are, that they are the same on every host, and that they keep to
 * what the direct core calls them for: they take the guest's MXCSR as it is
 * (but for a rounding mode) and raise nothing in it but inexact.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SSE2__
#include <xmmintrin.h>
#endif

#include "x87-trig.h"

#define RUNS 1000000
/* Of every result's bits, in order */
#define ALL_HOSTS UINT64_C(0x40e119ef6f0ee158)

static uint64_t rnd(void)
{
    static uint64_t s = UINT64_C(88172645463325252);

    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
}

static uint64_t bits(double d)
{
    uint64_t u;

    memcpy(&u, &d, sizeof(u));
    return u;
}

static double argument(unsigned int i)
{
    uint64_t r = rnd();
    double x;

    switch (i % 4) {
    case 0:             /* any size there is */
        x = ldexp(1 + (double)(r >> 12) * 0x1p-52, (int)(r % 83) - 64);
        break;
    case 1:             /* a multiple of a quarter turn, or beside one */
        x = (double)(r % 333772) * 1.5707963267948966;
        r >>= 40;
        memcpy(&x, &(uint64_t){ bits(x) + (x != 0 ? r & 3 : 0) }, 8);
        break;
    case 2:             /* beside a place where the quarter changes */
        x = ((double)(r % 1000) + 0.5) * 1.5707963267948966;
        memcpy(&x, &(uint64_t){ bits(x) + (r >> 40 & 7) - 4 }, 8);
        break;
    default:            /* a game's: floats of a few turns */
        x = (float)((double)(r >> 11) * 0x1p-53 * 40);
        break;
    }
    return rnd() & 1 ? -x : x;
}

#if defined(__linux__) && LDBL_MANT_DIG == 64
/* in units of the result's last place */
static double off(double a, long double t)
{
    int e;

    if (t == 0) {
        return a != 0;
    }
    frexpl(t, &e);
    return (double)fabsl(ldexpl((long double)a - t, 53 - e));
}
#endif

int main(void)
{
    const double limit = 1 << X87_TRIG_BITS;
    uint64_t hash = UINT64_C(0xCBF29CE484222325);
    double worst = 0;
    unsigned int i;

    for (i = 0; i < RUNS; i++) {
        double x = argument(i), s = x87_sin(x), c = x87_cos(x);

        if (fabs(x) > limit) {
            continue;
        }
        hash = (hash ^ bits(s)) * UINT64_C(0x100000001B3);
        hash = (hash ^ bits(c)) * UINT64_C(0x100000001B3);
        if (bits(x87_sin(-x)) != (bits(s) ^ UINT64_C(1) << 63) ||
            bits(x87_cos(-x)) != bits(c)) {
            printf("FAIL: %a and its negative\n", x);
            return 1;
        }
#if defined(__linux__) && LDBL_MANT_DIG == 64
        {
            double o = fmax(off(s, sinl(x)), off(c, cosl(x)));

            if (o > worst) {
                worst = o;
            }
            if (o > 0.85) {
                printf("FAIL: %a is %.3f units off\n", x, o);
                return 1;
            }
        }
#endif
#ifdef __SSE2__
        {
            /* flush to zero, denormals are zeros, and each flag */
            static const unsigned int modes[4] = { 0x1F80, 0x9F80, 0x1FC0,
                                                   0x9FC0 };
            unsigned int was = _mm_getcsr(), now;
            volatile double in = x, s2, c2;

            _mm_setcsr(modes[i & 3]);
            s2 = x87_sin(in);
            c2 = x87_cos(in);
            now = _mm_getcsr();
            _mm_setcsr(was);
            if (bits(s2) != bits(s) || bits(c2) != bits(c) ||
                (now & ~0x20u) != modes[i & 3]) {
                printf("FAIL: %a with MXCSR %04x: %04x after\n", x,
                       modes[i & 3], now);
                return 1;
            }
        }
#endif
    }
    if (bits(x87_sin(0.0)) || bits(x87_sin(-0.0)) != UINT64_C(1) << 63 ||
        x87_cos(0.0) != 1 || x87_cos(-0.0) != 1) {
        printf("FAIL: a zero\n");
        return 1;
    }
    /* a float game sees: none is another than the C library's */
    for (i = 0; i < 200000; i++) {
        double x = (float)((double)i * (1.0 / 4096));

        if ((float)x87_sin(x) != (float)sin(x) ||
            (float)x87_cos(x) != (float)cos(x)) {
            printf("FAIL: %a is another float\n", x);
            return 1;
        }
    }
    /* beyond the limit the C library's, without a step at it */
    if (fabs(x87_sin(limit) - sin(limit)) > 1e-15) {
        printf("FAIL: at the limit\n");
        return 1;
    }
    for (i = 0; i < 20000; i++) {
        double x = i ? ldexp(1 + (double)(rnd() >> 12) * 0x1p-52,
                             X87_TRIG_BITS + (int)(i % 44))
                     : nextafter(limit, 1e9);

        if (x87_sin(x) != sin(x) || x87_cos(x) != cos(x)) {
            printf("FAIL: %a is beyond the limit\n", x);
            return 1;
        }
    }
#ifdef __x86_64__
    if (hash != ALL_HOSTS) {
        printf("FAIL: not the results of other hosts: %016llx\n",
               (unsigned long long)hash);
        return 1;
    }
#endif
    printf("test-x87-trig: %u sines and cosines, %.3f units off at most\n",
           RUNS, worst);
    return 0;
}
