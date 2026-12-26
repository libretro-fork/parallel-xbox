/*
 * Geforce NV2A PGRAPH Vulkan Renderer
 *
 * Copyright (c) 2024-2025 Matt Borgerson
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

#include "hw/xbox/nv2a/nv2a_int.h"
#include "renderer.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"

#include "gloffscreen.h"

#if HAVE_EXTERNAL_MEMORY
static GloContext *g_gl_context;
#endif

static void early_context_init(void)
{
    if (xemu_libretro_vk.active) {
        /* No GL: the picture goes to the frontend as an image on the device
         * shared with it, not through GL's import of exported memory */
        return;
    }
#if HAVE_EXTERNAL_MEMORY
    g_gl_context = glo_context_create();
#endif
}

static void pgraph_vk_init(NV2AState *d, Error **errp)
{
    PGRAPHState *pg = &d->pgraph;

    pg->vk_renderer_state = (PGRAPHVkState *)g_malloc0(sizeof(PGRAPHVkState));
    /* for as long as this renderer lives: the glue starts it over when the
     * frontend's upscaler comes or goes (ui/libretro.c) */
    pg->vk_renderer_state->motion =
        retro_atomic_load_relaxed_int(&xemu_libretro_vk_upscale) != 0;

    /* The frontend's Vulkan context, and with it the device this renderer
     * may be sharing (libretro_shared.h), is there: the machine starts, and
     * the renderer goes back onto a device, only after context_reset */
    if (!retro_atomic_load_relaxed_int(&xemu_libretro_vk_context_ready)) {
        error_setg(errp, "no Vulkan context from the frontend");
        return;
    }

#if HAVE_EXTERNAL_MEMORY
    if (g_gl_context) {
        glo_set_current(g_gl_context);
    }
#endif

    pgraph_vk_debug_init();

    pgraph_vk_init_instance(pg, errp);
    if (*errp) {
        return;
    }

    pgraph_vk_init_vertex_formats(pg, errp);
    if (*errp) {
        return;
    }

    PGRAPHVkState *r = pg->vk_renderer_state;
    r->shader_objects.enabled = pgraph_vk_prepared_vertex_enabled() &&
        xemu_libretro_vk.shader_object && xemu_libretro_vk.dynamic_rendering &&
        xemu_vk_shader_object_dispatch_ready(&xemu_libretro_vk.features);
    if (r->motion) {
        /* Pipelines with the motion vectors' target beside the colour: the
         * shader object route and its prepared stages draw without one. */
        r->shader_objects.enabled = false;
        r->motion_reset = true;
        r->motion_lod_bias8 =
            retro_atomic_load_relaxed_int(&xemu_libretro_vk_lod_bias8);
    }
    r->shader_objects.features = xemu_libretro_vk.features;
    pgraph_vk_init_command_buffers(pg);
    pgraph_vk_init_buffers(d);
    pgraph_vk_init_surfaces(pg);
    pgraph_vk_init_shaders(pg);
    pgraph_vk_init_pipelines(pg);
    pgraph_vk_init_textures(pg);
    pgraph_vk_init_reports(pg);
    pgraph_vk_init_compute(pg);
    pgraph_vk_init_unswizzle(pg);
    pgraph_vk_init_display(pg);

    pgraph_vk_update_vertex_ram_buffer(&d->pgraph, 0, d->vram_ptr,
                                   memory_region_size(d->vram));

    pgraph_vk_determine_gpu_properties(d);
}

static void pgraph_vk_finalize(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;

    if (pg->vk_renderer_state->shader_objects.gpu_owners ||
        pg->vk_renderer_state->shader_objects.clear_used) {
        /* Submit any open one-time recording and reuse existing slot fences;
         * no whole-device wait or new retirement primitive is introduced. */
        pgraph_vk_finish(pg, VK_FINISH_REASON_FLUSH);
        pgraph_vk_shader_objects_retire(pg->vk_renderer_state);
        assert(!pg->vk_renderer_state->shader_objects.gpu_owners);
    }
    pgraph_vk_finalize_display(pg);
    pgraph_vk_finalize_unswizzle(pg);
    pgraph_vk_finalize_compute(pg);
    pgraph_vk_finalize_reports(pg);
    pgraph_vk_finalize_textures(pg);
    pgraph_vk_finalize_pipelines(pg);
    pgraph_vk_finalize_shaders(pg);
    pgraph_vk_finalize_surfaces(pg);
    pgraph_vk_finalize_buffers(d);
    pgraph_vk_finalize_command_buffers(pg);
    pg->host_flip_pending = false;
    pgraph_vk_image_pool_flush(pg->vk_renderer_state);
    pgraph_vk_finalize_instance(pg);

    g_free(pg->vk_renderer_state);
    pg->vk_renderer_state = NULL;
}

static void pgraph_vk_flush(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    pg->vk_renderer_state->display.pvideo.upload_valid = false;

    pgraph_vk_finish(pg, VK_FINISH_REASON_FLUSH);
    pgraph_vk_surface_flush(d);
    pgraph_vk_mark_textures_possibly_dirty(d, 0, memory_region_size(d->vram));
    /* the vertex mirror behind RAM, refreshed where draws read it: it was
     * copied whole, 64 MB a state load, which Run-Ahead does every frame */
    pgraph_vk_vertex_mark_stale(&d->pgraph, 0, memory_region_size(d->vram));
    pgraph_vk_uniform_sources_invalidate(pg->vk_renderer_state);
    /* Invalidate host views, not a guest dirty bit a subsequent load can
     * overwrite. The next draw captures restored shader state unconditionally. */
    pg->vk_renderer_state->sibling_retry = false;
    pg->vk_renderer_state->shader_binding = NULL;
    for (int i = 0; i < 4; i++) {
        pg->texture_dirty[i] = true;
    }

    /* FIXME: Flush more? */

    pgraph_clear_and_notify(&d->pgraph.flush_complete, &d->pgraph.flush_pending);
}

static void pgraph_vk_sync(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
#if HAVE_EXTERNAL_MEMORY
    /* Ensure PFIFO thread's GL context is current for GL interop in render_display */
    if (g_gl_context) {
        glo_set_current(g_gl_context);
    }
#endif
    if (!pfifo_scanout_held(d)) {
        pgraph_vk_render_display(pg, NULL);
    }

    pgraph_clear_and_notify(&d->pgraph.sync_complete, &d->pgraph.sync_pending);
}

static void pgraph_vk_process_pending(NV2AState *d)
{
    pgraph_vk_service_native_fragments(&d->pgraph);
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;

    pgraph_vk_service_seed_words(&d->pgraph);

    bool scanout = retro_atomic_load_relaxed_int(&d->pgraph.scanout_changed) ||
                   retro_atomic_load_relaxed_int(&r->display.check_pending);
    if (retro_atomic_load_relaxed_int(&r->download_dirty_surfaces_pending) ||
        retro_atomic_load_relaxed_int(&d->pgraph.sync_pending) || scanout ||
        retro_atomic_load_relaxed_int(&d->pgraph.flush_pending) ||
        retro_atomic_load_relaxed_int(&r->seed_writeback_pending)
    ) {
        pfifo_renderer_work_unlock(d);
        if (retro_atomic_load_relaxed_int(&r->download_dirty_surfaces_pending)) {
            pgraph_materialize_inline_array(&d->pgraph);
            pgraph_vk_settle_reports(&d->pgraph);
            pgraph_vk_download_dirty_surfaces(d);
        }
        if (retro_atomic_load_relaxed_int(&d->pgraph.sync_pending)) {
            retro_atomic_store_relaxed_int(&d->pgraph.scanout_changed, 0);
            retro_atomic_store_relaxed_int(&r->display.check_pending, 0);
            pgraph_vk_sync(d);
        } else if (scanout) {
            retro_atomic_store_relaxed_int(&d->pgraph.scanout_changed, 0);
            retro_atomic_store_relaxed_int(&r->display.check_pending, 0);
            pgraph_vk_present_scanout(d);
        }
        if (retro_atomic_load_relaxed_int(&d->pgraph.flush_pending)) {
            pgraph_vk_flush(d);
        }
        if (retro_atomic_load_relaxed_int(&r->seed_writeback_pending)) {
            pgraph_vk_shader_seed_writeback(&d->pgraph);
        }
        pfifo_renderer_work_lock(d);
    }
}

/* A flip rotates to the next command slot before any new method is accepted.
 * Retire that slot from the owner dispatch instead of waiting in draw setup.
 * Mid-method resource exhaustion retains its existing separate policy. */
static bool pgraph_vk_flip_stall_ready(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (r->slot_fence_pending[r->slot]) {
        if ((int32_t)(r->slot_submit[r->slot] - r->settled_submit) > 0) {
            VkResult status = vkGetFenceStatus(r->device, r->slot_fence[r->slot]);
            if (status == VK_NOT_READY) {
                return false;
            }
            VK_CHECK(status);
        }
        r->slot_fence_pending[r->slot] = false;
        pgraph_vk_slot_retired(pg, r->slot);
    }
    return true;
}

static void pgraph_vk_flip_stall(NV2AState *d)
{
    /* The frame's recording is submitted and runs on: the GPU is not
     * waited for (the finish is asynchronous without the cost model).
     * The slots that have retired meanwhile are reaped, and when none is
     * in flight the global teardown runs; the frame's GPU time comes back
     * with its submissions and the eager submission count for the next
     * frame follows from the average. */
    pgraph_vk_finish(&d->pgraph, VK_FINISH_REASON_FLIP_STALL);
    pgraph_vk_settle_poll(&d->pgraph);
    pgraph_vk_eager_frame_update(&d->pgraph);
    pgraph_vk_cpu_ahead_refresh(d);
    /* Resolve this frame's fragment-query segments: with the cost model
     * on the finish above was synchronous, so the results are there. */
    xemu_cost_resolve_frame(d, &pgraph_vk_cost_ops,
                            d->pgraph.surface_scale_factor);
    pgraph_vk_debug_frame_terminator();
    pgraph_vk_seed_service(&d->pgraph);
    pgraph_vk_libpump_step(&d->pgraph);
    if (d->pgraph.vk_renderer_state->motion) {
        /* the frame's draws become the ones before (glsl/motion.c) */
        pgraph_motion_frame(d->pgraph.vk_renderer_state->mo);
        d->pgraph.vk_renderer_state->motion_flipped = true;
    }

    /* Optional cache save marks coalesce on the persistent worker every
     * 600 flips. Lifecycle teardown also drains it and makes a final save. */
    static unsigned flips;
    if (++flips % 600 == 0) {
        pgraph_vk_save_pipeline_cache(&d->pgraph, false);
    }
    /* settle_poll above already checked the slot fences. Do not poll twice
     * here or start the next method while its recording storage is busy. */
    d->pgraph.host_flip_pending =
        d->pgraph.vk_renderer_state->slot_fence_pending[
            d->pgraph.vk_renderer_state->slot];
}

static void pgraph_vk_pre_savevm_trigger(NV2AState *d)
{
    retro_atomic_store_relaxed_int(&d->pgraph.vk_renderer_state->download_dirty_surfaces_pending, 1);
}

static void pgraph_vk_pre_savevm_wait(NV2AState *d)
{
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;
    pgraph_wait_until_clear(&r->dirty_surfaces_download_complete,
                            &r->download_dirty_surfaces_pending);
}

static void pgraph_vk_pre_shutdown_trigger(NV2AState *d)
{
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;
    retro_atomic_store_relaxed_int(&r->seed_writeback_pending, 1);
}

static void pgraph_vk_pre_shutdown_wait(NV2AState *d)
{
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;
    pgraph_wait_until_clear(&r->seed_writeback_complete,
                            &r->seed_writeback_pending);
}

static int pgraph_vk_get_framebuffer_surface(NV2AState *d,
                                              unsigned *width, unsigned *height)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;

    if (!r || !r->device) {
        return 0;
    }

    qemu_mutex_lock(&d->pfifo.lock);

    VGADisplayParams vga_display_params;
    d->vga.get_params(&d->vga, &vga_display_params);

    SurfaceBinding *surface = pgraph_vk_surface_get_within(
        d, d->pcrtc.start + vga_display_params.line_offset);
    if (surface == NULL || !surface->color) {
        qemu_mutex_unlock(&d->pfifo.lock);
        return 0;
    }

    assert(surface->color);

    surface->frame_time = pg->frame_time;

#if HAVE_EXTERNAL_MEMORY
    retro_atomic_store_relaxed_int(&pg->sync_pending, 1);
    pfifo_kick(d);
    qemu_mutex_unlock(&d->pfifo.lock);
    pgraph_wait_until_clear(&d->pgraph.sync_complete, &pg->sync_pending);
    g_nv2a_stats.presented_frame_id = r->display.draw_time;
    if (width && r->display.gl_texture_id) {
        *width = r->display.width;
    }
    if (height && r->display.gl_texture_id) {
        *height = r->display.height;
    }
    return r->display.gl_texture_id;
#else
    (void)width;
    (void)height;
    /* the surface is the GPU thread's: looked at under the lock */
    bool dirty = surface->draw_dirty;
    hwaddr addr = surface->vram_addr, len = surface->size;
    qemu_mutex_unlock(&d->pfifo.lock);
    if (dirty) {
        pgraph_vk_wait_for_download(d, addr, len);
    }
    return 0;
#endif
}

uint64_t nv2a_vk_libretro_guest_frames(void)
{
    NV2AState *d = g_nv2a;

    /* The renderer's state is a union: with the OpenGL renderer this pointer
     * is its state, not a Vulkan one, and the count would be read from past
     * the end of it (RetroArch crashed at the first log line on OpenGL,
     * NNshi) */
    if (!d || !xemu_libretro_vk.active) {
        return 0;
    }
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;

    return r && r->device == xemu_libretro_vk.device ?
           r->display.guest_frame_count : 0;
}

bool nv2a_vk_libretro_get_frame(VkImage *image, VkImageView *view,
                                VkFormat *format, int *width, int *height,
                                uint64_t *count)
{
    NV2AState *d = g_nv2a;
    PGRAPHVkState *r = d ? d->pgraph.vk_renderer_state : NULL;

    /* only an image on the device the frontend draws with */
    if (!r || r->device != xemu_libretro_vk.device) {
        return false;
    }
    /* Claim the published slot without dropping the previous front. A
     * concurrent producer must observe this claim or the reader observes
     * its write marker and defers. Recheck publication before reading any
     * mutable slot metadata; commit the new front after video_refresh. */
    uint64_t published =
        (uint64_t)retro_atomic_load_acquire_64(&r->display.published);
    if (published >> 8 == *count) {
        /* nothing new: have the renderer look at the scanout again (a
         * front buffer drawn to in place, the video overlay) */
        retro_atomic_store_relaxed_int(&r->display.check_pending, 1);
        pfifo_kick(d);
        return false;
    }
    unsigned slot = published & 0xff;
    if (slot >= XEMU_LIBRETRO_VK_FRAMES ||
        !pgraph_vk_frame_read_begin(&r->display.handoff, slot)) {
        return false;
    }
    if ((uint64_t)retro_atomic_load_acquire_64(&r->display.published) != published) {
        pgraph_vk_frame_read_cancel(&r->display.handoff);
        return false;
    }
    const struct PGRAPHVkFrameImage *f = &r->display.frames[slot];
    if (!f->ready) {
        pgraph_vk_frame_read_cancel(&r->display.handoff);
        return false;
    }
    *count = published >> 8;
    *image = f->image;
    *view = f->view;
    *format = VK_FORMAT_R8G8B8A8_UNORM;
    *width = f->width;
    *height = f->height;
    return true;
}

/* What the frame just taken (nv2a_vk_libretro_get_frame) brings for the
 * frontend's temporal upscaler: its motion vectors and depth, images of the
 * frame's own slot in SHADER_READ_ONLY_OPTIMAL, complete when its colour
 * is. False for a frame without them. */
bool nv2a_vk_libretro_frame_inputs(XemuLibretroVkInputs *in)
{
    NV2AState *d = g_nv2a;
    PGRAPHVkState *r = d ? d->pgraph.vk_renderer_state : NULL;
    const struct PGRAPHVkFrameImage *f;
    int id;

    /* the claim this thread took on the frame's slot keeps it as it is */
    if (!r || r->device != xemu_libretro_vk.device ||
        !(id = retro_atomic_load_relaxed_int(&r->display.handoff.reading))) {
        return false;
    }
    f = &r->display.frames[id - 1];
    if (!f->inputs) {
        return false;
    }
    in->motion = f->mv_image;
    in->motion_view = f->mv_view;
    in->depth = f->depth_image;
    in->depth_view = f->depth_view;
    in->depth_format = f->depth_format;
    in->width = f->width;
    in->height = f->height;
    in->reset = f->inputs == 2;
    in->jitter_x = f->jitter_x;
    in->jitter_y = f->jitter_y;
    return true;
}

void nv2a_vk_libretro_frame_presented(void)
{
    NV2AState *d = g_nv2a;
    PGRAPHVkState *r = d ? d->pgraph.vk_renderer_state : NULL;
    if (r && r->device == xemu_libretro_vk.device) {
        bool claimed = retro_atomic_load_relaxed_int(&r->display.handoff.reading) != 0;
        pgraph_vk_frame_read_commit(&r->display.handoff);
        if (claimed) {
            /* Releasing the old front may unblock the next producer slot.
             * Wake its scanout retry now, rather than requiring a guest write. */
            retro_atomic_store_relaxed_int(&r->display.check_pending, 1);
            pfifo_kick(d);
        }
    }
}

void nv2a_get_vk_display_info(void **out_handle, int *out_width, int *out_height)
{
    NV2AState *d = g_nv2a;
    if (!d) {
        *out_handle = NULL;
        *out_width = 0;
        *out_height = 0;
        return;
    }
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (!r) {
        *out_handle = NULL;
        *out_width = 0;
        *out_height = 0;
        return;
    }
#ifdef WIN32
    *out_handle = (void*)r->display.handle;
#else
    // Which image it is - the memory is new for each one - since an fd
    // number can come back after the frontend has closed it. The fd itself
    // is taken separately, once, with nv2a_take_vk_display_fd().
    *out_handle = (void*)(uintptr_t)r->display.memory;
#endif
    *out_width = r->display.width;
    *out_height = r->display.height;
}

#ifndef WIN32
int nv2a_take_vk_display_fd(void)
{
    NV2AState *d = g_nv2a;
    if (!d || !d->pgraph.vk_renderer_state) {
        return -1;
    }
    PGRAPHVkDisplayState *disp = &d->pgraph.vk_renderer_state->display;
    int fd = disp->frontend_fd_plus1 - 1;
    disp->frontend_fd_plus1 = 0;
    return fd;
}
#endif

static PGRAPHRenderer pgraph_vk_renderer = {
    .type = CONFIG_DISPLAY_RENDERER_VULKAN,
    .name = "Vulkan",
    .ops = {
        .init = pgraph_vk_init,
        .early_context_init = early_context_init,
        .finalize = pgraph_vk_finalize,
        .clear_report_value = pgraph_vk_clear_report_value,
        .clear_surface = pgraph_vk_clear_surface,
        .draw_begin = pgraph_vk_draw_begin,
        .inline_array_begin = pgraph_vk_inline_array_begin,
        .draw_end = pgraph_vk_draw_end,
        .flip_stall = pgraph_vk_flip_stall,
        .flip_stall_ready = pgraph_vk_flip_stall_ready,
        .ahead_latch = pgraph_vk_ahead_latch,
        .flush_draw = pgraph_vk_flush_draw,
        .get_report = pgraph_vk_get_report,
        .image_blit = pgraph_vk_image_blit,
        .pre_savevm_trigger = pgraph_vk_pre_savevm_trigger,
        .pre_savevm_wait = pgraph_vk_pre_savevm_wait,
        .pre_shutdown_trigger = pgraph_vk_pre_shutdown_trigger,
        .pre_shutdown_wait = pgraph_vk_pre_shutdown_wait,
        .process_pending = pgraph_vk_process_pending,
        .process_pending_reports = pgraph_vk_process_pending_reports,
        .poll_pending_report = pgraph_vk_poll_pending_report,
        .prewarm_vertex_program = pgraph_vk_prewarm_shaders,
        .surface_update = pgraph_vk_surface_update,
        .set_surface_scale_factor = pgraph_vk_set_surface_scale_factor,
        .get_surface_scale_factor = pgraph_vk_get_surface_scale_factor,
        .get_framebuffer_surface = pgraph_vk_get_framebuffer_surface,
        .cpu_access_service = pgraph_vk_cpu_access_service,
        .get_gpu_properties = pgraph_vk_get_gpu_properties,
    }
};

static void __attribute__((constructor)) register_renderer(void)
{
    pgraph_renderer_register(&pgraph_vk_renderer);
}

void pgraph_vk_check_memory_budget(PGRAPHState *pg)
{
    /* Reclaim only idle memory. Resource retirement and GPU completion
     * remain the renderer's responsibility; trimming never waits. */
    PGRAPHVkState *r = pg->vk_renderer_state;
    XemuVkBudget budgets[VK_MAX_MEMORY_HEAPS];
    const VkPhysicalDeviceMemoryProperties *props;
    xemu_vk_get_memory_properties(r->allocator, &props);
    xemu_vk_get_heap_budgets(r->allocator, budgets);
    for (uint32_t i = 0; i < props->memoryHeapCount; i++) {
        if (budgets[i].usage > budgets[i].budget) {
            xemu_vk_trim_memory(r->allocator);
            break;
        }
    }
}
