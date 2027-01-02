/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer: shaders
 *
 * The generators' GLSL goes through the core's own compiler to SPIR-V and
 * from there to DXBC (d3d/spv-dxbc.c): no HLSL, no compiler DLL. A stage's
 * uniform block is one constant buffer, written whole when a value in it
 * changed.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer.h"
#include "points.h"
#include <encodings/xxh3.h>
#include <retro_spsc.h>
#include <retro_atomic.h>
#include <rthreads/rthreads.h>
#include <rthreads/retro_eventcount.h>
#include "hw/xbox/nv2a/pgraph/motion-geometry.h"
#include "hw/xbox/nv2a/pgraph/seed.h"
#include "ui/xemu-settings.h"

#define SHADER_CACHE_ENTRIES 1024

void pgraph_d3d11_module_free(D3D11Module *mod)
{
    if (!mod->shared) {
        free(mod->uniforms.members);
        free(mod->push.members);
        free(mod->dxbc);
    }
#ifdef PGRAPH_KEEPS_DRAWS
    if (mod->cb) {
        x12_constants_gone(mod->cb);
    }
#endif
    g_free(mod->ubo);
    g_free(mod->push_data);
    if (mod->cb) {
        ID3D11Buffer_Release(mod->cb);
    }
    if (mod->push_cb) {
        ID3D11Buffer_Release(mod->push_cb);
    }
    memset(mod, 0, sizeof(*mod));
}

/* Registers and constants changed behind the write markers: a loaded state */
void pgraph_d3d11_uniforms_flush(PGRAPHD3D11State *r)
{
    r->vsh_uni_src.valid = false;
    r->vsh_uni_src.ff_valid = false;
    if (!++r->uni_epoch) {
        r->uni_epoch = 1; /* 0 is no one's */
    }
}

static ID3D11Buffer *make_cb(ID3D11Device *device, size_t size)
{
    D3D11_BUFFER_DESC desc;
    ID3D11Buffer *b = NULL;

    memset(&desc, 0, sizeof(desc));
    desc.ByteWidth = (UINT)((size + 15) & ~(size_t)15);
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    pgraph_d3d11_check(ID3D11Device_CreateBuffer(device, &desc, NULL, &b),
                       "constant buffer");
    return b;
}

/* The module's own copies of its blocks, and the buffers they go to */
static void module_blocks(ID3D11Device *device, D3D11Module *mod)
{
    if (mod->ubo_size) {
        mod->ubo = g_malloc0(mod->ubo_size + 16);
        mod->cb = make_cb(device, mod->ubo_size);
        mod->ubo_dirty = true;
    }
    if (mod->push_size) {
        mod->push_data = g_malloc0(mod->push_size + 16);
        mod->push_cb = make_cb(device, mod->push_size);
        mod->push_dirty = true;
    }
}

/* On the device alone, never its context: a worker may be the caller. */
static bool compile_on(ID3D11Device *device, GlslcStage stage,
                       const char *glsl, D3D11Module *mod, IUnknown **shader)
{
    GlslcOptions opts = { .emit_layout = true };
    GlslcResult res;
    SpvDxbcResult dx;
    HRESULT hr = E_FAIL;
    unsigned i;

    memset(mod, 0, sizeof(*mod));
    *shader = NULL;
    memset(&res, 0, sizeof(res));
    if (!glslc_compile(stage, glsl, &opts, &res)) {
        error_report("nv2a: " D3D_NAME ": shader source refused: %s (line %d)",
                     res.error, res.error_line);
        return false;
    }
    if (!spv_to_dxbc(res.words, res.num_words, &dx)) {
        error_report("nv2a: " D3D_NAME ": shader not translated: %s", dx.error);
        glslc_result_free_words(&res);
        free(res.uniforms.members);
        free(res.push_constants.members);
        return false;
    }
    spv_block_reads(res.words, res.num_words, res.uniforms.size, &mod->reads);
    glslc_result_free_words(&res);
    switch (stage) {
    case GLSLC_STAGE_VERTEX:
        hr = ID3D11Device_CreateVertexShader(
            device, dx.bytes, dx.size, NULL,
            (ID3D11VertexShader **)shader);
        break;
    case GLSLC_STAGE_GEOMETRY:
        hr = ID3D11Device_CreateGeometryShader(
            device, dx.bytes, dx.size, NULL,
            (ID3D11GeometryShader **)shader);
        break;
    default:
        hr = ID3D11Device_CreatePixelShader(
            device, dx.bytes, dx.size, NULL,
            (ID3D11PixelShader **)shader);
        break;
    }
    mod->uniforms = res.uniforms;
    mod->push = res.push_constants;
    mod->input_mask = dx.input_mask;
    mod->input_int_mask = dx.input_int_mask;
    mod->tex_mask = dx.tex_mask;
    for (i = 0; i < SPV_DXBC_PUSH_CB; i++) {
        if (dx.cb_mask & (1u << i)) {
            mod->ubo_size = MAX(dx.cb_bytes[i], mod->uniforms.size);
        }
    }
    if (dx.cb_mask & (1u << SPV_DXBC_PUSH_CB)) {
        mod->push_size = MAX(dx.cb_bytes[SPV_DXBC_PUSH_CB], mod->push.size);
    }
    module_blocks(device, mod);
    if (stage == GLSLC_STAGE_VERTEX) {
        mod->dxbc = dx.bytes;
        mod->dxbc_size = dx.size;
    } else {
        free(dx.bytes);
    }
    if (!pgraph_d3d11_check(hr, "shader")) {
        pgraph_d3d11_module_free(mod);
        return false;
    }
    return true;
}

/* --- Stages shared between states ------------------------------------------
 * A state is three stages, and most states a game draws with differ from
 * one already built in one of them alone: a new combiner setup under the
 * same vertex program, the same pixels behind another vertex format. A
 * stage is compiled once and every state whose generator writes the same
 * source has it; each keeps its own blocks of values.
 *
 * The table is written by the draw thread and by the worker, with no lock:
 * a slot is claimed (0 to 1), filled, and published (2), and stays as it is
 * from then on. Two threads that miss the same stage at once both compile
 * it, and the second finds no harm in the first's slot. Slots are emptied
 * by the draw thread alone, when the renderer they were of is gone and the
 * worker has nothing in hand (stage_sweep). */
#define STAGE_SLOTS 2048
#define STAGE_PROBES 16

typedef struct D3D11Stage {
    retro_atomic_int_t state;
    unsigned gen;                 /* the renderer's (spec_gen) */
    GlslcStage kind;
    uint64_t hash;
    D3D11Module mod;              /* layouts, bytecode, sizes: no blocks */
    IUnknown *shader;
    ID3D11Device *device;         /* referenced */
} D3D11Stage;

static D3D11Stage stage_tab[STAGE_SLOTS];
/* for the log at shutdown: stages compiled, and stages a state was given
 * that another had compiled */
static retro_atomic_int_t stage_compiled, stage_shared;
/* a renderer went: its stages are to be let go of */
static bool stage_stale;

/* false: nothing built. *compiled: by this call, not found. */
static bool stage_get(ID3D11Device *device, unsigned gen, GlslcStage stage,
                      const char *glsl, D3D11Module *mod, IUnknown **shader,
                      unsigned *compiled, bool only_shared)
{
    uint64_t hash = xxh3_64((const uint8_t *)glsl, strlen(glsl),
                            (uint64_t)stage + 1);
    unsigned i;

    for (i = 0; i < STAGE_PROBES; i++) {
        D3D11Stage *e = &stage_tab[(hash + i) & (STAGE_SLOTS - 1)];

        if (retro_atomic_load_acquire_int(&e->state) == 2 &&
            e->hash == hash && e->gen == gen && e->device == device) {
            *mod = e->mod;
            *shader = e->shader;
            module_blocks(device, mod);
            retro_atomic_inc_int(&stage_shared);
            return true;
        }
    }
    if (only_shared) {
        memset(mod, 0, sizeof(*mod));
        *shader = NULL;
        return false;
    }
    if (!compile_on(device, stage, glsl, mod, shader)) {
        return false;
    }
    (*compiled)++;
    retro_atomic_inc_int(&stage_compiled);
    for (i = 0; i < STAGE_PROBES; i++) {
        D3D11Stage *e = &stage_tab[(hash + i) & (STAGE_SLOTS - 1)];

        if (retro_atomic_load_acquire_int(&e->state) == 0 &&
            retro_atomic_cas_int(&e->state, 0, 1)) {
            mod->shared = true;
            e->mod = *mod;
            e->mod.ubo = e->mod.push_data = NULL;
            e->mod.cb = e->mod.push_cb = NULL;
            e->shader = *shader;
            e->hash = hash;
            e->kind = stage;
            e->gen = gen;
            e->device = device;
            ID3D11Device_AddRef(device);
            retro_atomic_store_release_int(&e->state, 2);
            break;
        }
    }
    return true;
}

static void stage_release(GlslcStage stage, IUnknown *shader)
{
    switch (stage) {
    case GLSLC_STAGE_VERTEX:
        ID3D11VertexShader_Release((ID3D11VertexShader *)shader);
        break;
    case GLSLC_STAGE_GEOMETRY:
        ID3D11GeometryShader_Release((ID3D11GeometryShader *)shader);
        break;
    default:
        ID3D11PixelShader_Release((ID3D11PixelShader *)shader);
        break;
    }
}

bool pgraph_d3d11_compile(PGRAPHD3D11State *r, GlslcStage stage,
                          const char *glsl, D3D11Module *mod,
                          IUnknown **shader)
{
    return compile_on(r->device, stage, glsl, mod, shader);
}

/* 1-based index of name in the layout, -1: the shader has none */
static int uniform_loc(const GlslcLayout *l, const char *name)
{
    size_t i;

    for (i = 0; i < l->count; i++) {
        if (!strcmp(l->members[i].name, name)) {
            return (int)i + 1;
        }
    }
    return -1;
}

/* ...of one the stage reads any of. A shader names all it could have: the
 * values of the others are not worked out, nor what they would be from looked
 * at, which for one is different at every other draw. */
static int uniform_loc_read(const D3D11Module *mod, const char *name)
{
    int loc = uniform_loc(&mod->uniforms, name);

    if (loc > 0) {
        const GlslcUniform *u = &mod->uniforms.members[loc - 1];
        size_t element = 4 * u->dim_v;
        size_t stride = u->stride ? u->stride : element;

        if (!spv_reads_any(&mod->reads, u->offset,
                           u->dim_a > 1 ? u->dim_a * stride : element)) {
            return -1;
        }
    }
    return loc;
}

/* bytes, 4 to 16 of them and a multiple of 4: no call for each uniform */
static inline bool words_differ(const uint8_t *a, const uint8_t *b,
                                size_t bytes)
{
    uint32_t p, q, diff = 0;
    size_t i;

    for (i = 0; i < bytes; i += 4) {
        memcpy(&p, a + i, 4);
        memcpy(&q, b + i, 4);
        diff |= p ^ q;
    }
    return diff != 0;
}

static void uniform_write(D3D11Module *mod, const GlslcLayout *l,
                          uint8_t *block, size_t block_size, bool *dirty,
                          int loc, const void *values, size_t bytes)
{
    const GlslcUniform *u = &l->members[loc - 1];
    size_t element = 4 * u->dim_v, i, count;
    size_t stride = u->stride ? u->stride : element;
    const uint8_t *src = values;

    if (!element) {
        return;
    }
    count = MIN(bytes / element, u->dim_a ? u->dim_a : 1);
    if (count > 1 && stride == element &&
        u->offset + count * element <= block_size) {
        /* as it is in the block: the 192 constants in one go */
        if (memcmp(block + u->offset, src, count * element)) {
            memcpy(block + u->offset, src, count * element);
            *dirty = true;
        }
        return;
    }
    for (i = 0; i < count; i++) {
        size_t off = u->offset + i * stride;

        if (off + element > block_size) {
            break;
        }
        if (words_differ(block + off, src + i * element, element)) {
            memcpy(block + off, src + i * element, element);
            *dirty = true;
        }
    }
}

/* src: the values are its, and those of a section the block has already are
 * passed over (glsl/uniform-cache.h), as are the live ones without live */
static void apply_uniforms(D3D11Module *mod, const UniformInfo *info,
                           const int *locs, const void *values, size_t count,
                           const VshUniformSource *src, unsigned epoch,
                           bool live)
{
    bool has[UNISEC__COUNT] = { !live }, all = !live;
    bool had = src && mod->uni_epoch == epoch;
    size_t i;

    if (src && locs[VshUniform_c] > 0) {
        size_t at = mod->uniforms.members[locs[VshUniform_c] - 1].offset;

        if (!had) {
            vsh_rows_read(&mod->reads, at, &mod->uni_rows);
        }
        mod->ubo_dirty |= vsh_rows_write(src, &mod->uni_rows, had,
                                         mod->uni_gen[UNISEC_VSHC],
                                         mod->ubo + at);
    }
    for (i = UNISEC_LIVE + 1; had && i < UNISEC__COUNT; i++) {
        has[i] = mod->uni_gen[i] == src->gen[i] || i == UNISEC_VSHC;
        all &= has[i];
    }
    mod->uni_epoch = 0; /* holds no one's */
    if (src) {
        mod->uni_epoch = epoch;
        memcpy(mod->uni_gen, src->gen, sizeof(mod->uni_gen));
        has[UNISEC_VSHC] = true;
    }
    for (i = 0; !(had && all) && i < count; i++) {
        if (locs[i] > 0 &&
            !(src && has[(unsigned)pgraph_vsh_uniform_section[i]])) {
            uniform_write(mod, &mod->uniforms, mod->ubo, mod->ubo_size,
                          &mod->ubo_dirty, locs[i],
                          (const char *)values + info[i].val_offs,
                          info[i].size * info[i].count);
        }
    }
}

static void flush_cb(PGRAPHD3D11State *r, ID3D11Buffer *cb,
                     const uint8_t *data, const SpvReads *reads, bool *dirty)
{
#ifndef PGRAPH_KEEPS_DRAWS
    D3D11_MAPPED_SUBRESOURCE m;
#endif

    if (!cb || !*dirty) {
        return;
    }
#ifdef PGRAPH_KEEPS_DRAWS
    /* a draw takes them from here to the page the GPU reads */
#ifdef PGRAPH_D3D12
    x12_constants_read(cb, reads);
#else
    (void)reads;
#endif
    x12_constants(r->ctx, cb, data);
    *dirty = false;
#else
    if (SUCCEEDED(ID3D11DeviceContext_Map(r->ctx, (ID3D11Resource *)cb, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        spv_reads_copy(reads, m.pData, data);
        ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)cb, 0);
        *dirty = false;
    }
#endif
}

#ifdef PGRAPH_D3D9
/* Shader model 3 has no register for a vertex's number: the back feeds it
 * as an input of its own (X9_INDEX_LOCATION), which a vertex array of the
 * guest's at that location gives way to. */
static MString *vertex_number_input(MString *src)
{
    static const char decl[] = "layout(location = 15) in vec4 v15;\n";
    static const char first[] = "\nvoid main()";
    const char *s = mstring_get_str(src), *p, *m = strstr(s, first);
    MString *out;

    if (!strstr(s, "gl_VertexIndex") || !m) {
        return src;
    }
    out = mstring_from_fmt("%.*s\nlayout(location = %d) in float "
                           "x9VertexNumber;\n",
                           (int)(m - s), s, X9_INDEX_LOCATION);
    for (s = m; (p = strstr(s, "gl_VertexIndex")); s = p + 14) {
        mstring_append_fmt(out, "%.*s", (int)(p - s), s);
        mstring_append(out, "int(x9VertexNumber)");
    }
    mstring_append(out, s);
    mstring_unref(src);
    return source_replace(out, decl, "vec4 v15 = vec4(0.0, 0.0, 0.0, 1.0);\n");
}
#endif

static D3D11_PRIMITIVE_TOPOLOGY topology_for_state(const ShaderState *st)
{
#ifdef PGRAPH_D3D9
    /* no geometry stage: quads are drawn as the triangles they are
     * (draw.c), and a polygon mode is the device's fill mode */
    switch (st->geom.primitive_mode) {
    case PRIM_TYPE_QUADS:
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    case PRIM_TYPE_QUAD_STRIP:
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    default:
        break;
    }
#endif
    switch (st->geom.primitive_mode) {
    case PRIM_TYPE_POINTS:
        /* a quad an instance (points_as_quads) */
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    case PRIM_TYPE_LINES:
        return D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
    case PRIM_TYPE_LINE_LOOP:
    case PRIM_TYPE_LINE_STRIP:
        return D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
    case PRIM_TYPE_TRIANGLE_STRIP:
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    case PRIM_TYPE_QUADS:
        return D3D11_PRIMITIVE_TOPOLOGY_LINELIST_ADJ;
    case PRIM_TYPE_QUAD_STRIP:
        return D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ;
    case PRIM_TYPE_POLYGON:
        if (st->geom.polygon_front_mode == POLY_MODE_LINE) {
            return D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
        }
        /* fall through */
    default:
        /* fans are drawn as lists (draw.c) */
        return D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    }
}

/* --- The vertex stage that runs any program ----------------------------------
 * A vertex program met for the first time has no stage of its own yet, and
 * a stage is compiled for it on the worker. Until that lands its draws go
 * through one that reads the program from its block of values and runs it
 * (glsl/vsh-interpreter.inc), which is the same stage for every program
 * with the same vertex format: compiled once, and from then on no new
 * program makes a draw wait for a compiler. In the cache it is the state
 * with this for a program length and no program. */
#define VSH_RUNS_ANY (-1)

static bool binding_runs_any(const ShaderState *st)
{
    return !st->vsh.is_fixed_function &&
           st->vsh.programmable.program_length == VSH_RUNS_ANY;
}

/* false: the state has no vertex program, or is such a stage's already */
static bool runs_any_state(ShaderState *st)
{
#ifdef PGRAPH_D3D9
    /* shader model 3 has neither the integers nor the loop */
    (void)st;
    return false;
#else
    if (st->vsh.is_fixed_function || binding_runs_any(st)) {
        return false;
    }
    memset(&st->vsh.programmable, 0, sizeof(st->vsh.programmable));
    st->vsh.programmable.program_length = VSH_RUNS_ANY;
    return true;
#endif
}

static void binding_release(D3D11ShaderBinding *b);

/* The state's three stages. On the device alone (see compile_on).
 * Returns how many of them had to be compiled. only_shared: none is; the
 * state is left unbuilt unless every stage of it is there already. */
static unsigned binding_build(ID3D11Device *device, unsigned gen,
                              D3D11ShaderBinding *b, bool only_shared)
{
    unsigned compiled = 0;
    const ShaderState *st = &b->state;
#ifdef PGRAPH_D3D9
    bool need_gs = false;
#else
    bool need_gs = pgraph_glsl_need_geom(&st->geom);
#endif
    MString *src;
    int i;

    b->initialized = true;
    b->failed = true;
    b->motion = retro_atomic_load_relaxed_int(&pgraph_d3d11_motion_wanted);
    b->topology = topology_for_state(st);
    if (need_gs) {
        GenGeomGlslOptions go = { .vulkan = true };

        src = pgraph_glsl_gen_geom(&st->geom, go);
        if (b->motion) {
            src = pgraph_d3d11_motion_source(src, GLSLC_STAGE_GEOMETRY);
        }
        if (!stage_get(device, gen, GLSLC_STAGE_GEOMETRY,
                       mstring_get_str(src), &b->gsh, (IUnknown **)&b->gs,
                       &compiled, only_shared)) {
            mstring_unref(src);
            goto unbuilt;
        }
        mstring_unref(src);
    }
    {
        GenVshGlslOptions vo = { .vulkan = true, .prefix_outputs = need_gs,
                                 .ubo_binding = 0 };

#ifdef PGRAPH_D3D9
        if (binding_runs_any(st)) {
            goto unbuilt;
        }
        src = pgraph_glsl_gen_vsh_sm3(&st->vsh, vo);
#else
        if (binding_runs_any(st)) {
            if (b->motion) {
                /* nothing rewrites it to run a program twice */
                goto unbuilt;
            }
            src = pgraph_glsl_gen_vsh_interpreter_dynamic(&st->vsh, vo);
        } else {
            src = pgraph_glsl_gen_vsh(&st->vsh, vo);
        }
#endif
        if (st->geom.primitive_mode == PRIM_TYPE_POINTS) {
            src = points_as_quads(src, true, st->psh.point_sprite);
#ifdef PGRAPH_D3D9
            src = vertex_number_input(src);
#endif
        }
        if (b->motion) {
            src = pgraph_d3d11_motion_source(src, GLSLC_STAGE_VERTEX);
        }
        if (!stage_get(device, gen, GLSLC_STAGE_VERTEX,
                       mstring_get_str(src), &b->vsh, (IUnknown **)&b->vs,
                       &compiled, only_shared)) {
            mstring_unref(src);
            goto unbuilt;
        }
        mstring_unref(src);
    }
    {
        GenPshGlslOptions po = { .vulkan = true, .ubo_binding = 0,
                                 .tex_binding = 0, .depth24_float = true };

#ifdef PGRAPH_D3D9
        src = pgraph_glsl_gen_psh_sm3(&st->psh, po);
#else
        src = pgraph_glsl_gen_psh(&st->psh, po);
#endif
        /* host pixels a guest pixel as a fraction (update_uniforms) */
        src = source_replace(src, "ivec2 surfaceScale", "vec2 surfaceScale");
        if (st->geom.primitive_mode == PRIM_TYPE_POINTS) {
            src = points_as_quads(src, false, false);
        }
        if (b->motion) {
            src = pgraph_d3d11_motion_source(src, GLSLC_STAGE_FRAGMENT);
        }
        if (!stage_get(device, gen, GLSLC_STAGE_FRAGMENT,
                       mstring_get_str(src), &b->psh, (IUnknown **)&b->ps,
                       &compiled, only_shared)) {
            mstring_unref(src);
            goto unbuilt;
        }
        mstring_unref(src);
    }
    b->prev_loc = b->jitter_loc = 0;
    memset(&b->motion_last, 0, sizeof(b->motion_last));
    if (b->motion) {
        const GlslcLayout *l = &b->vsh.uniforms;
        int j = uniform_loc(l, "mvJitter");
        size_t k, m, first = l->size;

        b->prev_members = 0;
        for (k = 0; k < l->count; k++) {
            const GlslcUniform *p = &l->members[k], *c;
            size_t gap_p = l->size - p->offset, gap_c;
            int at;

            if (strncmp(p->name, "prev_", 5) ||
                (at = uniform_loc(l, p->name + 5)) <= 0 ||
                b->prev_members == D3D11_PREV_MEMBERS) {
                continue;
            }
            c = &l->members[at - 1];
            gap_c = l->size - c->offset;
            /* a member reaches to the next one */
            for (m = 0; m < l->count; m++) {
                size_t o = l->members[m].offset;

                if (o > p->offset && o - p->offset < gap_p) {
                    gap_p = o - p->offset;
                }
                if (o > c->offset && o - c->offset < gap_c) {
                    gap_c = o - c->offset;
                }
            }
            b->prev_map[b->prev_members].from = (uint32_t)c->offset;
            b->prev_map[b->prev_members].to = (uint32_t)p->offset;
            b->prev_map[b->prev_members].bytes = (uint32_t)MIN(gap_p, gap_c);
            b->prev_members++;
            first = MIN(first, p->offset);
        }
        if (j > 0 && b->prev_members) {
            b->prev_loc = (int)first;
            b->jitter_loc = (int)l->members[j - 1].offset;
        }
    }
    for (i = 0; i < VshUniform__COUNT; i++) {
        b->vsh_locs[i] = uniform_loc_read(&b->vsh, VshUniformInfo[i].name);
    }
    for (i = 0; i < PshUniform__COUNT; i++) {
        b->psh_locs[i] = uniform_loc_read(&b->psh, PshUniformInfo[i].name);
    }
#ifdef PGRAPH_D3D9
    b->tex_size_loc = uniform_loc(&b->psh.uniforms, "sm3TexSize");
#endif
    b->code_loc = b->flags_loc = 0;
    if (binding_runs_any(st)) {
        int c = uniform_loc(&b->vsh.uniforms, "vpCode");
        int f = uniform_loc(&b->vsh.uniforms, "vpFlags");

        if (c <= 0 || f <= 0 ||
            b->vsh.uniforms.members[c - 1].offset +
                VSH_INTERPRETER_FLAGS_OFFSET > b->vsh.ubo_size ||
            b->vsh.uniforms.members[f - 1].offset + 4 > b->vsh.ubo_size) {
            return compiled;
        }
        /* never 0: the block has the constants before them */
        b->code_loc = (int)b->vsh.uniforms.members[c - 1].offset;
        b->flags_loc = (int)b->vsh.uniforms.members[f - 1].offset;
    }
    b->failed = false;
    return compiled;
unbuilt:
    if (only_shared) {
        /* as it was found: asked for again, and built then */
        binding_release(b);
        b->initialized = false;
        b->failed = false;
    }
    return compiled;
}

static void binding_release(D3D11ShaderBinding *b)
{
    unsigned i;

    if (b->vs && !b->vsh.shared) {
        ID3D11VertexShader_Release(b->vs);
    }
    if (b->gs && !b->gsh.shared) {
        ID3D11GeometryShader_Release(b->gs);
    }
    if (b->ps && !b->psh.shared) {
        ID3D11PixelShader_Release(b->ps);
    }
    b->vs = NULL;
    b->gs = NULL;
    b->ps = NULL;
    pgraph_d3d11_module_free(&b->vsh);
    pgraph_d3d11_module_free(&b->gsh);
    pgraph_d3d11_module_free(&b->psh);
    for (i = 0; i < D3D11_LAYOUT_SLOTS; i++) {
        if (b->layouts[i].layout) {
            ID3D11InputLayout_Release(b->layouts[i].layout);
            b->layouts[i].layout = NULL;
        }
        b->layouts[i].key = 0;
    }
    b->layout_next = 0;
    b->initialized = false;
}

static void shader_entry_init(Lru *lru, LruNode *node, const void *state)
{
    D3D11ShaderBinding *b = container_of(node, D3D11ShaderBinding, node);

    memcpy(&b->state, state, sizeof(ShaderState));
    b->initialized = false;
    b->failed = false;
    b->drawn = false;
}

static void shader_entry_post_evict(Lru *lru, LruNode *node)
{
    PGRAPHD3D11State *r = container_of(lru, PGRAPHD3D11State, shader_cache);
    D3D11ShaderBinding *b = container_of(node, D3D11ShaderBinding, node);

    if (r->shader_binding == b) {
        r->shader_binding = NULL;
    }
    binding_release(b);
}

static bool shader_entry_compare(Lru *lru, LruNode *node, const void *key)
{
    D3D11ShaderBinding *b = container_of(node, D3D11ShaderBinding, node);

    return memcmp(&b->state, key, sizeof(ShaderState));
}

/* --- First meetings ---------------------------------------------------------
 * A state not met before is built by a worker, off the draw path, while its
 * draws go out with the canonical dynamic sibling (the same image, combiner
 * and alpha test carried in uniforms). Jobs are numbered slots: the render
 * thread fills one and passes its number through one SPSC ring, the worker
 * builds on the device (free-threaded, unlike its context) and passes the
 * number back through another, and sleeps on an eventcount in between. The
 * worker stays, idle, for the next renderer; what it finishes for a device
 * that is gone is released when it lands. Only a state whose sibling is not
 * there yet either is built where it is met. */

#define SPEC_SLOTS 16

typedef struct D3D11SpecJob {
    D3D11ShaderBinding built; /* the state in, its objects out */
    uint64_t hash;
    ID3D11Device *device;     /* held for the job */
    unsigned gen;
    bool busy;                /* the render thread's */
} D3D11SpecJob;

static D3D11SpecJob spec_jobs[SPEC_SLOTS];
static retro_spsc_t spec_in, spec_out;
static retro_eventcount_t spec_ec;
static retro_atomic_int_t spec_gen_live; /* jobs of another are skipped */
static unsigned spec_gen;
static bool spec_started;

static void spec_worker_fn(void *opaque)
{
    (void)opaque;
    for (;;) {
        uint32_t slot;
        D3D11SpecJob *job;
        int key = retro_eventcount_prepare_wait(&spec_ec);

        if (retro_spsc_read_avail(&spec_in) < sizeof(slot)) {
            retro_eventcount_commit_wait(&spec_ec, key);
            continue;
        }
        retro_eventcount_cancel_wait(&spec_ec);
        retro_spsc_read(&spec_in, &slot, sizeof(slot));
        job = &spec_jobs[slot % SPEC_SLOTS];
        if ((unsigned)retro_atomic_load_acquire_int(&spec_gen_live) ==
            job->gen) {
            binding_build(job->device, job->gen, &job->built, false);
        }
        {
#ifdef PGRAPH_KEEPS_DRAWS
            X12Waker wake = x12_waker(job->device);
#endif
            /* as many slots as the ring holds numbers: always room */
            retro_spsc_write(&spec_out, &slot, sizeof(slot));
#ifdef PGRAPH_KEEPS_DRAWS
            x12_made(&wake);
#endif
        }
    }
}

static bool spec_start(void)
{
    if (!spec_started) {
        sthread_t *thread;

        if (!retro_spsc_init(&spec_in, SPEC_SLOTS * sizeof(uint32_t)) ||
            !retro_spsc_init(&spec_out, SPEC_SLOTS * sizeof(uint32_t)) ||
            !retro_eventcount_init(&spec_ec)) {
            return false;
        }
        thread = sthread_create(spec_worker_fn, NULL);
        if (!thread) {
            return false;
        }
        sthread_detach(thread);
        spec_started = true;
    }
    return true;
}

/* a state just built: its pipeline states are made ahead */
static void binding_ahead(PGRAPHD3D11State *r, const D3D11ShaderBinding *b)
{
#ifdef PGRAPH_KEEPS_DRAWS
    ShaderState s = b->state;

    if (!b->failed) {
        x12_shaders(r->ctx, b->vs, b->gs, b->ps,
                    !pgraph_glsl_psh_canonicalize_dynamic(&s.psh) ||
                        !memcmp(&s, &b->state, sizeof(s)));
    }
#endif
}

/* What the worker finished, into the cache. r NULL: only released. */
static void spec_land(PGRAPHD3D11State *r)
{
    uint32_t slot;

    while (spec_started &&
           retro_spsc_read_avail(&spec_out) >= sizeof(slot)) {
        D3D11SpecJob *job;
        D3D11ShaderBinding *b = NULL;

        retro_spsc_read(&spec_out, &slot, sizeof(slot));
        job = &spec_jobs[slot % SPEC_SLOTS];
        if (r && job->gen == spec_gen && job->built.initialized) {
            LruNode *node = lru_lookup(&r->shader_cache, job->hash,
                                       &job->built.state);

            b = container_of(node, D3D11ShaderBinding, node);
        }
        if (b && !b->initialized) {
            b->vs = job->built.vs;
            b->gs = job->built.gs;
            b->ps = job->built.ps;
            b->vsh = job->built.vsh;
            b->gsh = job->built.gsh;
            b->psh = job->built.psh;
            memcpy(b->vsh_locs, job->built.vsh_locs, sizeof(b->vsh_locs));
            memcpy(b->psh_locs, job->built.psh_locs, sizeof(b->psh_locs));
            b->topology = job->built.topology;
            b->motion = job->built.motion;
            b->prev_loc = job->built.prev_loc;
            b->jitter_loc = job->built.jitter_loc;
            b->code_loc = job->built.code_loc;
            b->flags_loc = job->built.flags_loc;
#ifdef PGRAPH_D3D9
            b->tex_size_loc = job->built.tex_size_loc;
#endif
            b->prev_members = job->built.prev_members;
            memcpy(b->prev_map, job->built.prev_map, sizeof(b->prev_map));
            b->failed = job->built.failed;
            b->initialized = true;
            binding_ahead(r, b);
        } else {
            binding_release(&job->built);
        }
        ID3D11Device_Release(job->device);
        job->busy = false;
    }
}

/* The stages of renderers that are gone, let go of: once the worker has
 * nothing in hand, as a state it is building may have one of them. On the
 * draw thread, which alone gives the worker work. */
static void stage_sweep(void)
{
    unsigned i;

    if (!stage_stale) {
        return;
    }
    for (i = 0; i < SPEC_SLOTS; i++) {
        if (spec_jobs[i].busy) {
            return;
        }
    }
    for (i = 0; i < STAGE_SLOTS; i++) {
        D3D11Stage *e = &stage_tab[i];

        if (retro_atomic_load_acquire_int(&e->state) != 2 ||
            e->gen == spec_gen) {
            continue;
        }
        stage_release(e->kind, e->shader);
        free(e->mod.uniforms.members);
        free(e->mod.push.members);
        free(e->mod.dxbc);
        ID3D11Device_Release(e->device);
        memset(&e->mod, 0, sizeof(e->mod));
        e->shader = NULL;
        e->device = NULL;
        retro_atomic_store_release_int(&e->state, 0);
    }
    stage_stale = false;
}

/* false: every slot is taken; the state is asked for again at its next
 * draw. */
static bool spec_queue(PGRAPHD3D11State *r, uint64_t hash,
                       const ShaderState *state)
{
    D3D11SpecJob *job = NULL;
    uint32_t i;

    for (i = 0; i < SPEC_SLOTS; i++) {
        if (!spec_jobs[i].busy) {
            job = job ? job : &spec_jobs[i];
        } else if (spec_jobs[i].hash == hash &&
                   spec_jobs[i].gen == spec_gen) {
            return true; /* on its way */
        }
    }
    if (!job) {
        return false;
    }
    i = (uint32_t)(job - spec_jobs);
    memset(&job->built, 0, sizeof(job->built));
    job->built.state = *state;
    job->hash = hash;
    job->gen = spec_gen;
    job->device = r->device;
    ID3D11Device_AddRef(r->device);
    job->busy = true;
    retro_spsc_write(&spec_in, &i, sizeof(i));
    retro_eventcount_notify(&spec_ec);
    return true;
}

/* The worker has the state, or its result waits to be landed */
static bool spec_pending(uint64_t hash)
{
    unsigned i;

    for (i = 0; i < SPEC_SLOTS; i++) {
        if (spec_jobs[i].busy && spec_jobs[i].hash == hash &&
            spec_jobs[i].gen == spec_gen) {
            return true;
        }
    }
    return false;
}

#ifdef PGRAPH_KEEPS_DRAWS
static void vsh_uniform_values(PGRAPHState *pg, const VshState *vsh,
                               const int *locs, bool live);
static void psh_uniform_values(PGRAPHState *pg, const int *psh_locs,
                               PshUniformValues *psh_out);
#endif

/* states built at the draw that first met them, for the log at shutdown */
static unsigned built_at_draw;
/* ...and first meetings drawn through the stage that runs any program */
static unsigned met_through_any;

/* The program the draw has, and what of its state the stage reads beside
 * it, into the block of the stage that runs any */
static void runs_any_program(D3D11ShaderBinding *ab, const VshState *vsh)
{
    uint32_t flags = pgraph_glsl_vsh_interpreter_flags(vsh);
    uint8_t *code = ab->vsh.ubo + ab->code_loc;
    uint8_t *fl = ab->vsh.ubo + ab->flags_loc;

    if (memcmp(code, vsh->programmable.program_data,
               VSH_INTERPRETER_FLAGS_OFFSET)) {
        memcpy(code, vsh->programmable.program_data,
               VSH_INTERPRETER_FLAGS_OFFSET);
        ab->vsh.ubo_dirty = true;
    }
    if (memcmp(fl, &flags, sizeof(flags))) {
        memcpy(fl, &flags, sizeof(flags));
        ab->vsh.ubo_dirty = true;
    }
}

#ifdef PGRAPH_KEEPS_DRAWS
/* A draw whose shaders are not built, with nothing else to draw it by, on a
 * target that is not drawn again and again: kept by the back until the
 * worker is through (X12Front). What it draws with is all there but the
 * places its uniforms have. */
#define LATE_SLOTS 256

typedef struct D3D11Late {
    X12Front front;
    PGRAPHD3D11State *r;
    uint64_t hash;
    ShaderState state;
    VshUniformValues vsh;
    PshUniformValues psh;
    float jitter[4];
} D3D11Late;

/* The draw thread, from the back */
static int late_build(X12Front *f, X12Built *out)
{
    D3D11Late *l = container_of(f, D3D11Late, front);
    PGRAPHD3D11State *r = l->r;
    LruNode *node = lru_lookup(&r->shader_cache, l->hash, &l->state);
    D3D11ShaderBinding *b = container_of(node, D3D11ShaderBinding, node);
    unsigned k;

    if (!b->initialized) {
        spec_land(r);
    }
    if (!b->initialized) {
        spec_queue(r, l->hash, &l->state);
        return 0;
    }
    if (b->failed) {
        return -1;
    }
    apply_uniforms(&b->vsh, VshUniformInfo, b->vsh_locs, &l->vsh,
                   VshUniform__COUNT, NULL, 0, true);
    apply_uniforms(&b->psh, PshUniformInfo, b->psh_locs, &l->psh,
                   PshUniform__COUNT, NULL, 0, true);
    if (b->prev_loc > 0 && (size_t)b->jitter_loc + 16 <= b->vsh.ubo_size) {
        /* its first frame: where it is is where it was */
        for (k = 0; k < b->prev_members; k++) {
            memcpy(b->vsh.ubo + b->prev_map[k].to,
                   b->vsh.ubo + b->prev_map[k].from, b->prev_map[k].bytes);
        }
        memcpy(b->vsh.ubo + b->jitter_loc, l->jitter, sizeof(l->jitter));
    }
    /* the next draw's own go to its buffer whole */
    b->vsh.ubo_dirty = b->psh.ubo_dirty = true;
    out->vs = b->vs;
    out->gs = b->gs;
    out->ps = b->ps;
    out->input_mask = b->vsh.input_mask;
    out->cb[0] = b->vsh.ubo;
    out->cb_size[0] = b->vsh.cb ? b->vsh.ubo_size : 0;
    out->cb[1] = b->psh.ubo;
    out->cb_size[1] = b->psh.cb ? b->psh.ubo_size : 0;
    return 1;
}

static D3D11ShaderBinding *late_binding(PGRAPHD3D11State *r,
                                        D3D11ShaderBinding *b, uint64_t hash)
{
    spec_queue(r, hash, &b->state);
    b->topology = topology_for_state(&b->state);
    b->vsh.input_mask = ~0u; /* not known: every array the draw has */
    r->sibling_retry = true;
    r->late_bound = true;
    return b;
}

/* The bound state's values for the draw, which the back keeps it with */
static void late_bind(PGRAPHState *pg, D3D11ShaderBinding *b)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    int locs[MAX(VshUniform__COUNT, PshUniform__COUNT)];
    D3D11Late *l = NULL;
    unsigned i;

    for (i = 0; i < LATE_SLOTS && !l; i++) {
        if (!r->late[i].front.refs) {
            l = &r->late[i];
        }
    }
    if (!l) {
        x12_settle(r->ctx);
        l = &r->late[0];
    }
    for (i = 0; i < ARRAY_SIZE(locs); i++) {
        locs[i] = 1;
    }
    l->front.build = late_build;
    l->r = r;
    l->state = b->state;
    l->hash = xxh3_64((const uint8_t *)&l->state, sizeof(l->state), 0);
    vsh_uniform_values(pg, &b->state.vsh, locs, true);
    psh_uniform_values(pg, locs, &l->psh);
    l->vsh = r->vsh_uni_src.values;
    memset(l->jitter, 0, sizeof(l->jitter));
    if (r->motion && r->color_binding) {
        pgraph_d3d11_motion_jitter(r, &l->jitter[0], &l->jitter[1]);
        memcpy(r->color_binding->mv_jitter, l->jitter, sizeof(float) * 2);
        l->jitter[0] *= 2.0f / (float)(SURF_W(r->color_binding));
        l->jitter[1] *= 2.0f / (float)(SURF_H(r->color_binding));
    }
    x12_late_shaders(r->ctx, &l->front);
    ID3D11DeviceContext_IASetPrimitiveTopology(r->ctx, b->topology);
}
#endif

/* The binding to draw an unbuilt state with. */
static D3D11ShaderBinding *binding_first_meeting(PGRAPHD3D11State *r,
                                                 D3D11ShaderBinding *b,
                                                 uint64_t hash)
{
    ShaderState sib = b->state;
    int64_t from;

#ifdef PGRAPH_D3D9
    /* The dynamic siblings need more registers than shader model 3 has:
     * a state is built where it is first met */
    (void)sib;
    (void)hash;
    from = cost_now();
    built_at_draw += !!binding_build(r->device, spec_gen, b, false);
    pgraph_d3d11_cost(COST_SHADERS, from);
    return b;
#endif
    if (spec_start()) {
        const ShaderState own = b->state;
        bool cover = pgraph_glsl_psh_canonicalize_dynamic(&sib.psh);
        uint64_t sh = xxh3_64((const uint8_t *)&sib, sizeof(sib), 0);
        bool waited_for = spec_pending(hash);
        LruNode *node;

        if (cover) {
            /* b was the last one looked up: not the one this evicts */
            D3D11ShaderBinding *sb;

            node = lru_lookup(&r->shader_cache, sh, &sib);
            sb = container_of(node, D3D11ShaderBinding, node);
            if (sb->initialized && !sb->failed) {
                spec_queue(r, hash, &own);
                r->sibling_retry = true;
                return sb;
            }
            cover = !sb->initialized;
        }
        if (!waited_for) {
            /* every stage of it may be another state's already */
            binding_build(r->device, spec_gen, b, true);
            if (b->initialized) {
                binding_ahead(r, b);
                return b;
            }
        }
        if (!r->motion && runs_any_state(&sib)) {
            /* ...or its pixels' are, under the stage that runs any vertex
             * program */
            uint64_t ah = xxh3_64((const uint8_t *)&sib, sizeof(sib), 0);
            D3D11ShaderBinding *ab;

            node = lru_lookup(&r->shader_cache, ah, &sib);
            ab = container_of(node, D3D11ShaderBinding, node);
            if (ab->initialized && ab->motion != r->motion) {
                binding_release(ab);
                ab->initialized = false;
            }
            if (!ab->initialized && !spec_pending(ah)) {
                binding_build(r->device, spec_gen, ab, true);
            }
            if (ab->initialized && !ab->failed) {
                binding_ahead(r, ab);
                spec_queue(r, hash, &own);
                runs_any_program(ab, &own.vsh);
                met_through_any += !waited_for;
                r->sibling_retry = true;
                return ab;
            }
            if (!ab->initialized) {
                spec_queue(r, ah, &sib);
            }
            /* the lookups above may have moved it */
            node = lru_lookup(&r->shader_cache, hash, &own);
            b = container_of(node, D3D11ShaderBinding, node);
        }
        if (cover) {
            sib = own;
            pgraph_glsl_psh_canonicalize_dynamic(&sib.psh);
            spec_queue(r, sh, &sib);
        }
#ifdef PGRAPH_KEEPS_DRAWS
        if (pgraph_d3d11_may_leave_out(r)) {
            spec_queue(r, hash, &own);
            return NULL;
        }
        /* the draw is kept until the worker has built it */
        return late_binding(r, b, hash);
#endif
    }
    from = cost_now();
    built_at_draw += !!binding_build(r->device, spec_gen, b, false);
    pgraph_d3d11_cost(COST_SHADERS, from);
    binding_ahead(r, b);
    return b;
}

/* XEMU_D3D_VSH_ANY=1, for the tests: every draw with a vertex program goes
 * through the stage that runs any, built where it is first asked for. */
static bool runs_any_always;

static D3D11ShaderBinding *runs_any_instead(PGRAPHD3D11State *r,
                                            D3D11ShaderBinding *b)
{
    ShaderState any = b->state;
    const VshState vsh = b->state.vsh;
    D3D11ShaderBinding *ab;
    LruNode *node;

    if (b->code_loc) {
        /* a first meeting's: its program is in already */
        return b;
    }
    if (!runs_any_state(&any)) {
        return b;
    }
    node = lru_lookup(&r->shader_cache,
                      xxh3_64((const uint8_t *)&any, sizeof(any), 0), &any);
    ab = container_of(node, D3D11ShaderBinding, node);
    if (ab->initialized && ab->motion != r->motion) {
        binding_release(ab);
    }
    if (!ab->initialized) {
        binding_build(r->device, spec_gen, ab, false);
    }
    if (ab->failed) {
        return ab;
    }
    runs_any_program(ab, &vsh);
    met_through_any++;
    r->sibling_retry = true;
    return ab;
}

/* The draw's values of the uniforms the vertex stage can have, those with a
 * place in locs, in vsh_uni_src */
static void vsh_uniform_values(PGRAPHState *pg, const VshState *vsh,
                               const int *locs, bool live)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    pgraph_vsh_uniform_source_refresh(pg, &r->vsh_uni_src, vsh, locs, live);
    r->vsh_uni_src.values.pointScale[0] = (float)r->scale8 / 256.0f;
}

/* ... and the pixel stage */
static void psh_uniform_values(PGRAPHState *pg, const int *psh_locs,
                               PshUniformValues *psh_out)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    int i;

    pgraph_glsl_set_psh_uniform_values(pg, psh_locs, psh_out);
    for (i = 0; i < 4; i++) {
        psh_out->texScale[i] = r->texture_scale[i];
    }
    if (psh_locs[PshUniform_surfaceScale] != -1 ||
        psh_locs[PshUniform_clipRegion] != -1) {
        /* the generators' values are for a whole scale, the next above
         * the surfaces' own: in host pixels as they are, the scale itself
         * as the two floats the stage reads here */
        unsigned whole = pg->surface_scale_factor ? pg->surface_scale_factor
                                                  : 1;
        int j;

        for (i = 0; psh_locs[PshUniform_surfaceScale] != -1 && i < 2; i++) {
            float f = (float)(psh_out->surfaceScale[0][i] / (int)whole) *
                      (float)r->scale8 / 256.0f;

            memcpy(&psh_out->surfaceScale[0][i], &f, 4);
        }
        if (psh_locs[PshUniform_clipRegion] != -1 &&
            r->scale8 != whole << 8) {
            for (i = 0; i < 8; i++) {
                for (j = 0; j < 4; j++) {
                    psh_out->clipRegion[i][j] = (int)d3d_scale(
                        r->scale8,
                        (unsigned)psh_out->clipRegion[i][j] / whole);
                }
            }
        }
    }
}

/* Whether the module holds the values of these inputs already */
static bool uniforms_held(PGRAPHD3D11State *r, D3D11Module *mod,
                          const UniformInputs *in)
{
    bool same = uniform_inputs_same(&mod->inputs, in) &&
                mod->inputs_epoch == r->uni_epoch;

    mod->inputs_epoch = r->uni_epoch;
    return same;
}

/* What of its block the vertex stage reads for this draw. (Direct3D 9's may
 * have a loop's turns one after the other, whatever number there is.) */
static const SpvReads *vsh_reads(D3D11ShaderBinding *b)
{
    D3D11Module *mod = &b->vsh;
    VshLitReads *lit = &mod->lit;
    unsigned i;

    if (!lit->known) {
        int loc = b->vsh_locs[VshUniform_lightMode];

#ifdef PGRAPH_D3D9
        loc = -1;
#endif
        lit->mode = loc > 0 ? mod->uniforms.members[loc - 1].offset
                            : VSH_LIT_NONE;
        if (loc > 0 && !spv_reads_any(&mod->reads, lit->mode, 4)) {
            lit->mode = VSH_LIT_NONE;
        }
        for (i = 0; i < VSH_LIGHT_TABLES; i++) {
            loc = b->vsh_locs[pgraph_vsh_light_tables[i]];
            lit->at[i] = loc > 0 ? mod->uniforms.members[loc - 1].offset
                                 : VSH_LIT_NONE;
        }
        lit->known = true;
    }
    return pgraph_vsh_reads_lit(lit, &mod->reads, mod->ubo);
}

static void update_uniforms(PGRAPHState *pg, D3D11ShaderBinding *b)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    UniformInputs in;
    bool live;
    int i;

    pgraph_vsh_uniform_inputs(pg, &b->state.vsh, b->vsh_locs, &in);
    uniform_input(&in, r->scale8);
    live = !uniforms_held(r, &b->vsh, &in);
    vsh_uniform_values(pg, &b->state.vsh, b->vsh_locs, live);
    apply_uniforms(&b->vsh, VshUniformInfo, b->vsh_locs,
                   &r->vsh_uni_src.values, VshUniform__COUNT,
                   &r->vsh_uni_src, r->uni_epoch, live);
    if (b->prev_loc > 0 && r->color_binding &&
        (size_t)b->jitter_loc + 16 <= b->vsh.ubo_size) {
        /* the constants this draw had a frame ago behind its own, and the
         * frame's jitter in clip space */
        size_t n = (size_t)b->prev_loc;
        bool same;
        const uint8_t *was = pgraph_d3d11_motion_prev(
            r, b, pgraph_motion_geometry(pg), b->vsh.ubo, n, &b->motion_last,
            b->vsh.ubo_dirty, &same);
        float j[4] = { 0, 0, 0, 0 };
        unsigned k;

        pgraph_d3d11_motion_jitter(r, &j[0], &j[1]);
        memcpy(r->color_binding->mv_jitter, j, sizeof(float) * 2);
        j[0] *= 2.0f / (float)(SURF_W(r->color_binding));
        j[1] *= 2.0f / (float)(SURF_H(r->color_binding));
        for (k = 0; !same && k < b->prev_members; k++) {
            uint8_t *to = b->vsh.ubo + b->prev_map[k].to;
            const uint8_t *from = was + b->prev_map[k].from;
            size_t bytes = b->prev_map[k].bytes;

            if (b->prev_map[k].from + bytes <= n &&
                b->prev_map[k].to + bytes <= b->vsh.ubo_size &&
                memcmp(to, from, bytes)) {
                memcpy(to, from, bytes);
                b->vsh.ubo_dirty = true;
            }
        }
        if (memcmp(b->vsh.ubo + b->jitter_loc, j, sizeof(j))) {
            memcpy(b->vsh.ubo + b->jitter_loc, j, sizeof(j));
            b->vsh.ubo_dirty = true;
        }
    } else {
        b->motion_last.frame = 0;
    }
    pgraph_psh_uniform_inputs(pg, b->psh_locs, &in);
    uniform_input(&in, r->scale8);
    for (i = 0; b->psh_locs[PshUniform_texScale] != -1 && i < 4; i++) {
        uniform_input_float(&in, r->texture_scale[i]);
    }
    if (!uniforms_held(r, &b->psh, &in)) {
        PshUniformValues psh_values;

        psh_uniform_values(pg, b->psh_locs, &psh_values);
        apply_uniforms(&b->psh, PshUniformInfo, b->psh_locs, &psh_values,
                       PshUniform__COUNT, NULL, 0, true);
    }
#ifdef PGRAPH_D3D9
    if (b->tex_size_loc > 0) {
        uniform_write(&b->psh, &b->psh.uniforms, b->psh.ubo, b->psh.ubo_size,
                      &b->psh.ubo_dirty, b->tex_size_loc, r->texture_size,
                      sizeof(r->texture_size));
    }
#endif
    if (b->vsh.ubo_dirty) {
        flush_cb(r, b->vsh.cb, b->vsh.ubo, vsh_reads(b), &b->vsh.ubo_dirty);
    }
    flush_cb(r, b->psh.cb, b->psh.ubo, &b->psh.reads, &b->psh.ubo_dirty);
}

void pgraph_d3d11_bind_shaders(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11ShaderBinding *b = r->shader_binding;
    ID3D11Buffer *none = NULL;

#ifdef PGRAPH_KEEPS_DRAWS
    bool late = r->late_bound;

    r->late_bound = false;
#else
    const bool late = false;
#endif

    if (!b || r->sibling_retry || r->shader_gen != pgraph_glsl_dynamic_gen ||
        pgraph_glsl_check_shader_state_dirty(pg, &b->state)) {
        ShaderFound *found = pgraph_glsl_find_shader_state(pg);
        uint64_t hash = found->hash;
        LruNode *node = found->owner;

        if (node && node->hash == hash &&
            lru_is_node_in_use(&r->shader_cache, node)) {
            lru_use_node(&r->shader_cache, node);
        } else {
            node = lru_lookup(&r->shader_cache, hash, &found->state);
            found->owner = node;
        }

        /* The registers it was made from are what the next draw's are
         * compared with. Whoever draws with another state's shaders has
         * the next draw look again (sibling_retry). */
        pgraph_clear_dirty_reg_map(pg);
        r->shader_gen = pgraph_glsl_dynamic_gen;
        r->sibling_retry = false;
        b = container_of(node, D3D11ShaderBinding, node);
        if (b->initialized && b->motion != r->motion) {
            /* built before the upscaler came or went */
            binding_release(b);
        }
        if (!b->initialized) {
            spec_land(r);
            if (!b->initialized) {
                b = binding_first_meeting(r, b, hash);
            }
        }
        if (!b) {
            /* being built, and the draw is left out */
            r->shader_binding = NULL;
            return;
        }
        if (runs_any_always && !r->motion && !b->failed) {
            b = runs_any_instead(r, b);
#ifdef PGRAPH_KEEPS_DRAWS
            r->late_bound = false; /* built, whatever it stands in for */
#endif
        }
        b->drawn = true;
#ifdef PGRAPH_KEEPS_DRAWS
        if (r->late_bound) {
            r->shader_binding = b;
            late_bind(pg, b);
            return;
        }
#endif
        if (b != r->shader_binding || late) {
            r->shader_binding = b;
            if (!b->failed) {
                ID3D11DeviceContext_VSSetShader(r->ctx, b->vs, NULL, 0);
                ID3D11DeviceContext_GSSetShader(r->ctx, b->gs, NULL, 0);
                ID3D11DeviceContext_PSSetShader(r->ctx, b->ps, NULL, 0);
                ID3D11DeviceContext_VSSetConstantBuffers(
                    r->ctx, 0, 1, b->vsh.cb ? &b->vsh.cb : &none);
                ID3D11DeviceContext_PSSetConstantBuffers(
                    r->ctx, 0, 1, b->psh.cb ? &b->psh.cb : &none);
                ID3D11DeviceContext_IASetPrimitiveTopology(r->ctx,
                                                           b->topology);
            }
        }
    }
    if (!b->failed) {
        update_uniforms(pg, b);
    }
}

#ifdef PGRAPH_KEEPS_DRAWS
/* The bound shaders are built but their pipeline state with the draw's
 * state is still being made (x12_pso_ready): the canonical sibling's
 * shaders for this draw, as while the shaders themselves are built. False
 * when there is none ready, and the draw makes the pipeline state. */
bool pgraph_d3d11_bind_sibling(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11ShaderBinding *b = r->shader_binding, *sb;
    ID3D11Buffer *none = NULL;
    ShaderState sib = b->state;
    LruNode *node;

    if (!pgraph_glsl_psh_canonicalize_dynamic(&sib.psh)) {
        return false;
    }
    node = lru_lookup(&r->shader_cache,
                      xxh3_64((const uint8_t *)&sib, sizeof(sib), 0), &sib);
    sb = container_of(node, D3D11ShaderBinding, node);
    if (sb == b || !sb->initialized || sb->failed ||
        sb->motion != r->motion) {
        return false;
    }
    r->shader_binding = sb;
    r->sibling_retry = true;
    ID3D11DeviceContext_VSSetShader(r->ctx, sb->vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(r->ctx, sb->gs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(r->ctx, sb->ps, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(
        r->ctx, 0, 1, sb->vsh.cb ? &sb->vsh.cb : &none);
    ID3D11DeviceContext_PSSetConstantBuffers(
        r->ctx, 0, 1, sb->psh.cb ? &sb->psh.cb : &none);
    ID3D11DeviceContext_IASetPrimitiveTopology(r->ctx, sb->topology);
    update_uniforms(pg, sb);
    return true;
}
#endif

/* --- Seeds ------------------------------------------------------------------
 * The states a game was seen drawing with are kept in its seed file
 * (pgraph/seed.h) and built on the worker when it is next played, from its
 * first frames on: a draw then finds its state built instead of building
 * it. What a session drew is added to the file when the renderer goes. */

#define SEED_CAP 4096
/* fewer than the cache holds: a seed never pushes out what is drawn with */
#define SEED_QUEUE_MAX (SHADER_CACHE_ENTRIES * 3 / 4)

static ShaderState *seed_states;
static unsigned seed_count, seed_next;
static bool seed_read, seed_title_read;
static unsigned seed_built_ahead;

/* a seed's states into the queue, newest first; with covers, what covers
 * them instead: one dynamic sibling draws for many states */
static unsigned seed_take(GHashTable *seen, const ShaderState *from,
                          unsigned n, bool covers, bool any, unsigned out,
                          unsigned limit)
{
    unsigned i;

    for (i = n; i-- > 0 && out < limit;) {
        ShaderState st = from[i];

        if (covers && !pgraph_glsl_psh_canonicalize_dynamic(&st.psh)) {
            continue;
        }
        if (any && !runs_any_state(&st)) {
            continue;
        }
#ifdef PGRAPH_D3D9
        if (binding_runs_any(&st)) {
            continue;
        }
        /* a cover another renderer kept: shader model 3 has no stage that
         * works a combiner out as it runs, and no draw here asks for one */
        if (st.psh.combiner_dynamic || st.psh.alpha_dynamic) {
            continue;
        }
#endif
        if (pgraph_seed_hash_set_add(
                seen, xxh3_64((const uint8_t *)&st, sizeof(st), 0))) {
            seed_states[out++] = st;
        }
    }
    return out;
}

/* What the game was seen drawing with here (its seed file), then what the
 * dictionary the core carries has for it: the states are the generators',
 * the same whichever renderer met them, so a game is built ahead from its
 * first play on. title: what the dictionary has for the title that runs,
 * asked for once that is known. */
static void seed_load(bool title)
{
    unsigned n = 0, nd = 0, i, out = 0;
#ifndef PGRAPH_D3D9
    unsigned any;
#endif
    ShaderState *local = title ? NULL
                               : pgraph_seed_read(PGRAPH_SEED_D3D_STATES,
                                                  sizeof(ShaderState), &n);
    ShaderState *dict = title
        ? pgraph_seed_title_read(PGRAPH_SEED_VK_STATES, sizeof(ShaderState),
                                 &nd)
        : pgraph_seed_dict_read(PGRAPH_SEED_VK_STATES, sizeof(ShaderState),
                                &nd);
    GHashTable *seen;

    if (!local) {
        n = 0;
    }
    if (!dict) {
        nd = 0;
    }
    if (!n && !nd) {
        g_free(local);
        g_free(dict);
        return;
    }
    for (i = 0; i < nd; i++) {
        pgraph_glsl_psh_migrate_seed(&dict[i].psh);
    }
    seen = pgraph_seed_hash_set_new();
    seed_states = g_malloc_n(SEED_QUEUE_MAX, sizeof(ShaderState));
#ifndef PGRAPH_D3D9
    /* ...under the stage that runs any vertex program, for the programs
     * neither names */
    out = seed_take(seen, local, n, true, true, out, SEED_QUEUE_MAX / 16);
    out = seed_take(seen, dict, nd, true, true, out, SEED_QUEUE_MAX / 8);
    any = out;
    out = seed_take(seen, local, n, true, false, out,
                    any + SEED_QUEUE_MAX / 4);
    out = seed_take(seen, dict, nd, true, false, out,
                    any + SEED_QUEUE_MAX / 2);
#endif
    out = seed_take(seen, local, n, false, false, out, SEED_QUEUE_MAX);
    out = seed_take(seen, dict, nd, false, false, out, SEED_QUEUE_MAX);
    g_hash_table_destroy(seen);
    g_free(local);
    g_free(dict);
    seed_built_ahead += out;
    seed_count = out;
    seed_next = 0;
}

void pgraph_d3d11_seed_service(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    stage_sweep();
    if (!g_config.perf.shader_seeding) {
        return;
    }
#ifdef PGRAPH_KEEPS_DRAWS
    x12_ahead(r->ctx);
#endif
    if (!seed_read && pgraph_seed_game_tag()) {
        seed_read = true;
#ifdef PGRAPH_KEEPS_DRAWS
        x12_seed_load(r->device, 0);
#endif
        seed_load(false);
    } else if (seed_read && !seed_states && !seed_title_read &&
               pgraph_seed_title_known()) {
        /* a stage the queue before it built is found, not built again */
        seed_title_read = true;
#ifdef PGRAPH_KEEPS_DRAWS
        x12_seed_load(r->device, 1);
#endif
        seed_load(true);
    }
    if (!seed_states || !spec_start()) {
        return;
    }
    spec_land(r);
    while (seed_next < seed_count) {
        const ShaderState *st = &seed_states[seed_next];

        if (!spec_queue(r, xxh3_64((const uint8_t *)st, sizeof(*st), 0),
                        st)) {
            return; /* the worker is busy: the rest next frame */
        }
        seed_next++;
    }
    g_free(seed_states);
    seed_states = NULL;
}

static void seed_collect(Lru *lru, LruNode *node, void *opaque)
{
    D3D11ShaderBinding *b = container_of(node, D3D11ShaderBinding, node);
    GArray *states = opaque;

    /* not what stood in for a state: made from the state when it is read */
    if (b->initialized && !b->failed && b->drawn &&
        !binding_runs_any(&b->state) && !b->state.psh.combiner_dynamic) {
        g_array_append_val(states, b->state);
    }
}

void pgraph_d3d11_seed_write(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    GArray *states;
    unsigned total = 0;

    if (!g_config.perf.shader_seeding) {
        return;
    }
    states = g_array_new(FALSE, FALSE, sizeof(ShaderState));
    lru_visit_active(&r->shader_cache, seed_collect, states);
    if (states->len) {
        unsigned added = pgraph_seed_merge(PGRAPH_SEED_D3D_STATES,
                                           sizeof(ShaderState), states->data,
                                           states->len, SEED_CAP, &total);

        info_report("nv2a: " D3D_NAME ": shader seed: %u states (%u new), "
                    "%u built ahead, %u built at a draw; "
                    "%d stages compiled, %d shared; "
                    "%u first drawn through the stage for any program",
                    total, added, seed_built_ahead, built_at_draw,
                    retro_atomic_load_relaxed_int(&stage_compiled),
                    retro_atomic_load_relaxed_int(&stage_shared),
                    met_through_any);
    }
    g_array_free(states, TRUE);
#ifdef PGRAPH_KEEPS_DRAWS
    x12_seed_write(r->device);
#endif
}

void pgraph_d3d11_init_shaders(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    int i;

    pgraph_glsl_forget_shader_states();
    lru_init(&r->shader_cache);
    r->shader_entries = g_malloc0_n(SHADER_CACHE_ENTRIES,
                                    sizeof(D3D11ShaderBinding));
    for (i = 0; i < SHADER_CACHE_ENTRIES; i++) {
        lru_add_free(&r->shader_cache, &r->shader_entries[i].node);
    }
    pgraph_d3d11_uniforms_flush(r);
    r->shader_cache.init_node = shader_entry_init;
    r->shader_cache.compare_nodes = shader_entry_compare;
    r->shader_cache.post_node_evict = shader_entry_post_evict;
    r->shader_binding = NULL;
    r->sibling_retry = false;
#ifdef PGRAPH_KEEPS_DRAWS
    r->late = g_malloc0_n(LATE_SLOTS, sizeof(*r->late));
    r->late_bound = false;
#endif
    retro_eventcount_init(&r->seed_writeback_complete);
    retro_atomic_store_relaxed_int(&r->seed_writeback_pending, 0);
    spec_gen++;
    retro_atomic_store_release_int(&spec_gen_live, (int)spec_gen);
    spec_land(NULL);
    stage_stale = true;
    stage_sweep();
    {
        const char *e = getenv("XEMU_D3D_VSH_ANY");

        runs_any_always = e && e[0] == '1';
    }
}

void pgraph_d3d11_finalize_shaders(PGRAPHState *pg)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;

    pgraph_d3d11_seed_write(pg);
    retro_eventcount_free(&r->seed_writeback_complete);
    g_free(seed_states);
    seed_states = NULL;
    seed_read = seed_title_read = false;
    seed_built_ahead = seed_count = built_at_draw = met_through_any = 0;
    retro_atomic_store_relaxed_int(&stage_compiled, 0);
    retro_atomic_store_relaxed_int(&stage_shared, 0);
    /* what is queued is skipped, what is being built lands later */
    spec_gen++;
    retro_atomic_store_release_int(&spec_gen_live, (int)spec_gen);
    spec_land(NULL);
    lru_flush(&r->shader_cache);
    stage_stale = true;
    stage_sweep();
    g_free(r->shader_entries);
#ifdef PGRAPH_KEEPS_DRAWS
    g_free(r->late);
    r->late = NULL;
#endif
    r->shader_entries = NULL;
    r->shader_binding = NULL;
}
