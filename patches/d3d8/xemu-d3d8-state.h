/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Patch Manager > Skip Redundant Render State: the forms of four function
 * heads of the XDK's Direct3D 8 library (not the link-time-optimised
 * build), and their rewriting in place.
 *
 * D3DDevice_SetMaterial (and its like: a block of dwords copied into the
 * device, one dirty bit set) and D3DDevice_SetTransform copy what they are
 * given and mark it dirty whether or not it is what the device has. The
 * games of one studio set the same material before most draws; every such
 * call makes the library work out lighting again and send the state to the
 * GPU again. The rewritten heads compare first, and copy and mark only
 * from the first dword that differs - in the bytes the original head had,
 * so nothing else in the image moves.
 *
 * The forms are told from the code itself, wherever the game's linker put
 * it: builds 3911 to 4627 have the first form of each, 4721 to 5849 the
 * second (seen in 3925, 4928 and 5849). A head that is not exactly one of
 * them is left alone.
 *
 * No allocation, no state: C89, for the core and for the test alike.
 */
#ifndef XEMU_D3D8_STATE_H
#define XEMU_D3D8_STATE_H

#include <stddef.h>
#include <string.h>

enum {
    XEMU_D3D8_COPY_A = 1,   /* device pointer in EAX, flags at [EAX+8] */
    XEMU_D3D8_COPY_B,       /* flags a global */
    XEMU_D3D8_XFORM_A,
    XEMU_D3D8_XFORM_B,
    XEMU_D3D8_SITE_MAX = 68 /* the longest head */
};

static int xemu_d3d8_eq(const unsigned char *p, const char *hex)
{
    /* hex: two digits a byte, "??" for any */
    for (; *hex; hex += 2, p++) {
        unsigned v = 0;
        int i;

        if (hex[0] == '?') {
            continue;
        }
        for (i = 0; i < 2; i++) {
            char c = hex[i];

            v = v * 16 + (unsigned)(c <= '9' ? c - '0' : c - 'a' + 10);
        }
        if (*p != v) {
            return 0;
        }
    }
    return 1;
}

static void xemu_d3d8_put(unsigned char *out, const char *hex)
{
    for (; *hex; hex += 2, out++) {
        unsigned v = 0;
        int i;

        if (hex[0] == '?') {
            continue;
        }
        for (i = 0; i < 2; i++) {
            char c = hex[i];

            v = v * 16 + (unsigned)(c <= '9' ? c - '0' : c - 'a' + 10);
        }
        *out = (unsigned char)v;
    }
}

/*
 * The head at section[at], if it is one of the forms in the direction
 * asked for (filter: an original head, to be rewritten; else a rewritten
 * one, to be put back): its other form in out, its kind in *kind, and its
 * length returned. 0: it is not.
 */
static size_t xemu_d3d8_state_site(const unsigned char *section, size_t len,
                                   size_t at, int filter,
                                   unsigned char *out, int *kind)
{
    const unsigned char *p = section + at;
    size_t left = len - at;
    size_t i;

    /* COPY_A, 38 bytes and 10 of padding:
     *   mov eax,[dev]; push esi; mov esi,[esp+8]; push edi;
     *   lea edi,[eax+off]; mov ecx,n; rep movsd;
     *   mov ecx,[eax+8]; or ecx,bit; pop edi; mov [eax+8],ecx; pop esi;
     *   ret 4
     * becomes, in 42:
     *   ...; lea edi,[eax+off]; push n; pop ecx; repe cmpsd; je done;
     *   sub esi,4; sub edi,4; inc ecx; rep movsd; or dword [eax+8],bit;
     *   done: pop edi; pop esi; ret 4 */
    if (left >= 48 && p[0] == 0xa1) {
        unsigned char pad = filter ? p[38] : p[42];
        size_t pads = filter ? 38 : 42;
        int ok = pad == 0x90 || pad == 0xcc;

        for (i = pads; ok && i < 48; i++) {
            ok = p[i] == pad;
        }
        if (ok && filter &&
            xemu_d3d8_eq(p, "a1????????568b742408578db8????????"
                            "b9??000000f3a58b480883c9??5f8948085ec20400") &&
            p[18] >= 1 && p[18] < 0x80) {
            memcpy(out, p, 17);
            xemu_d3d8_put(out + 17, "6a??59f3a7740d83ee0483ef0441f3a5"
                                    "834808??5f5ec20400");
            out[18] = p[18];
            out[36] = p[29];
            memset(out + 42, pad, 6);
            *kind = XEMU_D3D8_COPY_A;
            return 48;
        }
        if (ok && !filter &&
            xemu_d3d8_eq(p, "a1????????568b742408578db8????????"
                            "6a??59f3a7740d83ee0483ef0441f3a5"
                            "834808??5f5ec20400") &&
            p[18] >= 1 && p[18] < 0x80) {
            memcpy(out, p, 17);
            xemu_d3d8_put(out + 17, "b9??000000f3a58b480883c9??5f8948085ec20400");
            out[18] = p[18];
            out[29] = p[36];
            memset(out + 38, pad, 10);
            *kind = XEMU_D3D8_COPY_A;
            return 48;
        }
    }
    /* COPY_B, 48 bytes:
     *   push esi; mov esi,[esp+8]; push edi; mov edi,[dev]; add edi,off;
     *   mov ecx,n; rep movsd; mov ecx,[flags]; or ecx,bits; pop edi;
     *   mov [flags],ecx; pop esi; ret 4
     * becomes, in 48:
     *   ...; add edi,off; push n; pop ecx; repe cmpsd; je done;
     *   mov eax,[esi-4]; mov [edi-4],eax; rep movsd;
     *   or dword [flags],bits; done: pop edi; pop esi; ret 4 */
    if (left >= 48 && p[0] == 0x56) {
        if (filter &&
            xemu_d3d8_eq(p, "568b742408578b3d????????81c7????????"
                            "b9??000000f3a58b0d????????81c9????????"
                            "5f890d????????5ec20400") &&
            p[19] >= 1 && p[19] < 0x80 && !memcmp(p + 27, p + 40, 4)) {
            memcpy(out, p, 18);
            xemu_d3d8_put(out + 18, "6a??59f3a774128b46fc8947fcf3a5"
                                    "810d????????????????5f5ec20400");
            out[19] = p[19];
            memcpy(out + 35, p + 27, 4);
            memcpy(out + 39, p + 33, 4);
            *kind = XEMU_D3D8_COPY_B;
            return 48;
        }
        if (!filter &&
            xemu_d3d8_eq(p, "568b742408578b3d????????81c7????????"
                            "6a??59f3a774128b46fc8947fcf3a5"
                            "810d????????????????5f5ec20400") &&
            p[19] >= 1 && p[19] < 0x80) {
            memcpy(out, p, 18);
            xemu_d3d8_put(out + 18, "b9??000000f3a58b0d????????81c9????????"
                                    "5f890d????????5ec20400");
            out[19] = p[19];
            memcpy(out + 27, p + 35, 4);
            memcpy(out + 33, p + 39, 4);
            memcpy(out + 40, p + 35, 4);
            *kind = XEMU_D3D8_COPY_B;
            return 48;
        }
    }
    /* XFORM_A, 58 bytes, then the projection's own work, which the
     * other states jump over to "pop edi; pop esi; pop ebx; ret 8":
     *   mov eax,[esp+4]; mov edx,[esp+8]; push ebx; mov ebx,[dev];
     *   push esi; push edi; lea edi,[eax+k]; shl edi,6; add edi,ebx;
     *   mov ecx,16; mov esi,edx; rep movsd; mov ecx,[eax*4+bits];
     *   mov esi,[ebx+8]; or esi,ecx; cmp eax,1; mov [ebx+8],esi; jne end
     * becomes, in 58:
     *   push ebx; mov ebx,[dev]; push esi; push edi; lea esi,[esp+16];
     *   lodsd; mov esi,[esi]; mov edx,esi; lea edi,[eax+k]; shl edi,6;
     *   add edi,ebx; push 16; pop ecx; repe cmpsd; je same;
     *   push [esi-4]; pop [edi-4]; rep movsd; mov ecx,[eax*4+bits];
     *   or [ebx+8],ecx; same: dec eax; jne end
     * (EAX, ECX and ESI are written before they are read in what
     * follows, in every build seen; the two checks below hold it to
     * that code.) */
    if (left >= 58 + 8 && (p[0] == 0x8b || p[0] == 0x53)) {
        int is = filter ?
            xemu_d3d8_eq(p, "8b4424048b542408538b1d????????56578d78??"
                            "c1e70603fbb9100000008bf2f3a58b0c85????????"
                            "8b73080bf183f8018973080f85????????") :
            xemu_d3d8_eq(p, "538b1d????????56578d742410ad8b368bd68d78??"
                            "c1e70603fb6a1059f3a77412ff76fc8f47fcf3a5"
                            "8b0c85????????094b08480f85????????");

        if (is && xemu_d3d8_eq(p + 58, "d942??be0000803f")) {
            unsigned long rel = (unsigned long)p[54] | (unsigned long)p[55] << 8 |
                                (unsigned long)p[56] << 16 |
                                (unsigned long)p[57] << 24;
            size_t end = at + 58 + (size_t)rel;

            if (rel < 0x1000 && end + 6 <= len &&
                xemu_d3d8_eq(section + end, "5f5e5bc20800")) {
                if (filter) {
                    xemu_d3d8_put(out, "538b1d????????56578d742410ad8b368bd68d78??"
                                       "c1e70603fb6a1059f3a77412ff76fc8f47fcf3a5"
                                       "8b0c85????????094b08480f85????????");
                    memcpy(out + 3, p + 11, 4);     /* dev */
                    out[20] = p[19];                /* k */
                    memcpy(out + 44, p + 37, 4);    /* bits */
                } else {
                    xemu_d3d8_put(out, "8b4424048b542408538b1d????????56578d78??"
                                       "c1e70603fbb9100000008bf2f3a58b0c85????????"
                                       "8b73080bf183f8018973080f85????????");
                    memcpy(out + 11, p + 3, 4);
                    out[19] = p[20];
                    memcpy(out + 37, p + 44, 4);
                }
                memcpy(out + 54, p + 54, 4);
                *kind = XEMU_D3D8_XFORM_A;
                return 58;
            }
        }
    }
    /* XFORM_B, 68 bytes, the same with the flags a global:
     *   mov eax,[esp+4]; mov edx,[esp+8]; push ebx; mov ebx,[dev];
     *   push esi; mov ecx,eax; shl ecx,6; push edi;
     *   lea edi,[ecx+ebx+off]; mov ecx,16; mov esi,edx; rep movsd;
     *   mov esi,[flags]; mov ecx,[eax*4+bits]; or esi,ecx; cmp eax,1;
     *   mov [flags],esi; jne end
     * becomes, in 65 and three NOPs:
     *   push ebx; mov ebx,[dev]; push esi; push edi; lea esi,[esp+16];
     *   lodsd; mov esi,[esi]; mov edx,esi; mov edi,eax; shl edi,6;
     *   lea edi,[edi+ebx+off]; push 16; pop ecx; repe cmpsd; je same;
     *   push [esi-4]; pop [edi-4]; rep movsd; mov ecx,[eax*4+bits];
     *   or [flags],ecx; nop; nop; nop; same: dec eax; jne end */
    if (left >= 68 + 8 && (p[0] == 0x8b || p[0] == 0x53)) {
        int is = filter ?
            (xemu_d3d8_eq(p, "8b4424048b542408538b1d????????568bc8c1e10657"
                             "8dbc19????????b9100000008bf2f3a58b35????????"
                             "8b0c85????????0bf183f8018935????????"
                             "0f85????????") &&
             !memcmp(p + 40, p + 58, 4)) :
            xemu_d3d8_eq(p, "538b1d????????56578d742410ad8b368bd68bf8"
                            "c1e7068dbc1f????????6a1059f3a77418"
                            "ff76fc8f47fcf3a58b0c85????????090d????????"
                            "909090480f85????????");

        if (is && xemu_d3d8_eq(p + 68, "d942??be0000803f")) {
            unsigned long rel = (unsigned long)p[64] | (unsigned long)p[65] << 8 |
                                (unsigned long)p[66] << 16 |
                                (unsigned long)p[67] << 24;
            size_t end = at + 68 + (size_t)rel;

            if (rel < 0x1000 && end + 6 <= len &&
                xemu_d3d8_eq(section + end, "5f5e5bc20800")) {
                if (filter) {
                    xemu_d3d8_put(out, "538b1d????????56578d742410ad8b368bd68bf8"
                                       "c1e7068dbc1f????????6a1059f3a77418"
                                       "ff76fc8f47fcf3a58b0c85????????090d????????"
                                       "909090480f85????????");
                    memcpy(out + 3, p + 11, 4);     /* dev */
                    memcpy(out + 26, p + 25, 4);    /* off */
                    memcpy(out + 48, p + 47, 4);    /* bits */
                    memcpy(out + 54, p + 40, 4);    /* flags */
                } else {
                    xemu_d3d8_put(out, "8b4424048b542408538b1d????????568bc8c1e10657"
                                       "8dbc19????????b9100000008bf2f3a58b35????????"
                                       "8b0c85????????0bf183f8018935????????"
                                       "0f85????????");
                    memcpy(out + 11, p + 3, 4);
                    memcpy(out + 25, p + 26, 4);
                    memcpy(out + 47, p + 48, 4);
                    memcpy(out + 40, p + 54, 4);
                    memcpy(out + 58, p + 54, 4);
                }
                memcpy(out + 64, p + 64, 4);
                *kind = XEMU_D3D8_XFORM_B;
                return 68;
            }
        }
    }
    return 0;
}

#endif
