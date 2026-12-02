/*
 * The APU's output queue to the frontend (monitor.c), as ui/libretro.c and
 * the tests see it. No QEMU headers: libretro/tests/test-audio-margin.c
 * includes it on its own.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_XBOX_MCPX_APU_MONITOR_H
#define HW_XBOX_MCPX_APU_MONITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The frame pull retires DSP ownership before reading the queue, so no
 * delayed engine frames need buffering here. EP bursts publish this frame
 * and the next seven, never eight frames of delayed output. Two engine
 * frames retain the cadence/phase margin, with one full frame to spare. */
#define MCPX_APU_MONITOR_FRAMES_IN_FLIGHT 0
#define MCPX_APU_MONITOR_PREROLL_FRAMES 2

/* Host volume only, after the guest's S16 output conversion. Gain is Q16
 * in [0, 65536]. Round symmetrically: shifting a signed product downward
 * biases attenuated negative samples, even for a zero-mean input. */
static inline int16_t mcpx_apu_monitor_scale_s16(int16_t sample, int32_t gain)
{
    int64_t product = (int64_t)sample * gain;
    return (int16_t)((product + (product < 0 ? -32768 : 32768)) / 65536);
}

/* The VP monitor's mix (mix steps, sample.h: full scale is 2^44) to a
 * 16-bit sample after the host gain in 1/65536: value = mix * gain / 2^45,
 * quantized once, rounded half away from zero, saturated. Exact in 64-bit
 * integers: the mix's magnitude is split at bit 29 so no product can
 * overflow. */
static inline int16_t mcpx_apu_monitor_convert_mix(int64_t mix, int32_t gain)
{
    uint64_t a, q;

    if (!gain || !mix) {
        return 0;
    }
    a = mix < 0 ? 0 - (uint64_t)mix : (uint64_t)mix;
    /* round(a * gain / 2^45) = (hi * gain + (lo * gain + 2^44) / 2^29)
     * / 2^16, both divisions floors */
    q = ((a >> 29) * (uint64_t)gain +
         (((a & ((1u << 29) - 1)) * (uint64_t)gain + ((uint64_t)1 << 44)) >> 29))
        >> 16;
    if (mix > 0) {
        return q >= 32767 ? 32767 : (int16_t)q;
    }
    return q >= 32768 ? -32768 : (int16_t)-(int32_t)q;
}

/* Called with content stopped, once per load. No format switch in gameplay. */
bool libretro_audio_configure_gp51(bool requested, bool native_channels);
bool libretro_audio_gp51_requested(void);
unsigned libretro_audio_channels(void);
void mcpx_apu_monitor_gp51(const uint32_t *planes);

/* Frontend publishes a request; the stopped/quiesced engine commits it. */
typedef enum {
    MCPX_AUDIO_APU,
    MCPX_AUDIO_AC97_PCM,
    MCPX_AUDIO_AC97_ANALOG,
} MCPXAudioSource;

void libretro_audio_request_aci(MCPXAudioSource source);
MCPXAudioSource libretro_audio_aci_requested(void);
MCPXAudioSource mcpx_apu_monitor_aci_active(void);
void mcpx_apu_monitor_select_aci(MCPXAudioSource source);
/* ACI timer borrows final queue storage only for this synchronous DMA call. */
int16_t *mcpx_apu_monitor_aci_begin(size_t frames);
void mcpx_apu_monitor_aci_end(int16_t *samples, size_t frames);
void libretro_audio_set_volume(float volume);
size_t libretro_audio_read_begin(const int16_t **samples);
void libretro_audio_read_end(size_t frames);
void libretro_audio_discard(void);

#endif
