/* SPDX-License-Identifier: GPL-2.0-or-later */
#define DSP_FRAME_CONTINUATION_HELPERS_ONLY
#include "test-dsp-frame-continuation.c"
#include "ui/xemu-settings.h"
struct config g_config;
static Machine *irq_device(bool jit, bool gp)
{
    Machine *m = calloc(1, sizeof(*m));
    CHECK(m);
    g_config.audio.use_dsp_jit = jit;
    m->dsp = dsp_init(m, scratch_walk, fifo_walk, gp);
    CHECK(m->dsp && m->dsp->dma.interrupt_opaque == m->dsp);
    return m;
}
static void node(DSPState *d, unsigned sel, bool empty)
{
    const uint32_t desc[] = { 0x4000,
                              (6 << 10) | (15 << 5) | (1 << 14) | 2 |
                                  (sel << 2) | (1 << 13),
                              empty ? 0 : 2,
                              0x80,
                              0,
                              0,
                              0 };
    for (unsigned n = 0; n < 7; n++)
        d->ops->write_memory(d, 'X', 0x40 + n, desc[n]);
    d->ops->write_memory(d, 'X', 0x80, 0x123456);
    d->ops->write_memory(d, 'X', 0x81, 0xabcdef);
    write_peripheral(d, 0xffffd4, 0x40);
    write_peripheral(d, 0xffffd6, 1);
}
int main(void)
{
    unsigned cases = 0;
    for (unsigned src = 0; src < 2; src++)
        for (unsigned dst = 0; dst < 2; dst++)
            for (unsigned gp = 0; gp < 2; gp++)
                for (unsigned sel = 0; sel < 4; sel++)
                    for (unsigned empty = 0; empty < 2; empty++) {
                        Machine *a = irq_device(src, gp),
                                *b = irq_device(dst, gp);
                        DSPState *d = a->dsp;
                        node(d, sel, empty);
                        uint32_t bit = sel ? 1u << (3 + sel) : 0;
                        CHECK(d->interrupts == bit && d->dma.eol &&
                              !d->dma.error);
                        size_t n = save(&vmstate_vp_dsp_state_baseline, d);
                        uint8_t expected[sizeof(bytes)];
                        memcpy(expected, bytes, n);
                        CHECK(save(&vmstate_vp_dsp_state, d) == n &&
                              !memcmp(expected, bytes, n));
                        load(&vmstate_vp_dsp_state, b->dsp, n);
                        CHECK(b->dsp->interrupts == bit);
                        CHECK(read_peripheral(b->dsp, 0xffffc5) ==
                              (bit | 0x80));
                        write_peripheral(b->dsp, 0xffffc5, 0x80);
                        CHECK(read_peripheral(b->dsp, 0xffffc5) == bit);
                        dsp_set_engine(b->dsp, !dst);
                        CHECK(b->dsp->interrupts == bit);
                        write_peripheral(b->dsp, 0xffffc5, bit);
                        CHECK(!read_peripheral(b->dsp, 0xffffc5));
                        node(b->dsp, sel, empty);
                        CHECK(b->dsp->interrupts == bit);
                        write_peripheral(b->dsp, 0xffffc5, bit);
                        dsp_reset(b->dsp);
                        node(b->dsp, sel, empty);
                        CHECK(b->dsp->interrupts == bit);
                        done(a);
                        done(b);
                        cases++;
                    }
    printf("PASS %u actual DMA selector/ignored-flag, cross-engine QEMU "
           "stream/old-byte/engine-switch/reset cases\n",
           cases);
    return 0;
}
