# SPDX-License-Identifier: LGPL-2.1-or-later
"""SET_TEXTURE_ADDRESS's cylinder wrap: which coordinates it is for, that a
change of it alone gets another shader, and where it moves a coordinate.

python test-cylinder-wrap.py CHECKOUT [CC]
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
glsl = root / 'hw/xbox/nv2a/pgraph/glsl'
geom = (glsl / 'geom.c').read_text()
if 'cylwrap' not in geom:
    print('FAIL: a texture\'s cylinder wrap is not drawn')
    sys.exit(1)
at = geom.index('unsigned pgraph_glsl_cylwrap(')
mask = geom[at:geom.index('\n}\n', at) + 3]
at = geom.index('"float cylwrap(vec2 t, vec2 first)')
shader = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"',
                            geom[at:geom.index(');', at)]))
shader = shader.replace('\\n', '\n')
if 'pgraph_glsl_cylwrap(pg) != state->geom.cylwrap' not in (
        glsl / 'shaders.c').read_text():
    print('FAIL: a change of the wrap alone keeps the last shader')
    sys.exit(1)
if (root / 'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text().count(
        'state->cylwrap') != 3:
    print('FAIL: a SPIR-V emitter that has no wrap takes a state with one')
    sys.exit(1)

code = r'''
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ctz32 __builtin_ctz
#include "hw/xbox/nv2a/nv2a_regs.h"
#include "hw/xbox/nv2a/pgraph/psh_regs.h"
enum { PRIM_TYPE_POINTS = 1, PRIM_TYPE_TRIANGLES = 5 }; /* vsh_regs.h */
typedef struct { uint32_t regs[0x2000 / 4]; unsigned primitive_mode; } PGRAPHState;
#define pgraph_reg_r(pg, r) ((pg)->regs[(r) / 4])
@MASK@
typedef struct { float x, y; } vec2;
#define sign(v) ((float)(((v) > 0) - ((v) < 0)))
#define ceil(v) ceilf(v)
#define abs(v) fabsf(v)
@SHADER@
#undef ceil
#undef abs
#define CHECK(x, text) do { if (!(x)) { \
    puts("FAIL: " text); return 1; } } while (0)
int main(void)
{
    static PGRAPHState pg;
    unsigned i, mode;
    float a, b;

    pg.primitive_mode = PRIM_TYPE_TRIANGLES;
    for (i = 0; i < 4; i++) {
        for (mode = 0; mode < 0x13; mode++) {
            bool looks = mode == 1 || mode == 2 || mode == 6 || mode == 7;

            memset(pg.regs, 0, sizeof(pg.regs));
            pg.regs[NV_PGRAPH_SHADERPROG / 4] = mode << (5 * i);
            pg.regs[NV_PGRAPH_TEXADDRESS0 / 4 + i] = 0x00010101;
            CHECK(pgraph_glsl_cylwrap(&pg) == 0, "wrapped unasked");
            pg.regs[NV_PGRAPH_TEXADDRESS0 / 4 + i] = 0x00010101 | 1 << 4;
            CHECK(pgraph_glsl_cylwrap(&pg) == (looks ? 1u << 2 * i : 0),
                  "u is not wrapped where it is asked for");
            pg.regs[NV_PGRAPH_TEXADDRESS0 / 4 + i] = 0x00010101 | 1 << 12;
            CHECK(pgraph_glsl_cylwrap(&pg) == (looks ? 2u << 2 * i : 0),
                  "v is not wrapped where it is asked for");
            /* a texture that does not repeat has nothing the other way */
            pg.regs[NV_PGRAPH_TEXADDRESS0 / 4 + i] = 0x00010303 | 0x1010;
            CHECK(pgraph_glsl_cylwrap(&pg) == 0, "a clamped texture wraps");
        }
    }
    memset(pg.regs, 0, sizeof(pg.regs));
    pg.regs[NV_PGRAPH_SHADERPROG / 4] = 1 | 1 << 5 | 1 << 10 | 1 << 15;
    for (i = 0; i < 4; i++) {
        pg.regs[NV_PGRAPH_TEXADDRESS0 / 4 + i] = 0x1111;
    }
    CHECK(pgraph_glsl_cylwrap(&pg) == 0xFF, "a stage is left out");
    pg.primitive_mode = PRIM_TYPE_POINTS;
    CHECK(pgraph_glsl_cylwrap(&pg) == 0, "points are wrapped");

    /* across the seam, 0.9 to 0.1 is 0.2 on, not 0.8 back */
    CHECK(fabsf(cylwrap((vec2){ 0.1f, 1 }, (vec2){ 0.9f, 1 }) - 1.1f) < 1e-6f,
          "the seam is not crossed");
    CHECK(fabsf(cylwrap((vec2){ 0.9f, 1 }, (vec2){ 0.1f, 1 }) + 0.1f) < 1e-6f,
          "the seam is not crossed back");
    /* half a texture is the short way already, either way */
    CHECK(cylwrap((vec2){ 0.75f, 1 }, (vec2){ 0.25f, 1 }) == 0.75f &&
          cylwrap((vec2){ 0.25f, 1 }, (vec2){ 0.75f, 1 }) == 0.25f,
          "half a texture is moved");
    /* a divisor of nothing, and what is no number, stay as they are */
    CHECK(cylwrap((vec2){ 3, 0 }, (vec2){ 0, 1 }) == 3 &&
          cylwrap((vec2){ 3, 1 }, (vec2){ 0, 0 }) == 3 &&
          isnan(cylwrap((vec2){ NAN, 1 }, (vec2){ 0, 1 })),
          "a coordinate with no quotient is moved");
    for (a = -3; a <= 3; a += 0.0625f) {
        for (b = -3; b <= 3; b += 0.0625f) {
            for (i = 1; i <= 4; i++) {
                float q = (float)i, r = cylwrap((vec2){ a * q, q }, (vec2){ b, 1 }) / q;

                CHECK(fabsf(r - b) <= 0.5001f, "not the short way round");
                CHECK(fabsf(r - a - roundf(r - a)) < 1e-4f,
                      "moved by a part of a texture");
            }
        }
    }
    puts("PASS: cylinder wrap goes the short way round");
    return 0;
}
'''.replace('@MASK@', mask).replace('@SHADER@', shader)
with tempfile.TemporaryDirectory(prefix='cylinder-wrap-') as d:
    test, exe = Path(d) / 'test.c', Path(d) / 'test.exe'
    test.write_text(code)
    subprocess.run([cc, '-O1', '-std=gnu99', '-Wall', '-I' + str(root),
                    str(test), '-lm', '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
