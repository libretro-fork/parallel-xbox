/*
 * SPIR-V to Direct3D 9 shader model 3 bytecode. See spv-sm3.h.
 *
 * The walk over the module is spv-dxbc.c's: every SPIR-V result in
 * temporaries of its own, calls expanded in place, structured control
 * flow rebuilt from the merge instructions. What differs is what a
 * shader model 3 device lacks:
 *
 * - Integers and booleans. Both are floats here: an integer its value, a
 *   boolean 0 or 1. Bit operations are arithmetic on those, and only the
 *   ones that can be (a mask of consecutive bits, a shift): the rest is
 *   an error.
 * - Thirty-two temporaries. The instructions are first written with as
 *   many as the walk asks for, then copies are folded into their uses,
 *   what nothing reads is dropped, and the rest is fitted to the device's
 *   registers by how long each value lives.
 * - continue and a return before the end. A flag is set and what follows
 *   runs only while it is clear.
 * - Selection in a vertex shader is arithmetic, a c + b (1 - c) on a
 *   condition that is 0 or 1; a pixel shader has cmp.
 *
 * An if that only copies becomes selections, copies are read from their
 * sources, and what is known when translating is worked out then: the
 * generators' shaders come to a third of their first length, which is
 * what fits them in the instructions a device takes.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spv-sm3.h"
#include "spv-printf.h"
#include <spirv/unified1/spirv.h>

/* --- What the walk is written in ---------------------------------------- */

enum {
    X_ADD, X_BREAK, X_DERIV_RTX, X_DERIV_RTY, X_DISCARD, X_DIV, X_DP2,
    X_DP3, X_DP4, X_ELSE, X_ENDIF, X_ENDLOOP, X_EQ, X_EXP, X_FRC, X_GE,
    X_IF, X_INEG, X_LOG, X_LOOP, X_LT, X_MAD, X_MIN, X_MAX, X_MOV, X_MOVC,
    X_MUL, X_NE, X_ROUND_NE, X_ROUND_NI, X_ROUND_PI, X_ROUND_Z, X_RSQ,
    X_SQRT, X_SIN, X_COS, X_LAND, X_LOR, X_LNOT, X_BAND, X_SHR, X_SHL,
    X_UDIV, X_UMOD, X_UBFE, X_BOR
};
/* integers are floats: the same instructions */
#define X_IADD X_ADD
#define X_IEQ X_EQ
#define X_INE X_NE
#define X_ILT X_LT
#define X_ULT X_LT
#define X_IGE X_GE
#define X_UGE X_GE
#define X_IMAX X_MAX
#define X_UMAX X_MAX
#define X_IMIN X_MIN
#define X_UMIN X_MIN
#define X_ITOF X_MOV
#define X_UTOF X_MOV
#define X_FTOI X_ROUND_Z
#define X_FTOU X_ROUND_Z

enum {
    T_TEMP, T_INPUT, T_OUTPUT, T_IMM, T_SAMPLER, T_CONST, T_COLOR,
    T_ODEPTH, T_MISC, T_ADDR, T_CONSTINT, T_NULL
};

enum { M_NONE = 0, M_NEG = 1, M_ABS = 2, M_ABSNEG = 3 };

/* GLSL.std.450 */
enum {
    G_Round = 1, G_RoundEven = 2, G_Trunc = 3, G_FAbs = 4, G_SAbs = 5,
    G_FSign = 6, G_SSign = 7,
    G_Floor = 8, G_Ceil = 9, G_Fract = 10, G_Sin = 13, G_Cos = 14,
    G_Pow = 26, G_Exp = 27, G_Log = 28, G_Exp2 = 29, G_Log2 = 30,
    G_Sqrt = 31, G_InverseSqrt = 32, G_FMin = 37, G_UMin = 38,
    G_SMin = 39, G_FMax = 40, G_UMax = 41, G_SMax = 42, G_FClamp = 43,
    G_UClamp = 44, G_SClamp = 45, G_FMix = 46, G_Step = 48, G_Fma = 50,
    G_PackUnorm4x8 = 55, G_UnpackUnorm4x8 = 64,
    G_Length = 66, G_Distance = 67, G_Cross = 68, G_Normalize = 69,
    G_Reflect = 71
};

/* Direct3D 9 instructions (D3DSIO_*) */
enum {
    D_MOV = 1, D_ADD = 2, D_MAD = 4, D_MUL = 5, D_RCP = 6, D_RSQ = 7,
    D_DP3 = 8, D_DP4 = 9, D_MIN = 10, D_MAX = 11, D_SLT = 12, D_SGE = 13,
    D_EXP = 14, D_LOG = 15, D_LRP = 18, D_FRC = 19, D_DCL = 31,
    D_SINCOS = 37, D_REP = 38, D_ENDREP = 39, D_IFC = 41, D_ELSE = 42,
    D_ENDIF = 43, D_BREAK = 44, D_MOVA = 46, D_DEFI = 48, D_TEXKILL = 65,
    D_TEX = 66, D_DEF = 81, D_CMP = 88, D_DP2ADD = 90, D_DSX = 91,
    D_DSY = 92, D_TEXLDL = 95
};
/* comparisons of ifc */
enum { C_EQ = 2, C_NE = 5 };
/* register types (D3DSPR_*) by T_ */
static const uint8_t reg_type[] = {
    0 /* r */, 1 /* v */, 6 /* o */, 2, 10 /* s */, 2 /* c */,
    8 /* oC */, 9 /* oDepth */, 17 /* vPos, vFace */, 3 /* a */,
    7 /* i */, 0
};

#define MAX_TEMPS 32
#define MAX_LITS 96
#define MAX_IF_DEPTH 24
#define MAX_LOOP_DEPTH 4
#define REG_HALFPIXEL 0x7ff /* until the constants are counted */

/* --- Module model ----------------------------------------------------- */

enum {
    K_NONE, K_TYPE, K_CONST, K_VAR, K_VALUE, K_BLOCK, K_FUNC, K_PTR,
    K_SAMPLER, K_EXT
};

enum {
    TY_VOID, TY_BOOL, TY_INT, TY_UINT, TY_FLOAT, TY_VEC, TY_MAT, TY_ARRAY,
    TY_STRUCT, TY_PTR, TY_IMAGE, TY_SAMPLED, TY_FN
};

enum {
    RS_TEMP, RS_INPUT, RS_CB, RS_SAMPLER, RS_ONE, RS_FRAGCOORD, RS_FACE,
    RS_NONE
};

typedef struct Ref {
    uint8_t space;
    uint8_t has_comp, comp;
    uint8_t out_var; /* 1 + its place among the outputs, or 0 */
    uint32_t type;   /* pointee */
    uint32_t base;   /* temp, input register, first constant, binding */
    uint32_t off;    /* registers (temps, inputs) or bytes (constants) */
    int dyn;         /* temp whose .x adds to the register, or -1 */
    uint32_t dyn_max; /* the most it adds */
    int dcomp;       /* temp whose .x selects the component, or -1 */
} Ref;

typedef struct Id {
    uint8_t kind, tkind, ncomp, base, storage, dim, flat, nopersp;
    uint8_t is_block, mat_done;
    uint32_t type;       /* value/const/var/ptr: its type id */
    uint32_t elem;       /* vector/matrix/array/pointer/sampled: element */
    uint32_t count;      /* matrix columns, array length, struct members */
    uint32_t regs;       /* type: registers of a value */
    const uint32_t *def; /* defining instruction */
    int location, binding, builtin, stride;
    int reg;             /* value/const: first temp; func: label */
    int ref;             /* var/ptr: index into refs */
    int blk;             /* block: index into blocks */
    int retreg;          /* func: temp of the return value */
    uint8_t known;       /* value: the bits a constant's cast gave it */
    uint32_t bits;
} Id;

typedef struct MemberDec {
    uint32_t type, member;
    int offset, builtin, mstride;
} MemberDec;

typedef struct Block {
    uint32_t label;
    const uint32_t *first, *term;
    uint32_t merge, cont; /* selection/loop merge, 0: none */
    uint8_t is_loop;
} Block;

typedef struct OutVar {
    uint32_t var;
    int reg;       /* shadow temp */
    int out;       /* output register */
    uint8_t direct; /* stored once and whole: straight to the register */
    uint8_t done;
} OutVar;

typedef struct Loop {
    uint32_t header, merge, cont;
    int skip;        /* temp set by a continue */
    unsigned skips;
} Loop;

/* a function being emitted: the entry point, or a call expanded in it */
typedef struct Frame {
    uint32_t func;
    unsigned loop_base; /* loops open when its body starts */
    unsigned if_base;
    int flag;           /* temp set by a return before the end */
    unsigned rets;
} Frame;

typedef struct Arg {
    uint8_t type, mod, rel;
    uint8_t swz[4];
    uint16_t num;
} Arg;

typedef struct Insn {
    uint8_t op, ctl, ns, dtype, mask, dead;
    uint16_t dnum;
    Arg s[3];
} Insn;

typedef struct Ctx {
    const uint32_t *w, *end;
    uint32_t bound;
    Id *ids;
    MemberDec *mdec;
    size_t n_mdec;
    Ref *refs;
    size_t n_refs, cap_refs;
    Block *blocks;
    size_t n_blocks;
    Insn *code;
    size_t n_code, cap_code;
    unsigned n_temps, n_labels;
    uint32_t model, entry;
    int stage;           /* 0 pixel, 1 vertex */
    uint32_t gs_in_prim, gs_out_topo, gs_max_verts, gs_in_verts;
    OutVar outs[40];
    unsigned n_outs;
    Loop loops[16];
    unsigned n_loops;
    Frame frames[8];
    unsigned n_frames;
    unsigned if_depth, max_if, loop_depth, max_loop;
    /* registers */
    struct {
        uint8_t usage, index;
    } in[16], out_sem[16];
    unsigned n_in, n_out;
    uint8_t use_vpos, use_vface, use_addr, use_hp;
    uint32_t cb_var, cb_type;
    uint8_t *cb_used;
    float lit[MAX_LITS][4];
    uint8_t lit_n[MAX_LITS];
    unsigned n_lit;
    int failed;
    SpvSm3Result *out;
} Ctx;

static void SPV_PRINTF(2, 3) fail(Ctx *c, const char *fmt, ...)
{
    va_list ap;

    if (c->failed) {
        return;
    }
    c->failed = 1;
    /* formats here are short and take numbers only */
    va_start(ap, fmt);
    vsprintf(c->out->error, fmt, ap);
    va_end(ap);
}

static Id *id(Ctx *c, uint32_t n)
{
    if (n >= c->bound) {
        fail(c, "id %u out of range", (unsigned)n);
        return &c->ids[0];
    }
    return &c->ids[n];
}

static Id *type_of(Ctx *c, uint32_t value)
{
    return id(c, id(c, value)->type);
}

static MemberDec *mdec(Ctx *c, uint32_t type, uint32_t member, int make)
{
    size_t i;

    for (i = 0; i < c->n_mdec; i++) {
        if (c->mdec[i].type == type && c->mdec[i].member == member) {
            return &c->mdec[i];
        }
    }
    if (!make) {
        return NULL;
    }
    c->mdec[c->n_mdec].type = type;
    c->mdec[c->n_mdec].member = member;
    c->mdec[c->n_mdec].offset = -1;
    c->mdec[c->n_mdec].builtin = -1;
    c->mdec[c->n_mdec].mstride = 16;
    return &c->mdec[c->n_mdec++];
}

static int new_ref(Ctx *c, const Ref *r)
{
    if (c->n_refs == c->cap_refs) {
        size_t cap = c->cap_refs ? c->cap_refs * 2 : 256;
        Ref *p = (Ref *)realloc(c->refs, cap * sizeof(Ref));

        if (!p) {
            fail(c, "out of memory");
            return 0;
        }
        c->refs = p;
        c->cap_refs = cap;
    }
    c->refs[c->n_refs] = *r;
    return (int)c->n_refs++;
}

static unsigned new_temps(Ctx *c, unsigned n)
{
    unsigned r = c->n_temps;

    c->n_temps += n ? n : 1;
    return r;
}
/* An operand before it is placed against a destination: comp[i] is the
 * source component (or imm[i] the value) of logical component i. */
typedef struct Op {
    uint8_t type, mod, n;  /* n: logical components */
    uint8_t fixed;         /* positions are the logical order */
    uint8_t one;           /* single component, select mode */
    uint8_t nocomp;        /* no component selection at all */
    uint8_t ndim;
    uint8_t comp[4];
    uint32_t imm[4];
    uint32_t idx[2];
    int rel[2];            /* temp whose .x is added to idx[i], or -1 */
} Op;

static Op op_reg(unsigned type, unsigned reg, unsigned n)
{
    Op o;
    unsigned i;

    memset(&o, 0, sizeof(o));
    o.type = (uint8_t)type;
    o.n = (uint8_t)n;
    o.ndim = 1;
    o.idx[0] = reg;
    o.rel[0] = o.rel[1] = -1;
    for (i = 0; i < 4; i++) {
        o.comp[i] = (uint8_t)(i < n ? i : (n ? n - 1 : 0));
    }
    return o;
}

static Op op_temp(unsigned reg, unsigned n)
{
    return op_reg(T_TEMP, reg, n);
}

static Op op_imm4(uint32_t a, uint32_t b, uint32_t d, uint32_t e)
{
    Op o = op_reg(T_IMM, 0, 4);

    o.ndim = 0;
    o.imm[0] = a;
    o.imm[1] = b;
    o.imm[2] = d;
    o.imm[3] = e;
    return o;
}

static Op op_imm(uint32_t v)
{
    Op o = op_imm4(v, v, v, v);

    o.n = 1;
    return o;
}

static Op op_immf(float f)
{
    uint32_t v;

    memcpy(&v, &f, 4);
    return op_imm(v);
}

/* component k of o as a scalar */
static Op op_comp(Op o, unsigned k)
{
    unsigned i;
    uint8_t s = o.comp[k & 3];
    uint32_t v = o.imm[k & 3];

    for (i = 0; i < 4; i++) {
        o.comp[i] = s;
        o.imm[i] = v;
    }
    o.n = 1;
    return o;
}

static Op op_swz(Op o, unsigned a, unsigned b, unsigned d, unsigned e,
                 unsigned n)
{
    Op r = o;

    r.comp[0] = o.comp[a];
    r.comp[1] = o.comp[b];
    r.comp[2] = o.comp[d];
    r.comp[3] = o.comp[e];
    r.imm[0] = o.imm[a];
    r.imm[1] = o.imm[b];
    r.imm[2] = o.imm[d];
    r.imm[3] = o.imm[e];
    r.n = (uint8_t)n;
    return r;
}

static Op op_mod(Op o, unsigned mod)
{
    static const uint8_t neg[4] = { M_NEG, M_NONE, M_ABSNEG, M_ABS };

    if (mod == M_ABS) {
        if (o.type == T_IMM) {
            unsigned i;

            for (i = 0; i < 4; i++) {
                o.imm[i] &= 0x7fffffffu;
            }
            return o;
        }
        o.mod = M_ABS;
        return o;
    }
    if (o.type == T_IMM) {
        unsigned i;

        for (i = 0; i < 4; i++) {
            o.imm[i] ^= 0x80000000u;
        }
        return o;
    }
    o.mod = neg[o.mod & 3];
    return o;
}

static Op op_fixed(Op o)
{
    o.fixed = 1;
    return o;
}

static Op op_one(Op o)
{
    return op_comp(o, 0);
}

/* the scalar of o that feeds the destination's component first + k */
static Op pick(const Op *o, unsigned first, unsigned k)
{
    unsigned l = o->fixed ? first + k : k;

    return op_comp(*o, l > 3 ? 3 : l);
}

static Op scratch(Ctx *c)
{
    return op_temp(new_temps(c, 1), 4);
}

/* --- Instructions as they are first written ---------------------------- */

static Insn *ir(Ctx *c, unsigned op, unsigned ctl)
{
    static Insn none;
    Insn *i;

    if (c->n_code == c->cap_code) {
        size_t nc = c->cap_code ? c->cap_code * 2 : 1024;
        Insn *p = (Insn *)realloc(c->code, nc * sizeof(Insn));

        if (!p) {
            fail(c, "out of memory");
            return &none;
        }
        c->code = p;
        c->cap_code = nc;
    }
    i = &c->code[c->n_code++];
    memset(i, 0, sizeof(*i));
    i->op = (uint8_t)op;
    i->ctl = (uint8_t)ctl;
    i->dtype = T_NULL;
    return i;
}

/* a constant register holding the values, and where each is in it */
static Arg lit_arg(Ctx *c, const uint32_t v[4])
{
    Arg a;
    unsigned r, i, j, best = MAX_LITS, best_miss = 5;

    memset(&a, 0, sizeof(a));
    a.type = T_CONST;
    for (r = 0; r < c->n_lit; r++) {
        unsigned miss = 0;

        for (i = 0; i < 4; i++) {
            int found = 0;

            for (j = 0; j < c->lit_n[r]; j++) {
                uint32_t b;

                memcpy(&b, &c->lit[r][j], 4);
                found |= b == v[i];
            }
            for (j = 0; j < i; j++) {
                found |= v[j] == v[i];
            }
            miss += !found;
        }
        if (miss + c->lit_n[r] <= 4 && miss < best_miss) {
            best = r;
            best_miss = miss;
        }
    }
    if (best == MAX_LITS) {
        if (c->n_lit == MAX_LITS) {
            fail(c, "too many literal constants");
            return a;
        }
        best = c->n_lit++;
        c->lit_n[best] = 0;
    }
    for (i = 0; i < 4; i++) {
        for (j = 0; j < c->lit_n[best]; j++) {
            uint32_t b;

            memcpy(&b, &c->lit[best][j], 4);
            if (b == v[i]) {
                break;
            }
        }
        if (j == c->lit_n[best]) {
            memcpy(&c->lit[best][j], &v[i], 4);
            c->lit_n[best]++;
        }
        a.swz[i] = (uint8_t)j;
    }
    a.num = (uint16_t)best; /* from the first literal: placed at the end */
    a.rel = 2;              /* marks a literal until then */
    return a;
}

/* first/count: the destination's components this source feeds. npos: the
 * instruction reads that many of a fixed source's components where they
 * are, whatever it writes (a dot product's, a texture's coordinates). */
static Arg arg(Ctx *c, const Op *o, unsigned first, unsigned count,
               unsigned npos)
{
    Arg a;
    uint32_t v[4];
    unsigned i;

    memset(&a, 0, sizeof(a));
    for (i = 0; i < 4; i++) {
        unsigned at = i < first ? first
                    : i >= first + count ? first + count - 1 : i;
        unsigned l = !o->fixed ? at - first
                   : !npos ? at : i < npos ? i : npos - 1;

        if (l > 3) {
            l = 3;
        }
        a.swz[i] = o->comp[l];
        v[i] = o->imm[l];
    }
    if (o->type == T_IMM) {
        return lit_arg(c, v);
    }
    a.type = o->type;
    a.mod = o->mod;
    a.num = (uint16_t)o->idx[0];
    a.rel = o->rel[0] >= 0 ? 1 : 0;
    if (o->type == T_SAMPLER) {
        for (i = 0; i < 4; i++) {
            a.swz[i] = (uint8_t)i;
        }
    }
    return a;
}

/* one instruction: dst[first..first+count) from the sources as they are */
static void e(Ctx *c, unsigned op, unsigned ctl, const Op *d, unsigned first,
              unsigned count, int ns, const Op *s)
{
    Insn *i = ir(c, op, ctl);
    unsigned npos = op == D_DP3 ? 3 : op == D_DP4 || op == D_TEX ||
                    op == D_TEXLDL ? 4 : op == D_DP2ADD ? 2 : 0;
    int k;

    if (d) {
        i->dtype = d->type;
        i->dnum = (uint16_t)d->idx[0];
        i->mask = (uint8_t)(((1u << count) - 1) << first);
    }
    i->ns = (uint8_t)ns;
    for (k = 0; k < ns; k++) {
        i->s[k] = arg(c, &s[k], first, count, npos);
    }
}

static void e2(Ctx *c, unsigned op, const Op *d, unsigned first,
               unsigned count, Op a, Op b)
{
    Op s[2];

    s[0] = a;
    s[1] = b;
    e(c, op, 0, d, first, count, 2, s);
}

static void e3(Ctx *c, unsigned op, const Op *d, unsigned first,
               unsigned count, Op a, Op b, Op x)
{
    Op s[3];

    s[0] = a;
    s[1] = b;
    s[2] = x;
    e(c, op, 0, d, first, count, 3, s);
}

static int imm_scalar(const Op *o, unsigned first, unsigned count, float *f)
{
    unsigned k;
    Op p;

    if (o->type != T_IMM) {
        return 0;
    }
    p = pick(o, first, 0);
    for (k = 1; k < count; k++) {
        Op q = pick(o, first, k);

        if (q.imm[0] != p.imm[0]) {
            return 0;
        }
    }
    memcpy(f, &p.imm[0], 4);
    return 1;
}

static int same_scalar(const Op *o, unsigned first, unsigned count)
{
    unsigned k;
    Op p = pick(o, first, 0);

    for (k = 1; k < count; k++) {
        Op q = pick(o, first, k);

        if (q.comp[0] != p.comp[0] || q.imm[0] != p.imm[0]) {
            return 0;
        }
    }
    return 1;
}

/* a scalar instruction a component at a time */
static void each(Ctx *c, unsigned op, const Op *d, unsigned first,
                 unsigned count, const Op *a)
{
    unsigned k;

    for (k = 0; k < count; k++) {
        Op p = pick(a, first, k);

        e(c, op, 0, d, first + k, 1, 1, &p);
    }
}

/* t = floor(a) */
static void floor_to(Ctx *c, const Op *d, unsigned first, unsigned count,
                     Op a)
{
    Op f = scratch(c);

    e(c, D_FRC, 0, &f, first, count, 1, &a);
    e2(c, D_ADD, d, first, count, a, op_mod(op_fixed(f), M_NEG));
}

static float pow2(int k)
{
    float f = 1.0f;

    for (; k > 0; k--) {
        f *= 2.0f;
    }
    for (; k < 0; k++) {
        f *= 0.5f;
    }
    return f;
}

static void flow(Ctx *c, int open)
{
    if (open > 0) {
        if (++c->if_depth > c->max_if) {
            c->max_if = c->if_depth;
        }
    } else if (open < 0 && c->if_depth) {
        c->if_depth--;
    }
}

/* opcode dst[first..first+count), up to three sources */
static void ins_x(Ctx *c, uint32_t opc, const Op *dst, const Op *dst2,
                  unsigned first, unsigned count, int ns, const Op *s)
{
    Op z = op_immf(0.0f), one = op_immf(1.0f);
    Op t, u;
    float f;
    unsigned k;

    (void)dst2;
    (void)ns;
    if (c->failed) {
        return;
    }
    switch (opc) {
    case X_MOV: e(c, D_MOV, 0, dst, first, count, 1, s); break;
    case X_INEG: {
        Op n = op_mod(s[0], M_NEG);

        e(c, D_MOV, 0, dst, first, count, 1, &n);
        break;
    }
    case X_ADD: e(c, D_ADD, 0, dst, first, count, 2, s); break;
    case X_MUL: e(c, D_MUL, 0, dst, first, count, 2, s); break;
    case X_MAD: e(c, D_MAD, 0, dst, first, count, 3, s); break;
    case X_MIN: e(c, D_MIN, 0, dst, first, count, 2, s); break;
    case X_MAX: e(c, D_MAX, 0, dst, first, count, 2, s); break;
    case X_FRC: e(c, D_FRC, 0, dst, first, count, 1, s); break;
    case X_DP3: e(c, D_DP3, 0, dst, first, count, 2, s); break;
    case X_DP4: e(c, D_DP4, 0, dst, first, count, 2, s); break;
    case X_DP2:
        if (c->stage == 0) {
            e3(c, D_DP2ADD, dst, first, count, s[0], s[1], z);
        } else {
            t = scratch(c);
            e(c, D_MUL, 0, &t, 0, 2, 2, s);
            e2(c, D_ADD, dst, first, count, op_comp(t, 0), op_comp(t, 1));
        }
        break;
    case X_DIV:
        if (imm_scalar(&s[1], first, count, &f) && f != 0.0f) {
            e2(c, D_MUL, dst, first, count, s[0], op_immf(1.0f / f));
            break;
        }
        t = scratch(c);
        if (same_scalar(&s[1], first, count)) {
            u = pick(&s[1], first, 0);
            e(c, D_RCP, 0, &t, 0, 1, 1, &u);
            e2(c, D_MUL, dst, first, count, s[0], op_comp(t, 0));
        } else {
            each(c, D_RCP, &t, first, count, &s[1]);
            e2(c, D_MUL, dst, first, count, s[0], op_fixed(t));
        }
        break;
    case X_RSQ:
        t = scratch(c);
        each(c, D_RSQ, &t, first, count, &s[0]);
        u = op_fixed(t);
        e(c, D_MOV, 0, dst, first, count, 1, &u);
        break;
    case X_SQRT:
        /* x rsq(x), with the rsq of no less than a small number: 0 for 0 */
        t = scratch(c);
        u = scratch(c);
        e2(c, D_MAX, &t, first, count, s[0], op_immf(1e-30f));
        t = op_fixed(t);
        each(c, D_RSQ, &u, first, count, &t);
        e2(c, D_MUL, dst, first, count, s[0], op_fixed(u));
        break;
    case X_EXP:
    case X_LOG:
        t = scratch(c);
        each(c, opc == X_EXP ? D_EXP : D_LOG, &t, first, count, &s[0]);
        u = op_fixed(t);
        e(c, D_MOV, 0, dst, first, count, 1, &u);
        break;
    case X_SIN:
    case X_COS:
        t = scratch(c);
        for (k = 0; k < count; k++) {
            Op p = pick(&s[0], first, k);

            e(c, D_SINCOS, 0, &t, 0, 2, 1, &p);
            p = op_comp(t, opc == X_SIN ? 1 : 0);
            e(c, D_MOV, 0, dst, first + k, 1, 1, &p);
        }
        break;
    case X_ROUND_NI:
        floor_to(c, dst, first, count, s[0]);
        break;
    case X_ROUND_PI:
        /* x + frac(-x) */
        t = scratch(c);
        u = op_mod(s[0], M_NEG);
        e(c, D_FRC, 0, &t, first, count, 1, &u);
        e2(c, D_ADD, dst, first, count, s[0], op_fixed(t));
        break;
    case X_ROUND_NE:
        t = scratch(c);
        e2(c, D_ADD, &t, first, count, s[0], op_immf(0.5f));
        floor_to(c, dst, first, count, op_fixed(t));
        break;
    case X_ROUND_Z:
        /* floor of the magnitude, with the sign again */
        t = scratch(c);
        floor_to(c, &t, first, count, op_mod(s[0], M_ABS));
        if (c->stage == 0) {
            e3(c, D_CMP, dst, first, count, s[0], op_fixed(t),
               op_mod(op_fixed(t), M_NEG));
        } else {
            u = scratch(c);
            e2(c, D_SLT, &u, first, count, s[0], z);
            e3(c, D_MAD, &u, first, count, op_fixed(u), op_immf(-2.0f), one);
            e2(c, D_MUL, dst, first, count, op_fixed(t), op_fixed(u));
        }
        break;
    case X_LT:
    case X_GE:
    case X_EQ:
    case X_NE:
        if (c->stage == 1) {
            if (opc == X_LT || opc == X_GE) {
                e(c, opc == X_LT ? D_SLT : D_SGE, 0, dst, first, count, 2, s);
            } else {
                unsigned op = opc == X_EQ ? D_SGE : D_SLT;

                t = scratch(c);
                u = scratch(c);
                e2(c, op, &t, first, count, s[0], s[1]);
                e2(c, op, &u, first, count, s[1], s[0]);
                e2(c, opc == X_EQ ? D_MUL : D_ADD, dst, first, count,
                   op_fixed(t), op_fixed(u));
            }
        } else {
            /* the difference's sign; against zero, the value's own */
            if (imm_scalar(&s[1], first, count, &f) && f == 0.0f) {
                u = s[0];
            } else if (imm_scalar(&s[0], first, count, &f) && f == 0.0f) {
                u = op_mod(s[1], M_NEG);
            } else {
                t = scratch(c);
                e2(c, D_ADD, &t, first, count, s[0], op_mod(s[1], M_NEG));
                u = op_fixed(t);
            }
            if (opc == X_EQ || opc == X_NE) {
                u = op_mod(op_mod(u, M_ABS), M_NEG);
            }
            if (opc == X_LT || opc == X_NE) {
                e3(c, D_CMP, dst, first, count, u, z, one);
            } else {
                e3(c, D_CMP, dst, first, count, u, one, z);
            }
        }
        break;
    case X_LAND: e(c, D_MUL, 0, dst, first, count, 2, s); break;
    case X_LOR: e(c, D_MAX, 0, dst, first, count, 2, s); break;
    case X_LNOT:
        e2(c, D_ADD, dst, first, count, one, op_mod(s[0], M_NEG));
        break;
    case X_MOVC:
        if (c->stage == 0) {
            e3(c, D_CMP, dst, first, count, op_mod(s[0], M_NEG), s[2], s[1]);
        } else {
            /* (a selection until expand_selections: never a lerp) */
            e(c, D_LRP, 0, dst, first, count, 3, s);
        }
        break;
    case X_BAND:
    case X_UBFE: {
        /* the bits a mask of consecutive ones keeps: lo of them dropped,
         * n kept, and for a mask put back where they were */
        unsigned lo = 0, n = 0;
        float fm, fo, fn;

        if (opc == X_UBFE) {
            if (!imm_scalar(&s[0], first, count, &fn) ||
                !imm_scalar(&s[1], first, count, &fo)) {
                fail(c, "bit field that is not a constant");
                break;
            }
            lo = (unsigned)fo;
            n = (unsigned)fn;
            s += 2;
        } else {
            uint32_t m;

            if (!imm_scalar(&s[1], first, count, &fm)) {
                if (imm_scalar(&s[0], first, count, &fm)) {
                    s++;
                } else {
                    fail(c, "bitwise and of two variables");
                    break;
                }
            }
            m = (uint32_t)fm;
            while (m && !(m & 1)) {
                m >>= 1;
                lo++;
            }
            while (m & 1) {
                m >>= 1;
                n++;
            }
            if (m || !n) {
                fail(c, "bitwise and with a mask of scattered bits");
                break;
            }
        }
        if (lo + n > 24) {
            fail(c, "bits above a float's 24");
            break;
        }
        t = scratch(c);
        u = s[0];
        if (lo) {
            e2(c, D_MUL, &t, first, count, u, op_immf(pow2(-(int)lo)));
            floor_to(c, &t, first, count, op_fixed(t));
            u = op_fixed(t);
        }
        e2(c, D_MUL, &t, first, count, u, op_immf(pow2(-(int)n)));
        u = op_fixed(t);
        e(c, D_FRC, 0, &t, first, count, 1, &u);
        e2(c, D_MUL, dst, first, count, op_fixed(t),
           op_immf(pow2((int)(opc == X_BAND ? n + lo : n))));
        break;
    }
    case X_BOR:
        /* of bits that do not meet (fields packed side by side), or to
         * ask whether both are zero: the sum */
        e(c, D_ADD, 0, dst, first, count, 2, s);
        break;
    case X_SHR:
    case X_SHL:
        t = scratch(c);
        if (imm_scalar(&s[1], first, count, &f)) {
            u = op_immf(pow2(opc == X_SHR ? -(int)f : (int)f));
        } else {
            Op n = opc == X_SHR ? op_mod(s[1], M_NEG) : s[1];

            u = scratch(c);
            each(c, D_EXP, &u, first, count, &n);
            u = op_fixed(u);
        }
        if (opc == X_SHL) {
            e2(c, D_MUL, dst, first, count, s[0], u);
        } else {
            e2(c, D_MUL, &t, first, count, s[0], u);
            floor_to(c, dst, first, count, op_fixed(t));
        }
        break;
    case X_UDIV:
    case X_UMOD: {
        Op q = scratch(c);
        Op sub[2];

        sub[0] = s[0];
        sub[1] = s[1];
        ins_x(c, X_DIV, &q, NULL, first, count, 2, sub);
        floor_to(c, opc == X_UDIV ? dst : &q, first, count, op_fixed(q));
        if (opc == X_UMOD) {
            e3(c, D_MAD, dst, first, count, op_mod(op_fixed(q), M_NEG), s[1],
               s[0]);
        }
        break;
    }
    case X_DERIV_RTX: e(c, D_DSX, 0, dst, first, count, 1, s); break;
    case X_DERIV_RTY: e(c, D_DSY, 0, dst, first, count, 1, s); break;
    default:
        fail(c, "operation %u has no shader model 3 form", (unsigned)opc);
    }
}

static void ins(Ctx *c, uint32_t opc, Op dst, unsigned first,
                unsigned count, int ns, Op a, Op b, Op d)
{
    Op s[3];

    s[0] = a;
    s[1] = b;
    s[2] = d;
    ins_x(c, opc, &dst, NULL, first, count, ns, s);
}

#define INS1(opc, dst, n, a) ins(c, opc, dst, 0, n, 1, a, a, a)
#define INS2(opc, dst, n, a, b) ins(c, opc, dst, 0, n, 2, a, b, b)
#define INS3(opc, dst, n, a, b, d) ins(c, opc, dst, 0, n, 3, a, b, d)

static void ins0(Ctx *c, uint32_t opc)
{
    if (c->failed) {
        return;
    }
    switch (opc) {
    case X_ELSE: ir(c, D_ELSE, 0); break;
    case X_ENDIF:
        ir(c, D_ENDIF, 0);
        flow(c, -1);
        break;
    case X_LOOP: {
        Insn *i = ir(c, D_REP, 0);

        i->ns = 1;
        i->s[0].type = T_CONSTINT;
        i->s[0].swz[1] = 1;
        i->s[0].swz[2] = 2;
        i->s[0].swz[3] = 3;
        if (++c->loop_depth > c->max_loop) {
            c->max_loop = c->loop_depth;
        }
        break;
    }
    case X_ENDLOOP:
        ir(c, D_ENDREP, 0);
        c->loop_depth--;
        break;
    case X_BREAK: ir(c, D_BREAK, 0); break;
    case X_DISCARD: {
        Op t = scratch(c), m = op_immf(-1.0f);
        Insn *i;

        e(c, D_MOV, 0, &t, 0, 4, 1, &m);
        i = ir(c, D_TEXKILL, 0);
        i->ns = 1;
        i->s[0] = arg(c, &t, 0, 4, 0);
        break;
    }
    default:
        fail(c, "operation %u has no shader model 3 form", (unsigned)opc);
    }
}

/* if on a scalar: nz selects the nonzero test */
static void ins_test(Ctx *c, uint32_t opc, Op cond, int nz)
{
    Op s[2];

    (void)opc;
    s[0] = op_one(cond);
    s[1] = op_immf(0.0f);
    e(c, D_IFC, nz ? C_NE : C_EQ, NULL, 0, 1, 2, s);
    flow(c, 1);
}

/* --- Types and constants ------------------------------------------------ */

static unsigned ty_ncomp(Ctx *c, uint32_t t)
{
    Id *ty = id(c, t);

    return ty->tkind == TY_VEC ? ty->ncomp : 1;
}

/* float 3, int 2, uint 1: the signature's component type */
static unsigned ty_ctype(Ctx *c, uint32_t t)
{
    Id *ty = id(c, t);

    while (ty->tkind == TY_VEC || ty->tkind == TY_MAT ||
           ty->tkind == TY_ARRAY) {
        ty = id(c, ty->elem);
    }
    return ty->tkind == TY_FLOAT ? 3 : ty->tkind == TY_INT ? 2 : 1;
}

/* the type register k of a value of type t holds */
static uint32_t ty_reg_type(Ctx *c, uint32_t t, unsigned k)
{
    Id *ty = id(c, t);
    unsigned i;

    switch (ty->tkind) {
    case TY_MAT:
        return ty->elem;
    case TY_ARRAY: {
        unsigned er = id(c, ty->elem)->regs;

        return ty_reg_type(c, ty->elem, er ? k % er : 0);
    }
    case TY_STRUCT:
        for (i = 0; i < ty->count; i++) {
            unsigned mr = id(c, ty->def[2 + i])->regs;

            if (k < mr) {
                return ty_reg_type(c, ty->def[2 + i], k);
            }
            k -= mr;
        }
        return t;
    default:
        return t;
    }
}

static uint32_t ty_bytes(Ctx *c, uint32_t t)
{
    Id *ty = id(c, t);
    uint32_t i, m = 0;

    switch (ty->tkind) {
    case TY_VEC:
        return 4u * ty->ncomp;
    case TY_MAT:
        return 16u * ty->count;
    case TY_ARRAY:
        return ty->count * (uint32_t)(ty->stride > 0 ? ty->stride : 16);
    case TY_STRUCT:
        for (i = 0; i < ty->count; i++) {
            MemberDec *d = mdec(c, t, i, 0);
            uint32_t e = (d && d->offset >= 0 ? (uint32_t)d->offset : 0) +
                         ty_bytes(c, ty->def[2 + i]);

            if (e > m) {
                m = e;
            }
        }
        return m;
    default:
        return 4;
    }
}

/* the byte offset of register k within a value of type t in a buffer */
static uint32_t ty_reg_bytes(Ctx *c, uint32_t t, unsigned k)
{
    Id *ty = id(c, t);
    unsigned i;

    switch (ty->tkind) {
    case TY_MAT:
        return 16u * k;
    case TY_ARRAY: {
        unsigned er = id(c, ty->elem)->regs;

        if (!er) {
            return 0;
        }
        return (k / er) * (uint32_t)(ty->stride > 0 ? ty->stride : 16) +
               ty_reg_bytes(c, ty->elem, k % er);
    }
    case TY_STRUCT:
        for (i = 0; i < ty->count; i++) {
            unsigned mr = id(c, ty->def[2 + i])->regs;

            if (k < mr) {
                MemberDec *d = mdec(c, t, i, 0);

                return (d && d->offset >= 0 ? (uint32_t)d->offset : 0) +
                       ty_reg_bytes(c, ty->def[2 + i], k);
            }
            k -= mr;
        }
        return 0;
    default:
        return 0;
    }
}

static uint32_t const_u32(Ctx *c, uint32_t n)
{
    Id *k = id(c, n);

    if (k->kind != K_CONST) {
        fail(c, "id %u is not a constant", (unsigned)n);
        return 0;
    }
    switch (k->def[0] & 0xffff) {
    case SpvOpConstant:
        return k->def[3];
    case SpvOpConstantTrue:
        return 0xffffffffu;
    default:
        return 0;
    }
}


/* a scalar or vector constant as an immediate: floats, whatever it was */
static Op const_op(Ctx *c, uint32_t n)
{
    Id *k = id(c, n);
    Id *ty = id(c, k->type);
    Id *et = ty->tkind == TY_VEC ? id(c, ty->elem) : ty;
    unsigned cnt = ty->tkind == TY_VEC ? ty->ncomp : 1, i;
    Op o = op_imm(0);

    for (i = 0; i < 4; i++) {
        unsigned m = i < cnt ? i : cnt - 1;
        uint32_t raw = 0;
        float f;

        if (ty->tkind != TY_VEC) {
            raw = const_u32(c, n);
        } else if ((k->def[0] & 0xffff) == SpvOpConstantComposite) {
            raw = const_u32(c, k->def[3 + m]);
        }
        switch (et->tkind) {
        case TY_INT: f = (float)(int32_t)raw; break;
        case TY_UINT: f = (float)raw; break;
        case TY_BOOL: f = raw ? 1.0f : 0.0f; break;
        default: memcpy(&f, &raw, 4); break;
        }
        memcpy(&o.imm[i], &f, 4);
    }
    o.n = (uint8_t)cnt;
    return o;
}

/* register k of a value: an immediate for one-register constants */
static Op val_k(Ctx *c, uint32_t n, unsigned k)
{
    Id *v = id(c, n);
    Id *ty = id(c, v->type);

    if (v->kind == K_CONST && ty->regs <= 1 && ty->tkind != TY_ARRAY &&
        ty->tkind != TY_STRUCT) {
        return const_op(c, n);
    }
    if ((v->kind != K_VALUE && v->kind != K_CONST) || v->reg < 0) {
        fail(c, "id %u used before it has a value", (unsigned)n);
        return op_imm(0);
    }
    return op_temp((unsigned)v->reg + k,
                   ty_ncomp(c, ty_reg_type(c, v->type, k)));
}

static Op val(Ctx *c, uint32_t n)
{
    return val_k(c, n, 0);
}

/* gives a result its temporaries (a phi already has them) */
static Op def(Ctx *c, uint32_t type, uint32_t result)
{
    Id *v = id(c, result);

    if (v->kind != K_VALUE || v->reg < 0) {
        v->kind = K_VALUE;
        v->type = type;
        v->reg = (int)new_temps(c, id(c, type)->regs);
    }
    return op_temp((unsigned)v->reg, ty_ncomp(c, ty_reg_type(c, type, 0)));
}

static void copy_regs(Ctx *c, unsigned dst, uint32_t src_id, uint32_t type)
{
    unsigned k, regs = id(c, type)->regs;

    for (k = 0; k < regs; k++) {
        unsigned n = ty_ncomp(c, ty_reg_type(c, type, k));

        INS1(X_MOV, op_temp(dst + k, n), n, val_k(c, src_id, k));
    }
}

/* a composite constant into temporaries, once, at the start of main */
static void materialize_const(Ctx *c, uint32_t n)
{
    Id *k = id(c, n);
    Id *ty = id(c, k->type);
    unsigned r, i, at = 0;

    if (k->reg >= 0 || ty->regs == 0) {
        return;
    }
    r = new_temps(c, ty->regs);
    if ((k->def[0] & 0xffff) == SpvOpConstantComposite) {
        unsigned members = (k->def[0] >> 16) - 3;

        for (i = 0; i < members; i++) {
            uint32_t m = k->def[3 + i];
            uint32_t mt = id(c, m)->type;

            if (id(c, mt)->regs > 1 || id(c, mt)->tkind == TY_ARRAY ||
                id(c, mt)->tkind == TY_STRUCT) {
                materialize_const(c, m);
            }
            copy_regs(c, r + at, m, mt);
            at += id(c, mt)->regs;
        }
    } else {
        for (i = 0; i < ty->regs; i++) {
            INS1(X_MOV, op_temp(r + i, 4), 4, op_imm(0));
        }
    }
    k->reg = (int)r;
}

/* --- References: variables and access chains ---------------------------- */

/* register k of what r points at, as an operand */
static Op ref_op(Ctx *c, const Ref *r, unsigned k)
{
    unsigned n = ty_ncomp(c, ty_reg_type(c, r->type, k));
    Op o;

    if (r->has_comp || r->dcomp >= 0) {
        n = 4; /* the vector the component is taken from */
    }
    switch (r->space) {
    case RS_TEMP:
        o = op_temp(r->base + r->off + k, n);
        break;
    case RS_INPUT:
        o = op_reg(T_INPUT, r->base + r->off + k, n);
        break;
    case RS_CB: {
        uint32_t b = r->off + ty_reg_bytes(c, r->type, k);
        unsigned first = (b & 15) / 4, i;

        o = op_reg(T_CONST, r->base + b / 16, n);
        for (i = 0; i < 4; i++) {
            unsigned s = first + (i < n ? i : n - 1);

            o.comp[i] = (uint8_t)(s > 3 ? 3 : s);
        }
        break;
    }
    case RS_ONE:
        return op_immf(1.0f);
    default:
        fail(c, "reference cannot be read");
        return op_imm(0);
    }
    if (r->has_comp) {
        o = op_comp(o, r->comp);
    }
    return o;
}

static void load_ref(Ctx *c, const Ref *r, unsigned dst)
{
    unsigned k, regs = id(c, r->type)->regs;

    if (r->space == RS_FRAGCOORD) {
        /* vPos counts pixels; gl_FragCoord is at their centres */
        Op v = op_reg(T_MISC, 0, 2), d = op_temp(dst, 4);

        c->use_vpos = 1;
        e2(c, D_ADD, &d, 0, 2, v, op_immf(0.5f));
        v = op_imm4(0, 0, 0, 0x3f800000u);
        v.fixed = 1;
        e(c, D_MOV, 0, &d, 2, 2, 1, &v);
        return;
    }
    if (r->space == RS_FACE) {
        Op v = op_comp(op_reg(T_MISC, 1, 1), 0), d = op_temp(dst, 1);

        c->use_vface = 1;
        e3(c, D_CMP, &d, 0, 1, v, op_immf(1.0f), op_immf(0.0f));
        return;
    }
    if (r->dyn >= 0) {
        Op ix = op_temp((unsigned)r->dyn, 1);
        Ref at = *r;
        unsigned step = r->has_comp || r->dcomp >= 0 ? 1 : regs, off;

        at.dyn = -1;
        if (r->dcomp >= 0) {
            fail(c, "dynamic component of a dynamic element");
            return;
        }
        if (r->space == RS_CB && c->stage == 1) {
            /* c[a0.x + n] */
            Op a0 = op_reg(T_ADDR, 0, 1);
            uint32_t from = (r->off + ty_reg_bytes(c, r->type, 0)) / 16;
            uint32_t to = from + r->dyn_max + regs;

            /* every register the index can reach stays in its place */
            for (; from < to && from < c->out->cb_bytes / 16; from++) {
                c->cb_used[from] = 1;
            }
            c->use_addr = 1;
            e(c, D_MOVA, 0, &a0, 0, 1, 1, &ix);
            for (k = 0; k < (r->has_comp ? 1 : regs); k++) {
                unsigned n = r->has_comp ? 1
                           : ty_ncomp(c, ty_reg_type(c, r->type, k));
                Op s = ref_op(c, &at, k), d = op_temp(dst + k, n);

                s.rel[0] = 0;
                e(c, D_MOV, 0, &d, 0, n, 1, &s);
            }
            return;
        }
        /* no register is addressed by a value: the one that matches */
        for (off = 0; off <= r->dyn_max; off += step) {
            Op t = scratch(c);

            at.off = r->off + (r->space == RS_CB ? off * 16 : off);
            if (off) {
                INS2(X_EQ, t, 1, ix, op_immf((float)off));
            }
            for (k = 0; k < (r->has_comp ? 1 : regs); k++) {
                unsigned n = r->has_comp ? 1
                           : ty_ncomp(c, ty_reg_type(c, r->type, k));
                Op d = op_temp(dst + k, n);

                if (off) {
                    INS3(X_MOVC, d, n, op_comp(t, 0), ref_op(c, &at, k), d);
                } else {
                    INS1(X_MOV, d, n, ref_op(c, &at, k));
                }
            }
        }
        return;
    }
    if (r->dcomp >= 0) {
        /* component chosen at run time: the last index that matches */
        Op v = ref_op(c, r, 0), t = op_temp(new_temps(c, 1), 1);
        Op ix = op_temp((unsigned)r->dcomp, 1);

        INS1(X_MOV, op_temp(dst, 1), 1, op_comp(v, 0));
        for (k = 1; k < 4; k++) {
            INS2(X_EQ, t, 1, ix, op_immf((float)k));
            INS3(X_MOVC, op_temp(dst, 1), 1, t, op_comp(v, k),
                 op_temp(dst, 1));
        }
        return;
    }
    if (r->has_comp) {
        INS1(X_MOV, op_temp(dst, 1), 1, ref_op(c, r, 0));
        return;
    }
    for (k = 0; k < regs; k++) {
        unsigned n = ty_ncomp(c, ty_reg_type(c, r->type, k));

        INS1(X_MOV, op_temp(dst + k, n), n, ref_op(c, r, k));
    }
}

static void store_ref(Ctx *c, const Ref *r, uint32_t value)
{
    unsigned k, regs = id(c, r->type)->regs;
    Op d;

    if (r->space != RS_TEMP) {
        fail(c, "store to a read-only reference");
        return;
    }
    if (r->out_var && !r->has_comp && r->dyn < 0 && r->dcomp < 0 &&
        c->n_frames == 1 && !c->if_depth && !c->n_loops) {
        OutVar *o = &c->outs[r->out_var - 1];

        if (o->direct && !o->done) {
            unsigned n = ty_ncomp(c, r->type);

            d = op_reg(c->stage == 0 ? T_COLOR : T_OUTPUT, (unsigned)o->out,
                       4);
            INS1(X_MOV, d, n, val(c, value));
            if (n < 4) {
                ins(c, X_MOV, d, n, 4 - n, 1, op_imm(0), op_imm(0),
                    op_imm(0));
            }
            o->done = 1;
            return;
        }
    }
    if (r->dyn >= 0) {
        Op ix = op_temp((unsigned)r->dyn, 1);
        Ref at = *r;
        unsigned step = r->has_comp ? 1 : regs, off;

        at.dyn = -1;
        if (r->dcomp >= 0) {
            fail(c, "dynamic component of a dynamic element");
            return;
        }
        for (off = 0; off <= r->dyn_max; off += step) {
            Op t = scratch(c);

            at.off = r->off + off;
            at.has_comp = 0;
            INS2(X_EQ, t, 1, ix, op_immf((float)off));
            for (k = 0; k < (r->has_comp ? 1 : regs); k++) {
                unsigned n = ty_ncomp(c, ty_reg_type(c, r->type, k));

                d = ref_op(c, &at, k);
                if (r->has_comp) {
                    Op cur = op_comp(op_temp(d.idx[0], 4), r->comp);

                    ins(c, X_MOVC, op_temp(d.idx[0], 4), r->comp, 1, 3,
                        op_comp(t, 0), val(c, value), cur);
                } else {
                    INS3(X_MOVC, d, n, op_comp(t, 0), val_k(c, value, k),
                         d);
                }
            }
        }
        return;
    }
    if (r->dcomp >= 0) {
        Ref whole = *r;
        Op t = op_temp(new_temps(c, 1), 1);
        Op ix = op_temp((unsigned)r->dcomp, 1);

        whole.dcomp = -1;
        d = ref_op(c, &whole, 0);
        for (k = 0; k < 4; k++) {
            Op cur = op_comp(op_temp(d.idx[0], 4), k);

            INS2(X_EQ, t, 1, ix, op_immf((float)k));
            ins(c, X_MOVC, op_temp(d.idx[0], 4), k, 1, 3, t, val(c, value),
                cur);
        }
        return;
    }
    if (r->has_comp) {
        Ref whole = *r;

        whole.has_comp = 0;
        d = ref_op(c, &whole, 0);
        ins(c, X_MOV, op_temp(d.idx[0], 4), r->comp, 1, 1, val(c, value),
            op_imm(0), op_imm(0));
        return;
    }
    for (k = 0; k < regs; k++) {
        unsigned n = ty_ncomp(c, ty_reg_type(c, r->type, k));

        d = ref_op(c, r, k);
        INS1(X_MOV, d, n, val_k(c, value, k));
    }
}

/* r advanced by one index of an access chain */
static void ref_index(Ctx *c, Ref *r, uint32_t index_id)
{
    Id *ty = id(c, r->type);
    Id *ix = id(c, index_id);
    int is_const = ix->kind == K_CONST;
    uint32_t i = is_const ? const_u32(c, index_id) : 0, k, step;

    switch (ty->tkind) {
    case TY_STRUCT: {
        MemberDec *d = mdec(c, r->type, i, 0);

        if (!is_const || i >= ty->count) {
            fail(c, "struct index is not a constant");
            return;
        }
        if (r->space == RS_CB) {
            r->off += d && d->offset >= 0 ? (uint32_t)d->offset : 0;
        } else if (r->space == RS_INPUT) {
            fail(c, "unsupported input block member %u", (unsigned)i);
        } else {
            for (k = 0; k < i; k++) {
                r->off += id(c, ty->def[2 + k])->regs;
            }
        }
        r->type = ty->def[2 + i];
        return;
    }
    case TY_ARRAY:
    case TY_MAT:
        if (r->space == RS_CB) {
            step = ty->tkind == TY_MAT ? 16u
                 : (uint32_t)(ty->stride > 0 ? ty->stride : 16);
        } else {
            step = id(c, ty->elem)->regs;
        }
        if (is_const) {
            r->off += i * step;
        } else {
            unsigned t, scale = r->space == RS_CB ? step / 16 : step;
            Op dt;

            if (r->space != RS_CB && r->space != RS_TEMP) {
                fail(c, "dynamic index into an input");
                return;
            }
            if (r->space == RS_CB && (step & 15)) {
                fail(c, "dynamic index with stride %u", (unsigned)step);
                return;
            }
            t = new_temps(c, 1);
            dt = op_temp(t, 1);
            if (scale == 1) {
                INS1(X_MOV, dt, 1, val(c, index_id));
            } else {
                INS2(X_MUL, dt, 1, val(c, index_id),
                     op_immf((float)scale));
            }
            if (r->dyn >= 0) {
                INS2(X_ADD, dt, 1, dt, op_temp((unsigned)r->dyn, 1));
            } else {
                r->dyn_max = 0;
            }
            r->dyn_max += (ty->count ? ty->count - 1 : 0) * scale;
            r->dyn = (int)t;
        }
        r->type = ty->elem;
        return;
    case TY_VEC:
        if (!is_const) {
            if (r->space != RS_TEMP && r->space != RS_CB) {
                fail(c, "dynamic vector component of an input");
                return;
            }
            r->dcomp = ix->reg;
            r->type = ty->elem;
            return;
        }
        r->has_comp = 1;
        r->comp = (uint8_t)i;
        r->type = ty->elem;
        return;
    default:
        fail(c, "index into a scalar");
    }
}

/* --- Setup: one pass over the module ------------------------------------ */

/* TEXCOORD<l>, but the two colours the device shades flat as COLOR */
static void usage_of(int location, uint8_t *usage, uint8_t *index)
{
    if (location < 2) {
        *usage = 10;
        *index = (uint8_t)location;
    } else {
        *usage = 5;
        *index = (uint8_t)location;
    }
}

static void declare_input(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = id(c, v->type)->elem;

    if (v->builtin == SpvBuiltInFragCoord) {
        r->space = RS_FRAGCOORD;
        return;
    }
    if (v->builtin == SpvBuiltInFrontFacing) {
        r->space = RS_FACE;
        return;
    }
    if (v->builtin >= 0 || v->location < 0 || v->location > 15 ||
        id(c, vt)->regs != 1) {
        fail(c, "unsupported input (builtin %d, location %d)", v->builtin,
             v->location);
        return;
    }
    if (ty_ctype(c, vt) != 3) {
        fail(c, "integer input at location %d", v->location);
        return;
    }
    if (c->stage == 1) {
        /* the vertex declaration's TEXCOORD<location> */
        r->base = (uint32_t)v->location;
        c->out->input_mask |= 1u << v->location;
        return;
    }
    if (c->n_in == 10) {
        fail(c, "more than ten pixel shader inputs");
        return;
    }
    r->base = c->n_in;
    usage_of(v->location, &c->in[c->n_in].usage, &c->in[c->n_in].index);
    c->n_in++;
}

static void declare_output(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = id(c, v->type)->elem;
    Id *pt = id(c, vt);
    int builtin = v->builtin;

    r->space = RS_TEMP;
    r->base = new_temps(c, pt->regs);
    if (pt->tkind == TY_STRUCT) {
        unsigned i;

        for (i = 0; i < pt->count; i++) {
            MemberDec *d = mdec(c, vt, i, 0);

            if (d && d->builtin == SpvBuiltInPosition) {
                builtin = SpvBuiltInPosition;
            }
        }
    }
    if (c->n_outs < 40) {
        c->outs[c->n_outs].var = var;
        c->outs[c->n_outs].reg = (int)r->base;
        c->outs[c->n_outs].out = -1;
        if (builtin == SpvBuiltInPosition) {
            c->outs[c->n_outs].out = 0;
        } else if (builtin == SpvBuiltInFragDepth) {
            c->outs[c->n_outs].out = 0;
        } else if (builtin < 0 && v->location >= 0 && v->location <= 15 &&
                   pt->tkind != TY_STRUCT && pt->regs == 1) {
            if (c->stage == 0) {
                if (v->location) {
                    fail(c, "colour output %d", v->location);
                }
                c->outs[c->n_outs].out = 0;
            } else {
                if (c->n_out == 11) {
                    fail(c, "more than eleven vertex shader outputs");
                    return;
                }
                /* o0 is the position */
                c->outs[c->n_outs].out = (int)(1 + c->n_out);
                usage_of(v->location, &c->out_sem[c->n_out].usage,
                         &c->out_sem[c->n_out].index);
                c->n_out++;
            }
        } else if (builtin != SpvBuiltInPointSize &&
                   pt->tkind != TY_STRUCT) {
            fail(c, "unsupported output (builtin %d, location %d)", builtin,
                 v->location);
        }
        c->n_outs++;
        r->out_var = (uint8_t)c->n_outs;
    }
}

/* which words of the block are integers: the renderer writes them as
 * the floats the shader reads */
static void mark_ints(Ctx *c, uint32_t type, uint32_t at)
{
    Id *ty = id(c, type);
    uint32_t i;

    switch (ty->tkind) {
    case TY_INT:
    case TY_UINT:
    case TY_BOOL:
        if (at / 4 < c->out->cb_bytes / 4) {
            c->out->cb_int[at / 4] = ty->tkind == TY_INT ? 1 : 2;
        }
        break;
    case TY_VEC:
        for (i = 0; i < ty->ncomp; i++) {
            mark_ints(c, ty->elem, at + 4 * i);
        }
        break;
    case TY_MAT:
        break;
    case TY_ARRAY:
        for (i = 0; i < ty->count; i++) {
            mark_ints(c, ty->elem,
                      at + i * (uint32_t)(ty->stride > 0 ? ty->stride : 16));
        }
        break;
    case TY_STRUCT:
        for (i = 0; i < ty->count; i++) {
            MemberDec *d = mdec(c, type, i, 0);

            mark_ints(c, ty->def[2 + i],
                      at + (d && d->offset >= 0 ? (uint32_t)d->offset : 0));
        }
        break;
    default:
        break;
    }
}

static void declare_uniform(Ctx *c, uint32_t var, Ref *r, int push)
{
    Id *v = id(c, var);
    uint32_t vt = id(c, v->type)->elem;
    Id *pt = id(c, vt);

    if (pt->tkind == TY_SAMPLED || pt->tkind == TY_IMAGE) {
        Id *img = pt->tkind == TY_SAMPLED ? id(c, pt->elem) : pt;
        unsigned dim;

        if (c->stage != 0 || v->binding < 0 ||
            v->binding >= SPV_SM3_MAX_TEX) {
            fail(c, "sampler binding %d", v->binding);
            return;
        }
        switch (img->dim) {
        case SpvDim2D: dim = 2; break;
        case SpvDimCube: dim = 3; break;
        case SpvDim3D: dim = 4; break;
        default:
            fail(c, "image dimension %u", (unsigned)img->dim);
            return;
        }
        r->space = RS_SAMPLER;
        r->base = (uint32_t)v->binding;
        c->out->tex_mask |= 1u << v->binding;
        c->out->tex_dim[v->binding] = (uint8_t)dim;
        return;
    }
    if (pt->tkind != TY_STRUCT || push || c->cb_var) {
        fail(c, "uniform that is neither the stage's block nor a sampler");
        return;
    }
    r->space = RS_CB;
    r->base = 0;
    c->cb_var = var;
    c->cb_type = vt;
    c->out->cb_bytes = (ty_bytes(c, vt) + 15) & ~15u;
    c->out->cb_int = (uint8_t *)calloc(c->out->cb_bytes / 4 + 1, 1);
    c->out->cb_map = (uint16_t *)calloc(c->out->cb_bytes / 16 + 1, 2);
    c->cb_used = (uint8_t *)calloc(c->out->cb_bytes / 16 + 1, 1);
    if (!c->out->cb_int || !c->out->cb_map || !c->cb_used) {
        fail(c, "out of memory");
        return;
    }
    mark_ints(c, vt, 0);
}

static void declare_var(Ctx *c, const uint32_t *w)
{
    Id *v = id(c, w[2]);
    uint32_t vt = id(c, w[1])->elem;
    Ref r;

    memset(&r, 0, sizeof(r));
    r.dyn = -1;
    r.dcomp = -1;
    r.type = vt;
    v->kind = K_VAR;
    v->type = w[1];
    v->def = w;
    switch (w[3]) {
    case SpvStorageClassInput:
        r.space = RS_INPUT;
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
        r.space = RS_TEMP;
        r.base = new_temps(c, id(c, vt)->regs);
        break;
    default:
        fail(c, "storage class %u", (unsigned)w[3]);
        return;
    }
    v->ref = new_ref(c, &r);
}

static void init_var(Ctx *c, const uint32_t *w)
{
    if ((w[0] >> 16) > 4) {
        Ref r = c->refs[id(c, w[2])->ref];

        store_ref(c, &r, w[4]);
    }
}

static void parse_type(Ctx *c, const uint32_t *w, unsigned opc)
{
    Id *t = id(c, w[1]);
    unsigned i;

    t->kind = K_TYPE;
    t->def = w;
    t->ncomp = 1;
    switch (opc) {
    case SpvOpTypeVoid: t->tkind = TY_VOID; break;
    case SpvOpTypeBool: t->tkind = TY_BOOL; t->regs = 1; break;
    case SpvOpTypeInt:
        t->tkind = w[3] ? TY_INT : TY_UINT;
        t->regs = 1;
        break;
    case SpvOpTypeFloat: t->tkind = TY_FLOAT; t->regs = 1; break;
    case SpvOpTypeVector:
        t->tkind = TY_VEC;
        t->elem = w[2];
        t->ncomp = (uint8_t)w[3];
        t->regs = 1;
        break;
    case SpvOpTypeMatrix:
        t->tkind = TY_MAT;
        t->elem = w[2];
        t->count = w[3];
        t->regs = w[3];
        break;
    case SpvOpTypeArray:
        t->tkind = TY_ARRAY;
        t->elem = w[2];
        t->count = const_u32(c, w[3]);
        t->regs = t->count * id(c, w[2])->regs;
        break;
    case SpvOpTypeRuntimeArray:
        /* a geometry input left unsized: one element a vertex */
        t->tkind = TY_ARRAY;
        t->elem = w[2];
        t->count = c->gs_in_verts;
        t->regs = t->count * id(c, w[2])->regs;
        break;
    case SpvOpTypeStruct:
        t->tkind = TY_STRUCT;
        t->count = (w[0] >> 16) - 2;
        for (i = 0; i < t->count; i++) {
            t->regs += id(c, w[2 + i])->regs;
        }
        break;
    case SpvOpTypePointer:
        t->tkind = TY_PTR;
        t->storage = (uint8_t)w[2];
        t->elem = w[3];
        break;
    case SpvOpTypeImage:
        t->tkind = TY_IMAGE;
        t->elem = w[2];
        t->dim = (uint8_t)w[3];
        break;
    case SpvOpTypeSampledImage:
        t->tkind = TY_SAMPLED;
        t->elem = w[2];
        break;
    case SpvOpTypeFunction: t->tkind = TY_FN; break;
    default:
        fail(c, "type opcode %u", opc);
    }
}

static int setup(Ctx *c)
{
    const uint32_t *w;
    uint32_t func = 0;
    Block *cur = NULL;
    size_t nb = 0;

    /* decorations, entry point and a count of the blocks first: they
     * come before or apply to what the second walk declares */
    for (w = c->w; w < c->end; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;

        if (!wc || w + wc > c->end) {
            fail(c, "truncated module");
            return 0;
        }
        switch (opc) {
        case SpvOpEntryPoint:
            c->model = w[1];
            c->entry = w[2];
            break;
        case SpvOpExecutionMode:
            switch (w[2]) {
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
                c->gs_max_verts = w[3]; break;
            default: break;
            }
            break;
        case SpvOpDecorate: {
            Id *t = id(c, w[1]);

            switch (w[2]) {
            case SpvDecorationLocation: t->location = (int)w[3]; break;
            case SpvDecorationBinding: t->binding = (int)w[3]; break;
            case SpvDecorationBuiltIn: t->builtin = (int)w[3]; break;
            case SpvDecorationArrayStride: t->stride = (int)w[3]; break;
            case SpvDecorationFlat: t->flat = 1; break;
            case SpvDecorationNoPerspective: t->nopersp = 1; break;
            default: break;
            }
            break;
        }
        case SpvOpMemberDecorate:
            c->n_mdec++; /* counted, filled below */
            break;
        case SpvOpLabel:
            nb++;
            break;
        default:
            break;
        }
    }
    c->mdec = (MemberDec *)calloc(c->n_mdec + 1, sizeof(MemberDec));
    c->blocks = (Block *)calloc(nb + 1, sizeof(Block));
    if (!c->mdec || !c->blocks) {
        fail(c, "out of memory");
        return 0;
    }
    c->n_mdec = 0;
    for (w = c->w; w < c->end; w += w[0] >> 16) {
        if ((w[0] & 0xffff) == SpvOpMemberDecorate) {
            MemberDec *d = mdec(c, w[1], w[2], 1);

            if (w[3] == SpvDecorationOffset) {
                d->offset = (int)w[4];
            } else if (w[3] == SpvDecorationBuiltIn) {
                d->builtin = (int)w[4];
            } else if (w[3] == SpvDecorationMatrixStride) {
                d->mstride = (int)w[4];
                if (w[4] != 16) {
                    fail(c, "matrix stride %u", (unsigned)w[4]);
                }
            }
        }
    }
    switch (c->model) {
    case SpvExecutionModelVertex: c->stage = 1; break;
    case SpvExecutionModelGeometry: c->stage = 2; break;
    case SpvExecutionModelFragment: c->stage = 0; break;
    default:
        fail(c, "execution model %u", (unsigned)c->model);
        return 0;
    }
    for (w = c->w; w < c->end && !c->failed; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff;

        if (opc >= SpvOpTypeVoid && opc <= SpvOpTypeFunction) {
            parse_type(c, w, opc);
            continue;
        }
        switch (opc) {
        case SpvOpExtInstImport:
            id(c, w[1])->kind = K_EXT;
            break;
        case SpvOpConstantTrue:
        case SpvOpConstantFalse:
        case SpvOpConstant:
        case SpvOpConstantComposite:
        case SpvOpConstantNull:
        case SpvOpUndef: {
            Id *k = id(c, w[2]);

            if (func && opc == SpvOpUndef) {
                break; /* a local undef gets temporaries when met */
            }
            k->kind = K_CONST;
            k->type = w[1];
            k->def = w;
            k->reg = -1;
            break;
        }
        case SpvOpVariable:
            if (!func) {
                declare_var(c, w);
            }
            break;
        case SpvOpFunction: {
            Id *f = id(c, w[2]);

            func = w[2];
            f->kind = K_FUNC;
            f->type = w[1];
            f->def = w;
            f->reg = (int)c->n_labels++;
            f->retreg = id(c, w[1])->regs
                      ? (int)new_temps(c, id(c, w[1])->regs) : -1;
            break;
        }
        case SpvOpFunctionParameter:
            def(c, w[1], w[2]);
            break;
        case SpvOpFunctionEnd:
            func = 0;
            cur = NULL;
            break;
        case SpvOpLabel:
            cur = &c->blocks[c->n_blocks];
            cur->label = w[1];
            cur->first = w + 2;
            id(c, w[1])->kind = K_BLOCK;
            id(c, w[1])->blk = (int)c->n_blocks++;
            break;
        case SpvOpPhi:
            def(c, w[1], w[2]);
            break;
        case SpvOpSelectionMerge:
            if (cur) {
                cur->merge = w[1];
            }
            break;
        case SpvOpLoopMerge:
            if (cur) {
                cur->merge = w[1];
                cur->cont = w[2];
                cur->is_loop = 1;
            }
            break;
        case SpvOpBranch:
        case SpvOpBranchConditional:
        case SpvOpSwitch:
        case SpvOpReturn:
        case SpvOpReturnValue:
        case SpvOpKill:
        case SpvOpUnreachable:
            if (cur) {
                cur->term = w;
            }
            break;
        default:
            break;
        }
    }
    return !c->failed;
}

/* --- Instructions -------------------------------------------------------- */

static Ref *ptr_ref(Ctx *c, uint32_t n)
{
    Id *p = id(c, n);

    if ((p->kind != K_VAR && p->kind != K_PTR) || p->ref < 0 ||
        (size_t)p->ref >= c->n_refs) {
        fail(c, "id %u is not a pointer", (unsigned)n);
        return &c->refs[0];
    }
    return &c->refs[p->ref];
}


static void flush_outputs(Ctx *c)
{
    unsigned i, m;

    for (i = 0; i < c->n_outs; i++) {
        Id *v = id(c, c->outs[i].var);
        uint32_t vt = id(c, v->type)->elem;
        Id *pt = id(c, vt);
        unsigned reg = (unsigned)c->outs[i].reg, n = ty_ncomp(c, vt);
        int builtin = v->builtin;

        if (c->outs[i].out < 0 || c->outs[i].done) {
            continue;
        }
        if (pt->tkind == TY_STRUCT) {
            builtin = -2;
            for (m = 0; m < pt->count; m++) {
                MemberDec *d = mdec(c, vt, m, 0);

                if (d && d->builtin == SpvBuiltInPosition) {
                    builtin = SpvBuiltInPosition;
                    break;
                }
                reg += id(c, pt->def[2 + m])->regs;
            }
        }
        if (builtin == SpvBuiltInPosition) {
            /* y up, and half a pixel back: Direct3D 9 has a pixel's
             * centre where its coordinates are whole */
            Op o = op_reg(T_OUTPUT, 0, 4), t = scratch(c);
            Op p = op_temp(reg, 4), hp = op_reg(T_CONST, REG_HALFPIXEL, 2);

            c->use_hp = 1;
            INS1(X_MOV, t, 4, p);
            ins(c, X_MOV, t, 1, 1, 1, op_mod(op_comp(p, 1), M_NEG),
                op_imm(0), op_imm(0));
            e3(c, D_MAD, &o, 0, 2, hp, op_comp(t, 3), t);
            p = op_fixed(t);
            e(c, D_MOV, 0, &o, 2, 2, 1, &p);
        } else if (builtin == SpvBuiltInFragDepth) {
            Op o = op_reg(T_ODEPTH, 0, 4), s = op_comp(op_temp(reg, 1), 0);

            e(c, D_MOV, 0, &o, 0, 4, 1, &s);
        } else if (builtin == -1) {
            Op o = op_reg(c->stage == 0 ? T_COLOR : T_OUTPUT,
                          (unsigned)c->outs[i].out, 4);

            INS1(X_MOV, o, n, op_temp(reg, n));
            if (n < 4) {
                ins(c, X_MOV, o, n, 4 - n, 1, op_imm(0), op_imm(0),
                    op_imm(0));
            }
        }
    }
}

static void bin(Ctx *c, uint32_t opc, const uint32_t *w, int swap)
{
    Op d = def(c, w[1], w[2]);
    unsigned n = ty_ncomp(c, w[1]);

    if (swap) {
        INS2(opc, d, n, val(c, w[4]), val(c, w[3]));
    } else {
        INS2(opc, d, n, val(c, w[3]), val(c, w[4]));
    }
}

static void un(Ctx *c, uint32_t opc, const uint32_t *w)
{
    Op d = def(c, w[1], w[2]);

    INS1(opc, d, ty_ncomp(c, w[1]), val(c, w[3]));
}

/* dot of the first n components into d.x */
static void dot(Ctx *c, Op d, unsigned first, Op a, Op b, unsigned n)
{
    if (n == 1) {
        ins(c, X_MUL, d, first, 1, 2, a, b, b);
    } else {
        ins(c, n == 2 ? X_DP2 : n == 3 ? X_DP3 : X_DP4, d, first, 1, 2,
            op_fixed(a), op_fixed(b), b);
    }
}

/* d(reg, n comps) = matrix m (cols temps from mreg) times vector v */
static void mat_vec(Ctx *c, unsigned dreg, unsigned n, Op m0, unsigned cols,
                    unsigned mreg, Op v)
{
    unsigned i;
    Op d = op_temp(dreg, n);

    (void)m0;
    for (i = 0; i < cols; i++) {
        Op col = op_temp(mreg + i, n);

        if (i == 0) {
            INS2(X_MUL, d, n, col, op_comp(v, i));
        } else {
            INS3(X_MAD, d, n, col, op_comp(v, i), d);
        }
    }
}

static unsigned mat_reg(Ctx *c, uint32_t n)
{
    Id *v = id(c, n);

    if (v->kind == K_CONST && v->reg < 0) {
        fail(c, "matrix constant %u was not prepared", (unsigned)n);
        return 0;
    }
    return (unsigned)v->reg;
}

static void ext_inst(Ctx *c, const uint32_t *w)
{
    Op d = def(c, w[1], w[2]);
    unsigned n = ty_ncomp(c, w[1]);
    Op a = val(c, w[5]);
    Op b = (w[0] >> 16) > 6 ? val(c, w[6]) : a;
    Op e = (w[0] >> 16) > 7 ? val(c, w[7]) : a;
    Op t;

    switch (w[4]) {
    case G_Round:
    case G_RoundEven: INS1(X_ROUND_NE, d, n, a); break;
    case G_Trunc: INS1(X_ROUND_Z, d, n, a); break;
    case G_Floor: INS1(X_ROUND_NI, d, n, a); break;
    case G_Ceil: INS1(X_ROUND_PI, d, n, a); break;
    case G_Fract: INS1(X_FRC, d, n, a); break;
    case G_FAbs: INS1(X_MOV, d, n, op_mod(a, M_ABS)); break;
    case G_SAbs:
        t = op_temp(new_temps(c, 1), n);
        INS1(X_INEG, t, n, a);
        INS2(X_IMAX, d, n, a, t);
        break;
    case G_FSign:
    case G_SSign: {
        /* (0 < x) - (x < 0) */
        Op neg = op_temp(new_temps(c, 1), n);

        t = op_temp(new_temps(c, 1), n);
        if (w[4] == G_FSign) {
            INS2(X_LT, t, n, op_immf(0.0f), a);
            INS2(X_LT, neg, n, a, op_immf(0.0f));
        } else {
            INS2(X_ILT, t, n, op_imm(0), a);
            INS2(X_ILT, neg, n, a, op_imm(0));
        }
        INS2(X_ADD, d, n, t, op_mod(neg, M_NEG));
        break;
    }
    case G_Sqrt: INS1(X_SQRT, d, n, a); break;
    case G_InverseSqrt: INS1(X_RSQ, d, n, a); break;
    case G_Exp2: INS1(X_EXP, d, n, a); break;
    case G_Log2: INS1(X_LOG, d, n, a); break;
    case G_Exp:
        INS2(X_MUL, d, n, a, op_immf(1.4426950408889634f));
        INS1(X_EXP, d, n, d);
        break;
    case G_Log:
        INS1(X_LOG, d, n, a);
        INS2(X_MUL, d, n, d, op_immf(0.6931471805599453f));
        break;
    case G_Pow:
        t = op_temp(new_temps(c, 1), n);
        INS1(X_LOG, t, n, a);
        INS2(X_MUL, t, n, t, b);
        INS1(X_EXP, d, n, t);
        break;
    case G_Sin: INS1(X_SIN, d, n, a); break;
    case G_Cos: INS1(X_COS, d, n, a); break;
    case G_FMin: INS2(X_MIN, d, n, a, b); break;
    case G_FMax: INS2(X_MAX, d, n, a, b); break;
    case G_UMin: INS2(X_UMIN, d, n, a, b); break;
    case G_UMax: INS2(X_UMAX, d, n, a, b); break;
    case G_SMin: INS2(X_IMIN, d, n, a, b); break;
    case G_SMax: INS2(X_IMAX, d, n, a, b); break;
    case G_FClamp:
        INS2(X_MAX, d, n, a, b);
        INS2(X_MIN, d, n, d, e);
        break;
    case G_UClamp:
        INS2(X_UMAX, d, n, a, b);
        INS2(X_UMIN, d, n, d, e);
        break;
    case G_SClamp:
        INS2(X_IMAX, d, n, a, b);
        INS2(X_IMIN, d, n, d, e);
        break;
    case G_FMix:
        t = op_temp(new_temps(c, 1), n);
        INS2(X_ADD, t, n, b, op_mod(a, M_NEG));
        INS3(X_MAD, d, n, t, e, a);
        break;
    case G_Step:
        INS2(X_GE, d, n, b, a);
        break;
    case G_Fma: INS3(X_MAD, d, n, a, b, e); break;
    case G_Length:
        dot(c, d, 0, a, a, a.n);
        INS1(X_SQRT, d, 1, d);
        break;
    case G_Distance:
        t = op_temp(new_temps(c, 1), a.n);
        INS2(X_ADD, t, a.n, a, op_mod(b, M_NEG));
        dot(c, d, 0, t, t, a.n);
        INS1(X_SQRT, d, 1, d);
        break;
    case G_Normalize:
        t = op_temp(new_temps(c, 1), 1);
        dot(c, t, 0, a, a, a.n);
        INS1(X_RSQ, t, 1, t);
        INS2(X_MUL, d, n, a, t);
        break;
    case G_Cross:
        t = op_temp(new_temps(c, 1), 3);
        INS2(X_MUL, t, 3, op_swz(a, 2, 0, 1, 1, 3), op_swz(b, 1, 2, 0, 0, 3));
        INS3(X_MAD, d, 3, op_swz(a, 1, 2, 0, 0, 3), op_swz(b, 2, 0, 1, 1, 3),
             op_mod(t, M_NEG));
        break;
    case G_Reflect:
        /* I - 2 dot(N, I) N */
        t = op_temp(new_temps(c, 1), 1);
        dot(c, t, 0, b, a, a.n);
        INS2(X_ADD, t, 1, t, t);
        INS3(X_MAD, d, n, op_mod(t, M_NEG), b, a);
        break;
    default:
        fail(c, "GLSL.std.450 instruction %u", (unsigned)w[4]);
    }
}


/* the sampled image's binding */
static unsigned tex_binding(Ctx *c, uint32_t n)
{
    Id *s = id(c, n);

    if (s->kind != K_SAMPLER) {
        fail(c, "id %u is not a texture", (unsigned)n);
        return 0;
    }
    return (unsigned)s->binding;
}

static void image_op(Ctx *c, const uint32_t *w, unsigned opc)
{
    unsigned wc = w[0] >> 16, bind = tex_binding(c, w[3]);
    unsigned n = ty_ncomp(c, w[1]);
    unsigned dims = c->out->tex_dim[bind & 15] == 2 ? 2 : 3;
    Op d = def(c, w[1], w[2]);
    Op smp = op_reg(T_SAMPLER, bind, 4), t = scratch(c), r = scratch(c);
    Op coord, s[2];
    uint32_t mask;
    unsigned op = D_TEX, ctl = 0;

    switch (opc) {
    case SpvOpImageSampleImplicitLod:
    case SpvOpImageSampleExplicitLod:
    case SpvOpImageSampleProjImplicitLod:
    case SpvOpImageSampleProjExplicitLod:
        coord = val(c, w[4]);
        mask = wc > 5 ? w[5] : 0;
        INS1(X_MOV, t, 4, op_imm(0));
        if (opc == SpvOpImageSampleProjImplicitLod ||
            opc == SpvOpImageSampleProjExplicitLod) {
            INS2(X_DIV, t, dims, coord, op_comp(coord, coord.n - 1));
        } else {
            INS1(X_MOV, t, dims, coord);
        }
        if (mask & SpvImageOperandsBiasMask) {
            ins(c, X_MOV, t, 3, 1, 1, val(c, w[6]), t, t);
            ctl = 2; /* texldb */
        } else if (mask & SpvImageOperandsLodMask) {
            ins(c, X_MOV, t, 3, 1, 1, val(c, w[6]), t, t);
            op = D_TEXLDL;
        } else if (mask) {
            fail(c, "image operands %#x", (unsigned)mask);
        }
        s[0] = op_fixed(t);
        s[1] = smp;
        e(c, op, ctl, &r, 0, 4, 2, s);
        INS1(X_MOV, d, n, r);
        break;
    default:
        fail(c, "image opcode %u", opc);
    }
}

/* signed division or remainder: of the magnitudes, with the sign */
static void sdiv(Ctx *c, const uint32_t *w, int rem)
{
    Op d = def(c, w[1], w[2]);
    unsigned n = ty_ncomp(c, w[1]);
    Op a = val(c, w[3]), b = val(c, w[4]);
    Op q = scratch(c);

    q.n = (uint8_t)n;
    INS2(X_DIV, q, n, a, b);
    INS1(X_ROUND_Z, q, n, q);
    if (rem) {
        INS3(X_MAD, d, n, op_mod(q, M_NEG), b, a);
    } else {
        INS1(X_MOV, d, n, q);
    }
}

/* The bits of a constant as the other type; of a value, only between
 * the integer types, which are the same float here. */
static void bitcast(Ctx *c, const uint32_t *w)
{
    Id *v = id(c, w[3]);
    Id *to = id(c, w[1]);
    Id *from = type_of(c, w[3]);
    unsigned n = ty_ncomp(c, w[1]);
    Op d = def(c, w[1], w[2]);
    int have = 0, to_float, from_float;
    uint32_t raw = 0;
    float f;

    to_float = (to->tkind == TY_VEC ? id(c, to->elem) : to)->tkind == TY_FLOAT;
    from_float = (from->tkind == TY_VEC ? id(c, from->elem)
                                        : from)->tkind == TY_FLOAT;
    if (to_float == from_float) {
        INS1(X_MOV, d, n, val(c, w[3]));
    }
    if (to->tkind == TY_VEC || from->tkind == TY_VEC) {
        if (to_float != from_float) {
            fail(c, "bits of a value read as another type");
        }
        return;
    }
    if (v->kind == K_CONST) {
        raw = const_u32(c, w[3]);
        have = 1;
    } else if (v->known) {
        raw = v->bits;
        have = 1;
    }
    if (have) {
        id(c, w[2])->known = 1;
        id(c, w[2])->bits = raw;
    }
    if (to_float == from_float) {
        return;
    }
    if (!have) {
        fail(c, "bits of a value read as another type");
        return;
    }
    if (to_float) {
        INS1(X_MOV, d, 1, op_imm(raw));
        return;
    }
    f = to->tkind == TY_INT ? (float)(int32_t)raw : (float)raw;
    INS1(X_MOV, d, 1, op_immf(f));
}

static void composite_extract(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16, i, off = 0, k;
    uint32_t t = id(c, w[3])->type;
    int comp = -1;
    Op d = def(c, w[1], w[2]);

    for (i = 4; i < wc; i++) {
        Id *ty = id(c, t);

        switch (ty->tkind) {
        case TY_VEC:
            comp = (int)w[i];
            t = ty->elem;
            break;
        case TY_MAT:
        case TY_ARRAY:
            off += w[i] * id(c, ty->elem)->regs;
            t = ty->elem;
            break;
        case TY_STRUCT:
            for (k = 0; k < w[i] && k < ty->count; k++) {
                off += id(c, ty->def[2 + k])->regs;
            }
            t = ty->def[2 + w[i]];
            break;
        default:
            fail(c, "extract from a scalar");
            return;
        }
    }
    if (comp >= 0) {
        INS1(X_MOV, d, 1, op_comp(val_k(c, w[3], off), (unsigned)comp));
        return;
    }
    for (k = 0; k < id(c, w[1])->regs; k++) {
        unsigned n = ty_ncomp(c, ty_reg_type(c, w[1], k));

        INS1(X_MOV, op_temp((unsigned)id(c, w[2])->reg + k, n), n,
             val_k(c, w[3], off + k));
    }
}

static void composite_insert(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16, i, off = 0, k;
    uint32_t t = w[1];
    int comp = -1;
    unsigned dreg;

    def(c, w[1], w[2]);
    dreg = (unsigned)id(c, w[2])->reg;
    copy_regs(c, dreg, w[4], w[1]);
    for (i = 5; i < wc; i++) {
        Id *ty = id(c, t);

        switch (ty->tkind) {
        case TY_VEC:
            comp = (int)w[i];
            t = ty->elem;
            break;
        case TY_MAT:
        case TY_ARRAY:
            off += w[i] * id(c, ty->elem)->regs;
            t = ty->elem;
            break;
        case TY_STRUCT:
            for (k = 0; k < w[i] && k < ty->count; k++) {
                off += id(c, ty->def[2 + k])->regs;
            }
            t = ty->def[2 + w[i]];
            break;
        default:
            fail(c, "insert into a scalar");
            return;
        }
    }
    if (comp >= 0) {
        ins(c, X_MOV, op_temp(dreg + off, 4), (unsigned)comp, 1, 1,
            val(c, w[3]), op_imm(0), op_imm(0));
        return;
    }
    copy_regs(c, dreg + off, w[3], t);
}

static void composite_construct(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16, i, at = 0;
    Id *ty = id(c, w[1]);
    unsigned dreg;

    def(c, w[1], w[2]);
    dreg = (unsigned)id(c, w[2])->reg;
    if (ty->tkind == TY_VEC) {
        for (i = 3; i < wc; i++) {
            Op s = val(c, w[i]);

            ins(c, X_MOV, op_temp(dreg, 4), at, s.n, 1, s, s, s);
            at += s.n;
        }
        return;
    }
    for (i = 3; i < wc; i++) {
        uint32_t mt = id(c, w[i])->type;

        copy_regs(c, dreg + at, w[i], mt);
        at += id(c, mt)->regs;
    }
}

static void vector_shuffle(Ctx *c, const uint32_t *w)
{
    unsigned wc = w[0] >> 16, i;
    Op d = def(c, w[1], w[2]);
    Op a = val(c, w[3]), b = val(c, w[4]);
    Op t = d;
    int alias = id(c, w[2])->reg == id(c, w[3])->reg ||
                id(c, w[2])->reg == id(c, w[4])->reg;

    if (alias) {
        t = op_temp(new_temps(c, 1), 4);
    }
    for (i = 5; i < wc; i++) {
        uint32_t k = w[i];
        Op s = k == 0xffffffffu ? op_imm(0)
             : k < a.n ? op_comp(a, k) : op_comp(b, k - a.n);

        ins(c, X_MOV, t, i - 5, 1, 1, s, s, s);
    }
    if (alias) {
        INS1(X_MOV, d, wc - 5, t);
    }
}

static void emit_inline(Ctx *c, uint32_t func);

/* A call expanded again computes into temporaries of its own: each
 * value then is written once, and lives for its own expansion alone. */
static void renew_function(Ctx *c, uint32_t func)
{
    Id *f = id(c, func);
    const uint32_t *w;

    if (f->kind != K_FUNC || !f->def) {
        return;
    }
    if (f->retreg >= 0) {
        f->retreg = (int)new_temps(c, id(c, f->type)->regs);
    }
    for (w = f->def + (f->def[0] >> 16); w < c->end; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff, wc = w[0] >> 16;
        Id *v;

        if (opc == SpvOpFunctionEnd) {
            break;
        }
        if (wc < 3 || w[2] >= c->bound) {
            continue;
        }
        v = id(c, w[2]);
        if (opc == SpvOpVariable) {
            v->kind = K_NONE; /* declared again when met */
            continue;
        }
        if (v->kind != K_VALUE || v->type != w[1]) {
            continue;
        }
        v->reg = -1;
        if (opc == SpvOpPhi || opc == SpvOpFunctionParameter) {
            def(c, w[1], w[2]);
        }
    }
}

static void emit_insn(Ctx *c, const uint32_t *w)
{
    unsigned opc = w[0] & 0xffff, wc = w[0] >> 16, n, i;
    Op d, t;

    switch (opc) {
    case SpvOpNop:
    case SpvOpLine:
    case SpvOpNoLine:
    case SpvOpPhi:
    case SpvOpSelectionMerge:
    case SpvOpLoopMerge:
        break;
    case SpvOpUndef:
        d = def(c, w[1], w[2]);
        for (i = 0; i < id(c, w[1])->regs; i++) {
            INS1(X_MOV, op_temp((unsigned)id(c, w[2])->reg + i, 4), 4,
                 op_imm(0));
        }
        break;
    case SpvOpVariable:
        if (id(c, w[2])->kind != K_VAR) {
            declare_var(c, w);
        }
        init_var(c, w);
        break;
    case SpvOpAccessChain:
    case SpvOpInBoundsAccessChain: {
        Ref r = *ptr_ref(c, w[3]);
        Id *p = id(c, w[2]);

        for (i = 4; i < wc && !c->failed; i++) {
            ref_index(c, &r, w[i]);
        }
        p->kind = K_PTR;
        p->type = w[1];
        p->ref = new_ref(c, &r);
        break;
    }
    case SpvOpLoad: {
        Ref r = *ptr_ref(c, w[3]);

        if (r.space == RS_SAMPLER) {
            Id *s = id(c, w[2]);

            s->kind = K_SAMPLER;
            s->type = w[1];
            s->binding = (int)r.base;
            break;
        }
        def(c, w[1], w[2]);
        load_ref(c, &r, (unsigned)id(c, w[2])->reg);
        break;
    }
    case SpvOpStore: {
        Ref r = *ptr_ref(c, w[1]);

        store_ref(c, &r, w[2]);
        break;
    }
    case SpvOpCopyObject:
        def(c, w[1], w[2]);
        copy_regs(c, (unsigned)id(c, w[2])->reg, w[3], w[1]);
        break;
    case SpvOpSampledImage:
    case SpvOpImage: {
        Id *s = id(c, w[2]);

        s->kind = K_SAMPLER;
        s->type = w[1];
        s->binding = (int)tex_binding(c, w[3]);
        break;
    }
    case SpvOpImageSampleImplicitLod:
    case SpvOpImageSampleExplicitLod:
    case SpvOpImageSampleProjImplicitLod:
    case SpvOpImageSampleProjExplicitLod:
        image_op(c, w, opc);
        break;
    case SpvOpFunctionCall: {
        Id *f = id(c, w[3]);
        const uint32_t *p = f->def + (f->def[0] >> 16);

        renew_function(c, w[3]);
        for (i = 4; i < wc; i++) {
            if ((p[0] & 0xffff) != SpvOpFunctionParameter) {
                fail(c, "call with too many arguments");
                return;
            }
            if (id(c, p[1])->tkind == TY_PTR) {
                fail(c, "pointer function parameter");
                return;
            }
            copy_regs(c, (unsigned)id(c, p[2])->reg, w[i], p[1]);
            p += p[0] >> 16;
        }
        emit_inline(c, w[3]);
        if (f->retreg >= 0) {
            unsigned k;

            def(c, w[1], w[2]);
            for (k = 0; k < id(c, w[1])->regs; k++) {
                n = ty_ncomp(c, ty_reg_type(c, w[1], k));
                INS1(X_MOV, op_temp((unsigned)id(c, w[2])->reg + k, n), n,
                     op_temp((unsigned)f->retreg + k, n));
            }
        }
        break;
    }
    case SpvOpExtInst:
        ext_inst(c, w);
        break;
    case SpvOpConvertFToU: un(c, X_FTOU, w); break;
    case SpvOpConvertFToS: un(c, X_FTOI, w); break;
    case SpvOpConvertSToF: un(c, X_ITOF, w); break;
    case SpvOpConvertUToF: un(c, X_UTOF, w); break;
    case SpvOpBitcast: bitcast(c, w); break;
    case SpvOpSNegate: un(c, X_INEG, w); break;
    case SpvOpFNegate:
        d = def(c, w[1], w[2]);
        INS1(X_MOV, d, ty_ncomp(c, w[1]), op_mod(val(c, w[3]), M_NEG));
        break;
    case SpvOpLogicalNot: un(c, X_LNOT, w); break;
    case SpvOpIAdd: bin(c, X_IADD, w, 0); break;
    case SpvOpFAdd: bin(c, X_ADD, w, 0); break;
    case SpvOpISub:
        d = def(c, w[1], w[2]);
        n = ty_ncomp(c, w[1]);
        t = op_temp(new_temps(c, 1), n);
        INS1(X_INEG, t, n, val(c, w[4]));
        INS2(X_IADD, d, n, val(c, w[3]), t);
        break;
    case SpvOpFSub:
        d = def(c, w[1], w[2]);
        INS2(X_ADD, d, ty_ncomp(c, w[1]), val(c, w[3]),
             op_mod(val(c, w[4]), M_NEG));
        break;
    case SpvOpIMul: bin(c, X_MUL, w, 0); break;
    case SpvOpFMul: bin(c, X_MUL, w, 0); break;
    case SpvOpUDiv: bin(c, X_UDIV, w, 0); break;
    case SpvOpUMod: bin(c, X_UMOD, w, 0); break;
    case SpvOpSDiv: sdiv(c, w, 0); break;
    case SpvOpSRem: sdiv(c, w, 1); break;
    case SpvOpFDiv: bin(c, X_DIV, w, 0); break;
    case SpvOpFMod:
        /* x - y floor(x / y) */
        d = def(c, w[1], w[2]);
        n = ty_ncomp(c, w[1]);
        t = op_temp(new_temps(c, 1), n);
        INS2(X_DIV, t, n, val(c, w[3]), val(c, w[4]));
        INS1(X_ROUND_NI, t, n, t);
        INS3(X_MAD, d, n, op_mod(t, M_NEG), val(c, w[4]), val(c, w[3]));
        break;
    case SpvOpVectorTimesScalar: bin(c, X_MUL, w, 0); break;
    case SpvOpDot:
        d = def(c, w[1], w[2]);
        dot(c, d, 0, val(c, w[3]), val(c, w[4]), val(c, w[3]).n);
        break;
    case SpvOpMatrixTimesVector: {
        Id *mt = type_of(c, w[3]);

        def(c, w[1], w[2]);
        mat_vec(c, (unsigned)id(c, w[2])->reg, ty_ncomp(c, w[1]),
                op_imm(0), mt->count, mat_reg(c, w[3]), val(c, w[4]));
        break;
    }
    case SpvOpVectorTimesMatrix: {
        Id *mt = type_of(c, w[4]);
        unsigned mreg = mat_reg(c, w[4]);
        Op v = val(c, w[3]);

        d = def(c, w[1], w[2]);
        t = op_temp(new_temps(c, 1), 4);
        for (i = 0; i < mt->count; i++) {
            dot(c, t, i, v, op_temp(mreg + i, v.n), v.n);
        }
        INS1(X_MOV, d, mt->count, t);
        break;
    }
    case SpvOpMatrixTimesScalar: {
        Id *mt = id(c, w[1]);
        unsigned mreg = mat_reg(c, w[3]);

        def(c, w[1], w[2]);
        n = ty_ncomp(c, mt->elem);
        for (i = 0; i < mt->count; i++) {
            INS2(X_MUL, op_temp((unsigned)id(c, w[2])->reg + i, n), n,
                 op_temp(mreg + i, n), val(c, w[4]));
        }
        break;
    }
    case SpvOpMatrixTimesMatrix: {
        Id *rt = id(c, w[1]);
        Id *lt = type_of(c, w[3]);
        unsigned lreg = mat_reg(c, w[3]), rreg = mat_reg(c, w[4]);
        unsigned tmp = new_temps(c, rt->count);

        def(c, w[1], w[2]);
        n = ty_ncomp(c, rt->elem);
        for (i = 0; i < rt->count; i++) {
            mat_vec(c, tmp + i, n, op_imm(0), lt->count, lreg,
                    op_temp(rreg + i, lt->count));
        }
        for (i = 0; i < rt->count; i++) {
            INS1(X_MOV, op_temp((unsigned)id(c, w[2])->reg + i, n), n,
                 op_temp(tmp + i, n));
        }
        break;
    }
    case SpvOpTranspose: {
        Id *rt = id(c, w[1]);
        Id *st = type_of(c, w[3]);
        unsigned sreg = mat_reg(c, w[3]), j;
        unsigned tmp = new_temps(c, rt->count);

        def(c, w[1], w[2]);
        n = ty_ncomp(c, rt->elem);
        for (i = 0; i < rt->count; i++) {
            for (j = 0; j < st->count && j < 4; j++) {
                ins(c, X_MOV, op_temp(tmp + i, 4), j, 1, 1,
                    op_comp(op_temp(sreg + j, 4), i), op_imm(0), op_imm(0));
            }
        }
        for (i = 0; i < rt->count; i++) {
            INS1(X_MOV, op_temp((unsigned)id(c, w[2])->reg + i, n), n,
                 op_temp(tmp + i, n));
        }
        break;
    }
    case SpvOpShiftRightLogical: bin(c, X_SHR, w, 0); break;
    case SpvOpShiftLeftLogical: bin(c, X_SHL, w, 0); break;
    case SpvOpLogicalOr: bin(c, X_LOR, w, 0); break;
    case SpvOpBitwiseOr: bin(c, X_BOR, w, 0); break;
    case SpvOpBitwiseAnd: bin(c, X_BAND, w, 0); break;
    case SpvOpLogicalAnd: bin(c, X_LAND, w, 0); break;
    case SpvOpLogicalEqual:
    case SpvOpIEqual: bin(c, X_IEQ, w, 0); break;
    case SpvOpLogicalNotEqual:
    case SpvOpINotEqual: bin(c, X_INE, w, 0); break;
    case SpvOpUGreaterThan: bin(c, X_ULT, w, 1); break;
    case SpvOpSGreaterThan: bin(c, X_ILT, w, 1); break;
    case SpvOpUGreaterThanEqual: bin(c, X_UGE, w, 0); break;
    case SpvOpSGreaterThanEqual: bin(c, X_IGE, w, 0); break;
    case SpvOpULessThan: bin(c, X_ULT, w, 0); break;
    case SpvOpSLessThan: bin(c, X_ILT, w, 0); break;
    case SpvOpULessThanEqual: bin(c, X_UGE, w, 1); break;
    case SpvOpSLessThanEqual: bin(c, X_IGE, w, 1); break;
    case SpvOpFOrdEqual:
    case SpvOpFUnordEqual: bin(c, X_EQ, w, 0); break;
    case SpvOpFOrdNotEqual:
    case SpvOpFUnordNotEqual: bin(c, X_NE, w, 0); break;
    case SpvOpFOrdLessThan: bin(c, X_LT, w, 0); break;
    case SpvOpFOrdGreaterThan: bin(c, X_LT, w, 1); break;
    case SpvOpFOrdLessThanEqual: bin(c, X_GE, w, 1); break;
    case SpvOpFOrdGreaterThanEqual: bin(c, X_GE, w, 0); break;
    case SpvOpFUnordLessThan:
        bin(c, X_GE, w, 0);
        INS1(X_LNOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpFUnordGreaterThan:
        bin(c, X_GE, w, 1);
        INS1(X_LNOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpFUnordLessThanEqual:
        bin(c, X_LT, w, 1);
        INS1(X_LNOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpFUnordGreaterThanEqual:
        bin(c, X_LT, w, 0);
        INS1(X_LNOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpIsNan:
        d = def(c, w[1], w[2]);
        INS2(X_NE, d, ty_ncomp(c, w[1]), val(c, w[3]), val(c, w[3]));
        break;
    case SpvOpIsInf:
        d = def(c, w[1], w[2]);
        n = ty_ncomp(c, w[1]);
        INS2(X_LT, d, n, op_immf(3.0e38f), op_mod(val(c, w[3]), M_ABS));
        break;
    case SpvOpAny:
    case SpvOpAll: {
        Op v = val(c, w[3]);

        d = def(c, w[1], w[2]);
        INS1(X_MOV, d, 1, op_comp(v, 0));
        for (i = 1; i < v.n; i++) {
            INS2(opc == SpvOpAny ? X_LOR : X_LAND, d, 1, d, op_comp(v, i));
        }
        break;
    }
    case SpvOpSelect:
        d = def(c, w[1], w[2]);
        INS3(X_MOVC, d, ty_ncomp(c, w[1]), val(c, w[3]), val(c, w[4]),
             val(c, w[5]));
        break;
    case SpvOpDPdx: un(c, X_DERIV_RTX, w); break;
    case SpvOpDPdy: un(c, X_DERIV_RTY, w); break;
    case SpvOpBitFieldUExtract:
        /* width, offset, source */
        d = def(c, w[1], w[2]);
        INS3(X_UBFE, d, ty_ncomp(c, w[1]), val(c, w[5]), val(c, w[4]),
             val(c, w[3]));
        break;
    case SpvOpCompositeExtract: composite_extract(c, w); break;
    case SpvOpCompositeInsert: composite_insert(c, w); break;
    case SpvOpCompositeConstruct: composite_construct(c, w); break;
    case SpvOpVectorShuffle: vector_shuffle(c, w); break;
    case SpvOpDemoteToHelperInvocation:
        ins0(c, X_DISCARD);
        break;
    default:
        fail(c, "SPIR-V opcode %u", opc);
    }
}


/* --- Control flow --------------------------------------------------------- */

typedef struct Mark {
    unsigned rets, skips;
} Mark;

static Frame *frame(Ctx *c)
{
    return &c->frames[c->n_frames - 1];
}

/* the innermost loop of the function being emitted, if it is in one */
static Loop *own_loop(Ctx *c)
{
    return c->n_loops > frame(c)->loop_base ? &c->loops[c->n_loops - 1]
                                            : NULL;
}

static Mark mark(Ctx *c)
{
    Mark m;
    Loop *l = own_loop(c);

    m.rets = frame(c)->rets;
    m.skips = l ? l->skips : 0;
    return m;
}

static void emit_region(Ctx *c, uint32_t start, uint32_t stop, int first);

/* What follows a construct in which a continue or a return was met runs
 * only while their flags are clear. Returns whether it emitted the rest
 * of the region. */
static int guard_rest(Ctx *c, Mark m, uint32_t cur, uint32_t stop)
{
    Frame *f = frame(c);
    Loop *l = own_loop(c);
    int depth = 0;

    if (c->failed) {
        return 1;
    }
    if (f->rets != m.rets && !l) {
        ins_test(c, X_IF, op_temp((unsigned)f->flag, 1), 0);
        depth++;
    }
    if (l && l->skips != m.skips) {
        ins_test(c, X_IF, op_temp((unsigned)l->skip, 1), 0);
        depth++;
    }
    if (!depth) {
        return 0;
    }
    emit_region(c, cur, stop, 0);
    while (depth--) {
        ins0(c, X_ENDIF);
    }
    return 1;
}

static Block *block(Ctx *c, uint32_t label)
{
    Id *b = id(c, label);

    if (b->kind != K_BLOCK) {
        fail(c, "id %u is not a block", (unsigned)label);
        return &c->blocks[0];
    }
    return &c->blocks[b->blk];
}

/* the phi moves of the edge from -> to */
static void edge(Ctx *c, uint32_t from, uint32_t to)
{
    Block *b = block(c, to);
    const uint32_t *w;
    int hazard = 0, pass;
    unsigned stage_reg = 0, count = 0;

    if (c->failed || !b->first) {
        return;
    }
    for (w = b->first; (w[0] & 0xffff) == SpvOpPhi ||
                       (w[0] & 0xffff) == SpvOpLine; w += w[0] >> 16) {
        unsigned wc = w[0] >> 16, i;
        const uint32_t *v;

        if ((w[0] & 0xffff) != SpvOpPhi) {
            continue;
        }
        for (i = 3; i + 1 < wc; i += 2) {
            if (w[i + 1] != from) {
                continue;
            }
            /* does it read a phi of the same block? */
            for (v = b->first; (v[0] & 0xffff) == SpvOpPhi;
                 v += v[0] >> 16) {
                if (v[2] == w[i] && v != w) {
                    hazard = 1;
                }
            }
            count += id(c, w[1])->regs;
        }
    }
    if (!count) {
        return;
    }
    if (hazard) {
        stage_reg = new_temps(c, count);
    }
    /* with a hazard: all sources to staging first, then into the phis */
    for (pass = hazard ? 0 : 1; pass < 2; pass++) {
        unsigned at = 0;

        for (w = b->first; (w[0] & 0xffff) == SpvOpPhi ||
                           (w[0] & 0xffff) == SpvOpLine; w += w[0] >> 16) {
            unsigned wc = w[0] >> 16, i, k;

            if ((w[0] & 0xffff) != SpvOpPhi) {
                continue;
            }
            for (i = 3; i + 1 < wc; i += 2) {
                if (w[i + 1] != from) {
                    continue;
                }
                for (k = 0; k < id(c, w[1])->regs; k++) {
                    unsigned n = ty_ncomp(c, ty_reg_type(c, w[1], k));
                    Op phi = op_temp((unsigned)id(c, w[2])->reg + k, n);

                    if (!hazard) {
                        INS1(X_MOV, phi, n, val_k(c, w[i], k));
                    } else if (pass == 0) {
                        INS1(X_MOV, op_temp(stage_reg + at, n), n,
                             val_k(c, w[i], k));
                    } else {
                        INS1(X_MOV, phi, n, op_temp(stage_reg + at, n));
                    }
                    at++;
                }
                break;
            }
        }
    }
}

/* 1: to is a jump out of the innermost loop's body (break, continue) */
static int is_jump(Ctx *c, uint32_t to)
{
    Loop *l;

    if (!c->n_loops) {
        return 0;
    }
    l = &c->loops[c->n_loops - 1];
    return to == l->merge || to == l->header || to == l->cont;
}

/* leaves from for to, inside a region that ends at stop */
static void branch(Ctx *c, uint32_t from, uint32_t to, uint32_t stop)
{
    if (to == stop) {
        edge(c, from, to);
        return;
    }
    if (is_jump(c, to)) {
        Loop *l = &c->loops[c->n_loops - 1];

        edge(c, from, to);
        if (to == l->merge) {
            ins0(c, X_BREAK);
        } else {
            /* continue: the rest of the body is skipped */
            INS1(X_MOV, op_temp((unsigned)l->skip, 1), 1, op_immf(1.0f));
            l->skips++;
        }
        return;
    }
    edge(c, from, to);
    emit_region(c, to, stop, 0);
}

static void end_function(Ctx *c)
{
    Frame *f = frame(c);

    if (c->n_frames == 1 && c->if_depth == f->if_base && !own_loop(c)) {
        return; /* the end of main: the outputs follow */
    }
    if (c->if_depth == f->if_base && !own_loop(c)) {
        return; /* the end of the body */
    }
    INS1(X_MOV, op_temp((unsigned)f->flag, 1), 1, op_immf(1.0f));
    f->rets++;
    if (own_loop(c)) {
        ins0(c, X_BREAK);
    }
}

static void emit_switch(Ctx *c, Block *b, uint32_t stop)
{
    const uint32_t *w = b->term;
    unsigned wc = w[0] >> 16, i, j, depth = 0;
    uint32_t merge = b->merge ? b->merge : stop;
    Op sel = val(c, w[1]);

    for (i = 3; i + 1 < wc; i += 2) {
        uint32_t target = w[i + 1];
        Op cond;
        int seen = 0;

        for (j = 3; j < i; j += 2) {
            if (w[j + 1] == target) {
                seen = 1;
            }
        }
        if (seen || target == w[2]) {
            continue; /* grouped with an earlier case, or the default's */
        }
        cond = op_temp(new_temps(c, 1), 1);
        INS2(X_IEQ, cond, 1, sel, op_immf((float)(int32_t)w[i]));
        for (j = i + 2; j + 1 < wc; j += 2) {
            if (w[j + 1] == target) {
                Op e = op_temp(new_temps(c, 1), 1);

                INS2(X_IEQ, e, 1, sel, op_immf((float)(int32_t)w[j]));
                INS2(X_LOR, cond, 1, cond, e);
            }
        }
        ins_test(c, X_IF, cond, 1);
        branch(c, b->label, target, merge);
        ins0(c, X_ELSE);
        depth++;
    }
    branch(c, b->label, w[2], merge);
    for (i = 0; i < depth; i++) {
        ins0(c, X_ENDIF);
    }
}


/* Emits blocks from start until control reaches stop. first: start is
 * emitted even when it is stop (a loop whose header is its own continue
 * target). */
static void emit_region(Ctx *c, uint32_t start, uint32_t stop, int first)
{
    uint32_t cur = start;

    while ((cur != stop || first) && !c->failed) {
        Block *b = block(c, cur);
        const uint32_t *w;
        unsigned opc;
        int in_loop_head = 0;
        Mark m = mark(c);

        if (b->is_loop && !(c->n_loops &&
                            c->loops[c->n_loops - 1].header == cur)) {
            Loop *l;
            unsigned rets = frame(c)->rets;

            if (c->n_loops == 16) {
                fail(c, "loops nested too deep");
                return;
            }
            l = &c->loops[c->n_loops++];
            l->header = cur;
            l->merge = b->merge;
            l->cont = b->cont;
            l->skip = (int)new_temps(c, 1);
            l->skips = 0;
            ins0(c, X_LOOP);
            INS1(X_MOV, op_temp((unsigned)l->skip, 1), 1, op_immf(0.0f));
            emit_region(c, cur, b->cont, 1);
            if (b->cont != cur && !c->failed) {
                emit_region(c, b->cont, cur, 0);
            }
            ins0(c, X_ENDLOOP);
            c->n_loops--;
            if (frame(c)->rets != rets && own_loop(c)) {
                /* a return inside it leaves the loops around it too */
                ins_test(c, X_IF, op_temp((unsigned)frame(c)->flag, 1), 1);
                ins0(c, X_BREAK);
                ins0(c, X_ENDIF);
            }
            cur = b->merge;
            first = 0;
            if (guard_rest(c, m, cur, stop)) {
                return;
            }
            continue;
        }
        if (b->is_loop) {
            in_loop_head = 1;
        }
        first = 0;
        if (!b->term) {
            fail(c, "block %u has no terminator", (unsigned)cur);
            return;
        }
        for (w = b->first; w < b->term && !c->failed; w += w[0] >> 16) {
            emit_insn(c, w);
        }
        w = b->term;
        opc = w[0] & 0xffff;
        switch (opc) {
        case SpvOpBranch:
            if (w[1] == stop || is_jump(c, w[1])) {
                branch(c, cur, w[1], stop);
                return;
            }
            edge(c, cur, w[1]);
            cur = w[1];
            break;
        case SpvOpBranchConditional: {
            uint32_t t = w[2], f = w[3];
            Op cond = val(c, w[1]);

            if (b->merge && !in_loop_head) {
                ins_test(c, X_IF, cond, 1);
                branch(c, cur, t, b->merge);
                ins0(c, X_ELSE);
                branch(c, cur, f, b->merge);
                ins0(c, X_ENDIF);
                cur = b->merge;
                if (guard_rest(c, m, cur, stop)) {
                    return;
                }
                break;
            }
            {
                int tj = is_jump(c, t), fj = is_jump(c, f);
                int ts = t == stop, fs = f == stop;

                if ((tj || ts) && (fj || fs)) {
                    ins_test(c, X_IF, cond, 1);
                    branch(c, cur, t, stop);
                    ins0(c, X_ELSE);
                    branch(c, cur, f, stop);
                    ins0(c, X_ENDIF);
                    return;
                }
                if (tj && !ts) {
                    ins_test(c, X_IF, cond, 1);
                    branch(c, cur, t, stop);
                    ins0(c, X_ENDIF);
                    edge(c, cur, f);
                    cur = f;
                } else if (fj && !fs) {
                    ins_test(c, X_IF, cond, 0);
                    branch(c, cur, f, stop);
                    ins0(c, X_ENDIF);
                    edge(c, cur, t);
                    cur = t;
                } else if (ts || fs) {
                    ins_test(c, X_IF, cond, ts ? 1 : 0);
                    edge(c, cur, ts ? t : f);
                    ins0(c, X_ELSE);
                    branch(c, cur, ts ? f : t, stop);
                    ins0(c, X_ENDIF);
                    return;
                } else {
                    fail(c, "conditional branch without a merge at %u",
                         (unsigned)cur);
                    return;
                }
                if (guard_rest(c, m, cur, stop)) {
                    return;
                }
            }
            break;
        }
        case SpvOpSwitch:
            emit_switch(c, b, stop);
            if (!b->merge) {
                return;
            }
            cur = b->merge;
            if (guard_rest(c, m, cur, stop)) {
                return;
            }
            break;
        case SpvOpReturnValue: {
            Id *f = id(c, frame(c)->func);

            if (f->retreg >= 0) {
                copy_regs(c, (unsigned)f->retreg, w[1], f->type);
            }
            end_function(c);
            return;
        }
        case SpvOpReturn:
            end_function(c);
            return;
        case SpvOpKill:
            ins0(c, X_DISCARD);
            end_function(c);
            return;
        case SpvOpUnreachable:
            return;
        default:
            fail(c, "terminator %u", opc);
            return;
        }
    }
}

static uint32_t first_block(Ctx *c, uint32_t func)
{
    const uint32_t *w = id(c, func)->def;

    if (id(c, func)->kind != K_FUNC || !w) {
        fail(c, "id %u is not a function", (unsigned)func);
        return 0;
    }
    for (w += w[0] >> 16; w < c->end; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff;

        if (opc == SpvOpLabel) {
            return w[1];
        }
        if (opc == SpvOpFunctionEnd) {
            break;
        }
    }
    fail(c, "function %u has no body", (unsigned)func);
    return 0;
}


/* the body of a called function, in place */
static void emit_inline(Ctx *c, uint32_t func)
{
    Frame *f;
    uint32_t entry_block = first_block(c, func);

    if (c->failed) {
        return;
    }
    if (c->n_frames == 8) {
        fail(c, "calls nested too deep");
        return;
    }
    f = &c->frames[c->n_frames++];
    f->func = func;
    f->flag = (int)new_temps(c, 1);
    f->rets = 0;
    f->loop_base = c->n_loops;
    f->if_base = c->if_depth;
    INS1(X_MOV, op_temp((unsigned)f->flag, 1), 1, op_immf(0.0f));
    emit_region(c, entry_block, 0, 0);
    c->n_frames--;
}

static void emit_entry(Ctx *c)
{
    const uint32_t *w;
    uint32_t entry_block = first_block(c, c->entry);

    if (c->failed) {
        return;
    }
    c->frames[0].func = c->entry;
    c->frames[0].loop_base = 0;
    c->frames[0].if_base = 0;
    c->frames[0].flag = (int)new_temps(c, 1);
    c->frames[0].rets = 0;
    c->n_frames = 1;
    c->n_loops = 0;
    INS1(X_MOV, op_temp((unsigned)c->frames[0].flag, 1), 1, op_immf(0.0f));
    /* what every function may rely on: composite constants and the
     * initial values of the module's own variables */
    for (w = c->w; w < c->end && !c->failed; w += w[0] >> 16) {
        unsigned opc = w[0] & 0xffff;

        if (opc == SpvOpFunction) {
            break;
        }
        if (opc == SpvOpConstantComposite || opc == SpvOpConstantNull ||
            opc == SpvOpUndef) {
            Id *ty = id(c, w[1]);

            if (ty->regs > 1 || ty->tkind == TY_ARRAY ||
                ty->tkind == TY_STRUCT) {
                materialize_const(c, w[2]);
            }
        } else if (opc == SpvOpVariable &&
                   w[3] == SpvStorageClassPrivate) {
            init_var(c, w);
        }
    }
    /* an output only ever stored whole, once, needs no copy of it */
    {
        unsigned i;

        for (i = 0; i < c->n_outs; i++) {
            Id *v = id(c, c->outs[i].var);
            unsigned stores = 0, others = 0;

            if (c->outs[i].out < 0 || v->builtin >= 0 ||
                id(c, id(c, v->type)->elem)->tkind == TY_STRUCT) {
                continue;
            }
            for (w = c->w; w < c->end; w += w[0] >> 16) {
                unsigned opc = w[0] & 0xffff, wc = w[0] >> 16, k;

                if (opc == SpvOpStore && w[1] == c->outs[i].var) {
                    stores++;
                } else if (opc >= SpvOpFunction && opc != SpvOpName) {
                    for (k = 1; k < wc; k++) {
                        others += w[k] == c->outs[i].var &&
                                  (opc == SpvOpLoad ||
                                   opc == SpvOpAccessChain ||
                                   opc == SpvOpInBoundsAccessChain ||
                                   opc == SpvOpFunctionCall ||
                                   opc == SpvOpCopyMemory);
                    }
                }
            }
            c->outs[i].direct = stores == 1 && !others;
        }
    }
    emit_region(c, entry_block, 0, 0);
    flush_outputs(c);
}


/* --- From as many temporaries as were asked for to the device's ---------- */

/* m2 applied to what m1 made */
static unsigned mod_after(unsigned m1, unsigned m2)
{
    static const uint8_t neg[4] = { M_NEG, M_NONE, M_ABSNEG, M_ABS };

    switch (m2) {
    case M_NONE: return m1;
    case M_NEG: return neg[m1];
    case M_ABS: return M_ABS;
    default: return M_ABSNEG;
    }
}

static void compact(Ctx *c)
{
    size_t at = 0, i;

    for (i = 0; i < c->n_code; i++) {
        if (!c->code[i].dead) {
            c->code[at++] = c->code[i];
        }
    }
    c->n_code = at;
}

/* An if with nothing but copies into temporaries in its branches (a ?:,
 * the values that meet after it) is the copies made selections: no
 * branch, which a pixel shader pays for. */
static unsigned occurrences(const Insn *in, unsigned temp)
{
    unsigned k, n = in->dtype == T_TEMP && in->dnum == temp;

    for (k = 0; k < in->ns; k++) {
        n += in->s[k].type == T_TEMP && in->s[k].num == temp;
    }
    return n;
}

static void flatten_selections(Ctx *c)
{
    size_t n = c->n_code, i, j;
    uint32_t *occ = (uint32_t *)calloc(c->n_temps + 1, sizeof(uint32_t));

    if (!occ) {
        fail(c, "out of memory");
        return;
    }
    for (i = 0; i < n; i++) {
        const Insn *in = &c->code[i];
        unsigned k;

        if (in->dtype == T_TEMP) {
            occ[in->dnum]++;
        }
        for (k = 0; k < in->ns; k++) {
            if (in->s[k].type == T_TEMP) {
                occ[in->s[k].num]++;
            }
        }
    }
    for (i = 0; i < n; i++) {
        Insn *in = &c->code[i];
        size_t mid = 0, end = 0;
        Arg cond;
        int ok = 1, ne;

        if (in->op != D_IFC) {
            continue;
        }
        cond = in->s[0];
        ne = in->ctl == C_NE;
        for (j = i + 1; j < n && ok; j++) {
            Insn *b = &c->code[j];

            if (b->op == D_ENDIF) {
                end = j;
                break;
            }
            if (b->op == D_ELSE && !mid) {
                mid = j;
                continue;
            }
            ok = b->op == D_MOV && b->dtype == T_TEMP && b->s[0].rel != 1 &&
                 !(cond.type == T_TEMP && b->dnum == cond.num);
        }
        if (!ok || !end) {
            continue;
        }
        for (j = i + 1; j < end; j++) {
            Insn *b = &c->code[j];
            Arg val, old;
            /* whether this branch is the one a nonzero condition takes */
            int taken = (mid && j > mid) ? !ne : ne;
            unsigned k;
            size_t q, pair = 0;

            if (b->op != D_MOV || b->dead) {
                continue;
            }
            val = b->s[0];
            memset(&old, 0, sizeof(old));
            old.type = T_TEMP;
            old.num = b->dnum;
            for (k = 0; k < 4; k++) {
                /* (only what is written is read) */
                unsigned at = k;

                while (!((b->mask >> at) & 1)) {
                    at = (at + 1) & 3;
                }
                old.swz[k] = (uint8_t)at;
            }
            /* Both branches give it a value: one selection of the two,
             * where the other branch's copy is, if nothing between reads
             * or writes it or writes what this one copies. */
            for (q = j + 1; mid && j < mid && q < end; q++) {
                Insn *o = &c->code[q];

                if (o->op != D_MOV) {
                    continue;
                }
                if (q > mid && o->dnum == b->dnum && o->mask == b->mask &&
                    o->s[0].rel != 1) {
                    pair = q;
                    break;
                }
                if (o->dnum == b->dnum ||
                    (o->s[0].type == T_TEMP && o->s[0].num == b->dnum) ||
                    (val.type == T_TEMP && o->dnum == val.num)) {
                    break;
                }
            }
            if (pair) {
                old = c->code[pair].s[0];
                c->code[pair] = *b;
                b->dead = 1;
                b = &c->code[pair];
            } else {
                /* met nowhere but in this if: the copy as it is */
                unsigned inside = 0;

                for (q = i; q <= end; q++) {
                    inside += occurrences(&c->code[q], b->dnum);
                }
                if (inside == occ[b->dnum]) {
                    continue;
                }
            }
            b->ns = 3;
            if (c->stage == 0) {
                /* cmp: the second source where the first is not negative */
                b->op = D_CMP;
                b->s[0] = cond;
                b->s[0].mod = (uint8_t)mod_after(cond.mod, M_NEG);
                b->s[1] = taken ? old : val;
                b->s[2] = taken ? val : old;
            } else {
                /* (expand_selections makes it exact) */
                b->op = D_LRP;
                b->s[0] = cond;
                b->s[1] = taken ? val : old;
                b->s[2] = taken ? old : val;
            }
        }
        in->dead = 1;
        c->code[end].dead = 1;
        if (mid) {
            c->code[mid].dead = 1;
        }
        i = end;
    }
    free(occ);
    compact(c);
}

typedef struct CompDef {
    uint32_t insn;
    uint8_t count;
} CompDef;

/* Where a component of a temporary is written once, by a copy, it is
 * read from the copy's source instead; then what nothing reads goes
 * (assign_registers, which knows what is read later). */
static void fold_copies(Ctx *c)
{
    size_t n = c->n_code, i;
    unsigned nt = c->n_temps + 1, k, j;
    CompDef *defs = (CompDef *)calloc((size_t)nt * 4, sizeof(CompDef));

    if (!defs) {
        fail(c, "out of memory");
        return;
    }
    for (i = 0; i < n; i++) {
        Insn *in = &c->code[i];

        if (in->dtype != T_TEMP) {
            continue;
        }
        for (k = 0; k < 4; k++) {
            if ((in->mask >> k) & 1) {
                CompDef *d = &defs[in->dnum * 4u + k];

                d->insn = (uint32_t)i;
                if (d->count < 2) {
                    d->count++;
                }
            }
        }
    }
    for (i = 0; i < n; i++) {
        Insn *in = &c->code[i];

        if (in->op == D_TEXKILL) {
            continue;
        }
        for (k = 0; k < in->ns; k++) {
            Arg *a = &in->s[k], r;
            const Arg *first = NULL;
            int ok = 1;

            if (a->type != T_TEMP) {
                continue;
            }
            memset(&r, 0, sizeof(r));
            for (j = 0; j < 4 && ok; j++) {
                const CompDef *d = &defs[a->num * 4u + a->swz[j]];
                const Insn *m = &c->code[d->insn];
                const Arg *src = &m->s[0];

                if (d->count != 1 || m->op != D_MOV || d->insn >= i ||
                    src->rel == 1) {
                    ok = 0;
                    break;
                }
                if (src->type == T_TEMP) {
                    /* (a later write would change what the copy took) */
                    if (src->num == a->num ||
                        defs[src->num * 4u +
                             src->swz[a->swz[j]]].count != 1) {
                        ok = 0;
                        break;
                    }
                } else if (src->type != T_CONST && src->type != T_INPUT) {
                    ok = 0;
                    break;
                }
                if (!first) {
                    first = src;
                    r = *src;
                } else if (src->type != first->type ||
                           src->num != first->num ||
                           src->mod != first->mod ||
                           src->rel != first->rel) {
                    ok = 0;
                    break;
                }
                r.swz[j] = src->swz[a->swz[j]];
            }
            if (!ok) {
                continue;
            }
            r.mod = (uint8_t)mod_after(r.mod, a->mod);
            *a = r;
        }
    }
    free(defs);
}

typedef struct Fact {
    Arg src;          /* swz[0]: the component */
    uint32_t epoch;   /* valid while it is the walk's */
    uint32_t gen;     /* and the source's, if a temporary */
} Fact;

static int lit_value(Ctx *c, const Arg *a, unsigned k, float *f)
{
    if (a->type != T_CONST || a->rel != 2) {
        return 0;
    }
    *f = c->lit[a->num][a->swz[k]];
    if (a->mod == M_ABS || a->mod == M_ABSNEG) {
        *f = *f < 0 ? -*f : *f;
    }
    if (a->mod == M_NEG || a->mod == M_ABSNEG) {
        *f = -*f;
    }
    return 1;
}

/* Within a run of instructions with no branch in it: what each component
 * of a temporary is a copy of. Sources are read from what they copy, a
 * copy of a component onto itself goes, an instruction on literals alone
 * is its result, and an if on one keeps only the branch it takes. */
static void fold_local(Ctx *c)
{
    size_t n = c->n_code, i;
    unsigned nt = c->n_temps + 1, k, j;
    Fact *facts = (Fact *)calloc((size_t)nt * 4, sizeof(Fact));
    uint32_t *gen = (uint32_t *)calloc((size_t)nt * 4, sizeof(uint32_t));
    uint32_t epoch = 1;

    if (!facts || !gen) {
        fail(c, "out of memory");
        goto out;
    }
    for (i = 0; i < n && !c->failed; i++) {
        Insn *in = &c->code[i];
        Fact now[4];
        int have[4] = { 0, 0, 0, 0 };

        if (in->dead) {
            continue;
        }
        for (k = 0; k < in->ns && in->op != D_TEXKILL; k++) {
            Arg *a = &in->s[k], r;
            int ok = a->type == T_TEMP;

            memset(&r, 0, sizeof(r));
            for (j = 0; j < 4 && ok; j++) {
                const Fact *f = &facts[a->num * 4u + a->swz[j]];

                if (f->epoch != epoch ||
                    (f->src.type == T_TEMP &&
                     f->gen != gen[f->src.num * 4u + f->src.swz[0]])) {
                    ok = 0;
                    break;
                }
                if (!j) {
                    r = f->src;
                } else if (f->src.type != r.type || f->src.num != r.num ||
                           f->src.mod != r.mod || f->src.rel != r.rel) {
                    ok = 0;
                    break;
                }
                r.swz[j] = f->src.swz[0];
            }
            if (ok) {
                r.mod = (uint8_t)mod_after(r.mod, a->mod);
                *a = r;
            }
        }
        if (in->op == D_IFC) {
            float x, y;

            if (lit_value(c, &in->s[0], 0, &x) &&
                lit_value(c, &in->s[1], 0, &y)) {
                /* the branch not taken goes, with what is in it */
                int take = in->ctl == C_NE ? x != y : x == y;
                int depth = 0, drop = !take;
                size_t q;

                in->dead = 1;
                for (q = i + 1; q < n; q++) {
                    Insn *b = &c->code[q];

                    if (b->op == D_IFC) {
                        depth++;
                    } else if (b->op == D_ENDIF) {
                        if (!depth) {
                            b->dead = 1;
                            break;
                        }
                        depth--;
                    } else if (b->op == D_ELSE && !depth) {
                        b->dead = 1;
                        drop = take;
                        continue;
                    }
                    if (drop) {
                        b->dead = 1;
                    }
                }
                continue;
            }
        }
        if (in->op == D_REP || in->op == D_ENDREP || in->op == D_IFC ||
            in->op == D_ELSE || in->op == D_ENDIF || in->op == D_BREAK) {
            epoch++;
            continue;
        }
        if (in->dtype != T_TEMP) {
            continue;
        }
        /* a value against itself: known (no shader model 3 device is
         * held to tell a NaN) */
        if ((in->op == D_SLT || in->op == D_SGE) &&
            !memcmp(&in->s[0], &in->s[1], sizeof(Arg))) {
            uint32_t v[4];
            float r = in->op == D_SGE ? 1.0f : 0.0f;

            for (k = 0; k < 4; k++) {
                memcpy(&v[k], &r, 4);
            }
            in->op = D_MOV;
            in->ns = 1;
            in->s[0] = lit_arg(c, v);
        }
        /* a selection between a value and a copy of it selects nothing:
         * only the components that differ */
        if (in->op == D_LRP || in->op == D_CMP) {
            for (k = 0; k < 4; k++) {
                Arg side[2];

                if (!((in->mask >> k) & 1)) {
                    continue;
                }
                for (j = 0; j < 2; j++) {
                    const Arg *a = &in->s[1 + j];
                    const Fact *f = a->type == T_TEMP
                                  ? &facts[a->num * 4u + a->swz[k]] : NULL;

                    side[j] = *a;
                    side[j].swz[0] = a->swz[k];
                    if (f && f->epoch == epoch && a->mod == M_NONE &&
                        (f->src.type != T_TEMP ||
                         f->gen == gen[f->src.num * 4u + f->src.swz[0]])) {
                        side[j] = f->src;
                    }
                    side[j].swz[1] = side[j].swz[2] = side[j].swz[3] = 0;
                }
                if (!memcmp(&side[0], &side[1], sizeof(Arg)) &&
                    side[0].type == T_TEMP && side[0].num == in->dnum &&
                    side[0].swz[0] == k && side[0].mod == M_NONE) {
                    in->mask &= (uint8_t)~(1u << k);
                }
            }
            if (!in->mask) {
                in->dead = 1;
                continue;
            }
            for (k = 0; k < in->ns; k++) {
                for (j = 0; j < 4; j++) {
                    if (!((in->mask >> j) & 1)) {
                        unsigned q;

                        for (q = 0; q < 4; q++) {
                            if ((in->mask >> q) & 1) {
                                in->s[k].swz[j] = in->s[k].swz[q];
                                break;
                            }
                        }
                    }
                }
            }
        }
        /* literals in, a literal out */
        if (in->op == D_SLT || in->op == D_SGE || in->op == D_MUL ||
            in->op == D_ADD || in->op == D_MAX || in->op == D_MIN ||
            in->op == D_CMP || in->op == D_LRP) {
            uint32_t v[4] = { 0, 0, 0, 0 };
            int all = 1, first = -1;

            for (k = 0; k < 4 && all; k++) {
                float a = 0, b = 0, x = 0, r;

                if (!((in->mask >> k) & 1)) {
                    continue;
                }
                if ((in->op == D_CMP || in->op == D_LRP) &&
                    lit_value(c, &in->s[0], k, &a)) {
                    /* the selection is known: a copy of what it picks */
                    all = 0;
                    if (in->op == D_LRP && a != 0.0f && a != 1.0f) {
                        break;
                    }
                    for (j = k + 1; j < 4; j++) {
                        float o;

                        if (((in->mask >> j) & 1) &&
                            (!lit_value(c, &in->s[0], j, &o) || o != a)) {
                            break;
                        }
                    }
                    if (j == 4) {
                        int pick = in->op == D_CMP ? (a >= 0.0f ? 1 : 2)
                                                   : (a != 0.0f ? 1 : 2);

                        in->s[0] = in->s[pick];
                        in->op = D_MOV;
                        in->ns = 1;
                    }
                    break;
                }
                if (!lit_value(c, &in->s[0], k, &a) ||
                    !lit_value(c, &in->s[1], k, &b) ||
                    (in->ns > 2 && !lit_value(c, &in->s[2], k, &x))) {
                    all = 0;
                    break;
                }
                switch (in->op) {
                case D_SLT: r = a < b ? 1.0f : 0.0f; break;
                case D_SGE: r = a >= b ? 1.0f : 0.0f; break;
                case D_MUL: r = a * b; break;
                case D_ADD: r = a + b; break;
                case D_MAX: r = a > b ? a : b; break;
                case D_MIN: r = a < b ? a : b; break;
                default: all = 0; r = 0; break;
                }
                memcpy(&v[k], &r, 4);
                if (first < 0) {
                    first = (int)k;
                }
            }
            if (all && first >= 0) {
                for (k = 0; k < 4; k++) {
                    if (!((in->mask >> k) & 1)) {
                        v[k] = v[first];
                    }
                }
                in->op = D_MOV;
                in->ns = 1;
                in->s[0] = lit_arg(c, v);
            }
        }
        if (in->op == D_MOV && in->s[0].rel != 1 &&
            (in->s[0].type == T_TEMP || in->s[0].type == T_CONST ||
             in->s[0].type == T_INPUT)) {
            for (k = 0; k < 4; k++) {
                Arg src = in->s[0];

                if (!((in->mask >> k) & 1)) {
                    continue;
                }
                src.swz[0] = src.swz[k];
                if (src.type == T_TEMP && src.num == in->dnum &&
                    src.swz[0] == k && src.mod == M_NONE) {
                    in->mask &= (uint8_t)~(1u << k); /* onto itself */
                    continue;
                }
                now[k].src = src;
                now[k].epoch = epoch;
                now[k].gen = src.type == T_TEMP
                           ? gen[src.num * 4u + src.swz[0]] : 0;
                have[k] = 1;
            }
            if (!in->mask) {
                in->dead = 1;
                continue;
            }
            /* (the swizzle's unused places must name written ones) */
            for (k = 0; k < 4; k++) {
                if (!((in->mask >> k) & 1)) {
                    for (j = 0; j < 4; j++) {
                        if ((in->mask >> j) & 1) {
                            in->s[0].swz[k] = in->s[0].swz[j];
                            break;
                        }
                    }
                }
            }
        }
        for (k = 0; k < 4; k++) {
            if ((in->mask >> k) & 1) {
                gen[in->dnum * 4u + k]++;
                facts[in->dnum * 4u + k].epoch = 0;
            }
        }
        for (k = 0; k < 4; k++) {
            /* (a copy of itself as it was is no fact) */
            if (have[k] && !(now[k].src.type == T_TEMP &&
                             now[k].src.num == in->dnum &&
                             ((in->mask >> now[k].src.swz[0]) & 1))) {
                facts[in->dnum * 4u + k] = now[k];
            }
        }
    }
    compact(c);
out:
    free(facts);
    free(gen);
}

/* A vertex shader's selections, which the passes above keep as one lrp
 * each, as what the device is to run: a c + b (1 - c), each value as it
 * is. (A lerp between two values far apart would lose the smaller.) */
static void expand_selections(Ctx *c)
{
    size_t n = c->n_code, i, extra = 0, at;
    Insn *code;
    uint32_t one_bits = 0x3f800000u, v[4];
    Arg one;

    for (i = 0; i < n; i++) {
        extra += c->code[i].op == D_LRP ? 2 : 0;
    }
    if (!extra) {
        return;
    }
    code = (Insn *)malloc((n + extra) * sizeof(Insn));
    if (!code) {
        fail(c, "out of memory");
        return;
    }
    v[0] = v[1] = v[2] = v[3] = one_bits;
    one = lit_arg(c, v);
    for (i = 0, at = 0; i < n; i++) {
        Insn in = c->code[i], m;
        unsigned t, u, k;
        Arg ta, ua;

        if (in.op != D_LRP) {
            code[at++] = in;
            continue;
        }
        t = new_temps(c, 2);
        u = t + 1;
        memset(&ta, 0, sizeof(ta));
        ta.type = T_TEMP;
        for (k = 0; k < 4; k++) {
            /* (only what is written is read) */
            unsigned j = k;

            while (!((in.mask >> j) & 1)) {
                j = (j + 1) & 3;
            }
            ta.swz[k] = (uint8_t)j;
        }
        ua = ta;
        ta.num = (uint16_t)t;
        ua.num = (uint16_t)u;
        m = in;
        m.op = D_MUL;
        m.ns = 2;
        m.dtype = T_TEMP;
        m.dnum = (uint16_t)t;
        m.s[0] = in.s[1];
        m.s[1] = in.s[0];
        code[at++] = m;
        m.op = D_ADD;
        m.dnum = (uint16_t)u;
        m.s[0] = one;
        m.s[1] = in.s[0];
        m.s[1].mod = (uint8_t)mod_after(in.s[0].mod, M_NEG);
        code[at++] = m;
        m = in;
        m.op = D_MAD;
        m.s[0] = in.s[2];
        m.s[1] = ua;
        m.s[2] = ta;
        code[at++] = m;
    }
    free(c->code);
    c->code = code;
    c->n_code = c->cap_code = at;
}

typedef struct Live {
    int first, last;
    uint8_t width, whole;
    int8_t phys, at;
} Live;

/* sources read where they are, whatever the destination's components */
static int positional(unsigned op)
{
    return op == D_DP3 || op == D_DP4 || op == D_DP2ADD || op == D_TEX ||
           op == D_TEXLDL || op == D_SINCOS || op == D_RCP || op == D_RSQ ||
           op == D_EXP || op == D_LOG || op == D_MOVA || op == D_IFC ||
           op == D_TEXKILL || op == D_REP;
}

typedef struct Flow {
    Ctx *c;
    Live *lv;
    int *open;       /* endif, endrep: the if, rep they close */
    int *mid;        /* endif: its else, or -1 */
    unsigned nt;
    uint8_t *exits[MAX_LOOP_DEPTH + 1]; /* live after each open loop */
    unsigned n_exits;
    int failed;
} Flow;

static uint8_t *live_copy(Flow *f, const uint8_t *from)
{
    uint8_t *p = (uint8_t *)malloc(f->nt);

    if (!p) {
        f->failed = 1;
        return NULL;
    }
    memcpy(p, from, f->nt);
    return p;
}

static void live_uses(Flow *f, const Insn *in, int at, uint8_t *live,
                      int final)
{
    unsigned k, j;

    for (k = 0; k < in->ns; k++) {
        if (in->s[k].type == T_TEMP) {
            Live *l = &f->lv[in->s[k].num];

            for (j = 0; j < 4; j++) {
                live[in->s[k].num] |= (uint8_t)(1u << in->s[k].swz[j]);
            }
            if (final && l->last < at) {
                l->last = at;
            }
        }
    }
}

/* Which components of which temporaries are read later, from the
 * instruction before hi back to lo: live comes as what is after hi and
 * leaves as what is before lo. The first and last instruction each is
 * live at is kept, and an instruction whose result nothing reads later
 * is marked dead: on the final walk, which a loop's body gets second,
 * with what the first found live at its top also live at its end. */
static void live_walk(Flow *f, int lo, int hi, uint8_t *live, int final)
{
    int i = hi - 1;

    while (i >= lo && !f->failed) {
        const Insn *in = &f->c->code[i];
        unsigned k;

        if (in->op == D_ENDIF) {
            int s = f->open[i], m = f->mid[i];
            uint8_t *end = live_copy(f, live);

            if (!end) {
                return;
            }
            if (m >= 0) {
                uint8_t *other;

                live_walk(f, m + 1, i, live, final);
                other = live_copy(f, live);
                if (!other) {
                    free(end);
                    return;
                }
                memcpy(live, end, f->nt);
                live_walk(f, s + 1, m, live, final);
                for (k = 0; k < f->nt; k++) {
                    live[k] |= other[k];
                }
                free(other);
            } else {
                live_walk(f, s + 1, i, live, final);
                for (k = 0; k < f->nt; k++) {
                    live[k] |= end[k];
                }
            }
            free(end);
            live_uses(f, &f->c->code[s], s, live, final);
            i = s - 1;
            continue;
        }
        if (in->op == D_ENDREP) {
            int s = f->open[i];
            uint8_t *exit_ = live_copy(f, live);

            if (!exit_ || f->n_exits > MAX_LOOP_DEPTH) {
                f->failed = 1;
                free(exit_);
                return;
            }
            f->exits[f->n_exits++] = exit_;
            live_walk(f, s + 1, i, live, 0);
            for (k = 0; k < f->nt; k++) {
                if (final && live[k] && f->lv[k].last < i) {
                    f->lv[k].last = i;
                }
                live[k] |= exit_[k];
            }
            live_walk(f, s + 1, i, live, final);
            for (k = 0; k < f->nt; k++) {
                live[k] |= exit_[k];
            }
            f->n_exits--;
            free(exit_);
            i = s - 1;
            continue;
        }
        if (in->op == D_BREAK && f->n_exits) {
            memcpy(live, f->exits[f->n_exits - 1], f->nt);
            i--;
            continue;
        }
        if (in->dtype == T_TEMP) {
            Live *l = &f->lv[in->dnum];

            if (final && !(live[in->dnum] & in->mask)) {
                f->c->code[i].dead = 1;
                i--;
                continue;
            }
            live[in->dnum] &= (uint8_t)~in->mask;
            if (final) {
                if (l->first < 0 || l->first > i) {
                    l->first = i;
                }
                if (l->last < i) {
                    l->last = i;
                }
            }
        }
        live_uses(f, in, i, live, final);
        i--;
    }
}

/* Each temporary to components of a register for as long as it is read:
 * a scalar takes one, so four of them share a register. */
static void assign_registers(Ctx *c)
{
    size_t n = c->n_code, i;
    unsigned nt = c->n_temps + 1, k, used = 0;
    Live *lv = (Live *)calloc(nt, sizeof(Live));
    int *lstart = (int *)malloc((n + 1) * sizeof(int));
    int *lend = (int *)malloc((n + 1) * sizeof(int));
    int *stack = (int *)malloc((n + 1) * sizeof(int));
    uint32_t *order = (uint32_t *)malloc(nt * sizeof(uint32_t));
    int busy[MAX_TEMPS][4];
    unsigned sp = 0, no = 0;

    if (!lv || !lstart || !lend || !stack || !order) {
        fail(c, "out of memory");
        goto out;
    }
    for (k = 0; k < nt; k++) {
        lv[k].first = -1;
        lv[k].last = -1;
        lv[k].phys = -1;
    }
    for (i = 0; i < n; i++) {
        Insn *in = &c->code[i];
        unsigned j;

        /* (lstart: what an endif or endrep closes; lend: an endif's else) */
        lstart[i] = lend[i] = -1;
        if (in->op == D_REP || in->op == D_IFC) {
            stack[sp++] = (int)i;
        } else if (in->op == D_ELSE && sp) {
            lend[stack[sp - 1]] = (int)i;
        } else if ((in->op == D_ENDREP || in->op == D_ENDIF) && sp) {
            int o = stack[--sp];

            lstart[i] = o;
            if (in->op == D_ENDIF) {
                int m = lend[o];

                lend[o] = -1;
                lend[i] = m;
            }
        }
        for (k = 0; k < in->ns; k++) {
            if (in->s[k].type == T_TEMP) {
                Live *l = &lv[in->s[k].num];

                for (j = 0; j < 4; j++) {
                    if ((unsigned)in->s[k].swz[j] + 1 > l->width) {
                        l->width = (uint8_t)(in->s[k].swz[j] + 1);
                    }
                }
                if (in->op == D_TEXKILL) {
                    l->whole = 1;
                }
            }
        }
        if (in->dtype == T_TEMP) {
            Live *l = &lv[in->dnum];

            for (j = 0; j < 4; j++) {
                if (((in->mask >> j) & 1) && j + 1 > l->width) {
                    l->width = (uint8_t)(j + 1);
                }
            }
            /* written whole, or where the instruction puts its results */
            if (in->op == D_TEX || in->op == D_TEXLDL ||
                in->op == D_SINCOS) {
                l->whole = 1;
            }
        }
    }
    {
        Flow f;
        uint8_t *live = (uint8_t *)calloc(nt, 1);

        memset(&f, 0, sizeof(f));
        f.c = c;
        f.lv = lv;
        f.open = lstart;
        f.mid = lend;
        f.nt = nt;
        if (live) {
            live_walk(&f, 0, (int)n, live, 1);
        }
        if (!live || f.failed) {
            free(live);
            fail(c, "out of memory");
            goto out;
        }
        /* read with nothing written before: from the start */
        for (k = 0; k < nt; k++) {
            if (live[k]) {
                lv[k].first = 0;
            }
        }
        free(live);
    }
    for (k = 0; k < nt; k++) {
        Live *l = &lv[k];

        if (l->first < 0) {
            continue;
        }
        if (l->whole || !l->width) {
            l->width = 4;
        }
        order[no++] = k;
    }
    /* by where they start: insertion keeps the walk's order mostly */
    {
        unsigned a, b;

        for (a = 1; a < no; a++) {
            uint32_t t = order[a];

            for (b = a; b > 0 && lv[order[b - 1]].first > lv[t].first; b--) {
                order[b] = order[b - 1];
            }
            order[b] = t;
        }
    }
    for (k = 0; k < MAX_TEMPS; k++) {
        busy[k][0] = busy[k][1] = busy[k][2] = busy[k][3] = -1;
    }
    for (k = 0; k < no; k++) {
        Live *l = &lv[order[k]];
        unsigned r, o = 0, j;
        int found = 0;

        for (r = 0; r < MAX_TEMPS && !found; r++) {
            for (o = 0; o + l->width <= 4 && !found; o++) {
                found = 1;
                for (j = o; j < (unsigned)(o + l->width); j++) {
                    found &= busy[r][j] < l->first;
                }
                if (found) {
                    break;
                }
            }
            if (found) {
                break;
            }
        }
        if (!found) {
            fail(c, "more than %u registers of values live at once",
                 MAX_TEMPS);
            goto out;
        }
        for (j = o; j < (unsigned)(o + l->width); j++) {
            busy[r][j] = l->last;
        }
        l->phys = (int8_t)r;
        l->at = (int8_t)o;
        if (r + 1 > used) {
            used = r + 1;
        }
    }
    for (i = 0; i < n; i++) {
        Insn *in = &c->code[i];
        unsigned od = 0, j;
        int pos = positional(in->op);

        if (in->dead) {
            continue;
        }
        if (in->dtype == T_TEMP) {
            Live *l = &lv[in->dnum];

            od = (unsigned)l->at;
            in->dnum = (uint16_t)l->phys;
            in->mask = (uint8_t)(in->mask << od);
        }
        for (k = 0; k < in->ns; k++) {
            Arg *a = &in->s[k];
            unsigned os = 0;
            uint8_t z[4];

            if (a->type == T_TEMP) {
                os = (unsigned)lv[a->num].at;
                a->num = (uint16_t)lv[a->num].phys;
            }
            if (a->type == T_SAMPLER || a->type == T_CONSTINT) {
                continue;
            }
            for (j = 0; j < 4; j++) {
                unsigned from = pos || j < od ? (pos ? j : 0) : j - od;

                z[j] = (uint8_t)(a->swz[from] + os);
            }
            memcpy(a->swz, z, 4);
        }
    }
    c->out->temps = used;
out:
    free(lv);
    free(lstart);
    free(lend);
    free(stack);
    free(order);
}

/* Every temporary that is met its own register, in the order met */
static void number_plain(Ctx *c)
{
    unsigned nt = c->n_temps + 1, next = 0, k;
    uint16_t *to = (uint16_t *)malloc(nt * sizeof(uint16_t));
    size_t i;

    if (!to) {
        fail(c, "out of memory");
        return;
    }
    memset(to, 0xff, nt * sizeof(uint16_t));
    for (i = 0; i < c->n_code && !c->failed; i++) {
        Insn *in = &c->code[i];

        for (k = 0; k <= in->ns; k++) {
            uint16_t *num = k < in->ns ? &in->s[k].num : &in->dnum;
            unsigned type = k < in->ns ? in->s[k].type : in->dtype;

            if (type != T_TEMP) {
                continue;
            }
            if (to[*num] == 0xffff) {
                if (next == 0x7ff) {
                    fail(c, "plain: more temporaries than a token numbers");
                    break;
                }
                to[*num] = (uint16_t)next++;
            }
            *num = to[*num];
        }
    }
    c->out->temps = next;
    free(to);
}

/* --- The token stream ------------------------------------------------------ */

typedef struct Buf {
    uint32_t *p;
    size_t n, cap;
    int failed;
} Buf;

static void b_tok(Buf *b, uint32_t v)
{
    if (b->n == b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 1024;
        uint32_t *p = (uint32_t *)realloc(b->p, cap * sizeof(uint32_t));

        if (!p) {
            b->failed = 1;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    b->p[b->n++] = v;
}

static uint32_t reg_bits(unsigned type, unsigned num)
{
    unsigned t = reg_type[type];

    return 0x80000000u | (num & 0x7ff) | ((uint32_t)(t & 7) << 28) |
           ((uint32_t)(t & 0x18) << 8);
}

static void b_src(Buf *b, const Arg *a, unsigned lit_base, unsigned hp,
                  const uint16_t *map)
{
    static const uint8_t mod[4] = { 0, 1, 0xb, 0xc };
    unsigned num = a->num;
    uint32_t t;

    if (a->type == T_CONST) {
        if (a->rel == 2) {
            num += lit_base;
        } else if (num == REG_HALFPIXEL) {
            num = hp;
        } else if (map) {
            num = map[num];
        }
    }
    t = reg_bits(a->type, num) | ((uint32_t)a->swz[0] << 16) |
        ((uint32_t)a->swz[1] << 18) | ((uint32_t)a->swz[2] << 20) |
        ((uint32_t)a->swz[3] << 22) | ((uint32_t)mod[a->mod & 3] << 24);
    if (a->rel == 1) {
        b_tok(b, t | (1u << 13));
        b_tok(b, reg_bits(T_ADDR, 0));
    } else {
        b_tok(b, t);
    }
}

static void b_dcl(Buf *b, uint32_t what, unsigned type, unsigned num,
                  unsigned mask)
{
    b_tok(b, D_DCL | (2u << 24));
    b_tok(b, 0x80000000u | what);
    b_tok(b, reg_bits(type, num) | ((uint32_t)mask << 16));
}

static void encode(Ctx *c, Buf *b)
{
    unsigned block = c->out->cb_bytes / 16, cb_regs = 0, hp, total, i, k;
    unsigned count = 0;
    size_t at;

    /* the block's registers that are read, one after the other */
    for (at = 0; at < c->n_code && c->out->cb_map; at++) {
        const Insn *in = &c->code[at];

        for (k = 0; k < in->ns && !in->dead; k++) {
            if (in->s[k].type == T_CONST && in->s[k].rel == 0 &&
                in->s[k].num < block) {
                c->cb_used[in->s[k].num] = 1;
            }
        }
    }
    for (i = 0; i < block; i++) {
        c->out->cb_map[i] = c->cb_used[i] ? (uint16_t)cb_regs++ : 0xffff;
    }
    hp = cb_regs + c->n_lit;
    total = hp + (c->use_hp ? 1 : 0);
    if (total > (c->stage == 1 ? 256u : 224u)) {
        fail(c, "%u constant registers", total);
        return;
    }
    if (c->max_if > MAX_IF_DEPTH || c->max_loop > MAX_LOOP_DEPTH) {
        fail(c, "flow control %u deep, loops %u", c->max_if, c->max_loop);
        return;
    }
    c->out->cb_regs = cb_regs;
    c->out->const_regs = total;
    c->out->halfpixel_reg = c->use_hp ? (int)hp : -1;
    b_tok(b, c->stage == 1 ? 0xfffe0300u : 0xffff0300u);
    if (c->stage == 1) {
        for (i = 0; i < 16; i++) {
            if (c->out->input_mask & (1u << i)) {
                b_dcl(b, 5 | (i << 16), T_INPUT, i, 0xf);
            }
        }
        b_dcl(b, 0, T_OUTPUT, 0, 0xf);
        for (i = 0; i < c->n_out; i++) {
            b_dcl(b, c->out_sem[i].usage |
                     ((uint32_t)c->out_sem[i].index << 16),
                  T_OUTPUT, 1 + i, 0xf);
        }
    } else {
        for (i = 0; i < c->n_in; i++) {
            b_dcl(b, c->in[i].usage | ((uint32_t)c->in[i].index << 16),
                  T_INPUT, i, 0xf);
        }
        if (c->use_vpos) {
            b_dcl(b, 0, T_MISC, 0, 0x3);
        }
        if (c->use_vface) {
            b_dcl(b, 0, T_MISC, 1, 0xf);
        }
        for (i = 0; i < SPV_SM3_MAX_TEX; i++) {
            if (c->out->tex_mask & (1u << i)) {
                b_dcl(b, (uint32_t)c->out->tex_dim[i] << 27, T_SAMPLER, i,
                      0xf);
            }
        }
    }
    for (i = 0; i < c->n_lit; i++) {
        b_tok(b, D_DEF | (5u << 24));
        b_tok(b, reg_bits(T_CONST, cb_regs + i) | 0xf0000u);
        for (k = 0; k < 4; k++) {
            uint32_t v = 0;

            if (k < c->lit_n[i]) {
                memcpy(&v, &c->lit[i][k], 4);
            }
            b_tok(b, v);
        }
    }
    /* the count of every loop: each leaves by its own condition */
    b_tok(b, D_DEFI | (5u << 24));
    b_tok(b, reg_bits(T_CONSTINT, 0) | 0xf0000u);
    b_tok(b, 255);
    b_tok(b, 0);
    b_tok(b, 0);
    b_tok(b, 0);
    for (at = 0; at < c->n_code; at++) {
        const Insn *in = &c->code[at];
        unsigned len = (in->dtype != T_NULL ? 1 : 0);

        if (in->dead) {
            continue;
        }
        count++;

        for (k = 0; k < in->ns; k++) {
            len += in->s[k].rel == 1 ? 2 : 1;
        }
        b_tok(b, in->op | ((uint32_t)in->ctl << 16) | (len << 24));
        if (in->op == D_TEXKILL) {
            b_tok(b, reg_bits(T_TEMP, in->s[0].num) | 0xf0000u);
            continue;
        }
        if (in->dtype != T_NULL) {
            b_tok(b, reg_bits(in->dtype, in->dnum) |
                     ((uint32_t)in->mask << 16));
        }
        for (k = 0; k < in->ns; k++) {
            b_src(b, &in->s[k], cb_regs, hp, c->out->cb_map);
        }
    }
    b_tok(b, 0x0000ffffu);
    c->out->instructions = count;
}

void spv_sm3_free(SpvSm3Result *r)
{
    free(r->tokens);
    free(r->cb_int);
    free(r->cb_map);
    r->tokens = NULL;
    r->cb_int = NULL;
    r->cb_map = NULL;
}

int spv_to_sm3(const uint32_t *words, size_t num_words, SpvSm3Result *out)
{
    return spv_to_sm3_flags(words, num_words, out, 0);
}

int spv_to_sm3_flags(const uint32_t *words, size_t num_words,
                     SpvSm3Result *out, unsigned flags)
{
    Ctx ctx;
    Ctx *c = &ctx;
    Buf b;
    uint32_t i;

    memset(out, 0, sizeof(*out));
    memset(c, 0, sizeof(*c));
    memset(&b, 0, sizeof(b));
    c->out = out;
    out->halfpixel_reg = -1;
    if (num_words < 5 || words[0] != SpvMagicNumber) {
        fail(c, "not a SPIR-V module");
        return 0;
    }
    c->bound = words[3];
    c->w = words + 5;
    c->end = words + num_words;
    c->ids = (Id *)calloc(c->bound + 1, sizeof(Id));
    if (!c->ids) {
        fail(c, "out of memory");
        return 0;
    }
    for (i = 0; i < c->bound; i++) {
        c->ids[i].location = c->ids[i].binding = c->ids[i].builtin = -1;
        c->ids[i].reg = c->ids[i].ref = c->ids[i].retreg = -1;
    }
    {
        Ref none;

        memset(&none, 0, sizeof(none));
        none.space = RS_NONE;
        none.dyn = none.dcomp = -1;
        new_ref(c, &none);
    }
    if (setup(c)) {
        if (c->stage == 2) {
            fail(c, "a geometry shader: shader model 3 has none");
        }
        emit_entry(c);
    }
    if (!c->failed && !(flags & SPV_SM3_PLAIN)) {
        flatten_selections(c);
        fold_copies(c);
        fold_local(c);
        flatten_selections(c);
        fold_local(c);
    }
    if (!c->failed) {
        expand_selections(c);
    }
    if (!c->failed && !(flags & SPV_SM3_PLAIN)) {
        assign_registers(c);
    } else if (!c->failed) {
        number_plain(c);
    }
    if (!c->failed) {
        encode(c, &b);
        if (b.failed) {
            fail(c, "out of memory");
        }
    }
    if (!c->failed) {
        out->tokens = b.p;
        out->num_tokens = b.n;
        b.p = NULL;
    } else {
        free(out->cb_int);
        free(out->cb_map);
        out->cb_int = NULL;
        out->cb_map = NULL;
    }
    free(b.p);
    free(c->ids);
    free(c->mdec);
    free(c->refs);
    free(c->blocks);
    free(c->code);
    free(c->cb_used);
    return !c->failed;
}
