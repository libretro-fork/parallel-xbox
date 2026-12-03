/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <math.h>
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
static bool fixture_select_supported(Doa3Read read, void *opaque)
{
    (void)read;
    (void)opaque;
    guard_calls++;
    return full_identity ? doa3_select_supported(read, opaque) : guard;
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
    assert(!"select patch must invalidate code through address-space stores");
}
static void lr_dsp_ownership_callback(void *p, MemoryRegion *r, hwaddr a,
                                      hwaddr n, bool write) {}
static MemTxResult address_space_write(int *space, hwaddr physical, int attrs,
                                       const void *data, unsigned size)
{
    bool allowed = (physical == 0x8c65e && size == 2) || (physical == 0x8c6a4 && size == 6);
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_blend_helpers); i++)
        allowed |= physical == doa3_blend_helpers[i].address && size == 15;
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
/* 0 native, 1 fractional preview, 2 scoped fractional combat. */
static void initialize(unsigned form)
{
    memset(memory, 0, sizeof(memory));
    memory[0x480b70] = 0;
    memory[0x8612ad] = 3;
    memcpy(memory + 0x8c65e, doa3_select_branch[form == 1], 2);
    memcpy(memory + 0x8c6a4, doa3_blend_caller[form != 0], 6);
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_blend_helpers); i++) {
        uint32_t address = doa3_blend_helpers[i].address;
        memory[address - 1] = 0xc3;
        if (form) memcpy(memory + address, doa3_blend_helpers[i].bytes, 15);
        else memset(memory + address, 0x90, 15);
    }
    store(0x4bc348, 0x3eaaaaab);
    guard = doa3_fps_validated = true;
    full_identity = alias = false;
    failed_map = -1;
    failed_read = maps = stores = invalidations = guard_calls = region.kind = 0;
}
static void verify(unsigned form)
{
    bool preview, hook;
    assert(doa3_select_fields(read_memory, NULL, &preview, &hook));
    assert(preview == (form == 1) && hook == (form != 0));
    assert(doa3_fps_u32(memory + 0x4bc348) == 0x3eaaaaab);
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
        unsigned va = doa3_fps_u32(s + 4), raw = doa3_fps_u32(s + 12),
                 size = doa3_fps_u32(s + 16);
        assert(va + size <= sizeof(memory) && raw + size <= (unsigned)length);
        memcpy(memory + va, xbe + raw, size);
    }
    free(xbe);
    full_identity = true;
    assert(doa3_select_supported(doa3_read_ram, NULL));
    assert(doa3_select_supported(read_memory, NULL));
    memory[0x480b70] = 0;
    memory[0x8612ad] = 3;
    assert(xemu_doa3_set_select_rate(120));
    assert(doa3_select_supported(read_memory, NULL));
    const uint32_t start[] = {0x8c650, 0x8c690, 0x879b0, 0xc6b10, 0xcefdf,
                              0x1ed480, 0x1ed8b0};
    const unsigned size[] = {64, 64, 48, 120, 30, 4, 4};
    unsigned mutations = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(start); i++) {
        for (unsigned b = 0; b < size[i]; b++) {
            memory[start[i] + b] ^= 1;
            assert(!doa3_select_supported(read_memory, NULL));
            memory[start[i] + b] ^= 1;
            mutations++;
        }
    }
    for (unsigned i = 0; i < ARRAY_SIZE(doa3_blend_helpers); i++) {
        for (unsigned j = 0; j < 16; j++) {
            uint32_t a = doa3_blend_helpers[i].address - 1 + j;
            memory[a] ^= 1;
            assert(!doa3_select_supported(read_memory, NULL));
            memory[a] ^= 1;
            mutations++;
        }
    }
    assert(xemu_doa3_set_select_rate(0));
    assert(doa3_select_supported(doa3_read_ram, NULL));
    /* Retained return paths require a complete immutable helper set even OFF. */
    memset(memory + doa3_blend_helpers[0].address, 0x90, 15);
    assert(!doa3_select_supported(doa3_read_ram, NULL));
    memcpy(memory + doa3_blend_helpers[0].address, doa3_blend_helpers[0].bytes, 15);
    assert(doa3_select_supported(doa3_read_ram, NULL));
    printf("Select private USA guards and %u independent mutations PASS\n", mutations);
}
int main(int argc, char **argv)
{
    const unsigned fps[] = {0, 60, 90, 120};
    for (unsigned old = 0; old < 3; old++)
        for (unsigned state = 0; state < 5; state++)
            for (unsigned menu = 0; menu <= 10; menu++)
                for (unsigned rate = 0; rate < ARRAY_SIZE(fps); rate++) {
                    initialize(old);
                    memory[0x480b70] = state;
                    memory[0x8612ad] = menu;
                    unsigned wanted = fps[rate] >= 90 ? state == 1 ? 2 : state == 0 && menu == 3 : 0;
                    assert(xemu_doa3_set_select_rate(fps[rate]));
                    verify(wanted);
                    unsigned expected = (old == 1) != (wanted == 1);
                    expected += (old != 0) != (wanted != 0);
                    if (!old && wanted) expected += ARRAY_SIZE(doa3_blend_helpers);
                    assert(stores == expected);
                    unsigned before = stores;
                    assert(xemu_doa3_set_select_rate(fps[rate]) && stores == before);
                    assert(xemu_doa3_set_select_rate(0));
                    verify(0);
                }
    for (unsigned old = 0; old < 3; old++) {
        initialize(old);
        assert(xemu_doa3_set_select_rate(old ? 0 : 120));
        unsigned total_maps = maps;
        for (unsigned fault = 0; fault < total_maps; fault++) {
            initialize(old); failed_map = fault;
            assert(!xemu_doa3_set_select_rate(old ? 0 : 120) && !stores); verify(old);
        }
        for (unsigned kind = 1; kind < 5; kind++) {
            initialize(old); region.kind = kind;
            assert(!xemu_doa3_set_select_rate(old ? 0 : 120) && !stores);
        }
        if (old < 2) {
            initialize(old); alias = true;
            assert(!xemu_doa3_set_select_rate(old ? 0 : 120) && !stores);
        }
        initialize(old); guard = false;
        assert(!xemu_doa3_set_select_rate(old ? 0 : 120) && !stores && guard_calls == 1);
    }
    const uint32_t failures[] = {0x8c65e, 0x8c6a4, 0x480b70, 0x8612ad};
    for (unsigned i = 0; i < ARRAY_SIZE(failures); i++) {
        initialize(0); failed_read = failures[i];
        assert(!xemu_doa3_set_select_rate(120) && !stores);
    }
    initialize(0);
    memcpy(memory + 0x8c65e, doa3_select_branch[1], 2);
    assert(!xemu_doa3_set_select_rate(120) && !stores);
    initialize(1); memory[0x8c65e] = memory[0x8c65f] = 0x90;
    assert(!xemu_doa3_set_select_rate(120) && !stores);
    initialize(0); doa3_fps_validated = false;
    assert(!xemu_doa3_set_select_rate(120) && !stores && !maps);
    assert(xemu_doa3_set_select_rate(0));
    initialize(0); assert(!xemu_doa3_set_select_rate(50) && !stores);
    memory[0x480b70] = 5; assert(!xemu_doa3_set_select_rate(120) && !stores);
    memory[0x480b70] = 0; memory[0x8612ad] = 11;
    assert(!xemu_doa3_set_select_rate(120) && !stores);
    memory[0x8612ad] = 255; assert(xemu_doa3_set_select_rate(120) && !stores);
    if (argc == 2) private_xbe(argv[1]);
    puts("Joint blend wrapper:660 scene/rate/forms, mapping faults, immutable helpers, OFF and fresh-load ownership PASS");
}
