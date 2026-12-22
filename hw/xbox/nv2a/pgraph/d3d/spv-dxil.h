/*
 * SPIR-V to DXIL, for the shaders the NV2A renderer generates (pgraph/spv):
 * vertex, geometry and fragment modules as those emitters write them, to a
 * signed DXIL container (Shader Model 6.0) that Direct3D 12 takes as it
 * is. No HLSL and no compiler DLL is involved: the module is written as
 * LLVM 3.7 bitcode here. What the emitters do not write is not supported,
 * and is reported as an error rather than guessed at.
 *
 * The mapping is spv-dxbc.h's, so a renderer binds both the same way:
 *   uniform block, binding b      register b<b>, space 0
 *   push constant block           register b13
 *   combined sampler, binding b   t<b> and s<b>
 *   gl_Position                   row 0 (SV_Position), y negated on output
 *   Location l                    row 1 + l (TEXCOORD<l>; vertex inputs:
 *                                 ATTR<l> at row l)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D_SPV_DXIL_H
#define PGRAPH_D3D_SPV_DXIL_H

#include <stddef.h>
#include <stdint.h>

#define SPV_DXIL_PUSH_CB 13
#define SPV_DXIL_MAX_CB 14
#define SPV_DXIL_MAX_TEX 16

typedef struct SpvDxilResult {
    uint8_t *bytes;   /* the container; free(). NULL on error */
    size_t size;
    char error[160];
    /* What the module uses, for the renderer's bindings */
    uint32_t input_mask;      /* vertex stage: ATTR<l> read */
    uint32_t input_int_mask;  /* of those, the integer ones */
    uint32_t tex_mask;        /* t<b>/s<b> declared */
    uint32_t cb_mask;         /* b<b> declared */
    uint32_t cb_bytes[SPV_DXIL_MAX_CB];
} SpvDxilResult;

/* Borrows words for the call. Returns 1 when a container was made. */
int spv_to_dxil(const uint32_t *words, size_t num_words, SpvDxilResult *out);

#endif
