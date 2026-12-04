/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <retro_atomic.h>
#include <libretro.h>
#define NUM_SAMPLES_PER_FRAME 32
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define CHECK(x)                                       \
    do {                                               \
        if (!(x)) {                                    \
            fprintf(stderr, "GP51 present: %s\n", #x); \
            exit(1);                                   \
        }                                              \
    } while (0)
typedef struct MCPXAPUState {
    int unused;
} MCPXAPUState;
typedef struct Error {
    int unused;
} Error;
static void error_setg(Error **err, const char *text)
{
    (void)err;
    (void)text;
    abort();
}
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d);
#include <retro_spsc.h>
static bool fail_prepare;
static bool queue_prepare(retro_spsc_t *queue, size_t capacity)
{
    if (fail_prepare) { fail_prepare = false; return false; }
    return retro_spsc_init_mirrored(queue, capacity);
}
#define retro_spsc_init_mirrored queue_prepare
/* MONITOR */
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d)
{
    (void)d;
    mcpx_apu_monitor_push_silence();
}
#define LR_DSP_FENCE_FRAME 1
static void lr_dsp_ownership_fence(int reason)
{
    CHECK(reason == LR_DSP_FENCE_FRAME);
}
#include "ui/libretro-cadence.h"
static int32_t lr_audio_rem;
static unsigned accepted_fps;
unsigned libretro_doa3_accepted_fps(void)
{
    return accepted_fps;
}
static retro_audio_sample_batch_t audio_batch_cb;
static retro_audio_sample_batch_multi_int16_t audio_multi_cb;
/* PRESENT */
static size_t refuse, callbacks, accepted_real, total_real, expected_want;
static unsigned current_channels;
static int16_t pattern(size_t frame, unsigned channel)
{
    return (int16_t)((frame * 7 + channel * 1021) % 32768);
}
static size_t observe(const int16_t *samples, size_t frames, unsigned channels)
{
    CHECK(frames == expected_want && channels == current_channels);
    for (size_t frame = 0; frame < frames; frame++)
        for (unsigned ch = 0; ch < channels; ch++) {
            int16_t expected = accepted_real + frame < total_real ?
                                   pattern(accepted_real + frame, ch) :
                                   0;
            CHECK(samples[frame * channels + ch] == expected);
        }
    callbacks++;
    size_t take = refuse < frames ? frames - refuse : 0;
    accepted_real += MIN(take, total_real - accepted_real);
    return take;
}
static size_t stereo(const int16_t *samples, size_t frames)
{
    return observe(samples, frames, 2);
}
static size_t surround(const int16_t *samples, size_t frames, unsigned channels,
                       unsigned layout)
{
    CHECK(channels == 6 && layout == RETRO_AUDIO_LAYOUT_5_1);
    return observe(samples, frames, channels);
}
static int16_t data[16384 * 6];
static void prepare(unsigned channels, size_t real)
{
    CHECK(libretro_audio_configure_gp51(true, channels == 6));
    current_channels = channels;
    callbacks = accepted_real = 0;
    total_real = real;
    lr_audio_rem = 0;
    for (size_t i = 0; i < real; i++)
        for (unsigned ch = 0; ch < channels; ch++)
            data[i * channels + ch] = pattern(i, ch);
    mcpx_apu_monitor_restore(data, real, 0);
    audio_multi_cb = channels == 6 ? surround : NULL;
    audio_batch_cb = stereo;
}
int main(void)
{
    MCPXAPUState d = { 0 };
    Error *err = NULL;
    mcpx_apu_monitor_init(&d, &err);
    CHECK(!err);
    for (unsigned channels = 2; channels <= 6; channels += 4) {
        prepare(channels, 1500);
        refuse = 17;
        expected_want = 800;
        lr_present_audio(true);
        const int16_t *p;
        CHECK(libretro_audio_read_begin(&p) == 717);
        refuse = 0;
        expected_want = 801;
        lr_present_audio(true);
        CHECK(callbacks == 2 && accepted_real == 1500 &&
              !libretro_audio_read_begin(&p));
        prepare(channels, 30);
        refuse = 783;
        expected_want = 800;
        lr_present_audio(true);
        CHECK(accepted_real == 17 && libretro_audio_read_begin(&p) == 13);
        refuse = 801;
        expected_want = 801;
        lr_present_audio(true);
        CHECK(accepted_real == 17 && libretro_audio_read_begin(&p) == 13);
        refuse = 0;
        lr_present_audio(true);
        CHECK(callbacks == 3 && accepted_real == 30 &&
              !libretro_audio_read_begin(&p));
        prepare(channels, 16384);
        audio_multi_cb = NULL;
        audio_batch_cb = NULL;
        lr_present_audio(true);
        CHECK(libretro_audio_read_begin(&p) == 16384 && !callbacks);
        CHECK(!mcpx_apu_monitor_begin(
            32)); /* Refusal never grows queue capacity. */
    }
    for (unsigned channels = 2; channels <= 6; channels += 4) {
        for (accepted_fps = 60; accepted_fps <= 120; accepted_fps += 30) {
            prepare(channels, 2400);
            refuse = 0;
            for (unsigned i = 0; i < 3; ++i) {
                expected_want = (i + 1) * 48000 / accepted_fps - i * 48000 / accepted_fps;
                lr_present_audio(true);
            }
            CHECK(accepted_real == 3 * 48000 / accepted_fps);
        }
    }
    accepted_fps = 0;
    fail_prepare = true;
    CHECK(!libretro_audio_configure_gp51(true, false));
    CHECK(libretro_audio_configure_gp51(true, false));
    const int16_t *retry;
    CHECK(libretro_audio_read_begin(&retry) == 64);
    mcpx_apu_monitor_finalize(&d);
    CHECK(libretro_audio_configure_gp51(false, false));
    puts("GP51_PRESENT_PASS actual final SPSC/presentation, classic/6ch direct "
         "and padded short writes, total refusal and bounded pressure");
    return 0;
}
