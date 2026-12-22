/*
 * Geforce NV2A PGRAPH Direct3D renderer: motion vectors for the frontend's
 * temporal upscaler
 *
 * The NV2A is sent vertices and the constants its vertex stage turns them
 * into positions with; no camera is told apart from the rest. A surface's
 * motion is found by running the vertex stage twice: once as the draw has
 * it, and once with the constants the same draw had in the frame before,
 * matched by its shader state and how many draws with that state came
 * before it in the frame. The pixel stage writes the difference of the two
 * positions, in pixels, into a second target. The constants of the frame
 * before follow the draw's own in its constant buffer, in the same layout. Vertices the game moved on
 * the CPU stand still to this, as does a draw without a match.
 *
 * The shader stages are the generators', rewritten as text
 * (pgraph/glsl/motion.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"

#define MOTION_DRAWS 16384            /* a frame's, a power of two */
#define MOTION_ARENA (24u << 20)

retro_atomic_int_t pgraph_d3d11_motion_wanted;

typedef struct MotionDraw {
    const void *binding; /* NULL: free */
    unsigned nth;
    uint32_t offset, size;
} MotionDraw;

typedef struct MotionFrame {
    MotionDraw draws[MOTION_DRAWS];
    uint8_t *arena;
    size_t used;
} MotionFrame;

struct D3D11Motion {
    MotionFrame frames[2];
    unsigned cur;
    /* how many draws each binding made this frame */
    struct {
        const void *binding;
        unsigned n;
    } counts[1024];
    unsigned frame;
};

static unsigned slot_of(const void *binding, unsigned nth)
{
    uint64_t h = (uint64_t)(uintptr_t)binding * 0x9E3779B97F4A7C15ull;

    return (unsigned)((h >> 40) + nth * 2654435761u);
}

static MotionDraw *frame_find(MotionFrame *f, const void *binding,
                              unsigned nth, bool add)
{
    unsigned at = slot_of(binding, nth), tries;

    for (tries = 0; tries < 64; tries++) {
        MotionDraw *m = &f->draws[(at + tries) & (MOTION_DRAWS - 1)];

        if (!m->binding) {
            return add ? m : NULL;
        }
        if (m->binding == binding && m->nth == nth) {
            return m;
        }
    }
    return NULL;
}

void pgraph_d3d11_motion_init(PGRAPHD3D11State *r)
{
    r->mo = g_malloc0(sizeof(*r->mo));
    r->mo->frames[0].arena = g_malloc(MOTION_ARENA);
    r->mo->frames[1].arena = g_malloc(MOTION_ARENA);
}

void pgraph_d3d11_motion_finalize(PGRAPHD3D11State *r)
{
    if (r->mo) {
        g_free(r->mo->frames[0].arena);
        g_free(r->mo->frames[1].arena);
        g_free(r->mo);
        r->mo = NULL;
    }
}

/* The draw about to go, its vertex constants in ubo: kept for the next
 * frame. Returns what the same draw of the frame before had, or ubo. */
const uint8_t *pgraph_d3d11_motion_prev(PGRAPHD3D11State *r,
                                        const void *binding,
                                        const uint8_t *ubo, size_t size)
{
    struct D3D11Motion *mo = r->mo;
    MotionFrame *cur = &mo->frames[mo->cur], *prev = &mo->frames[!mo->cur];
    unsigned c = (unsigned)(((uintptr_t)binding >> 4) * 2654435761u) & 1023;
    unsigned tries, nth = 0;
    MotionDraw *m;

    for (tries = 0; tries < 16; tries++, c = (c + 1) & 1023) {
        if (!mo->counts[c].binding) {
            mo->counts[c].binding = binding;
        }
        if (mo->counts[c].binding == binding) {
            nth = mo->counts[c].n++;
            break;
        }
    }
    if (tries == 16) {
        return ubo;
    }
    if (cur->used + size <= MOTION_ARENA &&
        (m = frame_find(cur, binding, nth, true)) && !m->binding) {
        m->binding = binding;
        m->nth = nth;
        m->offset = (uint32_t)cur->used;
        m->size = (uint32_t)size;
        memcpy(cur->arena + cur->used, ubo, size);
        cur->used += size;
    }
    m = frame_find(prev, binding, nth, false);
    return m && m->size == size ? prev->arena + m->offset : ubo;
}

/* A frame was shown: its draws become the ones before */
void pgraph_d3d11_motion_frame(PGRAPHD3D11State *r)
{
    struct D3D11Motion *mo = r->mo;
    MotionFrame *f;

    mo->cur = !mo->cur;
    f = &mo->frames[mo->cur];
    memset(f->draws, 0, sizeof(f->draws));
    f->used = 0;
    memset(mo->counts, 0, sizeof(mo->counts));
    mo->frame++;
}

static float halton(unsigned i, unsigned base)
{
    float f = 1.0f, v = 0.0f;

    while (i) {
        f /= (float)base;
        v += f * (float)(i % base);
        i /= base;
    }
    return v;
}

/* this frame's sub-pixel offset, in pixels, each in [-0.5, 0.5] */
void pgraph_d3d11_motion_jitter(PGRAPHD3D11State *r, float *x, float *y)
{
    unsigned i = r->mo->frame % 16 + 1;

    *x = halton(i, 2) - 0.5f;
    *y = halton(i, 3) - 0.5f;
}

/* A stage of the generators' for a draw that writes motion vectors
 * (pgraph/glsl/motion.c) */
MString *pgraph_d3d11_motion_source(MString *src, GlslcStage stage)
{
    return pgraph_glsl_motion_source(
        src, stage == GLSLC_STAGE_VERTEX ? PGRAPH_MOTION_VERTEX
             : stage == GLSLC_STAGE_GEOMETRY ? PGRAPH_MOTION_GEOMETRY
                                             : PGRAPH_MOTION_FRAGMENT);
}
