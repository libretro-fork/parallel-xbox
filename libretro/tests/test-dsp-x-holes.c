/* SPDX-License-Identifier: GPL-2.0-or-later */
#define DSP_FRAME_CONTINUATION_HELPERS_ONLY
#include "test-dsp-frame-continuation.c"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
static unsigned cases;
static void direct_holes(void)
{
    const uint32_t holes[] = { 0x1000, 0x1001, 0x13ff,   0x1800,
                               0x2000, 0x8000, 0xfffeff, 0xffff7f };
    for (unsigned jit = 0; jit < 2; jit++) {
        Machine *m = new_device(jit, true);
        DSPState *d = m->dsp;
        for (unsigned i = 0; i < ARRAY_SIZE(holes); i++) {
            size_t n = save(&vmstate_vp_dsp_state, d);
            uint8_t expected[sizeof(bytes)];
            memcpy(expected, bytes, n);
            CHECK(d->ops->read_memory(d, 'X', holes[i]) == 0);
            d->ops->write_memory(d, 'X', holes[i], 0x123456);
            CHECK(d->ops->read_memory(d, 'X', holes[i]) == 0);
            CHECK(!d->dma.mem_ptr(d->dma.mem_opaque, DSP_SPACE_X, holes[i], 1,
                                  false));
            CHECK(!d->dma.mem_ptr(d->dma.mem_opaque, DSP_SPACE_X, holes[i], 1,
                                  true));
            CHECK(save(&vmstate_vp_dsp_state, d) == n);
            CHECK(!memcmp(expected, bytes, n));
            cases++;
        }
        /* Both aliases retain their live bank and peripheral accesses retain
         * the existing bus path, rather than becoming zero/discard memory. */
        d->ops->write_memory(d, 'X', 0x1400, 0x765432);
        CHECK(d->ops->read_memory(d, 'X', 0xc00) == 0x765432);
        d->ops->write_memory(d, 'X', 0xffffb0, 1);
        CHECK(d->ops->read_memory(d, 'X', 0xffffb0) == 1);
        done(m);
    }
}
static void guests(void)
{
    /* Indirect R registers retain the existing 16-bit address model; host
     * bus reads above separately cover complete 24-bit hole addresses. */
    const uint32_t holes[] = { 0x1000, 0x13ff, 0x1800, 0xffff7f };
    for (unsigned jit = 0; jit < 2; jit++) {
        for (unsigned indirect = 0; indirect < 2; indirect++) {
            for (unsigned i = 0; i < ARRAY_SIZE(holes); i++) {
                Machine *m = new_device(jit, true);
                uint32_t absolute[] = { 0x44f400, 0x123456, 0x447000, holes[i],
                                        0x44f000, holes[i], 0x447000, 0x100,
                                        0x08f484, 1 };
                uint32_t pointer[] = { 0x44f400, 0x123456, 0x60f400, holes[i],
                                       0x446000, 0x44e000, 0x447000, 0x100,
                                       0x08f484, 1 };
                program(m->dsp, indirect ? pointer : absolute,
                        sizeof(absolute));
                dspjit_test_reset_entry_count();
                dspjit_test_reset_fallback_count();
                dsp_run_until_halt(m->dsp);
                CHECK(dsp_get_halt_requested(m->dsp));
                if (jit) {
                    CHECK(dspjit_test_entry_count() > 0);
                    CHECK(dspjit_test_fallback_count() == 0);
                }
                CHECK(m->dsp->ops->read_memory(m->dsp, 'X', 0x100) == 0);
                done(m);
                cases++;
            }
        }
    }
}
static void node(Machine *m, uint32_t address, uint32_t control, uint32_t count,
                 uint32_t dsp_address)
{
    uint32_t words[] = {
        NODE_POINTER_EOL, control, count, dsp_address, 0, 0, 63
    };
    for (unsigned i = 0; i < 7; i++) {
        m->dsp->ops->write_memory(m->dsp, 'X', address + i, words[i]);
    }
    DSPDMAState *dma = &m->dsp->dma;
    dma->control = 0;
    dma->eol = false;
    dsp_dma_write(dma, DMA_NEXT_BLOCK, address);
    dsp_dma_write(dma, DMA_CONTROL, DMA_CONTROL_ACTION_START);
    CHECK(dma->eol && (dma->next_block & NODE_POINTER_EOL));
}
static uint32_t mapped_x(uint32_t address)
{
    return address < 0x1000 || (address >= 0x1400 && address < 0x1800) ?
               0x123456 :
               0;
}
static void real_dma(void)
{
    const uint32_t starts[] = { 0xffe, 0x1000, 0x13fe, 0x17fe };
    const unsigned formats[] = { 0, 1, 2, 3, 6 };
    for (unsigned jit = 0; jit < 2; jit++) {
        for (unsigned scalar = 0; scalar < 2; scalar++) {
            for (unsigned f = 0; f < ARRAY_SIZE(formats); f++) {
                for (unsigned p = 0; p < ARRAY_SIZE(starts); p++) {
                    Machine *m = new_device(jit, true);
                    DSPState *d = m->dsp;
                    if (scalar)
                        d->dma.mem_ptr = NULL;
                    for (unsigned i = 0; i < 8; i++)
                        d->ops->write_memory(d, 'Y', i, 0);
                    unsigned format = formats[f];
                    unsigned size = format == 0 ? 1 : format == 1 ? 2 : 4;
                    for (unsigned i = 0; i < 8; i++) {
                        uint32_t a = starts[p] + i;
                        if (mapped_x(a))
                            d->ops->write_memory(d, 'X', a, 0x123456);
                    }
                    memset(m->scratch, 0x7d, 32);
                    node(m, 0x200,
                         (format << 10) | (15 << 5) | (1 << 14) |
                             NODE_CONTROL_DIRECTION,
                         4, starts[p]);
                    for (unsigned i = 0; i < 4; i++) {
                        uint32_t v =
                            mapped_x(starts[p] + i * (format == 3 ? 2 : 1));
                        uint32_t expected;
                        if (format == 0)
                            expected = (((v ^ 0x800000) + 0x8000) >> 16);
                        else if (format == 1)
                            expected = v >> 8;
                        else if (format == 2)
                            expected = v << 8;
                        else if (format == 3)
                            expected = (v >> 16) |
                                       (mapped_x(starts[p] + i * 2 + 1) << 8);
                        else
                            expected = v;
                        uint32_t actual =
                            size == 1 ? m->scratch[i] :
                            size == 2 ? lduw_le_p(m->scratch + i * 2) :
                                        ldl_le_p(m->scratch + i * 4);
                        CHECK(actual == expected);
                    }
                    /* Incoming data crossing the same windows must discard
                     * unmapped destination words without affecting aliases. */
                    memset(m->scratch, 0, 32);
                    node(m, 0x200, (format << 10) | (15 << 5) | (1 << 14), 4,
                         starts[p]);
                    for (unsigned i = 0; i < 4 * (format == 3 ? 2 : 1); i++) {
                        CHECK(d->ops->read_memory(d, 'X', starts[p] + i) ==
                              (format == 0 && mapped_x(starts[p] + i) ?
                                   0x800000u :
                                   0));
                    }
                    done(m);
                    cases++;
                }
            }
            /* Descriptor snapshot and writeback also use the real bus. The
             * seventh word straddles the last GP bank word and its hole. */
            Machine *m = new_device(jit, true);
            if (scalar)
                m->dsp->dma.mem_descriptor = NULL;
            for (unsigned i = 0; i < 4; i++)
                m->dsp->ops->write_memory(m->dsp, 'X', 0x40 + i, 0x123456);
            node(m, 0xffc,
                 (6 << 10) | (15 << 5) | (1 << 14) | 16 |
                     NODE_CONTROL_DIRECTION,
                 4, 0x40);
            CHECK(m->dsp->ops->read_memory(m->dsp, 'X', 0x1000) == 0);
            CHECK(ldl_le_p(m->scratch) == 0x123456);
            /* A descriptor wholly in a hole is zero, so it follows X:0. */
            uint32_t end[] = { NODE_POINTER_EOL, 0, 0, 0, 0, 0, 0 };
            for (unsigned i = 0; i < 7; i++)
                m->dsp->ops->write_memory(m->dsp, 'X', i, end[i]);
            m->dsp->dma.control = 0;
            m->dsp->dma.eol = false;
            dsp_dma_write(&m->dsp->dma, DMA_NEXT_BLOCK, 0x1000);
            dsp_dma_write(&m->dsp->dma, DMA_CONTROL, DMA_CONTROL_ACTION_START);
            CHECK(m->dsp->dma.eol &&
                  (m->dsp->dma.next_block & NODE_POINTER_EOL));
            done(m);
            cases++;
        }
    }
}
static void restore_guest(void)
{
    for (unsigned src = 0; src < 2; src++) {
        for (unsigned dst = 0; dst < 2; dst++) {
            Machine *a = new_device(src, true);
            Machine *b = new_device(dst, true);
            uint32_t words[] = { 0x0640a0, 0x000000, 0x44f400, 0x765432,
                                 0x447000, 0x1000,   0x44f000, 0x1000,
                                 0x447000, 0x100,    0x08f484, 1 };
            program(a->dsp, words, sizeof(words));
            dsp_run(a->dsp, 1);
            CHECK(!dsp_get_halt_requested(a->dsp));
            size_t n = save(&vmstate_vp_dsp_state, a->dsp);
            load(&vmstate_vp_dsp_state, b->dsp, n);
            dsp_run_until_halt(a->dsp);
            dsp_run_until_halt(b->dsp);
            CHECK(dsp_get_halt_requested(a->dsp) &&
                  dsp_get_halt_requested(b->dsp));
            CHECK(!a->dsp->ops->read_memory(a->dsp, 'X', 0x100));
            CHECK(!b->dsp->ops->read_memory(b->dsp, 'X', 0x100));
            CHECK(dsp_get_cycle_count(a->dsp) == dsp_get_cycle_count(b->dsp));
            done(a);
            done(b);
            cases++;
        }
    }
}
int main(void)
{
    guests();
    real_dma();
    direct_holes();
    restore_guest();
    printf("PASS GP X holes: %u actual C/native guest, DMA, unchanged state "
           "and cross-engine stream cases\n",
           cases);
    return 0;
}
