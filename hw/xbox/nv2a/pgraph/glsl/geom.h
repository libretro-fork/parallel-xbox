/*
 * Geforce NV2A PGRAPH GLSL Shader Generator
 *
 * Copyright (c) 2015 espes
 * Copyright (c) 2015 Jannik Vogel
 * Copyright (c) 2020-2025 Matt Borgerson
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#ifndef HW_XBOX_NV2A_PGRAPH_GLSL_GEOM_H
#define HW_XBOX_NV2A_PGRAPH_GLSL_GEOM_H

#include "common.h"
#include "hw/xbox/nv2a/pgraph/vsh_regs.h"

typedef struct {
    enum ShaderPrimitiveMode primitive_mode;
    enum ShaderPolygonMode polygon_front_mode;
    enum ShaderPolygonMode polygon_back_mode;
    bool smooth_shading;
    bool first_vertex_is_provoking;
    bool z_perspective;
    /* OpenGL only: the host cannot rasterize lines this wide, so the
     * geometry shader draws each segment as a rectangle. Lives in the
     * padding byte: the key keeps its size and every recorded seed. */
    bool wide_lines;
    short tri_rot0;
    int8_t tri_rot1;
    /* Cylinder wrap (pgraph_glsl_cylwrap), in what was tri_rot1's high
     * byte: a key without it is the bytes it always was. */
    uint8_t cylwrap;
} GeomState;

typedef struct GenGeomGlslOptions {
    bool vulkan;
    bool locations;
    uint8_t ui_clamp_stage; /* 0 off, 1..4: one atlas stage; key padding */
    uint8_t control_ubo_binding; /* Dynamic Vulkan GS only; explicit source ABI. */
} GenGeomGlslOptions;

void pgraph_glsl_set_geom_state(PGRAPHState *pg, GeomState *geom);

/* The coordinates to interpolate the short way round, from edge to edge of
 * a texture that repeats: bit 2 * stage for u, the next one for v. */
unsigned pgraph_glsl_cylwrap(PGRAPHState *pg);

bool pgraph_glsl_need_geom(const GeomState *state);

MString *pgraph_glsl_gen_geom(const GeomState *state, GenGeomGlslOptions opts);

/* Experimental finite geometry source domain; ordinary keys stay unchanged. */
#define GEOM_DYNAMIC_VARIANTS 16
MString *pgraph_glsl_gen_geom_dynamic(const GeomState *state,
                                    GenGeomGlslOptions opts);
int pgraph_glsl_geom_dynamic_variant(const GeomState *state,
                                    GenGeomGlslOptions opts);
void pgraph_glsl_geom_dynamic_state(unsigned variant, GeomState *state,
                                    GenGeomGlslOptions *opts);
void pgraph_glsl_geom_dynamic_controls(const GeomState *state, unsigned ui_stage,
                                      int controls[4]);

#endif
