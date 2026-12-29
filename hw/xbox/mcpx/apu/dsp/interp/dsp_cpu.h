/*
 * DSP56300 emulator
 *
 * Copyright (c) 2015 espes
 *
 * Adapted from Hatari DSP M56001 emulation
 * (C) 2003-2008 ARAnyM developer team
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

#ifndef DSP_CPU_H
#define DSP_CPU_H

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "dsp_cpu_regs.h"

typedef struct dsp_interrupt_s {
    const uint16_t inter;
    const uint16_t vectorAddr;
    const uint16_t periph;
    const char *name;
} dsp_interrupt_t;

typedef struct dsp_core_s dsp_core_t;

struct dsp_core_s {
    bool is_gp;
    uint32_t power_state;
    /* Native blocks batch retirement. Only while an X callback is running,
     * expose its instruction's preceding cycles without charging them twice.
     * This transient call-stack position is never saved as VM state. */
    uint32_t jit_io_cycles;

    /* DSP instruction Cycle counter */
    uint16_t instr_cycle;

    /* Registers */
    /* From registers[DSP_REG_X0] to the stop flags: what the JIT's code
     * works on, within the reach of x86's one-byte offsets (jit/host_x86.h) */
    uint32_t registers[DSP_REG_MAX];
    uint32_t pc;
    /* while the JIT runs, the cycles left of dsp_run()'s */
    int32_t jit_cycles;
    uint32_t cycle_count;
    /* One aligned native post-write guard; the change flag is not VM state. */
    union {
        struct {
            bool is_idle;
            bool jit_code_changed;
        };
        uint16_t jit_stop_flags;
    };

    /* stack[0=ssh], stack[1=ssl] */
    uint32_t stack[2][16];

    uint32_t xram[DSP_XRAM_SIZE];
    uint32_t yram[DSP_YRAM_SIZE];
    uint32_t pram[DSP_PRAM_SIZE];
    const void *pram_opcache[DSP_PRAM_SIZE];
    uint64_t pram_opcache_words; /* populated 64-entry groups since last clear */
    /* the JIT (jit/dspjit.c), when the engine is it: its context (told of
     * every write to P) */
    struct DspJit *jit;

    uint32_t mixbuffer[DSP_MIXBUFFER_SIZE];
    /* The other GP bank uses the otherwise hidden X:$C00 backing words. */
    uint32_t *mixbuffer_view;

    /* peripheral space, x:0xffff80-0xffffff */
    uint32_t periph[DSP_PERIPH_SIZE];

    /* Misc */
    uint32_t loop_rep;      /* executing rep ? */
    uint32_t pc_on_rep;     /* True if PC is on REP instruction */

    /* Interruptions */
    uint16_t interrupt_state;        /* NONE, FAST or LONG interrupt */
    uint16_t interrupt_instr_fetch;        /* vector of the current interrupt */
    uint16_t interrupt_save_pc;        /* save next pc value before interrupt */
    uint16_t interrupt_counter;        /* count number of pending interrupts */
    uint16_t interrupt_ipl_to_raise;     /* save the IPL level to save in the SR register */
    uint16_t interrupt_pipeline_count; /* used to prefetch correctly the 2 inter instructions */
    int16_t interrupt_ipl[4];
    uint16_t interrupt_is_pending[4];

    /* Back-pointer to owning DSPState (set by dsp_c.c) */
    void *opaque;

    /* callbacks */
    /* Separate Y bus: unmapped reads use the floating-high emulator policy; writes are discarded. */
    uint32_t (*read_y_peripheral)(dsp_core_t *core, uint32_t address);
    void (*write_y_peripheral)(dsp_core_t *core, uint32_t address, uint32_t value);
    uint32_t (*read_peripheral)(dsp_core_t* core, uint32_t address);
    void (*write_peripheral)(dsp_core_t* core, uint32_t address, uint32_t value);

    /* Length of current instruction */
    uint32_t cur_inst_len; /* =0:jump, >0:increment */
    /* Current instruction */
    uint32_t cur_inst;

    bool exception_debugging;


    /* disasm data */

    uint32_t disasm_cur_inst;
    uint16_t disasm_cur_inst_len;

    /* Current instruction */
    char disasm_str_instr[256];
    char disasm_parallelmove_name[64];


};

/* Functions */
bool dsp56k_power_resume(dsp_core_t *dsp);
void dsp56k_reset_cpu(dsp_core_t* dsp);		/* Set dsp_core to use */
void dsp56k_clear_opcache(dsp_core_t *dsp);
#ifdef DSPJIT_TEST
uint64_t dsp56k_test_opcache_clear_bytes(void);
#endif
void dsp56k_execute_instruction(dsp_core_t* dsp);	/* Execute 1 instruction */

/* Ordered reads into count caller-owned words; NULL out is valid for count 0. */
void dsp56k_read_memory_words(dsp_core_t *dsp, int space, uint32_t address,
                              uint32_t *out, uint32_t count);
uint32_t dsp56k_read_memory(dsp_core_t* dsp, int space, uint32_t address);
void dsp56k_write_memory(dsp_core_t* dsp, int space, uint32_t address, uint32_t value);
/* The count words from address in place, when they are all in one of
 * the plain memories (X RAM, the mixbuffer, Y RAM; P reads): NULL for
 * the peripherals, a write to P (its code must be dropped), or a range
 * that is not all one memory */
uint32_t *dsp56k_memory_ptr(dsp_core_t* dsp, int space, uint32_t address, uint32_t count, bool write);

/* Interrupt relative functions */
/* Class II dual moves sit below the usual parallel-opcode threshold.
 * Bit 14 distinguishes them from the adjacent MOVEP encodings. */
static inline bool dsp56k_is_parallel(uint32_t instruction)
{
    return instruction >= 0x100000 || (instruction & 0xfe4000) == 0x080000;
}

void dsp56k_add_interrupt(dsp_core_t* dsp, uint16_t inter);
void dsp56k_raise_illegal(dsp_core_t *dsp);

/* DSP56300FM Table A-1: NOP and a parallel ALU operation without a data
 * move have single-clock throughput. Other addressing/control timing retains
 * the existing model until its individual penalties are qualified. */
static inline unsigned dsp56k_base_cycles(uint32_t instruction)
{
    return instruction == 0 || (instruction & 0xffff00u) == 0x200000u ? 1 : 2;
}

/* For the JIT (../jit/dspjit.c): an instruction decoded the interpreter's
 * way, to be run by the interpreter's own function for it */
typedef struct DspDecoded {
    void (*emu)(dsp_core_t *dsp);   /* the function, dsp->cur_inst set */
    uint32_t inst;                  /* the instruction word */
    uint32_t len;                   /* words, 1 or 2 */
    bool control;                   /* may change the PC other than by len */
    const char *name;               /* the opcode table's name (not parallel) */
} DspDecoded;
/* Non-executing decode: emu == NULL marks an invalid/unpopulated word. */
void dsp56k_decode(dsp_core_t *dsp, uint32_t pc, DspDecoded *d);
/* The interpreter's address register update and (Rn+Nn) address, for the
 * JIT's code when Mn is not linear */
void dsp56k_update_rn(dsp_core_t *dsp, uint32_t numreg, int modifier);
/* Architectural width mask, also used while compiling raw MOVEC reads. */
uint32_t dsp56k_register_mask(uint32_t numreg);
/* A masked register write, including control-register and stack effects. */
void dsp56k_write_reg(dsp_core_t *dsp, uint32_t numreg, uint32_t value);
uint32_t dsp56k_ea_rn_plus_n(dsp_core_t *dsp, uint32_t numreg);
/* The system stack, for the JIT's code: a push of pc and sr; a pop,
 * returning the pc (the sr is left on the stack registers) */
void dsp56k_stack_push(dsp_core_t *dsp, uint32_t pc, uint32_t sr);
uint32_t dsp56k_stack_pop(dsp_core_t *dsp);
/* The end of a DO loop (its last pass done), as dsp_postexecute_update_pc
 * ends it; and the interrupts' processing after an instruction */
void dsp56k_do_end(dsp_core_t *dsp);
void dsp56k_post_interrupts(dsp_core_t *dsp);
/* After an instruction's function: the PC, the interrupts, the cycles,
 * as dsp56k_execute_instruction does them. */
void dsp56k_post(dsp_core_t *dsp);

#endif	/* DSP_CPU_H */
