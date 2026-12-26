/*
 * Geforce NV2A PGRAPH Direct3D 11 renderer: the generators' shader source
 * as its front has it (shaders.c, and the tests that want the same)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_D3D11_POINTS_H
#define HW_XBOX_NV2A_PGRAPH_D3D11_POINTS_H

#include "qemu/mstring.h"

/* Direct3D draws a point one pixel wide and has no point coordinates. A
 * point is drawn as an instance of four vertices instead (draw.c): the
 * vertex stage moves each to its corner of the point's square, and hands
 * the corner on as the coordinates the pixel stage reads for a sprite,
 * which the NV2A puts in place of texture coordinate set 3. */
static inline MString *points_as_quads(MString *src, bool vertex, bool sprite)
{
    static const char at[] = "  gl_Position = oPos;\n";
    static const char coord[] = "gl_PointCoord";
    const char *s = mstring_get_str(src), *p, *last = NULL;
    MString *out;

    if (!vertex) {
        out = mstring_new();
        while ((p = strstr(s, coord))) {
            mstring_append_fmt(out, "%.*s", (int)(p - s), s);
            mstring_append(out, "vtxT3.xy");
            s = p + sizeof(coord) - 1;
        }
        mstring_append(out, s);
        mstring_unref(src);
        return out;
    }
    for (p = s; (p = strstr(p, at)); p++) {
        last = p;
    }
    if (!last) {
        return src;
    }
    out = mstring_from_fmt("%.*s", (int)(last - s), s);
    mstring_append_fmt(
        out,
        "  {\n"
#ifdef PGRAPH_D3D9
        /* no bits in shader model 3 */
        "    float pn = float(gl_VertexIndex);\n"
        "    vec2 pc = vec2(pn - 2.0 * floor(pn * 0.5), floor(pn * 0.5));\n"
#else
        "    vec2 pc = vec2(float(gl_VertexIndex & 1),\n"
        "                   float((gl_VertexIndex >> 1) & 1));\n"
#endif
        "    oPos.xy += (pc - vec2(0.5)) * 2.0 * max(oPts.x, 1.0) * oPos.w /\n"
        "               (surfaceSize * pointScale);\n"
        "%s"
        "  }\n",
        sprite ? "    vtxT3 = vec4(pc, 1.0, 1.0);\n" : "");
    mstring_append(out, last);
    mstring_unref(src);
    return out;
}

static inline MString *source_replace(MString *src, const char *what,
                               const char *with)
{
    const char *s = mstring_get_str(src), *p = strstr(s, what);
    MString *out;

    if (!p) {
        return src;
    }
    out = mstring_from_fmt("%.*s%s%s", (int)(p - s), s, with,
                           p + strlen(what));
    mstring_unref(src);
    return out;
}

#endif
