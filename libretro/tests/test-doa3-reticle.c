/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-reticle.h"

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
static void apply(const Doa3ReticlePlan *plan)
{
    assert(plan->count <= DOA3_RETICLE_WRITES);
    for (unsigned i = 0; i < plan->count; i++)
        put(plan->writes[i].address, plan->writes[i].value,
            plan->writes[i].size);
}
static void init(unsigned rate)
{
    for (unsigned i = 0;
         i < sizeof(doa3_reticle_sites) / sizeof(doa3_reticle_sites[0]); i++)
        put(doa3_reticle_sites[i].address, doa3_reticle_word(i, rate), 4);
    for (unsigned h = 0; h < 2; h++) {
        memset(ram + doa3_reticle_helpers[h].address, 0x90,
               doa3_reticle_helpers[h].size);
        if (rate != 60)
            memcpy(ram + doa3_reticle_helpers[h].address,
                   doa3_reticle_helpers[h].bytes, doa3_reticle_helpers[h].size);
        ram[doa3_reticle_helpers[h].address - 1] = 0xc3;
    }
    ram[0x48e611] = 0;
    ram[0x484d74] = 0x37;
    for (unsigned i = 0; i < 6; i++)
        put(0x37e1d6 + 16 * i, i * (rate == 60 ? 7 : 42), 2);
}
static void transition(unsigned target, unsigned expected)
{
    Doa3ReticlePlan plan;
    assert(doa3_reticle_plan(read_ram, NULL, target, &plan));
    apply(&plan);
    unsigned actual;
    assert(doa3_reticle_rate(read_ram, NULL, &actual) && actual == expected);
    checks++;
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
    assert(doa3_reticle_supported(read_ram, NULL));
    for (unsigned mode = 0; mode < 3; mode++) {
        init(60 + mode * 30);
        assert(doa3_reticle_supported(read_ram, NULL));
        const uint32_t spans[][2] = { { 0xf59a0, 202 },
                                      { 0xf6450, 56 },
                                      { 0xf6510, 355 } };
        for (unsigned s = 0; s < 3; s++)
            for (unsigned b = 0; b < spans[s][1]; b++) {
                uint32_t address = spans[s][0] + b;
                ram[address] ^= 0x80;
                assert(!doa3_reticle_supported(read_ram, NULL));
                ram[address] ^= 0x80;
                checks++;
            }
    }
}
/* Execute the quotient/status ordering on the host's x86 integer/x87 unit.
 * FNSTSW AX destroys the low quotient word, so the asset selector must have
 * moved to EDX before the status read. This catches the earlier ordering bug.
 */
static void quotient_status(void)
{
#if defined(__i386__) || defined(__x86_64__)
    for (unsigned phase = 0; phase < 252; phase++) {
        unsigned quotient, status;
        __asm__ volatile(
            "xorl %%edx, %%edx; divl %%ecx; movl %%eax, %%edx; fnstsw %%ax"
            : "=d"(quotient), "=a"(status)
            : "a"(phase), "c"(6u)
            : "cc");
        (void)status;
        assert(quotient == phase / 6);
        checks++;
    }
#endif
}
int main(int argc, char **argv)
{
    quotient_status();
    Doa3ReticlePlan plan;
    for (unsigned from = 60; from <= 120; from += 30)
        for (unsigned target = 0; target <= 120; target += 30) {
            if (target == 30)
                continue;
            init(from);
            unsigned to = target < 90 ? 60 : target;
            transition(target, to);
            for (unsigned i = 0; i < 6; i++) {
                unsigned expected = i * (from == 60 ? 7 : 42);
                if (from == 60 && to != 60)
                    expected *= 6;
                if (from != 60 && to == 60)
                    expected /= 6;
                assert(get(0x37e1d6 + 16 * i, 2) == expected);
                checks++;
            }
            assert(doa3_reticle_plan(read_ram, NULL, target, &plan) &&
                   !plan.count);
        }
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        unsigned step = rate == 90 ? 4 : 3;
        for (unsigned phase = 0; phase < 252; phase++)
            for (unsigned reverse = 0; reverse < 2; reverse++) {
                unsigned value = phase;
                for (unsigned n = 1; n <= 2 * rate; n++) {
                    unsigned add = reverse ? 252 - step : step;
                    /* The actual high-rate ADD AL cannot overflow. */
                    if (!reverse)
                        assert(value + add <= 255);
                    value = (value + add) % 252;
                    int ideal =
                        (int)phase + (reverse ? -1 : 1) * (int)(n * step);
                    ideal = (ideal % 252 + 252) % 252;
                    assert(value / 6 == (unsigned)ideal / 6);
                    checks++;
                }
            }
        init(rate);
        ram[0x484d74] = 0x40;
        transition(rate, 60); /* Stage exit restores code and saved phase. */
    }
    init(60);
    ram[0x484d74] = 0x40;
    assert(doa3_reticle_plan(read_ram, NULL, 120, &plan) && !plan.count);
    for (unsigned mode = 0; mode < 3; mode++) {
        unsigned rate = 60 + mode * 30;
        for (unsigned i = 0;
             i < sizeof(doa3_reticle_sites) / sizeof(doa3_reticle_sites[0]);
             i++) {
            init(rate);
            ram[doa3_reticle_sites[i].address] ^= 0x80;
            assert(!doa3_reticle_plan(read_ram, NULL, 120, &plan) &&
                   !plan.count);
            checks++;
        }
        init(rate);
        put(0x37e1d6, rate == 60 ? 42 : 252, 2);
        assert(
            !doa3_reticle_plan(read_ram, NULL, rate == 60 ? 120 : 0, &plan) &&
            !plan.count);
        checks++;
    }
    for (unsigned rate = 60; rate <= 120; rate += 30)
        for (unsigned h = 0; h < 2; h++)
            for (unsigned b = 0; b < doa3_reticle_helpers[h].size; b++) {
                init(rate);
                ram[doa3_reticle_helpers[h].address + b] ^= 0x80;
                assert(!doa3_reticle_plan(read_ram, NULL, 120, &plan) &&
                       !plan.count);
                checks++;
            }
    if (argc > 1)
        original_xbe(argv[1]);
    printf("DOA3 reticle: %u checks, native/high/replay/restore/malformed "
           "controls passed\n",
           checks);
    return 0;
}
