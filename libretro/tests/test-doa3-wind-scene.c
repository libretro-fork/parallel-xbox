/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-wind-scene.h"

static uint8_t ram[0xa00000];
static unsigned checks;
static bool read_ram(void *opaque, uint32_t address, void *data, unsigned size)
{
    (void)opaque;
    if (address > sizeof(ram) - size)
        return false;
    memcpy(data, ram + address, size);
    return true;
}
static void put(uint32_t address, uint32_t value, unsigned size)
{
    for (unsigned i = 0; i < size; i++)
        ram[address + i] = value >> (8 * i);
}
static uint32_t get(uint32_t address, unsigned size)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < size; i++)
        value |= (uint32_t)ram[address + i] << (8 * i);
    return value;
}

static void init(void)
{
    ram[0x48e611] = 0;
    ram[0x484d74] = 0x3d;
    put(0x2fd558, 0x3f000000, 4);
    put(0x8760a4, 0, 4);
    memcpy(ram + 0x100467, doa3_wind_scene_source[0], 17);
    for (unsigned i = 0; i < 5; i++)
        memset(ram + doa3_wind_scene_helpers[i].address, 0x90,
               doa3_wind_scene_helpers[i].size);
}
static void apply(const Doa3WindScenePlan *plan)
{
    assert(plan->count <= 6);
    for (unsigned i = 0; i < plan->count; i++)
        memcpy(ram + plan->writes[i].address, plan->writes[i].bytes,
               plan->writes[i].size);
}
static void original_xbe(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file);
    uint8_t header[0x400];
    assert(fread(header, 1, sizeof(header), file) == sizeof(header));
    assert(doa3_fps_u32(header) == 0x48454258);
    uint32_t base = doa3_fps_u32(header + 0x104);
    uint32_t count = doa3_fps_u32(header + 0x11c);
    uint32_t table = doa3_fps_u32(header + 0x120) - base;
    for (unsigned i = 0; i < count; i++) {
        uint8_t section[56];
        assert(!fseek(file, table + i * 56, SEEK_SET));
        assert(fread(section, 1, 56, file) == 56);
        uint32_t address = doa3_fps_u32(section + 4);
        uint32_t raw = doa3_fps_u32(section + 12);
        uint32_t size = doa3_fps_u32(section + 16);
        if (address >= sizeof(ram) || size > sizeof(ram) - address)
            continue;
        assert(!fseek(file, raw, SEEK_SET));
        assert(fread(ram + address, 1, size, file) == size);
    }
    fclose(file);
    assert(doa3_wind_scene_supported(read_ram, NULL));
    const uint32_t spans[][2] = { { 0x1003fc, 125 }, { 0xf5ba0, 1 },
                                  { 0xf5bf2, 1 },    { 0xf5e81, 1 },
                                  { 0xf4990, 1 },    { 0xf94e0, 1 },
                                  { 0xfe000, 62 },   { 0xfe38d, 64 } };
    for (unsigned mode = 0; mode < 2; mode++) {
        init();
        if (mode) {
            Doa3WindScenePlan plan;
            assert(doa3_wind_scene_plan(read_ram, NULL, 120, &plan));
            apply(&plan);
        }
        assert(doa3_wind_scene_supported(read_ram, NULL));
        for (unsigned i = 0; i < 8; i++)
            for (unsigned b = 0; b < spans[i][1]; b++) {
                uint32_t a = spans[i][0] + b;
                ram[a] ^= 0x80;
                assert(!doa3_wind_scene_supported(read_ram, NULL));
                ram[a] ^= 0x80;
                checks++;
            }
    }
}

int main(int argc, char **argv)
{
    Doa3WindScenePlan plan;
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        init();
        put(0x2fd558, rate == 90 ? 0x3f2aaaab : 0x3f000000, 4);
        assert(doa3_wind_scene_plan(read_ram, NULL, rate, &plan) &&
               plan.count == 6);
        apply(&plan);
        bool enabled;
        assert(doa3_wind_scene_mode(read_ram, NULL, &enabled) && enabled);
        assert(doa3_wind_scene_plan(read_ram, NULL, rate, &plan) &&
               !plan.count);
        assert(doa3_wind_scene_plan(read_ram, NULL, 0, &plan) &&
               plan.count == 1);
        apply(&plan);
        assert(doa3_wind_scene_mode(read_ram, NULL, &enabled) && !enabled);
        checks++;
    }
    const uint32_t invalid[] = { 0x80000000, 0xbf800000, 0x7f800000, 0x7fc00000,
                                 0x3fa66666 };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        init();
        assert(doa3_wind_scene_plan(read_ram, NULL, 120, &plan));
        apply(&plan);
        put(0x8760a4, invalid[i], 4);
        assert(doa3_wind_scene_plan(read_ram, NULL, 120, &plan) &&
               plan.count == 1);
        apply(&plan);
        bool enabled;
        assert(doa3_wind_scene_mode(read_ram, NULL, &enabled) && !enabled);
        checks++;
    }
    init();
    put(0x8760a4, 0x3f99999a, 4);
    assert(doa3_wind_scene_plan(read_ram, NULL, 120, &plan) && plan.count == 6);
    apply(&plan);
    put(0x2fd558, 0x3e99999a, 4);
    assert(doa3_wind_scene_plan(read_ram, NULL, 120, &plan) && plan.count == 1);
    apply(&plan);
    init();
    ram[0x484d74] = 0x40;
    assert(doa3_wind_scene_plan(read_ram, NULL, 120, &plan) && !plan.count);
    init();
    ram[0x100467] ^= 0x80;
    assert(!doa3_wind_scene_plan(read_ram, NULL, 120, &plan) && !plan.count);
    for (unsigned i = 0; i < 5; i++)
        for (unsigned b = 0; b < doa3_wind_scene_helpers[i].size; b++) {
            init();
            ram[doa3_wind_scene_helpers[i].address + b] ^= 0x80;
            assert(!doa3_wind_scene_plan(read_ram, NULL, 120, &plan) &&
                   !plan.count);
            checks++;
        }
    if (argc > 1)
        original_xbe(argv[1]);
    printf("DOA3 storm scene clock: %u code, phase, restoration and malformed "
           "controls passed\n",
           checks);
    return 0;
}
