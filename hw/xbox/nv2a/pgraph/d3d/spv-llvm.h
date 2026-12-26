/*
 * SPIR-V to an LLVM module, for the back ends that hand one to a driver:
 * DXIL (spv-dxil.c, Direct3D 12) and AIR (spv-air.c, Metal). Not a header
 * of declarations: each of the two includes it once and gets its own copy,
 * with what differs between them left to functions it defines ("What the
 * back end does", below).
 *
 * Two halves. The upper one builds an LLVM module in memory (types,
 * constants, the declarations of the driver's functions, one function,
 * metadata) and writes its records as bitcode. The lower one walks the
 * SPIR-V module and emits into it. Every SPIR-V value is its scalars and
 * every call is inlined where it stands; the control flow graph is taken
 * over block for block. Variables are arrays of scalars on the stack.
 *
 * Before including it, a back end defines SPV_LLVM_RESULT, its result's
 * type (with an error[160]), SPV_LLVM_FIELDS, its own members of the
 * context, and TY_MAX_EL, the most members or parameters a type has.
 *
 * C89, no dependency but the C library and the SPIR-V header.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D_SPV_LLVM_H
#define PGRAPH_D3D_SPV_LLVM_H

#include "spv-printf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <spirv/unified1/spirv.h>

/* --- The LLVM module -------------------------------------------------------- */

enum {
    T_VOID, T_FLOAT, T_INT, T_PTR, T_ARRAY, T_STRUCT, T_FUNC, T_META, T_VEC,
    T_OPAQUE
};

typedef struct Ty {
    uint8_t kind;
    uint8_t n;          /* struct members, function parameters */
    uint32_t a;         /* int: bits; ptr, array, vector: element; func: result */
    uint32_t b;         /* array, vector: count; ptr: address space */
    const char *name;   /* struct; NULL: one without a name, packed */
    uint32_t el[TY_MAX_EL];
} Ty;

enum { C_INT, C_FLOAT, C_UNDEF, C_NULL, C_PAIR /* two integers of 16 bits */ };

typedef struct Const {
    uint32_t type;
    uint32_t kind;
    uint32_t bits;
} Const;

typedef struct Fn {
    char name[40];
    uint32_t type;
    int body;
    uint32_t attrs, call_attrs; /* attribute lists: the function's, a call's */
} Fn;

/* An operand: a value of the function, of its prefix (the allocas and
 * handles every block may use), a constant, a function or one of the
 * function's own arguments */
typedef uint32_t V;
#define V_PRE   0x40000000u
#define V_CONST 0x80000000u
#define V_FN    0xc0000000u
#define V_TAG   0xc0000000u
#define V_IDX   0x3fffffffu
#define V_NONE  0xffffffffu
#define V_ARG   0xe0000000u /* among the functions' numbers */

enum {
    I_BINOP, I_CAST, I_CMP, I_SELECT, I_CALL, I_EXTRACT, I_ALLOCA, I_GEP,
    I_LOAD, I_STORE, I_BR, I_CBR, I_RET, I_SWITCH, I_PHI,
    I_ELEMENT,  /* the address of a pointer's nth */
    I_EXTELT, I_INSELT, I_INSVAL
};

typedef struct Ins {
    uint8_t code;
    uint8_t has_val;
    uint8_t exact;  /* computed as written: see mark_exact */
    uint16_t nops;
    uint32_t type;
    uint32_t ops;   /* into the operand pool */
} Ins;

typedef struct InsList {
    Ins *p;
    size_t n, cap;
    uint32_t nvals;
} InsList;

enum { MD_STR, MD_VAL, MD_NODE, MD_NAMED };

typedef struct Md {
    uint8_t kind;
    uint16_t n;
    uint32_t a, b;      /* value: type, operand; node: into md_ops */
    const char *str;
} Md;

typedef struct Bits {
    uint8_t *p;
    size_t n, cap;
    unsigned acc, nb;
    unsigned width;
    unsigned wstack[4];
    size_t pstack[4];
    unsigned depth;
    int oom;
} Bits;

typedef struct Mod {
    Ty *ty; size_t nty, capty;
    Const *con; size_t ncon, capcon;
    Fn *fn; size_t nfn, capfn;
    InsList pre, body;
    int to_pre;
    int fast;       /* arithmetic that is not exact may be rearranged */
    uint32_t *ops; size_t nops, capops;
    uint32_t *bb; size_t nbb, capbb;   /* handle -> order, or V_NONE */
    uint32_t nblocks;
    Md *md; size_t nmd, capmd;
    uint32_t *mdo; size_t nmdo, capmdo;
    uint64_t *rec; size_t nrec, caprec;
    Bits bits;
    int oom;
    int v35;        /* the records of LLVM 3.5, not 3.7's */
    uint32_t nargs; /* the function's arguments */
    /* the types and functions the emitter asks for by name */
    uint32_t t_void, t_float, t_i32, t_i1, t_i8, t_i64, t_meta;
    uint32_t t_handle, t_cbret_f, t_cbret_i, t_resret_f, t_resret_i, t_dims;
    uint32_t t_f4, t_i4;
    uint32_t main_fn;
} Mod;

static void *grow(Mod *m, void *p, size_t *cap, size_t need, size_t elem)
{
    if (need > *cap) {
        size_t ncap = need * 2 + 64;
        void *q = realloc(p, ncap * elem);

        if (!q) {
            m->oom = 1;
            return p;
        }
        memset((char *)q + *cap * elem, 0, (ncap - *cap) * elem);
        *cap = ncap;
        return q;
    }
    return p;
}

static uint32_t ty_add(Mod *m, const Ty *t)
{
    size_t i;

    for (i = 0; i < m->nty; i++) {
        const Ty *o = &m->ty[i];

        if (o->kind == t->kind && o->n == t->n && o->a == t->a &&
            o->b == t->b && o->name == t->name &&
            !memcmp(o->el, t->el, sizeof(uint32_t) * t->n)) {
            return (uint32_t)i;
        }
    }
    m->ty = (Ty *)grow(m, m->ty, &m->capty, m->nty + 1, sizeof(Ty));
    if (m->oom) {
        return 0;
    }
    m->ty[m->nty] = *t;
    return (uint32_t)m->nty++;
}

static uint32_t ty_simple(Mod *m, unsigned kind, uint32_t a, uint32_t b)
{
    Ty t;

    memset(&t, 0, sizeof(t));
    t.kind = (uint8_t)kind;
    t.a = a;
    t.b = b;
    return ty_add(m, &t);
}

#define ty_ptr(m, e) ty_simple(m, T_PTR, e, 0)
#define ty_array(m, e, n) ty_simple(m, T_ARRAY, e, n)

static uint32_t ty_list(Mod *m, unsigned kind, const char *name, uint32_t ret,
                        unsigned n, const uint32_t *el)
{
    Ty t;

    memset(&t, 0, sizeof(t));
    t.kind = (uint8_t)kind;
    t.name = name;
    t.a = ret;
    t.n = (uint8_t)n;
    if (n) {
        memcpy(t.el, el, sizeof(uint32_t) * n);
    }
    return ty_add(m, &t);
}

static V con_add(Mod *m, uint32_t type, uint32_t kind, uint32_t bits)
{
    size_t i;

    for (i = 0; i < m->ncon; i++) {
        if (m->con[i].type == type && m->con[i].kind == kind &&
            m->con[i].bits == bits) {
            return V_CONST | (uint32_t)i;
        }
    }
    m->con = (Const *)grow(m, m->con, &m->capcon, m->ncon + 1, sizeof(Const));
    if (m->oom) {
        return V_CONST;
    }
    m->con[m->ncon].type = type;
    m->con[m->ncon].kind = kind;
    m->con[m->ncon].bits = bits;
    return V_CONST | (uint32_t)m->ncon++;
}

#define c_i32(m, v) con_add(m, (m)->t_i32, C_INT, (uint32_t)(v))
#define c_i8(m, v) con_add(m, (m)->t_i8, C_INT, (uint32_t)(v))
#define c_i1(m, v) con_add(m, (m)->t_i1, C_INT, (v) ? 1u : 0u)
#define c_fbits(m, v) con_add(m, (m)->t_float, C_FLOAT, (uint32_t)(v))
#define c_undef(m, t) con_add(m, t, C_UNDEF, 0)

static V c_f(Mod *m, float f)
{
    uint32_t u;

    memcpy(&u, &f, 4);
    return c_fbits(m, u);
}

static uint32_t fn_add(Mod *m, const char *name, uint32_t type, int body)
{
    size_t i;

    for (i = 0; i < m->nfn; i++) {
        if (!strcmp(m->fn[i].name, name)) {
            return (uint32_t)i;
        }
    }
    m->fn = (Fn *)grow(m, m->fn, &m->capfn, m->nfn + 1, sizeof(Fn));
    if (m->oom) {
        return 0;
    }
    /* a function is used through a pointer to its type */
    ty_ptr(m, type);
    strncpy(m->fn[m->nfn].name, name, sizeof(m->fn[0].name) - 1);
    m->fn[m->nfn].type = type;
    m->fn[m->nfn].body = body;
    return (uint32_t)m->nfn++;
}

static uint32_t bb_new(Mod *m)
{
    m->bb = (uint32_t *)grow(m, m->bb, &m->capbb, m->nbb + 1,
                             sizeof(uint32_t));
    if (m->oom) {
        return 0;
    }
    m->bb[m->nbb] = V_NONE;
    return (uint32_t)m->nbb++;
}

/* The block the instructions after this belong to. The one before must
 * have ended in a terminator: blocks are told apart by those alone. */
static void bb_start(Mod *m, uint32_t h)
{
    if (h < m->nbb) {
        m->bb[h] = m->nblocks++;
    }
}

static V emit(Mod *m, unsigned code, uint32_t type, int has_val,
              unsigned nops, const uint32_t *ops)
{
    InsList *l = m->to_pre ? &m->pre : &m->body;
    Ins *i;

    l->p = (Ins *)grow(m, l->p, &l->cap, l->n + 1, sizeof(Ins));
    m->ops = (uint32_t *)grow(m, m->ops, &m->capops, m->nops + nops + 1,
                              sizeof(uint32_t));
    if (m->oom) {
        return V_NONE;
    }
    i = &l->p[l->n++];
    i->code = (uint8_t)code;
    i->has_val = (uint8_t)has_val;
    i->exact = 0;
    i->nops = (uint16_t)nops;
    i->type = type;
    i->ops = (uint32_t)m->nops;
    if (nops) {
        memcpy(m->ops + m->nops, ops, sizeof(uint32_t) * nops);
    }
    m->nops += nops;
    if (!has_val) {
        return V_NONE;
    }
    return (m->to_pre ? V_PRE : 0) | l->nvals++;
}

static V e_bin(Mod *m, unsigned op, uint32_t type, V a, V b)
{
    uint32_t o[3];

    o[0] = a; o[1] = b; o[2] = op;
    return emit(m, I_BINOP, type, 1, 3, o);
}

static V e_cast(Mod *m, unsigned op, uint32_t to, V v)
{
    uint32_t o[2];

    o[0] = v; o[1] = op;
    return emit(m, I_CAST, to, 1, 2, o);
}

static V e_cmp(Mod *m, unsigned pred, V a, V b)
{
    uint32_t o[3];

    o[0] = a; o[1] = b; o[2] = pred;
    return emit(m, I_CMP, m->t_i1, 1, 3, o);
}

static V e_select(Mod *m, uint32_t type, V c, V t, V f)
{
    uint32_t o[3];

    o[0] = t; o[1] = f; o[2] = c;
    return emit(m, I_SELECT, type, 1, 3, o);
}

static V e_call(Mod *m, uint32_t fn, unsigned n, const V *args)
{
    uint32_t o[1 + TY_MAX_EL];
    uint32_t ret = m->ty[m->fn[fn].type].a;

    o[0] = fn;
    if (n) {
        memcpy(o + 1, args, sizeof(V) * n);
    }
    return emit(m, I_CALL, ret, ret != m->t_void, n + 1, o);
}

static void e_br(Mod *m, uint32_t bb)
{
    emit(m, I_BR, 0, 0, 1, &bb);
}

static void e_cbr(Mod *m, V cond, uint32_t t, uint32_t f)
{
    uint32_t o[3];

    o[0] = t; o[1] = f; o[2] = cond;
    emit(m, I_CBR, 0, 0, 3, o);
}

/* --- Metadata --------------------------------------------------------------- */

/* Ids here are index + 1, 0 a null operand */
static uint32_t md_add(Mod *m, unsigned kind, const char *str, uint32_t a,
                       uint32_t b, unsigned n, const uint32_t *ops)
{
    Md *d;

    m->md = (Md *)grow(m, m->md, &m->capmd, m->nmd + 1, sizeof(Md));
    m->mdo = (uint32_t *)grow(m, m->mdo, &m->capmdo, m->nmdo + n + 1,
                              sizeof(uint32_t));
    if (m->oom) {
        return 0;
    }
    d = &m->md[m->nmd];
    d->kind = (uint8_t)kind;
    d->str = str;
    d->a = a;
    d->b = b;
    d->n = (uint16_t)n;
    if (kind == MD_NODE || kind == MD_NAMED) {
        d->a = (uint32_t)m->nmdo;
        memcpy(m->mdo + m->nmdo, ops, sizeof(uint32_t) * n);
        m->nmdo += n;
    }
    return (uint32_t)++m->nmd;
}

#define md_str(m, s) md_add(m, MD_STR, s, 0, 0, 0, NULL)
#define md_val(m, t, v) md_add(m, MD_VAL, NULL, t, v, 0, NULL)
#define md_node(m, n, ops) md_add(m, MD_NODE, NULL, 0, 0, n, ops)
#define md_named(m, s, n, ops) md_add(m, MD_NAMED, s, 0, 0, n, ops)
#define md_i32(m, v) md_val(m, (m)->t_i32, c_i32(m, v))
#define md_i8(m, v) md_val(m, (m)->t_i8, c_i8(m, v))

/* --- The bitstream ---------------------------------------------------------- */

static void bits_byte(Bits *b, unsigned v)
{
    if (b->n == b->cap) {
        size_t cap = b->cap * 2 + 4096;
        uint8_t *p = (uint8_t *)realloc(b->p, cap);

        if (!p) {
            b->oom = 1;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    b->p[b->n++] = (uint8_t)v;
}

static void bits_put(Bits *b, uint32_t v, unsigned w)
{
    while (w) {
        unsigned room = 8 - b->nb, take = w < room ? w : room;

        b->acc |= (v & ((1u << take) - 1)) << b->nb;
        b->nb += take;
        v >>= take;
        w -= take;
        if (b->nb == 8) {
            bits_byte(b, b->acc);
            b->acc = 0;
            b->nb = 0;
        }
    }
}

static void bits_vbr(Bits *b, uint64_t v, unsigned w)
{
    uint32_t hi = 1u << (w - 1);

    while (v >= hi) {
        bits_put(b, ((uint32_t)v & (hi - 1)) | hi, w);
        v >>= w - 1;
    }
    bits_put(b, (uint32_t)v, w);
}

static void bits_align(Bits *b)
{
    if (b->nb) {
        bits_put(b, 0, 8 - b->nb);
    }
    while (b->n & 3) {
        bits_byte(b, 0);
    }
}

static void block_enter(Bits *b, unsigned id, unsigned width)
{
    bits_put(b, 1, b->width);
    bits_vbr(b, id, 8);
    bits_vbr(b, width, 4);
    bits_align(b);
    if (b->depth < 4) {
        b->wstack[b->depth] = b->width;
        b->pstack[b->depth] = b->n;
        b->depth++;
    }
    bits_put(b, 0, 32);
    b->width = width;
}

static void block_end(Bits *b)
{
    size_t pos;
    uint32_t words;

    bits_put(b, 0, b->width);
    bits_align(b);
    if (!b->depth || b->oom) {
        return;
    }
    b->depth--;
    pos = b->pstack[b->depth];
    words = (uint32_t)((b->n - pos - 4) / 4);
    b->p[pos] = (uint8_t)words;
    b->p[pos + 1] = (uint8_t)(words >> 8);
    b->p[pos + 2] = (uint8_t)(words >> 16);
    b->p[pos + 3] = (uint8_t)(words >> 24);
    b->width = b->wstack[b->depth];
}

static void rec_push(Mod *m, uint64_t v)
{
    m->rec = (uint64_t *)grow(m, m->rec, &m->caprec, m->nrec + 1,
                              sizeof(uint64_t));
    if (!m->oom) {
        m->rec[m->nrec++] = v;
    }
}

static void rec_str(Mod *m, const char *s)
{
    for (; *s; s++) {
        rec_push(m, (uint8_t)*s);
    }
}

static void rec_emit(Mod *m, unsigned code)
{
    Bits *b = &m->bits;
    size_t i;

    bits_put(b, 3, b->width);
    bits_vbr(b, code, 6);
    bits_vbr(b, m->nrec, 6);
    for (i = 0; i < m->nrec; i++) {
        bits_vbr(b, m->rec[i], 6);
    }
    m->nrec = 0;
}

static void rec1(Mod *m, unsigned code, uint64_t v)
{
    rec_push(m, v);
    rec_emit(m, code);
}

static uint32_t value_number(const Mod *m, V v)
{
    uint32_t i = v & V_IDX;

    switch (v & V_TAG) {
    case V_FN:
        if ((v & V_ARG) == V_ARG) {
            return (uint32_t)(m->nfn + m->ncon) + (v & ~V_ARG);
        }
        return i;
    case V_CONST: return (uint32_t)m->nfn + i;
    case V_PRE: return (uint32_t)(m->nfn + m->ncon) + m->nargs + i;
    default:
        return (uint32_t)(m->nfn + m->ncon) + m->nargs + m->pre.nvals + i;
    }
}

static void write_types(Mod *m)
{
    size_t i;
    unsigned k;

    block_enter(&m->bits, 17, 4);
    rec1(m, 1, m->nty); /* NUMENTRY */
    for (i = 0; i < m->nty; i++) {
        const Ty *t = &m->ty[i];

        switch (t->kind) {
        case T_VOID: rec_emit(m, 2); break;
        case T_FLOAT: rec_emit(m, 3); break;
        case T_META: rec_emit(m, 16); break;
        case T_INT: rec1(m, 7, t->a); break;
        case T_PTR:
            rec_push(m, t->a);
            rec_push(m, t->b);
            rec_emit(m, 8);
            break;
        case T_ARRAY:
            rec_push(m, t->b);
            rec_push(m, t->a);
            rec_emit(m, 11);
            break;
        case T_VEC:
            rec_push(m, t->b);
            rec_push(m, t->a);
            rec_emit(m, 12);
            break;
        case T_OPAQUE:
            rec_str(m, t->name);
            rec_emit(m, 19); /* STRUCT_NAME */
            rec1(m, 6, 0);
            break;
        case T_STRUCT:
            if (t->name) {
                rec_str(m, t->name);
                rec_emit(m, 19); /* STRUCT_NAME */
            }
            rec_push(m, t->name ? 0 : 1);
            for (k = 0; k < t->n; k++) {
                rec_push(m, t->el[k]);
            }
            /* STRUCT_NAMED, STRUCT_ANON */
            rec_emit(m, t->name ? 20 : 18);
            break;
        default: /* T_FUNC */
            rec_push(m, 0);
            rec_push(m, t->a);
            for (k = 0; k < t->n; k++) {
                rec_push(m, t->el[k]);
            }
            rec_emit(m, 21);
            break;
        }
    }
    block_end(&m->bits);
}

static void write_constants(Mod *m)
{
    size_t i;
    uint32_t type = V_NONE;

    block_enter(&m->bits, 11, 4);
    for (i = 0; i < m->ncon; i++) {
        const Const *c = &m->con[i];

        if (c->type != type) {
            type = c->type;
            rec1(m, 1, type); /* SETTYPE */
        }
        if (c->kind == C_UNDEF) {
            rec_emit(m, 3);
        } else if (c->kind == C_NULL) {
            rec_emit(m, 2);
        } else if (c->kind == C_PAIR) {
            rec_push(m, c->bits >> 16);
            rec_push(m, c->bits & 0xffff);
            rec_emit(m, 22);
        } else if (c->kind == C_FLOAT) {
            rec1(m, 6, c->bits);
        } else {
            /* sign in the low bit */
            int32_t s = (int32_t)c->bits;
            uint64_t v = s < 0 ? (((uint64_t)0 - (uint64_t)s) << 1) | 1
                               : (uint64_t)s << 1;

            if (m->ty[c->type].a < 32) {
                v = (uint64_t)c->bits << 1;
            }
            rec1(m, 4, v);
        }
    }
    block_end(&m->bits);
}

/* a load's or a store's alignment as its logarithm, one added */
static unsigned align_of(const Mod *m, uint32_t type)
{
    return m->ty[type].kind == T_VEC ? 5 : 3;
}

static void write_function(Mod *m)
{
    uint32_t cur = (uint32_t)(m->nfn + m->ncon) + m->nargs;
    V one = c_i32(m, 1), zero = c_i32(m, 0);
    int pass;

    (void)one;
    block_enter(&m->bits, 12, 4);
    rec1(m, 1, m->nblocks); /* DECLAREBLOCKS */
    for (pass = 0; pass < 2; pass++) {
        const InsList *l = pass ? &m->body : &m->pre;
        size_t n;

        for (n = 0; n < l->n; n++) {
            const Ins *i = &l->p[n];
            const uint32_t *o = m->ops + i->ops;
            unsigned k;

#define REL(v) ((uint64_t)(uint32_t)(cur - value_number(m, v)))
#define BB(h) ((uint64_t)m->bb[h])
            switch (i->code) {
            case I_BINOP:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, o[2]);
                if (m->fast && !i->exact && i->type == m->t_float) {
                    rec_push(m, 31); /* fast */
                }
                rec_emit(m, 2);
                break;
            case I_CAST:
                rec_push(m, REL(o[0]));
                rec_push(m, i->type);
                rec_push(m, o[1]);
                rec_emit(m, 3);
                break;
            case I_CMP:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, o[2]);
                rec_emit(m, 28);
                break;
            case I_SELECT:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, REL(o[2]));
                rec_emit(m, 29);
                break;
            case I_CALL:
                rec_push(m, m->fn[o[0]].call_attrs);
                if (m->v35) {
                    rec_push(m, 0);
                } else {
                    rec_push(m, 1u << 15); /* the function type is given */
                    rec_push(m, m->fn[o[0]].type);
                }
                rec_push(m, REL(V_FN | o[0]));
                for (k = 1; k < i->nops; k++) {
                    rec_push(m, REL(o[k]));
                }
                rec_emit(m, 34);
                break;
            case I_EXTRACT:
                rec_push(m, REL(o[0]));
                rec_push(m, o[1]);
                rec_emit(m, 26);
                break;
            case I_ALLOCA:
                /* 4 bytes; the type is given, or its pointer's before */
                rec_push(m, m->v35 ? ty_ptr(m, i->type) : i->type);
                rec_push(m, m->t_i32);
                rec_push(m, value_number(m, o[0]));
                rec_push(m, m->v35 ? 3 : 3 | (1u << 6));
                rec_emit(m, 19);
                break;
            case I_GEP:
                if (!m->v35) {
                    rec_push(m, 1);
                    rec_push(m, i->type);
                }
                rec_push(m, REL(o[0]));
                rec_push(m, REL(zero));
                rec_push(m, REL(o[1]));
                rec_emit(m, m->v35 ? 30 : 43);
                break;
            case I_ELEMENT:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_emit(m, 30);
                break;
            case I_EXTELT:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_emit(m, 6);
                break;
            case I_INSELT:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, REL(o[2]));
                rec_emit(m, 7);
                break;
            case I_INSVAL:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, o[2]);
                rec_emit(m, 27);
                break;
            case I_LOAD:
                rec_push(m, REL(o[0]));
                if (!m->v35) {
                    rec_push(m, i->type);
                }
                rec_push(m, align_of(m, i->type));
                rec_push(m, 0);
                rec_emit(m, 20);
                break;
            case I_STORE:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, 3);
                rec_push(m, 0);
                rec_emit(m, m->v35 ? 24 : 44);
                break;
            case I_BR:
                rec1(m, 11, BB(o[0]));
                break;
            case I_CBR:
                rec_push(m, BB(o[0]));
                rec_push(m, BB(o[1]));
                rec_push(m, REL(o[2]));
                rec_emit(m, 11);
                break;
            case I_RET:
                if (i->nops) {
                    rec_push(m, REL(o[0]));
                }
                rec_emit(m, 10);
                break;
            case I_SWITCH:
                rec_push(m, m->t_i32);
                rec_push(m, REL(o[0]));
                rec_push(m, BB(o[1]));
                for (k = 2; k + 1 < i->nops; k += 2) {
                    rec_push(m, value_number(m, o[k]));
                    rec_push(m, BB(o[k + 1]));
                }
                rec_emit(m, 12);
                break;
            default: /* I_PHI */
                rec_push(m, i->type);
                for (k = 0; k + 1 < i->nops; k += 2) {
                    int64_t d = (int64_t)cur -
                                (int64_t)value_number(m, o[k]);

                    rec_push(m, d < 0 ? (((uint64_t)(-d)) << 1) | 1
                                      : (uint64_t)d << 1);
                    rec_push(m, BB(o[k + 1]));
                }
                rec_emit(m, 16);
                break;
            }
#undef REL
#undef BB
            cur += i->has_val;
        }
    }
    block_end(&m->bits);
}

static void mod_free(Mod *m)
{
    free(m->ty);
    free(m->con);
    free(m->fn);
    free(m->pre.p);
    free(m->body.p);
    free(m->ops);
    free(m->bb);
    free(m->md);
    free(m->mdo);
    free(m->rec);
    free(m->bits.p);
}

/* --- The SPIR-V module ------------------------------------------------------ */

enum {
    K_NONE, K_TYPE, K_CONST, K_VAL, K_VAR, K_PTR, K_FUNC, K_LABEL, K_EXT,
    K_TEX
};

enum {
    Y_VOID, Y_BOOL, Y_INT, Y_FLOAT, Y_VEC, Y_MAT, Y_ARRAY, Y_STRUCT, Y_PTR,
    Y_IMAGE, Y_SAMPLED, Y_FUNC
};

/* what a scalar is in the LLVM function */
enum { S_F, S_I, S_B };

enum { R_NONE, R_LOCAL, R_INPUT, R_ONE, R_CB, R_TEX };

#define MAX_SIG        40
#define MAX_FRAMES     16

/* The operations asked of the back end (op_unary and those after it). The
 * numbers are DXIL's own, dx.op's first argument. */
enum {
    OP_FABS = 6, OP_COS = 12, OP_SIN = 13, OP_TAN = 14, OP_ACOS = 15,
    OP_ASIN = 16, OP_ATAN = 17, OP_EXP = 21, OP_FRC = 22, OP_LOG = 23,
    OP_SQRT = 24, OP_RSQRT = 25, OP_ROUND_NE = 26, OP_ROUND_NI = 27,
    OP_ROUND_PI = 28, OP_ROUND_Z = 29, OP_COUNTBITS = 31, OP_FMAX = 35,
    OP_FMIN = 36, OP_IMAX = 37, OP_IMIN = 38, OP_UMAX = 39, OP_UMIN = 40,
    OP_FMAD = 46, OP_DERIV_X = 83, OP_DERIV_Y = 84
};

/* LLVM binary operators, casts and comparison predicates */
enum {
    B_ADD, B_SUB, B_MUL, B_UDIV, B_SDIV, B_UREM, B_SREM, B_SHL, B_LSHR,
    B_ASHR, B_AND, B_OR, B_XOR
};
enum {
    CAST_TRUNC = 0, CAST_ZEXT = 1, CAST_FPTOUI = 3, CAST_FPTOSI = 4,
    CAST_UITOFP = 5, CAST_SITOFP = 6, CAST_BITCAST = 11
};
enum {
    F_OEQ = 1, F_OGT = 2, F_OGE = 3, F_OLT = 4, F_OLE = 5, F_ONE = 6,
    F_UNO = 8, F_UGT = 10, F_UGE = 11, F_ULT = 12, F_ULE = 13, F_UNE = 14,
    IC_EQ = 32, IC_NE = 33, IC_UGT = 34, IC_UGE = 35, IC_ULT = 36,
    IC_ULE = 37, IC_SGT = 38, IC_SGE = 39, IC_SLT = 40, IC_SLE = 41
};

typedef struct Ref {
    uint8_t space;
    uint8_t fragcoord, flip, need_vtx, kind;
    uint32_t type;    /* pointee */
    V arr_f, arr_i;   /* local: the float and the integer array */
    uint32_t n;       /* local: their length */
    uint32_t sig;     /* input: element; cb, texture: binding */
    uint32_t off;     /* scalars (local, input) or bytes (cb) */
    int mstride;      /* cb: the matrix stride of the member reached */
    V dyn;            /* local: scalars to add; cb: rows to add */
    V dcomp;          /* cb: component chosen at run time */
    V vtx;            /* geometry input: the vertex */
} Ref;

typedef struct Id {
    uint8_t kind, tkind, flat, nopersp, dim, sign, exact;
    uint32_t type;
    uint32_t elem, count, slots;
    const uint32_t *def;
    uint32_t v;       /* into vals, or into refs */
    int builtin, location, binding, stride;
    uint32_t bb, bb_end;
} Id;

typedef struct MemberDec {
    uint32_t type, member;
    int offset, builtin, mstride;
} MemberDec;

typedef struct Ret {
    uint32_t bb;
    uint32_t vals;
} Ret;

typedef struct PendingPhi {
    const uint32_t *def;
    uint32_t ops;     /* the first slot's operands in the pool */
} PendingPhi;

typedef struct Frame {
    uint32_t func, cont, ret_type;
    size_t rets, phis;
} Frame;

typedef struct Ctx {
    const uint32_t *w, *end;
    uint32_t bound;
    Id *ids;
    MemberDec *mdecs; size_t n_mdecs, cap_mdecs;
    Ref *refs; size_t n_refs, cap_refs;
    V *vals; size_t n_vals, cap_vals;
    Ret *rets; size_t n_rets, cap_rets;
    PendingPhi *phis; size_t n_phis, cap_phis;
    Frame frames[MAX_FRAMES];
    unsigned n_frames;
    Mod m;
    uint32_t cur_bb, cur_label;
    int terminated;
    unsigned stage;   /* 0 fragment, 1 vertex, 2 geometry */
    uint32_t model, entry;
    unsigned gs_in_prim, gs_in_verts, gs_out_topo, gs_max_verts;
    int depth_ge; /* the depth is never in front of the rasterizer's */
    int pos_in;   /* the position among the inputs (Ref.sig), or -1 */
    int size_in;  /* the point size of a geometry stage's, or -1: one */
    SPV_LLVM_FIELDS
    SPV_LLVM_RESULT *out;
    int failed;
} Ctx;

static void SPV_PRINTF(2, 3) fail(Ctx *c, const char *fmt, ...)
{
    va_list ap;

    if (c->failed) {
        return;
    }
    c->failed = 1;
    va_start(ap, fmt);
    /* every format here is bounded by the buffer */
    vsprintf(c->out->error, fmt, ap);
    va_end(ap);
}

static Id *id(Ctx *c, uint32_t n)
{
    if (n >= c->bound) {
        fail(c, "id %u out of bounds", (unsigned)n);
        return &c->ids[0];
    }
    return &c->ids[n];
}

static void *cgrow(Ctx *c, void *p, size_t *cap, size_t need, size_t elem)
{
    void *q = grow(&c->m, p, cap, need, elem);

    if (c->m.oom) {
        fail(c, "out of memory");
    }
    return q;
}

static MemberDec *mdec(Ctx *c, uint32_t type, uint32_t member, int make)
{
    size_t i;
    MemberDec *d;

    for (i = 0; i < c->n_mdecs; i++) {
        if (c->mdecs[i].type == type && c->mdecs[i].member == member) {
            return &c->mdecs[i];
        }
    }
    if (!make) {
        return NULL;
    }
    c->mdecs = (MemberDec *)cgrow(c, c->mdecs, &c->cap_mdecs, c->n_mdecs + 1,
                                  sizeof(MemberDec));
    if (c->failed) {
        return NULL;
    }
    d = &c->mdecs[c->n_mdecs++];
    d->type = type;
    d->member = member;
    d->offset = 0;
    d->builtin = -1;
    d->mstride = 0;
    return d;
}

static uint32_t new_ref(Ctx *c, const Ref *r)
{
    c->refs = (Ref *)cgrow(c, c->refs, &c->cap_refs, c->n_refs + 1,
                           sizeof(Ref));
    if (c->failed) {
        return 0;
    }
    c->refs[c->n_refs] = *r;
    return (uint32_t)c->n_refs++;
}

static uint32_t new_vals(Ctx *c, uint32_t n)
{
    uint32_t at = (uint32_t)c->n_vals;

    c->vals = (V *)cgrow(c, c->vals, &c->cap_vals, c->n_vals + n + 1,
                         sizeof(V));
    if (c->failed) {
        return 0;
    }
    c->n_vals += n;
    return at;
}

/* The scalar kind of slot of type t */
static unsigned skind(Ctx *c, uint32_t t, uint32_t slot)
{
    Id *ty = id(c, t);
    uint32_t i;

    switch (ty->tkind) {
    case Y_BOOL: return S_B;
    case Y_INT: return S_I;
    case Y_FLOAT: return S_F;
    case Y_VEC:
    case Y_MAT:
    case Y_ARRAY: {
        uint32_t es = id(c, ty->elem)->slots;

        return es ? skind(c, ty->elem, slot % es) : S_F;
    }
    case Y_STRUCT:
        for (i = 0; i < ty->count; i++) {
            uint32_t ms = id(c, ty->def[2 + i])->slots;

            if (slot < ms) {
                return skind(c, ty->def[2 + i], slot);
            }
            slot -= ms;
        }
        break;
    default:
        break;
    }
    return S_F;
}

static uint32_t ltype(Ctx *c, unsigned kind)
{
    return kind == S_F ? c->m.t_float : kind == S_I ? c->m.t_i32
                                                    : c->m.t_i1;
}

/* Where in a uniform block slot of type t is, in bytes from t's start */
static uint32_t cb_off(Ctx *c, uint32_t t, uint32_t slot, int mstride)
{
    Id *ty = id(c, t);
    uint32_t i;

    switch (ty->tkind) {
    case Y_VEC:
        return slot * 4;
    case Y_MAT: {
        uint32_t rows = id(c, ty->elem)->slots;

        return rows ? (uint32_t)(mstride ? mstride : 16) * (slot / rows) +
                      (slot % rows) * 4
                    : 0;
    }
    case Y_ARRAY: {
        uint32_t es = id(c, ty->elem)->slots;

        return es ? (uint32_t)ty->stride * (slot / es) +
                    cb_off(c, ty->elem, slot % es, mstride)
                  : 0;
    }
    case Y_STRUCT:
        for (i = 0; i < ty->count; i++) {
            uint32_t ms = id(c, ty->def[2 + i])->slots;

            if (slot < ms) {
                MemberDec *d = mdec(c, t, i, 0);

                return (uint32_t)(d ? d->offset : 0) +
                       cb_off(c, ty->def[2 + i], slot, d ? d->mstride : 0);
            }
            slot -= ms;
        }
        break;
    default:
        break;
    }
    return 0;
}

static uint32_t ty_bytes(Ctx *c, uint32_t t)
{
    Id *ty = id(c, t);

    if (!ty->slots) {
        return 0;
    }
    return cb_off(c, t, ty->slots - 1, 0) + 4;
}

/* --- What the back end does ------------------------------------------------- */

static V op_unary(Ctx *c, unsigned op, V a);
static V op_binary(Ctx *c, unsigned op, int is_float, V a, V b);
static V op_mad(Ctx *c, V a, V b, V d); /* a * b + d, rounded as it likes */
static V op_fma(Ctx *c, V a, V b, V d); /* ...rounded once, where it can */
static V op_count_bits(Ctx *c, V a);
/* A number of the other kind: CAST_FPTOUI, _FPTOSI, _UITOFP or _SITOFP */
static V op_convert(Ctx *c, unsigned op, V a);
/* The entry point's variables: where they are, into the reference */
static void declare_input(Ctx *c, uint32_t var, Ref *r);
static void declare_output(Ctx *c, uint32_t var, Ref *r);
static void declare_uniform(Ctx *c, uint32_t var, Ref *r, int push);
static V load_input(Ctx *c, const Ref *r, uint32_t k);
/* 16 bytes of a uniform block, and one of the four values in them */
static V load_cb_row(Ctx *c, const Ref *r, uint32_t row, int is_f);
static V row_value(Ctx *c, uint32_t type, V row, unsigned k);
static void image_op(Ctx *c, const uint32_t *w, unsigned opc);
static void emit_discard(Ctx *c);
/* The entry point is through; outputs: with what its variables hold */
static void emit_end(Ctx *c, int outputs);
static void emit_vertex(Ctx *c);
static void end_primitive(Ctx *c);
/* The execution modes are known, the stage's own state is made */
static void setup_stage(Ctx *c);
/* Whether an instruction's value has to be as written (mark_exact) */
static int exact_root(Ctx *c, const Ins *i);

/* --- Emission helpers ------------------------------------------------------- */

#define FADD(a, b) e_bin(&c->m, B_ADD, c->m.t_float, a, b)
#define FSUB(a, b) e_bin(&c->m, B_SUB, c->m.t_float, a, b)
#define FMUL(a, b) e_bin(&c->m, B_MUL, c->m.t_float, a, b)
#define FDIV(a, b) e_bin(&c->m, B_SDIV, c->m.t_float, a, b)
#define FNEG(a) FSUB(c_fbits(&c->m, 0x80000000u), a)
#define IBIN(op, a, b) e_bin(&c->m, op, c->m.t_i32, a, b)
#define CI(v) c_i32(&c->m, v)
#define CF(v) c_f(&c->m, v)

static int is_const(V v)
{
    return (v & V_TAG) == V_CONST;
}

static V shift_amount(Ctx *c, V v)
{
    /* Direct3D takes the low five bits; LLVM leaves more undefined */
    return is_const(v) ? v : IBIN(B_AND, v, CI(31));
}

static V to_bool(Ctx *c, V v)
{
    return e_cmp(&c->m, IC_NE, v, CI(0));
}

static V from_bool(Ctx *c, V v)
{
    return e_cast(&c->m, CAST_ZEXT, c->m.t_i32, v);
}

static V zero_of(Ctx *c, unsigned kind)
{
    return kind == S_F ? CF(0.0f) : kind == S_I ? CI(0) : c_i1(&c->m, 0);
}

/* The values of an id; a scalar stands for each component of a vector */
static V val(Ctx *c, uint32_t n, uint32_t k)
{
    Id *i = id(c, n);

    if (i->kind != K_VAL && i->kind != K_CONST) {
        fail(c, "id %u is not a value", (unsigned)n);
        return CI(0);
    }
    if (k >= i->slots) {
        if (i->slots != 1) {
            fail(c, "id %u has no component %u", (unsigned)n, (unsigned)k);
            return CI(0);
        }
        k = 0;
    }
    return c->vals[i->v + k];
}

static uint32_t def(Ctx *c, uint32_t type, uint32_t result)
{
    Id *i = id(c, result);

    i->kind = K_VAL;
    i->type = type;
    i->slots = id(c, type)->slots;
    i->v = new_vals(c, i->slots);
    return i->v;
}

static uint32_t nslots(Ctx *c, uint32_t n)
{
    return id(c, n)->slots;
}

static void start_block(Ctx *c, uint32_t h)
{
    bb_start(&c->m, h);
    c->cur_bb = h;
    c->terminated = 0;
}

/* --- Variables -------------------------------------------------------------- */

static void make_local(Ctx *c, Ref *r)
{
    uint32_t n = id(c, r->type)->slots, k;
    int has_f = 0, has_i = 0;
    V one = CI(1);
    int was = c->m.to_pre;

    for (k = 0; k < n; k++) {
        if (skind(c, r->type, k) == S_F) {
            has_f = 1;
        } else {
            has_i = 1;
        }
    }
    r->space = R_LOCAL;
    r->n = n ? n : 1;
    r->arr_f = r->arr_i = V_NONE;
    c->m.to_pre = 1;
    if (has_f || !has_i) {
        r->arr_f = emit(&c->m, I_ALLOCA,
                        ty_array(&c->m, c->m.t_float, r->n), 1, 1, &one);
        ty_ptr(&c->m, ty_array(&c->m, c->m.t_float, r->n));
        ty_ptr(&c->m, c->m.t_float);
    }
    if (has_i) {
        r->arr_i = emit(&c->m, I_ALLOCA, ty_array(&c->m, c->m.t_i32, r->n),
                        1, 1, &one);
        ty_ptr(&c->m, ty_array(&c->m, c->m.t_i32, r->n));
        ty_ptr(&c->m, c->m.t_i32);
    }
    c->m.to_pre = was;
}

static V local_ptr(Ctx *c, const Ref *r, uint32_t k, unsigned kind)
{
    uint32_t o[2];
    int is_f = kind == S_F;

    o[0] = is_f ? r->arr_f : r->arr_i;
    o[1] = r->dyn == V_NONE ? CI(r->off + k)
                            : IBIN(B_ADD, r->dyn, CI(r->off + k));
    if (o[0] == V_NONE) {
        fail(c, "variable has no storage of that kind");
        return CI(0);
    }
    return emit(&c->m, I_GEP,
                ty_array(&c->m, is_f ? c->m.t_float : c->m.t_i32, r->n), 1, 2,
                o);
}

static void store_ref(Ctx *c, const Ref *r, uint32_t value);

static void declare_var(Ctx *c, const uint32_t *w)
{
    Id *v = id(c, w[2]);
    Ref r;

    memset(&r, 0, sizeof(r));
    r.dyn = r.dcomp = r.vtx = V_NONE;
    r.arr_f = r.arr_i = V_NONE;
    r.type = id(c, w[1])->elem;
    v->kind = K_VAR;
    v->type = w[1];
    v->def = w;
    switch (w[3]) {
    case SpvStorageClassInput:
        declare_input(c, w[2], &r);
        break;
    case SpvStorageClassOutput:
        declare_output(c, w[2], &r);
        break;
    case SpvStorageClassUniform:
    case SpvStorageClassUniformConstant:
        declare_uniform(c, w[2], &r, 0);
        break;
    case SpvStorageClassPushConstant:
        declare_uniform(c, w[2], &r, 1);
        break;
    case SpvStorageClassPrivate:
    case SpvStorageClassFunction:
        make_local(c, &r);
        break;
    default:
        fail(c, "storage class %u", (unsigned)w[3]);
        return;
    }
    v->v = new_ref(c, &r);
}

/* --- Loads and stores ------------------------------------------------------- */

static void load_ref(Ctx *c, const Ref *r, uint32_t at)
{
    uint32_t n = id(c, r->type)->slots, k;
    V row_v = V_NONE;
    uint32_t row_at = 0xffffffffu;
    int row_f = 0;

    for (k = 0; k < n && !c->failed; k++) {
        unsigned kind = skind(c, r->type, k);
        V x;

        switch (r->space) {
        case R_LOCAL: {
            uint32_t o[1];

            o[0] = local_ptr(c, r, k, kind);
            x = emit(&c->m, I_LOAD, kind == S_F ? c->m.t_float : c->m.t_i32,
                     1, 1, o);
            if (kind == S_B) {
                x = to_bool(c, x);
            }
            break;
        }
        case R_INPUT:
            if (r->sig == 0xffffu || r->need_vtx) {
                fail(c, "load of a whole input block");
                return;
            }
            x = load_input(c, r, k);
            break;
        case R_ONE:
            x = CF(1.0f);
            break;
        case R_CB: {
            uint32_t byte = r->off + cb_off(c, r->type, k, r->mstride);
            int is_f = kind == S_F;
            uint32_t lt = is_f ? c->m.t_float : c->m.t_i32;

            if (row_at != byte / 16 || row_f != is_f) {
                row_at = byte / 16;
                row_f = is_f;
                row_v = load_cb_row(c, r, row_at, is_f);
            }
            if (r->dcomp != V_NONE) {
                unsigned j;

                x = row_value(c, lt, row_v, 3);
                for (j = 3; j-- > 0;) {
                    x = e_select(&c->m, lt,
                                 e_cmp(&c->m, IC_EQ, r->dcomp, CI(j)),
                                 row_value(c, lt, row_v, j), x);
                }
            } else {
                x = row_value(c, lt, row_v, (byte % 16) / 4);
            }
            if (kind == S_B) {
                x = to_bool(c, x);
            }
            break;
        }
        default:
            fail(c, "load through an unsupported pointer");
            return;
        }
        c->vals[at + k] = x;
    }
}

static void store_slots(Ctx *c, const Ref *r, const V *vals)
{
    uint32_t n = id(c, r->type)->slots, k;

    if (r->space != R_LOCAL) {
        fail(c, "store to something that is not a variable");
        return;
    }
    for (k = 0; k < n && !c->failed; k++) {
        unsigned kind = skind(c, r->type, k);
        uint32_t o[2];

        o[1] = kind == S_B ? from_bool(c, vals[k]) : vals[k];
        o[0] = local_ptr(c, r, k, kind);
        emit(&c->m, I_STORE, 0, 0, 2, o);
    }
}

static void store_ref(Ctx *c, const Ref *r, uint32_t value)
{
    Id *v = id(c, value);

    if ((v->kind != K_VAL && v->kind != K_CONST) ||
        v->slots != id(c, r->type)->slots) {
        fail(c, "store of a mismatched value");
        return;
    }
    store_slots(c, r, c->vals + v->v);
}

static Ref *ptr_ref(Ctx *c, uint32_t n)
{
    Id *p = id(c, n);

    if ((p->kind != K_VAR && p->kind != K_PTR) || p->v >= c->n_refs) {
        fail(c, "id %u is not a pointer", (unsigned)n);
        return &c->refs[0];
    }
    return &c->refs[p->v];
}

static int const_u32(Ctx *c, uint32_t n, uint32_t *out)
{
    Id *i = id(c, n);

    if (i->kind == K_CONST && i->slots == 1 && is_const(c->vals[i->v]) &&
        c->m.con[c->vals[i->v] & V_IDX].kind == C_INT) {
        *out = c->m.con[c->vals[i->v] & V_IDX].bits;
        return 1;
    }
    return 0;
}

static void access_chain(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16, i;
    Ref r = *ptr_ref(c, w[3]);
    uint32_t t = r.type;
    Id *res = id(c, w[2]);

    for (i = 4; i < wc && !c->failed; i++) {
        Id *ty = id(c, t);
        uint32_t ci = 0;
        int k = const_u32(c, w[i], &ci);
        V iv = val(c, w[i], 0);

        if (r.space == R_INPUT && r.need_vtx) {
            r.vtx = iv;
            r.need_vtx = 0;
            t = ty->elem;
            continue;
        }
        if (ty->tkind == Y_STRUCT) {
            MemberDec *d;
            uint32_t j;

            if (!k || ci >= ty->count) {
                fail(c, "structure member index");
                return;
            }
            d = mdec(c, t, ci, 0);
            if (r.space == R_INPUT) {
                if (d && d->builtin == SpvBuiltInPosition) {
                    r.sig = (uint32_t)c->pos_in;
                    r.off = 0;
                    r.kind = S_F;
                    r.flip = c->stage == 2;
                } else if (d && d->builtin == SpvBuiltInPointSize) {
                    if (c->size_in < 0) {
                        r.space = R_ONE;
                    } else {
                        r.sig = (uint32_t)c->size_in;
                        r.kind = S_F;
                    }
                } else {
                    fail(c, "unsupported input block member %u",
                         (unsigned)ci);
                    return;
                }
            } else if (r.space == R_CB) {
                r.off += (uint32_t)(d ? d->offset : 0);
                r.mstride = d ? d->mstride : 0;
            } else {
                for (j = 0; j < ci; j++) {
                    r.off += id(c, ty->def[2 + j])->slots;
                }
            }
            t = ty->def[2 + ci];
            continue;
        }
        if (ty->tkind != Y_ARRAY && ty->tkind != Y_MAT &&
            ty->tkind != Y_VEC) {
            fail(c, "index into a scalar");
            return;
        }
        if (r.space == R_CB) {
            uint32_t step = ty->tkind == Y_ARRAY ? (uint32_t)ty->stride
                          : ty->tkind == Y_MAT
                                ? (uint32_t)(r.mstride ? r.mstride : 16)
                                : 4;

            if (k) {
                r.off += ci * step;
            } else if (ty->tkind == Y_VEC) {
                if (r.off % 16) {
                    fail(c, "run-time component of an unaligned vector");
                    return;
                }
                r.dcomp = iv;
            } else if (step % 16) {
                fail(c, "run-time index with stride %u", (unsigned)step);
                return;
            } else {
                V rows = step == 16 ? iv : IBIN(B_MUL, iv, CI(step / 16));

                r.dyn = r.dyn == V_NONE ? rows : IBIN(B_ADD, r.dyn, rows);
            }
        } else {
            uint32_t step = id(c, ty->elem)->slots;

            if (k) {
                r.off += ci * step;
            } else if (r.space != R_LOCAL) {
                fail(c, "run-time index into an input");
                return;
            } else {
                V s = step == 1 ? iv : IBIN(B_MUL, iv, CI(step));

                r.dyn = r.dyn == V_NONE ? s : IBIN(B_ADD, r.dyn, s);
            }
        }
        t = ty->elem;
    }
    r.type = t;
    res->kind = K_PTR;
    res->type = w[1];
    res->v = new_ref(c, &r);
}

/* --- Instructions ----------------------------------------------------------- */

static void bin(Ctx *c, const uint32_t *w, unsigned op)
{
    uint32_t at = def(c, w[1], w[2]), n = nslots(c, w[2]), k;

    for (k = 0; k < n && !c->failed; k++) {
        V a = val(c, w[3], k), b = val(c, w[4], k);

        if (op == B_SHL || op == B_LSHR || op == B_ASHR) {
            b = shift_amount(c, b);
        }
        c->vals[at + k] = e_bin(&c->m, op, ltype(c, skind(c, w[1], k)), a, b);
    }
}

static void cmp(Ctx *c, const uint32_t *w, unsigned pred)
{
    uint32_t at = def(c, w[1], w[2]), n = nslots(c, w[2]), k;

    for (k = 0; k < n && !c->failed; k++) {
        c->vals[at + k] = e_cmp(&c->m, pred, val(c, w[3], k),
                                val(c, w[4], k));
    }
}

static void convert(Ctx *c, const uint32_t *w, unsigned op)
{
    uint32_t at = def(c, w[1], w[2]), n = nslots(c, w[2]), k;

    for (k = 0; k < n && !c->failed; k++) {
        c->vals[at + k] = op_convert(c, op, val(c, w[3], k));
    }
}

/* a . b over n scalars taken at the given strides */
static V dot(Ctx *c, uint32_t a, uint32_t a0, uint32_t astep, uint32_t b,
             uint32_t b0, uint32_t bstep, uint32_t n)
{
    V s = V_NONE;
    uint32_t i;

    for (i = 0; i < n; i++) {
        V p = FMUL(val(c, a, a0 + i * astep), val(c, b, b0 + i * bstep));

        s = s == V_NONE ? p : FADD(s, p);
    }
    return s;
}

static V sign_of(Ctx *c, V x, int is_f)
{
    V pos, neg;

    if (is_f) {
        pos = e_select(&c->m, c->m.t_float,
                       e_cmp(&c->m, F_OLT, CF(0.0f), x), CF(1.0f), CF(0.0f));
        neg = e_select(&c->m, c->m.t_float,
                       e_cmp(&c->m, F_OLT, x, CF(0.0f)), CF(1.0f), CF(0.0f));
        return FSUB(pos, neg);
    }
    pos = from_bool(c, e_cmp(&c->m, IC_SLT, CI(0), x));
    neg = from_bool(c, e_cmp(&c->m, IC_SLT, x, CI(0)));
    return IBIN(B_SUB, pos, neg);
}

enum {
    G_Round = 1, G_RoundEven = 2, G_Trunc = 3, G_FAbs = 4, G_SAbs = 5,
    G_FSign = 6, G_SSign = 7, G_Floor = 8, G_Ceil = 9, G_Fract = 10,
    G_Sin = 13, G_Cos = 14, G_Tan = 15, G_Asin = 16, G_Acos = 17,
    G_Atan = 18, G_Pow = 26, G_Exp = 27, G_Log = 28, G_Exp2 = 29,
    G_Log2 = 30, G_Sqrt = 31, G_InverseSqrt = 32, G_FMin = 37, G_UMin = 38,
    G_SMin = 39, G_FMax = 40, G_UMax = 41, G_SMax = 42, G_FClamp = 43,
    G_UClamp = 44, G_SClamp = 45, G_FMix = 46, G_Step = 48, G_Fma = 50,
    G_PackUnorm4x8 = 55, G_UnpackUnorm4x8 = 64, G_Length = 66,
    G_Distance = 67, G_Cross = 68, G_Normalize = 69, G_Reflect = 71
};

static void ext_inst(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16;
    uint32_t at = def(c, w[1], w[2]), n = nslots(c, w[2]), k;
    uint32_t a = w[5], b = wc > 6 ? w[6] : w[5], e = wc > 7 ? w[7] : w[5];
    uint32_t an = nslots(c, a);
    V t, u;

    switch (w[4]) {
    case G_PackUnorm4x8:
        t = V_NONE;
        for (k = 0; k < 4; k++) {
            u = op_binary(c, OP_FMAX, 1, val(c, a, k), CF(0.0f));
            u = op_binary(c, OP_FMIN, 1, u, CF(1.0f));
            u = op_unary(c, OP_ROUND_NE, FMUL(u, CF(255.0f)));
            u = op_convert(c, CAST_FPTOUI, u);
            if (k) {
                u = IBIN(B_SHL, u, CI(k * 8));
            }
            t = t == V_NONE ? u : IBIN(B_OR, t, u);
        }
        c->vals[at] = t;
        return;
    case G_UnpackUnorm4x8:
        for (k = 0; k < 4; k++) {
            u = val(c, a, 0);
            if (k) {
                u = IBIN(B_LSHR, u, CI(k * 8));
            }
            u = IBIN(B_AND, u, CI(0xff));
            c->vals[at + k] = FMUL(op_convert(c, CAST_UITOFP, u),
                                   CF(1.0f / 255.0f));
        }
        return;
    case G_Length:
        c->vals[at] = op_unary(c, OP_SQRT, dot(c, a, 0, 1, a, 0, 1, an));
        return;
    case G_Distance:
        t = V_NONE;
        for (k = 0; k < an; k++) {
            u = FSUB(val(c, a, k), val(c, b, k));
            u = FMUL(u, u);
            t = t == V_NONE ? u : FADD(t, u);
        }
        c->vals[at] = op_unary(c, OP_SQRT, t);
        return;
    case G_Normalize:
        t = dot(c, a, 0, 1, a, 0, 1, an);
        u = c->m.v35 ? e_cmp(&c->m, F_OEQ, t, CF(0.0f)) : V_NONE;
        t = op_unary(c, OP_RSQRT, t);
        if (u != V_NONE) {
            /* no direction stays none, as on Mesa's Vulkan drivers */
            t = e_select(&c->m, c->m.t_float, u, CF(0.0f), t);
        }
        for (k = 0; k < n; k++) {
            c->vals[at + k] = FMUL(val(c, a, k), t);
        }
        return;
    case G_Cross:
        for (k = 0; k < 3; k++) {
            uint32_t i1 = (k + 1) % 3, i2 = (k + 2) % 3;

            c->vals[at + k] = FSUB(FMUL(val(c, a, i1), val(c, b, i2)),
                                   FMUL(val(c, a, i2), val(c, b, i1)));
        }
        return;
    case G_Reflect:
        /* I - 2 dot(N, I) N */
        t = dot(c, b, 0, 1, a, 0, 1, an);
        t = FADD(t, t);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = FSUB(val(c, a, k), FMUL(t, val(c, b, k)));
        }
        return;
    default:
        break;
    }
    for (k = 0; k < n && !c->failed; k++) {
        V x = val(c, a, k), y = val(c, b, k), z = val(c, e, k), r;

        switch (w[4]) {
        case G_Round:
        case G_RoundEven: r = op_unary(c, OP_ROUND_NE, x); break;
        case G_Trunc: r = op_unary(c, OP_ROUND_Z, x); break;
        case G_Floor: r = op_unary(c, OP_ROUND_NI, x); break;
        case G_Ceil: r = op_unary(c, OP_ROUND_PI, x); break;
        case G_Fract: r = op_unary(c, OP_FRC, x); break;
        case G_FAbs: r = op_unary(c, OP_FABS, x); break;
        case G_SAbs:
            r = op_binary(c, OP_IMAX, 0, x, IBIN(B_SUB, CI(0), x));
            break;
        case G_FSign: r = sign_of(c, x, 1); break;
        case G_SSign: r = sign_of(c, x, 0); break;
        case G_Sqrt: r = op_unary(c, OP_SQRT, x); break;
        case G_InverseSqrt: r = op_unary(c, OP_RSQRT, x); break;
        /* Direct3D's exp and log are to the base two */
        case G_Exp2: r = op_unary(c, OP_EXP, x); break;
        case G_Log2: r = op_unary(c, OP_LOG, x); break;
        case G_Exp:
            r = op_unary(c, OP_EXP, FMUL(x, CF(1.4426950408889634f)));
            break;
        case G_Log:
            r = FMUL(op_unary(c, OP_LOG, x), CF(0.6931471805599453f));
            break;
        case G_Pow:
            r = op_unary(c, OP_EXP, FMUL(op_unary(c, OP_LOG, x), y));
            break;
        case G_Sin: r = op_unary(c, OP_SIN, x); break;
        case G_Cos: r = op_unary(c, OP_COS, x); break;
        case G_Tan: r = op_unary(c, OP_TAN, x); break;
        case G_Asin: r = op_unary(c, OP_ASIN, x); break;
        case G_Acos: r = op_unary(c, OP_ACOS, x); break;
        case G_Atan: r = op_unary(c, OP_ATAN, x); break;
        case G_FMin: r = op_binary(c, OP_FMIN, 1, x, y); break;
        case G_FMax: r = op_binary(c, OP_FMAX, 1, x, y); break;
        case G_UMin: r = op_binary(c, OP_UMIN, 0, x, y); break;
        case G_UMax: r = op_binary(c, OP_UMAX, 0, x, y); break;
        case G_SMin: r = op_binary(c, OP_IMIN, 0, x, y); break;
        case G_SMax: r = op_binary(c, OP_IMAX, 0, x, y); break;
        case G_FClamp:
            r = op_binary(c, OP_FMIN, 1, op_binary(c, OP_FMAX, 1, x, y), z);
            break;
        case G_UClamp:
            r = op_binary(c, OP_UMIN, 0, op_binary(c, OP_UMAX, 0, x, y), z);
            break;
        case G_SClamp:
            r = op_binary(c, OP_IMIN, 0, op_binary(c, OP_IMAX, 0, x, y), z);
            break;
        case G_FMix: r = op_mad(c, FSUB(y, x), z, x); break;
        case G_Step:
            r = e_select(&c->m, c->m.t_float, e_cmp(&c->m, F_OGE, y, x),
                         CF(1.0f), CF(0.0f));
            break;
        case G_Fma: r = op_fma(c, x, y, z); break;
        default:
            fail(c, "GLSL.std.450 instruction %u", (unsigned)w[4]);
            return;
        }
        c->vals[at + k] = r;
    }
}

/* scalars before the element a composite's indices lead to */
static uint32_t composite_offset(Ctx *c, uint32_t type, const uint32_t *idx,
                                 unsigned n, uint32_t *elem_type)
{
    uint32_t off = 0;
    unsigned i;

    for (i = 0; i < n && !c->failed; i++) {
        Id *ty = id(c, type);
        uint32_t j;

        if (ty->tkind == Y_STRUCT) {
            if (idx[i] >= ty->count) {
                fail(c, "composite index");
                break;
            }
            for (j = 0; j < idx[i]; j++) {
                off += id(c, ty->def[2 + j])->slots;
            }
            type = ty->def[2 + idx[i]];
        } else if (ty->tkind == Y_VEC || ty->tkind == Y_MAT ||
                   ty->tkind == Y_ARRAY) {
            if (idx[i] >= ty->count) {
                fail(c, "composite index");
                break;
            }
            off += idx[i] * id(c, ty->elem)->slots;
            type = ty->elem;
        } else {
            fail(c, "composite index into a scalar");
        }
    }
    *elem_type = type;
    return off;
}

static void emit_function(Ctx *c, uint32_t func, int is_main);

static void emit_call(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16, argn = 0;
    Id *f = id(c, w[3]);
    const uint32_t *pw;
    Frame *fr;
    uint32_t n, k, at;
    size_t nrets, i;

    if (f->kind != K_FUNC || !f->def) {
        fail(c, "call of something that is not a function");
        return;
    }
    if (c->n_frames >= MAX_FRAMES) {
        fail(c, "calls nested too deep");
        return;
    }
    for (i = 0; i < c->n_frames; i++) {
        if (c->frames[i].func == w[3]) {
            fail(c, "recursive call");
            return;
        }
    }
    for (pw = f->def + (f->def[0] >> 16);
         pw < c->end && (pw[0] & 0xffff) == SpvOpFunctionParameter;
         pw += pw[0] >> 16) {
        Id *p = id(c, pw[2]);
        Id *a;

        if (4 + argn >= wc) {
            fail(c, "call with too few arguments");
            return;
        }
        a = id(c, w[4 + argn]);
        if (a->kind == K_VAR || a->kind == K_PTR) {
            /* an out or inout parameter: the function is inlined, so the
             * parameter is the caller's variable itself */
            p->kind = K_PTR;
            p->type = pw[1];
            p->v = a->v;
            argn++;
            continue;
        }
        if (a->kind != K_VAL && a->kind != K_CONST) {
            fail(c, "pointer function parameter");
            return;
        }
        p->kind = K_VAL;
        p->type = pw[1];
        p->slots = a->slots;
        p->v = new_vals(c, a->slots);
        if (c->failed) {
            return;
        }
        memcpy(c->vals + p->v, c->vals + a->v, sizeof(V) * a->slots);
        argn++;
    }
    fr = &c->frames[c->n_frames++];
    fr->func = w[3];
    fr->cont = bb_new(&c->m);
    fr->ret_type = w[1];
    fr->rets = c->n_rets;
    fr->phis = c->n_phis;
    emit_function(c, w[3], 0);
    if (c->failed) {
        return;
    }
    start_block(c, fr->cont);
    nrets = c->n_rets - fr->rets;
    if (id(c, w[1])->tkind != Y_VOID) {
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n && !c->failed; k++) {
            uint32_t lt = ltype(c, skind(c, w[1], k));

            if (!nrets) {
                c->vals[at + k] = c_undef(&c->m, lt);
            } else if (nrets == 1) {
                c->vals[at + k] = c->vals[c->rets[fr->rets].vals + k];
            } else {
                uint32_t *o = (uint32_t *)malloc(sizeof(uint32_t) * 2 *
                                                 nrets);

                if (!o) {
                    fail(c, "out of memory");
                    return;
                }
                for (i = 0; i < nrets; i++) {
                    o[2 * i] = c->vals[c->rets[fr->rets + i].vals + k];
                    o[2 * i + 1] = c->rets[fr->rets + i].bb;
                }
                c->vals[at + k] = emit(&c->m, I_PHI, lt, 1,
                                       (unsigned)(2 * nrets), o);
                free(o);
            }
        }
    }
    c->n_rets = fr->rets;
    c->n_frames--;
}

static void end_block(Ctx *c)
{
    id(c, c->cur_label)->bb_end = c->cur_bb;
    c->terminated = 1;
}

static void emit_return(Ctx *c, const uint32_t *w, int has_value)
{
    if (c->n_frames == 0) {
        emit_end(c, 1);
    } else {
        Frame *fr = &c->frames[c->n_frames - 1];
        Ret *r;

        c->rets = (Ret *)cgrow(c, c->rets, &c->cap_rets, c->n_rets + 1,
                               sizeof(Ret));
        if (c->failed) {
            return;
        }
        r = &c->rets[c->n_rets++];
        r->bb = c->cur_bb;
        r->vals = 0;
        if (has_value) {
            uint32_t n = nslots(c, w[1]), k, at = new_vals(c, n);

            for (k = 0; k < n && !c->failed; k++) {
                c->vals[at + k] = val(c, w[1], k);
            }
            c->rets[c->n_rets - 1].vals = at;
        }
        e_br(&c->m, fr->cont);
    }
    end_block(c);
}

static void emit_insn(Ctx *c, const uint32_t *w)
{
    unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;
    uint32_t at, n, k;

    switch (opc) {
    case SpvOpNop:
    case SpvOpLine:
    case SpvOpNoLine:
    case SpvOpSelectionMerge:
    case SpvOpLoopMerge:
        break;
    case SpvOpUndef:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = c_undef(&c->m, ltype(c, skind(c, w[1], k)));
        }
        break;
    case SpvOpVariable:
        declare_var(c, w);
        if (wc > 4 && !c->failed) {
            store_ref(c, &c->refs[id(c, w[2])->v], w[4]);
        }
        break;
    case SpvOpAccessChain:
    case SpvOpInBoundsAccessChain:
        access_chain(c, w);
        break;
    case SpvOpLoad: {
        Ref r = *ptr_ref(c, w[3]);

        if (r.space == R_TEX) {
            Id *res = id(c, w[2]);

            res->kind = K_TEX;
            res->type = w[1];
            res->binding = (int)r.sig;
            break;
        }
        at = def(c, w[1], w[2]);
        load_ref(c, &r, at);
        break;
    }
    case SpvOpStore: {
        Ref r = *ptr_ref(c, w[1]);

        store_ref(c, &r, w[2]);
        break;
    }
    case SpvOpCopyObject:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = val(c, w[3], k);
        }
        break;
    case SpvOpSampledImage:
    case SpvOpImage: {
        Id *src = id(c, w[3]), *res = id(c, w[2]);

        if (src->kind != K_TEX) {
            fail(c, "id %u is not a texture", (unsigned)w[3]);
            break;
        }
        res->kind = K_TEX;
        res->type = w[1];
        res->binding = src->binding;
        break;
    }
    case SpvOpImageSampleImplicitLod:
    case SpvOpImageSampleExplicitLod:
    case SpvOpImageSampleProjImplicitLod:
    case SpvOpImageSampleProjExplicitLod:
    case SpvOpImageFetch:
    case SpvOpImageQuerySizeLod:
    case SpvOpImageQuerySize:
        image_op(c, w, opc);
        break;
    case SpvOpFunctionCall:
        emit_call(c, w);
        break;
    case SpvOpExtInst:
        ext_inst(c, w);
        break;
    case SpvOpConvertFToU: convert(c, w, CAST_FPTOUI); break;
    case SpvOpConvertFToS: convert(c, w, CAST_FPTOSI); break;
    case SpvOpConvertSToF: convert(c, w, CAST_SITOFP); break;
    case SpvOpConvertUToF: convert(c, w, CAST_UITOFP); break;
    case SpvOpBitcast:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        if (nslots(c, w[3]) != n) {
            fail(c, "bitcast between different component counts");
            break;
        }
        for (k = 0; k < n; k++) {
            unsigned to = skind(c, w[1], k);
            unsigned from = skind(c, id(c, w[3])->type, k);
            V x = val(c, w[3], k);

            c->vals[at + k] = from == to ? x
                : e_cast(&c->m, CAST_BITCAST, ltype(c, to), x);
        }
        break;
    case SpvOpSNegate:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = IBIN(B_SUB, CI(0), val(c, w[3], k));
        }
        break;
    case SpvOpFNegate:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = FNEG(val(c, w[3], k));
        }
        break;
    case SpvOpNot:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = IBIN(B_XOR, val(c, w[3], k), CI(0xffffffffu));
        }
        break;
    case SpvOpLogicalNot:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = e_bin(&c->m, B_XOR, c->m.t_i1,
                                    val(c, w[3], k), c_i1(&c->m, 1));
        }
        break;
    case SpvOpIAdd:
    case SpvOpFAdd: bin(c, w, B_ADD); break;
    case SpvOpISub:
    case SpvOpFSub: bin(c, w, B_SUB); break;
    case SpvOpIMul:
    case SpvOpFMul:
    case SpvOpVectorTimesScalar:
    case SpvOpMatrixTimesScalar: bin(c, w, B_MUL); break;
    case SpvOpUDiv: bin(c, w, B_UDIV); break;
    case SpvOpSDiv:
    case SpvOpFDiv: bin(c, w, B_SDIV); break;
    case SpvOpUMod: bin(c, w, B_UREM); break;
    case SpvOpSRem:
    case SpvOpFRem: bin(c, w, B_SREM); break;
    case SpvOpFMod:
        /* x - y floor(x / y) */
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            V x = val(c, w[3], k), y = val(c, w[4], k);

            c->vals[at + k] = FSUB(x, FMUL(y, op_unary(c, OP_ROUND_NI,
                                                       FDIV(x, y))));
        }
        break;
    case SpvOpDot:
        at = def(c, w[1], w[2]);
        c->vals[at] = dot(c, w[3], 0, 1, w[4], 0, 1, nslots(c, w[3]));
        break;
    case SpvOpMatrixTimesVector: {
        Id *mt = id(c, id(c, w[3])->type);
        uint32_t rows = id(c, mt->elem)->slots;

        at = def(c, w[1], w[2]);
        for (k = 0; k < rows; k++) {
            c->vals[at + k] = dot(c, w[3], k, rows, w[4], 0, 1, mt->count);
        }
        break;
    }
    case SpvOpVectorTimesMatrix: {
        Id *mt = id(c, id(c, w[4])->type);
        uint32_t rows = id(c, mt->elem)->slots;

        at = def(c, w[1], w[2]);
        for (k = 0; k < mt->count; k++) {
            c->vals[at + k] = dot(c, w[3], 0, 1, w[4], k * rows, 1, rows);
        }
        break;
    }
    case SpvOpMatrixTimesMatrix: {
        Id *lt = id(c, id(c, w[3])->type), *rt = id(c, id(c, w[4])->type);
        uint32_t rows = id(c, lt->elem)->slots;
        uint32_t rrows = id(c, rt->elem)->slots, j;

        at = def(c, w[1], w[2]);
        for (j = 0; j < rt->count; j++) {
            for (k = 0; k < rows; k++) {
                c->vals[at + j * rows + k] =
                    dot(c, w[3], k, rows, w[4], j * rrows, 1, lt->count);
            }
        }
        break;
    }
    case SpvOpTranspose: {
        Id *st = id(c, id(c, w[3])->type);
        uint32_t srows = id(c, st->elem)->slots, j;

        /* the result has srows columns of st->count rows */
        at = def(c, w[1], w[2]);
        for (j = 0; j < srows; j++) {
            for (k = 0; k < st->count; k++) {
                c->vals[at + j * st->count + k] =
                    val(c, w[3], k * srows + j);
            }
        }
        break;
    }
    case SpvOpShiftRightLogical: bin(c, w, B_LSHR); break;
    case SpvOpShiftRightArithmetic: bin(c, w, B_ASHR); break;
    case SpvOpShiftLeftLogical: bin(c, w, B_SHL); break;
    case SpvOpBitwiseOr:
    case SpvOpLogicalOr: bin(c, w, B_OR); break;
    case SpvOpBitwiseXor: bin(c, w, B_XOR); break;
    case SpvOpBitwiseAnd:
    case SpvOpLogicalAnd: bin(c, w, B_AND); break;
    case SpvOpLogicalEqual:
    case SpvOpIEqual: cmp(c, w, IC_EQ); break;
    case SpvOpLogicalNotEqual:
    case SpvOpINotEqual: cmp(c, w, IC_NE); break;
    case SpvOpUGreaterThan: cmp(c, w, IC_UGT); break;
    case SpvOpSGreaterThan: cmp(c, w, IC_SGT); break;
    case SpvOpUGreaterThanEqual: cmp(c, w, IC_UGE); break;
    case SpvOpSGreaterThanEqual: cmp(c, w, IC_SGE); break;
    case SpvOpULessThan: cmp(c, w, IC_ULT); break;
    case SpvOpSLessThan: cmp(c, w, IC_SLT); break;
    case SpvOpULessThanEqual: cmp(c, w, IC_ULE); break;
    case SpvOpSLessThanEqual: cmp(c, w, IC_SLE); break;
    case SpvOpFOrdEqual:
    case SpvOpFUnordEqual: cmp(c, w, F_OEQ); break;
    case SpvOpFOrdNotEqual:
    case SpvOpFUnordNotEqual: cmp(c, w, F_UNE); break;
    case SpvOpFOrdLessThan: cmp(c, w, F_OLT); break;
    case SpvOpFOrdGreaterThan: cmp(c, w, F_OGT); break;
    case SpvOpFOrdLessThanEqual: cmp(c, w, F_OLE); break;
    case SpvOpFOrdGreaterThanEqual: cmp(c, w, F_OGE); break;
    case SpvOpFUnordLessThan: cmp(c, w, F_ULT); break;
    case SpvOpFUnordGreaterThan: cmp(c, w, F_UGT); break;
    case SpvOpFUnordLessThanEqual: cmp(c, w, F_ULE); break;
    case SpvOpFUnordGreaterThanEqual: cmp(c, w, F_UGE); break;
    case SpvOpIsNan:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            V x = val(c, w[3], k);

            c->vals[at + k] = e_cmp(&c->m, F_UNO, x, x);
        }
        break;
    case SpvOpIsInf:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = e_cmp(&c->m, F_OEQ,
                                    op_unary(c, OP_FABS, val(c, w[3], k)),
                                    c_fbits(&c->m, 0x7f800000u));
        }
        break;
    case SpvOpAny:
    case SpvOpAll: {
        V r = val(c, w[3], 0);

        n = nslots(c, w[3]);
        for (k = 1; k < n; k++) {
            r = e_bin(&c->m, opc == SpvOpAny ? B_OR : B_AND, c->m.t_i1, r,
                      val(c, w[3], k));
        }
        at = def(c, w[1], w[2]);
        c->vals[at] = r;
        break;
    }
    case SpvOpSelect:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = e_select(&c->m, ltype(c, skind(c, w[1], k)),
                                       val(c, w[3], k), val(c, w[4], k),
                                       val(c, w[5], k));
        }
        break;
    case SpvOpDPdx:
    case SpvOpDPdy:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = op_unary(c, opc == SpvOpDPdx ? OP_DERIV_X
                                                           : OP_DERIV_Y,
                                       val(c, w[3], k));
        }
        break;
    case SpvOpBitCount:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            c->vals[at + k] = op_count_bits(c, val(c, w[3], k));
        }
        break;
    case SpvOpBitFieldUExtract:
    case SpvOpBitFieldSExtract:
        /* up against the top, then down: the sign comes with it or not */
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            V off = val(c, w[4], 0), cnt = val(c, w[5], 0);
            V up = IBIN(B_SUB, IBIN(B_SUB, CI(32), cnt), off);
            V x = IBIN(B_SHL, val(c, w[3], k), shift_amount(c, up));

            c->vals[at + k] = IBIN(opc == SpvOpBitFieldSExtract ? B_ASHR
                                                                : B_LSHR,
                                   x, shift_amount(c, IBIN(B_SUB, CI(32),
                                                           cnt)));
        }
        break;
    case SpvOpBitFieldInsert:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            V off = shift_amount(c, val(c, w[5], 0));
            V cnt = shift_amount(c, val(c, w[6], 0));
            V mask = IBIN(B_SHL,
                          IBIN(B_SUB, IBIN(B_SHL, CI(1), cnt), CI(1)), off);
            V ins = IBIN(B_AND, IBIN(B_SHL, val(c, w[4], k), off), mask);

            c->vals[at + k] = IBIN(B_OR,
                                   IBIN(B_AND, val(c, w[3], k),
                                        IBIN(B_XOR, mask, CI(0xffffffffu))),
                                   ins);
        }
        break;
    case SpvOpCompositeExtract: {
        uint32_t et, off = composite_offset(c, id(c, w[3])->type, w + 4,
                                            wc - 4, &et);

        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        if (off + n > nslots(c, w[3])) {
            fail(c, "composite extract out of range");
            break;
        }
        for (k = 0; k < n; k++) {
            c->vals[at + k] = val(c, w[3], off + k);
        }
        break;
    }
    case SpvOpCompositeInsert: {
        uint32_t et, off = composite_offset(c, w[1], w + 5, wc - 5, &et);
        uint32_t on = nslots(c, w[3]);

        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        if (off + on > n || nslots(c, w[4]) != n) {
            fail(c, "composite insert out of range");
            break;
        }
        for (k = 0; k < n; k++) {
            c->vals[at + k] = (k >= off && k < off + on)
                                  ? val(c, w[3], k - off) : val(c, w[4], k);
        }
        break;
    }
    case SpvOpCompositeConstruct: {
        unsigned i;
        uint32_t fill = 0;

        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (i = 3; i < wc && !c->failed; i++) {
            uint32_t pn = nslots(c, w[i]);

            for (k = 0; k < pn && fill < n; k++) {
                c->vals[at + fill++] = val(c, w[i], k);
            }
        }
        if (fill != n) {
            fail(c, "composite of the wrong size");
        }
        break;
    }
    case SpvOpVectorShuffle: {
        uint32_t n1 = nslots(c, w[3]), n2 = nslots(c, w[4]);

        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n && 5 + k < wc; k++) {
            uint32_t s = w[5 + k];

            c->vals[at + k] =
                s < n1 ? val(c, w[3], s)
                : s - n1 < n2 ? val(c, w[4], s - n1)
                : c_undef(&c->m, ltype(c, skind(c, w[1], k)));
        }
        break;
    }
    case SpvOpPhi: {
        unsigned pairs = (wc - 3) / 2, i;
        uint32_t *o = (uint32_t *)malloc(sizeof(uint32_t) * 2 * pairs + 8);
        PendingPhi *p;

        if (!o) {
            fail(c, "out of memory");
            break;
        }
        for (i = 0; i < 2 * pairs; i++) {
            o[i] = 0;
        }
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        c->phis = (PendingPhi *)cgrow(c, c->phis, &c->cap_phis,
                                      c->n_phis + 1, sizeof(PendingPhi));
        if (!c->failed) {
            p = &c->phis[c->n_phis++];
            p->def = w;
            p->ops = (uint32_t)c->m.nops;
            for (k = 0; k < n; k++) {
                c->vals[at + k] = emit(&c->m, I_PHI,
                                       ltype(c, skind(c, w[1], k)), 1,
                                       2 * pairs, o);
            }
        }
        free(o);
        break;
    }
    case SpvOpBranch:
        e_br(&c->m, id(c, w[1])->bb);
        end_block(c);
        break;
    case SpvOpBranchConditional:
        e_cbr(&c->m, val(c, w[1], 0), id(c, w[2])->bb, id(c, w[3])->bb);
        end_block(c);
        break;
    case SpvOpSwitch: {
        unsigned cases = (wc - 3) / 2, i;
        uint32_t *o = (uint32_t *)malloc(sizeof(uint32_t) * (2 * cases + 2));

        if (!o) {
            fail(c, "out of memory");
            break;
        }
        o[0] = val(c, w[1], 0);
        o[1] = id(c, w[2])->bb;
        for (i = 0; i < cases; i++) {
            o[2 + 2 * i] = CI(w[3 + 2 * i]);
            o[3 + 2 * i] = id(c, w[4 + 2 * i])->bb;
        }
        emit(&c->m, I_SWITCH, 0, 0, 2 * cases + 2, o);
        free(o);
        end_block(c);
        break;
    }
    case SpvOpReturn: emit_return(c, w, 0); break;
    case SpvOpReturnValue: emit_return(c, w, 1); break;
    case SpvOpKill:
        emit_discard(c);
        emit_end(c, 1);
        end_block(c);
        break;
    case SpvOpUnreachable:
        emit_end(c, 0);
        end_block(c);
        break;
    case SpvOpDemoteToHelperInvocation:
        emit_discard(c);
        break;
    case SpvOpEmitVertex:
        emit_vertex(c);
        break;
    case SpvOpEndPrimitive:
        end_primitive(c);
        break;
    default:
        fail(c, "SPIR-V opcode %u", opc);
    }
}

/* One instance of a function: the entry point, or a call where it stands.
 * Its labels get blocks of their own each time. */
static void emit_function(Ctx *c, uint32_t func, int is_main)
{
    const uint32_t *start = id(c, func)->def, *w;
    size_t phis0 = c->n_phis, i;
    uint32_t saved_label = c->cur_label;
    int first = 1;

    for (w = start + (start[0] >> 16);
         w < c->end && (w[0] & 0xffff) != SpvOpFunctionEnd;
         w += w[0] >> 16) {
        if ((w[0] & 0xffff) == SpvOpLabel) {
            Id *l = id(c, w[1]);

            l->kind = K_LABEL;
            l->bb = (is_main && first) ? c->cur_bb : bb_new(&c->m);
            l->bb_end = l->bb;
            if (first && !is_main) {
                e_br(&c->m, l->bb);
            }
            first = 0;
        }
    }
    first = 1;
    for (w = start + (start[0] >> 16);
         w < c->end && (w[0] & 0xffff) != SpvOpFunctionEnd && !c->failed;
         w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff;
        size_t made;

        if (opc == SpvOpFunctionParameter) {
            continue;
        }
        if (opc == SpvOpLabel) {
            if (!(is_main && first)) {
                start_block(c, id(c, w[1])->bb);
            }
            first = 0;
            c->cur_label = w[1];
            continue;
        }
        if (c->terminated) {
            fail(c, "instruction after a block's end");
            break;
        }
        made = c->m.body.n;
        emit_insn(c, w);
        if ((w[0] >> 16) > 2 && opc != SpvOpFunctionCall && w[2] < c->bound &&
            c->ids[w[2]].exact) {
            for (; made < c->m.body.n; made++) {
                c->m.body.p[made].exact = 1;
            }
        }
    }
    for (i = phis0; i < c->n_phis && !c->failed; i++) {
        const uint32_t *pw = c->phis[i].def;
        unsigned pairs = ((pw[0] >> 16) - 3) / 2, p;
        uint32_t n = nslots(c, pw[2]), k;

        for (k = 0; k < n; k++) {
            uint32_t *o = c->m.ops + c->phis[i].ops + k * 2 * pairs;

            for (p = 0; p < pairs; p++) {
                o[2 * p] = val(c, pw[3 + 2 * p], k);
                o[2 * p + 1] = id(c, pw[4 + 2 * p])->bb_end;
            }
        }
    }
    c->n_phis = phis0;
    c->cur_label = saved_label;
}

/* --- The module's declarations ---------------------------------------------- */

static void parse_type(Ctx *c, const uint32_t *w, unsigned opc)
{
    Id *t = id(c, w[1]);
    unsigned wc = w[0] >> 16, i;

    t->kind = K_TYPE;
    t->def = w;
    switch (opc) {
    case SpvOpTypeVoid: t->tkind = Y_VOID; break;
    case SpvOpTypeFunction: t->tkind = Y_FUNC; break;
    case SpvOpTypeBool: t->tkind = Y_BOOL; t->slots = 1; break;
    case SpvOpTypeInt:
        if (w[2] != 32) {
            fail(c, "%u-bit integers", (unsigned)w[2]);
        }
        t->tkind = Y_INT;
        t->sign = (uint8_t)w[3];
        t->slots = 1;
        break;
    case SpvOpTypeFloat:
        if (w[2] != 32) {
            fail(c, "%u-bit floats", (unsigned)w[2]);
        }
        t->tkind = Y_FLOAT;
        t->slots = 1;
        break;
    case SpvOpTypeVector:
        t->tkind = Y_VEC;
        t->elem = w[2];
        t->count = w[3];
        t->slots = w[3];
        t->sign = id(c, w[2])->sign;
        break;
    case SpvOpTypeMatrix:
        t->tkind = Y_MAT;
        t->elem = w[2];
        t->count = w[3];
        t->slots = w[3] * id(c, w[2])->slots;
        break;
    case SpvOpTypeArray: {
        uint32_t len = 0;

        if (!const_u32(c, w[3], &len) || len > 4096) {
            fail(c, "array length");
            len = 1;
        }
        t->tkind = Y_ARRAY;
        t->elem = w[2];
        t->count = len;
        t->slots = len * id(c, w[2])->slots;
        break;
    }
    case SpvOpTypeRuntimeArray:
        /* the vertices of a geometry shader's input primitive */
        t->tkind = Y_ARRAY;
        t->elem = w[2];
        t->count = c->gs_in_verts ? c->gs_in_verts : 1;
        t->slots = t->count * id(c, w[2])->slots;
        break;
    case SpvOpTypeStruct:
        t->tkind = Y_STRUCT;
        t->count = wc - 2;
        for (i = 0; i < t->count; i++) {
            t->slots += id(c, w[2 + i])->slots;
        }
        break;
    case SpvOpTypePointer:
        t->tkind = Y_PTR;
        t->elem = w[3];
        break;
    case SpvOpTypeImage:
        t->tkind = Y_IMAGE;
        t->elem = w[2];
        t->dim = (uint8_t)w[3];
        break;
    case SpvOpTypeSampledImage:
        t->tkind = Y_SAMPLED;
        t->elem = w[2];
        break;
    default:
        fail(c, "type opcode %u", opc);
    }
}

static void parse_const(Ctx *c, const uint32_t *w, unsigned opc)
{
    Id *v = id(c, w[2]);
    Id *t = id(c, w[1]);
    unsigned wc = w[0] >> 16, i;
    uint32_t k, fill = 0;

    v->kind = K_CONST;
    v->type = w[1];
    v->slots = t->slots;
    v->v = new_vals(c, t->slots);
    if (c->failed) {
        return;
    }
    switch (opc) {
    case SpvOpConstantTrue: c->vals[v->v] = c_i1(&c->m, 1); break;
    case SpvOpConstantFalse: c->vals[v->v] = c_i1(&c->m, 0); break;
    case SpvOpConstant:
        c->vals[v->v] = t->tkind == Y_FLOAT ? c_fbits(&c->m, w[3])
                                            : c_i32(&c->m, w[3]);
        break;
    case SpvOpConstantNull:
        for (k = 0; k < t->slots; k++) {
            c->vals[v->v + k] = zero_of(c, skind(c, w[1], k));
        }
        break;
    case SpvOpUndef:
        for (k = 0; k < t->slots; k++) {
            c->vals[v->v + k] = c_undef(&c->m, ltype(c, skind(c, w[1], k)));
        }
        break;
    default: /* composite */
        for (i = 3; i < wc && !c->failed; i++) {
            Id *p = id(c, w[i]);

            if (p->kind != K_CONST) {
                fail(c, "constant made of something else");
                return;
            }
            for (k = 0; k < p->slots && fill < t->slots; k++) {
                c->vals[v->v + fill++] = c->vals[p->v + k];
            }
        }
        if (fill != t->slots) {
            fail(c, "constant of the wrong size");
        }
        break;
    }
}

static int setup(Ctx *c)
{
    const uint32_t *w;

    /* decorations, entry point and execution modes first: they come
     * before or apply to what the second walk declares */
    for (w = c->w; w < c->end; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;

        if (!wc || w + wc > c->end) {
            fail(c, "truncated module");
            return 0;
        }
        switch (opc) {
        case SpvOpEntryPoint:
            if (wc < 3) {
                break;
            }
            c->model = w[1];
            c->entry = w[2];
            break;
        case SpvOpExecutionMode:
            if (wc < 3) {
                break;
            }
            switch (w[2]) {
            case SpvExecutionModeDepthGreater: c->depth_ge = 1; break;
            case SpvExecutionModeInputPoints:
                c->gs_in_prim = 1; c->gs_in_verts = 1; break;
            case SpvExecutionModeInputLines:
                c->gs_in_prim = 2; c->gs_in_verts = 2; break;
            case SpvExecutionModeTriangles:
                c->gs_in_prim = 3; c->gs_in_verts = 3; break;
            case SpvExecutionModeInputLinesAdjacency:
                c->gs_in_prim = 6; c->gs_in_verts = 4; break;
            case SpvExecutionModeInputTrianglesAdjacency:
                c->gs_in_prim = 7; c->gs_in_verts = 6; break;
            case SpvExecutionModeOutputPoints: c->gs_out_topo = 1; break;
            case SpvExecutionModeOutputLineStrip: c->gs_out_topo = 3; break;
            case SpvExecutionModeOutputTriangleStrip:
                c->gs_out_topo = 5; break;
            case SpvExecutionModeOutputVertices:
                if (wc > 3) {
                    c->gs_max_verts = w[3];
                }
                break;
            default:
                break;
            }
            break;
        case SpvOpDecorate: {
            Id *t;

            if (wc < 3) {
                break;
            }
            t = id(c, w[1]);
            switch (w[2]) {
            case SpvDecorationLocation:
                if (wc > 3) t->location = (int)w[3];
                break;
            case SpvDecorationBinding:
                if (wc > 3) t->binding = (int)w[3];
                break;
            case SpvDecorationBuiltIn:
                if (wc > 3) t->builtin = (int)w[3];
                break;
            case SpvDecorationArrayStride:
                if (wc > 3) t->stride = (int)w[3];
                break;
            case SpvDecorationFlat: t->flat = 1; break;
            case SpvDecorationNoContraction: t->exact = 1; break;
            case SpvDecorationNoPerspective: t->nopersp = 1; break;
            default: break;
            }
            break;
        }
        case SpvOpMemberDecorate: {
            MemberDec *d;

            if (wc < 4 || w[1] >= c->bound) {
                break;
            }
            d = mdec(c, w[1], w[2], 1);
            if (!d) {
                return 0;
            }
            if (w[3] == SpvDecorationOffset && wc > 4) {
                d->offset = (int)w[4];
            } else if (w[3] == SpvDecorationBuiltIn && wc > 4) {
                d->builtin = (int)w[4];
            } else if (w[3] == SpvDecorationMatrixStride && wc > 4) {
                d->mstride = (int)w[4];
            } else if (w[3] == SpvDecorationRowMajor) {
                fail(c, "row-major matrix in a block");
            }
            break;
        }
        default:
            break;
        }
        if (c->failed) {
            return 0;
        }
    }
    switch (c->model) {
    case SpvExecutionModelFragment: c->stage = 0; break;
    case SpvExecutionModelVertex: c->stage = 1; break;
    case SpvExecutionModelGeometry: c->stage = 2; break;
    default:
        fail(c, "execution model %u", (unsigned)c->model);
        return 0;
    }
    if (c->stage == 2 && (!c->gs_in_prim || !c->gs_out_topo)) {
        fail(c, "geometry shader without its execution modes");
        return 0;
    }
    c->pos_in = c->size_in = -1;
    setup_stage(c);
    for (w = c->w; w < c->end && !c->failed; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;

        switch (opc) {
        case SpvOpTypeVoid: case SpvOpTypeBool: case SpvOpTypeInt:
        case SpvOpTypeFloat: case SpvOpTypeVector: case SpvOpTypeMatrix:
        case SpvOpTypeArray: case SpvOpTypeRuntimeArray:
        case SpvOpTypeStruct: case SpvOpTypePointer: case SpvOpTypeFunction:
        case SpvOpTypeImage: case SpvOpTypeSampledImage:
            if (wc < 2 || (opc == SpvOpTypeVector && wc < 4) ||
                (opc == SpvOpTypeMatrix && wc < 4) ||
                (opc == SpvOpTypeArray && wc < 4) ||
                (opc == SpvOpTypeRuntimeArray && wc < 3) ||
                (opc == SpvOpTypePointer && wc < 4) ||
                (opc == SpvOpTypeImage && wc < 4) ||
                (opc == SpvOpTypeSampledImage && wc < 3) ||
                ((opc == SpvOpTypeInt) && wc < 4) ||
                (opc == SpvOpTypeFloat && wc < 3)) {
                fail(c, "truncated type");
                break;
            }
            parse_type(c, w, opc);
            break;
        case SpvOpConstant:
            if (wc < 4) {
                fail(c, "truncated constant");
                break;
            }
            /* fall through */
        case SpvOpConstantTrue: case SpvOpConstantFalse:
        case SpvOpConstantComposite: case SpvOpConstantNull:
        case SpvOpUndef:
            if (wc < 3) {
                fail(c, "truncated constant");
                break;
            }
            parse_const(c, w, opc);
            break;
        case SpvOpSpecConstant: case SpvOpSpecConstantTrue:
        case SpvOpSpecConstantFalse: case SpvOpSpecConstantComposite:
        case SpvOpSpecConstantOp:
            fail(c, "specialization constant");
            break;
        case SpvOpVariable:
            if (wc < 4) {
                fail(c, "truncated variable");
                break;
            }
            declare_var(c, w);
            if (wc > 4 && !c->failed) {
                store_ref(c, &c->refs[id(c, w[2])->v], w[4]);
            }
            break;
        case SpvOpExtInstImport:
            if (wc > 1) {
                id(c, w[1])->kind = K_EXT;
            }
            break;
        case SpvOpFunction: {
            const uint32_t *f = w;

            if (wc < 5) {
                fail(c, "truncated function");
                break;
            }
            id(c, w[2])->kind = K_FUNC;
            id(c, w[2])->def = w;
            /* its body is walked when it is called */
            while (w + (w[0] >> 16) < c->end &&
                   (w[0] & 0xffff) != SpvOpFunctionEnd) {
                w += w[0] >> 16;
            }
            if ((w[0] & 0xffff) != SpvOpFunctionEnd) {
                fail(c, "function %u does not end", (unsigned)f[2]);
            }
            break;
        }
        default:
            break;
        }
    }
    if (!c->failed && id(c, c->entry)->kind != K_FUNC) {
        fail(c, "no entry point");
    }
    return !c->failed;
}

/* The instruction that makes a value */
static Ins *maker(Mod *m, Ins **pre, Ins **body, V v)
{
    uint32_t i = v & V_IDX;

    switch (v & V_TAG) {
    case V_PRE: return i < m->pre.nvals ? pre[i] : NULL;
    case 0: return i < m->body.nvals ? body[i] : NULL;
    default: return NULL;
    }
}

/* A driver takes arithmetic without the fast flag for 'precise': it neither
 * fuses, reorders nor folds it. So a pixel shader's gets the flag, but for
 * what has to come out the same in every shader that draws a surface again
 * (the depth), what the source calls precise, and what a test for NaN or
 * infinity looks at, each with all it is made from. Vertex and geometry
 * shaders are left as they are: passes have to agree on their positions. */
static void mark_exact(Ctx *c)
{
    Mod *m = &c->m;
    Ins **pre, **body;
    uint32_t k;
    size_t n;
    int again = 1;

    if (c->stage != 0) {
        return;
    }
    pre = (Ins **)calloc(m->pre.nvals + 1, sizeof(*pre));
    body = (Ins **)calloc(m->body.nvals + 1, sizeof(*body));
    if (!pre || !body) {
        free(pre);
        free(body);
        return; /* all of it exact, then */
    }
    for (n = 0, k = 0; n < m->pre.n; n++) {
        if (m->pre.p[n].has_val) {
            pre[k++] = &m->pre.p[n];
        }
    }
    for (n = 0, k = 0; n < m->body.n; n++) {
        if (m->body.p[n].has_val) {
            body[k++] = &m->body.p[n];
        }
    }
    for (n = 0; n < m->body.n; n++) {
        Ins *i = &m->body.p[n];
        const uint32_t *o = m->ops + i->ops;

        if (i->code == I_CMP) {
            for (k = 0; k < 2; k++) {
                if (o[2] == F_UNO ||
                    ((o[k] & V_TAG) == V_CONST &&
                     m->con[o[k] & V_IDX].type == m->t_float &&
                     (m->con[o[k] & V_IDX].bits & 0x7fffffffu) ==
                         0x7f800000u)) {
                    i->exact = 1;
                }
            }
        } else if (exact_root(c, i)) {
            i->exact = 1;
        }
    }
    /* backwards until nothing changes: a loop's values and a local's
     * stores may stand after what reads them */
    while (again) {
        again = 0;
        for (n = m->body.n; n-- > 0; ) {
            Ins *i = &m->body.p[n];
            const uint32_t *o = m->ops + i->ops;
            unsigned from = 0, to = i->nops, step = 1;

            if (i->code == I_STORE) {
                /* what goes into an exact local is exact */
                Ins *at = maker(m, pre, body, o[0]);

                if (at && at->code == I_GEP) {
                    at = maker(m, pre, body, m->ops[at->ops]);
                }
                if (at && at->exact) {
                    i->exact = 1;
                }
                from = 1;
            }
            if (!i->exact) {
                continue;
            }
            switch (i->code) {
            case I_BINOP: case I_CMP: to = 2; break;
            case I_CAST: case I_EXTRACT: case I_LOAD: case I_GEP:
                to = 1;
                break;
            case I_SELECT: case I_STORE: case I_INSELT: break;
            case I_EXTELT: to = 1; break;
            case I_INSVAL: to = 2; break;
            case I_CALL: from = 1; break;
            case I_PHI: step = 2; break;
            default: continue;
            }
            for (k = from; k < to; k += step) {
                Ins *d = maker(m, pre, body, o[k]);

                if (d && !d->exact) {
                    d->exact = 1;
                    again = 1;
                }
            }
        }
    }
    free(pre);
    free(body);
    m->fast = 1;
}

static void ctx_init(Ctx *c, SPV_LLVM_RESULT *out)
{
    Ref none;

    c->out = out;
    memset(&none, 0, sizeof(none));
    none.dyn = none.dcomp = none.vtx = V_NONE;
    new_ref(c, &none);
    new_vals(c, 1);
}

/* A module to walk: in place of the one before, whose values are gone and
 * whose instructions and variables stay. */
static int module_open(Ctx *c, const uint32_t *words, size_t num_words)
{
    uint32_t i;

    free(c->ids);
    c->ids = NULL;
    c->n_mdecs = 0;
    if (num_words < 5 || words[0] != SpvMagicNumber) {
        fail(c, "not a SPIR-V module");
        return 0;
    }
    if (words[3] > (1u << 22)) {
        fail(c, "id bound %u", (unsigned)words[3]);
        return 0;
    }
    c->bound = words[3];
    c->w = words + 5;
    c->end = words + num_words;
    c->ids = (Id *)calloc((size_t)c->bound + 1, sizeof(Id));
    if (!c->ids || c->m.oom) {
        fail(c, "out of memory");
        return 0;
    }
    for (i = 0; i < c->bound; i++) {
        c->ids[i].location = c->ids[i].binding = c->ids[i].builtin = -1;
    }
    return 1;
}

/* The open module's entry point, emitted */
static int module_emit(Ctx *c)
{
    if (setup(c)) {
        emit_function(c, c->entry, 1);
    }
    if (!c->failed && !c->terminated) {
        fail(c, "entry point without a return");
    }
    return !c->failed;
}

static void ctx_free(Ctx *c)
{
    mod_free(&c->m);
    free(c->ids);
    free(c->mdecs);
    free(c->refs);
    free(c->vals);
    free(c->rets);
    free(c->phis);
    free(c);
}

#endif

