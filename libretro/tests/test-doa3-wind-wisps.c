/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-wind-wisps.h"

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
    ram[0x484d74] = 0x3a;
    ram[0x4b838a] = 1;
    ram[0x48a4e5] = 0x32;
    put(0x2fd558, 0x3f000000, 4);
    put(0x1c3390, 0x1c0800, 4);
    for (unsigned i = 0; i < 3; i++)
        memset(ram + doa3_wind_wisps_helpers[i].address, 0x90,
               doa3_wind_wisps_helpers[i].size);
    memcpy(ram + 0x152e2f, doa3_wind_wisps_source[0], 10);
}
static void apply(const Doa3WindWispsPlan *plan)
{
    assert(plan->count <= 4);
    for (unsigned i = 0; i < plan->count; i++)
        memcpy(ram + plan->writes[i].address, plan->writes[i].bytes,
               plan->writes[i].size);
}
static bool clock_tick(uint32_t present, unsigned rate, bool auxiliary)
{
    unsigned remainder;
#if defined(__i386__) || defined(__x86_64__)
    unsigned quotient;
    __asm__ volatile("xorl %%edx,%%edx; divl %%ecx"
                     : "=a"(quotient), "=d"(remainder)
                     : "a"(present), "c"(rate == 90 ? 3u : 2u)
                     : "cc");
    (void)quotient;
#else
    remainder = present % (rate == 90 ? 3u : 2u);
#endif
    return auxiliary || (rate == 90 ? remainder != 0 : remainder == 0);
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
    assert(doa3_wind_wisps_supported(read_ram, NULL));
    for (unsigned mode = 0; mode < 3; mode++) {
        init();
        Doa3WindWispsPlan plan;
        put(0x2fd558, mode == 1 ? 0x3f2aaaab : 0x3f000000, 4);
        assert(doa3_wind_wisps_plan(read_ram, NULL, mode ? 60 + mode * 30 : 0,
                                    &plan));
        apply(&plan);
        assert(doa3_wind_wisps_supported(read_ram, NULL));
        const uint32_t spans[][2] = { { 0x152e0a, 110 },  { 0x15040b, 103 },
                                      { 0x150683, 1169 }, { 0x1b5850, 66 },
                                      { 0xf0a60, 1 },     { 0xf0c80, 1 },
                                      { 0xf0e80, 1 } };
        for (unsigned s = 0; s < 7; s++)
            for (unsigned b = 0; b < spans[s][1]; b++) {
                uint32_t address = spans[s][0] + b;
                ram[address] ^= 0x80;
                assert(!doa3_wind_wisps_supported(read_ram, NULL));
                ram[address] ^= 0x80;
                checks++;
            }
    }
}

int main(int argc, char **argv)
{
    Doa3WindWispsPlan plan;
    for (unsigned from = 0; from < 3; from++)
        for (unsigned to = 0; to < 3; to++) {
            init();
            put(0x2fd558, from == 1 ? 0x3f2aaaab : 0x3f000000, 4);
            assert(doa3_wind_wisps_plan(read_ram, NULL,
                                        from ? 60 + 30 * from : 0, &plan));
            apply(&plan);
            put(0x2fd558, to == 1 ? 0x3f2aaaab : 0x3f000000, 4);
            assert(doa3_wind_wisps_plan(read_ram, NULL, to ? 60 + 30 * to : 0,
                                        &plan));
            apply(&plan);
            unsigned observed;
            assert(doa3_wind_wisps_mode(read_ram, NULL, &observed) &&
                   observed == to);
            checks++;
        }
    for (unsigned rate = 90; rate <= 120; rate += 30)
        for (unsigned start = 0; start < 256; start++) {
            unsigned updates = 0;
            for (unsigned i = 0; i < rate * 10; i++) {
                updates += clock_tick(start + i, rate, false);
                assert(clock_tick(start + i, rate, true));
            }
            assert(updates == 600);
            checks++;
        }
    init();
    assert(doa3_wind_wisps_plan(read_ram, NULL, 120, &plan));
    apply(&plan);
    ram[0x484d74] = 0x40;
    assert(doa3_wind_wisps_plan(read_ram, NULL, 120, &plan));
    apply(&plan);
    unsigned mode;
    assert(doa3_wind_wisps_mode(read_ram, NULL, &mode) && !mode);
    assert(!memcmp(ram + doa3_wind_wisps_helpers[0].address,
                   doa3_wind_wisps_helpers[0].body[1],
                   doa3_wind_wisps_helpers[0].size));
    init();
    assert(doa3_wind_wisps_plan(read_ram, NULL, 120, &plan));
    apply(&plan);
    put(0x1c3390, 0, 4);
    assert(doa3_wind_wisps_plan(read_ram, NULL, 120, &plan));
    apply(&plan);
    assert(doa3_wind_wisps_mode(read_ram, NULL, &mode) && !mode);
    init();
    ram[0x48e611] = 2;
    assert(!doa3_wind_wisps_plan(read_ram, NULL, 120, &plan) && !plan.count);
    for (unsigned control = 0; control < 3; control++) {
        init();
        assert(doa3_wind_wisps_plan(read_ram, NULL, 120, &plan));
        apply(&plan);
        if (control == 0)
            ram[0x4b838a] = 0;
        if (control == 1)
            ram[0x48a4e5] = 0x20;
        if (control == 2)
            put(0x2fd558, 0x3e99999a, 4);
        assert(doa3_wind_wisps_plan(read_ram, NULL, 120, &plan));
        apply(&plan);
        assert(doa3_wind_wisps_mode(read_ram, NULL, &mode) && !mode);
        checks++;
    }
    if (argc > 1)
        original_xbe(argv[1]);
    printf("DOA3 Forest wind wisps: %u checks, sample cadence, present clock "
           "and restore controls passed\n",
           checks);
    return 0;
}
