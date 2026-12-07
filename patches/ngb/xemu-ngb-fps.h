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
 * What it counts in whole runs does not, nor what it takes for granted
 * about a run: the pads are read, a character's action is run and the
 * tasks of the game's events and cutscenes run on 60 runs a second only,
 * a character on a laid-out path keeps its last sixtieth's place between,
 * the camera steps along a laid-out path on those runs,
 * the essence counter's flash is timed in sixtieths, whether a character
 * is hit is asked (a cutscene is played whole sixtieths, at the game's
 * own speed), an arrow flies a run's share of its way, one that flies goes forward by a run's
 * share of its speed, a prompt is looked
 * for and the screen's text is stepped on those runs, the counters of
 * xemu-ngb-fps-code.asm count on
 * those, a pose between two frames of a motion is worked out against
 * where the character is now, and a fall adds to a step what that step
 * is worth. docs/ngb-unlocked-fps.md has what is done and what is not.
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

enum { NGB_FPS_UNKNOWN = -1, NGB_FPS_ORIGINAL = 0, NGB_FPS_PATCHED = 1,
       NGB_FPS_EARLIER = 2 };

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

/* What a fall adds to a step, a step being 60/fps of the game's: the
 * game's three constants (0.006, 0.03, 0.012) times that squared, as the
 * bytes of the floats, for 90 and for 120. */
static const unsigned char ngb_fps_fall[2][12] = {
    { 0x3e, 0xc3, 0x2e, 0x3b, 0x0d, 0x74, 0x5a, 0x3c, 0x3e, 0xc3, 0xae, 0x3b },
    { 0xa6, 0x9b, 0xc4, 0x3a, 0x8f, 0xc2, 0xf5, 0x3b, 0xa6, 0x9b, 0x44, 0x3b }
};

/* Are all of these places the game's own bytes (patched 0) or the
 * patch's (1)? -1 when one cannot be read. */
static int ngb_fps_sites_are(NgbRead read, void *opaque,
                             const NgbFpsSite *sites, unsigned count,
                             int patched)
{
    unsigned char bytes[16];
    unsigned i;

    for (i = 0; i < count; i++) {
        if (!read(opaque, sites[i].address, bytes, sites[i].size)) {
            return -1;
        }
        if (memcmp(bytes, patched ? sites[i].patched : sites[i].original,
                   sites[i].size)) {
            return 0;
        }
    }
    return 1;
}

static int ngb_fps_site_is_earlier(unsigned long address)
{
    unsigned i;

    for (i = 0; i < NGB_FPS_EARLIER_SITES; i++) {
        if (ngb_fps_earlier_sites[i].address == address) {
            return 1;
        }
    }
    return 0;
}

/* Is the code from one address up to another the code of
 * xemu-ngb-fps-code.h? */
static int ngb_fps_code_is(NgbRead read, void *opaque, unsigned long from,
                           unsigned long to)
{
    unsigned char bytes[64];

    while (from < to) {
        unsigned n = to - from > sizeof(bytes) ? (unsigned)sizeof(bytes)
                                               : (unsigned)(to - from);

        if (!read(opaque, from, bytes, n) ||
            memcmp(bytes, ngb_fps_code + (from - NGB_FPS_BASE), n)) {
            return 0;
        }
        from += n;
    }
    return 1;
}

/* What the game's code is: its own, the patch's, an earlier version of
 * the patch's, or none of them - this build of the game and nothing else
 * is touched. */
static int ngb_fps_state(NgbRead read, void *opaque)
{
    static const unsigned char init[15] = {
        0xf3, 0x0f, 0x11, 0x05, 0x8c, 0x98, 0xdb, 0x00,     /* movss [speed],xmm0 */
        0xc6, 0x05, 0xda, 0x9a, 0xdb, 0x00, 0x3c            /* mov byte [runs],60 */
    };
    unsigned char bytes[15];
    unsigned i;

    if (!read(opaque, NGB_INIT, bytes, sizeof(init)) ||
        memcmp(bytes, init, sizeof(init))) {
        return NGB_FPS_UNKNOWN;
    }
    if (ngb_fps_sites_are(read, opaque, ngb_fps_sites, NGB_FPS_SITES, 0) == 1) {
        return ngb_fps_sites_are(read, opaque, ngb_fps_earlier_sites,
                                 NGB_FPS_EARLIER_SITES, 0) == 1
               ? NGB_FPS_ORIGINAL : NGB_FPS_UNKNOWN;
    }
    if (ngb_fps_sites_are(read, opaque, ngb_fps_sites, NGB_FPS_SITES, 1) == 1) {
        /* the one place of the first version that is not one of these */
        if (ngb_fps_sites_are(read, opaque, ngb_fps_earlier_sites, 1, 0) != 1) {
            return NGB_FPS_UNKNOWN;
        }
        /* these places with other code behind them: a version that had
         * them all and other routines */
        return ngb_fps_code_is(read, opaque, NGB_FPS_BASE, NGB_FPS_CODE) &&
               ngb_fps_code_is(read, opaque, NGB_FPS_PADS, NGB_FPS_INCUT) &&
               ngb_fps_code_is(read, opaque, NGB_FPS_PADS3,
                               NGB_FPS_BASE + NGB_FPS_CODE_SIZE)
               ? NGB_FPS_PATCHED : NGB_FPS_EARLIER;
    }
    /* an earlier version: all it had (the first so many places), none of
     * what came after */
    for (i = 0; i < 31; i++) {
        unsigned had = i == 30 ? NGB_FPS_SITES_THIRTY_FIFTH :
                       i == 29 ? NGB_FPS_SITES_THIRTY_FOURTH :
                       i == 28 ? NGB_FPS_SITES_THIRTY_THIRD :
                       i == 27 ? NGB_FPS_SITES_THIRTY_SECOND :
                       i == 26 ? NGB_FPS_SITES_THIRTY_FIRST :
                       i == 25 ? NGB_FPS_SITES_THIRTIETH :
                       i == 24 ? NGB_FPS_SITES_TWENTY_NINTH :
                       i == 23 ? NGB_FPS_SITES_TWENTY_EIGHTH :
                       i == 22 ? NGB_FPS_SITES_TWENTY_SEVENTH :
                       i == 21 ? NGB_FPS_SITES_TWENTY_SIXTH :
                       i == 20 ? NGB_FPS_SITES_TWENTY_FIFTH :
                       i == 19 ? NGB_FPS_SITES_TWENTY_FOURTH :
                       i == 18 ? NGB_FPS_SITES_TWENTY_THIRD :
                       i == 17 ? NGB_FPS_SITES_TWENTY_SECOND :
                       i == 16 ? NGB_FPS_SITES_TWENTY_FIRST :
                       i == 15 ? NGB_FPS_SITES_TWENTIETH :
                       i == 14 ? NGB_FPS_SITES_NINETEENTH :
                       i == 13 ? NGB_FPS_SITES_SEVENTEENTH :
                       i == 12 ? NGB_FPS_SITES_FIFTEENTH :
                       i == 11 ? NGB_FPS_SITES_FOURTEENTH :
                       i == 10 ? NGB_FPS_SITES_THIRTEENTH :
                       i == 9 ? NGB_FPS_SITES_TWELFTH :
                       i == 8 ? NGB_FPS_SITES_ELEVENTH :
                       i == 7 ? NGB_FPS_SITES_TENTH :
                       i == 6 ? NGB_FPS_SITES_NINTH :
                       i == 5 ? NGB_FPS_SITES_SEVENTH :
                       i == 4 ? NGB_FPS_SITES_SIXTH :
                       i == 3 ? NGB_FPS_SITES_FIFTH :
                       i == 2 ? NGB_FPS_SITES_FOURTH :
                       i ? NGB_FPS_SITES_THIRD : NGB_FPS_SITES_SECOND;

        /* (the twenty-ninth had three places the later ones leave alone,
         * the thirty-fourth two) */
        if ((i == 24
             ? ngb_fps_sites_are(read, opaque, ngb_fps_sites,
                                 NGB_FPS_GONE_AT, 1) == 1 &&
               ngb_fps_sites_are(read, opaque, ngb_fps_gone,
                                 NGB_FPS_GONE, 1) == 1 &&
               ngb_fps_sites_are(read, opaque,
                                 ngb_fps_sites + NGB_FPS_GONE_AT + NGB_FPS_GONE,
                                 had - NGB_FPS_GONE_AT - NGB_FPS_GONE, 1) == 1
             : i == 29
             ? ngb_fps_sites_are(read, opaque, ngb_fps_sites,
                                 NGB_FPS_GONE2_AT, 1) == 1 &&
               ngb_fps_sites_are(read, opaque, ngb_fps_gone2,
                                 NGB_FPS_GONE2, 1) == 1 &&
               ngb_fps_sites_are(read, opaque,
                                 ngb_fps_sites + NGB_FPS_GONE2_AT + NGB_FPS_GONE2,
                                 had - NGB_FPS_GONE2_AT - NGB_FPS_GONE2, 1) == 1
             : ngb_fps_sites_are(read, opaque, ngb_fps_sites, had, 1) == 1) &&
            ngb_fps_sites_are(read, opaque, ngb_fps_sites + had,
                              NGB_FPS_SITES - had, 0) == 1) {
            return ngb_fps_sites_are(read, opaque, ngb_fps_earlier_sites, 1, 0) == 1
                   ? NGB_FPS_EARLIER : NGB_FPS_UNKNOWN;
        }
    }
    if (ngb_fps_sites_are(read, opaque, ngb_fps_earlier_sites,
                          NGB_FPS_EARLIER_SITES, 1) != 1) {
        return NGB_FPS_UNKNOWN;
    }
    for (i = 0; i < NGB_FPS_SITES; i++) {
        if (!ngb_fps_site_is_earlier(ngb_fps_sites[i].address) &&
            ngb_fps_sites_are(read, opaque, &ngb_fps_sites[i], 1, 0) != 1) {
            return NGB_FPS_UNKNOWN;
        }
    }
    return NGB_FPS_EARLIER;
}

/* Is pc inside a place that apply or restore rewrites (where the code
 * must not be changed under the processor)? */
static int ngb_fps_pc_inside(unsigned long pc)
{
    unsigned i;

    if (pc >= NGB_FPS_BASE && pc < NGB_FPS_BASE + NGB_FPS_CODE_SIZE) {
        return 1;
    }
    for (i = 0; i < NGB_FPS_SITES; i++) {
        if (pc >= ngb_fps_sites[i].address &&
            pc < ngb_fps_sites[i].address + ngb_fps_sites[i].size) {
            return 1;
        }
    }
    for (i = 0; i < NGB_FPS_EARLIER_SITES; i++) {
        if (pc >= ngb_fps_earlier_sites[i].address &&
            pc < ngb_fps_earlier_sites[i].address +
                 ngb_fps_earlier_sites[i].size) {
            return 1;
        }
    }
    return 0;
}

/* The rate the guest is at now: 0 the game's own, 90 or 120, or -1 when
 * what is there is not one of them. */
static int ngb_fps_current(NgbRead read, void *opaque)
{
    unsigned char rate[4], speed[4], want[4], runs, cut = 0;
    int state = ngb_fps_state(read, opaque);
    unsigned fps;

    if (state == NGB_FPS_UNKNOWN || state == NGB_FPS_EARLIER ||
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
    if (!ngb_fps_rate_valid(fps) || rate[1] || rate[2] || rate[3]) {
        return -1;
    }
    if (read(opaque, NGB_FPS_INCUT, &cut, 1) && cut) {
        /* a cutscene: the code has the game at its own speed meanwhile */
        ngb_fps_speed(0, want);
        runs = (unsigned char)(runs == 60 ? fps : 0);
    }
    if (runs != fps || memcmp(speed, want, 4) ||
        !read(opaque, NGB_FPS_SPEED, speed, 4) || memcmp(speed, want, 4)) {
        return -1;
    }
    ngb_fps_speed(fps, want);
    if (!read(opaque, NGB_FPS_RSPEED, speed, 4) || memcmp(speed, want, 4)) {
        return -1;
    }
    return (int)fps;
}

/* Bring the guest to fps (0: the game's own); what the first version of
 * the patch wrote is taken out first. The caller has seen that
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
    if (state == NGB_FPS_EARLIER) {
        /* whichever earlier version it is: each place that is not the
         * game's own is one it rewrote */
        unsigned char zero[NGB_FPS_CODE_SIZE];
        unsigned first = ngb_fps_sites_are(read, opaque, ngb_fps_earlier_sites,
                                           NGB_FPS_EARLIER_SITES, 1) == 1;

        for (i = 0; first && i < NGB_FPS_EARLIER_SITES; i++) {
            if (!write(opaque, ngb_fps_earlier_sites[i].address,
                       ngb_fps_earlier_sites[i].original,
                       ngb_fps_earlier_sites[i].size)) {
                return 0;
            }
        }
        for (i = 0; !first && i < NGB_FPS_SITES; i++) {
            /* the places it did not have are the game's own already */
            if (!write(opaque, ngb_fps_sites[i].address,
                       ngb_fps_sites[i].original, ngb_fps_sites[i].size)) {
                return 0;
            }
        }
        memset(zero, 0, sizeof(zero));
        if (!write(opaque, NGB_FPS_BASE, zero, sizeof(zero))) {
            return 0;
        }
        state = NGB_FPS_ORIGINAL;
    }
    if (fps) {
        if (state == NGB_FPS_ORIGINAL) {
            if (!write(opaque, NGB_FPS_BASE, ngb_fps_code, NGB_FPS_CODE_SIZE)) {
                return 0;
            }
        }
        word[0] = (unsigned char)fps;
        word[1] = word[2] = word[3] = 0;
        if (!write(opaque, NGB_FPS_RATE, word, 4)) {
            return 0;
        }
        ngb_fps_speed(fps, word);
        if (!write(opaque, NGB_FPS_SPEED, word, 4) ||
            !write(opaque, NGB_FPS_FALL, ngb_fps_fall[fps == 120], 12) ||
            !write(opaque, NGB_FPS_RSPEED, word, 4) ||
            !write(opaque, NGB_FPS_RFALL, ngb_fps_fall[fps == 120], 12)) {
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
        if (!write(opaque, NGB_FPS_BASE, zero, sizeof(zero))) {
            return 0;
        }
    }
    ngb_fps_speed(fps, word);
    runs = (unsigned char)(fps ? fps : 60);
    return write(opaque, NGB_SPEED, word, 4) && write(opaque, NGB_RUNS, &runs, 1);
}

#endif
