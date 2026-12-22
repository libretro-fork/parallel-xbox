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

XemuLibretroD3D11 xemu_libretro_d3d11;

static void slot_release(PGRAPHD3D11State *r, unsigned i)
{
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

    if (r->present[i].tex && r->present[i].width == width &&
        r->present[i].height == height) {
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
    if (SUCCEEDED(ID3D11Texture2D_QueryInterface(r->present[i].tex,
                                                 &xemu_IID_IDXGIResource,
                                                 (void **)&res))) {
        IDXGIResource_GetSharedHandle(res, &shared);
        IDXGIResource_Release(res);
    }
    desc.BindFlags = 0;
    desc.MiscFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                 &r->present[i].staging);
    r->present[i].width = width;
    r->present[i].height = height;
    f->shared = shared;
    f->width = width;
    f->height = height;
    f->serial++;
    f->pixels = g_realloc(f->pixels, (size_t)width * height * 4);
    return true;
}

/* the framebuffer the CPU drew, where the CRTC points at no surface */
static bool present_from_ram(NV2AState *d, unsigned slot)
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

void pgraph_d3d11_present(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    VGADisplayParams params;
    D3D11Surface *s;
    unsigned slot = r->present_next;
    XemuD3D11Frame *f;
    int cpu;
    bool inputs;

    /* not over the frame the frontend is showing */
    if ((unsigned)retro_atomic_load_relaxed_int(&xemu_libretro_d3d11.held) ==
        slot + 1) {
        slot = (slot + 1) % XEMU_D3D11_FRAME_SLOTS;
    }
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
        if (s == r->disp_last_surface &&
            s->draw_time == r->disp_last_draw_time && !s->upload_pending) {
            return; /* the frame already out */
        }
        if (s->upload_pending) {
            /* the CPU drew over it: RAM is the picture */
            pgraph_d3d11_surface_update(d, false, false, false);
            if (!present_from_ram(d, slot)) {
                return;
            }
            r->disp_last_surface = NULL;
        } else {
            if (!slot_prepare(r, slot, SURF_W(s),
                              SURF_H(s))) {
                return;
            }
            ID3D11DeviceContext_CopyResource(
                r->ctx, (ID3D11Resource *)r->present[slot].tex,
                (ID3D11Resource *)s->tex);
            inputs = r->motion && slot_inputs(r, slot, s);
            s->frame_time = pg->frame_time;
            r->disp_last_surface = s;
            r->disp_last_draw_time = s->draw_time;
        }
    } else {
        r->disp_last_surface = NULL;
        if (!present_from_ram(d, slot)) {
            return;
        }
    }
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
        pgraph_d3d11_motion_jitter(r, &f->jitter_x, &f->jitter_y);
        f->inputs = f->motion && f->depth ? (r->motion_reset ? 2 : 1) : 0;
        r->motion_reset = false;
    } else if (r->motion) {
        r->motion_reset = true;
    }
    if (r->motion) {
        pgraph_d3d11_motion_frame(r);
    }
    /* submitted before the other device is told of it */
    ID3D11DeviceContext_Flush(r->ctx);
    r->present_count++;
    retro_atomic_store_release_int(&xemu_libretro_d3d11.latest,
                                   (int)((r->present_count << 2) | slot));
    r->present_next = (slot + 1) % XEMU_D3D11_FRAME_SLOTS;
}

void pgraph_d3d11_init_display(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    r->present_next = 0;
    r->present_count = 0;
    r->disp_last_surface = NULL;
    r->disp_cpu_frames = 0;
    retro_atomic_store_release_int(&xemu_libretro_d3d11.latest, 0);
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
}
