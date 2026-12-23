/*
 * SPIR-V to Direct3D 9 shader bytecode (shader model 3), for the shaders
 * the NV2A renderer generates (pgraph/glsl with the sm3 option): vertex
 * and fragment modules to the token stream IDirect3DDevice9 takes as it
 * is. No HLSL and no compiler DLL is involved. What the generators do not
 * write is not supported, and is reported as an error rather than guessed
 * at; so is what shader model 3 cannot do (bits of a float, a geometry
 * stage, integers in the vertex data).
 *
 * Mapping, the same for both stages so they link by construction:
 *   the stage's uniform block     c0 up, a register for each sixteen bytes
 *                                 the shader reads (cb_map); its integers
 *                                 are to be written as floats (cb_int)
 *   combined sampler, binding b   s<b>
 *   gl_Position                   o0, y negated and moved half a pixel
 *                                 by the constant at halfpixel_reg, which
 *                                 the renderer sets to (-1/w, 1/h) of the
 *                                 viewport
 *   Location l                    COLOR<l> for 0 and 1, the two the device
 *                                 shades flat, else TEXCOORD<l> (vertex
 *                                 inputs: TEXCOORD<l> at v<l>)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D_SPV_SM3_H
#define PGRAPH_D3D_SPV_SM3_H

#include <stddef.h>
#include <stdint.h>

#define SPV_SM3_MAX_TEX 16

typedef struct SpvSm3Result {
    uint32_t *tokens; /* spv_sm3_free(). NULL on error */
    size_t num_tokens;
    char error[160];
    /* What the module uses, for the renderer's bindings */
    uint32_t input_mask;  /* vertex stage: TEXCOORD<l> read */
    uint32_t tex_mask;    /* s<b> declared */
    uint8_t tex_dim[SPV_SM3_MAX_TEX]; /* 2: 2D, 3: cube, 4: volume */
    uint32_t cb_bytes;    /* the block as the module lays it out */
    uint8_t *cb_int;      /* a byte a word of it: 0 float, 1 int, 2 uint */
    uint16_t *cb_map;     /* sixteen bytes of it: the register that takes
                           * them, 0xffff when the shader reads none */
    uint32_t cb_regs;     /* c0..c<cb_regs - 1> are the block's */
    uint32_t const_regs;  /* with the module's own constants after it */
    int halfpixel_reg;    /* vertex stage, or -1 */
    unsigned instructions, temps;
} SpvSm3Result;

/* Borrows words for the call. Returns 1 when a shader was made. */
int spv_to_sm3(const uint32_t *words, size_t num_words, SpvSm3Result *out);

/* For the tests: the instructions as the walk first writes them, with a
 * temporary for every value (more than a device has) and nothing folded.
 * What spv_to_sm3 makes of the same module must compute the same. */
#define SPV_SM3_PLAIN 1u
int spv_to_sm3_flags(const uint32_t *words, size_t num_words,
                     SpvSm3Result *out, unsigned flags);
void spv_sm3_free(SpvSm3Result *r);

#endif
