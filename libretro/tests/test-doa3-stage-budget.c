#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-adoption.h"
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

    unsigned char *original = malloc(0x1000000);
    assert(original);
    memcpy(original, ram, 0x1000000);
    for (unsigned installed = 0; installed < 2; installed++)
        for (unsigned stagecase = 0; stagecase < 3; stagecase++)
            for (unsigned ratecase = 0; ratecase < 3; ratecase++) {
                memcpy(ram, original, 0x1000000);
                if (installed) {
#define INSTALL_HELPERS(owner)                                          \
    for (unsigned i = 0;                                                \
         i < sizeof(owner##_helpers) / sizeof(owner##_helpers[0]); i++) \
    memcpy(ram + owner##_helpers[i].address, owner##_helpers[i].bytes,  \
           owner##_helpers[i].size)
                    INSTALL_HELPERS(doa3_particle);
                    INSTALL_HELPERS(doa3_snowfall);
                    INSTALL_HELPERS(doa3_snowterrain);
                    INSTALL_HELPERS(doa3_blizzard);
#undef INSTALL_HELPERS
                    for (unsigned i = 0; i < 5; i++) {
                        uint32_t a = doa3_particle_callers[i].address,
                                 v = doa3_particle_callers[i].patched;
                        memcpy(ram + a, &v, 4);
                    }
#define INSTALL_SITES(owner)                                                   \
    for (unsigned i = 0; i < sizeof(owner##_sites) / sizeof(owner##_sites[0]); \
         i++)                                                                  \
    memcpy(ram + owner##_sites[i].address, owner##_sites[i].owned,             \
           owner##_sites[i].size)
                    INSTALL_SITES(doa3_snowfall);
                    INSTALL_SITES(doa3_snowterrain);
#undef INSTALL_SITES
                    for(unsigned i=0;i<3;i++)memcpy(ram+doa3_blizzard_sites[i].address,doa3_blizzard_sites[i].owned,6);
                }
                unsigned stage = stagecase == 0 ? 0x37 :
                                 stagecase == 1 ? 0x44 :
                                                  0x3a;
                unsigned rate = ratecase == 0 ? 0 : ratecase == 1 ? 90 : 120;
                ram[0x48e611] = 1;
                ram[0x484d75] = stage;
                ram[0x8688f8] = 0;
                ram[0x480b70] = 1;
#define STORE32(a, v)               \
    do {                            \
        uint32_t val = (v);         \
        memcpy(ram + (a), &val, 4); \
    } while (0)
                STORE32(0x2fd558, rate == 90  ? 0x3f2aaaab :
                                  rate == 120 ? 0x3f000000 :
                                                0x3f800000);
                STORE32(0x1c3390, 0x1c0800);
                STORE32(0x868804, 0xf60f0);
                STORE32(0x868850, 0xdbf60);
                STORE32(0x865040, 0xf6100);
                STORE32(0x86503c, 256);
                STORE32(0x868800, 0);
#undef STORE32
                Doa3ParticlePlan particles;
                Doa3SnowfallPlan flakes;
                Doa3SnowterrainPlan terrain;
                Doa3BlizzardPlan blizzard;
                assert(doa3_particle_supported(read_ram, 0));
                assert(doa3_snowfall_supported(read_ram, 0));
                assert(doa3_snowterrain_supported(read_ram, 0));
                assert(doa3_particle_plan(read_ram, 0, rate, &particles));
                assert(doa3_snowfall_plan(read_ram, 0, rate, &flakes));
                assert(doa3_snowterrain_plan(read_ram, 0, rate, &terrain));
                assert(doa3_blizzard_plan(read_ram,0,rate,&blizzard));
                unsigned bb=0;for(unsigned i=0;i<blizzard.count;i++)bb+=blizzard.writes[i].size;
                if(!rate||stage!=0x44){assert(bb==DOA3_BLIZZARD_NATIVE_BYTES&&blizzard.count==3);
                  for(unsigned i=0;i<3;i++)assert(blizzard.writes[i].address==doa3_blizzard_sites[i].address&&blizzard.writes[i].size==6&&!memcmp(blizzard.writes[i].bytes,doa3_blizzard_sites[i].native,6));}
                else assert(bb==DOA3_BLIZZARD_BYTES);
                unsigned pb = 0, fb = 0, tb = 0;
                for (unsigned i = 0; i < particles.count; i++)
                    pb += particles.writes[i].size;
                for (unsigned i = 0; i < flakes.count; i++)
                    fb += flakes.writes[i].size;
                for (unsigned i = 0; i < terrain.count; i++)
                    tb += terrain.writes[i].size;
                if (!rate || stage != 0x37)
                    assert(pb <= DOA3_PARTICLE_NATIVE_BYTES);
                if (!rate || stage != 0x44)
                    assert(fb == DOA3_SNOWFALL_NATIVE_BYTES &&
                           tb == DOA3_SNOWTERRAIN_NATIVE_BYTES);

                if (!rate || stage != 0x37)
                    for (unsigned j = 0; j < particles.count; j++) {
                        bool found = false;
                        for (unsigned q = 0; q < 5; q++)
                            if (particles.writes[j].address ==
                                    doa3_particle_callers[q].address &&
                                particles.writes[j].size == 4 &&
                                !memcmp(particles.writes[j].bytes,
                                        &doa3_particle_callers[q].original, 4))
                                found = true;
                        assert(found);
                    }
#define CHECK_NATIVE_ONLY(plan, sites)                                        \
    do {                                                                      \
        for (unsigned j = 0; j < (plan).count; j++) {                         \
            bool found = false;                                               \
            for (unsigned q = 0; q < sizeof(sites) / sizeof((sites)[0]); q++) \
                if ((plan).writes[j].address == (sites)[q].address &&         \
                    (plan).writes[j].size == (sites)[q].size &&               \
                    !memcmp((plan).writes[j].bytes, (sites)[q].native,        \
                            (sites)[q].size))                                 \
                    found = true;                                             \
            assert(found);                                                    \
        }                                                                     \
    } while (0)
                if (!rate || stage != 0x44) {
                    CHECK_NATIVE_ONLY(flakes, doa3_snowfall_sites);
                    CHECK_NATIVE_ONLY(terrain, doa3_snowterrain_sites);
                }
#undef CHECK_NATIVE_ONLY
                assert(pb + fb + tb + bb <= DOA3_STAGE_BYTES);
                /* Retained inactive helper identities remain mandatory
                 * read-side owners. */
#define CHECK_INACTIVE(owner)                    \
    do {                                         \
        uint32_t a = owner##_helpers[0].address; \
        unsigned char old = ram[a];              \
        ram[a] ^= 0x80;                          \
        assert(!owner##_supported(read_ram, 0)); \
        ram[a] = old;                            \
    } while (0)
                if (stage != 0x37)
                    CHECK_INACTIVE(doa3_particle);
                if (stage != 0x44) {
                    CHECK_INACTIVE(doa3_snowfall);
                    CHECK_INACTIVE(doa3_snowterrain);
                    CHECK_INACTIVE(doa3_blizzard);
                }
#undef CHECK_INACTIVE
                checks++;
            }
    free(original);
    free(ram);
    printf("PASS mutually exclusive stage budget: %u Ice/Snow/other "
           "xnative/90/120 xinstalled/uninstalled controls; ceiling%u\n",
           checks, (unsigned)DOA3_STAGE_BYTES);
    return 0;
}
