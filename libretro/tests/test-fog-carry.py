# SPDX-License-Identifier: LGPL-2.1-or-later
"""A vertex program that writes no fog takes the fog of the vertices before
it, by a bias on fogParam.x.

python test-fog-carry.py CHECKOUT [CC]
"""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
pgraph = root / 'hw/xbox/nv2a/pgraph'
if not (pgraph / 'fog-carry.c').exists():
    print('FAIL: a program that writes no fog is drawn at distance 0')
    sys.exit(1)
method = (pgraph / 'pgraph.c').read_text()
method = method[method.index('DEF_METHOD(NV097, SET_BEGIN_END)'):]
method = method[:method.index('\n}\n')]
if not (0 < method.find('pgraph_fog_carry_end(d)') < method.find('ops.draw_end') and
        0 < method.find('pgraph_fog_carry_begin(pg)') < method.find('ops.draw_begin')):
    print('FAIL: the fog is not kept and set around each draw')
    sys.exit(1)

STUB = r'''
#pragma once
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ctz32 __builtin_ctz
#include "hw/xbox/nv2a/nv2a_regs.h"
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define VSH_TOKEN_SIZE 4
typedef uint64_t hwaddr;
typedef struct VertexAttribute {
    bool dma_select; hwaddr offset; unsigned inline_array_offset;
    float inline_value[4]; unsigned format, size, count; uint32_t stride;
    bool needs_conversion; float *inline_buffer; bool inline_buffer_populated;
} VertexAttribute;
typedef struct PGRAPHState {
    uint32_t regs[0x2000 / 4];
    uint32_t program_data[NV2A_MAX_TRANSFORM_PROGRAM_LENGTH][4];
    uint32_t vsh_constants[NV2A_VERTEXSHADER_CONSTANTS][4];
    VertexAttribute vertex_attributes[NV2A_VERTEXSHADER_ATTRIBUTES];
    hwaddr dma_vertex_a, dma_vertex_b;
    float fog_carry_bias; bool fog_params_dirty;
    unsigned inline_array_length, inline_elements_length, inline_buffer_length;
    unsigned draw_arrays_length;
    int32_t draw_arrays_start[8], draw_arrays_count[8];
    uint32_t inline_array[64], inline_elements[64];
} PGRAPHState;
typedef struct NV2AState { PGRAPHState pgraph; } NV2AState;
static inline uint32_t pgraph_reg_r(PGRAPHState *pg, unsigned r)
{ return pg->regs[r / 4]; }
static inline uint32_t *pgraph_inline_array_data(PGRAPHState *pg)
{ return pg->inline_array; }
static inline unsigned pgraph_inline_attr_size(const VertexAttribute *a)
{ return (a->size * a->count + 3) & ~3u; }
void pgraph_update_inline_value(VertexAttribute *attr, const uint8_t *data);
void *nv_dma_map(NV2AState *d, hwaddr address, hwaddr *len);
'''
code = r'''
#include "hw/xbox/nv2a/nv2a_int.h"
#include "hw/xbox/nv2a/pgraph/fog-carry.h"
static float vertices[64][4];
void *nv_dma_map(NV2AState *d, hwaddr address, hwaddr *len)
{ (void)d; (void)address; *len = sizeof(vertices); return vertices; }
void pgraph_update_inline_value(VertexAttribute *a, const uint8_t *data)
{
    static const float none[4] = { 0, 0, 0, 1 };
    memcpy(a->inline_value, none, 16);
    memcpy(a->inline_value, data, a->size * a->count);
}
#define CHECK(x, text) do { if (!(x)) { \
    puts("FAIL: " text); return 1; } } while (0)
static NV2AState d;
static PGRAPHState *pg = &d.pgraph;
static float param_y;
/* MOV of v0.xxxx * 1: to oFog.x, or to oD0 alone */
static void program(int fog)
{
    memset(pg->program_data, 0, sizeof(pg->program_data));
    pg->program_data[4][1] = 1u << 21;             /* MOV, v0, swizzle x */
    pg->program_data[4][2] = 2u << 26;
    pg->program_data[4][3] = 8u << 12 | 1u << 11 | (fog ? 5u : 3u) << 3 | 1;
    pg->regs[NV_PGRAPH_CSV0_C / 4] = 0;
    SET_MASK(pg->regs[NV_PGRAPH_CSV0_C / 4],
             NV_PGRAPH_CSV0_C_CHEOPS_PROGRAM_START, 4);
}
static void begin(void) { pg->fog_params_dirty = false; pgraph_fog_carry_begin(pg); }
static void range(int start, int count)
{
    pg->draw_arrays_length = 1;
    pg->draw_arrays_start[0] = start; pg->draw_arrays_count[0] = count;
}
static void end(void)
{
    pgraph_fog_carry_end(&d);
    pg->draw_arrays_length = pg->inline_elements_length = 0;
    pg->inline_array_length = pg->inline_buffer_length = 0;
}
/* the factor the shader comes to, of fogParam.x + bias and a distance */
static float factor(unsigned mode, float x, float distance)
{
    float p = distance * param_y;
    float f = (mode & 3) == 0 ? x + p - 1 :
              (mode & 3) == 1 ? x + exp2f(p * 16) - 1.5f :
                                x + exp2f(-p * p * 32) - 1.5f;
    return mode & 4 ? fabsf(f) : f;
}
#define NEAR(a, b) (fabsf((a) - (b)) < 1e-4f)
int main(void)
{
    static const unsigned modes[] = { 0, 1, 3, 4, 5, 7 };
    static float immediate[8][4];
    unsigned i;

    pgraph_fog_carry_reset(pg);
    for (i = 0; i < 64; i++) {
        vertices[i][0] = (float)i;
    }
    param_y = -0.01f;
    memcpy(&pg->regs[NV_PGRAPH_FOGPARAM1 / 4], &param_y, 4);
    SET_MASK(pg->regs[NV_PGRAPH_CSV0_D / 4], NV_PGRAPH_CSV0_D_MODE, 2);
    pg->regs[NV_PGRAPH_CONTROL_3 / 4] = NV_PGRAPH_CONTROL_3_FOGENABLE;
    pg->vertex_attributes[0].count = 4;
    pg->vertex_attributes[0].size = 4;
    pg->vertex_attributes[0].stride = 16;

    /* nothing left yet: as at distance 0 */
    program(1); begin(); range(0, 12); end();
    program(0); begin();
    CHECK(pg->fog_carry_bias == 0 && !pg->fog_params_dirty, "fog out of nothing");
    range(0, 12); end();

    program(1); begin();
    CHECK(pg->fog_carry_bias == 0, "a program's own fog is biased");
    range(20, 12); end();                       /* its last six: 26 to 31 */
    program(0); begin();
    CHECK(NEAR(pg->fog_carry_bias, 28.5f * param_y), "not the last vertices' fog");
    CHECK(pg->fog_params_dirty, "the uniform is not sent");
    range(0, 5); end();
    begin();
    CHECK(NEAR(pg->fog_carry_bias, 28.5f * param_y) && !pg->fog_params_dirty,
          "a draw that writes no fog changes what is carried");
    range(0, 12); end();
    for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        pg->regs[NV_PGRAPH_CONTROL_3 / 4] =
            NV_PGRAPH_CONTROL_3_FOGENABLE | modes[i] << 16;
        begin();
        CHECK(NEAR(factor(modes[i], 1.7f + pg->fog_carry_bias, 0),
                   factor(modes[i], 1.7f, 28.5f)), "a fog mode has another factor");
        range(0, 6); end();
    }
    pg->regs[NV_PGRAPH_CONTROL_3 / 4] = 0;
    begin();
    CHECK(pg->fog_carry_bias == 0 && pg->fog_params_dirty, "biased with fog off");
    range(0, 6); end();
    pg->regs[NV_PGRAPH_CONTROL_3 / 4] = NV_PGRAPH_CONTROL_3_FOGENABLE;

    /* by indices, two of six places new: 2 and 3 for two of 26..31 */
    program(1); begin();
    for (i = 0; i < 6; i++) {
        pg->inline_elements[i] = 40;
    }
    pg->inline_elements_length = 6; end();
    begin(); pg->inline_elements[0] = 2; pg->inline_elements[1] = 3;
    pg->inline_elements_length = 2; end();
    program(0); begin();
    CHECK(NEAR(pg->fog_carry_bias, (4 * 40 + 5) / 6.0f * param_y),
          "a short draw takes every place, or none");
    range(0, 6); end();

    /* vertices in the push buffer, and by the immediate methods */
    program(1); begin();
    for (i = 0; i < 6; i++) {
        float f = 7; memcpy(&pg->inline_array[i * 4], &f, 4);
    }
    pg->inline_array_length = 24; end();
    program(0); begin();
    CHECK(NEAR(pg->fog_carry_bias, 7 * param_y), "an inline array's fog is wrong");
    range(0, 6); end();
    program(1); begin();
    for (i = 0; i < 8; i++) {
        immediate[i][0] = i < 2 ? 1000 : 9;
    }
    pg->vertex_attributes[0].inline_buffer = immediate[0];
    pg->vertex_attributes[0].inline_buffer_populated = true;
    pg->inline_buffer_length = 8; end();
    pg->vertex_attributes[0].inline_buffer_populated = false;
    program(0); begin();
    CHECK(NEAR(pg->fog_carry_bias, 9 * param_y), "immediate vertices' fog is wrong");
    range(0, 6); end();

    /* the fixed function's vertices, which leave the distance they are
     * fogged by, in every mode, skinned or not */
    {
        /* skin, matrices, and what of 4 * first + 40 * second they are */
        static const struct { unsigned skin; float first, second; } skins[] = {
            { 0, 1, 0 }, { 1, 0.25f, 0.75f }, { 2, 0.25f, 0.5f },
        };
        float m0[4][4] = { { 0 } }, m1[4][4] = { { 0 } };
        float plane[4] = { 0, 0, -2, 3 };
        unsigned k;

        for (i = 0; i < 3; i++) {
            m0[i][i] = 1; m1[i][i] = 10;
        }
        memcpy(pg->vsh_constants[NV_IGRAPH_XF_XFCTX_MMAT0], m0, sizeof(m0));
        memcpy(pg->vsh_constants[NV_IGRAPH_XF_XFCTX_MMAT1], m1, sizeof(m1));
        memcpy(pg->vsh_constants[NV_IGRAPH_XF_XFCTX_FOG], plane, sizeof(plane));
        for (i = 0; i < 6; i++) {
            vertices[i][0] = 0; vertices[i][1] = 3;
            vertices[i][2] = 4; vertices[i][3] = 1;
        }
        pg->vertex_attributes[NV2A_VERTEX_ATTR_WEIGHT].inline_value[0] = 0.25f;
        pg->vertex_attributes[NV2A_VERTEX_ATTR_WEIGHT].inline_value[1] = 0.5f;
        pg->vertex_attributes[NV2A_VERTEX_ATTR_SPECULAR].inline_value[3] = 1.5f;
        pg->vertex_attributes[NV2A_VERTEX_ATTR_FOG].inline_value[0] = 21;
        for (k = 0; k < 15; k++) {
            unsigned mode = k % 5;
            float scale = skins[k / 5].first + 10 * skins[k / 5].second;
            float planar = -8 * scale + 3;
            float want = mode == 0 ? 1 : mode == 1 ? 5 * scale :
                         mode == 2 ? planar : mode == 3 ? fabsf(planar) : 21;
            uint32_t *mode_reg = &pg->regs[NV_PGRAPH_CSV0_D / 4];

            SET_MASK(*mode_reg, NV_PGRAPH_CSV0_D_MODE, 0);
            SET_MASK(*mode_reg, NV_PGRAPH_CSV0_D_FOGGENMODE, mode);
            SET_MASK(*mode_reg, NV_PGRAPH_CSV0_D_SKIN, skins[k / 5].skin);
            begin();
            CHECK(pg->fog_carry_bias == 0, "the fixed function's own fog is biased");
            range(0, 6); end();
            SET_MASK(*mode_reg, NV_PGRAPH_CSV0_D_MODE, 2);
            program(0); begin();
            CHECK(NEAR(pg->fog_carry_bias, want * param_y),
                  "not the fixed function's fog");
            range(0, 6); end();
        }
        /* with fog off it leaves what was there */
        SET_MASK(pg->regs[NV_PGRAPH_CSV0_D / 4], NV_PGRAPH_CSV0_D_MODE, 0);
        SET_MASK(pg->regs[NV_PGRAPH_CSV0_D / 4], NV_PGRAPH_CSV0_D_FOGGENMODE, 1);
        pg->regs[NV_PGRAPH_CONTROL_3 / 4] = 0;
        begin(); range(0, 6); end();
        pg->regs[NV_PGRAPH_CONTROL_3 / 4] = NV_PGRAPH_CONTROL_3_FOGENABLE;
        SET_MASK(pg->regs[NV_PGRAPH_CSV0_D / 4], NV_PGRAPH_CSV0_D_MODE, 2);
        begin();
        CHECK(NEAR(pg->fog_carry_bias, 21 * param_y), "vertices without fog leave some");
        range(0, 6); end();
        for (i = 0; i < 12; i++) {
            vertices[i][0] = (float)i;
        }
    }

    /* past the end of memory, and fog that is no number */
    vertices[10][0] = NAN; vertices[11][0] = INFINITY;
    program(1); begin(); range(6, 6); end();     /* 6 7 8 9 NaN inf */
    program(0); begin();
    CHECK(NEAR(pg->fog_carry_bias, 7.5f * param_y), "a NaN is averaged");
    range(0, 6); end();
    program(1); begin(); range(1 << 24, 6); end();
    program(0); begin();
    CHECK(isfinite(pg->fog_carry_bias), "memory past the end is read");
    puts("PASS: the fog of the vertices before is carried");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='fog-carry-') as d:
    d = Path(d)
    (d / 'qemu').mkdir()
    (d / 'qemu/osdep.h').write_text('')
    (d / 'hw/xbox/nv2a').mkdir(parents=True)
    (d / 'hw/xbox/nv2a/nv2a_int.h').write_text(STUB)
    (d / 'test.c').write_text(code)
    lib = root / 'deps/nv2a_vsh_cpu/src'
    exe = d / 'test.exe'
    subprocess.run([cc, '-O1', '-g', '-std=gnu11', '-fno-strict-aliasing', '-Wall'] +
                   sys.argv[3:] + ['-I' + str(d), '-I' + str(root), '-I' + str(lib),
                    str(d / 'test.c'), str(pgraph / 'fog-carry.c')] +
                   [str(p) for p in sorted(lib.glob('*.c'))] +
                   ['-lm', '-o', str(exe)], check=True)
    sys.exit(1 if subprocess.run([str(exe)]).returncode else 0)
