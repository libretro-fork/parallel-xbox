/*
 * Geforce NV2A PGRAPH Metal renderer: the device under the front
 *
 * See back.h. Everything here is the GPU thread's, but for the making of
 * shaders and constant buffers, which a worker of the front's may do, and
 * of pipeline states, which this file's own workers do.
 *
 * What the front does is written down in a ring, and carried out from there
 * into Metal's encoders by the same thread (run): up to the first draw whose
 * pipeline state is not made yet. That one keeps its place, with all it
 * reads, until a worker has made it (MtlLate). No pipeline state is made on
 * this thread, no draw is left out, and none is made with another state.
 *
 * Command buffers go to the frontend's queue, where work runs in the order
 * it is committed. Nothing is waited for but a read-back and, at a flip, the
 * GPU being two frames behind. What the CPU writes for a draw - vertices,
 * constants, texels - goes into pages of shared memory, each written over
 * once the last command buffer that reads it has completed. Objects let go
 * of are released from the ring, behind the last command that names them.
 *
 * Metal has no C interface: its objects are sent their messages through the
 * Objective-C runtime. The shaders are AIR (../d3d/spv-air.h). It has no
 * geometry stage and feeds no vertices here: a vertex shader and the
 * geometry shader behind it are one vertex function, which reads the
 * attributes itself.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define X12_BACK
#define PGRAPH_METAL 1
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include <TargetConditionals.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <features/features_cpu.h>
#include <retro_atomic.h>
#include <retro_spsc.h>
#include <retro_timers.h>
#include <rthreads/rthreads.h>
#include <rthreads/retro_eventcount.h>
#include <encodings/xxh3.h>
#include "../d3d11/libretro_shared.h"
#include "back.h"
#include "../d3d11/cost.h"
#include "../d3d/spv-air.h"
#include "../d3d/spv-dxbc.h"
#include "../s3tc.h"
#include "hw/xbox/nv2a/pgraph/seed.h"

/* Of libdispatch, whose header has it only where the compiler has blocks.
 * Without a destructor the data is copied. */
extern id dispatch_data_create(const void *buffer, size_t size, void *queue,
                               void *destructor);
extern void *_NSConcreteGlobalBlock[32];

/* --- Metal, from C ----------------------------------------------------------- */

typedef unsigned long MtlUint; /* NSUInteger */

typedef struct MtlSize { MtlUint width, height, depth; } MtlSize;
typedef struct MtlOrigin { MtlUint x, y, z; } MtlOrigin;
typedef struct MtlColor { double red, green, blue, alpha; } MtlColor;
typedef struct MtlViewport {
    double x, y, width, height, znear, zfar;
} MtlViewport;
typedef struct MtlScissor { MtlUint x, y, width, height; } MtlScissor;
typedef struct MtlRange { MtlUint at, n; } MtlRange;
typedef struct MtlSwizzle { uint8_t red, green, blue, alpha; } MtlSwizzle;

/* From Metal's headers */
enum {
    PIXEL_R8 = 10, PIXEL_RG8 = 30, PIXEL_R32F = 55, PIXEL_RG16F = 65,
    PIXEL_RGBA8 = 70, PIXEL_RGBA8S = 72, PIXEL_BGRA8 = 80,
    PIXEL_RGBA32F = 125, PIXEL_BC1 = 130, PIXEL_BC2 = 132, PIXEL_BC3 = 134,
    PIXEL_DEPTH16 = 250, PIXEL_DEPTH32F_S8 = 260, PIXEL_X32_S8 = 261,
    PIXEL_R8U = 13
};
enum { TEXTURE_2D = 2, TEXTURE_CUBE = 5, TEXTURE_3D = 7 };
enum { USAGE_READ = 1, USAGE_TARGET = 4, USAGE_VIEWS = 16 };
enum { STORAGE_SHARED = 0, STORAGE_PRIVATE = 2 };
enum { LOAD_KEEP = 1, LOAD_CLEAR = 2, STORE_KEEP = 1 };
enum { PRIM_POINT = 0, PRIM_LINE = 1, PRIM_TRIANGLE = 3 };
enum { ADDRESS_EDGE = 0, ADDRESS_REPEAT = 2, ADDRESS_MIRROR = 3,
       ADDRESS_BORDER = 5 };
enum { BORDER_CLEAR, BORDER_BLACK, BORDER_WHITE };
enum { STATUS_COMPLETED = 4, STATUS_ERROR = 5 };
enum { OPTION_DEPTH = 1, OPTION_STENCIL = 2 };
enum { FAMILY_APPLE2 = 1002, FAMILY_MAC2 = 2002 };
#define OPTIONS_SHARED ((MtlUint)STORAGE_SHARED << 4)
#define OPTIONS_WRITTEN 1u /* the CPU's writes go out uncached */

#define SELECTORS(S) \
    S(alloc, "alloc") S(new_, "new") S(retain, "retain") \
    S(release, "release") S(drain, "drain") \
    S(responds, "respondsToSelector:") \
    S(string, "stringWithUTF8String:") S(utf8, "UTF8String") \
    S(described, "localizedDescription") S(error, "error") \
    S(at, "objectAtIndexedSubscript:") \
    S(commandBuffer, "commandBuffer") S(commit, "commit") \
    S(status, "status") S(wait, "waitUntilCompleted") \
    S(handler, "addCompletedHandler:") \
    S(endEncoding, "endEncoding") S(blitEncoder, "blitCommandEncoder") \
    S(renderEncoder, "renderCommandEncoderWithDescriptor:") \
    S(newBuffer, "newBufferWithLength:options:") S(contents, "contents") \
    S(newTexture, "newTextureWithDescriptor:") \
    S(newView, "newTextureViewWithPixelFormat:") \
    S(newSwizzled, "newTextureViewWithPixelFormat:textureType:levels:" \
                   "slices:swizzle:") \
    S(newLibrary, "newLibraryWithData:error:") \
    S(newFunction, "newFunctionWithName:") \
    S(newPipeline, "newRenderPipelineStateWithDescriptor:error:") \
    S(newDepthState, "newDepthStencilStateWithDescriptor:") \
    S(newSampler, "newSamplerStateWithDescriptor:") \
    S(supportsFamily, "supportsFamily:") \
    S(supportsBC, "supportsBCTextureCompression") \
    S(supportsFilter32, "supports32BitFloatFiltering") \
    S(setTextureType, "setTextureType:") S(setPixelFormat, "setPixelFormat:") \
    S(setWidth, "setWidth:") S(setHeight, "setHeight:") \
    S(setDepth, "setDepth:") S(setLevels, "setMipmapLevelCount:") \
    S(setStorage, "setStorageMode:") S(setUsage, "setUsage:") \
    S(setVertexFunction, "setVertexFunction:") \
    S(setFragmentFunction, "setFragmentFunction:") \
    S(colorAttachments, "colorAttachments") \
    S(depthAttachment, "depthAttachment") \
    S(stencilAttachment, "stencilAttachment") \
    S(setDepthFormat, "setDepthAttachmentPixelFormat:") \
    S(setStencilFormat, "setStencilAttachmentPixelFormat:") \
    S(setBlending, "setBlendingEnabled:") \
    S(setSrcRGB, "setSourceRGBBlendFactor:") \
    S(setDstRGB, "setDestinationRGBBlendFactor:") \
    S(setOpRGB, "setRgbBlendOperation:") \
    S(setSrcA, "setSourceAlphaBlendFactor:") \
    S(setDstA, "setDestinationAlphaBlendFactor:") \
    S(setOpA, "setAlphaBlendOperation:") S(setWriteMask, "setWriteMask:") \
    S(setCompare, "setDepthCompareFunction:") \
    S(setDepthWrite, "setDepthWriteEnabled:") \
    S(setFront, "setFrontFaceStencil:") S(setBack, "setBackFaceStencil:") \
    S(setStencilCompare, "setStencilCompareFunction:") \
    S(setStencilFail, "setStencilFailureOperation:") \
    S(setDepthFail, "setDepthFailureOperation:") \
    S(setStencilPass, "setDepthStencilPassOperation:") \
    S(setReadMask, "setReadMask:") \
    S(setMinFilter, "setMinFilter:") S(setMagFilter, "setMagFilter:") \
    S(setMipFilter, "setMipFilter:") S(setAddressS, "setSAddressMode:") \
    S(setAddressT, "setTAddressMode:") S(setAddressR, "setRAddressMode:") \
    S(setBorder, "setBorderColor:") S(setLodMin, "setLodMinClamp:") \
    S(setLodMax, "setLodMaxClamp:") \
    S(setTexture, "setTexture:") S(setLoad, "setLoadAction:") \
    S(setStore, "setStoreAction:") S(setClearColor, "setClearColor:") \
    S(setClearDepth, "setClearDepth:") \
    S(setClearStencil, "setClearStencil:") \
    S(setVisibility, "setVisibilityResultBuffer:") \
    S(visibilityMode, "setVisibilityResultMode:offset:") \
    S(setPipeline, "setRenderPipelineState:") \
    S(setDepthState, "setDepthStencilState:") \
    S(setStencilRef, "setStencilReferenceValue:") \
    S(setViewport, "setViewport:") S(setScissor, "setScissorRect:") \
    S(setCull, "setCullMode:") S(setWinding, "setFrontFacingWinding:") \
    S(setClip, "setDepthClipMode:") \
    S(setBlendColor, "setBlendColorRed:green:blue:alpha:") \
    S(vertexBuffer, "setVertexBuffer:offset:atIndex:") \
    S(vertexOffset, "setVertexBufferOffset:atIndex:") \
    S(vertexBytes, "setVertexBytes:length:atIndex:") \
    S(fragmentBuffer, "setFragmentBuffer:offset:atIndex:") \
    S(fragmentOffset, "setFragmentBufferOffset:atIndex:") \
    S(fragmentBytes, "setFragmentBytes:length:atIndex:") \
    S(fragmentTexture, "setFragmentTexture:atIndex:") \
    S(fragmentSampler, "setFragmentSamplerState:atIndex:") \
    S(draw, "drawPrimitives:vertexStart:vertexCount:") \
    S(bufferToTexture, "copyFromBuffer:sourceOffset:sourceBytesPerRow:" \
                       "sourceBytesPerImage:sourceSize:toTexture:" \
                       "destinationSlice:destinationLevel:" \
                       "destinationOrigin:options:") \
    S(textureToBuffer, "copyFromTexture:sourceSlice:sourceLevel:" \
                       "sourceOrigin:sourceSize:toBuffer:" \
                       "destinationOffset:destinationBytesPerRow:" \
                       "destinationBytesPerImage:options:") \
    S(textureToTexture, "copyFromTexture:sourceSlice:sourceLevel:" \
                        "sourceOrigin:sourceSize:toTexture:" \
                        "destinationSlice:destinationLevel:" \
                        "destinationOrigin:")

enum {
#define S(name, text) SEL_##name,
    SELECTORS(S)
#undef S
    SEL_COUNT
};
static SEL mtl_sel[SEL_COUNT];
#define SL(name) mtl_sel[SEL_##name]

#define MSG0(ret, o, s) ((ret (*)(id, SEL))(void *)objc_msgSend)(o, SL(s))
#define MSG1(ret, t, o, s, a) ((ret (*)(id, SEL, t))(void *)objc_msgSend)(o, SL(s), a)
#define MSG2(ret, t, u, o, s, a, b) \
    ((ret (*)(id, SEL, t, u))(void *)objc_msgSend)(o, SL(s), a, b)
#define MSG3(ret, t, u, v, o, s, a, b, c) \
    ((ret (*)(id, SEL, t, u, v))(void *)objc_msgSend)(o, SL(s), a, b, c)

static void selectors_init(void)
{
    static const char *const names[SEL_COUNT] = {
#define S(name, text) text,
        SELECTORS(S)
#undef S
    };
    unsigned i;

    for (i = 0; i < SEL_COUNT; i++) {
        mtl_sel[i] = sel_registerName(names[i]);
    }
}

static id class_new(const char *name)
{
    return MSG0(id, (id)objc_getClass(name), new_);
}

static void set_uint(id o, SEL s, MtlUint v)
{
    ((void (*)(id, SEL, MtlUint))(void *)objc_msgSend)(o, s, v);
}
#define SETU(o, s, v) set_uint(o, SL(s), (MtlUint)(v))

static void obj_release(id o)
{
    if (o) {
        MSG0(void, o, release);
    }
}

static bool responds(id o, int selector)
{
    return ((signed char (*)(id, SEL, SEL))(void *)objc_msgSend)(
               o, SL(responds), mtl_sel[selector]) != 0;
}

static const char *why(id error)
{
    id s = error ? MSG0(id, error, described) : NULL;

    return s ? MSG0(const char *, s, utf8) : "no reason given";
}

/* --- Sizes ------------------------------------------------------------------- */

#define MTL_MAX_PAGES 16
/* a fight in Dead or Alive 3 goes through some 5 MB of constants a frame */
#define MTL_CB_PAGE (4u << 20)
#define MTL_UPLOAD_PAGE (8u << 20)
#define MTL_LATE_PAGE (1u << 20)
/* flips this thread may be ahead of the GPU by, as on the others */
#define MTL_FLIPS_AHEAD 1
/* the commands: words of 64 bits, a power of two; the room any entry of the
 * front's may take; and after how many they are carried out */
#define MTL_RING (1u << 19)
#define MTL_RING_ROOM 4096
#define MTL_RING_RUN 2048
#define MTL_LATES 512
#define MTL_BUFFERS 64 /* command buffers that are out */
#define MTL_COUNTS 32768 /* places for counts of pixels, a power of two */
#define MTL_SPARES 64
#define MTL_SPARE_BYTES ((uint64_t)512 << 20)
#define MTL_PARKED 32
#define MTL_PARK_FLUSHES 64
/* draws after which a command buffer goes, at a change of target, to a GPU
 * that is nearly through */
#define MTL_EARLY_SWITCH 64
#define MTL_PIPES 32768
#define MTL_PIPE_INDEX (MTL_PIPES * 2) /* a power of two */
#define MTL_PIPES_FILE 8192 /* of the game's file, and in case, no more */
#define MTL_PIPES_FLIP 4096 /* room there is at a flip */
#define MTL_RECIPES 4096 /* in the game's file */
#define MTL_VERTICES 4096 /* vertex functions, a power of two */
#define MTL_SETS 2048
#define MTL_CASE_FLIPS 32
#define MTL_IDLE 60
#define MTL_JOBS 64
#define MTL_WORKERS 8

/* --- Objects ----------------------------------------------------------------- */

typedef struct Mtl Mtl;

enum { MTL_DEVICE = 0, MTL_TEX = 1, MTL_BUFFER = 2 };

typedef struct MtlObj {
    int kind;
    retro_atomic_int_t refs;
    Mtl *x;
} MtlObj;

typedef struct MtlTex {
    MtlObj o;
    D3D11_TEXTURE2D_DESC desc;
    unsigned depth;   /* a volume's slices, else 0 */
    unsigned pixel, kind; /* PIXEL_*; as SpvAirResult.tex_kind */
    id tex;           /* NULL: staging */
    unsigned used;    /* the command buffer that last named it */
    bool frame;       /* handed to the frontend */
    bool spared;      /* tex is another's by now (spare_keep) */
    /* What of it is to be cleared when it is next a target, which costs
     * nothing then; run()'s. 1 the colour or the depth, 2 the stencil */
    unsigned clear;
    float rgba[4], zclear;
    unsigned sclear;
    /* staging */
    id rb;            /* read: what the GPU copies out */
    uint8_t *mapped, *shadow; /* rb's; rows to be written, or merged */
    unsigned rb_fence, row, stencil_at, stencil_row;
} MtlTex;

typedef struct MtlPage {
    id buf;
    uint8_t *ptr;
    unsigned fence, gen; /* gen: times it was started over */
} MtlPage;

typedef struct MtlPages {
    MtlPage p[MTL_MAX_PAGES];
    unsigned n, cur;
    size_t size, at;
} MtlPages;

typedef struct MtlBuffer {
    MtlObj o;
    unsigned bind;
    size_t size;
    MtlPages pages;  /* vertices and indices: the buffer, a page at a time */
    /* constants: what the buffer holds, and where a draw last put it. The
     * pages they go to are started over once the GPU has read them, so a
     * buffer not written again is put in a page again then. */
    uint8_t *shadow;
    const uint8_t *from; /* the front's memory it is in instead */
    id cb;
    unsigned cb_at, cb_page, cb_gen;
    bool cb_dirty;
} MtlBuffer;

typedef struct MtlView {
    MtlObj o;
    MtlTex *tex;
    id view;          /* NULL: the texture itself */
    unsigned kind;    /* as SpvAirResult.tex_kind */
    DXGI_FORMAT format;
} MtlView;

typedef struct MtlBlend {
    MtlObj o;
    uint32_t packed[2]; /* blend_pack() */
} MtlBlend;

typedef struct MtlDepth {
    MtlObj o;
    id full, no_stencil;
} MtlDepth;

typedef struct MtlRaster {
    MtlObj o;
    unsigned cull, winding;
    bool scissor;
} MtlRaster;

typedef struct MtlSampler {
    MtlObj o;
    /* as asked; with a white border where white is set; and either without
     * a filter, for a texture the device cannot filter */
    id sampler[2], point[2];
    SpvAirSampling s;
} MtlSampler;

typedef struct MtlLayout {
    MtlObj o;
    unsigned n, slot[16];
    uint32_t format[16];
} MtlLayout;

enum { MADE_NONE, MADE_CLAIMED, MADE, MADE_REFUSED };

typedef struct MtlShader {
    MtlObj o;
    int stage;
    size_t size;
    uint64_t hash;   /* of the SPIR-V: the same in every session */
    /* a pixel shader's function */
    retro_atomic_int_t state;
    id fn;
    uint32_t tex_mask;
    uint8_t tex_kind[4];
    uint32_t words[1];
} MtlShader;

/* A vertex function: a vertex shader and the geometry shader behind it, once
 * however many pixel shaders are drawn with it. Written as the front's
 * stages are: a slot is claimed, filled, and stays. */
typedef struct MtlVertex {
    retro_atomic_int_t state;
    uint64_t vs, gs; /* gs 0: none, 1: none, and a vertex is a point */
    id fn;
    unsigned out_verts, out_prim;
} MtlVertex;

typedef struct MtlQuery {
    MtlObj o;
    unsigned first, n; /* its places in the counts, one after another */
    unsigned fence;
    bool begun, ended;
} MtlQuery;

/* A pipeline state by what is in it, the shaders by their hashes: what makes
 * it again in another session. No padding: compared, and kept in the game's
 * seed file, as bytes. */
typedef struct MtlRecipe {
    uint64_t vs, gs, ps;
    uint32_t blend[2];
    uint8_t rt, rt2, ds, version;
    uint32_t zero;
} MtlRecipe;
#define MTL_RECIPE_VERSION 1

typedef struct MtlPipe {
    MtlRecipe r;
    retro_atomic_int_t state; /* MADE_*: what follows is the maker's until
                               * it is MADE */
    id pso;
    unsigned out_verts, out_prim;
    uint32_t tex_mask;
    uint8_t tex_kind[4];
    /* the GPU thread's */
    bool file, in_case, drawn;
} MtlPipe;

/* shaders there are */
typedef struct MtlSet {
    MtlShader *vs, *gs, *ps; /* held */
    uint64_t gs_id;
    bool alone;    /* nothing stands in for them at a draw */
    unsigned made, cased; /* the pipes looked at for them, for each */
} MtlSet;

/* A draw with all it reads: as it is in the ring */
typedef struct MtlDraw {
    MtlPipe *pipe;   /* NULL: late's */
    uint64_t late;   /* its number + 1 */
    MtlTex *rt, *rt2, *ds;
    MtlDepth *depth;
    MtlRaster *raster;
    id cb[2], vb, ib;
    MtlView *srv[4];
    MtlSampler *sampler[4];
    uint32_t cb_at[2];
    MtlViewport vp;
    int32_t sc[4];
    float factor[4];
    uint32_t ref;
    uint32_t flags, start, base, step, prims; /* prims 0: count vertices */
    uint32_t count, attrs; /* so many of attr[] follow */
} MtlDraw;

typedef struct MtlLate {
    MtlDraw *op;
    MtlRecipe r;
    MtlShader *vs, *gs, *ps; /* held */
    X12Front *front;         /* they are to be asked for */
} MtlLate;

enum {
    R_WRAP, R_CLOSE, R_DRAW, R_CLEAR_COLOR, R_CLEAR_DEPTH, R_UPLOAD, R_COPY,
    R_READ, R_QUERY_BEGIN, R_QUERY_END, R_RELEASE, R_FREE, R_FREE_TEX
};

typedef struct MtlUpload {
    MtlTex *tex;
    id buf;
    uint64_t at;
    uint32_t row, image, w, h, d, slice, level, option;
} MtlUpload;

typedef struct MtlClear {
    MtlTex *tex;
    float rgba[4], depth;
    uint32_t stencil, what;
} MtlClear;

/* of the encoder that is open: what it has been told */
typedef struct MtlBound {
    id pso, dss, vbuf[4], fbuf[1], tex[4], smp[4], white[4];
    uint32_t vat[4], fat[1];
    MtlViewport vp;
    int32_t sc[4];
    float factor[4];
    uint32_t ref, cull, winding;
    SpvAirSampling sampling[4];
    SpvAirDraw draw;
    bool has_draw, has_sampling, has_factor, has_ref;
} MtlBound;

enum { D_PIPE = 1, D_ALL = 1 };

struct Mtl {
    MtlObj o;
    id dev, queue;
    XemuLibretroD3D11 *shared;
    bool mac_swizzle, bc, filter32;

    /* the commands */
    uint64_t *ring;
    unsigned w, r;            /* written, carried out: words */
    bool in_run;
    /* submitted: command buffers closed, here; closed: those of them that
     * run() has come to and committed; completed: the GPU's through with */
    unsigned submitted, closed, completed, flushes;
    unsigned draws;           /* in the open one */
    struct {
        id cb;
        unsigned fence;
        bool last;            /* completed is this one's once it is done */
    } out[MTL_BUFFERS];
    unsigned out_r, out_w;

    /* run()'s: the open command buffer and encoder */
    id cb, enc;
    bool blitting;
    MtlTex *enc_rt, *enc_rt2, *enc_ds;
    unsigned enc_w, enc_h;
    MtlBound b;
    MtlQuery *q_on;
    /* textures nothing has used yet are filled ahead of all that */
    id up_cb, up_enc;

    MtlLate *late;
    unsigned late_w, late_ok, late_r;
    bool running;

    MtlPages cb_pages, up_pages, late_pages;
    id zero;                  /* zeroes, for what is not bound */
    id dummy[4];              /* textures of a texel of nothing */
    id counts;
    uint64_t *count;
    unsigned count_w;
    id dss_none;
    MtlSampler *none;         /* for a texture that has none */
    struct {
        id tex;
        D3D11_TEXTURE2D_DESC desc;
        unsigned depth, used;
        uint64_t bytes;
    } spare[MTL_SPARES];      /* oldest first */
    unsigned n_spare;
    uint64_t spare_bytes;
    struct {
        MtlTex *t;
        unsigned at;
    } parked[MTL_PARKED];
    unsigned n_parked;

    MtlPipe *pipes;
    unsigned n_pipes;
    uint16_t *pipe_index;     /* number + 1, open addressing */
    MtlVertex *vertices;
    MtlSet *set;
    unsigned n_set, set_at;
    unsigned idle;            /* askings since the game last flipped */
    unsigned case_flip;
    unsigned slow_pso;        /* ms, a test's: a driver that compiles so */

    unsigned flip_fence[MTL_FLIPS_AHEAD + 1], flips;
    void (*wake)(void *);
    void *wake_arg;

    /* what the front has bound */
    unsigned dirty;
    MtlPipe *pipe;
    X12Front *front;
    MtlShader *vs, *gs, *ps;
    MtlBuffer *cbs[2], *ib, *vb[16];
    unsigned vb_stride[16], vb_offset[16];
    MtlView *srvs[4], *rt, *rt2, *ds;
    MtlSampler *samplers[4];
    MtlBlend *blend;
    MtlDepth *depth;
    MtlRaster *raster;
    MtlLayout *layout;
    unsigned topology, ref;
    float factor[4];
    MtlViewport vp;
    D3D11_RECT sc;
};

/* What a session cost this thread, for the log when the content goes */
enum { W_PAGE, W_READBACK, W_BUFFERS, W_RING, W_STATES, W_END, W_SITES };
static unsigned st_waits[W_SITES], st_submits, st_early, st_at_draw, st_ahead,
                st_seeded, st_case, st_sets, st_case_drawn, st_late, st_tex,
                st_tex_spare, st_passes, st_draws, st_kind[3];

static void *mtl_obj(Mtl *x, int kind, size_t size)
{
    MtlObj *o = g_malloc0(size);

    o->kind = kind;
    retro_atomic_int_init(&o->refs, 1);
    o->x = x;
    return o;
}

/* --- Command buffers that are out --------------------------------------------- */

/* A command buffer tells when it has completed, from a thread of Metal's:
 * the GPU thread is woken where it holds a flip for it. The block is one
 * the compiler would have made of no captured variables. There is one
 * renderer at a time. */
static struct {
    retro_atomic_int_t out;  /* handlers still to be called */
    retro_atomic_int_t held;
    void (*wake)(void *);
    void *arg;
    retro_eventcount_t ec;
    bool there;
} mtl_done;

static void buffer_done(void *block, id cb)
{
    (void)block;
    (void)cb;
    if (retro_atomic_load_relaxed_int(&mtl_done.held) &&
        retro_atomic_exchange_int(&mtl_done.held, 0)) {
        mtl_done.wake(mtl_done.arg);
    }
    /* last: the renderer may go once there are none */
    retro_atomic_fetch_sub_int(&mtl_done.out, 1);
    retro_eventcount_notify(&mtl_done.ec);
}

static const struct {
    unsigned long reserved, size;
} mtl_block_about = { 0, 32 };

static struct {
    void *isa;
    int flags, reserved;
    void (*invoke)(void *, id);
    const void *about;
} mtl_block = { _NSConcreteGlobalBlock, 1 << 28, 0, buffer_done,
                &mtl_block_about };

static bool late_run(Mtl *x);
static void late_finish(Mtl *x);
static bool run(Mtl *x);

static void buffer_land(Mtl *x, id cb, unsigned fence, bool last)
{
    static bool said;

    if (MSG0(MtlUint, cb, status) == STATUS_ERROR && !said) {
        said = true;
        error_report("nv2a: metal: a command buffer failed: %s",
                     why(MSG0(id, cb, error)));
    }
    MSG0(void, cb, release);
    if (last) {
        x->completed = fence;
    }
}

static unsigned completed(Mtl *x)
{
    while (x->out_r != x->out_w) {
        unsigned i = x->out_r % MTL_BUFFERS;

        if (MSG0(MtlUint, x->out[i].cb, status) < STATUS_COMPLETED) {
            return x->completed;
        }
        x->out_r++;
        buffer_land(x, x->out[i].cb, x->out[i].fence, x->out[i].last);
    }
    x->completed = x->closed;
    return x->completed;
}

/* the oldest that is out, waited for */
static void buffer_wait(Mtl *x, int site)
{
    int64_t from = cost_now();
    id pool = class_new("NSAutoreleasePool");

    st_waits[site]++;
    MSG0(void, x->out[x->out_r % MTL_BUFFERS].cb, wait);
    completed(x);
    MSG0(void, pool, drain);
    pgraph_d3d11_cost(COST_GPU, from);
}

/* the number the open command buffer has when it is done */
static unsigned pending(const Mtl *x)
{
    return x->submitted + 1;
}

static void buffer_send(Mtl *x, id cb, unsigned fence, bool last)
{
    unsigned i;

    if (x->out_w - x->out_r == MTL_BUFFERS) {
        completed(x);
        if (x->out_w - x->out_r == MTL_BUFFERS) {
            buffer_wait(x, W_BUFFERS);
        }
    }
    i = x->out_w++ % MTL_BUFFERS;
    x->out[i].cb = cb;
    x->out[i].fence = fence;
    x->out[i].last = last;
    retro_atomic_fetch_add_int(&mtl_done.out, 1);
    MSG1(void, void *, cb, handler, &mtl_block);
    MSG0(void, cb, commit);
}

static id buffer_new(Mtl *x)
{
    return MSG0(id, MSG0(id, x->queue, commandBuffer), retain);
}

/* --- The ring ---------------------------------------------------------------- */

/* room for what one call of the front's writes down */
static void record(Mtl *x)
{
    if (x->w - x->r >= MTL_RING_RUN && !x->in_run) {
        run(x);
    }
    if (x->w - x->r > MTL_RING - MTL_RING_ROOM) {
        st_waits[W_RING]++;
        late_finish(x);
        run(x);
    }
}

static void *put(Mtl *x, unsigned op, size_t bytes)
{
    unsigned words = 1 + (unsigned)((bytes + 7) / 8);
    unsigned at = x->w & (MTL_RING - 1);

    if (at + words > MTL_RING) {
        x->ring[at] = R_WRAP | (uint64_t)(MTL_RING - at) << 8;
        x->w += MTL_RING - at;
        at = 0;
    }
    x->ring[at] = op | (uint64_t)words << 8;
    x->w += words;
    return &x->ring[at + 1];
}

/* released behind all that is written down so far */
static void let_go(Mtl *x, id o)
{
    if (o) {
        record(x);
        *(id *)put(x, R_RELEASE, sizeof(id)) = o;
    }
}

static void let_free(Mtl *x, void *p, unsigned op)
{
    record(x);
    *(void **)put(x, op, sizeof(void *)) = p;
}

static void uploads_send(Mtl *x)
{
    if (x->up_cb) {
        MSG0(void, x->up_enc, endEncoding);
        obj_release(x->up_enc);
        buffer_send(x, x->up_cb, 0, false);
        x->up_cb = x->up_enc = NULL;
    }
}

static void submit(Mtl *x)
{
    unsigned i;

    st_submits++;
    uploads_send(x);
    record(x);
    x->submitted++;
    *(uint64_t *)put(x, R_CLOSE, 8) = x->submitted;
    x->draws = 0;
    run(x);
    completed(x);
    if (x->shared) {
        retro_atomic_store_release_int(&x->shared->submitted,
                                       (int)x->submitted);
    }
    /* frame textures the front let go of, once the frontend has, too */
    for (i = 0; i < x->n_parked;) {
        if (x->flushes - x->parked[i].at >= MTL_PARK_FLUSHES) {
            let_free(x, x->parked[i].t, R_FREE_TEX);
            x->parked[i] = x->parked[--x->n_parked];
        } else {
            i++;
        }
    }
}

static void wait_for(Mtl *x, unsigned value, int site)
{
    if ((int)(value - x->submitted) > 0) {
        submit(x);
        value = x->submitted;
    }
    late_finish(x);
    run(x);
    while ((int)(completed(x) - value) < 0 && x->out_r != x->out_w) {
        buffer_wait(x, site);
    }
}

void x12_flush(void *xv)
{
    Mtl *x = xv;

    x->flushes++;
    submit(x);
    /* The frame is told of when this returns, so it is on the queue by
     * then. The front asks x12_behind() first: this waits for nothing. */
    late_finish(x);
    run(x);
}

/* --- Memory the GPU reads ----------------------------------------------------- */

static id make_buffer(Mtl *x, size_t size, bool read)
{
    id b = MSG2(id, MtlUint, MtlUint, x->dev, newBuffer, (MtlUint)size,
                OPTIONS_SHARED | (read ? 0 : OPTIONS_WRITTEN));

    if (!b) {
        error_report("nv2a: metal: no buffer of %u bytes", (unsigned)size);
    }
    return b;
}

static bool page_make(Mtl *x, MtlPages *pg, unsigned i)
{
    MtlPage *p = &pg->p[i];

    p->buf = make_buffer(x, pg->size, false);
    if (!p->buf) {
        return false;
    }
    p->ptr = MSG0(void *, p->buf, contents);
    p->fence = x->completed;
    return true;
}

/* a page the GPU is through with, or a new one */
static void pages_next(Mtl *x, MtlPages *pg)
{
    unsigned i;

    pg->at = 0;
    if (pg->n) {
        pg->p[pg->cur].fence = pending(x);
        completed(x);
        for (i = 0; i < pg->n; i++) {
            if (i != pg->cur && (int)(x->completed - pg->p[i].fence) >= 0) {
                pg->cur = i;
                pg->p[i].gen++;
                return;
            }
        }
    }
    if (pg->n < MTL_MAX_PAGES && page_make(x, pg, pg->n)) {
        pg->cur = pg->n++;
        return;
    }
    if (pg->n) {
        i = (pg->cur + 1) % pg->n;
        wait_for(x, pg->p[i].fence, W_PAGE);
        pg->cur = i;
        pg->p[i].gen++;
        pg->at = 0;
    }
}

/* the first pages now, not at the draws that fill the ones before */
static void pages_ahead(Mtl *x, MtlPages *pg, unsigned n)
{
    while (pg->n < n && page_make(x, pg, pg->n)) {
        pg->n++;
    }
    pg->cur = 0;
    pg->at = 0;
}

static uint8_t *pages_alloc(Mtl *x, MtlPages *pg, size_t size, id *buf,
                            unsigned *at)
{
    MtlPage *p;

    pg->at = (pg->at + 255) & ~(size_t)255;
    if (!pg->n || pg->at + size > pg->size) {
        pages_next(x, pg);
    }
    if (!pg->n) {
        return NULL;
    }
    p = &pg->p[pg->cur];
    p->fence = pending(x);
    *buf = p->buf;
    *at = (unsigned)pg->at;
    pg->at += size;
    return p->ptr + *at;
}

static void pages_free(Mtl *x, MtlPages *pg)
{
    unsigned i;

    for (i = 0; i < pg->n; i++) {
        let_go(x, pg->p[i].buf);
    }
    pg->n = 0;
}

/* where the GPU reads a constant buffer for the draw being made */
static id cb_place(Mtl *x, MtlBuffer *b, uint32_t *at)
{
    MtlPages *pg = &x->cb_pages;

    *at = 0;
    if (!b || !b->shadow) {
        return x->zero;
    }
    if (b->cb_dirty || !b->cb || b->cb_page >= pg->n ||
        pg->p[b->cb_page].gen != b->cb_gen) {
        uint8_t *to = pages_alloc(x, pg, b->size, &b->cb, &b->cb_at);

        if (!to) {
            b->cb = NULL;
            return x->zero;
        }
        memcpy(to, b->from ? b->from : b->shadow, b->size);
        b->cb_page = pg->cur;
        b->cb_gen = pg->p[pg->cur].gen;
        b->cb_dirty = false;
    }
    pg->p[b->cb_page].fence = pending(x);
    *at = b->cb_at;
    return b->cb;
}

/* --- Textures ----------------------------------------------------------------- */

static unsigned pixel_of(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R8_UNORM: return PIXEL_R8;
    case DXGI_FORMAT_R8G8_UNORM: return PIXEL_RG8;
    case DXGI_FORMAT_R32_FLOAT: return PIXEL_R32F;
    case DXGI_FORMAT_R16G16_FLOAT: return PIXEL_RG16F;
    case DXGI_FORMAT_R8G8B8A8_UNORM: return PIXEL_RGBA8;
    case DXGI_FORMAT_R8G8B8A8_SNORM: return PIXEL_RGBA8S;
    case DXGI_FORMAT_B8G8R8A8_UNORM: return PIXEL_BGRA8;
    case DXGI_FORMAT_R32G32B32A32_FLOAT: return PIXEL_RGBA32F;
    case DXGI_FORMAT_BC1_UNORM: return PIXEL_BC1;
    case DXGI_FORMAT_BC2_UNORM: return PIXEL_BC2;
    case DXGI_FORMAT_BC3_UNORM: return PIXEL_BC3;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D16_UNORM: return PIXEL_DEPTH16;
    /* No GPU of Apple's has 24 bits of depth. A float has each of their
     * values, and the pixel shaders round to them. */
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT: return PIXEL_DEPTH32F_S8;
    default: return 0;
    }
}

static unsigned texel_bytes(unsigned pixel)
{
    switch (pixel) {
    case PIXEL_R8: return 1;
    case PIXEL_RG8:
    case PIXEL_DEPTH16: return 2;
    case PIXEL_RGBA32F: return 16;
    default: return 4;
    }
}

static id texture_make(Mtl *x, unsigned pixel, unsigned type, unsigned w,
                       unsigned h, unsigned d, unsigned levels,
                       unsigned usage)
{
    id td = class_new("MTLTextureDescriptor"), t;

    SETU(td, setTextureType, type);
    SETU(td, setPixelFormat, pixel);
    SETU(td, setWidth, w);
    SETU(td, setHeight, h);
    SETU(td, setDepth, d);
    SETU(td, setLevels, levels);
    SETU(td, setStorage, STORAGE_PRIVATE);
    SETU(td, setUsage, usage);
    t = MSG1(id, id, x->dev, newTexture, td);
    MSG0(void, td, release);
    return t;
}

/* memory for so many bytes to be copied from, for this once */
static uint8_t *upload_get(Mtl *x, size_t size, id *buf, unsigned *at)
{
    if (size <= MTL_UPLOAD_PAGE) {
        return pages_alloc(x, &x->up_pages, size, buf, at);
    }
    *buf = make_buffer(x, size, false);
    *at = 0;
    return *buf ? MSG0(uint8_t *, *buf, contents) : NULL;
}

static void encode_upload(id enc, const MtlUpload *u)
{
    MtlSize size;
    MtlOrigin at = { 0, 0, 0 };

    size.width = u->w;
    size.height = u->h;
    size.depth = u->d;
    ((void (*)(id, SEL, id, MtlUint, MtlUint, MtlUint, MtlSize, id, MtlUint,
               MtlUint, MtlOrigin, MtlUint))(void *)objc_msgSend)(
        enc, SL(bufferToTexture), u->buf, (MtlUint)u->at, u->row, u->image,
        size, u->tex->tex, u->slice, u->level, at, u->option);
}

enum { UP_ROWS, UP_DEPTH, UP_STENCIL };

/* Rows into one level of one slice; or, of rows of D24S8 words, the depth or
 * the stencil into its plane. first: nothing the texture is named in is
 * still to go to the GPU, and it can be filled ahead of all that is. */
static void upload(Mtl *x, MtlTex *t, unsigned slice, unsigned level,
                   const uint8_t *src, unsigned pitch, unsigned slice_pitch,
                   int mode, bool first)
{
    MtlUpload u;
    unsigned rows, given, y, z, i, at;
    bool bc = t->pixel >= PIXEL_BC1 && t->pixel <= PIXEL_BC3, once;
    bool decode = !bc && (t->desc.Format == DXGI_FORMAT_BC1_UNORM ||
                          t->desc.Format == DXGI_FORMAT_BC2_UNORM ||
                          t->desc.Format == DXGI_FORMAT_BC3_UNORM);
    uint8_t *dst;

    memset(&u, 0, sizeof(u));
    u.tex = t;
    u.w = MAX(1, t->desc.Width >> level);
    u.h = MAX(1, t->desc.Height >> level);
    u.d = MAX(1, t->depth >> level);
    u.slice = slice;
    u.level = level;
    if (bc) {
        u.row = (u.w + 3) / 4 * (t->pixel == PIXEL_BC1 ? 8 : 16);
        rows = (u.h + 3) / 4;
    } else {
        u.row = u.w * (mode == UP_STENCIL ? 1 : texel_bytes(t->pixel));
        rows = u.h;
    }
    given = MIN(u.row, pitch);
    u.image = u.row * rows;
    u.option = mode == UP_STENCIL ? OPTION_STENCIL
             : mode == UP_DEPTH ? OPTION_DEPTH : 0;
    dst = upload_get(x, (size_t)u.image * u.d, &u.buf, &at);
    if (!dst) {
        return;
    }
    u.at = at;
    once = (size_t)u.image * u.d > MTL_UPLOAD_PAGE;
    for (z = 0; z < u.d; z++) {
        if (decode) {
            /* a GPU without the compressed formats, as many of Apple's */
            s3tc_decompress_2d_into(
                t->desc.Format == DXGI_FORMAT_BC1_UNORM
                    ? S3TC_DECOMPRESS_FORMAT_DXT1
                    : t->desc.Format == DXGI_FORMAT_BC2_UNORM
                          ? S3TC_DECOMPRESS_FORMAT_DXT3
                          : S3TC_DECOMPRESS_FORMAT_DXT5,
                src + (size_t)z * slice_pitch, u.w, u.h,
                dst + (size_t)z * u.image);
            continue;
        }
        for (y = 0; y < rows; y++) {
            uint8_t *d = dst + ((size_t)z * rows + y) * u.row;
            const uint8_t *s = src + (size_t)z * slice_pitch +
                               (size_t)y * pitch;

            if (mode == UP_ROWS) {
                memcpy(d, s, given);
            } else if (mode == UP_STENCIL) {
                for (i = 0; i < u.w; i++) {
                    d[i] = s[i * 4 + 3];
                }
            } else {
                for (i = 0; i < u.w; i++) {
                    uint32_t v;
                    float f;

                    memcpy(&v, s + (size_t)i * 4, 4);
                    f = (float)((v & 0xffffffu) / 16777215.0);
                    memcpy(d + (size_t)i * 4, &f, 4);
                }
            }
        }
    }
    if (first) {
        if (!x->up_cb) {
            id pool = class_new("NSAutoreleasePool");

            x->up_cb = buffer_new(x);
            x->up_enc = MSG0(id, MSG0(id, x->up_cb, blitEncoder), retain);
            MSG0(void, pool, drain);
        }
        encode_upload(x->up_enc, &u);
        if (once) {
            obj_release(u.buf); /* the command buffer has it */
        }
        return;
    }
    record(x);
    *(MtlUpload *)put(x, R_UPLOAD, sizeof(u)) = u;
    if (once) {
        let_go(x, u.buf);
    }
}

static uint64_t tex_bytes(const D3D11_TEXTURE2D_DESC *d, unsigned depth)
{
    uint64_t n = (uint64_t)d->Width * d->Height * MAX(1, depth) *
                 MAX(1, d->ArraySize) * texel_bytes(pixel_of(d->Format));

    return n + (d->MipLevels > 1 ? n / 3 : 0);
}

static void spare_drop(Mtl *x)
{
    let_go(x, x->spare[0].tex);
    x->spare_bytes -= x->spare[0].bytes;
    x->n_spare--;
    memmove(&x->spare[0], &x->spare[1], x->n_spare * sizeof(x->spare[0]));
}

/* Making a texture is a call to the system for memory, at the draw that
 * needs it: one let go of is kept for the next of its description. */
static bool spare_keep(Mtl *x, MtlTex *t)
{
    uint64_t bytes = tex_bytes(&t->desc, t->depth);

    while (x->n_spare && (x->n_spare == MTL_SPARES ||
                          x->spare_bytes + bytes > MTL_SPARE_BYTES)) {
        spare_drop(x);
    }
    if (bytes > MTL_SPARE_BYTES) {
        return false;
    }
    x->spare[x->n_spare].tex = t->tex;
    x->spare[x->n_spare].desc = t->desc;
    x->spare[x->n_spare].depth = t->depth;
    x->spare[x->n_spare].used = t->used;
    x->spare[x->n_spare++].bytes = bytes;
    x->spare_bytes += bytes;
    return true;
}

static id spare_take(Mtl *x, const MtlTex *t, unsigned *used)
{
    unsigned i;

    for (i = x->n_spare; i-- > 0;) {
        if (x->spare[i].depth == t->depth &&
            !memcmp(&x->spare[i].desc, &t->desc, sizeof(t->desc))) {
            id tex = x->spare[i].tex;

            *used = x->spare[i].used;
            x->spare_bytes -= x->spare[i].bytes;
            x->n_spare--;
            memmove(&x->spare[i], &x->spare[i + 1],
                    (x->n_spare - i) * sizeof(x->spare[0]));
            return tex;
        }
    }
    return NULL;
}

HRESULT x12_tex(void *xv, const D3D11_TEXTURE2D_DESC *desc, unsigned depth,
                const D3D11_SUBRESOURCE_DATA *init, void **out)
{
    Mtl *x = xv;
    MtlTex *t = mtl_obj(x, MTL_TEX, sizeof(*t));
    unsigned slices = depth ? 1 : MAX(1, desc->ArraySize), i, k, used = 0;
    bool cube = desc->MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE, first;

    *out = NULL;
    t->desc = *desc;
    t->depth = depth;
    t->pixel = pixel_of(desc->Format);
    t->kind = depth ? 1 : cube ? 2 : 0;
    if (!x->bc && t->pixel >= PIXEL_BC1 && t->pixel <= PIXEL_BC3) {
        t->pixel = PIXEL_RGBA8;
    }
    if (!t->pixel) {
        error_report("nv2a: metal: no format for %u", (unsigned)desc->Format);
        g_free(t);
        return E_INVALIDARG;
    }
    if (desc->Usage == D3D11_USAGE_STAGING) {
        size_t texels = (size_t)desc->Width * desc->Height;

        t->row = desc->Width * texel_bytes(t->pixel);
        if (desc->CPUAccessFlags & D3D11_CPU_ACCESS_READ) {
            size_t size = (size_t)t->row * desc->Height;

            if (t->pixel == PIXEL_DEPTH32F_S8) {
                t->stencil_at = (unsigned)((size + 255) & ~(size_t)255);
                t->stencil_row = desc->Width;
                size = t->stencil_at + texels;
            }
            t->rb = make_buffer(x, size, true);
            if (!t->rb) {
                g_free(t);
                return E_OUTOFMEMORY;
            }
            t->mapped = MSG0(void *, t->rb, contents);
        }
        if (!t->rb || t->pixel == PIXEL_DEPTH32F_S8) {
            t->shadow = g_malloc0(texels * texel_bytes(t->pixel));
        }
        *out = t;
        return S_OK;
    }
    t->frame = desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED;
    if (!t->frame) {
        t->tex = spare_take(x, t, &used);
    }
    /* one that was let go of may still be named in what is to go */
    first = !t->tex || (int)(used - x->closed) <= 0;
    if (t->tex) {
        st_tex_spare++;
    } else {
        unsigned usage = USAGE_READ;

        if (desc->BindFlags & (D3D11_BIND_RENDER_TARGET |
                               D3D11_BIND_DEPTH_STENCIL)) {
            usage |= USAGE_TARGET;
        }
        if (t->pixel == PIXEL_DEPTH32F_S8) {
            usage |= USAGE_VIEWS; /* of the stencil alone */
        }
        st_tex++;
        t->tex = texture_make(x, t->pixel,
                              depth ? TEXTURE_3D
                                    : cube ? TEXTURE_CUBE : TEXTURE_2D,
                              desc->Width, desc->Height, MAX(1, depth),
                              MAX(1, desc->MipLevels), usage);
        if (!t->tex) {
            g_free(t);
            return E_FAIL;
        }
    }
    t->used = pending(x);
    for (k = 0; init && k < slices; k++) {
        for (i = 0; i < desc->MipLevels; i++, init++) {
            upload(x, t, k, i, init->pSysMem, init->SysMemPitch,
                   init->SysMemSlicePitch, UP_ROWS, first);
        }
    }
    *out = t;
    return S_OK;
}

HRESULT x12_tex3d(void *xv, const D3D11_TEXTURE3D_DESC *desc,
                  const D3D11_SUBRESOURCE_DATA *init, void **out)
{
    D3D11_TEXTURE2D_DESC d;

    memset(&d, 0, sizeof(d));
    d.Width = desc->Width;
    d.Height = desc->Height;
    d.MipLevels = desc->MipLevels;
    d.ArraySize = 1;
    d.Format = desc->Format;
    d.Usage = desc->Usage;
    d.BindFlags = desc->BindFlags;
    return x12_tex(xv, &d, desc->Depth, init, out);
}

void x12_tex_desc(void *tex, D3D11_TEXTURE2D_DESC *desc)
{
    *desc = ((MtlTex *)tex)->desc;
    desc->MiscFlags &= ~(UINT)D3D11_RESOURCE_MISC_SHARED;
}

void *x12_tex_resource(void *tex)
{
    return ((MtlTex *)tex)->tex;
}

void x12_update(void *xv, void *tex, const void *data, unsigned pitch)
{
    Mtl *x = xv;

    ((MtlTex *)tex)->used = pending(x);
    upload(x, tex, 0, 0, data, pitch, 0, UP_ROWS, false);
}

void x12_copy(void *xv, void *dstv, void *srcv)
{
    Mtl *x = xv;
    MtlTex *dst = dstv, *src = srcv;

    dst->used = src->used = pending(x);
    if (dst->tex && !src->tex) {
        unsigned pitch = src->row;

        if (dst->pixel == PIXEL_DEPTH32F_S8) {
            upload(x, dst, 0, 0, src->shadow, pitch, 0, UP_DEPTH, false);
            upload(x, dst, 0, 0, src->shadow, pitch, 0, UP_STENCIL, false);
        } else {
            upload(x, dst, 0, 0, src->shadow, pitch, 0, UP_ROWS, false);
        }
        return;
    }
    if (src->tex && (dst->tex || dst->rb)) {
        MtlTex **both;

        record(x);
        both = put(x, dst->tex ? R_COPY : R_READ, 2 * sizeof(*both));
        both[0] = dst;
        both[1] = src;
        dst->rb_fence = pending(x);
    }
}

/* --- Buffers ------------------------------------------------------------------- */

HRESULT x12_buffer(void *xv, const D3D11_BUFFER_DESC *desc, void **out)
{
    MtlBuffer *b = mtl_obj(xv, MTL_BUFFER, sizeof(*b));

    b->bind = desc->BindFlags;
    b->size = desc->ByteWidth;
    if (b->bind & D3D11_BIND_CONSTANT_BUFFER) {
        b->shadow = g_malloc0(b->size + 16);
        b->cb_dirty = true;
    } else {
        b->pages.size = b->size;
        pages_ahead(xv, &b->pages, 2);
    }
    *out = b;
    return S_OK;
}

void x12_constants(void *xv, void *buffer, const void *data)
{
    MtlBuffer *b = buffer;

    (void)xv;
    b->from = data;
    b->cb_dirty = true;
}

void x12_constants_gone(void *buffer)
{
    ((MtlBuffer *)buffer)->from = NULL;
}

HRESULT x12_map(void *xv, void *res, D3D11_MAP how,
                D3D11_MAPPED_SUBRESOURCE *m)
{
    Mtl *x = xv;
    MtlObj *o = res;

    memset(m, 0, sizeof(*m));
    if (o->kind == MTL_BUFFER) {
        MtlBuffer *b = res;

        if (b->shadow) {
            b->from = NULL;
            b->cb_dirty = true;
            m->pData = b->shadow;
            return S_OK;
        }
        if (how == D3D11_MAP_WRITE_DISCARD || !b->pages.n) {
            pages_next(x, &b->pages);
        }
        if (!b->pages.n) {
            return E_OUTOFMEMORY;
        }
        b->pages.p[b->pages.cur].fence = pending(x);
        m->pData = b->pages.p[b->pages.cur].ptr;
        return S_OK;
    }
    if (o->kind == MTL_TEX) {
        MtlTex *t = res;
        unsigned w = t->desc.Width, h = t->desc.Height, y, i;

        m->RowPitch = t->row;
        if (how != D3D11_MAP_READ) {
            m->pData = t->shadow;
            return m->pData ? S_OK : E_INVALIDARG;
        }
        if (!t->rb) {
            return E_INVALIDARG;
        }
        wait_for(x, t->rb_fence, W_READBACK);
        m->pData = t->mapped;
        if (t->pixel == PIXEL_DEPTH32F_S8) {
            /* a mapped D24S8 word: the stencil above the depth */
            for (y = 0; y < h; y++) {
                const uint8_t *s = t->mapped + (size_t)y * t->row;
                const uint8_t *st = t->mapped + t->stencil_at +
                                    (size_t)y * t->stencil_row;
                uint8_t *d = t->shadow + (size_t)y * t->row;

                for (i = 0; i < w; i++) {
                    float f;
                    uint32_t v;

                    memcpy(&f, s + (size_t)i * 4, 4);
                    f = f > 0.0f ? MIN(f, 1.0f) : 0.0f;
                    v = (uint32_t)((double)f * 16777215.0 + 0.5) |
                        (uint32_t)st[i] << 24;
                    memcpy(d + (size_t)i * 4, &v, 4);
                }
            }
            m->pData = t->shadow;
        }
        return S_OK;
    }
    return E_INVALIDARG;
}

/* --- Views, states, shaders ---------------------------------------------------- */

HRESULT x12_view(void *xv, int kind, void *texv, DXGI_FORMAT format,
                 void **out)
{
    Mtl *x = xv;
    MtlTex *t = texv;
    MtlView *v;
    id view = NULL;

    *out = NULL;
    if (kind == X12_SRV && format == X12_SRV_OPAQUE) {
        static const MtlSwizzle opaque = { 2, 3, 4, 1 };
        const MtlRange one = { 0, 1 };

        if (!x->mac_swizzle) {
            return E_FAIL; /* the front has another way */
        }
        view = ((id (*)(id, SEL, MtlUint, MtlUint, MtlRange, MtlRange,
                        MtlSwizzle))(void *)objc_msgSend)(
            t->tex, SL(newSwizzled), t->pixel, TEXTURE_2D, one, one, opaque);
    } else if (kind == X12_SRV &&
               format == DXGI_FORMAT_X24_TYPELESS_G8_UINT) {
        view = MSG1(id, MtlUint, t->tex, newView, PIXEL_X32_S8);
    }
    if (!view && (format == X12_SRV_OPAQUE ||
                  format == DXGI_FORMAT_X24_TYPELESS_G8_UINT)) {
        return E_FAIL;
    }
    v = mtl_obj(x, kind, sizeof(*v));
    v->tex = t;
    v->view = view;
    v->kind = format == DXGI_FORMAT_X24_TYPELESS_G8_UINT ? 3 : t->kind;
    v->format = format ? format : t->desc.Format;
    x12_addref(t);
    *out = v;
    return S_OK;
}

/* a target's blending in 31 bits: what does nothing is one thing */
static uint32_t blend_pack(const D3D11_RENDER_TARGET_BLEND_DESC *b)
{
    static const uint8_t factor[16] = {
        0, 0, 1, 2, 3, 4, 5, 8, 9, 6, 7, 10, 0, 0, 11, 12
    };
    uint32_t m = b->RenderTargetWriteMask;
    uint32_t mask = (m & 1) << 3 | (m & 2) << 1 | (m & 4) >> 1 | (m & 8) >> 3;

    if (!b->BlendEnable) {
        return mask;
    }
    return mask | 1u << 4 | (uint32_t)factor[b->SrcBlend & 15] << 5 |
           (uint32_t)factor[b->DestBlend & 15] << 9 |
           (uint32_t)(b->BlendOp - 1) << 13 |
           (uint32_t)factor[b->SrcBlendAlpha & 15] << 16 |
           (uint32_t)factor[b->DestBlendAlpha & 15] << 20 |
           (uint32_t)(b->BlendOpAlpha - 1) << 24;
}

static id depth_make(Mtl *x, const D3D11_DEPTH_STENCIL_DESC *d, bool stencil)
{
    id dd = class_new("MTLDepthStencilDescriptor"), state;
    unsigned i;

    SETU(dd, setCompare, d->DepthEnable ? d->DepthFunc - 1 : 7);
    MSG1(void, signed char, dd, setDepthWrite,
         d->DepthEnable && d->DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL);
    for (i = 0; stencil && i < 2; i++) {
        const D3D11_DEPTH_STENCILOP_DESC *f = i ? &d->BackFace
                                                : &d->FrontFace;
        id sd = class_new("MTLStencilDescriptor");

        SETU(sd, setStencilCompare, f->StencilFunc - 1);
        SETU(sd, setStencilFail, f->StencilFailOp - 1);
        SETU(sd, setDepthFail, f->StencilDepthFailOp - 1);
        SETU(sd, setStencilPass, f->StencilPassOp - 1);
        MSG1(void, uint32_t, sd, setReadMask, d->StencilReadMask);
        MSG1(void, uint32_t, sd, setWriteMask, d->StencilWriteMask);
        if (i) {
            MSG1(void, id, dd, setBack, sd);
        } else {
            MSG1(void, id, dd, setFront, sd);
        }
        MSG0(void, sd, release);
    }
    state = MSG1(id, id, x->dev, newDepthState, dd);
    MSG0(void, dd, release);
    return state;
}

static id sampler_make(Mtl *x, const D3D11_SAMPLER_DESC *d, unsigned border,
                       bool filter)
{
    static const uint8_t address[5] = {
        ADDRESS_REPEAT, ADDRESS_REPEAT, ADDRESS_MIRROR, ADDRESS_EDGE,
        ADDRESS_BORDER
    };
    id sd = class_new("MTLSamplerDescriptor"), state;

    SETU(sd, setMinFilter, filter && (d->Filter & 0x10));
    SETU(sd, setMagFilter, filter && (d->Filter & 4));
    SETU(sd, setMipFilter, filter && (d->Filter & 1) ? 2 : 1);
    SETU(sd, setAddressS, address[MIN((unsigned)d->AddressU, 4)]);
    SETU(sd, setAddressT, address[MIN((unsigned)d->AddressV, 4)]);
    SETU(sd, setAddressR, address[MIN((unsigned)d->AddressW, 4)]);
    if (d->AddressU == D3D11_TEXTURE_ADDRESS_BORDER ||
        d->AddressV == D3D11_TEXTURE_ADDRESS_BORDER ||
        d->AddressW == D3D11_TEXTURE_ADDRESS_BORDER) {
        SETU(sd, setBorder, border);
    }
    MSG1(void, float, sd, setLodMin, d->MinLOD);
    MSG1(void, float, sd, setLodMax, MIN(d->MaxLOD, 1000.0f));
    state = MSG1(id, id, x->dev, newSampler, sd);
    MSG0(void, sd, release);
    return state;
}

static void sampler_init(Mtl *x, MtlSampler *s, const D3D11_SAMPLER_DESC *d)
{
    const float *c = d->BorderColor;
    bool bordered = d->AddressU == D3D11_TEXTURE_ADDRESS_BORDER ||
                    d->AddressV == D3D11_TEXTURE_ADDRESS_BORDER ||
                    d->AddressW == D3D11_TEXTURE_ADDRESS_BORDER;
    unsigned border = BORDER_CLEAR, i;

    s->s.lod_bias = d->MipLODBias;
    if (bordered && c[0] == c[1] && c[1] == c[2] && c[3] == 1.0f &&
        (c[0] == 0.0f || c[0] == 1.0f)) {
        border = c[0] == 0.0f ? BORDER_BLACK : BORDER_WHITE;
    } else if (bordered && (c[0] != 0.0f || c[1] != 0.0f || c[2] != 0.0f ||
                            c[3] != 0.0f)) {
        s->s.border = 1; /* none of Metal's: the shader's (spv-air.h) */
        memcpy(s->s.colour, c, sizeof(s->s.colour));
    }
    for (i = 0; i < (s->s.border ? 2u : 1u); i++) {
        s->sampler[i] = sampler_make(x, d, i ? BORDER_WHITE : border, true);
        if (!x->filter32) {
            s->point[i] = sampler_make(x, d, i ? BORDER_WHITE : border,
                                       false);
        }
    }
}

HRESULT x12_state(void *xv, int kind, const void *desc, size_t size,
                  void **out)
{
    Mtl *x = xv;

    (void)size;
    switch (kind) {
    case X12_BLEND: {
        const D3D11_BLEND_DESC *d = desc;
        MtlBlend *b = mtl_obj(x, kind, sizeof(*b));

        b->packed[0] = blend_pack(&d->RenderTarget[0]);
        b->packed[1] = blend_pack(
            &d->RenderTarget[d->IndependentBlendEnable ? 1 : 0]);
        *out = b;
        break;
    }
    case X12_DEPTH: {
        const D3D11_DEPTH_STENCIL_DESC *d = desc;
        MtlDepth *s = mtl_obj(x, kind, sizeof(*s));

        s->no_stencil = depth_make(x, d, false);
        s->full = d->StencilEnable ? depth_make(x, d, true)
                                   : MSG0(id, s->no_stencil, retain);
        *out = s;
        break;
    }
    case X12_RASTER: {
        const D3D11_RASTERIZER_DESC *d = desc;
        MtlRaster *r = mtl_obj(x, kind, sizeof(*r));

        /* (a depth bias has no effect on a depth a shader gives, which
         * every one of the guest's does) */
        r->cull = d->CullMode - 1;
        r->winding = !!d->FrontCounterClockwise;
        r->scissor = !!d->ScissorEnable;
        *out = r;
        break;
    }
    default: {
        MtlSampler *s = mtl_obj(x, kind, sizeof(*s));

        sampler_init(x, s, desc);
        *out = s;
        break;
    }
    }
    return S_OK;
}

HRESULT x12_layout(void *xv, const D3D11_INPUT_ELEMENT_DESC *el, unsigned n,
                   void **out)
{
    MtlLayout *l = mtl_obj(xv, X12_LAYOUT, sizeof(*l));
    unsigned i;

    l->n = MIN(n, 16);
    for (i = 0; i < l->n; i++) {
        uint32_t f = 0;

        switch (el[i].Format) {
        case DXGI_FORMAT_R32G32_FLOAT: f = SPV_AIR_FMT_FLOAT | 1; break;
        case DXGI_FORMAT_R32G32B32_FLOAT: f = SPV_AIR_FMT_FLOAT | 2; break;
        case DXGI_FORMAT_R32G32B32A32_FLOAT: f = SPV_AIR_FMT_FLOAT | 3; break;
        case DXGI_FORMAT_B8G8R8A8_UNORM:
            f = SPV_AIR_FMT_UNORM8 | SPV_AIR_FMT_BGRA | 3;
            break;
        case DXGI_FORMAT_R8G8B8A8_UNORM: f = SPV_AIR_FMT_UNORM8 | 3; break;
        case DXGI_FORMAT_R16G16_SNORM: f = SPV_AIR_FMT_SNORM16 | 1; break;
        case DXGI_FORMAT_R16G16B16A16_SNORM:
            f = SPV_AIR_FMT_SNORM16 | 3;
            break;
        default: break; /* one float, or an integer */
        }
        l->slot[i] = el[i].SemanticIndex & 15;
        l->format[i] = f;
    }
    *out = l;
    return S_OK;
}

/* A shader here is its SPIR-V: Metal's function is made of it with the
 * pipeline states, on a worker. */
HRESULT x12_shader(void *xv, int stage, const void *bytes, size_t size,
                   void **out)
{
    MtlShader *s = mtl_obj(xv, X12_SHADER, sizeof(*s) + size);

    s->stage = stage;
    s->size = size;
    memcpy(s->words, bytes, size);
    s->hash = xxh3_64((const uint8_t *)s->words, size, 0) | 2;
    *out = s;
    return S_OK;
}

/* the front's translator: what it asks of the words, and themselves */
int x12_spv_to_dxil(const uint32_t *words, size_t num_words,
                    struct SpvDxbcResult *out)
{
    memset(out, 0, sizeof(*out));
    out->size = num_words * 4;
    out->bytes = malloc(out->size);
    if (!out->bytes) {
        return 0;
    }
    memcpy(out->bytes, words, out->size);
    spv_air_inputs(words, num_words, &out->input_mask, &out->input_int_mask);
    /* the block's size is the compiler's to say (shaders.c) */
    out->cb_mask = 1;
    return 1;
}

/* --- Functions and pipeline states, on any thread --------------------------------- */

static id function_make(Mtl *x, SpvAirResult *r)
{
    id data = dispatch_data_create(r->bytes, r->size, NULL, NULL);
    id error = NULL, library, name, fn = NULL;

    library = MSG2(id, id, id *, x->dev, newLibrary, data, &error);
    MSG0(void, data, release);
    if (library) {
        name = MSG1(id, const char *, (id)objc_getClass("NSString"), string,
                    SPV_AIR_NAME);
        fn = MSG1(id, id, library, newFunction, name);
        MSG0(void, library, release);
    }
    if (!fn) {
        error_report("nv2a: metal: a shader was refused: %s", why(error));
    }
    return fn;
}

static unsigned air_flags(void)
{
#if TARGET_OS_IPHONE
    return SPV_AIR_IOS;
#else
    return 0;
#endif
}

/* The vertex function of the two, retained; NULL: refused. points: of a
 * vertex shader with no geometry shader, whose vertices are points. */
static id vertex_get(Mtl *x, const MtlShader *vs, const MtlShader *gs,
                     bool points, unsigned *out_verts, unsigned *out_prim)
{
    uint64_t second = gs ? gs->hash : points;
    unsigned h = (unsigned)((vs->hash * 3 ^ second * 5) >> 20), i;
    MtlVertex *e = NULL;
    SpvAirResult r;
    id fn = NULL;

    for (i = 0; i < 64; i++) {
        MtlVertex *v = &x->vertices[(h + i) & (MTL_VERTICES - 1)];
        int state = retro_atomic_load_acquire_int(&v->state);

        if (state == MADE_NONE) {
            break; /* none is ever taken out: it is not further on */
        }
        if (state >= MADE && v->vs == vs->hash && v->gs == second) {
            *out_verts = v->out_verts;
            *out_prim = v->out_prim;
            return state == MADE ? MSG0(id, v->fn, retain) : NULL;
        }
    }
    if (spv_to_air_vertex(vs->words, vs->size / 4, gs ? gs->words : NULL,
                          gs ? gs->size / 4 : 0,
                          air_flags() | (points ? SPV_AIR_POINTS : 0), &r)) {
        fn = function_make(x, &r);
        free(r.bytes);
    } else {
        error_report("nv2a: metal: a vertex shader was not translated: %s",
                     r.error);
    }
    *out_verts = r.out_verts;
    *out_prim = r.out_prim;
    for (i = 0; i < 64; i++) {
        e = &x->vertices[(h + i) & (MTL_VERTICES - 1)];
        if (retro_atomic_load_relaxed_int(&e->state) == MADE_NONE &&
            retro_atomic_cas_int(&e->state, MADE_NONE, MADE_CLAIMED)) {
            e->vs = vs->hash;
            e->gs = second;
            e->out_verts = r.out_verts;
            e->out_prim = r.out_prim;
            e->fn = fn ? MSG0(id, fn, retain) : NULL;
            retro_atomic_store_release_int(&e->state,
                                           fn ? MADE : MADE_REFUSED);
            break;
        }
    }
    return fn;
}

static id fragment_get(Mtl *x, MtlShader *s, uint32_t *tex_mask,
                       uint8_t tex_kind[4])
{
    int state = retro_atomic_load_acquire_int(&s->state);
    SpvAirResult r;
    id fn = NULL;

    if (state >= MADE) {
        *tex_mask = s->tex_mask;
        memcpy(tex_kind, s->tex_kind, 4);
        return state == MADE ? MSG0(id, s->fn, retain) : NULL;
    }
    if (spv_to_air_fragment(s->words, s->size / 4, air_flags(), &r)) {
        fn = function_make(x, &r);
        free(r.bytes);
    } else {
        error_report("nv2a: metal: a pixel shader was not translated: %s",
                     r.error);
    }
    *tex_mask = r.tex_mask;
    memcpy(tex_kind, r.tex_kind, 4);
    /* two workers may be at it at once: the first keeps its own */
    if (retro_atomic_cas_int(&s->state, MADE_NONE, MADE_CLAIMED)) {
        s->tex_mask = r.tex_mask;
        memcpy(s->tex_kind, r.tex_kind, 4);
        s->fn = fn ? MSG0(id, fn, retain) : NULL;
        retro_atomic_store_release_int(&s->state, fn ? MADE : MADE_REFUSED);
    }
    return fn;
}

static void pipe_make(Mtl *x, MtlPipe *p, const MtlShader *vs,
                      const MtlShader *gs, MtlShader *ps)
{
    id pool = class_new("NSAutoreleasePool"), error = NULL, d, colors;
    id vfn, ffn = NULL, pso = NULL;
    unsigned i;

    if (x->slow_pso) {
        retro_sleep(x->slow_pso);
    }
    vfn = vertex_get(x, vs, gs, p->r.gs == 1, &p->out_verts, &p->out_prim);
    if (vfn) {
        ffn = fragment_get(x, ps, &p->tex_mask, p->tex_kind);
    }
    if (ffn) {
        d = class_new("MTLRenderPipelineDescriptor");
        MSG1(void, id, d, setVertexFunction, vfn);
        MSG1(void, id, d, setFragmentFunction, ffn);
        colors = MSG0(id, d, colorAttachments);
        for (i = 0; i < 2; i++) {
            uint32_t b = p->r.blend[i];
            unsigned pixel = i ? p->r.rt2 : p->r.rt;
            id c;

            if (!pixel) {
                break;
            }
            c = MSG1(id, MtlUint, colors, at, i);
            SETU(c, setPixelFormat, pixel);
            SETU(c, setWriteMask, b & 15);
            if (b >> 4 & 1) {
                MSG1(void, signed char, c, setBlending, 1);
                SETU(c, setSrcRGB, b >> 5 & 15);
                SETU(c, setDstRGB, b >> 9 & 15);
                SETU(c, setOpRGB, b >> 13 & 7);
                SETU(c, setSrcA, b >> 16 & 15);
                SETU(c, setDstA, b >> 20 & 15);
                SETU(c, setOpA, b >> 24 & 7);
            }
        }
        if (p->r.ds) {
            unsigned pixel = p->r.ds == 1 ? PIXEL_DEPTH16
                                          : PIXEL_DEPTH32F_S8;

            SETU(d, setDepthFormat, pixel);
            if (pixel == PIXEL_DEPTH32F_S8) {
                SETU(d, setStencilFormat, pixel);
            }
        }
        pso = MSG2(id, id, id *, x->dev, newPipeline, d, &error);
        if (!pso) {
            error_report("nv2a: metal: pipeline state refused: %s",
                         why(error));
        }
        MSG0(void, d, release);
    }
    obj_release(vfn);
    obj_release(ffn);
    MSG0(void, pool, drain);
    p->pso = pso;
    retro_atomic_store_release_int(&p->state, pso ? MADE : MADE_REFUSED);
}

/* --- The workers -------------------------------------------------------------------
 *
 * Jobs and results cross in two rings of slot numbers a worker, which the
 * GPU thread alone fills and empties, as the Direct3D 12 back's do. */

typedef struct MtlJob {
    Mtl *x;
    MtlPipe *pipe;
    MtlShader *vs, *gs, *ps; /* held */
    bool ahead, busy;        /* the GPU thread's */
} MtlJob;

typedef struct MtlWorker {
    retro_spsc_t in, out;
    retro_eventcount_t ec;
    unsigned load;           /* jobs it has; the GPU thread's */
} MtlWorker;

static MtlJob mtl_jobs[MTL_JOBS];
static MtlWorker mtl_workers[MTL_WORKERS];
static unsigned mtl_n_workers;
/* What waits in line for a state: the GPU thread is woken at each one made
 * (mtl_line set), or waits for one itself (mtl_made). */
static retro_atomic_int_t mtl_line;
static retro_eventcount_t mtl_made;

X12Waker x12_waker(void *xv)
{
    Mtl *x = xv;
    X12Waker w;

    w.wake = x->wake;
    w.arg = x->wake_arg;
    return w;
}

void x12_made(const X12Waker *w)
{
    retro_eventcount_notify(&mtl_made);
    /* pairs with late_draw's: this sees the flag, or that the result */
    retro_atomic_thread_fence_seq_cst();
    if (retro_atomic_load_relaxed_int(&mtl_line) && w->wake) {
        w->wake(w->arg);
    }
}

static void worker_fn(void *opaque)
{
    MtlWorker *w = opaque;

    for (;;) {
        uint32_t slot;
        MtlJob *job;
        X12Waker wake;
        int key = retro_eventcount_prepare_wait(&w->ec);

        if (retro_spsc_read_avail(&w->in) < sizeof(slot)) {
            retro_eventcount_commit_wait(&w->ec, key);
            continue;
        }
        retro_eventcount_cancel_wait(&w->ec);
        retro_spsc_read(&w->in, &slot, sizeof(slot));
        job = &mtl_jobs[slot % MTL_JOBS];
        /* the device may go once the job is out */
        wake = x12_waker(job->x);
        pipe_make(job->x, job->pipe, job->vs, job->gs, job->ps);
        retro_spsc_write(&w->out, &slot, sizeof(slot));
        x12_made(&wake);
    }
}

/* the workers, which stay for the next device */
static void workers_start(void)
{
    const char *set = getenv("XEMU_METAL_PSO_WORKERS"); /* a test's */
    unsigned cores = cpu_features_get_core_amount();
    /* the emulated CPU, its GPU's front and the frontend keep theirs */
    unsigned want = cores > 4 ? cores - 3 : 1;

    if (set && atoi(set) > 0) {
        want = (unsigned)atoi(set);
    }
    want = MIN(want, MTL_WORKERS);
    if (!mtl_n_workers && !retro_eventcount_init(&mtl_made)) {
        return;
    }
    while (mtl_n_workers < want) {
        MtlWorker *w = &mtl_workers[mtl_n_workers];
        sthread_t *thread;

        if (!retro_spsc_init(&w->in, MTL_JOBS * sizeof(uint32_t)) ||
            !retro_spsc_init(&w->out, MTL_JOBS * sizeof(uint32_t)) ||
            !retro_eventcount_init(&w->ec)) {
            return;
        }
        thread = sthread_create(worker_fn, w);
        if (!thread) {
            return;
        }
        sthread_detach(thread);
        mtl_n_workers++;
    }
}

/* what the workers finished; returns the jobs still out */
static unsigned jobs_land(Mtl *x)
{
    uint32_t slot;
    unsigned i, out = 0;

    for (i = 0; i < mtl_n_workers; i++) {
        MtlWorker *w = &mtl_workers[i];

        while (retro_spsc_read_avail(&w->out) >= sizeof(slot)) {
            MtlJob *job;

            retro_spsc_read(&w->out, &slot, sizeof(slot));
            w->load--;
            job = &mtl_jobs[slot % MTL_JOBS];
            st_ahead++;
            job->busy = false;
            x12_release(job->vs);
            if (job->gs) {
                x12_release(job->gs);
            }
            x12_release(job->ps);
        }
        out += w->load;
    }
    (void)x;
    return out;
}

static bool worker_idle(void)
{
    unsigned i = mtl_n_workers > 1 ? 1 : 0;

    for (; i < mtl_n_workers; i++) {
        if (!mtl_workers[i].load) {
            return true;
        }
    }
    return false;
}

/* The pipe to a worker, unless one has it. ahead: no draw waits for it, and
 * it goes to one that is idle; the first worker has only what a draw asked
 * for, unless there is no other. */
static bool pipe_send(Mtl *x, MtlPipe *p, MtlShader *vs, MtlShader *gs,
                      MtlShader *ps, bool ahead)
{
    unsigned i, best = ahead && mtl_n_workers > 1 ? 1 : 0;
    MtlJob *job = NULL;
    MtlWorker *w;
    uint32_t slot;

    if (retro_atomic_load_relaxed_int(&p->state) != MADE_NONE) {
        return true;
    }
    for (i = 0; i < MTL_JOBS && !job; i++) {
        if (!mtl_jobs[i].busy) {
            job = &mtl_jobs[i];
        }
    }
    if (!job || !mtl_n_workers) {
        return false; /* asked for again */
    }
    for (i = best; i < mtl_n_workers; i++) {
        if (mtl_workers[i].load < mtl_workers[best].load) {
            best = i;
        }
    }
    retro_atomic_store_relaxed_int(&p->state, MADE_CLAIMED);
    job->x = x;
    job->pipe = p;
    job->vs = vs;
    job->gs = gs;
    job->ps = ps;
    job->ahead = ahead;
    job->busy = true;
    x12_addref(vs);
    if (gs) {
        x12_addref(gs);
    }
    x12_addref(ps);
    slot = (uint32_t)(job - mtl_jobs);
    w = &mtl_workers[best];
    w->load++;
    retro_spsc_write(&w->in, &slot, sizeof(slot));
    retro_eventcount_notify(&w->ec);
    return true;
}

/* --- Pipeline states by what is in them -------------------------------------------- */

/* the one of this description, a new one if there was none; NULL: no room */
static MtlPipe *pipe_get(Mtl *x, const MtlRecipe *r, bool *fresh)
{
    uint64_t h = xxh3_64((const uint8_t *)r, sizeof(*r), 0);
    unsigned i = (unsigned)h & (MTL_PIPE_INDEX - 1);
    MtlPipe *p;

    *fresh = false;
    for (; x->pipe_index[i]; i = (i + 1) & (MTL_PIPE_INDEX - 1)) {
        p = &x->pipes[x->pipe_index[i] - 1];
        if (!memcmp(&p->r, r, sizeof(*r))) {
            return p;
        }
    }
    if (x->n_pipes == MTL_PIPES) {
        return NULL;
    }
    p = &x->pipes[x->n_pipes++];
    p->r = *r;
    x->pipe_index[i] = (uint16_t)x->n_pipes;
    *fresh = true;
    return p;
}

static void pipes_free(Mtl *x)
{
    unsigned i;

    for (i = 0; i < x->n_pipes; i++) {
        obj_release(x->pipes[i].pso);
    }
    memset(x->pipes, 0, MTL_PIPES * sizeof(*x->pipes));
    memset(x->pipe_index, 0, MTL_PIPE_INDEX * sizeof(*x->pipe_index));
    x->n_pipes = 0;
}

/* At a flip, when few places are left: over again, unless something still
 * names one */
static void pipes_over(Mtl *x)
{
    unsigned i;

    if (x->n_pipes < MTL_PIPES - MTL_PIPES_FLIP || x->late_r != x->late_w) {
        return;
    }
    run(x);
    while (jobs_land(x)) {
        int key = retro_eventcount_prepare_wait(&mtl_made);

        if (jobs_land(x)) {
            retro_eventcount_commit_wait(&mtl_made, key);
        } else {
            retro_eventcount_cancel_wait(&mtl_made);
        }
    }
    pipes_free(x);
    for (i = 0; i < x->n_set; i++) {
        x->set[i].made = x->set[i].cased = 0;
    }
    x->pipe = NULL;
}

static MtlPipe *pipe_drawn(Mtl *x, const MtlRecipe *r)
{
    bool fresh;
    MtlPipe *p = pipe_get(x, r, &fresh);

    if (p && !p->drawn) {
        p->drawn = true;
        if (retro_atomic_load_relaxed_int(&p->state) == MADE) {
            st_seeded += p->file;
            st_case_drawn += p->in_case;
        }
    }
    return p;
}

/* the bound state's, but for the shaders */
static void recipe_of(const Mtl *x, MtlRecipe *r)
{
    memset(r, 0, sizeof(*r));
    r->version = MTL_RECIPE_VERSION;
    r->rt = x->rt ? (uint8_t)x->rt->tex->pixel : 0;
    r->rt2 = x->rt && x->rt2 ? (uint8_t)x->rt2->tex->pixel : 0;
    /* (a depth format's number is more than a byte) */
    r->ds = !x->ds ? 0 : x->ds->tex->pixel == PIXEL_DEPTH16 ? 1 : 2;
    r->blend[0] = r->rt ? x->blend ? x->blend->packed[0] : 15 : 0;
    r->blend[1] = r->rt2 && x->blend ? x->blend->packed[1] : 0;
}

/* a vertex shader alone runs once for each vertex of a pass of the front's,
 * or for each corner of a point: those are strips of four */
static uint64_t second_of(const MtlShader *gs, unsigned topology)
{
    return gs ? gs->hash
              : topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
}

static MtlPipe *pipe_bound(Mtl *x)
{
    MtlRecipe r;

    if (x->pipe && !(x->dirty & D_PIPE)) {
        return x->pipe;
    }
    if (!x->vs || !x->ps) {
        return NULL;
    }
    recipe_of(x, &r);
    r.vs = x->vs->hash;
    r.gs = second_of(x->gs, x->topology);
    r.ps = x->ps->hash;
    x->pipe = pipe_drawn(x, &r);
    x->dirty &= ~(unsigned)D_PIPE;
    return x->pipe;
}

int x12_pso_ready(void *xv)
{
    Mtl *x = xv;
    MtlPipe *p = pipe_bound(x);

    if (!p || retro_atomic_load_acquire_int(&p->state) >= MADE ||
        !mtl_n_workers) {
        return 1;
    }
    jobs_land(x);
    pipe_send(x, p, x->vs, x->gs, x->ps, false);
    if (x->late_r != x->late_w) {
        late_run(x);
    }
    return 0;
}

/* none stands in for another here */
int x12_pso_near(void *xv)
{
    (void)xv;
    return 0;
}

void x12_left_out(void)
{
}

/* Shaders that are built. alone: a draw has no others to go with while its
 * pipeline state is made. */
void x12_shaders(void *xv, void *vs, void *gs, void *ps, int alone)
{
    Mtl *x = xv;
    MtlSet *a;
    unsigned i;

    for (i = 0; i < x->n_set; i++) {
        if (x->set[i].ps == ps && x->set[i].vs == vs && x->set[i].gs == gs) {
            x->set[i].alone |= !!alone;
            return;
        }
    }
    if (!vs || !ps || i == MTL_SETS) {
        return;
    }
    a = &x->set[x->n_set++];
    memset(a, 0, sizeof(*a));
    a->vs = vs;
    a->gs = gs;
    a->ps = ps;
    a->alone = !!alone;
    st_sets += a->alone;
    x12_addref(vs);
    x12_addref(ps);
    if (gs) {
        x12_addref(gs);
    }
}

static bool set_has(const MtlSet *a, const MtlRecipe *r)
{
    return r->vs == a->vs->hash && (a->gs ? r->gs == a->gs->hash
                                          : r->gs <= 1);
}

/* A pipeline state of the game's file whose shaders are there, to a worker:
 * those of shaders a draw cannot do without first. */
static bool file_step(Mtl *x)
{
    unsigned pass, i;

    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < x->n_set; i++) {
            MtlSet *a = &x->set[i];

            if (a->alone == !!pass) {
                continue;
            }
            for (; a->made < x->n_pipes; a->made++) {
                MtlPipe *p = &x->pipes[a->made];

                if (p->file && p->r.ps == a->ps->hash && set_has(a, &p->r) &&
                    retro_atomic_load_relaxed_int(&p->state) == MADE_NONE) {
                    a->made++;
                    return pipe_send(x, p, a->vs, a->gs, a->ps, true);
                }
            }
        }
    }
    return false;
}

/* One in case: new pixel shaders under a vertex shader the game draws with,
 * with the blending and the targets it had there */
static bool case_step(Mtl *x)
{
    unsigned looked = 0, sets = 0;

    while (looked < 2048 && sets < x->n_set) {
        MtlSet *a = &x->set[x->set_at % x->n_set];

        for (; a->alone && a->cased < x->n_pipes && looked < 2048;
             a->cased++, looked++) {
            const MtlPipe *from = &x->pipes[a->cased];
            MtlRecipe r = from->r;
            MtlPipe *p;
            bool fresh;

            if (from->in_case || !set_has(a, &r) ||
                x->n_pipes >= MTL_PIPES_FILE) {
                continue;
            }
            r.ps = a->ps->hash;
            p = pipe_get(x, &r, &fresh);
            if (fresh) {
                p->in_case = true;
                st_case++;
                a->cased++;
                return pipe_send(x, p, a->vs, a->gs, a->ps, true);
            }
        }
        if (looked < 2048) {
            x->set_at++;
            sets++;
        }
    }
    return false;
}

/* as it comes while the game loads, which is while it does not flip, and
 * seldom while it plays */
static bool case_due(Mtl *x)
{
    if (x->idle >= MTL_IDLE) {
        return true;
    }
    if (x->flips - x->case_flip < MTL_CASE_FLIPS) {
        return false;
    }
    x->case_flip = x->flips;
    return true;
}

static void ahead_step(Mtl *x)
{
    jobs_land(x);
    while (worker_idle() &&
           (file_step(x) || (case_due(x) && case_step(x)))) {
    }
}

void x12_ahead(void *xv)
{
    ((Mtl *)xv)->idle++; /* once a picture is asked for */
    if (worker_idle()) {
        ahead_step(xv);
    }
}

/* The game's pipeline states: read when its shaders' seed is, each made when
 * a worker has built its shaders */
void x12_seed_load(void *xv, int title)
{
    Mtl *x = xv;
    unsigned n = 0, i;
    MtlRecipe *file = title
        ? pgraph_seed_title_read(PGRAPH_SEED_METAL_PIPELINES,
                                 sizeof(MtlRecipe), &n)
        : pgraph_seed_read(PGRAPH_SEED_METAL_PIPELINES, sizeof(MtlRecipe),
                           &n);

    if (!file) {
        return;
    }
    for (i = 0; i < n && x->n_pipes < MTL_PIPES_FILE; i++) {
        bool fresh;
        MtlPipe *p;

        if (file[i].version != MTL_RECIPE_VERSION || file[i].zero) {
            continue;
        }
        p = pipe_get(x, &file[i], &fresh);
        p->file = true;
        p->in_case = false;
    }
    g_free(file);
    /* some may have been there for sets that were looked at */
    for (i = 0; i < x->n_set; i++) {
        x->set[i].made = 0;
    }
}

/* this session's into the game's seed file, before what the file had */
void x12_seed_write(void *xv)
{
    Mtl *x = xv;
    MtlRecipe *out;
    unsigned i, pass, n = 0, fresh = 0, had = 0;

    for (i = 0; i < x->n_pipes; i++) {
        fresh += x->pipes[i].drawn && !x->pipes[i].file;
        had += x->pipes[i].file;
    }
    if (!fresh) {
        return;
    }
    out = g_malloc_n(MTL_RECIPES, sizeof(*out));
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < x->n_pipes && n < MTL_RECIPES; i++) {
            const MtlPipe *p = &x->pipes[i];

            if (pass ? p->file && !p->drawn : p->drawn) {
                out[n++] = p->r;
            }
        }
    }
    pgraph_seed_write(PGRAPH_SEED_METAL_PIPELINES, sizeof(MtlRecipe), out, n);
    info_report("nv2a: metal: pipeline state seed: %u states (%u new), %u "
                "had", n, fresh, had);
    g_free(out);
}

/* --- Bound state ------------------------------------------------------------------- */

static void hold(void *slotv, void *o)
{
    void **slot = slotv;

    if (*slot == o) {
        return;
    }
    if (o) {
        x12_addref(o);
    }
    if (*slot) {
        x12_release(*slot);
    }
    *slot = o;
}

void x12_set(void *xv, int what, unsigned slot, unsigned n, void *const *o)
{
    Mtl *x = xv;
    unsigned i;

    switch (what) {
    case X12_SET_VS:
        x->front = NULL;
        hold(&x->vs, o[0]);
        x->dirty |= D_PIPE;
        break;
    case X12_SET_GS:
        hold(&x->gs, o[0]);
        x->dirty |= D_PIPE;
        break;
    case X12_SET_PS:
        hold(&x->ps, o[0]);
        x->dirty |= D_PIPE;
        break;
    case X12_SET_VS_CB:
    case X12_SET_PS_CB:
        if (slot == 0) {
            hold(&x->cbs[what == X12_SET_PS_CB], o[0]);
        }
        break;
    case X12_SET_SRV:
        for (i = 0; i < n && slot + i < 4; i++) {
            hold(&x->srvs[slot + i], o[i]);
        }
        break;
    case X12_SET_SAMPLER:
        for (i = 0; i < n && slot + i < 4; i++) {
            hold(&x->samplers[slot + i], o[i]);
        }
        break;
    case X12_SET_RASTER:
        hold(&x->raster, o[0]);
        break;
    case X12_SET_LAYOUT:
        hold(&x->layout, o[0]);
        break;
    case X12_SET_INDEX:
        hold(&x->ib, o[0]);
        break;
    default:
        break;
    }
}

void x12_viewport(void *xv, const D3D11_VIEWPORT *vp)
{
    Mtl *x = xv;

    x->vp.x = vp->TopLeftX;
    x->vp.y = vp->TopLeftY;
    x->vp.width = vp->Width;
    x->vp.height = vp->Height;
    x->vp.znear = vp->MinDepth;
    x->vp.zfar = vp->MaxDepth;
}

void x12_scissor(void *xv, const D3D11_RECT *rc)
{
    ((Mtl *)xv)->sc = *rc;
}

void x12_targets(void *xv, unsigned n, void *const *rtv, void *dsv)
{
    Mtl *x = xv;

    if (x->draws >= MTL_EARLY_SWITCH && !x->q_on && x->late_r == x->late_w &&
        x->submitted - completed(x) <= 1) {
        st_early++;
        submit(x);
    }
    hold(&x->rt, n && rtv ? rtv[0] : NULL);
    hold(&x->rt2, n > 1 && rtv ? rtv[1] : NULL);
    hold(&x->ds, dsv);
    x->dirty |= D_PIPE;
}

void x12_depth_state(void *xv, void *state, unsigned ref)
{
    Mtl *x = xv;

    hold(&x->depth, state);
    x->ref = ref;
}

void x12_blend_state(void *xv, void *state, const float *factor)
{
    Mtl *x = xv;
    static const float one[4] = { 1, 1, 1, 1 };

    if ((void *)x->blend != state) {
        hold(&x->blend, state);
        x->dirty |= D_PIPE;
    }
    memcpy(x->factor, factor ? factor : one, sizeof(x->factor));
}

void x12_topology(void *xv, unsigned topology)
{
    Mtl *x = xv;

    if (x->topology != topology) {
        x->topology = topology;
        if (!x->gs) {
            x->dirty |= D_PIPE;
        }
    }
}

void x12_vertex_buffer(void *xv, unsigned slot, void *buffer,
                       unsigned stride, unsigned offset)
{
    Mtl *x = xv;

    if (slot < 16) {
        hold(&x->vb[slot], buffer);
        x->vb_stride[slot] = stride;
        x->vb_offset[slot] = offset;
    }
}

void x12_clear_state(void *xv)
{
    Mtl *x = xv;
    unsigned i;

    x->front = NULL;
    hold(&x->vs, NULL);
    hold(&x->gs, NULL);
    hold(&x->ps, NULL);
    hold(&x->cbs[0], NULL);
    hold(&x->cbs[1], NULL);
    hold(&x->ib, NULL);
    for (i = 0; i < 16; i++) {
        hold(&x->vb[i], NULL);
    }
    for (i = 0; i < 4; i++) {
        hold(&x->srvs[i], NULL);
        hold(&x->samplers[i], NULL);
    }
    hold(&x->rt, NULL);
    hold(&x->rt2, NULL);
    hold(&x->ds, NULL);
    hold(&x->blend, NULL);
    hold(&x->depth, NULL);
    hold(&x->raster, NULL);
    hold(&x->layout, NULL);
    x->dirty = D_ALL;
    x->pipe = NULL;
}

/* --- Draws, written down ------------------------------------------------------------- */

/* What the primitives of a topology are: where each begins after the one
 * before, and how many so many vertices make */
static void primitives(MtlDraw *d, unsigned topology, unsigned count)
{
    unsigned step = 1, verts = 3;

    switch (topology) {
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST: step = verts = 2; break;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP: verts = 2; break;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:
        d->flags |= SPV_AIR_DRAW_STRIP;
        break;
    /* four at a time: the geometry shaders that take those are a quad's
     * and a quad strip's, which has one at every other vertex */
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST_ADJ: step = verts = 4; break;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ: step = 2; verts = 4; break;
    default: step = 3; break;
    }
    d->step = step;
    d->prims = count < verts ? 0 : (count - verts) / step + 1;
}

/* the bound state's draw. instances: points, from start on. */
static void draw(Mtl *x, unsigned count, unsigned start, bool indexed,
                 int base, bool points)
{
    MtlDraw d, *op;
    MtlPipe *p = NULL;
    MtlLate *l = NULL;
    SpvAirAttr attr[16];
    unsigned i, tries, attrs = 0;
    bool late = x->front != NULL, whole;

    memset(&d, 0, sizeof(d));
    memset(attr, 0, sizeof(attr));
    if (!x->rt && !x->ds) {
        return;
    }
    if (!late) {
        p = pipe_bound(x);
        if (!p) {
            return;
        }
        if (retro_atomic_load_acquire_int(&p->state) < MADE) {
            if (mtl_n_workers) {
                pipe_send(x, p, x->vs, x->gs, x->ps, false);
                late = true;
            } else {
                /* where no worker could be started */
                int64_t from = cost_now();

                pipe_make(x, p, x->vs, x->gs, x->ps);
                st_at_draw++;
                pgraph_d3d11_cost(COST_PIPELINE, from);
            }
        }
        if (!late && retro_atomic_load_acquire_int(&p->state) != MADE) {
            return; /* refused, and said so */
        }
    }
    if (points) {
        d.step = 1;
        d.prims = count;
    } else if (x->gs || late) {
        primitives(&d, x->topology, count);
        d.count = count;
        if (!d.prims && x->topology != D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST) {
            return;
        }
    } else {
        d.count = count;
    }
    if (!late && !d.prims && !d.count) {
        return;
    }
    if (late && x->late_w - x->late_r == MTL_LATES) {
        st_waits[W_STATES]++;
        late_finish(x);
        run(x);
        late_run(x);
    }
    for (tries = 0; tries < 2; tries++) {
        /* (finding a page for the second may start the first's over) */
        for (i = 0; i < 2; i++) {
            d.cb[i] = x->front ? x->zero : cb_place(x, x->cbs[i],
                                                    &d.cb_at[i]);
        }
        if (x->front || !x->cbs[0] || !x->cbs[0]->cb ||
            x->cb_pages.p[x->cbs[0]->cb_page].gen == x->cbs[0]->cb_gen) {
            break;
        }
    }
    d.vb = x->zero;
    for (i = 0; x->layout && i < x->layout->n; i++) {
        unsigned slot = x->layout->slot[i];
        MtlBuffer *b = x->vb[slot];

        if (!b || !b->pages.n) {
            continue;
        }
        d.vb = b->pages.p[b->pages.cur].buf;
        b->pages.p[b->pages.cur].fence = pending(x);
        attr[slot].offset = x->vb_offset[slot] / 4;
        attr[slot].stride = x->vb_stride[slot] / 4;
        attr[slot].format = x->layout->format[i];
        attrs = MAX(attrs, slot + 1);
    }
    d.ib = x->zero;
    if (indexed && x->ib && x->ib->pages.n) {
        d.ib = x->ib->pages.p[x->ib->pages.cur].buf;
        x->ib->pages.p[x->ib->pages.cur].fence = pending(x);
        d.flags |= SPV_AIR_DRAW_INDEXED;
    }
    d.start = start;
    d.base = (uint32_t)base;
    d.attrs = attrs;
    d.pipe = late ? NULL : p;
    d.rt = x->rt ? x->rt->tex : NULL;
    d.rt2 = x->rt && x->rt2 ? x->rt2->tex : NULL;
    d.ds = x->ds ? x->ds->tex : NULL;
    d.depth = x->depth;
    d.raster = x->raster;
    if (d.rt) {
        d.rt->used = pending(x);
    }
    if (d.rt2) {
        d.rt2->used = pending(x);
    }
    if (d.ds) {
        d.ds->used = pending(x);
    }
    for (i = 0; i < 4; i++) {
        MtlView *v = x->srvs[i];

        /* a texture that is the target reads as none */
        if (v && v->tex != d.rt && v->tex != d.rt2) {
            d.srv[i] = v;
            v->tex->used = pending(x);
        }
        d.sampler[i] = x->samplers[i];
    }
    d.vp = x->vp;
    whole = x->raster && !x->raster->scissor;
    d.sc[0] = whole ? 0 : x->sc.left;
    d.sc[1] = whole ? 0 : x->sc.top;
    d.sc[2] = whole ? 16384 : x->sc.right;
    d.sc[3] = whole ? 16384 : x->sc.bottom;
    memcpy(d.factor, x->factor, sizeof(d.factor));
    d.ref = x->ref;
    record(x);
    if (late) {
        l = &x->late[x->late_w % MTL_LATES];
        memset(l, 0, sizeof(*l));
        recipe_of(x, &l->r);
        l->r.gs = points; /* late_front()'s, where there is a geometry one */
        l->front = x->front;
        if (l->front) {
            l->front->refs++;
        } else {
            l->r = p->r;
            hold(&l->vs, x->vs);
            hold(&l->gs, x->gs);
            hold(&l->ps, x->ps);
        }
        d.late = ++x->late_w;
        st_late++;
    }
    op = put(x, R_DRAW, sizeof(d) + attrs * sizeof(attr[0]));
    *op = d;
    memcpy(op + 1, attr, attrs * sizeof(attr[0]));
    x->draws++;
    st_draws++;
    if (l) {
        l->op = op;
        /* the flag, then the look: a state made in between is seen here,
         * or its worker sees the flag */
        retro_atomic_store_relaxed_int(&mtl_line, 1);
        retro_atomic_thread_fence_seq_cst();
        x12_behind(x);
    }
}

void x12_draw(void *xv, unsigned count, unsigned start, int indexed, int base)
{
    draw(xv, count, start, indexed != 0, base, false);
}

/* the front's points: an instance is one, four vertices its corners */
void x12_draw_instanced(void *xv, unsigned count, unsigned instances,
                        unsigned start_instance)
{
    (void)count;
    draw(xv, instances, start_instance, false, 0, true);
}

void x12_late_shaders(void *xv, X12Front *f)
{
    ((Mtl *)xv)->front = f;
}

/* The draw's shaders, if they are built by now. Its constants go where only
 * these do, as this may run while a page of the others' is being found.
 * 1, 0: not yet, -1: never. */
static int late_front(Mtl *x, MtlLate *l)
{
    X12Built b;
    unsigned i;
    int ret;

    memset(&b, 0, sizeof(b));
    ret = l->front->build(l->front, &b);
    if (ret <= 0) {
        return ret;
    }
    hold(&l->vs, b.vs);
    hold(&l->gs, b.gs);
    hold(&l->ps, b.ps);
    l->r.vs = l->vs->hash;
    l->r.gs = l->gs ? l->gs->hash : l->r.gs;
    l->r.ps = l->ps->hash;
    for (i = 0; i < 2; i++) {
        id buf = NULL;
        unsigned at = 0;
        uint8_t *to = b.cb_size[i] ? pages_alloc(x, &x->late_pages,
                                                 b.cb_size[i], &buf, &at)
                                   : NULL;

        l->op->cb[i] = to ? buf : x->zero;
        l->op->cb_at[i] = to ? at : 0;
        if (to) {
            memcpy(to, b.cb[i], b.cb_size[i]);
        }
    }
    l->front->refs--;
    l->front = NULL;
    return 1;
}

static void late_free(MtlLate *l)
{
    if (l->front) {
        l->front->refs--;
        l->front = NULL;
    }
    hold(&l->vs, NULL);
    hold(&l->gs, NULL);
    hold(&l->ps, NULL);
}

/* The late draws whose states have come are given them, in order, and run()
 * goes on with those. Whether none waits for a state. */
static bool late_run(Mtl *x)
{
    unsigned had = x->late_ok;

    if (x->running) {
        return false;
    }
    x->running = true;
    while (x->late_ok != x->late_w) {
        MtlLate *l = &x->late[x->late_ok % MTL_LATES];
        int front = l->front ? late_front(x, l) : 1;

        if (!front) {
            break;
        }
        if (front > 0) {
            bool fresh;
            MtlPipe *p = pipe_get(x, &l->r, &fresh);
            int state;

            state = !p ? MADE_REFUSED
                       : retro_atomic_load_acquire_int(&p->state);
            if (state < MADE) {
                pipe_send(x, p, l->vs, l->gs, l->ps, false);
                break;
            }
            if (p) {
                p->drawn = true;
            }
            l->op->pipe = state == MADE ? p : NULL;
        }
        x->late_ok++;
    }
    x->running = false;
    if (x->late_ok != had) {
        run(x);
    }
    if (x->late_ok == x->late_w && retro_atomic_load_relaxed_int(&mtl_line)) {
        retro_atomic_store_relaxed_int(&mtl_line, 0);
    }
    return x->late_ok == x->late_w;
}

/* until every late draw there is has its state: not a wait for the GPU, the
 * thread waits for the workers here */
static void late_finish(Mtl *x)
{
    while (x->late_ok != x->late_w && !x->running) {
        int key = retro_eventcount_prepare_wait(&mtl_made);

        jobs_land(x);
        if (late_run(x)) {
            retro_eventcount_cancel_wait(&mtl_made);
            break;
        }
        st_waits[W_STATES]++;
        retro_eventcount_commit_wait(&mtl_made, key);
    }
}

int x12_behind(void *xv)
{
    Mtl *x = xv;

    if (x->late_ok == x->late_w) {
        return 0;
    }
    jobs_land(x);
    return !late_run(x);
}

void x12_settle(void *xv)
{
    Mtl *x = xv;

    wait_for(x, pending(x), W_END);
}

void x12_clear_color(void *xv, void *rtv, const float *rgba)
{
    Mtl *x = xv;
    MtlClear *c;

    record(x);
    c = put(x, R_CLEAR_COLOR, sizeof(*c));
    memset(c, 0, sizeof(*c));
    c->tex = ((MtlView *)rtv)->tex;
    c->tex->used = pending(x);
    c->what = 1;
    memcpy(c->rgba, rgba, sizeof(c->rgba));
}

void x12_clear_depth(void *xv, void *dsv, unsigned flags, float depth,
                     unsigned stencil)
{
    Mtl *x = xv;
    MtlView *v = dsv;
    MtlClear *c;

    if (v->tex->pixel == PIXEL_DEPTH16) {
        flags &= ~(unsigned)D3D11_CLEAR_STENCIL;
    }
    if (!flags) {
        return;
    }
    record(x);
    c = put(x, R_CLEAR_DEPTH, sizeof(*c));
    memset(c, 0, sizeof(*c));
    c->tex = v->tex;
    c->tex->used = pending(x);
    c->what = flags & 3;
    c->depth = depth;
    c->stencil = stencil & 0xff;
}

/* --- Queries ------------------------------------------------------------------------- */

HRESULT x12_query(void *xv, void **out)
{
    *out = mtl_obj(xv, X12_QUERY, sizeof(MtlQuery));
    return S_OK;
}

void x12_query_begin(void *xv, void *qv)
{
    Mtl *x = xv;
    MtlQuery *q = qv;

    q->begun = true;
    q->ended = false;
    record(x);
    *(MtlQuery **)put(x, R_QUERY_BEGIN, sizeof(q)) = q;
}

void x12_query_end(void *xv, void *qv)
{
    Mtl *x = xv;
    MtlQuery *q = qv;

    if (q->begun && !q->ended) {
        q->ended = true;
        record(x);
        *(MtlQuery **)put(x, R_QUERY_END, sizeof(q)) = q;
        q->fence = pending(x);
    }
}

HRESULT x12_query_data(void *xv, void *qv, void *data)
{
    Mtl *x = xv;
    MtlQuery *q = qv;
    uint64_t sum = 0;
    unsigned i;

    if (!q->ended) {
        return S_FALSE;
    }
    if ((int)(q->fence - x->submitted) > 0) {
        submit(x); /* as asking does on Direct3D 11 */
    }
    if ((int)(completed(x) - q->fence) < 0) {
        x12_behind(x);
        return S_FALSE;
    }
    for (i = 0; i < q->n; i++) {
        sum += x->count[(q->first + i) & (MTL_COUNTS - 1)];
    }
    memcpy(data, &sum, 8);
    return S_OK;
}

/* --- Into Metal's encoders -------------------------------------------------------------- */

static void enc_end(Mtl *x)
{
    if (x->enc) {
        MSG0(void, x->enc, endEncoding);
        MSG0(void, x->enc, release);
        x->enc = NULL;
        x->enc_rt = x->enc_rt2 = x->enc_ds = NULL;
        x->blitting = false;
    }
}

static id enc_blit(Mtl *x)
{
    if (!x->blitting) {
        enc_end(x);
        if (!x->cb) {
            x->cb = buffer_new(x);
        }
        x->enc = MSG0(id, MSG0(id, x->cb, blitEncoder), retain);
        x->blitting = true;
    }
    return x->enc;
}

/* a place for the count of what is drawn next: one a pass */
static void count_on(Mtl *x)
{
    MtlQuery *q = x->q_on;
    unsigned at = x->count_w++;

    if (!q->n) {
        q->first = at;
    }
    q->n++;
    x->count[at & (MTL_COUNTS - 1)] = 0;
    MSG2(void, MtlUint, MtlUint, x->enc, visibilityMode, 2,
         (MtlUint)(at & (MTL_COUNTS - 1)) * 8);
}

static void enc_render(Mtl *x, MtlTex *rt, MtlTex *rt2, MtlTex *ds)
{
    MtlTex *const color[2] = { rt, rt2 };
    const MtlTex *any = rt ? rt : ds;
    id pd, a, colors;
    unsigned i;

    if (x->enc && !x->blitting && x->enc_rt == rt && x->enc_rt2 == rt2 &&
        x->enc_ds == ds && !(rt && rt->clear) && !(rt2 && rt2->clear) &&
        !(ds && ds->clear)) {
        return;
    }
    enc_end(x);
    if (!x->cb) {
        x->cb = buffer_new(x);
    }
    pd = class_new("MTLRenderPassDescriptor");
    colors = MSG0(id, pd, colorAttachments);
    for (i = 0; i < 2 && color[i]; i++) {
        a = MSG1(id, MtlUint, colors, at, i);
        MSG1(void, id, a, setTexture, color[i]->tex);
        SETU(a, setLoad, color[i]->clear ? LOAD_CLEAR : LOAD_KEEP);
        SETU(a, setStore, STORE_KEEP);
        if (color[i]->clear) {
            MtlColor c;

            c.red = color[i]->rgba[0];
            c.green = color[i]->rgba[1];
            c.blue = color[i]->rgba[2];
            c.alpha = color[i]->rgba[3];
            MSG1(void, MtlColor, a, setClearColor, c);
            color[i]->clear = 0;
        }
    }
    if (ds) {
        a = MSG0(id, pd, depthAttachment);
        MSG1(void, id, a, setTexture, ds->tex);
        SETU(a, setLoad, ds->clear & 1 ? LOAD_CLEAR : LOAD_KEEP);
        SETU(a, setStore, STORE_KEEP);
        MSG1(void, double, a, setClearDepth, ds->zclear);
        if (ds->pixel == PIXEL_DEPTH32F_S8) {
            a = MSG0(id, pd, stencilAttachment);
            MSG1(void, id, a, setTexture, ds->tex);
            SETU(a, setLoad, ds->clear & 2 ? LOAD_CLEAR : LOAD_KEEP);
            SETU(a, setStore, STORE_KEEP);
            MSG1(void, uint32_t, a, setClearStencil, ds->sclear);
        }
        ds->clear = 0;
    }
    MSG1(void, id, pd, setVisibility, x->counts);
    x->enc = MSG0(id, MSG1(id, id, x->cb, renderEncoder, pd), retain);
    MSG0(void, pd, release);
    x->enc_rt = rt;
    x->enc_rt2 = rt2;
    x->enc_ds = ds;
    x->enc_w = any->desc.Width;
    x->enc_h = any->desc.Height;
    memset(&x->b, 0, sizeof(x->b));
    x->b.cull = x->b.winding = ~0u;
    /* no draw of the front's is cut at the near or the far plane */
    SETU(x->enc, setClip, 1);
    st_passes++;
    if (x->q_on) {
        count_on(x);
    }
}

/* the clear a texture still has coming, before it is read */
static void clear_now(Mtl *x, MtlTex *t)
{
    if (t->clear) {
        bool depth = t->pixel == PIXEL_DEPTH16 ||
                     t->pixel == PIXEL_DEPTH32F_S8;

        enc_render(x, depth ? NULL : t, NULL, depth ? t : NULL);
        enc_end(x);
    }
}

static void bind_buffer(Mtl *x, bool vertex, unsigned slot, id buf,
                        uint32_t at)
{
    id *had = vertex ? &x->b.vbuf[slot] : &x->b.fbuf[slot];
    uint32_t *was = vertex ? &x->b.vat[slot] : &x->b.fat[slot];

    if (*had != buf) {
        if (vertex) {
            MSG3(void, id, MtlUint, MtlUint, x->enc, vertexBuffer, buf, at,
                 slot);
        } else {
            MSG3(void, id, MtlUint, MtlUint, x->enc, fragmentBuffer, buf, at,
                 slot);
        }
    } else if (*was != at) {
        if (vertex) {
            MSG2(void, MtlUint, MtlUint, x->enc, vertexOffset, at, slot);
        } else {
            MSG2(void, MtlUint, MtlUint, x->enc, fragmentOffset, at, slot);
        }
    }
    *had = buf;
    *was = at;
}

static void run_draw(Mtl *x, const MtlDraw *d)
{
    const MtlPipe *p = d->pipe;
    SpvAirDraw about;
    SpvAirSampling sampling[4];
    int32_t sc[4];
    id dss;
    unsigned i, count, prim;

    for (i = 0; i < 4; i++) {
        if (d->srv[i] && (p->tex_mask >> i & 1)) {
            clear_now(x, d->srv[i]->tex);
        }
    }
    enc_render(x, d->rt, d->rt2, d->ds);
    sc[0] = MAX(d->sc[0], 0);
    sc[1] = MAX(d->sc[1], 0);
    sc[2] = MIN(d->sc[2], (int32_t)x->enc_w);
    sc[3] = MIN(d->sc[3], (int32_t)x->enc_h);
    if (sc[2] <= sc[0] || sc[3] <= sc[1] || d->vp.width <= 0 ||
        d->vp.height <= 0) {
        return; /* nothing of it is seen */
    }
    if (memcmp(sc, x->b.sc, sizeof(sc))) {
        MtlScissor r;

        r.x = (MtlUint)sc[0];
        r.y = (MtlUint)sc[1];
        r.width = (MtlUint)(sc[2] - sc[0]);
        r.height = (MtlUint)(sc[3] - sc[1]);
        MSG1(void, MtlScissor, x->enc, setScissor, r);
        memcpy(x->b.sc, sc, sizeof(sc));
    }
    if (memcmp(&d->vp, &x->b.vp, sizeof(d->vp))) {
        MSG1(void, MtlViewport, x->enc, setViewport, d->vp);
        x->b.vp = d->vp;
    }
    if (x->b.pso != p->pso) {
        MSG1(void, id, x->enc, setPipeline, p->pso);
        x->b.pso = p->pso;
    }
    dss = !d->ds || !d->depth ? x->dss_none
          : d->ds->pixel == PIXEL_DEPTH32F_S8 ? d->depth->full
                                              : d->depth->no_stencil;
    if (x->b.dss != dss) {
        MSG1(void, id, x->enc, setDepthState, dss);
        x->b.dss = dss;
    }
    if (!x->b.has_ref || x->b.ref != d->ref) {
        MSG1(void, uint32_t, x->enc, setStencilRef, d->ref);
        x->b.ref = d->ref;
        x->b.has_ref = true;
    }
    if (!x->b.has_factor ||
        memcmp(x->b.factor, d->factor, sizeof(d->factor))) {
        ((void (*)(id, SEL, float, float, float, float))(void *)objc_msgSend)(
            x->enc, SL(setBlendColor), d->factor[0], d->factor[1],
            d->factor[2], d->factor[3]);
        memcpy(x->b.factor, d->factor, sizeof(d->factor));
        x->b.has_factor = true;
    }
    i = d->raster ? d->raster->cull : 0;
    if (x->b.cull != i) {
        SETU(x->enc, setCull, i);
        x->b.cull = i;
    }
    i = d->raster ? d->raster->winding : 0;
    if (x->b.winding != i) {
        SETU(x->enc, setWinding, i);
        x->b.winding = i;
    }
    bind_buffer(x, true, SPV_AIR_BUF_UNIFORMS, d->cb[0], d->cb_at[0]);
    bind_buffer(x, false, SPV_AIR_BUF_UNIFORMS, d->cb[1], d->cb_at[1]);
    memset(sampling, 0, sizeof(sampling));
    for (i = 0; i < 4; i++) {
        const MtlSampler *s = d->sampler[i] ? d->sampler[i] : x->none;
        const MtlView *v = d->srv[i];
        id tex, smp, white;
        bool plain;

        if (!(p->tex_mask >> i & 1)) {
            continue;
        }
        if (v && v->kind != p->tex_kind[i]) {
            v = NULL; /* of another shape than the shader's */
        }
        tex = !v ? x->dummy[p->tex_kind[i]] : v->view ? v->view : v->tex->tex;
        if (x->b.tex[i] != tex) {
            MSG2(void, id, MtlUint, x->enc, fragmentTexture, tex, i);
            x->b.tex[i] = tex;
        }
        if (p->tex_kind[i] == 3) {
            continue;
        }
        plain = !x->filter32 && v && v->tex->pixel == PIXEL_RGBA32F;
        smp = plain ? s->point[0] : s->sampler[0];
        white = !s->s.border ? smp : plain ? s->point[1] : s->sampler[1];
        if (x->b.smp[i] != smp) {
            MSG2(void, id, MtlUint, x->enc, fragmentSampler, smp, i);
            x->b.smp[i] = smp;
        }
        if (p->tex_kind[i] != 2 && x->b.white[i] != white) {
            MSG2(void, id, MtlUint, x->enc, fragmentSampler, white,
                 i + SPV_AIR_WHITE);
            x->b.white[i] = white;
        }
        sampling[i] = s->s;
    }
    if (p->tex_mask && (!x->b.has_sampling ||
                        memcmp(sampling, x->b.sampling, sizeof(sampling)))) {
        MSG3(void, const void *, MtlUint, MtlUint, x->enc, fragmentBytes,
             sampling, sizeof(sampling), SPV_AIR_BUF_SAMPLING);
        memcpy(x->b.sampling, sampling, sizeof(sampling));
        x->b.has_sampling = true;
    }
    st_kind[p->r.gs > 1 ? 0 : p->r.gs ? 1 : 2]++;
    if (!p->r.gs) {
        /* a pass of the front's: the vertex shader as it is */
        prim = PRIM_TRIANGLE;
        count = d->count;
    } else {
        prim = p->out_prim == 1 ? PRIM_POINT
             : p->out_prim == 2 ? PRIM_LINE : PRIM_TRIANGLE;
        count = d->prims * p->out_verts;
        bind_buffer(x, true, SPV_AIR_BUF_VERTICES, d->vb, 0);
        bind_buffer(x, true, SPV_AIR_BUF_INDICES, d->ib, 0);
        memset(&about, 0, sizeof(about));
        about.flags = d->flags;
        about.start = d->start;
        about.base_vertex = d->base;
        about.step = d->step;
        memcpy(about.attrs, d + 1, d->attrs * sizeof(about.attrs[0]));
        if (!x->b.has_draw || memcmp(&about, &x->b.draw, sizeof(about))) {
            MSG3(void, const void *, MtlUint, MtlUint, x->enc, vertexBytes,
                 &about, sizeof(about), SPV_AIR_BUF_DRAW);
            x->b.draw = about;
            x->b.has_draw = true;
        }
    }
    if (count) {
        MSG3(void, MtlUint, MtlUint, MtlUint, x->enc, draw, prim, 0, count);
    }
}

static void run_copy(Mtl *x, MtlTex *dst, MtlTex *src)
{
    MtlOrigin at = { 0, 0, 0 };
    MtlSize size;
    id enc;

    clear_now(x, src);
    dst->clear = 0; /* it is written whole */
    size.width = src->desc.Width;
    size.height = src->desc.Height;
    size.depth = 1;
    enc = enc_blit(x);
    if (dst->tex) {
        ((void (*)(id, SEL, id, MtlUint, MtlUint, MtlOrigin, MtlSize, id,
                   MtlUint, MtlUint, MtlOrigin))(void *)objc_msgSend)(
            enc, SL(textureToTexture), src->tex, 0, 0, at, size, dst->tex, 0,
            0, at);
        return;
    }
    ((void (*)(id, SEL, id, MtlUint, MtlUint, MtlOrigin, MtlSize, id,
               MtlUint, MtlUint, MtlUint, MtlUint))(void *)objc_msgSend)(
        enc, SL(textureToBuffer), src->tex, 0, 0, at, size, dst->rb, 0,
        dst->row, (MtlUint)dst->row * src->desc.Height,
        src->pixel == PIXEL_DEPTH32F_S8 ? OPTION_DEPTH : 0);
    if (src->pixel == PIXEL_DEPTH32F_S8) {
        ((void (*)(id, SEL, id, MtlUint, MtlUint, MtlOrigin, MtlSize, id,
                   MtlUint, MtlUint, MtlUint, MtlUint))(void *)objc_msgSend)(
            enc, SL(textureToBuffer), src->tex, 0, 0, at, size, dst->rb,
            dst->stencil_at, dst->stencil_row,
            (MtlUint)dst->stencil_row * src->desc.Height, OPTION_STENCIL);
    }
}

/* What is in the ring, up to a late draw that may not go yet. Whether there
 * was anything. */
static bool run(Mtl *x)
{
    unsigned from = x->r;
    id pool;

    if (x->in_run || x->r == x->w) {
        return false;
    }
    x->in_run = true;
    pool = class_new("NSAutoreleasePool");
    while (x->r != x->w) {
        uint64_t *w = &x->ring[x->r & (MTL_RING - 1)];
        unsigned op = (unsigned)(*w & 0xff), words = (unsigned)(*w >> 8);
        void *data = w + 1;

        if (op == R_DRAW) {
            const MtlDraw *d = data;

            if (d->late && (int)(x->late_ok - (unsigned)d->late) < 0) {
                break; /* it stays the next */
            }
            if (d->pipe) {
                run_draw(x, d);
            }
            if (d->late) {
                late_free(&x->late[x->late_r++ % MTL_LATES]);
            }
        } else if (op == R_CLOSE) {
            unsigned fence = (unsigned)*(uint64_t *)data;

            enc_end(x);
            if (x->cb) {
                buffer_send(x, x->cb, fence, true);
                x->cb = NULL;
            }
            x->closed = fence;
        } else if (op == R_CLEAR_COLOR || op == R_CLEAR_DEPTH) {
            const MtlClear *c = data;

            if (x->enc && (c->tex == x->enc_rt || c->tex == x->enc_rt2 ||
                           c->tex == x->enc_ds)) {
                enc_end(x);
            }
            c->tex->clear |= c->what;
            if (op == R_CLEAR_COLOR) {
                memcpy(c->tex->rgba, c->rgba, sizeof(c->rgba));
            } else {
                c->tex->zclear = c->what & 1 ? c->depth : c->tex->zclear;
                c->tex->sclear = c->what & 2 ? c->stencil : c->tex->sclear;
            }
        } else if (op == R_UPLOAD) {
            const MtlUpload *u = data;

            if (u->option) {
                clear_now(x, u->tex); /* the other plane's stays */
            }
            u->tex->clear = 0;
            encode_upload(enc_blit(x), u);
        } else if (op == R_COPY || op == R_READ) {
            MtlTex **both = data;

            run_copy(x, both[0], both[1]);
        } else if (op == R_QUERY_BEGIN) {
            x->q_on = *(MtlQuery **)data;
            x->q_on->n = 0;
            if (x->enc && !x->blitting) {
                count_on(x);
            }
        } else if (op == R_QUERY_END) {
            if (x->q_on == *(MtlQuery **)data) {
                x->q_on = NULL;
                if (x->enc && !x->blitting) {
                    MSG2(void, MtlUint, MtlUint, x->enc, visibilityMode, 0,
                         0);
                }
            }
        } else if (op == R_RELEASE) {
            MSG0(void, *(id *)data, release);
        } else if (op == R_FREE) {
            g_free(*(void **)data);
        } else if (op == R_FREE_TEX) {
            MtlTex *t = *(MtlTex **)data;

            if (x->enc && (t == x->enc_rt || t == x->enc_rt2 ||
                           t == x->enc_ds)) {
                enc_end(x);
            }
            if (!t->spared) {
                obj_release(t->tex);
            }
            obj_release(t->rb);
            g_free(t->shadow);
            g_free(t);
        }
        x->r += words;
    }
    MSG0(void, pool, drain);
    x->in_run = false;
    return x->r != from;
}

/* --- Flips ----------------------------------------------------------------------------- */

/* wake(arg), from another thread, when a held flip may go on */
void x12_flip_waker(void *xv, void (*wake)(void *), void *arg)
{
    Mtl *x = xv;

    x->wake = mtl_done.wake = wake;
    x->wake_arg = mtl_done.arg = arg;
}

/* This thread keeps to the GPU at the flip, where the guest waits anyway:
 * without it, it runs ahead until a ring is full, and stands still in the
 * middle of a frame. */
void x12_flip(void *xv)
{
    Mtl *x = xv;

    x->flip_fence[x->flips++ % ARRAY_SIZE(x->flip_fence)] = x->submitted;
    x->idle = 0;
    completed(x);
    pipes_over(x);
    ahead_step(x);
}

int x12_flip_ready(void *xv)
{
    Mtl *x = xv;
    unsigned value;

    x12_behind(x);
    if (x->flips <= MTL_FLIPS_AHEAD) {
        return 1;
    }
    value = x->flip_fence[x->flips % ARRAY_SIZE(x->flip_fence)];
    if ((int)(completed(x) - value) >= 0) {
        return 1;
    }
    /* to be woken, then the look again: what completes in between is seen
     * here, or its handler sees this */
    retro_atomic_store_relaxed_int(&mtl_done.held, 1);
    retro_atomic_thread_fence_seq_cst();
    if ((int)(completed(x) - value) < 0) {
        return 0;
    }
    retro_atomic_store_relaxed_int(&mtl_done.held, 0);
    return 1;
}

void x12_flip_hold(void *xv)
{
    (void)xv; /* x12_flip_ready() has seen to it */
}

/* --- The device -------------------------------------------------------------------------- */

void x12_addref(void *o)
{
    retro_atomic_fetch_add_int(&((MtlObj *)o)->refs, 1);
}

void x12_report(void)
{
    info_report("nv2a: metal: %u draws in %u passes and %u command buffers, "
                "%u of them early; waits for the GPU: %u to read back, %u "
                "for a page, %u for a command buffer, %u for the ring",
                st_draws, st_passes, st_submits, st_early,
                st_waits[W_READBACK], st_waits[W_PAGE], st_waits[W_BUFFERS],
                st_waits[W_RING]);
    info_report("nv2a: metal: of the draws %u with a geometry stage, %u of "
                "points, %u the renderer's own passes", st_kind[0],
                st_kind[1], st_kind[2]);
    info_report("nv2a: metal: pipeline states: %u made at a draw; %u made by "
                "the workers, %u drawn with from the game's seed", st_at_draw,
                st_ahead, st_seeded);
    info_report("nv2a: metal: pipeline states made in case: %u for %u "
                "shader sets, %u drawn with", st_case, st_sets,
                st_case_drawn);
    info_report("nv2a: metal: %u draws kept until their pipeline state came, "
                "%u waits for one to read back, 0 left out", st_late,
                st_waits[W_STATES]);
    info_report("nv2a: metal: textures: %u made, %u taken from those let go "
                "of", st_tex, st_tex_spare);
    memset(st_waits, 0, sizeof(st_waits));
    st_submits = st_early = st_at_draw = st_ahead = st_seeded = st_case = 0;
    st_case_drawn = st_late = st_tex = st_tex_spare = 0;
    st_passes = st_draws = 0;
    memset(st_kind, 0, sizeof(st_kind));
}

static void device_free(Mtl *x)
{
    unsigned i;

    x12_clear_state(x);
    wait_for(x, pending(x), W_END); /* late draws and all */
    /* the workers' jobs point into this device */
    while (jobs_land(x)) {
        int key = retro_eventcount_prepare_wait(&mtl_made);

        if (jobs_land(x)) {
            retro_eventcount_commit_wait(&mtl_made, key);
        } else {
            retro_eventcount_cancel_wait(&mtl_made);
        }
    }
    for (i = 0; i < x->n_set; i++) {
        x12_release(x->set[i].vs);
        if (x->set[i].gs) {
            x12_release(x->set[i].gs);
        }
        x12_release(x->set[i].ps);
    }
    while (x->n_spare) {
        spare_drop(x);
    }
    for (i = 0; i < x->n_parked; i++) {
        let_free(x, x->parked[i].t, R_FREE_TEX);
    }
    pages_free(x, &x->cb_pages);
    pages_free(x, &x->up_pages);
    pages_free(x, &x->late_pages);
    x12_release(x->none);
    x->n_parked = 0;
    wait_for(x, pending(x), W_END);
    /* a handler may still be on its way out of buffer_done() */
    while (retro_atomic_load_acquire_int(&mtl_done.out)) {
        int key = retro_eventcount_prepare_wait(&mtl_done.ec);

        if (retro_atomic_load_acquire_int(&mtl_done.out)) {
            retro_eventcount_commit_wait(&mtl_done.ec, key);
        } else {
            retro_eventcount_cancel_wait(&mtl_done.ec);
        }
    }
    pipes_free(x);
    for (i = 0; i < MTL_VERTICES; i++) {
        obj_release(x->vertices[i].fn);
    }
    for (i = 0; i < ARRAY_SIZE(x->dummy); i++) {
        obj_release(x->dummy[i]);
    }
    obj_release(x->dss_none);
    obj_release(x->zero);
    obj_release(x->counts);
    obj_release(x->queue);
    obj_release(x->dev);
    g_free(x->set);
    g_free(x->pipes);
    g_free(x->pipe_index);
    g_free(x->vertices);
    g_free(x->late);
    g_free(x->ring);
    g_free(x);
}

void x12_release(void *ov)
{
    MtlObj *o = ov;
    Mtl *x = o->x;

    if (retro_atomic_fetch_sub_int(&o->refs, 1) > 1) {
        return;
    }
    switch (o->kind) {
    case MTL_DEVICE:
        device_free((Mtl *)o);
        return;
    case MTL_TEX: {
        MtlTex *t = ov;

        if (t->frame) {
            /* the frontend may still be about to draw from it */
            if (x->n_parked < MTL_PARKED) {
                x->parked[x->n_parked].t = t;
                x->parked[x->n_parked++].at = x->flushes;
                return;
            }
        } else if (t->tex) {
            t->spared = spare_keep(x, t);
        }
        let_free(x, t, R_FREE_TEX);
        return;
    }
    case MTL_BUFFER: {
        MtlBuffer *b = ov;

        pages_free(x, &b->pages);
        g_free(b->shadow);
        g_free(b);
        return;
    }
    case X12_RTV:
    case X12_DSV:
    case X12_SRV: {
        MtlView *v = ov;
        MtlTex *t = v->tex;

        let_go(x, v->view);
        let_free(x, v, R_FREE);
        x12_release(t);
        return;
    }
    case X12_DEPTH:
        let_go(x, ((MtlDepth *)ov)->full);
        let_go(x, ((MtlDepth *)ov)->no_stencil);
        break;
    case X12_SAMPLER: {
        MtlSampler *s = ov;
        unsigned i;

        for (i = 0; i < 2; i++) {
            let_go(x, s->sampler[i]);
            let_go(x, s->point[i]);
        }
        break;
    }
    case X12_SHADER:
        obj_release(((MtlShader *)ov)->fn);
        g_free(ov);
        return;
    case X12_BLEND:
    case X12_LAYOUT:
        g_free(ov); /* a draw has what they say, not them */
        return;
    default:
        break;
    }
    let_free(x, ov, R_FREE);
}

void *x12_create(void *device, void *shared)
{
    XemuLibretroD3D11 *front = shared;
    const char *set;
    id pool, d;
    Mtl *x;
    unsigned i;

    selectors_init();
    if (!mtl_done.there) {
        if (!retro_eventcount_init(&mtl_done.ec)) {
            return NULL;
        }
        mtl_done.there = true;
    }
    pool = class_new("NSAutoreleasePool");
    x = g_malloc0(sizeof(*x));
    x->o.kind = MTL_DEVICE;
    retro_atomic_int_init(&x->o.refs, 2); /* the device and its context */
    x->o.x = x;
    x->shared = front;
    x->dev = MSG0(id, (id)device, retain);
    x->queue = MSG0(id, (id)front->queue, retain);
    d = x->dev;
    if (responds(d, SEL_supportsFamily)) {
        x->mac_swizzle =
            MSG1(signed char, long, d, supportsFamily, FAMILY_MAC2) ||
            MSG1(signed char, long, d, supportsFamily, FAMILY_APPLE2);
    }
#if TARGET_OS_IPHONE
    x->bc = responds(d, SEL_supportsBC) &&
            MSG0(signed char, d, supportsBC);
#else
    x->bc = !responds(d, SEL_supportsBC) || MSG0(signed char, d, supportsBC);
#endif
    /* asked where it can be; before that, Macs' GPUs do and others do not */
    x->filter32 = responds(d, SEL_supportsFilter32)
                      ? MSG0(signed char, d, supportsFilter32) != 0
                      : !TARGET_OS_IPHONE;
    x->ring = g_malloc0_n(MTL_RING, sizeof(*x->ring));
    memset(x->ring, 0xff, MTL_RING * sizeof(*x->ring)); /* there, not later */
    x->late = g_malloc0_n(MTL_LATES, sizeof(*x->late));
    x->pipes = g_malloc0_n(MTL_PIPES, sizeof(*x->pipes));
    x->pipe_index = g_malloc0_n(MTL_PIPE_INDEX, sizeof(*x->pipe_index));
    x->vertices = g_malloc0_n(MTL_VERTICES, sizeof(*x->vertices));
    x->set = g_malloc0_n(MTL_SETS, sizeof(*x->set));
    x->zero = make_buffer(x, 65536, true);
    x->counts = make_buffer(x, MTL_COUNTS * 8, true);
    if (!x->zero || !x->counts) {
        MSG0(void, pool, drain);
        return NULL; /* startup: what was made is the process's to lose */
    }
    memset(MSG0(void *, x->zero, contents), 0, 65536);
    x->count = MSG0(void *, x->counts, contents);
    memset(x->count, 0, MTL_COUNTS * 8);
    x->cb_pages.size = MTL_CB_PAGE;
    x->up_pages.size = MTL_UPLOAD_PAGE;
    x->late_pages.size = MTL_LATE_PAGE;
    /* tests': small pages, started over within a few draws; and a compiler
     * that takes its time */
    set = getenv("XEMU_METAL_CB_PAGE");
    if (set && atoi(set) >= 65536) {
        x->cb_pages.size = (size_t)atoi(set);
    }
    set = getenv("XEMU_METAL_SLOW_PSO");
    x->slow_pso = set ? (unsigned)atoi(set) : 0;
    pages_ahead(x, &x->cb_pages, 4);
    pages_ahead(x, &x->up_pages, 3);
    pages_ahead(x, &x->late_pages, 1);
    for (i = 0; i < ARRAY_SIZE(x->dummy); i++) {
        static const uint8_t type[4] = { TEXTURE_2D, TEXTURE_3D, TEXTURE_CUBE,
                                         TEXTURE_2D };
        unsigned slice;
        MtlTex t;

        x->dummy[i] = texture_make(x, i == 3 ? PIXEL_R8U : PIXEL_RGBA8,
                                   type[i], 1, 1, 1, 1, USAGE_READ);
        memset(&t, 0, sizeof(t));
        t.tex = x->dummy[i];
        t.pixel = i == 3 ? PIXEL_R8 : PIXEL_RGBA8;
        t.desc.Width = t.desc.Height = 1;
        for (slice = 0; t.tex && slice < (i == 2 ? 6u : 1u); slice++) {
            static const uint8_t none[4];

            upload(x, &t, slice, 0, none, 4, 4, UP_ROWS, true);
        }
    }
    {
        D3D11_DEPTH_STENCIL_DESC dd;

        memset(&dd, 0, sizeof(dd));
        x->dss_none = depth_make(x, &dd, false);
    }
    {
        D3D11_SAMPLER_DESC sd;

        memset(&sd, 0, sizeof(sd));
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        x->none = mtl_obj(x, X12_SAMPLER, sizeof(*x->none));
        sampler_init(x, x->none, &sd);
    }
    x->factor[0] = x->factor[1] = x->factor[2] = x->factor[3] = 1.0f;
    x->topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    x->dirty = D_ALL;
    workers_start();
    MSG0(void, pool, drain);
    return x;
}
