/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <math.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xemu-doa3-fps.h"
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define g_assert(x) assert(x)
#define g_assert_not_reached() assert(!"unexpected range")
#define LR_DSP_EXTERNAL_GUARD ((void)0)
typedef uint64_t hwaddr;
typedef int MemTxResult;
#define MEMTX_OK 0
#define MEMTXATTRS_UNSPECIFIED 0
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~(hwaddr)(TARGET_PAGE_SIZE - 1))
typedef struct MemoryRegion { unsigned kind; } MemoryRegion;
static MemoryRegion region;
static uint8_t memory[0xd00000];
static bool doa3_fps_validated = true, guard = true, alias, full_identity;
static uint32_t failed_read;
static int failed_map = -1;
static unsigned maps, stores, invalidations, guard_calls;
static int address_space_memory;
static unsigned doa3_follow_key = UINT_MAX;
static bool fixture_follow_supported(Doa3Read read, void *opaque)
{
    (void)read;
    (void)opaque;
    guard_calls++;
    return full_identity ? doa3_follow_supported(read, opaque) : guard;
}
static int virt_to_phys(uint32_t address, hwaddr *physical)
{
    if ((int)maps++ == failed_map || address == failed_read)
        return -1;
    *physical = address;
    return 0;
}
static MemoryRegion *address_space_translate(int *space, hwaddr physical,
    hwaddr *offset, hwaddr *length, bool write, int attrs)
{
    assert(physical + *length <= sizeof(memory));
    *offset = alias && write ? 0x8c65e : physical;
    if (region.kind == 4)
        *length = 1;
    return &region;
}
static bool memory_region_is_ram(MemoryRegion *r) { return r->kind != 1; }
static bool memory_region_is_rom(MemoryRegion *r) { return r->kind == 2; }
static bool memory_region_is_ram_device(MemoryRegion *r) { return r->kind == 3; }
static uint8_t *memory_region_get_ram_ptr(MemoryRegion *r) { return memory; }
static void memory_region_set_dirty(MemoryRegion *r, hwaddr offset, unsigned n)
{
    assert(!"follow patch must invalidate code through address-space stores");
}
static void lr_dsp_ownership_callback(void *p, MemoryRegion *r, hwaddr a,
                                      hwaddr n, bool write) {}
static MemTxResult address_space_write(int *space, hwaddr physical, int attrs,
                                       const void *data, unsigned size)
{
    bool allowed = false;
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_helpers); i++)
        allowed |= physical == doa3_follow_helpers[i].address && size == 15;
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_callers); i++)
        allowed |= physical == doa3_follow_callers[i].address && size == 4;
    assert(allowed);
    memcpy(memory + physical, data, size);
    stores++;
    invalidations++;
    return MEMTX_OK;
}
/* DECLARATIONS */
/* PRODUCTION */
static bool read_memory(void *opaque, uint32_t address, void *data, unsigned n)
{
    if (address == failed_read || address > sizeof(memory) - n)
        return false;
    memcpy(data, memory + address, n);
    return true;
}
static void store(uint32_t a, uint32_t n)
{
    for (unsigned i = 0; i < 4; i++)
        memory[a + i] = n >> (i * 8);
}

static void initialize(bool enabled)
{
    memset(memory, 0, sizeof(memory));
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_helpers); i++) {
        uint32_t address = doa3_follow_helpers[i].address;
        memory[address - 1] = 0xc3;
        memset(memory + address, 0x90, 15);
        if (enabled)
            memcpy(memory + address, doa3_follow_helpers[i].bytes, 15);
    }
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_callers); i++)
        store(doa3_follow_callers[i].address, enabled ? doa3_follow_callers[i].patched : doa3_follow_callers[i].original);
    guard = doa3_fps_validated = true;
    alias = false;
    failed_map = -1;
    failed_read = maps = stores = invalidations = guard_calls = region.kind = 0;
    doa3_follow_key = UINT_MAX;
}
static void verify(bool enabled)
{
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_callers); i++)
        assert(doa3_fps_u32(memory + doa3_follow_callers[i].address) ==
               (enabled ? doa3_follow_callers[i].patched : doa3_follow_callers[i].original));
    if (enabled)
        for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_helpers); i++)
            assert(!memcmp(memory + doa3_follow_helpers[i].address, doa3_follow_helpers[i].bytes, 15));
    assert(stores == invalidations);
}
static void private_xbe(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long length = ftell(f);
    assert(length > 0x1000 && !fseek(f, 0, SEEK_SET));
    uint8_t *xbe = malloc(length);
    assert(xbe && fread(xbe, 1, length, f) == (size_t)length);
    fclose(f);
    unsigned sections = doa3_fps_u32(xbe + 0x120) - 0x10000;
    unsigned count = doa3_fps_u32(xbe + 0x11c);
    assert(count < 64 && sections + count * 56 <= (unsigned)length);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *s = xbe + sections + i * 56;
        unsigned va = doa3_fps_u32(s + 4), raw = doa3_fps_u32(s + 12), size = doa3_fps_u32(s + 16);
        assert(va + size <= sizeof(memory) && raw + size <= (unsigned)length);
        memcpy(memory + va, xbe + raw, size);
    }
    free(xbe);
    doa3_follow_key = UINT_MAX;
    full_identity = true;
    assert(doa3_follow_supported(doa3_read_ram, NULL));
    assert(doa3_follow_supported(read_memory, NULL));
    assert(xemu_doa3_set_follow_rate(120));
    assert(doa3_follow_supported(read_memory, NULL));
    unsigned mutations = 0;
    const uint32_t start[] = {0x24f60, 0x24fe0, 0x190f34};
    const unsigned size[] = {128, 64, 21};
    for (unsigned i = 0; i < ARRAY_SIZE(start); i++)
        for (unsigned b = 0; b < size[i]; b++) {
            memory[start[i] + b] ^= 1;
            assert(!doa3_follow_supported(read_memory, NULL));
            memory[start[i] + b] ^= 1;
            mutations++;
        }
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_helpers); i++)
        for (unsigned b = 0; b < 16; b++) {
            uint32_t address = doa3_follow_helpers[i].address - 1 + b;
            memory[address] ^= 1;
            assert(!doa3_follow_supported(read_memory, NULL));
            memory[address] ^= 1;
            mutations++;
        }
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_follow_callers); i++)
        for (unsigned b = 0; b < 13; b++) {
            uint32_t address = doa3_follow_callers[i].address - 3 + b;
            memory[address] ^= 1;
            assert(!doa3_follow_supported(read_memory, NULL));
            memory[address] ^= 1;
            mutations++;
        }
    assert(xemu_doa3_set_follow_rate(0));
    assert(doa3_follow_supported(read_memory, NULL));
    printf("Follow original USA, retained-helper OFF ownership and %u code guard mutations PASS\n", mutations);
}
int main(int argc, char **argv)
{
    const unsigned fps[] = {0, 60, 90, 120};
    for (unsigned old = 0; old < 2; old++)
        for (unsigned rate = 0; rate < ARRAY_SIZE(fps); rate++) {
            initialize(old);
            bool enabled = fps[rate] >= 90;
            assert(xemu_doa3_set_follow_rate(fps[rate]));
            verify(enabled);
            assert(stores == (enabled == old ? 0u : enabled ? 29u : 9u));
            unsigned before = stores;
            assert(xemu_doa3_set_follow_rate(fps[rate]) && stores == before);
            doa3_follow_key = UINT_MAX;
            assert(xemu_doa3_set_follow_rate(0));
            verify(false);
        }
    for (unsigned old = 0; old < 2; old++) {
        initialize(old);
        assert(xemu_doa3_set_follow_rate(old ? 0 : 120));
        unsigned total_maps = maps;
        for (unsigned fault = 0; fault < total_maps; fault++) {
            initialize(old);
            failed_map = fault;
            assert(!xemu_doa3_set_follow_rate(old ? 0 : 120) && !stores);
            verify(old);
        }
        for (unsigned kind = 1; kind < 5; kind++) {
            initialize(old);
            region.kind = kind;
            assert(!xemu_doa3_set_follow_rate(old ? 0 : 120) && !stores);
        }
        initialize(old);
        alias = true;
        assert(!xemu_doa3_set_follow_rate(old ? 0 : 120) && !stores);
        initialize(old);
        guard = false;
        assert(!xemu_doa3_set_follow_rate(old ? 0 : 120) && !stores && guard_calls == 1);
    }
    initialize(false);
    doa3_fps_validated = false;
    assert(!xemu_doa3_set_follow_rate(120) && !stores && !maps);
    assert(xemu_doa3_set_follow_rate(0));
    initialize(false);
    assert(!xemu_doa3_set_follow_rate(50) && !stores);
    if (argc == 2)
        private_xbe(argv[1]);
    puts("Follow actual code-write wrapper, all 76 mapping faults, aliases, ROM/device/short maps, OFF and fresh-load ownership PASS");
}
