#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-snowfall.h"
#include "../../patches/doa3/xemu-doa3-hair.h"
#include "../../patches/doa3/xemu-doa3-checkpoint.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned char *ram;
static unsigned checks;
static bool read_ram(void *o, uint32_t a, void *d, unsigned n)
{
    (void)o;
    if (!ram || (uint64_t)a + n > 0x1000000)
        return false;
    memcpy(d, ram + a, n);
    return true;
}
static uint32_t u32(const unsigned char *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static void apply(const Doa3SnowterrainPlan *p)
{
    for (unsigned i = 0; i < p->count; i++)
        memcpy(ram + p->writes[i].address, p->writes[i].bytes,
               p->writes[i].size);
}
int main(int argc, char **argv)
{
    if (argc == 1) {
        Doa3SnowterrainPlan p;
        assert(!doa3_snowterrain_supported(read_ram, 0));
        assert(!doa3_snowterrain_plan(read_ram, 0, 120, &p));
        puts("Snowterrain unmapped source correctly refused; optional XBE "
             "enables full "
             "owner controls");
        return 0;
    }
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    unsigned char *x = malloc(n);
    assert(fread(x, n, 1, f) == 1);
    fclose(f);
    ram = calloc(1, 0x1000000);
    assert(ram);
    uint32_t base = u32(x + 0x104), tab = u32(x + 0x120) - base;
    for (unsigned i = 0; i < u32(x + 0x11c); i++) {
        unsigned char *h = x + tab + i * 56;
        uint32_t va = u32(h + 4), raw = u32(h + 12), size = u32(h + 16);
        assert(va + size <= 0x1000000);
        memcpy(ram + va, x + raw, size);
    }
    free(x);
    assert(doa3_snowterrain_supported(read_ram, 0));
    assert(doa3_checkpoint_immutable(read_ram, 0));
    ram[0x48e611] = 1;
    ram[0x484d75] = 0x44;
    {
        uint32_t device = 0x1c0800;
        memcpy(ram + 0x1c3390, &device, 4);
    }
    Doa3SnowterrainPlan p;
    for (unsigned round = 0; round < 3; round++) {
        unsigned rate = round == 0 ? 90 : round == 1 ? 120 : 0;
        assert(doa3_snowterrain_plan(read_ram, 0, rate, &p));
        assert(p.count == (rate ? DOA3_SNOWTERRAIN_WRITES : 2));
        unsigned total = 0;
        for (unsigned j = 0; j < p.count; j++)
            total += p.writes[j].size;
        assert(total <= (unsigned)DOA3_SNOWTERRAIN_BYTES);
        if (rate)
            assert(total == DOA3_SNOWTERRAIN_BYTES);
        apply(&p);
        assert(doa3_snowfall_supported(read_ram, 0));
        assert(doa3_snowterrain_supported(read_ram, 0));
        assert(doa3_checkpoint_immutable(read_ram, 0));
    }
    for (unsigned i = 0; i < sizeof(doa3_snowterrain_helpers) /
                                 sizeof(doa3_snowterrain_helpers[0]);
         i++) {
        uint32_t a = doa3_snowterrain_helpers[i].address;
        unsigned size = doa3_snowterrain_helpers[i].size;
        for (unsigned j = 0; j < size + 16; j++) {
            unsigned char old = ram[a - 16 + j];
            ram[a - 16 + j] ^= 0x80;
            assert(!doa3_snowterrain_supported(read_ram, 0));
            assert(!doa3_snowterrain_plan(read_ram, 0, 120, &p));
            ram[a - 16 + j] = old;
            checks++;
        }
    }
    for (unsigned i = 0;
         i < sizeof(doa3_snowterrain_sites) / sizeof(doa3_snowterrain_sites[0]);
         i++)
        for (unsigned j = 0; j < doa3_snowterrain_sites[i].size; j++) {
            uint32_t a = doa3_snowterrain_sites[i].address + j;
            unsigned char old = ram[a];
            ram[a] ^= 0x80;
            assert(!doa3_snowterrain_supported(read_ram, 0));
            ram[a] = old;
            checks++;
        }
    for (unsigned i = 0; i < sizeof(doa3_snowterrain_source) /
                                 sizeof(doa3_snowterrain_source[0]);
         i++)
        for (unsigned j = 0; j < doa3_snowterrain_source[i].size; j++) {
            uint32_t a = doa3_snowterrain_source[i].address + j;
            unsigned char old = ram[a];
            ram[a] ^= 0x80;
            assert(!doa3_snowterrain_supported(read_ram, 0));
            ram[a] = old;
            checks++;
        }
    ram[0x48e611] = 2;
    assert(!doa3_snowterrain_plan(read_ram, 0, 120, &p));
    assert(doa3_snowterrain_plan(read_ram, 0, 0, &p) && p.count == 2);
    ram[0x48e611] = 1;
    ram[0x484d75] = 0x37;
    assert(doa3_snowterrain_plan(read_ram, 0, 120, &p) && p.count == 2);
    ram[0x484d75] = 0x44;
    ram[0x8688f8] = 1;
    assert(doa3_snowterrain_plan(read_ram, 0, 120, &p) && p.count == 2);
    ram[0x8688f8] = 0;
    {
        uint32_t device = 0;
        memcpy(ram + 0x1c3390, &device, 4);
    }
    assert(!doa3_snowterrain_plan(read_ram, 0, 120, &p));
    assert(doa3_snowterrain_plan(read_ram, 0, 0, &p));
    printf("PASS snowterrain pure owner: %u helper/prefix/source corruption "
           "controls, "
           "native/high/restoration/stage/aux plans\n",
           checks);
    return 0;
}
