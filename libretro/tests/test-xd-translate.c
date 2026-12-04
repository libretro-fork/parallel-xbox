/*
 * The x86 direct CPU core's translator against the processor itself.
 *
 * Each case is a short run of 32-bit instructions. It is executed twice
 * from the same registers, flags and memory: once as it stands, by the
 * host in 32-bit compatibility mode, and once as the block
 * xd_translate() makes of it. Registers, flags, the address execution
 * continues at and all of memory must come out the same.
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
} Env;

#define FLAGS 0x8D5u

static uint8_t *low, *high;
static uint8_t *jit;
static uint8_t *snap_low, *snap_high;
static uint64_t ret_cache[1 + 4 * 16];
static unsigned long left_calls;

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
    "  ret\n");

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
          "cc");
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
    XDConfig cfg;
    unsigned n, total = 0, skipped = 0;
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

    /* computed jumps: a table that knows the taken pad alone, as a block
     * that stores the state back and leaves */
    ret_cache[0] = (uint64_t)7 << 32;
    a = (uint64_t)(uintptr_t)&ret_cache[1];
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
        /* mov dword [r14 + eip], PAD_TAKEN; call spill; jmp xd_test_ret0 */
        *p++ = 0x41; *p++ = 0xC7; *p++ = 0x46; *p++ = offsetof(Env, eip);
        put32(&p, PAD_TAKEN);
        *p++ = 0xE8;
        rel = (int32_t)((jit + 0x8000 + (cfg.spill.lo - at.lo)) - (p + 4));
        put32(&p, (uint32_t)rel);
        *p++ = 0xE9;
        rel = (int32_t)((uint8_t *)xd_test_ret0 - (p + 4));
        put32(&p, (uint32_t)rel);
        ret_cache[1 + 2 * (PAD_TAKEN & 15)] = PAD_TAKEN | ((uint64_t)7 << 32);
        ret_cache[2 + 2 * (PAD_TAKEN & 15)] = (uint64_t)(uintptr_t)(jit + 0x9000);
    }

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
            int got, tail;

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
            for (i = 0; i < HIGH_SIZE; i += 4) {
                uint32_t v = rnd_val();
                memcpy(high + i, &v, 4);
            }
            for (r = 0; r < 8; r++) {
                init.regs[r] = rnd_val();
            }
            if (c->profile == 'm') {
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
            init.regs[4] = STACK_TOP - (rnd() & 0xFC);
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
            b.out = jit;
            b.out_addr.lo = (uint32_t)(uintptr_t)jit;
            b.out_addr.hi = (uint32_t)((uint64_t)(uintptr_t)jit >> 32);
            got = xd_translate(&cfg, &b);
            if (c->insns == 0 && got == 0) {
                skipped++;
                break; /* a case the translator must refuse */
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
                uint64_t ret;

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
            xd_test_enter(&env, jit);
            if (env.cc_op != 0) {
                fail(c, it, "cc_op", 0, env.cc_op);
            }
            if (env.budget_low != 1000 - ran) {
                fail(c, it, "budget", 1000 - ran, env.budget_low);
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
                if ((s->eflags & FLAGS) != env.cc_src) {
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
        uint64_t *half = &ret_cache[1 + 2 * (16 + (to & 15))];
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
        half[0] = to | ((uint64_t)7 << 32);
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
    printf("xd-translate: %u runs of %u cases match the processor (%u refused as expected)\n",
           total, (unsigned)(sizeof(xd_cases) / sizeof(xd_cases[0])), skipped);
    return 0;
}
