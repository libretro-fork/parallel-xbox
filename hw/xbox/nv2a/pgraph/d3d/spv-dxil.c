/*
 * SPIR-V to DXIL: see spv-dxil.h.
 *
 * The walk over the SPIR-V module and the LLVM module it makes are
 * spv-llvm.h's, shared with Metal's AIR. Here is what is Direct3D's: the
 * dx.op functions, signatures, resources and their metadata, the LLVM 3.7
 * records of a DXIL module, and the container.
 *
 * C89, no dependency but the C library and the SPIR-V header.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "spv-dxil.h"
#include "spv-dxbc.h"

#include <stddef.h>
#include <stdint.h>

#define MAX_SIG 40

typedef struct Sig {
    const char *name;
    uint32_t index, sysval, ctype, reg, mask, rw;
    uint8_t kind, interp, cols;
} Sig;

#define TY_MAX_EL 13
#define SPV_LLVM_RESULT SpvDxilResult
#define SPV_LLVM_FIELDS \
    Sig isig[MAX_SIG], osig[MAX_SIG]; \
    unsigned n_isig, n_osig; \
    uint32_t outs[MAX_SIG]; \
    uint32_t out_sig[MAX_SIG]; \
    unsigned n_outs; \
    int pos_read; \
    /* resources: handles made in the prefix, by binding */ \
    V cb_handle[SPV_DXIL_MAX_CB]; \
    V tex_handle[SPV_DXIL_MAX_TEX], smp_handle[SPV_DXIL_MAX_TEX]; \
    uint8_t tex_kind[SPV_DXIL_MAX_TEX], tex_int[SPV_DXIL_MAX_TEX]; \
    unsigned n_srv, n_smp, n_cb; \
    uint8_t srv_bind[SPV_DXIL_MAX_TEX], cb_bind[SPV_DXIL_MAX_CB];
#include "spv-llvm.h"

#define REG_POSITION   0u
#define REG_VARYING(l) (1u + (l))
#define REG_FRONTFACE  30u
#define REG_VERTEXID   16u
#define MAX_VARYING    28u

/* DXIL operation numbers, beside those of spv-llvm.h */
enum {
    DX_LOAD_INPUT = 4, DX_STORE_OUTPUT = 5, DX_CREATE_HANDLE = 57,
    DX_CBUFFER_LOAD = 59, DX_SAMPLE = 60, DX_SAMPLE_BIAS = 61,
    DX_SAMPLE_LEVEL = 62, DX_TEXTURE_LOAD = 66, DX_GET_DIMENSIONS = 72,
    DX_DISCARD = 82, DX_EMIT_STREAM = 97, DX_CUT_STREAM = 98
};

/* --- The module ------------------------------------------------------------- */

static void write_metadata(Mod *m)
{
    size_t i;
    unsigned k;

    block_enter(&m->bits, 15, 3);
    for (i = 0; i < m->nmd; i++) {
        const Md *d = &m->md[i];

        switch (d->kind) {
        case MD_STR:
            rec_str(m, d->str);
            rec_emit(m, 1);
            break;
        case MD_VAL:
            rec_push(m, d->a);
            rec_push(m, value_number(m, d->b));
            rec_emit(m, 2);
            break;
        case MD_NODE:
            for (k = 0; k < d->n; k++) {
                rec_push(m, m->mdo[d->a + k]);
            }
            rec_emit(m, 3);
            break;
        default:
            break;
        }
    }
    /* named nodes take no id: after everything they name */
    for (i = 0; i < m->nmd; i++) {
        const Md *d = &m->md[i];

        if (d->kind != MD_NAMED) {
            continue;
        }
        rec_str(m, d->str);
        rec_emit(m, 4);
        for (k = 0; k < d->n; k++) {
            rec_push(m, m->mdo[d->a + k] - 1);
        }
        rec_emit(m, 10);
    }
    block_end(&m->bits);
}

/* A metadata id as the stream numbers them: named nodes do not count */
static void md_renumber(Mod *m)
{
    uint32_t *map, next = 0;
    size_t i;

    map = (uint32_t *)calloc(m->nmd + 1, sizeof(uint32_t));
    if (!map) {
        m->oom = 1;
        return;
    }
    for (i = 0; i < m->nmd; i++) {
        if (m->md[i].kind != MD_NAMED) {
            map[i + 1] = ++next;
        }
    }
    for (i = 0; i < m->nmdo; i++) {
        m->mdo[i] = map[m->mdo[i]];
    }
    free(map);
}

static void write_module(Mod *m)
{
    Bits *b = &m->bits;
    size_t i;
    /* every constant exists before the first value is numbered */
    V force0 = c_i32(m, 0), force1 = c_i32(m, 1);

    (void)force0;
    (void)force1;
    md_renumber(m);
    bits_byte(b, 'B');
    bits_byte(b, 'C');
    bits_byte(b, 0xc0);
    bits_byte(b, 0xde);
    b->width = 2;
    block_enter(b, 8, 3);
    rec1(m, 1, 1); /* VERSION: operands are relative */
    write_types(m);
    rec_str(m, "dxil-ms-dx");
    rec_emit(m, 2);
    rec_str(m, "e-m:e-p:32:32-i1:32-i8:32-i16:32-i32:32-i64:64-f16:32-"
               "f32:32-f64:64-n8:16:32:64");
    rec_emit(m, 3);
    for (i = 0; i < m->nfn; i++) {
        rec_push(m, m->fn[i].type);
        rec_push(m, 0);
        rec_push(m, m->fn[i].body ? 0 : 1);
        rec_push(m, 0);
        rec_push(m, 0);
        rec_push(m, 0);
        rec_push(m, 0);
        rec_push(m, 0);
        rec_push(m, 0);
        rec_push(m, 0);
        rec_emit(m, 8);
    }
    write_constants(m);
    write_metadata(m);
    block_enter(b, 14, 4); /* VALUE_SYMTAB */
    for (i = 0; i < m->nfn; i++) {
        rec_push(m, i);
        rec_str(m, m->fn[i].name);
        rec_emit(m, 1);
    }
    block_end(b);
    write_function(m);
    block_end(b);
}

static void mod_init(Mod *m)
{
    uint32_t el[5];
    uint32_t i8p;

    memset(m, 0, sizeof(*m));
    m->t_void = ty_simple(m, T_VOID, 0, 0);
    m->t_float = ty_simple(m, T_FLOAT, 0, 0);
    m->t_i32 = ty_simple(m, T_INT, 32, 0);
    m->t_i1 = ty_simple(m, T_INT, 1, 0);
    m->t_i8 = ty_simple(m, T_INT, 8, 0);
    m->t_i64 = ty_simple(m, T_INT, 64, 0);
    m->t_meta = ty_simple(m, T_META, 0, 0);
    i8p = ty_ptr(m, m->t_i8);
    m->t_handle = ty_list(m, T_STRUCT, "dx.types.Handle", 0, 1, &i8p);
    el[0] = el[1] = el[2] = el[3] = m->t_float;
    el[4] = m->t_i32;
    m->t_cbret_f = ty_list(m, T_STRUCT, "dx.types.CBufRet.f32", 0, 4, el);
    m->t_resret_f = ty_list(m, T_STRUCT, "dx.types.ResRet.f32", 0, 5, el);
    el[0] = el[1] = el[2] = el[3] = m->t_i32;
    m->t_cbret_i = ty_list(m, T_STRUCT, "dx.types.CBufRet.i32", 0, 4, el);
    m->t_resret_i = ty_list(m, T_STRUCT, "dx.types.ResRet.i32", 0, 5, el);
    m->t_dims = ty_list(m, T_STRUCT, "dx.types.Dimensions", 0, 4, el);
    m->main_fn = fn_add(m, "main", ty_list(m, T_FUNC, NULL, m->t_void, 0, el),
                        1);
    /* the first value of a GEP and the size of an alloca */
    c_i32(m, 0);
    c_i32(m, 1);
}

static V e_extract(Mod *m, uint32_t type, V agg, unsigned idx)
{
    uint32_t o[2];

    o[0] = agg; o[1] = idx;
    return emit(m, I_EXTRACT, type, 1, 2, o);
}

static uint32_t dx_fn(Ctx *c, const char *name, uint32_t ret, unsigned n,
                      const uint32_t *params)
{
    return fn_add(&c->m, name, ty_list(&c->m, T_FUNC, NULL, ret, n, params),
                  0);
}

static V dx_call(Ctx *c, const char *name, uint32_t ret, unsigned op,
                 unsigned n, const uint32_t *ptypes, const V *pvals)
{
    uint32_t types[TY_MAX_EL];
    V args[TY_MAX_EL];

    types[0] = c->m.t_i32;
    args[0] = c_i32(&c->m, op);
    memcpy(types + 1, ptypes, sizeof(uint32_t) * n);
    memcpy(args + 1, pvals, sizeof(V) * n);
    return e_call(&c->m, dx_fn(c, name, ret, n + 1, types), n + 1, args);
}

static V op_unary(Ctx *c, unsigned op, V a)
{
    uint32_t t = c->m.t_float;

    return dx_call(c, "dx.op.unary.f32", t, op, 1, &t, &a);
}

static V op_binary(Ctx *c, unsigned op, int is_float, V a, V b)
{
    uint32_t t[2];
    V v[2];

    t[0] = t[1] = is_float ? c->m.t_float : c->m.t_i32;
    v[0] = a;
    v[1] = b;
    return dx_call(c, is_float ? "dx.op.binary.f32" : "dx.op.binary.i32",
                   t[0], op, 2, t, v);
}

static V op_count_bits(Ctx *c, V a)
{
    uint32_t t = c->m.t_i32;

    return dx_call(c, "dx.op.unaryBits.i32", t, OP_COUNTBITS, 1, &t, &a);
}

static V op_convert(Ctx *c, unsigned op, V a)
{
    return e_cast(&c->m, op, op == CAST_FPTOUI || op == CAST_FPTOSI
                                 ? c->m.t_i32 : c->m.t_float, a);
}

static V op_mad(Ctx *c, V a, V b, V d)
{
    uint32_t t[3];
    V v[3];

    t[0] = t[1] = t[2] = c->m.t_float;
    v[0] = a;
    v[1] = b;
    v[2] = d;
    return dx_call(c, "dx.op.tertiary.f32", t[0], OP_FMAD, 3, t, v);
}

static V op_fma(Ctx *c, V a, V b, V d)
{
    return op_mad(c, a, b, d);
}

static unsigned add_sig(Sig *list, unsigned *n, const char *name,
                        uint32_t index, uint32_t sysval, uint32_t ctype,
                        uint32_t reg, uint32_t mask, uint32_t rw,
                        unsigned kind, unsigned interp)
{
    Sig *s;
    unsigned cols = 0, i;

    if (*n >= MAX_SIG) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        cols += (mask >> i) & 1;
    }
    s = &list[*n];
    s->name = name;
    s->index = index;
    s->sysval = sysval;
    s->ctype = ctype;
    s->reg = reg;
    s->mask = mask;
    s->rw = rw;
    s->kind = (uint8_t)kind;
    s->interp = (uint8_t)interp;
    s->cols = (uint8_t)cols;
    return (*n)++;
}

static unsigned ctype_of(Ctx *c, uint32_t t)
{
    Id *ty = id(c, t);

    while (ty->tkind == Y_VEC || ty->tkind == Y_ARRAY) {
        ty = id(c, ty->elem);
    }
    return ty->tkind == Y_FLOAT ? 3 : ty->sign ? 2 : 1;
}

static void declare_input(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = r->type;
    Id *pt = id(c, vt);
    unsigned n, mask, ctype;

    r->space = R_INPUT;
    if (c->stage == 2) {
        /* an array over the primitive's vertices */
        if (pt->tkind != Y_ARRAY) {
            fail(c, "geometry input is not an array");
            return;
        }
        r->need_vtx = 1;
        vt = pt->elem;
        pt = id(c, vt);
        if (pt->tkind == Y_STRUCT) {
            r->sig = 0xffffu; /* gl_in: members resolve when indexed */
            return;
        }
    }
    n = pt->slots;
    mask = (1u << n) - 1;
    ctype = ctype_of(c, vt);
    r->kind = (uint8_t)(ctype == 3 ? S_F : S_I);
    if (v->builtin == SpvBuiltInFragCoord) {
        r->sig = (uint32_t)c->pos_in;
        r->fragcoord = 1;
        c->pos_read = 1;
        return;
    }
    if (v->builtin == SpvBuiltInPosition) {
        r->sig = (uint32_t)c->pos_in;
        r->flip = c->stage == 2;
        return;
    }
    if (v->builtin == SpvBuiltInFrontFacing) {
        r->sig = add_sig(c->isig, &c->n_isig, "SV_IsFrontFace", 0, 9, 1,
                         REG_FRONTFACE, 1, 1, 13, 1);
        r->kind = S_B;
        return;
    }
    if (v->builtin == SpvBuiltInVertexIndex ||
        v->builtin == SpvBuiltInVertexId) {
        r->sig = add_sig(c->isig, &c->n_isig, "SV_VertexID", 0, 6, 1,
                         REG_VERTEXID, 1, 1, 1, 0);
        r->kind = S_I;
        return;
    }
    if (v->builtin >= 0 || v->location < 0 ||
        (unsigned)v->location > MAX_VARYING || n > 4) {
        fail(c, "unsupported input (builtin %d, location %d)", v->builtin,
             v->location);
        return;
    }
    if (c->stage == 1) {
        r->sig = add_sig(c->isig, &c->n_isig, "ATTR", (uint32_t)v->location,
                         0, ctype, (uint32_t)v->location, mask, mask, 0, 0);
        c->out->input_mask |= 1u << v->location;
        if (ctype != 3) {
            c->out->input_int_mask |= 1u << v->location;
        }
    } else {
        unsigned interp = (v->flat || ctype != 3) ? 1 : v->nopersp ? 4 : 2;

        r->sig = add_sig(c->isig, &c->n_isig, "TEXCOORD",
                         (uint32_t)v->location, 0, ctype,
                         REG_VARYING((uint32_t)v->location), mask, mask, 0,
                         c->stage == 0 ? interp : 0);
    }
}

static void declare_output(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = r->type;
    Id *pt = id(c, vt);
    unsigned ctype = ctype_of(c, vt), sig = 0xffffu;
    int builtin = v->builtin;

    make_local(c, r);
    if (pt->tkind == Y_STRUCT) {
        unsigned i;

        for (i = 0; i < pt->count; i++) {
            MemberDec *d = mdec(c, vt, i, 0);

            if (d && d->builtin == SpvBuiltInPosition) {
                builtin = SpvBuiltInPosition;
            }
        }
    }
    if (builtin == SpvBuiltInPosition) {
        sig = add_sig(c->osig, &c->n_osig, "SV_Position", 0, 1, 3,
                      REG_POSITION, 0xf, 0, 3, 4);
    } else if (builtin == SpvBuiltInFragDepth) {
        sig = add_sig(c->osig, &c->n_osig, c->depth_ge ? "SV_DepthGreaterEqual"
                                                         : "SV_Depth",
                      0, c->depth_ge ? 67 : 65, 3, 0xffffffffu, 1, 0xe,
                      c->depth_ge ? 19 : 17, 0);
    } else if (builtin < 0 && v->location >= 0 &&
               (unsigned)v->location <= MAX_VARYING &&
               pt->tkind != Y_STRUCT && pt->slots <= 4) {
        if (c->stage == 0) {
            sig = add_sig(c->osig, &c->n_osig, "SV_Target",
                          (uint32_t)v->location, 64, ctype,
                          (uint32_t)v->location, 0xf, 0, 16, 0);
        } else {
            sig = add_sig(c->osig, &c->n_osig, "TEXCOORD",
                          (uint32_t)v->location, 0, ctype,
                          REG_VARYING((uint32_t)v->location), 0xf, 0, 0,
                          (v->flat || ctype != 3) ? 1 : v->nopersp ? 4 : 2);
        }
    } else if (builtin != SpvBuiltInPointSize && pt->tkind != Y_STRUCT) {
        fail(c, "unsupported output (builtin %d, location %d)", builtin,
             v->location);
        return;
    }
    if (c->n_outs < MAX_SIG) {
        c->outs[c->n_outs] = var;
        c->out_sig[c->n_outs] = sig;
        c->n_outs++;
    }
}

static V make_handle(Ctx *c, unsigned cls, unsigned range, unsigned reg)
{
    uint32_t t[4];
    V v[4], h;
    int was = c->m.to_pre;

    t[0] = c->m.t_i8;
    t[1] = t[2] = c->m.t_i32;
    t[3] = c->m.t_i1;
    v[0] = c_i8(&c->m, cls);
    v[1] = CI(range);
    v[2] = CI(reg);
    v[3] = c_i1(&c->m, 0);
    c->m.to_pre = 1;
    h = dx_call(c, "dx.op.createHandle", c->m.t_handle, DX_CREATE_HANDLE, 4,
                t, v);
    c->m.to_pre = was;
    return h;
}

static void declare_uniform(Ctx *c, uint32_t var, Ref *r, int push)
{
    Id *v = id(c, var);
    uint32_t vt = r->type;
    Id *pt = id(c, vt);
    unsigned b;

    if (pt->tkind == Y_SAMPLED || pt->tkind == Y_IMAGE) {
        Id *img = pt->tkind == Y_SAMPLED ? id(c, pt->elem) : pt;
        unsigned kind;

        if (v->binding < 0 || v->binding >= SPV_DXIL_MAX_TEX) {
            fail(c, "sampler binding %d", v->binding);
            return;
        }
        b = (unsigned)v->binding;
        switch (img->dim) {
        case SpvDim1D: kind = 1; break;
        case SpvDim2D: kind = 2; break;
        case SpvDim3D: kind = 4; break;
        case SpvDimCube: kind = 5; break;
        default:
            fail(c, "image dimension %u", (unsigned)img->dim);
            return;
        }
        r->space = R_TEX;
        r->sig = b;
        if (!(c->out->tex_mask & (1u << b))) {
            c->out->tex_mask |= 1u << b;
            c->tex_kind[b] = (uint8_t)kind;
            c->tex_int[b] = (uint8_t)(id(c, img->elem)->tkind == Y_FLOAT
                                          ? 0 : id(c, img->elem)->sign ? 1
                                                                       : 2);
            c->srv_bind[c->n_srv] = (uint8_t)b;
            c->tex_handle[b] = make_handle(c, 0, c->n_srv++, b);
            c->smp_handle[b] = make_handle(c, 3, c->n_smp++, b);
        }
        return;
    }
    if (pt->tkind != Y_STRUCT) {
        fail(c, "uniform that is neither a block nor a sampler");
        return;
    }
    b = push ? SPV_DXIL_PUSH_CB : (unsigned)v->binding;
    if (b >= SPV_DXIL_MAX_CB) {
        fail(c, "uniform block binding %d", v->binding);
        return;
    }
    r->space = R_CB;
    r->sig = b;
    if (!(c->out->cb_mask & (1u << b))) {
        c->out->cb_mask |= 1u << b;
        c->out->cb_bytes[b] = (ty_bytes(c, vt) + 15) & ~15u;
        c->cb_bind[c->n_cb] = (uint8_t)b;
        c->cb_handle[b] = make_handle(c, 2, c->n_cb++, b);
    }
}

static V load_input(Ctx *c, const Ref *r, uint32_t k)
{
    uint32_t t[4];
    V v[4], x;
    int is_f = r->kind == S_F;

    t[0] = t[1] = t[3] = c->m.t_i32;
    t[2] = c->m.t_i8;
    v[0] = CI(r->sig);
    v[1] = CI(0);
    v[2] = c_i8(&c->m, r->off + k);
    v[3] = r->vtx == V_NONE ? c_undef(&c->m, c->m.t_i32) : r->vtx;
    x = dx_call(c, is_f ? "dx.op.loadInput.f32" : "dx.op.loadInput.i32",
                is_f ? c->m.t_float : c->m.t_i32, DX_LOAD_INPUT, 4, t, v);
    if (r->kind == S_B) {
        return to_bool(c, x);
    }
    if (r->fragcoord && r->off + k == 3) {
        /* gl_FragCoord.w is 1/w; SV_Position's is w */
        return FDIV(CF(1.0f), x);
    }
    if (r->flip && r->off + k == 1) {
        /* the stage before negated y on the way out */
        return FNEG(x);
    }
    return x;
}

static V load_cb_row(Ctx *c, const Ref *r, uint32_t row, int is_f)
{
    uint32_t t[2];
    V v[2];

    t[0] = c->m.t_handle;
    t[1] = c->m.t_i32;
    v[0] = c->cb_handle[r->sig];
    v[1] = r->dyn == V_NONE ? CI(row) : IBIN(B_ADD, r->dyn, CI(row));
    return dx_call(c, is_f ? "dx.op.cbufferLoadLegacy.f32"
                           : "dx.op.cbufferLoadLegacy.i32",
                   is_f ? c->m.t_cbret_f : c->m.t_cbret_i, DX_CBUFFER_LOAD,
                   2, t, v);
}

static V store_output(Ctx *c, unsigned sig, unsigned col, int is_f, V x)
{
    uint32_t t[4];
    V v[4];

    t[0] = t[1] = c->m.t_i32;
    t[2] = c->m.t_i8;
    t[3] = is_f ? c->m.t_float : c->m.t_i32;
    v[0] = CI(sig);
    v[1] = CI(0);
    v[2] = c_i8(&c->m, col);
    v[3] = x;
    return dx_call(c, is_f ? "dx.op.storeOutput.f32"
                           : "dx.op.storeOutput.i32",
                   c->m.t_void, DX_STORE_OUTPUT, 4, t, v);
}

static V row_value(Ctx *c, uint32_t type, V row, unsigned k)
{
    return e_extract(&c->m, type, row, k);
}

/* The output variables into the signature: at a return, and at each
 * vertex a geometry shader emits */
static void flush_outputs(Ctx *c)
{
    unsigned i, m;

    for (i = 0; i < c->n_outs && !c->failed; i++) {
        Id *v = id(c, c->outs[i]);
        Ref r = c->refs[v->v];
        Id *pt = id(c, r.type);
        unsigned sig = c->out_sig[i], n = pt->slots, k;
        const Sig *s;
        uint32_t at;

        if (sig >= c->n_osig) {
            continue;
        }
        s = &c->osig[sig];
        if (pt->tkind == Y_STRUCT) {
            /* gl_PerVertex: the position alone leaves it */
            for (m = 0; m < pt->count; m++) {
                MemberDec *d = mdec(c, r.type, m, 0);

                if (d && d->builtin == SpvBuiltInPosition) {
                    break;
                }
                r.off += id(c, pt->def[2 + m])->slots;
            }
            if (m == pt->count) {
                continue;
            }
            r.type = pt->def[2 + m];
            n = 4;
        }
        at = new_vals(c, n);
        load_ref(c, &r, at);
        for (k = 0; k < s->cols && !c->failed; k++) {
            int is_f = s->ctype == 3;
            V x = k < n ? c->vals[at + k] : is_f ? CF(0.0f) : CI(0);

            if (s->kind == 3 && k == 1) {
                x = FNEG(x);
            }
            store_output(c, sig, k, is_f, x);
        }
    }
}

static void image_op(Ctx *c, const uint32_t *w, unsigned opc)
{
    unsigned wc = w[0] >> 16, bind, kind, dims, i;
    Id *s = id(c, w[3]);
    uint32_t at, n, k;
    uint32_t t[TY_MAX_EL];
    V v[TY_MAX_EL], r;
    int is_int;
    uint32_t ret, lt;

    if (s->kind != K_TEX || s->binding < 0 ||
        s->binding >= SPV_DXIL_MAX_TEX) {
        fail(c, "id %u is not a texture", (unsigned)w[3]);
        return;
    }
    bind = (unsigned)s->binding;
    kind = c->tex_kind[bind];
    dims = kind == 1 ? 1 : kind == 2 ? 2 : 3;
    is_int = c->tex_int[bind] != 0;
    ret = is_int ? c->m.t_resret_i : c->m.t_resret_f;
    lt = is_int ? c->m.t_i32 : c->m.t_float;
    at = def(c, w[1], w[2]);
    n = nslots(c, w[2]);
    t[0] = c->m.t_handle;
    v[0] = c->tex_handle[bind];
    switch (opc) {
    case SpvOpImageSampleImplicitLod:
    case SpvOpImageSampleExplicitLod:
    case SpvOpImageSampleProjImplicitLod:
    case SpvOpImageSampleProjExplicitLod: {
        uint32_t mask = wc > 5 ? w[5] : 0, cn = nslots(c, w[4]);
        int proj = opc == SpvOpImageSampleProjImplicitLod ||
                   opc == SpvOpImageSampleProjExplicitLod;
        const char *name = "dx.op.sample.f32";
        unsigned op = DX_SAMPLE, na = 9;

        if (is_int) {
            /* fetched only: Direct3D has no sampler for one */
            fail(c, "an integer image sampled");
            return;
        }

        t[1] = c->m.t_handle;
        v[1] = c->smp_handle[bind];
        for (i = 0; i < 4; i++) {
            t[2 + i] = c->m.t_float;
            v[2 + i] = i < dims ? val(c, w[4], i)
                                : c_undef(&c->m, c->m.t_float);
            if (proj && i < dims) {
                v[2 + i] = FDIV(v[2 + i], val(c, w[4], cn - 1));
            }
        }
        for (i = 0; i < 3; i++) {
            t[6 + i] = c->m.t_i32;
            v[6 + i] = (kind != 5 && i < dims) ? CI(0)
                                               : c_undef(&c->m, c->m.t_i32);
        }
        if (mask & SpvImageOperandsBiasMask) {
            name = "dx.op.sampleBias.f32";
            op = DX_SAMPLE_BIAS;
            t[9] = c->m.t_float;
            v[9] = val(c, w[6], 0);
            t[10] = c->m.t_float;
            v[10] = c_undef(&c->m, c->m.t_float);
            na = 11;
        } else if (mask & SpvImageOperandsLodMask) {
            name = "dx.op.sampleLevel.f32";
            op = DX_SAMPLE_LEVEL;
            t[9] = c->m.t_float;
            v[9] = val(c, w[6], 0);
            na = 10;
        } else if (mask) {
            fail(c, "image operands %#x", (unsigned)mask);
            return;
        } else {
            t[9] = c->m.t_float;
            v[9] = c_undef(&c->m, c->m.t_float);
            na = 10;
        }
        r = dx_call(c, name, ret, op, na, t, v);
        break;
    }
    case SpvOpImageFetch:
        t[1] = c->m.t_i32;
        v[1] = (wc > 6 && (w[5] & SpvImageOperandsLodMask))
                   ? val(c, w[6], 0) : CI(0);
        for (i = 0; i < 3; i++) {
            t[2 + i] = c->m.t_i32;
            v[2 + i] = i < dims ? val(c, w[4], i)
                                : c_undef(&c->m, c->m.t_i32);
            t[5 + i] = c->m.t_i32;
            v[5 + i] = c_undef(&c->m, c->m.t_i32);
        }
        r = dx_call(c, is_int ? "dx.op.textureLoad.i32"
                              : "dx.op.textureLoad.f32",
                    ret, DX_TEXTURE_LOAD, 8, t, v);
        break;
    case SpvOpImageQuerySizeLod:
    case SpvOpImageQuerySize:
        t[1] = c->m.t_i32;
        v[1] = opc == SpvOpImageQuerySizeLod ? val(c, w[4], 0) : CI(0);
        r = dx_call(c, "dx.op.getDimensions", c->m.t_dims,
                    DX_GET_DIMENSIONS, 2, t, v);
        for (k = 0; k < n && k < 4; k++) {
            c->vals[at + k] = e_extract(&c->m, c->m.t_i32, r, k);
        }
        return;
    default:
        fail(c, "image opcode %u", opc);
        return;
    }
    for (k = 0; k < n && k < 4; k++) {
        c->vals[at + k] = e_extract(&c->m, lt, r, k);
    }
}

static void emit_discard(Ctx *c)
{
    uint32_t t = c->m.t_i1;
    V v = c_i1(&c->m, 1);

    dx_call(c, "dx.op.discard", c->m.t_void, DX_DISCARD, 1, &t, &v);
}

static void emit_stream(Ctx *c, const char *name, unsigned op)
{
    uint32_t t = c->m.t_i8;
    V v = c_i8(&c->m, 0);

    dx_call(c, name, c->m.t_void, op, 1, &t, &v);
}

static void emit_vertex(Ctx *c)
{
    flush_outputs(c);
    emit_stream(c, "dx.op.emitStream", DX_EMIT_STREAM);
}

static void end_primitive(Ctx *c)
{
    emit_stream(c, "dx.op.cutStream", DX_CUT_STREAM);
}

static void emit_end(Ctx *c, int outputs)
{
    if (outputs) {
        flush_outputs(c);
    }
    emit(&c->m, I_RET, 0, 0, 0, NULL);
}

static void setup_stage(Ctx *c)
{
    if (c->stage != 1) {
        /* what the stage before wrote at row 0 */
        c->pos_in = (int)add_sig(c->isig, &c->n_isig, "SV_Position", 0, 1, 3,
                                 REG_POSITION, 0xf, c->stage == 2 ? 0xf : 0,
                                 3, c->stage ? 0 : c->depth_ge ? 5 : 4);
    }
    /* the function's first block, which the prefix belongs to */
    start_block(c, bb_new(&c->m));
}

/* The depth a pixel shader gives */
static int exact_root(Ctx *c, const Ins *i)
{
    const Mod *m = &c->m;
    const uint32_t *o = m->ops + i->ops;

    return i->code == I_CALL && i->nops > 2 &&
           !strcmp(m->fn[o[0]].name, "dx.op.storeOutput.f32") &&
           !strncmp(c->osig[m->con[o[2] & V_IDX].bits].name, "SV_Depth", 8);
}

/* --- Metadata and the container --------------------------------------------- */

static uint32_t md_sig(Ctx *c, const Sig *list, unsigned n)
{
    Mod *m = &c->m;
    uint32_t els[MAX_SIG];
    unsigned i;

    if (!n) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        const Sig *s = &list[i];
        uint32_t o[11];
        int unplaced = s->reg == 0xffffffffu;

        o[0] = md_i32(m, i);
        o[1] = md_str(m, s->name);
        o[2] = md_i8(m, s->ctype == 3 ? 9 : s->ctype == 2 ? 4 : 5);
        o[3] = md_i8(m, s->kind);
        o[4] = md_i32(m, s->index);
        o[4] = md_node(m, 1, &o[4]);
        o[5] = md_i8(m, s->interp);
        o[6] = md_i32(m, 1);
        o[7] = md_i8(m, s->cols);
        o[8] = md_i32(m, unplaced ? 0xffffffffu : s->reg);
        o[9] = md_i8(m, unplaced ? 0xffu : 0);
        o[10] = 0;
        els[i] = md_node(m, 11, o);
    }
    return md_node(m, n, els);
}

static void build_metadata(Ctx *c)
{
    Mod *m = &c->m;
    static const char *const models[3] = { "ps", "vs", "gs" };
    uint32_t o[11], node, res = 0, sigs, props = 0;
    uint32_t sym_t, list[SPV_DXIL_MAX_TEX];
    unsigned i;

    o[0] = md_str(m, "parallel-xbox spv-dxil");
    node = md_node(m, 1, o);
    md_named(m, "llvm.ident", 1, &node);
    o[0] = md_i32(m, 1);
    o[1] = md_i32(m, 0);
    node = md_node(m, 2, o);
    md_named(m, "dx.version", 1, &node);
    node = md_node(m, 2, o);
    md_named(m, "dx.valver", 1, &node);
    o[0] = md_str(m, models[c->stage]);
    o[1] = md_i32(m, 6);
    o[2] = md_i32(m, 0);
    node = md_node(m, 3, o);
    md_named(m, "dx.shaderModel", 1, &node);

    if (c->n_srv || c->n_cb) {
        uint32_t r[4];
        uint32_t el = m->t_i32;

        /* what the records' symbols point at: one opaque structure */
        sym_t = ty_ptr(m, ty_list(m, T_STRUCT, "struct.Resource", 0, 1,
                                  &el));
        r[0] = r[1] = r[2] = r[3] = 0;
        for (i = 0; i < c->n_srv; i++) {
            unsigned b = c->srv_bind[i];
            uint32_t tag[2];

            o[0] = md_i32(m, i);
            o[1] = md_val(m, sym_t, c_undef(m, sym_t));
            o[2] = md_str(m, "");
            o[3] = md_i32(m, 0);
            o[4] = md_i32(m, b);
            o[5] = md_i32(m, 1);
            o[6] = md_i32(m, c->tex_kind[b]);
            o[7] = md_i32(m, 0);
            tag[0] = md_i32(m, 0);
            tag[1] = md_i32(m, c->tex_int[b] == 0 ? 9
                                  : c->tex_int[b] == 1 ? 4 : 5);
            o[8] = md_node(m, 2, tag);
            list[i] = md_node(m, 9, o);
        }
        if (c->n_srv) {
            r[0] = md_node(m, c->n_srv, list);
        }
        for (i = 0; i < c->n_cb; i++) {
            unsigned b = c->cb_bind[i];

            o[0] = md_i32(m, i);
            o[1] = md_val(m, sym_t, c_undef(m, sym_t));
            o[2] = md_str(m, "");
            o[3] = md_i32(m, 0);
            o[4] = md_i32(m, b);
            o[5] = md_i32(m, 1);
            o[6] = md_i32(m, c->out->cb_bytes[b]);
            o[7] = 0;
            list[i] = md_node(m, 8, o);
        }
        if (c->n_cb) {
            r[2] = md_node(m, c->n_cb, list);
        }
        for (i = 0; i < c->n_smp; i++) {
            unsigned b = c->srv_bind[i];

            o[0] = md_i32(m, i);
            o[1] = md_val(m, sym_t, c_undef(m, sym_t));
            o[2] = md_str(m, "");
            o[3] = md_i32(m, 0);
            o[4] = md_i32(m, b);
            o[5] = md_i32(m, 1);
            o[6] = md_i32(m, 0);
            o[7] = 0;
            list[i] = md_node(m, 8, o);
        }
        if (c->n_smp) {
            r[3] = md_node(m, c->n_smp, list);
        }
        res = md_node(m, 4, r);
        md_named(m, "dx.resources", 1, &res);
    }

    o[0] = md_sig(c, c->isig, c->n_isig);
    o[1] = md_sig(c, c->osig, c->n_osig);
    o[2] = 0;
    sigs = md_node(m, 3, o);
    if (c->stage == 2) {
        uint32_t g[5];

        g[0] = md_i32(m, c->gs_in_prim);
        g[1] = md_i32(m, c->gs_max_verts);
        g[2] = md_i32(m, 1);
        g[3] = md_i32(m, c->gs_out_topo);
        g[4] = md_i32(m, 1);
        o[0] = md_i32(m, 1);
        o[1] = md_node(m, 5, g);
        props = md_node(m, 2, o);
    }
    {
        uint32_t fnp = ty_ptr(m, m->fn[m->main_fn].type);

        o[0] = md_val(m, fnp, V_FN | m->main_fn);
    }
    o[1] = md_str(m, "main");
    o[2] = sigs;
    o[3] = res;
    o[4] = props;
    node = md_node(m, 5, o);
    md_named(m, "dx.entryPoints", 1, &node);
}

typedef struct Buf {
    uint8_t *p;
    size_t n, cap;
    int failed;
} Buf;

static void b_put(Buf *b, const void *data, size_t n)
{
    if (b->n + n > b->cap) {
        size_t cap = (b->n + n) * 2 + 256;
        uint8_t *p = (uint8_t *)realloc(b->p, cap);

        if (!p) {
            b->failed = 1;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, data, n);
    b->n += n;
}

static void b_u32(Buf *b, uint32_t v)
{
    uint8_t t[4];

    t[0] = (uint8_t)v;
    t[1] = (uint8_t)(v >> 8);
    t[2] = (uint8_t)(v >> 16);
    t[3] = (uint8_t)(v >> 24);
    b_put(b, t, 4);
}

static void b_patch(Buf *b, size_t at, uint32_t v)
{
    if (!b->failed) {
        b->p[at] = (uint8_t)v;
        b->p[at + 1] = (uint8_t)(v >> 8);
        b->p[at + 2] = (uint8_t)(v >> 16);
        b->p[at + 3] = (uint8_t)(v >> 24);
    }
}

/* a part's tag and size word; the size is patched by part_end */
static size_t part_begin(Buf *b, const char *tag)
{
    b_put(b, tag, 4);
    b_u32(b, 0);
    return b->n;
}

static void part_end(Buf *b, size_t start)
{
    while ((b->n - start) & 3) {
        b_put(b, "\0", 1);
    }
    b_patch(b, start - 4, (uint32_t)(b->n - start));
}

/* A signature part, byte for byte as the compiler's own writer makes it for
 * a module of this validator version (DxilContainerAssembler.cpp,
 * DxilProgramSignatureWriter): the validator rebuilds the part from the
 * module's metadata and compares, and a driver is handed only what would
 * pass it. A name once for each element, in the elements' order, but one
 * for all the elements of a system value; the elements by register; an output's second mask what it never writes, an
 * input's nothing; no padding. */
static void b_sig(Buf *b, const char *tag, const Sig *s, unsigned n,
                  int output)
{
    size_t start = part_begin(b, tag), names;
    uint32_t off[MAX_SIG];
    uint8_t order[MAX_SIG];
    unsigned i, k;

    b_u32(b, n);
    b_u32(b, 8);
    names = 8 + (size_t)n * 32;
    for (i = 0; i < n; i++) {
        order[i] = (uint8_t)i;
        for (k = 0; k < i; k++) {
            if (s[i].kind && s[k].kind == s[i].kind) {
                break;
            }
        }
        if (k < i) {
            off[i] = off[k];
            continue;
        }
        off[i] = (uint32_t)names;
        names += strlen(s[i].name) + 1;
    }
    /* by register, then by name (its offset): few, and nearly in order */
    for (i = 1; i < n; i++) {
        uint8_t e = order[i];

        for (k = i; k > 0 && (s[order[k - 1]].reg > s[e].reg ||
                              (s[order[k - 1]].reg == s[e].reg &&
                               off[order[k - 1]] > off[e])); k--) {
            order[k] = order[k - 1];
        }
        order[k] = e;
    }
    for (i = 0; i < n; i++) {
        const Sig *e = &s[order[i]];
        uint32_t mask = (1u << e->cols) - 1;

        b_u32(b, 0); /* stream */
        b_u32(b, off[order[i]]);
        b_u32(b, e->index);
        b_u32(b, e->sysval);
        b_u32(b, e->ctype);
        b_u32(b, e->reg);
        b_u32(b, mask | (output ? (~mask & 0xffu) << 8 : 0));
        b_u32(b, 0); /* minimum precision: none */
    }
    for (i = 0; i < n; i++) {
        if (start + off[i] == b->n) {
            b_put(b, s[i].name, strlen(s[i].name) + 1);
        }
    }
    b_patch(b, start - 4, (uint32_t)(b->n - start));
}

static void build_container(Ctx *c, Buf *b)
{
    static const char *const tags[5] = {
        "SFI0", "ISG1", "OSG1", "PSV0", "DXIL"
    };
    static const uint16_t kinds[3] = { 0, 1, 2 }; /* pixel, vertex, geom. */
    size_t offsets, start, part;
    unsigned i, pos_out = 0, depth_out = 0;
    uint8_t zero[16];

    memset(zero, 0, sizeof(zero));
    for (i = 0; i < c->n_osig; i++) {
        pos_out |= c->osig[i].kind == 3;
        depth_out |= c->osig[i].kind == 17 || c->osig[i].kind == 19;
    }
    b_put(b, "DXBC", 4);
    b_put(b, zero, 16); /* the digest */
    b_u32(b, 1);
    b_u32(b, 0); /* the size */
    b_u32(b, 5);
    offsets = b->n;
    for (i = 0; i < 5; i++) {
        b_u32(b, 0);
    }
    for (part = 0; part < 5; part++) {
        b_patch(b, offsets + part * 4, (uint32_t)b->n);
        if (part == 1) {
            b_sig(b, tags[1], c->isig, c->n_isig, 0);
            continue;
        }
        if (part == 2) {
            b_sig(b, tags[2], c->osig, c->n_osig, 1);
            continue;
        }
        start = part_begin(b, tags[part]);
        if (part == 0) {
            b_put(b, zero, 8); /* no optional feature used */
        } else if (part == 3) {
            unsigned nres = c->n_srv + c->n_smp + c->n_cb;

            /* the first version of the validation record: what the
             * stage is, and where its resources are bound */
            b_u32(b, 24);
            if (c->stage == 2) {
                b_u32(b, c->gs_in_prim);
                b_u32(b, c->gs_out_topo);
                b_u32(b, 1);
                b_u32(b, pos_out);
            } else {
                b_u32(b, c->stage == 1 ? pos_out : depth_out);
                b_put(b, zero, 12);
            }
            b_u32(b, 0);
            b_u32(b, 0xffffffffu);
            b_u32(b, nres);
            if (nres) {
                b_u32(b, 16);
                /* in the order the compiler's writer has them */
                for (i = 0; i < c->n_cb; i++) {
                    b_u32(b, 2);
                    b_u32(b, 0);
                    b_u32(b, c->cb_bind[i]);
                    b_u32(b, c->cb_bind[i]);
                }
                for (i = 0; i < c->n_smp; i++) {
                    b_u32(b, 1);
                    b_u32(b, 0);
                    b_u32(b, c->srv_bind[i]);
                    b_u32(b, c->srv_bind[i]);
                }
                for (i = 0; i < c->n_srv; i++) {
                    b_u32(b, 3);
                    b_u32(b, 0);
                    b_u32(b, c->srv_bind[i]);
                    b_u32(b, c->srv_bind[i]);
                }
            }
        } else {
            size_t bc = c->m.bits.n;

            /* the program header, then the bitcode's */
            b_u32(b, ((uint32_t)kinds[c->stage] << 16) | 0x60);
            b_u32(b, (uint32_t)((bc + 24) / 4));
            b_put(b, "DXIL", 4);
            b_u32(b, 0x100);
            b_u32(b, 16);
            b_u32(b, (uint32_t)bc);
            b_put(b, c->m.bits.p, bc);
        }
        part_end(b, start);
    }
    b_patch(b, 24, (uint32_t)b->n);
    if (!b->failed) {
        spv_dxbc_checksum(b->p + 20, b->n - 20, b->p + 4);
    }
}

int spv_to_dxil(const uint32_t *words, size_t num_words, SpvDxilResult *out)
{
    Ctx *c;
    Buf b;
    int ok = 0;

    memset(out, 0, sizeof(*out));
    memset(&b, 0, sizeof(b));
    c = (Ctx *)calloc(1, sizeof(Ctx));
    if (!c) {
        strcpy(out->error, "out of memory");
        return 0;
    }
    mod_init(&c->m);
    ctx_init(c, out);
    if (module_open(c, words, num_words) && module_emit(c)) {
        if (c->pos_in >= 0 && c->stage == 0 && c->pos_read) {
            c->isig[c->pos_in].rw = 0xf;
        }
        mark_exact(c);
        build_metadata(c);
        write_module(&c->m);
        if (c->m.oom || c->m.bits.oom) {
            fail(c, "out of memory");
        }
    }
    if (!c->failed) {
        build_container(c, &b);
        if (b.failed) {
            fail(c, "out of memory");
        }
    }
    if (!c->failed) {
        out->bytes = b.p;
        out->size = b.n;
        ok = 1;
    } else {
        free(b.p);
        out->input_mask = out->input_int_mask = 0;
        out->tex_mask = out->cb_mask = 0;
    }
    ctx_free(c);
    return ok;
}
