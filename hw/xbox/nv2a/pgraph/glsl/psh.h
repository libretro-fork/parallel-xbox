/*
 * Geforce NV2A PGRAPH GLSL Shader Generator
 *
 * Copyright (c) 2013 espes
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

#ifndef HW_XBOX_NV2A_PGRAPH_GLSL_PSH_H
#define HW_XBOX_NV2A_PGRAPH_GLSL_PSH_H

#include "common.h"
#include "hw/xbox/nv2a/pgraph/psh_regs.h"

typedef struct PGRAPHState PGRAPHState;

/* OpenGL derivatives must include uncovered quad lanes even when the
 * emulated depth/clip tests reject them. Also a source-capability contract
 * used by historical shader regression drivers. No runtime option. */
#define PGRAPH_GLSL_GL_DEFAULT_HELPERS 1

enum PshDepthFormat {
    DEPTH_FORMAT_D24,
    DEPTH_FORMAT_D16,
    DEPTH_FORMAT_F24,
    DEPTH_FORMAT_F16,
    /* Sampling flag in the existing enum word; legacy keys/layout stay intact. */
    DEPTH_FORMAT_MASK = 3,
    DEPTH_FORMAT_UI_CLAMP = 1 << 8,
    /* Explicit helper-preserving semantics for opt-in Vulkan sources and old
     * GL keys. GL now preserves helpers for both values; its generator cache
     * revision rejects the previous eager-kill binaries without changing keys. */
    DEPTH_FORMAT_HELPER_LIVENESS = 1 << 9,
    /* What is drawn is a line or a point, which the device gives no depth
     * bias: see pgraph_psh_depth_behind. */
    DEPTH_FORMAT_NO_BIAS = 1 << 10,
    /* A pass of a signed blend equation (signed-blend.h): the output as
     * signed bytes, those above 0 or how far the others are below. */
    DEPTH_FORMAT_POSITIVE = 1 << 11,
    DEPTH_FORMAT_NEGATIVE = 1 << 12,
    DEPTH_FORMAT_SIGNED = DEPTH_FORMAT_POSITIVE | DEPTH_FORMAT_NEGATIVE,
    /* The stages work in YCbCr and their result is made RGB. The four bits
     * from 14 on are the stages with a texture of YUV 4:2:2, which the
     * renderers hold as RGB. */
    DEPTH_FORMAT_YCC = 1 << 13,
    DEPTH_FORMAT_YCC_TEXTURE = 1 << 14,
    DEPTH_FORMAT_OUTPUT = DEPTH_FORMAT_SIGNED | DEPTH_FORMAT_YCC,
};

typedef struct PshState {
    uint32_t combiner_control;
    uint32_t shader_stage_program;
    uint32_t other_stage_input;
    uint32_t final_inputs_0;
    uint32_t final_inputs_1;

    uint32_t rgb_inputs[8], rgb_outputs[8];
    uint32_t alpha_inputs[8], alpha_outputs[8];

    bool combiner_dynamic;
    bool alpha_dynamic;
    /* Low four bits select mixed mip reconstruction per stage; high four
     * select clamp-to-edge on both axes for explicit mip reconstruction,
     * or version centered gathers for the base-level path. Reuses the byte
     * so shader seeds retain their layout. */
    uint8_t g8b8_mip_flags;

    bool point_sprite;
    bool rect_tex[4];
    /* B/G/R/A signs in bits 0..3, min linear in bit 4. Mixed LOD0 filters
     * use bit 6 and mag linear in bit 5. Bit 7 selects mipmapped 2D sampling,
     * with bit 6 selecting interpolation between mips and bit 5 forcing LOD0.
     * With a nonzero lower clamp, bit 5 tags absolute GL LOD reconstruction.
     * Reuses the unused
     * snorm_tex bytes so unsigned shader seeds keep their layout and keys. */
    uint8_t g8b8_signed[4];
    bool compare_mode[4][4];
    bool alphakill[4];
    int colorkey_mode[4];
    enum ConvolutionFilter conv_tex[4];
    bool tex_x8y24[4];
    int dim_tex[4];
    bool tex_cubemap[4];

    bool border_adjust[4];

    /* Bit 0: shadow; F16 uses bits 1/2/3 for decode/min-linear/mag-linear.
     * Bit 4 versions F16 gather code without invalidating other shaders.
     * Byte size and fixed-depth seed keys remain unchanged. */
    uint8_t shadow_map[4];
    enum PshShadowDepthFunc shadow_depth_func;

    bool alpha_test;

    bool window_clip_exclusive;

    bool smooth_shading;
    bool depth_clipping;
    bool z_perspective;

    /* Per-axis addressing in formerly zeroed padding. Existing fields and
     * seed size stay intact; old supported address modes keep their keys. */
    uint8_t g8b8_mip_clamp_u;
    uint8_t g8b8_mip_clamp_v;
    /* Their low nibbles are edge masks; upper nibbles hold respectively
     * bit zero and bit one of each stage's supported lower mip clamp. */
    uint8_t g8b8_mip_mirror; /* U stages in low nibble, V in high nibble. */
    /* Both low per-axis clamp bits set mark the extended minimum/address
     * encoding in g8b8-lod.h. Legacy keys and this layout stay unchanged. */

    unsigned int surface_zeta_format;
    enum PshDepthFormat depth_format;
} PshState;

/* Whether the shader may say its depth is never in front of the
 * rasterizer's, which lets the GPU leave out what is hidden before it is
 * shaded. The renderers bias the rasterizer's depth to the front by
 * pgraph_depth_margin for it. Not what is no plane in the screen's space (a
 * w buffer), what a texture stage replaces, what is clamped to the far
 * plane, or has no bias. */
static inline bool pgraph_psh_depth_behind(const PshState *s)
{
    unsigned zw = PS_TEXTUREMODES_DOT_ZW;

    return !s->z_perspective && s->depth_clipping &&
           (s->depth_format & DEPTH_FORMAT_MASK) <= DEPTH_FORMAT_D16 &&
           !(s->depth_format & DEPTH_FORMAT_NO_BIAS) &&
           ((s->shader_stage_program >> 10) & 31) != zw &&
           ((s->shader_stage_program >> 15) & 31) != zw;
}

/* One-based stage tag fits the geometry key's existing option padding. */
static inline unsigned pgraph_glsl_ui_clamp_stage(const PshState *state)
{
    if (!(state->depth_format & DEPTH_FORMAT_UI_CLAMP)) {
        return 0;
    }
    for (unsigned i = 0; i < 4; i++) {
        if (((state->shader_stage_program >> (i * 5)) & 31) ==
            PS_TEXTUREMODES_PROJECT2D) {
            return i + 1;
        }
    }
    return 0;
}

void pgraph_glsl_set_psh_state(PGRAPHState *pg, PshState *state);
/* DEPTH_FORMAT_SIGNED's bits for the draw */
unsigned pgraph_glsl_psh_signed_part(const PGRAPHState *pg);

bool pgraph_glsl_psh_dynamic_pending_take(PshState *out);
void pgraph_glsl_psh_dynamic_ready(const PshState *state);
bool pgraph_glsl_psh_canonicalize_dynamic(PshState *state);

/* Seed metadata only, before hashing or queue publication. The caller owns
 * the decoded records; never modify mapped/dictionary or in-flight keys.
 * Old convolution tags name the same guest kernels, before revision bit 2
 * refreshed their generated shaders. Current and unknown tags stay intact. */
static inline void pgraph_glsl_psh_migrate_seed(PshState *state)
{
    for (unsigned i = 0; i < 4; i++) {
        if (state->conv_tex[i] == 1) {
            state->conv_tex[i] = CONVOLUTION_FILTER_QUINCUNX;
        } else if (state->conv_tex[i] == 2) {
            state->conv_tex[i] = CONVOLUTION_FILTER_GAUSSIAN;
        }
    }
}

#define PSH_UNIFORM_DECL_X(S, DECL) \
    DECL(S, alphaRef, int, 1)       \
    DECL(S, alphaFunc, int, 1)      \
    DECL(S, alphaKillMask, uint, 1) \
    DECL(S, alphaTestEnable, int, 1) \
    DECL(S, borderLogicalSize, vec3, 4) \
    DECL(S, borderInvRealSize, vec3, 4) \
    DECL(S, bumpMat, mat2, 4)       \
    DECL(S, bumpOffset, float, 4)   \
    DECL(S, bumpScale, float, 4)    \
    DECL(S, clipRange, vec4, 1)     \
    DECL(S, clipRegion, ivec4, 8)   \
    DECL(S, colorKey, uint, 4)      \
    DECL(S, colorKeyMask, uint, 4)  \
    DECL(S, combAlphaIn, uint, 8)   \
    DECL(S, combAlphaOut, uint, 8)  \
    DECL(S, combCtl, uint, 1)       \
    DECL(S, combFinal0, uint, 1)    \
    DECL(S, combFinal1, uint, 1)    \
    DECL(S, combRgbIn, uint, 8)     \
    DECL(S, combRgbOut, uint, 8)    \
    DECL(S, consts, vec4, 18)       \
    DECL(S, depthFactor, float, 1)  \
    DECL(S, depthOffset, float, 1)  \
    DECL(S, fogColor, vec4, 1)      \
    DECL(S, surfaceScale, ivec2, 1) \
    DECL(S, texScale, float, 4)     \
    DECL(S, twoSideSel, uint, 1)

DECL_UNIFORM_TYPES(PshUniform, PSH_UNIFORM_DECL_X)

typedef struct GenPshGlslOptions {
    bool vulkan;
    bool locations;
    int ubo_binding;
    int tex_binding;
    /* a 24-bit depth texture comes as floats, its depth 0..1 in .r, not
     * as the integers Vulkan samples (the Direct3D renderers) */
    bool depth24_float;
} GenPshGlslOptions;

MString *pgraph_glsl_gen_psh(const PshState *state, GenPshGlslOptions opts);

/* The same for Direct3D 9's shader model 3 (d3d/spv-sm3.h), with the
 * Vulkan options. The device does what its shaders cannot: the depth with
 * its bias and range, window clipping and the alpha test. Texture sizes
 * come from the renderer in sm3TexSize[4], after the block's own members.
 * Colour keys are not compared. */
MString *pgraph_glsl_gen_psh_sm3(const PshState *state, GenPshGlslOptions opts);

/* Experimental native GL 4.1 source coverage (locations=true, vulkan=false).
 * No native owner is selected until
 * both variants and twelve typed sampler bindings have been made ready. */
MString *pgraph_glsl_gen_psh_ready(const PshState *state, GenPshGlslOptions opts);
bool pgraph_glsl_psh_ready_controls(const PshState *state, uint32_t controls[8]);

/* Bounded Vulkan 2D-float prepared source. Admission needs the original raw
 * words; recheck active live inputs when a canonical dynamic key is reused.
 * Failed controls calls leave output unchanged. The 32-byte fsControl suffix
 * is reflected in the ordinary FS UBO; PshUniformValues is unchanged. */
bool pgraph_glsl_psh_ready_vk2d_combiner_eligible(
    uint32_t control, const uint32_t rgb[8], const uint32_t alpha[8]);
bool pgraph_glsl_psh_ready_vk2d_program_eligible(
    uint32_t control, const uint32_t rgb[8], const uint32_t alpha[8],
    const uint32_t rgb_out[8], const uint32_t alpha_out[8],
    uint32_t final0, uint32_t final1);
/* Static texture/depth family only: compose with the CURRENT live program
 * predicate on every draw, never a canonical key's erased program words. */
bool pgraph_glsl_psh_ready_vk2d_static_controls(const PshState *state,
                                              uint32_t controls[8]);
bool pgraph_glsl_psh_ready_vk2d_controls(const PshState *raw,
                                       uint32_t controls[8]);
MString *pgraph_glsl_gen_psh_ready_vk2d(const PshState *raw,
                                      GenPshGlslOptions opts);

void pgraph_glsl_set_psh_uniform_values(PGRAPHState *pg,
                                        const PshUniformLocs locs,
                                        PshUniformValues *values);

#endif
