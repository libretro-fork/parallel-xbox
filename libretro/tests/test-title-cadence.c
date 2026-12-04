/* SPDX-License-Identifier: GPL-2.0-or-later */
static void libretro_instruction_clock_set_fps(unsigned fps) { (void)fps; }
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ui/libretro-cadence.h"
#define RETRO_API
#include "libretro-common/include/libretro.h"
#define LRLOG_INFO(...) ((void)0)
#define LRLOG_WARN(...) ((void)0)
#define MIN(a, b) ((a) < (b) ? (a) : (b))
typedef int retro_atomic_int_t;
#define retro_atomic_load_acquire_int(p) (*(p))
#define retro_atomic_load_relaxed_int(p) (*(p))
#define retro_atomic_store_release_int(p, v) (*(p) = (v))
#define retro_atomic_fetch_add_int(p, v) (*(p) += (v))
#define retro_atomic_thread_fence_seq_cst() ((void)0)
typedef int QEMUTimer;
typedef int QemuConsole;
typedef struct CPUState CPUState;
typedef struct CPUClass { uint64_t (*get_pc)(CPUState *); } CPUClass;
typedef struct CPUBreakpoint { uint64_t pc; unsigned flags; } CPUBreakpoint;
#define XEMU_DOA3_CHECKPOINT_PC 0xa0736u
#define EXCP_INTERRUPT 0x10000
#define g_assert assert
struct CPUState {
    CPUClass *cc;
    int exit_request;
    bool stop;
};
static uint64_t fixture_pc(CPUState *c) { return 0; }
static CPUClass cpu_class = {fixture_pc};
static CPUState cpu = {.cc=&cpu_class};
static CPUState *first_cpu = &cpu;
static QemuConsole console;
static int64_t virtual_now, service_now, last_vblank;
static unsigned request, env_calls, prepare_calls, vblanks, finishes,
    title_polls;
static unsigned declared_max_width, declared_max_height, opt_surface_scale;
static int guest_title_id = 1;
static bool env_accept = true, guard = true, bql, lr_quiet, running = true;
static uint64_t lr_gpu_completed_at_slice;
#define LR_DSP_FENCE_FRAME 7
#define QEMU_CLOCK_VIRTUAL 0
#define QEMU_TIMER_ATTR_ALL 0
static int doa3_supported = 1;
/* Ninja Gaiden Black's rate is another title's: not this fixture's. */
static int ngb_supported;
static unsigned xemu_ngb_fps_adopt(unsigned desired) { return desired; }



static bool runstate_is_running(void)
{
    return running;
}
static QemuConsole *nv2a_get_vga_console(void)
{
    return &console;
}
/* (the Patch Manager's watch of a loaded XBE's entry point: xbe-runtime.c) */
static unsigned runtime_frames;
static void xemu_xbe_runtime_frame(CPUState *cpu) { (void)cpu; runtime_frames++; }
static void qemu_libretro_handle_requests(void)
{
}
static void main_loop_wait(bool nonblocking)
{
    assert(nonblocking);
}
static void qemu_clock_run_timers(int clock)
{
    assert(clock == 0);
}
static int64_t qemu_clock_get_ns(int clock)
{
    assert(clock == 0);
    return virtual_now;
}
static void timer_mod_ns(QEMUTimer *timer, int64_t target)
{
    assert(target > virtual_now);
}
static void lr_dsp_ownership_fence(unsigned reason)
{
    assert(reason == 7);
}
static void graphic_hw_update(QemuConsole *con)
{
    assert(bql && con == &console);
    vblanks++;
    last_vblank = virtual_now;
}
static int64_t qemu_clock_deadline_ns_all(int clock, int attr)
{
    return -1;
}
static bool lr_vcpu_runnable(CPUState *c)
{
    return true;
}
static bool cpu_work_list_empty(CPUState *c)
{
    return true;
}
static uint64_t nv2a_libretro_guest_completed(void)
{
    return 0;
}
static int lr_vcpu_run_slice(CPUState *c, int64_t until)
{
    assert(until > 0);
    virtual_now += until;
    return 0;
}
static void lr_idle_wait(CPUState *c, int64_t now, int64_t until)
{
    assert(!"unexpected idle");
}
static void lr_finish_frame(void)
{
    finishes++;
}
static void poll_guest_title(void)
{
    title_polls++;
}
static void xemu_max_geometry(unsigned scale, unsigned *w, unsigned *h)
{
    *w = 640;
    *h = 480;
}
static bool wants_widescreen(void)
{
    return false;
}
static bool environ_cb(unsigned cmd, void *data)
{
    assert(!bql && cmd == RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO);
    struct retro_system_av_info *av = data;
    assert(av->timing.sample_rate == 48000);
    env_calls++;
    return env_accept;
}
static unsigned libretro_doa3_requested_fps(void)
{
    assert(!bql);
    return request;
}
static bool round_transition, throw_camera;
static bool follow_guard = true;

static bool title_playing, title_readable = true;
static bool select_guard = true;


static void g_libretro_advance_time_ns(int64_t delta)
{
    assert(delta > 0);
    service_now += delta;
}
static bool doa3_clock_recover;
static CPUBreakpoint doa3_checkpoint;
static CPUState *doa3_checkpoint_cpu;
static int doa3_reset_pending;
static bool movie_playing;
static bool xemu_doa3_get_fmv_active(bool *active)
{
    *active = movie_playing;
    return true;
}
static bool xemu_doa3_get_round_transition(bool *active)
{
    *active = round_transition;
    return true;
}
static bool xemu_doa3_get_native_scene(bool *active)
{
    *active = title_playing;
    return title_readable;
}
static bool xemu_doa3_plan_round_wait(unsigned fps, unsigned *delay)
{
    assert(bql);
    *delay = 2;
    return true;
}
static bool xemu_doa3_get_timed_camera(bool *active)
{
    *active = throw_camera;
    return true;
}
#define retro_atomic_store_relaxed_int(p, v) (*(p) = (v))
static void invalidate_doa3_patch(void)
{

}
typedef enum XemuDoa3AdoptionStatus { XEMU_DOA3_ADOPTION_CLEAN, XEMU_DOA3_ADOPTION_DIRTY, XEMU_DOA3_ADOPTION_REFUSED } XemuDoa3AdoptionStatus;
/* This fixture exercises clean timing grids. Pending adoption and refusals
 * are checked by test-doa3-checkpoint-owner against these production helpers. */
static XemuDoa3AdoptionStatus xemu_doa3_probe_adoption(unsigned fps, unsigned *out)
{
    assert(bql); prepare_calls++;
    *out=guard && follow_guard && select_guard ? fps : 0;
    return XEMU_DOA3_ADOPTION_CLEAN;
}
static bool xemu_doa3_adopt_transaction(unsigned fps,unsigned *out) { assert(!"unexpected dirty owner"); return false; }
static bool xemu_doa3_classify_domain(unsigned *out) { *out=60;return true; }
static bool xemu_doa3_checkpoint_valid(void) { return false; }
static void cpu_breakpoint_insert_host(CPUState *cpu,uint64_t pc,CPUBreakpoint *bp) { assert(!"unexpected dirty owner"); }
static void cpu_breakpoint_remove_by_ref(CPUState *cpu,CPUBreakpoint *bp) { bp->flags=0; }
/* GLOBALS */
/* FUNCTIONS */
static uint64_t expected_ns9, expected_samples15, callbacks, oracle_vblanks;
static void callback(void)
{
    lr_update_cadence();
    unsigned fps = libretro_doa3_accepted_fps();
    int64_t before = virtual_now;
    unsigned expected_guest = request == fps && guard && follow_guard && select_guard &&
        doa3_supported && !movie_playing && !title_playing && title_readable &&
        !(request == 90 && throw_camera) ? request : 0;
    int64_t first_deadline = lr_vblank_next_vt;
    int32_t first_rem = lr_vblank_rem;

    bql = true;
    lr_run_frame();
    bql = false;
    LRFrameCadence cadence = lr_cadence(fps);
    /* The frame accumulator preserves its fraction through mode transitions. */
    assert(virtual_now - before == cadence.ns9 / 9 ||
           virtual_now - before == cadence.ns9 / 9 + 1);
    expected_ns9 += cadence.ns9;
    lr_advance_service_clock();
    assert(service_now == (int64_t)(expected_ns9 / 9));
    expected_samples15 += cadence.samples15;
    int samples = lr_audio_frames_this_run();
    static uint64_t sample_sum;
    sample_sum += samples;
    assert(sample_sum == expected_samples15 / 15);
    assert(finishes == ++callbacks);
    assert(last_vblank <= virtual_now && lr_vblank_next_vt > virtual_now);
    /* Count exact rational deadlines from the retained old first deadline.
     * Subsequent intervals use the new grid; changing rate does not create
     * a new first deadline at this arbitrary observation point. */
    int64_t step9 = lr_cadence(expected_guest).ns9;
    if (!first_deadline) {
        if (fps == expected_guest) {
            first_deadline = virtual_now - LR_VBLANK_LEAD_NS;
            first_rem = lr_frame_rem;
        } else {
            first_deadline = before + step9 / 9 - LR_VBLANK_LEAD_NS;
            first_rem = step9 % 9;
        }
    }
    if (virtual_now >= first_deadline) {
        int64_t intervals = ((virtual_now - first_deadline + 1) * 9 - 1 - first_rem) / step9;
        oracle_vblanks += 1 + intervals;
        assert(last_vblank == first_deadline + (first_rem + intervals * step9) / 9);
        assert(lr_vblank_next_vt == first_deadline + (first_rem + (intervals + 1) * step9) / 9);
        assert(lr_vblank_rem == (first_rem + (intervals + 1) * step9) % 9);
    } else {
        assert(lr_vblank_next_vt == first_deadline && lr_vblank_rem == first_rem);
    }
    assert(vblanks == oracle_vblanks);

    assert(libretro_doa3_effective_fps() ==
           (request == fps && guard && follow_guard && select_guard && doa3_supported && !movie_playing &&
                    !title_playing && title_readable &&
                    !(request == 90 && throw_camera) ?
                request :
                0));

}
static void mode(unsigned fps)
{
    request = fps;
    libretro_doa3_invalidate_cadence();
}
static void states(void)
{
    const unsigned modes[] = { 0, 60, 90, 120 };
    for (unsigned m = 0; m < 4; m++)
        for (int n = 0; n < 9; n++)
            for (int a = 0; a < 15; a++) {
                LRFrameState s = { 0 };
                s.end_vt = 1000000000;
                s.run_fps = modes[m];
                s.guest_fps = modes[m];
                s.frame_rem9 = n;
                s.audio_rem15 = a;
                s.vblank_rem9 = (n + 1) % 9;
                s.vblank_next_vt = s.end_vt + 100;
                assert(lr_frame_pre_load(&s) == 0 && !s.cadence_loaded);
                assert(lr_frame_cadence_post_load(&s, 1) == 0 &&
                       s.cadence_loaded);
                assert(lr_frame_post_load(&s, 1) == 0);
                assert(lr_frame_rem == n && lr_audio_rem == a &&
                       lr_vblank_next_vt == s.vblank_next_vt &&
                       lr_frame_grid_fps == modes[m]);
            }
    /* Legacy decoding over active high-rate state clears optional state. */
    for (int n = 0; n < 3; n++)
        for (int a = 0; a < 5; a++) {
            LRFrameState s = { .end_vt = 1000000000,
                               .frame_rem = n,
                               .audio_rem = a,
                               .cadence_loaded = true };
            lr_frame_pre_load(&s);
            assert(!s.cadence_loaded);
            assert(lr_frame_post_load(&s, 1) == 0);
            assert(!lr_frame_grid_fps && !lr_guest_grid_fps &&
                   !libretro_doa3_effective_fps());
            assert(lr_frame_rem == n * 3 && lr_audio_rem == a * 3);
            lr_frame_pre_save(NULL);
            assert(!lr_frame_cadence_needed(&lr_frame_state));
        }
    LRFrameState bad = { .run_fps = 119 };
    assert(lr_frame_cadence_post_load(&bad, 1) == -EINVAL);
    bad = (LRFrameState){ .run_fps = 120, .guest_fps = 90 };
    assert(lr_frame_cadence_post_load(&bad, 1) == -EINVAL);
    assert(lr_frame_cadence_post_load(&bad, 2) == 0);
    bad = (LRFrameState){ .audio_rem15 = 15 };
    assert(lr_frame_cadence_post_load(&bad, 1) == -EINVAL);
    bad = (LRFrameState){ .vblank_rem9 = -1 };
    assert(lr_frame_cadence_post_load(&bad, 1) == -EINVAL);
    bad = (LRFrameState){ .end_vt = INT64_MAX };
    assert(lr_frame_post_load(&bad, 1) == -EINVAL);
}
int main(void)
{
    const unsigned modes[] = { 0, 60, 90, 120, 90, 60, 0, 120, 0 };
    for (unsigned m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
        mode(modes[m]);
        unsigned old = vblanks;
        for (unsigned n = 0; n < 1200; n++)
            callback();
        assert(vblanks == oracle_vblanks && vblanks >= old + 1199 && vblanks <= old + 1201);
        assert(libretro_guest_vblank_interval_ns() ==
               (modes[m] ? lr_cadence(modes[m]).ns9 / 9 : 16666666));
    }
    /* Refusal is coalesced, never accelerates a native callback into 120 Hz. */
    env_accept = false;
    mode(120);
    unsigned attempts = env_calls;
    for (unsigned n = 0; n < 100; n++) {
        callback();
    }
    assert(env_calls == attempts + 1 && !libretro_doa3_accepted_fps());
    mode(0);
    callback();
    request = 120;
    callback();
    assert(env_calls == attempts + 2);
    env_accept = true;
    mode(120);
    callback();
    assert(libretro_doa3_accepted_fps() == 120);
    /* A rejected switch or title exit retains 120 callbacks, native guest
     * vblank. */
    env_accept = false;
    mode(90);
    unsigned old = vblanks;
    int64_t start = virtual_now;
    for (unsigned n = 0; n < 1200; n++)
        callback();
    int64_t duration = virtual_now - start;
    unsigned expected =
        (unsigned)(((duration + LR_VBLANK_LEAD_NS + 1) * 9 - 1) /
                   lr_cadence(0).ns9);
    assert(vblanks == oracle_vblanks && vblanks - old + 1 >= expected && vblanks - old <= expected + 1 && libretro_doa3_accepted_fps() == 120 &&
           !libretro_doa3_effective_fps());
    request = 0;
    guest_title_id++;
    callback();
    assert(!libretro_doa3_effective_fps() &&
           libretro_doa3_accepted_fps() == 120);
    env_accept = true;
    mode(120);
    guard = false;
    callback();
    assert(!libretro_doa3_effective_fps());
    guard = true;
    callback();
    assert(libretro_doa3_effective_fps() == 120);
    select_guard = false;
    callback();
    assert(!libretro_doa3_effective_fps());
    select_guard = true;
    callback();
    assert(libretro_doa3_effective_fps() == 120);
    unsigned av_calls_before_movie = env_calls;
    movie_playing = true;
    unsigned movie_vblanks = vblanks;
    for (unsigned n = 0; n < 120; n++) {
        callback();
        assert(libretro_doa3_accepted_fps() == 120);
        assert(!libretro_doa3_effective_fps());
    }
    assert(vblanks == oracle_vblanks && vblanks - movie_vblanks >= 59 && vblanks - movie_vblanks <= 61);
    movie_playing = false;
    callback();
    assert(libretro_doa3_effective_fps() == 120);
    assert(env_calls == av_calls_before_movie);
    follow_guard = false;
    callback();
    assert(!libretro_doa3_effective_fps());
    follow_guard = true;
    callback();
    assert(libretro_doa3_effective_fps() == 120);
    title_playing = true;
    unsigned title_vblanks = vblanks;
    for (unsigned i = 0; i < 120; i++)
        callback();
    assert(vblanks == oracle_vblanks && vblanks - title_vblanks >= 59 && vblanks - title_vblanks <= 61);
    title_playing = false;
    callback();
    assert(libretro_doa3_effective_fps() == 120);
    title_readable = false;
    callback();
    assert(!libretro_doa3_effective_fps());
    title_readable = true;
    callback();
    assert(libretro_doa3_effective_fps() == 120);
    round_transition = true;
    for (unsigned i = 0; i < 120; i++) {
        callback();
    }
    round_transition = false;
    request = 90;
    throw_camera = true;
    unsigned before_throw = vblanks;
    for (unsigned i = 0; i < 90; i++) {
        callback();
        assert(libretro_doa3_effective_fps() == 0);
    }
    assert(vblanks == oracle_vblanks && vblanks - before_throw >= 59 && vblanks - before_throw <= 61);
    throw_camera = false;
    callback();
    assert(libretro_doa3_effective_fps() == 90);

    states();
    printf("Title cadence: %" PRIu64
           " callbacks; exact time/audio, four modes, AV refusals, guard/title "
           "transitions and 540 optional/15 legacy state phases PASS\n",
           callbacks);
}
