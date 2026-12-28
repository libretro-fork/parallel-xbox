/*
 * QEMU MCPX Audio Processing Unit implementation
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2018-2019 Jannik Vogel
 * Copyright (c) 2019-2025 Matt Borgerson
 * Copyright (c) 2026 RÃ©da ChÃ©rif-Touil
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

#include <encodings/xxh3.h>
#include "qemu/cpu-boost.h"
#include "qemu/processor.h"
#include "data/segaboot_jingle.raw.h"
#include "ui/xemu-settings.h"
#include "hw/xbox/mcpx/apu/apu_int.h"
#include <rthreads/rthreads.h>
#include "adpcm.h"
#include "vpmath.h"
#include "libretro/dsp-ownership.h"

/* The CPU snapshots this footprint before releasing VP work. It cannot
 * publish another DSP epoch until all these readers have finished. */
static inline void vp_ram_guard(MCPXAPUState *d, hwaddr addr, size_t len)
{
    if (!d->dsp_vp_pending || !len) return;
    uint64_t first=addr/TARGET_PAGE_SIZE;
    uint64_t last=(addr+len-1)/TARGET_PAGE_SIZE;
    for (uint64_t page=first; page<=last && page<LR_DSP_RAM_PAGES; page++) {
        uint64_t hazards=(uint64_t)retro_atomic_load_relaxed_64(&d->dsp_vp_pages[page/64]) &
                         ~d->dsp_vp_readonly[page/64];
        if (hazards & (UINT64_C(1) << (page%64))) {
            lr_dsp_ownership_ram(memory_region_get_ram_addr(d->ram)+addr,len);
            return;
        }
    }
}

static const struct {
    hwaddr top, current, next;
} voice_list_regs[] = {
    { NV_PAPU_TVL2D, NV_PAPU_CVL2D, NV_PAPU_NVL2D }, // 2D
    { NV_PAPU_TVL3D, NV_PAPU_CVL3D, NV_PAPU_NVL3D }, // 3D
    { NV_PAPU_TVLMP, NV_PAPU_CVLMP, NV_PAPU_NVLMP }, // MP
};

static void set_notify_status(MCPXAPUState *d, uint32_t v, int notifier,
                              int status)
{
    hwaddr notify_offset = apu_reg_r(d, NV_PAPU_FENADDR);
    notify_offset += 16 * (MCPX_HW_NOTIFIER_BASE_OFFSET +
                           v * MCPX_HW_NOTIFIER_COUNT + notifier);
    notify_offset += 15; // Final byte is status, same for all notifiers

    // FIXME: Check notify enable
    // FIXME: Set NV1BA0_NOTIFICATION_STATUS_IN_PROGRESS when appropriate
    stb_phys(&address_space_memory, notify_offset, status);

    // FIXME: Refactor this out of here
    // FIXME: Actually provied current envelope state
    stb_phys(&address_space_memory, notify_offset - 1, 1);

    retro_atomic_fetch_or_int(&d->regs[NV_PAPU_ISTS],
                              (int)(NV_PAPU_ISTS_FEVINTSTS |
                                    NV_PAPU_ISTS_FENINTSTS));
    retro_atomic_store_relaxed_int(&d->set_irq, 1);
}

static void voice_resample_reset(MCPXAPUVoiceFilter *filter);

static void voice_reset_filters(MCPXAPUState *d, uint16_t v)
{
    assert(v < MCPX_HW_MAX_VOICES);
    memset(&d->vp.filters[v].svf, 0, sizeof(d->vp.filters[v].svf));
    memset(&d->vp.filters[v].peq, 0, sizeof(d->vp.filters[v].peq));
    memset(&d->vp.filters[v].i3dl2, 0, sizeof(d->vp.filters[v].i3dl2));
    d->vp.filters[v].gains = false;
    d->vp.filters[v].pitched = false;
    d->vp.filters[v].pitch_step = 0;
    d->vp.filters[v].dls2_set = false;
    d->vp.filters[v].peq_set = false;
    memset(d->vp.filters[v].lfo_phase, 0, sizeof(d->vp.filters[v].lfo_phase));
    d->vp.filters[v].lfo_armed = false;
    d->vp.filters[v].hrtf.params_set = false;
    hrtf_filter_clear_history(&d->vp.filters[v].hrtf);
    voice_resample_reset(&d->vp.filters[v]);
}

/* Measured coefficient grid: 1/1024 octave, rounded to 1/65536.
 * D97Eh gives 3043h and unity is limited to FFFFh/65536. x64 is the cutoff
 * register's value with its envelope and LFO bends, in 1/64. */
static int32_t filter_coefficient(int32_t x64)
{
    return vp_cutoff_coefficient(x64 >> 8);
}

/* Measured gain nodes: round(4095 * 10^(-k/20)) through 48 dB,
 * then integer linear falloff to zero at 63 dB. Immutable shared data
 * avoids runtime initialization and transcendental work in the mixer. */
static const uint16_t attenuation_nodes[64] = {
    4095, 3650, 3253, 2899, 2584, 2303, 2052, 1829,
    1630, 1453, 1295, 1154, 1029, 917, 817, 728,
    649, 578, 516, 459, 410, 365, 325, 290,
    258, 230, 205, 183, 163, 145, 129, 115,
    103, 92, 82, 73, 65, 58, 52, 46,
    41, 36, 33, 29, 26, 23, 21, 18,
    16, 14, 13, 12, 11, 10, 9, 8,
    7, 6, 5, 4, 3, 2, 1, 0
};

static uint32_t attenuation_gain(int att)
{
    if (att <= 0) {
        return 16384;
    }
    if (att >= 63 * 64) {
        return 0;
    }
    uint32_t n0 = attenuation_nodes[att >> 6];
    uint32_t n1 = attenuation_nodes[(att >> 6) + 1];
    return (256 * n0 - 4 * (n0 - n1) * (att & 63)) >> 6;
}

/* CPU boost: voice descriptors, SGE tables and samples are read through
 * ram_ptr, as the ADPCM stream path does, not with a page translation per
 * word. Writes keep the address space, so its dirty-memory tracking is
 * untouched. */
static inline uint32_t apu_ram_ldl(MCPXAPUState *d, hwaddr addr)
{
    if (xemu_cpu_boost && d->ram_ptr &&
        addr + 4 <= memory_region_size(d->ram)) {
        vp_ram_guard(d,addr,4);
        return ldl_le_p(&d->ram_ptr[addr]);
    }
    return ldl_le_phys(&address_space_memory, addr);
}

static inline uint16_t apu_ram_lduw(MCPXAPUState *d, hwaddr addr)
{
    if (xemu_cpu_boost && d->ram_ptr &&
        addr + 2 <= memory_region_size(d->ram)) {
        vp_ram_guard(d,addr,2);
        return lduw_le_p(&d->ram_ptr[addr]);
    }
    return lduw_le_phys(&address_space_memory, addr);
}

static inline uint8_t apu_ram_ldub(MCPXAPUState *d, hwaddr addr)
{
    if (xemu_cpu_boost && d->ram_ptr && addr < memory_region_size(d->ram)) {
        vp_ram_guard(d,addr,1);
        return d->ram_ptr[addr];
    }
    return ldub_phys(&address_space_memory, addr);
}

static uint32_t voice_get_mask(MCPXAPUState *d, uint16_t voice_handle,
                               hwaddr offset, uint32_t mask)
{
    hwaddr voice = apu_reg_r(d, NV_PAPU_VPVADDR) + voice_handle * NV_PAVS_SIZE;
    return (apu_ram_ldl(d, voice + offset) & mask) >> ctz32(mask);
}

static void voice_set_mask(MCPXAPUState *d, uint16_t voice_handle,
                           hwaddr offset, uint32_t mask, uint32_t val)
{
    hwaddr voice = apu_reg_r(d, NV_PAPU_VPVADDR)
                    + voice_handle * NV_PAVS_SIZE;
    uint32_t v = apu_ram_ldl(d, voice + offset) & ~mask;
    stl_le_phys(&address_space_memory, voice + offset,
                v | ((val << ctz32(mask)) & mask));
}

static void voice_off(MCPXAPUState *d, uint16_t v)
{
    voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                   NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE, 0);

    bool stream = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                 NV_PAVS_VOICE_CFG_FMT_DATA_TYPE);
    int notifier = MCPX_HW_NOTIFIER_SSLA_DONE;
    if (stream) {
        assert(v < MCPX_HW_MAX_VOICES);
        assert(d->vp.ssl[v].ssl_index <= 1);
        notifier += d->vp.ssl[v].ssl_index;
    }
    set_notify_status(d, v, notifier, NV1BA0_NOTIFICATION_STATUS_DONE_SUCCESS);
}

static void voice_lock(MCPXAPUState *d, uint16_t v, bool lock)
{
    assert(v < MCPX_HW_MAX_VOICES);

    uint64_t mask = UINT64_C(1) << (v % 64);
    if (lock) {
        d->vp.voice_locked[v / 64] |= mask;
    } else {
        d->vp.voice_locked[v / 64] &= ~mask;
    }
}

static bool is_voice_locked(MCPXAPUState *d, uint16_t v)
{
    assert(v < MCPX_HW_MAX_VOICES);
    uint64_t mask = UINT64_C(1) << (v % 64);
    return (d->vp.voice_locked[v / 64] & mask) != 0;
}

/* HRIR taps are sign-magnitude minifloats, not signed PCM bytes: in
 * 1/2048 they are integers. */
static int32_t hrir_tap(uint8_t tap)
{
    int e = (tap >> 4) & 7;
    int m = tap & 15;
    int32_t value = e ? (16 + m) << (e - 1) : m;
    return (tap & 0x80) ? -value : value;
}

static void set_hrir_coeff_tar(MCPXAPUState *d, int channel, int coeff_idx,
                               uint8_t value)
{
    int entry = d->vp.hrtf.current_entry;
    d->vp.hrtf.entries[entry].hrir[channel][coeff_idx] = hrir_tap(value);
}

static void fe_method(MCPXAPUState *d, uint32_t method, uint32_t argument)
{
    unsigned int slot;

    trace_mcpx_apu_method(method, argument);

    //assert((apu_reg_r(d, NV_PAPU_FECTL) & NV_PAPU_FECTL_FEMETHMODE) == 0);

    /* While it is trapped these say what for, until the guest has read it:
     * another voice of the same frame that ended traps in the next one. */
    if ((apu_reg_r(d, NV_PAPU_FECTL) & NV_PAPU_FECTL_FEMETHMODE) !=
        NV_PAPU_FECTL_FEMETHMODE_TRAPPED) {
        apu_reg_w(d, NV_PAPU_FEDECMETH, method);
        apu_reg_w(d, NV_PAPU_FEDECPARAM, argument);
    }
    unsigned int selected_handle, list;
    switch (method) {
    case NV1BA0_PIO_VOICE_LOCK:
        voice_lock(d, apu_reg_r(d, NV_PAPU_FECV), argument & 1);
        if (!(argument & 1)) {
            mcpx_apu_tick_release(d);
        }
        break;
    case NV1BA0_PIO_SET_ANTECEDENT_VOICE:
        apu_reg_w(d, NV_PAPU_FEAV, argument);
        break;
    case NV1BA0_PIO_VOICE_ON: {
        selected_handle = argument & NV1BA0_PIO_VOICE_ON_HANDLE;
        DPRINTF("VOICE %d ON\n", selected_handle);

        bool locked = is_voice_locked(d, selected_handle);
        if (!locked) {
            voice_lock(d, selected_handle, true);
        }

        list = GET_MASK(apu_reg_r(d, NV_PAPU_FEAV), NV_PAPU_FEAV_LST);
        if (list != NV1BA0_PIO_SET_ANTECEDENT_VOICE_LIST_INHERIT) {
            /* voice is added to the top of the selected list */
            unsigned int top_reg = voice_list_regs[list - 1].top;
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_TAR_PITCH_LINK,
                           NV_PAVS_VOICE_TAR_PITCH_LINK_NEXT_VOICE_HANDLE,
                           apu_reg_r(d, top_reg));
            apu_reg_w(d, top_reg, selected_handle);
        } else {
            unsigned int antecedent_voice =
                GET_MASK(apu_reg_r(d, NV_PAPU_FEAV), NV_PAPU_FEAV_VALUE);
            /* voice is added after the antecedent voice */
            assert(antecedent_voice != 0xFFFF);

            uint32_t next_handle = voice_get_mask(
                d, antecedent_voice, NV_PAVS_VOICE_TAR_PITCH_LINK,
                NV_PAVS_VOICE_TAR_PITCH_LINK_NEXT_VOICE_HANDLE);
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_TAR_PITCH_LINK,
                           NV_PAVS_VOICE_TAR_PITCH_LINK_NEXT_VOICE_HANDLE,
                           next_handle);
            voice_set_mask(d, antecedent_voice, NV_PAVS_VOICE_TAR_PITCH_LINK,
                           NV_PAVS_VOICE_TAR_PITCH_LINK_NEXT_VOICE_HANDLE,
                           selected_handle);
        }

        // FIXME: Should set CBO here?
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_PAR_OFFSET,
                       NV_PAVS_VOICE_PAR_OFFSET_CBO, 0);
        d->vp.ssl[selected_handle].ssl_seg = 0; // FIXME: verify this
        d->vp.ssl[selected_handle].ssl_index = 0; // FIXME: verify this

        unsigned int ea_start = GET_MASK(argument, NV1BA0_PIO_VOICE_ON_ENVA);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_PAR_STATE,
                       NV_PAVS_VOICE_PAR_STATE_EACUR, ea_start);
        if (ea_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_DELAY) {
            uint16_t delay_time =
                voice_get_mask(d, selected_handle, NV_PAVS_VOICE_CFG_ENV0,
                               NV_PAVS_VOICE_CFG_ENV0_EA_DELAYTIME);
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                           NV_PAVS_VOICE_CUR_ECNT_EACOUNT, delay_time * 16);
        } else if (ea_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_ATTACK ||
                   ea_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_DECAY) {
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                           NV_PAVS_VOICE_CUR_ECNT_EACOUNT, 0);
        } else if (ea_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_HOLD) {
            uint16_t hold_time =
                voice_get_mask(d, selected_handle, NV_PAVS_VOICE_CFG_ENVA,
                               NV_PAVS_VOICE_CFG_ENVA_EA_HOLDTIME);
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                           NV_PAVS_VOICE_CUR_ECNT_EACOUNT, hold_time * 16);
        }
        // FIXME: Will count be overwritten in other cases too?

        unsigned int ef_start = GET_MASK(argument, NV1BA0_PIO_VOICE_ON_ENVF);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_PAR_STATE,
                       NV_PAVS_VOICE_PAR_STATE_EFCUR, ef_start);
        if (ef_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_DELAY) {
            uint16_t delay_time =
                voice_get_mask(d, selected_handle, NV_PAVS_VOICE_CFG_ENV1,
                               NV_PAVS_VOICE_CFG_ENV0_EA_DELAYTIME);
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                           NV_PAVS_VOICE_CUR_ECNT_EFCOUNT, delay_time * 16);
        } else if (ef_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_ATTACK ||
                   ef_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_DECAY) {
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                           NV_PAVS_VOICE_CUR_ECNT_EFCOUNT, 0);
        } else if (ef_start == NV_PAVS_VOICE_PAR_STATE_EFCUR_HOLD) {
            uint16_t hold_time =
                voice_get_mask(d, selected_handle, NV_PAVS_VOICE_CFG_ENVF,
                               NV_PAVS_VOICE_CFG_ENVA_EA_HOLDTIME);
            voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                           NV_PAVS_VOICE_CUR_ECNT_EFCOUNT, hold_time * 16);
        }
        // FIXME: Will count be overwritten in other cases too?

        voice_reset_filters(d, selected_handle);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_PAR_STATE,
                       NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE, 1);

        if (!locked) {
            voice_lock(d, selected_handle, false);
        }

        break;
    }
    case NV1BA0_PIO_VOICE_RELEASE: {
        selected_handle = argument & NV1BA0_PIO_VOICE_ON_HANDLE;

        // FIXME: What if already in release? Restart envelope?
        // FIXME: Should release count ascend or descend?

        bool locked = is_voice_locked(d, selected_handle);
        if (!locked) {
            voice_lock(d, selected_handle, true);
        }

        uint16_t rr;
        rr = voice_get_mask(d, selected_handle, NV_PAVS_VOICE_TAR_LFO_ENV,
                            NV_PAVS_VOICE_TAR_LFO_ENV_EA_RELEASERATE);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                       NV_PAVS_VOICE_CUR_ECNT_EACOUNT, rr * 16);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_PAR_STATE,
                       NV_PAVS_VOICE_PAR_STATE_EACUR,
                       NV_PAVS_VOICE_PAR_STATE_EFCUR_RELEASE);

        rr = voice_get_mask(d, selected_handle, NV_PAVS_VOICE_CFG_MISC,
                            NV_PAVS_VOICE_CFG_MISC_EF_RELEASERATE);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_CUR_ECNT,
                       NV_PAVS_VOICE_CUR_ECNT_EFCOUNT, rr * 16);
        voice_set_mask(d, selected_handle, NV_PAVS_VOICE_PAR_STATE,
                       NV_PAVS_VOICE_PAR_STATE_EFCUR,
                       NV_PAVS_VOICE_PAR_STATE_EFCUR_RELEASE);

        if (!locked) {
            voice_lock(d, selected_handle, false);
        }

        break;
    }
    case NV1BA0_PIO_VOICE_OFF:
        voice_off(d, argument & NV1BA0_PIO_VOICE_OFF_HANDLE);
        break;
    case NV1BA0_PIO_VOICE_PAUSE:
        voice_set_mask(d, argument & NV1BA0_PIO_VOICE_PAUSE_HANDLE,
                       NV_PAVS_VOICE_PAR_STATE, NV_PAVS_VOICE_PAR_STATE_PAUSED,
                       (argument & NV1BA0_PIO_VOICE_PAUSE_ACTION) != 0);
        break;
    case NV1BA0_PIO_SET_CURRENT_HRTF_ENTRY: {
        int handle = GET_MASK(argument, NV1BA0_PIO_SET_CURRENT_HRTF_ENTRY_HANDLE);
        d->vp.hrtf.current_entry = handle;
        break;
    }
    case NV1BA0_PIO_SET_CURRENT_VOICE:
        apu_reg_w(d, NV_PAPU_FECV, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_VBIN:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_VBIN,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_FMT:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_FMT,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_ENV0:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_ENV0,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_ENVA:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_ENVA,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_ENV1:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_ENV1,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_ENVF:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_ENVF,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_MISC:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CFG_MISC,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_TAR_HRTF: {
        int handle = GET_MASK(argument, NV1BA0_PIO_SET_VOICE_TAR_HRTF_HANDLE);
        int current_voice = apu_reg_r(d, NV_PAPU_FECV);
        voice_set_mask(d, current_voice, NV_PAVS_VOICE_CFG_HRTF_TARGET,
                       NV_PAVS_VOICE_CFG_HRTF_TARGET_HANDLE, handle);
        break;
    }
    case NV1BA0_PIO_SET_VOICE_TAR_VOLA:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_VOLA,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_TAR_VOLB:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_VOLB,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_TAR_VOLC:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_VOLC,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_LFO_DELAY:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_PAR_LFO_DELAY,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_LFO_MOD:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_LFO_MOD,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_LFO_ENV:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_LFO_ENV,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_TAR_FCA:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_FCA,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_TAR_FCB:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_FCB,
                       0xFFFFFFFF, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_TAR_PITCH:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_TAR_PITCH_LINK,
                       NV_PAVS_VOICE_TAR_PITCH_LINK_PITCH,
                       (argument & NV1BA0_PIO_SET_VOICE_TAR_PITCH_STEP) >> 16);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_BUF_BASE:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CUR_PSL_START,
                       NV_PAVS_VOICE_CUR_PSL_START_BA, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_BUF_LBO:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_CUR_PSH_SAMPLE,
                       NV_PAVS_VOICE_CUR_PSH_SAMPLE_LBO, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_BUF_CBO:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_PAR_OFFSET,
                       NV_PAVS_VOICE_PAR_OFFSET_CBO, argument);
        break;
    case NV1BA0_PIO_SET_VOICE_CFG_BUF_EBO:
        voice_set_mask(d, apu_reg_r(d, NV_PAPU_FECV), NV_PAVS_VOICE_PAR_NEXT,
                       NV_PAVS_VOICE_PAR_NEXT_EBO, argument);
        break;
    case NV1BA0_PIO_SET_HRIR ... NV1BA0_PIO_SET_HRIR_X - 1: {
        assert(d->vp.hrtf.current_entry < HRTF_ENTRY_COUNT);
        slot = (method - NV1BA0_PIO_SET_HRIR) / 4;
        uint8_t left0 = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_LEFT0);
        uint8_t right0 = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_RIGHT0);
        uint8_t left1 = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_LEFT1);
        uint8_t right1 = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_RIGHT1);
        int coeff_idx = slot * 2;
        set_hrir_coeff_tar(d, 0, coeff_idx, left0);
        set_hrir_coeff_tar(d, 1, coeff_idx, right0);
        coeff_idx += 1;
        set_hrir_coeff_tar(d, 0, coeff_idx, left1);
        set_hrir_coeff_tar(d, 1, coeff_idx, right1);
        break;
    }
    case NV1BA0_PIO_SET_HRIR_X: {
        assert(d->vp.hrtf.current_entry < HRTF_ENTRY_COUNT);
        uint8_t left30 = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_X_LEFT30);
        uint8_t right30 = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_X_RIGHT30);
        int16_t itd = GET_MASK(argument, NV1BA0_PIO_SET_HRIR_X_ITD);
        set_hrir_coeff_tar(d, 0, 30, left30);
        set_hrir_coeff_tar(d, 1, 30, right30);
        d->vp.hrtf.entries[d->vp.hrtf.current_entry].itd = itd; /* s6.9 */
        break;
    }
    case NV1BA0_PIO_SET_CURRENT_INBUF_SGE:
        d->vp.inbuf_sge_handle = argument & NV1BA0_PIO_SET_CURRENT_INBUF_SGE_HANDLE;
        break;
    case NV1BA0_PIO_SET_CURRENT_INBUF_SGE_OFFSET: {
        // FIXME: Is there an upper limit for the SGE table size?
        // FIXME: NV_PAPU_VPSGEADDR is probably bad, as outbuf SGE use the same
        // handle range (or that is also wrong)
        hwaddr sge_address =
            apu_reg_r(d, NV_PAPU_VPSGEADDR) + d->vp.inbuf_sge_handle * 8;
        stl_le_phys(&address_space_memory, sge_address,
                    argument &
                        NV1BA0_PIO_SET_CURRENT_INBUF_SGE_OFFSET_PARAMETER);
        DPRINTF("Wrote inbuf SGE[0x%X] = 0x%08X\n", d->vp.inbuf_sge_handle,
                argument & NV1BA0_PIO_SET_CURRENT_INBUF_SGE_OFFSET_PARAMETER);
        break;
    }
    CASE_4(NV1BA0_PIO_SET_OUTBUF_BA, 8): // 8 byte pitch, 4 entries
#ifdef DEBUG_MCPX
        slot = (method - NV1BA0_PIO_SET_OUTBUF_BA) / 8;
        //FIXME: Use NV1BA0_PIO_SET_OUTBUF_BA_ADDRESS = 0x007FFF00 ?
        DPRINTF("outbuf_ba[%d]: 0x%08X\n", slot, argument);
#endif
        //assert(false); //FIXME: Enable assert! no idea what this reg does
        break;
    CASE_4(NV1BA0_PIO_SET_OUTBUF_LEN, 8): // 8 byte pitch, 4 entries
#ifdef DEBUG_MCPX
        slot = (method - NV1BA0_PIO_SET_OUTBUF_LEN) / 8;
        //FIXME: Use NV1BA0_PIO_SET_OUTBUF_LEN_VALUE = 0x007FFF00 ?
        DPRINTF("outbuf_len[%d]: 0x%08X\n", slot, argument);
#endif
        //assert(false); //FIXME: Enable assert! no idea what this reg does
        break;
    case NV1BA0_PIO_SET_CURRENT_OUTBUF_SGE:
        d->vp.outbuf_sge_handle =
            argument & NV1BA0_PIO_SET_CURRENT_OUTBUF_SGE_HANDLE;
        break;
    case NV1BA0_PIO_SET_CURRENT_OUTBUF_SGE_OFFSET: {
        // FIXME: Where are outbuf SGEs stored? Not in the voices' SGE table:
        // on hardware, setting them leaves its entries unchanged.
        // NV_PAPU_EPFADDR   EP outbufs
        // NV_PAPU_GPFADDR   GP outbufs
        // But how does it know which outbuf is being written?!
        DPRINTF("Wrote outbuf SGE[0x%X] = 0x%08X\n", d->vp.outbuf_sge_handle,
                argument & NV1BA0_PIO_SET_CURRENT_OUTBUF_SGE_OFFSET_PARAMETER);
        break;
    }
    case NV1BA0_PIO_SET_VOICE_SSL_A: {
        int ssl = 0;
        int current_voice = apu_reg_r(d, NV_PAPU_FECV);
        assert(current_voice < MCPX_HW_MAX_VOICES);
        d->vp.ssl[current_voice].base[ssl] =
            GET_MASK(argument, NV1BA0_PIO_SET_VOICE_SSL_A_BASE);
        d->vp.ssl[current_voice].count[ssl] =
            GET_MASK(argument, NV1BA0_PIO_SET_VOICE_SSL_A_COUNT);
        // d->vp.ssl[current_voice].ssl_index = 0;
        DPRINTF("SSL%c Base = %x, Count = %d\n", 'A' + ssl,
                d->vp.ssl[current_voice].base[ssl],
                d->vp.ssl[current_voice].count[ssl]);
        break;
    }
    // FIXME: Refactor into above
    case NV1BA0_PIO_SET_VOICE_SSL_B: {
        int ssl = 1;
        int current_voice = apu_reg_r(d, NV_PAPU_FECV);
        assert(current_voice < MCPX_HW_MAX_VOICES);
        d->vp.ssl[current_voice].base[ssl] =
            GET_MASK(argument, NV1BA0_PIO_SET_VOICE_SSL_A_BASE);
        d->vp.ssl[current_voice].count[ssl] =
            GET_MASK(argument, NV1BA0_PIO_SET_VOICE_SSL_A_COUNT);
        // d->vp.ssl[current_voice].ssl_index = 0;
        DPRINTF("SSL%c Base = %x, Count = %d\n", 'A' + ssl,
                d->vp.ssl[current_voice].base[ssl],
                d->vp.ssl[current_voice].count[ssl]);
        break;
    }
    case NV1BA0_PIO_SET_CURRENT_SSL: {
        assert((argument & 0x3f) == 0);
        assert(argument < (MCPX_HW_MAX_SSL_PRDS*NV_PSGE_SIZE));
        d->vp.ssl_base_page = argument;
        break;
    }
    case NV1BA0_PIO_SET_SSL_SEGMENT_OFFSET ...
         NV1BA0_PIO_SET_SSL_SEGMENT_LENGTH+8*64-1: {
        // 64 offset/base pairs relative to segment base
        // FIXME: Entries are 64b, assuming they are stored
        // like this <[offset,length],...>
        assert((method & 0x3) == 0);
        hwaddr addr = apu_reg_r(d, NV_PAPU_VPSSLADDR)
                      + (d->vp.ssl_base_page * 8)
                      + (method - NV1BA0_PIO_SET_SSL_SEGMENT_OFFSET);
        stl_le_phys(&address_space_memory, addr, argument);
        DPRINTF("  ssl_segment[%x + %x].%s = %x\n",
            d->vp.ssl_base_page,
            (method - NV1BA0_PIO_SET_SSL_SEGMENT_OFFSET)/8,
            method & 4 ? "length" : "offset",
            argument);
        break;
    }
    case NV1BA0_PIO_SET_HRTF_SUBMIXES:
        d->vp.hrtf_submix[0] = (argument >>  0) & 0x1f;
        d->vp.hrtf_submix[1] = (argument >>  8) & 0x1f;
        d->vp.hrtf_submix[2] = (argument >> 16) & 0x1f;
        d->vp.hrtf_submix[3] = (argument >> 24) & 0x1f;
        break;
    case NV1BA0_PIO_SET_HRTF_HEADROOM:
        d->vp.hrtf_headroom = argument & NV1BA0_PIO_SET_HRTF_HEADROOM_AMOUNT;
        break;
    case NV1BA0_PIO_SET_SUBMIX_HEADROOM ...
         NV1BA0_PIO_SET_SUBMIX_HEADROOM+4*(NUM_MIXBINS-1):
        assert((method & 3) == 0);
        slot = (method-NV1BA0_PIO_SET_SUBMIX_HEADROOM)/4;
        d->vp.submix_headroom[slot] =
            argument & NV1BA0_PIO_SET_SUBMIX_HEADROOM_AMOUNT;
        break;
    case SE2FE_IDLE_VOICE:
        if (apu_reg_r(d, NV_PAPU_FETFORCE1) & NV_PAPU_FETFORCE1_SE2FE_IDLE_VOICE) {
            uint32_t fectl = apu_reg_r(d, NV_PAPU_FECTL);
            fectl &= ~NV_PAPU_FECTL_FEMETHMODE;
            fectl |= NV_PAPU_FECTL_FEMETHMODE_TRAPPED;
            fectl &= ~NV_PAPU_FECTL_FETRAPREASON;
            fectl |= NV_PAPU_FECTL_FETRAPREASON_REQUESTED;
            apu_reg_w(d, NV_PAPU_FECTL, fectl);
            DPRINTF("idle voice %d\n", argument);
            retro_atomic_store_relaxed_int(&d->set_irq, 1);
        }
        /* Without the forced trap an idle voice is skipped: on hardware it can
         * stay in a list with FETFORCE1 clear. */
        break;
    default:
        DPRINTF("Unrecognized method: 0x%08x\n", method);
        assert(!"Unrecognized VP method - could be unimplemented or invalid");
        break;
    }
}

static uint64_t vp_read(void *opaque, hwaddr addr, unsigned int size)
{
    DPRINTF("mcpx apu VP: read [0x%" HWADDR_PRIx "] (%s)\n", addr,
            get_method_str(addr));

    switch (addr) {
    case NV1BA0_PIO_FREE:
        /* we don't simulate the queue for now,
         * pretend to always be empty */
        return 0x80;
    default:
        break;
    }

    return 0;
}

static void vp_write(void *opaque, hwaddr addr, uint64_t val, unsigned int size)
{
    MCPXAPUState *d = opaque;

    DPRINTF("mcpx apu VP: [0x%" HWADDR_PRIx "] %s = 0x%lx\n", addr,
            get_method_str(addr), val);

    switch (addr) {
    case NV1BA0_PIO_SET_ANTECEDENT_VOICE:
    case NV1BA0_PIO_VOICE_LOCK:
    case NV1BA0_PIO_VOICE_ON:
    case NV1BA0_PIO_VOICE_RELEASE:
    case NV1BA0_PIO_VOICE_OFF:
    case NV1BA0_PIO_VOICE_PAUSE:
    case NV1BA0_PIO_SET_CURRENT_HRTF_ENTRY:
    case NV1BA0_PIO_SET_CURRENT_VOICE:
    case NV1BA0_PIO_SET_VOICE_CFG_VBIN:
    case NV1BA0_PIO_SET_VOICE_CFG_FMT:
    case NV1BA0_PIO_SET_VOICE_CFG_ENV0:
    case NV1BA0_PIO_SET_VOICE_CFG_ENVA:
    case NV1BA0_PIO_SET_VOICE_CFG_ENV1:
    case NV1BA0_PIO_SET_VOICE_CFG_ENVF:
    case NV1BA0_PIO_SET_VOICE_CFG_MISC:
    case NV1BA0_PIO_SET_VOICE_TAR_HRTF:
    case NV1BA0_PIO_SET_VOICE_TAR_VOLA:
    case NV1BA0_PIO_SET_VOICE_TAR_VOLB:
    case NV1BA0_PIO_SET_VOICE_TAR_VOLC:
    case NV1BA0_PIO_SET_VOICE_LFO_DELAY:
    case NV1BA0_PIO_SET_VOICE_LFO_MOD:
    case NV1BA0_PIO_SET_VOICE_LFO_ENV:
    case NV1BA0_PIO_SET_VOICE_TAR_FCA:
    case NV1BA0_PIO_SET_VOICE_TAR_FCB:
    case NV1BA0_PIO_SET_VOICE_TAR_PITCH:
    case NV1BA0_PIO_SET_VOICE_CFG_BUF_BASE:
    case NV1BA0_PIO_SET_VOICE_CFG_BUF_LBO:
    case NV1BA0_PIO_SET_VOICE_BUF_CBO:
    case NV1BA0_PIO_SET_VOICE_CFG_BUF_EBO:
    case NV1BA0_PIO_SET_HRIR ... NV1BA0_PIO_SET_HRIR_X - 1:
    case NV1BA0_PIO_SET_HRIR_X:
    case NV1BA0_PIO_SET_CURRENT_INBUF_SGE:
    case NV1BA0_PIO_SET_CURRENT_INBUF_SGE_OFFSET:
    CASE_4(NV1BA0_PIO_SET_OUTBUF_BA, 8): // 8 byte pitch, 4 entries
    CASE_4(NV1BA0_PIO_SET_OUTBUF_LEN, 8): // 8 byte pitch, 4 entries
    case NV1BA0_PIO_SET_CURRENT_OUTBUF_SGE:
    case NV1BA0_PIO_SET_CURRENT_OUTBUF_SGE_OFFSET:
    case NV1BA0_PIO_SET_CURRENT_SSL:
    case NV1BA0_PIO_SET_SSL_SEGMENT_OFFSET ...
         NV1BA0_PIO_SET_SSL_SEGMENT_LENGTH+8*64-1:
    case NV1BA0_PIO_SET_VOICE_SSL_A:
    case NV1BA0_PIO_SET_VOICE_SSL_B:
    case NV1BA0_PIO_SET_HRTF_SUBMIXES:
    case NV1BA0_PIO_SET_HRTF_HEADROOM:
    case NV1BA0_PIO_SET_SUBMIX_HEADROOM ...
         NV1BA0_PIO_SET_SUBMIX_HEADROOM+4*(NUM_MIXBINS-1):
        /* TODO: these should instead be queueing up fe commands */
        fe_method(d, addr, val);
        break;

    case NV1BA0_PIO_GET_VOICE_POSITION:
    case NV1BA0_PIO_SET_CONTEXT_DMA_NOTIFY:
    case NV1BA0_PIO_SET_CURRENT_SSL_CONTEXT_DMA:
        DPRINTF("unhandled method: %" HWADDR_PRIx " = %" HWADDR_PRIx "\n", addr,
                val);
        assert(0);
    default:
        break;
    }
}

const MemoryRegionOps vp_ops = {
    .read = vp_read,
    .write = vp_write,
};

static inline hwaddr get_data_ptr(MCPXAPUState *d, hwaddr sge_base,
                           unsigned int max_sge, uint32_t addr)
{
    unsigned int entry = addr / TARGET_PAGE_SIZE;
    assert(entry <= max_sge);
    uint32_t prd_address =
        apu_ram_ldl(d, sge_base + entry * 4 * 2);
    // uint32_t prd_control =
    //     ldl_le_phys(&address_space_memory, sge_base + entry * 4 * 2 + 4);
    DPRINTF("Addr: 0x%08X, control: 0x%08X\n", prd_address, prd_control);
    return prd_address + addr % TARGET_PAGE_SIZE;
}

/* Envelope levels are in 2048ths: the level byte the register shows is
 * the level in 256ths */
static uint32_t envelope_level(MCPXAPUState *d, uint16_t v, uint32_t lvl_reg,
                               uint32_t lvl_mask, uint32_t units)
{
    voice_set_mask(d, v, lvl_reg, lvl_mask, MIN(255, units / 8));
    return units;
}

/* Steps an envelope by one frame and returns its level in 2048ths
 * (measured):
 * - Each phase steps before its frame plays; delay and hold last 16T + 1
 *   frames. Attack rises to 2048ths in R * 16 frames.
 * - Decay falls by e^(-1/2R) a frame from full to the sustain level, s/255;
 *   a decay rate of 0 holds one frame at full.
 * - Release holds the level byte (as 256ths) for a frame, falls by
 *   e^(-1/2R) a frame, and from 11R frames runs in a straight line to
 *   nothing at 15R, when the envelope ends.
 * - The F envelope reads 0 while off. */
static uint32_t voice_step_envelope(MCPXAPUState *d, uint16_t v, uint32_t reg_0,
                           uint32_t reg_a, uint32_t rr_reg, uint32_t rr_mask,
                           uint32_t lvl_reg, uint32_t lvl_mask,
                           uint32_t count_mask, uint32_t cur_mask)
{
    uint8_t cur = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE, cur_mask);
    uint32_t count = voice_get_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask);
    bool amplitude = count_mask == NV_PAVS_VOICE_CUR_ECNT_EACOUNT;

    switch (cur) {
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_OFF:
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, 0);
        return envelope_level(d, v, lvl_reg, lvl_mask, amplitude ? 2048 : 0);
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_DELAY:
        if (count == 0) {
            voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE, cur_mask, cur + 1);
        } else {
            count--;
        }
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, count);
        return envelope_level(d, v, lvl_reg, lvl_mask, 0);
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_ATTACK: {
        uint32_t attack_rate = voice_get_mask(
            d, v, reg_0, NV_PAVS_VOICE_CFG_ENV0_EA_ATTACKRATE);
        count = MIN(count + 1, 0xFFFF);
        uint32_t units = 2048;
        if (attack_rate != 0) {
            units = MIN(2048u, 2048u * count / (attack_rate * 16));
        }
        if (attack_rate == 0 || count >= attack_rate * 16) {
            voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE, cur_mask, cur + 1);
            count = voice_get_mask(d, v, reg_a,
                NV_PAVS_VOICE_CFG_ENVA_EA_HOLDTIME) * 16;
        }
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, count);
        return envelope_level(d, v, lvl_reg, lvl_mask, units);
    }
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_HOLD:
        if (count == 0) {
            voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE, cur_mask, cur + 1);
        } else {
            count--;
        }
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, count);
        return envelope_level(d, v, lvl_reg, lvl_mask, 2048);
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_DECAY: {
        uint32_t decay_rate = voice_get_mask(
            d, v, reg_a, NV_PAVS_VOICE_CFG_ENVA_EA_DECAYRATE);
        uint32_t sustain_level = voice_get_mask(
            d, v, reg_a, NV_PAVS_VOICE_CFG_ENVA_EA_SUSTAINLEVEL);
        uint32_t sustain = sustain_level * 2048 / 255;
        uint32_t units = 2048;
        if (decay_rate != 0) {
            count = MIN(count + 1, 0xFFFF);
            units = vp_exp_decay(2048, count, 2 * decay_rate);
        }
        if (decay_rate == 0 || units <= sustain) {
            units = decay_rate == 0 ? 2048 : sustain;
            voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE, cur_mask, cur + 1);
            count = 0;
        }
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, count);
        return envelope_level(d, v, lvl_reg, lvl_mask, units);
    }
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_SUSTAIN: {
        uint32_t sustain_level = voice_get_mask(
            d, v, reg_a, NV_PAVS_VOICE_CFG_ENVA_EA_SUSTAINLEVEL);
        uint32_t sustain = sustain_level * 2048 / 255;
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, 0);
        voice_set_mask(d, v, lvl_reg, lvl_mask, sustain_level);
        return sustain;
    }
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_RELEASE: {
        uint32_t release_rate = voice_get_mask(d, v, rr_reg, rr_mask);
        /* The count runs down from R * 16 */
        uint32_t t = release_rate * 16 > count ? release_rate * 16 - count : 0;
        if (release_rate == 0 || t >= release_rate * 15) {
            voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE, cur_mask, cur + 1);
            voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask, 0);
            return 0;
        }
        voice_set_mask(d, v, NV_PAVS_VOICE_CUR_ECNT, count_mask,
                       count ? count - 1 : 0);
        uint32_t start = voice_get_mask(d, v, lvl_reg, lvl_mask) * 8;
        /* the line: start * 2 * (15R - t) / 2048R, rounded half up */
        uint32_t tail = (start * 2 * (release_rate * 15 - t) +
                         1024 * release_rate) / (2048 * release_rate);
        if (t < release_rate * 11) {
            return MAX(vp_exp_decay(start, t, 2 * release_rate), tail);
        }
        return tail;
    }
    case NV_PAVS_VOICE_PAR_STATE_EFCUR_FORCE_RELEASE:
        if (amplitude) {
            voice_off(d, v);
        }
        return 0;
    default:
        fprintf(stderr, "Unknown envelope state 0x%x\n", cur);
        assert(!"Unknown envelope state");
        return 0;
    }
}

/* Two frame-rate bipolar triangles, rising first, in 1/16384. Delays are
 * latched on first processing after voice restart; each phase wraps at 16
 * bits. Their swings, exact: attenuation in the volume's 1/64 dB steps
 * (floored), pitch in 1/512 of the pitch register's 1/4096 octave, cutoff
 * in 1/64 of the cutoff register's unit. */
static void voice_step_lfos(MCPXAPUState *d, uint16_t v, int32_t *attenuation,
                            int32_t *pitch9, int32_t *cutoff64)
{
    MCPXAPUVoiceFilter *filter = &d->vp.filters[v];
    if (!filter->lfo_armed) {
        uint32_t misc = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_MISC, 0xFFFFFFFF);
        uint32_t delays = 0;
        if (misc & (NV_PAVS_VOICE_CFG_MISC_LFOA_DELAY_ENABLE |
                    NV_PAVS_VOICE_CFG_MISC_LFOF_DELAY_ENABLE)) {
            delays = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_LFO_DELAY, 0xFFFFFFFF);
        }
        filter->lfo_wait[0] = misc & NV_PAVS_VOICE_CFG_MISC_LFOA_DELAY_ENABLE ?
            delays & 0x7FFF : 0;
        filter->lfo_wait[1] = misc & NV_PAVS_VOICE_CFG_MISC_LFOF_DELAY_ENABLE ?
            (delays >> 16) & 0x7FFF : 0;
        filter->lfo_armed = true;
    }

    /* Fetch the two packed words once, rather than six field reads. */
    uint32_t rates = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_LFO_ENV, 0xFFFFFFFF);
    uint32_t depths = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_LFO_MOD, 0xFFFFFFFF);
    int32_t value[2] = {0, 0};
    for (int k = 0; k < 2; k++) {
        if (filter->lfo_wait[k]) {
            filter->lfo_wait[k]--;
            continue;
        }
        filter->lfo_phase[k] += (rates >> (12 + 10 * k)) & 0x3FF;
        int phase = filter->lfo_phase[k];
        int triangle = phase < 0x4000 ? phase :
                       phase < 0xC000 ? 0x8000 - phase : phase - 0x10000;
        value[k] = triangle;
    }
    int8_t a_amplitude = depths;
    int8_t a_pitch = depths >> 8;
    int8_t a_cutoff = depths >> 16;
    int8_t f_pitch = depths >> 24;
    *attenuation = (a_amplitude * value[0]) >> 11;
    *pitch9 = a_pitch * value[0] + f_pitch * value[1];
    *cutoff64 = a_cutoff * value[0];
}

/* Keep the rare 4 KiB signature probe out of the ordinary voice stack. */
static uint64_t __attribute__((noinline))
voice_jingle_hash(MCPXAPUState *d, uint32_t ba)
{
    uint8_t head[4096];
    for (size_t off = 0; off < sizeof(head); off += 4) {
        uint32_t w = ldl_le_phys(
            &address_space_memory,
            get_data_ptr(d, apu_reg_r(d, NV_PAPU_VPSGEADDR), 0xFFFFFFFF,
                         ba + off));
        memcpy(head + off, &w, 4);
    }
    return xxh3_64(head, sizeof(head), 0);
}

/* A PCM frame crossing logical SGE pages needs at most eight bytes from
 * two mappings. Keep this bounded gather off the ordinary physical-load path. */
static void __attribute__((noinline)) voice_pcm_sge_frame(
    MCPXAPUState *d, uint32_t linear, unsigned int sample_size,
    unsigned int container_size, unsigned int channels, int32_t samples[2])
{
    unsigned int width = sample_size == NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8 ? 1 :
                         sample_size == NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S16 ? 2 : 4;
    unsigned int span = (channels - 1) * container_size + width;
    uint8_t bytes[8];
    assert(span <= sizeof(bytes));
    unsigned int first_count = MIN(span, TARGET_PAGE_SIZE - linear % TARGET_PAGE_SIZE);
    hwaddr first = get_data_ptr(d, apu_reg_r(d, NV_PAPU_VPSGEADDR),
                               0xFFFFFFFF, linear);
    hwaddr second = first + first_count;
    if (first_count < span) {
        second = get_data_ptr(d, apu_reg_r(d, NV_PAPU_VPSGEADDR),
                              0xFFFFFFFF, linear + first_count);
    }
    bool contiguous = second == first + first_count;
    if (!contiguous) {
        cpu_physical_memory_read(first, bytes, first_count);
        cpu_physical_memory_read(second, bytes + first_count, span - first_count);
    }
    for (unsigned int ch = 0; ch < channels; ch++) {
        uint32_t value;
        if (contiguous) {
            hwaddr addr = first + ch * container_size;
            value = width == 1 ? apu_ram_ldub(d, addr) :
                    width == 2 ? apu_ram_lduw(d, addr) : apu_ram_ldl(d, addr);
        } else {
            const uint8_t *p = bytes + ch * container_size;
            value = p[0];
            if (width >= 2) value |= (uint32_t)p[1] << 8;
            if (width == 4) value |= (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        }
        switch (sample_size) {
        case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8: samples[ch] = vp_sample_u8(value); break;
        case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S16: samples[ch] = vp_sample_s16(value); break;
        case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S24: samples[ch] = vp_sample_s24(value); break;
        case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S32: samples[ch] = vp_sample_s32(value); break;
        default: assert(!"Invalid PCM sample size"); samples[ch] = 0; break;
        }
    }
}

static int voice_get_samples(MCPXAPUState *d, uint32_t v, int32_t samples[][2],
                       int num_samples_requested)
{
    assert(v < MCPX_HW_MAX_VOICES);
    bool stereo = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                 NV_PAVS_VOICE_CFG_FMT_STEREO);
    unsigned int channels = stereo ? 2 : 1;
    unsigned int sample_size = voice_get_mask(
        d, v, NV_PAVS_VOICE_CFG_FMT, NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE);
    unsigned int container_sizes[4] = { 1, 2, 0, 4 }; /* B8, B16, ADPCM, B32 */
    unsigned int container_size_index = voice_get_mask(
        d, v, NV_PAVS_VOICE_CFG_FMT, NV_PAVS_VOICE_CFG_FMT_CONTAINER_SIZE);
    unsigned int container_size = container_sizes[container_size_index];
    bool stream = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                 NV_PAVS_VOICE_CFG_FMT_DATA_TYPE);
    bool paused = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                 NV_PAVS_VOICE_PAR_STATE_PAUSED);
    bool loop =
        voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT, NV_PAVS_VOICE_CFG_FMT_LOOP);
    uint32_t ebo = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_NEXT,
                                  NV_PAVS_VOICE_PAR_NEXT_EBO);
    uint32_t cbo = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_OFFSET,
                                  NV_PAVS_VOICE_PAR_OFFSET_CBO);
    uint32_t lbo = voice_get_mask(d, v, NV_PAVS_VOICE_CUR_PSH_SAMPLE,
                                  NV_PAVS_VOICE_CUR_PSH_SAMPLE_LBO);
    uint32_t ba = voice_get_mask(d, v, NV_PAVS_VOICE_CUR_PSL_START,
                                 NV_PAVS_VOICE_CUR_PSL_START_BA);
    unsigned int samples_per_block =
        1 + voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                           NV_PAVS_VOICE_CFG_FMT_SAMPLES_PER_BLOCK);
    bool persist = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                  NV_PAVS_VOICE_CFG_FMT_PERSIST);
    bool multipass = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                    NV_PAVS_VOICE_CFG_FMT_MULTIPASS);

    assert(!multipass); // Multipass is handled before this

    int ssl_index = 0;
    int ssl_seg = 0;
    int page = 0;
    int count = 0;
    int seg_len = 0;
    int seg_cs = 0;
    int seg_spb = 0;
    int seg_s = 0;
    hwaddr segment_offset = 0;
    uint32_t segment_length = 0;
    size_t block_size;

    uint8_t adpcm_block[36 * 2];

    // This is probably cleared when the first sample is played
    // FIXME: How will this behave if CBO > EBO on first play?
    // FIXME: How will this behave if paused?
    voice_set_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                   NV_PAVS_VOICE_PAR_STATE_NEW_VOICE, 0);

    if (paused) {
        return -1;
    }

    if (stream) {
        if (!persist) {
            // FIXME: Confirm. Unsure if this should wait until end of SSL or
            // terminate immediately. Definitely not before end of envelope.
            int eacur = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                       NV_PAVS_VOICE_PAR_STATE_EACUR);
            if (eacur < NV_PAVS_VOICE_PAR_STATE_EFCUR_RELEASE) {
                DPRINTF("Voice %d envelope not in release state (%d) and "
                        "persist is not set. Ending stream now!\n",
                        v, eacur);
                voice_off(d, v);
                return -1;
            }
        }

        DPRINTF("**** STREAMING (%d) ****\n", v);
        assert(!loop);

        ssl_index = d->vp.ssl[v].ssl_index;
        ssl_seg = d->vp.ssl[v].ssl_seg;
        page = d->vp.ssl[v].base[ssl_index] + ssl_seg;
        count = d->vp.ssl[v].count[ssl_index];

        // Check to see if the stream has ended
        if (count == 0) {
            DPRINTF("Stream has ended\n");
            voice_set_mask(d, v, NV_PAVS_VOICE_PAR_OFFSET,
                           NV_PAVS_VOICE_PAR_OFFSET_CBO, 0);
            d->vp.ssl[v].ssl_seg = 0;
            if (!persist) {
                d->vp.ssl[v].ssl_index = 0;
                /* Decoding reads ahead of playback. Keep the voice active
                 * until the resampler has emitted its buffered source. */
                d->vp.filters[v].source_ended = true;
            } else {
                set_notify_status(
                    d, v, MCPX_HW_NOTIFIER_SSLA_DONE + d->vp.ssl[v].ssl_index,
                    NV1BA0_NOTIFICATION_STATUS_DONE_SUCCESS);
            }
            return -1;
        }

        hwaddr addr = apu_reg_r(d, NV_PAPU_VPSSLADDR) + page * 8;
        segment_offset = apu_ram_ldl(d, addr);
        segment_length = apu_ram_ldl(d, addr + 4);
        /* SSL offsets are physical RAM addresses, including address zero. */
        seg_len = (segment_length >> 0) & 0xffff;
        if (!seg_len) {
            /* The guest can start a streaming voice before publishing its
             * SSL entry. Wait as for a paused source and retry next frame;
             * do not consume samples or report stream completion. Offset
             * zero alone cannot identify an unpublished entry. */
            return -1;
        }
        seg_cs = (segment_length >> 16) & 3;
        seg_spb = (segment_length >> 18) & 0x1f;
        seg_s = (segment_length >> 23) & 1;
        assert(seg_cs == container_size_index);
        assert((seg_spb + 1) == samples_per_block);
        assert(seg_s == stereo);
        container_size_index = seg_cs;
        if (seg_cs == NV_PAVS_VOICE_CFG_FMT_CONTAINER_SIZE_ADPCM) {
            sample_size = NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S24;
        }

        ebo = seg_len - 1; // FIXME: Confirm seg_len-1 is last valid sample index

        DPRINTF("Segment: SSL%c[%d]\n", 'A' + ssl_index, ssl_seg);
        DPRINTF("Page: %x\n", page);
        DPRINTF("Count: %d\n", count);
        DPRINTF("Segment offset: 0x%" HWADDR_PRIx "\n", segment_offset);
        DPRINTF("Segment length: %x\n", segment_length);
        DPRINTF("...len = 0x%x\n", seg_len);
        DPRINTF("...cs  = %d (%s)\n", seg_cs, container_size_str[seg_cs]);
        DPRINTF("...spb = %d\n", seg_spb);
        DPRINTF("...s   = %d (%s)\n", seg_s, seg_s ? "stereo" : "mono");
    } else {
        DPRINTF("**** BUFFER (%d) ****\n", v);
    }

    bool adpcm =
        (container_size_index == NV_PAVS_VOICE_CFG_FMT_CONTAINER_SIZE_ADPCM);

    if (adpcm) {
        block_size = 36;
        DPRINTF("ADPCM:\n");
    } else {
        assert(container_size_index < 4);
        assert(sample_size < 4);
        block_size = container_size;
        DPRINTF("PCM:\n");
        DPRINTF("  Container Size: %s\n",
                container_size_str[container_size_index]);
        DPRINTF("  Sample Size: %s\n", sample_size_str[sample_size]);
    }

    DPRINTF("CBO=%d EBO=%d\n", cbo, ebo);

    block_size *= samples_per_block;

    /* DOGE (not upstream): SEGABOOT's jingle (a 3 s 8-bit stereo buffer at
     * 22050 Hz, ebo 66149) is recognised by the hash of its first 4 KB when
     * a voice starts it, and the voice then plays the embedded rendition
     * instead. Guest memory is never written. Each voice keeps the buffer it
     * recognised (the dispatch lock serialises the frames that set and read
     * it), so a sound from another buffer or in another format plays as it
     * is, after a reset too. */
    static struct {
        bool match;
        uint32_t ba;
    } jingle_voice[MCPX_HW_MAX_VOICES];
    bool jingle = xemu_doge_mode() && !stream && !adpcm && stereo &&
                  ebo == 66149 &&
                  sample_size == NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8 &&
                  container_size == 1;
    if (jingle && cbo == 0) {
        jingle_voice[v].match =
            voice_jingle_hash(d, ba) == 0x2bb1bd72102025aaULL;
        jingle_voice[v].ba = ba;
        if (jingle_voice[v].match) {
            fprintf(stderr, "apu: SEGABOOT jingle replaced\n");
        }
    }
    jingle = jingle && jingle_voice[v].match && jingle_voice[v].ba == ba;
    uint32_t cbo_start = cbo;

    // FIXME: Restructure this loop
    int sample_count = 0;
    for (; (sample_count < num_samples_requested) && (cbo <= ebo);
         sample_count++, cbo++) {
        if (adpcm) {
            unsigned int block_index = cbo / ADPCM_SAMPLES_PER_BLOCK;
            unsigned int block_position = cbo % ADPCM_SAMPLES_PER_BLOCK;
            unsigned run = MIN((unsigned)(num_samples_requested - sample_count),
                                 MIN(64 - block_position, ebo - cbo + 1));
            if (block_size == 36 * channels) {
                uint32_t linear_addr = block_index * block_size;
                const uint8_t *encoded;
                if (stream) {
                    hwaddr addr = segment_offset + linear_addr;
                    int max_seg_byte = (seg_len >> 6) * block_size;
                    assert(linear_addr + block_size <= max_seg_byte);
                    vp_ram_guard(d,addr,block_size);
                    encoded = &d->ram_ptr[addr];
                } else {
                    linear_addr += ba;
                    hwaddr addr = get_data_ptr(d, apu_reg_r(d, NV_PAPU_VPSGEADDR),
                                               0xFFFFFFFF, linear_addr);
                    size_t available = TARGET_PAGE_SIZE -
                                       linear_addr % TARGET_PAGE_SIZE;
                    if (block_size <= available && d->ram_ptr &&
                        addr + block_size <= memory_region_size(d->ram)) {
                        vp_ram_guard(d,addr,block_size);
                        encoded = &d->ram_ptr[addr];
                    } else {
                        /* SGE pages need not be adjacent in guest RAM.
                         * Gather split blocks, keeping the address-space
                         * fallback for spans outside the direct RAM map. */
                        size_t copied = 0;
                        while (copied < block_size) {
                            size_t bytes = MIN(block_size - copied, available);
                            cpu_physical_memory_read(addr, adpcm_block + copied,
                                                     bytes);
                            copied += bytes;
                            if (copied < block_size) {
                                addr = get_data_ptr(d, apu_reg_r(d, NV_PAPU_VPSGEADDR),
                                                    0xFFFFFFFF,
                                                    linear_addr + copied);
                                available = TARGET_PAGE_SIZE;
                            }
                        }
                        encoded = adpcm_block;
                    }
                }
                /* Decode the needed window directly into the caller's VP
                 * samples. Invalid headers produce only this window's silence. */
                if (!adpcm_decode_window(&samples[sample_count], encoded,
                                          block_size, channels,
                                          block_position, run)) {
                    memset(&samples[sample_count], 0,
                           run * sizeof(samples[0]));
                }
            } else {
                /* Unsupported block/channel layouts must not overrun the
                 * fixed gather buffer or synthesize predictor state. */
                memset(&samples[sample_count], 0, run * sizeof(samples[0]));
            }
            sample_count += run - 1;
            cbo += run - 1;
        } else {
            hwaddr addr;
            if (stream) {
                addr = segment_offset + cbo * block_size;
            } else {
                uint32_t linear_addr = ba + cbo * block_size;
                unsigned int width = sample_size == NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8 ? 1 :
                                     sample_size == NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S16 ? 2 : 4;
                unsigned int span = (channels - 1) * container_size + width;
                if (span > TARGET_PAGE_SIZE - linear_addr % TARGET_PAGE_SIZE) {
                    voice_pcm_sge_frame(d, linear_addr, sample_size,
                                        container_size, channels, samples[sample_count]);
                    if (!stereo) samples[sample_count][1] = samples[sample_count][0];
                    continue;
                }
                addr = get_data_ptr(d, apu_reg_r(d, NV_PAPU_VPSGEADDR), 0xFFFFFFFF,
                                    linear_addr);
            }

            for (unsigned int channel = 0; channel < channels; channel++) {
                uint32_t ival;
                int32_t sval;
                switch (sample_size) {
                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_U8:
                    ival = apu_ram_ldub(d, addr);
                    sval = vp_sample_u8(ival & 0xff);
                    break;
                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S16:
                    ival = apu_ram_lduw(d, addr);
                    sval = vp_sample_s16(ival & 0xffff);
                    break;
                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S24:
                    ival = apu_ram_ldl(d, addr);
                    sval = vp_sample_s24(ival);
                    break;
                case NV_PAVS_VOICE_CFG_FMT_SAMPLE_SIZE_S32:
                    ival = apu_ram_ldl(d, addr);
                    sval = vp_sample_s32(ival);
                    break;
                default:
                    assert(!"Invalid sample size for NV_PAYS_VOICE_CFG_FMT");
                    sval = 0;
                    break;
                }
                samples[sample_count][channel] = sval;
                addr += container_size;
            }
        }

        if (!stereo && !adpcm) {
            samples[sample_count][1] = samples[sample_count][0];
        }
    }

    if (jingle) {
        for (int i = 0; i < sample_count; i++) {
            size_t k = ((size_t)cbo_start + i) * 2;
            if (k + 1 < segaboot_jingle_size) {
                samples[i][0] = vp_sample_u8(segaboot_jingle_data[k]);
                samples[i][1] = vp_sample_u8(segaboot_jingle_data[k + 1]);
            }
        }
    }

    if (cbo > ebo) {
        if (stream) {
            d->vp.ssl[v].ssl_seg += 1;
            cbo = 0;
            if (d->vp.ssl[v].ssl_seg < d->vp.ssl[v].count[ssl_index]) {
                DPRINTF("SSL%c[%d]\n", 'A' + ssl_index, d->vp.ssl[v].ssl_seg);
            } else {
                int next_index = (ssl_index + 1) % 2;
                DPRINTF("SSL%c\n", 'A' + next_index);
                d->vp.ssl[v].ssl_index = next_index;
                d->vp.ssl[v].ssl_seg = 0;
                set_notify_status(d, v, MCPX_HW_NOTIFIER_SSLA_DONE + ssl_index,
                                  NV1BA0_NOTIFICATION_STATUS_DONE_SUCCESS);
            }
        } else {
            if (loop) {
                cbo = lbo;
            } else {
                cbo = ebo;
                d->vp.filters[v].source_ended = true;
                DPRINTF("end of buffer!\n");
            }
        }
    }

    voice_set_mask(d, v, NV_PAVS_VOICE_PAR_OFFSET,
                   NV_PAVS_VOICE_PAR_OFFSET_CBO, cbo);
    return sample_count;
}

/* The next frame of the voice's samples, into filter->resample_buf: as
 * many as the voice has, silence for the rest, so the pitch's position
 * always has samples to go on */
static void voice_resample_fetch(MCPXAPUState *d, MCPXAPUVoiceFilter *filter)
{
    uint16_t v = filter->voice;
    assert(v < MCPX_HW_MAX_VOICES);

    int sample_count = 0;
    while (sample_count < NUM_SAMPLES_PER_FRAME) {
        int active = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                    NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE);
        if (!active || filter->source_ended) {
            break;
        }
        int count = voice_get_samples(
            d, v, &filter->resample_buf[sample_count],
            NUM_SAMPLES_PER_FRAME - sample_count);
        if (count <= 0) {
            break;
        }
        sample_count += count;
    }

    if (sample_count < NUM_SAMPLES_PER_FRAME) {
        memset(&filter->resample_buf[sample_count], 0,
               (NUM_SAMPLES_PER_FRAME - sample_count) * sizeof(filter->resample_buf[0]));
    }
    filter->resample_len = NUM_SAMPLES_PER_FRAME;
    filter->resample_pos = 0;
    filter->resample_valid = sample_count;
}

/* Prime five source samples: three zeros before the first sample and
 * four lookahead samples place the first output at logical history[3]. */
static void voice_resample_reset(MCPXAPUVoiceFilter *filter)
{
    filter->resample_len = 0;
    filter->resample_pos = 0;
    filter->resample_valid = 0;
    /* The reset history contains padding only. An empty finite stream
     * must not wait several low-pitch frames for an already empty window. */
    filter->resample_zeros = 8;
    filter->source_ended = false;
    memset(filter->resample_hist, 0, sizeof(filter->resample_hist));
    filter->resample_head = 0;
    filter->resample_phase = 5u << 16;
}

/* The measured eight-point Lagrange kernel is lagrange_rows (vpmath.h):
 * weights in 1/65536. Half-sample pairs are 1225,-245,49,-5 / 2048.
 * Interpolating between 1/256-sample rows is an assumption inherited from
 * the source PR. */

/* A frame's pitch, in 1/512 of the register's 1/4096 octave (exact: the
 * envelope and LFO swings have no finer steps), and its ramp from the last
 * frame's */
typedef struct VoicePitchRamp {
    int64_t from;
    int64_t delta;
    uint32_t fixed_step;
} VoicePitchRamp;

/* Keep exact log-pitch endpoints; steady frames reuse their source step.
 * Ramping computes its step on demand, not into a 32-element scratch array. */
static VoicePitchRamp voice_pitch_ramp(MCPXAPUVoiceFilter *filter, int64_t target)
{
    int64_t from = filter->pitched ? filter->pitch : target;
    VoicePitchRamp ramp = {
        .from = from,
        .delta = target - from,
        .fixed_step = 0,
    };
    if (from == target) {
        ramp.fixed_step = filter->pitched && filter->pitch_step ?
                          filter->pitch_step :
                          vp_pitch_step(target * NUM_SAMPLES_PER_FRAME);
    }
    /* Zero also represents an uncached step. A legitimately zero step
     * can be recomputed without changing its quantized result. */
    filter->pitch_step = ramp.fixed_step;
    filter->pitch = target;
    filter->pitched = true;
    return ramp;
}

/* The ramp's step at a sample: sample/32 of the way, exact in 1/2^14 */
static uint32_t voice_pitch_step(const VoicePitchRamp *ramp, unsigned int sample)
{
    if (ramp->delta == 0) {
        return ramp->fixed_step;
    }
    return vp_pitch_step(ramp->from * NUM_SAMPLES_PER_FRAME +
                         ramp->delta * sample);
}

static int voice_resample(MCPXAPUState *d, uint16_t v, int32_t samples[][2],
                          int requested_num, const VoicePitchRamp *pitch,
                          unsigned int sample_offset)
{
    assert(v < MCPX_HW_MAX_VOICES);
    MCPXAPUVoiceFilter *filter = &d->vp.filters[v];
    int32_t (*history)[2] = filter->resample_hist;
    unsigned int head = filter->resample_head;
    filter->voice = v;

    for (int n = 0; n < requested_num; n++) {
        while (filter->resample_phase >= 0x10000) {
            if (filter->resample_pos == filter->resample_len) {
                voice_resample_fetch(d, filter);
            }
            /* Retain only the new pair; never shift the other seven. */
            history[head][0] = filter->resample_buf[filter->resample_pos][0];
            history[head][1] = filter->resample_buf[filter->resample_pos][1];
            if (filter->resample_pos < filter->resample_valid) {
                filter->resample_zeros = 0;
            } else if (filter->resample_zeros < 8) {
                filter->resample_zeros++;
            }
            filter->resample_pos++;
            head = (head + 1) & 7;
            filter->resample_phase -= 0x10000;
            if (filter->source_ended && filter->resample_zeros == 8) {
                break;
            }
        }
        if (filter->source_ended && filter->resample_zeros == 8) {
            /* No source can contribute to any of the eight taps now.
             * Finish this mix frame before publishing natural completion. */
            memset(&samples[n], 0, (requested_num - n) * sizeof(samples[0]));
            filter->resample_head = head;
            return requested_num;
        }
        uint32_t fraction = filter->resample_phase;
        if (fraction == 0) {
            /* Integer positions need no kernel evaluation. */
            samples[n][0] = history[(head + 3) & 7][0];
            samples[n][1] = history[(head + 3) & 7][1];
        } else {
            const int32_t *lo = lagrange_rows[fraction >> 8];
            const int32_t *hi = lagrange_rows[(fraction >> 8) + 1];
            int32_t alpha = fraction & 0xFF;
            int64_t left = 0, right = 0;
            /* Exact: the weight between the two rows in 1/2^24, the sum
             * in 1/2^24 of a sample step, rounded half up once. Fixed tap
             * offsets expose the circular loads without duplicating the
             * history window. */
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 8
#pragma GCC unroll 8
#endif
            for (int k = 0; k < 8; k++) {
                int64_t weight = lo[k] * 256 + (hi[k] - lo[k]) * alpha;
                unsigned int slot = (head + k) & 7;
                left += weight * history[slot][0];
                right += weight * history[slot][1];
            }
            samples[n][0] = (int32_t)((left + (1 << 23)) >> 24);
            samples[n][1] = (int32_t)((right + (1 << 23)) >> 24);
        }
        filter->resample_phase += voice_pitch_step(pitch, sample_offset + n);
    }
    filter->resample_head = head;
    return requested_num;
}

static int peek_ahead_multipass_bin(MCPXAPUState *d, uint16_t v,
                                    uint16_t *dst_voice)
{
    bool first = true;
    uint16_t start = v;

    /* This monitor-only scan must be as bounded as voice-list traversal. */
    for (unsigned visited = 0;
         v < MCPX_HW_MAX_VOICES && visited < MCPX_HW_MAX_VOICES; visited++) {
        bool multipass = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                        NV_PAVS_VOICE_CFG_FMT_MULTIPASS);
        if (multipass) {
            if (first) {
                break;
            }

            *dst_voice = v;
            int mp_bin = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                        NV_PAVS_VOICE_CFG_FMT_MULTIPASS_BIN);
            return mp_bin;
        }

        v = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_PITCH_LINK,
                           NV_PAVS_VOICE_TAR_PITCH_LINK_NEXT_VOICE_HANDLE);
        if (v == start) {
            break;
        }
        first = false;
    }

    *dst_voice = 0xFFFF;
    return -1;
}

static void get_multipass_samples(MCPXAPUState *d,
                                  int64_t mixbins[][NUM_SAMPLES_PER_FRAME],
                                  uint16_t v, int32_t samples[][2])
{
    // DirectSound sets bin to 31, but hardware would allow other bins
    int mp_bin = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                NV_PAVS_VOICE_CFG_FMT_MULTIPASS_BIN);

    /* The bin is read as 24-bit samples and scaled up by 2^(format headroom),
     * undoing the bin headroom its voices were mixed with (measured). */
    int headroom = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                  NV_PAVS_VOICE_CFG_FMT_HEADROOM);
    for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
        samples[i][0] = vp_mix_to_24(mixbins[mp_bin][i]) * (1 << headroom);
        samples[i][1] = samples[i][0];
    }

    // DirectSound sets clear mix to true
    bool clear_mix = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                    NV_PAVS_VOICE_CFG_FMT_CLEAR_MIX);
    if (clear_mix) {
        memset(&mixbins[mp_bin][0], 0, sizeof(mixbins[0]));
    }
}

static void voice_process(MCPXAPUState *d,
                          int64_t mixbins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME],
                          int64_t sample_buf[NUM_SAMPLES_PER_FRAME][2],
                          uint16_t v, int voice_list)
{
    assert(v < MCPX_HW_MAX_VOICES);
    bool stereo = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                 NV_PAVS_VOICE_CFG_FMT_STEREO);
    /* Decode the source in its stored format, but 3D voices play channel
     * zero alone. Select it at each consumer instead of duplicating it. */
    bool three_d = v < MCPX_HW_MAX_3D_VOICES;
    unsigned int channels = !three_d && stereo ? 2 : 1;
    bool paused = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                 NV_PAVS_VOICE_PAR_STATE_PAUSED);

    if (paused) {
        return;
    }

    uint32_t ef_units = voice_step_envelope(
        d, v, NV_PAVS_VOICE_CFG_ENV1, NV_PAVS_VOICE_CFG_ENVF,
        NV_PAVS_VOICE_CFG_MISC, NV_PAVS_VOICE_CFG_MISC_EF_RELEASERATE,
        NV_PAVS_VOICE_PAR_NEXT, NV_PAVS_VOICE_PAR_NEXT_EFLVL,
        NV_PAVS_VOICE_CUR_ECNT_EFCOUNT, NV_PAVS_VOICE_PAR_STATE_EFCUR);
    assert(ef_units <= 2048);
    int16_t p = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_PITCH_LINK,
                               NV_PAVS_VOICE_TAR_PITCH_LINK_PITCH);
    int8_t ps = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_ENV0,
                               NV_PAVS_VOICE_CFG_ENV0_EF_PITCHSCALE);
    int32_t lfo_att, lfo_pitch9, lfo_cutoff64;
    voice_step_lfos(d, v, &lfo_att, &lfo_pitch9, &lfo_cutoff64);
    /* p + ps * 32 * EF + LFOs, in 1/512 (exact) */
    int64_t pitch = (int64_t)p * 512 + ps * (int32_t)ef_units * 8 + lfo_pitch9;

    uint32_t level = voice_step_envelope(
        d, v, NV_PAVS_VOICE_CFG_ENV0, NV_PAVS_VOICE_CFG_ENVA,
        NV_PAVS_VOICE_TAR_LFO_ENV, NV_PAVS_VOICE_TAR_LFO_ENV_EA_RELEASERATE,
        NV_PAVS_VOICE_PAR_OFFSET, NV_PAVS_VOICE_PAR_OFFSET_EALVL,
        NV_PAVS_VOICE_CUR_ECNT_EACOUNT, NV_PAVS_VOICE_PAR_STATE_EACUR);
    assert(level <= 2048);

    int32_t samples[NUM_SAMPLES_PER_FRAME][2] = { 0 };

    bool multipass = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                    NV_PAVS_VOICE_CFG_FMT_MULTIPASS);

    if (multipass) {
        /* Keep the previous-frame target current across format switches,
         * without calculating source steps for a multipass voice. */
        d->vp.filters[v].pitch = pitch;
        d->vp.filters[v].pitched = true;
        d->vp.filters[v].pitch_step = 0;
        get_multipass_samples(d, mixbins, v, samples);
    } else {
        /* Ramp the combined register/envelope/LFO pitch in log space.
         * Multipass voices do not consume or resample source data. */
        VoicePitchRamp pitch_ramp = voice_pitch_ramp(&d->vp.filters[v], pitch);
        for (int sample_count = 0; sample_count < NUM_SAMPLES_PER_FRAME;) {
            int active = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                        NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE);
            if (!active) {
                return;
            }
            int count =
                voice_resample(d, v, &samples[sample_count],
                               NUM_SAMPLES_PER_FRAME - sample_count,
                               &pitch_ramp, sample_count);
            if (count < 0) {
                break;
            }
            sample_count += count;
        }
    }

    int active = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE);
    if (!active) {
        return;
    }

    bool source_finished = !multipass && d->vp.filters[v].source_ended &&
                           d->vp.filters[v].resample_zeros == 8;

    int bin[8];
    bin[0] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V0BIN);
    bin[1] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V1BIN);
    bin[2] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V2BIN);
    bin[3] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V3BIN);
    bin[4] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V4BIN);
    bin[5] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V5BIN);
    bin[6] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                            NV_PAVS_VOICE_CFG_FMT_V6BIN);
    bin[7] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                            NV_PAVS_VOICE_CFG_FMT_V7BIN);

    if (v < MCPX_HW_MAX_3D_VOICES) {
        bin[0] = d->vp.hrtf_submix[0];
        bin[1] = d->vp.hrtf_submix[1];
        bin[2] = d->vp.hrtf_submix[2];
        bin[3] = d->vp.hrtf_submix[3];
    }

    uint16_t vol[8];
    vol[0] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLA,
                            NV_PAVS_VOICE_TAR_VOLA_VOLUME0);
    vol[1] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLA,
                            NV_PAVS_VOICE_TAR_VOLA_VOLUME1);
    vol[2] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLB,
                            NV_PAVS_VOICE_TAR_VOLB_VOLUME2);
    vol[3] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLB,
                            NV_PAVS_VOICE_TAR_VOLB_VOLUME3);
    vol[4] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLC,
                            NV_PAVS_VOICE_TAR_VOLC_VOLUME4);
    vol[5] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLC,
                            NV_PAVS_VOICE_TAR_VOLC_VOLUME5);

    vol[6] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLC,
                            NV_PAVS_VOICE_TAR_VOLC_VOLUME6_B11_8) << 8;
    vol[6] |= voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLB,
                             NV_PAVS_VOICE_TAR_VOLB_VOLUME6_B7_4) << 4;
    vol[6] |= voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLA,
                             NV_PAVS_VOICE_TAR_VOLA_VOLUME6_B3_0);
    vol[7] = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLC,
                            NV_PAVS_VOICE_TAR_VOLC_VOLUME7_B11_8) << 8;
    vol[7] |= voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLB,
                             NV_PAVS_VOICE_TAR_VOLB_VOLUME7_B7_4) << 4;
    vol[7] |= voice_get_mask(d, v, NV_PAVS_VOICE_TAR_VOLA,
                             NV_PAVS_VOICE_TAR_VOLA_VOLUME7_B3_0);

    // FIXME: If phase negations means to flip the signal upside down
    //        we should modify volume of bin6 and bin7 here.

    int fmode = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_MISC,
                               NV_PAVS_VOICE_CFG_MISC_FMODE);

    uint16_t hrtf_handle = HRTF_NULL_HANDLE;
    if (three_d) {
        hrtf_handle = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_HRTF_TARGET,
                                     NV_PAVS_VOICE_CFG_HRTF_TARGET_HANDLE);
    }
    bool spatial = three_d && hrtf_handle != HRTF_NULL_HANDLE;

    // FIXME: Move to function
    bool lpf = false;
    bool peq = false;
    if (spatial) {
        /* 1:DLS2+I3DL2 2:ParaEQ+I3DL2 3:I3DL2 */
        lpf = (fmode == 1);
        peq = (fmode == 2);
    } else {
        /* 0:Bypass 1:DLS2 2:ParaEQ 3(Mono):DLS2+ParaEQ 3(Stereo):Bypass */
        /* A null HRTF handle uses 2D filter selection on the mono source. */
        lpf = channels == 2 ? (fmode == 1) : (fmode & 1);
        peq = channels == 2 ? (fmode == 2) : (fmode >= 2);
    }
    /* the cutoff's envelope and LFO bend, fc_scale * 256 * EF + LFO, in
     * 1/64 of the cutoff register's unit (exact) */
    int32_t fc_bend64 = 0;
    if (lpf || peq) {
        int8_t fc_scale = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_ENV1,
                                         NV_PAVS_VOICE_CFG_ENV1_EF_FCSCALE);
        fc_bend64 = fc_scale * (int32_t)ef_units * 8 + lfo_cutoff64;
    }
    if (lpf) {
        /* Keep both 2D filter histories warm for stereo format changes;
         * a 3D voice can only consume channel zero. */
        unsigned int filter_channels = three_d ? 1 : 2;
        int32_t fc = 0, q = 0;
        for (unsigned int ch = 0; ch < filter_channels; ch++) {
            /* Mono 2D histories share parameters, not state. Avoid fetching
             * and exponentiating their identical coefficients twice. */
            if (ch < channels) {
                uint32_t c = voice_get_mask(d, v,
                    NV_PAVS_VOICE_TAR_FCA + ch * 4, 0xFFFFFFFF);
                fc = filter_coefficient((int16_t)c * 64 + fc_bend64);
                q = c >> 16; /* 1/32768 */
            }
            sv_filter *filter = &d->vp.filters[v].svf[ch];
            int32_t from = d->vp.filters[v].dls2_set ? filter->f : fc;
            setup_svf(filter, fc, q, F_LP);
            /* The cutoff ramps from the last frame's: i/32 of the way is
             * exact in 1/2^21. The frame's target is the next start. */
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                int64_t f21 = (int64_t)from * NUM_SAMPLES_PER_FRAME +
                              (int64_t)(fc - from) * i;
                samples[i][ch] = run_svf(filter, samples[i][ch], f21);
            }
        }
    }
    d->vp.filters[v].dls2_set = lpf;

    /* ParaEQ: x + gain * damping * band, with gain signed in 1/8192.
     * Spatial voices use FCA, mono 2D/null-handle voices FCB, stereo
     * voices FCA/FCB. Process in place and retain separate filter history. */
    if (peq) {
        unsigned int q = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_MISC,
                                        NV_PAVS_VOICE_CFG_MISC_PARAEQ_Q);
        /* damping 2^-q; the gain, in 1/8192, times it: 1/2^(13 + q) */
        const int64_t input_scale = (int64_t)1 << (13 + q);
        int32_t fc = 0, gain = 0;
        unsigned int filter_channels = three_d ? 1 : 2;
        for (unsigned int ch = 0; ch < filter_channels; ch++) {
            if (ch < channels) {
                hwaddr reg = spatial ? NV_PAVS_VOICE_TAR_FCA :
                    channels == 2 ? NV_PAVS_VOICE_TAR_FCA + ch * 4 :
                                    NV_PAVS_VOICE_TAR_FCB;
                uint32_t c = voice_get_mask(d, v, reg, 0xFFFFFFFF);
                fc = filter_coefficient((int16_t)c * 64 + fc_bend64);
                gain = (int16_t)(c >> 16);
            }
            sv_filter *filter = &d->vp.filters[v].peq[ch];
            int32_t from = d->vp.filters[v].peq_set ? filter->f : fc;
            setup_svf(filter, fc, 32768 >> q, F_BP);
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                int32_t x = samples[i][ch];
                int64_t f21 = (int64_t)from * NUM_SAMPLES_PER_FRAME +
                              (int64_t)(fc - from) * i;
                int64_t band = run_svf(filter, x, f21);
                samples[i][ch] = svf_round((int64_t)x * input_scale +
                                           gain * band, 13 + q);
            }
        }
    }
    d->vp.filters[v].peq_set = peq;

    /* Spatial playback has discarded source channel one. Reuse that slot
     * for room output; channel zero is the direct path consumed by HRTF.
     * No room frame allocation, copy or mono duplication is needed. */
    bool i3dl2 = spatial && fmode != 0;
    if (i3dl2) {
        uint32_t fcb = voice_get_mask(d, v, NV_PAVS_VOICE_TAR_FCB, 0xFFFFFFFF);
        int64_t a_direct = fcb & 0xFFFF; /* 1/65536 */
        int64_t a_room = fcb >> 16;
        int32_t *state = d->vp.filters[v].i3dl2;
        for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
            int64_t x = samples[i][0];
            state[0] = svf_round(x * 65536 + (state[0] - x) * a_direct, 16);
            state[1] = svf_round(x * 65536 + (state[1] - x) * a_room, 16);
            samples[i][0] = state[0];
            samples[i][1] = state[1];
        }
    }

    /* Keep the dry frame intact for routes 4-7. The bypass borrows that
     * frame directly; only convolution needs separate left/right output. */
    int32_t ears[NUM_SAMPLES_PER_FRAME][2];
    const int32_t (*ear_samples)[2] = (const int32_t (*)[2])samples;
    bool filtered = spatial && g_config.audio.hrtf;
    if (filtered) {
        /* Read every frame so entry edits and handle changes take effect
         * without another SET_VOICE_TAR_HRTF command. */
        assert(hrtf_handle < HRTF_ENTRY_COUNT);
        /* Guest execution resumes only after the VP workers join. Borrow
         * this entry for the call; the filter owns only its previous frame. */
        hrtf_filter_process(&d->vp.filters[v].hrtf,
                            (const int32_t (*)[2])samples, ears,
                            (const int32_t (*)[HRTF_NUM_TAPS])
                                d->vp.hrtf.entries[hrtf_handle].hrir,
                            d->vp.hrtf.entries[hrtf_handle].itd);
        ear_samples = (const int32_t (*)[2])ears;
    }

    /* Gains are integer 1/16384 units. Keep only 16 bytes of previous
     * gain metadata for the VP monitor, not a second sample frame. */
    MCPXAPUVoiceFilter *filter = &d->vp.filters[v];
    uint16_t previous_gain[8];
    bool monitor = d->monitor.point == MCPX_APU_DEBUG_MON_VP;
    for (int b = 0; b < 8; b++) {
        uint32_t from = filter->gains ? filter->route_gain[b] : 0;
        if (monitor) {
            previous_gain[b] = from;
        }
        if (three_d && b < 4 && !spatial) {
            filter->route_gain[b] = 0;
            continue;
        }
        /* Routes 0-1 are left, 2-3 right. Bin headroom applies to all
         * routes; SET_HRTF_HEADROOM has no measured hardware effect. */
        /* Explicitly muted sends stay muted even on a negative LFO swing. */
        uint32_t to = vol[b] == 0xFFF ? 0 :
            (attenuation_gain(vol[b] + lfo_att) * level) >> 11;
        filter->route_gain[b] = to;
        if (from == 0 && to == 0) {
            continue;
        }
        /* gain / (16384 << headroom), in mix steps (sample.h): exact */
        int scale = 7 - d->vp.submix_headroom[bin[b]];
        int32_t ramp = from * NUM_SAMPLES_PER_FRAME;
        int32_t delta = (int32_t)to - (int32_t)from;
        const int32_t (*source)[2] = three_d && b < 4 ?
            ear_samples : (const int32_t (*)[2])samples;
        unsigned int channel = three_d && b < 4 ?
            (filtered ? b / 2u : 0u) :
            i3dl2 && (b == 5 || b == 7) ? 1u : b % channels;
        for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
            /* The numerator remains nonnegative between nonnegative
             * endpoints. Its shift gives exact floor rounding, both ways. */
            int64_t g = (int64_t)(ramp >> 5) << scale;
            mixbins[bin[b]][i] += g * source[i][channel];
            ramp += delta;
        }
    }
    filter->gains = true;

    if (monitor) {
        /* For VP mon, simply mix all voices together here, selecting the
         * maximal volume used for any given mixbin as the overall volume for
         * this voice.
         *
         * If the current voice belongs to a multipass sub-voice group we must
         * skip it here to avoid mixing it in twice because the sub-voices are
         * mixed into the multipass bin and that sub-mix will be mixed in here
         * later when the destination (i.e. second pass) voice is processed.
         * TODO: Are the 2D, 3D and MP voice lists merely a DirectSound
         *       convention? Perhaps hardware doesn't care if e.g. a multipass
         *       voice is in the 2D or 3D list. On the other hand, MON_VP is
         *       not how the hardware works anyway so not much point worrying
         *       about precise emulation here. DirectSound compatibility is
         *       enough.
         */
        int mp_bin = -1;
        uint16_t mp_dst_voice = 0xFFFF;
        if (voice_list == NV1BA0_PIO_SET_ANTECEDENT_VOICE_LIST_MP_TOP - 1) {
            mp_bin = peek_ahead_multipass_bin(d, v, &mp_dst_voice);
        }

        /* DSP-off audio uses this monitor: ramp it too. Compare gains at
         * a common headroom of seven. */
        uint32_t constant_best = 0;
        bool ramping = false;
        for (int b = 0; b < 8; b++) {
            if ((three_d && b < 4 && !spatial) || bin[b] == mp_bin) {
                continue;
            }
            if (previous_gain[b] != filter->route_gain[b]) {
                ramping = true;
                break;
            }
            constant_best = MAX(constant_best,
                (uint32_t)filter->route_gain[b] <<
                    (7 - d->vp.submix_headroom[bin[b]]));
        }
        /* Stable eligible routes share one maximum for all 32 samples. */
        if (!ramping) {
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                sample_buf[i][0] += (int64_t)constant_best * ear_samples[i][0];
                sample_buf[i][1] += (int64_t)constant_best *
                                    ear_samples[i][filtered ? 1 : channels - 1];
            }
        } else {
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                uint32_t best = 0;
                for (int b = 0; b < 8; b++) {
                    if ((three_d && b < 4 && !spatial) ||
                        bin[b] == mp_bin) {
                        continue;
                    }
                    uint32_t gain = ((32 - i) * previous_gain[b] +
                                     i * filter->route_gain[b]) >> 5;
                    gain <<= 7 - d->vp.submix_headroom[bin[b]];
                    best = MAX(best, gain);
                }
                /* best / 2^21 of a sample: the mix's own steps (sample.h) */
                sample_buf[i][0] += (int64_t)best * ear_samples[i][0];
                sample_buf[i][1] += (int64_t)best *
                                    ear_samples[i][filtered ? 1 : channels - 1];
            }
        }
    }

    if (source_finished) {
        voice_off(d, v);
    }
}

static void get_voice_bin_src_dst(MCPXAPUState *d, int v,
                                  uint32_t *src, uint32_t *dst, uint32_t *clr)
{
    uint32_t src_v = 0;
    uint32_t dst_v = 0;
    uint32_t clr_v = 0;

    bool multipass = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                    NV_PAVS_VOICE_CFG_FMT_MULTIPASS);
    if (multipass) {
        int mp_bin = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                    NV_PAVS_VOICE_CFG_FMT_MULTIPASS_BIN);
        bool clear_mix = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                                        NV_PAVS_VOICE_CFG_FMT_CLEAR_MIX);
        src_v |= (1u << mp_bin);
        if (clear_mix) {
            clr_v |= (1u << mp_bin);
        }
    }

    int bin[8];
    if (v < MCPX_HW_MAX_3D_VOICES) {
        bin[0] = d->vp.hrtf_submix[0];
        bin[1] = d->vp.hrtf_submix[1];
        bin[2] = d->vp.hrtf_submix[2];
        bin[3] = d->vp.hrtf_submix[3];
    } else {
        bin[0] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                                NV_PAVS_VOICE_CFG_VBIN_V0BIN);
        bin[1] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                                NV_PAVS_VOICE_CFG_VBIN_V1BIN);
        bin[2] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                                NV_PAVS_VOICE_CFG_VBIN_V2BIN);
        bin[3] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                                NV_PAVS_VOICE_CFG_VBIN_V3BIN);
    }
    bin[4] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V4BIN);
    bin[5] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_VBIN,
                            NV_PAVS_VOICE_CFG_VBIN_V5BIN);
    bin[6] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                            NV_PAVS_VOICE_CFG_FMT_V6BIN);
    bin[7] = voice_get_mask(d, v, NV_PAVS_VOICE_CFG_FMT,
                            NV_PAVS_VOICE_CFG_FMT_V7BIN);

    for (int i = 0; i < 8; i++) {
        dst_v |= 1u << bin[i];
    }

    if (src) {
        *src = src_v;
    }
    if (dst) {
        *dst = dst_v;
    }
    if (clr) {
        *clr = clr_v;
    }
}

/* Process a worker's queue into the buffers owned by its executing thread. */
/* A unit of this frame's voices, or -1: none left, or the frame is no
 * longer the one asked for */
static int voice_work_claim(VoiceWorkDispatch *vwd, int gen)
{
    for (;;) {
        int v = retro_atomic_load_acquire_int(&vwd->claim);
        int unit = v & 0xFFFF;

        if ((v >> 16) != gen ||
            unit >= retro_atomic_load_relaxed_int(&vwd->claim_limit)) {
            return -1;
        }
        if (retro_atomic_cas_int(&vwd->claim, v, v + 1)) {
            return unit;
        }
    }
}

static void voice_work_unit(MCPXAPUState *d, VoiceWorkDispatch *vwd, int unit,
                            int64_t mixbins[][NUM_SAMPLES_PER_FRAME],
                            int64_t sample_buf[][2])
{
    const VoiceWorkUnit *u = &vwd->units[unit];

    for (int i = u->start; i < u->start + u->count; i++) {
        voice_process(d, mixbins, sample_buf,
                      vwd->queue[i].voice, vwd->queue[i].list);
    }
}

static void voice_worker_thread(void *arg)
{
    VoiceWorker *self = arg;
    MCPXAPUState *d = self->apu;
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;

    rcu_register_thread();
    lr_dsp_vp_worker(true);
    for (;;) {
        int gen = retro_atomic_load_acquire_int(&self->generation);
        if (gen == self->seen_generation) {
            int key = retro_eventcount_prepare_wait(&self->wake);
            gen = retro_atomic_load_acquire_int(&self->generation);
            if (gen == self->seen_generation) {
                retro_eventcount_commit_wait(&self->wake, key);
                continue;
            }
            retro_eventcount_cancel_wait(&self->wake);
        }
        self->seen_generation = gen;
        if (retro_atomic_load_acquire_int(&vwd->should_exit)) {
            break;
        }
        /* the frame's claim generation, published before the wake */
        int claim_gen = retro_atomic_load_acquire_int(&vwd->claim) >> 16;
        int completed = 0;
        for (int unit; (unit = voice_work_claim(vwd, claim_gen)) >= 0;) {
            if (!completed) {
                memset(self->mixbins, 0, sizeof(self->mixbins));
                if (d->monitor.point == MCPX_APU_DEBUG_MON_VP) {
                    memset(self->sample_buf, 0, sizeof(self->sample_buf));
                }
                retro_atomic_store_release_int(&self->used_gen, claim_gen);
            }
            voice_work_unit(d, vwd, unit, self->mixbins, self->sample_buf);
            completed++;
        }
        if (completed) {
            /* Publish all buffer/state writes once. A late worker that
             * claimed nothing must not touch another frame's counter. */
            retro_atomic_fetch_add_int(&vwd->units_done, completed);
        }
    }
    lr_dsp_vp_worker(false);
    rcu_unregister_thread();
}

static void voice_work_run_serial(MCPXAPUState *d,
    int64_t mixbins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME])
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;
    for (int i = 0; i < vwd->queue_len; i++) {
        voice_process(d, mixbins, d->vp.sample_buf,
                      vwd->queue[i].voice, vwd->queue[i].list);
    }
    vwd->queue_len = 0;
}

static void voice_work_enqueue(MCPXAPUState *d, int v, int list)
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;

    assert(vwd->queue_len < ARRAY_SIZE(vwd->queue));
    vwd->queue[vwd->queue_len++] = (VoiceWorkItem){
        .voice = v,
        .list = list,
    };
}

/* The frame's voices as units, in list order: a voice, or a multipass
 * group (its sub-voices and the voice that reads their bin) kept whole,
 * since it shares a bin. False for any other layout of bins, which needs
 * list order and shared mix bins: the frame runs serially. */
static bool voice_work_schedule(MCPXAPUState *d)
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;
    bool group = false;
    uint32_t dirty = 0;
    uint64_t seen[(MCPX_HW_MAX_VOICES + 63) / 64] = { 0 };

    int mp_writer = -1;
    vwd->num_units = 0;

    /* Preserve the parallel DirectSound layout. Other layouts need list
     * order and shared mix bins, including multipass reads without clears. */
    for (int i = 0; i < vwd->queue_len; i++) {
        unsigned voice = vwd->queue[i].voice;
        /* Mix-bin independence does not make a repeated voice independent:
         * its filter, envelope and resampler state has one owner at a time. */
        if (voice >= MCPX_HW_MAX_VOICES ||
            (seen[voice >> 6] & (UINT64_C(1) << (voice & 63)))) {
            return false;
        }
        seen[voice >> 6] |= UINT64_C(1) << (voice & 63);
        uint32_t src, dst, clr;
        get_voice_bin_src_dst(d, voice, &src, &dst, &clr);
        if ((src && (src != MULTIPASS_BIN_MASK || clr != MULTIPASS_BIN_MASK)) ||
            (!src && !(dst & MULTIPASS_BIN_MASK) &&
             (dirty & MULTIPASS_BIN_MASK))) {
            return false;
        }
        /* Resolve the unit against the same pre-voice bin history used by
         * validation. No routing-mask array or second queue scan is needed.
         * Keep readers and writers of a live multipass bin with its last
         * writer, so they use the same private mix. A rejected partial
         * schedule is never published to the workers. */
        bool open = group;

        if (((src | dst) & dirty & MULTIPASS_BIN_MASK)) {
            if (mp_writer != vwd->num_units - 1) {
                return false;
            }
            open = true;
        }
        if ((dst & MULTIPASS_BIN_MASK) & ~dirty) {
            group = true;
        }
        if (open) {
            vwd->units[vwd->num_units - 1].count++;
        } else {
            vwd->units[vwd->num_units++] = (VoiceWorkUnit){ .start = i,
                                                            .count = 1 };
        }
        dirty = (dirty & ~clr) | dst;
        if (dst & MULTIPASS_BIN_MASK) {
            mp_writer = vwd->num_units - 1;
        }
        if (clr & MULTIPASS_BIN_MASK) {
            group = false;
        }
    }
    return true;
}

#define VOICES_PER_THREAD 8

static void
voice_work_dispatch(MCPXAPUState *d,
                    int64_t mixbins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME])
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;

    if (!vwd->queue_len) {
        return;
    }
    /* The threads this frame has work for, the emulator's own counted. A
     * voice is a few microseconds, less than waking a thread for it. */
    int wake = MIN(vwd->num_workers, vwd->queue_len / VOICES_PER_THREAD) - 1;
    if (wake > 0) {
        wake = voice_work_schedule(d) ? MIN(wake, vwd->num_units - 1) : 0;
    }
    if (wake <= 0) {
        /* No wakeup, claims or reduction on a serial frame. The caller has
         * already cleared the DSP output buffer. */
        voice_work_run_serial(d, mixbins);
        return;
    }

    /* The frame's units, then its claim word, then the workers' wake */
    vwd->gen = (vwd->gen + 1) & 0x7FFF;
    if (!vwd->gen) {
        /* Prior work has retired and the new claim is not published yet.
         * An unused worker must not match a label from the previous cycle. */
        for (int w = 1; w < vwd->num_workers; w++) {
            retro_atomic_store_relaxed_int(&vwd->workers[w].used_gen, -1);
        }
    }
    retro_atomic_store_relaxed_int(&vwd->units_done, 0);
    retro_atomic_store_relaxed_int(&vwd->claim_limit, vwd->num_units);
    retro_atomic_store_release_int(&vwd->claim, vwd->gen << 16);
    for (int w = 1; w <= wake; w++) {
        retro_atomic_fetch_add_int(&vwd->workers[w].generation, 1);
        retro_eventcount_notify(&vwd->workers[w].wake);
    }
    /* The owner also processes units, directly into the DSP's buffer. */
    int completed = 0;
    for (int unit; (unit = voice_work_claim(vwd, vwd->gen)) >= 0;) {
        voice_work_unit(d, vwd, unit, mixbins, d->vp.sample_buf);
        completed++;
    }
    /* none left: the word exhausted for good, so a claim a worker read
     * before cannot succeed once the next frame's units are written */
    retro_atomic_store_release_int(&vwd->claim, (vwd->gen << 16) | 0xFFFF);
    if (completed) {
        retro_atomic_fetch_add_int(&vwd->units_done, completed);
    }
    /* The existing barrier still waits for every claimed unit. Completion
     * is published once per participant, not once per unit. */
    while (retro_atomic_load_acquire_int(&vwd->units_done) < vwd->num_units) {
        cpu_relax();
    }
    vwd->queue_len = 0;

    /* Reduce only the output consumed after this frame. VP monitoring uses
     * stereo samples and clears the bins; multipass dependencies have already
     * been resolved inside each unit's private bins. DSP execution needs bins. */
    for (int w = 1; w < vwd->num_workers; w++) {
        VoiceWorker *worker = &vwd->workers[w];
        if (retro_atomic_load_acquire_int(&worker->used_gen) != vwd->gen) {
            continue;
        }
        if (d->monitor.point == MCPX_APU_DEBUG_MON_VP) {
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                d->vp.sample_buf[i][0] += worker->sample_buf[i][0];
                d->vp.sample_buf[i][1] += worker->sample_buf[i][1];
            }
        } else {
            for (int b = 0; b < NUM_MIXBINS; b++) {
                for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                    mixbins[b][i] += worker->mixbins[b][i];
                }
            }
        }
    }
}

/* Voice Processor Threads: Auto is up to 4, half the logical CPUs; the
 * emulator thread is one of them, the rest get threads */
static void voice_work_init(MCPXAPUState *d)
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;
    int num_workers = g_config.audio.vp.num_workers;

    if (!num_workers) {
        num_workers = MIN(4, MAX(1, (int)g_get_num_processors() / 2));
    }
    vwd->num_workers = MAX(1, MIN(num_workers, MAX_VOICE_WORKERS));
    vwd->workers = g_malloc0_n(vwd->num_workers, sizeof(VoiceWorker));
    vwd->queue_len = 0;
    vwd->gen = 0;
    retro_atomic_int_init(&vwd->should_exit, 0);
    retro_atomic_int_init(&vwd->claim, 0);
    retro_atomic_int_init(&vwd->claim_limit, 0);
    retro_atomic_int_init(&vwd->units_done, 0);

    for (int i = 0; i < vwd->num_workers; i++) {
        VoiceWorker *worker = &vwd->workers[i];
        worker->apu = d;
        worker->id = i;
        retro_atomic_int_init(&worker->generation, 0);
        retro_atomic_int_init(&worker->used_gen, -1);
        worker->seen_generation = 0;
        if (i > 0) {
            retro_eventcount_init(&worker->wake);
            worker->thread = sthread_create(voice_worker_thread, worker);
        }
    }
}

static void voice_work_finalize(MCPXAPUState *d)
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;

    retro_atomic_store_release_int(&vwd->should_exit, 1);
    for (int i = 1; i < vwd->num_workers; i++) {
        retro_atomic_fetch_add_int(&vwd->workers[i].generation, 1);
        retro_eventcount_notify(&vwd->workers[i].wake);
    }
    for (int i = 1; i < vwd->num_workers; i++) {
        sthread_join(vwd->workers[i].thread);
        retro_eventcount_free(&vwd->workers[i].wake);
    }
    g_free(vwd->workers);
    vwd->workers = NULL;
}

unsigned mcpx_apu_vp_frame(MCPXAPUState *d, int64_t mixbins[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME])
{
    VoiceWorkDispatch *vwd = &d->vp.voice_work_dispatch;
    bool serial_overflow = false;
    unsigned mixed_voices = 0;

    memset(d->vp.sample_buf, 0, sizeof(d->vp.sample_buf));

    /* Process all voices, mixing each into the affected MIXBINs */
    for (int list = 0; list < 3; list++) {
        hwaddr top, current, next;
        top = voice_list_regs[list].top;
        current = voice_list_regs[list].current;
        next = voice_list_regs[list].next;

        apu_reg_w(d, current, apu_reg_r(d, top));
        DPRINTF("list %d current voice %d\n", list, apu_reg_r(d, current));

        for (int i = 0; apu_reg_r(d, current) != 0xFFFF; i++) {
            /* Make sure not to get stuck... */
            if (i >= MCPX_HW_MAX_VOICES) {
                DPRINTF("Voice list contains invalid entry!\n");
                break;
            }

            uint32_t handle = apu_reg_r(d, current);
            if (handle >= MCPX_HW_MAX_VOICES) {
                /* Reject before descriptor access or narrowing the MMIO
                 * value: truncation could turn an invalid head into a voice. */
                DPRINTF("Voice list contains invalid handle!\n");
                break;
            }
            uint16_t v = handle;
            apu_reg_w(d, next, voice_get_mask(d, v, NV_PAVS_VOICE_TAR_PITCH_LINK,
                               NV_PAVS_VOICE_TAR_PITCH_LINK_NEXT_VOICE_HANDLE));
            /* A paused voice preserves its state but still advances the list.
             * Do not publish worker work that voice_process would discard. */
            uint32_t state = voice_get_mask(d, v, NV_PAVS_VOICE_PAR_STATE,
                                            UINT32_MAX);
            if (!(state & NV_PAVS_VOICE_PAR_STATE_ACTIVE_VOICE)) {
                fe_method(d, SE2FE_IDLE_VOICE, v);
            } else if (!(state & NV_PAVS_VOICE_PAR_STATE_PAUSED) &&
                       !is_voice_locked(d, v)) {
                mixed_voices++;
                /* a locked voice is being changed by the guest: the frame
                 * waited for it as long as it can (apu.c) */
                if (!serial_overflow &&
                    vwd->queue_len == ARRAY_SIZE(vwd->queue)) {
                    /* More visits than distinct hardware voices necessarily
                     * repeat state. Keep order across the capacity boundary,
                     * including multipass reads of earlier shared mix bins. */
                    voice_work_run_serial(d, mixbins);
                    serial_overflow = true;
                }
                if (serial_overflow) {
                    voice_process(d, mixbins, d->vp.sample_buf, v, list);
                } else {
                    voice_work_enqueue(d, v, list);
                }
            }
            apu_reg_w(d, current, apu_reg_r(d, next));
        }
    }
    voice_work_dispatch(d, mixbins);

    if (d->monitor.point == MCPX_APU_DEBUG_MON_VP) {
        /* All voices together, to the frontend: the DSPs are not run for
         * their output (APU DSP Emulation off) */
        mcpx_apu_monitor_push_mix((const int64_t (*)[2])d->vp.sample_buf,
                                  NUM_SAMPLES_PER_FRAME);
        memset(d->vp.sample_buf, 0, sizeof(d->vp.sample_buf));
        memset(mixbins, 0, sizeof(int64_t[NUM_MIXBINS][NUM_SAMPLES_PER_FRAME]));
    }
    return mixed_voices;
}

void mcpx_apu_vp_init(MCPXAPUState *d)
{
    voice_work_init(d);
}

void mcpx_apu_vp_finalize(MCPXAPUState *d)
{
    voice_work_finalize(d);
}

void mcpx_apu_vp_reset(MCPXAPUState *d)
{
    d->vp.ssl_base_page = 0;
    d->vp.hrtf_headroom = 0;
    memset(d->vp.ssl, 0, sizeof(d->vp.ssl));
    memset(d->vp.hrtf_submix, 0, sizeof(d->vp.hrtf_submix));
    memset(d->vp.submix_headroom, 0, sizeof(d->vp.submix_headroom));
    memset(d->vp.voice_locked, 0, sizeof(d->vp.voice_locked));
    for (int v = 0; v < ARRAY_SIZE(d->vp.filters); v++) {
        /* Reset, and pre-load: a state's "mcpx-apu/output" subsection
         * then puts the filters back as they were saved (apu.c); a state
         * without it starts the voices' resamplers again, rather than
         * carry the running session's EOF and samples onto its voices. */
        voice_reset_filters(d, v);
        hrtf_filter_init(&d->vp.filters[v].hrtf);
    }
}
