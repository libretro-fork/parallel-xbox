#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The GPU's thread draws ahead of a flip and the guest cannot tell: until the
flip is done DMA_GET stays at it and no fence or semaphore is written, then it
hears of everything in order. A method D3D turned into one that interrupts
after the thread had passed it, as it does to wait for a fence, interrupts,
and what came after is told once the guest is done with that. Nothing with an
effect that cannot be held back runs ahead."""
from pathlib import Path
import subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
source = (root / 'hw/xbox/nv2a/pfifo.c').read_text()
if '/* After a flip the console' not in source:
    print('FAIL: the GPU\'s thread waits for a flip as the GPU does')
    sys.exit(1)
source = source[source.index('/* After a flip the console'):
                source.index("/* The core's emulator thread waits with")]
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define GET_MASK(v, m) (((v) & (m)) >> __builtin_ctz(m))
enum { NV_PFIFO_CACHE1_DMA_GET, NV_PVIDEO_BUFFER = 0,
       NV_PVIDEO_BUFFER_0_USE = 1, NV_PVIDEO_BUFFER_1_USE = 16,
       NV_PGRAPH_CTX_CACHE1 = 0, NV_PGRAPH_CTX_SWITCH1_GRCLASS = 0xff,
       NV_KELVIN_PRIMITIVE = 0x97, NV_CONTEXT_PATTERN = 0x44,
       NV_CONTEXT_SURFACES_2D = 0x62, NV_BETA = 0x12, NV_IMAGE_BLIT = 0x9f,
       NV097_NO_OPERATION = 0x100, NV097_SET_FLIP_READ = 0x120,
       NV097_FLIP_INCREMENT_WRITE = 0x12c, NV097_FLIP_STALL = 0x130,
       NV097_SET_CONTEXT_DMA_REPORT = 0x1a8, NV097_GET_REPORT = 0x17d0,
       NV097_SET_COLOR_CLEAR_VALUE = 0x1d90,
       NV_PGRAPH_INTR_ERROR = 1, NV_PGRAPH_INTR_CONTEXT_SWITCH = 2 };
typedef uint64_t hwaddr;
typedef int retro_atomic_int_t;
typedef struct NV2AState NV2AState;
typedef struct {
    struct { void (*ahead_latch)(NV2AState *d); } ops;
} PGRAPHRenderer;
typedef struct {
    int waiting_for_flip, scanout_changed, sync_pending, pending;
    bool host_flip_pending;
    uint32_t regs[64];
} PGRAPHState;
struct NV2AState {
    PGRAPHState pgraph;
    struct { uint32_t start; } pcrtc;
    struct { uint32_t regs[1]; } pvideo;
    struct {
        uint32_t regs[1];
        struct {
            bool on, telling;
            uint32_t get, get_held;
            hwaddr shown, scanout;
            bool scanout_held;
            unsigned n, told;
            struct {
                enum { AHEAD_FENCE, AHEAD_SEMAPHORE, AHEAD_SPARE } what;
                uint8_t *at;
                uint32_t value, get;
            } events[256];
        } ahead;
    } pfifo;
};
static NV2AState d;
static bool flip_done;
static uint32_t fence, sem, order[600];
static unsigned n_order, latched, interrupts;
static void latch(NV2AState *s)
{
    assert(s == &d && flip_done && !n_order);
    latched++;
}
static PGRAPHRenderer renderer = { { latch } };
#define pgraph_renderer(pg) (&renderer)
#define retro_atomic_load_relaxed_int(p) (*(p))
#define retro_atomic_store_relaxed_int(p, v) (*(p) = (v))
#define retro_atomic_thread_fence_release() ((void)0)
#define retro_atomic_thread_fence_seq_cst() ((void)0)
#define pgraph_reg_r(pg, r) ((pg)->regs[r])
#define pfifo_reg_r(s, r) ((s)->pfifo.regs[r])
#define pfifo_reg_w(s, r, v) ((s)->pfifo.regs[r] = (v))
#define pgraph_pending_bit(pg, b) (((pg)->pending & (b)) != 0)
#define can_fifo_access(s) true
#define is_flip_stall_complete(s) flip_done
/* D3D's wait for a fence, right after the thread's look number race_at: the
 * spare method becomes one that interrupts, and the game sleeps if DMA_GET
 * is not there yet */
static uint32_t *race_word;
static uint32_t race_get;
static int race_at, looks;
static bool asleep;
static uint32_t ldl_le_p(const void *p)
{
    uint32_t v = *(const uint32_t *)p;

    if (race_word && looks++ == race_at) {
        race_word[-1] = NV097_NO_OPERATION | 1u << 18;
        race_word[0] = 0x310;
        asleep = d.pfifo.regs[NV_PFIFO_CACHE1_DMA_GET] < race_get;
    }
    return v;
}
static void stl_le_p(void *p, uint32_t v)
{
    *(uint32_t *)p = v;
    if (p == &sem) {
        order[n_order++] = v;
    }
}
static void pgraph_fence_publish(PGRAPHState *pg, uint32_t v)
{
    (void)pg;
    fence = v;
    order[n_order++] = v | 0x80000000u;
}
static int pgraph_method(NV2AState *s, unsigned sub, unsigned method,
                         uint32_t p, uint32_t *ps, size_t n, size_t m,
                         bool inc)
{
    (void)ps; (void)m; (void)inc;
    assert(s == &d && !sub && method == NV097_NO_OPERATION && p && n == 1);
    assert(!s->pgraph.pending);
    s->pgraph.pending |= NV_PGRAPH_INTR_ERROR;
    interrupts++;
    return 1;
}
static void pfifo_tell_guest(NV2AState *d, uint8_t *at, uint32_t value);
static bool pfifo_ahead_tell(NV2AState *d, bool all);
static void pfifo_ahead_drop(NV2AState *d);
''' + source.replace('\nvoid pfifo_', '\nstatic void pfifo_').replace(
    '\nbool pfifo_', '\nstatic bool pfifo_') + r'''
static uint32_t ring[4096];
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); \
    puts(""); return 1; } } while (0)

static void reset(void)
{
    memset(&d, 0, sizeof(d));
    memset(ring, 0, sizeof(ring));
    d.pgraph.regs[0] = NV_KELVIN_PRIMITIVE;
    d.pgraph.regs[4] = NV_CONTEXT_PATTERN;
    d.pgraph.regs[8] = NV_IMAGE_BLIT;
    d.pcrtc.start = 0x1000;
    pfifo_ahead_drop(&d);
    d.pfifo.ahead.shown = d.pcrtc.start;
    d.pgraph.waiting_for_flip = 1;
    flip_done = false;
    n_order = latched = interrupts = 0;
    fence = sem = 0;
    nv2a_set_draw_ahead(true);
}

/* the pusher at the method whose parameter is word w: false, it stays */
static bool run(unsigned w, unsigned sub, unsigned method, uint32_t p)
{
    uint32_t at = w * 4;

    ring[w - 1] = method | 1u << 18;
    ring[w] = p;
    if (d.pfifo.ahead.on) {
        d.pfifo.ahead.get = at;
        if (!pfifo_ahead_done(&d)) {
            return false;
        }
    }
    if (!d.pfifo.ahead.on) {
        d.pfifo.regs[0] = at;
    }
    if (pfifo_puller_should_stall(&d, sub, method, &ring[w])) {
        return false;
    }
    if (method == 0x1d70) {
        pfifo_tell_guest(&d, (uint8_t *)&sem, p);
    } else if (sub == 1 && method == 0x310) {
        pfifo_tell_guest(&d, NULL, p);
    }
    if (d.pfifo.ahead.on) {
        d.pfifo.ahead.get = at + 4;
    } else {
        d.pfifo.regs[0] = at + 4;
    }
    return true;
}

int main(void)
{
    static const struct { unsigned sub, method; uint32_t p; } not[] = {
        { 0, NV097_NO_OPERATION, 5 }, { 0, NV097_SET_FLIP_READ, 0 },
        { 0, NV097_FLIP_INCREMENT_WRITE, 0 }, { 0, NV097_FLIP_STALL, 0 },
        { 0, NV097_GET_REPORT, 0 }, { 0, NV097_SET_CONTEXT_DMA_REPORT, 0 },
        { 0, 0, 7 }, { 2, 0x304, 0x100010 },
    };
    unsigned i, held;

    /* off, or the front buffer not shown, or an overlay over it */
    reset();
    nv2a_set_draw_ahead(false);
    CHECK(!run(11, 0, 0x300, 1), "runs ahead when switched off");
    reset();
    d.pfifo.ahead.shown = 0x2000;
    CHECK(!run(11, 0, 0x300, 1), "draws over a picture nobody has");
    reset();
    d.pvideo.regs[0] = 1;
    CHECK(!run(11, 0, 0x300, 1), "runs ahead with an overlay");
    for (i = 0; i < ARRAY_SIZE(not); i++) {
        reset();
        CHECK(!run(11, not[i].sub, not[i].method, not[i].p) &&
                  !d.pfifo.ahead.on, "method %x runs ahead", not[i].method);
        CHECK(run(11, 0, 0x300, 1) &&
                  !run(13, not[i].sub, not[i].method, not[i].p),
              "method %x runs ahead after another", not[i].method);
    }

    /* fences and semaphores, in order, once the flip is done */
    reset();
    held = 11 * 4;
    CHECK(run(11, 0, 0x300, 1) && run(13, 0, 0x1d70, 21) &&
              run(15, 1, 0x310, 22) && run(17, 0, 0x1d70, 23),
          "does not run ahead");
    CHECK(d.pfifo.regs[0] == held && !n_order, "the guest sees it");
    CHECK(d.pfifo.ahead.on && pfifo_ahead_done(&d) && !n_order, "told early");
    flip_done = true;
    CHECK(pfifo_ahead_done(&d) && !d.pfifo.ahead.on && latched == 1 &&
              !d.pgraph.waiting_for_flip, "not done with the flip");
    CHECK(n_order == 3 && order[0] == 21 && order[1] == (22 | 0x80000000u) &&
              order[2] == 23 && d.pfifo.regs[0] == 18 * 4,
          "the guest hears of it in another order");

    /* D3D waits for the first fence: the spare method after it, in the
     * pushbuffer, becomes one that interrupts */
    for (i = 0; i < 2; i++) {
        reset();
        CHECK(run(11, 0, 0x1d70, 31) &&
                  run(13, 0, NV097_SET_COLOR_CLEAR_VALUE, 0) &&
                  run(15, 0, NV097_NO_OPERATION, 0) &&
                  run(17, 0, 0x1d70, 32), "spare methods stop it");
        ring[13 + 2 * i - 1] = NV097_NO_OPERATION | 1u << 18;
        ring[13 + 2 * i] = 0x310;
        flip_done = true;
        CHECK(!pfifo_ahead_done(&d) && interrupts == 1,
              "the guest waits for an interrupt that does not come");
        CHECK(n_order == 1 && order[0] == 31 &&
                  d.pfifo.regs[0] == (14 + 2 * i) * 4,
              "the GPU is elsewhere when it interrupts");
        d.pgraph.pending = 0;
        CHECK(pfifo_ahead_done(&d) && interrupts == 1 && n_order == 2 &&
                  order[1] == 32 && d.pfifo.regs[0] == 18 * 4 &&
                  !d.pfifo.ahead.on && latched == 1, "the rest is not told");
    }
    /* the same at any moment while the thread looks: the game does not sleep,
     * or is woken */
    for (i = 0; i < 12; i++) {
        reset();
        CHECK(run(11, 0, 0x1d70, 31) && run(13, 0, NV097_NO_OPERATION, 0) &&
                  run(15, 0, NV097_NO_OPERATION, 0) &&
                  run(17, 0, 0x1d70, 32), "spare methods stop it");
        flip_done = true;
        race_word = &ring[13 + 2 * (i & 1)];
        race_get = (13 + 2 * (i & 1)) * 4;
        race_at = i >> 1;
        looks = 0;
        asleep = false;
        if (!pfifo_ahead_done(&d)) {
            d.pgraph.pending = 0;
            pfifo_ahead_done(&d);
        }
        race_word = NULL;
        CHECK(!asleep || interrupts,
              "a game asleep for good (look %u, method %u)", i >> 1, i & 1);
    }

    /* and between the thread's looks at the method and at its parameter */
    ring[20] = NV097_NO_OPERATION | 1u << 18;
    CHECK(pfifo_made_interrupt(NV097_SET_COLOR_CLEAR_VALUE, &ring[21], 84) &&
              !pfifo_made_interrupt(0x300, &ring[21], 84) &&
              !pfifo_made_interrupt(NV097_SET_COLOR_CLEAR_VALUE, ring, 0),
          "a method changed under the thread");
    ring[20] = NV097_SET_COLOR_CLEAR_VALUE | 1u << 18;
    CHECK(!pfifo_made_interrupt(NV097_SET_COLOR_CLEAR_VALUE, &ring[21], 84),
          "a clear colour interrupts");

    /* another clear colour is not one, nor a method's parameter that looks
     * like it */
    reset();
    CHECK(run(11, 0, NV097_SET_COLOR_CLEAR_VALUE, 0), "stops");
    ring[11] = 0x123456;
    flip_done = true;
    CHECK(pfifo_ahead_done(&d) && !interrupts, "a colour interrupts");

    /* a state saved ahead of the flip has the GPU where its thread is; the
     * front buffer stays hidden */
    reset();
    CHECK(run(11, 0, 0x1d70, 41) && run(13, 0, 0x300, 1), "stops");
    CHECK(pfifo_ahead_tell(&d, true) && n_order == 1 &&
              d.pfifo.regs[0] == 14 * 4 && d.pfifo.ahead.on &&
              d.pgraph.waiting_for_flip, "saved as something else");
    CHECK(run(15, 0, 0x1d70, 42) && n_order == 1 &&
              d.pfifo.regs[0] == 14 * 4, "told after a save");
    n_order = 0; /* (latch looks) */
    flip_done = true;
    CHECK(pfifo_ahead_done(&d) && n_order == 1 && order[0] == 42 &&
              d.pfifo.regs[0] == 16 * 4, "lost after a save");

    /* more than it can hold back: it waits */
    reset();
    for (i = 0; i < 300 && run(11 + 2 * i, 0, 0x1d70, i + 1); i++) {
    }
    CHECK(i == ARRAY_SIZE(d.pfifo.ahead.events), "%u held", i);
    flip_done = true;
    CHECK(pfifo_ahead_done(&d) && n_order == i && sem == i, "lost some");
    puts("PASS: ahead of a flip, and the guest cannot tell");
    return 0;
}
'''
pusher = (root / 'hw/xbox/nv2a/pfifo.c').read_text()
pusher = pusher[pusher.index('static void pfifo_run_pusher'):]
if 'pfifo_made_interrupt(method, word_ptr' not in pusher:
    print('FAIL: the pusher runs a method the guest changed as it was')
    sys.exit(1)
user = (root / 'hw/xbox/nv2a/user.c').read_text()
user = user[user.index('case NV_USER_DMA_GET:'):]
if not 0 < user.find('retro_atomic_thread_fence_seq_cst()') < user.index(
        'r = pfifo_reg_r'):
    print('FAIL: the guest reads DMA_GET ahead of its own writes')
    sys.exit(1)
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Werror',
                    '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', str(c), '-o', str(exe)],
                   check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
