/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reuse the full DSP machine/state oracle; no game code or BIOS is needed. */
int dspdiff_original_main(int argc, char **argv);
#define main dspdiff_original_main
#include "dspdiff.c"
#undef main
#include "hw/xbox/mcpx/apu/dsp/jit/dspjit.h"

static unsigned cases;

static void prepare(Machine *m, uint32_t op, uint32_t ext, unsigned seed,
                    unsigned mode, bool long_irq)
{
    DSPState *dsp = m->dsp;
    dsp_core_t *c = dsp->backend;
    dsp->ops->reset(dsp);
    dsp->interrupts = 0x82;
    rng_state = seed + 1;
    for (int r = DSP_REG_X0; r <= DSP_REG_B1; r++) {
        c->registers[r] = rng() & ((r == DSP_REG_A2 || r == DSP_REG_B2) ? 0xFF : 0xFFFFFF);
    }
    for (int r = 0; r < 8; r++) {
        c->registers[DSP_REG_R0 + r] = 0x20 + 8 * r + (seed & 7);
        c->registers[DSP_REG_N0 + r] = 1 + (seed & 3);
        c->registers[DSP_REG_M0 + r] = seed & 8 ? 0x3F : 0xFFFF;
    }
    for (int i = 0; i < 256; i++) {
        c->xram[i] = rng();
        c->yram[i] = rng();
    }
    c->registers[DSP_REG_SR] = (rng() & 0xFF) | (mode << DSP_SR_S0);
    if (seed & 0x10000) {
        static const uint64_t accum[] = {
            0, 1, 0xFFFFFFFFFFFFFF, 0x7FFFFFFFFFFFFF,
            0x80000000000000, 0x7FFFFFFFFFFFFE,
            0x80000000000001, 0xFFFFFF00000000
        };
        static const uint64_t source[] = {
            0, 1, 0xFFFFFFFFFFFF, 0x7FFFFFFFFFFF,
            0x800000000000, 0x7FFFFFFFFFFE,
            0x800000000001, 0xFFFFFF000000
        };
        uint64_t v = accum[(seed >> 1) & 7];
        uint64_t s = source[(seed >> 4) & 7];
        for (unsigned d = 0; d < 2; d++) {
            c->registers[DSP_REG_A0 + d] = v & 0xFFFFFF;
            c->registers[DSP_REG_A1 + d] = (v >> 24) & 0xFFFFFF;
            c->registers[DSP_REG_A2 + d] = v >> 48;
            c->registers[DSP_REG_X0 + 2 * d] = s & 0xFFFFFF;
            c->registers[DSP_REG_X1 + 2 * d] = s >> 24;
        }
        if ((op & 7) == 7 || (op & 0xFF) == 0x1D) {
            static const uint32_t data[] = {
                0, 1, 0xFFFFFF, 0x7FFFFF, 0x800000, 0x7FFFFE,
                0x800001, 0xFFFF00
            };
            unsigned other = ((op >> 3) & 1) ^ 1;
            uint64_t other_v = accum[(seed >> 4) & 7];
            c->registers[DSP_REG_A0 + other] = other_v & 0xFFFFFF;
            c->registers[DSP_REG_A1 + other] = (other_v >> 24) & 0xFFFFFF;
            c->registers[DSP_REG_A2 + other] = other_v >> 48;
            if ((op & 0xF7) == 0x27 || (op & 0xF7) == 0x37) {
                /* Exercise the 24-bit rotated word independently of the
                 * low word and extension, which must remain unchanged. */
                c->registers[DSP_REG_A1 + (other ^ 1)] = data[(seed >> 4) & 7];
            }
            for (unsigned r = DSP_REG_X0; r <= DSP_REG_Y1; r++) {
                c->registers[r] = data[(seed >> 4) & 7];
            }
        }
        c->registers[DSP_REG_SR] =
            (c->registers[DSP_REG_SR] & ~(1 << DSP_SR_C)) | (seed & 1);
    }
    c->registers[DSP_REG_SP] = 2;
    if (seed & 0x20000) {
        c->registers[DSP_REG_SR] = (seed & 0xFF) | (mode << DSP_SR_S0);
    }
    c->registers[DSP_REG_SSH] = 0x20;
    c->registers[DSP_REG_SSL] = 0;
    memset(c->stack, 0, sizeof(c->stack));
    c->stack[0][2] = 0x20;
    if ((seed & 15) == 0) {
        c->registers[DSP_REG_SR] |= 1 << DSP_SR_LF;
        c->registers[DSP_REG_LA] = ext - 1;
        c->registers[DSP_REG_LC] = 2;
    }
    c->is_idle = false;
    c->interrupt_state = long_irq ? DSP_INTERRUPT_LONG : DSP_INTERRUPT_NONE;
    c->interrupt_pipeline_count = long_irq ? 3 : 0;
    c->interrupt_counter = 0;
    c->pc = 0;
    c->cycle_count = 0;
    dsp->ops->write_memory(dsp, 'P', 0, op);
    dsp->ops->write_memory(dsp, 'P', 1, ext);
    dsp->ops->write_memory(dsp, 'P', 2, 0);
    if (seed & 0x8000000) {
        /* Reset uses an invalid-word sentinel in untouched P RAM. Supply
         * architectural 24-bit program data for memory-read operands. */
        for (unsigned i = 3; i < DSP_PRAM_SIZE; i++) {
            c->pram[i] = (i * 0x010307u) & 0xFFFFFF;
        }
    }
    if (seed & 0x2000000) {
        for (unsigned r = 0; r < 4; r++) c->registers[r] = rng() & 0xFFFFFF;
    }
    if (seed & 0x4000000) {
        for (unsigned r = DSP_REG_R0; r <= DSP_REG_N7; r++)
            c->registers[r] = 0xFF0000 | (rng() & 0xFFFF);
    }
    if (seed & 0x200000) {
        /* Keep every signed seven-bit offset inside X/Y RAM. */
        for (unsigned r = 0; r < 8; r++)
            c->registers[DSP_REG_R0 + r] = 0x80 + 8 * r + (seed & 7);
    }
    if (seed & 0x1000000) {
        c->registers[DSP_REG_SR] |= 1u << DSP_SR_SA;
    }
    if (seed & 0x20000000) {
        c->registers[DSP_REG_SR] &= ~(1u << DSP_SR_LF);
    }
    if (seed & 0x10000000) {
        c->registers[DSP_REG_SR] |= 1u << DSP_SR_LF;
        c->registers[DSP_REG_LA] = ext - 1;
        c->registers[DSP_REG_LC] = seed & 1 ? 1 : 2;
    }
    if (seed & 0x40000) {
        DspDecoded decoded;
        dsp56k_decode(c, 0, &decoded);
        c->registers[DSP_REG_SR] |= 1 << DSP_SR_LF;
        c->registers[DSP_REG_LA] = decoded.len - 1;
        c->registers[DSP_REG_LC] = seed & 1 ? 1 : 2;
    }
    if (seed & 0x200000) {
        /* A zero extension otherwise seeds LA with UINT32_MAX for inactive
         * loops; raw control stores require an architectural 24-bit word. */
        c->registers[DSP_REG_LA] &= 0xFFFFFF;
    }
    if (seed & 0x80000) {
        /* Exercise the architectural stack-error interrupt, not the
         * interpreter's optional host-debug assertion. */
        c->exception_debugging = false;
        c->registers[DSP_REG_SP] = 15;
        c->stack[0][15] = c->registers[DSP_REG_SSH];
    }
    if (seed & 0x40000000) {
        c->exception_debugging = false;
        c->registers[DSP_REG_SP] = 14;
        c->stack[0][14] = c->registers[DSP_REG_SSH];
    }
    if (seed & 0x100000) {
        /* Explicit loop-count edges; special registers retain the stack,
         * status and loop fixtures above so aliases observe real setup. */
        static const uint32_t values[] = {
            0, 1, 2, 0xFFFF, 0x10000, 0xFFFFFF, 0x7FFFFF, 0x800000
        };
        unsigned reg = (op >> 8) & 63;
        uint32_t value = values[(seed >> 8) & 7];
        if (reg == DSP_REG_A || reg == DSP_REG_B) {
            unsigned d = reg & 1;
            c->registers[DSP_REG_A0 + d] = 0x800001;
            c->registers[DSP_REG_A1 + d] = value;
            c->registers[DSP_REG_A2 + d] = (seed & 0x800) ? 1 :
                (value & 0x800000 ? 0xFF : 0);
        } else if (reg >= DSP_REG_X0 && reg <= DSP_REG_M7) {
            c->registers[reg] = value &
                ((reg == DSP_REG_A2 || reg == DSP_REG_B2) ? 0xFF : 0xFFFFFF);
        }
    }

    if (seed & 0x400000) {
        c->exception_debugging = false;
        for (unsigned n = 0; n < 16; n++) {
            c->stack[0][n] = n ? 0x1200 + n : 0;
            c->stack[1][n] = n ? 0x5600 + n : 0;
        }
        unsigned sp = c->registers[DSP_REG_SP] & 15;
        c->registers[DSP_REG_SSH] = c->stack[0][sp];
        c->registers[DSP_REG_SSL] = c->stack[1][sp];
    }

    if (seed & 0x80000000u) {
        /* A valid STOP/FREEZE action for DMA-control peripheral writes. */
        unsigned reg = (op >> 8) & 63;
        unsigned value = 2 + ((seed >> 8) & 1);
        DspDecoded decoded;
        dsp56k_decode(c, 0, &decoded);
        if (!strcmp(decoded.name, "movep [X or Y]:pp <-> P:ea")) {
            /* The controlled DMA source is the P-memory extension address. */
            m->dsp->ops->write_memory(m->dsp, 'P', ext, value);
        } else {
            c->registers[reg] = value;
            if (reg == DSP_REG_SSH) c->stack[0][c->registers[DSP_REG_SP] & 15] = value;
            if (reg == DSP_REG_SP) {
                c->registers[DSP_REG_SSH] = c->stack[0][value];
                c->registers[DSP_REG_SSL] = c->stack[1][value];
            }
        }
    }

}

static void check(Machine *a, Machine *b, uint32_t op, uint32_t ext,
                  unsigned seed, unsigned mode, bool long_irq)
{
    prepare(a, op, ext, seed, mode, long_irq);
    prepare(b, op, ext, seed, mode, long_irq);
    dsp_core_t *ca = a->dsp->backend;
    uint64_t reads_before = peripheral_read_count;
    uint64_t writes_before = peripheral_write_count;
    peripheral_write_hash = 0;
    a->dsp->ops->step(a->dsp);
    uint64_t reads_a = peripheral_read_count - reads_before;
    ca->cycle_count += ca->instr_cycle;
    uint64_t writes_a = peripheral_write_count - writes_before;
    uint64_t hash_a = peripheral_write_hash;
    dspjit_test_reset_fallback_count();
    reads_before = peripheral_read_count;
    writes_before = peripheral_write_count;
    peripheral_write_hash = 0;
    b->dsp->ops->run(b->dsp, 1);
    uint64_t reads_b = peripheral_read_count - reads_before;
    uint64_t writes_b = peripheral_write_count - writes_before;
    if (dspjit_test_fallback_count() || reads_a != reads_b ||
        writes_a != writes_b || hash_a != peripheral_write_hash || compare_machines(a, b)) {
        fprintf(stderr, "native DSP case %u: op=%06x ext=%x seed=%u mode=%u irq=%d fallbacks=%llu\n",
                cases, op, ext, seed, mode, long_irq,
                (unsigned long long)dspjit_test_fallback_count());
        fprintf(stderr, "peripheral reads: interpreter=%llu jit=%llu\n",
                (unsigned long long)reads_a, (unsigned long long)reads_b);
        fprintf(stderr, "peripheral writes: interpreter=%llu jit=%llu hashes=%llx/%llx\n",
                (unsigned long long)writes_a, (unsigned long long)writes_b,
                (unsigned long long)hash_a, (unsigned long long)peripheral_write_hash);
        exit(1);
    }
    cases++;
}

/* Reuse the same translated PC across LF changes without resetting or
 * flushing the JIT. LA deliberately matches even when LF is clear. */
/* A warmed native JSR/RTS loop should enter generated code once per run,
 * while matching the interpreter at every varying budget boundary. */
static void check_parallel_discard_and_self_moves(Machine *a, Machine *b)
{
    static const unsigned alus[] = {0, 0x10, 0x18, 0x13, 0x1B, 0x40, 0x80, 0x88};
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned src = 0; src < 32; src++) {
            for (unsigned dst = 0; dst < 32; dst++) {
                if (src != dst && src >= 4 && dst >= 4) continue;
                for (unsigned alu = 0; alu < ARRAY_SIZE(alus); alu++) {
                    uint32_t inst = 0x200000 | (src << 13) | (dst << 8) | alus[alu];
                    for (unsigned seed = 0; seed < 4; seed++) {
                        unsigned flags = seed | 0x10000 | 0x2000000;
                        if ((inst & 0xFFE000) != 0x204000) flags |= 0x4000000;
                        check(a, b, inst, 0, flags, mode, false);
                    }
                }
            }
        }
    }
}

static void check_register_bits(Machine *a, Machine *b)
{
    static const uint32_t encodings[] = {0x0AC040, 0x0AC060, 0x0BC040, 0x0BC060};
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_M7; reg++) {
            for (unsigned op = 0; op < ARRAY_SIZE(encodings); op++) {
                unsigned bits = op == 3 ? 16 : 32;
                if ((reg == DSP_REG_A || reg == DSP_REG_B) && bits > 24) bits = 24;
                for (unsigned bit = 0; bit < bits; bit++) {
                    for (unsigned seed = 0; seed < 8; seed++) {
                        unsigned flags = seed | 0x1000000 |
                            (seed & 1 ? 0x40000 : 0) | (seed & 2 ? 0x10000 : 0);
                        check(a, b, encodings[op] | (reg << 8) | bit,
                              0, flags, mode, false);
                    }
                }
            }
        }
    }
}

static void check_control_register_bits(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t encodings[] = {0x0AC040, 0x0AC060, 0x0BC040, 0x0BC060};
    static const unsigned regs[] = {
        DSP_REG_SR, DSP_REG_SP, DSP_REG_SSH, DSP_REG_SSL, DSP_REG_LA, DSP_REG_LC
    };
    /* Independent SSH oracle: even an unchanged RMW pushes once; BTST
     * only observes the old value and must neither push nor pop. */
    for (unsigned op = 0; op < ARRAY_SIZE(encodings); op++) {
        for (unsigned old = 0; old < 2; old++) {
            uint32_t value = old << 5;
            uint32_t result = op == 0 ? 0 : op == 1 ? 0x20 : op == 2 ? value ^ 0x20 : value;
            prepare(b, encodings[op] | (DSP_REG_SSH << 8) | 5, 0, 1, mode, false);
            dsp_core_t *c = b->dsp->backend;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (1u << DSP_SR_FV) | 0xAA;
            c->registers[DSP_REG_SP] = 2;
            c->registers[DSP_REG_SSH] = c->stack[0][2] = value;
            c->stack[0][3] = 0x1234;
            c->stack[1][3] = 0x5678;
            dspjit_test_reset_fallback_count();
            b->dsp->ops->run(b->dsp, 1);
            assert(!dspjit_test_fallback_count());
            assert(c->pc == 1 && c->cycle_count == 4);
            assert(c->registers[DSP_REG_SP] == (op == 3 ? 2 : 3));
            assert(c->registers[DSP_REG_SSH] == result);
            assert(c->stack[0][2] == value);
            assert(c->stack[0][3] == (op == 3 ? 0x1234 : result));
            assert(c->stack[1][3] == 0x5678);
            assert(c->registers[DSP_REG_SSL] == (op == 3 ? 0 : 0x5678));
            assert(c->registers[DSP_REG_SR] == ((mode << DSP_SR_S0) | (1u << DSP_SR_FV) | 0xAA | old));
            cases++;
        }
    }

    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned r = 0; r < ARRAY_SIZE(regs); r++) {
        for (unsigned op = 0; op < ARRAY_SIZE(encodings); op++) {
            for (unsigned bit = 0; bit < (op == 3 ? 16 : 32); bit++) {
                for (unsigned seed = 0; seed < 4; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        check(a, b, encodings[op] | (regs[r] << 8) | bit, 0,
                              0x400000 | 0x1000000 | contexts[ctx] | seed,
                              mode, seed & 1);
                    }
                }
            }
        }
    }
}

#define Y_OFFSET_CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "Y long-offset oracle failed at line %u\n", __LINE__); \
        exit(1); \
    } \
} while (0)
static void check_y_long_offset_moves(Machine *a, Machine *b, unsigned mode)
{
    /* Independent raw-store/stack oracle, including 24-bit address wrap.
     * Long offset SSH stores read the register directly and must not pop. */
    static const unsigned oracle_regs[] = {DSP_REG_SSH, DSP_REG_LA, DSP_REG_X0, DSP_REG_M0};
    for (unsigned r = 0; r < ARRAY_SIZE(oracle_regs); r++) {
        for (unsigned read = 0; read < 2; read++) {
            for (unsigned wrap = 0; wrap < 2; wrap++) {
                for (unsigned v = 0; v < 2; v++) {
                    unsigned reg = oracle_regs[r];
                    uint32_t value = v ? 0x800001 : 0x123456;
                    uint32_t ext = wrap ? 0x50 : 0xFFFFFF;
                    unsigned addr = wrap ? 0x40 : 0x7F;
                    uint32_t sr = (mode << DSP_SR_S0) | (1u << DSP_SR_FV) | 0xA4;
                    prepare(b, 0x0B7080 | (read << 6) | reg, ext, 1, mode, false);
                    dsp_core_t *c = b->dsp->backend;
                    c->registers[DSP_REG_SR] = sr;
                    c->registers[DSP_REG_R0] = wrap ? 0xFFFFF0 : 0x80;
                    c->registers[reg] = value;
                    c->stack[0][2] = c->registers[DSP_REG_SSH];
                    c->stack[0][3] = 0x1234;
                    c->stack[1][3] = 0x5678;
                    c->yram[addr] = value;
                    c->xram[addr] = value ^ 0x5A5A5A;
                    dspjit_test_reset_fallback_count();
                    b->dsp->ops->run(b->dsp, 1);
                    Y_OFFSET_CHECK(!dspjit_test_fallback_count());
                    Y_OFFSET_CHECK(c->pc == 2 && c->cycle_count == 2);
                    Y_OFFSET_CHECK(c->registers[DSP_REG_R0] == (wrap ? 0xFFFFF0 : 0x80));
                    Y_OFFSET_CHECK(c->registers[reg] == (read ? value & (reg == DSP_REG_X0 ? 0xffffff : 0xffff) : value));
                    Y_OFFSET_CHECK(c->registers[DSP_REG_SP] == (read && reg == DSP_REG_SSH ? 3 : 2));
                    Y_OFFSET_CHECK(c->stack[0][3] == (read && reg == DSP_REG_SSH ? value & 0xFFFF : 0x1234));
                    Y_OFFSET_CHECK(c->stack[1][3] == 0x5678);
                    Y_OFFSET_CHECK(c->yram[addr] == value && c->registers[DSP_REG_SR] == sr);
                    Y_OFFSET_CHECK(c->xram[addr] == (value ^ 0x5A5A5A));
                    cases++;
                }
            }
        }
    }
    static const uint32_t offsets[] = {0, 1, 0x20, 0x100, 0xFFFFFF, 0xFFFFE0};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    /* Check general operands and the existing raw control-register cases.
     * Bit-call EA matchers must not steal any long-offset MOVE encoding. */
    for (unsigned reg = DSP_REG_X0; reg < DSP_REG_MAX; reg++) {
        if (reg > DSP_REG_M7 && reg < DSP_REG_LCSAVE) continue;
        for (unsigned n = 0; n < 8; n++) {
            for (unsigned read = 0; read < 2; read++) {
                for (unsigned off = 0; off < ARRAY_SIZE(offsets); off++) {
                    for (unsigned seed = 0; seed < 4; seed++) {
                        for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                            check(a, b, 0x0B7080 | (n << 8) | (read << 6) | reg,
                                  offsets[off], 0x200000 | 0x400000 | 0x2000000 |
                                  0x1000000 | contexts[ctx] | seed, mode, seed & 1);
                        }
                    }
                }
            }
        }
    }
}

#undef Y_OFFSET_CHECK

static void check_offset_control_moves(Machine *a, Machine *b, unsigned mode)
{
    /* Independent raw-store/stack oracle, including 24-bit address wrap.
     * Long offset SSH stores read the register directly and must not pop. */
    static const unsigned oracle_regs[] = {DSP_REG_SSH, DSP_REG_LA};
    for (unsigned r = 0; r < ARRAY_SIZE(oracle_regs); r++) {
        for (unsigned read = 0; read < 2; read++) {
            for (unsigned wrap = 0; wrap < 2; wrap++) {
                for (unsigned v = 0; v < 2; v++) {
                    unsigned reg = oracle_regs[r];
                    uint32_t value = v ? 0x800001 : 0x123456;
                    uint32_t ext = wrap ? 0x50 : 0xFFFFFF;
                    unsigned addr = wrap ? 0x40 : 0x7F;
                    uint32_t sr = (mode << DSP_SR_S0) | (1u << DSP_SR_FV) | 0xA4;
                    prepare(b, 0x0A7080 | (read << 6) | reg, ext, 1, mode, false);
                    dsp_core_t *c = b->dsp->backend;
                    c->registers[DSP_REG_SR] = sr;
                    c->registers[DSP_REG_R0] = wrap ? 0xFFFFF0 : 0x80;
                    c->registers[reg] = value;
                    c->stack[0][2] = c->registers[DSP_REG_SSH];
                    c->stack[0][3] = 0x1234;
                    c->stack[1][3] = 0x5678;
                    c->xram[addr] = value;
                    dspjit_test_reset_fallback_count();
                    b->dsp->ops->run(b->dsp, 1);
                    assert(!dspjit_test_fallback_count());
                    assert(c->pc == 2 && c->cycle_count == 2);
                    assert(c->registers[DSP_REG_R0] == (wrap ? 0xFFFFF0 : 0x80));
                    assert(c->registers[reg] == (read ? value & 0xFFFF : value));
                    assert(c->registers[DSP_REG_SP] == (read && r == 0 ? 3 : 2));
                    assert(c->stack[0][3] == (read && r == 0 ? value & 0xFFFF : 0x1234));
                    assert(c->stack[1][3] == 0x5678);
                    assert(c->xram[addr] == value && c->registers[DSP_REG_SR] == sr);
                    cases++;
                }
            }
        }
    }
    static const uint32_t offsets[] = {0, 1, 0x20, 0x100, 0xFFFFFF, 0xFFFFE0};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    /* Lower register fields overlap earlier bit-branch encodings. These
     * upper fields actually decode as the long-offset MOVE instruction. */
    for (unsigned reg = DSP_REG_LCSAVE; reg < DSP_REG_MAX; reg++) {
        for (unsigned n = 0; n < 8; n++) {
            for (unsigned read = 0; read < 2; read++) {
                for (unsigned off = 0; off < ARRAY_SIZE(offsets); off++) {
                    for (unsigned seed = 0; seed < 4; seed++) {
                        for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                            check(a, b, 0x0A7080 | (n << 8) | (read << 6) | reg,
                                  offsets[off], 0x200000 | 0x400000 | 0x2000000 |
                                  0x1000000 | contexts[ctx] | seed, mode, seed & 1);
                        }
                    }
                }
            }
        }
    }
    for (unsigned reg = 0; reg < DSP_REG_X0; reg++) {
        for (unsigned n = 0; n < 8; n++) {
            for (unsigned read = 0; read < 2; read++) {
                for (unsigned space = 0; space < 2; space++) {
                    for (unsigned off = 0; off < 128; off++) {
                        for (unsigned seed = 0; seed < 2; seed++) {
                            uint32_t inst = 0x020080 | ((off >> 1) << 11) |
                                ((off & 1) << 6) | (n << 8) | (read << 4) |
                                (space << 5) | reg;
                            check(a, b, inst, 0, 0x200000 | 0x2000000 |
                                  0x1000000 | seed, mode, false);
                        }
                    }
                }
            }
        }
    }
}

static void check_immediate_shift_boundaries(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t values[] = {
        0, 1, 2, 0xFFFFFF, 0x1000000, 0xFFFFFFFFFFFFFF,
        0x7FFFFFFFFFFFFF, 0x80000000000000, 0x80000000000001,
        0x00800000800000, 0x007FFFFF123456, 0xFF000000FFFFFF
    };
    static const uint32_t profiles[] = {0, 0xFFFF, 0x100FF, 0x2080};
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    Machine *machines[] = {a, b};
    for (unsigned right = 0; right < 2; right++) {
        for (unsigned shift = 0; shift < 64; shift++) {
            for (unsigned src = 0; src < 2; src++) {
                for (unsigned dst = 0; dst < 2; dst++) {
                    uint32_t op = (right ? 0x0C1C00 : 0x0C1D00) |
                        (src << 7) | (shift << 1) | dst;
                    for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                        uint64_t value = values[v];
                        uint64_t result = value;
                        unsigned carry = 0, overflow = 0;
                        /* Independent bit-at-a-time oracle: overflow remembers
                         * every sign transition, not just the final sign. */
                        for (unsigned bit = 0; bit < shift; bit++) {
                            if (right) {
                                carry = result & 1;
                                result = (result >> 1) | (result & UINT64_C(0x80000000000000));
                            } else {
                                uint64_t next = (result << 1) & mask;
                                carry = result >> 55;
                                overflow |= ((result ^ next) >> 55) != 0;
                                result = next;
                            }
                        }
                        for (unsigned f = 0; f < ARRAY_SIZE(profiles); f++) {
                            uint32_t sr = (profiles[f] & ~((3u << DSP_SR_S0) | (1u << DSP_SR_LF))) |
                                (mode << DSP_SR_S0);
                            uint32_t expected = (sr & 0x1FFFF & ~0x3F) | carry |
                                (overflow << DSP_SR_V) | (overflow << DSP_SR_L);
                            if (mode != 3) {
                                unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                                uint64_t upper = result >> bit;
                                unsigned pair = (result >> (bit - 1)) & 3;
                                expected |= ((upper != 0 && upper != (mask >> bit)) << DSP_SR_E) |
                                    ((pair == 0 || pair == 3) << DSP_SR_U) |
                                    ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                            }
                            dspjit_test_reset_fallback_count();
                            for (unsigned engine = 0; engine < 2; engine++) {
                                Machine *m = machines[engine];
                                prepare(m, op, 0, 1, mode, false);
                                dsp_core_t *c = m->dsp->backend;
                                c->registers[DSP_REG_SR] = sr;
                                c->registers[DSP_REG_A0 + src] = value & 0xFFFFFF;
                                c->registers[DSP_REG_A1 + src] = (value >> 24) & 0xFFFFFF;
                                c->registers[DSP_REG_A2 + src] = value >> 48;
                                if (engine == 0) {
                                    m->dsp->ops->step(m->dsp);
                                    c->cycle_count += c->instr_cycle;
                                } else {
                                    m->dsp->ops->run(m->dsp, 1);
                                }
                                uint64_t got = c->registers[DSP_REG_A0 + dst] |
                                    ((uint64_t)c->registers[DSP_REG_A1 + dst] << 24) |
                                    ((uint64_t)c->registers[DSP_REG_A2 + dst] << 48);
                                if (got != result || c->registers[DSP_REG_SR] != expected) {
                                    fprintf(stderr, "immediate shift oracle: engine=%u op=%06x value=%llx result=%llx/%llx SR=%x/%x\n",
                                            engine, op, (unsigned long long)value,
                                            (unsigned long long)got, (unsigned long long)result,
                                            c->registers[DSP_REG_SR], expected);
                                    exit(1);
                                }
                            }
                            assert(!dspjit_test_fallback_count());
                            assert(compare_machines(a, b) == 0);
                            cases++;
                        }
                    }
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned right = 0; right < 2; right++) {
        static const unsigned endpoints[] = {0, 56, 57, 58, 59, 60, 61, 62, 63};
        for (unsigned index = 0; index < ARRAY_SIZE(endpoints); index++) {
            unsigned shift = endpoints[index];
            for (unsigned src = 0; src < 2; src++) {
                for (unsigned dst = 0; dst < 2; dst++) {
                    for (unsigned seed = 0; seed < 4; seed++) {
                        for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                            for (unsigned irq = 0; irq < 2; irq++) {
                                check(a, b, (right ? 0x0C1C00 : 0x0C1D00) |
                                      (src << 7) | (shift << 1) | dst, 0,
                                      seed | 0x10000 | 0x1000000 | 0x400000 | contexts[ctx], mode, irq);
                            }
                        }
                    }
                }
            }
        }
    }
}

static void check_unsigned_extract(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    static const uint64_t values[] = {0, UINT64_C(0xffffffffffffff), UINT64_C(1) << 55,
        UINT64_C(1) << 47, UINT64_C(1) << 24, 1, UINT64_C(0xabcdef01234567), UINT64_C(0x55555555555555)};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned form = 0; form < 7; form++) {
            for (unsigned width = 0; width < 64; width++) {
                for (unsigned offset = 0; offset < 64; offset++) {
                    unsigned src = (width >> 1) & 1, dst = (offset >> 1) & 1;
                    uint32_t control = short_words ? (width << 16) | (offset << 8) | 0xc0c0ff :
                        (width << 12) | offset | 0xc00fc0;
                    uint32_t op = (form ? 0x0c1a80 | ((form + 1) << 1) : 0x0c1880) | (src << 4) | dst;
                    uint64_t value = values[(width + offset + form) & 7];
                    if (form && controls[form - 1] == DSP_REG_A1 + src)
                        value = (value & ~UINT64_C(0x000000ffffff000000)) | ((uint64_t)control << 24);
                    /* Independent bit routing: enumerate logical field bits
                     * and map each to physical accumulator bits, without a
                     * packed-word shift/mask implementation. */
                    uint64_t result = 0;
                    unsigned active = short_words ? 40 : 56;
                    for (unsigned bit = 0; bit < width; bit++) {
                        unsigned source_bit = offset + bit;
                        if (source_bit >= active) continue;
                        unsigned from = short_words ? source_bit + (source_bit < 16 ? 8 : 16) : source_bit;
                        unsigned to = short_words ? bit + (bit < 16 ? 8 : 16) : bit;
                        if ((value >> from) & 1) result |= UINT64_C(1) << to;
                    }
                    uint32_t sr = ((width + offset + form) & 1 ? 0x3100ff : 0x80) |
                                  (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
                    uint32_t status = sr & ~0x3fu;
                    if (mode != 3) {
                        unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                        uint64_t upper = result >> bit;
                        unsigned pair = (result >> (bit - 1)) & 3;
                        status |= ((upper != 0 && upper != (UINT64_C(0xffffffffffffff) >> bit)) << DSP_SR_E) |
                                  ((pair == 0 || pair == 3) << DSP_SR_U) |
                                  ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                    }
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        prepare(m, op, control, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->registers[DSP_REG_SR] = sr;
                        c->registers[DSP_REG_A0 + src] = value & 0xffffff;
                        c->registers[DSP_REG_A1 + src] = (value >> 24) & 0xffffff;
                        c->registers[DSP_REG_A2 + src] = value >> 48;
                        if (form) c->registers[controls[form - 1]] = control;
                        uint32_t expected[DSP_REG_MAX];
                        memcpy(expected, c->registers, sizeof(expected));
                        expected[DSP_REG_A0 + dst] = result & 0xffffff;
                        expected[DSP_REG_A1 + dst] = (result >> 24) & 0xffffff;
                        expected[DSP_REG_A2 + dst] = result >> 48;
                        expected[DSP_REG_SR] = status;
                        if (!engine) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        if (c->pc != (form ? 1 : 2) || c->cycle_count != 2 ||
                            memcmp(c->registers, expected, sizeof(expected))) {
                            fprintf(stderr, "EXTRACTU engine=%u SA=%u form=%u width=%u offset=%u src=%u dst=%u SR=%x/%x\n",
                                    engine, short_words, form, width, offset, src, dst,
                                    c->registers[DSP_REG_SR], status);
                            exit(1);
                        }
                    }
                    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                    cases++;
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned form = 0; form < 7; form++) {
        for (unsigned src = 0; src < 2; src++) {
            for (unsigned dst = 0; dst < 2; dst++) {
                uint32_t op = (form ? 0x0c1a80 | ((form + 1) << 1) : 0x0c1880) | (src << 4) | dst;
                for (unsigned seed = 0; seed < 8; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned irq = 0; irq < 2; irq++)
                            check(a, b, op, 0x018018, seed | 0x10000 | 0x1000000 | contexts[ctx], mode, irq);
                    }
                }
            }
        }
    }
}

static uint32_t qq_callback_value, qq_read_address, qq_write_address, qq_written_value;
static unsigned qq_reads, qq_writes;

static uint32_t qq_test_read(dsp_core_t *core, uint32_t address)
{
    (void)core;
    qq_reads++;
    qq_read_address = address;
    return qq_callback_value;
}

static void qq_test_write(dsp_core_t *core, uint32_t address, uint32_t value)
{
    (void)core;
    qq_writes++;
    qq_write_address = address;
    qq_written_value = qq_callback_value = value;
}

static void check_qq_program_moves(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    for (unsigned ea = 0; ea < 64; ea++) {
        unsigned am = ea >> 3, n = ea & 7;
        if (am == 6 && n != 0) continue;
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned out = 0; out < 2; out++) {
                uint32_t op = 0x008000 | (out << 14) | (ea << 8) | port;
                for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                    for (unsigned profile = 0; profile < 2; profile++) {
                        uint32_t address = am == 5 ? 0x43 : 0x40;
                        uint32_t next_r = am == 0 ? 0x3d : am == 1 ? 0x43 : am == 2 ? 0x3f : am == 3 ? 0x41 : 0x40;
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, 0x40, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (profile ? 0x3100bf : 0);
                            c->registers[DSP_REG_R0 + n] = am == 7 ? 0x41 : 0x40;
                            c->registers[DSP_REG_N0 + n] = 3;
                            c->registers[DSP_REG_M0 + n] = 0xffff;
                            uint32_t expected[DSP_REG_MAX], stack[2][16];
                            memcpy(expected, c->registers, sizeof(expected));
                            memcpy(stack, c->stack, sizeof(stack));
                            expected[DSP_REG_R0 + n] = next_r;
                            m->dsp->ops->write_memory(m->dsp, 'P', address, out ? values[v] : values[v] ^ 0xffffff);
                            uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                            void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                            c->read_peripheral = qq_test_read; c->write_peripheral = qq_test_write;
                            qq_callback_value = values[v]; qq_reads = qq_writes = 0;
                            qq_read_address = qq_write_address = 0; qq_written_value = UINT32_MAX;
                            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                            else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
                            c->read_peripheral = saved_read; c->write_peripheral = saved_write;
                            if (c->pc != (am == 6 ? 2 : 1) || c->cycle_count != (am >= 5 ? 8 : 6) ||
                                memcmp(expected, c->registers, sizeof(expected)) || memcmp(stack, c->stack, sizeof(stack)) ||
                                m->dsp->ops->read_memory(m->dsp, 'P', address) != values[v] ||
                                qq_reads != !out || qq_writes != out ||
                                (out ? qq_write_address != 0xffff80 + port || qq_written_value != values[v] : qq_read_address != 0xffff80 + port)) {
                                fprintf(stderr, "X:qq P MOVEP engine=%u ea=%u port=%u out=%u v=%u PC=%x R=%x/%x cycles=%u\n",
                                        engine, ea, port, out, v, c->pc, c->registers[DSP_REG_R0 + n], next_r, (unsigned)c->cycle_count);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) { fprintf(stderr, "P MOVEP fallback/state mismatch cases=%u fallback=%u\n", cases, (unsigned)dspjit_test_fallback_count()); exit(1); }
                        cases++;
                    }
                }
            }
        }
    }
    /* Each run below is a separate single-instruction observation: discard
     * caller budget debt while preserving translated blocks between runs. */
    static const unsigned ports[] = {0, 31, 32, 63};
    for (unsigned absolute = 0; absolute < 2; absolute++) {
        for (unsigned self = 0; self < 2; self++) {
            for (unsigned p = 0; p < ARRAY_SIZE(ports); p++) {
                uint32_t target = self ? 0 : 0x40;
                uint32_t op = 0x008000 | ((absolute ? 48 : 32) << 8) | ports[p];
                Machine *machines[] = {a, b};
                dspjit_test_reset_fallback_count();
                for (unsigned engine = 0; engine < 2; engine++) {
                    Machine *m = machines[engine];
                    prepare(m, op, target, 1, mode, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->registers[DSP_REG_R0] = target;
                    if (!self) {
                        m->dsp->ops->write_memory(m->dsp, 'P', target, 0x200013);
                        c->pc = target;
                        if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                        else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
                    }
                    c->pc = 0; c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
                    c->registers[DSP_REG_A0] = 0x123456; c->registers[DSP_REG_A1] = 0x234567; c->registers[DSP_REG_A2] = 0;
                    c->registers[DSP_REG_B0] = 0x345678; c->registers[DSP_REG_B1] = 0x456789; c->registers[DSP_REG_B2] = 0;
                    uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                    void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                    c->read_peripheral = qq_test_read; c->write_peripheral = qq_test_write;
                    qq_callback_value = 0x20001b; qq_reads = qq_writes = 0; qq_read_address = 0;
                    if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                    else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
                    if (c->pc != (absolute ? 2 : 1)) { fprintf(stderr, "P MOVEP cache first PC=%x engine=%u absolute=%u self=%u\n", c->pc, engine, absolute, self); exit(1); }
                    c->pc = target;
                    if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                    else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
                    c->read_peripheral = saved_read; c->write_peripheral = saved_write;
                    /* Each register-only CLR costs one clock. The warm-up
                     * CLR runs only when MOVEP targets another address. */
                    if (c->pc != target + 1 || c->cycle_count != (self ? 0 : 1) + (absolute ? 8 : 6) + 1 ||
                        c->registers[DSP_REG_A0] != 0x123456 || c->registers[DSP_REG_A1] != 0x234567 || c->registers[DSP_REG_A2] ||
                        c->registers[DSP_REG_B0] || c->registers[DSP_REG_B1] || c->registers[DSP_REG_B2] ||
                        c->pram[target] != 0x20001b || qq_reads != 1 || qq_writes || qq_read_address != 0xffff80 + ports[p]) {
                        fprintf(stderr, "X:qq P cache engine=%u absolute=%u self=%u port=%u PC=%x reads=%u\n",
                                engine, absolute, self, ports[p], c->pc, qq_reads);
                        exit(1);
                    }
                }
                if (dspjit_test_fallback_count() || compare_machines(a, b)) { fprintf(stderr, "P MOVEP fallback/state mismatch cases=%u fallback=%u\n", cases, (unsigned)dspjit_test_fallback_count()); exit(1); }
                cases++;
            }
        }
    }
    static const unsigned context_ports[] = {0, 1, 31, 32, 0x33, 63};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned ea = 0; ea < 64; ea++) {
        if ((ea >> 3) == 6 && (ea & 7) != 0) continue;
        for (unsigned p = 0; p < ARRAY_SIZE(context_ports); p++) {
            for (unsigned out = 0; out < 2; out++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++)
                        check(a, b, 0x008000 | (out << 14) | (ea << 8) | context_ports[p], 0x40,
                              0x400000 | 0x10000 | 0x1000000 | contexts[ctx] | seed, mode, seed != 0);
                }
            }
        }
    }
}

static void check_qq_register_moves(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    static const uint32_t status_inputs[] = {0, 0xff, 0x1234, 0x3100bf};
    static const int64_t accum[] = {-(INT64_C(1) << 55), -(INT64_C(1) << 47), -1, 0,
                                  1, INT64_C(1) << 46, (INT64_C(1) << 47) - 1, (INT64_C(1) << 55) - 1};
    for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_LC; reg++) {
        if (reg > DSP_REG_M7 && reg < DSP_REG_SR) continue;
        bool full_acc = reg == DSP_REG_A || reg == DSP_REG_B;
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned out = 0; out < 2; out++) {
                uint32_t op = 0x044080 | (out << 15) | (reg << 8) | (port & 31) | ((port & 32) << 1);
                for (unsigned v = 0; v < (full_acc && out ? ARRAY_SIZE(accum) : ARRAY_SIZE(values)); v++) {
                    for (unsigned profile = 0; profile < 2; profile++) {
                        uint32_t input = reg == DSP_REG_SR ? status_inputs[v] : reg == DSP_REG_SP ? (v & 1 ? 14 : 2) : values[v & 3];
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, 0x30, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->exception_debugging = false;
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (profile ? 0x3100bf : 0);
                            unsigned sp = reg == DSP_REG_SP && out && (v & 1) ? 14 : 2;
                            c->registers[DSP_REG_SP] = sp;
                            for (unsigned slot = 0; slot < 16; slot++) {
                                c->stack[0][slot] = slot ? 0x1100 + slot : 0;
                                c->stack[1][slot] = slot ? 0x2200 + slot : 0;
                            }
                            c->registers[DSP_REG_SSH] = c->stack[0][sp];
                            c->registers[DSP_REG_SSL] = c->stack[1][sp];
                            uint32_t written = 0, extra_flags = 0;
                            if (out && full_acc) {
                                int64_t raw = accum[v]; unsigned d = reg & 1;
                                c->registers[DSP_REG_A0 + d] = (uint64_t)raw & 0xffffff;
                                c->registers[DSP_REG_A1 + d] = ((uint64_t)raw >> 24) & 0xffffff;
                                c->registers[DSP_REG_A2 + d] = ((uint64_t)raw >> 48) & 255;
                                int64_t scaled = mode == 1 ? raw >> 25 : mode == 2 ? raw >> 23 : raw >> 24;
                                if (scaled > 0x7fffff) { written = 0x7fffff; extra_flags = 1u << DSP_SR_L; }
                                else if (scaled < -0x800000) { written = 0x800000; extra_flags = 1u << DSP_SR_L; }
                                else written = scaled & 0xffffff;
                            } else if (out) {
                                if (reg != DSP_REG_SR && reg != DSP_REG_SP) {
                                    uint32_t mask = reg == DSP_REG_A2 || reg == DSP_REG_B2 || reg == DSP_REG_OMR ? 255 :
                                                    reg >= DSP_REG_R0 ? 0xffff : 0xffffff;
                                    c->registers[reg] = values[v] & mask;
                                }
                                if (reg == DSP_REG_SSH) c->stack[0][sp] = c->registers[reg];
                                if (reg == DSP_REG_SSL) c->stack[1][sp] = c->registers[reg];
                                written = c->registers[reg];
                            }
                            uint32_t expected[DSP_REG_MAX], stack[2][16];
                            memcpy(expected, c->registers, sizeof(expected));
                            memcpy(stack, c->stack, sizeof(stack));
                            expected[DSP_REG_SR] |= extra_flags;
                            if (out && reg == DSP_REG_SSH) {
                                expected[DSP_REG_SP] = sp - 1;
                                expected[DSP_REG_SSH] = stack[0][sp - 1];
                                expected[DSP_REG_SSL] = stack[1][sp - 1];
                            } else if (!out) {
                                if (full_acc) {
                                    unsigned d = reg & 1;
                                    expected[DSP_REG_A0 + d] = 0;
                                    expected[DSP_REG_A1 + d] = input;
                                    expected[DSP_REG_A2 + d] = input & 0x800000 ? 255 : 0;
                                } else if (reg == DSP_REG_SR) expected[reg] = input & 0x1af7f;
                                else if (reg == DSP_REG_OMR) expected[reg] = input & 0xc7;
                                else if (reg == DSP_REG_SP) {
                                    expected[reg] = input;
                                    expected[DSP_REG_SSH] = stack[0][input];
                                    expected[DSP_REG_SSL] = stack[1][input];
                                } else if (reg == DSP_REG_SSH) {
                                    expected[DSP_REG_SP] = sp + 1;
                                    expected[reg] = stack[0][sp + 1] = input & 0xffff;
                                    expected[DSP_REG_SSL] = stack[1][sp + 1];
                                } else if (reg == DSP_REG_SSL) expected[reg] = stack[1][sp] = input & 0x1ffff;
                                else expected[reg] = input & ((reg == DSP_REG_A2 || reg == DSP_REG_B2 || reg == DSP_REG_OMR) ? 255 :
                                                              reg >= DSP_REG_R0 ? 0xffff : 0xffffff);
                            }
                            uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                            void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                            c->read_peripheral = qq_test_read; c->write_peripheral = qq_test_write;
                            qq_callback_value = input; qq_reads = qq_writes = 0;
                            qq_read_address = qq_write_address = 0; qq_written_value = UINT32_MAX;
                            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                            else m->dsp->ops->run(m->dsp, 1);
                            c->read_peripheral = saved_read; c->write_peripheral = saved_write;
                            if (c->pc != 1 || c->cycle_count != 4 || memcmp(expected, c->registers, sizeof(expected)) ||
                                memcmp(stack, c->stack, sizeof(stack)) || qq_reads != !out || qq_writes != out ||
                                (out ? qq_write_address != 0xffff80 + port || qq_written_value != written : qq_read_address != 0xffff80 + port)) {
                                fprintf(stderr, "X:qq MOVEP engine=%u reg=%u port=%u out=%u v=%u profile=%u PC=%x SP=%x SR=%x/%x regval=%x/%x\n",
                                        engine, reg, port, out, v, profile, c->pc, c->registers[DSP_REG_SP], c->registers[DSP_REG_SR], expected[DSP_REG_SR], c->registers[reg], expected[reg]);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
            }
        }
    }
    static const unsigned ports[] = {0, 1, 31, 32, 0x33, 63};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_LC; reg++) {
        if (reg > DSP_REG_M7 && reg < DSP_REG_SR) continue;
        for (unsigned p = 0; p < ARRAY_SIZE(ports); p++) {
            for (unsigned out = 0; out < 2; out++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++)
                        check(a, b, 0x044080 | (out << 15) | (reg << 8) | (ports[p] & 31) | ((ports[p] & 32) << 1),
                              0x30, 0x400000 | 0x10000 | 0x1000000 | contexts[ctx] | seed, mode, seed != 0);
                }
            }
        }
    }
}

static void check_memory_bitbranches(Machine *a, Machine *b, unsigned mode, unsigned form)
{
    bool short_memory = form != 0;
    unsigned space = form == 2;
    uint32_t opcode = short_memory ? 0x0c8080 | (space << 6) : 0x048000;
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7fe};
    static const uint32_t displacements[] = {0, 1, 2, 0x20, 0x7fffff, 0x800000, 0xffffe0, 0xffffff};
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    static const uint32_t profiles[] = {0, 0x3100ff};
    for (unsigned set = 0; set < 2; set++) {
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned bit = 0; bit < 24; bit++) {
                uint32_t op = opcode | (set << 5) | (port << 8) | bit;
                for (unsigned value = 0; value < ARRAY_SIZE(values); value++) {
                    uint32_t pc = pcs[(port + bit) & 3];
                    uint32_t displacement = displacements[(port + bit + value) & 7];
                    bool taken = ((values[value] >> bit) & 1) == set;
                    uint32_t target = taken ? (pc + displacement) & 0xffffff : pc + 2;
                    for (unsigned profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, displacement, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->registers[DSP_REG_SR] = profiles[profile] | (mode << DSP_SR_S0);
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, displacement);
                            uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                            void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                            c->read_peripheral = qq_test_read;
                            c->write_peripheral = qq_test_write;
                            qq_callback_value = values[value];
                            if (short_memory) {
                                m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', port, values[value]);
                                m->dsp->ops->write_memory(m->dsp, space ? 'X' : 'Y', port, values[value] ^ 0xffffff);
                            }
                            qq_reads = qq_writes = 0;
                            qq_read_address = 0;
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            c->read_peripheral = saved_read;
                            c->write_peripheral = saved_write;
                            if (c->pc != target || c->cycle_count != 6 || memcmp(c->registers, expected, sizeof(expected)) ||
                                qq_reads != !short_memory || qq_writes || qq_read_address != (short_memory ? 0 : 0xffff80 + port) ||
                                (short_memory && m->dsp->ops->read_memory(m->dsp, space ? 'Y' : 'X', port) != values[value])) {
                                fprintf(stderr, "X:qq branch engine=%u set=%u port=%u bit=%u pc=%x displacement=%x target=%x/%x reads=%u writes=%u\n",
                                        engine, set, port, bit, pc, displacement, c->pc, target, qq_reads, qq_writes);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
            }
        }
        static const unsigned ports[] = {0, 0x33, 63};
        static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit = 0; bit < 24; bit++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++)
                        check(a, b, opcode | (set << 5) | (ports[port] << 8) | bit, 0x30,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                }
            }
        }
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit_index = 0; bit_index < 2; bit_index++) {
                unsigned bit = bit_index ? 23 : 0;
                for (unsigned path = 0; path < 2; path++) {
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        uint32_t op = opcode | (set << 5) | (ports[port] << 8) | bit;
                        prepare(m, op, 0x10, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->pc = 0x20;
                        c->registers[DSP_REG_SR] = 0xff | (mode << DSP_SR_S0) | (1u << DSP_SR_LF);
                        c->registers[DSP_REG_LA] = path ? 0x21 : 0x2f;
                        c->registers[DSP_REG_LC] = 2;
                        c->registers[DSP_REG_SSH] = c->stack[0][2] = 0x40;
                        uint32_t expected[DSP_REG_MAX];
                        memcpy(expected, c->registers, sizeof(expected));
                        expected[DSP_REG_LC] = 1;
                        m->dsp->ops->write_memory(m->dsp, 'P', 0x20, op);
                        m->dsp->ops->write_memory(m->dsp, 'P', 0x21, 0x10);
                        uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                        void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                        c->read_peripheral = qq_test_read;
                        c->write_peripheral = qq_test_write;
                        qq_callback_value = ((path == 0) == (set != 0)) ? 1u << bit : 0;
                        if (short_memory) {
                            m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', ports[port], qq_callback_value);
                            m->dsp->ops->write_memory(m->dsp, space ? 'X' : 'Y', ports[port], qq_callback_value ^ 0xffffff);
                        }
                        qq_reads = qq_writes = 0;
                        qq_read_address = 0;
                        if (!engine) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        c->read_peripheral = saved_read;
                        c->write_peripheral = saved_write;
                        if (c->pc != 0x40 || c->cycle_count != 6 || memcmp(c->registers, expected, sizeof(expected)) ||
                            qq_reads != !short_memory || qq_writes || qq_read_address != (short_memory ? 0 : 0xffff80 + ports[port]) ||
                            (short_memory && m->dsp->ops->read_memory(m->dsp, space ? 'Y' : 'X', ports[port]) != qq_callback_value)) {
                            fprintf(stderr, "X:qq DO branch engine=%u set=%u path=%u bit=%u reads=%u PC=%x LC=%x\n",
                                    engine, set, path, bit, qq_reads, c->pc, c->registers[DSP_REG_LC]);
                            exit(1);
                        }
                    }
                    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                    cases++;
                }
            }
        }
    }
}

static void check_qq_branches(Machine *a, Machine *b, unsigned mode)
{
    check_memory_bitbranches(a, b, mode, 0);
}

static void check_short_memory_bitbranches(Machine *a, Machine *b, unsigned mode)
{
    check_memory_bitbranches(a, b, mode, 1);
    check_memory_bitbranches(a, b, mode, 2);
}

static void check_qq_jumps(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7fe};
    static const uint32_t displacements[] = {0, 1, 2, 0x20, 0x7fffff, 0x800000, 0xffffe0, 0xffffff};
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    static const uint32_t profiles[] = {0, 0x3100ff};
    for (unsigned set = 0; set < 2; set++) {
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned bit = 0; bit < 16; bit++) {
                uint32_t op = 0x018080 | (set << 5) | (port << 8) | bit;
                for (unsigned value = 0; value < ARRAY_SIZE(values); value++) {
                    uint32_t pc = pcs[(port + bit) & 3];
                    uint32_t displacement = displacements[(port + bit + value) & 7];
                    bool taken = ((values[value] >> bit) & 1) == set;
                    uint32_t target = taken ? displacement : pc + 2;
                    for (unsigned profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, displacement, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->registers[DSP_REG_SR] = profiles[profile] | (mode << DSP_SR_S0);
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, displacement);
                            uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                            void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                            c->read_peripheral = qq_test_read;
                            c->write_peripheral = qq_test_write;
                            qq_callback_value = values[value];
                            qq_reads = qq_writes = 0;
                            qq_read_address = 0;
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            c->read_peripheral = saved_read;
                            c->write_peripheral = saved_write;
                            if (c->pc != target || c->cycle_count != 6 || memcmp(c->registers, expected, sizeof(expected)) ||
                                qq_reads != 1 || qq_writes || qq_read_address != 0xffff80 + port) {
                                fprintf(stderr, "X:qq jump engine=%u set=%u port=%u bit=%u pc=%x displacement=%x target=%x/%x reads=%u writes=%u\n",
                                        engine, set, port, bit, pc, displacement, c->pc, target, qq_reads, qq_writes);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
            }
        }
        static const unsigned ports[] = {0, 0x33, 63};
        static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit = 0; bit < 16; bit++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++)
                        check(a, b, 0x018080 | (set << 5) | (ports[port] << 8) | bit, 0x30,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                }
            }
        }
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit_index = 0; bit_index < 2; bit_index++) {
                unsigned bit = bit_index ? 15 : 0;
                for (unsigned path = 0; path < 2; path++) {
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        uint32_t op = 0x018080 | (set << 5) | (ports[port] << 8) | bit;
                        prepare(m, op, 0x30, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->pc = 0x20;
                        c->registers[DSP_REG_SR] = 0xff | (mode << DSP_SR_S0) | (1u << DSP_SR_LF);
                        c->registers[DSP_REG_LA] = path ? 0x21 : 0x2f;
                        c->registers[DSP_REG_LC] = 2;
                        c->registers[DSP_REG_SSH] = c->stack[0][2] = 0x40;
                        uint32_t expected[DSP_REG_MAX];
                        memcpy(expected, c->registers, sizeof(expected));
                        expected[DSP_REG_LC] = 1;
                        m->dsp->ops->write_memory(m->dsp, 'P', 0x20, op);
                        m->dsp->ops->write_memory(m->dsp, 'P', 0x21, 0x30);
                        uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                        void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                        c->read_peripheral = qq_test_read;
                        c->write_peripheral = qq_test_write;
                        qq_callback_value = ((path == 0) == (set != 0)) ? 1u << bit : 0;
                        qq_reads = qq_writes = 0;
                        qq_read_address = 0;
                        if (!engine) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        c->read_peripheral = saved_read;
                        c->write_peripheral = saved_write;
                        if (c->pc != 0x40 || c->cycle_count != 6 || memcmp(c->registers, expected, sizeof(expected)) ||
                            qq_reads != 1 || qq_writes || qq_read_address != 0xffff80 + ports[port]) {
                            fprintf(stderr, "X:qq DO jump engine=%u set=%u path=%u bit=%u reads=%u PC=%x LC=%x\n",
                                    engine, set, path, bit, qq_reads, c->pc, c->registers[DSP_REG_LC]);
                            exit(1);
                        }
                    }
                    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                    cases++;
                }
            }
        }
    }
}

static void check_operand_bitcalls(Machine *a, Machine *b, unsigned mode, unsigned form)
{
    bool relative = form == 1 || form == 5 || form == 6 || form == 7;
    bool short_memory = form == 3 || form == 4 || form == 6 || form == 7;
    unsigned space = form == 4 || form == 7 || form == 8;
    unsigned bits = short_memory && !relative ? 16 : 24;
    uint32_t opcode = form == 5 ? 0x0dc000 : short_memory ? (relative ? 0x0d8080 : 0x0b0080) | (space << 6) : form == 2 || form == 8 ? 0x0b8080 | (space << 6) : relative ? 0x048080 : 0x01c080;
    uint32_t peripheral_base = form == 2 || form == 5 || form == 8 ? 0xffffc0 : 0xffff80;
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7fe};
    static const uint32_t displacements[] = {0, 1, 2, 0x20, 0x7fffff, 0x800000, 0xffffe0, 0xffffff};
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    static const uint32_t profiles[] = {0, 0x3100ff};
    for (unsigned set = 0; set < 2; set++) {
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned bit = 0; bit < bits; bit++) {
                uint32_t op = opcode | (set << 5) | (port << 8) | bit;
                for (unsigned value = 0; value < ARRAY_SIZE(values); value++) {
                    uint32_t pc = pcs[(port + bit) & 3];
                    uint32_t displacement = displacements[(port + bit + value) & 7];
                    bool taken = ((values[value] >> bit) & 1) == set;
                    uint32_t target = taken ? (relative ? (pc + displacement) & 0xffffff : displacement) : pc + 2;
                    for (unsigned profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, displacement, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->registers[DSP_REG_SR] = profiles[profile] | (mode << DSP_SR_S0);
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            if (taken) {
                                expected[DSP_REG_SP] = 3;
                                expected[DSP_REG_SSH] = (pc + 2) & 0xffff;
                                expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                            }

                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, displacement);
                            uint32_t (*saved_read)(dsp_core_t *, uint32_t) = form == 8 ? c->read_y_peripheral : c->read_peripheral;
                            void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = form == 8 ? c->write_y_peripheral : c->write_peripheral;
                            if (form == 8) c->read_y_peripheral = qq_test_read; else c->read_peripheral = qq_test_read;
                            if (form == 8) c->write_y_peripheral = qq_test_write; else c->write_peripheral = qq_test_write;
                            qq_callback_value = values[value];
                            if (short_memory) {
                                m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', port, values[value]);
                                m->dsp->ops->write_memory(m->dsp, space ? 'X' : 'Y', port, values[value] ^ 0xffffff);
                            }
                            qq_reads = qq_writes = 0;
                            qq_read_address = 0;
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);

                            for (unsigned slot = 0; slot < ARRAY_SIZE(c->stack[0]); slot++) {
                                uint32_t high = slot == 2 ? 0x20 : taken && slot == 3 ? (pc + 2) & 0xffff : 0;
                                uint32_t low = taken && slot == 3 ? expected[DSP_REG_SR] & 0x1ffff : 0;
                                if (c->stack[0][slot] != high || c->stack[1][slot] != low) {
                                    fputs("X:qq call stack regression\n", stderr);
                                    exit(1);
                                }
                            }
                            if (form == 8) c->read_y_peripheral = saved_read; else c->read_peripheral = saved_read;
                            if (form == 8) c->write_y_peripheral = saved_write; else c->write_peripheral = saved_write;
                            if (c->pc != target || c->cycle_count != 6 || memcmp(c->registers, expected, sizeof(expected)) ||
                                qq_reads != !short_memory || qq_writes || qq_read_address != (short_memory ? 0 : peripheral_base + port) ||
                                (short_memory && m->dsp->ops->read_memory(m->dsp, space ? 'Y' : 'X', port) != values[value])) {
                                fprintf(stderr, "X:qq call engine=%u set=%u port=%u bit=%u pc=%x displacement=%x target=%x/%x reads=%u writes=%u\n",
                                        engine, set, port, bit, pc, displacement, c->pc, target, qq_reads, qq_writes);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
            }
        }
        const unsigned ports[] = {0, short_memory ? 0x20 : 0x33, 63};
        static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit = 0; bit < bits; bit++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++)
                        check(a, b, opcode | (set << 5) | (ports[port] << 8) | bit, 0x30,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                }
            }
        }
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit_index = 0; bit_index < 2; bit_index++) {
                unsigned bit = bit_index ? bits - 1 : 0;
                for (unsigned path = 0; path < 2; path++) {
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        uint32_t op = opcode | (set << 5) | (ports[port] << 8) | bit;
                        prepare(m, op, relative ? 0x10 : 0x30, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->pc = 0x20;
                        c->registers[DSP_REG_SR] = 0xff | (mode << DSP_SR_S0) | (1u << DSP_SR_LF);
                        c->registers[DSP_REG_LA] = path ? 0x21 : 0x2f;
                        c->registers[DSP_REG_LC] = 2;
                        c->registers[DSP_REG_SSH] = c->stack[0][2] = 0x40;
                        uint32_t expected[DSP_REG_MAX];
                        memcpy(expected, c->registers, sizeof(expected));
                        expected[DSP_REG_LC] = 1;
                        if (!path) {
                            expected[DSP_REG_SP] = 3;
                            expected[DSP_REG_SSH] = 0x22;
                            expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                        }
                        m->dsp->ops->write_memory(m->dsp, 'P', 0x20, op);
                        m->dsp->ops->write_memory(m->dsp, 'P', 0x21, relative ? 0x10 : 0x30);
                        uint32_t (*saved_read)(dsp_core_t *, uint32_t) = form == 8 ? c->read_y_peripheral : c->read_peripheral;
                        void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = form == 8 ? c->write_y_peripheral : c->write_peripheral;
                        if (form == 8) c->read_y_peripheral = qq_test_read; else c->read_peripheral = qq_test_read;
                        if (form == 8) c->write_y_peripheral = qq_test_write; else c->write_peripheral = qq_test_write;
                        qq_callback_value = ((path == 0) == (set != 0)) ? 1u << bit : 0;
                        if (short_memory) {
                            m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', ports[port], qq_callback_value);
                            m->dsp->ops->write_memory(m->dsp, space ? 'X' : 'Y', ports[port], qq_callback_value ^ 0xffffff);
                        }
                        qq_reads = qq_writes = 0;
                        qq_read_address = 0;
                        if (!engine) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        if (form == 8) c->read_y_peripheral = saved_read; else c->read_peripheral = saved_read;
                        if (form == 8) c->write_y_peripheral = saved_write; else c->write_peripheral = saved_write;
                        if (c->pc != (path ? 0x40 : 0x22) || c->cycle_count != 6 || memcmp(c->registers, expected, sizeof(expected)) ||
                            qq_reads != !short_memory || qq_writes || qq_read_address != (short_memory ? 0 : peripheral_base + ports[port]) ||
                            (short_memory && m->dsp->ops->read_memory(m->dsp, space ? 'Y' : 'X', ports[port]) != qq_callback_value)) {
                            fprintf(stderr, "X:qq DO call engine=%u set=%u path=%u bit=%u reads=%u PC=%x LC=%x\n",
                                    engine, set, path, bit, qq_reads, c->pc, c->registers[DSP_REG_LC]);
                            exit(1);
                        }
                    }
                    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                    cases++;
                }
            }
        }
    }
}

static void check_qq_calls(Machine *a, Machine *b, unsigned mode)
{
    check_operand_bitcalls(a, b, mode, 0);
}

static void check_qq_relative_calls(Machine *a, Machine *b, unsigned mode)
{
    check_operand_bitcalls(a, b, mode, 1);
}

static void check_pp_calls(Machine *a, Machine *b, unsigned mode)
{
    check_operand_bitcalls(a, b, mode, 2);
}

static void check_short_memory_bitcalls(Machine *a, Machine *b, unsigned mode)
{
    check_operand_bitcalls(a, b, mode, 3);
    check_operand_bitcalls(a, b, mode, 4);
}

static void check_pp_relative_calls(Machine *a, Machine *b, unsigned mode)
{
    check_operand_bitcalls(a, b, mode, 5);
}

static void check_short_relative_calls(Machine *a, Machine *b, unsigned mode)
{
    check_operand_bitcalls(a, b, mode, 6);
    check_operand_bitcalls(a, b, mode, 7);
}

static void check_register_bitcall_forms(Machine *a, Machine *b, unsigned mode, bool relative)
{
    uint32_t opcode = relative ? 0x0dc080 : 0x0bc000;
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    static const int64_t accum[] = {-(INT64_C(1) << 55), -(INT64_C(1) << 47), -1, 0,
                                  1, INT64_C(1) << 46, (INT64_C(1) << 47) - 1, (INT64_C(1) << 55) - 1};
    static const uint32_t targets[] = {0, 1, 0x30, 0x7fffff, 0x800000, 0xffffff};
    for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_M7; reg++) {
        bool full_acc = reg == DSP_REG_A || reg == DSP_REG_B;
        for (unsigned set = 0; set < 2; set++) {
            for (unsigned bit = 0; bit < 24; bit++) {
                for (unsigned value = 0; value < (full_acc ? ARRAY_SIZE(accum) : ARRAY_SIZE(values)); value++) {
                    for (unsigned profile = 0; profile < 2; profile++) {
                        uint32_t op = opcode | (reg << 8) | (set << 5) | bit;
                        uint32_t pc = (reg + bit) & 1 ? 0x30 : 0x7fe;
                        uint32_t extension = targets[(reg + value + bit) % ARRAY_SIZE(targets)];
                        uint32_t target = relative ? (pc + extension) & 0xffffff : extension;
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, extension, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (profile ? 0x3100bf : 0);
                            uint32_t operand, extra_flags = 0;
                            if (full_acc) {
                                int64_t raw = accum[value];
                                unsigned d = reg & 1;
                                c->registers[DSP_REG_A0 + d] = (uint64_t)raw & 0xffffff;
                                c->registers[DSP_REG_A1 + d] = ((uint64_t)raw >> 24) & 0xffffff;
                                c->registers[DSP_REG_A2 + d] = ((uint64_t)raw >> 48) & 255;
                                int64_t scaled = mode == 1 ? raw >> 25 : mode == 2 ? raw >> 23 : raw >> 24;
                                if (scaled > 0x7fffff) { operand = 0x7fffff; extra_flags = 1u << DSP_SR_L; }
                                else if (scaled < -0x800000) { operand = 0x800000; extra_flags = 1u << DSP_SR_L; }
                                else operand = scaled & 0xffffff;
                            } else {
                                operand = values[value] & ((reg == DSP_REG_A2 || reg == DSP_REG_B2) ? 255 : 0xffffff);
                                c->registers[reg] = operand;
                            }
                            bool taken = ((operand >> bit) & 1) == set;
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            expected[DSP_REG_SR] |= extra_flags;
                            if (taken) {
                                expected[DSP_REG_SP] = 3;
                                expected[DSP_REG_SSH] = (pc + 2) & 0xffff;
                                expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                            }
                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, extension);
                            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                            else m->dsp->ops->run(m->dsp, 1);
                            if (c->pc != (taken ? target : pc + 2) || c->cycle_count != 6 ||
                                memcmp(c->registers, expected, sizeof(expected))) {
                                fprintf(stderr, "Register bit-call engine=%u reg=%u set=%u bit=%u value=%u mode=%u PC=%x SR=%x/%x\n",
                                        engine, reg, set, bit, value, mode, c->pc, c->registers[DSP_REG_SR], expected[DSP_REG_SR]);
                                exit(1);
                            }
                            for (unsigned slot = 0; slot < ARRAY_SIZE(c->stack[0]); slot++) {
                                uint32_t high = slot == 2 ? 0x20 : taken && slot == 3 ? (pc + 2) & 0xffff : 0;
                                uint32_t low = taken && slot == 3 ? expected[DSP_REG_SR] & 0x1ffff : 0;
                                if (c->stack[0][slot] != high || c->stack[1][slot] != low) exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_LC; reg++) {
        if (reg > DSP_REG_M7 && reg < DSP_REG_SR) continue;
        for (unsigned set = 0; set < 2; set++) {
            for (unsigned bit = 0; bit < 24; bit++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++)
                        check(a, b, opcode | (reg << 8) | (set << 5) | bit, 0x30,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                }
            }
        }
    }
    /* CLR establishes Z; the following call must observe and save current status. */
    for (unsigned set = 0; set < 2; set++) {
        Machine *machines[] = {a, b};
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine];
            prepare(m, 0x200013, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            m->dsp->ops->write_memory(m->dsp, 'P', 1, opcode | (DSP_REG_SR << 8) | (set << 5) | DSP_SR_Z);
            m->dsp->ops->write_memory(m->dsp, 'P', 2, 0x20);
            if (!engine) {
                for (unsigned step = 0; step < 2; step++) {
                    m->dsp->ops->step(m->dsp);
                    c->cycle_count += c->instr_cycle;
                }
            } else m->dsp->ops->run(m->dsp, 8);
            if (c->pc != (set ? relative ? 0x21 : 0x20 : 3) || c->cycle_count != 8 ||
                !(c->registers[DSP_REG_SR] & (1u << DSP_SR_Z)) ||
                c->registers[DSP_REG_SP] != (set ? 3 : 2) ||
                (set && (c->stack[0][3] != 3 || c->stack[1][3] != (c->registers[DSP_REG_SR] & 0x1ffff)))) {
                fputs("Register bit-call status dependency regression\n", stderr);
                exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_register_bitcalls(Machine *a, Machine *b, unsigned mode)
{
    check_register_bitcall_forms(a, b, mode, false);
}

static void check_register_relative_calls(Machine *a, Machine *b, unsigned mode)
{
    check_register_bitcall_forms(a, b, mode, true);
}

static void check_indirect_memory_bitcontrol(Machine *a, Machine *b, unsigned mode, unsigned form)
{
    bool branch = form == 1;
    bool relative = form != 0;
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7fe};
    static const uint32_t offsets[] = {0, 1, 2, 0x20, 0x7fffff, 0x800000, 0xffffe0, 0xffffff};
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    for (unsigned ea = 0; ea < 64; ea++) {
        unsigned am = ea >> 3, n = ea & 7;
        if (am == 6) continue;
        for (unsigned space = 0; space < 2; space++) {
            for (unsigned set = 0; set < 2; set++) {
                for (unsigned bit = 0; bit < (relative ? 24 : 16); bit++) {
                    uint32_t op = (form == 2 ? 0x0d8000 : branch ? 0x0c8000 : 0x0b4080) | (ea << 8) | (space << 6) | (set << 5) | bit;
                    for (unsigned value = 0; value < ARRAY_SIZE(values); value++) {
                        for (unsigned profile = 0; profile < (relative ? 2 : 4); profile++) {
                            bool loop = relative ? profile == 1 : profile >= 2;
                            bool taken = ((values[value] >> bit) & 1) == set;
                            uint32_t address = am == 5 ? 0x23 : 0x20;
                            uint32_t next_r = am == 0 ? 0x1d : am == 1 ? 0x23 : am == 2 ? 0x1f : am == 3 ? 0x21 : 0x20;
                            uint32_t pc = relative ? loop ? 0x20 : pcs[(ea + bit + value) & 3] : 0;
                            uint32_t ext = relative ? loop ? 0x10 : offsets[(ea + bit + value) & 7] : 0x30;
                            uint32_t taken_target = relative ? (pc + ext) & 0xffffff : ext;
                            uint32_t next = pc + 2;
                            uint32_t target = loop ? branch ? 0x40 : taken ? next : 0x40 : taken ? taken_target : next;
                            Machine *machines[] = {a, b};
                            dspjit_test_reset_fallback_count();
                            for (unsigned engine = 0; engine < 2; engine++) {
                                Machine *m = machines[engine];
                                prepare(m, op, ext, 1, mode, false);
                                dsp_core_t *c = m->dsp->backend;
                                c->pc = pc;
                                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | ((profile & 1) ? 0x3100bf : 0) |
                                                          (loop ? 1u << DSP_SR_LF : 0);
                                c->registers[DSP_REG_R0 + n] = am == 7 ? 0x21 : 0x20;
                                c->registers[DSP_REG_N0 + n] = 3;
                                c->registers[DSP_REG_M0 + n] = 0xffff;
                                if (loop) {
                                    c->registers[DSP_REG_LA] = (taken ? taken_target : next) - 1;
                                    c->registers[DSP_REG_LC] = 2;
                                    c->registers[DSP_REG_SSH] = c->stack[0][2] = 0x40;
                                }
                                uint32_t expected[DSP_REG_MAX];
                                memcpy(expected, c->registers, sizeof(expected));
                                expected[DSP_REG_R0 + n] = next_r;
                                if (loop) expected[DSP_REG_LC] = 1;
                                if (taken && !branch) {
                                    expected[DSP_REG_SP] = 3;
                                    expected[DSP_REG_SSH] = next;
                                    expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                                }
                                m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', address, values[value]);
                                m->dsp->ops->write_memory(m->dsp, space ? 'X' : 'Y', address, values[value] ^ 0xffffff);
                                m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                                m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, ext);
                                if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                                else m->dsp->ops->run(m->dsp, 1);
                                if (c->pc != target || c->cycle_count != (am == 5 || am == 7 ? 8 : 6) ||
                                    memcmp(c->registers, expected, sizeof(expected)) ||
                                    m->dsp->ops->read_memory(m->dsp, space ? 'Y' : 'X', address) != values[value]) {
                                    fprintf(stderr, "Indirect bit-call engine=%u ea=%u space=%u set=%u bit=%u profile=%u PC=%x/%x R=%x/%x cycles=%u\n",
                                            engine, ea, space, set, bit, profile, c->pc, target,
                                            c->registers[DSP_REG_R0 + n], next_r, (unsigned)c->cycle_count);
                                    exit(1);
                                }
                                for (unsigned slot = 0; slot < ARRAY_SIZE(c->stack[0]); slot++) {
                                    uint32_t high = slot == 2 ? loop ? 0x40 : 0x20 : taken && !branch && slot == 3 ? next : 0;
                                    uint32_t low = taken && !branch && slot == 3 ? expected[DSP_REG_SR] & 0x1ffff : 0;
                                    if (c->stack[0][slot] != high || c->stack[1][slot] != low) exit(1);
                                }
                            }
                            if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                            cases++;
                        }
                    }
                    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 2; seed++)
                            check(a, b, op, 0x30, seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                    }
                }
            }
        }
    }
}

static void check_indirect_memory_bitcalls(Machine *a, Machine *b, unsigned mode)
{
    check_indirect_memory_bitcontrol(a, b, mode, 0);
}

static void check_indirect_memory_bitbranches(Machine *a, Machine *b, unsigned mode)
{
    check_indirect_memory_bitcontrol(a, b, mode, 1);
}

static void check_indirect_relative_calls(Machine *a, Machine *b, unsigned mode)
{
    check_indirect_memory_bitcontrol(a, b, mode, 2);
}

static void check_control_register_bitbranches(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned regs[] = {DSP_REG_SR, DSP_REG_OMR, DSP_REG_SP, DSP_REG_SSH, DSP_REG_SSL, DSP_REG_LA, DSP_REG_LC};
    static const uint32_t values[] = {0, 1, 2, 0x20, 0xffff, 0xffffff, 0xaaaa, 0x5555};
    static const uint32_t profiles[] = {0, 0xff, 0x3100bf, 0x3100ff};
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7fe};
    static const uint32_t extensions[] = {0, 1, 0x30, 0x7fffff, 0x800000, 0xffffff};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned relative = 0; relative < 2; relative++) {
        for (unsigned r = 0; r < ARRAY_SIZE(regs); r++) {
            unsigned reg = regs[r];
            for (unsigned set = 0; set < 2; set++) {
                for (unsigned bit = 0; bit < (relative ? 24 : 16); bit++) {
                    uint32_t op = (relative ? 0x0cc080 : 0x0ac000) | (reg << 8) | (set << 5) | bit;
                    for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                        uint32_t pc = pcs[(r + bit + v) & 3];
                        uint32_t extension = extensions[(r + bit + v) % ARRAY_SIZE(extensions)];
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, extension, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->exception_debugging = false;
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | profiles[v & 3];
                            unsigned sp = (v & 1) ? 14 : 2;
                            c->registers[DSP_REG_SP] = sp | ((v & 2) ? 1u << DSP_SP_SE : 0) | ((v & 4) ? 1u << DSP_SP_UF : 0);
                            for (unsigned slot = 0; slot < 16; slot++) {
                                c->stack[0][slot] = 0x100 + slot;
                                c->stack[1][slot] = 0x200 + slot;
                            }
                            c->registers[DSP_REG_SSH] = c->stack[0][sp];
                            c->registers[DSP_REG_SSL] = c->stack[1][sp];
                            if (reg != DSP_REG_SR && reg != DSP_REG_SP)
                                c->registers[reg] = values[v] & (reg == DSP_REG_OMR ? 255 : 0xffff);
                            if (reg == DSP_REG_SSH) c->stack[0][sp] = c->registers[reg];
                            if (reg == DSP_REG_SSL) c->stack[1][sp] = c->registers[reg];
                            uint32_t expected[DSP_REG_MAX], stack[2][16];
                            memcpy(expected, c->registers, sizeof(expected));
                            memcpy(stack, c->stack, sizeof(stack));
                            bool taken = ((expected[reg] >> bit) & 1) == set;
                            uint32_t target = taken ? relative ? (pc + extension) & 0xffffff : extension : pc + 2;
                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, extension);
                            uint64_t reads = peripheral_read_count, writes = peripheral_write_count;
                            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                            else m->dsp->ops->run(m->dsp, 1);
                            if (c->pc != target || c->cycle_count != 6 ||
                                memcmp(expected, c->registers, sizeof(expected)) || memcmp(stack, c->stack, sizeof(stack)) ||
                                peripheral_read_count != reads || peripheral_write_count != writes) {
                                fprintf(stderr, "Control bit-branch engine=%u relative=%u reg=%u bit=%u v=%u PC=%x/%x SP=%x\n",
                                        engine, relative, reg, bit, v, c->pc, target, c->registers[DSP_REG_SP]);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 2; seed++)
                            check(a, b, op, 0x30, seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                    }
                }
            }
        }
        for (unsigned set = 0; set < 2; set++) {
            Machine *machines[] = {a, b};
            dspjit_test_reset_fallback_count();
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine];
                prepare(m, 0x200013, 0, 1, mode, false);
                dsp_core_t *c = m->dsp->backend;
                c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
                uint32_t stack[2][16];
                memcpy(stack, c->stack, sizeof(stack));
                m->dsp->ops->write_memory(m->dsp, 'P', 1, (relative ? 0x0cc080 : 0x0ac000) | (DSP_REG_SR << 8) | (set << 5) | DSP_SR_Z);
                m->dsp->ops->write_memory(m->dsp, 'P', 2, 0x20);
                if (!engine) {
                    for (unsigned step = 0; step < 2; step++) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                } else m->dsp->ops->run(m->dsp, 8);
                if (c->pc != (set ? relative ? 0x21 : 0x20 : 3) || c->cycle_count != 8 ||
                    !(c->registers[DSP_REG_SR] & (1u << DSP_SR_Z)) || c->registers[DSP_REG_SP] != 2 ||
                    memcmp(stack, c->stack, sizeof(stack))) {
                    fputs("Control bit-branch status dependency regression\n", stderr);
                    exit(1);
                }
            }
            if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
            cases++;
        }
    }
}

static void check_qq_bits(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t codes[] = {0x010000, 0x010020, 0x014000, 0x014020};
    static const uint32_t values[] = {0, 0xffffff, 0xaaaaaa, 0x555555};
    static const uint32_t profiles[] = {0, 0x3100ff};
    for (unsigned operation = 0; operation < 4; operation++) {
        /* Retain the existing opcode-table bit ranges: BCLR/BTST have
         * four bit-number bits; BSET/BCHG accept the 24-bit word range. */
        unsigned bits = operation == 0 || operation == 3 ? 16 : 24;
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned bit = 0; bit < bits; bit++) {
                uint32_t op = codes[operation] | (port << 8) | bit;
                for (unsigned value = 0; value < ARRAY_SIZE(values); value++) {
                    uint32_t old = values[value];
                    uint32_t expected_value = old;
                    /* An independent decision on each bit, rather than
                     * the production mask-based read/modify/write. */
                    bool set = (old >> bit) & 1;
                    if (operation == 0 && set) expected_value -= 1u << bit;
                    if (operation == 1 && !set) expected_value += 1u << bit;
                    if (operation == 2) expected_value = set ? old - (1u << bit) : old + (1u << bit);
                    for (unsigned profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, 0, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->registers[DSP_REG_SR] = profiles[profile] | (mode << DSP_SR_S0);
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            expected[DSP_REG_SR] = (expected[DSP_REG_SR] & ~1u) | set;
                            uint32_t (*saved_read)(dsp_core_t *, uint32_t) = c->read_peripheral;
                            void (*saved_write)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
                            c->read_peripheral = qq_test_read;
                            c->write_peripheral = qq_test_write;
                            qq_callback_value = old;
                            qq_reads = qq_writes = 0;
                            qq_read_address = qq_write_address = qq_written_value = 0;
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            c->read_peripheral = saved_read;
                            c->write_peripheral = saved_write;
                            if (c->pc != 1 || c->cycle_count != 4 || memcmp(c->registers, expected, sizeof(expected)) ||
                                qq_reads != 1 || qq_read_address != 0xffff80 + port ||
                                qq_writes != (operation != 3) ||
                                (operation != 3 && (qq_write_address != 0xffff80 + port || qq_written_value != expected_value))) {
                                fprintf(stderr, "X:qq engine=%u operation=%u port=%u bit=%u reads=%u writes=%u read=%x write=%x value=%x/%x SR=%x/%x\n",
                                        engine, operation, port, bit, qq_reads, qq_writes, qq_read_address, qq_write_address,
                                        qq_written_value, expected_value, c->registers[DSP_REG_SR], expected[DSP_REG_SR]);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
            }
        }
        static const unsigned ports[] = {0, 0x33, 63};
        static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned bit = 0; bit < bits; bit++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++)
                        check(a, b, codes[operation] | (ports[port] << 8) | bit, 0,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, seed != 0);
                }
            }
        }
    }

}

static void check_register_logical_shifts(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0, DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    static const uint32_t values[] = {0, 1, 0x800000, 0xffffff, 0x7fffff, 0xabc123, 0xaaaaaa, 0x555555};
    static const uint32_t profiles[] = {0, 0xff, 0x310080, 0x3100ff};
    static const uint32_t counts[] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,
        32,33,64,255,256,0xffff,0x10000,0xffffff};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned control = 0; control < 6; control++) {
            for (unsigned right = 0; right < 2; right++) {
                for (unsigned dst = 0; dst < 2; dst++) {
                    uint32_t op = (right ? 0x0c1e30 : 0x0c1e10) | ((control + 2) << 1) | dst;
                    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++) {
                        for (unsigned value = 0; value < ARRAY_SIZE(values); value++) {
                            for (unsigned profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
                                Machine *machines[] = {a, b};
                                dspjit_test_reset_fallback_count();
                                for (unsigned engine = 0; engine < 2; engine++) {
                                    Machine *m = machines[engine];
                                    prepare(m, op, 0, 1, mode, false);
                                    dsp_core_t *c = m->dsp->backend;
                                    c->registers[DSP_REG_SR] = profiles[profile] | (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
                                    c->registers[DSP_REG_A1 + dst] = values[value];
                                    c->registers[controls[control]] = short_words ? ((counts[count] & 0xffff) << 8) | 0xa5 : counts[count];
                                    uint32_t expected[DSP_REG_MAX];
                                    memcpy(expected, c->registers, sizeof(expected));
                                    unsigned bits = short_words ? 16 : 24;
                                    uint32_t word = expected[DSP_REG_A1 + dst] >> (short_words ? 8 : 0);
                                    uint32_t n = expected[controls[control]] >> (short_words ? 8 : 0), carry = 0;
                                    /* Independent one-bit shifts. After width+1
                                     * steps, both word and carry stay zero. */
                                    unsigned steps = n < bits + 1 ? n : bits + 1;
                                    for (unsigned step = 0; step < steps; step++) {
                                        carry = right ? word & 1 : (word >> (bits - 1)) & 1;
                                        word = right ? word >> 1 : (word << 1) & ((1u << bits) - 1);
                                    }
                                    expected[DSP_REG_A1 + dst] = word << (short_words ? 8 : 0);
                                    expected[DSP_REG_SR] = (expected[DSP_REG_SR] & ~0xfu) | carry |
                                        (word == 0 ? 4 : 0) | (((word >> (bits - 1)) & 1) << DSP_SR_N);
                                    if (!engine) {
                                        m->dsp->ops->step(m->dsp);
                                        c->cycle_count += c->instr_cycle;
                                    } else m->dsp->ops->run(m->dsp, 1);
                                    if (c->pc != 1 || c->cycle_count != 2 || memcmp(c->registers, expected, sizeof(expected))) {
                                        fprintf(stderr, "Register logical shift engine=%u SA=%u control=%u right=%u dst=%u count=%x MSP=%x/%x SR=%x/%x\n",
                                                engine, short_words, control, right, dst, n, c->registers[DSP_REG_A1 + dst],
                                                expected[DSP_REG_A1 + dst], c->registers[DSP_REG_SR], expected[DSP_REG_SR]);
                                        exit(1);
                                    }
                                }
                                if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                                cases++;
                            }
                        }
                    }
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned control = 0; control < 6; control++) {
        for (unsigned right = 0; right < 2; right++) {
            for (unsigned dst = 0; dst < 2; dst++) {
                for (unsigned seed = 0; seed < 8; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned irq = 0; irq < 2; irq++)
                            check(a, b, (right ? 0x0c1e30 : 0x0c1e10) | ((control + 2) << 1) | dst,
                                  0, seed | 0x10000 | 0x1000000 | contexts[ctx], mode, irq);
                    }
                }
            }
        }
    }
}

static void check_merge_case(Machine *a, Machine *b, unsigned mode, unsigned short_words,
                             unsigned source, unsigned dst, uint32_t input, uint64_t value, uint32_t flags)
{
    static const unsigned sources[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0, DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    uint32_t op = 0x0c1b80 | ((source + 2) << 1) | dst;
    Machine *machines[] = {a, b};
    dspjit_test_reset_fallback_count();
    for (unsigned engine = 0; engine < 2; engine++) {
        Machine *m = machines[engine];
        prepare(m, op, 0, 1, mode, false);
        dsp_core_t *c = m->dsp->backend;
        c->registers[DSP_REG_SR] = flags | (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
        c->registers[DSP_REG_A0 + dst] = value & 0xffffff;
        c->registers[DSP_REG_A1 + dst] = (value >> 24) & 0xffffff;
        c->registers[DSP_REG_A2 + dst] = value >> 48;
        c->registers[sources[source]] = input;
        uint32_t expected[DSP_REG_MAX];
        memcpy(expected, c->registers, sizeof(expected));
        uint32_t before = expected[DSP_REG_A1 + dst], word = 0;
        /* Route individual MSP bits; EXP/LSP and the unselected MSP bits
         * remain exactly as snapshotted, including same-accumulator aliases. */
        for (unsigned bit = 0; bit < 24; bit++) {
            unsigned from = short_words ? (bit >= 16 ? bit - 8 : bit) : (bit >= 12 ? bit - 12 : bit);
            uint32_t operand = bit >= (short_words ? 16u : 12u) ? input : before;
            if ((operand >> from) & 1) word |= 1u << bit;
        }
        expected[DSP_REG_A1 + dst] = word;
        expected[DSP_REG_SR] = (expected[DSP_REG_SR] & ~0xeu) | ((word >> 20) & 8) | (word == 0 ? 4 : 0);
        if (!engine) {
            m->dsp->ops->step(m->dsp);
            c->cycle_count += c->instr_cycle;
        } else m->dsp->ops->run(m->dsp, 1);
        if (c->pc != 1 || c->cycle_count != 2 || memcmp(c->registers, expected, sizeof(expected))) {
            fprintf(stderr, "MERGE engine=%u SA=%u source=%u dst=%u input=%x MSP=%x/%x SR=%x/%x\n",
                    engine, short_words, source, dst, input, c->registers[DSP_REG_A1 + dst], word,
                    c->registers[DSP_REG_SR], expected[DSP_REG_SR]);
            exit(1);
        }
    }
    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
    cases++;
}

static void check_merge(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t inputs[] = {0, 0xffffff, 1, 0xfff, 0x1000, 0x800, 0x8000, 0x100, 0xabcdef, 0x123456, 0xaaaaaa, 0x555555};
    static const uint64_t values[] = {0, UINT64_C(0xffffffffffffff), 1, UINT64_C(1) << 55,
        UINT64_C(1) << 47, UINT64_C(0x123456abcdef12), UINT64_C(0x80ffffff000001), UINT64_C(0x55555555555555)};
    static const uint32_t flags[] = {0, 0xff, 1, 2, 0x10, 0x20, 0x40, 0x310080};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned source = 0; source < 6; source++) {
            for (unsigned dst = 0; dst < 2; dst++) {
                for (unsigned input = 0; input < ARRAY_SIZE(inputs); input++)
                    for (unsigned value = 0; value < ARRAY_SIZE(values); value++)
                        for (unsigned flag = 0; flag < ARRAY_SIZE(flags); flag++)
                            check_merge_case(a, b, mode, short_words, source, dst, inputs[input], values[value], flags[flag]);
            }
        }
        /* Exhaust every source halfword on X0, with nonzero ignored bits. */
        for (unsigned half = 0; half < (short_words ? 256u : 4096u); half++) {
            for (unsigned dst = 0; dst < 2; dst++)
                check_merge_case(a, b, mode, short_words, 2, dst,
                    short_words ? (half << 8) | 0xff00ff : half | 0xfff000, values[half & 7], flags[half & 7]);
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned source = 0; source < 6; source++) {
        for (unsigned dst = 0; dst < 2; dst++) {
            for (unsigned seed = 0; seed < 8; seed++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned irq = 0; irq < 2; irq++)
                        check(a, b, 0x0c1b80 | ((source + 2) << 1) | dst, 0,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, irq);
                }
            }
        }
    }
    static const unsigned widths[] = {1, 8, 16, 16}, offsets[] = {0, 7, 16, 24};
    const uint64_t source_value = UINT64_C(0xabcdef01234567);
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned pair = 0; pair < ARRAY_SIZE(widths); pair++) {
            uint64_t result = 0;
            for (unsigned bit = 0; bit < widths[pair]; bit++) {
                unsigned from = offsets[pair] + bit;
                unsigned physical = short_words ? from + (from < 16 ? 8 : 16) : from;
                unsigned to = short_words ? bit + (bit < 16 ? 8 : 16) : bit;
                if ((source_value >> physical) & 1) result |= UINT64_C(1) << to;
            }
            for (unsigned control = 0; control < 2; control++) {
                Machine *machines[] = {a, b};
                dspjit_test_reset_fallback_count();
                for (unsigned engine = 0; engine < 2; engine++) {
                    Machine *m = machines[engine];
                    prepare(m, 0x0c1b88 | control, 0, 1, mode, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
                    c->registers[DSP_REG_A1 + control] = offsets[pair] << (short_words ? 8 : 0);
                    c->registers[DSP_REG_X0] = widths[pair] << (short_words ? 8 : 0);
                    c->registers[DSP_REG_A0 + (control ^ 1)] = source_value & 0xffffff;
                    c->registers[DSP_REG_A1 + (control ^ 1)] = (source_value >> 24) & 0xffffff;
                    c->registers[DSP_REG_A2 + (control ^ 1)] = source_value >> 48;
                    m->dsp->ops->write_memory(m->dsp, 'P', 1,
                        0x0c1a80 | ((control ^ 1) << 4) | ((control + 2) << 1) | (control ^ 1));
                    if (!engine) {
                        for (unsigned step = 0; step < 2; step++) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        }
                    } else m->dsp->ops->run(m->dsp, 4);
                    uint64_t got = c->registers[DSP_REG_A0 + (control ^ 1)] |
                        ((uint64_t)c->registers[DSP_REG_A1 + (control ^ 1)] << 24) |
                        ((uint64_t)c->registers[DSP_REG_A2 + (control ^ 1)] << 48);
                    if (c->pc != 2 || c->cycle_count != 4 || got != result) {
                        fprintf(stderr, "MERGE/EXTRACTU engine=%u SA=%u pair=%u control=%u\n", engine, short_words, pair, control);
                        exit(1);
                    }
                }
                if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                cases++;
            }
        }
    }
}

static void check_insert(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0, DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    static const unsigned sources[] = {DSP_REG_A0, DSP_REG_B0, DSP_REG_X0, DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    static const uint64_t values[] = {0, UINT64_C(0xffffffffffffff), UINT64_C(1) << 55,
        UINT64_C(1) << 47, UINT64_C(1) << 24, 1, UINT64_C(0xabcdef01234567), UINT64_C(0x55555555555555)};
    static const uint32_t words[] = {0, 0xffffff, 0x800000, 0xabcdef, 1, 0x555555, 0x00ff00, 0x123456};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned form = 0; form < 7; form++) {
            for (unsigned width = 0; width < 64; width++) {
                for (unsigned offset = 0; offset < 64; offset++) {
                    unsigned source = (width + 3 * offset + form) % 6, dst = (offset >> 1) & 1;
                    uint32_t control = short_words ? (width << 16) | (offset << 8) | 0xc0c0ff :
                        (width << 12) | offset | 0xc00fc0;
                    uint32_t op = (form ? 0x0c1b00 | ((form + 1) << 1) : 0x0c1900) | ((source + 2) << 4) | dst;
                    uint64_t value = values[(width + 5 * offset + form) & 7];
                    uint32_t sr = ((width + offset + form) & 1 ? 0x3100ff : 0x80) |
                                  (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        prepare(m, op, control, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->registers[DSP_REG_SR] = sr;
                        c->registers[DSP_REG_A0 + dst] = value & 0xffffff;
                        c->registers[DSP_REG_A1 + dst] = (value >> 24) & 0xffffff;
                        c->registers[DSP_REG_A2 + dst] = value >> 48;
                        c->registers[sources[source]] = words[(width + offset + form) & 7];
                        if (form) c->registers[controls[form - 1]] = control;
                        uint32_t expected[DSP_REG_MAX];
                        memcpy(expected, c->registers, sizeof(expected));
                        uint64_t before = expected[DSP_REG_A0 + dst] |
                            ((uint64_t)expected[DSP_REG_A1 + dst] << 24) | ((uint64_t)expected[DSP_REG_A2 + dst] << 48);
                        uint32_t input = expected[sources[source]];
                        uint64_t result = 0;
                        unsigned active = short_words ? 40 : 56;
                        /* Independent routing: decide each destination bit
                         * separately from the snapshotted source/control. */
                        for (unsigned bit = 0; bit < active; bit++) {
                            unsigned physical = short_words ? bit + (bit < 16 ? 8 : 16) : bit;
                            bool set = (before >> physical) & 1;
                            int start = short_words ? (int)offset - 16 : (int)offset;
                            if (start >= 0 && bit >= (unsigned)start && bit - start < width) {
                                unsigned from = bit - start;
                                set = from < (short_words ? 16u : 24u) &&
                                    ((input >> (from + (short_words ? 8 : 0))) & 1);
                            }
                            if (set) result |= UINT64_C(1) << physical;
                        }
                        uint32_t status = sr & ~0x3fu;
                        if (mode != 3) {
                            unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                            uint64_t upper = result >> bit;
                            unsigned pair = (result >> (bit - 1)) & 3;
                            status |= ((upper != 0 && upper != (UINT64_C(0xffffffffffffff) >> bit)) << DSP_SR_E) |
                                      ((pair == 0 || pair == 3) << DSP_SR_U) |
                                      ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                        }
                        expected[DSP_REG_A0 + dst] = result & 0xffffff;
                        expected[DSP_REG_A1 + dst] = (result >> 24) & 0xffffff;
                        expected[DSP_REG_A2 + dst] = result >> 48;
                        expected[DSP_REG_SR] = status;
                        if (!engine) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        if (c->pc != (form ? 1 : 2) || c->cycle_count != 2 ||
                            memcmp(c->registers, expected, sizeof(expected))) {
                            fprintf(stderr, "INSERT engine=%u SA=%u form=%u source=%u width=%u offset=%u dst=%u SR=%x/%x\n",
                                    engine, short_words, form, source, width, offset, dst, c->registers[DSP_REG_SR], status);
                            exit(1);
                        }
                    }
                    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                    cases++;
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned form = 0; form < 7; form++) {
        for (unsigned source = 0; source < 6; source++) {
            for (unsigned dst = 0; dst < 2; dst++) {
                uint32_t op = (form ? 0x0c1b00 | ((form + 1) << 1) : 0x0c1900) | ((source + 2) << 4) | dst;
                for (unsigned seed = 0; seed < 8; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned irq = 0; irq < 2; irq++)
                            check(a, b, op, 0x010018, seed | 0x10000 | 0x1000000 | contexts[ctx], mode, irq);
                    }
                }
            }
        }
    }
    static const unsigned widths[] = {1, 8, 16, 16}, offsets[] = {0, 7, 16, 24};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned pair = 0; pair < ARRAY_SIZE(widths); pair++) {
            for (unsigned dst = 0; dst < 2; dst++) {
                Machine *machines[] = {a, b};
                uint32_t insert_control = short_words ? (widths[pair] << 16) | ((offsets[pair] + 16) << 8) :
                    (widths[pair] << 12) | offsets[pair];
                uint32_t extract_control = short_words ? (widths[pair] << 16) | (offsets[pair] << 8) : insert_control;
                uint32_t expected = ((short_words ? 0xabcd : 0xabcdf1) & ((1u << widths[pair]) - 1)) << (short_words ? 8 : 0);
                dspjit_test_reset_fallback_count();
                for (unsigned engine = 0; engine < 2; engine++) {
                    Machine *m = machines[engine];
                    prepare(m, 0x0c1940 | dst, insert_control, 1, mode, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
                    c->registers[DSP_REG_X0] = 0xabcdf1;
                    m->dsp->ops->write_memory(m->dsp, 'P', 2, 0x0c1880 | (dst << 4) | (dst ^ 1));
                    m->dsp->ops->write_memory(m->dsp, 'P', 3, extract_control);
                    if (!engine) {
                        for (unsigned step = 0; step < 2; step++) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        }
                    } else m->dsp->ops->run(m->dsp, 4);
                    if (c->pc != 4 || c->cycle_count != 4 || c->registers[DSP_REG_A0 + (dst ^ 1)] != expected ||
                        c->registers[DSP_REG_A1 + (dst ^ 1)] || c->registers[DSP_REG_A2 + (dst ^ 1)]) {
                        fprintf(stderr, "INSERT/EXTRACTU roundtrip engine=%u SA=%u pair=%u dst=%u\n", engine, short_words, pair, dst);
                        exit(1);
                    }
                }
                if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                cases++;
            }
        }
    }
}

static void check_signed_extract(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    static const uint64_t values[] = {0, UINT64_C(0xffffffffffffff), UINT64_C(1) << 55,
        UINT64_C(1) << 47, UINT64_C(1) << 24, 1, UINT64_C(0xabcdef01234567), UINT64_C(0x55555555555555)};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        for (unsigned form = 0; form < 7; form++) {
            for (unsigned width = 0; width < 64; width++) {
                for (unsigned offset = 0; offset < 64; offset++) {
                    unsigned src = (width >> 1) & 1, dst = (offset >> 1) & 1;
                    uint32_t control = short_words ? (width << 16) | (offset << 8) | 0xc0c0ff :
                        (width << 12) | offset | 0xc00fc0;
                    uint32_t op = (form ? 0x0c1a00 | ((form + 1) << 1) : 0x0c1800) | (src << 4) | dst;
                    uint64_t value = values[(width + offset + form) & 7];
                    if (form && controls[form - 1] == DSP_REG_A1 + src)
                        value = (value & ~UINT64_C(0x000000ffffff000000)) | ((uint64_t)control << 24);
                    /* Independent bit routing: enumerate logical field bits
                     * and map each to physical accumulator bits, without a
                     * packed-word shift/mask implementation. */
                    uint64_t result = 0;
                    unsigned active = short_words ? 40 : 56;
                    for (unsigned bit = 0; bit < width; bit++) {
                        unsigned source_bit = offset + bit;
                        if (source_bit >= active) continue;
                        unsigned from = short_words ? source_bit + (source_bit < 16 ? 8 : 16) : source_bit;
                        unsigned to = short_words ? bit + (bit < 16 ? 8 : 16) : bit;
                        if ((value >> from) & 1) result |= UINT64_C(1) << to;
                    }
                    if (width && width <= active && offset + width <= active) {
                        unsigned sign_index = offset + width - 1;
                        unsigned physical = short_words ? sign_index + (sign_index < 16 ? 8 : 16) : sign_index;
                        if ((value >> physical) & 1) {
                            for (unsigned bit = width; bit < active; bit++) {
                                unsigned to = short_words ? bit + (bit < 16 ? 8 : 16) : bit;
                                result |= UINT64_C(1) << to;
                            }
                        }
                    }
                    uint32_t sr = ((width + offset + form) & 1 ? 0x3100ff : 0x80) |
                                  (mode << DSP_SR_S0) | (short_words << DSP_SR_SA);
                    uint32_t status = sr & ~0x3fu;
                    if (mode != 3) {
                        unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                        uint64_t upper = result >> bit;
                        unsigned pair = (result >> (bit - 1)) & 3;
                        status |= ((upper != 0 && upper != (UINT64_C(0xffffffffffffff) >> bit)) << DSP_SR_E) |
                                  ((pair == 0 || pair == 3) << DSP_SR_U) |
                                  ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                    }
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        prepare(m, op, control, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->registers[DSP_REG_SR] = sr;
                        c->registers[DSP_REG_A0 + src] = value & 0xffffff;
                        c->registers[DSP_REG_A1 + src] = (value >> 24) & 0xffffff;
                        c->registers[DSP_REG_A2 + src] = value >> 48;
                        if (form) c->registers[controls[form - 1]] = control;
                        uint32_t expected[DSP_REG_MAX];
                        memcpy(expected, c->registers, sizeof(expected));
                        expected[DSP_REG_A0 + dst] = result & 0xffffff;
                        expected[DSP_REG_A1 + dst] = (result >> 24) & 0xffffff;
                        expected[DSP_REG_A2 + dst] = result >> 48;
                        expected[DSP_REG_SR] = status;
                        if (!engine) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        if (c->pc != (form ? 1 : 2) || c->cycle_count != 2 ||
                            memcmp(c->registers, expected, sizeof(expected))) {
                            fprintf(stderr, "EXTRACT engine=%u SA=%u form=%u width=%u offset=%u src=%u dst=%u SR=%x/%x\n",
                                    engine, short_words, form, width, offset, src, dst,
                                    c->registers[DSP_REG_SR], status);
                            exit(1);
                        }
                    }
                    if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                    cases++;
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned form = 0; form < 7; form++) {
        for (unsigned src = 0; src < 2; src++) {
            for (unsigned dst = 0; dst < 2; dst++) {
                uint32_t op = (form ? 0x0c1a00 | ((form + 1) << 1) : 0x0c1800) | (src << 4) | dst;
                for (unsigned seed = 0; seed < 8; seed++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned irq = 0; irq < 2; irq++)
                            check(a, b, op, 0x018018, seed | 0x10000 | 0x1000000 | contexts[ctx], mode, irq);
                    }
                }
            }
        }
    }
}

static void check_count_leading_bits(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t profiles[] = {0, 0xff, 1, 0x10, 0x20, 0x40, 0x80, 0x310000};
    for (unsigned short_words = 0; short_words < 2; short_words++) {
        unsigned width = short_words ? 40 : 56;
        uint64_t mask = (UINT64_C(1) << width) - 1;
        for (unsigned run = 1; run <= width; run++) {
            for (unsigned sign = 0; sign < 2; sign++) {
                for (unsigned tail = 0; tail < 2; tail++) {
                    /* Construct a known run, then its first opposite bit.
                     * Lower bits cannot affect the closed-form expectation. */
                    uint64_t active = run == width ? 0 : UINT64_C(1) << (width - run - 1);
                    if (tail && active) active |= active - 1;
                    if (sign) active ^= mask;
                    int result = active ? 9 - (int)run : 0;
                    uint64_t value = short_words ? ((active >> 16) << 32) | ((active & 0xffff) << 8) : active;
                    if (short_words && tail) value |= UINT64_C(0x000000ff0000ff);
                    for (unsigned src = 0; src < 2; src++) {
                        for (unsigned dst = 0; dst < 2; dst++) {
                            uint32_t op = 0x0c1e00 | (src << 1) | dst;
                            for (unsigned profile = 0; profile < ARRAY_SIZE(profiles); profile++) {
                                Machine *machines[] = {a, b};
                                dspjit_test_reset_fallback_count();
                                for (unsigned engine = 0; engine < 2; engine++) {
                                    Machine *m = machines[engine];
                                    prepare(m, op, 0, 1, mode, false);
                                    dsp_core_t *c = m->dsp->backend;
                                    c->registers[DSP_REG_SR] = profiles[profile] | (mode << DSP_SR_S0) |
                                        (short_words << DSP_SR_SA);
                                    c->registers[DSP_REG_A0 + src] = value & 0xffffff;
                                    c->registers[DSP_REG_A1 + src] = (value >> 24) & 0xffffff;
                                    c->registers[DSP_REG_A2 + src] = value >> 48;
                                    uint32_t expected[DSP_REG_MAX];
                                    memcpy(expected, c->registers, sizeof(expected));
                                    expected[DSP_REG_A0 + dst] = 0;
                                    expected[DSP_REG_A1 + dst] = (uint32_t)result & 0xffffff;
                                    expected[DSP_REG_A2 + dst] = result < 0 ? 0xff : 0;
                                    expected[DSP_REG_SR] = (expected[DSP_REG_SR] & ~0xeu) |
                                        (result < 0 ? 8 : 0) | (result == 0 ? 4 : 0);
                                    if (!engine) {
                                        m->dsp->ops->step(m->dsp);
                                        c->cycle_count += c->instr_cycle;
                                    } else m->dsp->ops->run(m->dsp, 1);
                                    if (c->pc != 1 || c->cycle_count != 2 ||
                                        memcmp(c->registers, expected, sizeof(expected))) {
                                        fprintf(stderr, "CLB engine=%u SA=%u run=%u sign=%u tail=%u src=%u dst=%u MSP=%x/%x SR=%x/%x\n",
                                                engine, short_words, run, sign, tail, src, dst,
                                                c->registers[DSP_REG_A1 + dst], expected[DSP_REG_A1 + dst],
                                                c->registers[DSP_REG_SR], expected[DSP_REG_SR]);
                                        exit(1);
                                    }
                                }
                                if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                                cases++;
                            }
                        }
                    }
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned src = 0; src < 2; src++) {
        for (unsigned dst = 0; dst < 2; dst++) {
            for (unsigned seed = 0; seed < 16; seed++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned irq = 0; irq < 2; irq++)
                        check(a, b, 0x0c1e00 | (src << 1) | dst, 0,
                              seed | 0x10000 | 0x1000000 | contexts[ctx], mode, irq);
                }
            }
        }
    }
}

static void check_register_arithmetic_shifts(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t values[] = {
        0, 1, 0xFFFFFFFFFFFFFF,
        0x7FFFFFFFFFFFFF, 0x80000000000000, 0x80000000000001,
        0x00800000800000, 0xFF000000FFFFFF
    };
    static const uint32_t profiles[] = {0, 0x100FF};
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    Machine *machines[] = {a, b};
    static const unsigned controls[] = {DSP_REG_A1, DSP_REG_B1, DSP_REG_X0,
                                       DSP_REG_X1, DSP_REG_Y0, DSP_REG_Y1};
    for (unsigned control = 0; control < ARRAY_SIZE(controls); control++)
    for (unsigned right = 0; right < 2; right++) {
        for (unsigned shift = 0; shift < 64; shift++) {
            for (unsigned src = 0; src < 2; src++) {
                for (unsigned dst = 0; dst < 2; dst++) {
                    uint32_t op = (right ? 0x0C1E60 : 0x0C1E40) |
                        (src << 4) | ((control + 2) << 1) | dst;
                    for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                        uint64_t value = values[v];
                        if (controls[control] == DSP_REG_A1 + src)
                            value = (value & ~(UINT64_C(63) << 24)) | ((uint64_t)shift << 24);
                        uint64_t result = value;
                        unsigned carry = 0, overflow = 0;
                        /* Independent bit-at-a-time oracle: overflow remembers
                         * every sign transition, not just the final sign. */
                        for (unsigned bit = 0; bit < shift; bit++) {
                            if (right) {
                                carry = result & 1;
                                result = (result >> 1) | (result & UINT64_C(0x80000000000000));
                            } else {
                                uint64_t next = (result << 1) & mask;
                                carry = result >> 55;
                                overflow |= ((result ^ next) >> 55) != 0;
                                result = next;
                            }
                        }
                        for (unsigned f = 0; f < ARRAY_SIZE(profiles); f++) {
                            uint32_t sr = (profiles[f] & ~((3u << DSP_SR_S0) | (1u << DSP_SR_LF))) |
                                (mode << DSP_SR_S0);
                            uint32_t expected = (sr & 0x1FFFF & ~0x3F) | carry |
                                (overflow << DSP_SR_V) | (overflow << DSP_SR_L);
                            if (mode != 3) {
                                unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                                uint64_t upper = result >> bit;
                                unsigned pair = (result >> (bit - 1)) & 3;
                                expected |= ((upper != 0 && upper != (mask >> bit)) << DSP_SR_E) |
                                    ((pair == 0 || pair == 3) << DSP_SR_U) |
                                    ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                            }
                            dspjit_test_reset_fallback_count();
                            for (unsigned engine = 0; engine < 2; engine++) {
                                Machine *m = machines[engine];
                                prepare(m, op, 0, 1, mode, false);
                                dsp_core_t *c = m->dsp->backend;
                                c->registers[DSP_REG_SR] = sr;
                                c->registers[DSP_REG_A0 + src] = value & 0xFFFFFF;
                                c->registers[DSP_REG_A1 + src] = (value >> 24) & 0xFFFFFF;
                                c->registers[DSP_REG_A2 + src] = value >> 48;
                                c->registers[controls[control]] = controls[control] == DSP_REG_A1 + src ?
                                    (value >> 24) & 0xffffff : 0xa50000 | shift;
                                uint32_t registers[DSP_REG_MAX];
                                memcpy(registers, c->registers, sizeof(registers));
                                registers[DSP_REG_A0 + dst] = result & 0xffffff;
                                registers[DSP_REG_A1 + dst] = (result >> 24) & 0xffffff;
                                registers[DSP_REG_A2 + dst] = result >> 48;
                                registers[DSP_REG_SR] = expected;
                                if (engine == 0) {
                                    m->dsp->ops->step(m->dsp);
                                    c->cycle_count += c->instr_cycle;
                                } else {
                                    m->dsp->ops->run(m->dsp, 1);
                                }
                                uint64_t got = c->registers[DSP_REG_A0 + dst] |
                                    ((uint64_t)c->registers[DSP_REG_A1 + dst] << 24) |
                                    ((uint64_t)c->registers[DSP_REG_A2 + dst] << 48);
                                if (got != result || c->registers[DSP_REG_SR] != expected ||
                                    memcmp(registers, c->registers, sizeof(registers)) || c->pc != 1 || c->cycle_count != 2) {
                                    fprintf(stderr, "register shift oracle: engine=%u op=%06x value=%llx result=%llx/%llx SR=%x/%x\n",
                                            engine, op, (unsigned long long)value,
                                            (unsigned long long)got, (unsigned long long)result,
                                            c->registers[DSP_REG_SR], expected);
                                    exit(1);
                                }
                            }
                            assert(!dspjit_test_fallback_count());
                            assert(compare_machines(a, b) == 0);
                            cases++;
                        }
                    }
                }
            }
        }
    }
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
    for (unsigned control = 0; control < ARRAY_SIZE(controls); control++)
    for (unsigned right = 0; right < 2; right++) {
        static const unsigned seed_profiles[] = {0, 56, 63};
        for (unsigned index = 0; index < ARRAY_SIZE(seed_profiles); index++) {
            unsigned profile = seed_profiles[index];
            for (unsigned src = 0; src < 2; src++) {
                for (unsigned dst = 0; dst < 2; dst++) {
                    for (unsigned seed = 0; seed < 4; seed++) {
                        for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                            for (unsigned irq = 0; irq < 2; irq++) {
                                check(a, b, (right ? 0x0C1E60 : 0x0C1E40) |
                                      (src << 4) | ((control + 2) << 1) | dst, 0,
                                      seed | profile | 0x10000 | 0x1000000 | 0x400000 | contexts[ctx], mode, irq);
                            }
                        }
                    }
                }
            }
        }
    }
}

static void check_signed_right_operations(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t values[] = {
        0xFFFFFFFFFFFFFF, 0, 1, 2, 0xFFFFFF, 0x1000000,
        0x7FFFFFFFFFFFFF, 0x80000000000000, 0x80000000000001,
        0x00800000800000, 0x007FFFFF123456, 0xFF000000FFFFFF
    };
    static const uint32_t profiles[] = {0, 0xFF, 0x100FF, 0x2080};
    static const uint32_t opcodes[] = {0x22, 0x02, 0x06}; /* ASR, ADDR, SUBR */
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    const uint64_t sign = UINT64_C(0x80000000000000);
    Machine *machines[] = {a, b};
    for (unsigned op = 0; op < ARRAY_SIZE(opcodes); op++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                for (unsigned other = 0; other < (op ? ARRAY_SIZE(values) : 1); other++) {
                    uint64_t value = values[v], source = values[other];
                    uint64_t half = (value >> 1) | (value & sign);
                    uint64_t result = op == 0 ? half :
                        op == 1 ? (half + source) & mask : (half - source) & mask;
                    bool overflow = op == 1 ? (~(half ^ source) & (half ^ result) & sign) != 0 :
                        op == 2 ? ((half ^ source) & (half ^ result) & sign) != 0 : false;
                    unsigned carry = (value & 1) | (op == 1 ? half + source > mask :
                                                    op == 2 ? half < source : false);
                    for (unsigned f = 0; f < ARRAY_SIZE(profiles); f++) {
                        uint32_t sr = profiles[f] | (mode << DSP_SR_S0);
                        uint32_t expected = (sr & 0x1FFFF & ~0x3F) | carry |
                            (overflow << DSP_SR_V) | (overflow << DSP_SR_L);
                        if (mode != 3) {
                            unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                            uint64_t upper = result >> bit;
                            unsigned pair = (result >> (bit - 1)) & 3;
                            expected |= ((upper != 0 && upper != (mask >> bit)) << DSP_SR_E) |
                                ((pair == 0 || pair == 3) << DSP_SR_U) |
                                ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                        }
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, 0x200000 | opcodes[op] | (d << 3), 0, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->registers[DSP_REG_SR] = sr;
                            c->registers[DSP_REG_A0 + d] = value & 0xFFFFFF;
                            c->registers[DSP_REG_A1 + d] = (value >> 24) & 0xFFFFFF;
                            c->registers[DSP_REG_A2 + d] = value >> 48;
                            c->registers[DSP_REG_A0 + (d ^ 1)] = source & 0xFFFFFF;
                            c->registers[DSP_REG_A1 + (d ^ 1)] = (source >> 24) & 0xFFFFFF;
                            c->registers[DSP_REG_A2 + (d ^ 1)] = source >> 48;
                            if (engine == 0) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            uint64_t got = c->registers[DSP_REG_A0 + d] |
                                ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                                ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                            if (got != result || c->registers[DSP_REG_SR] != expected) {
                                fprintf(stderr, "signed right oracle: engine=%u op=%x value=%llx source=%llx result=%llx/%llx SR=%x/%x\n",
                                        engine, opcodes[op], (unsigned long long)value, (unsigned long long)source,
                                        (unsigned long long)got, (unsigned long long)result,
                                        c->registers[DSP_REG_SR], expected);
                                exit(1);
                            }
                        }
                        assert(!dspjit_test_fallback_count());
                        assert(compare_machines(a, b) == 0);
                        cases++;
                    }
                }
            }
        }
    }
}

static void check_left_shift_operations(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t values[] = {
        0xFFFFFFFFFFFFFF, 0, 1, 2, 0xFFFFFF, 0x1000000,
        0x7FFFFFFFFFFFFF, 0x80000000000000, 0x80000000000001,
        0x00800000800000, 0x007FFFFF123456, 0xFF000000FFFFFF
    };
    static const uint32_t profiles[] = {0, 0xFF, 0x100FF, 0x2080};
    static const uint32_t opcodes[] = {0x32, 0x12, 0x16}; /* ASL, ADDL, SUBL */
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    const uint64_t sign = UINT64_C(0x80000000000000);
    Machine *machines[] = {a, b};
    for (unsigned op = 0; op < ARRAY_SIZE(opcodes); op++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                for (unsigned other = 0; other < (op ? ARRAY_SIZE(values) : 1); other++) {
                    uint64_t value = values[v], source = values[other];
                    uint64_t shifted = (value << 1) & mask;
                    uint64_t result = op == 0 ? shifted :
                        op == 1 ? (shifted + source) & mask : (shifted - source) & mask;
                    bool overflow = ((value ^ shifted) & sign) != 0;
                    overflow |= op == 1 ? (~(shifted ^ source) & (shifted ^ result) & sign) != 0 :
                        op == 2 ? ((shifted ^ source) & (shifted ^ result) & sign) != 0 : false;
                    unsigned carry = (value >> 55) | (op == 1 ? shifted + source > mask :
                                                    op == 2 ? shifted < source : false);
                    for (unsigned f = 0; f < ARRAY_SIZE(profiles); f++) {
                        uint32_t sr = profiles[f] | (mode << DSP_SR_S0);
                        uint32_t expected = (sr & 0x1FFFF & ~0x3F) | carry |
                            (overflow << DSP_SR_V) | (overflow << DSP_SR_L);
                        if (mode != 3) {
                            unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                            uint64_t upper = result >> bit;
                            unsigned pair = (result >> (bit - 1)) & 3;
                            expected |= ((upper != 0 && upper != (mask >> bit)) << DSP_SR_E) |
                                ((pair == 0 || pair == 3) << DSP_SR_U) |
                                ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                        }
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, 0x200000 | opcodes[op] | (d << 3), 0, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->registers[DSP_REG_SR] = sr;
                            c->registers[DSP_REG_A0 + d] = value & 0xFFFFFF;
                            c->registers[DSP_REG_A1 + d] = (value >> 24) & 0xFFFFFF;
                            c->registers[DSP_REG_A2 + d] = value >> 48;
                            c->registers[DSP_REG_A0 + (d ^ 1)] = source & 0xFFFFFF;
                            c->registers[DSP_REG_A1 + (d ^ 1)] = (source >> 24) & 0xFFFFFF;
                            c->registers[DSP_REG_A2 + (d ^ 1)] = source >> 48;
                            if (engine == 0) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            uint64_t got = c->registers[DSP_REG_A0 + d] |
                                ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                                ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                            if (got != result || c->registers[DSP_REG_SR] != expected) {
                                fprintf(stderr, "left shift oracle: engine=%u op=%x value=%llx source=%llx result=%llx/%llx SR=%x/%x\n",
                                        engine, opcodes[op], (unsigned long long)value, (unsigned long long)source,
                                        (unsigned long long)got, (unsigned long long)result,
                                        c->registers[DSP_REG_SR], expected);
                                exit(1);
                            }
                        }
                        assert(!dspjit_test_fallback_count());
                        assert(compare_machines(a, b) == 0);
                        cases++;
                    }
                }
            }
        }
    }
}

static void check_call_chains(Machine *a, Machine *b)
{
    static const uint32_t program[] = {0x0D0003, 0x200040, 0x0C0000, 0x200048, 0x00000C};
    static const unsigned budgets[] = {1024, 1, 2, 3, 31, 32, 63, 64, 127, 1000};
    Machine *machines[] = {a, b};
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            Machine *m = machines[i];
            prepare(m, program[0], 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            c->registers[DSP_REG_LA] = 0xFFF;
            for (unsigned pc = 0; pc < ARRAY_SIZE(program); pc++) {
                m->dsp->ops->write_memory(m->dsp, 'P', pc, program[pc]);
            }
        }
        for (unsigned pass = 0; pass < 4; pass++) {
            for (unsigned n = 0; n < ARRAY_SIZE(budgets); n++) {
                dspjit_test_reset_fallback_count();
                dspjit_test_reset_entry_count();
                a->dsp->ops->run(a->dsp, budgets[n]);
                b->dsp->ops->run(b->dsp, budgets[n]);
                assert(!dspjit_test_fallback_count());
                assert(compare_machines(a, b) == 0);
                if (pass > 0 && budgets[n] >= 1000) {
                    assert(dspjit_test_entry_count() == 1);
                }
                cases++;
            }
        }
    }
}

static void check_loop_cache_identity(Machine *a, Machine *b)
{
    prepare(a, 0x200000, 0, 1, 0, false);
    prepare(b, 0x200000, 0, 1, 0, false);
    Machine *machines[] = {a, b};
    for (unsigned n = 0; n < 64; n++) {
        unsigned mode = (n >> 1) & 3;
        bool loop = (n & 1) != 0;
        if (n == 32) {
            /* All eight identities are warm: a changed P word must drop
             * every variant, not just the four scaling-only entries. */
            for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                machines[i]->dsp->ops->write_memory(machines[i]->dsp, 'P', 0, 0x200040);
            }
        }
        if (n == 48) {
            for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                machines[i]->dsp->ops->invalidate_opcache(machines[i]->dsp);
            }
        }
        dspjit_test_reset_fallback_count();
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            Machine *m = machines[i];
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0;
            m->dsp->save_cycles = 0; /* one fresh instruction budget */
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) |
                (loop ? 1 << DSP_SR_LF : 0);
            c->registers[DSP_REG_LA] = 0;
            c->registers[DSP_REG_LC] = 2;
            c->registers[DSP_REG_SSH] = 0;
            if (i == 0) {
                m->dsp->ops->step(m->dsp);
                c->cycle_count += c->instr_cycle;
            } else {
                m->dsp->ops->run(m->dsp, 1);
            }
            assert(c->pc == (loop ? 0u : 1u));
            if (c->registers[DSP_REG_LC] != (loop ? 1u : 2u)) {
                fprintf(stderr, "loop reuse n=%u engine=%u loop=%u lc=%u sr=%x pc=%u\n", n, i, loop, c->registers[DSP_REG_LC], c->registers[DSP_REG_SR], c->pc);
                exit(1);
            }
        }
        assert(!dspjit_test_fallback_count());
        assert(compare_machines(a, b) == 0);
        cases++;
    }
}

static void check_macr_rounding(Machine *a, Machine *b)
{
    Machine *machines[] = { a, b };
    dspjit_test_reset_fallback_count();
    for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
        Machine *m = machines[i];
        prepare(m, 0x2000EB, 0, 1, 0, false);
        dsp_core_t *c = m->dsp->backend;
        c->registers[DSP_REG_SR] = 0;
        c->registers[DSP_REG_X1] = 0x400000;
        c->registers[DSP_REG_Y0] = 0x400000;
        c->registers[DSP_REG_B2] = c->registers[DSP_REG_B1] = 0;
        c->registers[DSP_REG_B0] = 0x800001;
        if (i == 0) {
            m->dsp->ops->step(m->dsp);
            c->cycle_count += c->instr_cycle;
        } else {
            m->dsp->ops->run(m->dsp, 1);
        }
        /* 2*(0x400000*0x400000)+0x800001 rounds above the tie. */
        if (c->registers[DSP_REG_B2] != 0 ||
            c->registers[DSP_REG_B1] != 0x200001 ||
            c->registers[DSP_REG_B0] != 0) {
            fprintf(stderr, "MACR rounding regression in %s\n",
                    i == 0 ? "interpreter" : "JIT");
            exit(1);
        }
    }
    assert(dspjit_test_fallback_count() == 0);
    assert(compare_machines(a, b) == 0);
    cases++;
}

static void check_rotate_carry(Machine *a, Machine *b)
{
    static const uint32_t words[] = { 0, 1, 0x800000, 0xFFFFFF };
    for (unsigned d = 0; d < 2; d++) {
        for (unsigned left = 0; left < 2; left++) {
            for (unsigned carry = 0; carry < 2; carry++) {
                for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                    uint32_t value = words[w];
                    uint32_t result = left ? ((value << 1) | carry) & 0xFFFFFF :
                                            (value >> 1) | (carry << 23);
                    uint32_t out_c = left ? value >> 23 : value & 1;
                    uint32_t sr = (1 << DSP_SR_E) | (1 << DSP_SR_U) | (1 << DSP_SR_L);
                    uint32_t expected_sr = sr | out_c |
                        ((result >> 23) << DSP_SR_N) | ((result == 0) << DSP_SR_Z);
                    Machine *machines[] = { a, b };
                    dspjit_test_reset_fallback_count();
                    for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                        Machine *m = machines[i];
                        prepare(m, 0x200027 | (left << 4) | (d << 3), 0, 1, 0, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->registers[DSP_REG_SR] = sr | carry | (1 << DSP_SR_V);
                        c->registers[DSP_REG_A0 + d] = 0x123456;
                        c->registers[DSP_REG_A1 + d] = value;
                        c->registers[DSP_REG_A2 + d] = 0xAB;
                        if (i == 0) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else {
                            m->dsp->ops->run(m->dsp, 1);
                        }
                        if (c->registers[DSP_REG_A1 + d] != result ||
                            c->registers[DSP_REG_A0 + d] != 0x123456 ||
                            c->registers[DSP_REG_A2 + d] != 0xAB ||
                            c->registers[DSP_REG_SR] != expected_sr) {
                            fprintf(stderr, "rotate-through-carry regression: engine=%u left=%u d=%u carry=%u word=%06x\n",
                                    i, left, d, carry, value);
                            exit(1);
                        }
                    }
                    assert(dspjit_test_fallback_count() == 0);
                    assert(compare_machines(a, b) == 0);
                    cases++;
                }
            }
        }
    }
}

static void check_max_transfer(Machine *a, Machine *b)
{
    static const uint64_t values[] = {
        0, 1, 0xFFFFFFFFFFFFFF, 0x7FFFFFFFFFFFFF,
        0x80000000000000, 0x123456789ABCDE,
        0xFEDCBA98765432, 0x80000000000001
    };
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned carry = 0; carry < 2; carry++) {
            for (unsigned ai = 0; ai < ARRAY_SIZE(values); ai++) {
                for (unsigned bi = 0; bi < ARRAY_SIZE(values); bi++) {
                    uint64_t va = values[ai], vb = values[bi];
                    /* MAX tests B-A in 56 bits, including wraparound. C is
                     * cleared on transfer (DSP56300FM 13-106). */
                    uint64_t diff = (vb - va) & 0xFFFFFFFFFFFFFF;
                    bool transfer = diff == 0 || (diff & 0x80000000000000);
                    uint64_t expected_b = transfer ? va : vb;
                    uint32_t sr = 0xFE | (mode << DSP_SR_S0);
                    Machine *machines[] = { a, b };
                    dspjit_test_reset_fallback_count();
                    for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                        Machine *m = machines[i];
                        prepare(m, 0x20001D, 0, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->registers[DSP_REG_SR] = sr | carry;
                        for (unsigned d = 0; d < 2; d++) {
                            uint64_t v = d == 0 ? va : vb;
                            c->registers[DSP_REG_A0 + d] = v & 0xFFFFFF;
                            c->registers[DSP_REG_A1 + d] = (v >> 24) & 0xFFFFFF;
                            c->registers[DSP_REG_A2 + d] = v >> 48;
                        }
                        if (i == 0) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else {
                            m->dsp->ops->run(m->dsp, 1);
                        }
                        uint64_t actual_a = ((uint64_t)c->registers[DSP_REG_A2] << 48) |
                            ((uint64_t)c->registers[DSP_REG_A1] << 24) | c->registers[DSP_REG_A0];
                        uint64_t actual_b = ((uint64_t)c->registers[DSP_REG_B2] << 48) |
                            ((uint64_t)c->registers[DSP_REG_B1] << 24) | c->registers[DSP_REG_B0];
                        if (actual_a != va || actual_b != expected_b ||
                            c->registers[DSP_REG_SR] != (sr | !transfer)) {
                            fprintf(stderr, "MAX regression: engine=%u a=%014llx b=%014llx mode=%u carry=%u\n",
                                    i, (unsigned long long)va, (unsigned long long)vb, mode, carry);
                            exit(1);
                        }
                    }
                    assert(dspjit_test_fallback_count() == 0);
                    assert(compare_machines(a, b) == 0);
                    cases++;
                }
            }
        }
    }
}

static void check_tcc(Machine *a, Machine *b)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned cc = 0; cc < 16; cc++) {
            for (unsigned pair = 0; pair < 16; pair++) {
                if (pair >= 2 && pair < 8) {
                    continue; /* reserved accumulator selector */
                }
                for (unsigned sr = 0; sr < 256; sr++) {
                    check(a, b, 0x020000 | (cc << 12) | (pair << 3),
                          0, 0x20000 | sr, mode, false);
                }
                for (unsigned src = 0; src < 8; src++) {
                    for (unsigned dst = 0; dst < 8; dst++) {
                        for (unsigned sr = 0; sr < 2; sr++) {
                            uint32_t op = 0x030000 | (cc << 12) |
                                          (src << 8) | (pair << 3) | dst;
                            check(a, b, op, 0, 0x20000 | (sr ? 255 : 0), mode, false);
                        }
                    }
                }
                /* Complete the transfer at a DO boundary as well. */
                check(a, b, 0x020000 | (cc << 12) | (pair << 3),
                      0, 0x60001, mode, false);
            }
            for (unsigned src = 0; src < 8; src++) {
                for (unsigned dst = 0; dst < 8; dst++) {
                    check(a, b, 0x020800 | (cc << 12) | (src << 8) | dst,
                          0, 0x20055, mode, false);
                }
            }
        }
    }
}

static void check_data_write_invalidation(Machine *a, Machine *b)
{
    Machine *machines[] = {a, b};
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            prepare(machines[i], 0x0140CA, 0x800000, 1, mode, false);
        }
        a->dsp->ops->run(a->dsp, 1);
        b->dsp->ops->run(b->dsp, 1);
        assert(compare_machines(a, b) == 0);
        uint64_t scans = dspjit_test_invalidation_scans();
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            machines[i]->dsp->ops->write_memory(machines[i]->dsp, 'P', DSP_PRAM_SIZE - 2, 0x654321);
        }
        assert(dspjit_test_invalidation_scans() == scans);
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            Machine *m = machines[i];
            dsp_core_t *c = m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp, 'P', 1, 1);
            c->pc = 0;
            m->dsp->save_cycles = 0;
        }
        assert(dspjit_test_invalidation_scans() == scans + 1);
        a->dsp->ops->run(a->dsp, 1);
        b->dsp->ops->run(b->dsp, 1);
        assert(compare_machines(a, b) == 0);
        cases += 2;
    }
}

static void check_hot_control_registers(Machine *a, Machine *b)
{
    static const uint32_t bits[] = {0x0AC040, 0x0AC060, 0x0BC040};
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned seed = 0; seed < 16; seed++) {
            for (unsigned op = 0; op < ARRAY_SIZE(bits); op++) {
                for (unsigned bit = 16; bit < 32; bit++) {
                    check(a, b, bits[op] | (DSP_REG_SR << 8) | bit, 0,
                          seed | 0x1000000 | (seed & 1 ? 0x40000 : 0), mode, false);
                }
            }
            for (unsigned reg = DSP_REG_M0; reg <= DSP_REG_M7; reg++) {
                for (unsigned ea = 0; ea < 64; ea++) {
                    if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) continue;
                    check(a, b, 0x05C020 | (ea << 8) | reg, 0x30, seed, mode, false);
                }
            }
        }
    }
}

static void check_program_memory_reads(Machine *a, Machine *b)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_M7; reg++) {
            for (unsigned ea = 0; ea < 64; ea++) {
                if ((ea >> 3) == 6 && (ea & 7) != 0) continue;
                for (unsigned seed = 0; seed < 4; seed++) {
                    check(a, b, 0x07C080 | (ea << 8) | reg, 0x30,
                          seed | 0x10000 | 0x8000000, mode, false);
                }
            }
        }
    }
}

static void check_status_restore_chains(Machine *a, Machine *b)
{
    static const unsigned budgets[] = {1, 2, 3, 7, 31, 63, 127, 1000};
    static const uint32_t program[] = {0x200040, 0x04C4B9, 0x200048, 0x0C0000};
    Machine *machines[] = {a, b};
    for (unsigned before = 0; before < 8; before++) {
        for (unsigned after = 0; after < 8; after++) {
            for (unsigned flags = 0; flags < 16; flags++) {
                for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                    Machine *m = machines[i];
                    prepare(m, program[0], 0, 1, before & 3, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->registers[DSP_REG_SR] = ((before & 3) << DSP_SR_S0) |
                        (before & 4 ? 1 << DSP_SR_LF : 0);
                    c->registers[DSP_REG_X0] = ((after & 3) << DSP_SR_S0) |
                        (after & 4 ? 1 << DSP_SR_LF : 0) | flags | 0xF00000;
                    c->registers[DSP_REG_LA] = 0xFFF;
                    for (unsigned pc = 0; pc < ARRAY_SIZE(program); pc++) {
                        m->dsp->ops->write_memory(m->dsp, 'P', pc, program[pc]);
                    }
                }
                for (unsigned n = 0; n < ARRAY_SIZE(budgets); n++) {
                    dspjit_test_reset_fallback_count();
                    a->dsp->ops->run(a->dsp, budgets[n]);
                    b->dsp->ops->run(b->dsp, budgets[n]);
                    assert(!dspjit_test_fallback_count());
                    assert(compare_machines(a, b) == 0);
                    cases++;
                }
            }
        }
    }
}

static void check_movec(Machine *a, Machine *b)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned r1 = DSP_REG_M0; r1 <= DSP_REG_SR; r1++) {
            if (r1 > DSP_REG_M7 && r1 != DSP_REG_SR) {
                continue;
            }
            for (unsigned r2 = DSP_REG_X0; r2 <= DSP_REG_M7; r2++) {
                for (unsigned dir = 0; dir < 2; dir++) {
                    for (unsigned seed = 0; seed < 16; seed++) {
                        check(a, b, 0x0440A0 | (dir << 15) | (r2 << 8) | r1,
                              0, seed, mode, false);
                        if (dir && r1 == DSP_REG_SR) {
                            check(a, b, 0x0440A0 | (dir << 15) | (r2 << 8) | r1,
                                  0, seed | 0x40000, mode, false);
                        }
                    }
                }
            }
        }
    }
}

/* Manual 13-68/OR: unsigned short source, only A1/B1 changes;
 * N/Z follow the 24-bit result, V clears, other CCR bits are preserved. */
static void check_immediate_logic(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t values[] = {0, 1, 31, 63, 0x7FFFFF, 0x800000, 0xFFFFFF, 0x123456};
    static const uint32_t flags[] = {0, 0xFF, 0x55, 0xAA};
    for (unsigned exclusive = 0; exclusive < 2; exclusive++) {
        for (unsigned long_form = 0; long_form < 2; long_form++) {
            for (unsigned d = 0; d < 2; d++) {
                unsigned sources = long_form ? ARRAY_SIZE(values) : 64;
                for (unsigned i = 0; i < sources; i++) {
                    uint32_t src = long_form ? values[i] : i;
                    uint32_t op = (long_form ? 0x0140C2 : 0x014082 | (src << 8)) |
                        exclusive | (d << 3);
                    for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                        for (unsigned f = 0; f < ARRAY_SIZE(flags); f++) {
                            for (unsigned repeated = 0; repeated < 2; repeated++) {
                                uint32_t result = exclusive ? values[v] ^ src : values[v] | src;
                                if (repeated && exclusive) result = values[v];
                                uint32_t sr = (mode << DSP_SR_S0) | flags[f];
                                uint32_t expected = (sr & ~0xEu) |
                                    ((result >> 23) << DSP_SR_N) | ((result == 0) << DSP_SR_Z);
                                Machine *machines[] = {a, b};
                                dspjit_test_reset_fallback_count();
                                for (unsigned engine = 0; engine < 2; engine++) {
                                    Machine *m = machines[engine];
                                    prepare(m, op, src, 1, mode, false);
                                    dsp_core_t *c = m->dsp->backend;
                                    c->registers[DSP_REG_SR] = sr;
                                    c->registers[DSP_REG_A0 + d] = 0x123456;
                                    c->registers[DSP_REG_A1 + d] = values[v];
                                    c->registers[DSP_REG_A2 + d] = 0xAB;
                                    if (repeated) {
                                        uint32_t program[] = {0x0602A0, op, src, 0x08F484, 1};
                                        if (!long_form) {
                                            program[2] = 0x08F484;
                                            program[3] = 1;
                                        }
                                        for (unsigned pc = 0; pc < ARRAY_SIZE(program); pc++)
                                            m->dsp->ops->write_memory(m->dsp, 'P', pc, program[pc]);
                                        assert(run_frame(m, 100000, engine != 0) == 0);
                                    } else if (engine == 0) {
                                        m->dsp->ops->step(m->dsp);
                                        c->cycle_count += c->instr_cycle;
                                    } else m->dsp->ops->run(m->dsp, 1);
                                    if (c->registers[DSP_REG_A1 + d] != result ||
                                        c->registers[DSP_REG_A0 + d] != 0x123456 ||
                                        c->registers[DSP_REG_A2 + d] != 0xAB ||
                                        c->registers[DSP_REG_SR] != expected) {
                                        fprintf(stderr, "Immediate logic engine=%u xor=%u long=%u d=%u src=%x old=%x rep=%u result=%x/%x sr=%x/%x\n",
                                                engine, exclusive, long_form, d, src, values[v], repeated,
                                                c->registers[DSP_REG_A1 + d], result,
                                                c->registers[DSP_REG_SR], expected);
                                        exit(1);
                                    }
                                }
                                assert(!dspjit_test_fallback_count());
                                assert(compare_machines(a, b) == 0);
                                cases++;
                            }
                        }
                    }
                }
            }
        }
    }
}

/* Walk one bit at a time, independently of either engine's shift helpers. */
static void check_logical_shift_immediates(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t words[] = {0, 1, 2, 0x800000, 0xFFFFFF, 0x7FFFFF, 0x123456, 0x800001};
    static const uint32_t flags[] = {0, 0xFF, 0x55, 0xAA};
    for (unsigned right = 0; right < 2; right++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned shift = 0; shift < 32; shift++) {
                uint32_t op = (right ? 0x0C1EC0 : 0x0C1E80) | (shift << 1) | d;
                for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                    for (unsigned f = 0; f < ARRAY_SIZE(flags); f++) {
                        for (unsigned repeated = 0; repeated < 2; repeated++) {
                            uint32_t result = words[w], carry = 0;
                            for (unsigned iteration = 0; iteration <= repeated; iteration++) {
                                carry = 0;
                                for (unsigned bit = 0; bit < shift; bit++) {
                                    carry = right ? result & 1 : result >> 23;
                                    result = right ? result >> 1 : (result * 2) & 0xFFFFFF;
                                }
                            }
                            uint32_t sr = (mode << DSP_SR_S0) | flags[f];
                            uint32_t expected = (sr & ~0xFu) | carry |
                                ((result >> 23) << DSP_SR_N) | ((result == 0) << DSP_SR_Z);
                            Machine *machines[] = {a, b};
                            dspjit_test_reset_fallback_count();
                            for (unsigned engine = 0; engine < 2; engine++) {
                                Machine *m = machines[engine];
                                prepare(m, op, 0, 1, mode, false);
                                dsp_core_t *c = m->dsp->backend;
                                c->registers[DSP_REG_SR] = sr;
                                c->registers[DSP_REG_A0 + d] = 0x123456;
                                c->registers[DSP_REG_A1 + d] = words[w];
                                c->registers[DSP_REG_A2 + d] = 0xAB;
                                if (repeated) {
                                    uint32_t program[] = {0x0602A0, op, 0x08F484, 1};
                                    for (unsigned pc = 0; pc < ARRAY_SIZE(program); pc++)
                                        m->dsp->ops->write_memory(m->dsp, 'P', pc, program[pc]);
                                    assert(run_frame(m, 100000, engine != 0) == 0);
                                } else if (engine == 0) {
                                    m->dsp->ops->step(m->dsp);
                                    c->cycle_count += c->instr_cycle;
                                } else m->dsp->ops->run(m->dsp, 1);
                                if (c->registers[DSP_REG_A1 + d] != result ||
                                    c->registers[DSP_REG_A0 + d] != 0x123456 ||
                                    c->registers[DSP_REG_A2 + d] != 0xAB ||
                                    c->registers[DSP_REG_SR] != expected) {
                                    fprintf(stderr, "Logical shift engine=%u right=%u d=%u count=%u old=%x rep=%u result=%x/%x sr=%x/%x\n",
                                            engine, right, d, shift, words[w], repeated,
                                            c->registers[DSP_REG_A1 + d], result,
                                            c->registers[DSP_REG_SR], expected);
                                    exit(1);
                                }
                            }
                            assert(!dspjit_test_fallback_count());
                            assert(compare_machines(a, b) == 0);
                            cases++;
                        }
                    }
                }
            }
        }
    }
}

/* LRA adds the instruction's current PC, not the following PC or a
 * stale block-entry PC. Register writes retain the core's width rules. */
static void check_pc_relative_loads(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7FE};
    static const uint32_t displacements[] = {0, 1, 0x7FFF, 0x8000, 0x7FFFFF, 0x800000, 0xFFFFE0, 0xFFFFFF};
    static const uint32_t flags[] = {0, 0xFF, 0x100FF, 0x2080};
    for (unsigned form = 0; form < 9; form++) {
        for (unsigned dst = 0; dst < 32; dst++) {
            uint32_t op = form ? 0x04C000 | ((form - 1) << 8) | dst : 0x044040 | dst;
            for (unsigned p = 0; p < ARRAY_SIZE(pcs); p++) {
                for (unsigned x = 0; x < ARRAY_SIZE(displacements); x++) {
                    uint32_t value = (pcs[p] + displacements[x]) & 0xFFFFFF;
                    for (unsigned f = 0; f < ARRAY_SIZE(flags); f++) {
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, displacements[x], 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pcs[p];
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | flags[f];
                            c->registers[dst] = 0xABCDEF;
                            if (form) c->registers[DSP_REG_R0 + form - 1] = displacements[x];
                            for (unsigned i = 0; i < 2; i++) {
                                c->registers[DSP_REG_A0 + i] = 0x123456;
                                c->registers[DSP_REG_A1 + i] = 0x789ABC;
                                c->registers[DSP_REG_A2 + i] = 0xAB;
                            }
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            if (dst == DSP_REG_A || dst == DSP_REG_B) {
                                unsigned d = dst & 1;
                                expected[DSP_REG_A0 + d] = 0;
                                expected[DSP_REG_A1 + d] = value;
                                expected[DSP_REG_A2 + d] = value & 0x800000 ? 0xFF : 0;
                            } else {
                                uint32_t mask = dst < DSP_REG_X0 ? 0 :
                                    dst == DSP_REG_A2 || dst == DSP_REG_B2 ? 0xFF :
                                    dst >= DSP_REG_R0 ? 0xFFFF : 0xFFFFFF;
                                expected[dst] = value & mask;
                            }
                            m->dsp->ops->write_memory(m->dsp, 'P', pcs[p], op);
                            if (!form) m->dsp->ops->write_memory(m->dsp, 'P', pcs[p] + 1, displacements[x]);
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            if (memcmp(c->registers, expected, sizeof(expected)) ||
                                c->pc != pcs[p] + (form ? 1 : 2) || c->cycle_count != 2) {
                                fprintf(stderr, "LRA engine=%u form=%u dst=%u pc=%x disp=%x value=%x actual=%x sr=%x/%x\n",
                                        engine, form, dst, pcs[p], displacements[x], value,
                                        c->registers[dst], c->registers[DSP_REG_SR], expected[DSP_REG_SR]);
                                exit(1);
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) {
                            fputs("LRA state/fallback regression\n", stderr);
                            exit(1);
                        }
                        cases++;
                    }
                }
            }
        }
    }
}

static void check_logical_immediates(Machine *a, Machine *b)
{
    static const uint32_t words[] = {
        0, 1, 2, 0x800000, 0xFFFFFF, 0x7FFFFF, 0x123456, 0x800001
    };
    for (unsigned mode = 0; mode < 4; mode++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned shift = 0; shift < 32; shift++) {
                for (unsigned carry = 0; carry < 2; carry++) {
                    for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                        uint32_t word = words[w];
                        uint32_t sr = 0xFE | (mode << DSP_SR_S0) | carry;
                        uint32_t result = shift >= 24 ? 0 : (word << shift) & 0xFFFFFF;
                        unsigned c = shift && shift <= 24 ? (word >> (24 - shift)) & 1 : 0;
                        uint32_t expected_sr = (sr & ~0xF) | c |
                            ((result >> 23) << DSP_SR_N) | ((result == 0) << DSP_SR_Z);
                        Machine *machines[] = { a, b };
                        dspjit_test_reset_fallback_count();
                        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                            Machine *m = machines[i];
                            prepare(m, 0x0C1E80 | (shift << 1) | d, 0, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->registers[DSP_REG_SR] = sr;
                            c->registers[DSP_REG_A0 + d] = 0x123456;
                            c->registers[DSP_REG_A1 + d] = word;
                            c->registers[DSP_REG_A2 + d] = 0xAB;
                            if (i == 0) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else {
                                m->dsp->ops->run(m->dsp, 1);
                            }
                            if (c->registers[DSP_REG_A1 + d] != result ||
                                c->registers[DSP_REG_A0 + d] != 0x123456 ||
                                c->registers[DSP_REG_A2 + d] != 0xAB ||
                                c->registers[DSP_REG_SR] != expected_sr) {
                                fprintf(stderr, "LSL immediate regression: engine=%u shift=%u d=%u word=%06x\n",
                                        i, shift, d, word);
                                exit(1);
                            }
                        }
                        assert(dspjit_test_fallback_count() == 0);
                        assert(compare_machines(a, b) == 0);
                        cases++;
                    }
                }
            }
            for (unsigned seed = 0; seed < 64; seed++) {
                check(a, b, 0x014086 | (seed << 8) | (d << 3), 0, seed, mode, false);
                for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                    check(a, b, 0x0140C2 | (d << 3), words[w], seed, mode, false);
                }
            }
        }
    }
}

/* Independent arithmetic/flags oracle, including negative long immediates.
 * Do not use the interpreter's subtraction or CCR helpers here. */
static void check_compare_immediates(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t accum[] = {
        0, 1, 0xFFFFFF, 0x1000000, 0xFFFFFFFFFFFFFF,
        0x7FFFFFFFFFFFFF, 0x80000000000000, 0x80000000000001,
        0xFFFFFF00000000, 0x007FFFFF123456, 0x00800000800000, 0xFF000000FFFFFF
    };
    static const uint32_t words[] = {
        0, 1, 2, 31, 32, 63, 0xFFFF, 0x7FFFFE, 0x7FFFFF,
        0x800000, 0x800001, 0xFFFFFE, 0xFFFFFF
    };
    static const uint32_t status[] = {0, 0xFF, 0x100FF, 0x2080};
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    const uint64_t sign = UINT64_C(0x80000000000000);
    for (unsigned d = 0; d < 2; d++) {
        for (unsigned n = 0; n < ARRAY_SIZE(accum); n++) {
            for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                for (unsigned short_form = 0; short_form < 2; short_form++) {
                    if (short_form && words[w] > 63) continue;
                    uint32_t op = short_form ?
                        0x014085 | (words[w] << 8) | (d << 3) : 0x0140C5 | (d << 3);
                    uint64_t src = (uint64_t)words[w] << 24;
                    if (!short_form && (words[w] & 0x800000)) src |= UINT64_C(0xFF000000000000);
                    uint64_t dst = accum[n], result = (dst - src) & mask;
                    bool overflow = ((dst ^ src) & (dst ^ result) & sign) != 0;
                    for (unsigned f = 0; f < ARRAY_SIZE(status); f++) {
                        uint32_t sr = status[f] | (mode << DSP_SR_S0);
                        uint32_t expected = (sr & 0x1FFFF & ~0x3F) |
                            (dst < src) | (overflow << DSP_SR_V) |
                            (overflow << DSP_SR_L);
                        if (mode != 3) {
                            unsigned eb = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                            uint64_t upper = result >> eb;
                            bool extension = upper != 0 && upper != (mask >> eb);
                            bool unnormalized = ((result >> (eb - 1)) & 3) == 0 ||
                                                ((result >> (eb - 1)) & 3) == 3;
                            expected |= (extension << DSP_SR_E) | (unnormalized << DSP_SR_U) |
                                ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                        }
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, words[w], 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->registers[DSP_REG_SR] = sr;
                            c->registers[DSP_REG_A0 + d] = dst & 0xFFFFFF;
                            c->registers[DSP_REG_A1 + d] = (dst >> 24) & 0xFFFFFF;
                            c->registers[DSP_REG_A2 + d] = dst >> 48;
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else {
                                m->dsp->ops->run(m->dsp, 1);
                            }
                            if (c->registers[DSP_REG_SR] != expected ||
                                c->registers[DSP_REG_A0 + d] != (dst & 0xFFFFFF) ||
                                c->registers[DSP_REG_A1 + d] != ((dst >> 24) & 0xFFFFFF) ||
                                c->registers[DSP_REG_A2 + d] != (dst >> 48)) {
                                fprintf(stderr, "CMP immediate: engine=%u d=%u short=%u src=%06x dst=%014llx sr=%x expected=%x got=%x\n",
                                    engine, d, short_form, words[w], (unsigned long long)dst,
                                    sr, expected, c->registers[DSP_REG_SR]);
                                exit(1);
                            }
                        }
                        assert(dspjit_test_fallback_count() == 0);
                        assert(compare_machines(a, b) == 0);
                        cases++;
                    }
                }
            }
        }
    }
    /* Post-processing when a two-word compare lands on a DO boundary. */
    for (unsigned seed = 0; seed < 16; seed++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                check(a, b, 0x0140C5 | (d << 3), words[w],
                      seed | 0x10000 | 0x40000, mode, false);
            }
        }
    }
}

static void check_inc_dec_words(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t values[] = {0, 1, 0xFFFFFF, 0x1000000,
        0xFFFFFFFFFFFFFF, 0x7FFFFFFFFFFFFF, 0x80000000000000, 0x80000000000001};
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF), sign = UINT64_C(0x80000000000000);
    for (unsigned d = 0; d < 2; d++) for (unsigned sub = 0; sub < 2; sub++) {
        for (unsigned n = 0; n < ARRAY_SIZE(values); n++) for (unsigned sticky = 0; sticky < 2; sticky++) {
            uint64_t v = values[n], result = (sub ? v - 1 : v + 1) & mask;
            bool overflow = sub ? v == sign : v == sign - 1;
            unsigned expected = ((sub ? v == 0 : v == mask) << DSP_SR_C) |
                                (overflow << DSP_SR_V) | ((sticky || overflow) << DSP_SR_L);
            Machine *machines[] = {a, b};
            dspjit_test_reset_fallback_count();
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine];
                prepare(m, (sub ? 0xA : 8) | d, 0, 1, mode, false);
                dsp_core_t *c = m->dsp->backend;
                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (sticky << DSP_SR_L);
                c->registers[DSP_REG_A0 + d] = v & 0xFFFFFF;
                c->registers[DSP_REG_A1 + d] = (v >> 24) & 0xFFFFFF;
                c->registers[DSP_REG_A2 + d] = v >> 48;
                if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
                else m->dsp->ops->run(m->dsp, 1);
                uint64_t actual = c->registers[DSP_REG_A0 + d] |
                    ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                    ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                assert(actual == result && (c->registers[DSP_REG_SR] & 0x43) == expected);
            }
            assert(!dspjit_test_fallback_count() && !compare_machines(a, b));
            cases++;
        }
    }
}

static void check_effective_control_stores(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    for (unsigned reg = DSP_REG_M0; reg < DSP_REG_MAX; reg++) {
        for (unsigned ea = 0; ea < 64; ea++) {
            if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) continue;
            for (unsigned space = 0; space < 2; space++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++) {
                        check(a, b, 0x054020 | (ea << 8) | (space << 6) | reg,
                              space || seed ? 0x30 : 0xFFFF85,
                              0x400000 | 0x1000000 | contexts[ctx] | (seed ? 9 : 0),
                              mode, seed != 0);
                    }
                }
            }
        }
    }
}

static void check_register_control_transfers(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    for (unsigned control = DSP_REG_M0; control < DSP_REG_MAX; control++) {
        for (unsigned general = 0; general < DSP_REG_MAX; general++) {
            for (unsigned dir = 0; dir < 2; dir++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++) {
                        check(a, b, 0x0440A0 | (dir << 15) | (general << 8) | control,
                              0x30, 0x400000 | 0x1000000 | 0x2000000 |
                              contexts[ctx] | (seed ? 9 : 0), mode, seed != 0);
                    }
                }
            }
        }
    }
}

static void check_peripheral_control_transfers(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    for (unsigned reg = 0; reg < DSP_REG_MAX; reg++) {
        if (reg >= DSP_REG_X0 && reg <= DSP_REG_M7) continue;
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned write = 0; write < 2; write++) {
                if (write && port == 0x16) continue;
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++) {
                        check(a, b, 0x084000 | (write << 15) | (reg << 8) | port, 0x30,
                              0x400000 | 0x1000000 | 0x2000000 | contexts[ctx] |
                              (seed ? 9 : 0), mode, seed != 0);
                    }
                }
            }
        }
        for (unsigned action = 0; action < 2; action++) {
            check(a, b, 0x08C016 | (reg << 8), 0x30,
                  0x80000000u | 0x400000 | 0x20000000 | (action << 8), mode, false);
        }
    }
}

static void check_immediate_mac_kind(Machine *a, Machine *b, unsigned mode, bool rounded)
{
    static const unsigned regs[] = {DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1};
    static const uint32_t words[] = {
        0, 1, 0x7FFFFF, 0x800000, 0xFFFFFF, 0x400000, 0xC00000, 0x600000
    };
    unsigned word_count = ARRAY_SIZE(words);
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    static const uint64_t accumulators[] = {0, 1, 0xffffff, 0x800000,
        UINT64_C(0x7fffffffffffff), UINT64_C(0x80000000000000),
        UINT64_C(0xfffffffffffffe), UINT64_C(0x1800000)};
    for (unsigned q = 0; q < 4; q++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned minus = 0; minus < 2; minus++) {
                uint32_t op = 0x0141C2 | rounded | (q << 4) | (d << 3) | (minus << 2);
                for (unsigned x = 0; x < word_count; x++) {
                    for (unsigned y = 0; y < word_count; y++) {
                        int64_t sx = words[x] & 0x800000 ? (int64_t)words[x] - 0x1000000 : words[x];
                        int64_t sy = words[y] & 0x800000 ? (int64_t)words[y] - 0x1000000 : words[y];
                        int64_t product = sx * sy * 2;
                        if (minus) product = -product;
                        for (unsigned ai = 0; ai < ARRAY_SIZE(accumulators); ai++) {
                            int64_t initial = accumulators[ai] & (UINT64_C(1) << 55) ?
                                (int64_t)accumulators[ai] - (INT64_C(1) << 56) : (int64_t)accumulators[ai];
                            int64_t sum = initial + product;
                            bool overflow = sum < -(INT64_C(1) << 55) || sum >= (INT64_C(1) << 55);
                            uint64_t result = (uint64_t)sum & mask;
                            int64_t signed_result = result & (UINT64_C(1) << 55) ?
                                (int64_t)result - (INT64_C(1) << 56) : (int64_t)result;
                            if (rounded) {
                                /* Independent nearest-even quotient/remainder oracle. */
                                int64_t unit = INT64_C(1) << (mode & 1 ? 25 : mode == 2 ? 23 : 24);
                                int64_t quotient = sum / unit, remainder = sum % unit;
                                if (remainder < 0) { quotient--; remainder += unit; }
                                if (remainder > unit / 2 ||
                                    (remainder == unit / 2 && quotient % 2 != 0)) quotient++;
                                result = (uint64_t)(quotient * unit) & mask;
                                overflow = quotient * unit < -(INT64_C(1) << 55) || quotient * unit >= (INT64_C(1) << 55);
                                signed_result = result & (UINT64_C(1) << 55) ?
                                    (int64_t)result - (INT64_C(1) << 56) : (int64_t)result;
                            }
                            for (unsigned carry = 0; carry < 2; carry++) {
                                for (unsigned sticky = 0; sticky < 2; sticky++) {
                                    uint32_t sr = (mode << DSP_SR_S0) | 0x80 | 0x3E |
                                        (sticky << DSP_SR_L) | carry | (1u << DSP_SR_FV);
                                    uint32_t expected = (sr & 0x1FFFF & ~0x3E) | (overflow << DSP_SR_V) | (overflow << DSP_SR_L);
                                    if (mode != 3) {
                                        unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                                        int64_t limit = INT64_C(1) << bit;
                                        bool extension = signed_result < -limit || signed_result >= limit;
                                        unsigned top = (result >> (bit - 1)) & 3;
                                        expected |= (extension << DSP_SR_E) |
                                            ((top == 0 || top == 3) << DSP_SR_U) |
                                            ((signed_result == 0) << DSP_SR_Z) | ((signed_result < 0) << DSP_SR_N);
                                    }
                                    Machine *machines[] = {a, b};
                                    dspjit_test_reset_fallback_count();
                                    for (unsigned engine = 0; engine < 2; engine++) {
                                        Machine *m = machines[engine];
                                        prepare(m, op, words[x], 1, mode, false);
                                        dsp_core_t *c = m->dsp->backend;
                                        c->registers[regs[q]] = words[y];
                                        c->registers[DSP_REG_A0 + d] = accumulators[ai] & 0xffffff;
                                        c->registers[DSP_REG_A1 + d] = (accumulators[ai] >> 24) & 0xffffff;
                                        c->registers[DSP_REG_A2 + d] = accumulators[ai] >> 48;
                                        c->registers[DSP_REG_SR] = sr;
                                        uint32_t expected_regs[DSP_REG_MAX], stack[2][16];
                                        memcpy(expected_regs, c->registers, sizeof(expected_regs));
                                        memcpy(stack, c->stack, sizeof(stack));
                                        expected_regs[DSP_REG_A0 + d] = result & 0xffffff;
                                        expected_regs[DSP_REG_A1 + d] = (result >> 24) & 0xffffff;
                                        expected_regs[DSP_REG_A2 + d] = result >> 48;
                                        expected_regs[DSP_REG_SR] = expected;
                                        if (engine == 0) {
                                            m->dsp->ops->step(m->dsp);
                                            c->cycle_count += c->instr_cycle;
                                        } else m->dsp->ops->run(m->dsp, 1);
                                        uint64_t actual = c->registers[DSP_REG_A0 + d] |
                                            ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                                            ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                                        if (actual != result || c->registers[DSP_REG_SR] != expected) {
                                            fprintf(stderr, "Immediate MAC engine=%u round=%u mode=%u q=%u d=%u minus=%u x=%x y=%x result=%llx/%llx sr=%x/%x\n",
                                                    engine, rounded, mode, q, d, minus, words[x], words[y],
                                                    (unsigned long long)actual, (unsigned long long)result,
                                                    c->registers[DSP_REG_SR], expected);
                                            exit(1);
                                        }
                                        if (c->pc != 2 || c->cycle_count != 2 ||
                                            memcmp(expected_regs, c->registers, sizeof(expected_regs)) ||
                                            memcmp(stack, c->stack, sizeof(stack))) exit(1);
                                    }
                                    assert(!dspjit_test_fallback_count());
                                    assert(compare_machines(a, b) == 0);
                                    cases++;
                                }
                            }
                        }
                    }
                    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 8; seed++) {
                            check(a, b, op, words[x], 0x400000 | 0x1000000 | 0x10000 |
                                  contexts[ctx] | (seed << 1) | (seed << 4), mode, seed & 1);
                        }
                    }
                }
            }
        }
    }
}

static void check_immediate_multiply_kind(Machine *a, Machine *b, unsigned mode, bool rounded)
{
    static const unsigned regs[] = {DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1};
    static const uint32_t words[] = {
        0, 1, 2, 0x7FFFFF, 0x800000, 0xFFFFFF,
        0x400000, 0xC00000, 0x123456, 0xABCD01, 0x80, 0xFFFF80, 0x200000, 0x600000
    };
    unsigned word_count = ARRAY_SIZE(words) - (rounded ? 0 : 2);
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    for (unsigned q = 0; q < 4; q++) {
        for (unsigned d = 0; d < 2; d++) {
            for (unsigned minus = 0; minus < 2; minus++) {
                uint32_t op = 0x0141C0 | rounded | (q << 4) | (d << 3) | (minus << 2);
                for (unsigned x = 0; x < word_count; x++) {
                    for (unsigned y = 0; y < word_count; y++) {
                        int64_t sx = words[x] & 0x800000 ? (int64_t)words[x] - 0x1000000 : words[x];
                        int64_t sy = words[y] & 0x800000 ? (int64_t)words[y] - 0x1000000 : words[y];
                        int64_t product = sx * sy * 2;
                        if (minus) product = -product;
                        if (rounded) {
                            /* Independent nearest-even oracle using quotient/remainder,
                             * including negative values; no emulator rounding helpers. */
                            int64_t unit = INT64_C(1) << (mode & 1 ? 25 : mode == 2 ? 23 : 24);
                            int64_t quotient = product / unit, remainder = product % unit;
                            if (remainder < 0) { quotient--; remainder += unit; }
                            if (remainder > unit / 2 ||
                                (remainder == unit / 2 && quotient % 2 != 0)) quotient++;
                            product = quotient * unit;
                        }
                        uint64_t result = (uint64_t)product & mask;
                        for (unsigned carry = 0; carry < 2; carry++) {
                            for (unsigned sticky = 0; sticky < 2; sticky++) {
                                uint32_t sr = (mode << DSP_SR_S0) | 0x80 | 0x3E |
                                    (sticky << DSP_SR_L) | carry | (1u << DSP_SR_FV);
                                uint32_t expected = sr & 0x1FFFF & ~0x3E;
                                if (mode != 3) {
                                    unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                                    int64_t limit = INT64_C(1) << bit;
                                    bool extension = product < -limit || product >= limit;
                                    unsigned top = (result >> (bit - 1)) & 3;
                                    expected |= (extension << DSP_SR_E) |
                                        ((top == 0 || top == 3) << DSP_SR_U) |
                                        ((product == 0) << DSP_SR_Z) | ((product < 0) << DSP_SR_N);
                                }
                                Machine *machines[] = {a, b};
                                dspjit_test_reset_fallback_count();
                                for (unsigned engine = 0; engine < 2; engine++) {
                                    Machine *m = machines[engine];
                                    prepare(m, op, words[x], 1, mode, false);
                                    dsp_core_t *c = m->dsp->backend;
                                    c->registers[regs[q]] = words[y];
                                    c->registers[DSP_REG_SR] = sr;
                                    if (engine == 0) {
                                        m->dsp->ops->step(m->dsp);
                                        c->cycle_count += c->instr_cycle;
                                    } else m->dsp->ops->run(m->dsp, 1);
                                    uint64_t actual = c->registers[DSP_REG_A0 + d] |
                                        ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                                        ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                                    if (actual != result || c->registers[DSP_REG_SR] != expected) {
                                        fprintf(stderr, "Immediate multiply engine=%u round=%u mode=%u q=%u d=%u minus=%u x=%x y=%x result=%llx/%llx sr=%x/%x\n",
                                                engine, rounded, mode, q, d, minus, words[x], words[y],
                                                (unsigned long long)actual, (unsigned long long)result,
                                                c->registers[DSP_REG_SR], expected);
                                        exit(1);
                                    }
                                }
                                assert(!dspjit_test_fallback_count());
                                assert(compare_machines(a, b) == 0);
                                cases++;
                            }
                        }
                    }
                    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 8; seed++) {
                            check(a, b, op, words[x], 0x400000 | 0x1000000 | 0x10000 |
                                  contexts[ctx] | (seed << 1) | (seed << 4), mode, seed & 1);
                        }
                    }
                }
            }
        }
    }
}

static void check_immediate_multiply(Machine *a, Machine *b, unsigned mode)
{
    check_immediate_multiply_kind(a, b, mode, false);
}

static void check_immediate_rounded_multiply(Machine *a, Machine *b, unsigned mode)
{
    check_immediate_multiply_kind(a, b, mode, true);
}

static void check_norm_carry_consumers(Machine *a, Machine *b, unsigned mode)
{
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    Machine *machines[] = {a, b};
    for (unsigned path = 0; path < 5; path++) {
        for (unsigned carry = 0; carry < 2; carry++) {
            uint32_t program[] = {0x01D815, 0x200021, 0x08F484, 1, 0};
            if (path == 1) {
                program[0] = 0x0603A0;
                program[1] = 0x01D815;
                program[2] = 0x200021;
                program[3] = 0x08F484;
                program[4] = 1;
            }
            uint64_t initial = path == 2 ? 1 : path == 3 ? 2 : path == 4 ? mask : 0;
            uint64_t normalized = path == 2 ? 2 : path == 3 ? 1 : initial;
            uint64_t expected = (normalized + carry) & mask;
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine];
                prepare(m, program[0], 0, 1, mode, false);
                dsp_core_t *c = m->dsp->backend;
                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | carry |
                    (path < 2 ? 1u << DSP_SR_Z : path == 2 ? 1u << DSP_SR_U : 1u << DSP_SR_E);
                c->registers[DSP_REG_A0] = initial & 0xFFFFFF;
                c->registers[DSP_REG_A1] = (initial >> 24) & 0xFFFFFF;
                c->registers[DSP_REG_A2] = initial >> 48;
                c->registers[DSP_REG_R0] = 0x40;
                c->registers[DSP_REG_X0] = c->registers[DSP_REG_X1] = 0;
                for (unsigned pc = 0; pc < ARRAY_SIZE(program); pc++)
                    m->dsp->ops->write_memory(m->dsp, 'P', pc, program[pc]);
                dspjit_test_reset_fallback_count();
                assert(run_frame(m, 100000, engine != 0) == 0);
                assert(!dspjit_test_fallback_count());
                uint64_t got = c->registers[DSP_REG_A0] |
                    ((uint64_t)c->registers[DSP_REG_A1] << 24) |
                    ((uint64_t)c->registers[DSP_REG_A2] << 48);
                if (got != expected) {
                    fprintf(stderr, "NORM carry consumer: engine=%u path=%u carry=%u result=%llx/%llx\n",
                            engine, path, carry, (unsigned long long)got, (unsigned long long)expected);
                    exit(1);
                }
                assert(c->registers[DSP_REG_R0] == (path < 2 ? 0x40 : path == 2 ? 0x3F : 0x41));
            }
            assert(compare_machines(a, b) == 0);
            cases++;
        }
    }
}

static void check_normalize(Machine *a, Machine *b, unsigned mode)
{
    check_norm_carry_consumers(a, b, mode);
    static const uint64_t values[] = {
        0, 1, 0xFFFFFFFFFFFFFF, 0x7FFFFFFFFFFFFF, 0x80000000000000,
        0x40000000000000, 0xC0000000000000, 0x00000080000000,
        0xFFFFFF00000000, 0x0123456789ABCD, 0xFEDCBA98765432, 0x08000000000000
    };
    static const unsigned addresses[] = {0, 1, 0xFFFF, 0x1234};
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF);
    for (unsigned n = 0; n < 8; n++) {
        for (unsigned d = 0; d < 2; d++) {
            uint32_t op = 0x01D815 | (n << 8) | (d << 3);
            for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                for (unsigned f = 0; f < 8; f++) {
                    bool e = f & 1, u = f & 2, z = f & 4;
                    bool left = !e && u && !z, right = e;
                    uint64_t old = values[v];
                    uint64_t result = left ? (old * 2) & mask : right ? (old >> 1) | (old & UINT64_C(0x80000000000000)) : old;
                    bool overflow = left && ((old ^ result) & (UINT64_C(1) << 55));
                    for (unsigned ar = 0; ar < ARRAY_SIZE(addresses); ar++) {
                        unsigned address = (addresses[ar] + (right ? 1 : left ? -1 : 0)) & 0xFFFF;
                        for (unsigned carry = 0; carry < 2; carry++) {
                            for (unsigned sticky = 0; sticky < 2; sticky++) {
                                unsigned sr = (mode << DSP_SR_S0) | 0x8A | carry |
                                    (sticky << DSP_SR_L) | (e << DSP_SR_E) |
                                    (u << DSP_SR_U) | (z << DSP_SR_Z) | (1u << DSP_SR_FV);
                                unsigned expected = (sr & 0x1FFFF & ~0x3E) |
                                    (overflow << DSP_SR_V) | (overflow << DSP_SR_L);
                                if (mode != 3) {
                                    unsigned bit = mode == 1 ? 48 : mode == 2 ? 46 : 47;
                                    uint64_t upper = result >> bit;
                                    unsigned top = (result >> (bit - 1)) & 3;
                                    expected |= ((upper != 0 && upper != (mask >> bit)) << DSP_SR_E) |
                                        ((top == 0 || top == 3) << DSP_SR_U) |
                                        ((result == 0) << DSP_SR_Z) | (((result >> 55) & 1) << DSP_SR_N);
                                }
                                Machine *machines[] = {a, b};
                                dspjit_test_reset_fallback_count();
                                for (unsigned engine = 0; engine < 2; engine++) {
                                    Machine *m = machines[engine];
                                    prepare(m, op, 0x30, 1, mode, false);
                                    dsp_core_t *c = m->dsp->backend;
                                    c->registers[DSP_REG_A0 + d] = old & 0xFFFFFF;
                                    c->registers[DSP_REG_A1 + d] = (old >> 24) & 0xFFFFFF;
                                    c->registers[DSP_REG_A2 + d] = old >> 48;
                                    c->registers[DSP_REG_R0 + n] = addresses[ar];
                                    c->registers[DSP_REG_M0 + n] = n & 1 ? 0x3F : 0;
                                    c->registers[DSP_REG_N0 + n] = 0x1234;
                                    c->registers[DSP_REG_SR] = sr;
                                    if (engine == 0) {
                                        m->dsp->ops->step(m->dsp);
                                        c->cycle_count += c->instr_cycle;
                                    } else m->dsp->ops->run(m->dsp, 1);
                                    uint64_t actual = c->registers[DSP_REG_A0 + d] |
                                        ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                                        ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                                    if (actual != result || c->registers[DSP_REG_SR] != expected ||
                                        c->registers[DSP_REG_R0 + n] != address) {
                                        fprintf(stderr, "NORM engine=%u n=%u d=%u v=%014llx f=%u mode=%u result=%014llx/%014llx sr=%x/%x Rn=%x/%x\n",
                                                engine, n, d, (unsigned long long)old, f, mode,
                                                (unsigned long long)actual, (unsigned long long)result,
                                                c->registers[DSP_REG_SR], expected,
                                                c->registers[DSP_REG_R0 + n], address);
                                        exit(1);
                                    }
                                }
                                assert(!dspjit_test_fallback_count());
                                assert(compare_machines(a, b) == 0);
                                cases++;
                            }
                        }
                    }
                }
            }
            static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
            for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                for (unsigned seed = 0; seed < 16; seed++) {
                    check(a, b, op, 0x30, 0x400000 | 0x20000 | 0x1000000 | 0x10000 |
                          contexts[ctx] | seed | (seed << 4), mode, seed & 1);
                }
            }
        }
    }
}

static void check_divide_step(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned regs[] = {DSP_REG_X0, DSP_REG_Y0, DSP_REG_X1, DSP_REG_Y1};
    static const uint64_t values[] = {
        0, 1, 0xFFFFFFFFFFFFFF, 0x7FFFFFFFFFFFFF, 0x80000000000000,
        0x40000000000000, 0xC0000000000000, 0x00000080000000,
        0xFFFFFF00000000, 0x0123456789ABCD, 0xFEDCBA98765432, 0x08000000000000
    };
    static const uint32_t words[] = {0, 1, 2, 0x7FFFFF, 0x800000, 0xFFFFFF, 0x400000, 0xC00000};
    static const unsigned flags[] = {0, 0x3C, 0x14, 0x28};
    const uint64_t mask = UINT64_C(0xFFFFFFFFFFFFFF), sign = UINT64_C(1) << 55;
    for (unsigned q = 0; q < 4; q++) {
        for (unsigned d = 0; d < 2; d++) {
            uint32_t op = 0x018040 | (q << 4) | (d << 3);
            for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                    uint64_t old = values[v], shifted = (old * 2) & mask;
                    int64_t signed_word = words[w] & 0x800000 ? (int64_t)words[w] - 0x1000000 : words[w];
                    uint64_t source = (uint64_t)(signed_word * 0x1000000) & mask;
                    bool add = ((old ^ source) & sign) != 0;
                    uint64_t partial = (add ? shifted + source : shifted - source) & mask;
                    bool overflow = ((old ^ shifted) & sign) != 0;
                    for (unsigned f = 0; f < ARRAY_SIZE(flags); f++) {
                        for (unsigned carry = 0; carry < 2; carry++) {
                            uint64_t result = partial | carry;
                            for (unsigned sticky = 0; sticky < 2; sticky++) {
                                unsigned sr = (mode << DSP_SR_S0) | 0x82 | flags[f] | carry |
                                    (sticky << DSP_SR_L) | (1u << DSP_SR_FV);
                                unsigned expected = (sr & 0x1FFFF & ~3u) |
                                    ((result & sign) == 0) | (overflow << DSP_SR_V) |
                                    (overflow << DSP_SR_L);
                                Machine *machines[] = {a, b};
                                dspjit_test_reset_fallback_count();
                                for (unsigned engine = 0; engine < 2; engine++) {
                                    Machine *m = machines[engine];
                                    prepare(m, op, 0x30, 1, mode, false);
                                    dsp_core_t *c = m->dsp->backend;
                                    c->registers[DSP_REG_A0 + d] = old & 0xFFFFFF;
                                    c->registers[DSP_REG_A1 + d] = (old >> 24) & 0xFFFFFF;
                                    c->registers[DSP_REG_A2 + d] = old >> 48;
                                    c->registers[regs[q]] = words[w];
                                    c->registers[DSP_REG_SR] = sr;
                                    if (engine == 0) {
                                        m->dsp->ops->step(m->dsp);
                                        c->cycle_count += c->instr_cycle;
                                    } else m->dsp->ops->run(m->dsp, 1);
                                    uint64_t actual = c->registers[DSP_REG_A0 + d] |
                                        ((uint64_t)c->registers[DSP_REG_A1 + d] << 24) |
                                        ((uint64_t)c->registers[DSP_REG_A2 + d] << 48);
                                    if (actual != result || c->registers[DSP_REG_SR] != expected) {
                                        fprintf(stderr, "DIV engine=%u q=%u d=%u old=%014llx word=%06x sr=%x result=%014llx/%014llx flags=%x/%x\n",
                                                engine, q, d, (unsigned long long)old, words[w], sr,
                                                (unsigned long long)actual, (unsigned long long)result,
                                                c->registers[DSP_REG_SR], expected);
                                        exit(1);
                                    }
                                }
                                assert(!dspjit_test_fallback_count());
                                assert(compare_machines(a, b) == 0);
                                cases++;
                            }
                        }
                    }
                }
            }
            static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
            for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                for (unsigned seed = 0; seed < 16; seed++) {
                    check(a, b, op, 0x30, 0x400000 | 0x20000 | 0x1000000 | 0x10000 |
                          contexts[ctx] | seed | (seed << 4), mode, seed & 1);
                }
            }
        }
    }
}

static void check_status_byte_logic(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned status[] = {0, 0xFF, 0x1234, 0xAF7F};
    static const unsigned omrs[] = {0, 0xC7, 0x38, 0x1234FF};
    for (unsigned is_or = 0; is_or < 2; is_or++) {
        for (unsigned sel = 0; sel < 4; sel++) {
            for (unsigned value = 0; value < 256; value++) {
                uint32_t op = (is_or ? 0xF8 : 0xB8) | (value << 8) | sel;
                for (unsigned f = 0; f < ARRAY_SIZE(status); f++) {
                    unsigned sr = (status[f] & ~(3u << DSP_SR_S0)) |
                        (mode << DSP_SR_S0) | (1u << DSP_SR_FV);
                    unsigned expected_sr = sr, expected_omr = omrs[f];
                    if (sel == 0) expected_sr = is_or ? sr | (value << 8) : sr & ((value << 8) | 255 | (1u << DSP_SR_FV));
                    if (sel == 1) expected_sr = is_or ? sr | value : sr & (0x1FF00 | value);
                    if (sel == 2) expected_omr = is_or ? omrs[f] | value : omrs[f] & value;
                    Machine *machines[] = {a, b};
                    dspjit_test_reset_fallback_count();
                    for (unsigned engine = 0; engine < 2; engine++) {
                        Machine *m = machines[engine];
                        prepare(m, op, 0x30, 1, mode, false);
                        dsp_core_t *c = m->dsp->backend;
                        c->registers[DSP_REG_SR] = sr;
                        c->registers[DSP_REG_OMR] = omrs[f];
                        c->registers[DSP_REG_LA] = 0xFFF;
                        c->registers[DSP_REG_LC] = 2;
                        if (engine == 0) {
                            m->dsp->ops->step(m->dsp);
                            c->cycle_count += c->instr_cycle;
                        } else m->dsp->ops->run(m->dsp, 1);
                        if (c->registers[DSP_REG_SR] != expected_sr ||
                            c->registers[DSP_REG_OMR] != expected_omr) {
                            fprintf(stderr, "status byte engine=%u op=%06x mode=%u sr=%x/%x omr=%x/%x\n",
                                    engine, op, mode, c->registers[DSP_REG_SR], expected_sr,
                                    c->registers[DSP_REG_OMR], expected_omr);
                            exit(1);
                        }
                    }
                    assert(!dspjit_test_fallback_count());
                    assert(compare_machines(a, b) == 0);
                    cases++;
                }
                static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++) {
                        check(a, b, op, 0x30, 0x400000 | 0x1000000 |
                              contexts[ctx] | (seed ? 9 : 0), mode, seed != 0);
                    }
                }
            }
        }
    }
}

static void check_memory_bits(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t codes[] = {0x0A0000, 0x0A0020, 0x0B0000, 0x0B0020};
    static const uint32_t values[] = {0, 0xFFFFFF, 0xAAAAAA, 0x555555, 1, 0x800000, 0x10000, 0x7FFFFF};
    static const unsigned status[] = {0, 0xFF, 0x1234, 0xAF7F};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    static const unsigned edge_ea[] = {0, 7, 24, 32, 40, 48, 52, 56};
    for (unsigned operation = 0; operation < 4; operation++) {
        for (unsigned bit = 0; bit < 16; bit++) {
            uint32_t mask = 1u << bit;
            for (unsigned space = 0; space < 2; space++) {
                uint32_t op = codes[operation] | (0x20 << 8) | (space << 6) | bit;
                for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
                    uint32_t old = values[v];
                    uint32_t result = operation == 0 ? old & ~mask : operation == 1 ? old | mask :
                                      operation == 2 ? old ^ mask : old;
                    for (unsigned f = 0; f < ARRAY_SIZE(status); f++) {
                        unsigned sr = (status[f] & ~(3u << DSP_SR_S0)) |
                            (mode << DSP_SR_S0) | (1u << DSP_SR_FV);
                        unsigned expected = (sr & 0x1FFFE) | ((old >> bit) & 1);
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, 0x30, 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            uint32_t *ram = space ? c->yram : c->xram;
                            ram[0x20] = old;
                            c->registers[DSP_REG_SR] = sr;
                            c->registers[DSP_REG_LA] = 0xFFF;
                            c->registers[DSP_REG_LC] = 2;
                            if (engine == 0) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            if (ram[0x20] != result || c->registers[DSP_REG_SR] != expected) {
                                fprintf(stderr, "memory bit engine=%u op=%06x old=%06x value=%06x/%06x sr=%x/%x\n",
                                        engine, op, old, ram[0x20], result, c->registers[DSP_REG_SR], expected);
                                exit(1);
                            }
                        }
                        assert(!dspjit_test_fallback_count());
                        assert(compare_machines(a, b) == 0);
                        cases++;
                    }
                }
                for (unsigned form = 0; form < 2; form++) {
                    for (unsigned addr = 0; addr < 64; addr++) {
                        if (form && (addr >> 3) == 6 && (addr & 7) != 0 && (addr & 7) != 4) continue;
                        for (unsigned seed = 0; seed < 2; seed++) {
                            check(a, b, codes[operation] | (form << 14) | (addr << 8) |
                                  (space << 6) | bit, 0x30,
                                  0x400000 | 0x1000000 | 0x20000000 | (seed ? 9 : 0), mode, seed != 0);
                        }
                    }
                }
                if (bit == 0 || bit == 15) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 2; seed++) {
                            for (unsigned i = 0; i < ARRAY_SIZE(edge_ea); i++) {
                                check(a, b, codes[operation] | 0x4000 | (edge_ea[i] << 8) |
                                      (space << 6) | bit, 0x30,
                                      0x400000 | 0x1000000 | contexts[ctx] | (seed ? 9 : 0), mode, seed != 0);
                            }
                            for (unsigned addr = 0; addr < 64; addr += 63) {
                                check(a, b, codes[operation] | (addr << 8) | (space << 6) | bit,
                                      0x30, 0x400000 | 0x1000000 | contexts[ctx] | (seed ? 9 : 0), mode, seed != 0);
                            }
                        }
                    }
                }
            }
            for (unsigned port = 0; port < 64; port++) {
                if (port == 0x16 && operation != 3) continue;
                for (unsigned seed = 0; seed < 2; seed++) {
                    check(a, b, codes[operation] | 0x8000 | (port << 8) | bit, 0x30,
                          0x400000 | 0x1000000 | 0x20000000 | (seed ? 9 : 0), mode, seed != 0);
                }
            }
            for (unsigned immediate = 0; immediate < 2; immediate++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    check(a, b, codes[operation] | 0x4000 | ((immediate ? 52 : 48) << 8) | bit,
                          0xFFFFC5, 0x400000 | 0x1000000 | 0x20000000 | (seed ? 9 : 0), mode, seed != 0);
                }
            }
            static const unsigned mix_addresses[] = {0x1401, 0xC01};
            for (unsigned i = 0; i < ARRAY_SIZE(mix_addresses); i++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    check(a, b, codes[operation] | 0x7000 | bit, mix_addresses[i],
                          0x400000 | 0x1000000 | 0x20000000 | (seed ? 9 : 0), mode, seed != 0);
                }
            }
        }
    }
    /* RMW to DMA control must encode a valid STOP or UNFREEZE action. */
    for (unsigned operation = 1; operation <= 2; operation++) {
        for (unsigned bit = 1; bit <= 2; bit++) {
            check(a, b, codes[operation] | 0x8000 | (0x16 << 8) | bit, 0x30,
                  0x400000 | 0x1000000 | 0x20000000 | 1, mode, false);
        }
    }
}

static void check_bitcall_decode(void)
{
    Machine *m = machine_new(false);
    prepare(m, 0, 0, 1, 0, false);
    dsp_core_t *c = m->dsp->backend;
    static const unsigned pcs[] = {0, 1, 0x7fe, DSP_PRAM_SIZE - 1};
    unsigned probes = 0;
    uint32_t registers[DSP_REG_MAX];
    memcpy(registers, c->registers, sizeof(registers));
    uint64_t reads = peripheral_read_count, writes = peripheral_write_count;
    for (unsigned indirect = 0; indirect < 2; indirect++) {
        for (unsigned address = 0; address < 64; address++) {
            bool accepted = !indirect || (address >> 3) != 6;
            for (unsigned space = 0; space < 2; space++) {
                for (unsigned set = 0; set < 2; set++) {
                    for (unsigned bit = 0; bit < 16; bit++) {
                        for (unsigned p = 0; p < ARRAY_SIZE(pcs); p++) {
                            unsigned pc = pcs[p];
                            uint32_t op = (indirect ? 0x0b4080 : 0x0b0080) |
                                          (address << 8) | (space << 6) | (set << 5) | bit;
                            c->pram[pc] = op;
                            if (pc + 1 < DSP_PRAM_SIZE) c->pram[pc + 1] = 0x30;
                            c->pc = 0x22;
                            DspDecoded decoded;
                            dsp56k_decode(c, pc, &decoded);
                            const char *name = indirect ? set ? "jsset #n, [X or Y]:ea, xxxx" : "jsclr #n, [X or Y]:ea, xxxx" :
                                                         set ? "jsset #n, [X or Y]:aa, xxxx" : "jsclr #n, [X or Y]:aa, xxxx";
                            if (!accepted) name = "move Y:(Rn + xxxx) <-> R";
                            if (c->pc != 0x22 || memcmp(registers, c->registers, sizeof(registers)) ||
                                peripheral_read_count != reads || peripheral_write_count != writes ||
                                !decoded.name || strcmp(decoded.name, name) || decoded.control != accepted || decoded.len != 2 ||
                                (decoded.emu != NULL) != (pc + 1 < DSP_PRAM_SIZE)) {
                                fprintf(stderr, "Bit-call decode op=%06x pc=%x accepted=%u len=%u name=%s\n", op, pc, accepted, decoded.len, decoded.name ? decoded.name : "null");
                                exit(1);
                            }
                            probes++;
                        }
                    }
                }
            }
        }
    }
    if (probes != 32768) exit(1);
    m->dsp->ops->finalize(m->dsp);
    free(m->dsp);
    free(m);
}

static void check_speculative_decode(void)
{
    Machine *m = machine_new(false);
    prepare(m, 0, 0, 1, 0, false);
    dsp_core_t *c = m->dsp->backend;
    static const uint32_t instructions[] = {0x110, UINT32_MAX, 0x0141C0, 0x0141C0, 0};
    for (unsigned test = 0; test < ARRAY_SIZE(instructions); test++) {
        unsigned pc = test == 3 ? DSP_PRAM_SIZE - 1 : 0;
        c->pram[pc] = instructions[test];
        if (pc + 1 < DSP_PRAM_SIZE) c->pram[pc + 1] = UINT32_MAX;
        c->pc = 0x22;
        DspDecoded decoded;
        dsp56k_decode(c, pc, &decoded);
        assert(c->pc == 0x22);
        assert((decoded.emu != NULL) == (test == 4));
        if (test == 4) assert(decoded.len == 1);
    }
    m->dsp->ops->finalize(m->dsp);
    free(m->dsp);
    free(m);
}

static void check_startup_operations(Machine *a, Machine *b, unsigned mode)
{
    check_left_shift_operations(a, b, mode);
    check_signed_right_operations(a, b, mode);
    check_immediate_shift_boundaries(a, b, mode);
    check_offset_control_moves(a, b, mode);
    check_control_register_bits(a, b, mode);
    check_memory_bits(a, b, mode);
    check_status_byte_logic(a, b, mode);
    check_divide_step(a, b, mode);
    check_normalize(a, b, mode);
    check_immediate_multiply(a, b, mode);
    check_peripheral_control_transfers(a, b, mode);
    check_register_control_transfers(a, b, mode);
    check_inc_dec_words(a, b, mode);
    static const unsigned values[] = {0, 1, 0x20, 0x3F, 0x80, 0xFF};
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    for (unsigned reg = DSP_REG_M0; reg < DSP_REG_MAX; reg++) {
        for (unsigned v = 0; v < ARRAY_SIZE(values); v++) {
            for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                for (unsigned irq = 0; irq < 2; irq++) {
                    check(a, b, 0x0500A0 | (values[v] << 8) | reg, 0x30,
                          0x400000 | 0x1000000 | contexts[ctx], mode, irq);
                }
            }
        }
        if (reg <= DSP_REG_M7) continue; /* existing native EA register coverage */
        for (unsigned ea = 0; ea < 64; ea++) {
            if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) continue;
            for (unsigned space = 0; space < 2; space++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    check(a, b, 0x05C020 | (ea << 8) | (space << 6) | reg,
                          seed || space ? 0x30 : 0xFFFF85, 0x400000 | 0x1000000 | seed,
                          mode, false);
                }
            }
        }
    }
    /* Register-sourced control writes must flush flags, limit accumulator
     * sources, preserve stack side effects and retire only once. */
    for (unsigned dst = DSP_REG_M7 + 1; dst < DSP_REG_MAX; dst++) {
        for (unsigned src = DSP_REG_X0; src <= DSP_REG_SR; src++) {
            if (src > DSP_REG_M7 && src != DSP_REG_SR) continue;
            for (unsigned seed = 0; seed < 8; seed++) {
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned irq = 0; irq < 2; irq++) {
                        check(a, b, 0x04C0A0 | (src << 8) | dst, 0x30,
                              0x400000 | 0x1000000 | 0x10000 | (seed << 1) | (seed << 4) |
                              contexts[ctx], mode, irq);
                    }
                }
            }
        }
    }
    for (unsigned reg = DSP_REG_M0; reg < DSP_REG_MAX; reg++) {
        for (unsigned addr = 0; addr < 64; addr++) {
            if ((addr >> 3) == 6 && (addr & 7) != 0 && (addr & 7) != 4) continue;
            for (unsigned space = 0; space < 2; space++) {
                for (unsigned write = 0; write < 2; write++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 2; seed++) {
                            check(a, b, 0x050020 | (write << 15) | (addr << 8) |
                                  (space << 6) | reg, 0x30,
                                  0x400000 | 0x1000000 | contexts[ctx] | seed,
                                  mode, seed != 0);
                        }
                    }
                }
            }
        }
    }
    check_effective_control_stores(a, b, mode);
    static const unsigned ports[] = {0, 0x30, 0x31, 0x32, 0x3F};
    for (unsigned ea = 0; ea < 64; ea++) {
        if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) continue;
        for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
            for (unsigned space = 0; space < 2; space++) {
                for (unsigned write = 0; write < 2; write++) {
                    for (unsigned seed = 0; seed < 2; seed++) {
                        check(a, b, 0x074000 | (write << 15) | (ea << 8) |
                              (space << 6) | ports[port], 0x30, seed, mode, false);
                    }
                }
            }
        }
    }
    for (unsigned port = 0; port < 64; port++) {
        for (unsigned space = 0; space < 2; space++) {
            for (unsigned write = 0; write < 2; write++) {
                check(a, b, 0x077400 | (write << 15) | (space << 6) | port,
                      0x30, 1, mode, false);
            }
        }
    }
    for (unsigned seed = 0; seed < 8; seed++) {
        for (unsigned d = 0; d < 2; d++) {
            unsigned input = 0x10000 | 0x1000000 | (seed << 1);
            for (unsigned value = 0; value < 64; value++) {
                check(a, b, 0x014084 | (value << 8) | (d << 3), 0, input, mode, false);
            }
            static const unsigned words[] = {0, 1, 63, 0x7FFFFF, 0x800000, 0xFFFFFF};
            for (unsigned w = 0; w < ARRAY_SIZE(words); w++) {
                check(a, b, 0x0140C4 | (d << 3), words[w], input, mode, false);
            }
            check(a, b, 0x000008 | d, 0, input, mode, false);
            check(a, b, 0x00000A | d, 0, input, mode, false);
        }
        for (unsigned op = 0; op < 4; op++) {
            static const uint32_t codes[] = {0x0AC040, 0x0AC060, 0x0BC040, 0x0BC060};
            for (unsigned bit = 0; bit < (op == 3 ? 16u : 32u); bit++) {
                check(a, b, codes[op] | (DSP_REG_OMR << 8) | bit,
                      0, seed | 0x1000000, mode, false);
            }
        }
    }
}

static void check_loop_address_reload(Machine *a, Machine *b)
{
    static const uint32_t ends[] = { 0x100, 0, 1, 0x123, 0, 0, 0, 0x100 };
    Machine *machines[] = { a, b };
    prepare(a, 0, 0, 1, 0, false);
    prepare(b, 0, 0, 1, 0, false);
    for (unsigned step = 0; step < ARRAY_SIZE(ends); step++) {
        dspjit_test_reset_fallback_count();
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            Machine *m = machines[i];
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0;
            c->registers[DSP_REG_SR] = step == 5 ? 0 : 1 << DSP_SR_LF;
            c->registers[DSP_REG_LA] = ends[step];
            c->registers[DSP_REG_LC] = step == 6 ? 1 : 2;
            c->registers[DSP_REG_SSH] = 0;
            m->dsp->save_cycles = 0;
            if (i == 0) {
                m->dsp->ops->step(m->dsp);
                c->cycle_count += c->instr_cycle;
            } else {
                m->dsp->ops->run(m->dsp, 1);
            }
        }
        /* P is not rewritten: reuse the same compiled entry as LA and LF
         * change, including a completed DO loop that restores the stack. */
        assert(dspjit_test_fallback_count() == 0);
        assert(compare_machines(a, b) == 0);
        cases++;
    }
}

static bool register_branch_condition(unsigned cc, unsigned sr)
{
    bool c = sr & 1, v = sr & 2, z = sr & 4, n = sr & 8;
    bool u = sr & 16, e = sr & 32, l = sr & 64;
    bool conditions[] = {!c, n == v, !z, !n, !z && (u || e), !e, !l,
                         !z && n == v, c, n != v, z, n, z || (!u && !e), e, l,
                         z || n != v, true};
    return conditions[cc];
}

static void check_relative_calls(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t offsets[] = {0, 1, 2, 0x20, 0x7fffff, 0x800000, 0xffffe0, 0xffffff};
    static const int short_offsets[] = {-256, -1, 0, 1, 2, 255};
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7fe};
    /* Ten conditional forms and eight unconditional register forms. The
     * expected PC, registers and stack are computed without either engine. */
    for (unsigned form = 0; form < 18; form++) {
        for (unsigned cc = 0; cc < (form < 10 ? 16 : 1); cc++) {
            for (unsigned flags = 0; flags < 256; flags++) {
                unsigned n = form < 2 ? 0 : (form - 2) & 7;
                uint32_t offset = offsets[(flags + n) & 7];
                uint32_t op;
                if (form == 0) op = 0x0d1000 | cc;
                else if (form == 1) {
                    offset = short_offsets[flags % ARRAY_SIZE(short_offsets)];
                    op = 0x050000 | (cc << 12) | (offset & 31) | ((offset & 0x1e0) << 1);
                } else op = (form < 10 ? 0x0d1800 | cc : 0x0d1880) | (n << 8);
                uint32_t pc = pcs[(flags >> 6) & 3];
                uint32_t next = pc + (form == 0 ? 2 : 1);
                bool taken = form >= 10 || register_branch_condition(cc, flags);
                uint32_t target = taken ? (pc + offset) & 0xffffff : next;
                Machine *machines[] = {a, b};
                dspjit_test_reset_fallback_count();
                for (unsigned engine = 0; engine < 2; engine++) {
                    Machine *m = machines[engine];
                    prepare(m, op, offset & 0xffffff, 1, mode, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->pc = pc;
                    c->registers[DSP_REG_R0 + n] = offset;
                    c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | flags;
                    uint32_t expected[DSP_REG_MAX];
                    memcpy(expected, c->registers, sizeof(expected));
                    if (taken) {
                        expected[DSP_REG_SP] = 3;
                        expected[DSP_REG_SSH] = next & 0xffff;
                        expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                    }
                    m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                    if (form == 0) m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, offset & 0xffffff);
                    if (!engine) {
                        m->dsp->ops->step(m->dsp);
                        c->cycle_count += c->instr_cycle;
                    } else m->dsp->ops->run(m->dsp, 1);
                    if (c->pc != target || c->cycle_count != (form == 0 ? 6 : 4) ||
                        memcmp(c->registers, expected, sizeof(expected))) {
                        fprintf(stderr, "Relative call engine=%u form=%u cc=%u flags=%x PC=%x/%x cycles=%u\n",
                                engine, form, cc, flags, c->pc, target, (unsigned)c->cycle_count);
                        exit(1);
                    }
                    for (unsigned slot = 0; slot < ARRAY_SIZE(c->stack[0]); slot++) {
                        uint32_t high = slot == 2 ? 0x20 : taken && slot == 3 ? next & 0xffff : 0;
                        uint32_t low = taken && slot == 3 ? expected[DSP_REG_SR] & 0x1ffff : 0;
                        if (c->stack[0][slot] != high || c->stack[1][slot] != low) {
                            fputs("Relative call stack regression\n", stderr);
                            exit(1);
                        }
                    }
                }
                if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                cases++;
            }
            static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
            for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    uint32_t op = form == 0 ? 0x0d1000 | cc : form == 1 ? 0x050010 | (cc << 12) :
                        (form < 10 ? 0x0d1800 | cc : 0x0d1880) | (((form - 2) & 7) << 8);
                    check(a, b, op, 0x30, 0x400000 | 0x1000000 | contexts[ctx] | seed, mode, seed != 0);
                }
            }
        }
    }
}

static void check_register_relative_branches(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t pcs[] = {0, 1, 0x30, 0x7FE};
    static const uint32_t offsets[] = {0, 1, 2, 0x20, 0x7FFFFF, 0x800000, 0xFFFFE0, 0xFFFFFF};
    for (unsigned n = 0; n < 8; n++) {
        for (unsigned cc = 0; cc <= 16; cc++) {
            uint32_t op = (cc == 16 ? 0x0D18C0 : 0x0D1840 | cc) | (n << 8);
            for (unsigned flags = 0; flags < 256; flags++) {
                uint32_t pc = pcs[(flags >> 6) & 3];
                uint32_t offset = offsets[(flags + n) & 7];
                uint32_t target = register_branch_condition(cc, flags) ? (pc + offset) & 0xFFFFFF : pc + 1;
                Machine *machines[] = {a, b};
                dspjit_test_reset_fallback_count();
                for (unsigned engine = 0; engine < 2; engine++) {
                    Machine *m = machines[engine];
                    prepare(m, op, 0, 1, mode, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->pc = pc;
                    c->registers[DSP_REG_R0 + n] = offset;
                    c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | flags | (n & 1 ? 1u << DSP_SR_FV : 0);
                    uint32_t expected[DSP_REG_MAX];
                    memcpy(expected, c->registers, sizeof(expected));
                    m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                    if (!engine) {
                        m->dsp->ops->step(m->dsp);
                        c->cycle_count += c->instr_cycle;
                    } else m->dsp->ops->run(m->dsp, 1);
                    if (c->pc != target || c->cycle_count != 2 ||
                        memcmp(c->registers, expected, sizeof(expected))) {
                        fprintf(stderr, "Register branch engine=%u n=%u cc=%u flags=%x pc=%x offset=%x target=%x/%x\n",
                                engine, n, cc, flags, pc, offset, c->pc, target);
                        exit(1);
                    }
                }
                if (dspjit_test_fallback_count() || compare_machines(a, b)) {
                    fputs("Register branch state/fallback regression\n", stderr);
                    exit(1);
                }
                cases++;
            }
            static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
            for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                for (unsigned seed = 0; seed < 2; seed++)
                    check(a, b, op, 0x30, 0x400000 | 0x1000000 | contexts[ctx] | seed,
                          mode, seed != 0);
            }
        }
        /* Both the taken target and the untaken fallthrough can finish DO.
         * LC must decrement once, then PC resumes at SSH. */
        for (unsigned path = 0; path < 3; path++) {
            uint32_t op = (path == 0 ? 0x0D18C0 : 0x0D1840) | (n << 8);
            Machine *machines[] = {a, b};
            dspjit_test_reset_fallback_count();
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine];
                prepare(m, op, 0, 1, mode, false);
                dsp_core_t *c = m->dsp->backend;
                c->registers[DSP_REG_R0 + n] = 0x10;
                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (1u << DSP_SR_LF) | (path == 2);
                c->registers[DSP_REG_LA] = path == 2 ? 0 : 0xF;
                c->registers[DSP_REG_LC] = 2;
                c->registers[DSP_REG_SSH] = c->stack[0][2] = 0x40;
                if (!engine) {
                    m->dsp->ops->step(m->dsp);
                    c->cycle_count += c->instr_cycle;
                } else m->dsp->ops->run(m->dsp, 1);
                if (c->pc != 0x40 || c->registers[DSP_REG_LC] != 1 ||
                    c->registers[DSP_REG_R0 + n] != 0x10 || c->cycle_count != 2) {
                    fprintf(stderr, "Register branch DO retirement engine=%u n=%u path=%u pc=%x LC=%u\n",
                            engine, n, path, c->pc, c->registers[DSP_REG_LC]);
                    exit(1);
                }
            }
            if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
            cases++;
        }
    }
}

static void check_relative_branches(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t status[] = { 0, 0xFF, 2, 8, 0x10, 0x20, 0x40, 4 };
    static const uint32_t profiles[] = { 0x20000000, 0x10000000, 0x40000 };
    static const int offsets[] = { -256, -1, 0, 1, 2, 255 };
    for (unsigned s = 0; s < ARRAY_SIZE(status); s++) {
        for (unsigned p = 0; p < ARRAY_SIZE(profiles); p++) {
            unsigned seed = 0x20000 | status[s] | profiles[p];
            for (unsigned o = 0; o < ARRAY_SIZE(offsets); o++) {
                uint32_t ext = offsets[o] & 0xFFFFFF;
                uint32_t short_imm = (offsets[o] & 0x1F) | ((offsets[o] & 0x1E0) << 1);
                check(a, b, 0x050C00 | short_imm, ext, seed, mode, false);
                check(a, b, 0x0D10C0, ext, seed, mode, false);
                for (unsigned cc = 0; cc < 16; cc++) {
                    check(a, b, 0x050400 | (cc << 12) | short_imm, ext, seed, mode, false);
                    check(a, b, 0x0D1040 | cc, ext, seed, mode, false);
                }
                for (unsigned irq = 0; irq < 2; irq++) {
                    check(a, b, 0x050800 | short_imm, ext, seed, mode, irq);
                    check(a, b, 0x0D1080, ext, seed, mode, irq);
                    check(a, b, 0x050800 | short_imm, ext, seed | 0x80000, mode, irq);
                    check(a, b, 0x0D1080, ext, seed | 0x80000, mode, irq);
                }
            }
        }
    }
    static const unsigned regs[] = { DSP_REG_X0, DSP_REG_A, DSP_REG_B, DSP_REG_R0 };
    for (unsigned p = 0; p < ARRAY_SIZE(profiles); p++) {
        for (unsigned seed = 0; seed < 4; seed++) {
            for (unsigned bit = 0; bit < 32; bit++) {
                for (unsigned set = 0; set < 2; set++) {
                    uint32_t low = (set << 5) | bit;
                    unsigned input = seed | profiles[p];
                    for (unsigned r = 0; r < ARRAY_SIZE(regs); r++) {
                        check(a, b, 0x0CC080 | (regs[r] << 8) | low, 0x30, input, mode, false);
                    }
                    /* These peripherals are mapped in X space. */
                    static const unsigned ports[] = { 0, 5, 0x14, 0x15 };
                    for (unsigned port = 0; port < ARRAY_SIZE(ports); port++) {
                        check(a, b, 0x0CC000 | (ports[port] << 8) | low,
                              0x30, input, mode, false);
                    }
                }
            }
        }
    }
}

static void check_loop_setup(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned counts[] = { 0, 1, 2, 3, 255, 256, 4095 };
    static const unsigned ends[] = { 0, 1, 2, 3, 0xFFFF, 0x10001 };
    static const unsigned loops[] = { 0x20000000, 0x10000000, 0x40000 };
    static const unsigned stacks[] = { 0, 0x80000, 0x40000000 };
    for (unsigned n = 0; n < ARRAY_SIZE(counts); n++) {
        uint32_t imm = ((counts[n] & 0xFF) << 8) | (counts[n] >> 8);
        for (unsigned l = 0; l < ARRAY_SIZE(loops); l++) {
            for (unsigned sp = 0; sp < ARRAY_SIZE(stacks); sp++) {
                for (unsigned irq = 0; irq < 2; irq++) {
                    for (unsigned sr = 0; sr <= 0xFF; sr += 0xFF) {
                        unsigned seed = 0x20000 | sr | loops[l] | stacks[sp];
                        check(a, b, 0x0600A0 | imm, 0x30, seed, mode, irq);
                        for (unsigned end = 0; end < ARRAY_SIZE(ends); end++) {
                            check(a, b, 0x060090 | imm, ends[end], seed, mode, irq);
                        }
                    }
                }
            }
        }
    }
}

static void check_short_memory_loops(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t counts[] = {0, 1, 2, 255, 0xffff, 0x10000, 0xffffff};
    static const uint32_t ends[] = {0x40, 0x10040, 0xffffe0};
    for (unsigned relative = 0; relative < 2; relative++) {
        for (unsigned space = 0; space < 2; space++) {
            for (unsigned addr = 0; addr < 64; addr++) {
                uint32_t op = 0x060000 | (relative << 4) | (space << 6) | (addr << 8);
                for (unsigned n = 0; n < ARRAY_SIZE(counts); n++) {
                    for (unsigned end = 0; end < ARRAY_SIZE(ends); end++) {
                        uint32_t pc = 0x20;
                        uint32_t la = ((relative ? pc : 0) + ends[end]) & 0xffff;
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, ends[end], 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->registers[DSP_REG_LA] = 0x1234;
                            c->registers[DSP_REG_LC] = 0x5678;
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (n & 1 ? 0xff : 0);
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            expected[DSP_REG_SP] = 4;
                            expected[DSP_REG_SSH] = pc + 2;
                            expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                            expected[DSP_REG_LA] = la;
                            expected[DSP_REG_LC] = counts[n] & 0xffff;
                            expected[DSP_REG_SR] |= 1 << DSP_SR_LF;
                            m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', addr, counts[n]);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, ends[end]);
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            if (c->pc != pc + 2 || c->cycle_count != 6 ||
                                memcmp(c->registers, expected, sizeof(expected))) {
                                fprintf(stderr, "Short memory loop engine=%u relative=%u space=%u addr=%u count=%x end=%x PC=%x LC=%x LA=%x\n",
                                        engine, relative, space, addr, counts[n], ends[end], c->pc,
                                        c->registers[DSP_REG_LC], c->registers[DSP_REG_LA]);
                                exit(1);
                            }
                            for (unsigned slot = 0; slot < ARRAY_SIZE(c->stack[0]); slot++) {
                                uint32_t high = slot == 2 ? 0x20 : slot == 3 ? 0x1234 : slot == 4 ? pc + 2 : 0;
                                uint32_t low = slot == 3 ? 0x5678 : slot == 4 ? expected[DSP_REG_SSL] : 0;
                                if (c->stack[0][slot] != high || c->stack[1][slot] != low) {
                                    fputs("Short memory loop stack regression\n", stderr);
                                    exit(1);
                                }
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
                static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
                static const uint32_t boundaries[] = {0, 1, 2, 0xffff, 0x10001};
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned end = 0; end < ARRAY_SIZE(boundaries); end++) {
                        for (unsigned irq = 0; irq < 2; irq++)
                            check(a, b, op, boundaries[end], contexts[ctx] | 0x20000 | 0xff, mode, irq);
                    }
                }
            }
        }
    }
}

static void check_indirect_memory_loops(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t counts[] = {0, 1, 2, 255, 0xffff, 0x10000, 0xffffff};
    static const uint32_t ends[] = {0x40, 0x10040, 0xffffe0};
    for (unsigned relative = 0; relative < 2; relative++) {
        for (unsigned space = 0; space < 2; space++) {
            for (unsigned addr = 0; addr < 64; addr++) {
                if ((addr >> 3) == 6) continue;
                unsigned ea_mode = addr >> 3, r = addr & 7;
                uint32_t op = 0x064000 | (relative << 4) | (space << 6) | (addr << 8);
                for (unsigned profile = 0; profile < 2; profile++)
                for (unsigned n = 0; n < ARRAY_SIZE(counts); n++) {
                    for (unsigned end = 0; end < ARRAY_SIZE(ends); end++) {
                        uint32_t pc = 0x20;
                        uint32_t la = ((relative ? pc : 0) + ends[end]) & 0xffff;
                        Machine *machines[] = {a, b};
                        dspjit_test_reset_fallback_count();
                        for (unsigned engine = 0; engine < 2; engine++) {
                            Machine *m = machines[engine];
                            prepare(m, op, ends[end], 1, mode, false);
                            dsp_core_t *c = m->dsp->backend;
                            c->pc = pc;
                            c->registers[DSP_REG_R0 + r] = 0x7f;
                            c->registers[DSP_REG_N0 + r] = 3;
                            c->registers[DSP_REG_M0 + r] = profile ? 0x3f : 0xffff;
                            int delta = ea_mode == 0 ? -3 : ea_mode == 1 || ea_mode == 5 ? 3 :
                                        ea_mode == 2 || ea_mode == 7 ? -1 : ea_mode == 3 ? 1 : 0;
                            uint32_t updated = profile ? 0x40 | ((0x3f + delta) & 0x3f) : 0x7f + delta;
                            uint32_t address = ea_mode == 5 || ea_mode == 7 ? updated : 0x7f;
                            c->registers[DSP_REG_LA] = 0x1234;
                            c->registers[DSP_REG_LC] = 0x5678;
                            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (n & 1 ? 0xff : 0);
                            uint32_t expected[DSP_REG_MAX];
                            memcpy(expected, c->registers, sizeof(expected));
                            if (ea_mode != 4 && ea_mode != 5) expected[DSP_REG_R0 + r] = updated;
                            expected[DSP_REG_SP] = 4;
                            expected[DSP_REG_SSH] = pc + 2;
                            expected[DSP_REG_SSL] = expected[DSP_REG_SR] & 0x1ffff;
                            expected[DSP_REG_LA] = la;
                            expected[DSP_REG_LC] = counts[n] & 0xffff;
                            expected[DSP_REG_SR] |= 1 << DSP_SR_LF;
                            m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', address, counts[n]);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc, op);
                            m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, ends[end]);
                            if (!engine) {
                                m->dsp->ops->step(m->dsp);
                                c->cycle_count += c->instr_cycle;
                            } else m->dsp->ops->run(m->dsp, 1);
                            if (c->pc != pc + 2 || c->cycle_count != (ea_mode == 5 || ea_mode == 7 ? 8 : 6) ||
                                memcmp(c->registers, expected, sizeof(expected))) {
                                fprintf(stderr, "Indirect memory loop engine=%u relative=%u space=%u addr=%u count=%x end=%x PC=%x LC=%x LA=%x\n",
                                        engine, relative, space, addr, counts[n], ends[end], c->pc,
                                        c->registers[DSP_REG_LC], c->registers[DSP_REG_LA]);
                                exit(1);
                            }
                            for (unsigned slot = 0; slot < ARRAY_SIZE(c->stack[0]); slot++) {
                                uint32_t high = slot == 2 ? 0x20 : slot == 3 ? 0x1234 : slot == 4 ? pc + 2 : 0;
                                uint32_t low = slot == 3 ? 0x5678 : slot == 4 ? expected[DSP_REG_SSL] : 0;
                                if (c->stack[0][slot] != high || c->stack[1][slot] != low) {
                                    fputs("Indirect memory loop stack regression\n", stderr);
                                    exit(1);
                                }
                            }
                        }
                        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                        cases++;
                    }
                }
                static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000, 0x40000000};
                static const uint32_t boundaries[] = {0, 1, 2, 0xffff, 0x10001};
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned end = 0; end < ARRAY_SIZE(boundaries); end++) {
                        for (unsigned irq = 0; irq < 2; irq++)
                            for (unsigned modifier = 0; modifier < 2; modifier++)
                                check(a, b, op, boundaries[end], contexts[ctx] | 0x20000 |
                                      (modifier ? 8 : 0), mode, irq);
                    }
                }
            }
        }
    }
    /* An X peripheral count must be consumed once, including when setup
     * itself reaches the new loop endpoint and requires post-processing. */
    for (unsigned relative = 0; relative < 2; relative++) {
        for (unsigned r = 0; r < 8; r++) {
            for (unsigned boundary = 0; boundary < 2; boundary++) {
                uint32_t op = 0x066000 | (r << 8) | (relative << 4);
                Machine *machines[] = {a, b};
                dspjit_test_reset_fallback_count();
                for (unsigned engine = 0; engine < 2; engine++) {
                    Machine *m = machines[engine];
                    prepare(m, op, boundary ? 1 : 0x40, 1, mode, false);
                    dsp_core_t *c = m->dsp->backend;
                    c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
                    c->registers[DSP_REG_R0 + r] = 0xffffc5;
                    uint64_t before = peripheral_read_count;
                    if (!engine) {
                        m->dsp->ops->step(m->dsp);
                        c->cycle_count += c->instr_cycle;
                    } else m->dsp->ops->run(m->dsp, 1);
                    if (peripheral_read_count - before != 1 || c->pc != 2 ||
                        c->registers[DSP_REG_LC] != 0x82 - boundary || c->cycle_count != 6) {
                        fprintf(stderr, "Indirect loop peripheral read engine=%u boundary=%u reads=%llu PC=%x LC=%x\n",
                                engine, boundary, (unsigned long long)(peripheral_read_count - before),
                                c->pc, c->registers[DSP_REG_LC]);
                        exit(1);
                    }
                }
                if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
                cases++;
            }
        }
    }
}

static void check_register_loop_setup(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned ends[] = { 0, 1, 2, 0xFFFF, 0x10001, 0xFFFFFF };
    static const unsigned loops[] = { 0x20000000, 0x10000000, 0x40000 };
    static const unsigned stacks[] = { 0, 0x80000, 0x40000000 };
    for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_LC; reg++) {
        if (reg > DSP_REG_M7 && reg < DSP_REG_SR) continue;
        for (unsigned n = 0; n < 16; n++) {
            for (unsigned l = 0; l < ARRAY_SIZE(loops); l++) {
                for (unsigned sp = 0; sp < ARRAY_SIZE(stacks); sp++) {
                    for (unsigned irq = 0; irq < 2; irq++) {
                        unsigned seed = 0x100000 | 0x20000 | (n << 8) |
                            (n & 1 ? 0xFF : 0) | loops[l] | stacks[sp];
                        check(a, b, 0x06C020 | (reg << 8), 0x30, seed, mode, irq);
                        for (unsigned e = 0; e < ARRAY_SIZE(ends); e++) {
                            check(a, b, 0x06C010 | (reg << 8), ends[e], seed, mode, irq);
                            check(a, b, 0x06C000 | (reg << 8), ends[e], seed, mode, irq);
                        }
                    }
                }
            }
        }
    }
}

static void check_program_control_transfers(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    for (unsigned reg = 0; reg < DSP_REG_MAX; reg++) {
        if (reg >= DSP_REG_X0 && reg <= DSP_REG_M7) continue;
        for (unsigned form = 0; form < 2; form++) {
            for (unsigned addr = 0; addr < 64; addr++) {
                if (form && (addr >> 3) == 6 && (addr & 7) != 0 && (addr & 7) != 4) continue;
                for (unsigned read = 0; read < 2; read++) {
                    for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                        for (unsigned seed = 0; seed < 2; seed++) {
                            check(a, b, 0x070000 | (form ? 0x4080 : 0) |
                                  (addr << 8) | (read << 15) | reg, 0x30,
                                  0x400000 | 0x1000000 | 0x2000000 | 0x8000000 |
                                  contexts[ctx] | (seed ? 9 : 0), mode, seed != 0);
                        }
                    }
                }
            }
        }
    }
}

static void check_program_peripheral_transfers(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned contexts[] = {0x20000000, 0x40000, 0x80000};
    for (unsigned ea = 0; ea < 64; ea++) {
        if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) continue;
        for (unsigned port = 0; port < 64; port++) {
            for (unsigned write = 0; write < 2; write++) {
                if (write && port == 0x16) continue;
                for (unsigned ctx = 0; ctx < ARRAY_SIZE(contexts); ctx++) {
                    for (unsigned seed = 0; seed < 2; seed++) {
                        check(a, b, 0x084040 | (write << 15) | (ea << 8) | port,
                              0x30, 0x400000 | 0x8000000 | contexts[ctx] |
                              (seed ? 9 : 0), mode, seed != 0);
                    }
                }
            }
        }
    }
    for (unsigned action = 0; action < 2; action++) {
        check(a, b, 0x08F056, 0x30,
              0x80000000u | 0x400000 | 0x8000000 | 0x20000000 | (action << 8), mode, false);
    }
}

static void check_program_transfers(Machine *a, Machine *b, unsigned mode)
{
    check_program_control_transfers(a, b, mode);
    check_program_peripheral_transfers(a, b, mode);
    for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_M7; reg++) {
        for (unsigned ea = 0; ea < 64; ea++) {
            if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) continue;
            for (unsigned seed = 0; seed < 4; seed++) {
                check(a, b, 0x074080 | (ea << 8) | reg, 0x30,
                      seed | 0x10000 | 0x8000000, mode, false);
            }
        }
        for (unsigned addr = 0; addr < 64; addr++) {
            for (unsigned read = 0; read < 2; read++) {
                for (unsigned seed = 0; seed < 2; seed++) {
                    check(a, b, 0x070000 | (addr << 8) | (read << 15) | reg,
                          0x30, seed | 0x10000 | 0x8000000 |
                          (seed ? 0x4000000 : 0), mode, false);
                }
            }
        }
    }
}

static void check_program_write_sequences(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t programs[][5] = {
        /* Replace an already cached next opcode (CLR A -> CLR B). */
        {0x070104, 0x200013, 0x08F484, 1, 0},
        /* REP replaces its own body, then must execute the new CLR A. */
        {0x0603A0, 0x070104, 0x08F484, 1, 0},
        /* REP changes its EA extension from P:2 to P:$40. */
        {0x0602A0, 0x077084, 2, 0x08F484, 1},
        /* An unchanged cached extension must not invalidate code. */
        {0x070304, 0, 0x08F484, 1, 0},
    };
    Machine *machines[] = {a, b};
    for (unsigned which = 0; which < ARRAY_SIZE(programs); which++) {
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            Machine *m = machines[i];
            prepare(m, programs[which][0], 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            c->registers[DSP_REG_LA] = 0xFFF;
            for (unsigned pc = 0; pc < ARRAY_SIZE(programs[which]); pc++) {
                m->dsp->ops->write_memory(m->dsp, 'P', pc, programs[which][pc]);
            }
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0);
        }
        if (which == 0 || which == 3) {
            /* Populate the destination's translation before the write. */
            for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
                dsp_core_t *c = machines[i]->dsp->backend;
                c->pc = which == 0 ? 1 : 2;
                assert(run_frame(machines[i], 100000, false) == 0);
            }
            assert(compare_machines(a, b) == 0);
        }
        for (unsigned i = 0; i < ARRAY_SIZE(machines); i++) {
            dsp_core_t *c = machines[i]->dsp->backend;
            c->pc = 0;
            c->registers[DSP_REG_A0] = c->registers[DSP_REG_A2] = 0;
            c->registers[DSP_REG_B0] = c->registers[DSP_REG_B2] = 0;
            c->registers[DSP_REG_A1] = 0x123456;
            c->registers[DSP_REG_B1] = 0x654321;
            c->registers[DSP_REG_X0] = which == 0 ? 0x20001B :
                which == 1 ? 0x200013 : which == 2 ? 0x40 : 1;
            machines[i]->dsp->save_cycles = 0;
        }
        uint64_t scans = dspjit_test_invalidation_scans();
        dspjit_test_reset_fallback_count();
        assert(run_frame(a, 100000, false) == 0);
        assert(run_frame(b, 100000, true) == 0);
        assert(!dspjit_test_fallback_count());
        assert(compare_machines(a, b) == 0);
        dsp_core_t *c = b->dsp->backend;
        if (which == 0) assert(c->registers[DSP_REG_B1] == 0);
        if (which == 1) assert(c->registers[DSP_REG_A1] == 0);
        if (which == 2) assert(b->dsp->ops->read_memory(b->dsp, 'P', 0x40) == 0x40);
        if (which == 3) assert(dspjit_test_invalidation_scans() == scans);
        cases++;
    }
}

static void check_native_interrupt_retirement(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {
        0, 0x200010, 0x200080, 0x0141c1,
        0x0c0020, 0x0d0020, 0x0e0020, 0x0f0020,
        0x0ad080, 0x0d10c0, 0x0d1080, 0x0d1040,
        0x00000c, 0x000004, 0x060280, 0x000203,
        0x000202, 0x000200, 0x000006, 0x00000e,
        0x0600a0, 0x0602a0, 0x06c020 | (DSP_REG_LC << 8),
        0x06c020 | (DSP_REG_SR << 8), 0x06c020 | (DSP_REG_A << 8)
    };
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned stage = 0; stage < 8; stage++)
    for (unsigned position = 0; position < 3; position++)
    for (unsigned loop = 0; loop < 3; loop++)
    for (unsigned seed = 1; seed <= 8; seed++) {
        Machine *machines[] = {a, b};
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine];
            prepare(m, ops[op], 3, seed, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->exception_debugging = false;
            c->pc = position == 0 ? 0x40 : 0x20 + position - 1;
            m->dsp->ops->write_memory(m->dsp, 'P', c->pc, ops[op]);
            m->dsp->ops->write_memory(m->dsp, 'P', c->pc + 1, 3);
            c->registers[DSP_REG_SR] = (c->registers[DSP_REG_SR] & 0xff) |
                (mode << DSP_SR_S0) | (loop ? 1u << DSP_SR_LF : 0);
            DspDecoded decoded; dsp56k_decode(c, c->pc, &decoded);
            c->registers[DSP_REG_LA] = c->pc + decoded.len - 1;
            c->registers[DSP_REG_LC] = loop == 1 ? 1 : 2;
            c->interrupt_state = stage < 6 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = stage < 6 ? stage : 0;
            c->interrupt_instr_fetch = 0x20;
            c->interrupt_save_pc = 0x60;
            c->interrupt_ipl_to_raise = 2;
            c->interrupt_counter = stage >= 6 ? 1 : 0;
            c->interrupt_is_pending[DSP_INTER_TRAP] = stage >= 6;
            c->interrupt_ipl[DSP_INTER_TRAP] = stage == 7 ? 3 : 0;
            /* A masked pending interrupt must remain pending. */
            if (stage == 6) c->registers[DSP_REG_SR] |= 3u << DSP_SR_I0;
            if (!engine) {
                m->dsp->ops->step(m->dsp);
                c->cycle_count += c->instr_cycle;
            } else {
                m->dsp->save_cycles = 0;
                m->dsp->ops->run(m->dsp, 1);
            }
        }
        dsp_core_t *ca = a->dsp->backend, *cb = b->dsp->backend;
        if (dspjit_test_fallback_count() || compare_machines(a, b) ||
            ca->interrupt_save_pc != cb->interrupt_save_pc ||
            ca->interrupt_instr_fetch != cb->interrupt_instr_fetch ||
            ca->interrupt_ipl_to_raise != cb->interrupt_ipl_to_raise) {
            fprintf(stderr, "interrupt retirement mode=%u op=%x stage=%u position=%u loop=%u seed=%u fallback=%llu\n",
                    mode, ops[op], stage, position, loop, seed,
                    (unsigned long long)dspjit_test_fallback_count());
            exit(1);
        }
        cases++;
    }
}

static void check_native_interrupt_sequence(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t expected_pc[] = {0x41, 0x42, 8, 9, 0x43, 0x44, 0x45, 0x46};
    Machine *machines[] = {a, b};
    for (unsigned engine = 0; engine < 2; engine++) {
        Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
        dsp_core_t *c = m->dsp->backend;
        for (unsigned pc = 0; pc < 0x50; pc++) m->dsp->ops->write_memory(m->dsp, 'P', pc, 0);
        c->pc = 0x40; c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
        c->interrupt_counter = 1; c->interrupt_is_pending[DSP_INTER_TRAP] = 1;
        c->interrupt_ipl[DSP_INTER_TRAP] = 3;
    }
    for (unsigned step = 0; step < ARRAY_SIZE(expected_pc); step++) {
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != expected_pc[step] || c->cycle_count != 2 * (step + 1)) {
                fprintf(stderr, "interrupt sequence engine=%u step=%u PC=%x/%x cycles=%u\n",
                        engine, step, c->pc, expected_pc[step], c->cycle_count); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_long_interrupt(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t pcs[] = {0x41, 0x42, 8, 0x20, 0x21, 0x43, 0x44};
    static const uint32_t cycles[] = {2, 4, 6, 10, 12, 16, 18};
    static const unsigned depths[] = {2, 2, 3, 3, 3, 2, 2};
    Machine *machines[] = {a, b};
    for (unsigned combined = 0; combined < 2; combined++) {
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            for (unsigned pc = 0; pc < 0x50; pc++) m->dsp->ops->write_memory(m->dsp, 'P', pc, 0);
            /* Warm an ordinary destination before entering an interrupt. A
             * pipeline control must return to dispatch, never chain into it. */
            m->dsp->ops->write_memory(m->dsp, 'P', 0x21, 4);
            c->pc = 0x20; c->registers[DSP_REG_SR] = 0;
            if (!engine) {for (unsigned i = 0; i < 2; i++) m->dsp->ops->step(m->dsp);}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            m->dsp->ops->write_memory(m->dsp, 'P', 8, 0x0d0020);
            c->registers[DSP_REG_SP] = 2;
            c->registers[DSP_REG_SSH] = 0x20; c->registers[DSP_REG_SSL] = 0;
            c->pc = 0x40; c->cycle_count = 0; c->num_inst = 0;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 0xa5;
            c->interrupt_counter = 1; c->interrupt_is_pending[DSP_INTER_TRAP] = 1;
            c->interrupt_ipl[DSP_INTER_TRAP] = 3;
            m->dsp->save_cycles = 0;
        }
        dspjit_test_reset_fallback_count();
        for (unsigned step = 0; step < ARRAY_SIZE(pcs); step++) {
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
                if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
                else if (!combined) {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
                else if (step == ARRAY_SIZE(pcs) - 1) m->dsp->ops->run(m->dsp, 17);
                else continue;
                if (c->pc != pcs[step] || c->cycle_count != cycles[step] ||
                    c->registers[DSP_REG_SP] != depths[step] ||
                    (step >= 2 && c->stack[0][3] != 0x43) ||
                    (step >= 2 && c->stack[1][3] != ((mode << DSP_SR_S0) | 0xa5)) ||
                    (step >= 5 && c->registers[DSP_REG_SR] != ((mode << DSP_SR_S0) | 0xa5))) {
                    fprintf(stderr, "long interrupt mode=%u engine=%u combined=%u step=%u PC=%x SP=%x SR=%x cycles=%u\n",
                            mode, engine, combined, step, c->pc, c->registers[DSP_REG_SP], c->registers[DSP_REG_SR], c->cycle_count); exit(1);
                }
            }
            if ((!combined || step == ARRAY_SIZE(pcs) - 1) &&
                (dspjit_test_fallback_count() || compare_machines(a, b))) exit(1);
            cases++;
        }
    }
}

static void check_native_interrupt_invalidation(Machine *a, Machine *b, unsigned mode)
{
    Machine *machines[] = {a, b};
    for (unsigned engine = 0; engine < 2; engine++) prepare(machines[engine], 0x0141c1, 3, 1, mode, false);
    for (unsigned phase = 0; phase < 4; phase++) {
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            /* Reuse the translation, then replace its extension and opcode. */
            if (phase == 2) m->dsp->ops->write_memory(m->dsp, 'P', 1, 5);
            if (phase == 3) m->dsp->ops->write_memory(m->dsp, 'P', 0, 0x200010);
            c->pc = 0; c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (3u << DSP_SR_I0) |
                (phase & 1 ? 1u << DSP_SR_LF : 0);
            c->registers[DSP_REG_LA] = 0x200;
            c->interrupt_counter = 1; c->interrupt_is_pending[DSP_INTER_TRAP] = 1;
            c->interrupt_ipl[DSP_INTER_TRAP] = 0;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_interrupt_rep(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t counts[] = {0, 1, 2, 0xffff, 0x10000};
    for (unsigned stage = 0; stage < 8; stage++)
    for (unsigned loop = 0; loop < 2; loop++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
    for (unsigned body = 0; body < 2; body++) {
        Machine *machines[] = {a, b};
        unsigned repetitions = counts[count] & 0xffff;
        if (!repetitions) repetitions = 65536;
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine];
            prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x20, 0);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x21, 0);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0x06c020 | (DSP_REG_R0 << 8));
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, body ? 0x200040 : 0);
            c->pc = 0x40; c->registers[DSP_REG_R0] = counts[count];
            c->registers[DSP_REG_LC] = 9; c->registers[DSP_REG_LA] = 0x200;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (loop << DSP_SR_LF);
            c->interrupt_state = stage < 6 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = stage < 6 ? stage : 0;
            c->interrupt_instr_fetch = 0x20; c->interrupt_save_pc = 0x60;
            c->interrupt_counter = stage >= 6 ? 1 : 0;
            c->interrupt_is_pending[DSP_INTER_TRAP] = stage >= 6;
            c->interrupt_ipl[DSP_INTER_TRAP] = stage == 7 ? 3 : 0;
            if (stage == 6) c->registers[DSP_REG_SR] |= 3u << DSP_SR_I0;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != 0x41 || !c->loop_rep || c->pc_on_rep ||
                c->registers[DSP_REG_LC] != repetitions || c->registers[DSP_REG_LCSAVE] != 9 ||
                c->cycle_count != 4 || c->interrupt_pipeline_count != (stage < 6 ? stage : 0) ||
                c->interrupt_counter != (stage >= 6 ? 1 : 0)) {
                fprintf(stderr, "REP setup engine=%u mode=%u stage=%u count=%x loop=%u\n",
                        engine, mode, stage, counts[count], loop); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        dspjit_test_reset_entry_count();
        /* The complete repeat can remain in one native entry. Neither a
         * pending request nor a disabled pipeline stage may step its body. */
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            if (!engine) {
                for (unsigned i = 0; i < repetitions; i++) {
                    m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;
                    if (i + 1 < repetitions && (c->pc != 0x41 || !c->loop_rep ||
                        c->interrupt_pipeline_count != (stage < 6 ? stage : 0) ||
                        c->interrupt_counter != (stage >= 6 ? 1 : 0))) exit(1);
                }
            } else {
                m->dsp->save_cycles = 0;
                m->dsp->ops->run(m->dsp, 2 * repetitions - 1);
            }
            unsigned expected_stage = stage < 6 ? (stage ? stage - 1 : 0) : stage == 7 ? 5 : 0;
            unsigned expected_state = stage > 0 && stage < 6 ? DSP_INTERRUPT_DISABLED :
                                      stage == 7 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            if (c->pc != (stage == 4 ? 0x20u : 0x42u) || c->loop_rep || c->pc_on_rep ||
                c->registers[DSP_REG_LC] != 9 || c->cycle_count != 4 + 2 * repetitions ||
                c->interrupt_pipeline_count != expected_stage || c->interrupt_state != expected_state ||
                c->interrupt_counter != (stage == 6 ? 1 : 0)) {
                fprintf(stderr, "REP completion engine=%u mode=%u stage=%u count=%x loop=%u PC=%x cycles=%u\n",
                        engine, mode, stage, counts[count], loop, c->pc, c->cycle_count); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        if (dspjit_test_entry_count() != 1) {
            fputs("interrupt REP body must use one native entry\n", stderr); exit(1);
        }
        cases += 2;
    }
}

static void check_native_interrupt_rep_cache(Machine *a, Machine *b, unsigned mode)
{
    Machine *machines[] = {a, b};
    for (unsigned engine = 0; engine < 2; engine++) {
        prepare(machines[engine], 0, 0, 1, mode, false);
        machines[engine]->dsp->ops->write_memory(machines[engine]->dsp, 'P', 0x40, 0x0602a0);
    }
    for (unsigned phase = 0; phase < 4; phase++) {
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = 0; c->pc_on_rep = 0;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | ((phase & 1) << DSP_SR_LF);
            c->registers[DSP_REG_LA] = 0x40; c->registers[DSP_REG_LC] = 9;
            c->interrupt_state = DSP_INTERRUPT_DISABLED; c->interrupt_pipeline_count = 5;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != (phase & 1 ? 0x20u : 0x41u) || c->pc_on_rep || !c->loop_rep ||
                c->registers[DSP_REG_LC] != (phase & 1 ? 1u : 2u) ||
                c->registers[DSP_REG_LCSAVE] != 9 || c->interrupt_pipeline_count != 5 ||
                c->cycle_count != 4 * (phase + 1)) {
                fprintf(stderr, "cached REP setup engine=%u mode=%u phase=%u PC=%x LC=%x\n",
                        engine, mode, phase, c->pc, c->registers[DSP_REG_LC]); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_memory_rep(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t counts[] = {0, 1, 2, 0xffff, 0x10000, 0x10001, 0xffffff};
    for (unsigned form = 0; form < 128; form++) {
        bool indirect = form >= 64; unsigned ea = form & 63, am = ea >> 3, r = ea & 7;
        if (indirect && am == 6 && r != 0 && r != 4) continue;
        for (unsigned space = 0; space < 2; space++)
        for (unsigned n = 0; n < ARRAY_SIZE(counts); n++)
        for (unsigned context = 0; context < 3; context++)
        for (unsigned modulo = 0; modulo < 2; modulo++) {
            uint32_t op = (indirect ? 0x064020 : 0x060020) | (ea << 8) | (space << 6);
            unsigned len = indirect && am == 6 ? 2 : 1;
            unsigned cycles = 4 + (indirect && am >= 5 ? 2 : 0);
            int delta = am == 0 ? -3 : am == 1 || am == 5 ? 3 : am == 2 || am == 7 ? -1 : am == 3 ? 1 : 0;
            uint32_t updated = modulo ? 0x40 | ((0x3f + delta) & 0x3f) : 0x7f + delta;
            uint32_t address = !indirect ? ea : am == 6 ? 0x90 : am == 5 || am == 7 ? updated : 0x7f;
            Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
                dsp_core_t *c = m->dsp->backend;
                c->pc = 0x40; c->registers[DSP_REG_LC] = 9;
                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 0xa5 | (context == 1 ? 1u << DSP_SR_LF : 0);
                c->registers[DSP_REG_LA] = context == 1 ? 0x40 + len - 1 : 0x200;
                c->registers[DSP_REG_R0 + r] = 0x7f;
                c->registers[DSP_REG_N0 + r] = 3; c->registers[DSP_REG_M0 + r] = modulo ? 0x3f : 0xffff;
                c->interrupt_state = context == 2 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
                c->interrupt_pipeline_count = context == 2 ? 5 : 0;
                m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', address, counts[n]);
                m->dsp->ops->write_memory(m->dsp, 'P', 0x40, op);
                m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 0x90);
                uint32_t expected[DSP_REG_MAX]; memcpy(expected, c->registers, sizeof(expected));
                expected[DSP_REG_LCSAVE] = 9;
                expected[DSP_REG_LC] = counts[n] ? counts[n] : 0x10000;
                uint32_t pc = 0x40 + len;
                if (indirect && am != 4 && am != 5 && am != 6) expected[DSP_REG_R0 + r] = updated;
                if (context == 1) {
                    expected[DSP_REG_LC] = (expected[DSP_REG_LC] - 1) & 0xffff;
                    if (expected[DSP_REG_LC]) pc = 0x20;
                    else {
                        expected[DSP_REG_SR] &= ~(1u << DSP_SR_LF);
                        expected[DSP_REG_LA] = 0; expected[DSP_REG_SP] = 0;
                        expected[DSP_REG_SSH] = 0; expected[DSP_REG_SSL] = 0;
                    }
                }
                if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
                else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
                if (c->pc != pc || c->cycle_count != cycles || !c->loop_rep || c->pc_on_rep ||
                    c->interrupt_pipeline_count != (context == 2 ? 5 : 0) || memcmp(expected, c->registers, sizeof(expected))) {
                    fprintf(stderr, "memory REP engine=%u mode=%u form=%u space=%u count=%x context=%u modulo=%u PC=%x/%x LC=%x/%x cycles=%u/%u\n",
                            engine, mode, form, space, counts[n], context, modulo, c->pc, pc,
                            c->registers[DSP_REG_LC], expected[DSP_REG_LC], c->cycle_count, cycles); exit(1);
                }
            }
            if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
            cases++;
        }
    }
}

static void check_native_memory_rep_completion(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t counts[] = {0, 1, 2, 0xffff, 0x10000, 0x10001, 0xffffff};
    for (unsigned space = 0; space < 2; space++)
    for (unsigned n = 0; n < ARRAY_SIZE(counts); n++)
    for (unsigned irq = 0; irq < 2; irq++) {
        Machine *machines[] = {a, b};
        unsigned total = ((counts[n] - 1) & 0xffff) + 1;
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->registers[DSP_REG_LC] = 9;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            c->registers[DSP_REG_LA] = 0x200;
            c->interrupt_state = irq ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq ? 5 : 0;
            m->dsp->ops->write_memory(m->dsp, space ? 'Y' : 'X', 0x12, counts[n]);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0x061220 | (space << 6));
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 0x200040);
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != 0x41 || c->cycle_count != 4 || c->registers[DSP_REG_LC] != (counts[n] ? counts[n] : 0x10000)) exit(1);
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        /* Pause immediately after the first masked decrement, then resume. */
        for (unsigned phase = 0; phase < 2; phase++) {
            unsigned iterations = phase ? total - 1 : 1;
            if (!iterations) continue;
            dspjit_test_reset_entry_count();
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
                if (!engine) {
                    for (unsigned i = 0; i < iterations; i++) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
                } else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 2 * iterations - 1);}
                bool ended = phase || total == 1;
                if (c->pc != (ended ? 0x42u : 0x41u) || c->loop_rep != !ended ||
                    c->registers[DSP_REG_LC] != (ended ? 9u : total - 1) ||
                    c->cycle_count != 4 + 2 * (phase ? total : 1) ||
                    c->interrupt_pipeline_count != (irq ? ended ? 4 : 5 : 0)) {
                    fprintf(stderr, "memory REP completion engine=%u mode=%u space=%u count=%x irq=%u phase=%u LC=%x cycles=%u\n",
                            engine, mode, space, counts[n], irq, phase, c->registers[DSP_REG_LC], c->cycle_count); exit(1);
                }
            }
            if (dspjit_test_fallback_count() || compare_machines(a, b) || dspjit_test_entry_count() != 1) exit(1);
            cases++;
        }
    }
}

static unsigned memory_rep_reads, memory_rep_read_len, memory_rep_read_cycles;
static uint32_t memory_rep_read_value;
static uint32_t memory_rep_read(dsp_core_t *c, uint32_t address)
{
    if (address != 0xffffc5 || c->pc != 0x40 || !c->loop_rep || c->pc_on_rep != 1 ||
        c->registers[DSP_REG_LCSAVE] != 9 || c->registers[DSP_REG_LC] != 9 ||
        c->cur_inst_len != memory_rep_read_len || c->instr_cycle != memory_rep_read_cycles) {
        fputs("memory REP peripheral read did not observe setup ordering\n", stderr); exit(1);
    }
    memory_rep_reads++;
    return memory_rep_read_value;
}

static void check_native_memory_rep_peripheral(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned eas[] = {0x20, 0x30, 0x34};
    static const uint32_t counts[] = {0, 1, 0x10001, 0xffffff};
    for (unsigned space = 0; space < 2; space++)
    for (unsigned ea = 0; ea < ARRAY_SIZE(eas); ea++)
    for (unsigned n = 0; n < ARRAY_SIZE(counts); n++) {
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        memory_rep_read_len = ea ? 2 : 1; memory_rep_read_cycles = ea ? 4 : 2;
        memory_rep_read_value = counts[n];
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->registers[DSP_REG_LC] = 9;
            c->registers[DSP_REG_R0] = 0xffffc5;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0x064020 | (eas[ea] << 8) | (space << 6));
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 0xffffc5);
            uint32_t (*saved)(dsp_core_t *, uint32_t) = space ? c->read_y_peripheral : c->read_peripheral;
            if (space) c->read_y_peripheral = memory_rep_read; else c->read_peripheral = memory_rep_read;
            memory_rep_reads = 0;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (space) c->read_y_peripheral = saved; else c->read_peripheral = saved;
            if (memory_rep_reads != 1 || c->pc != 0x40 + memory_rep_read_len ||
                c->cycle_count != memory_rep_read_cycles + 2 ||
                c->registers[DSP_REG_LC] != (counts[n] ? counts[n] : 0x10000)) exit(1);
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_rep_status(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t counts[] = {1, 2, 0x10000, 0x10001};
    static const uint32_t values[] = {0, 0xffffff, 0x800000, 0x10001, 0x400, 0x800, 0xc00, 0x18000};
    for (unsigned src = 0; src < 64; src++) {
        if (!((src >= DSP_REG_X0 && src <= DSP_REG_B) || (src >= DSP_REG_R0 && src <= DSP_REG_M7))) continue;
        for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
        for (unsigned value = 0; value < ARRAY_SIZE(values); value++)
        for (unsigned endpoint = 0; endpoint < 3; endpoint++) {
            Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
                dsp_core_t *c = m->dsp->backend;
                c->pc = 0x40; c->loop_rep = 1; c->pc_on_rep = 0;
                c->registers[DSP_REG_LC] = counts[count]; c->registers[DSP_REG_LCSAVE] = 9;
                c->registers[DSP_REG_LA] = endpoint == 0 ? 0x200 : endpoint == 1 ? 0x40 : 0x3f;
                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 0x80;
                if (src == DSP_REG_A || src == DSP_REG_B) {
                    c->registers[DSP_REG_A0 + (src & 1)] = 0;
                    c->registers[DSP_REG_A1 + (src & 1)] = values[value];
                    c->registers[DSP_REG_A2 + (src & 1)] = value == 2 ? 1 : values[value] & 0x800000 ? 0xff : 0;
                } else c->registers[src] = values[value] & ((src == DSP_REG_A2 || src == DSP_REG_B2) ? 0xff : 0xffffff);
                m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0x04c0b9 | (src << 8));
                uint32_t expected[DSP_REG_MAX]; memcpy(expected, c->registers, sizeof(expected));
                bool independent = src == DSP_REG_X0 && endpoint == 0;
                if (independent) {
                    expected[DSP_REG_SR] = values[value] & 0x1af7f;
                    expected[DSP_REG_LC] = (counts[count] - 1) & 0xffff;
                    if (!expected[DSP_REG_LC]) expected[DSP_REG_LC] = 9;
                }
                if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
                else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
                if (independent && (memcmp(expected, c->registers, sizeof(expected)) ||
                    c->pc != (((counts[count] - 1) & 0xffff) ? 0x40u : 0x41u) ||
                    c->cycle_count != 2 || c->loop_rep != (((counts[count] - 1) & 0xffff) != 0))) {
                    fputs("REP status independent oracle failed\n", stderr); exit(1);
                }
            }
            if (dspjit_test_fallback_count() || compare_machines(a, b)) {
                fprintf(stderr, "REP status mode=%u src=%u count=%x value=%x endpoint=%u fallback=%llu\n",
                        mode, src, counts[count], values[value], endpoint,
                        (unsigned long long)dspjit_test_fallback_count()); exit(1);
            }
            cases++;
        }
    }
}

static void check_native_rep_status_cache(Machine *a, Machine *b, unsigned mode)
{
    for (unsigned restored = 0; restored < 4; restored++)
    for (unsigned lf = 0; lf < 2; lf++) for (unsigned flags = 0; flags < 2; flags++)
    for (unsigned raw = 0; raw < 2; raw++) for (unsigned irq = 0; irq < 2; irq++) {
        Machine *machines[] = {a, b};
        uint32_t wanted = (restored << DSP_SR_S0) | (lf << DSP_SR_LF) | (flags ? 0xa5 : 0);
        uint32_t word = mode == 1 ? wanted << 1 : mode == 2 ? wanted >> 1 : wanted;
        uint32_t expected_sr = mode << DSP_SR_S0;
        for (unsigned iteration = 0; iteration < 3; iteration++) {
            unsigned scale = (expected_sr >> DSP_SR_S0) & 3;
            expected_sr = (scale == 1 ? word >> 1 : scale == 2 ? word << 1 : word) & 0x1af7f;
        }
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0x04c0b9 | (DSP_REG_A << 8));
            c->pc = 0x40; c->loop_rep = 1; c->registers[DSP_REG_LC] = 2;
            c->registers[DSP_REG_LCSAVE] = 9; c->registers[DSP_REG_LA] = 0x200;
            c->registers[DSP_REG_A0] = c->registers[DSP_REG_A1] = c->registers[DSP_REG_A2] = 0;
            if (!engine) m->dsp->ops->step(m->dsp);
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
        }
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = 1; c->pc_on_rep = 0;
            c->registers[DSP_REG_LC] = raw ? 0x10003 : 3;
            c->registers[DSP_REG_LCSAVE] = 9; c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            c->registers[DSP_REG_A1] = word; c->cycle_count = 0; c->num_inst = 0;
            c->interrupt_state = irq ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq ? 5 : 0;
            if (!engine) {for (unsigned i = 0; i < 3; i++) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 5);}
            if (c->pc != 0x41 || c->loop_rep || c->registers[DSP_REG_LC] != 9 ||
                c->registers[DSP_REG_SR] != expected_sr || c->cycle_count != 6 ||
                c->interrupt_pipeline_count != (irq ? 4 : 0)) {
                fprintf(stderr, "cached REP status engine=%u mode=%u restored=%u LF=%u flags=%u raw=%u irq=%u SR=%x/%x cycles=%u\n",
                        engine, mode, restored, lf, flags, raw, irq, c->registers[DSP_REG_SR], expected_sr, c->cycle_count); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_cold_control(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {5, 0x84, 0x86, 0x87};
    static const unsigned counts[] = {0, 1, 2, 0xffff};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned endpoint = 0; endpoint < 3; endpoint++)
    for (unsigned lc = 0; lc < ARRAY_SIZE(counts); lc++)
    for (unsigned irq = 0; irq < 6; irq++) for (unsigned flags = 0; flags < 4; flags++) {
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend; c->exception_debugging = false;
            c->pc = 0x40; c->registers[DSP_REG_LC] = counts[lc];
            c->registers[DSP_REG_LA] = endpoint ? 0x40 : 0x200;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (flags * 0x55) |
                (endpoint ? 1u << DSP_SR_LF : 0) | (endpoint == 2 ? 1u << DSP_SR_FV : 0);
            c->interrupt_state = irq == 3 || irq == 4 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq == 3 ? 5 : 0;
            c->interrupt_instr_fetch = 4; c->interrupt_save_pc = 0x60;
            c->interrupt_ipl[DSP_INTER_ILLEGAL] = irq == 1 ? -1 : irq == 2 ? 0 : 3;
            if (irq == 2) c->registers[DSP_REG_SR] |= 3u << DSP_SR_I0;
            c->interrupt_is_pending[DSP_INTER_TRAP] = irq == 5;
            c->interrupt_counter = irq == 5 ? 1 : 0;
            c->interrupt_ipl[DSP_INTER_TRAP] = 3;
            m->dsp->ops->write_memory(m->dsp, 'P', 4, 0);
            m->dsp->ops->write_memory(m->dsp, 'P', 5, 0);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, ops[op]);
            DspDecoded decoded; dsp56k_decode(c, 0x40, &decoded);
            if (!decoded.control || decoded.len != 1 || !decoded.emu) exit(1);
            uint32_t expected[DSP_REG_MAX], stack[2][16];
            memcpy(expected, c->registers, sizeof(expected)); memcpy(stack, c->stack, sizeof(stack));
            uint32_t pc = 0x41;
            if (endpoint) {
                expected[DSP_REG_LC] = (counts[lc] - 1) & 0xffff;
                if (!expected[DSP_REG_LC] && endpoint == 1) {
                    expected[DSP_REG_SR] &= ~((1u << DSP_SR_LF) | (1u << DSP_SR_FV));
                    expected[DSP_REG_LA] = 0; expected[DSP_REG_SP] = 0;
                    expected[DSP_REG_SSH] = 0; expected[DSP_REG_SSL] = 0;
                } else pc = 0x20;
            }
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != pc || c->cycle_count != (op >= 2 ? 10u : op == 1 ? 4u : 2u) || c->is_idle ||
                memcmp(expected, c->registers, sizeof(expected)) || memcmp(stack, c->stack, sizeof(stack))) {
                fprintf(stderr, "cold control engine=%u mode=%u op=%x endpoint=%u LC=%x irq=%u flags=%u PC=%x/%x cycles=%u\n",
                        engine, mode, ops[op], endpoint, counts[lc], irq, flags, c->pc, pc, c->cycle_count); exit(1);
            }
            if (op == 0 && irq == 0 && (c->interrupt_state != DSP_INTERRUPT_DISABLED ||
                c->interrupt_pipeline_count != 5 || c->interrupt_instr_fetch != 4 || c->interrupt_counter)) exit(1);
            if (op == 0 && irq == 2 && (c->interrupt_state != DSP_INTERRUPT_NONE ||
                c->interrupt_counter != 1 || !c->interrupt_is_pending[DSP_INTER_ILLEGAL])) exit(1);
        }
        dsp_core_t *ca = a->dsp->backend, *cb = b->dsp->backend;
        if (dspjit_test_fallback_count() || compare_machines(a, b) ||
            ca->interrupt_instr_fetch != cb->interrupt_instr_fetch || ca->interrupt_save_pc != cb->interrupt_save_pc) exit(1);
        cases++;
    }
}

static void check_native_ill_sequence(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned pcs[] = {0x41, 0x42, 4, 5, 0x43, 0x44, 0x45};
    Machine *machines[] = {a, b};
    for (unsigned engine = 0; engine < 2; engine++) {
        Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
        dsp_core_t *c = m->dsp->backend;
        for (unsigned pc = 0; pc < 0x50; pc++) m->dsp->ops->write_memory(m->dsp, 'P', pc, 0);
        m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 5);
        c->pc = 0x41; c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
        if (!engine) m->dsp->ops->step(m->dsp);
        else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
        c->pc = 0x40; c->cycle_count = 0; c->num_inst = 0;
        c->exception_debugging = false; c->interrupt_ipl[DSP_INTER_ILLEGAL] = 3;
    }
    dspjit_test_reset_fallback_count();
    for (unsigned step = 0; step < ARRAY_SIZE(pcs); step++) {
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != pcs[step] || c->cycle_count != 2 * (step + 1) || c->is_idle ||
                c->registers[DSP_REG_SP] != 2 || c->registers[DSP_REG_SR] != mode << DSP_SR_S0) exit(1);
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_rep_first_pass(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {0, 0x200040, 0x200080, 0x0141c1, 0x04c4b9,
        0x0602a0, 0x060020, 0x064020 | (0x30 << 8), 0x0c0020, 0x0d0020,
        0x000004, 0x00000c, 0x000084, 0x000086, 0x000087, 0x000200};
    static const unsigned counts[] = {0, 1, 2, 0x10000, 0x10001, 0xffffff};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
    for (unsigned endpoint = 0; endpoint < 3; endpoint++)
    for (unsigned irq = 0; irq < 3; irq++) for (unsigned active = 0; active < 2; active++) {
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = active; c->pc_on_rep = 1;
            c->registers[DSP_REG_LC] = counts[count]; c->registers[DSP_REG_LCSAVE] = 9;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 0xa5 | (endpoint ? 1u << DSP_SR_LF : 0);
            c->registers[DSP_REG_X0] = (mode << DSP_SR_S0) | 0x80;
            c->interrupt_state = irq == 1 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq == 1 ? 5 : 0;
            c->interrupt_is_pending[DSP_INTER_TRAP] = irq == 2;
            c->interrupt_counter = irq == 2 ? 1 : 0;
            c->interrupt_ipl[DSP_INTER_TRAP] = 3;
            m->dsp->ops->write_memory(m->dsp, 'X', 0, 2);
            m->dsp->ops->write_memory(m->dsp, 'X', 0x90, 2);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, ops[op]);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, op == 7 ? 0x90 : 3);
            DspDecoded decoded; dsp56k_decode(c, 0x40, &decoded);
            c->registers[DSP_REG_LA] = endpoint ? 0x40 + decoded.len - 1 : 0x200;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (op == 0 && !endpoint && active && (c->pc != 0x41 || c->pc_on_rep ||
                !c->loop_rep || c->registers[DSP_REG_LC] != (counts[count] ? counts[count] : 0x10000) ||
                c->cycle_count != 1 || c->interrupt_counter != (irq == 2 ? 1 : 0) ||
                c->interrupt_pipeline_count != (irq == 1 ? 5 : 0))) {
                fputs("REP first-pass independent oracle failed\n", stderr); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) {
            fprintf(stderr, "REP first pass mode=%u op=%x LC=%x endpoint=%u irq=%u active=%u fallback=%llu\n",
                    mode, ops[op], counts[count], endpoint, irq, active,
                    (unsigned long long)dspjit_test_fallback_count()); exit(1);
        }
        cases++;
    }
}

static void check_native_rep_first_cache(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {0, 0x0141c1, 0x04c4b9, 0x0602a0, 0x86};
    static const unsigned counts[] = {0, 1, 2, 0x10001};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned old_lf = 0; old_lf < 2; old_lf++)
    for (unsigned new_lf = 0; new_lf < 2; new_lf++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++) {
        Machine *machines[] = {a, b};
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, ops[op]);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 3);
            c->pc = 0x40; c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (old_lf << DSP_SR_LF);
            c->registers[DSP_REG_X0] = c->registers[DSP_REG_SR]; c->registers[DSP_REG_LA] = 0x200;
            c->interrupt_state = DSP_INTERRUPT_DISABLED; c->interrupt_pipeline_count = 5;
            if (!engine) m->dsp->ops->step(m->dsp);
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
        }
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = 1; c->pc_on_rep = 1;
            c->registers[DSP_REG_LC] = counts[count]; c->registers[DSP_REG_LCSAVE] = 9;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (new_lf << DSP_SR_LF);
            c->registers[DSP_REG_X0] = c->registers[DSP_REG_SR];
            c->interrupt_state = DSP_INTERRUPT_DISABLED; c->interrupt_pipeline_count = 5;
            DspDecoded decoded; dsp56k_decode(c, 0x40, &decoded);
            c->registers[DSP_REG_LA] = 0x40 + decoded.len - 1;
            c->cycle_count = 0; c->num_inst = 0;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) {
            fprintf(stderr, "cached REP first pass mode=%u op=%x oldLF=%u newLF=%u count=%x\n",
                    mode, ops[op], old_lf, new_lf, counts[count]); exit(1);
        }
        cases++;
    }
}

static void check_native_rep_first_resume(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned counts[] = {1, 2, 0x10001};
    for (unsigned n = 0; n < ARRAY_SIZE(counts); n++) {
        unsigned iterations = ((counts[n] - 1) & 0xffff) + 1;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 0x200040);
            c->pc = 0x40; c->loop_rep = 1; c->pc_on_rep = 1;
            c->registers[DSP_REG_LC] = counts[n]; c->registers[DSP_REG_LCSAVE] = 9;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0; c->registers[DSP_REG_LA] = 0x200;
            c->interrupt_state = DSP_INTERRUPT_DISABLED; c->interrupt_pipeline_count = 5;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->pc != 0x41 || c->pc_on_rep || !c->loop_rep || c->registers[DSP_REG_LC] != counts[n] ||
                c->cycle_count != 1 || c->interrupt_pipeline_count != 5) exit(1);
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        dspjit_test_reset_entry_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            if (!engine) {for (unsigned i = 0; i < iterations; i++) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, iterations);}
            if (c->pc != 0x42 || c->loop_rep || c->pc_on_rep || c->registers[DSP_REG_LC] != 9 ||
                c->cycle_count != 1 + iterations || c->interrupt_pipeline_count != 4) exit(1);
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b) || dspjit_test_entry_count() != 1) exit(1);
        cases += 2;
    }
}

static void check_y_pp_absent(Machine *a, Machine *b, unsigned mode)
{
    for (unsigned set = 0; set < 2; set++) for (unsigned port = 0; port < 64; port++) {
        unsigned bit = port % 24;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 0xa5;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, 0x0b80c0 | (port << 8) | (set << 5) | bit);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 0x80);
            uint32_t expected[DSP_REG_MAX]; memcpy(expected, c->registers, sizeof(expected));
            if (set) {expected[DSP_REG_SP] = 3; expected[DSP_REG_SSH] = 0x42; expected[DSP_REG_SSL] = expected[DSP_REG_SR];}
            uint32_t (*saved_x)(dsp_core_t *, uint32_t) = c->read_peripheral;
            uint32_t (*saved_y)(dsp_core_t *, uint32_t) = c->read_y_peripheral;
            c->read_peripheral = qq_test_read; c->read_y_peripheral = NULL;
            qq_callback_value = 0; qq_reads = 0;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            c->read_peripheral = saved_x; c->read_y_peripheral = saved_y;
            if (qq_reads || c->pc != (set ? 0x80u : 0x42u) || c->cycle_count != 6 ||
                memcmp(expected, c->registers, sizeof(expected))) {
                fputs("absent Y:pp call must use open-bus policy without reading X\n", stderr); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_rep_cold(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {5, 0x84, 0x86, 0x87};
    static const unsigned counts[] = {0, 1, 2, 0x10000, 0x10001, 0xffffff};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
    for (unsigned endpoint = 0; endpoint < 3; endpoint++)
    for (unsigned irq = 0; irq < 3; irq++) for (unsigned flags = 0; flags < 4; flags++) {
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        bool ended = !((counts[count] - 1) & 0xffff);
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = 1; c->pc_on_rep = 0; c->exception_debugging = false;
            c->registers[DSP_REG_LC] = counts[count]; c->registers[DSP_REG_LCSAVE] = 9;
            c->registers[DSP_REG_LA] = endpoint == 1 ? 0x3f : endpoint == 2 ? 0x40 : 0x200;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (flags * 0x55) | (endpoint ? 1u << DSP_SR_LF : 0);
            c->interrupt_state = irq == 1 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq == 1 ? 5 : 0;
            c->interrupt_ipl[DSP_INTER_ILLEGAL] = irq == 2 ? 0 : 3;
            if (irq == 2) c->registers[DSP_REG_SR] |= 3u << DSP_SR_I0;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, ops[op]);
            uint32_t expected[DSP_REG_MAX]; memcpy(expected, c->registers, sizeof(expected));
            if (!endpoint) expected[DSP_REG_LC] = ended ? 9 : (counts[count] - 1) & 0xffff;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->is_idle || c->pc_on_rep || c->cycle_count != (op >= 2 ? 10u : op == 1 ? 4u : 2u) ||
                (!endpoint && (c->pc != (ended ? 0x41u : 0x40u) || c->loop_rep != !ended ||
                memcmp(expected, c->registers, sizeof(expected))))) {
                fputs("REP cold-control independent retirement oracle failed\n", stderr); exit(1);
            }
            if (!endpoint && op == 0) {
                unsigned counter = !ended || irq != 0;
                unsigned state = irq == 1 || (ended && irq == 0) ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
                unsigned pipeline = irq == 1 ? ended ? 4 : 5 : ended && irq == 0 ? 5 : 0;
                if (c->interrupt_counter != counter || c->interrupt_state != state || c->interrupt_pipeline_count != pipeline) exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) {
            fprintf(stderr, "REP cold mode=%u op=%x count=%x endpoint=%u irq=%u flags=%u fallback=%llu\n",
                    mode, ops[op], counts[count], endpoint, irq, flags,
                    (unsigned long long)dspjit_test_fallback_count()); exit(1);
        }
        cases++;
    }
}

static void check_native_rep_cold_cache(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {5, 0x84, 0x86, 0x87};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned lf = 0; lf < 2; lf++) for (unsigned irq = 0; irq < 2; irq++) {
        Machine *machines[] = {a, b};
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 0, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend; c->exception_debugging = false;
            c->pc = 0x40; c->loop_rep = 1; c->registers[DSP_REG_LC] = 3;
            c->registers[DSP_REG_LCSAVE] = 9; c->registers[DSP_REG_LA] = 0x200;
            c->registers[DSP_REG_SR] = mode << DSP_SR_S0;
            c->interrupt_ipl[DSP_INTER_ILLEGAL] = 3;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, ops[op]);
            if (!engine) m->dsp->ops->step(m->dsp);
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
        }
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = 1; c->pc_on_rep = 0;
            c->registers[DSP_REG_LC] = 2; c->registers[DSP_REG_LCSAVE] = 9;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (lf << DSP_SR_LF);
            c->cycle_count = 0; c->num_inst = 0;
            c->power_state = DSP_POWER_RUNNING;
            c->interrupt_counter = 0; memset(c->interrupt_is_pending, 0, sizeof(c->interrupt_is_pending));
            c->interrupt_state = irq ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq ? 5 : 0;
            if (!engine) {for (unsigned i = 0; i < 2; i++) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, op >= 2 ? 19 : op == 1 ? 7 : 3);}
            /* A parked iteration only continues here for WAIT with an
             * already accepted interrupt pipeline; STOP always stays parked. */
            bool twice = op < 2 || (op == 2 && irq);
            if (c->pc != (twice ? 0x41u : 0x40u) || c->loop_rep != !twice ||
                c->is_idle || c->registers[DSP_REG_LC] != (twice ? 9u : 1u) ||
                c->cycle_count != (op >= 2 ? (twice ? 20u : 10u) : op == 1 ? 8u : 4u))
                exit(1);
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_rep_events(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {0x200, 6, 1, 2, 3, 14, 15, 0x0bf081, 0x0af081, 0x0be081, 0x0ae081, 0x300, 0x10};
    static const unsigned counts[] = {0, 1, 2, 0x10001};
    static const unsigned flags[] = {0,1,2,4,8,16,32,64,128,255,0x55,0xaa,0x7f,0xfe,0x3f,0xc0};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++)
    for (unsigned cc = 0; cc < (op >= 11 ? 16u : 1u); cc++)
    for (unsigned flag = 0; flag < ARRAY_SIZE(flags); flag++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
    for (unsigned endpoint = 0; endpoint < 3; endpoint++) for (unsigned irq = 0; irq < 3; irq++) {
        bool debug = op == 0 || op == 11, trap = op == 1 || op == 12;
        bool taken = op < 11 || register_branch_condition(cc, flags[flag]);
        bool event = !debug && taken;
        unsigned cycles = debug ? op == 11 ? 10 : 2 : trap ? 18 :
                          ops[op] == 14 || ops[op] == 15 ? 8 : ops[op] > 15 ? 4 : 2;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, ops[op] | cc, 0x20, 1, mode, false);
            dsp_core_t *c = m->dsp->backend; c->exception_debugging = false;
            DspDecoded decoded; dsp56k_decode(c, 0, &decoded);
            uint32_t pc = flag & 1 ? DSP_PRAM_SIZE - decoded.len : 0x40;
            c->pc = pc; c->loop_rep = 1; c->pc_on_rep = 0;
            c->registers[DSP_REG_LC] = counts[count]; c->registers[DSP_REG_LCSAVE] = 9;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | flags[flag] | (endpoint ? 1u << DSP_SR_LF : 0);
            c->registers[DSP_REG_LA] = endpoint == 1 ? pc - 1 : endpoint == 2 ? pc + decoded.len - 1 : 0x200;
            c->interrupt_state = irq == 1 ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq == 1 ? 5 : 0;
            unsigned index = trap ? DSP_INTER_TRAP : DSP_INTER_ILLEGAL;
            c->interrupt_ipl[index] = irq == 2 ? 0 : 3;
            if (irq == 2) c->registers[DSP_REG_SR] |= 3u << DSP_SR_I0;
            m->dsp->ops->write_memory(m->dsp, 'P', pc, ops[op] | cc);
            if (decoded.len == 2) m->dsp->ops->write_memory(m->dsp, 'P', pc + 1, 0x20);
            uint32_t expected[DSP_REG_MAX], stack[2][16];
            memcpy(expected, c->registers, sizeof(expected)); memcpy(stack, c->stack, sizeof(stack));
            bool ended = !((counts[count] - 1) & 0xffff);
            if (!endpoint) expected[DSP_REG_LC] = ended ? 9 : (counts[count] - 1) & 0xffff;
            if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            if (c->is_idle != (debug && taken) || c->cycle_count != cycles ||
                (!endpoint && (c->pc != pc + (ended ? decoded.len : 0) || c->loop_rep != !ended ||
                memcmp(expected, c->registers, sizeof(expected)) || memcmp(stack, c->stack, sizeof(stack))))) {
                fprintf(stderr, "REP event oracle engine=%u mode=%u op=%x flags=%x count=%x endpoint=%u irq=%u PC=%x cycles=%u\n",
                        engine, mode, ops[op] | cc, flags[flag], counts[count], endpoint, irq, c->pc, c->cycle_count); exit(1);
            }
            if (!endpoint) {
                unsigned counter = event && (!ended || irq != 0);
                unsigned state = irq == 1 || (ended && irq == 0 && event) ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
                unsigned pipeline = irq == 1 ? ended ? 4 : 5 : ended && irq == 0 && event ? 5 : 0;
                if (c->interrupt_counter != counter || c->interrupt_state != state || c->interrupt_pipeline_count != pipeline) exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) {
            fprintf(stderr, "REP event fallback/state op=%x mode=%u\n", ops[op] | cc, mode); exit(1);
        }
        cases++;
    }
}

static void check_native_rep_event_resume(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t ops[] = {0x200, 0x308, 6, 3, 15};
    static const unsigned cycles[] = {2, 10, 18, 2, 8};
    for (unsigned op = 0; op < ARRAY_SIZE(ops); op++) for (unsigned irq = 0; irq < 2; irq++) {
        Machine *machines[] = {a, b};
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, ops[op], 0x20, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->pc = 0x40; c->loop_rep = 1; c->registers[DSP_REG_LC] = 3;
            c->registers[DSP_REG_LCSAVE] = 9; c->registers[DSP_REG_LA] = 0x200;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 1;
            c->interrupt_ipl[DSP_INTER_TRAP] = c->interrupt_ipl[DSP_INTER_ILLEGAL] = 3;
            m->dsp->ops->write_memory(m->dsp, 'P', 0x40, ops[op]);
            m->dsp->ops->write_memory(m->dsp, 'P', 0x41, 0x20);
            if (!engine) m->dsp->ops->step(m->dsp);
            else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
            c->is_idle = false; c->cycle_count = 0; c->num_inst = 0;
            c->registers[DSP_REG_LC] = 2; c->pc = 0x40;
            c->interrupt_counter = 0; memset(c->interrupt_is_pending, 0, sizeof(c->interrupt_is_pending));
            c->interrupt_state = irq ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count = irq ? 5 : 0;
        }
        dspjit_test_reset_fallback_count();
        for (unsigned phase = 0; phase < 2; phase++) {
            for (unsigned engine = 0; engine < 2; engine++) {
                Machine *m = machines[engine]; dsp_core_t *c = m->dsp->backend;
                /* Test-harness resume of the modeled debug halt, not a new
                 * hardware wake mechanism. Reuse the warmed code across LF. */
                c->is_idle = false;
                c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | 1 | (phase << DSP_SR_LF);
                if (!engine) {m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle;}
                else {m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1);}
                bool debug = op < 2, ended = phase != 0;
                unsigned state = irq || (ended && !debug) ? DSP_INTERRUPT_DISABLED : DSP_INTERRUPT_NONE;
                unsigned pipeline = irq ? ended ? 4 : 5 : ended && !debug ? 5 : 0;
                unsigned counter = !debug && (!ended || irq);
                if (c->pc != (ended ? op == 4 ? 0x42u : 0x41u : 0x40u) ||
                    c->loop_rep != !ended || c->registers[DSP_REG_LC] != (ended ? 9u : 1u) ||
                    c->is_idle != debug || c->cycle_count != cycles[op] * (phase + 1) ||
                    c->interrupt_state != state || c->interrupt_pipeline_count != pipeline || c->interrupt_counter != counter) {
                    fputs("REP event resume oracle failed\n", stderr); exit(1);
                }
            }
            if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
            cases++;
        }
    }
}

static void check_native_rep_branches(Machine *a, Machine *b, unsigned mode)
{
    static const struct { uint32_t op; int cc_shift; } forms[] = {
        {0x0e0020,12},{0x0f0020,12},{0x0ad0a0,0},{0x0bd0a0,0},
        {0x0d1040,0},{0x050410,12},{0x0d1840,0},
        {0x0d1000,0},{0x050010,12},{0x0d1800,0},{0x210,0},
        {0x0c0020,-1},{0x0d0020,-1},{0x0ad080,-1},{0x0bd080,-1},
        {0x0d10c0,-1},{0x050c10,-1},{0x0d18c0,-1},
        {0x0d1080,-1},{0x050810,-1},{0x0d1880,-1},{4,-1},{12,-1},
        {0x0ac400,-2},{0x0bc400,-2},{0x0cc480,-2},{0x0dc480,-2},
        {0x0a2080,-2},{0x0b2080,-2},{0x0ca080,-2},{0x0da080,-2},
        {0x0a20c0,-2},{0x0b20c0,-2},{0x0ca0c0,-2},{0x0da0c0,-2},
        {0x0a8580,-2},{0x0b8580,-2},{0x0cc500,-2},{0x0dc500,-2},
        {0x0a85c0,-2},{0x0b85c0,-2},{0x018580,-2},{0x01c580,-2},
        {0x048500,-2},{0x048580,-2},
        {0x0a5880,-2},{0x0b5880,-2},{0x0c9800,-2},{0x0d9800,-2}
    };
    static const unsigned flags[] = {0,0xff,8,2}, counts[] = {1,2,0x10001};
    for (unsigned form = 0; form < ARRAY_SIZE(forms); form++)
    for (unsigned cond = 0; cond < (forms[form].cc_shift >= 0 ? 16u : forms[form].cc_shift == -2 ? 2u : 1u); cond++)
    for (unsigned flag = 0; flag < ARRAY_SIZE(flags); flag++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
    for (unsigned endpoint = 0; endpoint < 3; endpoint++)
    for (unsigned irq = 0; irq < 3; irq++) for (unsigned boundary = 0; boundary < 2; boundary++) {
        uint32_t op = forms[form].op | (forms[form].cc_shift >= 0 ? cond << forms[form].cc_shift : forms[form].cc_shift == -2 ? cond << 5 : 0);
        Machine *machines[] = {a,b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, op, 0x20, 1, mode, false);
            dsp_core_t *c = m->dsp->backend; c->exception_debugging = false;
            DspDecoded d; dsp56k_decode(c,0,&d);
            if (!d.control || !(d.name[0]=='j' || d.name[0]=='b' || !strcmp(d.name,"rti") || !strcmp(d.name,"rts"))) {
                fprintf(stderr,"bad REP branch fixture opcode %x name=%s\n",op,d.name);exit(1);
            }
            uint32_t pc = boundary ? DSP_PRAM_SIZE-d.len : 0x40;
            c->pc=pc;c->loop_rep=1;c->pc_on_rep=0;
            c->registers[DSP_REG_LC]=counts[count];c->registers[DSP_REG_LCSAVE]=9;
            c->registers[DSP_REG_LA]=endpoint==1?pc+d.len-1:endpoint==2?pc-1:0x200;
            c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|flags[flag]|(endpoint?1u<<DSP_SR_LF:0);
            c->registers[DSP_REG_X0]=flag&1?0xffffff:0;
            c->registers[DSP_REG_R0]=0x20;c->registers[DSP_REG_M0]=0xffff;
            c->interrupt_state=irq==1?DSP_INTERRUPT_DISABLED:irq==2?DSP_INTERRUPT_LONG:DSP_INTERRUPT_NONE;
            c->interrupt_pipeline_count=irq==1?5:irq==2?3:0;
            if(irq==1){c->registers[DSP_REG_SP]=15;c->stack[0][15]=c->registers[DSP_REG_SSH];}
            m->dsp->ops->write_memory(m->dsp,'X',0x20,flag&1?0xffffff:0);
            m->dsp->ops->write_memory(m->dsp,'Y',0x20,flag&1?0:0xffffff);
            m->dsp->ops->write_memory(m->dsp,'P',pc,op);
            if(d.len>1)m->dsp->ops->write_memory(m->dsp,'P',pc+1,0x20);
            if(d.len>2)m->dsp->ops->write_memory(m->dsp,'P',pc+2,0x30);
            uint32_t (*saved_x)(dsp_core_t*,uint32_t)=c->read_peripheral;
            uint32_t (*saved_y)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            c->read_peripheral=qq_test_read;c->read_y_peripheral=qq_test_read;
            qq_callback_value=flag&1?0xffffff:0;qq_reads=qq_writes=0;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            c->read_peripheral=saved_x;c->read_y_peripheral=saved_y;
            unsigned expected_reads=(strstr(d.name,":pp")||strstr(d.name,":qq"))?1:0;
            if(qq_reads!=expected_reads||qq_writes){fputs("REP branch repeated peripheral read\n",stderr);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b)){
            fprintf(stderr,"REP branch form=%u op=%x mode=%u flags=%x count=%x endpoint=%u irq=%u boundary=%u fallback=%llu\n",form,op,mode,flags[flag],counts[count],endpoint,irq,boundary,(unsigned long long)dspjit_test_fallback_count());exit(1);
        }
        cases++;
    }
}

static void check_native_rep_equal_target(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned counts[] = {1,2,0x10001};
    for(unsigned kind=0;kind<4;kind++)for(unsigned taken=0;taken<2;taken++)
    for(unsigned count=0;count<ARRAY_SIZE(counts);count++) {
        bool call=kind&1,bit=kind>=2;
        unsigned len=bit?2:1,cycles=bit?6:4;
        uint32_t op=bit?(call?0x0bc400:0x0ac400):(call?0x0f0000:0x0e0000)|(0x40+len);
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++) {
            Machine *m=machines[engine];prepare(m,op,0x40+len,1,mode,false);
            dsp_core_t *c=m->dsp->backend;c->pc=0x40;c->loop_rep=1;
            c->registers[DSP_REG_LC]=counts[count];c->registers[DSP_REG_LCSAVE]=9;
            c->registers[DSP_REG_LA]=0x200;c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(taken?0:1);
            c->registers[DSP_REG_X0]=taken?0:1;
            m->dsp->ops->write_memory(m->dsp,'P',0x40,op);
            if(bit)m->dsp->ops->write_memory(m->dsp,'P',0x41,0x40+len);
            uint32_t regs[DSP_REG_MAX],stack[2][16];memcpy(regs,c->registers,sizeof(regs));memcpy(stack,c->stack,sizeof(stack));
            bool ended=!((counts[count]-1)&0xffff);
            regs[DSP_REG_LC]=ended?9:(counts[count]-1)&0xffff;
            if(call&&taken){regs[DSP_REG_SP]=3;regs[DSP_REG_SSH]=0x40+len;regs[DSP_REG_SSL]=regs[DSP_REG_SR];stack[0][3]=0x40+len;stack[1][3]=regs[DSP_REG_SR];}
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            if(c->pc!=0x40+((taken||ended)?len:0)||c->loop_rep!=!ended||c->cycle_count!=cycles||
               memcmp(regs,c->registers,sizeof(regs))||memcmp(stack,c->stack,sizeof(stack))){
                fprintf(stderr,"REP equal-target oracle engine=%u mode=%u kind=%u taken=%u count=%x PC=%x\n",engine,mode,kind,taken,counts[count],c->pc);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_native_rep_loop_setup(Machine *a, Machine *b, unsigned mode)
{
    uint32_t ops[512];unsigned total=0;
    const uint32_t fixed[]={0x060080,0x060180,0x060280,0x060090,0x060190,0x060290,0x0600a0,0x0601a0,0x0602a0,0x203,0x202,0x8c};
    for(unsigned i=0;i<ARRAY_SIZE(fixed);i++)ops[total++]=fixed[i];
    for(unsigned reg=0;reg<64;reg++)if((reg>=DSP_REG_X0&&reg<=DSP_REG_B)||(reg>=DSP_REG_R0&&reg<=DSP_REG_M7)||(reg>=DSP_REG_SR&&reg<=DSP_REG_LC)){
        ops[total++]=0x06c000|(reg<<8);ops[total++]=0x06c010|(reg<<8);ops[total++]=0x06c020|(reg<<8);
    }
    for(unsigned space=0;space<2;space++){
        ops[total++]=0x062000|(space<<6);ops[total++]=0x062010|(space<<6);ops[total++]=0x062020|(space<<6);
        for(unsigned ea=0;ea<64;ea++){
            if((ea>>3)!=6){ops[total++]=0x064000|(ea<<8)|(space<<6);ops[total++]=0x064010|(ea<<8)|(space<<6);}
            if((ea>>3)!=6||(ea&7)==0||(ea&7)==4)ops[total++]=0x064020|(ea<<8)|(space<<6);
        }
    }
    if(total>ARRAY_SIZE(ops))exit(1);
    static const unsigned counts[]={0,1,2,0x10001};
    for(unsigned op=0;op<total;op++)for(unsigned count=0;count<ARRAY_SIZE(counts);count++)
    for(unsigned endpoint=0;endpoint<3;endpoint++)for(unsigned irq=0;irq<3;irq++)
    for(unsigned boundary=0;boundary<2;boundary++)for(unsigned profile=0;profile<2;profile++){
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,ops[op],0x90,1,mode,false);
            dsp_core_t *c=m->dsp->backend;c->exception_debugging=false;
            DspDecoded d;dsp56k_decode(c,0,&d);
            if(!d.control||!(d.name[0]=='d'||!strncmp(d.name,"rep",3)||!strcmp(d.name,"enddo"))){fprintf(stderr,"bad REP loop fixture %x %s\n",ops[op],d.name);exit(1);}
            uint32_t pc=boundary?DSP_PRAM_SIZE-d.len:0x40;
            c->pc=pc;c->loop_rep=1;c->pc_on_rep=0;
            c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(profile?0xff|(1u<<DSP_SR_FV):0)|(endpoint?1u<<DSP_SR_LF:0);
            c->registers[DSP_REG_LC]=counts[count];c->registers[DSP_REG_LCSAVE]=9;
            c->registers[DSP_REG_LA]=endpoint==1?pc-1:endpoint==2?pc+d.len-1:0x300;
            c->registers[DSP_REG_SP]=irq==2?15:4;
            c->stack[0][3]=0x120;c->stack[1][3]=7;
            unsigned slot=c->registers[DSP_REG_SP];c->stack[0][slot]=0x20;
            c->stack[1][slot]=profile?(1u<<DSP_SR_LF)|(1u<<DSP_SR_FV):0;
            c->registers[DSP_REG_SSH]=0x20;c->registers[DSP_REG_SSL]=c->stack[1][slot];
            c->interrupt_state=irq==1?DSP_INTERRUPT_DISABLED:DSP_INTERRUPT_NONE;c->interrupt_pipeline_count=irq==1?5:0;
            for(unsigned reg=0;reg<8;reg++){c->registers[DSP_REG_R0+reg]=0x7f;c->registers[DSP_REG_N0+reg]=3;c->registers[DSP_REG_M0+reg]=profile?0x3f:0xffff;}
            c->registers[DSP_REG_X0]=profile?1:2;
            for(unsigned addr=0;addr<256;addr++){c->xram[addr]=profile?1:2;c->yram[addr]=profile?1:2;}
            uint32_t endpoint_pc=endpoint==1?pc-1:endpoint==2?pc+d.len-1:0x200;
            bool loop_setup=d.name[0]=='d';
            uint32_t ext=loop_setup?(!strncmp(d.name,"dor",3)?(endpoint_pc-pc)&0xffffff:endpoint_pc):0x90;
            m->dsp->ops->write_memory(m->dsp,'P',pc,ops[op]);if(d.len>1)m->dsp->ops->write_memory(m->dsp,'P',pc+1,ext);
            uint32_t regs[DSP_REG_MAX],stack[2][16];memcpy(regs,c->registers,sizeof(regs));memcpy(stack,c->stack,sizeof(stack));
            bool independent=op<3&&!endpoint&&irq==0;
            if(independent){
                unsigned lc=op;bool ended=lc==1;
                stack[0][5]=0x300;stack[1][5]=counts[count]&0x1ffff;
                stack[0][6]=(pc+2)&0xffff;stack[1][6]=regs[DSP_REG_SR]&0x1ffff;
                regs[DSP_REG_SP]=6;regs[DSP_REG_SSH]=stack[0][6];regs[DSP_REG_SSL]=stack[1][6];
                regs[DSP_REG_LA]=0x200;regs[DSP_REG_LC]=ended?9:(lc-1)&0xffff;
                regs[DSP_REG_SR]=(regs[DSP_REG_SR]&~(1u<<DSP_SR_FV))|(1u<<DSP_SR_LF);
            }
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            if(independent&&(memcmp(regs,c->registers,sizeof(regs))||memcmp(stack,c->stack,sizeof(stack))||
                c->pc!=(op==1?pc+2:pc)||c->loop_rep!=(op!=1)||c->cycle_count!=6)){
                fprintf(stderr,"REP loop independent oracle op=%x engine=%u pc=%x LC=%x\n",ops[op],engine,c->pc,c->registers[DSP_REG_LC]);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b)){
            fprintf(stderr,"REP loop mode=%u op=%x count=%x endpoint=%u irq=%u boundary=%u profile=%u fallback=%llu\n",mode,ops[op],counts[count],endpoint,irq,boundary,profile,(unsigned long long)dspjit_test_fallback_count());exit(1);
        }
        cases++;
    }
}

static void check_native_pm1(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned seeds[]={1,9,0x10001,0x10011};
    for(unsigned alu=0;alu<256;alu++){
        if(alu==4||alu==8||alu==12||alu==0x15)continue;
        for(unsigned space=0;space<2;space++)for(unsigned primary=0;primary<4;primary++)
        for(unsigned source=0;source<2;source++)for(unsigned destination=0;destination<2;destination++)
        for(unsigned load=0;load<2;load++)for(unsigned seed=0;seed<ARRAY_SIZE(seeds);seed++){
            unsigned ea=(alu+primary*7+source*13+destination*17+seed*11)&63;
            uint32_t op=0x100000|(space<<14)|(load<<15)|(primary<<(space?16:18))|
                (source<<(space?19:17))|(destination<<(space?18:16))|(ea<<8)|alu;
            check(a,b,op,0x90,seeds[seed],mode,seed&1);
        }
    }
}

static void check_class_ii_decode(Machine *m)
{
    dsp_core_t *c=m->dsp->backend;
    uint32_t old_pc=c->pc,word0=c->pram[0],word1=c->pram[1],regs[DSP_REG_MAX],stack[2][16];
    memcpy(regs,c->registers,sizeof(regs));memcpy(stack,c->stack,sizeof(stack));
    c->pram[1]=0x90;
    for(unsigned d=0;d<2;d++)for(unsigned space=0;space<2;space++)
    for(unsigned ea=0;ea<64;ea++)for(unsigned alu=0;alu<256;alu++){
        uint32_t word=0x080000|(d<<16)|(space<<15)|(ea<<8)|alu;
        c->pram[0]=word;DspDecoded decoded;dsp56k_decode(c,0,&decoded);
        if(!dsp56k_is_parallel(word)||dsp56k_is_parallel(word|0x4000)||!decoded.emu||decoded.control||decoded.name||
            decoded.len!=((ea>>3)==6?2u:1u)||c->pc!=old_pc)exit(1);
    }
    static const uint32_t adjacent[]={0x08f484,0x08f485,0x09f484,0x09f485};
    for(unsigned i=0;i<ARRAY_SIZE(adjacent);i++){
        c->pram[0]=adjacent[i];DspDecoded d;dsp56k_decode(c,0,&d);
        if(dsp56k_is_parallel(adjacent[i])||!d.emu||!d.name||strncmp(d.name,"movep",5))exit(1);
    }
    c->pram[0]=word0;c->pram[1]=word1;
    if(memcmp(regs,c->registers,sizeof(regs))||memcmp(stack,c->stack,sizeof(stack)))exit(1);
}

static void check_native_pm0(Machine *a,Machine *b,unsigned mode)
{
    static const unsigned seeds[]={1,9,0x10001,0x10011,0x10021,0x10031,0x10041,0x10051};
    for(unsigned alu=0;alu<256;alu++){
        if(alu==4||alu==8||alu==12||alu==0x15)continue;
        for(unsigned d=0;d<2;d++)for(unsigned space=0;space<2;space++)for(unsigned seed=0;seed<ARRAY_SIZE(seeds);seed++){
            unsigned ea=(alu+d*23+space*7+seed*11)&63;
            check(a,b,0x080000|(d<<16)|(space<<15)|(ea<<8)|alu,0x90,seeds[seed],mode,seed&1);
        }
    }
}

static void check_native_rti(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t targets[] = {0, 1, 0x40, 0xfff, 0xffff};
    for (unsigned sp = 0; sp < 64; sp++) for (unsigned target = 0; target < ARRAY_SIZE(targets); target++)
    for (unsigned saved = 0; saved < 8; saved++) for (unsigned flags = 0; flags < 2; flags++)
    for (unsigned active = 0; active < 2; active++) for (unsigned irq = 0; irq < 2; irq++) {
        Machine *machines[] = {a,b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, 4, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend; c->exception_debugging = false;
            c->registers[DSP_REG_SR] = (mode << DSP_SR_S0) | (active << DSP_SR_LF) | 0x100aa;
            c->interrupt_state = irq ? DSP_INTERRUPT_LONG : DSP_INTERRUPT_NONE;
            c->registers[DSP_REG_LA] = 0x200;
            c->registers[DSP_REG_SP] = sp;
            for (unsigned slot = 0; slot < 16; slot++) {
                c->stack[0][slot] = slot ? 0x100 + slot : 0;
                c->stack[1][slot] = slot ? 0x1200 + slot : 0;
            }
            unsigned slot = sp & 15;
            uint32_t return_sr = ((saved & 3) << DSP_SR_S0) | (saved & 4 ? (1u << DSP_SR_LF) | (1u << DSP_SR_FV) : 0) | (flags ? 0xff : 0);
            c->stack[0][slot] = slot ? targets[target] : 0;
            c->stack[1][slot] = slot ? return_sr : 0;
            c->registers[DSP_REG_SSH] = c->stack[0][slot]; c->registers[DSP_REG_SSL] = c->stack[1][slot];
            uint32_t regs[DSP_REG_MAX], stack[2][16];
            memcpy(regs,c->registers,sizeof(regs)); memcpy(stack,c->stack,sizeof(stack));
            unsigned previous = (slot + 15) & 15;
            regs[DSP_REG_SP] = slot ? (sp & 0x30) | (slot - 1) : 0x3f;
            regs[DSP_REG_SSH] = stack[0][previous]; regs[DSP_REG_SSL] = stack[1][previous];
            regs[DSP_REG_SR] = stack[1][slot];
            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
            else m->dsp->ops->run(m->dsp,1);
            if (c->pc != stack[0][slot] || c->cycle_count != 4 ||
                memcmp(regs,c->registers,sizeof(regs)) || memcmp(stack,c->stack,sizeof(stack))) {
                fprintf(stderr,"RTI engine=%u SP=%x target=%x saved=%u flags=%u active=%u irq=%u PC=%x SR=%x/%x SP=%x/%x cycles=%u\n",
                        engine,sp,targets[target],saved,flags,active,irq,c->pc,c->registers[DSP_REG_SR],regs[DSP_REG_SR],c->registers[DSP_REG_SP],regs[DSP_REG_SP],c->cycle_count);exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a,b)) { fputs("RTI fallback/state mismatch\n",stderr);exit(1); }
        cases++;
    }
}

static void check_native_rti_loops(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned targets[] = {1,2,0x40}, counts[] = {0,1,2,0xffff};
    for (unsigned target=0;target<ARRAY_SIZE(targets);target++) for(unsigned lc=0;lc<ARRAY_SIZE(counts);lc++)
    for(unsigned forever=0;forever<2;forever++) for(unsigned outer=0;outer<2;outer++) for(unsigned restored=0;restored<4;restored++) {
        bool ended=counts[lc]==1&&!forever;
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++) {
            Machine *m=machines[engine];prepare(m,4,0,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|0xaa;
            c->registers[DSP_REG_LA]=targets[target]-1;c->registers[DSP_REG_LC]=counts[lc];c->registers[DSP_REG_SP]=6;
            for(unsigned slot=0;slot<16;slot++){c->stack[0][slot]=slot?0x100+slot:0;c->stack[1][slot]=slot?0x1200+slot:0;}
            uint32_t return_sr=(restored<<DSP_SR_S0)|0xc1|(1u<<DSP_SR_LF)|(forever?1u<<DSP_SR_FV:0);
            c->stack[0][6]=targets[target];c->stack[1][6]=return_sr;
            c->stack[0][5]=0x20;c->stack[1][5]=outer?(1u<<DSP_SR_LF)|(1u<<DSP_SR_FV):0;
            c->stack[0][4]=0x80;c->stack[1][4]=9;
            c->registers[DSP_REG_SSH]=c->stack[0][6];c->registers[DSP_REG_SSL]=c->stack[1][6];
            uint32_t regs[DSP_REG_MAX],stack[2][16];memcpy(regs,c->registers,sizeof(regs));memcpy(stack,c->stack,sizeof(stack));
            regs[DSP_REG_SP]=ended?3:5;regs[DSP_REG_SSH]=stack[0][ended?3:5];regs[DSP_REG_SSL]=stack[1][ended?3:5];
            regs[DSP_REG_SR]=ended? (return_sr&~((1u<<DSP_SR_LF)|(1u<<DSP_SR_FV)))|stack[1][5]:return_sr;
            regs[DSP_REG_LA]=ended?0x80:targets[target]-1;regs[DSP_REG_LC]=ended?9:(counts[lc]-1)&0xffff;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else m->dsp->ops->run(m->dsp,1);
            if(c->pc!=(ended?targets[target]:0x20)||c->cycle_count!=4||memcmp(regs,c->registers,sizeof(regs))||memcmp(stack,c->stack,sizeof(stack))) {
                fprintf(stderr,"RTI loop engine=%u target=%x LC=%x forever=%u outer=%u restored=%u PC=%x SR=%x/%x SP=%x/%x\n",engine,targets[target],counts[lc],forever,outer,restored,c->pc,c->registers[DSP_REG_SR],regs[DSP_REG_SR],c->registers[DSP_REG_SP],regs[DSP_REG_SP]);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

#include "test-dsp-remaining.c.inc"

static uint32_t pm1_limited(uint64_t raw, unsigned mode, uint32_t *sr)
{
    /* Compare the scaled word's sign with the original extension byte.
     * This preserves the interpreter's scaling-up wrap behavior. */
    uint32_t word=(raw>>(mode==1?25:mode==2?23:24))&0xffffff;
    unsigned extension=(raw>>48)&255;
    if((extension==0&&word<0x800000)||(extension==255&&word>=0x800000))return word;
    *sr|=1u<<DSP_SR_L;
    return extension&128?0x800000:0x7fffff;
}

static void check_native_pm1_oracle(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t accs[]={0,1,0x7fffff000000,0x800000000000,0xff800000000000,0x7fffffffffffff,0x80000000000000,0xffffffffffffff};
    static const unsigned eas[]={0x20,0x30,0x34},words[]={0,1,0xffffff,0x7fffff,0x800000};
    static const unsigned regs[2][4]={{DSP_REG_X0,DSP_REG_X1,DSP_REG_A,DSP_REG_B},{DSP_REG_Y0,DSP_REG_Y1,DSP_REG_A,DSP_REG_B}};
    for(unsigned space=0;space<2;space++)for(unsigned primary=0;primary<4;primary++)
    for(unsigned source=0;source<2;source++)for(unsigned destination=0;destination<2;destination++)
    for(unsigned load=0;load<2;load++)for(unsigned alu=0;alu<3;alu++)
    for(unsigned value=0;value<ARRAY_SIZE(accs);value++)for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++){
        uint32_t op=0x100000|(space<<14)|(load<<15)|(primary<<(space?16:18))|
            (source<<(space?19:17))|(destination<<(space?18:16))|(eas[ea]<<8)|(alu?alu==1?0x13:0x1b:0);
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0x90,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(value&1?0xaa:0x15);
            c->registers[DSP_REG_R0]=0x90;
            for(unsigned r=0;r<4;r++)c->registers[DSP_REG_X0+r]=(r+1)*0x111111;
            remaining_set_acc(c,0,accs[value]);remaining_set_acc(c,1,accs[(value+3)%ARRAY_SIZE(accs)]);
            m->dsp->ops->write_memory(m->dsp,space?'Y':'X',0x90,words[value%ARRAY_SIZE(words)]);
            uint32_t expected[DSP_REG_MAX];memcpy(expected,c->registers,sizeof(expected));
            unsigned first=regs[space][primary],second=(space?DSP_REG_X0:DSP_REG_Y0)+destination;
            uint32_t sr=expected[DSP_REG_SR];
            uint32_t first_value=load?(eas[ea]==0x34?0x90:words[value%ARRAY_SIZE(words)]):
                first==DSP_REG_A||first==DSP_REG_B?pm1_limited(remaining_acc(c,first&1),mode,&sr):expected[first];
            uint32_t second_value=pm1_limited(remaining_acc(c,source),mode,&sr);
            if(alu){unsigned d=alu-1;expected[DSP_REG_A0+d]=expected[DSP_REG_A1+d]=expected[DSP_REG_A2+d]=0;
                sr=(sr&~((1u<<DSP_SR_E)|(1u<<DSP_SR_N)|(1u<<DSP_SR_V)))|(1u<<DSP_SR_U)|(1u<<DSP_SR_Z);}
            if(load){
                expected[first]=first_value;
                if(first==DSP_REG_A||first==DSP_REG_B){unsigned d=first&1;expected[DSP_REG_A0+d]=0;expected[DSP_REG_A1+d]=first_value;expected[DSP_REG_A2+d]=first_value&0x800000?255:0;}
            }
            expected[second]=second_value;expected[DSP_REG_SR]=sr;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            uint32_t memory=m->dsp->ops->read_memory(m->dsp,space?'Y':'X',0x90);
            if(memcmp(expected,c->registers,sizeof(expected))||memory!=(load?words[value%ARRAY_SIZE(words)]:first_value)||
                c->pc!=(ea?2u:1u)||c->cycle_count!=(ea?4u:2u)){
                fprintf(stderr,"PM1 oracle engine=%u mode=%u op=%x value=%u ea=%u SR=%x/%x\n",engine,mode,op,value,eas[ea],c->registers[DSP_REG_SR],sr);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_native_pm1_repeat(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned alus[]={0,0x13,0x40,0x83},eas[]={0x18,0x20,0x30,0x34};
    for(unsigned space=0;space<2;space++)for(unsigned primary=0;primary<4;primary++)
    for(unsigned source=0;source<2;source++)for(unsigned destination=0;destination<2;destination++)
    for(unsigned load=0;load<2;load++)for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)
    for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++)for(unsigned seed=0;seed<2;seed++)for(unsigned count=1;count<=3;count++){
        uint32_t op=0x100000|(space<<14)|(load<<15)|(primary<<(space?16:18))|
            (source<<(space?19:17))|(destination<<(space?18:16))|(eas[ea]<<8)|alus[alu];
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0x90,seed?0x10011:1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->loop_rep=1;c->pc_on_rep=0;c->registers[DSP_REG_LC]=count;c->registers[DSP_REG_LCSAVE]=9;c->registers[DSP_REG_LA]=0x200;
            c->registers[DSP_REG_SR]|=seed?1u<<DSP_SR_LF:0;
            if(!engine){for(unsigned i=0;i<count;i++){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,count*(ea>=2?4:2)-1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b)){
            fprintf(stderr,"PM1 repeat mode=%u op=%x seed=%u count=%u\n",mode,op,seed,count);exit(1);
        }
        cases++;
    }
}

static unsigned pm1_reads[2],pm1_writes[2],pm1_observe_reg;
static uint32_t pm1_observe_value,pm1_written;
static bool pm1_halt;
static uint32_t pm1_callback_read(dsp_core_t *c,uint32_t address,unsigned space)
{
    if(address!=0xffffc5||c->registers[pm1_observe_reg]!=pm1_observe_value)exit(1);
    pm1_reads[space]++;return space?0x654321:0x123456;
}
static uint32_t pm1_read_x(dsp_core_t *c,uint32_t a){return pm1_callback_read(c,a,0);}
static uint32_t pm1_read_y(dsp_core_t *c,uint32_t a){return pm1_callback_read(c,a,1);}
static void pm1_callback_write(dsp_core_t *c,uint32_t address,uint32_t value,unsigned space)
{
    if(address!=0xffffc5||c->registers[pm1_observe_reg]!=pm1_observe_value)exit(1);
    pm1_writes[space]++;pm1_written=value;if(pm1_halt)c->is_idle=true;
}
static void pm1_write_x(dsp_core_t *c,uint32_t a,uint32_t v){pm1_callback_write(c,a,v,0);}
static void pm1_write_y(dsp_core_t *c,uint32_t a,uint32_t v){pm1_callback_write(c,a,v,1);}

static void check_native_pm1_peripheral(Machine *a,Machine *b,unsigned mode)
{
    static const unsigned eas[]={0x20,0x30,0x34};
    static const unsigned regs[2][4]={{DSP_REG_X0,DSP_REG_X1,DSP_REG_A,DSP_REG_B},{DSP_REG_Y0,DSP_REG_Y1,DSP_REG_A,DSP_REG_B}};
    for(unsigned space=0;space<2;space++)for(unsigned primary=0;primary<4;primary++)
    for(unsigned source=0;source<2;source++)for(unsigned destination=0;destination<2;destination++)
    for(unsigned load=0;load<2;load++)for(unsigned repeat=0;repeat<2;repeat++)
    for(unsigned halt=0;halt<(load?1u:2u);halt++)for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++){
        uint32_t op=0x100000|(space<<14)|(load<<15)|(primary<<(space?16:18))|
            (source<<(space?19:17))|(destination<<(space?18:16))|(eas[ea]<<8)|0x13;
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0xffffc5,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_R0]=0xffffc5;c->registers[DSP_REG_LA]=0x200;
            if(repeat){c->loop_rep=1;c->registers[DSP_REG_LC]=2;c->registers[DSP_REG_LCSAVE]=9;}
            pm1_observe_reg=(space?DSP_REG_X0:DSP_REG_Y0)+destination;pm1_observe_value=c->registers[pm1_observe_reg];
            uint32_t sr=c->registers[DSP_REG_SR];unsigned first=regs[space][primary];
            uint32_t expected_word=first==DSP_REG_A||first==DSP_REG_B?pm1_limited(remaining_acc(c,first&1),mode,&sr):c->registers[first];
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=pm1_read_x;c->read_y_peripheral=pm1_read_y;c->write_peripheral=pm1_write_x;c->write_y_peripheral=pm1_write_y;
            memset(pm1_reads,0,sizeof(pm1_reads));memset(pm1_writes,0,sizeof(pm1_writes));pm1_halt=halt;pm1_written=0;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,halt?1000:1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(pm1_reads[space]!=(load&&eas[ea]!=0x34)||pm1_writes[space]!=!load||pm1_reads[space^1]||pm1_writes[space^1]||
                (!load&&pm1_written!=expected_word)||c->is_idle!=halt||c->cycle_count!=(ea?4u:2u)||
                c->pc!=(repeat?0u:ea?2u:1u)||(repeat&&c->registers[DSP_REG_LC]!=1)){
                fprintf(stderr,"PM1 peripheral engine=%u mode=%u op=%x repeat=%u halt=%u PC=%x cycles=%u\n",engine,mode,op,repeat,halt,c->pc,c->cycle_count);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_native_pm0_oracle(Machine *a,Machine *b,unsigned mode)
{
    static const uint64_t accs[]={0,1,0x7fffff000000,0x800000000000,0xff800000000000,0x7fffffffffffff,0x80000000000000,0xffffffffffffff};
    static const unsigned eas[]={0x20,0x30,0x34},words[]={0,1,0xffffff,0x800001};
    for(unsigned space=0;space<2;space++)for(unsigned d=0;d<2;d++)for(unsigned alu=0;alu<3;alu++)
    for(unsigned value=0;value<ARRAY_SIZE(accs);value++)for(unsigned word=0;word<ARRAY_SIZE(words);word++)for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++){
        uint32_t op=0x080000|(d<<16)|(space<<15)|(eas[ea]<<8)|(alu?alu==1?0x13:0x1b:0);
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0x90,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(value&1?0xaa:0x15);c->registers[DSP_REG_R0]=0x90;
            remaining_set_acc(c,0,accs[value]);remaining_set_acc(c,1,accs[(value+3)%ARRAY_SIZE(accs)]);
            c->registers[DSP_REG_X0+space*2]=words[word];
            uint32_t expected[DSP_REG_MAX];memcpy(expected,c->registers,sizeof(expected));uint32_t sr=expected[DSP_REG_SR];
            uint32_t memory=pm1_limited(remaining_acc(c,d),mode,&sr);
            if(alu){unsigned n=alu-1;expected[DSP_REG_A0+n]=expected[DSP_REG_A1+n]=expected[DSP_REG_A2+n]=0;
                sr=(sr&~((1u<<DSP_SR_E)|(1u<<DSP_SR_N)|(1u<<DSP_SR_V)))|(1u<<DSP_SR_U)|(1u<<DSP_SR_Z);}
            expected[DSP_REG_A0+d]=0;expected[DSP_REG_A1+d]=words[word];expected[DSP_REG_A2+d]=words[word]&0x800000?255:0;expected[DSP_REG_SR]=sr;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            if(memcmp(expected,c->registers,sizeof(expected))||m->dsp->ops->read_memory(m->dsp,space?'Y':'X',0x90)!=memory||
                c->pc!=(ea?2u:1u)||c->cycle_count!=(ea?4u:2u)){
                fprintf(stderr,"Class II oracle engine=%u mode=%u op=%x value=%u word=%x\n",engine,mode,op,value,words[word]);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_native_pm0_repeat(Machine *a,Machine *b,unsigned mode)
{
    static const unsigned alus[]={0,0x13,0x40,0x83},eas[]={0x18,0x20,0x30,0x34};
    for(unsigned space=0;space<2;space++)for(unsigned d=0;d<2;d++)for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)
    for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++)for(unsigned seed=0;seed<2;seed++)for(unsigned count=1;count<=3;count++){
        uint32_t op=0x080000|(d<<16)|(space<<15)|(eas[ea]<<8)|alus[alu];Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0x90,seed?0x10011:1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->loop_rep=1;c->registers[DSP_REG_LC]=count;c->registers[DSP_REG_LCSAVE]=9;c->registers[DSP_REG_LA]=0x200;
            c->registers[DSP_REG_SR]|=seed?1u<<DSP_SR_LF:0;
            if(!engine){for(unsigned i=0;i<count;i++){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,count*(ea>=2?4:2)-1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void pm0_write_x(dsp_core_t *c,uint32_t a,uint32_t v){pm1_write_x(c,a,v);c->registers[DSP_REG_X0]^=0xffffff;}
static void pm0_write_y(dsp_core_t *c,uint32_t a,uint32_t v){pm1_write_y(c,a,v);c->registers[DSP_REG_Y0]^=0xffffff;}
static void check_native_pm0_peripheral(Machine *a,Machine *b,unsigned mode)
{
    static const unsigned alus[]={0,0x13,0x1b,0x83},eas[]={0x20,0x30,0x34};
    for(unsigned space=0;space<2;space++)for(unsigned d=0;d<2;d++)for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)
    for(unsigned repeat=0;repeat<2;repeat++)for(unsigned halt=0;halt<2;halt++)for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++){
        uint32_t op=0x080000|(d<<16)|(space<<15)|(eas[ea]<<8)|alus[alu];Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0xffffc5,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_R0]=0xffffc5;c->registers[DSP_REG_LA]=0x200;
            if(repeat){c->loop_rep=1;c->registers[DSP_REG_LC]=2;c->registers[DSP_REG_LCSAVE]=9;}
            pm1_observe_reg=DSP_REG_X0+space*2;pm1_observe_value=c->registers[pm1_observe_reg];
            uint32_t sr=c->registers[DSP_REG_SR],word=pm1_limited(remaining_acc(c,d),mode,&sr);
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=pm1_read_x;c->read_y_peripheral=pm1_read_y;c->write_peripheral=pm0_write_x;c->write_y_peripheral=pm0_write_y;
            memset(pm1_reads,0,sizeof(pm1_reads));memset(pm1_writes,0,sizeof(pm1_writes));pm1_halt=halt;pm1_written=0;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,halt?1000:1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(pm1_reads[0]||pm1_reads[1]||pm1_writes[space]!=1||pm1_writes[space^1]||pm1_written!=word||
                c->is_idle!=halt||c->cycle_count!=(ea?4u:2u)||c->pc!=(repeat?0u:ea?2u:1u)||(repeat&&c->registers[DSP_REG_LC]!=1))exit(1);
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_y_store_retirement(Machine *a,Machine *b,unsigned mode)
{
    static const unsigned alus[]={0,0x13,0x1b,0x83},eas[]={0x20,0x30,0x34};
    for(unsigned family=0;family<2;family++)for(unsigned d=0;d<2;d++)for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)
    for(unsigned repeat=0;repeat<2;repeat++)for(unsigned halt=0;halt<2;halt++)for(unsigned ea=0;ea<ARRAY_SIZE(eas);ea++){
        unsigned space=1;
        uint32_t op=family?0x808000|(d<<18)|alus[alu]:0x4c4000|(d<<16)|(eas[ea]<<8)|alus[alu];Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,op,0xffffc5,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_R0]=family?0x90:0xffffc5;c->registers[DSP_REG_R0+4]=0xffffc5;
            unsigned len=family?1:ea?2:1;
            m->dsp->ops->write_memory(m->dsp,'P',len,0x0c0000|len);c->registers[DSP_REG_LA]=0x200;
            if(repeat){c->loop_rep=1;c->registers[DSP_REG_LC]=2;c->registers[DSP_REG_LCSAVE]=9;}
            pm1_observe_reg=DSP_REG_X0+space*2;pm1_observe_value=c->registers[pm1_observe_reg];
            uint32_t word=c->registers[family?DSP_REG_Y0:DSP_REG_X0+d];
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=pm1_read_x;c->read_y_peripheral=pm1_read_y;c->write_peripheral=pm1_write_x;c->write_y_peripheral=pm1_write_y;
            memset(pm1_reads,0,sizeof(pm1_reads));memset(pm1_writes,0,sizeof(pm1_writes));pm1_halt=halt;pm1_written=0;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,halt?1000:1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(pm1_reads[0]||pm1_reads[1]||pm1_writes[space]!=1||pm1_writes[space^1]||pm1_written!=word||
                c->is_idle!=halt||c->cycle_count!=(len==2?4u:2u)||c->pc!=(repeat?0u:len)||(repeat&&c->registers[DSP_REG_LC]!=1)){
                fprintf(stderr,"Y store engine=%u mode=%u op=%x repeat=%u halt=%u pc=%x cycles=%u writes=%u LC=%u\n",
                    engine,mode,op,repeat,halt,c->pc,c->cycle_count,pm1_writes[1],c->registers[DSP_REG_LC]);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_store_halt_loops(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned counts[] = {0, 1, 2, 0xffff};
    static const unsigned eas[] = {0x20, 0x30, 0x34};
    static const unsigned alus[] = {0, 0x13, 0x1b, 0x83};
    for (unsigned space = 0; space < 2; space++)
    for (unsigned count = 0; count < ARRAY_SIZE(counts); count++)
    for (unsigned forever = 0; forever < 2; forever++)
    for (unsigned ea = 0; ea < ARRAY_SIZE(eas); ea++)
    for (unsigned alu = 0; alu < ARRAY_SIZE(alus); alu++) {
        uint32_t op = 0x444000 | (space << 19) | (eas[ea] << 8) | alus[alu];
        unsigned len = ea ? 2 : 1;
        Machine *machines[] = {a, b};
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine];
            prepare(m, op, 0xffffc5, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            c->registers[DSP_REG_R0] = 0xffffc5;
            c->registers[DSP_REG_SR] |= (1u << DSP_SR_LF) | (forever << DSP_SR_FV);
            c->registers[DSP_REG_LA] = len - 1;
            c->registers[DSP_REG_LC] = counts[count];
            c->registers[DSP_REG_SSH] = c->stack[0][2] = 0x40;
            c->registers[DSP_REG_SSL] = c->stack[1][2] = 0;
            c->stack[0][1] = 0x200; c->stack[1][1] = 9;
            m->dsp->ops->write_memory(m->dsp, 'P', len, 0x0c0000 | len);
            pm1_observe_reg = DSP_REG_X0; pm1_observe_value = c->registers[DSP_REG_X0];
            void (*wx)(dsp_core_t *, uint32_t, uint32_t) = c->write_peripheral;
            void (*wy)(dsp_core_t *, uint32_t, uint32_t) = c->write_y_peripheral;
            c->write_peripheral = pm1_write_x; c->write_y_peripheral = pm1_write_y;
            memset(pm1_writes, 0, sizeof(pm1_writes)); pm1_halt = true;
            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
            else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1000); }
            c->write_peripheral = wx; c->write_y_peripheral = wy;
            bool ended = counts[count] == 1 && !forever;
            if (!c->is_idle || pm1_writes[space] != 1 || pm1_writes[space ^ 1] ||
                c->pc != (ended ? len : 0x40) || c->cycle_count != (ea ? 4u : 2u) ||
                c->registers[DSP_REG_LC] != (ended ? 9 : (counts[count] - 1) & 0xffff) ||
                c->registers[DSP_REG_SP] != (ended ? 0u : 2u) ||
                c->registers[DSP_REG_LA] != (ended ? 0x200u : len - 1) ||
                !!(c->registers[DSP_REG_SR] & (1u << DSP_SR_LF)) == ended) {
                fprintf(stderr, "Halted DO store engine=%u mode=%u op=%x LC=%u FV=%u pc=%x SP=%u\n",
                        engine, mode, op, counts[count], forever, c->pc, c->registers[DSP_REG_SP]);
                exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_native_rti_cache(Machine *a, Machine *b, unsigned mode)
{
    for(unsigned restored=0;restored<4;restored++)for(unsigned old_loop=0;old_loop<2;old_loop++)
    for(unsigned new_loop=0;new_loop<2;new_loop++)for(unsigned forever=0;forever<2;forever++)for(unsigned flags=0;flags<2;flags++) {
        Machine *machines[]={a,b};
        for(unsigned engine=0;engine<2;engine++) {
            Machine *m=machines[engine];prepare(m,4,0,1,mode,false);dsp_core_t *c=m->dsp->backend;
            c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(old_loop<<DSP_SR_LF);
            c->registers[DSP_REG_LA]=0x200;c->registers[DSP_REG_LC]=7;c->registers[DSP_REG_X0]=0x400000;
            m->dsp->ops->write_memory(m->dsp,'P',0x40,0x0141c1);m->dsp->ops->write_memory(m->dsp,'P',0x41,3);
            /* Populate the return target in the pre-RTI cache identity. */
            c->pc=0x40;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else m->dsp->ops->run(m->dsp,1);
        }
        dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++) {
            Machine *m=machines[engine];dsp_core_t *c=m->dsp->backend;
            uint32_t saved_sr=(restored<<DSP_SR_S0)|(new_loop<<DSP_SR_LF)|(forever<<DSP_SR_FV)|0x80|(flags?0x41:0);
            c->pc=0;c->cycle_count=0;c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(old_loop<<DSP_SR_LF)|0xaa;
            c->stack[0][2]=0x40;c->stack[1][2]=saved_sr;c->stack[0][1]=0x111;c->stack[1][1]=0x222;
            c->registers[DSP_REG_SSH]=0x40;c->registers[DSP_REG_SSL]=saved_sr;remaining_set_acc(c,0,0);
            uint32_t regs[DSP_REG_MAX],stack[2][16];memcpy(regs,c->registers,sizeof(regs));memcpy(stack,c->stack,sizeof(stack));
            uint64_t result=restored==2?0x1800000:0x2000000;
            regs[DSP_REG_A0]=result&0xffffff;regs[DSP_REG_A1]=result>>24;regs[DSP_REG_A2]=0;
            regs[DSP_REG_SR]=remaining_flags(saved_sr,result,false,restored);
            regs[DSP_REG_SP]=1;regs[DSP_REG_SSH]=0x111;regs[DSP_REG_SSL]=0x222;
            if(!engine){for(unsigned i=0;i<2;i++){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}}
            else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,5);}
            if(c->pc!=0x42||c->cycle_count!=6||memcmp(regs,c->registers,sizeof(regs))||memcmp(stack,c->stack,sizeof(stack))) {
                fprintf(stderr,"RTI cached resume engine=%u mode=%u restored=%u oldLF=%u newLF=%u FV=%u flags=%u PC=%x A=%llx/%llx SR=%x/%x cycles=%u\n",engine,mode,restored,old_loop,new_loop,forever,flags,c->pc,(unsigned long long)remaining_acc(c,0),(unsigned long long)result,c->registers[DSP_REG_SR],regs[DSP_REG_SR],c->cycle_count);exit(1);
            }
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_budget_overflow(Machine *a, Machine *b, unsigned mode)
{
    static const struct { int32_t credit, request; } inputs[] = {
        {INT32_MAX - 1, 1000}, {INT32_MAX - 999, 1000},
        {INT32_MAX - 1000, 1000}, {INT32_MAX - 1001, 1000},
        {INT32_MAX, INT32_MAX}, {INT32_MIN, INT32_MIN}, {INT32_MIN, -1},
        {-1000, 1000}, {-999, 1000}, {0, 0}, {0, 1}, {-1, 1}
    };
    for (unsigned until = 0; until < 2; until++)
    for (unsigned input = 0; input < ARRAY_SIZE(inputs); input++) {
        if (until && (inputs[input].request != 1000 || inputs[input].credit == INT32_MIN)) continue;
        Machine *machines[] = {a, b};
        dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine];
            prepare(m, 0x08f484, 1, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            m->dsp->save_cycles = inputs[input].credit;
            for (unsigned frame = 0; frame < 3; frame++) {
                c->pc = 0; c->cycle_count = 0; m->dsp->ops->set_halt_requested(m->dsp, false);
                int64_t total = (int64_t)m->dsp->save_cycles + inputs[input].request;
                int32_t expected = total > INT32_MAX ? INT32_MAX : total < INT32_MIN ? INT32_MIN : total;
                if (until && expected <= 0) expected += ((-(int64_t)expected / 1000) + 1) * 1000;
                bool runs = expected > 0;
                if (until) m->dsp->ops->run_until_halt(m->dsp);
                else m->dsp->ops->run(m->dsp, inputs[input].request);
                if (m->dsp->save_cycles != expected - (runs ? 6 : 0) ||
                    c->is_idle != runs || c->pc != (runs ? 2u : 0u) || c->cycle_count != (runs ? 6u : 0u)) {
                    fprintf(stderr, "Budget overflow engine=%u until=%u input=%u frame=%u credit=%d expected=%d pc=%x cycles=%u\n",
                            engine, until, input, frame, m->dsp->save_cycles, expected - (runs ? 6 : 0), c->pc, c->cycle_count);
                    exit(1);
                }
                if (engine && runs) cases++;
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
    }
}

static uint32_t short_bit_no_read(dsp_core_t *c, uint32_t address)
{
    (void)c; (void)address; fputs("Short RAM bit operation called a peripheral read\n", stderr); exit(1);
}
static void short_bit_no_write(dsp_core_t *c, uint32_t address, uint32_t value)
{
    (void)c; (void)address; (void)value; fputs("Short RAM bit operation called a peripheral write\n", stderr); exit(1);
}
static void check_short_bit_ram(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t codes[] = {0x0a0000, 0x0a0020, 0x0b0000, 0x0b0020};
    for (unsigned space = 0; space < 2; space++)
    for (unsigned addr = 0; addr < 64; addr++)
    for (unsigned op = 0; op < 4; op++)
    for (unsigned bit = 0; bit < 16; bit++)
    for (unsigned profile = 0; profile < 2; profile++) {
        uint32_t word = codes[op] | (space << 6) | (addr << 8) | bit;
        uint32_t old = profile ? 0xffffffu : 0;
        uint32_t mask = 1u << bit;
        uint32_t result = op == 0 ? old & ~mask : op == 1 ? old | mask : op == 2 ? old ^ mask : old;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, word, 0, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            uint32_t sr = (mode << DSP_SR_S0) | 0x7f;
            c->registers[DSP_REG_SR] = sr;
            if (space) c->yram[addr] = old; else c->xram[addr] = old;
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral = c->read_y_peripheral = short_bit_no_read;
            c->write_peripheral = c->write_y_peripheral = short_bit_no_write;
            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
            else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if ((space ? c->yram[addr] : c->xram[addr]) != result || c->pc != 1 || c->cycle_count != 4 ||
                c->registers[DSP_REG_SR] != ((sr & 0x1fffe) | ((old >> bit) & 1))) {
                fprintf(stderr, "Short RAM bit oracle engine=%u mode=%u word=%x\n", engine, mode, word); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_short_parallel_ram(Machine *a, Machine *b, unsigned mode)
{
    for (unsigned alu = 0; alu < 256; alu++) {
        if (alu == 4 || alu == 8 || alu == 12 || alu == 0x15) continue;
        for (unsigned reg = 4; reg < 32; reg++)
        for (unsigned space = 0; space < 2; space++)
        for (unsigned load = 0; load < 2; load++)
        for (unsigned profile = 0; profile < 2; profile++) {
            unsigned addr = (alu * 13 + reg * 7 + profile * 31) & 63;
            uint32_t word = 0x400000 | ((reg & 7) << 16) | ((reg & 0x18) << 17) |
                            (space << 19) | (load << 15) | (addr << 8) | alu;
            check(a, b, word, 0, profile ? 0x50001 : 9, mode, profile != 0);
        }
    }
    /* Independent NOP oracles exercise every short address and register. */
    for (unsigned reg = 4; reg < 32; reg++)
    for (unsigned addr = 0; addr < 64; addr++)
    for (unsigned space = 0; space < 2; space++)
    for (unsigned load = 0; load < 2; load++)
    for (unsigned profile = 0; profile < 2; profile++) {
        uint32_t word = 0x400000 | ((reg & 7) << 16) | ((reg & 0x18) << 17) |
                        (space << 19) | (load << 15) | (addr << 8);
        uint32_t data = profile ? 0x800001 : 0x7fffff;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, word, 0, 0x10001 | (profile << 4), mode, false);
            dsp_core_t *c = m->dsp->backend;
            if (space) c->yram[addr] = data; else c->xram[addr] = data;
            uint32_t expected[DSP_REG_MAX]; memcpy(expected, c->registers, sizeof(expected));
            uint32_t sr = expected[DSP_REG_SR];
            uint32_t value = reg == DSP_REG_A || reg == DSP_REG_B ? pm1_limited(remaining_acc(c, reg & 1), mode, &sr) : expected[reg];
            if (load) {
                if (reg == DSP_REG_A || reg == DSP_REG_B) {
                    unsigned d = reg & 1; expected[DSP_REG_A0+d]=0;expected[DSP_REG_A1+d]=data;expected[DSP_REG_A2+d]=data&0x800000?255:0;
                } else expected[reg] = data & (reg == DSP_REG_A2 || reg == DSP_REG_B2 ? 255 : reg >= DSP_REG_R0 ? 65535 : 0xffffff);
            } else expected[DSP_REG_SR] = sr;
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral = c->read_y_peripheral = short_bit_no_read;
            c->write_peripheral = c->write_y_peripheral = short_bit_no_write;
            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
            else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if (memcmp(expected,c->registers,sizeof(expected)) || (space ? c->yram[addr] : c->xram[addr]) != (load ? data : value) || c->pc != 1 || c->cycle_count != 2) {
                fprintf(stderr, "Short parallel RAM oracle engine=%u mode=%u word=%x\n",engine,mode,word);exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a,b)) exit(1);
        cases++;
    }
}

static void check_long_move_limiter(Machine *a, Machine *b, unsigned mode)
{
    static const uint64_t values[] = {
        0, 1, 0x00400000112233, 0xff400000112233,
        0x00800000112233, 0xff800000112233, 0x007fffff800000,
        0xff7fffff800000, 0x017fffff112233, 0xfe800000112233,
        0x7fffffffffffff, 0x80000000000000
    };
    static const unsigned alus[] = {0, 0x13, 0x1b, 0x40, 0x83};
    static const unsigned eas[] = {0x20, 0x20, 0x30, 0x34};
    for (unsigned d = 0; d < 2; d++)
    for (unsigned value = 0; value < ARRAY_SIZE(values); value++)
    for (unsigned alu = 0; alu < ARRAY_SIZE(alus); alu++)
    for (unsigned ea = 0; ea < ARRAY_SIZE(eas); ea++)
    for (unsigned repeat = 0; repeat < 2; repeat++) {
        uint32_t op = 0x480000 | (d << 16) | (eas[ea] << 8) | alus[alu] | (ea ? 0x4000 : 0);
        unsigned address = ea ? 0x90 : 0x20;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, op, 0x90, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            remaining_set_acc(c, d, values[value]); c->registers[DSP_REG_R0] = address;
            c->registers[DSP_REG_LA] = 0x200;
            if (repeat) { c->loop_rep = 1; c->registers[DSP_REG_LC] = 2; c->registers[DSP_REG_LCSAVE] = 9; }
            uint32_t sr = c->registers[DSP_REG_SR];
            uint32_t high = pm1_limited(values[value], mode, &sr);
            unsigned shift = mode == 1 ? 25 : mode == 2 ? 23 : 24;
            uint32_t nominal = (values[value] >> shift) & 0xffffff;
            unsigned extension = (values[value] >> 48) & 255;
            bool fits = (extension == 0 && nominal < 0x800000) || (extension == 255 && nominal >= 0x800000);
            uint32_t low = fits ? values[value] & 0xffffff : high & 0x800000 ? 0 : 0xffffff;
            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
            else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
            if (c->xram[address] != high || c->yram[address] != low || c->cycle_count != (ea >= 2 ? 4u : 2u)) {
                fprintf(stderr, "Long move limiter engine=%u mode=%u op=%x value=%llx X=%x/%x Y=%x/%x\n",
                    engine,mode,op,(unsigned long long)values[value],c->xram[address],high,c->yram[address],low);exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a,b)) exit(1);
        cases++;
    }
}

static uint32_t short_long_low(uint64_t raw, unsigned mode, uint32_t high)
{
    unsigned shift = mode == 1 ? 25 : mode == 2 ? 23 : 24;
    uint32_t nominal = (raw >> shift) & 0xffffff;
    unsigned extension = (raw >> 48) & 255;
    bool fits = (extension == 0 && nominal < 0x800000) || (extension == 255 && nominal >= 0x800000);
    return fits ? raw & 0xffffff : high & 0x800000 ? 0 : 0xffffff;
}
static void check_long_load_flags(Machine *a, Machine *b, unsigned mode)
{
    for (unsigned alu = 0; alu < 256; alu++) {
        if (alu == 4 || alu == 8 || alu == 12 || alu == 0x15) continue;
        for (unsigned sel = 0; sel < 8; sel++)
        for (unsigned load = 0; load < 2; load++)
        for (unsigned profile = 0; profile < 2; profile++) {
            unsigned addr = (alu * 13 + sel * 7 + profile * 31) & 63;
            uint32_t word = 0x400000 | ((sel & 3) << 16) | ((sel & 4) << 17) | (load << 15) | (addr << 8) | alu;
            check(a,b,word,0,profile ? 0x50001 : 9,mode,profile != 0);
        }
    }
    for (unsigned sel = 0; sel < 8; sel++)
    for (unsigned addr = 0; addr < 64; addr++)
    for (unsigned load = 0; load < 2; load++)
    for (unsigned profile = 0; profile < 2; profile++) {
        uint32_t word = 0x400000 | ((sel & 3) << 16) | ((sel & 4) << 17) | (load << 15) | (addr << 8);
        uint32_t x = profile ? 0x800001 : 0x7fffff, y = profile ? 0xfedcba : 0x112233;
        Machine *machines[] = {a,b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m=machines[engine];prepare(m,word,0,1,mode,false);dsp_core_t *c=m->dsp->backend;
            remaining_set_acc(c,0,profile ? 0xff400000445566 : 0x00400000112233);
            remaining_set_acc(c,1,profile ? 0xff800000aabbcc : 0x00800000778899);
            c->xram[addr]=x;c->yram[addr]=y;
            uint32_t expected[DSP_REG_MAX];memcpy(expected,c->registers,sizeof(expected));
            uint32_t high=x,low=y,sr=expected[DSP_REG_SR];
            if(load){
                if(sel<2){expected[DSP_REG_A1+sel]=x;expected[DSP_REG_A0+sel]=y;}
                else if(sel<4){unsigned r=DSP_REG_X0+(sel-2)*2;expected[r+1]=x;expected[r]=y;}
                else if(sel<6){unsigned d=sel-4;expected[DSP_REG_A0+d]=y;expected[DSP_REG_A1+d]=x;expected[DSP_REG_A2+d]=x&0x800000?255:0;}
                else {unsigned d=sel&1;expected[DSP_REG_A0+d]=0;expected[DSP_REG_A1+d]=x;expected[DSP_REG_A2+d]=x&0x800000?255:0;
                    d^=1;expected[DSP_REG_A0+d]=0;expected[DSP_REG_A1+d]=y;expected[DSP_REG_A2+d]=y&0x800000?255:0;}
            }else{
                if(sel<2){high=expected[DSP_REG_A1+sel];low=expected[DSP_REG_A0+sel];}
                else if(sel<4){unsigned r=DSP_REG_X0+(sel-2)*2;high=expected[r+1];low=expected[r];}
                else if(sel<6){uint64_t raw=remaining_acc(c,sel-4);high=pm1_limited(raw,mode,&sr);low=short_long_low(raw,mode,high);}
                else {unsigned d=sel&1;high=pm1_limited(remaining_acc(c,d),mode,&sr);low=pm1_limited(remaining_acc(c,d^1),mode,&sr);}
                expected[DSP_REG_SR]=sr;
            }
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=c->read_y_peripheral=short_bit_no_read;c->write_peripheral=c->write_y_peripheral=short_bit_no_write;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(memcmp(expected,c->registers,sizeof(expected))||c->xram[addr]!=high||c->yram[addr]!=low||c->pc!=1||c->cycle_count!=2){
                fprintf(stderr,"Short long RAM oracle engine=%u mode=%u word=%x\n",engine,mode,word);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_long_load_flag_oracle(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned eas[] = {0x20,0x20,0x30,0x34};
    for(unsigned d=0;d<2;d++)for(unsigned tested=0;tested<2;tested++)
    for(unsigned profile=0;profile<2;profile++)for(unsigned ea=0;ea<4;ea++)for(unsigned repeat=0;repeat<2;repeat++){
        uint32_t word=0x488000|(d<<16)|(eas[ea]<<8)|(ea?0x4000:0)|3|(tested<<3);
        unsigned address=ea?0x90:0x20;uint32_t high=profile?0x800001:0x7fffff,low=0x112233;
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,word,0x90,1,mode,false);dsp_core_t *c=m->dsp->backend;
            remaining_set_acc(c,0,0);remaining_set_acc(c,1,0);c->registers[DSP_REG_R0]=address;
            uint32_t sr=(mode<<DSP_SR_S0)|0xff;c->registers[DSP_REG_SR]=sr;
            uint32_t expected=(sr&~((1u<<DSP_SR_E)|(1u<<DSP_SR_U)|(1u<<DSP_SR_N)|(1u<<DSP_SR_Z)|(1u<<DSP_SR_V)))|(mode==3?0:(1u<<DSP_SR_U)|(1u<<DSP_SR_Z));
            c->xram[address]=high;c->yram[address]=low;
            if(repeat){c->loop_rep=1;c->registers[DSP_REG_LC]=2;c->registers[DSP_REG_LCSAVE]=9;}
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            if(c->registers[DSP_REG_SR]!=expected||c->registers[DSP_REG_A0+d]!=low||c->registers[DSP_REG_A1+d]!=high||
                c->registers[DSP_REG_A2+d]!=(high&0x800000?255u:0u)||c->pc!=(repeat?0u:ea>=2?2u:1u)||
                c->cycle_count!=(ea>=2?4u:2u)||(repeat&&c->registers[DSP_REG_LC]!=1)){
                fprintf(stderr,"Long load TST oracle engine=%u mode=%u word=%x SR=%x/%x\n",engine,mode,word,c->registers[DSP_REG_SR],expected);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);
        cases++;
    }
}

static void check_constant_pair_ram(Machine *a, Machine *b, unsigned mode)
{
#if DSPJIT_HOST
    if (!mode) {
        for (uint32_t address=0;address<0x1000000;address++) {
            if (!!dspjit_test_paired_ram_address(address) != (address<0x800)) {
                fprintf(stderr,"Paired RAM classification address=%x\n",address);exit(1);
            }
        }
        if (dspjit_test_paired_ram_address(UINT32_MAX)) exit(1);
    }
#endif
    static const unsigned addresses[]={0,0x3f,0x40,0x90,0x7fe,0x7ff};
    static const unsigned alus[]={0,2,3,0x13,0x1b,0x40,0x83};
    for(unsigned address=0;address<ARRAY_SIZE(addresses);address++)
    for(unsigned sel=0;sel<8;sel++)for(unsigned load=0;load<2;load++)
    for(unsigned tag=0;tag<2;tag++)for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)for(unsigned profile=0;profile<2;profile++){
        uint32_t word=0x404000|((sel&3)<<16)|((sel&4)<<17)|(load<<15)|((tag?0x34:0x30)<<8)|alus[alu];
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,word,addresses[address],profile?0x10001:9,mode,profile!=0);dsp_core_t *c=m->dsp->backend;
            c->xram[addresses[address]]=profile?0x800001:0x7fffff;c->yram[addresses[address]]=profile?0xfedcba:0x112233;
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=c->read_y_peripheral=short_bit_no_read;c->write_peripheral=c->write_y_peripheral=short_bit_no_write;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(c->cycle_count!=4){fprintf(stderr,"Constant pair cycles word=%x\n",word);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b)){fprintf(stderr,"Constant pair word=%x address=%x\n",word,addresses[address]);exit(1);}
        cases++;
    }
}

static void check_constant_single_ram(Machine *a, Machine *b, unsigned mode)
{
#if DSPJIT_HOST
    if(!mode){
        for(uint32_t address=0;address<0x1000000;address++)for(unsigned space=0;space<2;space++)
            if(!!dspjit_test_single_ram_address(space,address)!=(address<(space?0x800u:0xc00u))){fprintf(stderr,"Single RAM classification space=%u address=%x\n",space,address);exit(1);}
        if(dspjit_test_single_ram_address(0,UINT32_MAX)||dspjit_test_single_ram_address(1,UINT32_MAX)||
            dspjit_test_single_ram_address(2,0)||dspjit_test_single_ram_address(-1,0))exit(1);
    }
#endif
    static const unsigned addresses[]={0,0x3f,0x40,0x90,0x7ff,0xbff,0xc00,0xfff,0x1400,0x17ff};
    static const unsigned regs[]={4,6,8,10,12,14,16,24,31},alus[]={0,3,0x13,0x40,0x83};
    for(unsigned space=0;space<2;space++)for(unsigned address=0;address<(space?5u:ARRAY_SIZE(addresses));address++)
    for(unsigned reg=0;reg<ARRAY_SIZE(regs);reg++)for(unsigned load=0;load<2;load++)for(unsigned tag=0;tag<2;tag++)
    for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)for(unsigned profile=0;profile<2;profile++){
        unsigned r=regs[reg],addr=addresses[address];
        uint32_t word=0x404000|((r&7)<<16)|((r&0x18)<<17)|(space<<19)|(load<<15)|((tag?0x34:0x30)<<8)|alus[alu];
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,word,addr,profile?0x10001:9,mode,profile!=0);dsp_core_t *c=m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp,space?'Y':'X',addr,profile?0x800001:0x7fffff);
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=c->read_y_peripheral=short_bit_no_read;c->write_peripheral=c->write_y_peripheral=short_bit_no_write;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(c->cycle_count!=4){fprintf(stderr,"Constant single cycles word=%x\n",word);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b)){fprintf(stderr,"Constant single word=%x address=%x\n",word,addr);exit(1);}
        cases++;
    }
}

static void check_constant_class_moves(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned addresses[]={0,0x3f,0x40,0x90,0x7ff,0xbff,0xc00,0xfff,0x1400,0x17ff};
    static const unsigned alus[]={0,3,0x13,0x40,0x83};
    for(unsigned family=0;family<2;family++)for(unsigned space=0;space<2;space++)for(unsigned address=0;address<(space?5u:ARRAY_SIZE(addresses));address++)
    for(unsigned primary=0;primary<(family?4u:2u);primary++)for(unsigned source=0;source<(family?2u:1u);source++)
    for(unsigned destination=0;destination<(family?2u:1u);destination++)for(unsigned load=0;load<(family?2u:1u);load++)for(unsigned tag=0;tag<2;tag++)
    for(unsigned alu=0;alu<ARRAY_SIZE(alus);alu++)for(unsigned profile=0;profile<2;profile++){
        unsigned addr=addresses[address];
        uint32_t word=family?0x100000|(space<<14)|(load<<15)|(primary<<(space?16:18))|(source<<(space?19:17))|(destination<<(space?18:16)):
                             0x080000|(primary<<16)|(space<<15);
        word|=((tag?0x34:0x30)<<8)|alus[alu];
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,word,addr,profile?0x10001:9,mode,profile!=0);dsp_core_t *c=m->dsp->backend;
            m->dsp->ops->write_memory(m->dsp,space?'Y':'X',addr,profile?0x800001:0x7fffff);
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=c->read_y_peripheral=short_bit_no_read;c->write_peripheral=c->write_y_peripheral=short_bit_no_write;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(c->cycle_count!=4){fprintf(stderr,"Constant class cycles word=%x\n",word);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b)){fprintf(stderr,"Constant class word=%x address=%x\n",word,addr);exit(1);}
        cases++;
    }
}

static void check_constant_bit_ram(Machine *a, Machine *b, unsigned mode)
{
    static const uint32_t codes[] = {0x0a0000, 0x0a0020, 0x0b0000, 0x0b0020};
    static const unsigned addresses[]={0,0x3f,0x40,0x90,0x7ff,0xbff,0xc00,0xfff,0x1400,0x17ff};
    for (unsigned space = 0; space < 2; space++)
    for (unsigned address = 0; address < (space ? 5u : ARRAY_SIZE(addresses)); address++)
    for (unsigned tag = 0; tag < 2; tag++)
    for (unsigned op = 0; op < 4; op++)
    for (unsigned bit = 0; bit < 16; bit++)
    for (unsigned profile = 0; profile < 2; profile++) {
        unsigned addr=addresses[address];
        uint32_t word = codes[op] | 0x4000 | (space << 6) | ((tag ? 0x34 : 0x30) << 8) | bit;
        uint32_t old = profile ? 0xffffffu : 0;
        uint32_t mask = 1u << bit;
        uint32_t result = op == 0 ? old & ~mask : op == 1 ? old | mask : op == 2 ? old ^ mask : old;
        Machine *machines[] = {a, b}; dspjit_test_reset_fallback_count();
        for (unsigned engine = 0; engine < 2; engine++) {
            Machine *m = machines[engine]; prepare(m, word, addr, 1, mode, false);
            dsp_core_t *c = m->dsp->backend;
            uint32_t sr = (mode << DSP_SR_S0) | 0x7f;
            c->registers[DSP_REG_SR] = sr;
            m->dsp->ops->write_memory(m->dsp,space?'Y':'X',addr,old);
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral = c->read_y_peripheral = short_bit_no_read;
            c->write_peripheral = c->write_y_peripheral = short_bit_no_write;
            if (!engine) { m->dsp->ops->step(m->dsp); c->cycle_count += c->instr_cycle; }
            else { m->dsp->save_cycles = 0; m->dsp->ops->run(m->dsp, 1); }
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if (m->dsp->ops->read_memory(m->dsp,space?'Y':'X',addr) != result || c->pc != 2 || c->cycle_count != 6 ||
                c->registers[DSP_REG_SR] != ((sr & 0x1fffe) | ((old >> bit) & 1))) {
                fprintf(stderr, "Constant RAM bit oracle engine=%u mode=%u word=%x\n", engine, mode, word); exit(1);
            }
        }
        if (dspjit_test_fallback_count() || compare_machines(a, b)) exit(1);
        cases++;
    }
}

static void check_vsl_constant_ram(Machine *a, Machine *b, unsigned mode)
{
    static const unsigned addresses[]={0,0x3f,0x40,0x90,0x7fe,0x7ff};
    static const uint64_t values[]={0,1,0xffffffffffffff,0x00400000112233,0xff800000aabbcc,0x123456abcdef};
    for(unsigned address=0;address<ARRAY_SIZE(addresses);address++)for(unsigned d=0;d<2;d++)
    for(unsigned insert=0;insert<2;insert++)for(unsigned value=0;value<ARRAY_SIZE(values);value++)
    for(unsigned repeat=0;repeat<2;repeat++)for(unsigned profile=0;profile<2;profile++){
        uint32_t word=0x0af0c0|(d<<16)|(insert<<4),addr=addresses[address];
        Machine *machines[]={a,b};dspjit_test_reset_fallback_count();
        for(unsigned engine=0;engine<2;engine++){
            Machine *m=machines[engine];prepare(m,word,addr,1,mode,false);dsp_core_t *c=m->dsp->backend;
            remaining_set_acc(c,d,values[value]);c->registers[DSP_REG_SR]=(mode<<DSP_SR_S0)|(profile?0x100ff:0);
            if(repeat){c->loop_rep=1;c->registers[DSP_REG_LC]=2;c->registers[DSP_REG_LCSAVE]=9;}
            uint32_t expected[DSP_REG_MAX];memcpy(expected,c->registers,sizeof(expected));if(repeat)expected[DSP_REG_LC]=1;
            uint32_t high=(values[value]>>24)&0xffffff,low=((values[value]<<1)|insert)&0xffffff;
            uint32_t (*rx)(dsp_core_t*,uint32_t)=c->read_peripheral,(*ry)(dsp_core_t*,uint32_t)=c->read_y_peripheral;
            void (*wx)(dsp_core_t*,uint32_t,uint32_t)=c->write_peripheral,(*wy)(dsp_core_t*,uint32_t,uint32_t)=c->write_y_peripheral;
            c->read_peripheral=c->read_y_peripheral=short_bit_no_read;c->write_peripheral=c->write_y_peripheral=short_bit_no_write;
            if(!engine){m->dsp->ops->step(m->dsp);c->cycle_count+=c->instr_cycle;}else{m->dsp->save_cycles=0;m->dsp->ops->run(m->dsp,1);}
            c->read_peripheral=rx;c->read_y_peripheral=ry;c->write_peripheral=wx;c->write_y_peripheral=wy;
            if(memcmp(expected,c->registers,sizeof(expected))||c->xram[addr]!=high||c->yram[addr]!=low||c->pc!=(repeat?0u:2u)||c->cycle_count!=4){
                fprintf(stderr,"VSL RAM oracle engine=%u mode=%u word=%x address=%x\n",engine,mode,word,addr);exit(1);}
        }
        if(dspjit_test_fallback_count()||compare_machines(a,b))exit(1);cases++;
    }
}

static void check_parallel_coverage(void)
{
#if DSPJIT_HOST
    unsigned parallel = 0, native = 0;
    for (uint32_t word = 0; word < 0x1000000; word++) {
        /* Independent encoding ranges; MOVEP neighbours stay nonparallel. */
        bool pm = word >= 0x100000 || (word & 0xfe4000) == 0x080000;
        unsigned alu = word & 255;
        bool expected = pm && alu != 4 && alu != 8 && alu != 12 && alu != 0x15;
        bool got = dspjit_test_parallel_native(word);
        if (got != expected) {
            fprintf(stderr, "Parallel eligibility word=%06x expected=%u got=%u\n", word, expected, got);
            exit(1);
        }
        parallel += pm;
        native += got;
    }
    if (parallel != 15794176 || native != 15547392) exit(1);
#else
    fputs("parallel eligibility requires a JIT host\n", stderr);
    exit(2);
#endif
}

int main(int argc, char **argv)
{
    unsigned suite = 4; /* Default: retain the complete, unpartitioned oracle. */
    if (argc == 3 && !strcmp(argv[1], "--suite")) {
        char *end;
        unsigned long selected = strtoul(argv[2], &end, 10);
        if (!*argv[2] || *end || selected >= 4) {
            fputs("native DSP: --suite requires 0, 1, 2 or 3\n", stderr);
            return 2;
        }
        suite = (unsigned)selected;
        argc = 1;
        fprintf(stderr, "native DSP: starting full-oracle suite %u/4\n", suite);
    }
    if (argc == 2 && !strcmp(argv[1], "--parallel-coverage")) {
        check_parallel_coverage();
        puts("native DSP: all 16777216 encodings audited; 15547392 parallel encodings eligible");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--bitcall-decode")) {
        check_bitcall_decode();
        puts("native DSP: 32768 bit-call decode probes agree");
        return 0;
    }
    bool vsl_ram_only = argc == 2 && !strcmp(argv[1], "--vsl-ram");
    bool constant_bit_only = argc == 2 && !strcmp(argv[1], "--constant-bit-ram");
    bool constant_class_only = argc == 2 && !strcmp(argv[1], "--constant-class-moves");
    bool class_callbacks_only = argc == 2 && !strcmp(argv[1], "--class-callbacks");
    bool constant_single_only = argc == 2 && !strcmp(argv[1], "--constant-single-ram");
    bool constant_pair_only = argc == 2 && !strcmp(argv[1], "--constant-pair-ram");
    bool long_load_flags_only = argc == 2 && !strcmp(argv[1], "--long-load-flags");
    bool long_limiter_only = argc == 2 && !strcmp(argv[1], "--long-move-limiter");
    bool short_parallel_ram_only = argc == 2 && !strcmp(argv[1], "--short-parallel-ram");
    bool short_bit_ram_only = argc == 2 && !strcmp(argv[1], "--short-bit-ram");
    bool budget_overflow_only = argc == 2 && !strcmp(argv[1], "--budget-overflow");
    bool halt_loops_only = argc == 2 && !strcmp(argv[1], "--store-halt-loops");
    bool y_store_only = argc == 2 && !strcmp(argv[1], "--y-store-retirement");
    bool pm0_only = argc == 2 && !strcmp(argv[1], "--parallel-class-ii");
    bool pm1_only = argc == 2 && !strcmp(argv[1], "--parallel-dual-move");
    bool rep_loops_only = argc == 2 && !strcmp(argv[1], "--rep-loop-setup");
    bool rep_branches_only = argc == 2 && !strcmp(argv[1], "--rep-branches");
    bool rep_events_only = argc == 2 && !strcmp(argv[1], "--rep-events");
    bool rep_cold_only = argc == 2 && !strcmp(argv[1], "--rep-cold-control");
    bool y_pp_calls_only = argc == 2 && !strcmp(argv[1], "--y-pp-calls");
    bool rep_first_only = argc == 2 && !strcmp(argv[1], "--rep-first-pass");
    bool cold_control_only = argc == 2 && !strcmp(argv[1], "--cold-control");
    bool repeat_status_only = argc == 2 && !strcmp(argv[1], "--repeat-status");
    bool memory_rep_only = argc == 2 && !strcmp(argv[1], "--memory-rep");
    bool interrupt_only = argc == 2 && !strcmp(argv[1], "--interrupt-retirement");
    bool rti_only = argc == 2 && !strcmp(argv[1], "--rti");
    remaining_smoke = argc == 2 && !strcmp(argv[1], "--remaining-smoke");
    bool remaining_control_only = argc == 2 && !strcmp(argv[1], "--remaining-control");
    bool remaining_data_only = argc == 2 && !strcmp(argv[1], "--remaining-data");
    bool remaining_only = argc == 2 && !strcmp(argv[1], "--remaining-opcodes");
    bool immediate_mac_only = argc == 2 && !strcmp(argv[1], "--immediate-mac");
    bool qq_program_moves_only = argc == 2 && !strcmp(argv[1], "--qq-program-movep");
    bool qq_register_moves_only = argc == 2 && !strcmp(argv[1], "--qq-register-movep");
    bool control_bitbranches_only = argc == 2 && !strcmp(argv[1], "--control-bitbranches");
    bool register_relative_calls_only = argc == 2 && !strcmp(argv[1], "--register-relative-calls");
    bool indirect_relative_calls_only = argc == 2 && !strcmp(argv[1], "--indirect-relative-calls");
    bool short_relative_calls_only = argc == 2 && !strcmp(argv[1], "--short-relative-calls");
    bool pp_relative_calls_only = argc == 2 && !strcmp(argv[1], "--pp-relative-calls");
    bool indirect_bitbranches_only = argc == 2 && !strcmp(argv[1], "--indirect-memory-bitbranches");
    bool short_bitbranches_only = argc == 2 && !strcmp(argv[1], "--short-memory-bitbranches");
    bool indirect_bitcalls_only = argc == 2 && !strcmp(argv[1], "--indirect-memory-bitcalls");
    bool short_bitcalls_only = argc == 2 && !strcmp(argv[1], "--short-memory-bitcalls");
    bool register_bitcalls_only = argc == 2 && !strcmp(argv[1], "--register-bitcalls");
    bool pp_calls_only = argc == 2 && !strcmp(argv[1], "--pp-calls");
    bool qq_relative_calls_only = argc == 2 && !strcmp(argv[1], "--qq-relative-calls");
    bool qq_calls_only = argc == 2 && !strcmp(argv[1], "--qq-calls");
    bool qq_jumps_only = argc == 2 && !strcmp(argv[1], "--qq-jumps");
    bool qq_branches_only = argc == 2 && !strcmp(argv[1], "--qq-branches");
    bool qq_bits_only = argc == 2 && !strcmp(argv[1], "--qq-bits");
    bool register_logical_only = argc == 2 && !strcmp(argv[1], "--register-logical-shifts");
    bool merge_only = argc == 2 && !strcmp(argv[1], "--merge");
    bool insert_only = argc == 2 && !strcmp(argv[1], "--insert");
    bool extract_only = argc == 2 && !strcmp(argv[1], "--extract");
    bool extractu_only = argc == 2 && !strcmp(argv[1], "--extractu");
    bool leading_bits_only = argc == 2 && !strcmp(argv[1], "--leading-bits");
    bool register_shifts_only = argc == 2 && !strcmp(argv[1], "--register-shifts");
    bool indirect_memory_loops_only = argc == 2 && !strcmp(argv[1], "--indirect-memory-loops");
    bool short_memory_loops_only = argc == 2 && !strcmp(argv[1], "--short-memory-loops");
    bool relative_calls_only = argc == 2 && !strcmp(argv[1], "--relative-calls");
    bool register_branches_only = argc == 2 && !strcmp(argv[1], "--register-branches");
    bool pc_relative_only = argc == 2 && !strcmp(argv[1], "--pc-relative-loads");
    bool rounded_multiply_only = argc == 2 && !strcmp(argv[1], "--rounded-multiply");
    bool y_long_only = argc == 2 && !strcmp(argv[1], "--y-long-offset");
    bool logical_shifts_only = argc == 2 && !strcmp(argv[1], "--logical-shifts");
    bool immediate_logic_only = argc == 2 && !strcmp(argv[1], "--immediate-logic");
    bool relative_only = argc == 2 && !strcmp(argv[1], "--relative");
    bool loops_only = argc == 2 && !strcmp(argv[1], "--loops");
    bool compare_only = argc == 2 && !strcmp(argv[1], "--compare");
    bool left_flags_only = argc == 2 && !strcmp(argv[1], "--left-flags");
    bool signed_right_only = argc == 2 && !strcmp(argv[1], "--signed-right");
    bool shifts_only = argc == 2 && !strcmp(argv[1], "--shift-boundaries");
    bool offset_control_only = argc == 2 && !strcmp(argv[1], "--offset-control");
    bool control_bits_only = argc == 2 && !strcmp(argv[1], "--control-bits");
    bool memory_bits_only = argc == 2 && !strcmp(argv[1], "--memory-bits");
    bool byte_logic_only = argc == 2 && !strcmp(argv[1], "--status-byte");
    bool divide_only = argc == 2 && !strcmp(argv[1], "--divide");
    bool normalize_only = argc == 2 && !strcmp(argv[1], "--normalize");
    bool multiply_only = argc == 2 && !strcmp(argv[1], "--multiply");
    bool program_peripheral_only = argc == 2 && !strcmp(argv[1], "--program-peripheral");
    bool peripheral_only = argc == 2 && !strcmp(argv[1], "--peripheral-control");
    bool program_control_only = argc == 2 && !strcmp(argv[1], "--program-control");
    bool register_only = argc == 2 && !strcmp(argv[1], "--register-control");
    bool effective_only = argc == 2 && !strcmp(argv[1], "--effective-control");
    bool startup_only = argc == 2 && !strcmp(argv[1], "--startup");
    bool program_only = argc == 2 && !strcmp(argv[1], "--program");
    if (argc != 1 && !vsl_ram_only && !constant_bit_only && !constant_class_only && !class_callbacks_only && !constant_single_only && !constant_pair_only && !long_load_flags_only && !long_limiter_only && !short_parallel_ram_only && !short_bit_ram_only && !budget_overflow_only && !halt_loops_only && !y_store_only && !pm0_only && !pm1_only && !rep_loops_only && !rep_branches_only && !rep_events_only && !rep_cold_only && !y_pp_calls_only && !rep_first_only && !cold_control_only && !repeat_status_only && !memory_rep_only && !interrupt_only && !rti_only && !remaining_smoke && !remaining_control_only && !remaining_data_only && !remaining_only && !immediate_mac_only && !qq_program_moves_only && !qq_register_moves_only && !control_bitbranches_only && !register_relative_calls_only && !indirect_relative_calls_only && !short_relative_calls_only && !pp_relative_calls_only && !indirect_bitbranches_only && !short_bitbranches_only && !indirect_bitcalls_only && !short_bitcalls_only && !register_bitcalls_only && !pp_calls_only && !qq_relative_calls_only && !qq_calls_only && !qq_jumps_only && !qq_branches_only && !qq_bits_only && !register_logical_only && !merge_only && !insert_only && !extract_only && !extractu_only && !leading_bits_only && !register_shifts_only && !indirect_memory_loops_only && !short_memory_loops_only && !relative_calls_only && !register_branches_only && !pc_relative_only && !rounded_multiply_only && !y_long_only && !logical_shifts_only && !immediate_logic_only && !relative_only && !loops_only && !program_only && !compare_only && !startup_only && !effective_only && !register_only && !program_control_only && !peripheral_only && !program_peripheral_only && !multiply_only && !normalize_only && !divide_only && !byte_logic_only && !memory_bits_only && !control_bits_only && !offset_control_only && !shifts_only && !signed_right_only && !left_flags_only) {
        fputs("usage: dspnative [--vsl-ram|--constant-bit-ram|--constant-class-moves|--class-callbacks|--constant-single-ram|--constant-pair-ram|--long-load-flags|--long-move-limiter|--short-parallel-ram|--short-bit-ram|--budget-overflow|--parallel-coverage|--store-halt-loops|--y-store-retirement|--parallel-class-ii|--parallel-dual-move|--rep-loop-setup|--rep-branches|--rep-events|--rep-cold-control|--y-pp-calls|--rep-first-pass|--cold-control|--repeat-status|--memory-rep|--interrupt-retirement|--rti|--remaining-smoke|--remaining-control|--remaining-data|--remaining-opcodes|--immediate-mac|--qq-program-movep|--qq-register-movep|--control-bitbranches|--register-relative-calls|--indirect-relative-calls|--short-relative-calls|--pp-relative-calls|--indirect-memory-bitbranches|--short-memory-bitbranches|--bitcall-decode|--indirect-memory-bitcalls|--short-memory-bitcalls|--register-bitcalls|--pp-calls|--qq-relative-calls|--qq-calls|--qq-jumps|--qq-branches|--qq-bits|--register-logical-shifts|--merge|--insert|--extract|--extractu|--leading-bits|--register-shifts|--indirect-memory-loops|--short-memory-loops|--relative-calls|--register-branches|--pc-relative-loads|--rounded-multiply|--y-long-offset|--logical-shifts|--immediate-logic|--relative|--loops|--program|--compare|--startup|--effective-control|--register-control|--program-control|--peripheral-control|--program-peripheral|--multiply|--normalize|--divide|--status-byte|--memory-bits|--control-bits|--offset-control|--shift-boundaries|--signed-right|--left-flags]\n", stderr);
        return 2;
    }
    Machine *a = machine_new(false), *b = machine_new(true);
    if (a->dsp->ops == b->dsp->ops) {
        fputs("native DSP test requires a JIT host\n", stderr);
        return 2;
    }
    DspJit *jit = ((dsp_core_t *)b->dsp->backend)->jit;
    assert(dspjit_test_mode_count(jit) == 0);
    uint64_t initially_committed = dspjit_test_committed_bytes(jit);
#ifdef _WIN32
    assert(initially_committed == (64u << 10));
#endif
    check_speculative_decode();
    check_bitcall_decode();
    if (vsl_ram_only || constant_bit_only || constant_class_only || class_callbacks_only || constant_single_only || constant_pair_only || long_load_flags_only || long_limiter_only || short_parallel_ram_only || short_bit_ram_only || budget_overflow_only || halt_loops_only || y_store_only || pm0_only || pm1_only || rep_loops_only || rep_branches_only || rep_events_only || rep_cold_only || y_pp_calls_only || rep_first_only || cold_control_only || repeat_status_only || memory_rep_only || interrupt_only || rti_only || remaining_smoke || remaining_control_only || remaining_data_only || remaining_only || immediate_mac_only || qq_program_moves_only || qq_register_moves_only || control_bitbranches_only || register_relative_calls_only || indirect_relative_calls_only || short_relative_calls_only || pp_relative_calls_only || indirect_bitbranches_only || short_bitbranches_only || indirect_bitcalls_only || short_bitcalls_only || register_bitcalls_only || pp_calls_only || qq_relative_calls_only || qq_calls_only || qq_jumps_only || qq_branches_only || qq_bits_only || register_logical_only || merge_only || insert_only || extract_only || extractu_only || leading_bits_only || register_shifts_only || indirect_memory_loops_only || short_memory_loops_only || relative_calls_only || register_branches_only || pc_relative_only || rounded_multiply_only || y_long_only || logical_shifts_only || immediate_logic_only || relative_only || loops_only || program_only || compare_only || startup_only || effective_only || register_only || program_control_only || peripheral_only || program_peripheral_only || multiply_only || normalize_only || divide_only || byte_logic_only || memory_bits_only || control_bits_only || offset_control_only || shifts_only || signed_right_only || left_flags_only) {
        for (unsigned mode = 0; mode < 4; mode++) {
            if (vsl_ram_only) { check_remaining_vsl(a,b,mode); check_vsl_constant_ram(a,b,mode); }
            if (constant_bit_only) check_constant_bit_ram(a,b,mode);
            if (constant_class_only) check_constant_class_moves(a,b,mode);
            if (class_callbacks_only) { check_native_pm0_peripheral(a,b,mode); check_native_pm1_peripheral(a,b,mode); }
            if (constant_single_only) check_constant_single_ram(a,b,mode);
            if (constant_pair_only) check_constant_pair_ram(a,b,mode);
            if (long_load_flags_only) { check_long_load_flags(a,b,mode); check_long_load_flag_oracle(a,b,mode); }
            if (long_limiter_only) check_long_move_limiter(a, b, mode);
            if (short_parallel_ram_only) check_short_parallel_ram(a, b, mode);
            if (short_bit_ram_only) check_short_bit_ram(a, b, mode);
            if (budget_overflow_only) check_budget_overflow(a, b, mode);
            if (halt_loops_only) check_store_halt_loops(a, b, mode);
            if (y_store_only) check_y_store_retirement(a, b, mode);
            if (pm0_only) { if (!mode) check_class_ii_decode(a); check_native_pm0(a, b, mode); check_native_pm0_oracle(a, b, mode); check_native_pm0_repeat(a, b, mode); check_native_pm0_peripheral(a, b, mode); }
            if (pm1_only) { check_native_pm1(a, b, mode); check_native_pm1_oracle(a, b, mode); check_native_pm1_repeat(a, b, mode); check_native_pm1_peripheral(a, b, mode); }
            if (rep_loops_only) check_native_rep_loop_setup(a, b, mode);
            if (rep_branches_only) { check_native_rep_branches(a, b, mode); check_native_rep_equal_target(a, b, mode); }
            if (rep_events_only) { check_native_rep_events(a, b, mode); check_native_rep_event_resume(a, b, mode); }
            if (rep_cold_only) { check_native_rep_cold(a, b, mode); check_native_rep_cold_cache(a, b, mode); }
            if (y_pp_calls_only) { check_operand_bitcalls(a, b, mode, 8); check_y_pp_absent(a, b, mode); }
            if (rep_first_only) { check_native_rep_first_pass(a, b, mode); check_native_rep_first_cache(a, b, mode); check_native_rep_first_resume(a, b, mode); }
            if (cold_control_only) { check_native_cold_control(a, b, mode); check_native_ill_sequence(a, b, mode); }
            if (repeat_status_only) { check_native_rep_status(a, b, mode); check_native_rep_status_cache(a, b, mode); }
            if (memory_rep_only) { check_native_memory_rep(a, b, mode); check_native_memory_rep_completion(a, b, mode); check_native_memory_rep_peripheral(a, b, mode); }
            if (interrupt_only) { check_native_interrupt_retirement(a, b, mode); check_native_interrupt_sequence(a, b, mode); check_native_long_interrupt(a, b, mode); check_native_interrupt_rep(a, b, mode); check_native_interrupt_rep_cache(a, b, mode); check_native_interrupt_invalidation(a, b, mode); }
            if (rti_only) { check_native_rti(a, b, mode); check_native_rti_loops(a, b, mode); check_native_rti_cache(a, b, mode); }
            if (remaining_smoke || remaining_control_only || remaining_only) {
                check_remaining_control(a, b, mode);
                check_remaining_forever_setup(a, b, mode);
            }
            if (remaining_smoke || remaining_only) check_remaining_arithmetic(a, b, mode);
            if (remaining_smoke || remaining_only || remaining_data_only) {
                check_remaining_normf(a, b, mode);
                check_remaining_vsl(a, b, mode);
                check_remaining_y_register(a, b, mode);
                check_remaining_y_program(a, b, mode);
                check_remaining_y_ea(a, b, mode);
            }
            if (immediate_mac_only) { check_immediate_mac_kind(a, b, mode, false); check_immediate_mac_kind(a, b, mode, true); }
            if (qq_program_moves_only) check_qq_program_moves(a, b, mode);
            if (qq_register_moves_only) check_qq_register_moves(a, b, mode);
            if (control_bitbranches_only) check_control_register_bitbranches(a, b, mode);
            if (register_relative_calls_only) check_register_relative_calls(a, b, mode);
            if (indirect_relative_calls_only) check_indirect_relative_calls(a, b, mode);
            if (short_relative_calls_only) check_short_relative_calls(a, b, mode);
            if (pp_relative_calls_only) check_pp_relative_calls(a, b, mode);
            if (indirect_bitbranches_only) check_indirect_memory_bitbranches(a, b, mode);
            if (short_bitbranches_only) check_short_memory_bitbranches(a, b, mode);
            if (indirect_bitcalls_only) check_indirect_memory_bitcalls(a, b, mode);
            if (short_bitcalls_only) check_short_memory_bitcalls(a, b, mode);
            if (register_bitcalls_only) check_register_bitcalls(a, b, mode);
            if (pp_calls_only) check_pp_calls(a, b, mode);
            if (qq_relative_calls_only) check_qq_relative_calls(a, b, mode);
            if (qq_calls_only) check_qq_calls(a, b, mode);
            if (qq_jumps_only) check_qq_jumps(a, b, mode);
            if (qq_branches_only) check_qq_branches(a, b, mode);
            if (qq_bits_only) check_qq_bits(a, b, mode);
            if (register_logical_only) check_register_logical_shifts(a, b, mode);
            if (merge_only) check_merge(a, b, mode);
            if (insert_only) check_insert(a, b, mode);
            if (extract_only) check_signed_extract(a, b, mode);
            if (extractu_only) check_unsigned_extract(a, b, mode);
            if (leading_bits_only) check_count_leading_bits(a, b, mode);
            if (register_shifts_only) check_register_arithmetic_shifts(a, b, mode);
            if (indirect_memory_loops_only) check_indirect_memory_loops(a, b, mode);
            if (short_memory_loops_only) check_short_memory_loops(a, b, mode);
            if (relative_calls_only) check_relative_calls(a, b, mode);
            if (register_branches_only) check_register_relative_branches(a, b, mode);
            if (pc_relative_only) check_pc_relative_loads(a, b, mode);
            if (rounded_multiply_only) check_immediate_rounded_multiply(a, b, mode);
            if (y_long_only) check_y_long_offset_moves(a, b, mode);
            if (logical_shifts_only) check_logical_shift_immediates(a, b, mode);
            if (immediate_logic_only) check_immediate_logic(a, b, mode);
            if (left_flags_only) {
                check_left_shift_operations(a, b, mode);
                check_immediate_shift_boundaries(a, b, mode);
                check_normalize(a, b, mode);
                check_divide_step(a, b, mode);
            }
            if (signed_right_only) {
                check_signed_right_operations(a, b, mode);
                check_immediate_shift_boundaries(a, b, mode);
                check_normalize(a, b, mode);
            }
            if (shifts_only) check_immediate_shift_boundaries(a, b, mode);
            if (offset_control_only) check_offset_control_moves(a, b, mode);
            if (control_bits_only) check_control_register_bits(a, b, mode);
            if (memory_bits_only) check_memory_bits(a, b, mode);
            if (byte_logic_only) check_status_byte_logic(a, b, mode);
            if (divide_only) check_divide_step(a, b, mode);
            if (normalize_only) check_normalize(a, b, mode);
            if (multiply_only) check_immediate_multiply(a, b, mode);
            if (program_peripheral_only) check_program_peripheral_transfers(a, b, mode);
            if (peripheral_only) check_peripheral_control_transfers(a, b, mode);
            if (program_control_only) check_program_control_transfers(a, b, mode);
            if (register_only) check_register_control_transfers(a, b, mode);
            if (effective_only) check_effective_control_stores(a, b, mode);
            if (startup_only) check_startup_operations(a, b, mode);
            if (compare_only) check_compare_immediates(a, b, mode);
            if (relative_only) check_relative_branches(a, b, mode);
            if (loops_only) {
                check_loop_setup(a, b, mode);
                check_register_loop_setup(a, b, mode);
            }
            if (program_only) check_program_transfers(a, b, mode);
            if (program_only) check_program_write_sequences(a, b, mode);
        }
        goto done;
    }
    /* Full-oracle suite 0: no cases are removed from the default run. */
    if (suite == 4 || suite == 0) {
    check_macr_rounding(a, b);
    check_rotate_carry(a, b);
    check_max_transfer(a, b);
    check_tcc(a, b);
    check_movec(a, b);
    check_data_write_invalidation(a, b);
    check_hot_control_registers(a, b);
    check_program_memory_reads(a, b);
    for (unsigned mode = 0; mode < 4; mode++) {
        check_startup_operations(a, b, mode);
        check_compare_immediates(a, b, mode);
        check_program_transfers(a, b, mode);
        check_program_write_sequences(a, b, mode);
    }
    for (unsigned mode = 0; mode < 4; mode++) { check_immediate_mac_kind(a, b, mode, false); check_immediate_mac_kind(a, b, mode, true); }
    for (unsigned mode = 0; mode < 4; mode++) {
        check_remaining_control(a, b, mode);
        check_remaining_forever_setup(a, b, mode);
        check_remaining_arithmetic(a, b, mode);
        check_remaining_normf(a, b, mode);
        check_remaining_vsl(a, b, mode);
        check_remaining_y_register(a, b, mode);
        check_remaining_y_program(a, b, mode);
        check_remaining_y_ea(a, b, mode);
    }
    check_parallel_coverage();
    check_class_ii_decode(a);
    }
    /* Full-oracle suite 1: no cases are removed from the default run. */
    if (suite == 4 || suite == 1) {
    for (unsigned mode = 0; mode < 4; mode++) { check_vsl_constant_ram(a,b,mode); check_constant_bit_ram(a,b,mode); check_constant_class_moves(a,b,mode); check_constant_single_ram(a,b,mode); check_constant_pair_ram(a,b,mode); check_long_load_flags(a,b,mode); check_long_load_flag_oracle(a,b,mode); check_long_move_limiter(a, b, mode); check_short_parallel_ram(a, b, mode); check_short_bit_ram(a, b, mode); check_budget_overflow(a, b, mode); check_store_halt_loops(a, b, mode); check_y_store_retirement(a, b, mode); check_native_pm0(a, b, mode); check_native_pm0_oracle(a, b, mode); check_native_pm0_repeat(a, b, mode); check_native_pm0_peripheral(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_pm1(a, b, mode); check_native_pm1_oracle(a, b, mode); check_native_pm1_repeat(a, b, mode); check_native_pm1_peripheral(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) check_native_rep_loop_setup(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) { check_native_rep_branches(a, b, mode); check_native_rep_equal_target(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_rep_events(a, b, mode); check_native_rep_event_resume(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_rep_cold(a, b, mode); check_native_rep_cold_cache(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_operand_bitcalls(a, b, mode, 8); check_y_pp_absent(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_rep_first_pass(a, b, mode); check_native_rep_first_cache(a, b, mode); check_native_rep_first_resume(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_cold_control(a, b, mode); check_native_ill_sequence(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_rep_status(a, b, mode); check_native_rep_status_cache(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_memory_rep(a, b, mode); check_native_memory_rep_completion(a, b, mode); check_native_memory_rep_peripheral(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_interrupt_retirement(a, b, mode); check_native_interrupt_sequence(a, b, mode); check_native_long_interrupt(a, b, mode); check_native_interrupt_rep(a, b, mode); check_native_interrupt_rep_cache(a, b, mode); check_native_interrupt_invalidation(a, b, mode); }
    for (unsigned mode = 0; mode < 4; mode++) { check_native_rti(a, b, mode); check_native_rti_loops(a, b, mode); check_native_rti_cache(a, b, mode); }
    check_status_restore_chains(a, b);
    check_logical_immediates(a, b);
    }
    /* Full-oracle suite 2: no cases are removed from the default run. */
    if (suite == 4 || suite == 2) {
    for (unsigned mode = 0; mode < 4; mode++) check_qq_program_moves(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_qq_register_moves(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_control_register_bitbranches(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_register_relative_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_indirect_relative_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_short_relative_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_pp_relative_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_indirect_memory_bitbranches(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_short_memory_bitbranches(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_indirect_memory_bitcalls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_short_memory_bitcalls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_register_bitcalls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_pp_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_qq_relative_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_qq_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_qq_jumps(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_qq_branches(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_qq_bits(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_register_logical_shifts(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_merge(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_insert(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_signed_extract(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_unsigned_extract(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_count_leading_bits(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_register_arithmetic_shifts(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_indirect_memory_loops(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_short_memory_loops(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_relative_calls(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_register_relative_branches(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_pc_relative_loads(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_immediate_rounded_multiply(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_y_long_offset_moves(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_logical_shift_immediates(a, b, mode);
    for (unsigned mode = 0; mode < 4; mode++) check_immediate_logic(a, b, mode);
    check_loop_address_reload(a, b);
    }
    /* Full-oracle suite 3: no cases are removed from the default run. */
    if (suite == 4 || suite == 3) {
    for (unsigned sr = 0; sr < 256; sr++) {
        for (unsigned cc = 0; cc < 16; cc++) {
            check(a, b, 0x0E0030 | (cc << 12), 0x30, 0x20000 | sr, 0, false);
            check(a, b, 0x0F0030 | (cc << 12), 0x30, 0x20000 | sr, 0, false);
        }
    }
    for (unsigned mode = 0; mode < 4; mode++) {
        /* Sweep every legal parallel ALU encoding. */
        check_relative_branches(a, b, mode);
        check_loop_setup(a, b, mode);
        check_register_loop_setup(a, b, mode);
        for (unsigned cc = 0; cc < 16; cc++) {
            for (unsigned sr = 0; sr <= 0xFF; sr += 0xFF) {
                unsigned input = 0xE0000 | sr;
                check(a, b, 0x0E0030 | (cc << 12), 0x30, input, mode, false);
                check(a, b, 0x0F0030 | (cc << 12), 0x30, input, mode, false);
                check(a, b, 0x0F0030 | (cc << 12), 0x30, input, mode, true);
                for (unsigned ea = 0; ea < 64; ea++) {
                    if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) {
                        continue;
                    }
                    check(a, b, 0x0AC0A0 | (ea << 8) | cc, 0x30, input, mode, false);
                    check(a, b, 0x0BC0A0 | (ea << 8) | cc, 0x30, input, mode, false);
                    check(a, b, 0x0BC0A0 | (ea << 8) | cc, 0x30, input, mode, true);
                }
            }
        }
        for (unsigned seed = 0; seed < 64; seed++) {
            check(a, b, 0x0C0030, 0x30, seed, mode, false);
            for (unsigned cc = 0; cc < 16; cc++) {
                check(a, b, 0x0E0030 | (cc << 12), 0x30, seed, mode, false);
                if (seed < 16) {
                    check(a, b, 0x0F0030 | (cc << 12), 0x30, seed, mode, false);
                    check(a, b, 0x0F0030 | (cc << 12), 0x30, seed, mode, true);
                }
            }
            for (unsigned ea = 0; ea < 64; ea++) {
                if ((ea >> 3) == 6 && (ea & 7) != 0 && (ea & 7) != 4) {
                    continue;
                }
                check(a, b, 0x0AC080 | (ea << 8), 0x30, seed, mode, false);
                for (unsigned cc = 0; cc < 16; cc++) {
                    check(a, b, 0x0AC0A0 | (ea << 8) | cc, 0x30, seed, mode, false);
                    if (seed < 16) {
                        check(a, b, 0x0BC0A0 | (ea << 8) | cc, 0x30, seed, mode, false);
                        check(a, b, 0x0BC0A0 | (ea << 8) | cc, 0x30, seed, mode, true);
                    }
                }
            }
        }
        for (unsigned alu = 0; alu < 256; alu++) {
            if (alu == 0x04 || alu == 0x08 || alu == 0x0C ||
                alu == 0x15) {
                continue;
            }
            for (unsigned seed = 0; seed < 16; seed++) {
                check(a, b, 0x200000 | alu, 0, seed, mode, false);
            }
        }
        for (unsigned seed = 0; seed < 192; seed++) {
            unsigned input = seed < 64 ? seed : 0x10000 | (seed - 64);
            static const uint32_t max_moves[] = {
                0x200000, 0x800000, 0xC08000, 0x808000, 0xC00000
            };
            for (unsigned pm = 0; pm < ARRAY_SIZE(max_moves); pm++) {
                check(a, b, max_moves[pm] | 0x1D, 0, input, mode, false);
            }
            for (unsigned d = 0; d < 2; d++) {
                for (unsigned src = 0; src < 7; src++) {
                    uint32_t alu = src == 0 ? 0x07 :
                                   src < 5 ? 0x47 + ((src - 1) << 4) :
                                   src == 5 ? 0x27 : 0x37;
                    alu |= d << 3;
                    /* No move, both stores, both loads and mixed X/Y
                     * transfers also test operand snapshots and liveness. */
                    static const uint32_t moves[] = {
                        0x200000, 0x800000, 0xC08000, 0x808000, 0xC00000
                    };
                    for (unsigned pm = 0; pm < ARRAY_SIZE(moves); pm++) {
                        check(a, b, moves[pm] | alu, 0, input, mode, false);
                    }
                }
            }
        }
        for (unsigned edge = 0; edge < 128; edge++) {
            for (unsigned d = 0; d < 2; d++) {
                for (unsigned y = 0; y < 2; y++) {
                    for (unsigned sub = 0; sub < 2; sub++) {
                        uint32_t alu = 0x21 | (y << 4) | (sub << 2) | (d << 3);
                        check(a, b, 0x200000 | alu, 0, 0x10000 | edge, mode, false);
                        check(a, b, 0x800000 | alu, 0, 0x10000 | edge, mode, false);
                    }
                }
            }
        }
        for (unsigned seed = 0; seed < 64; seed++) {
            for (unsigned d = 0; d < 2; d++) {
                for (unsigned y = 0; y < 2; y++) {
                    for (unsigned sub = 0; sub < 2; sub++) {
                        uint32_t alu = 0x21 | (y << 4) | (sub << 2) | (d << 3);
                        check(a, b, 0x200000 | alu, 0, seed, mode, false);
                        /* Parallel X/Y stores must keep both addresses and
                         * both source values live across the carry ALU. */
                        check(a, b, 0x800000 | alu, 0, seed, mode, false);
                    }
                }
                for (unsigned g = 0; g < 8; g++) {
                    if (g == 0 || g >= 4) {
                        check(a, b, 0x0C1FF0 | (g << 1) | d, 0, seed, mode, false);
                    }
                }
            }
            for (unsigned reg = DSP_REG_X0; reg <= DSP_REG_M7; reg++) {
                for (unsigned dir = 0; dir < 2; dir++) {
                    /* DMA next/start registers have no launch side effect. */
                    check(a, b, 0x084014 | (dir << 15) | (reg << 8), 0, seed, mode, false);
                }
            }
            check(a, b, 0x0D0030, 0, seed, mode, false);
            check(a, b, 0x0D0030, 0, seed, mode, true);
            for (unsigned ea = 0; ea < 64; ea++) {
                if ((ea >> 3) == 6 && (ea & 7) != 0) {
                    continue;
                }
                check(a, b, 0x0BC080 | (ea << 8), 0x30, seed, mode, false);
                check(a, b, 0x0BC080 | (ea << 8), 0x30, seed, mode, true);
            }
            for (unsigned bit = 0; bit < 16; bit++) {
                for (unsigned set = 0; set < 2; set++) {
                    uint32_t btest = (set << 5) | bit;
                    check(a, b, 0x0A8580 | btest, 0x30, seed, mode, false);
                    check(a, b, 0x0A0080 | (0x20 << 8) | btest, 0x30, seed, mode, false);
                    check(a, b, 0x0AC000 | (DSP_REG_A << 8) | btest, 0x30, seed, mode, false);
                    check(a, b, 0x0A4080 | (0x20 << 8) | btest, 0x30, seed, mode, false);
                    check(a, b, 0x0A4080 | (0x30 << 8) | btest, 0x30, seed, mode, false);
                }
            }
        }
    }
    check_parallel_discard_and_self_moves(a, b);
    check_register_bits(a, b);
    check_call_chains(a, b);
    check_loop_cache_identity(a, b);    }

done:
    assert(dspjit_test_mode_count(jit) == 8);
    assert(dspjit_test_committed_bytes(jit) >= initially_committed);
    assert(dspjit_test_committed_bytes(jit) <= (4u << 20));
#ifdef _WIN32
    /* A focused matrix can fit in the initial committed page. */
    if (argc == 1) assert(dspjit_test_committed_bytes(jit) > initially_committed);
#endif
    a->dsp->ops->finalize(a->dsp);
    b->dsp->ops->finalize(b->dsp);
    free(a->dsp);
    free(b->dsp);
    free(a);
    free(b);
    printf("native DSP: %u instruction boundaries agree; zero interpreter calls\n", cases);
    return 0;
}
