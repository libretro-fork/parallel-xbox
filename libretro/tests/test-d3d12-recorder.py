#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Direct3D 12: the draw thread calls no method of a command list or the
queue: it writes the commands into a ring that another thread makes the lists
of. They come out as they went in, over the ring's end and with a draw thread
that waits for room, no draw goes before its pipeline state is there, and
without the thread it is the same. Run under the thread sanitizer."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
back = (root / 'hw/xbox/nv2a/pgraph/d3d12/back.c').read_text()


def function(start):
    found = re.search(r'^' + re.escape(start) + r'[^;{]*\n\{.*?^\}', back,
                      re.M | re.S)
    return found.group() if found else ''


marks = [m.start() for m in re.finditer(r'^/\* --- ', back, re.M)]
mine = next((m for m in marks if back[m:].startswith('/* --- The recorder')),
            None)
if mine is None:
    print('FAIL: Direct3D 12 command lists are made by the draw thread')
    sys.exit(1)
end = next(m for m in marks if m > mine)
others = back[:mine] + back[end:]
# (making one, and letting go of it at the end, is no part of a draw)
calls = set(re.findall(r'\b(ID3D12GraphicsCommandList_\w+|'
                       r'ID3D12CommandQueue_\w+)\(', others))
calls -= {'ID3D12GraphicsCommandList_Close',
          'ID3D12CommandQueue_GetTimestampFrequency'}
if calls:
    print('FAIL: the draw thread calls', ', '.join(sorted(calls)))
    sys.exit(1)

code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <retro_atomic.h>
#include <rthreads/rthreads.h>
#include <rthreads/retro_eventcount.h>
#define X12_RING 4096u
#define X12_RING_ROOM 512
#define X12_RING_TELL 200
#define X12_LATES 16
#define MIN(a, b) ((a) < (b) ? (a) : (b))
typedef uint64_t UINT64;
typedef uint8_t UINT8;
typedef int UINT_;
typedef struct { uint64_t ptr; } D3D12_CPU_DESCRIPTOR_HANDLE,
                                 D3D12_GPU_DESCRIPTOR_HANDLE;
typedef struct { uint32_t w[8]; } D3D12_RESOURCE_BARRIER;
typedef struct { uint64_t w[6]; } D3D12_TEXTURE_COPY_LOCATION;
typedef struct { uint32_t w[4]; } D3D12_RECT, D3D12_INDEX_BUFFER_VIEW;
typedef struct { uint32_t w[6]; } D3D12_VIEWPORT;
typedef struct { uint64_t at; uint32_t size, stride; }
    D3D12_VERTEX_BUFFER_VIEW;
typedef int D3D12_CLEAR_FLAGS;
typedef struct ID3D12Resource ID3D12Resource;
typedef struct ID3D12PipelineState ID3D12PipelineState;
typedef struct ID3D12CommandList ID3D12CommandList;
typedef struct ID3D12GraphicsCommandList { int n; } ID3D12GraphicsCommandList;
typedef struct { ID3D12PipelineState *pso; unsigned count; } X12Late;
typedef struct X12 {
    X12Late late[X12_LATES];
    unsigned late_w, late_ok;
    retro_atomic_int_t late_ready, late_done, rec_in, rec_out, rec_quit;
    uint32_t *ring;
    unsigned cw, cw_told, cw_done;
    void (*final)(void *);
    retro_eventcount_t rec_ec;
    sthread_t *rec_thread;
    struct { ID3D12GraphicsCommandList *l; unsigned fence; } list[1];
    unsigned cur_list;
    bool list_open;
    int queue, fence, qheap, theap, qread, tread;
} X12;
/* the methods: what a list is given, checked against what was written */
static unsigned seen, wrong, lists, closed, arrays;
static void check_draw(unsigned n, unsigned vb)
{
    wrong += n != seen || (vb && arrays != n % 17);
    seen++;
}
static void check_arrays(const D3D12_VERTEX_BUFFER_VIEW *v, unsigned n)
{
    unsigned i;

    arrays = n;
    for (i = 0; i < n; i++) {
        wrong += v[i].at != ((uint64_t)seen << 32 | i) || v[i].size != seen;
    }
}
#define NOTHING(c) ((void)(c))
#define ID3D12GraphicsCommandList_Close(c) NOTHING(c)
#define ID3D12CommandQueue_ExecuteCommandLists(q, n, l) ((void)(l), lists++)
#define ID3D12CommandQueue_Signal(q, f, v) \
    (wrong += (v) != closed + 1, closed = (v))
#define ID3D12GraphicsCommandList_ResourceBarrier(c, n, b) NOTHING(b)
#define ID3D12GraphicsCommandList_BeginQuery(c, h, t, i) NOTHING(c)
#define ID3D12GraphicsCommandList_EndQuery(c, h, t, i) NOTHING(c)
#define ID3D12GraphicsCommandList_ResolveQueryData(c, ...) NOTHING(c)
#define ID3D12GraphicsCommandList_CopyTextureRegion(c, ...) NOTHING(c)
#define ID3D12GraphicsCommandList_CopyResource(c, a, b) NOTHING(a)
#define ID3D12GraphicsCommandList_ClearRenderTargetView(c, ...) NOTHING(c)
#define ID3D12GraphicsCommandList_ClearDepthStencilView(c, ...) NOTHING(c)
#define ID3D12GraphicsCommandList_SetPipelineState(c, p) NOTHING(p)
#define ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(c, ...) \
    NOTHING(c)
#define ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(c, s, h) \
    NOTHING(h)
#define ID3D12GraphicsCommandList_RSSetViewports(c, n, v) NOTHING(v)
#define ID3D12GraphicsCommandList_RSSetScissorRects(c, n, v) NOTHING(v)
#define ID3D12GraphicsCommandList_OMSetBlendFactor(c, f) NOTHING(f)
#define ID3D12GraphicsCommandList_OMSetStencilRef(c, f) NOTHING(f)
#define ID3D12GraphicsCommandList_IASetPrimitiveTopology(c, t) NOTHING(c)
#define ID3D12GraphicsCommandList_IASetVertexBuffers(c, at, n, v) \
    check_arrays(v, n)
#define ID3D12GraphicsCommandList_IASetIndexBuffer(c, v) NOTHING(v)
#define ID3D12GraphicsCommandList_DrawInstanced(c, n, i, s, si) \
    check_draw(n, 1)
#define ID3D12GraphicsCommandList_DrawIndexedInstanced(c, n, i, s, b, si) \
    check_draw(n, 1)
static ID3D12GraphicsCommandList *rec_open(X12 *x)
{ x->list_open = true; return x->list[0].l; }
/* TYPES */
static void rec_targets(ID3D12GraphicsCommandList *c, const X12Targets *t)
{ (void)c; (void)t; }
static void rec_late(X12 *x, ID3D12GraphicsCommandList *c, const X12Late *l)
{ (void)x; (void)c; wrong += (uintptr_t)l->pso != l->count + 1;
  check_draw(l->count, 0); }
static int64_t cost_now(void) { return 0; }
static void pgraph_d3d11_cost(int kind, int64_t from)
{ (void)kind; (void)from; }
enum { COST_GPU, W_RECORDER, W_SITES };
static unsigned st_waits[W_SITES];
static retro_atomic_int_t st_recorder;
static retro_eventcount_t pso_made;
static bool rec_run(X12 *x);
static void rec_wait(X12 *x, unsigned upto);
/* the workers' states come */
static void land(X12 *x)
{
    while (x->late_ok != x->late_w) {
        X12Late *l = &x->late[x->late_ok++ % X12_LATES];

        l->pso = (ID3D12PipelineState *)(uintptr_t)(l->count + 1);
    }
    retro_atomic_store_release_int(&x->late_ready, (int)x->late_ok);
    if (x->rec_thread) {
        retro_eventcount_notify(&x->rec_ec);
    } else {
        rec_run(x);
    }
}
static void late_finish(X12 *x) { land(x); }
/* PRODUCTION */
int main(void)
{
    static X12 x;
    static ID3D12GraphicsCommandList list;
    const unsigned draws = 200000;
    unsigned n, i, fence = 0;
    int mode;

    if (!retro_eventcount_init(&pso_made)) {
        return 1;
    }
    for (mode = 0; mode < 2; mode++) {
        memset(&x, 0, sizeof(x));
        seen = wrong = lists = closed = fence = 0;
        x.list[0].l = &list;
        x.ring = malloc((X12_RING + 256) * sizeof(*x.ring));
        memset(x.ring + X12_RING, 0x5a, 256 * sizeof(*x.ring));
        /* from close to where the counts come round */
        x.cw = x.cw_told = x.cw_done = 0u - 40000 / X12_RING * X12_RING;
        retro_atomic_store_relaxed_int(&x.rec_in, (int)x.cw);
        retro_atomic_store_relaxed_int(&x.rec_out, (int)x.cw);
        if (mode && (!retro_eventcount_init(&x.rec_ec) ||
                     !(x.rec_thread = sthread_create(rec_thread, &x)))) {
            return 1;
        }
        record(&x);
        put(&x, R_OPEN, NULL, 0);
        for (n = 0; n < draws; n++) {
            D3D12_VERTEX_BUFFER_VIEW v[16];

            record(&x);
            if (n % 97 == 96) {
                X12Late *l;

                if (x.late_w - (unsigned)retro_atomic_load_acquire_int(
                                   &x.late_done) == X12_LATES) {
                    land(&x);
                    rec_tell(&x);
                    rec_wait(&x, x.cw);
                }
                l = &x.late[x.late_w % X12_LATES];
                l->pso = NULL;
                l->count = n;
                put(&x, R_LATE, &x.late_w, sizeof(x.late_w));
                x.late_w++;
            } else {
                X12DrawArgs d = { n, 1, 2, 3, 4 };

                for (i = 0; i < n % 17; i++) {
                    v[i].at = (uint64_t)n << 32 | i;
                    v[i].size = n;
                    v[i].stride = 0;
                }
                put(&x, R_VB, v, n % 17 * sizeof(v[0]));
                put(&x, n & 1 ? R_DRAW : R_DRAW_INDEXED, &d, sizeof(d));
            }
            if (n % 500 == 499) {
                fence++;
                put(&x, R_CLOSE, &fence, sizeof(fence));
                rec_tell(&x);
                put(&x, R_OPEN, NULL, 0);
            }
            if (n % 1301 == 0) {
                land(&x);
            }
        }
        land(&x);
        rec_tell(&x);
        rec_wait(&x, x.cw);
        if (x.rec_thread) {
            retro_atomic_store_release_int(&x.rec_quit, 1);
            retro_eventcount_notify(&x.rec_ec);
            sthread_join(x.rec_thread);
            retro_eventcount_free(&x.rec_ec);
        }
        for (i = 0; i < 256; i++) { /* nothing goes past its end */
            wrong += x.ring[X12_RING + i] != 0x5a5a5a5au;
        }
        free(x.ring);
        if (seen != draws || wrong || closed != fence || lists != fence) {
            printf("FAIL: %u of %u draws, %u wrong, %u of %u lists\n", seen,
                   draws, wrong, lists, fence);
            return 1;
        }
    }
    puts("PASS: commands come out of the recorder as they went in");
    return 0;
}
'''
kinds = back.index('enum {\n    R_WRAP')
types = back[kinds:back.index('static bool rec_run(X12 *x);', kinds)]
production = '\n'.join(function(s) for s in (
    'static void rec_tell(', 'static void put(', 'static void record(',
    'static void rec_wait(', 'static bool rec_run(',
    'static void rec_thread('))
code = code.replace('/* TYPES */', types)
code = code.replace('/* PRODUCTION */', production)
common = root / 'libretro-common'
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O2', '-g', '-Wall', '-Werror',
                    '-Wno-tsan', '-Wno-unused-variable', '-D_GNU_SOURCE',
                    '-DHAVE_THREADS', '-fsanitize=thread',
                    '-I' + str(common / 'include'), str(c),
                    str(common / 'rthreads/rthreads.c'),
                    str(common / 'rthreads/retro_eventcount.c'),
                    '-o', str(exe), '-pthread'], check=True)
    sys.exit(subprocess.run([str(exe)], timeout=60).returncode)
