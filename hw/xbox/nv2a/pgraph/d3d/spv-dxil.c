/*
 * SPIR-V to DXIL: see spv-dxil.h.
 *
 * Two halves. The lower one builds an LLVM module in memory (types,
 * constants, the dx.op declarations, one function, metadata) and writes it
 * as LLVM 3.7 bitcode in a DXIL container. The upper one walks the SPIR-V
 * module and emits into it. DXIL has no vectors and no calls between
 * shader functions, so every SPIR-V value is its scalars and every call is
 * inlined where it stands; the control flow graph is taken over block for
 * block. Variables are arrays of scalars on the stack.
 *
 * C89, no dependency but the C library and the SPIR-V header.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "spv-dxil.h"
#include "spv-printf.h"
#include "spv-dxbc.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <spirv/unified1/spirv.h>

/* --- The LLVM module -------------------------------------------------------- */

enum { T_VOID, T_FLOAT, T_INT, T_PTR, T_ARRAY, T_STRUCT, T_FUNC, T_META };

#define TY_MAX_EL 13

typedef struct Ty {
    uint8_t kind;
    uint8_t n;          /* struct members, function parameters */
    uint32_t a;         /* int: bits; ptr, array: element; func: result */
    uint32_t b;         /* array: count */
    const char *name;   /* struct */
    uint32_t el[TY_MAX_EL];
} Ty;

enum { C_INT, C_FLOAT, C_UNDEF };

typedef struct Const {
    uint32_t type;
    uint32_t kind;
    uint32_t bits;
} Const;

typedef struct Fn {
    char name[40];
    uint32_t type;
    int body;
} Fn;

/* An operand: a value of the function, of its prefix (the allocas and
 * handles every block may use), a constant or a function */
typedef uint32_t V;
#define V_PRE   0x40000000u
#define V_CONST 0x80000000u
#define V_FN    0xc0000000u
#define V_TAG   0xc0000000u
#define V_IDX   0x3fffffffu
#define V_NONE  0xffffffffu

enum {
    I_BINOP, I_CAST, I_CMP, I_SELECT, I_CALL, I_EXTRACT, I_ALLOCA, I_GEP,
    I_LOAD, I_STORE, I_BR, I_CBR, I_RET, I_SWITCH, I_PHI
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
    /* the types and functions the emitter asks for by name */
    uint32_t t_void, t_float, t_i32, t_i1, t_i8, t_i64, t_meta;
    uint32_t t_handle, t_cbret_f, t_cbret_i, t_resret_f, t_resret_i, t_dims;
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
    memcpy(t.el, el, sizeof(uint32_t) * n);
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
    memcpy(o + 1, args, sizeof(V) * n);
    return emit(m, I_CALL, ret, ret != m->t_void, n + 1, o);
}

static V e_extract(Mod *m, uint32_t type, V agg, unsigned idx)
{
    uint32_t o[2];

    o[0] = agg; o[1] = idx;
    return emit(m, I_EXTRACT, type, 1, 2, o);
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
    case V_FN: return i;
    case V_CONST: return (uint32_t)m->nfn + i;
    case V_PRE: return (uint32_t)(m->nfn + m->ncon) + i;
    default: return (uint32_t)(m->nfn + m->ncon) + m->pre.nvals + i;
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
            rec_push(m, 0);
            rec_emit(m, 8);
            break;
        case T_ARRAY:
            rec_push(m, t->b);
            rec_push(m, t->a);
            rec_emit(m, 11);
            break;
        case T_STRUCT:
            rec_str(m, t->name);
            rec_emit(m, 19); /* STRUCT_NAME */
            rec_push(m, 0);
            for (k = 0; k < t->n; k++) {
                rec_push(m, t->el[k]);
            }
            rec_emit(m, 20); /* STRUCT_NAMED */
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

static void write_function(Mod *m)
{
    uint32_t base = (uint32_t)(m->nfn + m->ncon), cur = base;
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
                rec_push(m, 0);
                rec_push(m, 1u << 15); /* the function type is given */
                rec_push(m, m->fn[o[0]].type);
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
                rec_push(m, i->type);
                rec_push(m, m->t_i32);
                rec_push(m, value_number(m, o[0]));
                rec_push(m, 3 | (1u << 6)); /* 4 bytes; the type is given */
                rec_emit(m, 19);
                break;
            case I_GEP:
                rec_push(m, 1);
                rec_push(m, i->type);
                rec_push(m, REL(o[0]));
                rec_push(m, REL(zero));
                rec_push(m, REL(o[1]));
                rec_emit(m, 43);
                break;
            case I_LOAD:
                rec_push(m, REL(o[0]));
                rec_push(m, i->type);
                rec_push(m, 3);
                rec_push(m, 0);
                rec_emit(m, 20);
                break;
            case I_STORE:
                rec_push(m, REL(o[0]));
                rec_push(m, REL(o[1]));
                rec_push(m, 3);
                rec_push(m, 0);
                rec_emit(m, 44);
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

#define REG_POSITION   0u
#define REG_VARYING(l) (1u + (l))
#define REG_FRONTFACE  30u
#define REG_VERTEXID   16u
#define MAX_VARYING    28u
#define MAX_SIG        40
#define MAX_FRAMES     16

/* DXIL operation numbers (dx.op's first argument) */
enum {
    DX_LOAD_INPUT = 4, DX_STORE_OUTPUT = 5, DX_FABS = 6, DX_COS = 12,
    DX_SIN = 13, DX_TAN = 14, DX_ACOS = 15, DX_ASIN = 16, DX_ATAN = 17,
    DX_EXP = 21, DX_FRC = 22, DX_LOG = 23, DX_SQRT = 24, DX_RSQRT = 25,
    DX_ROUND_NE = 26, DX_ROUND_NI = 27, DX_ROUND_PI = 28, DX_ROUND_Z = 29,
    DX_COUNTBITS = 31, DX_FMAX = 35, DX_FMIN = 36, DX_IMAX = 37,
    DX_IMIN = 38, DX_UMAX = 39, DX_UMIN = 40, DX_FMAD = 46,
    DX_CREATE_HANDLE = 57, DX_CBUFFER_LOAD = 59, DX_SAMPLE = 60,
    DX_SAMPLE_BIAS = 61, DX_SAMPLE_LEVEL = 62, DX_TEXTURE_LOAD = 66,
    DX_GET_DIMENSIONS = 72, DX_DISCARD = 82, DX_DERIV_X = 83,
    DX_DERIV_Y = 84, DX_EMIT_STREAM = 97, DX_CUT_STREAM = 98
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

typedef struct Sig {
    const char *name;
    uint32_t index, sysval, ctype, reg, mask, rw;
    uint8_t kind, interp, cols;
} Sig;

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
    Sig isig[MAX_SIG], osig[MAX_SIG];
    unsigned n_isig, n_osig;
    uint32_t outs[MAX_SIG];
    uint32_t out_sig[MAX_SIG];
    unsigned n_outs;
    int pos_in;       /* SV_Position among the inputs, or -1 */
    int pos_read;
    /* resources: handles made in the prefix, by binding */
    V cb_handle[SPV_DXIL_MAX_CB];
    V tex_handle[SPV_DXIL_MAX_TEX], smp_handle[SPV_DXIL_MAX_TEX];
    uint8_t tex_kind[SPV_DXIL_MAX_TEX], tex_int[SPV_DXIL_MAX_TEX];
    unsigned n_srv, n_smp, n_cb;
    uint8_t srv_bind[SPV_DXIL_MAX_TEX], cb_bind[SPV_DXIL_MAX_CB];
    SpvDxilResult *out;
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

/* --- Emission helpers ------------------------------------------------------- */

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

static V dx_unary(Ctx *c, unsigned op, V a)
{
    uint32_t t = c->m.t_float;

    return dx_call(c, "dx.op.unary.f32", t, op, 1, &t, &a);
}

static V dx_binary(Ctx *c, unsigned op, int is_float, V a, V b)
{
    uint32_t t[2];
    V v[2];

    t[0] = t[1] = is_float ? c->m.t_float : c->m.t_i32;
    v[0] = a;
    v[1] = b;
    return dx_call(c, is_float ? "dx.op.binary.f32" : "dx.op.binary.i32",
                   t[0], op, 2, t, v);
}

static V dx_mad(Ctx *c, V a, V b, V d)
{
    uint32_t t[3];
    V v[3];

    t[0] = t[1] = t[2] = c->m.t_float;
    v[0] = a;
    v[1] = b;
    v[2] = d;
    return dx_call(c, "dx.op.tertiary.f32", t[0], DX_FMAD, 3, t, v);
}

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
            if (r->sig >= MAX_SIG || r->need_vtx) {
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

                x = e_extract(&c->m, lt, row_v, 3);
                for (j = 3; j-- > 0;) {
                    x = e_select(&c->m, lt,
                                 e_cmp(&c->m, IC_EQ, r->dcomp, CI(j)),
                                 e_extract(&c->m, lt, row_v, j), x);
                }
            } else {
                x = e_extract(&c->m, lt, row_v, (byte % 16) / 4);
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
                    r.space = R_ONE; /* Direct3D points have no size */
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

static void cast(Ctx *c, const uint32_t *w, unsigned op)
{
    uint32_t at = def(c, w[1], w[2]), n = nslots(c, w[2]), k;

    for (k = 0; k < n && !c->failed; k++) {
        c->vals[at + k] = e_cast(&c->m, op, ltype(c, skind(c, w[1], k)),
                                 val(c, w[3], k));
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
            u = dx_binary(c, DX_FMAX, 1, val(c, a, k), CF(0.0f));
            u = dx_binary(c, DX_FMIN, 1, u, CF(1.0f));
            u = dx_unary(c, DX_ROUND_NE, FMUL(u, CF(255.0f)));
            u = e_cast(&c->m, CAST_FPTOUI, c->m.t_i32, u);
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
            c->vals[at + k] = FMUL(e_cast(&c->m, CAST_UITOFP, c->m.t_float,
                                          u),
                                   CF(1.0f / 255.0f));
        }
        return;
    case G_Length:
        c->vals[at] = dx_unary(c, DX_SQRT, dot(c, a, 0, 1, a, 0, 1, an));
        return;
    case G_Distance:
        t = V_NONE;
        for (k = 0; k < an; k++) {
            u = FSUB(val(c, a, k), val(c, b, k));
            u = FMUL(u, u);
            t = t == V_NONE ? u : FADD(t, u);
        }
        c->vals[at] = dx_unary(c, DX_SQRT, t);
        return;
    case G_Normalize:
        t = dx_unary(c, DX_RSQRT, dot(c, a, 0, 1, a, 0, 1, an));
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
        case G_RoundEven: r = dx_unary(c, DX_ROUND_NE, x); break;
        case G_Trunc: r = dx_unary(c, DX_ROUND_Z, x); break;
        case G_Floor: r = dx_unary(c, DX_ROUND_NI, x); break;
        case G_Ceil: r = dx_unary(c, DX_ROUND_PI, x); break;
        case G_Fract: r = dx_unary(c, DX_FRC, x); break;
        case G_FAbs: r = dx_unary(c, DX_FABS, x); break;
        case G_SAbs:
            r = dx_binary(c, DX_IMAX, 0, x, IBIN(B_SUB, CI(0), x));
            break;
        case G_FSign: r = sign_of(c, x, 1); break;
        case G_SSign: r = sign_of(c, x, 0); break;
        case G_Sqrt: r = dx_unary(c, DX_SQRT, x); break;
        case G_InverseSqrt: r = dx_unary(c, DX_RSQRT, x); break;
        /* Direct3D's exp and log are to the base two */
        case G_Exp2: r = dx_unary(c, DX_EXP, x); break;
        case G_Log2: r = dx_unary(c, DX_LOG, x); break;
        case G_Exp:
            r = dx_unary(c, DX_EXP, FMUL(x, CF(1.4426950408889634f)));
            break;
        case G_Log:
            r = FMUL(dx_unary(c, DX_LOG, x), CF(0.6931471805599453f));
            break;
        case G_Pow:
            r = dx_unary(c, DX_EXP, FMUL(dx_unary(c, DX_LOG, x), y));
            break;
        case G_Sin: r = dx_unary(c, DX_SIN, x); break;
        case G_Cos: r = dx_unary(c, DX_COS, x); break;
        case G_Tan: r = dx_unary(c, DX_TAN, x); break;
        case G_Asin: r = dx_unary(c, DX_ASIN, x); break;
        case G_Acos: r = dx_unary(c, DX_ACOS, x); break;
        case G_Atan: r = dx_unary(c, DX_ATAN, x); break;
        case G_FMin: r = dx_binary(c, DX_FMIN, 1, x, y); break;
        case G_FMax: r = dx_binary(c, DX_FMAX, 1, x, y); break;
        case G_UMin: r = dx_binary(c, DX_UMIN, 0, x, y); break;
        case G_UMax: r = dx_binary(c, DX_UMAX, 0, x, y); break;
        case G_SMin: r = dx_binary(c, DX_IMIN, 0, x, y); break;
        case G_SMax: r = dx_binary(c, DX_IMAX, 0, x, y); break;
        case G_FClamp:
            r = dx_binary(c, DX_FMIN, 1, dx_binary(c, DX_FMAX, 1, x, y), z);
            break;
        case G_UClamp:
            r = dx_binary(c, DX_UMIN, 0, dx_binary(c, DX_UMAX, 0, x, y), z);
            break;
        case G_SClamp:
            r = dx_binary(c, DX_IMIN, 0, dx_binary(c, DX_IMAX, 0, x, y), z);
            break;
        case G_FMix: r = dx_mad(c, FSUB(y, x), z, x); break;
        case G_Step:
            r = e_select(&c->m, c->m.t_float, e_cmp(&c->m, F_OGE, y, x),
                         CF(1.0f), CF(0.0f));
            break;
        case G_Fma: r = dx_mad(c, x, y, z); break;
        default:
            fail(c, "GLSL.std.450 instruction %u", (unsigned)w[4]);
            return;
        }
        c->vals[at + k] = r;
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
        flush_outputs(c);
        emit(&c->m, I_RET, 0, 0, 0, NULL);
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
    case SpvOpConvertFToU: cast(c, w, CAST_FPTOUI); break;
    case SpvOpConvertFToS: cast(c, w, CAST_FPTOSI); break;
    case SpvOpConvertSToF: cast(c, w, CAST_SITOFP); break;
    case SpvOpConvertUToF: cast(c, w, CAST_UITOFP); break;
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

            c->vals[at + k] = FSUB(x, FMUL(y, dx_unary(c, DX_ROUND_NI,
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
                                    dx_unary(c, DX_FABS, val(c, w[3], k)),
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
            c->vals[at + k] = dx_unary(c, opc == SpvOpDPdx ? DX_DERIV_X
                                                           : DX_DERIV_Y,
                                       val(c, w[3], k));
        }
        break;
    case SpvOpBitCount:
        at = def(c, w[1], w[2]);
        n = nslots(c, w[2]);
        for (k = 0; k < n; k++) {
            uint32_t t = c->m.t_i32;
            V x = val(c, w[3], k);

            c->vals[at + k] = dx_call(c, "dx.op.unaryBits.i32", t,
                                      DX_COUNTBITS, 1, &t, &x);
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
        flush_outputs(c);
        emit(&c->m, I_RET, 0, 0, 0, NULL);
        end_block(c);
        break;
    case SpvOpUnreachable:
        emit(&c->m, I_RET, 0, 0, 0, NULL);
        end_block(c);
        break;
    case SpvOpDemoteToHelperInvocation:
        emit_discard(c);
        break;
    case SpvOpEmitVertex:
        flush_outputs(c);
        emit_stream(c, "dx.op.emitStream", DX_EMIT_STREAM);
        break;
    case SpvOpEndPrimitive:
        emit_stream(c, "dx.op.cutStream", DX_CUT_STREAM);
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
    uint32_t i;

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
    c->pos_in = -1;
    if (c->stage != 1) {
        /* what the stage before wrote at row 0 */
        c->pos_in = (int)add_sig(c->isig, &c->n_isig, "SV_Position", 0, 1, 3,
                                 REG_POSITION, 0xf, c->stage == 2 ? 0xf : 0,
                                 3, c->stage ? 0 : c->depth_ge ? 5 : 4);
    }
    /* the function's first block, which the prefix belongs to */
    start_block(c, bb_new(&c->m));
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
    for (i = 0; i < c->bound; i++) {
        (void)i;
    }
    if (!c->failed && id(c, c->entry)->kind != K_FUNC) {
        fail(c, "no entry point");
    }
    return !c->failed;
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
        } else if (i->code == I_CALL && i->nops > 2 &&
                   !strcmp(m->fn[o[0]].name, "dx.op.storeOutput.f32") &&
                   !strncmp(c->osig[m->con[o[2] & V_IDX].bits].name,
                            "SV_Depth", 8)) {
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
            case I_SELECT: case I_STORE: break;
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

int spv_to_dxil(const uint32_t *words, size_t num_words, SpvDxilResult *out)
{
    Ctx *c;
    Buf b;
    uint32_t i;
    int ok = 0;

    memset(out, 0, sizeof(*out));
    memset(&b, 0, sizeof(b));
    c = (Ctx *)calloc(1, sizeof(Ctx));
    if (!c) {
        strcpy(out->error, "out of memory");
        return 0;
    }
    c->out = out;
    if (num_words < 5 || words[0] != SpvMagicNumber) {
        fail(c, "not a SPIR-V module");
        free(c);
        return 0;
    }
    c->bound = words[3];
    c->w = words + 5;
    c->end = words + num_words;
    if (c->bound > (1u << 22)) {
        fail(c, "id bound %u", (unsigned)c->bound);
        free(c);
        return 0;
    }
    c->ids = (Id *)calloc((size_t)c->bound + 1, sizeof(Id));
    mod_init(&c->m);
    if (!c->ids || c->m.oom) {
        fail(c, "out of memory");
    } else {
        Ref none;

        for (i = 0; i < c->bound; i++) {
            c->ids[i].location = c->ids[i].binding = c->ids[i].builtin = -1;
        }
        memset(&none, 0, sizeof(none));
        none.dyn = none.dcomp = none.vtx = V_NONE;
        new_ref(c, &none);
        new_vals(c, 1);
        if (setup(c)) {
            emit_function(c, c->entry, 1);
        }
        if (!c->failed && !c->terminated) {
            fail(c, "entry point without a return");
        }
        if (!c->failed) {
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
    mod_free(&c->m);
    free(c->ids);
    free(c->mdecs);
    free(c->refs);
    free(c->vals);
    free(c->rets);
    free(c->phis);
    free(c);
    return ok;
}
