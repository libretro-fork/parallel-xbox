/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer
 *
 * On a device of its own, made on the frontend's adapter, with the one
 * immediate context that device has: the GPU thread's alone, so nothing
 * here takes a lock or waits for the frontend (libretro_shared.h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include "qapi/error.h"

#ifndef PGRAPH_METAL
typedef HRESULT (WINAPI *CreateDeviceFn)(IDXGIAdapter *, D3D_DRIVER_TYPE,
                                         HMODULE, UINT,
                                         const D3D_FEATURE_LEVEL *, UINT,
                                         UINT, ID3D11Device **,
                                         D3D_FEATURE_LEVEL *,
                                         ID3D11DeviceContext **);
#endif

bool pgraph_d3d11_check(HRESULT hr, const char *what)
{
    if (FAILED(hr)) {
        error_report("nv2a: " D3D_NAME ": %s failed (0x%08lx)", what,
                     (unsigned long)hr);
        return false;
    }
    return true;
}

#ifdef PGRAPH_KEEPS_DRAWS
static void flip_wake(void *opaque)
{
    pfifo_kick(opaque);
}
#endif

#ifdef PGRAPH_D3D12
static void pgraph_d3d11_init(NV2AState *d, Error **errp)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r;
    /* the frontend's device: free-threaded, and the one there is for its
     * adapter. The renderer's queue on it is its own. */
    void *x = xemu_libretro_d3d11.adapter
                  ? x12_create(xemu_libretro_d3d11.adapter,
                               &xemu_libretro_d3d11)
                  : NULL;

    if (!x) {
        error_setg(errp, "No Direct3D 12 device");
        return;
    }
    r = g_malloc0(sizeof(*r));
    r->device = x;
    r->ctx = x;
#elif defined(PGRAPH_D3D9)
static void pgraph_d3d11_init(NV2AState *d, Error **errp)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r;
    /* a device of its own on the frontend's adapter, as on Direct3D 11 */
    void *x = x9_create(xemu_libretro_d3d11.adapter, &xemu_libretro_d3d11);

    if (!x) {
        error_setg(errp, "No Direct3D 9 device with shader model 3");
        return;
    }
    r = g_malloc0(sizeof(*r));
    r->device = x;
    r->ctx = x;
#elif defined(PGRAPH_METAL)
static void pgraph_d3d11_init(NV2AState *d, Error **errp)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r;
    /* the frontend's device and its queue: what is committed there runs in
     * that order, so no fence is between the two */
    void *x = xemu_libretro_d3d11.adapter && xemu_libretro_d3d11.queue
                  ? x12_create(xemu_libretro_d3d11.adapter,
                               &xemu_libretro_d3d11)
                  : NULL;

    if (!x) {
        error_setg(errp, "No Metal device");
        return;
    }
    r = g_malloc0(sizeof(*r));
    r->device = x;
    r->ctx = x;
#else
static void pgraph_d3d11_init(NV2AState *d, Error **errp)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r;
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    D3D_FEATURE_LEVEL got;
    IDXGIAdapter *adapter = xemu_libretro_d3d11.adapter;
    HMODULE lib = LoadLibraryA("d3d11.dll");
    CreateDeviceFn create = lib ? (CreateDeviceFn)(void *)GetProcAddress(
                                      lib, "D3D11CreateDevice")
                                : NULL;
    HRESULT hr;

    if (!create) {
        error_setg(errp, "Direct3D 11 is not available");
        return;
    }
    r = g_malloc0(sizeof(*r));
    hr = create(adapter,
                adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
                NULL, 0, &level, 1, D3D11_SDK_VERSION, &r->device, &got,
                &r->ctx);
    if (FAILED(hr)) {
        g_free(r);
        error_setg(errp, "No Direct3D 11 device (0x%08lx)",
                   (unsigned long)hr);
        return;
    }
#endif
    pg->d3d11_renderer_state = r;
    pgraph_d3d11_init_textures(d);
    pgraph_d3d11_init_shaders(pg);
    pgraph_d3d11_init_draw(pg);
    /* with the passes its transfers are drawn with */
    pgraph_d3d11_init_surfaces(pg);
    pgraph_d3d11_motion_init(r);
    pgraph_d3d11_init_display(d);
#ifdef PGRAPH_KEEPS_DRAWS
    x12_flip_waker(r->ctx, flip_wake, d);
#endif
    pg->uniform_attrs = 0;
    pg->swizzle_attrs = 0;
}

static void pgraph_d3d11_finalize(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    if (!r) {
        return;
    }
#ifdef PGRAPH_KEEPS_DRAWS
    pg->host_flip_pending = false;
    x12_settle(r->ctx); /* draws that wait for what goes below */
#endif
    ID3D11DeviceContext_ClearState(r->ctx);
    pgraph_d3d11_finalize_display(pg);
    pgraph_d3d11_finalize_surfaces(d);
    pgraph_d3d11_finalize_textures(pg);
    pgraph_d3d11_finalize_shaders(pg);
    pgraph_d3d11_finalize_draw(pg);
    pgraph_d3d11_motion_finalize(r);
    ID3D11DeviceContext_Release(r->ctx);
    ID3D11Device_Release(r->device);
    g_free(r);
    pg->d3d11_renderer_state = NULL;
}

static struct {
    unsigned n, long_ones;
    int64_t sum, worst;
} cost[COST_KINDS];

void pgraph_d3d11_cost(int kind, int64_t from)
{
    int64_t us = cost_now() - from;

    cost[kind].n++;
    cost[kind].sum += us;
    cost[kind].worst = MAX(cost[kind].worst, us);
    cost[kind].long_ones += us >= 2000;
}

void pgraph_d3d11_cost_report(void)
{
    static const char *const what[COST_KINDS] = {
        "surfaces from RAM", "surfaces to RAM", "surfaces made",
        "textures", "shaders at a draw", "pipeline states at a draw",
        "waits for the GPU"
    };
    int i;

    for (i = 0; i < COST_KINDS; i++) {
#ifdef PGRAPH_METAL
        if (cost[i].n) {
            info_report("nv2a: " D3D_NAME ": %s: %u", what[i], cost[i].n);
        }
#else
        if (cost[i].n) {
            info_report("nv2a: " D3D_NAME ": the draw thread's time: %s: "
                        "%u, %u of 2 ms or more, the longest %u.%u ms, "
                        "%u ms in all", what[i], cost[i].n,
                        cost[i].long_ones, (unsigned)(cost[i].worst / 1000),
                        (unsigned)(cost[i].worst / 100 % 10),
                        (unsigned)(cost[i].sum / 1000));
        }
#endif
    }
    memset(cost, 0, sizeof(cost));
}

/* What a game's frames took, for a line of the log when the content goes: how
 * far apart its flips were, and of that what this thread worked, what it was
 * held at the flip for the GPU and, on Direct3D 12, what the GPU worked.
 * Only of frames less than a tenth of a second apart: not of loading. */
static struct {
    int64_t flip_at, held_at; /* us, 0: none */
    uint64_t cpu_at, held, gpu;
    uint64_t n, sum, sum_cpu, sum_held, sum_gpu;
} frame;

static void frame_flip(bool held)
{
    int64_t now = cost_now(), us = now - frame.flip_at;
    uint64_t cpu = cost_thread_time();

    if (frame.flip_at && us > 0 && us < 100000) {
        frame.n++;
        frame.sum += (uint64_t)us;
        frame.sum_cpu += cpu - frame.cpu_at;
        frame.sum_held += frame.held;
        frame.sum_gpu += frame.gpu;
    }
    frame.flip_at = now;
    frame.cpu_at = cpu;
    frame.held = frame.gpu = 0;
    frame.held_at = held ? now : 0;
}

void pgraph_d3d11_frame_gpu(uint64_t ns)
{
    frame.gpu += ns;
}

static void frame_report(void)
{
    if (frame.n >= 300) {
        unsigned every = (unsigned)(frame.sum / frame.n);
        unsigned cpu = (unsigned)(frame.sum_cpu / frame.n / 10);
        unsigned held = (unsigned)(frame.sum_held / frame.n);
        unsigned gpu = (unsigned)(frame.sum_gpu / frame.n / 1000);
        char on_gpu[32] = "";

        if (gpu) {
            snprintf(on_gpu, sizeof(on_gpu), ", the GPU %u.%02u", gpu / 1000,
                     gpu / 10 % 100);
        }
        info_report("nv2a: " D3D_NAME ": %u frames, one every %u.%02u ms "
                    "(%u a second); of each the draw thread worked %u.%02u "
                    "ms and was held %u.%02u at the flip%s",
                    (unsigned)frame.n, every / 1000, every / 10 % 100,
                    every ? 1000000 / every : 0, cpu / 1000, cpu / 10 % 100,
                    held / 1000, held / 10 % 100, on_gpu);
    }
    memset(&frame, 0, sizeof(frame));
}

static void pgraph_d3d11_flip_stall(NV2AState *d)
{
    pgraph_d3d11_present(d);
    if (d->pgraph.d3d11_renderer_state->motion) {
        /* the frame's draws become the ones before (glsl/motion.c) */
        pgraph_d3d11_motion_frame(d->pgraph.d3d11_renderer_state);
        d->pgraph.d3d11_renderer_state->motion_flipped = true;
    }
#ifdef PGRAPH_KEEPS_DRAWS
    x12_flip(d->pgraph.d3d11_renderer_state->ctx);
    if (!x12_flip_ready(d->pgraph.d3d11_renderer_state->ctx)) {
        x12_flip_hold(d->pgraph.d3d11_renderer_state->ctx);
        d->pgraph.host_flip_pending =
            !x12_flip_ready(d->pgraph.d3d11_renderer_state->ctx);
    }
#endif
    frame_flip(d->pgraph.host_flip_pending);
}

#ifdef PGRAPH_KEEPS_DRAWS
static bool pgraph_d3d11_flip_stall_ready(NV2AState *d)
{
    if (!x12_flip_ready(d->pgraph.d3d11_renderer_state->ctx)) {
        return false;
    }
    if (frame.held_at) {
        frame.held += (uint64_t)(cost_now() - frame.held_at);
        frame.held_at = 0;
    }
    return true;
}
#endif

#ifdef PGRAPH_KEEPS_DRAWS
/* Draws may still wait for a pipeline state. The game goes on meanwhile, up
 * to its next flip, and the last picture stays; under the tests, whose
 * frames take no time, it waits (XEMU_D3D12_HOLD_GUEST). */
static bool pgraph_d3d11_guest_waits(NV2AState *d)
{
    static int hold = -1;

    if (hold < 0) {
        hold = getenv("XEMU_D3D12_HOLD_GUEST") != NULL;
    }
    return hold && x12_behind(d->pgraph.d3d11_renderer_state->ctx);
}
#endif

static void pgraph_d3d11_process_pending(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

#ifdef PGRAPH_KEEPS_DRAWS
    x12_behind(r->ctx);
#endif
    if (!retro_atomic_load_relaxed_int(&r->download_dirty_surfaces_pending) &&
        !retro_atomic_load_relaxed_int(&r->seed_writeback_pending) &&
        !retro_atomic_load_relaxed_int(&pg->sync_pending) &&
        !retro_atomic_load_relaxed_int(&pg->scanout_changed) &&
        !retro_atomic_load_relaxed_int(&pg->flush_pending)) {
        return;
    }
    pfifo_renderer_work_unlock(d);
    if (retro_atomic_load_relaxed_int(&r->seed_writeback_pending)) {
        pgraph_d3d11_seed_write(pg);
        /* the content goes: what the session cost, beside its seed line */
        info_report("nv2a: " D3D_NAME ": %u surfaces read back to RAM as "
                    "another took their place", r->replaced_readbacks);
        r->replaced_readbacks = 0;
        pgraph_d3d11_cost_report();
        frame_report();
#ifdef PGRAPH_KEEPS_DRAWS
        x12_report();
#endif
        pgraph_clear_and_notify(&r->seed_writeback_complete,
                                &r->seed_writeback_pending);
    }
    if (retro_atomic_load_relaxed_int(&r->download_dirty_surfaces_pending)) {
        pgraph_d3d11_download_dirty_surfaces(d);
        pgraph_clear_and_notify(&r->dirty_surfaces_download_complete,
                                &r->download_dirty_surfaces_pending);
    }
    if (retro_atomic_load_relaxed_int(&pg->sync_pending)) {
        retro_atomic_store_relaxed_int(&pg->scanout_changed, 0);
        if (!pfifo_scanout_held(d)) {
            pgraph_d3d11_present(d);
        }
        pgraph_clear_and_notify(&pg->sync_complete, &pg->sync_pending);
    } else if (retro_atomic_load_relaxed_int(&pg->scanout_changed)) {
        retro_atomic_store_relaxed_int(&pg->scanout_changed, 0);
        if (!pfifo_scanout_held(d)) {
            pgraph_d3d11_present(d);
        }
    }
    if (retro_atomic_load_relaxed_int(&pg->flush_pending)) {
        pgraph_d3d11_surface_flush(d);
        pgraph_d3d11_mark_textures_possibly_dirty(
            d, 0, memory_region_size(d->vram));
        pgraph_clear_and_notify(&pg->flush_complete, &pg->flush_pending);
    }
    pfifo_renderer_work_lock(d);
}

static void pgraph_d3d11_pre_savevm_trigger(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    retro_atomic_store_relaxed_int(&r->download_dirty_surfaces_pending, 1);
}

static void pgraph_d3d11_pre_savevm_wait(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    pgraph_wait_until_clear(&r->dirty_surfaces_download_complete,
                            &r->download_dirty_surfaces_pending);
}

/* Shutdown: the GPU thread writes the seed, the caller waits for it, as
 * on the other renderers. */
static void pgraph_d3d11_pre_shutdown_trigger(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    retro_atomic_store_relaxed_int(&r->seed_writeback_pending, 1);
}

static void pgraph_d3d11_pre_shutdown_wait(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    pgraph_wait_until_clear(&r->seed_writeback_complete,
                            &r->seed_writeback_pending);
}

static PGRAPHRenderer pgraph_d3d11_renderer = {
#ifdef PGRAPH_D3D12
    .type = CONFIG_DISPLAY_RENDERER_DIRECT3D12,
    .name = "Direct3D 12",
#elif defined(PGRAPH_D3D9)
    .type = CONFIG_DISPLAY_RENDERER_DIRECT3D9,
    .name = "Direct3D 9",
#elif defined(PGRAPH_METAL)
    .type = CONFIG_DISPLAY_RENDERER_METAL,
    .name = "Metal",
#else
    .type = CONFIG_DISPLAY_RENDERER_DIRECT3D11,
    .name = "Direct3D 11",
#endif
    .ops = {
        .init = pgraph_d3d11_init,
        .finalize = pgraph_d3d11_finalize,
        .clear_report_value = pgraph_d3d11_clear_report_value,
        .clear_surface = pgraph_d3d11_clear_surface,
        .draw_begin = pgraph_d3d11_draw_begin,
        .draw_end = pgraph_d3d11_draw_end,
        .flip_stall = pgraph_d3d11_flip_stall,
#ifdef PGRAPH_KEEPS_DRAWS
        .flip_stall_ready = pgraph_d3d11_flip_stall_ready,
        .guest_waits = pgraph_d3d11_guest_waits,
#endif
#ifdef PGRAPH_D3D12
        .ahead_latch = pgraph_d3d12_ahead_latch,
#endif
        .flush_draw = pgraph_d3d11_flush_draw,
        .get_report = pgraph_d3d11_get_report,
        .image_blit = pgraph_d3d11_image_blit,
        .pre_savevm_trigger = pgraph_d3d11_pre_savevm_trigger,
        .pre_savevm_wait = pgraph_d3d11_pre_savevm_wait,
        .pre_shutdown_trigger = pgraph_d3d11_pre_shutdown_trigger,
        .pre_shutdown_wait = pgraph_d3d11_pre_shutdown_wait,
        .process_pending = pgraph_d3d11_process_pending,
        .process_pending_reports = pgraph_d3d11_process_pending_reports,
        .poll_pending_report = pgraph_d3d11_poll_pending_report,
        .surface_update = pgraph_d3d11_surface_update,
        .set_surface_scale_factor = pgraph_d3d11_set_surface_scale_factor,
        .get_surface_scale_factor = pgraph_d3d11_get_surface_scale_factor,
        .cpu_access_service = pgraph_d3d11_cpu_access_service,
    }
};

static void __attribute__((constructor)) register_renderer(void)
{
    pgraph_renderer_register(&pgraph_d3d11_renderer);
}
