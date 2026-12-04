/*
 *  x86 misc helpers - system code
 *
 *  Copyright (c) 2003 Fabrice Bellard
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "cpu.h"
#include "exec/helper-proto.h"
#include "accel/tcg/cpu-ldst.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "exec/cputlb.h"
#include "tcg/helper-tcg.h"
#include "hw/i386/apic.h"
#include "system/cpus.h"
#include "system/hw_accel.h"
#include "qemu/rcu.h"
#include "exec/target_page.h"
#include "exec/translation-block.h"
#include "accel/tcg/probe.h"

/* A short store-free run is not proof of idleness: NGB does active work
 * across STI/CLI boundaries. Recognise the kernel's actual idle loops and
 * check their empty-list conditions before advancing any guest time.
 * Read afresh so guest patches and self-modifying code cannot leave a
 * stale idle classification. No allocations or translation-cache state. */
/* Borrow only ordinary RAM, in one guest page and one memory region. The
 * caller holds RCU through every use; no mapping or byte snapshot survives
 * this proof. Debug translation preserves failure behavior without raising
 * guest exceptions or touching MMIO just to inspect its backing. */
static const uint8_t *lr_idle_ram_ptr(CPUState *cpu, uint32_t addr, size_t len)
{
    MemTxAttrs attrs;
    hwaddr phys, offset, available = len;
    MemoryRegion *mr;

    if (!len || len > TARGET_PAGE_SIZE - (addr & ~TARGET_PAGE_MASK)) {
        return NULL;
    }
    cpu_synchronize_state(cpu);
    phys = cpu_get_phys_page_attrs_debug(cpu, addr & TARGET_PAGE_MASK, &attrs);
    if (phys == (hwaddr)-1) {
        return NULL;
    }
    phys += addr & ~TARGET_PAGE_MASK;
    mr = address_space_translate(cpu_get_address_space(cpu,
                                    cpu_asidx_from_attrs(cpu, attrs)),
                                 phys, &offset, &available, false, attrs);
    if (available < len || !memory_region_is_ram(mr) ||
        memory_region_is_ram_device(mr)) {
        return NULL;
    }
    mem_check_access_callback_ramaddr(cpu,memory_region_get_ram_addr(mr)+offset,len,BP_MEM_READ);
    return (const uint8_t *)memory_region_get_ram_ptr(mr) + offset;
}

static bool lr_idle_read_word(CPUState *cpu, uint32_t addr, uint32_t *value)
{
    uint8_t bytes[4];
    const uint8_t *ram;

    if (addr < 0x80000000U || addr > 0x87fffffcU) {
        return false;
    }
    ram = lr_idle_ram_ptr(cpu, addr, sizeof(bytes));
    if (ram) {
        *value = ldl_le_p(ram);
        return true;
    }
    if (cpu_memory_rw_debug(cpu, addr, bytes, sizeof(bytes), false)) {
        return false;
    }
    *value = ldl_le_p(bytes);
    return true;
}

bool xemu_libretro_kernel_idle(CPUState *cpu)
{
    CPUX86State *env = cpu_env(cpu);
    /* The interrupt-shadow TB can return at the second NOP. */
    static const unsigned positions[] = { 0, 1, 2, 4 };
    uint32_t eip = env->eip, list, pending;
    unsigned i;
    const uint8_t *window;
    RCU_READ_LOCK_GUARD();

    if (env->segs[R_CS].base || (env->hflags & HF_CPL_MASK) ||
        eip < 0x80000004U || eip > 0x87ffffe4U) {
        return false;
    }
    /* The candidate windows overlap. Inspect their shared RAM
     * directly when possible, retaining the original reads at page/region
     * boundaries or on non-RAM mappings. Both paths use the same positions. */
    window = lr_idle_ram_ptr(cpu, eip - 4, 31);
    for (i = 0; i < ARRAY_SIZE(positions); i++) {
        uint8_t bytes[27];
        const uint8_t *code = window ? window + 4 - positions[i] : bytes;
        uint32_t start = eip - positions[i];
        bool dispatch;

        if ((!window && cpu_memory_rw_debug(cpu, start, bytes, sizeof(bytes), false)) ||
            memcmp(code, "\xfb\x90\x90\xfa\x3b\x6d\x00\x74", 8)) {
            continue;
        }
        /* sti; nop; nop; cli; cmp ebp,[ebp]; je back to sti. */
        dispatch = code[8] != 0xf7;
        if (dispatch &&
            (code[8] != 0x0c || code[9] != 0xb1 || code[10] != 0x02 ||
             code[11] != 0xe8 || code[16] != 0xe8 ||
             memcmp(code + 21, "\x83\x7b\x2c\x00\x74\xe5", 6))) {
            continue;
        }
        if (!lr_idle_read_word(cpu, env->regs[R_EBP], &list) ||
            list != env->regs[R_EBP]) {
            return false;
        }
        /* The longer loop also checks [ebx+0x2c] before its back edge;
         * either a nonempty list or queued work must keep the CPU running. */
        if (dispatch &&
            (env->regs[R_EBX] > UINT32_MAX - 0x2cU ||
             !lr_idle_read_word(cpu, env->regs[R_EBX] + 0x2cU, &pending) ||
             pending)) {
            return false;
        }
        return true;
    }
    return false;
}

/* A bounded register-only loop polling ordinary guest RAM. NGB and
 * Gunvalkyrie use these forms; an arbitrary store-free run proves nothing. Require
 * its complete back edge and reevaluate the unsigned comparison each time.
 * Interrupts must be enabled; device work and deadlines still use the
 * existing frame scheduler. */
bool xemu_libretro_memory_poll(CPUState *cpu)
{
    CPUX86State *env = cpu_env(cpu);
    static const uint8_t loop[] = {
        0x8b,0x0a,       /* mov ecx,[edx] */
        0x8b,0xfe,       /* mov edi,esi */
        0x2b,0xf9,       /* sub edi,ecx */
        0x3b,0xc7,       /* cmp eax,edi */
        0x72,0xf6,       /* jb back to mov ecx,[edx] */
    };
    /* Same wait with ESI as the difference and EDI as the preserved base
     * (Gunvalkyrie). Accept only this complete register-consistent variant. */
    static const uint8_t loop_edi[] = {
        0x8b,0x0a,       /* mov ecx,[edx] */
        0x8b,0xf7,       /* mov esi,edi */
        0x2b,0xf1,       /* sub esi,ecx */
        0x3b,0xc6,       /* cmp eax,esi */
        0x72,0xf6,       /* jb back to mov ecx,[edx] */
    };
    const uint8_t *code, *counter;
    int base_reg = R_ESI;
    RCU_READ_LOCK_GUARD();

    if (cpu->singlestep_enabled || env->segs[R_CS].base || env->segs[R_DS].base ||
        !(env->hflags & HF_CS32_MASK) ||
        (env->hflags & (HF_CPL_MASK | HF_CS64_MASK | HF_INHIBIT_IRQ_MASK)) ||
        (env->eflags & (IF_MASK | TF_MASK | VM_MASK)) != IF_MASK) {
        return false;
    }
    uint32_t ip = env->eip, addr = env->regs[R_EDX];
    if (ip > env->segs[R_CS].limit ||
        sizeof(loop) - 1 > env->segs[R_CS].limit - ip ||
        addr > env->segs[R_DS].limit ||
        3 > env->segs[R_DS].limit - addr) {
        return false;
    }
    /* No MMIO, debug-read fallback, cached proof or intermediate byte copy. */
    code = lr_idle_ram_ptr(cpu, ip, sizeof(loop));
    if (!code) {
        return false;
    }
    if (memcmp(code, loop, sizeof(loop))) {
        if (memcmp(code, loop_edi, sizeof(loop_edi))) {
            return false;
        }
        base_reg = R_EDI;
    }
    counter = lr_idle_ram_ptr(cpu, addr, 4);
    if (!counter) {
        return false;
    }
    uint32_t remaining = (uint32_t)env->regs[base_reg] - ldl_le_p(counter);
    return (uint32_t)env->regs[R_EAX] < remaining;
}

/* An eligible block has not executed any guest instruction yet. A live
 * proof may hand its wait to the existing interrupt-aware exit path now,
 * without burning the quiet-counter threshold first. Refund only this
 * block's prepaid instructions, preserving the concurrent request half. */
uint32_t helper_xemu_memory_wait(CPUX86State *env, void *opaque)
{
    CPUState *cpu = env_cpu(env);
    const TranslationBlock *tb = opaque;
    if (!xemu_libretro_memory_poll(cpu)) {
        return 0;
    }
    uint16_t low = retro_atomic_load_relaxed_u16(&cpu->neg.icount_decr.u16.low);
    retro_atomic_store_relaxed_u16(&cpu->neg.icount_decr.u16.low, low + tb->icount);
    cpu->neg.lr_quiet = -1;
    return 1;
}

/* A port read is a device access, unless it is the last one again with the
 * same value: a loop polling a status port that has not changed waits
 * (accel/tcg/cputlb.c lr_poll_read, as for memory-mapped registers; ports
 * are told apart from those by a bit above any address) */
static uint32_t lr_port_read(CPUX86State *env, uint32_t port, int size,
                             uint32_t val)
{
    lr_poll_read(env_cpu(env), (1ULL << 40) | ((vaddr)size << 32) | port,
                 val);
    return val;
}

/* a port write: a device access, and the end of a poll run */
static void lr_port_write(CPUX86State *env)
{
    CPUState *cs = env_cpu(env);

    cs->neg.lr_quiet = LR_QUIET_INSNS;
    cs->lr_poll_runs = 0;
}

void helper_outb(CPUX86State *env, uint32_t port, uint32_t data)
{
    lr_port_write(env); /* a device access */
    address_space_stb(&address_space_io, port, data,
                      cpu_get_mem_attrs(env), NULL);
}

target_ulong helper_inb(CPUX86State *env, uint32_t port)
{
    return lr_port_read(env, port, 1,
                        address_space_ldub(&address_space_io, port,
                                          cpu_get_mem_attrs(env), NULL));
}

void helper_outw(CPUX86State *env, uint32_t port, uint32_t data)
{
    lr_port_write(env); /* a device access */
    address_space_stw(&address_space_io, port, data,
                      cpu_get_mem_attrs(env), NULL);
}

target_ulong helper_inw(CPUX86State *env, uint32_t port)
{
    return lr_port_read(env, port, 2,
                        address_space_lduw(&address_space_io, port,
                                          cpu_get_mem_attrs(env), NULL));
}

void helper_outl(CPUX86State *env, uint32_t port, uint32_t data)
{
    lr_port_write(env); /* a device access */
    address_space_stl(&address_space_io, port, data,
                      cpu_get_mem_attrs(env), NULL);
}

target_ulong helper_inl(CPUX86State *env, uint32_t port)
{
    return lr_port_read(env, port, 4,
                        address_space_ldl(&address_space_io, port,
                             cpu_get_mem_attrs(env), NULL));
}

target_ulong helper_read_cr8(CPUX86State *env)
{
    if (!(env->hflags2 & HF2_VINTR_MASK)) {
        return cpu_get_apic_tpr(env_archcpu(env)->apic_state);
    } else {
        return env->int_ctl & V_TPR_MASK;
    }
}

void helper_write_crN(CPUX86State *env, int reg, target_ulong t0)
{
    switch (reg) {
    case 0:
        /*
        * If we reach this point, the CR0 write intercept is disabled.
        * But we could still exit if the hypervisor has requested the selective
        * intercept for bits other than TS and MP
        */
        if (cpu_svm_has_intercept(env, SVM_EXIT_CR0_SEL_WRITE) &&
            ((env->cr[0] ^ t0) & ~(CR0_TS_MASK | CR0_MP_MASK))) {
            cpu_vmexit(env, SVM_EXIT_CR0_SEL_WRITE, 0, GETPC());
        }
        cpu_x86_update_cr0(env, t0);
        break;
    case 3:
        if ((env->efer & MSR_EFER_LMA) &&
                (t0 & ((~0ULL) << env_archcpu(env)->phys_bits))) {
            cpu_vmexit(env, SVM_EXIT_ERR, 0, GETPC());
        }
        if (!(env->efer & MSR_EFER_LMA)) {
            t0 &= 0xffffffffUL;
        }
        cpu_x86_update_cr3(env, t0);
        break;
    case 4:
        if (t0 & cr4_reserved_bits(env)) {
            cpu_vmexit(env, SVM_EXIT_ERR, 0, GETPC());
        }
        if (((t0 ^ env->cr[4]) & CR4_LA57_MASK) &&
            (env->hflags & HF_CS64_MASK)) {
            raise_exception_ra(env, EXCP0D_GPF, GETPC());
        }
        cpu_x86_update_cr4(env, t0);
        break;
    case 8:
        if (!(env->hflags2 & HF2_VINTR_MASK)) {
            {
                BQL_LOCK_GUARD();
                cpu_set_apic_tpr(env_archcpu(env)->apic_state, t0);
            }
        }
        env->int_ctl = (env->int_ctl & ~V_TPR_MASK) | (t0 & V_TPR_MASK);

        CPUState *cs = env_cpu(env);
        if (ctl_has_irq(env)) {
            cpu_interrupt(cs, CPU_INTERRUPT_VIRQ);
        } else {
            cpu_reset_interrupt(cs, CPU_INTERRUPT_VIRQ);
        }
        break;
    default:
        env->cr[reg] = t0;
        break;
    }
}

void helper_wrmsr(CPUX86State *env)
{
    uint64_t val;
    CPUState *cs = env_cpu(env);

    cpu_svm_check_intercept_param(env, SVM_EXIT_MSR, 1, GETPC());

    val = ((uint32_t)env->regs[R_EAX]) |
        ((uint64_t)((uint32_t)env->regs[R_EDX]) << 32);

    switch ((uint32_t)env->regs[R_ECX]) {
    case MSR_IA32_SYSENTER_CS:
        env->sysenter_cs = val & 0xffff;
        break;
    case MSR_IA32_SYSENTER_ESP:
        env->sysenter_esp = val;
        break;
    case MSR_IA32_SYSENTER_EIP:
        env->sysenter_eip = val;
        break;
    case MSR_IA32_APICBASE: {
        int ret;

        if (val & MSR_IA32_APICBASE_RESERVED) {
            goto error;
        }

        ret = cpu_set_apic_base(env_archcpu(env)->apic_state, val);
        if (ret < 0) {
            goto error;
        }
        break;
    }
    case MSR_EFER:
        {
            uint64_t update_mask;

            update_mask = 0;
            if (env->features[FEAT_8000_0001_EDX] & CPUID_EXT2_SYSCALL) {
                update_mask |= MSR_EFER_SCE;
            }
            if (env->features[FEAT_8000_0001_EDX] & CPUID_EXT2_LM) {
                update_mask |= MSR_EFER_LME;
            }
            if (env->features[FEAT_8000_0001_EDX] & CPUID_EXT2_FFXSR) {
                update_mask |= MSR_EFER_FFXSR;
            }
            if (env->features[FEAT_8000_0001_EDX] & CPUID_EXT2_NX) {
                update_mask |= MSR_EFER_NXE;
            }
            if (env->features[FEAT_8000_0001_ECX] & CPUID_EXT3_SVM) {
                update_mask |= MSR_EFER_SVME;
            }
            if (env->features[FEAT_8000_0001_EDX] & CPUID_EXT2_FFXSR) {
                update_mask |= MSR_EFER_FFXSR;
            }
            cpu_load_efer(env, (env->efer & ~update_mask) |
                          (val & update_mask));
        }
        break;
    case MSR_STAR:
        env->star = val;
        break;
    case MSR_PAT:
        env->pat = val;
        break;
    case MSR_IA32_PKRS:
        if (val & 0xFFFFFFFF00000000ull) {
            goto error;
        }
        env->pkrs = val;
        tlb_flush(cs);
        break;
    case MSR_VM_HSAVE_PA:
        if (val & (0xfff | ((~0ULL) << env_archcpu(env)->phys_bits))) {
            goto error;
        }
        env->vm_hsave = val;
        break;
#ifdef TARGET_X86_64
    case MSR_LSTAR:
        env->lstar = val;
        break;
    case MSR_CSTAR:
        env->cstar = val;
        break;
    case MSR_FMASK:
        env->fmask = val;
        break;
    case MSR_FSBASE:
        env->segs[R_FS].base = val;
        break;
    case MSR_GSBASE:
        env->segs[R_GS].base = val;
        break;
    case MSR_KERNELGSBASE:
        env->kernelgsbase = val;
        break;
#endif
    case MSR_MTRRphysBase(0):
    case MSR_MTRRphysBase(1):
    case MSR_MTRRphysBase(2):
    case MSR_MTRRphysBase(3):
    case MSR_MTRRphysBase(4):
    case MSR_MTRRphysBase(5):
    case MSR_MTRRphysBase(6):
    case MSR_MTRRphysBase(7):
        env->mtrr_var[((uint32_t)env->regs[R_ECX] -
                       MSR_MTRRphysBase(0)) / 2].base = val;
        break;
    case MSR_MTRRphysMask(0):
    case MSR_MTRRphysMask(1):
    case MSR_MTRRphysMask(2):
    case MSR_MTRRphysMask(3):
    case MSR_MTRRphysMask(4):
    case MSR_MTRRphysMask(5):
    case MSR_MTRRphysMask(6):
    case MSR_MTRRphysMask(7):
        env->mtrr_var[((uint32_t)env->regs[R_ECX] -
                       MSR_MTRRphysMask(0)) / 2].mask = val;
        break;
    case MSR_MTRRfix64K_00000:
        env->mtrr_fixed[(uint32_t)env->regs[R_ECX] -
                        MSR_MTRRfix64K_00000] = val;
        break;
    case MSR_MTRRfix16K_80000:
    case MSR_MTRRfix16K_A0000:
        env->mtrr_fixed[(uint32_t)env->regs[R_ECX] -
                        MSR_MTRRfix16K_80000 + 1] = val;
        break;
    case MSR_MTRRfix4K_C0000:
    case MSR_MTRRfix4K_C8000:
    case MSR_MTRRfix4K_D0000:
    case MSR_MTRRfix4K_D8000:
    case MSR_MTRRfix4K_E0000:
    case MSR_MTRRfix4K_E8000:
    case MSR_MTRRfix4K_F0000:
    case MSR_MTRRfix4K_F8000:
        env->mtrr_fixed[(uint32_t)env->regs[R_ECX] -
                        MSR_MTRRfix4K_C0000 + 3] = val;
        break;
    case MSR_MTRRdefType:
        env->mtrr_deftype = val;
        break;
    case MSR_MCG_STATUS:
        env->mcg_status = val;
        break;
    case MSR_MCG_CTL:
        if ((env->mcg_cap & MCG_CTL_P)
            && (val == 0 || val == ~(uint64_t)0)) {
            env->mcg_ctl = val;
        }
        break;
    case MSR_TSC_AUX:
        env->tsc_aux = val;
        break;
    case MSR_IA32_MISC_ENABLE:
        env->msr_ia32_misc_enable = val;
        break;
    case MSR_IA32_BNDCFGS:
        /* FIXME: #GP if reserved bits are set.  */
        /* FIXME: Extend highest implemented bit of linear address.  */
        env->msr_bndcfgs = val;
        cpu_sync_bndcs_hflags(env);
        break;
    case MSR_APIC_START ... MSR_APIC_END: {
        int ret;
        int index = (uint32_t)env->regs[R_ECX] - MSR_APIC_START;

        {
            BQL_LOCK_GUARD();
            ret = apic_msr_write(env_archcpu(env)->apic_state, index, val);
        }
        if (ret < 0) {
            goto error;
        }

        break;
    }
    default:
        if ((uint32_t)env->regs[R_ECX] >= MSR_MC0_CTL
            && (uint32_t)env->regs[R_ECX] < MSR_MC0_CTL +
            (4 * env->mcg_cap & 0xff)) {
            uint32_t offset = (uint32_t)env->regs[R_ECX] - MSR_MC0_CTL;
            if ((offset & 0x3) != 0
                || (val == 0 || val == ~(uint64_t)0)) {
                env->mce_banks[offset] = val;
            }
            break;
        }
        /* XXX: exception? */
        break;
    }
    return;
error:
    raise_exception_err_ra(env, EXCP0D_GPF, 0, GETPC());
}

void helper_rdmsr(CPUX86State *env)
{
    X86CPU *x86_cpu = env_archcpu(env);
    uint64_t val;

    cpu_svm_check_intercept_param(env, SVM_EXIT_MSR, 0, GETPC());

    switch ((uint32_t)env->regs[R_ECX]) {
    case MSR_IA32_SYSENTER_CS:
        val = env->sysenter_cs;
        break;
    case MSR_IA32_SYSENTER_ESP:
        val = env->sysenter_esp;
        break;
    case MSR_IA32_SYSENTER_EIP:
        val = env->sysenter_eip;
        break;
    case MSR_IA32_APICBASE:
        val = cpu_get_apic_base(env_archcpu(env)->apic_state);
        break;
    case MSR_EFER:
        val = env->efer;
        break;
    case MSR_STAR:
        val = env->star;
        break;
    case MSR_PAT:
        val = env->pat;
        break;
    case MSR_IA32_PKRS:
        val = env->pkrs;
        break;
    case MSR_VM_HSAVE_PA:
        val = env->vm_hsave;
        break;
    case MSR_IA32_PERF_STATUS:
        /* tsc_increment_by_tick */
        val = 1000ULL;
        /* CPU multiplier */
        val |= (((uint64_t)4ULL) << 40);
        break;
#ifdef TARGET_X86_64
    case MSR_LSTAR:
        val = env->lstar;
        break;
    case MSR_CSTAR:
        val = env->cstar;
        break;
    case MSR_FMASK:
        val = env->fmask;
        break;
    case MSR_FSBASE:
        val = env->segs[R_FS].base;
        break;
    case MSR_GSBASE:
        val = env->segs[R_GS].base;
        break;
    case MSR_KERNELGSBASE:
        val = env->kernelgsbase;
        break;
    case MSR_TSC_AUX:
        val = env->tsc_aux;
        break;
#endif
    case MSR_SMI_COUNT:
        val = env->msr_smi_count;
        break;
    case MSR_MTRRphysBase(0):
    case MSR_MTRRphysBase(1):
    case MSR_MTRRphysBase(2):
    case MSR_MTRRphysBase(3):
    case MSR_MTRRphysBase(4):
    case MSR_MTRRphysBase(5):
    case MSR_MTRRphysBase(6):
    case MSR_MTRRphysBase(7):
        val = env->mtrr_var[((uint32_t)env->regs[R_ECX] -
                             MSR_MTRRphysBase(0)) / 2].base;
        break;
    case MSR_MTRRphysMask(0):
    case MSR_MTRRphysMask(1):
    case MSR_MTRRphysMask(2):
    case MSR_MTRRphysMask(3):
    case MSR_MTRRphysMask(4):
    case MSR_MTRRphysMask(5):
    case MSR_MTRRphysMask(6):
    case MSR_MTRRphysMask(7):
        val = env->mtrr_var[((uint32_t)env->regs[R_ECX] -
                             MSR_MTRRphysMask(0)) / 2].mask;
        break;
    case MSR_MTRRfix64K_00000:
        val = env->mtrr_fixed[0];
        break;
    case MSR_MTRRfix16K_80000:
    case MSR_MTRRfix16K_A0000:
        val = env->mtrr_fixed[(uint32_t)env->regs[R_ECX] -
                              MSR_MTRRfix16K_80000 + 1];
        break;
    case MSR_MTRRfix4K_C0000:
    case MSR_MTRRfix4K_C8000:
    case MSR_MTRRfix4K_D0000:
    case MSR_MTRRfix4K_D8000:
    case MSR_MTRRfix4K_E0000:
    case MSR_MTRRfix4K_E8000:
    case MSR_MTRRfix4K_F0000:
    case MSR_MTRRfix4K_F8000:
        val = env->mtrr_fixed[(uint32_t)env->regs[R_ECX] -
                              MSR_MTRRfix4K_C0000 + 3];
        break;
    case MSR_MTRRdefType:
        val = env->mtrr_deftype;
        break;
    case MSR_MTRRcap:
        if (env->features[FEAT_1_EDX] & CPUID_MTRR) {
            val = MSR_MTRRcap_VCNT | MSR_MTRRcap_FIXRANGE_SUPPORT |
                MSR_MTRRcap_WC_SUPPORTED;
        } else {
            /* XXX: exception? */
            val = 0;
        }
        break;
    case MSR_IA32_EBL_CR_POWERON:
        val = 0xc5040000;
        break;
    case MSR_MCG_CAP:
        val = env->mcg_cap;
        break;
    case MSR_MCG_CTL:
        if (env->mcg_cap & MCG_CTL_P) {
            val = env->mcg_ctl;
        } else {
            val = 0;
        }
        break;
    case MSR_MCG_STATUS:
        val = env->mcg_status;
        break;
    case MSR_IA32_MISC_ENABLE:
        val = env->msr_ia32_misc_enable;
        break;
    case MSR_IA32_BNDCFGS:
        val = env->msr_bndcfgs;
        break;
     case MSR_IA32_UCODE_REV:
        val = x86_cpu->ucode_rev;
        break;
    case MSR_CORE_THREAD_COUNT: {
        val = cpu_x86_get_msr_core_thread_count(x86_cpu);
        break;
    }
    case MSR_APIC_START ... MSR_APIC_END: {
        int ret;
        int index = (uint32_t)env->regs[R_ECX] - MSR_APIC_START;

        {
            BQL_LOCK_GUARD();
            ret = apic_msr_read(x86_cpu->apic_state, index, &val);
        }
        if (ret < 0) {
            raise_exception_err_ra(env, EXCP0D_GPF, 0, GETPC());
        }

        break;
    }
    default:
        if ((uint32_t)env->regs[R_ECX] >= MSR_MC0_CTL
            && (uint32_t)env->regs[R_ECX] < MSR_MC0_CTL +
            (4 * env->mcg_cap & 0xff)) {
            uint32_t offset = (uint32_t)env->regs[R_ECX] - MSR_MC0_CTL;
            val = env->mce_banks[offset];
            break;
        }
        /* XXX: exception? */
        val = 0;
        break;
    }
    env->regs[R_EAX] = (uint32_t)(val);
    env->regs[R_EDX] = (uint32_t)(val >> 32);
}

void helper_flush_page(CPUX86State *env, target_ulong addr)
{
    tlb_flush_page(env_cpu(env), addr);
}

G_NORETURN void helper_hlt(CPUX86State *env)
{
    CPUState *cs = env_cpu(env);

    do_end_instruction(env);
    cs->halted = 1;
    cs->exception_index = EXCP_HLT;
    cpu_loop_exit(cs);
}

void helper_monitor(CPUX86State *env, target_ulong ptr)
{
    if ((uint32_t)env->regs[R_ECX] != 0) {
        raise_exception_ra(env, EXCP0D_GPF, GETPC());
    }
    /* XXX: store address? */
    cpu_svm_check_intercept_param(env, SVM_EXIT_MONITOR, 0, GETPC());
}

G_NORETURN void helper_mwait(CPUX86State *env, int next_eip_addend)
{
    CPUState *cs = env_cpu(env);

    if ((uint32_t)env->regs[R_ECX] != 0) {
        raise_exception_ra(env, EXCP0D_GPF, GETPC());
    }
    cpu_svm_check_intercept_param(env, SVM_EXIT_MWAIT, 0, GETPC());
    env->eip += next_eip_addend;

    /* XXX: not complete but not completely erroneous */
    if (cs->cpu_index != 0 || CPU_NEXT(cs) != NULL) {
        helper_pause(env);
    } else {
        helper_hlt(env);
    }
}

/* The delay loop's count at [ESP + disp] (translate.c
 * xemu_countdown_candidate; the block's instructions are paid for and
 * none has run): down by the iterations it and the budget still have,
 * less the one the block runs, when it is plain RAM the block's own
 * store would write without more ado. */
void helper_xemu_countdown(CPUX86State *env, uint32_t disp)
{
    CPUState *cpu = env_cpu(env);
    uint32_t addr = (uint32_t)env->regs[R_ESP] + disp;
    uint32_t count, skip;
    uint16_t low;
    CPUTLBEntryFull *full;
    void *host;

    if ((addr & ~TARGET_PAGE_MASK) > TARGET_PAGE_SIZE - 4 ||
        probe_access_full_mmu(env, addr, 4, MMU_DATA_STORE,
                              cpu_mmu_index(cpu, false), &host, &full) ||
        !host) {
        return;
    }
    low = retro_atomic_load_relaxed_u16(&cpu->neg.icount_decr.u16.low);
    count = ldl_le_p(host);
    skip = MIN(count - 1, (uint32_t)low / 4);
    if (skip) {
        stl_le_p(host, count - skip);
        retro_atomic_store_relaxed_u16(&cpu->neg.icount_decr.u16.low,
                                       low - 4 * skip);
    }
}
