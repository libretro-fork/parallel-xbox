/* Private USA timing experiment. No executable patches or host state. */
#ifndef XEMU_DOA3_FPS_H
#define XEMU_DOA3_FPS_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef bool (*Doa3Read)(void *, uint32_t, void *, unsigned);
/* write is infallible after all eight writable RAM ranges were reserved by caller. */
typedef void (*Doa3Write)(void *, uint32_t, const void *, unsigned);
/* FNV-1a is a compact build discriminator, not a cryptographic signature.
 * No copyrighted executable bytes are distributed in this helper. */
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

/* Common forward/back dash recipes return actions3/4. Opcode0 loads a
 * 16-tick timeout through1B6A0. Existing PAL conversion isfloor((5*n+3)/6),
 * so29/38 encode24/32 high-rate ticks: the same16/60-second interval. */
static uint8_t doa3_dash_window(unsigned fps)
{
    return fps == 90 ? 29 : fps == 120 ? 38 : 16;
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

static bool doa3_fps_supported(Doa3Read read, void *opaque)
{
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
        /* Battle phase dispatch/table, task loop, announcement60-yield wait,
         * and its final transition to interactive phase1. */
        {0x794fe, 47, UINT64_C(0x015815e3701d6d0f)},
        {0x79c8e, 78, UINT64_C(0x9096d3eec7d52af8)},
        {0x79ce0, 49, UINT64_C(0x59ebe324e3ce341f)},
        {0x79bde, 23, UINT64_C(0xa30588671e66019b)},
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
        if (!read(opaque, spans[i].address, bytes, spans[i].size) ||
            doa3_fps_fingerprint(bytes, spans[i].size) != spans[i].hash)
            return false;
    }
    return doa3_dash_recipes_supported(read, opaque);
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
static bool doa3_round_transition_verified(Doa3Read read, void *opaque, bool *active)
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

static bool doa3_fps_apply_verified(Doa3Read read, Doa3Write write, void *opaque,
                                    unsigned fps)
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
     * native tuple. Only our two matching movement operands establish ownership;
     * original16 saves and genuine unrelated special-speed requests stay opaque.
     * Accept both the pre-copyback and observed state3 post-copyback forms. */
    uint32_t owned_step = current[6][0] == 29 ? 0x3f2aaaab
                          : current[6][0] == 38 ? 0x3f000000 : 0;
    bool owned_scene_reset = old == 60 && timer_rate == 60 && owned_step &&
        desired == owned_step &&
        ((step == 0x3f800000 && current[4][0] == 0) ||
         (step == owned_step && current[4][0] == 1));
    /* The same scene write can replace the denominator but retain a final
     * high-rate subtick (observed98 after120 ->60). Only an out-of-native-range
     * phase and our matching operand pair prove its former domain. In-range
     * phases retain the native interpretation; arbitrary replay speeds do not
     * acquire ownership from a timer value alone. */
    unsigned owned_rate = current[6][0] == 29 ? 90 : current[6][0] == 38 ? 120 : 0;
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
    return true;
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
