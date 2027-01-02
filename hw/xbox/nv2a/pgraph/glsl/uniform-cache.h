/*
 * Geforce NV2A PGRAPH uniform tracking, shared by the renderers
 *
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

#ifndef HW_XBOX_NV2A_PGRAPH_GLSL_UNIFORM_CACHE_H
#define HW_XBOX_NV2A_PGRAPH_GLSL_UNIFORM_CACHE_H

#include "vsh.h"
#include "psh.h"
#include "hw/xbox/nv2a/pgraph/spv/reads.h"

/*
 * The vertex shader uniforms come in sections (on GL, with its shader
 * optimizations: pgraph_gpu_boost_gl), each tracked by the write markers of
 * its method handlers (vsh_constants_dirty[], ltctx*_dirty[], light, point
 * and fog params): a clean section is not re-read, compared or uploaded. A
 * renderer keeps, per program, the values it last gave it, and uploads only
 * the fields that differ.
 */
enum {
    UNISEC_LIVE = 0, /* filled and compared every draw */
    UNISEC_VSHC,
    UNISEC_LTCTX,
    UNISEC_LIGHT,
    UNISEC_PP,
    UNISEC_FOGP,
    UNISEC_MATERIAL, /* has no marker: compared with what it was */
    UNISEC__COUNT
};

/* The section of each vertex shader uniform; unlisted fields are live. */
extern const int8_t pgraph_vsh_uniform_section[VshUniform__COUNT];

/* Some of the console's constants, a bit each */
typedef struct VshRows {
    uint64_t m[NV2A_VERTEXSHADER_CONSTANTS / 64];
} VshRows;

/* Which were written is known this many generations back (a power of two) */
#define VSH_ROWS_KEPT 16

/* The current vertex shader uniform values, shared by every program:
 * ltctx and light fill only under fixed function, hence ff_valid. */
typedef struct VshUniformSource {
    VshUniformValues values;
    unsigned int gen[UNISEC__COUNT];
    bool valid;
    bool ff_valid;
    VshRows rows[VSH_ROWS_KEPT]; /* written in UNISEC_VSHC's generation */
} VshUniformSource;

/* Refill the live fields, unless live is false, and the tracked sections
 * written since. */
void pgraph_vsh_uniform_source_refresh(PGRAPHState *pg, VshUniformSource *src,
                                       const VshState *state,
                                       const VshUniformLocs binding_locs,
                                       bool live);

/* The constants a stage reads, which are at at in its block */
static inline void vsh_rows_read(const SpvReads *reads, size_t at,
                                 VshRows *rows)
{
    unsigned i, k;

    memset(rows, 0, sizeof(*rows));
    for (i = 0; i < reads->n; i++) {
        size_t from = reads->r[i].at, to = from + reads->r[i].bytes;

        for (k = 0; k < NV2A_VERTEXSHADER_CONSTANTS; k++) {
            if (at + k * 16 < to && at + k * 16 + 16 > from) {
                rows->m[k / 64] |= 1ull << (k % 64);
            }
        }
    }
}

/* The constants into a stage's block, at to: those it reads, and if it has
 * them as of generation gen, those written since. (A draw changes ten or so,
 * and there are 3 KB of them.) Whether any differed. */
static inline bool vsh_rows_write(const VshUniformSource *src,
                                  const VshRows *reads, bool had,
                                  unsigned int gen, void *to)
{
    const char *from = (const char *)src->values.c;
    unsigned int now = src->gen[UNISEC_VSHC];
    bool changed = false;
    unsigned i;

    had = had && now - gen <= VSH_ROWS_KEPT;
    for (i = 0; i < sizeof(reads->m) / sizeof(reads->m[0]); i++) {
        uint64_t left = had ? 0 : ~0ull;
        unsigned int at;

        for (at = gen; had && at != now; at++) {
            left |= src->rows[(at + 1) % VSH_ROWS_KEPT].m[i];
        }
        for (left &= reads->m[i]; left; left &= left - 1) {
            size_t k = (i * 64 + (unsigned)__builtin_ctzll(left)) * 16;
            uint64_t a[2], b[2];

            memcpy(a, (char *)to + k, 16);
            memcpy(b, from + k, 16);
            if ((a[0] ^ b[0]) | (a[1] ^ b[1])) {
                memcpy((char *)to + k, b, 16);
                changed = true;
            }
        }
    }
    return changed;
}

/*
 * A fixed-function stage goes through its lights up to the last that is on,
 * as lightMode says, which the block has with them. The tables have room for
 * eight and are most of what such a stage can read; what they have of the
 * others need not go to the GPU.
 */
#define VSH_LIGHT_TABLES 7
typedef struct VshLitReads {
    SpvReads reads;                /* for this many lights */
    uint8_t lights;                /* + 1, 0: none worked out */
    bool known;                    /* where these are in the block: */
    uint32_t at[VSH_LIGHT_TABLES], mode;
} VshLitReads;
#define VSH_LIT_NONE UINT32_MAX    /* it has none, or does not read it */

/* The uniform each of the tables is, for a renderer to say where it is */
extern const uint8_t pgraph_vsh_light_tables[VSH_LIGHT_TABLES];

/* What the stage reads of its block as that is now, of all that it can. */
const SpvReads *pgraph_vsh_reads_lit(VshLitReads *lit, const SpvReads *all,
                                     const void *block);

/*
 * The live fields, and all of the pixel shader's, seldom change from one draw
 * with a shader to its next, and working them out and comparing them took
 * longer than all else about uniforms. Here are the words of the console's
 * state they are worked out from: a stage that holds the values of the same
 * words has the values. Taken before the values are: a register that the
 * guest writes in between then differs at the next draw.
 */
#define UNIFORM_INPUTS 128
typedef struct UniformInputs {
    unsigned n;
    uint32_t w[UNIFORM_INPUTS];
} UniformInputs;

/* More may be added by the renderer, for what it adds to the values. */
void pgraph_vsh_uniform_inputs(PGRAPHState *pg, const VshState *state,
                               const VshUniformLocs locs, UniformInputs *in);
void pgraph_psh_uniform_inputs(PGRAPHState *pg, const PshUniformLocs locs,
                               UniformInputs *in);

static inline void uniform_input(UniformInputs *in, uint32_t word)
{
    assert(in->n < UNIFORM_INPUTS);
    in->w[in->n++] = word;
}

static inline void uniform_input_float(UniformInputs *in, float value)
{
    uint32_t word;

    memcpy(&word, &value, sizeof(word));
    uniform_input(in, word);
}

/* Whether what is held is of these inputs; it will be. */
static inline bool uniform_inputs_same(UniformInputs *held,
                                       const UniformInputs *in)
{
    size_t bytes = in->n * sizeof(in->w[0]);

    if (held->n == in->n && !memcmp(held->w, in->w, bytes)) {
        return true;
    }
    held->n = in->n;
    memcpy(held->w, in->w, bytes);
    return false;
}

#define UNIFORM_CACHE_SLOTS 512

/* The values a renderer last gave one program, keyed by a GL program name
 * or a Vulkan module address (0: a free slot). */
typedef struct UniformCacheEntry {
    uintptr_t key;
    bool valid;
    bool sec_valid;
    unsigned int sec_gen[UNISEC__COUNT];
    union {
        VshUniformValues vsh;
        PshUniformValues psh;
    } v;
} UniformCacheEntry;

typedef struct UniformCache {
    UniformCacheEntry e[UNIFORM_CACHE_SLOTS];
} UniformCache;

/* The slot of key, taking a free one; -1 when its probe run is full. */
int uniform_cache_slot(UniformCache *c, uintptr_t key);
/* Key's program is gone: a later one under the same key starts empty. */
void uniform_cache_forget(UniformCache *c, uintptr_t key);
/* The sources changed behind every program (snapshot load, reset): every
 * slot is freed. */
void uniform_cache_invalidate(UniformCache *c);

typedef void (*UniformUploadFn)(void *opaque, const UniformInfo *info,
                                int loc, const void *value);

/* Give a program the fields that differ from what slot holds (every field
 * when slot is -1), calling upload for each; sections, if given, skips the
 * tracked sections the slot holds at the source generation src_gen.
 * Returns whether anything was uploaded, or true without a slot. */
bool uniform_cache_apply(UniformCache *c, int slot,
                         const unsigned int *src_gen, const UniformInfo *info,
                         const int *locs, const void *values, size_t count,
                         const int8_t *sections, UniformUploadFn upload,
                         void *opaque);

#endif
