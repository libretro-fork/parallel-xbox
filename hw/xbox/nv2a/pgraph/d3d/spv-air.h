/*
 * SPIR-V to AIR, Metal's binary shader format, in the .metallib container
 * -[MTLDevice newLibraryWithData:error:] takes: for the Metal renderer.
 *
 * AIR (Apple Intermediate Representation) is LLVM bitcode that calls
 * functions of Apple's and says in metadata what its parameters are. This is
 * that of Metal 1.1 (macOS 10.11, iOS 9, tvOS 9), which every later system
 * takes; no Metal source and no compiler of Apple's is involved.
 *
 * Metal has no geometry stage. A geometry shader's work is done in the
 * vertex function: spv_to_air_vertex() makes one function of the two
 * modules, which for each vertex the geometry shader would emit runs the
 * vertex shader on every vertex of the primitive, then the geometry shader
 * as far as that vertex. The attributes are not Metal's to feed then, as a
 * vertex of the draw is not one of the guest's: the function reads them out
 * of the vertex buffer itself, by the description the draw gives.
 *
 * C89, no dependency but the C library, the SPIR-V header and SHA-256
 * (libretro-common).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D_SPV_AIR_H
#define PGRAPH_D3D_SPV_AIR_H

#include <stddef.h>
#include <stdint.h>

/* The one function in the library */
#define SPV_AIR_NAME "main0"

/* Where a function's buffers are: it has one uniform block, whatever its
 * binding. A texture has the number of its binding, and so has its sampler,
 * which a texture of integers has none of. */
#define SPV_AIR_BUF_UNIFORMS 0 /* the uniform block; 16 byte rows */
#define SPV_AIR_BUF_PUSH     1 /* a fragment function's push constants */
#define SPV_AIR_BUF_SAMPLING 2 /* a fragment function's SpvAirSampling */
#define SPV_AIR_BUF_DRAW     1 /* a vertex function's SpvAirDraw */
#define SPV_AIR_BUF_VERTICES 2
#define SPV_AIR_BUF_INDICES  3 /* 32 bits each */
#define SPV_AIR_BUF_VERTEX_PUSH 4

/* The second sampler of texture n < SPV_AIR_WHITE is n + SPV_AIR_WHITE, for
 * a 2D and a 3D one: the first with its border white where that has it
 * black. Read only where SpvAirSampling.border is set. */
#define SPV_AIR_WHITE 8

#define SPV_AIR_MAX_TEX   16
#define SPV_AIR_MAX_ATTRS 16

/* An attribute in the vertex buffer: from its start and from one vertex to
 * the next in words of 32 bits, and what is there */
typedef struct SpvAirAttr {
    uint32_t offset, stride, format, pad;
} SpvAirAttr;

/* What a vertex function is told of its draw. Vertex n of the draw is
 * vertex n % air_out_verts of what the primitive n / air_out_verts
 * becomes; that one begins at index (or vertex) start + step * number. */
typedef struct SpvAirDraw {
    uint32_t flags, start, base_vertex, step;
    SpvAirAttr attrs[SPV_AIR_MAX_ATTRS];
} SpvAirDraw;

#define SPV_AIR_DRAW_INDEXED 1u /* start counts in the index buffer */
#define SPV_AIR_DRAW_STRIP   2u /* every other triangle is turned */

/* SpvAirAttr.format: how many values, less one, and what they are */
#define SPV_AIR_FMT_FLOAT   0u
#define SPV_AIR_FMT_UNORM8  4u  /* four bytes in a word */
#define SPV_AIR_FMT_SNORM16 8u  /* two or four */
#define SPV_AIR_FMT_BGRA    16u /* with UNORM8: blue in the lowest byte */
/* (an attribute the shader has as an integer is one word, whatever this) */

/* What Metal's samplers have no place for, for each texture: what is added
 * to the level, and a border of any colour but three. border: 1, and the
 * two samplers have the transparent black and the opaque white one. */
typedef struct SpvAirSampling {
    float lod_bias;
    uint32_t border, pad[2];
    float colour[4];
} SpvAirSampling;

typedef struct SpvAirResult {
    uint8_t *bytes;   /* the library; free(). NULL on error */
    size_t size;
    char error[160];
    /* What the function uses, for the renderer's bindings */
    uint32_t input_mask;      /* vertex: attributes read */
    uint32_t input_int_mask;  /* of those, the integer ones */
    uint32_t tex_mask;        /* textures and samplers declared */
    uint8_t tex_kind[SPV_AIR_MAX_TEX]; /* 0 2D, 1 3D, 2 a cube, 3 a 2D one
                                        * of unsigned integers */
    uint32_t cb_mask;         /* bit 0 the uniform block, 1 push constants,
                               * 2 SpvAirSampling */
    uint32_t cb_bytes[2];
    uint32_t target_mask;     /* fragment: colours written */
    /* vertex: the vertices each primitive becomes, and what they make up:
     * 1 points, 2 lines, 3 triangles, one after another */
    uint32_t out_verts, out_prim;
} SpvAirResult;

/* flags */
#define SPV_AIR_IOS    1 /* for iOS and tvOS, not macOS */
#define SPV_AIR_POINTS 2 /* no geometry shader; a vertex is a point, drawn as
                          * a square by six runs of the vertex shader, which
                          * is given the corner's number, 0 to 3 in a strip's
                          * order, as gl_VertexIndex */

/* Both borrow the words for the call and return 1 when a library was made.
 * gs NULL: none. A vertex shader with neither a geometry shader nor POINTS
 * is run once a vertex, and has the number of that. */
int spv_to_air_vertex(const uint32_t *vs, size_t num_vs, const uint32_t *gs,
                      size_t num_gs, unsigned flags, SpvAirResult *out);
int spv_to_air_fragment(const uint32_t *words, size_t num_words,
                        unsigned flags, SpvAirResult *out);

/* What the words are, without translating them: a geometry shader's
 * vertices for each primitive that goes in and comes out, and a vertex
 * shader's attributes */
int spv_air_inputs(const uint32_t *words, size_t num_words, uint32_t *mask,
                   uint32_t *int_mask);
int spv_air_geometry(const uint32_t *words, size_t num_words, unsigned *in,
                     unsigned *out_verts, unsigned *out_prim);

#endif
