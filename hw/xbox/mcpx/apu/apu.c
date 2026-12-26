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

#include "apu_int.h"
#include "monitor.h"
#include "libretro/dsp-ownership.h"
#include "hw/xbox/mcpx/aci.h"

MCPXAPUState *g_state; /* for monitor.c */

static void update_irq(MCPXAPUState *d)
{
    if (apu_reg_r(d, NV_PAPU_FECTL) & NV_PAPU_FECTL_FEMETHMODE_TRAPPED) {
        retro_atomic_fetch_or_int(&d->regs[NV_PAPU_ISTS], (int)NV_PAPU_ISTS_FETINTSTS);
    }
    if ((apu_reg_r(d, NV_PAPU_IEN) & NV_PAPU_ISTS_GINTSTS) &&
        ((apu_reg_r(d, NV_PAPU_ISTS) & ~NV_PAPU_ISTS_GINTSTS) &
         apu_reg_r(d, NV_PAPU_IEN))) {
        retro_atomic_fetch_or_int(&d->regs[NV_PAPU_ISTS], (int)NV_PAPU_ISTS_GINTSTS);
        // fprintf(stderr, "mcpx irq raise ien=%08x ists=%08x\n",
        //         apu_reg_r(d, NV_PAPU_IEN), apu_reg_r(d, NV_PAPU_ISTS));
        pci_irq_assert(PCI_DEVICE(d));
    } else {
        retro_atomic_fetch_and_int(&d->regs[NV_PAPU_ISTS], (int)~NV_PAPU_ISTS_GINTSTS);
        // fprintf(stderr, "mcpx irq lower ien=%08x ists=%08x\n",
        //         apu_reg_r(d, NV_PAPU_IEN), apu_reg_r(d, NV_PAPU_ISTS));
        pci_irq_deassert(PCI_DEVICE(d));
    }
}

static uint64_t mcpx_apu_read(void *opaque, hwaddr addr, unsigned int size)
{
    lr_dsp_ownership_quiesce();
    MCPXAPUState *d = opaque;

    uint64_t r = 0;
    switch (addr) {
    case NV_PAPU_XGSCNT:
        r = (uint64_t)d->ep_frame_div * NUM_SAMPLES_PER_FRAME;
        break;
    default:
        if (addr < 0x20000) {
            r = apu_reg_r(d, addr);
        }
        break;
    }

    trace_mcpx_apu_reg_read(addr, size, r);
    return r;
}

static void apu_catch_up(MCPXAPUState *d, int64_t now);

static bool apu_controls_running(uint32_t sectl, uint32_t fectl)
{
    return GET_MASK(sectl, NV_PAPU_SECTL_XCNTMODE) !=
               NV_PAPU_SECTL_XCNTMODE_OFF &&
           !(fectl & (NV_PAPU_FECTL_FEMETHMODE_TRAPPED |
                      NV_PAPU_FECTL_FEMETHMODE_HALTED));
}

bool mcpx_apu_sound_engine_active(PCIDevice *dev)
{
    MCPXAPUState *d = MCPX_APU_DEVICE(dev);
    return apu_controls_running(apu_reg_r(d, NV_PAPU_SECTL),
                                apu_reg_r(d, NV_PAPU_FECTL));
}

static void mcpx_apu_write(void *opaque, hwaddr addr, uint64_t val,
                           unsigned int size)
{
    lr_dsp_ownership_quiesce();
    MCPXAPUState *d = opaque;

    trace_mcpx_apu_reg_write(addr, size, val);

    if (mcpx_apu_dsp_uses_reg(addr)) {
        /* in order with the DSPs' frames, which use it (gp_ep.c) */
        mcpx_apu_dsp_write(d, MCPX_APU_DSP_WRITE_APU, addr, val);
        return;
    }
    switch (addr) {
    case NV_PAPU_ISTS:
        /* the bits of the interrupts to clear are written */
        retro_atomic_fetch_and_int(&d->regs[NV_PAPU_ISTS], (int)~val);
        update_irq(d);
        break;
    case NV_PAPU_FECTL:
    case NV_PAPU_SECTL: {
        uint32_t sectl = apu_reg_r(d, NV_PAPU_SECTL);
        uint32_t fectl = apu_reg_r(d, NV_PAPU_FECTL);
        bool old_running = apu_controls_running(sectl, fectl);
        if (addr == NV_PAPU_SECTL) {
            sectl = val;
        } else {
            fectl = val;
        }
        if (old_running != apu_controls_running(sectl, fectl)) {
            /* Complete old-mode frames before switching cadence. A device
             * write from inside a frame settles only that logical deadline. */
            int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            apu_catch_up(d, now);
            mcpx_aci_service(d->aci, d->tick_running ? d->tick_deadline_ns : now);
        }
        apu_reg_w(d, addr, val);
        mcpx_apu_tick_release(d);
        break;
    }
    case NV_PAPU_FEMEMDATA:
        /* 'magic write'
         * This value is expected to be written to FEMEMADDR on completion of
         * something to do with notifies. Just do it now :/ */
        stl_le_phys(&address_space_memory, apu_reg_r(d, NV_PAPU_FEMEMADDR), val);
        apu_reg_w(d, addr, val);
        break;
    default:
        if (addr < 0x20000) {
            apu_reg_w(d, addr, val);
        }
        break;
    }
}

static const MemoryRegionOps mcpx_apu_mmio_ops = {
    .read = mcpx_apu_read,
    .write = mcpx_apu_write,
};

static void se_frame(MCPXAPUState *d)
{

    /* EP can run while VP fills the CPU-owned mix buffer. GP consumes
     * it inline; EP never borrows this input. */
    int64_t (*mixbins)[NUM_SAMPLES_PER_FRAME] = mcpx_apu_dsp_mixbins(d);

    memset(mixbins, 0, sizeof(int64_t[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME]));
    unsigned mixed_voices = mcpx_apu_vp_frame(d, mixbins);
    mcpx_apu_dsp_post(d, mixed_voices ? mixbins : NULL);

    /* Inline ticks finish DMA here. The private worker instead retains
     * page ownership until completion; conflicting guest accesses wait. */

    d->ep_frame_div++;
}

/*
 * The sound engine's frames, one every 32 samples at 48 kHz, on
 * QEMU_CLOCK_VIRTUAL: they run on the emulator thread as the guest's time
 * passes, so each video frame of guest time gets exactly its samples
 * whatever the host's speed (ui/libretro.c hands them to the frontend). A
 * frame with the engine stopped is silence.
 *
 * A tick that comes due while the guest holds a voice locked (it is in the
 * middle of changing it), or before it has answered the trap of a voice that
 * ended, waits for the guest: it runs as soon as the guest is done, which is
 * microseconds. Run on time it was 32 samples without that voice, or 32
 * samples of silence for all of them: a click. It waits a tick at most, so
 * one is owed at any time and no more, and that one is within the queue's
 * preroll (monitor.h): no video frame comes short of samples. After that it
 * runs as things are.
 */
#define APU_TICK_NS_NUM 2000000 /* 32 samples = 2000000/3 ns */
#define APU_TICK_NS_DEN 3

static void apu_tick_advance(MCPXAPUState *d)
{
    d->tick_rem += APU_TICK_NS_NUM % APU_TICK_NS_DEN;
    d->next_tick_ns += APU_TICK_NS_NUM / APU_TICK_NS_DEN +
                       d->tick_rem / APU_TICK_NS_DEN;
    d->tick_rem %= APU_TICK_NS_DEN;
}

static void apu_step(MCPXAPUState *d, int64_t deadline_ns)
{
    mcpx_apu_update_dsp_preference(d);
    int xcntmode = GET_MASK(apu_reg_r(d, NV_PAPU_SECTL),
                            NV_PAPU_SECTL_XCNTMODE);
    uint32_t fectl = apu_reg_r(d, NV_PAPU_FECTL);

    if (xcntmode == NV_PAPU_SECTL_XCNTMODE_OFF ||
        (fectl & NV_PAPU_FECTL_FEMETHMODE_TRAPPED) ||
        (fectl & NV_PAPU_FECTL_FEMETHMODE_HALTED)) {
        retro_atomic_store_relaxed_int(&d->set_irq, 1);
    }
    if (retro_atomic_load_relaxed_int(&d->set_irq)) {
        update_irq(d);
        retro_atomic_store_relaxed_int(&d->set_irq, 0);
    }

    xcntmode = GET_MASK(apu_reg_r(d, NV_PAPU_SECTL),
                        NV_PAPU_SECTL_XCNTMODE);
    fectl = apu_reg_r(d, NV_PAPU_FECTL);
    if (xcntmode == NV_PAPU_SECTL_XCNTMODE_OFF ||
        (fectl & NV_PAPU_FECTL_FEMETHMODE_TRAPPED) ||
        (fectl & NV_PAPU_FECTL_FEMETHMODE_HALTED)) {
        mcpx_apu_monitor_silence(d);
        return;
    }

    se_frame(d);
    mcpx_aci_service(d->aci, deadline_ns);
    if (retro_atomic_load_relaxed_int(&d->set_irq)) {
        update_irq(d);
        retro_atomic_store_relaxed_int(&d->set_irq, 0);
    }
}

/* Whether the tick that is due is to wait for the guest */
static bool apu_tick_hold(MCPXAPUState *d, int64_t now)
{
    uint32_t sectl = apu_reg_r(d, NV_PAPU_SECTL);

    if (now >= d->next_tick_ns + APU_TICK_NS_NUM / APU_TICK_NS_DEN ||
        GET_MASK(sectl, NV_PAPU_SECTL_XCNTMODE) ==
            NV_PAPU_SECTL_XCNTMODE_OFF) {
        return false;
    }
    return !apu_controls_running(sectl, apu_reg_r(d, NV_PAPU_FECTL)) ||
           (d->vp.voice_locked[0] | d->vp.voice_locked[1] |
            d->vp.voice_locked[2] | d->vp.voice_locked[3]);
}

static void apu_catch_up(MCPXAPUState *d, int64_t now)
{
    if (d->tick_running) {
        return;
    }
    d->tick_running = true;
    d->tick_held = false;
    while (d->next_tick_ns <= now) {
        if (apu_tick_hold(d, now)) {
            d->tick_held = true;
            break;
        }
        /* Timer expiry rounds down the 1/3 ns source grid. Round source
         * accounting up so an exact 48 kHz frame earns all 32 samples. */
        d->tick_deadline_ns = d->next_tick_ns + (d->tick_rem != 0);
        apu_tick_advance(d);
        apu_step(d, d->tick_deadline_ns);
    }
    d->tick_running = false;
    timer_mod_ns(d->tick_timer, d->tick_held ?
                 d->next_tick_ns + APU_TICK_NS_NUM / APU_TICK_NS_DEN :
                 d->next_tick_ns);
}

/* The guest is done with what a tick may have waited for */
void mcpx_apu_tick_release(MCPXAPUState *d)
{
    if (d->tick_held) {
        lr_dsp_ownership_quiesce();
        apu_catch_up(d, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
}

static void apu_tick_cb(void *opaque)
{
    apu_catch_up(opaque, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
}

bool lr_dsp_is_tick_callback(void (*cb)(void *)) {return cb==apu_tick_cb;}

/* The engine's frames start again from now: at start, and after a state
 * was loaded (the clock is the state's) */
static void apu_tick_rearm(MCPXAPUState *d)
{
    d->next_tick_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    d->tick_rem = 0;
    apu_tick_advance(d);
    timer_mod_ns(d->tick_timer, d->next_tick_ns);
}

static void mcpx_apu_reset_locked(MCPXAPUState *d)
{
    lr_dsp_ownership_fence(LR_DSP_FENCE_STATE);
    /* The processors' registers go too (GPRST/EPRST hold them in reset
     * until the guest brings them up again) and the cores are reset. With the
     * processors left running their old program against zeroed global
     * registers, the next frame's FIFO walk divided by a FIFO of no size
     * and walked past a table of no entries. */
    memset(d->regs, 0, sizeof(d->regs));
    memset(d->gp.regs, 0, sizeof(d->gp.regs));
    memset(d->ep.regs, 0, sizeof(d->ep.regs));
    mcpx_apu_dsp_sync_regs(d);

    mcpx_apu_vp_reset(d);

    dsp_reset(d->gp.dsp);
    dsp_reset(d->ep.dsp);
    dsp_invalidate_opcache(d->gp.dsp);
    dsp_invalidate_opcache(d->ep.dsp);
    retro_atomic_store_relaxed_int(&d->set_irq, 0);
}

static void mcpx_apu_reset_hold(Object *obj, ResetType type)
{
    MCPXAPUState *d = MCPX_APU_DEVICE(obj);

    mcpx_apu_reset_locked(d);
}

/* The DSPs' state goes to and comes from the VM's when it stops and starts,
 * as for a savestate; the engine's frames stop with QEMU_CLOCK_VIRTUAL */
static void mcpx_apu_vm_state_change(void *opaque, bool running, RunState state)
{
    lr_dsp_ownership_fence(LR_DSP_FENCE_STATE);
    MCPXAPUState *d = opaque;

    if (!running) {
        if (d->gp.dsp) {
            dsp_sync_to_vm(d->gp.dsp);
        }
        if (d->ep.dsp) {
            dsp_sync_to_vm(d->ep.dsp);
        }
    } else {
        lr_dsp_ownership_resume();
        if (d->gp.dsp) {
            dsp_sync_from_vm(d->gp.dsp);
        }
        if (d->ep.dsp) {
            dsp_sync_from_vm(d->ep.dsp);
        }
    }
}

static int mcpx_apu_pre_load(void *opaque)
{
    MCPXAPUState *d = opaque;
    mcpx_apu_reset_locked(d);
    d->saved_output.loaded = false;
    d->saved_output.tail_loaded = false;
    d->saved_output.aci = false;
    d->saved_output.analog = false;
    d->saved_output.gp51 = false;
    d->saved_output.surround_loaded = false;
    d->saved_output.channels = 2;
    return 0;
}

static int mcpx_apu_post_load(void *opaque, int version_id)
{
    MCPXAPUState *d = opaque;

    mcpx_apu_dsp_sync_regs(d);
    if (d->saved_output.loaded) {
        /* the engine's next frame where it was, the queue as it was */
        timer_mod_ns(d->tick_timer, d->next_tick_ns);
        if (d->saved_output.aci == (mcpx_apu_monitor_aci_active() == MCPX_AUDIO_AC97_PCM) &&
            d->saved_output.analog == (mcpx_apu_monitor_aci_active() == MCPX_AUDIO_AC97_ANALOG) &&
            d->saved_output.gp51 == libretro_audio_gp51_requested() &&
            d->saved_output.channels == libretro_audio_channels()) {
            mcpx_apu_monitor_restore(d->saved_output.samples,
                                     d->saved_output.frames,
                                     d->saved_output.ahead);
        } else {
            /* A saved source cannot override the user's current monitor. */
            libretro_audio_discard();
        }
    } else {
        /* a state from before the subsection: the engine's frames start
         * again from now, the queue from its preroll */
        apu_tick_rearm(d);
        libretro_audio_discard();
    }
    return 0;
}

static int mcpx_apu_output_pre_save(void *opaque)
{
    lr_dsp_ownership_fence(LR_DSP_FENCE_STATE);
    MCPXAPUState *d = opaque;

    d->saved_output.aci = mcpx_apu_monitor_aci_active() == MCPX_AUDIO_AC97_PCM;
    d->saved_output.analog = mcpx_apu_monitor_aci_active() == MCPX_AUDIO_AC97_ANALOG;
    d->saved_output.gp51 = libretro_audio_gp51_requested();
    d->saved_output.channels = libretro_audio_channels();
    d->saved_output.frames = mcpx_apu_monitor_save(
        d->saved_output.samples, MCPX_APU_MONITOR_STATE_FRAMES,
        &d->saved_output.ahead);
    return 0;
}

/* Fixed-point values in place of the float bit patterns a version 1 state
 * left in the same words: the VP worked in floats then (sample.h) */
static void vp_fixed_from_float_bits(int32_t *p, size_t n, int frac_bits)
{
    for (size_t i = 0; i < n; i++) {
        p[i] = vp_float_bits_to_fixed((uint32_t)p[i], frac_bits);
    }
}

static void vp_svf_from_float_bits(sv_filter *f)
{
    vp_fixed_from_float_bits(&f->f, 1, 16);
    vp_fixed_from_float_bits(&f->q, 1, 15);
    vp_fixed_from_float_bits(&f->h, 5, 23);
}

/* A double's bit pattern (a version 1 or 2 state's voice pitch) times
 * 512, rounded half away from zero; NaN and infinities give 0. Integer
 * arithmetic only. */
static int64_t vp_pitch_from_double_bits(uint64_t bits)
{
    int exp = (bits >> 52) & 0x7ff;
    uint64_t mant = bits & ((UINT64_C(1) << 52) - 1);
    uint64_t mag;
    int shift;

    if (exp == 0x7ff || exp == 0) {
        return 0;
    }
    mant |= UINT64_C(1) << 52;
    shift = exp - 1075 + 9; /* value * 2^9 = mant * 2^(exp - 1075 + 9) */
    if (shift >= 10) {
        return 0; /* beyond any pitch the registers make */
    }
    if (shift >= 0) {
        mag = mant << shift;
    } else if (shift < -60) {
        mag = 0;
    } else {
        mag = (mant + (UINT64_C(1) << (-shift - 1))) >> -shift;
    }
    return (bits >> 63) ? -(int64_t)mag : (int64_t)mag;
}

static void vp_state_from_float_bits(MCPXAPUState *d)
{
    for (int v = 0; v < MCPX_HW_MAX_VOICES; v++) {
        MCPXAPUVoiceFilter *f = &d->vp.filters[v];

        vp_fixed_from_float_bits(&f->resample_buf[0][0],
                                 NUM_SAMPLES_PER_FRAME * 2, 23);
        vp_fixed_from_float_bits(&f->resample_hist[0][0], 8 * 2, 23);
        for (int ch = 0; ch < 2; ch++) {
            vp_svf_from_float_bits(&f->svf[ch]);
            vp_svf_from_float_bits(&f->peq[ch]);
        }
        vp_fixed_from_float_bits(f->i3dl2, 2, 23);
        vp_fixed_from_float_bits(f->hrtf.buf, HRTF_BUFLEN, 23);
        vp_fixed_from_float_bits(&f->hrtf.hrir_coeff_cur[0][0],
                                 2 * HRTF_NUM_TAPS, 11);
        vp_fixed_from_float_bits(&f->hrtf.itd_cur, 1, 9);
    }
    for (int e = 0; e < HRTF_ENTRY_COUNT; e++) {
        vp_fixed_from_float_bits(&d->vp.hrtf.entries[e].hrir[0][0],
                                 2 * HRTF_NUM_TAPS, 11);
        vp_fixed_from_float_bits(&d->vp.hrtf.entries[e].itd, 1, 9);
    }
}

static int mcpx_apu_output_post_load(void *opaque, int version_id)
{
    MCPXAPUState *d = opaque;

    if ((d->saved_output.channels != 2 && d->saved_output.channels != 6) ||
        (d->saved_output.channels == 6 &&
         (!d->saved_output.gp51 || !d->saved_output.surround_loaded)) ||
        (d->saved_output.gp51 && (d->saved_output.aci || d->saved_output.analog)) ||
        d->saved_output.frames > MCPX_APU_MONITOR_STATE_FRAMES ||
        (!d->saved_output.tail_loaded && d->saved_output.frames > MCPX_APU_MONITOR_LEGACY_STATE_FRAMES)) {
        return -EINVAL;
    }
    if (version_id < 2) {
        vp_state_from_float_bits(d);
    }
    if (version_id < 3) {
        /* the voices' last pitch was a double then */
        for (int v = 0; v < MCPX_HW_MAX_VOICES; v++) {
            int64_t *p = &d->vp.filters[v].pitch;
            *p = vp_pitch_from_double_bits((uint64_t)*p);
        }
    }
    /* Preserve queued PCM exactly, including legacy states' longer lead.
     * DSP work retires before the frame pull; no delay padding is needed. */
    d->saved_output.loaded = true;
    return 0;
}

/* The voices' filter and resampler state (vp.h), host integers as they
 * are: every host the core runs on is little-endian. An SVF's output
 * pointer is set by setup_svf before each run and is not saved. Version 1
 * of the output subsection held floats in the same words, versions 1 and 2
 * the pitch as a double: post_load turns them into the integers. Up to
 * version 3 the queue it carries used a three-engine-frame preroll;
 * later version-4 builds used ten. Queued samples restore unchanged. */
QEMU_BUILD_BUG_ON(offsetof(sv_filter, n) - offsetof(sv_filter, f) !=
                  6 * sizeof(int32_t));

static const VMStateDescription vmstate_vp_svf = {
    .name = "mcpx-apu-svf",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_BUFFER_UNSAFE(f, sv_filter, 1, 7 * sizeof(int32_t)),
        VMSTATE_END_OF_LIST()
    },
};

static const VMStateDescription vmstate_vp_hrtf_filter = {
    .name = "mcpx-apu-hrtf-filter",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_INT32(buf_pos, HrtfFilter),
        VMSTATE_BUFFER_UNSAFE(buf, HrtfFilter, 1, sizeof(int32_t) * HRTF_BUFLEN),
        VMSTATE_BUFFER_UNSAFE(hrir_coeff_cur, HrtfFilter, 1,
                              sizeof(int32_t) * 2 * HRTF_NUM_TAPS),
        VMSTATE_BUFFER_UNSAFE(itd_cur, HrtfFilter, 1, sizeof(int32_t)),
        VMSTATE_BOOL(params_set, HrtfFilter),
        VMSTATE_END_OF_LIST()
    },
};

static const VMStateDescription vmstate_vp_voice_filter = {
    .name = "mcpx-apu-voice-filter",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT16(voice, MCPXAPUVoiceFilter),
        VMSTATE_BUFFER_UNSAFE(resample_buf, MCPXAPUVoiceFilter, 1,
                              sizeof(int32_t) * NUM_SAMPLES_PER_FRAME * 2),
        VMSTATE_INT32(resample_len, MCPXAPUVoiceFilter),
        VMSTATE_INT32(resample_pos, MCPXAPUVoiceFilter),
        VMSTATE_INT32(resample_valid, MCPXAPUVoiceFilter),
        VMSTATE_UINT32(resample_zeros, MCPXAPUVoiceFilter),
        VMSTATE_BOOL(source_ended, MCPXAPUVoiceFilter),
        VMSTATE_BUFFER_UNSAFE(resample_hist, MCPXAPUVoiceFilter, 1,
                              sizeof(int32_t) * 8 * 2),
        VMSTATE_UINT32(resample_head, MCPXAPUVoiceFilter),
        VMSTATE_UINT32(resample_phase, MCPXAPUVoiceFilter),
        VMSTATE_STRUCT_ARRAY(svf, MCPXAPUVoiceFilter, 2, 1, vmstate_vp_svf,
                             sv_filter),
        VMSTATE_STRUCT_ARRAY(peq, MCPXAPUVoiceFilter, 2, 1, vmstate_vp_svf,
                             sv_filter),
        VMSTATE_BUFFER_UNSAFE(i3dl2, MCPXAPUVoiceFilter, 1, sizeof(int32_t) * 2),
        VMSTATE_UINT16_ARRAY(route_gain, MCPXAPUVoiceFilter, 8),
        VMSTATE_BOOL(gains, MCPXAPUVoiceFilter),
        VMSTATE_UINT32(pitch_step, MCPXAPUVoiceFilter),
        VMSTATE_BUFFER_UNSAFE(pitch, MCPXAPUVoiceFilter, 1, sizeof(int64_t)),
        VMSTATE_BOOL(pitched, MCPXAPUVoiceFilter),
        VMSTATE_BOOL(dls2_set, MCPXAPUVoiceFilter),
        VMSTATE_BOOL(peq_set, MCPXAPUVoiceFilter),
        VMSTATE_UINT16_ARRAY(lfo_phase, MCPXAPUVoiceFilter, 2),
        VMSTATE_UINT16_ARRAY(lfo_wait, MCPXAPUVoiceFilter, 2),
        VMSTATE_BOOL(lfo_armed, MCPXAPUVoiceFilter),
        VMSTATE_STRUCT(hrtf, MCPXAPUVoiceFilter, 1, vmstate_vp_hrtf_filter,
                       HrtfFilter),
        VMSTATE_END_OF_LIST()
    },
};

static bool mcpx_apu_output_needed(void *opaque)
{
    return true;
}

static bool mcpx_apu_output_tail_needed(void *opaque)
{
    MCPXAPUState *d = opaque;
    return d->saved_output.frames > MCPX_APU_MONITOR_LEGACY_STATE_FRAMES ||
           d->saved_output.channels == 6;
}

static int mcpx_apu_output_tail_post_load(void *opaque, int version_id)
{
    ((MCPXAPUState *)opaque)->saved_output.tail_loaded = true;
    return 0;
}

static const VMStateDescription vmstate_mcpx_apu_output_tail = {
    .name = "mcpx-apu/output/queue-tail",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = mcpx_apu_output_tail_needed,
    .post_load = mcpx_apu_output_tail_post_load,
    .fields = (const VMStateField[]) {
        {
            .name = "saved_output.samples.tail",
            .num = (MCPX_APU_MONITOR_STATE_FRAMES - MCPX_APU_MONITOR_LEGACY_STATE_FRAMES) * 2,
            .size = sizeof(int16_t),
            .info = &vmstate_info_int16,
            .flags = VMS_ARRAY,
            .offset = offsetof(MCPXAPUState, saved_output.samples) +
                      MCPX_APU_MONITOR_LEGACY_STATE_FRAMES * 2 * sizeof(int16_t),
        },
        VMSTATE_END_OF_LIST()
    },
};

static bool mcpx_apu_output_aci_needed(void *opaque)
{
    return ((MCPXAPUState *)opaque)->saved_output.aci;
}

static const VMStateDescription vmstate_mcpx_apu_output_aci = {
    .name = "mcpx-apu/output/aci",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = mcpx_apu_output_aci_needed,
    .fields = (VMStateField[]) {
        VMSTATE_BOOL(saved_output.aci, MCPXAPUState),
        VMSTATE_END_OF_LIST()
    }
};

static bool mcpx_apu_output_analog_needed(void *opaque)
{
    return ((MCPXAPUState *)opaque)->saved_output.analog;
}

static const VMStateDescription vmstate_mcpx_apu_output_analog = {
    .name = "mcpx-apu/output/analog",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = mcpx_apu_output_analog_needed,
    .fields = (VMStateField[]) {
        VMSTATE_BOOL(saved_output.analog, MCPXAPUState),
        VMSTATE_END_OF_LIST()
    }
};

static bool mcpx_apu_output_gp51_needed(void *opaque)
{
    return ((MCPXAPUState *)opaque)->saved_output.gp51;
}

static bool mcpx_apu_output_surround_needed(void *opaque)
{
    return ((MCPXAPUState *)opaque)->saved_output.channels == 6;
}

static int mcpx_apu_output_surround_post_load(void *opaque, int version)
{
    ((MCPXAPUState *)opaque)->saved_output.surround_loaded = true;
    return 0;
}

static const VMStateDescription vmstate_mcpx_apu_output_surround = {
    .name = "mcpx-apu/output/gp51/samples",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = mcpx_apu_output_surround_needed,
    .post_load = mcpx_apu_output_surround_post_load,
    .fields = (VMStateField[]) {
        {
            .name = "saved_output.samples.surround",
            .num = MCPX_APU_MONITOR_STATE_FRAMES * 4,
            .size = sizeof(int16_t),
            .info = &vmstate_info_int16,
            .flags = VMS_ARRAY,
            .offset = offsetof(MCPXAPUState, saved_output.samples) +
                      MCPX_APU_MONITOR_STATE_FRAMES * 2 * sizeof(int16_t),
        },
        VMSTATE_END_OF_LIST()
    }
};

static const VMStateDescription vmstate_mcpx_apu_output_gp51 = {
    .name = "mcpx-apu/output/gp51",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = mcpx_apu_output_gp51_needed,
    .fields = (VMStateField[]) {
        VMSTATE_BOOL(saved_output.gp51, MCPXAPUState),
        VMSTATE_UINT8(saved_output.channels, MCPXAPUState),
        VMSTATE_END_OF_LIST()
    },
    .subsections = (const VMStateDescription * const[]) {
        &vmstate_mcpx_apu_output_surround,
        NULL
    }
};

static const VMStateDescription vmstate_mcpx_apu_output = {
    .name = "mcpx-apu/output",
    .version_id = 4,
    .minimum_version_id = 1,
    .needed = mcpx_apu_output_needed,
    .pre_save = mcpx_apu_output_pre_save,
    .post_load = mcpx_apu_output_post_load,
    .fields = (const VMStateField[]) {
        VMSTATE_INT64(next_tick_ns, MCPXAPUState),
        VMSTATE_INT32(tick_rem, MCPXAPUState),
        VMSTATE_INT32(ep_frame_div, MCPXAPUState),
        VMSTATE_UINT32(saved_output.ahead, MCPXAPUState),
        VMSTATE_UINT32(saved_output.frames, MCPXAPUState),
        {
            .name = "saved_output.samples",
            .num = MCPX_APU_MONITOR_LEGACY_STATE_FRAMES * 2,
            .size = sizeof(int16_t),
            .info = &vmstate_info_int16,
            .flags = VMS_ARRAY,
            .offset = offsetof(MCPXAPUState, saved_output.samples),
        },
        VMSTATE_STRUCT_ARRAY(vp.filters, MCPXAPUState, MCPX_HW_MAX_VOICES, 1,
                             vmstate_vp_voice_filter, MCPXAPUVoiceFilter),
        VMSTATE_INT32(vp.hrtf.current_entry, MCPXAPUState),
        VMSTATE_BUFFER_UNSAFE(vp.hrtf.entries, MCPXAPUState, 1,
                              sizeof(((MCPXAPUVPState *)0)->hrtf.entries)),
        VMSTATE_END_OF_LIST()
    },
    .subsections = (const VMStateDescription *const[]) {
        &vmstate_mcpx_apu_output_tail,
        &vmstate_mcpx_apu_output_aci,
        &vmstate_mcpx_apu_output_analog,
        &vmstate_mcpx_apu_output_gp51,
        NULL,
    },
};

static void mcpx_apu_realize(PCIDevice *dev, Error **errp)
{
    MCPXAPUState *d = MCPX_APU_DEVICE(dev);

    dev->config[PCI_INTERRUPT_PIN] = 0x01;

    memory_region_init_io(&d->mmio, OBJECT(dev), &mcpx_apu_mmio_ops, d,
                          "mcpx-apu-mmio", 0x80000);

    memory_region_init_io(&d->vp.mmio, OBJECT(dev), &vp_ops, d,
                          "mcpx-apu-vp", 0x10000);
    memory_region_add_subregion(&d->mmio, 0x20000, &d->vp.mmio);

    memory_region_init_io(&d->gp.mmio, OBJECT(dev), &gp_ops, d,
                          "mcpx-apu-gp", 0x10000);
    memory_region_add_subregion(&d->mmio, 0x30000, &d->gp.mmio);

    memory_region_init_io(&d->ep.mmio, OBJECT(dev), &ep_ops, d,
                          "mcpx-apu-ep", 0x10000);
    memory_region_add_subregion(&d->mmio, 0x50000, &d->ep.mmio);

    pci_register_bar(dev, 0, PCI_BASE_ADDRESS_SPACE_MEMORY, &d->mmio);

    retro_atomic_store_relaxed_int(&d->set_irq, 0);

    mcpx_apu_vp_init(d);
    mcpx_apu_dsp_init(d);

    Error *local_err = NULL;
    mcpx_apu_monitor_init(d, &local_err);
    if (local_err) {
        warn_reportf_err(local_err, "mcpx_apu_monitor_init failed: ");
    }

    qemu_add_vm_change_state_handler(mcpx_apu_vm_state_change, d);
    d->tick_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, apu_tick_cb, d);
    apu_tick_rearm(d);
}

static void mcpx_apu_exitfn(PCIDevice *dev)
{
    mcpx_apu_connect_aci(dev, NULL);
    MCPXAPUState *d = MCPX_APU_DEVICE(dev);

    timer_free(d->tick_timer);
    d->tick_timer = NULL;
    mcpx_apu_dsp_finalize(d);
    mcpx_apu_vp_finalize(d);
    mcpx_apu_monitor_finalize(d);
}

static bool vp_dsp_dma_read_count_needed(void *opaque)
{
    DSPDMAState *s = opaque;
    return s->dma_read_count != 0;
}

static const VMStateDescription vmstate_vp_dsp_dma_read_count = {
    .name = "mcpx-apu/dsp-state/dma/dma_read_count",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = vp_dsp_dma_read_count_needed,
    .fields = (VMStateField[]) {
        VMSTATE_UINT32(dma_read_count, DSPDMAState),
        VMSTATE_END_OF_LIST()
    }
};

static int vp_dsp_dma_pre_load(void *opaque)
{
    DSPDMAState *s = opaque;
    /* Older streams have no held-completion subsection. */
    s->eol_held = false;
    return 0;
}

static bool vp_dsp_dma_eol_held_needed(void *opaque)
{
    DSPDMAState *s = opaque;
    return s->eol_held;
}

static const VMStateDescription vmstate_vp_dsp_dma_eol_held = {
    .name = "mcpx-apu/dsp-state/dma/eol_held",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = vp_dsp_dma_eol_held_needed,
    .fields = (VMStateField[]) {
        VMSTATE_BOOL(eol_held, DSPDMAState),
        VMSTATE_END_OF_LIST()
    }
};

const VMStateDescription vmstate_vp_dsp_dma_state = {
    .name = "mcpx-apu/dsp-state/dma",
    .version_id = 1,
    .minimum_version_id = 1,
    .pre_load = vp_dsp_dma_pre_load,
    .fields      = (VMStateField[]) {
        VMSTATE_UINT32(configuration, DSPDMAState),
        VMSTATE_UINT32(control, DSPDMAState),
        VMSTATE_UINT32(start_block, DSPDMAState),
        VMSTATE_UINT32(next_block, DSPDMAState),
        VMSTATE_BOOL(error, DSPDMAState),
        VMSTATE_BOOL(eol, DSPDMAState),
        VMSTATE_END_OF_LIST()
    },
    .subsections = (const VMStateDescription * const []) {
        &vmstate_vp_dsp_dma_read_count,
        &vmstate_vp_dsp_dma_eol_held,
        NULL
    }
};

const VMStateDescription vmstate_vp_dsp_core_state = {
    .name = "mcpx-apu/dsp-state/core",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields      = (VMStateField[]) {
        VMSTATE_UINT16(instr_cycle, DspCoreState),
        VMSTATE_UINT32(pc, DspCoreState),
        VMSTATE_UINT32_ARRAY(registers, DspCoreState, DSP_REG_MAX),
        VMSTATE_UINT32_2DARRAY(stack, DspCoreState, 2, 16),
        VMSTATE_UINT32_ARRAY(xram, DspCoreState, DSP_XRAM_SIZE),
        VMSTATE_UINT32_ARRAY(yram, DspCoreState, DSP_YRAM_SIZE),
        VMSTATE_UINT32_ARRAY(pram, DspCoreState, DSP_PRAM_SIZE),
        VMSTATE_UINT32_ARRAY(mixbuffer, DspCoreState, DSP_MIXBUFFER_SIZE),
        VMSTATE_UINT32_ARRAY(periph, DspCoreState, DSP_PERIPH_SIZE),
        VMSTATE_UINT32(loop_rep, DspCoreState),
        VMSTATE_UINT32(pc_on_rep, DspCoreState),
        VMSTATE_UINT16(interrupt_state, DspCoreState),
        VMSTATE_UINT16(interrupt_instr_fetch, DspCoreState),
        VMSTATE_UINT16(interrupt_save_pc, DspCoreState),
        VMSTATE_UINT16(interrupt_counter, DspCoreState),
        VMSTATE_UINT16(interrupt_ipl_to_raise, DspCoreState),
        VMSTATE_UINT16(interrupt_pipeline_count, DspCoreState),
        VMSTATE_INT16_ARRAY(interrupt_ipl, DspCoreState, 12),
        VMSTATE_UINT16_ARRAY(interrupt_is_pending, DspCoreState, 12),
        VMSTATE_UNUSED(4),   /* was num_inst */
        VMSTATE_UINT32(cur_inst_len, DspCoreState),
        VMSTATE_UINT32(cur_inst, DspCoreState),
        VMSTATE_UNUSED(273), /* was: unused(1) + disasm_memory_ptr(4) +
                              * exception_debugging(1) + disasm_prev_inst_pc(4) +
                              * disasm_is_looping(1) + disasm_cur_inst(4) +
                              * disasm_cur_inst_len(2) +
                              * disasm_registers_save(256) */
        VMSTATE_END_OF_LIST()
    }
};

/* Base v1 predates these execution fields. Default an old stream as a
 * fresh DSP destination would, rather than inheriting the live program's
 * halt/cycle phase. Device identity comes from the immutable DSP instance. */
static int vp_dsp_execution_pre_load(void *opaque)
{
    DSPState *dsp = opaque;
    dsp->core.cycle_count = 0;
    dsp->core.halt_requested = false;
    dsp->core.power_state = DSP_POWER_RUNNING;
    dsp->core.is_gp = dsp->is_gp;
    dsp->timer_ctl = dsp->timer_period = dsp->timer_cycle_origin = 0;
    dsp->timer_frame_cycles = dsp->timer_cycles_origin = dsp->timer_restart = 0;
    dsp->timer_written = false;
    dsp->frame_starts_pending = 0;
    dsp->frame_start_ready = true;
    dsp->frame_latch_present = false;
    return 0;
}

static bool vp_dsp_execution_needed(void *opaque)
{
    DSPState *dsp = opaque;
    return dsp->core.cycle_count || dsp->core.halt_requested;
}

static const VMStateDescription vmstate_vp_dsp_execution = {
    .name = "mcpx-apu/dsp-state/execution",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = vp_dsp_execution_needed,
    .fields = (VMStateField[]) {
        VMSTATE_UINT32(core.cycle_count, DSPState),
        VMSTATE_BOOL(core.halt_requested, DSPState),
        VMSTATE_END_OF_LIST()
    }
};

/* New streams preserve architectural parking; legacy streams default RUN in
 * the base pre-load hook. C4 host completion remains a separate saved field. */
static bool vp_dsp_power_needed(void *opaque)
{
    return ((DSPState *)opaque)->core.power_state != DSP_POWER_RUNNING;
}

static int vp_dsp_power_post_load(void *opaque, int version_id)
{
    return ((DSPState *)opaque)->core.power_state <= DSP_POWER_STOP ? 0 : -EINVAL;
}

static const VMStateDescription vmstate_vp_dsp_power = {
    .name = "mcpx-apu/dsp-state/power",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = vp_dsp_power_needed,
    .post_load = vp_dsp_power_post_load,
    .fields = (VMStateField[]) {
        VMSTATE_UINT8(core.power_state, DSPState),
        VMSTATE_END_OF_LIST()
    }
};

static bool vp_dsp_timer_needed(void *opaque)
{
    return ((DSPState *)opaque)->timer_written;
}

static const VMStateDescription vmstate_vp_dsp_timer = {
    .name = "mcpx-apu/dsp-state/gp-timer",
    .version_id = 1,
    .minimum_version_id = 1,
    .needed = vp_dsp_timer_needed,
    .fields = (VMStateField[]) {
        VMSTATE_UINT32(timer_ctl, DSPState),
        VMSTATE_UINT32(timer_period, DSPState),
        VMSTATE_UINT32(timer_cycle_origin, DSPState),
        VMSTATE_UINT64(timer_frame_cycles, DSPState),
        VMSTATE_UINT64(timer_cycles_origin, DSPState),
        VMSTATE_UINT64(timer_restart, DSPState),
        VMSTATE_BOOL(timer_written, DSPState),
        VMSTATE_END_OF_LIST()
    }
};

static int vp_dsp_frame_post_load(void *opaque, int version_id)
{
    DSPState *dsp = opaque;
    if (!dsp->frame_latch_present) {
        /* A legacy level latch records at most this one owed start. It
         * cannot describe historical missed ticks; do not invent them. */
        dsp->frame_starts_pending = !!(dsp->interrupts & 2);
    }
    dsp->frame_latch_present = true;
    return 0;
}

static int vp_dsp_frame_subsection_post_load(void *opaque, int version_id)
{
    ((DSPState *)opaque)->frame_latch_present = true;
    return 0;
}

/* Omit only when the legacy level latch reconstructs the exact phase. */
static bool vp_dsp_frame_needed(void *opaque)
{
    DSPState *dsp = opaque;
    return !dsp->frame_start_ready ||
           dsp->frame_starts_pending != !!(dsp->interrupts & 2);
}

static const VMStateDescription vmstate_vp_dsp_frames = {
    .name = "mcpx-apu/dsp-state/frame-start",
    .needed = vp_dsp_frame_needed,
    .post_load = vp_dsp_frame_subsection_post_load,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (VMStateField[]) {
        VMSTATE_UINT64(frame_starts_pending, DSPState),
        VMSTATE_BOOL(frame_start_ready, DSPState),
        VMSTATE_END_OF_LIST()
    }
};

const VMStateDescription vmstate_vp_dsp_state = {
    .name = "mcpx-apu/dsp-state",
    .pre_load = vp_dsp_execution_pre_load,
    .post_load = vp_dsp_frame_post_load,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (VMStateField[]) {
        VMSTATE_STRUCT(core, DSPState, 1, vmstate_vp_dsp_core_state, DspCoreState),
        VMSTATE_STRUCT(dma, DSPState, 1, vmstate_vp_dsp_dma_state, DSPDMAState),
        VMSTATE_INT32(save_cycles, DSPState),
        VMSTATE_UINT32(interrupts, DSPState),
        VMSTATE_END_OF_LIST()
    },
    .subsections = (const VMStateDescription * const []) {
        &vmstate_vp_dsp_execution,
        &vmstate_vp_dsp_power,
        &vmstate_vp_dsp_timer,
        &vmstate_vp_dsp_frames,
        NULL
    }
};


const VMStateDescription vmstate_vp_ssl_data = {
    .name = "mcpx_apu_voice_data",
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (VMStateField[]) {
        VMSTATE_UINT32_ARRAY(base, MCPXAPUVPSSLData, MCPX_HW_SSLS_PER_VOICE),
        VMSTATE_UINT8_ARRAY(count, MCPXAPUVPSSLData, MCPX_HW_SSLS_PER_VOICE),
        VMSTATE_INT32(ssl_index, MCPXAPUVPSSLData),
        VMSTATE_INT32(ssl_seg, MCPXAPUVPSSLData),
        VMSTATE_END_OF_LIST()
    }
};

static const VMStateDescription vmstate_mcpx_apu = {
    .name = "mcpx-apu",
    .version_id = 1,
    .minimum_version_id = 1,
    .pre_load = mcpx_apu_pre_load,
    .post_load = mcpx_apu_post_load,
    .fields = (VMStateField[]) {
        VMSTATE_PCI_DEVICE(parent_obj, MCPXAPUState),
        VMSTATE_STRUCT_POINTER(gp.dsp, MCPXAPUState, vmstate_vp_dsp_state,
                               DSPState),
        VMSTATE_UINT32_ARRAY(gp.regs, MCPXAPUState, 0x10000),
        VMSTATE_STRUCT_POINTER(ep.dsp, MCPXAPUState, vmstate_vp_dsp_state,
                               DSPState),
        VMSTATE_UINT32_ARRAY(ep.regs, MCPXAPUState, 0x10000),
        VMSTATE_RETRO_ATOMIC_UINT32_ARRAY(regs, MCPXAPUState, 0x20000),
        VMSTATE_UINT32(vp.inbuf_sge_handle, MCPXAPUState),
        VMSTATE_UINT32(vp.outbuf_sge_handle, MCPXAPUState),
        VMSTATE_STRUCT_ARRAY(vp.ssl, MCPXAPUState, MCPX_HW_MAX_VOICES, 1,
                             vmstate_vp_ssl_data, MCPXAPUVPSSLData),
        VMSTATE_INT32(vp.ssl_base_page, MCPXAPUState),
        VMSTATE_UINT8_ARRAY(vp.hrtf_submix, MCPXAPUState, 4),
        VMSTATE_UINT8(vp.hrtf_headroom, MCPXAPUState),
        VMSTATE_UINT8_ARRAY(vp.submix_headroom, MCPXAPUState, NUM_MIXBINS),
        VMSTATE_UINT64_ARRAY(vp.voice_locked, MCPXAPUState, 4),
        VMSTATE_END_OF_LIST()
    },
    .subsections = (const VMStateDescription * const []) {
        &vmstate_mcpx_apu_output,
        NULL
    },
};

static void mcpx_apu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);

    k->vendor_id = PCI_VENDOR_ID_NVIDIA;
    k->device_id = PCI_DEVICE_ID_NVIDIA_MCPX_APU;
    k->revision = 177;
    k->class_id = PCI_CLASS_MULTIMEDIA_AUDIO;
    k->realize = mcpx_apu_realize;
    k->exit = mcpx_apu_exitfn;

    rc->phases.hold = mcpx_apu_reset_hold;

    dc->desc = "MCPX Audio Processing Unit";
    dc->vmsd = &vmstate_mcpx_apu;
}

static const TypeInfo mcpx_apu_info = {
    .name = "mcpx-apu",
    .parent = TYPE_PCI_DEVICE,
    .instance_size = sizeof(MCPXAPUState),
    .class_init = mcpx_apu_class_init,
    .interfaces =
        (InterfaceInfo[]){
            { INTERFACE_CONVENTIONAL_PCI_DEVICE },
            {},
        },
};

static void mcpx_apu_register(void)
{
    type_register_static(&mcpx_apu_info);
}
type_init(mcpx_apu_register);

PCIDevice *mcpx_apu_init(PCIBus *bus, int devfn, MemoryRegion *ram)
{
    PCIDevice *dev = pci_create_simple(bus, devfn, "mcpx-apu");
    MCPXAPUState *d = MCPX_APU_DEVICE(dev);

    g_state = d;

    d->ram = ram;
    d->ram_ptr = memory_region_get_ram_ptr(d->ram);
    return dev;
}

void mcpx_apu_connect_aci(PCIDevice *dev, PCIDevice *aci)
{
    MCPXAPUState *d = MCPX_APU_DEVICE(dev);
    if (d->aci) {
        mcpx_aci_attach_apu(d->aci, NULL);
    }
    d->aci = aci;
    if (aci) {
        mcpx_aci_attach_apu(aci, dev);
    }
}
