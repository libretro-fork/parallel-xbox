# SPDX-License-Identifier: GPL-2.0-or-later
"""RCPSS, RCPPS, RSQRTSS and RSQRTPS give the Pentium III's results.

python test-sse-reciprocal.py CHECKOUT [CC]
"""
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
source = (root / 'target/i386/ops_sse.h').read_text()
at = source.index('void glue(helper_rsqrtps, SUFFIX)')
helpers = source[at:source.index('static inline uint64_t helper_extrq', at)]
helpers = helpers[:helpers.rindex('#if SHIFT == 1')]
header = root / 'target/i386/tcg/sse-reciprocal.h'
if not header.exists():
    print('FAIL: the reciprocals are the exact quotient, not the chip\'s')
    sys.exit(1)
made = runpy.run_path(str(Path(__file__).with_name(
    'generate-sse-reciprocal.py')))['text']()
if header.read_text() != made:
    print('FAIL: sse-reciprocal.h is not what its generator writes')
    sys.exit(1)

code = r'''
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "sse-reciprocal.h"
#define SHIFT 1
#define SUFFIX _xmm
#define glue_(a, b) a ## b
#define glue(a, b) glue_(a, b)
#define ZMM_L(n) l[n]
typedef struct { uint32_t l[16]; } ZMMReg;
typedef struct { int unused; } CPUX86State;
HELPERS
static float value(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static int failed;
static void is(const char *what, uint32_t a, uint32_t got, uint32_t want)
{
    if (got != want) {
        printf("FAIL: %s(%08x) is %08x, not %08x\n", what, (unsigned)a,
               (unsigned)got, (unsigned)want);
        failed = 1;
    }
}
int main(void)
{
    static const uint32_t rcp[][2] = {
        /* measured on Intel's: 1, 3, -2 */
        { 0x3f800000, 0x3f7ff000 }, { 0x40400000, 0x3eaaa000 },
        { 0xc0000000, 0xbefff000 },
        { 0, 0x7f800000 }, { 0x80000000, 0xff800000 },
        { 0x00400000, 0x7f800000 }, { 0x807fffff, 0xff800000 },
        { 0x7f800000, 0 }, { 0xff800000, 0x80000000 },
        { 0x7f800001, 0x7fc00001 }, { 0xffc12345, 0xffc12345 },
        { 0x7e800000, 0 }, { 0xfe800000, 0x80000000 },
    }, rsqrt[][2] = {
        { 0x3f800000, 0x3f7ff000 }, { 0x40800000, 0x3efff000 },
        { 0, 0x7f800000 }, { 0x80000000, 0xff800000 },
        { 0x80000001, 0xff800000 }, { 0xbf800000, 0xffc00000 },
        { 0xff800000, 0xffc00000 }, { 0x7f800000, 0 },
        { 0x7f800001, 0x7fc00001 }, { 0xff800001, 0xffc00001 },
    };
    ZMMReg a, b, d;
    CPUX86State env;
    unsigned i, e, m;

    for (i = 0; i < sizeof(rcp) / sizeof(rcp[0]); i++) {
        is("rcp", rcp[i][0], sse_p3_rcp(rcp[i][0]), rcp[i][1]);
    }
    for (i = 0; i < sizeof(rsqrt) / sizeof(rsqrt[0]); i++) {
        is("rsqrt", rsqrt[i][0], sse_p3_rsqrt(rsqrt[i][0]), rsqrt[i][1]);
    }
    /* what Intel documents: a relative error of at most 1.5 * 2^-12 */
    for (e = 1; e < 254; e++) {
        for (m = 0; m < 1 << 23; m += 1021) {
            uint32_t u = e << 23 | m;
            double x = value(u), r;

            if (e < 253) {
                r = value(sse_p3_rcp(u)) * x;
                if (fabs(r - 1) > 1.5 / 4096) {
                    printf("FAIL: rcp(%08x) is off by %g\n", (unsigned)u,
                           fabs(r - 1));
                    return 1;
                }
            }
            r = value(sse_p3_rsqrt(u)) * sqrt(x);
            if (fabs(r - 1) > 1.5 / 4096) {
                printf("FAIL: rsqrt(%08x) is off by %g\n", (unsigned)u,
                       fabs(r - 1));
                return 1;
            }
        }
    }
    /* the helpers, the destination a source as well */
    for (i = 0; i < 16; i++) {
        a.l[i] = 0x40400000 + i * 0x123457;
        b.l[i] = 0x11111111 * i;
    }
    d = a;
    helper_rcpps_xmm(&env, &d, &d);
    for (i = 0; i < 4; i++) {
        is("rcpps", a.l[i], d.l[i], sse_p3_rcp(a.l[i]));
    }
    d = a;
    helper_rsqrtps_xmm(&env, &d, &d);
    for (i = 0; i < 4; i++) {
        is("rsqrtps", a.l[i], d.l[i], sse_p3_rsqrt(a.l[i]));
    }
    d = b;
    helper_rcpss(&env, &d, &d, &a);
    is("rcpss", a.l[0], d.l[0], sse_p3_rcp(a.l[0]));
    helper_rsqrtss(&env, &d, &d, &a);
    is("rsqrtss", a.l[0], d.l[0], sse_p3_rsqrt(a.l[0]));
    for (i = 1; i < 4; i++) {
        is("scalar, element", i, d.l[i], b.l[i]);
    }
    if (!failed) {
        puts("PASS: the reciprocals are the Pentium III's");
    }
    return failed;
}
'''
with tempfile.TemporaryDirectory(prefix='sse-reciprocal-') as d:
    test, exe = Path(d) / 'test.c', Path(d) / 'test.exe'
    test.write_text(code.replace('HELPERS', helpers))
    subprocess.run([cc, '-O2', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-parameter', '-I' + str(header.parent),
                    str(test), '-lm', '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
