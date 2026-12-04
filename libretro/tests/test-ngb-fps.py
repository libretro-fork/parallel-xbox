#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Patch Manager > Ninja Gaiden Black - Unlocked FPS: what is written into
the game, and that it is taken out again to the byte.

  test-ngb-fps.py CHECKOUT [CC]

patches/ngb/xemu-ngb-fps.h works on the guest through two callbacks; here
they are an array. The code of xemu-ngb-fps-code.h is the assembly of
xemu-ngb-fps-code.asm (nasm, when there is one); a game that is not this
build is left alone; 120 and 90 are what the guest reads back as, each
patched place calls a routine of the code, and OFF leaves the memory as it
was before anything was applied. (rom/ngb-fps.asm runs the code.)
"""
import os, re, shutil, subprocess, sys, tempfile

HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "xemu-ngb-fps.h"
#define SIZE 0x1000000ul
static unsigned char *mem;
static unsigned long writes;
static int rd(void *o, unsigned long a, void *d, unsigned n)
{ (void)o; if (a + n > SIZE) return 0; memcpy(d, mem + a, n); return 1; }
static int wr(void *o, unsigned long a, const void *d, unsigned n)
{ (void)o; if (a + n > SIZE) return 0; memcpy(mem + a, d, n); writes++; return 1; }
static const unsigned long entries[5] = {
    NGB_FPS_CODE + 0x10, NGB_FPS_CODE + 0x40, NGB_FPS_CODE + 0x58,
    NGB_FPS_CODE + 0x70, NGB_FPS_CODE + 0x84 };
int main(int argc, char **argv)
{
    static const unsigned char init[15] = { 0xf3, 0x0f, 0x11, 0x05, 0x8c, 0x98,
        0xdb, 0x00, 0xc6, 0x05, 0xda, 0x9a, 0xdb, 0x00, 0x3c };
    static const unsigned char one[4] = { 0, 0, 0x80, 0x3f };
    static const unsigned char half[4] = { 0, 0, 0, 0x3f };
    unsigned char *before;
    unsigned i, j;

    if (argc > 1) {                         /* the code, for the comparison */
        FILE *f = fopen(argv[1], "wb");
        fwrite(ngb_fps_code, 1, NGB_FPS_CODE_SIZE, f);
        fclose(f);
    }
    mem = calloc(1, SIZE); before = malloc(SIZE);
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_UNKNOWN);     /* not the game */
    assert(!ngb_fps_set(rd, wr, NULL, 120) && !writes);
    memcpy(mem + NGB_INIT, init, sizeof(init));
    for (i = 0; i < NGB_FPS_SITES; i++)
        memcpy(mem + ngb_fps_sites[i].address, ngb_fps_sites[i].original,
               ngb_fps_sites[i].size);
    memcpy(mem + NGB_SPEED, one, 4); mem[NGB_RUNS] = 60;
    memcpy(before, mem, SIZE);
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_ORIGINAL);
    assert(ngb_fps_current(rd, NULL) == 0);
    assert(!ngb_fps_set(rd, wr, NULL, 100) && !writes);     /* not a rate */

    assert(ngb_fps_set(rd, wr, NULL, 120));
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_PATCHED);
    assert(ngb_fps_current(rd, NULL) == 120);
    assert(!memcmp(mem + NGB_SPEED, half, 4) && mem[NGB_RUNS] == 120);
    assert(!memcmp(mem + NGB_FPS_CODE + 12, ngb_fps_code + 12, NGB_FPS_CODE_SIZE - 12));
    for (i = 0; i < NGB_FPS_SITES; i++) {   /* a call to a routine, then NOPs */
        const unsigned char *p = mem + ngb_fps_sites[i].address;
        unsigned long to = ngb_fps_sites[i].address + 5 +
            (p[1] | p[2] << 8 | p[3] << 16 | (unsigned long)p[4] << 24);
        assert(p[0] == 0xe8);
        for (j = 0; j < 5 && entries[j] != (to & 0xfffffffful); j++) {}
        assert(j < 5);
        for (j = 5; j < ngb_fps_sites[i].size; j++) assert(p[j] == 0x90);
        assert(ngb_fps_pc_inside(ngb_fps_sites[i].address + ngb_fps_sites[i].size - 1));
        assert(!ngb_fps_pc_inside(ngb_fps_sites[i].address + ngb_fps_sites[i].size));
    }
    assert(ngb_fps_pc_inside(NGB_FPS_CODE + 0x20) && !ngb_fps_pc_inside(0x30c9d0));
    assert(ngb_fps_set(rd, wr, NULL, 90) && ngb_fps_current(rd, NULL) == 90);
    assert(mem[NGB_RUNS] == 90 && mem[NGB_SPEED + 3] == 0x3f && mem[NGB_SPEED] == 0xab);
    /* the game sets its speed again (a new scene): not the rate any more,
     * and brought back to it */
    memcpy(mem + NGB_SPEED, one, 4); mem[NGB_RUNS] = 60;
    assert(ngb_fps_current(rd, NULL) == -1);
    assert(ngb_fps_set(rd, wr, NULL, 90) && ngb_fps_current(rd, NULL) == 90);
    /* a patched place that is neither: nothing is touched */
    mem[ngb_fps_sites[2].address + 1] ^= 1; writes = 0;
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_UNKNOWN && !ngb_fps_set(rd, wr, NULL, 0) && !writes);
    mem[ngb_fps_sites[2].address + 1] ^= 1;
    assert(ngb_fps_set(rd, wr, NULL, 0) && ngb_fps_current(rd, NULL) == 0);
    assert(!memcmp(before, mem, SIZE));                     /* as it was */
    puts("test-ngb-fps: 120, 90 and back to the game's own bytes");
    return 0;
}
'''

def main():
    root = sys.argv[1]
    cc = sys.argv[2] if len(sys.argv) > 2 else 'cc'
    d = os.path.join(root, 'patches', 'ngb')
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, 't.c'); exe = os.path.join(t, 't'); out = os.path.join(t, 'h.bin')
        open(c, 'w').write(HARNESS)
        subprocess.check_call([cc, '-std=c89', '-pedantic', '-Wall', '-Wno-unused-function',
                               '-Werror', '-I', d, '-o', exe, c])
        subprocess.check_call([exe, out])
        if shutil.which('nasm'):
            asm = os.path.join(t, 'a.bin')
            subprocess.check_call(['nasm', '-f', 'bin', '-o', asm,
                                   os.path.join(d, 'xemu-ngb-fps-code.asm')])
            if open(asm, 'rb').read() != open(out, 'rb').read():
                sys.exit('test-ngb-fps: xemu-ngb-fps-code.h is not the assembly of xemu-ngb-fps-code.asm')
        else:
            print('test-ngb-fps: no nasm, the code was not assembled again')

if __name__ == '__main__':
    main()
