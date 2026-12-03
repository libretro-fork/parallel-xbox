/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static bool trust_geometry = true;
static unsigned geometry_calls;
#include "xemu-doa3-fps.h"
#include "cloth-response-oracle.inc"
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define TARGET_PAGE_SIZE UINT64_C(4096)
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define MEMTXATTRS_UNSPECIFIED 0
typedef uint64_t hwaddr;
typedef struct MemoryRegion {
    bool ram, rom, device;
} MemoryRegion;
static MemoryRegion ram_region = { true, false, false },
                    mmio_region = { false, false, false },
                    rom_region = { true, true, false },
                    device_region = { true, false, true };
static int address_space_memory;
static uint8_t ordinary[0xd00000];
static uint8_t *ram = ordinary;
static size_t ram_size = sizeof(ordinary);
static unsigned dirty_writes, write_maps, read_maps;
static unsigned guard_depth;
static unsigned ownership_reads, ownership_writes;
static bool last_map_write, read_notified, write_notified;
static int failed_write = -1;
static uint32_t bad_page = UINT32_MAX;
static unsigned bad_kind;
static bool alias_page, partial_write_alias;
static bool short_write;
static bool doa3_fps_validated = true, private_mode;
static uint32_t desc_address[2][2];
static uint32_t raw_u32(uint32_t physical)
{
    assert((uint64_t)physical + 4 <= ram_size);
    return doa3_fps_u32(ram + physical);
}
static int virt_to_phys(uint32_t va, hwaddr *physical)
{
    uint32_t p;
    if (private_mode) {
        uint32_t d = raw_u32(0xf000 + 4 * ((va >> 22) & 1023));
        if (!(d & 1))
            return -1;
        if (d & 128)
            p = (d & 0xffc00000) + (va & 0x3fffff);
        else {
            uint32_t t = raw_u32((d & ~4095u) + 4 * ((va >> 12) & 1023));
            if (!(t & 1))
                return -1;
            p = (t & ~4095u) + (va & 4095);
        }
    } else {
        p = va & 0x7fffffff;
        if (alias_page && (p & ~4095u) == 0x611000)
            p -= 0x1000;
    }
    if ((uint64_t)p >= ram_size)
        return -1;
    *physical = p;
    return 0;
}
static MemoryRegion *address_space_translate(int *space, hwaddr physical,
                                             hwaddr *offset, hwaddr *length,
                                             bool write, int attrs)
{
    assert(physical < ram_size);
    last_map_write = write;
    read_notified = false;
    *length = MIN(*length, ram_size - physical);
    *offset = physical;
    if (write) {
        if (short_write) {
            *length = 19;
        }
        if ((int)write_maps++ == failed_write)
            return &mmio_region;
        if (partial_write_alias && (physical & ~4095u) == 0x611000)
            *offset = physical - 0x1000 + 4;
    } else
        read_maps++;
    if ((physical & ~4095u) == bad_page)
        return bad_kind == 1 ? &rom_region :
               bad_kind == 2 ? &device_region :
                               &mmio_region;
    return &ram_region;
}
static bool memory_region_is_ram(MemoryRegion *r)
{
    return r->ram;
}
static bool memory_region_is_rom(MemoryRegion *r)
{
    return r->rom;
}
static bool memory_region_is_ram_device(MemoryRegion *r)
{
    return r->device;
}
static void *memory_region_get_ram_ptr(MemoryRegion *r)
{
    assert(r->ram && !r->rom && !r->device);
    assert(guard_depth && (last_map_write || read_notified));
    return ram;
}
static void memory_region_set_dirty(MemoryRegion *r, hwaddr offset,
                                    unsigned size)
{
    assert(r->ram && !r->rom && !r->device && size == 20 &&
           offset + size <= ram_size);
    assert(write_notified);
    write_notified = false;
    dirty_writes++;
}
static unsigned cloth_enter(void)
{
    guard_depth++;
    return 1;
}
static void cloth_leave(unsigned *token)
{
    assert(*token && guard_depth);
    guard_depth--;
}
#define LR_DSP_EXTERNAL_GUARD                                            \
    unsigned cloth_guard __attribute__((cleanup(cloth_leave), unused)) = \
        cloth_enter()
static void lr_dsp_ownership_callback(void *opaque, MemoryRegion *region,
                                      hwaddr offset, unsigned size, bool write)
{
    assert(guard_depth && region->ram && !region->rom && !region->device);
    assert(size && offset + size <= ram_size);
    if (write) {
        ownership_writes++;
        write_notified = true;
    } else {
        ownership_reads++;
        read_notified = true;
    }
}
/* PRODUCTION */
static void store(uint32_t va, uint32_t value)
{
    hwaddr p;
    assert(!virt_to_phys(va, &p) && p + 4 <= ram_size);
    for (unsigned i = 0; i < 4; i++)
        ram[p + i] = value >> (8 * i);
}
static uint32_t word(uint32_t va)
{
    LR_DSP_EXTERNAL_GUARD;
    uint8_t b[4];
    assert(doa3_cloth_guest_read(NULL, va, b, 4));
    return doa3_fps_u32(b);
}
static void response(uint32_t desc, unsigned row)
{
    for (unsigned i = 0; i < 5; i++)
        store(desc + 4 + i * 4, expected_response[row][i]);
}
static void verify_response(uint32_t desc, unsigned row)
{
    for (unsigned i = 0; i < 5; i++)
        assert(word(desc + 4 + i * 4) == expected_response[row][i]);
}
static void model_bank(unsigned player, unsigned bank, uint32_t asset, unsigned row)
{
    uint32_t actor = 0x3c8408 + bank * 0x215a0;
    ram[0x484c49 + player * 0x68] = 14;
    ram[0x484c4b + player * 0x68] = bank;
    ram[0x46ba44 + bank * 10] = 14;
    ram[actor + 8] = 2;
    for (unsigned role = 0; role < 2; role++) {
        uint32_t desc = 0x80000000u + asset + role * 52,
                 record = actor + 0x14c54 + role * 12;
        desc_address[player][role] = desc;
        store(record, 43);
        store(record + 4, desc);
        store(record + 8, 0x640000 + player * 0x3000 + role * 0xac0);
        store(desc, role ? 0x001b000c : 0x000c0006);
        response(desc, row);
        store(desc + 24, 0x3ccccccc);
        store(desc + 28, 0x80620000 + role * 0x1000);
        store(desc + 36, 0x80623000);
        store(desc + 44, 0x80624000);
    }
}
static void model(unsigned player, uint32_t asset, unsigned row)
{
    model_bank(player, player, asset, row);
}
static void reset(unsigned row)
{
    ram = ordinary;
    ram_size = sizeof(ordinary);
    private_mode = false;
    memset(ram, 0, ram_size);
    alias_page = partial_write_alias = false;
    short_write = false;
    bad_page = UINT32_MAX;
    bad_kind = 0;
    failed_write = -1;
    geometry_calls = dirty_writes = write_maps = read_maps = 0;
    ownership_reads = ownership_writes = 0;
    trust_geometry = true;
    doa3_fps_validated = true;
    model(0, 0x610000, row);
    model(1, 0x611000, row);
}
static void load_private(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long n = ftell(f);
    assert(n > 1024 && !fseek(f, 0, SEEK_SET));
    uint8_t *raw = malloc(n);
    assert(raw && fread(raw, 1, n, f) == (size_t)n);
    fclose(f);
    const uint8_t marker[] = { 0,   0,   0,   0,   0,   0,   0,   8,  8,
                               'x', 'b', 'o', 'x', '.', 'r', 'a', 'm' };
    size_t p = 0;
    while (p + sizeof(marker) < (size_t)n &&
           memcmp(raw + p, marker, sizeof(marker)))
        p++;
    assert(p < 1024 * 1024);
    ram_size = 0x8000000;
    ram = calloc(1, ram_size);
    assert(ram);
    uint8_t name[256] = { 0 };
    for (;;) {
        assert(p + 8 <= (size_t)n);
        uint64_t h = 0;
        for (unsigned i = 0; i < 8; i++)
            h = (h << 8) | raw[p++];
        unsigned flags = h & 4095;
        uint64_t off = h & ~UINT64_C(4095);
        if (flags == 16)
            break;
        if (!(flags & 32)) {
            unsigned len = raw[p++];
            assert(p + len <= (size_t)n);
            memcpy(name, raw + p, len);
            name[len] = 0;
            p += len;
        }
        if (strcmp((char *)name, "xbox.ram"))
            break;
        assert(flags & 8 && off + 4096 <= ram_size && p + 4096 <= (size_t)n);
        memcpy(ram + off, raw + p, 4096);
        p += 4096;
    }
    free(raw);
    private_mode = true;
    trust_geometry = false;
    bad_page = UINT32_MAX;
    failed_write = -1;
    alias_page = partial_write_alias = false;
    short_write = false;
    geometry_calls = dirty_writes = write_maps = read_maps = 0;
    ownership_reads = ownership_writes = 0;
}
int main(int argc, char **argv)
{
    unsigned cases = 0;
    const unsigned rates[] = { 0, 60, 90, 120 };
    for (unsigned from = 0; from < 3; from++)
        for (unsigned to = 0; to < 4; to++) {
            reset(from);
            assert(xemu_doa3_normalize_cloth(rates[to]));
            unsigned target = to < 2 ? 0 : to - 1;
            for (unsigned p = 0; p < 2; p++)
                for (unsigned r = 0; r < 2; r++)
                    verify_response(desc_address[p][r], target);
            assert(dirty_writes == (from == target ? 0 : 4));
            geometry_calls = 0;
            unsigned writes = dirty_writes;
            assert(xemu_doa3_normalize_cloth(rates[to]));
            assert(!geometry_calls && dirty_writes == writes);
            cases++;
        }
    for (unsigned fail = 0; fail < 4; fail++) {
        reset(0);
        failed_write = fail;
        assert(!xemu_doa3_normalize_cloth(120));
        assert(!dirty_writes);
        for (unsigned p = 0; p < 2; p++)
            for (unsigned r = 0; r < 2; r++)
                verify_response(desc_address[p][r], 0);
        cases++;
        reset(2);
        failed_write = fail;
        assert(!xemu_doa3_normalize_cloth(0));
        assert(!dirty_writes);
        for (unsigned p = 0; p < 2; p++)
            for (unsigned r = 0; r < 2; r++)
                verify_response(desc_address[p][r], 2);
        cases++;
    }
    reset(0);
    model(1, 0x610000, 0);
    assert(xemu_doa3_normalize_cloth(120));
    assert(dirty_writes == 2);
    for (unsigned r = 0; r < 2; r++)
        verify_response(desc_address[1][r], 2);
    cases++;
    reset(0);
    alias_page = true;
    assert(xemu_doa3_normalize_cloth(90));
    assert(dirty_writes == 2);
    for (unsigned p = 0; p < 2; p++)
        for (unsigned r = 0; r < 2; r++)
            verify_response(desc_address[p][r], 1);
    cases++;
    reset(0);
    partial_write_alias = true;
    assert(!xemu_doa3_normalize_cloth(120));
    assert(!dirty_writes);
    cases++;
    /* Player and model-bank indices are independent. Retired default banks
     * retain their descriptor response while the linked bank alone changes. */
    for (unsigned player = 0; player < 2; player++)
        for (unsigned bank = 0; bank < 4; bank++) {
            reset(0);
            ram[0x484c49 + (1 - player) * 0x68] = 4;
            uint32_t retired[2] = {desc_address[player][0], desc_address[player][1]};
            model_bank(player, bank, 0x612000, 0);
            assert(xemu_doa3_normalize_cloth(120));
            assert(dirty_writes == 2);
            for (unsigned role = 0; role < 2; role++) {
                verify_response(desc_address[player][role], 2);
                verify_response(retired[role], 0);
            }
            assert(xemu_doa3_normalize_cloth(0));
            for (unsigned role = 0; role < 2; role++)
                verify_response(desc_address[player][role], 0);
            cases++;
        }
    /* Invalid/stale binding refuses the whole plan before any coefficient store. */
    for (unsigned mutation = 0; mutation < 4; mutation++) {
        reset(0);
        if (mutation == 0) { ram[0x484c4b + 0x68] = 4; ram[0x46ba44 + 40] = 14; }
        if (mutation == 1) ram[0x484c4b + 0x68] = 255;
        if (mutation == 2) ram[0x46ba44 + 10] = 5;
        if (mutation == 3) ram[0x46ba44 + 11] = 1;
        assert(!xemu_doa3_normalize_cloth(120));
        assert(!dirty_writes);
        cases++;
    }
    /* Unlink without touching a retired pointer; OFF restores when re-linked.
     */
    reset(0);
    ram[0x484c49] = 4;
    assert(xemu_doa3_normalize_cloth(120));
    assert(dirty_writes == 2);
    uint32_t old0 = desc_address[1][0], old1 = desc_address[1][1];
    ram[0x3c8408 + 0x215a0 + 8] = 0;
    dirty_writes = 0;
    assert(xemu_doa3_normalize_cloth(0) && !dirty_writes);
    verify_response(old0, 2);
    verify_response(old1, 2);
    ram[0x3c8408 + 0x215a0 + 8] = 2;
    assert(xemu_doa3_normalize_cloth(0));
    verify_response(old0, 0);
    verify_response(old1, 0);
    cases++;
    reset(0);
    trust_geometry = false;
    assert(xemu_doa3_normalize_cloth(120));
    assert(!dirty_writes && geometry_calls);
    cases++;
    reset(0);
    store(desc_address[0][0], 0x1234);
    store(desc_address[1][1] + 24, 0);
    assert(xemu_doa3_normalize_cloth(120));
    assert(!dirty_writes);
    cases++;
    reset(0);
    store(desc_address[0][0] + 4, 0xdeadbeef);
    response(desc_address[1][1], 1);
    assert(xemu_doa3_normalize_cloth(120));
    assert(!dirty_writes);
    cases++;
    reset(0);
    doa3_fps_validated = false;
    assert(!xemu_doa3_normalize_cloth(120));
    assert(!read_maps && !dirty_writes);
    cases++;
    reset(0);
    short_write = true;
    assert(!xemu_doa3_normalize_cloth(120));
    assert(!dirty_writes);
    cases++;
    reset(0);
    ram[0x3c8408 + 0x215a0 + 8] = 0;
    memset(ram + 0x610fec, 0, 104);
    model(0, 0x610fec, 0);

    assert(!xemu_doa3_normalize_cloth(120));
    assert(!dirty_writes);
    cases++;
    /* RAM-only reads split across different virtual pages, never MMIO. */
    {
        LR_DSP_EXTERNAL_GUARD;
        reset(0);
        for (unsigned i = 0; i < 96; i++)
            ram[0x62fff0 + i] = (uint8_t)(i * 7);
        uint8_t bytes[96];
        unsigned before = read_maps;
        assert(doa3_cloth_guest_read(NULL, 0x8062fff0, bytes, 96));
        assert(read_maps == before + 2);
        for (unsigned i = 0; i < 96; i++)
            assert(bytes[i] == (uint8_t)(i * 7));
        for (unsigned kind = 0; kind < 3; kind++) {
            bad_page = 0x630000;
            bad_kind = kind;
            assert(!doa3_cloth_guest_read(NULL, 0x8062fff0, bytes, 96));
            assert(!dirty_writes);
            cases++;
        }
        reset(0);
        trust_geometry = false;
        store(desc_address[1][0] + 28, 0x8062fff0);
        bad_page = 0x630000;
        ram[0x3c8408 + 8] = 0;
        assert(xemu_doa3_normalize_cloth(120) && !dirty_writes);
        cases++;
    }
    if (argc == 2) {
        load_private(argv[1]);
        {
            LR_DSP_EXTERNAL_GUARD;
            assert(doa3_cloth_supported(doa3_cloth_guest_read, NULL));
            Doa3ClothPlan p;
            assert(doa3_cloth_plan(doa3_cloth_guest_read, NULL, 90, &p) &&
                   p.count == 2);
            uint32_t address[2] = { p.writes[0].address - 4,
                                    p.writes[1].address - 4 };
            assert(xemu_doa3_normalize_cloth(90));
            for (unsigned i = 0; i < 2; i++)
                verify_response(address[i], 1);
            assert(xemu_doa3_normalize_cloth(120));
            for (unsigned i = 0; i < 2; i++)
                verify_response(address[i], 2);
            assert(xemu_doa3_normalize_cloth(0));
            for (unsigned i = 0; i < 2; i++)
                verify_response(address[i], 0);
            /* Relocate real private anchors across a guest page boundary.
             * No asset bytes leave this in-memory fixture. */
            uint8_t anchors[43 * 16];
            uint32_t original_anchor = word(address[0] + 28);
            uint32_t crossing_anchor = (original_anchor & ~4095u) + 4080;
            assert(doa3_cloth_guest_read(NULL, original_anchor, anchors,
                                         sizeof(anchors)));
            for (unsigned i = 0; i < sizeof(anchors); i += 4) {
                store(crossing_anchor + i, doa3_fps_u32(anchors + i));
            }
            store(address[0] + 28, crossing_anchor);
            assert(doa3_cloth_geometry_actual(doa3_cloth_guest_read, NULL,
                                              crossing_anchor, 0));
            assert(xemu_doa3_normalize_cloth(120));
            assert(xemu_doa3_normalize_cloth(0));
            for (unsigned i = 0; i < 2; i++) {
                verify_response(address[i], 0);
            }
        }
        free(ram);
        puts("Private slot9: actual solver and immutable gi geometry guards, "
             "exact 90/120/OFF words and relocated cross-page anchors PASS");
    }
    assert(!guard_depth);
    printf("DOA3 cloth: %u bounded lifecycle/mapping/identity classes, exact "
           "response oracle, shared owners, OFF re-link maintenance and "
           "RAM-only cross-page reads PASS\n",
           cases);
}
