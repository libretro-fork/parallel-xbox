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
/* The draw about to go, its vertex constants in ubo: kept for the next
 * frame. Returns what the same draw of the frame before had, or ubo. */
const uint8_t *pgraph_motion_prev(PgraphMotion *mo, const void *binding,
                                  const uint8_t *ubo, size_t size);
/* A frame was shown: its draws become the ones before */
void pgraph_motion_frame(PgraphMotion *mo);
/* this frame's sub-pixel offset, in pixels, each in [-0.5, 0.5] */
void pgraph_motion_jitter(const PgraphMotion *mo, float *x, float *y);

#endif
