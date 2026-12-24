#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Direct3D 12: a game on a slow GPU is held at its flips and never gets
further ahead (a full ring held it in the middle of a frame), and states that
draw the same are one pipeline state."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
nv2a = root / 'hw/xbox/nv2a/pgraph'
back = (nv2a / 'd3d12/back.c').read_text()
front = (nv2a / 'd3d11/renderer.c').read_text()


def function(source, start):
    found = re.search(r'^' + re.escape(start) + r'[^;{]*\n\{.*?^\}', source,
                      re.M | re.S)
    return found.group() if found else ''


ahead = re.search(r'^#define X12_FLIPS_AHEAD.*$', back, re.M)
recipe = re.search(r'^typedef struct X12Recipe \{.*?^\} X12Recipe;', back,
                   re.M | re.S)
ready = function(front, 'static bool pgraph_d3d11_flip_stall_ready(')
plain = function(back, 'static void recipe_plain(')
code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PGRAPH_D3D12
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); return 1; } } while (0)
enum { D3D12_LOGIC_OP_NOOP = 4, D3D12_BLEND_ZERO = 1, D3D12_BLEND_ONE = 2,
       D3D12_BLEND_OP_ADD = 1, D3D12_COMPARISON_FUNC_ALWAYS = 8,
       D3D12_STENCIL_OP_KEEP = 1 };
/* AHEAD */
typedef struct X12 { unsigned flip_fence[X12_FLIPS_AHEAD + 1], flips;
                     unsigned submitted; } X12;
typedef struct { X12 *ctx; } PGRAPHD3D11State;
typedef struct { struct { PGRAPHD3D11State *d3d11_renderer_state;
                          bool host_flip_pending; } pgraph; } NV2AState;
static unsigned gpu;
static unsigned completed(X12 *x) { (void)x; return gpu; }
/* a frame is three submits */
static void pgraph_d3d11_present(NV2AState *d)
{ d->pgraph.d3d11_renderer_state->ctx->submitted += 3; }
/* PRODUCTION */
/* RECIPE */
int main(void)
{
    /* from close to the wrap of the fence's value */
    X12 x = { .submitted = 0xffffff00u };
    PGRAPHD3D11State r = { &x };
    NV2AState d = { { &r, false } };
    unsigned frame, polls = 0, held = 0, worst = 0;

    gpu = x.submitted;
    for (frame = 0; frame < 1000; frame++) {
        pgraph_d3d11_flip_stall(&d);
        while (d.pgraph.host_flip_pending) {
            held++;
            CHECK(held < 100000, "a flip is never let go");
            if (READY(&d)) {
                d.pgraph.host_flip_pending = false;
            } else if (++polls % 7 == 0 && gpu != x.submitted) {
                gpu++;
            }
        }
        if (x.submitted - gpu > worst) {
            worst = x.submitted - gpu;
        }
    }
    CHECK(worst <= 3 * X12_FLIPS_AHEAD,
          "the game got %u submits ahead of the GPU", worst);
    /* and a GPU that keeps up holds nothing */
    held = 0;
    for (frame = 0; frame < 100; frame++) {
        gpu = x.submitted;
        pgraph_d3d11_flip_stall(&d);
        held += d.pgraph.host_flip_pending;
    }
    CHECK(!held, "%u flips held on a GPU that keeps up", held);
    FOLD
    puts("PASS: flips hold the game to the GPU, equal states are one");
    return 0;
}
'''
fold = r'''
    {
        X12Recipe a, b;

        memset(&a, 0, sizeof(a));
        memset(&b, 0, sizeof(b));
        b.blend[0][1] = 5;     /* factors of a blend that is off */
        b.blend[1][4] = 6;
        b.depth[2] = 3;        /* the function of a depth test that is off */
        b.depth[4] = 0xff;     /* and of a stencil test */
        b.depth[9] = 2;
        recipe_plain(&a);
        recipe_plain(&b);
        CHECK(!memcmp(&a, &b, sizeof(a)), "states that draw the same differ");
        b.blend[0][8] = 7;     /* what is written counts, blend or not */
        recipe_plain(&b);
        CHECK(memcmp(&a, &b, sizeof(a)), "a write mask was folded away");
        memset(&b, 0, sizeof(b));
        b.depth[0] = b.depth[3] = b.blend[0][0] = 1;
        b.depth[2] = 3;
        b.depth[5] = 0x7f;
        b.blend[0][2] = 6;
        a = b;
        recipe_plain(&b);
        a.blend[0][7] = b.blend[0][7];
        CHECK(!memcmp(a.blend[0], b.blend[0], sizeof(a.blend[0])) &&
              !memcmp(a.depth, b.depth, sizeof(a.depth)),
              "a state in use was changed");
    }
'''
assert 'PGRAPH_D3D12' not in front or not ready or \
    re.search(r'\.flip_stall_ready = pgraph_d3d11_flip_stall_ready', front)
production = '\n'.join(function(back, s) for s in (
    'void x12_flip(', 'int x12_flip_ready('))
production += '\n' + function(front, 'static void pgraph_d3d11_flip_stall(')
production += '\n' + ready
code = code.replace('/* AHEAD */', ahead.group() if ahead
                    else '#define X12_FLIPS_AHEAD 1')
code = code.replace('/* PRODUCTION */', production)
code = code.replace('READY(&d)', 'pgraph_d3d11_flip_stall_ready(&d)' if ready
                    else 'true')
code = code.replace('/* RECIPE */', recipe.group() + '\n' + plain
                    if plain else '')
code = code.replace('FOLD', fold if plain else
                    'CHECK(0, "states that draw the same are not one");')
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Werror',
                    '-Wno-unused-function', '-fsanitize=undefined',
                    str(c), '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
