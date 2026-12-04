/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Ninja Gaiden Black (USA): the game at 90 or 120 frames a second.
 *
 * The game was made to run at more than one rate: every frame it runs its
 * tasks a whole number of times (once at 60 frames a second, twice where
 * it shows 30), and what a run of them moves is scaled by a speed it keeps
 * as a float (1.0), with the runs a second beside it as a byte (60) for
 * what it counts in seconds. With the console's vertical blank at the
 * rate asked for, the speed at 60 over it and the byte at it, a run of
 * the tasks is that part of a sixtieth of a second, and everything the
 * game scales by its speed keeps its pace.
 *
 * What it counts in whole runs does not: those counters are made to count
 * on 60 runs a second only (xemu-ngb-fps-code.asm), one place at a time.
 * docs/ngb-unlocked-fps.md has the list of what is done and what is not.
 *
 * No state is kept here: what is applied is read back from the guest, so
 * a state saved at one rate and loaded with another setting is brought to
 * the setting like any other frame.
 */
#ifndef XEMU_NGB_FPS_H
#define XEMU_NGB_FPS_H

#include <string.h>
#include "xemu-ngb-fps-code.h"

#define NGB_TITLE_ID   0x5443000dul
#define NGB_SPEED      0xdb988cul   /* float: what a run of the tasks is worth */
#define NGB_RUNS       0xdb9adaul   /* byte: runs a second */
#define NGB_INIT       0x167330ul   /* where the game sets the two */

typedef int (*NgbRead)(void *opaque, unsigned long address, void *data,
                       unsigned size);
typedef int (*NgbWrite)(void *opaque, unsigned long address,
                        const void *data, unsigned size);

enum { NGB_FPS_UNKNOWN = -1, NGB_FPS_ORIGINAL = 0, NGB_FPS_PATCHED = 1 };

static int ngb_fps_rate_valid(unsigned fps)
{
    return fps == 90 || fps == 120;
}

/* The speed for a rate, as the bytes of the float (little-endian). */
static void ngb_fps_speed(unsigned fps, unsigned char out[4])
{
    /* 1.0, 2/3, 0.5 */
    static const unsigned char one[4] = { 0x00, 0x00, 0x80, 0x3f };
    static const unsigned char two_thirds[4] = { 0xab, 0xaa, 0x2a, 0x3f };
    static const unsigned char half[4] = { 0x00, 0x00, 0x00, 0x3f };

    memcpy(out, fps == 120 ? half : fps == 90 ? two_thirds : one, 4);
}

/* Which of the two the game's code is, or neither: this build of the game
 * and nothing else is touched. */
static int ngb_fps_state(NgbRead read, void *opaque)
{
    static const unsigned char init[15] = {
        0xf3, 0x0f, 0x11, 0x05, 0x8c, 0x98, 0xdb, 0x00,     /* movss [speed],xmm0 */
        0xc6, 0x05, 0xda, 0x9a, 0xdb, 0x00, 0x3c            /* mov byte [runs],60 */
    };
    unsigned char bytes[15];
    unsigned i, original = 0, patched = 0;

    if (!read(opaque, NGB_INIT, bytes, sizeof(init)) ||
        memcmp(bytes, init, sizeof(init))) {
        return NGB_FPS_UNKNOWN;
    }
    for (i = 0; i < NGB_FPS_SITES; i++) {
        const NgbFpsSite *s = &ngb_fps_sites[i];

        if (!read(opaque, s->address, bytes, s->size)) {
            return NGB_FPS_UNKNOWN;
        }
        if (!memcmp(bytes, s->original, s->size)) {
            original++;
        } else if (!memcmp(bytes, s->patched, s->size)) {
            patched++;
        } else {
            return NGB_FPS_UNKNOWN;
        }
    }
    if (original == NGB_FPS_SITES) {
        return NGB_FPS_ORIGINAL;
    }
    return patched == NGB_FPS_SITES ? NGB_FPS_PATCHED : NGB_FPS_UNKNOWN;
}

/* Is pc inside a place that apply or restore rewrites (where the code
 * must not be changed under the processor)? */
static int ngb_fps_pc_inside(unsigned long pc)
{
    unsigned i;

    if (pc >= NGB_FPS_CODE && pc < NGB_FPS_CODE + NGB_FPS_CODE_SIZE) {
        return 1;
    }
    for (i = 0; i < NGB_FPS_SITES; i++) {
        if (pc >= ngb_fps_sites[i].address &&
            pc < ngb_fps_sites[i].address + ngb_fps_sites[i].size) {
            return 1;
        }
    }
    return 0;
}

/* The rate the guest is at now: 0 the game's own, 90 or 120, or -1 when
 * what is there is not one of them. */
static int ngb_fps_current(NgbRead read, void *opaque)
{
    unsigned char rate[4], speed[4], want[4], runs;
    int state = ngb_fps_state(read, opaque);
    unsigned fps;

    if (state == NGB_FPS_UNKNOWN ||
        !read(opaque, NGB_SPEED, speed, 4) || !read(opaque, NGB_RUNS, &runs, 1)) {
        return -1;
    }
    if (state == NGB_FPS_ORIGINAL) {
        ngb_fps_speed(0, want);
        return runs == 60 && !memcmp(speed, want, 4) ? 0 : -1;
    }
    if (!read(opaque, NGB_FPS_RATE, rate, 4)) {
        return -1;
    }
    fps = rate[0];
    ngb_fps_speed(fps, want);
    if (!ngb_fps_rate_valid(fps) || rate[1] || rate[2] || rate[3] ||
        runs != fps || memcmp(speed, want, 4)) {
        return -1;
    }
    return (int)fps;
}

/* Bring the guest to fps (0: the game's own). The caller has seen that
 * ngb_fps_state() is not NGB_FPS_UNKNOWN and that the processor is not
 * inside (ngb_fps_pc_inside). The code is in place before anything calls
 * it and called by nothing before it is taken away. */
static int ngb_fps_set(NgbRead read, NgbWrite write, void *opaque, unsigned fps)
{
    unsigned char word[4], runs;
    int state = ngb_fps_state(read, opaque);
    unsigned i;

    if (state == NGB_FPS_UNKNOWN || (fps && !ngb_fps_rate_valid(fps))) {
        return 0;
    }
    if (fps) {
        if (state == NGB_FPS_ORIGINAL) {
            if (!write(opaque, NGB_FPS_CODE, ngb_fps_code, NGB_FPS_CODE_SIZE)) {
                return 0;
            }
        }
        word[0] = (unsigned char)fps;
        word[1] = word[2] = word[3] = 0;
        if (!write(opaque, NGB_FPS_RATE, word, 4)) {
            return 0;
        }
        if (state == NGB_FPS_ORIGINAL) {
            for (i = 0; i < NGB_FPS_SITES; i++) {
                if (!write(opaque, ngb_fps_sites[i].address,
                           ngb_fps_sites[i].patched, ngb_fps_sites[i].size)) {
                    return 0;
                }
            }
        }
    } else if (state == NGB_FPS_PATCHED) {
        unsigned char zero[NGB_FPS_CODE_SIZE];

        for (i = 0; i < NGB_FPS_SITES; i++) {
            if (!write(opaque, ngb_fps_sites[i].address,
                       ngb_fps_sites[i].original, ngb_fps_sites[i].size)) {
                return 0;
            }
        }
        memset(zero, 0, sizeof(zero));
        if (!write(opaque, NGB_FPS_CODE, zero, sizeof(zero))) {
            return 0;
        }
    }
    ngb_fps_speed(fps, word);
    runs = (unsigned char)(fps ? fps : 60);
    return write(opaque, NGB_SPEED, word, 4) && write(opaque, NGB_RUNS, &runs, 1);
}

#endif
