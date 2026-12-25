#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The constants of the frame before, for a temporal upscaler: each draw gets
those of its own match, also where draws that share theirs keep them once,
and is only told that it has them already when it does. The jitter takes as
many offsets as the upscaler needs for how much it scales, and the motion
goes from where a pixel is to where it was."""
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
static uint8_t was[2][BINDINGS][DRAWS][SIZE];
static unsigned count[2][BINDINGS];
static PgraphMotionLast last[BINDINGS];
static char binding[BINDINGS][64];
int main(void)
{
    PgraphMotion *mo = pgraph_motion_new();
    unsigned frame, n, shared = 0;
    float x, y, x0 = 9, y0 = 9;

    srand(1);
    for (frame = 0; frame < 300; frame++) {
        unsigned now = frame & 1, draws = DRAWS / 2 + rand() % (DRAWS / 2);

        memset(count[now], 0, sizeof(count[now]));
        for (n = 0; n < draws; n++) {
            unsigned b = rand() % BINDINGS, nth = count[now][b]++;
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
            got = pgraph_motion_prev(mo, binding[b], ubo[b], SIZE, &last[b],
                                     changed, &same);
            want = frame && nth < count[!now][b] ? was[!now][b][nth] : ubo[b];
            memcpy(was[now][b][nth], ubo[b], SIZE);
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
