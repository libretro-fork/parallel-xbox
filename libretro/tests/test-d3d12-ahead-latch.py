#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Direct3D 12: draws made ahead of a flip read their vertices as the guest has
them at the flip, whatever it wrote after a draw, converted or not, and one
copy does for draws that read the same. The GPU is given nothing before that,
unless something needs it, and what it was given is not written again."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
pgraph = root / 'hw/xbox/nv2a/pgraph'
draw = (pgraph / 'd3d11/draw.c').read_text()
back = (pgraph / 'd3d12/back.c').read_text()


def function(source, start):
    m = re.search(r'^' + re.escape(start) + r'\([^;{]*\)\n\{.*?^\}\n', source,
                  re.M | re.S)
    if not m:
        print('FAIL: no', start)
        sys.exit(1)
    return m.group()


mine = 'static void vertices_copy('
if mine not in draw:
    print('FAIL: Direct3D 12 waits for a flip as the GPU does')
    sys.exit(1)
ahead = draw[draw.index(mine):draw.index('/* The arrays of the draw into')]
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PGRAPH_D3D12
#define VERTICES_COUNTED 1
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define VERTEX_BUFFER_BYTES (1u << 20)
#define PAGES 64
#define RAM (64u * 4096)
enum { NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S32K };
typedef struct { unsigned format, count; } VertexAttribute;
typedef struct X12 {
    void (*final)(void *);
    void *final_arg;
    unsigned draws, late_ok, late_w, submitted;
    bool q_open;
} X12;
typedef struct {
    X12 *ctx;
    unsigned vertex_at, vertex_page, n_ahead;
    struct D3D12AheadCopy *ahead;
} PGRAPHD3D11State;
typedef struct {
    struct { PGRAPHD3D11State *d3d11_renderer_state; } pgraph;
    struct { struct { bool on; } ahead; } pfifo;
    uint8_t *vram_ptr;
    int vram;
} NV2AState;
static uint8_t ram[RAM], *pages[PAGES];
static unsigned st_early, hashed;
static X12 x12;
static size_t memory_region_size(int m) { (void)m; return RAM; }
static uint64_t xxh3_64(const void *p, size_t n, uint64_t h)
{
    const uint8_t *b = p;

    hashed++;
    h = 1469598103934665603ull;
    while (n--) {
        h = (h ^ *b++) * 1099511628211ull;
    }
    return h;
}
static int16_t lduw_le_p(const void *p)
{
    int16_t v;

    memcpy(&v, p, 2);
    return v;
}
static uint32_t rnd(void)
{
    static uint32_t s = 1;

    s ^= s << 13;
    s ^= s >> 17;
    return s ^= s << 5;
}
static unsigned completed(X12 *b) { return b->submitted; }
static void given(void);
static void submit(X12 *x);
void x12_give(void *xv);
void x12_hold(void *xv, void (*final)(void *), void *arg);
static void *vertex_alloc(PGRAPHD3D11State *r, size_t size, unsigned align,
                          unsigned *offset)
{
    r->vertex_at = (r->vertex_at + align - 1) / align * align;
    if (r->vertex_at + size > VERTEX_BUFFER_BYTES) {
        r->vertex_at = 0;
        r->vertex_page++;
    }
    *offset = r->vertex_at;
    r->vertex_at += (unsigned)size;
    return pages[r->vertex_page % PAGES] + *offset;
}
static void vertex_done(PGRAPHD3D11State *r) { (void)r; }
''' + function(draw, 'static void vertex_room') + \
    function(draw, 'static void attr_to_float4') + ahead + \
    function(back, 'static void submit').split('    st_submits++;')[0] \
    .replace('    unsigned i;\n\n', '') + \
    '''    x->draws = 0;
    x->submitted++;
    given();
}
''' + \
    ''.join(function(back, n) for n in [
        'static void submit_early', 'void x12_hold', 'void x12_give']) + r'''
/* the draws the GPU has not been given, and what those it was read */
static struct Read {
    const uint8_t *at, *from;
    unsigned bytes, stride;
    VertexAttribute attr;
    uint8_t want[4096];
} reads[12288];
static unsigned n_reads, n_given, shared, wrong, split;
static NV2AState d;
static PGRAPHD3D11State r;

static unsigned expect(const struct Read *q, uint8_t *out)
{
    vertices_copy(out, q->from, q->bytes, q->stride ? &q->attr : NULL,
                  q->stride);
    return q->stride ? q->bytes / q->stride * 16 : q->bytes;
}

static void given(void)
{
    for (; n_given < n_reads; n_given++) {
        struct Read *q = &reads[n_given];

        wrong += memcmp(q->at, q->want, expect(q, q->want)) != 0;
    }
}

/* a draw of one to three arrays, in one filling of the buffer */
static void draw_one(void)
{
    unsigned arrays = 1 + rnd() % 3, page = 0, i;

    vertex_room(&r, arrays * 4096);
    for (i = 0; i < arrays; i++) {
        struct Read *q = &reads[n_reads];
        unsigned stride = 4 << rnd() % 3, offset, before = r.vertex_at;

        q->from = ram + rnd() % 200 * 1024;
        q->bytes = (1 + rnd() % 60) * stride;
        q->stride = rnd() % 3 ? 0 : stride;
        q->attr.format = rnd() % 2
            ? NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1
            : NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D;
        q->attr.count = 1 + rnd() % 2;
        assert(vertices_put(&d, q->from, q->bytes,
                            q->stride ? &q->attr : NULL, stride, &offset));
        q->at = pages[r.vertex_page % PAGES] + offset;
        split += i && r.vertex_page != page;
        page = r.vertex_page;
        shared += r.vertex_at == before;
        n_reads++;
    }
    x12.draws++;
    submit_early(&x12, 1);
}

int main(void)
{
    unsigned frame, n, i, early = 0;

    for (i = 0; i < PAGES; i++) {
        pages[i] = malloc(VERTEX_BUFFER_BYTES);
    }
    for (i = 0; i < RAM; i++) {
        ram[i] = (uint8_t)rnd();
    }
    d.vram_ptr = ram;
    d.pgraph.d3d11_renderer_state = &r;
    r.ctx = &x12;
    r.ahead = calloc(D3D12_AHEAD_COPIES, sizeof(*r.ahead));
    for (frame = 0; frame < 2000; frame++) {
        unsigned was = x12.submitted;
        bool many = frame % 500 == 499; /* more than are noted */
        static uint8_t now[4096];

        n_reads = n_given = 0;
        d.pfifo.ahead.on = true;
        for (n = many ? 3500 : 1 + rnd() % 200; n; n--) {
            draw_one();
            for (i = rnd() % 4; i; i--) {
                ram[rnd() % RAM]++;
            }
        }
        early += many && x12.submitted > was;
        if (!many && x12.submitted != was) {
            puts("FAIL: the GPU is given draws whose vertices may change");
            return 1;
        }
        pgraph_d3d12_ahead_latch(&d);
        if (r.n_ahead || x12.final || x12.submitted == was || n_given != n_reads) {
            puts("FAIL: something is left for the next flip");
            return 1;
        }
        /* what the GPU has is not written again */
        d.pfifo.ahead.on = false;
        memset(ram, (int)frame, 4096);
        n = hashed;
        for (i = 0; i < 20; i++) {
            draw_one();
        }
        if (n != hashed) {
            puts("FAIL: draws after the flip pay for those ahead");
            return 1;
        }
        for (i = 0; i < n_reads; i++) {
            unsigned bytes = reads[i].stride ? reads[i].bytes /
                                 reads[i].stride * 16 : reads[i].bytes;

            memcpy(now, reads[i].at, bytes);
            wrong += memcmp(now, reads[i].want, bytes) != 0;
        }
    }
    if (split) {
        printf("FAIL: %u draws have arrays in two fillings of the buffer\n",
               split);
        return 1;
    }
    if (wrong || early != 4 || shared < 1000) {
        printf("FAIL: %u draws read what was there when they were made, "
               "%u of 4 full notes went early, %u copies shared\n", wrong,
               early, shared);
        return 1;
    }
    puts("PASS: Direct3D 12 draws ahead of a flip read the vertices as they "
         "are at the flip");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    src, exe = Path(tmp) / 't.c', Path(tmp) / 't'
    src.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Werror',
                    '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', str(src), '-o', str(exe)],
                   check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
