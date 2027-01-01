/* A draw with other textures looks for its shaders again only when they could
 * be others (glsl/shaders.c pgraph_glsl_check_shader_state_dirty): against
 * the state that the production setters make of all the registers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#include <setjmp.h>

static jmp_buf refused;
/* a state the console cannot be in */
void __assert_fail(const char *e, const char *f, unsigned l, const char *n)
{
    (void)e; (void)f; (void)l; (void)n;
    longjmp(refused, 1);
}
bool pgraph_gpu_boost_gl(void) { return false; }
bool nv2a_get_force_texture_lod0(void) { return false; }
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

static bool made(PGRAPHState *pg, ShaderState *out)
{
    if (setjmp(refused)) {
        return false;
    }
    *out = pgraph_glsl_get_shader_state(pg);
    return true;
}

/* an 8-bit or compressed colour texture, drawn as most are */
static const uint8_t plain[] = {
    NV097_SET_TEXTURE_FORMAT_COLOR_SZ_A8R8G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_SZ_X8R8G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_SZ_R5G6B5,
    NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT1_A1R5G5B5,
    NV097_SET_TEXTURE_FORMAT_COLOR_L_DXT45_A8R8G8B8,
};
static const uint8_t others[] = {
    NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_A8R8G8B8,
    NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FIXED,
    NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_X8_Y24_FLOAT,
    NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FIXED,
    NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT,
    NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_CR8YB8CB8YA8,
    NV097_SET_TEXTURE_FORMAT_COLOR_LC_IMAGE_YB8CR8YA8CB8,
};

static uint32_t format(bool is_plain)
{
    uint32_t color = is_plain ? plain[rnd() % ARRAY_SIZE(plain)]
                              : others[rnd() % ARRAY_SIZE(others)];

    return color << 8 | (rnd() % 16 || is_plain ? 2u : 3u) << 6 |
           NV_PGRAPH_TEXFMT0_BORDER_SOURCE |
           (1 + rnd() % 10) << 16 | (rnd() % 11) << 20 | (rnd() % 11) << 24;
}

static uint32_t filter(bool is_plain)
{
    uint32_t v = (1 + rnd() % 6) << 16 | (1 + rnd() % 2) << 24 |
                 (rnd() & 0x1fff);

    if (!is_plain) {
        v |= rnd() & 0xf0000000u;
        if (rnd() % 8 == 0) {
            v = (v & ~0x00ff0000u) | 7u << 16;
        }
        v |= (1 + rnd() % 2) << 13; /* a kernel there is */
    }
    return v;
}

int main(void)
{
    static PGRAPHRenderer renderer;
    PGRAPHState *pg = calloc(1, sizeof(*pg));
    static ShaderState was, now;
    unsigned long draws = 0, kept = 0, made_new = 0, needless = 0;
    unsigned round, i, k;

    pg->renderer = (void *)&renderer;
    for (round = 0; round < 40000; round++) {
        bool all_plain = rnd() % 2, scaled = rnd() % 4 == 0;
        uint32_t stages = 0;

        pg->surface_scale_factor = scaled ? 2 + rnd() % 2 : 1;
        pg->primitive_mode = PRIM_TYPE_TRIANGLES;
        pg->surface_shape.zeta_format = NV097_SET_SURFACE_FORMAT_ZETA_Z24S8;
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_0,
                     (rnd() % 4 ? NV_PGRAPH_CONTROL_0_ZENABLE : 0) |
                     (rnd() % 4 ? 0 : NV_PGRAPH_CONTROL_0_CSCONVERT));
        pgraph_reg_w(pg, NV_PGRAPH_COMBINECTL, 1 + rnd() % 2);
        for (i = 0; i < 4; i++) {
            bool on = rnd() % 4 != 0;

            stages |= (on ? (rnd() % 4 || i == 0 ? 1u : 2u) : 0) << (i * 5);
            pgraph_reg_w(pg, NV_PGRAPH_TEXCTL0_0 + i * 4,
                         on || rnd() % 2 ? NV_PGRAPH_TEXCTL0_0_ENABLE |
                                           (rnd() & 0x3ffc0)
                                         : 0);
            pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0 + i * 4, format(all_plain));
            pgraph_reg_w(pg, NV_PGRAPH_TEXFILTER0 + i * 4, filter(all_plain));
            pgraph_reg_w(pg, NV_PGRAPH_TEXADDRESS0 + i * 4,
                         (1 + rnd() % 4) | (1 + rnd() % 4) << 8);
        }
        pgraph_reg_w(pg, NV_PGRAPH_SHADERPROG, stages);
        if (!made(pg, &was)) {
            continue;
        }
        pgraph_clear_dirty_reg_map(pg);
        for (k = 0; k < 40; k++) {
            bool dirty, could;

            i = rnd() % 4;
            switch (rnd() % 4) {
            case 0:
                pgraph_reg_w(pg, NV_PGRAPH_TEXFILTER0 + i * 4,
                             filter(all_plain));
                break;
            case 1:
                if (!all_plain) {
                    /* one field of it */
                    pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0 + i * 4,
                                 pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4) ^
                                 1u << (2 + rnd() % 26));
                    break;
                }
                /* fall through */
            default:
                pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0 + i * 4, format(all_plain));
            }
            if (GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4),
                         NV_PGRAPH_TEXFMT0_COLOR) >= 66) {
                pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0 + i * 4, format(true));
            }
            dirty = pgraph_glsl_check_shader_state_dirty(pg, &was);
            could = made(pg, &now);
            if (!could && dirty) {
                break; /* (the next round has a state again) */
            }
            draws++;
            if (!dirty) {
                kept++;
                if (!could || memcmp(&was, &now, sizeof(was))) {
                    fprintf(stderr, "FAIL: round %u: the shaders are others, stage %u has format %x filter %x\n",
                            round, i,
                            pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4),
                            pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4));
                    return 1;
                }
            } else {
                made_new++;
                if (all_plain && !scaled) {
                    needless++;
                }
                was = now;
            }
            if (dirty || rnd() % 4 == 0) {
                /* (a renderer may take note of them at any draw) */
                pgraph_clear_dirty_reg_map(pg);
            }
        }
    }
    if (needless || made_new < 10000 || kept < 100000) {
        fprintf(stderr, "FAIL: %lu draws, %lu looked again, %lu of them for other colour textures\n",
                draws, made_new, needless);
        return 1;
    }
    /* a sibling in a shader's place: any other texture has it look again */
    was.psh.combiner_dynamic = true;
    pg->surface_scale_factor = 1;
    pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0, 2u << 6 | plain[0] << 8 | 1u << 16);
    pgraph_clear_dirty_reg_map(pg);
    pgraph_reg_w(pg, NV_PGRAPH_TEXFMT0, 2u << 6 | plain[0] << 8 | 2u << 16);
    if (!pgraph_glsl_check_shader_state_dirty(pg, &was)) {
        fprintf(stderr, "FAIL: a sibling is kept\n");
        return 1;
    }
    printf("PASS: %lu of %lu draws with other textures keep their shaders\n",
           kept, draws);
    return 0;
}
