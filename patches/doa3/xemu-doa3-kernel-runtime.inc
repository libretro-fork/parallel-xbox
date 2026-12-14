/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "xemu-doa3-kernel-owners.h"

static bool doa3_mm_read(void *opaque, uint32_t va, void *out, size_t n)
{
    return n <= UINT_MAX && startup_read(opaque, va, out, (unsigned)n);
}
/* Bind a descriptor to exactly one complete native contiguous allocation.
 * Reading a mapped upper page is insufficient: free PFNs and another block's
 * interior are not owned by this reservation. No writes or retained views. */
static bool doa3_mm_allocation_valid(Doa3UpperRead read, void *opaque,
                                    uint32_t physical, uint32_t bytes)
{
    const uint32_t count=UINT32_C(0x1010), first=physical>>12;
    if (!read || bytes!=UINT32_C(0x01010000) || (physical&4095) ||
        first<UINT32_C(0x4012) || first>UINT32_C(0x8000)-count)return false;
    uint8_t b[4];uint32_t pte;
    if(first>UINT32_C(0x4012)) {
        if(!read(opaque,UINT32_C(0x83ff0000)+(first-1)*4,b,4))return false;
        pte=doa3_boot_u32(b);
        if((pte&1) && (!(pte&0x200) ||
            (pte&UINT32_C(0xfffff000))!=(first-1)*4096 ||
            (pte&~UINT32_C(0xfffff260))!=3))return false;
    }
    for(uint32_t i=0;i<count;i++) {
        if(!read(opaque,UINT32_C(0x83ff0000)+(first+i)*4,b,4))return false;
        pte=doa3_boot_u32(b);
        if((pte&UINT32_C(0xfffff000))!=(first+i)*4096 ||
           (pte&~UINT32_C(0xfffff260))!=3 ||
           !!(pte&0x200)!=(i==count-1))return false;
    }
    return true;
}
bool xemu_doa3_kernel_allocation(uint32_t physical, uint32_t bytes)
{
    if(!first_cpu || !doa3_mm_ready_state || doa3_mm_pending_state ||
       MACHINE(qdev_get_machine())->ram_size!=UINT64_C(0x08000000))return false;
    Doa3StartupMemory m={.cpu=first_cpu};
    return doa3_mm_allocation_valid(doa3_mm_read,&m,physical,bytes);
}
uint32_t xemu_doa3_kernel_allocator(void)
{
    return doa3_mm_ready_state ? DOA3_UPPER_CODE : 0;
}
bool xemu_doa3_kernel_pending(void) { return doa3_mm_pending_state; }
bool xemu_doa3_kernel_ready(void) { return doa3_mm_ready_state; }
bool xemu_doa3_mm_claimed(void)
{return doa3_mm_requested||doa3_mm_ready_state||doa3_mm_pending_state||xemu_doa3_mm_init_entry;}
static bool doa3_mm_context(CPUX86State *e)
{
    return !(e->hflags & HF_CPL_MASK) && !e->segs[R_CS].base &&
        !e->segs[R_SS].base &&
        (e->hflags & (HF_CS32_MASK | HF_SS32_MASK)) ==
                    (HF_CS32_MASK | HF_SS32_MASK) &&
        (e->cr[3] & ~4095u) == 0xf000 &&
        (e->cr[0] & (CR0_PE_MASK | CR0_PG_MASK | CR0_WP_MASK)) ==
                    (CR0_PE_MASK | CR0_PG_MASK | CR0_WP_MASK) &&
        (e->cr[4] & CR4_PSE_MASK) && !(e->cr[4] & CR4_PAE_MASK);
}
bool xemu_doa3_kernel_restore(bool extended_layout)
{
    xemu_doa3_retire_cancel();
    if (!first_cpu || doa3_mm_pending_state) return false;
    Doa3StartupMemory m = { .cpu = first_cpu };
    bool ok;
    if (extended_layout) {
        ok = doa3_mm_requested && xemu_doa3_expansion_enabled() &&
             doa3_mm_context(&X86_CPU(first_cpu)->env) &&
             MACHINE(qdev_get_machine())->ram_size == UINT64_C(0x08000000) &&
             doa3_kernel_boot_attest(doa3_mm_read, &m);
        doa3_mm_ready_state = ok;
        doa3_mm_set_entry(0);
    } else {
        /* An ordinary/pre-MM snapshot cannot conceal an installed extension. */
        uint8_t expected[4096], actual[256];
        bool concealed = doa3_boot_source(doa3_mm_read, &m, true) &&
            doa3_boot_image(doa3_mm_read, &m, expected);
        for (unsigned i = 0; concealed && i < sizeof(expected); i += sizeof(actual))
            concealed = doa3_mm_read(&m, DOA3_UPPER_CODE + i, actual, sizeof(actual)) &&
                        !memcmp(actual, expected + i, sizeof(actual));
        ok = !concealed;
        doa3_mm_ready_state = false;
        doa3_mm_set_entry(ok && doa3_mm_requested ?
                           DOA3_MM_BOOT_ENTRY : 0);
    }
    return ok;
}

static unsigned doa3_handoff_provider;
static NgbHandoffTicket doa3_handoff_ticket;
static CPUState *doa3_handoff_cpu;
static uint64_t doa3_handoff_pc;
static bool doa3_handoff_cpu_context(bool finishing)
{
    uint64_t expected=finishing?DOA3_MM_BOOT_FINISH:DOA3_MM_BOOT_ENTRY;
    return first_cpu && current_cpu==first_cpu && doa3_handoff_cpu==first_cpu &&
        bql_locked() && doa3_handoff_pc==expected && xemu_doa3_mm_init_entry==expected &&
        doa3_mm_context(&X86_CPU(first_cpu)->env);
}
static void doa3_kernel_runtime_entry(CPUState *cpu, uint64_t pc)
{
    if (!pc || pc != xemu_doa3_mm_init_entry) return;
    doa3_handoff_cpu=cpu;doa3_handoff_pc=pc;
    CPUX86State *e = &X86_CPU(cpu)->env;
    Doa3StartupMemory m = { .cpu = cpu };
    bool flat = doa3_mm_context(e);
    if (pc == DOA3_MM_BOOT_ENTRY) {
        Doa3KernelBootPlan plan;
        uint8_t stack[132];
        uint32_t sp = e->regs[R_ESP];
        doa3_handoff_provider=0;
        enum NgbHandoffResult transfer=xemu_ngb_retire_prepare(doa3_mm_read,&m,
            MACHINE(qdev_get_machine())->ram_size,(uint32_t)pc,
            xemu_doa3_expansion_enabled(),false,&plan,&doa3_handoff_ticket);
        if(transfer==NGB_HANDOFF_PREPARED)doa3_handoff_provider=1;
        Doa3UpperLayout retiring;
        bool typed=xemu_doa3_motion_retiring_layout(&retiring);
        bool prepared=transfer==NGB_HANDOFF_PREPARED || (transfer==NGB_HANDOFF_ABSENT &&
            (typed ? doa3_kernel_layout_prepare(doa3_mm_read,&m,
                MACHINE(qdev_get_machine())->ram_size,(uint32_t)pc,
                xemu_doa3_expansion_enabled(),&retiring,&plan) :
             doa3_kernel_boot_prepare(doa3_mm_read,&m,
                MACHINE(qdev_get_machine())->ram_size,(uint32_t)pc,
                xemu_doa3_expansion_enabled(),&plan)));
        bool ok = flat && prepared && sp >= 128 &&
            doa3_mm_read(&m, sp - 128, stack, sizeof(stack)) &&
            doa3_boot_u32(stack + 128) == UINT32_C(0x80015743);
        const uint32_t va[] = { DOA3_UPPER_CODE, DOA3_MM_BOOT_CALL,
                               DOA3_MM_BOOT_PDE_LIMIT };
        const unsigned n[] = { 4096, 5, 4 };
        const uint32_t expected_pa[] = { 0x04011000, 0x0001e90e, 0x0001e934 };
        uint32_t pa[3];
        for (unsigned i = 0; ok && i < 3; i++) {
            ok = translate(e, va[i], false, &pa[i]) &&
                 pa[i] == expected_pa[i] &&
                 physical_ram(pa[i], n[i]) &&
                 (pa[i] & 4095) + n[i] <= 4096;
            for (unsigned j = 0; ok && j < m.tables; j++)
                ok = (pa[i] & ~4095u) != m.table[j];
            for (unsigned j = 0; ok && j < 2; j++) {
                uint32_t stack_pa;
                ok = translate(e, sp - (j ? 1 : 128), true, &stack_pa) &&
                     (pa[i] & ~4095u) != (stack_pa & ~4095u);
            }
            for (unsigned j = 0; ok && j < i; j++)
                ok = (uint64_t)pa[i] + n[i] <= pa[j] ||
                     (uint64_t)pa[j] + n[j] <= pa[i];
        }
        if (ok) {
            const uint8_t *b[] = { plan.image, plan.call, plan.limit };
            for (unsigned i = 0; i < 3; i++) {
                MemTxResult r = address_space_write(&address_space_memory, pa[i],
                    MEMTXATTRS_UNSPECIFIED, b[i], n[i]);
                g_assert(r == MEMTX_OK);
            }
            doa3_mm_pending_state = true;
            doa3_mm_set_entry(DOA3_MM_BOOT_FINISH);
        } else {
            if(doa3_handoff_provider)xemu_ngb_retire_cancel();
            xemu_doa3_expansion_set_reservation_required(false);
            xemu_doa3_motion_boot_finished(false);
            doa3_mm_set_entry(0);
        }
        doa3_handoff_cpu=NULL;doa3_handoff_pc=0;
        cpu_loop_exit_noexc(cpu);
    }
    if (pc == DOA3_MM_BOOT_FINISH) {
        bool ok = flat && doa3_mm_pending_state &&
                  doa3_kernel_boot_attest(doa3_mm_read, &m);
        uint32_t pa;
        if (ok) ok = translate(e, DOA3_MM_BOOT_CALL, false, &pa) &&
                     pa == UINT32_C(0x0001e90e) && physical_ram(pa, 5);
        if (ok) {
            static const uint8_t original[] = { 0xb8, 0x67, 0, 0xff, 3 };
            MemTxResult r = address_space_write(&address_space_memory, pa,
                MEMTXATTRS_UNSPECIFIED, original, sizeof(original));
            g_assert(r == MEMTX_OK);
        }
        if(ok&&doa3_handoff_provider)ok=xemu_ngb_retire_finish(&doa3_handoff_ticket,false,doa3_mm_read,&m);
        doa3_mm_ready_state = ok;
        doa3_mm_pending_state = false;
        xemu_doa3_motion_boot_finished(ok);
        if (!ok) {
            xemu_doa3_expansion_set_reservation_required(false);
            error_report("DOA3 upper RAM bootstrap ownership validation failed; CPU stopped");
            vm_stop(RUN_STATE_INTERNAL_ERROR);
        }
        doa3_mm_set_entry(0);
        doa3_handoff_cpu=NULL;doa3_handoff_pc=0;
        cpu_loop_exit_noexc(cpu);
    }
}
