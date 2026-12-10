/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included after motion-runtime.inc. All entry/state calls run with the CPU
 * stopped under BQL. Guest RAM owns the canonical image and metadata; host
 * fields contain only bounded identities and in-flight continuation tokens. */
#include "block/libretro-disk-view.h"
#include "qemu/timer.h"
#include "xemu-doa3-retain-meta.h"
#include "xemu-doa3-retain-payload.h"

static void doa3_retain_set_hooks(bool enabled);
enum { RETAIN_BANKS_BYTES = 0x800000, RETAIN_META_OFFSET = 0x9b2000 };
typedef struct {
    bool pending, hit, retry;
    uint32_t read_sp, fix_sp, cr3, ret, callback, bank_word;
    const Doa3RetainProfile *profile;
    Doa3RetainContext context;
} Doa3RetainFlight;
static struct {
    uint32_t physical;
    bool claimed, filling;
    unsigned fill_bank;
    Doa3RetainMeta meta;
    Doa3RetainFlight bank[4];
} retain_runtime;
static uint64_t retain_process_cookie;
static uint8_t retain_payload_scratch[DOA3_RETAIN_PAYLOAD_SCRATCH_BYTES];

static uint32_t retain_origin(void)
{
    return UINT32_C(0x80000000) + retain_runtime.physical + RETAIN_BANKS_BYTES;
}
static uint32_t retain_meta_address(void)
{
    return UINT32_C(0x80000000) + retain_runtime.physical + RETAIN_META_OFFSET;
}
static bool retain_read(void *opaque, uint32_t va, void *out, unsigned n)
{
    return read_guest(&X86_CPU((CPUState *)opaque)->env, va, out, n);
}
static bool retain_extent(CPUState *cpu, uint32_t va, unsigned n)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint64_t end = (uint64_t)va + n;
    if (!n || va < UINT32_C(0x80000000) || end > UINT64_C(0x88000000)) {
        return false;
    }
    while (n) {
        uint32_t pa;
        unsigned k = MIN(n, 4096 - (va & 4095));
        if (!translate(e, va, true, &pa) || pa != va - UINT32_C(0x80000000) ||
            !physical_ram(pa, k)) {
            return false;
        }
        va += k;
        n -= k;
    }
    return true;
}
static bool retain_write(CPUState *cpu, uint32_t va, const void *data, unsigned n)
{
    const uint8_t *p = data;
    if (!retain_extent(cpu, va, n)) {
        return false;
    }
    while (n) {
        unsigned k = MIN(n, 4096 - (va & 4095));
        if (address_space_write(&address_space_memory, va - UINT32_C(0x80000000),
                                MEMTXATTRS_UNSPECIFIED, p, k) != MEMTX_OK) {
            return false;
        }
        va += k;
        p += k;
        n -= k;
    }
    return true;
}
static void retain_stop(CPUState *cpu, const char *why)
{
    error_report("DOA3 retained motion refused: %s; CPU stopped", why);
    vm_stop(RUN_STATE_INTERNAL_ERROR);
    cpu_loop_exit_noexc(cpu);
}
static bool retain_context(Doa3RetainContext *out)
{
    DriveInfo *dvd = drive_get(IF_IDE, 0, 1);
    DriveInfo *disk = drive_get(IF_IDE, 0, 0);
    BlockBackend *d = dvd ? blk_by_legacy_dinfo(dvd) : NULL;
    BlockBackend *h = disk ? blk_by_legacy_dinfo(disk) : NULL;
    if (!d || !h || !lr_disk_is_xbox_disc(d)) {
        return false;
    }
    if (!retain_process_cookie) {
        /* Process uniqueness, not an authentication secret. It deliberately
         * survives content reset and is never imported from a savestate. */
        retain_process_cookie = ((uint64_t)qemu_clock_get_ns(QEMU_CLOCK_HOST) << 16) ^
            (uint64_t)g_get_monotonic_time() ^ (uintptr_t)&retain_runtime;
        if (!retain_process_cookie) {
            retain_process_cookie = 1;
        }
    }
    *out = (Doa3RetainContext){lr_disk_read_identity(d), lr_disk_read_identity(h),
        blk_get_guest_write_generation(h), retain_process_cookie};
    return out->dvd_media_id && out->hdd_media_id;
}
static const struct { uint32_t address; unsigned bytes; uint64_t hash; }
retain_loader_sources[] = {
    /* Original actual game-mode consumer, distinct from motion category. */
    {0x79b1a, 34, UINT64_C(0x7d9bc92ff60735cf)},
    {0x7e030, 55, UINT64_C(0xdf06960e52475051)},
    {0x7e720, 128, UINT64_C(0xce03fa0f0ce39b22)},
    {0x7e7a0, 46, UINT64_C(0x278ee4b32df55c2c)},
    {0x7e860, 88, UINT64_C(0x968dde9879643667)},
    /* Keep the complete80020 body through RET80065. Blink owns only the
     * following10 padding bytes;80070..8009f retain their original guards. */
    {0x80020, 70, UINT64_C(0x25f0bb64ec49a65b)},
    {0x80070, 48, UINT64_C(0xd88e61107b38f559)},
    {0x800a0, 128, UINT64_C(0x894d606f4b089fd6)},
    {0x80120, 8, UINT64_C(0xf24b78b62b70f4b6)},
};
static inline bool doa3_retain_runtime_sources(CPUState *cpu)
{
    Doa3StartupMemory m = {.cpu = cpu};
    uint8_t b[128];
    if (!doa3_mm_context(&X86_CPU(cpu)->env) ||
        !doa3_retain_sources(startup_read, &m)) {
        return false;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(retain_loader_sources); i++) {
        uint64_t hash = UINT64_C(14695981039346656037);
        unsigned n = retain_loader_sources[i].bytes;
        if (!startup_read(&m, retain_loader_sources[i].address, b, n)) {
            return false;
        }
        for (unsigned j = 0; j < n; j++) {
            hash = (hash ^ b[j]) * UINT64_C(1099511628211);
        }
        if (hash != retain_loader_sources[i].hash) {
            return false;
        }
    }
    const uint32_t globals[] = {0x4a1062, 0x4a10c8, 0x488a28};
    for (unsigned i = 0; i < ARRAY_SIZE(globals); i++) {
        if (!startup_read(&m, globals[i], b, 4)) {
            return false;
        }
    }
    for (unsigned i = 0; retain_runtime.physical && i < m.tables; i++) {
        if (m.table[i] >= retain_runtime.physical &&
            m.table[i] - retain_runtime.physical < DOA3_RETAIN_BYTES) {
            return false;
        }
    }
    for (unsigned i = 0; retain_runtime.physical && i < m.count; i++) {
        if (m.map[i].pa >= retain_runtime.physical &&
            m.map[i].pa - retain_runtime.physical < DOA3_RETAIN_BYTES) {
            return false;
        }
    }
    return true;
}
#ifndef DOA3_RETAIN_RUNTIME_SOURCES
#define DOA3_RETAIN_RUNTIME_SOURCES(cpu) doa3_retain_runtime_sources(cpu)
#endif
static bool retain_hash(CPUState *cpu, uint32_t va, unsigned n, uint64_t *out)
{
    uint8_t b[256];
    uint64_t hash = UINT64_C(14695981039346656037);
    while (n) {
        unsigned k = MIN(n, sizeof(b));
        if (!retain_read(cpu, va, b, k)) {
            return false;
        }
        for (unsigned j = 0; j < k; j++) {
            hash = (hash ^ b[j]) * UINT64_C(1099511628211);
        }
        va += k;
        n -= k;
    }
    *out = hash;
    return true;
}
static bool retain_meta_equal(const Doa3RetainMeta *a, const Doa3RetainMeta *b)
{
    return a->version == b->version && a->state == b->state &&
        a->owner_physical == b->owner_physical && a->owner_bytes == b->owner_bytes &&
        a->profile_id == b->profile_id && a->asset_id == b->asset_id &&
        a->bytes == b->bytes && a->index_bytes == b->index_bytes &&
        a->source_fnv64 == b->source_fnv64 && a->index_fnv64 == b->index_fnv64 &&
        a->fixed_fnv64 == b->fixed_fnv64 &&
        doa3_retain_context_matches(&a->context, &b->context);
}
static bool retain_tables_outside(CPUState *cpu, uint32_t va, unsigned n,
                                   uint32_t physical, unsigned bytes)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint32_t pd = e->cr[3] & ~4095u;
    uint64_t cursor = va, end = cursor + n;
    uint8_t b[4];
    if (!n || end > UINT64_C(0x100000000) ||
        (pd >= physical && pd - physical < bytes) || !physical_ram(pd, 4096)) {
        return false;
    }
    while (cursor < end) {
        if (!physical_read(pd + ((uint32_t)cursor >> 22) * 4, b, 4)) {
            return false;
        }
        uint32_t pde = ldl_le_p(b), pt = pde & ~4095u;
        if (!(pde & 1) || (!(pde & 128) &&
            ((pt >= physical && pt - physical < bytes) ||
             !physical_ram(pt, 4096)))) {
            return false;
        }
        cursor = MIN(end, (cursor | UINT64_C(0x3fffff)) + 1);
    }
    return true;
}
static bool retain_owner_maps(CPUState *cpu, uint32_t physical, unsigned bytes)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    if (!retain_extent(cpu, UINT32_C(0x80000000) + physical, bytes) ||
        !retain_tables_outside(cpu, UINT32_C(0x80000000) + physical, bytes,
                              physical, bytes)) {
        return false;
    }
    /* A source alias into final storage would be corrupted by the first fill.
     * Source recipes are page-bounded, so one translation covers each span. */
    for (unsigned group = 0; group < 2; group++) {
        unsigned count = group ? ARRAY_SIZE(retain_loader_sources) :
                                 ARRAY_SIZE(doa3_retain_source_spans);
        for (unsigned i = 0; i < count; i++) {
            uint32_t pa, va = group ? retain_loader_sources[i].address :
                                     doa3_retain_source_spans[i].address;
            if (!translate(e, va, false, &pa) ||
                !retain_tables_outside(cpu, va, 1, physical, bytes) ||
                (pa >= physical && pa - physical < bytes)) {
                return false;
            }
        }
    }
    const uint32_t globals[] = {0x4a1062, 0x4a10c8, 0x488a28};
    for (unsigned i = 0; i < ARRAY_SIZE(globals); i++) {
        uint32_t pa;
        if (!translate(e, globals[i], false, &pa) ||
            !retain_tables_outside(cpu, globals[i], 4, physical, bytes) ||
            (pa >= physical && pa - physical < bytes)) {
            return false;
        }
    }
    return e->regs[R_ESP] <= UINT32_MAX - 48 &&
        retain_tables_outside(cpu, e->regs[R_ESP], 48, physical, bytes);
}
static bool retain_metadata_write(CPUState *cpu, const Doa3RetainMeta *meta)
{
    uint8_t page[DOA3_RETAIN_META_PAGE_BYTES];
    return doa3_retain_meta_encode(page, sizeof(page), meta) &&
        retain_write(cpu, retain_meta_address(), page, sizeof(page));
}
bool xemu_doa3_retain_pending(void)
{
    if (retain_runtime.filling) {
        return true;
    }
    for (unsigned i = 0; i < 4; i++) {
        if (retain_runtime.bank[i].pending || retain_runtime.bank[i].hit ||
            retain_runtime.bank[i].retry) {
            return true;
        }
    }
    return false;
}
void xemu_doa3_retain_reset(void)
{
    memset(&retain_runtime, 0, sizeof(retain_runtime));
    doa3_retain_set_hooks(false);
}
static bool doa3_retain_owner_ready(CPUState *cpu, uint32_t physical,
                                    uint32_t bytes)
{
    xemu_doa3_retain_reset();
    if ((!physical && !bytes) || bytes == DOA3_MOTION_BYTES) {
        return true; /* Old owner: no metadata reads or writes. */
    }
    if (!cpu || !doa3_retain_extent(physical, bytes, DOA3_RETAIN_BYTES) ||
        !DOA3_RETAIN_RUNTIME_SOURCES(cpu) ||
        !retain_owner_maps(cpu, physical, bytes)) {
        return false;
    }
    retain_runtime.physical = physical;
    retain_runtime.meta = (Doa3RetainMeta){
        .version = DOA3_RETAIN_META_VERSION, .state = DOA3_RETAIN_META_EMPTY,
        .owner_physical = physical, .owner_bytes = bytes,
        .profile_id = DOA3_RETAIN_PROFILE};
    retain_context(&retain_runtime.meta.context);
    if (!retain_metadata_write(cpu, &retain_runtime.meta)) {
        xemu_doa3_retain_reset();
        return false;
    }
    doa3_retain_set_hooks(true);
    return true;
}
static bool retain_validate(CPUState *cpu, bool restore)
{
    Doa3RetainMeta meta;
    uint64_t index, fixed;
    uint32_t physical = motion_runtime.physical;
    unsigned bytes = motion_runtime.motion_bytes;
    if ((!physical && !bytes) || bytes == DOA3_MOTION_BYTES) {
        xemu_doa3_retain_reset();
        return true;
    }
    if (!cpu || xemu_doa3_retain_pending() ||
        !doa3_retain_extent(physical, bytes, DOA3_RETAIN_BYTES) ||
        !DOA3_RETAIN_RUNTIME_SOURCES(cpu) ||
        !retain_owner_maps(cpu, physical, bytes)) {
        return false;
    }
    if (!restore && retain_runtime.physical != physical) {
        return false;
    }
    uint8_t page[DOA3_RETAIN_META_PAGE_BYTES];
    if (!retain_read(cpu, UINT32_C(0x80000000) + physical + RETAIN_META_OFFSET,
                     page, sizeof(page)) ||
        !doa3_retain_meta_decode(page, sizeof(page), &meta) ||
        meta.owner_physical != physical || meta.owner_bytes != bytes) {
        return false;
    }
    if (meta.state == DOA3_RETAIN_META_READY &&
        (!doa3_retain_payload_validate(retain_read, cpu,
             UINT32_C(0x80000000) + physical + RETAIN_BANKS_BYTES,
             doa3_retain_profile(meta.asset_id), retain_payload_scratch,
             sizeof(retain_payload_scratch), &index, &fixed) ||
         index != meta.index_fnv64 || fixed != meta.fixed_fnv64)) {
        return false;
    }
    if (!restore && !retain_meta_equal(&meta, &retain_runtime.meta)) {
        return false;
    }
    /* Commit host identities only after complete read-only attestation. */
    if (restore) {
        memset(&retain_runtime, 0, sizeof(retain_runtime));
        retain_runtime.physical = physical;
    }
    retain_runtime.meta = meta;
    if (restore) {
        retain_runtime.claimed = meta.state == DOA3_RETAIN_META_READY;
    }
    /* A foreign process/media context disables NEW borrows, not ownership or
     * existing interior pointers. The original metadata stays byte exact. */
    doa3_retain_set_hooks(true);
    return true;
}
bool xemu_doa3_retain_save_validate(void)
{
    return retain_validate(first_cpu, false);
}
bool xemu_doa3_retain_restore_validate(void)
{
    return retain_validate(first_cpu, true);
}
static bool retain_current(unsigned bank, unsigned id, const uint8_t keys[4][8])
{
    return bank < 4 && keys[bank][0] == 2 && keys[bank][1] < 26 &&
        keys[bank][3] < 4 &&
        doa3_retain_ids[keys[bank][3]][keys[bank][1]] == id;
}
static const Doa3RetainProfile *retain_admit(
    CPUState *cpu, unsigned bank, unsigned id, const uint8_t keys[4][8])
{
    uint8_t actual_mode;
    /* Fresh at both original entry and late-size continuation. Failed reads
     * cannot enable the new preference; old queued admission remains valid. */
    if (!retain_read(cpu, 0x48a528, &actual_mode, sizeof(actual_mode))) {
        return doa3_retain_admit(bank, id, keys);
    }
    return doa3_retain_admit_mode(bank, id, keys, actual_mode);
}
/* Prove the exact still-live 80090 frame. No allocator context is synthesized.
 * T+8/T+12 remain the original ID/native destination even after7E720's COPY
 * of the destination argument has been redirected. */
static bool retain_frame(CPUState *cpu, unsigned bank, Doa3RetainFlight *f)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint8_t b[36], callback[4];
    if (bank >= 4 || !f->profile || e->regs[R_ESP] != f->fix_sp ||
        e->cr[3] != f->cr3 || !DOA3_RETAIN_RUNTIME_SOURCES(cpu) ||
        !retain_read(cpu, f->fix_sp, b, sizeof(b)) ||
        ldl_le_p(b) != 0x800bf || ldl_le_p(b + 4) != f->bank_word ||
        (f->bank_word & 255) != bank || ldl_le_p(b + 32) != f->bank_word ||
        ldl_le_p(b + 8) != f->profile->id ||
        ldl_le_p(b + 12) != UINT32_C(0x80000000) +
            retain_runtime.physical + bank * 0x200000 ||
        ldl_le_p(b + 20) != 0x80783 ||
        !retain_read(cpu, 0x4a10c8, callback, sizeof(callback)) ||
        ldl_le_p(callback) != f->callback) {
        return false;
    }
    return retain_extent(cpu, ldl_le_p(b + 12), f->profile->bytes);
}
static void retain_return(CPUState *cpu, uint32_t pc, uint32_t eax)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    e->regs[R_ESP] += 4;
    e->regs[R_EAX] = eax;
    e->eip = pc;
    cpu_loop_exit_noexc(cpu);
}
static bool retain_publish_index(CPUState *cpu, unsigned bank,
                                  const Doa3RetainProfile *p)
{
    uint8_t index[DOA3_RETAIN_INDEX_BYTES];
    return p && p->index_bytes <= sizeof(index) &&
        retain_read(cpu, retain_origin(), index, p->index_bytes) &&
        retain_write(cpu, UINT32_C(0x80000000) + retain_runtime.physical +
                     bank * 0x200000, index, p->index_bytes);
}
static void retain_retry(CPUState *cpu, unsigned bank)
{
    Doa3RetainFlight *f = &retain_runtime.bank[bank];
    if (!retain_frame(cpu, bank, f)) {
        retain_stop(cpu, "native retry frame");
    }
    retain_runtime.filling = false;
    f->pending = f->hit = false;
    f->retry = true;
    /* A failed unpublished fill is not reused this session. READY storage is
     * likewise never evicted, even if its backing context no longer matches. */
    retain_runtime.claimed = true;
    X86_CPU(cpu)->env.regs[R_ESP] = f->fix_sp + 8;
    X86_CPU(cpu)->env.eip = 0x800b3;
    cpu_loop_exit_noexc(cpu);
}
static bool retain_raw_valid(CPUState *cpu, const Doa3RetainProfile *p)
{
    uint8_t index[DOA3_RETAIN_INDEX_BYTES], record[176];
    uint64_t hash;
    if (!retain_hash(cpu, retain_origin(), p->bytes, &hash) ||
        hash != p->source_fnv64 ||
        !retain_read(cpu, retain_origin(), index, p->index_bytes) ||
        ldl_le_p(index + p->index_bytes - 4)) {
        return false;
    }
    for (unsigned off = 0; off < p->index_bytes - 4; off += 4) {
        uint32_t relative = ldl_le_p(index + off);
        if ((relative & 3) || relative < p->index_bytes ||
            relative > p->bytes - sizeof(record) ||
            !retain_read(cpu, retain_origin() + relative, record, sizeof(record))) {
            return false;
        }
        for (unsigned j = 0; j < 44; j++) {
            uint32_t value = ldl_le_p(record + j * 4);
            if ((value & 3) || value >= p->bytes) {
                return false;
            }
        }
    }
    return true;
}
static void retain_finish(CPUState *cpu, unsigned bank)
{
    Doa3RetainFlight *f = &retain_runtime.bank[bank];
    const Doa3RetainProfile *p = f->profile;
    Doa3RetainContext current;
    uint8_t index[DOA3_RETAIN_INDEX_BYTES], record[176];
    Doa3RetainMeta meta = retain_runtime.meta;
    if (!retain_frame(cpu, bank, f)) {
        retain_stop(cpu, "fill continuation");
    }
    if (!retain_context(&current) ||
        !doa3_retain_context_matches(&current, &f->context) ||
        !retain_raw_valid(cpu, p)) {
        retain_retry(cpu, bank);
    }
    if (!retain_extent(cpu, retain_origin(), DOA3_RETAIN_SLOT_BYTES) ||
        !retain_extent(cpu, retain_meta_address(), DOA3_RETAIN_META_PAGE_BYTES) ||
        !retain_read(cpu, retain_origin(), index, p->index_bytes)) {
        retain_stop(cpu, "fill publication mapping");
    }
    for (unsigned off = 0; off < p->index_bytes - 4; off += 4) {
        uint32_t relative = ldl_le_p(index + off), at = retain_origin() + relative;
        if (!retain_read(cpu, at, record, sizeof(record))) {
            retain_stop(cpu, "fixup read");
        }
        /* Exactly native7E030's duplicate-record guard. */
        if (ldl_le_p(record) < retain_origin()) {
            for (unsigned j = 0; j < 44; j++) {
                stl_le_p(record + j * 4, ldl_le_p(record + j * 4) + retain_origin());
            }
            if (!retain_write(cpu, at, record, sizeof(record))) {
                retain_stop(cpu, "fixup write");
            }
        }
        stl_le_p(index + off, at);
    }
    if (!retain_write(cpu, retain_origin(), index, p->index_bytes)) {
        retain_stop(cpu, "canonical index write");
    }
    meta.state = DOA3_RETAIN_META_READY;
    meta.asset_id = p->id;
    meta.bytes = p->bytes;
    meta.index_bytes = p->index_bytes;
    meta.source_fnv64 = p->source_fnv64;
    meta.context = f->context;
    if (!doa3_retain_payload_validate(retain_read, cpu, retain_origin(), p,
            retain_payload_scratch, sizeof(retain_payload_scratch),
            &meta.index_fnv64, &meta.fixed_fnv64) ||
        !retain_publish_index(cpu, bank, p) || !retain_metadata_write(cpu, &meta)) {
        retain_stop(cpu, "completed payload publication");
    }
    retain_runtime.meta = meta;
    retain_runtime.filling = false;
    memset(f, 0, sizeof(*f));
    retain_return(cpu, 0x800bf, 0);
}
static bool retain_stack_target(CPUState *cpu, uint32_t va, uint32_t *pa)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint32_t table, source;
    uint8_t pde[4];
    if ((va & 4095) > 4092 || !translate(e, va, true, pa) ||
        !retain_tables_outside(cpu, va, 4, retain_runtime.physical,
                              DOA3_RETAIN_BYTES) ||
        *pa >= 0x04000000 || !physical_ram(*pa, 4) ||
        (*pa & ~4095u) == (e->cr[3] & ~4095u) ||
        !physical_read((e->cr[3] & ~4095u) + (va >> 22) * 4, pde, 4)) {
        return false;
    }
    table = ldl_le_p(pde);
    if (!(table & 128) && (*pa & ~4095u) == (table & ~4095u)) {
        return false;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(retain_loader_sources); i++) {
        if (!translate(e, retain_loader_sources[i].address, false, &source) ||
            (*pa & ~4095u) == (source & ~4095u)) {
            return false;
        }
    }
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_retain_source_spans); i++) {
        if (!translate(e, doa3_retain_source_spans[i].address, false, &source) ||
            (*pa & ~4095u) == (source & ~4095u)) {
            return false;
        }
    }
    return true;
}
static void doa3_retain_entry(CPUState *cpu, uint64_t pc)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint8_t stack[48], keys[4][8], word[4];
    if (!retain_runtime.physical || !motion_runtime.patched ||
        motion_runtime.constructor) {
        return;
    }
    if (pc == 0x7e720) {
        if (e->regs[R_ESP] > UINT32_MAX - sizeof(stack) ||
            !DOA3_RETAIN_RUNTIME_SOURCES(cpu) ||
            !retain_read(cpu, e->regs[R_ESP], stack, sizeof(stack))) {
            return;
        }
        uint32_t ret = ldl_le_p(stack), id = ldl_le_p(stack + 4);
        bool main = (ret == 0x8007f && ldl_le_p(stack + 12) == 0x800b9) ||
                    (ret == 0x80030 && ldl_le_p(stack + 16) == 0x800b9);
        uint32_t base = ldl_le_p(stack + 8);
        uint32_t first = UINT32_C(0x80000000) + retain_runtime.physical;
        if (!main || base < first || base >= first + RETAIN_BANKS_BYTES ||
            (base - first) % 0x200000) {
            return;
        }
        unsigned bank = (base - first) / 0x200000;
        Doa3RetainFlight *f = &retain_runtime.bank[bank];
        if (f->retry) {
            return; /* Native retry must never redirect itself. */
        }
        if (f->pending || f->hit) {
            retain_stop(cpu, "reentrant bank");
        }
        const Doa3RetainProfile *p = doa3_retain_profile(id);
        Doa3RetainContext current;
        if (!p || !retain_read(cpu, 0x4a1062, keys, sizeof(keys)) ||
            !retain_current(bank, id, keys) || !retain_context(&current) ||
            !retain_read(cpu, 0x4a10c8, word, sizeof(word)) ||
            ldl_le_p(word) != (ret == 0x8007f ? 0x80070u : 0x80020u)) {
            return;
        }
        unsigned fix_delta = ret == 0x8007f ? 8 : 12;
        uint32_t bank_word = ldl_le_p(stack + fix_delta + 32);
        if ((bank_word & 255) != bank) {
            return;
        }
        *f = (Doa3RetainFlight){.read_sp = e->regs[R_ESP],
            .fix_sp = e->regs[R_ESP] + (ret == 0x8007f ? 8 : 12),
            .cr3 = e->cr[3], .ret = ret, .callback = ldl_le_p(word),
            .profile = p, .context = current, .bank_word = bank_word};
        if (retain_runtime.meta.state == DOA3_RETAIN_META_READY &&
            retain_runtime.meta.asset_id == id &&
            doa3_retain_context_matches(&current, &retain_runtime.meta.context)) {
            uint64_t index;
            if (!retain_hash(cpu, retain_origin(), p->index_bytes, &index) ||
                index != retain_runtime.meta.index_fnv64 ||
                !retain_publish_index(cpu, bank, p)) {
                retain_stop(cpu, "canonical index corruption/mapping");
            }
            f->hit = true;
            retain_return(cpu, ret, 5);
        }
        if (!retain_runtime.claimed &&
            retain_admit(cpu, bank, id, keys) == p) {
            f->pending = true;
        } else {
            memset(f, 0, sizeof(*f));
        }
    } else if (pc == 0x7e7aa) {
        if (e->regs[R_ESP] > UINT32_MAX - 76) {
            return;
        }
        uint32_t original_sp = e->regs[R_ESP] + 76;
        for (unsigned bank = 0; bank < 4; bank++) {
            Doa3RetainFlight *f = &retain_runtime.bank[bank];
            if (!f->pending || f->read_sp != original_sp) {
                continue;
            }
            Doa3RetainContext current;
            uint32_t pa;
            unsigned transfer = (f->profile->bytes + 2047u) & ~2047u;
            if (e->cr[3] != f->cr3 || !DOA3_RETAIN_RUNTIME_SOURCES(cpu) ||
                !retain_read(cpu, original_sp, stack, 20) ||
                ldl_le_p(stack) != f->ret || ldl_le_p(stack + 4) != f->profile->id ||
                ldl_le_p(stack + 8) != UINT32_C(0x80000000) +
                    retain_runtime.physical + bank * 0x200000) {
                retain_stop(cpu, "read admission continuation");
            }
            if (retain_runtime.claimed || e->regs[R_EAX] != transfer / 2048 ||
                transfer > DOA3_RETAIN_SLOT_BYTES || !retain_context(&current) ||
                !doa3_retain_context_matches(&current, &f->context) ||
                !retain_read(cpu, 0x4a1062, keys, sizeof(keys)) ||
                retain_admit(cpu, bank, f->profile->id, keys) != f->profile ||
                !retain_extent(cpu, retain_origin(), transfer) ||
                !retain_stack_target(cpu, original_sp + 8, &pa)) {
                memset(f, 0, sizeof(*f));
                return; /* No destination has changed: ordinary native read. */
            }
            stl_le_p(word, retain_origin());
            if (address_space_write(&address_space_memory, pa,
                    MEMTXATTRS_UNSPECIFIED, word, 4) != MEMTX_OK) {
                retain_stop(cpu, "read destination publication");
            }
            retain_runtime.claimed = retain_runtime.filling = true;
            retain_runtime.fill_bank = bank;
            return;
        }
    } else if (pc == 0x7e030) {
        if (!retain_read(cpu, e->regs[R_ESP], stack, 8) ||
            ldl_le_p(stack) != 0x800bf || (ldl_le_p(stack + 4) & 255) >= 4) {
            return;
        }
        unsigned bank = ldl_le_p(stack + 4) & 255;
        Doa3RetainFlight *f = &retain_runtime.bank[bank];
        if (f->retry) {
            if (!retain_frame(cpu, bank, f)) {
                retain_stop(cpu, "native retry completion");
            }
            memset(f, 0, sizeof(*f));
            return; /* Exact original native fixup on the native bank. */
        }
        if (f->hit) {
            Doa3RetainContext current;
            if (!retain_frame(cpu, bank, f)) {
                retain_stop(cpu, "borrow completion");
            }
            if (!retain_context(&current) ||
                !doa3_retain_context_matches(&current, &f->context)) {
                retain_retry(cpu, bank);
            }
            memset(f, 0, sizeof(*f));
            retain_return(cpu, 0x800bf, 0);
        }
        if (retain_runtime.filling && retain_runtime.fill_bank == bank) {
            retain_finish(cpu, bank);
        }
        if (f->pending) {
            memset(f, 0, sizeof(*f));
        }
    }
}
