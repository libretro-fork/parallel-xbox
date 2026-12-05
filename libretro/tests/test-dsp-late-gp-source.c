/* SPDX-License-Identifier: GPL-2.0-or-later */
#define DSP_FRAME_CONTINUATION_HELPERS_ONLY
#include "test-dsp-frame-continuation.c"
#include "hw/xbox/mcpx/apu/apu_debug.h"
#include "hw/xbox/mcpx/apu/apu_regs.h"
#include "hw/xbox/mcpx/apu/sample.h"
static bool ownership_gp_dma_guard, ownership_enabled, ownership_is_worker;
static retro_atomic_int_t ownership_ready, ownership_posted, ownership_done;
typedef struct MCPXAPUState {
    struct {
        DSPState *dsp;
        bool realtime;
    } gp, ep;
    struct {
        uint32_t ep_rst, gp_rst;
    } dsp_state;
    struct {
        int point;
    } monitor;
} MCPXAPUState;
static int16_t *mcpx_apu_monitor_begin(size_t n)
{
    return NULL;
}
static int32_t mcpx_apu_monitor_gain_q16(void)
{
    return 65536;
}
static int16_t mcpx_apu_monitor_scale_s16(int16_t v, int32_t g)
{
    return v;
}
static void mcpx_apu_monitor_end(size_t n)
{
}
static void mcpx_apu_monitor_push_silence(void)
{
}
static void mcpx_apu_monitor_gp51(const uint32_t *planes)
{
    /* This fixture routes the GP to the EP reader. */
    abort();
}
/* GP EP CALLERS */
typedef struct Run {
    MCPXAPUState apu;
    Machine *gp, *ep;
    uint8_t shared[8192];
    unsigned tick, completed, ep_blocks, stale_tiles, mixed_slices;
    unsigned epochs[16];
    uint64_t retired;
    bool overloaded, boundary_reads;
} Run;
static Run *active;
static void shared_walk(void *opaque, uint32_t address, size_t length,
                        bool output, dsp_dma_run_func fn, void *user)
{
    Run *r = active;
    CHECK(r && (opaque == r->gp || opaque == r->ep));
    CHECK(address >= 0x1000 && address + length <= 0x1800);
    if (opaque == r->gp) {
        CHECK(output && length == 128);
        CHECK(address == 0x1000 + (r->completed % 16) * 128);
        fn(user, r->shared + address, length);
        for (unsigned i = 0; i < 32; i++) {
            uint32_t sample = ldl_le_p(r->shared + address + i * 4);
            CHECK(sample && sample <= r->tick + 1);
            if (!r->overloaded || (i && !r->boundary_reads))
                CHECK(sample == r->tick + 1);
            else if (r->boundary_reads)
                CHECK(sample >= r->tick);
        }
        r->epochs[r->completed % 16] = r->completed + 1;
        if (ldl_le_p(r->shared + address) !=
            ldl_le_p(r->shared + address + 124))
            r->mixed_slices++;
        r->completed++;
    } else {
        CHECK(!output && length == 1024 && !(r->tick % 8));
        uint8_t expected[1024];
        memcpy(expected, r->shared + address, length);
        int first = (int)r->tick - 8;
        for (unsigned i = 0; i < 8; i++) {
            unsigned expected_epoch = first < 0 ? 0 : (unsigned)first + i + 1;
            if (r->epochs[(address - 0x1000) / 128 + i] != expected_epoch)
                r->stale_tiles++;
        }
        fn(user, r->shared + address, length);
        /* The production EP reader is followed by a real FIFO output node.
         * Remember its exact input, then compare after the whole guest runs. */
        memcpy(r->ep->scratch + 0x8000, expected, sizeof(expected));
        r->ep_blocks++;
    }
}
static void set_node(DSPState *d, unsigned at, const uint32_t words[7])
{
    for (unsigned i = 0; i < 7; i++)
        d->ops->write_memory(d, 'X', at + i, words[i]);
}
static Run *prepare(unsigned gp_jit, unsigned ep_jit, unsigned passes)
{
    Run *r = calloc(1, sizeof(*r));
    CHECK(r);
    r->gp = new_device(gp_jit, true);
    r->ep = new_device(ep_jit, false);
    r->apu.gp.dsp = r->gp->dsp;
    r->apu.ep.dsp = r->ep->dsp;
    r->apu.gp.realtime = r->apu.ep.realtime = true;
    r->apu.dsp_state.gp_rst = r->apu.dsp_state.ep_rst = 3;
    r->apu.monitor.point = MCPX_APU_DEBUG_MON_VP;
    r->overloaded = passes > 20;
    r->boundary_reads = passes == 22;
    uint32_t code[512];
    unsigned n = 0;
#define WORD(v) code[n++] = (v)
    WORD(0x0a8581);
    WORD(0);
    WORD(0x08f485);
    WORD(2);
    WORD(0x44f000);
    WORD(0x1400);
    WORD(0x447000);
    WORD(0x100);
    for (unsigned i = 0; i < passes; i++) {
        /* In the 22-pass case the last REP places a sample read on the
         * source tick where the input bank changes. */
        unsigned count = passes == 22 && i == 21 ? 2560 : 4095;
        WORD(0x0600a0 | ((count & 255) << 8) | (count >> 8));
        WORD(0);
    }
    for (unsigned i = 1; i < 32; i++) {
        WORD(0x44f000);
        WORD(0x1400);
        WORD(0x447000);
        WORD(0x100 + i);
    }
    WORD(0x08f494);
    WORD(0x200);
    WORD(0x08f496);
    WORD(1);
    unsigned wait = n;
    WORD(0x0a8587);
    WORD(wait);
    WORD(0x08f484);
    WORD(1);
    WORD(0x0af080);
    WORD(0);
    program(r->gp->dsp, code, n * sizeof(uint32_t));
    n = 0;
    WORD(0x0a8581);
    WORD(0);
    WORD(0x08f485);
    WORD(2);
    WORD(0x08f494);
    WORD(0x200);
    WORD(0x08f496);
    WORD(1);
    wait = n;
    WORD(0x0a8587);
    WORD(wait);
    WORD(0x08f484);
    WORD(1);
    WORD(0x0af080);
    WORD(0);
    program(r->ep->dsp, code, n * sizeof(uint32_t));
#undef WORD
    const uint32_t gp[] = { 0x4000, (6 << 10) | (14 << 5) | (1 << 14) | 16 | 2,
                            32,     0x100,
                            0,      0x1000,
                            2047 };
    const uint32_t ep_in[] = { 0x210, (6 << 10) | (14 << 5) | (1 << 14) | 16,
                               256,   0x100,
                               1024,  0x1000,
                               2047 };
    const uint32_t ep_out[] = {
        0x4000, (6 << 10) | (1 << 14) | 2, 256, 0x100, 0, 0, 0
    };
    set_node(r->gp->dsp, 0x200, gp);
    set_node(r->ep->dsp, 0x200, ep_in);
    set_node(r->ep->dsp, 0x210, ep_out);
    r->gp->dsp->dma.scratch_walk = shared_walk;
    r->ep->dsp->dma.scratch_walk = shared_walk;
    return r;
}
static void step(Run *r)
{
    active = r;
    static int64_t mix[32][32];
    unsigned tag = r->tick + 1;
    for (unsigned i = 0; i < 32; i++)
        for (unsigned j = 0; j < 32; j++)
            mix[i][j] = (int64_t)tag * (INT64_C(1) << VP_MIX_SHIFT);
    unsigned before = r->ep_blocks;
    dsp_run_gp(&r->apu, mix);
    r->retired += dsp_get_cycle_count(r->gp->dsp);
    dsp_run_ep(&r->apu, r->tick);
    if (r->ep_blocks != before) {
        CHECK(r->ep_blocks == before + 1);
        CHECK(!memcmp(r->ep->fifo[0] + before * 1024, r->ep->scratch + 0x8000,
                      1024));
    }
    if (!r->overloaded) {
        CHECK(r->completed == r->tick + 1);
        CHECK(!r->mixed_slices && !r->stale_tiles);
    } else {
        CHECK((int64_t)r->retired + r->gp->dsp->save_cycles ==
              (int64_t)(r->tick + 1) * 88875);
    }
    CHECK(r->ep_blocks == r->tick / 8 + 1);
    r->tick++;
}
static void dispose(Run *r)
{
    done(r->gp);
    done(r->ep);
    free(r);
}
static Run *restore(Run *source, unsigned gp_jit, unsigned ep_jit,
                    unsigned passes)
{
    uint8_t gp[131072], ep[131072];
    size_t gn = save(&vmstate_vp_dsp_state, source->gp->dsp);
    CHECK(gn <= sizeof(gp));
    memcpy(gp, bytes, gn);
    size_t en = save(&vmstate_vp_dsp_state, source->ep->dsp);
    CHECK(en <= sizeof(ep));
    memcpy(ep, bytes, en);
    Run *target = prepare(gp_jit, ep_jit, passes);
    memcpy(bytes, gp, gn);
    load(&vmstate_vp_dsp_state, target->gp->dsp, gn);
    memcpy(bytes, ep, en);
    load(&vmstate_vp_dsp_state, target->ep->dsp, en);
    memcpy(target->shared, source->shared, sizeof(source->shared));
    memcpy(target->ep->fifo, source->ep->fifo, sizeof(source->ep->fifo));
    memcpy(target->ep->fifo_cur, source->ep->fifo_cur,
           sizeof(source->ep->fifo_cur));
    memcpy(target->epochs, source->epochs, sizeof(source->epochs));
    target->tick = source->tick;
    target->completed = source->completed;
    target->ep_blocks = source->ep_blocks;
    target->stale_tiles = source->stale_tiles;
    target->mixed_slices = source->mixed_slices;
    target->retired = source->retired;
    return target;
}
int main(void)
{
    const unsigned workloads[] = {16, 22, 24};
    uint8_t reference[4096];
    for (unsigned w = 0; w < ARRAY_SIZE(workloads); w++) {
        unsigned passes = workloads[w];
        for (unsigned gp = 0; gp < 2; gp++)
            for (unsigned ep = 0; ep < 2; ep++) {
                Run *a = prepare(gp, ep, passes);
                while (a->tick < 13)
                    step(a);
                Run *b = restore(a, gp ^ 1, ep ^ 1, passes);
                while (a->tick < 32) {
                    step(a);
                    step(b);
                    CHECK(a->completed == b->completed &&
                          a->mixed_slices == b->mixed_slices &&
                          a->stale_tiles == b->stale_tiles);
                    CHECK(!memcmp(a->shared, b->shared, sizeof(a->shared)));
                    CHECK(
                        !memcmp(a->ep->fifo, b->ep->fifo, sizeof(a->ep->fifo)));
                }
                printf("GP/EP source: passes%u engines%u/%u ticks%u GPframes%u "
                       "EPblocks%u mixed%u stale%u retired%llu debt%d\n",
                       passes, gp, ep, a->tick, a->completed, a->ep_blocks,
                       a->mixed_slices, a->stale_tiles,
                       (unsigned long long)a->retired, a->gp->dsp->save_cycles);
                if (!gp && !ep)
                    memcpy(reference, a->ep->fifo[0], sizeof(reference));
                CHECK(!memcmp(reference, a->ep->fifo[0], sizeof(reference)));
                if (passes == 22)
                    CHECK(a->completed == 31 && a->mixed_slices == 31 &&
                          !a->stale_tiles);
                else if (a->overloaded)
                    CHECK(a->completed < 32 && a->mixed_slices &&
                          a->stale_tiles);
                dispose(a);
                dispose(b);
            }
    }
    puts("PASS actual GP/EP source stages, DMA ring/FIFO, bounded overload and "
         "switched-engine streams");
    return 0;
}
