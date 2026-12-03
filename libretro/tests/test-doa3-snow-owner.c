#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#define doa3_snow_supported actual_snow_supported
#include "../../patches/doa3/xemu-doa3-snow.h"
#undef doa3_snow_supported
static bool source_supported = true;
static bool doa3_snow_supported(Doa3Read read, void *opaque)
{
    (void)read;
    (void)opaque;
    return source_supported;
}
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~(hwaddr)(TARGET_PAGE_SIZE - 1))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define g_assert assert
#define g_assert_not_reached() assert(0)
typedef uint64_t hwaddr;
typedef unsigned MemTxResult;
#define MEMTX_OK 0
#define MEMTXATTRS_UNSPECIFIED 0
static uint8_t ram[0xd00000], before[DOA3_WAVE_BYTES];
typedef struct MemoryRegion {
    unsigned dummy;
} MemoryRegion;
static MemoryRegion region;
static int address_space_memory;
static unsigned maps, dirty, code_writes, fail_map, reject_kind;
static uint32_t fail_address;
static int virt_to_phys(uint32_t address, hwaddr *physical)
{
    maps++;
    if (maps == fail_map || address == fail_address)
        return -1;
    *physical = address;
    return 0;
}
static MemoryRegion *address_space_translate(int *space, hwaddr physical, hwaddr *offset,
                                             hwaddr *length, bool write, unsigned attrs)
{
    (void)space;
    (void)write;
    (void)attrs;
    *offset = reject_kind == 4 && write && maps > 1 ? 0x900000 : physical;
    if (reject_kind == 3)
        (*length)--;
    assert(*offset + *length <= sizeof(ram));
    return &region;
}
static bool memory_region_is_ram(MemoryRegion *r)
{
    (void)r;
    return true;
}
static bool memory_region_is_rom(MemoryRegion *r)
{
    (void)r;
    return reject_kind == 1;
}
static bool memory_region_is_ram_device(MemoryRegion *r)
{
    (void)r;
    return reject_kind == 2;
}
static void *memory_region_get_ram_ptr(MemoryRegion *r)
{
    (void)r;
    return ram;
}
static void lr_dsp_ownership_callback(void *opaque, MemoryRegion *region, hwaddr address,
                                      hwaddr length, bool write)
{
    (void)opaque;
    (void)region;
    (void)address;
    (void)length;
    (void)write;
}
#define LR_DSP_EXTERNAL_GUARD ((void)0)
static void memory_region_set_dirty(MemoryRegion *r, hwaddr offset, unsigned length)
{
    (void)r;
    assert(offset + length <= sizeof(ram));
    dirty++;
}
static MemTxResult address_space_write(int *space, hwaddr physical, unsigned attrs,
                                       const void *data, unsigned length)
{
    (void)space;
    (void)attrs;
    assert(physical + length <= sizeof(ram));
    memcpy(ram + physical, data, length);
    code_writes++;
    return MEMTX_OK;
}
static bool doa3_fps_validated = true;
static bool xemu_doa3_fps_supported(void) { return true; }
static bool doa3_fps_quick_guard(void) { return true; }
static bool doa3_guest_read(void *opaque, uint32_t address, void *data, unsigned length)
{
    (void)opaque;
    if (address > sizeof(ram) - length)
        return false;
    memcpy(data, ram + address, length);
    return true;
}
static bool owner_camera_plan(Doa3Read read, void *opaque, unsigned fps, Doa3CameraPlan *plan)
{
    (void)read;
    (void)opaque;
    (void)fps;
    memset(plan, 0, sizeof(*plan));
    return true;
}
static void stl_le_p(void *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++)
        ((uint8_t *)p)[i] = value >> (8 * i);
}
#include "doa3-snow-owner.inc"

static const uint32_t arena = 0x900000, base = 0x938ab0;
static void init(unsigned rate)
{
    maps = dirty = code_writes = fail_map = reject_kind = fail_address = 0;
    source_supported = true;
    memset(ram, 0, sizeof(ram));
    ram[0x484d74] = 0x37;
    stl_le_p(ram + 0x488a3c, arena);
    const uint32_t words[9] = {0x004b4e4c, 0x30303130, 7,       0x10,   0x30,
                               0x1c9c0,    0x31510,    0x38aa0, 0x38ab0};
    for (unsigned i = 0; i < 9; i++)
        stl_le_p(ram + arena + 4 * i, words[i]);
    stl_le_p(ram + arena + 0x38aa0, DOA3_SNOW_POINTS);
    stl_le_p(ram + 0x871100, 0x3ec00000);
    for (unsigned i = 0; i < 3; i++)
        stl_le_p(ram + 0x871104 + 4 * i, doa3_wave_coefficients[(rate - 60) / 30][i]);
    memset(ram + base, 0x35, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
    for (unsigned i = 0; i < DOA3_SNOW_POINTS; i++) {
        float value = (float)((int)(i % 31) - 15) / 64;
        memcpy(ram + base + i * DOA3_WAVE_STRIDE + 4, &value, 4);
    }
}
static void transition(unsigned from, unsigned to)
{
    init(from);
    memcpy(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
    assert(xemu_doa3_normalize_snow(to));
    for (unsigned i = 0; i < DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE; i++)
        if (i % DOA3_WAVE_STRIDE < 4 || i % DOA3_WAVE_STRIDE >= 8)
            assert(ram[base + i] == before[i]);
    for (unsigned i = 0; i < DOA3_SNOW_POINTS; i++) {
        float old, actual;
        memcpy(&old, before + i * DOA3_WAVE_STRIDE + 4, 4);
        memcpy(&actual, ram + base + i * DOA3_WAVE_STRIDE + 4, 4);
        assert(actual == (float)((double)old * from / to));
    }
    Doa3WaveClock clock;
    assert(doa3_snow_values(doa3_read_ram, NULL, &clock));
    assert(clock.active && clock.rate == to && clock.points == DOA3_SNOW_POINTS);
    assert(clock.base == base && !code_writes);
    dirty = 0;
    assert(xemu_doa3_normalize_snow(to) && !dirty);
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
    assert(actual_snow_supported(doa3_guest_read, NULL));
    const uint32_t spans[][2] = {
        {0xf7073, 122}, {0xf76ee, 128}, {0xf776e, 30}, {0xf70f0, 128}, {0xf7170, 61}};
    unsigned mutations = 0;
    for (unsigned i = 0; i < 5; i++)
        for (unsigned b = 0; b < spans[i][1]; b++) {
            uint32_t address = spans[i][0] + b;
            ram[address] ^= 0x80;
            assert(!actual_snow_supported(doa3_guest_read, NULL));
            ram[address] ^= 0x80;
            mutations++;
        }
    printf("PASS private original snow solver/caller guards: %u single-byte mutations\n",
           mutations);
}
int main(int argc, char **argv)
{
    for (unsigned from = 60; from <= 120; from += 30)
        for (unsigned to = 60; to <= 120; to += 30)
            transition(from, to);
    init(60);
    memcpy(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
    float bad = NAN;
    memcpy(ram + base + (DOA3_SNOW_POINTS - 1) * DOA3_WAVE_STRIDE + 4, &bad, 4);
    assert(!xemu_doa3_normalize_snow(120) && !dirty);
    assert(doa3_fps_u32(ram + 0x871104) == doa3_wave_coefficients[0][0]);
    for (unsigned kind = 1; kind <= 4; kind++) {
        init(60);
        reject_kind = kind;
        memcpy(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
        assert(!xemu_doa3_normalize_snow(120) && !dirty);
        assert(!memcmp(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE));
    }
    init(60);
    assert(xemu_doa3_normalize_snow(120));
    unsigned total_maps = maps;
    for (unsigned bad_map = 1; bad_map <= total_maps; bad_map++) {
        init(60);
        fail_map = bad_map;
        memcpy(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
        assert(!xemu_doa3_normalize_snow(120) && !dirty);
        assert(!memcmp(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE));
    }
    init(60);
    stl_le_p(ram + arena + 0x38aa0, DOA3_SNOW_POINTS + 1);
    assert(!xemu_doa3_normalize_snow(120) && !dirty);
    init(60);
    stl_le_p(ram + 0x871108, doa3_wave_coefficients[1][1]);
    assert(!xemu_doa3_normalize_snow(120) && !dirty);
    init(60);
    ram[0x484d74] = 0x40;
    assert(xemu_doa3_normalize_snow(120) && !dirty);
    /* An ambient source refusal must not strand recognized modal units. */
    init(120);
    source_supported = false;
    memcpy(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
    assert(!xemu_doa3_normalize_snow(90) && !dirty);
    assert(xemu_doa3_normalize_snow(0));
    for (unsigned i = 0; i < DOA3_SNOW_POINTS; i++) {
        float old, actual;
        memcpy(&old, before + i * DOA3_WAVE_STRIDE + 4, 4);
        memcpy(&actual, ram + base + i * DOA3_WAVE_STRIDE + 4, 4);
        assert(actual == old * 2);
        assert(!memcmp(before + i * DOA3_WAVE_STRIDE,
                       ram + base + i * DOA3_WAVE_STRIDE, 4));
    }
    assert(doa3_fps_u32(ram + 0x871104) == doa3_wave_coefficients[0][0]);
    init(120);
    source_supported = false;
    fail_map = 1;
    memcpy(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE);
    assert(!xemu_doa3_normalize_snow(0) && !dirty);
    assert(!memcmp(before, ram + base, DOA3_SNOW_POINTS * DOA3_WAVE_STRIDE));
    if (argc > 1)
        original_xbe(argv[1]);
    printf("PASS actual snow owner: 1305 bounded velocities,9 rate transitions,%u failed "
           "mappings,contours retained,OFF and owner refusals\n",
           total_maps);
    return 0;
}
