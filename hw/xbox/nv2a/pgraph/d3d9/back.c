/*
 * Geforce NV2A PGRAPH Direct3D 9 renderer: the device under the front
 *
 * See back.h. Everything here but x9_buffer for constants, x9_shader and
 * x9_release of what those made runs on the GPU thread, the device's only
 * user: it is made without D3DCREATE_MULTITHREADED, so no call takes the
 * runtime's lock.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define COBJMACROS
#define X9_BACK
#include <windows.h>
#include <d3d9.h>
#include <stdlib.h>
#include <string.h>
#include "back.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-sm3.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h"
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "hw/xbox/nv2a/pgraph/d3d11/libretro_shared.h"

#ifndef D3DFMT_INTZ
#define D3DFMT_INTZ ((D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z'))
#endif
#define D3DFMT_NULLRT ((D3DFORMAT)MAKEFOURCC('N', 'U', 'L', 'L'))

#define X9_STREAMS 16
#define X9_SAMPLERS 4
#define X9_INDEX_VERTICES 65536
#define X9_BLOB_MAGIC 0x33395358u /* "XS93" */

enum { K_DEV = 1, K_TEX, K_BUF, K_VIEW, K_STATE, K_LAYOUT, K_SHADER,
       K_QUERY };
enum { BUF_VERTEX, BUF_INDEX, BUF_CONST };
enum { CONV_NONE, CONV_RG8, CONV_RGBA8 };

typedef struct X9Dev X9Dev;

typedef struct X9Obj {
    int kind;
    long refs;
    X9Dev *x;
} X9Obj;

typedef struct X9Tex {
    X9Obj o;
    D3D11_TEXTURE2D_DESC desc;
    unsigned depth;            /* a volume's, else 0 */
    D3DFORMAT fmt;
    int convert, is_depth;
    IDirect3DBaseTexture9 *base;
    IDirect3DSurface9 *surf;   /* level 0, the depth surface, or a staging
                                * texture's memory */
    IDirect3DSurface9 *scratch; /* memory to update a render target from */
    uint8_t *mem;              /* staging with no surface: depth */
    HANDLE shared;
    int locked;
} X9Tex;

typedef struct X9Buf {
    X9Obj o;
    int sub;
    unsigned size;
    IDirect3DVertexBuffer9 *vb;
    IDirect3DIndexBuffer9 *ib;
    uint8_t *mem;
    unsigned version;
} X9Buf;

typedef struct X9View {
    X9Obj o;
    int sub;
    X9Tex *tex;
} X9View;

typedef struct X9State {
    X9Obj o;
    int sub;
    union {
        D3D11_BLEND_DESC blend;
        D3D11_DEPTH_STENCIL_DESC depth;
        D3D11_RASTERIZER_DESC raster;
        D3D11_SAMPLER_DESC sampler;
    } d;
} X9State;

typedef struct X9Layout {
    X9Obj o;
    unsigned n;
    struct {
        uint8_t slot, type, instanced;
    } el[X9_STREAMS];
    /* [1]: with the vertex number as stream 0 */
    IDirect3DVertexDeclaration9 *decl[2];
} X9Layout;

typedef struct X9Blob {
    uint32_t magic, num_tokens, cb_regs, cb_bytes, input_mask;
    int32_t halfpixel_reg;
    /* then the tokens, cb_bytes / 16 uint16_t of the map, cb_bytes / 4
     * bytes of the words' kinds */
} X9Blob;

typedef struct X9Shader {
    X9Obj o;
    int stage;
    X9Blob *blob;
    const uint32_t *tokens;
    const uint16_t *cb_map;
    const uint8_t *cb_int;
    IUnknown *sh;
    int failed;
} X9Shader;

typedef struct X9Query {
    X9Obj o;
    IDirect3DQuery9 *q;
} X9Query;

struct X9Dev {
    X9Obj o;
    HWND window;
    XemuLibretroD3D11 *lib;
    IDirect3D9 *d3d;
    IDirect3DDevice9 *dev;
    int ex, intz, nullrt, scene;
    int gone;                           /* the tests lost it (x9_lost) */
    D3DCAPS9 caps;
    IDirect3DQuery9 *event;
    IDirect3DVertexBuffer9 *index_vb;   /* 0, 1, 2 ... as floats */
    IDirect3DIndexBuffer9 *quad_ib;     /* 0, 1, 2, 3 */
    IDirect3DVertexDeclaration9 *index_decl;
    IDirect3DSurface9 *dummy_rt;
    unsigned dummy_w, dummy_h;
    /* a depth buffer to and from memory (depth_read, depth_write) */
    IDirect3DVertexShader9 *pass_vs;
    IDirect3DPixelShader9 *pack_ps[2], *unpack_ps[2]; /* 24 bits, 16 */
    int pass_half;
    IDirect3DTexture9 *pass_rt, *pass_src;
    IDirect3DSurface9 *pass_rt_surf, *pass_mem;
    unsigned pass_w, pass_h;

    /* what the front has bound */
    X9Shader *vs, *ps;
    X9Buf *vs_cb, *ps_cb, *index;
    X9View *srv[X9_SAMPLERS];
    X9State *sampler[X9_SAMPLERS];
    X9State *raster, *depth, *blend;
    X9Layout *layout;
    X9View *rtv, *dsv;
    unsigned stencil_ref, topology;
    float factor[4];
    D3D11_VIEWPORT vp;
    D3D11_RECT scissor;
    struct {
        X9Buf *buf;
        unsigned stride, offset;
    } stream[X9_STREAMS];
    int flat, alpha_test, alpha_func, alpha_ref, wire;

    /* what the device has */
    X9Shader *dev_vs, *dev_ps;
    X9Buf *dev_vs_cb, *dev_ps_cb;
    unsigned dev_vs_cb_version, dev_ps_cb_version;
    void *dev_tex[X9_SAMPLERS];
    X9State *dev_sampler[X9_SAMPLERS];
    int targets_dirty, view_dirty;
    float dev_half[2];
    X9Shader *dev_half_vs;
    DWORD rs[256];
    uint8_t rs_known[256];
    float consts[256 * 4];
};

/* --- Objects --------------------------------------------------------------- */

static void *obj_new(X9Dev *x, int kind, size_t size)
{
    X9Obj *o = calloc(1, size);

    if (o) {
        o->kind = kind;
        o->refs = 1;
        o->x = x;
    }
    return o;
}

void x9_addref(void *p)
{
    if (p) {
        ((X9Obj *)p)->refs++;
    }
}

#define RELEASE(p) \
    do { \
        if (p) { \
            IUnknown_Release((IUnknown *)(p)); \
            (p) = NULL; \
        } \
    } while (0)

static void dev_free(X9Dev *x)
{
    if (x->dev && x->scene) {
        IDirect3DDevice9_EndScene(x->dev);
    }
    RELEASE(x->event);
    RELEASE(x->index_vb);
    RELEASE(x->quad_ib);
    RELEASE(x->index_decl);
    RELEASE(x->dummy_rt);
    RELEASE(x->pass_vs);
    RELEASE(x->pack_ps[0]);
    RELEASE(x->pack_ps[1]);
    RELEASE(x->unpack_ps[0]);
    RELEASE(x->unpack_ps[1]);
    RELEASE(x->pass_rt_surf);
    RELEASE(x->pass_rt);
    RELEASE(x->pass_src);
    RELEASE(x->pass_mem);
    RELEASE(x->dev);
    RELEASE(x->d3d);
    if (x->window) {
        DestroyWindow(x->window);
    }
    free(x);
}

void x9_release(void *p)
{
    X9Obj *o = p;
    X9Dev *x;
    unsigned i;

    if (!o || --o->refs > 0) {
        return;
    }
    x = o->x;
    switch (o->kind) {
    case K_DEV:
        dev_free((X9Dev *)o);
        return;
    case K_TEX: {
        X9Tex *t = p;

        /* an address may be a later texture's: the device forgets it */
        for (i = 0; x && t->base && i < X9_SAMPLERS; i++) {
            if (x->dev_tex[i] == t->base) {
                IDirect3DDevice9_SetTexture(x->dev, i, NULL);
                x->dev_tex[i] = NULL;
            }
        }
        RELEASE(t->scratch);
        RELEASE(t->surf);
        RELEASE(t->base);
        free(t->mem);
        break;
    }
    case K_BUF: {
        X9Buf *b = p;

        RELEASE(b->vb);
        RELEASE(b->ib);
        free(b->mem);
        if (x) {
            if (x->dev_vs_cb == b) {
                x->dev_vs_cb = NULL;
            }
            if (x->dev_ps_cb == b) {
                x->dev_ps_cb = NULL;
            }
            if (x->vs_cb == b) {
                x->vs_cb = NULL;
            }
            if (x->ps_cb == b) {
                x->ps_cb = NULL;
            }
        }
        break;
    }
    case K_VIEW: {
        X9View *v = p;

        if (x) {
            for (i = 0; i < X9_SAMPLERS; i++) {
                if (x->srv[i] == v) {
                    x->srv[i] = NULL;
                }
            }
            if (x->rtv == v) {
                x->rtv = NULL;
                x->targets_dirty = 1;
            }
            if (x->dsv == v) {
                x->dsv = NULL;
                x->targets_dirty = 1;
            }
        }
        x9_release(v->tex);
        break;
    }
    case K_STATE:
        if (x) {
            for (i = 0; i < X9_SAMPLERS; i++) {
                if (x->sampler[i] == p) {
                    x->sampler[i] = NULL;
                }
                if (x->dev_sampler[i] == p) {
                    x->dev_sampler[i] = NULL;
                }
            }
            if (x->raster == p) {
                x->raster = NULL;
            }
            if (x->depth == p) {
                x->depth = NULL;
            }
            if (x->blend == p) {
                x->blend = NULL;
            }
        }
        break;
    case K_LAYOUT: {
        X9Layout *l = p;

        RELEASE(l->decl[0]);
        RELEASE(l->decl[1]);
        if (x && x->layout == l) {
            x->layout = NULL;
        }
        break;
    }
    case K_SHADER: {
        X9Shader *s = p;

        RELEASE(s->sh);
        free(s->blob);
        if (x) {
            if (x->vs == s) {
                x->vs = NULL;
            }
            if (x->ps == s) {
                x->ps = NULL;
            }
            if (x->dev_vs == s) {
                x->dev_vs = NULL;
            }
            if (x->dev_ps == s) {
                x->dev_ps = NULL;
            }
            if (x->dev_half_vs == s) {
                x->dev_half_vs = NULL;
            }
        }
        break;
    }
    case K_QUERY:
        RELEASE(((X9Query *)p)->q);
        break;
    default:
        break;
    }
    free(o);
}

/* --- The device ------------------------------------------------------------ */

typedef HRESULT (WINAPI *Create9ExFn)(UINT, IDirect3D9Ex **);
typedef IDirect3D9 *(WINAPI *Create9Fn)(UINT);

static int format_ok(X9Dev *x, DWORD usage, D3DRESOURCETYPE type,
                     D3DFORMAT fmt)
{
    return SUCCEEDED(IDirect3D9_CheckDeviceFormat(
        x->d3d, x->caps.AdapterOrdinal, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
        usage, type, fmt));
}

/* --- A depth buffer to and from memory --------------------------------------
 * Direct3D 9 locks no D24S8 buffer. Where the device has depth textures
 * (INTZ) the depth is read by drawing it into a colour target as its
 * bytes, and written by drawing those bytes back as depth. The stencil
 * stays on the device. The passes' shaders are made with the device. */

static const char pass_vs_src[] =
    "#version 450\n"
    "layout(location = 0) out vec2 uv;\n"
    "layout(location = 15) in float number;\n"
    "void main() {\n"
    "    float x = number == 1.0 ? 2.0 : 0.0;\n"
    "    float y = number == 2.0 ? 2.0 : 0.0;\n"
    "    uv = vec2(x, y);\n"
    "    gl_Position = vec4(x * 2.0 - 1.0, y * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

#define PASS_PS_HEAD \
    "#version 450\n" \
    "layout(binding = 0) uniform sampler2D tex;\n" \
    "layout(location = 0) in vec2 uv;\n" \
    "layout(location = 0) out vec4 color;\n" \
    "void main() {\n"

static const char pack24_ps_src[] =
    PASS_PS_HEAD
    "    float v = floor(texture(tex, uv).r * 16777215.0 + 0.5);\n"
    "    float hi = floor(v / 65536.0);\n"
    "    float mid = floor((v - hi * 65536.0) / 256.0);\n"
    "    float lo = v - hi * 65536.0 - mid * 256.0;\n"
    "    color = vec4(hi, mid, lo, 0.0) / 255.0;\n"
    "}\n";

static const char pack16_ps_src[] =
    PASS_PS_HEAD
    "    float v = floor(texture(tex, uv).r * 65535.0 + 0.5);\n"
    "    float mid = floor(v / 256.0);\n"
    "    color = vec4(0.0, mid, v - mid * 256.0, 0.0) / 255.0;\n"
    "}\n";

static const char unpack24_ps_src[] =
    PASS_PS_HEAD
    "    vec4 c = floor(texture(tex, uv) * 255.0 + 0.5);\n"
    "    color = vec4(0.0);\n"
    "    gl_FragDepth = (c.r * 65536.0 + c.g * 256.0 + c.b) / 16777215.0;\n"
    "}\n";

static const char unpack16_ps_src[] =
    PASS_PS_HEAD
    "    vec4 c = floor(texture(tex, uv) * 255.0 + 0.5);\n"
    "    color = vec4(0.0);\n"
    "    gl_FragDepth = (c.g * 256.0 + c.b) / 65535.0;\n"
    "}\n";

static void *pass_shader(X9Dev *x, int vertex, const char *src, int *half)
{
    GlslcOptions opts;
    GlslcResult res;
    SpvSm3Result sm;
    void *sh = NULL;

    memset(&opts, 0, sizeof(opts));
    memset(&res, 0, sizeof(res));
    if (!glslc_compile(vertex ? GLSLC_STAGE_VERTEX : GLSLC_STAGE_FRAGMENT,
                       src, &opts, &res)) {
        return NULL;
    }
    if (spv_to_sm3(res.words, res.num_words, &sm)) {
        if (vertex) {
            *half = sm.halfpixel_reg;
            IDirect3DDevice9_CreateVertexShader(
                x->dev, (const DWORD *)sm.tokens,
                (IDirect3DVertexShader9 **)&sh);
        } else {
            IDirect3DDevice9_CreatePixelShader(
                x->dev, (const DWORD *)sm.tokens,
                (IDirect3DPixelShader9 **)&sh);
        }
        spv_sm3_free(&sm);
    }
    glslc_result_free_words(&res);
    return sh;
}

static void pass_init(X9Dev *x)
{
    if (!x->intz) {
        return;
    }
    x->pass_vs = pass_shader(x, 1, pass_vs_src, &x->pass_half);
    x->pack_ps[0] = pass_shader(x, 0, pack24_ps_src, NULL);
    x->pack_ps[1] = pass_shader(x, 0, pack16_ps_src, NULL);
    x->unpack_ps[0] = pass_shader(x, 0, unpack24_ps_src, NULL);
    x->unpack_ps[1] = pass_shader(x, 0, unpack16_ps_src, NULL);
    if (!x->pass_vs || !x->pack_ps[0] || !x->pack_ps[1] ||
        !x->unpack_ps[0] || !x->unpack_ps[1]) {
        x->intz = 0; /* depth as a buffer alone, never read */
    }
}

void *x9_create(void *adapter, void *shared)
{
    XemuLibretroD3D11 *lib = shared;
    UINT ordinal = adapter ? (UINT)(uintptr_t)adapter - 1 : D3DADAPTER_DEFAULT;
    HMODULE dll = LoadLibraryA("d3d9.dll");
    Create9ExFn create_ex;
    Create9Fn create;
    D3DPRESENT_PARAMETERS pp;
    X9Dev *x;
    DWORD vp;
    HRESULT hr = E_FAIL;
    float *f;
    uint16_t *ix;
    unsigned i;
    static const D3DVERTEXELEMENT9 index_el[] = {
        { 0, 0, D3DDECLTYPE_FLOAT1, D3DDECLMETHOD_DEFAULT,
          D3DDECLUSAGE_TEXCOORD, X9_INDEX_LOCATION },
        D3DDECL_END()
    };

    if (!dll) {
        return NULL;
    }
    x = obj_new(NULL, K_DEV, sizeof(*x));
    if (!x) {
        return NULL;
    }
    x->o.x = x;
    x->lib = lib;
    create_ex = (Create9ExFn)(void *)GetProcAddress(dll, "Direct3DCreate9Ex");
    create = (Create9Fn)(void *)GetProcAddress(dll, "Direct3DCreate9");
    if (create_ex) {
        IDirect3D9Ex *ex = NULL;

        if (SUCCEEDED(create_ex(D3D_SDK_VERSION, &ex)) && ex) {
            x->d3d = (IDirect3D9 *)ex;
            x->ex = 1;
        }
    }
    if (!x->d3d && create) {
        x->d3d = create(D3D_SDK_VERSION);
    }
    if (!x->d3d ||
        FAILED(IDirect3D9_GetDeviceCaps(x->d3d, ordinal, D3DDEVTYPE_HAL,
                                        &x->caps)) ||
        x->caps.PixelShaderVersion < D3DPS_VERSION(3, 0)) {
        dev_free(x);
        return NULL;
    }
    x->window = CreateWindowExA(0, "STATIC", "parallel-xbox", WS_POPUP, 0, 0,
                                16, 16, NULL, NULL, NULL, NULL);
    memset(&pp, 0, sizeof(pp));
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = pp.BackBufferHeight = 16;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.hDeviceWindow = x->window;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    /* the emulated CPU's floating point is this thread's: left as it is.
     * A vertex stage the hardware has none for runs in the runtime. */
    vp = D3DCREATE_FPU_PRESERVE |
         ((x->caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) &&
          x->caps.VertexShaderVersion >= D3DVS_VERSION(3, 0)
              ? D3DCREATE_HARDWARE_VERTEXPROCESSING
              : D3DCREATE_SOFTWARE_VERTEXPROCESSING);
    if (x->ex) {
        hr = IDirect3D9Ex_CreateDeviceEx(
            (IDirect3D9Ex *)x->d3d, ordinal, D3DDEVTYPE_HAL, x->window, vp,
            &pp, NULL, (IDirect3DDevice9Ex **)&x->dev);
        if (FAILED(hr)) {
            x->dev = NULL;
            x->ex = 0;
        }
    }
    if (!x->dev) {
        hr = IDirect3D9_CreateDevice(x->d3d, ordinal, D3DDEVTYPE_HAL,
                                     x->window, vp, &pp, &x->dev);
    }
    if (FAILED(hr) || !x->dev) {
        x->dev = NULL;
        dev_free(x);
        return NULL;
    }
    if (!x->ex && lib) {
        /* no shared textures: frames cross as memory */
        retro_atomic_store_relaxed_int(&lib->cpu_frames, 1);
    }
    x->intz = format_ok(x, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE,
                        D3DFMT_INTZ);
    x->nullrt = format_ok(x, D3DUSAGE_RENDERTARGET, D3DRTYPE_SURFACE,
                          D3DFMT_NULLRT);
    IDirect3DDevice9_CreateQuery(x->dev, D3DQUERYTYPE_EVENT, &x->event);
    if (FAILED(IDirect3DDevice9_CreateVertexBuffer(
            x->dev, X9_INDEX_VERTICES * 4, D3DUSAGE_WRITEONLY, 0,
            D3DPOOL_DEFAULT, &x->index_vb, NULL)) ||
        FAILED(IDirect3DDevice9_CreateIndexBuffer(
            x->dev, 8, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT,
            &x->quad_ib, NULL)) ||
        FAILED(IDirect3DDevice9_CreateVertexDeclaration(x->dev, index_el,
                                                        &x->index_decl))) {
        dev_free(x);
        return NULL;
    }
    if (SUCCEEDED(IDirect3DVertexBuffer9_Lock(x->index_vb, 0, 0,
                                              (void **)&f, 0))) {
        for (i = 0; i < X9_INDEX_VERTICES; i++) {
            f[i] = (float)i;
        }
        IDirect3DVertexBuffer9_Unlock(x->index_vb);
    }
    if (SUCCEEDED(IDirect3DIndexBuffer9_Lock(x->quad_ib, 0, 0, (void **)&ix,
                                             0))) {
        for (i = 0; i < 4; i++) {
            ix[i] = (uint16_t)i;
        }
        IDirect3DIndexBuffer9_Unlock(x->quad_ib);
    }
    pass_init(x);
    x->scene = SUCCEEDED(IDirect3DDevice9_BeginScene(x->dev));
    x->targets_dirty = x->view_dirty = 1;
    x->o.refs = 2;
    return x;
}

static void rs(X9Dev *x, D3DRENDERSTATETYPE s, DWORD v)
{
    if ((unsigned)s < 256) {
        if (x->rs_known[s] && x->rs[s] == v) {
            return;
        }
        x->rs_known[s] = 1;
        x->rs[s] = v;
    }
    IDirect3DDevice9_SetRenderState(x->dev, s, v);
}

static DWORD fbits(float f)
{
    DWORD d;

    memcpy(&d, &f, 4);
    return d;
}

/* --- Textures -------------------------------------------------------------- */

static D3DFORMAT format_of(DXGI_FORMAT f, int *convert, int *is_depth)
{
    *convert = CONV_NONE;
    *is_depth = 0;
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_UNORM: return D3DFMT_A8R8G8B8;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        *convert = CONV_RGBA8;
        return D3DFMT_A8R8G8B8;
    case DXGI_FORMAT_R8_UNORM: return D3DFMT_L8;
    case DXGI_FORMAT_R8G8_UNORM:
        *convert = CONV_RG8;
        return D3DFMT_X8R8G8B8;
    case DXGI_FORMAT_R8G8B8A8_SNORM: return D3DFMT_Q8W8V8U8;
    case DXGI_FORMAT_R16G16_SNORM: return D3DFMT_V16U16;
    case DXGI_FORMAT_R16_UNORM: return D3DFMT_L16;
    case DXGI_FORMAT_R16G16_FLOAT: return D3DFMT_G16R16F;
    case DXGI_FORMAT_R32G32B32A32_FLOAT: return D3DFMT_A32B32G32R32F;
    case DXGI_FORMAT_BC1_UNORM: return D3DFMT_DXT1;
    case DXGI_FORMAT_BC2_UNORM: return D3DFMT_DXT3;
    case DXGI_FORMAT_BC3_UNORM: return D3DFMT_DXT5;
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
        *is_depth = 1;
        return D3DFMT_D24S8;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D16_UNORM:
        *is_depth = 1;
        return D3DFMT_D16;
    default: return D3DFMT_UNKNOWN;
    }
}

/* rows bytes a row of a level w wide, and how many rows */
static unsigned level_rows(D3DFORMAT fmt, int convert, unsigned w,
                           unsigned h, unsigned *bytes)
{
    switch (fmt) {
    case D3DFMT_DXT1:
        *bytes = ((w + 3) / 4) * 8;
        return (h + 3) / 4;
    case D3DFMT_DXT3:
    case D3DFMT_DXT5:
        *bytes = ((w + 3) / 4) * 16;
        return (h + 3) / 4;
    case D3DFMT_L8: *bytes = w; break;
    case D3DFMT_L16: *bytes = w * 2; break;
    case D3DFMT_A32B32G32R32F: *bytes = w * 16; break;
    default: *bytes = w * (convert == CONV_RG8 ? 2 : 4); break;
    }
    return h;
}

static void rows_copy(uint8_t *dst, unsigned dst_pitch, const uint8_t *src,
                      unsigned src_pitch, D3DFORMAT fmt, int convert,
                      unsigned w, unsigned h)
{
    unsigned bytes, rows = level_rows(fmt, convert, w, h, &bytes), y, i;

    for (y = 0; y < rows; y++) {
        const uint8_t *s = src + (size_t)y * src_pitch;
        uint8_t *d = dst + (size_t)y * dst_pitch;

        if (convert == CONV_RG8) {
            for (i = 0; i < w; i++) {
                d[i * 4 + 0] = 0;
                d[i * 4 + 1] = s[i * 2 + 1];
                d[i * 4 + 2] = s[i * 2];
                d[i * 4 + 3] = 0xff;
            }
        } else if (convert == CONV_RGBA8) {
            for (i = 0; i < w; i++) {
                d[i * 4 + 0] = s[i * 4 + 2];
                d[i * 4 + 1] = s[i * 4 + 1];
                d[i * 4 + 2] = s[i * 4];
                d[i * 4 + 3] = s[i * 4 + 3];
            }
        } else {
            memcpy(d, s, bytes);
        }
    }
}

static HRESULT tex_fill(X9Dev *x, X9Tex *t, IDirect3DBaseTexture9 *into,
                        const D3D11_SUBRESOURCE_DATA *init)
{
    unsigned levels = t->desc.MipLevels, faces = t->desc.ArraySize, face,
             level;
    int cube = !!(t->desc.MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE);

    for (face = 0; face < (cube ? faces : 1); face++) {
        unsigned w = t->desc.Width, h = t->desc.Height;

        for (level = 0; level < levels; level++) {
            const D3D11_SUBRESOURCE_DATA *sd = &init[face * levels + level];
            D3DLOCKED_RECT lr;
            HRESULT hr;

            if (cube) {
                hr = IDirect3DCubeTexture9_LockRect(
                    (IDirect3DCubeTexture9 *)into, (D3DCUBEMAP_FACES)face,
                    level, &lr, NULL, 0);
            } else {
                hr = IDirect3DTexture9_LockRect((IDirect3DTexture9 *)into,
                                                level, &lr, NULL, 0);
            }
            if (FAILED(hr)) {
                return hr;
            }
            rows_copy(lr.pBits, (unsigned)lr.Pitch, sd->pSysMem,
                      sd->SysMemPitch, t->fmt, t->convert, w, h);
            if (cube) {
                IDirect3DCubeTexture9_UnlockRect(
                    (IDirect3DCubeTexture9 *)into, (D3DCUBEMAP_FACES)face,
                    level);
            } else {
                IDirect3DTexture9_UnlockRect((IDirect3DTexture9 *)into,
                                             level);
            }
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
    }
    return S_OK;
}

static HRESULT tex_make(X9Dev *x, X9Tex *t, DWORD usage, D3DPOOL pool,
                        IDirect3DBaseTexture9 **out, HANDLE *shared)
{
    if (t->desc.MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE) {
        return IDirect3DDevice9_CreateCubeTexture(
            x->dev, t->desc.Width, t->desc.MipLevels, usage, t->fmt, pool,
            (IDirect3DCubeTexture9 **)out, NULL);
    }
    return IDirect3DDevice9_CreateTexture(
        x->dev, t->desc.Width, t->desc.Height, t->desc.MipLevels, usage,
        t->fmt, pool, (IDirect3DTexture9 **)out, shared);
}

HRESULT x9_tex(void *xp, const D3D11_TEXTURE2D_DESC *desc, unsigned depth,
               const D3D11_SUBRESOURCE_DATA *init, void **out)
{
    X9Dev *x = xp;
    X9Tex *t = obj_new(x, K_TEX, sizeof(*t));
    HRESULT hr = S_OK;

    *out = NULL;
    if (!t) {
        return E_OUTOFMEMORY;
    }
    t->desc = *desc;
    t->fmt = format_of(desc->Format, &t->convert, &t->is_depth);
    if (t->fmt == D3DFMT_UNKNOWN) {
        free(t);
        return E_INVALIDARG;
    }
    if (desc->Usage == D3D11_USAGE_STAGING) {
        if (t->is_depth) {
            /* a depth buffer is not read back: zeroes */
            t->mem = calloc((size_t)desc->Width * desc->Height, 4);
            hr = t->mem ? S_OK : E_OUTOFMEMORY;
        } else {
            hr = IDirect3DDevice9_CreateOffscreenPlainSurface(
                x->dev, desc->Width, desc->Height, t->fmt, D3DPOOL_SYSTEMMEM,
                &t->surf, NULL);
        }
    } else if (desc->BindFlags & D3D11_BIND_DEPTH_STENCIL) {
        if (x->intz) {
            hr = IDirect3DDevice9_CreateTexture(
                x->dev, desc->Width, desc->Height, 1, D3DUSAGE_DEPTHSTENCIL,
                D3DFMT_INTZ, D3DPOOL_DEFAULT, (IDirect3DTexture9 **)&t->base,
                NULL);
            if (SUCCEEDED(hr)) {
                hr = IDirect3DTexture9_GetSurfaceLevel(
                    (IDirect3DTexture9 *)t->base, 0, &t->surf);
            }
        } else {
            hr = IDirect3DDevice9_CreateDepthStencilSurface(
                x->dev, desc->Width, desc->Height, t->fmt,
                D3DMULTISAMPLE_NONE, 0, FALSE, &t->surf, NULL);
        }
    } else if (desc->BindFlags & D3D11_BIND_RENDER_TARGET) {
        int share = (desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED) && x->ex;

        t->desc.MipLevels = 1;
        hr = tex_make(x, t, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, &t->base,
                      share ? &t->shared : NULL);
        if ((desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED) && !t->shared &&
            x->lib) {
            /* a runtime that shares nothing (Wine's): memory */
            retro_atomic_store_relaxed_int(&x->lib->cpu_frames, 1);
        }
        if (SUCCEEDED(hr)) {
            hr = IDirect3DTexture9_GetSurfaceLevel(
                (IDirect3DTexture9 *)t->base, 0, &t->surf);
        }
    } else if (init && !x->ex) {
        hr = tex_make(x, t, 0, D3DPOOL_MANAGED, &t->base, NULL);
        if (SUCCEEDED(hr)) {
            hr = tex_fill(x, t, t->base, init);
        }
    } else if (init) {
        /* no managed pool on an Ex device: through memory */
        IDirect3DBaseTexture9 *mem = NULL;

        hr = tex_make(x, t, 0, D3DPOOL_SYSTEMMEM, &mem, NULL);
        if (SUCCEEDED(hr)) {
            hr = tex_fill(x, t, mem, init);
        }
        if (SUCCEEDED(hr)) {
            hr = tex_make(x, t, 0, D3DPOOL_DEFAULT, &t->base, NULL);
        }
        if (SUCCEEDED(hr)) {
            hr = IDirect3DDevice9_UpdateTexture(x->dev, mem, t->base);
        }
        RELEASE(mem);
    } else {
        /* written whole by x9_update */
        hr = tex_make(x, t, D3DUSAGE_DYNAMIC, D3DPOOL_DEFAULT, &t->base,
                      NULL);
    }
    (void)depth;
    if (FAILED(hr)) {
        x9_release(t);
        return hr;
    }
    *out = t;
    return S_OK;
}

HRESULT x9_tex3d(void *xp, const D3D11_TEXTURE3D_DESC *desc,
                 const D3D11_SUBRESOURCE_DATA *init, void **out)
{
    X9Dev *x = xp;
    X9Tex *t = obj_new(x, K_TEX, sizeof(*t));
    IDirect3DVolumeTexture9 *mem = NULL, *vol = NULL;
    unsigned level, w = desc->Width, h = desc->Height, d = desc->Depth, z;
    HRESULT hr;

    *out = NULL;
    if (!t) {
        return E_OUTOFMEMORY;
    }
    t->desc.Width = desc->Width;
    t->desc.Height = desc->Height;
    t->desc.MipLevels = desc->MipLevels;
    t->desc.Format = desc->Format;
    t->depth = desc->Depth;
    t->fmt = format_of(desc->Format, &t->convert, &t->is_depth);
    if (t->fmt == D3DFMT_UNKNOWN || !init) {
        free(t);
        return E_INVALIDARG;
    }
    hr = IDirect3DDevice9_CreateVolumeTexture(
        x->dev, w, h, d, desc->MipLevels, 0, t->fmt,
        x->ex ? D3DPOOL_SYSTEMMEM : D3DPOOL_MANAGED, &mem, NULL);
    for (level = 0; SUCCEEDED(hr) && level < desc->MipLevels; level++) {
        D3DLOCKED_BOX lb;

        hr = IDirect3DVolumeTexture9_LockBox(mem, level, &lb, NULL, 0);
        if (FAILED(hr)) {
            break;
        }
        for (z = 0; z < d; z++) {
            rows_copy((uint8_t *)lb.pBits + (size_t)z * lb.SlicePitch,
                      (unsigned)lb.RowPitch,
                      (const uint8_t *)init[level].pSysMem +
                          (size_t)z * init[level].SysMemSlicePitch,
                      init[level].SysMemPitch, t->fmt, t->convert, w, h);
        }
        IDirect3DVolumeTexture9_UnlockBox(mem, level);
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
        d = d > 1 ? d / 2 : 1;
    }
    if (SUCCEEDED(hr) && x->ex) {
        hr = IDirect3DDevice9_CreateVolumeTexture(
            x->dev, desc->Width, desc->Height, desc->Depth, desc->MipLevels,
            0, t->fmt, D3DPOOL_DEFAULT, &vol, NULL);
        if (SUCCEEDED(hr)) {
            hr = IDirect3DDevice9_UpdateTexture(
                x->dev, (IDirect3DBaseTexture9 *)mem,
                (IDirect3DBaseTexture9 *)vol);
        }
        RELEASE(mem);
        mem = vol;
    }
    if (FAILED(hr)) {
        RELEASE(mem);
        free(t);
        return hr;
    }
    t->base = (IDirect3DBaseTexture9 *)mem;
    *out = t;
    return S_OK;
}

void x9_tex_desc(void *tex, D3D11_TEXTURE2D_DESC *desc)
{
    *desc = ((X9Tex *)tex)->desc;
}

void *x9_tex_shared(void *tex)
{
    return ((X9Tex *)tex)->shared;
}

HRESULT x9_view(void *xp, int kind, void *tex, void **out)
{
    X9View *v = obj_new(xp, K_VIEW, sizeof(*v));

    *out = NULL;
    if (!v) {
        return E_OUTOFMEMORY;
    }
    v->sub = kind;
    v->tex = tex;
    x9_addref(tex);
    *out = v;
    return S_OK;
}

/* --- Buffers, states, layouts, shaders, queries ---------------------------- */

HRESULT x9_buffer(void *xp, const D3D11_BUFFER_DESC *desc, void **out)
{
    X9Dev *x = xp;
    X9Buf *b = obj_new(x, K_BUF, sizeof(*b));
    HRESULT hr = S_OK;

    *out = NULL;
    if (!b) {
        return E_OUTOFMEMORY;
    }
    b->size = desc->ByteWidth;
    if (desc->BindFlags & D3D11_BIND_VERTEX_BUFFER) {
        b->sub = BUF_VERTEX;
        hr = IDirect3DDevice9_CreateVertexBuffer(
            x->dev, b->size, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0,
            D3DPOOL_DEFAULT, &b->vb, NULL);
    } else if (desc->BindFlags & D3D11_BIND_INDEX_BUFFER) {
        b->sub = BUF_INDEX;
        hr = IDirect3DDevice9_CreateIndexBuffer(
            x->dev, b->size, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
            D3DFMT_INDEX32, D3DPOOL_DEFAULT, &b->ib, NULL);
    } else {
        /* constants: memory, and no device call (a worker may be here) */
        b->sub = BUF_CONST;
        b->mem = calloc(1, b->size + 16);
        hr = b->mem ? S_OK : E_OUTOFMEMORY;
    }
    if (FAILED(hr)) {
        free(b);
        return hr;
    }
    *out = b;
    return S_OK;
}

HRESULT x9_state(void *xp, int kind, const void *desc, size_t size,
                 void **out)
{
    X9State *s = obj_new(xp, K_STATE, sizeof(*s));

    *out = NULL;
    if (!s) {
        return E_OUTOFMEMORY;
    }
    s->sub = kind;
    memcpy(&s->d, desc, size < sizeof(s->d) ? size : sizeof(s->d));
    *out = s;
    return S_OK;
}

HRESULT x9_layout(void *xp, const D3D11_INPUT_ELEMENT_DESC *el, unsigned n,
                  void **out)
{
    X9Layout *l = obj_new(xp, K_LAYOUT, sizeof(*l));
    unsigned i;

    *out = NULL;
    if (!l) {
        return E_OUTOFMEMORY;
    }
    for (i = 0; i < n && l->n < X9_STREAMS; i++) {
        uint8_t type;

        switch (el[i].Format) {
        case DXGI_FORMAT_R32_FLOAT: type = D3DDECLTYPE_FLOAT1; break;
        case DXGI_FORMAT_R32G32_FLOAT: type = D3DDECLTYPE_FLOAT2; break;
        case DXGI_FORMAT_R32G32B32_FLOAT: type = D3DDECLTYPE_FLOAT3; break;
        case DXGI_FORMAT_R32G32B32A32_FLOAT: type = D3DDECLTYPE_FLOAT4; break;
        case DXGI_FORMAT_B8G8R8A8_UNORM: type = D3DDECLTYPE_D3DCOLOR; break;
        case DXGI_FORMAT_R8G8B8A8_UNORM: type = D3DDECLTYPE_UBYTE4N; break;
        case DXGI_FORMAT_R16G16_SNORM: type = D3DDECLTYPE_SHORT2N; break;
        case DXGI_FORMAT_R16G16B16A16_SNORM: type = D3DDECLTYPE_SHORT4N; break;
        default:
            free(l);
            return E_INVALIDARG;
        }
        l->el[l->n].slot = (uint8_t)el[i].InputSlot;
        l->el[l->n].type = type;
        l->el[l->n].instanced =
            el[i].InputSlotClass == D3D11_INPUT_PER_INSTANCE_DATA;
        l->n++;
    }
    *out = l;
    return S_OK;
}

/* No device call: a worker may be the caller. The device's shader is made
 * when the GPU thread first binds this one. */
HRESULT x9_shader(void *xp, int stage, const void *bytes, size_t size,
                  void **out)
{
    const X9Blob *in = bytes;
    X9Shader *s;

    *out = NULL;
    if (size < sizeof(*in) || in->magic != X9_BLOB_MAGIC) {
        return E_INVALIDARG;
    }
    s = obj_new(xp, K_SHADER, sizeof(*s));
    if (!s) {
        return E_OUTOFMEMORY;
    }
    s->blob = malloc(size);
    if (!s->blob) {
        free(s);
        return E_OUTOFMEMORY;
    }
    memcpy(s->blob, bytes, size);
    s->stage = stage;
    s->tokens = (const uint32_t *)(s->blob + 1);
    s->cb_map = (const uint16_t *)(s->tokens + s->blob->num_tokens);
    s->cb_int = (const uint8_t *)(s->cb_map + (s->blob->cb_bytes + 15) / 16);
    *out = s;
    return S_OK;
}

int x9_spv_to_sm3(const uint32_t *words, size_t num_words,
                  struct SpvDxbcResult *out)
{
    SpvSm3Result r;
    X9Blob *b;
    size_t maps, size;

    memset(out, 0, sizeof(*out));
    if (!spv_to_sm3(words, num_words, &r)) {
        memcpy(out->error, r.error, sizeof(out->error));
        return 0;
    }
    maps = (r.cb_bytes + 15) / 16;
    size = sizeof(*b) + r.num_tokens * 4 + maps * 2 + maps * 4;
    b = calloc(1, size + 8);
    if (!b) {
        spv_sm3_free(&r);
        return 0;
    }
    b->magic = X9_BLOB_MAGIC;
    b->num_tokens = (uint32_t)r.num_tokens;
    b->cb_regs = r.cb_regs;
    b->cb_bytes = r.cb_bytes;
    b->input_mask = r.input_mask;
    b->halfpixel_reg = r.halfpixel_reg;
    memcpy(b + 1, r.tokens, r.num_tokens * 4);
    if (maps) {
        uint8_t *p = (uint8_t *)(b + 1) + r.num_tokens * 4;

        memcpy(p, r.cb_map, maps * 2);
        memcpy(p + maps * 2, r.cb_int, r.cb_bytes / 4);
    }
    out->bytes = (uint8_t *)b;
    out->size = size;
    /* the vertex number is the back's own stream, not the front's */
    out->input_mask = r.input_mask & ~(1u << X9_INDEX_LOCATION);
    out->tex_mask = r.tex_mask;
    if (r.cb_bytes) {
        out->cb_mask = 1;
        out->cb_bytes[0] = r.cb_bytes;
    }
    spv_sm3_free(&r);
    return 1;
}

HRESULT x9_query(void *xp, void **out)
{
    X9Dev *x = xp;
    X9Query *q = obj_new(x, K_QUERY, sizeof(*q));
    HRESULT hr;

    *out = NULL;
    if (!q) {
        return E_OUTOFMEMORY;
    }
    hr = IDirect3DDevice9_CreateQuery(x->dev, D3DQUERYTYPE_OCCLUSION, &q->q);
    if (FAILED(hr)) {
        free(q);
        return hr;
    }
    *out = q;
    return S_OK;
}

void x9_query_begin(void *xp, void *q)
{
    IDirect3DQuery9_Issue(((X9Query *)q)->q, D3DISSUE_BEGIN);
}

void x9_query_end(void *xp, void *q)
{
    IDirect3DQuery9_Issue(((X9Query *)q)->q, D3DISSUE_END);
}

HRESULT x9_query_data(void *xp, void *q, void *data)
{
    DWORD n = 0;
    HRESULT hr = IDirect3DQuery9_GetData(((X9Query *)q)->q, &n, sizeof(n), 0);

    if (hr == S_OK) {
        *(UINT64 *)data = n;
    }
    return hr;
}

/* --- Memory in and out ----------------------------------------------------- */

HRESULT x9_map(void *xp, void *res, D3D11_MAP how,
               D3D11_MAPPED_SUBRESOURCE *m)
{
    X9Obj *o = res;
    HRESULT hr;

    memset(m, 0, sizeof(*m));
    if (o->kind == K_BUF) {
        X9Buf *b = res;
        DWORD flags = how == D3D11_MAP_WRITE_DISCARD ? D3DLOCK_DISCARD
                    : how == D3D11_MAP_WRITE_NO_OVERWRITE ? D3DLOCK_NOOVERWRITE
                    : 0;

        if (b->sub == BUF_CONST) {
            b->version++;
            m->pData = b->mem;
            return S_OK;
        }
        if (b->sub == BUF_VERTEX) {
            hr = IDirect3DVertexBuffer9_Lock(b->vb, 0, 0, &m->pData, flags);
        } else {
            hr = IDirect3DIndexBuffer9_Lock(b->ib, 0, 0, &m->pData, flags);
        }
        return hr;
    }
    if (o->kind == K_TEX) {
        X9Tex *t = res;
        D3DLOCKED_RECT lr;

        if (t->mem) {
            /* rows four bytes a pixel apart, a D16's two used */
            m->pData = t->mem;
            m->RowPitch = t->desc.Width * 4;
            return S_OK;
        }
        if (!t->surf || t->desc.Usage != D3D11_USAGE_STAGING) {
            return E_FAIL;
        }
        hr = IDirect3DSurface9_LockRect(
            t->surf, &lr, NULL, how == D3D11_MAP_READ ? D3DLOCK_READONLY : 0);
        if (FAILED(hr)) {
            return hr;
        }
        t->locked = 1;
        m->pData = lr.pBits;
        m->RowPitch = (UINT)lr.Pitch;
        return S_OK;
    }
    return E_FAIL;
}

void x9_unmap(void *xp, void *res)
{
    X9Obj *o = res;

    if (o->kind == K_BUF) {
        X9Buf *b = res;

        if (b->sub == BUF_VERTEX) {
            IDirect3DVertexBuffer9_Unlock(b->vb);
        } else if (b->sub == BUF_INDEX) {
            IDirect3DIndexBuffer9_Unlock(b->ib);
        }
    } else if (o->kind == K_TEX) {
        X9Tex *t = res;

        if (t->locked) {
            IDirect3DSurface9_UnlockRect(t->surf);
            t->locked = 0;
        }
    }
}

static int targets_apply(X9Dev *x, X9Tex *color, X9Tex *depth, int whole);

/* The objects of a depth pass, for buffers of this size */
static int pass_size(X9Dev *x, unsigned w, unsigned h)
{
    if (x->pass_rt && x->pass_w == w && x->pass_h == h) {
        return 1;
    }
    RELEASE(x->pass_rt_surf);
    RELEASE(x->pass_rt);
    RELEASE(x->pass_src);
    RELEASE(x->pass_mem);
    x->pass_w = x->pass_h = 0;
    if (FAILED(IDirect3DDevice9_CreateTexture(
            x->dev, w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
            D3DPOOL_DEFAULT, &x->pass_rt, NULL)) ||
        FAILED(IDirect3DTexture9_GetSurfaceLevel(x->pass_rt, 0,
                                                 &x->pass_rt_surf)) ||
        FAILED(IDirect3DDevice9_CreateTexture(
            x->dev, w, h, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8,
            D3DPOOL_DEFAULT, &x->pass_src, NULL)) ||
        FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(
            x->dev, w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &x->pass_mem,
            NULL))) {
        return 0;
    }
    x->pass_w = w;
    x->pass_h = h;
    return 1;
}

/* One triangle over the bound targets with the pass's shaders; what it
 * leaves on the device the next draw sets again. */
static void pass_draw(X9Dev *x, IDirect3DPixelShader9 *ps,
                      IDirect3DBaseTexture9 *tex, unsigned w, unsigned h,
                      int depth)
{
    float half[4] = { 0, 0, 0, 0 };

    half[0] = -1.0f / (float)w;
    half[1] = 1.0f / (float)h;
    IDirect3DDevice9_SetVertexShader(x->dev, x->pass_vs);
    IDirect3DDevice9_SetPixelShader(x->dev, ps);
    if (x->pass_half >= 0) {
        IDirect3DDevice9_SetVertexShaderConstantF(x->dev, (UINT)x->pass_half,
                                                  half, 1);
    }
    IDirect3DDevice9_SetTexture(x->dev, 0, tex);
    IDirect3DDevice9_SetSamplerState(x->dev, 0, D3DSAMP_MAGFILTER,
                                     D3DTEXF_POINT);
    IDirect3DDevice9_SetSamplerState(x->dev, 0, D3DSAMP_MINFILTER,
                                     D3DTEXF_POINT);
    IDirect3DDevice9_SetSamplerState(x->dev, 0, D3DSAMP_MIPFILTER,
                                     D3DTEXF_NONE);
    IDirect3DDevice9_SetSamplerState(x->dev, 0, D3DSAMP_ADDRESSU,
                                     D3DTADDRESS_CLAMP);
    IDirect3DDevice9_SetSamplerState(x->dev, 0, D3DSAMP_ADDRESSV,
                                     D3DTADDRESS_CLAMP);
    rs(x, D3DRS_ALPHABLENDENABLE, FALSE);
    rs(x, D3DRS_ALPHATESTENABLE, FALSE);
    rs(x, D3DRS_STENCILENABLE, FALSE);
    rs(x, D3DRS_CULLMODE, D3DCULL_NONE);
    rs(x, D3DRS_FILLMODE, D3DFILL_SOLID);
    rs(x, D3DRS_ZENABLE, depth);
    rs(x, D3DRS_ZWRITEENABLE, depth);
    rs(x, D3DRS_ZFUNC, D3DCMP_ALWAYS);
    rs(x, D3DRS_COLORWRITEENABLE, depth ? 0 : 0xf);
    rs(x, D3DRS_DEPTHBIAS, 0);
    rs(x, D3DRS_SLOPESCALEDEPTHBIAS, 0);
    IDirect3DDevice9_SetVertexDeclaration(x->dev, x->index_decl);
    IDirect3DDevice9_SetStreamSource(x->dev, 0, x->index_vb, 0, 4);
    IDirect3DDevice9_DrawPrimitive(x->dev, D3DPT_TRIANGLELIST, 0, 1);
    IDirect3DDevice9_SetTexture(x->dev, 0, NULL);
    x->dev_vs = x->dev_ps = NULL;
    x->dev_half_vs = NULL;
    x->dev_tex[0] = NULL;
    x->dev_sampler[0] = NULL;
}

/* the depth of src as the words a D24S8 or D16 buffer has, stencil 0 */
static void depth_read(X9Dev *x, X9Tex *src, X9Tex *dst)
{
    unsigned w = src->desc.Width, h = src->desc.Height, y, i;
    int d16 = src->fmt == D3DFMT_D16;
    X9Tex rt;
    D3DLOCKED_RECT lr;

    if (!x->intz || dst->desc.Width != w || dst->desc.Height != h ||
        !pass_size(x, w, h)) {
        return;
    }
    memset(&rt, 0, sizeof(rt));
    rt.desc.Width = w;
    rt.desc.Height = h;
    rt.surf = x->pass_rt_surf;
    if (!targets_apply(x, &rt, NULL, 1)) {
        return;
    }
    pass_draw(x, x->pack_ps[d16], src->base, w, h, 0);
    if (FAILED(IDirect3DDevice9_GetRenderTargetData(x->dev, x->pass_rt_surf,
                                                    x->pass_mem)) ||
        FAILED(IDirect3DSurface9_LockRect(x->pass_mem, &lr, NULL,
                                          D3DLOCK_READONLY))) {
        return;
    }
    for (y = 0; y < h; y++) {
        const uint8_t *s = (const uint8_t *)lr.pBits + (size_t)y * lr.Pitch;
        uint8_t *d = dst->mem + (size_t)y * w * 4;

        if (d16) {
            for (i = 0; i < w; i++) {
                d[i * 2] = s[i * 4];
                d[i * 2 + 1] = s[i * 4 + 1];
            }
        } else {
            memcpy(d, s, (size_t)w * 4);
        }
    }
    IDirect3DSurface9_UnlockRect(x->pass_mem);
}

static void depth_write(X9Dev *x, X9Tex *dst, X9Tex *src)
{
    unsigned w = dst->desc.Width, h = dst->desc.Height, y, i;
    int d16 = dst->fmt == D3DFMT_D16;
    D3DLOCKED_RECT lr;

    if (!x->intz || src->desc.Width != w || src->desc.Height != h ||
        !pass_size(x, w, h) ||
        FAILED(IDirect3DTexture9_LockRect(x->pass_src, 0, &lr, NULL,
                                          D3DLOCK_DISCARD))) {
        return;
    }
    for (y = 0; y < h; y++) {
        const uint8_t *s = src->mem + (size_t)y * w * 4;
        uint8_t *d = (uint8_t *)lr.pBits + (size_t)y * lr.Pitch;

        if (d16) {
            for (i = 0; i < w; i++) {
                d[i * 4] = s[i * 2];
                d[i * 4 + 1] = s[i * 2 + 1];
                d[i * 4 + 2] = d[i * 4 + 3] = 0;
            }
        } else {
            memcpy(d, s, (size_t)w * 4);
        }
    }
    IDirect3DTexture9_UnlockRect(x->pass_src, 0);
    if (!targets_apply(x, NULL, dst, 1)) {
        return;
    }
    pass_draw(x, x->unpack_ps[d16], (IDirect3DBaseTexture9 *)x->pass_src, w,
              h, 1);
}

void x9_copy(void *xp, void *dstp, void *srcp)
{
    X9Dev *x = xp;
    X9Tex *dst = dstp, *src = srcp;
    int dst_staging = dst->desc.Usage == D3D11_USAGE_STAGING;
    int src_staging = src->desc.Usage == D3D11_USAGE_STAGING;

    if (dst->is_depth || src->is_depth) {
        if (dst->mem && src->base && src->is_depth) {
            depth_read(x, src, dst);
        } else if (src->mem && dst->base && dst->is_depth) {
            depth_write(x, dst, src);
        }
        return; /* between two depth buffers: stays where it is */
    }
    if (!dst->surf || !src->surf) {
        return;
    }
    if (dst_staging && !src_staging) {
        IDirect3DDevice9_GetRenderTargetData(x->dev, src->surf, dst->surf);
    } else if (src_staging && !dst_staging) {
        IDirect3DDevice9_UpdateSurface(x->dev, src->surf, NULL, dst->surf,
                                       NULL);
    } else if (!src_staging) {
        IDirect3DDevice9_StretchRect(x->dev, src->surf, NULL, dst->surf, NULL,
                                     D3DTEXF_NONE);
    }
}

void x9_update(void *xp, void *tex, const void *data, unsigned pitch)
{
    X9Dev *x = xp;
    X9Tex *t = tex;
    D3DLOCKED_RECT lr;

    if (t->is_depth || !t->base) {
        return;
    }
    if (t->desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
        if (!t->scratch &&
            FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(
                x->dev, t->desc.Width, t->desc.Height, t->fmt,
                D3DPOOL_SYSTEMMEM, &t->scratch, NULL))) {
            return;
        }
        if (SUCCEEDED(IDirect3DSurface9_LockRect(t->scratch, &lr, NULL, 0))) {
            rows_copy(lr.pBits, (unsigned)lr.Pitch, data, pitch, t->fmt,
                      t->convert, t->desc.Width, t->desc.Height);
            IDirect3DSurface9_UnlockRect(t->scratch);
            IDirect3DDevice9_UpdateSurface(x->dev, t->scratch, NULL, t->surf,
                                           NULL);
        }
        return;
    }
    if (SUCCEEDED(IDirect3DTexture9_LockRect((IDirect3DTexture9 *)t->base, 0,
                                             &lr, NULL, D3DLOCK_DISCARD))) {
        rows_copy(lr.pBits, (unsigned)lr.Pitch, data, pitch, t->fmt,
                  t->convert, t->desc.Width, t->desc.Height);
        IDirect3DTexture9_UnlockRect((IDirect3DTexture9 *)t->base, 0);
    }
}

/* --- Bindings -------------------------------------------------------------- */

void x9_set(void *xp, int what, unsigned slot, unsigned n, void *const *o)
{
    X9Dev *x = xp;
    unsigned i;

    switch (what) {
    case X9_SET_VS: x->vs = o[0]; break;
    case X9_SET_PS: x->ps = o[0]; break;
    case X9_SET_VS_CB: x->vs_cb = o[0]; break;
    case X9_SET_PS_CB: x->ps_cb = o[0]; break;
    case X9_SET_SRV:
        for (i = 0; i < n && slot + i < X9_SAMPLERS; i++) {
            x->srv[slot + i] = o[i];
        }
        break;
    case X9_SET_SAMPLER:
        for (i = 0; i < n && slot + i < X9_SAMPLERS; i++) {
            x->sampler[slot + i] = o[i];
        }
        break;
    case X9_SET_RASTER: x->raster = o[0]; break;
    case X9_SET_LAYOUT: x->layout = o[0]; break;
    case X9_SET_INDEX: x->index = o[0]; break;
    default: break;
    }
}

void x9_viewport(void *xp, const D3D11_VIEWPORT *vp)
{
    X9Dev *x = xp;

    x->vp = *vp;
    x->view_dirty = 1;
}

void x9_scissor(void *xp, const D3D11_RECT *rc)
{
    X9Dev *x = xp;

    x->scissor = *rc;
    x->view_dirty = 1;
}

void x9_targets(void *xp, unsigned n, void *const *rtv, void *dsv)
{
    X9Dev *x = xp;

    x->rtv = n ? rtv[0] : NULL;
    x->dsv = dsv;
    x->targets_dirty = 1;
}

void x9_depth_state(void *xp, void *state, unsigned ref)
{
    X9Dev *x = xp;

    x->depth = state;
    x->stencil_ref = ref;
}

void x9_blend_state(void *xp, void *state, const float *factor)
{
    X9Dev *x = xp;
    static const float one[4] = { 1, 1, 1, 1 };

    x->blend = state;
    memcpy(x->factor, factor ? factor : one, sizeof(x->factor));
}

void x9_topology(void *xp, unsigned topology)
{
    ((X9Dev *)xp)->topology = topology;
}

void x9_vertex_buffer(void *xp, unsigned slot, void *buffer, unsigned stride,
                      unsigned offset)
{
    X9Dev *x = xp;

    if (slot < X9_STREAMS) {
        x->stream[slot].buf = buffer;
        x->stream[slot].stride = stride;
        x->stream[slot].offset = offset;
    }
}

void x9_fixed(void *xp, int flat, int wire, int alpha_test, int alpha_func,
              int alpha_ref)
{
    X9Dev *x = xp;

    x->flat = flat;
    x->wire = wire;
    x->alpha_test = alpha_test;
    x->alpha_func = alpha_func;
    x->alpha_ref = alpha_ref;
}

/* --- Draws ----------------------------------------------------------------- */

/* The targets, with the viewport and scissor the device resets with them.
 * A depth buffer alone gets a colour target nothing is written to. */
static int targets_apply(X9Dev *x, X9Tex *color, X9Tex *depth, int whole)
{
    IDirect3DSurface9 *rt = color ? color->surf : NULL;
    D3DVIEWPORT9 vp;
    RECT rc;
    unsigned w, h;

    if (!color && !depth) {
        return 0;
    }
    w = color ? color->desc.Width : depth->desc.Width;
    h = color ? color->desc.Height : depth->desc.Height;
    if (!rt) {
        if (!x->dummy_rt || x->dummy_w != w || x->dummy_h != h) {
            RELEASE(x->dummy_rt);
            if (FAILED(IDirect3DDevice9_CreateRenderTarget(
                    x->dev, w, h, x->nullrt ? D3DFMT_NULLRT : D3DFMT_X8R8G8B8,
                    D3DMULTISAMPLE_NONE, 0, FALSE, &x->dummy_rt, NULL))) {
                x->dummy_rt = NULL;
                return 0;
            }
            x->dummy_w = w;
            x->dummy_h = h;
        }
        rt = x->dummy_rt;
    }
    IDirect3DDevice9_SetRenderTarget(x->dev, 0, rt);
    IDirect3DDevice9_SetDepthStencilSurface(x->dev,
                                            depth ? depth->surf : NULL);
    if (whole) {
        vp.X = vp.Y = 0;
        vp.Width = w;
        vp.Height = h;
        vp.MinZ = 0;
        vp.MaxZ = 1;
        IDirect3DDevice9_SetViewport(x->dev, &vp);
        rs(x, D3DRS_SCISSORTESTENABLE, FALSE);
        x->targets_dirty = x->view_dirty = 1;
        return 1;
    }
    vp.X = (DWORD)x->vp.TopLeftX;
    vp.Y = (DWORD)x->vp.TopLeftY;
    vp.Width = (DWORD)x->vp.Width;
    vp.Height = (DWORD)x->vp.Height;
    if (vp.X + vp.Width > w) {
        vp.Width = w > vp.X ? w - vp.X : 0;
    }
    if (vp.Y + vp.Height > h) {
        vp.Height = h > vp.Y ? h - vp.Y : 0;
    }
    vp.MinZ = x->vp.MinDepth;
    vp.MaxZ = x->vp.MaxDepth;
    IDirect3DDevice9_SetViewport(x->dev, &vp);
    rc.left = x->scissor.left < 0 ? 0 : x->scissor.left;
    rc.top = x->scissor.top < 0 ? 0 : x->scissor.top;
    rc.right = x->scissor.right > (LONG)w ? (LONG)w : x->scissor.right;
    rc.bottom = x->scissor.bottom > (LONG)h ? (LONG)h : x->scissor.bottom;
    if (rc.right < rc.left) {
        rc.right = rc.left;
    }
    if (rc.bottom < rc.top) {
        rc.bottom = rc.top;
    }
    IDirect3DDevice9_SetScissorRect(x->dev, &rc);
    x->targets_dirty = x->view_dirty = 0;
    return !color || !!rt;
}

static int shader_ready(X9Dev *x, X9Shader *s)
{
    if (!s->sh && !s->failed) {
        HRESULT hr = s->stage == 0
            ? IDirect3DDevice9_CreateVertexShader(
                  x->dev, (const DWORD *)s->tokens,
                  (IDirect3DVertexShader9 **)&s->sh)
            : IDirect3DDevice9_CreatePixelShader(
                  x->dev, (const DWORD *)s->tokens,
                  (IDirect3DPixelShader9 **)&s->sh);

        s->failed = FAILED(hr);
    }
    return !!s->sh;
}

static void constants_apply(X9Dev *x, X9Shader *s, X9Buf *cb)
{
    unsigned maps = (s->blob->cb_bytes + 15) / 16, i, k, top = 0;

    if (!cb || !s->blob->cb_regs) {
        return;
    }
    for (i = 0; i < maps && (i + 1) * 16 <= cb->size + 16; i++) {
        unsigned reg = s->cb_map[i];
        const uint8_t *src = cb->mem + i * 16;

        if (reg >= 256) {
            continue;
        }
        for (k = 0; k < 4; k++) {
            unsigned word = i * 4 + k;
            uint8_t kind = word < s->blob->cb_bytes / 4 ? s->cb_int[word] : 0;
            float f;

            if (kind == 1) {
                int32_t v;

                memcpy(&v, src + k * 4, 4);
                f = (float)v;
            } else if (kind == 2) {
                uint32_t v;

                memcpy(&v, src + k * 4, 4);
                f = (float)v;
            } else {
                memcpy(&f, src + k * 4, 4);
            }
            x->consts[reg * 4 + k] = f;
        }
        if (reg + 1 > top) {
            top = reg + 1;
        }
    }
    if (!top) {
        return;
    }
    if (s->stage == 0) {
        IDirect3DDevice9_SetVertexShaderConstantF(x->dev, 0, x->consts, top);
    } else {
        IDirect3DDevice9_SetPixelShaderConstantF(x->dev, 0, x->consts, top);
    }
}

static void sampler_apply(X9Dev *x, unsigned i, const D3D11_SAMPLER_DESC *d)
{
    unsigned f = (unsigned)d->Filter;
    int aniso = (f & 0x40) != 0;
    DWORD border = D3DCOLOR_COLORVALUE(d->BorderColor[0], d->BorderColor[1],
                                       d->BorderColor[2], d->BorderColor[3]);

#define SS(s, v) IDirect3DDevice9_SetSamplerState(x->dev, i, s, v)
    SS(D3DSAMP_ADDRESSU, d->AddressU);
    SS(D3DSAMP_ADDRESSV, d->AddressV);
    SS(D3DSAMP_ADDRESSW, d->AddressW);
    SS(D3DSAMP_BORDERCOLOR, border);
    SS(D3DSAMP_MAGFILTER, (f & 0x4) ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    SS(D3DSAMP_MINFILTER, aniso ? D3DTEXF_ANISOTROPIC
                        : (f & 0x10) ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    SS(D3DSAMP_MIPFILTER, d->MaxLOD <= 0.0f ? D3DTEXF_NONE
                        : (f & 0x1) ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    SS(D3DSAMP_MIPMAPLODBIAS, fbits(d->MipLODBias));
    SS(D3DSAMP_MAXMIPLEVEL, d->MinLOD > 0.0f ? (DWORD)d->MinLOD : 0);
    SS(D3DSAMP_MAXANISOTROPY, d->MaxAnisotropy ? d->MaxAnisotropy : 1);
#undef SS
}

static IDirect3DVertexDeclaration9 *decl_for(X9Dev *x, X9Layout *l,
                                             int with_index,
                                             uint8_t *streams)
{
    D3DVERTEXELEMENT9 el[X9_STREAMS + 2];
    static const D3DVERTEXELEMENT9 end = D3DDECL_END();
    unsigned n = 0, i, stream = 0;

    if (with_index) {
        stream = 1;
    }
    for (i = 0; i < l->n; i++) {
        streams[i] = (uint8_t)(stream + i);
    }
    if (l->decl[with_index]) {
        return l->decl[with_index];
    }
    if (l->n + stream > X9_STREAMS || l->n + stream > x->caps.MaxStreams) {
        return NULL;
    }
    if (with_index) {
        memset(&el[n], 0, sizeof(el[n]));
        el[n].Type = D3DDECLTYPE_FLOAT1;
        el[n].Usage = D3DDECLUSAGE_TEXCOORD;
        el[n].UsageIndex = X9_INDEX_LOCATION;
        n++;
    }
    for (i = 0; i < l->n; i++) {
        memset(&el[n], 0, sizeof(el[n]));
        el[n].Stream = (WORD)(stream + i);
        el[n].Type = l->el[i].type;
        el[n].Usage = D3DDECLUSAGE_TEXCOORD;
        el[n].UsageIndex = l->el[i].slot;
        n++;
    }
    el[n] = end;
    IDirect3DDevice9_CreateVertexDeclaration(x->dev, el,
                                             &l->decl[with_index]);
    return l->decl[with_index];
}

/* Everything bound, onto the device. instances: 0, or how many. */
static int apply(X9Dev *x, unsigned instances, unsigned start_instance)
{
    unsigned i;
    int with_index;
    uint8_t streams[X9_STREAMS];

    if (!x->vs || !x->ps || !shader_ready(x, x->vs) ||
        !shader_ready(x, x->ps)) {
        return 0;
    }
    if (x->targets_dirty || x->view_dirty) {
        if (!targets_apply(x, x->rtv ? x->rtv->tex : NULL,
                           x->dsv ? x->dsv->tex : NULL, 0)) {
            return 0;
        }
    }
    if (x->dev_vs != x->vs) {
        IDirect3DDevice9_SetVertexShader(x->dev,
                                         (IDirect3DVertexShader9 *)x->vs->sh);
        x->dev_vs = x->vs;
        x->dev_vs_cb = NULL;
    }
    if (x->dev_ps != x->ps) {
        IDirect3DDevice9_SetPixelShader(x->dev,
                                        (IDirect3DPixelShader9 *)x->ps->sh);
        x->dev_ps = x->ps;
        x->dev_ps_cb = NULL;
    }
    if (x->vs_cb && (x->dev_vs_cb != x->vs_cb ||
                     x->dev_vs_cb_version != x->vs_cb->version)) {
        constants_apply(x, x->vs, x->vs_cb);
        x->dev_vs_cb = x->vs_cb;
        x->dev_vs_cb_version = x->vs_cb->version;
        x->dev_half_vs = NULL;
    }
    if (x->ps_cb && (x->dev_ps_cb != x->ps_cb ||
                     x->dev_ps_cb_version != x->ps_cb->version)) {
        constants_apply(x, x->ps, x->ps_cb);
        x->dev_ps_cb = x->ps_cb;
        x->dev_ps_cb_version = x->ps_cb->version;
    }
    if (x->vs->blob->halfpixel_reg >= 0) {
        float half[4] = { 0, 0, 0, 0 };

        half[0] = x->vp.Width > 0 ? -1.0f / x->vp.Width : 0.0f;
        half[1] = x->vp.Height > 0 ? 1.0f / x->vp.Height : 0.0f;
        if (x->dev_half_vs != x->vs || half[0] != x->dev_half[0] ||
            half[1] != x->dev_half[1]) {
            IDirect3DDevice9_SetVertexShaderConstantF(
                x->dev, (UINT)x->vs->blob->halfpixel_reg, half, 1);
            x->dev_half_vs = x->vs;
            x->dev_half[0] = half[0];
            x->dev_half[1] = half[1];
        }
    }
    for (i = 0; i < X9_SAMPLERS; i++) {
        void *base = x->srv[i] && x->srv[i]->tex ? x->srv[i]->tex->base
                                                 : NULL;

        if (x->dev_tex[i] != base) {
            IDirect3DDevice9_SetTexture(x->dev, i, base);
            x->dev_tex[i] = base;
        }
        if (x->sampler[i] && x->dev_sampler[i] != x->sampler[i]) {
            sampler_apply(x, i, &x->sampler[i]->d.sampler);
            x->dev_sampler[i] = x->sampler[i];
        }
    }
    if (x->blend) {
        const D3D11_RENDER_TARGET_BLEND_DESC *b =
            &x->blend->d.blend.RenderTarget[0];

        rs(x, D3DRS_ALPHABLENDENABLE, b->BlendEnable);
        if (b->BlendEnable) {
            rs(x, D3DRS_SRCBLEND, b->SrcBlend);
            rs(x, D3DRS_DESTBLEND, b->DestBlend);
            rs(x, D3DRS_BLENDOP, b->BlendOp);
            rs(x, D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
            rs(x, D3DRS_SRCBLENDALPHA, b->SrcBlendAlpha);
            rs(x, D3DRS_DESTBLENDALPHA, b->DestBlendAlpha);
            rs(x, D3DRS_BLENDOPALPHA, b->BlendOpAlpha);
            rs(x, D3DRS_BLENDFACTOR,
               D3DCOLOR_COLORVALUE(x->factor[0], x->factor[1], x->factor[2],
                                   x->factor[3]));
        }
        rs(x, D3DRS_COLORWRITEENABLE,
           x->rtv ? b->RenderTargetWriteMask : 0);
    }
    if (x->depth) {
        const D3D11_DEPTH_STENCIL_DESC *d = &x->depth->d.depth;
        int has = x->dsv != NULL;

        rs(x, D3DRS_ZENABLE, has && d->DepthEnable);
        rs(x, D3DRS_ZWRITEENABLE,
           d->DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL);
        rs(x, D3DRS_ZFUNC, d->DepthFunc);
        rs(x, D3DRS_STENCILENABLE, has && d->StencilEnable);
        if (has && d->StencilEnable) {
            rs(x, D3DRS_STENCILMASK, d->StencilReadMask);
            rs(x, D3DRS_STENCILWRITEMASK, d->StencilWriteMask);
            rs(x, D3DRS_STENCILFUNC, d->FrontFace.StencilFunc);
            rs(x, D3DRS_STENCILFAIL, d->FrontFace.StencilFailOp);
            rs(x, D3DRS_STENCILZFAIL, d->FrontFace.StencilDepthFailOp);
            rs(x, D3DRS_STENCILPASS, d->FrontFace.StencilPassOp);
            rs(x, D3DRS_STENCILREF, x->stencil_ref);
        }
    }
    if (x->raster) {
        const D3D11_RASTERIZER_DESC *r = &x->raster->d.raster;
        DWORD cull = D3DCULL_NONE;
        /* the bias in units of the depth buffer's steps */
        float unit = x->dsv && x->dsv->tex->fmt == D3DFMT_D16
                         ? 1.0f / 65536.0f : 1.0f / 16777216.0f;

        if (r->CullMode == D3D11_CULL_BACK) {
            cull = r->FrontCounterClockwise ? D3DCULL_CW : D3DCULL_CCW;
        } else if (r->CullMode == D3D11_CULL_FRONT) {
            cull = r->FrontCounterClockwise ? D3DCULL_CCW : D3DCULL_CW;
        }
        rs(x, D3DRS_CULLMODE, cull);
        rs(x, D3DRS_SCISSORTESTENABLE, r->ScissorEnable);
        rs(x, D3DRS_DEPTHBIAS, fbits((float)r->DepthBias * unit));
        rs(x, D3DRS_SLOPESCALEDEPTHBIAS, fbits(r->SlopeScaledDepthBias));
    }
    rs(x, D3DRS_FILLMODE, x->wire == 2 ? D3DFILL_POINT
                        : x->wire ? D3DFILL_WIREFRAME : D3DFILL_SOLID);
    rs(x, D3DRS_SHADEMODE, x->flat ? D3DSHADE_FLAT : D3DSHADE_GOURAUD);
    rs(x, D3DRS_ALPHATESTENABLE, x->alpha_test);
    if (x->alpha_test) {
        rs(x, D3DRS_ALPHAFUNC, (DWORD)x->alpha_func);
        rs(x, D3DRS_ALPHAREF, (DWORD)x->alpha_ref);
    }

    /* the vertex number is a stream of the back's own */
    with_index = instances ||
                 (x->vs->blob->input_mask & (1u << X9_INDEX_LOCATION));
    if (!x->layout) {
        if (!with_index) {
            return 0;
        }
        IDirect3DDevice9_SetVertexDeclaration(x->dev, x->index_decl);
        IDirect3DDevice9_SetStreamSource(x->dev, 0, x->index_vb, 0, 4);
    } else {
        IDirect3DVertexDeclaration9 *decl =
            decl_for(x, x->layout, with_index, streams);

        if (!decl) {
            return 0;
        }
        IDirect3DDevice9_SetVertexDeclaration(x->dev, decl);
        if (with_index) {
            IDirect3DDevice9_SetStreamSource(x->dev, 0, x->index_vb, 0, 4);
            if (instances) {
                IDirect3DDevice9_SetStreamSourceFreq(
                    x->dev, 0, D3DSTREAMSOURCE_INDEXEDDATA | instances);
            }
        }
        for (i = 0; i < x->layout->n; i++) {
            unsigned slot = x->layout->el[i].slot;
            X9Buf *b = x->stream[slot].buf;

            if (!b || !b->vb) {
                return 0;
            }
            IDirect3DDevice9_SetStreamSource(
                x->dev, streams[i], b->vb,
                x->stream[slot].offset +
                    start_instance * x->stream[slot].stride,
                x->stream[slot].stride);
            if (instances) {
                IDirect3DDevice9_SetStreamSourceFreq(
                    x->dev, streams[i], D3DSTREAMSOURCE_INSTANCEDATA | 1u);
            }
        }
    }
    return 1;
}

static D3DPRIMITIVETYPE primitive(unsigned topology, unsigned count,
                                  unsigned *prims)
{
    switch (topology) {
    case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST:
        *prims = count;
        return D3DPT_POINTLIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST:
        *prims = count / 2;
        return D3DPT_LINELIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP:
        *prims = count ? count - 1 : 0;
        return D3DPT_LINESTRIP;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:
        *prims = count > 2 ? count - 2 : 0;
        return D3DPT_TRIANGLESTRIP;
    default:
        *prims = count / 3;
        return D3DPT_TRIANGLELIST;
    }
}

void x9_draw(void *xp, unsigned count, unsigned start, int indexed, int base)
{
    X9Dev *x = xp;
    unsigned prims;
    D3DPRIMITIVETYPE pt = primitive(x->topology, count, &prims);

    if (!prims || !apply(x, 0, 0)) {
        return;
    }
    if (indexed) {
        if (!x->index || !x->index->ib) {
            return;
        }
        IDirect3DDevice9_SetIndices(x->dev, x->index->ib);
        IDirect3DDevice9_DrawIndexedPrimitive(x->dev, pt, base, 0, 0x100000,
                                              start, prims);
    } else {
        IDirect3DDevice9_DrawPrimitive(x->dev, pt, start, prims);
    }
}

/* count vertices (0 .. count - 1, a strip) for each of instances */
void x9_draw_instanced(void *xp, unsigned count, unsigned instances,
                       unsigned start_instance)
{
    X9Dev *x = xp;
    unsigned i;

    if (count != 4 || !instances || !x->layout ||
        !apply(x, instances, start_instance)) {
        return;
    }
    IDirect3DDevice9_SetIndices(x->dev, x->quad_ib);
    IDirect3DDevice9_DrawIndexedPrimitive(x->dev, D3DPT_TRIANGLESTRIP, 0, 0,
                                          4, 0, 2);
    for (i = 0; i <= x->layout->n && i < X9_STREAMS; i++) {
        IDirect3DDevice9_SetStreamSourceFreq(x->dev, i, 1);
    }
}

void x9_clear_color(void *xp, void *rtv, const float *rgba)
{
    X9Dev *x = xp;
    X9View *v = rtv;

    if (!v || !targets_apply(x, v->tex, NULL, 1)) {
        return;
    }
    rs(x, D3DRS_COLORWRITEENABLE, 0xf);
    IDirect3DDevice9_Clear(
        x->dev, 0, NULL, D3DCLEAR_TARGET,
        D3DCOLOR_COLORVALUE(rgba[0], rgba[1], rgba[2], rgba[3]), 1.0f, 0);
}

void x9_clear_depth(void *xp, void *dsv, unsigned flags, float depth,
                    unsigned stencil)
{
    X9Dev *x = xp;
    X9View *v = dsv;
    DWORD what = ((flags & D3D11_CLEAR_DEPTH) ? D3DCLEAR_ZBUFFER : 0) |
                 ((flags & D3D11_CLEAR_STENCIL) && v &&
                  v->tex->fmt != D3DFMT_D16 ? D3DCLEAR_STENCIL : 0);

    if (!v || !what || !targets_apply(x, NULL, v->tex, 1)) {
        return;
    }
    rs(x, D3DRS_STENCILWRITEMASK, 0xff);
    rs(x, D3DRS_ZWRITEENABLE, TRUE);
    IDirect3DDevice9_Clear(x->dev, 0, NULL, what, 0, depth, stencil);
}

/* The device, for the renderer's glue to start it over on a new one
 * (ui/libretro.c): 0 it is there; 1 lost, and none can be made yet; 2 lost,
 * hung or removed, and one can. Direct3D9Ex loses a device only to a hung
 * or removed GPU; the older interface to anything that takes the display
 * (a lock screen, another application's full screen), and with it all that
 * was on the GPU. */
int x9_lost(void *xp)
{
    /* XEMU_D3D9_LOSE_AT=N, for the tests: the Nth call and the two after
     * it answer as a lost device does, then as one that can be made again,
     * until it is: the front does not look after every call. Once in a
     * run. */
    static int lose_at = -1, calls;
    X9Dev *x = xp;
    HRESULT hr;

    if (lose_at < 0) {
        const char *e = getenv("XEMU_D3D9_LOSE_AT");

        lose_at = e ? atoi(e) : 0;
    }
    if (lose_at > 0 && ++calls >= lose_at) {
        if (calls < lose_at + 3) {
            return 1;
        }
        lose_at = 0;
        x->gone = 1;
    }
    if (x->gone) {
        return 2;
    }
    if (x->ex) {
        hr = IDirect3DDevice9Ex_CheckDeviceState((IDirect3DDevice9Ex *)x->dev,
                                                 x->window);
        return hr == D3DERR_DEVICELOST || hr == D3DERR_DEVICEHUNG ||
               hr == D3DERR_DEVICEREMOVED ? 2 : 0;
    }
    hr = IDirect3DDevice9_TestCooperativeLevel(x->dev);
    return hr == D3DERR_DEVICELOST ? 1 :
           hr == D3DERR_DEVICENOTRESET ||
           hr == D3DERR_DRIVERINTERNALERROR ? 2 : 0;
}

void x9_flush(void *xp)
{
    X9Dev *x = xp;

    if (x->scene) {
        IDirect3DDevice9_EndScene(x->dev);
    }
    if (x->event) {
        IDirect3DQuery9_Issue(x->event, D3DISSUE_END);
        IDirect3DQuery9_GetData(x->event, NULL, 0, D3DGETDATA_FLUSH);
    }
    x->scene = SUCCEEDED(IDirect3DDevice9_BeginScene(x->dev));
}

void x9_clear_state(void *xp)
{
    X9Dev *x = xp;
    unsigned i;

    x->vs = x->ps = NULL;
    x->vs_cb = x->ps_cb = x->index = NULL;
    x->raster = x->depth = x->blend = NULL;
    x->layout = NULL;
    x->rtv = x->dsv = NULL;
    for (i = 0; i < X9_SAMPLERS; i++) {
        x->srv[i] = NULL;
        x->sampler[i] = NULL;
        IDirect3DDevice9_SetTexture(x->dev, i, NULL);
        x->dev_tex[i] = NULL;
    }
    for (i = 0; i < X9_STREAMS; i++) {
        x->stream[i].buf = NULL;
        IDirect3DDevice9_SetStreamSource(x->dev, i, NULL, 0, 0);
    }
    IDirect3DDevice9_SetVertexShader(x->dev, NULL);
    IDirect3DDevice9_SetPixelShader(x->dev, NULL);
    x->dev_vs = x->dev_ps = NULL;
}
