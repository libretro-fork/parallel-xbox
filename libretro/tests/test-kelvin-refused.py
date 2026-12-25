# SPDX-License-Identifier: LGPL-2.1-or-later
"""An enum the NV2A does not know leaves its register as it was, and ends
nothing; the beam counts the video mode's lines.

python test-kelvin-refused.py CHECKOUT [CC]
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
pgraph = (root / 'hw/xbox/nv2a/pgraph/pgraph.c').read_text()
pcrtc = (root / 'hw/xbox/nv2a/pcrtc.c').read_text()


def body(text, start):
    at = text.find(start)
    if at < 0:
        return ''
    return text[at:text.index('\n}\n', at) + 3]


METHODS = [ # name, a value it takes, others it does
    ('SET_ALPHA_FUNC', 0x203), ('SET_DEPTH_FUNC', 0x203),
    ('SET_STENCIL_FUNC', 0x203), ('SET_BLEND_FUNC_SFACTOR', 0x302),
    ('SET_BLEND_FUNC_DFACTOR', 0x303), ('SET_BLEND_EQUATION', 0x8006),
    ('SET_STENCIL_OP_FAIL', 0x1E01), ('SET_STENCIL_OP_ZFAIL', 0x1E02),
    ('SET_STENCIL_OP_ZPASS', 0x8507), ('SET_SHADE_MODE', 0x1D00),
    ('SET_FRONT_POLYGON_MODE', 0x1B01), ('SET_BACK_POLYGON_MODE', 0x1B00),
    ('SET_CULL_FACE', 0x404), ('SET_FRONT_FACE', 0x901),
]
code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ctz32 __builtin_ctz
#include "hw/xbox/nv2a/nv2a_regs.h"
#define NV2A_DPRINTF(...) ((void)0)
#undef assert
#define assert(x) do { if (!(x)) { \
    printf("FAIL: %s ends the process\n", what); exit(1); } } while (0)
static const char *what;
static uint32_t regs[0x2000 / 4];
#define PG_GET_MASK(reg, mask) GET_MASK(regs[(reg) / 4], mask)
#define PG_SET_MASK(reg, mask, val) SET_MASK(regs[(reg) / 4], mask, val)
#define DEF_METHOD(c, name) static void name(uint32_t parameter)
@HANDLERS@
typedef struct { struct { uint32_t fp_vdisplay_end; } pramdac; } NV2AState;
@LINES@
int main(void)
{
    static const struct { const char *name; void (*set)(uint32_t);
                          uint32_t takes; } m[] = { METHODS };
    static const uint32_t refused[] = {
        0, 1, 0x1FF, 0x208, 0x407, 0x902, 0x1234, 0x1CFF, 0x1D02, 0x1B03,
        0x309, 0x8000, 0x8005, 0x800C, 0xFFFFFFFF };
    static uint32_t before[0x2000 / 4];
    unsigned i, k;

    for (i = 0; i < sizeof(m) / sizeof(m[0]); i++) {
        what = m[i].name;
        memset(regs, 0, sizeof(regs));
        m[i].set(m[i].takes);
        memcpy(before, regs, sizeof(regs));
        for (k = 0; k < sizeof(refused) / sizeof(refused[0]); k++) {
            /* zero and one are a factor's, zero is a stencil operation */
            if ((refused[k] <= 1 && strstr(what, "FACTOR")) ||
                (refused[k] == 0 && strstr(what, "_OP_"))) {
                continue;
            }
            m[i].set(refused[k]);
            if (memcmp(before, regs, sizeof(regs))) {
                printf("FAIL: %s takes %x\n", what, (unsigned)refused[k]);
                return 1;
            }
        }
    }
    {
        static const unsigned lines[][2] = {
            { 479, 525 }, { 575, 525 }, { 0, 525 }, { 719, 750 },
            { 1079, 1125 } };

        for (i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
            NV2AState d;

            d.pramdac.fp_vdisplay_end = lines[i][0];
            if (raster_lines(&d) != lines[i][1]) {
                printf("FAIL: the beam counts %u lines of %u\n",
                       (unsigned)raster_lines(&d), lines[i][1]);
                return 1;
            }
        }
    }
    puts("PASS: refused values leave the registers, the beam goes by the mode");
    return 0;
}
'''
handlers = ''.join(body(pgraph, start) for start in (
    'static bool kelvin_takes_func(', 'static unsigned int kelvin_map_stencil_op(',
    'static unsigned int kelvin_map_polygon_mode('))
handlers += ''.join(body(pgraph, 'DEF_METHOD(NV097, %s)' % name)
                    for name, _ in METHODS)
raster = body(pcrtc, 'static uint32_t raster_lines(') or (
    'static uint32_t raster_lines(const NV2AState *d)'
    ' { (void)d; return 525; }\n')
code = code.replace('@HANDLERS@', handlers).replace('@LINES@', raster)
code = code.replace('{ METHODS }', '{ %s }' % ', '.join(
    '{ "%s", %s, 0x%X }' % (n, n, v) for n, v in METHODS))
with tempfile.TemporaryDirectory(prefix='kelvin-refused-') as d:
    test, exe = Path(d) / 'test.c', Path(d) / 'test.exe'
    test.write_text(code)
    subprocess.run([cc, '-O1', '-std=gnu99', '-Wall', '-I' + str(root),
                    str(test), '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
