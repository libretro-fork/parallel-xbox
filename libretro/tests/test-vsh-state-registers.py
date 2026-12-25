# SPDX-License-Identifier: LGPL-2.1-or-later
"""A vertex state program has all its registers: r11, r12 (o0) and A0.

python test-vsh-state-registers.py CHECKOUT [CC]
"""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
lib = root / 'deps/nv2a_vsh_cpu/src'
code = r'''
#include <stdio.h>
#include <string.h>
#include "nv2a_vsh_emulator.h"
#define CHECK(x, text) do { if (!(x)) { \
    puts("FAIL: " text); return 1; } } while (0)

/* MAC operation op of the A input (swizzle xyzw, or x of all) */
static void mac(uint32_t *w, unsigned op, unsigned type, unsigned reg,
                unsigned constant, int relative, int scalar)
{
    unsigned swizzle = scalar ? 0 : 0x1B; /* xyzw */

    memset(w, 0, 16);
    w[1] = op << 21 | constant << 13 | swizzle;
    if (type == 2) {
        w[1] |= reg << 9; /* v */
    }
    w[2] = (type == 1 ? reg : 0) << 28 | type << 26;
    w[3] = (relative ? 2u : 0);
}
static void to_temp(uint32_t *w, unsigned reg)
{
    w[3] |= 15u << 24 | reg << 20;
}
static void to_constant(uint32_t *w, unsigned reg)
{
    w[3] |= 15u << 12 | reg << 3;
}
static void to_output(uint32_t *w, unsigned reg)
{
    w[3] |= 15u << 12 | 1u << 11 | reg << 3;
}
enum { MOV = 1, ARL = 13, R = 1, V = 2, C = 3 };

static float c[194][4]; /* one of guard on each side */
static bool dirty[194];
static int run(uint32_t w[][4], unsigned n, float x)
{
    Nv2aVshCPUXVSSExecutionState s;
    Nv2aVshExecutionState e;
    Nv2aVshProgram p;
    float v0[4] = { x, 2, 3, 4 };
    int ok;

    w[n - 1][3] |= 1; /* final */
    if (nv2a_vsh_parse_program(&p, w[0], n) != NV2AVPR_SUCCESS) {
        return 0;
    }
    memset(&s, 0, sizeof(s));
    e = nv2a_vsh_emu_initialize_xss_execution_state(&s, c[1]);
    memcpy(s.input_regs, v0, sizeof(v0));
    memset(dirty, 0, sizeof(dirty));
    nv2a_vsh_emu_execute_track_context_writes(&e, &p, dirty + 1);
    ok = !dirty[0] && !dirty[193];
    nv2a_vsh_program_destroy(&p);
    return ok;
}

int main(void)
{
    uint32_t w[8][4];
    unsigned i, k;

    for (i = 0; i < 194; i++) {
        for (k = 0; k < 4; k++) {
            c[i][k] = 1000.f * (float)i + (float)k;
        }
    }
    /* c[A0 + 90], A0 from v0.x */
    mac(w[0], ARL, V, 0, 0, 0, 1);
    mac(w[1], MOV, C, 0, 90, 1, 0);
    to_constant(w[1], 5);
    CHECK(run(w, 2, 7.f), "a program with ARL does not run");
    CHECK(c[1 + 5][0] == 98000.f && c[1 + 5][3] == 98003.f,
          "ARL leaves the address register at 0");
    CHECK(dirty[1 + 5], "a written constant is not marked");
    /* r11, kept across an ARL */
    mac(w[0], MOV, V, 0, 0, 0, 0);
    to_temp(w[0], 11);
    mac(w[1], ARL, V, 0, 0, 0, 1);
    mac(w[2], MOV, R, 11, 0, 0, 0);
    to_constant(w[2], 6);
    CHECK(run(w, 3, 9.f) && c[1 + 6][0] == 9.f && c[1 + 6][1] == 2.f &&
          c[1 + 6][2] == 3.f && c[1 + 6][3] == 4.f,
          "r11 does not keep its value");
    /* an index that leads out of the constants */
    for (i = 0; i < 4; i++) {
        static const float x[4] = { 1e30f, -1e30f, 500.f, -500.f };

        mac(w[0], ARL, V, 0, 0, 0, 1);
        mac(w[1], MOV, C, 0, 90, 1, 0);
        to_constant(w[1], 7);
        CHECK(run(w, 2, x[i]) &&
              c[1 + 7][0] == (x[i] > 0 ? 192000.f : 1000.f),
              "an index is not held to the constants");
    }
    /* r12 is o0 */
    mac(w[0], MOV, V, 0, 0, 0, 0);
    to_output(w[0], 0);
    mac(w[1], MOV, R, 12, 0, 0, 0);
    to_constant(w[1], 8);
    CHECK(run(w, 2, 5.f) && c[1 + 8][0] == 5.f && c[1 + 8][3] == 4.f,
          "r12 is not o0");
    /* a constant there is not: nothing written, nothing ended */
    mac(w[0], MOV, V, 0, 0, 0, 0);
    to_constant(w[0], 192);
    CHECK(run(w, 1, 5.f) && c[193][0] == 193000.f,
          "a constant past the last is written");
    puts("PASS: state programs have r11, r12 and the address register");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='vsh-state-registers-') as d:
    test, exe = Path(d) / 'test.c', Path(d) / 'test.exe'
    test.write_text(code)
    subprocess.run([cc, '-O1', '-g', '-std=gnu11', '-fno-strict-aliasing',
                    '-Wall'] + sys.argv[3:] + ['-I' + str(lib), str(test)] +
                   [str(p) for p in sorted(lib.glob('*.c'))] +
                   ['-lm', '-o', str(exe)], check=True)
    sys.exit(1 if subprocess.run([str(exe)]).returncode else 0)
