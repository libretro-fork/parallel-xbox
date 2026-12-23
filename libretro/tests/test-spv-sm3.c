/* SPIR-V to Direct3D 9 shader model 3 (hw/xbox/nv2a/pgraph/d3d/spv-sm3.c):
 * shaders with answers known here, through the core's compiler, the
 * translator and a run of the device's instructions on the CPU
 * (sm3-run.h). Each is run as the device gets it and as the walk first
 * wrote it (SPV_SM3_PLAIN); both must give the answer. What the generators'
 * own shaders compute is libretro/tests/seedshaders.c's.
 *
 *   test-spv-sm3 [-v]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hw/xbox/nv2a/pgraph/d3d/spv-sm3.h"
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "sm3-run.h"

/* the block every case declares, as std140 lays it out */
typedef struct Block {
    float a[4], b[4];
    uint32_t n[4];
    float m[4][4]; /* columns */
    float arr[8][4];
} Block;

#define BLOCK \
    "layout(binding = 0, std140) uniform U {\n" \
    "  vec4 a; vec4 b; uvec4 n; mat4 m; vec4 arr[8];\n" \
    "};\n"
#define FRAG "#version 450\n" BLOCK \
    "layout(location = 0) out vec4 color;\n"

typedef struct Case {
    const char *name;
    int vertex;
    const char *src;
    /* the colour, or for a vertex case the position before the device's
     * own changes; returns whether the pixel is kept */
    bool (*want)(const Block *u, float out[4]);
} Case;

static float dot3(const float *x, const float *y)
{
    return x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
}

static bool w_vector(const Block *u, float o[4])
{
    o[0] = dot3(u->a, u->b);
    o[1] = sqrtf(u->a[0] * u->a[0] + u->a[1] * u->a[1]);
    o[2] = u->a[1] * u->b[2] - u->a[2] * u->b[1];
    o[3] = u->b[1] / sqrtf(dot3(u->b, u->b));
    return true;
}

static bool w_round(const Block *u, float o[4])
{
    o[0] = floorf(u->a[0]);
    o[1] = ceilf(u->a[1]);
    o[2] = truncf(u->a[2]);
    o[3] = u->a[3] - floorf(u->a[3]);
    return true;
}

static bool w_round2(const Block *u, float o[4])
{
    o[0] = truncf(u->b[0]);
    o[1] = floorf(u->b[1]);
    o[2] = ceilf(u->b[2]);
    o[3] = fabsf(u->b[3]);
    return true;
}

static bool w_power(const Block *u, float o[4])
{
    o[0] = sqrtf(fabsf(u->a[0]));
    o[1] = 1.0f / sqrtf(fabsf(u->a[1]) + 1.0f);
    o[2] = powf(fabsf(u->a[2]) + 0.5f, 1.5f);
    o[3] = exp2f(u->a[3]) + log2f(fabsf(u->b[0]) + 1.0f);
    return true;
}

static float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

static bool w_range(const Block *u, float o[4])
{
    o[0] = fminf(u->a[0], u->b[0]) + fmaxf(u->a[1], u->b[1]);
    o[1] = clampf(u->a[2], -0.5f, 0.5f);
    o[2] = u->a[0] + (u->b[0] - u->a[0]) * 0.25f;
    o[3] = u->a[3] >= u->b[3] ? 1.0f : 0.0f; /* step(b.w, a.w) */
    return true;
}

static bool w_compare(const Block *u, float o[4])
{
    o[0] = u->a[0] < u->b[0] ? 1.0f : 2.0f;
    o[1] = u->a[1] >= u->b[1] ? 3.0f : 4.0f;
    o[2] = u->a[2] == u->a[2] && u->a[0] != u->b[0] ? 5.0f : 6.0f;
    o[3] = (u->a[3] > 0.0f || u->b[3] > 0.0f) && !(u->a[0] > 100.0f)
               ? 7.0f : 8.0f;
    return true;
}

static bool w_bits(const Block *u, float o[4])
{
    o[0] = (float)((u->n[0] >> 2) & 3u);
    o[1] = (float)(u->n[1] & 0xf0u);
    o[2] = (float)(u->n[2] / 3u) + (float)(u->n[2] % 3u) * 100.0f;
    o[3] = (float)((u->n[3] << 3) + (u->n[0] & 1u));
    return true;
}

static bool w_loop(const Block *u, float o[4])
{
    float s = 0.0f, t = 0.0f;
    int i;

    for (i = 0; i < 8; i++) {
        if (i == (int)u->n[0]) {
            continue;
        }
        if (i > (int)u->n[1]) {
            break;
        }
        s += u->arr[i][0];
        t += 1.0f;
    }
    o[0] = s;
    o[1] = t;
    o[2] = (float)i;
    o[3] = 1.0f;
    return true;
}

static float pick(const Block *u, int k)
{
    int i;

    if (k == 0) {
        return u->a[0];
    }
    for (i = 0; i < 8; i++) {
        if (u->arr[i][1] > u->b[0]) {
            return u->arr[i][1] + (float)i;
        }
    }
    if (k == 1) {
        return u->a[1];
    }
    return -1.0f;
}

static bool w_calls(const Block *u, float o[4])
{
    o[0] = pick(u, 0);
    o[1] = pick(u, 1);
    o[2] = pick(u, (int)u->n[0]);
    o[3] = pick(u, 2) + pick(u, 1);
    return true;
}

static bool w_switch(const Block *u, float o[4])
{
    unsigned k;

    for (k = 0; k < 4; k++) {
        switch (u->n[k]) {
        case 0: o[k] = u->a[k]; break;
        case 1:
        case 2: o[k] = u->b[k]; break;
        case 5: o[k] = 9.0f; break;
        default: o[k] = -u->a[k]; break;
        }
    }
    return true;
}

static bool w_array(const Block *u, float o[4])
{
    float t[4];

    t[0] = u->a[0];
    t[1] = u->a[1];
    t[2] = u->b[0];
    t[3] = u->b[1];
    t[u->n[0] & 3] = 42.0f;
    o[0] = t[u->n[1] & 3];
    o[1] = t[0] + t[1] + t[2] + t[3];
    o[2] = u->arr[u->n[2] & 7][2];
    o[3] = u->a[u->n[3] & 3];
    return true;
}

static bool w_matrix(const Block *u, float o[4])
{
    float mv[4], vm[4];
    int i, j;

    for (i = 0; i < 4; i++) {
        mv[i] = vm[i] = 0.0f;
        for (j = 0; j < 4; j++) {
            mv[i] += u->m[j][i] * u->a[j];
            vm[i] += u->m[i][j] * u->a[j];
        }
    }
    o[0] = mv[0] + vm[1];
    o[1] = mv[1];
    o[2] = vm[2];
    o[3] = mv[3] - vm[3];
    return true;
}

static bool w_discard(const Block *u, float o[4])
{
    o[0] = u->a[0];
    o[1] = u->a[1];
    o[2] = 0.0f;
    o[3] = 1.0f;
    return !(u->a[0] > u->b[0]);
}

static bool w_trig(const Block *u, float o[4])
{
    o[0] = sinf(u->a[0]);
    o[1] = cosf(u->a[1]);
    o[2] = sinf(u->b[0]) * cosf(u->b[0]);
    o[3] = 1.0f;
    return true;
}

static bool w_texture(const Block *u, float o[4])
{
    int i;

    /* sm3-run.h's texture, sampler 1 */
    for (i = 0; i < 4; i++) {
        o[i] = 0.5f + 0.5f * sinf(u->a[0] * 3.1f + u->a[1] * 5.3f + 1.9f +
                                  (float)i);
    }
    return true;
}

static bool w_swizzle(const Block *u, float o[4])
{
    float v[4] = { u->a[3], u->a[2], u->a[1], u->a[0] };

    v[1] = u->b[0];
    v[2] += v[0];
    o[0] = v[2];
    o[1] = v[1] * v[3];
    o[2] = v[0] - u->b[2];
    o[3] = v[3];
    return true;
}

static bool w_vertex(const Block *u, float o[4])
{
    const float *p = u->arr[u->n[0] & 7];

    o[0] = u->a[0] + p[0];
    o[1] = u->a[1] + p[1];
    o[2] = u->a[2] * 0.5f;
    o[3] = fabsf(u->a[3]) + 1.0f;
    return true;
}

static const Case cases[] = {
    { "vector", 0, FRAG "void main() {\n"
      "  color = vec4(dot(a.xyz, b.xyz), length(a.xy),\n"
      "               cross(a.xyz, b.xyz).x, normalize(b.xyz).y);\n}\n",
      w_vector },
    { "round", 0, FRAG "void main() {\n"
      "  color = vec4(floor(a.x), ceil(a.y), trunc(a.z), fract(a.w));\n}\n",
      w_round },
    { "round2", 0, FRAG "void main() {\n"
      "  color = vec4(trunc(b.x), floor(b.y), ceil(b.z), abs(b.w));\n}\n",
      w_round2 },
    { "power", 0, FRAG "void main() {\n"
      "  color = vec4(sqrt(abs(a.x)), inversesqrt(abs(a.y) + 1.0),\n"
      "               pow(abs(a.z) + 0.5, 1.5),\n"
      "               exp2(a.w) + log2(abs(b.x) + 1.0));\n}\n", w_power },
    { "range", 0, FRAG "void main() {\n"
      "  color = vec4(min(a.x, b.x) + max(a.y, b.y), clamp(a.z, -0.5, 0.5),\n"
      "               mix(a.x, b.x, 0.25), step(b.w, a.w));\n}\n", w_range },
    { "compare", 0, FRAG "void main() {\n"
      "  color.x = a.x < b.x ? 1.0 : 2.0;\n"
      "  color.y = a.y >= b.y ? 3.0 : 4.0;\n"
      "  color.z = (a.z == a.z && a.x != b.x) ? 5.0 : 6.0;\n"
      "  bool e = (a.w > 0.0 || b.w > 0.0) && !(a.x > 100.0);\n"
      "  if (e) { color.w = 7.0; } else { color.w = 8.0; }\n}\n",
      w_compare },
    { "bits", 0, FRAG "void main() {\n"
      "  color = vec4(float((n.x >> 2u) & 3u), float(n.y & 0xf0u),\n"
      "               float(n.z / 3u) + float(n.z % 3u) * 100.0,\n"
      "               float((n.w << 3u) + (n.x & 1u)));\n}\n", w_bits },
    { "loop", 0, FRAG "void main() {\n"
      "  float s = 0.0, t = 0.0;\n  int i;\n"
      "  for (i = 0; i < 8; i++) {\n"
      "    if (i == int(n.x)) { continue; }\n"
      "    if (i > int(n.y)) { break; }\n"
      "    s += arr[i].x;\n    t += 1.0;\n  }\n"
      "  color = vec4(s, t, float(i), 1.0);\n}\n", w_loop },
    { "calls", 0, FRAG
      "float pick(int k) {\n"
      "  if (k == 0) { return a.x; }\n"
      "  for (int i = 0; i < 8; i++) {\n"
      "    if (arr[i].y > b.x) { return arr[i].y + float(i); }\n"
      "  }\n"
      "  if (k == 1) { return a.y; }\n"
      "  return -1.0;\n}\n"
      "void main() {\n"
      "  color = vec4(pick(0), pick(1), pick(int(n.x)), pick(2) + pick(1));\n"
      "}\n", w_calls },
    { "switch", 0, FRAG
      "float sel(uint k, float x, float y) {\n"
      "  float r;\n"
      "  switch (int(k)) {\n"
      "  case 0: r = x; break;\n"
      "  case 1:\n  case 2: r = y; break;\n"
      "  case 5: r = 9.0; break;\n"
      "  default: r = -x; break;\n  }\n"
      "  return r;\n}\n"
      "void main() {\n"
      "  color = vec4(sel(n.x, a.x, b.x), sel(n.y, a.y, b.y),\n"
      "               sel(n.z, a.z, b.z), sel(n.w, a.w, b.w));\n}\n",
      w_switch },
    { "array", 0, FRAG "void main() {\n"
      "  float t[4] = float[4](a.x, a.y, b.x, b.y);\n"
      "  t[int(n.x & 3u)] = 42.0;\n"
      "  color = vec4(t[int(n.y & 3u)], t[0] + t[1] + t[2] + t[3],\n"
      "               arr[int(n.z & 7u)].z, a[int(n.w & 3u)]);\n}\n",
      w_array },
    { "matrix", 0, FRAG "void main() {\n"
      "  vec4 mv = m * a;\n  vec4 vm = a * m;\n"
      "  color = vec4(mv.x + vm.y, mv.y, vm.z, mv.w - vm.w);\n}\n",
      w_matrix },
    { "discard", 0, FRAG "void main() {\n"
      "  if (a.x > b.x) { discard; }\n"
      "  color = vec4(a.xy, 0.0, 1.0);\n}\n", w_discard },
    { "trig", 0, FRAG "void main() {\n"
      "  color = vec4(sin(a.x), cos(a.y), sin(b.x) * cos(b.x), 1.0);\n}\n",
      w_trig },
    { "texture", 0, FRAG
      "layout(binding = 1) uniform sampler2D tex;\n"
      "void main() {\n  color = texture(tex, a.xy);\n}\n", w_texture },
    { "swizzle", 0, FRAG "void main() {\n"
      "  vec4 v = a.wzyx;\n  v.y = b.x;\n  v.z += v.x;\n"
      "  color = vec4(v.z, v.y * v.w, v.x - b.z, v.w);\n}\n", w_swizzle },
    { "vertex", 1, "#version 450\n" BLOCK
      "layout(location = 0) in vec4 pos;\n"
      "layout(location = 3) out vec4 vary;\n"
      "void main() {\n"
      "  vec4 p = arr[int(n.x & 7u)];\n"
      "  gl_Position = vec4(a.xy + p.xy, a.z * 0.5, abs(a.w) + 1.0);\n"
      "  vary = pos.zyxw + b;\n}\n", w_vertex },
};

static uint32_t seed = 0x2468;
static uint32_t rnd(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static float rndf(void)
{
    return (float)(rnd() % 4001) / 500.0f - 4.0f;
}

static void fill(Block *u, unsigned round)
{
    unsigned i, k;

    for (k = 0; k < 4; k++) {
        u->a[k] = rndf();
        u->b[k] = rndf();
        u->n[k] = round == 0 ? k : rnd() % 9;
        for (i = 0; i < 4; i++) {
            u->m[k][i] = rndf();
        }
    }
    for (i = 0; i < 8; i++) {
        for (k = 0; k < 4; k++) {
            u->arr[i][k] = rndf();
        }
    }
    if (round == 1) {
        /* whole numbers and equal ones: where rounding and tests turn */
        u->a[0] = 2.0f;
        u->a[1] = -3.0f;
        u->a[2] = -0.0f;
        u->b[0] = 2.0f;
        u->b[1] = -3.0f;
        u->b[2] = 5.0f;
    }
}

static void load(Sm3Machine *m, const SpvSm3Result *t, const Block *u)
{
    const uint32_t *raw = (const uint32_t *)u;
    unsigned r, k;

    memset(m->c, 0, sizeof(m->c));
    for (r = 0; r < t->cb_bytes / 16 && r < sizeof(Block) / 16; r++) {
        if (t->cb_map[r] == 0xffff) {
            continue;
        }
        for (k = 0; k < 4; k++) {
            if (t->cb_int[r * 4 + k]) {
                m->c[t->cb_map[r]][k] = (float)raw[r * 4 + k];
            } else {
                memcpy(&m->c[t->cb_map[r]][k], &raw[r * 4 + k], 4);
            }
        }
    }
    if (t->halfpixel_reg >= 0) {
        m->c[t->halfpixel_reg][0] = -1.0f / 640.0f;
        m->c[t->halfpixel_reg][1] = 1.0f / 480.0f;
    }
    memset(m->v, 0, sizeof(m->v));
    m->v[0][0] = 1.0f;
    m->v[0][1] = 2.0f;
    m->v[0][2] = 3.0f;
    m->v[0][3] = 4.0f;
    memset(m->o, 0, sizeof(m->o));
    memset(m->color, 0, sizeof(m->color));
    m->vpos[0] = m->vpos[1] = 0;
    m->vface = 1.0f;
    m->a0 = 0;
}

static bool close_to(float got, float want)
{
    float big = fabsf(want) > 1.0f ? fabsf(want) : 1.0f;

    return fabsf(got - want) <= 2e-4f * big;
}

int main(int argc, char **argv)
{
    static Sm3Machine m;
    bool verbose = argc > 1 && !strcmp(argv[1], "-v");
    unsigned i, fails = 0, flags, round, k;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const Case *cs = &cases[i];
        GlslcOptions opts = { .spirv_1_6 = true };
        GlslcResult r;

        if (!glslc_compile(cs->vertex ? GLSLC_STAGE_VERTEX
                                      : GLSLC_STAGE_FRAGMENT,
                           cs->src, &opts, &r)) {
            printf("FAIL %s: line %d: %s\n", cs->name, r.error_line, r.error);
            fails++;
            continue;
        }
        for (flags = 0; flags < 2; flags++) {
            SpvSm3Result t;
            bool ok = true;

            if (!spv_to_sm3_flags(r.words, r.num_words, &t,
                                  flags ? SPV_SM3_PLAIN : 0)) {
                printf("FAIL %s%s: %s\n", cs->name, flags ? " (plain)" : "",
                       t.error);
                fails++;
                continue;
            }
            for (round = 0; round < 40 && ok; round++) {
                Block u;
                float want[4], got[4];
                bool keep;

                fill(&u, round);
                keep = cs->want(&u, want);
                load(&m, &t, &u);
                if (!sm3_run(&m, t.tokens, t.num_tokens)) {
                    printf("FAIL %s%s: a stream the test cannot run\n",
                           cs->name, flags ? " (plain)" : "");
                    ok = false;
                    break;
                }
                if (cs->vertex) {
                    /* y up and half a pixel back, as the device has it */
                    memcpy(got, m.o[0], sizeof(got));
                    want[1] = -want[1];
                    want[0] += -1.0f / 640.0f * want[3];
                    want[1] += 1.0f / 480.0f * want[3];
                    /* location 3: TEXCOORD3 at o1 */
                    ok = close_to(m.o[1][0], 3.0f + u.b[0]) &&
                         close_to(m.o[1][1], 2.0f + u.b[1]) &&
                         close_to(m.o[1][2], 1.0f + u.b[2]) &&
                         close_to(m.o[1][3], 4.0f + u.b[3]);
                    if (!ok) {
                        printf("FAIL %s%s: the varying\n", cs->name,
                               flags ? " (plain)" : "");
                    }
                } else {
                    memcpy(got, m.color, sizeof(got));
                    if (keep != !m.killed) {
                        printf("FAIL %s%s: round %u: kept %d, expected %d\n",
                               cs->name, flags ? " (plain)" : "", round,
                               !m.killed, keep);
                        ok = false;
                    }
                    if (!keep) {
                        continue;
                    }
                }
                for (k = 0; k < 4 && ok; k++) {
                    if (!close_to(got[k], want[k])) {
                        printf("FAIL %s%s: round %u: component %u is %g, "
                               "expected %g\n", cs->name,
                               flags ? " (plain)" : "", round, k, got[k],
                               want[k]);
                        ok = false;
                    }
                }
            }
            if (verbose && ok) {
                printf("%s%s: %u instructions, %u registers\n", cs->name,
                       flags ? " (plain)" : "", t.instructions, t.temps);
            }
            fails += !ok;
            spv_sm3_free(&t);
        }
        free(r.words);
    }
    printf("spv-sm3: %u cases, %u failed\n",
           (unsigned)(sizeof(cases) / sizeof(cases[0])), fails);
    return fails ? 1 : 0;
}
