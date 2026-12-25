/*
 * What a draw draws, as a number: where its first vertex attribute is in
 * memory and which vertices it takes, not what is in them. The same object
 * has the same in the next frame, whatever is drawn before it
 * (glsl/motion.c pgraph_motion_prev).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_MOTION_GEOMETRY_H
#define HW_XBOX_NV2A_PGRAPH_MOTION_GEOMETRY_H

#include "pgraph.h"

static inline uint32_t pgraph_motion_geometry(const PGRAPHState *pg)
{
    uint64_t h = pg->primitive_mode;
    unsigned n;

#define MOTION_MIX(v) (h = (h ^ (uint32_t)(v)) * 0x9E3779B97F4A7C15ull, \
                       h ^= h >> 32)
    if ((n = pg->draw_arrays_length)) {
        MOTION_MIX(pg->vertex_attributes[0].offset);
        MOTION_MIX(n);
        MOTION_MIX(pg->draw_arrays_start[0]);
        MOTION_MIX(pg->draw_arrays_count[0]);
    } else if ((n = pg->inline_elements_length)) {
        MOTION_MIX(pg->vertex_attributes[0].offset);
        MOTION_MIX(n);
        MOTION_MIX(pg->inline_elements[0]);
        MOTION_MIX(pg->inline_elements[n / 2]);
        MOTION_MIX(pg->inline_elements[n - 1]);
    } else {
        MOTION_MIX(pg->inline_array_length);
        MOTION_MIX(pg->inline_buffer_length);
    }
#undef MOTION_MIX
    return (uint32_t)h;
}

#endif
