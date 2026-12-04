/* SPDX-License-Identifier: GPL-2.0-or-later */
/* patches/d3d8/xemu-d3d8-state.h: the four function heads are told and
 * rewritten with any operands, come back byte for byte, and nothing that
 * is not exactly one of them is touched. (rom/d3d8-state.asm runs them.) */
#include <stdio.h>
#include <stdlib.h>
#include "patches/d3d8/xemu-d3d8-state.h"

static unsigned long rng = 0x2545f491ul;
static unsigned rnd(void)
{
    rng = rng * 1103515245ul + 12345ul;
    return (unsigned)(rng >> 16) & 0xff;
}

static const char *const original[] = {
    0,
    "a1????????568b742408578db8????????b9??000000f3a58b480883c9??5f8948085ec20400"
    "90909090909090909090",
    "568b742408578b3d????????81c7????????b9??000000f3a58b0d@@@@@@@@81c9????????"
    "5f890d@@@@@@@@5ec20400",
    "8b4424048b542408538b1d????????56578d78??c1e70603fbb9100000008bf2f3a5"
    "8b0c85????????8b73080bf183f8018973080f8530000000d942??be0000803f",
    "8b4424048b542408538b1d????????568bc8c1e106578dbc19????????b9100000008bf2f3a5"
    "8b35@@@@@@@@8b0c85????????0bf183f8018935@@@@@@@@0f8530000000d942??be0000803f"
};
static const size_t length[] = { 0, 48, 48, 58, 68 };

/* a head of the kind at buf, its operands random; the bytes that may be
 * anything are noted in any[] */
static size_t make(int kind, unsigned char *buf, unsigned char *any)
{
    const char *hex = original[kind];
    unsigned char twice[4];
    size_t n = 0;
    int have = 0, at = 0;

    for (; *hex; hex += 2, n++) {
        any[n] = hex[0] == '?' || hex[0] == '@';
        if (hex[0] == '?') {
            buf[n] = (unsigned char)rnd();
        } else if (hex[0] == '@') {     /* the same address both times */
            if (have < 4) {
                twice[have++] = (unsigned char)rnd();
                buf[n] = twice[have - 1];
            } else {
                buf[n] = twice[at++ & 3];
            }
        } else {
            char two[3];

            two[0] = hex[0];
            two[1] = hex[1];
            two[2] = 0;
            xemu_d3d8_put(buf + n, two);
        }
    }
    if (kind <= XEMU_D3D8_COPY_B) {
        /* the count of dwords: 1 to 127 */
        size_t count = kind == XEMU_D3D8_COPY_A ? 18 : 19;

        buf[count] = (unsigned char)(1 + rnd() % 127);
    } else {
        /* the other states' way out, 0x30 past the head */
        xemu_d3d8_put(buf + length[kind] + 0x30, "5f5e5bc20800");
    }
    return length[kind];
}

int main(void)
{
    static unsigned char sec[512], out[512], back[512], any[512], o[XEMU_D3D8_SITE_MAX];
    unsigned long heads = 0, refused = 0;
    int kind, round;

    for (kind = XEMU_D3D8_COPY_A; kind <= XEMU_D3D8_XFORM_B; kind++) {
        for (round = 0; round < 2000; round++) {
            size_t at = 16 + rnd() % 64, len, i, got;
            int k = 0, k2 = 0;

            memset(sec, 0xcc, sizeof(sec));
            len = make(kind, sec + at, any + at);
            got = xemu_d3d8_state_site(sec, sizeof(sec), at, 1, o, &k);
            if (got != len || k != kind) {
                printf("FAIL: kind %d not told (%lu, %d)\n", kind, (unsigned long)got, k);
                return 1;
            }
            memcpy(out, sec, sizeof(sec));
            memcpy(out + at, o, len);
            /* a rewritten head is not an original one, and comes back */
            if (xemu_d3d8_state_site(out, sizeof(out), at, 1, o, &k2) ||
                xemu_d3d8_state_site(sec, sizeof(sec), at, 0, o, &k2)) {
                printf("FAIL: kind %d told in the wrong direction\n", kind);
                return 1;
            }
            got = xemu_d3d8_state_site(out, sizeof(out), at, 0, o, &k2);
            memcpy(back, out, sizeof(out));
            memcpy(back + at, o, got);
            if (got != len || k2 != kind || memcmp(back, sec, sizeof(sec))) {
                printf("FAIL: kind %d does not come back\n", kind);
                return 1;
            }
            heads++;
            /* one byte of the code that is not an operand changed: not it */
            i = at + rnd() % len;
            if (!any[i] && !(kind <= XEMU_D3D8_COPY_B &&
                             i == at + (kind == XEMU_D3D8_COPY_A ? 18u : 19u))) {
                sec[i] ^= (unsigned char)(1u << (rnd() & 7));
                if (xemu_d3d8_state_site(sec, sizeof(sec), at, 1, o, &k)) {
                    printf("FAIL: kind %d told with byte %lu changed\n", kind,
                           (unsigned long)(i - at));
                    return 1;
                }
                refused++;
            }
        }
    }
    /* nothing is told at the end of a section, or in one too short */
    memset(sec, 0xcc, sizeof(sec));
    make(XEMU_D3D8_XFORM_B, sec + 16, any);
    if (xemu_d3d8_state_site(sec, 16 + 68 + 0x30, 16, 1, o, &kind) ||
        xemu_d3d8_state_site(sec, 16 + 40, 16, 1, o, &kind)) {
        printf("FAIL: a head told past the section's end\n");
        return 1;
    }
    printf("test-d3d8-state: %lu heads rewritten and put back byte for byte; "
           "%lu with one byte of their code changed left alone\n", heads, refused);
    return 0;
}
