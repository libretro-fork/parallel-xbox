/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../xemu-xbe.h"
#include "../../xemu-doa3-adoption.h"
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define LR_DSP_EXTERNAL_GUARD
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define g_assert assert
typedef uint64_t hwaddr;
typedef int MemTxResult;
typedef struct MemoryRegion {
    unsigned flags;
} MemoryRegion;
static MemoryRegion region;
static unsigned char *ram;
static size_t length;
static bool virtual_pages, doa3_fps_validated;
static unsigned translates, fail_map, alias_map, bad_flags, stores, dirty,
    ownership, conversions, invalidations;
static int address_space_memory;
static hwaddr first_offset, alias_shift;
static uint32_t fail_read = UINT32_MAX;
static uint32_t load32(uint32_t a)
{
    assert(a + 4 <= length);
    return ram[a] | (uint32_t)ram[a + 1] << 8 | (uint32_t)ram[a + 2] << 16 |
           (uint32_t)ram[a + 3] << 24;
}
static int virt_to_phys(uint32_t a, hwaddr *p)
{
    if (!virtual_pages) {
        *p = a;
        return a >= length;
    }
    uint32_t pde = load32(0xf000 + (a >> 22) * 4);
    if (!(pde & 1))
        return -1;
    if (pde & 128) {
        *p = (pde & 0xffc00000) | (a & 0x3fffff);
        return *p >= length;
    }
    uint32_t pte = load32((pde & 0xfffff000) + ((a >> 12) & 1023) * 4);
    if (!(pte & 1))
        return -1;
    *p = (pte & 0xfffff000) | (a & 4095);
    return *p >= length;
}
static bool doa3_cloth_guest_read(void *o, uint32_t a, void *d, unsigned n)
{
    (void)o;
    if ((uint64_t)a + n > UINT64_C(0x100000000))
        return false;
    for (unsigned i = 0; i < n; i++) {
        hwaddr p;
        if (a + i == fail_read || virt_to_phys(a + i, &p))
            return false;
        ((uint8_t *)d)[i] = ram[p];
    }
    return true;
}
static MemoryRegion *address_space_translate(void *as, hwaddr p, hwaddr *o,
                                             hwaddr *n, bool write, int attrs)
{
    (void)as;
    (void)write;
    (void)attrs;
    translates++;
    region.flags = translates == fail_map ? bad_flags : 0;
    if (translates == fail_map && !bad_flags)
        *n = 0;
    if (translates == 1)
        first_offset = p;
    *o = translates == alias_map ? first_offset + alias_shift : p;
    return &region;
}
static bool memory_region_is_ram(MemoryRegion *m)
{
    return !(m->flags & 1);
}
static bool memory_region_is_rom(MemoryRegion *m)
{
    return m->flags & 2;
}
static bool memory_region_is_ram_device(MemoryRegion *m)
{
    return m->flags & 4;
}
static void *memory_region_get_ram_ptr(MemoryRegion *m)
{
    (void)m;
    return ram;
}
static void lr_dsp_ownership_callback(void *o, MemoryRegion *m, hwaddr a,
                                      unsigned n, bool w)
{
    (void)o;
    (void)m;
    (void)a;
    (void)n;
    (void)w;
    ownership++;
}
static void memory_region_set_dirty(MemoryRegion *m, hwaddr o, unsigned n)
{
    (void)m;
    (void)o;
    (void)n;
    dirty++;
}
static MemTxResult address_space_write(void *as, hwaddr p, int attrs,
                                       const void *d, unsigned n)
{
    (void)as;
    (void)attrs;
    assert(p + n <= length);
    memcpy(ram + p, d, n);
    stores++;
    return MEMTX_OK;
}
void xemu_doa3_fps_invalidate(void)
{
    doa3_fps_validated = false;
    invalidations++;
}
#define DOA3_WAVE_PAGES 21
/* Same lend layout as xemu-xbe.c, with conversion observed by the fixture. */
typedef struct Doa3WavePage {
    uint8_t *host;
    MemoryRegion *region;
    hwaddr offset;
    uint32_t address;
    unsigned length;
} Doa3WavePage;
typedef struct Doa3WaveMemory {
    Doa3WavePage page[DOA3_WAVE_PAGES];
    unsigned pages, points;
    uint32_t base;
} Doa3WaveMemory;
static uint8_t *doa3_wave_pointer(Doa3WaveMemory *m, unsigned i)
{
    uint32_t a = m->base + i * 48 + 4;
    unsigned j = a / 4096 - m->base / 4096;
    assert(j < m->pages);
    assert(a >= m->page[j].address &&
           a + 4 <= m->page[j].address + m->page[j].length);
    return m->page[j].host + a - m->page[j].address;
}
static void doa3_wave_convert(Doa3WaveMemory *m, unsigned from, unsigned to)
{
    if (!m->pages)
        return;
    conversions++;
    for (unsigned i = 0; i < m->points; i++) {
        float v;
        uint8_t *p = doa3_wave_pointer(m, i);
        memcpy(&v, p, 4);
        v = doa3_wave_velocity(v, from, to);
        memcpy(p, &v, 4);
    }
    for (unsigned i = 0; i < m->pages; i++)
        memory_region_set_dirty(m->page[i].region, m->page[i].offset,
                                m->page[i].length);
}
#include "../../xemu-doa3-adoption.inc"
static void counters(void)
{
    translates = fail_map = alias_map = bad_flags = stores = dirty = ownership =
        conversions = invalidations = 0;
    fail_read = UINT32_MAX;
    alias_shift = 0;
}
static void basic(void)
{
    length = 0x1000000;
    ram = calloc(1, length);
    assert(ram);
    Doa3AdoptionPlan p = { .read = doa3_cloth_guest_read };
    uint8_t one = 1, zero = 0;
    doa3_adoption_write(&p, 0x500000, &zero, 1);
    assert(p.count == 1 && p.changed == 0 && !p.failed);
    doa3_adoption_write(&p, 0x500000, &one, 1);
    assert(p.failed && ram[0x500000] == 0);
    memset(&p, 0, sizeof(p));
    p.read = doa3_cloth_guest_read;
    doa3_adoption_write(&p, 0x500000, &one, 1);
    doa3_adoption_write(&p, 0x500000, &one, 1);
    assert(p.count == 1 && p.changed == 1 && !p.failed);
    doa3_adoption_word(&p, 0x2fd558, 0x3f000000, 4, false);
    p.overlay = true;
    uint32_t v = 0;
    assert(doa3_adoption_read(&p, 0x2fd558, &v, 4));
    assert(v == 0x3f000000);
    assert(!load32(0x2fd558));
    assert(doa3_adoption_read(&p, 0x500000, &one, 1) && one == 0);
    memset(&p, 0, sizeof(p));
    p.read = doa3_cloth_guest_read;
    for (unsigned i = 0; i <= DOA3_ADOPTION_BYTES; i++)
        doa3_adoption_word(&p, 0x500000 + i, 1, 1, false);
    assert(p.failed && p.count == DOA3_ADOPTION_BYTES);
    memset(&p, 0, sizeof(p));
    p.read = doa3_cloth_guest_read;
    doa3_adoption_word(&p, 0x500000, 1, 4, false);
    doa3_adoption_word(&p, 0x600000, 1, 4, false);
    Doa3AdoptionMap maps[DOA3_ADOPTION_BYTES];
    unsigned n;
    counters();
    assert(doa3_adoption_maps(&p, maps, &n) && n == 2);
    for (unsigned f = 1; f <= 2; f++)
        for (unsigned flags = 0; flags <= 4; flags = flags ? flags * 2 : 1) {
            counters();
            fail_map = f;
            bad_flags = flags;
            assert(!doa3_adoption_maps(&p, maps, &n));
            assert(!stores && !dirty && !ownership);
        }
    counters();
    alias_map = 2;
    assert(!doa3_adoption_maps(&p, maps, &n));
    assert(!ownership && !dirty && !stores);
    counters();
    Doa3AdoptionReadContext reads = { 0 };
    uint8_t observed;
    assert(doa3_adoption_guest_read(&reads, 0x500000, &observed, 1));
    alias_map = 2;
    alias_shift = 64;
    assert(!doa3_adoption_guest_read(&reads, 0x600000, &observed, 1));
    assert(reads.failed && !stores && !dirty && !ownership);
    Doa3WaveClock clock = {
        .active = true, .rate = 60, .base = 0x800000, .points = 1305
    };
    Doa3WaveMemory wave;
    counters();
    assert(doa3_adoption_wave(&wave, &clock, 120));
    assert(wave.pages == 16);
    unsigned pages = wave.pages;
    for (unsigned f = 1; f <= pages; f++) {
        counters();
        fail_map = f;
        assert(!doa3_adoption_wave(&wave, &clock, 120));
        assert(!ownership && !dirty && !conversions);
    }
    counters();
    unsigned bad = 0x7fc00000;
    memcpy(ram + clock.base + (clock.points - 1) * 48 + 4, &bad, 4);
    assert(!doa3_adoption_wave(&wave, &clock, 120));
    assert(!ownership && !dirty && !conversions);
    free(ram);
    printf("adoption intent, overlay, bounds, map and final-node refusal "
           "controls passed\n");
}
static unsigned stage_observations;
static bool changing_stage_read(void *o,uint32_t a,void *d,unsigned n)
{
    if(!doa3_cloth_guest_read(o,a,d,n))return false;
    for(unsigned i=0;i<4;i++) {
        uint32_t v=doa3_adoption_stage_addresses[i];
        if(v>=a && v-a<n && ++stage_observations>4)
            ((unsigned char*)d)[v-a]^=1;
    }
    return true;
}
static void actual(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    length = ftell(f);
    rewind(f);
    ram = malloc(length);
    assert(ram);
    assert(fread(ram, 1, length, f) == length);
    fclose(f);
    virtual_pages = true;
    unsigned char *original = malloc(length);
    assert(original);
    memcpy(original, ram, length);
    Doa3AdoptionPlan stable;
    counters();
    assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,120,&stable));
    stage_observations=0;
    assert(!doa3_adoption_prepare(changing_stage_read,NULL,120,&stable));
    assert(stage_observations>4 && !stores && !dirty && !ownership && !conversions && !invalidations);
    assert(!memcmp(ram,original,length));
    puts("changing-stage reader refused before stores");
    for (unsigned fps = 0; fps <= 120; fps = fps ? fps + 30 : 60) {
        memcpy(ram, original, length);
        counters();
        doa3_fps_validated = false;
        if (fps == 90) {
            Doa3AdoptionPlan proposed;
            Doa3AdoptionReadContext reads = {0};
            assert(doa3_adoption_prepare(doa3_adoption_guest_read, &reads, fps, &proposed));
            assert(doa3_adoption_proposed_sources(&proposed));
            proposed.full_overlay = true;
            assert(doa3_command_rate(doa3_adoption_read, &proposed) == fps);
            assert(doa3_locomotion_command_ready(doa3_adoption_read, &proposed));
            proposed.full_overlay = false;
            bool changed = false;
            for (unsigned i = 0; i < proposed.count; i++)
                if (proposed.bytes[i].address == doa3_locomotion_helpers[0].address) {
                    proposed.bytes[i].value ^= 1;
                    assert(!doa3_adoption_proposed_sources(&proposed));
                    proposed.bytes[i].value ^= 1;
                    changed = true;
                    break;
                }
            assert(changed);
            uint8_t saved[4];
            for (unsigned j = 0; j < 4; j++) {
                changed = false;
                for (unsigned i = 0; i < proposed.count; i++)
                    if (proposed.bytes[i].address == doa3_locomotion_callers[0].address + j) {
                        saved[j] = proposed.bytes[i].value;
                        proposed.bytes[i].value = doa3_locomotion_callers[0].original >> (8*j);
                        changed = true;
                        break;
                    }
                assert(changed);
            }
            assert(!doa3_adoption_proposed_sources(&proposed));
            for (unsigned j = 0; j < 4; j++)
                for (unsigned i = 0; i < proposed.count; i++)
                    if (proposed.bytes[i].address == doa3_locomotion_callers[0].address + j)
                        proposed.bytes[i].value = saved[j];
            assert(doa3_adoption_proposed_sources(&proposed));
            assert(!stores && !dirty && !conversions && !ownership && !invalidations);
            puts("joint final-overlay source proof rejects dangling targets and corrupted helper intents before stores");
            counters();
        }
        unsigned effective = 999;
        XemuDoa3AdoptionStatus status =
            xemu_doa3_probe_adoption(fps, &effective);
        assert(status != XEMU_DOA3_ADOPTION_REFUSED);
        assert(!stores && !dirty && !conversions && !ownership &&
               !invalidations && !doa3_fps_validated);
        counters();
        assert(xemu_doa3_adopt_transaction(fps, &effective));
        unsigned required = translates;
        assert(invalidations == 1 && doa3_fps_validated);
        counters();
        assert(xemu_doa3_probe_adoption(fps, &effective) ==
               XEMU_DOA3_ADOPTION_CLEAN);
        assert(!stores && !dirty && !conversions && !invalidations);
        assert(doa3_adoption_sources(doa3_cloth_guest_read, NULL));
        if (fps == 0) {
            hwaddr a, b;
            assert(!virt_to_phys(0x2fd558, &a) && !virt_to_phys(0x30a420, &b));
            uint32_t special = 0x3e99999a;
            memcpy(ram + a, &special, 4);
            memcpy(ram + b, &special, 4);
            counters();
            effective = 999;
            assert(xemu_doa3_probe_adoption(120, &effective) ==
                       XEMU_DOA3_ADOPTION_CLEAN &&
                   effective == 0);
            uint32_t ordinary = 0x3f800000;
            memcpy(ram + a, &ordinary, 4);
            effective = 999;
            assert(xemu_doa3_probe_adoption(120, &effective) ==
                       XEMU_DOA3_ADOPTION_CLEAN &&
                   effective == 0);
            special = 0x3e99999a;
            memcpy(ram + a, &special, 4);
            memcpy(ram + b, &ordinary, 4);
            effective = 999;
            assert(xemu_doa3_probe_adoption(120, &effective) ==
                       XEMU_DOA3_ADOPTION_CLEAN &&
                   effective == 0);
        }
        /* Every mapping failure must precede all stores, grid conversion, dirty
         * marking, ownership publication, and host-key invalidation. */
        memcpy(ram, original, length);
        for (unsigned fault = 1; fault <= required; fault++)
            for (unsigned flags = 0; flags <= 4;
                 flags = flags ? flags * 2 : 1) {
                counters();
                doa3_fps_validated = false;
                fail_map = fault;
                bad_flags = flags;
                effective = 999;
                assert(!xemu_doa3_adopt_transaction(fps, &effective));
                assert(effective == 999 && !stores && !dirty && !ownership &&
                       !conversions && !invalidations && !doa3_fps_validated);
            }
        for (unsigned fault = 2; fault <= required; fault++) {
            counters();
            doa3_fps_validated = false;
            alias_map = fault;
            effective = 999;
            assert(!xemu_doa3_adopt_transaction(fps, &effective));
            assert(effective == 999 && !stores && !dirty && !ownership &&
                   !conversions && !invalidations && !doa3_fps_validated);
        }
        assert(!memcmp(ram, original, length));
        printf("actual target%u: %u map points, mapping and alias refusals "
               "atomic\n",
               fps, required);
    }
    free(original);
    free(ram);
}
int main(int argc, char **argv)
{
    assert(DOA3_ADOPTION_BYTES < 8192);
    basic();
    if (argc == 2)
        actual(argv[1]);
    return 0;
}
