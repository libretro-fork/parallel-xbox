/*
 * Geforce NV2A PGRAPH OpenGL Renderer
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2015 Jannik Vogel
 * Copyright (c) 2018-2025 Matt Borgerson
 * Copyright (c) 2026 Réda Chérif-Touil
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

#include "qemu/osdep.h"
#include "hw/display/vga_int.h"
#include "hw/xbox/nv2a/nv2a_int.h"
#include "hw/xbox/nv2a/pgraph/util.h"
#include "renderer.h"
#include "hw/xbox/nv2a/pgraph/gamma.h"

#include <math.h>

static uint8_t *convert_texture_data__CR8YB8CB8YA8(PGRAPHGLState *r,
                                                   const uint8_t *data,
                                                   unsigned int width,
                                                   unsigned int height,
                                                   unsigned int pitch)
{
    uint8_t *converted_data =
        scratch_reserve(&r->pvideo_scratch, (size_t)width * height * 4);
    for (unsigned y = 0; y < height; y++) {
        pgraph_yuv422_to_rgba(converted_data + (size_t)y * width * 4,
                             data + (size_t)y * pitch, width, false);
    }
    return converted_data;
}

static float pvideo_calculate_scale(unsigned int din_dout,
                                           unsigned int output_size)
{
    float calculated_in = din_dout * (output_size - 1);
    calculated_in = floorf(calculated_in / (1 << 20) + 0.5f);
    return (calculated_in + 1.0f) / output_size;
}

/* The render context composes a finished display image before publishing
 * its three-slot mailbox ticket. The frontend owns the read slot until its
 * next take; the producer owns the write slot and can replace only the middle
 * slot. GPU fences order sampling and reuse without CPU completion waits.
 * Source surfaces are read and subsequently modified on the same context. */

#define DISP_POST_NEW 4

/* Source textures never leave this context. Invalidation only drops the
 * cached scanout identity and lets GL retire its queued same-context reads. */
void pgraph_gl_display_surface_gone(NV2AState *d, SurfaceBinding *surface)
{
    PGRAPHGLState *r = d->pgraph.gl_renderer_state;
    if (surface == r->disp_last_surface) {
        r->disp_last_surface = NULL;
    }
    glDeleteTextures(1, &surface->gl_buffer);
}

/* Render-context composition resources. Mailbox role ownership protects each
 * slot's metadata; separate cache lines keep writes off the frontend's slot. */
static struct {
    GLuint prog, vao, fbo, pvideo_tex;
    PGRAPHGammaState gamma;
    uint64_t gamma_uploaded;
    GLint gamma_enable_loc, gamma_lut_loc;
    unsigned pvideo_width, pvideo_height;
    GLint tex_loc, pvideo_enable_loc, pvideo_tex_loc, pvideo_in_pos_loc,
          pvideo_pos_loc, pvideo_scale_loc, pvideo_color_key_enable_loc,
          pvideo_color_key_loc, display_size_loc, line_offset_loc;
    struct {
        GLuint tex;
        GLint internal_format;
        GLsizei width, height;
        GLenum format, type;
        retro_atomic_ptr_t presented;
        DispPost post;
    } QEMU_ALIGNED(64) slot[3];
    int cur; /* frontend-owned read slot, -1 before the first image */
} ui = { .cur = -1 };

_Static_assert(sizeof(ui.slot[0]) == 64, "display slot metadata fits one cache line");

static void ui_init(void)
{
    memset(&ui.gamma, 0, sizeof(ui.gamma));
    ui.gamma_uploaded = 0;
    for (int i = 0; i < ARRAY_SIZE(ui.slot); i++) {
        memset(&ui.slot[i], 0, sizeof(ui.slot[i]));
        glGenTextures(1, &ui.slot[i].tex);
    }

    const char *vs =
        "#version 330\n"
        "void main()\n"
        "{\n"
        "    float x = -1.0 + float((gl_VertexID & 1) << 2);\n"
        "    float y = -1.0 + float((gl_VertexID & 2) << 1);\n"
        "    gl_Position = vec4(x, y, 0, 1);\n"
        "}\n";
    /* FIXME: improve interlace handling, pvideo */

    const char *fs =
        "#version 330\n"
        "uniform sampler2D tex;\n"
        "uniform bool gamma_enable;\n"
        "uniform uvec4 gamma_lut[64];\n"
        "uniform bool pvideo_enable;\n"
        "uniform sampler2D pvideo_tex;\n"
        "uniform vec2 pvideo_in_pos;\n"
        "uniform vec4 pvideo_pos;\n"
        "uniform vec3 pvideo_scale;\n"
        "uniform bool pvideo_color_key_enable;\n"
        "uniform vec3 pvideo_color_key;\n"
        "uniform vec2 display_size;\n"
        "uniform float line_offset;\n"
        "layout(location = 0) out vec4 out_Color;\n"
        PGRAPH_GAMMA_GLSL
        "void main()\n"
        "{\n"
        "    vec2 texCoord = gl_FragCoord.xy/display_size;\n"
        "    float rel = display_size.y/textureSize(tex, 0).y/line_offset;\n"
        "    texCoord.y = rel*(1.0f - texCoord.y);\n"
        "    out_Color.rgba = texture(tex, texCoord);\n"
        "    if (pvideo_enable) {\n"
        "        vec2 screenCoord = gl_FragCoord.xy - 0.5;\n"
        "        vec4 output_region = vec4(pvideo_pos.xy, pvideo_pos.xy + pvideo_pos.zw);\n"
        "        bvec4 clip = bvec4(lessThan(screenCoord, output_region.xy),\n"
        "                           greaterThan(screenCoord, output_region.zw));\n"
        "        if (!any(clip) && (!pvideo_color_key_enable || out_Color.rgb == pvideo_color_key)) {\n"
        "            vec2 out_xy = (screenCoord - pvideo_pos.xy) * pvideo_scale.z;\n"
        "            vec2 in_st = (pvideo_in_pos + out_xy * pvideo_scale.xy) / textureSize(pvideo_tex, 0);\n"
        "            in_st.y *= -1.0;\n"
        "            out_Color.rgba = texture(pvideo_tex, in_st);\n"
        "        }\n"
        "    }\n"
        "    if (gamma_enable) out_Color.rgb = apply_gamma(out_Color.rgb);\n"
        "}\n";

    ui.prog = pgraph_gl_compile_shader(vs, fs);
    ui.tex_loc = glGetUniformLocation(ui.prog, "tex");
    ui.gamma_enable_loc = glGetUniformLocation(ui.prog, "gamma_enable");
    ui.gamma_lut_loc = glGetUniformLocation(ui.prog, "gamma_lut");
    ui.pvideo_enable_loc = glGetUniformLocation(ui.prog, "pvideo_enable");
    ui.pvideo_tex_loc = glGetUniformLocation(ui.prog, "pvideo_tex");
    ui.pvideo_in_pos_loc = glGetUniformLocation(ui.prog, "pvideo_in_pos");
    ui.pvideo_pos_loc = glGetUniformLocation(ui.prog, "pvideo_pos");
    ui.pvideo_scale_loc = glGetUniformLocation(ui.prog, "pvideo_scale");
    ui.pvideo_color_key_enable_loc = glGetUniformLocation(ui.prog, "pvideo_color_key_enable");
    ui.pvideo_color_key_loc = glGetUniformLocation(ui.prog, "pvideo_color_key");
    ui.display_size_loc = glGetUniformLocation(ui.prog, "display_size");
    ui.line_offset_loc = glGetUniformLocation(ui.prog, "line_offset");

    glGenVertexArrays(1, &ui.vao);
    glBindVertexArray(ui.vao);
    glGenFramebuffers(1, &ui.fbo);
    glGenTextures(1, &ui.pvideo_tex);
}

static bool ui_update_gamma(void)
{
    uint32_t ramp[256];
    if (!nv2a_get_dac_palette_snapshot(ramp, !ui.gamma.version) ||
        !pgraph_gamma_update(&ui.gamma, ramp)) {
        return false;
    }
    if (ui.gamma.version == 1) ui.gamma_uploaded = 0;
    return true;
}

static void ui_pvideo_overlay(NV2AState *d, const DispCompose *p,
                              GLsizei disp_height)
{
    const DispPvideo *pv = &p->pv;

    // FIXME: This check against PVIDEO_SIZE_IN does not match HW behavior.
    // Many games seem to pass this value when initializing or tearing down
    // PVIDEO. On its own, this generally does not result in the overlay being
    // hidden, however there are certain games (e.g., Ultimate Beach Soccer)
    // that use an unknown mechanism to hide the overlay without explicitly
    // stopping it.
    // Since the value seems to be set to 0xFFFFFFFF only in cases where the
    // content is not valid, it is probably good enough to treat it as an
    // implicit stop.
    bool enabled = p->pvideo;
    glUniform1ui(ui.pvideo_enable_loc, enabled);
    if (!enabled) {
        return;
    }

    hwaddr base = pv->base;
    hwaddr limit = pv->limit;
    hwaddr offset = pv->offset;

    int in_width = GET_MASK(pv->size_in, NV_PVIDEO_SIZE_IN_WIDTH);
    int in_height = GET_MASK(pv->size_in, NV_PVIDEO_SIZE_IN_HEIGHT);

    int in_s = GET_MASK(pv->point_in, NV_PVIDEO_POINT_IN_S);
    int in_t = GET_MASK(pv->point_in, NV_PVIDEO_POINT_IN_T);

    int in_pitch = GET_MASK(pv->format, NV_PVIDEO_FORMAT_PITCH);
    int in_color = GET_MASK(pv->format, NV_PVIDEO_FORMAT_COLOR);

    unsigned int out_width = GET_MASK(pv->size_out, NV_PVIDEO_SIZE_OUT_WIDTH);
    unsigned int out_height =
        GET_MASK(pv->size_out, NV_PVIDEO_SIZE_OUT_HEIGHT);

    float scale_x = 1.0f;
    float scale_y = 1.0f;
    unsigned int ds_dx = pv->ds_dx;
    unsigned int dt_dy = pv->dt_dy;
    if (ds_dx != NV_PVIDEO_DIN_DOUT_UNITY) {
        scale_x = pvideo_calculate_scale(ds_dx, out_width);
    }
    if (dt_dy != NV_PVIDEO_DIN_DOUT_UNITY) {
        scale_y = pvideo_calculate_scale(dt_dy, out_height);
    }

    // On HW, setting NV_PVIDEO_SIZE_IN larger than NV_PVIDEO_SIZE_OUT results
    // in them being capped to the output size, content is not scaled. This is
    // particularly important as NV_PVIDEO_SIZE_IN may be set to 0xFFFFFFFF
    // during initialization or teardown.
    if (in_width > out_width) {
        in_width = floorf((float)out_width * scale_x + 0.5f);
    }
    if (in_height > out_height) {
        in_height = floorf((float)out_height * scale_y + 0.5f);
    }

    /* TODO: support other color formats */
    assert(in_color == NV_PVIDEO_FORMAT_COLOR_LE_CR8YB8CB8YA8);

    unsigned int out_x = GET_MASK(pv->point_out, NV_PVIDEO_POINT_OUT_X);
    unsigned int out_y = GET_MASK(pv->point_out, NV_PVIDEO_POINT_OUT_Y);

    unsigned int color_key_enabled =
        GET_MASK(pv->format, NV_PVIDEO_FORMAT_DISPLAY);
    glUniform1ui(ui.pvideo_color_key_enable_loc, color_key_enabled);

    unsigned int color_key = pv->color_key & 0xFFFFFF;
    glUniform3f(ui.pvideo_color_key_loc,
                GET_MASK(color_key, NV_PVIDEO_COLOR_KEY_RED) / 255.0,
                GET_MASK(color_key, NV_PVIDEO_COLOR_KEY_GREEN) / 255.0,
                GET_MASK(color_key, NV_PVIDEO_COLOR_KEY_BLUE) / 255.0);

    assert(offset + in_pitch * in_height <= limit);
    hwaddr end = base + offset + in_pitch * in_height;
    assert(end <= memory_region_size(d->vram));

    out_x *= p->scale;
    out_y *= p->scale;
    out_width *= p->scale;
    out_height *= p->scale;

    // Translate for the GL viewport origin.
    out_y = MAX(disp_height - 1 - (int)(out_y + out_height), 0);

    glActiveTexture(GL_TEXTURE0 + 1);
    glBindTexture(GL_TEXTURE_2D, ui.pvideo_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    uint8_t *tex_rgba = convert_texture_data__CR8YB8CB8YA8(
        d->pgraph.gl_renderer_state, d->vram_ptr + base + offset, in_width,
        in_height, in_pitch);
    if (ui.pvideo_width != in_width || ui.pvideo_height != in_height) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, in_width, in_height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, tex_rgba);
        ui.pvideo_width = in_width;
        ui.pvideo_height = in_height;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, in_width, in_height,
                        GL_RGBA, GL_UNSIGNED_BYTE, tex_rgba);
    }
    glUniform1i(ui.pvideo_tex_loc, 1);
    glUniform2f(ui.pvideo_in_pos_loc, in_s / 16.f, in_t / 8.f);
    glUniform4f(ui.pvideo_pos_loc, out_x, out_y, out_width, out_height);
    glUniform3f(ui.pvideo_scale_loc, scale_x, scale_y, 1.0f / p->scale);
}

static void display_slot_reuse(unsigned slot)
{
    /* A previous frontend read of this slot may still be queued. Its fence
     * was installed before the frontend traded the slot back to the mailbox. */
    GLsync presented = retro_atomic_exchange_ptr(&ui.slot[slot].presented, NULL);
    if (presented) {
        glWaitSync(presented, 0, GL_TIMEOUT_IGNORED);
        glDeleteSync(presented);
    }
}

/* Render context: compose into the producer-owned mailbox slot. */
static void ui_resolve(NV2AState *d, const DispCompose *p, int slot)
{
    unsigned int width = p->disp_width, height = p->disp_height;
    int line_offset = p->line_offset ? p->pitch / p->line_offset : 1;

    /* Adjust viewport height for interlaced mode, used only in 1080i */
    if (p->interlaced) {
        height *= 2;
    }

    /* Clamp display to surface dimensions when CRTC area exceeds the
     * framebuffer (e.g. PAL 720x576 CRTC with 640x480 render target).
     * On real hardware the TV encoder fills the overscan with black;
     * xemu has no TV encoder so we just match the surface size. */
    if (width > p->width)   width  = p->width;
    if (height > p->height) height = p->height;

    width *= p->scale;
    height *= p->scale;

    display_slot_reuse(slot);
    bool cost_suspended = pgraph_gl_own_draw_suspend(d);
    PGRAPHGLState *r = d->pgraph.gl_renderer_state;
    pgraph_gl_draw_state_invalidate(r);
    pgraph_gl_tex_shadow_invalidate(r);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    GLint prev_fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, ui.fbo);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ui.slot[slot].tex);
    /* The DAC has eight output bits even when scanout is RGB565/1555. */
    GLint target_internal = ui.gamma.enabled ? GL_RGBA8 : p->internal_format;
    GLenum target_format = ui.gamma.enabled ? GL_RGBA : p->format;
    GLenum target_type = ui.gamma.enabled ? GL_UNSIGNED_BYTE : p->type;
    bool recreate = (
        target_internal != ui.slot[slot].internal_format
        || width != ui.slot[slot].width
        || height != ui.slot[slot].height
        || target_format != ui.slot[slot].format
        || target_type != ui.slot[slot].type
        );

    if (recreate) {
        /* XXX: There's apparently a bug in some Intel OpenGL drivers for
         * Windows that will leak this texture when its orphaned after use in
         * another context, apparently regardless of which thread it's created
         * or released on.
         *
         * Driver: 27.20.100.8729 9/11/2020 W10 x64
         * Track: https://community.intel.com/t5/Graphics/OpenGL-Windows-drivers-for-Intel-HD-630-leaking-GPU-memory-when/td-p/1274423
         */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        ui.slot[slot].internal_format = target_internal;
        ui.slot[slot].width = width;
        ui.slot[slot].height = height;
        ui.slot[slot].format = target_format;
        ui.slot[slot].type = target_type;
        glTexImage2D(GL_TEXTURE_2D, 0, ui.slot[slot].internal_format,
                     ui.slot[slot].width, ui.slot[slot].height, 0,
                     ui.slot[slot].format, ui.slot[slot].type, NULL);
    }

    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D, ui.slot[slot].tex, 0);
    GLenum DrawBuffers[1] = {GL_COLOR_ATTACHMENT0};
    glDrawBuffers(1, DrawBuffers);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

    glBindTexture(GL_TEXTURE_2D, p->tex);
    glBindVertexArray(ui.vao);
    glUseProgram(ui.prog);
    if (ui.gamma_uploaded != ui.gamma.version) {
        glUniform1i(ui.gamma_enable_loc, ui.gamma.enabled);
        if (ui.gamma.enabled) glUniform4uiv(ui.gamma_lut_loc, 64, ui.gamma.ramp);
        ui.gamma_uploaded = ui.gamma.version;
    }
    glProgramUniform1i(ui.prog, ui.tex_loc, 0);
    glUniform2f(ui.display_size_loc, width, height);
    glUniform1f(ui.line_offset_loc, line_offset);
    ui_pvideo_overlay(d, p, ui.slot[slot].height);

    glViewport(0, 0, width, height);
    glColorMask(true, true, true, true);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_DITHER);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    /* The full-screen triangle writes every target pixel with blending,
     * depth and scissor disabled, so no preceding clear is needed. */
    glDrawArrays(GL_TRIANGLES, 0, 3);


    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, prev_fbo);
    glBindVertexArray(r->gl_vertex_array);
    glUseProgram(r->shader_binding ? r->shader_binding->gl_program : 0);
    glActiveTexture(GL_TEXTURE0);
    if (cost_suspended) {
        pgraph_gl_own_draw_resume(d);
    }
}

void pgraph_gl_init_display(NV2AState *d)
{
    struct PGRAPHState *pg = &d->pgraph;
    PGRAPHGLState *r = pg->gl_renderer_state;

    retro_atomic_int_init(&r->disp_check_pending, 0);
    r->disp_last_surface = NULL;
    r->disp_post_write = 0;
    r->disp_post_read = 1;
    retro_atomic_int_init(&r->disp_post_middle, 2);
    retro_atomic_store_relaxed_int(&r->disp_shown, 0);
    ui_init();
    pgraph_gl_draw_state_invalidate(r);
    pgraph_gl_tex_shadow_invalidate(r);
    glBindVertexArray(r->gl_vertex_array);
    scratch_init(&r->pvideo_scratch, 720 * 576 * 4);
}

/* Render thread: a ticket the UI thread will never resolve. */
static void disp_post_release(const DispPost *p)
{
    if (p->rendered) {
        glDeleteSync(p->rendered);
    }
}

/* Render thread: the mailbox. The ticket goes into this thread's slot,
 * which is swapped in as the middle one, marked new; the slot that comes
 * out is this thread's next (a ticket the UI thread never took is
 * superseded: that frame is never presented, and it is released here). */
static void disp_post_ticket(PGRAPHGLState *r, const DispPost *p)
{
    ui.slot[r->disp_post_write].post = *p;
    int old = retro_atomic_exchange_int(&r->disp_post_middle,
                                        r->disp_post_write | DISP_POST_NEW);
    if (old & DISP_POST_NEW) {
        disp_post_release(&ui.slot[old & 3].post);
    }
    r->disp_post_write = old & 3;
}

/* Render thread, after the surfaces are gone. */
void pgraph_gl_finalize_display(PGRAPHState *pg)
{
    PGRAPHGLState *r = pg->gl_renderer_state;

    int m = retro_atomic_exchange_int(
        &r->disp_post_middle,
        retro_atomic_load_relaxed_int(&r->disp_post_middle) & 3);
    if (m & DISP_POST_NEW) {
        disp_post_release(&ui.slot[m & 3].post);
    }
    for (unsigned i = 0; i < ARRAY_SIZE(ui.slot); i++) {
        glDeleteSync(retro_atomic_exchange_ptr(&ui.slot[i].presented, NULL));
        glDeleteTextures(1, &ui.slot[i].tex);
    }
    glDeleteTextures(1, &ui.pvideo_tex);
    glDeleteVertexArrays(1, &ui.vao);
    glDeleteFramebuffers(1, &ui.fbo);
    glDeleteProgram(ui.prog);
    memset(&ui, 0, sizeof(ui));
    ui.cur = -1;
    scratch_finalize(&r->pvideo_scratch);
}

/* Render thread. Post the scanout to the UI thread
 * when it changed. Returns false without a scanout surface (VGA path);
 * *fresh tells whether a ticket was posted. */
static bool post_scanout(NV2AState *d, bool *fresh)
{
    PGRAPHGLState *r = d->pgraph.gl_renderer_state;
    VGADisplayParams vga_display_params;
    d->vga.get_params(&d->vga, &vga_display_params);

    *fresh = false;
    SurfaceBinding *surface = pgraph_gl_surface_get_within(
        d, d->pcrtc.start + vga_display_params.line_offset);
    if (surface == NULL || !surface->color) {
        surface = pgraph_gl_compose_scanout(d);
    }
    if (surface == NULL || !surface->color || !surface->width ||
        !surface->height) {
        r->disp_last_surface = NULL;
        if (retro_atomic_load_relaxed_int(&r->disp_shown)) {
            /* The CRTC left the surfaces (a CPU-drawn frame): an empty ticket
             * sends the UI thread back to the VGA path. */
            retro_atomic_store_relaxed_int(&r->disp_shown, 0);
            DispPost none = { 0 };
            disp_post_ticket(r, &none);
        }
        return false;
    }
    surface->frame_time = d->pgraph.frame_time;

    /* FIXME: Sanity check surface dimensions */

    /* The last ticket already carried this very frame: nothing to do. */
    bool pvideo = (d->pvideo.regs[NV_PVIDEO_BUFFER] & NV_PVIDEO_BUFFER_0_USE) &&
                  d->pvideo.regs[NV_PVIDEO_SIZE_IN] != 0xFFFFFFFF;
    int disp_width, disp_height;
    d->vga.get_resolution(&d->vga, &disp_width, &disp_height);
    bool interlaced = d->vga.cr[NV_PRMCIO_INTERLACE_MODE] !=
                      NV_PRMCIO_INTERLACE_MODE_DISABLED;
    bool gamma_changed = ui_update_gamma();
    if (!gamma_changed && r->disp_last_surface != NULL &&
        surface == r->disp_last_surface &&
        surface->draw_time == r->disp_last_draw_time &&
        !surface->upload_pending && !pvideo && !r->disp_last_pvideo &&
        (int)vga_display_params.line_offset == r->disp_last_line_offset &&
        disp_width == r->disp_last_width &&
        disp_height == r->disp_last_height &&
        interlaced == r->disp_last_interlaced &&
        d->pgraph.surface_scale_factor == r->disp_last_scale) {
        return true;
    }

    pgraph_gl_upload_surface_data(d, surface, !tcg_enabled());

    DispCompose p = {
        .tex = surface->gl_buffer,
        .draw_time = surface->draw_time,
        .width = surface->width,
        .height = surface->height,
        .pitch = surface->pitch,
        .internal_format = surface->fmt.gl_internal_format,
        .format = surface->fmt.gl_format,
        .type = surface->fmt.gl_type,
        .line_offset = vga_display_params.line_offset,
        .disp_width = disp_width,
        .disp_height = disp_height,
        .interlaced = interlaced,
        .scale = d->pgraph.surface_scale_factor,
        .pvideo = pvideo,
    };
    if (pvideo) {
        const uint32_t *regs = d->pvideo.regs;
        p.pv = (DispPvideo){
            .buffer = regs[NV_PVIDEO_BUFFER],
            .size_in = regs[NV_PVIDEO_SIZE_IN],
            .base = regs[NV_PVIDEO_BASE],
            .limit = regs[NV_PVIDEO_LIMIT],
            .offset = regs[NV_PVIDEO_OFFSET],
            .point_in = regs[NV_PVIDEO_POINT_IN],
            .ds_dx = regs[NV_PVIDEO_DS_DX],
            .dt_dy = regs[NV_PVIDEO_DT_DY],
            .point_out = regs[NV_PVIDEO_POINT_OUT],
            .size_out = regs[NV_PVIDEO_SIZE_OUT],
            .format = regs[NV_PVIDEO_FORMAT],
            .color_key = regs[NV_PVIDEO_COLOR_KEY],
        };
    }
    /* Compose before publication. No source image crosses contexts, and
     * the number of image passes is unchanged from frontend composition. */
    unsigned slot = r->disp_post_write;
    ui_resolve(d, &p, slot);
    DispPost post = {
        .tex = ui.slot[slot].tex,
        .draw_time = surface->draw_time,
        .pvideo = pvideo,
        .rendered = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0),
    };
    glFlush();

    disp_post_ticket(r, &post);
    retro_atomic_store_relaxed_int(&r->disp_shown, 1);

    r->disp_last_surface = surface;
    r->disp_last_draw_time = surface->draw_time;
    r->disp_last_line_offset = vga_display_params.line_offset;
    r->disp_last_width = disp_width;
    r->disp_last_height = disp_height;
    r->disp_last_interlaced = interlaced;
    r->disp_last_scale = d->pgraph.surface_scale_factor;
    r->disp_last_pvideo = pvideo;
    *fresh = true;
    return true;
}

/* The UI thread's request path: post, then wake it. */
void pgraph_gl_sync(NV2AState *d)
{
    bool fresh;
    if (!pfifo_scanout_held(d)) {
        post_scanout(d, &fresh);
    }
    pgraph_clear_and_notify(&d->pgraph.sync_complete, &d->pgraph.sync_pending);
}

/* Post on a scanout change (PCRTC_START write) or on the UI thread's
 * re-check; neither waits for this thread. */
void pgraph_gl_present_scanout(NV2AState *d)
{
    bool fresh;
    if (!pfifo_scanout_held(d)) {
        post_scanout(d, &fresh);
    }
}

/* Queue this only when returning the old read slot. It covers every prior
 * frontend blit, including duplicate runs, without a fence/flush per duplicate.
 * Publish the fence before the exchange that returns the slot to the producer. */
static void display_front_release(void)
{
    if (ui.cur < 0) {
        return;
    }
    GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    GLsync old = retro_atomic_exchange_ptr(&ui.slot[ui.cur].presented, fence);
    if (old) {
        glDeleteSync(old);
    }
}

/* UI thread: take the new ticket, if any: this thread's slot is swapped
 * in as the middle one, the new one comes out as this thread's. */
static bool disp_take_post(PGRAPHGLState *r, DispPost *p)
{
    if (!(retro_atomic_load_relaxed_int(&r->disp_post_middle) &
          DISP_POST_NEW)) {
        return false;
    }
    display_front_release();
    int old = retro_atomic_exchange_int(&r->disp_post_middle,
                                        r->disp_post_read);
    if (!(old & DISP_POST_NEW)) {
        /* nothing new after all: the slots were only traded */
        r->disp_post_read = old & 3;
        return false;
    }
    r->disp_post_read = old & 3;
    *p = ui.slot[r->disp_post_read].post;
    return true;
}

int pgraph_gl_get_framebuffer_surface(NV2AState *d,
                                      unsigned *width, unsigned *height)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHGLState *r = pg->gl_renderer_state;

    /* The surface list belongs to the render thread; walking it here
     * raced against insertions and evictions. Only consult the atomic
     * surface/published-picture hints -- the render thread resolves scanout on
     * its own thread and posts it. No surfaces or published picture (early boot)
     * keeps the no-kick behaviour, so this never waits on a renderer with
     * nothing to say. */
    if (!retro_atomic_load_relaxed_int(&r->have_surfaces) && !retro_atomic_load_relaxed_int(&r->disp_shown)) {
        return 0;
    }

    DispPost p;
    bool got = disp_take_post(r, &p);
    if (!got && ui.cur < 0) {
        /* Nothing on screen yet (first frames, VGA text): ask the render
         * thread for a ticket; it is taken when it has been posted, at a
         * later run (this thread waits for nothing). */
        if (!retro_atomic_load_relaxed_int(&pg->sync_pending)) {
            retro_atomic_store_relaxed_int(&pg->sync_pending, 1);
            pfifo_kick(d);
        }
        return 0;
    } else if (!got) {
        /* The front buffer may change without a scanout move (guest CPU
         * writes, video overlay): have the render thread look, later. */
        retro_atomic_store_relaxed_int(&r->disp_check_pending, 1);
        pfifo_kick(d);
    }
    if (got && p.tex == 0) {
        ui.cur = -1;
        got = false;
    }
    if (got) {
        glWaitSync(p.rendered, 0, GL_TIMEOUT_IGNORED);
        glDeleteSync(p.rendered);
        ui.cur = r->disp_post_read;
        g_nv2a_stats.presented_frame_id = p.draw_time;
        if (p.pvideo) {
            retro_atomic_store_relaxed_int(&r->disp_check_pending, 1);
            pfifo_kick(d);
        }
    }
    if (ui.cur < 0) {
        return 0;
    }
    /* Geometry belongs to this resolved image, including its scale and
     * clipping. Never query the GL driver to rediscover known dimensions. */
    if (width) {
        *width = ui.slot[ui.cur].width;
    }
    if (height) {
        *height = ui.slot[ui.cur].height;
    }
    return ui.slot[ui.cur].tex;
}
