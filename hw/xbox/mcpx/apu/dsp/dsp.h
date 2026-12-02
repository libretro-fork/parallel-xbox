/*
 * MCPX DSP emulator
 *
 * Copyright (c) 2015 espes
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

#ifndef DSP_H
#define DSP_H

#include <stdint.h>
#include <stdbool.h>

#include "interp/dsp_cpu_regs.h"
#include "dsp_dma.h"

typedef struct DSPState DSPState;

typedef struct DSPOps {
    void (*finalize)(DSPState *dsp);
    void (*reset)(DSPState *dsp);
    void (*step)(DSPState *dsp);
    void (*run)(DSPState *dsp, int cycles);
    void (*run_until_halt)(DSPState *dsp);
    void (*bootstrap)(DSPState *dsp);
    void (*start_frame)(DSPState *dsp);
    uint32_t (*read_memory)(DSPState *dsp, char space, uint32_t addr);
    void (*write_memory)(DSPState *dsp, char space, uint32_t addr,
                         uint32_t value);
    uint32_t *(*memory_ptr)(DSPState *dsp, char space, uint32_t addr, uint32_t count);
    bool (*get_halt_requested)(DSPState *dsp);
    void (*set_halt_requested)(DSPState *dsp, bool idle);
    uint32_t (*get_cycle_count)(DSPState *dsp);
    void (*set_cycle_count)(DSPState *dsp, uint32_t count);
    void (*invalidate_opcache)(DSPState *dsp);
    void (*sync_to_vm)(DSPState *dsp);
    void (*sync_from_vm)(DSPState *dsp);
} DSPOps;

/*
 * Shared VM state for save/load and backend synchronization.
 * Both the C interpreter and JIT backends sync to/from this struct.
 *
 * TODO: This struct mirrors the old C interpreter's dsp_core_t layout for
 * snapshot compatibility. It uses 16-bit interrupt fields and only 4 interrupt
 * slots, losing fidelity when saving JIT state (which has 24-bit addresses and
 * 128 IVT slots). Once the C interpreter is removed, simplify this to match
 * the JIT's native state and bump the vmstate version.
 */
typedef struct DspCoreState {
    uint32_t pc;
    uint32_t registers[DSP_REG_MAX];
    uint32_t stack[2][16];

    uint32_t xram[DSP_XRAM_SIZE];
    uint32_t yram[DSP_YRAM_SIZE];
    uint32_t pram[DSP_PRAM_SIZE];
    uint32_t mixbuffer[DSP_MIXBUFFER_SIZE];
    uint32_t periph[DSP_PERIPH_SIZE];

    uint32_t cycle_count;
    uint16_t instr_cycle;
    bool halt_requested;
    uint8_t power_state;
    bool is_gp;

    uint32_t loop_rep;
    uint32_t pc_on_rep;
    uint32_t cur_inst;
    uint32_t cur_inst_len;

    uint16_t interrupt_state;
    uint16_t interrupt_instr_fetch;
    uint16_t interrupt_save_pc;
    uint16_t interrupt_counter;
    uint16_t interrupt_ipl_to_raise;
    uint16_t interrupt_pipeline_count;
    int16_t interrupt_ipl[12]; /* only [0..3] used; size 12 for snapshot compat */
    uint16_t interrupt_is_pending[12]; /* only [0..3] used; size 12 for snapshot compat */
} DspCoreState;

struct DSPState {
    const DSPOps *ops;

    DspCoreState core;
    DSPDMAState dma;
    int save_cycles;

    uint32_t interrupts;
    uint64_t frame_starts_pending;
    /* Normal ACK phase: C4 completed, or fork bootstrap START observed. */
    bool frame_start_ready, frame_latch_present;

    bool is_gp;

    void *backend;

    /* GP timer source clock, independent of host pacing and EP workers. */
    uint32_t timer_ctl, timer_period, timer_cycle_origin;
    uint64_t timer_frame_cycles, timer_cycles_origin, timer_restart;
    bool timer_written;
};

DSPState *dsp_init(void *rw_opaque, dsp_scratch_walk_func scratch_walk,
                   dsp_fifo_walk_func fifo_walk, bool is_gp);
void dsp_destroy(DSPState *dsp);
void dsp_reset(DSPState *dsp);

void dsp_step(DSPState *dsp);
void dsp_run(DSPState *dsp, int cycles);
void dsp_run_until_halt(DSPState *dsp);
void dsp_service_frames(DSPState *dsp, unsigned cycles);

void dsp_bootstrap(DSPState *dsp);
void dsp_start_frame(DSPState *dsp);
void dsp_gp_mixbuf_flip(DSPState *dsp);
/* Measured B3 advance for one 32-sample SE frame; not a scheduler budget. */
#define DSP_GP_TIMER_FRAME_CYCLES 88875u
void dsp_timer_frame_tick(DSPState *dsp);

uint32_t dsp_read_memory(DSPState *dsp, char space, uint32_t addr);
void dsp_write_memory(DSPState *dsp, char space, uint32_t address,
                      uint32_t value);
/* The count words from addr in place, for the engine to read and write
 * them directly (the mixbins, the GP's output); NULL when they are not
 * plain memory all through (dsp56k_memory_ptr) */
uint32_t *dsp_memory_ptr(DSPState *dsp, char space, uint32_t addr, uint32_t count);

/* Accessor functions for backend-independent state access */
uint8_t dsp_get_power_state(DSPState *dsp);
bool dsp_is_parked(DSPState *dsp);
bool dsp_get_halt_requested(DSPState *dsp);
void dsp_set_halt_requested(DSPState *dsp, bool idle);
uint32_t dsp_get_cycle_count(DSPState *dsp);
void dsp_set_cycle_count(DSPState *dsp, uint32_t count);
void dsp_invalidate_opcache(DSPState *dsp);

/* Backend synchronization - sync backend state to/from DspCoreState */
void dsp_sync_to_vm(DSPState *dsp);
void dsp_sync_from_vm(DSPState *dsp);

/* Engine switching */
void dsp_set_engine(DSPState *dsp, bool use_jit);

#endif /* DSP_H */
