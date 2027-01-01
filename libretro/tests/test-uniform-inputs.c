/* The inputs of the uniforms' values (glsl/uniform-cache.h) are all there is
 * to them: with any bit of the console's GPU changed, a register's or
 * anything else of its state, values that come out otherwise have other
 * inputs. The renderers' stages keep the values of the same inputs.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "hw/xbox/nv2a/pgraph/glsl/uniform-cache.h"
#include <setjmp.h>

static jmp_buf refused;
/* a state the console cannot be in */
void __assert_fail(const char *e, const char *f, unsigned l, const char *n)
{
    (void)e; (void)f; (void)l; (void)n;
    longjmp(refused, 1);
}

typedef struct Outcome {
    UniformInputs in;
    union {
        VshUniformValues vsh;
        PshUniformValues psh;
    } v;
} Outcome;

static VshState vsh_state;
static int vsh_locs[VshUniform__COUNT], psh_locs[PshUniform__COUNT];

/* Values the stage has no place for are no one's */
static void placed(void *values, const UniformInfo *info, const int *locs,
                   size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (locs[i] == -1) {
            memset((char *)values + info[i].val_offs, 0,
                   info[i].size * info[i].count);
        }
    }
}

static bool outcome(PGRAPHState *pg, bool pixel, Outcome *o)
{
    memset(o, 0, sizeof(*o));
    if (setjmp(refused)) {
        return false;
    }
    if (pixel) {
        pgraph_psh_uniform_inputs(pg, psh_locs, &o->in);
        pgraph_glsl_set_psh_uniform_values(pg, psh_locs, &o->v.psh);
        placed(&o->v, PshUniformInfo, psh_locs, PshUniform__COUNT);
    } else {
        pgraph_vsh_uniform_inputs(pg, &vsh_state, vsh_locs, &o->in);
        pgraph_glsl_set_vsh_uniform_values(pg, &vsh_state, vsh_locs, &o->v.vsh);
        placed(&o->v, VshUniformInfo, vsh_locs, VshUniform__COUNT);
    }
    return true;
}

static uint32_t seed = 2463534242u;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

/* a bool is one or none */
static bool is_bool(size_t i)
{
#define IS(f) (i >= offsetof(PGRAPHState, f) && \
               i < offsetof(PGRAPHState, f) + sizeof(((PGRAPHState *)0)->f))
    return IS(two_side_light_en) || IS(texture_matrix_enable);
#undef IS
}

/* Every bit of the registers, some of each other byte of the state */
static unsigned long flips, changed;
static int all_of_it(PGRAPHState *pg, bool pixel)
{
    static const uint8_t bits[] = { 1, 2, 4, 8, 16, 32, 64, 128, 3 };
    static Outcome was, now;
    uint8_t *byte = (uint8_t *)pg;
    size_t i, k;

    if (!outcome(pg, pixel, &was)) {
        return 0;
    }
    for (i = 0; i < sizeof(*pg); i++) {
        /* (a register is each fourth word of its array) */
        size_t reg = i - offsetof(PGRAPHState, regs_);
        if (i >= offsetof(PGRAPHState, regs_) && reg < sizeof(pg->regs_) &&
            reg % 16 > 3) {
            continue;
        }
        /* (4 MB of vertices and indices) */
        if (i == offsetof(PGRAPHState, inline_array) ||
            i == offsetof(PGRAPHState, inline_elements)) {
            i += sizeof(pg->inline_array) - 1;
            continue;
        }
        for (k = 0; k < sizeof(bits); k++) {
            if ((is_bool(i) && k) || (reg >= sizeof(pg->regs_) && k > 1 && k < 7)) {
                continue;
            }
            byte[i] ^= bits[k];
            flips++;
            if (outcome(pg, pixel, &now) &&
                memcmp(&was.v, &now.v, sizeof(was.v))) {
                UniformInputs held = was.in;

                changed++;
                if (uniform_inputs_same(&held, &now.in)) {
                    fprintf(stderr, "FAIL: %s values depend on byte %zu of the state, register %zx, and no input does\n",
                            pixel ? "pixel" : "vertex", i,
                            reg < sizeof(pg->regs_) ? reg / 4 : (size_t)0);
                    return 1;
                }
                if (!uniform_inputs_same(&held, &now.in)) {
                    fprintf(stderr, "FAIL: what was looked at is not held\n");
                    return 1;
                }
            }
            byte[i] ^= bits[k];
        }
    }
    return 0;
}

int main(void)
{
    PGRAPHState *pg = calloc(1, sizeof(*pg));
    unsigned round, i;

    for (round = 0; round < 6; round++) {
        for (i = 0; i < 0x2000; i += 4) {
            pg->regs_[i] = (int)rnd();
        }
        /* a format with colour keys, sizes that are */
        for (i = 0; i < 4; i++) {
            pg->regs_[NV_PGRAPH_TEXFMT0 + i * 4] =
                (int)((rnd() & 0x0ff000ff & ~(NV_PGRAPH_TEXFMT0_COLOR)) |
                      0x03300000 | (6u + i) << 8);
        }
        for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES * 4; i++) {
            pg->vertex_attributes[i / 4].inline_value[i % 4] = (float)(rnd() % 1000);
        }
        for (i = 0; i < 3; i++) {
            pg->specular_params[i] = (float)(rnd() % 100);
            pg->specular_params_back[i] = (float)(rnd() % 100);
        }
        pg->material_alpha = 0.5f;
        pg->back_material_alpha = 0.25f;
        pg->surface_shape.zeta_format = 1 + round % 2;
        pg->surface_shape.anti_aliasing = round % 3;
        pg->surface_binding_dim.width = 640;
        pg->surface_binding_dim.height = 480;
        pg->surface_scale_factor = 1 + round % 3;
        pg->primitive_mode = round % 2 ? PRIM_TYPE_TRIANGLES : PRIM_TYPE_LINES;
        /* the live ones: the sections have their own marks */
        for (i = 0; i < VshUniform__COUNT; i++) {
            vsh_locs[i] = pgraph_vsh_uniform_section[i] == UNISEC_LIVE &&
                          (round < 4 || rnd() % 4) ? 1 : -1;
        }
        for (i = 0; i < PshUniform__COUNT; i++) {
            psh_locs[i] = round < 4 || rnd() % 4 ? 1 : -1;
        }
        vsh_state.is_fixed_function = round & 1;
        vsh_state.uniform_attrs = round ? (uint16_t)rnd() : 0xffff;
        if (all_of_it(pg, false) || all_of_it(pg, true)) {
            return 1;
        }
    }
    /* a stage that has the textures' colour key masks alone does not care
     * about their sizes: another texture is not another input */
    {
        static UniformInputs was, now;

        for (i = 0; i < PshUniform__COUNT; i++) {
            psh_locs[i] = i == PshUniform_colorKeyMask ? 1 : -1;
        }
        pgraph_psh_uniform_inputs(pg, psh_locs, &was);
        pg->regs_[NV_PGRAPH_TEXFMT0] ^= 0x01100000;
        pgraph_psh_uniform_inputs(pg, psh_locs, &now);
        if (!uniform_inputs_same(&was, &now)) {
            fprintf(stderr, "FAIL: a texture's size is an input of its mask\n");
            return 1;
        }
    }
    if (changed < 5000) {
        fprintf(stderr, "FAIL: only %lu of %lu changes mattered\n", changed, flips);
        return 1;
    }
    printf("The inputs are all there is to the uniforms' values: %lu changes, %lu of them of values PASS\n", flips, changed);
    return 0;
}
