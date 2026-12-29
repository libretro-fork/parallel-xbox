#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A state loaded while the game's start still has work under way that a
state cannot replace (Fast I/O, the expansion memory), and before the first
retro_run: retro_unserialize() lets the game run on until it is done, each
run with the GPU's thread done with the one before.

  test-state-load-early.py [CC]
"""
import os, re, subprocess, sys, tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
cc = sys.argv[1] if len(sys.argv) > 1 else 'cc'
ui = (root / 'ui/libretro.c').read_text()
state = (root / 'ui/libretro-state.c').read_text()


def function(source, head):
    a = source.index(head)
    b = source.index('{', a) + 1
    depth = 1
    while depth:
        depth += {'{': 1, '}': -1}.get(source[b], 0)
        b += 1
    return source[a:b]


# Whatever has lr_state_load() refuse a state for now is waited for.
load = function(state, 'bool lr_state_load(')
ours = function(state, 'bool lr_state_load_pending(')
fast = function((root / 'patches/doa3/xemu-doa3-file-runtime.inc').read_text(),
                'bool xemu_doa3_fast_io_pending(')
for name in set(re.findall(r'\b(\w+_pending)\(\)', load)):
    assert name + '()' in ours + fast, name + ' refuses a state, unwaited for'

limit = re.search(r'#define LR_LOAD_RUNS .*', ui)[0]
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define RETRO_API
#define LRLOG_INFO(...) ((void)0)
enum { LR_CMD_START, LR_CMD_FRAME, LR_CMD_LOAD };
enum { RETRO_LOG_WARN, RETRO_MESSAGE_TARGET_ALL,
       RETRO_MESSAGE_TYPE_NOTIFICATION };
#define RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION 1
#define RETRO_ENVIRONMENT_SET_MESSAGE_EXT 2
struct retro_message_ext { const char *msg; unsigned duration, priority;
    int level, target, type, progress; };
static bool environ_cb(unsigned c, void *d) { (void)c; (void)d; return false; }
static bool emu_initialized, context_ready, game_loaded, lr_state_disk_newer;
static bool starts, use_gl;
static void *lr_state_buf;
static size_t lr_state_len;
static int pending, frames, loads, begun, discards, clocks;
/* the GPU's thread still has the game's first work, which the game polls for */
static int gpu, waits, nv2a_libretro_waiter;
static int nv2a_libretro_waits_for_flips;
static bool bql, fenced;
static void bql_lock(void) { assert(!bql); bql = true; }
static void bql_unlock(void) { assert(bql); bql = false; }
static void retro_atomic_store_relaxed_int(int *p, int v)
{
    *p = v;
    fenced = false;
}
static void retro_atomic_thread_fence_seq_cst(void) { fenced = true; }
static bool lr_devices_busy(void)
{
    assert(bql && nv2a_libretro_waiter && fenced);
    return gpu > 0;
}
static void lr_wait_for_device(void)
{
    assert(bql && gpu > 0);
    waits++;
    gpu = 0;
}
static bool lr_state_load_pending(void) { return pending > 0; }
static void lr_advance_service_clock(void) { clocks++; }
static void libretro_audio_discard(void) { discards++; }
static bool lr_command(int c)
{
    if (c == LR_CMD_START) { begun++; return starts; }
    assert(emu_initialized && begun <= 1);
    if (c == LR_CMD_FRAME) {
        assert(!loads && nv2a_libretro_waits_for_flips);
        frames++;
        if (pending != 99999 && !gpu) pending--;
        return true;
    }
    assert(!bql && !nv2a_libretro_waiter &&
           !nv2a_libretro_waits_for_flips);
    loads++;
    return !lr_state_load_pending() && lr_state_buf && lr_state_len == 4;
}
''' + limit + '\n' + function(ui, 'static void lr_wait_between_runs(') + '\n' + \
    function(ui, 'static void lr_run_to_load(') + '\n' + \
    function(ui, 'RETRO_API bool retro_unserialize(') + r'''
static bool run(bool init, bool ctx, bool game, bool start, int wait)
{
    emu_initialized = init; context_ready = ctx; game_loaded = game;
    starts = start; pending = wait;
    frames = loads = begun = discards = clocks = waits = 0;
    return retro_unserialize("data", 4);
}
int main(void)
{
    /* nothing under way: at once, not a frame run */
    assert(run(true, true, true, true, 0) && !frames && loads == 1 && !begun);
    /* until it is done and no longer, nothing of it heard */
    assert(run(true, true, true, true, 376) && frames == 376 && loads == 1);
    assert(discards == 376 && clocks == 376);
    /* before the first run: the machine is built for it */
    assert(run(false, true, true, true, 150) && begun == 1 && frames == 150 &&
           emu_initialized);
    /* no context, no game, no machine */
    assert(!run(false, false, true, true, 0) && !begun && !loads);
    assert(!run(false, true, false, true, 0) && !begun && !loads);
    assert(!run(false, true, true, false, 0) && begun == 1 && !loads &&
           !emu_initialized);
    use_gl = true;
    assert(!run(false, true, true, true, 0) && !begun && !loads);
    assert(run(true, true, true, true, 3) && frames == 3 && loads == 1);
    use_gl = false;
    /* the GPU's thread still starting up: waited for once, not run past */
    gpu = 1;
    assert(run(true, true, true, true, 20) && frames == 21 && waits == 1 &&
           loads == 1);
    /* what does not end is given up on, and the load says no */
    assert(!run(true, true, true, true, 99999) &&
           frames == LR_LOAD_RUNS &&
           loads == 1);
    assert(!retro_unserialize(NULL, 4));
    puts("PASS a state loads as soon as the game's start lets it");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='state-load-early-') as tmp:
    src, exe = os.path.join(tmp, 't.c'), os.path.join(tmp, 't.exe')
    Path(src).write_text(code)
    subprocess.run([cc, '-O1', '-Wall', '-Wextra', '-Werror', '-o', exe, src],
                   check=True)
    subprocess.run([exe], check=True)
