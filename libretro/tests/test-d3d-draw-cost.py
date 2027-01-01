#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The Direct3D renderers' uniforms at a draw: a block gets every value that
changed, whatever its layout, and sections it holds are not read again; values
a stage does not read have no place; and a draw that changes textures does not hash one it has already."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
front = root / 'hw/xbox/nv2a/pgraph/d3d11'
shaders = (front / 'shaders.c').read_text()


def function(source, start):
    found = re.search(r'^' + re.escape(start) + r'[^;{]*\n\{.*?^\}', source,
                      re.M | re.S)
    return found.group() if found else ''


code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/nv2a/pgraph/spv/reads.h"
#define NV2A_VERTEXSHADER_CONSTANTS 192
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
enum { UNISEC_LIVE, UNISEC_VSHC, UNISEC__COUNT };
enum { U_LIVE, U_C, U_SPARSE, U_THREE, U__COUNT };
#define VshUniform_c U_C
static const int8_t pgraph_vsh_uniform_section[] = {
    [U_LIVE] = UNISEC_LIVE, [U_C] = UNISEC_VSHC, [U_SPARSE] = UNISEC_LIVE,
    [U_THREE] = UNISEC_LIVE };
typedef struct { size_t offset, stride, dim_v, dim_a; const char *name; } GlslcUniform;
typedef struct { GlslcUniform *members; size_t count, size; } GlslcLayout;
typedef struct { size_t size, count, val_offs; } UniformInfo;
typedef struct { float live[4], c[192][4], sparse[5], three[4][3]; } Values;
/* ROW TYPES */
typedef struct { Values values; unsigned gen[UNISEC__COUNT];
                 VshRows rows[VSH_ROWS_KEPT]; } VshUniformSource;
typedef struct { GlslcLayout uniforms; uint8_t *ubo; size_t ubo_size;
                 bool ubo_dirty; unsigned uni_epoch, uni_gen[UNISEC__COUNT];
                 SpvReads reads; VshRows uni_rows;
} D3D11Module;
static unsigned long long looked; /* bytes compared by the block */
static int counted(const void *a, const void *b, size_t n)
{ looked += n; return memcmp(a, b, n); }
#define memcmp counted
/* ROWS */
/* PRODUCTION */
#undef memcmp
#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); return 1; } } while (0)
#define INFO(f, s, n) { s, n, offsetof(Values, f) }
#include <stddef.h>
int main(void)
{
    /* a vector, 192 of them in a row, and two arrays std140 spreads out */
    GlslcUniform u[] = { { 0, 0, 4, 0 }, { 16, 16, 4, 192 },
                         { 3088, 16, 1, 5 }, { 3168, 16, 3, 4 } };
    static const UniformInfo info[] = { INFO(live, 16, 1), INFO(c, 16, 192),
                                        INFO(sparse, 4, 5),
                                        INFO(three, 12, 4) };
    const int locs[] = { 1, 2, 3, 4 };
    static uint8_t ubo[3232], want[3232];
    static VshUniformSource src;
#define v src.values
    D3D11Module m = { { u, 4, sizeof(ubo) }, ubo, sizeof(ubo), false, 0,
                      { 0 }, { 1, { { 0, sizeof(ubo) } } } };
    unsigned i, k, round;

    srand(1);
    for (round = 0; round < 20000; round++) {
        bool c = rand() % 3 == 0, other = false;

        if (rand() % 2) { v.live[rand() % 4] = (float)rand(); other = true; }
        if (rand() % 2) { v.sparse[rand() % 5] = (float)rand(); other = true; }
        if (rand() % 2) {
            v.three[rand() % 4][rand() % 3] = (float)rand(); other = true;
        }
        if (c) {
            unsigned at = rand() % 192;
            VshRows *rows = &src.rows[++src.gen[UNISEC_VSHC] % VSH_ROWS_KEPT];

            v.c[at][rand() % 4] = (float)rand();
            memset(rows, 0, sizeof(*rows));
            rows->m[at / 64] = 1ull << (at % 64);
        }
        memcpy(want, v.live, 16);
        memcpy(want + 16, v.c, sizeof(v.c));
        for (i = 0; i < 5; i++) memcpy(want + 3088 + i * 16, &v.sparse[i], 4);
        for (i = 0; i < 4; i++) memcpy(want + 3168 + i * 16, v.three[i], 12);
        m.ubo_dirty = false;
        looked = 0;
        if (round % 1000 == 999) {
            /* another's values were put in between (a draw kept back) */
            for (k = 0; k < 192; k++) memset(ubo + 16 + k * 16, 0x55, 16);
            apply_uniforms(&m, info, locs, &v, U__COUNT, NULL, 0, true);
            CHECK(!memcmp(ubo, want, sizeof(ubo)), "without a source");
            continue;
        }
        if (!other && round % 1000) {
            /* the live ones are held: nothing of them is looked at */
            float was = v.live[1];
            v.live[1] = -1;
            apply_uniforms(&m, info, locs, &v, U__COUNT, &src, 7, false);
            v.live[1] = was;
        } else {
            apply_uniforms(&m, info, locs, &v, U__COUNT, &src, 7, true);
        }
        CHECK(!memcmp(ubo, want, sizeof(ubo)), "round %u: a value is missing",
              round);
        CHECK(m.ubo_dirty || !(c || other), "round %u: not marked", round);
        CHECK(round % 1000 == 0 || looked < 512,
              "constants no one wrote were compared again");
    }
    /* a loaded state: every section again */
    v.c[5][1] = 42;
    apply_uniforms(&m, info, locs, &v, U__COUNT, &src, 8, true);
    memcpy(want + 16, v.c, sizeof(v.c));
    CHECK(!memcmp(ubo, want, sizeof(ubo)), "a loaded state's constants");
    /* a place for what is read: part of an array, the last of one, no more */
    {
        static const struct { uint32_t at, bytes; int loc[4]; } reads[] = {
            { 0, 16, { 1, -1, -1, -1 } }, { 16, 16, { -1, 2, -1, -1 } },
            { 3072, 16, { -1, 2, -1, -1 } }, { 3152, 16, { -1, -1, 3, -1 } },
            { 3216, 16, { -1, -1, -1, 4 } }, { 3072, 32, { -1, 2, 3, -1 } } };
        static const char *const names[] = { "live", "c", "sparse", "three" };

        for (k = 0; k < 4; k++) u[k].name = names[k];
        for (i = 0; i < ARRAY_SIZE(reads); i++) {
            m.reads.r[0].at = reads[i].at;
            m.reads.r[0].bytes = reads[i].bytes;
            for (k = 0; k < 4; k++) {
                CHECK(uniform_loc_read(&m, names[k]) == reads[i].loc[k],
                      "%s's place, %u read", names[k], reads[i].at);
            }
        }
        CHECK(uniform_loc_read(&m, "none") == -1, "a place for no one");
    }
    puts("PASS: uniforms are complete, and written ones alone looked at");
    return 0;
}
'''
names = ('static inline bool words_differ(', 'static void uniform_write(',
         'static void apply_uniforms(', 'static int uniform_loc(',
         'static int uniform_loc_read(')
cache = (root / 'hw/xbox/nv2a/pgraph/glsl/uniform-cache.h').read_text()
if 'VshRows' not in cache:
    print('FAIL: a draw that writes one constant has all compared')
    sys.exit(1)
code = code.replace('/* ROW TYPES */', cache[
    cache.index('/* Some of the console'):cache.index('/* The current vertex')])
code = code.replace('/* ROWS */', cache[
    cache.index('/* The constants a stage reads, '):
    cache.index('/*\n * The live fields')])
bodies = [function(shaders, name) for name in names]
if not all(bodies):
    print('FAIL: every constant is compared at every draw')
    sys.exit(1)
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work) / 't.c', Path(work) / 't'
    c.write_text(code.replace('/* PRODUCTION */', '\n'.join(bodies))
                 .replace('#include <stdlib.h>',
                          '#include <stdlib.h>\n#include <stddef.h>'))
    subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(root), str(c), '-o', str(exe)],
                   check=True)
    failed = subprocess.run([str(exe)]).returncode

if shaders.count('uniform_loc_read(&b->') != 2:
    print('FAIL: values the stages do not read are worked out')
    failed = 1
textures = function((front / 'texture.c').read_text(),
                    'void pgraph_d3d11_bind_textures(')
memo, hashed = textures.find('texture_memo('), textures.find('data_hash = ')
ranges = function((front / 'surface.c').read_text(),
                  'void pgraph_d3d11_download_surfaces_in_range_if_dirty(')
if not 0 <= memo < hashed:
    print('FAIL: a draw that changes textures hashes them again')
    failed = 1
if not re.search(r'if \(any\) \{[^}]*refresh_any_dirty\(d\);', ranges):
    print('FAIL: every texture of every draw goes through all surfaces twice')
    failed = 1
sys.exit(failed)
