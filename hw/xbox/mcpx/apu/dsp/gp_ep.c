/*
 * QEMU MCPX Audio Processing Unit implementation
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2018-2019 Jannik Vogel
 * Copyright (c) 2019-2025 Matt Borgerson
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "hw/xbox/mcpx/apu/apu_int.h"
#include "hw/xbox/mcpx/apu/monitor.h"

/* The option values the DSPs were last set up for: none on a new device
 * (mcpx_apu_dsp_init), so new content gets its monitor point and engine
 * whatever the last content ran with */
static int last_known_dsp_pref = -1;
static int last_known_jit_pref = -1;
static int last_known_aci_pref = -1;
static int last_known_gp51_pref = -1;

void mcpx_apu_update_dsp_preference(MCPXAPUState *d)
{
    bool gp51 = libretro_audio_gp51_requested();
    MCPXAudioSource aci = gp51 ? MCPX_AUDIO_APU : libretro_audio_aci_requested();
    if (last_known_dsp_pref == (int)g_config.audio.use_dsp &&
        last_known_jit_pref == (int)g_config.audio.use_dsp_jit &&
        last_known_aci_pref == (int)aci && last_known_gp51_pref == (int)gp51) {
        return;
    }
    /* Drain the old engine before changing its monitor or JIT state. */

    if (last_known_dsp_pref != (int)g_config.audio.use_dsp || last_known_aci_pref != (int)aci ||
        last_known_gp51_pref != (int)gp51) {
        if (g_config.audio.use_dsp) {
            d->monitor.point = MCPX_APU_DEBUG_MON_GP_OR_EP;
            d->gp.realtime = true;
            d->ep.realtime = true;
        } else {
            d->monitor.point = MCPX_APU_DEBUG_MON_VP;
            d->gp.realtime = false;
            d->ep.realtime = false;
        }
        if (aci) d->monitor.point = MCPX_APU_DEBUG_MON_AC97;
        if (gp51) {
            d->monitor.point = MCPX_APU_DEBUG_MON_GP_SURROUND;
            d->gp.realtime = true;
        }
        last_known_gp51_pref = gp51;
        mcpx_apu_monitor_select_aci(aci);
        last_known_aci_pref = aci;
        last_known_dsp_pref = g_config.audio.use_dsp;
    }

    if (last_known_jit_pref != (int)g_config.audio.use_dsp_jit) {
        dsp_set_engine(d->gp.dsp, g_config.audio.use_dsp_jit);
        dsp_set_engine(d->ep.dsp, g_config.audio.use_dsp_jit);
        last_known_jit_pref = g_config.audio.use_dsp_jit;
    }
}

static void scatter_gather_walk(MCPXAPUState *d, hwaddr sge_base,
                                unsigned int max_sge, uint32_t addr,
                                size_t len, bool dir,
                                dsp_dma_run_func fn, void *user)
{
    unsigned int page_entry = addr / TARGET_PAGE_SIZE;
    unsigned int offset_in_page = addr % TARGET_PAGE_SIZE;
    unsigned int bytes_to_copy = TARGET_PAGE_SIZE - offset_in_page;

    while (len > 0) {
        assert(page_entry <= max_sge);

        uint32_t prd_address = ldl_le_phys(&address_space_memory,
                                           sge_base + page_entry * 8);
        // uint32_t prd_control = ldl_le_phys(&address_space_memory,
        //                                     sge_base + page_entry * 8 + 4);

        hwaddr paddr = prd_address + offset_in_page;

        if (bytes_to_copy > len) {
            bytes_to_copy = len;
        }

        assert(paddr + bytes_to_copy <= memory_region_size(d->ram));

        /* the page's run of the guest's RAM, in place */
        fn(user, &d->ram_ptr[paddr], bytes_to_copy);
        if (dir) {
            memory_region_set_stream_dirty(d->ram, paddr, bytes_to_copy);
        }

        len -= bytes_to_copy;

        /* After the first iteration, we are page aligned */
        page_entry += 1;
        bytes_to_copy = TARGET_PAGE_SIZE;
        offset_in_page = 0;
    }
}

static void gp_scratch_walk(void *opaque, uint32_t addr, size_t len, bool dir,
                            dsp_dma_run_func fn, void *user)
{
    MCPXAPUState *d = opaque;
    // fprintf(stderr, "GP %s scratch 0x%x bytes (0x%x words) at %x (0x%x words)\n", dir ? "writing to" : "reading from", len, len/4, addr, addr/4);
    scatter_gather_walk(d, apu_reg_r(d, NV_PAPU_GPSADDR), apu_reg_r(d, NV_PAPU_GPSMAXSGE),
                        addr, len, dir, fn, user);
}

static void ep_scratch_walk(void *opaque, uint32_t addr, size_t len, bool dir,
                            dsp_dma_run_func fn, void *user)
{
    MCPXAPUState *d = opaque;
    // fprintf(stderr, "EP %s scratch 0x%x bytes (0x%x words) at %x (0x%x words)\n", dir ? "writing to" : "reading from", len, len/4, addr, addr/4);
    scatter_gather_walk(d, apu_reg_r(d, NV_PAPU_EPSADDR), apu_reg_r(d, NV_PAPU_EPSMAXSGE),
                        addr, len, dir, fn, user);
}

/* FIFO bounds count 256-byte units, while CUR retains every byte. */
#define FIFO_BOUND_MASK 0x00ffff00u

static uint32_t circular_scatter_gather_walk(MCPXAPUState *d, hwaddr sge_base,
                                             unsigned int max_sge,
                                             uint32_t base, uint32_t end,
                                             uint32_t cur, size_t len, bool dir,
                                             dsp_dma_run_func fn, void *user)
{
    if (!len) return cur;
    /* DMA preflight establishes this before any payload/sink publication. */
    assert(base < end && cur < end);
    while (len > 0) {
        unsigned int bytes_to_copy = end - cur;

        if (bytes_to_copy > len) {
            bytes_to_copy = len;
        }

        DPRINTF("circular scatter gather %s in range 0x%x - 0x%x at 0x%x of "
                "length 0x%x / 0x%lx bytes\n",
                dir ? "write" : "read", base, end, cur, bytes_to_copy, len);

        /* A below-BASE cursor first visits the bytes where it stands. */
        assert(bytes_to_copy && (cur + bytes_to_copy) <= end);
        scatter_gather_walk(d, sge_base, max_sge, cur, bytes_to_copy, dir, fn, user);

        len -= bytes_to_copy;

        /* After the first iteration we might have to wrap */
        cur += bytes_to_copy;
        if (cur >= end) {
            assert(cur == end);
            cur = base;
        }
    }

    return cur;
}

static bool fifo_configuration(MCPXAPUState *d, bool ep, unsigned int index,
                               bool dir, uint32_t *base, uint32_t *end,
                               uint32_t *cur, hwaddr *cur_reg)
{
    unsigned count = ep ? (dir ? EP_OUTPUT_FIFO_COUNT : EP_INPUT_FIFO_COUNT) :
                          (dir ? GP_OUTPUT_FIFO_COUNT : GP_INPUT_FIFO_COUNT);
    if (index >= count) return false;
    hwaddr block = ep ? (dir ? NV_PAPU_EPOFBASE0 : NV_PAPU_EPIFBASE0) :
                        (dir ? NV_PAPU_GPOFBASE0 : NV_PAPU_GPIFBASE0);
    block += 0x10 * index;
    *base = GET_MASK(apu_reg_r(d, block), NV_PAPU_GPOFBASE0_VALUE) & FIFO_BOUND_MASK;
    *end = GET_MASK(apu_reg_r(d, block + 4), NV_PAPU_GPOFEND0_VALUE) & FIFO_BOUND_MASK;
    *cur_reg = block + 8;
    *cur = GET_MASK(apu_reg_r(d, *cur_reg), NV_PAPU_GPOFCUR0_VALUE);
    return *base < *end && *cur < *end;
}

static bool gp_fifo_valid(void *opaque, unsigned int index, size_t len, bool dir)
{
    uint32_t base, end, cur;
    hwaddr cur_reg;
    return !len || fifo_configuration(opaque, false, index, dir, &base, &end, &cur, &cur_reg);
}

static bool ep_fifo_valid(void *opaque, unsigned int index, size_t len, bool dir)
{
    uint32_t base, end, cur;
    hwaddr cur_reg;
    return !len || fifo_configuration(opaque, true, index, dir, &base, &end, &cur, &cur_reg);
}

static void gp_fifo_walk(void *opaque, unsigned int index, size_t len, bool dir,
                         dsp_dma_run_func fn, void *user)
{
    MCPXAPUState *d = opaque;
    uint32_t base;
    uint32_t end;
    hwaddr cur_reg;
    uint32_t cur;
    if (!len) return;
    bool valid = fifo_configuration(d, false, index, dir, &base, &end, &cur, &cur_reg);
    assert(valid);

    // fprintf(stderr, "GP %s fifo #%d, base = %x, end = %x, cur = %x, len = %x\n",
    //     dir ? "writing to" : "reading from", index,
    //     base, end, cur, len);

    cur = circular_scatter_gather_walk(d,
        apu_reg_r(d, NV_PAPU_GPFADDR), apu_reg_r(d, NV_PAPU_GPFMAXSGE),
        base, end, cur, len, dir, fn, user);

    APU_REG_SET_MASK(d, cur_reg, NV_PAPU_GPOFCUR0_VALUE, cur);
}

/* An EP output block routed to the analog sink leaves silence in the FIFO. */
static void ep_silence_run(void *user, uint8_t *host, size_t bytes)
{
    memset(host, 0, bytes);
}

static void ep_fifo_walk(void *opaque, unsigned int index, size_t len, bool dir,
                         dsp_dma_run_func fn, void *user)
{
    MCPXAPUState *d = opaque;
    uint32_t base;
    uint32_t end;
    hwaddr cur_reg;
    uint32_t cur;
    if (!len) return;
    bool valid = fifo_configuration(d, true, index, dir, &base, &end, &cur, &cur_reg);
    assert(valid);

    // fprintf(stderr, "EP %s fifo #%d, base = %x, end = %x, cur = %x, len = %x\n",
    //     dir ? "writing to" : "reading from", index,
    //     base, end, cur, len);

    if (dir && index == 0 && len == sizeof(d->dsp_state.ep_spare) &&
        d->monitor.point != MCPX_APU_DEBUG_MON_AC97) {
        /* Each complete block owns its own lend and publication. A service
         * can complete several owed frames; they must never overwrite one
         * shared destination. Queue saturation affects the monitor only. */
        if ((d->monitor.point == MCPX_APU_DEBUG_MON_EP) ||
            (d->monitor.point == MCPX_APU_DEBUG_MON_GP_OR_EP)) {
            int16_t *q = mcpx_apu_monitor_begin_ahead(256);
            fn(user, q ? (uint8_t *)q : (uint8_t *)d->dsp_state.ep_spare, len);
            if (q) {
                mcpx_apu_monitor_end_stream(q, 256);
            } else {
                d->dsp_state.ep_monitor_drops++;
            }
        }
        fn = ep_silence_run;
    }

    cur = circular_scatter_gather_walk(d,
        apu_reg_r(d, NV_PAPU_EPFADDR), apu_reg_r(d, NV_PAPU_EPFMAXSGE),
        base, end, cur, len, dir, fn, user);

    APU_REG_SET_MASK(d, cur_reg, NV_PAPU_GPOFCUR0_VALUE, cur);
}

static void proc_rst_write(DSPState *dsp, uint32_t oldval, uint32_t val)
{
    if (!(val & NV_PAPU_GPRST_GPRST) || !(val & NV_PAPU_GPRST_GPDSPRST)) {
        dsp_reset(dsp);
    } else if (
        (!(oldval & NV_PAPU_GPRST_GPRST) || !(oldval & NV_PAPU_GPRST_GPDSPRST))
        && ((val & NV_PAPU_GPRST_GPRST) && (val & NV_PAPU_GPRST_GPDSPRST))) {
        dsp_bootstrap(dsp);
    }
}

/* The explicit host mixbuffer aperture is readable, but not writable. */
static bool gp_is_mixbuffer(hwaddr addr)
{
    return addr >= NV_PAPU_GPMIXBUF && addr < NV_PAPU_GPMIXBUF + 0x400 * 4;
}

/* Whether a GP/EP offset is in one of the DSP's memories */
static bool gp_is_memory(hwaddr addr)
{
    return addr < NV_PAPU_GPXMEM + 0x1000 * 4 ||
           (addr >= NV_PAPU_GPMIXBUF && addr < NV_PAPU_GPMIXBUF + 0x400 * 4) ||
           (addr >= NV_PAPU_GPYMEM && addr < NV_PAPU_GPYMEM + 0x800 * 4) ||
           (addr >= NV_PAPU_GPPMEM && addr < NV_PAPU_GPPMEM + 0x1000 * 4);
}

static bool ep_is_memory(hwaddr addr)
{
    return addr < NV_PAPU_EPXMEM + 0xC00 * 4 ||
           (addr >= NV_PAPU_EPYMEM && addr < NV_PAPU_EPYMEM + 0x100 * 4) ||
           (addr >= NV_PAPU_EPPMEM && addr < NV_PAPU_EPPMEM + 0x1000 * 4);
}

/* Global Processor - programmable DSP */
static uint64_t gp_read(void *opaque, hwaddr addr, unsigned int size)
{
    MCPXAPUState *d = opaque;

    assert(size == 4);
    assert(addr % 4 == 0);

    uint64_t r = 0;
    switch (addr) {
    case NV_PAPU_GPXMEM ... NV_PAPU_GPXMEM + 0x1000 * 4 - 1: {
        uint32_t xaddr = (addr - NV_PAPU_GPXMEM) / 4;
        r = dsp_read_memory(d->gp.dsp, 'X', xaddr);
        // fprintf(stderr, "read GP NV_PAPU_GPXMEM [%x] -> %x\n", xaddr, r);
        break;
    }
    case NV_PAPU_GPMIXBUF ... NV_PAPU_GPMIXBUF + 0x400 * 4 - 1: {
        uint32_t xaddr = (addr - NV_PAPU_GPMIXBUF) / 4;
        r = dsp_read_memory(d->gp.dsp, 'X', GP_DSP_MIXBUF_BASE + xaddr);
        // fprintf(stderr, "read GP NV_PAPU_GPMIXBUF [%x] -> %x\n", xaddr, r);
        break;
    }
    case NV_PAPU_GPYMEM ... NV_PAPU_GPYMEM + 0x800 * 4 - 1: {
        uint32_t yaddr = (addr - NV_PAPU_GPYMEM) / 4;
        r = dsp_read_memory(d->gp.dsp, 'Y', yaddr);
        // fprintf(stderr, "read GP NV_PAPU_GPYMEM [%x] -> %x\n", yaddr, r);
        break;
    }
    case NV_PAPU_GPPMEM ... NV_PAPU_GPPMEM + 0x1000 * 4 - 1: {
        uint32_t paddr = (addr - NV_PAPU_GPPMEM) / 4;
        r = dsp_read_memory(d->gp.dsp, 'P', paddr);
        // fprintf(stderr, "read GP NV_PAPU_GPPMEM [%x] -> %x\n", paddr, r);
        break;
    }
    default:
        /* the guest's view, the engine's own (gp_write) */
        r = d->gp.regs[addr];
        break;
    }
    DPRINTF("mcpx apu GP: read [0x%" HWADDR_PRIx "] -> 0x%lx\n", addr, r);

    return r;
}

/* A GP write as the DSP takes it, in order with its frames: on its
 * thread, or on the emulator thread with that one idle */
static void gp_apply(MCPXAPUState *d, hwaddr addr, uint32_t val)
{
    switch (addr) {
    case NV_PAPU_GPXMEM ... NV_PAPU_GPXMEM + 0x1000 * 4 - 1: {
        uint32_t xaddr = (addr - NV_PAPU_GPXMEM) / 4;
        dsp_write_memory(d->gp.dsp, 'X', xaddr, val);
        break;
    }
    case NV_PAPU_GPMIXBUF ... NV_PAPU_GPMIXBUF + 0x400 * 4 - 1:
        /* The VP owns this aperture. Also discard already-admitted writes. */
        break;
    case NV_PAPU_GPYMEM ... NV_PAPU_GPYMEM + 0x800 * 4 - 1: {
        uint32_t yaddr = (addr - NV_PAPU_GPYMEM) / 4;
        dsp_write_memory(d->gp.dsp, 'Y', yaddr, val);
        break;
    }
    case NV_PAPU_GPPMEM ... NV_PAPU_GPPMEM + 0x1000 * 4 - 1: {
        uint32_t paddr = (addr - NV_PAPU_GPPMEM) / 4;
        dsp_write_memory(d->gp.dsp, 'P', paddr, val);
        break;
    }
    case NV_PAPU_GPRST:
        proc_rst_write(d->gp.dsp, d->dsp_state.gp_rst, val);
        d->dsp_state.gp_rst = val;
        break;
    default:
        break;
    }
}

static void gp_write(void *opaque, hwaddr addr, uint64_t val, unsigned int size)
{
    assert(size == 4);
    assert(addr % 4 == 0);

    /* A dropped host write has no DSP consumer. */
    if (gp_is_mixbuffer(addr)) {
        return;
    }
    MCPXAPUState *d = opaque;

    DPRINTF("mcpx apu GP: [0x%" HWADDR_PRIx "] = 0x%lx\n", addr, val);

    /* the registers are the guest's view, at once; the memories and the
     * reset go to the DSP in order with its frames (gp_apply) */
    if (!gp_is_memory(addr)) {
        d->gp.regs[addr] = val;
    }
    if (gp_is_memory(addr) || addr == NV_PAPU_GPRST) {
        mcpx_apu_dsp_write(d, MCPX_APU_DSP_WRITE_GP, addr, val);
    }
}

const MemoryRegionOps gp_ops = {
    .read = gp_read,
    .write = gp_write,
};

/* Encode Processor - encoding DSP */
static uint64_t ep_read(void *opaque, hwaddr addr, unsigned int size)
{
    MCPXAPUState *d = opaque;

    assert(size == 4);
    assert(addr % 4 == 0);

    uint64_t r = 0;
    switch (addr) {
    case NV_PAPU_EPXMEM ... NV_PAPU_EPXMEM + 0xC00 * 4 - 1: {
        uint32_t xaddr = (addr - NV_PAPU_EPXMEM) / 4;
        r = dsp_read_memory(d->ep.dsp, 'X', xaddr);
        // fprintf(stderr, "read EP  NV_PAPU_EPXMEM [%x] -> %x\n", xaddr, r);
        break;
    }
    case NV_PAPU_EPYMEM ... NV_PAPU_EPYMEM + 0x100 * 4 - 1: {
        uint32_t yaddr = (addr - NV_PAPU_EPYMEM) / 4;
        r = dsp_read_memory(d->ep.dsp, 'Y', yaddr);
        // fprintf(stderr, "read EP  NV_PAPU_EPYMEM [%x] -> %x\n", yaddr, r);
        break;
    }
    case NV_PAPU_EPPMEM ... NV_PAPU_EPPMEM + 0x1000 * 4 - 1: {
        uint32_t paddr = (addr - NV_PAPU_EPPMEM) / 4;
        r = dsp_read_memory(d->ep.dsp, 'P', paddr);
        // fprintf(stderr, "read EP  NV_PAPU_EPPMEM [%x] -> %x\n", paddr, r);
        break;
    }
    default:
        /* the guest's view, the engine's own (ep_write) */
        r = d->ep.regs[addr];
        break;
    }
    DPRINTF("mcpx apu EP: read [0x%" HWADDR_PRIx "] -> 0x%lx\n", addr, r);

    return r;
}

/* An EP write as the DSP takes it (gp_apply) */
static void ep_apply(MCPXAPUState *d, hwaddr addr, uint32_t val)
{
    switch (addr) {
    case NV_PAPU_EPXMEM ... NV_PAPU_EPXMEM + 0xC00 * 4 - 1: {
        uint32_t xaddr = (addr - NV_PAPU_EPXMEM) / 4;
        dsp_write_memory(d->ep.dsp, 'X', xaddr, val);
        break;
    }
    case NV_PAPU_EPYMEM ... NV_PAPU_EPYMEM + 0x100 * 4 - 1: {
        uint32_t yaddr = (addr - NV_PAPU_EPYMEM) / 4;
        dsp_write_memory(d->ep.dsp, 'Y', yaddr, val);
        break;
    }
    case NV_PAPU_EPPMEM ... NV_PAPU_EPPMEM + 0x1000 * 4 - 1: {
        uint32_t paddr = (addr - NV_PAPU_EPPMEM) / 4;
        dsp_write_memory(d->ep.dsp, 'P', paddr, val);
        break;
    }
    case NV_PAPU_EPRST:
        proc_rst_write(d->ep.dsp, d->dsp_state.ep_rst, val);
        d->dsp_state.ep_rst = val;
        break;
    default:
        break;
    }
}

static void ep_write(void *opaque, hwaddr addr, uint64_t val, unsigned int size)
{
    MCPXAPUState *d = opaque;

    assert(size == 4);
    assert(addr % 4 == 0);

    DPRINTF("mcpx apu EP: [0x%" HWADDR_PRIx "] = 0x%lx\n", addr, val);

    /* as gp_write; the engine's count of the EP's frames starts over at
     * once, the frames posted from here on taking it (mcpx_apu_dsp_post) */
    if (!ep_is_memory(addr)) {
        d->ep.regs[addr] = val;
    }
    if (ep_is_memory(addr) || addr == NV_PAPU_EPRST) {
        mcpx_apu_dsp_write(d, MCPX_APU_DSP_WRITE_EP, addr, val);
    }
    if (addr == NV_PAPU_EPRST) {
        d->ep_frame_div = 0; /* FIXME: Still unsure about frame sync */
    }
}

const MemoryRegionOps ep_ops = {
    .read = ep_read,
    .write = ep_write,
};

/* GP stage: convert the VP mix directly into GP memory and execute GP. */
static void dsp_run_gp(MCPXAPUState *d, int64_t mixbins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME])
{
    /* Hardware swaps the GP bank at every source tick, independently of
     * DSP completion. VP fills the new bank directly without a payload copy. */
    dsp_gp_mixbuf_flip(d->gp.dsp);
    /* Write VP results to the GP DSP MIXBUF, in place */
    uint32_t *mixbuf = dsp_memory_ptr(d->gp.dsp, 'X', GP_DSP_MIXBUF_BASE,
                                      NUM_MIXBINS * NUM_SAMPLES_PER_FRAME);
    if (mixbins) {
        const int64_t *in = &mixbins[0][0];
        for (int i = 0; i < NUM_MIXBINS * NUM_SAMPLES_PER_FRAME; i++) {
            mixbuf[i] = (uint32_t)vp_mix_to_24(in[i]) & 0xffffff;
        }
    }

    uint32_t ep_rst = d->dsp_state.ep_rst, gp_rst = d->dsp_state.gp_rst;
    bool ep_enabled = (ep_rst & NV_PAPU_GPRST_GPRST) &&
                      (ep_rst & NV_PAPU_GPRST_GPDSPRST);

    bool gp_enabled = (gp_rst & NV_PAPU_GPRST_GPRST) &&
                      (gp_rst & NV_PAPU_GPRST_GPDSPRST);
    bool gp_out = (d->monitor.point == MCPX_APU_DEBUG_MON_GP) ||
                  (d->monitor.point == MCPX_APU_DEBUG_MON_GP_SURROUND) ||
                  (d->monitor.point == MCPX_APU_DEBUG_MON_GP_OR_EP && !ep_enabled);

    /* Run GP */
    if (gp_enabled) {
        dsp_start_frame(d->gp.dsp);
        dsp_timer_frame_tick(d->gp.dsp);
        dsp_set_cycle_count(d->gp.dsp, 0);
        dsp_service_frames(d->gp.dsp, d->gp.realtime ?
                           DSP_GP_TIMER_FRAME_CYCLES : 1000);

        if (d->monitor.point == MCPX_APU_DEBUG_MON_GP_SURROUND) {
            const uint32_t *planes = dsp_memory_ptr(d->gp.dsp, 'X', GP_DSP_MIXBUF_BASE,
                                                   6 * NUM_SAMPLES_PER_FRAME);
            mcpx_apu_monitor_gp51(planes);
        } else if (gp_out) {
                /* mixbins 0 and 1, straight into the frontend's queue */
            int16_t *out = mcpx_apu_monitor_begin(NUM_SAMPLES_PER_FRAME);
            if (out) {
                const int32_t gain = mcpx_apu_monitor_gain_q16();
                const uint32_t *l = &mixbuf[0];
                const uint32_t *r = &mixbuf[NUM_SAMPLES_PER_FRAME];
                for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                    out[2 * i] = mcpx_apu_monitor_scale_s16((int16_t)(l[i] >> 8), gain);
                    out[2 * i + 1] = mcpx_apu_monitor_scale_s16((int16_t)(r[i] >> 8), gain);
                }
                mcpx_apu_monitor_end(NUM_SAMPLES_PER_FRAME);
            }
        }
    } else if (gp_out) {
        mcpx_apu_monitor_push_silence();
    }
}

static void dsp_run_ep(MCPXAPUState *d, int frame_div)
{
    const uint32_t running=NV_PAPU_GPRST_GPRST | NV_PAPU_GPRST_GPDSPRST;
    bool ep_enabled=(d->dsp_state.ep_rst & running)==running;
    bool ep_out = (d->monitor.point == MCPX_APU_DEBUG_MON_EP) ||
                  (d->monitor.point == MCPX_APU_DEBUG_MON_GP_OR_EP && ep_enabled);

    /* The FIFO callback publishes each complete output block independently. */
    if (ep_enabled) {
        if (frame_div % 8 == 0) {
            dsp_start_frame(d->ep.dsp);
        }
        dsp_set_cycle_count(d->ep.dsp, 0);
        dsp_service_frames(d->ep.dsp, d->ep.realtime ?
                           DSP_GP_TIMER_FRAME_CYCLES : 1000);
    }

    if (ep_out) {
        /* none of the EP's output queued for this frame (the EP off or
         * started mid-cycle, a state loaded, the queue full): silence,
         * unless an earlier frame queued it ahead */
        mcpx_apu_monitor_push_silence();
    }
}

void mcpx_apu_dsp_write(MCPXAPUState *d, uint32_t kind, hwaddr addr, uint32_t val)
{
    switch (kind) {
    case MCPX_APU_DSP_WRITE_GP: gp_apply(d, addr, val); break;
    case MCPX_APU_DSP_WRITE_EP: ep_apply(d, addr, val); break;
    default: apu_reg_w(d, addr, val); break;
    }
}

void mcpx_apu_dsp_sync_regs(MCPXAPUState *d)
{
    d->dsp_state.gp_rst = d->gp.regs[NV_PAPU_GPRST];
    d->dsp_state.ep_rst = d->ep.regs[NV_PAPU_EPRST];
}

int64_t (*mcpx_apu_dsp_mixbins(MCPXAPUState *d))[NUM_SAMPLES_PER_FRAME]
{
    return d->dsp_state.mixbins;
}

void mcpx_apu_dsp_post(MCPXAPUState *d,
                       int64_t mixbins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME])
{
    dsp_run_gp(d, mixbins);
    dsp_run_ep(d, d->ep_frame_div);
}

void mcpx_apu_dsp_post_silence(MCPXAPUState *d)
{
    (void)d;
    mcpx_apu_monitor_push_silence();
}

bool mcpx_apu_dsp_uses_reg(hwaddr addr)
{
    /* the scatter-gather tables and FIFOs (gp_scratch_walk, ep_scratch_walk,
     * gp_fifo_walk, ep_fifo_walk), and the EP's output FIFO cursors it moves */
    return (addr >= NV_PAPU_GPSADDR && addr <= NV_PAPU_EPFADDR + 3) ||
           (addr >= NV_PAPU_GPSMAXSGE && addr <= NV_PAPU_EPFMAXSGE + 3) ||
           (addr >= NV_PAPU_GPOFBASE0 && addr <= NV_PAPU_GPIFCUR1 + 3) ||
           (addr >= NV_PAPU_EPOFBASE0 && addr <= NV_PAPU_EPIFCUR0 + 3);
}

void mcpx_apu_dsp_init(MCPXAPUState *d)
{
    last_known_dsp_pref = -1;
    last_known_aci_pref = -1;
    last_known_gp51_pref = -1;
    last_known_jit_pref = -1;
    d->gp.dsp = dsp_init(d, gp_scratch_walk, gp_fifo_walk, true);
    d->gp.dsp->dma.fifo_valid = gp_fifo_valid;
    dsp_set_halt_requested(d->gp.dsp, false);
    dsp_set_cycle_count(d->gp.dsp, 0);

    d->ep.dsp = dsp_init(d, ep_scratch_walk, ep_fifo_walk, false);
    d->ep.dsp->dma.fifo_valid = ep_fifo_valid;
    dsp_set_halt_requested(d->ep.dsp, false);
    dsp_set_cycle_count(d->ep.dsp, 0);

    /* Until DSP is more performant, a switch to decide whether or not we should
     * use the full audio pipeline or not.
     */
    mcpx_apu_update_dsp_preference(d);
}

/* The owning engine has stopped before device teardown. */
void mcpx_apu_dsp_finalize(MCPXAPUState *d)
{
    dsp_destroy(d->gp.dsp);
    dsp_destroy(d->ep.dsp);
    d->gp.dsp = NULL;
    d->ep.dsp = NULL;
}
