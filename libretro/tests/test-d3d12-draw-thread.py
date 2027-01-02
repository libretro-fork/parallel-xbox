#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Direct3D 12: a game on a slow GPU is held at its flips and never gets
further ahead (a full ring held it in the middle of a frame), states that draw
the same are one pipeline state, and shaders nothing stands in for get theirs
ahead for each cull mode and stencil test the game uses. A held flip has the
GPU wake the thread, and targets are made with the value they are cleared to,
without which a driver has no fast clear."""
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
#define PGRAPH_KEEPS_DRAWS
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); return 1; } } while (0)
enum { D3D12_LOGIC_OP_NOOP = 4, D3D12_BLEND_ZERO = 1, D3D12_BLEND_ONE = 2,
       D3D12_BLEND_OP_ADD = 1, D3D12_COMPARISON_FUNC_ALWAYS = 8,
       D3D12_STENCIL_OP_KEEP = 1 };
/* AHEAD */
typedef struct X12 { unsigned flip_fence[X12_FLIPS_AHEAD + 1], flips;
                     unsigned submitted; int64_t flip_at; } X12;
typedef struct { X12 *ctx; bool motion, motion_flipped; } PGRAPHD3D11State;
static void pgraph_d3d11_motion_frame(PGRAPHD3D11State *r) { (void)r; }
typedef struct { struct { PGRAPHD3D11State *d3d11_renderer_state;
                          bool host_flip_pending; } pgraph; } NV2AState;
static unsigned gpu;
static unsigned completed(X12 *x) { (void)x; return gpu; }
static void ahead_step(X12 *x) { (void)x; }
static void x12_give(X12 *x) { (void)x; }
static int x12_behind(X12 *x) { (void)x; return 0; }
static void times_read(X12 *x) { (void)x; }
static unsigned armed;
static struct { int64_t held_at; uint64_t held; } frame;
static int64_t cost_now(void) { return 1; }
static void frame_flip(bool held) { (void)held; }
static void x12_flip_hold(X12 *x) { (void)x; armed++; }
/* a frame is three submits */
static void pgraph_d3d11_present(NV2AState *d)
{ d->pgraph.d3d11_renderer_state->ctx->submitted += 3; }
/* PRODUCTION */
/* RECIPE */
int main(void)
{
    /* from close to the wrap of the fence's value */
    X12 x = { .submitted = 0xffffff00u };
    PGRAPHD3D11State r = { .ctx = &x };
    NV2AState d = { { &r, false } };
    unsigned frame, polls = 0, held = 0, worst = 0;

    gpu = x.submitted;
    for (frame = 0; frame < 1000; frame++) {
        armed = 0;
        pgraph_d3d11_flip_stall(&d);
        CHECK(!d.pgraph.host_flip_pending || armed,
              "nothing wakes the thread when the GPU is done with a flip");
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

case = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); return 1; } } while (0)
/* DEFINES */
typedef int retro_atomic_int_t;
#define retro_atomic_load_relaxed_int(p) (*(p))
#define retro_atomic_store_relaxed_int(p, v) (*(p) = (v))
#define retro_atomic_store_release_int(p, v) (*(p) = (v))
typedef struct ID3D12PipelineState ID3D12PipelineState;
#define ID3D12PipelineState_AddRef(p) ((void)(p))
/* any good hash does */
static uint64_t xxh3_64(const uint8_t *p, size_t n, uint64_t h)
{
    for (h = 14695981039346656037ull; n--; p++) {
        h = (h ^ *p) * 1099511628211ull;
    }
    return h ^ h >> 29;
}
typedef struct X12Shader { uint64_t hash; } X12Shader;
/* TYPES */
typedef struct X12 {
    X12Seeded *seeded;
    retro_atomic_int_t n_seeded;
    X12Set *set;
    unsigned n_set, set_at, looked;
    uint64_t *seeded_id, *recipe_id;
    uint64_t *known;
    uint32_t cull[X12_CULLS], stencil[X12_STENCILS][11];
    unsigned n_cull, n_stencil;
    X12Recipe *recipes;
    ID3D12PipelineState **recipe_pso;
    unsigned n_recipes;
    unsigned flips, case_flip;
    int64_t flip_at;
} X12;
static uint64_t now = 1000; /* the game loads: no flip since 0 */
static int64_t cost_now(void) { return (int64_t)now * 1000; }
typedef struct X12PsoJob { X12Seeded *into; } X12PsoJob;
static unsigned st_case, st_sets, busy, file_first;
static X12PsoJob the_job;
static unsigned pso_land(X12 *x) { (void)x; return busy; }
static X12PsoJob *pso_job(X12 *x, X12Shader *v, X12Shader *g, X12Shader *p)
{ (void)x; (void)v; (void)g; (void)p; return busy ? NULL : &the_job; }
static void pso_send(X12PsoJob *job, bool ahead)
{ file_first += ahead && !st_case && !job->into->in_case; busy = 1; }
static bool pso_idle(void) { return !busy; }
static void x12_addref(void *o) { (void)o; }
/* PRODUCTION */
static bool has(const X12 *x, uint64_t ps, uint32_t cull, uint32_t stencil)
{
    int i;

    for (i = 0; i < x->n_seeded; i++) {
        const X12Recipe *r = &x->seeded[i].r;

        if (r->vs == 1 && r->ps == ps && r->raster[1] == cull &&
            r->depth[3] == stencil) {
            return true;
        }
    }
    return false;
}
int main(void)
{
    static X12 x;
    X12Shader vs = { 1 }, sibling = { 100 };
    X12Recipe r;
    unsigned flips, made;
    int i, k;

    x.seeded = calloc(X12_RECIPES, sizeof(*x.seeded));
    x.recipes = calloc(X12_RECIPES, sizeof(*x.recipes));
    x.recipe_pso = calloc(X12_RECIPES, sizeof(*x.recipe_pso));
    x.known = calloc(X12_KNOWN, sizeof(*x.known));
    x.set = calloc(X12_SETS, sizeof(*x.set));
    x.seeded_id = calloc(X12_RECIPES, sizeof(*x.seeded_id));
    x.recipe_id = calloc(X12_RECIPES, sizeof(*x.recipe_id));
    /* the vertex stage drawn one way, and what else the game uses drawn
     * with others */
    memset(&r, 0, sizeof(r));
    r.vs = 1; r.ps = 2; r.ds = 45; r.depth[0] = r.depth[1] = 1;
    r.raster[1] = 3;
    recipe_note(&x, &r, (void *)&x);
    r.vs = 9; r.raster[1] = 1; r.depth[3] = 1; r.depth[4] = 255;
    recipe_note(&x, &r, (void *)&x);
    /* one of the game's file, for the sibling */
    r.vs = 1; r.ps = 100; r.raster[1] = 1; r.depth[3] = 0; r.depth[4] = 0;
    x.seeded[0].r = r;
    x.seeded_id[0] = shaders_id(1, 0, 100);
    recipe_known(&x, &r);
    x.n_seeded = 1;
    r.vs = 9; r.ps = 2; r.depth[3] = 1; r.depth[4] = 255;
    x12_shaders(&x, &vs, NULL, &sibling, 1);
    x12_shaders(&x, &vs, NULL, &sibling, 1);
    CHECK(x.n_set == 1, "a shader set was taken twice");
    busy = 1; /* a draw waits for the worker */
    ahead_step(&x);
    CHECK(x.n_seeded == 1 && !x.seeded[0].state, "made in case while the worker had work");
    busy = 0;
    for (flips = 0; flips < 2000; flips++) {
        int had = x.n_seeded;

        ahead_step(&x);
        CHECK(x.n_seeded - had <= 1, "more than one at a flip");
        busy = 0;
    }
    CHECK(file_first == 1 && x.seeded[0].state == SEEDED_CLAIMED,
          "the file's was not the first");
    for (i = 1; i <= 3; i += 2) {
        for (k = 0; k < 2; k++) {
            CHECK(has(&x, 100, i, k), "cull %d stencil %d not made", i, k);
        }
    }
    for (i = 0; i < x.n_seeded; i++) {
        CHECK((x.seeded[i].in_case || !i) && x.seeded[i].r.vs == 1, "of no use");
        for (k = 0; k < i; k++) {
            CHECK(memcmp(&x.seeded[i].r, &x.seeded[k].r, sizeof(r)),
                  "one made twice");
        }
    }
    /* a cull mode first used later is made for what there was */
    made = (unsigned)x.n_seeded;
    r.raster[1] = 2;
    recipe_note(&x, &r, (void *)&x);
    /* while the game plays, next to none: each takes a compiler's time and
     * most are never drawn with */
    for (flips = 0; flips < 60; flips++) {
        x.flips++;
        x.flip_at = (int64_t)(now += 16) * 1000;
        ahead_step(&x);
        busy = 0;
    }
    CHECK((unsigned)x.n_seeded - made <= 1,
          "%u made in case at 60 flips of a game that plays",
          (unsigned)x.n_seeded - made);
    for (flips = 0; flips < 2000; flips++) {
        now += 1000;
        ahead_step(&x);
        busy = 0;
    }
    CHECK((unsigned)x.n_seeded > made && has(&x, 100, 2, 0) &&
          has(&x, 100, 2, 1), "a new cull mode was not");
    printf("PASS: %d made in case, none twice\n", x.n_seeded - 1);
    return 0;
}
'''
names = ('static void case_again(', 'static bool recipe_known(',
         'static void case_values(', 'static void recipe_note(',
         'void x12_shaders(', 'static bool seeded_step(',
         'static bool case_make(', 'static bool case_from(',
         'static bool case_step(', 'static void ahead_step(')
bodies = [function(back, name) for name in names]
# (sources before it was held back while a game plays have none)
bodies.insert(-1, function(back, 'static bool case_due('))
if not all(function(back, name) for name in names):
    print('FAIL: shaders nothing stands in for get no pipeline states ahead')
    case = None
else:
    defines = re.findall(r'^#define X12_(?:RECIPES|SETS|KNOWN|CULLS|STENCILS|CASE_FLIPS)'
                         r' .*$', back, re.M)
    types = [recipe.group(),
             re.search(r'^enum \{ SEEDED_IDLE.*?;', back, re.M).group()]
    for name in ('X12Seeded', 'X12Set'):
        types.append(re.search(r'^typedef struct ' + name + r' \{.*?^\} ' +
                               name + ';', back, re.M | re.S).group())
    case = case.replace('/* DEFINES */', '\n'.join(defines))
    types.append(function(back, 'static uint64_t shaders_id('))
    case = case.replace('/* TYPES */', '\n'.join(types))
    case = case.replace('/* PRODUCTION */', '\n'.join(bodies))

clear = r'''
#include <stdio.h>
#include <string.h>
enum { D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET = 1,
       D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL = 2,
       DXGI_FORMAT_R24G8_TYPELESS = 44, DXGI_FORMAT_D24_UNORM_S8_UINT = 45,
       DXGI_FORMAT_R16_TYPELESS = 53, DXGI_FORMAT_D16_UNORM = 55 };
typedef struct { int Format, Flags; } D3D12_RESOURCE_DESC;
typedef struct { int Format; float Color[4];
                 struct { float Depth; int Stencil; } DepthStencil;
} D3D12_CLEAR_VALUE;
PRODUCTION
int main(void)
{
    D3D12_CLEAR_VALUE v;
    D3D12_RESOURCE_DESC depth = { DXGI_FORMAT_R24G8_TYPELESS, 2 };
    D3D12_RESOURCE_DESC half = { DXGI_FORMAT_R16_TYPELESS, 2 };
    D3D12_RESOURCE_DESC color = { 87, 1 }, texture = { 87, 0 };

    if (clear_value(&depth, &v) != &v || v.DepthStencil.Depth != 1 ||
        v.Format != DXGI_FORMAT_D24_UNORM_S8_UINT ||
        clear_value(&half, &v) != &v || v.Format != DXGI_FORMAT_D16_UNORM ||
        clear_value(&color, &v) != &v || v.Format != 87 || v.Color[3] ||
        /* the device refuses one for what is no target */
        clear_value(&texture, &v)) {
        puts("FAIL: a target is made with the wrong clear value");
        return 1;
    }
    puts("PASS: targets are made with the value they are cleared to");
    return 0;
}
'''
body = function(back, 'static const D3D12_CLEAR_VALUE *clear_value(')
if not body or 'clear_value(&rd, &' not in back:
    print('FAIL: targets are made without the value they are cleared to')
    clear = None
else:
    clear = clear.replace('PRODUCTION', body)


once = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); return 1; } } while (0)
enum { D_PSO = 2, SEEDED_MADE = 2, COST_PIPELINE };
typedef struct ID3D12PipelineState ID3D12PipelineState;
typedef struct X12Shader { bool used; } X12Shader;
typedef struct { unsigned v; } X12PsoKey;
typedef struct { unsigned v; } X12Recipe;
typedef struct { X12PsoKey key; ID3D12PipelineState *pso; } X12Pso;
typedef struct X12 {
    ID3D12PipelineState *cur_pso;
    X12Shader *vs, *gs, *ps;
    bool near_pso;
    unsigned dirty, late_r, late_w, bound;
} X12;
static X12Pso there[4];
static unsigned finds, asked, pso_n_workers = 1, st_pso_warm, st_pso_cold;
static void pso_land(X12 *x) { (void)x; }
static bool late_run(X12 *x) { (void)x; return false; }
static void pso_key(X12 *x, X12PsoKey *k) { k->v = x->bound; }
static X12Pso *pso_find(X12 *x, const X12PsoKey *k)
{ (void)x; finds++; return k->v < 4 ? &there[k->v] : NULL; }
static bool pso_coming(const X12PsoKey *k) { (void)k; return false; }
static void recipe_of(X12 *x, const X12PsoKey *k, X12Recipe *r)
{ (void)x; r->v = k->v; }
static bool pso_ask(X12 *x, const X12PsoKey *k, const X12Recipe *r,
                    X12Shader *vs, X12Shader *gs, X12Shader *ps)
{ (void)x; (void)k; (void)r; (void)vs; (void)gs; (void)ps; asked++;
  return false; }
static int pso_seeded(X12 *x, const X12PsoKey *k, const X12Recipe *r)
{ (void)x; (void)k; (void)r; return 0; }
static bool shader_compiled(const X12Shader *s) { (void)s; return true; }
static void shaders_compiled(X12Shader *a, X12Shader *b, X12Shader *c)
{ (void)a; (void)b; (void)c; }
static int64_t cost_now(void) { return 0; }
static void pgraph_d3d11_cost(int what, int64_t from)
{ (void)what; (void)from; }
static ID3D12PipelineState *recipe_make(X12 *x, const X12Recipe *r,
                                        X12Shader *a, X12Shader *b,
                                        X12Shader *c)
{ (void)x; (void)r; (void)a; (void)b; (void)c; return NULL; }
static void recipe_note(X12 *x, const X12Recipe *r, ID3D12PipelineState *p)
{ (void)x; (void)r; (void)p; }
static void pso_insert(X12 *x, const X12PsoKey *k, ID3D12PipelineState *p)
{ (void)x; (void)k; (void)p; }
int x12_pso_ready(void *xv);
/* PRODUCTION */
/* as apply() has it */
static ID3D12PipelineState *drawn(X12 *x)
{
    bool late = false;

    if ((x->dirty & D_PSO) || !x->cur_pso) {
        x->cur_pso = pso_get(x, &late);
        if (x->cur_pso) {
            x->dirty &= ~D_PSO;
        }
    }
    return x->cur_pso;
}
int main(void)
{
    static char objects[3];
    X12Shader vs = { 0 }, ps = { 0 };
    X12 x = { .vs = &vs, .ps = &ps, .dirty = D_PSO };
    unsigned i, seed = 7, changes = 0;

    for (i = 0; i < 3; i++) { /* the fourth could not be made */
        there[i].pso = (ID3D12PipelineState *)&objects[i];
    }
    for (i = 0; i < 10000; i++) {
        seed = seed * 1103515245 + 12345;
        if ((seed >> 16) % 3) {
            unsigned to = (seed >> 20) % 3;

            changes += to != x.bound || !i;
            x.dirty |= to != x.bound ? D_PSO : 0;
            x.bound = to;
        }
        CHECK(x12_pso_ready(&x), "a state there is was not ready");
        CHECK(drawn(&x) == there[x.bound].pso, "drawn with another state");
    }
    CHECK(finds <= changes + 1, "%u searches for %u changes of state", finds,
          changes);
    x.bound = 3;
    x.dirty |= D_PSO;
    CHECK(x12_pso_ready(&x) && !drawn(&x),
          "drawn with the last state where there is none");
    x.bound = 4;
    x.dirty |= D_PSO;
    CHECK(!x12_pso_ready(&x) && asked == 1, "one not made was not asked for");
    puts("PASS: a draw looks for its pipeline state once");
    return 0;
}
'''.replace('/* PRODUCTION */', '\n'.join(
    function(back, name) for name in (
        'int x12_pso_ready(', 'static ID3D12PipelineState *pso_get(')))


def run(source, work):
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(source)
    subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Werror',
                    '-Wno-unused-function', '-fsanitize=undefined',
                    str(c), '-o', str(exe)], check=True)
    return subprocess.run([str(exe)]).returncode


# By number, as older headers have neither: a wrong one is refused by the
# runtime and leaves every constant and vertex on the CPU's side of the bus,
# which no picture shows. And what a draw asks for may not make a state
# where there are workers.
upload = (re.search(r'X12_FEATURE_OPTIONS16 \(\(D3D12_FEATURE\)45\)', back) and
          re.search(r'X12_HEAP_GPU_UPLOAD \(\(D3D12_HEAP_TYPE\)5\)', back) and
          'make_buffer(x, pg->size, X12_HEAP_GPU_UPLOAD' in back)
print('PASS: constants and vertices go to the GPU upload heap' if upload else
      'FAIL: constants and vertices never go to the GPU upload heap')
get = function(back, 'static ID3D12PipelineState *pso_get(')
late = re.search(r'if \(pso_n_workers\) \{.*?\*late = true;\s*return NULL;\s*\}'
                 r'.*recipe_make\(', get, re.S)
print('PASS: a draw has a worker make its state' if late else
      'FAIL: a draw makes its own pipeline state')

with tempfile.TemporaryDirectory() as work:
    failed = [run(source, work) if source else 1
              for source in (code, case, clear, once)]
    sys.exit(any(failed) or not upload or not late)
