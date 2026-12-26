#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Handing work to the GPU early never makes the thread that draws wait for
it: neither after so many draws nor at a render target switch is a recording
submitted while the one that would be begun next still runs, and it is as
soon as that has run."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
vk = root / 'hw/xbox/nv2a/pgraph/vk'
draw = (vk / 'draw.c').read_text()
surface = (vk / 'surface.c').read_text()


def function(source, name):
    m = re.search(r'^(?:static )?(?:void|bool) ' + name + r'\([^;{]*\)\n\{',
                  source, re.M)
    if not m:
        print(f'FAIL: no {name}')
        sys.exit(1)
    return source[m.start():source.index('\n}\n', m.start()) + 3]


code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define PGRAPH_VK_SLOTS 2
#define VK_SUCCESS 0
#define VK_NOT_READY 1
enum { VK_FINISH_REASON_EAGER = 1, FLIP };
typedef struct {
    bool in_command_buffer, slot_fence_pending[PGRAPH_VK_SLOTS];
    int slot, device;
    struct { size_t lo, hi; } ahead;
    uint32_t slot_submit[PGRAPH_VK_SLOTS], settled_submit, submit_count;
    int slot_fence[PGRAPH_VK_SLOTS];
    unsigned eager_draw_count, eager_count, eager_interval, rt_switches;
} PGRAPHVkState;
typedef struct { PGRAPHVkState *vk_renderer_state; } PGRAPHState;
static double now, busy, end[PGRAPH_VK_SLOTS], waited;
static double work; /* the GPU's, of the open recording */
static unsigned submits, eager;

static int vkGetFenceStatus(int device, int fence)
{
    (void)device;
    return now >= end[fence] ? VK_SUCCESS : VK_NOT_READY;
}

static void pgraph_vk_slot_retired(PGRAPHState *pg, int slot)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    assert(now >= end[slot] && !r->slot_fence_pending[slot]);
    r->settled_submit = r->slot_submit[slot];
}

static void pgraph_vk_finish(PGRAPHState *pg, int reason)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    assert(r->in_command_buffer);
    busy = (busy > now ? busy : now) + work;
    work = 0;
    end[r->slot] = busy;
    r->slot_submit[r->slot] = ++r->submit_count;
    r->slot_fence_pending[r->slot] = true;
    r->in_command_buffer = false;
    r->slot = (r->slot + 1) % PGRAPH_VK_SLOTS;
    submits++;
    eager += reason == VK_FINISH_REASON_EAGER;
}

/* a draw's begin: the slot's last submission has to have run */
static void begin(PGRAPHVkState *r)
{
    if (r->in_command_buffer) {
        return;
    }
    if (r->slot_fence_pending[r->slot]) {
        if (now < end[r->slot]) {
            waited += end[r->slot] - now;
            now = end[r->slot];
        }
        r->slot_fence_pending[r->slot] = false;
        r->settled_submit = r->slot_submit[r->slot];
    }
    r->in_command_buffer = true;
}
''' + function(draw, 'pgraph_vk_next_slot_free') + \
    function(draw, 'eager_submit_after_draw') + \
    function(surface, 'eager_submit_at_switch') + r'''
int main(void)
{
    /* the GPU's time for a draw, the CPU's being one: from nothing to more
     * than there is */
    static const double gpu[] = { 0.0, 0.2, 0.5, 0.9, 1.5 };
    unsigned g, frame, n;

    for (g = 0; g < sizeof(gpu) / sizeof(gpu[0]); g++) {
        PGRAPHVkState r = { .slot_fence = { 0, 1 }, .eager_interval = 3 };
        PGRAPHState pg = { &r };

        now = busy = end[0] = end[1] = waited = work = 0;
        submits = eager = 0;
        for (frame = 0; frame < 50; frame++) {
            double flip;

            for (n = 0; n < 800; n++) {
                /* passes of a few draws, and one of many */
                if (n < 400 ? n % 25 == 0 : n == 400) {
                    eager_submit_at_switch(&pg);
                }
                begin(&r);
                work += gpu[g];
                now += 1;
                eager_submit_after_draw(&pg);
            }
            if (waited) {
                printf("FAIL: the GPU at %.1f of the CPU's time: a draw "
                       "waited %.1f for it\n", gpu[g], waited);
                return 1;
            }
            begin(&r);
            pgraph_vk_finish(&pg, FLIP);
            /* the flip waits its turn without blocking
             * (pgraph_vk_flip_stall_ready) */
            flip = end[r.slot];
            if (r.slot_fence_pending[r.slot] && flip > now) {
                now = flip;
            }
        }
        /* a GPU that keeps up has all of a frame but the end of it early */
        if (gpu[g] < 0.6 && eager < 50 * 5) {
            printf("FAIL: only %u early submissions in 50 frames\n", eager);
            return 1;
        }
    }
    puts("PASS: work goes to the GPU early, and nothing waits for that");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Werror',
                    '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', str(c), '-o', str(exe)],
                   check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
