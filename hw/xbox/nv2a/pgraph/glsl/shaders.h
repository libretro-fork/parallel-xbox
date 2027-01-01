/*
 * Geforce NV2A PGRAPH GLSL Shader Generator
 *
 * Copyright (c) 2025 Matt Borgerson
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

#ifndef HW_XBOX_NV2A_PGRAPH_GLSL_SHADERS_H
#define HW_XBOX_NV2A_PGRAPH_GLSL_SHADERS_H

#include "vsh.h"
#include "geom.h"
#include "psh.h"

typedef struct ShaderState {
    VshState vsh;
    GeomState geom;
    PshState psh;
} ShaderState;

typedef struct PGRAPHState PGRAPHState;

extern unsigned pgraph_glsl_dynamic_gen;
ShaderState pgraph_glsl_get_shader_state(PGRAPHState *pg);

/* All that a shader state is made from, in a few words (its vertex program
 * apart): a combiner has four, and there are eight */
#define SHADER_WORDS (4 * 8 + 32)

/* A state that was made before, with what it was made from */
typedef struct ShaderFound {
    ShaderState state __attribute__((aligned(64)));
    uint64_t hash;   /* xxh3_64 of the state */
    void *owner;     /* what the renderer has for it, NULL when just made */
    unsigned gen;    /* pgraph_glsl_dynamic_gen it was made in */
    unsigned n;      /* words, or 0 */
    uint32_t words[SHADER_WORDS];
} ShaderFound;

/* The same as pgraph_glsl_get_shader_state(), and its hash. What is returned
 * is good until the next call. */
ShaderFound *pgraph_glsl_find_shader_state(PGRAPHState *pg);
void pgraph_glsl_forget_shader_states(void);
unsigned pgraph_glsl_shader_words(PGRAPHState *pg, uint32_t *words);

/* The dirty map flags a register whole, but only some of a register's
 * fields are read when a shader state is built: a write landing outside
 * them cannot change the generated code. These are exactly the fields
 * the generators read -- keep them in step with vsh.c/geom.c/psh.c. */
#define NV_PGRAPH_SETUPRASTER_SHADER_FIELDS       \
    (NV_PGRAPH_SETUPRASTER_FRONTFACEMODE |        \
     NV_PGRAPH_SETUPRASTER_BACKFACEMODE |         \
     NV_PGRAPH_SETUPRASTER_POINTSMOOTHENABLE |    \
     NV_PGRAPH_SETUPRASTER_Z_FORMAT |             \
     NV_PGRAPH_SETUPRASTER_WINDOWCLIPTYPE)
#define NV_PGRAPH_TEXFMT0_SHADER_FIELDS \
    (NV_PGRAPH_TEXFMT0_CUBEMAPENABLE |  \
     NV_PGRAPH_TEXFMT0_BORDER_SOURCE |  \
     NV_PGRAPH_TEXFMT0_DIMENSIONALITY | \
     NV_PGRAPH_TEXFMT0_COLOR |          \
     NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS |  \
     NV_PGRAPH_TEXFMT0_BASE_SIZE_U |    \
     NV_PGRAPH_TEXFMT0_BASE_SIZE_V)
#define NV_PGRAPH_TEXFILTER0_SHADER_FIELDS \
    (NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL | NV_PGRAPH_TEXFILTER0_MIN | \
     NV_PGRAPH_TEXFILTER0_MAG | NV_PGRAPH_TEXFILTER0_ASIGNED |          \
     NV_PGRAPH_TEXFILTER0_RSIGNED | NV_PGRAPH_TEXFILTER0_GSIGNED |      \
     NV_PGRAPH_TEXFILTER0_BSIGNED)

/* Keep ZENABLE: it selects the upscaled UI-clamp shader family. Alpha
 * function/reference are conservatively retained even on dynamic families. */
#define NV_PGRAPH_CONTROL_0_SHADER_FIELDS \
    (NV_PGRAPH_CONTROL_0_ALPHATESTENABLE | NV_PGRAPH_CONTROL_0_ALPHAFUNC | \
     NV_PGRAPH_CONTROL_0_ALPHAREF | NV_PGRAPH_CONTROL_0_ZENABLE | \
     NV_PGRAPH_CONTROL_0_Z_PERSPECTIVE_ENABLE | \
     NV_PGRAPH_CONTROL_0_CSCONVERT)
#define NV_PGRAPH_CONTROL_3_SHADER_FIELDS \
    (NV_PGRAPH_CONTROL_3_SHADEMODE | NV_PGRAPH_CONTROL_3_PROVOKING_VERTEX | \
     NV_PGRAPH_CONTROL_3_FOGENABLE | NV_PGRAPH_CONTROL_3_FOG_MODE)

bool pgraph_glsl_check_shader_state_dirty(PGRAPHState *pg,
                                          const ShaderState *state);

#endif
