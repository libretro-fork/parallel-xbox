/*
 * The sine and cosine of FSIN, FCOS and FSINCOS.
 *
 * The C library's were used before: each platform's has its own last bit,
 * some save and change the floating-point control register (which waits for
 * every instruction under way), and MinGW's are the x87's, 100 cycles and
 * more. These are additions and multiplications of doubles alone. They
 * need rounding to nearest and raise nothing but inexact, whatever else
 * MXCSR says: every value on the way is a normal number or a zero.
 *
 * The method and the constants are fdlibm's (e_rem_pio2.c, k_sin.c,
 * k_cos.c), less than one unit in the last place off:
 *
 *   Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 *   Developed at SunPro, a Sun Microsystems, Inc. business.
 *   Permission to use, copy, modify, and distribute this
 *   software is freely granted, provided that this notice
 *   is preserved.
 */
#ifndef TARGET_I386_TCG_X87_TRIG_H
#define TARGET_I386_TCG_X87_TRIG_H

#include <math.h>
#include <stdint.h>
#include <string.h>

/* |x| is 2 to this at most. Beyond it the C library is asked, and the
 * direct core asks the helper (xd-translate.c e_fp_light). */
#define X87_TRIG_BITS 19

static inline int x87_trig_exponent(double x)
{
    uint64_t u;

    memcpy(&u, &x, sizeof(u));
    return (int)(u >> 52 & 0x7FF) - 1023;
}

static inline double x87_trig_sin_part(double x, double y)
{
    const double z = x * x, w = z * z, v = z * x;
    const double r = 8.33333333332248946124e-03 +
                     z * (-1.98412698298579493134e-04 +
                          z * 2.75573137070700676789e-06) +
                     z * w * (-2.50507602534068634195e-08 +
                              z * 1.58969099521155010221e-10);

    return x - ((z * (0.5 * y - v * r) - y) - v * -1.66666666666666324348e-01);
}

static inline double x87_trig_cos_part(double x, double y)
{
    const double z = x * x, w = z * z;
    const double r = z * (4.16666666666666019037e-02 +
                          z * (-1.38888888888741095749e-03 +
                               z * 2.48015872894767294178e-05)) +
                     w * w * (-2.75573143513906633035e-07 +
                              z * (2.08757232129817482790e-09 +
                                   z * -1.13596475577881948265e-11));
    const double hz = 0.5 * z, one = 1.0 - hz;

    return one + (((1.0 - one) - hz) + (z * r - x * y));
}

/* The sine of x and quarter turns more */
static inline double x87_trig(double x, unsigned int quarters)
{
    double n = 0, r = x, tail = 0;

    if (fabs(x) > 7.85398163397448278999e-01) {
        /* x less n quarter turns, and what the result has no room for */
        const double n0 = x * 6.36619772367581382433e-01;
        const int64_t i = (int64_t)(n0 + (n0 < 0 ? -0.5 : 0.5));
        double t, w;

        n = (double)i;
        quarters += (unsigned int)i;
        t = x - n * 1.57079632673412561417e+00;
        w = n * 6.07710050650619224932e-11;
        r = t - w;
        if (x87_trig_exponent(x) - x87_trig_exponent(r) > 16) {
            /* near a quarter turn: more bits of it */
            double u = t;

            w = n * 6.07710050630396597660e-11;
            t = u - w;
            w = n * 2.02226624879595063154e-21 - ((u - t) - w);
            r = t - w;
            if (x87_trig_exponent(x) - x87_trig_exponent(r) > 49) {
                u = t;
                w = n * 2.02226624871116645580e-21;
                t = u - w;
                w = n * 8.47842766036889956997e-32 - ((u - t) - w);
                r = t - w;
            }
        }
        tail = (t - r) - w;
    }
    r = quarters & 1 ? x87_trig_cos_part(r, tail) : x87_trig_sin_part(r, tail);
    return quarters & 2 ? -r : r;
}

static inline double x87_sin(double x)
{
    return fabs(x) <= (double)(1 << X87_TRIG_BITS) ? x87_trig(x, 0) : sin(x);
}

static inline double x87_cos(double x)
{
    return fabs(x) <= (double)(1 << X87_TRIG_BITS) ? x87_trig(x, 1) : cos(x);
}

#endif
