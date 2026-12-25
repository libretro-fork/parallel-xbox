/*
 * SPIR-V to DXBC (Shader Model 5.0). See spv-dxbc.h.
 *
 * Every SPIR-V result lives in temporaries of its own (a matrix or an
 * aggregate in consecutive ones); nothing is reused, the driver's
 * compiler does that. Calls are expanded in place, inside a loop that
 * runs once so that a return is a break: translators of DXBC (and so
 * possibly drivers) do not all take subroutines. Structured control flow
 * is rebuilt from
 * the merge instructions; a switch becomes a chain of ifs so that a break
 * always means the innermost loop.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spv-dxbc.h"
#include "spv-printf.h"
#include <spirv/unified1/spirv.h>

/* --- DXBC opcodes and operand types --------------------------------- */

enum {
    X_ADD = 0, X_AND = 1, X_BREAK = 2, X_CONTINUE = 7,
    X_CUT = 9, X_DERIV_RTX = 11, X_DERIV_RTY = 12, X_DISCARD = 13,
    X_DIV = 14, X_DP2 = 15, X_DP3 = 16, X_DP4 = 17, X_ELSE = 18,
    X_EMIT = 19, X_ENDIF = 21, X_ENDLOOP = 22, X_EQ = 24, X_EXP = 25,
    X_FRC = 26, X_FTOI = 27, X_FTOU = 28, X_GE = 29, X_IADD = 30,
    X_IF = 31, X_IEQ = 32, X_IGE = 33, X_ILT = 34, X_IMAX = 36,
    X_IMIN = 37, X_IMUL = 38, X_INE = 39, X_INEG = 40, X_ISHL = 41,
    X_ISHR = 42, X_ITOF = 43, X_LD = 45, X_LOG = 47,
    X_LOOP = 48, X_LT = 49, X_MAD = 50, X_MIN = 51, X_MAX = 52,
    X_MOV = 54, X_MOVC = 55, X_MUL = 56, X_NE = 57, X_NOT = 59,
    X_OR = 60, X_RESINFO = 61, X_RET = 62, X_ROUND_NE = 64,
    X_ROUND_NI = 65, X_ROUND_PI = 66, X_ROUND_Z = 67, X_RSQ = 68,
    X_SAMPLE = 69, X_SAMPLE_L = 72, X_SAMPLE_B = 74, X_SQRT = 75,
    X_SINCOS = 77, X_UDIV = 78, X_ULT = 79, X_UGE = 80, X_UMAX = 83,
    X_UMIN = 84, X_USHR = 85, X_UTOF = 86, X_XOR = 87,
    X_DCL_RESOURCE = 88, X_DCL_CONSTANT_BUFFER = 89, X_DCL_SAMPLER = 90,
    X_DCL_GS_OUTPUT_TOPOLOGY = 92, X_DCL_GS_INPUT_PRIMITIVE = 93,
    X_DCL_MAX_OUTPUT_VERTEX_COUNT = 94, X_DCL_INPUT = 95,
    X_DCL_INPUT_SGV = 96, X_DCL_INPUT_SIV = 97, X_DCL_INPUT_PS = 98,
    X_DCL_INPUT_PS_SGV = 99, X_DCL_INPUT_PS_SIV = 100, X_DCL_OUTPUT = 101,
    X_DCL_OUTPUT_SIV = 103, X_DCL_TEMPS = 104,
    X_DCL_INDEXABLE_TEMP = 105, X_DCL_GLOBAL_FLAGS = 106, X_LOD = 108,
    X_GATHER4 = 109, X_COUNTBITS = 134, X_UBFE = 138, X_IBFE = 139,
    X_BFI = 140
};

enum {
    T_TEMP = 0, T_INPUT = 1, T_OUTPUT = 2, T_XTEMP = 3, T_IMM = 4,
    T_SAMPLER = 6, T_RESOURCE = 7, T_CB = 8,
    T_ODEPTH = 12, T_NULL = 13, T_ODEPTH_GE = 38
};

enum { M_NONE = 0, M_NEG = 1, M_ABS = 2 };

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

/* Registers the stages agree on */
#define REG_POSITION   0
#define REG_VARYING(l) (1u + (l))
#define REG_FRONTFACE  30u
#define REG_VERTEXID   16u
#define MAX_VARYING    28u

/* --- The checksum ---------------------------------------------------- */

static uint32_t rol32(uint32_t v, unsigned s)
{
    return (v << s) | (v >> (32 - s));
}

static void md5_block(uint32_t st[4], const uint8_t *p)
{
    static const uint8_t sh[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
    };
    static const uint32_t k[64] = {
        0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu,
        0x4787c62au, 0xa8304613u, 0xfd469501u, 0x698098d8u, 0x8b44f7afu,
        0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu,
        0x49b40821u, 0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
        0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u, 0x21e1cde6u,
        0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u,
        0x676f02d9u, 0x8d2a4c8au, 0xfffa3942u, 0x8771f681u, 0x6d9d6122u,
        0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
        0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u,
        0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u, 0xf4292244u, 0x432aff97u,
        0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du,
        0x85845dd1u, 0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
        0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u
    };
    uint32_t m[16], a = st[0], b = st[1], c = st[2], d = st[3];
    unsigned i;

    for (i = 0; i < 16; i++) {
        m[i] = (uint32_t)p[i * 4] | ((uint32_t)p[i * 4 + 1] << 8) |
               ((uint32_t)p[i * 4 + 2] << 16) |
               ((uint32_t)p[i * 4 + 3] << 24);
    }
    for (i = 0; i < 64; i++) {
        uint32_t f, t;
        unsigned g;

        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) & 15;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) & 15;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) & 15;
        }
        t = d;
        d = c;
        c = b;
        b = b + rol32(a + f + k[i] + m[g], sh[i]);
        a = t;
    }
    st[0] += a;
    st[1] += b;
    st[2] += c;
    st[3] += d;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* MD5's rounds over the data with Direct3D's own final padding */
void spv_dxbc_checksum(const uint8_t *data, size_t size, uint8_t out[16])
{
    uint32_t st[4];
    uint8_t blk[128];
    size_t full = size / 64, left = size % 64, i;
    uint32_t bits = (uint32_t)(size * 8);

    st[0] = 0x67452301u;
    st[1] = 0xefcdab89u;
    st[2] = 0x98badcfeu;
    st[3] = 0x10325476u;
    for (i = 0; i < full; i++) {
        md5_block(st, data + i * 64);
    }
    memset(blk, 0, sizeof(blk));
    if (left >= 56) {
        memcpy(blk, data + full * 64, left);
        blk[left] = 0x80;
        md5_block(st, blk);
        memset(blk, 0, 64);
        put32(blk, bits);
        put32(blk + 60, (bits >> 2) | 1);
        md5_block(st, blk);
    } else {
        put32(blk, bits);
        memcpy(blk + 4, data + full * 64, left);
        blk[4 + left] = 0x80;
        put32(blk + 60, (bits >> 2) | 1);
        md5_block(st, blk);
    }
    for (i = 0; i < 4; i++) {
        put32(out + i * 4, st[i]);
    }
}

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
    RS_TEMP, RS_XTEMP, RS_INPUT, RS_GSIN, RS_CB, RS_SAMPLER, RS_ONE, RS_NONE
};

typedef struct Ref {
    uint8_t space;
    uint8_t has_comp, comp;
    uint8_t fragcoord, flip_in;
    uint32_t type;   /* pointee */
    uint32_t base;   /* temp, x array, input register, cb slot, binding */
    uint32_t off;    /* registers (temps, inputs) or bytes (cb) */
    int dyn;         /* temp whose .x adds to the element/row index */
    int dcomp;       /* temp whose .x selects the component, or -1 */
    int vdyn;        /* GS: temp whose .x is the vertex; -1: vtx */
    uint32_t vtx;
    uint32_t cbtype; /* cb: the type off is relative to the start of */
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

typedef struct Sig {
    const char *name;
    uint32_t index, sysval, ctype, reg, mask, rw;
} Sig;

typedef struct OutVar {
    uint32_t var;
    int reg;       /* shadow temp */
} OutVar;

typedef struct Loop {
    uint32_t header, merge, cont;
} Loop;

/* a function being emitted: the entry point, or a call expanded in it */
typedef struct Frame {
    uint32_t func;
    unsigned loop_base; /* loops open when its body starts */
    int flag;           /* temp set by a return inside its own loops */
    int nested_ret;
} Frame;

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
    uint32_t *code;
    size_t n_code, cap_code;
    uint32_t *dcl;
    size_t n_dcl, cap_dcl;
    int in_dcl;
    unsigned n_temps, n_xtemps, n_labels;
    uint32_t model, entry;
    int stage;           /* 0 pixel, 1 vertex, 2 geometry */
    uint32_t gs_in_prim, gs_out_topo, gs_max_verts, gs_in_verts;
    int depth_ge; /* the depth is never in front of the rasterizer's */
    Sig isig[40], osig[40];
    unsigned n_isig, n_osig;
    OutVar outs[40];
    unsigned n_outs;
    Loop loops[16];
    unsigned n_loops;
    Frame frames[8];
    unsigned n_frames;
    uint32_t cb_dyn;     /* slots indexed dynamically */
    uint32_t in_decl[32]; /* input registers declared: component masks */
    int failed;
    SpvDxbcResult *out;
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

/* --- Token output ------------------------------------------------------ */

static void tok(Ctx *c, uint32_t v)
{
    uint32_t **buf = c->in_dcl ? &c->dcl : &c->code;
    size_t *n = c->in_dcl ? &c->n_dcl : &c->n_code;
    size_t *cap = c->in_dcl ? &c->cap_dcl : &c->cap_code;

    if (*n == *cap) {
        size_t nc = *cap ? *cap * 2 : 1024;
        uint32_t *p = (uint32_t *)realloc(*buf, nc * sizeof(uint32_t));

        if (!p) {
            fail(c, "out of memory");
            return;
        }
        *buf = p;
        *cap = nc;
    }
    (*buf)[(*n)++] = v;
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
    if (o.type == T_IMM && mod == M_NEG) {
        /* callers negate float immediates only */
        unsigned i;

        for (i = 0; i < 4; i++) {
            o.imm[i] ^= 0x80000000u;
        }
        return o;
    }
    o.mod = (uint8_t)mod;
    return o;
}

static Op op_fixed(Op o)
{
    o.fixed = 1;
    return o;
}

static Op op_one(Op o)
{
    o.one = 1;
    return o;
}

static unsigned op_len(const Op *o)
{
    unsigned n = 1, i;

    if (o->mod) {
        n++;
    }
    if (o->type == T_IMM) {
        return n + (o->one ? 1 : 4);
    }
    for (i = 0; i < o->ndim; i++) {
        n += o->rel[i] >= 0 ? (o->idx[i] ? 3 : 2) : 1;
    }
    return n;
}

/* first/count: the destination's components this source feeds */
static void put_src(Ctx *c, const Op *o, unsigned first, unsigned count)
{
    uint32_t t = (uint32_t)o->type << 12;
    uint8_t pos[4];
    uint32_t pimm[4];
    unsigned i;

    for (i = 0; i < 4; i++) {
        unsigned l = o->fixed ? i
                   : (i >= first && i < first + count ? i - first : 0);

        if (l >= 4) {
            l = 3;
        }
        pos[i] = o->comp[l];
        pimm[i] = o->imm[l];
    }
    if (o->mod) {
        t |= 0x80000000u;
    }
    if (o->type == T_IMM) {
        if (o->one) {
            tok(c, t | 1);
            if (o->mod) {
                tok(c, 1 | ((uint32_t)o->mod << 6));
            }
            tok(c, o->imm[0]);
        } else {
            tok(c, t | 2);
            if (o->mod) {
                tok(c, 1 | ((uint32_t)o->mod << 6));
            }
            for (i = 0; i < 4; i++) {
                tok(c, pimm[i]);
            }
        }
        return;
    }
    if (o->nocomp) {
        /* nothing */
    } else if (o->one) {
        t |= 2 | (2u << 2) | ((uint32_t)o->comp[0] << 4);
    } else {
        t |= 2 | (1u << 2) | ((uint32_t)pos[0] << 4) |
             ((uint32_t)pos[1] << 6) | ((uint32_t)pos[2] << 8) |
             ((uint32_t)pos[3] << 10);
    }
    t |= (uint32_t)o->ndim << 20;
    for (i = 0; i < o->ndim; i++) {
        unsigned rep = o->rel[i] >= 0 ? (o->idx[i] ? 3 : 2) : 0;

        t |= rep << (22 + 3 * i);
    }
    tok(c, t);
    if (o->mod) {
        tok(c, 1 | ((uint32_t)o->mod << 6));
    }
    for (i = 0; i < o->ndim; i++) {
        if (o->rel[i] < 0 || o->idx[i]) {
            tok(c, o->idx[i]);
        }
        if (o->rel[i] >= 0) {
            /* r<rel>.x, select mode */
            tok(c, 2 | (2u << 2) | ((uint32_t)T_TEMP << 12) | (1u << 20));
            tok(c, (uint32_t)o->rel[i]);
        }
    }
}

static void put_dst(Ctx *c, const Op *o, unsigned mask)
{
    uint32_t t = (uint32_t)o->type << 12;
    unsigned i;

    if (o->type == T_NULL) {
        tok(c, t);
        return;
    }
    if (o->type == T_ODEPTH || o->type == T_ODEPTH_GE) {
        tok(c, t | 1);
        return;
    }
    t |= 2 | (mask << 4) | ((uint32_t)o->ndim << 20);
    for (i = 0; i < o->ndim; i++) {
        unsigned rep = o->rel[i] >= 0 ? (o->idx[i] ? 3 : 2) : 0;

        t |= rep << (22 + 3 * i);
    }
    tok(c, t);
    for (i = 0; i < o->ndim; i++) {
        if (o->rel[i] < 0 || o->idx[i]) {
            tok(c, o->idx[i]);
        }
        if (o->rel[i] >= 0) {
            tok(c, 2 | (2u << 2) | ((uint32_t)T_TEMP << 12) | (1u << 20));
            tok(c, (uint32_t)o->rel[i]);
        }
    }
}

static unsigned dst_len(const Op *o)
{
    unsigned n = 1, i;

    if (o->type == T_NULL || o->type == T_ODEPTH ||
        o->type == T_ODEPTH_GE) {
        return 1;
    }
    for (i = 0; i < o->ndim; i++) {
        n += o->rel[i] >= 0 ? (o->idx[i] ? 3 : 2) : 1;
    }
    return n;
}

/* opcode dst[first..first+count), up to four sources. A second
 * destination (imul, udiv) is passed as dst2. */
static void ins_x(Ctx *c, uint32_t opc, const Op *dst, const Op *dst2,
                  unsigned first, unsigned count, int ns, const Op *s)
{
    unsigned len = 1, mask = ((1u << count) - 1) << first;
    int i;

    if (dst) {
        len += dst_len(dst);
    }
    if (dst2) {
        len += dst_len(dst2);
    }
    for (i = 0; i < ns; i++) {
        len += op_len(&s[i]);
    }
    tok(c, opc | (len << 24));
    if (dst) {
        put_dst(c, dst, dst->type == T_NULL ? 0 : mask);
    }
    if (dst2) {
        put_dst(c, dst2, dst2->type == T_NULL ? 0 : mask);
    }
    for (i = 0; i < ns; i++) {
        put_src(c, &s[i], first, count);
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
    tok(c, opc | (1u << 24));
}

/* if/discard/etc. on a scalar: nz selects the nonzero test */
static void ins_test(Ctx *c, uint32_t opc, Op cond, int nz)
{
    Op s = op_one(cond);

    ins_x(c, opc | (nz ? 1u << 18 : 0), NULL, NULL, 0, 1, 1, &s);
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

/* a scalar or vector constant as an immediate */
static Op const_op(Ctx *c, uint32_t n)
{
    Id *k = id(c, n);
    Id *ty = id(c, k->type);
    Op o = op_imm(0);
    unsigned i;

    if (ty->tkind == TY_VEC) {
        o.n = ty->ncomp;
        if ((k->def[0] & 0xffff) == SpvOpConstantComposite) {
            for (i = 0; i < ty->ncomp && i < 4; i++) {
                o.imm[i] = const_u32(c, k->def[3 + i]);
            }
            for (; i < 4; i++) {
                o.imm[i] = o.imm[ty->ncomp - 1];
            }
        }
        return o;
    }
    return op_imm(const_u32(c, n));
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
    case RS_XTEMP:
        o = op_reg(T_XTEMP, r->base, n);
        o.ndim = 2;
        o.idx[1] = r->off + k;
        o.rel[1] = r->dyn;
        break;
    case RS_INPUT:
        o = op_reg(T_INPUT, r->base + r->off + k, n);
        break;
    case RS_GSIN:
        o = op_reg(T_INPUT, r->vtx, n);
        o.ndim = 2;
        o.rel[0] = r->vdyn;
        o.idx[1] = r->base + r->off + k;
        break;
    case RS_CB: {
        uint32_t b = r->off + ty_reg_bytes(c, r->type, k);
        unsigned first = (b & 15) / 4, i;

        o = op_reg(T_CB, r->base, n);
        o.ndim = 2;
        o.idx[1] = b / 16;
        o.rel[1] = r->dyn;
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

    if (r->dcomp >= 0) {
        /* component chosen at run time: the last index that matches */
        Op v = ref_op(c, r, 0), t = op_temp(new_temps(c, 1), 1);
        Op ix = op_temp((unsigned)r->dcomp, 1);

        INS1(X_MOV, op_temp(dst, 1), 1, op_comp(v, 0));
        for (k = 1; k < 4; k++) {
            INS2(X_IEQ, t, 1, ix, op_imm(k));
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
    if (r->fragcoord) {
        /* gl_FragCoord.w is 1/w; SV_Position's is w */
        ins(c, X_DIV, op_temp(dst, 4), 3, 1, 2, op_immf(1.0f),
            op_comp(op_temp(dst, 4), 3), op_imm(0));
    }
    if (r->flip_in) {
        /* the stage before negated y on the way out */
        ins(c, X_MOV, op_temp(dst, 4), 1, 1, 1,
            op_mod(op_comp(op_temp(dst, 4), 1), M_NEG), op_imm(0),
            op_imm(0));
    }
}

static void store_ref(Ctx *c, const Ref *r, uint32_t value)
{
    unsigned k, regs = id(c, r->type)->regs;
    Op d;

    if (r->space != RS_TEMP && r->space != RS_XTEMP) {
        fail(c, "store to a read-only reference");
        return;
    }
    if (r->dcomp >= 0) {
        Ref whole = *r;
        Op t = op_temp(new_temps(c, 1), 1);
        Op ix = op_temp((unsigned)r->dcomp, 1);

        whole.dcomp = -1;
        d = ref_op(c, &whole, 0);
        for (k = 0; k < 4; k++) {
            Op cur = op_comp(op_swz(d, 0, 1, 2, 3, 4), k);

            cur.comp[0] = cur.comp[1] = cur.comp[2] = cur.comp[3] =
                (uint8_t)k;
            INS2(X_IEQ, t, 1, ix, op_imm(k));
            ins(c, X_MOVC, d, k, 1, 3, t, val(c, value), cur);
        }
        return;
    }
    if (r->has_comp) {
        Ref whole = *r;

        whole.has_comp = 0;
        d = ref_op(c, &whole, 0);
        ins(c, X_MOV, d, r->comp, 1, 1, val(c, value), op_imm(0),
            op_imm(0));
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

    if (r->space == RS_GSIN && r->vdyn == -2) {
        /* the first index of a geometry input is the vertex */
        if (is_const) {
            r->vdyn = -1;
            r->vtx = i;
        } else {
            r->vdyn = ix->reg;
            r->vtx = 0;
        }
        r->type = ty->elem;
        return;
    }
    switch (ty->tkind) {
    case TY_STRUCT: {
        MemberDec *d = mdec(c, r->type, i, 0);

        if (!is_const || i >= ty->count) {
            fail(c, "struct index is not a constant");
            return;
        }
        if (r->space == RS_CB) {
            r->off += d && d->offset >= 0 ? (uint32_t)d->offset : 0;
        } else if (r->space == RS_GSIN || r->space == RS_INPUT) {
            if (d && d->builtin == SpvBuiltInPosition) {
                r->base = REG_POSITION;
                r->off = 0;
                r->flip_in = r->space == RS_GSIN;
            } else if (d && d->builtin == SpvBuiltInPointSize) {
                r->space = RS_ONE; /* Direct3D points have no size */
            } else {
                fail(c, "unsupported input block member %u", (unsigned)i);
            }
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

            if (r->space != RS_CB && r->space != RS_XTEMP) {
                fail(c, "dynamic index into plain registers");
                return;
            }
            if (r->space == RS_CB) {
                if (step & 15) {
                    fail(c, "dynamic index with stride %u", (unsigned)step);
                    return;
                }
                c->cb_dyn |= 1u << r->base;
            }
            t = new_temps(c, 1);
            if (scale == 1 && r->dyn < 0) {
                INS1(X_MOV, op_temp(t, 1), 1, val(c, index_id));
            } else {
                Op s[2];
                Op nul = op_reg(T_NULL, 0, 0), dt = op_temp(t, 1);

                nul.ndim = 0;
                s[0] = val(c, index_id);
                s[1] = op_imm(scale);
                ins_x(c, X_IMUL, &nul, &dt, 0, 1, 2, s);
                if (r->dyn >= 0) {
                    INS2(X_IADD, dt, 1, dt, op_temp((unsigned)r->dyn, 1));
                }
            }
            r->dyn = (int)t;
        }
        r->type = ty->elem;
        return;
    case TY_VEC:
        if (!is_const) {
            if (r->space != RS_TEMP && r->space != RS_XTEMP &&
                r->space != RS_CB) {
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

static void add_sig(Sig *list, unsigned *n, const char *name, uint32_t index,
                    uint32_t sysval, uint32_t ctype, uint32_t reg,
                    uint32_t mask, uint32_t rw)
{
    Sig *s;

    if (*n >= 40) {
        return;
    }
    s = &list[(*n)++];
    s->name = name;
    s->index = index;
    s->sysval = sysval;
    s->ctype = ctype;
    s->reg = reg;
    s->mask = mask;
    s->rw = rw;
}

static void dcl1(Ctx *c, uint32_t opc, Op o, unsigned mask, int extra,
                 uint32_t extra_tok)
{
    unsigned len = 1 + dst_len(&o) + (extra ? 1 : 0);

    tok(c, opc | (len << 24));
    put_dst(c, &o, mask);
    if (extra) {
        tok(c, extra_tok);
    }
}

static void declare_input(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    Id *pt = id(c, id(c, v->type)->elem);
    uint32_t vt = id(c, v->type)->elem;
    unsigned n, mask, ctype;
    Op o;

    if (c->stage == 2) {
        /* an array over the primitive's vertices */
        r->space = RS_GSIN;
        r->vdyn = -2;
        r->type = vt;
        if (pt->tkind != TY_ARRAY) {
            fail(c, "geometry input is not an array");
            return;
        }
        vt = pt->elem;
        pt = id(c, vt);
        if (pt->tkind == TY_STRUCT) {
            return; /* gl_in: members resolve when indexed */
        }
    }
    n = ty_ncomp(c, vt);
    mask = (1u << n) - 1;
    ctype = ty_ctype(c, vt);
    if (v->builtin == SpvBuiltInFragCoord) {
        r->base = REG_POSITION;
        r->fragcoord = 1;
        c->in_decl[REG_POSITION] = 0xf;
        return;
    }
    if (v->builtin == SpvBuiltInPosition) {
        r->base = REG_POSITION;
        r->flip_in = c->stage == 2;
        return;
    }
    if (v->builtin == SpvBuiltInFrontFacing) {
        r->base = REG_FRONTFACE;
        add_sig(c->isig, &c->n_isig, "SV_IsFrontFace", 0, 9, 1,
                REG_FRONTFACE, 1, 1);
        o = op_reg(T_INPUT, REG_FRONTFACE, 1);
        c->in_dcl = 1;
        dcl1(c, X_DCL_INPUT_PS_SGV | (1u << 11), o, 1, 1, 9);
        c->in_dcl = 0;
        return;
    }
    if (v->builtin == SpvBuiltInVertexIndex ||
        v->builtin == SpvBuiltInVertexId) {
        r->base = REG_VERTEXID;
        add_sig(c->isig, &c->n_isig, "SV_VertexID", 0, 6, 1, REG_VERTEXID,
                1, 1);
        o = op_reg(T_INPUT, REG_VERTEXID, 1);
        c->in_dcl = 1;
        dcl1(c, X_DCL_INPUT_SGV, o, 1, 1, 6);
        c->in_dcl = 0;
        return;
    }
    if (v->builtin >= 0 || v->location < 0 ||
        (unsigned)v->location > MAX_VARYING) {
        fail(c, "unsupported input (builtin %d, location %d)", v->builtin,
             v->location);
        return;
    }
    c->in_dcl = 1;
    if (c->stage == 1) {
        r->base = (uint32_t)v->location;
        add_sig(c->isig, &c->n_isig, "ATTR", (uint32_t)v->location, 0, ctype,
                r->base, mask, mask);
        dcl1(c, X_DCL_INPUT, op_reg(T_INPUT, r->base, n), mask, 0, 0);
        c->out->input_mask |= 1u << v->location;
        if (ctype != 3) {
            c->out->input_int_mask |= 1u << v->location;
        }
    } else {
        r->base = REG_VARYING((uint32_t)v->location);
        add_sig(c->isig, &c->n_isig, "TEXCOORD", (uint32_t)v->location, 0,
                ctype, r->base, mask, mask);
        if (c->stage == 0) {
            unsigned interp = (v->flat || ctype != 3) ? 1
                            : v->nopersp ? 4 : 2;

            dcl1(c, X_DCL_INPUT_PS | (interp << 11),
                 op_reg(T_INPUT, r->base, n), mask, 0, 0);
        } else {
            o = op_reg(T_INPUT, c->gs_in_verts, n);
            o.ndim = 2;
            o.idx[1] = r->base;
            dcl1(c, X_DCL_INPUT, o, mask, 0, 0);
        }
    }
    c->in_dcl = 0;
}

static void declare_output(Ctx *c, uint32_t var, Ref *r)
{
    Id *v = id(c, var);
    uint32_t vt = id(c, v->type)->elem;
    Id *pt = id(c, vt);
    unsigned ctype = ty_ctype(c, vt);
    int builtin = v->builtin;
    Op o;

    r->space = RS_TEMP;
    r->base = new_temps(c, pt->regs);
    if (c->n_outs < 40) {
        c->outs[c->n_outs].var = var;
        c->outs[c->n_outs].reg = (int)r->base;
        c->n_outs++;
    }
    if (pt->tkind == TY_STRUCT) {
        unsigned i;

        for (i = 0; i < pt->count; i++) {
            MemberDec *d = mdec(c, vt, i, 0);

            if (d && d->builtin == SpvBuiltInPosition) {
                builtin = SpvBuiltInPosition;
            }
        }
    }
    c->in_dcl = 1;
    if (builtin == SpvBuiltInPosition) {
        add_sig(c->osig, &c->n_osig, "SV_Position", 0, 1, 3, REG_POSITION,
                0xf, 0);
        dcl1(c, X_DCL_OUTPUT_SIV, op_reg(T_OUTPUT, REG_POSITION, 4), 0xf, 1,
             1);
    } else if (builtin == SpvBuiltInFragDepth) {
        add_sig(c->osig, &c->n_osig, c->depth_ge ? "SV_DepthGreaterEqual"
                                                   : "SV_Depth",
                0, 0, 3, 0xffffffffu, 1, 0xe);
        o = op_reg(c->depth_ge ? T_ODEPTH_GE : T_ODEPTH, 0, 1);
        o.ndim = 0;
        dcl1(c, X_DCL_OUTPUT, o, 0, 0, 0);
    } else if (builtin < 0 && v->location >= 0 &&
               (unsigned)v->location <= MAX_VARYING &&
               pt->tkind != TY_STRUCT && pt->regs == 1) {
        if (c->stage == 0) {
            add_sig(c->osig, &c->n_osig, "SV_Target", (uint32_t)v->location,
                    0, ctype, (uint32_t)v->location, 0xf, 0);
            dcl1(c, X_DCL_OUTPUT,
                 op_reg(T_OUTPUT, (uint32_t)v->location, 4), 0xf, 0, 0);
        } else {
            add_sig(c->osig, &c->n_osig, "TEXCOORD", (uint32_t)v->location,
                    0, ctype, REG_VARYING((uint32_t)v->location), 0xf, 0);
            dcl1(c, X_DCL_OUTPUT,
                 op_reg(T_OUTPUT, REG_VARYING((uint32_t)v->location), 4),
                 0xf, 0, 0);
        }
    } else if (builtin != SpvBuiltInPointSize && pt->tkind != TY_STRUCT) {
        fail(c, "unsupported output (builtin %d, location %d)", builtin,
             v->location);
    }
    c->in_dcl = 0;
}

static void declare_uniform(Ctx *c, uint32_t var, Ref *r, int push)
{
    Id *v = id(c, var);
    uint32_t vt = id(c, v->type)->elem;
    Id *pt = id(c, vt);

    if (pt->tkind == TY_SAMPLED || pt->tkind == TY_IMAGE) {
        Id *img = pt->tkind == TY_SAMPLED ? id(c, pt->elem) : pt;
        unsigned dim, rt;
        Op o;

        if (v->binding < 0 || v->binding >= SPV_DXBC_MAX_TEX) {
            fail(c, "sampler binding %d", v->binding);
            return;
        }
        switch (img->dim) {
        case SpvDim1D: dim = 2; break;
        case SpvDim2D: dim = 3; break;
        case SpvDim3D: dim = 5; break;
        case SpvDimCube: dim = 6; break;
        default:
            fail(c, "image dimension %u", (unsigned)img->dim);
            return;
        }
        rt = id(c, img->elem)->tkind == TY_FLOAT ? 5
           : id(c, img->elem)->tkind == TY_INT ? 3 : 4;
        r->space = RS_SAMPLER;
        r->base = (uint32_t)v->binding;
        c->out->tex_mask |= 1u << v->binding;
        c->in_dcl = 1;
        o = op_reg(T_RESOURCE, r->base, 0);
        o.nocomp = 1;
        tok(c, X_DCL_RESOURCE | (dim << 11) | (4u << 24));
        put_src(c, &o, 0, 0);
        tok(c, rt | (rt << 4) | (rt << 8) | (rt << 12));
        o = op_reg(T_SAMPLER, r->base, 0);
        o.nocomp = 1;
        tok(c, X_DCL_SAMPLER | (3u << 24));
        put_src(c, &o, 0, 0);
        c->in_dcl = 0;
        return;
    }
    if (pt->tkind != TY_STRUCT) {
        fail(c, "uniform that is neither a block nor a sampler");
        return;
    }
    r->space = RS_CB;
    r->base = push ? SPV_DXBC_PUSH_CB : (uint32_t)v->binding;
    if (r->base >= SPV_DXBC_MAX_CB) {
        fail(c, "uniform block binding %d", v->binding);
        return;
    }
    r->cbtype = vt;
    c->out->cb_mask |= 1u << r->base;
    c->out->cb_bytes[r->base] = (ty_bytes(c, vt) + 15) & ~15u;
}

static void declare_var(Ctx *c, const uint32_t *w)
{
    Id *v = id(c, w[2]);
    uint32_t vt = id(c, w[1])->elem;
    Ref r;

    memset(&r, 0, sizeof(r));
    r.dyn = -1;
    r.dcomp = -1;
    r.vdyn = -1;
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
    case SpvStorageClassFunction: {
        Id *pt = id(c, vt);

        if (pt->regs <= 1 && pt->tkind != TY_ARRAY) {
            r.space = RS_TEMP;
            r.base = new_temps(c, 1);
        } else {
            r.space = RS_XTEMP;
            r.base = c->n_xtemps++;
            c->in_dcl = 1;
            tok(c, X_DCL_INDEXABLE_TEMP | (4u << 24));
            tok(c, r.base);
            tok(c, pt->regs);
            tok(c, 4);
            c->in_dcl = 0;
        }
        break;
    }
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
            Op o = op_reg(T_OUTPUT, REG_POSITION, 4);

            INS1(X_MOV, o, 4, op_temp(reg, 4));
            ins(c, X_MOV, o, 1, 1, 1,
                op_mod(op_comp(op_temp(reg, 4), 1), M_NEG), op_imm(0),
                op_imm(0));
        } else if (builtin == SpvBuiltInFragDepth) {
            Op o = op_reg(c->depth_ge ? T_ODEPTH_GE : T_ODEPTH, 0, 1),
               s = op_one(op_temp(reg, 1));

            o.ndim = 0;
            ins_x(c, X_MOV, &o, NULL, 0, 1, 1, &s);
        } else if (builtin == -1 && v->location >= 0) {
            Op o = op_reg(T_OUTPUT,
                          c->stage == 0 ? (unsigned)v->location
                                        : REG_VARYING((unsigned)v->location),
                          4);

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
        /* (x < 0) - (0 < x) on the comparisons' all-ones masks */
        Op neg = op_temp(new_temps(c, 1), n);

        t = op_temp(new_temps(c, 1), n);
        if (w[4] == G_FSign) {
            INS2(X_LT, t, n, op_immf(0.0f), a);
            INS2(X_LT, neg, n, a, op_immf(0.0f));
        } else {
            INS2(X_ILT, t, n, op_imm(0), a);
            INS2(X_ILT, neg, n, a, op_imm(0));
        }
        INS1(X_INEG, t, n, t);
        INS2(X_IADD, t, n, t, neg);
        if (w[4] == G_FSign) {
            INS1(X_ITOF, d, n, t);
        } else {
            INS1(X_MOV, d, n, t);
        }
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
    case G_Sin:
    case G_Cos: {
        Op nul = op_reg(T_NULL, 0, 0);
        Op s[1];

        nul.ndim = 0;
        s[0] = a;
        if (w[4] == G_Sin) {
            ins_x(c, X_SINCOS, &d, &nul, 0, n, 1, s);
        } else {
            ins_x(c, X_SINCOS, &nul, &d, 0, n, 1, s);
        }
        break;
    }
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
        t = op_temp(new_temps(c, 1), n);
        INS2(X_GE, t, n, b, a);
        INS2(X_AND, d, n, t, op_imm(0x3f800000u));
        break;
    case G_Fma: INS3(X_MAD, d, n, a, b, e); break;
    case G_PackUnorm4x8:
        t = op_temp(new_temps(c, 1), 4);
        INS2(X_MAX, t, 4, a, op_immf(0.0f));
        INS2(X_MIN, t, 4, t, op_immf(1.0f));
        INS2(X_MUL, t, 4, t, op_immf(255.0f));
        INS1(X_ROUND_NE, t, 4, t);
        INS1(X_FTOU, t, 4, t);
        INS2(X_ISHL, t, 4, t, op_imm4(0, 8, 16, 24));
        INS2(X_OR, d, 1, op_comp(t, 0), op_comp(t, 1));
        INS2(X_OR, d, 1, d, op_comp(t, 2));
        INS2(X_OR, d, 1, d, op_comp(t, 3));
        break;
    case G_UnpackUnorm4x8:
        t = op_temp(new_temps(c, 1), 4);
        INS2(X_USHR, t, 4, op_comp(a, 0), op_imm4(0, 8, 16, 24));
        INS2(X_AND, t, 4, t, op_imm(0xffu));
        INS1(X_UTOF, t, 4, t);
        INS2(X_MUL, d, 4, t, op_immf(1.0f / 255.0f));
        break;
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

/* the sampled image's binding and dimension */
static unsigned tex_binding(Ctx *c, uint32_t n)
{
    Id *s = id(c, n);

    if (s->kind != K_SAMPLER) {
        fail(c, "id %u is not a texture", (unsigned)n);
        return 0;
    }
    return (unsigned)s->binding;
}

static unsigned tex_dims(Ctx *c, uint32_t n)
{
    Id *t = type_of(c, n);

    if (t->tkind == TY_SAMPLED) {
        t = id(c, t->elem);
    }
    return t->dim == SpvDim1D ? 1 : t->dim == SpvDim2D ? 2 : 3;
}

static void image_op(Ctx *c, const uint32_t *w, unsigned opc)
{
    unsigned wc = w[0] >> 16, bind = tex_binding(c, w[3]);
    unsigned n = ty_ncomp(c, w[1]), dims = tex_dims(c, w[3]);
    Op d = def(c, w[1], w[2]);
    Op res = op_fixed(op_reg(T_RESOURCE, bind, 4));
    Op smp = op_reg(T_SAMPLER, bind, 0);
    Op s[4];
    Op coord;
    uint32_t mask;

    smp.nocomp = 1;
    if (opc != SpvOpImageFetch && opc != SpvOpImageQuerySizeLod &&
        opc != SpvOpImageQuerySize) {
        Id *t = type_of(c, w[3]);

        if (t->tkind == TY_SAMPLED) {
            t = id(c, t->elem);
        }
        if (id(c, t->elem)->tkind != TY_FLOAT) {
            /* fetched only: Direct3D has no sampler for one */
            fail(c, "an integer image sampled");
            return;
        }
    }
    switch (opc) {
    case SpvOpImageSampleImplicitLod:
    case SpvOpImageSampleExplicitLod:
    case SpvOpImageSampleProjImplicitLod:
    case SpvOpImageSampleProjExplicitLod:
        coord = val(c, w[4]);
        mask = wc > 5 ? w[5] : 0;
        if (opc == SpvOpImageSampleProjImplicitLod ||
            opc == SpvOpImageSampleProjExplicitLod) {
            Op t = op_temp(new_temps(c, 1), dims);

            INS2(X_DIV, t, dims, coord, op_comp(coord, coord.n - 1));
            coord = t;
        }
        s[0] = op_fixed(coord);
        s[1] = res;
        s[2] = smp;
        if (mask & SpvImageOperandsBiasMask) {
            s[3] = op_one(val(c, w[6]));
            ins_x(c, X_SAMPLE_B, &d, NULL, 0, n, 4, s);
        } else if (mask & SpvImageOperandsLodMask) {
            s[3] = op_one(val(c, w[6]));
            ins_x(c, X_SAMPLE_L, &d, NULL, 0, n, 4, s);
        } else if (mask) {
            fail(c, "image operands %#x", (unsigned)mask);
        } else {
            ins_x(c, X_SAMPLE, &d, NULL, 0, n, 3, s);
        }
        break;
    case SpvOpImageFetch: {
        Op t = op_temp(new_temps(c, 1), 4);

        INS1(X_MOV, t, 4, op_imm(0));
        INS1(X_MOV, t, dims, val(c, w[4]));
        if (wc > 6 && (w[5] & SpvImageOperandsLodMask)) {
            ins(c, X_MOV, t, 3, 1, 1, val(c, w[6]), t, t);
        }
        s[0] = op_fixed(t);
        s[1] = res;
        ins_x(c, X_LD, &d, NULL, 0, n, 2, s);
        break;
    }
    case SpvOpImageQuerySizeLod:
    case SpvOpImageQuerySize:
        s[0] = opc == SpvOpImageQuerySizeLod ? op_one(val(c, w[4]))
                                             : op_one(op_imm(0));
        s[1] = res;
        ins_x(c, X_RESINFO | (2u << 11), &d, NULL, 0, n, 2, s);
        break;
    case SpvOpImageQueryLod:
        s[0] = op_fixed(val(c, w[4]));
        s[1] = res;
        s[2] = smp;
        ins_x(c, X_LOD, &d, NULL, 0, n, 3, s);
        break;
    case SpvOpImageGather:
        s[0] = op_fixed(val(c, w[4]));
        s[1] = res;
        smp.nocomp = 0;
        smp.one = 1;
        smp.comp[0] = (uint8_t)(const_u32(c, w[5]) & 3);
        s[2] = smp;
        ins_x(c, X_GATHER4, &d, NULL, 0, n, 3, s);
        break;
    default:
        fail(c, "image opcode %u", opc);
    }
}

/* signed division or remainder from the unsigned instruction */
static void sdiv(Ctx *c, const uint32_t *w, int rem)
{
    Op d = def(c, w[1], w[2]);
    unsigned n = ty_ncomp(c, w[1]);
    Op a = val(c, w[3]), b = val(c, w[4]);
    Op ua = op_temp(new_temps(c, 1), n), ub = op_temp(new_temps(c, 1), n);
    Op q = op_temp(new_temps(c, 1), n), sg = op_temp(new_temps(c, 1), n);
    Op nul = op_reg(T_NULL, 0, 0);
    Op s[2];

    nul.ndim = 0;
    INS1(X_INEG, ua, n, a);
    INS2(X_IMAX, ua, n, ua, a);
    INS1(X_INEG, ub, n, b);
    INS2(X_IMAX, ub, n, ub, b);
    s[0] = ua;
    s[1] = ub;
    if (rem) {
        ins_x(c, X_UDIV, &nul, &q, 0, n, 2, s);
        INS2(X_ILT, sg, n, a, op_imm(0));
    } else {
        ins_x(c, X_UDIV, &q, &nul, 0, n, 2, s);
        INS2(X_XOR, sg, n, a, b);
        INS2(X_ILT, sg, n, sg, op_imm(0));
    }
    INS1(X_INEG, ua, n, q);
    INS3(X_MOVC, d, n, sg, ua, q);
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

static void emit_region(Ctx *c, uint32_t start, uint32_t stop, int first);
static void emit_inline(Ctx *c, uint32_t func);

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
    case SpvOpImageFetch:
    case SpvOpImageQuerySizeLod:
    case SpvOpImageQuerySize:
    case SpvOpImageQueryLod:
    case SpvOpImageGather:
        image_op(c, w, opc);
        break;
    case SpvOpFunctionCall: {
        Id *f = id(c, w[3]);
        const uint32_t *p = f->def + (f->def[0] >> 16);

        for (i = 4; i < wc; i++) {
            if ((p[0] & 0xffff) != SpvOpFunctionParameter) {
                fail(c, "call with too many arguments");
                return;
            }
            if (id(c, p[1])->tkind == TY_PTR) {
                /* an out or inout parameter: the function is inlined, so
                 * the parameter is the caller's variable itself */
                Ref r = *ptr_ref(c, w[i]);
                Id *param = id(c, p[2]);

                param->kind = K_PTR;
                param->type = p[1];
                param->ref = new_ref(c, &r);
                p += p[0] >> 16;
                continue;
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
    case SpvOpBitcast: un(c, X_MOV, w); break;
    case SpvOpSNegate: un(c, X_INEG, w); break;
    case SpvOpFNegate:
        d = def(c, w[1], w[2]);
        INS1(X_MOV, d, ty_ncomp(c, w[1]), op_mod(val(c, w[3]), M_NEG));
        break;
    case SpvOpNot:
    case SpvOpLogicalNot: un(c, X_NOT, w); break;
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
    case SpvOpIMul: {
        Op nul = op_reg(T_NULL, 0, 0);
        Op s[2];

        nul.ndim = 0;
        d = def(c, w[1], w[2]);
        s[0] = val(c, w[3]);
        s[1] = val(c, w[4]);
        ins_x(c, X_IMUL, &nul, &d, 0, ty_ncomp(c, w[1]), 2, s);
        break;
    }
    case SpvOpFMul: bin(c, X_MUL, w, 0); break;
    case SpvOpUDiv:
    case SpvOpUMod: {
        Op nul = op_reg(T_NULL, 0, 0);
        Op s[2];

        nul.ndim = 0;
        d = def(c, w[1], w[2]);
        s[0] = val(c, w[3]);
        s[1] = val(c, w[4]);
        if (opc == SpvOpUDiv) {
            ins_x(c, X_UDIV, &d, &nul, 0, ty_ncomp(c, w[1]), 2, s);
        } else {
            ins_x(c, X_UDIV, &nul, &d, 0, ty_ncomp(c, w[1]), 2, s);
        }
        break;
    }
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
    case SpvOpShiftRightLogical: bin(c, X_USHR, w, 0); break;
    case SpvOpShiftRightArithmetic: bin(c, X_ISHR, w, 0); break;
    case SpvOpShiftLeftLogical: bin(c, X_ISHL, w, 0); break;
    case SpvOpBitwiseOr:
    case SpvOpLogicalOr: bin(c, X_OR, w, 0); break;
    case SpvOpBitwiseXor: bin(c, X_XOR, w, 0); break;
    case SpvOpBitwiseAnd:
    case SpvOpLogicalAnd: bin(c, X_AND, w, 0); break;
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
        INS1(X_NOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpFUnordGreaterThan:
        bin(c, X_GE, w, 1);
        INS1(X_NOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpFUnordLessThanEqual:
        bin(c, X_LT, w, 1);
        INS1(X_NOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpFUnordGreaterThanEqual:
        bin(c, X_LT, w, 0);
        INS1(X_NOT, val(c, w[2]), ty_ncomp(c, w[1]), val(c, w[2]));
        break;
    case SpvOpIsNan:
        d = def(c, w[1], w[2]);
        INS2(X_NE, d, ty_ncomp(c, w[1]), val(c, w[3]), val(c, w[3]));
        break;
    case SpvOpIsInf:
        d = def(c, w[1], w[2]);
        n = ty_ncomp(c, w[1]);
        INS2(X_AND, d, n, val(c, w[3]), op_imm(0x7fffffffu));
        INS2(X_IEQ, d, n, d, op_imm(0x7f800000u));
        break;
    case SpvOpAny:
    case SpvOpAll: {
        Op v = val(c, w[3]);

        d = def(c, w[1], w[2]);
        INS1(X_MOV, d, 1, op_comp(v, 0));
        for (i = 1; i < v.n; i++) {
            INS2(opc == SpvOpAny ? X_OR : X_AND, d, 1, d, op_comp(v, i));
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
    case SpvOpBitCount: un(c, X_COUNTBITS, w); break;
    case SpvOpBitFieldUExtract:
    case SpvOpBitFieldSExtract:
        /* width, offset, source */
        d = def(c, w[1], w[2]);
        INS3(opc == SpvOpBitFieldUExtract ? X_UBFE : X_IBFE, d,
             ty_ncomp(c, w[1]), val(c, w[5]), val(c, w[4]), val(c, w[3]));
        break;
    case SpvOpBitFieldInsert: {
        Op s[4];

        d = def(c, w[1], w[2]);
        s[0] = val(c, w[6]);
        s[1] = val(c, w[5]);
        s[2] = val(c, w[4]);
        s[3] = val(c, w[3]);
        ins_x(c, X_BFI, &d, NULL, 0, ty_ncomp(c, w[1]), 4, s);
        break;
    }
    case SpvOpCompositeExtract: composite_extract(c, w); break;
    case SpvOpCompositeInsert: composite_insert(c, w); break;
    case SpvOpCompositeConstruct: composite_construct(c, w); break;
    case SpvOpVectorShuffle: vector_shuffle(c, w); break;
    case SpvOpDemoteToHelperInvocation:
        ins_test(c, X_DISCARD, op_imm(0xffffffffu), 1);
        break;
    case SpvOpEmitVertex:
        flush_outputs(c);
        ins0(c, X_EMIT);
        break;
    case SpvOpEndPrimitive:
        ins0(c, X_CUT);
        break;
    default:
        fail(c, "SPIR-V opcode %u", opc);
    }
}

/* --- Control flow --------------------------------------------------------- */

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
            if (to == l->cont && to != l->header) {
                emit_region(c, to, l->header, 0);
            }
            ins0(c, X_CONTINUE);
        }
        return;
    }
    edge(c, from, to);
    emit_region(c, to, stop, 0);
}

static void end_function(Ctx *c)
{
    Frame *f = &c->frames[c->n_frames - 1];

    if (c->n_frames == 1) {
        if (c->stage != 2) {
            flush_outputs(c);
        }
        ins0(c, X_RET);
        return;
    }
    if (c->n_loops > f->loop_base) {
        /* out of the callee's own loops first; each checks the flag */
        INS1(X_MOV, op_temp((unsigned)f->flag, 1), 1, op_imm(0xffffffffu));
        f->nested_ret = 1;
    }
    ins0(c, X_BREAK);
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
        INS2(X_IEQ, cond, 1, sel, op_imm(w[i]));
        for (j = i + 2; j + 1 < wc; j += 2) {
            if (w[j + 1] == target) {
                Op e = op_temp(new_temps(c, 1), 1);

                INS2(X_IEQ, e, 1, sel, op_imm(w[j]));
                INS2(X_OR, cond, 1, cond, e);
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

        if (b->is_loop && !(c->n_loops &&
                            c->loops[c->n_loops - 1].header == cur)) {
            Loop *l;

            if (c->n_loops == 16) {
                fail(c, "loops nested too deep");
                return;
            }
            l = &c->loops[c->n_loops++];
            l->header = cur;
            l->merge = b->merge;
            l->cont = b->cont;
            ins0(c, X_LOOP);
            emit_region(c, cur, b->cont, 1);
            if (b->cont != cur && !c->failed) {
                emit_region(c, b->cont, cur, 0);
            }
            ins0(c, X_ENDLOOP);
            c->n_loops--;
            if (c->n_frames > 1 && c->frames[c->n_frames - 1].nested_ret) {
                ins_test(c, X_IF,
                         op_temp((unsigned)c->frames[c->n_frames - 1].flag,
                                 1), 1);
                ins0(c, X_BREAK);
                ins0(c, X_ENDIF);
            }
            cur = b->merge;
            first = 0;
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
            }
            break;
        }
        case SpvOpSwitch:
            emit_switch(c, b, stop);
            if (!b->merge) {
                return;
            }
            cur = b->merge;
            break;
        case SpvOpReturnValue: {
            Id *f = id(c, c->frames[c->n_frames - 1].func);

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
            ins_test(c, X_DISCARD, op_imm(0xffffffffu), 1);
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
    Loop *l;
    uint32_t entry_block = first_block(c, func);

    if (c->failed) {
        return;
    }
    if (c->n_frames == 8 || c->n_loops == 16) {
        fail(c, "calls nested too deep");
        return;
    }
    f = &c->frames[c->n_frames++];
    f->func = func;
    f->flag = (int)new_temps(c, 1);
    f->nested_ret = 0;
    INS1(X_MOV, op_temp((unsigned)f->flag, 1), 1, op_imm(0));
    ins0(c, X_LOOP);
    l = &c->loops[c->n_loops++];
    l->header = l->merge = l->cont = 0;
    f->loop_base = c->n_loops;
    emit_region(c, entry_block, 0, 0);
    ins0(c, X_BREAK);
    ins0(c, X_ENDLOOP);
    c->n_loops--;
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
    c->frames[0].flag = -1;
    c->n_frames = 1;
    c->n_loops = 0;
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
    emit_region(c, entry_block, 0, 0);
}

/* --- The container --------------------------------------------------------- */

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

    put32(t, v);
    b_put(b, t, 4);
}

static void b_sig(Buf *b, const char *tag, Sig *s, unsigned n)
{
    size_t start, names;
    unsigned i, j;

    /* by register, as a compiler lists them */
    for (i = 1; i < n; i++) {
        Sig t = s[i];

        for (j = i; j > 0 && s[j - 1].reg > t.reg; j--) {
            s[j] = s[j - 1];
        }
        s[j] = t;
    }
    b_put(b, tag, 4);
    b_u32(b, 0);
    start = b->n;
    b_u32(b, n);
    b_u32(b, 8);
    names = 8 + (size_t)n * 24;
    for (i = 0; i < n; i++) {
        b_u32(b, (uint32_t)names);
        b_u32(b, s[i].index);
        b_u32(b, s[i].sysval);
        b_u32(b, s[i].ctype);
        b_u32(b, s[i].reg);
        b_u32(b, s[i].mask | (s[i].rw << 8));
        names += strlen(s[i].name) + 1;
    }
    for (i = 0; i < n; i++) {
        b_put(b, s[i].name, strlen(s[i].name) + 1);
    }
    while ((b->n - start) & 3) {
        b_put(b, "\xab", 1);
    }
    if (!b->failed) {
        put32(b->p + start - 4, (uint32_t)(b->n - start));
    }
}

static void finish_declarations(Ctx *c)
{
    unsigned i;
    Op o;

    c->in_dcl = 1;
    for (i = 0; i < SPV_DXBC_MAX_CB; i++) {
        if (c->out->cb_mask & (1u << i)) {
            o = op_fixed(op_reg(T_CB, i, 4));
            o.ndim = 2;
            o.idx[1] = c->out->cb_bytes[i] / 16;
            tok(c, X_DCL_CONSTANT_BUFFER |
                   ((c->cb_dyn >> i) & 1 ? 1u << 11 : 0) | (4u << 24));
            put_src(c, &o, 0, 4);
        }
    }
    if (c->stage == 0) {
        add_sig(c->isig, &c->n_isig, "SV_Position", 0, 1, 3, REG_POSITION,
                0xf, c->in_decl[REG_POSITION] ? 0xf : 0);
        if (c->in_decl[REG_POSITION]) {
            /* beside an SV_DepthGreaterEqual it has to be centroid */
            dcl1(c, X_DCL_INPUT_PS_SIV | ((c->depth_ge ? 5u : 4u) << 11),
                 op_reg(T_INPUT, REG_POSITION, 4), 0xf, 1, 1);
        }
    } else if (c->stage == 2) {
        add_sig(c->isig, &c->n_isig, "SV_Position", 0, 1, 3, REG_POSITION,
                0xf, 0xf);
        o = op_reg(T_INPUT, c->gs_in_verts, 4);
        o.ndim = 2;
        o.idx[1] = REG_POSITION;
        dcl1(c, X_DCL_INPUT_SIV, o, 0xf, 1, 1);
        tok(c, X_DCL_GS_INPUT_PRIMITIVE | (c->gs_in_prim << 11) |
               (1u << 24));
        tok(c, X_DCL_GS_OUTPUT_TOPOLOGY | (c->gs_out_topo << 11) |
               (1u << 24));
        tok(c, X_DCL_MAX_OUTPUT_VERTEX_COUNT | (2u << 24));
        tok(c, c->gs_max_verts);
    }
    tok(c, X_DCL_TEMPS | (2u << 24));
    tok(c, c->n_temps ? c->n_temps : 1);
    c->in_dcl = 0;
}

int spv_to_dxbc(const uint32_t *words, size_t num_words, SpvDxbcResult *out)
{
    Ctx ctx;
    Ctx *c = &ctx;
    Buf b;
    uint32_t i;
    size_t chunk_at[3], shex_start;

    memset(out, 0, sizeof(*out));
    memset(c, 0, sizeof(*c));
    memset(&b, 0, sizeof(b));
    c->out = out;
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
        none.dcomp = -1;
        new_ref(c, &none);
    }
    /* global flags first: refactoring allowed */
    c->in_dcl = 1;
    tok(c, X_DCL_GLOBAL_FLAGS | (1u << 11) | (1u << 24));
    c->in_dcl = 0;
    if (setup(c)) {
        if (c->stage == 2 && (!c->gs_in_prim || !c->gs_out_topo)) {
            fail(c, "geometry shader without its execution modes");
        }
        emit_entry(c);
    }
    if (!c->failed) {
        finish_declarations(c);
    }
    if (!c->failed) {
        static const uint8_t zero[16] = { 0 };

        b_put(&b, "DXBC", 4);
        b_put(&b, zero, 16);
        b_u32(&b, 1);
        b_u32(&b, 0); /* size */
        b_u32(&b, 3);
        b_u32(&b, 0);
        b_u32(&b, 0);
        b_u32(&b, 0);
        chunk_at[0] = b.n;
        b_sig(&b, "ISGN", c->isig, c->n_isig);
        chunk_at[1] = b.n;
        b_sig(&b, "OSGN", c->osig, c->n_osig);
        chunk_at[2] = b.n;
        b_put(&b, "SHEX", 4);
        b_u32(&b, 0);
        shex_start = b.n;
        b_u32(&b, ((uint32_t)c->stage << 16) | 0x50);
        b_u32(&b, (uint32_t)(2 + c->n_dcl + c->n_code));
        for (i = 0; i < c->n_dcl; i++) {
            b_u32(&b, c->dcl[i]);
        }
        for (i = 0; i < c->n_code; i++) {
            b_u32(&b, c->code[i]);
        }
        if (b.failed) {
            fail(c, "out of memory");
        } else {
            put32(b.p + shex_start - 4, (uint32_t)(b.n - shex_start));
            put32(b.p + 24, (uint32_t)b.n);
            for (i = 0; i < 3; i++) {
                put32(b.p + 32 + i * 4, (uint32_t)chunk_at[i]);
            }
            spv_dxbc_checksum(b.p + 20, b.n - 20, b.p + 4);
            out->bytes = b.p;
            out->size = b.n;
            b.p = NULL;
        }
    }
    free(b.p);
    free(c->ids);
    free(c->mdec);
    free(c->refs);
    free(c->blocks);
    free(c->code);
    free(c->dcl);
    return !c->failed;
}
