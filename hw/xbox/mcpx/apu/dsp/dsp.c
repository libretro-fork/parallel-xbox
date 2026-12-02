/*
 * MCPX DSP emulator
 *
 * Copyright (c) 2015 espes
 * Copyright (c) 2020-2025 Matt Borgerson
 *
 * Adapted from Hatari DSP M56001 emulation
 * (C) 2001-2008 ARAnyM developer team
 * Adaption to Hatari (C) 2008 by Thomas Huth
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "qemu/osdep.h"
#include "dsp_internal.h"
#include "ui/xemu-settings.h"

/* Defines */
#define BITMASK(x) ((1 << (x)) - 1)

#define INTERRUPT_ABORT_FRAME (1 << 0)
#define INTERRUPT_START_FRAME (1 << 1)
#define INTERRUPT_DMA_EOL (1 << 7)

static int g_gp_frame_count = 0;

/*
 * Shared peripheral I/O helpers, used by both backends via callbacks.
 */

/* The source SE timeline supplies idle time; retired instructions supply the
 * position within the current frame. The existing scheduler can overrun a
 * frame: carry its observed end forward instead of making B3 go backwards. */
static uint64_t dsp_timer_cycles(DSPState *dsp)
{
    return dsp->timer_cycles_origin +
           (uint32_t)(dsp_get_cycle_count(dsp) - dsp->timer_cycle_origin);
}

void dsp_timer_frame_tick(DSPState *dsp)
{
    assert(dsp->is_gp);
    uint64_t previous = dsp_timer_cycles(dsp);
    dsp->timer_frame_cycles += DSP_GP_TIMER_FRAME_CYCLES;
    dsp->timer_cycles_origin = MAX(previous, dsp->timer_frame_cycles);
    dsp->timer_cycle_origin = dsp_get_cycle_count(dsp);
}

uint32_t read_peripheral(DSPState *dsp, uint32_t address)
{
    uint32_t v = 0xababa;
    switch (address) {
    case 0xFFFFB0:
        v = dsp->timer_ctl;
        break;
    case 0xFFFFB2:
        v = dsp->timer_period;
        break;
    case 0xFFFFB3:
        /* The EP watchdog requires a faithful continuous execution model.
         * Preserve its prior zero until that separate clock is qualified. */
        v = dsp->is_gp && (dsp->timer_ctl & 1) ?
            (dsp_timer_cycles(dsp) - dsp->timer_restart) & 0xffffff : 0;
        break;
    case 0xFFFFC5:
        dsp_dma_poll(&dsp->dma);
        v = dsp->interrupts;
        if (dsp->dma.error) {
            v |= DMA_INTERRUPT_ERROR;
        }
        if (dsp->dma.eol) {
            v |= INTERRUPT_DMA_EOL;
            dsp_dma_completion_seen(&dsp->dma);
        }
        /* Fork compatibility: stock programs poll START before their first
         * C4, whereas resident initialization also blindly clears C5. An
         * observed bootstrap START permits its ACK to consume that notice.
         * A DMA-status read can also observe it; this is not silicon intent. */
        if (v & INTERRUPT_START_FRAME) {
            dsp->frame_start_ready = true;
        }
        break;
    case 0xFFFFD4:
        v = dsp_dma_read(&dsp->dma, DMA_NEXT_BLOCK);
        break;
    case 0xFFFFD5:
        v = dsp_dma_read(&dsp->dma, DMA_START_BLOCK);
        break;
    case 0xFFFFD6:
        v = dsp_dma_read(&dsp->dma, DMA_CONTROL);
        break;
    case 0xFFFFD7:
        v = dsp_dma_read(&dsp->dma, DMA_CONFIGURATION);
        break;
    }

    return v;
}

void write_peripheral(DSPState *dsp, uint32_t address, uint32_t value)
{
    switch (address) {
    case 0xFFFFB0:
        dsp->timer_written = true;
        dsp->timer_ctl = value;
        break;
    case 0xFFFFB1:
        dsp->timer_written = true;
        dsp->timer_restart = dsp_timer_cycles(dsp);
        break;
    case 0xFFFFB2:
        /* Only the resident programs' FFFFFF period is hardware-qualified.
         * Retain other writes for readback without inventing reload rules. */
        dsp->timer_written = true;
        dsp->timer_period = value;
        break;
    case 0xFFFFC4:
        if (value & 1) {
            dsp_set_halt_requested(dsp, true);
            dsp->frame_start_ready = true;
            if (dsp->frame_starts_pending) {
                dsp->interrupts |= INTERRUPT_START_FRAME;
            }
        }
        break;
    case 0xFFFFC5: {
        bool start_asserted = dsp->interrupts & value & INTERRUPT_START_FRAME;
        dsp->interrupts &= ~value;
        if (start_asserted && dsp->frame_start_ready &&
            dsp->frame_starts_pending) {
            dsp->frame_starts_pending--;
        }
        if (value & DMA_INTERRUPT_ERROR) {
            dsp->dma.error = false;
        }
        if (value & INTERRUPT_DMA_EOL) {
            dsp->dma.eol = false;
        }
        break;
    }
    case 0xFFFFD4:
        dsp_dma_write(&dsp->dma, DMA_NEXT_BLOCK, value);
        break;
    case 0xFFFFD5:
        dsp_dma_write(&dsp->dma, DMA_START_BLOCK, value);
        break;
    case 0xFFFFD6:
        dsp_dma_write(&dsp->dma, DMA_CONTROL, value);
        break;
    case 0xFFFFD7:
        dsp_dma_write(&dsp->dma, DMA_CONFIGURATION, value);
        break;
    }
}

void dsp_start_frame_impl(DSPState *dsp)
{
    if (dsp->frame_starts_pending != UINT64_MAX) {
        dsp->frame_starts_pending++;
    }
    if (dsp_get_halt_requested(dsp) || dsp_is_parked(dsp) ||
        (!dsp->frame_start_ready && dsp->frame_starts_pending == 1)) {
        dsp->interrupts |= INTERRUPT_START_FRAME;
    }
}

static void dsp_dma_interrupt(void *opaque, uint32_t mask)
{
    DSPState *dsp = opaque;
    dsp->interrupts |= mask;
}

DSPState *dsp_init(void *rw_opaque, dsp_scratch_walk_func scratch_walk,
                   dsp_fifo_walk_func fifo_walk, bool is_gp)
{
    DSPState *dsp = g_new0(DSPState, 1);
    dsp->is_gp = is_gp;
    dsp->core.is_gp = is_gp;

    dsp->dma.interrupt = dsp_dma_interrupt;
    dsp->dma.interrupt_opaque = dsp;
    dsp->dma.rw_opaque = rw_opaque;
    dsp->dma.scratch_walk = scratch_walk;
    dsp->dma.fifo_walk = fifo_walk;

    if (g_config.audio.use_dsp_jit) {
        dsp_jit_init(dsp);
    } else {
        dsp_c_init(dsp);
    }

    dsp_reset(dsp);

    return dsp;
}

void dsp_destroy(DSPState *dsp)
{
    dsp->ops->finalize(dsp);
    g_free(dsp);
}

void dsp_reset(DSPState *dsp)
{
    /* A prior program's polling credit and STOP/FREEZE state do not survive
     * the DSP block reset. Backend callbacks and saved configuration remain. */
    dsp->dma.control = 0;
    dsp->dma.dma_read_count = 0;
    /* A completion hidden by the old program's FREEZE must not reappear. */
    dsp->dma.eol_held = false;
    dsp->ops->reset(dsp);
    dsp->frame_starts_pending = 0;
    /* While held in reset no program initialization is in flight. */
    dsp->frame_start_ready = true;
    dsp->frame_latch_present = true;
    dsp->timer_ctl = dsp->timer_period = 0;
    dsp->timer_written = false;
    dsp->timer_frame_cycles = dsp->timer_cycles_origin = dsp->timer_restart = 0;
    dsp->timer_cycle_origin = dsp_get_cycle_count(dsp);
}

void dsp_step(DSPState *dsp)
{
    dsp->ops->step(dsp);
}

void dsp_run(DSPState *dsp, int cycles)
{
    dsp->ops->run(dsp, cycles);
}

void dsp_service_frames(DSPState *dsp, unsigned cycles)
{
    /* Old host offers are not source-time credit. Normalize their unused
     * positive balance once; retain signed instruction debt across slices. */
    dsp->save_cycles = MIN(dsp->save_cycles, 0);
    while (cycles) {
        if (dsp_get_halt_requested(dsp)) {
            if (!(dsp->interrupts & INTERRUPT_START_FRAME)) {
                break;
            }
            dsp_set_halt_requested(dsp, false);
        }
        unsigned quantum = MIN(cycles, 1000u);
        dsp->ops->run(dsp, quantum);
        unsigned unused = MAX(dsp->save_cycles, 0);
        unsigned charged = quantum - MIN(quantum, unused);
        /* Reclaim an unused current offer once. Negative overshoot stays as
         * debt for the next offer instead of charging the same work twice. */
        dsp->save_cycles = MIN(dsp->save_cycles, 0);
        if (dsp_is_parked(dsp) || !charged) {
            /* An architecturally parked engine can refund the entire offer.
             * Do not turn zero work into a host retry loop or a fake C4. */
            break;
        }
        cycles -= charged;
    }
}

void dsp_run_until_halt(DSPState *dsp)
{
    dsp->ops->run_until_halt(dsp);
}

void dsp_bootstrap(DSPState *dsp)
{
    /* Only releasing a program begins its pre-C4 initialization phase. */
    dsp->frame_start_ready = false;
    dsp->ops->bootstrap(dsp);
}

void dsp_start_frame(DSPState *dsp)
{
    if (dsp->is_gp) {
        g_gp_frame_count++;
    }
    dsp->ops->start_frame(dsp);
}

uint32_t dsp_read_memory(DSPState *dsp, char space, uint32_t address)
{
    return dsp->ops->read_memory(dsp, space, address);
}

void dsp_write_memory(DSPState *dsp, char space, uint32_t address,
                      uint32_t value)
{
    dsp->ops->write_memory(dsp, space, address, value);
}

uint32_t *dsp_memory_ptr(DSPState *dsp, char space, uint32_t addr, uint32_t count)
{
    return dsp->ops->memory_ptr(dsp, space, addr, count);
}

bool dsp_get_halt_requested(DSPState *dsp)
{
    return dsp->ops->get_halt_requested(dsp);
}

void dsp_set_halt_requested(DSPState *dsp, bool idle)
{
    dsp->ops->set_halt_requested(dsp, idle);
}

uint32_t dsp_get_cycle_count(DSPState *dsp)
{
    return dsp->ops->get_cycle_count(dsp);
}

void dsp_set_cycle_count(DSPState *dsp, uint32_t count)
{
    /* Counter resets are existing scheduling/debug operations, not a timer
     * restart. Rebase the clock while preserving the observed instant. */
    uint64_t current = dsp_timer_cycles(dsp);
    dsp->ops->set_cycle_count(dsp, count);
    dsp->timer_cycles_origin = current;
    dsp->timer_cycle_origin = count;
}

void dsp_invalidate_opcache(DSPState *dsp)
{
    dsp->ops->invalidate_opcache(dsp);
}

void dsp_sync_to_vm(DSPState *dsp)
{
    dsp->ops->sync_to_vm(dsp);
}

void dsp_sync_from_vm(DSPState *dsp)
{
    dsp->ops->sync_from_vm(dsp);
}

void dsp_set_engine(DSPState *dsp, bool use_jit)
{
    bool currently_jit = dsp->ops == &jit_dsp_ops;
    if (use_jit == currently_jit) {
        return;
    }

    dsp_sync_to_vm(dsp);
    dsp->ops->finalize(dsp);

    if (use_jit) {
        dsp_jit_init(dsp);
    } else {
        dsp_c_init(dsp);
    }

    dsp_sync_from_vm(dsp);
}
