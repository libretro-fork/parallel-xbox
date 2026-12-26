/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer: the picture for the front
 *
 * The scanned-out surface is copied into one of a ring of shared textures
 * and its slot published (libretro_shared.h); the front opens them on the
 * frontend's device. Where that device cannot, the frame is read back and
 * handed over as memory.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include <math.h>

XemuLibretroD3D11 xemu_libretro_d3d11;

static void slot_release(PGRAPHD3D11State *r, unsigned i)
{
    if (r->present[i].rtv) {
        ID3D11RenderTargetView_Release(r->present[i].rtv);
        r->present[i].rtv = NULL;
    }
    if (r->present[i].tex) {
        ID3D11Texture2D_Release(r->present[i].tex);
        r->present[i].tex = NULL;
    }
    if (r->present[i].staging) {
        ID3D11Texture2D_Release(r->present[i].staging);
        r->present[i].staging = NULL;
    }
    if (r->present[i].motion) {
        ID3D11Texture2D_Release(r->present[i].motion);
        r->present[i].motion = NULL;
    }
    if (r->present[i].depth) {
        ID3D11Texture2D_Release(r->present[i].depth);
        r->present[i].depth = NULL;
    }
    r->present[i].width = r->present[i].height = 0;
}

static bool slot_prepare(PGRAPHD3D11State *r, unsigned i, unsigned width,
                         unsigned height)
{
    XemuD3D11Frame *f = &xemu_libretro_d3d11.frames[i];
    D3D11_TEXTURE2D_DESC desc;
    IDXGIResource *res = NULL;
    HANDLE shared = NULL;
    /* the frame in memory, for a front that hands it over so */
    bool cpu = retro_atomic_load_relaxed_int(
                   &xemu_libretro_d3d11.cpu_frames) != 0;

    if (r->present[i].tex && r->present[i].width == width &&
        r->present[i].height == height &&
        (!cpu || r->present[i].staging)) {
        return true;
    }
    slot_release(r, i);
    memset(&desc, 0, sizeof(desc));
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    if (FAILED(ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                            &r->present[i].tex))) {
        /* a device without shared textures: the memory path alone */
        desc.MiscFlags = 0;
        if (!pgraph_d3d11_check(ID3D11Device_CreateTexture2D(
                                    r->device, &desc, NULL,
                                    &r->present[i].tex),
                                "present texture")) {
            return false;
        }
    }
    ID3D11Device_CreateRenderTargetView(r->device,
                                        (ID3D11Resource *)r->present[i].tex,
                                        NULL, &r->present[i].rtv);
    if (SUCCEEDED(ID3D11Texture2D_QueryInterface(r->present[i].tex,
                                                 &xemu_IID_IDXGIResource,
                                                 (void **)&res))) {
        IDXGIResource_GetSharedHandle(res, &shared);
        IDXGIResource_Release(res);
    }
    if (cpu) {
        desc.BindFlags = 0;
        desc.MiscFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                     &r->present[i].staging);
        f->pixels = g_realloc(f->pixels, (size_t)width * height * 4);
    }
    r->present[i].width = width;
    r->present[i].height = height;
    f->shared = shared;
    f->width = width;
    f->height = height;
    f->serial++;
    return true;
}

/* a texture to sample of this size and format, kept while they stay */
static bool sampled_texture(PGRAPHD3D11State *r, ID3D11Texture2D **tex,
                            ID3D11ShaderResourceView **srv, unsigned *dims,
                            unsigned width, unsigned height,
                            DXGI_FORMAT format)
{
    D3D11_TEXTURE2D_DESC desc;

    if (*srv && *dims == ((width << 16) | height)) {
        return true;
    }
    if (*srv) {
        ID3D11ShaderResourceView_Release(*srv);
        *srv = NULL;
    }
    if (*tex) {
        ID3D11Texture2D_Release(*tex);
        *tex = NULL;
    }
    memset(&desc, 0, sizeof(desc));
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(ID3D11Device_CreateTexture2D(r->device, &desc, NULL, tex)) ||
        FAILED(ID3D11Device_CreateShaderResourceView(
            r->device, (ID3D11Resource *)*tex, NULL, srv))) {
        return false;
    }
    *dims = (width << 16) | height;
    return true;
}

static bool overlay_on(NV2AState *d)
{
    /* a SIZE_IN of all ones is what games leave in a stopped overlay */
    return (d->pvideo.regs[NV_PVIDEO_BUFFER] & NV_PVIDEO_BUFFER_0_USE) &&
           d->pvideo.regs[NV_PVIDEO_SIZE_IN] != 0xFFFFFFFF;
}

static float overlay_scale(unsigned din_dout, unsigned size)
{
    float in = floorf((float)din_dout * (size - 1) / (1 << 20) + 0.5f);

    return (in + 1.0f) / size;
}

/* The slot's frame from base with the video overlay over it. False when
 * the overlay's registers describe nothing that can be shown. */
static bool overlay_draw(NV2AState *d, unsigned slot,
                         ID3D11ShaderResourceView *base)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    const uint32_t *regs = d->pvideo.regs;
    hwaddr at = (hwaddr)regs[NV_PVIDEO_BASE] + regs[NV_PVIDEO_OFFSET];
    unsigned format = regs[NV_PVIDEO_FORMAT];
    unsigned in_w = GET_MASK(regs[NV_PVIDEO_SIZE_IN],
                             NV_PVIDEO_SIZE_IN_WIDTH);
    unsigned in_h = GET_MASK(regs[NV_PVIDEO_SIZE_IN],
                             NV_PVIDEO_SIZE_IN_HEIGHT);
    unsigned out_w = GET_MASK(regs[NV_PVIDEO_SIZE_OUT],
                              NV_PVIDEO_SIZE_OUT_WIDTH);
    unsigned out_h = GET_MASK(regs[NV_PVIDEO_SIZE_OUT],
                              NV_PVIDEO_SIZE_OUT_HEIGHT);
    unsigned out_x = GET_MASK(regs[NV_PVIDEO_POINT_OUT],
                              NV_PVIDEO_POINT_OUT_X);
    unsigned out_y = GET_MASK(regs[NV_PVIDEO_POINT_OUT],
                              NV_PVIDEO_POINT_OUT_Y);
    unsigned pitch = GET_MASK(format, NV_PVIDEO_FORMAT_PITCH);
    unsigned key = regs[NV_PVIDEO_COLOR_KEY] & 0xFFFFFF, y;
    float sx = 1.0f, sy = 1.0f, per = 256.0f / r->scale8, v[12];
    uint8_t *buf;

    if (!base || !r->present[slot].rtv || !r->overlay_ps || !out_w ||
        !out_h ||
        GET_MASK(format, NV_PVIDEO_FORMAT_COLOR) !=
            NV_PVIDEO_FORMAT_COLOR_LE_CR8YB8CB8YA8) {
        return false;
    }
    if (regs[NV_PVIDEO_DS_DX] != NV_PVIDEO_DIN_DOUT_UNITY) {
        sx = overlay_scale(regs[NV_PVIDEO_DS_DX], out_w);
    }
    if (regs[NV_PVIDEO_DT_DY] != NV_PVIDEO_DIN_DOUT_UNITY) {
        sy = overlay_scale(regs[NV_PVIDEO_DT_DY], out_h);
    }
    /* the hardware caps the input at the output: nothing is scaled */
    if (in_w > out_w) {
        in_w = (unsigned)floorf((float)out_w * sx + 0.5f);
    }
    if (in_h > out_h) {
        in_h = (unsigned)floorf((float)out_h * sy + 0.5f);
    }
    if (!in_w || !in_h || in_w > 4096 || in_h > 4096 || pitch < ((in_w + 1) / 2) * 4 ||
        at >= memory_region_size(d->vram) ||
        (hwaddr)pitch * in_h > memory_region_size(d->vram) - at ||
        !sampled_texture(r, &r->pv_tex, &r->pv_srv, &r->pv_dims, in_w, in_h,
                         DXGI_FORMAT_R8G8B8A8_UNORM)) {
        return false;
    }
    buf = pgraph_d3d11_scratch(r, (size_t)in_w * in_h * 4);
    for (y = 0; y < in_h; y++) {
        pgraph_yuv422_to_rgba(buf + (size_t)y * in_w * 4,
                              d->vram_ptr + at + (size_t)y * pitch, in_w,
                              false);
    }
    ID3D11DeviceContext_UpdateSubresource(
        r->ctx, (ID3D11Resource *)r->pv_tex, 0, NULL, buf, in_w * 4, 0);
    v[0] = out_x / per;
    v[1] = out_y / per;
    v[2] = (out_x + out_w) / per;
    v[3] = (out_y + out_h) / per;
    v[4] = per * sx / in_w;
    v[5] = per * sy / in_h;
    v[6] = GET_MASK(regs[NV_PVIDEO_POINT_IN], NV_PVIDEO_POINT_IN_S) /
           16.0f / in_w;
    v[7] = GET_MASK(regs[NV_PVIDEO_POINT_IN], NV_PVIDEO_POINT_IN_T) /
           8.0f / in_h;
    v[8] = GET_MASK(key, NV_PVIDEO_COLOR_KEY_RED) / 255.0f;
    v[9] = GET_MASK(key, NV_PVIDEO_COLOR_KEY_GREEN) / 255.0f;
    v[10] = GET_MASK(key, NV_PVIDEO_COLOR_KEY_BLUE) / 255.0f;
    v[11] = GET_MASK(format, NV_PVIDEO_FORMAT_DISPLAY) ? 1.0f : 0.0f;
    pgraph_d3d11_overlay(r, base, r->pv_srv, r->present[slot].rtv,
                         r->present[slot].width, r->present[slot].height, v);
    return true;
}

/* the framebuffer the CPU drew, where the CRTC points at no surface */
static bool present_from_ram(NV2AState *d, unsigned slot, bool overlay)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    VGADisplayParams params;
    int width, height, bpp, x;
    unsigned y, hx;
    uint8_t *one;
    unsigned scale8 = r->scale8, hw, hh, last = ~0u;
    size_t out;
    hwaddr addr;
    uint8_t *buf;

    d->vga.get_params(&d->vga, &params);
    d->vga.get_resolution(&d->vga, &width, &height);
    bpp = d->vga.get_bpp(&d->vga);
    addr = d->pcrtc.start;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 ||
        (bpp != 32 && bpp != 16 && bpp != 15) || !params.line_offset ||
        addr >= memory_region_size(d->vram) ||
        (hwaddr)height * params.line_offset >
            memory_region_size(d->vram) - addr) {
        return false;
    }
    hw = d3d_scale_size(scale8, width);
    hh = d3d_scale_size(scale8, height);
    if (!slot_prepare(r, slot, hw, hh)) {
        return false;
    }
    /* what the GPU drew inside the CPU's picture */
    pgraph_d3d11_download_surfaces_in_range_if_dirty(
        d, addr, (hwaddr)height * params.line_offset);
    /* at the surfaces' scale, as the frames from a surface are */
    out = (size_t)hw * 4;
    buf = pgraph_d3d11_scratch(r, out * hh + (size_t)width * 4);
    one = buf + out * hh;
    for (y = 0; y < hh; y++) {
        unsigned gy = MIN((unsigned)height - 1, (y << 8) / scale8);
        const uint8_t *src = d->vram_ptr + addr +
                             (size_t)gy * params.line_offset;
        uint8_t *dst = buf + (size_t)y * out;

        if (gy == last) {
            memcpy(dst, dst - out, out);
            continue;
        }
        last = gy;
        for (x = 0; x < width; x++) {
            uint32_t v;

            if (bpp == 32) {
                v = ldl_le_p(src + x * 4);
            } else {
                unsigned p = lduw_le_p(src + x * 2), rr, g, b;

                if (bpp == 16) {
                    b = p & 31;
                    g = (p >> 5) & 63;
                    rr = p >> 11;
                    g = (g << 2) | (g >> 4);
                } else {
                    b = p & 31;
                    g = (p >> 5) & 31;
                    rr = (p >> 10) & 31;
                    g = (g << 3) | (g >> 2);
                }
                v = ((b << 3) | (b >> 2)) | (g << 8) |
                    (((rr << 3) | (rr >> 2)) << 16) | 0xff000000u;
            }
            stl_le_p(one + (size_t)x * 4, v);
        }
        for (hx = 0; hx < hw; hx++) {
            memcpy(dst + (size_t)hx * 4,
                   one + (size_t)MIN((unsigned)width - 1,
                                     (hx << 8) / scale8) * 4, 4);
        }
    }
    if (overlay &&
        sampled_texture(r, &r->pv_base, &r->pv_base_srv, &r->pv_base_dims,
                        hw, hh, DXGI_FORMAT_B8G8R8A8_UNORM)) {
        /* the overlay pass reads the frame: it cannot be its own target */
        ID3D11DeviceContext_UpdateSubresource(
            r->ctx, (ID3D11Resource *)r->pv_base, 0, NULL, buf, (UINT)out,
            0);
        if (overlay_draw(d, slot, r->pv_base_srv)) {
            return true;
        }
    }
    ID3D11DeviceContext_UpdateSubresource(
        r->ctx, (ID3D11Resource *)r->present[slot].tex, 0, NULL, buf,
        (UINT)out, 0);
    return true;
}

/* The frame's motion vectors and depth into the slot's own textures, for
 * the frontend's upscaler: the surfaces are drawn into again while it
 * reads. False when the frame has none. */
static bool slot_inputs(PGRAPHD3D11State *r, unsigned i, D3D11Surface *s)
{
    D3D11Surface *z = s->zeta_with;
    D3D11_TEXTURE2D_DESC desc;

    if (!s->mv_tex || !z || z->width != s->width ||
        z->height != s->height || z->scale8 != s->scale8) {
        return false;
    }
    if (r->present[i].depth && r->present[i].depth_format != z->format) {
        ID3D11Texture2D_Release(r->present[i].depth);
        r->present[i].depth = NULL;
    }
    memset(&desc, 0, sizeof(desc));
    desc.Width = SURF_W(s);
    desc.Height = SURF_H(s);
    desc.MipLevels = desc.ArraySize = 1;
    desc.SampleDesc.Count = 1;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
    if (!r->present[i].motion) {
        desc.Format = DXGI_FORMAT_R16G16_FLOAT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                     &r->present[i].motion);
    }
    if (!r->present[i].depth) {
        desc.Format = z->format;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                     &r->present[i].depth);
        r->present[i].depth_format = z->format;
    }
    if (!r->present[i].motion || !r->present[i].depth) {
        return false;
    }
    ID3D11DeviceContext_CopyResource(r->ctx,
                                     (ID3D11Resource *)r->present[i].motion,
                                     (ID3D11Resource *)s->mv_tex);
    ID3D11DeviceContext_CopyResource(r->ctx,
                                     (ID3D11Resource *)r->present[i].depth,
                                     (ID3D11Resource *)z->tex);
    return true;
}

#ifdef PGRAPH_KEEPS_DRAWS
/* A slot of the renderer's to draw the next frame into: one that is of the
 * size already if there is, for there are more than are in use. With none,
 * the published frame, if the front has not taken it meanwhile; -1 when it
 * has, and the frame is drawn at the next asking. */
static int slot_pick(PGRAPHD3D11State *r)
{
    int best = -1, i, back;

    r->present_free |= (unsigned)retro_atomic_exchange_int(
        &xemu_libretro_d3d11.returned, 0);
    for (i = 0; i < XEMU_D3D11_FRAME_SLOTS; i++) {
        if ((r->present_free >> i & 1) &&
            (best < 0 || (r->present[i].tex && !r->present[best].tex))) {
            best = i;
        }
    }
    if (best < 0) {
        back = retro_atomic_exchange_int(&xemu_libretro_d3d11.latest, 0);
        if (back) {
            best = back & 7;
            r->present_free |= 1u << best;
            r->disp_last_surface = NULL;
        }
    }
    return best;
}
#endif

void pgraph_d3d11_present(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    VGADisplayParams params;
    D3D11Surface *s;
    unsigned slot = r->present_next;
    XemuD3D11Frame *f;
    int cpu;
    bool inputs, overlay = overlay_on(d);

#ifdef PGRAPH_D3D9
    {
        /* a lost device draws nothing more: the front has the renderer
         * started over on a new one (ui/libretro.c) */
        int lost = x9_lost(r->device);

        if (lost != retro_atomic_load_relaxed_int(&xemu_libretro_d3d11.lost)) {
            retro_atomic_store_relaxed_int(&xemu_libretro_d3d11.lost, lost);
        }
        if (lost) {
            return;
        }
    }
#endif
    pgraph_d3d11_seed_service(pg);
#ifdef PGRAPH_KEEPS_DRAWS
    if (x12_behind(r->ctx)) {
        /* the picture is not whole yet: the last one stays, and this is
         * asked again when a pipeline state comes */
        retro_atomic_store_relaxed_int(&pg->scanout_changed, 1);
        return;
    }
    {
        int pick = slot_pick(r);

        if (pick < 0) {
            return;
        }
        slot = (unsigned)pick;
    }
#else
    /* not over the frame the frontend is showing */
    if ((unsigned)retro_atomic_load_relaxed_int(&xemu_libretro_d3d11.held) ==
        slot + 1) {
        slot = (slot + 1) % XEMU_D3D11_FRAME_SLOTS;
    }
#endif
    f = &xemu_libretro_d3d11.frames[slot];

    d->vga.get_params(&d->vga, &params);
    s = pgraph_d3d11_surface_get_within(d, d->pcrtc.start +
                                               params.line_offset);
    if (s && (!s->color || s->format != DXGI_FORMAT_B8G8R8A8_UNORM ||
              !s->width || !s->height)) {
        s = NULL;
    }
    inputs = !!retro_atomic_load_relaxed_int(&xemu_libretro_d3d11.upscale);
    if (inputs != r->motion) {
        /* the upscaler came or went: the stages are built again as they
         * are met, and the first frame has nothing before it */
        r->motion = inputs;
        retro_atomic_store_relaxed_int(&pgraph_d3d11_motion_wanted, inputs);
        r->shader_binding = NULL;
        r->targets_dirty = true;
        r->motion_reset = true;
    }
    {
        /* the picture at the height the upscaler asks for, whatever the
         * Internal Resolution option says: every surface over again at
         * the scale that makes it so, when that changes */
        unsigned dims = (unsigned)retro_atomic_load_relaxed_int(
            &xemu_libretro_d3d11.render_dims);
        unsigned want = r->up_scale8;
        int bias = r->motion ? retro_atomic_load_relaxed_int(
                                   &xemu_libretro_d3d11.lod_bias8) : 0;

        if (!r->motion) {
            want = 0;
        } else if (s && (dims & 0xffff)) {
            want = ((dims & 0xffff) * 256 + s->height / 2) / s->height;
            want = MIN(MAX(want, 64), 16 * 256);
        }
        if (want != r->up_scale8) {
            r->up_scale8 = want;
            r->motion_reset = true;
            retro_atomic_store_relaxed_int(&pg->flush_pending, 1);
        }
        if (bias != r->lod_bias8) {
            int i;

            r->lod_bias8 = bias;
            pgraph_motion_scale(r->mo, bias);
            for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
                pg->texture_dirty[i] = true;
            }
        }
    }
    inputs = false;
    cpu = retro_atomic_load_relaxed_int(&xemu_libretro_d3d11.cpu_frames);
    if (cpu != r->disp_cpu_frames) {
        /* the front now reads memory: the frame out has none */
        r->disp_cpu_frames = cpu;
        r->disp_last_surface = NULL;
    }
    if (s) {
        /* the overlay's picture changes with no draw to the surface */
        if (s == r->disp_last_surface && !overlay && !r->disp_pvideo &&
            s->draw_time == r->disp_last_draw_time && !s->upload_pending) {
            return; /* the frame already out */
        }
        if (s->upload_pending) {
            /* the CPU drew over it: RAM is the picture */
            pgraph_d3d11_surface_update(d, false, false, false);
            if (!present_from_ram(d, slot, overlay)) {
                return;
            }
            r->disp_last_surface = NULL;
        } else {
            if (!slot_prepare(r, slot, SURF_W(s),
                              SURF_H(s))) {
                return;
            }
            if (!overlay || !overlay_draw(d, slot, s->srv)) {
                ID3D11DeviceContext_CopyResource(
                    r->ctx, (ID3D11Resource *)r->present[slot].tex,
                    (ID3D11Resource *)s->tex);
            }
            inputs = r->motion && slot_inputs(r, slot, s);
            s->frame_time = pg->frame_time;
            r->disp_last_surface = s;
            r->disp_last_draw_time = s->draw_time;
        }
    } else {
        r->disp_last_surface = NULL;
        if (!present_from_ram(d, slot, overlay)) {
            return;
        }
    }
    r->disp_pvideo = overlay;
    if (cpu && r->present[slot].staging) {
        D3D11_MAPPED_SUBRESOURCE m;
        unsigned y;

        ID3D11DeviceContext_CopyResource(
            r->ctx, (ID3D11Resource *)r->present[slot].staging,
            (ID3D11Resource *)r->present[slot].tex);
        if (SUCCEEDED(ID3D11DeviceContext_Map(
                r->ctx, (ID3D11Resource *)r->present[slot].staging, 0,
                D3D11_MAP_READ, 0, &m))) {
            for (y = 0; y < f->height; y++) {
                memcpy(f->pixels + (size_t)y * f->width * 4,
                       (const uint8_t *)m.pData + (size_t)y * m.RowPitch,
                       (size_t)f->width * 4);
            }
            ID3D11DeviceContext_Unmap(
                r->ctx, (ID3D11Resource *)r->present[slot].staging, 0);
        }
    }
    f->inputs = 0;
    if (inputs) {
        IDXGIResource *res = NULL;
        HANDLE h = NULL;

        if (SUCCEEDED(ID3D11Texture2D_QueryInterface(
                r->present[slot].motion, &xemu_IID_IDXGIResource,
                (void **)&res))) {
            IDXGIResource_GetSharedHandle(res, &h);
            IDXGIResource_Release(res);
        }
        f->motion = h;
        h = NULL;
        if (SUCCEEDED(ID3D11Texture2D_QueryInterface(
                r->present[slot].depth, &xemu_IID_IDXGIResource,
                (void **)&res))) {
            IDXGIResource_GetSharedHandle(res, &h);
            IDXGIResource_Release(res);
        }
        f->depth = h;
        f->depth_format =
            r->present[slot].depth_format == DXGI_FORMAT_R16_TYPELESS
                ? DXGI_FORMAT_R16_UNORM
                : DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        /* its own frame's: the next may be under way */
        f->jitter_x = s->mv_jitter[0];
        f->jitter_y = s->mv_jitter[1];
        f->inputs = f->motion && f->depth ? (r->motion_reset ? 2 : 1) : 0;
        r->motion_reset = false;
    } else if (r->motion) {
        r->motion_reset = true;
    }
    if (r->motion) {
        /* a frame of a game that does not flip (renderer.c flip_stall):
         * its draws become the ones before */
        if (!r->motion_flipped) {
            pgraph_d3d11_motion_frame(r);
        }
        r->motion_flipped = false;
    }
    /* submitted before the other device is told of it */
    ID3D11DeviceContext_Flush(r->ctx);
    r->present_count++;
#ifdef PGRAPH_KEEPS_DRAWS
    {
        int back;

        if (!(r->present_count & 0xfffffff)) {
            r->present_count++; /* 0 is no frame */
        }
        f->complete = (unsigned)retro_atomic_load_relaxed_int(
            &xemu_libretro_d3d11.submitted);
        r->present_free &= ~(1u << slot);
        back = retro_atomic_exchange_int(
            &xemu_libretro_d3d11.latest,
            (int)(((r->present_count & 0xfffffff) << 3) | slot));
        if (back) {
            /* a frame nobody took */
            r->present_free |= 1u << (back & 7);
        }
    }
#else
    retro_atomic_store_release_int(&xemu_libretro_d3d11.latest,
                                   (int)((r->present_count << 2) | slot));
    r->present_next = (slot + 1) % XEMU_D3D11_FRAME_SLOTS;
#endif
}

void pgraph_d3d11_init_display(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    r->present_next = 0;
    r->present_count = 0;
    r->disp_last_surface = NULL;
    r->disp_cpu_frames = 0;
    r->present_free = (1u << XEMU_D3D11_FRAME_SLOTS) - 1;
    retro_atomic_store_relaxed_int(&xemu_libretro_d3d11.returned, 0);
    retro_atomic_store_release_int(&xemu_libretro_d3d11.latest, 0);
    retro_atomic_inc_int(&xemu_libretro_d3d11.epoch);
}

void pgraph_d3d11_finalize_display(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    unsigned i;

    /* the front stops reading the slots before they go */
    retro_atomic_store_release_int(&xemu_libretro_d3d11.latest, 0);
    for (i = 0; i < XEMU_D3D11_FRAME_SLOTS; i++) {
        slot_release(r, i);
        xemu_libretro_d3d11.frames[i].shared = NULL;
        xemu_libretro_d3d11.frames[i].serial++;
    }
    if (r->pv_srv) {
        ID3D11ShaderResourceView_Release(r->pv_srv);
    }
    if (r->pv_tex) {
        ID3D11Texture2D_Release(r->pv_tex);
    }
    if (r->pv_base_srv) {
        ID3D11ShaderResourceView_Release(r->pv_base_srv);
    }
    if (r->pv_base) {
        ID3D11Texture2D_Release(r->pv_base);
    }
    r->pv_srv = r->pv_base_srv = NULL;
    r->pv_tex = NULL;
    r->pv_base = NULL;
    r->pv_dims = r->pv_base_dims = 0;
}
