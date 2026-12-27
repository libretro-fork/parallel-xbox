/*
 * i386 TCG cpu class initialization functions
 *
 *  Copyright (c) 2003 Fabrice Bellard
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
#ifndef TCG_CPU_H
#define TCG_CPU_H

#include "target/i386/cpu.h"
#include "accel/tcg/tb-cpu-state.h"
#include "exec/translation-block.h"
#include "qemu/cpu-boost.h"

/* The core has one fixed x86 target. Bind its existing flag boundary
 * directly, without generic lifecycle callbacks or CPU object casts. */
static inline void x86_cpu_exec_enter(CPUState *cs)
{
    CPUX86State *env = cpu_env(cs);

    CC_SRC = env->eflags & (CC_O | CC_S | CC_Z | CC_A | CC_P | CC_C);
    env->df = 1 - (2 * ((env->eflags >> 10) & 1));
    CC_OP = CC_OP_EFLAGS;
    env->eflags &= ~(DF_MASK | CC_O | CC_S | CC_Z | CC_A | CC_P | CC_C);
}

static inline void x86_cpu_exec_exit(CPUState *cs)
{
    CPUX86State *env = cpu_env(cs);

    env->eflags = cpu_compute_eflags(env);
}

/* Share the state calculation with the Xbox dispatcher without an ABI
 * call. The generic target hook uses the same calculation. */
static inline TCGTBCPUState x86_tb_cpu_state(CPUState *cs)
{
    CPUX86State *env = cpu_env(cs);
    uint32_t flags, cs_base;
    vaddr pc;

    flags = env->hflags |
        (env->eflags & (IOPL_MASK | TF_MASK | RF_MASK | VM_MASK | AC_MASK));
    if (xemu_cpu_boost) {
        flags |= tb_cf_flags(x86_cc_op_cf_class(env->cc_op));
    }
    if (env->hflags & HF_CS64_MASK) {
        cs_base = 0;
        pc = env->eip;
    } else {
        cs_base = env->segs[R_CS].base;
        pc = (uint32_t)(cs_base + env->eip);
    }

    return (TCGTBCPUState){ .pc = pc, .flags = flags, .cs_base = cs_base };
}

static inline void x86_cpu_synchronize_from_tb(CPUState *cs,
                                        const TranslationBlock *tb)
{
    /* The instruction pointer is always up to date with CF_PCREL. */
    if (!(tb_cflags(tb) & CF_PCREL)) {
        CPUX86State *env = cpu_env(cs);

        if (tb->flags & HF_CS64_MASK) {
            env->eip = tb->pc;
        } else {
            env->eip = (uint32_t)(tb->pc - tb->cs_base);
        }
    }
}

extern const TCGCPUOps x86_tcg_ops;

void tcg_cpu_realizefn(CPUState *cs);

int x86_mmu_index_pl(CPUX86State *env, unsigned pl);

/* Generic target hook; the Xbox dispatcher shares the inline calculation. */
TCGTBCPUState x86_get_tb_cpu_state(CPUState *cs);

#endif /* TCG_CPU_H */
