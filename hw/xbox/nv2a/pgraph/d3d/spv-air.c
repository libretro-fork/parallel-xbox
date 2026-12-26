/*
 * SPIR-V to AIR: see spv-air.h.
 *
 * The walk over the SPIR-V module and the LLVM module it makes are
 * spv-llvm.h's, shared with Direct3D 12's DXIL. Here is what is Metal's:
 * the function's arguments and results with the metadata that says what
 * they are, Metal's own functions, a geometry shader's work in the vertex
 * function, the LLVM 3.5 records of a module that every system since
 * macOS 10.11 reads, and the container.
 *
 * Everything is computed as written (Metal's fast math is off): a pass has
 * to agree with another on a vertex's place, and the shaders test for NaN
 * and infinity. A fragment function's arithmetic that neither goes into its
 * depth nor into such a test is marked fast, instruction by instruction
 * (mark_exact).
 *
 * C89, no dependency but the C library, the SPIR-V header and SHA-256.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "spv-air.h"

#include <lrc_hash.h>

#define AIR_MAX_ARGS  56
#define AIR_MAX_OUTS  40
#define AIR_MAX_LOC   32
#define AIR_NAMES     96

typedef struct AirArg {
    uint8_t kind, slot, how, n;  /* n: values of a varying, 0: not floats */
    uint32_t type;
} AirArg;

typedef struct AirOut {
    uint8_t kind, slot, n;
    uint32_t var;                /* fragment: the SPIR-V variable */
} AirOut;

enum { ARG_VERTEX_ID, ARG_VARYING, ARG_COORD, ARG_FACE, ARG_CONSTANT,
       ARG_WORDS, ARG_TEXTURE, ARG_SAMPLER };
enum { OUT_POSITION, OUT_VARYING, OUT_SIZE, OUT_TARGET, OUT_DEPTH };

/* an array of floats on the stack: a varying of each of the primitive's
 * vertices, or of the vertex that is given back */
typedef struct AirSlot {
    uint32_t arr, len, n;
} AirSlot;

#define TY_MAX_EL 64
#define SPV_LLVM_RESULT SpvAirResult
#define SPV_LLVM_FIELDS \
    unsigned flags; \
    int merged;             /* a vertex function with a geometry shader */ \
    unsigned prim_verts;    /* vertices the vertex shader runs on */ \
    AirArg args[AIR_MAX_ARGS]; \
    AirOut outs[AIR_MAX_OUTS]; \
    unsigned n_outs; \
    char names[AIR_NAMES][20]; \
    unsigned n_names; \
    V ubo, push, draw, words, indices, sampling; \
    int ubo_binding; \
    V tex[SPV_AIR_MAX_TEX], smp[SPV_AIR_MAX_TEX], \
      white[SPV_AIR_MAX_TEX]; \
    uint8_t tex_kind[SPV_AIR_MAX_TEX], tex_int[SPV_AIR_MAX_TEX]; \
    /* vertex: what the vertex shader gave, by location (position and size \
     * behind them), for every vertex of the primitive; what is given back */ \
    AirSlot in[AIR_MAX_LOC + 2], fin[AIR_MAX_LOC + 2]; \
    V prim_id, wanted, vertex, corner, at_vertex; \
    V counter;              /* vertices emitted so far, on the stack */ \
    uint32_t after;         /* where the vertex shader goes on */ \
    uint32_t leave;         /* the function's last block */ \
    uint32_t ptr_f4c, ptr_i32d;
#include "spv-llvm.h"

#define LOC_POSITION AIR_MAX_LOC
#define LOC_SIZE     (AIR_MAX_LOC + 1)

/* attribute lists, by their number in a function's or a call's record */
enum {
    A_MAIN = 1, A_MATH, A_SAMPLE, A_READ, A_DISCARD, A_QUERY, A_READS,
    A_QUERIES
};

/* --- The module's pieces ---------------------------------------------------- */

static uint32_t ty_as(Mod *m, uint32_t to, unsigned space)
{
    return ty_simple(m, T_PTR, to, space);
}

static V e_part(Ctx *c, uint32_t type, V vec, unsigned k)
{
    uint32_t o[2];

    o[0] = vec;
    o[1] = CI(k);
    return emit(&c->m, I_EXTELT, type, 1, 2, o);
}

/* n values as one of Metal's: a vector, or the value itself */
static V e_vector(Ctx *c, uint32_t scalar, unsigned n, const V *v)
{
    uint32_t type, o[3];
    unsigned k;
    V r;

    if (n == 1) {
        return v[0];
    }
    type = ty_simple(&c->m, T_VEC, scalar, n);
    r = c_undef(&c->m, type);
    for (k = 0; k < n; k++) {
        o[0] = r;
        o[1] = v[k];
        o[2] = CI(k);
        r = emit(&c->m, I_INSELT, type, 1, 3, o);
    }
    return r;
}

static V e_load(Ctx *c, uint32_t type, V at)
{
    return emit(&c->m, I_LOAD, type, 1, 1, &at);
}

static V e_nth(Ctx *c, uint32_t type, V pointer, V n)
{
    uint32_t o[2];

    o[0] = pointer;
    o[1] = n;
    return emit(&c->m, I_ELEMENT, type, 1, 2, o);
}

static V air_call(Ctx *c, const char *name, uint32_t ret, unsigned n,
                  const uint32_t *types, const V *args, unsigned declared,
                  unsigned called)
{
    Mod *m = &c->m;
    uint32_t f = fn_add(m, name, ty_list(m, T_FUNC, NULL, ret, n, types), 0);

    if (m->oom) {
        return V_NONE;
    }
    m->fn[f].attrs = declared;
    m->fn[f].call_attrs = called;
    return e_call(m, f, n, args);
}

static V air_math(Ctx *c, const char *name, unsigned n, V x, V y, V z)
{
    uint32_t t[3];
    V v[3];

    t[0] = t[1] = t[2] = c->m.t_float;
    v[0] = x;
    v[1] = y;
    v[2] = z;
    return air_call(c, name, c->m.t_float, n, t, v, A_MATH, A_MATH);
}

/* An array of n on the stack, and one of its values */
static V stack_new(Ctx *c, uint32_t elem, uint32_t n)
{
    Mod *m = &c->m;
    V one = CI(1), r;
    int was = m->to_pre;

    m->to_pre = 1;
    r = emit(m, I_ALLOCA, ty_array(m, elem, n), 1, 1, &one);
    m->to_pre = was;
    ty_ptr(m, ty_array(m, elem, n));
    ty_ptr(m, elem);
    return r;
}

static V stack_at(Ctx *c, uint32_t elem, uint32_t n, V arr, V at)
{
    uint32_t o[2];

    o[0] = arr;
    o[1] = at;
    return emit(&c->m, I_GEP, ty_array(&c->m, elem, n), 1, 2, o);
}

static void stack_put(Ctx *c, uint32_t elem, uint32_t n, V arr, V at, V v)
{
    uint32_t o[2];

    o[0] = stack_at(c, elem, n, arr, at);
    o[1] = v;
    emit(&c->m, I_STORE, 0, 0, 2, o);
}

static V stack_get(Ctx *c, uint32_t elem, uint32_t n, V arr, V at)
{
    return e_load(c, elem, stack_at(c, elem, n, arr, at));
}

static AirSlot *slot_of(Ctx *c, AirSlot *list, unsigned loc, unsigned verts,
                        unsigned n)
{
    AirSlot *s = &list[loc];

    if (!s->n) {
        s->n = n;
        s->len = n * verts;
        s->arr = stack_new(c, c->m.t_float, s->len);
    }
    return s;
}

static V arg_add(Ctx *c, unsigned kind, unsigned slot, unsigned how,
                 unsigned n, uint32_t type)
{
    AirArg *a;

    if (c->m.nargs >= AIR_MAX_ARGS) {
        fail(c, "too many arguments");
        return V_ARG;
    }
    a = &c->args[c->m.nargs];
    a->kind = (uint8_t)kind;
    a->slot = (uint8_t)slot;
    a->how = (uint8_t)how;
    a->n = (uint8_t)n;
    a->type = type;
    return V_ARG | c->m.nargs++;
}

static int arg_is_pointer(const AirArg *a)
{
    return a->kind >= ARG_CONSTANT;
}

/* name with the number in it where it has a #, for metadata, which borrows
 * its strings */
static const char *name_of(Ctx *c, const char *name, unsigned n)
{
    char *out, *p;

    if (c->n_names >= AIR_NAMES) {
        fail(c, "too many names");
        return name;
    }
    out = p = c->names[c->n_names++];
    for (; *name; name++) {
        if (*name != '#') {
            *p++ = *name;
        } else {
            if (n >= 10) {
                *p++ = (char)('0' + n / 10 % 10);
            }
            *p++ = (char)('0' + n % 10);
        }
    }
    *p = '\0';
    return out;
}

/* --- Operations ------------------------------------------------------------- */

static V op_unary(Ctx *c, unsigned op, V a)
{
    const char *name;
    uint32_t t = c->m.t_float;

    switch (op) {
    case OP_FABS:
        /* the sign's bit away, which is right of NaN and -0 as well */
        a = e_cast(&c->m, CAST_BITCAST, c->m.t_i32, a);
        a = IBIN(B_AND, a, CI(0x7fffffff));
        return e_cast(&c->m, CAST_BITCAST, t, a);
    case OP_FRC:
        /* Metal's own never gives one, for a value just below a whole */
        return FSUB(a, op_unary(c, OP_ROUND_NI, a));
    case OP_RSQRT:
        return FDIV(CF(1.0f), op_unary(c, OP_SQRT, a));
    case OP_DERIV_X:
    case OP_DERIV_Y:
        return air_call(c, op == OP_DERIV_X ? "air.dfdx.f32" : "air.dfdy.f32",
                        t, 1, &t, &a, A_READS, A_READS);
    case OP_COS: name = "air.cos.f32"; break;
    case OP_SIN: name = "air.sin.f32"; break;
    case OP_TAN: name = "air.tan.f32"; break;
    case OP_ACOS: name = "air.acos.f32"; break;
    case OP_ASIN: name = "air.asin.f32"; break;
    case OP_ATAN: name = "air.atan.f32"; break;
    /* to the base two */
    case OP_EXP: name = "air.exp2.f32"; break;
    case OP_LOG: name = "air.log2.f32"; break;
    case OP_SQRT: name = "air.sqrt.f32"; break;
    case OP_ROUND_NE: name = "air.rint.f32"; break;
    case OP_ROUND_NI: name = "air.floor.f32"; break;
    case OP_ROUND_PI: name = "air.ceil.f32"; break;
    case OP_ROUND_Z: name = "air.trunc.f32"; break;
    default:
        fail(c, "operation %u", op);
        return a;
    }
    return air_math(c, name, 1, a, a, a);
}

static V op_binary(Ctx *c, unsigned op, int is_float, V a, V b)
{
    unsigned pred;

    if (is_float) {
        return air_math(c, op == OP_FMIN ? "air.fmin.f32" : "air.fmax.f32", 2,
                        a, b, b);
    }
    switch (op) {
    case OP_IMAX: pred = IC_SGT; break;
    case OP_IMIN: pred = IC_SLT; break;
    case OP_UMAX: pred = IC_UGT; break;
    default: pred = IC_ULT; break;
    }
    return e_select(&c->m, c->m.t_i32, e_cmp(&c->m, pred, a, b), a, b);
}

static V op_mad(Ctx *c, V a, V b, V d)
{
    return FADD(FMUL(a, b), d);
}

static V op_fma(Ctx *c, V a, V b, V d)
{
    return air_math(c, "air.fma.f32", 3, a, b, d);
}

static V op_count_bits(Ctx *c, V a)
{
    uint32_t t = c->m.t_i32;

    return air_call(c, "air.popcount.i32", t, 1, &t, &a, A_MATH, A_MATH);
}

/* What a constant is as a number of the other kind. A float that has none is
 * the nearest there is, and no number 0. */
static V convert_constant(Ctx *c, unsigned op, uint32_t bits)
{
    int32_t whole;
    float f;

    switch (op) {
    case CAST_UITOFP:
        return CF((float)bits);
    case CAST_SITOFP:
        memcpy(&whole, &bits, 4);
        return CF((float)whole);
    default:
        break;
    }
    memcpy(&f, &bits, 4);
    if (f != f) {
        return CI(0);
    }
    if (op == CAST_FPTOUI) {
        return CI(f <= 0.0f ? 0u : f >= 4294967296.0f ? 0xffffffffu
                                                      : (uint32_t)f);
    }
    return CI(f <= -2147483648.0f ? 0x80000000u
              : f >= 2147483648.0f ? 0x7fffffffu : (uint32_t)(int32_t)f);
}

/* Metal's compiler never leaves one of LLVM's own four conversions in a
 * library: each is a call */
static V op_convert(Ctx *c, unsigned op, V a)
{
    const char *name;
    uint32_t from = c->m.t_float, to = c->m.t_i32;

    if ((a & V_TAG) == V_CONST && !c->m.oom &&
        c->m.con[a & V_IDX].kind != C_UNDEF) {
        return convert_constant(c, op, c->m.con[a & V_IDX].bits);
    }
    switch (op) {
    case CAST_FPTOUI: name = "air.convert.u.i32.f.f32"; break;
    case CAST_FPTOSI: name = "air.convert.s.i32.f.f32"; break;
    case CAST_UITOFP: name = "air.convert.f.f32.u.i32"; break;
    default: name = "air.convert.f.f32.s.i32"; break;
    }
    if (op == CAST_UITOFP || op == CAST_SITOFP) {
        from = c->m.t_i32;
        to = c->m.t_float;
    }
    return air_call(c, name, to, 1, &from, &a, A_MATH, A_MATH);
}

static void emit_discard(Ctx *c)
{
    air_call(c, "air.discard_fragment", c->m.t_void, 0, NULL, NULL, A_DISCARD,
             A_DISCARD);
}

/* --- Uniform blocks and textures -------------------------------------------- */

static void declare_uniform(Ctx *c, uint32_t var, Ref *r, int push)
{
    static const char *const textures[3] = {
        "struct._texture_2d_t", "struct._texture_3d_t",
        "struct._texture_cube_t"
    };
    Id *v = id(c, var);
    uint32_t vt = r->type;
    Id *pt = id(c, vt), *img, *of;
    Mod *m = &c->m;
    unsigned b, kind;
    V *at;

    if (pt->tkind == Y_STRUCT) {
        if (c->stage == 2) {
            fail(c, "uniform block of a geometry shader");
            return;
        }
        at = push ? &c->push : &c->ubo;
        if (!push && *at != V_NONE && v->binding != c->ubo_binding) {
            fail(c, "a second uniform block, at binding %d", v->binding);
            return;
        }
        r->space = R_CB;
        r->sig = (uint32_t)push;
        if (*at == V_NONE) {
            *at = arg_add(c, ARG_CONSTANT,
                          !push ? SPV_AIR_BUF_UNIFORMS
                          : c->stage ? SPV_AIR_BUF_VERTEX_PUSH
                                     : SPV_AIR_BUF_PUSH,
                          0, 0, c->ptr_f4c);
            if (!push) {
                c->ubo_binding = v->binding;
            }
            c->out->cb_mask |= 1u << push;
            c->out->cb_bytes[push] = (ty_bytes(c, vt) + 15) & ~15u;
        }
        return;
    }
    if (pt->tkind != Y_SAMPLED && pt->tkind != Y_IMAGE) {
        fail(c, "uniform that is neither a block nor a sampler");
        return;
    }
    if (c->stage != 0) {
        fail(c, "a texture outside a fragment shader");
        return;
    }
    img = pt->tkind == Y_SAMPLED ? id(c, pt->elem) : pt;
    of = id(c, img->elem);
    if (v->binding < 0 || v->binding >= SPV_AIR_MAX_TEX) {
        fail(c, "sampler binding %d", v->binding);
        return;
    }
    b = (unsigned)v->binding;
    switch (img->dim) {
    case SpvDim2D: kind = 0; break;
    case SpvDim3D: kind = 1; break;
    case SpvDimCube: kind = 2; break;
    default:
        fail(c, "image dimension %u", (unsigned)img->dim);
        return;
    }
    if (of->tkind != Y_FLOAT && (of->sign || kind)) {
        fail(c, "an integer image other than a 2D one without signs");
        return;
    }
    r->space = R_TEX;
    r->sig = b;
    if (!(c->out->tex_mask & (1u << b))) {
        c->out->tex_mask |= 1u << b;
        c->tex_kind[b] = (uint8_t)kind;
        c->tex_int[b] = of->tkind != Y_FLOAT;
        c->out->tex_kind[b] = (uint8_t)(c->tex_int[b] ? 3 : kind);
        c->tex[b] = arg_add(c, ARG_TEXTURE, b, kind | (c->tex_int[b] ? 4u : 0u),
                            0, ty_as(m, ty_list(m, T_OPAQUE, textures[kind],
                                                0, 0, NULL), 1));
        if (!c->tex_int[b]) { /* one of integers is only fetched from */
            c->smp[b] = arg_add(c, ARG_SAMPLER, b, 0, 0,
                                ty_as(m, ty_list(m, T_OPAQUE,
                                                 "struct._sampler_t", 0, 0,
                                                 NULL), 2));
            if (kind != 2 && b < SPV_AIR_WHITE) {
                c->white[b] = arg_add(c, ARG_SAMPLER, b + SPV_AIR_WHITE, 0, 0,
                                      c->args[c->smp[b] & ~V_ARG].type);
            }
            if (!(c->out->cb_mask & (1u << 2))) {
                c->out->cb_mask |= 1u << 2;
                c->sampling = arg_add(c, ARG_CONSTANT, SPV_AIR_BUF_SAMPLING,
                                      0, 0, c->ptr_f4c);
            }
        }
    } else if (c->tex_kind[b] != kind ||
               c->tex_int[b] != (of->tkind != Y_FLOAT)) {
        fail(c, "two textures of different kinds at binding %u", b);
    }
}

static V load_cb_row(Ctx *c, const Ref *r, uint32_t row, int is_f)
{
    V at = r->dyn == V_NONE ? CI(row) : IBIN(B_ADD, r->dyn, CI(row));
    V x = e_load(c, c->m.t_f4,
                 e_nth(c, c->ptr_f4c, r->sig ? c->push : c->ubo, at));

    return is_f ? x : e_cast(&c->m, CAST_BITCAST, c->m.t_i4, x);
}

static V row_value(Ctx *c, uint32_t type, V row, unsigned k)
{
    return e_part(c, type, row, k);
}

static void image_op(Ctx *c, const uint32_t *w, unsigned opc)
{
    static const char *const sample_fn[3] = {
        "air.sample_texture_2d.v4f32", "air.sample_texture_3d.v4f32",
        "air.sample_texture_cube.v4f32"
    };
    static const char *const size_fn[3][3] = {
        { "air.get_width_texture_2d", "air.get_height_texture_2d", NULL },
        { "air.get_width_texture_3d", "air.get_height_texture_3d",
          "air.get_depth_texture_3d" },
        { "air.get_width_texture_cube", "air.get_height_texture_cube", NULL }
    };
    unsigned wc = w[0] >> 16, bind, kind, dims, i, na = 0;
    Id *s = id(c, w[3]);
    Mod *m = &c->m;
    uint32_t at, n, k, ret, lt, t[8];
    uint32_t f1 = m->t_float;
    V v[8], p[3], r, row;

    if (s->kind != K_TEX || s->binding < 0 ||
        s->binding >= SPV_AIR_MAX_TEX) {
        fail(c, "id %u is not a texture", (unsigned)w[3]);
        return;
    }
    bind = (unsigned)s->binding;
    kind = c->tex_kind[bind];
    dims = kind ? 3 : 2;
    lt = c->tex_int[bind] ? m->t_i32 : f1;
    ret = c->tex_int[bind] ? m->t_i4 : m->t_f4;
    at = def(c, w[1], w[2]);
    n = nslots(c, w[2]);
    v[na] = c->tex[bind];
    t[na++] = c->args[v[0] & ~V_ARG].type;
    switch (opc) {
    case SpvOpImageSampleImplicitLod:
    case SpvOpImageSampleExplicitLod:
    case SpvOpImageSampleProjImplicitLod:
    case SpvOpImageSampleProjExplicitLod: {
        uint32_t mask = wc > 5 ? w[5] : 0, cn = nslots(c, w[4]);
        int proj = opc == SpvOpImageSampleProjImplicitLod ||
                   opc == SpvOpImageSampleProjExplicitLod;

        if (c->tex_int[bind]) {
            fail(c, "an integer image sampled");
            return;
        }
        if (mask & ~(uint32_t)(SpvImageOperandsBiasMask |
                               SpvImageOperandsLodMask)) {
            fail(c, "image operands %#x", (unsigned)mask);
            return;
        }
        for (i = 0; i < dims; i++) {
            p[i] = val(c, w[4], i);
            if (proj) {
                p[i] = FDIV(p[i], val(c, w[4], cn - 1));
            }
        }
        v[na] = c->smp[bind];
        t[na++] = c->args[c->smp[bind] & ~V_ARG].type;
        v[na] = e_vector(c, f1, dims, p);
        t[na++] = ty_simple(m, T_VEC, f1, dims);
        if (kind != 2) {
            /* no offset into the texture; a cube has none to give */
            v[na] = c_i1(m, 0);
            t[na++] = m->t_i1;
            t[na] = ty_simple(m, T_VEC, m->t_i32, dims);
            v[na] = con_add(m, t[na], C_NULL, 0);
            na++;
        }
        /* whether the last is a level, or what is added to the one the
         * derivatives give */
        v[na] = c_i1(m, (mask & SpvImageOperandsLodMask) != 0);
        t[na++] = m->t_i1;
        v[na] = mask ? val(c, w[6], 0) : CF(0.0f);
        t[na++] = f1;
        row = e_load(c, m->t_f4,
                     e_nth(c, c->ptr_f4c, c->sampling, CI(bind * 2)));
        if (!(mask & SpvImageOperandsLodMask)) {
            /* the sampler's own, which Metal's has no place for */
            V own = e_part(c, f1, row, 0);

            v[na - 1] = mask ? FADD(v[na - 1], own) : own;
        }
        r = air_call(c, sample_fn[kind], ret, na, t, v, A_SAMPLE, A_READS);
        if (kind != 2 && bind < SPV_AIR_WHITE) {
            /* A border of a colour Metal has none of. The sampler has a
             * black one, all zeros; once more with a white one, all ones,
             * and what the two differ by is the border's part. */
            uint32_t more = bb_new(m), on = bb_new(m);
            V kept = stack_new(c, m->t_float, 4), colour, white;

            for (k = 0; k < 4; k++) {
                p[0] = e_part(c, f1, r, k);
                stack_put(c, f1, 4, kept, CI(k), p[0]);
            }
            e_cbr(m, e_cmp(m, IC_NE,
                             e_part(c, m->t_i32,
                                    e_cast(m, CAST_BITCAST, m->t_i4, row),
                                    1), CI(0)), more, on);
            start_block(c, more);
            colour = e_load(c, m->t_f4, e_nth(c, c->ptr_f4c, c->sampling,
                                              CI(bind * 2 + 1)));
            v[1] = c->white[bind];
            white = air_call(c, sample_fn[kind], ret, na, t, v, A_SAMPLE,
                             A_READS);
            for (k = 0; k < 4; k++) {
                V had = e_part(c, f1, r, k);
                V part = FSUB(e_part(c, f1, white, k), had);

                stack_put(c, f1, 4, kept, CI(k),
                          FADD(had, FMUL(part, e_part(c, f1, colour, k))));
            }
            e_br(m, on);
            start_block(c, on);
            for (k = 0; k < n && k < 4; k++) {
                c->vals[at + k] = stack_get(c, f1, 4, kept, CI(k));
            }
            return;
        }
        break;
    }
    case SpvOpImageFetch:
        if (kind) {
            fail(c, "a texel of a texture other than a 2D one");
            return;
        }
        p[0] = val(c, w[4], 0);
        p[1] = val(c, w[4], 1);
        v[na] = e_vector(c, m->t_i32, 2, p);
        t[na++] = ty_simple(m, T_VEC, m->t_i32, 2);
        v[na] = (wc > 6 && (w[5] & SpvImageOperandsLodMask))
                    ? val(c, w[6], 0) : CI(0);
        t[na++] = m->t_i32;
        r = air_call(c, c->tex_int[bind] ? "air.read_texture_2d.u.v4i32"
                                         : "air.read_texture_2d.v4f32",
                     ret, na, t, v, A_READ, A_READS);
        break;
    case SpvOpImageQuerySizeLod:
    case SpvOpImageQuerySize:
        v[na] = opc == SpvOpImageQuerySizeLod ? val(c, w[4], 0) : CI(0);
        t[na++] = m->t_i32;
        for (k = 0; k < n && !c->failed; k++) {
            if (k > 2 || !size_fn[kind][k]) {
                fail(c, "size %u of a texture", (unsigned)k);
                return;
            }
            c->vals[at + k] = air_call(c, size_fn[kind][k], m->t_i32, na, t,
                                       v, A_QUERY, A_QUERIES);
        }
        return;
    default:
        fail(c, "image opcode %u", opc);
        return;
    }
    for (k = 0; k < n && k < 4; k++) {
        c->vals[at + k] = e_part(c, lt, r, k);
    }
}

/* --- Inputs and outputs ----------------------------------------------------- */

/* The attribute of the vertex the vertex shader is run on: from the vertex
 * buffer, as the draw describes it */
static void fetch_attribute(Ctx *c, unsigned loc, const Ref *r, unsigned n,
                            int is_int)
{
    Mod *m = &c->m;
    V row, base, format, last, words[4], part[4], x[4];
    V kind_f, kind_u, bgra;
    unsigned k;

    row = e_load(c, m->t_f4, e_nth(c, c->ptr_f4c, c->draw, CI(1 + loc)));
    row = e_cast(m, CAST_BITCAST, m->t_i4, row);
    base = IBIN(B_ADD, IBIN(B_MUL, c->at_vertex, e_part(c, m->t_i32, row, 1)),
                e_part(c, m->t_i32, row, 0));
    if (is_int) {
        x[0] = e_load(c, m->t_i32, e_nth(c, c->ptr_i32d, c->words, base));
        stack_put(c, m->t_i32, r->n, r->arr_i, CI(0), x[0]);
        return;
    }
    format = e_part(c, m->t_i32, row, 2);
    last = IBIN(B_AND, format, CI(3));
    kind_f = e_cmp(m, IC_EQ, IBIN(B_AND, format, CI(12)),
                   CI(SPV_AIR_FMT_FLOAT));
    kind_u = e_cmp(m, IC_EQ, IBIN(B_AND, format, CI(12)),
                   CI(SPV_AIR_FMT_UNORM8));
    bgra = e_cmp(m, IC_NE, IBIN(B_AND, format, CI(SPV_AIR_FMT_BGRA)), CI(0));
    /* never past the vertex: what is not there is its last word again */
    for (k = 0; k < 4; k++) {
        V at = k ? op_binary(c, OP_UMIN, 0, last, CI(k)) : CI(0);

        /* bytes and halves are in fewer words than they are values */
        at = k ? e_select(m, m->t_i32, kind_f, at,
                          k == 1 ? IBIN(B_LSHR, last, CI(1)) : CI(0)) : at;
        words[k] = e_load(c, m->t_i32,
                          e_nth(c, c->ptr_i32d, c->words,
                                k ? IBIN(B_ADD, base, at) : base));
    }
    /* (the second of four bytes is the word after them and goes unused: the
     * vertex buffer is longer than its last vertex) */
    for (k = 0; k < n; k++) {
        V f = e_cast(m, CAST_BITCAST, m->t_float, words[k]);
        V none = CF(k == 3 ? 1.0f : 0.0f), has, u, h, s;

        has = k ? e_cmp(m, IC_UGE, last, CI(k)) : c_i1(m, 1);
        u = k == 0 ? e_select(m, m->t_i32, bgra, CI(16), CI(0))
          : k == 2 ? e_select(m, m->t_i32, bgra, CI(0), CI(16)) : CI(k * 8);
        u = IBIN(B_AND, IBIN(B_LSHR, words[0], u), CI(255));
        u = FDIV(op_convert(c, CAST_UITOFP, u), CF(255.0f));
        h = k & 1 ? words[k / 2] : IBIN(B_SHL, words[k / 2], CI(16));
        s = op_convert(c, CAST_SITOFP, IBIN(B_ASHR, h, CI(16)));
        s = op_binary(c, OP_FMAX, 1, FDIV(s, CF(32767.0f)), CF(-1.0f));
        part[k] = e_select(m, m->t_float, kind_f, f,
                           e_select(m, m->t_float, kind_u, u, s));
        x[k] = k ? e_select(m, m->t_float, has, part[k], none) : part[k];
        stack_put(c, m->t_float, r->n, r->arr_f, CI(k), x[k]);
    }
}

/* Every input but a geometry shader's is a variable on the stack, which has
 * its value before the shader's first instruction */
static void declare_input(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = r->type, type;
    Id *pt = id(c, vt), *of;
    Mod *m = &c->m;
    unsigned n = pt->slots, k, how;
    int is_int;
    V a;

    of = pt->tkind == Y_VEC ? id(c, pt->elem) : pt;
    is_int = of->tkind == Y_INT;
    if (c->stage == 2 && v->builtin == SpvBuiltInPrimitiveId) {
        make_local(c, r);
        stack_put(c, m->t_i32, r->n, r->arr_i, CI(0), c->prim_id);
        return;
    }
    if (c->stage == 2) {
        if (pt->tkind != Y_ARRAY) {
            fail(c, "geometry input is not an array");
            return;
        }
        r->space = R_INPUT;
        r->need_vtx = 1;
        pt = id(c, pt->elem);
        if (pt->tkind == Y_STRUCT) {
            r->sig = 0xffffu; /* gl_in: members resolve when indexed */
            return;
        }
        if (v->location < 0 || v->location >= AIR_MAX_LOC ||
            skind(c, vt, 0) != S_F || pt->slots > 4) {
            fail(c, "unsupported input (builtin %d, location %d)", v->builtin,
                 v->location);
            return;
        }
        r->sig = (uint32_t)v->location;
        r->kind = S_F;
        /* (one the vertex shader does not give is undefined) */
        slot_of(c, c->in, r->sig, c->prim_verts, pt->slots);
        return;
    }
    make_local(c, r);
    if (c->failed) {
        return;
    }
    if (v->builtin == SpvBuiltInFragCoord) {
        a = arg_add(c, ARG_COORD, 0, 0, 4, m->t_f4);
        for (k = 0; k < 4; k++) {
            stack_put(c, m->t_float, r->n, r->arr_f, CI(k),
                      e_part(c, m->t_float, a, k));
        }
        return;
    }
    if (v->builtin == SpvBuiltInFrontFacing) {
        a = arg_add(c, ARG_FACE, 0, 0, 0, m->t_i1);
        stack_put(c, m->t_i32, r->n, r->arr_i, CI(0), from_bool(c, a));
        return;
    }
    if (v->builtin == SpvBuiltInVertexIndex ||
        v->builtin == SpvBuiltInVertexId) {
        stack_put(c, m->t_i32, r->n, r->arr_i, CI(0), c->corner);
        return;
    }
    if (v->builtin >= 0 || v->location < 0 || v->location >= AIR_MAX_LOC ||
        n > 4 || (of->tkind != Y_FLOAT && !is_int)) {
        fail(c, "unsupported input (builtin %d, location %d)", v->builtin,
             v->location);
        return;
    }
    if (c->stage == 1) {
        if (v->location >= SPV_AIR_MAX_ATTRS || (is_int && n != 1)) {
            fail(c, "attribute %d", v->location);
            return;
        }
        c->out->input_mask |= 1u << v->location;
        if (is_int) {
            c->out->input_int_mask |= 1u << v->location;
        }
        fetch_attribute(c, (unsigned)v->location, r, n, is_int);
        return;
    }
    if (is_int) {
        fail(c, "an integer from the vertex shader");
        return;
    }
    how = v->flat ? 1 : v->nopersp ? 2 : 0;
    type = n == 1 ? m->t_float : ty_simple(m, T_VEC, m->t_float, n);
    a = arg_add(c, ARG_VARYING, (unsigned)v->location, how, n, type);
    for (k = 0; k < n; k++) {
        stack_put(c, m->t_float, r->n, r->arr_f, CI(k),
                  n == 1 ? a : e_part(c, m->t_float, a, k));
    }
}

/* What the vertex shader gave for a vertex of the primitive */
static V load_input(Ctx *c, const Ref *r, uint32_t k)
{
    const AirSlot *s;
    V at;

    if (r->sig >= AIR_MAX_LOC + 2 || r->vtx == V_NONE) {
        fail(c, "load of a whole input");
        return CF(0.0f);
    }
    s = &c->in[r->sig];
    if (!s->n || r->off + k >= s->n) {
        fail(c, "input %u is not given", (unsigned)r->sig);
        return CF(0.0f);
    }
    if (is_const(r->vtx)) {
        at = CI(c->m.con[r->vtx & V_IDX].bits * s->n + r->off + k);
    } else {
        at = IBIN(B_ADD, IBIN(B_MUL, r->vtx, CI(s->n)), CI(r->off + k));
    }
    return stack_get(c, c->m.t_float, s->len, s->arr, at);
}

static void declare_output(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = r->type;
    Id *pt = id(c, vt);
    int block = pt->tkind == Y_STRUCT;
    AirOut *o;

    make_local(c, r);
    if (c->n_outs >= AIR_MAX_OUTS) {
        fail(c, "too many outputs");
        return;
    }
    o = &c->outs[c->n_outs];
    memset(o, 0, sizeof(*o));
    o->var = var;
    if (c->stage == 0) {
        if (v->builtin == SpvBuiltInFragDepth) {
            o->kind = OUT_DEPTH;
            o->n = 1;
        } else if (v->builtin < 0 && v->location >= 0 && v->location < 8 &&
                   !block && pt->slots <= 4 && skind(c, vt, 0) == S_F) {
            o->kind = OUT_TARGET;
            o->slot = (uint8_t)v->location;
            o->n = (uint8_t)pt->slots;
            c->out->target_mask |= 1u << v->location;
        } else {
            fail(c, "unsupported output (builtin %d, location %d)",
                 v->builtin, v->location);
            return;
        }
        c->n_outs++;
        return;
    }
    if (block || v->builtin == SpvBuiltInPosition) {
        o->kind = OUT_POSITION;
    } else if (v->builtin == SpvBuiltInPointSize) {
        o->kind = OUT_SIZE;
    } else if (v->builtin < 0 && v->location >= 0 &&
               v->location < AIR_MAX_LOC && pt->slots <= 4 &&
               skind(c, vt, 0) == S_F) {
        o->kind = OUT_VARYING;
        o->slot = (uint8_t)v->location;
    } else {
        fail(c, "unsupported output (builtin %d, location %d)", v->builtin,
             v->location);
        return;
    }
    o->n = (uint8_t)pt->slots;
    c->n_outs++;
}

/* One output into its place: vertex vtx of the primitive's, or (V_NONE)
 * the one given back */
static void put_output(Ctx *c, Ref *r, unsigned loc, unsigned n, V vtx)
{
    AirSlot *s;
    uint32_t at = new_vals(c, n), k;

    load_ref(c, r, at);
    if (c->failed) {
        return;
    }
    s = vtx == V_NONE ? slot_of(c, c->fin, loc, 1, n)
                      : slot_of(c, c->in, loc, c->prim_verts, n);
    for (k = 0; k < n && k < s->n; k++) {
        V to = vtx == V_NONE ? CI(k)
             : IBIN(B_ADD, IBIN(B_MUL, vtx, CI(s->n)), CI(k));

        stack_put(c, c->m.t_float, s->len, s->arr, to, c->vals[at + k]);
    }
}

static void put_outputs(Ctx *c, V vtx)
{
    unsigned i, m;

    for (i = 0; i < c->n_outs && !c->failed; i++) {
        const AirOut *o = &c->outs[i];
        Ref r = c->refs[id(c, o->var)->v];
        Id *pt = id(c, r.type);

        if (pt->tkind != Y_STRUCT) {
            put_output(c, &r, o->kind == OUT_POSITION ? LOC_POSITION
                            : o->kind == OUT_SIZE ? LOC_SIZE : o->slot,
                       pt->slots, vtx);
            continue;
        }
        for (m = 0; m < pt->count; m++) {
            MemberDec *d = mdec(c, r.type, m, 0);
            Ref part = r;

            part.type = pt->def[2 + m];
            r.off += id(c, part.type)->slots;
            if (d && d->builtin == SpvBuiltInPosition) {
                put_output(c, &part, LOC_POSITION, 4, vtx);
            } else if (d && d->builtin == SpvBuiltInPointSize) {
                put_output(c, &part, LOC_SIZE, 1, vtx);
            }
        }
    }
}

static void emit_end(Ctx *c, int outputs)
{
    if (c->stage == 1 && outputs) {
        put_outputs(c, c->merged ? c->vertex : V_NONE);
    }
    e_br(&c->m, c->stage == 1 && c->merged ? c->after : c->leave);
}

/* The vertex this run is for is given back, and the function is through;
 * any other is counted */
static void emit_vertex(Ctx *c)
{
    Mod *m = &c->m;
    V n = stack_get(c, m->t_i32, 1, c->counter, CI(0));
    uint32_t yes = bb_new(m), no = bb_new(m);

    e_cbr(m, e_cmp(m, IC_EQ, n, c->wanted), yes, no);
    start_block(c, yes);
    put_outputs(c, V_NONE);
    e_br(m, c->leave);
    start_block(c, no);
    stack_put(c, m->t_i32, 1, c->counter, CI(0), IBIN(B_ADD, n, CI(1)));
}

static void end_primitive(Ctx *c)
{
    /* they are drawn as a list: each has all its vertices to itself */
    (void)c;
}

static void setup_stage(Ctx *c)
{
    c->n_outs = 0;
    if (c->stage == 2) {
        c->pos_in = LOC_POSITION;
        c->size_in = c->in[LOC_SIZE].n ? LOC_SIZE : -1;
    }
}

static int exact_root(Ctx *c, const Ins *i)
{
    /* what goes into the depth is marked where it is given back */
    (void)c;
    (void)i;
    return 0;
}

/* --- The function around the shaders ---------------------------------------- */

static void function_start(Ctx *c, unsigned flags)
{
    Mod *m = &c->m;
    unsigned i;

    m->v35 = 1;
    m->t_void = ty_simple(m, T_VOID, 0, 0);
    m->t_float = ty_simple(m, T_FLOAT, 0, 0);
    m->t_i32 = ty_simple(m, T_INT, 32, 0);
    m->t_i1 = ty_simple(m, T_INT, 1, 0);
    m->t_meta = ty_simple(m, T_META, 0, 0);
    m->t_f4 = ty_simple(m, T_VEC, m->t_float, 4);
    m->t_i4 = ty_simple(m, T_VEC, m->t_i32, 4);
    c->ptr_f4c = ty_as(m, m->t_f4, 2);
    c->ptr_i32d = ty_as(m, m->t_i32, 1);
    /* the first of a GEP's two and the size of an alloca */
    c_i32(m, 0);
    c_i32(m, 1);
    c->flags = flags;
    c->ubo = c->push = c->draw = c->words = c->indices = V_NONE;
    for (i = 0; i < SPV_AIR_MAX_TEX; i++) {
        c->tex[i] = c->smp[i] = V_NONE;
    }
    c->prim_id = c->wanted = c->vertex = c->corner = c->at_vertex = V_NONE;
    c->leave = bb_new(m);
    start_block(c, bb_new(m));
}

/* the results given back: a structure of them, or a single colour itself.
 * Position, varyings by location, size; or colours, then the depth. */
static void function_end(Ctx *c)
{
    Mod *m = &c->m;
    uint32_t types[TY_MAX_EL], ret, o[3];
    V got[AIR_MAX_LOC + 2], v[4], r;
    unsigned i, k, n = 0, pass;

    start_block(c, c->leave);
    if (c->stage != 0) {
        AirOut *out = c->outs;

        for (i = 0; i < AIR_MAX_LOC + 2 && !c->failed; i++) {
            /* the position first */
            unsigned loc = i == 0 ? LOC_POSITION
                         : i == AIR_MAX_LOC + 1 ? LOC_SIZE : i - 1;
            const AirSlot *s = &c->fin[loc];

            if (!s->n || (loc == LOC_SIZE && c->out->out_prim != 1)) {
                continue;
            }
            for (k = 0; k < s->n; k++) {
                v[k] = stack_get(c, m->t_float, s->len, s->arr, CI(k));
                if (loc == LOC_POSITION && k == 1) {
                    v[k] = FNEG(v[k]); /* Metal's y goes up */
                }
            }
            got[n] = e_vector(c, m->t_float, s->n, v);
            types[n] = s->n == 1 ? m->t_float
                                 : ty_simple(m, T_VEC, m->t_float, s->n);
            out[n].kind = loc == LOC_POSITION ? OUT_POSITION
                        : loc == LOC_SIZE ? OUT_SIZE : OUT_VARYING;
            out[n].slot = (uint8_t)loc;
            out[n].n = (uint8_t)s->n;
            n++;
        }
        if (!n || out[0].kind != OUT_POSITION) {
            fail(c, "vertex shader without a position");
            return;
        }
        c->n_outs = n;
    } else {
        AirOut sorted[AIR_MAX_OUTS];

        for (pass = 0; pass < 9; pass++) {
            for (i = 0; i < c->n_outs && !c->failed; i++) {
                const AirOut *out = &c->outs[i];
                Ref ref = c->refs[id(c, out->var)->v];
                size_t first = m->body.n;
                uint32_t at;

                if ((out->kind == OUT_DEPTH ? 8u : out->slot) != pass) {
                    continue;
                }
                at = new_vals(c, out->n);
                load_ref(c, &ref, at);
                if (c->failed) {
                    return;
                }
                for (k = 0; k < out->n; k++) {
                    v[k] = c->vals[at + k];
                }
                if (out->kind == OUT_DEPTH) {
                    for (; first < m->body.n; first++) {
                        m->body.p[first].exact = 1;
                    }
                }
                got[n] = e_vector(c, m->t_float, out->n, v);
                types[n] = out->n == 1 ? m->t_float
                         : ty_simple(m, T_VEC, m->t_float, out->n);
                sorted[n++] = *out;
            }
        }
        memcpy(c->outs, sorted, sizeof(sorted[0]) * n);
    }
    if (!n) {
        ret = m->t_void;
        emit(m, I_RET, 0, 0, 0, NULL);
    } else if (c->stage == 0 && n == 1 && c->outs[0].kind == OUT_TARGET) {
        ret = types[0];
        emit(m, I_RET, 0, 0, 1, &got[0]);
    } else {
        ret = ty_list(m, T_STRUCT, NULL, 0, n, types);
        r = c_undef(m, ret);
        for (i = 0; i < n; i++) {
            o[0] = r;
            o[1] = got[i];
            o[2] = i;
            r = emit(m, I_INSVAL, ret, 1, 3, o);
        }
        emit(m, I_RET, 0, 0, 1, &r);
    }
    for (i = 0; i < m->nargs; i++) {
        types[i] = c->args[i].type;
    }
    m->main_fn = fn_add(m, SPV_AIR_NAME,
                        ty_list(m, T_FUNC, NULL, ret, m->nargs, types), 1);
    if (!m->oom) {
        m->fn[m->main_fn].attrs = A_MAIN;
    }
}

/* --- Metadata --------------------------------------------------------------- */

static const char *type_name(unsigned n)
{
    static const char *const names[4] = { "float", "float2", "float3",
                                          "float4" };

    return names[(n - 1) & 3];
}

static uint32_t md_out(Ctx *c, const AirOut *o, int plain)
{
    Mod *m = &c->m;
    uint32_t f[8];
    const char *name;
    unsigned n = 0;

    switch (o->kind) {
    case OUT_POSITION:
        f[n++] = md_str(m, "air.position");
        name = "position";
        break;
    case OUT_SIZE:
        f[n++] = md_str(m, "air.point_size");
        name = "size";
        break;
    case OUT_VARYING:
        f[n++] = md_str(m, "air.vertex_output");
        f[n++] = md_str(m, name_of(c, "user(locn#)", o->slot));
        name = name_of(c, "out#", o->slot);
        break;
    case OUT_TARGET:
        f[n++] = md_str(m, "air.render_target");
        f[n++] = md_i32(m, o->slot);
        name = name_of(c, "out#", o->slot);
        break;
    default:
        f[n++] = md_str(m, "air.depth");
        f[n++] = md_str(m, "air.depth_qualifier");
        f[n++] = md_str(m, "air.any");
        name = "depth";
        break;
    }
    f[n++] = md_str(m, "air.arg_type_name");
    f[n++] = md_str(m, type_name(o->n));
    if (!plain) {
        f[n++] = md_str(m, "air.arg_name");
        f[n++] = md_str(m, name);
    }
    return md_node(m, n, f);
}

static uint32_t md_arg(Ctx *c, unsigned number)
{
    static const char *const textures[8] = {
        "texture2d<float, sample>", "texture3d<float, sample>",
        "texturecube<float, sample>", "", "texture2d<uint, sample>", "", "",
        ""
    };
    const AirArg *a = &c->args[number];
    Mod *m = &c->m;
    uint32_t f[16];
    const char *type = "float4", *name = "in#";
    unsigned n = 0, called = number;

    f[n++] = md_i32(m, number);
    switch (a->kind) {
    case ARG_VERTEX_ID:
        f[n++] = md_str(m, "air.vertex_id");
        type = "uint";
        break;
    case ARG_VARYING:
        f[n++] = md_str(m, "air.fragment_input");
        f[n++] = md_str(m, name_of(c, "user(locn#)", a->slot));
        if (a->how == 1) {
            f[n++] = md_str(m, "air.flat");
        } else {
            f[n++] = md_str(m, "air.center");
            f[n++] = md_str(m, a->how == 2 ? "air.no_perspective"
                                           : "air.perspective");
        }
        type = type_name(a->n);
        break;
    case ARG_COORD:
        f[n++] = md_str(m, "air.position");
        f[n++] = md_str(m, "air.center");
        f[n++] = md_str(m, "air.no_perspective");
        break;
    case ARG_FACE:
        f[n++] = md_str(m, "air.front_facing");
        type = "bool";
        break;
    case ARG_CONSTANT:
    case ARG_WORDS:
        f[n++] = md_str(m, "air.buffer");
        f[n++] = md_str(m, "air.location_index");
        f[n++] = md_i32(m, a->slot);
        f[n++] = md_i32(m, 1);
        f[n++] = md_str(m, "air.read");
        f[n++] = md_str(m, "air.arg_type_size");
        f[n++] = md_i32(m, a->kind == ARG_WORDS ? 4 : 16);
        f[n++] = md_str(m, "air.arg_type_align_size");
        f[n++] = md_i32(m, a->kind == ARG_WORDS ? 4 : 16);
        if (a->kind == ARG_WORDS) {
            type = "uint";
        }
        name = "buffer#";
        called = a->slot;
        break;
    case ARG_TEXTURE:
        f[n++] = md_str(m, "air.texture");
        f[n++] = md_str(m, "air.location_index");
        f[n++] = md_i32(m, a->slot);
        f[n++] = md_i32(m, 1);
        f[n++] = md_str(m, "air.sample");
        type = textures[a->how & 7];
        name = "texture#";
        called = a->slot;
        break;
    default:
        f[n++] = md_str(m, "air.sampler");
        f[n++] = md_str(m, "air.location_index");
        f[n++] = md_i32(m, a->slot);
        f[n++] = md_i32(m, 1);
        type = "sampler";
        name = "sampler#";
        called = a->slot;
        break;
    }
    f[n++] = md_str(m, "air.arg_type_name");
    f[n++] = md_str(m, type);
    f[n++] = md_str(m, "air.arg_name");
    f[n++] = md_str(m, name_of(c, name, called));
    return md_node(m, n, f);
}

static uint32_t md_strings(Mod *m, const char *s)
{
    uint32_t f = md_str(m, s);

    return md_node(m, 1, &f);
}

static void build_metadata(Ctx *c)
{
    Mod *m = &c->m;
    uint32_t f[4], list[AIR_MAX_ARGS], node, pair;
    int plain = c->stage == 0 && c->n_outs == 1 &&
                c->outs[0].kind == OUT_TARGET;
    unsigned i;

    pair = ty_array(m, m->t_i32, 2);
    f[0] = md_i32(m, 2);
    f[1] = md_str(m, "SDK Version");
    f[2] = md_val(m, pair, con_add(m, pair, C_PAIR,
                                   (c->flags & SPV_AIR_IOS)
                                       ? 14u << 16 | 2u : 11u << 16 | 1u));
    list[0] = md_node(m, 3, f);
    f[0] = md_i32(m, 1);
    f[1] = md_str(m, "wchar_size");
    f[2] = md_i32(m, 4);
    list[1] = md_node(m, 3, f);
    md_named(m, "llvm.module.flags", 2, list);
    node = md_strings(m, "parallel-xbox spv-air");
    md_named(m, "llvm.ident", 1, &node);
    f[0] = md_i32(m, 1);
    f[1] = md_i32(m, 8);
    f[2] = md_i32(m, 0);
    node = md_node(m, 3, f);
    md_named(m, "air.version", 1, &node);
    f[0] = md_str(m, "Metal");
    f[1] = md_i32(m, 1);
    f[2] = md_i32(m, 1);
    f[3] = md_i32(m, 0);
    node = md_node(m, 4, f);
    md_named(m, "air.language_version", 1, &node);
    list[0] = md_strings(m, "air.compile.denorms_disable");
    list[1] = md_strings(m, "air.compile.fast_math_disable");
    list[2] = md_strings(m, "air.compile.framebuffer_fetch_disable");
    md_named(m, "air.compile_options", 3, list);

    f[0] = md_val(m, ty_ptr(m, m->fn[m->main_fn].type), V_FN | m->main_fn);
    for (i = 0; i < c->n_outs; i++) {
        list[i] = md_out(c, &c->outs[i], plain);
    }
    f[1] = md_node(m, c->n_outs, list);
    for (i = 0; i < m->nargs; i++) {
        list[i] = md_arg(c, i);
    }
    f[2] = md_node(m, m->nargs, list);
    node = md_node(m, 3, f);
    md_named(m, c->stage == 0 ? "air.fragment" : "air.vertex", 1, &node);
}

/* --- LLVM 3.5's records ------------------------------------------------------ */

/* Metadata had a type then, and a constant in it no number of its own */
static void write_metadata(Mod *m)
{
    uint32_t *number, next = 0;
    size_t i;
    unsigned k;

    number = (uint32_t *)calloc(m->nmd + 1, sizeof(uint32_t));
    if (!number) {
        m->oom = 1;
        return;
    }
    block_enter(&m->bits, 15, 3);
    for (i = 0; i < m->nmd; i++) {
        const Md *d = &m->md[i];

        if (d->kind == MD_STR) {
            rec_str(m, d->str);
            rec_emit(m, 1);
            number[i] = next++;
        } else if (d->kind == MD_NODE) {
            for (k = 0; k < d->n; k++) {
                uint32_t of = m->mdo[d->a + k] - 1;
                const Md *e = &m->md[of];

                rec_push(m, e->kind == MD_VAL ? e->a : m->t_meta);
                rec_push(m, e->kind == MD_VAL ? value_number(m, e->b)
                                              : number[of]);
            }
            rec_emit(m, 8);
            number[i] = next++;
        }
    }
    for (i = 0; i < m->nmd; i++) {
        const Md *d = &m->md[i];

        if (d->kind != MD_NAMED) {
            continue;
        }
        rec_str(m, d->str);
        rec_emit(m, 4);
        for (k = 0; k < d->n; k++) {
            rec_push(m, number[m->mdo[d->a + k] - 1]);
        }
        rec_emit(m, 10);
    }
    block_end(&m->bits);
    free(number);
}

/* attributes, and the groups they come in */
enum { AT_NOCAPTURE = 11, AT_NODUPLICATE = 12, AT_NOUNWIND = 18,
       AT_READNONE = 20, AT_READONLY = 21 };
enum { G_MAIN = 1, G_MATH, G_READS, G_DISCARD, G_QUERIES, G_ARG };
#define OF_FUNCTION 0xffffffffu

static void attr_group(Mod *m, unsigned group, uint32_t of, unsigned a,
                       unsigned b, unsigned e)
{
    unsigned at[3], i;

    at[0] = a;
    at[1] = b;
    at[2] = e;
    rec_push(m, group);
    rec_push(m, of);
    for (i = 0; i < 3; i++) {
        if (at[i]) {
            rec_push(m, 0);
            rec_push(m, at[i]);
        }
    }
    rec_emit(m, 3);
}

static void write_attributes(Ctx *c)
{
    /* what Apple's compiler says of a function whose arithmetic is to stay
     * as it is written */
    static const char *const pairs[11][2] = {
        { "correctly-rounded-divide-sqrt-fp-math", "false" },
        { "disable-tail-calls", "false" }, { "less-precise-fpmad", "false" },
        { "no-infs-fp-math", "false" }, { "no-jump-tables", "false" },
        { "no-nans-fp-math", "false" }, { "no-signed-zeros-fp-math", "false" },
        { "no-trapping-math", "true" }, { "stack-protector-buffer-size", "8" },
        { "unsafe-fp-math", "false" }, { "use-soft-float", "false" }
    };
    Mod *m = &c->m;
    unsigned i, k;

    block_enter(&m->bits, 10, 3);
    rec_push(m, G_MAIN);
    rec_push(m, OF_FUNCTION);
    if (c->stage == 0) {
        rec_push(m, 0);
        rec_push(m, AT_NODUPLICATE);
    }
    rec_push(m, 0);
    rec_push(m, AT_NOUNWIND);
    for (i = 0; i < 11; i++) {
        rec_push(m, 4); /* a name and a value, each ended by a zero */
        for (k = 0; k < 2; k++) {
            rec_str(m, pairs[i][k]);
            rec_push(m, 0);
        }
    }
    rec_emit(m, 3);
    attr_group(m, G_MATH, OF_FUNCTION, AT_NOUNWIND, AT_READNONE, 0);
    attr_group(m, G_READS, OF_FUNCTION, AT_NODUPLICATE, AT_NOUNWIND,
               AT_READONLY);
    attr_group(m, G_DISCARD, OF_FUNCTION, AT_NODUPLICATE, AT_NOUNWIND, 0);
    attr_group(m, G_QUERIES, OF_FUNCTION, AT_NOUNWIND, AT_READONLY, 0);
    for (i = 0; i < 2 || i < m->nargs; i++) {
        if (i < 2 || arg_is_pointer(&c->args[i])) {
            attr_group(m, G_ARG + i, i + 1, AT_NOCAPTURE, AT_READONLY, 0);
        }
    }
    block_end(&m->bits);

    /* the lists, in the order of A_MAIN and those after it */
    block_enter(&m->bits, 9, 3);
    for (i = 0; i < m->nargs; i++) {
        if (arg_is_pointer(&c->args[i])) {
            rec_push(m, G_ARG + i);
        }
    }
    rec1(m, 2, G_MAIN);
    rec1(m, 2, G_MATH);
    rec_push(m, G_ARG);
    rec_push(m, G_ARG + 1);
    rec1(m, 2, G_READS);
    rec_push(m, G_ARG);
    rec1(m, 2, G_READS);
    rec1(m, 2, G_DISCARD);
    rec_push(m, G_ARG);
    rec1(m, 2, G_QUERIES);
    rec1(m, 2, G_READS);
    rec1(m, 2, G_QUERIES);
    block_end(&m->bits);
}

static void write_module(Ctx *c)
{
    Mod *m = &c->m;
    Bits *b = &m->bits;
    size_t i;
    unsigned k;

    bits_byte(b, 'B');
    bits_byte(b, 'C');
    bits_byte(b, 0xc0);
    bits_byte(b, 0xde);
    b->width = 2;
    block_enter(b, 8, 3);
    rec1(m, 1, 1); /* VERSION: operands are relative */
    write_attributes(c);
    write_types(m);
    rec_str(m, (c->flags & SPV_AIR_IOS) ? "air64-apple-ios9.0.0"
                                        : "air64-apple-macosx10.11.0");
    rec_emit(m, 2);
    rec_str(m, "e-i64:64-v16:16-v24:32-v32:32-v48:64-v96:128-v192:256-"
               "v256:256-v512:512-v1024:1024-n8:16:32");
    rec_emit(m, 3);
    for (i = 0; i < m->nfn; i++) {
        /* its type, a declaration, its attributes, and nothing else */
        rec_push(m, ty_ptr(m, m->fn[i].type));
        rec_push(m, 0);
        rec_push(m, m->fn[i].body ? 0 : 1);
        rec_push(m, 0);
        rec_push(m, m->fn[i].attrs);
        for (k = 5; k < 13; k++) {
            rec_push(m, 0);
        }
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

/* --- The container ---------------------------------------------------------- */

#define ROUND16(n) (((n) + 15) & ~(size_t)15)

static uint8_t *put_le(uint8_t *p, uint32_t v, unsigned bytes)
{
    unsigned i;

    for (i = 0; i < bytes; i++) {
        *p++ = i < 4 ? (uint8_t)(v >> (8 * i)) : 0;
    }
    return p;
}

static uint8_t *put_tag(uint8_t *p, const char *name, unsigned size)
{
    memcpy(p, name, 4);
    return put_le(p + 4, size, 2);
}

static uint8_t *put_end(uint8_t *p)
{
    memcpy(p, "ENDT", 4);
    return p + 4;
}

/* One function in a library, with the tags Apple's metallib writes in the
 * order it writes them, and the bitcode in the wrapper it has there */
static int build_container(Ctx *c)
{
    const Bits *b = &c->m.bits;
    const size_t code = ROUND16(20 + b->n);
    struct sha256_state sha;
    uint8_t *head, *p, *entry, *hash, *wrap;
    size_t entries, public_at, private_at, start;

    head = (uint8_t *)calloc(1, 512 + code);
    if (!head) {
        return 0;
    }
    p = put_le(head + 88, 1, 4); /* one function */
    entry = p;
    p = put_tag(p + 4, "NAME", sizeof(SPV_AIR_NAME));
    memcpy(p, SPV_AIR_NAME, sizeof(SPV_AIR_NAME));
    p = put_tag(p + sizeof(SPV_AIR_NAME), "TYPE", 1);
    *p++ = c->stage == 0 ? 1 : 0;
    hash = p = put_tag(p, "HASH", 32);
    p = put_tag(p + 32, "MDSZ", 8);
    p = put_le(p, (uint32_t)code, 8);
    p = put_tag(p, "OFFT", 24) + 24;
    p = put_tag(p, "VERS", 8);
    p = put_le(p, 1, 2);
    p = put_le(p, 8, 2);
    p = put_le(p, 1, 2);
    p = put_le(p, 1, 2);
    p = put_end(p);
    entries = (size_t)(p - entry);
    put_le(entry, (uint32_t)entries, 4);
    public_at = (size_t)(p - head);
    p = put_end(put_le(p, 4, 4));
    private_at = (size_t)(p - head);
    p = put_end(put_le(p, 4, 4));
    start = ROUND16((size_t)(p - head));

    wrap = head + start;
    p = put_le(wrap, 0x0b17c0deu, 4);
    p = put_le(p, 0, 4);
    p = put_le(p, 20, 4);
    p = put_le(p, (uint32_t)b->n, 4);
    p = put_le(p, 0xffffffffu, 4);
    memcpy(p, b->p, b->n);
    sha256_stream_init(&sha, 0);
    sha256_stream_update(&sha, wrap, code);
    sha256_stream_final(&sha, hash);

    memcpy(head, "MTLB", 4);
    p = put_le(head + 4, (c->flags & SPV_AIR_IOS) ? 0x0001 : 0x8001, 2);
    p = put_le(p, 2, 2);
    p = put_le(p, 2, 2) + 6;
    p = put_le(p, (uint32_t)(start + code), 8);
    p = put_le(p, 88, 8);
    p = put_le(p, (uint32_t)entries, 8);
    p = put_le(p, (uint32_t)public_at, 8);
    p = put_le(p, (uint32_t)(private_at - public_at), 8);
    p = put_le(p, (uint32_t)private_at, 8);
    p = put_le(p, (uint32_t)(start - private_at), 8);
    p = put_le(p, (uint32_t)start, 8);
    put_le(p, (uint32_t)code, 8);
    c->out->bytes = head;
    c->out->size = start + code;
    return 1;
}

static int finish(Ctx *c)
{
    SpvAirResult *out = c->out;
    int ok = 0;

    if (!c->failed) {
        function_end(c);
    }
    if (!c->failed) {
        mark_exact(c);
        build_metadata(c);
    }
    if (!c->failed) {
        write_module(c);
        ok = !c->m.oom && !c->m.bits.oom && build_container(c);
        if (!ok) {
            fail(c, "out of memory");
        }
    }
    if (!ok) {
        out->input_mask = out->input_int_mask = 0;
        out->tex_mask = out->cb_mask = out->target_mask = 0;
    }
    ctx_free(c);
    return ok;
}

static Ctx *begin(unsigned flags, SpvAirResult *out)
{
    Ctx *c = (Ctx *)calloc(1, sizeof(Ctx));

    memset(out, 0, sizeof(*out));
    if (!c) {
        strcpy(out->error, "out of memory");
        return NULL;
    }
    ctx_init(c, out);
    function_start(c, flags);
    return c;
}

int spv_to_air_fragment(const uint32_t *words, size_t num_words,
                        unsigned flags, SpvAirResult *out)
{
    Ctx *c = begin(flags, out);

    if (!c) {
        return 0;
    }
    if (module_open(c, words, num_words) && module_emit(c) && c->stage != 0) {
        fail(c, "not a fragment shader");
    }
    return finish(c);
}

int spv_air_inputs(const uint32_t *words, size_t num_words, uint32_t *mask,
                   uint32_t *int_mask)
{
    enum { INPUTS = 32 };
    uint32_t var[INPUTS], type[INPUTS], pointed[INPUTS], where[INPUTS];
    const uint32_t *w, *end = words + num_words;
    unsigned n = 0, i;
    int vertex = 0;

    *mask = *int_mask = 0;
    if (num_words < 5 || words[0] != SpvMagicNumber) {
        return 0;
    }
#define EACH_WORD \
    for (w = words + 5; w < end && w[0] >> 16 && \
                        w + (w[0] >> 16) <= end; w += w[0] >> 16)
    EACH_WORD {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;

        if (opc == SpvOpEntryPoint && wc > 2) {
            vertex = w[1] == SpvExecutionModelVertex;
        } else if (opc == SpvOpVariable && wc > 3 && n < INPUTS &&
                   w[3] == SpvStorageClassInput) {
            type[n] = w[1];
            var[n] = w[2];
            pointed[n] = 0;
            where[n++] = ~0u;
        }
    }
    EACH_WORD {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;

        for (i = 0; i < n; i++) {
            if (opc == SpvOpDecorate && wc > 3 && w[1] == var[i] &&
                w[2] == SpvDecorationLocation) {
                where[i] = w[3];
            } else if (opc == SpvOpTypePointer && wc > 3 && w[1] == type[i]) {
                pointed[i] = w[3];
            }
        }
    }
    EACH_WORD {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;

        for (i = 0; i < n; i++) {
            if (where[i] >= SPV_AIR_MAX_ATTRS) {
                continue;
            }
            if ((opc == SpvOpLoad || opc == SpvOpAccessChain ||
                 opc == SpvOpInBoundsAccessChain) && wc > 3 &&
                w[3] == var[i]) {
                *mask |= 1u << where[i];
            } else if (opc == SpvOpTypeInt && wc > 1 && w[1] == pointed[i]) {
                *int_mask |= 1u << where[i];
            }
        }
    }
#undef EACH_WORD
    *int_mask &= *mask;
    return vertex;
}

int spv_air_geometry(const uint32_t *words, size_t num_words, unsigned *in,
                     unsigned *out_verts, unsigned *out_prim)
{
    const uint32_t *w, *end = words + num_words;
    unsigned got = 0;

    *in = *out_verts = *out_prim = 0;
    if (num_words < 5 || words[0] != SpvMagicNumber) {
        return 0;
    }
    for (w = words + 5; w < end && w[0] >> 16 &&
                        w + (w[0] >> 16) <= end; w += w[0] >> 16) {
        if ((w[0] & 0xffff) == SpvOpEntryPoint && (w[0] >> 16) > 2) {
            got = w[1] == SpvExecutionModelGeometry;
        }
        if ((w[0] & 0xffff) != SpvOpExecutionMode || (w[0] >> 16) < 3) {
            continue;
        }
        switch (w[2]) {
        case SpvExecutionModeInputPoints: *in = 1; break;
        case SpvExecutionModeInputLines: *in = 2; break;
        case SpvExecutionModeTriangles: *in = 3; break;
        case SpvExecutionModeInputLinesAdjacency: *in = 4; break;
        case SpvExecutionModeOutputPoints: *out_prim = 1; break;
        case SpvExecutionModeOutputLineStrip: *out_prim = 2; break;
        case SpvExecutionModeOutputTriangleStrip: *out_prim = 3; break;
        case SpvExecutionModeOutputVertices:
            if ((w[0] >> 16) > 3) {
                *out_verts = w[3];
            }
            break;
        default: break;
        }
    }
    /* a strip's are told apart by EndPrimitive() alone, after as many as
     * one has: what the core's geometry shaders do */
    return got && *in && *out_prim && *out_verts &&
           *out_verts % *out_prim == 0;
}

int spv_to_air_vertex(const uint32_t *vs, size_t num_vs, const uint32_t *gs,
                      size_t num_gs, unsigned flags, SpvAirResult *out)
{
    Ctx *c = begin(flags, out);
    Mod *m;
    V vid, row, start, base, step, mode, prim, at, at_index, k, indexed;
    uint32_t loop = 0;
    unsigned verts = 1, given = 1, kind = 3;

    if (!c) {
        return 0;
    }
    m = &c->m;
    c->merged = gs != NULL;
    c->prim_verts = 1;
    if (gs) {
        if (!spv_air_geometry(gs, num_gs, &verts, &given, &kind)) {
            fail(c, "not a geometry shader this can take");
            return finish(c);
        }
        c->prim_verts = verts;
    } else if (flags & SPV_AIR_POINTS) {
        given = 6;
    }
    out->out_verts = given;
    out->out_prim = kind;

    vid = arg_add(c, ARG_VERTEX_ID, 0, 0, 0, m->t_i32);
    c->corner = vid;
    if (gs || (flags & SPV_AIR_POINTS)) {
        c->draw = arg_add(c, ARG_CONSTANT, SPV_AIR_BUF_DRAW, 0, 0,
                          c->ptr_f4c);
        c->words = arg_add(c, ARG_WORDS, SPV_AIR_BUF_VERTICES, 0, 0,
                           c->ptr_i32d);
        c->indices = arg_add(c, ARG_WORDS, SPV_AIR_BUF_INDICES, 0, 0,
                             c->ptr_i32d);
        row = e_load(c, m->t_f4, e_nth(c, c->ptr_f4c, c->draw, CI(0)));
        row = e_cast(m, CAST_BITCAST, m->t_i4, row);
        mode = e_part(c, m->t_i32, row, 0);
        start = e_part(c, m->t_i32, row, 1);
        base = e_part(c, m->t_i32, row, 2);
        step = e_part(c, m->t_i32, row, 3);
        indexed = e_cmp(m, IC_NE,
                        IBIN(B_AND, mode, CI(SPV_AIR_DRAW_INDEXED)), CI(0));
        prim = IBIN(B_UDIV, vid, CI(given));
        c->wanted = IBIN(B_UREM, vid, CI(given));
        at = IBIN(B_ADD, start, IBIN(B_MUL, prim, step));
        if (gs) {
            V strip = IBIN(B_LSHR, IBIN(B_AND, mode,
                                        CI(SPV_AIR_DRAW_STRIP)), CI(1));
            V turned = IBIN(B_AND, prim, strip), other;

            /* a strip's primitives are numbered by where they begin */
            c->prim_id = IBIN(B_MUL, prim, op_binary(c, OP_UMAX, 0, step,
                                                     CI(1)));
            c->prim_id = e_select(m, m->t_i32,
                                  e_cmp(m, IC_ULT, step, CI(verts)),
                                  c->prim_id, prim);
            c->vertex = stack_new(c, m->t_i32, 1);
            c->counter = stack_new(c, m->t_i32, 1);
            stack_put(c, m->t_i32, 1, c->vertex, CI(0), CI(0));
            stack_put(c, m->t_i32, 1, c->counter, CI(0), CI(0));
            loop = bb_new(m);
            c->after = bb_new(m);
            e_br(m, loop);
            start_block(c, loop);
            k = stack_get(c, m->t_i32, 1, c->vertex, CI(0));
            /* every other triangle of a strip has its last two the other
             * way round, as Vulkan gives them */
            other = e_select(m, m->t_i32, e_cmp(m, IC_EQ, k, CI(0)), k,
                             IBIN(B_SUB, CI(3), k));
            other = e_select(m, m->t_i32, e_cmp(m, IC_NE, turned, CI(0)),
                             other, k);
            at = IBIN(B_ADD, at, other);
            loop = c->cur_bb;
        } else {
            /* the corners of the square's two triangles */
            c->corner = e_select(m, m->t_i32,
                                 e_cmp(m, IC_ULT, c->wanted, CI(3)),
                                 c->wanted, IBIN(B_SUB, CI(6), c->wanted));
            k = CI(0);
        }
        at_index = e_load(c, m->t_i32,
                          e_nth(c, c->ptr_i32d, c->indices,
                                e_select(m, m->t_i32, indexed, at, CI(0))));
        at = e_select(m, m->t_i32, indexed, at_index, at);
        c->at_vertex = IBIN(B_ADD, at, base);
        if (gs) {
            V slot = c->vertex;

            c->vertex = k;
            if (module_open(c, vs, num_vs) && module_emit(c)) {
                uint32_t rest = bb_new(m);

                if (c->stage != 1) {
                    fail(c, "not a vertex shader");
                    return finish(c);
                }
                start_block(c, c->after);
                k = IBIN(B_ADD, k, CI(1));
                stack_put(c, m->t_i32, 1, slot, CI(0), k);
                e_cbr(m, e_cmp(m, IC_ULT, k, CI(verts)), loop, rest);
                start_block(c, rest);
                /* a vertex that is never emitted is nowhere, with all of
                 * its primitive's */
                {
                    AirSlot *s = slot_of(c, c->fin, LOC_POSITION, 1, 4);
                    unsigned i;

                    for (i = 0; i < 4; i++) {
                        stack_put(c, m->t_float, s->len, s->arr, CI(i),
                                  CF(i < 2 ? -2.0f : i == 2 ? 0.0f : 1.0f));
                    }
                }
                if (module_open(c, gs, num_gs)) {
                    module_emit(c);
                }
            }
            return finish(c);
        }
    }
    if (module_open(c, vs, num_vs) && module_emit(c)) {
        if (c->stage != 1) {
            fail(c, "not a vertex shader");
        } else if (out->input_mask && c->draw == V_NONE) {
            fail(c, "attributes without a geometry shader or points");
        }
    }
    return finish(c);
}
