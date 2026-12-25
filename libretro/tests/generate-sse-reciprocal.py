# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes target/i386/tcg/sse-reciprocal.h: python generate-sse-reciprocal.py CHECKOUT

The Pentium III's RCPSS and RSQRTSS take the result from a table of 2048
mantissas. An entry is the function at the middle of its interval, rounded
to nearest at the 12th bit after the point.
"""
from math import isqrt
from pathlib import Path
import sys


def reciprocal():
    # 2 / x for x = 1 + (2i + 1) / 4096
    return [((8192 * 4096 * 2 + d) // (2 * d) - 4096) << 3
            for d in range(4097, 8192, 2)]


def square_root(numerator):
    # sqrt(numerator / x) for x = 1 + (2i + 1) / 2048
    return [(((isqrt(4 * 4096 * 4096 * numerator * 2048 // d) + 1) >> 1)
             - 4096) << 3 for d in range(2049, 4096, 2)]


def table(name, values, comment):
    rows = ['    ' + ' '.join('0x%04x,' % v for v in values[i:i + 8])
            for i in range(0, len(values), 8)]
    return '/* %s */\nstatic const uint16_t %s[%d] = {\n%s\n};\n' % (
        comment, name, len(values), '\n'.join(rows))


HEAD = '''/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Written by libretro/tests/generate-sse-reciprocal.py: change that. */
#ifndef I386_TCG_SSE_RECIPROCAL_H
#define I386_TCG_SSE_RECIPROCAL_H

#include <stdint.h>

/* RCPSS, RCPPS, RSQRTSS and RSQRTPS as the console's Pentium III has them.
 * They are approximations out of a table in the chip, 12 bits good, and no
 * two makes have the same one: a game that plays recorded inputs through
 * its physics comes out elsewhere with the exact quotient, or an AMD
 * host's. Neither the rounding mode nor denormals-are-zero matter, and no
 * exception flag is raised. */

'''

TAIL = '''
/* float32 bits in, float32 bits out */
static inline uint32_t sse_p3_rcp(uint32_t a)
{
    uint32_t sign = a & 0x80000000u, e = (a >> 23) & 0xff;

    if (e == 0xff) {
        return a & 0x7fffff ? a | 0x400000 : sign; /* a NaN quiet; 1/inf */
    }
    if (e == 0) {
        return sign | 0x7f800000; /* zero, and what is as good as zero */
    }
    if (e >= 253) {
        return sign; /* too small for a normal number */
    }
    return sign | (253 - e) << 23 |
           (uint32_t)sse_rcp_table[(a >> 12) & 0x7ff] << 8;
}

static inline uint32_t sse_p3_rsqrt(uint32_t a)
{
    uint32_t e = (a >> 23) & 0xff;

    if (e == 0xff && (a & 0x7fffff)) {
        return a | 0x400000;
    }
    if (e == 0) {
        return (a & 0x80000000u) | 0x7f800000;
    }
    if (a & 0x80000000u) {
        return 0xffc00000; /* the default NaN */
    }
    if (e == 0xff) {
        return 0;
    }
    /* the exponent's low bit and the mantissa's 10 high ones */
    return ((380 - e) >> 1) << 23 |
           (uint32_t)sse_rsqrt_table[(a >> 13) & 0x7ff] << 8;
}

#endif
'''


def text():
    return (HEAD + table('sse_rcp_table', reciprocal(),
                         '2 / x, by the 11 high bits of the mantissa') +
            '\n' + table('sse_rsqrt_table', square_root(2) + square_root(4),
                         'even exponents, then odd ones') + TAIL)


if __name__ == '__main__':
    path = Path(sys.argv[1]) / 'target/i386/tcg/sse-reciprocal.h'
    path.write_text(text(), newline='\n')
