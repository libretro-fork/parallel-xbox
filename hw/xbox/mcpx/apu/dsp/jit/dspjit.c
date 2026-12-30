/*
 * DSP56300 JIT: the DSP's program, translated to host code a block at a
 * time, running on the interpreter's own state (dsp_core_t) with the
 * interpreter's own semantics (interp/dsp_cpu.c), instruction for
 * instruction and flag for flag. The translation is in the host
 * operations of host.h, which host_x86.h (x86-64) and host_a64.h
 * (AArch64) encode.
 *
 * A block is the straight-line code from a P address: the instructions
 * the translator knows (the parallel-move instructions with the data ALU
 * operations the DSP programs are made of, the register moves, the
 * address register updates) are translated to native code. Native control
 * instructions chain blocks or finish through post-processing. An unknown
 * instruction ends the block and runs its interpreter handler followed by
 * dsp56k_post(), which moves the PC and spends its cycles. Program-memory
 * writes end blocks so execution observes invalidated or modified code.
 *
 * The native code keeps the DSP's state pointer in rbx and the
 * accumulators A and B in r12 and r13, as 56-bit values sign-extended to
 * 64, loaded when a block first uses them and stored back before anything
 * else may look at them (an interpreter function, the end of the block).
 * The rest of the DSP's registers are read and written in place.
 * Condition codes are computed as the interpreter computes them; they
 * depend on the scaling mode (SR's S1 S0). Blocks are also specialized
 * for LF: in an active DO loop a block looks at its entry whether LA is
 * before its last instruction, and is made again to end there if so, and
 * after its last whether the loop ends with it. Without one it does neither.
 * SR-changing control paths select the matching table or return through
 * dispatch when that identity changes. A REP repeats its instruction in a loop of its own
 * (rep_blocks). Interrupt pipelines use native single-instruction retirement
 * for data and supported control instructions, including REP setup. A
 * block charges its cycles when it ends, so a run may go a block past its
 * budget; the budget carries over,
 * as the interpreter's does.
 *
 * Every write to P drops the blocks made from the word (dspjit_invalidate):
 * a program that changes itself runs its new code from the next block on
 * (the instruction that writes P ends its block). The code cache is one
 * fixed arena made with the context; executable pages and per-scaling-mode
 * indexes are prepared on demand. Entering a DO loop needs no new index
 * allocation. When the code arena is full, it is emptied and filled again.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "../interp/dsp_cpu.h"
#include "dspjit.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#if DSPJIT_HOST
#include "host.h"
#endif

#define DSPJIT_MODES 8 /* four scaling modes, with and without an active DO loop */
#define DSPJIT_CACHE_BYTES (4u << 20)
#define DSPJIT_COMMIT_BYTES (64u << 10)
#ifndef DSPJIT_BLOCK_MAX_INSNS
#define DSPJIT_BLOCK_MAX_INSNS 64
#endif

#ifdef DSPJIT_TEST
static uint64_t test_invalidation_scans;
uint64_t dspjit_test_invalidation_scans(void) { return test_invalidation_scans; }
static uint64_t test_flush_resets;
static uint64_t test_flush_calls;
uint64_t dspjit_test_flush_calls(void) { return test_flush_calls; }
uint64_t dspjit_test_flush_resets(void) { return test_flush_resets; }
static uint64_t test_flush_pointer_bytes;
uint64_t dspjit_test_flush_pointer_bytes(void) { return test_flush_pointer_bytes; }
static uint64_t test_flush_bitmap_words;
uint64_t dspjit_test_flush_bitmap_words(void) { return test_flush_bitmap_words; }
static uint64_t test_flush_coverage_words;
uint64_t dspjit_test_flush_coverage_words(void) { return test_flush_coverage_words; }
static uint64_t test_fallback_count;
static uint64_t test_entry_count;
uint64_t dspjit_test_entry_count(void) { return test_entry_count; }
void dspjit_test_reset_entry_count(void) { test_entry_count = 0; }
uint64_t dspjit_test_fallback_count(void) { return test_fallback_count; }
void dspjit_test_reset_fallback_count(void) { test_fallback_count = 0; }
static void test_note_fallback(dsp_core_t *core)
{
    (void)core;
    test_fallback_count++;
}
#endif

static void interpret_one(dsp_core_t *core)
{
#ifdef DSPJIT_TEST
    test_note_fallback(core);
#endif
    dsp56k_execute_instruction(core);
}

typedef void (*dspjit_block_fn)(dsp_core_t *core);
typedef struct Tr Tr;

/* the code's entry: the host registers saved, the state pointer in
 * place, into the block */
typedef void (*dspjit_enter_fn)(dsp_core_t *core, dspjit_block_fn fn);

typedef struct DspJitPublication {
    uint64_t words; /* nonempty entry-bitmap words */
    uint64_t entries[(DSP_PRAM_SIZE + 63) / 64];
} DspJitPublication;
_Static_assert((DSP_PRAM_SIZE + 63) / 64 <= 64,
               "publication word summary must cover PRAM");

/* One persistent allocation per used scaling mode. Both loop identities
 * share REP and interrupt translations, which inspect loop state dynamically. */
typedef struct DspJitModeCache {
    dspjit_block_fn blocks[2][DSP_PRAM_SIZE];
    uint16_t block_end[2][DSP_PRAM_SIZE];
    dspjit_block_fn rep[DSP_PRAM_SIZE];
    dspjit_block_fn interrupt[DSP_PRAM_SIZE];
    /* Normal LF-clear/LF-set, interrupt and REP entry indices. */
    DspJitPublication published[4];
} DspJitModeCache;

/* bits 45 to 55 in the widest case, scaled up; in the others the top ones
 * are copies of bit 55 */
#define EUN_BITS 11

struct DspJit {
    dsp_core_t *core;
    bool run_until_halt;
    uint32_t deadline_step;
    uint32_t loop_split;    /* the block at the PC has a DO loop's end in its middle */
    uint16_t dirty_tables; /* normal 0-7, interrupt 8-11, REP 12-15 */
    uint8_t *cache;
    size_t cache_len;
    size_t cache_committed;
    size_t cache_used;
    size_t cache_base;      /* after the trampolines */
    dspjit_enter_fn enter;
    const void *leave;      /* the blocks' way out: the registers restored */
    /* the blocks by scaling mode (SR's S1 S0) and P address, and the
     * P address each ends before (their instruction words, for a write
     * to P); the rep_blocks are the instruction at the address repeated */
    DspJitModeCache *modes[4];
    dspjit_block_fn *blocks[DSPJIT_MODES];
    uint16_t *block_end[DSPJIT_MODES];
    dspjit_block_fn *interrupt_blocks[4]; /* single-instruction retirement */
    dspjit_block_fn *rep_blocks[4]; /* REP checks loop state dynamically */
    /* Conservative coverage since the last flush. Stale bits cost only
     * another scan; data words never translated need no cache walk. */
    uint64_t coverage_words; /* touched coverage words, conservative until flush */
    uint64_t covered[(DSP_PRAM_SIZE + 63) / 64];
    struct Tr *tr;      /* the translator's state, made once */
    /* SR's E, U and N by a value's bits from the one below E's lowest up */
    uint32_t eun[1 << EUN_BITS];
};

#ifdef DSPJIT_TEST
uint64_t dspjit_test_committed_bytes(DspJit *jit) { return jit->cache_committed; }
unsigned dspjit_test_mode_count(DspJit *jit)
{
    unsigned count = 0;
    for (int mode = 0; mode < DSPJIT_MODES; mode++) {
        count += jit->blocks[mode] != NULL;
    }
    return count;
}
#endif

/* a block's longest span in P words: its instructions, two words each */
#define DSPJIT_BLOCK_MAX_WORDS (DSPJIT_BLOCK_MAX_INSNS * 2)

/* The code cache. On macOS it is MAP_JIT: Apple Silicon maps no page
 * writable and executable otherwise (nor Intel Macs under the hardened
 * runtime), and the mmap failed, the DSP falling back to the interpreter.
 * A MAP_JIT page is either writable or executable to a thread at a time:
 * the translator switches the thread to writing for a block and back
 * (qemu_thread_jit_write/execute, as TCG does; nothing elsewhere). */
static void *dspjit_map_exec(size_t len, size_t *committed)
{
#ifdef _WIN32
    void *p = VirtualAlloc(NULL, len, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    *committed = MIN(len, DSPJIT_COMMIT_BYTES);
    if (p && !VirtualAlloc(p, *committed, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
        VirtualFree(p, 0, MEM_RELEASE);
        return NULL;
    }
    return p;
#else
    *committed = len;
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#ifdef __APPLE__
    flags |= MAP_JIT;
#endif
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE | PROT_EXEC, flags, -1, 0);
    return p == MAP_FAILED ? NULL : p;
#endif
}

static bool dspjit_commit_exec(DspJit *jit, size_t end)
{
    if (end <= jit->cache_committed) {
        return true;
    }
#ifdef _WIN32
    end = MIN(jit->cache_len,
              (end + DSPJIT_COMMIT_BYTES - 1) & ~(size_t)(DSPJIT_COMMIT_BYTES - 1));
    if (!VirtualAlloc(jit->cache + jit->cache_committed,
                      end - jit->cache_committed, MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
        return false;
    }
    jit->cache_committed = end;
    return true;
#else
    return false;
#endif
}

static void dspjit_prepare_mode(DspJit *jit, int mode)
{
    int scale = mode & 3;
    if (!jit->modes[scale]) {
        DspJitModeCache *cache = g_new0(DspJitModeCache, 1);
        jit->modes[scale] = cache;
        jit->blocks[scale] = cache->blocks[0];
        jit->blocks[scale | 4] = cache->blocks[1];
        jit->block_end[scale] = cache->block_end[0];
        jit->block_end[scale | 4] = cache->block_end[1];
        jit->rep_blocks[scale] = cache->rep;
        jit->interrupt_blocks[scale] = cache->interrupt;
    }
}

static void dspjit_unmap_exec(void *p, size_t len)
{
#ifdef _WIN32
    VirtualFree(p, 0, MEM_RELEASE);
#else
    munmap(p, len);
#endif
}

#if DSPJIT_HOST

/* code written: the instruction cache told, where it is not coherent
 * with the data cache (AArch64) */
static void dspjit_code_written(void *buf, size_t len)
{
#if !defined(__x86_64__) && !defined(_M_X64)
#ifdef _WIN32
    FlushInstructionCache(GetCurrentProcess(), buf, len);
#else
    __builtin___clear_cache((char *)buf, (char *)buf + len);
#endif
#endif
}

/**********************************
 *  The translator
 **********************************/

#define OFF(f) ((int32_t)offsetof(dsp_core_t, f))
_Static_assert(sizeof(bool) == 1, "native stop flags require byte booleans");
_Static_assert(offsetof(dsp_core_t, jit_code_changed) == offsetof(dsp_core_t, is_idle) + 1,
               "native stop flags must be adjacent");
#ifdef X86_CORE_BIAS
_Static_assert(OFF(registers) + 4 * DSP_REG_X0 + 128 == X86_CORE_BIAS &&
               OFF(jit_stop_flags) + 2 <= X86_CORE_BIAS + 128,
               "the state the code works on must be within one-byte offsets");
#endif
#define REGOFF(i) (OFF(registers) + 4 * (i))

/* the registers the generated code works in (host.h) */
#define REG_CORE H_CORE
#define REG_ACC_A H_ACC_A
#define REG_ACC_B H_ACC_B
#define V1 H_V1         /* a parallel move's first value */
#define V2 H_V2         /* its second */
#define EA1 H_EA1       /* the first move's address */
#define EA2 H_EA2       /* the second's */
#define REG_LC H_LC     /* a REP's count, while its loop runs */
/* T0-T4: scratch within an instruction */
#define T0 H_T0
#define T1 H_T1
#define T2 H_T2
#define T3 H_T3
#define T4 H_T4

/* the frame slot for a REP's count when its loop started */
#define SLOT_REP_START 0

#define SR_C (1 << DSP_SR_C)
#define SR_V (1 << DSP_SR_V)
#define SR_Z (1 << DSP_SR_Z)
#define SR_N (1 << DSP_SR_N)
#define SR_U (1 << DSP_SR_U)
#define SR_E (1 << DSP_SR_E)
#define SR_L (1 << DSP_SR_L)
#define SR_EUNZ (SR_E | SR_U | SR_N | SR_Z)

typedef struct Insn {
    uint32_t at;        /* its address */
    uint32_t inst;      /* its word */
    uint32_t ext;       /* its second word, if any */
    uint32_t len;
    uint32_t next;
    int np;            /* nonparallel classification, shared by block/REP emission */
    DspDecoded d;
} Insn;

static void emit_rep_charge(Emitter *e, uint32_t cycles, int less);

/* out-of-line pieces of a block, emitted after its straight-line code */
enum {
    STUB_LOOPEND,       /* the PC reached LA+1: the DO loop's end, if in one */
    STUB_READ_X,        /* an X read outside the fast range */
    STUB_WRITE_X,
    STUB_REFILL_BUDGET,
    STUB_READ_P,
    STUB_READ_Y,
    STUB_WRITE_Y,
    STUB_RN_UPDATE,     /* an Rn update with Mn not linear */
    STUB_EA_RN_PLUS_N,  /* an (Rn+Nn) address with Mn not linear */
    STUB_LIMIT,         /* an accumulator read that limits */
    STUB_WRITE_EXIT,          /* halt or P changed in a memory-write callback */
    STUB_REP_POST,      /* a REP's repeat ended through dsp56k_post */
    STUB_REP_SETUP_POST, /* REP setup coincides with a DO boundary */
    STUB_CTRL_POST,     /* the instruction's work done, the PC to be imm
                           (0xFFFFFFFF: as set): dsp56k_post for the rest */
    STUB_STATUS_POST,   /* a status write changed scaling or DO-loop state */
};

enum { MOD_IMM, MOD_PLUS_N, MOD_MINUS_N };

typedef struct Stub {
    int kind;
    size_t jump;        /* the rel32 of the jump into the stub */
    size_t back;        /* where the stub jumps back to */
    int reg;            /* the address, or the register to update */
    int reg2;           /* the value read or written */
    int n;              /* an address register's number */
    int modkind;
    int32_t imm;
    /* the instruction */
    uint32_t at, next, len, cycles, cyc_before;
    bool dirty[2];
    int lazy_acc;
} Stub;

#define MAX_STUBS (DSPJIT_BLOCK_MAX_INSNS * 12)

struct Tr {
    Emitter e;
    dsp_core_t *core;
    bool loaded[2];     /* A/B are in their host registers */
    bool dirty[2];      /* ... and newer than the state's */
    uint32_t cyc;       /* the cycles of the instructions translated so far */
    uint32_t insn_cycle_base;
    bool rep_active;
    uint32_t rep_cycles;
    uint32_t last_at;   /* the last instruction's address */
    bool wrote_memory;  /* the instruction being translated writes X or Y */
    int mode;           /* the scaling mode the block is for */
    bool loop_active;   /* LF is part of the block cache identity */
    bool interrupt_retirement; /* retire once before returning to dispatch */
    int lazy_acc;       /* SR's E, U, N, Z are those of this accumulator's
                           value, not computed yet (-1: none) */
    uint32_t end;       /* the P address the block ends before */
    Stub stubs[MAX_STUBS];
    int nstubs;
    const void *leave;  /* the way out of the code (DspJit's) */
    const bool *run_until_halt;
    const uint32_t *eun;    /* DspJit's */
    dspjit_block_fn *table; /* the blocks for the block's scaling/loop mode */
    dspjit_block_fn *loop_table; /* same scaling mode, LF set */
};

static Stub *stub_new(Tr *t, int kind, size_t jump)
{
    Stub *s;

    if (t->nstubs >= MAX_STUBS) {
        /* cannot happen with the per-instruction bound; make the block
         * fail to fit so it is retried after a flush, never overrun */
        t->e.overflow = 1;
        t->nstubs = MAX_STUBS - 1;
    }
    s = &t->stubs[t->nstubs++];
    /* Each kind initializes every field its emitter consumes. Test reuse
     * with nonzero storage so missing initialization cannot rely on zeroes. */
#ifdef DSPJIT_TEST
    memset(s, 0xA5, sizeof(*s));
#endif
    s->kind = kind;
    s->jump = jump;
    return s;
}

/* --- the accumulators --- */

static int acc_reg(int n)
{
    return n ? REG_ACC_B : REG_ACC_A;
}

static void acc_load(Tr *t, int n)
{
    Emitter *e = &t->e;
    int r = acc_reg(n);

    if (t->loaded[n]) {
        return;
    }
    h_ld32(e, r, REG_CORE, REGOFF(DSP_REG_A2 + n));
    h_shl_ri(e, 1, r, 56);
    h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_A1 + n));
    h_sar_ri(e, 1, r, 32);
    h_or_rr(e, 1, r, T0);
    h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_A0 + n));
    h_shl_ri(e, 1, r, 24);
    h_or_rr(e, 1, r, T0);
    t->loaded[n] = true;
    t->dirty[n] = false;
}

/* the state's A/B from the host registers (uses rax) */
static void emit_acc_store(Emitter *e, int n)
{
    int r = acc_reg(n);

    h_mov_rr(e, 1, T0, r);
    h_and_ri(e, 0, T0, 0xFFFFFF);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_A0 + n), T0);
    h_mov_rr(e, 1, T0, r);
    h_shr_ri(e, 1, T0, 24);
    h_and_ri(e, 0, T0, 0xFFFFFF);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_A1 + n), T0);
    h_mov_rr(e, 1, T0, r);
    h_shr_ri(e, 1, T0, 48);
    h_and_ri(e, 0, T0, 0xFF);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_A2 + n), T0);
}

/* the state up to date; keep: the host registers stay valid */
static void emit_flags_flush(Tr *t);
static void acc_spill_all(Tr *t, bool keep)
{
    emit_flags_flush(t);
    for (int n = 0; n < 2; n++) {
        if (t->dirty[n]) {
            emit_acc_store(&t->e, n);
            t->dirty[n] = false;
        }
        if (!keep) {
            t->loaded[n] = false;
        }
    }
}

static void acc_written(Tr *t, int n)
{
    t->loaded[n] = true;
    t->dirty[n] = true;
}

/* --- cycles and exits --- */

static void emit_charge(Emitter *e, uint32_t cyc)
{
    if (cyc == 0) {
        return;
    }
    h_sub_mem32_imm(e, REG_CORE, OFF(jit_cycles), cyc);
    h_add_mem32_imm(e, REG_CORE, OFF(cycle_count), cyc);
}

static void emit_jump_to_epilogue(Tr *t)
{
    h_jmp_abs(&t->e, t->leave);
}

/* the cycles charged, then on to the next block while the budget lasts:
 * the block at the PC as stored (its code, if made; else out to the
 * dispatcher, which makes it). The accumulators must be stored. */
static void emit_chain(Tr *t, uint32_t cyc)
{
    Emitter *e = &t->e;

    if (t->interrupt_retirement) {
        /* The control emitter already selected the PC. A pipeline stage
         * must observe this instruction before any cached target executes. */
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), 0);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), cyc);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_jump_to_epilogue(t);
        return;
    }
    if (cyc) {
        h_add_mem32_imm(e, REG_CORE, OFF(cycle_count), cyc);
        h_sub_mem32_imm(e, REG_CORE, OFF(jit_cycles), cyc);
    } else {
        h_cmp_mem32_imm(e, REG_CORE, OFF(jit_cycles), 0);
    }
    Stub *budget = stub_new(t, STUB_REFILL_BUDGET, h_jcc(e, HC_LE));
    budget->back = e->len;
    h_ld32(e, T0, REG_CORE, OFF(pc));
    h_and_ri(e, 0, T0, DSP_PRAM_SIZE - 1);
    h_mov_ri(e, T1, (uint64_t)(uintptr_t)t->table);
    h_ld64_idx8(e, T0, T1, T0, 0);
    h_test_rr(e, 1, T0, T0);
    h_jcc_abs(e, HC_EQ, t->leave);
    h_jmp_r(e, T0);
}

/* as emit_chain, to the block at a PC known now */
static void emit_chain_to(Tr *t, uint32_t target, uint32_t cyc)
{
    Emitter *e = &t->e;

    h_st32_imm(e, REG_CORE, OFF(pc), target);
    if (t->interrupt_retirement) {
        emit_chain(t, cyc);
        return;
    }
    if (cyc) {
        h_add_mem32_imm(e, REG_CORE, OFF(cycle_count), cyc);
        h_sub_mem32_imm(e, REG_CORE, OFF(jit_cycles), cyc);
    } else {
        h_cmp_mem32_imm(e, REG_CORE, OFF(jit_cycles), 0);
    }
    Stub *budget = stub_new(t, STUB_REFILL_BUDGET, h_jcc(e, HC_LE));
    budget->back = e->len;
    h_mov_ri(e, T0, (uint64_t)(uintptr_t)&t->table[target & (DSP_PRAM_SIZE - 1)]);
    h_ld64(e, T0, T0, 0);
    h_test_rr(e, 1, T0, T0);
    h_jcc_abs(e, HC_EQ, t->leave);
    h_jmp_r(e, T0);
}

/* --- helpers called from the generated code --- */

static uint32_t jit_read_p(dsp_core_t *core, uint32_t addr)
{
    return dsp56k_read_memory(core, DSP_SPACE_P, addr);
}

static void jit_write_p(dsp_core_t *core, uint32_t addr, uint32_t value)
{
    /* Keep opcode-cache and translated-block invalidation in the shared
     * program-memory write path, including unchanged-word suppression. */
    dsp56k_write_memory(core, DSP_SPACE_P, addr, value);
}

static uint32_t jit_read_x(dsp_core_t *core, uint32_t addr)
{
    return dsp56k_read_memory(core, DSP_SPACE_X, addr);
}

static void jit_write_x(dsp_core_t *core, uint32_t addr, uint32_t value)
{
    dsp56k_write_memory(core, DSP_SPACE_X, addr, value);
}

static uint32_t jit_read_y(dsp_core_t *core, uint32_t addr)
{
    return dsp56k_read_memory(core, DSP_SPACE_Y, addr);
}

static void jit_write_y(dsp_core_t *core, uint32_t addr, uint32_t value)
{
    dsp56k_write_memory(core, DSP_SPACE_Y, addr, value);
}

/* a call from a stub: the values the block keeps in caller-saved
 * registers survive it */
static void emit_stub_call_begin(Emitter *e)
{
    h_stub_call_begin(e);
    h_mov_rr(e, 1, H_ARG0, REG_CORE);
}

static void emit_io_position(Tr *t, const Stub *s)
{
    Emitter *e = &t->e;
    if (t->rep_active) {
        h_frame_ld32(e, T0, SLOT_REP_START);
        h_sub_rr(e, 0, T0, REG_LC);
        h_mul_rri(e, 0, T0, T0, t->rep_cycles);
        h_st32(e, REG_CORE, OFF(jit_io_cycles), T0);
    } else {
        h_st32_imm(e, REG_CORE, OFF(jit_io_cycles), s->cyc_before);
    }
}

static void emit_stub_call_end(Emitter *e)
{
    h_stub_call_end(e);
}

/* --- memory --- */

/* X addresses below this are the X RAM; from it, the mixbuffer's alias
 * (dsp56k_read_memory) */
#define DSP_XRAM_FAST 0xC00

/* X memory read: the address in reg (any 32-bit value), the value to out.
 * In line for the X RAM, in a stub for the mixbuffer, out of line through
 * the interpreter for the rest (the peripherals, the mixbuffer's alias,
 * out of bounds). */
static void emit_read_x(Tr *t, int addr, int out)
{
    Emitter *e = &t->e;
    size_t j;

    h_cmp_ri(e, 0, addr, DSP_XRAM_FAST);
    j = h_jcc(e, HC_AE);
    h_ld32_idx4(e, out, REG_CORE, addr, OFF(xram));
    Stub *s = stub_new(t, STUB_READ_X, j);
    s->reg = addr;
    s->reg2 = out;
    s->cyc_before = t->insn_cycle_base;
    s->back = e->len;
}

static void emit_write_x(Tr *t, int addr, int val)
{
    Emitter *e = &t->e;
    size_t j;

    h_cmp_ri(e, 0, addr, DSP_XRAM_FAST);
    j = h_jcc(e, HC_AE);
    h_st32_idx4(e, REG_CORE, addr, OFF(xram), val);
    Stub *s = stub_new(t, STUB_WRITE_X, j);
    s->reg = addr;
    s->reg2 = val;
    s->cyc_before = t->insn_cycle_base;
    s->back = e->len;
    t->wrote_memory = true;
}

static void emit_read_y(Tr *t, int addr, int out)
{
    Emitter *e = &t->e;
    size_t j;

    h_cmp_ri(e, 0, addr, t->core->is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE);
    j = h_jcc(e, HC_AE);
    h_ld32_idx4(e, out, REG_CORE, addr, OFF(yram));
    Stub *s = stub_new(t, STUB_READ_Y, j);
    s->reg = addr;
    s->reg2 = out;
    s->back = e->len;
}

static void emit_write_y(Tr *t, int addr, int val)
{
    Emitter *e = &t->e;
    size_t j;

    /* Either peripheral bus can halt or invalidate program code. */
    t->wrote_memory = true;

    h_cmp_ri(e, 0, addr, t->core->is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE);
    j = h_jcc(e, HC_AE);
    h_st32_idx4(e, REG_CORE, addr, OFF(yram), val);
    Stub *s = stub_new(t, STUB_WRITE_Y, j);
    s->reg = addr;
    s->reg2 = val;
    s->back = e->len;
}

static void emit_read_mem(Tr *t, int space, int addr, int out)
{
    if (space == DSP_SPACE_X) {
        emit_read_x(t, addr, out);
    } else {
        emit_read_y(t, addr, out);
    }
}

static void emit_write_mem(Tr *t, int space, int addr, int val)
{
    if (space == DSP_SPACE_X) {
        emit_write_x(t, addr, val);
    } else {
        emit_write_y(t, addr, val);
    }
}

/* --- address registers --- */

/* Rn += modifier the interpreter's way: in line when Mn is linear. rn: the
 * register Rn was read into already, or -1. */
static void emit_rn_update(Tr *t, int n, int modkind, int32_t imm, int rn)
{
    Emitter *e = &t->e;
    size_t j;

    h_cmp_mem16_imm(e, REG_CORE, REGOFF(DSP_REG_M0 + n), 0xFFFF);
    j = h_jcc(e, HC_NE);
    if (rn < 0) {
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_R0 + n));
    } else if (modkind != MOD_IMM) {
        h_mov_rr(e, 0, T0, rn);
    }
    switch (modkind) {
    case MOD_IMM:
        h_lea(e, 0, T0, rn < 0 ? T0 : rn, imm);
        break;
    case MOD_PLUS_N:
        h_add_r_mem32(e, T0, REG_CORE, REGOFF(DSP_REG_N0 + n));
        break;
    case MOD_MINUS_N:
        h_sub_r_mem32(e, T0, REG_CORE, REGOFF(DSP_REG_N0 + n));
        break;
    }
    h_and_ri(e, 0, T0, 0xFFFF);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_R0 + n), T0);
    Stub *s = stub_new(t, STUB_RN_UPDATE, j);
    s->n = n;
    s->modkind = modkind;
    s->imm = imm;
    s->back = e->len;
}

typedef struct Ea {
    int kind;           /* EA_REG: the address is in reg; EA_ABS: it is
                           abs; EA_IMM: the operand is the value imm */
    int reg;
    uint32_t abs;
    uint32_t imm;
} Ea;

enum { EA_REG, EA_ABS, EA_IMM };

/* emu_calc_ea: the 6-bit MMMRRR field, the address into reg (or, for the
 * absolute and immediate forms, known now); ext is the instruction's
 * second word. Charges the extra cycles. */
static void emit_calc_ea(Tr *t, uint32_t ea6, uint32_t ext, int reg, Ea *ea)
{
    Emitter *e = &t->e;
    int mode = (ea6 >> 3) & 7;
    int n = ea6 & 7;

    ea->kind = EA_REG;
    ea->reg = reg;
    switch (mode) {
    case 0:
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        emit_rn_update(t, n, MOD_MINUS_N, 0, reg);
        break;
    case 1:
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        emit_rn_update(t, n, MOD_PLUS_N, 0, reg);
        break;
    case 2:
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        emit_rn_update(t, n, MOD_IMM, -1, reg);
        break;
    case 3:
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        emit_rn_update(t, n, MOD_IMM, 1, reg);
        break;
    case 4:
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        break;
    case 5: {
        size_t j;
        t->cyc += 2;
        h_cmp_mem16_imm(e, REG_CORE, REGOFF(DSP_REG_M0 + n), 0xFFFF);
        j = h_jcc(e, HC_NE);
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        h_add_r_mem32(e, reg, REG_CORE, REGOFF(DSP_REG_N0 + n));
        h_and_ri(e, 0, reg, 0xFFFF);
        Stub *s = stub_new(t, STUB_EA_RN_PLUS_N, j);
        s->n = n;
        s->reg = reg;
        s->back = e->len;
        break;
    }
    case 6:
        t->cyc += 2;
        if (n != 0) {
            ea->kind = EA_IMM;
            ea->imm = ext;
        } else {
            ea->kind = EA_ABS;
            ea->abs = ext;
        }
        break;
    case 7:
        t->cyc += 2;
        emit_rn_update(t, n, MOD_IMM, -1, -1);
        h_ld32(e, reg, REG_CORE, REGOFF(DSP_REG_R0 + n));
        break;
    }
}

/* the address of an EA_ABS/EA_REG operand into reg (EA_ABS: materialized) */
static int ea_addr_reg(Tr *t, Ea *ea)
{
    if (ea->kind == EA_ABS) {
        h_mov_ri(&t->e, ea->reg, ea->abs);
    }
    return ea->reg;
}

/* --- registers in moves --- */

static bool G_GNUC_UNUSED reg_is_acc_part(int r)
{
    return r >= DSP_REG_A0 && r <= DSP_REG_B;
}

/* whether the translator moves to/from this register */
static bool reg_supported(int r)
{
    return (r >= DSP_REG_X0 && r <= DSP_REG_B) ||
           (r >= DSP_REG_R0 && r <= DSP_REG_M7);
}

/* an accumulator read as a 24-bit value, scaled and limited
 * (emu_pm_read_accu24): sets L when it limits */
static void emit_acc_limit(Tr *t, int n, int out)
{
    Emitter *e = &t->e;
    int r = acc_reg(n);
    size_t j, j2 = 0;
    int shift;

    acc_load(t, n);
    switch (t->mode) {
    case 1:
        /* scaled down: no limiting when A2 is 0 or 0xff */
        shift = 25;
        h_mov_rr(e, 1, T2, r);
        h_sar_ri(e, 1, T2, 48);
        h_add_ri(e, 1, T2, 1);
        h_cmp_ri(e, 1, T2, 1);
        j = h_jcc(e, HC_A);
        break;
    case 2:
        /* scaled up: no limiting when A2 is 0 with bit 46 clear, or
         * 0xff with it set */
        shift = 23;
        h_mov_rr(e, 1, T2, r);
        h_shr_ri(e, 1, T2, 46);
        h_and_ri(e, 0, T2, 0x3FD);
        j2 = h_jcc(e, HC_EQ);
        h_cmp_ri(e, 0, T2, 0x3FD);
        j = h_jcc(e, HC_NE);
        h_patch(e, j2, e->len);
        break;
    default:
        /* no limiting when the value fits 48 bits: bits 55..47 all equal */
        shift = 24;
        h_mov_rr(e, 1, T2, r);
        h_sar_ri(e, 1, T2, 47);
        h_add_ri(e, 1, T2, 1);
        h_cmp_ri(e, 1, T2, 1);
        j = h_jcc(e, HC_A);
        break;
    }
    h_mov_rr(e, 1, out, r);
    h_shr_ri(e, 1, out, shift);
    h_and_ri(e, 0, out, 0xFFFFFF);
    Stub *s = stub_new(t, STUB_LIMIT, j);
    s->reg = r;
    s->reg2 = out;
    s->back = e->len;
}

/* a register's value, as the parallel moves read it, into out */
static void emit_read_reg(Tr *t, int r, int out)
{
    Emitter *e = &t->e;

    switch (r) {
    case DSP_REG_A:
    case DSP_REG_B:
        emit_acc_limit(t, r & 1, out);
        break;
    case DSP_REG_A0:
    case DSP_REG_B0:
        acc_load(t, r & 1);
        h_mov_rr(e, 1, out, acc_reg(r & 1));
        h_and_ri(e, 0, out, 0xFFFFFF);
        break;
    case DSP_REG_A1:
    case DSP_REG_B1:
        acc_load(t, r & 1);
        h_mov_rr(e, 1, out, acc_reg(r & 1));
        h_shr_ri(e, 1, out, 24);
        h_and_ri(e, 0, out, 0xFFFFFF);
        break;
    case DSP_REG_A2:
    case DSP_REG_B2:
        acc_load(t, r & 1);
        h_mov_rr(e, 1, out, acc_reg(r & 1));
        h_shr_ri(e, 1, out, 48);
        h_and_ri(e, 0, out, 0xFF);
        break;
    default:
        h_ld32(e, out, REG_CORE, REGOFF(r));
        break;
    }
}

/* a register written with the value in val (any 32-bit value; masked as
 * the interpreter's dsp_write_reg / registers_mask mask it). val is
 * consumed. */
static void emit_write_reg(Tr *t, int r, int val)
{
    Emitter *e = &t->e;
    int n = r & 1;
    int acc = acc_reg(n);

    if (r >= DSP_REG_A0 && r <= DSP_REG_B && t->lazy_acc == n) {
        /* the flags are the value's before the move */
        emit_flags_flush(t);
    }

    switch (r) {
    case DSP_REG_A:
    case DSP_REG_B:
        /* 24 bits sign-extended into the whole accumulator */
        h_mov_rr(e, 1, acc, val);
        h_shl_ri(e, 1, acc, 40);
        h_sar_ri(e, 1, acc, 16);
        acc_written(t, n);
        break;
    case DSP_REG_A0:
    case DSP_REG_B0:
        acc_load(t, n);
        h_mov_ri(e, T0, ~(uint64_t)0xFFFFFF);
        h_and_rr(e, 1, acc, T0);
        h_and_ri(e, 0, val, 0xFFFFFF);
        h_or_rr(e, 1, acc, val);
        acc_written(t, n);
        break;
    case DSP_REG_A1:
    case DSP_REG_B1:
        acc_load(t, n);
        h_mov_ri(e, T0, ~((uint64_t)0xFFFFFF << 24));
        h_and_rr(e, 1, acc, T0);
        h_and_ri(e, 0, val, 0xFFFFFF);
        h_shl_ri(e, 1, val, 24);
        h_or_rr(e, 1, acc, val);
        acc_written(t, n);
        break;
    case DSP_REG_A2:
    case DSP_REG_B2:
        acc_load(t, n);
        h_shl_ri(e, 1, acc, 16);
        h_shr_ri(e, 1, acc, 16);
        h_and_ri(e, 0, val, 0xFF);
        h_shl_ri(e, 1, val, 56);
        h_sar_ri(e, 1, val, 8);
        h_or_rr(e, 1, acc, val);
        acc_written(t, n);
        break;
    case DSP_REG_OMR:
        h_and_ri(e, 0, val, 0xC7);
        h_st32(e, REG_CORE, REGOFF(r), val);
        break;
    case DSP_REG_X0:
    case DSP_REG_X1:
    case DSP_REG_Y0:
    case DSP_REG_Y1:
        h_and_ri(e, 0, val, 0xFFFFFF);
        h_st32(e, REG_CORE, REGOFF(r), val);
        break;
    default:
        /* R, N, M: 16 bits */
        h_and_ri(e, 0, val, 0xFFFF);
        h_st32(e, REG_CORE, REGOFF(r), val);
        break;
    }
}

/* --- the data ALU --- */

enum {
    OP_LSL_R, OP_LSR_R, OP_MERGE, OP_INSERT, OP_EXTRACT, OP_EXTRACTU,
    OP_CLB,
    OP_ASL_R, OP_ASR_R, OP_NORMF, /* register-controlled arithmetic shifts */
    OP_ASL_N, OP_ASR_N, /* by a count (shift), of accumulator s into d */
    OP_MOVE, OP_ADD, OP_SUB, OP_CMP, OP_TFR, OP_CLR, OP_TST, OP_RND,
    OP_MPY, OP_MPYR, OP_MAC, OP_MACR, OP_ASL, OP_ASR, OP_LSL, OP_LSR,
    OP_NEG, OP_NOT, OP_AND, OP_OR, OP_EOR, OP_ABS, OP_ADDL, OP_ADDR,
    OP_SUBL, OP_SUBR, OP_ADC, OP_SBC, OP_CMPM, OP_ROL, OP_ROR, OP_MAX, OP_INC, OP_DEC,
    OP_UNSUPPORTED
};

/* the operand of an ALU operation other than the destination */
enum {
    SRC_NONE,
    SRC_X0 = DSP_REG_X0, SRC_X1 = DSP_REG_X1, SRC_Y0 = DSP_REG_Y0, SRC_Y1 = DSP_REG_Y1,
    SRC_X = 0x100, SRC_Y, SRC_OTHER_ACC,
    SRC_IMM,            /* a 24-bit immediate (imm), the instruction's */
};

typedef struct AluOp {
    int op;
    int src;            /* SRC_*; for the multiplies, the first factor */
    int src2;           /* second multiply factor, or INSERT control register/SRC_IMM */
    bool minus;         /* the multiplies' sign */
    bool mul_unsigned1, mul_unsigned2, mac_shift24, mul_extended;
    bool mul_imm;       /* first multiply factor is the immediate word */
    int d;              /* 0: A, 1: B */
    uint32_t imm;       /* SRC_IMM or the immediate multiply factor */
    bool imm_unsigned;  /* ... not sign-extended (cmp #xx) */
    int shift;          /* immediate count, or control register for OP_ASL_R/OP_ASR_R */
    int s;              /* multi-bit arithmetic shift source accumulator */
} AluOp;

/* opcodes_alu's 256 entries, decoded */
static void decode_alu(uint32_t code, AluOp *a)
{
    static const int ops_0_3f[32] = {
        /* 0x */ OP_MOVE, OP_TFR, OP_ADDR, OP_TST, OP_UNSUPPORTED, OP_CMP, OP_SUBR, OP_CMPM,
        /* 1x */ OP_ADD, OP_RND, OP_ADDL, OP_CLR, OP_SUB, OP_UNSUPPORTED, OP_SUBL, OP_NOT,
        /* 2x */ OP_ADD, OP_ADC, OP_ASR, OP_LSR, OP_SUB, OP_SBC, OP_ABS, OP_ROR,
        /* 3x */ OP_ADD, OP_ADC, OP_ASL, OP_LSL, OP_SUB, OP_SBC, OP_NEG, OP_ROL,
    };
    static const int ops_40_7f[8] = {
        OP_ADD, OP_TFR, OP_OR, OP_EOR, OP_SUB, OP_CMP, OP_AND, OP_CMPM
    };
    static const int qqq1[8] = { DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1,
                                 DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1 };
    static const int qqq2[8] = { DSP_REG_X0, DSP_REG_Y0, DSP_REG_X0, DSP_REG_Y0,
                                 DSP_REG_Y1, DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1 };

    memset(a, 0, sizeof(*a));
    a->d = (code >> 3) & 1;
    a->src = SRC_NONE;
    if (code < 0x40) {
        int row = code >> 4;
        a->op = ops_0_3f[row * 8 + (code & 7)];
        if (code == 0x1D) {
            a->op = OP_MAX;
        }
        if (a->op == OP_MOVE && code != 0) {
            a->op = OP_UNSUPPORTED;
        }
        switch (row) {
        case 0:
        case 1:
            a->src = SRC_OTHER_ACC;
            break;
        case 2:
            a->src = SRC_X;
            break;
        case 3:
            a->src = SRC_Y;
            break;
        }
    } else if (code < 0x80) {
        static const int srcs[4] = { DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1 };
        a->op = ops_40_7f[code & 7];
        a->src = srcs[(code >> 4) & 3];
    } else {
        static const int mops[4] = { OP_MPY, OP_MPYR, OP_MAC, OP_MACR };
        int qqq = (code >> 4) & 7;
        a->op = mops[code & 3];
        a->minus = (code >> 2) & 1;
        a->src = qqq1[qqq];
        a->src2 = qqq2[qqq];
    }
}

/* the source operand as a 56-bit value sign-extended to 64, into out
 * (uses rax) */
static void emit_src56(Tr *t, const AluOp *a, int out)
{
    Emitter *e = &t->e;

    switch (a->src) {
    case SRC_X:
    case SRC_Y: {
        int lo = a->src == SRC_X ? DSP_REG_X0 : DSP_REG_Y0;
        h_ld32(e, out, REG_CORE, REGOFF(lo + 1));
        h_shl_ri(e, 1, out, 40);
        h_sar_ri(e, 1, out, 16);
        h_ld32(e, T0, REG_CORE, REGOFF(lo));
        h_or_rr(e, 1, out, T0);
        break;
    }
    case SRC_OTHER_ACC:
        acc_load(t, a->d ^ 1);
        h_mov_rr(e, 1, out, acc_reg(a->d ^ 1));
        break;
    case SRC_IMM: {
        int64_t v = a->imm & 0xFFFFFF;
        if (!a->imm_unsigned && (v & 0x800000)) {
            v -= 1 << 24;
        }
        h_mov_ri(e, out, (uint64_t)v << 24);
        break;
    }
    default:
        h_ld32(e, out, REG_CORE, REGOFF(a->src));
        h_shl_ri(e, 1, out, 40);
        h_sar_ri(e, 1, out, 16);
        break;
    }
}

/* E, U, N, Z of the 56-bit value in res (sign-extended to 64) or-ed into
 * sr (a 32-bit register holding SR with those bits clear), as
 * emu_ccr_update_e_u_n_z computes them in the block's scaling mode (in
 * mode 3 it sets none); uses rax, rdx */
static void emit_eunz(Tr *t, int res, int sr)
{
    Emitter *e = &t->e;
    /* E: the bits from 55 down to this one not all equal; U: this bit
     * and the one below equal */
    static const int ebit[3] = { 47, 48, 46 };
    int b;

    if (t->mode == 3) {
        return;
    }
    b = ebit[t->mode];
    /* Z */
    h_test_rr(e, 1, res, res);
    h_setcc(e, HC_EQ, T0);
    h_shl_ri(e, 0, T0, DSP_SR_Z);
    h_or_rr(e, 0, sr, T0);
    /* the others, bit 55 for N, are the bits' from b - 1 up (eun_fill) */
    h_mov_rr(e, 1, T0, res);
    h_shr_ri(e, 1, T0, b - 1);
    h_and_ri(e, 0, T0, (1 << EUN_BITS) - 1);
    h_mov_ri(e, T2, (uintptr_t)t->eun);
    h_ld32_idx4(e, T0, T2, T0, 0);
    h_or_rr(e, 0, sr, T0);
}

static void eun_fill(uint32_t eun[1 << EUN_BITS])
{
    uint32_t i;

    for (i = 0; i < 1 << EUN_BITS; i++) {
        uint32_t above = i >> 1;    /* what E goes by */

        eun[i] = (above != 0 && above != (1 << (EUN_BITS - 1)) - 1 ?
                      1u << DSP_SR_E : 0) |
                 (((i ^ above) & 1) ? 0 : 1u << DSP_SR_U) |
                 (i >> (EUN_BITS - 1) ? SR_N : 0);
    }
}

/* E, U, N, Z computed from the accumulator they are owed to, into SR
 * (the bits are clear there since the operation); uses rax, rcx, rdx */
static void emit_flags_flush(Tr *t)
{
    Emitter *e = &t->e;

    if (t->lazy_acc < 0) {
        return;
    }
    h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
    emit_eunz(t, acc_reg(t->lazy_acc), T1);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T1);
    t->lazy_acc = -1;
}

/* the same, out of line, from a stub's snapshot of the state */
static void emit_flags_flush_stub(Tr *t, const Stub *s)
{
    Emitter *e = &t->e;

    if (s->lazy_acc < 0) {
        return;
    }
    h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
    emit_eunz(t, acc_reg(s->lazy_acc), T1);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T1);
}

/* SR = (SR & ~clear) | newsr (a register, or none) | EUNZ(res). With
 * lazy_n an accumulator (0, 1), E, U, N, Z are not computed now: the
 * result ends up in that accumulator, and they are computed from it when
 * SR is next needed (emit_flags_flush), which is once for a run of
 * operations rather than once each. */
static void emit_sr_result(Tr *t, uint32_t clear, int newsr, int res, int lazy_n)
{
    Emitter *e = &t->e;

    h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
    h_and_ri(e, 0, T1, ~(int32_t)clear);
    if (newsr >= 0) {
        h_or_rr(e, 0, T1, newsr);
    }
    if (res >= 0 && lazy_n < 0) {
        emit_eunz(t, res, T1);
    }
    h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T1);
    /* the bits are this operation's now, whatever was pending */
    t->lazy_acc = (clear & SR_EUNZ) == SR_EUNZ ? lazy_n : -1;
}

/* res = sext56(res) */
static void emit_sext56(Emitter *e, int res)
{
    h_shl_ri(e, 1, res, 8);
    h_sar_ri(e, 1, res, 8);
}

/* dst = dst +/- src as 56-bit values (dsp_add56/dsp_sub56): the result
 * in r14, and the carry (bit 0), overflow (V, bit 1) and L (bit 6) flags
 * in r15d. Both shifted up by 8 so the host's carry and overflow are the
 * 56-bit add's. Uses rax, rdx. */
static void emit_addsub56(Emitter *e, int dst, int src, bool sub)
{
    size_t fits;

    h_mov_rr(e, 1, T3, dst);
    h_shl_ri(e, 1, T3, 8);
    h_mov_rr(e, 1, T4, src);
    h_shl_ri(e, 1, T4, 8);
    if (sub) {
        h_sub_rr(e, 1, T3, T4);
    } else {
        h_add_rr(e, 1, T3, T4);
    }
    h_setcc(e, sub ? HC_BORROW : HC_CARRY, T4);
    /* (a setcc leaves the flags) hardly any sound overflows 56 bits */
    fits = h_jcc(e, HC_NO);
    h_or_ri(e, 0, T4, 1 << DSP_SR_V | 1 << DSP_SR_L);
    h_patch(e, fits, e->len);
    h_sar_ri(e, 1, T3, 8);
}

/* dsp_rnd56 in the block's scaling mode, on res; uses rax */
static void emit_rnd56_value(Tr *t, int res, bool wide)
{
    Emitter *e = &t->e;
    size_t j;

    if (t->mode & 1) {
        /* S0: rounding at bit 24 */
        h_add_ri(e, 1, res, 1 << 24);
        if (!wide) emit_sext56(e, res);
        h_mov_rr(e, 1, T0, res);
        h_and_ri(e, 1, T0, 0x1FFFFFF);
        j = h_jcc(e, HC_NE);
        h_and_ri(e, 1, res, ~(int32_t)(3 << 24));
        h_patch(e, j, e->len);
        h_shr_ri(e, 1, res, 25);
        h_shl_ri(e, 1, res, 25);
    } else if (t->mode == 2) {
        /* S1: rounding at bit 22 */
        h_add_ri(e, 1, res, 1 << 22);
        if (!wide) emit_sext56(e, res);
        h_mov_rr(e, 1, T0, res);
        h_and_ri(e, 0, T0, 0x7FFFFF);
        j = h_jcc(e, HC_NE);
        h_and_ri(e, 1, res, ~(int32_t)0x800000);
        h_patch(e, j, e->len);
        h_shr_ri(e, 1, res, 23);
        h_shl_ri(e, 1, res, 23);
    } else {
        h_add_ri(e, 1, res, 1 << 23);
        if (!wide) emit_sext56(e, res);
        h_mov_rr(e, 1, T0, res);
        h_and_ri(e, 0, T0, 0xFFFFFF);
        j = h_jcc(e, HC_NE);
        h_and_ri(e, 1, res, ~(int32_t)(1 << 24));
        h_patch(e, j, e->len);
        h_shr_ri(e, 1, res, 24);
        h_shl_ri(e, 1, res, 24);
    }
}

static void emit_rnd56(Tr *t, int res) { emit_rnd56_value(t, res, false); }

/* The product of two signed 24-bit factors, times two, into T0. The
 * first factor can be immediate (dsp_mul56, exact in 64 bits). */
static void emit_mul56(Emitter *e, const AluOp *a)
{
    if (a->mul_imm) {
        h_mov_ri(e, T0, a->imm);
    } else {
        h_ld32(e, T0, REG_CORE, REGOFF(a->src));
    }
    h_shl_ri(e, 1, T0, 40);
    if (a->mul_unsigned1) h_shr_ri(e, 1, T0, 40);
    else h_sar_ri(e, 1, T0, 40);
    h_ld32(e, T1, REG_CORE, REGOFF(a->src2));
    h_shl_ri(e, 1, T1, 40);
    if (a->mul_unsigned2) h_shr_ri(e, 1, T1, 40);
    else h_sar_ri(e, 1, T1, 40);
    h_mul_rr(e, 1, T0, T1);
    h_add_rr(e, 1, T0, T0);
    if (a->minus) {
        h_neg(e, 1, T0);
    }
}

/* the A1/B1-only logic operations: the 24-bit value in eax, with the
 * flags from it, back into the accumulator */
static void emit_a1_result(Tr *t, int n, uint32_t clear, int carry_reg)
{
    Emitter *e = &t->e;
    int acc = acc_reg(n);

    /* N, Z of the 24-bit value */
    h_mov_rr(e, 0, T2, T0);
    h_shr_ri(e, 0, T2, 23 - DSP_SR_N);
    h_and_ri(e, 0, T2, SR_N);
    h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
    h_and_ri(e, 0, T1, ~(int32_t)clear);
    h_or_rr(e, 0, T1, T2);
    if (carry_reg >= 0) {
        h_or_rr(e, 0, T1, carry_reg);
    }
    h_test_rr(e, 0, T0, T0);
    h_setcc(e, HC_EQ, T2);
    h_shl_ri(e, 0, T2, DSP_SR_Z);
    h_or_rr(e, 0, T1, T2);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T1);
    /* into bits 47..24 */
    h_mov_ri(e, T2, ~((uint64_t)0xFFFFFF << 24));
    h_and_rr(e, 1, acc, T2);
    h_shl_ri(e, 1, T0, 24);
    h_or_rr(e, 1, acc, T0);
    acc_written(t, n);
}

/* the operation, on the accumulators in their registers */
/* T0 is a signed 56-bit value, T3 a six-bit count. Return T0/T4 result/flags. */
static void emit_acc_shift(Tr *t, bool left)
{
    Emitter *e = &t->e;
    if (!left) {
        h_mov_ri(e, T4, 0);
        h_test_rr(e, 0, T3, T3);
        size_t zero = h_jcc(e, HC_EQ);
        h_mov_rr(e, 0, T1, T3);
        h_sub_ri(e, 0, T1, 1);
        h_mov_rr(e, 1, T4, T0);
        h_shr_r1(e, 1, T4);
        h_and_ri(e, 0, T4, 1);
        h_patch(e, zero, e->len);
        h_mov_rr(e, 0, T1, T3);
        h_sar_r1(e, 1, T0);
    } else {
        h_mov_rr(e, 1, T2, T0);
        h_cmp_ri(e, 0, T3, 56);
        size_t wide = h_jcc(e, HC_AE);
        h_mov_ri(e, T1, 55);
        h_sub_rr(e, 0, T1, T3);
        h_sar_r1(e, 1, T2);
        h_add_ri(e, 1, T2, 1);
        h_cmp_ri(e, 1, T2, 1);
        h_setcc(e, HC_A, T2);
        size_t overflow_done = h_jmp(e);
        h_patch(e, wide, e->len);
        h_test_rr(e, 1, T2, T2);
        h_setcc(e, HC_NE, T2);
        h_patch(e, overflow_done, e->len);
        h_mov_rr(e, 0, T4, T2);
        h_shl_ri(e, 0, T4, DSP_SR_V);
        h_shl_ri(e, 0, T2, DSP_SR_L);
        h_or_rr(e, 0, T4, T2);
        h_shl_ri(e, 1, T0, 8);
        h_shr_ri(e, 1, T0, 8);
        h_cmp_ri(e, 0, T3, 56);
        size_t no_carry = h_jcc(e, HC_A);
        h_mov_ri(e, T1, 56);
        h_sub_rr(e, 0, T1, T3);
        h_mov_rr(e, 1, T2, T0);
        h_shr_r1(e, 1, T2);
        h_and_ri(e, 0, T2, 1);
        h_or_rr(e, 0, T4, T2);
        h_patch(e, no_carry, e->len);
        h_mov_rr(e, 0, T1, T3);
        h_shl_r1(e, 1, T0);
        emit_sext56(e, T0);
    }
}

static void emit_alu(Tr *t, const AluOp *a)
{
    Emitter *e = &t->e;
    int acc = acc_reg(a->d);

    switch (a->op) {
    case OP_MOVE:
        break;

    case OP_ADD:
    case OP_SUB:
    case OP_CMP:
    case OP_INC:
    case OP_DEC:
        acc_load(t, a->d);
        if (a->op == OP_INC || a->op == OP_DEC) {
            /* INC/DEC operate at accumulator bit zero, not the word's bit 24. */
            h_mov_ri(e, T1, 1);
        } else {
            emit_src56(t, a, T1);
        }
        emit_addsub56(e, acc, T1, a->op == OP_SUB || a->op == OP_CMP || a->op == OP_DEC);
        /* Arithmetic CCR updates preserve the architectural forever-loop flag. */
        uint32_t clear = SR_EUNZ | SR_V | SR_C | 0xFFFE0000u;
        emit_sr_result(t, clear, T4, T3, a->op == OP_CMP ? -1 : a->d);
        if (a->op != OP_CMP) {
            h_mov_rr(e, 1, acc, T3);
            acc_written(t, a->d);
        }
        break;

    case OP_MAX: {
        /* Preserve flags owed to B before a conditional overwrite. MAX
         * tests N/Z of the wrapped 56-bit B-A result, not host signed B>A. */
        emit_flags_flush(t);
        acc_load(t, 0);
        acc_load(t, 1);
        emit_addsub56(e, acc_reg(1), acc_reg(0), true);
        h_test_rr(e, 1, T3, T3);
        h_setcc(e, HC_G, T4);
        size_t no_transfer = h_jcc(e, HC_G);
        h_mov_rr(e, 1, acc_reg(1), acc_reg(0));
        h_patch(e, no_transfer, e->len);
        acc_written(t, 1);
        emit_sr_result(t, SR_C, T4, -1, -1);
        break;
    }

    case OP_CMPM: {
        acc_load(t, a->d);
        emit_src56(t, a, T1);
        h_mov_rr(e, 1, T0, acc);
        /* Magnitudes are temporary: neither accumulator is written, and
         * the minimum 56-bit value wraps just as dsp_abs56 does. The ABS
         * steps do not contribute status flags to the comparison. */
        h_test_rr(e, 1, T0, T0);
        size_t positive_dst = h_jcc(e, HC_NS);
        h_neg(e, 1, T0);
        emit_sext56(e, T0);
        h_patch(e, positive_dst, e->len);
        h_test_rr(e, 1, T1, T1);
        size_t positive_src = h_jcc(e, HC_NS);
        h_neg(e, 1, T1);
        emit_sext56(e, T1);
        h_patch(e, positive_src, e->len);
        emit_addsub56(e, T0, T1, true);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C, T4, T3, -1);
        break;
    }

    case OP_ADC:
    case OP_SBC: {
        bool sub = a->op == OP_SBC;
        emit_flags_flush(t);
        acc_load(t, a->d);
        emit_src56(t, a, T1);
        emit_addsub56(e, acc, T1, sub);
        /* Preserve both operations' carry/overflow, as dsp_add/sub56 do.
         * Adding the carry to the source first would lose its overflow. */
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SR));
        h_and_ri(e, 0, T0, SR_C);
        size_t no_carry = h_jcc(e, HC_EQ);
        h_mov_rr(e, 0, T0, T4);
        h_mov_ri(e, T1, 1);
        emit_addsub56(e, T3, T1, sub);
        h_or_rr(e, 0, T4, T0);
        h_patch(e, no_carry, e->len);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C, T4, T3, a->d);
        h_mov_rr(e, 1, acc, T3);
        acc_written(t, a->d);
        break;
    }

    case OP_ADDL:
    case OP_ADDR:
    case OP_SUBL:
    case OP_SUBR: {
        /* the destination shifted (its flags in ecx), then the other
         * accumulator added or subtracted (its flags or-ed in) */
        bool left = a->op == OP_ADDL || a->op == OP_SUBL;
        bool sub = a->op == OP_SUBL || a->op == OP_SUBR;
        acc_load(t, a->d);
        acc_load(t, a->d ^ 1);
        h_mov_rr(e, 1, T3, acc);
        if (left) {
            /* dsp_asl56: C = bit 55; V and sticky L record sign overflow. */
            h_mov_rr(e, 1, T0, acc);
            h_shr_ri(e, 1, T0, 55);
            h_and_ri(e, 0, T0, 1);
            h_mov_rr(e, 1, T1, acc);
            h_shr_ri(e, 1, T1, 54);
            h_xor_rr(e, 0, T1, T0);
            h_and_ri(e, 0, T1, 1);
            h_shl_ri(e, 0, T1, DSP_SR_V);
            h_mov_rr(e, 0, T2, T1);
            h_shl_ri(e, 0, T2, DSP_SR_L - DSP_SR_V);
            h_or_rr(e, 0, T1, T2);
            h_or_rr(e, 0, T1, T0);
            h_shl_ri(e, 1, T3, 9);
            h_sar_ri(e, 1, T3, 8);
        } else {
            /* dsp_asr56: C = bit 0; retain the accumulator sign. */
            h_mov_rr(e, 1, T1, acc);
            h_and_ri(e, 0, T1, 1);
            h_sar_ri(e, 1, T3, 1);
        }
        emit_addsub56(e, T3, acc_reg(a->d ^ 1), sub);
        h_or_rr(e, 0, T4, T1);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C | 0xFFFE0000u, T4, T3, a->d);
        h_mov_rr(e, 1, acc, T3);
        acc_written(t, a->d);
        break;
    }

    case OP_TFR:
        emit_src56(t, a, T1);
        h_mov_rr(e, 1, acc, T1);
        acc_written(t, a->d);
        break;

    case OP_CLR:
        emit_flags_flush(t);
        h_xor_rr(e, 0, acc, acc);
        acc_written(t, a->d);
        h_and_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_SR), ~(int32_t)(SR_E | SR_N | SR_V));
        h_or_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_SR), SR_U | SR_Z);
        break;

    case OP_TST:
        acc_load(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V, -1, acc, a->d);
        break;

    case OP_RND:
        acc_load(t, a->d);
        emit_rnd56(t, acc);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ, -1, acc, a->d);
        break;

    case OP_MPY:
    case OP_MPYR:
        emit_mul56(e, a);
        h_mov_rr(e, 1, acc, T0);
        if (a->op == OP_MPYR) {
            emit_rnd56(t, acc);
        }
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | ((a->mul_imm || a->mul_extended) ? 0xFFFE0000u : 0),
                       -1, acc, a->d);
        break;

    case OP_MAC:
    case OP_MACR:
        acc_load(t, a->d);
        if (a->mac_shift24) h_sar_ri(e, 1, acc, 24);
        emit_mul56(e, a);
        if (a->op == OP_MACR) {
            h_mov_rr(e, 1, T3, acc);
            h_add_rr(e, 1, T3, T0);
            emit_rnd56_value(t, T3, true);
            h_mov_rr(e, 1, T0, T3);
            emit_sext56(e, T0);
            h_cmp_rr(e, 1, T0, T3);
            h_setcc(e, HC_NE, T4);
            h_mov_rr(e, 0, T0, T4);
            h_shl_ri(e, 0, T4, DSP_SR_V);
            h_shl_ri(e, 0, T0, DSP_SR_L);
            h_or_rr(e, 0, T4, T0);
            emit_sext56(e, T3);
        } else {
            emit_addsub56(e, acc, T0, false);
            h_and_ri(e, 0, T4, ~(int32_t)SR_C);
        }
        /* V/L include rounding overflow; carry remains untouched. */
        emit_sr_result(t, SR_EUNZ | SR_V | ((a->mul_imm || a->mul_extended) ? 0xFFFE0000u : 0), T4, T3, a->d);
        h_mov_rr(e, 1, acc, T3);
        acc_written(t, a->d);
        break;

    case OP_ASL:
        acc_load(t, a->d);
        /* dsp_asl56: C = bit 55; V and sticky L record sign overflow. */
        h_mov_rr(e, 1, T0, acc);
        h_shr_ri(e, 1, T0, 55);
        h_and_ri(e, 0, T0, 1);
        h_mov_rr(e, 1, T2, acc);
        h_shr_ri(e, 1, T2, 54);
        h_xor_rr(e, 0, T2, T0);
        h_and_ri(e, 0, T2, 1);
        h_shl_ri(e, 0, T2, DSP_SR_V);
        h_mov_rr(e, 0, T4, T0);
        h_or_rr(e, 0, T4, T2);
        h_mov_rr(e, 0, T0, T2);
        h_shl_ri(e, 0, T0, DSP_SR_L - DSP_SR_V);
        h_or_rr(e, 0, T4, T0);
        h_shl_ri(e, 1, acc, 9);
        h_sar_ri(e, 1, acc, 8);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C | 0xFFFE0000u, T4, acc, a->d);
        break;

    case OP_MERGE: {
        /* E/U/C/L remain the prior instruction's, even if its result is
         * cached in the accumulator that MERGE is about to overwrite. */
        emit_flags_flush(t);
        acc_load(t, a->d);
        if (a->src == DSP_REG_A1 || a->src == DSP_REG_B1) {
            unsigned n = a->src - DSP_REG_A1;
            acc_load(t, n);
            h_mov_rr(e, 1, T2, acc_reg(n));
            h_shr_ri(e, 1, T2, 24);
        } else h_ld32(e, T2, REG_CORE, REGOFF(a->src));
        h_mov_rr(e, 1, T0, acc);
        h_shr_ri(e, 1, T0, 24);
        h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T1, 1u << DSP_SR_SA);
        size_t ordinary = h_jcc(e, HC_EQ);
        h_and_ri(e, 0, T2, 0xff00);
        h_shl_ri(e, 0, T2, 8);
        h_and_ri(e, 0, T0, 0xffff);
        size_t merged = h_jmp(e);
        h_patch(e, ordinary, e->len);
        h_and_ri(e, 0, T2, 0xfff);
        h_shl_ri(e, 0, T2, 12);
        h_and_ri(e, 0, T0, 0xfff);
        h_patch(e, merged, e->len);
        h_or_rr(e, 0, T0, T2);
        emit_a1_result(t, a->d, SR_N | SR_Z | SR_V, -1);
        break;
    }

    case OP_INSERT: {
        acc_load(t, a->d);
        if (a->src == DSP_REG_A0 || a->src == DSP_REG_B0) acc_load(t, a->src - DSP_REG_A0);
        if (a->src2 == DSP_REG_A1 || a->src2 == DSP_REG_B1) acc_load(t, a->src2 - DSP_REG_A1);
        if (a->src == DSP_REG_A0 || a->src == DSP_REG_B0) {
            h_mov_rr(e, 1, T4, acc_reg(a->src - DSP_REG_A0));
            h_and_ri(e, 0, T4, 0xffffff);
        } else h_ld32(e, T4, REG_CORE, REGOFF(a->src));
        if (a->src2 == SRC_IMM) h_mov_ri(e, T3, a->imm);
        else if (a->src2 == DSP_REG_A1 || a->src2 == DSP_REG_B1) {
            h_mov_rr(e, 1, T3, acc_reg(a->src2 - DSP_REG_A1));
            h_shr_ri(e, 1, T3, 24);
        } else h_ld32(e, T3, REG_CORE, REGOFF(a->src2));
        h_mov_rr(e, 1, T0, acc);
        h_shl_ri(e, 1, T0, 8);
        h_shr_ri(e, 1, T0, 8);
        h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T1, 1u << DSP_SR_SA);
        size_t ordinary = h_jcc(e, HC_EQ);
        h_shr_ri(e, 0, T4, 8);
        h_mov_rr(e, 1, T2, T0);
        h_shr_ri(e, 1, T2, 8);
        h_and_ri(e, 0, T2, 0xffff);
        h_shr_ri(e, 1, T0, 32);
        h_shl_ri(e, 1, T0, 16);
        h_or_rr(e, 1, T0, T2);
        h_mov_rr(e, 0, T2, T3);
        h_shr_ri(e, 0, T2, 16);
        h_mov_rr(e, 0, T1, T3);
        h_shr_ri(e, 0, T1, 8);
        h_sub_ri(e, 0, T1, 16);
        size_t decoded = h_jmp(e);
        h_patch(e, ordinary, e->len);
        h_mov_rr(e, 0, T2, T3);
        h_shr_ri(e, 0, T2, 12);
        h_mov_rr(e, 0, T1, T3);
        h_patch(e, decoded, e->len);
        h_and_ri(e, 0, T1, 63);
        h_mov_rr(e, 0, T3, T1);
        h_and_ri(e, 0, T2, 63);
        h_mov_rr(e, 0, T1, T2);
        h_mov_ri(e, T2, 1);
        h_shl_r1(e, 1, T2);
        h_sub_ri(e, 1, T2, 1);
        h_and_rr(e, 1, T4, T2);
        h_mov_rr(e, 0, T1, T3);
        h_shl_r1(e, 1, T4);
        h_shl_r1(e, 1, T2);
        h_not(e, 1, T2);
        h_and_rr(e, 1, T0, T2);
        h_or_rr(e, 1, T0, T4);
        h_ld32(e, T3, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T3, 1u << DSP_SR_SA);
        size_t packed = h_jcc(e, HC_EQ);
        h_mov_rr(e, 1, T2, T0);
        h_and_ri(e, 0, T2, 0xffff);
        h_shl_ri(e, 1, T2, 8);
        h_shr_ri(e, 1, T0, 16);
        h_shl_ri(e, 1, T0, 32);
        h_or_rr(e, 1, T0, T2);
        h_patch(e, packed, e->len);
        emit_sext56(e, T0);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C, -1, acc, a->d);
        break;
    }

    case OP_EXTRACT:
    case OP_EXTRACTU: {
        acc_load(t, a->s);
        if (a->src == SRC_IMM) h_mov_ri(e, T3, a->imm);
        else if (a->src == DSP_REG_A1 || a->src == DSP_REG_B1) {
            unsigned n = a->src - DSP_REG_A1;
            acc_load(t, n);
            h_mov_rr(e, 1, T3, acc_reg(n));
            h_shr_ri(e, 1, T3, 24);
        } else h_ld32(e, T3, REG_CORE, REGOFF(a->src));
        h_mov_rr(e, 1, T0, acc_reg(a->s));
        h_shl_ri(e, 1, T0, 8);
        h_shr_ri(e, 1, T0, 8);
        h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T1, 1u << DSP_SR_SA);
        size_t ordinary = h_jcc(e, HC_EQ);
        /* Compact the active EXP/MSP/LSP bits and decode SA's CO layout. */
        h_mov_rr(e, 1, T2, T0);
        h_shr_ri(e, 1, T2, 8);
        h_and_ri(e, 0, T2, 0xffff);
        h_shr_ri(e, 1, T0, 32);
        h_shl_ri(e, 1, T0, 16);
        h_or_rr(e, 1, T0, T2);
        h_mov_rr(e, 0, T2, T3);
        h_shr_ri(e, 0, T2, 16);
        h_mov_rr(e, 0, T1, T3);
        h_shr_ri(e, 0, T1, 8);
        size_t decoded = h_jmp(e);
        h_patch(e, ordinary, e->len);
        h_mov_rr(e, 0, T2, T3);
        h_shr_ri(e, 0, T2, 12);
        h_mov_rr(e, 0, T1, T3);
        h_patch(e, decoded, e->len);
        h_and_ri(e, 0, T1, 63);
        h_and_ri(e, 0, T2, 63);
        h_shr_r1(e, 1, T0);
        h_mov_rr(e, 0, T1, T2);
        h_mov_ri(e, T4, 1);
        h_shl_r1(e, 1, T4);
        h_sub_ri(e, 1, T4, 1);
        h_and_rr(e, 1, T0, T4);
        if (a->op == OP_EXTRACT) {
            /* Extend the field's sign, not the source accumulator's sign.
             * Width zero follows our deterministic zero-result policy. */
            h_test_rr(e, 0, T2, T2);
            size_t empty = h_jcc(e, HC_EQ);
            h_mov_ri(e, T1, 64);
            h_sub_rr(e, 0, T1, T2);
            h_shl_r1(e, 1, T0);
            h_sar_r1(e, 1, T0);
            h_patch(e, empty, e->len);
        }
        h_ld32(e, T3, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T3, 1u << DSP_SR_SA);
        size_t packed = h_jcc(e, HC_EQ);
        h_mov_rr(e, 1, T2, T0);
        h_and_ri(e, 0, T2, 0xffff);
        h_shl_ri(e, 1, T2, 8);
        h_shr_ri(e, 1, T0, 16);
        h_shl_ri(e, 1, T0, 32);
        h_or_rr(e, 1, T0, T2);
        h_patch(e, packed, e->len);
        emit_sext56(e, T0);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C, -1, acc, a->d);
        break;
    }

    case OP_CLB: {
        /* CLB preserves E/U/C/L: resolve pending flags before overwriting
         * the accumulator that may still supply their deferred values. */
        emit_flags_flush(t);
        acc_load(t, a->s);
        h_mov_rr(e, 1, T0, acc_reg(a->s));
        h_mov_ri(e, T3, 17); /* 9 - (clz64 - 8), for the 56-bit source */
        h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T1, 1u << DSP_SR_SA);
        size_t ordinary = h_jcc(e, HC_EQ);
        h_mov_rr(e, 1, T2, T0);
        h_shr_ri(e, 1, T2, 8);
        h_and_ri(e, 0, T2, 0xffff);
        h_sar_ri(e, 1, T0, 32);
        h_shl_ri(e, 1, T0, 16);
        h_or_rr(e, 1, T0, T2);
        h_mov_ri(e, T3, 33); /* 40 active bits: 9 - (clz64 - 24) */
        h_patch(e, ordinary, e->len);
        h_test_rr(e, 1, T0, T0);
        size_t zero = h_jcc(e, HC_EQ);
        h_mov_rr(e, 1, T2, T0);
        h_sar_ri(e, 1, T2, 63);
        h_xor_rr(e, 1, T0, T2);
        h_clz64(e, T0);
        h_sub_rr(e, 0, T3, T0);
        h_mov_rr(e, 0, T0, T3);
        size_t counted = h_jmp(e);
        h_patch(e, zero, e->len);
        h_mov_ri(e, T0, 0);
        h_patch(e, counted, e->len);
        h_test_rr(e, 0, T0, T0);
        h_setcc(e, HC_EQ, T4);
        h_setcc(e, HC_S, T2);
        h_shl_ri(e, 0, T4, DSP_SR_Z);
        h_shl_ri(e, 0, T2, DSP_SR_N);
        h_or_rr(e, 0, T4, T2);
        /* Place the signed integer in MSP, clear LSP, extend EXP. */
        h_shl_ri(e, 1, T0, 40);
        h_sar_ri(e, 1, T0, 16);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_N | SR_Z | SR_V, T4, -1, -1);
        break;
    }

    case OP_NORMF: {
        acc_load(t, a->d);
        if (a->shift == DSP_REG_A1 || a->shift == DSP_REG_B1) {
            unsigned n = a->shift - DSP_REG_A1;
            acc_load(t, n);
            h_mov_rr(e, 1, T3, acc_reg(n));
            h_shr_ri(e, 1, T3, 24);
        } else h_ld32(e, T3, REG_CORE, REGOFF(a->shift));
        h_mov_rr(e, 1, T0, acc);
        h_test_ri(e, 0, T3, 0x800000);
        size_t negative = h_jcc(e, HC_NE);
        h_and_ri(e, 0, T3, 63);
        emit_acc_shift(t, false);
        size_t done = h_jmp(e);
        h_patch(e, negative, e->len);
        h_neg(e, 0, T3);
        h_and_ri(e, 0, T3, 63);
        emit_acc_shift(t, true);
        h_patch(e, done, e->len);
        h_and_ri(e, 0, T4, ~(int32_t)SR_C);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | 0xFFFE0000u, T4, acc, a->d);
        break;
    }

    case OP_ASL_R:
    case OP_ASR_R: {
        /* Snapshot the raw control MSP before overwriting either accumulator.
         * No accumulator limiting or scaling applies to the six count bits. */
        acc_load(t, a->s);
        if (a->shift == DSP_REG_A1 || a->shift == DSP_REG_B1) {
            unsigned n = a->shift - DSP_REG_A1;
            acc_load(t, n);
            h_mov_rr(e, 1, T3, acc_reg(n));
            h_shr_ri(e, 1, T3, 24);
        } else h_ld32(e, T3, REG_CORE, REGOFF(a->shift));
        h_and_ri(e, 0, T3, 63);
        h_mov_rr(e, 1, T0, acc_reg(a->s));
        emit_acc_shift(t, a->op == OP_ASL_R);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C | 0xFFFE0000u, T4, acc, a->d);
        break;
    }

    case OP_ASL_N: {
        /* C is the last bit lost; V/L remember every sign transition. */
        int n = a->shift;
        acc_load(t, a->s);
        h_mov_rr(e, 1, T0, acc_reg(a->s));
        h_shl_ri(e, 1, T0, 8);
        h_shr_ri(e, 1, T0, 8);
        h_mov_rr(e, 1, T2, T0);
        if (n <= 56) {
            h_shr_ri(e, 1, T2, 56 - n);
            h_mov_rr(e, 0, T4, T2);
            h_and_ri(e, 0, T4, 1);
        } else {
            /* Every source bit is discarded; the last shifted bit is zero. */
            h_mov_ri(e, T4, 0);
        }
        h_mov_rr(e, 1, T2, acc_reg(a->s));
        if (n < 56) {
            /* All traversed sign bits must be uniform: signed 0 or -1. */
            h_sar_ri(e, 1, T2, 55 - n);
            h_add_ri(e, 1, T2, 1);
            h_cmp_ri(e, 1, T2, 1);
            h_setcc(e, HC_A, T2);
        } else {
            h_test_rr(e, 1, T2, T2);
            h_setcc(e, HC_NE, T2);
        }
        h_shl_ri(e, 0, T2, DSP_SR_V);
        h_or_rr(e, 0, T4, T2);
        h_shl_ri(e, 0, T2, DSP_SR_L - DSP_SR_V);
        h_or_rr(e, 0, T4, T2);
        h_shl_ri(e, 1, T0, n);
        emit_sext56(e, T0);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C | 0xFFFE0000u, T4, acc, a->d);
        break;
    }

    case OP_ASR_N: {
        /* dsp_asr56 by n: C = bit n-1, with sign extension for all counts */
        int n = a->shift;
        acc_load(t, a->s);
        h_mov_rr(e, 1, T0, acc_reg(a->s));
        if (n) {
            h_mov_rr(e, 1, T4, T0);
            h_shr_ri(e, 1, T4, n - 1);
            h_and_ri(e, 0, T4, 1);
        } else {
            h_mov_ri(e, T4, 0);
        }
        h_sar_ri(e, 1, T0, n);
        h_mov_rr(e, 1, acc, T0);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C | 0xFFFE0000u, T4, acc, a->d);
        break;
    }

    case OP_ASR:
        acc_load(t, a->d);
        /* dsp_asr56: C = bit 0; retain the accumulator sign. */
        h_mov_rr(e, 1, T4, acc);
        h_and_ri(e, 0, T4, 1);
        h_sar_ri(e, 1, acc, 1);
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V | SR_C | 0xFFFE0000u, T4, acc, a->d);
        break;

    case OP_NEG:
    case OP_ABS: {
        size_t j = 0;
        acc_load(t, a->d);
        /* overflow when the value is the most negative one */
        h_mov_ri(e, T0, (uint64_t)-((int64_t)1 << 55));
        h_cmp_rr(e, 1, acc, T0);
        h_setcc(e, HC_EQ, T4);
        h_mov_rr(e, 0, T2, T4);
        h_shl_ri(e, 0, T4, DSP_SR_V);
        h_shl_ri(e, 0, T2, DSP_SR_L);
        h_or_rr(e, 0, T4, T2);
        if (a->op == OP_ABS) {
            h_test_rr(e, 1, acc, acc);
            j = h_jcc(e, HC_NS);
        }
        h_neg(e, 1, acc);
        emit_sext56(e, acc);
        if (a->op == OP_ABS) {
            h_patch(e, j, e->len);
        }
        acc_written(t, a->d);
        emit_sr_result(t, SR_EUNZ | SR_V, T4, acc, a->d);
        break;
    }

    case OP_NOT:
    case OP_AND:
    case OP_OR:
    case OP_EOR:
        emit_flags_flush(t);
        acc_load(t, a->d);
        h_mov_rr(e, 1, T0, acc);
        h_shr_ri(e, 1, T0, 24);
        h_and_ri(e, 0, T0, 0xFFFFFF);
        switch (a->op) {
        case OP_NOT:
            h_not(e, 0, T0);
            h_and_ri(e, 0, T0, 0xFFFFFF);
            break;
        case OP_AND:
            if (a->src == SRC_IMM) {
                h_and_ri(e, 0, T0, a->imm & 0xFFFFFF);
            } else {
                h_and_r_mem32(e, T0, REG_CORE, REGOFF(a->src));
            }
            break;
        case OP_OR:
            if (a->src == SRC_IMM) {
                h_or_ri(e, 0, T0, a->imm & 0xFFFFFF);
            } else {
                h_or_r_mem32(e, T0, REG_CORE, REGOFF(a->src));
            }
            break;
        case OP_EOR:
            if (a->src == SRC_IMM) {
                h_xor_ri(e, 0, T0, a->imm & 0xFFFFFF);
            } else {
                h_xor_r_mem32(e, T0, REG_CORE, REGOFF(a->src));
            }
            break;
        }
        emit_a1_result(t, a->d, SR_N | SR_Z | SR_V, -1);
        break;

    case OP_LSL_R:
    case OP_LSR_R: {
        emit_flags_flush(t);
        acc_load(t, a->d);
        if (a->src == DSP_REG_A1 || a->src == DSP_REG_B1) {
            unsigned n = a->src - DSP_REG_A1;
            acc_load(t, n);
            h_mov_rr(e, 1, T3, acc_reg(n));
            h_shr_ri(e, 1, T3, 24);
            h_and_ri(e, 0, T3, 0xffffff);
        } else h_ld32(e, T3, REG_CORE, REGOFF(a->src));
        h_mov_rr(e, 1, T0, acc);
        h_shr_ri(e, 1, T0, 24);
        h_and_ri(e, 0, T0, 0xffffff);
        h_mov_ri(e, T2, 24);
        h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T1, 1u << DSP_SR_SA);
        size_t ordinary = h_jcc(e, HC_EQ);
        h_shr_ri(e, 0, T3, 8);
        h_shr_ri(e, 0, T0, 8);
        h_mov_ri(e, T2, 16);
        h_patch(e, ordinary, e->len);
        h_mov_ri(e, T4, 0);
        h_test_rr(e, 0, T3, T3);
        size_t zero = h_jcc(e, HC_EQ);
        h_cmp_rr(e, 0, T3, T2);
        size_t oversized = h_jcc(e, HC_A);
        h_mov_rr(e, 1, T4, T0);
        if (a->op == OP_LSL_R) {
            h_mov_rr(e, 0, T1, T2);
            h_sub_rr(e, 0, T1, T3);
        } else {
            h_mov_rr(e, 0, T1, T3);
            h_sub_ri(e, 0, T1, 1);
        }
        h_shr_r1(e, 0, T4);
        h_and_ri(e, 0, T4, 1);
        h_mov_rr(e, 0, T1, T3);
        if (a->op == OP_LSL_R) h_shl_r1(e, 0, T0);
        else h_shr_r1(e, 0, T0);
        h_mov_rr(e, 0, T1, T2);
        h_mov_ri(e, T2, 1);
        h_shl_r1(e, 0, T2);
        h_sub_ri(e, 0, T2, 1);
        h_and_rr(e, 0, T0, T2);
        size_t shifted = h_jmp(e);
        h_patch(e, oversized, e->len);
        h_mov_ri(e, T0, 0);
        h_patch(e, shifted, e->len);
        h_patch(e, zero, e->len);
        h_ld32(e, T1, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T1, 1u << DSP_SR_SA);
        size_t packed = h_jcc(e, HC_EQ);
        h_shl_ri(e, 0, T0, 8);
        h_patch(e, packed, e->len);
        emit_a1_result(t, a->d, SR_C | SR_N | SR_Z | SR_V, T4);
        break;
    }

    case OP_LSL:
    case OP_LSR:
    case OP_ROL:
    case OP_ROR: {
        unsigned shift = a->src == SRC_IMM ? a->shift : 1;
        emit_flags_flush(t);
        acc_load(t, a->d);
        h_mov_rr(e, 1, T0, acc);
        h_shr_ri(e, 1, T0, 24);
        h_and_ri(e, 0, T0, 0xFFFFFF);
        h_mov_rr(e, 0, T4, T0);
        if (!shift) {
            h_mov_ri(e, T4, 0);
        } else if (a->op == OP_LSL || a->op == OP_ROL) {
            if (shift <= 24) {
                h_shr_ri(e, 0, T4, 24 - shift);
                if (shift != 1) {
                    h_and_ri(e, 0, T4, 1);
                }
            } else {
                h_mov_ri(e, T4, 0);
            }
            if (shift < 24) {
                h_shl_ri(e, 0, T0, shift);
                h_and_ri(e, 0, T0, 0xFFFFFF);
            } else {
                h_mov_ri(e, T0, 0);
            }
            if (a->op == OP_ROL) {
                h_ld32(e, T2, REG_CORE, REGOFF(DSP_REG_SR));
                h_and_ri(e, 0, T2, SR_C);
                h_or_rr(e, 0, T0, T2);
            }
        } else {
            if (shift <= 24) {
                h_shr_ri(e, 0, T4, shift - 1);
                h_and_ri(e, 0, T4, 1);
            } else {
                h_mov_ri(e, T4, 0);
            }
            if (shift < 24) {
                h_shr_ri(e, 0, T0, shift);
            } else {
                h_mov_ri(e, T0, 0);
            }
            if (a->op == OP_ROR) {
                h_ld32(e, T2, REG_CORE, REGOFF(DSP_REG_SR));
                h_and_ri(e, 0, T2, SR_C);
                h_shl_ri(e, 0, T2, 23);
                h_or_rr(e, 0, T0, T2);
            }
        }
        emit_a1_result(t, a->d, SR_C | SR_N | SR_Z | SR_V, T4);
        break;
    }

    default:
        g_assert_not_reached();
    }
}

/* --- the instructions --- */


static bool alu_supported(uint32_t code)
{
    AluOp a;
    decode_alu(code, &a);
    return a.op != OP_UNSUPPORTED;
}

/* All parallel move formats are native. In the immediate format, register
 * slots 0..3 select the register/register and address-update encodings;
 * in the single-memory format they select long X/Y moves instead. Thus
 * no reachable move operand requires fallback; only reserved ALU bytes do.
 * The exhaustive test checks this against every 24-bit encoding. */
static bool pm_supported(const Insn *in)
{
    return alu_supported(in->inst & 0xFF);
}

/* X aliases start before the end of xram[]; they must use mapped access. */
static bool single_ram_address(bool is_gp, int space, uint32_t address)
{
    return (space == DSP_SPACE_X && address < DSP_XRAM_FAST) ||
           (space == DSP_SPACE_Y && address < (is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE));
}
#ifdef DSPJIT_TEST
int dspjit_test_single_ram_address(int space, uint32_t address)
{
    return single_ram_address(true, space, address);
}
#endif

/* Class II: snapshot the limited accumulator and bus input register,
 * run the ALU, then store the accumulator word and replace it with input. */
static void emit_pm_0(Tr *t, const Insn *in, const AluOp *a)
{
    Emitter *e = &t->e;
    uint32_t inst = in->inst;
    unsigned space = (inst >> 15) & 1, d = (inst >> 16) & 1;
    Ea ea;
    emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
    if (ea.kind == EA_IMM) { ea.kind = EA_ABS; ea.abs = ea.imm; }
    bool fixed_ram = ea.kind == EA_ABS && single_ram_address(t->core->is_gp, space, ea.abs);
    int ramoff = fixed_ram ? (space ? OFF(yram) : OFF(xram)) + ea.abs * 4 : 0;
    if (!fixed_ram) ea_addr_reg(t, &ea);
    emit_read_reg(t, DSP_REG_A + d, V1);
    emit_read_reg(t, DSP_REG_X0 + space * 2, V2);
    emit_alu(t, a);
    if (fixed_ram) h_st32(e, REG_CORE, ramoff, V1);
    else emit_write_mem(t, space, ea.reg, V1);
    emit_write_reg(t, DSP_REG_A + d, V2);
}

/* Memory move plus accumulator-to-opposite-bus register transfer. Both
 * sources (including limiter effects) are sampled before the parallel ALU. */
static void emit_pm_1(Tr *t, const Insn *in, const AluOp *a)
{
    Emitter *e = &t->e;
    uint32_t inst = in->inst;
    unsigned space = (inst >> 14) & 1;
    static const int regs[2][4] = {
        {DSP_REG_X0, DSP_REG_X1, DSP_REG_A, DSP_REG_B},
        {DSP_REG_Y0, DSP_REG_Y1, DSP_REG_A, DSP_REG_B}
    };
    int primary = regs[space][(inst >> (space ? 16 : 18)) & 3];
    int source = DSP_REG_A + ((inst >> (space ? 19 : 17)) & 1);
    int destination = (space ? DSP_REG_X0 : DSP_REG_Y0) + ((inst >> (space ? 18 : 16)) & 1);
    bool load = (inst & (1 << 15)) != 0;
    Ea ea;
    emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
    if (!load && ea.kind == EA_IMM) { ea.kind = EA_ABS; ea.abs = ea.imm; }
    bool fixed_ram = ea.kind == EA_ABS && single_ram_address(t->core->is_gp, space, ea.abs);
    int ramoff = fixed_ram ? (space ? OFF(yram) : OFF(xram)) + ea.abs * 4 : 0;
    if (load) {
        if (ea.kind == EA_IMM) h_mov_ri(e, V1, ea.imm);
        else if (fixed_ram) h_ld32(e, V1, REG_CORE, ramoff);
        else emit_read_mem(t, space, ea_addr_reg(t, &ea), V1);
    } else {
        if (!fixed_ram) ea_addr_reg(t, &ea);
        emit_read_reg(t, primary, V1);
    }
    emit_read_reg(t, source, V2);
    emit_alu(t, a);
    if (load) {
        emit_write_reg(t, primary, V1);
        /* pm_1 also publishes the accumulator's pseudo-register slot.
         * Preserve that interpreter-visible state in addition to A0/A1/A2. */
        if (primary == DSP_REG_A || primary == DSP_REG_B)
            h_st32(e, REG_CORE, REGOFF(primary), V1);
    } else {
        if (fixed_ram) h_st32(e, REG_CORE, ramoff, V1);
        else emit_write_mem(t, space, ea.reg, V1);
    }
    emit_write_reg(t, destination, V2);
}

static void emit_pm_2(Tr *t, const Insn *in, const AluOp *a)
{
    Emitter *e = &t->e;
    uint32_t inst = in->inst;

    if ((inst & 0xffff00) == 0x200000) {
        emit_alu(t, a);
        return;
    }
    if ((inst & 0xffe000) == 0x204000) {
        Ea ea;
        emit_calc_ea(t, (inst >> 8) & 0x1F, in->ext, EA1, &ea);
        emit_alu(t, a);
        return;
    }
    if ((inst & 0xfc0000) == 0x200000) {
        /* S,D */
        int src = (inst >> 13) & 0x1F, dst = (inst >> 8) & 0x1F;
        if (dst < 4) {
            /* A discarded accumulator read can still set the limiter flag.
             * Other source values cannot affect a zero-width destination. */
            if (src == DSP_REG_A || src == DSP_REG_B) {
                emit_read_reg(t, src, V1);
            }
            emit_alu(t, a);
            h_st32_imm(e, REG_CORE, REGOFF(dst), 0);
        } else if (src == dst && (src < DSP_REG_A0 || src > DSP_REG_B)) {
            /* The ALU does not modify data/address registers. Canonicalize
             * in place rather than saving and restoring an identical value.
             * Accumulator parts are excluded: their pre-ALU value matters. */
            emit_alu(t, a);
            h_and_mem32_imm(e, REG_CORE, REGOFF(dst),
                           src <= DSP_REG_Y1 ? 0xFFFFFF : 0xFFFF);
        } else {
            emit_read_reg(t, src, V1);
            emit_alu(t, a);
            emit_write_reg(t, dst, V1);
        }
        return;
    }
    /* #xx,D (emu_pm_3) */
    {
        int dst = (inst >> 16) & 0x1F;
        uint32_t v = (inst >> 8) & 0xFF;
        if ((dst >= DSP_REG_X0 && dst <= DSP_REG_Y1) || dst == DSP_REG_A || dst == DSP_REG_B) {
            v <<= 16;
        }
        emit_alu(t, a);
        h_mov_ri(e, V1, v);
        emit_write_reg(t, dst, V1);
    }
}

/* A paired access is direct only when both banks contain ordinary RAM. */
static bool paired_ram_address(bool is_gp, uint32_t address)
{
    return address < DSP_XRAM_FAST && address < (is_gp ? DSP_GP_YRAM_SIZE : DSP_EP_YRAM_SIZE);
}
#ifdef DSPJIT_TEST
int dspjit_test_paired_ram_address(uint32_t address)
{
    return paired_ram_address(true, address);
}
#endif

static void emit_pm_4x(Tr *t, const Insn *in, const AluOp *a)
{
    Emitter *e = &t->e;
    uint32_t inst = in->inst;
    uint32_t value = (inst >> 8) & 0x3F;
    int numreg = ((inst >> 16) & 3) | ((inst >> 17) & 4);
    bool write = inst & (1 << 15);
    Ea ea;

    if (inst & (1 << 14)) {
        emit_calc_ea(t, value, in->ext, EA1, &ea);
    } else {
        ea.kind = EA_ABS;
        ea.reg = EA1;
        ea.abs = value;
    }
    if (ea.kind == EA_IMM) {
        /* the interpreter treats the immediate as an address here */
        ea.kind = EA_ABS;
        ea.abs = ea.imm;
    }
    bool fixed_ram = ea.kind == EA_ABS && paired_ram_address(t->core->is_gp, ea.abs);
    int addr = fixed_ram ? 0 : ea_addr_reg(t, &ea);

    if (write) {
        /* Both constant addresses are in RAM; sample both words before ALU. */
        if (fixed_ram) {
            h_ld32(e, V1, REG_CORE, OFF(xram) + ea.abs * 4);
            h_ld32(e, V2, REG_CORE, OFF(yram) + ea.abs * 4);
        } else {
            emit_read_x(t, addr, V1);
            emit_read_y(t, addr, V2);
        }
    } else {
        switch (numreg) {
        case 0: /* A10 */
        case 1:
            emit_read_reg(t, DSP_REG_A1 + numreg, V1);
            emit_read_reg(t, DSP_REG_A0 + numreg, V2);
            break;
        case 2: /* X */
        case 3:
            emit_read_reg(t, DSP_REG_X1 + (numreg - 2) * 2, V1);
            emit_read_reg(t, DSP_REG_X0 + (numreg - 2) * 2, V2);
            break;
        case 4: /* A */
        case 5: {
            /* limited: the low part is all ones or all zeros */
            int n = numreg - 4;
            size_t j, fits_zero = 0;
            acc_load(t, n);
            emit_acc_limit(t, n, V1);
            /* Use the same scaled fit test as emit_acc_limit: the low
             * word is replaced only when the high-word read limited. */
            h_mov_rr(e, 1, V2, acc_reg(n));
            h_and_ri(e, 0, V2, 0xFFFFFF);
            h_mov_rr(e, 1, T2, acc_reg(n));
            if (t->mode == 2) {
                h_shr_ri(e, 1, T2, 46);
                h_and_ri(e, 0, T2, 0x3FD);
                fits_zero = h_jcc(e, HC_EQ);
                h_cmp_ri(e, 0, T2, 0x3FD);
                j = h_jcc(e, HC_EQ);
            } else {
                h_sar_ri(e, 1, T2, t->mode == 1 ? 48 : 47);
                h_add_ri(e, 1, T2, 1);
                h_cmp_ri(e, 1, T2, 1);
                j = h_jcc(e, HC_BE);
            }
            h_mov_rr(e, 0, V2, V1);
            h_shr_ri(e, 0, V2, 23);
            h_and_ri(e, 0, V2, 1);
            h_sub_ri(e, 0, V2, 1);
            h_and_ri(e, 0, V2, 0xFFFFFF);
            h_patch(e, j, e->len);
            if (t->mode == 2) h_patch(e, fits_zero, e->len);
            break;
        }
        case 6: /* AB */
            emit_acc_limit(t, 0, V1);
            emit_acc_limit(t, 1, V2);
            break;
        case 7: /* BA */
            emit_acc_limit(t, 1, V1);
            emit_acc_limit(t, 0, V2);
            break;
        }
    }

    emit_alu(t, a);

    if (write) {
        switch (numreg) {
        case 0:
        case 1:
            emit_write_reg(t, DSP_REG_A1 + numreg, V1);
            emit_write_reg(t, DSP_REG_A0 + numreg, V2);
            break;
        case 2:
        case 3:
            emit_write_reg(t, DSP_REG_X1 + (numreg - 2) * 2, V1);
            emit_write_reg(t, DSP_REG_X0 + (numreg - 2) * 2, V2);
            break;
        case 4:
        case 5: {
            int n = numreg - 4;
            int acc = acc_reg(n);
            /* The flags belong to the ALU result before the parallel load
             * replaces it, just as in emit_write_reg's accumulator path. */
            if (t->lazy_acc == n) emit_flags_flush(t);
            /* A0 = V2, A1 = V1, A2 = sign of V1 */
            h_mov_rr(e, 1, acc, V1);
            h_shl_ri(e, 1, acc, 40);
            h_sar_ri(e, 1, acc, 16);
            h_or_rr(e, 1, acc, V2);
            acc_written(t, n);
            break;
        }
        case 6:
            emit_write_reg(t, DSP_REG_A, V1);
            emit_write_reg(t, DSP_REG_B, V2);
            break;
        case 7:
            emit_write_reg(t, DSP_REG_B, V1);
            emit_write_reg(t, DSP_REG_A, V2);
            break;
        }
    } else {
        if (fixed_ram) {
            h_st32(e, REG_CORE, OFF(xram) + ea.abs * 4, V1);
            h_st32(e, REG_CORE, OFF(yram) + ea.abs * 4, V2);
        } else {
            emit_write_x(t, addr, V1);
            emit_write_y(t, addr, V2);
        }
    }
}

static void emit_pm_5(Tr *t, const Insn *in, const AluOp *a)
{
    Emitter *e = &t->e;
    uint32_t inst = in->inst;
    uint32_t value = (inst >> 8) & 0x3F;
    int memspace = (inst >> 19) & 1;
    int numreg = ((inst >> 16) & 7) | ((inst >> 17) & 0x18);
    bool write = inst & (1 << 15);
    Ea ea;

    if (inst & (1 << 14)) {
        emit_calc_ea(t, value, in->ext, EA1, &ea);
    } else {
        ea.kind = EA_ABS;
        ea.reg = EA1;
        ea.abs = value;
    }

    if (!write && ea.kind == EA_IMM) {
        /* Store-direction immediate tags remain addresses, not values. */
        ea.kind = EA_ABS;
        ea.abs = ea.imm;
    }
    bool fixed_ram = ea.kind == EA_ABS && single_ram_address(t->core->is_gp, memspace, ea.abs);
    int ramoff = fixed_ram ? (memspace ? OFF(yram) : OFF(xram)) + ea.abs * 4 : 0;

    if (write) {
        if (fixed_ram) {
            h_ld32(e, V1, REG_CORE, ramoff);
        } else if (ea.kind == EA_IMM) {
            h_mov_ri(e, V1, ea.imm);
        } else {
            emit_read_mem(t, memspace, ea_addr_reg(t, &ea), V1);
        }
    } else {
        if (!fixed_ram) ea_addr_reg(t, &ea);
        emit_read_reg(t, numreg, V1);
    }

    emit_alu(t, a);

    if (write) {
        emit_write_reg(t, numreg, V1);
    } else {
        if (fixed_ram) h_st32(e, REG_CORE, ramoff, V1);
        else emit_write_mem(t, memspace, ea.reg, V1);
    }
}

static void emit_pm_8(Tr *t, const Insn *in, const AluOp *a)
{
    uint32_t inst = in->inst;
    static const int regs1[4] = { DSP_REG_X0, DSP_REG_X1, DSP_REG_A, DSP_REG_B };
    static const int regs2[4] = { DSP_REG_Y0, DSP_REG_Y1, DSP_REG_A, DSP_REG_B };
    uint32_t ea1 = (inst >> 8) & 0x1F;
    uint32_t ea2 = ((inst >> 13) & 3) | ((inst >> 17) & 0x18);
    int numreg1 = regs1[(inst >> 18) & 3];
    int numreg2 = regs2[(inst >> 16) & 3];
    bool write1 = inst & (1 << 15);
    bool write2 = inst & (1 << 22);
    Ea e1, e2;

    if ((ea1 >> 3) == 0) {
        ea1 |= 1 << 5;
    }
    if ((ea1 & (1 << 2)) == 0) {
        ea2 |= 1 << 2;
    }
    if ((ea2 >> 3) == 0) {
        ea2 |= 1 << 5;
    }

    emit_calc_ea(t, ea1, in->ext, EA1, &e1);
    emit_calc_ea(t, ea2, in->ext, EA2, &e2);

    if (write1) {
        emit_read_x(t, EA1, V1);
    } else {
        emit_read_reg(t, numreg1, V1);
    }
    if (write2) {
        emit_read_y(t, EA2, V2);
    } else {
        emit_read_reg(t, numreg2, V2);
    }

    emit_alu(t, a);

    if (write1) {
        emit_write_reg(t, numreg1, V1);
    } else {
        emit_write_x(t, EA1, V1);
    }
    if (write2) {
        emit_write_reg(t, numreg2, V2);
    } else {
        emit_write_y(t, EA2, V2);
    }
}

static void emit_parallel(Tr *t, const Insn *in)
{
    uint32_t inst = in->inst;
    int type = (inst >> 20) & 0xF;
    AluOp a;

    decode_alu(inst & 0xFF, &a);
    switch (type) {
    case 0:
        emit_pm_0(t, in, &a);
        break;
    case 1:
        emit_pm_1(t, in, &a);
        break;
    case 2:
    case 3:
        emit_pm_2(t, in, &a);
        break;
    case 4:
        if ((inst & 0xf40000) == 0x400000) {
            emit_pm_4x(t, in, &a);
        } else {
            emit_pm_5(t, in, &a);
        }
        break;
    case 5:
    case 6:
    case 7:
        emit_pm_5(t, in, &a);
        break;
    default:
        emit_pm_8(t, in, &a);
        break;
    }
}

/* the non-parallel instructions the translator does */
enum {
    NP_NONE,
    NP_NOP,
    NP_MOVE_XY_SHORT,   /* move X/Y:(Rn + xxx) <-> R, 7-bit offset */
    NP_MOVE_XY_LONG_SPECIAL, /* offset moves with control-register effects */
    NP_MOVE_XY_LONG,     /* move X/Y:(Rn + xxxx) <-> R, a second word */
    NP_LRA,            /* load current-PC-relative address, without branching */
    NP_LUA,
    NP_LUA_REL,
    NP_ALU_IMM,         /* nonparallel arithmetic/logic: an AluOp (np_alu) */
    NP_STATUS_IMM,      /* raw ANDI/ORI CCR or OMR byte logic */
    NP_STATUS_MODE,     /* MR byte logic: retire and reselect scale/LF */
    NP_DIV,             /* one non-restoring divide step */
    NP_VSL,
    NP_NORM,            /* flag-controlled shift and 16-bit Rn update */
    NP_MOVEP_EA,        /* movep [X or Y]:ea <-> [X or Y]:pp */
    NP_MOVEP_REG,
    NP_MOVEP_P,       /* program/peripheral transfer, with P invalidation */
    NP_MOVEP_SPECIAL, /* peripheral access with control/stack effects */
    NP_CMPU,
    NP_TCC,
    NP_MOVEC_REG,
    NP_MOVEC_SR,
    NP_MOVEM_P_READ,
    NP_MOVEM_P_WRITE,
    NP_MOVEM_P_SPECIAL, /* control effects plus possible P invalidation */
    NP_BIT_MEM,
    NP_BIT_REG,
    NP_BIT_CONTROL,     /* status, stack and loop bit operations */
    NP_BIT_SR_UPPER,
    NP_MOVEC_EA,
    NP_MOVEC_IMM,
    NP_MOVEC_SPECIAL, /* control side effects retire through post exactly once */
};

static void emit_cc(Emitter *e, int cc);

/* the AluOp of a nonparallel arithmetic/logic instruction; whether it is one */
static bool np_alu(const Insn *in, AluOp *a)
{
    const char *name = in->d.name;
    uint32_t inst = in->inst;

    memset(a, 0, sizeof(*a));
    a->src = SRC_IMM;
    a->d = (inst >> 3) & 1;
    if (!strcmp(name, "mpyi #xxxx, S, D") || !strcmp(name, "mpyri #xxxx, S, D") ||
        !strcmp(name, "maci #xxxx, S, D") || !strcmp(name, "macri #xxxx, S, D")) {
        static const int sources[] = {DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1};
        a->op = name[1] == 'a' ? (name[3] == 'r' ? OP_MACR : OP_MAC) :
                                (name[3] == 'r' ? OP_MPYR : OP_MPY);
        a->mul_imm = true;
        a->imm = in->ext;
        a->src2 = sources[(inst >> 4) & 3];
        a->minus = (inst >> 2) & 1;
        return true;
    }
    if (!strcmp(name, "mpy S, #n, D") || !strcmp(name, "mpyr S, #n, D") ||
        !strcmp(name, "mac S, #n, D") || !strcmp(name, "macr S1, S2, D")) {
        static const int sources[] = {DSP_REG_Y1, DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1};
        a->op = name[1] == 'a' ? (name[3] == 'r' ? OP_MACR : OP_MAC) :
                                (name[3] == 'r' ? OP_MPYR : OP_MPY);
        a->mul_imm = true;
        unsigned shift = (inst >> 8) & 31;
        a->imm = shift >= 1 && shift <= 23 ? 1u << (23 - shift) : 0;
        a->src2 = sources[(inst >> 4) & 3];
        a->minus = (inst >> 2) & 1;
        return true;
    }
    if (!strcmp(name, "mpy_s_u S1, S2, D") || !strcmp(name, "mac_s_u S1, S2, D") ||
        !strcmp(name, "dmac S1, S2, D")) {
        static const int first[] = {4,6,5,7,4,6,5,7,5,7,4,6,7,4,6,5};
        static const int second[] = {4,6,4,6,7,4,6,5,5,7,5,7,4,6,5,7};
        bool shift = name[0] == 'd';
        unsigned mode = shift ? (((inst >> 7) & 2) | ((inst >> 6) & 1)) : ((inst & 64) ? 3 : 2);
        a->op = name[0] == 'm' && name[1] == 'p' ? OP_MPY : OP_MAC;
        a->d = (inst >> 5) & 1;
        a->src = first[inst & 15]; a->src2 = second[inst & 15];
        a->mul_unsigned1 = (mode & 1) != 0; a->mul_unsigned2 = (mode & 2) != 0;
        a->mul_extended = true;
        a->mac_shift24 = shift;
        a->minus = (inst >> 4) & 1;
        return true;
    }
    if (!strcmp(name, "normf S, D")) {
        static const int controls[] = {DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1, DSP_REG_A1, DSP_REG_B1};
        a->op = OP_NORMF; a->d = inst & 1;
        a->shift = controls[((inst >> 1) & 7) - 2];
        return true;
    }
    if (!strcmp(name, "inc D") || !strcmp(name, "dec D")) {
        a->op = name[0] == 'i' ? OP_INC : OP_DEC;
        a->d = inst & 1;
        return true;
    }
    if (!strcmp(name, "sub #xx, D") || !strcmp(name, "sub #xxxx, D")) {
        a->op = OP_SUB;
        a->imm = !strcmp(name, "sub #xx, D") ? (inst >> 8) & 0x3F : in->ext;
        return true;
    }
    if (!strcmp(name, "add #xx, D")) {
        a->op = OP_ADD;
        a->imm = (inst >> 8) & 0x3F;
        return true;
    }
    if (!strcmp(name, "add #xxxx, D")) {
        a->op = OP_ADD;
        a->imm = in->ext;
        return true;
    }
    if (!strcmp(name, "cmp #xxxx, S2")) {
        a->op = OP_CMP;
        a->imm = in->ext;
        return true;
    }
    if (!strcmp(name, "cmp #xx, S2")) {
        a->op = OP_CMP;
        a->imm = (inst >> 8) & 0x3F;
        a->imm_unsigned = true;
        return true;
    }
    if (!strcmp(name, "and #xx, D") || !strcmp(name, "and #xxxx, D")) {
        a->op = OP_AND;
        a->imm = !strcmp(name, "and #xx, D") ? (inst >> 8) & 0x3F : in->ext;
        return true;
    }
    if (!strcmp(name, "or #xx, D") || !strcmp(name, "or #xxxx, D") ||
        !strcmp(name, "eor #xx, D") || !strcmp(name, "eor #xxxx, D")) {
        a->op = name[0] == 'e' ? OP_EOR : OP_OR;
        a->imm = strstr(name, "#xx,") ? (inst >> 8) & 0x3F : in->ext;
        return true;
    }
    if (!strcmp(name, "lsl S, D") || !strcmp(name, "lsr S, D")) {
        static const int controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
        a->op = name[2] == 'r' ? OP_LSR_R : OP_LSL_R;
        a->d = inst & 1;
        a->src = controls[((inst >> 1) & 7) - 2];
        return true;
    }
    if (!strcmp(name, "lsl #ii, D") || !strcmp(name, "lsr #ii, D")) {
        a->op = name[2] == 'r' ? OP_LSR : OP_LSL;
        a->d = inst & 1;
        a->shift = (inst >> 1) & 31;
        return true;
    }
    if (!strcmp(name, "merge S, D")) {
        static const int sources[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
        a->op = OP_MERGE;
        a->d = inst & 1;
        a->src = sources[((inst >> 1) & 7) - 2];
        return true;
    }
    if (!strcmp(name, "insert #CO, S2, D") || !strcmp(name, "insert S1, S2, D")) {
        static const int controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
        static const int sources[] = {DSP_REG_A0, DSP_REG_B0, DSP_REG_X0,
                                      DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
        a->op = OP_INSERT;
        a->d = inst & 1;
        a->src = sources[((inst >> 4) & 7) - 2];
        a->src2 = strchr(name, '#') ? SRC_IMM : controls[((inst >> 1) & 7) - 2];
        a->imm = in->ext;
        return true;
    }
    if (!strcmp(name, "extractu #CO, S2, D") || !strcmp(name, "extractu S1, S2, D") ||
        !strcmp(name, "extract #CO, S2, D") || !strcmp(name, "extract S1, S2, D")) {
        static const int controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
        bool unsigned_field = name[7] == 'u';
        a->op = unsigned_field ? OP_EXTRACTU : OP_EXTRACT;
        a->s = (inst >> 4) & 1;
        a->d = inst & 1;
        if (strchr(name, '#')) a->imm = in->ext;
        else a->src = controls[((inst >> 1) & 7) - 2];
        return true;
    }
    if (!strcmp(name, "clb S, D")) {
        a->op = OP_CLB;
        a->s = (inst >> 1) & 1;
        a->d = inst & 1;
        return true;
    }
    if (!strcmp(name, "asl S1, S2, D") || !strcmp(name, "asr S1, S2, D")) {
        static const int controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
        a->op = name[2] == 'l' ? OP_ASL_R : OP_ASR_R;
        a->s = (inst >> 4) & 1;
        a->d = inst & 1;
        a->shift = controls[((inst >> 1) & 7) - 2];
        return true;
    }
    if (!strcmp(name, "asl #ii, S2, D") || !strcmp(name, "asr #ii, S2, D")) {
        a->op = name[1] == 's' && name[2] == 'l' ? OP_ASL_N : OP_ASR_N;
        a->s = (inst >> 7) & 1;
        a->d = inst & 1;
        a->shift = (inst >> 1) & 0x3F;
        /* The interpreter and emitter define every six-bit count. */
        return true;
    }
    return false;
}

static int np_kind(const Insn *in)
{
    const char *name = in->d.name;

    if (!name) {
        return NP_NONE;
    }
    if (!strcmp(name, "nop")) {
        return NP_NOP;
    }
    if (!strncmp(name, "tcc ", 4)) {
        unsigned pair = (in->inst >> 3) & 15;
        return pair < 2 || pair >= 8 ? NP_TCC : NP_NONE;
    }
    if ((!strncmp(name, "bclr #n,", 8) || !strncmp(name, "bset #n,", 8) ||
         !strncmp(name, "bchg #n,", 8) || !strncmp(name, "btst #n,", 8)) &&
        (!strcmp(name + 8, " [X or Y]:aa") || !strcmp(name + 8, " [X or Y]:ea") ||
         !strcmp(name + 8, " [X or Y]:pp") || !strcmp(name + 8, " [X or Y]:qq"))) {
        return NP_BIT_MEM;
    }
    if (!strcmp(name, "bclr #n, D") || !strcmp(name, "bset, #n, D") ||
        !strcmp(name, "bchg, #n, D") || !strcmp(name, "btst #n, D")) {
        unsigned reg = (in->inst >> 8) & 63;
        unsigned bit = in->inst & 31;
        if (reg == DSP_REG_SR && bit >= 17 && strcmp(name, "btst #n, D")) {
            return NP_BIT_SR_UPPER;
        }
        if (reg >= DSP_REG_SR && reg != DSP_REG_OMR) return NP_BIT_CONTROL;
        /* The interpreter exposes malformed upper accumulator words for
         * out-of-width modifying bit numbers; keep that path unchanged. */
        return (reg_supported(reg) || reg == DSP_REG_OMR) &&
               !((reg == DSP_REG_A || reg == DSP_REG_B) && bit >= 24)
               ? NP_BIT_REG : NP_NONE;
    }
    if (!strcmp(name, "andi #xx, D") || !strcmp(name, "ori #xx, D")) {
        unsigned sel = in->inst & 3;
        return sel == 3 ? NP_NOP : sel == 0 ? NP_STATUS_MODE : NP_STATUS_IMM;
    }
    if (!strcmp(name, "div S, D")) return NP_DIV;
    if (!strcmp(name, "norm Rn, D")) return NP_NORM;
    if (!strcmp(name, "vsl")) return NP_VSL;
    if (!strcmp(name, "movec #xx, D1")) {
        return reg_supported(in->inst & 63) ? NP_MOVEC_IMM : NP_MOVEC_SPECIAL;
    }
    if (!strcmp(name, "movec [X or Y]:ea <-> R")) {
        return (in->inst & (1 << 15)) && reg_supported(in->inst & 63)
               ? NP_MOVEC_EA : NP_MOVEC_SPECIAL;
    }
    if (!strcmp(name, "movec [X or Y]:aa <-> R")) {
        return NP_MOVEC_SPECIAL;
    }
    if (!strcmp(name, "movem P:ea <-> R") || !strcmp(name, "movem P:aa <-> R")) {
        if (!reg_supported(in->inst & 63)) return NP_MOVEM_P_SPECIAL;
        return in->inst & (1 << 15) ? NP_MOVEM_P_READ : NP_MOVEM_P_WRITE;
    }
    if (!strcmp(name, "movec R1, R2")) {
        unsigned r1 = in->inst & 63, r2 = (in->inst >> 8) & 63;
        unsigned src = in->inst & (1 << 15) ? r2 : r1;
        unsigned dst = in->inst & (1 << 15) ? r1 : r2;
        /* Preserve the existing fast paths. Read-direction control writes
         * use raw width masking, not write-direction register side effects. */
        if ((in->inst & (1 << 15)) && reg_supported(src) && dst == DSP_REG_SR) {
            return NP_MOVEC_SR;
        }
        return (reg_supported(src) || src == DSP_REG_SR) && reg_supported(dst)
               ? NP_MOVEC_REG : NP_MOVEC_SPECIAL;
    }
    if (!strcmp(name, "move X:(Rn + xxx) <-> R") || !strcmp(name, "move Y:(Rn + xxx) <-> R")) {
        return NP_MOVE_XY_SHORT;
    }
    if (!strcmp(name, "move X:(Rn + xxxx) <-> R") ||
        !strcmp(name, "move Y:(Rn + xxxx) <-> R")) {
        return reg_supported(in->inst & 0x3F) ? NP_MOVE_XY_LONG : NP_MOVE_XY_LONG_SPECIAL;
    }
    if (!strcmp(name, "lra Rn, D") || !strcmp(name, "lra xxxx, D")) return NP_LRA;
    if (!strcmp(name, "lua ea, D")) {
        return NP_LUA;
    }
    if (!strcmp(name, "lua (Rn + aa), D")) {
        return NP_LUA_REL;
    }
    if (!strcmp(name, "movep [X or Y]:ea <-> [X or Y]:pp") ||
        !strcmp(name, "movep [X or Y]:ea <-> X:qq") || !strcmp(name, "movep [X or Y]:ea <-> Y:qq")) {
        return NP_MOVEP_EA;
    }
    if (!strcmp(name, "movep [X or Y]:pp <-> P:ea") || !strcmp(name, "movep [X or Y]:qq <-> P:ea")) {
        return NP_MOVEP_P;
    }
    if (!strcmp(name, "movep [X or Y]:pp <-> R") || !strcmp(name, "movep X:qq <-> R") || !strcmp(name, "movep Y:qq <-> R")) {
        return reg_supported((in->inst >> 8) & 0x3F) ? NP_MOVEP_REG : NP_MOVEP_SPECIAL;
    }
    if (!strcmp(name, "cmpu S1, S2")) {
        int g = (in->inst >> 1) & 7;
        return g == 0 || g >= 4 ? NP_CMPU : NP_NONE;
    }
    {
        AluOp a;
        if (np_alu(in, &a)) {
            return NP_ALU_IMM;
        }
    }
    return NP_NONE;
}

static void emit_nonparallel(Tr *t, const Insn *in, int kind)
{
    Emitter *e = &t->e;
    uint32_t inst = in->inst;

    switch (kind) {
    case NP_STATUS_MODE:
    case NP_STATUS_IMM: {
        unsigned sel = inst & 3;
        uint32_t value = (inst >> 8) & 255;
        int reg = sel == 2 ? DSP_REG_OMR : DSP_REG_SR;
        if (sel != 2) emit_flags_flush(t);
        h_ld32(e, T0, REG_CORE, REGOFF(reg));
        if (inst & 0x40) {
            h_or_ri(e, 0, T0, sel == 0 ? value << 8 : value);
        } else {
            uint32_t mask = sel == 0 ? (value << 8) | 255 | (1u << DSP_SR_FV) :
                            sel == 1 ? 0x1FF00 | value : value;
            h_and_ri(e, 0, T0, mask);
        }
        /* Byte logic is raw: MOVEC's writable-bit masks do not apply. */
        h_st32(e, REG_CORE, REGOFF(reg), T0);
        break;
    }
    case NP_DIV: {
        static const int sources[] = {DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1};
        unsigned d = (inst >> 3) & 1;
        /* DIV preserves old E/U/N/Z even when it changes their accumulator. */
        emit_flags_flush(t);
        acc_load(t, d);
        int acc = acc_reg(d);
        h_ld32(e, V1, REG_CORE, REGOFF(DSP_REG_SR));
        h_and_ri(e, 0, V1, SR_C);
        h_mov_rr(e, 1, T3, acc);
        h_shl_ri(e, 1, T3, 1);
        emit_sext56(e, T3);
        /* Only the initial shift contributes V and sticky overflow L. */
        h_mov_rr(e, 1, V2, acc);
        h_xor_rr(e, 1, V2, T3);
        h_shr_ri(e, 1, V2, 55 - DSP_SR_V);
        h_and_ri(e, 0, V2, SR_V);
        h_mov_rr(e, 0, T0, V2);
        h_shl_ri(e, 0, T0, DSP_SR_L - DSP_SR_V);
        h_or_rr(e, 0, V2, T0);
        h_ld32(e, T1, REG_CORE, REGOFF(sources[(inst >> 4) & 3]));
        h_shl_ri(e, 1, T1, 40);
        h_sar_ri(e, 1, T1, 16);
        h_mov_rr(e, 1, T0, acc);
        h_xor_rr(e, 1, T0, T1);
        h_test_rr(e, 1, T0, T0);
        size_t subtract = h_jcc(e, HC_NS);
        h_add_rr(e, 1, T3, T1);
        size_t combined = h_jmp(e);
        h_patch(e, subtract, e->len);
        h_sub_rr(e, 1, T3, T1);
        h_patch(e, combined, e->len);
        emit_sext56(e, T3);
        h_or_rr(e, 1, T3, V1);
        /* New C is the complement of the resulting accumulator sign. */
        h_mov_rr(e, 1, T0, T3);
        h_shr_ri(e, 1, T0, 55);
        h_not(e, 0, T0);
        h_and_ri(e, 0, T0, SR_C);
        h_or_rr(e, 0, V2, T0);
        h_mov_rr(e, 1, acc, T3);
        acc_written(t, d);
        emit_sr_result(t, SR_C | SR_V | 0xFFFE0000u, V2, -1, -1);
        break;
    }
    case NP_VSL: {
        unsigned d = (inst >> 16) & 1;
        Ea ea;
        bool fixed_ram = ((inst >> 8) & 63) == 0x30 && paired_ram_address(t->core->is_gp, in->ext);
        if (!fixed_ram) acc_spill_all(t, false);
        emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
        int addr = fixed_ram ? 0 : ea_addr_reg(t, &ea);
        if (fixed_ram) {
            /* RAM cannot observe cached accumulators or deferred flags. */
            emit_read_reg(t, DSP_REG_A1 + d, V1);
            emit_read_reg(t, DSP_REG_A0 + d, V2);
        } else {
            h_ld32(e, V1, REG_CORE, REGOFF(DSP_REG_A1 + d));
            h_ld32(e, V2, REG_CORE, REGOFF(DSP_REG_A0 + d));
        }
        h_shl_ri(e, 0, V2, 1);
        h_or_ri(e, 0, V2, (inst >> 4) & 1);
        h_and_ri(e, 0, V2, 0xffffff);
        if (fixed_ram) {
            h_st32(e, REG_CORE, OFF(xram) + ea.abs * 4, V1);
            h_st32(e, REG_CORE, OFF(yram) + ea.abs * 4, V2);
        } else {
            emit_write_mem(t, DSP_SPACE_X, addr, V1);
            emit_write_mem(t, DSP_SPACE_Y, addr, V2);
        }
        break;
    }
    case NP_NORM: {
        unsigned d = (inst >> 3) & 1;
        unsigned r = DSP_REG_R0 + ((inst >> 8) & 7);
        emit_flags_flush(t);
        acc_load(t, d);
        int acc = acc_reg(d);
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SR));
        h_test_ri(e, 0, T0, SR_E);
        size_t right = h_jcc(e, HC_NE);
        h_and_ri(e, 0, T0, SR_U | SR_Z);
        h_cmp_ri(e, 0, T0, SR_U);
        size_t unchanged = h_jcc(e, HC_NE);
        /* Doubling supplies ASL's V/L overflow flags; NORM preserves C. */
        emit_addsub56(e, acc, acc, false);
        h_and_ri(e, 0, T4, ~SR_C);
        h_ld32(e, T0, REG_CORE, REGOFF(r));
        h_add_ri(e, 0, T0, -1);
        h_and_ri(e, 0, T0, 0xFFFF);
        h_st32(e, REG_CORE, REGOFF(r), T0);
        size_t left_done = h_jmp(e);
        h_patch(e, right, e->len);
        /* NORM's right shift is arithmetic, including negative extensions. */
        h_mov_ri(e, T4, 0);
        h_mov_rr(e, 1, T3, acc);
        h_sar_ri(e, 1, T3, 1);
        h_ld32(e, T0, REG_CORE, REGOFF(r));
        h_add_ri(e, 0, T0, 1);
        h_and_ri(e, 0, T0, 0xFFFF);
        h_st32(e, REG_CORE, REGOFF(r), T0);
        size_t right_done = h_jmp(e);
        h_patch(e, unchanged, e->len);
        h_mov_rr(e, 1, T3, acc);
        h_mov_ri(e, T4, 0);
        h_patch(e, left_done, e->len);
        h_patch(e, right_done, e->len);
        h_mov_rr(e, 1, acc, T3);
        acc_written(t, d);
        emit_sr_result(t, SR_EUNZ | SR_V | 0xFFFE0000u, T4, acc, d);
        break;
    }
    case NP_MOVEC_IMM:
        h_mov_ri(e, V1, (inst >> 8) & 255);
        emit_write_reg(t, inst & 63, V1);
        break;
    case NP_MOVEC_SPECIAL:
    case NP_MOVEC_EA: {
        Ea ea;
        if (kind == NP_MOVEC_SPECIAL) acc_spill_all(t, false);
        if (!strcmp(in->d.name, "movec [X or Y]:ea <-> R") &&
            !(inst & (1 << 15))) {
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
            if (ea.kind == EA_IMM) {
                /* The interpreter uses the immediate as a store address. */
                ea.kind = EA_ABS;
                ea.abs = ea.imm;
            }
            ea_addr_reg(t, &ea);
            unsigned reg = inst & 63;
            if (reg == DSP_REG_SSH) {
                /* Address generation precedes the pop. Keep the destination
                 * across the C helper, including caller-saved x86 EA1. */
                h_stub_call_begin(e);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_stack_pop);
                h_stub_call_end(e);
                h_mov_rr(e, 0, V1, T0);
            } else {
                h_ld32(e, V1, REG_CORE, REGOFF(reg));
            }
            emit_write_mem(t, (inst >> 6) & 1, ea.reg, V1);
            break;
        }
        if (!strcmp(in->d.name, "movec [X or Y]:aa <-> R")) {
            unsigned reg = inst & 63;
            unsigned space = (inst >> 6) & 1;
            if (inst & (1 << 15)) {
                h_mov_ri(e, EA1, (inst >> 8) & 63);
                emit_read_mem(t, space, EA1, V1);
                h_mov_rr(e, 0, H_ARG2, V1);
                h_mov_ri(e, H_ARG1, reg);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_write_reg);
            } else {
                if (reg == DSP_REG_SSH) {
                    h_mov_rr(e, 1, H_ARG0, REG_CORE);
                    h_call(e, (const void *)dsp56k_stack_pop);
                    h_mov_rr(e, 0, V1, T0);
                } else {
                    h_ld32(e, V1, REG_CORE, REGOFF(reg));
                }
                h_mov_ri(e, EA1, (inst >> 8) & 63);
                emit_write_mem(t, space, EA1, V1);
            }
            break;
        }
        if (!strcmp(in->d.name, "movec R1, R2")) {
            unsigned r1 = inst & 63, r2 = (inst >> 8) & 63;
            if (inst & (1 << 15)) {
                /* SSH is an ordinary source in the write direction. */
                emit_read_reg(t, r2, V1);
                h_mov_rr(e, 0, H_ARG2, V1);
                h_mov_ri(e, H_ARG1, r1);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_write_reg);
            } else {
                if (r1 == DSP_REG_SSH) {
                    h_mov_rr(e, 1, H_ARG0, REG_CORE);
                    h_call(e, (const void *)dsp56k_stack_pop);
                    h_mov_rr(e, 0, V1, T0);
                } else {
                    h_ld32(e, V1, REG_CORE, REGOFF(r1));
                }
                if (r2 == DSP_REG_A || r2 == DSP_REG_B) {
                    emit_write_reg(t, r2, V1);
                } else {
                    h_and_ri(e, 0, V1, dsp56k_register_mask(r2));
                    h_st32(e, REG_CORE, REGOFF(r2), V1);
                }
            }
            break;
        }
        if (!strcmp(in->d.name, "movec #xx, D1")) {
            ea.kind = EA_IMM;
            ea.imm = (inst >> 8) & 255;
        } else {
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
        }
        if (ea.kind == EA_IMM) {
            h_mov_ri(e, V1, ea.imm);
        } else {
            emit_read_mem(t, (inst >> 6) & 1, ea_addr_reg(t, &ea), V1);
        }
        if (kind == NP_MOVEC_SPECIAL) {
            h_mov_rr(e, 0, H_ARG2, V1);
            h_mov_ri(e, H_ARG1, inst & 63);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_write_reg);
        } else {
            emit_write_reg(t, inst & 63, V1);
        }
        break;
    }
    case NP_BIT_MEM: {
        unsigned form = (inst >> 14) & 3;
        bool low_peripheral = strstr(in->d.name, ":qq") != NULL;
        unsigned operation = low_peripheral ? ((inst >> 13) & 2) | ((inst >> 5) & 1) :
                                             ((inst >> 15) & 2) | ((inst >> 5) & 1);
        unsigned bit = inst & 31;
        unsigned space = (inst >> 6) & 1;
        Ea ea;
        emit_flags_flush(t);
        if (low_peripheral) {
            ea.kind = EA_ABS;
            ea.reg = EA1;
            ea.abs = 0xffff80 + ((inst >> 8) & 63);
        } else if (form == 1) {
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
            if (ea.kind == EA_IMM) {
                ea.kind = EA_ABS;
                ea.abs = ea.imm;
            }
        } else {
            ea.kind = EA_ABS;
            ea.reg = EA1;
            ea.abs = ((inst >> 8) & 63) + (form == 2 ? 0xFFFFC0 : 0);
        }
        /* Resolve ordinary RAM constants without changing mapped/device EAs. */
        bool fixed_ram = ea.kind == EA_ABS && single_ram_address(t->core->is_gp, space, ea.abs);
        int ramoff = fixed_ram ? (space ? OFF(yram) : OFF(xram)) + ea.abs * 4 : 0;
        int addr = fixed_ram ? 0 : ea_addr_reg(t, &ea);
        if (fixed_ram) h_ld32(e, V1, REG_CORE, ramoff);
        else emit_read_mem(t, space, addr, V1);
        h_mov_rr(e, 0, V2, V1);
        h_shr_ri(e, 0, V2, bit);
        h_and_ri(e, 0, V2, 1);
        uint32_t mask = 1u << bit;
        switch (operation) {
        case 0: h_and_ri(e, 0, V1, ~mask); break;
        case 1: h_or_ri(e, 0, V1, mask); break;
        case 2: h_xor_ri(e, 0, V1, mask); break;
        }
        /* Unchanged modifying writes still have peripheral side effects. */
        if (operation != 3) {
            if (fixed_ram) h_st32(e, REG_CORE, ramoff, V1);
            else emit_write_mem(t, space, addr, V1);
        }
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SR));
        h_and_ri(e, 0, T0, low_peripheral ? ~1u : 0x1FFFE);
        h_or_rr(e, 0, T0, V2);
        h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T0);
        t->cyc += 2;
        break;
    }
    case NP_BIT_SR_UPPER: {
        /* Modifying a non-writable upper SR bit still masks reserved bits
         * and reports its previous value in carry. Scale and LF survive. */
        emit_flags_flush(t);
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SR));
        h_mov_rr(e, 0, T1, T0);
        h_shr_ri(e, 0, T1, inst & 31);
        h_and_ri(e, 0, T1, 1);
        h_and_ri(e, 0, T0, 0x1AF7E);
        h_or_rr(e, 0, T0, T1);
        h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T0);
        t->cyc += 2;
        break;
    }
    case NP_BIT_CONTROL:
    case NP_BIT_REG: {
        unsigned reg = (inst >> 8) & 63;
        unsigned bit = inst & 31;
        unsigned operation = ((inst >> 15) & 2) | ((inst >> 5) & 1);
        uint32_t mask = 1u << bit;
        emit_flags_flush(t);
        if (kind == NP_BIT_CONTROL) acc_spill_all(t, false);
        emit_read_reg(t, reg, V1);
        h_mov_rr(e, 0, V2, V1);
        h_shr_ri(e, 0, V2, bit);
        h_and_ri(e, 0, V2, 1);
        switch (operation) {
        case 0: h_and_ri(e, 0, V1, ~mask); break;
        case 1: h_or_ri(e, 0, V1, mask); break;
        case 2: h_xor_ri(e, 0, V1, mask); break;
        }
        if (operation != 3) {
            if (kind == NP_BIT_CONTROL) {
                /* Preserve the old bit across the register side-effect helper.
                 * SSH reads here do not pop; writes push even if unchanged. */
                h_stub_call_begin(e);
                h_mov_rr(e, 0, H_ARG2, V1);
                h_mov_ri(e, H_ARG1, reg);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_write_reg);
                h_stub_call_end(e);
            } else {
                emit_write_reg(t, reg, V1);
            }
        }
        /* Match the extended status mask, preserving the architectural FV
         * bit while replacing carry. */
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SR));
        h_and_ri(e, 0, T0, 0x1FFFE);
        h_or_rr(e, 0, T0, V2);
        h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), T0);
        t->cyc += 2;
        break;
    }
    case NP_MOVEM_P_READ:
    case NP_MOVEM_P_SPECIAL:
    case NP_MOVEM_P_WRITE: {
        Ea ea;
        bool write = !(inst & (1 << 15));
        if (write || kind == NP_MOVEM_P_SPECIAL) {
            acc_spill_all(t, false);
        }
        if (inst & (1 << 14)) {
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
        } else {
            ea.kind = EA_ABS;
            ea.reg = EA1;
            ea.abs = (inst >> 8) & 63;
        }
        if (ea.kind == EA_IMM) {
            ea.kind = EA_ABS;
            ea.abs = ea.imm;
        }
        int addr = ea_addr_reg(t, &ea);
        if (write) {
            /* EA updates precede the source read, including Rn aliases. */
            if ((inst & 63) == DSP_REG_SSH) {
                h_stub_call_begin(e);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_stack_pop);
                h_stub_call_end(e);
                h_mov_rr(e, 0, V1, T0);
            } else {
                emit_read_reg(t, inst & 63, V1);
            }
            h_mov_rr(e, 0, H_ARG2, V1);
            h_mov_rr(e, 0, H_ARG1, addr);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)jit_write_p);
            t->cyc += 4;
            break;
        }
        h_cmp_ri(e, 0, addr, DSP_PRAM_SIZE);
        size_t j = h_jcc(e, HC_AE);
        h_ld32_idx4(e, V1, REG_CORE, addr, OFF(pram));
        Stub *s = stub_new(t, STUB_READ_P, j);
        s->reg = addr;
        s->reg2 = V1;
        s->back = e->len;
        if (kind == NP_MOVEM_P_SPECIAL) {
            h_mov_rr(e, 0, H_ARG2, V1);
            h_mov_ri(e, H_ARG1, inst & 63);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_write_reg);
        } else {
            emit_write_reg(t, inst & 63, V1);
        }
        t->cyc += 4;
        break;
    }
    case NP_MOVEC_SR: {
        /* Preserve the interpreter's writable status bits. The caller
         * leaves through post-processing if scale or DO identity changes. */
        unsigned src = (inst >> 8) & 63;
        emit_flags_flush(t);
        emit_read_reg(t, src, V1);
        h_and_ri(e, 0, V1, 0x1AF7F);
        h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), V1);
        break;
    }
    case NP_MOVEC_REG: {
        unsigned r1 = inst & 63, r2 = (inst >> 8) & 63;
        unsigned src = inst & (1 << 15) ? r2 : r1;
        unsigned dst = inst & (1 << 15) ? r1 : r2;
        if (src == DSP_REG_SR) {
            emit_flags_flush(t);
        }
        emit_read_reg(t, src, V1);
        emit_write_reg(t, dst, V1);
        break;
    }
    case NP_TCC: {
        unsigned pair = (inst >> 3) & 15;
        unsigned dst = pair & 1;
        /* A conditional write must leave a valid old destination in its
         * host register on the untaken path too. Resolve the old ALU flags
         * before either accumulator can be overwritten. Tcc transfers the
         * whole accumulator, without parallel-move limiting or new flags. */
        emit_flags_flush(t);
        acc_load(t, dst);
        if (pair < 2) {
            acc_load(t, dst ^ 1);
        }
        emit_cc(e, (inst >> 12) & 15);
        size_t skip = h_jcc(e, HC_EQ);
        if (pair < 2) {
            h_mov_rr(e, 1, acc_reg(dst), acc_reg(dst ^ 1));
        } else {
            static const int sources[] = {
                DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1
            };
            h_ld32(e, acc_reg(dst), REG_CORE, REGOFF(sources[(pair - 8) >> 1]));
            h_shl_ri(e, 1, acc_reg(dst), 40);
            h_sar_ri(e, 1, acc_reg(dst), 16);
        }
        if (inst & (1 << 16)) {
            h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_R0 + ((inst >> 8) & 7)));
            h_st32(e, REG_CORE, REGOFF(DSP_REG_R0 + (inst & 7)), T0);
        }
        h_patch(e, skip, e->len);
        acc_written(t, dst);
        break;
    }
    case NP_CMPU: {
        static const int srcs[8] = {
            -1, -1, -1, -1, DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1
        };
        int d = inst & 1, g = (inst >> 1) & 7;
        /* CMPU uses the limited 24-bit source, but keeps E, U and L.
         * Its subtraction supplies C, N and Z; V is cleared. */
        emit_flags_flush(t);
        acc_load(t, d);
        emit_read_reg(t, g ? srcs[g] : DSP_REG_A + (d ^ 1), V1);
        h_shl_ri(e, 1, V1, 40);
        h_sar_ri(e, 1, V1, 16);
        emit_addsub56(e, acc_reg(d), V1, true);
        h_and_ri(e, 0, T4, SR_C);
        h_mov_rr(e, 1, T0, T3);
        h_shr_ri(e, 1, T0, 55 - DSP_SR_N);
        h_and_ri(e, 0, T0, SR_N);
        h_or_rr(e, 0, T4, T0);
        h_test_rr(e, 1, T3, T3);
        h_setcc(e, HC_EQ, T0);
        h_shl_ri(e, 0, T0, DSP_SR_Z);
        h_or_rr(e, 0, T4, T0);
        emit_sr_result(t, SR_C | SR_N | SR_Z | SR_V, T4, -1, -1);
        break;
    }

    case NP_MOVEP_P: {
        bool low = !strcmp(in->d.name, "movep [X or Y]:qq <-> P:ea");
        int space = low ? (inst >> 6) & 1 : (inst >> 16) & 1;
        uint32_t peraddr = (low ? 0xffff80 : 0xffffc0) + (inst & 63);
        bool out = (inst & (1u << (low ? 14 : 15))) != 0;
        Ea ea;
        acc_spill_all(t, false);
        emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
        if (ea.kind == EA_IMM) {
            ea.kind = EA_ABS;
            ea.abs = ea.imm;
        }
        int addr = ea_addr_reg(t, &ea);
        if (out) {
            h_cmp_ri(e, 0, addr, DSP_PRAM_SIZE);
            size_t j = h_jcc(e, HC_AE);
            h_ld32_idx4(e, V1, REG_CORE, addr, OFF(pram));
            Stub *s = stub_new(t, STUB_READ_P, j);
            s->reg = addr;
            s->reg2 = V1;
            s->back = e->len;
            h_mov_ri(e, EA2, peraddr);
            emit_write_mem(t, space, EA2, V1);
        } else {
            /* The peripheral callback must preserve the computed P address. */
            h_mov_ri(e, EA2, peraddr);
            emit_read_mem(t, space, EA2, V1);
            h_mov_rr(e, 0, H_ARG2, V1);
            h_mov_rr(e, 0, H_ARG1, addr);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)jit_write_p);
        }
        t->cyc += 4;
        break;
    }
    case NP_MOVEP_SPECIAL:
    case NP_MOVEP_REG: {
        int reg = (inst >> 8) & 0x3F;
        bool low = !strcmp(in->d.name, "movep X:qq <-> R") || !strcmp(in->d.name, "movep Y:qq <-> R");
        int space = low ? (inst >> 5) & 1 : (inst >> 16) & 1;
        uint32_t address = low ? 0xffff80 + ((inst & 31) | ((inst >> 1) & 32)) : 0xffffc0 + (inst & 63);
        if (kind == NP_MOVEP_SPECIAL) acc_spill_all(t, false);
        if (inst & (1 << 15)) {
            if (reg == DSP_REG_SSH) {
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_stack_pop);
                h_mov_rr(e, 0, V1, T0);
            } else {
                emit_read_reg(t, reg, V1);
            }
            h_mov_ri(e, EA1, address);
            emit_write_mem(t, space, EA1, V1);
        } else {
            h_mov_ri(e, EA1, address);
            emit_read_mem(t, space, EA1, V1);
            if (kind == NP_MOVEP_SPECIAL) {
                h_mov_rr(e, 0, H_ARG2, V1);
                h_mov_ri(e, H_ARG1, reg);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_write_reg);
            } else {
                emit_write_reg(t, reg, V1);
            }
        }
        t->cyc += 2;
        break;
    }

    case NP_NOP:
        break;

    case NP_MOVE_XY_SHORT: {
        /* emu_move_xy_imm */
        uint32_t xxx = (((inst >> 11) & 0x3F) << 1) + ((inst >> 6) & 1);
        int32_t off = (int32_t)(xxx << 25) >> 25;
        int space = (inst >> 5) & 1;
        bool W = (inst >> 4) & 1;
        int n = (inst >> 8) & 7;
        int numreg = inst & 0xF;
        h_ld32(e, EA1, REG_CORE, REGOFF(DSP_REG_R0 + n));
        h_add_ri(e, 0, EA1, off);
        h_and_ri(e, 0, EA1, 0xFFFFFF);
        if (W) {
            emit_read_mem(t, space, EA1, V1);
            if (numreg < DSP_REG_X0) {
                /* Encoded zero-width registers discard loads. */
                h_st32_imm(e, REG_CORE, REGOFF(numreg), 0);
            } else {
                emit_write_reg(t, numreg, V1);
            }
        } else {
            emit_read_reg(t, numreg, V1);
            emit_write_mem(t, space, EA1, V1);
        }
        break;
    }

    case NP_MOVE_XY_LONG_SPECIAL:
    case NP_MOVE_XY_LONG: {
        /* emu_move_xy_long */
        int space = (inst >> 16) & 1;
        bool W = (inst >> 6) & 1;
        int n = (inst >> 8) & 7;
        int numreg = inst & 0x3F;
        if (kind == NP_MOVE_XY_LONG_SPECIAL) acc_spill_all(t, false);
        h_ld32(e, EA1, REG_CORE, REGOFF(DSP_REG_R0 + n));
        h_add_ri(e, 0, EA1, in->ext);
        h_and_ri(e, 0, EA1, 0xFFFFFF);
        if (W) {
            emit_read_mem(t, space, EA1, V1);
            if (kind == NP_MOVE_XY_LONG_SPECIAL) {
                h_mov_rr(e, 0, H_ARG2, V1);
                h_mov_ri(e, H_ARG1, numreg);
                h_mov_rr(e, 1, H_ARG0, REG_CORE);
                h_call(e, (const void *)dsp56k_write_reg);
            } else {
                emit_write_reg(t, numreg, V1);
            }
        } else {
            emit_read_reg(t, numreg, V1);
            emit_write_mem(t, space, EA1, V1);
        }
        break;
    }

    case NP_LRA: {
        unsigned dst = inst & 31;
        if (inst & (1 << 15)) {
            h_ld32(e, V1, REG_CORE, REGOFF(DSP_REG_R0 + ((inst >> 8) & 7)));
            h_add_ri(e, 0, V1, in->at);
            h_and_ri(e, 0, V1, 0xFFFFFF);
        } else {
            h_mov_ri(e, V1, (in->at + in->ext) & 0xFFFFFF);
        }
        if (dst < DSP_REG_X0) {
            h_st32_imm(e, REG_CORE, REGOFF(dst), 0);
        } else {
            emit_write_reg(t, dst, V1);
        }
        break;
    }

    case NP_LUA: {
        /* emu_lua: the address register's updated value, the register
         * itself unchanged */
        int srcreg = (inst >> 8) & 7;
        int dstreg = inst & 7;
        Ea ea;
        h_ld32(e, V1, REG_CORE, REGOFF(DSP_REG_R0 + srcreg));
        emit_calc_ea(t, (inst >> 8) & 0x1F, in->ext, EA1, &ea);
        h_ld32(e, V2, REG_CORE, REGOFF(DSP_REG_R0 + srcreg));
        h_st32(e, REG_CORE, REGOFF(DSP_REG_R0 + srcreg), V1);
        h_st32(e, REG_CORE, REGOFF((inst & (1 << 3) ? DSP_REG_N0 : DSP_REG_R0) + dstreg), V2);
        t->cyc += 2;
        break;
    }

    case NP_ALU_IMM: {
        AluOp a;
        np_alu(in, &a);
        emit_alu(t, &a);
        break;
    }

    case NP_MOVEP_EA: {
        /* emu_movep_23: a peripheral (through the interpreter's memory
         * access, out of line) and X/Y memory */
        bool qq = !strcmp(in->d.name, "movep [X or Y]:ea <-> X:qq") || !strcmp(in->d.name, "movep [X or Y]:ea <-> Y:qq");
        uint32_t peraddr = (qq ? 0xFFFF80 : 0xFFFFC0) + (inst & 0x3F);
        int perspace = qq ? ((inst >> 7) & 1) : (inst >> 16) & 1;
        int easpace = (inst >> 6) & 1;
        Ea ea;
        emit_calc_ea(t, (inst >> 8) & 0x3F, in->ext, EA1, &ea);
        h_mov_ri(e, EA2, peraddr);
        if (inst & (1 << 15)) {
            /* write pp */
            if (ea.kind == EA_IMM) {
                h_mov_ri(e, V1, ea.imm);
            } else {
                emit_read_mem(t, easpace, ea_addr_reg(t, &ea), V1);
            }
            emit_write_mem(t, perspace, EA2, V1);
        } else {
            if (ea.kind == EA_IMM) {
                ea.kind = EA_ABS;
                ea.abs = ea.imm;
            }
            emit_read_mem(t, perspace, EA2, V1);
            emit_write_mem(t, easpace, ea_addr_reg(t, &ea), V1);
        }
        t->cyc += 2;
        break;
    }

    case NP_LUA_REL: {
        uint32_t aa = ((inst >> 4) & 0xF) + (((inst >> 11) & 7) << 4);
        int32_t off = (int32_t)(aa << 25) >> 25;
        int addrreg = (inst >> 8) & 7;
        int dstreg = inst & 7;
        h_ld32(e, V1, REG_CORE, REGOFF(DSP_REG_R0 + addrreg));
        h_add_ri(e, 0, V1, off);
        h_and_ri(e, 0, V1, 0xFFFFFF);
        h_st32(e, REG_CORE, REGOFF((inst & (1 << 3) ? DSP_REG_N0 : DSP_REG_R0) + dstreg), V1);
        t->cyc += 2;
        break;
    }
    }
}

/* cycles: the instruction's; cyc_before: the block's before it */
static void stub_set_insn(Tr *t, Stub *s, const Insn *in, uint32_t cycles, uint32_t cyc_before)
{
    s->back = t->e.len;
    s->at = in->at;
    s->next = in->next;
    s->len = in->len;
    s->cycles = cycles;
    s->cyc_before = cyc_before;
    memcpy(s->dirty, t->dirty, sizeof(s->dirty));
    s->lazy_acc = t->lazy_acc;
}

/* the instruction run by the interpreter's own function, then
 * dsp56k_post, with cyc_before cycles charged; the block ends with it */
static void emit_fallback_body(Emitter *e, const Insn *in, uint32_t cyc_before)
{
    h_st32_imm(e, REG_CORE, OFF(pc), in->at);
    h_st32_imm(e, REG_CORE, OFF(cur_inst), in->inst);
    h_st32_imm(e, REG_CORE, OFF(cur_inst_len), 1);
    h_st16_imm(e, REG_CORE, OFF(instr_cycle), dsp56k_base_cycles(in->inst));
    h_mov_rr(e, 1, H_ARG0, REG_CORE);
#ifdef DSPJIT_TEST
    h_call(e, (const void *)test_note_fallback);
    h_mov_rr(e, 1, H_ARG0, REG_CORE);
#endif
    h_call(e, (const void *)in->d.emu);
    h_mov_rr(e, 1, H_ARG0, REG_CORE);
    h_call(e, (const void *)dsp56k_post);
    emit_charge(e, cyc_before);
}

static void emit_fallback(Tr *t, const Insn *in)
{
    acc_spill_all(t, false);
    emit_fallback_body(&t->e, in, t->cyc);
    emit_jump_to_epilogue(t);
    t->cyc = 0;
}

/* --- control flow --- */

/* emu_calc_cc: the condition into the host's ZF (jne: taken); uses
 * rax, rdx */
static void emit_cc(Emitter *e, int cc)
{
    h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SR));
    switch (cc & 7) {
    case 0: /* CC / CS */
        h_and_ri(e, 0, T0, SR_C);
        break;
    case 1: /* GE / LT: N ^ V */
        h_mov_rr(e, 0, T2, T0);
        h_shr_ri(e, 0, T2, DSP_SR_N - DSP_SR_V);
        h_xor_rr(e, 0, T0, T2);
        h_and_ri(e, 0, T0, SR_V);
        break;
    case 2: /* NE / EQ */
        h_and_ri(e, 0, T0, SR_Z);
        break;
    case 3: /* PL / MI */
        h_and_ri(e, 0, T0, SR_N);
        break;
    case 4: /* NN / NR: Z | (~U & ~E) */
        h_mov_rr(e, 0, T2, T0);
        h_not(e, 0, T2);
        h_and_ri(e, 0, T2, SR_U | SR_E);
        h_cmp_ri(e, 0, T2, SR_U | SR_E);
        h_setcc(e, HC_EQ, T2);
        h_shr_ri(e, 0, T0, DSP_SR_Z);
        h_or_rr(e, 0, T0, T2);
        h_and_ri(e, 0, T0, 1);
        break;
    case 5: /* EC / ES */
        h_and_ri(e, 0, T0, SR_E);
        break;
    case 6: /* LC / LS */
        h_and_ri(e, 0, T0, SR_L);
        break;
    case 7: /* GT / LE: Z | (N ^ V) */
        h_mov_rr(e, 0, T2, T0);
        h_shr_ri(e, 0, T2, DSP_SR_N - DSP_SR_V);
        h_xor_rr(e, 0, T2, T0);
        h_and_ri(e, 0, T2, SR_V);
        h_and_ri(e, 0, T0, SR_Z);
        h_or_rr(e, 0, T0, T2);
        break;
    }
    /* the codes below 8 are true when the bits are clear */
    h_cmp_ri(e, 0, T0, 0);
    h_setcc(e, cc < 8 ? HC_EQ : HC_NE, T0);
    h_test_rr(e, 0, T0, T0);
}

/* End an already executed control instruction at target. A DO boundary
 * at LA+1 needs post-processing, never a second execution of the opcode.
 * cycles: the instruction's. The accumulators must be stored. */
static void emit_exit_to(Tr *t, const Insn *in, uint32_t target, uint32_t cycles)
{
    Emitter *e = &t->e;
    size_t j;
    Stub *s;

    h_cmp_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_LA), (int32_t)target - 1);
    j = h_jcc(e, HC_EQ);
    s = stub_new(t, STUB_CTRL_POST, j);
    s->imm = target;
    stub_set_insn(t, s, in, cycles, t->cyc);
    emit_chain_to(t, target, t->cyc + cycles);
}

/* Untaken controls retire sequentially. REP may suppress their normal
 * advance; a taken branch to the same address must still keep its target. */
static void emit_fallthrough(Tr *t, const Insn *in, uint32_t next, uint32_t cycles)
{
    Emitter *e = &t->e;
    if (!t->interrupt_retirement) {
        emit_exit_to(t, in, next, cycles);
        return;
    }
    h_st32_imm(e, REG_CORE, OFF(pc), in->at);
    h_st32_imm(e, REG_CORE, OFF(cur_inst_len), (next - in->at) & (DSP_PRAM_SIZE - 1));
    h_st16_imm(e, REG_CORE, OFF(instr_cycle), cycles);
    h_mov_rr(e, 1, H_ARG0, REG_CORE);
    h_call(e, (const void *)dsp56k_post);
    emit_charge(e, t->cyc);
    emit_jump_to_epilogue(t);
}

/* after a push or pop: a stack error raised ends the instruction
 * through dsp56k_post (the interrupt) */
static void emit_stack_check(Tr *t, const Insn *in, uint32_t target, uint32_t cycles)
{
    Emitter *e = &t->e;
    size_t j;
    Stub *s;

    h_cmp_mem16_imm(e, REG_CORE, OFF(interrupt_counter), 0);
    j = h_jcc(e, HC_NE);
    s = stub_new(t, STUB_CTRL_POST, j);
    s->imm = target;
    stub_set_insn(t, s, in, cycles, t->cyc);
}

/* A computed target whose EA effects have already happened. Finish a DO
 * boundary with post-processing, without executing the instruction twice. */
static void emit_exit_to_reg(Tr *t, const Insn *in, int target, uint32_t cycles)
{
    Emitter *e = &t->e;
    h_st32(e, REG_CORE, OFF(pc), target);
    h_mov_rr(e, 0, T0, target);
    h_sub_ri(e, 0, T0, 1);
    h_cmp_r_mem32(e, T0, REG_CORE, REGOFF(DSP_REG_LA));
    Stub *s = stub_new(t, STUB_CTRL_POST, h_jcc(e, HC_EQ));
    s->imm = 0xFFFFFFFF; /* PC is already set. */
    stub_set_insn(t, s, in, cycles, t->cyc);
    emit_chain(t, t->cyc + cycles);
}

/* the control instructions with native code; false: the interpreter's */
static bool emit_control(Tr *t, const Insn *in)
{
    Emitter *e = &t->e;
    const char *name = in->d.name;
    uint32_t inst = in->inst;
    uint32_t at = in->at;

    if (!name) {
        return false;
    }

    if (!strcmp(name, "wait") || !strcmp(name, "stop") ||
        !strcmp(name, "reset") || !strcmp(name, "ill")) {
        acc_spill_all(t, false);
        /* Power instructions retire once and end the block. The dispatcher
         * checks architectural power independently of the MCPX C4 flag. */
        h_st32_imm(e, REG_CORE, OFF(pc), in->at);
        h_st32_imm(e, REG_CORE, OFF(cur_inst), in->inst);
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in->len);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle),
                     !strcmp(name, "reset") ? 4 :
                     (!strcmp(name, "wait") || !strcmp(name, "stop")) ? 10 : 2);
        if (!strcmp(name, "wait") || !strcmp(name, "stop"))
            h_st32_imm(e, REG_CORE, OFF(power_state),
                      !strcmp(name, "wait") ? DSP_POWER_WAIT : DSP_POWER_STOP);
        if (!strcmp(name, "ill")) {
            /* Share exception delivery and the interpreter's debug policy. */
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_raise_illegal);
        }
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_charge(e, t->cyc);
        emit_jump_to_epilogue(t);
        return true;
    }

    if (!strcmp(name, "do_f") || !strcmp(name, "dor_f")) {
        bool relative = !strcmp(name, "dor_f");
        acc_spill_all(t, false);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_ld32(e, H_ARG1, REG_CORE, REGOFF(DSP_REG_LA));
        h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_LC));
        h_call(e, (const void *)dsp56k_stack_push);
        h_st32_imm(e, REG_CORE, REGOFF(DSP_REG_LA), ((relative ? at : 0) + in->ext) & 0xffff);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_mov_ri(e, H_ARG1, in->at + in->len);
        h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_SR));
        h_call(e, (const void *)dsp56k_stack_push);
        h_or_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_SR), (1u << DSP_SR_LF) | (1u << DSP_SR_FV));
        /* LF changes the block identity. Retire once, then redispatch. */
        h_st32_imm(e, REG_CORE, OFF(pc), in->at);
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in->len);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), relative ? 10 : 8);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_charge(e, t->cyc);
        emit_jump_to_epilogue(t);
        return true;
    }
    if (!strcmp(name, "brkcc") || !strcmp(name, "enddo")) {
        acc_spill_all(t, false);
        if (!strcmp(name, "brkcc")) {
            emit_cc(e, inst & 15);
            size_t taken = h_jcc(e, HC_NE);
            emit_fallthrough(t, in, in->next, 2);
            h_patch(e, taken, e->len);
            h_ld32(e, EA1, REG_CORE, REGOFF(DSP_REG_LA));
            h_add_ri(e, 0, EA1, 1);
        }
        h_stub_call_begin(e);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_do_end);
        h_stub_call_end(e);
        if (!strcmp(name, "brkcc")) {
            h_st32(e, REG_CORE, OFF(pc), EA1);
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), 0);
        } else {
            h_st32_imm(e, REG_CORE, OFF(pc), in->at);
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in->len);
        }
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), 2);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_charge(e, t->cyc);
        emit_jump_to_epilogue(t);
        return true;
    }
    if (!strcmp(name, "debug") || !strcmp(name, "debugcc") ||
        !strcmp(name, "trap") || !strcmp(name, "trapcc") ||
        !strncmp(name, "pflush", 6) || !strcmp(name, "pfree") ||
        !strncmp(name, "plock", 5) || !strncmp(name, "punlock", 7)) {
        bool debug = !strncmp(name, "debug", 5);
        bool trap = !strncmp(name, "trap", 4);
        bool conditional = !strcmp(name, "debugcc") || !strcmp(name, "trapcc");
        uint32_t cycles = debug ? (conditional ? 10 : 2) : trap ? 18 : inst == 14 || inst == 15 ? 8 : inst > 15 ? 4 : 2;
        acc_spill_all(t, false);
        size_t untaken = 0;
        if (conditional) { emit_cc(e, inst & 15); untaken = h_jcc(e, HC_EQ); }
        if (debug) h_st16_imm(e, REG_CORE, OFF(jit_stop_flags), 1);
        else {
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_mov_ri(e, H_ARG1, trap ? DSP_INTER_TRAP : DSP_INTER_ILLEGAL);
            h_call(e, (const void *)dsp56k_add_interrupt);
        }
        if (conditional) h_patch(e, untaken, e->len);
        /* Halt and exception state must be observed before any cached chain. */
        h_st32_imm(e, REG_CORE, OFF(pc), in->at);
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in->len);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), cycles);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_charge(e, t->cyc);
        emit_jump_to_epilogue(t);
        return true;
    }

    if (!strcmp(name, "jmp xxx") || !strcmp(name, "jmp ea") ||
        !strcmp(name, "jcc xxx") || !strcmp(name, "jcc ea")) {
        bool conditional = name[1] == 'c';
        bool computed = !strcmp(name + 4, "ea");
        uint32_t before = t->cyc;
        uint32_t cycles = 4;
        acc_spill_all(t, false);
        if (computed) {
            Ea ea;
            /* Even an untaken Jcc performs its address-register update. */
            emit_calc_ea(t, (inst >> 8) & 0x3F, in->ext, EA1, &ea);
            if (ea.kind == EA_IMM) {
                h_mov_ri(e, EA1, ea.imm);
            } else {
                ea_addr_reg(t, &ea);
            }
            cycles += t->cyc - before;
            t->cyc = before;
        }
        if (conditional) {
            emit_cc(e, computed ? inst & 0xF : (inst >> 12) & 0xF);
            size_t taken = h_jcc(e, HC_NE);
            emit_fallthrough(t, in, in->next, cycles);
            h_patch(e, taken, e->len);
        }
        if (computed) {
            emit_exit_to_reg(t, in, EA1, cycles);
        } else {
            emit_exit_to(t, in, inst & 0xFFF, cycles);
        }
        return true;
    }

    if (!strcmp(name, "jsr ea") || !strcmp(name, "jsr xxx") ||
        !strcmp(name, "jscc ea") || !strcmp(name, "jscc xxx") ||
        !strcmp(name, "bsr xxxx") || !strcmp(name, "bsr xxx") || !strcmp(name, "bsr Rn") ||
        !strcmp(name, "bscc xxxx") || !strcmp(name, "bscc xxx") || !strcmp(name, "bscc Rn")) {
        bool relative = name[0] == 'b';
        bool conditional = name[2] == 'c';
        bool register_relative = relative && strstr(name, "Rn");
        bool computed = !relative && !strcmp(name + (conditional ? 5 : 4), "ea");
        uint32_t before = t->cyc;
        uint32_t base_cycles = 4;
        size_t long_irq = 0, pushed;
        acc_spill_all(t, false);
        if (relative) {
            uint32_t target;
            if (register_relative) {
                h_ld32(e, EA1, REG_CORE, REGOFF(DSP_REG_R0 + ((inst >> 8) & 7)));
                h_add_ri(e, 0, EA1, at);
                h_and_ri(e, 0, EA1, 0xFFFFFF);
            } else if (!strcmp(name, "bsr xxxx") || !strcmp(name, "bscc xxxx")) {
                target = (at + in->ext) & 0xFFFFFF;
                base_cycles = 6;
            } else {
                uint32_t xxx = (inst & 0x1F) + ((inst & (0xF << 6)) >> 1);
                target = (at + ((int32_t)(xxx << 23) >> 23)) & 0xFFFFFF;
            }
            if (!register_relative) h_mov_ri(e, EA1, target);
        } else if (!computed) {
            h_mov_ri(e, EA1, inst & 0xFFF);
        } else {
            Ea ea;
            emit_calc_ea(t, (inst >> 8) & 0x3F, in->ext, EA1, &ea);
            if (ea.kind == EA_IMM) {
                h_mov_ri(e, EA1, ea.imm);
            } else {
                ea_addr_reg(t, &ea);
            }
        }
        uint32_t cycles = base_cycles + t->cyc - before;
        t->cyc = before;
        if (conditional) {
            bool low_condition = computed || register_relative || !strcmp(name, "bscc xxxx");
            emit_cc(e, low_condition ? inst & 0xF : (inst >> 12) & 0xF);
            size_t taken = h_jcc(e, HC_NE);
            emit_fallthrough(t, in, in->next, cycles);
            h_patch(e, taken, e->len);
        }
        h_st32(e, REG_CORE, OFF(pc), EA1);
        /* Interrupt entry has already saved PC/SR for a long interrupt.
         * Only unconditional JSR/BSR get the vector's no-second-push
         * behavior; conditional calls still perform their ordinary push. */
        if (!conditional) {
            h_cmp_mem16_imm(e, REG_CORE, OFF(interrupt_state), DSP_INTERRUPT_LONG);
            long_irq = h_jcc(e, HC_EQ);
        }
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_mov_ri(e, H_ARG1, in->at + in->len);
        h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_SR));
        h_call(e, (const void *)dsp56k_stack_push);
        if (!conditional) {
            pushed = h_jmp(e);
            h_patch(e, long_irq, e->len);
            h_st16_imm(e, REG_CORE, OFF(interrupt_state), DSP_INTERRUPT_DISABLED);
            h_patch(e, pushed, e->len);
        }
        /* A normal call has no post-processing beyond charging cycles:
         * PC is already set and its stack push is complete. Keep cached
         * call/return chains native. Interrupt pipelines, stack errors and
         * DO-loop boundaries still use the interpreter's post routine. */
        Stub *post;
        h_cmp_mem16_imm(e, REG_CORE, OFF(interrupt_state), DSP_INTERRUPT_NONE);
        post = stub_new(t, STUB_CTRL_POST, h_jcc(e, HC_NE));
        post->imm = 0xFFFFFFFF;
        stub_set_insn(t, post, in, cycles, before);
        h_cmp_mem16_imm(e, REG_CORE, OFF(interrupt_counter), 0);
        post = stub_new(t, STUB_CTRL_POST, h_jcc(e, HC_NE));
        post->imm = 0xFFFFFFFF;
        stub_set_insn(t, post, in, cycles, before);
        h_ld32(e, T0, REG_CORE, OFF(pc));
        h_sub_ri(e, 0, T0, 1);
        h_cmp_r_mem32(e, T0, REG_CORE, REGOFF(DSP_REG_LA));
        post = stub_new(t, STUB_CTRL_POST, h_jcc(e, HC_EQ));
        post->imm = 0xFFFFFFFF;
        stub_set_insn(t, post, in, cycles, before);
        emit_chain(t, before + cycles);
        return true;
    }

    if (!strcmp(name, "jsclr #n, [X or Y]:qq, xxxx") ||
        !strcmp(name, "jsset #n, [X or Y]:qq, xxxx") ||
        !strcmp(name, "bsclr #n, [X or Y]:qq, xxxx") ||
        !strcmp(name, "bsset #n, [X or Y]:qq, xxxx") ||
        !strcmp(name, "jsclr #n, [X or Y]:pp, xxxx") ||
        !strcmp(name, "jsset #n, [X or Y]:pp, xxxx") ||
        !strcmp(name, "bsclr #n, [X or Y]:pp, xxxx") ||
        !strcmp(name, "bsset #n, [X or Y]:pp, xxxx") ||
        !strcmp(name, "jsclr #n, S, xxxx") || !strcmp(name, "jsset #n, S, xxxx") ||
        !strcmp(name, "bsclr #n, S, xxxx") || !strcmp(name, "bsset #n, S, xxxx") ||
        !strcmp(name, "jsclr #n, [X or Y]:aa, xxxx") ||
        !strcmp(name, "jsset #n, [X or Y]:aa, xxxx") ||
        !strcmp(name, "bsclr #n, [X or Y]:aa, xxxx") ||
        !strcmp(name, "bsset #n, [X or Y]:aa, xxxx") ||
        !strcmp(name, "jsclr #n, [X or Y]:ea, xxxx") ||
        !strcmp(name, "jsset #n, [X or Y]:ea, xxxx") ||
        !strcmp(name, "bsclr #n, [X or Y]:ea, xxxx") ||
        !strcmp(name, "bsset #n, [X or Y]:ea, xxxx")) {
        bool indirect = strstr(name, ":ea") != NULL;
        if (indirect && ((inst >> 11) & 7) == 6) return false;
        uint32_t before = t->cyc;
        /* X and Y peripheral buses use independent callbacks. */
        uint32_t target = name[0] == 'b' ? (at + in->ext) & 0xffffff : in->ext;
        if (strstr(name, ", S, xxxx")) {
            int reg = (inst >> 8) & 63;
            if (!reg_supported(reg) && (reg < DSP_REG_SR || reg > DSP_REG_LC)) return false;
            if (reg == DSP_REG_SR) emit_flags_flush(t);
            emit_read_reg(t, reg, V1);
            acc_spill_all(t, false);
        } else if (indirect) {
            acc_spill_all(t, false);
            Ea ea;
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
            ea_addr_reg(t, &ea);
            emit_read_mem(t, (inst >> 6) & 1, EA1, V1);
        } else {
            acc_spill_all(t, false);
            bool short_memory = strstr(name, ":aa") != NULL;
            uint32_t base = short_memory ? 0 : strstr(name, ":pp") ? 0xffffc0 : 0xffff80;
            h_mov_ri(e, EA1, base + ((inst >> 8) & 63));
            emit_read_mem(t, (inst >> 6) & 1, EA1, V1);
        }
        uint32_t cycles = 6 + t->cyc - before;
        t->cyc = before;
        h_test_ri(e, 0, V1, 1u << (inst & 31));
        size_t taken = h_jcc(e, name[2] == 'c' ? HC_EQ : HC_NE);
        emit_fallthrough(t, in, in->next, cycles);
        h_patch(e, taken, e->len);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_mov_ri(e, H_ARG1, in->at + in->len);
        h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_SR));
        h_call(e, (const void *)dsp56k_stack_push);
        emit_stack_check(t, in, target, cycles);
        emit_exit_to(t, in, target, cycles);
        return true;
    }

    if (!strncmp(name, "jclr #n, ", 9) || !strncmp(name, "jset #n, ", 9)) {
        bool clear = name[1] == 'c';
        int space = (inst >> 6) & 1;
        int reg = (inst >> 8) & 0x3F;
        uint32_t next = in->next;
        size_t taken;
        if (!strcmp(name + 9, "S, xxxx")) {
            if (!reg_supported(reg) && (reg < DSP_REG_SR || reg > DSP_REG_LC)) {
                return false;
            }
            if (reg == DSP_REG_SR) emit_flags_flush(t);
            emit_read_reg(t, reg, V1);
            acc_spill_all(t, false);
        } else {
            acc_spill_all(t, false);
            if (strstr(name, ":qq")) {
                h_mov_ri(e, EA1, 0xffff80 + reg);
            } else if (strstr(name, ":pp")) {
                h_mov_ri(e, EA1, 0xFFFFC0 + reg);
            } else if (strstr(name, ":aa")) {
                h_mov_ri(e, EA1, reg);
            } else if (strstr(name, ":ea")) {
                Ea ea;
                emit_calc_ea(t, reg, in->ext, EA1, &ea);
                if (ea.kind == EA_IMM) {
                    h_mov_ri(e, EA1, ea.imm);
                    next = at + 3;
                } else {
                    ea_addr_reg(t, &ea);
                    if (ea.kind == EA_ABS) {
                        next = at + 3;
                    }
                }
            } else {
                return false;
            }
            emit_read_mem(t, space, EA1, V1);
        }
        h_test_ri(e, 0, V1, 1u << (inst & 0x1F));
        taken = h_jcc(e, clear ? HC_EQ : HC_NE);
        /* The operand has already been read; post-processing must not
         * repeat a peripheral read when the target ends a DO loop. */
        emit_fallthrough(t, in, next, 6);
        h_patch(e, taken, e->len);
        emit_exit_to(t, in, in->ext, 6);
        return true;
    }

    if (!strcmp(name, "bcc Rn") || !strcmp(name, "bra Rn")) {
        acc_spill_all(t, false);
        if (name[1] == 'c') {
            emit_cc(e, inst & 15);
            size_t taken = h_jcc(e, HC_NE);
            emit_fallthrough(t, in, in->next, 2);
            h_patch(e, taken, e->len);
        }
        h_ld32(e, EA1, REG_CORE, REGOFF(DSP_REG_R0 + ((inst >> 8) & 7)));
        h_add_ri(e, 0, EA1, at);
        h_and_ri(e, 0, EA1, 0xFFFFFF);
        emit_exit_to_reg(t, in, EA1, 2);
        return true;
    }

    if (!strcmp(name, "bcc xxxx") || !strcmp(name, "bcc xxx") ||
        !strcmp(name, "bra xxxx") || !strcmp(name, "bra xxx")) {
        uint32_t target;
        int cc;
        if (!strcmp(name, "bcc xxx") || !strcmp(name, "bra xxx")) {
            uint32_t xxx = (inst & 0x1F) + ((inst & (0xF << 6)) >> 1);
            target = (at + ((int32_t)(xxx << 23) >> 23)) & 0xFFFFFF;
            cc = name[1] == 'r' ? -1 : (inst >> 12) & 0xF;
        } else {
            target = (at + in->ext) & 0xFFFFFF;
            cc = name[1] == 'r' ? -1 : inst & 0xF;
        }
        acc_spill_all(t, false);
        if (cc >= 0) {
            size_t j;
            emit_cc(e, cc);
            j = h_jcc(e, HC_NE);
            emit_fallthrough(t, in, in->next, 2);
            h_patch(e, j, e->len);
        }
        emit_exit_to(t, in, target, 2);
        return true;
    }

    if (!strcmp(name, "brclr #n, S, xxxx") || !strcmp(name, "brset #n, S, xxxx")) {
        int numreg = (inst >> 8) & 0x3F;
        int numbit = inst & 0x1F;
        uint32_t target = (at + in->ext) & 0xFFFFFF;
        size_t j;
        if (!reg_supported(numreg) && (numreg < DSP_REG_SR || numreg > DSP_REG_LC)) {
            return false;
        }
        if (numreg == DSP_REG_SR) emit_flags_flush(t);
        emit_read_reg(t, numreg, V1);
        acc_spill_all(t, false);
        h_test_ri(e, 0, V1, 1u << numbit);
        j = h_jcc(e, name[2] == 'c' ? HC_EQ : HC_NE);
        emit_fallthrough(t, in, in->next, 6);
        h_patch(e, j, e->len);
        emit_exit_to(t, in, target, 6);
        return true;
    }

    if (!strcmp(name, "brclr #n, [X or Y]:pp, xxxx") || !strcmp(name, "brset #n, [X or Y]:pp, xxxx") ||
        !strcmp(name, "brclr #n, [X or Y]:qq, xxxx") || !strcmp(name, "brset #n, [X or Y]:qq, xxxx") ||
        !strcmp(name, "brclr #n, [X or Y]:aa, xxxx") || !strcmp(name, "brset #n, [X or Y]:aa, xxxx") ||
        !strcmp(name, "brclr #n, [X or Y]:ea, xxxx") || !strcmp(name, "brset #n, [X or Y]:ea, xxxx")) {
        bool indirect = strstr(name, ":ea") != NULL;
        if (indirect && ((inst >> 11) & 7) == 6) return false;
        uint32_t before = t->cyc;
        int memspace = (inst >> 6) & 1;
        bool short_memory = strstr(name, ":aa") != NULL;
        bool low_peripheral = strstr(name, ":qq") != NULL;
        uint32_t addr = (short_memory ? 0 : low_peripheral ? 0xffff80 : 0xffffc0) + ((inst >> 8) & 63);
        int numbit = inst & 0x1F;
        uint32_t target = (at + in->ext) & 0xFFFFFF;
        size_t j;
        acc_spill_all(t, false);
        if (indirect) {
            Ea ea;
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
            ea_addr_reg(t, &ea);
        } else h_mov_ri(e, EA1, addr);
        emit_read_mem(t, memspace, EA1, V1);
        uint32_t cycles = 6 + t->cyc - before;
        t->cyc = before;
        h_test_ri(e, 0, V1, 1u << numbit);
        j = h_jcc(e, name[2] == 'c' ? HC_EQ : HC_NE);
        /* The operand was read already; finish a DO boundary without
         * reinterpreting the branch and repeating that read. */
        emit_fallthrough(t, in, in->next, cycles);
        h_patch(e, j, e->len);
        emit_exit_to(t, in, target, cycles);
        return true;
    }

    if (!strcmp(name, "rti")) {
        acc_spill_all(t, false);
        /* Pop replaces SSL with the preceding frame. Snapshot the return
         * status first, and preserve it across either host calling ABI. */
        h_ld32(e, V1, REG_CORE, REGOFF(DSP_REG_SSL));
        h_stub_call_begin(e);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_stack_pop);
        h_stub_call_end(e);
        h_st32(e, REG_CORE, OFF(pc), T0);
        h_st32(e, REG_CORE, REGOFF(DSP_REG_SR), V1);
        /* Restoring SR can change scaling and LF. Retire once and select
         * the resulting block identity, including loop/stack exceptions. */
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), 0);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), 4);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_charge(e, t->cyc);
        emit_jump_to_epilogue(t);
        return true;
    }

    if (!strcmp(name, "rts")) {
        acc_spill_all(t, false);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_stack_pop);
        h_st32(e, REG_CORE, OFF(pc), T0);
        /* the stack error, or the loop's end at the new PC: the rest
         * through dsp56k_post; its PC is set */
        {
            size_t j, j2;
            Stub *s;
            h_cmp_mem16_imm(e, REG_CORE, OFF(interrupt_counter), 0);
            j = h_jcc(e, HC_NE);
            h_sub_ri(e, 0, T0, 1);
            h_cmp_r_mem32(e, T0, REG_CORE, REGOFF(DSP_REG_LA));
            j2 = h_jcc(e, HC_EQ);
            s = stub_new(t, STUB_CTRL_POST, j);
            s->imm = 0xFFFFFFFF;    /* the PC as set */
            stub_set_insn(t, s, in, 4, t->cyc);
            s = stub_new(t, STUB_CTRL_POST, j2);
            s->imm = 0xFFFFFFFF;
            stub_set_insn(t, s, in, 4, t->cyc);
        }
        emit_chain(t, t->cyc + 4);
        return true;
    }

    if (!strcmp(name, "do #xxx, expr") || !strcmp(name, "dor #xxx, label") || !strcmp(name, "dor S, label") ||
        !strcmp(name, "do S, expr") || !strcmp(name, "do [X or Y]:aa, expr") ||
        !strcmp(name, "dor [X or Y]:aa, label") ||
        !strcmp(name, "do [X or Y]:ea, expr") || !strcmp(name, "dor [X or Y]:ea, label")) {
        bool indirect = strstr(name, ":ea,") != NULL;
        bool from_memory = indirect || strstr(name, ":aa,") != NULL;
        /* The endpoint occupies the extension word. Retain the legacy DO
         * decoder path for its non-indirect encodings. */
        if (indirect && ((inst >> 11) & 7) == 6) return false;
        uint32_t before = t->cyc;
        bool from_reg = !from_memory && strcmp(name, "dor #xxx, label") != 0 && strcmp(name, "do #xxx, expr") != 0;
        bool absolute = !strncmp(name, "do ", 3);
        unsigned reg = (inst >> 8) & 63;
        if (from_reg && !reg_supported(reg) &&
            !(reg >= DSP_REG_SR && reg <= DSP_REG_LC)) {
            return false;
        }
        uint32_t la = ((absolute ? 0 : at) + in->ext) & 0xFFFF;
        uint32_t lc = ((inst >> 8) & 0xFF) + ((inst & 0xF) << 8);
        acc_spill_all(t, false);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_ld32(e, H_ARG1, REG_CORE, REGOFF(DSP_REG_LA));
        h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_LC));
        h_call(e, (const void *)dsp56k_stack_push);
        h_st32_imm(e, REG_CORE, REGOFF(DSP_REG_LA), la);
        if (absolute && from_reg) {
            /* DO reads after the first push/LA update, before saving SR.
             * Accumulator limiting must be visible in that saved status. */
            emit_read_reg(t, reg, V1);
            h_and_ri(e, 0, V1, 0xFFFF);
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), V1);
        }
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_mov_ri(e, H_ARG1, in->at + in->len);
        h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_SR));
        h_call(e, (const void *)dsp56k_stack_push);
        h_and_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_SR), ~(1u << DSP_SR_FV));
        h_or_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_SR), 1 << DSP_SR_LF);
        if (from_memory) {
            /* Memory counts are read once after both stack pushes and LF. */
            if (indirect) {
                Ea ea;
                emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
                emit_read_mem(t, (inst >> 6) & 1, ea_addr_reg(t, &ea), V1);
            } else {
                h_mov_ri(e, EA1, (inst >> 8) & 63);
                emit_read_mem(t, (inst >> 6) & 1, EA1, V1);
            }
            h_and_ri(e, 0, V1, 0xFFFF);
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), V1);
        } else if (!from_reg) {
            h_st32_imm(e, REG_CORE, REGOFF(DSP_REG_LC), lc);
        } else if (!absolute) {
            /* DOR reads after both pushes and LF is set. SR, SP, SSH,
             * SSL and LA operands must observe those effects exactly. */
            emit_read_reg(t, reg, V1);
            h_and_ri(e, 0, V1, 0xFFFF);
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), V1);
        }
        uint32_t cycles = 6 + t->cyc - before;
        t->cyc = before;
        if (t->interrupt_retirement) {
            emit_fallthrough(t, in, in->next, cycles);
            return true;
        }
        emit_stack_check(t, in, in->next, cycles);
        /* DOR enables LF. Chain through that identity's stable table;
         * a missing translation still leaves through the normal path. */
        dspjit_block_fn *previous_table = t->table;
        t->table = t->loop_table;
        if (in->next == la + 1) {
            emit_exit_to(t, in, in->next, cycles);
        } else {
            emit_chain_to(t, in->next, t->cyc + cycles);
        }
        t->table = previous_table;
        return true;
    }

    if (!strcmp(name, "rep [X or Y]:aa") || !strcmp(name, "rep [X or Y]:ea")) {
        bool indirect = !strcmp(name, "rep [X or Y]:ea");
        uint32_t before = t->cyc;
        acc_spill_all(t, false);
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_LC));
        h_st32(e, REG_CORE, REGOFF(DSP_REG_LCSAVE), T0);
        /* The peripheral read observes setup before LC receives its value. */
        h_st32_imm(e, REG_CORE, OFF(loop_rep), 1);
        h_st32_imm(e, REG_CORE, OFF(pc_on_rep), 1);
        h_st32_imm(e, REG_CORE, OFF(pc), in->at);
        h_st32_imm(e, REG_CORE, OFF(cur_inst), in->inst);
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in->len);
        if (indirect) {
            Ea ea;
            emit_calc_ea(t, (inst >> 8) & 63, in->ext, EA1, &ea);
            /* The interpreter ignores calc_ea's immediate tag here: the
             * extension supplies a data-memory address in both long forms. */
            if (ea.kind == EA_IMM) { ea.kind = EA_ABS; ea.abs = ea.imm; }
            ea_addr_reg(t, &ea);
        } else {
            h_mov_ri(e, EA1, (inst >> 8) & 63);
        }
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), 2 + t->cyc - before);
        emit_read_mem(t, (inst >> 6) & 1, EA1, V1);
        /* Unlike register counts, memory counts retain all returned bits
         * until the first body decrement. Post expands an exact zero. */
        h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), V1);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), 4 + t->cyc - before);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_charge(e, before);
        emit_jump_to_epilogue(t);
        return true;
    }

    if (!strcmp(name, "rep #xxx") || !strcmp(name, "rep S")) {
        bool from_reg = !strcmp(name, "rep S");
        unsigned reg = (inst >> 8) & 63;
        if (from_reg && !reg_supported(reg) &&
            !(reg >= DSP_REG_SR && reg <= DSP_REG_LC)) {
            return false;
        }
        uint32_t lc = ((inst >> 8) & 0xFF) + ((inst & 0xF) << 8);
        acc_spill_all(t, false);
        /* emu_rep_imm, then dsp_postexecute_update_pc's first pass over
         * the REP (LC 0 counts 65536; the REP's instruction next) */
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_LC));
        h_st32(e, REG_CORE, REGOFF(DSP_REG_LCSAVE), T0);
        if (from_reg) {
            emit_read_reg(t, reg, V1);
            h_and_ri(e, 0, V1, 0xFFFF);
            h_cmp_ri(e, 0, V1, 0);
            size_t nonzero = h_jcc(e, HC_NE);
            h_mov_ri(e, V1, 0x10000);
            h_patch(e, nonzero, e->len);
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), V1);
        } else {
            h_st32_imm(e, REG_CORE, REGOFF(DSP_REG_LC), lc ? lc : 0x10000);
        }
        h_st32_imm(e, REG_CORE, OFF(loop_rep), 1);
        if (t->interrupt_retirement) {
            /* Publish REP's setup marker, not a completed body iteration.
             * Post handles zero counts, coincident DO ends and defers the
             * interrupt pipeline while the repeat remains active. */
            h_st32_imm(e, REG_CORE, OFF(pc_on_rep), 1);
            h_st32_imm(e, REG_CORE, OFF(pc), in->at);
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in->len);
            h_st16_imm(e, REG_CORE, OFF(instr_cycle), 4);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_post);
            emit_charge(e, t->cyc);
            emit_jump_to_epilogue(t);
            return true;
        }
        h_st32_imm(e, REG_CORE, OFF(pc_on_rep), 0);
        h_st32_imm(e, REG_CORE, OFF(pc), in->next);
        /* LF is part of the cache identity; without a DO loop no check
         * is needed. A coincident DO boundary must observe REP's first
         * post pass, not decrement LC as if its body had executed. */
        if (t->loop_active) {
            h_cmp_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_LA), (int32_t)in->next - 1);
            Stub *post = stub_new(t, STUB_REP_SETUP_POST, h_jcc(e, HC_EQ));
            post->imm = 0xFFFFFFFF;
            stub_set_insn(t, post, in, 4, t->cyc);
        }
        emit_charge(e, t->cyc + 4);
        emit_jump_to_epilogue(t);
        return true;
    }

    return false;
}


/* after a native instruction: the DO loop's end, when the PC reached
 * LA+1 inside one; and, after one that wrote X or Y, the halt a write to the
 * peripherals may have asked for, or P code changed by a DMA callback. */
static void emit_insn_checks(Tr *t, const Insn *in, uint32_t cycles)
{
    Emitter *e = &t->e;
    size_t j;

    if (t->wrote_memory) {
        h_cmp_mem16_imm(e, REG_CORE, OFF(jit_stop_flags), 0);
        j = h_jcc(e, HC_NE);
        stub_set_insn(t, stub_new(t, STUB_WRITE_EXIT, j), in, cycles, t->cyc - cycles);
        t->wrote_memory = false;
    }
}

/* the block's last instruction, when it runs on into the next word: a DO
 * loop may end with it. No loop ends with one before it (emit_entry). */
static void emit_loop_check(Tr *t, const Insn *in, uint32_t cycles)
{
    Emitter *e = &t->e;
    size_t j;

    if (t->loop_active) {
        h_cmp_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_LA), in->next - 1);
        j = h_jcc(e, HC_EQ);
        stub_set_insn(t, stub_new(t, STUB_LOOPEND, j), in, cycles, t->cyc - cycles);
    }
}

static void emit_stubs(Tr *t)
{
    Emitter *e = &t->e;

    for (int i = 0; i < t->nstubs; i++) {
        Stub *s = &t->stubs[i];

        h_patch(e, s->jump, e->len);
        switch (s->kind) {
        case STUB_LOOPEND: {
            /* in a DO loop? (LF) */
            size_t j, j2;
            h_test_mem8_imm(e, REG_CORE, REGOFF(DSP_REG_SR) + 1, 0x80);
            h_jcc_to(e, HC_EQ, s->back);
            emit_flags_flush_stub(t, s);
            for (int n = 0; n < 2; n++) {
                if (s->dirty[n]) {
                    emit_acc_store(e, n);
                }
            }
            /* dsp_postexecute_update_pc: one pass fewer; the loop again
             * from its start (SSH), or, after the last, ended */
            h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_LC));
            h_sub_ri(e, 0, T0, 1);
            h_and_ri(e, 0, T0, 0xFFFF);
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), T0);
            size_t repeat = h_jcc(e, HC_NE);
            h_test_mem8_imm(e, REG_CORE, REGOFF(DSP_REG_SR) + 2, 1);
            j = h_jcc(e, HC_EQ);
            h_patch(e, repeat, e->len);
            h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_SSH));
            h_st32(e, REG_CORE, OFF(pc), T0);
            emit_chain(t, s->cyc_before + s->cycles);
            h_patch(e, j, e->len);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_do_end);
            h_st32_imm(e, REG_CORE, OFF(pc), s->next);
            /* a stack error: its interrupt */
            h_cmp_mem16_imm(e, REG_CORE, OFF(interrupt_counter), 0);
            j2 = h_jcc(e, HC_EQ);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_post_interrupts);
            h_patch(e, j2, e->len);
            /* out: the SR restored may be another scaling mode's */
            emit_charge(e, s->cyc_before + s->cycles);
            emit_jump_to_epilogue(t);
            continue;
        }

        case STUB_REP_POST:
            emit_flags_flush_stub(t, s);
            for (int n = 0; n < 2; n++) {
                if (s->dirty[n]) {
                    emit_acc_store(e, n);
                }
            }
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), REG_LC);
            emit_rep_charge(e, s->cycles, 0);
            h_st32_imm(e, REG_CORE, OFF(pc), s->at);
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), s->len);
            h_st16_imm(e, REG_CORE, OFF(instr_cycle), s->cycles);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_post);
            emit_jump_to_epilogue(t);
            continue;

        case STUB_STATUS_POST:
            emit_flags_flush_stub(t, s);
            for (int n = 0; n < 2; n++) {
                if (s->dirty[n]) {
                    emit_acc_store(e, n);
                }
            }
            h_st32_imm(e, REG_CORE, OFF(pc), s->at);
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), s->len);
            h_st16_imm(e, REG_CORE, OFF(instr_cycle), s->cycles);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_post);
            emit_charge(e, s->cyc_before);
            emit_jump_to_epilogue(t);
            continue;

        case STUB_REP_SETUP_POST:
            h_st32_imm(e, REG_CORE, OFF(pc_on_rep), 1);
            /* fall through */
        case STUB_CTRL_POST:
            if (s->imm != 0xFFFFFFFF) {
                h_st32_imm(e, REG_CORE, OFF(pc), s->imm);
            }
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), 0);
            h_st16_imm(e, REG_CORE, OFF(instr_cycle), s->cycles);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_post);
            emit_charge(e, s->cyc_before);
            emit_jump_to_epilogue(t);
            continue;

        case STUB_WRITE_EXIT: {
            emit_flags_flush_stub(t, s);
            for (int n = 0; n < 2; n++) {
                if (s->dirty[n]) {
                    emit_acc_store(e, n);
                }
            }
            /* The callback stops execution after this instruction retires:
             * DO endpoints and interrupt bookkeeping still take effect. */
            h_st32_imm(e, REG_CORE, OFF(pc), s->at);
            h_st32_imm(e, REG_CORE, OFF(cur_inst_len), s->len);
            h_st16_imm(e, REG_CORE, OFF(instr_cycle), s->cycles);
            h_mov_rr(e, 1, H_ARG0, REG_CORE);
            h_call(e, (const void *)dsp56k_post);
            emit_charge(e, s->cyc_before);
            emit_jump_to_epilogue(t);
            continue;
        }

        case STUB_READ_X: {
            /* the mixbuffer in line, the rest through the interpreter */
            if (t->core->is_gp) {
                size_t j;
                h_lea(e, 0, T0, s->reg, -DSP_MIXBUFFER_BASE);
                h_cmp_ri(e, 0, T0, DSP_MIXBUFFER_SIZE);
                j = h_jcc(e, HC_AE);
                h_ld64(e, T1, REG_CORE, OFF(mixbuffer_view));
                h_ld32_idx4(e, s->reg2, T1, T0, 0);
                h_jmp_to(e, s->back);
                h_patch(e, j, e->len);
            }
            emit_io_position(t, s);
            emit_stub_call_begin(e);
            h_mov_rr(e, 0, H_ARG1, s->reg);
            h_call(e, (const void *)jit_read_x);
            emit_stub_call_end(e);
            h_st32_imm(e, REG_CORE, OFF(jit_io_cycles), 0);
            h_mov_rr(e, 0, s->reg2, T0);
            break;
        }
        case STUB_WRITE_X: {
            if (t->core->is_gp) {
                size_t j;
                h_lea(e, 0, T0, s->reg, -DSP_MIXBUFFER_BASE);
                h_cmp_ri(e, 0, T0, DSP_MIXBUFFER_SIZE);
                j = h_jcc(e, HC_AE);
                h_ld64(e, T1, REG_CORE, OFF(mixbuffer_view));
                h_st32_idx4(e, T1, T0, 0, s->reg2);
                h_jmp_to(e, s->back);
                h_patch(e, j, e->len);
            }
            emit_io_position(t, s);
            emit_stub_call_begin(e);
            /* the value first: H_ARG1 may be the address register on Win64 */
            h_mov_rr(e, 0, H_ARG2, s->reg2);
            h_mov_rr(e, 0, H_ARG1, s->reg);
            h_call(e, (const void *)jit_write_x);
            emit_stub_call_end(e);
            h_st32_imm(e, REG_CORE, OFF(jit_io_cycles), 0);
            break;
        }
        case STUB_REFILL_BUDGET:
            h_mov_ri(e, T0, (uintptr_t)t->run_until_halt);
            h_cmp_mem8_imm(e, T0, 0, 0);
            h_jcc_abs(e, HC_EQ, t->leave);
            h_cmp_mem8_imm(e, REG_CORE, OFF(is_idle), 0);
            h_jcc_abs(e, HC_NE, t->leave);
            {
                size_t top = e->len;
                h_add_mem32_imm(e, REG_CORE, OFF(jit_cycles), 1000);
                h_jcc_to(e, HC_LE, top);
            }
            h_jmp_to(e, s->back);
            continue;

        case STUB_READ_P:
            emit_stub_call_begin(e);
            h_mov_rr(e, 0, H_ARG1, s->reg);
            h_call(e, (const void *)jit_read_p);
            emit_stub_call_end(e);
            h_mov_rr(e, 0, s->reg2, T0);
            break;

        case STUB_READ_Y:
            emit_stub_call_begin(e);
            h_mov_rr(e, 0, H_ARG1, s->reg);
            h_call(e, (const void *)jit_read_y);
            emit_stub_call_end(e);
            h_mov_rr(e, 0, s->reg2, T0);
            break;
        case STUB_WRITE_Y:
            emit_stub_call_begin(e);
            h_mov_rr(e, 0, H_ARG2, s->reg2);
            h_mov_rr(e, 0, H_ARG1, s->reg);
            h_call(e, (const void *)jit_write_y);
            emit_stub_call_end(e);
            break;

        case STUB_RN_UPDATE:
            emit_stub_call_begin(e);
            switch (s->modkind) {
            case MOD_IMM:
                h_mov_ri(e, H_ARG2, (uint32_t)s->imm);
                break;
            case MOD_PLUS_N:
                h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_N0 + s->n));
                break;
            case MOD_MINUS_N:
                h_ld32(e, H_ARG2, REG_CORE, REGOFF(DSP_REG_N0 + s->n));
                h_neg(e, 0, H_ARG2);
                break;
            }
            h_mov_ri(e, H_ARG1, s->n);
            h_call(e, (const void *)dsp56k_update_rn);
            emit_stub_call_end(e);
            break;

        case STUB_EA_RN_PLUS_N:
            emit_stub_call_begin(e);
            h_mov_ri(e, H_ARG1, s->n);
            h_call(e, (const void *)dsp56k_ea_rn_plus_n);
            emit_stub_call_end(e);
            h_mov_rr(e, 0, s->reg, T0);
            break;

        case STUB_LIMIT: {
            /* the limit of the accumulator's sign; L set */
            size_t j;
            h_mov_ri(e, s->reg2, 0x7FFFFF);
            h_test_rr(e, 1, s->reg, s->reg);
            j = h_jcc(e, HC_NS);
            h_mov_ri(e, s->reg2, 0x800000);
            h_patch(e, j, e->len);
            h_or_mem32_imm(e, REG_CORE, REGOFF(DSP_REG_SR), SR_L);
            break;
        }
        }
        h_jmp_to(e, s->back);
    }
}

static bool decode_insn(dsp_core_t *core, uint32_t at, Insn *in)
{
    dsp56k_decode(core, at, &in->d);
    in->at = at;
    in->inst = in->d.inst;
    in->len = in->d.len;
    in->ext = at + 1 < DSP_PRAM_SIZE ? core->pram[at + 1] & 0xFFFFFF : 0;
    in->next = (at + in->len) & (DSP_PRAM_SIZE - 1);
    in->np = np_kind(in);
    return in->d.emu != NULL;
}

/* whether the translator makes native code for the instruction */
static bool insn_native(const Insn *in)
{
    if (in->d.control) {
        return false;
    }
    if (dsp56k_is_parallel(in->inst)) {
        return pm_supported(in);
    }
    return in->np != NP_NONE;
}

#ifdef DSPJIT_TEST
/* Query the production eligibility gate without executing reserved words. */
int dspjit_test_parallel_native(uint32_t instruction)
{
    Insn in = { .inst = instruction };
    return dsp56k_is_parallel(instruction) && insn_native(&in);
}
#endif

/* the native code for an instruction insn_native says yes to, without
 * the checks after it; its cycles added to t->cyc */
static void emit_native(Tr *t, const Insn *in)
{
    t->cyc += dsp56k_base_cycles(in->inst);
    if (dsp56k_is_parallel(in->inst)) {
        emit_parallel(t, in);
    } else {
        emit_nonparallel(t, in, in->np);
    }
}

/* The way into and out of the blocks' code, at the start of the cache:
 * enter(core, fn) saves the host registers the code uses, puts the
 * state pointer in place (and the Win64 shadow space for the calls) and
 * jumps to the block; a block ends with a jump to the next one, or to
 * leave, which restores the registers and returns to enter's caller. */
static void emit_trampolines(DspJit *jit)
{
    Emitter e;

    qemu_thread_jit_write();
    emit_init(&e, jit->cache, jit->cache_committed);
    jit->enter = (dspjit_enter_fn)e.buf;
    h_enter(&e);
    jit->leave = e.buf + e.len;
    h_leave(&e);
    qemu_thread_jit_execute();

    dspjit_code_written(e.buf, e.len);
    jit->cache_base = (e.len + 15) & ~(size_t)15;
    jit->cache_used = jit->cache_base;
}

static void translate_begin(DspJit *jit, int mode)
{
    Tr *t = jit->tr;
    Emitter *e = &t->e;

    /* emit_init and the assignments below replace emitter/pointer state.
     * Only per-translation flags and counters need resetting. */
#ifdef DSPJIT_TEST
    memset(t, 0xA5, offsetof(Tr, stubs));
#endif
    t->loaded[0] = t->loaded[1] = false;
    t->dirty[0] = t->dirty[1] = false;
    t->cyc = 0;
    t->insn_cycle_base = 0;
    t->rep_active = false;
    t->rep_cycles = 0;
    t->wrote_memory = false;
    t->interrupt_retirement = false;
    t->end = 0;
    t->last_at = 0;
    t->nstubs = 0;
    t->core = jit->core;
    t->mode = mode & 3;
    t->loop_active = (mode & 4) != 0;
    t->lazy_acc = -1;
    t->leave = jit->leave;
    t->run_until_halt = &jit->run_until_halt;
    t->eun = jit->eun;
    t->table = jit->blocks[mode];
    t->loop_table = jit->blocks[(mode & 3) | 4];
    /* the cache writable to this thread until translate_end (macOS) */
    qemu_thread_jit_write();
    /* The emitter cannot write past committed pages. An overflowing
     * translation commits another chunk and retries before publication. */
    emit_init(e, jit->cache + jit->cache_used, jit->cache_committed - jit->cache_used);
}

/* the stubs; the block's function, or NULL when it did not fit (the
 * caller empties the cache and tries again) */
static dspjit_block_fn translate_end(DspJit *jit)
{
    Tr *t = jit->tr;
    Emitter *e = &t->e;

    emit_stubs(t);
    qemu_thread_jit_execute();

    if (e->overflow) {
        return NULL;
    }
    dspjit_code_written(e->buf, e->len);
    /* 16-byte aligned starts */
    jit->cache_used += (e->len + 15) & ~(size_t)15;
    return (dspjit_block_fn)e->buf;
}

/* A block's entry. It is emitted with nothing known about the block, to be
 * emitted again over that, in the same number of bytes, when it is made.
 * A DSP instruction may finish across a deadline, but its successor must
 * wait for the next source tick: the block runs when even its last
 * instruction starts within the remaining budget. And no DO loop may end
 * before its last instruction, or the block is made again, up to there. */
static void emit_entry(DspJit *jit, uint32_t pc, uint32_t last_start, size_t *stubs)
{
    Tr *t = jit->tr;
    Emitter *e = &t->e;
    size_t deadline, split = 0;

    h_cmp_mem32_imm12(e, REG_CORE, OFF(jit_cycles), last_start);
    deadline = h_jcc(e, HC_LE);
    if (t->loop_active) {
        h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_LA));
        h_sub_ri12(e, 0, T0, pc);
        h_cmp_ri12(e, 0, T0, t->last_at - pc);
        split = h_jcc(e, HC_B);
    }
    if (!stubs) {
        return;
    }
    size_t body = e->len;
    e->len = *stubs;
    h_patch(e, deadline, e->len);
    h_mov_ri(e, T0, (uintptr_t)&jit->deadline_step);
    h_st32_imm(e, T0, 0, 1);
    emit_jump_to_epilogue(t);
    if (t->loop_active) {
        h_patch(e, split, e->len);
        h_mov_ri(e, T0, (uintptr_t)&jit->loop_split);
        h_st32_imm(e, T0, 0, 1);
        emit_jump_to_epilogue(t);
    }
    *stubs = e->len;
    e->len = body;
}

/* The block at pc, for the scaling mode */
static dspjit_block_fn dspjit_translate(DspJit *jit, int mode, uint32_t pc)
{
    dsp_core_t *core = jit->core;
    Tr *t = jit->tr;
    uint32_t at;

retry:
    at = pc;
    translate_begin(jit, mode);
    uint32_t last_start = 0;
    uint32_t la = core->registers[DSP_REG_LA];
    Insn last;
    uint32_t last_cycles = 0;

    t->last_at = pc;
    emit_entry(jit, pc, 0, NULL);
    size_t body = t->e.len;

    for (int n = 0; n < DSPJIT_BLOCK_MAX_INSNS; n++) {
        Insn in;
        uint32_t cyc_before;
        bool done = false;

        if (at >= DSP_PRAM_SIZE) {
            break;
        }
        if (!decode_insn(core, at, &in)) {
            /* A preceding DMA write may populate this word at run time.
             * Do not fault or execute a guessed instruction speculatively. */
            if (n == 0) return NULL;
            emit_loop_check(t, &last, last_cycles);
            t->end = at;
            acc_spill_all(t, false);
            emit_chain_to(t, at, t->cyc);
            t->cyc = 0;
            done = true;
            break;
        }
        cyc_before = t->cyc;
        last_start = cyc_before;
        t->insn_cycle_base = cyc_before;
        t->last_at = at;
        t->end = at + in.len;

        if (insn_native(&in)) {
            emit_native(t, &in);
            if (in.np == NP_MOVEC_SPECIAL || in.np == NP_MOVEM_P_SPECIAL ||
                in.np == NP_MOVEP_SPECIAL || in.np == NP_MOVEP_P ||
                in.np == NP_STATUS_MODE || in.np == NP_BIT_CONTROL ||
                in.np == NP_MOVE_XY_LONG_SPECIAL) {
                /* Control transfers may change scale/LF, stack state or LC.
                 * Post once, then select the resulting cache identity. */
                acc_spill_all(t, false);
                h_st32_imm(&t->e, REG_CORE, OFF(pc), in.at);
                h_st32_imm(&t->e, REG_CORE, OFF(cur_inst_len), in.len);
                h_st16_imm(&t->e, REG_CORE, OFF(instr_cycle), t->cyc - cyc_before);
                h_mov_rr(&t->e, 1, H_ARG0, REG_CORE);
                h_call(&t->e, (const void *)dsp56k_post);
                emit_charge(&t->e, cyc_before);
                emit_jump_to_epilogue(t);
                t->cyc = 0;
                done = true;
            } else if (in.np == NP_MOVEM_P_WRITE) {
                /* A write can replace this opcode, its extension, or the
                 * next instruction. Never translate past it or resume
                 * already decoded code from before invalidation. */
                uint32_t cycles = t->cyc - cyc_before;
                t->cyc = cyc_before;
                emit_exit_to(t, &in, in.next, cycles);
                t->cyc = 0;
                done = true;
            } else {
                if (in.np == NP_MOVEC_SR) {
                    /* Leave only when this write changes the code's scale/LF
                     * identity. Ordinary flag restores stay in native code. */
                    h_ld32(&t->e, T0, REG_CORE, REGOFF(DSP_REG_SR));
                    h_and_ri(&t->e, 0, T0, (3 << DSP_SR_S0) | (1 << DSP_SR_LF));
                    h_cmp_ri(&t->e, 0, T0, (t->mode << DSP_SR_S0) |
                             (t->loop_active ? 1 << DSP_SR_LF : 0));
                    size_t j = h_jcc(&t->e, HC_NE);
                    stub_set_insn(t, stub_new(t, STUB_STATUS_POST, j), &in,
                                  t->cyc - cyc_before, cyc_before);
                }
                emit_insn_checks(t, &in, t->cyc - cyc_before);
            }
        } else if (in.d.control && emit_control(t, &in)) {
            t->cyc = 0;
            done = true;
        } else {
            emit_fallback(t, &in);
            done = true;
        }

        at = in.next;
        if (done) {
            break;
        }
        last = in;
        last_cycles = t->cyc - cyc_before;
        if (n == DSPJIT_BLOCK_MAX_INSNS - 1 || at == 0 ||
            (t->loop_active && la >= in.at && la < in.at + in.len)) {
            /* the block's end: the next word */
            emit_loop_check(t, &last, last_cycles);
            acc_spill_all(t, false);
            emit_chain_to(t, at, t->cyc);
            t->cyc = 0;
            break;
        }
    }
    if (t->cyc) {
        /* ran out of P: the next word */
        emit_loop_check(t, &last, last_cycles);
        acc_spill_all(t, false);
        emit_chain_to(t, at & (DSP_PRAM_SIZE - 1), t->cyc);
    }

    {
        size_t stubs = t->e.len;
        t->e.len = 0;
        emit_entry(jit, pc, last_start, &stubs);
        assert(t->e.len == body);
        t->e.len = stubs;
    }
    dspjit_block_fn fn = translate_end(jit);
    if (!fn && t->e.overflow && jit->cache_committed < jit->cache_len &&
        dspjit_commit_exec(jit, jit->cache_committed + DSPJIT_COMMIT_BYTES)) {
        goto retry;
    }
    return fn;
}

/* Interrupt pipelines require retirement after every instruction. These
 * translations share the arithmetic emitters but never chain or specialize
 * for LF: post-processing handles loops and interrupt redirection dynamically.
 * Native control emitters retire their selected PC through the same post
 * routine, then return to dispatch instead of chaining a warmed target. */
static dspjit_block_fn dspjit_translate_interrupt(DspJit *jit, int mode, uint32_t pc)
{
    Insn in;
    Tr *t = jit->tr;
    dspjit_block_fn fn;
    if (!decode_insn(jit->core, pc, &in)) return NULL;
    if (!in.d.control && !insn_native(&in)) return NULL;
retry:
    translate_begin(jit, mode);
    t->interrupt_retirement = true;
    if (in.d.control) {
        if (!emit_control(t, &in)) {
            qemu_thread_jit_execute();
            return NULL;
        }
        goto finish;
    }
    emit_native(t, &in);
    acc_spill_all(t, false);
    h_st32_imm(&t->e, REG_CORE, OFF(pc), in.at);
    h_st32_imm(&t->e, REG_CORE, OFF(cur_inst), in.inst);
    h_st32_imm(&t->e, REG_CORE, OFF(cur_inst_len), in.len);
    h_st16_imm(&t->e, REG_CORE, OFF(instr_cycle), t->cyc);
    h_mov_rr(&t->e, 1, H_ARG0, REG_CORE);
    h_call(&t->e, (const void *)dsp56k_post);
    emit_jump_to_epilogue(t);
finish:
    fn = translate_end(jit);
    if (!fn && t->e.overflow && jit->cache_committed < jit->cache_len &&
        dspjit_commit_exec(jit, jit->cache_committed + DSPJIT_COMMIT_BYTES)) {
        goto retry;
    }
    return fn;
}

/* a REP's repeats done so far (the count at the start less the count
 * left in REG_LC), less `less` of them, charged to the cycle counters
 * (not the budget: the loop does that as it goes); uses rax */
static void emit_rep_charge(Emitter *e, uint32_t cycles, int less)
{
    h_frame_ld32(e, T0, SLOT_REP_START);
    h_sub_rr(e, 0, T0, REG_LC);
    if (less) {
        h_sub_ri(e, 0, T0, less);
    }
    h_mul_rri(e, 0, T0, T0, cycles);
    h_add_mem32_r(e, REG_CORE, OFF(cycle_count), T0);
}

/* The instruction at pc as a REP repeats it: the DSP is in the REP
 * (loop_rep, LC counting the repeats left). The code repeats it until LC
 * reaches 0 (the interpreter's dsp_postexecute_update_pc: then the REP
 * ends, LC is LCSAVE's again and the PC moves on, through dsp56k_post as
 * for any instruction), the cycle budget is spent, or the DSP halts.
 * NULL for an instruction the translator has no native code for: the
 * interpreter repeats it. */
static dspjit_block_fn dspjit_translate_rep(DspJit *jit, int mode, uint32_t pc)
{
    dsp_core_t *core = jit->core;
    Tr *t = jit->tr;
    Emitter *e = &t->e;
    Insn in;
    uint32_t cycles;
    size_t top, j_end;
    dspjit_block_fn fn;

    if (pc >= DSP_PRAM_SIZE) {
        return NULL;
    }
    if (!decode_insn(core, pc, &in)) return NULL;
    if (in.d.control) {
        /* Every supported control emitter now distinguishes sequential
         * retirement from a selected PC. Post applies REP state once. */
        return dspjit_translate_interrupt(jit, mode, pc);
    }
    if (!insn_native(&in)) {
        return NULL;
    }

retry:
    translate_begin(jit, mode);
    t->rep_active = true;
    /* both accumulators in their registers for the whole loop, and LC;
     * its count at the start, for the cycles of the repeats done */
    acc_load(t, 0);
    acc_load(t, 1);
    h_ld32(e, REG_LC, REG_CORE, REGOFF(DSP_REG_LC));
    /* Memory REP retains a 24-bit setup value. The first body decrement
     * masks LC to 16 bits; normalize only this private cycle-count base. */
    h_sub_ri(e, 0, REG_LC, 1);
    h_and_ri(e, 0, REG_LC, 0xFFFF);
    h_add_ri(e, 0, REG_LC, 1);
    h_frame_st32(e, SLOT_REP_START, REG_LC);

    top = e->len;
    emit_native(t, &in);
    if (in.np == NP_NORM) {
        /* NORM's next iteration consumes the E/U/Z from this iteration. */
        emit_flags_flush(t);
    }
    cycles = t->cyc;
    t->rep_cycles = cycles;
    t->cyc = 0;
    if (in.np == NP_MOVEM_P_WRITE || in.np == NP_MOVEC_SR || in.np == NP_MOVEC_SPECIAL ||
        in.np == NP_MOVEM_P_SPECIAL || in.np == NP_MOVEP_SPECIAL ||
        in.np == NP_MOVEP_P || in.np == NP_STATUS_MODE || in.np == NP_BIT_CONTROL ||
        in.np == NP_MOVE_XY_LONG_SPECIAL) {
        /* P writes can replace REP's body; control writes can change its
         * count, mode or stack. Retire once and redispatch updated state. */
        if (in.np == NP_MOVEM_P_WRITE) {
            h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), REG_LC);
        }
        acc_spill_all(t, false);
        h_st32_imm(e, REG_CORE, OFF(pc), in.at);
        h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in.len);
        h_st16_imm(e, REG_CORE, OFF(instr_cycle), cycles);
        h_mov_rr(e, 1, H_ARG0, REG_CORE);
        h_call(e, (const void *)dsp56k_post);
        emit_jump_to_epilogue(t);
        goto finalize_rep;
    }
    if (t->wrote_memory) {
        /* halted: this repeat ends the interpreter's way, then out */
        size_t j;
        h_cmp_mem16_imm(e, REG_CORE, OFF(jit_stop_flags), 0);
        j = h_jcc(e, HC_NE);
        stub_set_insn(t, stub_new(t, STUB_REP_POST, j), &in, cycles, 0);
        t->wrote_memory = false;
    }
    /* one repeat fewer; another while the budget lasts */
    h_sub_ri(e, 0, REG_LC, 1);
    h_and_ri(e, 0, REG_LC, 0xFFFF);
    j_end = h_jcc(e, HC_EQ);
    h_sub_mem32_imm(e, REG_CORE, OFF(jit_cycles), cycles);
    h_jcc_to(e, HC_G, top);
    /* A real-time REP can renew its quantum in place. Publish partial
     * counters and LC just as the old return/reentry did, retaining A/B. */
    h_mov_ri(e, T0, (uintptr_t)t->run_until_halt);
    h_cmp_mem8_imm(e, T0, 0, 0);
    size_t normal_budget_exit = h_jcc(e, HC_EQ);
    emit_rep_charge(e, cycles, 0);
    h_frame_st32(e, SLOT_REP_START, REG_LC);
    h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), REG_LC);
    size_t refill_top = e->len;
    h_add_mem32_imm(e, REG_CORE, OFF(jit_cycles), 1000);
    h_jcc_to(e, HC_LE, refill_top);
    h_jmp_to(e, top);
    h_patch(e, normal_budget_exit, e->len);
    /* the budget spent: out, the REP still on (the other path below
     * starts from the same state) */
    {
        bool loaded[2], dirty[2];
        int lazy = t->lazy_acc;
        memcpy(loaded, t->loaded, sizeof(loaded));
        memcpy(dirty, t->dirty, sizeof(dirty));
        acc_spill_all(t, true);
        h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), REG_LC);
        emit_rep_charge(e, cycles, 0);
        emit_jump_to_epilogue(t);
        memcpy(t->loaded, loaded, sizeof(loaded));
        memcpy(t->dirty, dirty, sizeof(dirty));
        t->lazy_acc = lazy;
    }

    /* the last repeat: the REP ends; the PC, the loop, the interrupts and
     * this repeat's cycles through dsp56k_post, as for any instruction */
    h_patch(e, j_end, e->len);
    acc_spill_all(t, false);
    emit_rep_charge(e, cycles, 1);
    h_st32_imm(e, REG_CORE, OFF(loop_rep), 0);
    h_ld32(e, T0, REG_CORE, REGOFF(DSP_REG_LCSAVE));
    h_st32(e, REG_CORE, REGOFF(DSP_REG_LC), T0);
    h_st32_imm(e, REG_CORE, OFF(pc), in.at);
    h_st32_imm(e, REG_CORE, OFF(cur_inst_len), in.len);
    h_st16_imm(e, REG_CORE, OFF(instr_cycle), cycles);
    h_mov_rr(e, 1, H_ARG0, REG_CORE);
    h_call(e, (const void *)dsp56k_post);
    emit_jump_to_epilogue(t);

finalize_rep:
    fn = translate_end(jit);
    if (!fn && e->overflow && jit->cache_committed < jit->cache_len &&
        dspjit_commit_exec(jit, jit->cache_committed + DSPJIT_COMMIT_BYTES)) {
        goto retry;
    }
    return fn;
}
#endif

DspJit *dspjit_create(dsp_core_t *core)
{
    DspJit *jit;

    if (!DSPJIT_HOST) {
        return NULL;
    }
    jit = g_new0(DspJit, 1);
    jit->core = core;
    jit->cache_len = DSPJIT_CACHE_BYTES;
    jit->cache = dspjit_map_exec(jit->cache_len, &jit->cache_committed);
    if (!jit->cache) {
        g_free(jit);
        return NULL;
    }
#if DSPJIT_HOST
    jit->tr = g_new(Tr, 1);
    /* Eligibility can reject REP/interrupt code before translate_begin.
     * Dispatch must see a defined, non-overflowing emitter in that case. */
    emit_init(&jit->tr->e, NULL, 0);
    eun_fill(jit->eun);
    emit_trampolines(jit);
#endif
    return jit;
}

void dspjit_destroy(DspJit *jit)
{
    if (!jit) {
        return;
    }
    dspjit_unmap_exec(jit->cache, jit->cache_len);
    for (int mode = 0; mode < 4; mode++) {
        g_free(jit->modes[mode]);
    }
    g_free(jit->tr);
    g_free(jit);
}

/* Mode storage is allocated before any entry in its tables is published. */
static DspJitPublication *dspjit_published_entries(DspJit *jit, unsigned table)
{
    if (table < 8) return &jit->modes[table & 3]->published[table >> 2];
    if (table < 12) return &jit->modes[table - 8]->published[2];
    return &jit->modes[table - 12]->published[3];
}

void dspjit_flush(DspJit *jit)
{
#ifdef DSPJIT_TEST
    test_flush_calls++;
#endif
    jit->cache_used = jit->cache_base;
    /* Even an unsuccessful translation can consume arena space. Rewind it
     * above, but do not rewrite already-empty coverage and pointer tables. */
    if (!jit->dirty_tables) return;
#ifdef DSPJIT_TEST
    test_flush_resets++;
#endif
    uint64_t coverage = jit->coverage_words;
    if (coverage == UINT64_MAX) {
        memset(jit->covered, 0, sizeof(jit->covered));
#ifdef DSPJIT_TEST
        test_flush_coverage_words += ARRAY_SIZE(jit->covered);
#endif
    } else {
        while (coverage) {
            unsigned word = __builtin_ctzll(coverage);
            jit->covered[word] = 0;
#ifdef DSPJIT_TEST
            test_flush_coverage_words++;
#endif
            coverage &= coverage - 1;
        }
    }
    jit->coverage_words = 0;
    /* Only tables published since the previous flush need to be cleared.
     * Allocated but untouched tables are already empty. */
    unsigned dirty = jit->dirty_tables;
    while (dirty) {
        unsigned bit = __builtin_ctz(dirty);
        dspjit_block_fn *table = bit < 8 ? jit->blocks[bit] :
            bit < 12 ? jit->interrupt_blocks[bit - 8] : jit->rep_blocks[bit - 12];
        if (table) {
            DspJitPublication *published = dspjit_published_entries(jit, bit);
            uint64_t words = published->words;
            while (words) {
                unsigned word = __builtin_ctzll(words);
                uint64_t entries = published->entries[word];
#ifdef DSPJIT_TEST
                test_flush_bitmap_words++;
#endif
                if (entries == UINT64_MAX) {
                    /* Dense groups need no individual bit scans. Every
                     * pointer in this group has been published. */
                    memset(table + (word << 6), 0, 64 * sizeof(*table));
#ifdef DSPJIT_TEST
                    test_flush_pointer_bytes += 64 * sizeof(*table);
#endif
                } else {
                    while (entries) {
                        unsigned pc = (word << 6) + __builtin_ctzll(entries);
                        table[pc] = NULL;
#ifdef DSPJIT_TEST
                        test_flush_pointer_bytes += sizeof(*table);
#endif
                        entries &= entries - 1;
                    }
                }
                published->entries[word] = 0;
                words &= words - 1;
            }
            published->words = 0;
        }
        dirty &= dirty - 1;
    }
    jit->dirty_tables = 0;
}

void dspjit_invalidate(DspJit *jit, uint32_t address)
{
    uint32_t from = address >= DSPJIT_BLOCK_MAX_WORDS ? address - DSPJIT_BLOCK_MAX_WORDS + 1 : 0;

    if (address >= DSP_PRAM_SIZE ||
        !(jit->covered[address >> 6] & (UINT64_C(1) << (address & 63)))) {
        return;
    }
#ifdef DSPJIT_TEST
    test_invalidation_scans++;
#endif
    /* DMA can write P inside an X-peripheral callback while native code
     * is active. Its next post-write guard must leave the stale block. */
    jit->core->jit_code_changed = true;
    for (int m = 0; m < DSPJIT_MODES; m++) {
        if (!jit->blocks[m]) {
            continue;
        }
        /* the blocks that start before the word and reach it */
        for (uint32_t pc = from; pc <= address; pc++) {
            if (jit->blocks[m][pc] && jit->block_end[m][pc] > address) {
                jit->blocks[m][pc] = NULL;
            }
        }
    }
    for (int m = 0; m < 4; m++) {
        if (jit->interrupt_blocks[m]) {
            jit->interrupt_blocks[m][address] = NULL;
            if (address > 0) {
                jit->interrupt_blocks[m][address - 1] = NULL;
            }
        }
        if (!jit->rep_blocks[m]) {
            continue;
        }
        jit->rep_blocks[m][address] = NULL;
        if (address > 0) {
            jit->rep_blocks[m][address - 1] = NULL;
        }
    }
    /* No cached entry still covers this word. Repeated writes need no new
     * scan until translation publishes coverage for it again. The active
     * stale block is still stopped by jit_code_changed above. */
    jit->covered[address >> 6] &= ~(UINT64_C(1) << (address & 63));
}

/* a repeat of an instruction the translator has no code for */
static void rep_step(dsp_core_t *core)
{
    interpret_one(core);
    core->cycle_count += core->instr_cycle;
    core->jit_cycles -= core->instr_cycle;
}

static uint64_t dspjit_cover_span(uint64_t *covered, uint32_t start, uint32_t end)
{
    end = MIN(end, DSP_PRAM_SIZE);
    if (start >= end) return 0;
    uint32_t first = start >> 6, last = (end - 1) >> 6;
    uint64_t head = UINT64_MAX << (start & 63);
    uint64_t tail = UINT64_MAX >> (63 - ((end - 1) & 63));
    if (first == last) {
        covered[first] |= head & tail;
        return UINT64_C(1) << first;
    }
    covered[first] |= head;
    for (uint32_t word = first + 1; word < last; word++) covered[word] = UINT64_MAX;
    covered[last] |= tail;
    return (UINT64_MAX << first) & (UINT64_MAX >> (63 - last));
}

#ifdef DSPJIT_TEST
void dspjit_test_cover_span(uint64_t *covered, uint32_t start, uint32_t end)
{
    dspjit_cover_span(covered, start, end);
}
uint64_t dspjit_test_cover_span_mask(uint64_t *covered, uint32_t start, uint32_t end)
{
    return dspjit_cover_span(covered, start, end);
}
#endif

static void dspjit_cover_words(DspJit *jit, uint32_t start, uint32_t end, unsigned table)
{
    /* Every normal/interrupt/REP cache publication comes through here,
     * including rep_step entries that emit no native code in the arena. */
    jit->dirty_tables |= 1u << table;
    assert(start < DSP_PRAM_SIZE);
    DspJitPublication *published = dspjit_published_entries(jit, table);
    unsigned word = start >> 6;
    published->entries[word] |= UINT64_C(1) << (start & 63);
    published->words |= UINT64_C(1) << word;
    jit->coverage_words |= dspjit_cover_span(jit->covered, start, end);
}

void dspjit_run(DspJit *jit, int cycles)
{
    dsp_core_t *core = jit->core;

    core->jit_cycles = cycles;
    while ((core->jit_cycles > 0 || jit->run_until_halt) && !core->is_idle) {
        if (!dsp56k_power_resume(core)) {
            core->jit_cycles = 0;
            break;
        }
        while (core->jit_cycles <= 0) {
            core->jit_cycles += 1000;
        }
        uint32_t pc = core->pc & (DSP_PRAM_SIZE - 1);
        dspjit_block_fn fn;

        uint32_t sr = core->registers[DSP_REG_SR];
        int mode = ((sr >> DSP_SR_S0) & 3) |
                   (((sr >> DSP_SR_LF) & 1) << 2);
        dspjit_prepare_mode(jit, mode);
        if (jit->loop_split) {
            /* made again, it ends where the loop does: shorter each time */
            jit->loop_split = 0;
            jit->blocks[mode][pc] = NULL;
        }

        /* REP bodies defer interrupts until their final retirement. Setup
         * and ordinary pipeline stages retire a single native instruction. */
        if ((!core->loop_rep && (jit->deadline_step ||
                                core->interrupt_state == DSP_INTERRUPT_DISABLED ||
                                core->interrupt_counter != 0)) || core->pc_on_rep) {
            jit->deadline_step = false;
            fn = NULL;
#if DSPJIT_HOST
            /* A restored REP setup marker needs the same single-instruction
             * post pass: it must not decrement LC before entering the body. */
            if (!core->loop_rep || core->pc_on_rep) {
                fn = jit->interrupt_blocks[mode & 3][pc];
                if (!fn) {
                    fn = dspjit_translate_interrupt(jit, mode, pc);
                    if (!fn && jit->tr->e.overflow) {
                        dspjit_flush(jit);
                        fn = dspjit_translate_interrupt(jit, mode, pc);
                    }
                    if (fn) {
                        jit->interrupt_blocks[mode & 3][pc] = fn;
                        dspjit_cover_words(jit, pc, pc + 2, 8 + (mode & 3));
                    }
                }
            }
#endif
            if (fn) {
#ifdef DSPJIT_TEST
                test_entry_count++;
#endif
                core->jit_code_changed = false;
                jit->enter(core, fn);
            } else {
                interpret_one(core);
                core->cycle_count += core->instr_cycle;
                core->jit_cycles -= core->instr_cycle;
            }
            continue;
        }
        if (core->loop_rep) {
            /* in a REP: the instruction's repeating code */
            fn = jit->rep_blocks[mode & 3][pc];
            if (!fn) {
#if DSPJIT_HOST
                fn = dspjit_translate_rep(jit, mode, pc);
                if (!fn && jit->tr->e.overflow) {
                    dspjit_flush(jit);
                    fn = dspjit_translate_rep(jit, mode, pc);
                }
#endif
                if (!fn) {
                    fn = rep_step;
                }
                /* Include extension words and fallback REP decodes too.
                 * A changed instruction must reconsider native eligibility. */
                dspjit_cover_words(jit, pc, pc + 2, 12 + (mode & 3));
                jit->rep_blocks[mode & 3][pc] = fn;
            }
            if (fn == rep_step) {
                rep_step(core);
            } else {
#ifdef DSPJIT_TEST
                test_entry_count++;
#endif
                core->jit_code_changed = false;
                jit->enter(core, fn);
            }
            continue;
        }
        fn = jit->blocks[mode][pc];
        if (!fn) {
#if DSPJIT_HOST
            fn = dspjit_translate(jit, mode, pc);
            if (!fn) {
                dspjit_flush(jit);
                fn = dspjit_translate(jit, mode, pc);
            }
            jit->blocks[mode][pc] = fn;
            jit->block_end[mode][pc] = jit->tr->end;
            if (fn) {
                dspjit_cover_words(jit, pc, jit->tr->end, mode);
            }
#endif
            if (!fn) {
                /* a block too big for an empty cache cannot happen; the
                 * interpreter's step keeps the DSP going if it does */
                interpret_one(core);
                core->cycle_count += core->instr_cycle;
                core->jit_cycles -= core->instr_cycle;
                continue;
            }
        }
#ifdef DSPJIT_TEST
        test_entry_count++;
#endif
        core->jit_code_changed = false;
        jit->enter(core, fn);
    }
}

/* Same sequence of budgets as the caller's former run(1000) loop. The
 * refill flag belongs to the host JIT, not to serialized hardware state. */
void dspjit_run_until_halt(DspJit *jit, int cycles)
{
    assert(!jit->run_until_halt);
    jit->run_until_halt = true;
    dspjit_run(jit, cycles);
    jit->run_until_halt = false;
}
