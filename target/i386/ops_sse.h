/*
 *  MMX/3DNow!/SSE/SSE2/SSE3/SSSE3/SSE4/PNI support
 *
 *  Copyright (c) 2005 Fabrice Bellard
 *  Copyright (c) 2008 Intel Corporation  <andrew.zaborowski@intel.com>
 *  Copyright (c) 2026 Réda Chérif-Touil
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */


/* Native float conversions use these vector types independently of crypto. */
#if defined(__i386__) || defined(__x86_64__)
#include <emmintrin.h>
#endif

#if SHIFT == 0
#define Reg MMXReg
#define XMM_ONLY(...)
#define B(n) MMX_B(n)
#define W(n) MMX_W(n)
#define L(n) MMX_L(n)
#define Q(n) MMX_Q(n)
#define SUFFIX _mmx
#else
#define Reg ZMMReg
#define XMM_ONLY(...) __VA_ARGS__
#define B(n) ZMM_B(n)
#define W(n) ZMM_W(n)
#define L(n) ZMM_L(n)
#define Q(n) ZMM_Q(n)
#define SUFFIX _xmm
#endif

#define LANE_WIDTH (SHIFT ? 16 : 8)
#define PACK_WIDTH (LANE_WIDTH / 2)

#if SHIFT == 0
#define FPSRL(x, c) ((x) >> shift)
#define FPSRAW(x, c) ((int16_t)(x) >> shift)
#define FPSRAL(x, c) ((int32_t)(x) >> shift)
#define FPSLL(x, c) ((x) << shift)
#endif

void glue(helper_psrlw, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 15) {
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = 0;
        }
    } else {
        shift = c->B(0);
        for (int i = 0; i < 4 << SHIFT; i++) {
            d->W(i) = FPSRL(s->W(i), shift);
        }
    }
}

void glue(helper_psllw, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 15) {
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = 0;
        }
    } else {
        shift = c->B(0);
        for (int i = 0; i < 4 << SHIFT; i++) {
            d->W(i) = FPSLL(s->W(i), shift);
        }
    }
}

void glue(helper_psraw, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 15) {
        shift = 15;
    } else {
        shift = c->B(0);
    }
    for (int i = 0; i < 4 << SHIFT; i++) {
        d->W(i) = FPSRAW(s->W(i), shift);
    }
}

void glue(helper_psrld, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 31) {
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = 0;
        }
    } else {
        shift = c->B(0);
        for (int i = 0; i < 2 << SHIFT; i++) {
            d->L(i) = FPSRL(s->L(i), shift);
        }
    }
}

void glue(helper_pslld, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 31) {
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = 0;
        }
    } else {
        shift = c->B(0);
        for (int i = 0; i < 2 << SHIFT; i++) {
            d->L(i) = FPSLL(s->L(i), shift);
        }
    }
}

void glue(helper_psrad, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 31) {
        shift = 31;
    } else {
        shift = c->B(0);
    }
    for (int i = 0; i < 2 << SHIFT; i++) {
        d->L(i) = FPSRAL(s->L(i), shift);
    }
}

void glue(helper_psrlq, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 63) {
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = 0;
        }
    } else {
        shift = c->B(0);
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = FPSRL(s->Q(i), shift);
        }
    }
}

void glue(helper_psllq, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift;
    if (c->Q(0) > 63) {
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = 0;
        }
    } else {
        shift = c->B(0);
        for (int i = 0; i < 1 << SHIFT; i++) {
            d->Q(i) = FPSLL(s->Q(i), shift);
        }
    }
}

#if SHIFT >= 1
void glue(helper_psrldq, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift, i, j;

    shift = c->L(0);
    if (shift > 16) {
        shift = 16;
    }
    for (j = 0; j < 8 << SHIFT; j += LANE_WIDTH) {
        for (i = 0; i < 16 - shift; i++) {
            d->B(j + i) = s->B(j + i + shift);
        }
        for (i = 16 - shift; i < 16; i++) {
            d->B(j + i) = 0;
        }
    }
}

void glue(helper_pslldq, SUFFIX)(CPUX86State *env, Reg *d, Reg *s, Reg *c)
{
    int shift, i, j;

    shift = c->L(0);
    if (shift > 16) {
        shift = 16;
    }
    for (j = 0; j < 8 << SHIFT; j += LANE_WIDTH) {
        for (i = 15; i >= shift; i--) {
            d->B(j + i) = s->B(j + i - shift);
        }
        for (i = 0; i < shift; i++) {
            d->B(j + i) = 0;
        }
    }
}
#endif

#define SSE_HELPER_1(name, elem, num, F)                        \
    void glue(name, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)   \
    {                                                           \
        int n = num;                                            \
        for (int i = 0; i < n; i++) {                           \
            d->elem(i) = F(s->elem(i));                         \
        }                                                       \
    }

#define SSE_HELPER_2(name, elem, num, F)                        \
    void glue(name, SUFFIX)(CPUX86State *env, Reg *d, Reg *v, Reg *s)   \
    {                                                           \
        int n = num;                                            \
        for (int i = 0; i < n; i++) {                           \
            d->elem(i) = F(v->elem(i), s->elem(i));             \
        }                                                       \
    }

#define SSE_HELPER_B(name, F)                                   \
    SSE_HELPER_2(name, B, 8 << SHIFT, F)

#define SSE_HELPER_W(name, F)                                   \
    SSE_HELPER_2(name, W, 4 << SHIFT, F)

#define SSE_HELPER_L(name, F)                                   \
    SSE_HELPER_2(name, L, 2 << SHIFT, F)

#define SSE_HELPER_Q(name, F)                                   \
    SSE_HELPER_2(name, Q, 1 << SHIFT, F)

#if SHIFT == 0
static inline int satub(int x)
{
    if (x < 0) {
        return 0;
    } else if (x > 255) {
        return 255;
    } else {
        return x;
    }
}

static inline int satuw(int x)
{
    if (x < 0) {
        return 0;
    } else if (x > 65535) {
        return 65535;
    } else {
        return x;
    }
}

static inline int satsb(int x)
{
    if (x < -128) {
        return -128;
    } else if (x > 127) {
        return 127;
    } else {
        return x;
    }
}

static inline int satsw(int x)
{
    if (x < -32768) {
        return -32768;
    } else if (x > 32767) {
        return 32767;
    } else {
        return x;
    }
}

#define FADD(a, b) ((a) + (b))
#define FADDUB(a, b) satub((a) + (b))
#define FADDUW(a, b) satuw((a) + (b))
#define FADDSB(a, b) satsb((int8_t)(a) + (int8_t)(b))
#define FADDSW(a, b) satsw((int16_t)(a) + (int16_t)(b))

#define FSUB(a, b) ((a) - (b))
#define FSUBUB(a, b) satub((a) - (b))
#define FSUBUW(a, b) satuw((a) - (b))
#define FSUBSB(a, b) satsb((int8_t)(a) - (int8_t)(b))
#define FSUBSW(a, b) satsw((int16_t)(a) - (int16_t)(b))
#define FMINUB(a, b) ((a) < (b)) ? (a) : (b)
#define FMINSW(a, b) ((int16_t)(a) < (int16_t)(b)) ? (a) : (b)
#define FMAXUB(a, b) ((a) > (b)) ? (a) : (b)
#define FMAXSW(a, b) ((int16_t)(a) > (int16_t)(b)) ? (a) : (b)

#define FMULHUW(a, b) ((a) * (b) >> 16)
#define FMULHW(a, b) ((int16_t)(a) * (int16_t)(b) >> 16)

#define FAVG(a, b) (((a) + (b) + 1) >> 1)
#endif

SSE_HELPER_W(helper_pmulhuw, FMULHUW)
SSE_HELPER_W(helper_pmulhw, FMULHW)

SSE_HELPER_B(helper_pavgb, FAVG)
SSE_HELPER_W(helper_pavgw, FAVG)

void glue(helper_pmuludq, SUFFIX)(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;

    for (i = 0; i < (1 << SHIFT); i++) {
        d->Q(i) = (uint64_t)s->L(i * 2) * (uint64_t)v->L(i * 2);
    }
}

void glue(helper_pmaddwd, SUFFIX)(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;

    for (i = 0; i < (2 << SHIFT); i++) {
        d->L(i) = (int16_t)s->W(2 * i) * (int16_t)v->W(2 * i) +
            (int16_t)s->W(2 * i + 1) * (int16_t)v->W(2 * i + 1);
    }
}

#if SHIFT == 0
static inline int abs1(int a)
{
    if (a < 0) {
        return -a;
    } else {
        return a;
    }
}
#endif
void glue(helper_psadbw, SUFFIX)(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;

    for (i = 0; i < (1 << SHIFT); i++) {
        unsigned int val = 0;
        val += abs1(v->B(8 * i + 0) - s->B(8 * i + 0));
        val += abs1(v->B(8 * i + 1) - s->B(8 * i + 1));
        val += abs1(v->B(8 * i + 2) - s->B(8 * i + 2));
        val += abs1(v->B(8 * i + 3) - s->B(8 * i + 3));
        val += abs1(v->B(8 * i + 4) - s->B(8 * i + 4));
        val += abs1(v->B(8 * i + 5) - s->B(8 * i + 5));
        val += abs1(v->B(8 * i + 6) - s->B(8 * i + 6));
        val += abs1(v->B(8 * i + 7) - s->B(8 * i + 7));
        d->Q(i) = val;
    }
}

void glue(helper_maskmov, SUFFIX)(CPUX86State *env, Reg *d, Reg *s,
                                  target_ulong a0)
{
    int i;

    for (i = 0; i < (8 << SHIFT); i++) {
        if (s->B(i) & 0x80) {
            cpu_stb_data_ra(env, a0 + i, d->B(i), GETPC());
        }
    }
}

#define SHUFFLE4(F, a, b, offset) do {      \
    r0 = a->F((order & 3) + offset);        \
    r1 = a->F(((order >> 2) & 3) + offset); \
    r2 = b->F(((order >> 4) & 3) + offset); \
    r3 = b->F(((order >> 6) & 3) + offset); \
    d->F(offset) = r0;                      \
    d->F(offset + 1) = r1;                  \
    d->F(offset + 2) = r2;                  \
    d->F(offset + 3) = r3;                  \
    } while (0)

#if SHIFT == 0
void glue(helper_pshufw, SUFFIX)(Reg *d, Reg *s, int order)
{
    uint16_t r0, r1, r2, r3;

    SHUFFLE4(W, s, s, 0);
}
#else
void glue(helper_shufps, SUFFIX)(Reg *d, Reg *v, Reg *s, int order)
{
    uint32_t r0, r1, r2, r3;
    int i;

    for (i = 0; i < 2 << SHIFT; i += 4) {
        SHUFFLE4(L, v, s, i);
    }
}

void glue(helper_shufpd, SUFFIX)(Reg *d, Reg *v, Reg *s, int order)
{
    uint64_t r0, r1;
    int i;

    for (i = 0; i < 1 << SHIFT; i += 2) {
        r0 = v->Q(((order & 1) & 1) + i);
        r1 = s->Q(((order >> 1) & 1) + i);
        d->Q(i) = r0;
        d->Q(i + 1) = r1;
        order >>= 2;
    }
}

void glue(helper_pshufd, SUFFIX)(Reg *d, Reg *s, int order)
{
    uint32_t r0, r1, r2, r3;
    int i;

    for (i = 0; i < 2 << SHIFT; i += 4) {
        SHUFFLE4(L, s, s, i);
    }
}

void glue(helper_pshuflw, SUFFIX)(Reg *d, Reg *s, int order)
{
    uint16_t r0, r1, r2, r3;
    int i, j;

    for (i = 0, j = 1; j < 1 << SHIFT; i += 8, j += 2) {
        SHUFFLE4(W, s, s, i);
        d->Q(j) = s->Q(j);
    }
}

void glue(helper_pshufhw, SUFFIX)(Reg *d, Reg *s, int order)
{
    uint16_t r0, r1, r2, r3;
    int i, j;

    for (i = 4, j = 0; j < 1 << SHIFT; i += 8, j += 2) {
        d->Q(j) = s->Q(j);
        SHUFFLE4(W, s, s, i);
    }
}
#endif

#if SHIFT >= 1
/* FPU ops */
/* XXX: not accurate */

#if defined(__x86_64__)
#define XEMU_SSE_DIRECTED_ENTRY(size,name) do {                          \
    if (xemu_sse_directed_mode(&env->sse_status)) {                      \
        XEMU_SSE_DIRECTED_SUFFIX(                                      \
            xemu_sse_directed_##name##size,SUFFIX)(env,d,v,s);          \
        return;                                                        \
    }                                                                  \
} while (0)
#else
#define XEMU_SSE_DIRECTED_ENTRY(size,name)
#endif
#define XEMU_SSE_DIRECTED_ENTRY_add(size) XEMU_SSE_DIRECTED_ENTRY(size,add)
#define XEMU_SSE_DIRECTED_ENTRY_sub(size) XEMU_SSE_DIRECTED_ENTRY(size,sub)
#define XEMU_SSE_DIRECTED_ENTRY_mul(size) XEMU_SSE_DIRECTED_ENTRY(size,mul)
#define XEMU_SSE_DIRECTED_ENTRY_div(size)
#define XEMU_SSE_DIRECTED_ENTRY_min(size)
#define XEMU_SSE_DIRECTED_ENTRY_max(size)

#define SSE_HELPER_P(name, F, INIT)                                     \
    void glue(helper_ ## name ## ps, SUFFIX)(CPUX86State *env,          \
            Reg *d, Reg *v, Reg *s)                                     \
    {                                                                   \
        glue(XEMU_SSE_DIRECTED_ENTRY_,name)(32);                          \
        INIT                                                            \
        int i;                                                          \
        glue(XEMU_SSE_PACKED32_, name)                                   \
        for (i = 0; i < 2 << SHIFT; i++) {                              \
            d->ZMM_S(i) = F(32, v->ZMM_S(i), s->ZMM_S(i));              \
        }                                                               \
    }                                                                   \
                                                                        \
    void glue(helper_ ## name ## pd, SUFFIX)(CPUX86State *env,          \
            Reg *d, Reg *v, Reg *s)                                     \
    {                                                                   \
        glue(XEMU_SSE_DIRECTED_ENTRY_,name)(64);                          \
        INIT                                                            \
        int i;                                                          \
        glue(XEMU_SSE_PACKED64_, name)                                   \
        for (i = 0; i < 1 << SHIFT; i++) {                              \
            d->ZMM_D(i) = F(64, v->ZMM_D(i), s->ZMM_D(i));              \
        }                                                               \
    }

#if SHIFT == 1

#define SSE_HELPER_S(name, F, INIT)                                     \
    SSE_HELPER_P(name, F, INIT)                                         \
                                                                        \
    void helper_ ## name ## ss(CPUX86State *env, Reg *d, Reg *v, Reg *s)\
    {                                                                   \
        INIT                                                            \
        int i;                                                          \
        d->ZMM_S(0) = glue(F, _SCALAR)(32, v->ZMM_S(0), s->ZMM_S(0));          \
        /* CPU boost: non-VEX encodings have d == v, a self-move. */    \
        if (!xemu_cpu_boost || d != v) {                                \
            for (i = 1; i < 2 << SHIFT; i++) {                          \
                d->ZMM_L(i) = v->ZMM_L(i);                              \
            }                                                           \
        }                                                               \
    }                                                                   \
                                                                        \
    void helper_ ## name ## sd(CPUX86State *env, Reg *d, Reg *v, Reg *s)\
    {                                                                   \
        INIT                                                            \
        int i;                                                          \
        d->ZMM_D(0) = glue(F, _SCALAR)(64, v->ZMM_D(0), s->ZMM_D(0));          \
        if (!xemu_cpu_boost || d != v) {                                \
            for (i = 1; i < 1 << SHIFT; i++) {                          \
                d->ZMM_Q(i) = v->ZMM_Q(i);                              \
            }                                                           \
        }                                                               \
    }

#else

#define SSE_HELPER_S(name, F, INIT) SSE_HELPER_P(name, F, INIT)

#endif

#if defined(__x86_64__)
/*
 * CPU Boost's native round-to-nearest arithmetic, with flushing disabled.
 * This path does not record guest exception flags, so stmxcsr and fxsave
 * show only those raised by the software paths. The compiler may also
 * commute add/mul operands, changing which NaN wins when both are NaNs.
 * Directed rounding uses the separate scoped native path where safe.
 */
#include "target/i386/tcg/sse-directed.h"

/* Match the public helper ABI so a directed-rounding miss can tail-call
 * without adding five-argument call spills to ordinary packed arithmetic. */
#define XEMU_SSE_DIRECTED_SUFFIX_(name,suffix) name##suffix
#define XEMU_SSE_DIRECTED_SUFFIX(name,suffix) \
    XEMU_SSE_DIRECTED_SUFFIX_(name,suffix)
#define XEMU_SSE_DIRECTED_WRAPPERS(name)                                 \
static __attribute__((noinline)) void                                   \
glue(xemu_sse_directed_##name##32,SUFFIX)(                               \
    CPUX86State *env, Reg *d, Reg *v, Reg *s)                            \
{                                                                      \
    xemu_sse_directed_##name##32_vector(                                \
        &d->ZMM_S(0),&v->ZMM_S(0),&s->ZMM_S(0),&env->sse_status,        \
        2u<<SHIFT);                                                    \
}                                                                      \
static __attribute__((noinline)) void                                   \
glue(xemu_sse_directed_##name##64,SUFFIX)(                               \
    CPUX86State *env, Reg *d, Reg *v, Reg *s)                            \
{                                                                      \
    xemu_sse_directed_##name##64_vector(                                \
        &d->ZMM_D(0),&v->ZMM_D(0),&s->ZMM_D(0),&env->sse_status,        \
        1u<<SHIFT);                                                    \
}
XEMU_SSE_DIRECTED_WRAPPERS(add)
XEMU_SSE_DIRECTED_WRAPPERS(sub)
XEMU_SSE_DIRECTED_WRAPPERS(mul)
#undef XEMU_SSE_DIRECTED_WRAPPERS

#define XEMU_HOST_F32 float
#define XEMU_HOST_F64 double

/* This header is included once per vector width; define the helper once. */
#ifndef XEMU_SSE_NATIVE_DECLARED
#define XEMU_SSE_NATIVE_DECLARED

typedef float XemuSseF32 __attribute__((vector_size(16)));
typedef double XemuSseF64 __attribute__((vector_size(16)));

static inline bool sse_native_ok(CPUX86State *env)
{
    const float_status *s = &env->sse_status;
    if (!xemu_cpu_boost) {
        return false;
    }
    /* Read the independent mode fields together instead of branching on
     * each one in the common native path. Preserve the same eligibility. */
    unsigned unsupported = ((unsigned)s->float_rounding_mode ^ float_round_nearest_even) |
                           s->flush_to_zero | s->flush_inputs_to_zero;
    if (unsupported) {
        return false;
    }
    /* The host must round to nearest without flushing, MXCSR 0x1f80. The
     * hard x87 path loads the guest's x87 rounding into the host MXCSR
     * (gen_flcr, which notes it here) and leaves it until its next load:
     * the software path runs meanwhile. */
    uint32_t mxcsr = env->xemu_host_mxcsr;
    if (likely(mxcsr == 0x1f80)) {
        return true;
    }
    if (mxcsr == 0) {
        /* First native operation on this vCPU, or after a reset. */
        if ((__builtin_ia32_stmxcsr() & ~0x3fu) != 0x1f80) {
            __builtin_ia32_ldmxcsr(0x1f80);
        }
        env->xemu_host_mxcsr = 0x1f80;
        return true;
    }
    return false;
}
#endif

/* Rounding, flushing, CPU Boost and the tracked host mode cannot change
 * between lanes. Decide once per helper; software lanes still update their
 * exception flags in their original order. */
#define XEMU_SSE_NATIVE_INIT bool xemu_sse_native = sse_native_ok(env);

/* Keep each native 16-byte group in host SIMD registers. memcpy provides
 * unaligned, alias-safe accesses and folds to SIMD moves. */
#define XEMU_SSE_PACKED(size, view, op)                                   \
    if (likely(xemu_sse_native)) {                                       \
        for (unsigned lane = 0; lane < ((size == 32 ? 2u : 1u) << SHIFT);  \
             lane += 128 / size) {                                      \
            XemuSseF##size a, b, result;                                 \
            memcpy(&a, &v->view(lane), 16);                               \
            memcpy(&b, &s->view(lane), 16);                               \
            result = a op b;                                            \
            memcpy(&d->view(lane), &result, 16);                          \
        }                                                               \
        return;                                                         \
    }
#define XEMU_SSE_PACKED32_add XEMU_SSE_PACKED(32, ZMM_S, +)
#define XEMU_SSE_PACKED32_sub XEMU_SSE_PACKED(32, ZMM_S, -)
#define XEMU_SSE_PACKED32_mul XEMU_SSE_PACKED(32, ZMM_S, *)
#define XEMU_SSE_PACKED64_add XEMU_SSE_PACKED(64, ZMM_D, +)
#define XEMU_SSE_PACKED64_sub XEMU_SSE_PACKED(64, ZMM_D, -)
#define XEMU_SSE_PACKED64_mul XEMU_SSE_PACKED(64, ZMM_D, *)


#define XEMU_SSE_OP(size, a, b, op, softfn)                              \
    ({                                                                   \
        float ## size _r;                                                \
        if (likely(xemu_sse_native)) {                                  \
            union { float ## size s; XEMU_HOST_F ## size h; }            \
                _ua = { .s = (a) }, _ub = { .s = (b) }, _ur;             \
            _ur.h = _ua.h op _ub.h;                                      \
            _r = _ur.s;                                                  \
        } else {                                                         \
            _r = softfn((a), (b), &env->sse_status);                     \
        }                                                                \
        _r;                                                              \
    })

#define XEMU_SSE_SCALAR_OP(size, a, b, name, op, softfn)                  \
    ({                                                                   \
        float##size result;                                             \
        if (!xemu_sse_native &&                                          \
            xemu_sse_directed_mode(&env->sse_status)) {                   \
            result=xemu_sse_directed_##name##size(                       \
                (a),(b),&env->sse_status);                               \
        } else {                                                        \
            result=XEMU_SSE_OP(size,a,b,op,softfn);                      \
        }                                                               \
        result;                                                         \
    })

#define FPU_ADD(size, a, b) XEMU_SSE_OP(size, a, b, +, float ## size ## _add)
#define FPU_SUB(size, a, b) XEMU_SSE_OP(size, a, b, -, float ## size ## _sub)
#define FPU_MUL(size, a, b) XEMU_SSE_OP(size, a, b, *, float ## size ## _mul)
#define FPU_ADD_SCALAR(size,a,b) \
    XEMU_SSE_SCALAR_OP(size,a,b,add,+,float##size##_add)
#define FPU_SUB_SCALAR(size,a,b) \
    XEMU_SSE_SCALAR_OP(size,a,b,sub,-,float##size##_sub)
#define FPU_MUL_SCALAR(size,a,b) \
    XEMU_SSE_SCALAR_OP(size,a,b,mul,*,float##size##_mul)
#else
#define XEMU_SSE_NATIVE_INIT
#define FPU_ADD(size, a, b) float ## size ## _add(a, b, &env->sse_status)
#define FPU_SUB(size, a, b) float ## size ## _sub(a, b, &env->sse_status)
#define FPU_MUL(size, a, b) float ## size ## _mul(a, b, &env->sse_status)
#endif
#define XEMU_SSE_PACKED32_div
#define XEMU_SSE_PACKED32_min
#define XEMU_SSE_PACKED32_max
#define XEMU_SSE_PACKED64_div
#define XEMU_SSE_PACKED64_min
#define XEMU_SSE_PACKED64_max
#if !defined(__x86_64__)
#define XEMU_SSE_PACKED32_add
#define XEMU_SSE_PACKED32_sub
#define XEMU_SSE_PACKED32_mul
#define XEMU_SSE_PACKED64_add
#define XEMU_SSE_PACKED64_sub
#define XEMU_SSE_PACKED64_mul
#endif
#if !defined(__x86_64__)
#define FPU_ADD_SCALAR FPU_ADD
#define FPU_SUB_SCALAR FPU_SUB
#define FPU_MUL_SCALAR FPU_MUL
#endif
#define FPU_DIV_SCALAR FPU_DIV
#define FPU_MIN_SCALAR FPU_MIN
#define FPU_MAX_SCALAR FPU_MAX
#define FPU_DIV(size, a, b) float ## size ## _div(a, b, &env->sse_status)

/* Note that the choice of comparison op here is important to get the
 * special cases right: for min and max Intel specifies that (-0,0),
 * (NaN, anything) and (anything, NaN) return the second argument.
 */
#define FPU_MIN(size, a, b)                                     \
    (float ## size ## _lt(a, b, &env->sse_status) ? (a) : (b))
#define FPU_MAX(size, a, b)                                     \
    (float ## size ## _lt(b, a, &env->sse_status) ? (a) : (b))

SSE_HELPER_S(add, FPU_ADD, XEMU_SSE_NATIVE_INIT)
SSE_HELPER_S(sub, FPU_SUB, XEMU_SSE_NATIVE_INIT)
SSE_HELPER_S(mul, FPU_MUL, XEMU_SSE_NATIVE_INIT)
SSE_HELPER_S(div, FPU_DIV, )
SSE_HELPER_S(min, FPU_MIN, )
SSE_HELPER_S(max, FPU_MAX, )

#include "target/i386/tcg/sse-native.h"
#include "target/i386/tcg/sse-reciprocal.h"

void glue(helper_sqrtps, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)
{
    int i;
    for (i = 0; i < 2 << SHIFT; i += 4) {
#if defined(__x86_64__)
        if (xemu_sse_sqrt32_group(&d->ZMM_S(i), &s->ZMM_S(i),
                                  &env->sse_status)) {
            continue;
        }
#endif
        for (unsigned lane = i; lane < i + 4; lane++) {
            d->ZMM_S(lane) = xemu_sse_sqrt32(s->ZMM_S(lane),
                                            &env->sse_status);
        }
    }
}

void glue(helper_sqrtpd, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)
{
    int i;
    for (i = 0; i < 1 << SHIFT; i += 2) {
#if defined(__x86_64__)
        if (xemu_sse_sqrt64_group(&d->ZMM_D(i), &s->ZMM_D(i),
                                  &env->sse_status)) {
            continue;
        }
#endif
        for (unsigned lane = i; lane < i + 2; lane++) {
            d->ZMM_D(lane) = xemu_sse_sqrt64(s->ZMM_D(lane),
                                            &env->sse_status);
        }
    }
}

#if SHIFT == 1
void helper_sqrtss(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;
    d->ZMM_S(0) = xemu_sse_sqrt32(s->ZMM_S(0), &env->sse_status);
    for (i = 1; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = v->ZMM_L(i);
    }
}

void helper_sqrtsd(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;
    d->ZMM_D(0) = xemu_sse_sqrt64(s->ZMM_D(0), &env->sse_status);
    for (i = 1; i < 1 << SHIFT; i++) {
        d->ZMM_Q(i) = v->ZMM_Q(i);
    }
}
#endif

/* float to float conversions */
void glue(helper_cvtps2pd, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)
{
    int i;
    for (i = 1 << SHIFT; --i >= 0; ) {
        d->ZMM_D(i) = float32_to_float64(s->ZMM_S(i), &env->sse_status);
    }
}

void glue(helper_cvtpd2ps, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)
{
    int i;
    for (i = 0; i < 1 << SHIFT; i++) {
         d->ZMM_S(i) = float64_to_float32(s->ZMM_D(i), &env->sse_status);
    }
    for (i >>= 1; i < 1 << SHIFT; i++) {
         d->Q(i) = 0;
    }
}

#if SHIFT == 1
void helper_cvtss2sd(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;
    d->ZMM_D(0) = float32_to_float64(s->ZMM_S(0), &env->sse_status);
    for (i = 1; i < 1 << SHIFT; i++) {
        d->ZMM_Q(i) = v->ZMM_Q(i);
    }
}

void helper_cvtsd2ss(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    int i;
    d->ZMM_S(0) = float64_to_float32(s->ZMM_D(0), &env->sse_status);
    for (i = 1; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = v->ZMM_L(i);
    }
}
#endif

/* integer to float */
void glue(helper_cvtdq2ps, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)
{
    int i;
    for (i = 0; i < 2 << SHIFT; i++) {
        d->ZMM_S(i) = int32_to_float32(s->ZMM_L(i), &env->sse_status);
    }
}

void glue(helper_cvtdq2pd, SUFFIX)(CPUX86State *env, Reg *d, Reg *s)
{
    int i;
    for (i = 1 << SHIFT; --i >= 0; ) {
        int32_t l = s->ZMM_L(i);
        d->ZMM_D(i) = int32_to_float64(l, &env->sse_status);
    }
}

#if SHIFT == 1
void helper_cvtpi2ps(CPUX86State *env, ZMMReg *d, MMXReg *s)
{
    d->ZMM_S(0) = int32_to_float32(s->MMX_L(0), &env->sse_status);
    d->ZMM_S(1) = int32_to_float32(s->MMX_L(1), &env->sse_status);
}

void helper_cvtpi2pd(CPUX86State *env, ZMMReg *d, MMXReg *s)
{
    d->ZMM_D(0) = int32_to_float64(s->MMX_L(0), &env->sse_status);
    d->ZMM_D(1) = int32_to_float64(s->MMX_L(1), &env->sse_status);
}

void helper_cvtsi2ss(CPUX86State *env, ZMMReg *d, uint32_t val)
{
    d->ZMM_S(0) = int32_to_float32(val, &env->sse_status);
}

void helper_cvtsi2sd(CPUX86State *env, ZMMReg *d, uint32_t val)
{
    d->ZMM_D(0) = int32_to_float64(val, &env->sse_status);
}


#endif

/* float to integer */

#if SHIFT == 1
#if defined(__x86_64__)
/*
 * Native float-to-integer conversions under the arithmetic's gate: the host
 * runs the guest's own instruction and returns its exact result, indefinite
 * value included, raising no exception flag. Callers pass env->sse_status.
 */
#define XEMU_NATIVE_CONV_OK(s) \
    sse_native_ok(container_of((s), CPUX86State, sse_status))

#define XEMU_NATIVE_CONV32(NAME, BUILTIN)                               \
    static inline int64_t xemu_native_##NAME(float32 a)                 \
    {                                                                   \
        union { float32 s; float h; } u = { .s = a };                   \
        __v4sf v = { u.h, 0, 0, 0 };                                    \
        return BUILTIN(v);                                              \
    }

#define XEMU_NATIVE_CONV64(NAME, BUILTIN)                               \
    static inline int64_t xemu_native_##NAME(float64 a)                 \
    {                                                                   \
        union { float64 s; double h; } u = { .s = a };                  \
        __v2df v = { u.h, 0 };                                          \
        return BUILTIN(v);                                              \
    }

XEMU_NATIVE_CONV32(float32_to_int32, __builtin_ia32_cvtss2si)
XEMU_NATIVE_CONV32(float32_to_int32_round_to_zero, __builtin_ia32_cvttss2si)
XEMU_NATIVE_CONV32(float32_to_int64, __builtin_ia32_cvtss2si64)
XEMU_NATIVE_CONV32(float32_to_int64_round_to_zero, __builtin_ia32_cvttss2si64)
XEMU_NATIVE_CONV64(float64_to_int32, __builtin_ia32_cvtsd2si)
XEMU_NATIVE_CONV64(float64_to_int32_round_to_zero, __builtin_ia32_cvttsd2si)
XEMU_NATIVE_CONV64(float64_to_int64, __builtin_ia32_cvtsd2si64)
XEMU_NATIVE_CONV64(float64_to_int64_round_to_zero, __builtin_ia32_cvttsd2si64)

#define XEMU_NATIVE_CONV(RETTYPE, FN, a, s)                             \
        if (likely(XEMU_NATIVE_CONV_OK(s))) {                           \
            return (RETTYPE)xemu_native_##FN(a);                        \
        }
#else
#define XEMU_NATIVE_CONV(RETTYPE, FN, a, s)
#endif

/*
 * x86 mandates that we return the indefinite integer value for the result
 * of any float-to-integer conversion that raises the 'invalid' exception.
 * Wrap the softfloat functions to get this behaviour.
 */
#define WRAP_FLOATCONV(RETTYPE, FN, FLOATTYPE, INDEFVALUE)              \
    static inline RETTYPE x86_##FN(FLOATTYPE a, float_status *s)        \
    {                                                                   \
        int oldflags, newflags;                                         \
        RETTYPE r;                                                      \
                                                                        \
        XEMU_NATIVE_CONV(RETTYPE, FN, a, s)                             \
                                                                        \
        oldflags = get_float_exception_flags(s);                        \
        set_float_exception_flags(0, s);                                \
        r = FN(a, s);                                                   \
        newflags = get_float_exception_flags(s);                        \
        if (newflags & float_flag_invalid) {                            \
            r = INDEFVALUE;                                             \
        }                                                               \
        set_float_exception_flags(newflags | oldflags, s);              \
        return r;                                                       \
    }

WRAP_FLOATCONV(int32_t, float32_to_int32, float32, INT32_MIN)
WRAP_FLOATCONV(int32_t, float32_to_int32_round_to_zero, float32, INT32_MIN)
WRAP_FLOATCONV(int32_t, float64_to_int32, float64, INT32_MIN)
WRAP_FLOATCONV(int32_t, float64_to_int32_round_to_zero, float64, INT32_MIN)
WRAP_FLOATCONV(int64_t, float32_to_int64, float32, INT64_MIN)
WRAP_FLOATCONV(int64_t, float32_to_int64_round_to_zero, float32, INT64_MIN)
WRAP_FLOATCONV(int64_t, float64_to_int64, float64, INT64_MIN)
WRAP_FLOATCONV(int64_t, float64_to_int64_round_to_zero, float64, INT64_MIN)
#endif

void glue(helper_cvtps2dq, SUFFIX)(CPUX86State *env, ZMMReg *d, ZMMReg *s)
{
    int i;
    for (i = 0; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = x86_float32_to_int32(s->ZMM_S(i), &env->sse_status);
    }
}

void glue(helper_cvtpd2dq, SUFFIX)(CPUX86State *env, ZMMReg *d, ZMMReg *s)
{
    int i;
    for (i = 0; i < 1 << SHIFT; i++) {
        d->ZMM_L(i) = x86_float64_to_int32(s->ZMM_D(i), &env->sse_status);
    }
    for (i >>= 1; i < 1 << SHIFT; i++) {
         d->Q(i) = 0;
    }
}

#if SHIFT == 1
void helper_cvtps2pi(CPUX86State *env, MMXReg *d, ZMMReg *s)
{
    d->MMX_L(0) = x86_float32_to_int32(s->ZMM_S(0), &env->sse_status);
    d->MMX_L(1) = x86_float32_to_int32(s->ZMM_S(1), &env->sse_status);
}

void helper_cvtpd2pi(CPUX86State *env, MMXReg *d, ZMMReg *s)
{
    d->MMX_L(0) = x86_float64_to_int32(s->ZMM_D(0), &env->sse_status);
    d->MMX_L(1) = x86_float64_to_int32(s->ZMM_D(1), &env->sse_status);
}

int32_t helper_cvtss2si(CPUX86State *env, ZMMReg *s)
{
    return x86_float32_to_int32(s->ZMM_S(0), &env->sse_status);
}

int32_t helper_cvtsd2si(CPUX86State *env, ZMMReg *s)
{
    return x86_float64_to_int32(s->ZMM_D(0), &env->sse_status);
}

#endif

/* float to integer truncated */
void glue(helper_cvttps2dq, SUFFIX)(CPUX86State *env, ZMMReg *d, ZMMReg *s)
{
    int i;
    for (i = 0; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = x86_float32_to_int32_round_to_zero(s->ZMM_S(i),
                                                         &env->sse_status);
    }
}

void glue(helper_cvttpd2dq, SUFFIX)(CPUX86State *env, ZMMReg *d, ZMMReg *s)
{
    int i;
    for (i = 0; i < 1 << SHIFT; i++) {
        d->ZMM_L(i) = x86_float64_to_int32_round_to_zero(s->ZMM_D(i),
                                                         &env->sse_status);
    }
    for (i >>= 1; i < 1 << SHIFT; i++) {
         d->Q(i) = 0;
    }
}

#if SHIFT == 1
void helper_cvttps2pi(CPUX86State *env, MMXReg *d, ZMMReg *s)
{
    d->MMX_L(0) = x86_float32_to_int32_round_to_zero(s->ZMM_S(0), &env->sse_status);
    d->MMX_L(1) = x86_float32_to_int32_round_to_zero(s->ZMM_S(1), &env->sse_status);
}

void helper_cvttpd2pi(CPUX86State *env, MMXReg *d, ZMMReg *s)
{
    d->MMX_L(0) = x86_float64_to_int32_round_to_zero(s->ZMM_D(0), &env->sse_status);
    d->MMX_L(1) = x86_float64_to_int32_round_to_zero(s->ZMM_D(1), &env->sse_status);
}

int32_t helper_cvttss2si(CPUX86State *env, ZMMReg *s)
{
    return x86_float32_to_int32_round_to_zero(s->ZMM_S(0), &env->sse_status);
}

int32_t helper_cvttsd2si(CPUX86State *env, ZMMReg *s)
{
    return x86_float64_to_int32_round_to_zero(s->ZMM_D(0), &env->sse_status);
}

#endif

/* (approximations out of a table, as the Pentium III's: sse-reciprocal.h) */
void glue(helper_rsqrtps, SUFFIX)(CPUX86State *env, ZMMReg *d, ZMMReg *s)
{
    int i;
    for (i = 0; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = sse_p3_rsqrt(s->ZMM_L(i));
    }
}

#if SHIFT == 1
void helper_rsqrtss(CPUX86State *env, ZMMReg *d, ZMMReg *v, ZMMReg *s)
{
    int i;
    d->ZMM_L(0) = sse_p3_rsqrt(s->ZMM_L(0));
    for (i = 1; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = v->ZMM_L(i);
    }
}
#endif

void glue(helper_rcpps, SUFFIX)(CPUX86State *env, ZMMReg *d, ZMMReg *s)
{
    int i;
    for (i = 0; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = sse_p3_rcp(s->ZMM_L(i));
    }
}

#if SHIFT == 1
void helper_rcpss(CPUX86State *env, ZMMReg *d, ZMMReg *v, ZMMReg *s)
{
    int i;
    d->ZMM_L(0) = sse_p3_rcp(s->ZMM_L(0));
    for (i = 1; i < 2 << SHIFT; i++) {
        d->ZMM_L(i) = v->ZMM_L(i);
    }
}
#endif

#define SSE_HELPER_CMP_P(name, F, C)                                    \
    void glue(helper_ ## name ## ps, SUFFIX)(CPUX86State *env,          \
                                             Reg *d, Reg *v, Reg *s)    \
    {                                                                   \
        int i;                                                          \
        for (i = 0; i < 2 << SHIFT; i++) {                              \
            d->ZMM_L(i) = C(F(32, v->ZMM_S(i), s->ZMM_S(i))) ? -1 : 0;  \
        }                                                               \
    }                                                                   \
                                                                        \
    void glue(helper_ ## name ## pd, SUFFIX)(CPUX86State *env,          \
                                             Reg *d, Reg *v, Reg *s)    \
    {                                                                   \
        int i;                                                          \
        for (i = 0; i < 1 << SHIFT; i++) {                              \
            d->ZMM_Q(i) = C(F(64, v->ZMM_D(i), s->ZMM_D(i))) ? -1 : 0;  \
        }                                                               \
    }

#if SHIFT == 1
#define SSE_HELPER_CMP(name, F, C)                                          \
    SSE_HELPER_CMP_P(name, F, C)                                            \
    void helper_ ## name ## ss(CPUX86State *env, Reg *d, Reg *v, Reg *s)    \
    {                                                                       \
        int i;                                                              \
        d->ZMM_L(0) = C(F(32, v->ZMM_S(0), s->ZMM_S(0))) ? -1 : 0;          \
        for (i = 1; i < 2 << SHIFT; i++) {                                  \
            d->ZMM_L(i) = v->ZMM_L(i);                                      \
        }                                                                   \
    }                                                                       \
                                                                            \
    void helper_ ## name ## sd(CPUX86State *env, Reg *d, Reg *v, Reg *s)    \
    {                                                                       \
        int i;                                                              \
        d->ZMM_Q(0) = C(F(64, v->ZMM_D(0), s->ZMM_D(0))) ? -1 : 0;          \
        for (i = 1; i < 1 << SHIFT; i++) {                                  \
            d->ZMM_Q(i) = v->ZMM_Q(i);                                      \
        }                                                                   \
    }

#define FPU_EQ(x) (x == float_relation_equal)
#define FPU_LT(x) (x == float_relation_less)
#define FPU_LE(x) (x <= float_relation_equal)
#define FPU_UNORD(x) (x == float_relation_unordered)
/* We must make sure we evaluate the argument in case it is a signalling NAN */
#define FPU_CMPQ(size, a, b) \
    float ## size ## _compare_quiet(a, b, &env->sse_status)
#define FPU_CMPS(size, a, b) \
    float ## size ## _compare(a, b, &env->sse_status)

#endif

SSE_HELPER_CMP(cmpeq, FPU_CMPQ, FPU_EQ)
SSE_HELPER_CMP(cmplt, FPU_CMPS, FPU_LT)
SSE_HELPER_CMP(cmple, FPU_CMPS, FPU_LE)
SSE_HELPER_CMP(cmpunord, FPU_CMPQ,  FPU_UNORD)
SSE_HELPER_CMP(cmpneq, FPU_CMPQ, !FPU_EQ)
SSE_HELPER_CMP(cmpnlt, FPU_CMPS, !FPU_LT)
SSE_HELPER_CMP(cmpnle, FPU_CMPS, !FPU_LE)
SSE_HELPER_CMP(cmpord, FPU_CMPQ, !FPU_UNORD)

#undef SSE_HELPER_CMP

#if SHIFT == 1

/* Normal values and signed zero compare exactly by their IEEE encodings.
 * No host FP state or guest exception flags are touched. Keep NaNs and
 * subnormals in SoftFloat for signaling and input-denormal handling. */
#define XEMU_SSE_ORDERED_COMPARE(bits, sign)                              \
static inline FloatRelation xemu_sse_compare##bits(                       \
    float##bits a, float##bits b, float_status *status, bool quiet)        \
{                                                                        \
    if (likely(float##bits##_is_zero_or_normal(a) &&                       \
               float##bits##_is_zero_or_normal(b))) {                     \
        if (a == b || ((a | b) & ~(sign)) == 0) {                          \
            return float_relation_equal;                                 \
        }                                                                \
        if ((a ^ b) & (sign)) {                                          \
            return a & (sign) ? float_relation_less :                     \
                                float_relation_greater;                  \
        }                                                                \
        return ((a < b) ^ !!(a & (sign))) ? float_relation_less :          \
                                            float_relation_greater;      \
    }                                                                    \
    return quiet ? float##bits##_compare_quiet(a, b, status) :             \
                   float##bits##_compare(a, b, status);                   \
}
XEMU_SSE_ORDERED_COMPARE(32, UINT32_C(0x80000000))
XEMU_SSE_ORDERED_COMPARE(64, UINT64_C(0x8000000000000000))
#undef XEMU_SSE_ORDERED_COMPARE

static const int comis_eflags[4] = {CC_C, CC_Z, 0, CC_Z | CC_P | CC_C};

void helper_ucomiss(CPUX86State *env, Reg *d, Reg *s)
{
    FloatRelation ret;
    float32 s0, s1;

    s0 = d->ZMM_S(0);
    s1 = s->ZMM_S(0);
    ret = xemu_sse_compare32(s0, s1, &env->sse_status, true);
    CC_SRC = comis_eflags[ret + 1];
    CC_OP = CC_OP_EFLAGS;
}

void helper_comiss(CPUX86State *env, Reg *d, Reg *s)
{
    FloatRelation ret;
    float32 s0, s1;

    s0 = d->ZMM_S(0);
    s1 = s->ZMM_S(0);
    ret = xemu_sse_compare32(s0, s1, &env->sse_status, false);
    CC_SRC = comis_eflags[ret + 1];
    CC_OP = CC_OP_EFLAGS;
}

void helper_ucomisd(CPUX86State *env, Reg *d, Reg *s)
{
    FloatRelation ret;
    float64 d0, d1;

    d0 = d->ZMM_D(0);
    d1 = s->ZMM_D(0);
    ret = xemu_sse_compare64(d0, d1, &env->sse_status, true);
    CC_SRC = comis_eflags[ret + 1];
    CC_OP = CC_OP_EFLAGS;
}

void helper_comisd(CPUX86State *env, Reg *d, Reg *s)
{
    FloatRelation ret;
    float64 d0, d1;

    d0 = d->ZMM_D(0);
    d1 = s->ZMM_D(0);
    ret = xemu_sse_compare64(d0, d1, &env->sse_status, false);
    CC_SRC = comis_eflags[ret + 1];
    CC_OP = CC_OP_EFLAGS;
}
#endif

uint32_t glue(helper_movmskps, SUFFIX)(CPUX86State *env, Reg *s)
{
    uint32_t mask;
    int i;

    mask = 0;
    for (i = 0; i < 2 << SHIFT; i++) {
        mask |= (s->ZMM_L(i) >> (31 - i)) & (1 << i);
    }
    return mask;
}

uint32_t glue(helper_movmskpd, SUFFIX)(CPUX86State *env, Reg *s)
{
    uint32_t mask;
    int i;

    mask = 0;
    for (i = 0; i < 1 << SHIFT; i++) {
        mask |= (s->ZMM_Q(i) >> (63 - i)) & (1 << i);
    }
    return mask;
}

#endif

#define PACK_HELPER_B(name, F) \
void glue(helper_pack ## name, SUFFIX)(CPUX86State *env,      \
        Reg *d, Reg *v, Reg *s)                               \
{                                                             \
    uint8_t r[PACK_WIDTH * 2];                                \
    int j, k;                                                 \
    for (j = 0; j < 4 << SHIFT; j += PACK_WIDTH) {            \
        for (k = 0; k < PACK_WIDTH; k++) {                    \
            r[k] = F((int16_t)v->W(j + k));                   \
        }                                                     \
        for (k = 0; k < PACK_WIDTH; k++) {                    \
            r[PACK_WIDTH + k] = F((int16_t)s->W(j + k));      \
        }                                                     \
        for (k = 0; k < PACK_WIDTH * 2; k++) {                \
            d->B(2 * j + k) = r[k];                           \
        }                                                     \
    }                                                         \
}

PACK_HELPER_B(sswb, satsb)
PACK_HELPER_B(uswb, satub)

void glue(helper_packssdw, SUFFIX)(CPUX86State *env, Reg *d, Reg *v, Reg *s)
{
    uint16_t r[PACK_WIDTH];
    int j, k;

    for (j = 0; j < 2 << SHIFT; j += PACK_WIDTH / 2) {
        for (k = 0; k < PACK_WIDTH / 2; k++) {
            r[k] = satsw(v->L(j + k));
        }
        for (k = 0; k < PACK_WIDTH / 2; k++) {
            r[PACK_WIDTH / 2 + k] = satsw(s->L(j + k));
        }
        for (k = 0; k < PACK_WIDTH; k++) {
            d->W(2 * j + k) = r[k];
        }
    }
}

#define UNPCK_OP(base_name, base)                                       \
                                                                        \
    void glue(helper_punpck ## base_name ## bw, SUFFIX)(CPUX86State *env,\
                                                Reg *d, Reg *v, Reg *s) \
    {                                                                   \
        uint8_t r[PACK_WIDTH * 2];                                      \
        int j, i;                                                       \
                                                                        \
        for (j = 0; j < 8 << SHIFT; ) {                                 \
            int k = j + base * PACK_WIDTH;                              \
            for (i = 0; i < PACK_WIDTH; i++) {                          \
                r[2 * i] = v->B(k + i);                                 \
                r[2 * i + 1] = s->B(k + i);                             \
            }                                                           \
            for (i = 0; i < PACK_WIDTH * 2; i++, j++) {                 \
                d->B(j) = r[i];                                         \
            }                                                           \
        }                                                               \
    }                                                                   \
                                                                        \
    void glue(helper_punpck ## base_name ## wd, SUFFIX)(CPUX86State *env,\
                                                Reg *d, Reg *v, Reg *s) \
    {                                                                   \
        uint16_t r[PACK_WIDTH];                                         \
        int j, i;                                                       \
                                                                        \
        for (j = 0; j < 4 << SHIFT; ) {                                 \
            int k = j + base * PACK_WIDTH / 2;                          \
            for (i = 0; i < PACK_WIDTH / 2; i++) {                      \
                r[2 * i] = v->W(k + i);                                 \
                r[2 * i + 1] = s->W(k + i);                             \
            }                                                           \
            for (i = 0; i < PACK_WIDTH; i++, j++) {                     \
                d->W(j) = r[i];                                         \
            }                                                           \
        }                                                               \
    }                                                                   \
                                                                        \
    void glue(helper_punpck ## base_name ## dq, SUFFIX)(CPUX86State *env,\
                                                Reg *d, Reg *v, Reg *s) \
    {                                                                   \
        uint32_t r[PACK_WIDTH / 2];                                     \
        int j, i;                                                       \
                                                                        \
        for (j = 0; j < 2 << SHIFT; ) {                                 \
            int k = j + base * PACK_WIDTH / 4;                          \
            for (i = 0; i < PACK_WIDTH / 4; i++) {                      \
                r[2 * i] = v->L(k + i);                                 \
                r[2 * i + 1] = s->L(k + i);                             \
            }                                                           \
            for (i = 0; i < PACK_WIDTH / 2; i++, j++) {                 \
                d->L(j) = r[i];                                         \
            }                                                           \
        }                                                               \
    }                                                                   \
                                                                        \
    XMM_ONLY(                                                           \
             void glue(helper_punpck ## base_name ## qdq, SUFFIX)(      \
                        CPUX86State *env, Reg *d, Reg *v, Reg *s)       \
             {                                                          \
                 uint64_t r[2];                                         \
                 int i;                                                 \
                                                                        \
                 for (i = 0; i < 1 << SHIFT; i += 2) {                  \
                     r[0] = v->Q(base + i);                             \
                     r[1] = s->Q(base + i);                             \
                     d->Q(i) = r[0];                                    \
                     d->Q(i + 1) = r[1];                                \
                 }                                                      \
             }                                                          \
                                                                        )

UNPCK_OP(l, 0)
UNPCK_OP(h, 1)

#undef PACK_WIDTH
#undef PACK_HELPER_B
#undef UNPCK_OP

#undef SSE_HELPER_S

#undef LANE_WIDTH
#undef SHIFT
#undef XMM_ONLY
#undef Reg
#undef B
#undef W
#undef L
#undef Q
#undef SUFFIX
