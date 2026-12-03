#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-blizzard.h"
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
static void apply(const Doa3BlizzardPlan *p)
{
    for (unsigned i = 0; i < p->count; i++)
        memcpy(ram + p->writes[i].address, p->writes[i].bytes,
               p->writes[i].size);
}
int main(int argc, char **argv)
{
    if (argc == 1) {
        Doa3BlizzardPlan p;
        assert(!doa3_blizzard_supported(read_ram, 0));
        assert(!doa3_blizzard_plan(read_ram, 0, 120, &p));
        puts("Blizzard unmapped source correctly refused; optional XBE enables "
             "full "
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
    assert(doa3_blizzard_supported(read_ram, 0));
    assert(doa3_blizzard_supported(read_ram, 0));
    ram[0x48e611] = 1;
    ram[0x484d75] = 0x44;
    Doa3BlizzardPlan p;
    ram[0x1c3390] = 0;
    ram[0x1c3391] = 8;
    ram[0x1c3392] = 0x1c;
    ram[0x1c3393] = 0;
    Doa3SnowterrainPlan terrain;
    assert(doa3_snowterrain_plan(read_ram, 0, 120, &terrain));
    for (unsigned j = 0; j < terrain.count; j++)
        memcpy(ram + terrain.writes[j].address, terrain.writes[j].bytes,
               terrain.writes[j].size);
    for (unsigned round = 0; round < 3; round++) {
        unsigned rate = round == 0 ? 90 : round == 1 ? 120 : 0;
        assert(doa3_blizzard_plan(read_ram, 0, rate, &p));
        assert(p.count == (rate ? DOA3_BLIZZARD_WRITES : 3));
        unsigned total = 0;
        for (unsigned j = 0; j < p.count; j++)
            total += p.writes[j].size;
        assert(total <= (unsigned)DOA3_BLIZZARD_BYTES);
        if (rate)
            assert(total == DOA3_BLIZZARD_BYTES);
        apply(&p);
        assert(doa3_blizzard_supported(read_ram, 0));
        assert(doa3_blizzard_supported(read_ram, 0));
    }
    /* Retained source-native helpers must retain their callee subtree too. */
    {
        uint32_t a = doa3_snowterrain_helpers[0].address;
        unsigned n = doa3_snowterrain_helpers[0].size;
        uint8_t old[15];
        memcpy(old, ram + a, n);
        memset(ram + a, 0x90, n);
        assert(!doa3_blizzard_supported(read_ram, 0));
        assert(!doa3_blizzard_plan(read_ram, 0, 120, &p));
        memcpy(ram + a, old, n);
        assert(doa3_blizzard_supported(read_ram, 0));
    }
    for (unsigned i = 0;
         i < sizeof(doa3_blizzard_helpers) / sizeof(doa3_blizzard_helpers[0]);
         i++) {
        uint32_t a = doa3_blizzard_helpers[i].address;
        unsigned size = doa3_blizzard_helpers[i].size;
        for (unsigned j = 0; j < size + 16; j++) {
            unsigned char old = ram[a - 16 + j];
            ram[a - 16 + j] ^= 0x80;
            assert(!doa3_blizzard_supported(read_ram, 0));
            assert(!doa3_blizzard_plan(read_ram, 0, 120, &p));
            ram[a - 16 + j] = old;
            checks++;
        }
    }
    for (unsigned i = 0;
         i < sizeof(doa3_blizzard_sites) / sizeof(doa3_blizzard_sites[0]); i++)
        for (unsigned j = 0; j < 6; j++) {
            uint32_t a = doa3_blizzard_sites[i].address + j;
            unsigned char old = ram[a];
            ram[a] ^= 0x80;
            assert(!doa3_blizzard_supported(read_ram, 0));
            ram[a] = old;
            checks++;
        }
    ram[0x48e611] = 2;
    assert(!doa3_blizzard_plan(read_ram, 0, 120, &p));
    assert(doa3_blizzard_plan(read_ram, 0, 0, &p) && p.count == 3);
    ram[0x48e611] = 1;
    ram[0x484d75] = 0x37;
    assert(doa3_blizzard_plan(read_ram, 0, 120, &p) && p.count == 3);
    ram[0x484d75] = 0x44;
    ram[0x8688f8] = 1;
    assert(doa3_blizzard_plan(read_ram, 0, 120, &p) && p.count == 3);
    printf("PASS blizzard pure owner: %u helper/prefix/source corruption "
           "controls, "
           "native/high/restoration/stage/aux plans\n",
           checks);
    return 0;
}
