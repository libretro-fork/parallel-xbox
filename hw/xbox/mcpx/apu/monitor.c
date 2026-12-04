/*
 * QEMU MCPX Audio Processing Unit implementation
 *
 * Copyright (c) 2019-2025 Matt Borgerson
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

/*
 * The APU's output, to the libretro frontend.
 *
 * A lock-free single-producer, single-consumer queue, mirrored so both
 * ends see every byte contiguously: the producer writes the samples into
 * it in one pass (the volume applied as they go), and retro_run on the
 * frontend's thread hands the frontend a pointer into it, exactly one
 * video frame's worth (libretro_audio_read_begin/end), without copying.
 *
 * The emulator thread produces VP/GP/EP output while it advances guest time;
 * the frontend consumes exactly one video frame's worth after that turn.
 * An EP worker can own production during its job. CPU GP work may
 * overlap it, but queue operations wait for job completion before changing
 * producer ownership. The frame pull retires DSP work before reading; EP
 * bursts queue future samples, and do not need an extra delay allowance.
 */

#include "apu_int.h"
#include "dsp/gp_ep.h"
#include <retro_spsc.h>
#include "monitor.h"

#define LIBRETRO_APU_QUEUE_FRAMES 16384
#define FRAME_BYTES (apu_channels * sizeof(int16_t))
static unsigned apu_channels = 2;
static bool gp51_requested;

static retro_spsc_t apu_queue;
static bool apu_queue_ready;
static bool apu_queue_prepare_failed;
static retro_atomic_int_t aci_requested = RETRO_ATOMIC_INT_INITIALIZER(0);
static retro_atomic_int_t aci_active = RETRO_ATOMIC_INT_INITIALIZER(0);

/* Audio > Audio Volume, as standalone's curve: the gain the samples are
 * scaled by, in 1/65536 */
static retro_atomic_int_t apu_gain_q16 = RETRO_ATOMIC_INT_INITIALIZER(65536);
/* Engine frames already in the queue ahead of the engine: the EP's eight
 * go in at once (mcpx_apu_monitor_end_ahead), and the next seven frames'
 * output is skipped, whichever producer it comes from. The producer
 * side is the engine owner;
 * the queue's reset, with both stopped, clears it. */
static unsigned apu_ahead;

static void apu_queue_reset(void)
{
    /* MCPX_APU_MONITOR_PREROLL_FRAMES engine frames (monitor.h) */
    static const int16_t preroll[MCPX_APU_MONITOR_PREROLL_FRAMES *
                                 NUM_SAMPLES_PER_FRAME * 6];

    retro_spsc_clear(&apu_queue);
    apu_ahead = 0;
    retro_spsc_write(&apu_queue, preroll, MCPX_APU_MONITOR_PREROLL_FRAMES *
                     NUM_SAMPLES_PER_FRAME * FRAME_BYTES);
}

bool libretro_audio_configure_gp51(bool requested, bool native_channels)
{
    unsigned channels = requested && native_channels ? 6 : 2;
    if ((apu_queue_ready && channels != apu_channels) || apu_queue_prepare_failed) {
        /* Content is stopped; both owners have retired all queue lends. */
        retro_spsc_free(&apu_queue);
        apu_queue_ready = false;
        if (!retro_spsc_init_mirrored(&apu_queue,
                                      LIBRETRO_APU_QUEUE_FRAMES * channels * sizeof(int16_t))) {
            apu_queue_prepare_failed = true;
            return false;
        }
        apu_queue_prepare_failed = false;
        apu_queue_ready = true;
    }
    apu_channels = channels;
    gp51_requested = requested;
    if (requested) retro_atomic_store_release_int(&aci_active, MCPX_AUDIO_APU);
    if (apu_queue_ready) {
        apu_queue_reset();
    }
    return true;
}

bool libretro_audio_gp51_requested(void)
{
    return gp51_requested;
}

unsigned libretro_audio_channels(void)
{
    return apu_channels;
}

void libretro_audio_request_aci(MCPXAudioSource source)
{
    retro_atomic_store_release_int(&aci_requested, source);
}

MCPXAudioSource libretro_audio_aci_requested(void)
{
    return retro_atomic_load_acquire_int(&aci_requested);
}

MCPXAudioSource mcpx_apu_monitor_aci_active(void)
{
    return retro_atomic_load_acquire_int(&aci_active);
}

/* Caller has quiesced DSP ownership before changing the sole producer. The
 * frontend waits for the current engine turn and cannot hold a queue lend. */
void mcpx_apu_monitor_select_aci(MCPXAudioSource source)
{
    if (mcpx_apu_monitor_aci_active() == source) return;
    if (apu_queue_ready) apu_queue_reset();
    retro_atomic_store_release_int(&aci_active, source);
}

void libretro_audio_set_volume(float volume)
{
    float vu = pow(fmax(0.0, fmin(volume, 1.0)), M_E);
    retro_atomic_store_relaxed_int(&apu_gain_q16, (int)(vu * 65536.0f + 0.5f));
}

/* State commands run with the engine stopped and the frontend not reading. */
size_t mcpx_apu_monitor_save(int16_t *samples, size_t max, uint32_t *ahead)
{
    size_t frames = 0;

    *ahead = 0;
    if (apu_queue_ready) {
        frames = MIN(retro_spsc_read_avail(&apu_queue) / FRAME_BYTES, max);
        retro_spsc_peek(&apu_queue, samples, frames * FRAME_BYTES);
        *ahead = apu_ahead;
    }
    return frames;
}

void mcpx_apu_monitor_restore(const int16_t *samples, size_t frames,
                              uint32_t ahead)
{
    if (!apu_queue_ready) {
        return;
    }
    retro_spsc_clear(&apu_queue);
    retro_spsc_write(&apu_queue, samples, frames * FRAME_BYTES);
    apu_ahead = ahead;
}

/* Consumer, the frontend between engine turns: a contiguous pointer to
 * the produced samples. The retained preroll covers cadence phase (monitor.h). */
size_t libretro_audio_read_begin(const int16_t **samples)
{
    const void *p;

    if (!apu_queue_ready) {
        return 0;
    }
    size_t bytes = retro_spsc_read_begin(&apu_queue, &p);
    *samples = p;
    return bytes / FRAME_BYTES;
}

void libretro_audio_read_end(size_t frames)
{
    if (apu_queue_ready) {
        retro_spsc_read_end(&apu_queue, frames * FRAME_BYTES);
    }
}

/* The stopped engine owns the DSPs and the queue at reset/state boundaries. */
void libretro_audio_discard(void)
{
    if (apu_queue_ready) {
        apu_queue_reset();
    }
}

void mcpx_apu_monitor_init(MCPXAPUState *d, Error **errp)
{
    if (!apu_queue_ready) {
        if (!retro_spsc_init_mirrored(&apu_queue,
                                      LIBRETRO_APU_QUEUE_FRAMES * FRAME_BYTES)) {
            error_setg(errp, "no memory for the audio queue");
            return;
        }
        apu_queue_ready = true;
    }
    apu_queue_reset();
}

/* The device going away: the frontend's thread is not reading (the
 * content is closed), so the queue goes too; the next device makes one */
void mcpx_apu_monitor_finalize(MCPXAPUState *d)
{
    retro_atomic_store_release_int(&aci_active, 0);
    if (apu_queue_ready) {
        apu_queue_ready = false;
        retro_spsc_free(&apu_queue);
    }
}

/* The samples' room in the queue, or none: a frame the frontend has no
 * room for is dropped whole */
static int16_t *monitor_room(size_t frames)
{
    void *p;

    if (!apu_queue_ready || frames > LIBRETRO_APU_QUEUE_FRAMES ||
        retro_spsc_read_avail(&apu_queue) >
            (LIBRETRO_APU_QUEUE_FRAMES - frames) * FRAME_BYTES ||
        retro_spsc_write_avail(&apu_queue) < frames * FRAME_BYTES) {
        return NULL;
    }
    /* mirrored: the room is contiguous */
    if (retro_spsc_write_begin(&apu_queue, &p) < frames * FRAME_BYTES) {
        return NULL;
    }
    return p;
}

/* One engine frame already queued ahead: this frame's output is not */
static bool monitor_frame_ahead(void)
{
    if (apu_ahead) {
        apu_ahead--;
        return true;
    }
    return false;
}

/* An engine frame's room, written in place and committed with
 * mcpx_apu_monitor_end; none when it is queued ahead or has no room */
int16_t *mcpx_apu_monitor_begin(size_t frames)
{
    if (mcpx_apu_monitor_aci_active()) return NULL;
    if (monitor_frame_ahead()) {
        return NULL;
    }
    return monitor_room(frames);
}

/* Room for several engine frames at once, for a producer that writes
 * them in place (the EP's DMA: dsp/gp_ep.c); none when the queue is full */
int16_t *mcpx_apu_monitor_begin_ahead(size_t frames)
{
    if (gp51_requested) return NULL;
    if (mcpx_apu_monitor_aci_active()) return NULL;
    return monitor_room(frames);
}

int16_t *mcpx_apu_monitor_aci_begin(size_t frames)
{
    return !gp51_requested && mcpx_apu_monitor_aci_active() ? monitor_room(frames) : NULL;
}

void mcpx_apu_monitor_aci_end(int16_t *samples, size_t frames)
{
    const int32_t gain = retro_atomic_load_relaxed_int(&apu_gain_q16);
    if (gain != 65536) {
        for (size_t i = 0; i < frames * 2; i++)
            samples[i] = mcpx_apu_monitor_scale_s16(samples[i], gain);
    }
    /* ACI has its own source clock; it must not earn DSP engine-frame credit. */
    retro_spsc_write_end(&apu_queue, frames * FRAME_BYTES);
}

/* Those frames committed, the volume applied where they are: the first is
 * this engine frame's output, the rest the next frames' */
void mcpx_apu_monitor_end_ahead(int16_t *out, size_t frames)
{
    const int32_t gain = retro_atomic_load_relaxed_int(&apu_gain_q16);

    if (gain != 65536) {
        for (size_t i = 0; i < 2 * frames; i++) {
            out[i] = mcpx_apu_monitor_scale_s16(out[i], gain);
        }
    }
    retro_spsc_write_end(&apu_queue, frames * FRAME_BYTES);
    apu_ahead += frames / NUM_SAMPLES_PER_FRAME - 1;
}

/* Streaming blocks may arrive more than once in an engine tick. Each block
 * accounts for all its source frames; the caller consumes this tick exactly
 * once through the ordinary silence/ahead path after execution returns. */
void mcpx_apu_monitor_end_stream(int16_t *out, size_t frames)
{
    mcpx_apu_monitor_end_ahead(out, frames);
    apu_ahead++;
}

int32_t mcpx_apu_monitor_gain_q16(void)
{
    return retro_atomic_load_relaxed_int(&apu_gain_q16);
}

void mcpx_apu_monitor_end(size_t frames)
{
    retro_spsc_write_end(&apu_queue, frames * FRAME_BYTES);
}

static int16_t gp51_fold(int16_t front, int16_t center, int16_t back)
{
    /* RetroArch's Q15 stereo fold: center/rear -3 dB, LFE omitted. */
    int64_t value = (int64_t)front * 32768 +
                    ((int64_t)center + back) * 23170;
    value = (value + 16384) >> 15;
    return value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t)value;
}

void mcpx_apu_monitor_gp51(const uint32_t *planes)
{
    int16_t *out = mcpx_apu_monitor_begin(NUM_SAMPLES_PER_FRAME);
    if (!out) {
        return;
    }
    int32_t gain = mcpx_apu_monitor_gain_q16();
    for (unsigned i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
        if (apu_channels == 6) {
            for (unsigned channel = 0; channel < 6; channel++) {
                int16_t sample = (int16_t)(planes[channel * NUM_SAMPLES_PER_FRAME + i] >> 8);
                out[i * 6 + channel] = mcpx_apu_monitor_scale_s16(sample, gain);
            }
        } else {
            int16_t center = mcpx_apu_monitor_scale_s16(
                (int16_t)(planes[2 * NUM_SAMPLES_PER_FRAME + i] >> 8), gain);
            for (unsigned channel = 0; channel < 2; channel++) {
                int16_t front = (int16_t)(planes[channel * NUM_SAMPLES_PER_FRAME + i] >> 8);
                int16_t back = (int16_t)(planes[(4 + channel) * NUM_SAMPLES_PER_FRAME + i] >> 8);
                front = mcpx_apu_monitor_scale_s16(front, gain);
                back = mcpx_apu_monitor_scale_s16(back, gain);
                out[i * 2 + channel] = gp51_fold(front, center, back);
            }
        }
    }
    mcpx_apu_monitor_end(NUM_SAMPLES_PER_FRAME);
}

/* Producer: stereo frames of the VP monitor's mix (mix steps, sample.h) */
void mcpx_apu_monitor_push_mix(const int64_t (*samples)[2], size_t frames)
{
    const int32_t gain = retro_atomic_load_relaxed_int(&apu_gain_q16);
    int16_t *out = mcpx_apu_monitor_begin(frames);

    if (!out) {
        return;
    }
    for (size_t i = 0; i < 2 * frames; i++) {
        out[i] = mcpx_apu_monitor_convert_mix(((const int64_t *)samples)[i], gain);
    }
    retro_spsc_write_end(&apu_queue, frames * FRAME_BYTES);
}

/* Producer: a frame of silence */
void mcpx_apu_monitor_push_silence(void)
{
    int16_t *out = mcpx_apu_monitor_begin(NUM_SAMPLES_PER_FRAME);

    if (!out) {
        return;
    }
    memset(out, 0, NUM_SAMPLES_PER_FRAME * FRAME_BYTES);
    retro_spsc_write_end(&apu_queue, NUM_SAMPLES_PER_FRAME * FRAME_BYTES);
}

/* An engine frame with the engine stopped: silence, in order with the
 * frames before it, from the engine (the queue's one producer) */
void mcpx_apu_monitor_silence(MCPXAPUState *d)
{
    mcpx_apu_dsp_post_silence(d);
}
