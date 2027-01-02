#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Direct3D renderers' vertices, indices, viewport and scissor at a draw:
a device that has what was last set on it reads the guest's vertices, and a
draw like the one before sets nothing. With D3D9 and Metal, whose vertex
numbers have the start of the draw in them, they go on from none.
Usage: test-d3d-arrays.py CHECKOUT [CC] [--faults]"""
from pathlib import Path
import re, subprocess, sys, tempfile

faults = '--faults' in sys.argv
args = [a for a in sys.argv[1:] if a != '--faults']
root = Path(args[0]).resolve()
cc = args[1] if len(args) > 1 else 'cc'
draw = (root / 'hw/xbox/nv2a/pgraph/d3d11/draw.c').read_text()
if 'bound_arrays' not in draw:
    print('FAIL: every draw binds all its arrays again')
    sys.exit(1)


def function(start):
    m = re.search(r'^' + re.escape(start) + r'\([^;{]*\)\n\{.*?^\}\n', draw,
                  re.M | re.S)
    assert m, start
    return m.group()


counted = draw[draw.index('/* Whether a draw may start anywhere'):]
counted = counted[:counted.index('#endif') + 7]
state = function('static void apply_state')
view = state[state.index('    vw = d3d_scale_size('):]
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#ifdef PGRAPH_D3D9
#define NUMBERED 1
#else
#define NUMBERED 0
#endif
#define VERTEX_BUFFER_BYTES (1u << 18)
#define INDEX_BUFFER_BYTES (1u << 14)
#define RAM (64u * 4096)
#define NV2A_VERTEXSHADER_ATTRIBUTES 16
typedef unsigned UINT;
typedef long LONG;
typedef int ID3D11Buffer, ID3D11Resource, ID3D11InputLayout, IUnknown;
typedef struct { float TopLeftX, TopLeftY, Width, Height, MinDepth, MaxDepth;
} D3D11_VIEWPORT;
typedef struct { LONG left, top, right, bottom; } D3D11_RECT;
typedef struct { void *pData; } D3D11_MAPPED_SUBRESOURCE;
typedef enum { D3D11_MAP_WRITE_NO_OVERWRITE, D3D11_MAP_WRITE_DISCARD
} D3D11_MAP;
enum { AF_NONE, AF_AS_IT_IS, AF_FLOAT4 };
enum { PRIM_TYPE_POINTS = 1, PRIM_TYPE_TRIANGLES = 5, POLY_MODE_FILL = 0 };
enum { NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S32K,
       NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_CMP };
typedef struct { unsigned format, count; } VertexAttribute;
typedef struct { struct { unsigned primitive_mode, polygon_front_mode; } geom;
} ShaderState;
typedef struct { struct { unsigned input_mask; } vsh; ShaderState state;
} D3D11ShaderBinding;
typedef struct {
    int *ctx;
    D3D11ShaderBinding *shader_binding;
    IUnknown *bound_blend, *bound_depth, *bound_raster;
    ID3D11InputLayout *bound_layout;
    bool targets_dirty;
    void *texture_srvs[4], *texture_samplers[4];
    unsigned scale8;
    D3D11_VIEWPORT bound_vp;
    D3D11_RECT bound_rc;
    bool bound_view, bound_indices;
    struct { unsigned stride, offset; bool has; }
        bound_arrays[NV2A_VERTEXSHADER_ATTRIBUTES];
    unsigned vertex_first;
    ID3D11Buffer *vertex_buffer, *index_buffer;
    unsigned vertex_at, index_at;
} PGRAPHD3D11State;
typedef struct { PGRAPHD3D11State *d3d11_renderer_state;
                 VertexAttribute vertex_attributes[16]; } PGRAPHState;
typedef struct { PGRAPHState pgraph; uint8_t *vram_ptr; int vram; } NV2AState;

/* the device */
static uint8_t vb[VERTEX_BUFFER_BYTES + 64], ib[INDEX_BUFFER_BYTES];
static int a_buffer, a_layout;
static struct { unsigned stride, offset; } at_slot[16];
static bool has_ib;
static D3D11_VIEWPORT at_vp;
static D3D11_RECT at_rc;
static unsigned sets, views, scissors, drawn, far;
#define FAILED(x) ((x) < 0)
static int map(void *b, D3D11_MAPPED_SUBRESOURCE *m)
{
    static int which;
    (void)which;
    m->pData = b == (void *)&a_buffer ? vb : ib;
    return 0;
}
#define ID3D11DeviceContext_Map(c, b, z, how, f, m) ((void)(how), map(b, m))
#define ID3D11DeviceContext_Unmap(c, b, z) ((void)0)
#define ID3D11DeviceContext_IASetVertexBuffers(c, i, n, b, s, o) \
    (at_slot[i].stride = *(s), at_slot[i].offset = *(o), sets++)
#define ID3D11DeviceContext_IASetIndexBuffer(c, b, f, o) \
    (has_ib = true, sets++)
#define ID3D11DeviceContext_IASetInputLayout(c, l) ((void)(l))
#define ID3D11DeviceContext_RSSetViewports(c, n, v) (at_vp = *(v), views++)
#define ID3D11DeviceContext_RSSetScissorRects(c, n, v) \
    (at_rc = *(v), scissors++)
#define ID3D11DeviceContext_Draw(c, n, s) fetch(n, s, false, 0)
#define ID3D11DeviceContext_DrawIndexed(c, n, s, b) fetch(n, s, true, b)
#define ID3D11DeviceContext_DrawInstanced(c, v, n, s, i) fetch(n, i, false, 0)
static void fetch(unsigned count, unsigned start, bool indexed, int base);
static size_t memory_region_size(int m) { (void)m; return RAM; }
static int16_t lduw_le_p(const void *p)
{ int16_t v; memcpy(&v, p, 2); return v; }
static inline uint32_t ldl_le_p(const void *p)
{ uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t rnd(void)
{
    static uint32_t s = 1;

    s ^= s << 13;
    s ^= s >> 17;
    return s ^= s << 5;
}
static ID3D11InputLayout *layout_for(PGRAPHD3D11State *r,
                                     D3D11ShaderBinding *b, unsigned *f)
{ (void)r; (void)b; (void)f; return &a_layout; }
static unsigned convert_primitive(PGRAPHD3D11State *r, unsigned m, bool f,
                                  const uint32_t *s, unsigned a, unsigned n,
                                  uint32_t **o)
{ (void)r; (void)m; (void)f; (void)s; (void)a; (void)n; (void)o; return 0; }
typedef struct AttrSource {
    const uint8_t *data;
    unsigned stride, format;
    bool array;
} AttrSource;
''' + counted + ''.join(function('static ' + n) for n in (
    'void invalidate_bindings', 'void *vertex_alloc', 'void vertex_room',
    'void vertex_done', 'bool index_upload', 'void attr_to_float4',
    'void vertices_copy', 'bool vertices_put', 'bool bind_arrays',
    'void draw_range')) + r'''
static unsigned d3d_scale(unsigned s, unsigned v) { return v * s / 256; }
static unsigned d3d_scale_size(unsigned s, unsigned v) { return v * s / 256; }
static void pgraph_apply_anti_aliasing_factor(PGRAPHState *pg, unsigned *w,
                                              unsigned *h)
{ (void)pg; (void)w; (void)h; }
static void view(PGRAPHState *pg, unsigned vw, unsigned vh, unsigned xmin,
                 unsigned ymin, unsigned sw, unsigned sh)
{
    PGRAPHD3D11State *r = pg->d3d11_renderer_state;
    D3D11_VIEWPORT vp;
    D3D11_RECT rc;

''' + view + r'''
/* the draw as the guest asked for it */
static NV2AState d;
static PGRAPHD3D11State r;
static D3D11ShaderBinding b;
static AttrSource src[16];
static uint8_t ram[RAM];
static uint32_t indices[256];
static unsigned first, min_index, wrong, beyond;
static const uint32_t *used;

static void fetch(unsigned count, unsigned start, bool indexed, int base)
{
    unsigned k, i;

    for (k = 0; k < count; k++) {
        uint32_t asked = (used ? used[drawn] : first + drawn) - min_index;
        uint32_t v = start + k;

        if (indexed) {
            memcpy(&v, ib + v * 4, 4);
            v += (unsigned)base;
            wrong += !has_ib;
        }
        drawn++;
        /* what a shader of D3D9 or Metal has for the vertex's number */
        beyond += NUMBERED && v != asked;
        for (i = 0; i < 16; i++) {
            uint8_t want[16];
            size_t at = at_slot[i].offset + (size_t)v * at_slot[i].stride;
            unsigned size = src[i].format == AF_FLOAT4 ? 16 : 4;

            if (!src[i].array || !(b.vsh.input_mask & 1u << i)) {
                continue;
            }
            vertices_copy(want, src[i].data + (size_t)asked * src[i].stride,
                          size == 16 ? src[i].stride : 4,
                          size == 16 ? &d.pgraph.vertex_attributes[i] : NULL,
                          src[i].stride);
            if (at + size > VERTEX_BUFFER_BYTES ||
                memcmp(vb + at, want, size)) {
                wrong++;
            }
        }
    }
}

/* all in one piece, whole words, nothing converted */
static bool plain;

static void sources(unsigned vertices)
{
    /* one piece with all in it, as nearly all are, or several */
    unsigned pieces = rnd() % 8 ? 1 : 1 + rnd() % 3, i, p;

    memset(src, 0, sizeof(src));
    b.vsh.input_mask = 0;
    plain = pieces == 1;
    for (p = i = 0; p < pieces; p++) {
        unsigned stride = rnd() % 16 ? (1 + rnd() % 12) * 4 : 5 + rnd() % 20;
        const uint8_t *at = ram + rnd() % (RAM - (vertices + 1) * 64);
        unsigned n = 1 + rnd() % 4, lead = 16;

        plain &= !(stride & 3);
        for (; n && i < 16; n--, i += 1 + rnd() % 2) {
            src[i].data = at + rnd() % stride / 4 * 4;
            src[i].stride = stride;
            src[i].array = true;
            src[i].format = rnd() % 32 ? AF_AS_IT_IS : AF_FLOAT4;
            plain &= src[i].format != AF_FLOAT4;
            d.pgraph.vertex_attributes[i].count = 1 + rnd() % 2;
            d.pgraph.vertex_attributes[i].format =
                NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1;
            if (rnd() % 8) {
                b.vsh.input_mask |= 1u << i;
                /* (one before the first is copied for itself) */
                lead = lead == 16 ? i : lead;
                plain &= src[i].data >= src[lead].data;
            }
        }
    }
}

#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); return 1; } } while (0)
int main(void)
{
    unsigned n, i, same_sets = 0, same = 0;
    unsigned vw = 640, vh = 480, x = 0;

    for (i = 0; i < RAM; i++) {
        ram[i] = (uint8_t)rnd();
    }
    d.vram_ptr = ram;
    d.pgraph.d3d11_renderer_state = &r;
    r.shader_binding = &b;
    r.scale8 = 512;
    r.vertex_buffer = r.index_buffer = &a_buffer;
    r.index_buffer = &a_layout;
    r.vertex_at = VERTEX_BUFFER_BYTES;
    for (n = 0; n < 200000; n++) {
        unsigned vertices = 1 + rnd() % 60, count, ranges = 1;
        bool like = n && rnd() % 2, points = rnd() % 16 == 0, view_same;
        unsigned before;

        if (like) {
            /* others of a model's: the same layout, elsewhere */
            unsigned by = rnd() % 4096;

            for (i = 0; i < 16; i++) {
                if (src[i].array) {
                    if (src[i].data + by + 128 * 64 < ram + RAM) {
                        src[i].data += by;
                    } else {
                        like = false;
                    }
                }
            }
            if (!like) {
                sources(vertices);
            }
        } else {
            sources(vertices);
        }
        b.state.geom.primitive_mode = points ? PRIM_TYPE_POINTS
                                             : PRIM_TYPE_TRIANGLES;
        min_index = rnd() % 5000;
        used = rnd() % 3 ? indices : NULL;
        count = 1 + rnd() % (used ? 256 : vertices);
        for (i = 0; i < count; i++) {
            indices[i] = min_index + rnd() % vertices;
        }
        before = sets;
        CHECK(bind_arrays(&d, src, vertices), "draw %u: no room", n);
        far += r.vertex_first > 0;
        if (!used && count > 3 && rnd() % 2) {
            ranges = 2;
        }
        for (i = 0; i < ranges; i++) {
            unsigned part = i + 1 == ranges ? count - count / 3 * i
                                            : count / 3;

            first = min_index + count / 3 * i;
            drawn = 0;
            draw_range(&d, used, used ? 0 : first, part, -(int)min_index);
            CHECK(drawn == part, "draw %u: %u of %u vertices", n, drawn, part);
        }
        CHECK(!wrong, "draw %u reads other vertices", n);
        CHECK(!beyond, "draw %u: a vertex has another number", n);
        if (like && plain && n && VERTICES_COUNTED) {
            same++;
            same_sets += sets - before;
        }

        /* the view */
        view_same = r.bound_view && rnd() % 4;
        if (!view_same) {
            switch (rnd() % 4) {
            case 0: vw = 320 << rnd() % 2; break;
            case 1: vh = 240 << rnd() % 2; break;
            case 2: x = rnd() % 64; break;
            default:
                /* a pass of the renderer's own */
                memset(&at_vp, 0x55, sizeof(at_vp));
                memset(&at_rc, 0x55, sizeof(at_rc));
                invalidate_bindings(&r);
                r.shader_binding = &b;
            }
        }
        before = views + scissors;
        view(&d.pgraph, vw, vh, x, 2, 100, 50);
        CHECK(at_vp.Width == vw * 2 && at_vp.Height == vh * 2 &&
                  at_vp.TopLeftX == 0 && at_vp.MaxDepth == 1,
              "draw %u: another viewport", n);
        CHECK(at_rc.left == x * 2 && at_rc.top == 4 &&
                  at_rc.right == (x + 100) * 2 && at_rc.bottom == 104,
              "draw %u: another scissor", n);
        CHECK(!view_same || views + scissors == before,
              "draw %u: the same view is set again", n);
    }
    CHECK(!VERTICES_COUNTED || far > n / 2, "no draw starts inside: %u", far);
    CHECK(same_sets <= 1, "%u calls for %u draws like the one before",
          same_sets, same);
    printf("PASS: %u draws read their vertices, %u like the one before in %u calls\n",
           n, same, same_sets);
    return 0;
}
'''


def run(text, define):
    with tempfile.TemporaryDirectory(prefix='d3d-arrays-') as work:
        c, exe = Path(work) / 't.c', Path(work) / 't'
        c.write_text(text)
        subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Werror',
                        '-Wno-unused-function', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', *define,
                        str(c), '-o', str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True,
                              timeout=300)


for define in ([], ['-DPGRAPH_D3D9']):
    done = run(code, define)
    print(done.stdout + done.stderr, end='')
    if done.returncode:
        sys.exit(1)
if faults:
    for name, define, old, new in (
            ('the draw starts at the front', [],
             'base_vertex += (int)r->vertex_first;', ''),
            ('bound as it lies', [], 'offsets[i] -= first * strides[i];', ''),
            ('several pieces as one', [], 'n_copies + n_apart == 1', 'true'),
            ('another stride is no change', [],
             'r->bound_arrays[i].stride == strides[i] &&', ''),
            ('not one vertex after another', [], '? 16 : stride,', '? 16 : 16,'),
            ('numbers with the start in them', ['-DPGRAPH_D3D9'],
             '#define VERTICES_COUNTED 0',
             '#define VERTICES_COUNTED 1'),
            ('a pass keeps its view', [], 'r->bound_view = false;', ''),
            ('the viewport stands for both', [],
             'memcmp(&rc, &r->bound_rc, sizeof(rc))', 'false')):
        assert code.count(old) == 1, (name, code.count(old))
        done = run(code.replace(old, new), define)
        assert done.returncode, (name, done.stdout)
        print('fault noticed:', name, '-',
              (done.stdout or done.stderr).strip().splitlines()[0][:80])
