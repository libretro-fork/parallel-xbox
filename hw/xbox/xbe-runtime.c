/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "hw/xbox/xbe-runtime.h"
#include "patches/ngb/xemu-ngb-ram.h"
#include "cpu.h"
#include "system/block-backend.h"
#include "block/libretro-disk.h"
#include "block/libretro-disk-view.h"
#include "system/memory.h"
#include "system/address-spaces.h"
#include "system/cpus.h"
#include "system/runstate.h"
#include "exec/target_page.h"
#include "exec/tb-flush.h"
#include "exec/translation-block.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"

#include "patches/d3d8/xemu-d3d8-state.h"
#include "patches/doa3/xemu-doa3-motion-disc.h"
#include "patches/doa3/xemu-doa3-expansion-reservation.inc"
#include "patches/doa3/xemu-doa3-startup-runtime.inc"
#include "patches/ngb/xemu-ngb-fast-io-disc.h"
#include "patches/ngb/xemu-ngb-fast-io-runtime.inc"
static bool ngb_fast_io, ngb_fast_io_media;
void xemu_ngb_fast_io_configure(bool enabled)
{
    ngb_fast_io = enabled;
    ngb_fast_io_media = false;
}

static bool doa3_motion_entry_publish(CPUState *cpu, uint32_t upper_virtual)
{
    Doa3StartupMemory m = { .cpu = cpu };
    Doa3MotionBankPlan plan;
    CPUX86State *e = &X86_CPU(cpu)->env;
    uint8_t stack[24];
    if (e->regs[R_ESP] < sizeof(stack) ||
        !startup_read(&m, e->regs[R_ESP] - sizeof(stack), stack, sizeof(stack)) ||
        !doa3_motion_bank_plan(startup_read, &m, upper_virtual, &plan) ||
        plan.count > 3) return false;
    uint32_t physical[3];
    for (unsigned i = 0; i < plan.count; i++) {
        const Doa3MotionBankIntent *w = &plan.writes[i];
        if (!w->size || w->size > sizeof(w->bytes) ||
            (w->address & 4095) + w->size > 4096 ||
            !translate(e, w->address, false, &physical[i]) ||
            physical[i] >= 0x04000000 ||
            !physical_ram(physical[i], w->size)) return false;
        for (unsigned j = 0; j < m.tables; j++)
            if ((physical[i] & ~4095u) == m.table[j]) return false;
        uint32_t entry_page;
        if (!translate(e, DOA3_EXPANSION_ENTRY, false, &entry_page) ||
            (physical[i] & ~4095u) == (entry_page & ~4095u)) return false;
        for (unsigned s = 0; s < 2; s++) {
            uint32_t stack_page;
            uint32_t va = e->regs[R_ESP] - (s ? 1 : sizeof(stack));
            if (!translate(e, va, false, &stack_page) ||
                (physical[i] & ~4095u) == (stack_page & ~4095u)) return false;
        }
        for (unsigned j = 0; j < i; j++)
            if ((uint64_t)physical[i] < (uint64_t)physical[j] + plan.writes[j].size &&
                (uint64_t)physical[j] < (uint64_t)physical[i] + w->size) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        const Doa3MotionBankIntent *w = &plan.writes[i];
        if (address_space_write(&address_space_memory, physical[i],
                MEMTXATTRS_UNSPECIFIED, w->bytes, w->size) != MEMTX_OK)
            g_assert_not_reached();
    }
    return true;
}


uint32_t xemu_xbe_runtime_entry;
uint32_t xemu_xbe_runtime_entry2;
uint32_t xemu_doa3_mm_init_entry;
static bool doa3_mm_ready_state, doa3_mm_pending_state, doa3_mm_requested;
static void doa3_mm_set_entry(uint32_t entry)
{
    if (entry != xemu_doa3_mm_init_entry) {
        xemu_doa3_mm_init_entry = entry;
        if (first_cpu) {
            RunState saved = runstate_get();
            bool pause = runstate_is_running() && !current_cpu;
            if (pause) vm_stop(RUN_STATE_PAUSED);
            tb_flush__exclusive_or_serial();
            if (pause) vm_resume(saved);
        }
    }
}
void xemu_doa3_mm_watch(bool enable)
{
    doa3_mm_requested = enable;
    doa3_mm_ready_state = doa3_mm_pending_state = false;
    doa3_mm_set_entry(enable ? UINT32_C(0x8001e88a) : 0);
}
bool xemu_doa3_retain_hooks;
static void doa3_retain_set_hooks(bool enabled)
{
    if (xemu_doa3_retain_hooks == enabled) return;
    xemu_doa3_retain_hooks = enabled;
    if (first_cpu) {
        RunState saved = runstate_get();
        bool pause = runstate_is_running() && !current_cpu;
        if (pause) vm_stop(RUN_STATE_PAUSED);
        tb_flush__exclusive_or_serial();
        if (pause) vm_resume(saved);
    }
}
static bool doa3_retain_owner_ready(CPUState *, uint32_t, uint32_t);
#include "patches/doa3/xemu-doa3-kernel-runtime.inc"
static bool ngb_empty_mm_doa_prepare(uint64_t *);
static bool ngb_empty_mm_doa_commit_ready(uint64_t);
static void ngb_empty_mm_doa_commit(void);
#include "patches/doa3/xemu-doa3-motion-runtime.inc"
#include "patches/doa3/xemu-doa3-handoff-provider.inc"
#include "patches/doa3/xemu-doa3-retain-runtime.inc"
bool xemu_xbe_runtime_enabled = true;
bool xemu_d3d8_state_filter;
static bool doa3_fast_io;
#include "patches/doa3/xemu-doa3-ready-motion-runtime.inc"
#include "patches/doa3/xemu-doa3-file-runtime.inc"

void xemu_doa3_fast_io_configure(bool enabled)
{
    doa3_fast_io = enabled;
}

static const uint8_t *disc_bytes(BlockBackend *blk, uint64_t offset,
                                  size_t size, uint8_t *scratch)
{
    if (offset > INT64_MAX) {
        return NULL;
    }
    const uint8_t *view = lr_disk_view(blk, offset, size);
    return view ? view :
        (lr_disk_read_metadata(blk, offset, scratch, size) < 0 ? NULL : scratch);
}

static bool doa3_motion_source_read(void *opaque, uint64_t offset,
                                    void *data, unsigned bytes)
{
    return lr_disk_read_metadata(opaque, offset, data, bytes) == 0;
}

bool xemu_doa3_motion_disc_eligible(BlockBackend *blk)
{
    int64_t bytes = blk ? blk_getlength(blk) : -1;
    return bytes > 0 && doa3_motion_disc_eligible(doa3_motion_source_read, blk,
                                                (uint64_t)bytes);
}

static uint32_t disc_entry(BlockBackend *blk)
{
    uint8_t vbuf[2048], nbuf[14], name[256], hbuf[0x178], cbuf[0x1dc];
    const uint8_t *volume = blk ? disc_bytes(blk, 65536, sizeof(vbuf), vbuf) : NULL;
    if (!volume ||
        memcmp(volume, "MICROSOFT*XBOX*MEDIA", 20) ||
        memcmp(volume + 2028, "MICROSOFT*XBOX*MEDIA", 20)) {
        return 0;
    }
    uint64_t root = (uint64_t)ldl_le_p(volume + 20) * 2048;
    uint32_t size = ldl_le_p(volume + 24), offset = 0;
    if (size < 14 || size > 8 * 1024 * 1024) {
        return 0;
    }
    for (unsigned steps = 0; steps < 64; steps++) {
        const uint8_t *node;
        if (offset > size - 14 ||
            !(node = disc_bytes(blk, root + offset, sizeof(nbuf), nbuf)) ||
            node[13] > size - offset - 14 ||
            lr_disk_read_metadata(blk, root + offset + 14, name, node[13]) < 0) {
            return 0;
        }
        name[node[13]] = 0;
        int compare = g_ascii_strcasecmp("default.xbe", (char *)name);
        if (!compare) {
            uint64_t file = (uint64_t)ldl_le_p(node + 4) * 2048;
            uint32_t bytes = ldl_le_p(node + 8);
            const uint8_t *h, *cert;
            if (node[12] & 0x10 || bytes < sizeof(hbuf) ||
                !(h = disc_bytes(blk, file, sizeof(hbuf), hbuf))) {
                return 0;
            }
            uint32_t c = ldl_le_p(h + 0x118);
            uint32_t headers = ldl_le_p(h + 0x108);
            if (ldl_le_p(h + 0x104) != 0x10000 || c < 0x10178 ||
                headers > bytes || c - 0x10000 > bytes ||
                bytes - (c - 0x10000) < sizeof(cbuf) ||
                !(cert = disc_bytes(blk, file + c - 0x10000, sizeof(cbuf), cbuf))) {
                return 0;
            }
            if (ngb_fast_io_probe(h, sizeof(hbuf), cert, sizeof(cbuf)))
                return NGB_FAST_IO_ENTRY;
            XbeRuntimePlan plan;
            uint32_t doa3_entry = xemu_doa3_expansion_probe(h, sizeof(hbuf),
                                                          cert, sizeof(cbuf));
            if (doa3_entry) {
                return doa3_entry;
            }
            return xbe_runtime_plan(h, sizeof(hbuf), cert, sizeof(cbuf), false, &plan) ?
                   plan.entry : 0;
        }
        uint32_t child = lduw_le_p(node + (compare < 0 ? 0 : 2));
        if (!child) {
            return 0;
        }
        offset = child * 4;
    }
    return 0;
}

void xemu_xbe_runtime_disc(BlockBackend *blk)
{
    uint32_t entry = disc_entry(blk);
    int64_t bytes = blk ? blk_getlength(blk) : -1;
    ngb_fast_io_media = entry == NGB_FAST_IO_ENTRY && bytes > 0 &&
        ngb_fast_io_disc_eligible(doa3_motion_source_read, blk, (uint64_t)bytes);
    xemu_ngb_ram_disc(blk,ngb_fast_io_media);
    if (entry != xemu_xbe_runtime_entry) {
        xemu_xbe_runtime_entry = entry;
        /* TBs with this entry always get the helper, even if the header is
         * not loaded yet. Flush old code when changing content so cached
         * code from another title cannot bypass the execution-time check.
         * Called on initial attachment or with the sole vCPU stopped. */
        if (first_cpu) {
            tb_flush__exclusive_or_serial();
        }
    }
}

static bool guest_ram(CPUState *cpu, uint32_t address, uint8_t *data,
                       size_t size, bool write)
{
    while (size) {
        hwaddr phys = cpu_get_phys_page_debug(cpu, address & TARGET_PAGE_MASK);
        size_t amount = MIN(size, TARGET_PAGE_SIZE - (address & ~TARGET_PAGE_MASK));
        if (phys == (hwaddr)-1) {
            return false;
        }
        phys += address & ~TARGET_PAGE_MASK;
        MemoryRegionSection section = memory_region_find(get_system_memory(),
                                                          phys, amount);
        bool ram = section.mr && memory_region_is_ram(section.mr) &&
                   int128_get64(section.size) >= amount;
        if (section.mr) {
            memory_region_unref(section.mr);
        }
        if (!ram || cpu_memory_rw_debug(cpu, address, data, amount, write) != 0) {
            return false;
        }
        address += amount;
        data += amount;
        size -= amount;
    }
    return true;
}

/* Video > Skip Redundant Render State: the loaded XBE's Direct3D
 * section (the library's own, by its name; the link-time-optimised build
 * has other code and none of the forms) gets the rewritten heads of
 * patches/d3d8/xemu-d3d8-state.h. At the XBE's entry point, before any of
 * its threads can be inside one. The section is read into storage of the
 * core's own: nothing is allocated. */
#include "patches/doa3/xemu-doa3-empty-mm-restore.inc"
#include "patches/doa3/xemu-doa3-motion-restore-transaction.inc"
#include "patches/ngb/xemu-ngb-ram-runtime.inc"
static uint8_t d3d8_section[512 * 1024];

static void d3d8_state_apply(CPUState *cpu, const uint8_t *h)
{
    uint32_t count = ldl_le_p(h + 0x11c), table = ldl_le_p(h + 0x120);
    unsigned heads[XEMU_D3D8_XFORM_B + 1] = { 0 };
    uint32_t i;

    if (count > 64) {
        return;
    }
    for (i = 0; i < count; i++) {
        uint8_t sh[56], name[4], out[XEMU_D3D8_SITE_MAX];
        uint32_t va, len;
        size_t at, size;
        int kind;

        if (!guest_ram(cpu, table + i * 56, sh, sizeof(sh), false)) {
            return;
        }
        va = ldl_le_p(sh + 4);
        len = MIN(ldl_le_p(sh + 8), ldl_le_p(sh + 16));
        if (!guest_ram(cpu, ldl_le_p(sh + 20), name, sizeof(name), false) ||
            memcmp(name, "D3D", 4) || !len || len > sizeof(d3d8_section) ||
            !guest_ram(cpu, va, d3d8_section, len, false)) {
            continue;
        }
        for (at = 0; at < len; at++) {
            size = xemu_d3d8_state_site(d3d8_section, len, at, 1, out, &kind);
            if (size) {
                if (guest_ram(cpu, va + at, out, size, true)) {
                    heads[kind]++;
                }
                at += size - 1;
            }
        }
    }
    if (heads[XEMU_D3D8_COPY_A] + heads[XEMU_D3D8_COPY_B] +
        heads[XEMU_D3D8_XFORM_A] + heads[XEMU_D3D8_XFORM_B]) {
        info_report("Skip Redundant Render State: %u "
                    "SetMaterial-like and %u SetTransform heads of the "
                    "game's Direct3D library rewritten",
                    heads[XEMU_D3D8_COPY_A] + heads[XEMU_D3D8_COPY_B],
                    heads[XEMU_D3D8_XFORM_A] + heads[XEMU_D3D8_XFORM_B]);
    } else {
        info_report("Skip Redundant Render State: this "
                    "game's Direct3D library has none of the known "
                    "function heads; nothing changed");
    }
}

/* Once a frame, with the CPU stopped: an XBE the disc's own has launched
 * (a launcher's game) gets its entry point watched too. The blocks made
 * before it was known are forgotten once. */
/* A loaded XBE's entry point from its header, or 0: the address the
 * kernel jumps to once the image is loaded (it is stored exclusive-ored
 * with the retail or the debug key, and plain once the kernel has used
 * it). Any title's; xbe_runtime_plan() is the compatibility patch's. */
static uint32_t d3d8_xbe_entry(const uint8_t *h)
{
    static const uint32_t keys[] = { 0xa8fc57ab, 0x94859d4b, 0 };
    uint32_t headers = ldl_le_p(h + 0x108), image = ldl_le_p(h + 0x10c);
    unsigned i;

    if (ldl_le_p(h) != 0x48454258 || ldl_le_p(h + 0x104) != 0x10000 ||
        headers < 0x178 || headers > 32768 || image < headers ||
        image > 64 * 1024 * 1024) {
        return 0;
    }
    for (i = 0; i < ARRAY_SIZE(keys); i++) {
        uint32_t entry = ldl_le_p(h + 0x128) ^ keys[i];

        if (entry >= 0x10000 + headers && entry < 0x10000 + image) {
            return entry;
        }
    }
    return 0;
}

/* Once a frame, with the CPU stopped, while the option is on: the entry
 * point of the XBE that is loaded (the disc's, or one that one has
 * launched) is the address whose block calls xemu_xbe_runtime_apply().
 * The header is there well before the kernel has read the image's
 * sections from the disc and jumps to it. */
void xemu_xbe_runtime_frame(CPUState *cpu)
{
    static uint32_t seen;
    uint8_t h[0x178], word[4];
    uint32_t entry;

    if (!xemu_d3d8_state_filter ||
        !guest_ram(cpu, 0x10128, word, sizeof(word), false) ||
        ldl_le_p(word) == seen) {
        return;
    }
    seen = ldl_le_p(word);
    if (!guest_ram(cpu, 0x10000, h, sizeof(h), false)) {
        return;
    }
    entry = d3d8_xbe_entry(h);
    if (!entry || entry == xemu_xbe_runtime_entry2) {
        return;
    }
    xemu_xbe_runtime_entry2 = entry;
    {
        /* (blocks made at the address before it was the entry: none once
         * the image's own bytes are written there, which forgets them;
         * any there now are of the same bytes, without the call) */
        hwaddr phys = cpu_get_phys_page_debug(cpu, entry & TARGET_PAGE_MASK);

        if (phys != (hwaddr)-1) {
            MemoryRegionSection section =
                memory_region_find(get_system_memory(), phys, TARGET_PAGE_SIZE);

            if (section.mr) {
                if (memory_region_is_ram(section.mr)) {
                    ram_addr_t ram = memory_region_get_ram_addr(section.mr) +
                                     section.offset_within_region;

                    tb_invalidate_phys_range(cpu, ram,
                                             ram + TARGET_PAGE_SIZE - 1);
                }
                memory_region_unref(section.mr);
            }
        }
    }
}

void xemu_xbe_runtime_apply(CPUState *cpu, uint64_t pc)
{
    xemu_ngb_ram_apply(cpu,pc);
    doa3_file_entry(cpu, pc);
    unsigned ready_motion_action = ready_motion_commit_pre(cpu, pc);
    Doa3ReadyMotionBefore ready_motion_entry = ready_motion_before(cpu, pc);
    doa3_kernel_runtime_entry(cpu, pc);
    xemu_doa3_motion_entry(cpu, pc);
    if (ready_motion_action != READY_MOTION_PRE_COMMITTED_FIX)
        doa3_retain_entry(cpu, pc);
    ready_motion_commit_after(cpu, pc, &ready_motion_entry,
        ready_motion_action == READY_MOTION_PRE_RETRY_READ);
    if (pc == DOA3_EXPANSION_ENTRY && doa3_fast_io &&
        !xemu_doa3_expansion_pending() && !xemu_doa3_motion_native_pending() &&
        !doa3_startup_entry_apply(cpu)) {
        xemu_doa3_expansion_set_reservation_required(false);
    }
    xemu_doa3_expansion_entry(cpu, pc);
    if (pc == NGB_FAST_IO_ENTRY && ngb_fast_io && ngb_fast_io_media)
        ngb_fast_io_entry_apply(cpu);
    uint8_t h[0x178], cert[0x1dc], flags[4];
    XbeRuntimePlan plan;
    if ((pc != xemu_xbe_runtime_entry && pc != xemu_xbe_runtime_entry2) ||
        !guest_ram(cpu, 0x10000, h, sizeof(h), false)) {
        return;
    }
    if (xemu_d3d8_state_filter && pc == d3d8_xbe_entry(h)) {
        d3d8_state_apply(cpu, h);
    }
    if (!xemu_xbe_runtime_enabled || pc != xemu_xbe_runtime_entry) {
        return;
    }
    uint32_t c = ldl_le_p(h + 0x118), headers = ldl_le_p(h + 0x108);
    if (headers > 32768 || c < 0x10178 || c > 0x10000 + headers ||
        0x10000 + headers - c < sizeof(cert) ||
        !guest_ram(cpu, c, cert, sizeof(cert), false) ||
        !xbe_runtime_plan(h, sizeof(h), cert, sizeof(cert), true, &plan) ||
        pc != plan.entry) {
        return;
    }
    uint32_t value = ldl_le_p(cert + 0x1d8);
    if (!(value & 1)) {
        return;
    }
    stl_le_p(flags, value & ~1u);
    if (guest_ram(cpu, plan.flags, flags, sizeof(flags), true)) {
        info_report("Otogi: runtime disc-check compatibility applied "
                    "to loaded XBE (%08x -> %08x); image unchanged",
                    value, value & ~1u);
    }
}
