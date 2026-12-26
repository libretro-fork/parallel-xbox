/* The Metal renderer's back (pgraph/metal/back.c) by itself, on the stand-in
 * for Metal (metal/mtlsim.c): what no test ROM comes to. Borders of a colour
 * Metal's samplers have none of, the bias a level of detail is given, the
 * compressed formats on a GPU without them, depth and stencil to a surface
 * and back, counts of pixels over more than one pass, textures of another
 * kind than the shader's, and draws kept for their pipeline state.
 *
 * MTLSIM_GPU says which GPU; metal/mtlsim.c
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define X12_BACK
#define PGRAPH_METAL 1
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <objc/message.h>
#include "hw/xbox/nv2a/pgraph/d3d11/libretro_shared.h"
#include "hw/xbox/nv2a/pgraph/metal/back.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h"
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "metal/mtlsim_host.h"

/* what the back has of the core */
void g_free(void *p) { free(p); }
void *g_malloc0(size_t n) { return calloc(1, n); }
void *g_malloc0_n(size_t n, size_t m) { return calloc(n, m); }
void *g_malloc_n(size_t n, size_t m) { return malloc(n * m); }
void pgraph_metal_cost(int kind, int64_t from) { (void)kind; (void)from; }
void *pgraph_seed_read(int s, size_t n, unsigned *c) { (void)s; (void)n; *c = 0; return NULL; }
void *pgraph_seed_title_read(int s, size_t n, unsigned *c) { (void)s; (void)n; *c = 0; return NULL; }
bool pgraph_seed_write(int s, size_t n, const void *i, unsigned c) { (void)s; (void)n; (void)i; (void)c; return true; }
static unsigned complaints;
void info_report(const char *fmt, ...) { (void)fmt; }
void error_report(const char *fmt, ...)
{
    va_list ap;

    complaints++;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static unsigned failed;
#define CHECK(ok, ...) \
    do { \
        if (!(ok)) { \
            failed++; \
            printf("FAIL: " __VA_ARGS__); \
            putchar('\n'); \
        } \
    } while (0)

#define W 64
#define H 64
static void *x;
static void *vs, *raster, *no_depth, *write_depth, *plain;

static void *shader(GlslcStage stage, const char *glsl)
{
    GlslcOptions opts = { .emit_layout = true };
    GlslcResult res;
    SpvDxbcResult r;
    void *s = NULL;

    memset(&res, 0, sizeof(res));
    if (!glslc_compile(stage, glsl, &opts, &res)) {
        printf("FAIL: %s\n", res.error);
        exit(1);
    }
    x12_spv_to_dxil(res.words, res.num_words, &r);
    x12_shader(x, stage == GLSLC_STAGE_VERTEX ? 0 : 2, r.bytes, r.size, &s);
    free(r.bytes);
    glslc_result_free_words(&res);
    free(res.uniforms.members);
    free(res.push_constants.members);
    return s;
}

static void *texture(unsigned w, unsigned h, unsigned levels, unsigned slices,
                     DXGI_FORMAT format, unsigned bind, unsigned misc,
                     const D3D11_SUBRESOURCE_DATA *init)
{
    D3D11_TEXTURE2D_DESC d;
    void *t = NULL;

    memset(&d, 0, sizeof(d));
    d.Width = w;
    d.Height = h;
    d.MipLevels = levels;
    d.ArraySize = slices;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.BindFlags = bind;
    d.MiscFlags = misc;
    CHECK(x12_tex(x, &d, 0, init, &t) == S_OK, "a texture");
    return t;
}

static void *view(int kind, void *t, DXGI_FORMAT f)
{
    void *v = NULL;

    return x12_view(x, kind, t, f, &v) == S_OK ? v : NULL;
}

/* a texture's rows, read back as the front does; to be freed */
static uint8_t *read_back(void *t, unsigned bytes)
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    void *st = NULL;
    uint8_t *out;
    unsigned y;

    x12_tex_desc(t, &d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    x12_tex(x, &d, 0, NULL, &st);
    x12_copy(x, st, t);
    out = malloc((size_t)d.Width * d.Height * bytes);
    CHECK(x12_map(x, st, D3D11_MAP_READ, &m) == S_OK, "a read-back");
    for (y = 0; y < d.Height; y++) {
        memcpy(out + (size_t)y * d.Width * bytes,
               (uint8_t *)m.pData + (size_t)y * m.RowPitch,
               (size_t)d.Width * bytes);
    }
    x12_release(st);
    return out;
}

static void *sampler(unsigned filter, unsigned address, float bias,
                     const float *border)
{
    D3D11_SAMPLER_DESC d;
    void *s = NULL;

    memset(&d, 0, sizeof(d));
    d.Filter = (D3D11_FILTER)filter;
    d.AddressU = d.AddressV = d.AddressW = (D3D11_TEXTURE_ADDRESS_MODE)address;
    d.MipLODBias = bias;
    d.MaxLOD = 15.0f;
    if (border) {
        memcpy(d.BorderColor, border, 16);
    }
    x12_state(x, X12_SAMPLER, &d, sizeof(d), &s);
    return s;
}

/* the pass over the whole of the target, as the front's blit_pass() */
static void pass(void *ps, void *srv, void *smp, void *rtv, void *dsv)
{
    D3D11_VIEWPORT vp = { 0, 0, W, H, 0, 1 };
    D3D11_RECT rc = { 0, 0, W, H };
    void *none[1] = { NULL };

    x12_targets(x, rtv ? 1 : 0, &rtv, dsv);
    x12_viewport(x, &vp);
    x12_scissor(x, &rc);
    x12_set(x, X12_SET_RASTER, 0, 1, &raster);
    x12_depth_state(x, dsv ? write_depth : no_depth, 0);
    x12_blend_state(x, plain, NULL);
    x12_set(x, X12_SET_LAYOUT, 0, 1, none);
    x12_topology(x, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    x12_set(x, X12_SET_VS, 0, 1, &vs);
    x12_set(x, X12_SET_GS, 0, 1, none);
    x12_set(x, X12_SET_PS, 0, 1, &ps);
    x12_set(x, X12_SET_SRV, 0, 1, srv ? &srv : none);
    x12_set(x, X12_SET_SAMPLER, 0, 1, smp ? &smp : none);
    x12_draw(x, 3, 0, 0, 0);
}

static const char vs_src[] =
    "#version 450\nlayout(location = 0) out vec2 uv;\nvoid main() {\n"
    "    float a = float((gl_VertexIndex & 1) << 1);\n"
    "    float b = float(gl_VertexIndex & 2);\n    uv = vec2(a, b);\n"
    "    gl_Position = vec4(a * 2.0 - 1.0, b * 2.0 - 1.0, 0.0, 1.0);\n}\n";
/* the texture from a half before it to a half after */
static const char wide_src[] =
    "#version 450\nlayout(binding = 0) uniform sampler2D tex;\n"
    "layout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 c;\n"
    "void main() {\n    c = texture(tex, uv * 2.0 - 0.5);\n}\n";
static const char same_src[] =
    "#version 450\nlayout(binding = 0) uniform sampler2D tex;\n"
    "layout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 c;\n"
    "void main() {\n    c = texture(tex, uv);\n}\n";
static const char cube_src[] =
    "#version 450\nlayout(binding = 0) uniform samplerCube tex;\n"
    "layout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 c;\n"
    "void main() {\n    c = texture(tex, vec3(1.0, uv * 2.0 - 1.0));\n}\n";

static int near(const uint8_t *p, int b, int g, int r, int a, int by)
{
    return abs(p[0] - b) <= by && abs(p[1] - g) <= by &&
           abs(p[2] - r) <= by && abs(p[3] - a) <= by;
}

int main(void)
{
    XemuLibretroD3D11 front;
    void *wide, *same, *cube, *rt, *rtv, *t, *v, *s;
    uint8_t *px;
    unsigned i, k;

    memset(&front, 0, sizeof(front));
    front.adapter = mtlsim_device();
    front.queue = ((id (*)(id, SEL))(void *)objc_msgSend)(
        front.adapter, sel_registerName("newCommandQueue"));
    x = x12_create(front.adapter, &front);
    if (!x) {
        printf("no device\n");
        return 1;
    }
    {
        D3D11_RASTERIZER_DESC r;
        D3D11_DEPTH_STENCIL_DESC d;
        D3D11_BLEND_DESC b;

        memset(&r, 0, sizeof(r));
        memset(&d, 0, sizeof(d));
        memset(&b, 0, sizeof(b));
        r.CullMode = D3D11_CULL_NONE;
        r.ScissorEnable = 1;
        x12_state(x, X12_RASTER, &r, sizeof(r), &raster);
        d.DepthFunc = D3D11_COMPARISON_ALWAYS;
        x12_state(x, X12_DEPTH, &d, sizeof(d), &no_depth);
        d.DepthEnable = 1;
        d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        x12_state(x, X12_DEPTH, &d, sizeof(d), &write_depth);
        b.RenderTarget[0].RenderTargetWriteMask = 15;
        x12_state(x, X12_BLEND, &b, sizeof(b), &plain);
    }
    vs = shader(GLSLC_STAGE_VERTEX, vs_src);
    wide = shader(GLSLC_STAGE_FRAGMENT, wide_src);
    same = shader(GLSLC_STAGE_FRAGMENT, same_src);
    cube = shader(GLSLC_STAGE_FRAGMENT, cube_src);
    rt = texture(W, H, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM,
                 D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0,
                 NULL);
    rtv = view(X12_RTV, rt, DXGI_FORMAT_UNKNOWN);

    /* a border: none of Metal's, and each of them */
    {
        static const float color[4][4] = {
            { 0.2f, 0.4f, 0.8f, 0.6f }, { 0, 0, 0, 0 }, { 0, 0, 0, 1 },
            { 1, 1, 1, 1 }
        };
        uint8_t red[4 * 4 * 4];
        D3D11_SUBRESOURCE_DATA init = { red, 16, 64 };

        for (i = 0; i < 16; i++) {
            red[i * 4] = red[i * 4 + 1] = 0;
            red[i * 4 + 2] = red[i * 4 + 3] = 255;
        }
        t = texture(4, 4, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM,
                    D3D11_BIND_SHADER_RESOURCE, 0, &init);
        v = view(X12_SRV, t, DXGI_FORMAT_UNKNOWN);
        for (i = 0; i < 4; i++) {
            const float *c = color[i];
            int b = (int)(c[2] * 255 + 0.5f), g = (int)(c[1] * 255 + 0.5f);
            int r = (int)(c[0] * 255 + 0.5f), a = (int)(c[3] * 255 + 0.5f);

            s = sampler(0x14, D3D11_TEXTURE_ADDRESS_BORDER, 0, c);
            pass(wide, v, s, rtv, NULL);
            px = read_back(rt, 4);
            CHECK(near(px, b, g, r, a, 0), "border %u: %02x%02x%02x%02x", i,
                  px[3], px[2], px[1], px[0]);
            CHECK(near(px + (32 * W + 32) * 4, 0, 0, 255, 255, 0),
                  "border %u: inside", i);
            /* the texture's edge is at 16: half each a texel's half in */
            k = (32 * W + 16) * 4;
            CHECK(near(px + k, (int)(b * 0.4375f + 0.5f),
                       (int)(g * 0.4375f + 0.5f),
                       (int)(r * 0.4375f + 255 * 0.5625f + 0.5f),
                       (int)(a * 0.4375f + 255 * 0.5625f + 0.5f), 1),
                  "border %u: its edge is %02x%02x%02x%02x", i, px[k + 3],
                  px[k + 2], px[k + 1], px[k]);
            free(px);
            x12_release(s);
        }
        /* a shader that wants a cube, and gets none: nothing */
        s = sampler(0, D3D11_TEXTURE_ADDRESS_CLAMP, 0, NULL);
        pass(cube, v, s, rtv, NULL);
        px = read_back(rt, 4);
        CHECK(near(px, 0, 0, 0, 0, 0), "a texture of another kind");
        free(px);
        x12_release(s);
        x12_release(v);
        x12_release(t);
    }
    /* levels: 64 to 1, each a grey of its own, one to one is level 0 */
    {
        static const float bias[] = { 0, 1, 2, 3, -1 };
        static uint8_t grey[7][64 * 64 * 4];
        D3D11_SUBRESOURCE_DATA init[7];

        for (i = 0; i < 7; i++) {
            memset(grey[i], (int)(i * 40), sizeof(grey[i]));
            init[i].pSysMem = grey[i];
            init[i].SysMemPitch = (64u >> i) * 4;
            init[i].SysMemSlicePitch = 0;
        }
        t = texture(64, 64, 7, 1, DXGI_FORMAT_B8G8R8A8_UNORM,
                    D3D11_BIND_SHADER_RESOURCE, 0, init);
        v = view(X12_SRV, t, DXGI_FORMAT_UNKNOWN);
        for (i = 0; i < 5; i++) {
            int want = bias[i] < 0 ? 0 : (int)bias[i] * 40;

            s = sampler(0, D3D11_TEXTURE_ADDRESS_CLAMP, bias[i], NULL);
            pass(same, v, s, rtv, NULL);
            px = read_back(rt, 4);
            CHECK(px[(20 * W + 20) * 4] == want, "bias %g: level %d", bias[i],
                  px[(20 * W + 20) * 4] / 40);
            free(px);
            x12_release(s);
        }
        x12_release(v);
        x12_release(t);
    }
    /* blocks of all three kinds */
    for (i = 0; i < 3; i++) {
        static const DXGI_FORMAT f[3] = { DXGI_FORMAT_BC1_UNORM,
                                          DXGI_FORMAT_BC2_UNORM,
                                          DXGI_FORMAT_BC3_UNORM };
        /* red and blue, by columns; an alpha of 0x66 */
        static const uint8_t color[8] = { 0x00, 0xf8, 0x1f, 0x00, 0x44, 0x44,
                                          0x44, 0x44 };
        static const uint8_t alpha[2][8] = {
            { 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66 },
            { 0x66, 0x00, 0, 0, 0, 0, 0, 0 }
        };
        uint8_t block[2 * 2][16];
        D3D11_SUBRESOURCE_DATA init;
        unsigned n = i ? 16 : 8;

        memset(block, 0, sizeof(block));
        for (k = 0; k < 4; k++) {
            uint8_t *b = &block[0][0] + k * n;

            if (i) {
                memcpy(b, alpha[i - 1], 8);
            }
            memcpy(b + n - 8, color, 8);
        }
        init.pSysMem = block;
        init.SysMemPitch = 2 * n;
        init.SysMemSlicePitch = 4 * n;
        t = texture(8, 8, 1, 1, f[i], D3D11_BIND_SHADER_RESOURCE, 0, &init);
        v = view(X12_SRV, t, DXGI_FORMAT_UNKNOWN);
        s = sampler(0, D3D11_TEXTURE_ADDRESS_CLAMP, 0, NULL);
        pass(same, v, s, rtv, NULL);
        px = read_back(rt, 4);
        CHECK(near(px + 4 * 4, 0, 0, 255, i ? 0x66 : 255, 0) &&
              near(px + 12 * 4, 255, 0, 0, i ? 0x66 : 255, 0),
              "BC%u: %02x%02x%02x%02x %02x%02x%02x%02x", i + 1, px[19],
              px[18], px[17], px[16], px[51], px[50], px[49], px[48]);
        free(px);
        x12_release(s);
        x12_release(v);
        x12_release(t);
    }
    /* words of depth and stencil, every one as it was */
    {
        D3D11_TEXTURE2D_DESC d;
        D3D11_MAPPED_SUBRESOURCE m;
        uint32_t *w, *got, seed = 1;
        void *st = NULL, *dsv;

        t = texture(256, 256, 1, 1, DXGI_FORMAT_R24G8_TYPELESS,
                    D3D11_BIND_DEPTH_STENCIL, 0, NULL);
        dsv = view(X12_DSV, t, DXGI_FORMAT_D24_UNORM_S8_UINT);
        x12_tex_desc(t, &d);
        d.Usage = D3D11_USAGE_STAGING;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        d.BindFlags = 0;
        x12_tex(x, &d, 0, NULL, &st);
        x12_map(x, st, D3D11_MAP_WRITE, &m);
        w = malloc(65536 * 4);
        for (i = 0; i < 65536; i++) {
            seed = seed * 1664525u + 1013904223u;
            w[i] = i < 256 ? 0xffffff - i : seed ^ seed >> 13;
        }
        memcpy(m.pData, w, 65536 * 4);
        x12_copy(x, t, st);
        got = (uint32_t *)read_back(t, 4);
        for (i = k = 0; i < 65536; i++) {
            k += got[i] != w[i];
        }
        CHECK(!k, "%u of 65536 words of depth and stencil came back others",
              k);
        free(got);
        /* one plane cleared leaves the other */
        x12_clear_depth(x, dsv, D3D11_CLEAR_STENCIL, 0, 0x77);
        got = (uint32_t *)read_back(t, 4);
        for (i = k = 0; i < 65536; i++) {
            k += got[i] != ((w[i] & 0xffffff) | 0x77000000);
        }
        CHECK(!k, "%u words wrong with the stencil cleared", k);
        free(got);
        x12_clear_depth(x, dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
        got = (uint32_t *)read_back(t, 4);
        CHECK(got[77] == 0x77ffffff, "the depth cleared: %08x", got[77]);
        free(got);
        free(w);
        x12_release(st);
        x12_release(dsv);
        x12_release(t);
    }
    /* a count goes on over the passes between its ends */
    {
        void *q = NULL, *other, *otherv;
        uint64_t n = 0;

        other = texture(W, H, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM,
                        D3D11_BIND_RENDER_TARGET, 0, NULL);
        otherv = view(X12_RTV, other, DXGI_FORMAT_UNKNOWN);
        s = sampler(0, D3D11_TEXTURE_ADDRESS_CLAMP, 0, NULL);
        x12_query(x, &q);
        x12_query_begin(x, q);
        for (i = 0; i < 5; i++) {
            pass(same, NULL, s, i & 1 ? otherv : rtv, NULL);
        }
        x12_query_end(x, q);
        pass(same, NULL, s, rtv, NULL);
        while (x12_query_data(x, q, &n) != S_OK) {
        }
        CHECK(n == 5 * W * H, "%u pixels counted of %u", (unsigned)n,
              5 * W * H);
        x12_release(q);
        x12_release(s);
        x12_release(otherv);
        x12_release(other);
    }
    x12_settle(x);
    x12_release(rtv);
    x12_release(rt);
    x12_release(vs);
    x12_release(wide);
    x12_release(same);
    x12_release(cube);
    x12_release(raster);
    x12_release(no_depth);
    x12_release(write_depth);
    x12_release(plain);
    x12_release(x);
    x12_release(x);
    {
        MtlsimCounts c;

        mtlsim_counts(&c);
        CHECK(!c.errors, "%u errors of Metal's", c.errors);
        CHECK(!c.at_draw, "%u pipeline states made by the thread that draws",
              c.at_draw);
        /* the device, and the queue with its thread */
        CHECK(c.alive == 2, "%u objects nobody let go of", c.alive - 2);
    }
    failed += complaints;
    printf("the Metal back: %s\n", failed ? "FAIL" : "PASS");
    return failed != 0;
}
