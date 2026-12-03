/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-particles.h"
static uint8_t ram[0xd00000];
static uint32_t fail_address = UINT32_MAX;
static unsigned checks;
static bool read_ram(void *o, uint32_t a, void *d, unsigned n)
{
    (void)o;
    if (n > sizeof(ram) || a > sizeof(ram) - n ||
        ((uint64_t)a + n > fail_address && a <= fail_address))
        return false;
    memcpy(d, ram + a, n);
    return true;
}
static void put(uint32_t a, uint32_t v, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        ram[a + i] = v >> (8 * i);
}
static uint32_t get(uint32_t a)
{
    return doa3_fps_u32(ram + a);
}
static void setup(unsigned rate)
{
    put(0x2fd55c, rate, 1);
    put(0x2fd558,
        rate == 90  ? 0x3f2aaaab :
        rate == 120 ? 0x3f000000 :
                      0x3f800000,
        4);
    put(0x480b70, 1, 1);
    put(0x48e611, 0, 1);
    put(0x484d74, 0x37, 1);
    put(0x8688f8, 0, 1);
    put(0x1c3390, 0x1c0800, 4);
    put(0x868804, 0xf60f0, 4);
    put(0x868850, 0xdbf60, 4);
    put(0x865040, 0xf6100, 4);
    put(0x86503c, 256, 4);
    put(0x868800, 217, 4);
    for (unsigned i = 0; i < 5; i++) {
        put(doa3_particle_callers[i].address, doa3_particle_callers[i].original,
            4);
        ram[doa3_particle_callers[i].address - 1] = 0xe8;
    }
    for (unsigned i = 0;
         i < sizeof(doa3_particle_helpers) / sizeof(doa3_particle_helpers[0]);
         i++) {
        memset(ram + doa3_particle_helpers[i].address, 0x90,
               doa3_particle_helpers[i].size);
        ram[doa3_particle_helpers[i].address - 1] = 0xc3;
    }
    fail_address = UINT32_MAX;
}
static void apply(const Doa3ParticlePlan *p)
{
    for (unsigned i = 0; i < p->count; i++) {
        assert(p->writes[i].code);
        memcpy(ram + p->writes[i].address, p->writes[i].bytes,
               p->writes[i].size);
    }
}
static void original(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    uint8_t *x = malloc(n);
    assert(x && fread(x, 1, n, f) == (size_t)n);
    fclose(f);
#define U(a) doa3_fps_u32(x + (a))
    uint32_t base = U(0x104), table = U(0x120) - base;
    for (unsigned i = 0; i < U(0x11c); i++) {
        uint32_t h = table + i * 56, va = U(h + 4), raw = U(h + 12),
                 size = U(h + 16);
        assert(va + size <= sizeof(ram) && raw + size <= (unsigned)n);
        memcpy(ram + va, x + raw, size);
    }
#undef U
    free(x);
    assert(doa3_particle_supported(read_ram, NULL));
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        setup(rate);
        assert(doa3_particle_supported(read_ram, NULL));
        Doa3ParticlePlan p;
        assert(doa3_particle_plan(read_ram, NULL, rate, &p));
        apply(&p);
        assert(doa3_particle_supported(read_ram, NULL));
        for (unsigned i = 0; i < sizeof(doa3_particle_helpers) /
                                     sizeof(doa3_particle_helpers[0]);
             i++) {
            uint32_t a = doa3_particle_helpers[i].address;
            for (unsigned b = 0; b < doa3_particle_helpers[i].size; b++) {
                ram[a + b] ^= 0x80;
                assert(!doa3_particle_supported(read_ram, NULL));
                ram[a + b] ^= 0x80;
                checks++;
            }
            for (unsigned b = 1; b <= 16; b++) {
                ram[a - b] ^= 1;
                assert(!doa3_particle_supported(read_ram, NULL));
                ram[a - b] ^= 1;
                checks++;
            }
        }
        assert(doa3_particle_plan(read_ram, NULL, 0, &p));
        apply(&p);
        assert(doa3_particle_supported(read_ram, NULL));
    }
}
int main(int argc, char **argv)
{
    Doa3ParticlePlan p;
    bool hook;
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        setup(rate);
        uint8_t original_calls[5][4];
        for (unsigned i = 0; i < 5; i++)
            memcpy(original_calls[i], ram + doa3_particle_callers[i].address,
                   4);
        assert(doa3_particle_plan(read_ram, NULL, rate, &p) &&
               p.count == DOA3_PARTICLE_WRITES);
        unsigned total_bytes=0;
        for(unsigned i=0;i<p.count;i++)total_bytes+=p.writes[i].size;
        assert(total_bytes==DOA3_PARTICLE_BYTES);
        for (unsigned i = 0; i < 5; i++)
            assert(!memcmp(original_calls[i],
                           ram + doa3_particle_callers[i].address, 4));
        apply(&p);
        assert(doa3_particle_fields(read_ram, NULL, &hook) && hook);
        assert(doa3_particle_plan(read_ram, NULL, rate, &p) && p.count == 0);
        for (unsigned i = 0; i < 5; i++) {
            ram[doa3_particle_callers[i].address] ^= 1;
            assert(!doa3_particle_fields(read_ram, NULL, &hook));
            ram[doa3_particle_callers[i].address] ^= 1;
            checks++;
        }
        assert(doa3_particle_plan(read_ram, NULL, 0, &p) && p.count == 5);
        apply(&p);
        assert(doa3_particle_fields(read_ram, NULL, &hook) && !hook);
        for (unsigned i = 0; i < sizeof(doa3_particle_helpers) /
                                     sizeof(doa3_particle_helpers[0]);
             i++)
            assert(!memcmp(ram + doa3_particle_helpers[i].address,
                           doa3_particle_helpers[i].bytes,
                           doa3_particle_helpers[i].size));
        const uint32_t bad_owner[] = { 0x1c3390, 0x868804, 0x868850,
                                       0x865040, 0x86503c, 0x868800 };
        for (unsigned i = 0; i < sizeof(bad_owner) / sizeof(bad_owner[0]);
             i++) {
            setup(rate);
            uint32_t old = get(bad_owner[i]);
            put(bad_owner[i], 0x12345678, 4);
            assert(!doa3_particle_plan(read_ram, NULL, rate, &p));
            put(bad_owner[i], old, 4);
            checks++;
        }
        const uint32_t reads[] = { 0x480b70, 0x48e611, 0x484d74, 0x8688f8,
                                   0x2fd558, 0x1c3390, 0x868804, 0x868850,
                                   0x865040, 0x86503c, 0x868800 };
        for (unsigned i = 0; i < sizeof(reads) / sizeof(reads[0]); i++) {
            setup(rate);
            fail_address = reads[i];
            assert(!doa3_particle_plan(read_ram, NULL, rate, &p));
            checks++;
        }
        setup(rate);
        put(0x868800, UINT32_MAX, 4);
        assert(doa3_particle_plan(read_ram, NULL, rate, &p));
        const uint32_t scope_address[] = { 0x480b70, 0x484d74, 0x8688f8,
                                           0x2fd558 };
        const uint32_t scope_value[] = { 0, 0x40, 1, 0x3e99999a };
        for (unsigned i = 0; i < 4; i++) {
            setup(rate);
            put(scope_address[i], scope_value[i], i == 3 ? 4 : 1);
            assert(doa3_particle_plan(read_ram, NULL, rate, &p) && !p.count);
            checks++;
        }
    }
    if (argc > 1)
        original(argv[1]);
    printf("DOA3 particle owner: %u malformed/scope/native/high/retained "
           "controls passed\n",
           checks);
    return 0;
}
