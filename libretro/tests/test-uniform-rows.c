/* The vertex constants a stage's block gets (glsl/uniform-cache.h): those it
 * reads, and of those the ones written since it last had them, however many
 * draws ago that was. And the other sections, by their generations. Against
 * what the setter makes of the whole state.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "hw/xbox/nv2a/pgraph/glsl/uniform-cache.h"

#define STAGES 9
#define ROWS NV2A_VERTEXSHADER_CONSTANTS
#define AT 48 /* where the block has the constants */

typedef struct Stage {
    SpvReads reads;
    VshRows rows;
    bool had;
    unsigned int gen[UNISEC__COUNT];
    uint32_t block[AT / 4 + ROWS * 4 + 4];
    VshUniformValues other; /* the sections but for the constants */
} Stage;

static uint32_t seed = 2463534242u;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

#define CHECK(x, ...) do { if (!(x)) { fprintf(stderr, "FAIL: " __VA_ARGS__); \
    fputc('\n', stderr); return 1; } } while (0)

static bool reads_row(const Stage *s, unsigned k)
{
    return spv_reads_any(&s->reads, AT + k * 16, 16);
}

/* A few ranges, in units of 16 bytes; the first stage reads all, the second
 * none of the constants */
static void stage_init(Stage *s, unsigned n)
{
    unsigned at = 0, end = sizeof(s->block) / 16;

    memset(s, 0, sizeof(*s));
    memset(s->block, 0xee, sizeof(s->block));
    if (n < 2) {
        s->reads.n = 1;
        s->reads.r[0].bytes = n ? AT : sizeof(s->block);
        return;
    }
    while (s->reads.n < 1 + n % SPV_READS) {
        unsigned from = at + 1 + rnd() % 30, count = 1 + rnd() % 9;

        if (from + count > end) {
            break;
        }
        s->reads.r[s->reads.n].at = from * 16;
        s->reads.r[s->reads.n++].bytes = count * 16;
        at = from + count;
    }
}

int main(void)
{
    PGRAPHState *pg = calloc(1, sizeof(*pg));
    static VshUniformSource src;
    static Stage stages[STAGES];
    static VshUniformValues want;
    unsigned long writes = 0, far = 0, unread = 0;
    unsigned round, i, k, seen[STAGES] = { 0 };
    VshUniformLocs locs, none;

    for (i = 0; i < VshUniform__COUNT; i++) {
        locs[i] = pgraph_vsh_uniform_section[i] == UNISEC_LIVE ? -1 : 0;
        none[i] = -1;
    }
    for (i = 0; i < STAGES; i++) {
        stage_init(&stages[i], i);
    }
    for (round = 1; round <= 60000; round++) {
        VshState state = { .is_fixed_function = rnd() % 4 != 0 };
        /* some come around at long last */
        unsigned at = rnd() % 64 ? rnd() % 5 : rnd() % STAGES;
        Stage *s = &stages[at];
        bool changed, differs = false;

        for (i = rnd() % 4 ? rnd() % 12 : 0; i; i--) {
            k = rnd() % ROWS;
            pg->vsh_constants[k][rnd() % 4] = rnd() % 3;
            pg->vsh_constants_dirty[k] = true;
            writes++;
        }
        switch (rnd() % 24) {
        case 0: pg->material_alpha = (float)(rnd() % 3); break;
        case 1: pg->back_material_alpha = (float)(rnd() % 3); break;
        case 2: pg->specular_params[rnd() % 6] = (float)(rnd() % 3); break;
        case 3: pg->specular_params_back[rnd() % 6] = (float)(rnd() % 3); break;
        case 4: pg->point_params[rnd() % 8] = (float)rnd();
                pg->point_params_dirty = true; break;
        case 5: pg->light_infinite_direction[1][1] = (float)rnd();
                pg->light_dirty = true; break;
        case 6: k = rnd() % NV2A_LTCTXA_COUNT; pg->ltctxa[k][2] = rnd();
                pg->ltctxa_dirty[k] = true; break;
        case 7: k = rnd() % NV2A_LTCTXB_COUNT; pg->ltctxb[k][0] = rnd();
                pg->ltctxb_dirty[k] = true; break;
        case 8: k = rnd() % NV2A_LTC1_COUNT; pg->ltc1[k][3] = rnd();
                pg->ltc1_dirty[k] = true; break;
        }
        if (round % 9973 == 0) {
            /* a loaded state: nothing of it is marked */
            for (k = 0; k < ROWS; k++) {
                pg->vsh_constants[k][0] = rnd();
            }
            memset(pg->vsh_constants_dirty, 0, ROWS);
            src.valid = src.ff_valid = false;
            for (i = 0; i < STAGES; i++) {
                /* (the others' generations tell as much) */
                stages[i].had &= rnd() % 2;
            }
        }
        pgraph_vsh_uniform_source_refresh(pg, &src, &state, none,
                                          rnd() % 2);
        CHECK(!memchr(pg->vsh_constants_dirty, 1, ROWS),
              "round %u: a constant's mark stays", round);

        if (!s->had) {
            vsh_rows_read(&s->reads, AT, &s->rows);
        }
        for (k = 0; k < ROWS; k++) {
            differs |= reads_row(s, k) &&
                       memcmp(&s->block[AT / 4 + k * 4],
                              pg->vsh_constants[k], 16);
        }
        far += s->had && round - seen[at] > VSH_ROWS_KEPT * 2;
        seen[at] = round;
        changed = vsh_rows_write(&src, &s->rows, s->had,
                                 s->gen[UNISEC_VSHC], &s->block[AT / 4]);
        CHECK(changed == differs, "round %u: stage %u says %d of %d", round,
              at, changed, differs);
        for (k = 0; k < ROWS; k++) {
            if (reads_row(s, k)) {
                CHECK(!memcmp(&s->block[AT / 4 + k * 4],
                              pg->vsh_constants[k], 16),
                      "round %u: stage %u has an old constant %u", round, at,
                      k);
            } else {
                unread++;
                CHECK(s->block[AT / 4 + k * 4] == 0xeeeeeeee,
                      "round %u: stage %u got constant %u, which it does not read",
                      round, at, k);
            }
        }
        CHECK(s->block[AT / 4 - 1] == 0xeeeeeeee &&
                  s->block[AT / 4 + ROWS * 4] == 0xeeeeeeee,
              "round %u: written beside the constants", round);

        /* the other sections, as the renderers take them */
        pgraph_glsl_set_vsh_uniform_values(pg, &state, locs, &want);
        for (i = 0; i < VshUniform__COUNT; i++) {
            const UniformInfo *info = &VshUniformInfo[i];
            int sec = pgraph_vsh_uniform_section[i];
            bool ff = sec == UNISEC_LTCTX || sec == UNISEC_LIGHT ||
                      i == VshUniform_specularParams ||
                      i == VshUniform_specularParamsBack;

            if (sec == UNISEC_LIVE || sec == UNISEC_VSHC ||
                (ff && !state.is_fixed_function)) {
                continue;
            }
            if (!s->had || s->gen[sec] != src.gen[sec]) {
                memcpy((char *)&s->other + info->val_offs,
                       (char *)&src.values + info->val_offs,
                       info->size * info->count);
            }
            CHECK(!memcmp((char *)&s->other + info->val_offs,
                          (char *)&want + info->val_offs,
                          info->size * info->count),
                  "round %u: stage %u has an old %s", round, at, info->name);
        }
        /* (a stage with fixed function's uniforms is never drawn without) */
        if (state.is_fixed_function) {
            memcpy(s->gen, src.gen, sizeof(s->gen));
        } else {
            unsigned ltctx = s->gen[UNISEC_LTCTX];
            unsigned light = s->gen[UNISEC_LIGHT];
            unsigned material = s->gen[UNISEC_MATERIAL];

            memcpy(s->gen, src.gen, sizeof(s->gen));
            s->gen[UNISEC_LTCTX] = ltctx;
            s->gen[UNISEC_LIGHT] = light;
            s->gen[UNISEC_MATERIAL] = material;
            if (!s->had) {
                s->gen[UNISEC_LTCTX] = src.gen[UNISEC_LTCTX] - 1;
                s->gen[UNISEC_LIGHT] = src.gen[UNISEC_LIGHT] - 1;
                s->gen[UNISEC_MATERIAL] = src.gen[UNISEC_MATERIAL] - 1;
            }
        }
        s->had = true;
    }
    CHECK(writes > 100000 && far > 100 && unread > 100000,
          "%lu writes, %lu from long ago: too few", writes, far);
    printf("PASS: %u draws have the constants they read, %lu from long ago\n",
           round - 1, far);
    return 0;
}
