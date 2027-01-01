/* Finding the shader state a draw asks for by the words it is made from
 * (glsl/shaders.c pgraph_glsl_find_shader_state): any bit of the console's
 * state that makes another shader has to make other words.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#include <encodings/xxh3.h>
#include <setjmp.h>

static jmp_buf refused;
/* a state the console cannot be in */
void __assert_fail(const char *e, const char *f, unsigned l, const char *n)
{
    (void)e; (void)f; (void)l; (void)n;
    longjmp(refused, 1);
}
static bool boost, lod0;
bool pgraph_gpu_boost_gl(void) { return boost; }
bool nv2a_get_force_texture_lod0(void) { return lod0; }
void bitmap_set(unsigned long *map, long at, long n)
{
    for (; n--; at++) {
        map[at / BITS_PER_LONG] |= 1ul << (at % BITS_PER_LONG);
    }
}

static uint32_t seed = 2463534242u;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static unsigned long asked, built, others, wordless;
static const char *what = "";
static unsigned which, bit, round_;

/* The state as the setters make it, and as it is found */
static bool check(PGRAPHState *pg)
{
    static ShaderState now, before;
    ShaderFound *f;
    uint32_t words[SHADER_WORDS];
    unsigned n;

    if (setjmp(refused)) {
        pgraph_glsl_forget_shader_states(); /* one was under way */
        return true;
    }
    now = pgraph_glsl_get_shader_state(pg);
    others += memcmp(&now, &before, sizeof(now)) != 0;
    before = now;
    n = pgraph_glsl_shader_words(pg, words);
    wordless += n == 0;
    f = pgraph_glsl_find_shader_state(pg);
    asked++;
    built += f->owner == NULL;
    f->owner = pg; /* (gone when it is made anew) */
    if (memcmp(&f->state, &now, sizeof(now)) ||
        f->hash != xxh3_64((const uint8_t *)&now, sizeof(now), 0)) {
        fprintf(stderr, "FAIL: round %u: another state's shaders after bit %u of %s %x\n",
                round_, bit, what, which);
        return false;
    }
    return true;
}

/* formats: most are colour textures */
static uint32_t format(void)
{
    static const uint8_t colors[] = {
        NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8R8G8B8,
        NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT1_A1R5G5B5,
        NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT45_A8R8G8B8,
        NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R5G6B5,
        NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A8R8G8B8,
        NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FIXED,
        NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT,
        NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_CR8YB8CB8YA8,
        NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8,
    };
    unsigned i = rnd() % 24;

    return (uint32_t)colors[i < ARRAY_SIZE(colors) ? i : i % 4] << 8 |
           2u << 6 | NV_PGRAPH_TEXFMT0_BORDER_SOURCE | (1 + rnd() % 10) << 16 |
           (rnd() % 11) << 20 | (rnd() % 11) << 24;
}

static void any_state(PGRAPHState *pg)
{
    bool program = rnd() % 3 == 0;
    unsigned i, stages = 1 + rnd() % 8;
    uint32_t modes = 0;

    for (i = 0; i < ARRAY_SIZE(pg->regs_); i++) {
        pg->regs_[i] = 0;
    }
    pg->surface_scale_factor = rnd() % 3 ? 1 : 2 + rnd() % 2;
    pg->primitive_mode = 1 + rnd() % 10;
    pg->surface_shape.zeta_format = 1 + rnd() % 2;
    pg->uniform_attrs = rnd() & 0xffff;
    pg->swizzle_attrs = rnd() % 4 ? 0 : rnd() & 0xffff;
    pg->compressed_attrs = rnd() % 4 ? 0 : rnd() & 0xffff;
    pg->signed_part = rnd() % 4 ? 0 : rnd() % 3;
    pg->two_side_light_en = rnd() % 4 == 0;
    lod0 = rnd() % 4 == 0;
    pgraph_reg_w(pg, NV_PGRAPH_CSV0_D,
                 (rnd() & ~NV_PGRAPH_CSV0_D_MODE) | (program ? 2u << 30 : 0));
    pgraph_reg_w(pg, NV_PGRAPH_CSV0_C, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_CSV1_A, rnd() % 2 ? 0 : rnd());
    pgraph_reg_w(pg, NV_PGRAPH_CSV1_B, rnd() % 2 ? 0 : rnd());
    SET_MASK(pg->regs_[NV_PGRAPH_CSV0_C],
             NV_PGRAPH_CSV0_C_CHEOPS_PROGRAM_START, rnd() % 100);
    pgraph_reg_w(pg, NV_PGRAPH_CONTROL_0, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_CONTROL_3, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_SETUPRASTER,
                 rnd() % 2 ? 0 : rnd());
    pgraph_reg_w(pg, NV_PGRAPH_SHADERCTL, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_SHADERCLIPMODE, rnd() & 0xffff);
    pgraph_reg_w(pg, NV_PGRAPH_SHADOWCTL, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_ZCOMPRESSOCCLUDE, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_COMBINECTL, (rnd() & ~0xffu) | stages);
    pgraph_reg_w(pg, NV_PGRAPH_COMBINESPECFOG0, rnd());
    pgraph_reg_w(pg, NV_PGRAPH_COMBINESPECFOG1, rnd());
    for (i = 0; i < 8; i++) {
        pgraph_reg_w(pg, NV_PGRAPH_COMBINECOLORI0 + i * 4, rnd());
        pgraph_reg_w(pg, NV_PGRAPH_COMBINECOLORO0 + i * 4, rnd());
        pgraph_reg_w(pg, NV_PGRAPH_COMBINEALPHAI0 + i * 4, rnd());
        pgraph_reg_w(pg, NV_PGRAPH_COMBINEALPHAO0 + i * 4, rnd());
    }
    for (i = 0; i < 4; i++) {
        pg->texture_matrix_enable[i] = rnd() % 3 == 0;
        modes |= (rnd() % 4 ? 1 : 0) << (i * 5);
        pgraph_reg_w(pg, NV_PGRAPH_TEXCTL0_0 + i * 4,
                     (rnd() & ~NV_PGRAPH_TEXCTL0_0_ENABLE) |
                         (rnd() % 3 ? NV_PGRAPH_TEXCTL0_0_ENABLE : 0));
        pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0 + i * 4, format());
        pgraph_reg_w(pg, NV_PGRAPH_TEXFILTER0 + i * 4,
                     (1 + rnd() % 7) << 16 | (1 + rnd() % 2) << 24 |
                         (1 + rnd() % 2) << 13 | (rnd() & 0xf0000000u));
        pgraph_reg_w(pg, NV_PGRAPH_TEXADDRESS0 + i * 4,
                     (1 + rnd() % 4) | (1 + rnd() % 4) << 8 |
                         (rnd() % 4 ? 0 : rnd() & 0x01010010));
    }
    pgraph_reg_w(pg, NV_PGRAPH_SHADERPROG, modes);
    if (round_ % 6 == 0) {
        /* the interface at a larger scale, which has a state of its own */
        pg->surface_scale_factor = 2 + rnd() % 2;
        pg->primitive_mode = PRIM_TYPE_TRIANGLES + rnd() % 3;
        pg->signed_part = 0;
        pgraph_reg_w(pg, NV_PGRAPH_SETUPRASTER, 0);
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_0,
                     rnd() & ~NV_PGRAPH_CONTROL_0_ZENABLE);
        pgraph_reg_w(pg, NV_PGRAPH_SHADERPROG, 1);
        pgraph_reg_w(pg, NV_PGRAPH_TEXCTL0_0, NV_PGRAPH_TEXCTL0_0_ENABLE);
        pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0,
                     NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8R8G8B8 << 8 |
                         2u << 6 | NV_PGRAPH_TEXFMT0_BORDER_SOURCE |
                         (1 + rnd() % 2) << 16);
        pgraph_reg_w(pg, NV_PGRAPH_TEXFILTER0,
                     (rnd() % 2 ? NV_PGRAPH_TEXFILTER0_MIN_TENT_LOD0
                                : NV_PGRAPH_TEXFILTER0_MIN_TENT_TENT_LOD)
                             << 16 | 2u << 24 | 1u << 13);
    }
    for (i = 0; i < NV2A_MAX_TRANSFORM_PROGRAM_LENGTH; i++) {
        pg->program_data[i][0] = rnd();
        pg->program_data[i][1] = rnd();
        pg->program_data[i][2] = rnd();
        pg->program_data[i][3] = (rnd() & ~1u) | (rnd() % 12 == 0);
    }
}

static bool formats_exist(PGRAPHState *pg)
{
    for (unsigned i = 0; i < 4; i++) {
        if (GET_MASK(pg->regs_[NV_PGRAPH_TEXFMT0 + i * 4],
                     NV_PGRAPH_TEXFMT0_COLOR) >= 66) {
            return false;
        }
    }
    return true;
}

static bool flip(PGRAPHState *pg, const char *name, void *at, unsigned index,
                 uint32_t mask)
{
    uint32_t *v = at;

    what = name;
    which = index;
    for (bit = 0; bit < 32; bit++) {
        if (mask & 1u << bit) {
            *v ^= 1u << bit;
            /* (no console has more than eight combiners, or that format) */
            if ((pg->regs_[NV_PGRAPH_COMBINECTL] & 0xff) <= 8 &&
                formats_exist(pg) && !check(pg)) {
                return false;
            }
            *v ^= 1u << bit;
        }
    }
    return true;
}

int main(void)
{
    static PGRAPHRenderer renderer;
    PGRAPHState *pg = calloc(1, sizeof(*pg));
    unsigned i, k;

    pg->renderer = (void *)&renderer;
    for (round_ = 0; round_ < 140; round_++) {
        /* (the last with what a renderer with the boost makes) */
        boost = round_ >= 100;
        pgraph_glsl_forget_shader_states();
        do {
            any_state(pg);
        } while (setjmp(refused) || (pgraph_glsl_get_shader_state(pg), false));
        what = "nothing";
        if (!check(pg) || !check(pg)) {
            return 1;
        }
        /* every register there is, those of the shaders again and again */
        for (i = 0; i < ARRAY_SIZE(pg->regs_); i += 4) {
            bool known = pg->regs_[i] != 0;

            if ((known || round_ % 20 == 0) &&
                !flip(pg, "register", &pg->regs_[i], i, 0xffffffffu)) {
                return 1;
            }
        }
        for (i = 0; i < NV2A_MAX_TRANSFORM_PROGRAM_LENGTH; i++) {
            for (k = 0; k < 4; k++) {
                if (!flip(pg, "program", &pg->program_data[i][k], i * 4 + k,
                          1u << rnd() % 32 | 1)) {
                    return 1;
                }
            }
        }
        for (i = 0; i < 16; i++) {
            bool *const flags[] = {
                &pg->texture_matrix_enable[0], &pg->texture_matrix_enable[1],
                &pg->texture_matrix_enable[2], &pg->texture_matrix_enable[3],
                &pg->two_side_light_en, &lod0,
            };
            uint16_t *const masks[] = { &pg->uniform_attrs, &pg->swizzle_attrs,
                                        &pg->compressed_attrs };

            bit = i;
            for (k = 0; k < ARRAY_SIZE(masks); k++) {
                what = "attributes";
                which = k;
                *masks[k] ^= 1u << i;
                if (!check(pg)) {
                    return 1;
                }
                *masks[k] ^= 1u << i;
            }
            if (i < ARRAY_SIZE(flags)) {
                what = "flag";
                which = i;
                *flags[i] = !*flags[i];
                if (!check(pg)) {
                    return 1;
                }
                *flags[i] = !*flags[i];
            }
            what = "primitive";
            which = pg->primitive_mode;
            pg->primitive_mode = 1 + i % 10;
            if (!check(pg)) {
                return 1;
            }
            pg->primitive_mode = which;
            what = "zeta format";
            which = pg->surface_shape.zeta_format;
            pg->surface_shape.zeta_format = 1 + i % 2;
            if (!check(pg)) {
                return 1;
            }
            pg->surface_shape.zeta_format = which;
            what = "signed part";
            which = pg->signed_part;
            pg->signed_part = i % 3;
            if (!check(pg)) {
                return 1;
            }
            pg->signed_part = which;
            what = "scale";
            which = pg->surface_scale_factor;
            pg->surface_scale_factor = 1 + i % 3;
            if (!check(pg)) {
                return 1;
            }
            pg->surface_scale_factor = which;
        }
        /* back where it was */
        what = "nothing";
        if (!check(pg)) {
            return 1;
        }
    }
    /* draws that go back and forth find what was there */
    boost = true;
    {
        static uint32_t regs[24][ARRAY_SIZE(pg->regs_)];
        uint32_t words[SHADER_WORDS];
        unsigned long from;

        for (i = 0; i < 24; i++) {
            do {
                any_state(pg);
                pg->primitive_mode = 5;
                pg->uniform_attrs = 7;
                pg->swizzle_attrs = pg->compressed_attrs = 0;
                pg->surface_shape.zeta_format = 2;
                pg->signed_part = 0;
                pg->surface_scale_factor = 1;
                memset(pg->program_data, 1, sizeof(pg->program_data));
            } while (setjmp(refused) ||
                     (pgraph_glsl_get_shader_state(pg), false) ||
                     !pgraph_glsl_shader_words(pg, words));
            memcpy(regs[i], pg->regs_, sizeof(regs[i]));
        }
        for (k = from = 0; k < 4000; k++) {
            if (k == 2000) {
                from = built;
            }
            memcpy(pg->regs_, regs[rnd() % 24], sizeof(regs[0]));
            what = "draws";
            if (!check(pg)) {
                return 1;
            }
        }
        if (built - from > 400) {
            fprintf(stderr, "FAIL: %lu of 2000 draws made a state that was there\n",
                    built - from);
            return 1;
        }
    }
    if (others < 20000 || wordless > asked / 2 || built == asked) {
        fprintf(stderr, "FAIL: %lu changes, %lu other states, %lu wordless, %lu built\n",
                asked, others, wordless, built);
        return 1;
    }
    printf("PASS: %lu changes, %lu of them of the shaders, %lu states made\n",
           asked, others, built);
    return 0;
}
