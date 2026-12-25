/*
 * Geforce NV2A PGRAPH shader stages that write motion vectors (motion.c)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_GLSL_MOTION_H
#define HW_XBOX_NV2A_PGRAPH_GLSL_MOTION_H

#include "qemu/mstring.h"

enum {
    PGRAPH_MOTION_VERTEX,
    PGRAPH_MOTION_GEOMETRY,
    PGRAPH_MOTION_FRAGMENT
};

/* A stage of the generators' (Vulkan flavour) for a draw that writes
 * motion vectors. Takes src; returns it where the stage has not the shape
 * expected. */
MString *pgraph_glsl_motion_source(MString *src, int stage);

typedef struct PgraphMotion PgraphMotion;

PgraphMotion *pgraph_motion_new(void);
void pgraph_motion_free(PgraphMotion *mo);
/* How a draw writes its motion vectors, from its NV_PGRAPH_BLEND. What is
 * laid over a surface by its alpha has the pixel where it is more than half
 * opaque: the HUD, hair, leaves. Blended by source alpha, for the stage's is
 * one or zero then. What is added to the surface leaves the surface's. */
enum { PGRAPH_MOTION_KEEP, PGRAPH_MOTION_WRITE, PGRAPH_MOTION_BLEND };

static inline int pgraph_motion_blend(uint32_t blend, bool colour)
{
    if (!colour) { /* shadow volumes and the like: not seen */
        return PGRAPH_MOTION_KEEP;
    }
    if (!(blend & (1u << 3))) { /* NV_PGRAPH_BLEND_EN */
        return PGRAPH_MOTION_WRITE;
    }
    /* the destination's factor one minus source alpha, and the two added */
    return ((blend >> 8) & 0xf) == 5 && (blend & 7) == 2 ?
               PGRAPH_MOTION_BLEND : PGRAPH_MOTION_KEEP;
}

/* What a binding's constant block last went through here with. All zero at
 * first, and again (frame) when the constants may have changed unseen. */
typedef struct PgraphMotionLast {
    unsigned frame, prev_frame;
    uint32_t at;
    const uint8_t *prev;
} PgraphMotionLast;

/* The draw about to go, its vertex constants in ubo: kept for the next
 * frame, with the geometry it draws (motion-geometry.h). changed: not what
 * they were at the binding's draw before. Returns what the same draw of the
 * frame before had, or ubo; same: as it did for the binding's draw before. */
const uint8_t *pgraph_motion_prev(PgraphMotion *mo, const void *binding,
                                  uint32_t geometry, const uint8_t *ubo,
                                  size_t size, PgraphMotionLast *last,
                                  bool changed, bool *same);
/* A frame was shown: its draws become the ones before */
void pgraph_motion_frame(PgraphMotion *mo);
/* the texture LOD bias the upscaler asks for, in 256ths: how much it scales */
void pgraph_motion_scale(PgraphMotion *mo, int lod_bias8);
/* this frame's sub-pixel offset, in pixels, each in [-0.5, 0.5] */
void pgraph_motion_jitter(const PgraphMotion *mo, float *x, float *y);

#endif
