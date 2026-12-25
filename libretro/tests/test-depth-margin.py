# SPDX-License-Identifier: GPL-2.0-or-later
"""The shaders' depth is never in front of the rasterizer's, and says so.

    python3 test-depth-margin.py <checkout> [cc [flags...]]

A GPU that knows it leaves hidden pixels unshaded. What is run:
 - depth-margin.h over random triangles, each depth worked out as the shaders
   do and as a rasterizer does, with its own rounding and vertices snapped to
   its own grid: with the game's offset either way, 16 and 24 bits, 1x to
   20x. The same without the margin has to fail;
 - which pixel shader states may say it (psh.h);
 - gl_FragDepth's layout through glslc, then to Direct3D 11 and 12.
"""
from pathlib import Path
import subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2:] or ['cc']
glsl = root / 'hw/xbox/nv2a/pgraph'

def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]

psh = (glsl / 'glsl/psh.h').read_text(encoding='utf-8')
behind = function(psh, 'static inline bool pgraph_psh_depth_behind(')
formats = psh[psh.index('enum PshDepthFormat {'):]
formats = formats[:formats.index('};') + 2]

MARGIN = r'''
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "hw/xbox/nv2a/nv2a_regs.h"
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define PS_TEXTUREMODES_DOT_ZW 0x0a
FORMATS
typedef struct { bool z_perspective, depth_clipping; int depth_format;
                 uint32_t shader_stage_program; } PshState;
BEHIND
typedef struct { uint32_t raster, bias, factor;
                 struct { unsigned zeta_format; } surface_shape; } PGRAPHState;
static uint32_t pgraph_reg_r(PGRAPHState *pg, unsigned reg)
{
    return reg == NV_PGRAPH_SETUPRASTER ? pg->raster :
           reg == NV_PGRAPH_ZOFFSETBIAS ? pg->bias : pg->factor;
}
#include "hw/xbox/nv2a/pgraph/depth-margin.h"

static uint32_t seed = 1;
static double rnd(void)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed / 4294967296.0;
}
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

/* triangles whose shader depth is in front of the rasterizer's somewhere */
static unsigned run(bool z16, bool margin, unsigned *pixels)
{
    unsigned n, bad = 0;
    double full = z16 ? 65535.0 : 16777215.0;

    for (n = 0; n < 100000; n++) {
        PGRAPHState pg = { 0 };
        float c, s, bias = 0, factor = 0, x[3], y[3], z[3], hx[3], hy[3];
        double scale = 1 + (int)(rnd() * 20), det, dzx, dzy, slope, hdet, a, b;
        unsigned i, j, spread = (unsigned)(rnd() * 24);
        bool in_front = false;

        pg.surface_shape.zeta_format = z16 ?
            NV097_SET_SURFACE_FORMAT_ZETA_Z16 :
            NV097_SET_SURFACE_FORMAT_ZETA_Z24S8;
        if (n % 3) {
            bias = (float)((rnd() - 0.7) * (n % 3 == 1 ? 8 : 4000));
            factor = (float)((rnd() - 0.7) * 6);
            pg.raster = NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE;
            memcpy(&pg.bias, &bias, 4);
            memcpy(&pg.factor, &factor, 4);
        }
        z[0] = (float)(rnd() * full);
        for (i = 0; i < 3; i++) {
            /* the console's grid, and the device's at its own scale */
            x[i] = (float)(floor(rnd() * 640 * 16) / 16);
            y[i] = (float)(floor(rnd() * 480 * 16) / 16);
            z[i] = (float)MIN(MAX(z[0] + (rnd() - 0.5) *
                              ldexp(full, -(int)spread), 0), full);
            hx[i] = (float)(floor((x[i] * scale + (rnd() - 0.5) / 256) * 256 +
                                  0.5) / 256);
            hy[i] = (float)(floor((y[i] * scale + (rnd() - 0.5) / 256) * 256 +
                                  0.5) / 256);
        }
        det = (double)(x[1] - x[0]) * (y[2] - y[0]) -
              (double)(x[2] - x[0]) * (y[1] - y[0]);
        hdet = (double)(hx[1] - hx[0]) * (hy[2] - hy[0]) -
               (double)(hx[2] - hx[0]) * (hy[1] - hy[0]);
        if (fabs(det) < 0.5 || hdet == 0) {
            continue;
        }
        dzx = ((double)(z[1] - z[0]) * (y[2] - y[0]) -
               (double)(z[2] - z[0]) * (y[1] - y[0])) / det;
        dzy = ((double)(z[2] - z[0]) * (x[1] - x[0]) -
               (double)(z[1] - z[0]) * (x[2] - x[0])) / det;
        slope = MAX(fabs(dzx), fabs(dzy));
        pgraph_depth_margin(&pg, false, &c, &s);
        if (!margin) {
            c = s = 0;
        }
        for (j = 0; j < 4; j++) {
            /* a pixel's centre inside */
            double u = rnd(), v = rnd(), px, py, z0, z1, z2, raster, hzx, hzy;
            float bc0, bc1, bc2, gx, gy, value;

            if (u + v > 1) { u = 1 - u; v = 1 - v; }
            px = floor(hx[0] + u * (hx[1] - hx[0]) + v * (hx[2] - hx[0])) + 0.5;
            py = floor(hy[0] + u * (hy[1] - hy[0]) + v * (hy[2] - hy[0])) + 0.5;
            a = ((px - hx[0]) * (hy[2] - hy[0]) -
                 (hx[2] - hx[0]) * (py - hy[0])) / hdet;
            b = ((double)(hx[1] - hx[0]) * (py - hy[0]) -
                 (px - hx[0]) * (hy[1] - hy[0])) / hdet;
            if (a < 0 || b < 0 || a + b > 1) {
                continue;
            }
            ++*pixels;
            /* the shaders': psh.c */
            gx = (float)(px / scale); gy = (float)(py / scale);
#define AREA(i, k) ((x[i] - gx) * (y[k] - gy) - (x[k] - gx) * (y[i] - gy))
            bc0 = AREA(1, 2); bc1 = AREA(2, 0); bc2 = AREA(0, 1);
            {
                float inv = 1.0f / (bc0 + bc1 + bc2);

                bc1 *= inv; bc2 *= inv;
            }
            value = z[0] + (bc1 * (z[1] - z[0]) + bc2 * (z[2] - z[0]));
            value += bias;
            value += (float)(factor * slope);
            if (value < 0 || value > full) {
                continue; /* clipped */
            }
            /* a rasterizer's: a plane of rounded depths, biased */
            z0 = (float)(z[0] / full); z1 = (float)(z[1] / full);
            z2 = (float)(z[2] / full);
            hzx = ((z1 - z0) * (hy[2] - hy[0]) -
                   (z2 - z0) * (hy[1] - hy[0])) / hdet;
            hzy = ((z2 - z0) * (hx[1] - hx[0]) -
                   (z1 - z0) * (hx[2] - hx[0])) / hdet;
            raster = z0 + a * (z1 - z0) + b * (z2 - z0) +
                     (rnd() - 0.5) / 8388608.0;
            raster += c / (z16 ? 65536.0 : 16777216.0) +
                      s * MAX(fabs(hzx), fabs(hzy));
            in_front |= floorf(value) / full < raster;
        }
        bad += in_front;
    }
    return bad;
}

int main(void)
{
    PshState s = { .depth_clipping = true, .depth_format = DEPTH_FORMAT_D24 };
    unsigned i, pixels = 0, bad;

    for (i = 0; i < 2; i++) {
        bad = run(i, true, &pixels);
        printf("%s bits: %u in front\n", i ? "16" : "24", bad);
        CHECK(bad == 0);
        bad = run(i, false, &pixels);
        printf("   without the margin: %u\n", bad);
        CHECK(bad > 1000);
    }
    CHECK(pixels > 200000);
    CHECK(pgraph_psh_depth_behind(&s));
    s.depth_format = DEPTH_FORMAT_D16 | DEPTH_FORMAT_UI_CLAMP;
    CHECK(pgraph_psh_depth_behind(&s));
#define NOT(change) do { PshState t = s; change; CHECK(!pgraph_psh_depth_behind(&t)); } while (0)
    NOT(t.z_perspective = true);
    NOT(t.depth_clipping = false);
    NOT(t.depth_format = DEPTH_FORMAT_F24);
    NOT(t.depth_format = DEPTH_FORMAT_F16);
    NOT(t.depth_format |= DEPTH_FORMAT_NO_BIAS);
    NOT(t.shader_stage_program = 0x0a << 10);
    NOT(t.shader_stage_program = 0x0a << 15);
    return 0;
}
'''

LAYOUT = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-dxbc.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-dxil.h"
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int has(const void *p, size_t n, const char *what)
{
    size_t i, w = strlen(what) + 1;

    for (i = 0; i + w <= n; i++) {
        if (!memcmp((const char *)p + i, what, w)) {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    int said;

    for (said = 0; said < 2; said++) {
        char src[600];
        GlslcResult r;
        SpvDxbcResult b;
        SpvDxilResult l;
        size_t i;
        int replacing = 0, greater = 0;

        snprintf(src, sizeof(src), "#version 450\n%s"
                 "layout(location = 0) out vec4 fragColor;\n"
                 "void main() { fragColor = vec4(1.0);\n"
                 "gl_FragDepth = gl_FragCoord.x * 0.001;\n"
                 "gl_FragDepth = max(gl_FragDepth, gl_FragCoord.z); }\n",
                 said ? "layout(depth_greater) out float gl_FragDepth;\n" : "");
        CHECK(glslc_compile(GLSLC_STAGE_FRAGMENT, src, NULL, &r));
        for (i = 5; i < r.num_words; i += r.words[i] >> 16) {
            if ((r.words[i] & 0xffff) == 16) { /* OpExecutionMode */
                replacing += r.words[i + 2] == 12;
                greater += r.words[i + 2] == 14;
            }
        }
        CHECK(replacing == 1 && greater == said);
        CHECK(spv_to_dxbc(r.words, r.num_words, &b));
        CHECK(spv_to_dxil(r.words, r.num_words, &l));
        CHECK(has(b.bytes, b.size, "SV_DepthGreaterEqual") == said);
        CHECK(has(b.bytes, b.size, "SV_Depth") == !said);
        CHECK(has(l.bytes, l.size, "SV_DepthGreaterEqual") == said);
        CHECK(has(l.bytes, l.size, "SV_Depth") == !said);
        free(b.bytes);
        free(l.bytes);
        glslc_result_free_words(&r);
        free(r.uniforms.members);
        free(r.push_constants.members);
    }
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix='depth-margin-') as directory:
    d = Path(directory)
    (d / 'margin.c').write_text(
        MARGIN.replace('FORMATS', formats).replace('BEHIND', behind)
              .replace('#define MAX(', '#define MIN(a, b) ((a) < (b) ? (a) : (b))\n#define MAX(', 1))
    (d / 'layout.c').write_text(LAYOUT)
    base = cc + ['-O2', '-g', '-Wall', '-I', str(root), '-I',
                 str(root / 'include'), '-isystem',
                 str(root / 'deps/spirv-headers/include')]
    subprocess.run(base + [str(d / 'margin.c'), '-lm', '-o',
                           str(d / 'margin')], check=True)
    subprocess.run([str(d / 'margin')], check=True)
    subprocess.run(base + [str(d / 'layout.c'), str(glsl / 'spv/glslc.c'),
                           str(glsl / 'spv/glslc_lex.c'),
                           str(glsl / 'd3d/spv-dxbc.c'),
                           str(glsl / 'd3d/spv-dxil.c'), '-lm', '-o',
                           str(d / 'layout')], check=True)
    subprocess.run([str(d / 'layout')], check=True)

# what is drawn in every renderer has the bias, and only Direct3D 9, whose
# shaders have no depth of their own, the game's as it is
for path, what in (('vk/draw.c', 'vkCmdSetDepthBias(cmd, margin, 0.0f, margin_slope)'),
                   ('vk/draw.c', 'out[n++] = VK_DYNAMIC_STATE_DEPTH_BIAS;'),
                   ('vk/shader-object.inc', 'vkCmdSetDepthBiasEnableEXT(r->command_buffer, VK_TRUE)'),
                   ('gl/draw.c', 'glPolygonOffset(margin_slope, margin)'),
                   ('d3d11/draw.c', 'pgraph_depth_margin(pg, false, &margin, &margin_slope)')):
    assert what in (glsl / path).read_text(encoding='utf-8'), (path, what)
print("PASS: no depth is in front of the rasterizer's")
