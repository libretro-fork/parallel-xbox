/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-crowd.h"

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

static void init(unsigned rate)
{
    ram[0x48e611] = 0;
    ram[0x484d74] = 0x41;
    put(0x2fd558, 0x3f800000, 4);
    for (unsigned i = 0; i < 6; i++)
        put(doa3_crowd_sites[i].address, doa3_crowd_word(i, rate), doa3_crowd_sites[i].size);
}
static void apply(const Doa3CrowdPlan *plan)
{
    for (unsigned i = 0; i < plan->count; i++)
        put(plan->writes[i].address, plan->writes[i].value, plan->writes[i].size);
}
/* Interpret the actual changed branch predicates and immediate divisors.
 * The remaining instructions divide the first remainder by three. */
static bool update(uint32_t counter, unsigned rate, bool assets)
{
    unsigned modulo = get(assets ? 0x1238ac : 0x1283c6, 4);
    unsigned remainder = (counter % modulo) % 3;
    unsigned branch = get(assets ? 0x1238be : 0x1283d8, 2) & 255;
    assert(branch == 0x74 || branch == 0x75);
    (void)rate;
    return branch == 0x74 ? remainder != 0 : remainder == 0;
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
    assert(doa3_crowd_supported(read_ram, NULL));
    for (unsigned mode = 0; mode < 3; mode++) {
        init(60 + mode * 30);
        assert(doa3_crowd_supported(read_ram, NULL));
        const uint32_t spans[][2] = {{0x123888, 88}, {0x12839c, 68}};
        for (unsigned s = 0; s < 2; s++)
            for (unsigned b = 0; b < spans[s][1]; b++) {
                uint32_t address = spans[s][0] + b;
                ram[address] ^= 0x80;
                assert(!doa3_crowd_supported(read_ram, NULL));
                ram[address] ^= 0x80;
                checks++;
            }
    }
}

int main(int argc, char **argv)
{
    Doa3CrowdPlan plan;
    for (unsigned from = 60; from <= 120; from += 30)
        for (unsigned to = 60; to <= 120; to += 30) {
            init(from);
            assert(doa3_crowd_plan(read_ram, NULL, to, &plan));
            apply(&plan);
            unsigned observed;
            assert(doa3_crowd_rate(read_ram, NULL, &observed) && observed == to);
            assert(doa3_crowd_plan(read_ram, NULL, to, &plan) && !plan.count);
            checks++;
        }
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        init(rate);
        for (unsigned offset = 0; offset < 30; offset++) {
            unsigned assets = 0, clocks = 0;
            for (unsigned n = 0; n < rate * 10; n++) {
                assets += update(offset + n, rate, true);
                clocks += update(offset + n + 1, rate, false);
            }
            assert(assets == 600 && clocks == 600);
            checks++;
        }
        ram[0x484d74] = 0x40;
        assert(doa3_crowd_plan(read_ram, NULL, rate, &plan));
        apply(&plan);
        unsigned observed;
        assert(doa3_crowd_rate(read_ram, NULL, &observed) && observed == 60);
    }
    for (unsigned mode = 0; mode < 3; mode++)
        for (unsigned i = 0; i < 6; i++) {
            init(60 + mode * 30);
            ram[doa3_crowd_sites[i].address] ^= 0x80;
            assert(!doa3_crowd_plan(read_ram, NULL, 0, &plan) && !plan.count);
            checks++;
        }
    init(120);
    put(0x2fd558, 0x3e99999a, 4);
    assert(doa3_crowd_plan(read_ram, NULL, 120, &plan));
    apply(&plan);
    unsigned slow_rate;
    assert(doa3_crowd_rate(read_ram, NULL, &slow_rate) && slow_rate == 60);
    init(60);
    ram[0x48e611] = 2;
    assert(!doa3_crowd_plan(read_ram, NULL, 120, &plan) && !plan.count);
    if (argc > 1)
        original_xbe(argv[1]);
    printf("DOA3 crowd: %u checks, authored cadence, restore and guard controls passed\n", checks);
    return 0;
}
