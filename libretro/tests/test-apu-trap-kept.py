#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The sound chip's front end traps when a voice has ended, and says which
until the guest has read it: neither another voice that ended in the same
frame nor a method the guest writes before it takes the interrupt changes
that. The other voice traps in the next frame."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
vp = (root / 'hw/xbox/mcpx/apu/vp/vp.c').read_text()
regs = (root / 'hw/xbox/mcpx/apu/apu_regs.h').read_text()
start = vp.index('static void fe_method(')
body = vp[start:vp.index('    switch (method) {', start)]
idle = vp[vp.index('    case SE2FE_IDLE_VOICE:', start):
          vp.index('    default:', vp.index('    case SE2FE_IDLE_VOICE:', start))]
defines = '\n'.join(re.findall(
    r'^#\s*define (?:NV_PAPU_FE\w+|SE2FE_IDLE_VOICE) .*$', regs, re.M))
code = r'''
#include <stdint.h>
#include <stdio.h>
#define DPRINTF(...) ((void)0)
#define trace_mcpx_apu_method(m, a) ((void)0)
#define retro_atomic_store_relaxed_int(p, v) (*(p) = (v))
''' + defines + r'''
#ifndef SE2FE_IDLE_VOICE
#define SE2FE_IDLE_VOICE 0x8000
#endif
typedef struct { uint32_t regs[0x2000]; int set_irq; } MCPXAPUState;
static uint32_t apu_reg_r(MCPXAPUState *d, unsigned r) { return d->regs[r]; }
static void apu_reg_w(MCPXAPUState *d, unsigned r, uint32_t v)
{ d->regs[r] = v; }
''' + body + '''    (void)slot; (void)selected_handle; (void)list;
    switch (method) {
''' + idle + r'''    default:
        break;
    }
}
static MCPXAPUState s;
static int is(uint32_t method, uint32_t argument, const char *what)
{
    if (s.regs[NV_PAPU_FEDECMETH] != method ||
        s.regs[NV_PAPU_FEDECPARAM] != argument) {
        printf("FAIL: %s\n", what);
        return 1;
    }
    return 0;
}
int main(void)
{
    s.regs[NV_PAPU_FETFORCE1] = NV_PAPU_FETFORCE1_SE2FE_IDLE_VOICE;
    fe_method(&s, 0x120, 5);
    if (is(0x120, 5, "a method is not told")) return 1;
    fe_method(&s, SE2FE_IDLE_VOICE, 7);
    if (is(SE2FE_IDLE_VOICE, 7, "a trap says nothing")) return 1;
    fe_method(&s, SE2FE_IDLE_VOICE, 9);
    if (is(SE2FE_IDLE_VOICE, 7, "the second of two voices that ended took "
           "the first's place")) return 1;
    fe_method(&s, 0x120, 5);
    if (is(SE2FE_IDLE_VOICE, 7, "a method the guest wrote took a trap's "
           "place")) return 1;
    /* the guest is done with it; the other is in the list still */
    s.regs[NV_PAPU_FECTL] &= ~NV_PAPU_FECTL_FEMETHMODE;
    fe_method(&s, SE2FE_IDLE_VOICE, 9);
    if (is(SE2FE_IDLE_VOICE, 9, "the second voice is never told")) return 1;
    puts("PASS: a trap of the sound chip is the guest's to read");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    src, exe = Path(tmp) / 't.c', Path(tmp) / 't'
    src.write_text(code)
    subprocess.run([cc, '-std=gnu11', '-O1', '-Wall', '-Werror', str(src),
                    '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
