/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual production manager with asset-free CPU/drive transport. Source-profile
 * admission is a controlled boundary; the original USA60 profile/native-fixup
 * execution proof is separate. Metadata and payload validators remain real. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#define XEMU_DOA3_RETAIN_PROFILES_H
#define DOA3_RETAIN_SLOT_BYTES UINT32_C(0x001b2000)
#define DOA3_RETAIN_INDEX_BYTES 8192u
#define DOA3_RETAIN_PROFILE_COUNT 1u
typedef bool (*Doa3RetainRead)(void *, uint32_t, void *, unsigned);
typedef struct {
    uint16_t id;
    uint32_t bytes, index_bytes;
    uint64_t source_fnv64;
} Doa3RetainProfile;
static Doa3RetainProfile doa3_retain_profiles[1];
static bool sources_ok = true, admit_ok = true, bank0_prefer;
static const uint16_t doa3_retain_ids[4][26] = { { 262 } };
static const struct {
    uint32_t address;
    unsigned bytes;
    uint64_t fnv64;
} doa3_retain_source_spans[] = { { 0x12300, 4, 0 } };
static const Doa3RetainProfile *doa3_retain_profile(unsigned id)
{
    return id == 262 ? &doa3_retain_profiles[0] : NULL;
}
static const Doa3RetainProfile *doa3_retain_admit(unsigned bank, unsigned id,
                                                  const uint8_t keys[4][8])
{
    (void)keys;
    return admit_ok && bank < 4 ? doa3_retain_profile(id) : NULL;
}
static const Doa3RetainProfile *doa3_retain_admit_mode(unsigned bank, unsigned id,
    const uint8_t keys[4][8], unsigned mode)
{
    return bank0_prefer && bank == 0 && mode == 3 && keys[0][0] == 2 ? doa3_retain_profile(id) :
        doa3_retain_admit(bank, id, keys);
}
static bool doa3_retain_sources(Doa3RetainRead r, void *p)
{
    (void)r;
    (void)p;
    return sources_ok;
}
#define R_EAX 0
#define R_ESP 4
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define RUN_STATE_INTERNAL_ERROR 7
#define g_assert assert
#define info_report(...) ((void)0)
#define error_report(fmt, reason) ((void)(fmt), (void)(reason))
typedef struct {
    uint32_t regs[8], eip, eflags, flags, cr[5];
} CPUX86State;
typedef struct {
    CPUX86State env;
} CPUState;
#define X86_CPU(c) (c)
static CPUState cpu;
static CPUState *first_cpu = &cpu;
static struct {
    bool patched, constructor;
    uint32_t physical, motion_bytes;
} motion_runtime;
static uint8_t arena[0x9b3000], low[0xa00000], raw[512], reference[512];
static unsigned writes, indexwrites, payloadwrites, metawrites, reads,
    tailreads;
static int address_space_memory;
static uint32_t fail_map = UINT32_MAX, fail_read = UINT32_MAX,
                fail_write = UINT32_MAX;
static bool stopped, context_ok = true, hooks_enabled;
static uint32_t alias_page = UINT32_MAX, alias_target;
static jmp_buf escaped;
static uint32_t ldl_le_p(const void *p)
{
    const uint8_t *b = p;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 |
           (uint32_t)b[3] << 24;
}
static void stl_le_p(void *p, uint32_t v)
{
    uint8_t *b = p;
    for (unsigned i = 0; i < 4; i++)
        b[i] = (uint8_t)(v >> (i * 8));
}
static void stq_le_p(void *p, uint64_t v)
{
    uint8_t *b = p;
    for (unsigned i = 0; i < 8; i++)
        b[i] = (uint8_t)(v >> (i * 8));
}
static bool read_guest(CPUX86State *e, uint32_t a, void *out, unsigned n)
{
    (void)e;
    reads++;
    if (a >= 0x86800000)
        tailreads++;
    if (a <= fail_read && (uint64_t)a + n > fail_read)
        return false;
    if (a >= 0x86000000 && (uint64_t)a + n <= 0x869b3000) {
        memcpy(out, arena + (a - 0x86000000), n);
        return true;
    }
    if ((uint64_t)a + n <= sizeof(low)) {
        memcpy(out, low + a, n);
        return true;
    }
    return false;
}
static bool translate(CPUX86State *e, uint32_t a, bool wr, uint32_t *pa)
{
    (void)e;
    (void)wr;
    if ((a & ~4095u) == fail_map)
        return false;
    if ((a & ~4095u) == alias_page) {
        *pa = alias_target + (a & 4095);
        return true;
    }
    if (a >= 0x86000000 && a < 0x869b3000) {
        *pa = a - 0x80000000;
        return true;
    }
    if (a < sizeof(low)) {
        *pa = a;
        return true;
    }
    return false;
}
static bool physical_ram(uint32_t pa, unsigned n)
{
    return (pa >= 0x06000000 && (uint64_t)pa + n <= 0x069b3000) ||
           (uint64_t)pa + n <= sizeof(low);
}
static int address_space_write(void *s, uint32_t pa, int attr, const void *data,
                               unsigned n)
{
    (void)s;
    (void)attr;
    if (pa <= fail_write && (uint64_t)pa + n > fail_write)
        return 1;
    assert(physical_ram(pa, n));
    writes++;
    if (pa >= 0x06000000) {
        memcpy(arena + (pa - 0x06000000), data, n);
        if (pa < 0x06800000)
            indexwrites += n;
        else if (pa < 0x069b2000)
            payloadwrites += n;
        else
            metawrites += n;
    } else
        memcpy(low + pa, data, n);
    return 0;
}
static bool doa3_mm_context(CPUX86State *e)
{
    (void)e;
    return context_ok;
}
typedef struct {
    unsigned unit;
} DriveInfo;
typedef struct {
    uint64_t identity, generation;
} BlockBackend;
static DriveInfo drives[2] = { { 0 }, { 1 } };
static BlockBackend blocks[2];
static bool media_ok = true;
#define IF_IDE 1
static DriveInfo *drive_get(int type, int bus, int unit)
{
    assert(type == 1 && bus == 0 && unit < 2);
    return &drives[unit];
}
static BlockBackend *blk_by_legacy_dinfo(DriveInfo *d)
{
    return &blocks[d->unit];
}
static bool lr_disk_is_xbox_disc(BlockBackend *b)
{
    (void)b;
    return media_ok;
}
static uint64_t lr_disk_read_identity(BlockBackend *b)
{
    return b->identity;
}
static uint64_t blk_get_guest_write_generation(BlockBackend *b)
{
    return b->generation;
}
static void vm_stop(int reason)
{
    assert(reason == 7);
    stopped = true;
}
static void cpu_loop_exit_noexc(CPUState *c)
{
    (void)c;
    longjmp(escaped, 1);
}
/* Production manager include and lifecycle assertions follow. */
static uint64_t fixture_fnv(const void *p, unsigned n)
{
    const uint8_t *b = p;
    uint64_t h = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < n; i++)
        h = (h ^ b[i]) * UINT64_C(1099511628211);
    return h;
}
static void fixture_assets(void)
{
    /* Two outer entries share one record. Every channel references bounded
     * data, including one original zero word which native fixup rebases to the
     * origin. */
    memset(raw, 0x6a, sizeof(raw));
    stl_le_p(raw, 16);
    stl_le_p(raw + 4, 16);
    stl_le_p(raw + 8, 0);
    for (unsigned i = 0; i < 44; i++)
        stl_le_p(raw + 16 + i * 4, i ? 192 + i * 4 : 0);
    doa3_retain_profiles[0] =
        (Doa3RetainProfile){ 262, sizeof(raw), 12,
                             fixture_fnv(raw, sizeof(raw)) };
    memcpy(reference, raw, sizeof(raw));
    stl_le_p(reference, 0x86800010);
    stl_le_p(reference + 4, 0x86800010);
    for (unsigned i = 0; i < 44; i++)
        stl_le_p(reference + 16 + i * 4, 0x86800000 + (i ? 192 + i * 4 : 0));
}
static void readframe(unsigned bank, uint32_t sp, bool async)
{
    stl_le_p(low + sp + (async ? 12 : 8) + 32, UINT32_C(0xd017ff00) | bank);
    stl_le_p(low + 0x4a10c8, async ? 0x80020 : 0x80070);
    cpu.env.regs[R_ESP] = sp;
    stl_le_p(low + sp, async ? 0x80030 : 0x8007f);
    stl_le_p(low + sp + 4, 262);
    stl_le_p(low + sp + 8, 0x86000000 + bank * 0x200000);
    stl_le_p(low + sp + 12, async ? 0 : 0x800b9);
    stl_le_p(low + sp + 16, 0x800b9);
}
static void fixframe(unsigned bank, uint32_t sp, bool async)
{
    cpu.env.regs[R_ESP] = sp + (async ? 12 : 8);
    stl_le_p(low + cpu.env.regs[R_ESP], 0x800bf);
    stl_le_p(low + cpu.env.regs[R_ESP] + 4, UINT32_C(0xd017ff00) | bank);
    stl_le_p(low + cpu.env.regs[R_ESP] + 32, UINT32_C(0xd017ff00) | bank);
    stl_le_p(low + cpu.env.regs[R_ESP] + 8, 262);
    stl_le_p(low + cpu.env.regs[R_ESP] + 12, 0x86000000 + bank * 0x200000);
    stl_le_p(low + cpu.env.regs[R_ESP] + 20, 0x80783);
}

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define BLOCK_LIBRETRO_DISK_VIEW_H
#define QEMU_TIMER_H
#define QEMU_CLOCK_HOST 0
static int64_t qemu_clock_get_ns(int clock)
{
    (void)clock;
    return 100;
}
typedef struct {
    CPUState *cpu;
    unsigned count, tables;
    uint32_t table[64];
    struct {
        uint32_t va, pa;
    } map[64];
} Doa3StartupMemory;
static bool startup_read(void *p, uint32_t a, void *out, unsigned n)
{
    return read_guest(&((Doa3StartupMemory *)p)->cpu->env, a, out, n);
}
static bool physical_read(uint32_t pa, void *out, unsigned n)
{
    if (pa >= 0x06000000 && (uint64_t)pa + n <= 0x069b3000) {
        memcpy(out, arena + (pa - 0x06000000), n);
        return true;
    }
    if ((uint64_t)pa + n > sizeof(low))
        return false;
    memcpy(out, low + pa, n);
    return true;
}
static int64_t g_get_real_time(void)
{
    return 100;
}
static int64_t g_get_monotonic_time(void)
{
    return 101;
}
static void doa3_retain_set_hooks(bool enabled)
{
    hooks_enabled = enabled;
}
#define DOA3_RETAIN_RUNTIME_SOURCES(cpu) \
    (sources_ok && doa3_mm_context(&(cpu)->env))
#ifndef DOA3_RETAIN_RUNTIME_INCLUDE
#define DOA3_RETAIN_RUNTIME_INCLUDE "patches/doa3/xemu-doa3-retain-runtime.inc"
#endif
#include DOA3_RETAIN_RUNTIME_INCLUDE
static bool event(uint32_t pc)
{
    if (!setjmp(escaped)) {
        doa3_retain_entry(&cpu, pc);
        return false;
    }
    return true;
}
static Doa3RetainMeta metadata(void)
{
    Doa3RetainMeta m;
    assert(doa3_retain_meta_decode(arena + 0x9b2000, 4096, &m));
    return m;
}
static void clear_counts(void)
{
    writes = indexwrites = payloadwrites = metawrites = reads = tailreads = 0;
}
static void setup(void)
{
    memset(&cpu, 0, sizeof(cpu));
    memset(arena, 0xd5, sizeof(arena));
    memset(low, 0, sizeof(low));
    fixture_assets();
    xemu_doa3_retain_reset();
    motion_runtime.patched = true;
    motion_runtime.constructor = false;
    motion_runtime.physical = 0x06000000;
    motion_runtime.motion_bytes = DOA3_RETAIN_BYTES;
    cpu.env.cr[3] = 0xf000;
    stl_le_p(low + 0xf000, 0x83);
    stl_le_p(low + 0xf004, 0x400083);
    stl_le_p(low + 0xf008, 0x800083);
    stl_le_p(low + 0xf000 + 0x218 * 4, 0x06000083);
    stl_le_p(low + 0xf000 + 0x219 * 4, 0x06400083);
    stl_le_p(low + 0xf000 + 0x21a * 4, 0x06800083);
    cpu.env.flags = cpu.env.eflags = 0x246;
    blocks[0] = (BlockBackend){ 22, 23 };
    blocks[1] = (BlockBackend){ 11, 0 };
    sources_ok = admit_ok = media_ok = context_ok = true;
    bank0_prefer = false;
    fail_map = fail_read = fail_write = UINT32_MAX;
    alias_page = UINT32_MAX;
    stopped = false;
    for (unsigned i = 0; i < 4; i++)
        low[0x4a1062 + i * 8] = 2;
    clear_counts();
    assert(doa3_retain_owner_ready(&cpu, 0x06000000, DOA3_RETAIN_BYTES));
    assert(hooks_enabled && metadata().state == DOA3_RETAIN_META_EMPTY);
    clear_counts();
}
static void redirect(unsigned bank, uint32_t sp, bool async)
{
    readframe(bank, sp, async);
    assert(!event(0x7e720) && !stopped && xemu_doa3_retain_pending());
    assert(!xemu_doa3_retain_save_validate());
    cpu.env.regs[R_ESP] = sp - 76;
    cpu.env.regs[R_EAX] = 1;
    assert(!event(0x7e7aa) && !stopped && xemu_doa3_retain_pending());
    assert(ldl_le_p(low + sp + 8) == 0x86800000);
    assert(metadata().state == DOA3_RETAIN_META_EMPTY);
    memcpy(arena + 0x800000, raw, sizeof(raw));
    memset(arena + 0x800000 + sizeof(raw), 0, 2048 - sizeof(raw));
}
static void ready(unsigned bank, uint32_t sp, bool async)
{
    redirect(bank, sp, async);
    fixframe(bank, sp, async);
    assert(event(0x7e030) && !stopped);
    assert(!xemu_doa3_retain_pending() &&
           metadata().state == DOA3_RETAIN_META_READY);
    assert(!memcmp(arena + 0x800000, reference, sizeof(reference)));
    assert(!memcmp(arena + bank * 0x200000, reference, 12));
    assert(xemu_doa3_retain_save_validate());
}
int main(int argc, char **argv)
{
    const uint32_t sp = 0x11000;
    assert(argc == 2);
    if (!strcmp(argv[1], "positive")) {
        for (unsigned async = 0; async < 2; async++) {
            setup();
            ready(2, sp, async);
            unsigned oldpayload = payloadwrites;
            uint8_t keep[512];
            memcpy(keep, arena + 0x800000, 512);
            readframe(0, sp, false);
            CPUX86State before = cpu.env;
            assert(event(0x7e720) && !stopped);
            assert(cpu.env.eip == 0x8007f && cpu.env.regs[R_EAX] == 5 &&
                   cpu.env.regs[R_ESP] == sp + 4);
            assert(cpu.env.eflags == before.eflags &&
                   payloadwrites == oldpayload);
            assert(!memcmp(arena, reference, 12) && xemu_doa3_retain_pending());
            assert(!xemu_doa3_retain_save_validate());
            fixframe(0, sp, false);
            assert(event(0x7e030) && !stopped);
            assert(!xemu_doa3_retain_pending());
            fixframe(0, sp, false);
            assert(!event(0x7e030));
            assert(!memcmp(keep, arena + 0x800000, 512));
        }
    } else if (!strcmp(argv[1], "bank0-mode")) {
        for (unsigned async=0;async<2;async++) {
            setup(); admit_ok=false;bank0_prefer=true;low[0x48a528]=3;
            ready(0,sp,async);
            for(unsigned failure=0;failure<3;failure++) {
                setup();admit_ok=false;bank0_prefer=true;low[0x48a528]=3;
                readframe(0,sp,async);assert(!event(0x7e720)&&xemu_doa3_retain_pending());
                cpu.env.regs[R_ESP]=sp-76;cpu.env.regs[R_EAX]=1;
                if(failure==0)low[0x48a528]=2;
                if(failure==1)fail_read=0x48a528;
                if(failure==2)low[0x4a1062]=0;
                unsigned before=writes;assert(!event(0x7e7aa)&&!stopped&&writes==before);
                assert(ldl_le_p(low+sp+8)==0x86000000&&!xemu_doa3_retain_pending());
            }
            setup();admit_ok=false;bank0_prefer=true;low[0x48a528]=1;
            readframe(0,sp,async);assert(!event(0x7e720)&&!xemu_doa3_retain_pending());
        }
    } else if (!strcmp(argv[1], "late")) {
        for (unsigned failure = 0; failure < 9; failure++) {
            setup();
            const uint32_t current_sp = failure == 8 ? 0x00811000 : sp;
            readframe(2, current_sp, false);
            assert(!event(0x7e720));
            cpu.env.regs[R_ESP] = current_sp - 76;
            cpu.env.regs[R_EAX] = 1;
            if (failure == 0)
                cpu.env.regs[R_EAX] = 0;
            if (failure == 1)
                blocks[0].generation++;
            if (failure == 2)
                blocks[1].identity++;
            if (failure == 3)
                media_ok = false;
            if (failure == 4)
                admit_ok = false;
            if (failure == 5)
                fail_map = sp & ~4095u;
            if (failure == 6) {
                alias_page = sp & ~4095u;
                alias_target = 0xf000;
            }
            if (failure == 7) {
                alias_page = sp & ~4095u;
                alias_target = 0x7e000;
            }
            if (failure == 8)
                stl_le_p(low + 0xf008, 0x06800001);
            unsigned before = writes;
            assert(!event(0x7e7aa) && !stopped && writes == before);
            assert(ldl_le_p(low + current_sp + 8) == 0x86400000 &&
                   !xemu_doa3_retain_pending());
            assert(metadata().state == DOA3_RETAIN_META_EMPTY);
        }
    } else if (!strcmp(argv[1], "retry")) {
        for (unsigned failure = 0; failure < 4; failure++) {
            setup();
            redirect(2, sp, false);
            if (failure == 0)
                blocks[0].generation++;
            if (failure == 1)
                blocks[1].identity++;
            if (failure == 2)
                arena[0x800000 + 400] ^= 1;
            if (failure == 3)
                fail_read = 0x86800190;
            fixframe(2, sp, false);
            unsigned before = metawrites;
            assert(event(0x7e030) && !stopped && cpu.env.eip == 0x800b3 &&
                   cpu.env.regs[R_ESP] == sp + 16);
            assert(metadata().state == DOA3_RETAIN_META_EMPTY &&
                   metawrites == before && xemu_doa3_retain_pending());
            fail_read = UINT32_MAX;
            readframe(2, sp, false);
            assert(!event(0x7e720));
            fixframe(2, sp, false);
            assert(!event(0x7e030) && !stopped && !xemu_doa3_retain_pending());
            assert(xemu_doa3_retain_save_validate());
            readframe(1, sp, false);
            assert(!event(0x7e720) && !xemu_doa3_retain_pending());
        }
    } else if (!strcmp(argv[1], "generation")) {
        for (unsigned which = 0; which < 4; which++) {
            setup();
            ready(2, sp, false);
            uint8_t saved[4096], body[512];
            memcpy(saved, arena + 0x9b2000, 4096);
            memcpy(body, arena + 0x800000, 512);
            if (which == 0)
                blocks[0].generation++;
            if (which == 1)
                blocks[1].identity++;
            if (which == 2)
                blocks[0].identity++;
            if (which == 3)
                retain_process_cookie++;
            clear_counts();
            readframe(1, sp, false);
            assert(!event(0x7e720) && !stopped && !xemu_doa3_retain_pending());
            assert(!writes && !memcmp(saved, arena + 0x9b2000, 4096) &&
                   !memcmp(body, arena + 0x800000, 512));
            assert(xemu_doa3_retain_restore_validate() && !writes);
            readframe(1, sp, false);
            assert(!event(0x7e720) && !xemu_doa3_retain_pending() && !writes);
        }
    } else if (!strcmp(argv[1], "faults")) {
        for (unsigned failure = 0; failure < 4; failure++) {
            setup();
            redirect(2, sp, false);
            if (failure == 0)
                fail_map = 0x86800000;
            if (failure == 1)
                fail_map = 0x869b2000;
            if (failure == 2)
                fail_write = 0x06400000;
            if (failure == 3)
                fail_write = 0x069b2000;
            fixframe(2, sp, false);
            assert(event(0x7e030) && stopped);
            assert(metadata().state == DOA3_RETAIN_META_EMPTY);
        }
    } else if (!strcmp(argv[1], "restore")) {
        setup();
        ready(2, sp, false);
        clear_counts();
        assert(xemu_doa3_retain_restore_validate() && !writes);
        for (unsigned off = 0; off < 512; off += 4) {
            arena[0x800000 + off] ^= 1;
            uint8_t host_before[sizeof(retain_runtime)];
            memcpy(host_before, &retain_runtime, sizeof(retain_runtime));
            assert(!xemu_doa3_retain_restore_validate());
            assert(
                !memcmp(host_before, &retain_runtime, sizeof(retain_runtime)));
            arena[0x800000 + off] ^= 1;
        }
        assert(xemu_doa3_retain_restore_validate());
        arena[0x9b2000 + 100] = 1;
        assert(!xemu_doa3_retain_restore_validate());
        arena[0x9b2000 + 100] = 0;
        assert(xemu_doa3_retain_restore_validate());
        arena[0x800000] ^= 4;
        readframe(0, sp, false);
        assert(event(0x7e720) && stopped);
    } else if (!strcmp(argv[1], "legacy")) {
        setup();
        clear_counts();
        assert(doa3_retain_owner_ready(&cpu, 0x06000000, DOA3_MOTION_BYTES));
        assert(!tailreads && !writes && !hooks_enabled);
        motion_runtime.motion_bytes = DOA3_MOTION_BYTES;
        assert(xemu_doa3_retain_save_validate() &&
               xemu_doa3_retain_restore_validate());
        assert(!tailreads && !writes && !hooks_enabled);
        motion_runtime.physical = motion_runtime.motion_bytes = 0;
        assert(xemu_doa3_retain_save_validate() &&
               xemu_doa3_retain_restore_validate());
        assert(!tailreads && !writes);
    } else if (!strcmp(argv[1], "reset")) {
        setup();
        ready(2, sp, false);
        uint8_t saved[4096];
        memcpy(saved, arena + 0x9b2000, 4096);
        clear_counts();
        xemu_doa3_retain_reset();
        assert(!writes && !xemu_doa3_retain_pending() && !hooks_enabled);
        assert(!memcmp(saved, arena + 0x9b2000, 4096));
        assert(doa3_retain_owner_ready(&cpu, 0x06000000, DOA3_RETAIN_BYTES));
        assert(metadata().state == DOA3_RETAIN_META_EMPTY);
    } else if (!strcmp(argv[1], "owner")) {
        const uint32_t badmaps[] = { 0x86000000, 0x86400000, 0x86800000,
                                     0x869b2000 };
        const uint32_t aliases[] = { 0x488000, 0x4a1000, 0x7e000, 0x12000 };
        for (unsigned i = 0; i < 8; i++) {
            setup();
            uint8_t keep[4096];
            memcpy(keep, arena + 0x9b2000, 4096);
            clear_counts();
            if (i < 4)
                fail_map = badmaps[i];
            else {
                alias_page = aliases[i - 4];
                alias_target = 0x06800000;
            }
            assert(
                !doa3_retain_owner_ready(&cpu, 0x06000000, DOA3_RETAIN_BYTES));
            assert(!writes && !memcmp(keep, arena + 0x9b2000, 4096) &&
                   !hooks_enabled);
        }
    } else if (!strcmp(argv[1], "tables")) {
        for (unsigned which = 0; which < 6; which++) {
            setup();
            ready(2, sp, false);
            clear_counts();
            uint8_t host[sizeof(retain_runtime)], keep[4096];
            memcpy(host, &retain_runtime, sizeof(retain_runtime));
            memcpy(keep, arena + 0x9b2000, 4096);
            if (which == 0)
                cpu.env.cr[3] = 0x06000000;
            if (which == 1)
                cpu.env.cr[3] = 0x069b2000;
            if (which == 2)
                stl_le_p(low + 0xf000, 0x06000001);
            if (which == 3)
                stl_le_p(low + 0xf004, 0x06800001);
            if (which == 4)
                stl_le_p(low + 0xf000 + 0x218 * 4, 0x06800001);
            if (which == 5)
                stl_le_p(low + 0xf000, 0x069b2001);
            assert(!xemu_doa3_retain_save_validate());
            assert(!xemu_doa3_retain_restore_validate());
            assert(!writes &&
                   !memcmp(host, &retain_runtime, sizeof(retain_runtime)));
            assert(
                !doa3_retain_owner_ready(&cpu, 0x06000000, DOA3_RETAIN_BYTES));
            assert(!writes && !memcmp(keep, arena + 0x9b2000, 4096));
        }
        setup();
        stl_le_p(low + 0xf000, 0x00100001);
        assert(doa3_retain_owner_ready(&cpu, 0x06000000, DOA3_RETAIN_BYTES));
    } else if (!strcmp(argv[1], "continuation")) {
        for (unsigned failure = 0; failure < 7; failure++) {
            setup();
            redirect(2, sp, false);
            fixframe(2, sp, false);
            if (failure == 0)
                cpu.env.regs[R_ESP] += 4;
            if (failure == 1)
                cpu.env.cr[3] ^= 0x1000;
            if (failure == 2)
                stl_le_p(low + cpu.env.regs[R_ESP] + 20, 0x80784);
            if (failure == 3)
                sources_ok = false;
            if (failure == 4)
                stl_le_p(low + cpu.env.regs[R_ESP] + 4, UINT32_C(0xb017ff02));
            if (failure == 5)
                stl_le_p(low + cpu.env.regs[R_ESP] + 32, UINT32_C(0xb017ff02));
            if (failure == 6)
                stl_le_p(low + 0x4a10c8, 0x80020);
            if (failure == 0) {
                assert(!event(0x7e030) && !stopped &&
                       xemu_doa3_retain_pending());
            } else {
                assert(event(0x7e030) && stopped &&
                       metadata().state == DOA3_RETAIN_META_EMPTY);
            }
        }
    } else
        assert(0);
    printf("retain runtime %s PASS\n", argv[1]);
    return 0;
}
