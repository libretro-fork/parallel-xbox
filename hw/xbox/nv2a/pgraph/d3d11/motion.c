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

retro_atomic_int_t pgraph_d3d11_motion_wanted;

void pgraph_d3d11_motion_init(PGRAPHD3D11State *r)
{
    r->mo = pgraph_motion_new();
}

void pgraph_d3d11_motion_finalize(PGRAPHD3D11State *r)
{
    pgraph_motion_free(r->mo);
    r->mo = NULL;
}

const uint8_t *pgraph_d3d11_motion_prev(PGRAPHD3D11State *r,
                                        const void *binding,
                                        uint32_t geometry,
                                        const uint8_t *ubo, size_t size,
                                        PgraphMotionLast *last, bool changed,
                                        bool *same)
{
    return pgraph_motion_prev(r->mo, binding, geometry, ubo, size, last,
                              changed, same);
}

void pgraph_d3d11_motion_frame(PGRAPHD3D11State *r)
{
    pgraph_motion_frame(r->mo);
}

void pgraph_d3d11_motion_jitter(PGRAPHD3D11State *r, float *x, float *y)
{
    pgraph_motion_jitter(r->mo, x, y);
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
