/*
 * The x86 direct CPU core's translator against the processor itself.
 *
 * Each case is a short run of 32-bit instructions. It is executed twice
 * from the same registers, flags and memory: once as it stands, by the
 * host in 32-bit compatibility mode, and once as the block
 * xd_translate() makes of it. Registers, flags, the address execution
 * continues at and all of memory must come out the same - and, when the
 * case has x87, MMX or SSE instructions, the floating-point state: both
 * runs start from the same FXSAVE image (stack depth, tags, NaNs,
 * denormals, each precision and rounding mode) and end in one.
 *
 * x86-64 Linux only (a 32-bit code segment in a 64-bit process).
 * The cases come from test-xd-translate.py.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/mman.h>

#include "xd-translate.h"
#include "xd-cases.h"
#ifdef XD_LIGHT
#include <math.h>
#include "xd-light.h"
#endif

/* Guest memory, at its own address in the host (the mirror's base is 0) */
#define LOW_BASE   0x20000000u
#define LOW_SIZE   0x00100000u
#define HIGH_BASE  0xC0000000u
#define HIGH_SIZE  0x00002000u
#define CODE_PC    (LOW_BASE + 0x1000u)   /* the case's code */
#define PAD_TAKEN  (LOW_BASE + 0x1800u)   /* where its branches go */
#define STUB       (LOW_BASE + 0x2000u)   /* the 32-bit runner */
#define FAR_PTR    (LOW_BASE + 0x2800u)
#define THUNK      (LOW_BASE + 0x2900u)
#define STATE      (LOW_BASE + 0x3000u)
#define FX_IN      (LOW_BASE + 0x3200u)   /* the runner's FXRSTOR image */
#define FX_OUT     (LOW_BASE + 0x3400u)   /* ... and its FXSAVE's */
#define FX_MXCSR   (LOW_BASE + 0x3600u)   /* C's MXCSR */
#define TMP_STACK  (LOW_BASE + 0x5000u)
#define DATA       (LOW_BASE + 0x10000u)  /* what the cases read and write */
#define DATA_SIZE  0x4000u
#define STACK_TOP  (DATA + 0x3800u)

/* AddressSanitizer keeps its shadow where the cases above 2 GiB have
 * their memory: under it they are left out */
#if defined(__SANITIZE_ADDRESS__)
#define HAVE_HIGH 0
#else
#define HAVE_HIGH 1
#endif

typedef struct State32 {
    uint32_t regs[8];
    uint32_t eflags;
    uint32_t landed;     /* 1: the taken pad */
    uint32_t host_esp;
    uint32_t end_eip;
} State32;

typedef struct Env {
    uint32_t regs[8];
    uint32_t eip, cc_src, cc_op, df, fs_base;
    uint16_t budget_low;
    int16_t budget_high;
    int32_t quiet;
    uint32_t fpip, fpdp;
    uint16_t fpcs, fpds;
    uint32_t sel[6];
    uint32_t eflags;
    uint8_t fp_live, fp_left;
} Env;

/* (xd_test_enter and xd_test_ret know where the budget is) */
typedef char env_budget_at_52[offsetof(Env, budget_low) == 52 ? 1 : -1];

#define FLAGS 0x8D5u

static int flags_equal(uint32_t reference, uint32_t actual, unsigned mask)
{
    return !(actual & ~FLAGS) && ((reference ^ actual) & mask) == 0;
}

static void check_imul_flag_oracle(void)
{
    unsigned bit, initial;
    /* https://intel.github.io/SDM/instruction/IMUL.html
     * Intel SDM IMUL: SF/ZF/AF/PF undefined; CF/OF remain mandatory.
     * Exercise both set and clear states, including the reported 815/845. */
    if (!flags_equal(0x815, 0x845, 0x801)) abort();
    if (flags_equal(0, 0x200, FLAGS) || flags_equal(0, 0x80000000u, 0x801)) abort();
    for (initial = 0; initial <= 1; initial++) {
        uint32_t f = initial ? FLAGS : 0;
        for (bit = 1; bit <= 0x800; bit <<= 1) {
            if (!(bit & FLAGS)) continue;
            if (flags_equal(f, f ^ bit, 0x801) != !(bit & 0x801)) abort();
            /* Ordinary cases must still reject every tested flag error. */
            if (flags_equal(f, f ^ bit, FLAGS)) abort();
        }
    }
}

static uint8_t *low, *high;
static uint8_t *jit;
static uint8_t *snap_low, *snap_high;
/* (the second half's word is XD_RET_IDS before the first's) */
static uint64_t ret_words[XD_RET_IDS + 1 + 4 * 16];
#define ret_table (ret_words + XD_RET_IDS)
static unsigned long left_calls;

/* The floating-point state: what a case starts from, and what the block
 * and the processor each left */
static XDFpArea fp_area __attribute__((aligned(64)));
static uint8_t fx_init[512], fx_block[512];
static unsigned fp_fills, fp_spills;
static int fp_refuse;

/* rbp = env, r15 = budget; runs code until it jumps to xd_test_ret */
uint64_t xd_test_enter(Env *env, void *code);
extern char xd_test_ret[], xd_test_ret0[], xd_test_ret1[];
__asm__(
    ".text\n"
    ".globl xd_test_enter\n"
    "xd_test_enter:\n"
    "  push %rbx\n push %rbp\n push %r12\n push %r13\n push %r14\n push %r15\n"
    "  sub $72, %rsp\n"
    "  mov %rdi, %rbp\n"
    "  xor %r14d, %r14d\n"
    "  movzwl 52(%rdi), %r15d\n"
    "  jmp *%rsi\n"
    ".globl xd_test_ret1\n"
    "xd_test_ret1:\n"
    "  mov $1, %eax\n"
    "  jmp xd_test_ret\n"
    ".globl xd_test_ret0\n"
    "xd_test_ret0:\n"
    "  xor %eax, %eax\n"
    ".globl xd_test_ret\n"
    "xd_test_ret:\n"
    "  mov %r15w, 52(%rbp)\n"
    "  add $72, %rsp\n"
    "  pop %r15\n pop %r14\n pop %r13\n pop %r12\n pop %rbp\n pop %rbx\n"
    "  ret\n"
    /* a block's instruction that is not the block's to run: called, and
     * does not go back */
    ".globl xd_test_bail\n"
    "xd_test_bail:\n"
    "  add $8, %rsp\n"
    "  mov $0x7777, %eax\n"
    "  jmp xd_test_ret\n");
extern char xd_test_bail[];

static int test_fp_fill(Env *env)
{
    (void)env;
    if (fp_refuse) {
        return 0;
    }
    memcpy(fp_area.image, fx_init, 512);
    fp_fills++;
    return 1;
}

static void test_fp_spill(Env *env)
{
    (void)env;
    memcpy(fx_block, fp_area.image, 512);
    fp_spills++;
}

/* What a block calls for an instruction its caller computes (FSIN, in the
 * case below): this one changes the sign of ST(0) in the image */
static unsigned fp_calls;
static void test_fp_helper(Env *env)
{
    (void)env;
}

static void test_fp_call(Env *env, void (*helper)(Env *))
{
    (void)env;
    if (helper == test_fp_helper) {
        fp_area.image[XD_FX_ST + 9] ^= 0x80;
        fp_calls++;
    }
}

/* The block of a few bytes at CODE_PC (with x87, MMX and SSE allowed) */
static int small_block(const XDConfig *cfg, XDBlock *b, const uint8_t *bytes,
                       unsigned len, uint8_t *out)
{
    uint8_t *code = (uint8_t *)(uintptr_t)CODE_PC;

    memcpy(code, bytes, len);
    memset(b, 0, sizeof(*b));
    b->code = code;
    b->pc = CODE_PC;
    b->code_len = len;
    b->max_insns = XD_MAX_INSNS;
    b->use_budget = 1;
    b->irq_check = 1;
    b->same_page_only = 1;
    b->fp = XD_FP_X87 | XD_FP_SSE;
    b->tb.lo = 0x1000;
    b->out = out;
    b->out_addr.lo = (uint32_t)(uintptr_t)out;
    b->out_addr.hi = (uint32_t)((uint64_t)(uintptr_t)out >> 32);
    return xd_translate(cfg, b);
}

static void small_env(Env *env)
{
    memset(env, 0, sizeof(*env));
    env->df = 1;
    env->eip = CODE_PC;
    env->budget_low = 1000;
    env->regs[3] = DATA + 0x800;
    env->regs[4] = STACK_TOP - 0x100;
    env->regs[5] = DATA + 0x1000;
    env->regs[6] = DATA + 0x1800;
    env->regs[7] = DATA + 0x2000;
    env->sel[0] = 0x18;
    env->sel[1] = 0x08;
    env->sel[2] = 0x28;
    env->sel[3] = 0x10;
    env->sel[4] = 0x30;
    fp_fills = fp_spills = fp_calls = 0;
    fp_refuse = 0;
    /* an empty x87 stack, 64 bits, to nearest */
    memset(fx_init, 0, 512);
    fx_init[0] = 0x7F;
    fx_init[1] = 0x03;
    fx_init[24] = 0x80;
    fx_init[25] = 0x1F;
}

#ifdef XD_LIGHT /* (not in the tests that are made of this file) */
/* The light way for FSIN, FCOS, FPATAN and FYL2X (e_fp_light()) against the long
 * one. The C functions are the glue's own (xd-light.h: the script takes
 * them out of xd-glue.c); what the long way calls is written here from
 * what TCG's helpers do, on the image. */
static int light_bad;
static double (*light_fn)(const uint8_t *);

static double light_c(const uint8_t *x)
{
    uint32_t mx;
    double r;

    /* C code's MXCSR and an aligned stack; and all a call may destroy,
     * destroyed (the upper halves too, when there are any) */
    __asm__ volatile("stmxcsr %0" : "=m" (mx));
    light_bad |= (mx & 0xFFC0) != 0x1F80;
    light_bad |= ((uintptr_t)__builtin_frame_address(0) & 15) != 0;
    r = light_fn(x);
    __asm__ volatile("pcmpeqd %%xmm1, %%xmm1\n movdqa %%xmm1, %%xmm2\n"
                     "movdqa %%xmm1, %%xmm3\n movdqa %%xmm1, %%xmm4\n"
                     "movdqa %%xmm1, %%xmm5\n movdqa %%xmm1, %%xmm6\n"
                     "movdqa %%xmm1, %%xmm7\n mov $-1, %%rax\n"
                     "mov %%rax, %%rcx\n mov %%rax, %%rdx\n"
                     "mov %%rax, %%rsi\n mov %%rax, %%rdi\n"
                     "mov %%rax, %%r8\n mov %%rax, %%r9\n"
                     "mov %%rax, %%r10\n mov %%rax, %%r11\n add $1, %%eax"
                     ::: "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6",
                     "xmm7", "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9",
                     "r10", "r11", "cc");
    if (__builtin_cpu_supports("avx")) {
        __asm__ volatile(".byte 0xC5, 0xF4, 0xC2, 0xC9, 0x0F" ::: "xmm1");
    }
    return r;
}

static unsigned light_long;      /* calls that went the long way */

static void light_call(Env *env, void (*helper)(Env *))
{
    uint8_t *img = fp_area.image;
    unsigned k = (unsigned)(uintptr_t)helper;
    uint16_t fsw;
    long double x, y;

    (void)env;
    light_long++;
    memcpy(&fsw, img + XD_FX_FSW, 2);
    memcpy(&x, img + XD_FX_ST, 10);
    memcpy(&y, img + XD_FX_ST + 16, 10);
    if (k == 3 || k == 1) {
        unsigned top = (fsw >> 11) & 7;

        if (k == 3) {
            __asm__("fpatan" : "=t"(x) : "0"(x), "u"(y) : "st(1)");
        } else {
            __asm__("fyl2x" : "=t"(x) : "0"(x), "u"(y) : "st(1)");
        }
        /* the stack's top goes; its register is the image's last */
        memcpy(&y, img + XD_FX_ST, 10);
        memmove(img + XD_FX_ST, img + XD_FX_ST + 16, 7 * 16);
        memcpy(img + XD_FX_ST + 7 * 16, &y, 10);
        memcpy(img + XD_FX_ST, &x, 10);
        img[XD_FX_FTW] &= ~(1u << top);
        fsw = (fsw & ~0x3800) | (((top + 1) & 7) << 11);
    } else {
        double d = (double)x;

        if (d > 9223372036854775808.0 || d < -9223372036854775808.0) {
            fsw |= 0x400;
        } else {
            x = k == 6 ? sin(d) : cos(d);
            memcpy(img + XD_FX_ST, &x, 10);
            fsw &= ~0x400;
        }
    }
    memcpy(img + XD_FX_FSW, &fsw, 2);
}

static uint64_t light_rand(void)
{
    static uint64_t s = 0x9E3779B97F4A7C15u;

    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s * 0x2545F4914F6CDD1Du;
}

static void light_operand(uint8_t *at)
{
    uint64_t r = light_rand(), sig = light_rand() | (uint64_t)1 << 63;
    unsigned e = 0x3FFF + (int)((r >> 8) % 24) - 16;

    switch (r & 15) {
    case 0:
        sig = 0;
        e = 0;
        break;
    case 1:             /* halfway and near it, for the rounding */
        sig = (sig & ~(uint64_t)0x7FF) | (0x400 + (int)((r >> 32) % 3) - 1);
        break;
    case 2:
        sig = ~(uint64_t)0 << ((r >> 32) % 12);
        break;
    case 3:             /* the ends of the ranges */
        e = 0x3FFF + (int[]){ -65, -64, -63, -33, -32, -31, 31, 32, 33, 61,
                              62, 63, 64 }[(r >> 32) % 13];
        break;
    case 4:             /* any at all: infinities, NaNs, no number */
        e = (r >> 32) & 1 ? 0x7FFF : (r >> 40) & 0x7FFF;
        if ((r >> 33) & 1) {
            sig &= ~((uint64_t)1 << 63);
        }
        if ((r >> 34) & 1) {
            sig &= (uint64_t)1 << 63;
        }
        break;
    case 5:
        sig = (uint64_t)1 << 63;
        break;
    default:
        break;
    }
    e |= (unsigned)(r >> 60 & 1) << 15;
    memcpy(at, &sig, 8);
    at[8] = (uint8_t)e;
    at[9] = (uint8_t)(e >> 8);
}

static int light_ordinary(const uint8_t *at, int below, int up, int zero)
{
    uint64_t sig;
    int e = (at[8] | (at[9] & 0x7F) << 8) - 0x3FFF;

    memcpy(&sig, at, 8);
    if (!(sig >> 63)) {
        return zero && !sig && e == -0x3FFF;
    }
    return e >= below && e < up;
}

/* a positive number, and no power of two */
static int light_log(const uint8_t *at)
{
    uint64_t sig;

    memcpy(&sig, at, 8);
    return !(at[9] & 0x80) && (sig << 1);
}

static int test_light(const XDConfig *plain, uint8_t *thunks)
{
    static const uint8_t ops[4] = { 0xFE, 0xFF, 0xF3, 0xF1 };
    static const uint8_t ks[4] = { 6, 7, 3, 1 };
    static const char *const names[4] = { "FSIN", "FCOS", "FPATAN", "FYL2X" };
    static uint8_t want[512], start[512];
    XDConfig both[2];
    XDAddr at;
    unsigned long it, light = 0, longs = 0, n = 0;
    unsigned k, i;

    for (i = 0; i < 2; i++) {
        uint64_t a = (uint64_t)(uintptr_t)light_call;

        both[i] = *plain;
        both[i].fp_call.lo = (uint32_t)a;
        both[i].fp_call.hi = (uint32_t)(a >> 32);
        for (k = 0; k < 4; k++) {
            both[i].fp_helper[ks[k]].lo = ks[k];
        }
        if (i) {
            a = (uint64_t)(uintptr_t)light_c;
            both[i].fp_light[6].lo = both[i].fp_light[7].lo = (uint32_t)a;
            both[i].fp_light[6].hi = both[i].fp_light[7].hi =
                (uint32_t)(a >> 32);
            both[i].fp_own = 1;
        }
        a = (uint64_t)(uintptr_t)(thunks + i * XD_THUNKS_SIZE);
        at.lo = (uint32_t)a;
        at.hi = (uint32_t)(a >> 32);
        if (xd_emit_thunks(&both[i], thunks + i * XD_THUNKS_SIZE, at) >
            XD_THUNKS_SIZE) {
            fprintf(stderr, "FAIL: the light thunks do not fit\n");
            return 1;
        }
    }
    for (k = 0; k < 4; k++) {
        /* cmp eax, ecx; the instruction; adc edx, 0; jmp on */
        uint8_t code[] = { 0x39, 0xC8, 0xD9, ops[k], 0x83, 0xD2, 0x00,
                           0xEB, 0x00 };
        XDBlock b;

        light_fn = k == 1 ? xd_fp_cos : xd_fp_sin;
        for (it = 0; it < 60000; it++) {
            uint64_t r = light_rand();
            unsigned top = r & 7, depth = 1 + (r >> 3) % 8, rc = 0;
            unsigned mask = 0x0200, took;
            Env env[2];
            uint16_t w;
            int ok, ordinary;

            depth += k >= 2 && depth == 1;
            for (i = 0; i < 2; i++) {
                small_env(&env[i]);
                env[i].regs[0] = (uint32_t)(r >> 8) & 3;
                env[i].regs[1] = (uint32_t)(r >> 10) & 3;
                env[i].regs[2] = 0x1000;
            }
            if (!it) {
                memset(start, 0, 512);
            }
            memcpy(start, fx_init, 32);
            for (i = 0; i < 8; i++) {
                light_operand(start + XD_FX_ST + 16 * i);
                ((uint64_t *)(void *)(start + XD_FX_XMM))[2 * i] =
                    light_rand();
                ((uint64_t *)(void *)(start + XD_FX_XMM))[2 * i + 1] =
                    light_rand();
            }
            if (!((r >> 16) & 7)) {
                rc = (r >> 19) & 3;
            }
            w = (uint16_t)(0x7F | ((r >> 21) & 1 ? 0x200 : 0x300) |
                           rc << 10);
            memcpy(start + XD_FX_FCW, &w, 2);
            w = (uint16_t)((r >> 24) & 0x4300) | (uint16_t)(top << 11);
            if (!((r >> 40) & 15)) {
                w |= 0x400;
            }
            memcpy(start + XD_FX_FSW, &w, 2);
            start[XD_FX_FTW] = 0;
            for (i = 0; i < depth; i++) {
                start[XD_FX_FTW] |= (uint8_t)(1u << ((top + i) & 7));
            }
            /* the guest's MXCSR: a rounding mode, flush to zero, flags */
            w = (uint16_t)(0x1F80 | ((r >> 44) & 0xE000) |
                           ((r >> 32) & 0x3F));
            memcpy(start + XD_FX_MXCSR, &w, 2);
            memcpy(fx_init, start, 512);

            light_long = 0;
            fp_area.light = 0;
            for (i = 0; i < 2; i++) {
                if (small_block(&both[i], &b, code, sizeof(code), jit) != 4) {
                    fprintf(stderr, "FAIL: the light block\n");
                    return 1;
                }
                xd_test_enter(&env[i], jit);
                if (!i) {
                    memcpy(want, fx_block, 512);
                }
            }
            took = fp_area.light;
            /* C1 is the host's; FPATAN and FYL2X leave the others undefined
             * and are always inexact (the helpers keep that elsewhere) */
            if (k >= 2) {
                mask |= 0x4720;
            }
            want[XD_FX_FSW + 1] &= (uint8_t)~(mask >> 8);
            fx_block[XD_FX_FSW + 1] &= (uint8_t)~(mask >> 8);
            want[XD_FX_FSW] &= (uint8_t)~mask;
            fx_block[XD_FX_FSW] &= (uint8_t)~mask;
            /* (the last instruction's address and opcode: a block keeps
             * those elsewhere) */
            memset(want + 6, 0, 18);
            memset(fx_block + 6, 0, 18);
            memset(want + XD_FX_XMM + 128, 0, 512 - XD_FX_XMM - 128);
            memset(fx_block + XD_FX_XMM + 128, 0, 512 - XD_FX_XMM - 128);
            ordinary = !rc && !(start[XD_FX_FSW + 1] & 4) &&
                (k == 3 ? light_ordinary(start + XD_FX_ST, -64, 64, 0) &&
                          light_log(start + XD_FX_ST) &&
                          light_ordinary(start + XD_FX_ST + 16, -32, 32, 0)
                 : k == 2 ? light_ordinary(start + XD_FX_ST, -32, 32, 0) &&
                          light_ordinary(start + XD_FX_ST + 16, -32, 32, 0)
                        : light_ordinary(start + XD_FX_ST, -64, 63, 1));
            ok = !memcmp(want, fx_block, 512) &&
                 !memcmp(env[0].regs, env[1].regs, sizeof(env[0].regs)) &&
                 took == (unsigned)ordinary &&
                 light_long == 1 + (unsigned)!ordinary && !light_bad;
            if (!ok) {
                unsigned j;

                fprintf(stderr, "FAIL: %s the light way (run %lu, light %u, "
                        "ordinary %d, long %u, bad %d):",
                        names[k], it, took,
                        ordinary, light_long, light_bad);
                for (j = 0; j < 512; j++) {
                    if (want[j] != fx_block[j]) {
                        fprintf(stderr, " %u:%02x/%02x", j, want[j],
                                fx_block[j]);
                    }
                }
                fprintf(stderr, "\n");
                return 1;
            }
            light += took;
            longs += !ordinary;
            n++;
        }
    }
    printf("test-xd-translate: %lu FSIN, FCOS, FPATAN and FYL2X the light "
           "way as the long one, %lu left to it\n", light, longs);
    return !(light > n / 2 && longs > n / 20);
}
#endif

#define MUST(cond, what) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL: %s (line %d)\n", what, __LINE__); \
            return 1; \
        } \
    } while (0)

static void *test_lookup(Env *env)
{
    (void)env;
    return xd_test_ret0;
}

static void test_flags_sync(Env *env)
{
    /* the tests' cc_op other than 0: the flags are in fs_base's place */
    env->cc_src = env->cc_src ^ 0x80000000u;
    env->cc_op = 0;
}

static void test_moved(Env *env)
{
    (void)env;
    fprintf(stderr, "FAIL: a block entered at its own address left as moved\n");
    exit(1);
}

static void test_left(Env *env, void *tb)
{
    (void)env;
    (void)tb;
    left_calls++;
}

static void put32(uint8_t **p, uint32_t v)
{
    memcpy(*p, &v, 4);
    *p += 4;
}

/* The 32-bit runner: registers and flags from STATE, the case, registers
 * and flags back. */
static void build_stub(void)
{
    uint8_t *p = (uint8_t *)(uintptr_t)STUB;
    State32 *s = (State32 *)(uintptr_t)STATE;
    static const uint8_t ld[8] = { 0x05, 0x0D, 0x15, 0x1D, 0x25, 0x2D, 0x35, 0x3D };
    uint8_t *out;
    int r;

    /* push ss; pop ds; push ss; pop es: a 64-bit process's are null */
    *p++ = 0x16; *p++ = 0x1F; *p++ = 0x16; *p++ = 0x07;
    /* fxrstor [FX_IN] */
    *p++ = 0x0F; *p++ = 0xAE; *p++ = 0x0D; put32(&p, FX_IN);
    /* mov [host_esp], esp */
    *p++ = 0x89; *p++ = 0x25; put32(&p, (uint32_t)(uintptr_t)&s->host_esp);
    /* mov esp, TMP_STACK; push dword [eflags]; popfd */
    *p++ = 0xBC; put32(&p, TMP_STACK);
    *p++ = 0xFF; *p++ = 0x35; put32(&p, (uint32_t)(uintptr_t)&s->eflags);
    *p++ = 0x9D;
    for (r = 0; r < 8; r++) {
        if (r != 4) {
            *p++ = 0x8B; *p++ = ld[r]; put32(&p, (uint32_t)(uintptr_t)&s->regs[r]);
        }
    }
    *p++ = 0x8B; *p++ = ld[4]; put32(&p, (uint32_t)(uintptr_t)&s->regs[4]);
    /* jmp CODE_PC */
    *p++ = 0xE9; put32(&p, CODE_PC - ((uint32_t)(uintptr_t)p + 4));

    /* the taken pad: landed = 1, then as the other end */
    out = (uint8_t *)(uintptr_t)PAD_TAKEN;
    *out++ = 0xC7; *out++ = 0x05; put32(&out, (uint32_t)(uintptr_t)&s->landed);
    put32(&out, 1);
    /* the end: registers out (mov leaves the flags), then the flags */
    p = out;
    s->end_eip = (uint32_t)(uintptr_t)p;
    for (r = 0; r < 8; r++) {
        *p++ = 0x89; *p++ = ld[r]; put32(&p, (uint32_t)(uintptr_t)&s->regs[r]);
    }
    /* fxsave [FX_OUT]; fninit; ldmxcsr [FX_MXCSR]: C's state again */
    *p++ = 0x0F; *p++ = 0xAE; *p++ = 0x05; put32(&p, FX_OUT);
    *p++ = 0xDB; *p++ = 0xE3;
    *p++ = 0x0F; *p++ = 0xAE; *p++ = 0x15; put32(&p, FX_MXCSR);
    *p++ = 0xBC; put32(&p, TMP_STACK);
    *p++ = 0x9C;
    *p++ = 0x8F; *p++ = 0x05; put32(&p, (uint32_t)(uintptr_t)&s->eflags);
    *p++ = 0x8B; *p++ = 0x25; put32(&p, (uint32_t)(uintptr_t)&s->host_esp);
    *p++ = 0xCB; /* retf */

    /* the far pointer the 64-bit side calls through */
    p = (uint8_t *)(uintptr_t)FAR_PTR;
    put32(&p, STUB);
    *p++ = 0x23; *p++ = 0x00;

    /* ... from below 4 GiB too (the far return address is 32-bit):
     * call far [rip + FAR_PTR]; cld; ret */
    p = (uint8_t *)(uintptr_t)THUNK;
    *p++ = 0xFF; *p++ = 0x1D; put32(&p, FAR_PTR - (THUNK + 6));
    *p++ = 0xFC;
    *p++ = 0xC3;
}

static void run32(void)
{
    /* on a stack below 4 GiB: the far return's frame is 32-bit */
    __asm__ volatile(
        "mov %%rsp, %%r12\n"
        "mov %[stk], %%rsp\n"
        "call *%[fp]\n"
        "mov %%r12, %%rsp\n"
        : : [stk] "r"((uint64_t)TMP_STACK - 0x800), [fp] "r"((uint64_t)THUNK)
        : "r12", "rax", "rcx", "rdx", "rbx", "rsi", "rdi", "rbp", "memory",
          "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6",
          "xmm7", "mm0", "mm1", "mm2", "mm3", "mm4", "mm5", "mm6", "mm7",
          "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)",
          "st(7)");
}

static uint32_t rnd_state = 0x12345678u;
static uint32_t rnd(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}

static const uint32_t edge[] = {
    0, 1, 2, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF, 0x10000,
    0x7FFFFFFF, 0x80000000u, 0xFFFFFFFFu, 0xFFFFFFFEu, 0x55555555, 0xAAAAAAAAu
};

static uint32_t rnd_val(void)
{
    uint32_t r = rnd();

    if ((r & 3) == 0) {
        return edge[(r >> 8) % (sizeof(edge) / sizeof(edge[0]))];
    }
    return rnd();
}

/* An 80-bit value for a register of the x87 stack */
static void rnd_x87(uint8_t *p)
{
    static const double some[] = { 0.0, 1.0, -1.0, 2.0, 0.5, 3.14159265358979,
                                   -7.25, 1e10, 1e-10, 123456789.0, 65536.0,
                                   -2147483648.0, 4294967296.0, 1e300, 1e-300,
                                   0.1, 255.0, 1e19, -1e19, 32767.5 };
    uint64_t mant = ((uint64_t)rnd() << 32) | rnd();
    uint16_t se = (uint16_t)rnd();
    uint32_t k = rnd() % 16;

    if (k < 8) {
        long double v = some[rnd() % (sizeof(some) / sizeof(some[0]))];

        if (k & 1) {
            v *= 1.0L + (long double)(rnd() & 0xFFFF) / 65536.0L;
        }
        if (k & 2) {
            v = -v;
        }
        memcpy(p, &v, 10);
        return;
    }
    switch (k) {
    case 8:  /* a normal number of any size */
        mant |= (uint64_t)1 << 63;
        if ((se & 0x7FFF) == 0x7FFF || !(se & 0x7FFF)) {
            se ^= 0x1234;
        }
        break;
    case 9:  /* near one */
        mant |= (uint64_t)1 << 63;
        se = (uint16_t)((se & 0x8000) | (0x3FF0 + (se & 0x1F)));
        break;
    case 10: /* an infinity */
        mant = (uint64_t)1 << 63;
        se |= 0x7FFF;
        break;
    case 11: /* a quiet NaN */
        mant |= (uint64_t)3 << 62;
        se |= 0x7FFF;
        break;
    case 12: /* a signalling one */
        mant = (mant & ~((uint64_t)1 << 62)) | ((uint64_t)1 << 63) | 1;
        se |= 0x7FFF;
        break;
    case 13: /* a denormal */
        mant &= ~((uint64_t)1 << 63);
        se &= 0x8000;
        break;
    case 14: /* a zero */
        mant = 0;
        se &= 0x8000;
        break;
    default: /* anything, the encodings no number has among them */
        break;
    }
    memcpy(p, &mant, 8);
    memcpy(p + 8, &se, 2);
}

static uint32_t rnd_f32(void)
{
    static const float some[] = { 0.0f, 1.0f, -1.0f, 0.5f, 2.0f, 3.5f, 100.0f,
                                  -0.25f, 1e10f, 1e-10f, 65535.0f, 1e38f,
                                  1e-38f, 16777216.0f, -2147483648.0f,
                                  0.1f };
    uint32_t k = rnd() % 16, v;
    float f;

    switch (k) {
    case 0:
        return 0x7F800000u | (rnd() & 0x80000000u);          /* infinity */
    case 1:
        return 0x7FC00000u | (rnd() & 0x803FFFFFu);          /* quiet NaN */
    case 2:
        return 0x7F800001u | (rnd() & 0x803FFFFFu & ~0x400000u);
    case 3:
        return rnd() & 0x807FFFFFu;                          /* denormal */
    case 4:
        return rnd();
    default:
        f = some[rnd() % (sizeof(some) / sizeof(some[0]))];
        if (k & 1) {
            f *= 1.0f + (float)(rnd() & 0xFFF) / 4096.0f;
        }
        if (k & 2) {
            f = -f;
        }
        memcpy(&v, &f, 4);
        return v;
    }
}

static uint64_t rnd_f64(void)
{
    uint32_t k = rnd() % 12;
    uint64_t v = ((uint64_t)rnd() << 32) | rnd();
    double d;

    switch (k) {
    case 0:
        return 0x7FF0000000000000ull | (v & 0x8000000000000000ull);
    case 1:
        return 0x7FF8000000000000ull | v;
    case 2:
        return (v & 0x800FFFFFFFFFFFFFull) | 0x7FF0000000000001ull;
    case 3:
        return v & 0x800FFFFFFFFFFFFFull;
    case 4:
        return v;
    default:
        d = (double)(int32_t)rnd() / (double)(1u << (rnd() & 31));
        if (k & 1) {
            d *= 1e30;
        }
        memcpy(&v, &d, 8);
        return v;
    }
}

/* The floating-point state a case starts from, as FXRSTOR takes it: every
 * exception masked (a block is not run otherwise), the rest anything */
static void rnd_fx(uint8_t *img, int daz)
{
    static const uint8_t depths[] = { 0, 1, 2, 2, 3, 4, 5, 7, 8, 8 };
    static const uint16_t pcs[] = { 0x000, 0x200, 0x300 };
    unsigned top = rnd() & 7, depth = depths[rnd() % sizeof(depths)], i;
    uint16_t fcw, fsw, ftw = 0;
    uint32_t mxcsr;

    memset(img, 0, 512);
    fcw = (uint16_t)(0x007F | pcs[rnd() % 3] | ((rnd() & 3) << 10));
    fsw = (uint16_t)((top << 11) | (rnd() & 0x4700) | (rnd() & rnd() & 0x7F));
    for (i = 0; i < depth; i++) {
        ftw |= (uint16_t)(1u << ((top + i) & 7));
    }
    mxcsr = 0x1F80 | ((rnd() & 3) << 13) | (rnd() & rnd() & 0x3F);
    if ((rnd() & 3) == 0) {
        mxcsr |= 0x8000;
    }
    if (daz && (rnd() & 3) == 0) {
        mxcsr |= 0x40;
    }
    memcpy(img + XD_FX_FCW, &fcw, 2);
    memcpy(img + XD_FX_FSW, &fsw, 2);
    img[XD_FX_FTW] = (uint8_t)ftw;
    memcpy(img + XD_FX_MXCSR, &mxcsr, 4);
    for (i = 0; i < 8; i++) {
        rnd_x87(img + XD_FX_ST + 16 * i);
    }
    for (i = 0; i < 32; i++) {
        uint32_t v = rnd_f32();

        memcpy(img + XD_FX_XMM + 4 * i, &v, 4);
    }
}

/* What two FXSAVE images of the same state need not agree on: the last
 * instruction's and operand's addresses and opcode, and what a 32-bit
 * FXSAVE does not write */
static void fx_mask(uint8_t *img)
{
    unsigned i;

    memset(img + 6, 0, 18);
    memset(img + 28, 0, 4);
    for (i = 0; i < 8; i++) {
        memset(img + XD_FX_ST + 16 * i + 10, 0, 6);
    }
    memset(img + XD_FX_XMM + 128, 0, 512 - (XD_FX_XMM + 128));
}

static void fail(const XDCase *c, int iter, const char *what, uint32_t want,
                 uint32_t got)
{
    unsigned i;

    fprintf(stderr, "FAIL %s (iteration %d): %s: processor %08x, block %08x\n  bytes:",
            c->name, iter, what, want, got);
    for (i = 0; i < c->len; i++) {
        fprintf(stderr, " %02x", c->code[i]);
    }
    fprintf(stderr, "\n");
    exit(1);
}

int main(int argc, char **argv)
{
    check_imul_flag_oracle();
    XDConfig cfg;
    unsigned n, total = 0, skipped = 0, fp_total = 0, bailed = 0;
    int host_daz;
    int iters = argc > 1 ? atoi(argv[1]) : 48;
    uint64_t a;

    low = mmap((void *)(uintptr_t)LOW_BASE, LOW_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    high = mmap(HAVE_HIGH ? (void *)(uintptr_t)HIGH_BASE : NULL, HIGH_SIZE,
                PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | (HAVE_HIGH ? MAP_FIXED : 0),
                -1, 0);
    jit = mmap(NULL, 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (low == MAP_FAILED || high == MAP_FAILED || jit == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    snap_low = malloc(DATA_SIZE);
    snap_high = malloc(HIGH_SIZE);
    build_stub();

    memset(&cfg, 0, sizeof(cfg));
    cfg.off_regs = offsetof(Env, regs);
    cfg.off_eip = offsetof(Env, eip);
    cfg.off_cc_src = offsetof(Env, cc_src);
    cfg.off_cc_op = offsetof(Env, cc_op);
    cfg.off_df = offsetof(Env, df);
    cfg.off_eflags = offsetof(Env, eflags);
    cfg.off_fs_base = offsetof(Env, fs_base);
    cfg.off_budget_low = offsetof(Env, budget_low);
    cfg.off_budget_high = offsetof(Env, budget_high);
    cfg.off_budget_all = offsetof(Env, budget_low);
    cfg.off_quiet = offsetof(Env, quiet);
    cfg.cc_eflags = 0;
    cfg.quiet_reset = 8192;
    a = (uint64_t)(uintptr_t)xd_test_ret;
    cfg.tb_ret.lo = (uint32_t)a; cfg.tb_ret.hi = (uint32_t)(a >> 32);
    a = (uint64_t)(uintptr_t)test_lookup;
    cfg.lookup.lo = (uint32_t)a; cfg.lookup.hi = (uint32_t)(a >> 32);
    a = (uint64_t)(uintptr_t)test_flags_sync;
    cfg.flags_sync.lo = (uint32_t)a; cfg.flags_sync.hi = (uint32_t)(a >> 32);

    a = (uint64_t)(uintptr_t)test_moved;
    cfg.moved.lo = (uint32_t)a; cfg.moved.hi = (uint32_t)(a >> 32);

    a = (uint64_t)(uintptr_t)test_left;
    cfg.left.lo = (uint32_t)a; cfg.left.hi = (uint32_t)(a >> 32);

    cfg.off_fp_live = offsetof(Env, fp_live);
    cfg.off_fp_left = offsetof(Env, fp_left);
    cfg.off_fpip = offsetof(Env, fpip);
    cfg.off_fpdp = offsetof(Env, fpdp);
    cfg.off_fpcs = offsetof(Env, fpcs);
    cfg.off_fpds = offsetof(Env, fpds);
    cfg.off_seg_sel = offsetof(Env, sel);
    cfg.seg_stride = 4;
    cfg.avx = __builtin_cpu_supports("avx");
    a = (uint64_t)(uintptr_t)&fp_area;
    cfg.fp_area.lo = (uint32_t)a; cfg.fp_area.hi = (uint32_t)(a >> 32);
    a = (uint64_t)(uintptr_t)test_fp_fill;
    cfg.fp_fill.lo = (uint32_t)a; cfg.fp_fill.hi = (uint32_t)(a >> 32);
    a = (uint64_t)(uintptr_t)test_fp_spill;
    cfg.fp_spill.lo = (uint32_t)a; cfg.fp_spill.hi = (uint32_t)(a >> 32);
    a = (uint64_t)(uintptr_t)xd_test_bail;
    cfg.bail.lo = (uint32_t)a; cfg.bail.hi = (uint32_t)(a >> 32);
    a = (uint64_t)(uintptr_t)test_fp_call;
    cfg.fp_call.lo = (uint32_t)a; cfg.fp_call.hi = (uint32_t)(a >> 32);
    {
        /* whether the host has MXCSR's denormals-are-zeros bit */
        static uint8_t probe[512] __attribute__((aligned(16)));
        uint32_t mask, mx = 0x1F80;

        __asm__ volatile("fxsave %0" : "=m" (probe));
        memcpy(&mask, probe + 28, 4);
        host_daz = (mask & 0x40) != 0;
        memcpy((void *)(uintptr_t)FX_MXCSR, &mx, 4);
    }

    /* computed jumps: a table that knows the taken pad alone, as a block
     * that stores the state back and leaves */
    ret_table[0] = (uint64_t)7 << 32;
    ret_words[0] = (uint64_t)9 << 32;
    a = (uint64_t)(uintptr_t)&ret_table[1];
    cfg.ret_cache.lo = (uint32_t)a; cfg.ret_cache.hi = (uint32_t)(a >> 32);
    cfg.ret_cache_bits = 4;

    /* tb_ret must be within 2 GiB of the code: put the code near it */
    munmap(jit, 0x10000);
    jit = mmap((void *)(((uintptr_t)xd_test_ret + 0x10000000u) & ~(uintptr_t)0xFFFF),
               0x10000, PROT_READ | PROT_WRITE | PROT_EXEC,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (jit == MAP_FAILED) {
        perror("mmap jit");
        return 2;
    }

    {
        XDAddr at;
        uint8_t *p = jit + 0x9000;
        int32_t rel;

        at.lo = (uint32_t)(uintptr_t)(jit + 0x8000);
        at.hi = (uint32_t)((uint64_t)(uintptr_t)(jit + 0x8000) >> 32);
        if (xd_emit_thunks(&cfg, jit + 0x8000, at) > XD_THUNKS_SIZE) {
            fprintf(stderr, "FAIL: the thunks are larger than XD_THUNKS_SIZE\n");
            return 1;
        }
        /* A block's third way in: the flags and RAX are aside.
         * add al, 0x7F; sahf; mov rax, r8;
         * mov dword [r14 + eip], PAD_TAKEN; call spill; jmp xd_test_ret0 */
        *p++ = 0x04; *p++ = 0x7F; *p++ = 0x9E;
        *p++ = 0x4C; *p++ = 0x89; *p++ = 0xC0;
        *p++ = 0x41; *p++ = 0xC7; *p++ = 0x46; *p++ = offsetof(Env, eip);
        put32(&p, PAD_TAKEN);
        *p++ = 0xE8;
        rel = (int32_t)((jit + 0x8000 + (cfg.spill.lo - at.lo)) - (p + 4));
        put32(&p, (uint32_t)rel);
        *p++ = 0xE9;
        rel = (int32_t)((uint8_t *)xd_test_ret0 - (p + 4));
        put32(&p, (uint32_t)rel);
        ret_table[1 + 2 * XD_RET_INDEX(PAD_TAKEN, 0, 4)] =
            PAD_TAKEN | ((uint64_t)7 << 32);
        ret_table[2 + 2 * XD_RET_INDEX(PAD_TAKEN, 0, 4)] =
            (uint64_t)(uintptr_t)(jit + 0x9000);
    }

#ifdef XD_LIGHT
    if (test_light(&cfg, jit + 0xA000)) {
        return 1;
    }
#endif

    for (n = 0; n < sizeof(xd_cases) / sizeof(xd_cases[0]); n++) {
        const XDCase *c = &xd_cases[n];
        State32 *s = (State32 *)(uintptr_t)STATE;
        int it;

        if (c->profile == 'h' && !HAVE_HIGH) {
            continue;
        }

        for (it = 0; it < iters; it++) {
            XDBlock b;
            Env env;
            State32 init;
            uint8_t *code = (uint8_t *)(uintptr_t)CODE_PC;
            uint32_t expect_eip;
            unsigned r, i, ran;
            int got, tail, fpdata = c->profile == 'f' || c->profile == 'a';
            uint64_t ret;
            uint16_t cw0, cw1;
            uint32_t mx0, mx1;

            /* the case, then a jump to the end for what falls through */
            memset(code, 0xCC, 0x400);
            memcpy(code, c->code, c->len);
            code[c->len] = 0xE9;
            {
                uint32_t rel = s->end_eip - (CODE_PC + c->len + 5);
                memcpy(code + c->len + 1, &rel, 4);
            }

            for (i = 0; i < DATA_SIZE; i += 4) {
                uint32_t v = rnd_val();
                memcpy((uint8_t *)(uintptr_t)DATA + i, &v, 4);
            }
            if (fpdata) {
                /* what the cases load: singles, doubles, 80-bit values,
                 * small integers, or anything at all */
                uint8_t *dp = (uint8_t *)(uintptr_t)DATA;

                switch (it % 5) {
                case 0:
                    for (i = 0; i < DATA_SIZE; i += 4) {
                        uint32_t v = rnd_f32();
                        memcpy(dp + i, &v, 4);
                    }
                    break;
                case 1:
                    for (i = 0; i < DATA_SIZE; i += 8) {
                        uint64_t v = rnd_f64();
                        memcpy(dp + i, &v, 8);
                    }
                    break;
                case 2:
                    for (i = 0; i < DATA_SIZE; i += 16) {
                        rnd_x87(dp + i);
                    }
                    break;
                case 3:
                    for (i = 0; i < DATA_SIZE; i += 4) {
                        int32_t v = (int32_t)(rnd() % 2001) - 1000;
                        if (rnd() & 1) {
                            v &= 0xFFFF;
                        }
                        memcpy(dp + i, &v, 4);
                    }
                    break;
                default:
                    break;
                }
            }
            rnd_fx(fx_init, host_daz);
            memcpy((void *)(uintptr_t)FX_IN, fx_init, 512);
            for (i = 0; i < HIGH_SIZE; i += 4) {
                uint32_t v = rnd_val();
                memcpy(high + i, &v, 4);
            }
            for (r = 0; r < 8; r++) {
                init.regs[r] = rnd_val();
            }
            if (c->profile == 'a') {
                /* the same, on 16-byte boundaries: MOVAPS and its like */
                init.regs[3] = DATA + 0x800 + (rnd() & 0x1F0);
                init.regs[5] = DATA + 0x1000 + (rnd() & 0x1F0);
                init.regs[6] = DATA + 0x1800 + (rnd() & 0x1F0);
                init.regs[7] = DATA + 0x2000 + (rnd() & 0x1F0);
                init.regs[0] = rnd() & 0x70;
                init.regs[1] = rnd() & 0x30;
                init.regs[2] = rnd() & 0x30;
            } else if (c->profile == 'm' || c->profile == 'f') {
                /* pointers in EBX, EBP, ESI, EDI; small counts in the rest */
                init.regs[3] = DATA + 0x800 + (rnd() & 0x1FC);
                init.regs[5] = DATA + 0x1000 + (rnd() & 0x1FC);
                init.regs[6] = DATA + 0x1800 + (rnd() & 0x1FF);
                init.regs[7] = DATA + 0x2000 + (rnd() & 0x1FF);
                init.regs[0] = rnd() & 0x1F;
                init.regs[1] = rnd() & 0x1F;
                init.regs[2] = rnd() & 0x1F;
            } else if (c->profile == 'h') {
                init.regs[3] = HIGH_BASE + 0x800 + (rnd() & 0x1FC);
                init.regs[0] = rnd() & 0x1F;
            } else if (c->profile == 't') {
                /* a pointer to the taken pad, and one to that */
                init.regs[0] = PAD_TAKEN;
                init.regs[3] = DATA + 0x800;
                memcpy((void *)(uintptr_t)(DATA + 0x800), &init.regs[0], 4);
            }
            init.regs[4] = STACK_TOP - (rnd() & (c->profile == 'a' ? 0xF0
                                                                   : 0xFC));
            if (c->profile == 't') {
                uint32_t v = PAD_TAKEN;
                memcpy((void *)(uintptr_t)init.regs[4], &v, 4);
            }
            init.eflags = 0x202 | (rnd() & FLAGS);
            init.landed = 0;
            memcpy(snap_low, (void *)(uintptr_t)DATA, DATA_SIZE);
            memcpy(snap_high, high, HIGH_SIZE);

            /* the block */
            memset(&b, 0, sizeof(b));
            b.code = code;
            b.pc = CODE_PC;
            /* (with the jump after the case: a block is one to its end) */
            b.code_len = c->len + 5;
            b.max_insns = XD_MAX_INSNS;
            b.use_budget = 1;
            b.irq_check = 1;
            b.quiet = 1;
            b.same_page_only = 1;
            b.pc_guard = (it >> 1) & 1;
            b.ret_cache = (it >> 2) & 1;
            b.tb.lo = 0x1000;
            b.fp = XD_FP_X87 | XD_FP_SSE;
            b.out = jit;
            b.out_addr.lo = (uint32_t)(uintptr_t)jit;
            b.out_addr.hi = (uint32_t)((uint64_t)(uintptr_t)jit >> 32);
            got = xd_translate(&cfg, &b);
            if (c->insns == 0 && got == 0) {
                skipped++;
                break; /* a case the translator must refuse */
            }
            if (got && b.out_len > XD_CODE_BOUND(XD_MAX_INSNS)) {
                fail(c, it, "the size of the block's code",
                     XD_CODE_BOUND(XD_MAX_INSNS), b.out_len);
            }
            /* the case, and the jump after it unless the case's last
             * instruction ends the block itself */
            tail = got == (int)c->insns + 1 && b.guest_len == (unsigned)c->len + 5u;
            if (!tail && (b.guest_len != c->len || got != (int)c->insns)) {
                fail(c, it, "instructions taken", c->insns, (uint32_t)got);
            }
            ran = c->insns + (unsigned)tail;

            memset(&env, 0, sizeof(env));
            memcpy(env.regs, init.regs, sizeof(env.regs));
            env.budget_low = 1000;
            env.eip = CODE_PC;
            env.df = 1;
            env.sel[0] = 0x18;
            env.sel[1] = 0x08;
            env.sel[2] = 0x28;
            env.sel[3] = 0x10;
            env.sel[4] = 0x30;
            fp_fills = fp_spills = 0;
            fp_refuse = b.has_fp && it % 16 == 5;
            if (it & 1) {
                /* flags the block has to ask for (flags_sync) */
                env.cc_op = 5;
                env.cc_src = (init.eflags & FLAGS) ^ 0x80000000u;
            } else {
                env.cc_src = init.eflags & FLAGS;
            }
            if (it % 8 == 7) {
                /* Asked to leave, by the budget or by a request: no
                 * instruction ran, and the state is as it was, flags
                 * included */
                if (it & 8) {
                    env.budget_low = (uint16_t)(ran - 1);
                } else {
                    env.budget_high = -1;
                }
                ret = xd_test_enter(&env, jit);
                if (ret != (0x1000 | 3)) {
                    fail(c, it, "exit value when asked to leave", 0x1003,
                         (uint32_t)ret);
                }
                for (r = 0; r < 8; r++) {
                    if (env.regs[r] != init.regs[r]) {
                        fail(c, it, "a register when asked to leave",
                             init.regs[r], env.regs[r]);
                    }
                }
                if (env.cc_op != 0 || env.cc_src != (init.eflags & FLAGS)) {
                    fail(c, it, "flags when asked to leave",
                         init.eflags & FLAGS, env.cc_src);
                }
                if (env.eip != CODE_PC) {
                    fail(c, it, "EIP when asked to leave", CODE_PC, env.eip);
                }
                if (env.budget_low != ((it & 8) ? ran - 1 : 1000)) {
                    fail(c, it, "budget when asked to leave", 0,
                         env.budget_low);
                }
                if (memcmp(snap_low, (void *)(uintptr_t)DATA, DATA_SIZE) ||
                    memcmp(snap_high, high, HIGH_SIZE)) {
                    fail(c, it, "memory when asked to leave", 0, 1);
                }
                total++;
                continue;
            }
            __asm__ volatile("fnstcw %0\n\tstmxcsr %1" : "=m" (cw0), "=m" (mx0));
            ret = xd_test_enter(&env, jit);
            __asm__ volatile("fnstcw %0\n\tstmxcsr %1" : "=m" (cw1), "=m" (mx1));
            if (cw0 != cw1 || mx0 != mx1) {
                fail(c, it, "the host's own control words after the block",
                     cw0 | (mx0 << 16), cw1 | (mx1 << 16));
            }
            if (env.fp_live || fp_spills != fp_fills) {
                fail(c, it, "the floating-point state left in the host",
                     fp_fills, fp_spills);
            }
            if (env.fp_left != fp_spills) {
                fail(c, it, "whether the state was the host's when left",
                     fp_spills, env.fp_left);
            }
            if (fp_fills != (b.has_fp && !fp_refuse ? 1u : 0u)) {
                fail(c, it, "the times the floating-point state was loaded",
                     b.has_fp, fp_fills);
            }
            if (fp_refuse) {
                /* The floating-point state may not be the host's: the
                 * block leaves before its first instruction, for whoever
                 * runs it another way */
                if (ret != 0x7777) {
                    fail(c, it, "exit value when not allowed the "
                         "floating-point state", 0x7777, (uint32_t)ret);
                }
                for (r = 0; r < 8; r++) {
                    if (env.regs[r] != init.regs[r]) {
                        fail(c, it, "a register when not allowed",
                             init.regs[r], env.regs[r]);
                    }
                }
                if (env.cc_op != 0 || env.cc_src != (init.eflags & FLAGS) ||
                    env.eip != CODE_PC || env.budget_low != 1000) {
                    fail(c, it, "flags, EIP or budget when not allowed",
                         init.eflags & FLAGS, env.cc_src);
                }
                if (memcmp(snap_low, (void *)(uintptr_t)DATA, DATA_SIZE) ||
                    memcmp(snap_high, high, HIGH_SIZE)) {
                    fail(c, it, "memory when not allowed", 0, 1);
                }
                total++;
                continue;
            }
            if (ret == 0x7777) {
                /* FLDCW of a control word a block does not load (the
                 * cases' are mostly such: whatever is in memory): left at
                 * that instruction, as the cases after the loop check */
                if (!c->leaves || env.eip < CODE_PC ||
                    env.eip >= CODE_PC + c->len) {
                    fail(c, it, "an instruction the block did not run",
                         CODE_PC, env.eip);
                }
                bailed++;
                continue;
            }
            if (env.cc_op != 0) {
                fail(c, it, "cc_op", 0, env.cc_op);
            }
            /* (REP MOVS and REP STOS: an instruction an iteration too) */
            if (env.budget_low != 1000 - ran - c->rep * init.regs[1]) {
                fail(c, it, "budget", 1000 - ran - c->rep * init.regs[1],
                     env.budget_low);
            }
            if (env.eflags) {
                fail(c, it, "RF", 0, env.eflags);
            }
            /* its memory, then the processor's run from the same start */
            {
                uint8_t *m1 = malloc(DATA_SIZE);
                uint8_t *h1 = malloc(HIGH_SIZE);

                memcpy(m1, (void *)(uintptr_t)DATA, DATA_SIZE);
                memcpy(h1, high, HIGH_SIZE);
                memcpy((void *)(uintptr_t)DATA, snap_low, DATA_SIZE);
                memcpy(high, snap_high, HIGH_SIZE);
                *s = init;
                s->end_eip = (uint32_t)(PAD_TAKEN + 10);
                run32();
                for (r = 0; r < 8; r++) {
                    if (s->regs[r] != env.regs[r]) {
                        static const char *const names[8] = {
                            "EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI"
                        };
                        fail(c, it, names[r], s->regs[r], env.regs[r]);
                    }
                }
                if (!flags_equal(s->eflags, env.cc_src, c->flags_mask)) {
                    fail(c, it, "flags", s->eflags & FLAGS, env.cc_src);
                }
                if (((s->eflags >> 10) & 1) != (env.df == 1 ? 0u : 1u)) {
                    fail(c, it, "DF", (s->eflags >> 10) & 1, (uint32_t)env.df);
                }
                expect_eip = s->landed ? PAD_TAKEN
                             : tail ? PAD_TAKEN + 10 : CODE_PC + c->len;
                if (expect_eip != env.eip) {
                    fail(c, it, "EIP", expect_eip, env.eip);
                }
                if (memcmp(m1, (void *)(uintptr_t)DATA, DATA_SIZE)) {
                    for (i = 0; i < DATA_SIZE; i++) {
                        if (m1[i] != ((uint8_t *)(uintptr_t)DATA)[i]) {
                            break;
                        }
                    }
                    fail(c, it, "memory at", DATA + i, m1[i]);
                }
                if (memcmp(h1, high, HIGH_SIZE)) {
                    fail(c, it, "high memory", 0, 1);
                }
                if (b.has_fp) {
                    uint8_t want[512];

                    memcpy(want, (void *)(uintptr_t)FX_OUT, 512);
                    fx_mask(want);
                    fx_mask(fx_block);
                    if (memcmp(want, fx_block, 512)) {
                        for (i = 0; want[i] == fx_block[i]; i++) {
                        }
                        fprintf(stderr, "floating-point state, byte %u of "
                                "the FXSAVE image (control word %02x%02x, "
                                "status %02x%02x, tags %02x at the start)\n",
                                i, fx_init[1], fx_init[0], fx_init[3],
                                fx_init[2], fx_init[4]);
                        fail(c, it, "floating-point state", want[i],
                             fx_block[i]);
                    }
                    fp_total++;
                }
                /* the processor's run may have set DF: clear it for C */
                __asm__ volatile("cld");
                free(m1);
                free(h1);
            }
            total++;
        }
    }
    /* A block that leaves XD_LEAVES times by a way out nobody patched
     * says so once (and by the computed jumps' lookup, which counts those
     * itself, never) */
    {
        static const uint8_t jump[] = { 0x40, 0xEB, 0x00 }; /* inc eax; jmp */
        uint8_t *code = (uint8_t *)(uintptr_t)CODE_PC;
        XDBlock b;
        Env env;
        int k;

        memcpy(code, jump, sizeof(jump));
        memset(&b, 0, sizeof(b));
        b.code = code;
        b.pc = CODE_PC;
        b.code_len = sizeof(jump);
        b.max_insns = XD_MAX_INSNS;
        b.use_budget = 1;
        b.irq_check = 1;
        b.same_page_only = 1;
        b.tb.lo = 0x1000;
        b.out = jit;
        b.out_addr.lo = (uint32_t)(uintptr_t)jit;
        b.out_addr.hi = (uint32_t)((uint64_t)(uintptr_t)jit >> 32);
        if (xd_translate(&cfg, &b) != 2) {
            fprintf(stderr, "FAIL: the block of the leave count\n");
            return 1;
        }
        memset(&env, 0, sizeof(env));
        env.df = 1;
        left_calls = 0;
        for (k = 1; k <= XD_LEAVES + 8; k++) {
            env.budget_low = 1000;
            xd_test_enter(&env, jit);
            if (left_calls != (k >= XD_LEAVES ? 1ul : 0ul) ||
                env.regs[0] != (uint32_t)k) {
                fprintf(stderr, "FAIL: the leave count after %d runs: said "
                        "%lu times, EAX %u\n", k, left_calls, env.regs[0]);
                return 1;
            }
        }
    }
    /* A computed jump to a block that is not the translator's: found in
     * the table's second half XD_LEAVES - 1 times, then the lookup's */
    {
        static const uint8_t ret[] = { 0xC3 };
        uint8_t *code = (uint8_t *)(uintptr_t)CODE_PC;
        uint32_t to = PAD_TAKEN + 0x23;
        uint64_t *half = &ret_table[1 + 2 * (16 + XD_RET_INDEX(to, 0, 4))];
        XDBlock b;
        Env env;
        int k;

        memcpy(code, ret, sizeof(ret));
        memset(&b, 0, sizeof(b));
        b.code = code;
        b.pc = CODE_PC;
        b.code_len = sizeof(ret);
        b.max_insns = XD_MAX_INSNS;
        b.use_budget = 1;
        b.irq_check = 1;
        b.same_page_only = 1;
        b.ret_cache = 1;
        b.tb.lo = 0x1000;
        b.out = jit;
        b.out_addr.lo = (uint32_t)(uintptr_t)jit;
        b.out_addr.hi = (uint32_t)((uint64_t)(uintptr_t)jit >> 32);
        if (xd_translate(&cfg, &b) != 1) {
            fprintf(stderr, "FAIL: the block of the return\n");
            return 1;
        }
        half[0] = to | ((uint64_t)9 << 32);
        half[1] = (uint64_t)(uintptr_t)xd_test_ret1;
        for (k = 1; k <= XD_LEAVES + 4; k++) {
            uint64_t by;

            memset(&env, 0, sizeof(env));
            env.df = 1;
            env.regs[4] = STACK_TOP - 0x100;
            env.budget_low = 1000;
            *(uint32_t *)(uintptr_t)(STACK_TOP - 0x100) = to;
            by = xd_test_enter(&env, jit);
            if (by != (k < XD_LEAVES ? 1u : 0u) || env.eip != to ||
                env.regs[4] != STACK_TOP - 0xFC || env.budget_low != 999) {
                fprintf(stderr, "FAIL: return %d to the other translator's "
                        "block: by %lu, EIP %x, ESP %x, budget %u\n", k,
                        (unsigned long)by, env.eip, env.regs[4],
                        env.budget_low);
                return 1;
            }
        }
        half[0] = 0;
    }
    /* A delay loop (xd_countdown): however the budget cuts it up, the
     * count, EAX, the flags and the instructions paid for are the
     * processor's after as many iterations */
    {
        static const uint32_t counts[] = { 1, 2, 3, 16, 400, 0x80000001u,
                                           0x7FFFFFFFu, 0x10000 };
        static const uint16_t budgets[] = { 3, 4, 7, 8, 9, 100, 1601, 65535 };
        uint8_t *code = (uint8_t *)(uintptr_t)CODE_PC;
        unsigned ci, bi, d, cf;

        for (d = 0; d <= 8; d += 8) {
            const uint8_t loop[] = { 0x8B, 0x44, 0x24, (uint8_t)d, 0x48,
                                     0x89, 0x44, 0x24, (uint8_t)d, 0x75,
                                     0xF5 };
            XDBlock b;

            memcpy(code, loop, sizeof(loop));
            memset(&b, 0, sizeof(b));
            b.code = code;
            b.pc = CODE_PC;
            b.code_len = sizeof(loop);
            b.max_insns = XD_MAX_INSNS;
            b.use_budget = 1;
            b.irq_check = 1;
            b.same_page_only = 1;
            b.tb.lo = 0x1000;
            b.out = jit;
            b.out_addr.lo = (uint32_t)(uintptr_t)jit;
            b.out_addr.hi = (uint32_t)((uint64_t)(uintptr_t)jit >> 32);
            if (xd_translate(&cfg, &b) != 4) {
                fprintf(stderr, "FAIL: the delay loop's block\n");
                return 1;
            }
            for (ci = 0; ci < sizeof(counts) / sizeof(counts[0]); ci++)
            for (bi = 0; bi < sizeof(budgets) / sizeof(budgets[0]); bi++)
            for (cf = 0; cf < 2; cf++) {
                uint32_t *slot = (uint32_t *)(uintptr_t)(STACK_TOP - 0x100 + d);
                uint32_t left = counts[ci];
                uint64_t paid = 0, want;
                unsigned runs = 0;
                Env env;

                /* (the long counts: only as far as a few budgets go) */
                want = left > 0x100000 ? 0 : (uint64_t)left * 4;
                memset(&env, 0, sizeof(env));
                env.df = 1;
                env.regs[4] = STACK_TOP - 0x100;
                env.regs[0] = 0x12345678;
                env.cc_src = cf | 0x880; /* SF and OF: the loop's own later */
                env.eip = CODE_PC;
                *slot = left;
                while (env.eip == CODE_PC && runs++ < 40) {
                    uint16_t before = budgets[bi];
                    uint32_t was = *slot, done, f;

                    env.budget_low = before;
                    xd_test_enter(&env, jit);
                    done = (uint16_t)(before - env.budget_low);
                    paid += done;
                    if (done % 4 || *slot != was - done / 4 ||
                        (done && env.regs[0] != *slot) ||
                        (!done && before >= 4)) {
                        fprintf(stderr, "FAIL: the delay loop (count %u, "
                                "budget %u): %u instructions took the "
                                "count from %u to %u, EAX %u\n", counts[ci],
                                budgets[bi], done, was, *slot, env.regs[0]);
                        return 1;
                    }
                    /* the flags of the last DEC, by the processor */
                    if (done) {
                        uint32_t v = *slot + 1;
                        unsigned long fl;

                        __asm__ volatile("bt $0, %[c]\n\tdecl %[v]\n\t"
                                         "pushfq\n\tpop %[fl]"
                                         : [v] "+r" (v), [fl] "=&r" (fl)
                                         : [c] "r" (cf) : "cc");
                        f = (uint32_t)fl & FLAGS;
                        if (env.cc_src != f) {
                            fprintf(stderr, "FAIL: the delay loop's flags "
                                    "at count %u: %x, the processor's %x\n",
                                    *slot, env.cc_src, f);
                            return 1;
                        }
                    }
                    if ((env.eip == CODE_PC) != (*slot != 0)) {
                        fprintf(stderr, "FAIL: the delay loop left at "
                                "count %u for %x\n", *slot, env.eip);
                        return 1;
                    }
                }
                if (counts[ci] == 400 && budgets[bi] >= 1600 && runs != 1) {
                    fprintf(stderr, "FAIL: the delay loop of 400 took %u "
                            "runs with a budget of %u\n", runs, budgets[bi]);
                    return 1;
                }
                if (want && budgets[bi] >= 4 && runs <= 40 && paid != want) {
                    fprintf(stderr, "FAIL: the delay loop of %u took %lu "
                            "instructions\n", counts[ci], (unsigned long)paid);
                    return 1;
                }
            }
        }
    }
    /* The last x87 instruction's address and its operand's, as FNSTENV
     * tells them: stored by the block for the last of its instructions
     * that sets each */
    {
        static const uint8_t ds[] = { 0xD9, 0x43, 0x08,     /* fld dword [ebx+8] */
                                      0xD8, 0xC1,           /* fadd st0, st1 */
                                      0xD9, 0x3E,           /* fnstcw [esi] */
                                      0xEB, 0x00 };
        static const uint8_t ss[] = { 0xD9, 0xE8,           /* fld1 */
                                      0xD8, 0x4D, 0xF8,     /* fmul dword [ebp-8] */
                                      0x40,                 /* inc eax */
                                      0xEB, 0x00 };
        XDBlock b;
        Env env;

        MUST(small_block(&cfg, &b, ds, sizeof(ds), jit) == 4, "the FIP block");
        small_env(&env);
        xd_test_enter(&env, jit);
        MUST(env.fpip == CODE_PC + 3 && env.fpcs == 0x08 &&
             env.fpdp == DATA + 0x808 && env.fpds == 0x10 && fp_fills == 1 &&
             fp_spills == 1, "FIP and FDP after an x87 load");
        MUST(small_block(&cfg, &b, ss, sizeof(ss), jit) == 4, "the FDP block");
        small_env(&env);
        xd_test_enter(&env, jit);
        MUST(env.fpip == CODE_PC + 2 && env.fpdp == DATA + 0x1000 - 8 &&
             env.fpds == 0x28, "FDP of an operand in the stack segment");
    }
    /* FLDCW: a new rounding mode is loaded; a new precision is not, and
     * the block is left at the instruction with what ran before it */
    {
        static const uint8_t code[] = { 0xD9, 0xE8,         /* fld1 */
                                        0xD9, 0x2B,         /* fldcw [ebx] */
                                        0xD9, 0xE8,         /* fld1 */
                                        0xEB, 0x00 };
        XDBlock b;
        Env env;
        uint64_t ret;
        uint16_t cw;

        MUST(small_block(&cfg, &b, code, sizeof(code), jit) == 4,
             "the FLDCW block");
        small_env(&env);
        cw = 0x0F7F;
        memcpy((void *)(uintptr_t)(DATA + 0x800), &cw, 2);
        ret = xd_test_enter(&env, jit);
        MUST(ret != 0x7777 && fx_block[0] == 0x7F && fx_block[1] == 0x0F &&
             fx_block[XD_FX_FTW] == 0xC0 && env.budget_low == 996,
             "FLDCW of a rounding mode");
        small_env(&env);
        cw = 0x007F;
        memcpy((void *)(uintptr_t)(DATA + 0x800), &cw, 2);
        ret = xd_test_enter(&env, jit);
        MUST(ret == 0x7777 && env.eip == CODE_PC + 2 && fx_block[1] == 0x03 &&
             fx_block[XD_FX_FTW] == 0x80 && env.budget_low == 999 &&
             fp_spills == 1 && !env.fp_live, "FLDCW of a precision");
        small_env(&env);
        cw = 0x037E;
        memcpy((void *)(uintptr_t)(DATA + 0x800), &cw, 2);
        ret = xd_test_enter(&env, jit);
        MUST(ret == 0x7777 && env.eip == CODE_PC + 2,
             "FLDCW that unmasks an exception");
    }
    /* An instruction the caller computes (FSIN here), called from the
     * block: the floating-point state through the image and back, the
     * registers and the flags as they were */
    {
        static const uint8_t code[] = { 0xD9, 0xE8,         /* fld1 */
                                        0x39, 0xC8,         /* cmp eax, ecx */
                                        0xD9, 0xFE,         /* fsin */
                                        0x83, 0xD2, 0x00,   /* adc edx, 0 */
                                        0xDB, 0x3E,         /* fstp tword [esi] */
                                        0xEB, 0x00 };
        static const uint8_t minus_one[10] = { 0, 0, 0, 0, 0, 0, 0, 0x80,
                                               0xFF, 0xBF };
        XDConfig with = cfg;
        XDBlock b;
        Env env, was;
        unsigned k, r;

        a = (uint64_t)(uintptr_t)test_fp_helper;
        with.fp_helper[6].lo = (uint32_t)a;
        with.fp_helper[6].hi = (uint32_t)(a >> 32);
        MUST(small_block(&cfg, &b, code, sizeof(code), jit) == 0,
             "FSIN with nothing to call for it");
        MUST(small_block(&with, &b, code, sizeof(code), jit) == 6,
             "the FSIN block");
        for (k = 0; k < 2; k++) {
            small_env(&env);
            env.regs[0] = k ? 5 : 7;
            env.regs[1] = 6;
            env.regs[2] = 0x1000;
            was = env;
            xd_test_enter(&env, jit);
            for (r = 0; r < 8; r++) {
                MUST(env.regs[r] == was.regs[r] + (r == 2 ? k : 0),
                     "the registers around a called instruction");
            }
            MUST(fp_calls == 1 && fp_fills == 1 && fp_spills == 1 &&
                 !memcmp((void *)(uintptr_t)(DATA + 0x1800), minus_one, 10) &&
                 fx_block[XD_FX_FTW] == 0, "a called instruction's result");
        }
    }
    /* REP MOVSD: the iterations the budget pays for, the rest left with
     * RF set for whoever goes on; backwards, not run at all */
    {
        static const uint8_t code[] = { 0xF3, 0xA5, 0xEB, 0x00 };
        uint32_t *from = (uint32_t *)(uintptr_t)(DATA + 0x1800);
        uint32_t *to = (uint32_t *)(uintptr_t)(DATA + 0x2000);
        XDBlock b;
        Env env;
        uint64_t ret;
        unsigned k;

        MUST(small_block(&cfg, &b, code, sizeof(code), jit) == 2,
             "the REP MOVSD block");
        for (k = 0; k < 10; k++) {
            from[k] = 0x1000 + k;
            to[k] = 0;
        }
        small_env(&env);
        env.regs[1] = 10;
        env.budget_low = 2 + 4;
        ret = xd_test_enter(&env, jit);
        MUST(ret == 0 && env.regs[1] == 6 && env.regs[6] == DATA + 0x1810 &&
             env.regs[7] == DATA + 0x2010 && env.eip == CODE_PC &&
             env.eflags == 0x10000 && env.budget_low == 2 &&
             to[3] == 0x1003 && to[4] == 0, "REP MOVSD cut by the budget");
        small_env(&env);
        env.regs[1] = 10;
        ret = xd_test_enter(&env, jit);
        MUST(env.regs[1] == 0 && env.regs[6] == DATA + 0x1828 &&
             env.eflags == 0 && env.budget_low == 1000 - 2 - 10 &&
             to[9] == 0x1009 && env.eip == CODE_PC + 4, "REP MOVSD");
        small_env(&env);
        env.regs[1] = 10;
        env.df = (uint32_t)-1;
        ret = xd_test_enter(&env, jit);
        MUST(ret == 0x7777 && env.regs[1] == 10 && env.eip == CODE_PC &&
             env.regs[6] == DATA + 0x1800 && env.budget_low == 1000,
             "REP MOVSD backwards");
    }
    /* A fault inside REP MOVS or REP STOS: the guest's registers out of
     * the host's */
    {
        static const uint8_t movs[] = { 0xF3, 0x66, 0xA5 };
        static const uint8_t stos[] = { 0xF3, 0xAA };
        static const uint8_t other[] = { 0xF3, 0x0F, 0x10, 0xC1 };
        XDAddr base;
        xd_reg64 g[16];
        unsigned k;

        base.lo = 0x40000000u;
        base.hi = 0x7F;
        for (k = 0; k < 16; k++) {
            g[k] = 0x100 + k;
        }
        g[1] = 3;
        g[6] = ((xd_reg64)0x7F << 32) + 0x40000000u + 0x12345678u;
        g[7] = ((xd_reg64)0x7F << 32) + 0x40000000u + 0xFFFFFFF0u;
        g[10] = 5;
        g[15] = 100;
        MUST(xd_fault_fix(movs, g, base) == 1 && g[6] == 0x12345678u &&
             g[7] == 0xFFFFFFF0u && g[1] == 8 && g[15] == 103 && g[0] == 0x100,
             "the registers of a fault in REP MOVSW");
        g[7] += ((xd_reg64)0x7F << 32) + 0x40000000u;
        MUST(xd_fault_fix(stos, g, base) == 1 && g[6] == 0x12345678u &&
             g[7] == 0xFFFFFFF0u, "the registers of a fault in REP STOSB");
        MUST(xd_fault_fix(other, g, base) == 0 && g[1] == 13,
             "a fault in another instruction");
    }
    /* A block that comes to an instruction the translator does not take
     * is not taken - unless it is floating-point code so far, which ends
     * before the instruction */
    {
        static const uint8_t two[] = { 0xD9, 0xE8, 0xD9, 0xEE,
                                       0x0F, 0xA2 };       /* ... cpuid */
        static const uint8_t three[] = { 0xD9, 0xE8, 0xD9, 0xEE, 0xDE, 0xC1,
                                         0x0F, 0xA2 };
        XDBlock b;
        Env env;

        MUST(small_block(&cfg, &b, two, sizeof(two), jit) == 0,
             "two x87 instructions before CPUID");
        MUST(small_block(&cfg, &b, three, sizeof(three), jit) == 3 &&
             b.guest_len == 6, "three x87 instructions before CPUID");
        small_env(&env);
        xd_test_enter(&env, jit);
        MUST(env.eip == CODE_PC + 6 && env.budget_low == 997 &&
             fx_block[XD_FX_FTW] == 0x80 && fp_spills == 1,
             "the block that ends before CPUID");
    }
    /* One that only came to the end of its page is taken: what is there may
     * be cut, or the next instruction may start on the next page */
    {
        static const uint8_t code[] = { 0x40, 0x41, 0xB8, 0x11, 0x22 };
        static const uint8_t not_ours[] = { 0x40, 0x41, 0x0F, 0xA2 };
        XDBlock b;
        Env env;
        unsigned len;

        for (len = 2; len <= sizeof(code); len++) {
            MUST(small_block(&cfg, &b, code, len, jit) == 2 &&
                 b.guest_len == 2, "a block at the end of a page");
            small_env(&env);
            xd_test_enter(&env, jit);
            MUST(env.eip == CODE_PC + 2 && env.budget_low == 998,
                 "running a block at the end of a page");
        }
        MUST(small_block(&cfg, &b, not_ours, sizeof(not_ours), jit) == 0,
             "CPUID as the last instruction of a page");
    }
    printf("xd-translate: %u runs of %u cases match the processor (%u refused as expected); "
           "%u of them with the floating-point state, %u left at an FLDCW or a REP going backwards\n",
           total, (unsigned)(sizeof(xd_cases) / sizeof(xd_cases[0])), skipped,
           fp_total, bailed);
    return 0;
}
