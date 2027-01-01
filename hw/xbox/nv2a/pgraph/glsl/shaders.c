/*
 * Geforce NV2A PGRAPH GLSL Shader Generator
 *
 * Copyright (c) 2025 Matt Borgerson
 * Copyright (c) 2026 Réda Chérif-Touil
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

#include "qemu/osdep.h"
#include <encodings/xxh3.h>
#include "hw/xbox/nv2a/nv2a.h"
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "shaders.h"

/* Bumped when a family table changes how a state is built (a family turning
 * dynamic, a module adopted): the dirty fast path must then rebuild. */
unsigned pgraph_glsl_dynamic_gen;

ShaderState pgraph_glsl_get_shader_state(PGRAPHState *pg)
{
    pg->program_data_dirty = false; /* fixme */

    ShaderState state;

    // We will hash it, so make sure any padding is zeroed
    memset(&state, 0, sizeof(ShaderState));

    pgraph_glsl_set_vsh_state(pg, &state.vsh);
    pgraph_glsl_set_geom_state(pg, &state.geom);
    pgraph_glsl_set_psh_state(pg, &state.psh);

    return state;
}

/* Registers the dirty map flags whole are compared on their _SHADER_FIELDS,
 * snapshotted here where the map is cleared, i.e. where the compared state
 * was built. */
void pgraph_glsl_snapshot_shader_regs(PGRAPHState *pg)
{
    pg->shader_reg_snap[0] = pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER) &
                             NV_PGRAPH_SETUPRASTER_SHADER_FIELDS;
    for (int i = 0; i < 4; i++) {
        pg->shader_reg_snap[1 + i] =
            pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4) &
            NV_PGRAPH_TEXFMT0_SHADER_FIELDS;
        pg->shader_reg_snap[5 + i] =
            pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4) &
            NV_PGRAPH_TEXFILTER0_SHADER_FIELDS;
    }
    pg->shader_reg_snap[9] = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0) &
                             NV_PGRAPH_CONTROL_0_SHADER_FIELDS;
    pg->shader_reg_snap[10] = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3) &
                              NV_PGRAPH_CONTROL_3_SHADER_FIELDS;
    pg->shader_reg_snap[11] = pg->surface_scale_factor > 1;
}

static bool shader_reg_dirty(PGRAPHState *pg, unsigned int reg, uint32_t fields,
                             int slot)
{
    if (!pgraph_is_reg_dirty(pg, reg)) {
        return false;
    }
    return (pgraph_reg_r(pg, reg) & fields) != pg->shader_reg_snap[slot];
}

/* What of a texture's format and filter its stage's state is made from
 * (pgraph_glsl_set_psh_state). A colour texture leaves little in it: not
 * which of the formats it has, its size, its mipmaps or its plain filter. */
static uint64_t texture_part(PGRAPHState *pg, uint32_t fmt,
                             uint32_t filter)
{
    unsigned color = GET_MASK(fmt, NV_PGRAPH_TEXFMT0_COLOR);
    unsigned kind = 0;
    BasicColorFormatInfo info;

    switch (color) {
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT:
        return (uint64_t)fmt << 32 | filter;
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FIXED:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FLOAT:
        kind = 1;
        break;
    case NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_CR8YB8CB8YA8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_YB8CR8YA8CB8:
        kind = 2;
        break;
    default:
        break;
    }
    if (color >= ARRAY_SIZE(kelvin_color_format_info_map) ||
        (pg->surface_scale_factor > 1 &&
         !(pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0) &
           NV_PGRAPH_CONTROL_0_ZENABLE))) {
        /* (the filter of what may be the interface, in larger pictures) */
        return (uint64_t)fmt << 32 | filter;
    }
    info = kelvin_color_format_info_map[color];
    kind |= (info.linear ? 4 : 0) | (info.depth ? 8 : 0);
    if (GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MIN) ==
        NV_PGRAPH_TEXFILTER0_MIN_CONVOLUTION_2D_LOD0) {
        kind |= 16 | GET_MASK(filter, NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL)
                         << 5;
    }
    return (uint64_t)(fmt & (NV_PGRAPH_TEXFMT0_CUBEMAPENABLE |
                             NV_PGRAPH_TEXFMT0_BORDER_SOURCE |
                             NV_PGRAPH_TEXFMT0_DIMENSIONALITY)) << 32 | kind;
}

static bool texture_dirty(PGRAPHState *pg, int i, bool whole)
{
    uint32_t fmt, filter;

    if (!pgraph_is_reg_dirty(pg, NV_PGRAPH_TEXFMT0 + i * 4) &&
        !pgraph_is_reg_dirty(pg, NV_PGRAPH_TEXFILTER0 + i * 4)) {
        return false;
    }
    fmt = pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4) &
          NV_PGRAPH_TEXFMT0_SHADER_FIELDS;
    filter = pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4) &
             NV_PGRAPH_TEXFILTER0_SHADER_FIELDS;
    if (fmt == pg->shader_reg_snap[1 + i] &&
        filter == pg->shader_reg_snap[5 + i]) {
        return false;
    }
    return whole || texture_part(pg, fmt, filter) !=
                        texture_part(pg, pg->shader_reg_snap[1 + i],
                                     pg->shader_reg_snap[5 + i]);
}

static bool signed_g8b8_address_dirty(PGRAPHState *pg, int i)
{
    if (!pgraph_is_reg_dirty(pg, NV_PGRAPH_TEXADDRESS0 + i * 4)) {
        return false;
    }
    uint32_t fmt = pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4);
    uint32_t filter = pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4);
    if (GET_MASK(fmt, NV_PGRAPH_TEXFMT0_COLOR) !=
            NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8 ||
        !(filter & (NV_PGRAPH_TEXFILTER0_ASIGNED | NV_PGRAPH_TEXFILTER0_RSIGNED |
                    NV_PGRAPH_TEXFILTER0_GSIGNED | NV_PGRAPH_TEXFILTER0_BSIGNED))) {
        return false;
    }
    unsigned levels = GET_MASK(fmt, NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS);
    if (levels > 1) {
        return true;
    }
    unsigned min = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MIN);
    unsigned mag = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MAG);
    /* One-level mixed filters also depend on the supported address modes. */
    return levels == 1 && !(fmt & NV_PGRAPH_TEXFMT0_CUBEMAPENABLE) &&
           GET_MASK(fmt, NV_PGRAPH_TEXFMT0_DIMENSIONALITY) == 2 &&
           ((min == NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD ||
             min == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD) ?
                mag == 2 :
            (min == NV_PGRAPH_TEXFILTER0_MIN_TENT_NEARESTLOD ||
             min == NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD) &&
                mag == 1);
}

bool pgraph_glsl_check_shader_state_dirty(PGRAPHState *pg,
                                          const ShaderState *state)
{
    if (pg->program_data_dirty) {
        return true;
    }
    /* Both renderers also flag CONTROL_0 for native/upscaled transitions,
     * without changing the register. Preserve that host-input invalidation. */
    if ((pg->surface_scale_factor > 1) != pg->shader_reg_snap[11]) {
        return true;
    }

    static const unsigned int regs[] = {
        NV_PGRAPH_COMBINECTL,      NV_PGRAPH_COMBINESPECFOG0,
        NV_PGRAPH_COMBINESPECFOG1, NV_PGRAPH_CSV0_C,
        NV_PGRAPH_CSV0_D,          NV_PGRAPH_CSV1_A,
        NV_PGRAPH_CSV1_B,          NV_PGRAPH_POINTSIZE,
        NV_PGRAPH_SHADERCLIPMODE,
        NV_PGRAPH_SHADERCTL,       NV_PGRAPH_SHADERPROG,
        NV_PGRAPH_SHADOWCTL,       NV_PGRAPH_ZCOMPRESSOCCLUDE,
    };
    for (int i = 0; i < ARRAY_SIZE(regs); i++) {
        if (pgraph_is_reg_dirty(pg, regs[i])) {
            return true;
        }
    }

    if (shader_reg_dirty(pg, NV_PGRAPH_SETUPRASTER,
                         NV_PGRAPH_SETUPRASTER_SHADER_FIELDS, 0)) {
        return true;
    }
    /* Legacy dynamic siblings still use register writes as re-selection
     * opportunities while async work lands. Preserve those wakeups until
     * every completion path has independent retry scheduling. */
    if (state->psh.combiner_dynamic &&
        (pgraph_is_reg_dirty(pg, NV_PGRAPH_CONTROL_0) ||
         pgraph_is_reg_dirty(pg, NV_PGRAPH_CONTROL_3))) {
        return true;
    }
    if (shader_reg_dirty(pg, NV_PGRAPH_CONTROL_0,
                         NV_PGRAPH_CONTROL_0_SHADER_FIELDS, 9) ||
        shader_reg_dirty(pg, NV_PGRAPH_CONTROL_3,
                         NV_PGRAPH_CONTROL_3_SHADER_FIELDS, 10)) {
        return true;
    }

    {
        int num_stages = pgraph_reg_r(pg, NV_PGRAPH_COMBINECTL) & 0xFF;
        for (int i = 0; i < num_stages; i++) {
            if (pgraph_is_reg_dirty(pg, NV_PGRAPH_COMBINEALPHAI0 + i * 4) ||
                pgraph_is_reg_dirty(pg, NV_PGRAPH_COMBINEALPHAO0 + i * 4) ||
                pgraph_is_reg_dirty(pg, NV_PGRAPH_COMBINECOLORI0 + i * 4) ||
                pgraph_is_reg_dirty(pg, NV_PGRAPH_COMBINECOLORO0 + i * 4)) {
                return true;
            }
        }
    }

    /* The key holds two-sided lighting only while lighting is on. */
    if (state->vsh.is_fixed_function &&
        !state->vsh.fixed_function.csv0c_dynamic &&
        (pg->two_side_light_en && state->vsh.fixed_function.lighting) !=
            state->vsh.fixed_function.two_sided) {
        return true;
    }

    if (pg->uniform_attrs != state->vsh.uniform_attrs ||
        pg->swizzle_attrs != state->vsh.swizzle_attrs ||
        pg->compressed_attrs != state->vsh.compressed_attrs ||
        pg->primitive_mode != state->geom.primitive_mode ||
        pgraph_glsl_cylwrap(pg) != state->geom.cylwrap ||
        pgraph_glsl_psh_signed_part(pg) !=
            (state->psh.depth_format & DEPTH_FORMAT_SIGNED) ||
        pg->surface_shape.zeta_format != state->psh.surface_zeta_format) {
        return true;
    }

    for (int i = 0; i < 4; i++) {
        if (pgraph_is_reg_dirty(pg, NV_PGRAPH_TEXCTL0_0 + i * 4) ||
            signed_g8b8_address_dirty(pg, i) ||
            /* (and a sibling's wakeups, as above) */
            texture_dirty(pg, i, state->psh.combiner_dynamic)) {
            return true;
        }

        /* Dynamic texgen zeroes the binding's enables (they live in the
         * texMatEnable uniform): comparing them would flag every draw. */
        if (!state->vsh.fixed_function.texgen_dynamic &&
            pg->texture_matrix_enable[i] !=
                state->vsh.fixed_function.texture_matrix_enable[i]) {
            return true;
        }
    }

    return false;
}

/* Every register field and every other value that the setters of the three
 * parts read (test-shader-words changes each bit there is). Returns how many
 * words, or 0 where that is not enough to go by: a G8B8 texture's filter is
 * made from most of what there is about it. */
unsigned pgraph_glsl_shader_words(PGRAPHState *pg, uint32_t *w)
{
    uint32_t combiners = pgraph_reg_r(pg, NV_PGRAPH_COMBINECTL);
    unsigned stages = combiners & 0xFF, n = 0, more, i;

    if (stages > 8) {
        return 0;
    }
    w[n++] = combiners;
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_COMBINESPECFOG0);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_COMBINESPECFOG1);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_CSV0_C);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_CSV0_D);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_CSV1_A);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_CSV1_B);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_SHADERCLIPMODE);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_SHADERCTL);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_SHADERPROG);
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER) &
             NV_PGRAPH_SETUPRASTER_SHADER_FIELDS;
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0) &
             NV_PGRAPH_CONTROL_0_SHADER_FIELDS;
    w[n++] = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3) &
             NV_PGRAPH_CONTROL_3_SHADER_FIELDS;
    w[n++] = (pgraph_reg_r(pg, NV_PGRAPH_SHADOWCTL) &
              NV_PGRAPH_SHADOWCTL_SHADOW_ZFUNC);
    w[n++] = (pgraph_reg_r(pg, NV_PGRAPH_ZCOMPRESSOCCLUDE) &
              NV_PGRAPH_ZCOMPRESSOCCLUDE_ZCLAMP_EN);
    w[n++] = (uint32_t)pg->uniform_attrs << 16 | pg->swizzle_attrs;
    w[n++] = (uint32_t)pg->compressed_attrs << 16 | pgraph_glsl_cylwrap(pg);
    w[n++] = pg->primitive_mode;
    w[n++] = pg->surface_shape.zeta_format;
    w[n++] = pgraph_glsl_psh_signed_part(pg);
    w[n++] = pg->surface_scale_factor;
    for (more = 0, i = 0; i < NV2A_MAX_TEXTURES; i++) {
        more |= (pg->texture_matrix_enable[i] ? 1u : 0) << i;
    }
    more |= (pg->two_side_light_en ? 1u : 0) << 4;
    more |= (nv2a_get_force_texture_lod0() ? 1u : 0) << 5;
    more |= (pgraph_gpu_boost_gl() ? 1u : 0) << 6;
    for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
        uint32_t ctl = pgraph_reg_r(pg, NV_PGRAPH_TEXCTL0_0 + i * 4);
        uint32_t fmt;
        uint64_t part;

        more |= (GET_MASK(ctl, NV_PGRAPH_TEXCTL0_0_COLORKEYMODE) |
                 (ctl & NV_PGRAPH_TEXCTL0_0_ALPHAKILLEN ? 4u : 0) |
                 (ctl & NV_PGRAPH_TEXCTL0_0_ENABLE ? 8u : 0))
                << (8 + i * 4);
        if (!(ctl & NV_PGRAPH_TEXCTL0_0_ENABLE)) {
            continue; /* (the bit says that it has no words) */
        }
        fmt = pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4) &
              NV_PGRAPH_TEXFMT0_SHADER_FIELDS;
        switch (GET_MASK(fmt, NV_PGRAPH_TEXFMT0_COLOR)) {
        case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8:
        case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8:
            return 0;
        default:
            break;
        }
        part = texture_part(pg, fmt,
                            pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4) &
                                NV_PGRAPH_TEXFILTER0_SHADER_FIELDS);
        w[n++] = (uint32_t)part;
        w[n++] = (uint32_t)(part >> 32);
    }
    w[n++] = more;
    for (i = 0; i < stages; i++) {
        w[n++] = pgraph_reg_r(pg, NV_PGRAPH_COMBINECOLORI0 + i * 4);
        w[n++] = pgraph_reg_r(pg, NV_PGRAPH_COMBINECOLORO0 + i * 4);
        w[n++] = pgraph_reg_r(pg, NV_PGRAPH_COMBINEALPHAI0 + i * 4);
        w[n++] = pgraph_reg_r(pg, NV_PGRAPH_COMBINEALPHAO0 + i * 4);
    }
    assert(n <= SHADER_WORDS);
    return n;
}

/* A scene's draws go back and forth between some tens of states. Each has one
 * place it can be in; the last is for those that cannot be told by words. */
#define SHADERS_FOUND 256
static ShaderFound shaders_found[SHADERS_FOUND + 1];

void pgraph_glsl_forget_shader_states(void)
{
    for (unsigned i = 0; i < ARRAY_SIZE(shaders_found); i++) {
        shaders_found[i].n = 0;
        shaders_found[i].owner = NULL;
    }
}

/* Whether the state's vertex program is the one that runs now. It ends where
 * it says so itself. */
static bool same_program(const PGRAPHState *pg, const VshState *vsh,
                         uint32_t csv0_c)
{
    const ProgrammableVshState *prog = &vsh->programmable;

    return vsh->is_fixed_function ||
           !memcmp(prog->program_data,
                   pg->program_data[GET_MASK(
                       csv0_c, NV_PGRAPH_CSV0_C_CHEOPS_PROGRAM_START)],
                   prog->program_length * sizeof(prog->program_data[0]));
}

ShaderFound *pgraph_glsl_find_shader_state(PGRAPHState *pg)
{
    uint32_t words[SHADER_WORDS];
    unsigned n = pgraph_glsl_shader_words(pg, words);
    ShaderFound *f = &shaders_found[SHADERS_FOUND];

    if (n) {
        f = &shaders_found[xxh3_64((const uint8_t *)words, n * 4, 0) %
                           SHADERS_FOUND];
        /* (what the families of states have in them changes with each
         * generation: pgraph_glsl_dynamic_gen) */
        if (f->n == n && f->gen == pgraph_glsl_dynamic_gen &&
            !memcmp(f->words, words, n * 4) &&
            same_program(pg, &f->state.vsh, words[3])) {
            pg->program_data_dirty = false;
            return f;
        }
        memcpy(f->words, words, n * 4);
    }
    f->n = n;
    f->owner = NULL;
    f->gen = pgraph_glsl_dynamic_gen;
    f->state = pgraph_glsl_get_shader_state(pg);
    f->hash = xxh3_64((const uint8_t *)&f->state, sizeof(f->state), 0);
    return f;
}
