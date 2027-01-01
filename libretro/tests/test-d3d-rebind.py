#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Direct3D 9, 11, 12 and Metal: a draw that changes nothing its shaders are
made from finds them bound, and its textures without reading their memory; and
whatever does change is seen. The production pgraph_d3d11_bind_shaders() and
texture_memo(), against what a draw that looks everything up would take.

  test-d3d-rebind.py CHECKOUT [CC] [--faults]

--faults: with the production code broken in one way each, it fails."""
from pathlib import Path
import re, subprocess, sys, tempfile

args = [a for a in sys.argv[1:] if not a.startswith('--')]
root = Path(args[0] if args else '.').resolve()
cc = args[1] if len(args) > 1 else 'cc'
d3d = root / 'hw/xbox/nv2a/pgraph/d3d11'
shaders = (d3d / 'shaders.c').read_text()
texture = (d3d / 'texture.c').read_text()


def function(source, start):
    m = re.search(r'^' + re.escape(start) + r'\([^;{]*\)\n\{.*?^\}\n', source,
                  re.M | re.S)
    if not m:
        print('FAIL: no', start)
        sys.exit(1)
    return m.group()


head = r'''
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { \
    printf("FAIL: line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
static uint32_t rnd(void)
{
    static uint32_t s = 2463534242u;

    s ^= s << 13;
    s ^= s >> 17;
    return s ^= s << 5;
}
'''
binding = head + r'''
enum { STATE = 6, REGS = 9 };    /* the last three are no shader's */
typedef struct { uint8_t r[STATE]; } ShaderState;
typedef struct LruNode { uint64_t hash; } LruNode;
typedef int Lru;
typedef void *ID3D11Buffer;
typedef struct { ID3D11Buffer *cb; } Stage;
typedef struct {
    LruNode node;
    ShaderState state;
    void *vs, *gs, *ps;
    Stage vsh, psh;
    int topology;
    bool initialized, failed, motion, drawn, builds;
} D3D11ShaderBinding;
typedef struct {
    D3D11ShaderBinding *shader_binding;
    Lru shader_cache;
    bool sibling_retry, late_bound, motion;
    unsigned shader_gen;
    void *ctx;
} PGRAPHD3D11State;
typedef struct {
    PGRAPHD3D11State *d3d11_renderer_state;
    uint8_t regs[REGS];
    bool dirty[REGS];
} PGRAPHState;
static unsigned pgraph_glsl_dynamic_gen, asked, set, updates;
static bool runs_any_always;
static D3D11ShaderBinding cache[4096], *given;

static bool pgraph_glsl_check_shader_state_dirty(PGRAPHState *pg,
                                                 const ShaderState *s)
{
    (void)s;
    for (int i = 0; i < STATE; i++) {
        if (pg->dirty[i]) {
            return true;
        }
    }
    return false;
}
/* a family that turned dynamic makes another state of the same registers */
static ShaderState state_of(const PGRAPHState *pg)
{
    ShaderState s;

    memcpy(s.r, pg->regs, STATE);
    s.r[0] |= pgraph_glsl_dynamic_gen << 4;
    return s;
}
static ShaderState pgraph_glsl_get_shader_state(PGRAPHState *pg)
{
    asked++;
    return state_of(pg);
}
typedef struct { ShaderState state; uint64_t hash; void *owner; } ShaderFound;
static uint64_t xxh3_64(const uint8_t *p, size_t n, uint64_t s);
/* (its own test: test-shader-words.py) */
static ShaderFound *pgraph_glsl_find_shader_state(PGRAPHState *pg)
{
    static ShaderFound f[64];
    ShaderState s = pgraph_glsl_get_shader_state(pg);
    uint64_t h = xxh3_64((const uint8_t *)&s, sizeof(s), 0);
    ShaderFound *at = &f[h % 64];

    if (at->hash != h || memcmp(&at->state, &s, sizeof(s))) {
        *at = (ShaderFound){ s, h, NULL };
    }
    return at;
}
static void pgraph_clear_dirty_reg_map(PGRAPHState *pg)
{
    memset(pg->dirty, 0, sizeof(pg->dirty));
}
static uint64_t xxh3_64(const uint8_t *p, size_t n, uint64_t s)
{
    while (n--) {
        s = s * 31 + *p++;
    }
    return s;
}
static bool lru_is_node_in_use(Lru *l, LruNode *n)
{ (void)l; (void)n; return true; }
static void lru_use_node(Lru *l, LruNode *n) { (void)l; (void)n; }
static LruNode *lru_lookup(Lru *l, uint64_t h, const ShaderState *s)
{
    const uint64_t hash = h;

    (void)l;
    for (;; h++) {
        D3D11ShaderBinding *b = &cache[h & 4095];

        if (!b->drawn && !b->initialized && !b->builds) {
            b->state = *s;
            b->builds = true;
            b->node.hash = hash;
        }
        if (!memcmp(&b->state, s, sizeof(*s))) {
            return &b->node;
        }
    }
}
static void binding_release(D3D11ShaderBinding *b) { b->initialized = false; }
static void spec_land(PGRAPHD3D11State *r)
{
    (void)r;
    if (rnd() % 3 == 0) {
        for (int i = 0; i < 4096; i++) {
            cache[i].initialized |= cache[i].builds;
        }
    }
}
static D3D11ShaderBinding *binding_first_meeting(PGRAPHD3D11State *r,
                                                 D3D11ShaderBinding *b,
                                                 uint64_t h)
{
    static D3D11ShaderBinding sibling = { .initialized = true };

    (void)h;
    switch (rnd() % 4) {
    case 0:
        b->initialized = true;
        return b;
    case 1:
        r->sibling_retry = true;
        return &sibling;
#ifdef PGRAPH_KEEPS_DRAWS
    case 2:
        return NULL;
    default:
        r->sibling_retry = true;
        r->late_bound = true;
        return b;
#else
    default:
        b->initialized = true;
        return b;
#endif
    }
}
static D3D11ShaderBinding *runs_any_instead(PGRAPHD3D11State *r,
                                            D3D11ShaderBinding *b)
{
    (void)r;
    return b;
}
static void late_bind(PGRAPHState *pg, D3D11ShaderBinding *b)
{
    (void)pg;
    given = b;
}
static void update_uniforms(PGRAPHState *pg, D3D11ShaderBinding *b)
{
    (void)pg;
    CHECK(b->initialized);
    updates++;
}
#define ID3D11DeviceContext_VSSetShader(c, s, a, n) \
    ((void)(c), given = b, set++)
#define ID3D11DeviceContext_GSSetShader(c, s, a, n) ((void)0)
#define ID3D11DeviceContext_PSSetShader(c, s, a, n) ((void)0)
#define ID3D11DeviceContext_VSSetConstantBuffers(c, a, n, b) ((void)(b))
#define ID3D11DeviceContext_PSSetConstantBuffers(c, a, n, b) ((void)(b))
#define ID3D11DeviceContext_IASetPrimitiveTopology(c, t) ((void)(t))

/* @BIND@ */

int main(void)
{
    PGRAPHD3D11State r = { 0 };
    PGRAPHState pg = { .d3d11_renderer_state = &r };
    unsigned i, same = 0, draws = 300000;
    bool settled = false;

    memset(pg.dirty, 1, sizeof(pg.dirty)); /* as the register file is made */
    for (i = 0; i < draws; i++) {
        unsigned before = asked, k = rnd() % 16;
        bool changed = false, gen = rnd() % 5000 == 0 &&
                                    pgraph_glsl_dynamic_gen < 15;
        ShaderState want;

        if (k < REGS) {
            uint8_t v = rnd() & 1;

            changed = k < STATE;    /* written, the same value or not */
            pg.regs[k] = v;
            pg.dirty[k] = true;
        }
        pgraph_glsl_dynamic_gen += gen;
        if (rnd() % 5000 == 0) {
            r.shader_binding = NULL; /* the renderer's own passes */
            settled = false;
        }
        pgraph_d3d11_bind_shaders(&pg);
        want = state_of(&pg);
        /* looked up when something is another, and only then */
        CHECK((asked != before) == (!i || changed || gen || !settled));
        same += asked == before;
        settled = r.shader_binding && !r.sibling_retry && !r.late_bound;
        if (r.shader_binding) {
            CHECK(given == r.shader_binding);
        }
        if (settled) {
            CHECK(!memcmp(&r.shader_binding->state, &want, sizeof(want)));
            CHECK(r.shader_binding->initialized);
        }
    }
    CHECK(same > draws / 3 && set && updates);
    printf("%u of %u draws bind what is bound\n", same, draws);
    return 0;
}
'''
memo = head + r'''
#define D3D11_TEXTURE_MEMO 1024
typedef uint64_t hwaddr;
typedef struct { unsigned color_format, width, levels; } TextureShape;
typedef struct {
    struct {
        TextureShape state;
        hwaddr vram_addr, palette_addr;
        size_t palette_length;
    } key;
    void *srv;
    bool possibly_dirty;
} D3D11Texture;
typedef struct {
    D3D11Texture *texture_memo[D3D11_TEXTURE_MEMO][2];
} PGRAPHD3D11State;
/* @MEMO@ */

int main(void)
{
    static PGRAPHD3D11State r;
    static D3D11Texture all[240];
    unsigned i, n, read = 0, binds = 0, wrong = 0;

    for (i = 0; i < 240; i++) {
        /* as a game has them: one behind the other, some with a palette */
        all[i].key.vram_addr = 0x1d00000 + i * 0x8000 + (i % 7) * 0x80;
        all[i].key.palette_addr = i % 5 ? 0 : 0x1e00000 + i % 3 * 0x400;
        all[i].key.palette_length = i % 5 ? 0 : 1024;
        all[i].key.state.color_format = (unsigned[]){ 6, 12, 15, 11 }[i % 4];
        all[i].key.state.width = 64u << i % 3;
        all[i].srv = &all[i];
        if (i % 12 == 11) {
            /* the same memory as another texture, or with other colours */
            all[i].key = all[i - 1].key;
            if (i % 24 == 11) {
                all[i].key.state.levels = 1;
            } else {
                all[i].key.palette_addr ^= 0x10000;
            }
        }
    }
    for (n = 0; n < 200; n++) {
        for (i = 0; i < 240; i++) {
            D3D11Texture *t, **two, *want = &all[i];
            bool written = rnd() % 100 == 0;

            want->possibly_dirty |= written;
            two = texture_memo(&r, want->key.vram_addr,
                               want->key.palette_addr,
                               want->key.palette_length, &want->key.state,
                               &t);
            wrong += t && (t != want || written);
            binds++;
            read += !t && n > 1 && !written;
            want->possibly_dirty = false;
            if (!t && two[0] != want) {
                two[1] = two[0];
                two[0] = want;
            }
        }
    }
    CHECK(!wrong);
    /* and no texture is taken for another that is at its place */
    for (i = 0; i < 240; i++) {
        for (n = 0; n < 240; n++) {
            D3D11Texture *t, **two, *want = &all[i];

            for (int k = 0; k < 2; k++) {
                two = texture_memo(&r, want->key.vram_addr,
                                   want->key.palette_addr,
                                   want->key.palette_length,
                                   &want->key.state, &t);
                two[0] = NULL;
                two[1] = &all[n];
            }
            texture_memo(&r, want->key.vram_addr, want->key.palette_addr,
                         want->key.palette_length, &want->key.state, &t);
            CHECK(t == (n == i ? want : NULL));
        }
    }
    if (read > binds / 50) {
        printf("FAIL: %u of %u unwritten textures read again\n", read, binds);
        return 1;
    }
    printf("%u of %u unwritten textures read again\n", read, binds);
    return 0;
}
'''
bind = function(shaders, 'void pgraph_d3d11_bind_shaders')
find = function(texture, 'static D3D11Texture **texture_memo')


def run(code, d, *flags):
    (d / 't.c').write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra',
                    '-Werror', '-Wno-unused-function',
                    '-Wno-unused-but-set-variable', '-Wno-unused-value',
                    *flags, str(d / 't.c'), '-o', str(d / 't.exe')],
                   check=True)
    return subprocess.run(['timeout', '30', str(d / 't.exe')],
                          stdout=subprocess.PIPE, text=True)


with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    for what, code, flags in (
            ('Direct3D 11 and 9', binding.replace('/* @BIND@ */', bind), ()),
            ('Direct3D 12 and Metal', binding.replace('/* @BIND@ */', bind),
             ('-DPGRAPH_KEEPS_DRAWS',)),
            ('textures', memo.replace('/* @MEMO@ */', find), ())):
        r = run(code, d, *flags)
        print('%s: %s' % (what, r.stdout), end='')
        if r.returncode:
            sys.exit(1)
    if '--faults' in sys.argv:
        for old, new in (
                ('        pgraph_clear_dirty_reg_map(pg);\n', ''),
                ('r->sibling_retry || ', ''),
                ('r->shader_gen != pgraph_glsl_dynamic_gen ||', ''),
                ('        r->shader_gen = pgraph_glsl_dynamic_gen;\n', ''),
                ('pgraph_glsl_check_shader_state_dirty(pg, &b->state)',
                 'false')):
            assert bind.count(old) == 1, old
            r = run(binding.replace('/* @BIND@ */', bind.replace(old, new)), d,
                    '-DPGRAPH_KEEPS_DRAWS')
            if not r.returncode:
                sys.exit('FAIL: not noticed without ' + old.strip())
            print('noticed without', old.strip())
        for old, new in (('!m->possibly_dirty && ', ''),
                         ('m->key.vram_addr == addr', 'true'),
                         ('m->key.palette_addr == palette_addr', 'true'),
                         ('!memcmp(&m->key.state, state, sizeof(*state))',
                          'true'),
                         ('0x9e3779b1u', '1u'),
                         ('i < 2', 'i < 1')):
            assert find.count(old) == 1, old
            r = run(memo.replace('/* @MEMO@ */', find.replace(old, new)), d)
            if not r.returncode:
                sys.exit('FAIL: not noticed: ' + (new or old))
            print('noticed:', old)
