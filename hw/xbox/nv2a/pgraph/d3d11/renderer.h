/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_D3D11_RENDERER_H
#define HW_XBOX_NV2A_PGRAPH_D3D11_RENDERER_H

#define COBJMACROS
#include "qemu/osdep.h"
#ifdef PGRAPH_METAL
#include "../metal/d3d.h"
#else
#include <d3d11.h>
#include <dxgi.h>
#endif

#include "qemu/queue.h"
#include "qemu/lru.h"
#include "hw/xbox/nv2a/nv2a_int.h"
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "hw/xbox/nv2a/pgraph/surface.h"
#include "hw/xbox/nv2a/pgraph/texture.h"
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"
#include "hw/xbox/nv2a/pgraph/glsl/uniform-cache.h"
#include "hw/xbox/nv2a/pgraph/blend.h"
#include "hw/xbox/nv2a/pgraph/vram-ranges.h"
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "hw/xbox/nv2a/pgraph/spv/reads.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h"
#include "libretro_shared.h"
#ifdef PGRAPH_D3D12
/* the device calls below are the Direct3D 12 back's from here on */
#include "../d3d12/names.h"
#include "../d3d12/back.h"
#define D3D_NAME "d3d12"
#elif defined(PGRAPH_D3D9)
/* ...or the Direct3D 9 back's */
#include "../d3d9/names.h"
#include "../d3d9/back.h"
#define D3D_NAME "d3d9"
#elif defined(PGRAPH_METAL)
/* ...or Metal's */
#include "../metal/back.h"
#define D3D_NAME "metal"
#else
#define D3D_NAME "d3d11"
#endif
#include "cost.h"

/* n guest pixels in host pixels: a coordinate, and a size */
static inline unsigned d3d_scale(unsigned scale8, unsigned n)
{
    return (n * scale8) >> 8;
}

static inline unsigned d3d_scale_size(unsigned scale8, unsigned n)
{
    unsigned v = (n * scale8 + 128) >> 8;

    return v || !n ? v : 1;
}

#define SURF_W(s) d3d_scale_size((s)->scale8, (s)->width)
#define SURF_H(s) d3d_scale_size((s)->scale8, (s)->height)

typedef struct D3D11Surface {
    QTAILQ_ENTRY(D3D11Surface) entry;
    MemAccessCallback *access_cb;
    hwaddr vram_addr;
    size_t size;
    SurfaceShape shape;
    uintptr_t dma_addr, dma_len;
    bool color, swizzle;
    unsigned width, height, pitch; /* guest pixels and bytes */
    unsigned bpp;                  /* guest bytes per pixel */
    unsigned scale8;               /* host pixels per guest pixel, in 256ths */
    unsigned guest_format;         /* NV097 surface colour or zeta format */
    DXGI_FORMAT format;
    ID3D11Texture2D *tex;
    ID3D11Texture2D *readback; /* staging, made at the first download */
    /* above 1x: the surface at the guest's size, for a download */
    ID3D11Texture2D *small_tex;
    ID3D11RenderTargetView *small_rtv;
    ID3D11ShaderResourceView *z_srv, *stencil_srv;
    ID3D11RenderTargetView *rtv;
    ID3D11DepthStencilView *dsv;
    ID3D11ShaderResourceView *srv;
    bool draw_dirty, download_pending, upload_pending, watch_read_off;
    int draw_time, frame_time;
    unsigned frames_drawn; /* without a pause of some frames between */
    /* a copy to sample while the surface is the target, or without alpha */
    ID3D11Texture2D *copy_tex;
    ID3D11RenderTargetView *copy_rtv;
    ID3D11ShaderResourceView *copy_srv;
    int copy_time;
    bool copy_opaque;
#ifdef PGRAPH_KEEPS_DRAWS
    /* the surface itself with an alpha of one, for which Direct3D 11 has
     * no view and draws the copy */
    ID3D11ShaderResourceView *opaque_srv;
#endif
    /* colour: the motion vectors drawn beside it, and the zeta surface
     * last drawn with it (motion.c) */
    ID3D11Texture2D *mv_tex;
    ID3D11RenderTargetView *mv_rtv;
    struct D3D11Surface *zeta_with;
    float mv_jitter[2]; /* the frame's it was drawn in, in pixels */
} D3D11Surface;

typedef struct D3D11TextureKey {
    TextureShape state;
    hwaddr vram_addr, palette_addr;
    size_t length, palette_length;
    uint64_t data_hash;
    unsigned scale;
} D3D11TextureKey;

typedef struct D3D11Texture {
    LruNode node;
    D3D11TextureKey key;
    ID3D11Resource *tex;
    ID3D11ShaderResourceView *srv;
    bool possibly_dirty;
    int draw_time;
} D3D11Texture;

#define D3D11_TEXTURE_MEMO 1024 /* a power of two */

typedef struct D3D11Module {
    GlslcLayout uniforms, push;
    uint8_t *ubo, *push_data;     /* the blocks as the shader reads them */
    size_t ubo_size, push_size;
    SpvReads reads;               /* what the stage reads of ubo */
    VshLitReads lit;              /* ... with the lights that are on */
    ID3D11Buffer *cb, *push_cb;
    bool ubo_dirty, push_dirty;
    /* what of the draw thread's sources the block holds (apply_uniforms) */
    unsigned uni_epoch, uni_gen[UNISEC__COUNT];
    VshRows uni_rows;             /* the constants the stage reads */
    UniformInputs inputs;         /* of the values not in sections */
    unsigned inputs_epoch;
    uint8_t *dxbc;                /* vertex stage: for input layouts */
    size_t dxbc_size;
    /* the layouts, the bytecode and the shader itself are a shared
     * stage's (shaders.c), not this module's to free */
    bool shared;
    uint32_t input_mask, input_int_mask, tex_mask;
} D3D11Module;

/* Per frame: the states the game's seed names are built on the worker, a
 * few at a time, so that a draw finds them built (shaders.c) */
void pgraph_d3d11_seed_service(PGRAPHState *pg);
/* The states this session drew with, added to the game's seed file */
void pgraph_d3d11_seed_write(PGRAPHState *pg);

#define D3D11_LAYOUT_SLOTS 8
#define D3D11_PREV_MEMBERS 64

typedef struct D3D11ShaderBinding {
    LruNode node;
    ShaderState state;
    bool initialized, failed;
    bool motion;          /* built to write motion vectors (motion.c) */
    /* in the vertex stage's block: where its own constants end, the
     * jitter, and each constant's place among those of the frame before
     * (the compiler lays out only what a stage reads) */
    int prev_loc, jitter_loc;
    PgraphMotionLast motion_last;
    bool drawn; /* a draw asked for it: it goes into the game's seed */
    /* a vertex stage that runs the program it is handed (shaders.c): the
     * program's and its controls' places in the stage's block, 0: none */
    int code_loc, flags_loc;
#ifdef PGRAPH_D3D9
    int tex_size_loc; /* sm3TexSize */
#endif
    struct {
        uint32_t from, to, bytes;
    } prev_map[D3D11_PREV_MEMBERS];
    unsigned prev_members;
    ID3D11VertexShader *vs;
    ID3D11GeometryShader *gs;
    ID3D11PixelShader *ps;
    D3D11Module vsh, gsh, psh;
    VshUniformLocs vsh_locs;
    PshUniformLocs psh_locs;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    /* input layouts by the attributes' formats */
    struct {
        uint64_t key;
        ID3D11InputLayout *layout;
    } layouts[D3D11_LAYOUT_SLOTS];
    unsigned layout_next;
} D3D11ShaderBinding;

typedef struct D3D11StateObject {
    LruNode node;
    uint32_t key[8];
    IUnknown *object;
} D3D11StateObject;

/* All that a draw works out from a texture's registers (texture.c) */
#define D3D11_TEXTURES_FOUND 256 /* a power of two */
typedef struct D3D11TextureFound {
    uint32_t words[PGRAPH_TEXTURE_WORDS + 1];
    bool used;
    TextureShape state;
    hwaddr addr, palette_addr;
    size_t length, palette_length;
    /* the last there was: looked at before it is taken, for the caches they
     * are in let go of them */
    D3D11StateObject *sampler;
    uint64_t sampler_hash;
    D3D11Texture *texture;
} D3D11TextureFound;

#define D3D11_MAX_QUERIES 256

#define D3D11_MAX_REPORTS 64

typedef struct D3D11Report {
    bool clear;
    uint32_t parameter;
    unsigned upto; /* queries issued when the method came */
} D3D11Report;

typedef struct PGRAPHD3D11State {
    ID3D11Device *device;
    ID3D11DeviceContext *ctx;

    QTAILQ_HEAD(, D3D11Surface) surfaces;
    D3D11Surface *color_binding, *zeta_binding;
    bool targets_dirty;
    retro_atomic_int_t surfaces_any_dirty;
    retro_eventcount_t downloads_complete;
    retro_atomic_int_t download_dirty_surfaces_pending;
    retro_eventcount_t dirty_surfaces_download_complete;
    /* at shutdown: the session's shader states into the game's seed */
    retro_atomic_int_t seed_writeback_pending;
    retro_eventcount_t seed_writeback_complete;
    uint8_t *scratch;
    size_t scratch_size;

    Lru texture_cache;
    D3D11Texture *texture_entries;
    D3D11Texture *texture_bindings[NV2A_MAX_TEXTURES];
    /* the last at an address, to find it without its data's hash */
    D3D11Texture *texture_memo[D3D11_TEXTURE_MEMO][2];
    /* what there was last for some words of the console's state: a scene's
     * few tens of textures go back and forth */
    D3D11TextureFound *texture_found;
    ID3D11ShaderResourceView *texture_srvs[NV2A_MAX_TEXTURES];
    ID3D11SamplerState *texture_samplers[NV2A_MAX_TEXTURES];
    float texture_scale[NV2A_MAX_TEXTURES];
#ifdef PGRAPH_D3D9
    /* a stage's texture in texels: shader model 3 cannot ask */
    float texture_size[NV2A_MAX_TEXTURES][4];
    /* flat shading from a triangle's last vertex: the device takes its
     * first, so the draw's triangles are turned (draw.c) */
    bool flat_last;
#endif
    Lru sampler_cache;
    D3D11StateObject *sampler_entries;

    Lru shader_cache;
    D3D11ShaderBinding *shader_entries;
    D3D11ShaderBinding *shader_binding;
    /* the vertex stage's values as the registers have them, read again only
     * where they were written since; uni_epoch: another after a flush */
    VshUniformSource vsh_uni_src;
    unsigned uni_epoch;
    bool sibling_retry; /* drawn with a sibling: look again next draw */
    unsigned shader_gen; /* pgraph_glsl_dynamic_gen shader_binding is of */
#ifdef PGRAPH_KEEPS_DRAWS
    /* draws whose shaders are being built (shaders.c) */
    struct D3D11Late *late;
    bool late_bound;    /* shader_binding is not built, the device has not
                         * its stages */
#endif
    /* the frontend's temporal upscaler takes the frames (motion.c) */
    bool motion, motion_reset;
    bool motion_flipped; /* a flip ended the frame being shown */
    /* host pixels per guest pixel, in 256ths: the Internal Resolution
     * option's whole multiple, or what brings the picture to the size the
     * upscaler asks for (up_scale8, 0 without one) */
    unsigned scale8, up_scale8;
    bool zeta_words;               /* zeta_ps gives the guest's words */
    uint32_t clear_parameter;      /* of the clear being done */
    unsigned replaced_readbacks;   /* surfaces sent to RAM at a new one */
    int lod_bias8; /* the upscaler's texture LOD bias, in 256ths */
    struct PgraphMotion *mo;

    Lru blend_cache, depth_cache, raster_cache;
    D3D11StateObject *blend_entries, *depth_entries, *raster_entries;
    /* what the context has, NULL: unknown */
    IUnknown *bound_blend, *bound_depth, *bound_raster;
    ID3D11InputLayout *bound_layout;
    uint32_t bound_blendcolor;
    unsigned bound_stencil_ref;
    D3D11_VIEWPORT bound_vp;
    D3D11_RECT bound_rc;
    bool bound_view;       /* the context has those two */
    bool bound_indices;
    struct {
        unsigned stride, offset;
        bool has;
    } bound_arrays[NV2A_VERTEXSHADER_ATTRIBUTES];
    /* the draw's first vertex in the buffer, where the arrays are bound from
     * the buffer's start */
    unsigned vertex_first;
    bool cull_all;

    /* a draw's vertices and indices, written front to back and restarted */
    ID3D11Buffer *vertex_buffer, *index_buffer;
    unsigned vertex_at, index_at;
    uint32_t *index_scratch;
    size_t index_scratch_size;
#ifdef PGRAPH_D3D12
    /* The vertices in the buffer that were taken ahead of a flip (pfifo.c
     * pfifo_go_ahead), for draws the GPU has not been given (draw.c) */
    struct D3D12AheadCopy *ahead;
    unsigned n_ahead;
    unsigned vertex_page; /* counts the times vertex_at was restarted */
#endif

    /* own passes: a triangle over the target, sampling one texture */
    ID3D11VertexShader *blit_vs;
    ID3D11PixelShader *blit_ps, *blit_opaque_ps, *clear_ps, *overlay_ps,
        *depth_ps, *zeta_ps;
    D3D11Module clear_mod, overlay_mod;
    ID3D11SamplerState *overlay_sampler;
    ID3D11DepthStencilState *clear_depth[4];
    ID3D11SamplerState *blit_sampler;
    ID3D11RasterizerState *blit_raster;
    ID3D11DepthStencilState *blit_depth, *depth_write;
    ID3D11BlendState *blit_blend;

    /* zpass pixel counts (draw.c) */
    ID3D11Query *queries[D3D11_MAX_QUERIES];
    unsigned queries_issued, queries_read;
    bool query_open;
    uint64_t zpass_sum;
    D3D11Report reports[D3D11_MAX_REPORTS];
    unsigned reports_queued, reports_served;

    /* the frames handed to the front */
    struct {
        ID3D11Texture2D *tex;
        ID3D11RenderTargetView *rtv;
        ID3D11Texture2D *staging;
        ID3D11Texture2D *motion, *depth;
        DXGI_FORMAT depth_format;
        unsigned width, height;
    } present[XEMU_D3D11_FRAME_SLOTS];
    unsigned present_next, present_count;
    unsigned present_free; /* PGRAPH_KEEPS_DRAWS: the slots that are the renderer's */
    /* the video overlay (PVIDEO): its picture, and the frame under it
     * where that came from memory */
    ID3D11Texture2D *pv_tex, *pv_base;
    ID3D11ShaderResourceView *pv_srv, *pv_base_srv;
    unsigned pv_dims, pv_base_dims; /* width << 16 | height */
    bool disp_pvideo;
    D3D11Surface *disp_last_surface;
    int disp_cpu_frames;
    int disp_last_draw_time;
} PGRAPHD3D11State;

/* renderer.c */
bool pgraph_d3d11_check(HRESULT hr, const char *what);
void *pgraph_d3d11_scratch(PGRAPHD3D11State *r, size_t size);

/* surface.c */
void pgraph_d3d11_init_surfaces(PGRAPHState *pg);
void pgraph_d3d11_finalize_surfaces(NV2AState *d);
void pgraph_d3d11_surface_update(NV2AState *d, bool upload, bool color_write,
                                 bool zeta_write);
void pgraph_d3d11_set_surface_dirty(PGRAPHState *pg, bool color, bool zeta);
D3D11Surface *pgraph_d3d11_surface_get(NV2AState *d, hwaddr addr);
D3D11Surface *pgraph_d3d11_surface_get_within(NV2AState *d, hwaddr addr);
void pgraph_d3d11_surface_download_if_dirty(NV2AState *d, D3D11Surface *s);
void pgraph_d3d11_download_surfaces_in_range_if_dirty(NV2AState *d,
                                                      hwaddr start,
                                                      hwaddr size);
void pgraph_d3d11_download_dirty_surfaces(NV2AState *d);
void pgraph_d3d11_cpu_access_service(NV2AState *d);
void pgraph_d3d11_surface_flush(NV2AState *d);
void pgraph_d3d11_bind_targets(PGRAPHD3D11State *r);
void pgraph_d3d11_set_surface_scale_factor(NV2AState *d, unsigned int scale);
unsigned int pgraph_d3d11_get_surface_scale_factor(NV2AState *d);

/* texture.c */
void pgraph_d3d11_init_textures(NV2AState *d);
void pgraph_d3d11_finalize_textures(PGRAPHState *pg);
void pgraph_d3d11_bind_textures(NV2AState *d);
void pgraph_d3d11_uniforms_flush(PGRAPHD3D11State *r);
void pgraph_d3d11_mark_textures_possibly_dirty(NV2AState *d, hwaddr addr,
                                               hwaddr size);
void pgraph_d3d11_state_cache_init(Lru *lru, D3D11StateObject **entries,
                                   unsigned count);
D3D11StateObject *pgraph_d3d11_state_lookup(Lru *lru, const uint32_t key[8]);

/* shaders.c */
void pgraph_d3d11_init_shaders(PGRAPHState *pg);
void pgraph_d3d11_finalize_shaders(PGRAPHState *pg);
void pgraph_d3d11_bind_shaders(PGRAPHState *pg);
#ifdef PGRAPH_KEEPS_DRAWS
bool pgraph_d3d11_may_leave_out(PGRAPHD3D11State *r);
#endif
bool pgraph_d3d11_bind_sibling(PGRAPHState *pg);
bool pgraph_d3d11_compile(PGRAPHD3D11State *r, GlslcStage stage,
                          const char *glsl, D3D11Module *mod,
                          IUnknown **shader);
void pgraph_d3d11_module_free(D3D11Module *mod);

/* motion.c */
extern retro_atomic_int_t pgraph_d3d11_motion_wanted;
void pgraph_d3d11_motion_init(PGRAPHD3D11State *r);
void pgraph_d3d11_motion_finalize(PGRAPHD3D11State *r);
const uint8_t *pgraph_d3d11_motion_prev(PGRAPHD3D11State *r,
                                        const void *binding,
                                        uint32_t geometry,
                                        const uint8_t *ubo, size_t size,
                                        PgraphMotionLast *last, bool changed,
                                        bool *same);
void pgraph_d3d11_motion_frame(PGRAPHD3D11State *r);
void pgraph_d3d11_motion_jitter(PGRAPHD3D11State *r, float *x, float *y);
MString *pgraph_d3d11_motion_source(MString *src, GlslcStage stage);

/* draw.c */
void pgraph_d3d11_init_draw(PGRAPHState *pg);
void pgraph_d3d11_finalize_draw(PGRAPHState *pg);
void pgraph_d3d11_clear_surface(NV2AState *d, uint32_t parameter);
void pgraph_d3d11_draw_begin(NV2AState *d);
void pgraph_d3d11_draw_end(NV2AState *d);
void pgraph_d3d11_flush_draw(NV2AState *d);
void pgraph_d3d11_blit(PGRAPHD3D11State *r, ID3D11ShaderResourceView *src,
                       ID3D11RenderTargetView *dst, unsigned width,
                       unsigned height, bool opaque);
void pgraph_d3d11_blit_to_depth(PGRAPHD3D11State *r,
                                ID3D11ShaderResourceView *src,
                                ID3D11DepthStencilView *dst, unsigned width,
                                unsigned height);
void pgraph_d3d11_blit_zeta_words(PGRAPHD3D11State *r,
                                  ID3D11ShaderResourceView *depth,
                                  ID3D11ShaderResourceView *stencil,
                                  ID3D11RenderTargetView *dst, unsigned width,
                                  unsigned height);
void pgraph_d3d11_overlay(PGRAPHD3D11State *r, ID3D11ShaderResourceView *base,
                          ID3D11ShaderResourceView *video,
                          ID3D11RenderTargetView *dst, unsigned width,
                          unsigned height, const float values[12]);
void pgraph_d3d11_clear_report_value(NV2AState *d);
void pgraph_d3d11_get_report(NV2AState *d, uint32_t parameter);
void pgraph_d3d11_process_pending_reports(NV2AState *d);
int pgraph_d3d11_poll_pending_report(NV2AState *d);
void pgraph_d3d11_clear_rect(PGRAPHD3D11State *r, D3D11Surface *s,
                             const float rgba[4], unsigned x, unsigned y,
                             unsigned w, unsigned h, uint32_t parameter);
void pgraph_d3d11_clear_depth_rect(PGRAPHD3D11State *r, D3D11Surface *s,
                                   float depth, int stencil, unsigned x,
                                   unsigned y, unsigned w, unsigned h,
                                   uint32_t parameter);
void pgraph_d3d11_query_begin(PGRAPHD3D11State *r);
void pgraph_d3d11_query_end(PGRAPHD3D11State *r);
void pgraph_d3d11_image_blit(NV2AState *d);
#ifdef PGRAPH_D3D12
void pgraph_d3d12_ahead_latch(NV2AState *d);
#endif

/* display.c */
void pgraph_d3d11_init_display(NV2AState *d);
void pgraph_d3d11_finalize_display(PGRAPHState *pg);
void pgraph_d3d11_present(NV2AState *d);

#endif
