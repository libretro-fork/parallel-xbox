#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Patch Manager > Ninja Gaiden Black - Unlocked FPS: what is written into
the game, and that it is taken out again to the byte.

  test-ngb-fps.py CHECKOUT [CC]

patches/ngb/xemu-ngb-fps.h works on the guest through two callbacks; here
they are an array. The code of xemu-ngb-fps-code.h is the assembly of
xemu-ngb-fps-code.asm (nasm, when there is one); a game that is not this
build is left alone; 120 and 90 are what the guest reads back as; each
patched place calls a routine of the code, is NOPs, or reads a word of the
code's data in place of the game's constant; OFF leaves the memory as it
was before anything was applied - also when what was applied is an earlier
version of the patch, as a state saved with it has it. (rom/ngb-fps.asm
runs the code.)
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
static const unsigned long entries[68] = {
    NGB_FPS_PADS, NGB_FPS_ACTION, NGB_FPS_MOTION_EAX, NGB_FPS_MOTION_ESI,
    NGB_FPS_STOP_EAX, NGB_FPS_STOP_ESI, NGB_FPS_TASK, NGB_FPS_PLACE,
    NGB_FPS_CAMERA, NGB_FPS_ESSENCE, NGB_FPS_PROMPT, NGB_FPS_TEXT,
    NGB_FPS_REACT, NGB_FPS_TURN, NGB_FPS_TILT, NGB_FPS_LOOK,
    NGB_FPS_FLY, NGB_FPS_HITS, NGB_FPS_OBJECTS,
    NGB_FPS_SHOT, NGB_FPS_FADE,
    NGB_FPS_COUNT, NGB_FPS_SIXTY, NGB_FPS_ENDED,
    NGB_FPS_FASTEST, NGB_FPS_FASTEST_X, NGB_FPS_WAITS,
    NGB_FPS_INPUTS, NGB_FPS_MODES,
    0x1fa2e2ul, 0x1fa982ul, 0x15fa1ul,   /* (the twelve in padding) */
    0xeb872ul, 0xf3791ul, 0xf45b2ul,
    0xdd661ul, 0xdff71ul, 0xe3ce1ul, 0xe57e1ul, 0xe78b1ul, 0xe6951ul,
    NGB_FPS_GOING, NGB_FPS_GOING_1, NGB_FPS_GOING_2,
    NGB_FPS_TIMED, NGB_FPS_TICK, NGB_FPS_STRUCK, 0x257a71ul, 0x258991ul, 0x25a0a1ul, 0x25e571ul, 0x260481ul,
    0x2634d1ul,
    0x265081ul, 0x265491ul, 0x26a0f1ul, 0x26c931ul, 0x272271ul, 0x274b91ul, 0x27c6e1ul, 0x283711ul, NGB_FPS_EASE, 0x286c91ul, 0x28f901ul, 0x290841ul, 0x2924a1ul, 0x2941f1ul, 0x295b21ul };
/* the game's own bytes, the first version's or these, in all its places */
static void fill(int which)
{
    unsigned i;
    for (i = 0; i < NGB_FPS_EARLIER_SITES; i++)
        memcpy(mem + ngb_fps_earlier_sites[i].address, which == 2 ?
               ngb_fps_earlier_sites[i].patched : ngb_fps_earlier_sites[i].original,
               ngb_fps_earlier_sites[i].size);
    for (i = 0; i < NGB_FPS_SITES; i++)
        if (which != 2 || !ngb_fps_site_is_earlier(ngb_fps_sites[i].address))
            memcpy(mem + ngb_fps_sites[i].address, which == 1 ?
                   ngb_fps_sites[i].patched : ngb_fps_sites[i].original,
                   ngb_fps_sites[i].size);
}
int main(int argc, char **argv)
{
    static const unsigned char init[15] = { 0xf3, 0x0f, 0x11, 0x05, 0x8c, 0x98,
        0xdb, 0x00, 0xc6, 0x05, 0xda, 0x9a, 0xdb, 0x00, 0x3c };
    static const unsigned char one[4] = { 0, 0, 0x80, 0x3f };
    static const unsigned char half[4] = { 0, 0, 0, 0x3f };
    static const unsigned char quarter_fall[4] = { 0xa6, 0x9b, 0xc4, 0x3a };
    unsigned char *before;
    unsigned i, j, k;

    if (argc > 1) {                         /* the code, for the comparison */
        FILE *f = fopen(argv[1], "wb");
        fwrite(ngb_fps_code, 1, NGB_FPS_CODE_SIZE, f);
        fclose(f);
    }
    mem = calloc(1, SIZE); before = malloc(SIZE);
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_UNKNOWN);     /* not the game */
    assert(!ngb_fps_set(rd, wr, NULL, 120) && !writes);
    memcpy(mem + NGB_INIT, init, sizeof(init));
    fill(0);
    memcpy(mem + NGB_SPEED, one, 4); mem[NGB_RUNS] = 60;
    memcpy(before, mem, SIZE);
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_ORIGINAL);
    assert(ngb_fps_current(rd, NULL) == 0);
    assert(!ngb_fps_set(rd, wr, NULL, 100) && !writes);     /* not a rate */

    assert(ngb_fps_set(rd, wr, NULL, 120));
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_PATCHED);
    assert(ngb_fps_current(rd, NULL) == 120);
    assert(!memcmp(mem + NGB_SPEED, half, 4) && mem[NGB_RUNS] == 120);
    assert(!memcmp(mem + NGB_FPS_BASE, ngb_fps_code, NGB_FPS_CODE - NGB_FPS_BASE));
    assert(!memcmp(mem + NGB_FPS_CODE + 32, ngb_fps_code + (NGB_FPS_CODE + 32 - NGB_FPS_BASE),
                   NGB_FPS_INCUT - NGB_FPS_CODE - 32));
    assert(!memcmp(mem + NGB_FPS_PADS3, ngb_fps_code + (NGB_FPS_PADS3 - NGB_FPS_BASE),
                   NGB_FPS_BASE + NGB_FPS_CODE_SIZE - NGB_FPS_PADS3));
    /* the rate's speed and fall words, to come back to after a cutscene */
    assert(!mem[NGB_FPS_INCUT] && !memcmp(mem + NGB_FPS_RSPEED, mem + NGB_FPS_SPEED, 4) &&
           !memcmp(mem + NGB_FPS_RFALL, mem + NGB_FPS_FALL, 12));
    assert(!memcmp(mem + NGB_FPS_SPEED, half, 4));
    assert(!memcmp(mem + NGB_FPS_FALL, quarter_fall, 4));   /* 0.006 / 4 */
    for (i = 0; i < NGB_FPS_SITES; i++) {
        const NgbFpsSite *s = &ngb_fps_sites[i];
        const unsigned char *p = mem + s->address;
        unsigned long to = p[1] | p[2] << 8 | p[3] << 16 | (unsigned long)p[4] << 24;
        if (!memcmp(s->original, s->patched, s->size))  /* a place no longer */
            continue;                                   /* rewritten */
        if (s->original[0] == 0xcc) {       /* a routine in the padding after a */
            for (j = 0; j < s->size; j++)   /* function, the header's page being full */
                assert(s->original[j] == 0xcc);
            assert(s->size <= 15);
            if (p[s->size - 1] != 0xc3) {   /* (or it goes on in the next) */
                assert(i + 1 < NGB_FPS_SITES && s[1].original[0] == 0xcc && p[s->size - 5] == 0xe9);
                to = p[s->size - 4] | p[s->size - 3] << 8 | p[s->size - 2] << 16 |
                     (unsigned long)p[s->size - 1] << 24;
                assert(((to + s->address + s->size) & 0xfffffffful) == s[1].address);
            }
            continue;
        }
        if (p[0] == 0xe8) {                 /* a call to a routine, then NOPs */
            to = (to + s->address + 5) & 0xfffffffful;
            for (j = 0; j < 68 && entries[j] != to; j++) {}
            assert(j < 68);
            j = 5;
            if (to == NGB_FPS_TASK) {       /* and the game's jump past the task */
                assert(p[5] == 0x75 && s->address + 7 + p[6] == 0x30ca8cul);
                j = 7;
            }
            for (; j < s->size; j++)
                assert(p[j] == 0x90 ||      /* (or the two the call displaced, */
                       (s->address == 0x1483c0ul &&        /* in shorter forms) */
                        !memcmp(p + 5, "\x8b\xfe\x52", 3)) ||
                       (s->address == 0x3ffddul &&         /* (the step left in */
                        !memcmp(p + 5, "\x0f\x28\xc8", 3)));  /* xmm1) */
        } else if (p[0] == 0xe9) {          /* a jump through a routine that */
            const unsigned char *r;         /* ends in the jump it replaces */
            unsigned long on;
            to = (to + s->address + 5) & 0xfffffffful;
            assert(to == NGB_FPS_FLY && s->size == 5 && s->original[0] == 0xe9);
            on = s->original[1] | s->original[2] << 8 | s->original[3] << 16 |
                 (unsigned long)s->original[4] << 24;
            on = (on + s->address + 5) & 0xfffffffful;
            for (r = mem + to; *r != 0xe9; r++) assert(r < mem + NGB_FPS_CODE + NGB_FPS_CODE_SIZE);
            to = r[1] | r[2] << 8 | r[3] << 16 | (unsigned long)r[4] << 24;
            assert(((to + (unsigned long)(r - mem) + 5) & 0xfffffffful) == on);
        } else if (s->address == 0x14e6e7ul) {  /* a count put to 0 and a thing noted in */
            assert(s->size == 8 &&              /* shorter forms, past the call after them */
                   !memcmp(p, "\x83\x26\x00\x89\x46\xfc\xeb\x05", 8) &&
                   s[1].address == 0x14e6eful && mem[0x14e6ef] == 0xe8);
        } else if (p[0] == 0x90) {          /* a jump that is not taken */
            assert(s->size == 2 && p[1] == 0x90 && s->original[0] == 0x74);
        } else {                            /* movss xmm, [a word of the fall's] */
            to = p[4] | p[5] << 8 | p[6] << 16 | (unsigned long)p[7] << 24;
            assert(s->size == 8 && !memcmp(p, s->original, 4) && p[0] == 0xf3 &&
                   to >= NGB_FPS_FALL && to < NGB_FPS_FALL + 12 && !(to & 3));
        }
        assert(ngb_fps_pc_inside(s->address + s->size - 1));
        for (j = 0; j < NGB_FPS_SITES &&    /* (unless the next place follows) */
             ngb_fps_sites[j].address != s->address + s->size; j++) {}
        assert((j < NGB_FPS_SITES) == ngb_fps_pc_inside(s->address + s->size));
    }
    assert(ngb_fps_pc_inside(NGB_FPS_CODE + 0x20) && !ngb_fps_pc_inside(0x30c9d0));
    {   /* a cutscene's wait for the blank its run is due at sleeps (the
         * game's SleepEx at 0x32b013, called by the routine at 0xd8f81,
         * called by the one at 0xf7e01, called by the code): turning on the
         * spot it starved the game's other threads, and the game stopped
         * after a movie */
        const unsigned char *nap = mem + 0xd8f81ul, *wait = mem + 0xf7e01ul;
        const unsigned char *c = mem + NGB_FPS_BASE;
        unsigned long to;
        int found = 0;
        for (j = 0; j + 5 <= 15 && !found; j++) {
            to = nap[j + 1] | nap[j + 2] << 8 | nap[j + 3] << 16 | (unsigned long)nap[j + 4] << 24;
            found = nap[j] == 0xe8 && ((to + 0xd8f81ul + j + 5) & 0xfffffffful) == 0x32b013ul;
        }
        assert(found);
        for (found = 0, j = 0; j + 5 <= 14 && !found; j++) {
            to = wait[j + 1] | wait[j + 2] << 8 | wait[j + 3] << 16 | (unsigned long)wait[j + 4] << 24;
            found = wait[j] == 0xe8 && ((to + 0xf7e01ul + j + 5) & 0xfffffffful) == 0xd8f81ul;
        }
        assert(found);
        for (found = 0, j = 0x3b; j < 0xa3 && !found; j++) {
            to = c[j + 1] | c[j + 2] << 8 | c[j + 3] << 16 | (unsigned long)c[j + 4] << 24;
            found = c[j] == 0xe8 && ((to + NGB_FPS_BASE + j + 5) & 0xfffffffful) == 0xf7e01ul &&
                    c[j + 5] == 0x78;   /* js back to the read of the blanks */
        }
        assert(found);
    }
    {   /* a hit read between whole runs waits for the next: the read at
         * 0x29307 goes through the code to the routine at 0x252841, which
         * keeps a hit that waits or jumps to the game's read at 0x2a750;
         * and between whole runs the routine the hits' question goes to
         * marks one (0x252ab1, 0x255041). The game reads who hit a
         * character every run and forgets it by the next, and what it does
         * about it is done on whole runs: the hits read on the others
         * were lost */
        const unsigned char *c = mem + NGB_FPS_STRUCK, *t = mem + 0x252841ul;
        const unsigned char *h = mem + NGB_FPS_HITS, *w = mem + 0x252ab1ul, *m = mem + 0x255041ul;
        unsigned long to;
        to = mem[0x29308] | mem[0x29309] << 8 | mem[0x2930a] << 16 | (unsigned long)mem[0x2930b] << 24;
        assert(mem[0x29307] == 0xe8 && ((to + 0x2930cul) & 0xfffffffful) == NGB_FPS_STRUCK);
        assert(!memcmp(c, "\xa1\x9c\x9e\xdb\x00\xe9", 6));           /* mov eax,[0xdb9e9c]; jmp */
        to = c[6] | c[7] << 8 | c[8] << 16 | (unsigned long)c[9] << 24;
        assert(((to + NGB_FPS_STRUCK + 10) & 0xfffffffful) == 0x252841ul);
        assert(!memcmp(t, "\xd0\xa8\x06\x06\x00\x00\x0f\x83", 8) && t[12] == 0xc3);  /* shr byte [eax+0x606],1; jnc */
        to = t[8] | t[9] << 8 | t[10] << 16 | (unsigned long)t[11] << 24;
        assert(((to + 0x252841ul + 12) & 0xfffffffful) == 0x2a750ul);
        assert(h[13] == 0xe9);                                          /* after cmp byte [whole],0; jne 0x15fb0 */
        to = h[14] | h[15] << 8 | h[16] << 16 | (unsigned long)h[17] << 24;
        assert(((to + NGB_FPS_HITS + 18) & 0xfffffffful) == 0x252ab1ul);
        assert(!memcmp(w, "\xa1\x9c\x9e\xdb\x00\x05\x00\x06\x00\x00\xe9", 11));   /* mov eax,[0xdb9e9c]; add eax,0x600; jmp */
        assert(!memcmp(m, "\x80\x38\x02\x0f\x93\x40\x06\x83\xc8\xff\xc3", 11));   /* cmp byte [eax],2; setae [eax+6]; or eax,-1; ret */
    }
    {   /* the tasks run on whole runs are three: the code's question goes on,
         * for the third, in the routine at 0x25ea21 (what a level has
         * happen, 0x297250: each thing's count of frames and what it does
         * at them, twice as soon at 120) */
        const unsigned char *h = mem + NGB_FPS_CODE + 0x1bc, *m = mem + NGB_FPS_CODE + 0x1a5;
        const unsigned char *r = mem + 0x25ea21ul;
        unsigned long to;
        assert(!memcmp(h, "\x3d\x90\xf5\x2d\x00\x74\x09\x3d\xe0\xbe\x1d\x00\x74\x02\xeb\xd9\x85\xe4\xc3", 19));
        to = m[1] | m[2] << 8 | m[3] << 16 | (unsigned long)m[4] << 24;
        assert(m[0] == 0xe9 && ((to + NGB_FPS_CODE + 0x1a5 + 5) & 0xfffffffful) == 0x25ea21ul);
        assert(!memcmp(r, "\x3d\x50\x72\x29\x00\x74\x03\x39\xc0\xc3\x85\xe4\xc3", 13));
    }
    {   /* the effects that are routines of their own go on on whole runs:
         * the call at 0xf8eb7 goes to the routine at 0x260481, which goes
         * on to the game's 0x327b10 when the run is one */
        const unsigned char *r = mem + 0x260481ul;
        unsigned long to;
        to = mem[0xf8eb8] | mem[0xf8eb9] << 8 | mem[0xf8eba] << 16 | (unsigned long)mem[0xf8ebb] << 24;
        assert(mem[0xf8eb7] == 0xe8 && ((to + 0xf8ebcul) & 0xfffffffful) == 0x260481ul);
        to = r[2] | r[3] << 8 | r[4] << 16 | (unsigned long)r[5] << 24;
        assert(r[0] == 0x80 && r[1] == 0x3d && to == NGB_FPS_CODE + 4 && !r[6]);
        to = r[9] | r[10] << 8 | r[11] << 16 | (unsigned long)r[12] << 24;
        assert(r[7] == 0x0f && r[8] == 0x85 && ((to + 0x260481ul + 13) & 0xfffffffful) == 0x327b10ul && r[13] == 0xc3);
    }
    {   /* the camera's shakes are stepped on whole runs: the calls at 0x40f21
         * and 0x41065 go to the routine at 0x25e571, which goes on to the
         * game's 0x429b0 when the run is one. A shake counts its frames to
         * its length and steps its turn by its period there: at 120 it was
         * over in half the time and twice as quick */
        const unsigned char *r = mem + 0x25e571ul;
        unsigned long to;
        to = mem[0x40f22] | mem[0x40f23] << 8 | mem[0x40f24] << 16 | (unsigned long)mem[0x40f25] << 24;
        assert(mem[0x40f21] == 0xe8 && ((to + 0x40f26ul) & 0xfffffffful) == 0x25e571ul);
        to = mem[0x41066] | mem[0x41067] << 8 | mem[0x41068] << 16 | (unsigned long)mem[0x41069] << 24;
        assert(mem[0x41065] == 0xe8 && ((to + 0x4106aul) & 0xfffffffful) == 0x25e571ul);
        to = r[2] | r[3] << 8 | r[4] << 16 | (unsigned long)r[5] << 24;
        assert(r[0] == 0x80 && r[1] == 0x3d && to == NGB_FPS_CODE + 4 && !r[6]);  /* cmp byte [whole],0 */
        to = r[9] | r[10] << 8 | r[11] << 16 | (unsigned long)r[12] << 24;
        assert(r[7] == 0x0f && r[8] == 0x85 && ((to + 0x25e571ul + 13) & 0xfffffffful) == 0x429b0ul && r[13] == 0xc3);
    }
    {   /* how long a character's shape has touched the same thing is counted
         * on whole runs: the call at 0x14e6ef goes to the routine at
         * 0x25a0a1, which notes the thing and counts when the run is one.
         * The shape's size grows by the count (0x14e720): twice as fast at
         * 120 */
        const unsigned char *r = mem + 0x25a0a1ul;
        unsigned long to;
        to = mem[0x14e6f0] | mem[0x14e6f1] << 8 | mem[0x14e6f2] << 16 | (unsigned long)mem[0x14e6f3] << 24;
        assert(mem[0x14e6ef] == 0xe8 && ((to + 0x14e6f4ul) & 0xfffffffful) == 0x25a0a1ul);
        to = r[5] | r[6] << 8 | r[7] << 16 | (unsigned long)r[8] << 24;
        assert(!memcmp(r, "\x89\x46\xfc\x80\x3d", 5) && to == NGB_FPS_CODE + 4 && !r[9] &&
               !memcmp(r + 10, "\x74\x02\xff\x06\xc3", 5));
    }
    {   /* the motion a character goes on in when one is over is asked on
         * whole runs: the call at 0x2af61 goes to the routine at 0x258991,
         * which goes on to the game's 0x2b280 when the run is one. Asked on
         * a run between two, before the motion it waits in was put (that
         * is on whole runs: 0x2af5c), the answer was the motion before:
         * he lay down again at the end of getting up */
        const unsigned char *r = mem + 0x258991ul;
        unsigned long to;
        to = mem[0x2af62] | mem[0x2af63] << 8 | mem[0x2af64] << 16 | (unsigned long)mem[0x2af65] << 24;
        assert(mem[0x2af61] == 0xe8 && ((to + 0x2af66ul) & 0xfffffffful) == 0x258991ul);
        to = r[2] | r[3] << 8 | r[4] << 16 | (unsigned long)r[5] << 24;
        assert(r[0] == 0x80 && r[1] == 0x3d && to == NGB_FPS_CODE + 4 && !r[6]);  /* cmp byte [whole],0 */
        to = r[9] | r[10] << 8 | r[11] << 16 | (unsigned long)r[12] << 24;
        assert(r[7] == 0x0f && r[8] == 0x85 && ((to + 0x258991ul + 13) & 0xfffffffful) == 0x2b280ul && r[13] == 0xc3);
    }
    {   /* what a character that is not his decides is run on whole runs:
         * the call at 0x2af6b goes to the routine at 0x257a71, which goes
         * on to the game's 0x112f0 when the run is one. It counts its
         * waits and takes its chances once each time it is run */
        const unsigned char *r = mem + 0x257a71ul;
        unsigned long to;
        to = mem[0x2af6c] | mem[0x2af6d] << 8 | mem[0x2af6e] << 16 | (unsigned long)mem[0x2af6f] << 24;
        assert(mem[0x2af6b] == 0xe8 && ((to + 0x2af70ul) & 0xfffffffful) == 0x257a71ul);
        to = r[2] | r[3] << 8 | r[4] << 16 | (unsigned long)r[5] << 24;
        assert(r[0] == 0x80 && r[1] == 0x3d && to == NGB_FPS_CODE + 4 && !r[6]);  /* cmp byte [whole],0 */
        to = r[9] | r[10] << 8 | r[11] << 16 | (unsigned long)r[12] << 24;
        assert(r[7] == 0x0f && r[8] == 0x85 && ((to + 0x257a71ul + 13) & 0xfffffffful) == 0x112f0ul && r[13] == 0xc3);
    }
    assert(ngb_fps_set(rd, wr, NULL, 90) && ngb_fps_current(rd, NULL) == 90);
    assert(mem[NGB_RUNS] == 90 && mem[NGB_SPEED + 3] == 0x3f && mem[NGB_SPEED] == 0xab);
    /* the game sets its speed again (a new scene): not the rate any more,
     * and brought back to it */
    memcpy(mem + NGB_SPEED, one, 4); mem[NGB_RUNS] = 60;
    assert(ngb_fps_current(rd, NULL) == -1);
    assert(ngb_fps_set(rd, wr, NULL, 90) && ngb_fps_current(rd, NULL) == 90);
    /* a cutscene: the code has the game at its own speed and says so; that
     * is the rate still, and only with its say */
    memcpy(mem + NGB_SPEED, one, 4); mem[NGB_RUNS] = 60;
    memcpy(mem + NGB_FPS_SPEED, one, 4); mem[NGB_FPS_INCUT] = 1;
    assert(ngb_fps_current(rd, NULL) == 90);
    mem[NGB_RUNS] = 90;
    assert(ngb_fps_current(rd, NULL) == -1);
    mem[NGB_RUNS] = 60; mem[NGB_FPS_INCUT] = 0;
    assert(ngb_fps_current(rd, NULL) == -1);
    assert(ngb_fps_set(rd, wr, NULL, 90) && ngb_fps_current(rd, NULL) == 90);
    /* a patched place that is neither: nothing is touched */
    mem[ngb_fps_sites[2].address + 1] ^= 4; writes = 0;
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_UNKNOWN && !ngb_fps_set(rd, wr, NULL, 0) && !writes);
    mem[ngb_fps_sites[2].address + 1] ^= 4;
    assert(ngb_fps_set(rd, wr, NULL, 0) && ngb_fps_current(rd, NULL) == 0);
    assert(!memcmp(before, mem, SIZE));                     /* as it was */
    /* what the first version wrote, as a state saved with it has it: known,
     * not a rate of this one, and taken out whole on the way to any setting */
    fill(2);
    memset(mem + NGB_FPS_CODE, 0xa5, NGB_FPS_EARLIER_CODE_SIZE);
    mem[NGB_FPS_RATE] = 120; mem[NGB_FPS_RATE + 1] = mem[NGB_FPS_RATE + 2] = mem[NGB_FPS_RATE + 3] = 0;
    memcpy(mem + NGB_SPEED, half, 4); mem[NGB_RUNS] = 120;
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_EARLIER && ngb_fps_current(rd, NULL) == -1);
    assert(ngb_fps_pc_inside(ngb_fps_earlier_sites[0].address));
    assert(ngb_fps_set(rd, wr, NULL, 0) && ngb_fps_current(rd, NULL) == 0);
    assert(!memcmp(before, mem, SIZE));
    fill(2);
    memset(mem + NGB_FPS_CODE, 0xa5, NGB_FPS_EARLIER_CODE_SIZE);
    assert(ngb_fps_set(rd, wr, NULL, 120) && ngb_fps_state(rd, NULL) == NGB_FPS_PATCHED);
    assert(ngb_fps_current(rd, NULL) == 120);
    assert(ngb_fps_set(rd, wr, NULL, 0) && !memcmp(before, mem, SIZE));
    /* the ground is looked for as far as the game looks for it: the three
     * places one version rewrote for that (a jump was a sixtieth short) are
     * the game's own at 120 */
    assert(ngb_fps_set(rd, wr, NULL, 120));
    for (i = 0; i < NGB_FPS_GONE; i++)
        assert(!memcmp(mem + ngb_fps_gone[i].address, ngb_fps_gone[i].original, ngb_fps_gone[i].size) &&
               memcmp(ngb_fps_gone[i].original, ngb_fps_gone[i].patched, ngb_fps_gone[i].size));
    /* what the follow camera is after is worked out every run, its eases
     * the speed's part of a sixtieth's: one version worked it out on whole
     * runs only, and in a fight it went half as far a sixtieth */
    for (i = 0; i < NGB_FPS_GONE2; i++)
        assert(!memcmp(mem + ngb_fps_gone2[i].address, ngb_fps_gone2[i].original, ngb_fps_gone2[i].size) &&
               memcmp(ngb_fps_gone2[i].original, ngb_fps_gone2[i].patched, ngb_fps_gone2[i].size));
    assert(ngb_fps_set(rd, wr, NULL, 0) && !memcmp(before, mem, SIZE));
    /* the second, third and fourth version: the first so many of the places */
    for (k = 0; k < 32; k++) {   /* (and the one that had them all, with other code) */
        unsigned had = k == 31 ? NGB_FPS_SITES : k == 30 ? NGB_FPS_SITES_THIRTY_FIFTH : k == 29 ? NGB_FPS_SITES_THIRTY_FOURTH : k == 28 ? NGB_FPS_SITES_THIRTY_THIRD : k == 27 ? NGB_FPS_SITES_THIRTY_SECOND : k == 26 ? NGB_FPS_SITES_THIRTY_FIRST : k == 25 ? NGB_FPS_SITES_THIRTIETH : k == 24 ? NGB_FPS_SITES_TWENTY_NINTH : k == 23 ? NGB_FPS_SITES_TWENTY_EIGHTH : k == 22 ? NGB_FPS_SITES_TWENTY_SEVENTH : k == 21 ? NGB_FPS_SITES_TWENTY_SIXTH : k == 20 ? NGB_FPS_SITES_TWENTY_FIFTH : k == 19 ? NGB_FPS_SITES_TWENTY_FOURTH : k == 18 ? NGB_FPS_SITES_TWENTY_THIRD : k == 17 ? NGB_FPS_SITES_TWENTY_SECOND : k == 16 ? NGB_FPS_SITES_TWENTY_FIRST : k == 15 ? NGB_FPS_SITES_TWENTIETH : k == 14 ? NGB_FPS_SITES_NINETEENTH : k == 13 ? NGB_FPS_SITES_SEVENTEENTH : k == 12 ? NGB_FPS_SITES_FIFTEENTH : k == 11 ? NGB_FPS_SITES_FOURTEENTH : k == 10 ? NGB_FPS_SITES_THIRTEENTH : k == 9 ? NGB_FPS_SITES_TWELFTH : k == 8 ? NGB_FPS_SITES_ELEVENTH : k == 7 ? NGB_FPS_SITES_TENTH : k == 6 ? NGB_FPS_SITES_NINTH : k == 5 ? NGB_FPS_SITES_SEVENTH : k == 4 ? NGB_FPS_SITES_SIXTH : k == 3 ? NGB_FPS_SITES_FIFTH : k == 2 ? NGB_FPS_SITES_FOURTH : k ? NGB_FPS_SITES_THIRD : NGB_FPS_SITES_SECOND;
        fill(0);
        for (i = 0; i < had; i++)
            memcpy(mem + ngb_fps_sites[i].address, ngb_fps_sites[i].patched, ngb_fps_sites[i].size);
        if (k == 24)                /* (the twenty-ninth: what it wrote in three more) */
            for (i = 0; i < NGB_FPS_GONE; i++)
                memcpy(mem + ngb_fps_gone[i].address, ngb_fps_gone[i].patched, ngb_fps_gone[i].size);
        if (k == 29)                /* (the thirty-fourth: what it wrote in two more) */
            for (i = 0; i < NGB_FPS_GONE2; i++)
                memcpy(mem + ngb_fps_gone2[i].address, ngb_fps_gone2[i].patched, ngb_fps_gone2[i].size);
        memset(mem + NGB_FPS_CODE, 0xa5, 200);
        mem[NGB_FPS_RATE] = 90; mem[NGB_FPS_RATE + 1] = mem[NGB_FPS_RATE + 2] = mem[NGB_FPS_RATE + 3] = 0;
        assert(ngb_fps_state(rd, NULL) == NGB_FPS_EARLIER && ngb_fps_current(rd, NULL) == -1);
        assert(ngb_fps_set(rd, wr, NULL, 0) && !memcmp(before, mem, SIZE));
        for (i = 0; i < had; i++)
            memcpy(mem + ngb_fps_sites[i].address, ngb_fps_sites[i].patched, ngb_fps_sites[i].size);
        if (k == 24)                /* (the twenty-ninth: what it wrote in three more) */
            for (i = 0; i < NGB_FPS_GONE; i++)
                memcpy(mem + ngb_fps_gone[i].address, ngb_fps_gone[i].patched, ngb_fps_gone[i].size);
        if (k == 29)                /* (the thirty-fourth: what it wrote in two more) */
            for (i = 0; i < NGB_FPS_GONE2; i++)
                memcpy(mem + ngb_fps_gone2[i].address, ngb_fps_gone2[i].patched, ngb_fps_gone2[i].size);
        assert(ngb_fps_set(rd, wr, NULL, 120) && ngb_fps_current(rd, NULL) == 120);
        assert(ngb_fps_set(rd, wr, NULL, 0) && !memcmp(before, mem, SIZE));
    }
    /* half of one and half of the other is neither */
    fill(2);
    memcpy(mem + ngb_fps_sites[2].address, ngb_fps_sites[2].patched, ngb_fps_sites[2].size);
    writes = 0;
    assert(ngb_fps_state(rd, NULL) == NGB_FPS_UNKNOWN && !ngb_fps_set(rd, wr, NULL, 0) && !writes);
    puts("test-ngb-fps: 120, 90, the earlier versions' and back to the game's own bytes");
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
