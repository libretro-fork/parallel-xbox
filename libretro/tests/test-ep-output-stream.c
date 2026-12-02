/* SPDX-License-Identifier: GPL-2.0-or-later */

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <retro_atomic.h>
#include "hw/xbox/mcpx/apu/apu_debug.h"
#include "hw/xbox/mcpx/apu/apu_regs.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma.h"
#define NUM_SAMPLES_PER_FRAME 32
#define GET_MASK(v, m) ((v) & (m))
#define APU_REG_SET_MASK(d, r, m, v) \
    ((d)->regs[(r) / 4] = ((d)->regs[(r) / 4] & ~(m)) | ((v) & (m)))
#define DPRINTF(...) ((void)0)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
typedef uint64_t hwaddr;
typedef struct MCPXAPUState {
    uint32_t regs[0x1100];
    struct {
        int point;
    } monitor;
    struct {
        int16_t ep_spare[256][2];
        uint64_t ep_monitor_drops;
    } dsp_state;
} MCPXAPUState;
typedef int Error;
static void error_setg(Error **e, const char *t)
{
    (void)e;
    (void)t;
    abort();
}
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d);
/* MONITOR */
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d)
{
    (void)d;
    mcpx_apu_monitor_push_silence();
}
static uint8_t ring[4096];
static unsigned calls, tag;
static uint32_t apu_reg_r(MCPXAPUState *d, hwaddr reg)
{
    assert(reg / 4 < 0x1100);
    return d->regs[reg / 4];
}
static void scatter_gather_walk(MCPXAPUState *d, hwaddr table, unsigned max,
                                uint32_t addr, size_t len, bool dir,
                                dsp_dma_run_func fn, void *user)
{
    assert(addr < sizeof(ring) && len <= sizeof(ring) - addr && dir);
    fn(user, ring + addr, len);
}
/* FIFO */
static void producer(void *u, uint8_t *p, size_t n)
{
    assert(n == 1024);
    calls++;
    for (unsigned i = 0; i < n / 2; i++)
        ((uint16_t *)p)[i] = tag;
}
static void emit(MCPXAPUState *d, unsigned value)
{
    tag = value;
    unsigned before = calls;
    ep_fifo_walk(d, 0, 1024, true, producer, NULL);
    assert(calls ==
           before + (d->monitor.point == MCPX_APU_DEBUG_MON_VP ? 0 : 1));
}
int main(void)
{
    MCPXAPUState d = { 0 };
    Error *err = NULL;
    d.regs[NV_PAPU_EPOFEND0 / 4] = 4096;
    d.monitor.point = MCPX_APU_DEBUG_MON_EP;
    mcpx_apu_monitor_init(&d, &err);
    assert(!err);
    const int16_t *p;
    size_t n = libretro_audio_read_begin(&p);
    libretro_audio_read_end(n);
    emit(&d, 111);
    emit(&d, 222);
    n = libretro_audio_read_begin(&p);
    assert(n == 512);
    for (unsigned i = 0; i < 512; i++)
        assert(p[i] == 111);
    for (unsigned i = 512; i < 1024; i++)
        assert(p[i] == 222);
    int16_t snapshot[16384 * 2];
    uint32_t ahead;
    size_t frames = mcpx_apu_monitor_save(snapshot, 16384, &ahead);
    assert(frames == 512 && ahead == 16);
    libretro_audio_discard();
    mcpx_apu_monitor_restore(snapshot, frames, ahead);
    /* A new block while prior ahead credit is outstanding appends in order. */
    emit(&d, 333);
    n = libretro_audio_read_begin(&p);
    assert(n == 768);
    for (unsigned i = 1024; i < 1536; i++)
        assert(p[i] == 333);
    for (unsigned i = 0; i < 24; i++)
        mcpx_apu_monitor_push_silence();
    uint32_t after;
    assert(mcpx_apu_monitor_save(snapshot, 16384, &after) == 768 && !after);
    libretro_audio_read_end(n);
    /* Capacity is fixed. Missing monitor room never blocks guest progress. */
    unsigned cur = d.regs[NV_PAPU_EPOFCUR0 / 4];
    for (unsigned i = 0; i < 70; i++)
        emit(&d, 1000 + i);
    assert(d.dsp_state.ep_monitor_drops == 6);
    assert(d.regs[NV_PAPU_EPOFCUR0 / 4] == ((cur + 70 * 1024) % 4096));
    n = libretro_audio_read_begin(&p);
    assert(n == 16384);
    for (unsigned block = 0; block < 64; block++)
        for (unsigned i = 0; i < 512; i++)
            assert(p[block * 512 + i] == (int16_t)(1000 + block));
    libretro_audio_read_end(n);
    /* Disabled monitor uses the same guest ring progression without drops. */
    d.monitor.point = MCPX_APU_DEBUG_MON_VP;
    uint64_t drops = d.dsp_state.ep_monitor_drops;
    emit(&d, 555);
    assert(d.dsp_state.ep_monitor_drops == drops);
    assert(libretro_audio_read_begin(&p) == 0);
    for (unsigned i = 0; i < sizeof(ring); i++)
        assert(ring[i] == 0);
    d.monitor.point = MCPX_APU_DEBUG_MON_AC97;
    emit(&d, 0x1234);
    bool found = false;
    for (unsigned i = 0; i < sizeof(ring); i++)
        found |= ring[i] != 0;
    assert(found);
    mcpx_apu_monitor_finalize(&d);
    puts("PASS real FIFO+SPSC: distinct consecutive blocks, outstanding ahead, "
         "monitor save/restore, saturation64+6, disabled/AC97 guest progress");
    return 0;
}
