/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Bounded RAW/CHD main-motion read replacement. Original yield, native fixup and
 * publication remain guest instructions. No new payload buffer or cache. */
#include "xemu-doa3-ready-lifecycle.h"
#include "xemu-doa3-ready-motion.h"
#include "xemu-doa3-ready-motion-source.h"
#include "xemu-doa3-ready-motion-map.h"
#include "xemu-doa3-ready-motion-copy.h"
#include "xemu-doa3-ready-motion-fix.h"
#include "xemu-doa3-ready-memory-runtime.inc"
#include "xemu-doa3-ready-domain.inc"
#include "xemu-doa3-ready-motion-pending.inc"
typedef struct { bool valid; uint32_t sp,pc,cr3,esi; } Doa3ReadyMotionBefore;
static Doa3ReadyMotionBefore ready_motion_before(CPUState *cpu,uint64_t pc)
{
    CPUX86State *e=&X86_CPU(cpu)->env;
    if (pc!=0x7e720 || !doa3_fast_io || !bql_locked() ||
        current_cpu!=cpu || !qemu_cpu_is_self(cpu) ||
        !doa3_mm_context(e) || protected.collect) return (Doa3ReadyMotionBefore){0};
    return (Doa3ReadyMotionBefore){true,e->regs[R_ESP],e->eip,e->cr[3],e->regs[R_ESI]};
}
static uint64_t ready_motion_commit_epoch;
static bool ready_motion_commit_same(const Doa3ReadyMotionPending *p);
static bool ready_motion_commit_fix_tuple(CPUState *cpu,
                                          const Doa3ReadyMotionPending *p)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    return ready_motion_commit_same(p) && bql_locked() && current_cpu == cpu &&
        qemu_cpu_is_self(cpu) && doa3_mm_context(e) && !protected.collect &&
        e->eip == 0x7e030 && e->regs[R_ESP] == p->fix_sp &&
        e->cr[3] == p->request.context.cr3 &&
        e->regs[R_ESI] == p->request.context.worker_item &&
        e->regs[R_EBX] == p->saved_ebx && !xemu_doa3_retain_pending();
}
static bool ready_motion_commit_scope(CPUState *cpu, Doa3ReadyMemory *m)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint8_t mode, state; uint32_t phase, task;
    /* Hints bound cost only. Acceptance still requires the complete fresh
     * caller, consumed-source, native owner and alias proofs below. */
    return doa3_fast_io && bql_locked() && current_cpu == cpu && qemu_cpu_is_self(cpu) &&
        doa3_mm_context(e) && !protected.collect &&
        ready_memory_read(m, 0x48a528, &mode, 1) && mode == 3 &&
        ready_memory_read(m, 0x480b70, &state, 1) && state == 1 &&
        ready_memory_read(m, 0x4a0474, &phase, 4) && phase == 5 &&
        ready_memory_read(m, 0x5e5c4c, &task, 4) && task == 17;
}

static bool ready_motion_commit_owners(Doa3UpperLayout *out)
{
    if (!motion_runtime.physical || !motion_runtime.patched ||
        !motion_runtime.booted || motion_runtime.inflight ||
        motion_runtime.constructor || motion_runtime.resetting ||
        motion_runtime.retiring_valid || !xemu_doa3_kernel_ready()) {
        return false;
    }
    *out = (Doa3UpperLayout){motion_runtime.cache_physical,
        motion_runtime.physical, motion_runtime.motion_bytes};
    uint32_t cache = 0, bytes = 0;
    if (xemu_doa3_expansion_reservation(&cache, &bytes) && cache) {
        if (bytes != DOA3_EXPANSION_BYTES ||
            (out->cache_physical && out->cache_physical != cache)) {
            return false;
        }
        out->cache_physical = cache;
    }
    return true;
}

static bool ready_motion_commit_media(uint64_t *dvd_id, uint64_t *hdd_id,
                                      uint64_t *hdd_write, BlockBackend **dvd)
{
    DriveInfo *d = drive_get(IF_IDE, 0, 1), *h = drive_get(IF_IDE, 0, 0);
    BlockBackend *db = d ? blk_by_legacy_dinfo(d) : NULL;
    BlockBackend *hb = h ? blk_by_legacy_dinfo(h) : NULL;
    if (!db || !hb || !lr_disk_is_xbox_disc(db)) {
        return false;
    }
    *dvd_id = lr_disk_read_identity(db);
    *hdd_id = lr_disk_read_identity(hb);
    *hdd_write = blk_get_guest_write_generation(hb);
    *dvd = db;
    return *dvd_id && *hdd_id;
}

static uint64_t ready_motion_commit_hash(const uint8_t *p, uint32_t n)
{
    uint64_t h = UINT64_C(14695981039346656037);
    while (n--) {
        h = (h ^ *p++) * UINT64_C(1099511628211);
    }
    return h;
}

static bool ready_motion_commit_dsp(Doa3ReadyMemory *m,
                                    const Doa3ReadyMapPlan *plan)
{
    if (plan->count != 1 ||
        lr_dsp_ownership_match(m->ram, plan->segments[0].physical,
                              plan->segments[0].bytes) ||
        lr_dsp_ownership_match(m->ram, plan->size_store.physical, 4)) {
        return false;
    }
    for (unsigned i = 0; i < m->tracker.count; i++) {
        if (lr_dsp_ownership_match(m->ram,
                m->tracker.protected_pages[i].physical, 4096)) {
            return false;
        }
    }
    return true;
}

/* Transfer only a file owner and numeric identities. Rebuild all acceptance
 * proof at FIX; no guest mapping or write plan survives the native yield. */
static bool ready_motion_commit_prepare(CPUState *cpu,
                                        const Doa3ReadyMotionBefore *before)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    if (!before->valid || before->sp > UINT32_MAX - 52 ||
        e->eip != before->pc ||
        e->regs[R_ESP] != before->sp || e->cr[3] != before->cr3 ||
        e->regs[R_ESI] != before->esi ||
        xemu_doa3_ready_motion_pending() || xemu_doa3_retain_pending() ||
        !bql_locked() || current_cpu != cpu || !qemu_cpu_is_self(cpu)) {
        return false;
    }
    Doa3ReadyMotionPending pending = {.state = READY_MOTION_ARMED};
    if (!ready_motion_commit_owners(&pending.owners)) {
        return false;
    }
    Doa3ReadyDomainMemory c; Doa3ReadyMemory *m = &c.memory;
    uint64_t epoch = ++ready_motion_commit_epoch;
    if (!epoch || !ready_domain_memory_init(&c, cpu, epoch)) {
        return false;
    }
    bool ok = false;
    Doa3ReadyMotionContext context = {.pc = 0x7e720, .sp = before->sp,
        .cr3 = before->cr3, .worker_item = before->esi,
        .motion_physical = pending.owners.motion_physical,
        .motion_bytes = pending.owners.motion_bytes, .epoch = epoch};
    uint8_t h[0x178], cert[0x1dc]; uint32_t hinted_asset;
    if (!ready_motion_commit_scope(cpu, m) || !ready_memory_read(m, before->sp + 4, &hinted_asset, 4) || !doa3_retain_profile(hinted_asset)) goto done;
    if (!ready_memory_read(m, 0x10000, h, sizeof(h)) ||
        !ready_memory_read(m, 0x10178, cert, sizeof(cert)) ||
        xemu_doa3_expansion_probe(h, sizeof(h), cert, sizeof(cert)) !=
            DOA3_EXPANSION_ENTRY ||
        !doa3_ready_motion_caller(ready_memory_read, m, &context,
                                  &pending.request) ||
        !ready_memory_read(m, before->sp + 48, &pending.paired_word, 4)) {
        goto done;
    }
    pending.fix_sp = before->sp + 8;
    pending.saved_ebx = e->regs[R_EBX];
    if (pending.saved_ebx != pending.request.bank_word ||
        pending.paired_word != pending.request.keys[pending.request.bank][2] ||
        !doa3_ready_motion_source_attest(ready_memory_read, m,
            pending.request.asset, &pending.source) ||
        pending.source.file_bytes != pending.request.file_bytes ||
        pending.source.rounded_bytes != pending.request.rounded_bytes ||
        pending.source.source_fnv64 != pending.request.source_fnv64 ||
        pending.source.index_bytes != pending.request.index_bytes) {
        goto done;
    }
    BlockBackend *dvd;
    if (!ready_motion_commit_media(&pending.media, &pending.hdd_media,
                                   &pending.hdd_write, &dvd)) {
        goto done;
    }
    const uint8_t *data = NULL; void *owner = NULL;
    Doa3ReadyMapPlan map;
    if (!lr_disk_retain_ready_raw_view(dvd, pending.media,
            pending.source.source_offset, pending.source.rounded_bytes,
            &data, &owner)) {
        /* No decoder bytes exist yet. Prove only destination ownership;
         * all acceptance proof is rebuilt after the original native yield. */
        uint64_t fresh_dvd, fresh_hdd, fresh_write; BlockBackend *fresh_backend;
        if (!doa3_ready_motion_destination_plan(&m->tracker, &pending.owners,
                pending.request.bank, pending.request.asset, &map) ||
            !ready_motion_commit_dsp(m, &map) ||
            !ready_domain_plan_clear(&c, &map) ||
            e->eip != before->pc || e->regs[R_ESP] != before->sp ||
            e->cr[3] != before->cr3 || e->regs[R_ESI] != before->esi ||
            e->regs[R_EBX] != pending.saved_ebx ||
            xemu_doa3_ready_motion_pending() || xemu_doa3_retain_pending() ||
            !ready_motion_commit_media(&fresh_dvd, &fresh_hdd, &fresh_write,
                                       &fresh_backend) ||
            fresh_dvd != pending.media || fresh_hdd != pending.hdd_media ||
            fresh_write != pending.hdd_write || fresh_backend != dvd ||
            lr_disk_submit_chd_batch(dvd, pending.media,
                pending.source.source_offset, pending.source.rounded_bytes,
                &pending.batch) != 0) goto done;
        pending.source_kind = READY_MOTION_CHD;
        ok = ready_motion_pending_arm(&pending);
        if (!ok) ready_motion_pending_source_release(&pending);
        goto done;
    }
    m->loan = (Doa3ReadyMapLoan){.host = (uintptr_t)data, .owner = owner,
        .media_id = pending.media, .snapshot = epoch,
        .offset = pending.source.source_offset,
        .bytes = pending.source.rounded_bytes};
    if (!doa3_ready_motion_map_plan(&m->tracker, &pending.owners,
            pending.request.bank, pending.request.asset, pending.media,
            pending.source.source_offset, &m->loan, &map) ||
        !ready_motion_commit_dsp(m, &map) ||
        e->eip != before->pc || e->regs[R_ESP] != before->sp ||
        e->cr[3] != before->cr3 || e->regs[R_ESI] != before->esi ||
        e->regs[R_EBX] != pending.saved_ebx ||
        xemu_doa3_ready_motion_pending() || xemu_doa3_retain_pending() ||
        ready_motion_commit_hash(data, pending.source.file_bytes) !=
            pending.source.source_fnv64) {
        goto done;
    }
    pending.data = data; pending.owner = owner;
    ok = ready_motion_pending_arm(&pending);
    if (ok) {
        m->loan.owner = NULL; /* Owner only; m.ram and tracker die below. */
    }
done:
    ready_domain_memory_close(&c);
    return ok;
}

enum { READY_MOTION_FIX_STOP, READY_MOTION_FIX_RETRY,
       READY_MOTION_FIX_PLANNED };

/* No writes, releases or CPU edits. A caller receiving PLANNED owns m only
 * until that same instruction boundary ends. Never save this map for later. */
static unsigned ready_motion_commit_fix_prepare(CPUState *cpu,
    Doa3ReadyDomainMemory *c, Doa3ReadyMapPlan *map,
    Doa3ReadyMotionCopyPlan *vector, Doa3ReadyMotionFixProof *frame,
    const Doa3ReadyMotionPending *p)
{
    Doa3ReadyMemory *m = &c->memory;
    CPUX86State *e = &X86_CPU(cpu)->env;
    if (p->state != READY_MOTION_ARMED || !ready_motion_pending_source(p) ||
        !bql_locked() || current_cpu != cpu || !qemu_cpu_is_self(cpu) || !doa3_mm_context(e) ||
        protected.collect || e->eip != 0x7e030 ||
        e->regs[R_ESP] != p->fix_sp || e->cr[3] != p->request.context.cr3) {
        return READY_MOTION_FIX_STOP;
    }
    uint64_t epoch = ++ready_motion_commit_epoch;
    if (!epoch || !ready_domain_memory_init(c, cpu, epoch)) {
        return READY_MOTION_FIX_STOP;
    }
    /* m.loan deliberately remains empty: the pending record owns the lease,
     * and ordinary m cleanup must never release that owner twice. */
    Doa3ReadyMotionFixContext actual = {.pc = 0x7e030,
        .sp = e->regs[R_ESP], .cr3 = e->cr[3],
        .worker_item = e->regs[R_ESI], .bank_word = e->regs[R_EBX],
        .motion_physical = p->owners.motion_physical,
        .motion_bytes = p->owners.motion_bytes,
        .epoch = epoch, .request_epoch = p->request.context.epoch};
    Doa3ReadyMotionFrameReceipt frame_receipt;
    if (!doa3_ready_motion_fix_frame_attest(ready_memory_read, m, &p->request,
                                    p->paired_word, &actual, c,
                                    &frame_receipt, frame)) {
        return READY_MOTION_FIX_STOP;
    }
    Doa3UpperLayout owners; Doa3ReadyMotionOwnerReceipt owner_receipt;
    if (!ready_motion_commit_owners(&owners) ||
        owners.motion_physical != p->owners.motion_physical ||
        owners.motion_bytes != p->owners.motion_bytes ||
        owners.cache_physical != p->owners.cache_physical ||
        xemu_doa3_retain_pending() ||
        !doa3_ready_motion_owner_attest(&m->tracker, &owners, &owner_receipt)) {
        return READY_MOTION_FIX_STOP;
    }
    uint32_t task, flags, entry;
    if (!ready_memory_read(m, 0x5e5c4c, &task, 4) || task != 17 ||
        !ready_memory_read(m, 0x5e5a08 + 17 * 32, &flags, 4) ||
        !(flags & 1) || (flags & 32) ||
        !ready_memory_read(m, 0x5e5a08 + 17 * 32 + 12, &entry, 4) || entry != 0x80200) {
        return READY_MOTION_FIX_STOP;
    }
    if (!ready_motion_commit_scope(cpu, m) ||
        !doa3_ready_motion_fix_loading(ready_memory_read, m, &p->request,
                                     p->paired_word, &actual, c,
                                     &frame_receipt, frame)) {
        return READY_MOTION_FIX_RETRY;
    }
    uint64_t dvd_id, hdd_id, hdd_write; BlockBackend *dvd;
    Doa3ReadyMotionSource source;
    if (!ready_motion_commit_media(&dvd_id, &hdd_id, &hdd_write, &dvd) ||
        dvd_id != p->media || hdd_id != p->hdd_media ||
        hdd_write != p->hdd_write ||
        !doa3_ready_motion_source_attest(ready_memory_read, m,
                                        p->request.asset, &source) ||
        source.source_offset != p->source.source_offset ||
        source.source_fnv64 != p->source.source_fnv64 ||
        source.file_bytes != p->source.file_bytes ||
        source.rounded_bytes != p->source.rounded_bytes ||
        source.index_bytes != p->source.index_bytes ||
        source.profile_id != p->source.profile_id ||
        source.asset_id != p->source.asset_id ||
        source.archive != p->source.archive || source.cdrom != p->source.cdrom ||
        source.mounted_device != p->source.mounted_device) {
        return READY_MOTION_FIX_RETRY;
    }
    if (!ready_motion_commit_fix_tuple(cpu, p)) return READY_MOTION_FIX_STOP;
    if (p->source_kind == READY_MOTION_CHD) {
        LRCHDSpan ready[2];
        if (!lr_disk_chd_batch_matches(dvd, &p->batch) ||
            lr_disk_poll_chd_batch(&p->batch, ready) != 1) {
            return READY_MOTION_FIX_RETRY;
        }
        Doa3ReadyDecodedSpan spans[2] = {0};
        for (unsigned i = 0; i < p->batch.decoded.count; i++) {
            if (ready[i].length > UINT32_MAX) return READY_MOTION_FIX_RETRY;
            spans[i] = (Doa3ReadyDecodedSpan){
                .host = (uintptr_t)ready[i].data,
                .owner_host = (uintptr_t)ready[i].data,
                .owner = p->batch.decoded.request[i],
                .owner_bytes = ready[i].length, .media_id = p->media,
                .snapshot = epoch, .offset = ready[i].offset,
                .owner_source_offset = ready[i].offset,
                .bytes = ready[i].length};
        }
        if (!doa3_ready_motion_copy_plan_owned(&m->tracker, &owners, &owner_receipt,
                p->request.bank, p->request.asset, p->media,
                p->source.source_offset, spans, p->batch.decoded.count, vector)) {
            return READY_MOTION_FIX_STOP;
        }
        *map = vector->destination;
        if (!ready_motion_commit_dsp(m, map) || !ready_domain_plan_clear(c, map))
            return READY_MOTION_FIX_RETRY;
        /* No lease dereference before all notified proofs and a fresh
         * pending-token/CPU check. Rounded sector padding is not hashed. */
        if (!ready_motion_commit_fix_tuple(cpu, p)) return READY_MOTION_FIX_STOP;
        uint64_t hash = UINT64_C(14695981039346656037);
        uint32_t remaining = p->source.file_bytes;
        for (unsigned i = 0; i < vector->count; i++) {
            const uint8_t *bytes = (const uint8_t *)vector->sources[i].host;
            uint32_t n = MIN(remaining, vector->sources[i].bytes);
            remaining -= n;
            while (n--) hash = (hash ^ *bytes++) * UINT64_C(1099511628211);
        }
        if (remaining || hash != p->source.source_fnv64)
            return READY_MOTION_FIX_RETRY;
        return READY_MOTION_FIX_PLANNED;
    }
    Doa3ReadyMapLoan loan = {.host = (uintptr_t)p->data, .owner = p->owner,
        .media_id = p->media, .snapshot = epoch,
        .offset = p->source.source_offset, .bytes = p->source.rounded_bytes};
    if (!doa3_ready_motion_map_plan_owned(&m->tracker, &owners, &owner_receipt, p->request.bank,
            p->request.asset, p->media, p->source.source_offset, &loan, map)) {
        return READY_MOTION_FIX_STOP;
    }
    if (!ready_motion_commit_dsp(m, map) ||
        !ready_domain_plan_clear(c, map) ||
        !ready_motion_commit_fix_tuple(cpu, p) ||
        ready_motion_commit_hash(p->data, p->source.file_bytes) !=
            p->source.source_fnv64) {
        return READY_MOTION_FIX_RETRY;
    }
    return READY_MOTION_FIX_PLANNED;
}

static bool ready_motion_commit_same(const Doa3ReadyMotionPending *p)
{
    return ready_motion_pending.state == p->state &&
        ready_motion_pending.source_kind == p->source_kind &&
        ready_motion_pending.request.context.epoch == p->request.context.epoch &&
        ready_motion_pending.request.context.sp == p->request.context.sp &&
        ready_motion_pending.request.context.cr3 == p->request.context.cr3 &&
        ready_motion_pending.request.asset == p->request.asset &&
        ready_motion_pending.request.bank_word == p->request.bank_word;
}

enum { READY_MOTION_RETRY_INVALID, READY_MOTION_RETRY_VALID,
       READY_MOTION_RETRY_ABANDONED };

/* Ordinary notified reads may perform existing device coherence. This proof
 * only authorizes native retry; its map is NEVER used for copy acceptance. */
static unsigned ready_motion_commit_retry_proof(CPUState *cpu,
    const Doa3ReadyMotionPending *p, Doa3ReadyMotionFixProof *frame)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    if (!ready_motion_commit_same(p)) return READY_MOTION_RETRY_ABANDONED;
    if (!bql_locked() || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !doa3_mm_context(e) || e->eip != 0x7e030 ||
        e->regs[R_ESP] != p->fix_sp || e->cr[3] != p->request.context.cr3 ||
        e->regs[R_ESI] != p->request.context.worker_item ||
        e->regs[R_EBX] != p->saved_ebx) return READY_MOTION_RETRY_INVALID;
    Doa3ReadyMemory m = {0};
    uint64_t epoch = ++ready_motion_commit_epoch;
    if (!epoch || !ready_memory_init(&m, cpu, epoch)) {
        return READY_MOTION_RETRY_INVALID;
    }
    Doa3ReadyMotionFixContext actual = {.pc = 0x7e030, .sp = p->fix_sp,
        .cr3 = p->request.context.cr3, .worker_item = p->request.context.worker_item,
        .bank_word = p->saved_ebx, .motion_physical = p->owners.motion_physical,
        .motion_bytes = p->owners.motion_bytes, .epoch = epoch,
        .request_epoch = p->request.context.epoch};
    uint32_t task, flags, entry; Doa3UpperLayout owners;
    bool ok = doa3_ready_motion_fix_frame(ready_memory_read, &m, &p->request,
        p->paired_word, &actual, frame) && ready_motion_commit_owners(&owners) &&
        owners.motion_physical == p->owners.motion_physical &&
        owners.motion_bytes == p->owners.motion_bytes &&
        owners.cache_physical == p->owners.cache_physical &&
        doa3_ready_motion_owner(&m.tracker, &owners) &&
        ready_memory_read(&m, 0x5e5c4c, &task, 4) && task == 17 &&
        ready_memory_read(&m, 0x5e5a08 + 17 * 32, &flags, 4) &&
        (flags & 1) && !(flags & 32) &&
        ready_memory_read(&m, 0x5e5a08 + 17 * 32 + 12, &entry, 4) && entry == 0x80200;
    ready_memory_close(&m);
    if (!ready_motion_commit_same(p)) return READY_MOTION_RETRY_ABANDONED;
    if (!ok || !bql_locked() || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !doa3_mm_context(e) || e->eip != 0x7e030 ||
        e->regs[R_ESP] != p->fix_sp || e->cr[3] != p->request.context.cr3 ||
        e->regs[R_ESI] != p->request.context.worker_item ||
        e->regs[R_EBX] != p->saved_ebx || xemu_doa3_retain_pending()) {
        return READY_MOTION_RETRY_INVALID;
    }
    return READY_MOTION_RETRY_VALID;
}

static void ready_motion_commit_stop(CPUState *cpu, const char *why)
{
    xemu_doa3_ready_motion_cancel();
    retain_stop(cpu, why);
}

static bool ready_motion_commit_fix(CPUState *cpu)
{
    Doa3ReadyMotionPending origin = ready_motion_pending;
    Doa3ReadyDomainMemory c = {0}; Doa3ReadyMapPlan map = {0};
    Doa3ReadyMotionCopyPlan vector = {0};
    Doa3ReadyMotionFixProof frame = {0};
    unsigned result = ready_motion_commit_fix_prepare(cpu, &c, &map, &vector,
                                                      &frame, &origin);
    if (result == READY_MOTION_FIX_PLANNED) {
        if (!ready_motion_commit_fix_tuple(cpu, &origin)) {
            ready_domain_memory_close(&c);
            cpu_loop_exit_noexc(cpu);
            return false;
        }
        if (!ready_motion_pending_detach(&origin)) {
            ready_domain_memory_close(&c);
            ready_motion_commit_stop(cpu, "ready motion source transfer");
            return false;
        }
        uint8_t count[4]; stl_le_p(count, map.size_value);
        bool ok = map.count == 1 && map.segments[0].source_offset == 0 &&
            map.segments[0].bytes == origin.source.rounded_bytes;
        if (origin.source_kind == READY_MOTION_CHD) {
            for (unsigned i = 0; ok && i < vector.count; i++) {
                ok = address_space_write(&address_space_memory,
                    vector.writes[i].physical, MEMTXATTRS_UNSPECIFIED,
                    (const void *)vector.writes[i].source_host,
                    vector.writes[i].bytes) == MEMTX_OK;
                if (!ready_motion_commit_fix_tuple(cpu, &origin)) {
                    ready_motion_pending_source_release(&origin);
                    ready_domain_memory_close(&c);
                    cpu_loop_exit_noexc(cpu);
                    return false;
                }
            }
        } else if (ok) {
            ok = address_space_write(&address_space_memory, map.segments[0].physical,
                MEMTXATTRS_UNSPECIFIED, origin.data, map.segments[0].bytes) == MEMTX_OK;
        }
        if (!ready_motion_commit_fix_tuple(cpu, &origin)) {
            ready_motion_pending_source_release(&origin);
            ready_domain_memory_close(&c);
            cpu_loop_exit_noexc(cpu);
            return false;
        }
        if (ok) {
            ok = address_space_write(&address_space_memory, map.size_store.physical,
                MEMTXATTRS_UNSPECIFIED, count, sizeof(count)) == MEMTX_OK;
        }
        ready_domain_memory_close(&c);
        ready_motion_pending_source_release(&origin);
        if (!ready_motion_commit_fix_tuple(cpu, &origin)) {
            cpu_loop_exit_noexc(cpu);
            return false; /* Never release a replacement transaction. */
        }
        if (!ok) {
            ready_motion_commit_stop(cpu, "ready motion partial publication");
            return false;
        }
        ready_motion_pending_release();
        return true; /* Original 7E030 executes exactly once. */
    }
    ready_domain_memory_close(&c);
    result = ready_motion_commit_retry_proof(cpu, &origin, &frame);
    if (result == READY_MOTION_RETRY_ABANDONED) {
        cpu_loop_exit_noexc(cpu); /* Preserve CURRENT reset/stopped CPU state. */
        return false;
    }
    if (result != READY_MOTION_RETRY_VALID || frame.retry_pc != 0x800b3 ||
        frame.retry_sp != origin.fix_sp + 8 || !ready_motion_pending_retry()) {
        ready_motion_commit_stop(cpu, "ready motion continuation/ownership");
        return false;
    }
    X86_CPU(cpu)->env.regs[R_ESP] = frame.retry_sp;
    X86_CPU(cpu)->env.eip = frame.retry_pc;
    cpu_loop_exit_noexc(cpu);
    return false;
}

static unsigned ready_motion_commit_retry_read(CPUState *cpu,
                                               const Doa3ReadyMotionPending *p)
{
    CPUX86State *e = &X86_CPU(cpu)->env;
    if (!ready_motion_commit_same(p)) return READY_MOTION_RETRY_ABANDONED;
    if (!bql_locked() || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !doa3_mm_context(e) || e->eip != 0x7e720 ||
        e->regs[R_ESP] != p->request.context.sp ||
        e->cr[3] != p->request.context.cr3 ||
        e->regs[R_ESI] != p->request.context.worker_item ||
        e->regs[R_EBX] != p->saved_ebx) return READY_MOTION_RETRY_INVALID;
    Doa3ReadyMemory m = {0};
    uint64_t epoch = ++ready_motion_commit_epoch;
    if (!epoch || !ready_memory_init(&m, cpu, epoch)) return READY_MOTION_RETRY_INVALID;
    uint8_t frame[52], keys[32]; uint32_t binding, callback, task, flags, entry;
    Doa3UpperLayout owners;
    bool ok = doa3_ready_motion_call_guards(ready_memory_read, &m) &&
        ready_memory_read(&m, e->regs[R_ESP], frame, sizeof(frame)) &&
        !memcmp(frame, p->request.frame, sizeof(p->request.frame)) &&
        ldl_le_p(frame + 48) == p->paired_word &&
        ready_memory_read(&m, 0x4a1062, keys, sizeof(keys)) &&
        !memcmp(keys, p->request.keys, sizeof(keys)) &&
        ready_memory_read(&m, 0x488a28 + p->request.bank * 4, &binding, 4) &&
        binding == p->request.destination &&
        ready_memory_read(&m, 0x4a10c8, &callback, 4) && callback == 0x80070 &&
        ready_motion_commit_owners(&owners) &&
        owners.motion_physical == p->owners.motion_physical &&
        owners.motion_bytes == p->owners.motion_bytes &&
        owners.cache_physical == p->owners.cache_physical &&
        doa3_ready_motion_owner(&m.tracker, &owners) &&
        ready_memory_read(&m, 0x5e5c4c, &task, 4) && task == 17 &&
        ready_memory_read(&m, 0x5e5a08 + 17 * 32, &flags, 4) && (flags & 1) && !(flags & 32) &&
        ready_memory_read(&m, 0x5e5a08 + 17 * 32 + 12, &entry, 4) && entry == 0x80200;
    ready_memory_close(&m);
    if (!ready_motion_commit_same(p)) return READY_MOTION_RETRY_ABANDONED;
    if (!ok || !bql_locked() || current_cpu != cpu || !qemu_cpu_is_self(cpu) ||
        !doa3_mm_context(e) || e->eip != 0x7e720 ||
        e->regs[R_ESP] != p->request.context.sp || e->cr[3] != p->request.context.cr3 ||
        e->regs[R_ESI] != p->request.context.worker_item || e->regs[R_EBX] != p->saved_ebx) {
        return READY_MOTION_RETRY_INVALID;
    }
    return READY_MOTION_RETRY_VALID;
}

enum { READY_MOTION_PRE_NATIVE, READY_MOTION_PRE_RETRY_READ,
       READY_MOTION_PRE_COMMITTED_FIX };
static unsigned ready_motion_commit_pre(CPUState *cpu, uint64_t pc)
{
    if (pc == 0x7e030 && ready_motion_pending.state == READY_MOTION_ARMED) {
        if (xemu_doa3_retain_pending()) {
            ready_motion_commit_stop(cpu, "ready/retained pending collision");
        } else {
            if (ready_motion_commit_fix(cpu)) return READY_MOTION_PRE_COMMITTED_FIX;
        }
    }
    if (pc == 0x7e720 && ready_motion_pending.state == READY_MOTION_RETRY) {
        const Doa3ReadyMotionPending origin = ready_motion_pending;
        unsigned result = ready_motion_commit_retry_read(cpu, &origin);
        if (result == READY_MOTION_RETRY_ABANDONED) {
            cpu_loop_exit_noexc(cpu);
        } else if (result != READY_MOTION_RETRY_VALID) {
            ready_motion_commit_stop(cpu, "ready motion retry identity");
        } else {
            if (ready_motion_pending_consume_retry()) return READY_MOTION_PRE_RETRY_READ;
        }
    }
    return READY_MOTION_PRE_NATIVE;
}

static void ready_motion_commit_after(CPUState *cpu, uint64_t pc,
    const Doa3ReadyMotionBefore *before, bool native_retry)
{
    if (pc == 0x7e720 && !native_retry && ready_motion_commit_prepare(cpu, before)) {
        CPUX86State *e = &X86_CPU(cpu)->env;
        e->regs[R_ESP] += 4;
        e->regs[R_EAX] = 5;
        e->eip = 0x8007f;
        cpu_loop_exit_noexc(cpu);
    }
}
