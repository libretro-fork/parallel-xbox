/*
 * Geforce NV2A PGRAPH Direct3D 12 renderer: the device under the front
 *
 * See back.h. Everything here is the GPU thread's, but for the making of
 * shaders and constant buffers, which a worker of the front's may do: those
 * touch no state of the device's.
 *
 * Commands go into one open list, submitted when the front flushes, reads
 * something back or asks for a query's count, and early while the GPU has
 * nothing to do. What a list refers to is kept until the queue's fence has
 * passed it: released objects wait in a ring, dynamic buffers take a new
 * page instead of being rewritten. Nothing is waited for but a read-back,
 * as on Direct3D 11.
 *
 * This thread calls no method of a command list, nor of the queue: the
 * runtime's and the driver's part of a draw is more than the rest of it. It
 * writes the commands down in a ring, and one other thread, the recorder,
 * makes the lists of them and gives them to the GPU (rec_run). Everything
 * else is this thread's: what the recorder uses of an object is in the
 * command, and the object is kept until the fence.
 *
 * No pipeline state is made on this thread. A draw without one is kept by
 * what it has bound (X12Late), with its place among the commands, and the
 * recorder stops there until a worker's state has come (late_run).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define COBJMACROS
#define X12_BACK
#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include <d3d12.h>
#include <retro_atomic.h>
#include <retro_spsc.h>
#include <rthreads/rthreads.h>
#include <rthreads/retro_eventcount.h>
#include "back.h"
#include "../d3d11/libretro_shared.h"
#include "names.h"
#include "../d3d11/cost.h"
#include "../d3d/spv-dxbc.h"
#include "../d3d/spv-dxil.h"
#include "hw/xbox/nv2a/pgraph/seed.h"
#include <encodings/xxh3.h>

static const GUID x12_IID_Resource = {
    0x696442be, 0xa72e, 0x4059,
    { 0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad }
};
static const GUID x12_IID_CommandQueue = {
    0x0ec870a6, 0x5d7e, 0x4c22,
    { 0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed }
};
static const GUID x12_IID_CommandAllocator = {
    0x6102dee4, 0xaf59, 0x4b09,
    { 0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24 }
};
static const GUID x12_IID_GraphicsCommandList = {
    0x5b160d0f, 0xac1b, 0x4185,
    { 0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55 }
};
static const GUID x12_IID_Fence = {
    0x0a753dcf, 0xc4d8, 0x4b91,
    { 0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76 }
};
static const GUID x12_IID_DescriptorHeap = {
    0x8efb471d, 0x616c, 0x4f49,
    { 0x90, 0xf7, 0x12, 0x7b, 0xb7, 0x63, 0xfa, 0x51 }
};
static const GUID x12_IID_RootSignature = {
    0xc54a6b66, 0x72df, 0x4ee8,
    { 0x8b, 0xe5, 0xa9, 0x46, 0xa1, 0x42, 0x92, 0x14 }
};
static const GUID x12_IID_PipelineState = {
    0x765a30f3, 0xf624, 0x4c6f,
    { 0xa8, 0x28, 0xac, 0xe9, 0x48, 0x62, 0x24, 0x45 }
};
static const GUID x12_IID_Heap = {
    0x6b3b2502, 0x6e51, 0x45b3,
    { 0x90, 0xee, 0x98, 0x84, 0x26, 0x5e, 0x8d, 0xf3 }
};
static const GUID x12_IID_QueryHeap = {
    0x0d9658ae, 0xed45, 0x469e,
    { 0xa6, 0x1d, 0x97, 0x0e, 0xc5, 0x83, 0xca, 0xb4 }
};

enum { X12_DEVICE = 0, X12_TEX = 1, X12_BUFFER = 2 };

#define X12_MAX_PAGES 16
/* a fight in Dead or Alive 3 goes through some 5 MB of constants a frame */
#define X12_CB_PAGE (4u << 20)
/* flips the draw thread may be ahead of the GPU by, as on the others */
#define X12_FLIPS_AHEAD 1
#define X12_UPLOAD_PAGE (8u << 20)
#define X12_LATE_PAGE (1u << 20)
#define X12_RETIRE 8192
#define X12_ALLOCATORS 32
#define X12_LISTS_AHEAD 4 /* made with the device */
/* the commands for the recorder: words, a power of two; the room any entry
 * of the front's may take; and after how many it is told, four times as many
 * while the GPU is given nothing (x12_hold) */
#define X12_RING (1u << 20)
#define X12_RING_ROOM 8192
#define X12_RING_TELL 4096
/* descriptors let go of, until the recorder is past them: all there are */
#define X12_LET_GO 4096
#define X12_PSOS 4096
#define X12_PSO_BUCKETS 1024
#define X12_SRV_TABLES 32768     /* of four, in the visible heap */
#define X12_SRV_SEGMENTS 16
#define X12_SRV_KNOWN 1024       /* a power of two */
#define X12_SAMPLER_TABLES 512
#define X12_QUERIES 256
#define X12_QUERY_SLOTS 1024     /* the rest: continuations over a submit */
#define X12_PARKED 32
#define X12_SPARES 64
#define X12_SPARE_BYTES ((UINT64)512 << 20)
#define X12_RECIPES 4096
/* Made in case (case_step): shader sets, and the values of a field; and the
 * flips from one to the next while the game plays */
#define X12_CASE_FLIPS 32
#define X12_SETS 2048
#define X12_KNOWN (X12_RECIPES * 4) /* a power of two; half full at most */
#define X12_CULLS 3
#define X12_STENCILS 3
/* sampled textures lie in blocks of this many 64 KB units */
#define X12_BLOCKS 64
#define X12_BLOCK_UNITS 1024
#define X12_BLOCK_LARGEST (X12_BLOCK_UNITS / 4)
#define X12_PARK_SUBMITS 64
/* late draws there may be before the recorder is past them */
#define X12_LATES 512
/* draws after which a list goes to a GPU that is nearly through, as on
 * Vulkan (eager_submit_after_draw), and at a change of target */
#define X12_EARLY_DRAWS 128
#define X12_EARLY_SWITCH 64
#define X12_TIMES 64 /* lists whose time on the GPU is out */

typedef struct X12 X12;

typedef struct X12Obj {
    int kind;
    LONG refs;
    X12 *x;
    unsigned id;
} X12Obj;

typedef struct X12Tex {
    X12Obj o;
    D3D11_TEXTURE2D_DESC desc;
    unsigned depth;       /* a volume's slices, else 0 */
    ID3D12Resource *res;  /* NULL: staging */
    D3D12_RESOURCE_STATES state;
    uint32_t range;       /* where it lies in a block (block_take), or 0 */
    unsigned planes;
    bool frame;           /* handed to the frontend: left in rest */
    D3D12_RESOURCE_STATES rest;
    /* staging */
    ID3D12Resource *rb;   /* read: the planes as the GPU copies them out */
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[2];
    unsigned rb_fence;
    uint8_t *shadow;      /* written rows, or the planes merged for a read */
} X12Tex;

typedef struct X12Page {
    ID3D12Resource *res;
    uint8_t *ptr;
    UINT64 va;
    unsigned fence;
    unsigned gen; /* times it was started over */
} X12Page;

typedef struct X12Pages {
    X12Page p[X12_MAX_PAGES];
    unsigned n, cur;
    size_t size, at;
} X12Pages;

typedef struct X12Buffer {
    X12Obj o;
    unsigned bind;
    size_t size;
    X12Pages pages; /* vertices and indices: the buffer, a page at a time */
    /* constants: what the buffer holds, and where a draw last put it. The
     * pages constants go to are started over once the GPU has read them,
     * so a buffer that is not written again is put in a page again when
     * a draw finds its page started over */
    uint8_t *shadow;
    const uint8_t *from; /* the front's memory it is in instead */
    SpvReads reads;      /* ... and what of that a shader reads */
    UINT64 va;
    unsigned cb_page, cb_gen;
    bool cb_dirty;
} X12Buffer;

typedef struct X12View {
    X12Obj o;
    X12Tex *tex;
    unsigned index;
    DXGI_FORMAT format;
} X12View;

typedef struct X12StateObj {
    X12Obj o;
    unsigned index; /* a sampler's descriptor */
    union {
        D3D11_BLEND_DESC blend;
        D3D11_DEPTH_STENCIL_DESC depth;
        D3D11_RASTERIZER_DESC raster;
        D3D11_SAMPLER_DESC sampler;
    } d;
} X12StateObj;

typedef struct X12Layout {
    X12Obj o;
    unsigned n;
    D3D12_INPUT_ELEMENT_DESC el[16];
} X12Layout;

typedef struct X12Shader {
    X12Obj o;
    size_t size;
    uint64_t hash; /* of the bytes: the same in every session */
    bool used; /* in a pipeline state */
    /* ...that the driver has made: it has compiled this. Set by the
     * draw thread and by whichever worker warms it. */
    retro_atomic_int_t compiled;
    uint8_t bytes[1];
} X12Shader;

typedef struct X12Query {
    X12Obj o;
    unsigned slots[16], n;
    unsigned fence;
} X12Query;

typedef struct X12Heap {
    ID3D12DescriptorHeap *heap;
    SIZE_T cpu;
    UINT64 gpu;
    unsigned inc, count, nfree;
    unsigned *free;
} X12Heap;

typedef struct X12PsoKey {
    unsigned vs, gs, ps, blend, depth, raster, layout, topo, rt, ds, rt2;
} X12PsoKey;

/* A pipeline state by what is in it, not by the objects that were bound:
 * what makes it again in another session. No padding: compared, and kept
 * in the game's seed file, as bytes. */
typedef struct X12Recipe {
    uint64_t vs, gs, ps; /* X12Shader.hash */
    uint32_t version;    /* X12_RECIPE_VERSION: another's is not read */
    uint32_t topo, rt, rt2, ds;
    uint32_t coverage, independent;
    uint32_t blend[2][9];
    uint32_t depth[14];
    uint32_t raster[9];
    uint32_t n;
    uint32_t el[16][6];
    uint32_t zero;
} X12Recipe;
#define X12_RECIPE_VERSION 2

enum { SEEDED_IDLE, SEEDED_CLAIMED, SEEDED_MADE, SEEDED_REFUSED };
typedef struct X12Seeded {
    X12Recipe r;
    retro_atomic_int_t state;
    ID3D12PipelineState *pso; /* the maker's until SEEDED_MADE */
    bool in_case;             /* of no file: made by case_step */
} X12Seeded;

/* shaders there are */
typedef struct X12Set {
    X12Shader *vs, *gs, *ps; /* held */
    uint64_t id;             /* shaders_id */
    bool alone;              /* nothing stands in for them at a draw */
    unsigned made;           /* the seeded ones before were asked for */
    unsigned seeded, recipe; /* and these had their variations made */
} X12Set;

/* what a recipe's shaders go by in a search */
static uint64_t shaders_id(uint64_t vs, uint64_t gs, uint64_t ps)
{
    return (vs * 3 ^ gs * 5 ^ ps * 7) | 1;
}

typedef struct X12Pso {
    X12PsoKey key;
    ID3D12PipelineState *pso;
    int next;
    bool used;
} X12Pso;

/* A draw whose pipeline state a worker is making: all it needs but that */
typedef struct X12Late {
    X12PsoKey key;
    X12Recipe r;
    X12Shader *vs, *gs, *ps;  /* held */
    X12Front *front;          /* the shaders are to be asked for */
    X12View *rt, *rt2, *ds;   /* held */
    UINT64 cb[2], srv_table, sampler_table;
    D3D12_VERTEX_BUFFER_VIEW vb[16];
    D3D12_INDEX_BUFFER_VIEW ib;
    D3D12_VIEWPORT vp;
    D3D12_RECT sc;
    float factor[4];
    unsigned ref, topology;
    bool indexed;
    unsigned count, instances, start, start_instance;
    int base;
    ID3D12PipelineState *pso; /* once the recorder may go on; NULL: no draw */
} X12Late;

enum {
    D_TARGETS = 1, D_PSO = 2, D_CB = 4, D_SRV = 8, D_SAMPLER = 16,
    D_VIEWPORT = 32, D_SCISSOR = 64, D_FACTOR = 128, D_REF = 256,
    D_TOPOLOGY = 512, D_VB = 1024, D_IB = 2048, D_ALL = 4095
};

struct X12 {
    X12Obj o;
    ID3D12Device *dev;
    ID3D12CommandQueue *queue;
    bool open;      /* a list is, here: it closes at the next submit */
    unsigned draws; /* in it */
    /* Late draws: up to late_w there are, to late_ok the recorder may do
     * them, to late_done it has, and to late_r they are let go of here. */
    X12Late *late;
    unsigned late_w, late_r, late_ok;
    retro_atomic_int_t late_ready, late_done;
    bool running;
    /* The commands, from this thread to the recorder: words, rec_in and
     * rec_out counting them, cw those that rec_in is not told of yet. */
    uint32_t *ring;
    unsigned cw, cw_told, cw_done;
    retro_atomic_int_t rec_in, rec_out;
    retro_atomic_int_t rec_quit;
    retro_eventcount_t rec_ec;
    sthread_t *rec_thread; /* NULL: this thread does it, in rec_tell() */
    struct {
        X12Heap *h;
        unsigned index, at;
    } let_go[X12_LET_GO];
    unsigned let_go_r, let_go_w;
    bool gpu_upload; /* memory of the GPU's that the CPU writes */
    ID3D12Fence *fence;
    HANDLE event;
    ID3D12RootSignature *root;
    XemuLibretroD3D11 *shared;
    unsigned submitted, completed, flushes;
    /* the recorder's: a list goes with its allocator */
    struct {
        ID3D12CommandAllocator *a;
        ID3D12GraphicsCommandList *l;
        unsigned fence;
    } list[X12_ALLOCATORS];
    unsigned n_list, cur_list;
    bool list_open;
    HANDLE rec_event;
    struct {
        IUnknown *p;
        unsigned fence;
        uint32_t range;
    } retire[X12_RETIRE];
    unsigned retire_r, retire_w;
    struct {
        X12Tex *t;
        unsigned at;
    } parked[X12_PARKED];
    unsigned n_parked;
    X12Tex *frames[32];
    /* textures let go of, for the next of the same description */
    struct {
        ID3D12Resource *res;
        D3D12_RESOURCE_DESC desc;
        D3D12_RESOURCE_STATES state;
        uint32_t range;
        UINT64 bytes;
    } spare[X12_SPARES]; /* oldest first */
    unsigned n_spare;
    UINT64 spare_bytes;
    struct {
        ID3D12Heap *heap;
        uint32_t used[X12_BLOCK_UNITS / 32];
        unsigned units;
    } block[X12_BLOCKS];
    unsigned n_block;
    /* the next block, made by the worker while there is room in the last */
    retro_atomic_int_t block_state; /* BLOCK_* */
    ID3D12Heap *block_next;         /* the worker's until BLOCK_MADE */

    X12Heap rtv, dsv, srv, sampler;
    ID3D12DescriptorHeap *vis_srv, *vis_sampler;
    SIZE_T vis_srv_cpu, vis_sampler_cpu;
    UINT64 vis_srv_gpu, vis_sampler_gpu;
    unsigned srv_at, seg_fence[X12_SRV_SEGMENTS];
    /* tables that are still in the ring, by the views in them */
    struct {
        unsigned ids[4], at;
        bool used;
    } srv_known[X12_SRV_KNOWN];
    unsigned vb_top; /* slots there have been arrays in */
    struct {
        unsigned ids[4];
        bool used;
    } combos[X12_SAMPLER_TABLES];
    unsigned n_combos;
    unsigned null_srv, null_sampler;
    UINT64 srv_table, sampler_table;

    X12Pages cb_pages, up_pages, late_pages;
    X12Front *front; /* the bound shaders, not built */
    UINT64 zero_va;
    /* the stencil plane copies to and from buffers: not on vkd3d, where a
     * D24S8 surface then crosses to guest memory without its stencil */
    bool stencil_copies, probing;
    ID3D12Resource *zero;

    X12Pso psos[X12_PSOS];
    int pso_bucket[X12_PSO_BUCKETS], pso_free;
    ID3D12PipelineState *cur_pso, *list_pso;
    bool near_pso;     /* cur_pso is one like it, for one draw */
    unsigned slow_pso; /* ms, a test's: a driver that compiles that long */
    /* what the game's seed file has, made by the workers; and what this
     * session drew with, for the file */
    X12Seeded *seeded;
    retro_atomic_int_t n_seeded;
    X12Set *set;
    unsigned n_set, set_at, looked;
    int64_t flip_at;          /* when the game last flipped */
    unsigned case_flip;       /* and the flip case_step last went at */
    uint64_t *seeded_id, *recipe_id; /* shaders_id of each */
    uint64_t *known; /* hashes of the recipes there are, open addressing */
    uint32_t cull[X12_CULLS], stencil[X12_STENCILS][11];
    unsigned n_cull, n_stencil;
    X12Recipe *recipes;
    ID3D12PipelineState **recipe_pso; /* held */
    unsigned n_recipes;
    unsigned flip_fence[X12_FLIPS_AHEAD + 1], flips;
    HANDLE flip_event, flip_wait;
    void (*final)(void *); /* x12_hold() */
    void *final_arg;
    void (*flip_wake)(void *);
    void *flip_wake_arg;

    /* the time the GPU was at each list, for the log (cost.h) */
    ID3D12QueryHeap *theap;
    ID3D12Resource *tread;
    UINT64 tfreq;
    unsigned tfence[X12_TIMES], time_r, time_w;
    bool timed; /* the open list has a place */
    ID3D12QueryHeap *qheap;
    ID3D12Resource *qread;
    unsigned q_spare;
    X12Query *q_open;

    /* what the front has bound */
    unsigned dirty;
    X12Shader *vs, *gs, *ps;
    X12Buffer *cb[2], *ib, *vb[16];
    unsigned vb_stride[16], vb_offset[16];
    UINT64 cb_set[2];
    X12View *srvs[4], *rt, *rt2, *ds;
    X12StateObj *samplers[4], *blend, *depth, *raster;
    X12Layout *layout;
    unsigned topology, ref;
    float factor[4];
    D3D12_VIEWPORT vp;
    D3D12_RECT sc;
};

static LONG x12_ids;

static unsigned next_id(void)
{
    return (unsigned)InterlockedIncrement(&x12_ids);
}

static void *obj_new(X12 *x, int kind, size_t size)
{
    X12Obj *o = g_malloc0(size);

    o->kind = kind;
    o->refs = 1;
    o->x = x;
    o->id = next_id();
    return o;
}

/* --- The queue ------------------------------------------------------------ */

static bool late_run(X12 *x);

static unsigned completed(X12 *x)
{
    if (x->late_r != x->late_w) {
        late_run(x);
    }
    x->completed = (unsigned)ID3D12Fence_GetCompletedValue(x->fence);
    return x->completed;
}

/* the fence value the open list's work is done at */
static unsigned pending(X12 *x)
{
    return x->submitted + 1;
}

static void block_give(X12 *x, uint32_t range);

static void retire_drain(X12 *x)
{
    while (x->retire_r != x->retire_w &&
           (int)(x->completed - x->retire[x->retire_r % X12_RETIRE].fence) >=
               0) {
        unsigned i = x->retire_r++ % X12_RETIRE;
        IUnknown *p = x->retire[i].p;

        p->lpVtbl->Release(p);
        block_give(x, x->retire[i].range);
    }
}

static void submit(X12 *x);

/* What the recorder is told: a word with the command and how many words it
 * has, then what the method takes. */
enum {
    R_WRAP, R_OPEN, R_CLOSE, R_BARRIER, R_QUERY_BEGIN, R_QUERY_END, R_TIME,
    R_TIMES, R_COPY_TEXTURE, R_COPY, R_CLEAR_RT, R_CLEAR_DS, R_TARGETS, R_PSO,
    R_CB, R_TABLE, R_VIEWPORT, R_SCISSOR, R_FACTOR, R_REF, R_TOPOLOGY, R_VB,
    R_IB, R_DRAW, R_DRAW_INDEXED, R_LATE
};

typedef struct X12CopyTexture {
    D3D12_TEXTURE_COPY_LOCATION to, from;
} X12CopyTexture;

typedef struct X12ClearRt {
    D3D12_CPU_DESCRIPTOR_HANDLE rt;
    float rgba[4];
} X12ClearRt;

typedef struct X12ClearDs {
    D3D12_CPU_DESCRIPTOR_HANDLE ds;
    D3D12_CLEAR_FLAGS flags;
    float depth;
    UINT8 stencil;
} X12ClearDs;

typedef struct X12Targets {
    unsigned n;
    bool depth;
    D3D12_CPU_DESCRIPTOR_HANDLE rt[2], ds;
} X12Targets;

/* a root constant buffer's address, or a table */
typedef struct X12Root {
    UINT64 at;
    unsigned slot;
} X12Root;

/* of either kind of draw: base is an indexed one's */
typedef struct X12DrawArgs {
    unsigned count, instances, start, start_instance;
    int base;
} X12DrawArgs;

static bool rec_run(X12 *x);

/* Commands up to here to the recorder. What the CPU wrote for them, in
 * memory that is not cached, is out of its buffers before (the fence): the
 * thread that hands them to the GPU is another. */
static void rec_tell(X12 *x)
{
    if (x->cw_told == x->cw) {
        return;
    }
    x->cw_told = x->cw;
    retro_atomic_thread_fence_seq_cst();
    retro_atomic_store_release_int(&x->rec_in, (int)x->cw);
    if (x->rec_thread) {
        retro_eventcount_notify(&x->rec_ec);
    } else {
        rec_run(x);
    }
}

static void rec_wait(X12 *x, unsigned upto);

static void put(X12 *x, unsigned op, const void *data, size_t bytes)
{
    unsigned words = 1 + (unsigned)(bytes + 3) / 4;
    unsigned at = x->cw & (X12_RING - 1);

    if (at + words > X12_RING) {
        x->ring[at] = R_WRAP | (X12_RING - at) << 8;
        x->cw += X12_RING - at;
        at = 0;
    }
    x->ring[at] = op | words << 8;
    if (bytes) {
        memcpy(&x->ring[at + 1], data, bytes);
    }
    x->cw += words;
}

/* before a command, or a few that belong together */
static void record(X12 *x)
{
    if (x->cw - x->cw_told >= (x->final ? 4 : 1) * X12_RING_TELL) {
        rec_tell(x);
    }
    if (x->cw - x->cw_done > X12_RING - X12_RING_ROOM) {
        rec_wait(x, x->cw - (X12_RING - X12_RING_ROOM));
    }
}

/* What a session cost the draw thread, for the log when the device goes:
 * the times it stood still for the GPU, by what it needed (W_*), and the
 * pipeline states it made itself, apart by whether the driver had already
 * compiled their shaders. */
enum {
    W_RETIRE, W_RECORDER, W_PAGE, W_READBACK, W_SRV_TABLES,
    W_SAMPLER_TABLES, W_END, W_STATES, W_SITES
};
static unsigned st_waits[W_SITES], st_submits, st_pso_cold, st_pso_warm,
                st_pso_ahead, st_pso_seeded, st_case, st_sets,
                st_case_drawn, st_near, st_left_out, st_tex, st_tex_spare,
                st_tex_placed, st_blocks, st_late, st_early;
static retro_atomic_int_t st_recorder; /* ms it was at work for */

/* one more list and its allocator, for the recorder */
static bool list_make(X12 *x)
{
    ID3D12CommandAllocator *a = NULL;
    ID3D12GraphicsCommandList *l = NULL;

    if (FAILED(ID3D12Device_CreateCommandAllocator(
            x->dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &x12_IID_CommandAllocator,
            (void **)&a))) {
        return false;
    }
    if (FAILED(ID3D12Device_CreateCommandList(
            x->dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, NULL,
            &x12_IID_GraphicsCommandList, (void **)&l))) {
        ID3D12CommandAllocator_Release(a);
        return false;
    }
    ID3D12GraphicsCommandList_Close(l); /* as made it is open */
    x->list[x->n_list].a = a;
    x->list[x->n_list].l = l;
    x->list[x->n_list++].fence = 0;
    return true;
}

/* until every late draw there is may go to the recorder, and not a wait for
 * the GPU: the thread waits for the workers here */
static void late_finish(X12 *x);

static void wait_for(X12 *x, unsigned value, int site)
{
    int64_t from;

    if ((int)(value - x->submitted) > 0) {
        if (x->open) {
            submit(x);
        }
        value = x->submitted;
    }
    if ((int)(completed(x) - value) >= 0) {
        return;
    }
    st_waits[site]++;
    from = cost_now();
    late_finish(x);
    if (SUCCEEDED(ID3D12Fence_SetEventOnCompletion(x->fence, value,
                                                   x->event))) {
        WaitForSingleObject(x->event, 2000);
    }
    completed(x);
    pgraph_d3d11_cost(COST_GPU, from);
}

static void retire_range(X12 *x, void *p, uint32_t range)
{
    if (!p) {
        return;
    }
    if (x->retire_w - x->retire_r == X12_RETIRE) {
        wait_for(x, x->retire[x->retire_r % X12_RETIRE].fence, W_RETIRE);
        retire_drain(x);
    }
    x->retire[x->retire_w % X12_RETIRE].p = p;
    x->retire[x->retire_w % X12_RETIRE].range = range;
    x->retire[x->retire_w++ % X12_RETIRE].fence = pending(x);
}

static void retire(X12 *x, void *p)
{
    retire_range(x, p, 0);
}

static void transition(X12 *x, X12Tex *t, D3D12_RESOURCE_STATES state)
{
    D3D12_RESOURCE_BARRIER b;

    if (!t->res || t->state == state) {
        return;
    }
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = t->res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = t->state;
    b.Transition.StateAfter = state;
    record(x);
    put(x, R_BARRIER, &b, sizeof(b));
    t->state = state;
}

static void copy_texture(X12 *x, const D3D12_TEXTURE_COPY_LOCATION *to,
                         const D3D12_TEXTURE_COPY_LOCATION *from)
{
    X12CopyTexture c;

    c.to = *to;
    c.from = *from;
    record(x);
    put(x, R_COPY_TEXTURE, &c, sizeof(c));
}

static void query_segment_end(X12 *x, X12Query *q)
{
    unsigned slot = q->slots[q->n - 1];

    record(x);
    put(x, R_QUERY_END, &slot, sizeof(slot));
    q->fence = pending(x);
}

static void query_slot(X12 *x, X12Query *q)
{
    if (q->n < ARRAY_SIZE(q->slots)) {
        q->slots[q->n++] = X12_QUERIES +
                           x->q_spare++ % (X12_QUERY_SLOTS - X12_QUERIES);
    }
}

static void query_segment_begin(X12 *x, X12Query *q)
{
    record(x);
    put(x, R_QUERY_BEGIN, &q->slots[q->n - 1], sizeof(q->slots[0]));
}

static void list_open(X12 *x)
{
    X12Query *q = x->q_open;

    completed(x);
    record(x);
    put(x, R_OPEN, NULL, 0);
    x->open = true;
    x->draws = 0;
    x->dirty = D_ALL;
    x->list_pso = NULL;
    x->cb_set[0] = x->cb_set[1] = 0;
    x->timed = x->theap && x->time_w - x->time_r < X12_TIMES;
    if (x->timed) {
        unsigned at = x->time_w % X12_TIMES;

        put(x, R_TIME, &at, sizeof(at));
    }
    if (q) {
        query_slot(x, q);
        query_segment_begin(x, q);
    }
    retire_drain(x);
}

/* The open list to the GPU. The frontend's textures as it takes them, unless
 * more of the same is to follow. */
static void list_close(X12 *x, bool rest)
{
    unsigned i;

    if (x->q_open) {
        /* a query lies within one list: the rest of it in the next */
        query_segment_end(x, x->q_open);
    }
    for (i = 0; rest && i < ARRAY_SIZE(x->frames); i++) {
        if (x->frames[i]) {
            transition(x, x->frames[i], x->frames[i]->rest);
        }
    }
    if (x->timed) {
        unsigned at = x->time_w++ % X12_TIMES;

        put(x, R_TIMES, &at, sizeof(at));
        x->tfence[at] = pending(x);
    }
    x->submitted++;
    put(x, R_CLOSE, &x->submitted, sizeof(x->submitted));
    x->open = false;
}

static void submit(X12 *x)
{
    unsigned i;

    if (x->final) {
        void (*final)(void *) = x->final;

        x->final = NULL;
        final(x->final_arg);
    }
    st_submits++;
    list_close(x, true);
    if (x->shared) {
        retro_atomic_store_release_int(&x->shared->submitted,
                                       (int)x->submitted);
    }
    rec_tell(x);
    list_open(x);
    /* frame textures the front let go of, once the frontend has, too */
    for (i = 0; i < x->n_parked;) {
        if (x->flushes - x->parked[i].at >= X12_PARK_SUBMITS) {
            X12Tex *t = x->parked[i].t;

            retire(x, t->res);
            g_free(t);
            x->parked[i] = x->parked[--x->n_parked];
        } else {
            i++;
        }
    }
}

/* a list to a GPU that is through with all but the last it was given */
static void submit_early(X12 *x, unsigned draws)
{
    if (x->draws >= draws && !x->final && !x->q_open &&
        x->late_ok == x->late_w && x->submitted - completed(x) <= 1) {
        st_early++;
        submit(x);
    }
}

void x12_flush(void *xv)
{
    X12 *x = xv;

    x->flushes++;
    submit(x);
}

void x12_hold(void *xv, void (*final)(void *), void *arg)
{
    X12 *x = xv;

    x->final = final;
    x->final_arg = arg;
}

void x12_give(void *xv)
{
    X12 *x = xv;

    if (x->final || x->draws) {
        submit(x);
    }
}

/* The draw thread keeps to the GPU at the flip, where the guest waits
 * anyway: x12_flip() after a flip's frame is submitted, and no more is drawn
 * until x12_flip_ready(). Without it the thread runs ahead until a ring is
 * full, and stands still in the middle of a frame. */
static void CALLBACK flip_done(void *xv, BOOLEAN timed_out)
{
    X12 *x = xv;

    (void)timed_out;
    x->flip_wake(x->flip_wake_arg);
}

/* wake(arg), from another thread, when a held flip may go on */
void x12_flip_waker(void *xv, void (*wake)(void *), void *arg)
{
    X12 *x = xv;

    x->flip_wake = wake;
    x->flip_wake_arg = arg;
    x->flip_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (x->flip_event &&
        !RegisterWaitForSingleObject(&x->flip_wait, x->flip_event, flip_done,
                                     x, INFINITE, WT_EXECUTEINWAITTHREAD)) {
        x->flip_wait = NULL;
    }
}

/* The flip is held: the GPU wakes the thread, which sleeps until there is
 * something to do. Signalled at once if the GPU was there first. */
void x12_flip_hold(void *xv)
{
    X12 *x = xv;

    if (!x->flip_wait ||
        FAILED(ID3D12Fence_SetEventOnCompletion(
            x->fence, x->flip_fence[x->flips % ARRAY_SIZE(x->flip_fence)],
            x->flip_event))) {
        x->flips = 0; /* not held then */
    }
}

static void ahead_step(X12 *x);
static unsigned pso_land(X12 *x);

/* What waits in line for pipeline states goes on with those that have come.
 * Returns whether some still does. */
int x12_behind(void *xv)
{
    X12 *x = xv;

    if (x->late_r == x->late_w) {
        return 0;
    }
    pso_land(x);
    return !late_run(x);
}

static void times_read(X12 *x)
{
    uint64_t *t = NULL;
    D3D12_RANGE none = { 0, 0 };

    if (!x->theap || x->time_r == x->time_w ||
        (int)(completed(x) - x->tfence[x->time_r % X12_TIMES]) < 0 ||
        FAILED(ID3D12Resource_Map(x->tread, 0, NULL, (void **)&t))) {
        return;
    }
    while (x->time_r != x->time_w &&
           (int)(x->completed - x->tfence[x->time_r % X12_TIMES]) >= 0) {
        unsigned at = x->time_r++ % X12_TIMES * 2;

        if (t[at + 1] > t[at]) {
            pgraph_d3d11_frame_gpu((t[at + 1] - t[at]) * 1000000 /
                                  x->tfreq * 1000);
        }
    }
    ID3D12Resource_Unmap(x->tread, 0, &none);
}

void x12_flip(void *xv)
{
    X12 *x = xv;

    /* the last of the frame, which nothing may present for a while */
    x12_give(x);
    x->flip_fence[x->flips++ % ARRAY_SIZE(x->flip_fence)] = x->submitted;
    x->flip_at = cost_now();
    times_read(x);
    ahead_step(x);
}

int x12_flip_ready(void *xv)
{
    X12 *x = xv;

    x12_behind(x);
    return x->flips <= X12_FLIPS_AHEAD ||
           (int)(completed(x) -
                 x->flip_fence[x->flips % ARRAY_SIZE(x->flip_fence)]) >= 0;
}

/* --- Memory the GPU reads -------------------------------------------------- */

/* D3D12_HEAP_TYPE_GPU_UPLOAD and D3D12_FEATURE_D3D12_OPTIONS16, which
 * headers older than them lack: memory on the GPU that the CPU writes, where
 * the whole of it is in the CPU's reach (Resizable BAR) */
#define X12_HEAP_GPU_UPLOAD ((D3D12_HEAP_TYPE)5)
#define X12_FEATURE_OPTIONS16 ((D3D12_FEATURE)45)

static bool gpu_upload_there(X12 *x)
{
    struct {
        BOOL dynamic_depth_bias, gpu_upload;
    } o;
    const char *off = getenv("XEMU_D3D12_GPU_UPLOAD"); /* a test's: 0 */

    memset(&o, 0, sizeof(o));
    return !(off && !atoi(off)) &&
           SUCCEEDED(ID3D12Device_CheckFeatureSupport(
               x->dev, X12_FEATURE_OPTIONS16, &o, sizeof(o))) &&
           o.gpu_upload;
}

static ID3D12Resource *make_buffer(X12 *x, UINT64 size, D3D12_HEAP_TYPE heap,
                                   D3D12_RESOURCE_STATES state)
{
    D3D12_HEAP_PROPERTIES hp;
    D3D12_RESOURCE_DESC rd;
    ID3D12Resource *res = NULL;

    memset(&hp, 0, sizeof(hp));
    hp.Type = heap;
    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = size;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(ID3D12Device_CreateCommittedResource(
            x->dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, state, NULL,
            &x12_IID_Resource, (void **)&res))) {
        if (heap == X12_HEAP_GPU_UPLOAD) {
            return NULL; /* the other kind then */
        }
        error_report("nv2a: d3d12: no buffer of %u bytes", (unsigned)size);
        return NULL;
    }
    return res;
}

static bool page_make(X12 *x, X12Pages *pg, unsigned i)
{
    X12Page *p = &pg->p[i];

    /* Constants, vertices and indices are read by every draw, and written
     * only by the CPU: on the GPU's side of the bus. What textures are
     * copied from is read once. */
    p->res = x->gpu_upload && pg != &x->up_pages
                 ? make_buffer(x, pg->size, X12_HEAP_GPU_UPLOAD,
                               D3D12_RESOURCE_STATE_GENERIC_READ)
                 : NULL;
    if (!p->res) {
        p->res = make_buffer(x, pg->size, D3D12_HEAP_TYPE_UPLOAD,
                             D3D12_RESOURCE_STATE_GENERIC_READ);
    }
    if (!p->res || FAILED(ID3D12Resource_Map(p->res, 0, NULL,
                                             (void **)&p->ptr))) {
        return false;
    }
    p->va = ID3D12Resource_GetGPUVirtualAddress(p->res);
    p->fence = x->completed;
    return true;
}

/* a page the GPU is through with, or a new one */
static void pages_next(X12 *x, X12Pages *pg)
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
    if (pg->n < X12_MAX_PAGES && page_make(x, pg, pg->n)) {
        pg->cur = pg->n++;
        return;
    }
    if (pg->n > 1) {
        i = (pg->cur + 1) % pg->n;
        wait_for(x, pg->p[i].fence, W_PAGE);
        pg->cur = i;
        pg->p[i].gen++;
    }
}

/* the first pages now, not at the draws that fill the ones before */
static void pages_ahead(X12 *x, X12Pages *pg, unsigned n)
{
    while (pg->n < n && page_make(x, pg, pg->n)) {
        pg->n++;
    }
    pg->cur = 0;
    pg->at = 0;
}

static uint8_t *pages_alloc(X12 *x, X12Pages *pg, size_t size, size_t align,
                            ID3D12Resource **res, UINT64 *offset)
{
    X12Page *p;

    pg->at = (pg->at + align - 1) & ~(align - 1);
    if (!pg->n || pg->at + size > pg->size) {
        pages_next(x, pg);
    }
    if (!pg->n) {
        return NULL;
    }
    p = &pg->p[pg->cur];
    *res = p->res;
    *offset = pg->at;
    pg->at += size;
    return p->ptr + *offset;
}

static void pages_free(X12 *x, X12Pages *pg)
{
    unsigned i;

    for (i = 0; i < pg->n; i++) {
        retire(x, pg->p[i].res);
    }
    pg->n = 0;
}

/* Where the GPU reads a constant buffer for the draw being made: in the
 * page it was last put in while that page still holds it, else in the
 * current one, from what the buffer holds. The page is the GPU's until
 * the commands of this draw are through. */
static UINT64 cb_place(X12 *x, X12Buffer *b)
{
    X12Pages *pg = &x->cb_pages;

    if (!b || !b->shadow) {
        return x->zero_va;
    }
    if (b->cb_dirty || !b->va || b->cb_page >= pg->n ||
        pg->p[b->cb_page].gen != b->cb_gen) {
        ID3D12Resource *r;
        UINT64 offset;
        size_t size = (b->size + 255) & ~(size_t)255;
        uint8_t *to = pages_alloc(x, pg, size, 256, &r, &offset);

        if (!to) {
            return x->zero_va;
        }
        if (b->from) {
            spv_reads_copy(&b->reads, to, b->from);
        } else {
            memcpy(to, b->shadow, b->size);
        }
        b->cb_page = pg->cur;
        b->cb_gen = pg->p[pg->cur].gen;
        b->va = pg->p[pg->cur].va + offset;
        b->cb_dirty = false;
    }
    pg->p[b->cb_page].fence = pending(x);
    return b->va;
}

/* --- Descriptors ----------------------------------------------------------- */

static SIZE_T heap_cpu_start(ID3D12DescriptorHeap *h)
{
    /* the method returns its structure through a pointer, which the C
     * declarations of some headers do not say */
    D3D12_CPU_DESCRIPTOR_HANDLE v;

    ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *,
                                 D3D12_CPU_DESCRIPTOR_HANDLE *))(void *)
         h->lpVtbl->GetCPUDescriptorHandleForHeapStart)(h, &v);
    return v.ptr;
}

static UINT64 heap_gpu_start(ID3D12DescriptorHeap *h)
{
    D3D12_GPU_DESCRIPTOR_HANDLE v;

    ((void (STDMETHODCALLTYPE *)(ID3D12DescriptorHeap *,
                                 D3D12_GPU_DESCRIPTOR_HANDLE *))(void *)
         h->lpVtbl->GetGPUDescriptorHandleForHeapStart)(h, &v);
    return v.ptr;
}

static ID3D12DescriptorHeap *make_heap(X12 *x, D3D12_DESCRIPTOR_HEAP_TYPE type,
                                       unsigned count, bool visible)
{
    D3D12_DESCRIPTOR_HEAP_DESC hd;
    ID3D12DescriptorHeap *h = NULL;

    memset(&hd, 0, sizeof(hd));
    hd.Type = type;
    hd.NumDescriptors = count;
    hd.Flags = visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE
                       : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(ID3D12Device_CreateDescriptorHeap(
            x->dev, &hd, &x12_IID_DescriptorHeap, (void **)&h))) {
        error_report("nv2a: d3d12: no descriptor heap");
    }
    return h;
}

static void heap_init(X12 *x, X12Heap *h, D3D12_DESCRIPTOR_HEAP_TYPE type,
                      unsigned count)
{
    unsigned i;

    h->heap = make_heap(x, type, count, false);
    h->cpu = h->heap ? heap_cpu_start(h->heap) : 0;
    h->inc = ID3D12Device_GetDescriptorHandleIncrementSize(x->dev, type);
    h->count = count;
    h->free = g_malloc(sizeof(unsigned) * count);
    for (i = 0; i < count; i++) {
        h->free[i] = count - 1 - i;
    }
    h->nfree = count;
}

static D3D12_CPU_DESCRIPTOR_HANDLE heap_at(const X12Heap *h, unsigned i)
{
    D3D12_CPU_DESCRIPTOR_HANDLE v;

    v.ptr = h->cpu + (SIZE_T)i * h->inc;
    return v;
}

static unsigned heap_take(X12 *x, X12Heap *h)
{
    if (!h->nfree && x->let_go_r != x->let_go_w) {
        rec_tell(x);
        rec_wait(x, x->let_go[(x->let_go_w - 1) % X12_LET_GO].at);
    }
    while (x->let_go_r != x->let_go_w) {
        unsigned i = x->let_go_r % X12_LET_GO;

        if ((int)((unsigned)retro_atomic_load_acquire_int(&x->rec_out) -
                  x->let_go[i].at) < 0) {
            break;
        }
        x->let_go[i].h->free[x->let_go[i].h->nfree++] = x->let_go[i].index;
        x->let_go_r++;
    }
    return h->nfree ? h->free[--h->nfree] : 0;
}

/* --- The root signature ---------------------------------------------------- */

static void put32(uint8_t **p, uint32_t v)
{
    memcpy(*p, &v, 4);
    *p += 4;
}

/* b0 of the vertex stage, b0 of the pixel stage, t0 to t3 and s0 to s3:
 * what the front binds. Written as the container the device takes, so that
 * no serializer has to be found in a DLL. */
static ID3D12RootSignature *make_root(X12 *x)
{
    uint8_t blob[256], *p = blob, *rts;
    ID3D12RootSignature *root = NULL;
    uint32_t size;
    static const uint32_t params[4][2] = {
        { D3D12_ROOT_PARAMETER_TYPE_CBV, D3D12_SHADER_VISIBILITY_VERTEX },
        { D3D12_ROOT_PARAMETER_TYPE_CBV, D3D12_SHADER_VISIBILITY_PIXEL },
        { D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
          D3D12_SHADER_VISIBILITY_PIXEL },
        { D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
          D3D12_SHADER_VISIBILITY_PIXEL },
    };
    /* payload offsets within the part: header 24, parameters 4 x 12 */
    static const uint32_t payload[4] = { 72, 80, 88, 116 };
    unsigned i;

    memset(blob, 0, sizeof(blob));
    memcpy(p, "DXBC", 4);
    p += 20;
    put32(&p, 1);
    put32(&p, 0); /* the size, below */
    put32(&p, 1);
    put32(&p, 36);
    memcpy(p, "RTS0", 4);
    p += 4;
    put32(&p, 144);
    rts = p;
    put32(&p, 1);  /* version 1.0 */
    put32(&p, 4);
    put32(&p, 24);
    put32(&p, 0);
    put32(&p, 0);
    put32(&p, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT);
    for (i = 0; i < 4; i++) {
        put32(&p, params[i][0]);
        put32(&p, params[i][1]);
        put32(&p, payload[i]);
    }
    for (i = 0; i < 2; i++) {
        put32(&p, 0); /* b0 */
        put32(&p, 0);
    }
    for (i = 0; i < 2; i++) {
        put32(&p, 1);
        put32(&p, (uint32_t)(p - rts) + 4);
        put32(&p, i ? D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER
                    : D3D12_DESCRIPTOR_RANGE_TYPE_SRV);
        put32(&p, 4);
        put32(&p, 0);
        put32(&p, 0);
        put32(&p, 0);
    }
    size = (uint32_t)(p - blob);
    memcpy(blob + 24, &size, 4);
    spv_dxbc_checksum(blob + 20, size - 20, blob + 4);
    if (FAILED(ID3D12Device_CreateRootSignature(
            x->dev, 0, blob, size, &x12_IID_RootSignature,
            (void **)&root))) {
        error_report("nv2a: d3d12: root signature refused");
    }
    return root;
}

/* --- Textures -------------------------------------------------------------- */

static void tex_desc12(const X12Tex *t, D3D12_RESOURCE_DESC *rd)
{
    memset(rd, 0, sizeof(*rd));
    rd->Dimension = t->depth ? D3D12_RESOURCE_DIMENSION_TEXTURE3D
                             : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd->Width = t->desc.Width;
    rd->Height = t->desc.Height;
    rd->DepthOrArraySize = t->depth ? t->depth : t->desc.ArraySize;
    rd->MipLevels = t->desc.MipLevels;
    rd->Format = t->desc.Format;
    rd->SampleDesc.Count = 1;
    if (t->desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
        rd->Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    }
    if (t->desc.BindFlags & D3D11_BIND_DEPTH_STENCIL) {
        rd->Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    }
}

static uint8_t *upload_get(X12 *x, UINT64 size, ID3D12Resource **res,
                           UINT64 *offset)
{
    uint8_t *ptr = NULL;

    if (size <= X12_UPLOAD_PAGE) {
        return pages_alloc(x, &x->up_pages, (size_t)size, 512, res, offset);
    }
    /* larger than a page: a buffer for this once */
    *res = make_buffer(x, size, D3D12_HEAP_TYPE_UPLOAD,
                       D3D12_RESOURCE_STATE_GENERIC_READ);
    *offset = 0;
    if (!*res) {
        return NULL;
    }
    if (FAILED(ID3D12Resource_Map(*res, 0, NULL, (void **)&ptr))) {
        ptr = NULL;
    }
    retire(x, *res);
    return ptr;
}

enum { UP_ROWS, UP_DEPTH, UP_STENCIL };

/* rows into one subresource; or, of rows of D24S8 words, the depth or the
 * stencil into its plane */
static void upload(X12 *x, X12Tex *t, unsigned sub, const uint8_t *src,
                   unsigned pitch, unsigned slice_pitch, int mode)
{
    D3D12_RESOURCE_DESC rd;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
    D3D12_TEXTURE_COPY_LOCATION from, to;
    UINT rows = 0;
    UINT64 row_bytes = 0, total = 0, offset = 0;
    ID3D12Resource *res = NULL;
    uint8_t *dst;
    unsigned z, y, i;

    tex_desc12(t, &rd);
    ID3D12Device_GetCopyableFootprints(x->dev, &rd, sub, 1, 0, &fp, &rows,
                                       &row_bytes, &total);
    dst = upload_get(x, total, &res, &offset);
    if (!dst) {
        return;
    }
    for (z = 0; z < fp.Footprint.Depth; z++) {
        for (y = 0; y < rows; y++) {
            uint8_t *d = dst + ((size_t)z * rows + y) * fp.Footprint.RowPitch;
            const uint8_t *s = src + (size_t)z * slice_pitch +
                               (size_t)y * pitch;

            if (mode == UP_ROWS) {
                memcpy(d, s, MIN((size_t)row_bytes, pitch));
            } else if (mode == UP_STENCIL) {
                for (i = 0; i < fp.Footprint.Width; i++) {
                    d[i] = s[i * 4 + 3]; /* the stencil of a word */
                }
            } else {
                for (i = 0; i < fp.Footprint.Width; i++) {
                    uint32_t v;

                    memcpy(&v, s + (size_t)i * 4, 4);
                    v &= 0xffffffu;
                    memcpy(d + (size_t)i * 4, &v, 4);
                }
            }
        }
    }
    transition(x, t, D3D12_RESOURCE_STATE_COPY_DEST);
    fp.Offset = offset;
    memset(&from, 0, sizeof(from));
    from.pResource = res;
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint = fp;
    memset(&to, 0, sizeof(to));
    to.pResource = t->res;
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.SubresourceIndex = sub;
    copy_texture(x, &to, &from);
}

static unsigned texel_bytes(DXGI_FORMAT f);

/* --- Memory for sampled textures ---------------------------------------------
 *
 * A texture with memory of its own is a call to the system for it, at the
 * draw that first samples the texture, and a game that comes to a new place
 * makes hundreds within a few frames. They are placed in blocks instead,
 * which the worker makes ahead: 64 MB, in units of 64 KB, taken first fit
 * and given back once the GPU is through with the texture. */
enum { BLOCK_NONE, BLOCK_ASKED, BLOCK_MADE };

static ID3D12Heap *block_make(X12 *x)
{
    D3D12_HEAP_DESC hd;
    ID3D12Heap *heap = NULL;

    memset(&hd, 0, sizeof(hd));
    hd.SizeInBytes = (UINT64)X12_BLOCK_UNITS << 16;
    hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    hd.Alignment = 65536;
    hd.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
    if (FAILED(ID3D12Device_CreateHeap(x->dev, &hd, &x12_IID_Heap,
                                       (void **)&heap))) {
        heap = NULL;
    }
    return heap;
}

static void block_ask(X12 *x);

/* the block the worker made, if it has */
static bool block_land(X12 *x)
{
    ID3D12Heap *heap;

    if (retro_atomic_load_acquire_int(&x->block_state) != BLOCK_MADE) {
        return false;
    }
    heap = x->block_next;
    x->block_next = NULL;
    retro_atomic_store_relaxed_int(&x->block_state, BLOCK_NONE);
    if (!heap) {
        return false;
    }
    x->block[x->n_block].heap = heap;
    x->block[x->n_block].units = 0;
    memset(x->block[x->n_block++].used, 0, sizeof(x->block[0].used));
    st_blocks++;
    return true;
}

/* so many units in a row; (block << 24 | first << 12 | units) + 1, or 0 */
static uint32_t block_take(X12 *x, unsigned units)
{
    unsigned b, i, run;

    if (!units || units > X12_BLOCK_LARGEST) {
        return 0;
    }
    do {
        for (b = 0; b < x->n_block; b++) {
            uint32_t *used = x->block[b].used;

            if (X12_BLOCK_UNITS - x->block[b].units < units) {
                continue;
            }
            for (i = run = 0; i < X12_BLOCK_UNITS; i++) {
                if (!(i & 31) && used[i / 32] == 0xffffffffu) {
                    run = 0;
                    i += 31;
                    continue;
                }
                run = (used[i / 32] >> (i & 31) & 1) ? 0 : run + 1;
                if (run == units) {
                    unsigned first = i + 1 - units, k;

                    for (k = first; k <= i; k++) {
                        used[k / 32] |= 1u << (k & 31);
                    }
                    x->block[b].units += units;
                    if (b + 1 == x->n_block &&
                        x->block[b].units > X12_BLOCK_UNITS / 2) {
                        block_ask(x);
                    }
                    return ((uint32_t)b << 24 | first << 12 | units) + 1;
                }
            }
        }
    } while (block_land(x));
    block_ask(x);
    return 0;
}

static void block_give(X12 *x, uint32_t range)
{
    unsigned b, first, units, k;

    if (!range--) {
        return;
    }
    b = range >> 24;
    first = range >> 12 & 0xfff;
    units = range & 0xfff;
    for (k = first; k < first + units; k++) {
        x->block[b].used[k / 32] &= ~(1u << (k & 31));
    }
    x->block[b].units -= units;
}

/* the texture in a block: false when there is no room, or it is no kind of
 * texture that goes there, and it gets memory of its own */
static bool tex_place(X12 *x, X12Tex *t, const D3D12_RESOURCE_DESC *rd)
{
    D3D12_RESOURCE_ALLOCATION_INFO info;
    D3D12_RESOURCE_BARRIER b;

    if (rd->Flags) {
        return false;
    }
    /* the method returns its structure through a pointer (heap_cpu_start) */
    ((void (STDMETHODCALLTYPE *)(ID3D12Device *,
                                 D3D12_RESOURCE_ALLOCATION_INFO *, UINT, UINT,
                                 const D3D12_RESOURCE_DESC *))(void *)
         x->dev->lpVtbl->GetResourceAllocationInfo)(x->dev, &info, 0, 1, rd);
    if (info.Alignment > 65536 ||
        info.SizeInBytes > (UINT64)X12_BLOCK_LARGEST << 16) {
        return false;
    }
    t->range = block_take(x, (unsigned)((info.SizeInBytes + 65535) >> 16));
    if (!t->range) {
        return false;
    }
    if (FAILED(ID3D12Device_CreatePlacedResource(
            x->dev, x->block[(t->range - 1) >> 24].heap,
            (UINT64)((t->range - 1) >> 12 & 0xfff) << 16, rd, t->state, NULL,
            &x12_IID_Resource, (void **)&t->res))) {
        block_give(x, t->range);
        t->range = 0;
        t->res = NULL;
        return false;
    }
    /* another texture may have been there */
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    b.Aliasing.pResourceAfter = t->res;
    record(x);
    put(x, R_BARRIER, &b, sizeof(b));
    return true;
}

/* Making a texture takes the driver memory from the system, which it hands
 * over cleared: milliseconds for a target at a high internal resolution,
 * at the draw that needs it. One let go of is kept for the next of the same
 * description instead. The queue runs lists in order and the state comes
 * along, so it can be written at once, whatever the GPU still has to read
 * of what it held. */
static ID3D12Resource *spare_take(X12 *x, const D3D12_RESOURCE_DESC *rd,
                                  D3D12_RESOURCE_STATES *state,
                                  uint32_t *range)
{
    unsigned i;

    for (i = x->n_spare; i-- > 0;) {
        if (!memcmp(&x->spare[i].desc, rd, sizeof(*rd))) {
            ID3D12Resource *res = x->spare[i].res;

            *state = x->spare[i].state;
            *range = x->spare[i].range;
            x->spare_bytes -= x->spare[i].bytes;
            x->n_spare--;
            memmove(&x->spare[i], &x->spare[i + 1],
                    (x->n_spare - i) * sizeof(x->spare[0]));
            return res;
        }
    }
    return NULL;
}

static void spare_drop(X12 *x)
{
    retire_range(x, x->spare[0].res, x->spare[0].range);
    x->spare_bytes -= x->spare[0].bytes;
    x->n_spare--;
    memmove(&x->spare[0], &x->spare[1], x->n_spare * sizeof(x->spare[0]));
}

static void spare_keep(X12 *x, X12Tex *t)
{
    D3D12_RESOURCE_DESC rd;
    UINT64 bytes;

    if (!t->res) {
        return;
    }
    tex_desc12(t, &rd);
    /* whole levels, the smaller ones a third more */
    bytes = (UINT64)rd.Width * rd.Height * rd.DepthOrArraySize *
            texel_bytes(t->desc.Format);
    bytes += rd.MipLevels > 1 ? bytes / 3 : 0;
    while (x->n_spare && (x->n_spare == X12_SPARES ||
                          x->spare_bytes + bytes > X12_SPARE_BYTES)) {
        spare_drop(x);
    }
    if (bytes > X12_SPARE_BYTES) {
        retire_range(x, t->res, t->range);
        return;
    }
    x->spare[x->n_spare].res = t->res;
    x->spare[x->n_spare].desc = rd;
    x->spare[x->n_spare].state = t->state;
    x->spare[x->n_spare].range = t->range;
    x->spare[x->n_spare++].bytes = bytes;
    x->spare_bytes += bytes;
}

static unsigned texel_bytes(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_A8_UNORM:
        return 1;
    case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_R16_UNORM:
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_B4G4R4A4_UNORM:
        return 2;
    default:
        return 4;
    }
}

/* What a target is told it will be cleared to. A driver keeps its fast
 * clear, and the compressed depth that goes with it, for this value; a
 * target that names none is written pixel by pixel at each clear. Games
 * clear to the far depth and to black. */
static const D3D12_CLEAR_VALUE *clear_value(const D3D12_RESOURCE_DESC *rd,
                                            D3D12_CLEAR_VALUE *cv)
{
    memset(cv, 0, sizeof(*cv));
    if (rd->Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) {
        cv->Format = rd->Format == DXGI_FORMAT_R16_TYPELESS
                         ? DXGI_FORMAT_D16_UNORM
                         : DXGI_FORMAT_D24_UNORM_S8_UINT;
        cv->DepthStencil.Depth = 1.0f;
        return cv;
    }
    if (rd->Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) {
        cv->Format = rd->Format;
        return cv;
    }
    return NULL;
}

HRESULT x12_tex(void *xv, const D3D11_TEXTURE2D_DESC *desc, unsigned depth,
                const D3D11_SUBRESOURCE_DATA *init, void **out)
{
    X12 *x = xv;
    X12Tex *t = obj_new(x, X12_TEX, sizeof(*t));
    D3D12_RESOURCE_DESC rd;
    D3D12_HEAP_PROPERTIES hp;
    unsigned i, n;

    *out = NULL;
    t->desc = *desc;
    t->depth = depth;
    t->planes = desc->Format == DXGI_FORMAT_R24G8_TYPELESS ? 2 : 1;
    tex_desc12(t, &rd);
    if (desc->Usage == D3D11_USAGE_STAGING) {
        UINT64 total = 0;

        t->shadow = g_malloc0((size_t)desc->Width * desc->Height *
                              texel_bytes(desc->Format));
        if (desc->CPUAccessFlags & D3D11_CPU_ACCESS_READ) {
            rd.Flags = t->planes == 2 ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL
                                      : D3D12_RESOURCE_FLAG_NONE;
            ID3D12Device_GetCopyableFootprints(x->dev, &rd, 0, t->planes, 0,
                                               t->fp, NULL, NULL, &total);
            if (x->probing) {
                /* a layer that cannot copy the plane may write past it */
                total += 65536;
            }
            t->rb = make_buffer(x, total, D3D12_HEAP_TYPE_READBACK,
                                D3D12_RESOURCE_STATE_COPY_DEST);
            if (!t->rb) {
                g_free(t->shadow);
                g_free(t);
                return E_OUTOFMEMORY;
            }
        }
        *out = t;
        return S_OK;
    }
    memset(&hp, 0, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    t->state = (rd.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)
                   ? D3D12_RESOURCE_STATE_DEPTH_WRITE
                   : D3D12_RESOURCE_STATE_COPY_DEST;
    if (!(desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED)) {
        t->res = spare_take(x, &rd, &t->state, &t->range);
    }
    if (t->res) {
        st_tex_spare++;
        if (t->state == D3D12_RESOURCE_STATE_COPY_DEST) {
            /* a barrier between the copy it had and the one it gets */
            transition(x, t, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
    } else if (!(desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED) &&
               tex_place(x, t, &rd)) {
        st_tex_placed++;
    } else {
        D3D12_CLEAR_VALUE cv;

        st_tex++;
        if (FAILED(ID3D12Device_CreateCommittedResource(
                x->dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, t->state,
                clear_value(&rd, &cv),
                &x12_IID_Resource, (void **)&t->res))) {
            g_free(t);
            return E_FAIL;
        }
    }
    if (desc->MiscFlags & D3D11_RESOURCE_MISC_SHARED) {
        t->frame = true;
        /* the colour as the interface's required_state has it; an
         * upscaler's inputs for any stage to read */
        t->rest = (desc->BindFlags & D3D11_BIND_DEPTH_STENCIL)
                      ? X12_REST_DEPTH
                      : (desc->BindFlags & D3D11_BIND_RENDER_TARGET)
                            ? D3D12_RESOURCE_STATE_COPY_SOURCE
                            : X12_REST_READ;
        for (i = 0; i < ARRAY_SIZE(x->frames); i++) {
            if (!x->frames[i]) {
                x->frames[i] = t;
                break;
            }
        }
    }
    n = desc->MipLevels * (depth ? 1 : desc->ArraySize);
    for (i = 0; init && i < n; i++) {
        upload(x, t, i, init[i].pSysMem, init[i].SysMemPitch,
               init[i].SysMemSlicePitch, UP_ROWS);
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
    *desc = ((X12Tex *)tex)->desc;
    /* a copy made from this is not a frame for the frontend */
    desc->MiscFlags &= ~D3D11_RESOURCE_MISC_SHARED;
}

void *x12_tex_resource(void *tex)
{
    return ((X12Tex *)tex)->res;
}

void x12_update(void *xv, void *tex, const void *data, unsigned pitch)
{
    upload(xv, tex, 0, data, pitch, 0, UP_ROWS);
}

void x12_constants(void *xv, void *buffer, const void *data)
{
    X12 *x = xv;
    X12Buffer *b = buffer;

    b->from = data;
    b->cb_dirty = true;
    x->dirty |= D_CB;
}

void x12_constants_read(void *buffer, const SpvReads *reads)
{
    ((X12Buffer *)buffer)->reads = *reads;
}

/* still bound, it reads as it last did, or as nothing */
void x12_constants_gone(void *buffer)
{
    ((X12Buffer *)buffer)->from = NULL;
}

void x12_copy(void *xv, void *dstv, void *srcv)
{
    X12 *x = xv;
    X12Tex *dst = dstv, *src = srcv;
    unsigned p;

    if (!dst->res && src->res) {
        /* out to a staging texture's buffer, a plane at a time */
        transition(x, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        for (p = 0; dst->rb && p < dst->planes; p++) {
            if (p && !x->stencil_copies) {
                break;
            }
            D3D12_TEXTURE_COPY_LOCATION from, to;

            memset(&from, 0, sizeof(from));
            from.pResource = src->res;
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex = p;
            memset(&to, 0, sizeof(to));
            to.pResource = dst->rb;
            to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            to.PlacedFootprint = dst->fp[p];
            copy_texture(x, &to, &from);
        }
        dst->rb_fence = pending(x);
    } else if (dst->res && !src->res) {
        unsigned pitch = src->desc.Width * texel_bytes(src->desc.Format);

        if (dst->planes == 2) {
            upload(x, dst, 0, src->shadow, pitch, 0, UP_DEPTH);
            if (x->stencil_copies) {
                upload(x, dst, 1, src->shadow, pitch, 0, UP_STENCIL);
            }
        } else {
            upload(x, dst, 0, src->shadow, pitch, 0, UP_ROWS);
        }
    } else if (dst->res && src->res) {
        transition(x, src, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(x, dst, D3D12_RESOURCE_STATE_COPY_DEST);
        {
            ID3D12Resource *both[2];

            both[0] = dst->res;
            both[1] = src->res;
            record(x);
            put(x, R_COPY, both, sizeof(both));
        }
    }
}

/* --- Buffers --------------------------------------------------------------- */

HRESULT x12_buffer(void *xv, const D3D11_BUFFER_DESC *desc, void **out)
{
    X12Buffer *b = obj_new(xv, X12_BUFFER, sizeof(*b));

    b->bind = desc->BindFlags;
    b->size = desc->ByteWidth;
    b->pages.size = desc->ByteWidth;
    if (b->bind & D3D11_BIND_CONSTANT_BUFFER) {
        b->shadow = g_malloc0((b->size + 255) & ~(size_t)255);
    } else if (b->size >= 1u << 20) {
        pages_ahead(xv, &b->pages, 3);
    }
    *out = b;
    return S_OK;
}

HRESULT x12_map(void *xv, void *res, D3D11_MAP how,
                D3D11_MAPPED_SUBRESOURCE *m)
{
    X12 *x = xv;
    X12Obj *o = res;

    memset(m, 0, sizeof(*m));
    if (o->kind == X12_BUFFER) {
        X12Buffer *b = res;

        if (b->bind & D3D11_BIND_CONSTANT_BUFFER) {
            /* into a page at the draw that reads them (cb_place) */
            m->pData = b->shadow;
            b->from = NULL;
            b->cb_dirty = true;
            x->dirty |= D_CB;
            return S_OK;
        }
        if (how == D3D11_MAP_WRITE_DISCARD || !b->pages.n) {
            pages_next(x, &b->pages);
            x->dirty |= D_VB | D_IB;
        }
        if (!b->pages.n) {
            return E_OUTOFMEMORY;
        }
        m->pData = b->pages.p[b->pages.cur].ptr;
        return S_OK;
    }
    if (o->kind == X12_TEX) {
        X12Tex *t = res;
        unsigned bytes = texel_bytes(t->desc.Format);
        unsigned w = t->desc.Width, h = t->desc.Height, y, i;
        uint8_t *p = NULL;
        D3D12_RANGE none = { 0, 0 };

        m->pData = t->shadow;
        m->RowPitch = w * bytes;
        if (how != D3D11_MAP_READ || !t->rb) {
            return S_OK;
        }
        wait_for(x, t->rb_fence, W_READBACK);
        if (FAILED(ID3D12Resource_Map(t->rb, 0, NULL, (void **)&p))) {
            return E_FAIL;
        }
        for (y = 0; y < h; y++) {
            const uint8_t *s = p + t->fp[0].Offset +
                               (size_t)y * t->fp[0].Footprint.RowPitch;
            uint8_t *d = t->shadow + (size_t)y * w * bytes;

            memcpy(d, s, (size_t)w * bytes);
            if (t->planes == 2) {
                /* the stencil above the depth, a mapped D24S8 word */
                const uint8_t *st = p + t->fp[1].Offset +
                                    (size_t)y * t->fp[1].Footprint.RowPitch;

                for (i = 0; i < w; i++) {
                    d[i * 4 + 3] = x->stencil_copies ? st[i] : 0;
                }
            }
        }
        ID3D12Resource_Unmap(t->rb, 0, &none);
        return S_OK;
    }
    return E_INVALIDARG;
}

/* --- Views, states, shaders ------------------------------------------------- */

HRESULT x12_view(void *xv, int kind, void *texv, DXGI_FORMAT format,
                 void **out)
{
    X12 *x = xv;
    X12Tex *t = texv;
    X12View *v = obj_new(x, kind, sizeof(*v));

    v->tex = t;
    x12_addref(t);
    v->format = format ? format : t->desc.Format;
    if (kind == X12_RTV) {
        v->index = heap_take(x, &x->rtv);
        ID3D12Device_CreateRenderTargetView(x->dev, t->res, NULL,
                                            heap_at(&x->rtv, v->index));
    } else if (kind == X12_DSV) {
        D3D12_DEPTH_STENCIL_VIEW_DESC d;

        memset(&d, 0, sizeof(d));
        d.Format = format;
        d.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        v->index = heap_take(x, &x->dsv);
        ID3D12Device_CreateDepthStencilView(x->dev, t->res, &d,
                                            heap_at(&x->dsv, v->index));
    } else {
        D3D12_SHADER_RESOURCE_VIEW_DESC d;

        memset(&d, 0, sizeof(d));
        d.Format = format && format != X12_SRV_OPAQUE ? format
                                                      : t->desc.Format;
        d.Shader4ComponentMapping =
            format == X12_SRV_OPAQUE
                ? D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
                      0, 1, 2,
                      D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1)
                : D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (t->depth) {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            d.Texture3D.MipLevels = (UINT)-1;
        } else if (t->desc.MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE) {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            d.TextureCube.MipLevels = (UINT)-1;
        } else {
            d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            d.Texture2D.MipLevels = (UINT)-1;
            d.Texture2D.PlaneSlice = d.Format ==
                                     DXGI_FORMAT_X24_TYPELESS_G8_UINT;
        }
        v->index = heap_take(x, &x->srv);
        ID3D12Device_CreateShaderResourceView(x->dev, t->res, &d,
                                              heap_at(&x->srv, v->index));
    }
    *out = v;
    return S_OK;
}

HRESULT x12_state(void *xv, int kind, const void *desc, size_t size,
                  void **out)
{
    X12 *x = xv;
    X12StateObj *s = obj_new(x, kind, sizeof(*s));

    memcpy(&s->d, desc, MIN(size, sizeof(s->d)));
    if (kind == X12_SAMPLER) {
        D3D12_SAMPLER_DESC sd;

        /* one layout in both */
        memcpy(&sd, desc, sizeof(sd));
        s->index = heap_take(x, &x->sampler);
        ID3D12Device_CreateSampler(x->dev, &sd,
                                   heap_at(&x->sampler, s->index));
    }
    *out = s;
    return S_OK;
}

HRESULT x12_layout(void *xv, const D3D11_INPUT_ELEMENT_DESC *el, unsigned n,
                   void **out)
{
    X12Layout *l = obj_new(xv, X12_LAYOUT, sizeof(*l));
    unsigned i;

    l->n = MIN(n, 16);
    for (i = 0; i < l->n; i++) {
        l->el[i].SemanticName = "ATTR";
        l->el[i].SemanticIndex = el[i].SemanticIndex;
        l->el[i].Format = el[i].Format;
        l->el[i].InputSlot = el[i].InputSlot;
        l->el[i].AlignedByteOffset = el[i].AlignedByteOffset;
        l->el[i].InputSlotClass =
            (D3D12_INPUT_CLASSIFICATION)el[i].InputSlotClass;
        l->el[i].InstanceDataStepRate = el[i].InstanceDataStepRate;
    }
    *out = l;
    return S_OK;
}

HRESULT x12_shader(void *xv, int stage, const void *bytes, size_t size,
                   void **out)
{
    X12Shader *s = obj_new(xv, X12_SHADER, sizeof(*s) + size);

    (void)stage;
    s->size = size;
    memcpy(s->bytes, bytes, size);
    s->hash = xxh3_64(s->bytes, size, 0);
    *out = s;
    return S_OK;
}

int x12_spv_to_dxil(const uint32_t *words, size_t num_words,
                    struct SpvDxbcResult *out)
{
    SpvDxilResult r;
    int ok = spv_to_dxil(words, num_words, &r);

    memset(out, 0, sizeof(*out));
    out->bytes = r.bytes;
    out->size = r.size;
    memcpy(out->error, r.error, sizeof(out->error));
    out->input_mask = r.input_mask;
    out->input_int_mask = r.input_int_mask;
    out->tex_mask = r.tex_mask;
    out->cb_mask = r.cb_mask;
    memcpy(out->cb_bytes, r.cb_bytes,
           MIN(sizeof(out->cb_bytes), sizeof(r.cb_bytes)));
    return ok;
}

/* --- Pipeline states -------------------------------------------------------- */

static unsigned pso_hash(const X12PsoKey *k)
{
    const unsigned *w = (const unsigned *)k;
    unsigned h = 2166136261u, i;

    for (i = 0; i < sizeof(*k) / sizeof(unsigned); i++) {
        h = (h ^ w[i]) * 16777619u;
    }
    return (h ^ (h >> 15)) % X12_PSO_BUCKETS;
}

/* every pipeline state made with an object that is going */
static void pso_purge(X12 *x, unsigned member, unsigned id)
{
    unsigned b;

    for (b = 0; b < X12_PSO_BUCKETS; b++) {
        int *link = &x->pso_bucket[b];

        while (*link >= 0) {
            X12Pso *p = &x->psos[*link];

            if (((const unsigned *)&p->key)[member] == id) {
                int i = *link;

                if (x->cur_pso == p->pso) {
                    x->cur_pso = NULL;
                }
                retire(x, p->pso);
                *link = p->next;
                p->used = false;
                p->pso = NULL;
                p->next = x->pso_free;
                x->pso_free = i;
            } else {
                link = &p->next;
            }
        }
    }
    x->dirty |= D_PSO;
}

/* the bound state as a recipe */
static void recipe_plain(X12Recipe *r);

static void recipe_of(X12 *x, const X12PsoKey *k, X12Recipe *r)
{
    unsigned i;

    memset(r, 0, sizeof(*r));
    r->version = X12_RECIPE_VERSION;
    r->vs = x->vs ? x->vs->hash : 0;
    r->gs = x->gs ? x->gs->hash : 0;
    r->ps = x->ps ? x->ps->hash : 0;
    r->topo = k->topo;
    r->rt = k->rt;
    r->rt2 = k->rt2;
    r->ds = k->ds;
    if (x->blend) {
        const D3D11_BLEND_DESC *b = &x->blend->d.blend;

        r->coverage = !!b->AlphaToCoverageEnable;
        r->independent = !!b->IndependentBlendEnable;
        for (i = 0; i < 2; i++) {
            const D3D11_RENDER_TARGET_BLEND_DESC *t = &b->RenderTarget[i];

            r->blend[i][0] = !!t->BlendEnable;
            r->blend[i][1] = t->SrcBlend;
            r->blend[i][2] = t->DestBlend;
            r->blend[i][3] = t->BlendOp;
            r->blend[i][4] = t->SrcBlendAlpha;
            r->blend[i][5] = t->DestBlendAlpha;
            r->blend[i][6] = t->BlendOpAlpha;
            r->blend[i][8] = t->RenderTargetWriteMask;
        }
    } else {
        r->blend[0][8] = 15;
    }
    if (x->raster) {
        const D3D11_RASTERIZER_DESC *t = &x->raster->d.raster;

        r->raster[0] = t->FillMode;
        r->raster[1] = t->CullMode;
        r->raster[2] = !!t->FrontCounterClockwise;
        r->raster[3] = (uint32_t)t->DepthBias;
        memcpy(&r->raster[4], &t->DepthBiasClamp, 4);
        memcpy(&r->raster[5], &t->SlopeScaledDepthBias, 4);
        r->raster[6] = !!t->DepthClipEnable;
        r->raster[7] = !!t->MultisampleEnable;
        r->raster[8] = !!t->AntialiasedLineEnable;
    } else {
        r->raster[0] = D3D12_FILL_MODE_SOLID;
        r->raster[1] = D3D12_CULL_MODE_NONE;
        r->raster[6] = 1;
    }
    if (x->depth && k->ds) {
        const D3D11_DEPTH_STENCIL_DESC *t = &x->depth->d.depth;

        r->depth[0] = !!t->DepthEnable;
        r->depth[1] = t->DepthWriteMask;
        r->depth[2] = t->DepthFunc;
        r->depth[3] = !!t->StencilEnable;
        r->depth[4] = t->StencilReadMask;
        r->depth[5] = t->StencilWriteMask;
        for (i = 0; i < 2; i++) {
            const D3D11_DEPTH_STENCILOP_DESC *f = i ? &t->BackFace
                                                    : &t->FrontFace;

            r->depth[6 + i * 4] = f->StencilFailOp;
            r->depth[7 + i * 4] = f->StencilDepthFailOp;
            r->depth[8 + i * 4] = f->StencilPassOp;
            r->depth[9 + i * 4] = f->StencilFunc;
        }
    }
    recipe_plain(r);
    if (x->layout) {
        r->n = x->layout->n;
        for (i = 0; i < r->n; i++) {
            const D3D12_INPUT_ELEMENT_DESC *e = &x->layout->el[i];

            r->el[i][0] = e->SemanticIndex;
            r->el[i][1] = e->Format;
            r->el[i][2] = e->InputSlot;
            r->el[i][3] = e->AlignedByteOffset;
            r->el[i][4] = e->InputSlotClass;
            r->el[i][5] = e->InstanceDataStepRate;
        }
    }
}

/* The pipeline state of a recipe and the shaders it names, on any thread */
static ID3D12PipelineState *recipe_make(X12 *x, const X12Recipe *r,
                                        const X12Shader *vs,
                                        const X12Shader *gs,
                                        const X12Shader *ps)
{
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d;
    D3D12_INPUT_ELEMENT_DESC el[16];
    ID3D12PipelineState *pso = NULL;
    HRESULT hr;
    unsigned i;

    memset(&d, 0, sizeof(d));
    d.pRootSignature = x->root;
    d.VS.pShaderBytecode = vs->bytes;
    d.VS.BytecodeLength = vs->size;
    if (gs) {
        d.GS.pShaderBytecode = gs->bytes;
        d.GS.BytecodeLength = gs->size;
    }
    d.PS.pShaderBytecode = ps->bytes;
    d.PS.BytecodeLength = ps->size;
    d.BlendState.AlphaToCoverageEnable = r->coverage;
    d.BlendState.IndependentBlendEnable = r->independent;
    for (i = 0; i < 8; i++) {
        D3D12_RENDER_TARGET_BLEND_DESC *t = &d.BlendState.RenderTarget[i];
        const uint32_t *b = r->blend[i ? 1 : 0];

        t->BlendEnable = b[0];
        t->SrcBlend = (D3D12_BLEND)b[1];
        t->DestBlend = (D3D12_BLEND)b[2];
        t->BlendOp = (D3D12_BLEND_OP)b[3];
        t->SrcBlendAlpha = (D3D12_BLEND)b[4];
        t->DestBlendAlpha = (D3D12_BLEND)b[5];
        t->BlendOpAlpha = (D3D12_BLEND_OP)b[6];
        t->LogicOp = (D3D12_LOGIC_OP)b[7];
        t->RenderTargetWriteMask = (UINT8)b[8];
    }
    d.SampleMask = 0xffffffffu;
    d.RasterizerState.FillMode = (D3D12_FILL_MODE)r->raster[0];
    d.RasterizerState.CullMode = (D3D12_CULL_MODE)r->raster[1];
    d.RasterizerState.FrontCounterClockwise = r->raster[2];
    d.RasterizerState.DepthBias = (INT)r->raster[3];
    memcpy(&d.RasterizerState.DepthBiasClamp, &r->raster[4], 4);
    memcpy(&d.RasterizerState.SlopeScaledDepthBias, &r->raster[5], 4);
    d.RasterizerState.DepthClipEnable = r->raster[6];
    d.RasterizerState.MultisampleEnable = r->raster[7];
    d.RasterizerState.AntialiasedLineEnable = r->raster[8];
    d.DepthStencilState.DepthEnable = r->depth[0];
    d.DepthStencilState.DepthWriteMask = (D3D12_DEPTH_WRITE_MASK)r->depth[1];
    d.DepthStencilState.DepthFunc = (D3D12_COMPARISON_FUNC)r->depth[2];
    d.DepthStencilState.StencilEnable = r->depth[3];
    d.DepthStencilState.StencilReadMask = (UINT8)r->depth[4];
    d.DepthStencilState.StencilWriteMask = (UINT8)r->depth[5];
    for (i = 0; i < 2; i++) {
        D3D12_DEPTH_STENCILOP_DESC *f = i ? &d.DepthStencilState.BackFace
                                          : &d.DepthStencilState.FrontFace;

        f->StencilFailOp = (D3D12_STENCIL_OP)r->depth[6 + i * 4];
        f->StencilDepthFailOp = (D3D12_STENCIL_OP)r->depth[7 + i * 4];
        f->StencilPassOp = (D3D12_STENCIL_OP)r->depth[8 + i * 4];
        f->StencilFunc = (D3D12_COMPARISON_FUNC)r->depth[9 + i * 4];
    }
    memset(el, 0, sizeof(el));
    for (i = 0; i < r->n && i < 16; i++) {
        el[i].SemanticName = "ATTR";
        el[i].SemanticIndex = r->el[i][0];
        el[i].Format = (DXGI_FORMAT)r->el[i][1];
        el[i].InputSlot = r->el[i][2];
        el[i].AlignedByteOffset = r->el[i][3];
        el[i].InputSlotClass = (D3D12_INPUT_CLASSIFICATION)r->el[i][4];
        el[i].InstanceDataStepRate = r->el[i][5];
    }
    if (i) {
        d.InputLayout.pInputElementDescs = el;
        d.InputLayout.NumElements = i;
    }
    d.PrimitiveTopologyType = (D3D12_PRIMITIVE_TOPOLOGY_TYPE)r->topo;
    if (r->rt) {
        d.NumRenderTargets = r->rt2 ? 2 : 1;
        d.RTVFormats[0] = (DXGI_FORMAT)r->rt;
        d.RTVFormats[1] = (DXGI_FORMAT)r->rt2;
    }
    d.DSVFormat = (DXGI_FORMAT)r->ds;
    d.SampleDesc.Count = 1;
    if (x->slow_pso) {
        Sleep(x->slow_pso);
    }
    hr = ID3D12Device_CreateGraphicsPipelineState(
        x->dev, &d, &x12_IID_PipelineState, (void **)&pso);
    if (FAILED(hr)) {
        error_report("nv2a: d3d12: pipeline state refused (0x%08lx)",
                     (unsigned long)hr);
        return NULL;
    }
    return pso;
}

static unsigned topology_type(unsigned t)
{
    switch (t) {
    case D3D_PRIMITIVE_TOPOLOGY_POINTLIST:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    case D3D_PRIMITIVE_TOPOLOGY_LINELIST:
    case D3D_PRIMITIVE_TOPOLOGY_LINESTRIP:
    case D3D_PRIMITIVE_TOPOLOGY_LINELIST_ADJ:
    case D3D_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    default:
        return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    }
}

/* --- Shaders the driver has compiled ----------------------------------------
 *
 * A shader here is bytes until a pipeline state is made with it: that is
 * where the driver compiles it. Kept for the log. */
static bool shader_compiled(X12Shader *s)
{
    return retro_atomic_load_relaxed_int(&s->compiled) != 0;
}

static void shaders_compiled(X12Shader *vs, X12Shader *gs, X12Shader *ps)
{
    retro_atomic_store_relaxed_int(&vs->compiled, 1);
    if (gs) {
        retro_atomic_store_relaxed_int(&gs->compiled, 1);
    }
    retro_atomic_store_relaxed_int(&ps->compiled, 1);
}

/* --- Pipeline states made ahead ---------------------------------------------
 *
 * Making one is where the driver compiles, for tenths of a second at times.
 * The front asks, before a draw, whether the bound state has its pipeline
 * state (x12_pso_ready); if not it is made on a worker while the front draws
 * with other shaders, and lands in the cache at a later ask. Jobs and
 * results cross in two rings of slot numbers a worker, which the render
 * thread alone fills and empties. The first worker has only what a draw
 * asked for, unless there is no other. */
#define X12_PSO_JOBS 64
#define X12_PSO_WORKERS 8

typedef struct X12PsoJob {
    X12 *x;
    X12PsoKey key;
    X12Recipe r;
    X12Shader *vs, *gs, *ps; /* held */
    bool block;              /* not one: a block for textures */
    X12Seeded *into;         /* one of these, into its place */
    ID3D12PipelineState *pso;
    unsigned worker;
    bool busy;               /* the render thread's */
} X12PsoJob;

typedef struct X12PsoWorker {
    retro_spsc_t in, out;
    retro_eventcount_t ec;
    unsigned load;           /* jobs it has; the render thread's */
} X12PsoWorker;

static X12PsoJob pso_jobs[X12_PSO_JOBS];
static X12PsoWorker pso_workers[X12_PSO_WORKERS];
static unsigned pso_n_workers;
/* What waits in line for a state: the draw thread is woken at each one made
 * (pso_line set), or waits for one itself (pso_made). */
static retro_atomic_int_t pso_line;
static retro_eventcount_t pso_made;

X12Waker x12_waker(void *xv)
{
    X12 *x = xv;
    X12Waker w = { x->flip_wake, x->flip_wake_arg };

    return w;
}

void x12_made(const X12Waker *w)
{
    retro_eventcount_notify(&pso_made);
    /* pairs with late_draw's: this sees the flag, or that the result */
    retro_atomic_thread_fence_seq_cst();
    if (retro_atomic_load_relaxed_int(&pso_line) && w->wake) {
        w->wake(w->arg);
    }
}

static void pso_worker_fn(void *opaque)
{
    X12PsoWorker *w = opaque;

    /* a game's own threads come first */
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        uint32_t slot;
        X12PsoJob *job;
        X12Waker wake;
        int key = retro_eventcount_prepare_wait(&w->ec);

        if (retro_spsc_read_avail(&w->in) < sizeof(slot)) {
            retro_eventcount_commit_wait(&w->ec, key);
            continue;
        }
        retro_eventcount_cancel_wait(&w->ec);
        retro_spsc_read(&w->in, &slot, sizeof(slot));
        job = &pso_jobs[slot % X12_PSO_JOBS];
        job->pso = NULL;
        if (job->block) {
            job->x->block_next = block_make(job->x);
            retro_atomic_store_release_int(&job->x->block_state, BLOCK_MADE);
        } else if (job->into) {
            X12Seeded *q = job->into;

            q->pso = recipe_make(job->x, &q->r, job->vs, job->gs, job->ps);
            retro_atomic_store_release_int(&q->state, q->pso
                                                          ? SEEDED_MADE
                                                          : SEEDED_REFUSED);
        } else {
            job->pso = recipe_make(job->x, &job->r, job->vs, job->gs,
                                   job->ps);
        }
        /* the device may go once the job is out */
        wake = x12_waker(job->x);
        retro_spsc_write(&w->out, &slot, sizeof(slot));
        x12_made(&wake);
    }
}

/* the workers, which stay for the next device */
static void pso_start(void)
{
    const char *set = getenv("XEMU_D3D12_PSO_WORKERS"); /* a test's */
    SYSTEM_INFO info;
    unsigned want;

    /* the emulated CPU, its GPU's front and the frontend keep theirs */
    GetSystemInfo(&info);
    want = info.dwNumberOfProcessors > 4 ? info.dwNumberOfProcessors - 3 : 1;
    if (set && atoi(set) > 0) {
        want = (unsigned)atoi(set);
    }
    want = MIN(want, X12_PSO_WORKERS);
    if (!pso_n_workers && !retro_eventcount_init(&pso_made)) {
        return;
    }
    while (pso_n_workers < want) {
        X12PsoWorker *w = &pso_workers[pso_n_workers];
        sthread_t *thread;

        if (!retro_spsc_init(&w->in, X12_PSO_JOBS * sizeof(uint32_t)) ||
            !retro_spsc_init(&w->out, X12_PSO_JOBS * sizeof(uint32_t)) ||
            !retro_eventcount_init(&w->ec)) {
            return;
        }
        thread = sthread_create(pso_worker_fn, w);
        if (!thread) {
            return;
        }
        sthread_detach(thread);
        pso_n_workers++;
    }
}

static void pso_key(X12 *x, X12PsoKey *out)
{
    X12PsoKey k;

    memset(&k, 0, sizeof(k));
    k.vs = x->vs ? x->vs->o.id : 0;
    k.gs = x->gs ? x->gs->o.id : 0;
    k.ps = x->ps ? x->ps->o.id : 0;
    k.blend = x->blend ? x->blend->o.id : 0;
    k.rt = x->rt ? x->rt->format : 0;
    k.rt2 = x->rt && x->rt2 ? x->rt2->format : 0;
    k.ds = x->ds ? x->ds->format : 0;
    k.depth = x->depth && k.ds ? x->depth->o.id : 0;
    k.raster = x->raster ? x->raster->o.id : 0;
    k.layout = x->layout ? x->layout->o.id : 0;
    k.topo = topology_type(x->topology);
    *out = k;
}

static X12Pso *pso_find(X12 *x, const X12PsoKey *k)
{
    int i;

    for (i = x->pso_bucket[pso_hash(k)]; i >= 0; i = x->psos[i].next) {
        if (!memcmp(&x->psos[i].key, k, sizeof(*k))) {
            return &x->psos[i];
        }
    }
    return NULL;
}

static void case_again(X12 *x);

/* whether a recipe was there; it is now */
static bool recipe_known(X12 *x, const X12Recipe *r)
{
    uint64_t h = xxh3_64((const uint8_t *)r, sizeof(*r), 0) | 1;
    unsigned i = (unsigned)(h >> 32) & (X12_KNOWN - 1);

    for (; x->known[i]; i = (i + 1) & (X12_KNOWN - 1)) {
        if (x->known[i] == h) {
            return true;
        }
    }
    x->known[i] = h;
    return false;
}

/* The cull modes and stencil tests the game uses. A new one is a new
 * state for shaders that were seen to. */
static void case_values(X12 *x, const X12Recipe *r)
{
    unsigned i;

    for (i = 0; i < x->n_cull && x->cull[i] != r->raster[1]; i++) {
    }
    if (i == x->n_cull && i < X12_CULLS) {
        x->cull[x->n_cull++] = r->raster[1];
        case_again(x);
    }
    for (i = 0; i < x->n_stencil &&
                memcmp(x->stencil[i], &r->depth[3], sizeof(x->stencil[i]));
         i++) {
    }
    if (i == x->n_stencil && i < X12_STENCILS && r->ds) {
        memcpy(x->stencil[x->n_stencil++], &r->depth[3],
               sizeof(x->stencil[i]));
        case_again(x);
    }
}

/* one drawn with, for the game's seed file */
static void recipe_note(X12 *x, const X12Recipe *r, ID3D12PipelineState *pso)
{
    if (pso && x->n_recipes < X12_RECIPES) {
        ID3D12PipelineState_AddRef(pso);
        x->recipe_pso[x->n_recipes] = pso;
        x->recipe_id[x->n_recipes] = shaders_id(r->vs, r->gs, r->ps);
        x->recipes[x->n_recipes++] = *r;
        recipe_known(x, r);
        case_values(x, r);
    }
}

static void case_again(X12 *x)
{
    unsigned i;

    for (i = 0; i < x->n_set; i++) {
        x->set[i].seeded = x->set[i].recipe = 0;
    }
}

static void pso_insert(X12 *x, const X12PsoKey *k, ID3D12PipelineState *pso)
{
    unsigned b = pso_hash(k);
    int i;
    X12Pso *p;

    if (x->pso_free < 0) {
        /* full: the oldest half's worth would need an order kept; rare
         * enough to start over */
        for (i = 0; i < X12_PSOS; i++) {
            retire(x, x->psos[i].pso);
            x->psos[i].pso = NULL;
            x->psos[i].used = false;
            x->psos[i].next = i + 1 < X12_PSOS ? i + 1 : -1;
        }
        for (i = 0; i < X12_PSO_BUCKETS; i++) {
            x->pso_bucket[i] = -1;
        }
        x->pso_free = 0;
        x->cur_pso = NULL;
    }
    i = x->pso_free;
    p = &x->psos[i];
    x->pso_free = p->next;
    p->key = *k;
    p->pso = pso;
    p->used = true;
    p->next = x->pso_bucket[b];
    x->pso_bucket[b] = i;
}

/* what the worker finished, into the cache. Returns the jobs still out. */
static unsigned pso_land(X12 *x)
{
    uint32_t slot;
    unsigned i, out = 0;

    for (i = 0; i < pso_n_workers; i++) {
        X12PsoWorker *w = &pso_workers[i];

        while (retro_spsc_read_avail(&w->out) >= sizeof(slot)) {
            X12PsoJob *job;

            retro_spsc_read(&w->out, &slot, sizeof(slot));
            w->load--;
            job = &pso_jobs[slot % X12_PSO_JOBS];
            if (job->block) {
                job->busy = false;
                continue;
            }
            if (job->into) {
                /* found by its recipe */
                if (job->into->pso) {
                    shaders_compiled(job->vs, job->gs, job->ps);
                }
            } else if (job->x == x && !pso_find(x, &job->key)) {
                st_pso_ahead++;
                pso_insert(x, &job->key, job->pso);
                if (job->pso) {
                    shaders_compiled(job->vs, job->gs, job->ps);
                    recipe_note(x, &job->r, job->pso);
                }
            } else if (job->pso) {
                ID3D12PipelineState_Release(job->pso);
            }
            job->busy = false;
            /* last: a shader going takes its pipeline states with it */
            x12_release(job->vs);
            if (job->gs) {
                x12_release(job->gs);
            }
            x12_release(job->ps);
        }
        out += w->load;
    }
    return out;
}

/* A pipeline state the game's seed had, for the bound state: into the
 * cache under its key, so this is asked once a key. SEEDED_IDLE: none, or
 * its shaders have not been built by a worker. */
static int pso_seeded(X12 *x, const X12PsoKey *k, const X12Recipe *r)
{
    unsigned n = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded), i;
    uint64_t id = shaders_id(r->vs, r->gs, r->ps);

    /* one this session has already, under objects that say the same */
    for (i = 0; i < x->n_recipes; i++) {
        if (x->recipe_id[i] == id &&
            !memcmp(&x->recipes[i], r, sizeof(*r))) {
            ID3D12PipelineState_AddRef(x->recipe_pso[i]);
            pso_insert(x, k, x->recipe_pso[i]);
            return SEEDED_MADE;
        }
    }
    for (i = 0; i < n; i++) {
        X12Seeded *q = &x->seeded[i];

        if (x->seeded_id[i] == id && !memcmp(&q->r, r, sizeof(*r))) {
            int state = retro_atomic_load_acquire_int(&q->state);

            if (state == SEEDED_MADE) {
                if (q->in_case) {
                    st_case_drawn++;
                } else {
                    st_pso_seeded++;
                }
                ID3D12PipelineState_AddRef(q->pso);
                pso_insert(x, k, q->pso);
                recipe_note(x, r, q->pso);
            }
            return state;
        }
    }
    return SEEDED_IDLE;
}

static X12PsoJob *pso_job(X12 *x, X12Shader *vs, X12Shader *gs,
                          X12Shader *ps)
{
    unsigned i;

    for (i = 0; i < X12_PSO_JOBS; i++) {
        X12PsoJob *job = &pso_jobs[i];

        if (!job->busy) {
            job->x = x;
            job->vs = vs;
            job->gs = gs;
            job->ps = ps;
            job->into = NULL;
            job->block = !vs;
            job->busy = true;
            if (!vs) {
                return job;
            }
            x12_addref(vs);
            if (gs) {
                x12_addref(gs);
            }
            x12_addref(ps);
            return job;
        }
    }
    return NULL;
}

/* to the worker with the least to do; ahead: to one with nothing, which
 * there is (pso_idle) */
static void pso_send(X12PsoJob *job, bool ahead)
{
    uint32_t slot = (uint32_t)(job - pso_jobs);
    unsigned i = ahead && pso_n_workers > 1 ? 1 : 0, best = i;
    X12PsoWorker *w;

    for (; i < pso_n_workers; i++) {
        if (pso_workers[i].load < pso_workers[best].load) {
            best = i;
        }
    }
    w = &pso_workers[best];
    w->load++;
    retro_spsc_write(&w->in, &slot, sizeof(slot));
    retro_eventcount_notify(&w->ec);
}

static bool pso_idle(void)
{
    unsigned i = pso_n_workers > 1 ? 1 : 0;

    for (; i < pso_n_workers; i++) {
        if (!pso_workers[i].load) {
            return true;
        }
    }
    return false;
}

/* one block at a time from the worker */
static void block_ask(X12 *x)
{
    X12PsoJob *job;

    if (!pso_n_workers || x->n_block == X12_BLOCKS ||
        retro_atomic_load_relaxed_int(&x->block_state) != BLOCK_NONE) {
        return;
    }
    job = pso_job(x, NULL, NULL, NULL);
    if (job) {
        retro_atomic_store_relaxed_int(&x->block_state, BLOCK_ASKED);
        pso_send(job, false);
    }
}

/* the files' for this, if no worker has it yet */
static X12Seeded *pso_seeded_idle(X12 *x, const X12Recipe *r)
{
    unsigned n = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded), i;
    uint64_t id = shaders_id(r->vs, r->gs, r->ps);

    for (i = 0; i < n; i++) {
        X12Seeded *q = &x->seeded[i];

        if (x->seeded_id[i] == id && !memcmp(&q->r, r, sizeof(*r)) &&
            retro_atomic_load_relaxed_int(&q->state) == SEEDED_IDLE) {
            return q;
        }
    }
    return NULL;
}

/* Shaders that are built. alone: a draw has no others to go with while
 * theirs is made, as they are a canonical sibling, which stands in for
 * others, or a state that has none. */
void x12_shaders(void *xv, void *vs, void *gs, void *ps, int alone)
{
    X12 *x = xv;
    X12Set *a;
    unsigned i;

    for (i = 0; i < x->n_set; i++) {
        if (x->set[i].ps == ps && x->set[i].vs == vs && x->set[i].gs == gs) {
            x->set[i].alone |= !!alone;
            return;
        }
    }
    if (!vs || !ps || i == X12_SETS) {
        return;
    }
    a = &x->set[x->n_set++];
    memset(a, 0, sizeof(*a));
    a->vs = vs;
    a->gs = gs;
    a->ps = ps;
    a->id = shaders_id(a->vs->hash, gs ? a->gs->hash : 0, a->ps->hash);
    a->alone = !!alone;
    st_sets += a->alone;
    x12_addref(vs);
    x12_addref(ps);
    if (gs) {
        x12_addref(gs);
    }
}

/* A pipeline state of the files whose shaders are there, to a worker: those
 * of shaders a draw cannot do without first. */
static bool seeded_step(X12 *x)
{
    unsigned n = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
    unsigned pass, i;

    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < x->n_set; i++) {
            X12Set *a = &x->set[i];

            if (a->alone == !!pass) {
                continue;
            }
            for (; a->made < n; a->made++) {
                X12Seeded *q = &x->seeded[a->made];
                X12PsoJob *job;

                if (x->seeded_id[a->made] != a->id ||
                    retro_atomic_load_relaxed_int(&q->state) != SEEDED_IDLE) {
                    continue;
                }
                job = pso_job(x, a->vs, a->gs, a->ps);
                if (!job) {
                    return false;
                }
                retro_atomic_store_relaxed_int(&q->state, SEEDED_CLAIMED);
                job->into = q;
                a->made++;
                pso_send(job, true);
                return true;
            }
        }
    }
    return false;
}

/* r to the worker, unless it is known, made or not */
static bool case_make(X12 *x, const X12Set *a, const X12Recipe *r)
{
    unsigned n = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
    X12PsoJob *job;

    /* half the room is the files' */
    if (n >= X12_RECIPES / 2 || recipe_known(x, r)) {
        return false;
    }
    job = pso_job(x, a->vs, a->gs, a->ps); /* a worker is idle: there is */
    if (!job) {
        return false;
    }
    x->seeded_id[n] = a->id;
    x->seeded[n].r = *r;
    x->seeded[n].in_case = true;
    retro_atomic_store_relaxed_int(&x->seeded[n].state, SEEDED_CLAIMED);
    retro_atomic_store_release_int(&x->n_seeded, (int)n + 1);
    job->into = &x->seeded[n];
    pso_send(job, true);
    st_case++;
    return true;
}

/* A state known for the vertex stage, with the shaders of a, each cull mode
 * and stencil test the game uses, and the other depth write: characters,
 * stages and effects a game has not shown yet differ from those it has in
 * these. */
static bool case_from(X12 *x, const X12Set *a, const X12Recipe *base)
{
    X12Recipe r;
    unsigned c, s;

    if (base->vs != a->vs->hash || base->gs != (a->gs ? a->gs->hash : 0)) {
        return false;
    }
    for (s = 0; s <= x->n_stencil; s++) {
        for (c = 0; c <= x->n_cull; c++) {
            r = *base;
            r.ps = a->ps->hash;
            if (c) {
                r.raster[1] = x->cull[c - 1];
            }
            if (s && r.ds) {
                memcpy(&r.depth[3], x->stencil[s - 1], sizeof(x->stencil[0]));
            }
            if (case_make(x, a, &r)) {
                return true;
            }
        }
    }
    if (!base->depth[0]) {
        return false;
    }
    r = *base;
    r.ps = a->ps->hash;
    r.depth[1] ^= 1;
    return case_make(x, a, &r);
}

/* One more pipeline state in case. A few states looked at each flip. */
static bool case_step(X12 *x)
{
    unsigned n = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
    unsigned sets = 0;

    while (x->looked < 512 && sets < x->n_set) {
        X12Set *a = &x->set[x->set_at % x->n_set];

        for (; a->alone && a->seeded < n && x->looked < 512;
             a->seeded++, x->looked++) {
            const X12Seeded *q = &x->seeded[a->seeded];

            /* looked at again after one is made: it may give more */
            if (!q->in_case && q->r.vs == a->vs->hash) {
                x->looked += 32;
                if (case_from(x, a, &q->r)) {
                    return true;
                }
            }
        }
        for (; a->alone && a->recipe < x->n_recipes && x->looked < 512;
             a->recipe++, x->looked++) {
            if (x->recipes[a->recipe].vs == a->vs->hash) {
                x->looked += 32;
                if (case_from(x, a, &x->recipes[a->recipe])) {
                    return true;
                }
            }
        }
        if (x->looked < 512) {
            x->set_at++;
            sets++;
        }
    }
    return false;
}

/* Most of what is made in case is never drawn with, and a compiler at work
 * takes from the game on a CPU with few cores: as it comes while the game
 * loads, which is while it does not flip, and seldom while it plays. */
static bool case_due(X12 *x)
{
    if (cost_now() - x->flip_at >= 1000000) {
        return true;
    }
    if (x->flips - x->case_flip < X12_CASE_FLIPS) {
        return false;
    }
    x->case_flip = x->flips;
    return true;
}

/* Work for the workers that have none: at a flip, and while the game does
 * not flip, as when it loads */
static void ahead_step(X12 *x)
{
    pso_land(x);
    x->looked = 0;
    while (pso_idle() &&
           (seeded_step(x) || (case_due(x) && case_step(x)))) {
    }
}

void x12_ahead(void *xv)
{
    if (pso_idle()) {
        ahead_step(xv);
    }
}

/* The bound state's is being made: one there is of the same shaders,
 * targets, layout and blending that culls, tests the stencil or writes the
 * depth another way, for this draw. */
int x12_pso_near(void *xv)
{
    X12 *x = xv;
    X12PsoKey k;
    X12Recipe r;
    ID3D12PipelineState *best = NULL;
    unsigned n = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
    unsigned i, least = ~0u;
    uint64_t id;

    if (!x->vs || !x->ps) {
        return 0;
    }
    pso_key(x, &k);
    recipe_of(x, &k, &r);
    id = shaders_id(r.vs, r.gs, r.ps);
    for (i = 0; i < n + x->n_recipes; i++) {
        bool file = i < n;
        const X12Recipe *c;
        unsigned off;

        if ((file ? x->seeded_id[i] : x->recipe_id[i - n]) != id ||
            (file && retro_atomic_load_acquire_int(&x->seeded[i].state) !=
                         SEEDED_MADE)) {
            continue;
        }
        c = file ? &x->seeded[i].r : &x->recipes[i - n];
        if (c->topo != r.topo || c->rt != r.rt || c->rt2 != r.rt2 ||
            c->ds != r.ds || c->coverage != r.coverage ||
            c->independent != r.independent || c->n != r.n ||
            c->depth[0] != r.depth[0] || c->depth[2] != r.depth[2] ||
            memcmp(c->blend, r.blend, sizeof(r.blend)) ||
            memcmp(c->el, r.el, sizeof(r.el))) {
            continue;
        }
        off = !!memcmp(c->raster, r.raster, sizeof(r.raster)) +
              2 * !!memcmp(&c->depth[3], &r.depth[3], 11 * sizeof(r.depth[0])) +
              4 * (c->depth[1] != r.depth[1]);
        if (off < least) {
            least = off;
            best = file ? x->seeded[i].pso : x->recipe_pso[i - n];
        }
    }
    if (!best) {
        return 0;
    }
    x->cur_pso = best;
    x->dirty &= ~D_PSO;
    x->near_pso = true;
    st_near++;
    return 1;
}

/* a draw not made, for want of shaders or a pipeline state */
void x12_left_out(void)
{
    st_left_out++;
}

static bool pso_coming(const X12PsoKey *k)
{
    unsigned i;

    for (i = 0; i < X12_PSO_JOBS; i++) {
        if (pso_jobs[i].busy && !pso_jobs[i].block && !pso_jobs[i].into &&
            !memcmp(&pso_jobs[i].key, k, sizeof(*k))) {
            return true;
        }
    }
    return false;
}

/* The state of a recipe and its shaders from a worker, unless it is on its
 * way. Returns whether it is there. */
static bool pso_ask(X12 *x, const X12PsoKey *k, const X12Recipe *r,
                    X12Shader *vs, X12Shader *gs, X12Shader *ps)
{
    X12PsoJob *job;
    X12Seeded *file;

    switch (pso_seeded(x, k, r)) {
    case SEEDED_MADE:
        return true;
    case SEEDED_CLAIMED:
        return false;
    default:
        break;
    }
    file = pso_seeded_idle(x, r);
    job = pso_job(x, vs, gs, ps);
    if (job) {
        if (file) {
            /* one of the files', before its turn */
            retro_atomic_store_relaxed_int(&file->state, SEEDED_CLAIMED);
            job->into = file;
        }
        job->key = *k;
        job->r = *r;
        vs->used = ps->used = true;
        if (gs) {
            gs->used = true;
        }
        pso_send(job, false);
    }
    return false;
}

int x12_pso_ready(void *xv)
{
    X12 *x = xv;
    X12PsoKey k;
    X12Recipe r;
    X12Pso *p;

    if (x->near_pso) {
        x->near_pso = false; /* that was for the last draw */
        x->cur_pso = NULL;
        x->dirty |= D_PSO;
    }
    if (x->cur_pso && !(x->dirty & D_PSO)) {
        return 1; /* the last draw's */
    }
    pso_land(x);
    if (x->late_r != x->late_w) {
        late_run(x);
    }
    if (!x->vs || !x->ps) {
        return 1;
    }
    pso_key(x, &k);
    p = pso_find(x, &k);
    if (p) {
        if (p->pso) {
            /* the draw need not look for it again */
            x->cur_pso = p->pso;
            x->dirty &= ~D_PSO;
        }
        return 1;
    }
    if (!pso_n_workers) {
        return 1; /* made at the draw */
    }
    if (pso_coming(&k)) {
        return 0;
    }
    recipe_of(x, &k, &r);
    return pso_ask(x, &k, &r, x->vs, x->gs, x->ps);
}

/* The bound state's, if it is there; late: a worker has been asked. Made
 * here only where no worker could be started. */
static ID3D12PipelineState *pso_get(X12 *x, bool *late)
{
    X12PsoKey k;
    X12Pso *p;
    X12Recipe r;
    ID3D12PipelineState *pso;
    int64_t from;

    if (!x->vs || !x->ps) {
        return NULL;
    }
    pso_land(x);
    pso_key(x, &k);
    p = pso_find(x, &k);
    if (p) {
        return p->pso;
    }
    if (pso_n_workers) {
        if (!pso_coming(&k)) {
            recipe_of(x, &k, &r);
            if (pso_ask(x, &k, &r, x->vs, x->gs, x->ps)) {
                return pso_find(x, &k)->pso;
            }
        }
        *late = true;
        return NULL;
    }
    x->vs->used = x->ps->used = true;
    if (x->gs) {
        x->gs->used = true;
    }
    recipe_of(x, &k, &r);
    if (pso_seeded(x, &k, &r) == SEEDED_MADE) {
        return pso_find(x, &k)->pso;
    }
    /* not asked for ahead, or no other shaders to draw with meanwhile */
    if (shader_compiled(x->vs) && shader_compiled(x->ps) &&
        (!x->gs || shader_compiled(x->gs))) {
        st_pso_warm++;
    } else {
        st_pso_cold++;
    }
    from = cost_now();
    pso = recipe_make(x, &r, x->vs, x->gs, x->ps);
    pgraph_d3d11_cost(COST_PIPELINE, from);
    if (pso) {
        shaders_compiled(x->vs, x->gs, x->ps);
        recipe_note(x, &r, pso);
    }
    pso_insert(x, &k, pso);
    return pso;
}

/* What does nothing is one thing, whatever was set: fewer pipeline states */
static void recipe_plain(X12Recipe *r)
{
    unsigned i;

    for (i = 0; i < 2; i++) {
        uint32_t *b = r->blend[i];

        b[7] = D3D12_LOGIC_OP_NOOP;
        if (!b[0]) {
            b[1] = b[4] = D3D12_BLEND_ONE;
            b[2] = b[5] = D3D12_BLEND_ZERO;
            b[3] = b[6] = D3D12_BLEND_OP_ADD;
        }
    }
    if (!r->depth[0]) {
        r->depth[1] = 0;
        r->depth[2] = D3D12_COMPARISON_FUNC_ALWAYS;
    }
    if (!r->depth[3]) {
        r->depth[4] = r->depth[5] = 0;
        for (i = 6; i < 14; i += 4) {
            r->depth[i] = r->depth[i + 1] = r->depth[i + 2] =
                D3D12_STENCIL_OP_KEEP;
            r->depth[i + 3] = D3D12_COMPARISON_FUNC_ALWAYS;
        }
    }
}

/* The game's pipeline states, from its seed file and, for title, from the
 * dictionary's entry for the title that runs: each is made when a worker has
 * built its shaders (seeded_step). Before the first of those is asked for. */
void x12_seed_load(void *xv, int title)
{
    X12 *x = xv;
    unsigned n = 0, i, k;
    unsigned m = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
    X12Recipe *file = title
        ? pgraph_seed_title_read(PGRAPH_SEED_D3D12_PIPELINES,
                                 sizeof(X12Recipe), &n)
        : pgraph_seed_read(PGRAPH_SEED_D3D12_PIPELINES, sizeof(X12Recipe),
                           &n);

    if (!file) {
        return;
    }
    for (i = 0; i < n && m < X12_RECIPES; i++) {
        X12Recipe *r = &file[i];

        /* version 1 had also what does nothing as it was set */
        if ((r->version != 1 && r->version != X12_RECIPE_VERSION) ||
            r->n > 16) {
            continue;
        }
        r->version = X12_RECIPE_VERSION;
        recipe_plain(r);
        for (k = 0; k < m; k++) {
            if (x->seeded[k].r.ps == r->ps &&
                !memcmp(&x->seeded[k].r, r, sizeof(*r))) {
                break;
            }
        }
        if (k == m) {
            x->seeded_id[m] = shaders_id(r->vs, r->gs, r->ps);
            x->seeded[m++].r = *r;
        } else {
            x->seeded[k].in_case = false;
        }
        recipe_known(x, r);
        case_values(x, r);
    }
    g_free(file);
    retro_atomic_store_release_int(&x->n_seeded, (int)m);
}

/* This session's into the game's seed file, before what the file had: of
 * that, first what this build's shaders still match */
void x12_seed_write(void *xv)
{
    X12 *x = xv;
    unsigned had = (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
    unsigned i, pass, n = 0, fresh = 0;
    X12Recipe *out;
    GHashTable *seen;

    if (!x->n_recipes) {
        return;
    }
    out = g_malloc_n(X12_RECIPES, sizeof(*out));
    seen = pgraph_seed_hash_set_new();
    for (i = 0; i < had; i++) {
        if (!x->seeded[i].in_case) {
            pgraph_seed_hash_set_add(
                seen, xxh3_64((const uint8_t *)&x->seeded[i].r,
                              sizeof(X12Recipe), 0));
        }
    }
    for (i = 0; i < x->n_recipes; i++) {
        if (pgraph_seed_hash_set_add(
                seen, xxh3_64((const uint8_t *)&x->recipes[i],
                              sizeof(X12Recipe), 0))) {
            out[n++] = x->recipes[i];
            fresh++;
        }
    }
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < had && n < X12_RECIPES; i++) {
            bool met = retro_atomic_load_relaxed_int(&x->seeded[i].state) !=
                       SEEDED_IDLE;

            if (met == !pass && !x->seeded[i].in_case) {
                out[n++] = x->seeded[i].r;
            }
        }
    }
    if (fresh) {
        pgraph_seed_write(PGRAPH_SEED_D3D12_PIPELINES, sizeof(X12Recipe),
                          out, n);
    }
    info_report("nv2a: d3d12: pipeline state seed: %u states (%u new), %u "
                "had", n, fresh, had);
    g_hash_table_destroy(seen);
    g_free(out);
}

/* --- Bound state ------------------------------------------------------------ */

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
    X12 *x = xv;
    unsigned i;

    switch (what) {
    case X12_SET_VS:
        x->front = NULL;
        if (x->vs != o[0]) {
            hold(&x->vs, o[0]);
            x->dirty |= D_PSO;
        }
        break;
    case X12_SET_GS:
        if (x->gs != o[0]) {
            hold(&x->gs, o[0]);
            x->dirty |= D_PSO;
        }
        break;
    case X12_SET_PS:
        if (x->ps != o[0]) {
            hold(&x->ps, o[0]);
            x->dirty |= D_PSO;
        }
        break;
    case X12_SET_VS_CB:
    case X12_SET_PS_CB:
        if (slot == 0) {
            hold(&x->cb[what == X12_SET_PS_CB], o[0]);
            x->dirty |= D_CB;
        }
        break;
    case X12_SET_SRV:
        for (i = 0; i < n && slot + i < 4; i++) {
            if (x->srvs[slot + i] != o[i]) {
                hold(&x->srvs[slot + i], o[i]);
                x->dirty |= D_SRV;
            }
        }
        break;
    case X12_SET_SAMPLER:
        for (i = 0; i < n && slot + i < 4; i++) {
            if (x->samplers[slot + i] != o[i]) {
                hold(&x->samplers[slot + i], o[i]);
                x->dirty |= D_SAMPLER;
            }
        }
        break;
    case X12_SET_RASTER:
        if (x->raster != o[0]) {
            hold(&x->raster, o[0]);
            x->dirty |= D_PSO | D_SCISSOR;
        }
        break;
    case X12_SET_LAYOUT:
        if (x->layout != o[0]) {
            hold(&x->layout, o[0]);
            x->dirty |= D_PSO;
        }
        break;
    case X12_SET_INDEX:
        hold(&x->ib, o[0]);
        x->dirty |= D_IB;
        break;
    default:
        break;
    }
}

void x12_viewport(void *xv, const D3D11_VIEWPORT *vp)
{
    X12 *x = xv;

    memcpy(&x->vp, vp, sizeof(x->vp)); /* one layout in both */
    x->dirty |= D_VIEWPORT;
}

void x12_scissor(void *xv, const D3D11_RECT *rc)
{
    X12 *x = xv;

    x->sc = *rc;
    x->dirty |= D_SCISSOR;
}

void x12_targets(void *xv, unsigned n, void *const *rtv, void *dsv)
{
    X12 *x = xv;

    submit_early(x, X12_EARLY_SWITCH);
    hold(&x->rt, n && rtv ? rtv[0] : NULL);
    hold(&x->rt2, n > 1 && rtv ? rtv[1] : NULL);
    hold(&x->ds, dsv);
    /* a texture that is the target reads as none */
    x->dirty |= D_TARGETS | D_PSO | D_SRV | D_SCISSOR;
}

void x12_depth_state(void *xv, void *state, unsigned ref)
{
    X12 *x = xv;

    if (x->depth != state) {
        hold(&x->depth, state);
        x->dirty |= D_PSO;
    }
    if (x->ref != ref) {
        x->ref = ref;
        x->dirty |= D_REF;
    }
}

void x12_blend_state(void *xv, void *state, const float *factor)
{
    X12 *x = xv;
    static const float one[4] = { 1, 1, 1, 1 };

    if (x->blend != state) {
        hold(&x->blend, state);
        x->dirty |= D_PSO;
    }
    memcpy(x->factor, factor ? factor : one, sizeof(x->factor));
    x->dirty |= D_FACTOR;
}

void x12_topology(void *xv, unsigned topology)
{
    X12 *x = xv;

    if (x->topology != topology) {
        if (topology_type(x->topology) != topology_type(topology)) {
            x->dirty |= D_PSO;
        }
        x->topology = topology;
        x->dirty |= D_TOPOLOGY;
    }
}

void x12_vertex_buffer(void *xv, unsigned slot, void *buffer,
                       unsigned stride, unsigned offset)
{
    X12 *x = xv;

    if (slot < 16) {
        hold(&x->vb[slot], buffer);
        x->vb_top = MAX(x->vb_top, slot + 1);
        x->vb_stride[slot] = stride;
        x->vb_offset[slot] = offset;
        x->dirty |= D_VB;
    }
}

void x12_clear_state(void *xv)
{
    X12 *x = xv;
    unsigned i;

    hold(&x->vs, NULL);
    hold(&x->gs, NULL);
    hold(&x->ps, NULL);
    hold(&x->cb[0], NULL);
    hold(&x->cb[1], NULL);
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
}

/* the four views the pixel stage reads, as a table in the visible heap */
static void srv_table(X12 *x)
{
    const unsigned per = X12_SRV_TABLES / X12_SRV_SEGMENTS;
    unsigned i, seg, at, ids[4], h = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE dst;
    unsigned inc = x->srv.inc;

    for (i = 0; i < 4; i++) {
        X12View *v = x->srvs[i];

        ids[i] = v && !(x->rt && v->tex == x->rt->tex) ? v->o.id : 0;
        h = (h ^ ids[i]) * 16777619u;
    }
    h = (h ^ h >> 13) & (X12_SRV_KNOWN - 1);
    if (x->srv_known[h].used &&
        /* two stretches from being written over */
        x->srv_at - x->srv_known[h].at < X12_SRV_TABLES - 2 * per &&
        !memcmp(x->srv_known[h].ids, ids, sizeof(ids))) {
        at = x->srv_known[h].at % X12_SRV_TABLES;
        x->seg_fence[at / per] = pending(x);
        x->srv_table = x->vis_srv_gpu + (UINT64)at * 4 * inc;
        return;
    }
    x->srv_known[h].used = true;
    x->srv_known[h].at = x->srv_at;
    memcpy(x->srv_known[h].ids, ids, sizeof(ids));
    at = x->srv_at++ % X12_SRV_TABLES;
    seg = at / per;
    if (at % per == 0) {
        /* into a stretch of the ring: what was last written there has
         * long been drawn, and is waited for if it has not */
        unsigned prev = (seg + X12_SRV_SEGMENTS - 1) % X12_SRV_SEGMENTS;

        x->seg_fence[prev] = pending(x);
        if ((int)(completed(x) - x->seg_fence[seg]) < 0) {
            wait_for(x, x->seg_fence[seg], W_SRV_TABLES);
        }
    }
    for (i = 0; i < 4; i++) {
        X12View *v = x->srvs[i];
        unsigned index = v && !(x->rt && v->tex == x->rt->tex) ? v->index
                                                               : x->null_srv;

        dst.ptr = x->vis_srv_cpu + ((SIZE_T)at * 4 + i) * inc;
        ID3D12Device_CopyDescriptorsSimple(
            x->dev, 1, dst, heap_at(&x->srv, index),
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    x->srv_table = x->vis_srv_gpu + (UINT64)at * 4 * inc;
}

static void sampler_table(X12 *x)
{
    unsigned ids[4], i, h = 0, at, tries;
    D3D12_CPU_DESCRIPTOR_HANDLE dst;

    for (i = 0; i < 4; i++) {
        ids[i] = x->samplers[i] ? x->samplers[i]->o.id : 0;
        h = (h ^ ids[i]) * 16777619u;
    }
    at = (h ^ (h >> 13)) % X12_SAMPLER_TABLES;
    for (tries = 0; tries < X12_SAMPLER_TABLES; tries++) {
        if (!x->combos[at].used ||
            !memcmp(x->combos[at].ids, ids, sizeof(ids))) {
            break;
        }
        at = (at + 1) % X12_SAMPLER_TABLES;
    }
    if (!x->combos[at].used || tries == X12_SAMPLER_TABLES) {
        if (x->n_combos >= X12_SAMPLER_TABLES * 3 / 4) {
            /* nearly full: every table over, once nothing reads them */
            wait_for(x, pending(x), W_SAMPLER_TABLES);
            memset(x->combos, 0, sizeof(x->combos));
            x->n_combos = 0;
            at = (h ^ (h >> 13)) % X12_SAMPLER_TABLES;
        }
        x->combos[at].used = true;
        memcpy(x->combos[at].ids, ids, sizeof(ids));
        x->n_combos++;
        for (i = 0; i < 4; i++) {
            dst.ptr = x->vis_sampler_cpu +
                      ((SIZE_T)at * 4 + i) * x->sampler.inc;
            ID3D12Device_CopyDescriptorsSimple(
                x->dev, 1, dst,
                heap_at(&x->sampler, x->samplers[i] ? x->samplers[i]->index
                                                    : x->null_sampler),
                D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        }
    }
    x->sampler_table = x->vis_sampler_gpu +
                       (UINT64)at * 4 * x->sampler.inc;
}

static void vertex_views(X12 *x, D3D12_VERTEX_BUFFER_VIEW *v)
{
    unsigned i;

    memset(v, 0, 16 * sizeof(*v));
    for (i = 0; i < 16; i++) {
        X12Buffer *b = x->vb[i];

        if (b && b->pages.n && x->vb_offset[i] < b->size) {
            v[i].BufferLocation = b->pages.p[b->pages.cur].va +
                                  x->vb_offset[i];
            v[i].SizeInBytes = (UINT)(b->size - x->vb_offset[i]);
            v[i].StrideInBytes = x->vb_stride[i];
        }
    }
}

static D3D12_RECT scissor_of(const X12 *x)
{
    D3D12_RECT rc = x->sc;

    if (x->raster && !x->raster->d.raster.ScissorEnable) {
        /* always on here: the whole target when the state has it off */
        rc.left = rc.top = 0;
        rc.right = rc.bottom = 16384;
    }
    return rc;
}

static void targets_of(X12 *x, const X12View *rt, const X12View *rt2,
                       const X12View *ds, X12Targets *t)
{
    memset(t, 0, sizeof(*t));
    if (rt) {
        t->rt[t->n++] = heap_at(&x->rtv, rt->index);
        if (rt2) {
            t->rt[t->n++] = heap_at(&x->rtv, rt2->index);
        }
    }
    if (ds) {
        t->depth = true;
        t->ds = heap_at(&x->dsv, ds->index);
    }
}

/* The state bound, for a draw. false: no draw; late: its pipeline state is a
 * worker's yet, and nothing was put down but the transitions. */
static bool apply(X12 *x, bool indexed, bool *late)
{
    unsigned i;

    for (i = 0; i < 4; i++) {
        X12View *v = x->srvs[i];

        if (v && !(x->rt && v->tex == x->rt->tex)) {
            transition(x, v->tex,
                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
    }
    if (x->rt) {
        transition(x, x->rt->tex, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (x->rt && x->rt2) {
        transition(x, x->rt2->tex, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (x->ds) {
        transition(x, x->ds->tex, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
    if (x->front) {
        *late = true;
        return false;
    }
    if ((x->dirty & D_PSO) || !x->cur_pso) {
        x->cur_pso = pso_get(x, late);
        if (x->cur_pso) {
            x->dirty &= ~D_PSO;
        }
    }
    if (!x->cur_pso) {
        return false;
    }
    record(x);
    if (x->dirty & D_TARGETS) {
        X12Targets t;

        targets_of(x, x->rt, x->rt2, x->ds, &t);
        put(x, R_TARGETS, &t, sizeof(t));
    }
    if (x->list_pso != x->cur_pso) {
        put(x, R_PSO, &x->cur_pso, sizeof(x->cur_pso));
        x->list_pso = x->cur_pso;
    }
    /* at every draw: a buffer's page may have been started over since
     * the draw before, with nothing bound or written in between */
    for (i = 0; i < 2; i++) {
        X12Root r = { cb_place(x, x->cb[i]), i };

        if (x->cb_set[i] != r.at) {
            put(x, R_CB, &r, sizeof(r));
            x->cb_set[i] = r.at;
        }
    }
    if (x->dirty & D_SRV) {
        X12Root r = { 0, 2 };

        srv_table(x);
        r.at = x->srv_table;
        put(x, R_TABLE, &r, sizeof(r));
    }
    if (x->dirty & D_SAMPLER) {
        X12Root r = { 0, 3 };

        sampler_table(x);
        r.at = x->sampler_table;
        put(x, R_TABLE, &r, sizeof(r));
    }
    if (x->dirty & D_VIEWPORT) {
        put(x, R_VIEWPORT, &x->vp, sizeof(x->vp));
    }
    if (x->dirty & D_SCISSOR) {
        D3D12_RECT rc = scissor_of(x);

        put(x, R_SCISSOR, &rc, sizeof(rc));
    }
    if (x->dirty & D_FACTOR) {
        put(x, R_FACTOR, x->factor, sizeof(x->factor));
    }
    if (x->dirty & D_REF) {
        put(x, R_REF, &x->ref, sizeof(x->ref));
    }
    if (x->dirty & D_TOPOLOGY) {
        put(x, R_TOPOLOGY, &x->topology, sizeof(x->topology));
    }
    if (x->dirty & D_VB) {
        D3D12_VERTEX_BUFFER_VIEW v[16];

        vertex_views(x, v);
        put(x, R_VB, v, x->vb_top * sizeof(v[0]));
    }
    if (indexed && (x->dirty & D_IB) && x->ib && x->ib->pages.n) {
        D3D12_INDEX_BUFFER_VIEW v;

        v.BufferLocation = x->ib->pages.p[x->ib->pages.cur].va;
        v.SizeInBytes = (UINT)x->ib->size;
        v.Format = DXGI_FORMAT_R32_UINT;
        put(x, R_IB, &v, sizeof(v));
        x->dirty &= ~D_IB;
    }
    x->dirty &= D_IB;
    return true;
}

/* The draw that apply() found late, in its place among the commands. What it
 * reads is kept with what the open list does. */
static void late_draw(X12 *x, bool indexed, unsigned count,
                      unsigned instances, unsigned start, int base,
                      unsigned start_instance)
{
    X12Late *l;
    unsigned i;

    if (x->late_w - x->late_r == X12_LATES) {
        st_waits[W_RECORDER]++;
        late_finish(x);
        rec_tell(x);
        rec_wait(x, x->cw);
        late_run(x);
    }
    record(x);
    l = &x->late[x->late_w % X12_LATES];
    memset(l, 0, sizeof(*l));
    pso_key(x, &l->key);
    recipe_of(x, &l->key, &l->r);
    l->front = x->front;
    if (l->front) {
        l->front->refs++;
    } else {
        hold(&l->vs, x->vs);
        hold(&l->gs, x->gs);
        hold(&l->ps, x->ps);
    }
    hold(&l->rt, x->rt);
    hold(&l->rt2, x->rt ? x->rt2 : NULL);
    hold(&l->ds, x->ds);
    for (i = 0; i < 2 && !l->front; i++) {
        l->cb[i] = cb_place(x, x->cb[i]);
    }
    srv_table(x);
    sampler_table(x);
    l->srv_table = x->srv_table;
    l->sampler_table = x->sampler_table;
    vertex_views(x, l->vb);
    if (indexed && x->ib && x->ib->pages.n) {
        l->ib.BufferLocation = x->ib->pages.p[x->ib->pages.cur].va;
        l->ib.SizeInBytes = (UINT)x->ib->size;
        l->ib.Format = DXGI_FORMAT_R32_UINT;
    }
    l->vp = x->vp;
    l->sc = scissor_of(x);
    memcpy(l->factor, x->factor, sizeof(l->factor));
    l->ref = x->ref;
    l->topology = x->topology;
    l->indexed = indexed;
    l->count = count;
    l->instances = instances;
    l->start = start;
    l->start_instance = start_instance;
    l->base = base;
    put(x, R_LATE, &x->late_w, sizeof(x->late_w));
    x->late_w++;
    /* it leaves its own state bound */
    x->dirty = D_ALL;
    x->list_pso = NULL;
    x->cb_set[0] = x->cb_set[1] = 0;
    st_late++;
    /* the flag, then the look: a state made in between is seen here, or its
     * worker sees the flag */
    retro_atomic_store_relaxed_int(&pso_line, 1);
    retro_atomic_thread_fence_seq_cst();
    x12_behind(x);
}

/* The draw's shaders, if they are built by now: it is then as any other of
 * these. Its constants go where only these do, as this may run while a page
 * of the others' is being found. 1, 0: not yet, -1: never. */
static int late_front(X12 *x, X12Late *l)
{
    X12Built b;
    unsigned i, n;
    int ret;

    memset(&b, 0, sizeof(b));
    ret = l->front->build(l->front, &b);
    if (ret <= 0) {
        return ret;
    }
    hold(&l->vs, b.vs);
    hold(&l->gs, b.gs);
    hold(&l->ps, b.ps);
    l->key.vs = l->vs->o.id;
    l->key.gs = l->gs ? l->gs->o.id : 0;
    l->key.ps = l->ps->o.id;
    l->r.vs = l->vs->hash;
    l->r.gs = l->gs ? l->gs->hash : 0;
    l->r.ps = l->ps->hash;
    /* the layout as it is made for these: of the attributes they read */
    for (i = n = 0; i < l->r.n; i++) {
        if (b.input_mask & (1u << l->r.el[i][0])) {
            memmove(l->r.el[n++], l->r.el[i], sizeof(l->r.el[0]));
        }
    }
    memset(l->r.el[n], 0, (16 - n) * sizeof(l->r.el[0]));
    l->r.n = n;
    for (i = 0; i < 2; i++) {
        ID3D12Resource *res;
        UINT64 offset;
        uint8_t *to = b.cb_size[i]
            ? pages_alloc(x, &x->late_pages, (b.cb_size[i] + 255) &
                          ~(size_t)255, 256, &res, &offset)
            : NULL;

        l->cb[i] = x->zero_va;
        if (to) {
            memcpy(to, b.cb[i], b.cb_size[i]);
            l->cb[i] = x->late_pages.p[x->late_pages.cur].va + offset;
        }
    }
    l->front->refs--;
    l->front = NULL;
    return 1;
}

static void late_free(X12Late *l)
{
    if (l->front) {
        l->front->refs--;
        l->front = NULL;
    }
    hold(&l->rt, NULL);
    hold(&l->rt2, NULL);
    hold(&l->ds, NULL);
    hold(&l->vs, NULL);
    hold(&l->gs, NULL);
    hold(&l->ps, NULL);
}

/* The late draws whose states have come: the recorder may do them, in
 * order. Those it has done are let go of. Whether none waits for a state. */
static bool late_run(X12 *x)
{
    unsigned done, had = x->late_ok;

    if (x->running) {
        return false;
    }
    x->running = true;
    while (x->late_ok != x->late_w) {
        X12Late *l = &x->late[x->late_ok % X12_LATES];
        X12Pso *p;
        int front = l->front ? late_front(x, l) : 1;

        if (!front) {
            break;
        }
        if (front > 0) {
            p = pso_find(x, &l->key);
            if (!p && !pso_coming(&l->key) &&
                pso_ask(x, &l->key, &l->r, l->vs, l->gs, l->ps)) {
                p = pso_find(x, &l->key);
            }
            if (!p) {
                break;
            }
            l->pso = p->pso;
        }
        x->late_ok++;
    }
    if (x->late_ok != had) {
        /* and what late_front() wrote for them, as in rec_tell() */
        retro_atomic_thread_fence_seq_cst();
        retro_atomic_store_release_int(&x->late_ready, (int)x->late_ok);
        if (x->rec_thread) {
            retro_eventcount_notify(&x->rec_ec);
        } else {
            rec_run(x);
        }
    }
    done = (unsigned)retro_atomic_load_acquire_int(&x->late_done);
    while (x->late_r != done) {
        late_free(&x->late[x->late_r++ % X12_LATES]);
    }
    if (x->late_ok == x->late_w && retro_atomic_load_relaxed_int(&pso_line)) {
        retro_atomic_store_relaxed_int(&pso_line, 0);
    }
    x->running = false;
    return x->late_ok == x->late_w;
}

static void late_finish(X12 *x)
{
    while (x->late_ok != x->late_w && !x->running) {
        int key = retro_eventcount_prepare_wait(&pso_made);

        pso_land(x);
        if (late_run(x)) {
            retro_eventcount_cancel_wait(&pso_made);
            break;
        }
        st_waits[W_STATES]++;
        retro_eventcount_commit_wait(&pso_made, key);
    }
}

/* until the recorder is through with the commands up to there */
static void rec_wait(X12 *x, unsigned upto)
{
    int64_t from = 0;

    x->cw_done = (unsigned)retro_atomic_load_acquire_int(&x->rec_out);
    while ((int)(x->cw_done - upto) < 0) {
        int key;

        if (!from) {
            from = cost_now();
            rec_tell(x);
            late_finish(x);
        }
        key = retro_eventcount_prepare_wait(&pso_made);
        x->cw_done = (unsigned)retro_atomic_load_acquire_int(&x->rec_out);
        if ((int)(x->cw_done - upto) >= 0 || !x->rec_thread) {
            retro_eventcount_cancel_wait(&pso_made);
            break;
        }
        retro_eventcount_commit_wait(&pso_made, key);
    }
    if (from) {
        st_waits[W_RECORDER]++;
        pgraph_d3d11_cost(COST_GPU, from);
    }
}

/* --- The recorder ----------------------------------------------------------
 *
 * What follows, up to the next such line, is on its thread. It reads the
 * ring, what a late draw that may go has in it, and what of the device never
 * changes. */

/* a list whose commands the GPU is through with; it waits for one when all
 * there may be are out */
static ID3D12GraphicsCommandList *rec_open(X12 *x)
{
    unsigned done = (unsigned)ID3D12Fence_GetCompletedValue(x->fence), i;
    ID3D12DescriptorHeap *heaps[2];
    ID3D12GraphicsCommandList *l;

    for (i = 0; i < x->n_list; i++) {
        if ((int)(done - x->list[i].fence) >= 0) {
            break;
        }
    }
    if (i == x->n_list && (i == X12_ALLOCATORS || !list_make(x))) {
        i = (x->cur_list + 1) % x->n_list;
        if (SUCCEEDED(ID3D12Fence_SetEventOnCompletion(
                x->fence, x->list[i].fence, x->rec_event))) {
            WaitForSingleObject(x->rec_event, 2000);
        }
    }
    x->cur_list = i;
    l = x->list[i].l;
    ID3D12CommandAllocator_Reset(x->list[i].a);
    ID3D12GraphicsCommandList_Reset(l, x->list[i].a, NULL);
    heaps[0] = x->vis_srv;
    heaps[1] = x->vis_sampler;
    ID3D12GraphicsCommandList_SetGraphicsRootSignature(l, x->root);
    ID3D12GraphicsCommandList_SetDescriptorHeaps(l, 2, heaps);
    x->list_open = true;
    return l;
}

static void rec_targets(ID3D12GraphicsCommandList *c, const X12Targets *t)
{
    ID3D12GraphicsCommandList_OMSetRenderTargets(
        c, t->n, t->n ? t->rt : NULL, FALSE, t->depth ? &t->ds : NULL);
}

static void rec_late(X12 *x, ID3D12GraphicsCommandList *c, const X12Late *l)
{
    D3D12_GPU_DESCRIPTOR_HANDLE h;
    X12Targets t;
    unsigned i;

    targets_of(x, l->rt, l->rt2, l->ds, &t);
    rec_targets(c, &t);
    ID3D12GraphicsCommandList_SetPipelineState(c, l->pso);
    for (i = 0; i < 2; i++) {
        ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(
            c, i, l->cb[i]);
    }
    h.ptr = l->srv_table;
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(c, 2, h);
    h.ptr = l->sampler_table;
    ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(c, 3, h);
    ID3D12GraphicsCommandList_RSSetViewports(c, 1, &l->vp);
    ID3D12GraphicsCommandList_RSSetScissorRects(c, 1, &l->sc);
    ID3D12GraphicsCommandList_OMSetBlendFactor(c, l->factor);
    ID3D12GraphicsCommandList_OMSetStencilRef(c, l->ref);
    ID3D12GraphicsCommandList_IASetPrimitiveTopology(
        c, (D3D12_PRIMITIVE_TOPOLOGY)l->topology);
    ID3D12GraphicsCommandList_IASetVertexBuffers(c, 0, 16, l->vb);
    if (l->indexed) {
        ID3D12GraphicsCommandList_IASetIndexBuffer(c, &l->ib);
        ID3D12GraphicsCommandList_DrawIndexedInstanced(
            c, l->count, l->instances, l->start, l->base, l->start_instance);
    } else {
        ID3D12GraphicsCommandList_DrawInstanced(c, l->count, l->instances,
                                                l->start, l->start_instance);
    }
}

/* What is in the ring, up to a late draw that may not go yet. Whether there
 * was anything. */
static bool rec_run(X12 *x)
{
    unsigned at = (unsigned)retro_atomic_load_relaxed_int(&x->rec_out);
    unsigned from = at, told = at;
    unsigned end = (unsigned)retro_atomic_load_acquire_int(&x->rec_in);
    ID3D12GraphicsCommandList *c = x->list[x->cur_list].l;

    while (at != end) {
        const uint32_t *w = &x->ring[at & (X12_RING - 1)];
        unsigned op = *w & 0xff, words = *w >> 8, v = words > 1 ? w[1] : 0;
        union {
            D3D12_RESOURCE_BARRIER barrier;
            X12CopyTexture copy;
            ID3D12Resource *both[2];
            X12ClearRt rt;
            X12ClearDs ds;
            X12Targets targets;
            ID3D12PipelineState *pso;
            X12Root root;
            D3D12_VIEWPORT vp;
            D3D12_RECT sc;
            float factor[4];
            D3D12_VERTEX_BUFFER_VIEW vb[16];
            D3D12_INDEX_BUFFER_VIEW ib;
            X12DrawArgs draw;
        } u;

        if (op != R_WRAP && words > 1) {
            memcpy(&u, w + 1, (words - 1) * 4);
        }
        switch (op) {
        case R_OPEN:
            c = rec_open(x);
            break;
        case R_CLOSE:
            ID3D12GraphicsCommandList_Close(c);
            x->list_open = false;
            x->list[x->cur_list].fence = v;
            ID3D12CommandQueue_ExecuteCommandLists(x->queue, 1,
                                                   (ID3D12CommandList **)&c);
            ID3D12CommandQueue_Signal(x->queue, x->fence, v);
            break;
        case R_BARRIER:
            ID3D12GraphicsCommandList_ResourceBarrier(c, 1, &u.barrier);
            break;
        case R_QUERY_BEGIN:
            ID3D12GraphicsCommandList_BeginQuery(
                c, x->qheap, D3D12_QUERY_TYPE_OCCLUSION, v);
            break;
        case R_QUERY_END:
            ID3D12GraphicsCommandList_EndQuery(
                c, x->qheap, D3D12_QUERY_TYPE_OCCLUSION, v);
            ID3D12GraphicsCommandList_ResolveQueryData(
                c, x->qheap, D3D12_QUERY_TYPE_OCCLUSION, v, 1, x->qread,
                (UINT64)v * 8);
            break;
        case R_TIME:
            ID3D12GraphicsCommandList_EndQuery(
                c, x->theap, D3D12_QUERY_TYPE_TIMESTAMP, v * 2);
            break;
        case R_TIMES:
            ID3D12GraphicsCommandList_EndQuery(
                c, x->theap, D3D12_QUERY_TYPE_TIMESTAMP, v * 2 + 1);
            ID3D12GraphicsCommandList_ResolveQueryData(
                c, x->theap, D3D12_QUERY_TYPE_TIMESTAMP, v * 2, 2, x->tread,
                (UINT64)v * 16);
            break;
        case R_COPY_TEXTURE:
            ID3D12GraphicsCommandList_CopyTextureRegion(
                c, &u.copy.to, 0, 0, 0, &u.copy.from, NULL);
            break;
        case R_COPY:
            ID3D12GraphicsCommandList_CopyResource(c, u.both[0], u.both[1]);
            break;
        case R_CLEAR_RT:
            ID3D12GraphicsCommandList_ClearRenderTargetView(
                c, u.rt.rt, u.rt.rgba, 0, NULL);
            break;
        case R_CLEAR_DS:
            ID3D12GraphicsCommandList_ClearDepthStencilView(
                c, u.ds.ds, u.ds.flags, u.ds.depth, u.ds.stencil, 0, NULL);
            break;
        case R_TARGETS:
            rec_targets(c, &u.targets);
            break;
        case R_PSO:
            ID3D12GraphicsCommandList_SetPipelineState(c, u.pso);
            break;
        case R_CB:
            ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(
                c, u.root.slot, u.root.at);
            break;
        case R_TABLE: {
            D3D12_GPU_DESCRIPTOR_HANDLE h;

            h.ptr = u.root.at;
            ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(
                c, u.root.slot, h);
            break;
        }
        case R_VIEWPORT:
            ID3D12GraphicsCommandList_RSSetViewports(c, 1, &u.vp);
            break;
        case R_SCISSOR:
            ID3D12GraphicsCommandList_RSSetScissorRects(c, 1, &u.sc);
            break;
        case R_FACTOR:
            ID3D12GraphicsCommandList_OMSetBlendFactor(c, u.factor);
            break;
        case R_REF:
            ID3D12GraphicsCommandList_OMSetStencilRef(c, v);
            break;
        case R_TOPOLOGY:
            ID3D12GraphicsCommandList_IASetPrimitiveTopology(
                c, (D3D12_PRIMITIVE_TOPOLOGY)v);
            break;
        case R_VB:
            ID3D12GraphicsCommandList_IASetVertexBuffers(
                c, 0, (words - 1) * 4 / sizeof(u.vb[0]), u.vb);
            break;
        case R_IB:
            ID3D12GraphicsCommandList_IASetIndexBuffer(c, &u.ib);
            break;
        case R_DRAW:
            ID3D12GraphicsCommandList_DrawInstanced(
                c, u.draw.count, u.draw.instances, u.draw.start,
                u.draw.start_instance);
            break;
        case R_DRAW_INDEXED:
            ID3D12GraphicsCommandList_DrawIndexedInstanced(
                c, u.draw.count, u.draw.instances, u.draw.start, u.draw.base,
                u.draw.start_instance);
            break;
        case R_LATE: {
            const X12Late *l = &x->late[v % X12_LATES];

            if ((int)((unsigned)retro_atomic_load_acquire_int(
                          &x->late_ready) - v) <= 0) {
                end = at; /* it stays the next */
                continue;
            }
            if (l->pso) {
                rec_late(x, c, l);
            }
            retro_atomic_store_release_int(&x->late_done, (int)(v + 1));
            break;
        }
        default: /* R_WRAP */
            break;
        }
        at += words;
        if (at - told >= X12_RING_ROOM) {
            told = at;
            retro_atomic_store_release_int(&x->rec_out, (int)at);
        }
    }
    retro_atomic_store_release_int(&x->rec_out, (int)at);
    return at != from;
}

static void rec_thread(void *arg)
{
    X12 *x = arg;
    int64_t from = cost_now(), busy = 0;

    for (;;) {
        int key;

        if (rec_run(x)) {
            retro_eventcount_notify(&pso_made); /* rec_wait() */
            continue;
        }
        key = retro_eventcount_prepare_wait(&x->rec_ec);
        if (rec_run(x)) {
            retro_eventcount_cancel_wait(&x->rec_ec);
            retro_eventcount_notify(&pso_made);
            continue;
        }
        if (retro_atomic_load_acquire_int(&x->rec_quit)) {
            retro_eventcount_cancel_wait(&x->rec_ec);
            break;
        }
        busy += cost_now() - from;
        retro_atomic_store_relaxed_int(&st_recorder, (int)(busy / 1000));
        retro_eventcount_commit_wait(&x->rec_ec, key);
        from = cost_now();
    }
}

/* --- Late draws and draws -------------------------------------------------- */

void x12_late_shaders(void *xv, X12Front *f)
{
    ((X12 *)xv)->front = f;
}

void x12_settle(void *xv)
{
    X12 *x = xv;

    wait_for(x, pending(x), W_END);
}

void x12_draw(void *xv, unsigned count, unsigned start, int indexed, int base)
{
    X12 *x = xv;
    bool late = false;

    if (!apply(x, indexed, &late)) {
        if (late) {
            late_draw(x, indexed, count, 1, start, base, 0);
        }
        return;
    }
    {
        X12DrawArgs d = { count, 1, start, 0, base };

        put(x, indexed ? R_DRAW_INDEXED : R_DRAW, &d, sizeof(d));
    }
    if (++x->draws % X12_EARLY_DRAWS == 0) {
        submit_early(x, X12_EARLY_DRAWS);
    }
}

void x12_draw_instanced(void *xv, unsigned count, unsigned instances,
                        unsigned start_instance)
{
    X12 *x = xv;
    bool late = false;

    if (apply(x, false, &late)) {
        X12DrawArgs d = { count, instances, 0, start_instance, 0 };

        put(x, R_DRAW, &d, sizeof(d));
        x->draws++;
    } else if (late) {
        late_draw(x, false, count, instances, 0, 0, start_instance);
    }
}

void x12_clear_color(void *xv, void *rtv, const float *rgba)
{
    X12 *x = xv;
    X12View *v = rtv;
    X12ClearRt c;

    transition(x, v->tex, D3D12_RESOURCE_STATE_RENDER_TARGET);
    c.rt = heap_at(&x->rtv, v->index);
    memcpy(c.rgba, rgba, sizeof(c.rgba));
    record(x);
    put(x, R_CLEAR_RT, &c, sizeof(c));
}

void x12_clear_depth(void *xv, void *dsv, unsigned flags, float depth,
                     unsigned stencil)
{
    X12 *x = xv;
    X12View *v = dsv;
    X12ClearDs c;

    if (v->format == DXGI_FORMAT_D16_UNORM) {
        flags &= ~(unsigned)D3D12_CLEAR_FLAG_STENCIL;
    }
    if (!flags) {
        return;
    }
    transition(x, v->tex, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    memset(&c, 0, sizeof(c));
    c.ds = heap_at(&x->dsv, v->index);
    c.flags = (D3D12_CLEAR_FLAGS)flags;
    c.depth = depth;
    c.stencil = (UINT8)stencil;
    record(x);
    put(x, R_CLEAR_DS, &c, sizeof(c));
}

/* --- Queries ---------------------------------------------------------------- */

HRESULT x12_query(void *xv, void **out)
{
    static unsigned next;
    X12Query *q = obj_new(xv, X12_QUERY, sizeof(*q));

    q->slots[0] = next++ % X12_QUERIES;
    *out = q;
    return S_OK;
}

void x12_query_begin(void *xv, void *qv)
{
    X12 *x = xv;
    X12Query *q = qv;

    q->n = 1;
    x->q_open = q;
    query_segment_begin(x, q);
}

void x12_query_end(void *xv, void *qv)
{
    X12 *x = xv;
    X12Query *q = qv;

    if (x->q_open == q) {
        query_segment_end(x, q);
        x->q_open = NULL;
    }
}

HRESULT x12_query_data(void *xv, void *qv, void *data)
{
    X12 *x = xv;
    X12Query *q = qv;
    uint64_t sum = 0, *p = NULL;
    D3D12_RANGE none = { 0, 0 };
    unsigned i;

    if (!q->n || x->q_open == q) {
        return S_FALSE;
    }
    if ((int)(q->fence - x->submitted) > 0) {
        submit(x); /* as asking does on Direct3D 11 */
    }
    if ((int)(completed(x) - q->fence) < 0) {
        return S_FALSE;
    }
    if (FAILED(ID3D12Resource_Map(x->qread, 0, NULL, (void **)&p))) {
        return E_FAIL;
    }
    for (i = 0; i < q->n; i++) {
        sum += p[q->slots[i]];
    }
    ID3D12Resource_Unmap(x->qread, 0, &none);
    memcpy(data, &sum, 8);
    return S_OK;
}

/* --- Objects ---------------------------------------------------------------- */

void x12_addref(void *o)
{
    InterlockedIncrement(&((X12Obj *)o)->refs);
}

static bool x12_in_vram; /* the last device's gpu_upload */

/* The counters above into the log, when the renderer goes */
void x12_report(void)
{
    info_report("nv2a: d3d12: %u submits, %u waits for the GPU (retired %u, "
                "recorder %u, upload pages %u, readbacks %u, texture "
                "tables %u, sampler tables %u)",
                st_submits,
                st_waits[W_RETIRE] + st_waits[W_RECORDER] +
                    st_waits[W_PAGE] + st_waits[W_READBACK] +
                    st_waits[W_SRV_TABLES] + st_waits[W_SAMPLER_TABLES],
                st_waits[W_RETIRE], st_waits[W_RECORDER], st_waits[W_PAGE],
                st_waits[W_READBACK], st_waits[W_SRV_TABLES],
                st_waits[W_SAMPLER_TABLES]);
    info_report("nv2a: d3d12: pipeline states: %u made at a draw, %u of "
                "them with shaders not compiled yet; %u made ahead, %u "
                "more from the game's seed",
                st_pso_cold + st_pso_warm, st_pso_cold, st_pso_ahead,
                st_pso_seeded);
    info_report("nv2a: d3d12: pipeline states made in case: %u for %u "
                "shader sets, %u drawn with", st_case, st_sets,
                st_case_drawn);
    info_report("nv2a: d3d12: for want of a pipeline state or shaders: %u "
                "draws with a pipeline state like theirs, %u left out",
                st_near, st_left_out);
    info_report("nv2a: d3d12: textures: %u with memory of their own, %u "
                "placed in %u blocks, %u taken from those let go of",
                st_tex, st_tex_placed, st_blocks, st_tex_spare);
    info_report("nv2a: d3d12: %u draws kept until their pipeline state came, "
                "%u waits for one to read back; %u lists submitted early; "
                "constants and vertices in %s memory",
                st_late, st_waits[W_STATES], st_early,
                x12_in_vram ? "the GPU's" : "the system's");
    info_report("nv2a: d3d12: the recorder thread made the lists: %u ms of "
                "work", (unsigned)retro_atomic_load_relaxed_int(&st_recorder));
    st_late = st_early = 0;
    memset(st_waits, 0, sizeof(st_waits));
    st_submits = st_pso_cold = st_pso_warm = st_pso_ahead = 0;
    st_case = st_case_drawn = st_sets = st_near = st_left_out = 0;
    st_pso_seeded = st_tex = st_tex_spare = st_tex_placed = 0;
}

static void device_free(X12 *x)
{
    unsigned i;

    x12_clear_state(x);
    wait_for(x, pending(x), W_END); /* late draws and all */
    /* the worker's jobs point into this device */
    while (pso_land(x)) {
        Sleep(1);
    }
    wait_for(x, pending(x), W_END);
    if (x->rec_thread) {
        retro_atomic_store_release_int(&x->rec_quit, 1);
        retro_eventcount_notify(&x->rec_ec);
        sthread_join(x->rec_thread);
        x->rec_thread = NULL;
        retro_eventcount_free(&x->rec_ec);
    }
    late_run(x); /* those it did are let go of */
    for (i = 0; i < X12_PSOS; i++) {
        if (x->psos[i].pso) {
            ID3D12PipelineState_Release(x->psos[i].pso);
        }
    }
    for (i = 0; i < x->n_parked; i++) {
        ID3D12Resource_Release(x->parked[i].t->res);
        g_free(x->parked[i].t);
    }
    while (x->n_spare) {
        spare_drop(x);
    }
    for (i = 0; i < x->n_set; i++) {
        x12_release(x->set[i].vs);
        if (x->set[i].gs) {
            x12_release(x->set[i].gs);
        }
        x12_release(x->set[i].ps);
    }
    g_free(x->set);
    g_free(x->seeded_id);
    g_free(x->recipe_id);
    for (i = 0; x->seeded &&
                i < (unsigned)retro_atomic_load_relaxed_int(&x->n_seeded);
         i++) {
        if (x->seeded[i].pso) {
            ID3D12PipelineState_Release(x->seeded[i].pso);
        }
    }
    g_free(x->seeded);
    g_free(x->known);
    for (i = 0; i < x->n_recipes; i++) {
        ID3D12PipelineState_Release(x->recipe_pso[i]);
    }
    g_free(x->recipe_pso);
    g_free(x->recipes);
    pages_free(x, &x->cb_pages);
    pages_free(x, &x->up_pages);
    pages_free(x, &x->late_pages);
    x->completed = x->submitted + 1;
    retire_drain(x);
#define X12_DROP(p) \
    do { \
        if (p) { \
            ((IUnknown *)(p))->lpVtbl->Release((IUnknown *)(p)); \
        } \
    } while (0)
    block_land(x);
    for (i = 0; i < x->n_block; i++) {
        X12_DROP(x->block[i].heap);
    }
    X12_DROP(x->zero);
    X12_DROP(x->qread);
    X12_DROP(x->tread);
    X12_DROP(x->theap);
    X12_DROP(x->qheap);
    X12_DROP(x->vis_srv);
    X12_DROP(x->vis_sampler);
    X12_DROP(x->rtv.heap);
    X12_DROP(x->dsv.heap);
    X12_DROP(x->srv.heap);
    X12_DROP(x->sampler.heap);
    g_free(x->rtv.free);
    g_free(x->dsv.free);
    g_free(x->srv.free);
    g_free(x->sampler.free);
    X12_DROP(x->root);
    if (x->list_open) {
        ID3D12GraphicsCommandList_Close(x->list[x->cur_list].l);
    }
    for (i = 0; i < x->n_list; i++) {
        X12_DROP(x->list[i].l);
        X12_DROP(x->list[i].a);
    }
    g_free(x->late);
    g_free(x->ring);
    if (x->rec_event) {
        CloseHandle(x->rec_event);
    }
    if (x->shared) {
        x->shared->fence = NULL;
    }
    X12_DROP(x->fence);
    X12_DROP(x->queue);
    X12_DROP(x->dev);
    if (x->flip_wait) {
        /* and none is running after this */
        UnregisterWaitEx(x->flip_wait, INVALID_HANDLE_VALUE);
    }
    if (x->flip_event) {
        CloseHandle(x->flip_event);
    }
    if (x->event) {
        CloseHandle(x->event);
    }
    g_free(x);
}

void x12_release(void *ov)
{
    X12Obj *o = ov;
    X12 *x = o->x;
    unsigned i;

    if (InterlockedDecrement(&o->refs) > 0) {
        return;
    }
    switch (o->kind) {
    case X12_DEVICE:
        device_free((X12 *)o);
        return;
    case X12_TEX: {
        X12Tex *t = ov;

        retire(x, t->rb);
        g_free(t->shadow);
        if (t->frame) {
            for (i = 0; i < ARRAY_SIZE(x->frames); i++) {
                if (x->frames[i] == t) {
                    x->frames[i] = NULL;
                }
            }
            /* the frontend may still be reading it */
            if (x->n_parked < X12_PARKED) {
                x->parked[x->n_parked].t = t;
                x->parked[x->n_parked++].at = x->flushes;
                return;
            }
            retire(x, t->res);
        } else {
            spare_keep(x, t);
        }
        break;
    }
    case X12_BUFFER:
        pages_free(x, &((X12Buffer *)ov)->pages);
        g_free(((X12Buffer *)ov)->shadow);
        break;
    case X12_RTV:
    case X12_DSV:
    case X12_SRV: {
        X12View *v = ov;
        X12Heap *h = o->kind == X12_RTV ? &x->rtv
                     : o->kind == X12_DSV ? &x->dsv : &x->srv;

        if (o->kind == X12_SRV) {
            h->free[h->nfree++] = v->index; /* only ever copied from here */
        } else {
            /* the recorder may be about to read it */
            unsigned k = x->let_go_w++ % X12_LET_GO;

            x->let_go[k].h = h;
            x->let_go[k].index = v->index;
            x->let_go[k].at = x->cw;
        }
        x12_release(v->tex);
        break;
    }
    case X12_SAMPLER:
        x->sampler.free[x->sampler.nfree++] = ((X12StateObj *)ov)->index;
        break;
    case X12_BLEND:
        pso_purge(x, offsetof(X12PsoKey, blend) / sizeof(unsigned), o->id);
        break;
    case X12_DEPTH:
        pso_purge(x, offsetof(X12PsoKey, depth) / sizeof(unsigned), o->id);
        break;
    case X12_RASTER:
        pso_purge(x, offsetof(X12PsoKey, raster) / sizeof(unsigned), o->id);
        break;
    case X12_LAYOUT:
        pso_purge(x, offsetof(X12PsoKey, layout) / sizeof(unsigned), o->id);
        break;
    case X12_SHADER:
        if (((X12Shader *)ov)->used) {
            pso_purge(x, offsetof(X12PsoKey, vs) / sizeof(unsigned), o->id);
            pso_purge(x, offsetof(X12PsoKey, gs) / sizeof(unsigned), o->id);
            pso_purge(x, offsetof(X12PsoKey, ps) / sizeof(unsigned), o->id);
        }
        break;
    default:
        break;
    }
    g_free(o);
}

/* Without the thread, or with XEMU_D3D12_RECORDER=0 (a test's), the draw
 * thread makes the lists itself. */
static void rec_start(X12 *x)
{
    const char *set = getenv("XEMU_D3D12_RECORDER");

    x->rec_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    /* the workers' eventcount is what the draw thread waits on for it */
    if ((set && !atoi(set)) || !pso_n_workers || !x->rec_event ||
        !retro_eventcount_init(&x->rec_ec)) {
        return;
    }
    x->rec_thread = sthread_create(rec_thread, x);
    if (!x->rec_thread) {
        retro_eventcount_free(&x->rec_ec);
    }
}

void *x12_create(void *device, void *shared)
{
    X12 *x = g_malloc0(sizeof(*x));
    D3D12_COMMAND_QUEUE_DESC qd;
    D3D12_QUERY_HEAP_DESC qh;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv;
    D3D12_SAMPLER_DESC sd;
    unsigned i;
    bool ok;

    x->o.kind = X12_DEVICE;
    x->o.refs = 2;
    x->o.x = x;
    x->dev = device;
    x->shared = shared;
    ID3D12Device_AddRef(x->dev);
    memset(&qd, 0, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ok = SUCCEEDED(ID3D12Device_CreateCommandQueue(
             x->dev, &qd, &x12_IID_CommandQueue, (void **)&x->queue)) &&
         SUCCEEDED(ID3D12Device_CreateFence(x->dev, 0, D3D12_FENCE_FLAG_NONE,
                                            &x12_IID_Fence,
                                            (void **)&x->fence)) &&
         list_make(x);
    for (i = 1; ok && i < X12_LISTS_AHEAD; i++) {
        list_make(x);
    }
    x->event = CreateEventA(NULL, FALSE, FALSE, NULL);
    x->root = ok ? make_root(x) : NULL;
    if (!x->root) {
        error_report("nv2a: d3d12: the device has no queue for the renderer");
        x->o.refs = 1;
        x->shared = NULL;
        g_free(x); /* what was made is the process's to lose: startup */
        return NULL;
    }
    x->late = g_malloc0_n(X12_LATES, sizeof(*x->late));
    x->ring = g_malloc0_n(X12_RING, sizeof(*x->ring));
    memset(x->ring, 0xff, X12_RING * sizeof(*x->ring)); /* there, not later */
    x->gpu_upload = x12_in_vram = gpu_upload_there(x);
    heap_init(x, &x->rtv, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2048);
    heap_init(x, &x->dsv, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1024);
    heap_init(x, &x->srv, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 16384);
    heap_init(x, &x->sampler, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2048);
    x->vis_srv = make_heap(x, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                           X12_SRV_TABLES * 4, true);
    x->vis_sampler = make_heap(x, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,
                               X12_SAMPLER_TABLES * 4, true);
    x->vis_srv_cpu = heap_cpu_start(x->vis_srv);
    x->vis_srv_gpu = heap_gpu_start(x->vis_srv);
    x->vis_sampler_cpu = heap_cpu_start(x->vis_sampler);
    x->vis_sampler_gpu = heap_gpu_start(x->vis_sampler);

    memset(&sv, 0, sizeof(sv));
    sv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sv.Texture2D.MipLevels = 1;
    x->null_srv = heap_take(x, &x->srv);
    ID3D12Device_CreateShaderResourceView(x->dev, NULL, &sv,
                                          heap_at(&x->srv, x->null_srv));
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW =
        D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    x->null_sampler = heap_take(x, &x->sampler);
    ID3D12Device_CreateSampler(x->dev, &sd,
                               heap_at(&x->sampler, x->null_sampler));

    x->cb_pages.size = X12_CB_PAGE;
    {
        /* a test's: small pages, started over within a few draws */
        const char *small = getenv("XEMU_D3D12_CB_PAGE");

        if (small && atoi(small) >= 65536) {
            x->cb_pages.size = (size_t)atoi(small);
        }
        small = getenv("XEMU_D3D12_SLOW_PSO");
        x->slow_pso = small ? (unsigned)atoi(small) : 0;
    }
    x->up_pages.size = X12_UPLOAD_PAGE;
    x->late_pages.size = X12_LATE_PAGE;
    x->zero = make_buffer(x, 65536, D3D12_HEAP_TYPE_UPLOAD,
                          D3D12_RESOURCE_STATE_GENERIC_READ);
    x->zero_va = x->zero ? ID3D12Resource_GetGPUVirtualAddress(x->zero) : 0;
    /* the first pages now, not at a draw */
    pages_ahead(x, &x->cb_pages, 4);
    pages_ahead(x, &x->up_pages, 3);
    pages_ahead(x, &x->late_pages, 1);

    memset(&qh, 0, sizeof(qh));
    qh.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
    qh.Count = X12_QUERY_SLOTS;
    ID3D12Device_CreateQueryHeap(x->dev, &qh, &x12_IID_QueryHeap,
                                 (void **)&x->qheap);
    if (SUCCEEDED(ID3D12CommandQueue_GetTimestampFrequency(x->queue,
                                                           &x->tfreq)) &&
        x->tfreq) {
        qh.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        qh.Count = X12_TIMES * 2;
        x->tread = make_buffer(x, X12_TIMES * 16, D3D12_HEAP_TYPE_READBACK,
                               D3D12_RESOURCE_STATE_COPY_DEST);
        if (x->tread) {
            ID3D12Device_CreateQueryHeap(x->dev, &qh, &x12_IID_QueryHeap,
                                         (void **)&x->theap);
        }
    }
    x->qread = make_buffer(x, X12_QUERY_SLOTS * 8, D3D12_HEAP_TYPE_READBACK,
                           D3D12_RESOURCE_STATE_COPY_DEST);

    for (i = 0; i < X12_PSOS; i++) {
        x->psos[i].next = i + 1 < X12_PSOS ? (int)i + 1 : -1;
    }
    for (i = 0; i < X12_PSO_BUCKETS; i++) {
        x->pso_bucket[i] = -1;
    }
    x->recipes = g_malloc_n(X12_RECIPES, sizeof(X12Recipe));
    x->recipe_pso = g_malloc_n(X12_RECIPES, sizeof(x->recipe_pso[0]));
    x->seeded = g_malloc0_n(X12_RECIPES, sizeof(X12Seeded));
    x->known = g_malloc0_n(X12_KNOWN, sizeof(x->known[0]));
    x->set = g_malloc0_n(X12_SETS, sizeof(x->set[0]));
    x->seeded_id = g_malloc0_n(X12_RECIPES, sizeof(x->seeded_id[0]));
    x->recipe_id = g_malloc0_n(X12_RECIPES, sizeof(x->recipe_id[0]));
    pso_start();
    /* the first block now, the second on the worker once half is taken */
    x->block_next = block_make(x);
    retro_atomic_store_relaxed_int(&x->block_state, BLOCK_MADE);
    block_land(x);
    x->topology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    x->factor[0] = x->factor[1] = x->factor[2] = x->factor[3] = 1.0f;
    rec_start(x);
    list_open(x);
    {
        D3D11_TEXTURE2D_DESC td;
        D3D11_MAPPED_SUBRESOURCE m;
        void *tex = NULL, *dsv = NULL, *staging = NULL;

        memset(&td, 0, sizeof(td));
        td.Width = td.Height = 4;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R24G8_TYPELESS;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        x->probing = x->stencil_copies = true;
        if (SUCCEEDED(x12_tex(x, &td, 0, NULL, &tex))) {
            td.BindFlags = 0;
            td.Usage = D3D11_USAGE_STAGING;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            x12_view(x, X12_DSV, tex, DXGI_FORMAT_D24_UNORM_S8_UINT, &dsv);
            if (SUCCEEDED(x12_tex(x, &td, 0, NULL, &staging))) {
                x12_clear_depth(x, dsv, 3, 0.0f, 0xA5);
                x12_copy(x, staging, tex);
                x->stencil_copies =
                    SUCCEEDED(x12_map(x, staging, D3D11_MAP_READ, &m)) &&
                    ((const uint8_t *)m.pData)[3] == 0xA5;
                x12_release(staging);
            }
            x12_release(dsv);
            x12_release(tex);
        }
        x->probing = false;
        if (!x->stencil_copies) {
            error_report("nv2a: d3d12: this device does not copy the "
                         "stencil plane: a surface with more than one "
                         "stencil value in RAM is loaded without it");
        }
    }
    if (x->shared) {
        x->shared->fence = x->fence;
        retro_atomic_store_release_int(&x->shared->submitted, 0);
    }
    return x;
}
