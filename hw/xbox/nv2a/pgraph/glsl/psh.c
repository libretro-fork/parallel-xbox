/*
 * QEMU Geforce NV2A pixel shader translation
 *
 * Copyright (c) 2013 espes
 * Copyright (c) 2015 Jannik Vogel
 * Copyright (c) 2020-2025 Matt Borgerson
 *
 * Based on:
 * Cxbx, PixelShader.cpp
 * Copyright (c) 2004 Aaron Robinson <caustik@caustik.com>
 *                    Kingofc <kingofc@freenet.de>
 * Xeon, XBD3DPixelShader.cpp
 * Copyright (c) 2003 _SF_
 * Copyright (c) 2026 Réda Chérif-Touil
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 or
 * (at your option) version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include <encodings/xxh3.h>
#include "hw/xbox/nv2a/debug.h"
#include "hw/xbox/nv2a/nv2a.h"
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "shaders.h"
#include "psh.h"
#include "hw/xbox/nv2a/pgraph/signed-blend.h"
#include "g8b8-lod.h"

DEF_UNIFORM_INFO_ARR(PshUniform, PSH_UNIFORM_DECL_X)

static bool g8b8_single_level(unsigned format, unsigned levels)
{
    return format == NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8 || levels == 1;
}

static unsigned g8b8_single_mip_min_filter(unsigned filter)
{
    if (filter >= NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD &&
        filter <= NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD) {
        return filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_NEARESTLOD ||
               filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD ?
            NV_PGRAPH_TEXFILTER0_MIN_TENT_LOD0 : NV_PGRAPH_TEXFILTER0_MIN_BOX_LOD0;
    }
    return filter;
}

static bool g8b8_mip_address_supported(unsigned u, unsigned v,
                                      bool base_only, bool mixed,
                                      unsigned minimum)
{
    /* Base-only borders reuse native point/gather sampling. Explicit mip
     * reconstruction still does not implement border taps. Mixed borders
     * require a zero minimum, matching the native sampler's clamp policy. */
    unsigned last = base_only && (!mixed || minimum == 0) ?
        NV_PGRAPH_TEXADDRESS0_ADDRU_BORDER : NV_PGRAPH_TEXADDRESS0_ADDRU_CLAMP_TO_EDGE;
    return u >= NV_PGRAPH_TEXADDRESS0_ADDRU_WRAP && u <= last &&
           v >= NV_PGRAPH_TEXADDRESS0_ADDRU_WRAP && v <= last;
}

static void psh_zero_combiner_fields(PshState *state)
{
    state->combiner_control = 0;
    state->final_inputs_0 = 0;
    state->final_inputs_1 = 0;
    memset(state->rgb_inputs, 0, sizeof(state->rgb_inputs));
    memset(state->rgb_outputs, 0, sizeof(state->rgb_outputs));
    memset(state->alpha_inputs, 0, sizeof(state->alpha_inputs));
    memset(state->alpha_outputs, 0, sizeof(state->alpha_outputs));
}

static void psh_zero_alpha_fields(PshState *state)
{
    state->alpha_test = false;
    memset(state->alphakill, 0, sizeof(state->alphakill));
}

static uint64_t psh_family_hash(const PshState *state)
{
    PshState family = *state;
    psh_zero_combiner_fields(&family);
    psh_zero_alpha_fields(&family);
    family.combiner_dynamic = false;
    family.alpha_dynamic = false;
    return xxh3_64((const uint8_t *)&family, sizeof(family), 0);
}

/* Combiner families (a state minus its combiner program and alpha state):
 * specialising pays while the program stays put. From a family's third
 * distinct program on, its dynamic sibling (combiner and alpha in uniforms)
 * is queued for compile, as first-meet cover while exact programs build.
 * HEURISTIC: the session's first 256 families are tracked; a later one stays
 * specialised (performance only). */
static struct {
    uint64_t family, comb, comb2;
    bool vary, queued, ready;
} psh_seen[256];
static unsigned psh_seen_n;

static PshState psh_pending[8];
static unsigned psh_pending_r, psh_pending_w;

static int psh_family_note(const PshState *state)
{
    uint64_t fh = psh_family_hash(state);

    uint32_t sig[35];
    sig[0] = state->combiner_control;
    sig[1] = state->final_inputs_0;
    sig[2] = state->final_inputs_1;
    memcpy(&sig[3], state->rgb_inputs, sizeof(state->rgb_inputs));
    memcpy(&sig[11], state->rgb_outputs, sizeof(state->rgb_outputs));
    memcpy(&sig[19], state->alpha_inputs, sizeof(state->alpha_inputs));
    memcpy(&sig[27], state->alpha_outputs, sizeof(state->alpha_outputs));
    uint64_t ch = xxh3_64((const uint8_t *)sig, sizeof(sig), 0);

    for (unsigned i = 0; i < psh_seen_n; i++) {
        if (psh_seen[i].family != fh) {
            continue;
        }
        if (psh_seen[i].comb != ch) {
            if (!psh_seen[i].comb2) {
                psh_seen[i].comb2 = ch;
            } else if (psh_seen[i].comb2 != ch && !psh_seen[i].vary) {
                /* Bump on the transition only: each bump forces one state
                 * rebuild past the NOTDIRTY fast path. */
                psh_seen[i].vary = true;
                pgraph_glsl_dynamic_gen++;
            }
        }
        return i;
    }

    if (psh_seen_n < ARRAY_SIZE(psh_seen)) {
        psh_seen[psh_seen_n].family = fh;
        psh_seen[psh_seen_n].comb = ch;
        psh_seen[psh_seen_n].comb2 = 0;
        psh_seen[psh_seen_n].vary = false;
        psh_seen[psh_seen_n].queued = false;
        psh_seen[psh_seen_n].ready = false;
        return psh_seen_n++;
    }
    return -1;
}

bool pgraph_glsl_psh_dynamic_pending_take(PshState *out)
{
    if (psh_pending_r == psh_pending_w) {
        return false;
    }
    *out = psh_pending[psh_pending_r % ARRAY_SIZE(psh_pending)];
    psh_pending_r++;
    return true;
}

void pgraph_glsl_psh_dynamic_ready(const PshState *state)
{
    pgraph_glsl_dynamic_gen++;
    uint64_t fh = psh_family_hash(state);
    for (unsigned i = 0; i < psh_seen_n; i++) {
        if (psh_seen[i].family == fh) {
            psh_seen[i].ready = true;
            return;
        }
    }
}

/* Canonical dynamic sibling of a state: same family, combiner and alpha
 * carried in uniforms. Returns false when the state already is its own
 * sibling (or the interpreter path is disabled). */
bool pgraph_glsl_psh_canonicalize_dynamic(PshState *state)
{
    if (!pgraph_gpu_boost_gl() || state->combiner_dynamic) {
        return false;
    }
    state->alpha_dynamic = true;
    psh_zero_alpha_fields(state);
    state->combiner_dynamic = true;
    psh_zero_combiner_fields(state);
    return true;
}

// TODO: https://github.com/xemu-project/xemu/issues/2260
//   Investigate how color keying is handled for components with no alpha or
//   only alpha.
static uint32_t get_colorkey_mask(unsigned int color_format)
{
    switch (color_format) {
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X1R5G5B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X8R8G8B8:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_X1R5G5B5:
    case NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_X8R8G8B8:
        return 0x00FFFFFF;

    default:
        return 0xFFFFFFFF;
    }
}

static uint32_t get_color_key_mask_for_texture(PGRAPHState *pg, int i)
{
    assert(i < NV2A_MAX_TEXTURES);
    uint32_t fmt = pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4);
    unsigned int color_format = GET_MASK(fmt, NV_PGRAPH_TEXFMT0_COLOR);
    return get_colorkey_mask(color_format);
}

/* Select only upscaled colour overlays. Keep 1x and depth-tested shaders on
 * their original keys and instruction streams; no per-draw vertex inspection. */
static bool psh_ui_clamp_eligible(const PshState *state, unsigned scale,
                                  unsigned primitive, uint32_t control)
{
    if (scale <= 1 || (control & NV_PGRAPH_CONTROL_0_ZENABLE) ||
        state->point_sprite || primitive < PRIM_TYPE_TRIANGLES ||
        primitive > PRIM_TYPE_QUAD_STRIP) {
        return false;
    }
    bool textured = false;
    for (unsigned i = 0; i < 4; i++) {
        unsigned mode = (state->shader_stage_program >> (5 * i)) & 31;
        if (mode == PS_TEXTUREMODES_NONE || mode == PS_TEXTUREMODES_PASSTHRU) {
            continue;
        }
        if (mode != PS_TEXTUREMODES_PROJECT2D || state->dim_tex[i] != 2 ||
            state->tex_cubemap[i] || state->shadow_map[i] ||
            state->border_adjust[i] ||
            state->conv_tex[i] != CONVOLUTION_FILTER_DISABLED) {
            return false;
        }
        if (textured) {
            return false; /* One atlas stage: no extra varyings. */
        }
        textured = true;
    }
    return textured;
}

/* Clamping must not change an implicit mip or mixed min/mag selection. */
static bool psh_ui_filter_supported(bool linear, unsigned levels,
                                     unsigned min, unsigned mag, bool forced)
{
    bool matched = (mag == 1 &&
        (min == NV_PGRAPH_TEXFILTER0_MIN_BOX_LOD0 ||
         min == NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD ||
         min == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD)) || (mag == 2 &&
        (min == NV_PGRAPH_TEXFILTER0_MIN_TENT_LOD0 ||
         min == NV_PGRAPH_TEXFILTER0_MIN_TENT_NEARESTLOD ||
         min == NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD));
    return matched && (linear || levels <= 1 || forced ||
        min == NV_PGRAPH_TEXFILTER0_MIN_BOX_LOD0 ||
        min == NV_PGRAPH_TEXFILTER0_MIN_TENT_LOD0);
}

static bool psh_point_sprite_enabled(uint32_t raster, unsigned primitive)
{
    if (!(raster & NV_PGRAPH_SETUPRASTER_POINTSMOOTHENABLE)) {
        return false;
    }
    if (primitive == PRIM_TYPE_POINTS) {
        return true;
    }
    /* Polygon modes do not turn lines into points. The geometry renderer
     * requires matching front/back modes; use its front-mode selection. */
    return primitive >= PRIM_TYPE_TRIANGLES && primitive <= PRIM_TYPE_POLYGON &&
           GET_MASK(raster, NV_PGRAPH_SETUPRASTER_FRONTFACEMODE) == POLY_MODE_POINT;
}

unsigned pgraph_glsl_psh_signed_part(const PGRAPHState *pg)
{
    QEMU_BUILD_BUG_ON(SIGNED_PART_POSITIVE * DEPTH_FORMAT_POSITIVE !=
                          DEPTH_FORMAT_POSITIVE ||
                      SIGNED_PART_NEGATIVE * DEPTH_FORMAT_POSITIVE !=
                          DEPTH_FORMAT_NEGATIVE);
    return pg->signed_part * DEPTH_FORMAT_POSITIVE;
}

static unsigned psh_ycc_flags(PGRAPHState *pg, uint32_t control)
{
    unsigned i, flags = DEPTH_FORMAT_YCC;

    if (!(control & NV_PGRAPH_CONTROL_0_CSCONVERT)) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        unsigned format = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4),
                                   NV_PGRAPH_TEXFMT0_COLOR);

        if (pgraph_is_texture_enabled(pg, i) &&
            (format == NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_CR8YB8CB8YA8 ||
             format == NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_YB8CR8YA8CB8)) {
            flags |= DEPTH_FORMAT_YCC_TEXTURE << i;
        }
    }
    return flags;
}

void pgraph_glsl_set_psh_state(PGRAPHState *pg, PshState *state)
{
    /* Coherent flag snapshots, also reused by the UI selector below. */
    uint32_t raster = pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER);
    uint32_t control = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0);
    state->window_clip_exclusive = raster &
                                   NV_PGRAPH_SETUPRASTER_WINDOWCLIPTYPE;
    state->combiner_control = pgraph_reg_r(pg, NV_PGRAPH_COMBINECTL);
    state->shader_stage_program = pgraph_reg_r(pg, NV_PGRAPH_SHADERPROG);
    state->other_stage_input = pgraph_reg_r(pg, NV_PGRAPH_SHADERCTL);
    state->final_inputs_0 = pgraph_reg_r(pg, NV_PGRAPH_COMBINESPECFOG0);
    state->final_inputs_1 = pgraph_reg_r(pg, NV_PGRAPH_COMBINESPECFOG1);

    state->alpha_test = control &
                        NV_PGRAPH_CONTROL_0_ALPHATESTENABLE;

    state->point_sprite = psh_point_sprite_enabled(raster, pg->primitive_mode);

    state->shadow_depth_func =
        (enum PshShadowDepthFunc)GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_SHADOWCTL),
                                          NV_PGRAPH_SHADOWCTL_SHADOW_ZFUNC);
    state->z_perspective = control &
                           NV_PGRAPH_CONTROL_0_Z_PERSPECTIVE_ENABLE;

    state->smooth_shading = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3),
                                     NV_PGRAPH_CONTROL_3_SHADEMODE) ==
                            NV_PGRAPH_CONTROL_3_SHADEMODE_SMOOTH;

    state->depth_clipping =
        GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_ZCOMPRESSOCCLUDE),
                 NV_PGRAPH_ZCOMPRESSOCCLUDE_ZCLAMP_EN) ==
        NV_PGRAPH_ZCOMPRESSOCCLUDE_ZCLAMP_EN_CULL;

    int num_stages = pgraph_reg_r(pg, NV_PGRAPH_COMBINECTL) & 0xFF;
    for (int i = 0; i < num_stages; i++) {
        state->rgb_inputs[i] =
            pgraph_reg_r(pg, NV_PGRAPH_COMBINECOLORI0 + i * 4);
        state->rgb_outputs[i] =
            pgraph_reg_r(pg, NV_PGRAPH_COMBINECOLORO0 + i * 4);
        state->alpha_inputs[i] =
            pgraph_reg_r(pg, NV_PGRAPH_COMBINEALPHAI0 + i * 4);
        state->alpha_outputs[i] =
            pgraph_reg_r(pg, NV_PGRAPH_COMBINEALPHAO0 + i * 4);
    }

    bool ui_possible = pg->surface_scale_factor > 1 &&
        !(control & NV_PGRAPH_CONTROL_0_ZENABLE) && !state->point_sprite &&
        !(raster & (NV_PGRAPH_SETUPRASTER_FRONTFACEMODE |
                    NV_PGRAPH_SETUPRASTER_BACKFACEMODE)) &&
        pg->primitive_mode >= PRIM_TYPE_TRIANGLES &&
        pg->primitive_mode <= PRIM_TYPE_QUAD_STRIP;
    bool ui_forced = ui_possible && nv2a_get_force_texture_lod0();
    unsigned ui_filter_mask = 0;

    state->g8b8_mip_flags = 0;
    state->g8b8_mip_clamp_u = 0;
    state->g8b8_mip_clamp_v = 0;
    state->g8b8_mip_mirror = 0;
    for (int i = 0; i < 4; i++) {
        state->g8b8_signed[i] = 0;
        for (int j = 0; j < 4; j++) {
            state->compare_mode[i][j] =
                (pgraph_reg_r(pg, NV_PGRAPH_SHADERCLIPMODE) >> (4 * i + j)) & 1;
        }

        uint32_t ctl_0 = pgraph_reg_r(pg, NV_PGRAPH_TEXCTL0_0 + i * 4);
        bool enabled = pgraph_is_texture_stage_active(pg, i) &&
                       (ctl_0 & NV_PGRAPH_TEXCTL0_0_ENABLE);
        if (!enabled) {
            continue;
        }

        state->alphakill[i] = ctl_0 & NV_PGRAPH_TEXCTL0_0_ALPHAKILLEN;
        state->colorkey_mode[i] = ctl_0 & NV_PGRAPH_TEXCTL0_0_COLORKEYMODE;

        uint32_t tex_fmt = pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4);
        state->dim_tex[i] = GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_DIMENSIONALITY);

        unsigned int color_format = GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_COLOR);
        BasicColorFormatInfo f = kelvin_color_format_info_map[color_format];
        state->rect_tex[i] = f.linear;
        state->tex_x8y24[i] =
            color_format ==
                NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FIXED ||
            color_format ==
                NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FLOAT;

        uint32_t border_source =
            GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_BORDER_SOURCE);
        bool cubemap = GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_CUBEMAPENABLE);
        state->tex_cubemap[i] = cubemap;
        state->border_adjust[i] = false;
        if (border_source != NV_PGRAPH_TEXFMT0_BORDER_SOURCE_COLOR) {
            if (!f.linear && !cubemap) {
                state->border_adjust[i] = true;
            } else {
                NV2A_UNIMPLEMENTED(
                    "Border source texture with linear %d cubemap %d", f.linear,
                    cubemap);
            }
        }

        state->shadow_map[i] = f.depth;

        uint32_t filter = pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4);
        unsigned int min_filter = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MIN);
        if (ui_possible &&
            ((state->shader_stage_program >> (i * 5)) & 31) == PS_TEXTUREMODES_PROJECT2D &&
            psh_ui_filter_supported(f.linear,
                GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS), min_filter,
                GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MAG), ui_forced)) {
            ui_filter_mask |= 1u << i;
        }
        enum ConvolutionFilter kernel = CONVOLUTION_FILTER_DISABLED;
        /* FIXME: We do not distinguish between min and mag when
         * performing convolution. Just use it if specified for min (common AA
         * case).
         */
        if (min_filter == NV_PGRAPH_TEXFILTER0_MIN_CONVOLUTION_2D_LOD0) {
            int k = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL);
            assert(k == NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL_QUINCUNX ||
                   k == NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL_GAUSSIAN_3);
            kernel = k == NV_PGRAPH_TEXFILTER0_CONVOLUTION_KERNEL_QUINCUNX ?
                CONVOLUTION_FILTER_QUINCUNX : CONVOLUTION_FILTER_GAUSSIAN;
        }

        state->conv_tex[i] = kernel;
        /* Signed G8B8. Mixed LOD0 filters choose reconstruction from the
         * sampler's computed LOD; mipmapped filtering decodes each mip's taps. */
        bool gb = color_format == NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8 ||
                  color_format == NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8;
        unsigned mode = (state->shader_stage_program >> (i * 5)) & 31;
        unsigned mag_filter = GET_MASK(filter, NV_PGRAPH_TEXFILTER0_MAG);
        if (color_format == NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT &&
            state->dim_tex[i] == 2 && !cubemap && pgraph_is_texture_enabled(pg, i)) {
            bool min_linear = min_filter == 2 || min_filter == 4 ||
                              min_filter == 6 || min_filter == 7;
            state->shadow_map[i] |= 18u | (min_linear ? 4u : 0u) |
                                    ((mag_filter == 2 || mag_filter == 4) ? 8u : 0u);
        }

        /* A one-level image has no mip selection to reconstruct.
         * Reuse the same keys as its corresponding nonmip min/mag filters. */
        if (gb && !cubemap && state->dim_tex[i] == 2 &&
            min_filter >= NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD &&
            min_filter <= NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD &&
            g8b8_single_level(color_format,
                GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS))) {
            uint32_t address = pgraph_reg_r(pg, NV_PGRAPH_TEXADDRESS0 + i * 4);
            if (color_format == NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8 ||
                g8b8_mip_address_supported(
                    GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRU),
                    GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRV), true, true, 0)) {
                min_filter = g8b8_single_mip_min_filter(min_filter);
            }
        }
        bool linear_filter = mag_filter == 2 &&
            (min_filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_LOD0 ||
             min_filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_NEARESTLOD ||
             min_filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD);
        bool point_filter = mag_filter == 1 &&
            (min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_LOD0 ||
             min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD ||
             min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD);
        bool mixed_filter =
            (mag_filter == 1 && min_filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_LOD0) ||
            (mag_filter == 2 && min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_LOD0);
        bool mip_min_linear =
            min_filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_NEARESTLOD ||
            min_filter == NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD;
        bool mixed_mip_filter =
            (mag_filter == 1 && mip_min_linear) ||
            (mag_filter == 2 &&
             (min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD ||
              min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD));
        bool mip_filter = false;
        bool mip_lod0 = false;
        bool mip_border = false;
        bool mip_clamp = false;
        bool mip_clamp_u = false;
        bool mip_clamp_v = false;
        bool mip_mirror_u = false;
        bool mip_mirror_v = false;
        unsigned mip_min_lod = 0;
        if (gb && !f.linear && !cubemap && state->dim_tex[i] == 2 &&
            GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS) > 1 &&
            (linear_filter || point_filter || mixed_mip_filter)) {
            uint32_t address = pgraph_reg_r(pg, NV_PGRAPH_TEXADDRESS0 + i * 4);
            unsigned addru = GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRU);
            unsigned addrv = GET_MASK(address, NV_PGRAPH_TEXADDRESS0_ADDRV);
            mip_border = addru == NV_PGRAPH_TEXADDRESS0_ADDRU_BORDER ||
                         addrv == NV_PGRAPH_TEXADDRESS0_ADDRU_BORDER;
            TextureShape shape = pgraph_get_texture_shape(pg, i);
            mip_lod0 = shape.max_mipmap_level == 0;
            mip_min_lod = shape.min_mipmap_level;
            mip_clamp_u = addru == NV_PGRAPH_TEXADDRESS0_ADDRU_CLAMP_TO_EDGE;
            mip_clamp_v = addrv == NV_PGRAPH_TEXADDRESS0_ADDRU_CLAMP_TO_EDGE;
            mip_clamp = mip_clamp_u && mip_clamp_v;
            mip_mirror_u = addru == NV_PGRAPH_TEXADDRESS0_ADDRU_MIRROR;
            mip_mirror_v = addrv == NV_PGRAPH_TEXADDRESS0_ADDRU_MIRROR;
            /* Both renderers keep the original footprint for these lower
             * clamps. A positive sampler minimum always selects minification. */
            mip_filter = mip_min_lod <= 15 &&
                g8b8_mip_address_supported(addru, addrv, mip_lod0,
                                           mixed_mip_filter, mip_min_lod) &&
                min_filter >= NV_PGRAPH_TEXFILTER0_MIN_BOX_NEARESTLOD &&
                min_filter <= NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD;
            if (mip_filter && mip_min_lod) {
                mixed_mip_filter = false;
                linear_filter = mip_min_linear;
                point_filter = !mip_min_linear;
            }
        }
        if (gb && mode == PS_TEXTUREMODES_PROJECT2D && !cubemap &&
            state->dim_tex[i] == 2 && !state->border_adjust[i] &&
            (g8b8_single_level(color_format,
                GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS)) || mip_filter) &&
            state->colorkey_mode[i] == COLOR_KEY_NONE &&
            !(state->alphakill[i] && (filter & NV_PGRAPH_TEXFILTER0_ASIGNED)) &&
            (linear_filter || point_filter || mixed_filter ||
             (mip_filter && mixed_mip_filter))) {
            unsigned signs =
                ((filter & NV_PGRAPH_TEXFILTER0_BSIGNED) ? 1 : 0) |
                ((filter & NV_PGRAPH_TEXFILTER0_GSIGNED) ? 2 : 0) |
                ((filter & NV_PGRAPH_TEXFILTER0_RSIGNED) ? 4 : 0) |
                ((filter & NV_PGRAPH_TEXFILTER0_ASIGNED) ? 8 : 0);
            if (signs && mip_filter && mip_lod0 &&
                (!mixed_mip_filter || mip_border)) {
                /* Reuse single-level point/gather keys for matching filters
                 * and mixed borders. Keep existing mixed nonborder mip keys. */
                state->g8b8_signed[i] = signs | (mip_min_linear ? 16 : 0) |
                    (mixed_mip_filter ? 64 | (mag_filter == 2 ? 32 : 0) : 0);
            } else if (signs) {
                state->g8b8_signed[i] = signs |
                    ((linear_filter || (mip_filter && mip_min_linear)) ? 16 : 0) |
                    (mixed_filter ? 64 | (mag_filter == 2 ? 32 : 16) : 0) |
                    (mip_filter ? 128 | (min_filter >=
                        NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD ? 64 : 0) |
                        ((mip_lod0 || (mip_min_lod &&
                          (mip_min_linear || min_filter ==
                           NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD))) ? 32 : 0) : 0);
                if (mip_filter && mixed_mip_filter) {
                    state->g8b8_mip_flags |= 1u << i;
                }
                if (mip_filter && mip_clamp &&
                    (mip_min_linear || mixed_mip_filter ||
                     min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD)) {
                    state->g8b8_mip_flags |= 1u << (i + 4);
                }
                if (mip_filter && (mip_clamp_u != mip_clamp_v) &&
                    (mip_min_linear || mixed_mip_filter ||
                     min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD)) {
                    state->g8b8_mip_clamp_u |= (mip_clamp_u ? 1u : 0u) << i;
                    state->g8b8_mip_clamp_v |= (mip_clamp_v ? 1u : 0u) << i;
                }
                if (mip_filter &&
                    (mip_min_linear || mixed_mip_filter ||
                     min_filter == NV_PGRAPH_TEXFILTER0_MIN_BOX_TENT_LOD)) {
                    state->g8b8_mip_mirror |= (mip_mirror_u ? 1u : 0u) << i;
                    state->g8b8_mip_mirror |= (mip_mirror_v ? 1u : 0u) << (i + 4);
                    /* Upper nibbles store two lower-mip bitplanes. Zero
                     * keeps every previously supported shader key intact. */
                    state->g8b8_mip_clamp_u |= (mip_min_lod & 1u) << (i + 4);
                    state->g8b8_mip_clamp_v |= ((mip_min_lod >> 1) & 1u) << (i + 4);
                    if (mip_min_lod >= 4) {
                        psh_g8b8_set_extended_lod(state, i, mip_min_lod,
                            mip_mirror_u ? 2 : mip_clamp_u ? 3 : 1,
                            mip_mirror_v ? 2 : mip_clamp_v ? 3 : 1);
                    }
                }
            }
            /* Centered gathers need fresh base-level programs. The upper
             * stage bit is otherwise used only by explicit mip reconstruction. */
            if (!(state->g8b8_signed[i] & 128) &&
                (state->g8b8_signed[i] & (16 | 64))) {
                state->g8b8_mip_flags |= 1u << (i + 4);
            }
        }
    }

    state->surface_zeta_format = pg->surface_shape.zeta_format;
    unsigned int z_format = GET_MASK(raster, NV_PGRAPH_SETUPRASTER_Z_FORMAT);

    switch (pg->surface_shape.zeta_format) {
    case NV097_SET_SURFACE_FORMAT_ZETA_Z16:
        state->depth_format =
            z_format ? DEPTH_FORMAT_F16 : DEPTH_FORMAT_D16;
        break;
    case NV097_SET_SURFACE_FORMAT_ZETA_Z24S8:
        state->depth_format =
            z_format ? DEPTH_FORMAT_F24 : DEPTH_FORMAT_D24;
        break;
    default:
        fprintf(stderr, "Unknown zeta surface format: 0x%x\n", pg->surface_shape.zeta_format);
        assert(!"Unknown zeta surface format");
        break;
    }

    if (ui_filter_mask && psh_ui_clamp_eligible(state, pg->surface_scale_factor,
                                               pg->primitive_mode, control)) {
        state->depth_format |= DEPTH_FORMAT_UI_CLAMP;
    }
    if (pg->primitive_mode < PRIM_TYPE_TRIANGLES ||
        GET_MASK(raster, NV_PGRAPH_SETUPRASTER_FRONTFACEMODE) !=
            NV_PGRAPH_SETUPRASTER_FRONTFACEMODE_FILL) {
        state->depth_format |= DEPTH_FORMAT_NO_BIAS;
    }
    state->depth_format |= pgraph_glsl_psh_signed_part(pg) |
                           psh_ycc_flags(pg, control);

    state->combiner_dynamic = false;
    state->alpha_dynamic = false;
    if (pgraph_gpu_boost_gl()) {
        int i = psh_family_note(state);
        /* The sibling is transient cover, not a destination: the raw state
         * flows, and first meet serves the sibling only while the exact
         * program builds off-thread. A sibling queued or already compiled
         * needs nothing more here. */
        if (i >= 0 && psh_seen[i].vary && !psh_seen[i].ready &&
            !psh_seen[i].queued &&
            psh_pending_w - psh_pending_r < ARRAY_SIZE(psh_pending)) {
            PshState dyn = *state;
            pgraph_glsl_psh_canonicalize_dynamic(&dyn);
            psh_pending[psh_pending_w % ARRAY_SIZE(psh_pending)] = dyn;
            psh_pending_w++;
            psh_seen[i].queued = true;
        }
    }
}

struct InputInfo {
    int reg, mod, chan;
};

struct InputVarInfo {
    struct InputInfo a, b, c, d;
};

struct FCInputInfo {
    struct InputInfo a, b, c, d, e, f, g;
    bool v1r0_sum, clamp_sum, inv_v1, inv_r0, enabled;
};

struct OutputInfo {
    int ab, cd, muxsum, flags, ab_op, cd_op, muxsum_op,
        mapping, ab_alphablue, cd_alphablue;
};

struct PSStageInfo {
    struct InputVarInfo rgb_input, alpha_input;
    struct OutputInfo rgb_output, alpha_output;
    int c0, c1;
};

struct PixelShader {
    GenPshGlslOptions opts;
    const PshState *state;
    bool ready; /* Experimental generator mode, never a persistent key field. */
    bool sm3;   /* For Direct3D 9's shader model 3 (pgraph_glsl_gen_psh_sm3). */
    bool ready_vk2d; /* Bounded Vulkan mode, not a persistent key field. */

    int num_stages, flags;
    struct PSStageInfo stage[8];
    struct FCInputInfo final_input;
    int tex_modes[4], input_tex[4], dot_map[4];

    MString *varE, *varF;
    MString *code;
    int cur_stage;

    int num_var_refs;
    char var_refs[32][32];
    int num_const_refs;
    char const_refs[32][32];
};

static const char *const psh_norm_names[4] = { "norm0", "norm1", "norm2", "norm3" };

static void add_var_ref(struct PixelShader *ps, const char *var)
{
    int i;
    for (i=0; i<ps->num_var_refs; i++) {
        if (strcmp((char*)ps->var_refs[i], var) == 0) return;
    }
    strcpy((char*)ps->var_refs[ps->num_var_refs++], var);
}

static void add_const_ref(struct PixelShader *ps, const char *var)
{
    int i;
    for (i=0; i<ps->num_const_refs; i++) {
        if (strcmp((char*)ps->const_refs[i], var) == 0) return;
    }
    strcpy((char*)ps->const_refs[ps->num_const_refs++], var);
}

static MString* get_var(struct PixelShader *ps, int reg, bool is_dest)
{
    switch (reg) {
    case PS_REGISTER_DISCARD:
        if (is_dest) {
            return mstring_from_str("");
        } else {
            return mstring_from_str("vec4(0.0)");
        }
        break;
    case PS_REGISTER_C0:
        if (ps->flags & PS_COMBINERCOUNT_UNIQUE_C0 || ps->cur_stage == 8) {
            MString *reg_name = mstring_from_fmt("c0_%d", ps->cur_stage);
            add_const_ref(ps, mstring_get_str(reg_name));
            return reg_name;
        } else {  // Same c0
            add_const_ref(ps, "c0_0");
            return mstring_from_str("c0_0");
        }
        break;
    case PS_REGISTER_C1:
        if (ps->flags & PS_COMBINERCOUNT_UNIQUE_C1 || ps->cur_stage == 8) {
            MString *reg_name = mstring_from_fmt("c1_%d", ps->cur_stage);
            add_const_ref(ps, mstring_get_str(reg_name));
            return reg_name;
        } else {  // Same c1
            add_const_ref(ps, "c1_0");
            return mstring_from_str("c1_0");
        }
        break;
    case PS_REGISTER_FOG:
        return mstring_from_str("pFog");
    case PS_REGISTER_V0:
        return mstring_from_str("v0");
    case PS_REGISTER_V1:
        return mstring_from_str("v1");
    case PS_REGISTER_T0:
        return mstring_from_str("t0");
    case PS_REGISTER_T1:
        return mstring_from_str("t1");
    case PS_REGISTER_T2:
        return mstring_from_str("t2");
    case PS_REGISTER_T3:
        return mstring_from_str("t3");
    case PS_REGISTER_R0:
        add_var_ref(ps, "r0");
        return mstring_from_str("r0");
    case PS_REGISTER_R1:
        add_var_ref(ps, "r1");
        return mstring_from_str("r1");
    case PS_REGISTER_V1R0_SUM:
        add_var_ref(ps, "r0");
        if (ps->final_input.clamp_sum) {
            return mstring_from_fmt(
                    "clamp(vec4(%s.rgb + %s.rgb, 0.0), 0.0, 1.0)",
                    ps->final_input.inv_v1 ? "(1.0 - v1)" : "v1",
                    ps->final_input.inv_r0 ? "(1.0 - r0)" : "r0");
        } else {
            return mstring_from_fmt(
                    "vec4(%s.rgb + %s.rgb, 0.0)",
                    ps->final_input.inv_v1 ? "(1.0 - v1)" : "v1",
                    ps->final_input.inv_r0 ? "(1.0 - r0)" : "r0");
        }
    case PS_REGISTER_EF_PROD:
        return mstring_from_fmt("vec4(%s * %s, 0.0)",
                                mstring_get_str(ps->varE),
                                mstring_get_str(ps->varF));
    default:
        fprintf(stderr, "Invalid register for get var: %d\n", reg);
        assert(!"Invalid register for get_var");
        return NULL;
    }
}

static MString* get_input_var(struct PixelShader *ps, struct InputInfo in, bool is_alpha)
{
    MString *reg = get_var(ps, in.reg, false);

    if (!is_alpha) {
        switch (in.chan) {
        case PS_CHANNEL_RGB:
            mstring_append(reg, ".rgb");
            break;
        case PS_CHANNEL_ALPHA:
            mstring_append(reg, ".aaa");
            break;
        default:
            fprintf(stderr, "Invalid PS_CHANNEL format: %d\n", in.chan);
            assert(!"Invalid PS_CHANNEL format - expected RGB or ALPHA");
            break;
        }
    } else {
        switch (in.chan) {
        case PS_CHANNEL_BLUE:
            mstring_append(reg, ".b");
            break;
        case PS_CHANNEL_ALPHA:
            mstring_append(reg, ".a");
            break;
        default:
            fprintf(stderr, "Invalid PS_CHANNEL format: %d\n", in.chan);
            assert(!"Invalid PS_CHANNEL format - expected BLUE or ALPHA");
            break;
        }
    }

    MString *res;
    switch (in.mod) {
    case PS_INPUTMAPPING_UNSIGNED_IDENTITY:
        res = mstring_from_fmt("max(%s, 0.0)", mstring_get_str(reg));
        break;
    case PS_INPUTMAPPING_UNSIGNED_INVERT:
        res = mstring_from_fmt("(1.0 - clamp(%s, 0.0, 1.0))", mstring_get_str(reg));
        break;
    case PS_INPUTMAPPING_EXPAND_NORMAL:
        res = mstring_from_fmt("(2.0 * max(%s, 0.0) - 1.0)", mstring_get_str(reg));
        break;
    case PS_INPUTMAPPING_EXPAND_NEGATE:
        res = mstring_from_fmt("(-2.0 * max(%s, 0.0) + 1.0)", mstring_get_str(reg));
        break;
    case PS_INPUTMAPPING_HALFBIAS_NORMAL:
        res = mstring_from_fmt("(max(%s, 0.0) - 0.5)", mstring_get_str(reg));
        break;
    case PS_INPUTMAPPING_HALFBIAS_NEGATE:
        res = mstring_from_fmt("(-max(%s, 0.0) + 0.5)", mstring_get_str(reg));
        break;
    case PS_INPUTMAPPING_SIGNED_IDENTITY:
        mstring_ref(reg);
        res = reg;
        break;
    case PS_INPUTMAPPING_SIGNED_NEGATE:
        res = mstring_from_fmt("-%s", mstring_get_str(reg));
        break;
    default:
        fprintf(stderr, "Invalid PS_INPUTMAPPING mode: %d\n", in.mod);
        assert(!"Invalid PS_INPUTMAPPING mode");
        break;
    }

    mstring_unref(reg);
    return res;
}

static MString* get_output(MString *reg, int mapping)
{
    MString *res;
    switch (mapping) {
    case PS_COMBINEROUTPUT_IDENTITY:
        mstring_ref(reg);
        res = reg;
        break;
    case PS_COMBINEROUTPUT_BIAS:
        res = mstring_from_fmt("(%s - 0.5)", mstring_get_str(reg));
        break;
    case PS_COMBINEROUTPUT_SHIFTLEFT_1:
        res = mstring_from_fmt("(%s * 2.0)", mstring_get_str(reg));
        break;
    case PS_COMBINEROUTPUT_SHIFTLEFT_1_BIAS:
        res = mstring_from_fmt("((%s - 0.5) * 2.0)", mstring_get_str(reg));
        break;
    case PS_COMBINEROUTPUT_SHIFTLEFT_2:
        res = mstring_from_fmt("(%s * 4.0)", mstring_get_str(reg));
        break;
    case PS_COMBINEROUTPUT_SHIFTRIGHT_1:
        res = mstring_from_fmt("(%s / 2.0)", mstring_get_str(reg));
        break;
    default:
        /* The field's encodings 0x28 and 0x38 have no defined meaning; it
         * comes from a guest register, so pass through unscaled, no abort. */
        mstring_ref(reg);
        res = reg;
        break;
    }
    return res;
}

static MString* add_stage_code(struct PixelShader *ps,
                               struct InputVarInfo input,
                               struct OutputInfo output,
                               const char *write_mask, bool is_alpha)
{
    MString *ret = mstring_new();
    MString *a = get_input_var(ps, input.a, is_alpha);
    MString *b = get_input_var(ps, input.b, is_alpha);
    MString *c = get_input_var(ps, input.c, is_alpha);
    MString *d = get_input_var(ps, input.d, is_alpha);

    const char *caster = "";
    if (strlen(write_mask) == 3) {
        caster = "vec3";
    }

    MString *ab;
    if (output.ab_op == PS_COMBINEROUTPUT_AB_DOT_PRODUCT) {
        ab = mstring_from_fmt("dot(%s, %s)",
                              mstring_get_str(a), mstring_get_str(b));
    } else {
        ab = mstring_from_fmt("(%s * %s)",
                              mstring_get_str(a), mstring_get_str(b));
    }

    MString *cd;
    if (output.cd_op == PS_COMBINEROUTPUT_CD_DOT_PRODUCT) {
        cd = mstring_from_fmt("dot(%s, %s)",
                              mstring_get_str(c), mstring_get_str(d));
    } else {
        cd = mstring_from_fmt("(%s * %s)",
                              mstring_get_str(c), mstring_get_str(d));
    }

    MString *ab_mapping = get_output(ab, output.mapping);
    MString *cd_mapping = get_output(cd, output.mapping);
    MString *ab_dest = get_var(ps, output.ab, true);
    MString *cd_dest = get_var(ps, output.cd, true);
    MString *muxsum_dest = get_var(ps, output.muxsum, true);

    bool assign_ab = false;
    bool assign_cd = false;
    bool assign_muxsum = false;

    if (mstring_get_length(ab_dest)) {
        mstring_append_fmt(ps->code, "ab.%s = clamp(%s(%s), -1.0, 1.0);\n",
                           write_mask, caster, mstring_get_str(ab_mapping));
        assign_ab = true;
    } else {
        mstring_unref(ab_dest);
        mstring_ref(ab_mapping);
        ab_dest = ab_mapping;
    }

    if (mstring_get_length(cd_dest)) {
        mstring_append_fmt(ps->code, "cd.%s = clamp(%s(%s), -1.0, 1.0);\n",
                           write_mask, caster, mstring_get_str(cd_mapping));
        assign_cd = true;
    } else {
        mstring_unref(cd_dest);
        mstring_ref(cd_mapping);
        cd_dest = cd_mapping;
    }

    MString *muxsum;
    if (output.muxsum_op == PS_COMBINEROUTPUT_AB_CD_SUM) {
        muxsum = mstring_from_fmt("(%s + %s)", mstring_get_str(ab),
                                  mstring_get_str(cd));
    } else {
        muxsum = mstring_from_fmt("((%s) ? %s(%s) : %s(%s))",
                                  (ps->flags & PS_COMBINERCOUNT_MUX_MSB) ?
                                      "r0.a >= 0.5" :
                                      "(uint(r0.a * 255.0) & 1u) == 1u",
                                  caster, mstring_get_str(cd), caster,
                                  mstring_get_str(ab));
    }

    MString *muxsum_mapping = get_output(muxsum, output.mapping);
    if (mstring_get_length(muxsum_dest)) {
        mstring_append_fmt(ps->code, "mux_sum.%s = clamp(%s(%s), -1.0, 1.0);\n",
                           write_mask, caster, mstring_get_str(muxsum_mapping));
        assign_muxsum = true;
    }

    if (assign_ab) {
        mstring_append_fmt(ret, "%s.%s = ab.%s;\n",
                           mstring_get_str(ab_dest), write_mask, write_mask);

        if (!is_alpha && output.flags & PS_COMBINEROUTPUT_AB_BLUE_TO_ALPHA) {
            mstring_append_fmt(ret, "%s.a = ab.b;\n",
                               mstring_get_str(ab_dest));
        }
    }
    if (assign_cd) {
        mstring_append_fmt(ret, "%s.%s = cd.%s;\n",
                           mstring_get_str(cd_dest), write_mask, write_mask);

        if (!is_alpha && output.flags & PS_COMBINEROUTPUT_CD_BLUE_TO_ALPHA) {
            mstring_append_fmt(ret, "%s.a = cd.b;\n",
                               mstring_get_str(cd_dest));
        }
    }
    if (assign_muxsum) {
        mstring_append_fmt(ret, "%s.%s = mux_sum.%s;\n",
                           mstring_get_str(muxsum_dest), write_mask, write_mask);
    }

    mstring_unref(a);
    mstring_unref(b);
    mstring_unref(c);
    mstring_unref(d);
    mstring_unref(ab);
    mstring_unref(cd);
    mstring_unref(ab_mapping);
    mstring_unref(cd_mapping);
    mstring_unref(ab_dest);
    mstring_unref(cd_dest);
    mstring_unref(muxsum_dest);
    mstring_unref(muxsum);
    mstring_unref(muxsum_mapping);

    return ret;
}

static void add_final_stage_code(struct PixelShader *ps, struct FCInputInfo final)
{
    ps->varE = get_input_var(ps, final.e, false);
    ps->varF = get_input_var(ps, final.f, false);

    MString *a = get_input_var(ps, final.a, false);
    MString *b = get_input_var(ps, final.b, false);
    MString *c = get_input_var(ps, final.c, false);
    MString *d = get_input_var(ps, final.d, false);
    MString *g = get_input_var(ps, final.g, true);

    mstring_append_fmt(ps->code, "fragColor.rgb = %s + mix(vec3(%s), vec3(%s), vec3(%s));\n",
                       mstring_get_str(d), mstring_get_str(c),
                       mstring_get_str(b), mstring_get_str(a));
    mstring_append_fmt(ps->code, "fragColor.a = %s;\n", mstring_get_str(g));

    mstring_unref(a);
    mstring_unref(b);
    mstring_unref(c);
    mstring_unref(d);
    mstring_unref(g);

    mstring_unref(ps->varE);
    mstring_unref(ps->varF);
    ps->varE = ps->varF = NULL;
}

static const char *get_sampler_type(struct PixelShader *ps, enum PS_TEXTUREMODES mode, int i)
{
    const char *sampler2D = "sampler2D";
    const char *sampler3D = "sampler3D";
    const char *samplerCube = "samplerCube";
    const struct PshState *state = ps->state;
    int dim = state->dim_tex[i];

    // FIXME: Cleanup
    switch (mode) {
    default:
    case PS_TEXTUREMODES_NONE:
        return NULL;

    case PS_TEXTUREMODES_PROJECT2D:
        if (dim == 2) {
            if (state->tex_x8y24[i] && ps->opts.vulkan &&
                !ps->opts.depth24_float) {
                return "usampler2D";
            }
            if (state->tex_cubemap[i]) {
                return samplerCube;
            }
            return sampler2D;
        }
        if (dim == 3) return sampler3D;
        fprintf(stderr, "Unhandled texture dimensions in get_sampler_type: mode=%d stage=%d dim=%d\n", mode, i, dim);
        assert(!"Unhandled texture dimensions");
        return NULL;

    case PS_TEXTUREMODES_BUMPENVMAP:
    case PS_TEXTUREMODES_BUMPENVMAP_LUM:
    case PS_TEXTUREMODES_DOT_ST:
        if (state->shadow_map[i]) {
            fprintf(stderr, "Shadow map support not implemented for mode %d\n", mode);
            assert(!"Shadow map support not implemented for this mode");
        }
        if (dim == 2) return sampler2D;
        if (dim == 3 && mode != PS_TEXTUREMODES_DOT_ST) return sampler3D;
        fprintf(stderr, "Unhandled texture dimensions in get_sampler_type: mode=%d stage=%d dim=%d\n", mode, i, dim);
        assert(!"Unhandled texture dimensions");
        return NULL;

    case PS_TEXTUREMODES_PROJECT3D:
    case PS_TEXTUREMODES_DOT_STR_3D:
        if (state->tex_x8y24[i] && ps->opts.vulkan &&
                !ps->opts.depth24_float) {
            return "usampler2D";
        }
        if (state->shadow_map[i]) {
            return sampler2D;
        }
        return dim == 2 ? sampler2D : sampler3D;

    case PS_TEXTUREMODES_CUBEMAP:
    case PS_TEXTUREMODES_DOT_RFLCT_DIFF:
    case PS_TEXTUREMODES_DOT_RFLCT_SPEC:
    case PS_TEXTUREMODES_DOT_STR_CUBE:
        if (state->shadow_map[i]) {
            fprintf(stderr, "Shadow map support not implemented for mode %d\n", mode);
            assert(!"Shadow map support not implemented for this mode");
        }
        assert(dim == 2);
        if (state->tex_cubemap[i]) {
            return samplerCube;
        }
        return sampler2D;

    case PS_TEXTUREMODES_DPNDNT_AR:
    case PS_TEXTUREMODES_DPNDNT_GB:
        if (state->shadow_map[i]) {
            fprintf(stderr, "Shadow map support not implemented for mode %d\n", mode);
            assert(!"Shadow map support not implemented for this mode");
        }
        assert(dim == 2);
        return sampler2D;
    }
}

static const char *shadow_comparison_map[] = {
    [SHADOW_DEPTH_FUNC_LESS] = "<",
    [SHADOW_DEPTH_FUNC_EQUAL] = "==",
    [SHADOW_DEPTH_FUNC_LEQUAL] = "<=",
    [SHADOW_DEPTH_FUNC_GREATER] = ">",
    [SHADOW_DEPTH_FUNC_NOTEQUAL] = "!=",
    [SHADOW_DEPTH_FUNC_GEQUAL] = ">=",
};

/* Decode guest F16 before interpolation. A negative texScale tags encoded
 * RAM texels; native GPU surface copies already contain normalized depth.
 * Gather at the quad center, away from hardware quad-selection boundaries;
 * host sampler filtering must never mix encoded texels. */
static void psh_append_f16_shadow(const struct PixelShader *ps, int i,
                                  const char *tex_remap, MString *vars)
{
    unsigned flags = ps->state->shadow_map[i];
    bool min_linear = flags & 4, mag_linear = flags & 8;
    mstring_append_fmt(vars,
        "vec4 t%d_depth;\n{\n"
        "vec3 fdCoord = %s(pT%d.xyw);\n"
        "vec2 fdUV = fdCoord.xy / fdCoord.z;\n"
        "vec2 fdSize = vec2(textureSize(texSamp%d, 0));\n",
        i, tex_remap, i, i);
    if (min_linear == mag_linear) {
        mstring_append_fmt(vars, "bool fdLinear = %s;\n",
                           min_linear ? "true" : "false");
    } else {
        mstring_append_fmt(vars,
            "bool fdLinear = textureQueryLod(texSamp%d, fdUV).y %s 0.0;\n",
            i, min_linear ? ">" : "<=");
    }
    mstring_append_fmt(vars,
        "vec4 fdRaw; vec2 fdFrac = vec2(0.0);\n"
        "if (fdLinear) {\n"
        " vec2 fdPos = fdUV * fdSize - 0.5;\n"
        " fdFrac = fract(fdPos);\n"
        " vec2 fdQuad = (floor(fdPos) + 1.0) / fdSize;\n"
        " fdRaw = textureGather(texSamp%d, fdQuad, 0).wzxy;\n"
        "} else {\n"
        " vec2 fdPoint = (floor(fdUV * fdSize) + 0.5) / fdSize;\n"
        " fdRaw = vec4(textureLod(texSamp%d, fdPoint, 0.0).r);\n"
        "}\n"
        "vec4 fdValue;\n"
        "if (texScale[%d] < 0.0) {\n"
        " uvec4 fdBits = uvec4(round(fdRaw * 65535.0));\n"
        " fdValue = uintBitsToFloat((fdBits << 11) + uvec4(0x3c000000u));\n"
        " fdValue = mix(fdValue, vec4(0.0), equal(fdBits, uvec4(0u)));\n"
        "} else { fdValue = fdRaw * 511.9375; }\n"
        "t%d_depth = vec4(mix(mix(fdValue.x,fdValue.y,fdFrac.x),\n"
        "                     mix(fdValue.z,fdValue.w,fdFrac.x),fdFrac.y),0.0,1.0,0.0);\n"
        "}\n", i, i, i, i);
}

static void psh_append_shadowmap(const struct PixelShader *ps, int i, bool compare_z, MString *vars)
{
    if (ps->state->shadow_depth_func == SHADOW_DEPTH_FUNC_NEVER) {
        mstring_append_fmt(vars, "vec4 t%d = vec4(0.0);\n", i);
        return;
    }

    if (ps->state->shadow_depth_func == SHADOW_DEPTH_FUNC_ALWAYS) {
        mstring_append_fmt(vars, "vec4 t%d = vec4(1.0);\n", i);
        return;
    }

    const char *tex_remap = ps->state->rect_tex[i] ? psh_norm_names[i] : "";

    const char *comparison = shadow_comparison_map[ps->state->shadow_depth_func];

    bool extract_msb_24b = ps->state->tex_x8y24[i] && ps->opts.vulkan &&
                           !ps->opts.depth24_float;

    if (ps->state->shadow_map[i] & 2) {
        psh_append_f16_shadow(ps, i, tex_remap, vars);
    } else {
        mstring_append_fmt(
            vars, "%svec4 t%d_depth%s = textureProj(texSamp%d, %s(pT%d.xyw));\n",
            extract_msb_24b ? "u" : "", i, extract_msb_24b ? "_raw" : "", i,
            tex_remap, i);
    }

    if (extract_msb_24b) {
        mstring_append_fmt(vars,
                           "vec4 t%d_depth = vec4(float(t%d_depth_raw.x >> 8) "
                           "/ 0xFFFFFF, 1.0, 0.0, 0.0);\n",
                           i, i);
    }

    // Depth.y != 0 indicates 24 bit; depth.z != 0 indicates float.
    if (compare_z) {
        mstring_append_fmt(
            vars,
            "float t%d_max_depth;\n"
            "if (t%d_depth.y > 0) {\n"
            "  t%d_max_depth = 0xFFFFFF;\n"
            "} else {\n"
            "  t%d_max_depth = t%d_depth.z > 0 ? 511.9375 : 0xFFFF;\n"
            "}\n", i, i, i, i, i);
        if (!(ps->state->shadow_map[i] & 2)) {
            mstring_append_fmt(vars, "t%d_depth.x *= t%d_max_depth;\n", i, i);
        }
        mstring_append_fmt(
            vars,
            "pT%d.z = clamp(pT%d.z / pT%d.w, 0, t%d_max_depth);\n"
            "vec4 t%d = vec4(t%d_depth.x %s pT%d.z ? 1.0 : 0.0);\n",
            i, i, i, i, i, i, comparison, i);
    } else {
        mstring_append_fmt(
            vars,
            "vec4 t%d = vec4(t%d_depth.x %s 0.0 ? 1.0 : 0.0);\n",
            i, i, comparison);
    }
}

/* No shader image stores or atomics are emitted. Delaying framebuffer/depth
 * suppression preserves texture helper lanes without publishing killed pixels.
 * An early non-uniform discard makes later implicit derivatives undefined:
 * a rejected helper can otherwise select mip 0 instead of mip 8 in NGB.
 * GL's generator revision invalidates old binaries; Vulkan keeps its existing
 * explicitly keyed mode and byte-identical source behavior. */
static bool psh_preserve_helpers(const struct PixelShader *ps)
{
    return (PGRAPH_GLSL_GL_DEFAULT_HELPERS && !ps->opts.vulkan) ||
           ps->ready ||
           (ps->state->depth_format & DEPTH_FORMAT_HELPER_LIVENESS);
}
static const char *psh_kill_statement(const struct PixelShader *ps)
{
    return psh_preserve_helpers(ps) ? "fsKill=true;" : "discard;";
}

static void psh_append_depth_range_test(const struct PixelShader *ps,
                                        MString *out)
{
    if (ps->sm3) {
        return; /* the device clips */
    }
    if (ps->ready) {
        mstring_append(out,
            "if((fsControl[0].x&4u)!=0u){\n"
            "if(zvalue<clipRange.z||clipRange.w<zvalue)fsKill=true;\n"
            "}else{zvalue=clamp(zvalue,clipRange.z,clipRange.w); }\n");
    } else if (ps->state->depth_clipping) {
        mstring_append(out, psh_preserve_helpers(ps) ?
            "if (zvalue < clipRange.z || clipRange.w < zvalue) {\n  fsKill=true;\n}\n" :
            "if (zvalue < clipRange.z || clipRange.w < zvalue) {\n  discard;\n}\n");
    } else {
        mstring_append(out, "zvalue = clamp(zvalue, clipRange.z, clipRange.w);\n");
    }
}

// Adjust the s, t coordinates in the given VAR to account for the 4 texel
// border supported by the hardware.
static void apply_border_adjustment(const struct PixelShader *ps, MString *vars, int tex_index, const char *var_template)
{
    int i = tex_index;
    if (!ps->state->border_adjust[i]) {
        return;
    }

    char var_name[32] = {0};
    snprintf(var_name, sizeof(var_name), var_template, i);

    mstring_append_fmt(
        vars,
        "%s.xyz = (%s.xyz * borderLogicalSize[%d] + vec3(4, 4, 4)) *"
        " borderInvRealSize[%d];\n",
        var_name, var_name, i, i);
}

/* Only convolution programs need these immutable shader declarations. */
static void psh_append_convolution_tables(MString *preflight)
{
    mstring_append(preflight,
        "const float[9] gaussian3x3 = float[9](\n"
        "    1.0/16.0, 2.0/16.0, 1.0/16.0,\n"
        "    2.0/16.0, 4.0/16.0, 2.0/16.0,\n"
        "    1.0/16.0, 2.0/16.0, 1.0/16.0);\n"
        "const vec2[9] convolution3x3 = vec2[9](\n"
        "    vec2(-1.0,-1.0),vec2(0.0,-1.0),vec2(1.0,-1.0),\n"
        "    vec2(-1.0, 0.0),vec2(0.0, 0.0),vec2(1.0, 0.0),\n"
        "    vec2(-1.0, 1.0),vec2(0.0, 1.0),vec2(1.0, 1.0));\n");
}

static void apply_convolution_filter(const struct PixelShader *ps, MString *vars, int tex)
{
    assert(ps->state->dim_tex[tex] == 2);
    // FIXME: Quincunx
    /* The convolution footprint is measured in texels after projection;
     * adding offsets before the divide would scale the kernel by 1/Q. */

    const char *tex_remap = ps->state->rect_tex[tex] ? psh_norm_names[tex] : "";

    mstring_append_fmt(vars,
        "vec3 convCoord%d = %s(pT%d.xyw);\n"
        "vec2 convUV%d = convCoord%d.xy / convCoord%d.z;\n"
        "vec2 convStep%d = 1.0 / vec2(textureSize(texSamp%d, 0));\n"
        "vec4 t%d = vec4(0.0);\n"
        "for (int i = 0; i < 9; i++) {\n"
        "    vec2 uv = convUV%d + convolution3x3[i] * convStep%d;\n"
        "    t%d += texture(texSamp%d, uv) * gaussian3x3[i];\n"
        "}\n", tex, tex_remap, tex, tex, tex, tex, tex, tex, tex,
        tex, tex, tex, tex);
}

static void define_colorkey_comparator(MString *preflight)
{
    // clang-format off
    mstring_append(
        preflight,
        "bool check_color_key(vec4 texel, uint color_key, uint color_key_mask) {\n"
        "    uvec4 c = uvec4(texel * 255.0 + 0.5);\n"
        "    uint color = (c.a << 24) | (c.r << 16) | (c.g << 8) | c.b;\n"
        "    return (color & color_key_mask) == (color_key & color_key_mask);\n"
        "}\n");
    // clang-format on
}

/* Register-driven combiner: the stage programs stay in PGRAPH register form
 * (combCtl/combRgbIn/...) and one generated shader interprets them, exactly as
 * the hardware does. Emitted only for states flagged combiner_dynamic. */
/* The ready shader must not index its mutable per-fragment register bank
 * dynamically. Keep bank accesses constant so the GPU compiler can retain
 * them as scalar registers instead of a local-memory array. Selection uses
 * uniform register numbers; no arithmetic or component-write order changes.
 * This is source assembly from immutable spans, not a second payload owner. */
static void psh_ready_combiner_helpers(MString *out, const char *source)
{
    static const char declaration[] = "vec4 cregs[16];\n";
    assert(!strncmp(source, declaration, sizeof(declaration) - 1));
    mstring_append(out, declaration);
    mstring_append(out, "bool cbfast(uint ri,uint ro,uint ai,uint ao,int s);\n"
                        "bool cbfinal();\n");
    mstring_append(out, "vec4 cbget(uint reg) { switch(reg) {\n");
    for (unsigned i = 0; i < 16; i++)
        mstring_append_fmt(out, "case %uu: return cregs[%u];\n", i, i);
    mstring_append(out, "default: return vec4(0.0); } }\n");
    for (unsigned component = 0; component < 3; component++) {
        const char *type = component == 0 ? "vec3" : component == 1 ? "float" : "vec4";
        const char *field = component == 0 ? "rgb" : component == 1 ? "a" : "rgba";
        unsigned width = component == 0 ? 3 : component == 1 ? 1 : 4;
        mstring_append_fmt(out, "void cbset%u(uint reg,%s x) { switch(reg) {\n", width, type);
        for (unsigned i = 1; i < 16; i++)
            mstring_append_fmt(out, "case %uu: cregs[%u].%s=x; return;\n", i, i, field);
        mstring_append(out, "default: return; } }\n");
    }
    static const struct { const char *before, *after; } edits[] = {
        {"return cregs[reg];", "return cbget(reg);"},
        {"cregs[reg].rgb = x;", "cbset3(reg,x);"},
        {"cregs[reg].a = x;", "cbset1(reg,x);"},
        {"void comb_stage(int s) {\n", "void comb_stage(int s) {\n"
         " if(cbfast(combRgbIn[s],combRgbOut[s],combAlphaIn[s],combAlphaOut[s],s))return;\n"},
        {"void comb_final() {\n", "void comb_final() {\n if(cbfinal())return;\n"},
    };
    const char *cursor = source + sizeof(declaration) - 1;
    for (unsigned i = 0; i < ARRAY_SIZE(edits); i++) {
        const char *end = strstr(cursor, edits[i].before);
        assert(end);
        g_string_append_len(out->gstr, cursor, end - cursor);
        mstring_append(out, edits[i].after);
        cursor = end + strlen(edits[i].before);
    }
    mstring_append(out, cursor);
    /* Uniform descriptors select this exact RGBA modulation shape before any
     * bank mutation. Other shapes retain the complete interpreter. */
    mstring_append(out,
        "vec4 cbin4(uint b,int s){vec4 v=comb_fetch(b&15u,s);uint m=(b>>5u)&7u;\n"
        " vec4 x=m==1u?clamp(v,0.0,1.0):(m>=6u?v:max(v,0.0));return x*cmap_s[m]+cmap_b[m];}\n"
        "bool cbzero(uint pair){uint a=(pair>>13u)&7u;uint b=(pair>>5u)&7u;\n"
        " return (pair&0x0f0fu)==0u&&(a==0u||a==6u)&&(b==0u||b==6u); }\n"
        "uvec4 cbprod(uint ins,uint outs,bool rgb){uint d=outs&0xfffu;uint f=outs>>12u;\n"
        " if(rgb&&(((d&0xf0u)!=0u&&(f&128u)!=0u)||((d&15u)!=0u&&(f&64u)!=0u)))return uvec4(0u);\n"
        " uint a=ins>>24u;uint b=(ins>>16u)&255u;uint flag=rgb&&((f&2u)!=0u)?2u:0u;\n"
        " if((d&0xf0fu)==0u)return uvec4((d>>4u)&15u,a,b,flag);\n"
        " a=(ins>>8u)&255u;b=ins&255u;flag=rgb&&((f&1u)!=0u)?2u:0u;\n"
        " if((d&0xff0u)==0u)return uvec4(d&15u,a,b,flag);\n"
        " if((d&255u)!=0u||(f&4u)!=0u)return uvec4(0u);\n"
        " if(cbzero(ins>>16u))return uvec4((d>>8u)&15u,a,b,flag|5u);\n"
        " if(cbzero(ins&65535u))return uvec4((d>>8u)&15u,ins>>24u,(ins>>16u)&255u,1u|(rgb&&((f&2u)!=0u)?2u:0u));\n"
        " return uvec4(0u); }\n"
        "bool cbfast(uint ri,uint ro,uint ai,uint ao,int s){\n"
        " uint dest=(ro>>4u)&15u;uint rf=ro>>12u;uint af=ao>>12u;\n"
        " if(dest!=0u&&(ro&0xf0fu)==0u&&(ao&0xfffu)==(dest<<4u)&&\n"
        "    (rf&0xc2u)==0u&&((rf^af)&0x38u)==0u&&(ri&0x10100000u)==0u&&(ai>>16u)==((ri>>16u)|0x1010u)){\n"
        "  vec4 x=cbin4(ri>>24u,s)*cbin4((ri>>16u)&255u,s);uint m=(rf>>3u)&7u;\n"
        "  x=clamp((x+omap_b[m])*omap_s[m],-1.0,1.0);cbset4(dest,x);return true; }\n"
        " uvec4 r=cbprod(ri,ro,true);uvec4 a=cbprod(ai,ao,false);if(r.x==0u||a.x==0u)return false;\n"
        " vec3 ra=comb_in_rgb(r.y,s);vec3 rb=comb_in_rgb(r.z,s);\n"
        " vec3 rgb=(r.w&2u)!=0u?vec3(dot(ra,rb)):ra*rb;\n"
        " float alpha=comb_in_a(a.y,s)*comb_in_a(a.z,s);\n"
        " if((r.w&1u)!=0u)rgb=(r.w&4u)!=0u?vec3(0.0)+rgb:rgb+vec3(0.0);\n"
        " if((a.w&1u)!=0u)alpha=(a.w&4u)!=0u?0.0+alpha:alpha+0.0;\n"
        " rgb=clamp(comb_map3(rgb,(rf>>3u)&7u),-1.0,1.0);alpha=clamp(comb_map1(alpha,(af>>3u)&7u),-1.0,1.0);\n"
        " cbset3(r.x,rgb);cbset1(a.x,alpha);return true;}\n"
        /* These final descriptors do not read E/F. Keep the original input
         * mappings, sum clamp, mix order and zero additions exactly. */
        "bool cbfinal(){if((combFinal1&~128u)!=0x1c00u)return false;\n"
        " if(combFinal0!=0x0000000cu&&combFinal0!=0x130c0300u&&combFinal0!=0x130e0300u)return false;\n"
        " if(combFinal0==0x0000000cu){\n"
        "  fragColor.rgb=comb_in_rgb(12u,8)+mix(comb_in_rgb(0u,8),comb_in_rgb(0u,8),comb_in_rgb(0u,8));\n"
        " }else{vec3 b;\n"
        "  if(combFinal0==0x130c0300u)b=comb_in_rgb(12u,8);\n"
        "  else{vec3 sum=cregs[5].rgb+cregs[12].rgb;\n"
        "   if((combFinal1&128u)!=0u)sum=clamp(sum,0.0,1.0);cregs[14]=vec4(sum,0.0);b=comb_in_rgb(14u,8); }\n"
        "  fragColor.rgb=comb_in_rgb(0u,8)+mix(comb_in_rgb(3u,8),b,comb_in_rgb(0x13u,8));\n"
        " }fragColor.a=comb_in_a(0x1cu,8);return true;}\n");
}

static void emit_dynamic_combiner(struct PixelShader *ps, MString *preflight)
{
    static const char helpers[] =
        "vec4 cregs[16];\n"
        "vec4 comb_fetch(uint reg, int stage) {\n"
        "    if (reg == 1u) {\n"
        "        return consts[((stage == 8 || (combCtl & 0x1000u) != 0u)"
                             " ? stage : 0) * 2];\n"
        "    }\n"
        "    if (reg == 2u) {\n"
        "        return consts[((stage == 8 || (combCtl & 0x10000u) != 0u)"
                             " ? stage : 0) * 2 + 1];\n"
        "    }\n"
        "    return cregs[reg];\n"
        "}\n"
        /* Mapping switches compile poorly (select-chain blowup at link);
         * scale/bias tables express the same eight functions. */
        "const float cmap_s[8] = float[8](1.0, -1.0, 2.0, -2.0, 1.0, -1.0,"
                                        " 1.0, -1.0);\n"
        "const float cmap_b[8] = float[8](0.0, 1.0, -1.0, 1.0, -0.5, 0.5,"
                                        " 0.0, 0.0);\n"
        "const float omap_s[8] = float[8](1.0, 1.0, 2.0, 2.0, 4.0, 1.0,"
                                        " 0.5, 1.0);\n"
        "const float omap_b[8] = float[8](0.0, -0.5, 0.0, -0.5, 0.0, 0.0,"
                                        " 0.0, 0.0);\n"
        "vec3 comb_in_rgb(uint b, int stage) {\n"
        "    vec4 v = comb_fetch(b & 0xFu, stage);\n"
        "    vec3 x = ((b & 0x10u) != 0u) ? v.aaa : v.rgb;\n"
        "    uint m = (b >> 5) & 7u;\n"
        "    vec3 base = (m == 1u) ? clamp(x, 0.0, 1.0)"
                     " : ((m >= 6u) ? x : max(x, 0.0));\n"
        "    return base * cmap_s[m] + cmap_b[m];\n"
        "}\n"
        "float comb_in_a(uint b, int stage) {\n"
        "    vec4 v = comb_fetch(b & 0xFu, stage);\n"
        "    float x = ((b & 0x10u) != 0u) ? v.a : v.b;\n"
        "    uint m = (b >> 5) & 7u;\n"
        "    float base = (m == 1u) ? clamp(x, 0.0, 1.0)"
                     " : ((m >= 6u) ? x : max(x, 0.0));\n"
        "    return base * cmap_s[m] + cmap_b[m];\n"
        "}\n"
        "vec3 comb_map3(vec3 x, uint m) {\n"
        "    return (x + omap_b[m]) * omap_s[m];\n"
        "}\n"
        "float comb_map1(float x, uint m) {\n"
        "    return (x + omap_b[m]) * omap_s[m];\n"
        "}\n"
        "void comb_write3(uint reg, vec3 x) {\n"
        "    if (reg != 0u) { cregs[reg].rgb = x; }\n"
        "}\n"
        "void comb_write1(uint reg, float x) {\n"
        "    if (reg != 0u) { cregs[reg].a = x; }\n"
        "}\n"
        "void comb_stage(int s) {\n"
        "    uint rin = combRgbIn[s];\n"
        "    uint rout = combRgbOut[s];\n"
        "    uint ain = combAlphaIn[s];\n"
        "    uint aout = combAlphaOut[s];\n"
        "    uint rf = rout >> 12;\n"
        "    uint af = aout >> 12;\n"
        "    vec3 ra = comb_in_rgb((rin >> 24) & 0xFFu, s);\n"
        "    vec3 rb = comb_in_rgb((rin >> 16) & 0xFFu, s);\n"
        "    vec3 rc = comb_in_rgb((rin >> 8) & 0xFFu, s);\n"
        "    vec3 rd = comb_in_rgb(rin & 0xFFu, s);\n"
        "    float a_a = comb_in_a((ain >> 24) & 0xFFu, s);\n"
        "    float a_b = comb_in_a((ain >> 16) & 0xFFu, s);\n"
        "    float a_c = comb_in_a((ain >> 8) & 0xFFu, s);\n"
        "    float a_d = comb_in_a(ain & 0xFFu, s);\n"
        "    vec3 rab = ((rf & 2u) != 0u) ? vec3(dot(ra, rb)) : (ra * rb);\n"
        "    vec3 rcd = ((rf & 1u) != 0u) ? vec3(dot(rc, rd)) : (rc * rd);\n"
        "    float aab = a_a * a_b;\n"
        "    float acd = a_c * a_d;\n"
        "    bool mux = ((combCtl & 0x100u) != 0u)"
                     " ? (cregs[12].a >= 0.5)"
                     " : ((uint(cregs[12].a * 255.0) & 1u) == 1u);\n"
        "    vec3 rmux = ((rf & 4u) != 0u) ? (mux ? rcd : rab) : (rab + rcd);\n"
        "    float amux = ((af & 4u) != 0u) ? (mux ? acd : aab) : (aab + acd);\n"
        "    uint rmap = (rf >> 3) & 7u;\n"
        "    uint amap = (af >> 3) & 7u;\n"
        "    rab = clamp(comb_map3(rab, rmap), -1.0, 1.0);\n"
        "    rcd = clamp(comb_map3(rcd, rmap), -1.0, 1.0);\n"
        "    rmux = clamp(comb_map3(rmux, rmap), -1.0, 1.0);\n"
        "    aab = clamp(comb_map1(aab, amap), -1.0, 1.0);\n"
        "    acd = clamp(comb_map1(acd, amap), -1.0, 1.0);\n"
        "    amux = clamp(comb_map1(amux, amap), -1.0, 1.0);\n"
        "    comb_write3((rout >> 4) & 0xFu, rab);\n"
        "    if ((rf & 0x80u) != 0u) { comb_write1((rout >> 4) & 0xFu, rab.b); }\n"
        "    comb_write3(rout & 0xFu, rcd);\n"
        "    if ((rf & 0x40u) != 0u) { comb_write1(rout & 0xFu, rcd.b); }\n"
        "    comb_write3((rout >> 8) & 0xFu, rmux);\n"
        "    comb_write1((aout >> 4) & 0xFu, aab);\n"
        "    comb_write1(aout & 0xFu, acd);\n"
        "    comb_write1((aout >> 8) & 0xFu, amux);\n"
        "}\n"
        "void comb_final() {\n"
        "    if ((combFinal0 | combFinal1) == 0u) {\n"
        /* All-zero registers output zero: fragColor is never left unset. */
        "        fragColor = vec4(0.0);\n"
        "        return;\n"
        "    }\n"
        "    uint flags = combFinal1 & 0xFFu;\n"
        "    vec3 s1 = ((flags & 0x40u) != 0u) ? (1.0 - cregs[5]).rgb"
                                              " : cregs[5].rgb;\n"
        "    vec3 s2 = ((flags & 0x20u) != 0u) ? (1.0 - cregs[12]).rgb"
                                              " : cregs[12].rgb;\n"
        "    vec3 sum = s1 + s2;\n"
        "    if ((flags & 0x80u) != 0u) { sum = clamp(sum, 0.0, 1.0); }\n"
        "    cregs[14] = vec4(sum, 0.0);\n"
        "    vec3 fe = comb_in_rgb((combFinal1 >> 24) & 0xFFu, 8);\n"
        "    vec3 ff = comb_in_rgb((combFinal1 >> 16) & 0xFFu, 8);\n"
        "    cregs[15] = vec4(fe * ff, 0.0);\n"
        "    vec3 fa = comb_in_rgb((combFinal0 >> 24) & 0xFFu, 8);\n"
        "    vec3 fb = comb_in_rgb((combFinal0 >> 16) & 0xFFu, 8);\n"
        "    vec3 fc = comb_in_rgb((combFinal0 >> 8) & 0xFFu, 8);\n"
        "    vec3 fd = comb_in_rgb(combFinal0 & 0xFFu, 8);\n"
        "    fragColor.rgb = fd + mix(fc, fb, fa);\n"
        "    fragColor.a = comb_in_a((combFinal1 >> 8) & 0xFFu, 8);\n"
        "}\n";
    if (ps->ready) psh_ready_combiner_helpers(preflight, helpers);
    else mstring_append(preflight, helpers);

    mstring_append(ps->code, "// Dynamic combiner\n");
    for (int i = 0; i < 16; i++) {
        const char *init;
        switch (i) {
        case 3: init = "pFog"; break;
        case 4: init = "v0"; break;
        case 5: init = "v1"; break;
        case 8: init = "t0"; break;
        case 9: init = "t1"; break;
        case 10: init = "t2"; break;
        case 11: init = "t3"; break;
        case 12: init = ps->ready || ps->ready_vk2d || ps->tex_modes[0] != PS_TEXTUREMODES_NONE ?
                        "vec4(0.0, 0.0, 0.0, t0.a)" : "vec4(0.0, 0.0, 0.0, 1.0)";
            break;
        default: init = "vec4(0.0)"; break;
        }
        mstring_append_fmt(ps->code, "cregs[%d] = %s;\n", i, init);
    }
    mstring_append(ps->code,
        "for (int s = 0; s < int(combCtl & 0xFFu); s++) { comb_stage(s); }\n"
        "comb_final();\n");
}

/* Decode before filtering within a mip and between mips. The sampler query
 * supplies bias, mip selection and upper clamping. texelFetch needs explicit
 * address handling. No implicit derivatives are used after the query. */
static void psh_append_signed_g8b8_mips(const struct PixelShader *ps, MString *vars,
                                        int source, unsigned signs)
{
    bool mixed = ps->state->g8b8_mip_flags & (1u << source);
    bool clamp = ps->state->g8b8_mip_flags & (1u << (source + 4));
    bool clamp_u = clamp || (ps->state->g8b8_mip_clamp_u & (1u << source));
    bool clamp_v = clamp || (ps->state->g8b8_mip_clamp_v & (1u << source));
    bool mirror_u = ps->state->g8b8_mip_mirror & (1u << source);
    bool mirror_v = ps->state->g8b8_mip_mirror & (1u << (source + 4));
    unsigned min_lod = ((ps->state->g8b8_mip_clamp_u >> (source + 4)) & 1u) |
                      (((ps->state->g8b8_mip_clamp_v >> (source + 4)) & 1u) << 1);
    unsigned address_u, address_v;
    bool extended = psh_g8b8_get_extended_lod(ps->state, source, &min_lod,
                                            &address_u, &address_v);
    if (extended) {
        mixed = false;
        clamp_u = address_u == 3;
        clamp_v = address_v == 3;
        mirror_u = address_u == 2;
        mirror_v = address_v == 2;
    }
    bool linear = (signs & 16) || mixed;
    bool trilinear = signs & 64;
    mstring_append_fmt(vars,
        "vec2 gbCoord%d = pT%d.xy / %spT%d.w%s;\n",
        source, source, ps->opts.vulkan ? "max(" : "(", source,
        ps->opts.vulkan ? ", 1e-15)" : ")");
    if (mixed) {
        g_autofree gchar *lod = signs & 32 ? g_strdup("0.0") :
            g_strdup_printf("max(gbQuery%d.x, 0.0)", source);
        mstring_append_fmt(vars,
            "vec2 gbQuery%d = textureQueryLod(texSamp%d, gbCoord%d);\n"
            "float gbLod%d = %s;\n"
            "bool gbLinear%d = gbQuery%d.y %s 0.0;\n",
            source, source, source, source,
            lod,
            source, source, signs & 16 ? ">" : "<=");
    } else if ((signs & 32) && !min_lod) {
        /* Some drivers' LOD queries ignore a zero maximum even when their
         * sampling honors it. Also avoid querying an overridden footprint. */
        mstring_append_fmt(vars, "float gbLod%d = 0.0;\n", source);
    } else if (min_lod && (ps->opts.vulkan || (signs & 32) || extended)) {
        /* Image LOD queries do not reliably apply the sampler's lower
         * clamp. New GL lower-clamp programs also use absolute mip levels;
         * their bit-five tag or extended marker keeps old base-relative
         * shader seeds distinct. */
        mstring_append_fmt(vars,
            "float gbLod%d = max(textureQueryLod(texSamp%d, gbCoord%d).x, %u.0);\n",
            source, source, source, min_lod);
    } else {
        mstring_append_fmt(vars,
            "float gbLod%d = max(textureQueryLod(texSamp%d, gbCoord%d).x, 0.0);\n",
            source, source, source);
    }
    g_autofree gchar *offset = mixed ?
        g_strdup_printf(" - (gbLinear%d ? 0.5 : 0.0)", source) : NULL;
    for (int mip = 0; mip < (trilinear ? 2 : 1); mip++) {
        mstring_append_fmt(vars,
            "int gbLevel%d_%d = int(%s(gbLod%d));\n"
            "vec2 gbSize%d_%d = vec2(textureSize(texSamp%d, gbLevel%d_%d));\n"
            "vec2 gbPos%d_%d = gbCoord%d * gbSize%d_%d%s;\n"
            "vec2 gbBase%d_%d = floor(gbPos%d_%d);\n",
            source, mip, mip ? "ceil" : "floor", source,
            source, mip, source, source, mip,
            source, mip, source, source, mip,
            mixed ? offset : linear ? " - 0.5" : "",
            source, mip, source, mip);
        for (int tap = 0; tap < (linear ? 4 : 1); tap++) {
            if (mixed && tap == 1) {
                mstring_append_fmt(vars,
                    "vec2 gbMip%d_%d = gbTap%d_%d_0;\nif (gbLinear%d) {\n",
                    source, mip, source, mip, source);
            }
            if (mirror_u || mirror_v) {
                mstring_append_fmt(vars,
                    "vec2 gbTap%d_%d_%d = texelFetch(texSamp%d, ivec2(",
                    source, mip, tap, source);
                for (int axis = 0; axis < 2; axis++) {
                    bool mirror = axis ? mirror_v : mirror_u;
                    bool edge = axis ? clamp_v : clamp_u;
                    char component = axis ? 'y' : 'x';
                    int texel = axis ? tap >> 1 : tap & 1;
                    if (axis) {
                        mstring_append(vars, ", ");
                    }
                    if (mirror) {
                        /* Reflect integer texel indices, duplicating the edge
                         * texel at each turn, including negative periods. */
                        mstring_append_fmt(vars,
                            "gbSize%d_%d.%c - 0.5 - abs(mod(gbBase%d_%d.%c + %d.0, "
                            "2.0 * gbSize%d_%d.%c) - (gbSize%d_%d.%c - 0.5))",
                            source, mip, component, source, mip, component, texel,
                            source, mip, component, source, mip, component);
                    } else {
                        mstring_append_fmt(vars,
                            "%s(gbBase%d_%d.%c + %d.0, %sgbSize%d_%d.%c%s)",
                            edge ? "clamp" : "mod", source, mip, component, texel,
                            edge ? "0.0, " : "", source, mip, component,
                            edge ? " - 1.0" : "");
                    }
                }
                mstring_append_fmt(vars, "), gbLevel%d_%d).bg;\n", source, mip);
            } else if (clamp_u == clamp_v) {
                mstring_append_fmt(vars,
                    "vec2 gbTap%d_%d_%d = texelFetch(texSamp%d, "
                    "ivec2(%s(gbBase%d_%d + vec2(%d.0, %d.0), %sgbSize%d_%d%s)), "
                    "gbLevel%d_%d).bg;\n",
                    source, mip, tap, source, clamp_u ? "clamp" : "mod",
                    source, mip, tap & 1, tap >> 1, clamp_u ? "vec2(0.0), " : "",
                    source, mip, clamp_u ? " - 1.0" : "", source, mip);
            } else {
                mstring_append_fmt(vars,
                    "vec2 gbTap%d_%d_%d = texelFetch(texSamp%d, "
                    "ivec2(%s(gbBase%d_%d.x + %d.0, %sgbSize%d_%d.x%s), "
                    "%s(gbBase%d_%d.y + %d.0, %sgbSize%d_%d.y%s)), gbLevel%d_%d).bg;\n",
                    source, mip, tap, source,
                    clamp_u ? "clamp" : "mod", source, mip, tap & 1,
                    clamp_u ? "0.0, " : "", source, mip, clamp_u ? " - 1.0" : "",
                    clamp_v ? "clamp" : "mod", source, mip, tap >> 1,
                    clamp_v ? "0.0, " : "", source, mip, clamp_v ? " - 1.0" : "",
                    source, mip);
            }
            mstring_append_fmt(vars,
                "gbTap%d_%d_%d = vec2(sign3(gbTap%d_%d_%d.x), "
                "sign3(gbTap%d_%d_%d.y));\n",
                source, mip, tap, source, mip, tap, source, mip, tap);
        }
        if (linear) {
            mstring_append_fmt(vars,
                "vec2 gbWeight%d_%d = fract(gbPos%d_%d);\n"
                "%sgbMip%d_%d = mix(mix(gbTap%d_%d_0, gbTap%d_%d_1, gbWeight%d_%d.x), "
                "mix(gbTap%d_%d_2, gbTap%d_%d_3, gbWeight%d_%d.x), gbWeight%d_%d.y);\n",
                source, mip, source, mip, mixed ? "" : "vec2 ", source, mip,
                source, mip, source, mip, source, mip,
                source, mip, source, mip, source, mip, source, mip);
            if (mixed) {
                mstring_append(vars, "}\n");
            }
        }
    }
    const char *value = linear ? "gbMip" : "gbTap";
    const char *suffix = linear ? "" : "_0";
    if (trilinear) {
        mstring_append_fmt(vars,
            "vec2 signedGB%d = mix(%s%d_0%s, %s%d_1%s, fract(gbLod%d));\n",
            source, value, source, suffix, value, source, suffix, source);
    } else {
        mstring_append_fmt(vars, "vec2 signedGB%d = %s%d_0%s;\n",
                           source, value, source, suffix);
    }
}

/* A G8B8 texel's first byte feeds R/B, its second feeds G/A. Gather
 * preserves the sampler's address modes while decoding each tap before the
 * interpolation. Keep this result separate until dependent texture stages
 * finish: their byte mappings differ from the signed combiner input. */
static void psh_append_signed_g8b8(const struct PixelShader *ps, MString *vars,
                                   int source)
{
    unsigned signs = ps->state->g8b8_signed[source];
    if (!signs) {
        return;
    }
    if ((signs & 128) && ((signs & (16 | 64)) ||
                        (ps->state->g8b8_mip_flags & (1u << source)))) {
        psh_append_signed_g8b8_mips(ps, vars, source, signs);
        return;
    }
    mstring_append_fmt(vars, "vec2 signedGB%d = vec2(sign3(t%d.b), sign3(t%d.g));\n",
                       source, source, source);
    if (!(signs & (16 | 64))) {
        return;
    }
    if (ps->state->rect_tex[source]) {
        mstring_append_fmt(vars,
            "vec2 gbCoord%d = norm%d(pT%d.xy / %spT%d.w%s);\n",
            source, source, source, ps->opts.vulkan ? "max(" : "(", source,
            ps->opts.vulkan ? ", 1e-15)" : ")");
    } else {
        mstring_append_fmt(vars,
            "vec2 gbCoord%d = pT%d.xy / %spT%d.w%s;\n",
            source, source, ps->opts.vulkan ? "max(" : "(", source,
            ps->opts.vulkan ? ", 1e-15)" : ")");
    }
    mstring_append_fmt(vars,
        "vec2 gbSize%d = vec2(textureSize(texSamp%d, 0));\n"
        "vec2 gbPos%d = gbCoord%d * gbSize%d - 0.5;\n"
        "vec2 gbFrac%d = fract(gbPos%d);\n"
        "vec2 gbQuad%d = (floor(gbPos%d) + 1.0) / gbSize%d;\n",
        source, source, source, source, source, source, source,
        source, source, source);
    if (signs & 64) {
        mstring_append_fmt(vars,
            "bool gbLinear%d = textureQueryLod(texSamp%d, gbCoord%d).y %s 0.0;\n",
            source, source, source, signs & 16 ? ">" : "<=");
    }
    for (int axis = 0; axis < 2; axis++) {
        if (!(signs & (axis == 0 ? 5 : 10))) {
            continue;
        }
        mstring_append_fmt(vars,
            "vec4 gbTaps%d_%d = textureGather(texSamp%d, gbQuad%d, %d);\n",
            source, axis, source, source, axis == 0 ? 2 : 1);
        mstring_append_fmt(vars,
            "gbTaps%d_%d = vec4(sign3(gbTaps%d_%d.x), sign3(gbTaps%d_%d.y), "
            "sign3(gbTaps%d_%d.z), sign3(gbTaps%d_%d.w));\n",
            source, axis, source, axis, source, axis, source, axis, source, axis);
        /* Gather order: lower-left, lower-right, upper-right, upper-left. */
        g_autofree gchar *destination = signs & 64 ?
            g_strdup_printf("float gbFiltered%d_%d", source, axis) :
            g_strdup_printf("signedGB%d.%c", source, "xy"[axis]);
        mstring_append_fmt(vars,
            "%s = mix(mix(gbTaps%d_%d.w, gbTaps%d_%d.z, gbFrac%d.x), "
            "mix(gbTaps%d_%d.x, gbTaps%d_%d.y, gbFrac%d.x), gbFrac%d.y);\n",
            destination,
            source, axis, source, axis, source,
            source, axis, source, axis, source, source);
        if (signs & 64) {
            mstring_append_fmt(vars,
                "signedGB%d.%c = gbLinear%d ? gbFiltered%d_%d : signedGB%d.%c;\n",
                source, "xy"[axis], source, source, axis, source, "xy"[axis]);
        }
    }
}

static void psh_append_signed_bump(const struct PixelShader *ps, MString *vars,
                                   int stage, const char *target)
{
    int source = ps->input_tex[stage];
    unsigned signs = ps->state->g8b8_signed[source];
    for (int axis = 0; axis < 2; axis++) {
        if (signs & (1u << axis)) {
            mstring_append_fmt(vars, "%s%d.%c = signedGB%d.%c;\n",
                               target, stage, "xy"[axis], source, "xy"[axis]);
        }
    }
}

enum PshCommonHelper {
    PSH_SIGN1, PSH_SIGN2, PSH_SIGN3, PSH_CUBE_TO_2D, PSH_2D_TO_CUBE,
};

static void psh_append_common_helper(MString *preflight,
                                      enum PshCommonHelper helper,
                                      unsigned *emitted)
{
    static const char *const functions[] = {
        "float sign1(float x) {\n"
        "    x *= 255.0;\n"
        "    return (x-128.0)/127.0;\n"
        "}\n",
        "float sign2(float x) {\n"
        "    x *= 255.0;\n"
        "    if (x >= 128.0) return (x-255.5)/127.5;\n"
        "               else return (x+0.5)/127.5;\n"
        "}\n",
        "float sign3(float x) {\n"
        "    x *= 255.0;\n"
        "    if (x >= 128.0) return (x-256.0)/127.0;\n"
        "               else return (x)/127.0;\n"
        "}\n",
        "vec2 remapCubeTo2D(vec3 texCoord) {\n"
        "    vec2 uv;\n"
        "    vec3 absTexCoord = abs(texCoord);\n"
        "    if (absTexCoord.x > absTexCoord.y && absTexCoord.x > absTexCoord.z) {\n"
        "        if (texCoord.x > 0.0) {\n"
        "            // +X: Right\n"
        "            uv = vec2(-texCoord.z, texCoord.y);\n"
        "        } else {\n"
        "            // -X: Left\n"
        "            uv = vec2(texCoord.z, texCoord.y);\n"
        "        }\n"
        "        uv /= absTexCoord.x;\n"
        "    }\n"
        "    else if (absTexCoord.y > absTexCoord.x && absTexCoord.y > absTexCoord.z) {\n"
        "        if (texCoord.y > 0.0) {\n"
        "            // +Y: Top\n"
        "            uv = vec2(texCoord.x, -texCoord.z);\n"
        "        } else {\n"
        "            // -Y: Bottom\n"
        "            uv = vec2(texCoord.x, texCoord.z);\n"
        "        }\n"
        "        uv /= absTexCoord.y;\n"
        "    }\n"
        "    else {\n"
        "        if (texCoord.z > 0.0) {\n"
        "            // +Z: Front\n"
        "            uv = vec2(texCoord.x, texCoord.y);\n"
        "        } else {\n"
        "            // -Z: Back\n"
        "            uv = vec2(-texCoord.x, texCoord.y);\n"
        "        }\n"
        "        uv /= absTexCoord.z;\n"
        "    }\n"
        "    return uv;\n"
        "}\n",
        "vec3 remap2DToCube(vec3 texCoord2DProjective) {\n"
        "    vec2 st = (texCoord2DProjective.xy / texCoord2DProjective.z);"
        "    return normalize(vec3(1.0, st.y, -st.x));"
        "}\n"
    };
    assert((unsigned)helper < ARRAY_SIZE(functions));
    /* Low eight bits track dot mappings; common dependencies follow them. */
    unsigned bit = 1u << (8 + helper);
    if (!(*emitted & bit)) {
        mstring_append(preflight, functions[helper]);
        *emitted |= bit;
    }
}

/* Definitions are shared by every stage that actually references a mapping. */
static void psh_append_dotmap(MString *preflight, unsigned mapping,
                              unsigned *emitted)
{
    static const char *const functions[] = {
        "vec3 dotmap_zero_to_one(vec4 col) {\n"
        "    return col.rgb;\n"
        "}\n",
        "vec3 dotmap_minus1_to_1_d3d(vec4 col) {\n"
        "    return vec3(sign1(col.r),sign1(col.g),sign1(col.b));\n"
        "}\n",
        "vec3 dotmap_minus1_to_1_gl(vec4 col) {\n"
        "    return vec3(sign2(col.r),sign2(col.g),sign2(col.b));\n"
        "}\n",
        "vec3 dotmap_minus1_to_1(vec4 col) {\n"
        "    return vec3(sign3(col.r),sign3(col.g),sign3(col.b));\n"
        "}\n",
        "vec3 dotmap_hilo_1(vec4 col) {\n"
        "    uint hi_i = uint(col.a * float(0xff)) << 8\n"
        "              | uint(col.r * float(0xff));\n"
        "    uint lo_i = uint(col.g * float(0xff)) << 8\n"
        "              | uint(col.b * float(0xff));\n"
        "    float hi_f = float(hi_i) / float(0xffff);\n"
        "    float lo_f = float(lo_i) / float(0xffff);\n"
        "    return vec3(hi_f, lo_f, 1.0);\n"
        "}\n",
        "vec3 dotmap_hilo_hemisphere_d3d(vec4 col) {\n"
        "    return col.rgb;\n" // FIXME
        "}\n",
        "vec3 dotmap_hilo_hemisphere_gl(vec4 col) {\n"
        "    return col.rgb;\n" // FIXME
        "}\n",
        "vec3 dotmap_hilo_hemisphere(vec4 col) {\n"
        "    return col.rgb;\n" // FIXME
        "}\n"
    };
    assert(mapping < ARRAY_SIZE(functions));
    if (!(*emitted & (1u << mapping))) {
        if (mapping >= 1 && mapping <= 3) {
            psh_append_common_helper(preflight, PSH_SIGN1 + mapping - 1, emitted);
        }
        mstring_append(preflight, functions[mapping]);
        *emitted |= 1u << mapping;
    }
}

#include "hw/xbox/nv2a/pgraph/glsl/psh-ready.inc"

/* textureSize(texSampN, level) as the size the renderer gives in
 * sm3TexSize[N], halved a level */
static MString *psh_sm3_texture_sizes(MString *code)
{
    static const char call[] = "textureSize(texSamp";
    const char *src = mstring_get_str(code), *at;
    MString *out = mstring_new();

    while ((at = strstr(src, call))) {
        const char *arg = at + sizeof(call) - 1, *end;
        int stage = *arg - '0', depth = 1;

        if (stage < 0 || stage > 3 || arg[1] != ',') {
            break;
        }
        for (end = arg + 2; *end && depth; end++) {
            depth += *end == '(';
            depth -= *end == ')';
        }
        if (depth) {
            break;
        }
        const char *level = arg + 2;
        int len = (int)(end - 1 - level);

        while (len && *level == ' ') {
            level++;
            len--;
        }
        while (len && level[len - 1] == ' ') {
            len--;
        }
        mstring_append_fmt(out, "%.*s", (int)(at - src), src);
        if (len == 1 && *level == '0') {
            mstring_append_fmt(out, "sm3TexSize[%d].xy", stage);
        } else {
            mstring_append_fmt(out,
                               "(sm3TexSize[%d].xy * exp2(-float(%.*s)))",
                               stage, len, level);
        }
        src = end;
    }
    mstring_append(out, src);
    mstring_unref(code);
    return out;
}

/* What the framebuffer gets of the result: see DEPTH_FORMAT_OUTPUT */
static void psh_append_output(struct PixelShader *ps)
{
    unsigned flags = ps->ready ? 0 : ps->state->depth_format;

    if (flags & DEPTH_FORMAT_YCC) {
        /* the video overlay's, whose bytes are Y from 16 and Cb and Cr
         * about 128; Y is in red, Cb in green and Cr in blue */
        mstring_append(ps->code,
            "vec3 ycc = fragColor.rgb - vec3(16.0, 128.0, 128.0) / 255.0;\n"
            "fragColor.rgb = clamp(vec3("
            "ycc.x * 1.1640625 + ycc.z * 1.59765625, "
            "ycc.x * 1.1640625 - ycc.y * 0.390625 - ycc.z * 0.8125, "
            "ycc.x * 1.1640625 + ycc.y * 2.015625), 0.0, 1.0);\n");
    }
    if (flags & DEPTH_FORMAT_SIGNED) {
        mstring_append(ps->code,
            "vec4 signedByte = floor(clamp(fragColor, 0.0, 1.0) * 255.0 + 0.5);\n");
        /* with shader model 3 the device tests the alpha after this */
        mstring_append(ps->code,
            flags & DEPTH_FORMAT_POSITIVE ?
                "signedByte *= vec4(1.0) - step(vec4(128.0), signedByte);\n" :
                "signedByte = (vec4(256.0) - signedByte) * "
                "step(vec4(128.0), signedByte);\n");
        mstring_append(ps->code, ps->sm3 && ps->state->alpha_test ?
            "fragColor.rgb = signedByte.rgb / 255.0;\n" :
            "fragColor = signedByte / 255.0;\n");
    }
}

static bool psh_depth_behind(const struct PixelShader *ps)
{
    return !ps->ready && !ps->sm3 && pgraph_psh_depth_behind(ps->state);
}

static MString* psh_convert(struct PixelShader *ps)
{
    MString *preflight = mstring_new();
    mstring_append_fmt(preflight, "#version %d\n\n",
                       ps->opts.vulkan ? 450 : (ps->opts.locations ? 410 : 400));
    if (psh_depth_behind(ps)) {
        mstring_append(preflight, ps->opts.vulkan ?
            "layout(depth_greater) out float gl_FragDepth;\n" :
            "#extension GL_ARB_conservative_depth : enable\n"
            "#ifdef GL_ARB_conservative_depth\n"
            "layout(depth_greater) out float gl_FragDepth;\n"
            "#endif\n");
    }
    /* Separable programs match stages by location: by name, an input the
     * vertex stage never writes lets the driver pack the rest differently
     * on each side (seen on AMD Windows GL). */
    if (ps->sm3) {
        pgraph_glsl_get_vtx_header_sm3(preflight,
                                       ps->opts.vulkan || ps->opts.locations,
                                       ps->state->smooth_shading, true, false,
                                       false);
    } else {
        pgraph_glsl_get_vtx_header(preflight, ps->opts.vulkan || ps->opts.locations,
                                 ps->state->smooth_shading, true, false, false);
    }

    if (ps->opts.vulkan) {
        mstring_append_fmt(
            preflight,
            "layout(location = 0) out vec4 fragColor;\n"
            "layout(binding = %d, std140) uniform PshUniforms {\n",
            ps->opts.ubo_binding);
    } else {
        mstring_append_fmt(preflight,
                           "layout(location = 0) out vec4 fragColor;\n");
    }

    const char *u = ps->opts.vulkan ? "" : "uniform ";
    for (int i = 0; i < ARRAY_SIZE(PshUniformInfo); i++) {
        const UniformInfo *info = &PshUniformInfo[i];
        const char *type_str = uniform_element_type_to_str[info->type];
        if (info->count == 1) {
            mstring_append_fmt(preflight, "%s%s %s;\n", u, type_str,
                               info->name);
        } else {
            mstring_append_fmt(preflight, "%s%s %s[%zd];\n", u, type_str,
                               info->name, info->count);
        }
    }

    for (int i = 0; i < 9; i++) {
        for (int j = 0; j < 2; j++) {
            mstring_append_fmt(preflight, "#define c%d_%d consts[%d]\n", j, i, i*2+j);
        }
    }

    if (ps->opts.vulkan) {
        if (ps->ready_vk2d) mstring_append(preflight, "uvec4 fsControl[2];\n");
        /* shader model 3 cannot ask a texture its size: the renderer says */
        if (ps->sm3) mstring_append(preflight, "vec4 sm3TexSize[4];\n");
        mstring_append(preflight, "};\n");
    }

    if (ps->ready) mstring_append(preflight, "uniform uvec4 fsControl[2];\n");
    if (psh_preserve_helpers(ps)) mstring_append(preflight, "bool fsKill;\n");

    const char *dotmap_funcs[] = {
        "dotmap_zero_to_one",
        "dotmap_minus1_to_1_d3d",
        "dotmap_minus1_to_1_gl",
        "dotmap_minus1_to_1",
        "dotmap_hilo_1",
        "dotmap_hilo_hemisphere_d3d",
        "dotmap_hilo_hemisphere_gl",
        "dotmap_hilo_hemisphere",
    };

    mstring_append(preflight,



        // Kahan's algorithm for computing determinant using FMA for higher
        // precision. See e.g.:
        // Muller et al, "Handbook of Floating-Point Arithmetic", 2nd ed.
        // or
        // Claude-Pierre Jeannerod, Nicolas Louvet, and Jean-Michel Muller,
        // Further analysis of Kahan's algorithm for the accurate
        // computation of 2x2 determinants,
        // Mathematics of Computation 82(284), October 2013.
        "float kahan_det(vec2 a, vec2 b) {\n"
        "    precise float cd = a.y*b.x;\n"
        "    precise float err = fma(-a.y, b.x, cd);\n"
        "    precise float res = fma(a.x, b.y, -cd) + err;\n"
        "    return res;\n"
        "}\n"
        "float area(vec2 a, vec2 b, vec2 c) {\n"
        "    return kahan_det(b - a, c - a);\n"
        "}\n"
        "\n");

    MString *clip = mstring_new();
    if (ps->ready) {
        psh_ready_window_clip(clip);
    } else {
    mstring_append_fmt(clip, "/*  Window-clip (%slusive) */\n",
                       ps->state->window_clip_exclusive ? "Exc" : "Inc");
    if (!ps->state->window_clip_exclusive) {
        mstring_append(clip, "bool clipContained = false;\n");
    }
    mstring_append(clip, "vec2 coord = gl_FragCoord.xy - 0.5;\n"
                         "for (int i = 0; i < 8; i++) {\n"
                         "  bool outside = any(bvec4(\n"
                         "      lessThan(coord, vec2(clipRegion[i].xy)),\n"
                         "      greaterThanEqual(coord, vec2(clipRegion[i].zw))));\n"
                         "  if (!outside) {\n");
    if (ps->state->window_clip_exclusive) {
        mstring_append(clip, psh_preserve_helpers(ps) ? "    fsKill=true;\n" : "    discard;\n");
    } else {
        mstring_append(clip, "    clipContained = true;\n"
                             "    break;\n");
    }
    mstring_append(clip, "  }\n"
                         "}\n");
    if (!ps->state->window_clip_exclusive) {
        mstring_append(clip, psh_preserve_helpers(ps) ?
            "if (!clipContained) {\n  fsKill=true;\n}\n" :
            "if (!clipContained) {\n  discard;\n}\n");
    }

    }

    /* Barycentric depth: the perspective mode divides the weights by w
     * (perspective-correct) and interpolates w instead of z. */
    mstring_append(
        clip,
        "vec2 unscaled_xy = gl_FragCoord.xy / surfaceScale;\n");
    bool ui_clamp = !ps->sm3 && (ps->ready || (ps->state->depth_format & DEPTH_FORMAT_UI_CLAMP));
    if (ui_clamp) {
        /* A right-triangle half of an axis-aligned rectangle has its full
         * sampling bounds prepared once by the existing geometry stage.
         * Its negative-zero slope marker selects constant finite depth and
         * reuses the otherwise unneeded plane positions for UV bounds. */
        mstring_append(clip, ps->ready ?
            "bool uiRect=((fsControl[0].x>>8u)&7u)!=0u && floatBitsToUint(triMZ)==0x80000000u;\n" :
            "bool uiRect = floatBitsToUint(triMZ) == 0x80000000u;\n");
        mstring_append(clip,
            "precise float uiBc1=0.0,uiBc2=0.0;\n"
            "if(!uiRect){\n"
        );
    }
    mstring_append(clip,
        "precise float bc0 = area(unscaled_xy, vtxPos1.xy, vtxPos2.xy);\n"
        "precise float bc1 = area(unscaled_xy, vtxPos2.xy, vtxPos0.xy);\n"
        "precise float bc2 = area(unscaled_xy, vtxPos0.xy, vtxPos1.xy);\n"
        // Keep ordinary coordinates on the original arithmetic path. Retry
        // overflowing determinants in a common power-of-two coordinate frame;
        // the scale cancels when normalizing the barycentric weights.
        "precise float bc_probe = bc0 + bc1 + bc2;\n"
        "if (isnan(bc_probe) || isinf(bc_probe)) {\n"
        "  float pos_max = max(max(abs(vtxPos0.x), abs(vtxPos0.y)),\n"
        "                      max(abs(vtxPos1.x), abs(vtxPos1.y)));\n"
        "  pos_max = max(pos_max, max(abs(vtxPos2.x), abs(vtxPos2.y)));\n"
        "  pos_max = max(pos_max, max(abs(unscaled_xy.x), abs(unscaled_xy.y)));\n"
        "  if (pos_max > 0.0 && !isinf(pos_max) && !isnan(pos_max)) {\n"
        // For finite positive float32, frexp's exponent is raw_exp - 126.
        // Build 2^min(60 - exponent, 0) directly (313 = 127 + 126 + 60).
        // This also stays within the built-in SPIR-V compiler's vocabulary.
        "    uint pos_exp = floatBitsToUint(pos_max) >> 23;\n"
        "    float pos_scale = uintBitsToFloat(min(127u, 313u - pos_exp) << 23);\n"
        "    precise vec2 sample_xy = unscaled_xy * pos_scale;\n"
        "    precise vec2 pos0_xy = vtxPos0.xy * pos_scale;\n"
        "    precise vec2 pos1_xy = vtxPos1.xy * pos_scale;\n"
        "    precise vec2 pos2_xy = vtxPos2.xy * pos_scale;\n"
        "    bc0 = area(sample_xy, pos1_xy, pos2_xy);\n"
        "    bc1 = area(sample_xy, pos2_xy, pos0_xy);\n"
        "    bc2 = area(sample_xy, pos0_xy, pos1_xy);\n"
        "  }\n"
        "}\n");
    if (ps->ready || ps->state->z_perspective) {
        if (ps->ready) mstring_append(clip,"if((fsControl[0].x&8u)!=0u){\n");
        mstring_append(clip, "bc0 /= vtxPos0.w;\n"
                             "bc1 /= vtxPos1.w;\n"
                             "bc2 /= vtxPos2.w;\n");
        if (ps->ready) mstring_append(clip,"}\n");
    }
    mstring_append(
        clip,
        "float inv_bcsum = 1.0 / (bc0 + bc1 + bc2);\n"
        // Denominator can be zero in case the rasterized primitive is a
        // point or a degenerate line or triangle.
        "if (isinf(inv_bcsum)) {\n"
        "  inv_bcsum = 0.0;\n"
        "}\n"
        "bc1 *= inv_bcsum;\n"
        "bc2 *= inv_bcsum;\n");
    if (ui_clamp) {
        mstring_append(clip,
            "uiBc1=bc1;uiBc2=bc2;}\n"
            "precise float bc1=uiBc1,bc2=uiBc2;\n");
    }

    if (ps->ready) {
        psh_ready_depth_value(clip);
    } else if (ps->state->z_perspective) {
        mstring_append(
            clip,
            "precise float zvalue = vtxPos0.w + (bc1*(vtxPos1.w - vtxPos0.w) + bc2*(vtxPos2.w - vtxPos0.w));\n"
            // If GPU clipping is inaccurate, the point gl_FragCoord.xy might
            // be above the horizon of the plane of a rasterized triangle
            // making the interpolated w-coordinate above zero or negative. We
            // should prevent such wrapping through infinity by clamping to
            // infinity.
            "if (zvalue > 0.0) {\n"
            "  float zslopeofs = depthFactor*triMZ*zvalue*zvalue;\n"
            "  zvalue += depthOffset;\n"
            "  zvalue += zslopeofs;\n"
            "} else {\n"
            "  zvalue = uintBitsToFloat(0x7F7FFFFFu);\n"
            "}\n"
            "if (isnan(zvalue)) {\n"
            "  zvalue = uintBitsToFloat(0x7F7FFFFFu);\n"
            "}\n");
    } else {
        mstring_append(
            clip,
            "precise float zvalue = vtxPos0.z + (bc1*(vtxPos1.z - vtxPos0.z) + bc2*(vtxPos2.z - vtxPos0.z));\n"
            "zvalue += depthOffset;\n"
            "zvalue += depthFactor*triMZ;\n");
    }

    /* Depth clipping. A DOT_ZW stage replaces the depth later (NV_texture_shader
     * 3.8.13.1.21: the range test applies to the replaced value), so the test
     * is emitted after that stage instead. */
    bool depth_replace = false;
    for (int i = 2; i < 4; i++) {
        depth_replace |= ps->tex_modes[i] == PS_TEXTUREMODES_DOT_ZW;
    }
    if (!depth_replace) {
        psh_append_depth_range_test(ps, clip);
    }

    MString *vars = mstring_new();
    bool convolution_tables = false;
    unsigned helpers_emitted = 0;
    mstring_append(vars, "vec4 pD0 = vtxD0;\n");
    mstring_append(vars, "vec4 pD1 = vtxD1;\n");
    mstring_append(vars, "vec4 pB0 = vtxB0;\n");
    mstring_append(vars, "vec4 pB1 = vtxB1;\n");
    mstring_append(vars, "vec4 pFog = vec4(fogColor.rgb, clamp(vtxFog, 0.0, 1.0));\n");
    mstring_append(vars, "vec4 pT0 = vtxT0;\n");
    mstring_append(vars, "vec4 pT1 = vtxT1;\n");
    mstring_append(vars, "vec4 pT2 = vtxT2;\n");
    if (ps->ready) {
        mstring_append(vars,"vec4 pT3=(fsControl[0].x&16u)!=0u?vec4(gl_PointCoord,1.0,1.0):vtxT3;\n");
    } else if (ps->state->point_sprite && ps->sm3) {
        /* a point there is a quad whose corners the vertex stage gives */
        mstring_append(vars, "vec4 pT3 = vec4(vtxT3.xy, 1.0, 1.0);\n");
    } else if (ps->state->point_sprite) {
        assert(!ps->state->rect_tex[3]);
        mstring_append(vars, "vec4 pT3 = vec4(gl_PointCoord, 1.0, 1.0);\n");
    } else {
        mstring_append(vars, "vec4 pT3 = vtxT3;\n");
    }
    if (ps->ready) {
        for (unsigned stage=0;stage<4;stage++)
            mstring_append_fmt(vars,
                "if(uiRect&&((fsControl[0].x>>8u)&7u)==%uu)pT%u.xy=clamp(pT%u.xy,vtxPos1.xy,vtxPos2.xy);\n",
                stage+1,stage,stage);
    } else if (ui_clamp) {
        unsigned stage = pgraph_glsl_ui_clamp_stage(ps->state) - 1;
        mstring_append_fmt(vars,
            "if(uiRect) pT%u.xy=clamp(pT%u.xy,vtxPos1.xy,vtxPos2.xy);\n",
            stage, stage);
    }
    mstring_append(vars, "\n");
    /* With two-sided lighting the rasterizer picks the front or back
     * colour set by triangle facing; with it off, front colours serve
     * both faces. */
    mstring_append(vars,
        "bool useBack = twoSideSel != 0u && !gl_FrontFacing;\n");
    mstring_append(vars, "vec4 v0 = useBack ? pB0 : pD0;\n");
    mstring_append(vars, "vec4 v1 = useBack ? pB1 : pD1;\n");
    mstring_append(vars, "vec4 ab;\n");
    mstring_append(vars, "vec4 cd;\n");
    mstring_append(vars, "vec4 mux_sum;\n");

    ps->code = mstring_new();

    bool color_key_comparator_defined = false;

    if (ps->ready_vk2d) {
        psh_ready_vk2d_textures(ps,preflight,vars);
    } else if (ps->ready) {
        psh_ready_textures(ps,preflight,vars);
    } else for (int i = 0; i < 4; i++) {

        const char *sampler_type = get_sampler_type(ps, ps->tex_modes[i], i);

        const char *tex_remap = ps->state->rect_tex[i] ? psh_norm_names[i] : "";

        assert(ps->dot_map[i] < 8);
        const char *dotmap_func = dotmap_funcs[ps->dot_map[i]];
        /* 4 (dotmap_hilo_1) is fully implemented; only the three
         * hemisphere variants are stubs returning col.rgb. Warning from 4
         * flagged a working path as missing. */
        if (ps->dot_map[i] > 4) {
            NV2A_UNIMPLEMENTED("Dot Mapping mode %s", dotmap_func);
        }

        switch (ps->tex_modes[i]) {
        case PS_TEXTUREMODES_NONE:
            mstring_append_fmt(vars, "vec4 t%d = vec4(0.0, 0.0, 0.0, 1.0); /* PS_TEXTUREMODES_NONE */\n",
                               i);
            break;
        case PS_TEXTUREMODES_PROJECT2D: {
            if (ps->state->shadow_map[i]) {
                psh_append_shadowmap(ps, i, false, vars);
            } else {
                apply_border_adjustment(ps, vars, i, "pT%d");
                if (((ps->state->conv_tex[i] == CONVOLUTION_FILTER_GAUSSIAN) ||
                     (ps->state->conv_tex[i] == CONVOLUTION_FILTER_QUINCUNX))) {
                    if (!convolution_tables) {
                        psh_append_convolution_tables(preflight);
                        convolution_tables = true;
                    }
                    apply_convolution_filter(ps, vars, i);
                } else {
                    if (ps->state->dim_tex[i] == 2) {
                        if (ps->state->tex_cubemap[i]) {
                            psh_append_common_helper(preflight, PSH_2D_TO_CUBE, &helpers_emitted);
                            mstring_append_fmt(
                                vars,
                                "vec4 t%d = texture(texSamp%d, remap2DToCube(%s(pT%d.xyw)));\n",
                                i, i, tex_remap, i);
                        } else {
                            /* The projective divide saturates for q <= 0
                             * on hardware — no finite mirror image, no
                             * null sample. The saturated coordinates then
                             * resolve through the sampler's address mode:
                             * border yields the (transparent) border (CT
                             * headlight/shadow pools), repeat folds the
                             * pattern (VC3 fog sheet), clamp yields the
                             * edge (VC3 decor lightmaps). Clamping the
                             * divisor to a positive minimum reproduces
                             * exactly that. */
                            mstring_append_fmt(
                                vars,
                                "vec3 tp%d = %s(pT%d.xyw);\n"
                                "vec4 t%d = texture(texSamp%d,"
                                " tp%d.xy / max(tp%d.z, 1e-15));\n",
                                i, tex_remap, i, i, i, i, i);
                        }
                    } else if (ps->state->dim_tex[i] == 3) {
                        mstring_append_fmt(vars, "vec4 t%d = textureProj(texSamp%d, vec4(pT%d.xy, 0.0, pT%d.w));\n",
                                           i, i, i, i);
                    } else {
                        fprintf(stderr, "Unhandled texture dimensions in PROJECT2D: stage=%d dim_tex=%d cubemap=%d rect=%d\n",
                                i, ps->state->dim_tex[i], ps->state->tex_cubemap[i], ps->state->rect_tex[i]);
                        assert(!"Unhandled texture dimensions");
                    }
                }
            }
            break;
        }
        case PS_TEXTUREMODES_PROJECT3D:
            if (ps->state->shadow_map[i]) {
                psh_append_shadowmap(ps, i, true, vars);
            } else {
                apply_border_adjustment(ps, vars, i, "pT%d");
                mstring_append_fmt(vars, "vec4 t%d = textureProj(texSamp%d, %s(pT%d.xyzw));\n",
                                   i, i, tex_remap, i);
            }
            break;
        case PS_TEXTUREMODES_CUBEMAP:
            if (!ps->state->tex_cubemap[i]) {
                psh_append_common_helper(preflight, PSH_CUBE_TO_2D, &helpers_emitted);
                mstring_append_fmt(vars,
                    "pT%d.xy = remapCubeTo2D(pT%d.xyz);\n",
                    i, i);
            }
            mstring_append_fmt(vars,
                "vec4 t%d = texture(texSamp%d, pT%d.xy%s);\n",
                i, i, i, ps->state->tex_cubemap[i] ? "z" : "");
            break;
        case PS_TEXTUREMODES_PASSTHRU:
            assert(!ps->state->border_adjust[i] && "Unexpected border texture on passthru");
            mstring_append_fmt(vars, "vec4 t%d = pT%d;\n", i, i);
            break;
        case PS_TEXTUREMODES_CLIPPLANE: {
            int j;
            mstring_append_fmt(vars, "vec4 t%d = vec4(0.0); /* PS_TEXTUREMODES_CLIPPLANE */\n",
                               i);
            for (j = 0; j < 4; j++) {
                mstring_append_fmt(vars, "  if(pT%d.%c %s 0.0) { %s };\n",
                                   i, "xyzw"[j],
                                   ps->state->compare_mode[i][j] ? ">=" : "<",
                                   psh_kill_statement(ps));
            }
            break;
        }
        case PS_TEXTUREMODES_BUMPENVMAP:
            assert(i >= 1);
            psh_append_common_helper(preflight, PSH_SIGN3, &helpers_emitted);

            mstring_append_fmt(vars, "vec2 dsdt%d = vec2(sign3(t%d.b), sign3(t%d.g));\n",
                               i, ps->input_tex[i], ps->input_tex[i]);

            psh_append_signed_bump(ps, vars, i, "dsdt");
            mstring_append_fmt(vars, "dsdt%d = bumpMat[%d] * dsdt%d;\n", i, i, i);

            if (ps->state->dim_tex[i] == 2) {
                mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, %s(pT%d.xy + dsdt%d));\n",
                    i, i, tex_remap, i, i);
            } else if (ps->state->dim_tex[i] == 3) {
                // FIXME: Does hardware pass through the r/z coordinate or is it 0?
                mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, vec3(pT%d.xy + dsdt%d, pT%d.z));\n",
                    i, i, i, i, i);
            } else {
                fprintf(stderr,"Unhandled texture dimensions in BUMPENVMAP: stage=%d dim_tex=%d\n",
                        i, ps->state->dim_tex[i]);
                assert(!"Unhandled texture dimensions");
            }
            break;
        case PS_TEXTUREMODES_BUMPENVMAP_LUM:
            assert(i >= 1);
            psh_append_common_helper(preflight, PSH_SIGN3, &helpers_emitted);

            mstring_append_fmt(vars, "vec3 dsdtl%d = vec3(sign3(t%d.b), sign3(t%d.g), t%d.r);\n",
                               i, ps->input_tex[i], ps->input_tex[i], ps->input_tex[i]);

            psh_append_signed_bump(ps, vars, i, "dsdtl");
            mstring_append_fmt(vars, "dsdtl%d.st = bumpMat[%d] * dsdtl%d.st;\n",
                               i, i, i);

            if (ps->state->dim_tex[i] == 2) {
                mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, %s(pT%d.xy + dsdtl%d.st));\n",
                    i, i, tex_remap, i, i);
            } else if (ps->state->dim_tex[i] == 3) {
                // FIXME: Does hardware pass through the r/z coordinate or is it 0?
                mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, vec3(pT%d.xy + dsdtl%d.st, pT%d.z));\n",
                    i, i, i, i, i);
            } else {
                fprintf(stderr, "Unhandled texture dimensions in BUMPENVMAP_LUM: stage=%d dim_tex=%d\n",
                        i, ps->state->dim_tex[i]);
                assert(!"Unhandled texture dimensions");
            }

            mstring_append_fmt(vars, "t%d = t%d * (bumpScale[%d] * dsdtl%d.p + bumpOffset[%d]);\n",
                i, i, i, i, i);
            break;
        case PS_TEXTUREMODES_BRDF:
            assert(i >= 2);
            mstring_append_fmt(vars, "vec4 t%d = vec4(0.0); /* PS_TEXTUREMODES_BRDF */\n",
                               i);
            NV2A_UNIMPLEMENTED("PS_TEXTUREMODES_BRDF");
            break;
        case PS_TEXTUREMODES_DOT_ST:
            assert(i >= 2);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOT_ST */\n");
            mstring_append_fmt(vars,
               "float dot%d = dot(pT%d.xyz, %s(t%d));\n"
               "vec2 dotST%d = vec2(dot%d, dot%d);\n",
                i, i, dotmap_func, ps->input_tex[i], i, i-1, i);

            apply_border_adjustment(ps, vars, i, "dotST%d");
            mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, %s(dotST%d));\n",
                i, i, tex_remap, i);
            break;
        case PS_TEXTUREMODES_DOT_ZW:
            assert(i >= 2);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOT_ZW */\n");
            mstring_append_fmt(vars, "float dot%d = dot(pT%d.xyz, %s(t%d));\n",
                i, i, dotmap_func, ps->input_tex[i]);
            /* Depth replace (NV_texture_shader 3.8.13.1.21): the window-space
             * depth becomes dotP / dotC, previous-stage dot product over this
             * one; polygon offset is lost; a zero divisor lands beyond the far
             * plane. Units are the rasterizer's window z (see zvalue). */
            mstring_append_fmt(vars,
                "zvalue = (dot%d != 0.0) ? dot%d / dot%d"
                " : uintBitsToFloat(0x7F7FFFFFu);\n",
                i, i - 1, i);
            psh_append_depth_range_test(ps, vars);
            mstring_append_fmt(vars, "vec4 t%d = vec4(0.0);\n", i);
            break;
        case PS_TEXTUREMODES_DOT_RFLCT_DIFF:
            assert(i == 2);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOT_RFLCT_DIFF */\n");
            mstring_append_fmt(vars, "float dot%d = dot(pT%d.xyz, %s(t%d));\n",
                i, i, dotmap_func, ps->input_tex[i]);
            assert(ps->dot_map[i+1] < 8);
            psh_append_dotmap(preflight, ps->dot_map[i+1], &helpers_emitted);
            mstring_append_fmt(vars, "float dot%d_n = dot(pT%d.xyz, %s(t%d));\n",
                i, i+1, dotmap_funcs[ps->dot_map[i+1]], ps->input_tex[i+1]);
            mstring_append_fmt(vars, "vec3 n_%d = vec3(dot%d, dot%d, dot%d_n);\n",
                i, i-1, i, i);
            apply_border_adjustment(ps, vars, i, "n_%d");
            if (!ps->state->tex_cubemap[i]) {
                psh_append_common_helper(preflight, PSH_CUBE_TO_2D, &helpers_emitted);
                mstring_append_fmt(vars,
                    "n_%d.xy = remapCubeTo2D(n_%d);\n", i, i);
            }
            mstring_append_fmt(vars,
                "vec4 t%d = texture(texSamp%d, n_%d%s);\n",
                i, i, i, ps->state->tex_cubemap[i] ? "" : ".xy");
            break;
        case PS_TEXTUREMODES_DOT_RFLCT_SPEC:
            assert(i == 3);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOT_RFLCT_SPEC */\n");
            mstring_append_fmt(vars, "float dot%d = dot(pT%d.xyz, %s(t%d));\n",
                i, i, dotmap_func, ps->input_tex[i]);
            mstring_append_fmt(vars, "vec3 n_%d = vec3(dot%d, dot%d, dot%d);\n",
                i, i-2, i-1, i);
            mstring_append_fmt(vars, "vec3 e_%d = vec3(pT%d.w, pT%d.w, pT%d.w);\n",
                i, i-2, i-1, i);
            mstring_append_fmt(vars, "vec3 rv_%d = 2*n_%d*dot(n_%d,e_%d)/dot(n_%d,n_%d) - e_%d;\n",
                i, i, i, i, i, i, i);
            apply_border_adjustment(ps, vars, i, "rv_%d");
            if (!ps->state->tex_cubemap[i]) {
                psh_append_common_helper(preflight, PSH_CUBE_TO_2D, &helpers_emitted);
                mstring_append_fmt(vars,
                    "rv_%d.xy = remapCubeTo2D(rv_%d);\n", i, i);
            }
            mstring_append_fmt(vars,
                "vec4 t%d = texture(texSamp%d, rv_%d%s);\n",
                i, i, i, ps->state->tex_cubemap[i] ? "" : ".xy");
            break;
        case PS_TEXTUREMODES_DOT_STR_3D:
            assert(i == 3);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOT_STR_3D */\n");
            mstring_append_fmt(vars,
               "float dot%d = dot(pT%d.xyz, %s(t%d));\n"
               "vec3 dotSTR%d = vec3(dot%d, dot%d, dot%d);\n",
                i, i, dotmap_func, ps->input_tex[i],
                i, i-2, i-1, i);

            apply_border_adjustment(ps, vars, i, "dotSTR%d");
            mstring_append_fmt(vars,
                "vec4 t%d = texture(texSamp%d, %s(dotSTR%d%s));\n",
                i, i, tex_remap, i, ps->state->dim_tex[i] == 2 ? ".xy" : "");
            break;
        case PS_TEXTUREMODES_DOT_STR_CUBE:
            assert(i == 3);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOT_STR_CUBE */\n");
            mstring_append_fmt(vars, "float dot%d = dot(pT%d.xyz, %s(t%d));\n",
                i, i, dotmap_func, ps->input_tex[i]);
            mstring_append_fmt(vars, "vec3 dotSTR%dCube = vec3(dot%d, dot%d, dot%d);\n",
                               i, i-2, i-1, i);
            apply_border_adjustment(ps, vars, i, "dotSTR%dCube");
            if (!ps->state->tex_cubemap[i]) {
                psh_append_common_helper(preflight, PSH_CUBE_TO_2D, &helpers_emitted);
                mstring_append_fmt(vars,
                    "dotSTR%dCube.xy = remapCubeTo2D(dotSTR%dCube);\n",
                    i, i);
            }
            mstring_append_fmt(vars,
                "vec4 t%d = texture(texSamp%d, dotSTR%dCube%s);\n",
                i, i, i, ps->state->tex_cubemap[i] ? "" : ".xy");
            break;
        case PS_TEXTUREMODES_DPNDNT_AR:
            assert(i >= 1);
            assert(!ps->state->rect_tex[i]);
            mstring_append_fmt(vars, "vec2 t%dAR = t%d.ar;\n", i, ps->input_tex[i]);
            apply_border_adjustment(ps, vars, i, "t%dAR");
            mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, %s(t%dAR));\n",
                i, i, tex_remap, i);
            break;
        case PS_TEXTUREMODES_DPNDNT_GB:
            assert(i >= 1);
            assert(!ps->state->rect_tex[i]);
            mstring_append_fmt(vars, "vec2 t%dGB = t%d.gb;\n", i, ps->input_tex[i]);
            apply_border_adjustment(ps, vars, i, "t%dGB");
            mstring_append_fmt(vars, "vec4 t%d = texture(texSamp%d, %s(t%dGB));\n",
                i, i, tex_remap, i);
            break;
        case PS_TEXTUREMODES_DOTPRODUCT:
            assert(i == 1 || i == 2);
            psh_append_dotmap(preflight, ps->dot_map[i], &helpers_emitted);
            mstring_append_fmt(vars, "/* PS_TEXTUREMODES_DOTPRODUCT */\n");
            mstring_append_fmt(vars, "float dot%d = dot(pT%d.xyz, %s(t%d));\n",
                i, i, dotmap_func, ps->input_tex[i]);
            mstring_append_fmt(vars, "vec4 t%d = vec4(0.0);\n", i);
            break;
        case PS_TEXTUREMODES_DOT_RFLCT_SPEC_CONST:
            assert(i == 3);
            mstring_append_fmt(vars, "vec4 t%d = vec4(0.0); /* PS_TEXTUREMODES_DOT_RFLCT_SPEC_CONST */\n",
                               i);
            NV2A_UNIMPLEMENTED("PS_TEXTUREMODES_DOT_RFLCT_SPEC_CONST");
            break;
        default:
            fprintf(stderr, "Unknown ps tex mode: 0x%x\n", ps->tex_modes[i]);
            assert(!"Unknown ps texture mode.");
            break;
        }

        if (sampler_type != NULL) {
            if (ps->opts.vulkan) {
                mstring_append_fmt(preflight, "layout(binding = %d) ", ps->opts.tex_binding + i);
            }
            mstring_append_fmt(preflight, "uniform %s texSamp%d;\n", sampler_type, i);

            /* As this means a texture fetch does happen, do alphakill */
            if (ps->state->alpha_dynamic) {
                mstring_append_fmt(vars,
                    "if ((alphaKillMask & %du) != 0u && t%d.a == 0.0)"
                    " { %s };\n", 1 << i, i, psh_kill_statement(ps));
            } else if (ps->state->alphakill[i]) {
                mstring_append_fmt(vars, "if (t%d.a == 0.0) { %s };\n",
                                   i, psh_kill_statement(ps));
            }

            enum PS_COLORKEYMODE color_key_mode = ps->state->colorkey_mode[i];
            if (color_key_mode != COLOR_KEY_NONE && !ps->sm3) {
                if (!color_key_comparator_defined) {
                    define_colorkey_comparator(preflight);
                    color_key_comparator_defined = true;
                }

                // clang-format off
                mstring_append_fmt(
                    vars,
                    "if (check_color_key(t%d, colorKey[%d], colorKeyMask[%d])) {\n",
                    i, i, i);
                // clang-format on

                switch (color_key_mode) {
                case COLOR_KEY_DISCARD:
                    mstring_append(vars, psh_preserve_helpers(ps) ? "  fsKill=true;\n" : "  discard;\n");
                    break;

                case COLOR_KEY_KILL_ALPHA:
                    mstring_append_fmt(vars, "  t%d.a = 0.0;\n", i);
                    break;

                case COLOR_KEY_KILL_COLOR_AND_ALPHA:
                    mstring_append_fmt(vars, "  t%d = vec4(0.0);\n", i);
                    break;

                default:
                    fprintf(stderr, "Unhandled color key mode: stage=%d mode=%d\n", i, color_key_mode);
                    assert(!"Unhandled key mode.");
                }

                mstring_append(vars, "}\n");
            }

            if (ps->state->depth_format & (DEPTH_FORMAT_YCC_TEXTURE << i)) {
                /* back to what it is in memory */
                mstring_append_fmt(vars,
                    "t%d.rgb = vec3(16.0, 128.0, 128.0) / 255.0 + "
                    "t%d.r * vec3(0.2566335, -0.1482108, 0.4389321) + "
                    "t%d.g * vec3(0.5046303, -0.2914338, -0.3676769) + "
                    "t%d.b * vec3(0.0977966, 0.4396446, -0.0712552);\n",
                    i, i, i, i);
            }

            if (ps->state->rect_tex[i]) {
                if (ps->state->shadow_map[i] & 2) {
                    mstring_append_fmt(preflight,
                        "vec2 norm%d(vec2 coord) {\n"
                        " return coord / (textureSize(texSamp%d,0) / abs(texScale[%d]));\n"
                        "}\n", i, i, i);
                } else {
                mstring_append_fmt(preflight,
                "vec2 norm%d(vec2 coord) {\n"
                "    return coord / (textureSize(texSamp%d, 0) / texScale[%d]);\n"
                "}\n",
                i, i, i);
                }
                mstring_append_fmt(preflight,
                "vec3 norm%d(vec3 coord) {\n"
                "    return vec3(norm%d(coord.xy), coord.z);\n"
                "}\n",
                i, i);
                mstring_append_fmt(preflight,
                "vec4 norm%d(vec4 coord) {\n"
                "    return vec4(norm%d(coord.xy), 0, coord.w);\n"
                "}\n",
                i, i);
            }
            if (ps->state->g8b8_signed[i]) {
                psh_append_common_helper(preflight, PSH_SIGN3, &helpers_emitted);
            }
            psh_append_signed_g8b8(ps, vars, i);
        }
    }

    for (int unit = 0; unit < 4; unit++) {
        unsigned signs = ps->state->g8b8_signed[unit];
        for (int component = 0; component < 4; component++) {
            unsigned bit = component == 0 ? 4 : component == 1 ? 2 :
                           component == 2 ? 1 : 8;
            if (signs & bit) {
                mstring_append_fmt(vars, "t%d.%c = clamp(signedGB%d.%c, -1.0, 1.0);\n",
                                   unit, "rgba"[component], unit,
                                   component == 0 || component == 2 ? 'x' : 'y');
            }
        }
    }

    if (ps->state->combiner_dynamic) {
        emit_dynamic_combiner(ps, preflight);
    } else {
        for (int i = 0; i < ps->num_stages; i++) {
            ps->cur_stage = i;
            mstring_append_fmt(ps->code, "// Stage %d\n", i);
            MString* color = add_stage_code(ps, ps->stage[i].rgb_input, ps->stage[i].rgb_output, "rgb", false);
            MString* alpha = add_stage_code(ps, ps->stage[i].alpha_input, ps->stage[i].alpha_output, "a", true);

            mstring_append(ps->code, mstring_get_str(color));
            mstring_append(ps->code, mstring_get_str(alpha));
            mstring_unref(color);
            mstring_unref(alpha);
        }

        if (ps->final_input.enabled) {
            ps->cur_stage = 8;
            mstring_append(ps->code, "// Final Combiner\n");
            add_final_stage_code(ps, ps->final_input);
        }
    }

    /* (shader model 3: the device's own alpha test) */
    if (!ps->sm3 && (ps->state->alpha_dynamic || ps->state->alpha_test)) {
        /* The comparison function is a uniform: baking it in would compile
         * one shader variant per function for identical code. */
        if (ps->state->alpha_dynamic) {
            mstring_append(ps->code, "if (alphaTestEnable != 0) {\n");
        }
        mstring_append(ps->code,
            "int fragAlpha = int(round(fragColor.a * 255.0));\n"
            "bool alphaPass;\n"
            "switch (alphaFunc) {\n"
            "case 0: alphaPass = false; break;\n"
            "case 1: alphaPass = fragAlpha < alphaRef; break;\n"
            "case 2: alphaPass = fragAlpha == alphaRef; break;\n"
            "case 3: alphaPass = fragAlpha <= alphaRef; break;\n"
            "case 4: alphaPass = fragAlpha > alphaRef; break;\n"
            "case 5: alphaPass = fragAlpha != alphaRef; break;\n"
            "case 6: alphaPass = fragAlpha >= alphaRef; break;\n"
            "default: alphaPass = true; break;\n"
            "}\n"
            "if (!alphaPass) discard;\n");
        if (ps->state->alpha_dynamic) {
            mstring_append(ps->code, "}\n");
        }
    }
    psh_append_output(ps);

    for (int i = 0; i < ps->num_var_refs; i++) {
        mstring_append_fmt(vars, "vec4 %s = vec4(0);\n", ps->var_refs[i]);
        if (strcmp(ps->var_refs[i], "r0") == 0) {
            if (ps->tex_modes[0] != PS_TEXTUREMODES_NONE) {
                mstring_append(vars, "r0.a = t0.a;\n");
            } else {
                mstring_append(vars, "r0.a = 1.0;\n");
            }
        }
    }

    /* With integer depth buffers Xbox hardware floors values. For gl_FragDepth
     * range [0,1] Radeon floors values to integer depth buffer, but Intel UHD
     * 770 rounds to nearest. For 24-bit OpenGL/Vulkan integer depth buffer,
     * we divide the desired depth integer value by 16777216.0, then add 1 in
     * integer bit representation to get the same result as dividing the
     * desired depth integer by 16777215.0 would give. (GPUs can't divide by
     * 16777215.0, only multiply by 1.0/16777215.0 which gives different results
     * due to rounding.)
     */

    if (ps->sm3) {
        /* the rasterizer's depth, but for a stage that replaces it */
        if (ps->tex_modes[2] == PS_TEXTUREMODES_DOT_ZW ||
            ps->tex_modes[3] == PS_TEXTUREMODES_DOT_ZW) {
            mstring_append(ps->code,
                "gl_FragDepth = clamp(zvalue / clipRange.y, 0.0, 1.0);\n");
        }
    } else if (ps->ready) {
        mstring_append(ps->code,
            "uint fsDepth=fsControl[0].x&3u;\n"
            "if(fsDepth==1u)gl_FragDepth=floor(zvalue)/65535.0;\n"
            "else if(fsDepth==0u)gl_FragDepth=uintBitsToFloat(floatBitsToUint(floor(zvalue)/16777216.0)+1u);\n"
            "else gl_FragDepth=zvalue/clipRange.y;\n");
    } else switch (ps->state->depth_format & DEPTH_FORMAT_MASK) {
    case DEPTH_FORMAT_D16:
        // 16-bit unsigned int
        mstring_append(
            ps->code,
            "gl_FragDepth = floor(zvalue) / 65535.0;\n");
        break;
    case DEPTH_FORMAT_D24:
        // 24-bit unsigned int
        mstring_append(
            ps->code,
            "gl_FragDepth = uintBitsToFloat(floatBitsToUint(floor(zvalue) / 16777216.0) + 1u);\n");
        break;
    default:
        // TODO: handle floating-point depth buffers properly
        mstring_append(ps->code, "gl_FragDepth = zvalue / clipRange.y;\n");
        break;
    }
    if (psh_depth_behind(ps)) {
        /* true already, by the margin: what was said has to hold */
        mstring_append(ps->code,
                       "gl_FragDepth = max(gl_FragDepth, gl_FragCoord.z);\n");
    }

    /* Transfer the declaration buffer itself to the caller. Nothing retains
     * an interior lend across the appends, so growth can keep using its own
     * GString storage instead of cloning the whole prefix into another owner. */
    MString *final = preflight;
    mstring_append(final, "void main() {\n");
    if (psh_preserve_helpers(ps)) mstring_append(final,"fsKill=false;\n");
    /* Shader model 3: window clipping, the depth and its range are the
     * device's: the vertex stage's position has the depth, and no geometry
     * stage gives the triangle the exact one is worked out from. */
    if (ps->sm3) {
        mstring_append(final, "float zvalue = 0.0;\n");
    } else {
        mstring_append(final, mstring_get_str(clip));
    }
    mstring_append(final, mstring_get_str(vars));
    mstring_append(final, mstring_get_str(ps->code));
    if (psh_preserve_helpers(ps)) mstring_append(final,"if(fsKill)discard;\n");
    mstring_append(final, "}\n");

    mstring_unref(clip);
    mstring_unref(vars);
    mstring_unref(ps->code);
    if (ps->sm3) {
        final = psh_sm3_texture_sizes(final);
    }

    return final;
}

static void parse_input(struct InputInfo *var, int value)
{
    var->reg = value & 0xF;
    var->chan = value & 0x10;
    var->mod = value & 0xE0;
}

static void parse_combiner_inputs(uint32_t value,
                                struct InputInfo *a, struct InputInfo *b,
                                struct InputInfo *c, struct InputInfo *d)
{
    parse_input(d, value & 0xFF);
    parse_input(c, (value >> 8) & 0xFF);
    parse_input(b, (value >> 16) & 0xFF);
    parse_input(a, (value >> 24) & 0xFF);
}

static void parse_combiner_output(uint32_t value, struct OutputInfo *out)
{
    out->cd = value & 0xF;
    out->ab = (value >> 4) & 0xF;
    out->muxsum = (value >> 8) & 0xF;
    int flags = value >> 12;
    out->flags = flags;
    out->cd_op = flags & 1;
    out->ab_op = flags & 2;
    out->muxsum_op = flags & 4;
    out->mapping = flags & 0x38;
    out->ab_alphablue = flags & 0x80;
    out->cd_alphablue = flags & 0x40;
}

static MString *gen_psh(const PshState *state, GenPshGlslOptions opts,
                        bool sm3)
{
    int i;
    struct PixelShader ps;
    memset(&ps, 0, sizeof(ps));

    ps.opts = opts;
    ps.state = state;
    ps.sm3 = sm3;

    ps.num_stages = state->combiner_control & 0xFF;
    ps.flags = state->combiner_control >> 8;
    for (i = 0; i < 4; i++) {
        ps.tex_modes[i] = (state->shader_stage_program >> (i * 5)) & 0x1F;
    }

    ps.dot_map[0] = 0;
    ps.dot_map[1] = (state->other_stage_input >> 0) & 0xf;
    ps.dot_map[2] = (state->other_stage_input >> 4) & 0xf;
    ps.dot_map[3] = (state->other_stage_input >> 8) & 0xf;

    ps.input_tex[0] = -1;
    ps.input_tex[1] = 0;
    ps.input_tex[2] = (state->other_stage_input >> 16) & 0xF;
    ps.input_tex[3] = (state->other_stage_input >> 20) & 0xF;
    for (i = 0; i < ps.num_stages; i++) {
        parse_combiner_inputs(state->rgb_inputs[i],
            &ps.stage[i].rgb_input.a, &ps.stage[i].rgb_input.b,
            &ps.stage[i].rgb_input.c, &ps.stage[i].rgb_input.d);
        parse_combiner_inputs(state->alpha_inputs[i],
            &ps.stage[i].alpha_input.a, &ps.stage[i].alpha_input.b,
            &ps.stage[i].alpha_input.c, &ps.stage[i].alpha_input.d);

        parse_combiner_output(state->rgb_outputs[i], &ps.stage[i].rgb_output);
        parse_combiner_output(state->alpha_outputs[i], &ps.stage[i].alpha_output);
    }

    struct InputInfo blank;
    ps.final_input.enabled = state->final_inputs_0 || state->final_inputs_1;
    if (ps.final_input.enabled) {
        parse_combiner_inputs(state->final_inputs_0,
                              &ps.final_input.a, &ps.final_input.b,
                              &ps.final_input.c, &ps.final_input.d);
        parse_combiner_inputs(state->final_inputs_1,
                              &ps.final_input.e, &ps.final_input.f,
                              &ps.final_input.g, &blank);
        int flags = state->final_inputs_1 & 0xFF;
        ps.final_input.clamp_sum = flags & PS_FINALCOMBINERSETTING_CLAMP_SUM;
        ps.final_input.inv_v1 = flags & PS_FINALCOMBINERSETTING_COMPLEMENT_V1;
        ps.final_input.inv_r0 = flags & PS_FINALCOMBINERSETTING_COMPLEMENT_R0;
    }

    return psh_convert(&ps);
}

MString *pgraph_glsl_gen_psh(const PshState *state, GenPshGlslOptions opts)
{
    return gen_psh(state, opts, false);
}

MString *pgraph_glsl_gen_psh_sm3(const PshState *state, GenPshGlslOptions opts)
{
    opts.depth24_float = true; /* no integer samplers there */
    return gen_psh(state, opts, true);
}

MString *pgraph_glsl_gen_psh_ready(const PshState *state, GenPshGlslOptions opts)
{
    uint32_t controls[8];
    if (opts.vulkan || !opts.locations ||
        !pgraph_glsl_psh_ready_controls(state,controls)) return NULL;
    PshState canonical = { .smooth_shading=state->smooth_shading,
                           .combiner_dynamic=true, .alpha_dynamic=true };
    struct PixelShader ps = { .opts=opts, .state=&canonical, .ready=true };
    return psh_convert(&ps);
}

/* The raw combiner and alpha values remain in the ordinary uniform block.
 * Four source variants cover smooth/flat and each original helper policy. */
MString *pgraph_glsl_gen_psh_ready_vk2d(const PshState *state,
                                      GenPshGlslOptions opts)
{
    uint32_t controls[8];
    if (!opts.vulkan ||
        !pgraph_glsl_psh_ready_vk2d_controls(state, controls)) {
        return NULL;
    }
    PshState canonical = {
        .smooth_shading = state->smooth_shading,
        .depth_format = state->depth_format & DEPTH_FORMAT_HELPER_LIVENESS,
        .surface_zeta_format = NV097_SET_SURFACE_FORMAT_ZETA_Z24S8,
        .depth_clipping = true,
        .combiner_dynamic = true,
        .alpha_dynamic = true,
    };
    struct PixelShader ps = {
        .opts = opts,
        .state = &canonical,
        .ready_vk2d = true,
    };
    return psh_convert(&ps);
}

void pgraph_glsl_set_psh_uniform_values(PGRAPHState *pg,
                                        const PshUniformLocs locs,
                                        PshUniformValues *values)
{
    if (locs[PshUniform_twoSideSel] != -1) {
        values->twoSideSel[0] = pg->two_side_light_en ? 1 : 0;
    }
    if (locs[PshUniform_consts] != -1) {
        for (int i = 0; i < 9; i++) {
            uint32_t constant[2];
            if (i == 8) {
                /* final combiner */
                constant[0] = pgraph_reg_r(pg, NV_PGRAPH_SPECFOGFACTOR0);
                constant[1] = pgraph_reg_r(pg, NV_PGRAPH_SPECFOGFACTOR1);
            } else {
                constant[0] =
                    pgraph_reg_r(pg, NV_PGRAPH_COMBINEFACTOR0 + i * 4);
                constant[1] =
                    pgraph_reg_r(pg, NV_PGRAPH_COMBINEFACTOR1 + i * 4);
            }

            for (int j = 0; j < 2; j++) {
                int idx = i * 2 + j;
                pgraph_argb_pack32_to_rgba_float(constant[j],
                                                 values->consts[idx]);
            }
        }
    }
    if (locs[PshUniform_combCtl] != -1) {
        values->combCtl[0] = pgraph_reg_r(pg, NV_PGRAPH_COMBINECTL);
        values->combFinal0[0] = pgraph_reg_r(pg, NV_PGRAPH_COMBINESPECFOG0);
        values->combFinal1[0] = pgraph_reg_r(pg, NV_PGRAPH_COMBINESPECFOG1);
        for (int i = 0; i < 8; i++) {
            values->combRgbIn[i] =
                pgraph_reg_r(pg, NV_PGRAPH_COMBINECOLORI0 + i * 4);
            values->combRgbOut[i] =
                pgraph_reg_r(pg, NV_PGRAPH_COMBINECOLORO0 + i * 4);
            values->combAlphaIn[i] =
                pgraph_reg_r(pg, NV_PGRAPH_COMBINEALPHAI0 + i * 4);
            values->combAlphaOut[i] =
                pgraph_reg_r(pg, NV_PGRAPH_COMBINEALPHAO0 + i * 4);
        }
    }
    if (locs[PshUniform_alphaKillMask] != -1) {
        uint32_t mask = 0;
        for (int i = 0; i < 4; i++) {
            uint32_t ctl_0 = pgraph_reg_r(pg, NV_PGRAPH_TEXCTL0_0 + i * 4);
            if (pgraph_is_texture_stage_active(pg, i) &&
                (ctl_0 & NV_PGRAPH_TEXCTL0_0_ENABLE) &&
                (ctl_0 & NV_PGRAPH_TEXCTL0_0_ALPHAKILLEN)) {
                mask |= 1u << i;
            }
        }
        values->alphaKillMask[0] = mask;
    }
    if (locs[PshUniform_alphaTestEnable] != -1) {
        values->alphaTestEnable[0] =
            (pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0) &
             NV_PGRAPH_CONTROL_0_ALPHATESTENABLE) ? 1 : 0;
    }
    if (locs[PshUniform_alphaFunc] != -1) {
        values->alphaFunc[0] = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0),
                                        NV_PGRAPH_CONTROL_0_ALPHAFUNC);
    }
    if (locs[PshUniform_alphaRef] != -1) {
        int alpha_ref = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0),
                                 NV_PGRAPH_CONTROL_0_ALPHAREF);
        values->alphaRef[0] = alpha_ref;
    }
    if (locs[PshUniform_colorKey] != -1) {
        values->colorKey[0] = pgraph_reg_r(pg, NV_PGRAPH_COLORKEYCOLOR0);
        values->colorKey[1] = pgraph_reg_r(pg, NV_PGRAPH_COLORKEYCOLOR1);
        values->colorKey[2] = pgraph_reg_r(pg, NV_PGRAPH_COLORKEYCOLOR2);
        values->colorKey[3] = pgraph_reg_r(pg, NV_PGRAPH_COLORKEYCOLOR3);
    }
    if (locs[PshUniform_colorKeyMask] != -1) {
       for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
            values->colorKeyMask[i] =
                get_color_key_mask_for_texture(pg, i);
        }
    }
    if (locs[PshUniform_borderLogicalSize] != -1) {
        /* Texture coordinates stay relative to the reported size; the real
         * texture is doubled and shifted by the 4 texel border. */
        for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
            uint32_t tex_fmt = pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4);
            unsigned int sz[3] = {
                1u << GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_BASE_SIZE_U),
                1u << GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_BASE_SIZE_V),
                1u << GET_MASK(tex_fmt, NV_PGRAPH_TEXFMT0_BASE_SIZE_P),
            };
            for (int j = 0; j < 3; j++) {
                values->borderLogicalSize[i][j] = sz[j];
                values->borderInvRealSize[i][j] =
                    sz[j] < 8 ? 0.0625f : 1.0f / (sz[j] * 2.0f);
            }
        }
    }

    for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
        /* Bump luminance only during stages 1 - 3 */
        if (i > 0) {
            if (locs[PshUniform_bumpMat] != -1) {
                uint32_t m_u32[4];
                m_u32[0] = pgraph_reg_r(pg, NV_PGRAPH_BUMPMAT00 + 4 * (i - 1));
                m_u32[1] = pgraph_reg_r(pg, NV_PGRAPH_BUMPMAT01 + 4 * (i - 1));
                m_u32[2] = pgraph_reg_r(pg, NV_PGRAPH_BUMPMAT10 + 4 * (i - 1));
                m_u32[3] = pgraph_reg_r(pg, NV_PGRAPH_BUMPMAT11 + 4 * (i - 1));
                values->bumpMat[i][0] = *(float *)&m_u32[0];
                values->bumpMat[i][1] = *(float *)&m_u32[1];
                values->bumpMat[i][2] = *(float *)&m_u32[2];
                values->bumpMat[i][3] = *(float *)&m_u32[3];
            }
            if (locs[PshUniform_bumpScale] != -1) {
                uint32_t v =
                    pgraph_reg_r(pg, NV_PGRAPH_BUMPSCALE1 + (i - 1) * 4);
                values->bumpScale[i] = *(float *)&v;
            }
            if (locs[PshUniform_bumpOffset] != -1) {
                uint32_t v =
                    pgraph_reg_r(pg, NV_PGRAPH_BUMPOFFSET1 + (i - 1) * 4);
                values->bumpOffset[i] = *(float *)&v;
            }
        }
        if (locs[PshUniform_texScale] != -1) {
            values->texScale[0] = 1.0; /* Renderer will override this */
        }
    }

    if (locs[PshUniform_fogColor] != -1) {
        uint32_t fog_color = pgraph_reg_r(pg, NV_PGRAPH_FOGCOLOR);
        values->fogColor[0][0] =
            GET_MASK(fog_color, NV_PGRAPH_FOGCOLOR_RED) / 255.0;
        values->fogColor[0][1] =
            GET_MASK(fog_color, NV_PGRAPH_FOGCOLOR_GREEN) / 255.0;
        values->fogColor[0][2] =
            GET_MASK(fog_color, NV_PGRAPH_FOGCOLOR_BLUE) / 255.0;
        values->fogColor[0][3] =
            GET_MASK(fog_color, NV_PGRAPH_FOGCOLOR_ALPHA) / 255.0;
    }

    if (locs[PshUniform_clipRange] != -1) {
        pgraph_glsl_set_clip_range_uniform_value(pg, values->clipRange[0]);
    }

    bool polygon_offset_enabled = false;
    if (pg->primitive_mode >= PRIM_TYPE_TRIANGLES) {
        uint32_t raster = pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER);
        uint32_t polygon_mode =
            GET_MASK(raster, NV_PGRAPH_SETUPRASTER_FRONTFACEMODE);

        if ((polygon_mode == NV_PGRAPH_SETUPRASTER_FRONTFACEMODE_FILL &&
             (raster & NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE)) ||
            (polygon_mode == NV_PGRAPH_SETUPRASTER_FRONTFACEMODE_LINE &&
             (raster & NV_PGRAPH_SETUPRASTER_POFFSETLINEENABLE)) ||
            (polygon_mode == NV_PGRAPH_SETUPRASTER_FRONTFACEMODE_POINT &&
             (raster & NV_PGRAPH_SETUPRASTER_POFFSETPOINTENABLE))) {
            polygon_offset_enabled = true;
        }
    }

    if (locs[PshUniform_depthOffset] != -1) {
        float zbias = 0.0f;

        if (polygon_offset_enabled) {
            uint32_t zbias_u32 = pgraph_reg_r(pg, NV_PGRAPH_ZOFFSETBIAS);
            zbias = *(float *)&zbias_u32;
        }

        values->depthOffset[0] = zbias;
    }

    if (locs[PshUniform_depthFactor] != -1) {
        float zfactor = 0.0f;

        if (polygon_offset_enabled) {
            uint32_t zfactor_u32 = pgraph_reg_r(pg, NV_PGRAPH_ZOFFSETFACTOR);
            zfactor = *(float *)&zfactor_u32;
            if (zfactor != 0.0f &&
                (pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0) &
                 NV_PGRAPH_CONTROL_0_Z_PERSPECTIVE_ENABLE)) {
                /* FIXME: for w-buffering, polygon slope in screen-space is
                 * computed per-pixel, but Xbox appears to use constant that
                 * is the polygon slope at the first visible pixel in top-left
                 * order.
                 */
                NV2A_UNIMPLEMENTED("NV_PGRAPH_ZOFFSETFACTOR only partially implemented for w-buffering");
            }
        }

        values->depthFactor[0] = zfactor;
    }

    if (locs[PshUniform_surfaceScale] != -1) {
        unsigned int wscale = 1, hscale = 1;
        pgraph_apply_anti_aliasing_factor(pg, &wscale, &hscale);
        pgraph_apply_scaling_factor(pg, &wscale, &hscale);
        values->surfaceScale[0][0] = wscale;
        values->surfaceScale[0][1] = hscale;
    }

    unsigned int max_gl_width = pg->surface_binding_dim.width;
    unsigned int max_gl_height = pg->surface_binding_dim.height;
    pgraph_apply_scaling_factor(pg, &max_gl_width, &max_gl_height);

    for (int i = 0; i < 8; i++) {
        uint32_t x = pgraph_reg_r(pg, NV_PGRAPH_WINDOWCLIPX0 + i * 4);
        unsigned int x_min = GET_MASK(x, NV_PGRAPH_WINDOWCLIPX0_XMIN);
        unsigned int x_max = GET_MASK(x, NV_PGRAPH_WINDOWCLIPX0_XMAX) + 1;

        uint32_t y = pgraph_reg_r(pg, NV_PGRAPH_WINDOWCLIPY0 + i * 4);
        unsigned int y_min = GET_MASK(y, NV_PGRAPH_WINDOWCLIPY0_YMIN);
        unsigned int y_max = GET_MASK(y, NV_PGRAPH_WINDOWCLIPY0_YMAX) + 1;

        pgraph_apply_anti_aliasing_factor(pg, &x_min, &y_min);
        pgraph_apply_anti_aliasing_factor(pg, &x_max, &y_max);

        pgraph_apply_scaling_factor(pg, &x_min, &y_min);
        pgraph_apply_scaling_factor(pg, &x_max, &y_max);

        values->clipRegion[i][0] = x_min;
        values->clipRegion[i][1] = y_min;
        values->clipRegion[i][2] = x_max;
        values->clipRegion[i][3] = y_max;
    }
}
