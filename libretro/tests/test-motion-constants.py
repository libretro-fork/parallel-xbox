#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The constants of the frame before, for a temporal upscaler: each draw gets
those of its own match, by the geometry it draws or by its place in the frame,
whichever is closer, also where draws that share theirs keep them once, and is
only told that it has them already when it does. The jitter takes as many
offsets as the upscaler needs for how much it scales, the motion goes from
where a pixel is to where it was, and a blended draw writes its own where it
covers what is behind it."""
from pathlib import Path
import subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
glsl = root / 'hw/xbox/nv2a/pgraph/glsl'
source = (glsl / 'motion.c').read_text()
source_text = source
source = source[source.index('/* The constants of the frame before, for a'):]
header = (glsl / 'motion.h').read_text()
if 'PgraphMotionLast' not in header:
    print('FAIL: every draw keeps constants of its own')
    sys.exit(1)
if '"  fragMotion = vec4(mvPrev / mvCur.w - "' not in source_text:
    print('FAIL: motion vectors do not point back to the frame before')
    sys.exit(1)
if 'fragMotion.a = step(' not in source_text or \
        'PGRAPH_MOTION_BLEND' not in header:
    print('FAIL: a blended draw leaves the motion of what is behind it')
    sys.exit(1)
if 'uint32_t geometry' not in header:
    print('FAIL: draws are told apart by their place in the frame alone')
    sys.exit(1)
types = header[header.index('typedef struct PgraphMotion PgraphMotion;'):
               header.rindex('#endif')]
code = r'''
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define g_malloc malloc
#define g_malloc0(n) calloc(1, n)
#define g_free free
''' + types + source + r'''
#define BINDINGS 7
#define DRAWS 400
#define SIZE 96
static uint8_t ubo[BINDINGS][SIZE], held[BINDINGS][SIZE];
#define MESHES 3
static uint8_t was[2][BINDINGS][DRAWS][SIZE];
static uint8_t was_mesh[2][BINDINGS][MESHES][DRAWS][SIZE];
static unsigned count[2][BINDINGS], count_mesh[2][BINDINGS][MESHES];
static PgraphMotionLast last[BINDINGS];
static char binding[BINDINGS][64];

/* Things that share a binding, each at a place of its own that moves by a
 * tenth a frame, 10 apart. Drawn in another order every frame with a mesh
 * each (leaves), or in the same order with another mesh (birds): either way
 * each has its own of the frame before. */
static int things(PgraphMotion *mo, bool leaves)
{
    PgraphMotionLast l = { 0 };
    char bound;
    unsigned frame, i;

    for (frame = 0; frame < 20; frame++) {
        for (i = 0; i < 40; i++) {
            unsigned thing = leaves ? (i * 7 + frame * 3) % 40 : i;
            uint32_t mesh = leaves ? thing * 64 : (i + frame) % 5 * 64;
            float at[24] = { 0 }, was;
            bool same;
            const uint8_t *got;

            at[0] = thing * 10.0f + frame * 0.1f;
            got = pgraph_motion_prev(mo, &bound, mesh, (uint8_t *)at,
                                     sizeof(at), &l, true, &same);
            memcpy(&was, got, sizeof(was));
            if (frame && fabsf(at[0] - was - 0.1f) > 0.01f) {
                printf("FAIL: %s %u was at %f, is at %f\n",
                       leaves ? "leaf" : "bird", thing, was, at[0]);
                return 1;
            }
        }
        pgraph_motion_frame(mo);
    }
    pgraph_motion_free(mo);
    return 0;
}

int main(void)
{
    if (things(pgraph_motion_new(), true) ||
        things(pgraph_motion_new(), false)) {
        return 1;
    }
    /* no colour, no blending, over what is there, added to it */
    if (pgraph_motion_blend(0x54a, false) != PGRAPH_MOTION_KEEP ||
        pgraph_motion_blend(0x542, true) != PGRAPH_MOTION_WRITE ||
        pgraph_motion_blend(0x54a, true) != PGRAPH_MOTION_BLEND ||
        pgraph_motion_blend(0x14a, true) != PGRAPH_MOTION_KEEP) {
        puts("FAIL: which draws write their motion");
        return 1;
    }
    PgraphMotion *mo = pgraph_motion_new();
    unsigned frame, n, shared = 0;
    float x, y, x0 = 9, y0 = 9;

    srand(1);
    for (frame = 0; frame < 300; frame++) {
        unsigned now = frame & 1, draws = DRAWS / 2 + rand() % (DRAWS / 2);

        memset(count[now], 0, sizeof(count[now]));
        memset(count_mesh[now], 0, sizeof(count_mesh[now]));
        for (n = 0; n < draws; n++) {
            unsigned b = rand() % BINDINGS, nth = count[now][b]++;
            unsigned mesh = rand() % MESHES;
            unsigned of_mesh = count_mesh[now][b][mesh]++;
            bool changed = rand() % 3 == 0, same;
            const uint8_t *got, *want;

            if (changed) {
                ubo[b][rand() % SIZE] = (uint8_t)rand();
            }
            if (rand() % 200 == 0) {
                /* changed at a draw that writes no motion */
                ubo[b][rand() % SIZE] = (uint8_t)rand();
                last[b].frame = 0;
            }
            got = pgraph_motion_prev(mo, binding[b], mesh * 2, ubo[b], SIZE,
                                     &last[b], changed, &same);
            want = NULL;
            if (frame && of_mesh < count_mesh[!now][b][mesh]) {
                want = was_mesh[!now][b][mesh][of_mesh];
            }
            if (frame && nth < count[!now][b] &&
                (!want || apart(ubo[b], was[!now][b][nth], SIZE) <
                              apart(ubo[b], want, SIZE))) {
                want = was[!now][b][nth];
            }
            if (!want) {
                want = ubo[b];
            }
            memcpy(was[now][b][nth], ubo[b], SIZE);
            memcpy(was_mesh[now][b][mesh][of_mesh], ubo[b], SIZE);
            if (memcmp(got, want, SIZE)) {
                printf("FAIL: frame %u: another draw's constants\n", frame);
                return 1;
            }
            if (same && memcmp(held[b], want, SIZE)) {
                printf("FAIL: frame %u: told it has what it has not\n",
                       frame);
                return 1;
            }
            memcpy(held[b], got, SIZE);
            shared += same;
        }
        pgraph_motion_jitter(mo, &x, &y);
        if (fabsf(x) > 0.5f || fabsf(y) > 0.5f || (x == x0 && y == y0)) {
            puts("FAIL: the jitter");
            return 1;
        }
        x0 = x;
        y0 = y;
        pgraph_motion_frame(mo);
    }
    for (n = 0; n < 5; n++) {
        /* render / output: 1, 2/3, 1/2, 1/3 and, no bias told yet, none */
        static const float bias[5] = { -1, -1.584963f, -2, -2.584963f, 0 };
        static const unsigned want[5] = { 16, 18, 32, 72, 16 };
        unsigned i;

        pgraph_motion_scale(mo, (int)(bias[n] * 256));
        pgraph_motion_frame(mo);
        pgraph_motion_jitter(mo, &x0, &y0);
        for (i = 1; i < 200; i++) {
            pgraph_motion_frame(mo);
            pgraph_motion_jitter(mo, &x, &y);
            if (x == x0 && y == y0) {
                break;
            }
        }
        if (i != want[n]) {
            printf("FAIL: %u offsets for a bias of %.2f, not %u\n", i,
                   bias[n], want[n]);
            return 1;
        }
    }
    pgraph_motion_free(mo);
    if (!shared) {
        puts("FAIL: no draw shares constants");
        return 1;
    }
    puts("PASS: each draw has the constants of its match, kept once");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Werror',
                    '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', str(c), '-o', str(exe),
                    '-lm'], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
