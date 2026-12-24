/* Verified USA timing experiment: owned data/code operands, no host backup. */
#ifndef XEMU_DOA3_FPS_H
#define XEMU_DOA3_FPS_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef bool (*Doa3Read)(void *, uint32_t, void *, unsigned);
/* write is infallible after all eight writable RAM ranges were reserved by caller. */
typedef void (*Doa3Write)(void *, uint32_t, const void *, unsigned);
/* FNV-1a is a compact build discriminator, not a cryptographic signature.
 * Source guards retain fingerprints rather than copies of executable bodies. */
static uint64_t doa3_fps_fingerprint(const uint8_t *bytes, unsigned size)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static uint32_t doa3_fps_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

#include "xemu-doa3-wait.h"
#include "xemu-doa3-camera.h"
#include "xemu-doa3-mode4.h"
#include "xemu-doa3-ko.h"
#include "xemu-doa3-ambient.h"
#include "xemu-doa3-follow.h"
#include "xemu-doa3-select.h"
#include "xemu-doa3-cloth.h"

#include "xemu-doa3-wave.h"

#include "xemu-doa3-locomotion-code.h"
#include "xemu-doa3-command.h"
#include "xemu-doa3-locomotion.h"

/* Older saves carry29/38 in these two recipes. Recognize them for migration,
 * then restore the original16 because the common parser now scales all input
 * windows. The parser operands carry current rate ownership instead. */
static uint8_t doa3_dash_window(unsigned fps)
{
    (void)fps;
    return 16;
}

static bool doa3_dash_window_owned(unsigned value)
{
    return value == 16 || value == 29 || value == 38;
}

static bool doa3_dash_recipes_supported(Doa3Read read, void *opaque)
{
    uint8_t bytes[23];
    if (!read(opaque, 0x3393b8, bytes, sizeof(bytes)) ||
        !doa3_dash_window_owned(bytes[7]) || bytes[7] != bytes[19]) return false;
    /* Canonicalize only the two exact owned timeout operands. All opcodes,
     * direction masks and result IDs remain part of the guarded fingerprint. */
    bytes[7] = bytes[19] = 16;
    return doa3_fps_fingerprint(bytes, sizeof(bytes)) == UINT64_C(0x89140d159b9d7866);
}

/* Aquarium spline positions137810 use integer age / duration and advance
 * age once per draw. Scale the owned durations instead of skipping draws;
 * all source durations and initialization offsets scale exactly at90/120.
 * These are path clocks only: fin/bob animation remains a separate clock. */
typedef struct Doa3FishClock {
    unsigned rate;
    bool active[3];
    uint16_t age[3];
} Doa3FishClock;
static const uint32_t doa3_fish_age_address[3] = {0x8fa7e2, 0x8fa826, 0x8fa86a};
static uint32_t doa3_fish_duration(unsigned index, unsigned rate)
{
    static const unsigned duration[6] = {100, 180, 180, 180, 100, 0};
    return duration[index % 6] * (1u << (index / 6)) * rate / 60;
}
static bool doa3_fish_values(Doa3Read read, void *opaque, Doa3FishClock *clock)
{
    uint8_t bytes[72], initial[12];
    memset(clock, 0, sizeof(*clock));
    if (!read(opaque, 0x3a1220, bytes, sizeof(bytes)) ||
        !read(opaque, 0x3a140c, initial, sizeof(initial))) return false;
    static const unsigned prefill[3] = {0, 200, 500};
    for (unsigned rate = 60; rate <= 120; rate += 30) {
        bool match = true;
        for (unsigned i = 0; i < 18; i++)
            match &= doa3_fps_u32(bytes + i * 4) == doa3_fish_duration(i, rate);
        for (unsigned i = 0; i < 3; i++)
            match &= doa3_fps_u32(initial + i * 4) == prefill[i] * rate / 60;
        if (match) clock->rate = rate;
    }
    if (!clock->rate) return false;
    uint8_t area, stage;
    if (!read(opaque, 0x48e611, &area, 1) || area > 1 ||
        !read(opaque, 0x484d74 + area, &stage, 1)) return false;
    if (stage != 0x48) return true;
    for (unsigned i = 0; i < 3; i++) {
        uint8_t object[68];
        if (!read(opaque, 0x8fa7a8 + i * 68, object, sizeof(object)) || object[65] > 1)
            return false;
        clock->active[i] = object[65] != 0;
        if (!clock->active[i]) continue;
        uint32_t path = doa3_fps_u32(object);
        if (path < 0x3a1280 || path > 0x3a12a4 || (path - 0x3a1280) % 12) return false;
        unsigned table = path < 0x3a1298 ? 0 : path == 0x3a1298 ? 6 : 12;
        unsigned segment = object[56] | (unsigned)object[57] << 8;
        unsigned age = object[58] | (unsigned)object[59] << 8;
        if (segment >= 6 || age > doa3_fish_duration(table + segment, clock->rate)) return false;
        clock->age[i] = age;
    }
    return true;
}
static inline void doa3_fish_apply(Doa3Write write, void *opaque, unsigned fps,
                             const Doa3FishClock *clock)
{
    unsigned rate = fps == 90 || fps == 120 ? fps : 60;
    if (rate == clock->rate) return;
    uint8_t bytes[72];
    for (unsigned i = 0; i < 18; i++) {
        uint32_t value = doa3_fish_duration(i, rate);
        for (unsigned b = 0; b < 4; b++) bytes[i * 4 + b] = value >> (8 * b);
    }
    write(opaque, 0x3a1220, bytes, sizeof(bytes));
    static const unsigned prefill[3] = {0, 200, 500};
    for (unsigned i = 0; i < 3; i++) {
        uint32_t value = prefill[i] * rate / 60;
        for (unsigned b = 0; b < 4; b++) bytes[i * 4 + b] = value >> (8 * b);
    }
    write(opaque, 0x3a140c, bytes, 12);
    for (unsigned i = 0; i < 3; i++) {
        if (!clock->active[i]) continue;
        unsigned age = clock->age[i] * rate / clock->rate;
        uint8_t word[2] = {age, age >> 8};
        if (age != clock->age[i]) write(opaque, doa3_fish_age_address[i], word, 2);
    }
}

static bool doa3_fps_supported(Doa3Read read, void *opaque)
{
    if (!doa3_command_supported(read, opaque) || !doa3_wait_supported(read, opaque) ||
        !doa3_locomotion_supported(read, opaque) ||
        !doa3_mode4_supported(read, opaque) ||
        !doa3_ko_supported(read, opaque)) return false;
    static const struct {
        uint32_t address, value;
    } identity[] = {
        {0x10000, 0x48454258}, {0x10104, 0x00010000}, {0x10108, 0x00000a3c},
        {0x1010c, 0x00c21500}, {0x10110, 0x00000178}, {0x10114, 0x3bd9b3c1},
        {0x10118, 0x00010178}, {0x1011c, 0x0000000e}, {0x10120, 0x00010348},
        {0x10178, 0x000001d0}, {0x1017c, 0x3bdae28a}, {0x10180, 0x54430001},
        {0x339c6c, 0x003393c2}, {0x339c90, 0x003393ce},
    };
    static const struct {
        uint32_t address, size;
        uint64_t hash;
    } spans[] = {
        {0x70a9e, 59, UINT64_C(0xdfae3974b3c90c8f)},
        {0x84484, 118, UINT64_C(0x24a7df6c25f936f6)},
        {0xa06d0, 20, UINT64_C(0xeb4f4614e8491c71)},
        {0xb90e0, 75, UINT64_C(0xb243f72ee63423e8)},
        /* Aquarium descriptor ownership, spline interpolation/retirement,
         * initialization and reset consumers of the duration/prefill tables. */
        {0x3a1268, 96, UINT64_C(0xcd3ea85dd735686e)},
        {0x137810, 126, UINT64_C(0x202608ee9a5bab7d)},
        {0x137976, 79, UINT64_C(0x8a89fa55ef3ba759)},
        {0x137b70, 92, UINT64_C(0xdc96f7b29263eec2)},
        {0x133560, 126, UINT64_C(0x788419f38935f365)},
        /* Active water caller, integration and coefficient initialization. */
        {0x105340, 128, UINT64_C(0x98704d8681c257ac)},
        {0x1053c0, 41, UINT64_C(0xbc8affbc9da2b6f6)},
        {0xda770, 128, UINT64_C(0xe031bc05420b45d3)},
        {0xda7f0, 18, UINT64_C(0x610a398ce117be1b)},
        {0x105b20, 46, UINT64_C(0x8297657d1eea0f3d)},
        /* Battle phase dispatch/table, task loop, announcement60-yield wait,
         * and its final transition to interactive phase1. */
        {0x794fe, 47, UINT64_C(0x015815e3701d6d0f)},
        {0x79c8e, 78, UINT64_C(0x9096d3eec7d52af8)},
        {0x79ce0, 49, UINT64_C(0x59ebe324e3ce341f)},
        {0x79bde, 23, UINT64_C(0xa30588671e66019b)},
        {0x9e552, 74, UINT64_C(0xb3925a4f58d477be)},
        {0x164fef, 63, UINT64_C(0xaa4c4bfc110750f7)},
        {0x9e6dc, 58, UINT64_C(0x447bb66acf7c1596)},
        {0x7170d, 35, UINT64_C(0xafb56576323ef897)},
        {0x71cb0, 17, UINT64_C(0xc8b3eb89d6ffc161)},
        /* Mode4 entrance transition increments its own raw draw counter. */
        {0x33a0c, 96, UINT64_C(0x8f0f7b32c0e0e48e)},
        /* Sofdec getter, initialization, both starts, terminal path and stop. */
        {0x9dda0, 6, UINT64_C(0x7061f0175eae3f3a)},
        {0x9dd5f, 35, UINT64_C(0x5f5eb91fcd2a8e31)},
        {0x9e1a7, 59, UINT64_C(0x8c5b0edd81779277)},
        {0x9e24e, 49, UINT64_C(0xda416734e7383302)},
        {0x9e340, 59, UINT64_C(0x6d8fc2582731a88f)},
    };
    uint8_t bytes[128];
    for (unsigned i = 0; i < sizeof(identity) / sizeof(identity[0]); i++) {
        if (!read(opaque, identity[i].address, bytes, 4) ||
            doa3_fps_u32(bytes) != identity[i].value)
            return false;
    }
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        if (!read(opaque, spans[i].address, bytes, spans[i].size)) return false;
        doa3_wait_canonical(spans[i].address, bytes, spans[i].size);
        doa3_mode4_canonical(spans[i].address, bytes, spans[i].size);
        doa3_ko_canonical(spans[i].address, bytes, spans[i].size);
        if (doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash) return false;
    }
    Doa3FishClock fish;
    return doa3_dash_recipes_supported(read, opaque) && doa3_fish_values(read, opaque, &fish) &&
           doa3_camera_supported(read, opaque) && doa3_wave_supported(read, opaque) &&
           doa3_cloth_supported(read, opaque) && doa3_ambient_supported(read, opaque) &&
           doa3_follow_supported(read, opaque) && doa3_select_supported(read, opaque);
}

/* The actual game getter9DDA0 returns this movie-session flag. It is set
 * only after Sofdec construction/start and cleared on completion/stop/init.
 * No stream handle, scene number, audio flag or texture identity is guessed. */
static bool doa3_fmv_active_verified(Doa3Read read, void *opaque, bool *active)
{
    uint8_t bytes[4];
    *active = false;
    if (!read(opaque, 0x5e597c, bytes, sizeof(bytes))) return false;
    uint32_t value = doa3_fps_u32(bytes);
    if (value > 1) return false;
    *active = value != 0;
    return true;
}

/* 79C98 dispatches the battle task on a full32-bit phase0..6. Phase1
 * alone executes the interactive fight handler773F0. Get Ready phase0
 * queues its announcement then yields60 outer turns in79490; KO/winner/
 * replay and post-round phases also contain frame-counted task waits.
 * Those waits require native guest cadence, independent of frontend output.
 * Ignore stale phase storage outside battle state1; never infer a battle
 * from a character, timer, scene number or a nonzero phase byte alone. */
static inline bool doa3_round_transition_verified(Doa3Read read, void *opaque, bool *active)
{
    uint8_t bytes[4];
    *active = false;
    if (!read(opaque, 0x480b70, bytes, 1) || bytes[0] > 4) return false;
    if (bytes[0] != 1) return true;
    if (!read(opaque, 0x4a0474, bytes, 4)) return false;
    uint32_t phase = doa3_fps_u32(bytes);
    if (phase > 6) return false;
    *active = phase != 1;
    return true;
}

/* State 2 executes title/attract tasks with independent raw frame waits.
 * Scaling camera curves alone lets those waits terminate a half-finished
 * flyby, so the complete title sequence keeps native guest cadence. The
 * unrecognized entrance mode4 transitions retain native cadence. The verified
 * selector-zero Get Ready path has a separate exact-duration owner. */
static inline bool doa3_native_scene_verified(Doa3Read read, void *opaque,
                                               bool *active)
{
    uint8_t state;
    *active = false;
    if (!read(opaque, 0x480b70, &state, 1) || state > 4)
        return false;
    *active = state == 2;
    if (state != 1)
        return true;
    uint8_t bytes[4], flags[16];
    if (!read(opaque, 0x4a0474, bytes, 4) || doa3_fps_u32(bytes) > 6)
        return false;
    if (doa3_fps_u32(bytes) != 0)
        return true;
    if (!read(opaque, 0x3c7ed8, bytes, 4))
        return false;
    uint32_t index = doa3_fps_u32(bytes);
    if (index >= 5)
        return false;
    uint32_t camera = 0x3c29c0 + index * 0xcc0;
    if (!read(opaque, camera + 0xaf4, flags, sizeof(flags)) || flags[0] > 1)
        return false;
    if (!flags[0] || flags[3] != 4)
        return true;
    /* Unsupported mode4 entrances retain native cadence. The old script
     * pointer is not a mode4 clock owner and may differ in later rounds. */
    *active = true;
    uint32_t mode4_index; bool mode4_eligible=false;
    if (*active && !doa3_mode4_scene(read, opaque, &mode4_eligible, &mode4_index)) {
        *active=false; return false;
    }
    if (mode4_eligible) *active=false;
    return true;
}

/* Task 1 is the battle script. SwitchToFiber saves ESP at fiber+12.
 * Exactly these three callers suspend in yield(1), with the script's native
 * countdown in ESI (intro), game data (KO), or saved EBP (winner). */
static inline bool doa3_round_wait(Doa3Read read, void *opaque, unsigned fps, unsigned *delay)
{
    bool active;uint32_t ticks=0,argument=0,remaining=0;
    *delay=0; /* Compatibility output: host sleep mutation was removed. */
    return (fps==90||fps==120)&&
        doa3_wait_context(read,opaque,&active,&ticks,&argument,&remaining)&&
        active&&remaining>=1&&remaining<=300;
}

static bool doa3_fps_apply_verified_mode(Doa3Read read, Doa3Write write, void *opaque,
                                    unsigned fps, bool dispatch)
{
    const uint32_t address[8] = {0x2fd55c, 0x480d5e, 0x2fd558, 0x30a420, 0x48e613, 0x85ceae,
                                 0x3393bf, 0x3393cb};
    const unsigned size[8] = {1, 1, 4, 4, 1, 1, 1, 1};
    uint8_t current[8][4] = {{0}};
    uint32_t step, desired;
    if (fps != 0 && fps != 60 && fps != 90 && fps != 120)
        return false;
    for (unsigned i = 0; i < 8; i++)
        if (!read(opaque, address[i], current[i], size[i]))
            return false;
    /* Explicit little endian: shared CPU fixture also runs on AArch64. */
    step = (uint32_t)current[2][0] | (uint32_t)current[2][1] << 8 |
           (uint32_t)current[2][2] << 16 | (uint32_t)current[2][3] << 24;
    desired = (uint32_t)current[3][0] | (uint32_t)current[3][1] << 8 |
              (uint32_t)current[3][2] << 16 | (uint32_t)current[3][3] << 24;
    if (!doa3_dash_window_owned(current[6][0]) || current[6][0] != current[7][0])
        return false;
    unsigned command_rate = doa3_command_rate(read, opaque);
    if (!command_rate) return false;
    unsigned old = current[0][0];
    uint32_t old_step = old == 60    ? 0x3f800000
                        : old == 90  ? 0x3f2aaaab
                        : old == 120 ? 0x3f000000
                                     : 0;
    unsigned timer_rate = current[1][0];
    unsigned phase = current[5][0];
    bool complete = timer_rate == old;
    /* Observed scene transition: ordinary60/1 was restored but the round
     * timer retained our90/120 denominator. Its original domain is50/60.
     * Only this precise normal tuple admits a mismatched denominator. */
    bool scene_reset = old == 60 && step == 0x3f800000 && desired == step &&
                       current[4][0] == 0 && (timer_rate == 90 || timer_rate == 120);
    /* Scene setup can restore native rate/effective speed without clearing
     * desired speed. The task then copies our old desired step back into the
     * native tuple. A coherent command-parser marker or the earlier matching
     * recipe-only marker pair establishes ownership of the requested step.
     * Accept both the pre-copyback and observed state3 post-copyback forms. */
    unsigned owned_rate = command_rate != 60 ? command_rate :
                          current[6][0] == 29 ? 90 : current[6][0] == 38 ? 120 : 0;
    uint32_t owned_step = owned_rate == 90 ? 0x3f2aaaab
                          : owned_rate == 120 ? 0x3f000000 : 0;
    bool owned_scene_reset = old == 60 && timer_rate == 60 && owned_step &&
        desired == owned_step &&
        ((step == 0x3f800000 && current[4][0] == 0) ||
         (step == owned_step && current[4][0] == 1));
    /* The same scene write can replace the denominator but retain a final
     * high-rate subtick (observed98 after120 ->60). Only an out-of-native-range
     * phase and our verified parser/recipe marker prove its former domain. In-range
     * phases retain the native interpretation; arbitrary replay speeds do not
     * acquire ownership from a timer value alone. */
    if (owned_scene_reset && phase >= timer_rate && phase < owned_rate)
        timer_rate = owned_rate;
    if (!old_step || (!owned_scene_reset && step != old_step) ||
        (!complete && !scene_reset) || current[4][0] > 1 ||
        (old == 60 && current[4][0] != 0 && !owned_scene_reset) || phase >= timer_rate)
        return false;
    /* Original844A3..844C3 explicitly recognizes desired1.0 as ordinary
     * speed: it installs1.0, restores rate60 and clears fractional sampling.
     * A coherent tagged tuple with flag1 can intercept that normal request
     * without interpreting arbitrary nonunit slow-motion commands. */
    bool normal_request =
        old != 60 && complete && current[4][0] == 1 && desired == 0x3f800000;
    if (desired != step && !normal_request && !owned_scene_reset) {
        /* A scene changed its desired speed. Relinquish only recognizable
         * experiment fields; preserve its new desired value exactly. */
        if (old != 60) {
            static const uint8_t normal[4] = {0, 0, 0x80, 0x3f};
            uint8_t rate = 60;
            write(opaque, address[0], &rate, 1);
            write(opaque, address[1], &rate, 1);
            write(opaque, address[2], normal, 4);
            uint8_t fractional = 0;
            write(opaque, address[4], &fractional, 1);
            uint8_t scaled_phase = phase * 60 / timer_rate;
            write(opaque, address[5], &scaled_phase, 1);
            uint8_t native_window = 16;
            if (current[6][0] != native_window) {
                write(opaque, address[6], &native_window, 1);
                write(opaque, address[7], &native_window, 1);
            }
        }
        doa3_command_apply_mode(read, write, opaque, command_rate, 60, dispatch);
        return false;
    }
    if (!fps)
        fps = 60;
    uint32_t next = fps == 60 ? 0x3f800000 : fps == 90 ? 0x3f2aaaab : 0x3f000000;
    uint8_t encoded[4] = {next, next >> 8, next >> 16, next >> 24};
    uint8_t rate = fps;
    uint8_t fractional = fps != 60;
    uint8_t dash_window = doa3_dash_window(fps);
    if (old == fps && timer_rate == fps && !owned_scene_reset) {
        if (normal_request)
            write(opaque, address[3], encoded, 4);
        /* Also repair older private experiment saves which set the rate/step
         * without enabling the ordinary fractional pose evaluator. */
        if (current[4][0] != fractional)
            write(opaque, address[4], &fractional, 1);
        if (current[6][0] != dash_window) {
            write(opaque, address[6], &dash_window, 1);
            write(opaque, address[7], &dash_window, 1);
        }
        doa3_command_apply_mode(read, write, opaque, command_rate, fps, dispatch);
        return true;
    }
    write(opaque, address[0], &rate, 1);
    write(opaque, address[1], &rate, 1);
    write(opaque, address[2], encoded, 4);
    write(opaque, address[3], encoded, 4);
    /* Original84484 sets this whenever desired step differs from1.0;92EB0
     * otherwise rounds the animation sample and repeats half-rate poses. */
    write(opaque, address[4], &fractional, 1);
    /* B90E0 increments elapsed subsecond ticks, then resets at denominator.
     * Floor preserves elapsed fraction within one new tick and never produces
     * an out-of-range phase or changes the displayed whole-second counter. */
    uint8_t scaled_phase = phase * fps / timer_rate;
    write(opaque, address[5], &scaled_phase, 1);
    if (current[6][0] != dash_window) {
        write(opaque, address[6], &dash_window, 1);
        write(opaque, address[7], &dash_window, 1);
    }
    doa3_command_apply_mode(read, write, opaque, command_rate, fps, dispatch);
    return true;
}
static bool doa3_fps_apply_verified(Doa3Read read, Doa3Write write, void *opaque,
                                     unsigned fps)
{
    return doa3_fps_apply_verified_mode(read, write, opaque, fps, false);
}
static void doa3_fps_discard_write(void *opaque, uint32_t address, const void *data,
                                   unsigned size)
{
    (void)opaque;
    (void)address;
    (void)data;
    (void)size;
}

static inline bool doa3_fps_ready_verified(Doa3Read read, void *opaque)
{
    return doa3_fps_apply_verified(read, doa3_fps_discard_write, opaque, 60);
}

static inline bool doa3_fps_apply(Doa3Read read, Doa3Write write, void *opaque, unsigned fps)
{
    return doa3_fps_supported(read, opaque) &&
           doa3_fps_apply_verified(read, write, opaque, fps);
}
#endif
