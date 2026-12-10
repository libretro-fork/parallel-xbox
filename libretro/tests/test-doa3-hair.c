/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xemu-doa3-fps.h"
#include "xemu-doa3-hair.h"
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
static bool doa3_fps_validated = true, guard = true, alias, real_guard;
static uint32_t failed_read;
static int failed_map = -1;
static unsigned maps, stores, invalidations, guard_calls;
static int address_space_memory;
static bool fixture_hair_supported(Doa3Read read, void *opaque)
{
    (void)read;
    (void)opaque;
    guard_calls++;
    return real_guard ? doa3_hair_supported(read, opaque) : guard;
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
    *offset = alias && write ? 0x7e421 : physical;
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
    assert(!"hair patch must invalidate code through address-space stores");
}
static void lr_dsp_ownership_callback(void *p, MemoryRegion *r, hwaddr a,
                                      hwaddr n, bool write) {}
static MemTxResult address_space_write(int *space, hwaddr physical, int attrs,
                                       const void *data, unsigned size)
{
    memcpy(memory + physical, data, size);
    stores++;
    invalidations++;
    return MEMTX_OK;
}
static unsigned doa3_hair_key = UINT_MAX, doa3_ambient_key = UINT_MAX;
static bool doa3_checkpoint_identity_validated;
static unsigned doa3_follow_key,doa3_reticle_key,doa3_crowd_key,doa3_wind_key;
static unsigned doa3_wind_scene_key,doa3_snow_ambient_key,doa3_wind_wisps_key;
/* DECLARATIONS */
/* PRODUCTION */
static bool read_memory(void *opaque, uint32_t address, void *data, unsigned n)
{
    if (address == failed_read || address > sizeof(memory) - n) return false;
    memcpy(data, memory + address, n);
    return true;
}
static void store(uint32_t address, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) memory[address + i] = value >> (8 * i);
}
static void initialize(void)
{
    memset(memory, 0, sizeof(memory));
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_hair_helpers); i++)
        memset(memory + doa3_hair_helpers[i].address, 0x90, doa3_hair_helpers[i].size);
    memcpy(memory + 0x42595, doa3_hair_caller[0], 6);
    store(0x1c3390, 0x1c0800);
    doa3_hair_key = doa3_ambient_key = UINT_MAX;
    doa3_fps_validated = guard = true;
    alias = real_guard = false;
    maps = stores = invalidations = guard_calls = failed_read = region.kind = 0;
    failed_map = -1;
}
static void verify(bool enabled)
{
    assert(!memcmp(memory + 0x42595, doa3_hair_caller[enabled], 6));
    if (enabled)
        for (unsigned i = 0; i < ARRAY_SIZE(doa3_hair_helpers); i++)
            assert(!memcmp(memory + doa3_hair_helpers[i].address,
                           doa3_hair_helpers[i].bytes, doa3_hair_helpers[i].size));
}
static void load_private_xbe(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long length = ftell(file);
    assert(length > 0x1000 && !fseek(file, 0, SEEK_SET));
    uint8_t *xbe = malloc(length);
    assert(xbe && fread(xbe, 1, length, file) == (size_t)length);
    fclose(file);
    assert(!memcmp(xbe, "XBEH", 4));
    memcpy(memory + 0x10000, xbe, 0x1000);
    uint32_t sections = doa3_fps_u32(xbe + 0x120) - 0x10000;
    uint32_t count = doa3_fps_u32(xbe + 0x11c);
    assert(count <= 64 && sections <= (size_t)length - count * 56);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *section = xbe + sections + 56 * i;
        uint32_t address = doa3_fps_u32(section + 4);
        uint32_t offset = doa3_fps_u32(section + 12);
        uint32_t size = doa3_fps_u32(section + 16);
        assert(size <= sizeof(memory) && address <= sizeof(memory) - size);
        assert(size <= (size_t)length && offset <= (size_t)length - size);
        memcpy(memory + address, xbe + offset, size);
    }
    free(xbe);
}

int main(int argc, char **argv)
{
    unsigned cases = 0;
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        initialize();
        assert(xemu_doa3_set_hair_rate(rate));
        verify(true);
        assert(stores == 8 && invalidations == 8);
        unsigned first_maps = maps, first_stores = stores;
        assert(xemu_doa3_set_hair_rate(rate == 90 ? 120 : 90));
        assert(stores == first_stores);
        assert(xemu_doa3_set_hair_rate(0));
        verify(false);
        assert(stores == first_stores + 1);
        for (unsigned i = 0; i < ARRAY_SIZE(doa3_hair_helpers); i++)
            assert(!memcmp(memory + doa3_hair_helpers[i].address,
                           doa3_hair_helpers[i].bytes, doa3_hair_helpers[i].size));
        for (unsigned fault = 0; fault < first_maps; fault++) {
            initialize();
            failed_map = fault;
            assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
            verify(false);
            cases++;
        }
        for (unsigned kind = 1; kind <= 4; kind++) {
            initialize();
            region.kind = kind;
            assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
            cases++;
        }
        initialize(); alias = true;
        assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
        initialize(); guard = false;
        assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
        initialize(); doa3_fps_validated = false;
        assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
        initialize(); store(0x1c3390, 0x1c0804);
        assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
        assert(!xemu_doa3_set_hair_rate(rate) && stores == 0);
        initialize();
        assert(xemu_doa3_set_hair_rate(rate));
        doa3_checkpoint_identity_validated=true;
        doa3_follow_key=doa3_reticle_key=doa3_crowd_key=doa3_wind_key=7;
        doa3_wind_scene_key=doa3_snow_ambient_key=doa3_wind_wisps_key=7;
        xemu_doa3_fps_invalidate();
        assert(!doa3_checkpoint_identity_validated&&doa3_ambient_key==UINT_MAX);
        assert(doa3_follow_key==UINT_MAX&&doa3_reticle_key==UINT_MAX&&doa3_crowd_key==UINT_MAX&&doa3_wind_key==UINT_MAX);
        assert(doa3_wind_scene_key==UINT_MAX&&doa3_snow_ambient_key==UINT_MAX&&doa3_wind_wisps_key==UINT_MAX);
        assert(doa3_hair_key == UINT_MAX && !doa3_fps_validated);
        doa3_fps_validated = true;
        assert(xemu_doa3_set_hair_rate(0));
        verify(false);
        cases += 6;
    }
    printf("PASS %u actual strand wrapper faults, cached loads and code lifetime controls\n", cases);
    if (argc == 2) {
        initialize();
        load_private_xbe(argv[1]);
        assert(doa3_hair_supported(read_memory, NULL));
        unsigned mutations = 0;
        for (unsigned i = 0; i < ARRAY_SIZE(doa3_hair_helpers); i++) {
            const Doa3HairSite *site = &doa3_hair_helpers[i];
            memcpy(memory + site->address, site->bytes, site->size);
            assert(doa3_hair_supported(read_memory, NULL));
            for (unsigned j = 0; j < site->size; j++) {
                memory[site->address + j] ^= 0x80;
                assert(!doa3_hair_supported(read_memory, NULL));
                memory[site->address + j] ^= 0x80;
                mutations++;
            }
        }
        memcpy(memory + 0x42595, doa3_hair_caller[1], 6);
        assert(doa3_hair_supported(read_memory, NULL));
        for (unsigned j = 0; j < 6; j++) {
            memory[0x42595 + j] ^= 0x80;
            assert(!doa3_hair_supported(read_memory, NULL));
            memory[0x42595 + j] ^= 0x80;
            mutations++;
        }
        memcpy(memory + 0x42595, doa3_hair_caller[0], 6);
        assert(doa3_hair_supported(read_memory, NULL));
        const struct { uint32_t address; unsigned size; } contexts[] = {
            {0x42540, 85}, {0x4259b, 103}, {0x428af, 32}, {0x1b5850, 66},
        };
        for (unsigned i = 0; i < ARRAY_SIZE(contexts); i++)
            for (unsigned j = 0; j < contexts[i].size; j++) {
                memory[contexts[i].address + j] ^= 0x80;
                assert(!doa3_hair_supported(read_memory, NULL));
                memory[contexts[i].address + j] ^= 0x80;
                mutations++;
            }
        for (unsigned i = 0; i < ARRAY_SIZE(doa3_hair_helpers); i++) {
            uint32_t address = doa3_hair_helpers[i].address - 1;
            memory[address] ^= 0x80;
            assert(!doa3_hair_supported(read_memory, NULL));
            memory[address] ^= 0x80;
            mutations++;
        }
        real_guard = true;
        assert(xemu_doa3_set_hair_rate(120));
        verify(true);
        assert(xemu_doa3_set_hair_rate(0));
        verify(false);
        printf("PASS %u private installed-helper and call mutations\n", mutations);
    }
    return 0;
}
