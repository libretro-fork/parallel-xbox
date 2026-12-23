/* Every Vulkan shader of the shipped seed dictionary (data/shader_seeds.bin:
 * the states the games are known to meet) through the core's GLSL to
 * SPIR-V compiler: the GLSL the generators write for each state, as the
 * renderer asks for it, both with and without push constants for the
 * uniform attributes. A construct a generator writes that the compiler
 * does not take fails here, not a game's boot. Then each stage again as a
 * renderer drawing for a temporal upscaler has it (glsl/motion.c), which
 * must have taken the rewriting and still compile. Then the vertex and pixel
 * stage as the Direct3D 9 renderer has them: the generators' shader model 3
 * source to that device's bytecode (d3d/spv-sm3.c), which must compute on
 * random inputs what its plain translation does (sm3-run.h runs both).
 * Linked with the core's own
 * objects (Makefile: seedshaders), so it reads the states with the core's
 * own generators.
 *
 *   seedshaders <shader_seeds.bin> [out dir [sm3]]
 *
 * With an out dir, each distinct module is written there as NNNNN_<stage>.spv
 * with its .glsl, for spirv-val or a comparison with another compiler, and
 * each shader model 3 one as sm3_NNNNN_<stage>.sm3 (the tokens). A third
 * argument sm3 does that pass alone.
 * Exit 1 on any failure. Plain C11 (the core's headers want it).
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "hw/xbox/nv2a/pgraph/d3d/spv-sm3.h"
#include "sm3-run.h"
#include <encodings/deflate.h>
#include <stdio.h>

/* The dictionary and seed file layouts (hw/xbox/nv2a/pgraph/seed.c) */
typedef struct { uint32_t magic, version, ngames; } DictHeader;
typedef struct { char game[32]; uint32_t raw_len, z_len; } DictEntry;
typedef struct { uint32_t magic, version, nsections, reserved; } SeedHeader;
typedef struct { uint32_t id, itemsize, count, reserved; } SeedSection;
#define SEED_DICT_MAGIC 0x44445358u
#define SEED_MAGIC 0x44455358u
#define SECTION_VK_STATES 3

static int fails, total, unique;
static bool sm3, sm3_only;
static const char *out_dir;
static GHashTable *seen;

static void compile(const char *game, GlslcStage stage, MString *code,
                    const char *what)
{
    GlslcOptions opts = { .spirv_1_6 = true, .emit_layout = true };
    GlslcResult r;
    const char *src = mstring_get_str(code);
    total++;
    if (!glslc_compile(stage, src, &opts, &r)) {
        fails++;
        printf("FAIL %s %s line %d: %s\n", game, what, r.error_line, r.error);
        if (out_dir) {
            char *name = g_strdup_printf("%s/fail_%d.glsl", out_dir, fails);
            FILE *f = fopen(name, "w");
            if (f) {
                fputs(src, f);
                fclose(f);
            }
            g_free(name);
        }
    } else {
        if (out_dir) {
            char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA1, src, -1);
            if (!g_hash_table_contains(seen, key)) {
                g_hash_table_add(seen, key);
                unique++;
                char *name = g_strdup_printf("%s/%05d_%s.spv", out_dir, unique,
                                             what);
                FILE *f = fopen(name, "wb");
                if (f) {
                    fwrite(r.words, 4, r.num_words, f);
                    fclose(f);
                }
                g_free(name);
                name = g_strdup_printf("%s/%05d_%s.glsl", out_dir, unique,
                                       what);
                f = fopen(name, "w");
                if (f) {
                    fputs(src, f);
                    fclose(f);
                }
                g_free(name);
            } else {
                g_free(key);
            }
        }
        free(r.words);
        free(r.uniforms.members);
        free(r.push_constants.members);
    }
    mstring_unref(code);
}

/* A stage as the Direct3D 9 renderer has it: the generator's shader model
 * 3 source through the compiler and then to the device's bytecode
 * (d3d/spv-sm3.c), which says what it cannot translate. */
static unsigned sm3_most, sm3_temps, sm3_compared, sm3_unique;

static uint32_t sm3_seed;
static uint32_t sm3_random(void)
{
    sm3_seed = sm3_seed * 1664525u + 1013904223u;
    return sm3_seed >> 8;
}

static float sm3_float(void)
{
    static const float some[] = { 0.0f, 1.0f, -1.0f, 0.5f, 2.0f, 0.25f,
                                  -0.75f, 3.0f, 0.125f, 10.0f };
    uint32_t r = sm3_random();

    return r & 1 ? some[(r >> 1) % ARRAY_SIZE(some)]
                 : (float)((r >> 1) % 2001) / 250.0f - 4.0f;
}

/* The same inputs to a translation: the block's registers where its map
 * puts them, integers as the floats the renderer writes. */
static void sm3_inputs(Sm3Machine *m, const SpvSm3Result *t, uint32_t seed)
{
    memset(m->c, 0, sizeof(m->c));
    sm3_seed = seed;
    for (unsigned r = 0; r < t->cb_bytes / 16; r++) {
        float v[4];
        for (int k = 0; k < 4; k++) {
            float f = sm3_float();
            uint32_t i = sm3_random() % 4;
            v[k] = t->cb_int[r * 4 + k] ? (float)i : f;
        }
        if (t->cb_map[r] != 0xffff) {
            memcpy(m->c[t->cb_map[r]], v, sizeof(v));
        }
    }
    if (t->halfpixel_reg >= 0) {
        m->c[t->halfpixel_reg][0] = -1.0f / 640.0f;
        m->c[t->halfpixel_reg][1] = 1.0f / 480.0f;
    }
    for (int i = 0; i < 16; i++) {
        for (int k = 0; k < 4; k++) {
            m->v[i][k] = sm3_float();
        }
    }
    m->vpos[0] = (float)(sm3_random() % 640);
    m->vpos[1] = (float)(sm3_random() % 480);
    m->vface = sm3_random() & 1 ? 1.0f : -1.0f;
    memset(m->o, 0, sizeof(m->o));
    memset(m->color, 0, sizeof(m->color));
    m->depth = 0;
    m->a0 = 0;
}

static bool sm3_close(float a, float b)
{
    float big = MAX(1.0f, MAX(fabsf(a), fabsf(b)));

    if (isnan(a) || isnan(b)) {
        return isnan(a) && isnan(b);
    }
    return a == b || fabsf(a - b) <= 2e-4f * big;
}

/* What the device is given computes what the walk first wrote: the
 * folding and the fitting to thirty-two registers change no result. */
static bool sm3_same(const char *game, const char *what,
                     const uint32_t *words, size_t num_words,
                     const SpvSm3Result *t)
{
    static Sm3Machine a, b;
    SpvSm3Result plain;
    bool ok = true;

    if (!spv_to_sm3_flags(words, num_words, &plain, SPV_SM3_PLAIN)) {
        return true; /* too long to number: nothing to compare with */
    }
    sm3_compared++;
    for (uint32_t round = 0; round < 6 && ok; round++) {
        sm3_inputs(&a, &plain, 0x1234 + round * 977);
        sm3_inputs(&b, t, 0x1234 + round * 977);
        if (!sm3_run(&a, plain.tokens, plain.num_tokens) ||
            !sm3_run(&b, t->tokens, t->num_tokens)) {
            printf("FAIL %s %s: a stream the test cannot run\n", game, what);
            ok = false;
            break;
        }
        for (int i = 0; i < 16 && ok; i++) {
            for (int k = 0; k < 4; k++) {
                if (!sm3_close(a.o[i][k], b.o[i][k])) {
                    printf("FAIL %s %s: o%d.%c is %g, plain %g (round %u)\n",
                           game, what, i, "xyzw"[k], b.o[i][k], a.o[i][k],
                           round);
                    ok = false;
                    break;
                }
            }
        }
        if (ok && a.killed != b.killed) {
            printf("FAIL %s %s: killed %d, plain %d\n", game, what, b.killed,
                   a.killed);
            ok = false;
        }
        for (int k = 0; k < 4 && ok && !a.killed; k++) {
            if (!sm3_close(a.color[k], b.color[k])) {
                printf("FAIL %s %s: colour %c is %g, plain %g (round %u)\n",
                       game, what, "rgba"[k], b.color[k], a.color[k], round);
                ok = false;
            }
        }
        if (ok && !a.killed && (a.wrote_depth != b.wrote_depth ||
                                !sm3_close(a.depth, b.depth))) {
            printf("FAIL %s %s: depth %g, plain %g\n", game, what, b.depth,
                   a.depth);
            ok = false;
        }
    }
    spv_sm3_free(&plain);
    return ok;
}
static void compile_sm3(const char *game, GlslcStage stage, MString *code,
                        const char *what)
{
    GlslcOptions opts = { .spirv_1_6 = true, .emit_layout = true };
    GlslcResult r;
    SpvSm3Result t;
    const char *src = mstring_get_str(code);
    char *key = g_compute_checksum_for_string(G_CHECKSUM_SHA1, src, -1);
    bool ok = false, same = true;

    total++;
    if (g_hash_table_contains(seen, key)) {
        g_free(key);
        mstring_unref(code);
        return;
    }
    g_hash_table_add(seen, key);
    if (!glslc_compile(stage, src, &opts, &r)) {
        printf("FAIL %s %s line %d: %s\n", game, what, r.error_line, r.error);
    } else {
        ok = spv_to_sm3(r.words, r.num_words, &t);
        if (!ok) {
            printf("FAIL %s %s: %s\n", game, what, t.error);
        } else {
            sm3_most = MAX(sm3_most, t.instructions);
            sm3_temps = MAX(sm3_temps, t.temps);
            same = sm3_same(game, what, r.words, r.num_words, &t);
        }
        if (out_dir) {
            /* (numbered apart: the other modules keep their names) */
            char *name = g_strdup_printf("%s/sm3_%05u_%s.%s", out_dir,
                                         ++sm3_unique, what,
                                         ok && same ? "sm3" : "glsl");
            FILE *f = fopen(name, "wb");
            if (f) {
                if (ok && same) {
                    fwrite(t.tokens, 4, t.num_tokens, f);
                } else {
                    fputs(src, f);
                }
                fclose(f);
            }
            g_free(name);
            if (!ok || !same) {
                name = g_strdup_printf("%s/sm3_%05u_%s.spv", out_dir,
                                       sm3_unique, what);
                f = fopen(name, "wb");
                if (f) {
                    fwrite(r.words, 4, r.num_words, f);
                    fclose(f);
                }
                g_free(name);
            }
        }
        if (ok) {
            spv_sm3_free(&t);
        }
        free(r.words);
        free(r.uniforms.members);
        free(r.push_constants.members);
    }
    fails += !ok || !same;
    mstring_unref(code);
}

/* The generators ask whether the OpenGL renderer's tuning is on (the
 * vertex and pixel shaders differ with it): both answers are compiled. */
static bool boost_gl;
bool pgraph_gpu_boost_gl(void);
bool pgraph_gpu_boost_gl(void)
{
    return boost_gl;
}

/* The modules of one state, as pgraph_vk_ref_state_modules asks for them
 * (hw/xbox/nv2a/pgraph/vk/shaders.c, vk_state_module_keys) */
/* A stage rewritten to write motion vectors: changed, and compiled */
static void compile_motion(const char *game, GlslcStage stage, MString *code,
                           const char *what)
{
    char *before = g_strdup(mstring_get_str(code));
    int kind = stage == GLSLC_STAGE_VERTEX ? PGRAPH_MOTION_VERTEX
               : stage == GLSLC_STAGE_GEOMETRY ? PGRAPH_MOTION_GEOMETRY
                                               : PGRAPH_MOTION_FRAGMENT;

    code = pgraph_glsl_motion_source(code, kind);
    if (!strcmp(before, mstring_get_str(code))) {
        total++;
        fails++;
        printf("FAIL %s %s: not the shape the motion rewriting expects\n",
               game, what);
        mstring_unref(code);
    } else {
        compile(game, stage, code, what);
    }
    g_free(before);
}

static void compile_state_sm3(const char *game, const ShaderState *st)
{
    GenVshGlslOptions v = { .vulkan = true, .ubo_binding = 0 };
    GenPshGlslOptions f = { .vulkan = true, .ubo_binding = 0,
                            .tex_binding = 0 };

    /* A state that stands for a family, its differences in uniforms, is
     * the OpenGL renderer's tuning. The Direct3D renderers meet none: the
     * state each family's key is of, one of the family. */
    VshState vs = st->vsh;
    PshState ps = st->psh;

    vs.fog_dynamic = false;
    vs.const_attrs_dynamic = false;
    if (vs.is_fixed_function) {
        vs.fixed_function.light_dynamic = false;
        vs.fixed_function.texgen_dynamic = false;
        vs.fixed_function.csv0c_dynamic = false;
    }
    ps.combiner_dynamic = false;
    ps.alpha_dynamic = false;
    compile_sm3(game, GLSLC_STAGE_VERTEX, pgraph_glsl_gen_vsh_sm3(&vs, v),
                "vsh-sm3");
    compile_sm3(game, GLSLC_STAGE_FRAGMENT, pgraph_glsl_gen_psh_sm3(&ps, f),
                "psh-sm3");
}

static void compile_state_variant(const char *game, const ShaderState *st)
{
    bool need_gs = pgraph_glsl_need_geom(&st->geom);

    if (sm3_only) {
        if (sm3) {
            compile_state_sm3(game, st);
        }
        return;
    }
    if (need_gs) {
        GenGeomGlslOptions g = { .vulkan = true };
        compile(game, GLSLC_STAGE_GEOMETRY, pgraph_glsl_gen_geom(&st->geom, g),
                "geom");
        compile_motion(game, GLSLC_STAGE_GEOMETRY,
                       pgraph_glsl_gen_geom(&st->geom, g), "geom-motion");
    }
    for (int pc = 0; pc < 2; pc++) {
        GenVshGlslOptions v = { .vulkan = true,
                                .prefix_outputs = need_gs,
                                .use_push_constants_for_uniform_attrs = pc,
                                .ubo_binding = 0 };
        compile(game, GLSLC_STAGE_VERTEX, pgraph_glsl_gen_vsh(&st->vsh, v),
                pc ? "vsh-pc" : "vsh");
        compile_motion(game, GLSLC_STAGE_VERTEX,
                       pgraph_glsl_gen_vsh(&st->vsh, v),
                       pc ? "vsh-pc-motion" : "vsh-motion");
    }
    GenPshGlslOptions p = { .vulkan = true, .ubo_binding = 1, .tex_binding = 2 };
    compile(game, GLSLC_STAGE_FRAGMENT, pgraph_glsl_gen_psh(&st->psh, p),
            "psh");
    compile_motion(game, GLSLC_STAGE_FRAGMENT,
                   pgraph_glsl_gen_psh(&st->psh, p), "psh-motion");
    if (sm3) {
        compile_state_sm3(game, st);
    }
}

static void compile_state(const char *game, const ShaderState *st)
{
    /* (the Direct3D 9 renderer has none of the OpenGL one's tuning) */
    boost_gl = false;
    sm3 = true;
    compile_state_variant(game, st);
    boost_gl = true;
    sm3 = false;
    compile_state_variant(game, st);
}

static void compile_seed(const char *game, const uint8_t *raw, size_t len)
{
    SeedHeader sh;
    if (len < sizeof(sh)) {
        return;
    }
    memcpy(&sh, raw, sizeof(sh));
    if (sh.magic != SEED_MAGIC) {
        printf("%s: not a seed file\n", game);
        fails++;
        return;
    }
    size_t off = sizeof(sh);
    unsigned states = 0;
    for (uint32_t s = 0; s < sh.nsections && off + sizeof(SeedSection) <= len;
         s++) {
        SeedSection sec;
        memcpy(&sec, raw + off, sizeof(sec));
        off += sizeof(sec);
        size_t bytes = (size_t)sec.itemsize * sec.count;
        if (bytes > len - off) {
            break;
        }
        if (sec.id == SECTION_VK_STATES) {
            if (sec.itemsize != sizeof(ShaderState)) {
                printf("%s: states of %u bytes, the core's are %zu: the "
                       "dictionary needs regenerating\n",
                       game, sec.itemsize, sizeof(ShaderState));
                fails++;
            } else {
                for (uint32_t k = 0; k < sec.count; k++) {
                    ShaderState st;
                    memcpy(&st, raw + off + k * sizeof(st), sizeof(st));
                    compile_state(game, &st);
                    states++;
                }
            }
        }
        off += bytes;
    }
    printf("%s: %u states\n", game, states);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: seedshaders <shader_seeds.bin> [out dir]\n");
        return 2;
    }
    out_dir = argc > 2 ? argv[2] : NULL;
    sm3_only = argc > 3 && !strcmp(argv[3], "sm3");
    seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    gchar *dict;
    gsize len;
    if (!g_file_get_contents(argv[1], &dict, &len, NULL)) {
        fprintf(stderr, "seedshaders: cannot read %s\n", argv[1]);
        return 2;
    }
    const uint8_t *d = (const uint8_t *)dict;
    DictHeader h;
    if (len < sizeof(h)) {
        return 2;
    }
    memcpy(&h, d, sizeof(h));
    if (h.magic != SEED_DICT_MAGIC ||
        h.ngames > (len - sizeof(h)) / sizeof(DictEntry)) {
        fprintf(stderr, "seedshaders: not a seed dictionary\n");
        return 2;
    }
    size_t off = sizeof(h) + h.ngames * sizeof(DictEntry);
    for (uint32_t i = 0; i < h.ngames; i++) {
        DictEntry e;
        memcpy(&e, d + sizeof(h) + i * sizeof(e), sizeof(e));
        if (e.z_len > len - off || !e.raw_len || e.raw_len > (64u << 20)) {
            fprintf(stderr, "seedshaders: a bad entry\n");
            return 2;
        }
        uint8_t *raw = g_malloc(e.raw_len);
        size_t dlen = 0;
        void *inf = rinflate_new(15);
        rinflate_set_in(inf, d + off, e.z_len);
        rinflate_set_out(inf, raw, e.raw_len);
        int rc = rinflate_process(inf, NULL, &dlen);
        rinflate_free(inf);
        off += e.z_len;
        if (rc != RDEFLATE_PROCESS_END || dlen != e.raw_len) {
            printf("%.32s: inflate failed\n", e.game);
            fails++;
        } else {
            compile_seed(e.game, raw, dlen);
        }
        g_free(raw);
    }
    g_free(dict);
    if (sm3_compared) {
        printf("shader model 3: %u compared with their plain translation, "
               "the longest %u instructions, %u registers at most\n",
               sm3_compared, sm3_most, sm3_temps);
    }
    printf("%d shaders, %d distinct, %d failed\n", total, unique, fails);
    return fails != 0 || total == 0;
}

/* What the generators' objects reference and never reach from here */
void pgraph_get_inline_values(PGRAPHState *pg, uint16_t attrs,
                              float values[NV2A_VERTEXSHADER_ATTRIBUTES][4],
                              int *count);
void pgraph_get_inline_values(PGRAPHState *pg, uint16_t attrs,
                              float values[NV2A_VERTEXSHADER_ATTRIBUTES][4],
                              int *count)
{
    *count = 0;
}

struct NV2AState;
void *nv_dma_map(struct NV2AState *d, uint64_t dma_obj_address, uint64_t *len);
void *nv_dma_map(struct NV2AState *d, uint64_t dma_obj_address, uint64_t *len)
{
    return NULL;
}
