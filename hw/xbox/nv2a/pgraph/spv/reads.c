/*
 * What of its block of constants a SPIR-V module reads
 *
 * A vertex stage of the generators' has all 192 constants of the console's
 * and the fixed function's tables in its block, some 5 KB, and names a few
 * of them. The others need not go to the GPU with every draw.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdbool.h>
#include <stdlib.h>
#include "reads.h"

enum {
    OP_FUNCTION_CALL = 57,
    OP_VARIABLE = 59,
    OP_LOAD = 61,
    OP_COPY_MEMORY = 63,
    OP_COPY_MEMORY_SIZED = 64,
    OP_ACCESS_CHAIN = 65,
    OP_IN_BOUNDS_ACCESS_CHAIN = 66,
    OP_PTR_ACCESS_CHAIN = 67,
    OP_IN_BOUNDS_PTR_ACCESS_CHAIN = 70,
    OP_DECORATE = 71,
    OP_MEMBER_DECORATE = 72,
    OP_COPY_OBJECT = 83,
    OP_SELECT = 169,
    OP_PHI = 245,
    OP_TYPE_ARRAY = 28,
    OP_TYPE_STRUCT = 30,
    OP_TYPE_POINTER = 32,
    OP_CONSTANT = 43,
    DECORATION_ARRAY_STRIDE = 6,
    DECORATION_OFFSET = 35,
    CLASS_UNIFORM = 2,
    HEADER_WORDS = 5
};

#define UNIT 16u
#define UNITS 4096u         /* the largest block looked into: 64 KB */
#define MAX_MEMBERS 128u    /* part holds their number */

/* what an ID is, as far as it matters here */
typedef struct SpvId {
    uint32_t value;         /* a constant's, a pointer's pointee, a struct's
                               place in the module, an array's length ID */
    uint32_t stride;        /* an array's */
    uint8_t constant, pointer, array;
    uint8_t part;           /* a pointer to that member of the block, + 1 */
} SpvId;

static void mark(uint32_t *units, size_t size, size_t at, size_t bytes)
{
    size_t u, end;

    if (at >= size || !bytes) {
        return;
    }
    end = bytes > size - at ? size : at + bytes;
    for (u = at / UNIT; u * UNIT < end; u++) {
        units[u / 32] |= 1u << (u % 32);
    }
}

static bool marked(const uint32_t *units, size_t u)
{
    return units[u / 32] >> (u % 32) & 1;
}

/* Runs of what is marked, those less than gap units apart as one. False:
 * there are too many. */
static bool runs(const uint32_t *units, size_t size, size_t gap,
                 SpvReads *out)
{
    size_t n = (size + UNIT - 1) / UNIT, u, last = 0;

    out->n = 0;
    for (u = 0; u < n; u++) {
        if (!marked(units, u)) {
            continue;
        }
        if (!out->n || u - last > gap) {
            if (out->n == SPV_READS) {
                return false;
            }
            out->r[out->n].at = (uint32_t)(u * UNIT);
            out->n++;
        }
        last = u;
        out->r[out->n - 1].bytes =
            (uint32_t)((u + 1) * UNIT > size ? size : (u + 1) * UNIT) -
            out->r[out->n - 1].at;
    }
    return true;
}

/* The block's one variable and how its members lie */
typedef struct SpvBlock {
    uint32_t var, members;
    const uint32_t *types;          /* the members' */
    uint32_t offsets[MAX_MEMBERS + 1]; /* and the block's end */
} SpvBlock;

/* Of a member, the element that index names, or all of it: index is 0 where
 * there is none, as an ID never is */
static void mark_member(const SpvBlock *b, const SpvId *id, uint32_t bound,
                        uint32_t member, uint32_t index, uint32_t *units)
{
    uint32_t at = b->offsets[member], bytes = b->offsets[member + 1] - at;
    uint32_t type = b->types[member];

    if (index && index < bound && id[index].constant && type < bound &&
        id[type].array && id[type].stride &&
        id[index].value < bytes / id[type].stride) {
        at += id[index].value * id[type].stride;
        bytes = id[type].stride;
    }
    mark(units, b->offsets[b->members], at, bytes);
}

/* False: it is not plain what it reads */
static bool find(const uint32_t *w, size_t n, size_t size, SpvId *id,
                 uint32_t bound, uint32_t *units)
{
    SpvBlock b;
    uint32_t type = 0, m;
    size_t i, len, k;

    b.var = 0;
    for (i = HEADER_WORDS; i < n; i += len) {
        uint32_t op = w[i] & 0xFFFF;

        len = w[i] >> 16;
        if (!len || len > n - i) {
            return false;
        }
        switch (op) {
        case OP_CONSTANT:
            if (len == 4 && w[i + 2] < bound) {
                id[w[i + 2]].value = w[i + 3];
                id[w[i + 2]].constant = 1;
            }
            break;
        case OP_DECORATE:
            if (len == 4 && w[i + 1] < bound &&
                w[i + 2] == DECORATION_ARRAY_STRIDE) {
                id[w[i + 1]].stride = w[i + 3];
            }
            break;
        case OP_TYPE_ARRAY:
            if (len == 4 && w[i + 1] < bound) {
                id[w[i + 1]].array = 1;
            }
            break;
        case OP_TYPE_STRUCT:
            if (len >= 2 && w[i + 1] < bound) {
                id[w[i + 1]].value = (uint32_t)i;
            }
            break;
        case OP_TYPE_POINTER:
            if (len == 4 && w[i + 1] < bound) {
                id[w[i + 1]].value = w[i + 3];
                id[w[i + 1]].pointer = 1;
            }
            break;
        case OP_VARIABLE:
            if (len >= 4 && w[i + 3] == CLASS_UNIFORM) {
                if (b.var || w[i + 1] >= bound || w[i + 2] >= bound ||
                    !id[w[i + 1]].pointer || id[w[i + 1]].value >= bound) {
                    return false;
                }
                b.var = w[i + 2];
                type = id[w[i + 1]].value;
            }
            break;
        default:
            break;
        }
    }
    if (!b.var) {
        return true;        /* it has none */
    }
    i = id[type].value;
    if (i < HEADER_WORDS || i >= n || (w[i] & 0xFFFF) != OP_TYPE_STRUCT ||
        w[i + 1] != type) {
        return false;
    }
    b.members = (w[i] >> 16) - 2;
    b.types = w + i + 2;
    if (!b.members || b.members > MAX_MEMBERS) {
        return false;
    }
    memset(b.offsets, 0xFF, sizeof(b.offsets));
    for (i = HEADER_WORDS; i < n; i += w[i] >> 16) {
        if ((w[i] & 0xFFFF) == OP_MEMBER_DECORATE && w[i] >> 16 == 5 &&
            w[i + 1] == type && w[i + 2] < b.members &&
            w[i + 3] == DECORATION_OFFSET) {
            b.offsets[w[i + 2]] = w[i + 4];
        }
    }
    b.offsets[b.members] = (uint32_t)size;
    for (m = 0; m < b.members; m++) {
        if (b.offsets[m] >= b.offsets[m + 1]) {
            return false;
        }
    }
    for (i = HEADER_WORDS; i < n; i += len) {
        uint32_t op = w[i] & 0xFFFF;
        bool chain = op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN;

        len = w[i] >> 16;
        if (chain && len >= 4 && w[i + 3] == b.var) {
            if (len < 5 || w[i + 2] >= bound || w[i + 4] >= bound ||
                !id[w[i + 4]].constant || id[w[i + 4]].value >= b.members) {
                return false;
            }
            m = id[w[i + 4]].value;
            if (len == 5) {
                /* to all of the member: what is done with that says */
                id[w[i + 2]].part = (uint8_t)(m + 1);
            } else {
                mark_member(&b, id, bound, m, w[i + 5], units);
            }
            continue;
        }
        if (chain && len >= 5 && w[i + 3] < bound && id[w[i + 3]].part) {
            mark_member(&b, id, bound, id[w[i + 3]].part - 1u, w[i + 4],
                        units);
            continue;
        }
        /* anything else done with such a pointer reads all it leads to (or
         * is a number that looks like one) */
        for (k = 1; k < len; k++) {
            if (w[i + k] < bound && id[w[i + k]].part) {
                mark_member(&b, id, bound, id[w[i + k]].part - 1u, 0, units);
            }
        }
        switch (op) {
        /* the whole block, or a pointer to it that goes elsewhere */
        case OP_LOAD:
        case OP_COPY_OBJECT:
        case OP_PTR_ACCESS_CHAIN:
        case OP_IN_BOUNDS_PTR_ACCESS_CHAIN:
        case OP_FUNCTION_CALL:
        case OP_SELECT:
        case OP_PHI:
            for (k = 3; k < len; k++) {
                if (w[i + k] == b.var) {
                    return false;
                }
            }
            break;
        case OP_COPY_MEMORY:
        case OP_COPY_MEMORY_SIZED:
            if (len >= 3 && w[i + 2] == b.var) {
                return false;
            }
            break;
        default:
            break;
        }
    }
    return true;
}

void spv_block_reads(const uint32_t *words, size_t num_words, size_t size,
                     SpvReads *out)
{
    uint32_t units[UNITS / 32];
    SpvId *id = NULL;
    size_t gap = 4;

    out->n = 0;
    if (!size) {
        return;
    }
    memset(units, 0, sizeof(units));
    if (words && num_words > HEADER_WORDS && size <= UNITS * UNIT &&
        words[3] <= num_words) {
        id = calloc(words[3] ? words[3] : 1, sizeof(*id));
    }
    if (id && find(words, num_words, size, id, words[3], units)) {
        while (!runs(units, size, gap, out)) {
            gap *= 2;
        }
    } else {
        out->n = 1;
        out->r[0].at = 0;
        out->r[0].bytes = (uint32_t)size;
    }
    free(id);
}

void spv_reads_without(SpvReads *reads, size_t at, size_t bytes)
{
    uint32_t from = (uint32_t)((at + UNIT - 1) / UNIT * UNIT);
    uint32_t to = (uint32_t)((at + bytes) / UNIT * UNIT);
    SpvReads out;
    unsigned i;

    if (from >= to) {
        return;
    }
    out.n = 0;
    for (i = 0; i < reads->n; i++) {
        uint32_t a = reads->r[i].at, z = a + reads->r[i].bytes, k;

        /* before what goes, and after it */
        for (k = 0; k < 2; k++) {
            uint32_t start = k && a < to ? to : a, end = z;

            if (!k) {
                end = z < from ? z : from;
            } else if (a >= to) {
                start = a;
            }
            if (start >= end) {
                continue;
            }
            if (out.n == SPV_READS) {
                return;
            }
            out.r[out.n].at = start;
            out.r[out.n++].bytes = end - start;
        }
    }
    *reads = out;
}
