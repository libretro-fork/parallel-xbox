/*
 * Geforce NV2A PGRAPH Direct3D renderers: what the draw thread stood still
 * for
 *
 * The draw thread adds up the time of whatever can hold up a frame, and the
 * log has it when the content is closed: a stutter on a machine at hand
 * then has a name.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D11_COST_H
#define PGRAPH_D3D11_COST_H

#include <windows.h>
#include <stdint.h>

enum {
    COST_SURFACE_UP,   /* guest memory to a surface */
    COST_SURFACE_DOWN, /* a surface to guest memory */
    COST_SURFACE_NEW,
    COST_TEXTURE,      /* a texture decoded and made */
    COST_SHADERS,      /* compiled at a draw */
    COST_PIPELINE,     /* Direct3D 12: made at a draw */
    COST_GPU,          /* Direct3D 12: waits for the GPU, with those above */
    COST_KINDS
};

/* from: cost_now() before it */
void pgraph_d3d11_cost(int kind, int64_t from);
void pgraph_d3d11_cost_report(void);
/* the GPU was at something for so many nanoseconds */
void pgraph_d3d11_frame_gpu(uint64_t ns);

/* microseconds; the core's own clocks go by the frontend's frames */
static inline int64_t cost_now(void)
{
    static LARGE_INTEGER per_second;
    LARGE_INTEGER now;

    if (!per_second.QuadPart) {
        QueryPerformanceFrequency(&per_second);
    }
    QueryPerformanceCounter(&now);
    return now.QuadPart / per_second.QuadPart * 1000000 +
           now.QuadPart % per_second.QuadPart * 1000000 /
               per_second.QuadPart;
}

#endif
