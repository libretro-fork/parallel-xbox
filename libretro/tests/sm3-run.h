/* Runs a Direct3D 9 shader model 3 token stream (d3d/spv-sm3.c's output)
 * on the CPU, for the tests: the instructions that translator writes, as
 * the device documents them. Textures are a function of the coordinates.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SM3_RUN_H
#define SM3_RUN_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#define SM3_TEMPS 2048
#define SM3_CONSTS 512

typedef struct Sm3Machine {
    float r[SM3_TEMPS][4];
    float c[SM3_CONSTS][4]; /* the caller's; def overwrites its own */
    float v[16][4];
    float o[16][4];         /* vertex outputs */
    float color[4], depth, vpos[2], vface;
    int a0, killed, wrote_depth;
    unsigned steps;
} Sm3Machine;

static const float *sm3_reg(Sm3Machine *m, uint32_t t, const uint32_t *next)
{
    static float bad[4];
    unsigned type = ((t >> 28) & 7) | ((t >> 8) & 0x18), num = t & 0x7ff;

    switch (type) {
    case 0: return m->r[num];
    case 1: return m->v[num & 15];
    case 2:
        if (t & (1u << 13)) {
            (void)next;
            num += (unsigned)m->a0;
        }
        return m->c[num % SM3_CONSTS];
    case 17:
        bad[0] = num ? m->vface : m->vpos[0];
        bad[1] = num ? m->vface : m->vpos[1];
        bad[2] = bad[3] = num ? m->vface : 0;
        return bad;
    default:
        return bad;
    }
}

static void sm3_src(Sm3Machine *m, const uint32_t **p, float out[4])
{
    uint32_t t = *(*p)++;
    const float *reg = sm3_reg(m, t, *p);
    unsigned mod = (t >> 24) & 15, i;

    if (t & (1u << 13)) {
        (*p)++;
    }
    for (i = 0; i < 4; i++) {
        float f = reg[(t >> (16 + 2 * i)) & 3];

        if (mod == 0xb || mod == 0xc) {
            f = fabsf(f);
        }
        if (mod == 1 || mod == 0xc) {
            f = -f;
        }
        out[i] = f;
    }
}

/* Returns 0 for a stream it cannot run. */
static int sm3_run(Sm3Machine *m, const uint32_t *tok, size_t n)
{
    const uint32_t *p = tok + 1, *end = tok + n;
    const uint32_t *loop_at[8];
    int loop_left[8], loops = 0;

    m->killed = 0;
    m->wrote_depth = 0;
    m->steps = 0;
    memset(m->r, 0, sizeof(m->r));
    while (p < end && *p != 0xffff) {
        unsigned op = *p & 0xffff, len = (*p >> 24) & 15;
        unsigned ctl = (*p >> 16) & 0xff, i;
        const uint32_t *q = p + 1, *nextp = p + 1 + len;
        float a[4], b[4], x[4], res[4] = { 0, 0, 0, 0 };
        uint32_t d = 0;
        int has_dst = 1;

        if (++m->steps > 2000000) {
            return 0;
        }
        switch (op) {
        case 31: /* dcl */
            p = nextp;
            continue;
        case 81: /* def */
            memcpy(m->c[(p[1] & 0x7ff) % SM3_CONSTS], p + 2, 16);
            p = nextp;
            continue;
        case 48: /* defi */
            p = nextp;
            continue;
        case 41: { /* ifc */
            int take, depth = 0;

            sm3_src(m, &q, a);
            sm3_src(m, &q, b);
            take = ctl == 5 ? a[0] != b[0] : a[0] == b[0];
            p = nextp;
            if (take) {
                continue;
            }
            for (; p < end && *p != 0xffff; p += 1 + ((*p >> 24) & 15)) {
                unsigned o2 = *p & 0xffff;

                if (o2 == 41) {
                    depth++;
                } else if (o2 == 43) {
                    if (!depth) {
                        break;
                    }
                    depth--;
                } else if (o2 == 42 && !depth) {
                    break;
                }
            }
            p += 1 + ((*p >> 24) & 15);
            continue;
        }
        case 42: { /* else: the end of the branch taken */
            int depth = 0;

            for (p = nextp; p < end && *p != 0xffff;
                 p += 1 + ((*p >> 24) & 15)) {
                unsigned o2 = *p & 0xffff;

                if (o2 == 41) {
                    depth++;
                } else if (o2 == 43) {
                    if (!depth) {
                        break;
                    }
                    depth--;
                }
            }
            p += 1 + ((*p >> 24) & 15);
            continue;
        }
        case 43: /* endif */
            p = nextp;
            continue;
        case 38: /* rep */
            if (loops == 8) {
                return 0;
            }
            loop_at[loops] = nextp;
            loop_left[loops++] = 255;
            p = nextp;
            continue;
        case 39: /* endrep */
            if (!loops) {
                return 0;
            }
            if (--loop_left[loops - 1] > 0) {
                p = loop_at[loops - 1];
            } else {
                loops--;
                p = nextp;
            }
            continue;
        case 44: { /* break */
            int depth = 0;

            if (!loops) {
                return 0;
            }
            for (p = nextp; p < end && *p != 0xffff;
                 p += 1 + ((*p >> 24) & 15)) {
                unsigned o2 = *p & 0xffff;

                if (o2 == 38) {
                    depth++;
                } else if (o2 == 39) {
                    if (!depth) {
                        break;
                    }
                    depth--;
                }
            }
            p += 1 + ((*p >> 24) & 15);
            loops--;
            continue;
        }
        case 65: { /* texkill */
            const float *reg = m->r[*q & 0x7ff];

            if (reg[0] < 0 || reg[1] < 0 || reg[2] < 0 || reg[3] < 0) {
                m->killed = 1;
            }
            p = nextp;
            continue;
        }
        default:
            break;
        }
        d = *q++;
        memset(a, 0, sizeof(a));
        memset(b, 0, sizeof(b));
        memset(x, 0, sizeof(x));
        if (q < nextp) {
            sm3_src(m, &q, a);
        }
        if (q < nextp) {
            if (op == 66 || op == 95) {
                b[0] = (float)(*q++ & 15); /* the sampler */
            } else {
                sm3_src(m, &q, b);
            }
        }
        if (q < nextp) {
            sm3_src(m, &q, x);
        }
        for (i = 0; i < 4; i++) {
            switch (op) {
            case 1: case 46: res[i] = a[i]; break;
            case 2: res[i] = a[i] + b[i]; break;
            case 4: res[i] = a[i] * b[i] + x[i]; break;
            case 5: res[i] = a[i] * b[i]; break;
            case 6: res[i] = a[i] == 0.0f ? 3.4028235e38f : 1.0f / a[i]; break;
            case 7: res[i] = a[i] == 0.0f ? 3.4028235e38f
                                          : 1.0f / sqrtf(fabsf(a[i])); break;
            case 8: res[i] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; break;
            case 9: res[i] = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] +
                             a[3] * b[3]; break;
            case 10: res[i] = a[i] < b[i] ? a[i] : b[i]; break;
            case 11: res[i] = a[i] >= b[i] ? a[i] : b[i]; break;
            case 12: res[i] = a[i] < b[i] ? 1.0f : 0.0f; break;
            case 13: res[i] = a[i] >= b[i] ? 1.0f : 0.0f; break;
            case 14: res[i] = exp2f(a[i]); break;
            case 15: res[i] = a[i] == 0.0f ? -3.4028235e38f
                                           : log2f(fabsf(a[i])); break;
            case 18: res[i] = a[i] * (b[i] - x[i]) + x[i]; break;
            case 19: res[i] = a[i] - floorf(a[i]); break;
            case 37: res[i] = i == 0 ? cosf(a[0]) : sinf(a[0]); break;
            case 88: res[i] = a[i] >= 0.0f ? b[i] : x[i]; break;
            case 90: res[i] = a[0] * b[0] + a[1] * b[1] + x[0]; break;
            case 91: case 92: res[i] = 0.0f; break;
            case 66: case 95:
                /* a texture: anything that depends on where and which */
                res[i] = 0.5f + 0.5f * sinf(a[0] * 3.1f + a[1] * 5.3f +
                                            a[2] * 0.7f + b[0] * 1.9f +
                                            (float)i);
                break;
            default:
                return 0;
            }
        }
        {
            unsigned type = ((d >> 28) & 7) | ((d >> 8) & 0x18);
            unsigned num = d & 0x7ff, mask = (d >> 16) & 15;
            float *reg = NULL;

            switch (type) {
            case 0: reg = m->r[num]; break;
            case 6: reg = m->o[num & 15]; break;
            case 8: reg = m->color; break;
            case 9:
                m->depth = res[0];
                m->wrote_depth = 1;
                break;
            case 3:
                m->a0 = (int)floorf(res[0] + 0.5f);
                break;
            default:
                return 0;
            }
            for (i = 0; reg && i < 4; i++) {
                if (mask & (1u << i)) {
                    reg[i] = res[i];
                }
            }
        }
        (void)has_dst;
        p = nextp;
    }
    return 1;
}

#endif
