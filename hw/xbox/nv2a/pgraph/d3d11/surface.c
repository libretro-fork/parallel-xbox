/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer: the guest's surfaces
 *
 * A colour surface is a B8G8R8A8 render target whatever its guest format
 * (B8 and G8B8 keep one and two channels); pixels change layout on the CPU
 * when they cross to or from guest memory, and so does the scale: a
 * download or an upload is the rare path. Zeta is D16 or D24S8.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include "hw/xbox/nv2a/pgraph/swizzle.h"
#include "system/tcg.h"
#include "qemu/main-loop.h"
#include "ui/xemu-settings.h"

static void surface_download(NV2AState *d, D3D11Surface *s);

/* --- Pixels between guest memory and the host texture ------------------- */

static inline uint32_t expand5(uint32_t v)
{
    return (v << 3) | (v >> 2);
}

static inline uint32_t expand6(uint32_t v)
{
    return (v << 2) | (v >> 4);
}

/* A mapped D24S8 word has the depth in its low 24 bits. Wine's Direct3D
 * maps OpenGL's word, the stencil low, which is the guest's own: found out
 * once, at init (zeta_probe). */
static bool zeta_words_as_guest;

static void zeta_probe(PGRAPHD3D11State *r)
{
    D3D11_TEXTURE2D_DESC desc;
    D3D11_DEPTH_STENCIL_VIEW_DESC vd;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *tex = NULL, *staging = NULL;
    ID3D11DepthStencilView *dsv = NULL;

    zeta_words_as_guest = false;
    memset(&desc, 0, sizeof(desc));
    desc.Width = desc.Height = 4;
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R24G8_TYPELESS;
    desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    memset(&vd, 0, sizeof(vd));
    vd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    vd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    if (SUCCEEDED(ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                               &tex)) &&
        SUCCEEDED(ID3D11Device_CreateDepthStencilView(
            r->device, (ID3D11Resource *)tex, &vd, &dsv))) {
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                                   &staging))) {
            ID3D11DeviceContext_ClearDepthStencilView(
                r->ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f,
                0xA5);
            ID3D11DeviceContext_CopyResource(r->ctx,
                                             (ID3D11Resource *)staging,
                                             (ID3D11Resource *)tex);
            if (SUCCEEDED(ID3D11DeviceContext_Map(
                    r->ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0,
                    &m))) {
                zeta_words_as_guest = ldl_le_p(m.pData) == 0xA5;
                ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)staging,
                                          0);
            }
        }
    }
    if (staging) {
        ID3D11Texture2D_Release(staging);
    }
    if (dsv) {
        ID3D11DepthStencilView_Release(dsv);
    }
    if (tex) {
        ID3D11Texture2D_Release(tex);
    }
}

/* one guest row to n host pixels, each guest pixel scale times */
static void row_to_host(const D3D11Surface *s, const uint8_t *src,
                        uint8_t *dst, unsigned n)
{
    unsigned x, k, scale = 1; /* stretched by the caller */

    if (s->color) {
        switch (s->guest_format) {
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_X1R5G5B5_Z1R5G5B5:
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_X1R5G5B5_O1R5G5B5:
            for (x = 0; x < n; x++) {
                uint32_t p = lduw_le_p(src + x * 2);
                uint32_t v = expand5(p & 31) | (expand5((p >> 5) & 31) << 8) |
                             (expand5((p >> 10) & 31) << 16) |
                             ((p & 0x8000) ? 0xff000000u : 0);

                for (k = 0; k < scale; k++, dst += 4) {
                    stl_le_p(dst, v);
                }
            }
            return;
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_R5G6B5:
            for (x = 0; x < n; x++) {
                uint32_t p = lduw_le_p(src + x * 2);
                uint32_t v = expand5(p & 31) | (expand6((p >> 5) & 63) << 8) |
                             (expand5((p >> 11) & 31) << 16) | 0xff000000u;

                for (k = 0; k < scale; k++, dst += 4) {
                    stl_le_p(dst, v);
                }
            }
            return;
        default:
            break;
        }
    } else if (s->bpp == 4 && !zeta_words_as_guest) {
        /* guest z24 above s8; host D24S8 has the stencil above */
        for (x = 0; x < n; x++) {
            uint32_t p = ldl_le_p(src + x * 4);
            uint32_t v = (p >> 8) | (p << 24);

            for (k = 0; k < scale; k++, dst += 4) {
                stl_le_p(dst, v);
            }
        }
        return;
    }
    if (scale == 1) {
        memcpy(dst, src, (size_t)n * s->bpp);
        return;
    }
    for (x = 0; x < n; x++) {
        for (k = 0; k < scale; k++, dst += s->bpp) {
            memcpy(dst, src + x * s->bpp, s->bpp);
        }
    }
}

/* n guest pixels from a host row, the first of each scale taken */
static void row_to_guest(const D3D11Surface *s, const uint8_t *src,
                         uint8_t *dst, unsigned n)
{
    unsigned x, scale = 1;

    if (s->color) {
        switch (s->guest_format) {
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_X1R5G5B5_Z1R5G5B5:
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_X1R5G5B5_O1R5G5B5:
            for (x = 0; x < n; x++) {
                uint32_t v = ldl_le_p(src + (size_t)x * scale * 4);

                stw_le_p(dst + x * 2,
                         ((v >> 3) & 31) | (((v >> 11) & 31) << 5) |
                         (((v >> 19) & 31) << 10) | ((v >> 31) << 15));
            }
            return;
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_R5G6B5:
            for (x = 0; x < n; x++) {
                uint32_t v = ldl_le_p(src + (size_t)x * scale * 4);

                stw_le_p(dst + x * 2,
                         ((v >> 3) & 31) | (((v >> 10) & 63) << 5) |
                         (((v >> 19) & 31) << 11));
            }
            return;
        default:
            break;
        }
    } else if (s->bpp == 4 && !zeta_words_as_guest) {
        for (x = 0; x < n; x++) {
            uint32_t v = ldl_le_p(src + (size_t)x * scale * 4);

            stl_le_p(dst + x * 4, (v << 8) | (v >> 24));
        }
        return;
    }
    if (scale == 1) {
        memcpy(dst, src, (size_t)n * s->bpp);
        return;
    }
    for (x = 0; x < n; x++) {
        memcpy(dst + x * s->bpp, src + (size_t)x * scale * s->bpp, s->bpp);
    }
}

static unsigned host_bpp(const D3D11Surface *s)
{
    if (s->color) {
        return s->format == DXGI_FORMAT_B8G8R8A8_UNORM ? 4 : s->bpp;
    }
    return s->bpp;
}

static ID3D11Texture2D *make_staging(PGRAPHD3D11State *r,
                                     const D3D11Surface *s, bool write)
{
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D *t = NULL;

    memset(&desc, 0, sizeof(desc));
    desc.Width = SURF_W(s);
    desc.Height = SURF_H(s);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = s->format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = write ? D3D11_CPU_ACCESS_WRITE
                                : D3D11_CPU_ACCESS_READ;
    pgraph_d3d11_check(ID3D11Device_CreateTexture2D(r->device, &desc, NULL,
                                                    &t),
                       "staging texture");
    return t;
}

/* --- The list ------------------------------------------------------------ */

D3D11Surface *pgraph_d3d11_surface_get(NV2AState *d, hwaddr addr)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s;

    QTAILQ_FOREACH (s, &r->surfaces, entry) {
        if (s->vram_addr == addr) {
            return s;
        }
    }
    return NULL;
}

D3D11Surface *pgraph_d3d11_surface_get_within(NV2AState *d, hwaddr addr)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s;

    QTAILQ_FOREACH (s, &r->surfaces, entry) {
        if (addr >= s->vram_addr && addr < s->vram_addr + s->size) {
            return s;
        }
    }
    return NULL;
}

/* PGRAPHCpuAccess's ahead bitmap from the surfaces as they are */
static void refresh_any_dirty(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s;
    int any = 0;

    pgraph_cpu_ahead_begin(&d->pgraph);
    QTAILQ_FOREACH (s, &r->surfaces, entry) {
        if (s->draw_dirty) {
            any = 1;
            pgraph_cpu_ahead_add(&d->pgraph, s->vram_addr, s->size);
        }
    }
    pgraph_cpu_ahead_commit(&d->pgraph);
    retro_atomic_store_relaxed_int(&r->surfaces_any_dirty, any);
}

static void surface_mark_ahead(NV2AState *d, D3D11Surface *s)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;

    pgraph_cpu_ahead_mark(&d->pgraph, s->vram_addr, s->size);
    retro_atomic_store_relaxed_int(&r->surfaces_any_dirty, 1);
    if (s->watch_read_off && s->access_cb) {
        s->watch_read_off = false;
        mem_access_callback_set_flags(qemu_get_cpu(0), s->access_cb,
                                      BP_MEM_READ | BP_MEM_WRITE);
    }
}

void pgraph_d3d11_set_surface_dirty(PGRAPHState *pg, bool color, bool zeta)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    NV2AState *d = container_of(pg, NV2AState, pgraph);

    pg->surface_color.draw_dirty |= color;
    pg->surface_zeta.draw_dirty |= zeta;
    if (r->color_binding && color) {
        r->color_binding->draw_dirty = true;
        r->color_binding->frame_time = pg->frame_time;
        surface_mark_ahead(d, r->color_binding);
    }
    if (r->zeta_binding && zeta) {
        r->zeta_binding->draw_dirty = true;
        r->zeta_binding->frame_time = pg->frame_time;
        surface_mark_ahead(d, r->zeta_binding);
    }
}

/* The emulator thread, the guest about to touch a surface's memory: no
 * lock and, unless a surface there is ahead of RAM, no wait
 * (PGRAPHCpuAccess). */
static void surface_access_callback(void *opaque, MemoryRegion *mr,
                                    hwaddr addr, hwaddr len, bool write)
{
    NV2AState *d = (NV2AState *)opaque;
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    bool bql;

    if (!write && !retro_atomic_load_relaxed_int(&r->surfaces_any_dirty)) {
        return;
    }
    if (!pgraph_cpu_access(&d->pgraph, addr, len, write)) {
        return;
    }
    /* release: dl_addr and dl_len (pgraph_cpu_access) before it */
    retro_atomic_store_release_int(&d->pgraph.cpu.dl_pending, 1);
    pfifo_kick(d);
    bql = bql_locked();
    if (bql) {
        bql_unlock();
    }
    pgraph_wait_until_clear(&r->downloads_complete,
                            &d->pgraph.cpu.dl_pending);
    if (bql) {
        bql_lock();
    }
}

static void surface_destroy(NV2AState *d, D3D11Surface *s)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    int i;

    if (r->color_binding == s) {
        r->color_binding = NULL;
        r->targets_dirty = true;
    }
    if (r->zeta_binding == s) {
        r->zeta_binding = NULL;
        r->targets_dirty = true;
    }
    /* a view of it may be bound as a texture */
    for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
        if (s->srv && r->texture_srvs[i] == s->srv) {
            r->texture_srvs[i] = NULL;
            d->pgraph.texture_dirty[i] = true;
        }
    }
    if (tcg_enabled() && s->access_cb) {
        mem_access_callback_remove_by_ref(qemu_get_cpu(0), s->access_cb);
    }
    if (r->disp_last_surface == s) {
        r->disp_last_surface = NULL;
    }
    QTAILQ_REMOVE(&r->surfaces, s, entry);
    {
        D3D11Surface *o;

        QTAILQ_FOREACH (o, &r->surfaces, entry) {
            if (o->zeta_with == s) {
                o->zeta_with = NULL;
            }
        }
    }
    if (s->mv_rtv) {
        ID3D11RenderTargetView_Release(s->mv_rtv);
    }
    if (s->mv_tex) {
        ID3D11Texture2D_Release(s->mv_tex);
    }
    if (s->copy_srv) {
        for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
            if (r->texture_srvs[i] == s->copy_srv) {
                r->texture_srvs[i] = NULL;
                d->pgraph.texture_dirty[i] = true;
            }
        }
        ID3D11ShaderResourceView_Release(s->copy_srv);
    }
#ifdef PGRAPH_D3D12
    if (s->opaque_srv) {
        for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
            if (r->texture_srvs[i] == s->opaque_srv) {
                r->texture_srvs[i] = NULL;
                d->pgraph.texture_dirty[i] = true;
            }
        }
        ID3D11ShaderResourceView_Release(s->opaque_srv);
    }
#endif
    if (s->readback) {
        ID3D11Texture2D_Release(s->readback);
    }
    if (s->copy_rtv) {
        ID3D11RenderTargetView_Release(s->copy_rtv);
    }
    if (s->copy_tex) {
        ID3D11Texture2D_Release(s->copy_tex);
    }
    if (s->rtv) {
        ID3D11RenderTargetView_Release(s->rtv);
    }
    if (s->dsv) {
        ID3D11DepthStencilView_Release(s->dsv);
    }
    if (s->srv) {
        ID3D11ShaderResourceView_Release(s->srv);
    }
    if (s->tex) {
        ID3D11Texture2D_Release(s->tex);
    }
    g_free(s);
}

/* out of the way of a new surface: what it drew goes to RAM first */
static void surface_evict(NV2AState *d, D3D11Surface *s)
{
    if (s->draw_dirty) {
        d->pgraph.d3d11_renderer_state->replaced_readbacks++;
        surface_download(d, s);
    }
    surface_destroy(d, s);
}

static D3D11Surface *surface_create(NV2AState *d, const D3D11Surface *target)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s, *other, *next;
    D3D11_TEXTURE2D_DESC desc;
    HRESULT hr;

    QTAILQ_FOREACH_SAFE (other, &r->surfaces, entry, next) {
        if (pgraph_vram_ranges_overlap(other->vram_addr, other->size,
                                       target->vram_addr, target->size)) {
            surface_evict(d, other);
        }
    }
    s = g_malloc(sizeof(*s));
    *s = *target;
    s->readback = NULL;
    s->mv_tex = NULL;
    s->mv_rtv = NULL;
    s->zeta_with = NULL;
    memset(&desc, 0, sizeof(desc));
    desc.Width = SURF_W(s);
    desc.Height = SURF_H(s);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = s->format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = s->color ? D3D11_BIND_RENDER_TARGET |
                                D3D11_BIND_SHADER_RESOURCE
                              : D3D11_BIND_DEPTH_STENCIL;
    hr = ID3D11Device_CreateTexture2D(r->device, &desc, NULL, &s->tex);
    if (!pgraph_d3d11_check(hr, "surface texture")) {
        g_free(s);
        return NULL;
    }
    if (s->color) {
        hr = ID3D11Device_CreateRenderTargetView(
            r->device, (ID3D11Resource *)s->tex, NULL, &s->rtv);
        pgraph_d3d11_check(hr, "surface target view");
        hr = ID3D11Device_CreateShaderResourceView(
            r->device, (ID3D11Resource *)s->tex, NULL, &s->srv);
        pgraph_d3d11_check(hr, "surface resource view");
    } else {
        D3D11_DEPTH_STENCIL_VIEW_DESC dv;

        memset(&dv, 0, sizeof(dv));
        dv.Format = s->bpp == 2 ? DXGI_FORMAT_D16_UNORM
                                : DXGI_FORMAT_D24_UNORM_S8_UINT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        hr = ID3D11Device_CreateDepthStencilView(
            r->device, (ID3D11Resource *)s->tex, &dv, &s->dsv);
        pgraph_d3d11_check(hr, "surface depth view");
    }
    QTAILQ_INSERT_TAIL(&r->surfaces, s, entry);
    s->access_cb = NULL;
    if (tcg_enabled() && s->width && s->height) {
        s->access_cb = mem_access_callback_insert(
            qemu_get_cpu(0), d->vram, s->vram_addr, s->size,
            &surface_access_callback, d);
    }
    return s;
}

/* --- Guest memory and back ------------------------------------------------ */

void *pgraph_d3d11_scratch(PGRAPHD3D11State *r, size_t size)
{
    if (size > r->scratch_size) {
        r->scratch = g_realloc(r->scratch, size);
        r->scratch_size = size;
    }
    return r->scratch;
}

static void surface_upload(NV2AState *d, D3D11Surface *s)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    unsigned hb = host_bpp(s), hw = SURF_W(s);
    unsigned hh = SURF_H(s), y, x, last = ~0u;
    size_t host_pitch = (size_t)hw * hb;
    size_t guest_size = (size_t)s->height * s->width * s->bpp;
    uint8_t *buf = pgraph_d3d11_scratch(
        r, host_pitch * hh + guest_size + (size_t)s->width * 4);
    uint8_t *host = buf + guest_size;
    uint8_t *one = host + host_pitch * hh; /* a guest row, a pixel each */
    const uint8_t *src = d->vram_ptr + s->vram_addr;
    unsigned src_pitch = s->pitch;

    s->upload_pending = false;
    if (!s->tex || !s->width || !s->height) {
        return;
    }
    if (s->swizzle) {
        unswizzle_rect(src, s->width, s->height, buf, s->width * s->bpp,
                       s->bpp);
        src = buf;
        src_pitch = s->width * s->bpp;
    }
    /* each host pixel from the guest pixel it lies in */
    for (y = 0; y < hh; y++) {
        unsigned gy = MIN(s->height - 1, (y << 8) / s->scale8);
        uint8_t *row = host + (size_t)y * host_pitch;

        if (gy == last) {
            memcpy(row, row - host_pitch, host_pitch);
            continue;
        }
        last = gy;
        if (s->scale8 == 256) {
            row_to_host(s, src + (size_t)gy * src_pitch, row, s->width);
            continue;
        }
        row_to_host(s, src + (size_t)gy * src_pitch, one, s->width);
        for (x = 0; x < hw; x++) {
            memcpy(row + (size_t)x * hb,
                   one + (size_t)MIN(s->width - 1, (x << 8) / s->scale8) * hb,
                   hb);
        }
    }
    if (s->color) {
        ID3D11DeviceContext_UpdateSubresource(
            r->ctx, (ID3D11Resource *)s->tex, 0, NULL, host,
            (UINT)host_pitch, 0);
    } else {
        /* a depth texture takes its contents from a copy alone */
        ID3D11Texture2D *st = make_staging(r, s, true);
        D3D11_MAPPED_SUBRESOURCE m;

        if (st && SUCCEEDED(ID3D11DeviceContext_Map(
                r->ctx, (ID3D11Resource *)st, 0, D3D11_MAP_WRITE, 0, &m))) {
            for (y = 0; y < hh; y++) {
                memcpy((uint8_t *)m.pData + (size_t)y * m.RowPitch,
                       host + (size_t)y * host_pitch, host_pitch);
            }
            ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)st, 0);
            ID3D11DeviceContext_CopyResource(
                r->ctx, (ID3D11Resource *)s->tex, (ID3D11Resource *)st);
        }
        if (st) {
            ID3D11Texture2D_Release(st);
        }
    }
    s->draw_dirty = false;
}

static void surface_download(NV2AState *d, D3D11Surface *s)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    ID3D11Texture2D *st;
    D3D11_MAPPED_SUBRESOURCE m;
    uint8_t *dst = d->vram_ptr + s->vram_addr;
    unsigned y;

    s->download_pending = false;
    s->draw_dirty = false;
    if (!s->tex || !s->width || !s->height) {
        return;
    }
    if (!s->readback) {
        /* kept: a surface read once is read again */
        s->readback = make_staging(r, s, false);
    }
    st = s->readback;
    if (!st) {
        return;
    }
    ID3D11DeviceContext_CopyResource(r->ctx, (ID3D11Resource *)st,
                                     (ID3D11Resource *)s->tex);
    if (SUCCEEDED(ID3D11DeviceContext_Map(r->ctx, (ID3D11Resource *)st, 0,
                                          D3D11_MAP_READ, 0, &m))) {
        /* each guest pixel from the first host pixel of it */
        unsigned hb = host_bpp(s), hw = SURF_W(s), hh = SURF_H(s), x;
        size_t rows = s->swizzle ? (size_t)s->width * s->height * s->bpp : 0;
        uint8_t *buf = pgraph_d3d11_scratch(r, rows + (size_t)s->width * 4);
        uint8_t *one = buf + rows;

        for (y = 0; y < s->height; y++) {
            const uint8_t *row = (const uint8_t *)m.pData +
                                 (size_t)MIN(hh - 1,
                                             d3d_scale(s->scale8, y)) *
                                     m.RowPitch;

            if (s->scale8 != 256) {
                for (x = 0; x < s->width; x++) {
                    memcpy(one + (size_t)x * hb,
                           row + (size_t)MIN(hw - 1,
                                             d3d_scale(s->scale8, x)) * hb,
                           hb);
                }
                row = one;
            }
            row_to_guest(s, row,
                         s->swizzle ? buf + (size_t)y * s->width * s->bpp
                                    : dst + (size_t)y * s->pitch,
                         s->width);
        }
        if (s->swizzle) {
            swizzle_rect(buf, s->width, s->height, dst, s->width * s->bpp,
                         s->bpp);
        }
        ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)st, 0);
    }
    memory_region_set_client_dirty(d->vram, s->vram_addr, s->size,
                                   DIRTY_MEMORY_VGA);
    memory_region_set_client_dirty(d->vram, s->vram_addr, s->size,
                                   DIRTY_MEMORY_NV2A_TEX);
}

void pgraph_d3d11_surface_download_if_dirty(NV2AState *d, D3D11Surface *s)
{
    if (s->draw_dirty) {
        surface_download(d, s);
    }
}

void pgraph_d3d11_download_surfaces_in_range_if_dirty(NV2AState *d,
                                                      hwaddr start,
                                                      hwaddr size)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s;

    QTAILQ_FOREACH (s, &r->surfaces, entry) {
        if (s->draw_dirty &&
            pgraph_vram_ranges_overlap(s->vram_addr, s->size, start, size)) {
            surface_download(d, s);
        }
    }
    refresh_any_dirty(d);
}

void pgraph_d3d11_download_dirty_surfaces(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s;

    QTAILQ_FOREACH (s, &r->surfaces, entry) {
        pgraph_d3d11_surface_download_if_dirty(d, s);
    }
    refresh_any_dirty(d);
}

/* The GPU thread, before a method: the CPU's writes to surfaces mark them
 * for an upload, its reads of clean ones stop their read watch, and a
 * download it asked for is done (PGRAPHCpuAccess) */
void pgraph_d3d11_cpu_access_service(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11Surface *s;

    if (pgraph_cpu_take_touched(pg)) {
        QTAILQ_FOREACH (s, &r->surfaces, entry) {
            if (pgraph_cpu_taken_written(pg, s->vram_addr, s->size)) {
                s->upload_pending = true;
                if (!s->watch_read_off && s->access_cb) {
                    s->watch_read_off = true;
                    mem_access_callback_set_flags(qemu_get_cpu(0),
                                                  s->access_cb, 0);
                }
            } else if (!s->draw_dirty &&
                       pgraph_cpu_taken_read(pg, s->vram_addr, s->size)) {
                if (!s->watch_read_off && s->access_cb) {
                    s->watch_read_off = true;
                    mem_access_callback_set_flags(qemu_get_cpu(0),
                                                  s->access_cb, BP_MEM_WRITE);
                }
            }
        }
    }
    /* acquire: the range the requester set before it */
    if (retro_atomic_load_acquire_int(&pg->cpu.dl_pending)) {
        QTAILQ_FOREACH (s, &r->surfaces, entry) {
            if (s->draw_dirty &&
                pgraph_vram_ranges_overlap(s->vram_addr, s->size,
                                           pg->cpu.dl_addr,
                                           pg->cpu.dl_len)) {
                surface_download(d, s);
            }
        }
        refresh_any_dirty(d);
        pgraph_clear_and_notify(&r->downloads_complete, &pg->cpu.dl_pending);
    }
}

/* --- The bound targets ----------------------------------------------------- */

static void populate_target(NV2AState *d, bool color, D3D11Surface *t)
{
    PGRAPHState *pg = &d->pgraph;
    Surface *surface = color ? &pg->surface_color : &pg->surface_zeta;
    hwaddr dma_len;
    uint8_t *data = nv_dma_map(d, color ? pg->dma_color : pg->dma_zeta,
                               &dma_len);
    unsigned width, height;

    memset(t, 0, sizeof(*t));
    if (pg->surface_type == NV097_SET_SURFACE_FORMAT_TYPE_SWIZZLE) {
        width = 1 << pg->surface_shape.log_width;
        height = 1 << pg->surface_shape.log_height;
        t->swizzle = true;
    } else {
        width = pg->surface_shape.clip_width;
        height = pg->surface_shape.clip_height;
    }
    pgraph_apply_anti_aliasing_factor(pg, &width, &height);
    t->color = color;
    t->shape = pg->surface_shape;
    t->vram_addr = (hwaddr)(data - d->vram_ptr) + surface->offset;
    t->dma_addr = (uintptr_t)data;
    t->dma_len = dma_len;
    t->width = width;
    t->height = height;
    t->pitch = surface->pitch;
    t->scale8 = pg->d3d11_renderer_state->scale8;
    t->upload_pending = true;
    t->frame_time = pg->frame_time;
    t->draw_time = pg->draw_time;
    if (color) {
        t->guest_format = pg->surface_shape.color_format;
        switch (t->guest_format) {
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_X1R5G5B5_Z1R5G5B5:
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_X1R5G5B5_O1R5G5B5:
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_R5G6B5:
            t->bpp = 2;
            t->format = DXGI_FORMAT_B8G8R8A8_UNORM;
            break;
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_B8:
            t->bpp = 1;
            t->format = DXGI_FORMAT_R8_UNORM;
            break;
        case NV097_SET_SURFACE_FORMAT_COLOR_LE_G8B8:
            t->bpp = 2;
            t->format = DXGI_FORMAT_R8G8_UNORM;
            break;
        default:
            t->bpp = 4;
            t->format = DXGI_FORMAT_B8G8R8A8_UNORM;
            break;
        }
    } else {
        t->guest_format = pg->surface_shape.zeta_format;
        if (t->guest_format == NV097_SET_SURFACE_FORMAT_ZETA_Z16) {
            t->bpp = 2;
            t->format = DXGI_FORMAT_R16_TYPELESS;
        } else {
            t->bpp = 4;
            t->format = DXGI_FORMAT_R24G8_TYPELESS;
        }
    }
    t->size = (size_t)height * MAX(t->pitch, width * t->bpp);
    if (t->vram_addr >= memory_region_size(d->vram) ||
        t->size > memory_region_size(d->vram) - t->vram_addr) {
        /* nothing of the guest's there: no surface */
        t->width = t->height = 0;
        t->size = 0;
    }
}

static bool surface_matches(const D3D11Surface *s, const D3D11Surface *t)
{
    return s->color == t->color && s->guest_format == t->guest_format &&
           s->width == t->width && s->height == t->height &&
           s->pitch == t->pitch && s->swizzle == t->swizzle &&
           s->scale8 == t->scale8 && s->format == t->format;
}

static void update_surface_part(NV2AState *d, bool upload, bool color)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    Surface *pg_surface = color ? &pg->surface_color : &pg->surface_zeta;
    D3D11Surface **binding = color ? &r->color_binding : &r->zeta_binding;
    D3D11Surface target, *found;
    bool enabled = color ? pg->surface_shape.color_format != 0
                         : pg->surface_shape.zeta_format != 0;

    if (!enabled) {
        if (*binding) {
            *binding = NULL;
            r->targets_dirty = true;
        }
        return;
    }
    if (!upload) {
        if (pg_surface->draw_dirty) {
            /* with the CPU's accesses watched, RAM catches up when it
             * looks (PGRAPHCpuAccess); without, now */
            if (!tcg_enabled() && *binding) {
                pgraph_d3d11_surface_download_if_dirty(d, *binding);
                refresh_any_dirty(d);
            }
            pg_surface->write_enabled_cache = false;
            pg_surface->draw_dirty = false;
        }
        return;
    }
    if (pg_surface->buffer_dirty || !*binding) {
        populate_target(d, color, &target);
        if (!target.width || !target.height) {
            *binding = NULL;
            r->targets_dirty = true;
            return;
        }
        found = pgraph_d3d11_surface_get(d, target.vram_addr);
        if (found && found->swizzle != target.swizzle &&
            found->size == target.size) {
            /* the same picture in another order in RAM: kept, as the
             * other renderers keep it, with no trip to RAM and back */
            found->swizzle = target.swizzle;
        }
        if (found && !surface_matches(found, &target)) {
            surface_evict(d, found);
            found = NULL;
        }
        if (!found) {
            found = surface_create(d, &target);
            if (!found) {
                *binding = NULL;
                r->targets_dirty = true;
                return;
            }
        } else {
            found->shape = target.shape;
        }
        if (*binding != found) {
            *binding = found;
            r->targets_dirty = true;
        }
        pg_surface->buffer_dirty = false;
        if (color || !r->color_binding) {
            pgraph_set_surface_binding_dim(pg, found->width, found->height,
                                           &found->shape);
        }
    }
    if ((*binding)->upload_pending) {
        surface_upload(d, *binding);
        refresh_any_dirty(d);
    }
    (*binding)->frame_time = pg->frame_time;
}

void pgraph_d3d11_surface_update(NV2AState *d, bool upload, bool color_write,
                                 bool zeta_write)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    pg->surface_shape.z_format =
        GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER),
                 NV_PGRAPH_SETUPRASTER_Z_FORMAT);
    color_write = color_write &&
                  (pg->clearing || pgraph_color_write_enabled(pg));
    zeta_write = zeta_write && (pg->clearing || pgraph_zeta_write_enabled(pg));
    if (upload) {
        if (memcmp(&pg->surface_shape, &pg->last_surface_shape,
                   sizeof(SurfaceShape)) &&
            (pg->surface_shape.color_format ||
             pg->surface_shape.zeta_format)) {
            memcpy(&pg->last_surface_shape, &pg->surface_shape,
                   sizeof(SurfaceShape));
            pg->surface_color.buffer_dirty = true;
            pg->surface_zeta.buffer_dirty = true;
        }
        if (pg->surface_color.buffer_dirty && r->color_binding) {
            r->color_binding = NULL;
            r->targets_dirty = true;
        }
        if (color_write) {
            update_surface_part(d, true, true);
        }
        if (pg->surface_zeta.buffer_dirty && r->zeta_binding) {
            r->zeta_binding = NULL;
            r->targets_dirty = true;
        }
        if (zeta_write) {
            update_surface_part(d, true, false);
        }
    } else {
        if ((color_write || pg->surface_color.write_enabled_cache) &&
            pg->surface_color.draw_dirty) {
            update_surface_part(d, false, true);
        }
        if ((zeta_write || pg->surface_zeta.write_enabled_cache) &&
            pg->surface_zeta.draw_dirty) {
            update_surface_part(d, false, false);
        }
    }
    /* targets of one size, or the colour alone: Direct3D takes no other */
    if (r->color_binding && r->zeta_binding &&
        (r->color_binding->width != r->zeta_binding->width ||
         r->color_binding->height != r->zeta_binding->height ||
         r->color_binding->scale8 != r->zeta_binding->scale8)) {
        r->zeta_binding = NULL;
        r->targets_dirty = true;
    }
    if (r->targets_dirty) {
        pgraph_d3d11_bind_targets(r);
    }
}

void pgraph_d3d11_bind_targets(PGRAPHD3D11State *r)
{
    ID3D11RenderTargetView *rtv = r->color_binding ? r->color_binding->rtv
                                                   : NULL;
    ID3D11DepthStencilView *dsv = r->zeta_binding ? r->zeta_binding->dsv
                                                  : NULL;

    if (r->color_binding) {
        int i;

        /* a target leaves the texture slots it was bound to: bound anew
         * at the next draw that samples it */
        for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
            if (r->texture_srvs[i] == r->color_binding->srv
#ifdef PGRAPH_D3D12
                || (r->color_binding->opaque_srv &&
                    r->texture_srvs[i] == r->color_binding->opaque_srv)
#endif
            ) {
                memset(&r->texture_srvs[i], 0xff,
                       sizeof(r->texture_srvs[i]));
            }
        }
    }
    if (r->motion && r->color_binding) {
        D3D11Surface *s = r->color_binding;
        ID3D11RenderTargetView *both[2];

        if (!s->mv_tex && s->format == DXGI_FORMAT_B8G8R8A8_UNORM) {
            D3D11_TEXTURE2D_DESC desc;
            static const float still[4] = { 0, 0, 0, 0 };

            memset(&desc, 0, sizeof(desc));
            desc.Width = SURF_W(s);
            desc.Height = SURF_H(s);
            desc.MipLevels = desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R16G16_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET |
                             D3D11_BIND_SHADER_RESOURCE;
            if (SUCCEEDED(ID3D11Device_CreateTexture2D(r->device, &desc,
                                                       NULL, &s->mv_tex))) {
                ID3D11Device_CreateRenderTargetView(
                    r->device, (ID3D11Resource *)s->mv_tex, NULL,
                    &s->mv_rtv);
            }
            if (s->mv_rtv) {
                ID3D11DeviceContext_ClearRenderTargetView(r->ctx, s->mv_rtv,
                                                          still);
            }
        }
        if (r->zeta_binding) {
            s->zeta_with = r->zeta_binding;
        }
        if (s->mv_rtv) {
            both[0] = rtv;
            both[1] = s->mv_rtv;
            ID3D11DeviceContext_OMSetRenderTargets(r->ctx, 2, both, dsv);
            r->targets_dirty = false;
            return;
        }
    }
    ID3D11DeviceContext_OMSetRenderTargets(r->ctx, 1, &rtv, dsv);
    r->targets_dirty = false;
}

static void reload_scale(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    int factor = g_config.display.quality.surface_scale;

    r->scale8 = r->up_scale8 ? r->up_scale8
                             : (unsigned)(factor < 1 ? 1 : factor) << 8;
    /* for what asks whether the picture is enlarged */
    pg->surface_scale_factor = (r->scale8 + 255) >> 8;
}

void pgraph_d3d11_surface_flush(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11Surface *s, *next;

    QTAILQ_FOREACH_SAFE (s, &r->surfaces, entry, next) {
        surface_evict(d, s);
    }
    reload_scale(pg);
    pg->surface_color.buffer_dirty = true;
    pg->surface_zeta.buffer_dirty = true;
    refresh_any_dirty(d);
    pgraph_d3d11_bind_targets(r);
}

void pgraph_d3d11_set_surface_scale_factor(NV2AState *d, unsigned int scale)
{
    /* taken at the flush the FIFO thread makes of it: every surface again
     * from RAM at the new scale */
    g_config.display.quality.surface_scale = scale < 1 ? 1 : scale;
    retro_atomic_store_relaxed_int(&d->pgraph.flush_pending, 1);
    pfifo_kick(d);
}

unsigned int pgraph_d3d11_get_surface_scale_factor(NV2AState *d)
{
    return d->pgraph.surface_scale_factor;
}

void pgraph_d3d11_init_surfaces(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    QTAILQ_INIT(&r->surfaces);
    reload_scale(pg);
    zeta_probe(r);
    retro_eventcount_init(&r->downloads_complete);
    retro_eventcount_init(&r->dirty_surfaces_download_complete);
    pg->surface_color.buffer_dirty = true;
    pg->surface_zeta.buffer_dirty = true;
}

void pgraph_d3d11_finalize_surfaces(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Surface *s, *next;

    QTAILQ_FOREACH_SAFE (s, &r->surfaces, entry, next) {
        surface_evict(d, s);
    }
    refresh_any_dirty(d);
    g_free(r->scratch);
    r->scratch = NULL;
    r->scratch_size = 0;
}
