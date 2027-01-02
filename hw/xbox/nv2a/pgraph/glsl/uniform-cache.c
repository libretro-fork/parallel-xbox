/*
 * Geforce NV2A PGRAPH uniform tracking, shared by the renderers
 *
 * Copyright (c) 2026 Réda Chérif-Touil
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "uniform-cache.h"

const int8_t pgraph_vsh_uniform_section[VshUniform__COUNT] = {
    [VshUniform_c] = UNISEC_VSHC,
    [VshUniform_ltctxa] = UNISEC_LTCTX,
    [VshUniform_ltctxb] = UNISEC_LTCTX,
    [VshUniform_ltc1] = UNISEC_LTCTX,
    [VshUniform_lightInfiniteDirection] = UNISEC_LIGHT,
    [VshUniform_lightInfiniteHalfVector] = UNISEC_LIGHT,
    [VshUniform_lightLocalAttenuation] = UNISEC_LIGHT,
    [VshUniform_lightLocalPosition] = UNISEC_LIGHT,
    [VshUniform_pointParams] = UNISEC_PP,
    /* Only from NV_PGRAPH_FOGPARAM0/1. */
    [VshUniform_fogParam] = UNISEC_FOGP,
    [VshUniform_material_alpha] = UNISEC_MATERIAL,
    [VshUniform_back_material_alpha] = UNISEC_MATERIAL,
    [VshUniform_specularParams] = UNISEC_MATERIAL,
    [VshUniform_specularParamsBack] = UNISEC_MATERIAL,
};

/* (and how a light lies in each: its first row, the rows a light has) */
const uint8_t pgraph_vsh_light_tables[VSH_LIGHT_TABLES] = {
    VshUniform_ltctxa, VshUniform_ltctxb, VshUniform_ltc1,
    VshUniform_lightInfiniteDirection, VshUniform_lightInfiniteHalfVector,
    VshUniform_lightLocalAttenuation, VshUniform_lightLocalPosition,
};
static const struct {
    uint8_t first, each;
} light_rows[VSH_LIGHT_TABLES] = {
    { NV_IGRAPH_XF_LTCTXA_L0_K, 2 }, { NV_IGRAPH_XF_LTCTXB_L0_AMB, 6 },
    { NV_IGRAPH_XF_LTC1_r0, 1 }, { 0, 1 }, { 0, 1 }, { 0, 1 }, { 0, 1 },
};

const SpvReads *pgraph_vsh_reads_lit(VshLitReads *lit, const SpvReads *all,
                                     const void *block)
{
    uint32_t mode;
    unsigned lights, i;

    if (lit->mode == VSH_LIT_NONE) {
        return all;
    }
    memcpy(&mode, (const uint8_t *)block + lit->mode, sizeof(mode));
    lights = MIN((mode >> 16) & 15, NV2A_MAX_LIGHTS); /* as vsh-ff.c has it */
    if (lit->lights != lights + 1) {
        lit->reads = *all;
        for (i = 0; i < VSH_LIGHT_TABLES; i++) {
            if (lit->at[i] != VSH_LIT_NONE) {
                unsigned first = light_rows[i].first, each = light_rows[i].each;

                spv_reads_without(&lit->reads,
                                  lit->at[i] + (first + lights * each) * 16,
                                  (NV2A_MAX_LIGHTS - lights) * each * 16);
            }
        }
        lit->lights = lights + 1;
    }
    return &lit->reads;
}

/* Whether any of these flags is set. (Each a byte that is 0 or 1. The C
 * library's memchr() looks at one at a time on Windows, hundreds a draw.) */
static inline bool any_set(const bool *flags, size_t count)
{
    uint64_t some, all = 0;
    size_t i;

    for (i = 0; i + sizeof(some) <= count; i += sizeof(some)) {
        memcpy(&some, &flags[i], sizeof(some));
        all |= some;
    }
    for (; i < count; i++) {
        all |= flags[i];
    }
    return all != 0;
}

/* The console's constants written since the last time: a draw's are a matrix
 * or a few of the 192. Whether there are any; rows: which. */
static bool constants_copy(PGRAPHState *pg, VshUniformSource *src,
                           VshRows *rows)
{
    uint64_t some, all = 0;

    QEMU_BUILD_BUG_ON(sizeof(src->values.c) != sizeof(pg->vsh_constants));
    QEMU_BUILD_BUG_ON(sizeof(pg->vsh_constants_dirty) != sizeof(*rows) * 8);
    memset(rows, 0, sizeof(*rows));
    for (unsigned i = 0; i < ARRAY_SIZE(pg->vsh_constants_dirty);
         i += sizeof(some)) {
        memcpy(&some, &pg->vsh_constants_dirty[i], sizeof(some));
        if (!some) {
            continue;
        }
        all |= some;
        for (unsigned k = i; k < i + sizeof(some); k++) {
            if (pg->vsh_constants_dirty[k]) {
                memcpy((char *)src->values.c + k * 16, pg->vsh_constants[k],
                       16);
                rows->m[k / 64] |= 1ull << (k % 64);
            }
        }
        memset(&pg->vsh_constants_dirty[i], 0, sizeof(some));
    }
    return all != 0;
}

static inline uint32_t float_diff(float a, float b)
{
    uint32_t x, y;

    memcpy(&x, &a, sizeof(x));
    memcpy(&y, &b, sizeof(y));
    return x ^ y;
}

/* Whether the material is another than the values are of. A model's parts
 * have one each, and often nothing else that is not in a section. */
static bool material_differs(const PGRAPHState *pg,
                             const VshUniformValues *v, bool ff)
{
    uint32_t diff = float_diff(v->material_alpha[0], pg->material_alpha) |
                    float_diff(v->back_material_alpha[0],
                               pg->back_material_alpha);

    for (unsigned i = 0; ff && i < ARRAY_SIZE(v->specularParams[0]); i++) {
        diff |= float_diff(v->specularParams[0][i], pg->specular_params[i]);
        diff |= float_diff(v->specularParamsBack[0][i],
                           pg->specular_params_back[i]);
    }
    return diff != 0;
}

/* The shared setter fills the live fields through the binding's locs and
 * the tracked sections through 0, a clean section masked to -1. */
void pgraph_vsh_uniform_source_refresh(PGRAPHState *pg, VshUniformSource *src,
                                       const VshState *state,
                                       const VshUniformLocs binding_locs,
                                       bool live)
{
    bool ff = state->is_fixed_function;
    bool dirty[UNISEC__COUNT] = { false };
    VshRows rows;

    if (!src->valid) {
        /* First fill: every section, whatever its write marker. */
        dirty[UNISEC_VSHC] = true;
        dirty[UNISEC_PP] = true;
        dirty[UNISEC_FOGP] = true;
        dirty[UNISEC_MATERIAL] = true;
    } else {
        dirty[UNISEC_VSHC] = constants_copy(pg, src, &rows);
        dirty[UNISEC_PP] = pg->point_params_dirty;
        dirty[UNISEC_FOGP] = pg->fog_params_dirty;
        dirty[UNISEC_MATERIAL] =
            (ff && !src->ff_valid) || material_differs(pg, &src->values, ff);
    }
    /* ltctx/light only fill under a fixed-function state (the shared
     * setter gates them); leave them pending until an FF draw. */
    if (ff && !src->ff_valid) {
        dirty[UNISEC_LTCTX] = true;
        dirty[UNISEC_LIGHT] = true;
    } else if (ff) {
        dirty[UNISEC_LTCTX] =
            any_set(pg->ltctxa_dirty, ARRAY_SIZE(pg->ltctxa_dirty)) ||
            any_set(pg->ltctxb_dirty, ARRAY_SIZE(pg->ltctxb_dirty)) ||
            any_set(pg->ltc1_dirty, ARRAY_SIZE(pg->ltc1_dirty));
        dirty[UNISEC_LIGHT] = pg->light_dirty;
    }
    if (src->valid && dirty[UNISEC_VSHC]) {
        src->rows[++src->gen[UNISEC_VSHC] % VSH_ROWS_KEPT] = rows;
        dirty[UNISEC_VSHC] = false; /* they are there */
    }
    if (!live && !dirty[UNISEC_VSHC] && !dirty[UNISEC_PP] &&
        !dirty[UNISEC_FOGP] && !dirty[UNISEC_MATERIAL] &&
        !dirty[UNISEC_LTCTX] && !dirty[UNISEC_LIGHT]) {
        return; /* most draws */
    }

    VshUniformLocs fill_locs;
    for (int i = 0; i < VshUniform__COUNT; i++) {
        int s = pgraph_vsh_uniform_section[i];
        fill_locs[i] = s == UNISEC_LIVE ? (live ? binding_locs[i] : -1) :
                       dirty[s] ? 0 : -1;
    }
    pgraph_glsl_set_vsh_uniform_values(pg, state, fill_locs, &src->values);

    if (dirty[UNISEC_VSHC]) {
        memset(&src->rows[++src->gen[UNISEC_VSHC] % VSH_ROWS_KEPT], 0xff,
               sizeof(src->rows[0]));
        memset(pg->vsh_constants_dirty, 0, sizeof(pg->vsh_constants_dirty));
    }
    if (dirty[UNISEC_PP]) {
        src->gen[UNISEC_PP]++;
        pg->point_params_dirty = false;
    }
    if (dirty[UNISEC_FOGP]) {
        src->gen[UNISEC_FOGP]++;
        pg->fog_params_dirty = false;
    }
    if (dirty[UNISEC_MATERIAL]) {
        src->gen[UNISEC_MATERIAL]++;
    }
    if (dirty[UNISEC_LTCTX]) {
        src->gen[UNISEC_LTCTX]++;
        memset(pg->ltctxa_dirty, 0, sizeof(pg->ltctxa_dirty));
        memset(pg->ltctxb_dirty, 0, sizeof(pg->ltctxb_dirty));
        memset(pg->ltc1_dirty, 0, sizeof(pg->ltc1_dirty));
    }
    if (dirty[UNISEC_LIGHT]) {
        src->gen[UNISEC_LIGHT]++;
        pg->light_dirty = false;
    }
    src->valid = true;
    if (ff) {
        src->ff_valid = true;
    }
}

static void input_regs(PGRAPHState *pg, UniformInputs *in, unsigned reg,
                       unsigned count)
{
    uint32_t *w = &in->w[in->n];

    assert(in->n + count <= UNIFORM_INPUTS);
    for (unsigned i = 0; i < count; i++) {
        w[i] = pgraph_reg_r(pg, reg + i * 4);
    }
    in->n += count;
}

/* what pgraph_glsl_set_vsh_uniform_values reads for its live fields */
void pgraph_vsh_uniform_inputs(PGRAPHState *pg, const VshState *state,
                               const VshUniformLocs locs, UniformInputs *in)
{
    uint32_t word;
    unsigned i;

    in->n = 0;
    uniform_input(in, state->uniform_attrs | state->is_fixed_function << 16 |
                          pg->two_side_light_en << 17);
    uniform_input(in, pg->surface_shape.zeta_format);
    uniform_input(in, pg->surface_shape.z_format);
    uniform_input(in, pg->surface_shape.anti_aliasing);
    uniform_input(in, pg->surface_scale_factor);
    uniform_input(in, pg->surface_binding_dim.width);
    uniform_input(in, pg->surface_binding_dim.height);
    input_regs(pg, in, NV_PGRAPH_ZCLIPMIN, 1);
    input_regs(pg, in, NV_PGRAPH_ZCLIPMAX, 1);
    input_regs(pg, in, NV_PGRAPH_POINTSIZE, 1);
    input_regs(pg, in, NV_PGRAPH_CSV0_C, 1);
    input_regs(pg, in, NV_PGRAPH_CSV0_D, 1);
    input_regs(pg, in, NV_PGRAPH_CSV1_A, 1);
    input_regs(pg, in, NV_PGRAPH_CSV1_B, 1);
    uniform_input(in, pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3) &
                          (NV_PGRAPH_CONTROL_3_FOGENABLE |
                           NV_PGRAPH_CONTROL_3_FOG_MODE));
    for (i = 0, word = 0; i < 4; i++) {
        word |= (uint32_t)!!pg->texture_matrix_enable[i] << i;
    }
    uniform_input(in, word);
    if (locs[VshUniform_inlineValue] != -1) {
        float values[NV2A_VERTEXSHADER_ATTRIBUTES][4];
        int count;

        pgraph_get_inline_values(pg, state->uniform_attrs, values, &count);
        assert(in->n + count * 4 <= UNIFORM_INPUTS);
        memcpy(&in->w[in->n], values, count * sizeof(values[0]));
        in->n += count * 4;
    }
}

/* what pgraph_glsl_set_psh_uniform_values reads */
void pgraph_psh_uniform_inputs(PGRAPHState *pg, const PshUniformLocs locs,
                               UniformInputs *in)
{
    unsigned i;

    in->n = 0;
    uniform_input(in, pg->surface_shape.zeta_format);
    uniform_input(in, pg->surface_shape.z_format);
    uniform_input(in, pg->surface_shape.anti_aliasing);
    uniform_input(in, pg->surface_scale_factor);
    uniform_input(in, pg->two_side_light_en |
                          (pg->primitive_mode >= PRIM_TYPE_TRIANGLES) << 1);
    uniform_input(in, pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0) &
                          (NV_PGRAPH_CONTROL_0_ALPHATESTENABLE |
                           NV_PGRAPH_CONTROL_0_ALPHAFUNC |
                           NV_PGRAPH_CONTROL_0_ALPHAREF));
    uniform_input(in, pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER) &
                          (NV_PGRAPH_SETUPRASTER_FRONTFACEMODE |
                           NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE |
                           NV_PGRAPH_SETUPRASTER_POFFSETLINEENABLE |
                           NV_PGRAPH_SETUPRASTER_POFFSETPOINTENABLE));
    if (locs[PshUniform_consts] != -1) {
        input_regs(pg, in, NV_PGRAPH_COMBINEFACTOR0, 8);
        input_regs(pg, in, NV_PGRAPH_COMBINEFACTOR1, 8);
        input_regs(pg, in, NV_PGRAPH_SPECFOGFACTOR0, 2);
    }
    if (locs[PshUniform_combCtl] != -1) {
        input_regs(pg, in, NV_PGRAPH_COMBINECTL, 3); /* and COMBINESPECFOG */
        input_regs(pg, in, NV_PGRAPH_COMBINEALPHAI0, 8);
        input_regs(pg, in, NV_PGRAPH_COMBINEALPHAO0, 8);
        input_regs(pg, in, NV_PGRAPH_COMBINECOLORI0, 8);
        input_regs(pg, in, NV_PGRAPH_COMBINECOLORO0, 8);
    }
    if (locs[PshUniform_alphaKillMask] != -1) {
        input_regs(pg, in, NV_PGRAPH_SHADERPROG, 1);
        for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
            uniform_input(in, pgraph_reg_r(pg, NV_PGRAPH_TEXCTL0_0 + i * 4) &
                                  (NV_PGRAPH_TEXCTL0_0_ENABLE |
                                   NV_PGRAPH_TEXCTL0_0_ALPHAKILLEN));
        }
    }
    if (locs[PshUniform_colorKey] != -1) {
        input_regs(pg, in, NV_PGRAPH_COLORKEYCOLOR0, 4);
    }
    if (locs[PshUniform_colorKeyMask] != -1 ||
        locs[PshUniform_borderLogicalSize] != -1) {
        /* (each draw has a texture of its own: no more of it than counts) */
        uint32_t of = 0;

        if (locs[PshUniform_colorKeyMask] != -1) {
            of |= NV_PGRAPH_TEXFMT0_COLOR;
        }
        if (locs[PshUniform_borderLogicalSize] != -1) {
            of |= NV_PGRAPH_TEXFMT0_BASE_SIZE_U |
                  NV_PGRAPH_TEXFMT0_BASE_SIZE_V |
                  NV_PGRAPH_TEXFMT0_BASE_SIZE_P;
        }
        for (i = 0; i < NV2A_MAX_TEXTURES; i++) {
            uniform_input(in,
                          pgraph_reg_r(pg, NV_PGRAPH_TEXFMT0 + i * 4) & of);
        }
    }
    if (locs[PshUniform_bumpMat] != -1) {
        input_regs(pg, in, NV_PGRAPH_BUMPMAT00, 3);
        input_regs(pg, in, NV_PGRAPH_BUMPMAT01, 3);
        input_regs(pg, in, NV_PGRAPH_BUMPMAT10, 3);
        input_regs(pg, in, NV_PGRAPH_BUMPMAT11, 3);
    }
    if (locs[PshUniform_bumpScale] != -1) {
        input_regs(pg, in, NV_PGRAPH_BUMPSCALE1, 3);
    }
    if (locs[PshUniform_bumpOffset] != -1) {
        input_regs(pg, in, NV_PGRAPH_BUMPOFFSET1, 3);
    }
    input_regs(pg, in, NV_PGRAPH_FOGCOLOR, 1);
    input_regs(pg, in, NV_PGRAPH_ZCLIPMIN, 1);
    input_regs(pg, in, NV_PGRAPH_ZCLIPMAX, 1);
    input_regs(pg, in, NV_PGRAPH_ZOFFSETBIAS, 1);
    input_regs(pg, in, NV_PGRAPH_ZOFFSETFACTOR, 1);
    if (locs[PshUniform_clipRegion] != -1) {
        input_regs(pg, in, NV_PGRAPH_WINDOWCLIPX0, 8);
        input_regs(pg, in, NV_PGRAPH_WINDOWCLIPY0, 8);
    }
}

/* Open addressing over 8 slots from a Knuth multiplicative hash; a key
 * that finds none is uploaded in full every time. */
int uniform_cache_slot(UniformCache *c, uintptr_t key)
{
    unsigned int h =
        (unsigned int)((key >> 4) ^ key) * 2654435761u % UNIFORM_CACHE_SLOTS;
    for (unsigned int i = 0; i < 8; i++) {
        unsigned int s = (h + i) % UNIFORM_CACHE_SLOTS;
        if (c->e[s].key == key) {
            return s;
        }
        if (c->e[s].key == 0) {
            c->e[s].key = key;
            c->e[s].valid = false;
            c->e[s].sec_valid = false;
            return s;
        }
    }
    return -1;
}

void uniform_cache_forget(UniformCache *c, uintptr_t key)
{
    for (unsigned int i = 0; i < UNIFORM_CACHE_SLOTS; i++) {
        if (c->e[i].key == key) {
            c->e[i].key = 0;
            c->e[i].valid = false;
            c->e[i].sec_valid = false;
        }
    }
}

void uniform_cache_invalidate(UniformCache *c)
{
    for (unsigned int i = 0; i < UNIFORM_CACHE_SLOTS; i++) {
        c->e[i].key = 0;
        c->e[i].valid = false;
        c->e[i].sec_valid = false;
    }
}

bool uniform_cache_apply(UniformCache *c, int slot,
                         const unsigned int *src_gen, const UniformInfo *info,
                         const int *locs, const void *values, size_t count,
                         const int8_t *sections, UniformUploadFn upload,
                         void *opaque)
{
    UniformCacheEntry *e = slot >= 0 ? &c->e[slot] : NULL;
    char *cache = e ? (char *)&e->v : NULL;
    bool cache_valid = e && e->valid;
    bool changed = false;

    /* A section this program already holds at the current generation
     * needs neither compare nor upload. */
    bool sec_skip[UNISEC__COUNT] = { false };
    if (sections && cache_valid && e->sec_valid) {
        for (int s = UNISEC_LIVE + 1; s < UNISEC__COUNT; s++) {
            sec_skip[s] = e->sec_gen[s] == src_gen[s];
        }
    }

    for (size_t i = 0; i < count; i++) {
        if (locs[i] == -1) {
            continue;
        }
        if (sections && sec_skip[(int)sections[i]]) {
            continue;
        }
        const void *value = (const char *)values + info[i].val_offs;
        size_t sz = info[i].size * info[i].count;
        if (cache_valid && memcmp(cache + info[i].val_offs, value, sz) == 0) {
            continue;
        }
        if (cache) {
            memcpy(cache + info[i].val_offs, value, sz);
        }
        upload(opaque, &info[i], locs[i], value);
        changed = true;
    }

    if (!e) {
        return true;
    }
    e->valid = true;
    if (sections) {
        memcpy(e->sec_gen, src_gen, sizeof(e->sec_gen));
        e->sec_valid = true;
    }
    return changed;
}
