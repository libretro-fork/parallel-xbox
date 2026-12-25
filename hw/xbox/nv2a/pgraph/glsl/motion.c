/*
 * Geforce NV2A PGRAPH shader stages that write motion vectors
 *
 * For a renderer that draws for a temporal upscaler: the vertex stage is
 * run twice, as the draw has it and with the constants the same draw had
 * in the frame before, and the pixel stage writes the way back from the
 * first position to the second, in pixels, to a second target: what moved
 * right by two has -2, as the frontend's interface has it (libretro.h).
 * The stages are the generators' Vulkan flavour, rewritten here as text:
 *
 *   vertex    the block's members again behind them with prev_ before
 *             their names, then vec4 mvJitter (xy: the frame's sub-pixel
 *             offset in clip space); outputs at locations 13 (the
 *             position's xy in pixels and its w, and the w of the frame
 *             before) and 14 (the xy of the frame before): six components
 *             in the seven a geometry stage's inputs have left where a
 *             GPU takes 64, as Vulkan lets it
 *   geometry  the two passed through
 *   fragment  location 1: xy the motion in pixels
 *
 * A renderer fills prev_<member> from the matched draw and binds a second
 * colour target.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include <math.h>
#include "motion.h"

static void append_range(MString *out, const char *from, const char *to)
{
    mstring_append_fmt(out, "%.*s", (int)(to - from), from);
}

/* name of the member a line of a uniform block declares */
static bool member_name(const char *line, const char *end, char *name,
                        size_t size)
{
    const char *semi = memchr(line, ';', end - line), *e, *s;

    if (!semi) {
        return false;
    }
    e = semi;
    if (e > line && e[-1] == ']') {
        while (e > line && *e != '[') {
            e--;
        }
    }
    s = e;
    while (s > line && (g_ascii_isalnum(s[-1]) || s[-1] == '_')) {
        s--;
    }
    if (s == e || (size_t)(e - s) >= size) {
        return false;
    }
    memcpy(name, s, e - s);
    name[e - s] = 0;
    return true;
}

static MString *motion_vertex(MString *src)
{
    static const char block[] = "uniform VshUniforms {\n";
    static const char main_at[] = "void main() {\n";
    static const char pos_at[] = "  gl_Position = oPos;\n";
    const char *s = mstring_get_str(src);
    const char *b0 = strstr(s, block), *b1, *m0 = strstr(s, main_at), *m1;
    const char *line, *p, *pos = NULL;
    MString *out, *defs, *undefs, *reset, *body;
    char name[64];
    int depth = 0;

    if (!b0 || !m0) {
        return src;
    }
    b0 += sizeof(block) - 1;
    b1 = strstr(b0, "};\n");
    m1 = strrchr(m0, '}');
    for (p = m0; (p = strstr(p, pos_at)); p++) {
        pos = p;
    }
    if (!b1 || !m1 || !pos || b1 > m0) {
        return src;
    }
    /* the stage as a function, its position left in mvOut */
    body = mstring_new();
    append_range(body, m0 + sizeof(main_at) - 1, pos);
    mstring_append(body, "  mvOut = oPos;\n");
    append_range(body, pos + sizeof(pos_at) - 1, m1);

    defs = mstring_new();
    undefs = mstring_new();
    reset = mstring_new();
    out = mstring_new();
    /* the block's members again behind them, for the constants of the
     * frame before: the compiler lays out one block a stage */
    append_range(out, s, b1);
    for (line = b0; line < b1;) {
        const char *nl = memchr(line, '\n', b1 - line);
        const char *end = nl ? nl : b1;

        if (member_name(line, end, name, sizeof(name))) {
            const char *at = end;

            /* the name is the last word before ; or [ */
            for (p = line; p + strlen(name) <= end; p++) {
                if (!strncmp(p, name, strlen(name)) &&
                    (p[strlen(name)] == ';' || p[strlen(name)] == '[')) {
                    at = p;
                }
            }
            append_range(out, line, at);
            mstring_append(out, "prev_");
            append_range(out, at, end);
            mstring_append(out, "\n");
            mstring_append_fmt(defs, "#define %s prev_%s\n", name, name);
            mstring_append_fmt(undefs, "#undef %s\n", name);
        }
        line = end + 1;
    }
    mstring_append(out, "vec4 mvJitter;\n};\n");
    /* what the stage's globals start as, to start the second run as the
     * first */
    for (line = b1 + 3; line < m0;) {
        const char *nl = memchr(line, '\n', m0 - line);
        const char *end = nl ? nl : m0, *eq;

        if (depth == 0 && end > line && end[-1] == ';' &&
            (!strncmp(line, "vec", 3) || !strncmp(line, "float ", 6) ||
             !strncmp(line, "int ", 4) || !strncmp(line, "bool ", 5) ||
             !strncmp(line, "ivec", 4)) &&
            (eq = memchr(line, '=', end - line)) && eq[-1] == ' ') {
            const char *n = memchr(line, ' ', end - line);

            mstring_append(reset, "  ");
            append_range(reset, n + 1, end);
            mstring_append(reset, "\n");
        }
        for (p = line; p < end; p++) {
            depth += *p == '{';
            depth -= *p == '}';
        }
        line = end + 1;
    }
    append_range(out, b1 + 3, m0);
    mstring_append(
        out,
        "layout(location = 13) out vec4 mvCurOut;\n"
        "layout(location = 14) out vec2 mvPrevOut;\n"
        "vec4 mvOut;\n"
        "vec2 mvScale() { return 0.5 * surfaceSize * pointScale; }\n"
        "void mvReset() {\n");
    mstring_append(out, mstring_get_str(reset));
    mstring_append(out, "}\nvoid mvRunCur() {\n");
    mstring_append(out, mstring_get_str(body));
    mstring_append(out, "}\n");
    mstring_append(out, mstring_get_str(defs));
    mstring_append(out, "void mvRunPrev() {\n");
    mstring_append(out, mstring_get_str(body));
    mstring_append(out, "}\n");
    mstring_append(out, mstring_get_str(undefs));
    mstring_append(
        out,
        "void main() {\n"
        "  mvRunPrev();\n"
        "  vec4 mvWas = mvOut;\n"
        "  mvReset();\n"
        "  mvRunCur();\n"
        "  vec2 mvS = mvScale();\n"
        "  mvPrevOut = mvWas.xy * mvS;\n"
        "  mvCurOut = vec4(mvOut.xy * mvS, mvOut.w, mvWas.w);\n"
        "  gl_Position = vec4(mvOut.xy + mvJitter.xy * mvOut.w, mvOut.zw);\n"
        "}\n");
    mstring_unref(defs);
    mstring_unref(undefs);
    mstring_unref(reset);
    mstring_unref(body);
    mstring_unref(src);
    return out;
}

/* text before the first of at, ins, and the rest */
static MString *insert_before(MString *src, const char *at, const char *ins,
                              bool all)
{
    const char *s = mstring_get_str(src), *p;
    MString *out = mstring_new();

    while ((p = strstr(s, at))) {
        append_range(out, s, p);
        mstring_append(out, ins);
        append_range(out, p, p + strlen(at));
        s = p + strlen(at);
        if (!all) {
            break;
        }
    }
    mstring_append(out, s);
    mstring_unref(src);
    return out;
}

MString *pgraph_glsl_motion_source(MString *src, int stage)
{
    if (stage == PGRAPH_MOTION_VERTEX) {
        return motion_vertex(src);
    }
    if (stage == PGRAPH_MOTION_GEOMETRY) {
        src = insert_before(src, "void emit_vertex(",
                            "layout(location = 13) in vec4 v_mvCur[];\n"
                            "layout(location = 14) in vec2 v_mvPrev[];\n"
                            "layout(location = 13) out vec4 mvCur;\n"
                            "layout(location = 14) out vec2 mvPrev;\n",
                            false);
        return insert_before(src, "  EmitVertex();\n",
                             "  mvCur = v_mvCur[index];\n"
                             "  mvPrev = v_mvPrev[index];\n",
                             true);
    }
    src = insert_before(src, "void main() {\n",
                        "layout(location = 13) in vec4 mvCur;\n"
                        "layout(location = 14) in vec2 mvPrev;\n"
                        "layout(location = 1) out vec4 fragMotion;\n",
                        false);
    /* insert_before puts text before the marker: the statement goes after */
    {
        static const char at[] = "void main() {\n";
        const char *s = mstring_get_str(src), *p = strstr(s, at);
        MString *out;

        if (!p) {
            return src;
        }
        p += sizeof(at) - 1;
        out = mstring_new();
        append_range(out, s, p);
        mstring_append(out,
                       "  fragMotion = vec4(mvPrev / mvCur.w - "
                       "mvCur.xy / mvCur.z, 0.0, 0.0);\n");
        mstring_append(out, p);
        mstring_unref(src);
        return out;
    }
}

/* The constants of the frame before, for a renderer: a draw is matched by
 * its shader binding and how many draws with that binding came before it
 * in the frame. Vertices the game moved on the CPU stand still to this, as
 * does a draw without a match. */
#define MOTION_DRAWS 16384            /* a frame's, a power of two */
#define MOTION_ARENA (24u << 20)

typedef struct MotionDraw {
    const void *binding;
    unsigned nth;
    unsigned frame; /* free when not the frame's */
    uint32_t offset, size;
} MotionDraw;

typedef struct MotionFrame {
    MotionDraw draws[MOTION_DRAWS];
    unsigned frame;
    uint8_t *arena;
    size_t used;
} MotionFrame;

struct PgraphMotion {
    MotionFrame frames[2];
    unsigned cur;
    /* how many draws each binding made this frame */
    struct {
        const void *binding;
        unsigned n;
    } counts[1024];
    unsigned frame;
    float jitter[2]; /* the frame's */
    unsigned phases; /* after which the jitter starts over */
};

static unsigned slot_of(const void *binding, unsigned nth)
{
    uint64_t h = (uint64_t)(uintptr_t)binding * 0x9E3779B97F4A7C15ull;

    return (unsigned)((h >> 40) + nth * 2654435761u);
}

static MotionDraw *frame_find(MotionFrame *f, const void *binding,
                              unsigned nth, bool add)
{
    unsigned at = slot_of(binding, nth), tries;

    for (tries = 0; tries < 64; tries++) {
        MotionDraw *m = &f->draws[(at + tries) & (MOTION_DRAWS - 1)];

        if (m->frame != f->frame) {
            return add ? m : NULL;
        }
        if (m->binding == binding && m->nth == nth) {
            return m;
        }
    }
    return NULL;
}

static float halton(unsigned i, unsigned base)
{
    float f = 1.0f, v = 0.0f;

    while (i) {
        f /= (float)base;
        v += f * (float)(i % base);
        i /= base;
    }
    return v;
}

static void motion_jitter(PgraphMotion *mo)
{
    unsigned i = mo->frame % mo->phases + 1;

    mo->jitter[0] = halton(i, 2) - 0.5f;
    mo->jitter[1] = halton(i, 3) - 0.5f;
}

PgraphMotion *pgraph_motion_new(void)
{
    PgraphMotion *mo = g_malloc0(sizeof(*mo));

    mo->frames[0].arena = g_malloc(MOTION_ARENA);
    mo->frames[1].arena = g_malloc(MOTION_ARENA);
    mo->frames[0].frame = 1;
    mo->frames[1].frame = ~0u; /* has none */
    mo->phases = 16;
    motion_jitter(mo);
    return mo;
}

void pgraph_motion_free(PgraphMotion *mo)
{
    if (mo) {
        g_free(mo->frames[0].arena);
        g_free(mo->frames[1].arena);
        g_free(mo);
    }
}

/* The draw about to go, its vertex constants in ubo: kept for the next
 * frame. Returns what the same draw of the frame before had, or ubo. Draws
 * in a row mostly share their constants: those are kept once, and the
 * caller hears when it has what is returned. */
const uint8_t *pgraph_motion_prev(PgraphMotion *mo, const void *binding,
                                  const uint8_t *ubo, size_t size,
                                  PgraphMotionLast *last, bool changed,
                                  bool *same)
{
    MotionFrame *cur = &mo->frames[mo->cur], *prev = &mo->frames[!mo->cur];
    unsigned c = (unsigned)(((uintptr_t)binding >> 4) * 2654435761u) & 1023;
    unsigned tries, nth = 0, now = mo->frame + 1;
    const uint8_t *was = NULL;
    MotionDraw *m;

    *same = false;
    for (tries = 0; tries < 16; tries++, c = (c + 1) & 1023) {
        if (!mo->counts[c].binding) {
            mo->counts[c].binding = binding;
        }
        if (mo->counts[c].binding == binding) {
            nth = mo->counts[c].n++;
            break;
        }
    }
    if (changed || last->frame != now) {
        last->frame = 0;
    }
    if (tries == 16) {
        last->prev = NULL;
        return ubo;
    }
    if (!last->frame && cur->used + size <= MOTION_ARENA) {
        memcpy(cur->arena + cur->used, ubo, size);
        last->at = (uint32_t)cur->used;
        last->frame = now;
        cur->used += size;
    }
    if (last->frame && (m = frame_find(cur, binding, nth, true)) &&
        m->frame != now) {
        m->frame = now;
        m->binding = binding;
        m->nth = nth;
        m->offset = last->at;
        m->size = (uint32_t)size;
    }
    m = frame_find(prev, binding, nth, false);
    if (m && m->size == size) {
        was = prev->arena + m->offset;
        *same = was == last->prev && last->prev_frame == now;
    }
    last->prev = was;
    last->prev_frame = now;
    return was ? was : ubo;
}

/* The jitter goes over every pixel of the output: eight offsets for each,
 * by the size it is drawn at, as DLSS and FSR ask. The LOD bias the
 * upscaler asks for tells that: log2(render / output) - 1, in 256ths. */
void pgraph_motion_scale(PgraphMotion *mo, int lod_bias8)
{
    float pixels = exp2f(-2.0f * ((float)lod_bias8 / 256.0f + 1.0f));

    mo->phases = pixels > 9.0f ? 72 : pixels < 2.0f ? 16 :
                                      (unsigned)(8.0f * pixels + 0.5f);
}

/* A frame was shown: its draws become the ones before */
void pgraph_motion_frame(PgraphMotion *mo)
{
    MotionFrame *f;

    mo->cur = !mo->cur;
    f = &mo->frames[mo->cur];
    f->used = 0;
    memset(mo->counts, 0, sizeof(mo->counts));
    mo->frame++;
    f->frame = mo->frame + 1;
    motion_jitter(mo);
}

/* this frame's sub-pixel offset, in pixels, each in [-0.5, 0.5] */
void pgraph_motion_jitter(const PgraphMotion *mo, float *x, float *y)
{
    *x = mo->jitter[0];
    *y = mo->jitter[1];
}
