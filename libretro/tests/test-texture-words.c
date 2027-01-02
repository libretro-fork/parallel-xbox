/* A texture's shape, place, length and sampler are found by some words of the
 * console's state (pgraph/texture.c pgraph_texture_words): whatever changes
 * one of them has to change a word, and the words are all there is to it,
 * whichever of the four units it is.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw/xbox/nv2a/nv2a_int.h"
#include "hw/xbox/nv2a/pgraph/texture.h"
#include <setjmp.h>

static jmp_buf refused;
/* a state the console cannot be in, or a format it does not have */
void abort(void)
{
    longjmp(refused, 1);
}
void __assert_fail(const char *e, const char *f, unsigned l, const char *n)
{
    (void)e; (void)f; (void)l; (void)n;
    longjmp(refused, 1);
}
static uint32_t object[4][3];       /* where the DMA objects are */
DMAObject nv_dma_load(NV2AState *d, hwaddr at)
{
    (void)d;
    return (DMAObject){ 0, 0, object[at / 16 % 4][0] & 0x07FFF000,
                        object[at / 16 % 4][1] };
}
void *nv_dma_map(NV2AState *d, hwaddr at, hwaddr *len)
{
    DMAObject o = nv_dma_load(d, at);

    *len = o.limit;
    return d->vram_ptr + o.address;
}
static uint32_t seed = 2463534242u;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    return seed ^= seed << 5;
}

static const unsigned regs[] = {
    NV_PGRAPH_TEXFMT0, NV_PGRAPH_TEXPALETTE0, NV_PGRAPH_TEXCTL0_0,
    NV_PGRAPH_TEXCTL1_0, NV_PGRAPH_TEXIMAGERECT0, NV_PGRAPH_TEXOFFSET0,
    NV_PGRAPH_TEXFILTER0, NV_PGRAPH_TEXADDRESS0, NV_PGRAPH_BORDERCOLOR0,
};
typedef struct {
    TextureShape shape;
    hwaddr addr, palette;
    size_t palette_length, length;
    uint32_t sampler[3];
} Made;
static bool made(PGRAPHState *pg, int i, Made *m)
{
    memset(m, 0, sizeof(*m));
    if (setjmp(refused)) {
        return false;
    }
    m->shape = pgraph_get_texture_shape(pg, i);
    m->addr = pgraph_get_texture_phys_addr(pg, i);
    m->palette = pgraph_get_texture_palette_phys_addr_length(
        pg, i, &m->palette_length);
    m->length = pgraph_get_texture_length(pg, &m->shape);
    m->sampler[0] = pgraph_reg_r(pg, NV_PGRAPH_TEXFILTER0 + i * 4);
    m->sampler[1] = pgraph_reg_r(pg, NV_PGRAPH_TEXADDRESS0 + i * 4);
    m->sampler[2] = pgraph_reg_r(pg, NV_PGRAPH_BORDERCOLOR0 + i * 4);
    return true;
}
static void reg(PGRAPHState *pg, unsigned r, uint32_t v)
{
    retro_atomic_store_relaxed_int(&pg->regs_[r], (int)v);
}
static unsigned compared, others;
static int look(PGRAPHState *pg, int i, const Made *was, const uint32_t *words,
                const char *what, unsigned bit)
{
    uint32_t now[PGRAPH_TEXTURE_WORDS];
    Made m;

    if (!made(pg, i, &m)) {
        return 0;
    }
    compared++;
    pgraph_texture_words(pg, i, now);
    if (memcmp(&m, was, sizeof(m))) {
        others++;
        if (!memcmp(now, words, sizeof(now))) {
            fprintf(stderr, "FAIL: another texture by the same words: %s, "
                    "bit %u\n", what, bit);
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    NV2AState *d = calloc(1, sizeof(*d));
    PGRAPHState *pg = &d->pgraph;
    unsigned round, k, b, units = 0;

    d->vram_ptr = (uint8_t *)0x10000000;
    for (round = 0; round < 3000; round++) {
        uint32_t words[PGRAPH_TEXTURE_WORDS], again[PGRAPH_TEXTURE_WORDS];
        int i = rnd() % 4, j = rnd() % 4;
        unsigned format;
        uint32_t fmt = 0;
        Made was, m;

        do {
            format = rnd() % 66;
        } while (!kelvin_color_format_info_map[format].bytes_per_pixel);
        nv2a_set_force_texture_lod0(rnd() % 2);
        for (k = 0; k < 4; k++) {
            object[k][0] = rnd() & 0x03FFF000;
            object[k][1] = 0x07FFFFFF;
        }
        pg->dma_a = rnd() % 4 * 16;
        pg->dma_b = rnd() % 4 * 16;
        for (k = 0; k < ARRAY_SIZE(regs); k++) {
            for (b = 0; b < 4; b++) {
                reg(pg, regs[k] + b * 4, rnd());
            }
        }
        reg(pg, NV_PGRAPH_SHADERPROG, rnd());
        /* one the console can have, which few at random are */
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_COLOR, format);
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_DIMENSIONALITY,
                 rnd() % 4 && !kelvin_color_format_info_map[format].linear
                     ? 2 + rnd() % 2 : 2);
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_MIPMAP_LEVELS, 1 + rnd() % 10);
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_BASE_SIZE_U, rnd() % 11);
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_BASE_SIZE_V, rnd() % 11);
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_BASE_SIZE_P, rnd() % 4);
        SET_MASK(fmt, NV_PGRAPH_TEXFMT0_CONTEXT_DMA, rnd() % 2);
        reg(pg, NV_PGRAPH_TEXFMT0 + i * 4, fmt);
        reg(pg, NV_PGRAPH_TEXCTL0_0 + i * 4,
            rnd() | NV_PGRAPH_TEXCTL0_0_ENABLE);
        reg(pg, NV_PGRAPH_TEXOFFSET0 + i * 4, rnd() & 0x03FFFFC0);
        reg(pg, NV_PGRAPH_TEXPALETTE0 + i * 4,
            rnd() & 0x03FFFFFF);
        if (!made(pg, i, &was)) {
            continue;
        }
        units++;
        pgraph_texture_words(pg, i, words);
        /* each bit of each register, its own and the others' */
        for (k = 0; k < ARRAY_SIZE(regs) * 4 + 1; k++) {
            unsigned r = k == ARRAY_SIZE(regs) * 4
                ? NV_PGRAPH_SHADERPROG : regs[k / 4] + k % 4 * 4;
            uint32_t v = pgraph_reg_r(pg, r);

            for (b = 0; b < 32; b++) {
                char what[32];

                snprintf(what, sizeof(what), "register %x", r);
                reg(pg, r, v ^ 1u << b);
                if (look(pg, i, &was, words, what, b)) {
                    return 1;
                }
            }
            reg(pg, r, v);
        }
        /* an object written over, another object, the option */
        for (k = 0; k < 4; k++) {
            for (b = 12; b < 26; b++) {
                object[k][0] ^= 1u << b;
                if (look(pg, i, &was, words, "an object", b)) {
                    return 1;
                }
                object[k][0] ^= 1u << b;
            }
        }
        for (k = 0; k < 16; k++) {
            hwaddr a = pg->dma_a, z = pg->dma_b;

            pg->dma_a = k % 4 * 16;
            pg->dma_b = k / 4 * 16;
            if (look(pg, i, &was, words, "the objects bound", k)) {
                return 1;
            }
            pg->dma_a = a;
            pg->dma_b = z;
        }
        nv2a_set_force_texture_lod0(!nv2a_get_force_texture_lod0());
        if (look(pg, i, &was, words, "the option", 0)) {
            return 1;
        }
        nv2a_set_force_texture_lod0(!nv2a_get_force_texture_lod0());
        /* the same texture in another unit */
        for (k = 0; k < ARRAY_SIZE(regs); k++) {
            reg(pg, regs[k] + j * 4, pgraph_reg_r(pg, regs[k] + i * 4));
        }
        reg(pg, NV_PGRAPH_SHADERPROG, rnd());
        pgraph_texture_words(pg, j, again);
        if (memcmp(words, again, sizeof(words)) || !made(pg, j, &m) ||
            memcmp(&m, &was, sizeof(m))) {
            fprintf(stderr, "FAIL: unit %d's texture is another in unit %d\n",
                    i, j);
            return 1;
        }
    }
    if (units < 500 || others < 10000) {
        fprintf(stderr, "FAIL: %u textures, %u others\n", units, others);
        return 1;
    }
    printf("PASS: %u textures, %u of %u changes make another, each by other "
           "words\n", units, others, compared);
    return 0;
}
