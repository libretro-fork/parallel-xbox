#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What goes to the GPU of a fixed-function stage's block when not all eight
lights are on (uniform-cache.c pgraph_vsh_reads_lit, spv/reads.c
spv_reads_without): the lights the stage goes through, whole, and all it reads
that is no light's; of the others nothing, but where there are more ranges
than there is room for.

  test-vsh-lit-reads.py [CHECKOUT] [CC]
"""
import re, subprocess, sys, tempfile
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1
            else Path(__file__).resolve().parents[2]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
glsl = root / 'hw/xbox/nv2a/pgraph/glsl'
source = (glsl / 'uniform-cache.c').read_text()
header = (glsl / 'uniform-cache.h').read_text()
stage = (glsl / 'vsh-ff.c').read_text()

# Each place the stage takes a light from is a table this knows, and is taken
# by the loop that stops at the last light that is on.
loop = stage[stage.index('"int lightCount = int((lightMode >> 16u) & 15u)'):]
if 'i < lightCount; i++' not in loop[:200]:
    sys.exit('FAIL: the stage goes through its lights some other way')
tables = set(re.findall(r'VshUniform_(\w+)', source[source.index(
    'pgraph_vsh_light_tables[VSH_LIGHT_TABLES] ='):].split('};')[0]))
named = set(re.findall(r'\b(light(?:Infinite|Local)[A-Z]\w+)\[', stage)) | \
    set(re.findall(r'"(ltc\w+)\[" stringify\(\w+_(?:L0_\w+|r0)\)', stage))
if named != tables:
    sys.exit('FAIL: the stage has lights in %s, not %s' %
             (sorted(named), sorted(tables)))

a = header.index('#define VSH_LIGHT_TABLES')
types = header[a:header.index('/*\n * The live fields', a)]
a = source.index('const uint8_t pgraph_vsh_light_tables')
b = source.index('\n}\n', source.index('const SpvReads *pgraph_vsh_reads_lit'))
body = source[a:b + 3]
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#include "hw/xbox/nv2a/nv2a_regs.h"
#include "hw/xbox/nv2a/pgraph/spv/reads.c"
enum { VshUniform_ltctxa, VshUniform_ltctxb, VshUniform_ltc1,
       VshUniform_lightInfiniteDirection, VshUniform_lightInfiniteHalfVector,
       VshUniform_lightLocalAttenuation, VshUniform_lightLocalPosition };
/* TYPES */
/* BODY */
static uint32_t seed = 9;
static uint32_t any(uint32_t n)
{ seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
#define CHECK(x, ...) do { if (!(x)) { printf("FAIL: " __VA_ARGS__); \
    putchar('\n'); exit(1); } } while (0)
#define BLOCK 6000
static void bytes_of(const SpvReads *r, uint8_t *map)
{
    unsigned i;

    memset(map, 0, BLOCK);
    CHECK(r->n <= SPV_READS, "%u ranges", r->n);
    for (i = 0; i < r->n; i++) {
        CHECK(r->r[i].bytes && !(r->r[i].at % 16) &&
              (!i || r->r[i].at >= r->r[i - 1].at + r->r[i - 1].bytes) &&
              r->r[i].at + r->r[i].bytes <= BLOCK, "range %u", i);
        memset(map + r->r[i].at, 1, r->r[i].bytes);
    }
}
static void ranges(SpvReads *r, unsigned most)
{
    uint32_t at = any(20) * 16;

    for (r->n = 0; r->n < most && at < BLOCK - 1000; r->n++) {
        r->r[r->n].at = at;
        r->r[r->n].bytes = (1 + any(50)) * 16;
        at += r->r[r->n].bytes + any(20) * 16;
    }
}
int main(void)
{
    static uint8_t all_map[BLOCK], map[BLOCK], block[BLOCK];
    static const unsigned size[VSH_LIGHT_TABLES] = {
        NV2A_LTCTXA_COUNT, NV2A_LTCTXB_COUNT, NV2A_LTC1_COUNT, 8, 8, 8, 8 };
    static const unsigned first[VSH_LIGHT_TABLES] = {
        NV_IGRAPH_XF_LTCTXA_L0_K, NV_IGRAPH_XF_LTCTXB_L0_AMB,
        NV_IGRAPH_XF_LTC1_r0 };
    static const unsigned each[VSH_LIGHT_TABLES] = { 2, 6, 1, 1, 1, 1, 1 };
    unsigned round, i, k, full = 0, went = 0, had = 0;

    for (round = 0; round < 200000; round++) {
        SpvReads r, was;
        size_t at = any(BLOCK), bytes = any(900);

        ranges(&r, 1 + any(SPV_READS));
        was = r;
        bytes_of(&r, all_map);
        spv_reads_without(&r, at, bytes);
        bytes_of(&r, map);
        for (i = 0; i < BLOCK; i++) {
            bool goes = i / 16 * 16 >= at && i / 16 * 16 + 16 <= at + bytes;

            if (map[i] != (all_map[i] && !goes)) {
                break;
            }
        }
        if (i < BLOCK) {
            /* no room: as it was, and only then */
            CHECK(was.n >= SPV_READS && !memcmp(&r, &was, sizeof(r)),
                  "byte %u of %zu + %zu", i, at, bytes);
            full++;
        }
    }
    CHECK(full && full < 20000, "%u full", full);
    for (round = 0; round < 20000; round++) {
        VshLitReads lit;
        SpvReads all;
        uint32_t at = any(40) * 16;
        unsigned turn;

        memset(&lit, 0, sizeof(lit));
        lit.known = true;
        /* the tables in some order, one or another not there */
        for (i = 0; i < VSH_LIGHT_TABLES; i++) {
            unsigned t = (i + round) % VSH_LIGHT_TABLES;

            at += any(3) * 16;
            lit.at[t] = any(6) ? at : VSH_LIT_NONE;
            at += lit.at[t] == VSH_LIT_NONE ? 0 : size[t] * 16;
        }
        lit.mode = any(8) ? at + 4 * any(4) : VSH_LIT_NONE;
        if (any(3)) {
            ranges(&all, SPV_READS / 2);
        } else {
            all.n = 1;
            all.r[0].at = 0;
            all.r[0].bytes = BLOCK;
        }
        bytes_of(&all, all_map);
        for (turn = 0; turn < 6; turn++) {
            unsigned lights = any(NV2A_MAX_LIGHTS + 1);
            uint32_t mode = lights << 16 | any(0x10000);
            const SpvReads *r;

            if (lit.mode != VSH_LIT_NONE) {
                memcpy(block + lit.mode, &mode, 4);
            } else {
                lights = NV2A_MAX_LIGHTS;
            }
            r = pgraph_vsh_reads_lit(&lit, &all, block);
            bytes_of(r, map);
            for (i = 0; i < VSH_LIGHT_TABLES; i++) {
                for (k = lights * each[i]; lit.at[i] != VSH_LIT_NONE &&
                                           k < NV2A_MAX_LIGHTS * each[i]; k++) {
                    /* read by no one: 2 */
                    memset(block, 0, 0);
                    memset(all_map + lit.at[i] + (first[i] + k) * 16,
                           all_map[lit.at[i] + (first[i] + k) * 16] ? 2 : 0,
                           16);
                }
            }
            for (i = 0; i < BLOCK; i++) {
                CHECK(all_map[i] != 1 || map[i],
                      "byte %u of what is read is left out, %u lights", i,
                      lights);
                CHECK(all_map[i] || !map[i], "byte %u is not read", i);
                had += all_map[i] == 2;
                went += all_map[i] == 2 && map[i];
                all_map[i] = all_map[i] != 0;
            }
        }
    }
    CHECK(went < had / 50, "%u of %u bytes of lights that are off", went, had);
    printf("PASS: a stage's lights up to the last that is on, and the rest of "
           "what it reads\n");
    return 0;
}
'''.replace('/* TYPES */', types).replace('/* BODY */', body)
code = code.replace('                    memset(block, 0, 0);\n', '')

with tempfile.TemporaryDirectory(prefix='vsh-lit-reads-') as tmp:
    src, exe = Path(tmp) / 't.c', Path(tmp) / 't.exe'

    def run(text):
        src.write_text(text)
        subprocess.run([cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                        '-Wno-sign-compare', '-fsanitize=undefined',
                        '-fsanitize-undefined-trap-on-error', '-I' + str(root),
                        '-o', str(exe), str(src)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True,
                              timeout=300)

    good = run(code)
    print(good.stdout, end='')
    if good.returncode:
        sys.exit(1)
    for name, old, new in (
            ('one light too few', 'first + lights * each',
             'first + (lights - !!lights) * each'),
            ('the lights it had before', 'lit->lights != lights + 1',
             '!lit->lights'),
            ('a table\'s rows after the lights',
             '(NV2A_MAX_LIGHTS - lights) * each * 16',
             '(NV2A_MAX_LIGHTS + 1 - lights) * each * 16'),
            ('all lights, always', 'unsigned lights, i;\n\n    if (lit->mode',
             'unsigned lights, i;\n\n    if (1 || lit->mode')):
        assert code.count(old) == 1, name
        assert run(code.replace(old, new)).returncode, name
        print('Rejected:', name)
