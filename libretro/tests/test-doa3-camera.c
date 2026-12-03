/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~(hwaddr)(TARGET_PAGE_SIZE-1))
#define MIN(a,b) ((a)<(b)?(a):(b))
#include "xemu-doa3-fps.h"
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define g_assert(x) assert(x)
#define g_assert_not_reached() assert(!"unexpected range")
typedef uint64_t hwaddr;
typedef int MemTxResult;
#define MEMTX_OK 0
#define MEMTXATTRS_UNSPECIFIED 0
typedef struct MemoryRegion {
    int valid;
} MemoryRegion;
static MemoryRegion ram_region = { 1 };
static int address_space_memory;
static uint8_t memory[0xd00000];
static unsigned code_writes, data_writes, invalidations, maps;
static int failed_map = -1;
static uint32_t failed_read;
static bool doa3_fps_validated = true;
static bool doa3_guest_read(void *opaque, uint32_t address, void *data,
                            unsigned size)
{
    if (address == failed_read || address > sizeof(memory) - size)
        return false;
    memcpy(data, memory + address, size);
    return true;
}
static bool xemu_doa3_fps_supported(void)
{
    return false;
}
static bool doa3_fps_quick_guard(void)
{
    return true;
}
static int virt_to_phys(uint32_t address, hwaddr *physical)
{
    if ((int)maps++ == failed_map)
        return -1;
    *physical = address;
    return 0;
}
static MemoryRegion *address_space_translate(int *space, hwaddr physical,
                                             hwaddr *offset, hwaddr *length,
                                             bool write, int attrs)
{
    assert(physical + *length <= sizeof(memory));
    *offset = physical;
    return &ram_region;
}
static bool memory_region_is_ram(MemoryRegion *region)
{
    return region->valid;
}
static bool memory_region_is_rom(MemoryRegion *region)
{
    return false;
}
static bool memory_region_is_ram_device(MemoryRegion *region)
{
    return false;
}
static uint8_t *memory_region_get_ram_ptr(MemoryRegion *region)
{
    return memory;
}
static void lr_dsp_ownership_callback(void *opaque,MemoryRegion *region,hwaddr address,
                                       hwaddr length,bool write)
{ (void)opaque;(void)region;(void)address;(void)length;(void)write; }
#define LR_DSP_EXTERNAL_GUARD ((void)0)
static void memory_region_set_dirty(MemoryRegion *region, hwaddr offset,
                                    unsigned size)
{
    assert(offset + size <= sizeof(memory));
    data_writes++;
}
static MemTxResult address_space_write(int *space, hwaddr physical, int attrs,
                                       const void *data, unsigned size)
{
    bool allowed = (physical == DOA3_COMMAND_SCALE_ADDRESS && size == 4) ||
                   (physical == DOA3_COMMAND_AGE_LIMIT_ADDRESS && size == 2);
    for (unsigned i = 0; i < 30; i++)
        allowed |= physical == doa3_camera_operands[i].address && size == 4;
    for (unsigned i = 0; i < 2; i++)
        allowed |= physical == doa3_camera_endpoints[i].address && size == 1;
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++)
        allowed |= (physical == doa3_command_sib[i] && size == 1) ||
                   (physical == doa3_command_sib[i] + 1 && size == 1) ||
                   (physical == doa3_command_magic[i] && size == 4);
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++)
        allowed |= physical == doa3_command_gates[i].address && size == 1;
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        allowed |= physical == doa3_command_words[i].address && size == doa3_command_words[i].size;
    assert(allowed);
    memcpy(memory + physical, data, size);
    code_writes++;
    invalidations++;
    return MEMTX_OK;
}
static void stl_le_p(void *ptr, uint32_t value)
{
    uint8_t *p = ptr;
    for (unsigned i = 0; i < 4; i++)
        p[i] = value >> (8 * i);
}
/* DECLARATIONS */
/* PRODUCTION */
static void store(uint32_t address, uint32_t value)
{
    stl_le_p(memory + address, value);
}
static uint32_t word(uint32_t address)
{
    return doa3_fps_u32(memory + address);
}
static void actor(unsigned index, unsigned id, unsigned action)
{
    memory[0x484c49 + index * 0x68] = id;
    memory[0x484c76 + index * 0x68] = action;
    memory[0x484c77 + index * 0x68] = action >> 8;
}
static uint32_t camera;
static void initialize(unsigned attacker, unsigned index)
{
    memset(memory, 0, sizeof(memory));
    store(0x1048af,10);
    code_writes = data_writes = invalidations = maps = 0;
    failed_map = -1;
    failed_read = 0;
    memory[0x2fd55c] = memory[0x480d5e] = 60;
    store(0x2fd558, 0x3f800000);
    store(0x30a420, 0x3f800000);
    memory[0x3393bf] = memory[0x3393cb] = 16;
    store(DOA3_COMMAND_SCALE_ADDRESS, doa3_command_scale_value(60));
    memory[DOA3_COMMAND_AGE_LIMIT_ADDRESS] = 0xe7;
    memory[DOA3_COMMAND_AGE_LIMIT_ADDRESS + 1] = 3;
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        memory[doa3_command_sib[i]] = 0x80;
        memory[doa3_command_sib[i] + 1] = 3;
        store(doa3_command_magic[i], 0x2aaaaaab);
    }
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++)
        memory[doa3_command_gates[i].address] = doa3_command_gate_value(i, 60);
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        for (unsigned b = 0; b < doa3_command_words[i].size; b++)
            memory[doa3_command_words[i].address + b] = doa3_command_words[i].native >> (8 * b);
    for (unsigned i = 0; i < 18; i++)
        store(0x3a1220 + i * 4, doa3_fish_duration(i, 60));
    store(0x3a140c + 4, 200);
    store(0x3a140c + 8, 500);
    for (unsigned i = 0; i < 30; i++)
        store(doa3_camera_operands[i].address, DOA3_CAMERA_ORIGINAL);
    for (unsigned i = 0; i < 2; i++)
        memory[doa3_camera_endpoints[i].address] = 0x7e;
    store(DOA3_CAMERA_HALF, 1);
    memory[0x480b70] = 1;
    store(0x4a0474, 1);
    store(0x3c7ed8, index);
    camera = 0x3c29c0 + index * 0xcc0;
    memory[camera + 0xaf4] = 1;
    memory[camera + 0xaf7] = 3;
    actor(attacker, 4, 432);
    actor(attacker ^ 1, 14, 433);
    store(camera + 0x734, 79);
    store(camera + 0x738, 1);
    for (unsigned i = 0; i < 2; i++) {
        uint32_t base = camera + (i ? 0x4ac : 0x3e0);
        store(base + 0x6c, 2);
        store(base + 0x78, 35);
        store(base + 0x7c, 22);
        store(base + 0x84, 13);
        store(base + 0x88, 1);
    }
}
static void verify_patch(bool active)
{
    for (unsigned i = 0; i < 30; i++)
        assert(word(doa3_camera_operands[i].address) ==
               (active ? DOA3_CAMERA_HALF : DOA3_CAMERA_ORIGINAL));
    for (unsigned i = 0; i < 2; i++)
        assert(memory[doa3_camera_endpoints[i].address] ==
               (active ? 0xeb : 0x7e));
    assert(word(0x4a0d94) == 0 && word(DOA3_CAMERA_HALF) == 1);
}
static void load_xbe(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long n = ftell(f);
    assert(n > 0x1000 && !fseek(f, 0, SEEK_SET));
    uint8_t *b = malloc(n);
    assert(b && fread(b, 1, n, f) == (size_t)n);
    fclose(f);
    unsigned count = doa3_fps_u32(b + 0x11c),
             sections = doa3_fps_u32(b + 0x120) - 0x10000;
    assert(count < 64 && sections + count * 56 <= (unsigned)n);
    for (unsigned i = 0; i < count; i++) {
        uint8_t *s = b + sections + 56 * i;
        unsigned va = doa3_fps_u32(s + 4), raw = doa3_fps_u32(s + 12),
                 size = doa3_fps_u32(s + 16);
        assert(va + size <= sizeof(memory) && raw + size <= (unsigned)n);
        memcpy(memory + va, b + raw, size);
    }
    free(b);
}
int main(int argc, char **argv)
{
    unsigned cases = 0;
    for (unsigned attacker = 0; attacker < 2; attacker++)
        for (unsigned index = 0; index < 5; index++) {
            initialize(attacker, index);
            bool active;
            assert(xemu_doa3_get_timed_camera(&active) && active);
            doa3_fps_validated = false;
            active = true;
            assert(!xemu_doa3_get_timed_camera(&active) && !active);
            doa3_fps_validated = true;
            assert(xemu_doa3_apply_fps(120, 0));
            verify_patch(true);
            unsigned expected_code = 32 + 3 * DOA3_COMMAND_SITES +
                                     DOA3_COMMAND_GATES + DOA3_COMMAND_WORDS + 2;
            assert(code_writes == expected_code && invalidations == expected_code);
            assert(word(camera + 0x738) == 2 && word(camera + 0x468) == 2 &&
                   word(camera + 0x534) == 2);
            unsigned oldcode = code_writes, olddata = data_writes;
            assert(xemu_doa3_apply_fps(120, 0));
            assert(code_writes == oldcode && data_writes == olddata);
            /* A fresh host knows ownership solely from saved guest
             * operands/phase. */
            doa3_fps_validated = true;
            assert(xemu_doa3_apply_fps(0, 0));
            verify_patch(false);
            assert(word(camera + 0x738) == 1 && word(camera + 0x468) == 1 &&
                   word(camera + 0x534) == 1);
            assert(xemu_doa3_apply_fps(120, 0));
            memory[camera + 0xaf7] = 1;
            assert(xemu_doa3_apply_fps(120, 0));
            verify_patch(false);
            cases++;
        }
    /* The same VM contract admits every fighter/action pair, without
     * acquiring ownership from an actor ID or reading unrelated actor RAM. */
    for(unsigned character=0;character<21;character++)for(unsigned side=0;side<2;side++){
        initialize(side,character%5);
        actor(side,character,100+character);actor(side^1,(character+1)%21,200+character);
        bool active;assert(xemu_doa3_get_timed_camera(&active)&&active);
        failed_read=0x484c48;
        assert(xemu_doa3_get_timed_camera(&active)&&active);
        failed_read=0;cases++;
    }
    /* Intro and Kasumi profiles share the same bounded clock owner. */
    for (unsigned profile = 0; profile < 2; profile++) {
        for (unsigned index = 0; index < 5; index++) {
            initialize(0, index);
            if (profile == 0) {
                store(0x4a0474, 0);
                store(camera + 0x73c, 0x24f6e4);
            } else {
                actor(0, 5, 371);
                actor(1, 12, 372);
            }
            bool active;
            assert(xemu_doa3_get_timed_camera(&active) && active);
            assert(xemu_doa3_apply_fps(120, 0));
            verify_patch(true);
            assert(word(camera + 0x738) == 2);
            assert(xemu_doa3_apply_fps(0, 0));
            verify_patch(false);
            assert(word(camera + 0x738) == 1);
            if (profile == 0) {
                store(camera + 0x73c, 0x259eb0);
                assert(xemu_doa3_get_timed_camera(&active) && !active);
                store(camera + 0x73c, 0x259eb4);
            } else {
                actor(0, 5, 370);
            }
            assert(xemu_doa3_get_timed_camera(&active) && active == (profile == 1));
            assert(xemu_doa3_apply_fps(120, 0));
            verify_patch(profile == 1);
            cases++;
        }
    }
    initialize(0, 0);
    memory[0x480b70] = 2;
    store(camera + 0x73c, 0x259eb0);
    bool title_active;
    assert(xemu_doa3_get_timed_camera(&title_active) && !title_active);
    assert(xemu_doa3_apply_fps(0, 0));
    verify_patch(false);
    initialize(0, 0);
    store(0x4a0474, 2);
    store(camera + 0x73c, 0x24f6e4);
    bool active;
    assert(xemu_doa3_get_timed_camera(&active) && !active);
    cases++;
    /* Every mapping is reserved before tuple, operand or phase writes. */
    initialize(1, 0);
    assert(xemu_doa3_apply_fps(120, 0));
    unsigned map_count = maps;
    for (unsigned i = 0; i < map_count; i++) {
        initialize(1, 0);
        failed_map = i;
        assert(!xemu_doa3_apply_fps(120, 0));
        assert(!code_writes && !data_writes && !invalidations);
        verify_patch(false);
        assert(memory[0x2fd55c] == 60);
        cases++;
    }
    /* Restoration must be just as transactional as enabling. */
    for (unsigned i = 0; i < map_count; i++) {
        initialize(1, 0);
        assert(xemu_doa3_apply_fps(120, 0));
        code_writes = data_writes = invalidations = maps = 0;
        failed_map = i;
        assert(!xemu_doa3_apply_fps(0, 0));
        if (i < 3) {
            /* RAM-only optional wave observations failed before mapping the
             * complete native camera plan: restore all known owners safely. */
            verify_patch(false);
            assert(memory[0x2fd55c] == 60);
        } else {
            assert(!code_writes && !data_writes && !invalidations);
            verify_patch(true);
            assert(memory[0x2fd55c] == 120);
        }
        cases++;
    }
    for (unsigned i = 0; i < 30; i++) {
        initialize(1, 0);
        failed_read = doa3_camera_operands[i].address;
        assert(!xemu_doa3_apply_fps(120, 0));
        assert(!code_writes && !data_writes);
        cases++;
    }
    /* Due events may be saved between decrement and reload; do not turn
     * zero into a fresh full period on either transition. */
    initialize(1, 0);
    store(camera + 0x738, 0);
    store(camera + 0x468, 0);
    store(camera + 0x534, 0);
    assert(xemu_doa3_apply_fps(120, 0));
    verify_patch(true);
    assert(!word(camera + 0x738) && !word(camera + 0x468) &&
           !word(camera + 0x534));
    assert(xemu_doa3_apply_fps(0, 0));
    verify_patch(false);
    assert(!word(camera + 0x738) && !word(camera + 0x468) &&
           !word(camera + 0x534));
    initialize(1, 0);
    store(doa3_camera_operands[0].address, DOA3_CAMERA_HALF);
    assert(!xemu_doa3_apply_fps(120, 0));
    assert(!code_writes && !data_writes);
    initialize(1, 0);
    actor(1, 14, 432);
    assert(xemu_doa3_apply_fps(120, 0));
    verify_patch(true);
    initialize(1, 0);
    actor(1, 4, 430);
    assert(xemu_doa3_apply_fps(120, 0));
    verify_patch(true);
    initialize(1, 0);
    memory[camera + 0xb02] = 1;
    assert(xemu_doa3_apply_fps(120, 0));
    verify_patch(false);
    initialize(1, 0);
    assert(xemu_doa3_apply_fps(90, 0));
    verify_patch(false);
    initialize(1, 0);
    assert(xemu_doa3_apply_fps(120, 0));
    store(0x30a420, 0x3e800001);
    assert(!xemu_doa3_apply_fps(120, 0));
    verify_patch(false);
    initialize(1, 0);
    assert(xemu_doa3_apply_fps(120, 0));
    for (unsigned i = 0; i < 2; i++) {
        uint32_t v = camera + (i ? 0x4ac : 0x3e0),
                 s = camera + (i ? 0x5d4 : 0x578);
        store(v + 0x80, 1);
        store(s + 0x34, 2);
        store(s + 0x48, 2);
        store(s + 0x4c, 2);
        store(s + 0x44, 1);
    }
    Doa3CameraPlan plan;
    assert(doa3_camera_plan(doa3_guest_read, NULL, 0, &plan));
    assert(plan.count == 41);
    assert(xemu_doa3_apply_fps(0, 0));
    verify_patch(false);
    assert(!doa3_camera_supported(doa3_guest_read, NULL));
    if (argc == 2) {
        load_xbe(argv[1]);
        assert(doa3_camera_supported(doa3_guest_read, NULL));
        assert(xemu_doa3_apply_fps(120, 0));
        assert(doa3_camera_supported(doa3_guest_read, NULL));
        static const struct {uint32_t address;unsigned size;} vm[] = {
            {0x39350,0x210},{0x39930,0x70},{0x39c34,27*4},{0x247f0,0x49}};
        for(unsigned v=0;v<sizeof(vm)/sizeof(vm[0]);v++)for(unsigned j=0;j<vm[v].size;j++) {
            memory[vm[v].address+j]^=1;
            assert(!doa3_camera_supported(doa3_guest_read,NULL));
            memory[vm[v].address+j]^=1;cases++;
        }
        for (unsigned i = 0; i < 30; i++) {
            memory[doa3_camera_operands[i].address - 1] ^= 1;
            assert(!doa3_camera_supported(doa3_guest_read, NULL));
            memory[doa3_camera_operands[i].address - 1] ^= 1;
        }
        for (unsigned i = 0; i < 2; i++) {
            memory[doa3_camera_endpoints[i].address - 1] ^= 1;
            assert(!doa3_camera_supported(doa3_guest_read, NULL));
            memory[doa3_camera_endpoints[i].address - 1] ^= 1;
        }
    }
    printf("DOA3 camera: %u owned-side/index, mapping and read-failure cases; "
           "endpoints, restoration, idempotence, special speed, nonthrow "
           "preservation and max bounded plan PASS\n",
           cases);
}
