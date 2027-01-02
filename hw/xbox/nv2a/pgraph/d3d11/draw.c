/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer: clears, draws, reports, blits
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include <encodings/xxh3.h>
#include "ui/xemu-settings.h"
#include "hw/xbox/nv2a/pgraph/depth-margin.h"

#define STATE_CACHE_ENTRIES 256
#define VERTEX_BUFFER_BYTES (16u << 20)
/* Whether a draw may start anywhere in the vertex buffer: a vertex's number
 * in its shader does not have the start. With D3D9 and Metal it would. */
#if defined(PGRAPH_D3D9) || defined(PGRAPH_METAL)
#define VERTICES_COUNTED 0
#else
#define VERTICES_COUNTED 1
#endif
#define INDEX_BUFFER_BYTES (4u << 20)

/* --- Own passes ------------------------------------------------------------ */

static const char blit_vs_src[] =
    "#version 450\n"
    "layout(location = 0) out vec2 uv;\n"
#ifdef PGRAPH_D3D9
    /* the vertex's number, from the back (X9_INDEX_LOCATION) */
    "layout(location = 15) in float number;\n"
    "void main() {\n"
    "    float x = number == 1.0 ? 2.0 : 0.0;\n"
    "    float y = number == 2.0 ? 2.0 : 0.0;\n"
#else
    "void main() {\n"
    "    float x = float((gl_VertexIndex & 1) << 1);\n"
    "    float y = float(gl_VertexIndex & 2);\n"
#endif
    "    uv = vec2(x, y);\n"
    "    gl_Position = vec4(x * 2.0 - 1.0, y * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char blit_ps_src[] =
    "#version 450\n"
    "layout(binding = 0) uniform sampler2D tex;\n"
    "layout(location = 0) in vec2 uv;\n"
    "layout(location = 0) out vec4 color;\n"
    "void main() {\n"
    "    color = texture(tex, uv);\n"
    "}\n";

static const char blit_opaque_ps_src[] =
    "#version 450\n"
    "layout(binding = 0) uniform sampler2D tex;\n"
    "layout(location = 0) in vec2 uv;\n"
    "layout(location = 0) out vec4 color;\n"
    "void main() {\n"
    "    color = vec4(texture(tex, uv).rgb, 1.0);\n"
    "}\n";

#ifndef PGRAPH_D3D9
/* a depth surface from a texture of depths */
static const char depth_ps_src[] =
    "#version 450\n"
    "layout(binding = 0) uniform sampler2D tex;\n"
    "layout(location = 0) in vec2 uv;\n"
    "layout(location = 0) out vec4 color;\n"
    "void main() {\n"
    "    color = vec4(0.0);\n"
    "    gl_FragDepth = texture(tex, uv).r;\n"
    "}\n";

/* a D24S8 surface as the guest's words, Z24 above S8, in a B8G8R8A8 one */
static const char zeta_ps_src[] =
    "#version 450\n"
    "layout(binding = 0) uniform sampler2D tex;\n"
    "layout(binding = 1) uniform usampler2D st;\n"
    "layout(location = 0) in vec2 uv;\n"
    "layout(location = 0) out vec4 color;\n"
    "void main() {\n"
    "    uint z = uint(floor(texture(tex, uv).r * 16777215.0 + 0.25));\n"
    "    ivec2 at = ivec2(uv * vec2(textureSize(st, 0)));\n"
#ifdef PGRAPH_METAL /* a view of the stencil has it first */
    "    uint s = texelFetch(st, at, 0).r;\n"
#else
    "    uint s = texelFetch(st, at, 0).g;\n"
#endif
    "    color = vec4(float((z >> 8) & 255u), float(z & 255u),\n"
    "                 float(s & 255u), float((z >> 16) & 255u)) / 255.0;\n"
    "}\n";
#endif

/* The frame with the video overlay over it: inside rect, where the frame
 * has the key colour (or anywhere, unkeyed), the video's pixel. */
static const char overlay_ps_src[] =
    "#version 450\n"
    "layout(binding = 0, std140) uniform Overlay {\n"
    "    vec4 rect;\n"
    "    vec4 map;\n"
    "    vec4 key;\n"
    "};\n"
    "layout(binding = 0) uniform sampler2D tex;\n"
    "layout(binding = 1) uniform sampler2D video;\n"
    "layout(location = 0) in vec2 uv;\n"
    "layout(location = 0) out vec4 color;\n"
    "void main() {\n"
    "    vec2 p = gl_FragCoord.xy;\n"
    "    vec4 c = texture(tex, uv);\n"
    "    vec4 v = texture(video, (p - rect.xy) * map.xy + map.zw);\n"
    "    vec3 d = abs(c.rgb - key.rgb);\n"
    "    bool keyed = key.a == 0.0 || max(d.r, max(d.g, d.b)) < 0.002;\n"
    "    if (p.x >= rect.x && p.y >= rect.y && p.x < rect.z &&\n"
    "        p.y < rect.w && keyed) {\n"
    "        c = v;\n"
    "    }\n"
    "    color = c;\n"
    "}\n";

/* what a pass of the renderer's own left bound is set again by the next
 * draw */
static void invalidate_bindings(PGRAPHD3D11State *r)
{
    r->shader_binding = NULL;
    r->targets_dirty = true;
    r->bound_blend = NULL;
    r->bound_depth = NULL;
    r->bound_raster = NULL;
    r->bound_layout = NULL;
    r->bound_view = false;
    memset(r->texture_srvs, 0xff, sizeof(r->texture_srvs));
    memset(r->texture_samplers, 0xff, sizeof(r->texture_samplers));
}

static void blit_pass(PGRAPHD3D11State *r, ID3D11ShaderResourceView *src,
                      ID3D11ShaderResourceView *src2,
                      ID3D11RenderTargetView *dst,
                      ID3D11DepthStencilView *dsv, unsigned width,
                      unsigned height, ID3D11PixelShader *ps)
{
    D3D11_VIEWPORT vp;
    D3D11_RECT rc;
    ID3D11ShaderResourceView *none[2] = { NULL, NULL }, *srvs[2];
    ID3D11SamplerState *samplers[2];
    unsigned n = src2 ? 2 : 1;

    srvs[0] = src;
    srvs[1] = src2;
    samplers[0] = samplers[1] = r->blit_sampler;
    if (!r->blit_vs || !src || !ps || !(dst || dsv)) {
        return;
    }
    /* not the guest's pixels: none of its counts has them */
    pgraph_d3d11_query_end(r);
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = (float)width;
    vp.Height = (float)height;
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    rc.left = 0;
    rc.top = 0;
    rc.right = (LONG)width;
    rc.bottom = (LONG)height;
    ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0, n, none);
    ID3D11DeviceContext_OMSetRenderTargets(r->ctx, dst ? 1 : 0, &dst, dsv);
    ID3D11DeviceContext_RSSetViewports(r->ctx, 1, &vp);
    ID3D11DeviceContext_RSSetScissorRects(r->ctx, 1, &rc);
    ID3D11DeviceContext_RSSetState(r->ctx, r->blit_raster);
    ID3D11DeviceContext_OMSetDepthStencilState(
        r->ctx, dsv ? r->depth_write : r->blit_depth, 0);
    ID3D11DeviceContext_OMSetBlendState(r->ctx, r->blit_blend, NULL,
                                        0xffffffffu);
    ID3D11DeviceContext_IASetInputLayout(r->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(
        r->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(r->ctx, r->blit_vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(r->ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(r->ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0, n, srvs);
    ID3D11DeviceContext_PSSetSamplers(r->ctx, 0, n, samplers);
    ID3D11DeviceContext_Draw(r->ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0, n, none);
    invalidate_bindings(r);
}

/* src over the whole of dst, of any size: each pixel the nearest one */
void pgraph_d3d11_blit(PGRAPHD3D11State *r, ID3D11ShaderResourceView *src,
                       ID3D11RenderTargetView *dst, unsigned width,
                       unsigned height, bool opaque)
{
    blit_pass(r, src, NULL, dst, NULL, width, height,
              opaque ? r->blit_opaque_ps : r->blit_ps);
}

void pgraph_d3d11_blit_to_depth(PGRAPHD3D11State *r,
                                ID3D11ShaderResourceView *src,
                                ID3D11DepthStencilView *dst, unsigned width,
                                unsigned height)
{
    blit_pass(r, src, NULL, NULL, dst, width, height, r->depth_ps);
}

void pgraph_d3d11_blit_zeta_words(PGRAPHD3D11State *r,
                                  ID3D11ShaderResourceView *depth,
                                  ID3D11ShaderResourceView *stencil,
                                  ID3D11RenderTargetView *dst, unsigned width,
                                  unsigned height)
{
    blit_pass(r, depth, stencil, dst, NULL, width, height, r->zeta_ps);
}

/* --- State objects --------------------------------------------------------- */

static D3D11_BLEND blend_factor(unsigned f, bool alpha)
{
    switch (f) {
    case 0: return D3D11_BLEND_ZERO;
    case 1: return D3D11_BLEND_ONE;
    case 2: return alpha ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_SRC_COLOR;
    case 3: return alpha ? D3D11_BLEND_INV_SRC_ALPHA
                         : D3D11_BLEND_INV_SRC_COLOR;
    case 4: return D3D11_BLEND_SRC_ALPHA;
    case 5: return D3D11_BLEND_INV_SRC_ALPHA;
    case 6: return D3D11_BLEND_DEST_ALPHA;
    case 7: return D3D11_BLEND_INV_DEST_ALPHA;
    case 8: return alpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_DEST_COLOR;
    case 9: return alpha ? D3D11_BLEND_INV_DEST_ALPHA
                         : D3D11_BLEND_INV_DEST_COLOR;
    case 10: return alpha ? D3D11_BLEND_ONE : D3D11_BLEND_SRC_ALPHA_SAT;
    case 12:
    case 14: return D3D11_BLEND_BLEND_FACTOR;
    case 13:
    case 15: return D3D11_BLEND_INV_BLEND_FACTOR;
    default: return D3D11_BLEND_ONE;
    }
}

static D3D11_BLEND_OP blend_op(unsigned e)
{
    switch (e) {
    case 0: return D3D11_BLEND_OP_SUBTRACT;
    case 1:
    case 5: return D3D11_BLEND_OP_REV_SUBTRACT;
    case 3: return D3D11_BLEND_OP_MIN;
    case 4: return D3D11_BLEND_OP_MAX;
    default: return D3D11_BLEND_OP_ADD;
    }
}

static void apply_state(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    uint32_t control_0 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0);
    uint32_t control_1 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_1);
    uint32_t control_2 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_2);
    uint32_t setupraster = pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER);
    uint32_t blend = pgraph_surface_blend(pgraph_reg_r(pg, NV_PGRAPH_BLEND),
                                          pg->surface_shape.color_format);
    uint32_t blendcolor = pgraph_reg_r(pg, NV_PGRAPH_BLENDCOLOR);
    unsigned sfactor = GET_MASK(blend, NV_PGRAPH_BLEND_SFACTOR);
    unsigned dfactor = GET_MASK(blend, NV_PGRAPH_BLEND_DFACTOR);
    unsigned mask =
        ((control_0 & NV_PGRAPH_CONTROL_0_RED_WRITE_ENABLE) ? 1 : 0) |
        ((control_0 & NV_PGRAPH_CONTROL_0_GREEN_WRITE_ENABLE) ? 2 : 0) |
        ((control_0 & NV_PGRAPH_CONTROL_0_BLUE_WRITE_ENABLE) ? 4 : 0) |
        ((control_0 & NV_PGRAPH_CONTROL_0_ALPHA_WRITE_ENABLE) ? 8 : 0);
    uint32_t key[8];
    D3D11StateObject *o;
    float factor[4];
    D3D11_VIEWPORT vp;
    D3D11_RECT rc;
    unsigned vw = pg->surface_binding_dim.width;
    unsigned vh = pg->surface_binding_dim.height;
    unsigned xmin = pg->surface_shape.clip_x, ymin = pg->surface_shape.clip_y;
    unsigned sw = pg->surface_shape.clip_width;
    unsigned sh = pg->surface_shape.clip_height;

    /* blend */
    memset(key, 0, sizeof(key));
    key[0] = blend & (NV_PGRAPH_BLEND_EQN | NV_PGRAPH_BLEND_EN |
                      NV_PGRAPH_BLEND_SFACTOR | NV_PGRAPH_BLEND_DFACTOR);
    key[1] = mask;
    key[2] = r->motion;
    o = pgraph_d3d11_state_lookup(&r->blend_cache, key);
    if (!o->object) {
        D3D11_BLEND_DESC desc;

        memset(&desc, 0, sizeof(desc));
        if (r->motion) {
            /* motion vectors beside the colour */
            int how = pgraph_motion_blend(blend, mask != 0);

            desc.IndependentBlendEnable = TRUE;
            desc.RenderTarget[1].BlendEnable = how == PGRAPH_MOTION_BLEND;
            desc.RenderTarget[1].SrcBlend = D3D11_BLEND_SRC_ALPHA;
            desc.RenderTarget[1].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            desc.RenderTarget[1].BlendOp = D3D11_BLEND_OP_ADD;
            desc.RenderTarget[1].SrcBlendAlpha = D3D11_BLEND_ONE;
            desc.RenderTarget[1].DestBlendAlpha = D3D11_BLEND_ZERO;
            desc.RenderTarget[1].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            desc.RenderTarget[1].RenderTargetWriteMask =
                how == PGRAPH_MOTION_KEEP ? 0 : 3;
        }
        desc.RenderTarget[0].BlendEnable = !!(blend & NV_PGRAPH_BLEND_EN);
        desc.RenderTarget[0].SrcBlend = blend_factor(sfactor, false);
        desc.RenderTarget[0].DestBlend = blend_factor(dfactor, false);
        desc.RenderTarget[0].SrcBlendAlpha = blend_factor(sfactor, true);
        desc.RenderTarget[0].DestBlendAlpha = blend_factor(dfactor, true);
        desc.RenderTarget[0].BlendOp = desc.RenderTarget[0].BlendOpAlpha =
            blend_op(GET_MASK(blend, NV_PGRAPH_BLEND_EQN));
        desc.RenderTarget[0].RenderTargetWriteMask = (UINT8)mask;
        pgraph_d3d11_check(ID3D11Device_CreateBlendState(
                               r->device, &desc,
                               (ID3D11BlendState **)&o->object),
                           "blend state");
    }
    pgraph_argb_pack32_to_rgba_float(blendcolor, factor);
    if (sfactor == 14 || sfactor == 15 || dfactor == 14 || dfactor == 15) {
        /* a constant alpha factor: every channel scaled by it */
        factor[0] = factor[1] = factor[2] = factor[3];
    }
    if (r->bound_blend != o->object || r->bound_blendcolor != blendcolor) {
        ID3D11DeviceContext_OMSetBlendState(
            r->ctx, (ID3D11BlendState *)o->object, factor, 0xffffffffu);
        r->bound_blend = o->object;
        r->bound_blendcolor = blendcolor;
    }

    /* depth and stencil */
    memset(key, 0, sizeof(key));
    key[0] = control_0 & (NV_PGRAPH_CONTROL_0_ZENABLE |
                          NV_PGRAPH_CONTROL_0_ZFUNC |
                          NV_PGRAPH_CONTROL_0_ZWRITEENABLE);
    key[1] = control_1 & (NV_PGRAPH_CONTROL_1_STENCIL_TEST_ENABLE |
                          NV_PGRAPH_CONTROL_1_STENCIL_FUNC |
                          NV_PGRAPH_CONTROL_1_STENCIL_MASK_READ |
                          NV_PGRAPH_CONTROL_1_STENCIL_MASK_WRITE);
    key[2] = control_2 & (NV_PGRAPH_CONTROL_2_STENCIL_OP_FAIL |
                          NV_PGRAPH_CONTROL_2_STENCIL_OP_ZFAIL |
                          NV_PGRAPH_CONTROL_2_STENCIL_OP_ZPASS);
    o = pgraph_d3d11_state_lookup(&r->depth_cache, key);
    if (!o->object) {
        D3D11_DEPTH_STENCIL_DESC desc;
        D3D11_DEPTH_STENCILOP_DESC face;
        unsigned op;

        memset(&desc, 0, sizeof(desc));
        desc.DepthEnable = !!(control_0 & NV_PGRAPH_CONTROL_0_ZENABLE);
        desc.DepthWriteMask =
            (control_0 & NV_PGRAPH_CONTROL_0_ZWRITEENABLE)
                ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc = (D3D11_COMPARISON_FUNC)(
            (GET_MASK(control_0, NV_PGRAPH_CONTROL_0_ZFUNC) & 7) + 1);
        desc.StencilEnable =
            !!(control_1 & NV_PGRAPH_CONTROL_1_STENCIL_TEST_ENABLE);
        desc.StencilReadMask = (UINT8)GET_MASK(
            control_1, NV_PGRAPH_CONTROL_1_STENCIL_MASK_READ);
        desc.StencilWriteMask = (UINT8)GET_MASK(
            control_1, NV_PGRAPH_CONTROL_1_STENCIL_MASK_WRITE);
        op = GET_MASK(control_2, NV_PGRAPH_CONTROL_2_STENCIL_OP_FAIL);
        face.StencilFailOp = (D3D11_STENCIL_OP)(op >= 1 && op <= 8 ? op : 1);
        op = GET_MASK(control_2, NV_PGRAPH_CONTROL_2_STENCIL_OP_ZFAIL);
        face.StencilDepthFailOp =
            (D3D11_STENCIL_OP)(op >= 1 && op <= 8 ? op : 1);
        op = GET_MASK(control_2, NV_PGRAPH_CONTROL_2_STENCIL_OP_ZPASS);
        face.StencilPassOp = (D3D11_STENCIL_OP)(op >= 1 && op <= 8 ? op : 1);
        face.StencilFunc = (D3D11_COMPARISON_FUNC)(
            (GET_MASK(control_1, NV_PGRAPH_CONTROL_1_STENCIL_FUNC) & 7) + 1);
        desc.FrontFace = face;
        desc.BackFace = face;
        pgraph_d3d11_check(ID3D11Device_CreateDepthStencilState(
                               r->device, &desc,
                               (ID3D11DepthStencilState **)&o->object),
                           "depth state");
    }
    {
        unsigned ref = GET_MASK(control_1, NV_PGRAPH_CONTROL_1_STENCIL_REF);

        if (r->bound_depth != o->object || r->bound_stencil_ref != ref) {
            ID3D11DeviceContext_OMSetDepthStencilState(
                r->ctx, (ID3D11DepthStencilState *)o->object, ref);
            r->bound_depth = o->object;
            r->bound_stencil_ref = ref;
        }
    }

    /* rasterizer */
    if (pg->primitive_mode == PRIM_TYPE_POINTS) {
        /* a point's quad has no facing */
        setupraster &= ~(uint32_t)NV_PGRAPH_SETUPRASTER_CULLENABLE;
    }
    memset(key, 0, sizeof(key));
    key[0] = setupraster & (NV_PGRAPH_SETUPRASTER_CULLENABLE |
                            NV_PGRAPH_SETUPRASTER_CULLCTRL |
                            NV_PGRAPH_SETUPRASTER_FRONTFACE);
#ifdef PGRAPH_D3D9
    if (setupraster & NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE) {
        key[1] = pgraph_reg_r(pg, NV_PGRAPH_ZOFFSETFACTOR);
        key[2] = pgraph_reg_r(pg, NV_PGRAPH_ZOFFSETBIAS);
    }
#else
    {
        /* the game's own offset is in the shaders' depth */
        float margin, margin_slope;

        pgraph_depth_margin(pg, false, &margin, &margin_slope);
        memcpy(&key[1], &margin_slope, 4);
        memcpy(&key[2], &margin, 4);
    }
#endif
    o = pgraph_d3d11_state_lookup(&r->raster_cache, key);
    r->cull_all = false;
    if (setupraster & NV_PGRAPH_SETUPRASTER_CULLENABLE) {
        r->cull_all =
            GET_MASK(setupraster, NV_PGRAPH_SETUPRASTER_CULLCTRL) == 3;
    }
    if (!o->object) {
        D3D11_RASTERIZER_DESC desc;

        memset(&desc, 0, sizeof(desc));
        desc.FillMode = D3D11_FILL_SOLID;
        desc.CullMode = D3D11_CULL_NONE;
        if (setupraster & NV_PGRAPH_SETUPRASTER_CULLENABLE) {
            unsigned c =
                GET_MASK(setupraster, NV_PGRAPH_SETUPRASTER_CULLCTRL);

            desc.CullMode = c == 1 ? D3D11_CULL_FRONT : D3D11_CULL_BACK;
        }
        desc.FrontCounterClockwise =
            !!(setupraster & NV_PGRAPH_SETUPRASTER_FRONTFACE);
        {
            float f, b;

            memcpy(&f, &key[1], 4);
            memcpy(&b, &key[2], 4);
            desc.SlopeScaledDepthBias = f;
            desc.DepthBias = (INT)b;
        }
        desc.DepthClipEnable = FALSE;
        desc.ScissorEnable = TRUE;
        pgraph_d3d11_check(ID3D11Device_CreateRasterizerState(
                               r->device, &desc,
                               (ID3D11RasterizerState **)&o->object),
                           "rasterizer state");
    }
    if (r->bound_raster != o->object) {
        ID3D11DeviceContext_RSSetState(r->ctx,
                                       (ID3D11RasterizerState *)o->object);
        r->bound_raster = o->object;
    }
#ifdef PGRAPH_D3D9
    {
        /* what the other renderers' shaders do the device does here */
        unsigned mode =
            GET_MASK(setupraster, NV_PGRAPH_SETUPRASTER_FRONTFACEMODE);
        unsigned prim = pg->primitive_mode;
        bool filled = prim != PRIM_TYPE_POINTS && prim != PRIM_TYPE_LINES &&
                      prim != PRIM_TYPE_LINE_LOOP &&
                      prim != PRIM_TYPE_LINE_STRIP;
        uint32_t control_3 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3);
        bool flat = GET_MASK(control_3, NV_PGRAPH_CONTROL_3_SHADEMODE) !=
                    NV_PGRAPH_CONTROL_3_SHADEMODE_SMOOTH;

        r->flat_last =
            flat && GET_MASK(control_3,
                             NV_PGRAPH_CONTROL_3_PROVOKING_VERTEX) !=
                        NV_PGRAPH_CONTROL_3_PROVOKING_VERTEX_FIRST;
        x9_fixed(r->ctx, flat,
                 !filled ? 0 : mode == POLY_MODE_LINE ? 1
                             : mode == POLY_MODE_POINT ? 2 : 0,
                 !!(control_0 & NV_PGRAPH_CONTROL_0_ALPHATESTENABLE),
                 (int)(GET_MASK(control_0, NV_PGRAPH_CONTROL_0_ALPHAFUNC) &
                       7) + 1,
                 (int)GET_MASK(control_0, NV_PGRAPH_CONTROL_0_ALPHAREF));
    }
#endif

    vw = d3d_scale_size(r->scale8, vw);
    vh = d3d_scale_size(r->scale8, vh);
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = (float)vw;
    vp.Height = (float)vh;
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    pgraph_apply_anti_aliasing_factor(pg, &xmin, &ymin);
    pgraph_apply_anti_aliasing_factor(pg, &sw, &sh);
    rc.left = (LONG)d3d_scale(r->scale8, xmin);
    rc.top = (LONG)d3d_scale(r->scale8, ymin);
    rc.right = (LONG)d3d_scale(r->scale8, xmin + sw);
    rc.bottom = (LONG)d3d_scale(r->scale8, ymin + sh);
    if (!r->bound_view || memcmp(&vp, &r->bound_vp, sizeof(vp))) {
        ID3D11DeviceContext_RSSetViewports(r->ctx, 1, &vp);
        r->bound_vp = vp;
    }
    if (!r->bound_view || memcmp(&rc, &r->bound_rc, sizeof(rc))) {
        ID3D11DeviceContext_RSSetScissorRects(r->ctx, 1, &rc);
        r->bound_rc = rc;
    }
    r->bound_view = true;
}

/* --- Clear ----------------------------------------------------------------- */

void pgraph_d3d11_clear_surface(NV2AState *d, uint32_t parameter)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    bool write_color = parameter & NV097_CLEAR_SURFACE_COLOR;
    bool write_zeta = parameter & (NV097_CLEAR_SURFACE_Z |
                                   NV097_CLEAR_SURFACE_STENCIL);
    unsigned xmin, xmax, ymin, ymax, w, h;
    bool full, all_channels;

    pg->clearing = true;
    r->clear_parameter = parameter;
    pgraph_d3d11_surface_update(d, true, write_color, write_zeta);
    xmin = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CLEARRECTX),
                    NV_PGRAPH_CLEARRECTX_XMIN);
    xmax = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CLEARRECTX),
                    NV_PGRAPH_CLEARRECTX_XMAX);
    ymin = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CLEARRECTY),
                    NV_PGRAPH_CLEARRECTY_YMIN);
    ymax = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CLEARRECTY),
                    NV_PGRAPH_CLEARRECTY_YMAX);
    w = xmax - xmin + 1;
    h = ymax - ymin + 1;
    pgraph_apply_anti_aliasing_factor(pg, &xmin, &ymin);
    pgraph_apply_anti_aliasing_factor(pg, &w, &h);
    full = !xmin && !ymin && (int)w >= pg->surface_binding_dim.width &&
           (int)h >= pg->surface_binding_dim.height;
    w = d3d_scale(r->scale8, xmin + w) - d3d_scale(r->scale8, xmin);
    h = d3d_scale(r->scale8, ymin + h) - d3d_scale(r->scale8, ymin);
    xmin = d3d_scale(r->scale8, xmin);
    ymin = d3d_scale(r->scale8, ymin);
    all_channels = (parameter & NV097_CLEAR_SURFACE_COLOR) ==
                   NV097_CLEAR_SURFACE_COLOR;

    if (write_color && r->color_binding) {
        float rgba[4];

        pgraph_get_clear_color(pg, rgba);
        if (full && all_channels) {
            ID3D11DeviceContext_ClearRenderTargetView(
                r->ctx, r->color_binding->rtv, rgba);
            if (r->motion && r->color_binding->mv_rtv) {
                static const float still[4] = { 0, 0, 0, 0 };

                ID3D11DeviceContext_ClearRenderTargetView(
                    r->ctx, r->color_binding->mv_rtv, still);
            }
        } else {
            pgraph_d3d11_clear_rect(r, r->color_binding, rgba, xmin, ymin, w,
                                    h, parameter);
        }
    }
    if (write_zeta && r->zeta_binding) {
        float depth;
        int stencil;
        UINT flags = ((parameter & NV097_CLEAR_SURFACE_Z)
                          ? D3D11_CLEAR_DEPTH : 0) |
                     ((parameter & NV097_CLEAR_SURFACE_STENCIL) &&
                      r->zeta_binding->bpp == 4 ? D3D11_CLEAR_STENCIL : 0);

        pgraph_get_clear_depth_stencil_value(pg, &depth, &stencil);
        if (full) {
            if (flags) {
                ID3D11DeviceContext_ClearDepthStencilView(
                    r->ctx, r->zeta_binding->dsv, flags, depth,
                    (UINT8)stencil);
            }
        } else {
            pgraph_d3d11_clear_depth_rect(r, r->zeta_binding, depth, stencil,
                                          xmin, ymin, w, h, parameter);
        }
    }
    pgraph_d3d11_set_surface_dirty(pg, write_color, write_zeta);
    if (r->color_binding && write_color) {
        r->color_binding->draw_time = ++pg->draw_time;
    }
    pg->clearing = false;
}

/* --- Vertices -------------------------------------------------------------- */

enum {
    AF_NONE, AF_F1, AF_F2, AF_F3, AF_F4, AF_BGRA, AF_UB4, AF_S2N, AF_S4N,
    AF_CMP, AF_FLOAT4 /* converted on the CPU */
};

static const DXGI_FORMAT af_dxgi[] = {
    DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32G32_FLOAT,
    DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT,
    DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
    DXGI_FORMAT_R16G16_SNORM, DXGI_FORMAT_R16G16B16A16_SNORM,
    DXGI_FORMAT_R32_SINT, DXGI_FORMAT_R32G32B32A32_FLOAT
};

#ifdef PGRAPH_METAL
/* what a vertex of each has; all but the last as the guest has them */
static const unsigned af_bytes[] = { 0, 4, 8, 12, 16, 4, 4, 4, 8, 4, 16 };
#endif

static unsigned attr_format(const VertexAttribute *attr)
{
    switch (attr->format) {
    case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F:
        return attr->count >= 1 && attr->count <= 4 ? AF_F1 + attr->count - 1
                                                    : AF_FLOAT4;
    case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D:
        return attr->count == 4 ? AF_BGRA : AF_FLOAT4;
    case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL:
        return attr->count == 4 ? AF_UB4 : AF_FLOAT4;
    case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1:
        return attr->count == 2 ? AF_S2N
             : attr->count == 4 ? AF_S4N : AF_FLOAT4;
    case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_CMP:
#ifdef PGRAPH_D3D9
        return AF_FLOAT4; /* no integers in a shader model 3 vertex */
#else
        return AF_CMP;
#endif
    default:
        return AF_FLOAT4;
    }
}

/* one vertex of an attribute no vertex format carries, as four floats */
static void attr_to_float4(const VertexAttribute *attr, const uint8_t *p,
                           float out[4])
{
    unsigned c, n = MIN(attr->count, 4);

    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
#ifdef PGRAPH_D3D9
    if (attr->format == NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_CMP) {
        /* 11, 11 and 10 signed bits */
        uint32_t v = ldl_le_p(p);

        out[0] = MAX((float)((int32_t)(v << 21) >> 21) / 1023.0f, -1.0f);
        out[1] = MAX((float)((int32_t)(v << 10) >> 21) / 1023.0f, -1.0f);
        out[2] = MAX((float)((int32_t)v >> 22) / 511.0f, -1.0f);
        return;
    }
#endif
    for (c = 0; c < n; c++) {
        switch (attr->format) {
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D:
            /* b, g, r, a in memory */
            out[c == 0 ? 2 : c == 2 ? 0 : c] = p[c] / 255.0f;
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL:
            out[c] = p[c] / 255.0f;
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1:
            out[c] = MAX((int16_t)lduw_le_p(p + c * 2) / 32767.0f, -1.0f);
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S32K:
            out[c] = (float)(int16_t)lduw_le_p(p + c * 2);
            break;
        default:
            memcpy(&out[c], p + c * 4, 4);
            break;
        }
    }
}

/* size bytes of the draw's vertices; *offset: where in the buffer */
static void *vertex_alloc(PGRAPHD3D11State *r, size_t size, unsigned align,
                          unsigned *offset)
{
    D3D11_MAPPED_SUBRESOURCE m;
    D3D11_MAP how = D3D11_MAP_WRITE_NO_OVERWRITE;

    if (size > VERTEX_BUFFER_BYTES) {
        return NULL;
    }
    r->vertex_at = (r->vertex_at + align - 1) / align * align;
    if (r->vertex_at + size > VERTEX_BUFFER_BYTES) {
        r->vertex_at = 0;
#ifdef PGRAPH_D3D12
        r->vertex_page++;
#endif
        how = D3D11_MAP_WRITE_DISCARD;
    }
    if (FAILED(ID3D11DeviceContext_Map(r->ctx,
                                       (ID3D11Resource *)r->vertex_buffer, 0,
                                       how, 0, &m))) {
        return NULL;
    }
    *offset = r->vertex_at;
    r->vertex_at += (unsigned)size;
    return (uint8_t *)m.pData + *offset;
}

/* The next size bytes come from one filling of the buffer: from the next one
 * if this has not the room, and then no copy in this is read again either. */
static void vertex_room(PGRAPHD3D11State *r, size_t size)
{
    if (r->vertex_at + size > VERTEX_BUFFER_BYTES) {
        r->vertex_at = VERTEX_BUFFER_BYTES;
#ifdef PGRAPH_D3D12
        r->vertex_page++;
#endif
    }
}

static void vertex_done(PGRAPHD3D11State *r)
{
    ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->vertex_buffer, 0);
}

static bool index_upload(PGRAPHD3D11State *r, const uint32_t *indices,
                         unsigned count, unsigned *first)
{
    D3D11_MAPPED_SUBRESOURCE m;
    D3D11_MAP how = D3D11_MAP_WRITE_NO_OVERWRITE;
    size_t size = (size_t)count * 4;

    if (size > INDEX_BUFFER_BYTES) {
        return false;
    }
    if (r->index_at + size > INDEX_BUFFER_BYTES) {
        r->index_at = 0;
        how = D3D11_MAP_WRITE_DISCARD;
    }
    if (FAILED(ID3D11DeviceContext_Map(r->ctx,
                                       (ID3D11Resource *)r->index_buffer, 0,
                                       how, 0, &m))) {
        return false;
    }
    memcpy((uint8_t *)m.pData + r->index_at, indices, size);
    ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->index_buffer, 0);
    *first = r->index_at / 4;
    r->index_at += (unsigned)size;
    return true;
}

typedef struct AttrSource {
    const uint8_t *data;  /* the first vertex of the draw */
    unsigned stride;
    unsigned format;
    bool array;
} AttrSource;

/* Which attributes are arrays and which one value for the draw: the
 * shader's key, so before it is bound. */
static void classify_attributes(NV2AState *d, AttrSource *src,
                                unsigned min_element, unsigned max_element,
                                bool inline_data, unsigned inline_stride,
                                unsigned provoking_element)
{
    PGRAPHState *pg = &d->pgraph;
    int i;

    pg->uniform_attrs = 0;
    pg->compressed_attrs = 0;
    pg->swizzle_attrs = 0;
    for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        VertexAttribute *attr = &pg->vertex_attributes[i];
        const uint8_t *base;
        unsigned stride;

        memset(&src[i], 0, sizeof(src[i]));
        if (!attr->count) {
            pg->uniform_attrs |= 1 << i;
            continue;
        }
        if (inline_data) {
            base = (const uint8_t *)pgraph_inline_array_data(pg) +
                   attr->inline_array_offset;
            stride = inline_stride;
        } else {
            hwaddr dma_len;
            uint8_t *attr_data = nv_dma_map(
                d, attr->dma_select ? pg->dma_vertex_b : pg->dma_vertex_a,
                &dma_len);

            if (attr->offset >= dma_len) {
                pg->uniform_attrs |= 1 << i;
                continue;
            }
            stride = attr->stride;
            base = attr_data + attr->offset + (size_t)min_element * stride;
        }
        if (!stride) {
            /* only the first element is used */
            pgraph_update_inline_value(attr, base);
            pg->uniform_attrs |= 1 << i;
            continue;
        }
        src[i].data = base;
        src[i].stride = stride;
        src[i].format = attr_format(attr);
        src[i].array = true;
        if (src[i].format == AF_CMP) {
            pg->compressed_attrs |= 1 << i;
        }
        pgraph_update_inline_value(
            attr, base + (size_t)(provoking_element - min_element) * stride);
    }
}

static ID3D11InputLayout *layout_for(PGRAPHD3D11State *r,
                                     D3D11ShaderBinding *b,
                                     const unsigned *formats)
{
    D3D11_INPUT_ELEMENT_DESC el[NV2A_VERTEXSHADER_ATTRIBUTES];
    /* a point is an instance: its attributes step once a point */
    bool points = b->state.geom.primitive_mode == PRIM_TYPE_POINTS;
    uint64_t key = (xxh3_64((const uint8_t *)formats,
                            sizeof(unsigned) * NV2A_VERTEXSHADER_ATTRIBUTES,
                            0) ^ (points ? 2 : 0)) | 1;
    unsigned i, n = 0, slot;
    ID3D11InputLayout *layout = NULL;

    for (i = 0; i < D3D11_LAYOUT_SLOTS; i++) {
        if (b->layouts[i].key == key) {
            return b->layouts[i].layout;
        }
    }
    for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        if (formats[i] == AF_NONE) {
            continue;
        }
        memset(&el[n], 0, sizeof(el[n]));
        el[n].SemanticName = "ATTR";
        el[n].SemanticIndex = i;
        el[n].Format = af_dxgi[formats[i]];
        el[n].InputSlot = i;
        el[n].InputSlotClass = points ? D3D11_INPUT_PER_INSTANCE_DATA
                                      : D3D11_INPUT_PER_VERTEX_DATA;
        el[n].InstanceDataStepRate = points ? 1 : 0;
        n++;
    }
    if (n) {
        pgraph_d3d11_check(ID3D11Device_CreateInputLayout(
                               r->device, el, n, b->vsh.dxbc,
                               b->vsh.dxbc_size, &layout),
                           "input layout");
    }
    slot = b->layout_next++ % D3D11_LAYOUT_SLOTS;
    if (b->layouts[slot].layout) {
        if (r->bound_layout == b->layouts[slot].layout) {
            r->bound_layout = NULL;
        }
        ID3D11InputLayout_Release(b->layouts[slot].layout);
    }
    b->layouts[slot].key = key;
    b->layouts[slot].layout = layout;
    return layout;
}

static void vertices_copy(uint8_t *to, const uint8_t *from, size_t bytes,
                          const VertexAttribute *attr, unsigned stride)
{
    size_t v;

    if (!attr) {
        memcpy(to, from, bytes);
        return;
    }
    for (v = 0; v < bytes / stride; v++) {
        attr_to_float4(attr, from + v * stride,
                       (float *)(void *)(to + v * 16));
    }
}

#ifdef PGRAPH_D3D12
/* --- Vertices of a draw ahead of a flip ------------------------------------
 *
 * The guest may write them after it handed the draw over, until the flip is
 * done. Their copies are noted, with a hash of what was copied. The GPU is
 * given nothing meanwhile, and before it is, those that are not what the
 * guest has by then are made again, in place. So one copy does for all the
 * draws of the time that read the same. */
#define D3D12_AHEAD_COPIES 4096
#define D3D12_AHEAD_PLACES 1024 /* a power of two */

typedef struct D3D12AheadCopy {
    uint64_t hash;
    const uint8_t *from;
    uint8_t *to;
    unsigned bytes;
    unsigned stride;          /* attr_to_float4()'s, or 0: as they are */
    unsigned format, count;
    unsigned page, offset;    /* in the vertex buffer */
} D3D12AheadCopy;

/* the last copy of what is at an address, by a hash of it */
static uint16_t ahead_places[D3D12_AHEAD_PLACES];

static uint16_t *ahead_place(const uint8_t *from)
{
    uintptr_t at = (uintptr_t)from;

    return &ahead_places[(at >> 4 ^ at >> 13) & (D3D12_AHEAD_PLACES - 1)];
}

/* A copy that a draw ahead can read again: where it is */
static bool ahead_find(NV2AState *d, const uint8_t *from, size_t bytes,
                       const VertexAttribute *attr, unsigned stride,
                       unsigned *offset)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    unsigned i = *ahead_place(from);
    const D3D12AheadCopy *c = &r->ahead[i];

    if (!d->pfifo.ahead.on || i >= r->n_ahead || c->from != from ||
        c->bytes < bytes || c->page != r->vertex_page ||
        c->stride != (attr ? stride : 0) ||
        (attr && (c->format != attr->format || c->count != attr->count))) {
        return false;
    }
    *offset = c->offset;
    return true;
}

/* before the GPU gets the draws */
static void ahead_copies_again(void *opaque)
{
    PGRAPHD3D11State *r = opaque;
    VertexAttribute attr = { 0 };
    unsigned i;

    for (i = 0; i < r->n_ahead; i++) {
        const D3D12AheadCopy *c = &r->ahead[i];

        if (xxh3_64(c->from, c->bytes, 0) == c->hash) {
            continue;
        }
        attr.format = c->format;
        attr.count = c->count;
        vertices_copy(c->to, c->from, c->bytes, c->stride ? &attr : NULL,
                      c->stride);
    }
    r->n_ahead = 0;
}

/* Vertices are about to be copied: what the guest writes from here on is
 * another hash later. attr: converted, NULL: as they are */
static void ahead_note(NV2AState *d, const uint8_t *from, uint8_t *to,
                       size_t bytes, const VertexAttribute *attr,
                       unsigned stride, unsigned offset)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D12AheadCopy *c;

    if (!d->pfifo.ahead.on || from < d->vram_ptr ||
        from >= d->vram_ptr + memory_region_size(d->vram)) {
        return;
    }
    if (r->n_ahead == D3D12_AHEAD_COPIES) {
        x12_give(r->ctx); /* with what there is now */
    }
    *ahead_place(from) = (uint16_t)r->n_ahead;
    c = &r->ahead[r->n_ahead++];
    c->hash = xxh3_64(from, bytes, 0);
    c->from = from;
    c->to = to;
    c->bytes = (unsigned)bytes;
    c->stride = attr ? stride : 0;
    c->format = attr ? attr->format : 0;
    c->count = attr ? attr->count : 0;
    c->page = r->vertex_page;
    c->offset = offset;
    x12_hold(r->ctx, ahead_copies_again, r);
}

/* The flip is done: the draws made since are the GPU's */
void pgraph_d3d12_ahead_latch(NV2AState *d)
{
    x12_give(d->pgraph.d3d11_renderer_state->ctx);
}
#endif

/* Vertices of a draw into the vertex buffer, as they are or, with attr, as
 * four floats each. *offset: where they are there */
static bool vertices_put(NV2AState *d, const uint8_t *from, size_t bytes,
                         const VertexAttribute *attr, unsigned stride,
                         unsigned *offset)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    uint8_t *to;

#ifdef PGRAPH_D3D12
    if (ahead_find(d, from, bytes, attr, stride, offset)) {
        return true;
    }
#endif
    to = vertex_alloc(r, attr ? bytes / stride * 16 : bytes + stride,
                      !VERTICES_COUNTED || attr || !stride || (stride & 3)
                          ? 16 : stride,
                      offset);
    if (!to) {
        return false;
    }
#ifdef PGRAPH_D3D12
    ahead_note(d, from, to, bytes, attr, stride, *offset);
#endif
    vertices_copy(to, from, bytes, attr, stride);
    vertex_done(r);
    return true;
}

/* The arrays of the draw into the vertex buffer and onto their slots.
 * Interleaved attributes share one copy. */
static bool bind_arrays(NV2AState *d, const AttrSource *src,
                        unsigned num_elements)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11ShaderBinding *b = r->shader_binding;
    unsigned formats[NV2A_VERTEXSHADER_ATTRIBUTES];
    struct {
        const uint8_t *start;
        unsigned stride, offset;
        size_t len;
    } copies[NV2A_VERTEXSHADER_ATTRIBUTES];
    unsigned offsets[NV2A_VERTEXSHADER_ATTRIBUTES];
    unsigned strides[NV2A_VERTEXSHADER_ATTRIBUTES];
    unsigned n_copies = 0, n_apart = 0, first = 0, i, k;
    ID3D11InputLayout *layout;
    size_t most = 0;

    /* All of them from one filling of the buffer: starting it over between
     * two would take the first from under the draw */
    for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        if (src[i].array && (b->vsh.input_mask & (1u << i))) {
            most += MAX((size_t)num_elements * MAX(src[i].stride, 16),
                        (size_t)num_elements * src[i].stride +
                            3 * (size_t)src[i].stride) + 16;
        }
    }
    vertex_room(r, most);

    for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        const VertexAttribute *attr = &pg->vertex_attributes[i];
        unsigned offset = 0, stride = src[i].stride;
        size_t len = (size_t)num_elements * src[i].stride;

        formats[i] = AF_NONE;
        if (!src[i].array || !(b->vsh.input_mask & (1u << i))) {
            continue;
        }
        formats[i] = src[i].format;
#ifdef PGRAPH_METAL
        if (src[i].format != AF_FLOAT4 && (stride & 3)) {
            unsigned bytes = af_bytes[src[i].format], v;
            uint8_t *dst;

            /* the vertex function reads whole words */
            dst = vertex_alloc(r, (size_t)num_elements * bytes, 16, &offset);
            if (!dst) {
                return false;
            }
            for (v = 0; v < num_elements; v++) {
                memcpy(dst + (size_t)v * bytes,
                       src[i].data + (size_t)v * stride, bytes);
            }
            vertex_done(r);
            stride = bytes;
            n_apart++;
        } else
#endif
        if (src[i].format == AF_FLOAT4) {
            if (!vertices_put(d, src[i].data, len, attr, stride, &offset)) {
                return false;
            }
            stride = 16;
            n_apart++;
        } else {
            for (k = 0; k < n_copies; k++) {
                if (copies[k].stride == stride &&
                    src[i].data >= copies[k].start &&
                    src[i].data + len <= copies[k].start + copies[k].len +
                                         stride &&
#ifdef PGRAPH_METAL
                    !((src[i].data - copies[k].start) & 3) &&
#endif
                    (size_t)(src[i].data - copies[k].start) < stride) {
                    break;
                }
            }
            if (k < n_copies) {
                offset = copies[k].offset +
                         (unsigned)(src[i].data - copies[k].start);
            } else {
                /* the last vertex whole, for those interleaved after it,
                 * where guest memory has it */
                const uint8_t *end = d->vram_ptr + memory_region_size(d->vram);
                size_t take = len + stride;

                if (src[i].data >= d->vram_ptr && src[i].data < end &&
                    take > (size_t)(end - src[i].data)) {
                    take = (size_t)(end - src[i].data);
                } else if (src[i].data < d->vram_ptr || src[i].data >= end) {
                    take = len; /* the inline array: its own length */
                }
                if (!vertices_put(d, src[i].data, take, NULL, stride,
                                  &offset)) {
                    return false;
                }
                copies[n_copies].start = src[i].data;
                copies[n_copies].stride = stride;
                copies[n_copies].offset = offset;
                copies[n_copies].len = take;
                n_copies++;
            }
        }
        offsets[i] = offset;
        strides[i] = stride;
    }
    /* Of one piece, as nearly all are: counted from the buffer's start, and
     * what is bound does for the next draw with such vertices too */
    if (VERTICES_COUNTED && n_copies + n_apart == 1) {
        for (i = 0; formats[i] == AF_NONE; i++) {
        }
        first = strides[i] ? offsets[i] / strides[i] : 0;
    }
    r->vertex_first = first;
    for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        if (formats[i] == AF_NONE) {
            continue;
        }
        offsets[i] -= first * strides[i];
        if (r->bound_arrays[i].has && r->bound_arrays[i].stride == strides[i] &&
            r->bound_arrays[i].offset == offsets[i]) {
            continue;
        }
        ID3D11DeviceContext_IASetVertexBuffers(r->ctx, i, 1,
                                               &r->vertex_buffer, &strides[i],
                                               &offsets[i]);
        r->bound_arrays[i].stride = strides[i];
        r->bound_arrays[i].offset = offsets[i];
        r->bound_arrays[i].has = true;
    }
    layout = layout_for(r, b, formats);
    if (r->bound_layout != layout) {
        ID3D11DeviceContext_IASetInputLayout(r->ctx, layout);
        r->bound_layout = layout;
    }
    return true;
}

/* --- Draws ----------------------------------------------------------------- */

static uint32_t *index_scratch(PGRAPHD3D11State *r, size_t count)
{
    if (count > r->index_scratch_size) {
        r->index_scratch = g_realloc(r->index_scratch, count * 4);
        r->index_scratch_size = count;
    }
    return r->index_scratch;
}

/* Fans and loops as lists and strips Direct3D has. src: the draw's indices,
 * or NULL for first, first + 1, ... Returns the count written to out, 0
 * when the draw goes as it is. */
static unsigned convert_primitive(PGRAPHD3D11State *r, unsigned mode,
                                  bool polygon_fill, const uint32_t *src,
                                  unsigned first, unsigned count,
                                  uint32_t **out)
{
    uint32_t *o;
    unsigned i, n = 0;

#define IDX(k) (src ? src[k] : first + (k))
    if (mode == PRIM_TYPE_TRIANGLE_FAN ||
        (mode == PRIM_TYPE_POLYGON && polygon_fill)) {
        if (count < 3) {
            return 0;
        }
        o = index_scratch(r, (size_t)(count - 2) * 3);
        for (i = 1; i + 1 < count; i++) {
            /* the order a fan's triangles have, its provoking vertex first */
            o[n++] = IDX(i);
            o[n++] = IDX(i + 1);
            o[n++] = IDX(0);
        }
    } else if (mode == PRIM_TYPE_LINE_LOOP ||
               (mode == PRIM_TYPE_POLYGON && !polygon_fill)) {
        if (count < 2) {
            return 0;
        }
        o = index_scratch(r, (size_t)count + 1);
        for (i = 0; i < count; i++) {
            o[n++] = IDX(i);
        }
        o[n++] = IDX(0);
#ifdef PGRAPH_D3D9
    } else if (mode == PRIM_TYPE_QUADS) {
        /* two triangles a quad, each from its last vertex: the one a
         * flat quad has its colour from, and the device takes a
         * triangle's first */
        if (count < 4) {
            return 0;
        }
        o = index_scratch(r, (size_t)(count / 4) * 6);
        for (i = 0; i + 3 < count; i += 4) {
            o[n++] = IDX(i + 3);
            o[n++] = IDX(i);
            o[n++] = IDX(i + 1);
            o[n++] = IDX(i + 3);
            o[n++] = IDX(i + 1);
            o[n++] = IDX(i + 2);
        }
    } else if (mode == PRIM_TYPE_TRIANGLES && r->flat_last) {
        if (count < 3) {
            return 0;
        }
        o = index_scratch(r, count);
        for (i = 0; i + 2 < count; i += 3) {
            o[n++] = IDX(i + 2);
            o[n++] = IDX(i);
            o[n++] = IDX(i + 1);
        }
#endif
    } else {
        return 0;
    }
#undef IDX
    *out = o;
    return n;
}

static void draw_range(NV2AState *d, const uint32_t *indices, unsigned first,
                       unsigned count, int base_vertex)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    const ShaderState *st = &r->shader_binding->state;
    uint32_t *conv = NULL;
    unsigned n, at;

    base_vertex += (int)r->vertex_first;
    if (st->geom.primitive_mode == PRIM_TYPE_POINTS) {
        /* four vertices a point (shaders.c); indexed points go a run of
         * consecutive indices at a time */
        if (!indices) {
            ID3D11DeviceContext_DrawInstanced(
                r->ctx, 4, count, 0, (UINT)((int)first + base_vertex));
            return;
        }
        for (at = 0; at < count; at += n) {
            for (n = 1; at + n < count &&
                        indices[at + n] == indices[at] + n; n++) {
            }
            ID3D11DeviceContext_DrawInstanced(
                r->ctx, 4, n, 0, (UINT)((int)indices[at] + base_vertex));
        }
        return;
    }
    n = convert_primitive(r, st->geom.primitive_mode,
                          st->geom.polygon_front_mode == POLY_MODE_FILL,
                          indices, first, count, &conv);
    if (n) {
        indices = conv;
        count = n;
    }
    if (indices) {
        if (!index_upload(r, indices, count, &at)) {
            return;
        }
        if (!r->bound_indices) {
            ID3D11DeviceContext_IASetIndexBuffer(r->ctx, r->index_buffer,
                                                 DXGI_FORMAT_R32_UINT, 0);
            r->bound_indices = true;
        }
        ID3D11DeviceContext_DrawIndexed(r->ctx, count, at, base_vertex);
    } else {
        ID3D11DeviceContext_Draw(r->ctx, count,
                                 (UINT)((int)first + base_vertex));
    }
}

#ifdef PGRAPH_KEEPS_DRAWS
/* Whether a draw may be missing from its target until the driver has
 * compiled for it: from a picture that has been drawn anew each frame. One
 * a game draws once, to sample or to show from then on, would stay without. */
bool pgraph_d3d11_may_leave_out(PGRAPHD3D11State *r)
{
#ifdef PGRAPH_METAL
    /* none is ever missing: it is kept until it can be made */
    (void)r;
    return false;
#else
    const D3D11Surface *s = r->color_binding ? r->color_binding
                                             : r->zeta_binding;

    return g_config.perf.shader_seeding && s && s->frames_drawn > 2;
#endif
}
#endif

static bool prepare_draw(NV2AState *d, const AttrSource *src,
                         unsigned num_elements)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    pgraph_d3d11_bind_textures(d);
    pgraph_d3d11_bind_shaders(pg);
    if (!r->shader_binding || r->shader_binding->failed) {
#ifdef PGRAPH_KEEPS_DRAWS
        if (!r->shader_binding) {
            x12_left_out();
        }
#endif
        return false;
    }
    if (r->targets_dirty) {
        pgraph_d3d11_bind_targets(r);
    }
    apply_state(d);
    if (r->cull_all) {
        /* front and back both culled: only points and lines are left */
        unsigned m = r->shader_binding->state.geom.primitive_mode;

        if (m != PRIM_TYPE_POINTS && m != PRIM_TYPE_LINES &&
            m != PRIM_TYPE_LINE_LOOP && m != PRIM_TYPE_LINE_STRIP) {
            return false;
        }
    }
    if (pg->zpass_pixel_count_enable) {
        pgraph_d3d11_query_begin(r);
    } else {
        pgraph_d3d11_query_end(r);
    }
    if (!bind_arrays(d, src, num_elements)) {
        return false;
    }
#ifdef PGRAPH_KEEPS_DRAWS
    if (r->late_bound) {
        return true;
    }
    /* everything of the draw is bound: its pipeline state is known. One
     * not made yet is made on a worker, the draw going with the sibling's
     * shaders; the sibling's layout is its own */
    if (!x12_pso_ready(r->ctx)) {
        if (pgraph_d3d11_bind_sibling(pg)) {
            if (!bind_arrays(d, src, num_elements)) {
                return false;
            }
            if (x12_pso_ready(r->ctx)) {
                return true;
            }
        }
        /* the driver compiles for longer than a frame lasts: not here */
        if (pgraph_d3d11_may_leave_out(r) && !x12_pso_near(r->ctx)) {
            x12_left_out();
            return false;
        }
    }
#endif
    return true;
}

void pgraph_d3d11_flush_draw(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    AttrSource src[NV2A_VERTEXSHADER_ATTRIBUTES];
    unsigned i;

    if (!r->color_binding && !r->zeta_binding) {
        return;
    }
    if (pg->draw_arrays_length) {
        unsigned min = pg->draw_arrays_min_start;
        unsigned max = pg->draw_arrays_max_count - 1;

        classify_attributes(d, src, min, max, false, 0, max);
        if (!prepare_draw(d, src, max - min + 1)) {
            return;
        }
        for (i = 0; i < pg->draw_arrays_length; i++) {
            draw_range(d, NULL, pg->draw_arrays_start[i],
                       pg->draw_arrays_count[i], -(int)min);
        }
    } else if (pg->inline_elements_length) {
        unsigned min = pg->inline_elements_min;
        unsigned max = pg->inline_elements_max;

        classify_attributes(
            d, src, min, max, false, 0,
            pg->inline_elements[pg->inline_elements_length - 1]);
        if (!prepare_draw(d, src, max - min + 1)) {
            return;
        }
        draw_range(d, pg->inline_elements, 0, pg->inline_elements_length,
                   -(int)min);
    } else if (pg->inline_buffer_length) {
        unsigned n = pg->inline_buffer_length;

        pg->uniform_attrs = 0;
        pg->compressed_attrs = 0;
        pg->swizzle_attrs = 0;
        for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
            VertexAttribute *attr = &pg->vertex_attributes[i];

            memset(&src[i], 0, sizeof(src[i]));
            if (attr->inline_buffer_populated) {
                src[i].data = (const uint8_t *)attr->inline_buffer;
                src[i].stride = 16;
                src[i].format = AF_F4;
                src[i].array = true;
                attr->inline_buffer_populated = false;
                memcpy(attr->inline_value, attr->inline_buffer + (n - 1) * 4,
                       sizeof(attr->inline_value));
            } else {
                pg->uniform_attrs |= 1 << i;
            }
        }
        if (!prepare_draw(d, src, n)) {
            return;
        }
        draw_range(d, NULL, 0, n, 0);
    } else if (pg->inline_array_length) {
        unsigned offset = 0, count;

        for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
            VertexAttribute *attr = &pg->vertex_attributes[i];

            if (!attr->count) {
                continue;
            }
            attr->inline_array_offset = offset;
            offset += pgraph_inline_attr_size(attr);
        }
        if (!offset) {
            return;
        }
        count = pg->inline_array_length * 4 / offset;
        if (!count) {
            return;
        }
        classify_attributes(d, src, 0, count - 1, true, offset, count - 1);
        if (!prepare_draw(d, src, count)) {
            return;
        }
        draw_range(d, NULL, 0, count, 0);
    }
}

void pgraph_d3d11_draw_begin(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    uint32_t control_0 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0);
    bool depth_test = control_0 & NV_PGRAPH_CONTROL_0_ZENABLE;
    bool stencil_test = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_1) &
                        NV_PGRAPH_CONTROL_1_STENCIL_TEST_ENABLE;

    pgraph_d3d11_surface_update(d, true, true, depth_test || stencil_test);
}

void pgraph_d3d11_draw_end(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    uint32_t control_0 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0);
    bool color_write = control_0 & (NV_PGRAPH_CONTROL_0_ALPHA_WRITE_ENABLE |
                                    NV_PGRAPH_CONTROL_0_RED_WRITE_ENABLE |
                                    NV_PGRAPH_CONTROL_0_GREEN_WRITE_ENABLE |
                                    NV_PGRAPH_CONTROL_0_BLUE_WRITE_ENABLE);
    bool depth_test = control_0 & NV_PGRAPH_CONTROL_0_ZENABLE;
    bool stencil_test = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_1) &
                        NV_PGRAPH_CONTROL_1_STENCIL_TEST_ENABLE;

    if (!(color_write || depth_test || stencil_test)) {
        return;
    }
    pgraph_d3d11_flush_draw(d);
    pg->draw_time++;
    if (r->color_binding && pgraph_color_write_enabled(pg)) {
        r->color_binding->draw_time = pg->draw_time;
    }
    if (r->zeta_binding && pgraph_zeta_write_enabled(pg)) {
        r->zeta_binding->draw_time = pg->draw_time;
    }
    pgraph_d3d11_set_surface_dirty(pg, color_write,
                                   depth_test || stencil_test);
}

/* --- Partial clears: a triangle under the scissor --------------------------- */

void pgraph_d3d11_overlay(PGRAPHD3D11State *r, ID3D11ShaderResourceView *base,
                          ID3D11ShaderResourceView *video,
                          ID3D11RenderTargetView *dst, unsigned width,
                          unsigned height, const float values[12])
{
    D3D11_VIEWPORT vp;
    D3D11_RECT rc;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11ShaderResourceView *srvs[2];
    ID3D11ShaderResourceView *none[2] = { NULL, NULL };
    ID3D11SamplerState *samplers[2];

    if (SUCCEEDED(ID3D11DeviceContext_Map(
            r->ctx, (ID3D11Resource *)r->overlay_mod.cb, 0,
            D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, values, 48);
        ID3D11DeviceContext_Unmap(r->ctx,
                                  (ID3D11Resource *)r->overlay_mod.cb, 0);
    }
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = (float)width;
    vp.Height = (float)height;
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    rc.left = 0;
    rc.top = 0;
    rc.right = (LONG)width;
    rc.bottom = (LONG)height;
    srvs[0] = base;
    srvs[1] = video;
    samplers[0] = r->blit_sampler;
    samplers[1] = r->overlay_sampler;
    ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0, 2, none);
    ID3D11DeviceContext_OMSetRenderTargets(r->ctx, 1, &dst, NULL);
    ID3D11DeviceContext_RSSetViewports(r->ctx, 1, &vp);
    ID3D11DeviceContext_RSSetScissorRects(r->ctx, 1, &rc);
    ID3D11DeviceContext_RSSetState(r->ctx, r->blit_raster);
    ID3D11DeviceContext_OMSetDepthStencilState(r->ctx, r->blit_depth, 0);
    ID3D11DeviceContext_OMSetBlendState(r->ctx, r->blit_blend, NULL,
                                        0xffffffffu);
    ID3D11DeviceContext_IASetInputLayout(r->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(
        r->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(r->ctx, r->blit_vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(r->ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(r->ctx, r->overlay_ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(r->ctx, 0, 1,
                                             &r->overlay_mod.cb);
    ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0, 2, srvs);
    ID3D11DeviceContext_PSSetSamplers(r->ctx, 0, 2, samplers);
    ID3D11DeviceContext_Draw(r->ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(r->ctx, 0, 2, none);
    invalidate_bindings(r);
}

static const char clear_ps_src[] =
    "#version 450\n"
    "layout(binding = 0, std140) uniform Clear {\n"
    "    vec4 value;\n"
    "};\n"
    "layout(location = 0) in vec2 uv;\n"
    "layout(location = 0) out vec4 color;\n"
    "void main() {\n"
    "    color = value;\n"
    "    gl_FragDepth = value.a;\n"
    "}\n";

static void clear_pass(PGRAPHD3D11State *r, ID3D11RenderTargetView *rtv,
                       ID3D11DepthStencilView *dsv, const float value[4],
                       ID3D11BlendState *blend,
                       ID3D11DepthStencilState *depth, unsigned stencil,
                       unsigned tw, unsigned th, unsigned x, unsigned y,
                       unsigned w, unsigned h)
{
    D3D11_VIEWPORT vp;
    D3D11_RECT rc;
    D3D11_MAPPED_SUBRESOURCE m;

    if (!r->blit_vs || !r->clear_ps || !blend || !depth) {
        return;
    }
    if (SUCCEEDED(ID3D11DeviceContext_Map(
            r->ctx, (ID3D11Resource *)r->clear_mod.cb, 0,
            D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        memcpy(m.pData, value, 16);
        ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->clear_mod.cb,
                                  0);
    }
    vp.TopLeftX = 0;
    vp.TopLeftY = 0;
    vp.Width = (float)tw;
    vp.Height = (float)th;
    vp.MinDepth = 0;
    vp.MaxDepth = 1;
    rc.left = (LONG)x;
    rc.top = (LONG)y;
    rc.right = (LONG)MIN(x + w, tw);
    rc.bottom = (LONG)MIN(y + h, th);
    ID3D11DeviceContext_OMSetRenderTargets(r->ctx, rtv ? 1 : 0, &rtv, dsv);
    ID3D11DeviceContext_RSSetViewports(r->ctx, 1, &vp);
    ID3D11DeviceContext_RSSetScissorRects(r->ctx, 1, &rc);
    ID3D11DeviceContext_RSSetState(r->ctx, r->blit_raster);
    ID3D11DeviceContext_OMSetDepthStencilState(r->ctx, depth, stencil);
    ID3D11DeviceContext_OMSetBlendState(r->ctx, blend, NULL, 0xffffffffu);
    ID3D11DeviceContext_IASetInputLayout(r->ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(
        r->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(r->ctx, r->blit_vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(r->ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(r->ctx, r->clear_ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(r->ctx, 0, 1, &r->clear_mod.cb);
    ID3D11DeviceContext_Draw(r->ctx, 3, 0);
    invalidate_bindings(r);
}

void pgraph_d3d11_clear_rect(PGRAPHD3D11State *r, D3D11Surface *s,
                             const float rgba[4], unsigned x, unsigned y,
                             unsigned w, unsigned h, uint32_t parameter)
{
    uint32_t key[8] = { 0 };
    D3D11StateObject *o;
    unsigned mask = ((parameter & NV097_CLEAR_SURFACE_R) ? 1 : 0) |
                    ((parameter & NV097_CLEAR_SURFACE_G) ? 2 : 0) |
                    ((parameter & NV097_CLEAR_SURFACE_B) ? 4 : 0) |
                    ((parameter & NV097_CLEAR_SURFACE_A) ? 8 : 0);

    key[1] = mask;
    o = pgraph_d3d11_state_lookup(&r->blend_cache, key);
    if (!o->object) {
        D3D11_BLEND_DESC desc;

        memset(&desc, 0, sizeof(desc));
        desc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        desc.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
        desc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        desc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        desc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        desc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        desc.RenderTarget[0].RenderTargetWriteMask = (UINT8)mask;
        ID3D11Device_CreateBlendState(r->device, &desc,
                                      (ID3D11BlendState **)&o->object);
    }
    clear_pass(r, s->rtv, NULL, rgba, (ID3D11BlendState *)o->object,
               r->blit_depth, 0, SURF_W(s), SURF_H(s), x,
               y, w, h);
}

void pgraph_d3d11_clear_depth_rect(PGRAPHD3D11State *r, D3D11Surface *s,
                                   float depth, int stencil, unsigned x,
                                   unsigned y, unsigned w, unsigned h,
                                   uint32_t parameter)
{
    bool z = parameter & NV097_CLEAR_SURFACE_Z;
    bool st = (parameter & NV097_CLEAR_SURFACE_STENCIL) && s->bpp == 4;
    ID3D11DepthStencilState **slot = &r->clear_depth[(z ? 1 : 0) |
                                                    (st ? 2 : 0)];
    float value[4] = { 0, 0, 0, 0 };

    if (!z && !st) {
        return;
    }
    if (!*slot) {
        D3D11_DEPTH_STENCIL_DESC desc;

        memset(&desc, 0, sizeof(desc));
        desc.DepthEnable = TRUE;
        desc.DepthFunc = D3D11_COMPARISON_ALWAYS;
        desc.DepthWriteMask = z ? D3D11_DEPTH_WRITE_MASK_ALL
                                : D3D11_DEPTH_WRITE_MASK_ZERO;
        desc.StencilEnable = st;
        desc.StencilReadMask = 0xff;
        desc.StencilWriteMask = 0xff;
        desc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        desc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
        desc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_REPLACE;
        desc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_REPLACE;
        desc.BackFace = desc.FrontFace;
        ID3D11Device_CreateDepthStencilState(r->device, &desc, slot);
    }
    value[3] = depth;
    clear_pass(r, NULL, s->dsv, value, r->blit_blend, *slot,
               (unsigned)stencil & 0xff, SURF_W(s),
               SURF_H(s), x, y, w, h);
}

/* --- Zpass pixel counts -----------------------------------------------------
 * A report is written when the GPU has its count, never waited for: the
 * method queues it with the number of queries issued so far, and the queue
 * is served from process_pending_reports as the queries come available,
 * the guest reading the previous value meanwhile, as on the hardware. A
 * clear is queued the same way, so that it lands between the right two
 * reports. Queries and reports are rings of fixed size. */

void pgraph_d3d11_query_end(PGRAPHD3D11State *r)
{
    if (r->query_open) {
        ID3D11DeviceContext_End(
            r->ctx, (ID3D11Asynchronous *)
                        r->queries[(r->queries_issued - 1) %
                                   D3D11_MAX_QUERIES]);
        r->query_open = false;
    }
}

void pgraph_d3d11_query_begin(PGRAPHD3D11State *r)
{
    ID3D11Query *q;

    if (r->query_open) {
        return;
    }
    if (r->queries_issued - r->queries_read == D3D11_MAX_QUERIES) {
        /* none free until a report is served: these draws go uncounted */
        return;
    }
    q = r->queries[r->queries_issued % D3D11_MAX_QUERIES];
    if (!q) {
        return;
    }
    ID3D11DeviceContext_Begin(r->ctx, (ID3D11Asynchronous *)q);
    r->queries_issued++;
    r->query_open = true;
}

static void report_queue(NV2AState *d, bool clear, uint32_t parameter)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    D3D11Report *rep;

    pgraph_d3d11_query_end(r);
    if (r->reports_queued - r->reports_served == D3D11_MAX_REPORTS) {
        /* the oldest gives way: its value is the one the guest lost
         * interest in first */
        r->reports_served++;
    }
    rep = &r->reports[r->reports_queued++ % D3D11_MAX_REPORTS];
    rep->clear = clear;
    rep->parameter = parameter;
    rep->upto = r->queries_issued;
    d->pgraph.reports_pending = true;
}

void pgraph_d3d11_clear_report_value(NV2AState *d)
{
    report_queue(d, true, 0);
}

void pgraph_d3d11_get_report(NV2AState *d, uint32_t parameter)
{
    report_queue(d, false, parameter);
    pgraph_d3d11_process_pending_reports(d);
}

/* 1: the oldest report can be served, 0: its queries are still running. */
int pgraph_d3d11_poll_pending_report(NV2AState *d)
{
    PGRAPHD3D11State *r = d->pgraph.d3d11_renderer_state;
    const D3D11Report *rep;
    UINT64 v;

    if (r->reports_queued == r->reports_served) {
        return 1;
    }
    rep = &r->reports[r->reports_served % D3D11_MAX_REPORTS];
    if ((int)(rep->upto - r->queries_read) <= 0) {
        return 1;
    }
    return ID3D11DeviceContext_GetData(
               r->ctx,
               (ID3D11Asynchronous *)
                   r->queries[(rep->upto - 1) % D3D11_MAX_QUERIES],
               &v, sizeof(v), 0) == S_OK;
}

void pgraph_d3d11_process_pending_reports(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    while (r->reports_queued != r->reports_served) {
        const D3D11Report *rep =
            &r->reports[r->reports_served % D3D11_MAX_REPORTS];

        while ((int)(rep->upto - r->queries_read) > 0) {
            UINT64 v = 0;

            /* flags 0: the call hands a query still in the command
             * buffer to the GPU, or it would never come available */
            if (ID3D11DeviceContext_GetData(
                    r->ctx,
                    (ID3D11Asynchronous *)
                        r->queries[r->queries_read % D3D11_MAX_QUERIES],
                    &v, sizeof(v), 0) != S_OK) {
                return;
            }
            r->zpass_sum += v;
            r->queries_read++;
        }
        if (rep->clear) {
            r->zpass_sum = 0;
        } else {
            pgraph_write_zpass_pixel_cnt_report(
                d, rep->parameter,
                (uint32_t)((r->zpass_sum << 16) /
                           ((uint64_t)r->scale8 * r->scale8)));
        }
        r->reports_served++;
    }
    pg->reports_pending = false;
}

/* --- Image blit: in guest memory -------------------------------------------- */

void pgraph_d3d11_image_blit(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    ContextSurfaces2DState *cs = &pg->context_surfaces_2d;
    ImageBlitState *ib = &pg->image_blit;
    unsigned bpp;
    hwaddr source_len, dest_len, dest_addr, dest_size, clipped;
    uint8_t *source, *dest, *src_row, *dst_row;
    size_t row_bytes, rows, y;
    D3D11Surface *s;

    pgraph_d3d11_surface_update(d, false, true, true);
    switch (cs->color_format) {
    case NV062_SET_COLOR_FORMAT_LE_Y8:
        bpp = 1;
        break;
    case NV062_SET_COLOR_FORMAT_LE_R5G6B5:
        bpp = 2;
        break;
    case NV062_SET_COLOR_FORMAT_LE_A8R8G8B8:
    case NV062_SET_COLOR_FORMAT_LE_X8R8G8B8:
    case NV062_SET_COLOR_FORMAT_LE_X8R8G8B8_Z8R8G8B8:
    case NV062_SET_COLOR_FORMAT_LE_Y32:
        bpp = 4;
        break;
    default:
        return;
    }
    source = nv_dma_map(d, cs->dma_image_source, &source_len);
    dest = nv_dma_map(d, cs->dma_image_dest, &dest_len);
    if (cs->source_offset >= source_len || cs->dest_offset >= dest_len) {
        return;
    }
    source += cs->source_offset;
    dest += cs->dest_offset;
    dest_addr = dest - d->vram_ptr;
    src_row = source + ib->in_y * cs->source_pitch + ib->in_x * bpp;
    dst_row = dest + ib->out_y * cs->dest_pitch + ib->out_x * bpp;
    row_bytes = MIN(MIN(cs->source_pitch, cs->dest_pitch) / bpp, ib->width) *
                bpp;
    rows = ib->height;
    if (!rows || !row_bytes) {
        return;
    }
    dest_size = (rows - 1) * cs->dest_pitch + ib->width * bpp;
    clipped = nv_clip_gpu_tile_blit(d, dst_row - d->vram_ptr, dest_size);
    if (clipped < dest_size) {
        rows = clipped / cs->dest_pitch;
    }
    /* what the GPU drew under the source and around the destination */
    pgraph_d3d11_download_surfaces_in_range_if_dirty(
        d, src_row - d->vram_ptr, (rows - 1) * cs->source_pitch + row_bytes);
    pgraph_d3d11_download_surfaces_in_range_if_dirty(
        d, dst_row - d->vram_ptr, dest_size);
    for (y = 0; y < rows; y++) {
        memmove(dst_row, src_row, row_bytes);
        src_row += cs->source_pitch;
        dst_row += cs->dest_pitch;
    }
    s = pgraph_d3d11_surface_get_within(d, dest_addr + ib->out_y *
                                                           cs->dest_pitch);
    if (s) {
        s->upload_pending = true;
    }
    memory_region_set_client_dirty(d->vram, dest_addr + ib->out_y *
                                                            cs->dest_pitch,
                                   dest_size, DIRTY_MEMORY_VGA);
    memory_region_set_client_dirty(d->vram, dest_addr + ib->out_y *
                                                            cs->dest_pitch,
                                   dest_size, DIRTY_MEMORY_NV2A_TEX);
}

/* --- Setup ----------------------------------------------------------------- */

#define RELEASE(p) \
    do { \
        if (p) { \
            IUnknown_Release((IUnknown *)(p)); \
            (p) = NULL; \
        } \
    } while (0)

void pgraph_d3d11_init_draw(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11_BUFFER_DESC bd;
    D3D11_SAMPLER_DESC sd;
    D3D11_RASTERIZER_DESC rd;
    D3D11_DEPTH_STENCIL_DESC dd;
    D3D11_BLEND_DESC bl;
    D3D11Module mod;

    pgraph_d3d11_state_cache_init(&r->blend_cache, &r->blend_entries,
                                  STATE_CACHE_ENTRIES);
    pgraph_d3d11_state_cache_init(&r->depth_cache, &r->depth_entries,
                                  STATE_CACHE_ENTRIES);
    pgraph_d3d11_state_cache_init(&r->raster_cache, &r->raster_entries,
                                  STATE_CACHE_ENTRIES);

#ifdef PGRAPH_D3D12
    r->ahead = g_new(D3D12AheadCopy, D3D12_AHEAD_COPIES);
    r->n_ahead = 0;
#endif
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = VERTEX_BUFFER_BYTES;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    pgraph_d3d11_check(ID3D11Device_CreateBuffer(r->device, &bd, NULL,
                                                 &r->vertex_buffer),
                       "vertex buffer");
    bd.ByteWidth = INDEX_BUFFER_BYTES;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    pgraph_d3d11_check(ID3D11Device_CreateBuffer(r->device, &bd, NULL,
                                                 &r->index_buffer),
                       "index buffer");
    /* a buffer never written yet is mapped whole the first time */
    r->vertex_at = VERTEX_BUFFER_BYTES;
    r->index_at = INDEX_BUFFER_BYTES;

    if (pgraph_d3d11_compile(r, GLSLC_STAGE_VERTEX, blit_vs_src, &mod,
                             (IUnknown **)&r->blit_vs)) {
        pgraph_d3d11_module_free(&mod);
    }
    if (pgraph_d3d11_compile(r, GLSLC_STAGE_FRAGMENT, blit_ps_src, &mod,
                             (IUnknown **)&r->blit_ps)) {
        pgraph_d3d11_module_free(&mod);
    }
    if (pgraph_d3d11_compile(r, GLSLC_STAGE_FRAGMENT, blit_opaque_ps_src,
                             &mod, (IUnknown **)&r->blit_opaque_ps)) {
        pgraph_d3d11_module_free(&mod);
    }
#ifndef PGRAPH_D3D9 /* there the CPU does what these are for */
    if (pgraph_d3d11_compile(r, GLSLC_STAGE_FRAGMENT, depth_ps_src, &mod,
                             (IUnknown **)&r->depth_ps)) {
        pgraph_d3d11_module_free(&mod);
    }
    if (pgraph_d3d11_compile(r, GLSLC_STAGE_FRAGMENT, zeta_ps_src, &mod,
                             (IUnknown **)&r->zeta_ps)) {
        pgraph_d3d11_module_free(&mod);
    }
#endif
    pgraph_d3d11_compile(r, GLSLC_STAGE_FRAGMENT, clear_ps_src,
                         &r->clear_mod, (IUnknown **)&r->clear_ps);

    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ID3D11Device_CreateSamplerState(r->device, &sd, &r->blit_sampler);
    pgraph_d3d11_compile(r, GLSLC_STAGE_FRAGMENT, overlay_ps_src,
                         &r->overlay_mod, (IUnknown **)&r->overlay_ps);
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
#ifdef PGRAPH_KEEPS_DRAWS
    {
        ID3D11PixelShader *const ps[] = { r->blit_ps, r->blit_opaque_ps,
                                          r->clear_ps, r->overlay_ps,
                                          r->depth_ps, r->zeta_ps };
        unsigned i;

        for (i = 0; i < ARRAY_SIZE(ps); i++) {
            x12_shaders(r->ctx, r->blit_vs, NULL, ps[i], false);
        }
    }
#endif
    ID3D11Device_CreateSamplerState(r->device, &sd, &r->overlay_sampler);
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = TRUE;
    ID3D11Device_CreateRasterizerState(r->device, &rd, &r->blit_raster);
    memset(&dd, 0, sizeof(dd));
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
    dd.BackFace = dd.FrontFace;
    ID3D11Device_CreateDepthStencilState(r->device, &dd, &r->blit_depth);
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ID3D11Device_CreateDepthStencilState(r->device, &dd, &r->depth_write);
    memset(&bl, 0, sizeof(bl));
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = 0xf;
    ID3D11Device_CreateBlendState(r->device, &bl, &r->blit_blend);
    {
        const D3D11_QUERY_DESC qd = { D3D11_QUERY_OCCLUSION, 0 };
        unsigned i;

        for (i = 0; i < D3D11_MAX_QUERIES; i++) {
            ID3D11Device_CreateQuery(r->device, &qd, &r->queries[i]);
        }
    }
#ifdef PGRAPH_KEEPS_DRAWS
    if (r->overlay_ps) {
        /* the overlay pass's pipeline state now, not at a movie's first
         * frame: the pass once, a texel to a texel */
        D3D11_TEXTURE2D_DESC td;
        ID3D11Texture2D *from = NULL, *to = NULL;
        ID3D11ShaderResourceView *srv = NULL;
        ID3D11RenderTargetView *rtv = NULL;
        float v[12] = { 0 };

        memset(&td, 0, sizeof(td));
        td.Width = td.Height = 1;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(ID3D11Device_CreateTexture2D(r->device, &td, NULL,
                                                   &from)) &&
            SUCCEEDED(ID3D11Device_CreateTexture2D(r->device, &td, NULL,
                                                   &to)) &&
            SUCCEEDED(ID3D11Device_CreateShaderResourceView(
                r->device, (ID3D11Resource *)from, NULL, &srv)) &&
            SUCCEEDED(ID3D11Device_CreateRenderTargetView(
                r->device, (ID3D11Resource *)to, NULL, &rtv))) {
            pgraph_d3d11_overlay(r, srv, srv, rtv, 1, 1, v);
        }
        RELEASE(rtv);
        RELEASE(srv);
        RELEASE(to);
        RELEASE(from);
    }
#endif
    invalidate_bindings(r);
}

void pgraph_d3d11_finalize_draw(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    unsigned i;

    lru_flush(&r->blend_cache);
    lru_flush(&r->depth_cache);
    lru_flush(&r->raster_cache);
    g_free(r->blend_entries);
    g_free(r->depth_entries);
    g_free(r->raster_entries);
    r->blend_entries = r->depth_entries = r->raster_entries = NULL;
    for (i = 0; i < D3D11_MAX_QUERIES; i++) {
        RELEASE(r->queries[i]);
    }
    for (i = 0; i < 4; i++) {
        RELEASE(r->clear_depth[i]);
    }
    RELEASE(r->vertex_buffer);
    RELEASE(r->index_buffer);
    RELEASE(r->blit_vs);
    RELEASE(r->blit_ps);
    RELEASE(r->blit_opaque_ps);
    RELEASE(r->depth_ps);
    RELEASE(r->zeta_ps);
    RELEASE(r->depth_write);
    RELEASE(r->clear_ps);
    pgraph_d3d11_module_free(&r->clear_mod);
    RELEASE(r->overlay_ps);
    pgraph_d3d11_module_free(&r->overlay_mod);
    RELEASE(r->overlay_sampler);
    RELEASE(r->blit_sampler);
    RELEASE(r->blit_raster);
    RELEASE(r->blit_depth);
    RELEASE(r->blit_blend);
#ifdef PGRAPH_D3D12
    x12_hold(r->ctx, NULL, NULL);
    g_free(r->ahead);
    r->ahead = NULL;
    r->n_ahead = 0;
#endif
    g_free(r->index_scratch);
    r->index_scratch = NULL;
    r->index_scratch_size = 0;
}
