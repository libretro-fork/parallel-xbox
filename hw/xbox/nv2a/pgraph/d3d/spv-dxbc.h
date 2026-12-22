/*
 * SPIR-V to Direct3D shader bytecode, for the shaders the NV2A renderer
 * generates (pgraph/spv): vertex, geometry and fragment modules as those
 * emitters write them, to a signed DXBC container (Shader Model 5.0) that
 * Direct3D 11 takes as it is. No HLSL and no compiler DLL is involved.
 * What the emitters do not write is not supported, and is reported as an
 * error rather than guessed at.
 *
 * Mapping, the same for every stage so modules link by construction:
 *   uniform block, binding b      cb<b>
 *   push constant block           cb13
 *   combined sampler, binding b   t<b> and s<b>
 *   gl_Position                   register 0 (SV_Position), y negated on
 *                                 output so the picture is Vulkan's
 *   Location l                    register 1 + l (TEXCOORD<l>; vertex
 *                                 inputs: ATTR<l> at register l)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D_SPV_DXBC_H
#define PGRAPH_D3D_SPV_DXBC_H

#include <stddef.h>
#include <stdint.h>

#define SPV_DXBC_PUSH_CB 13
#define SPV_DXBC_MAX_CB 14
#define SPV_DXBC_MAX_TEX 16

typedef struct SpvDxbcResult {
    uint8_t *bytes;   /* the container; free(). NULL on error */
    size_t size;
    char error[160];
    /* What the module uses, for the renderer's bindings */
    uint32_t input_mask;      /* vertex stage: ATTR<l> read */
    uint32_t input_int_mask;  /* of those, the integer ones */
    uint32_t tex_mask;        /* t<b>/s<b> declared */
    uint32_t cb_mask;         /* cb<b> declared */
    uint32_t cb_bytes[SPV_DXBC_MAX_CB];
} SpvDxbcResult;

/* Borrows words for the call. Returns 1 when a container was made. */
int spv_to_dxbc(const uint32_t *words, size_t num_words, SpvDxbcResult *out);

/* The checksum Direct3D signs a container with: 16 bytes over
 * everything after them. Shared with the DXIL container. */
void spv_dxbc_checksum(const uint8_t *data, size_t size, uint8_t out[16]);

#endif
