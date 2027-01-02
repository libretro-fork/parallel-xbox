#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The methods that give the shaders their matrices, lights and constants
(pgraph.c) mark a row as written when it is another than before, and only
then: games set a model's again with the next one's, the same for the most
part, and every mark has each shader compare or copy what is marked.

Each word of each method is written at random, half the time as it is. A row
is marked if and only if it changed; no write is lost.

  test-marked-writes.py [CHECKOUT] [CC]
"""
import math, re, subprocess, sys, tempfile
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1
            else Path(__file__).resolve().parents[2]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
pgraph = (root / 'hw/xbox/nv2a/pgraph/pgraph.c').read_text()
methods = (root / 'hw/xbox/nv2a/pgraph/methods.h.inc').read_text()


def body(head):
    a = pgraph.index(head)
    b = pgraph.index('{', a) + 1
    depth = 1
    while depth:
        depth += {'{': 1, '}': -1}.get(pgraph[b], 0)
        b += 1
    return pgraph[pgraph.index('{', a):b]


marks = r'(?:vsh_constants|ltctx[ab]|ltc1|light|point_params|fog_params)_dirty'
names = [n for n in re.findall(r'^DEF_METHOD_INC\(NV097, (\w+)\)', pgraph, re.M)
         if re.search(marks, body('DEF_METHOD_INC(NV097, %s)' % n)) and
         n != 'SET_TRANSFORM_CONSTANT']
if len(names) < 19:
    sys.exit('FAIL: only %d methods found' % len(names))
ranges = dict((n, math.prod(map(int, c.split('*')))) for n, c in re.findall(
    r'^DEF_METHOD_RANGE\(NV097, (\w+), ([\d*]+)\)', methods, re.M))
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ctz32(v) ((unsigned)__builtin_ctz(v))
#include "hw/xbox/nv2a/nv2a_regs.h"
typedef struct PGRAPHState {
    uint32_t vsh_constants[NV2A_VERTEXSHADER_CONSTANTS][4];
    uint32_t ltctxa[NV2A_LTCTXA_COUNT][4], ltctxb[NV2A_LTCTXB_COUNT][4];
    uint32_t ltc1[NV2A_LTC1_COUNT][4];
    float light_infinite_half_vector[NV2A_MAX_LIGHTS][3];
    float light_infinite_direction[NV2A_MAX_LIGHTS][3];
    float light_local_position[NV2A_MAX_LIGHTS][3];
    float light_local_attenuation[NV2A_MAX_LIGHTS][3];
    float point_params[8];
    uint32_t fog[2];
} Values;
typedef struct {
    Values v;
    bool vsh_constants_dirty[NV2A_VERTEXSHADER_CONSTANTS];
    bool ltctxa_dirty[NV2A_LTCTXA_COUNT], ltctxb_dirty[NV2A_LTCTXB_COUNT];
    bool ltc1_dirty[NV2A_LTC1_COUNT];
    bool light_dirty, point_params_dirty, fog_params_dirty;
} State;
#define vsh_constants v.vsh_constants
#define ltctxa v.ltctxa
#define ltctxb v.ltctxb
#define ltc1 v.ltc1
#define light_infinite_half_vector v.light_infinite_half_vector
#define light_infinite_direction v.light_infinite_direction
#define light_local_position v.light_local_position
#define light_local_attenuation v.light_local_attenuation
#define point_params v.point_params
static uint32_t pgraph_reg_r(State *pg, unsigned r)
{ return pg->v.fog[(r - NV_PGRAPH_FOGPARAM0) / 4]; }
static void pgraph_reg_w(State *pg, unsigned r, uint32_t v)
{ pg->v.fog[(r - NV_PGRAPH_FOGPARAM0) / 4] = v; }
static inline void set_marked(uint32_t *word, bool *dirty, uint32_t value)
/* MARK */
/* HANDLERS */
#undef vsh_constants
#undef ltctxa
#undef ltctxb
#undef ltc1
#undef light_infinite_half_vector
#undef light_infinite_direction
#undef light_local_position
#undef light_local_attenuation
#undef point_params
static const struct {
    const char *name;
    void (*write)(State *pg, unsigned method, uint32_t parameter);
    unsigned at, words;
} all[] = {
/* TABLE */
};
static uint32_t seed = 5;
static uint32_t any(void)
{ seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static unsigned changed;
/* rows of a table marked as they changed */
static void rows(const char *name, const void *was, const void *is,
                 const bool *dirty, unsigned n, size_t row)
{
    for (unsigned i = 0; i < n; i++) {
        bool other = memcmp((const char *)was + i * row,
                            (const char *)is + i * row, row) != 0;

        changed += other;
        if (other != dirty[i]) {
            printf("FAIL: %s, row %u: %s\n", name, i, other
                       ? "changed and not marked" : "marked and the same");
            exit(1);
        }
    }
}
int main(void)
{
    static State s;
    unsigned i, k, round, writes = 0, rewrites = 0;
    uint32_t had[sizeof(all) / sizeof(all[0])][512];

    for (i = 0; i < sizeof(s.v) / 4; i++) {
        ((uint32_t *)&s.v)[i] = any();
    }
    memset(had, 0, sizeof(had));
    for (round = 0; round < 200; round++) {
        for (i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
            for (k = 0; k < all[i].words; k++) {
                static Values was;
                bool same = round && any() % 2;
                uint32_t value = same ? had[i][k] : any();
                bool fog = !strcmp(all[i].name, "SET_FOG_PARAMS");

                /* no words of a light */
                if ((all[i].at == NV097_SET_LIGHT_AMBIENT_COLOR &&
                     k % 32 > 28) ||
                    (all[i].at == NV097_SET_BACK_LIGHT_AMBIENT_COLOR &&
                     k % 16 > 8)) {
                    continue;
                }
                was = s.v;
                memset(s.vsh_constants_dirty, 0,
                       sizeof(s) - offsetof(State, vsh_constants_dirty));
                all[i].write(&s, all[i].at + k * 4, value);
                writes++;
                rewrites += same;
                had[i][k] = value;
                changed = 0;
#define ROWS(t) rows(all[i].name, was.t, s.v.t, s.t##_dirty, \
                     sizeof(s.t##_dirty), sizeof(s.v.t[0]))
                ROWS(vsh_constants);
                ROWS(ltctxa);
                ROWS(ltctxb);
                ROWS(ltc1);
                rows(all[i].name, was.light_infinite_half_vector,
                     s.v.light_infinite_half_vector, &s.light_dirty, 1,
                     4 * sizeof(s.v.light_infinite_half_vector));
                rows(all[i].name, was.point_params, s.v.point_params,
                     &s.point_params_dirty, 1, sizeof(s.v.point_params));
                rows(all[i].name, was.fog, s.v.fog, &s.fog_params_dirty, 1,
                     sizeof(s.v.fog));
                if (!same && changed != (fog && k < 2 ? 2u : 1u)) {
                    printf("FAIL: %s, word %u: %u rows changed\n",
                           all[i].name, k, changed);
                    return 1;
                }
            }
        }
    }
    printf("PASS: %u words of %u methods, %u of them as they were: a row is "
           "marked when it changes\n", writes,
           (unsigned)(sizeof(all) / sizeof(all[0])), rewrites);
    return 0;
}
'''
handlers, table = [], []
for n in names:
    handlers.append('static void write_%s(State *pg, unsigned method, '
                    'uint32_t parameter)\n%s' %
                    (n, body('DEF_METHOD_INC(NV097, %s)' % n)))
    table.append('    { "%s", write_%s, NV097_%s, %d },' %
                 (n, n, n, ranges[n]))
mark = body('static inline void set_marked(')
code = code.replace('/* HANDLERS */', '\n'.join(handlers)).replace(
    '/* TABLE */', '\n'.join(table))

with tempfile.TemporaryDirectory(prefix='marked-writes-') as tmp:
    src, exe = Path(tmp) / 't.c', Path(tmp) / 't.exe'

    def run(mark):
        src.write_text(code.replace('/* MARK */', mark))
        subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                        '-fno-strict-aliasing', '-fsanitize=undefined',
                        '-fsanitize-undefined-trap-on-error', '-I' + str(root),
                        '-o', str(exe), str(src)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True,
                              timeout=120)

    good = run(mark)
    print(good.stdout, end='')
    if good.returncode:
        sys.exit(good.stderr or 1)
    for name, bad in (
            ('marked at every write',
             '{ *word = value; *dirty = true; }'),
            ('never marked', '{ (void)dirty; *word = value; }'),
            ('a mark taken back',
             '{ *dirty = *word != value; *word = value; if (0) { }'
             ' *dirty &= value & 1; }')):
        assert run(bad).returncode, name
        print('Rejected:', name)
