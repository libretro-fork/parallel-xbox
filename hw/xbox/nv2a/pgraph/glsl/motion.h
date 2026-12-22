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

#endif
