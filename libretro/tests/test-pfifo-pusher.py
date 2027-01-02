#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The pusher and the puller (pfifo.c) against a plain reading of a command
buffer: jumps, calls, returns, methods increasing or not, methods that take
several words, one or, for now, none; a PUT anywhere in it, between a method
and its parameters too. The same methods with the same words reach PGRAPH, and
the registers a guest can read end up the same. A command's parameters are
taken in the pass that read it: of one that is there whole, one look at what
may want the lock or the surfaces.

  test-pfifo-pusher.py [CHECKOUT] [CC]
"""
import subprocess, sys, tempfile
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1
            else Path(__file__).resolve().parents[2]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
pfifo = (root / 'hw/xbox/nv2a/pfifo.c').read_text()


def function(source, head):
    a = source.index(head)
    b = source.index('{', a) + 1
    depth = 1
    while depth:
        depth += {'{': 1, '}': -1}.get(source[b], 0)
        b += 1
    return source[a:b]


code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define ctz32(v) ((unsigned)__builtin_ctz(v))
#include "hw/xbox/nv2a/nv2a_regs.h"
typedef uint64_t hwaddr;
typedef int QemuMutex;
enum FIFOEngine { ENGINE_SOFTWARE, ENGINE_GRAPHICS, ENGINE_DVD };
typedef struct { uint32_t handle; hwaddr instance; enum FIFOEngine engine;
    unsigned channel_id; bool valid; } RAMHTEntry;
typedef struct NV2AState NV2AState;
typedef struct { struct { void (*cpu_access_service)(NV2AState *); } ops; }
    PGRAPHRenderer;
typedef struct { struct { int touched, dl_pending; } cpu; } PGRAPHState;
struct NV2AState {
    PGRAPHState pgraph;
    struct {
        int regs[0x2000], guest_waiting;
        QemuMutex lock;
        struct { bool on; uint32_t get; } ahead;
    } pfifo;
};
#define PFIFO_METHOD_BATCH 64
#define NV2A_DPRINTF(...) ((void)0)
#define pgraph_renderer(pg) (&renderer)
static const PGRAPHRenderer renderer;
static uint32_t ring[4096];
static uint32_t pfifo_reg_r(NV2AState *d, unsigned r)
{ return (uint32_t)d->pfifo.regs[r]; }
static void pfifo_reg_w(NV2AState *d, unsigned r, uint32_t v)
{ d->pfifo.regs[r] = (int)v; }
#define PFIFO_REG_SET_MASK(d, r, mask, v) do { \
    uint32_t v_ = pfifo_reg_r(d, r); SET_MASK(v_, mask, v); \
    pfifo_reg_w(d, r, v_); } while (0)
static int retro_atomic_load_relaxed_int(int *p) { return *p; }
static int *waiting;
static unsigned looks;
static int retro_atomic_load_acquire_int(int *p)
{ looks += p == waiting; return *p; }
static void qemu_mutex_lock(QemuMutex *m) { assert(!*m); *m = 1; }
static void qemu_mutex_unlock(QemuMutex *m) { assert(*m); *m = 0; }
static uint32_t ldl_le_p(const void *p)
{ uint32_t v; memcpy(&v, p, 4); return v; }
static uint8_t *nv_dma_map(NV2AState *d, hwaddr at, hwaddr *len)
{ *len = sizeof(ring) - 1; return (uint8_t *)ring; }
static bool can_fifo_access(NV2AState *d) { return true; }
static bool pgraph_pending_bit(PGRAPHState *pg, uint32_t bit) { return false; }
static bool pfifo_ahead_done(NV2AState *d) { return true; }
static bool pfifo_puller_should_stall(NV2AState *d, unsigned s, unsigned m,
                                      uint32_t *w) { return false; }
static bool pfifo_made_interrupt(unsigned m, const uint32_t *w, uint32_t get)
{ return false; }
static RAMHTEntry ramht_lookup(NV2AState *d, uint32_t handle)
{ return (RAMHTEntry){ handle, handle ^ 0x5a50, ENGINE_GRAPHICS, 0, true }; }
static void pgraph_context_switch(NV2AState *d, unsigned channel) { }

static uint32_t seed = 11;
static uint32_t any(uint32_t n)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed % n;
}
/* what a method takes: decided by where its word is, so that the model
 * comes to the same */
static uint8_t takes[4096];
static bool deaf;             /* a method that takes nothing yet */
typedef struct { uint32_t sub, method, value, words, inc, status; } Call;
static Call calls[2][20000];
static unsigned n_calls[2];
static int take(size_t at, size_t words)
{
    if (deaf && takes[at] == 9) {
        return -1;
    }
    return 1 + (int)MIN(takes[at] % 9 ? 0 : 3, words - 1);
}
static void note(int who, Call c)
{
    assert(n_calls[who] < 20000);
    calls[who][n_calls[who]++] = c;
}
static ssize_t pgraph_method(NV2AState *d, unsigned sub, unsigned method,
                             uint32_t value, uint32_t *words, size_t n,
                             size_t ahead, bool inc)
{
    size_t at = (size_t)(words - ring);
    int got = take(at, n);

    assert(d->pfifo.lock && ahead >= n);
    /* where the guest sees the pusher while this runs */
    assert(pfifo_reg_r(d, NV_PFIFO_CACHE1_DMA_GET) == at * 4);
    if (got > 0) {
        note(0, (Call){ sub, method, value, (uint32_t)n, inc,
                        pfifo_reg_r(d, NV_PFIFO_CACHE1_STATUS) &
                            NV_PFIFO_CACHE1_STATUS_LOW_MARK });
    }
    return got;
}
''' + '\n'.join(function(pfifo, h) for h in (
    'static ssize_t pfifo_run_puller(',
    'static bool pfifo_pusher_should_stall(',
    'static void pfifo_pusher_at(',
    'static void pfifo_run_pusher(NV2AState *d)\n{')) + r'''
/* the plain reading */
static struct { uint32_t get, method, sub, count, type, dcount, ret, jmp,
                command, data, engine; bool in; } p;
static uint32_t been[20000];
static unsigned n_been;
static void model(uint32_t put)
{
    while (p.get != put) {
        if (n_been < 20000) {
            been[n_been++] = p.get;
        }
        uint32_t at = p.get / 4, w = ring[at];
        size_t words = (put >= p.get ? put : sizeof(ring)) / 4 - at;

        if (p.count) {
            size_t n = MIN(p.count, words);
            int got = take(at, n);

            p.data = w;
            if (!p.method) {
                p.engine |= 1u << (4 * p.sub);
            }
            if (got <= 0) {
                return;
            }
            note(1, (Call){ p.sub, p.method,
                            !p.method || (p.method >= 0x180 &&
                                          p.method < 0x200) ? w ^ 0x5a50 : w,
                            (uint32_t)n, !p.type, 0 });
            p.get += 4 * got;
            p.method += p.type ? 0 : 4 * got;
            p.count -= got;
            p.dcount += got;
            continue;
        }
        p.command = w;
        p.get += 4;
        if ((w & 0xe0000003) == 0x20000000) {
            p.jmp = p.get;
            p.get = w & 0x1fffffff;
        } else if ((w & 3) == 1) {
            p.jmp = p.get;
            p.get = w & ~3u;
        } else if ((w & 3) == 2) {
            p.ret = p.get;
            p.in = true;
            p.get = w & ~3u;
        } else if (w == 0x20000) {
            p.get = p.ret;
            p.in = false;
        } else {
            p.method = w & 0x1ffc;
            p.sub = w >> 13 & 7;
            p.count = w >> 18 & 0x7ff;
            p.type = w >> 30;
            p.dcount = 0;
        }
    }
}
static NV2AState d;
static void same(void)
{
    uint32_t s = pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_STATE);
    uint32_t b = pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_SUBROUTINE);

    assert(n_calls[0] == n_calls[1]);
    assert(!memcmp(calls[0], calls[1], n_calls[0] * sizeof(Call)));
    assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_GET) == p.get);
    assert(GET_MASK(s, NV_PFIFO_CACHE1_DMA_STATE_METHOD) << 2 ==
           (p.method & 0x1ffc));
    assert(GET_MASK(s, NV_PFIFO_CACHE1_DMA_STATE_SUBCHANNEL) == p.sub);
    assert(GET_MASK(s, NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT) == p.count);
    assert(GET_MASK(s, NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE) == p.type);
    assert(!GET_MASK(s, NV_PFIFO_CACHE1_DMA_STATE_ERROR));
    assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_DCOUNT) == p.dcount);
    assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_RSVD_SHADOW) == p.command);
    assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_DATA_SHADOW) == p.data);
    assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_DMA_GET_JMP_SHADOW) == p.jmp);
    assert(GET_MASK(b, NV_PFIFO_CACHE1_DMA_SUBROUTINE_STATE) == p.in);
    assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_ENGINE) == p.engine);
}
int main(void)
{
    unsigned round, total = 0, stalls = 0, halves = 0, plain = 0;

    for (round = 0; round < 4000; round++) {
        /* straight code, now and then a jump on, a call to the end */
        uint32_t at = 0, i, sub = 3900 + any(20), end = 0;

        memset(&d, 0, sizeof(d));
        memset(&p, 0, sizeof(p));
        n_calls[0] = n_calls[1] = 0;
        for (i = 0; i < 4096; i++) {
            ring[i] = any(2) ? any(0xffffffff) : 0;
            takes[i] = (uint8_t)any(20);
        }
        ring[sub] = 0x40000000 | 2 << 18 | 0x1808;
        ring[sub + 3] = 0x20000;
        /* the object, on each channel */
        for (i = 0; i < 8; i++) {
            ring[at] = 1 << 18 | i << 13;
            at += 2;
        }
        while (at < 3000) {
            uint32_t n = any(any(8) ? 6 : 70), k = any(40);

            if (k == 0) {
                uint32_t to = at + 1 + any(50);

                ring[at] = any(2) ? to * 4 | 1 : 0x20000000 | to * 4;
                at = to;
                continue;
            }
            if (k == 1) {
                ring[at++] = sub * 4 | 2;
                continue;
            }
            /* (no words: a method of none) */
            ring[at] = (any(4) ? 0 : 0x40000000u) | n << 18 | any(8) << 13 |
                       (0x100 + 4 * any(0x600));
            at += 1 + n;
            end = at;
        }
        pfifo_reg_w(&d, NV_PFIFO_CACHE1_PUSH0, NV_PFIFO_CACHE1_PUSH0_ACCESS);
        pfifo_reg_w(&d, NV_PFIFO_CACHE1_PULL0, NV_PFIFO_CACHE1_PULL0_ACCESS);
        pfifo_reg_w(&d, NV_PFIFO_CACHE1_DMA_PUSH,
                    NV_PFIFO_CACHE1_DMA_PUSH_ACCESS);
        pfifo_reg_w(&d, NV_PFIFO_CACHE1_PUSH1, NV_PFIFO_CACHE1_PUSH1_MODE);
        pfifo_reg_w(&d, NV_PFIFO_MODE, 1);
        waiting = &d.pfifo.guest_waiting;
        d.pfifo.lock = 1;
        /* the guest is not done writing: up to some word of it */
        deaf = false;
        n_been = 0;
        model(end * 4);
        i = been[any(n_been)];
        memset(&p, 0, sizeof(p));
        n_calls[1] = 0;
        pfifo_reg_w(&d, NV_PFIFO_CACHE1_DMA_PUT, i);
        pfifo_run_pusher(&d);
        model(i);
        same();
        halves += p.count != 0;
        pfifo_reg_w(&d, NV_PFIFO_CACHE1_DMA_PUT, end * 4);
        /* stopped at the methods that take nothing yet, then on */
        deaf = true;
        pfifo_run_pusher(&d);
        model(end * 4);
        same();
        stalls += p.get != end * 4;
        if (p.get != end * 4) {
            assert(!(pfifo_reg_r(&d, NV_PFIFO_CACHE1_STATUS) &
                     NV_PFIFO_CACHE1_STATUS_LOW_MARK));
        }
        deaf = false;
        pfifo_run_pusher(&d);
        model(end * 4);
        same();
        assert(p.get == end * 4);
        assert(pfifo_reg_r(&d, NV_PFIFO_CACHE1_STATUS) &
               NV_PFIFO_CACHE1_STATUS_LOW_MARK);
        total += n_calls[0];
    }
    assert(stalls > 100 && halves > 100);
    /* a thousand methods of one parameter each */
    memset(&d, 0, sizeof(d));
    memset(&p, 0, sizeof(p));
    n_calls[0] = n_calls[1] = 0;
    for (plain = 0; plain < 1000; plain++) {
        ring[plain * 2] = 1 << 18 | (plain ? 0x300 : 0);
    }
    pfifo_reg_w(&d, NV_PFIFO_CACHE1_PUSH0, NV_PFIFO_CACHE1_PUSH0_ACCESS);
    pfifo_reg_w(&d, NV_PFIFO_CACHE1_PULL0, NV_PFIFO_CACHE1_PULL0_ACCESS);
    pfifo_reg_w(&d, NV_PFIFO_CACHE1_DMA_PUSH,
                NV_PFIFO_CACHE1_DMA_PUSH_ACCESS);
    pfifo_reg_w(&d, NV_PFIFO_CACHE1_PUSH1, NV_PFIFO_CACHE1_PUSH1_MODE);
    pfifo_reg_w(&d, NV_PFIFO_MODE, 1);
    pfifo_reg_w(&d, NV_PFIFO_CACHE1_DMA_PUT, plain * 8);
    d.pfifo.lock = 1;
    looks = 0;
    pfifo_run_pusher(&d);
    model(plain * 8);
    same();
    /* (one more finds the buffer empty) */
    assert(n_calls[0] == plain && looks <= plain + 1);
    printf("PASS %u methods of %u command buffers as a plain reading has "
           "them, %u stopped halfway, %u cut in a command\n", total, round,
           stalls, halves);
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='pfifo-pusher-') as tmp:
    src, exe = Path(tmp) / 't.c', Path(tmp) / 't.exe'

    def run(text):
        src.write_text(text)
        subprocess.run([cc, '-O2', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-sign-compare',
                        '-fsanitize=undefined',
                        '-fsanitize-undefined-trap-on-error', '-I' + str(root),
                        '-o', str(exe), str(src)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True,
                              timeout=120)

    good = run(code)
    assert good.returncode == 0, good.stderr
    print(good.stdout, end='')
    for name, old, new in (
            ('increasing taken for not', 'word >> 30 ?', '!(word >> 30) ?'),
            ('the count left as it was',
             'method_count - MIN(method_count, num_words_processed)',
             'method_count - 1'),
            ('a parameter not written yet taken', 'num_words_available > 1',
             'num_words_available'),
            ('the guest not told of the command', """parameters are there too.""",
             """parameters are there too. */ if (0) /*"""),
            ('a pass for each word', 'goto parameter;',
             'pfifo_pusher_at(d, dma_get_v - 4);\n'
             'if (d) { continue; } goto parameter;')):
        assert code.count(old) == 1, name
        assert run(code.replace(old, new)).returncode, name
        print('Rejected:', name)
