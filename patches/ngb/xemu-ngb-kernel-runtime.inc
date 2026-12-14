static bool ngb_mm_read(void *opaque, uint32_t va, void *out, size_t n)
{
    return n <= UINT_MAX && startup_read(opaque, va, out, (unsigned)n);
}
/* Bind a descriptor to exactly one complete native contiguous allocation.
 * Reading a mapped upper page is insufficient: free PFNs and another block's
 * interior are not owned by this reservation. No writes or retained views. */
static bool ngb_mm_allocation_valid(Doa3UpperRead read, void *opaque,
                                    uint32_t physical, uint32_t bytes)
{
    NgbUpperRole role={physical};
    return bytes==NGB_COMMON_ROLE_BYTES && physical && ngb_kernel_role_attest(read,opaque,&role);
}
bool xemu_ngb_kernel_allocation(uint32_t physical, uint32_t bytes)
{
    if(!first_cpu || !ngb_mm_ready_state || ngb_mm_pending_state ||
       MACHINE(qdev_get_machine())->ram_size!=UINT64_C(0x08000000))return false;
    Doa3StartupMemory m={.cpu=first_cpu};
    return ngb_mm_allocation_valid(ngb_mm_read,&m,physical,bytes);
}
uint32_t xemu_ngb_kernel_allocator(void)
{
    return ngb_mm_ready_state ? DOA3_UPPER_CODE : 0;
}
bool xemu_ngb_kernel_pending(void) { return ngb_mm_pending_state; }
bool xemu_ngb_kernel_ready(void) { return ngb_mm_ready_state; }
static bool ngb_mm_context(CPUX86State *e)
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
bool xemu_ngb_kernel_restore(bool extended_layout)
{
    xemu_ngb_retire_cancel();
    if (!first_cpu || ngb_mm_pending_state) return false;
    Doa3StartupMemory m = { .cpu = first_cpu };
    bool ok;
    if (extended_layout) {
        ok = ngb_mm_requested && xemu_ngb_expansion_enabled() &&
             ngb_mm_context(&X86_CPU(first_cpu)->env) &&
             MACHINE(qdev_get_machine())->ram_size == UINT64_C(0x08000000) &&
             doa3_kernel_boot_attest(ngb_mm_read, &m);
        ngb_mm_ready_state = ok;
        ngb_mm_set_entry(0);
    } else {
        /* An ordinary/pre-MM snapshot cannot conceal an installed extension. */
        uint8_t expected[4096], actual[256];
        bool concealed = doa3_boot_source(ngb_mm_read, &m, true) &&
            doa3_boot_image(ngb_mm_read, &m, expected);
        for (unsigned i = 0; concealed && i < sizeof(expected); i += sizeof(actual))
            concealed = ngb_mm_read(&m, DOA3_UPPER_CODE + i, actual, sizeof(actual)) &&
                        !memcmp(actual, expected + i, sizeof(actual));
        ok = !concealed;
        ngb_mm_ready_state = false;
        ngb_mm_set_entry(ok && ngb_mm_requested ?
                           DOA3_MM_BOOT_ENTRY : 0);
    }
    return ok;
}

static unsigned ngb_handoff_provider;
static NgbHandoffTicket ngb_handoff_ticket;
static void ngb_kernel_runtime_entry(CPUState *cpu, uint64_t pc)
{
    if (!pc || pc != xemu_ngb_mm_init_entry) return;
    CPUX86State *e = &X86_CPU(cpu)->env;
    Doa3StartupMemory m = { .cpu = cpu };
    bool flat = ngb_mm_context(e);
    if (pc == DOA3_MM_BOOT_ENTRY) {
        Doa3KernelBootPlan plan;
        uint8_t stack[132];
        uint32_t sp = e->regs[R_ESP];
        ngb_handoff_provider=0;
        enum NgbHandoffResult transfer=xemu_ngb_retire_prepare(ngb_mm_read,&m,
            MACHINE(qdev_get_machine())->ram_size,(uint32_t)pc,
            (xemu_ngb_expansion_enabled()||ngb_mm_cleanup_state),true,&plan,&ngb_handoff_ticket);
        if(transfer==NGB_HANDOFF_PREPARED)ngb_handoff_provider=1;
        if(transfer==NGB_HANDOFF_ABSENT) {
            transfer=xemu_doa3_retire_prepare(ngb_mm_read,&m,MACHINE(qdev_get_machine())->ram_size,
                (uint32_t)pc,(xemu_ngb_expansion_enabled()||ngb_mm_cleanup_state),&plan,&ngb_handoff_ticket);
            if(transfer==NGB_HANDOFF_PREPARED)ngb_handoff_provider=2;
        }
        bool prepared=transfer==NGB_HANDOFF_PREPARED || (transfer==NGB_HANDOFF_ABSENT && !ngb_mm_cleanup_state &&
            doa3_kernel_boot_prepare(ngb_mm_read,&m,MACHINE(qdev_get_machine())->ram_size,
                (uint32_t)pc,(xemu_ngb_expansion_enabled()||ngb_mm_cleanup_state),&plan));
        bool ok = flat && prepared && sp >= 128 &&
            ngb_mm_read(&m, sp - 128, stack, sizeof(stack)) &&
            doa3_boot_u32(stack + 128) == UINT32_C(0x80015743);
        const uint32_t va[] = { DOA3_UPPER_CODE, DOA3_MM_BOOT_CALL,
                               DOA3_MM_BOOT_PDE_LIMIT };
        const unsigned n[] = { 4096, 5, 4 };
        const uint32_t expected_pa[] = { 0x04011000, 0x0001e90e, 0x0001e934 };
        uint32_t pa[3];
        for (unsigned i = 0; ok && i < 3; i++) {
            ok = ngb_translate(e, va[i], false, &pa[i]) &&
                 pa[i] == expected_pa[i] &&
                 ngb_physical_ram(pa[i], n[i]) &&
                 (pa[i] & 4095) + n[i] <= 4096;
            for (unsigned j = 0; ok && j < m.tables; j++)
                ok = (pa[i] & ~4095u) != m.table[j];
            for (unsigned j = 0; ok && j < 2; j++) {
                uint32_t stack_pa;
                ok = ngb_translate(e, sp - (j ? 1 : 128), true, &stack_pa) &&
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
            ngb_mm_pending_state = true;
            ngb_mm_set_entry(DOA3_MM_BOOT_FINISH);
        } else {
            if(ngb_handoff_provider==1)xemu_ngb_retire_cancel();
            if(ngb_handoff_provider==2)xemu_doa3_retire_cancel();
            xemu_ngb_expansion_set_reservation_required(false);
                ngb_mm_set_entry(0);
        }
        cpu_loop_exit_noexc(cpu);
    }
    if (pc == DOA3_MM_BOOT_FINISH) {
        bool ok = flat && ngb_mm_pending_state &&
                  doa3_kernel_boot_attest(ngb_mm_read, &m);
        uint32_t pa;
        if (ok) ok = ngb_translate(e, DOA3_MM_BOOT_CALL, false, &pa) &&
                     pa == UINT32_C(0x0001e90e) && ngb_physical_ram(pa, 5);
        if (ok) {
            static const uint8_t original[] = { 0xb8, 0x67, 0, 0xff, 3 };
            MemTxResult r = address_space_write(&address_space_memory, pa,
                MEMTXATTRS_UNSPECIFIED, original, sizeof(original));
            g_assert(r == MEMTX_OK);
        }
        if(ok&&ngb_handoff_provider==1)ok=xemu_ngb_retire_finish(&ngb_handoff_ticket,true,ngb_mm_read,&m);
        if(ok&&ngb_handoff_provider==2)ok=xemu_doa3_retire_finish(&ngb_handoff_ticket,ngb_mm_read,&m);
        if(ok&&ngb_mm_cleanup_state) {
            ngb_mm_empty_installed=true;ngb_mm_cleanup_state=false;
        }
        ngb_mm_ready_state = ok;
        ngb_mm_pending_state = false;
        if (!ok) {
            xemu_ngb_expansion_set_reservation_required(false);
            error_report("NGB upper RAM bootstrap ownership validation failed; CPU stopped");
            vm_stop(RUN_STATE_INTERNAL_ERROR);
        }
        ngb_mm_set_entry(0);
        cpu_loop_exit_noexc(cpu);
    }
}
