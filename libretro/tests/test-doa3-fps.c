/* Exercise the actual data-only helper. Optional argv[1] is a private USA XBE;
 * no game bytes are embedded in, or required for, the ordinary unit fixture. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../xemu-doa3-fps.h"

static uint8_t memory[0xd00000];
static unsigned writes;
static unsigned reads;
static uint32_t failed_read;
static bool read_memory(void *opaque, uint32_t address, void *data, unsigned size)
{
    (void)opaque;
    reads++;
    if (address == failed_read || size > sizeof(memory) ||
        address > sizeof(memory) - size) return false;
    memcpy(data, memory + address, size);
    return true;
}
static void write_memory(void *opaque, uint32_t address,
                         const void *data, unsigned size)
{
    (void)opaque;
    assert(address <= sizeof(memory) - size);
    writes++;
    memcpy(memory + address, data, size);
}
#ifdef DOA3_FMV_WRAPPER_TEST
static bool doa3_fps_validated;
static bool doa3_guest_read(void *opaque, uint32_t address, void *data, unsigned size)
{
    return read_memory(opaque, address, data, size);
}
#include "doa3-fmv-wrapper.inc"
#endif
static void store_u32(uint32_t address, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) memory[address + i] = value >> (8 * i);
}
static void set_tuple(unsigned rate, uint32_t step)
{
    memory[0x2fd55c] = memory[0x480d5e] = rate;
    store_u32(0x2fd558, step);
    store_u32(0x30a420, step);
    memory[0x48e613] = rate != 60;
    memory[0x85ceae] = 0;
    memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(rate);
}
static bool apply(unsigned fps)
{
    return doa3_fps_apply_verified(read_memory, write_memory, NULL, fps);
}
static void load_private_xbe(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long length = ftell(file);
    assert(length > 0x1000 && !fseek(file, 0, SEEK_SET));
    uint8_t *xbe = malloc(length);
    assert(xbe && fread(xbe, 1, length, file) == (size_t)length);
    fclose(file);
    assert(!memcmp(xbe, "XBEH", 4));
    memcpy(memory + 0x10000, xbe, 0x1000);
    uint32_t sections = doa3_fps_u32(xbe + 0x120) - 0x10000;
    uint32_t count = doa3_fps_u32(xbe + 0x11c);
    assert(count <= 64 && sections <= (size_t)length - count * 56);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *section = xbe + sections + 56 * i;
        uint32_t address = doa3_fps_u32(section + 4);
        uint32_t offset = doa3_fps_u32(section + 12);
        uint32_t size = doa3_fps_u32(section + 16);
        assert(size <= sizeof(memory) && address <= sizeof(memory) - size);
        assert(size <= (size_t)length && offset <= (size_t)length - size);
        memcpy(memory + address, xbe + offset, size);
    }
    free(xbe);
}
static void test_round_wait(void)
{
    unsigned delay;
    const uint32_t task = 0x5e5a28, fiber = 0x200000, sp = 0x210000;
    store_u32(task, 1);
    store_u32(task + 4, 1);
    store_u32(task + 8, fiber);
    store_u32(task + 12, 0x79ce0);
    store_u32(fiber + 12, sp);
    store_u32(sp + 20, 0x9e560);
    store_u32(sp + 32, 0x9e595);
    store_u32(sp + 40, task);
    store_u32(sp + 52, 1);
    const uint32_t pc[] = {0x7951e, 0, 0x71714, 0x71cb7};
    for (unsigned phase = 0; phase < 4; phase++) {
        if (phase == 1) continue;
        store_u32(0x4a0474, phase);
        store_u32(sp + 48, pc[phase]);
        uint32_t remaining = phase == 2 ? 0x4a04dc : sp + (phase == 0 ? 12 : 44);
        store_u32(remaining, 30);
        for (unsigned fps = 90; fps <= 120; fps += 30) {
            unsigned extra = 0;
            for (unsigned present = 0; present < fps; present++) {
                store_u32(0x1c3360, present);
                assert(doa3_round_wait(read_memory, NULL, fps, &delay));
                extra += delay == 2;
            }
            assert(fps - extra == 60);
        }
        store_u32(task + 4, 2);
        assert(!doa3_round_wait(read_memory, NULL, 0, &delay) && delay == 1);
        store_u32(remaining, 2);
        assert(!doa3_round_wait(read_memory, NULL, 120, &delay) && delay == 1);
        store_u32(task + 4, 1);
    }
    store_u32(sp + 48, 0);
    assert(!doa3_round_wait(read_memory, NULL, 120, &delay) && !delay);
    store_u32(task + 8, UINT32_MAX);
    assert(!doa3_round_wait(read_memory, NULL, 120, &delay) && !delay);
}
int main(int argc, char **argv)
{
    assert(argc == 1 || argc == 2);
    test_round_wait();
    /* Independent published FNV-1a vectors; checks unsigned wrap and byte order. */
    assert(doa3_fps_fingerprint((const uint8_t *)"", 0) == UINT64_C(0xcbf29ce484222325));
    assert(doa3_fps_fingerprint((const uint8_t *)"hello", 5) == UINT64_C(0xa430d84680aabd0b));
    const uint8_t encoded[] = {0x78, 0x56, 0x34, 0x12};
    assert(doa3_fps_u32(encoded) == 0x12345678);
    assert(!doa3_fps_supported(read_memory, NULL));
    assert(!doa3_fps_apply(read_memory, write_memory, NULL, 120) && !writes);
    /* Read the game's actual session flag, independent of scene and audio.
     * Real-time intros can have arbitrary scene/actor state with no movie. */
    bool active = true;
    store_u32(0x5e597c, 0);
    memory[0x480b70] = 2;
    memory[0x4a0474] = 7;
    store_u32(0x4be420, 0x12345678);
    unsigned initial_writes = writes;
    unsigned before_reads = reads;
    assert(doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    assert(reads == before_reads + 1);
    store_u32(0x5e597c, 1);
    memory[0x480b70] = 0;
    memory[0x4a0474] = 0;
    assert(doa3_fmv_active_verified(read_memory, NULL, &active) && active);
    store_u32(0x5e597c, 0);
    assert(doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    const uint32_t invalid_flags[] = {2, 0x100, 0x10000, 0x1000000, UINT32_MAX};
    for (unsigned i = 0; i < sizeof(invalid_flags) / sizeof(invalid_flags[0]); i++) {
        store_u32(0x5e597c, invalid_flags[i]);
        active = true;
        assert(!doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    }
    store_u32(0x5e597c, 1);
    failed_read = 0x5e597c;
    active = true;
    assert(!doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    failed_read = 0;
    assert(writes == initial_writes);
    store_u32(0x5e597c, 0);
#ifdef DOA3_FMV_WRAPPER_TEST
    before_reads = reads;
    assert(!xemu_doa3_get_fmv_active(&active) && !active && reads == before_reads);
    doa3_fps_validated = true;
    assert(xemu_doa3_get_fmv_active(&active) && !active && reads == before_reads + 1);
    store_u32(0x5e597c, 1);
    before_reads = reads;
    assert(xemu_doa3_get_fmv_active(&active) && active && reads == before_reads + 1);
    doa3_fps_validated = false;
    before_reads = reads;
    assert(!xemu_doa3_get_fmv_active(&active) && !active && reads == before_reads);
    assert(writes == initial_writes);
    store_u32(0x5e597c, 0);
#endif
    printf("PASS decoded-movie session start/stop, real-time/audio separation and invalid/read refusals\n");
    /* Stale phase bytes outside battle state cannot select this route.
     * During state1 use the complete32-bit phase, not its low byte. */
    for (unsigned state = 0; state < 5; state++) {
        memory[0x480b70] = state;
        for (unsigned phase = 0; phase < 7; phase++) {
            store_u32(0x4a0474, phase);
            before_reads = reads;
            assert(doa3_round_transition_verified(read_memory, NULL, &active));
            assert(active == (state == 1 && phase != 1));
            assert(reads - before_reads == (state == 1 ? 2 : 1));
        }
        if (state != 1) {
            store_u32(0x4a0474, UINT32_MAX);
            assert(doa3_round_transition_verified(read_memory, NULL, &active) && !active);
        }
    }
    memory[0x480b70] = 1;
    const uint32_t invalid_phases[] = {7, 0x100, 0x101, 0x10000, UINT32_MAX};
    for (unsigned i = 0; i < sizeof(invalid_phases) / sizeof(invalid_phases[0]); i++) {
        store_u32(0x4a0474, invalid_phases[i]);
        assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    }
    store_u32(0x4a0474, 0);
    failed_read = 0x4a0474;
    assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    failed_read = 0x480b70;
    assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    failed_read = 0;
    memory[0x480b70] = 5;
    assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    memory[0x480b70] = 1;
    assert(writes == initial_writes);
#ifdef DOA3_FMV_WRAPPER_TEST
    before_reads = reads;
    assert(!xemu_doa3_get_round_transition(&active) && !active && reads == before_reads);
    doa3_fps_validated = true;
    assert(xemu_doa3_get_round_transition(&active) && active && reads == before_reads + 2);
    doa3_fps_validated = false;
#endif
    /* A high-rate save is canonicalized before native transition service;
     * interactive phase1 resumes selected speed and never toggles per frame. */
    for (unsigned selected = 90; selected <= 120; selected += 30) {
        set_tuple(selected, selected == 90 ? 0x3f2aaaab : 0x3f000000);
        for (unsigned phase = 0; phase < 7; phase++) {
            store_u32(0x4a0474, phase);
            assert(doa3_round_transition_verified(read_memory, NULL, &active));
            assert(apply(active ? 0 : selected));
            assert(memory[0x2fd55c] == (active ? 60 : selected));
            unsigned before = writes;
            assert(apply(active ? 0 : selected) && writes == before);
        }
    }
    printf("PASS battle phase domain, stale/invalid/read guards and loaded transition normalization\n");
    Doa3FishClock fish;
    for (unsigned from = 60; from <= 120; from += 30) {
        for (unsigned to = 0; to <= 120; to += 30) {
            if (to == 30) continue;
            unsigned next = to ? to : 60;
            for (unsigned i = 0; i < 18; i++)
                store_u32(0x3a1220 + 4 * i, doa3_fish_duration(i, from));
            store_u32(0x3a140c, 0);
            store_u32(0x3a1410, 200 * from / 60);
            store_u32(0x3a1414, 500 * from / 60);
            memory[0x48e611] = 0;
            memory[0x484d74] = 0x48;
            for (unsigned i = 0; i < 3; i++) {
                unsigned a = 0x8fa7a8 + 68 * i;
                memset(memory + a, 0, 68);
                store_u32(a, 0x3a1280);
                memory[a + 65] = 1;
                memory[a + 58] = 53 * from / 60;
            }
            assert(doa3_fish_values(read_memory, NULL, &fish) && fish.rate == from);
            doa3_fish_apply(write_memory, NULL, to, &fish);
            assert(doa3_fish_values(read_memory, NULL, &fish) && fish.rate == next);
            for (unsigned i = 0; i < 3; i++)
                assert(fish.age[i] == (53 * from / 60) * next / from);
            unsigned before = writes;
            doa3_fish_apply(write_memory, NULL, to, &fish);
            assert(writes == before);
        }
    }
    /* Restore baseline for all following fixture/private identity controls. */
    assert(doa3_fish_values(read_memory, NULL, &fish));
    doa3_fish_apply(write_memory, NULL, 0, &fish);
    memory[0x484d74] = 0;
    store_u32(0x3a1220, 101);
    assert(!doa3_fish_values(read_memory, NULL, &fish));
    store_u32(0x3a1220, 100);
    assert(doa3_fish_values(read_memory, NULL, &fish));
    memory[0x484d74] = 0x48;
    for (unsigned fault = 0; fault < 6; fault++) {
        unsigned a = 0x8fa7a8;
        memset(memory + a, 0, 68);
        store_u32(a, 0x3a1280);
        memory[a + 65] = 1;
        if (fault == 0) store_u32(a, 0x12345678);
        if (fault == 1) memory[a + 56] = 6;
        if (fault == 2) memory[a + 58] = 101;
        if (fault == 3) memory[a + 65] = 2;
        if (fault == 4) failed_read = a;
        if (fault == 5) failed_read = 0x3a140c;
        assert(!doa3_fish_values(read_memory, NULL, &fish));
        failed_read = 0;
    }
    memory[0x484d74] = 0;
    printf("PASS aquarium path clocks, saved tables, phase continuity and idempotent OFF\n");
    Doa3WaveClock wave;
    store_u32(0x1048af, 10);
    memory[0x48e611] = 0;
    memory[0x484d74] = 0;
    assert(doa3_wave_values(read_memory, NULL, &wave) && !wave.active);
    const uint32_t arena_words[8] = {0x20, 0x8800, 0x18850, 0x2401c,
                                    0x28630, 0x3c160, 0x3de40, 0x40554};
    const uint32_t arena = 0x900000;
    for (unsigned i = 0; i < 8; i++) store_u32(arena + i * 4, arena_words[i]);
    store_u32(0x488a3c, arena);
    store_u32(arena + 0x40554, DOA3_WAVE_POINTS);
    store_u32(0x87cd08, 0x3e970a3d);
    memory[0x484d74] = 0x40;
    memory[0x8774d0] = 1;
    for (unsigned from = 0; from < 3; from++) {
        for (unsigned to = 0; to < 4; to++) {
            for (unsigned i = 0; i < 3; i++)
                store_u32(0x87cd0c + i * 4, doa3_wave_coefficients[from][i]);
            store_u32(0x1048af, 10 + from * 5);
            assert(doa3_wave_values(read_memory, NULL, &wave) && wave.active);
            assert(wave.rate == 60 + from * 30 && wave.base == arena + 0x28630);
            unsigned selected = to ? 30 + to * 30 : 0;
            doa3_wave_apply_controls(write_memory, NULL, selected, &wave);
            assert(doa3_wave_values(read_memory, NULL, &wave));
            unsigned rate = selected ? selected : 60;
            assert(wave.rate == rate && wave.interval == rate / 6);
            unsigned before = writes;
            doa3_wave_apply_controls(write_memory, NULL, selected, &wave);
            assert(writes == before);
            float value = doa3_wave_velocity(-1.5f, 60 + from * 30, rate);
            assert(isfinite(value));
            assert(fabs((double)value * rate - -1.5 * (60 + from * 30)) < 0.00001);
        }
    }
    for (unsigned fault = 0; fault < 6; fault++) {
        for (unsigned i = 0; i < 3; i++) store_u32(0x87cd0c + i * 4, doa3_wave_coefficients[0][i]);
        store_u32(0x1048af, 10);
        store_u32(arena + 0x40554, DOA3_WAVE_POINTS);
        if (fault == 0) store_u32(0x1048af, 11);
        if (fault == 1) store_u32(0x87cd10, 0x7fc00000);
        if (fault == 2) store_u32(arena + 0x40554, DOA3_WAVE_POINTS + 1);
        if (fault == 3) failed_read = arena;
        if (fault == 4) failed_read = 0x1048af;
        if (fault == 5) failed_read = 0x87cd08;
        assert(!doa3_wave_values(read_memory, NULL, &wave));
        failed_read = 0;
    }
    memory[0x484d74] = 0;
    store_u32(0x1048af, 10);
    wave.active = false;
    wave.interval = 20;
    store_u32(0x1048af, 20);
    doa3_wave_apply_controls(write_memory, NULL, 120, &wave);
    assert(doa3_fps_u32(memory + 0x1048af) == 10);
    printf("PASS bounded wave metadata, saved coefficients, OFF and velocity-domain controls\n");
    unsigned checks = 0;
    const unsigned modes[] = {0, 60, 90, 120};
    for (unsigned repeat = 0; repeat < 256; repeat++) {
        for (unsigned from = 0; from < 4; from++) {
            for (unsigned to = 0; to < 4; to++) {
                /* Recreate state with no host backup, as on a fresh process. */
                set_tuple(60, 0x3f800000);
                assert(apply(modes[from]) && apply(modes[to]));
                unsigned fps = modes[to] ? modes[to] : 60;
                uint32_t step = fps == 60 ? 0x3f800000 :
                                fps == 90 ? 0x3f2aaaab : 0x3f000000;
                assert(memory[0x2fd55c] == fps && memory[0x480d5e] == fps);
                assert(memory[0x48e613] == (fps != 60));
                assert(memory[0x3393bf] == doa3_dash_window(fps));
                assert(memory[0x3393cb] == doa3_dash_window(fps));
                assert(doa3_fps_u32(memory + 0x2fd558) == step);
                assert(doa3_fps_u32(memory + 0x30a420) == step);
                unsigned before = writes;
                uint8_t prior[6] = {memory[0x2fd55c], memory[0x480d5e],
                    memory[0x48e613], memory[0x85ceae], memory[0x2fd55b], memory[0x30a423]};
                assert(doa3_fps_ready_verified(read_memory, NULL) && writes == before);
                assert(prior[0] == memory[0x2fd55c] && prior[1] == memory[0x480d5e] &&
                    prior[2] == memory[0x48e613] && prior[3] == memory[0x85ceae] &&
                    prior[4] == memory[0x2fd55b] && prior[5] == memory[0x30a423]);
                assert(apply(modes[to]) && writes == before);
                checks++;
            }
        }
    }
    const uint32_t data[] = {0x2fd55c, 0x480d5e, 0x2fd558, 0x30a420, 0x48e613, 0x85ceae,
                             0x3393bf, 0x3393cb};
    for (unsigned i = 0; i < 8; i++) {
        set_tuple(60, 0x3f800000);
        failed_read = data[i];
        unsigned before = writes;
        assert(!apply(120) && writes == before);
        failed_read = 0;
        checks++;
    }
    set_tuple(50, 0x3f99999a);
    unsigned before = writes;
    assert(!apply(120) && writes == before);
    set_tuple(60, 0x3f800000);
    store_u32(0x30a420, 0x3e800000);
    assert(!apply(120) && writes == before);
    set_tuple(60, 0x3f800000);
    memory[0x480d5e] = 50;
    assert(!apply(120) && writes == before);
    set_tuple(60, 0x3f800000);
    assert(!apply(75) && writes == before);
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        set_tuple(rate, rate == 90 ? 0x3f2aaaab : 0x3f000000);
        store_u32(0x30a420, 0x3e800001);
        before = writes;
        assert(!apply(rate) && writes == before + 7);
        assert(memory[0x2fd55c] == 60 && memory[0x480d5e] == 60);
        assert(memory[0x48e613] == 0);
        assert(doa3_fps_u32(memory + 0x2fd558) == 0x3f800000);
        assert(doa3_fps_u32(memory + 0x30a420) == 0x3e800001);
        before = writes;
        assert(!apply(rate) && writes == before);
    }
    set_tuple(120, 0x3f000000);
    memory[0x48e613] = 0;
    before = writes;
    assert(apply(120) && writes == before + 1 && memory[0x48e613] == 1);
    memory[0x48e613] = 2;
    before = writes;
    assert(!apply(60) && writes == before);
    set_tuple(60, 0x3f800000);
    memory[0x48e613] = 1;
    assert(!apply(120) && writes == before);
    unsigned phases = 0;
    for (unsigned from = 60; from <= 120; from += 30) {
        for (unsigned phase = 0; phase < from; phase++) {
            for (unsigned to = 60; to <= 120; to += 30) {
                set_tuple(from, from == 60 ? 0x3f800000 :
                                from == 90 ? 0x3f2aaaab : 0x3f000000);
                memory[0x85ceae] = phase;
                memory[0x484c33] = 40;
                assert(apply(to));
                unsigned result = memory[0x85ceae];
                assert(result == phase * to / from && result < to);
                /* Fractional elapsed time may lose less than one destination
                 * tick; seconds must not advance or reset during conversion. */
                assert(phase * to >= result * from);
                assert(phase * to - result * from < from);
                assert(memory[0x484c33] == 40);
                phases++;
            }
        }
    }
    for (unsigned to = 0; to <= 120; to += 30) {
        if (to == 30) continue;
        set_tuple(60, 0x3f800000);
        memory[0x480d5e] = 120;
        memory[0x85ceae] = 119;
        before = writes;
        assert(doa3_fps_ready_verified(read_memory, NULL) && writes == before);
        assert(memory[0x85ceae] == 119 && memory[0x480d5e] == 120);
        assert(apply(to));
        assert(memory[0x480d5e] == (to ? to : 60));
        assert(memory[0x85ceae] == 119 * (to ? to : 60) / 120);
    }
    /* Do not generalize observed normal scene-reset recovery to arbitrary
     * mismatches, malformed phase, PAL or an intentional special speed. */
    const unsigned bad_denominators[] = {0, 50, 75, 255};
    for (unsigned i = 0; i < 4; i++) {
        set_tuple(60, 0x3f800000);
        memory[0x480d5e] = bad_denominators[i];
        before = writes;
        assert(!apply(120) && writes == before);
    }
    set_tuple(60, 0x3f800000);
    memory[0x480d5e] = 120;
    memory[0x85ceae] = 120;
    before = writes;
    assert(!apply(120) && writes == before);
    set_tuple(120, 0x3f000000);
    memory[0x480d5e] = 90;
    assert(!apply(60) && writes == before);
    set_tuple(60, 0x3f800000);
    memory[0x480d5e] = 120;
    store_u32(0x30a420, 0x3e800000);
    assert(!apply(120) && writes == before);
    unsigned recovered = 0;
    const unsigned selected_rates[] = {0, 60, 90, 120};
    for (unsigned source = 90; source <= 120; source += 30) {
        uint32_t stale = source == 90 ? 0x3f2aaaab : 0x3f000000;
        for (unsigned copied = 0; copied < 2; copied++) {
            for (unsigned selection = 0; selection < 4; selection++) {
                unsigned selected = selected_rates[selection];
                for (unsigned phase = 0; phase < 60; phase++) {
                    set_tuple(60, copied ? stale : 0x3f800000);
                    store_u32(0x30a420, stale);
                    memory[0x48e613] = copied;
                    memory[0x85ceae] = phase;
                    memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(source);
                    assert(doa3_fps_ready_verified(read_memory, NULL));
                    unsigned actual = selected ? selected : 60;
                    assert(apply(selected));
                    assert(memory[0x2fd55c] == actual && memory[0x480d5e] == actual);
                    assert(memory[0x85ceae] == phase * actual / 60);
                    assert(doa3_fps_u32(memory + 0x2fd558) ==
                           (actual == 60 ? 0x3f800000 : actual == 90 ? 0x3f2aaaab : 0x3f000000));
                    assert(doa3_fps_u32(memory + 0x30a420) == doa3_fps_u32(memory + 0x2fd558));
                    assert(memory[0x3393bf] == doa3_dash_window(actual));
                    recovered++;
                }
            }
        }
        /* Pre-dash saves lack provenance. Other special-speed commands and
         * inconsistent ownership must never become normal-speed requests. */
        for (unsigned fault = 0; fault < 5; fault++) {
            set_tuple(60, stale);
            memory[0x48e613] = 1;
            memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(source);
            if (fault == 0) memory[0x3393bf] = memory[0x3393cb] = 16;
            if (fault == 1) memory[0x3393cb] = 16;
            if (fault == 2) store_u32(0x30a420, 0x3e800000);
            if (fault == 3) memory[0x85ceae] = source;
            if (fault == 4) memory[0x480d5e] = 50;
            writes = 0;
            assert(!apply(120) && writes == 0);
        }
    }
    unsigned retained_phases = 0;
    for (unsigned source = 90; source <= 120; source += 30) {
        uint32_t stale = source == 90 ? 0x3f2aaaab : 0x3f000000;
        for (unsigned copied = 0; copied < 2; copied++) {
            for (unsigned selection = 0; selection < 4; selection++) {
                unsigned selected = selected_rates[selection];
                unsigned actual = selected ? selected : 60;
                for (unsigned phase = 60; phase < source; phase++) {
                    set_tuple(60, copied ? stale : 0x3f800000);
                    store_u32(0x30a420, stale);
                    memory[0x48e613] = copied;
                    memory[0x85ceae] = phase;
                    memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(source);
                    writes = 0;
                    assert(doa3_fps_ready_verified(read_memory, NULL) && writes == 0);
                    assert(apply(selected));
                    assert(memory[0x2fd55c] == actual && memory[0x480d5e] == actual);
                    assert(memory[0x85ceae] == phase * actual / source);
                    assert(memory[0x85ceae] < actual);
                    assert(doa3_fps_u32(memory + 0x2fd558) ==
                           (actual == 60 ? 0x3f800000 : actual == 90 ? 0x3f2aaaab : 0x3f000000));
                    assert(doa3_fps_u32(memory + 0x30a420) == doa3_fps_u32(memory + 0x2fd558));
                    assert(memory[0x3393bf] == doa3_dash_window(actual));
                    retained_phases++;
                }
            }
        }
        /* A phase alone cannot identify patch ownership or special speed. */
        for (unsigned fault = 0; fault < 6; fault++) {
            set_tuple(60, stale);
            memory[0x48e613] = 1;
            memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(source);
            memory[0x85ceae] = source - 1;
            if (fault == 0) memory[0x3393bf] = memory[0x3393cb] = 16;
            if (fault == 1) memory[0x3393cb] = 16;
            if (fault == 2) store_u32(0x30a420, 0x3e800000);
            if (fault == 3) memory[0x85ceae] = source;
            if (fault == 4) memory[0x480d5e] = 50;
            if (fault == 5) store_u32(0x2fd558, 0x3e800000);
            writes = 0;
            assert(!apply(0) && writes == 0);
        }
    }
    printf("PASS %u retained high-rate phases and12 ownership refusals\n", retained_phases);
    printf("PASS %u owned scene-reset transitions and10 provenance controls\n", recovered);
    unsigned normal_requests = 0;
    for (unsigned from = 90; from <= 120; from += 30) {
        for (unsigned phase = 0; phase < from; phase++) {
            for (unsigned target = 0; target < 4; target++) {
                set_tuple(from, from == 90 ? 0x3f2aaaab : 0x3f000000);
                memory[0x85ceae] = phase;
                store_u32(0x30a420, 0x3f800000);
                before = writes;
                assert(doa3_fps_ready_verified(read_memory, NULL) && writes == before);
                assert(doa3_fps_u32(memory + 0x30a420) == 0x3f800000);
                unsigned next_rate = modes[target] ? modes[target] : 60;
                uint32_t next_step = next_rate == 60 ? 0x3f800000 :
                                     next_rate == 90 ? 0x3f2aaaab : 0x3f000000;
                assert(apply(modes[target]));
                assert(memory[0x2fd55c] == next_rate && memory[0x480d5e] == next_rate);
                assert(memory[0x48e613] == (next_rate != 60));
                assert(doa3_fps_u32(memory + 0x2fd558) == next_step);
                assert(doa3_fps_u32(memory + 0x30a420) == next_step);
                assert(memory[0x85ceae] == phase * next_rate / from);
                /* Reasserting the selected high mode repairs just desired;
                 * no timer/rate/flag writes or second phase rescale. */
                if (next_rate == from) assert(writes == before + 1);
                before = writes;
                assert(apply(modes[target]) && writes == before);
                normal_requests++;
            }
        }
    }
    const uint32_t special[] = {0, 0x3e800000, 0x3f000001, 0x3f99999a, 0x7fc00000};
    for (unsigned i = 0; i < sizeof(special) / sizeof(special[0]); i++) {
        set_tuple(90, 0x3f2aaaab);
        memory[0x85ceae] = 89;
        store_u32(0x30a420, special[i]);
        before = writes;
        assert(!doa3_fps_ready_verified(read_memory, NULL) && writes == before);
        assert(!apply(90));
        assert(doa3_fps_u32(memory + 0x30a420) == special[i]);
        assert(memory[0x2fd55c] == 60 && memory[0x480d5e] == 60);
        assert(memory[0x85ceae] == 59 && memory[0x48e613] == 0);
    }
    /* Exact two data operands only; native/PAL frames themselves are not
     * aged differently and ordinary input edges remain one-poll events. */
    assert(doa3_dash_window(0) == 16 && doa3_dash_window(60) == 16);
    assert((5 * doa3_dash_window(90) + 3) / 6 == 24);
    assert((5 * doa3_dash_window(120) + 3) / 6 == 32);
    set_tuple(120, 0x3f000000);
    memory[0x3393bf] = memory[0x3393cb] = 16;
    before = writes;
    assert(apply(120) && writes == before + 2);
    assert(memory[0x3393bf] == 38 && memory[0x3393cb] == 38);
    for (unsigned field = 0; field < 2; field++) {
        set_tuple(60, 0x3f800000);
        memory[field ? 0x3393cb : 0x3393bf] = 17;
        before = writes;
        assert(!apply(120) && writes == before);
    }
    set_tuple(60, 0x3f800000);
    memory[0x3393bf] = 29;
    before = writes;
    assert(!apply(120) && writes == before);
    printf("PASS exact dash operand inverse-PAL windows, old-save normalization and malformed refusals\n");
    printf("PASS %u exact normal-speed requests including userOFF and special-speed preservation\n", normal_requests);
    printf("PASS %u exact elapsed-phase conversions plus observed119/120 repair and malformed refusals\n", phases);
    printf("PASS %u mode/read controls plus fingerprint, special-state and unwind checks\n", checks);
    if (argc == 2) {
        load_private_xbe(argv[1]);
        assert(doa3_fps_supported(read_memory, NULL));
        for (unsigned rate = 60; rate <= 120; rate += 30) {
            memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(rate);
            assert(doa3_fps_supported(read_memory, NULL));
        }
        memory[0x3393bf] = memory[0x3393cb] = 16;
        set_tuple(60, 0x3f800000);
        assert(doa3_fps_apply(read_memory, write_memory, NULL, 120));
        assert(doa3_fps_apply(read_memory, write_memory, NULL, 0));
        const struct { uint32_t address, size; } spans[] = {
            {0x10000, 4}, {0x10104, 32}, {0x10178, 12},
            {0x9e552, 74}, {0x164fef, 63}, {0x9e6dc, 58}, {0x7170d, 35}, {0x71cb0, 17},
            {0x794fe, 47}, {0x79c8e, 78}, {0x79ce0, 49}, {0x79bde, 23},
            {0x70a9e, 59}, {0x84484, 118}, {0xa06d0, 20}, {0xb90e0, 75}, {0x9dda0, 6}, {0x9dd5f, 35},
            {0x9e1a7, 59}, {0x9e24e, 49}, {0x9e340, 59},
            {0x339c6c, 4}, {0x339c90, 4}, {0x3393b8, 23},
            {0x28566, 14}, {0x34d2b, 14}, {0x203560, 4},
            {0x43cb4, 59}, {0x42a90, 62}, {0x42b56, 115}, {0x42bc7, 96}, {0x42c99, 65},
            {0x1048a0, 136}, {0x105340, 128}, {0x1053c0, 41},
            {0xda770, 128}, {0xda7f0, 18}, {0x105b20, 46},
            {0x3a1220, 72}, {0x3a140c, 12}, {0x3a1268, 96},
            {0x137810, 126}, {0x137976, 79}, {0x137b70, 92}, {0x133560, 126},
        };
        unsigned mutations = 0;
        for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
            for (unsigned j = 0; j < spans[i].size; j++) {
                uint32_t address = spans[i].address + j;
                memory[address] ^= 1;
                before = writes;
                assert(!doa3_fps_supported(read_memory, NULL));
                assert(!doa3_fps_apply(read_memory, write_memory, NULL, 120));
                assert(writes == before);
                memory[address] ^= 1;
                mutations++;
            }
        }
        assert(doa3_fps_supported(read_memory, NULL));
        printf("PASS private original USA build plus %u independently mutated guard bytes\n", mutations);
    }
    return 0;
}
