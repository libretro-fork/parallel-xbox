# SPDX-License-Identifier: LGPL-2.1-or-later
"""Indexed draws with nothing in between are one: the same triangles, wound
the same way, with the same vertex giving the flat colour.

python test-join-elements.py CHECKOUT [CC]
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
text = (root / 'hw/xbox/nv2a/pgraph/pgraph.c').read_text()
at = text.find('static size_t pgraph_join_elements(')
if at < 0:
    print('FAIL: each strip of indices is a draw of its own')
    sys.exit(1)
body = text[at:text.index('\n}\n', at) + 3]
limit = re.search(r'#define PGRAPH_JOIN_MAX \w+', text)[0]

code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ctz32 __builtin_ctz
#include "hw/xbox/nv2a/nv2a_regs.h"
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
enum { PRIM_TYPE_LINE_STRIP = 4, PRIM_TYPE_TRIANGLES, PRIM_TYPE_TRIANGLE_STRIP,
       PRIM_TYPE_TRIANGLE_FAN, PRIM_TYPE_QUADS };
typedef struct {
    unsigned primitive_mode, inline_elements_length, draw_arrays_length;
    unsigned inline_buffer_length, inline_array_length;
    uint32_t inline_elements_min, inline_elements_max;
    uint32_t inline_elements[0x20000], raster;
} PGRAPHState;
#define pgraph_reg_r(pg, reg) ((pg)->raster)
static uint32_t ldl_le_p(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
@BODY@
#define HEADER(method, count) ((count) << 18 | (method))
#define CHECK(x, text) do { if (!(x)) { \
    puts("FAIL: " text); return 1; } } while (0)

/* The triangles that have an area, three indices each from the one that
 * gives the flat colour on, in the order of their winding */
static unsigned triangles(const uint32_t *e, unsigned n, unsigned mode,
                          uint32_t (*out)[3])
{
    unsigned i, k = 0;

    for (i = 0; i + 2 < n; i += mode == PRIM_TYPE_TRIANGLES ? 3 : 1) {
        uint32_t a = e[i], b = e[i + 1], c = e[i + 2];

        if (a == b || b == c || a == c) {
            continue;
        }
        if (mode == PRIM_TYPE_TRIANGLE_STRIP && (i & 1)) {
            uint32_t t = a; a = b; b = t;
        }
        out[k][0] = c; out[k][1] = a; out[k][2] = b;
        k++;
    }
    return k;
}

int main(void)
{
    static PGRAPHState pg;
    static uint32_t want[4096][3], got[4096][3];
    unsigned round, i, k, joined = 0;

    srand(1);
    for (round = 0; round < 20000; round++) {
        unsigned mode = rand() & 1 ? PRIM_TYPE_TRIANGLES : PRIM_TYPE_TRIANGLE_STRIP;
        unsigned strips = 2 + rand() % 6, wide = rand() & 1, nw = 0;
        uint32_t vertex = 0, low = UINT32_MAX, high = 0;

        memset(&pg, 0, sizeof(pg) - sizeof(pg.inline_elements) - 4);
        pg.primitive_mode = mode;
        for (i = 0; i < strips; i++) {
            uint32_t part[64], words[5];
            unsigned n = mode == PRIM_TYPE_TRIANGLES ? 3 * (1 + rand() % 8)
                                                     : 1 + rand() % 20;

            for (k = 0; k < n; k++) {
                /* no index twice but where a strip itself says so */
                part[k] = k && !(rand() % 9) ? part[k - 1] : vertex++;
                low = MIN(low, part[k]);
                high = MAX(high, part[k]);
            }
            nw += triangles(part, n, mode, want + nw);
            if (i) {
                words[0] = 0;
                words[1] = HEADER(NV097_SET_BEGIN_END, 1u);
                words[2] = mode;
                words[3] = HEADER(wide ? NV097_ARRAY_ELEMENT32 :
                                         NV097_ARRAY_ELEMENT16, 1u) |
                           (rand() & 1 ? 0x40000000u : 0);
                words[4] = wide ? part[0] : part[0] | 0xBEEF0000u;
                CHECK(pgraph_join_elements(&pg, 0, words, 5) == 3,
                      "an indexed draw is not joined to the one before");
                joined++;
            } else {
                pg.inline_elements_min = pg.inline_elements_max = part[0];
            }
            for (k = 0; k < n; k++) {
                pg.inline_elements[pg.inline_elements_length++] = part[k];
                pg.inline_elements_min = MIN(pg.inline_elements_min, part[k]);
                pg.inline_elements_max = MAX(pg.inline_elements_max, part[k]);
            }
        }
        CHECK(triangles(pg.inline_elements, pg.inline_elements_length, mode,
                        got) == nw && !memcmp(got, want, nw * sizeof(want[0])),
              "the joined draw has other triangles");
        CHECK(pg.inline_elements_min == low && pg.inline_elements_max == high,
              "the joined draw has other bounds");
    }
    {
        /* what is not to be joined */
        static const uint32_t good[5] = {
            0, HEADER(NV097_SET_BEGIN_END, 1u), PRIM_TYPE_TRIANGLE_STRIP,
            0x40000000u | HEADER(NV097_ARRAY_ELEMENT16, 4u), 9 };
        uint32_t w[5];
#define RESET() do { memcpy(w, good, sizeof(w)); \
        memset(&pg, 0, sizeof(pg)); pg.primitive_mode = PRIM_TYPE_TRIANGLE_STRIP; \
        pg.inline_elements_length = 3; } while (0)
#define NOT(change, text) do { RESET(); change; \
        CHECK(!pgraph_join_elements(&pg, 0, w, 5) || !"joined", text); } while (0)
        RESET();
        CHECK(pgraph_join_elements(&pg, 0, w, 5) == 3, "strips are not joined");
        RESET();
        CHECK(!pgraph_join_elements(&pg, 0, w, 4), "words past PUT are read");
        NOT(w[1] = HEADER(0x0300, 1u), "a change of state is drawn over");
        NOT(w[1] = HEADER(NV097_SET_BEGIN_END, 2u), "a longer packet is cut");
        NOT(w[1] |= 1 << 13, "another subchannel's method is taken");
        NOT(w[2] = PRIM_TYPE_TRIANGLES, "another primitive is joined");
        NOT(w[3] = HEADER(0x1810, 1u), "a range is taken for indices");
        NOT(w[3] = HEADER(NV097_ARRAY_ELEMENT16, 0u), "no indices are taken for some");
        NOT(w[3] = 0x20000000u | NV097_ARRAY_ELEMENT16, "a jump is taken for a method");
        NOT(pg.raster = 2, "a wireframe shows the joints");
        NOT(pg.inline_elements_length = 0, "nothing is joined to");
        NOT(pg.draw_arrays_length = 1, "a range draw is joined to");
        NOT(pg.inline_elements_length = 0x10000, "a draw grows without end");
        NOT(pg.primitive_mode = w[2] = PRIM_TYPE_LINE_STRIP, "line strips are joined");
        NOT(pg.primitive_mode = w[2] = PRIM_TYPE_TRIANGLES;
            pg.inline_elements_length = 4, "a list's odd vertices shift the next");
        NOT(pg.primitive_mode = w[2] = PRIM_TYPE_QUADS;
            pg.inline_elements_length = 6, "a list's odd vertices shift the next");
    }
    printf("PASS: %u joints, the same triangles\n", joined);
    return 0;
}
'''.replace('@BODY@', limit + '\n' + body)
with tempfile.TemporaryDirectory(prefix='join-elements-') as d:
    test, exe = Path(d) / 'test.c', Path(d) / 'test.exe'
    test.write_text(code)
    subprocess.run([cc, '-O1', '-std=gnu99', '-Wall', '-fsanitize=undefined',
                    '-fsanitize-undefined-trap-on-error', '-I' + str(root),
                    str(test), '-o', str(exe)], check=True)
    sys.exit(1 if subprocess.run([str(exe)]).returncode else 0)
