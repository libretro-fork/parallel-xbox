/* SPDX-License-Identifier: GPL-2.0-or-later */
#define main dspdiff_main
#include "dsp-harness.inc"
#undef main
#include "qapi/error.h"
#include "qemu/error-report.h"
#include <retro_atomic.h>
#include <math.h>
#include "hw/xbox/mcpx/apu/apu_debug.h"
#include "hw/xbox/mcpx/apu/apu_regs.h"
#include "hw/xbox/mcpx/apu/sample.h"
#define NUM_SAMPLES_PER_FRAME 32
#define NUM_MIXBINS 32
#define CHECK(x)                               \
    do {                                       \
        if (!(x)) {                            \
            fprintf(stderr, "GP51: %s\n", #x); \
            exit(1);                           \
        }                                      \
    } while (0)
typedef struct MCPXAPUState {
    struct {
        DSPState *dsp;
        bool realtime;
    } gp;
    struct {
        uint32_t ep_rst, gp_rst;
    } dsp_state;
    struct {
        int point;
    } monitor;
} MCPXAPUState;
static bool ownership_gp_dma_guard, ownership_enabled, ownership_is_worker;
static retro_atomic_int_t ownership_ready, ownership_posted, ownership_done;
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d);
/* MONITOR */
static void mcpx_apu_dsp_post_silence(MCPXAPUState *d)
{
    (void)d;
    mcpx_apu_monitor_push_silence();
}
/* CALLER */
/* PROGRAM */
int error_vprintf(const char *fmt, va_list ap)
{
    return vfprintf(stderr, fmt, ap);
}
int error_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(stderr, fmt, ap);
    va_end(ap);
    return n;
}
void error_report(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}
static int16_t expected(unsigned frame, unsigned channel)
{
    const int base[6] = { -12000, 5000, 3000, 7000, -2000, 11000 };
    const int step[6] = { 3, -5, 7, -11, 13, -17 };
    return base[channel] + (frame % 32) * step[channel];
}
static int16_t fold(int front, int center, int back)
{
    int64_t value =
        (int64_t)front * 32768 + (int64_t)(center + back) * 23170 + 16384;
    value >>= 15;
    return value > 32767 ? 32767 : value < -32768 ? -32768 : value;
}
int main(void)
{
    for (unsigned jit = 0; jit < 2; jit++)
        for (unsigned native = 0; native < 2; native++) {
            Machine *m = calloc(1, sizeof(*m));
            DSPState *d = calloc(1, sizeof(*d));
            CHECK(m && d);
            d->is_gp = d->core.is_gp = true;
            d->dma.rw_opaque = m;
            d->dma.scratch_walk = scratch_walk;
            d->dma.fifo_walk = fifo_walk;
            if (jit)
                dsp_jit_init(d);
            else
                dsp_c_init(d);
            d->ops->reset(d);
            m->dsp = d;
            for (unsigned word = 0; word < sizeof(program) / sizeof(*program);
                 word++)
                dsp_write_memory(d, 'P', word, program[word]);
            MCPXAPUState device = { 0 };
            device.gp.dsp = d;
            device.gp.realtime = true;
            device.dsp_state.gp_rst = 3;
            device.monitor.point = MCPX_APU_DEBUG_MON_GP_SURROUND;
            CHECK(libretro_audio_configure_gp51(true, native));
            Error *err = NULL;
            mcpx_apu_monitor_init(&device, &err);
            CHECK(!err);
            const int16_t *p;
            size_t preroll = libretro_audio_read_begin(&p);
            CHECK(preroll == 64);
            libretro_audio_read_end(preroll);
            for (unsigned tick = 0; tick < 600; tick++) {
                dsp_run_gp(&device, NULL);
                CHECK(dsp_get_halt_requested(d));
                CHECK(libretro_audio_read_begin(&p) == 32);
                for (unsigned i = 0; i < 32; i++) {
                    if (native)
                        for (unsigned ch = 0; ch < 6; ch++)
                            CHECK(p[i * 6 + ch] == expected(i, ch));
                    else {
                        CHECK(p[i * 2] == fold(expected(i, 0), expected(i, 2),
                                               expected(i, 4)));
                        CHECK(p[i * 2 + 1] == fold(expected(i, 1),
                                                   expected(i, 2),
                                                   expected(i, 5)));
                    }
                }
                libretro_audio_read_end(32);
            }
            uint32_t loud[6 * 32];
            for (unsigned i = 0; i < 6 * 32; i++)
                loud[i] = 0x7fff00;
            retro_atomic_store_relaxed_int(&apu_gain_q16, 32768);
            mcpx_apu_monitor_gp51(loud);
            CHECK(libretro_audio_read_begin(&p) == 32);
            for (unsigned i = 0; i < 32 * libretro_audio_channels(); i++) {
                CHECK(p[i] == (native ? 16384 : 32767));
            }
            libretro_audio_read_end(32);
            retro_atomic_store_relaxed_int(&apu_gain_q16, 65536);
            CHECK(!mcpx_apu_monitor_begin_ahead(32));
            CHECK(!mcpx_apu_monitor_aci_begin(32));
            libretro_audio_set_volume(0);
            dsp_run_gp(&device, NULL);
            CHECK(libretro_audio_read_begin(&p) == 32);
            for (unsigned i = 0; i < 32 * libretro_audio_channels(); i++)
                CHECK(!p[i]);
            libretro_audio_read_end(32);
            libretro_audio_set_volume(1);
            mcpx_apu_monitor_finalize(&device);
            d->ops->finalize(d);
            free(d);
            free(m);
        }
    CHECK(libretro_audio_configure_gp51(false, false));
    puts("GP51_PASS real guest C/JIT programs, 76800 source frames, "
         "six-channel order and classic stereo fold");
    return 0;
}
