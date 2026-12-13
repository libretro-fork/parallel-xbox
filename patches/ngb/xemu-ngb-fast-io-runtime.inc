/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reuse the bounded page/alias reader, not any DOA3 patch recipe or state.
 * This call runs before the first NGB instruction with the sole vCPU stopped. */
static bool ngb_fast_io_entry_apply(CPUState *cpu)
{
    Doa3StartupMemory m = {.cpu = cpu};
    NgbFastIoPlan plan;
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint8_t h[0x178], cert[0x1dc], stack[24], entry;
    if ((e->hflags & HF_CPL_MASK) || e->segs[R_CS].base ||
        e->regs[R_ESP] < sizeof(stack) ||
        !startup_read(&m, 0x10000, h, sizeof(h)) ||
        !startup_read(&m, 0x10184, cert, sizeof(cert)) ||
        !ngb_fast_io_probe(h, sizeof(h), cert, sizeof(cert)) ||
        !startup_read(&m, NGB_FAST_IO_ENTRY, &entry, 1) ||
        !startup_read(&m, e->regs[R_ESP] - sizeof(stack), stack, sizeof(stack)) ||
        !ngb_fast_io_plan(startup_read, &m, true, &plan)) return false;
    if (plan.count && plan.count != NGB_FAST_IO_SITES) return false;
    uint32_t physical[NGB_FAST_IO_SITES];
    for (unsigned i = 0; i < plan.count; i++) {
        const NgbFastIoIntent *w = &plan.writes[i];
        if (!w->size || w->size > sizeof(w->bytes) ||
            w->address != ngb_fast_io_sites[i].address ||
            w->size != ngb_fast_io_sites[i].size ||
            memcmp(w->bytes, ngb_fast_io_sites[i].owned, w->size) ||
            (w->address & 4095) + w->size > 4096 ||
            !translate(e, w->address, false, &physical[i]) ||
            !physical_ram(physical[i], w->size)) return false;
        /* Publication must address the same source generation we checked. */
        bool same_source = false;
        for (unsigned j = 0; j < m.count; j++)
            if (m.map[j].va == (w->address & ~4095u))
                same_source = m.map[j].pa == (physical[i] & ~4095u);
        if (!same_source) return false;
        for (unsigned j = 0; j < m.tables; j++)
            if ((physical[i] & ~4095u) == m.table[j]) return false;
        for (unsigned s = 0; s < 2; s++) {
            uint32_t stack_page, va = e->regs[R_ESP] - (s ? 1 : sizeof(stack));
            if (!translate(e, va, false, &stack_page) ||
                (physical[i] & ~4095u) == (stack_page & ~4095u)) return false;
        }
        uint32_t entry_page;
        if (!translate(e, NGB_FAST_IO_ENTRY, false, &entry_page) ||
            (physical[i] & ~4095u) == (entry_page & ~4095u)) return false;
        for (unsigned j = 0; j < i; j++)
            if ((uint64_t)physical[i] < (uint64_t)physical[j] + plan.writes[j].size &&
                (uint64_t)physical[j] < (uint64_t)physical[i] + w->size) return false;
    }
    /* Original game metadata, CRI buffers, worker handles and native completion
     * remain game-owned. These stores publish only guarded code and path data. */
    for (unsigned i = 0; i < plan.count; i++) {
        const NgbFastIoIntent *w = &plan.writes[i];
        MemTxResult r = address_space_write(&address_space_memory, physical[i],
                              MEMTXATTRS_UNSPECIFIED, w->bytes, w->size);
        g_assert(r == MEMTX_OK);
    }
    return true;
}
