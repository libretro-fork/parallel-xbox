/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer: textures
 *
 * Direct3D has no component swizzle, so every guest format but the block
 * compressed ones is decoded on the CPU to four 8-bit channels as the
 * shader expects to sample them. A texture over a colour surface the GPU
 * drew is a copy of that surface, made on the GPU.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include "hw/xbox/nv2a/pgraph/swizzle.h"
#include "hw/xbox/nv2a/pgraph/s3tc.h"
#include <encodings/xxh3.h>

#define TEXTURE_CACHE_ENTRIES 1024
#define SAMPLER_CACHE_ENTRIES 64

enum {
    DEC_BGRA,    /* bytes as they are */
    DEC_BGRX,    /* alpha forced */
    DEC_RGBA,
    DEC_ABGR,    /* bytes a, b, g, r */
    DEC_ARGB,    /* bytes a, r, g, b */
    DEC_1555, DEC_X555, DEC_4444, DEC_565,
    DEC_Y8, DEC_AY8, DEC_A8, DEC_A8Y8, DEC_G8B8, DEC_R8B8, DEC_Y16,
    DEC_CONVERT, /* pgraph_convert_texture_data_into: palette, YUV */
    DEC_R6G5B5,
    DEC_DEPTH16, DEC_DEPTH24,
    DEC_BC
};

typedef struct Decode {
    uint8_t kind;
    DXGI_FORMAT format;
} Decode;

static Decode decode_for(unsigned int f)
{
    Decode dec = { DEC_BGRA, DXGI_FORMAT_B8G8R8A8_UNORM };

    switch (f) {
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X8R8G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_X8R8G8B8:
        dec.kind = DEC_BGRX;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8B8G8R8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A8B8G8R8:
        dec.kind = DEC_RGBA;
        dec.format = DXGI_FORMAT_R8G8B8A8_UNORM;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_B8G8R8A8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_B8G8R8A8:
        dec.kind = DEC_ARGB;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R8G8B8A8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_R8G8B8A8:
        dec.kind = DEC_ABGR;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A1R5G5B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A1R5G5B5:
        dec.kind = DEC_1555;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X1R5G5B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_X1R5G5B5:
        dec.kind = DEC_X555;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A4R4G4B4:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A4R4G4B4:
        dec.kind = DEC_4444;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R5G6B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_R5G6B5:
        dec.kind = DEC_565;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_Y8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_Y8:
        dec.kind = DEC_Y8;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_AY8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_AY8:
        dec.kind = DEC_AY8;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A8:
        dec.kind = DEC_A8;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8Y8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A8Y8:
        dec.kind = DEC_A8Y8;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8:
        dec.kind = DEC_G8B8;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R8B8:
        dec.kind = DEC_R8B8;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_Y16:
        dec.kind = DEC_Y16;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_I8_A8R8G8B8:
        dec.kind = DEC_CONVERT;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_CR8YB8CB8YA8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_YB8CR8YA8CB8:
        dec.kind = DEC_CONVERT;
        dec.format = DXGI_FORMAT_R8G8B8A8_UNORM;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R6G5B5:
        dec.kind = DEC_R6G5B5;
        dec.format = DXGI_FORMAT_R8G8B8A8_SNORM;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_DEPTH_Y16_FIXED:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FIXED:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT:
        dec.kind = DEC_DEPTH16;
        dec.format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FIXED:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FLOAT:
        dec.kind = DEC_DEPTH24;
        dec.format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT1_A1R5G5B5:
        dec.kind = DEC_BC;
        dec.format = DXGI_FORMAT_BC1_UNORM;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT23_A8R8G8B8:
        dec.kind = DEC_BC;
        dec.format = DXGI_FORMAT_BC2_UNORM;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT45_A8R8G8B8:
        dec.kind = DEC_BC;
        dec.format = DXGI_FORMAT_BC3_UNORM;
        break;
    default:
        break;
    }
    return dec;
}

static unsigned host_texel_bytes(Decode dec)
{
    return dec.format == DXGI_FORMAT_R32G32B32A32_FLOAT ? 16 : 4;
}

#define PUT(b, g, r, a) \
    do { \
        dst[0] = (uint8_t)(b); \
        dst[1] = (uint8_t)(g); \
        dst[2] = (uint8_t)(r); \
        dst[3] = (uint8_t)(a); \
    } while (0)

/* n texels of unswizzled guest data to host texels */
static void decode_row(Decode dec, unsigned f, const uint8_t *src,
                       uint8_t *dst, unsigned n)
{
    unsigned x;

    switch (dec.kind) {
    case DEC_BGRA:
    case DEC_RGBA:
        memcpy(dst, src, (size_t)n * 4);
        return;
    case DEC_BGRX:
        for (x = 0; x < n; x++, src += 4, dst += 4) {
            PUT(src[0], src[1], src[2], 255);
        }
        return;
    case DEC_ARGB:
        for (x = 0; x < n; x++, src += 4, dst += 4) {
            PUT(src[3], src[2], src[1], src[0]);
        }
        return;
    case DEC_ABGR:
        for (x = 0; x < n; x++, src += 4, dst += 4) {
            PUT(src[1], src[2], src[3], src[0]);
        }
        return;
    case DEC_1555:
    case DEC_X555:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            unsigned p = lduw_le_p(src);
            unsigned b = p & 31, g = (p >> 5) & 31, r = (p >> 10) & 31;

            PUT((b << 3) | (b >> 2), (g << 3) | (g >> 2), (r << 3) | (r >> 2),
                (dec.kind == DEC_X555 || (p & 0x8000)) ? 255 : 0);
        }
        return;
    case DEC_4444:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            unsigned p = lduw_le_p(src);

            PUT((p & 15) * 17, ((p >> 4) & 15) * 17, ((p >> 8) & 15) * 17,
                (p >> 12) * 17);
        }
        return;
    case DEC_565:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            unsigned p = lduw_le_p(src);
            unsigned b = p & 31, g = (p >> 5) & 63, r = p >> 11;

            PUT((b << 3) | (b >> 2), (g << 2) | (g >> 4), (r << 3) | (r >> 2),
                255);
        }
        return;
    case DEC_Y8:
        for (x = 0; x < n; x++, dst += 4) {
            PUT(src[x], src[x], src[x], 255);
        }
        return;
    case DEC_AY8:
        for (x = 0; x < n; x++, dst += 4) {
            PUT(src[x], src[x], src[x], src[x]);
        }
        return;
    case DEC_A8:
        for (x = 0; x < n; x++, dst += 4) {
            PUT(255, 255, 255, src[x]);
        }
        return;
    case DEC_A8Y8:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            PUT(src[0], src[0], src[0], src[1]);
        }
        return;
    case DEC_G8B8:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            PUT(src[0], src[1], src[0], src[1]);
        }
        return;
    case DEC_R8B8:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            PUT(src[0], src[0], src[1], src[1]);
        }
        return;
    case DEC_Y16:
        for (x = 0; x < n; x++, src += 2, dst += 4) {
            PUT(src[1], src[1], src[1], 255);
        }
        return;
    case DEC_R6G5B5:
        /* three signed bytes a texel from the shared conversion */
        for (x = 0; x < n; x++, src += 3, dst += 4) {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = 127;
        }
        return;
    case DEC_DEPTH16:
        for (x = 0; x < n; x++, src += 2, dst += 16) {
            float v[4];

            v[0] = lduw_le_p(src) / 65535.0f;
            v[1] = 0.0f;
            v[2] = f == NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT
                 ? 1.0f : 0.0f;
            v[3] = 0.0f;
            memcpy(dst, v, 16);
        }
        return;
    case DEC_DEPTH24:
        for (x = 0; x < n; x++, src += 4, dst += 16) {
            float v[4];

            v[0] = ((uint32_t)ldl_le_p(src) >> 8) / 16777215.0f;
            v[1] = 1.0f;
            v[2] = 0.0f;
            v[3] = 0.0f;
            memcpy(dst, v, 16);
        }
        return;
    default:
        memset(dst, 0, (size_t)n * 4);
    }
}

/* --- Upload ---------------------------------------------------------------- */

typedef struct Upload {
    PGRAPHD3D11State *r;
    Decode dec;
    TextureShape s;
    const uint8_t *palette;
    D3D11_SUBRESOURCE_DATA *sub;
    unsigned n_sub;
    uint8_t *pool;       /* decoded levels, one after another */
    size_t pool_at, pool_size;
} Upload;

static uint8_t *pool_take(Upload *u, size_t size)
{
    uint8_t *p;

    if (u->pool_at + size > u->pool_size) {
        return NULL;
    }
    p = u->pool + u->pool_at;
    u->pool_at += (size + 15) & ~(size_t)15;
    return p;
}

/* one level of one face or volume; returns the guest bytes it took */
static size_t decode_level(Upload *u, const uint8_t *data, unsigned w,
                           unsigned h, unsigned depth, bool linear)
{
    unsigned bpp = kelvin_color_format_info_map[u->s.color_format]
                       .bytes_per_pixel;
    unsigned tb = host_texel_bytes(u->dec), y, z;
    D3D11_SUBRESOURCE_DATA *sub = &u->sub[u->n_sub++];
    uint8_t *out;
    size_t taken;

    if (u->dec.kind == DEC_BC) {
        unsigned bw = MAX(1, (w + 3) / 4), bh = MAX(1, (h + 3) / 4);
        unsigned block = u->dec.format == DXGI_FORMAT_BC1_UNORM ? 8 : 16;

        sub->pSysMem = data;
        sub->SysMemPitch = bw * block;
        sub->SysMemSlicePitch = bw * bh * block;
        return (size_t)bw * bh * block * depth;
    }
    out = pool_take(u, (size_t)w * h * depth * tb);
    sub->pSysMem = out;
    sub->SysMemPitch = w * tb;
    sub->SysMemSlicePitch = w * h * tb;
    if (!out) {
        return 0;
    }
    if (u->dec.kind == DEC_CONVERT || u->dec.kind == DEC_R6G5B5) {
        unsigned pitch = linear ? u->s.pitch : w * bpp;
        size_t csize = pgraph_converted_texture_size(u->s, w, h, depth);
        uint8_t *conv = u->dec.kind == DEC_CONVERT ? out
                      : pool_take(u, csize);

        const uint8_t *src = data;

        if (!conv) {
            return 0;
        }
        if (!linear) {
            /* the converter reads rows: the swizzled ones in order first */
            uint8_t *flat = pool_take(u, (size_t)w * h * depth * bpp);

            if (!flat) {
                return 0;
            }
            unswizzle_box(data, w, h, depth, flat, w * bpp, w * h * bpp, bpp);
            src = flat;
        }
        pgraph_convert_texture_data_into(u->s, src, u->palette, w, h, depth,
                                         pitch, pitch * h, conv);
        if (u->dec.kind == DEC_R6G5B5) {
            for (y = 0; y < h; y++) {
                decode_row(u->dec, u->s.color_format,
                           conv + (size_t)y * w * 3,
                           out + (size_t)y * w * tb, w);
            }
        }
        return linear ? (size_t)pitch * h : (size_t)w * h * depth * bpp;
    }
    if (linear) {
        for (y = 0; y < h; y++) {
            decode_row(u->dec, u->s.color_format,
                       data + (size_t)y * u->s.pitch,
                       out + (size_t)y * w * tb, w);
        }
        return (size_t)u->s.pitch * h;
    }
    taken = (size_t)w * h * depth * bpp;
    {
        uint8_t *flat = pool_take(u, taken);

        if (!flat) {
            return taken;
        }
        unswizzle_box(data, w, h, depth, flat, w * bpp, w * h * bpp, bpp);
        for (z = 0; z < depth; z++) {
            for (y = 0; y < h; y++) {
                decode_row(u->dec, u->s.color_format,
                           flat + ((size_t)z * h + y) * w * bpp,
                           out + ((size_t)z * h + y) * w * tb, w);
            }
        }
    }
    return taken;
}

static void texture_upload(NV2AState *d, D3D11Texture *t,
                           const uint8_t *data, const uint8_t *palette)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    TextureShape s = t->key.state;
    bool linear = kelvin_color_format_info_map[s.color_format].linear;
    unsigned levels = linear ? 1 : MAX(1, s.levels);
    unsigned faces = s.cubemap ? 6 : 1, face, level;
    D3D11_SUBRESOURCE_DATA sub[6 * 16];
    Upload u;
    HRESULT hr;
    size_t texels = 0;
    unsigned w, h, dp;

    memset(&u, 0, sizeof(u));
    memset(sub, 0, sizeof(sub));
    u.r = r;
    u.dec = decode_for(s.color_format);
    u.s = s;
    u.palette = palette;
    u.sub = sub;
    if (levels > 16) {
        levels = 16;
    }
    /* block compressed tops are whole blocks here */
    if (u.dec.kind == DEC_BC && ((s.width | s.height) & 3)) {
        levels = 1;
        if (s.width < 4 || s.height < 4) {
            return;
        }
    }
    for (level = 0, w = s.width, h = s.height, dp = MAX(1, s.depth);
         level < levels; level++) {
        texels += (size_t)w * h * dp;
        w = MAX(1, w / 2);
        h = MAX(1, h / 2);
        dp = MAX(1, dp / 2);
    }
    /* decoded texels, plus the unswizzled or converted copy of the top */
    u.pool_size = (texels * host_texel_bytes(u.dec) +
                   texels * 8 + 96 * levels) * faces + 4096;
    u.pool = pgraph_d3d11_scratch(r, u.pool_size);
    for (face = 0; face < faces; face++) {
        const uint8_t *p = data;

        if (s.cubemap) {
            p += face * pgraph_get_cubemap_face_length(pg, s);
        }
        for (level = 0, w = s.width, h = s.height, dp = MAX(1, s.depth);
             level < levels; level++) {
            p += decode_level(&u, p, w, h,
                              s.dimensionality == 3 ? dp : 1, linear);
            w = MAX(1, w / 2);
            h = MAX(1, h / 2);
            dp = MAX(1, dp / 2);
        }
    }
    if (s.dimensionality == 3) {
        D3D11_TEXTURE3D_DESC desc;

        memset(&desc, 0, sizeof(desc));
        desc.Width = s.width;
        desc.Height = s.height;
        desc.Depth = MAX(1, s.depth);
        desc.MipLevels = levels;
        desc.Format = u.dec.format;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        hr = ID3D11Device_CreateTexture3D(r->device, &desc, sub,
                                          (ID3D11Texture3D **)&t->tex);
    } else {
        D3D11_TEXTURE2D_DESC desc;

        memset(&desc, 0, sizeof(desc));
        desc.Width = s.width;
        desc.Height = s.height;
        desc.MipLevels = levels;
        desc.ArraySize = faces;
        desc.Format = u.dec.format;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = s.cubemap ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;
        hr = ID3D11Device_CreateTexture2D(r->device, &desc, sub,
                                          (ID3D11Texture2D **)&t->tex);
    }
    if (!pgraph_d3d11_check(hr, "texture")) {
        t->tex = NULL;
        return;
    }
    hr = ID3D11Device_CreateShaderResourceView(r->device, t->tex, NULL,
                                               &t->srv);
    pgraph_d3d11_check(hr, "texture view");
}

/* --- Cache ----------------------------------------------------------------- */

static void texture_release(D3D11Texture *t)
{
    if (t->srv) {
        ID3D11ShaderResourceView_Release(t->srv);
        t->srv = NULL;
    }
    if (t->tex) {
        ID3D11Resource_Release(t->tex);
        t->tex = NULL;
    }
}

static void texture_entry_init(Lru *lru, LruNode *node, const void *key)
{
    D3D11Texture *t = container_of(node, D3D11Texture, node);

    memcpy(&t->key, key, sizeof(t->key));
    t->tex = NULL;
    t->srv = NULL;
    t->possibly_dirty = false;
}

static void texture_entry_post_evict(Lru *lru, LruNode *node)
{
    PGRAPHD3D11State *r = container_of(lru, PGRAPHD3D11State, texture_cache);
    D3D11Texture *t = container_of(node, D3D11Texture, node);
    int i;

    for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
        if (r->texture_bindings[i] == t) {
            r->texture_bindings[i] = NULL;
            r->texture_srvs[i] = NULL;
        }
    }
    texture_release(t);
}

static bool texture_entry_compare(Lru *lru, LruNode *node, const void *key)
{
    D3D11Texture *t = container_of(node, D3D11Texture, node);

    return memcmp(&t->key, key, sizeof(t->key));
}

void pgraph_d3d11_mark_textures_possibly_dirty(NV2AState *d, hwaddr addr,
                                               hwaddr size)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    int i;

    for (i = 0; i < TEXTURE_CACHE_ENTRIES; i++) {
        D3D11Texture *t = &r->texture_entries[i];

        if (!t->tex) {
            continue;
        }
        if (pgraph_vram_ranges_overlap(t->key.vram_addr, t->key.length, addr,
                                       size) ||
            (t->key.palette_length &&
             pgraph_vram_ranges_overlap(t->key.palette_addr,
                                        t->key.palette_length, addr, size))) {
            t->possibly_dirty = true;
        }
    }
}

/* --- Samplers -------------------------------------------------------------- */

static void state_entry_init(Lru *lru, LruNode *node, const void *key)
{
    D3D11StateObject *o = container_of(node, D3D11StateObject, node);

    memcpy(o->key, key, sizeof(o->key));
    o->object = NULL;
}

static void state_entry_post_evict(Lru *lru, LruNode *node)
{
    D3D11StateObject *o = container_of(node, D3D11StateObject, node);

    if (o->object) {
        IUnknown_Release(o->object);
        o->object = NULL;
    }
}

static bool state_entry_compare(Lru *lru, LruNode *node, const void *key)
{
    D3D11StateObject *o = container_of(node, D3D11StateObject, node);

    return memcmp(o->key, key, sizeof(o->key));
}

void pgraph_d3d11_state_cache_init(Lru *lru, D3D11StateObject **entries,
                                   unsigned count)
{
    unsigned i;

    lru_init(lru);
    *entries = g_malloc0_n(count, sizeof(D3D11StateObject));
    for (i = 0; i < count; i++) {
        lru_add_free(lru, &(*entries)[i].node);
    }
    lru->init_node = state_entry_init;
    lru->compare_nodes = state_entry_compare;
    lru->post_node_evict = state_entry_post_evict;
}

D3D11StateObject *pgraph_d3d11_state_lookup(Lru *lru, const uint32_t key[8])
{
    uint64_t hash = xxh3_64((const uint8_t *)key, 8 * sizeof(uint32_t), 0);

    return container_of(lru_lookup(lru, hash, key), D3D11StateObject, node);
}

static D3D11_TEXTURE_ADDRESS_MODE address_mode(unsigned a)
{
    switch (a) {
    case 2:
        return D3D11_TEXTURE_ADDRESS_MIRROR;
    case 3:
    case 5:
        return D3D11_TEXTURE_ADDRESS_CLAMP;
    case 4:
        return D3D11_TEXTURE_ADDRESS_BORDER;
    default:
        return D3D11_TEXTURE_ADDRESS_WRAP;
    }
}

static D3D11StateObject *sampler_for(PGRAPHState *pg, int i,
                                     const TextureShape *s)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    uint32_t filter = pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4);
    uint32_t address = pgraph_reg_r(pg, NV_PGRAPH_TEXADDRESS0 + i * 4);
    uint32_t border = pgraph_reg_r(pg, NV_PGRAPH_BORDERCOLOR0 + i * 4);
    uint32_t key[8] = { 0 };
    D3D11StateObject *o;

    key[0] = filter & (NV_PGRAPH_TEXFILTER0_MIN | NV_PGRAPH_TEXFILTER0_MAG |
                       NV_PGRAPH_TEXFILTER0_MIPMAP_LOD_BIAS);
    key[1] = address & (NV_PGRAPH_TEXADDRESS0_ADDRU |
                        NV_PGRAPH_TEXADDRESS0_ADDRV |
                        NV_PGRAPH_TEXADDRESS0_ADDRP);
    key[2] = border;
    key[3] = s->min_mipmap_level | (s->max_mipmap_level << 8) |
             ((s->levels > 1) << 16);
    key[4] = (uint32_t)r->lod_bias8;
    o = pgraph_d3d11_state_lookup(&r->sampler_cache, key);
    if (!o->object) {
        D3D11_SAMPLER_DESC desc;
        unsigned min = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MIN);
        unsigned mag = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MAG);
        bool min_linear = min == 2 || min == 4 || min == 6 || min == 7;
        bool mip_linear = min == 5 || min == 6;
        bool mipped = min >= 3 && min <= 6 && s->levels > 1;

        memset(&desc, 0, sizeof(desc));
        desc.Filter = (D3D11_FILTER)((min_linear ? 0x10 : 0) |
                                     (mag == 2 || mag == 4 ? 0x4 : 0) |
                                     (mip_linear ? 0x1 : 0));
        desc.AddressU = address_mode(
            GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRU));
        desc.AddressV = address_mode(
            GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRV));
        desc.AddressW = address_mode(
            GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRP));
        desc.MipLODBias = pgraph_convert_lod_bias_to_float(
            GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MIPMAP_LOD_BIAS)) +
                          (float)r->lod_bias8 / 256.0f;
        desc.MaxAnisotropy = 1;
        desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        desc.BorderColor[0] = ((border >> 16) & 0xff) / 255.0f;
        desc.BorderColor[1] = ((border >> 8) & 0xff) / 255.0f;
        desc.BorderColor[2] = (border & 0xff) / 255.0f;
        desc.BorderColor[3] = (border >> 24) / 255.0f;
        desc.MinLOD = mipped ? (float)s->min_mipmap_level : 0.0f;
        desc.MaxLOD = mipped ? (float)s->max_mipmap_level : 0.0f;
        pgraph_d3d11_check(ID3D11Device_CreateSamplerState(
                               r->device, &desc,
                               (ID3D11SamplerState **)&o->object),
                           "sampler");
    }
    return o;
}

/* --- Binding --------------------------------------------------------------- */

/* A texture over a colour surface the GPU drew: the surface itself, or
 * where it is the bound target or its format has no alpha, a copy. */
static ID3D11ShaderResourceView *surface_view(NV2AState *d, D3D11Surface *s,
                                              const TextureShape *state)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    bool opaque;

    switch (state->color_format) {
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8R8G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A8R8G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A1R5G5B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A1R5G5B5:
        opaque = false;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X8R8G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_X8R8G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R5G6B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_R5G6B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X1R5G5B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_X1R5G5B5:
        opaque = true;
        break;
    default:
        return NULL;
    }
    if (!s->color || s->format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        state->cubemap || state->dimensionality != 2 ||
        state->width != s->width || state->height != s->height ||
        kelvin_color_format_info_map[state->color_format].bytes_per_pixel !=
            s->bpp ||
        kelvin_color_format_info_map[state->color_format].linear ==
            s->swizzle) {
        return NULL;
    }
    if (!opaque && s != r->color_binding) {
        return s->srv;
    }
#ifdef PGRAPH_KEEPS_DRAWS
    if (s != r->color_binding) {
        if (!s->opaque_srv) {
            x12_view(r->device, X12_SRV, s->tex, X12_SRV_OPAQUE,
                     (void **)&s->opaque_srv);
        }
        if (s->opaque_srv) {
            return s->opaque_srv;
        }
        /* a device without such a view: a copy, as on Direct3D 11 */
    }
#endif
    if (!s->copy_tex) {
        D3D11_TEXTURE2D_DESC desc;

        ID3D11Texture2D_GetDesc(s->tex, &desc);
        if (!pgraph_d3d11_check(ID3D11Device_CreateTexture2D(
                                    r->device, &desc, NULL, &s->copy_tex),
                                "surface copy")) {
            return NULL;
        }
        ID3D11Device_CreateRenderTargetView(
            r->device, (ID3D11Resource *)s->copy_tex, NULL, &s->copy_rtv);
        ID3D11Device_CreateShaderResourceView(
            r->device, (ID3D11Resource *)s->copy_tex, NULL, &s->copy_srv);
        s->copy_time = -1;
    }
    if (s->copy_time != s->draw_time || s->copy_opaque != opaque) {
        if (opaque) {
            pgraph_d3d11_blit(r, s->srv, s->copy_rtv, SURF_W(s),
                              SURF_H(s), true);
        } else {
            ID3D11DeviceContext_CopyResource(r->ctx,
                                             (ID3D11Resource *)s->copy_tex,
                                             (ID3D11Resource *)s->tex);
        }
        s->copy_time = s->draw_time;
        s->copy_opaque = opaque;
    }
    return s->copy_srv;
}

/* Whether t is what these registers ask for, its memory not written since */
static bool texture_is(const D3D11Texture *t, const D3D11TextureFound *f)
{
    return t && t->srv && !t->possibly_dirty && t->key.vram_addr == f->addr &&
           t->key.palette_addr == f->palette_addr &&
           t->key.palette_length == f->palette_length &&
           !memcmp(&t->key.state, &f->state, sizeof(f->state));
}

/* The textures last met under a hash of where they are, the later of them
 * first. *t: one that is this and whose memory was not written since. A
 * texture that is not found has all its memory hashed again, so two that
 * take turns at a place have room, and the textures of a game, which lie at
 * like distances, are spread by the whole of their address. */
static D3D11Texture **texture_memo(PGRAPHD3D11State *r,
                                   const D3D11TextureFound *f,
                                   D3D11Texture **t)
{
    uint32_t at = ((uint32_t)(f->addr >> 6) ^
                   (uint32_t)(f->palette_addr >> 6) * 0x85ebca6bu ^
                   f->state.color_format << 24 ^ f->state.levels << 20) *
                  0x9e3779b1u;
    D3D11Texture **two = r->texture_memo[at >> 16 & (D3D11_TEXTURE_MEMO - 1)];
    int i;

    for (i = 0; i < 2; i++) {
        if (texture_is(two[i], f)) {
            *t = two[i];
            return two;
        }
    }
    *t = NULL;
    return two;
}

/* What unit i's registers say, from when they last said so */
static D3D11TextureFound *texture_find(PGRAPHState *pg, int i)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    uint32_t words[PGRAPH_TEXTURE_WORDS + 1];
    D3D11TextureFound *f;
    uint64_t h = 0;
    unsigned k;

    pgraph_texture_words(pg, i, words);
    words[PGRAPH_TEXTURE_WORDS] = (uint32_t)r->lod_bias8;
    for (k = 0; k < ARRAY_SIZE(words); k++) {
        h = (h ^ words[k]) * 0x9e3779b97f4a7c15ull;
        h ^= h >> 32;
    }
    f = &r->texture_found[h & (D3D11_TEXTURES_FOUND - 1)];
    if (!f->used || memcmp(f->words, words, sizeof(words))) {
        memcpy(f->words, words, sizeof(words));
        f->used = true;
        f->state = pgraph_get_texture_shape(pg, i);
        f->addr = pgraph_get_texture_phys_addr(pg, i);
        f->palette_addr = pgraph_get_texture_palette_phys_addr_length(
            pg, i, &f->palette_length);
        f->length = pgraph_get_texture_length(pg, &f->state);
        if (f->state.color_format !=
            NV097_SET_TEXTURE_FORMAT_COLOR_SZ_I8_A8R8G8B8) {
            f->palette_addr = f->palette_length = 0;
        }
        f->sampler = NULL;
        f->texture = NULL;
    }
    if (!f->sampler || !f->sampler->object ||
        f->sampler->node.hash != f->sampler_hash) {
        f->sampler = sampler_for(pg, i, &f->state);
        f->sampler_hash = f->sampler->node.hash;
    }
    return f;
}

void pgraph_d3d11_bind_textures(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    ID3D11ShaderResourceView *srvs[NV2A_MAX_TEXTURES];
    ID3D11SamplerState *samplers[NV2A_MAX_TEXTURES];
    int i;

    for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
        D3D11TextureFound *f;
        hwaddr addr, palette_addr;
        size_t length, palette_length;
        D3D11Texture *t, **memo;
        D3D11Surface *s;
        D3D11TextureKey key;
        bool dirty;

        srvs[i] = NULL;
        samplers[i] = NULL;
        r->texture_scale[i] = 1;
        if (!pgraph_is_texture_enabled(pg, i)) {
            r->texture_bindings[i] = NULL;
            r->texture_srvs[i] = NULL;
            continue;
        }
        f = texture_find(pg, i);
        addr = f->addr;
        length = f->length;
        palette_addr = f->palette_addr;
        palette_length = f->palette_length;
#ifdef PGRAPH_D3D9
        r->texture_size[i][0] = (float)f->state.width;
        r->texture_size[i][1] = (float)f->state.height;
#endif
        samplers[i] = (ID3D11SamplerState *)f->sampler->object;
        if (addr >= memory_region_size(d->vram) ||
            length > memory_region_size(d->vram) - addr || !f->state.width ||
            !f->state.height) {
            r->texture_bindings[i] = NULL;
            continue;
        }
        /* what the GPU drew there */
        s = pgraph_d3d11_surface_get(d, addr);
        if (s && s->draw_dirty) {
            ID3D11ShaderResourceView *v = surface_view(d, s, &f->state);

            if (v) {
                srvs[i] = v;
#ifdef PGRAPH_D3D9
                r->texture_size[i][0] = (float)SURF_W(s);
                r->texture_size[i][1] = (float)SURF_H(s);
#endif
                r->texture_bindings[i] = NULL;
                r->texture_scale[i] =
                    kelvin_color_format_info_map[f->state.color_format].linear
                        ? (float)s->scale8 / 256.0f : 1.0f;
                pg->texture_dirty[i] = true; /* looked at again next draw */
                continue;
            }
        }
        pgraph_d3d11_download_surfaces_in_range_if_dirty(d, addr, length);
        if (palette_length) {
            /* a palette the GPU drew */
            pgraph_d3d11_download_surfaces_in_range_if_dirty(
                d, palette_addr, palette_length);
        }
        dirty = memory_region_test_and_clear_dirty(d->vram, addr, length,
                                                   DIRTY_MEMORY_NV2A_TEX);
        if (palette_length &&
            memory_region_test_and_clear_dirty(d->vram, palette_addr,
                                               palette_length,
                                               DIRTY_MEMORY_NV2A_TEX)) {
            pgraph_d3d11_mark_textures_possibly_dirty(d, palette_addr,
                                                      palette_length);
        }
        if (dirty) {
            pgraph_d3d11_mark_textures_possibly_dirty(d, addr, length);
        }
        t = f->texture;
        if (texture_is(t, f)) {
            if (r->texture_bindings[i] != t) {
                lru_use_node(&r->texture_cache, &t->node);
                r->texture_bindings[i] = t;
            }
            t->draw_time = pg->draw_time;
            pg->texture_dirty[i] = false;
            srvs[i] = t->srv;
            continue;
        }
        memo = texture_memo(r, f, &t);
        if (t) {
            /* one of before, its memory not written since: a draw that
             * changes textures hashes none of them again */
            lru_lookup(&r->texture_cache, t->node.hash, &t->key);
            t->draw_time = pg->draw_time;
            r->texture_bindings[i] = f->texture = t;
            pg->texture_dirty[i] = false;
            srvs[i] = t->srv;
            continue;
        }
        memset(&key, 0, sizeof(key));
        key.state = f->state;
        key.vram_addr = addr;
        key.length = length;
        key.scale = 1;
        key.data_hash = xxh3_64(
            d->vram_ptr + addr, pgraph_texture_hash_length(f->state, length), 0);
        if (palette_length) {
            key.palette_addr = palette_addr;
            key.palette_length = palette_length;
            key.data_hash ^= xxh3_64(d->vram_ptr + palette_addr,
                                     palette_length, 1);
        }
        t = container_of(
            lru_lookup(&r->texture_cache,
                       xxh3_64((const uint8_t *)&key, sizeof(key), 0), &key),
            D3D11Texture, node);
        if (!t->tex) {
            int64_t from = cost_now();

            texture_upload(d, t, d->vram_ptr + addr,
                           palette_length ? d->vram_ptr + palette_addr : NULL);
            pgraph_d3d11_cost(COST_TEXTURE, from);
        }
        t->possibly_dirty = false;
        if (memo[0] != t) {
            memo[1] = memo[0];
            memo[0] = t;
        }
        t->draw_time = pg->draw_time;
        r->texture_bindings[i] = f->texture = t;
        pg->texture_dirty[i] = false;
        srvs[i] = t->srv;
    }
    if (memcmp(srvs, r->texture_srvs, sizeof(srvs))) {
        memcpy(r->texture_srvs, srvs, sizeof(srvs));
        ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0,
                                                 NV2A_MAX_TEXTURES, srvs);
    }
    if (memcmp(samplers, r->texture_samplers, sizeof(samplers))) {
        memcpy(r->texture_samplers, samplers, sizeof(samplers));
        ID3D11DeviceContext_PSSetSamplers(r->ctx, 0, NV2A_MAX_TEXTURES,
                                          samplers);
    }
}

void pgraph_d3d11_init_textures(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    int i;

    lru_init(&r->texture_cache);
    r->texture_entries = g_malloc0_n(TEXTURE_CACHE_ENTRIES,
                                     sizeof(D3D11Texture));
    for (i = 0; i < TEXTURE_CACHE_ENTRIES; i++) {
        lru_add_free(&r->texture_cache, &r->texture_entries[i].node);
    }
    r->texture_cache.init_node = texture_entry_init;
    r->texture_cache.compare_nodes = texture_entry_compare;
    r->texture_cache.post_node_evict = texture_entry_post_evict;
    r->texture_found = g_malloc0_n(D3D11_TEXTURES_FOUND,
                                   sizeof(D3D11TextureFound));
    pgraph_d3d11_state_cache_init(&r->sampler_cache, &r->sampler_entries,
                                  SAMPLER_CACHE_ENTRIES);
    memory_region_set_client_dirty(d->vram, 0, memory_region_size(d->vram),
                                   DIRTY_MEMORY_NV2A_TEX);
}

void pgraph_d3d11_finalize_textures(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    lru_flush(&r->texture_cache);
    g_free(r->texture_entries);
    r->texture_entries = NULL;
    lru_flush(&r->sampler_cache);
    g_free(r->sampler_entries);
    r->sampler_entries = NULL;
    g_free(r->texture_found);
    r->texture_found = NULL;
    memset(r->texture_bindings, 0, sizeof(r->texture_bindings));
    memset(r->texture_memo, 0, sizeof(r->texture_memo));
    memset(r->texture_srvs, 0, sizeof(r->texture_srvs));
    memset(r->texture_samplers, 0, sizeof(r->texture_samplers));
}
