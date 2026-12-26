/*
 * A stand-in for Metal, for the tests of the Metal renderer where there is
 * no Mac: as much of the Objective-C runtime and of Metal as the renderer
 * uses, with a rasterizer that runs the shaders' AIR itself (air_native.py
 * makes this machine's code of it, when a library is made).
 *
 * It holds the renderer to Metal's rules, as Metal's own validation would:
 * what is said to an object that has none of it, or is gone; formats,
 * bindings, alignments, sizes and rectangles; encoders left open. Command
 * buffers run on a thread of their own, in the order they are committed.
 * What it says nothing about is a GPU's own ways: speed, precision, and
 * what Apple's compiler makes of the AIR.
 *
 *   MTLSIM_CACHE    where the shaders' code is kept, "mtlsim-cache" if unset
 *   MTLSIM_GPU      "apple" (as if unset), "mac": an older Mac's, without
 *                   swizzled views; "phone": without BC textures and filters
 *                   for 32 bit floats
 *   MTLSIM_LAG      ms every command buffer takes at least
 *
 * GNU C, for x86-64.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <objc/message.h>
#include "mtlsim.h"
#include "mtlsim_host.h"

#if !defined(__x86_64__)
#error "objc_msgSend here is written for x86-64"
#endif

#define API __attribute__((visibility("default")))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

typedef unsigned long NSUInteger;
typedef struct { NSUInteger w, h, d; } Size;
typedef struct { NSUInteger x, y, z; } Origin;
typedef struct { double c[4]; } Color;
typedef struct { double x, y, w, h, n, f; } Viewport;
typedef struct { NSUInteger x, y, w, h; } Rect;
typedef struct { NSUInteger at, n; } Range;
typedef struct { uint8_t c[4]; } Swizzle;

static MtlsimCounts counts;
static int gpu_mac, gpu_phone, lag;
static pthread_mutex_t shared = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t making = PTHREAD_MUTEX_INITIALIZER;
static __thread int encodes; /* this thread has encoded something */

static void error(const char *fmt, ...)
{
    va_list ap;

    if (__sync_fetch_and_add(&counts.errors, 1) >= 40) {
        return;
    }
    fputs("mtlsim: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    if (getenv("MTLSIM_ABORT")) {
        abort();
    }
}

/* --- The runtime -------------------------------------------------------------- */

#define MAX_SELS 256
struct objc_selector { const char *name; unsigned index; };
static struct objc_selector sels[MAX_SELS];
static unsigned num_sels;

API SEL sel_registerName(const char *name)
{
    unsigned i;

    pthread_mutex_lock(&shared);
    for (i = 0; i < num_sels && strcmp(sels[i].name, name); i++) {
    }
    if (i == num_sels) {
        if (num_sels == MAX_SELS) {
            abort();
        }
        sels[i].name = strdup(name);
        sels[i].index = i;
        num_sels++;
    }
    pthread_mutex_unlock(&shared);
    return &sels[i];
}

typedef void (*Imp)(void);
typedef struct Class_ { const char *name; Imp imps[MAX_SELS]; } Class_;

struct objc_object {
    Class_ *isa;
    int refs;              /* 0: gone */
    int fixed;             /* a class, or a part of another object */
    void (*dealloc)(id);
};

enum {
    C_STRING, C_DATA, C_POOL, C_DEVICE, C_QUEUE, C_COMMANDS, C_BLIT, C_RENDER,
    C_BUFFER, C_TEXTURE, C_LIBRARY, C_FUNCTION, C_PIPELINE, C_DEPTH,
    C_SAMPLER, C_ERROR, C_TEXTURE_DESC, C_PIPELINE_DESC, C_COLOR_ARRAY,
    C_COLOR, C_DEPTH_DESC, C_STENCIL_DESC, C_SAMPLER_DESC, C_PASS_DESC,
    C_ATTACHMENTS, C_ATTACHMENT, C_COUNT
};
static Class_ classes[C_COUNT], metas[8];
static struct objc_object class_objects[8];
static const char *const class_names[8] = {
    "NSAutoreleasePool", "NSString", "MTLTextureDescriptor",
    "MTLRenderPipelineDescriptor", "MTLDepthStencilDescriptor",
    "MTLStencilDescriptor", "MTLSamplerDescriptor", "MTLRenderPassDescriptor"
};
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void setup(void);

API Class objc_getClass(const char *name)
{
    unsigned i;

    pthread_once(&once, setup);
    for (i = 0; i < 8; i++) {
        if (!strcmp(class_names[i], name)) {
            return &class_objects[i];
        }
    }
    return NULL;
}

static void *nothing(void)
{
    return NULL;
}

__attribute__((used, visibility("hidden"))) Imp mtlsim_lookup(id o, SEL s)
{
    Imp imp;

    if (!o) {
        return (Imp)nothing;
    }
    if (!__atomic_load_n(&o->refs, __ATOMIC_ACQUIRE)) {
        error("%s sent to a %s that is gone", s->name, o->isa->name);
        return (Imp)nothing;
    }
    imp = o->isa->imps[s->index];
    if (!imp) {
        error("a %s does not take %s", o->isa->name, s->name);
        return (Imp)nothing;
    }
    return imp;
}

/* The arguments stay where the caller put them, in registers and on the
 * stack, and the method returns to the caller. */
__asm__(
    ".text\n.globl objc_msgSend\n.type objc_msgSend,@function\n"
    "objc_msgSend:\n  pushq %rbp\n  movq %rsp, %rbp\n  subq $176, %rsp\n"
    "  movq %rdi, 0(%rsp)\n  movq %rsi, 8(%rsp)\n  movq %rdx, 16(%rsp)\n"
    "  movq %rcx, 24(%rsp)\n  movq %r8, 32(%rsp)\n  movq %r9, 40(%rsp)\n"
    "  movdqu %xmm0, 48(%rsp)\n  movdqu %xmm1, 64(%rsp)\n"
    "  movdqu %xmm2, 80(%rsp)\n  movdqu %xmm3, 96(%rsp)\n"
    "  movdqu %xmm4, 112(%rsp)\n  movdqu %xmm5, 128(%rsp)\n"
    "  movdqu %xmm6, 144(%rsp)\n  movdqu %xmm7, 160(%rsp)\n"
    "  call mtlsim_lookup\n"
    "  movq 0(%rsp), %rdi\n  movq 8(%rsp), %rsi\n  movq 16(%rsp), %rdx\n"
    "  movq 24(%rsp), %rcx\n  movq 32(%rsp), %r8\n  movq 40(%rsp), %r9\n"
    "  movdqu 48(%rsp), %xmm0\n  movdqu 64(%rsp), %xmm1\n"
    "  movdqu 80(%rsp), %xmm2\n  movdqu 96(%rsp), %xmm3\n"
    "  movdqu 112(%rsp), %xmm4\n  movdqu 128(%rsp), %xmm5\n"
    "  movdqu 144(%rsp), %xmm6\n  movdqu 160(%rsp), %xmm7\n"
    "  movq %rbp, %rsp\n  popq %rbp\n  jmp *%rax\n"
    ".size objc_msgSend, .-objc_msgSend\n");

API void *_NSConcreteGlobalBlock[32];

static void *make(int kind, size_t size, void (*dealloc)(id))
{
    id o = calloc(1, size);

    pthread_once(&once, setup);
    o->isa = &classes[kind];
    o->refs = 1;
    o->dealloc = dealloc;
    __sync_fetch_and_add(&counts.alive, 1);
    return o;
}

static id m_retain(id o)
{
    if (!o->fixed) {
        __sync_fetch_and_add(&o->refs, 1);
    }
    return o;
}

/* The memory of the last so many stays a while, to tell of a message to
 * what is gone. */
static id graves[4096];
static unsigned num_graves;

static void m_release(id o)
{
    if (o->fixed || __sync_sub_and_fetch(&o->refs, 1)) {
        return;
    }
    if (o->dealloc) {
        o->dealloc(o);
    }
    __sync_fetch_and_sub(&counts.alive, 1);
    pthread_mutex_lock(&shared);
    free(graves[num_graves % 4096]);
    graves[num_graves++ % 4096] = o;
    pthread_mutex_unlock(&shared);
}

static void *keep(void *o)
{
    return o ? m_retain(o) : NULL;
}

static void drop(void *o)
{
    if (o) {
        m_release(o);
    }
}

static int is_a(void *o, int kind)
{
    return o && ((id)o)->isa == &classes[kind];
}

static signed char m_responds(id o, SEL s, SEL which)
{
    (void)s;
    return o->isa->imps[which->index] != NULL;
}

/* pools: a stack a thread */
typedef struct Pool { struct objc_object o; id *has; unsigned n, cap; } Pool;
static __thread Pool *pools[32];
static __thread unsigned num_pools;

static id pool_new(void)
{
    Pool *p = make(C_POOL, sizeof(*p), NULL);

    if (num_pools == 32) {
        abort();
    }
    pools[num_pools++] = p;
    return &p->o;
}

static void pool_drain(id o)
{
    Pool *p = (Pool *)o;
    unsigned i;

    if (!num_pools || pools[num_pools - 1] != p) {
        error("a pool drained out of order");
        return;
    }
    num_pools--;
    for (i = 0; i < p->n; i++) {
        m_release(p->has[i]);
    }
    free(p->has);
    m_release(o);
}

static id later(void *o)
{
    Pool *p = num_pools ? pools[num_pools - 1] : NULL;

    if (!p) {
        error("a %s autoreleased with no pool there", ((id)o)->isa->name);
        return o;
    }
    if (p->n == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 16;
        p->has = realloc(p->has, p->cap * sizeof(id));
    }
    p->has[p->n++] = o;
    return o;
}

typedef struct String { struct objc_object o; char *text; } String;

static void string_gone(id o)
{
    free(((String *)o)->text);
}

static id string_make(const char *text)
{
    String *s = make(C_STRING, sizeof(*s), string_gone);

    s->text = strdup(text);
    return later(s);
}

static id string_with(id c, SEL s, const char *text)
{
    (void)c; (void)s;
    return string_make(text);
}

static const char *string_utf8(id o)
{
    return ((String *)o)->text;
}

typedef struct Data { struct objc_object o; uint8_t *p; size_t n; } Data;

static void data_gone(id o)
{
    free(((Data *)o)->p);
}

API id dispatch_data_create(const void *p, size_t n, void *queue, void *how)
{
    Data *d = make(C_DATA, sizeof(*d), data_gone);

    if (queue || how) {
        error("data that is not copied");
    }
    d->p = malloc(n);
    memcpy(d->p, p, n);
    d->n = n;
    return &d->o;
}

/* --- Formats -------------------------------------------------------------------- */

enum {
    F_R8 = 10, F_R8U = 13, F_RG8 = 30, F_R32F = 55, F_RG16F = 65,
    F_RGBA8 = 70, F_RGBA8S = 72, F_BGRA8 = 80, F_RGBA32F = 125, F_BC1 = 130,
    F_BC2 = 132, F_BC3 = 134, F_D16 = 250, F_D32S8 = 260, F_X32S8 = 261
};

static unsigned bytes_of(unsigned f)
{
    switch (f) {
    case F_R8: case F_R8U: return 1;
    case F_RG8: case F_D16: return 2;
    case F_R32F: case F_RG16F: case F_RGBA8: case F_RGBA8S: case F_BGRA8:
    case F_D32S8: return 4;
    case F_RGBA32F: return 16;
    case F_BC1: return 8;
    case F_BC2: case F_BC3: return 16;
    default: return 0;
    }
}

static int is_bc(unsigned f)
{
    return f == F_BC1 || f == F_BC2 || f == F_BC3;
}

static float from_half(uint16_t h)
{
    unsigned e = h >> 10 & 31, m = h & 1023;
    float v = e == 0 ? ldexpf(m, -24)
            : e == 31 ? (m ? NAN : INFINITY)
                      : ldexpf(m + 1024, (int)e - 25);

    return h & 0x8000 ? -v : v;
}

static uint16_t to_half(float v)
{
    uint16_t s = signbit(v) ? 0x8000 : 0;
    float a = fabsf(v);
    int e;

    if (v != v) {
        return s | 0x7e00;
    }
    if (a >= 65520.0f) {
        return s | 0x7c00;
    }
    if (a < ldexpf(1, -14)) {
        return s | (uint16_t)rintf(ldexpf(a, 24));
    }
    frexpf(a, &e);
    return s | (uint16_t)(((e + 13) << 10) +
                          (int)rintf(ldexpf(a, 11 - e)));
}

static float unit(float v)
{
    return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;
}

static void load(unsigned f, const uint8_t *p, float *o)
{
    uint16_t h[2];
    int i;

    o[0] = o[1] = o[2] = 0.0f;
    o[3] = 1.0f;
    switch (f) {
    case F_R8: o[0] = p[0] / 255.0f; break;
    case F_RG8: o[0] = p[0] / 255.0f; o[1] = p[1] / 255.0f; break;
    case F_R32F: case F_D32S8: memcpy(o, p, 4); break;
    case F_D16: memcpy(h, p, 2); o[0] = h[0] / 65535.0f; break;
    case F_RG16F:
        memcpy(h, p, 4);
        o[0] = from_half(h[0]);
        o[1] = from_half(h[1]);
        break;
    case F_RGBA8: for (i = 0; i < 4; i++) o[i] = p[i] / 255.0f; break;
    case F_RGBA8S:
        for (i = 0; i < 4; i++) o[i] = MAX((int8_t)p[i] / 127.0f, -1.0f);
        break;
    case F_BGRA8:
        o[0] = p[2] / 255.0f; o[1] = p[1] / 255.0f; o[2] = p[0] / 255.0f;
        o[3] = p[3] / 255.0f;
        break;
    case F_RGBA32F: memcpy(o, p, 16); break;
    }
}

static void bc_color(const uint8_t *b, int four, unsigned at, float *o)
{
    unsigned a = b[0] | b[1] << 8, c = b[2] | b[3] << 8;
    unsigned w = b[4 + at / 4] >> (at % 4 * 2) & 3, i;
    float p[2][3];

    for (i = 0; i < 2; i++) {
        unsigned v = i ? c : a;

        p[i][0] = (v >> 11) / 31.0f;
        p[i][1] = (v >> 5 & 63) / 63.0f;
        p[i][2] = (v & 31) / 31.0f;
    }
    o[3] = 1.0f;
    for (i = 0; i < 3; i++) {
        o[i] = w == 0 ? p[0][i] : w == 1 ? p[1][i]
             : a > c || four ? (w == 2 ? (2 * p[0][i] + p[1][i]) / 3
                                       : (p[0][i] + 2 * p[1][i]) / 3)
             : w == 2 ? (p[0][i] + p[1][i]) / 2 : 0.0f;
    }
    if (w == 3 && a <= c && !four) {
        o[3] = 0.0f;
    }
}

static void bc_load(unsigned f, const uint8_t *b, unsigned at, float *o)
{
    if (f == F_BC1) {
        bc_color(b, 0, at, o);
        return;
    }
    bc_color(b + 8, 1, at, o);
    if (f == F_BC2) {
        o[3] = (b[at / 2] >> (at % 2 * 4) & 15) / 15.0f;
    } else {
        uint64_t bits = 0;
        unsigned w, i, a = b[0], c = b[1];

        for (i = 0; i < 6; i++) {
            bits |= (uint64_t)b[2 + i] << (8 * i);
        }
        w = bits >> (3 * at) & 7;
        o[3] = (w == 0 ? a : w == 1 ? c
                : a > c ? ((8 - w) * a + (w - 1) * c) / 7.0f
                : w < 6 ? ((6 - w) * a + (w - 1) * c) / 5.0f
                : w == 6 ? 0.0f : 255.0f) / 255.0f;
    }
}

static void store(unsigned f, uint8_t *p, const float *v, unsigned mask)
{
    static const uint8_t bgra[4] = { 2, 1, 0, 3 };
    uint16_t h;
    int i;

    /* the mask's order is Metal's: alpha 1, blue 2, green 4, red 8 */
    for (i = 0; i < 4; i++) {
        if (!(mask >> (3 - i) & 1)) {
            continue;
        }
        switch (f) {
        case F_R8: if (i < 1) p[i] = (uint8_t)rintf(unit(v[i]) * 255); break;
        case F_RG8: if (i < 2) p[i] = (uint8_t)rintf(unit(v[i]) * 255); break;
        case F_RGBA8: p[i] = (uint8_t)rintf(unit(v[i]) * 255); break;
        case F_BGRA8: p[bgra[i]] = (uint8_t)rintf(unit(v[i]) * 255); break;
        case F_RG16F:
            if (i < 2) {
                h = to_half(v[i]);
                memcpy(p + i * 2, &h, 2);
            }
            break;
        }
    }
}

/* --- Buffers and textures ----------------------------------------------------------- */

typedef struct Buffer { struct objc_object o; uint8_t *p; size_t n; } Buffer;

static void buffer_gone(id o)
{
    free(((Buffer *)o)->p);
}

static id new_buffer(id d, SEL s, NSUInteger n, NSUInteger options)
{
    Buffer *b = make(C_BUFFER, sizeof(*b), buffer_gone);

    (void)d; (void)s;
    if (!n || options & ~0x1ul) {
        error("a buffer of %lu bytes, options %#lx", n, options);
    }
    b->p = aligned_alloc(4096, (n + 4095) & ~4095ul);
    memset(b->p, 0xcd, n); /* no one says it is zeroes */
    b->n = n;
    return &b->o;
}

static void *buffer_contents(id o)
{
    return ((Buffer *)o)->p;
}

enum { T_2D = 2, T_CUBE = 5, T_3D = 7 };

typedef struct Texture {
    struct objc_object o;
    struct Texture *of;       /* a view: whose texels these are */
    unsigned type, f, w, h, d, levels, usage, storage;
    uint8_t swizzle[4];
    uint8_t *p[6][16], *stencil;
} Texture;

typedef struct TextureDesc {
    struct objc_object o;
    NSUInteger type, f, w, h, d, levels, usage, storage;
} TextureDesc;

static id texture_desc_new(void)
{
    TextureDesc *t = make(C_TEXTURE_DESC, sizeof(*t), NULL);

    t->type = T_2D;
    t->w = t->h = t->d = t->levels = 1;
    t->usage = 1;
    return &t->o;
}

static void texture_gone(id o)
{
    Texture *t = (Texture *)o;
    unsigned i, k;

    if (t->of) {
        drop(t->of);
        return;
    }
    for (i = 0; i < 6; i++) {
        for (k = 0; k < 16; k++) {
            free(t->p[i][k]);
        }
    }
    free(t->stencil);
}

static unsigned side(unsigned n, unsigned level)
{
    return MAX(1u, n >> level);
}

static size_t row_of(unsigned f, unsigned w)
{
    return (size_t)(is_bc(f) ? (w + 3) / 4 : w) * bytes_of(f);
}

static id new_texture(id dev, SEL s, id o)
{
    TextureDesc *d = (TextureDesc *)o;
    Texture *t;
    unsigned i, k, faces;

    (void)dev; (void)s;
    if (!is_a(o, C_TEXTURE_DESC)) {
        error("a texture of no description");
        return NULL;
    }
    if (!bytes_of(d->f) || (gpu_phone && is_bc(d->f)) || !d->w || !d->h ||
        d->w > 16384 || d->h > 16384 || !d->d || d->d > 2048 ||
        !d->levels || d->levels > 16 ||
        MAX(MAX(d->w, d->h), d->type == T_3D ? d->d : 1) >> (d->levels - 1)
            == 0 ||
        (d->type != T_2D && d->type != T_CUBE && d->type != T_3D) ||
        (d->type != T_3D && d->d != 1) ||
        (d->type == T_CUBE && d->w != d->h) ||
        (is_bc(d->f) && (d->type == T_3D && 0)) || d->storage != 2 ||
        ((d->usage & 4) && (is_bc(d->f) || d->type != T_2D))) {
        error("a texture of format %lu, type %lu, %lux%lux%lu, %lu levels, "
              "usage %lu, storage %lu", d->f, d->type, d->w, d->h, d->d,
              d->levels, d->usage, d->storage);
        return NULL;
    }
    t = make(C_TEXTURE, sizeof(*t), texture_gone);
    t->type = (unsigned)d->type;
    t->f = (unsigned)d->f;
    t->w = (unsigned)d->w;
    t->h = (unsigned)d->h;
    t->d = (unsigned)d->d;
    t->levels = (unsigned)d->levels;
    t->usage = (unsigned)d->usage;
    faces = t->type == T_CUBE ? 6 : 1;
    for (i = 0; i < 4; i++) {
        t->swizzle[i] = (uint8_t)(2 + i);
    }
    for (i = 0; i < faces; i++) {
        for (k = 0; k < t->levels; k++) {
            size_t n = row_of(t->f, side(t->w, k)) *
                       (is_bc(t->f) ? (side(t->h, k) + 3) / 4
                                    : side(t->h, k)) *
                       (t->type == T_3D ? side(t->d, k) : 1);

            t->p[i][k] = malloc(n);
            memset(t->p[i][k], 0x5a, n); /* nor of this */
        }
    }
    if (t->f == F_D32S8) {
        t->stencil = malloc((size_t)t->w * t->h);
        memset(t->stencil, 0x5a, (size_t)t->w * t->h);
    }
    return &t->o;
}

static id view_of(Texture *t, unsigned f)
{
    Texture *v = make(C_TEXTURE, sizeof(*v), texture_gone);
    struct objc_object o = v->o;

    *v = *t;
    v->o = o;
    v->of = keep(t->of ? t->of : t);
    v->f = f;
    return &v->o;
}

static id texture_view(id o, SEL s, NSUInteger f)
{
    Texture *t = (Texture *)o;

    (void)s;
    if (t->f != F_D32S8 || f != F_X32S8 || !(t->usage & 16)) {
        error("a view of format %lu of a texture of %u, usage %u", f, t->f,
              t->usage);
        return NULL;
    }
    return view_of(t, F_X32S8);
}

static id texture_swizzled(id o, SEL s, NSUInteger f, NSUInteger type,
                           Range levels, Range slices, Swizzle how)
{
    Texture *t = (Texture *)o, *v;

    (void)s;
    if (gpu_mac || f != t->f || type != t->type || levels.at || slices.at ||
        levels.n != t->levels || slices.n != 1) {
        error("a swizzled view that cannot be");
        return NULL;
    }
    v = (Texture *)view_of(t, t->f);
    memcpy(v->swizzle, how.c, 4);
    return &v->o;
}

API int mtlsim_texture_size(id o, unsigned *w, unsigned *h)
{
    Texture *t = (Texture *)o;

    if (!is_a(o, C_TEXTURE) || t->type != T_2D || !(t->usage & 1) ||
        (t->f != F_BGRA8 && t->f != F_RGBA8)) {
        return 0;
    }
    *w = t->w;
    *h = t->h;
    return 1;
}

/* --- Libraries ------------------------------------------------------------------------ */

typedef struct Function {
    struct objc_object o;
    const mtlsim_function_t *f;
} Function;

static const mtlsim_function_t *native_of(const uint8_t *p, size_t n)
{
    static struct { uint64_t h; const mtlsim_function_t *f; } known[8192];
    static unsigned num;
    const char *dir = getenv("MTLSIM_CACHE");
    const char *tool = getenv("MTLSIM_NATIVE");
    uint64_t h = 14695981039346656037ull;
    char so[1200], lib[1300], cmd[5000];
    const mtlsim_function_t *f;
    void *handle;
    unsigned i;
    size_t k;

    dir = dir ? dir : "mtlsim-cache";
    for (k = 0; k < n; k++) {
        h = (h ^ p[k]) * 1099511628211ull;
    }
    for (i = 0; i < num; i++) {
        if (known[i].h == h) {
            return known[i].f;
        }
    }
    snprintf(so, sizeof(so), "%s/%016llx.so", dir, (unsigned long long)h);
    if (access(so, R_OK)) {
        FILE *out;

        mkdir(dir, 0777);
        snprintf(lib, sizeof(lib), "%s/%016llx.%ld.metallib", dir,
                 (unsigned long long)h, (long)getpid());
        out = fopen(lib, "wb");
        if (!out || fwrite(p, 1, n, out) != n || fclose(out)) {
            return NULL;
        }
        /* (a sanitizer the host runs under is not for the tools) */
        snprintf(cmd, sizeof(cmd), "env -u LD_PRELOAD python3 '%s' '%s' '%s'",
                 tool ? tool : "libretro/tests/metal/air_native.py", so, lib);
        if (system(cmd)) {
            error("a library air_native.py refuses: %s", lib);
            return NULL;
        }
        remove(lib);
    }
    handle = dlopen(so, RTLD_NOW | RTLD_LOCAL);
    f = handle ? dlsym(handle, "mtlsim_functions") : NULL;
    if (!f || f->lib_hash != h || f->lib_size != n) {
        error("%s: %s", so, handle ? "of another library" : dlerror());
        return NULL;
    }
    if (num < 8192) {
        known[num].h = h;
        known[num++].f = f;
    }
    return f;
}

static id new_library(id dev, SEL s, id data, id *why)
{
    Data *d = (Data *)data;
    const mtlsim_function_t *f;
    Function *l;

    (void)dev; (void)s;
    pthread_mutex_lock(&making);
    f = is_a(d, C_DATA) ? native_of(d->p, d->n) : NULL;
    pthread_mutex_unlock(&making);
    if (!f) {
        String *e = (String *)string_make("not a library this can take");

        if (why) {
            *why = &e->o;
        }
        return NULL;
    }
    l = make(C_LIBRARY, sizeof(*l), NULL);
    l->f = f;
    return &l->o;
}

static id error_text(id o)
{
    return o;
}

static id library_function(id o, SEL s, id name)
{
    const mtlsim_function_t *f = ((Function *)o)->f;
    Function *fn;

    (void)s;
    if (!is_a(name, C_STRING) || strcmp(((String *)name)->text, f->name)) {
        return NULL;
    }
    fn = make(C_FUNCTION, sizeof(*fn), NULL);
    fn->f = f;
    return &fn->o;
}

/* --- Pipeline states -------------------------------------------------------------------- */

typedef struct Blend {
    struct objc_object o;
    NSUInteger f, mask, src, dst, op, src_a, dst_a, op_a;
    int on;
} Blend;

typedef struct PipelineDesc {
    struct objc_object o, colors;
    Blend c[2];
    Function *vs, *fs;
    NSUInteger depth, stencil;
} PipelineDesc;

typedef struct Pipeline {
    struct objc_object o;
    const mtlsim_function_t *vs, *fs;
    Blend c[2];
    unsigned depth, stencil;
    int from[24];         /* a pixel function's varying: the vertex one's */
    int position, size, out_depth, target[2];
} Pipeline;

static void part(id o, int kind)
{
    o->isa = &classes[kind];
    o->refs = 1;
    o->fixed = 1;
}

static void pipeline_desc_gone(id o)
{
    drop(((PipelineDesc *)o)->vs);
    drop(((PipelineDesc *)o)->fs);
}

static id pipeline_desc_new(void)
{
    PipelineDesc *d = make(C_PIPELINE_DESC, sizeof(*d), pipeline_desc_gone);
    unsigned i;

    part(&d->colors, C_COLOR_ARRAY);
    for (i = 0; i < 2; i++) {
        part(&d->c[i].o, C_COLOR);
        d->c[i].mask = 15;
        d->c[i].src = d->c[i].src_a = 1;
    }
    return &d->o;
}

static id pipeline_desc_colors(id o)
{
    return &((PipelineDesc *)o)->colors;
}

static id colors_at(id o, SEL s, NSUInteger i)
{
    PipelineDesc *d = (PipelineDesc *)((char *)o -
                                       offsetof(PipelineDesc, colors));

    (void)s;
    return i < 2 ? &d->c[i].o : NULL;
}

static void set_function(id o, SEL s, id f)
{
    PipelineDesc *d = (PipelineDesc *)o;
    int fragment = strstr(s->name, "Fragment") != NULL;
    Function **at = fragment ? &d->fs : &d->vs;

    if (!is_a(f, C_FUNCTION) || ((Function *)f)->f->stage != fragment) {
        error("%s with what is none", s->name);
        return;
    }
    drop(*at);
    *at = keep(f);
}

static id new_pipeline(id dev, SEL s, id o, id *why)
{
    PipelineDesc *d = (PipelineDesc *)o;
    Pipeline *p;
    unsigned i, k, n = 0;

    (void)dev; (void)s; (void)why;
    if (!is_a(o, C_PIPELINE_DESC) || !d->vs || !d->fs) {
        error("a pipeline state without its functions");
        return NULL;
    }
    p = make(C_PIPELINE, sizeof(*p), NULL);
    p->vs = d->vs->f;
    p->fs = d->fs->f;
    p->position = p->size = p->out_depth = p->target[0] = p->target[1] = -1;
    p->depth = (unsigned)d->depth;
    p->stencil = (unsigned)d->stencil;
    if ((p->depth && p->depth != F_D16 && p->depth != F_D32S8) ||
        p->stencil != (p->depth == F_D32S8 ? p->depth : 0)) {
        error("a pipeline state of depth %u, stencil %u", p->depth,
              p->stencil);
    }
    for (i = 0; i < 2; i++) {
        p->c[i] = d->c[i];
        if (d->c[i].f && d->c[i].f != F_BGRA8 && d->c[i].f != F_RGBA8 &&
            d->c[i].f != F_R8 && d->c[i].f != F_RG8 && d->c[i].f != F_RG16F) {
            error("a target of format %lu", d->c[i].f);
        }
        if (d->c[i].mask > 15 || d->c[i].src > 14 || d->c[i].dst > 14 ||
            d->c[i].op > 4 || d->c[i].src_a > 14 || d->c[i].dst_a > 14 ||
            d->c[i].op_a > 4) {
            error("a blending there is not");
        }
    }
    for (i = 0; i < p->vs->num_outs; i++) {
        if (p->vs->outs[i].kind == MTLSIM_POSITION) {
            p->position = (int)i;
        } else if (p->vs->outs[i].kind == MTLSIM_SIZE) {
            p->size = (int)i;
        }
    }
    for (i = 0; i < p->fs->num_args; i++) {
        const mtlsim_arg_t *a = &p->fs->args[i];

        if (a->kind != MTLSIM_VARYING) {
            continue;
        }
        for (k = 0; k < p->vs->num_outs; k++) {
            const mtlsim_arg_t *b = &p->vs->outs[k];

            if (b->kind == MTLSIM_VARYING && !strcmp(a->name, b->name)) {
                break;
            }
        }
        if (k == p->vs->num_outs || p->vs->outs[k].comps != a->comps ||
            n == 24) {
            error("a pixel function takes %s, which the vertex function "
                  "does not give", a->name);
            m_release(&p->o);
            return NULL;
        }
        p->from[n++] = (int)k;
    }
    for (i = 0; i < p->fs->num_outs; i++) {
        const mtlsim_arg_t *a = &p->fs->outs[i];

        if (a->kind == MTLSIM_DEPTH) {
            p->out_depth = (int)i;
        } else if (a->kind == MTLSIM_TARGET && a->index < 2) {
            p->target[a->index] = (int)i;
        }
    }
    __sync_fetch_and_add(&counts.pipelines, 1);
    if (encodes) {
        __sync_fetch_and_add(&counts.at_draw, 1);
    }
    return &p->o;
}

typedef struct Stencil {
    struct objc_object o;
    NSUInteger compare, fail, zfail, pass;
    uint32_t read, write;
} Stencil;

typedef struct Depth {
    struct objc_object o;
    NSUInteger compare;
    int write, has[2];
    Stencil face[2];
} Depth;

static id depth_desc_new(void)
{
    Depth *d = make(C_DEPTH_DESC, sizeof(*d), NULL);

    d->compare = 7;
    return &d->o;
}

static id stencil_desc_new(void)
{
    Stencil *d = make(C_STENCIL_DESC, sizeof(*d), NULL);

    d->compare = 7;
    d->read = d->write = ~0u;
    return &d->o;
}

static void set_face(id o, SEL s, id f)
{
    Depth *d = (Depth *)o;
    int back = strstr(s->name, "Back") != NULL;

    if (is_a(f, C_STENCIL_DESC)) {
        d->has[back] = 1;
        d->face[back] = *(Stencil *)f;
        if (d->face[back].compare > 7 || d->face[back].fail > 7 ||
            d->face[back].zfail > 7 || d->face[back].pass > 7) {
            error("a stencil test there is not");
        }
    }
}

static id new_depth(id dev, SEL s, id o)
{
    Depth *d = make(C_DEPTH, sizeof(*d), NULL), *from = (Depth *)o;
    struct objc_object mine = d->o;

    (void)dev; (void)s;
    *d = *from;
    d->o = mine;
    if (d->compare > 7) {
        error("a depth test there is not");
    }
    return &d->o;
}

typedef struct Sampler {
    struct objc_object o;
    NSUInteger min, mag, mip, s, t, r, border;
    float lod_min, lod_max;
} Sampler;

static id sampler_desc_new(void)
{
    Sampler *d = make(C_SAMPLER_DESC, sizeof(*d), NULL);

    d->lod_max = 3e38f;
    return &d->o;
}

static void set_lod(id o, SEL s, float v)
{
    *(strstr(s->name, "Min") ? &((Sampler *)o)->lod_min
                             : &((Sampler *)o)->lod_max) = v;
}

static id new_sampler(id dev, SEL s, id o)
{
    Sampler *d = make(C_SAMPLER, sizeof(*d), NULL), *from = (Sampler *)o;
    struct objc_object mine = d->o;

    (void)dev; (void)s;
    *d = *from;
    d->o = mine;
    if (d->min > 1 || d->mag > 1 || d->mip > 2 || d->s > 5 || d->t > 5 ||
        d->r > 5 || d->border > 2 || d->lod_min > d->lod_max) {
        error("a sampler there is not");
    }
    return &d->o;
}

/* --- Passes -------------------------------------------------------------------------------- */

typedef struct Attachment {
    struct objc_object o;
    Texture *t;
    NSUInteger load, store;
    float c[4];
    double z;
    uint32_t s;
} Attachment;

typedef struct PassDesc {
    struct objc_object o, colors;
    Attachment c[2], z, s;
    Buffer *counts;
} PassDesc;

static void pass_desc_gone(id o)
{
    PassDesc *d = (PassDesc *)o;

    drop(d->c[0].t);
    drop(d->c[1].t);
    drop(d->z.t);
    drop(d->s.t);
    drop(d->counts);
}

static id pass_desc_new(void)
{
    PassDesc *d = make(C_PASS_DESC, sizeof(*d), pass_desc_gone);

    part(&d->colors, C_ATTACHMENTS);
    part(&d->c[0].o, C_ATTACHMENT);
    part(&d->c[1].o, C_ATTACHMENT);
    part(&d->z.o, C_ATTACHMENT);
    part(&d->s.o, C_ATTACHMENT);
    return &d->o;
}

static id pass_colors(id o) { return &((PassDesc *)o)->colors; }
static id pass_depth(id o) { return &((PassDesc *)o)->z.o; }
static id pass_stencil(id o) { return &((PassDesc *)o)->s.o; }

static id attachments_at(id o, SEL s, NSUInteger i)
{
    PassDesc *d = (PassDesc *)((char *)o - offsetof(PassDesc, colors));

    (void)s;
    return i < 2 ? &d->c[i].o : NULL;
}

static void attachment_texture(id o, SEL s, id t)
{
    Attachment *a = (Attachment *)o;

    (void)s;
    if (!is_a(t, C_TEXTURE) || !(((Texture *)t)->usage & 4)) {
        error("a target that is none");
        return;
    }
    keep(t);
    drop(a->t);
    a->t = (Texture *)t;
}

static void attachment_color(id o, SEL s, Color c)
{
    unsigned i;

    (void)s;
    for (i = 0; i < 4; i++) {
        ((Attachment *)o)->c[i] = (float)c.c[i];
    }
}

static void attachment_z(id o, SEL s, double v) { (void)s; ((Attachment *)o)->z = v; }
static void attachment_s(id o, SEL s, uint32_t v) { (void)s; ((Attachment *)o)->s = v; }

static void pass_counts(id o, SEL s, id b)
{
    (void)s;
    ((PassDesc *)o)->counts = keep(b);
}

/* --- Command buffers ------------------------------------------------------------------------- */

typedef struct State {
    Pipeline *p;
    Depth *z;
    Viewport vp;
    Rect sc;
    unsigned cull, winding, clamp;
    float k[4];
    uint32_t ref;
    unsigned count_mode;
    size_t count_at;
    struct { Buffer *b; size_t at; uint8_t *bytes; size_t n; } buf[2][5];
    Texture *tex[8];
    Sampler *smp[16];
} State;

enum { OP_DRAW, OP_BEGIN, OP_END, OP_FILL, OP_COPY, OP_READ };
typedef struct Op {
    int kind;
    struct Op *next;
    State st;                    /* a draw's; the bytes are its own */
    NSUInteger prim, first, n;
    PassDesc *pass;
    /* transfers */
    Buffer *b;
    Texture *a, *t;
    size_t at, row, image;
    unsigned slice, level, option;
    Size size;
} Op;

typedef struct Queue {
    struct objc_object o;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    pthread_t thread;
    struct Commands *head, **tail;
    unsigned long committed, done;
} Queue;

struct Block { void *isa; int flags, reserved; void (*invoke)(void *, id); };
typedef struct Commands {
    struct objc_object o;
    Queue *q;
    struct Commands *next;
    Op *ops, **tail;
    int status, open;
    unsigned long number;
    struct Block *handler[4];
    unsigned handlers;
    void **held;
    unsigned num_held, cap_held;
} Commands;

typedef struct Encoder {
    struct objc_object o;
    Commands *c;
    PassDesc *pass;
    State st;
    int ended;
    unsigned w, h;
} Encoder;

/* what a command buffer names it keeps, until it is done */
static void hold(Commands *c, void *o)
{
    unsigned i, from = c->num_held > 32 ? c->num_held - 32 : 0;

    if (!o) {
        return;
    }
    for (i = from; i < c->num_held; i++) {
        if (c->held[i] == o) {
            return;
        }
    }
    if (c->num_held == c->cap_held) {
        c->cap_held = c->cap_held ? c->cap_held * 2 : 64;
        c->held = realloc(c->held, c->cap_held * sizeof(void *));
    }
    c->held[c->num_held++] = keep(o);
}

static void commands_let_go(Commands *c)
{
    unsigned i;

    while (c->ops) {
        Op *op = c->ops;

        c->ops = op->next;
        if (op->kind == OP_DRAW) {
            for (i = 0; i < 5; i++) {
                free(op->st.buf[0][i].bytes);
                free(op->st.buf[1][i].bytes);
            }
        }
        free(op);
    }
    for (i = 0; i < c->num_held; i++) {
        drop(c->held[i]);
    }
    free(c->held);
    c->held = NULL;
    c->num_held = c->cap_held = 0;
}

static void commands_gone(id o)
{
    Commands *c = (Commands *)o;

    if (c->status == 0) {
        error("a command buffer that was never committed");
    }
    commands_let_go(c);
    drop(c->q);
}

static id queue_commands(id o)
{
    Commands *c = make(C_COMMANDS, sizeof(*c), commands_gone);

    c->q = keep(o);
    c->tail = &c->ops;
    return later(c);
}

static void commands_handler(id o, SEL s, struct Block *b)
{
    Commands *c = (Commands *)o;

    (void)s;
    if (c->status || c->handlers == 4 ||
        b->isa != (void *)_NSConcreteGlobalBlock) {
        error("a handler after the commit, or none that this takes");
        return;
    }
    c->handler[c->handlers++] = b;
}

static NSUInteger commands_status(id o)
{
    return (NSUInteger)__atomic_load_n(&((Commands *)o)->status,
                                       __ATOMIC_ACQUIRE);
}

static void commands_commit(id o)
{
    Commands *c = (Commands *)o;
    Queue *q = c->q;

    if (c->status || c->open) {
        error("a command buffer committed %s",
              c->open ? "with an encoder open" : "twice");
        return;
    }
    keep(c);
    pthread_mutex_lock(&q->lock);
    __atomic_store_n(&c->status, 2, __ATOMIC_RELEASE);
    c->number = ++q->committed;
    *q->tail = c;
    q->tail = &c->next;
    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->lock);
}

static void commands_wait(id o)
{
    Commands *c = (Commands *)o;
    Queue *q = c->q;

    if (!commands_status(o)) {
        error("waiting for a command buffer that was not committed");
        return;
    }
    pthread_mutex_lock(&q->lock);
    if (q->done < c->number) {
        __sync_fetch_and_add(&counts.waits, 1);
    }
    while (q->done < c->number) {
        pthread_cond_wait(&q->cond, &q->lock);
    }
    pthread_mutex_unlock(&q->lock);
}

static double commands_time(id o) { (void)o; return 0.0; }
static id commands_error(id o) { (void)o; return NULL; }

API void mtlsim_finish(id o)
{
    Queue *q = (Queue *)o;
    unsigned long upto;

    pthread_mutex_lock(&q->lock);
    upto = q->committed;
    while (q->done < upto) {
        pthread_cond_wait(&q->cond, &q->lock);
    }
    pthread_mutex_unlock(&q->lock);
}

API void mtlsim_texture_read(id queue, id o, unsigned w, unsigned h,
                             unsigned char *out)
{
    Texture *t = (Texture *)o;
    unsigned y;

    mtlsim_finish(queue);
    for (y = 0; y < h && y < t->h; y++) {
        memcpy(out + (size_t)y * w * 4, t->p[0][0] + (size_t)y * t->w * 4,
               (size_t)MIN(w, t->w) * 4);
    }
}

static Op *op_add(Commands *c, int kind)
{
    Op *op = calloc(1, sizeof(*op));

    op->kind = kind;
    *c->tail = op;
    c->tail = &op->next;
    return op;
}

static void encoder_gone(id o)
{
    Encoder *e = (Encoder *)o;
    unsigned i;

    if (!e->ended) {
        error("an encoder that was never ended");
    }
    for (i = 0; i < 5; i++) {
        free(e->st.buf[0][i].bytes);
        free(e->st.buf[1][i].bytes);
    }
    drop(e->pass);
    drop(e->c);
}

static Encoder *encoder_begin(id o, int kind)
{
    Commands *c = (Commands *)o;
    Encoder *e;

    encodes = 1;
    if (c->status || c->open) {
        error("an encoder begun %s", c->open ? "in another"
                                             : "after the commit");
    }
    c->open = 1;
    e = make(kind, sizeof(*e), encoder_gone);
    e->c = keep(c);
    return e;
}

static void encoder_end(id o)
{
    Encoder *e = (Encoder *)o;

    if (e->ended) {
        error("an encoder ended twice");
        return;
    }
    e->ended = 1;
    e->c->open = 0;
    if (e->pass) {
        op_add(e->c, OP_END)->pass = e->pass;
        hold(e->c, e->pass);
    }
}

static id commands_blit(id o)
{
    return later(encoder_begin(o, C_BLIT));
}

static id commands_render(id o, SEL s, id desc)
{
    Encoder *e = encoder_begin(o, C_RENDER);
    PassDesc *d = (PassDesc *)desc, *p;
    Texture *all[4], *any = NULL;
    unsigned i;

    (void)s;
    p = make(C_PASS_DESC, sizeof(*p), pass_desc_gone);
    {
        struct objc_object mine = p->o;

        *p = *d;
        p->o = mine;
        keep(p->c[0].t); keep(p->c[1].t); keep(p->z.t); keep(p->s.t);
        keep(p->counts);
    }
    all[0] = p->c[0].t;
    all[1] = p->c[1].t;
    all[2] = p->z.t;
    all[3] = p->s.t;
    for (i = 0; i < 4; i++) {
        if (!all[i]) {
            continue;
        }
        if (any && (any->w != all[i]->w || any->h != all[i]->h)) {
            error("targets of two sizes: %ux%u and %ux%u", any->w, any->h,
                  all[i]->w, all[i]->h);
        }
        if ((i < 2) != (all[i]->f < F_D16) ||
            (i == 3 && all[i]->f != F_D32S8)) {
            error("target %u of format %u", i, all[i]->f);
        }
        any = all[i];
    }
    if (!any) {
        error("a pass with no target");
    } else {
        e->w = any->w;
        e->h = any->h;
    }
    if (p->z.t && p->z.t->f == F_D32S8 && p->s.t != p->z.t) {
        error("a depth buffer without its stencil");
    }
    e->pass = p;
    e->st.vp.w = e->w;
    e->st.vp.h = e->h;
    e->st.vp.f = 1.0;
    e->st.sc.w = e->w;
    e->st.sc.h = e->h;
    e->st.k[0] = e->st.k[1] = e->st.k[2] = e->st.k[3] = 0.0f;
    op_add(e->c, OP_BEGIN)->pass = p;
    __sync_fetch_and_add(&counts.passes, 1);
    return later(e);
}

/* the checks of a copy between a buffer and a texture */
static int rect_ok(const char *what, Texture *t, Buffer *b, NSUInteger at,
                   NSUInteger row, NSUInteger image, Size size,
                   NSUInteger slice, NSUInteger level, Origin o,
                   NSUInteger option)
{
    unsigned f = t->f, rows, bytes;
    size_t least;

    if (slice >= (t->type == T_CUBE ? 6u : 1u) || level >= t->levels ||
        o.x || o.y || o.z || size.w != side(t->w, level) ||
        size.h != side(t->h, level) ||
        size.d != (t->type == T_3D ? side(t->d, level) : 1)) {
        error("%s: %lux%lux%lu of level %lu of slice %lu of a %ux%ux%u "
              "texture", what, size.w, size.h, size.d, level, slice, t->w,
              t->h, t->d);
        return 0;
    }
    if ((f == F_D32S8) != (option == 1 || option == 2) || option > 2) {
        error("%s: format %u with option %lu", what, f, option);
        return 0;
    }
    rows = is_bc(f) ? ((unsigned)size.h + 3) / 4 : (unsigned)size.h;
    bytes = option == 2 ? 1 : bytes_of(f);
    least = option == 2 ? size.w : row_of(f, (unsigned)size.w);
    if (row < least || row % bytes || at % bytes || at % 4 ||
        image < row * rows ||
        at + image * (size.d - 1) + row * (rows - 1) + least > b->n) {
        error("%s: rows of %lu, images of %lu at %lu of %lu bytes", what,
              row, image, at, b->n);
        return 0;
    }
    return 1;
}

static void blit_fill(id o, SEL s, id b, NSUInteger at, NSUInteger row,
                      NSUInteger image, Size size, id t, NSUInteger slice,
                      NSUInteger level, Origin to, NSUInteger option)
{
    Encoder *e = (Encoder *)o;
    Op *op;

    (void)s;
    if (e->ended || !is_a(b, C_BUFFER) || !is_a(t, C_TEXTURE) ||
        !rect_ok("a copy into a texture", (Texture *)t, (Buffer *)b, at, row,
                 image, size, slice, level, to, option)) {
        error("a copy that is not made");
        return;
    }
    op = op_add(e->c, OP_FILL);
    op->b = (Buffer *)b;
    op->t = (Texture *)t;
    op->at = at;
    op->row = row;
    op->image = image;
    op->slice = (unsigned)slice;
    op->level = (unsigned)level;
    op->option = (unsigned)option;
    op->size = size;
    hold(e->c, b);
    hold(e->c, t);
}

static void blit_read(id o, SEL s, id t, NSUInteger slice, NSUInteger level,
                      Origin from, Size size, id b, NSUInteger at,
                      NSUInteger row, NSUInteger image, NSUInteger option)
{
    Encoder *e = (Encoder *)o;
    Op *op;

    (void)s;
    if (e->ended || !is_a(b, C_BUFFER) || !is_a(t, C_TEXTURE) ||
        !rect_ok("a copy out of a texture", (Texture *)t, (Buffer *)b, at,
                 row, image, size, slice, level, from, option)) {
        error("a copy that is not made");
        return;
    }
    op = op_add(e->c, OP_READ);
    op->b = (Buffer *)b;
    op->t = (Texture *)t;
    op->at = at;
    op->row = row;
    op->image = image;
    op->slice = (unsigned)slice;
    op->level = (unsigned)level;
    op->option = (unsigned)option;
    op->size = size;
    hold(e->c, b);
    hold(e->c, t);
}

static void blit_copy(id o, SEL s, id a, NSUInteger slice, NSUInteger level,
                      Origin from, Size size, id t, NSUInteger slice2,
                      NSUInteger level2, Origin to)
{
    Encoder *e = (Encoder *)o;
    Texture *x = (Texture *)a, *y = (Texture *)t;
    Op *op;

    (void)s;
    if (e->ended || !is_a(a, C_TEXTURE) || !is_a(t, C_TEXTURE) ||
        x->f != y->f || x->w != y->w || x->h != y->h || slice || slice2 ||
        level || level2 || from.x || from.y || to.x || to.y ||
        size.w != x->w || size.h != x->h || size.d != 1 || x == y) {
        error("a copy between textures %ux%u of %u and %ux%u of %u",
              x->w, x->h, x->f, y->w, y->h, y->f);
        return;
    }
    op = op_add(e->c, OP_COPY);
    op->a = x;
    op->t = y;
    hold(e->c, a);
    hold(e->c, t);
}

#define RENDER(o) Encoder *e = (Encoder *)(o); (void)s; \
    if (e->ended) { error("%s after the encoder's end", s->name); return; }

static void render_pipeline(id o, SEL s, id v)
{
    PassDesc *d;
    unsigned i;
    RENDER(o)

    if (!is_a(v, C_PIPELINE)) {
        error("no pipeline state");
        return;
    }
    e->st.p = (Pipeline *)v;
    d = e->pass;
    for (i = 0; i < 2; i++) {
        if (e->st.p->c[i].f != (d->c[i].t ? d->c[i].t->f : 0)) {
            error("a pipeline state for a target of format %lu, not %u",
                  e->st.p->c[i].f, d->c[i].t ? d->c[i].t->f : 0);
        }
    }
    if (e->st.p->depth != (d->z.t ? d->z.t->f : 0)) {
        error("a pipeline state for a depth buffer of format %u, not %u",
              e->st.p->depth, d->z.t ? d->z.t->f : 0);
    }
    hold(e->c, v);
}

static void render_depth(id o, SEL s, id v)
{
    RENDER(o)
    if (!is_a(v, C_DEPTH)) {
        error("no depth state");
        return;
    }
    e->st.z = (Depth *)v;
    if ((!e->pass->z.t && (e->st.z->compare != 7 || e->st.z->write)) ||
        (!e->pass->s.t && (e->st.z->has[0] || e->st.z->has[1]))) {
        error("a depth or stencil test without a buffer for it");
    }
    hold(e->c, v);
}

static void render_ref(id o, SEL s, uint32_t v) { RENDER(o) e->st.ref = v; }

static void render_viewport(id o, SEL s, Viewport v)
{
    RENDER(o)
    if (!(v.w > 0 && v.h > 0 && v.w <= 16384 && v.h <= 16384)) {
        error("a viewport of %gx%g", v.w, v.h);
    }
    e->st.vp = v;
}

static void render_scissor(id o, SEL s, Rect r)
{
    RENDER(o)
    if (!r.w || !r.h || r.x + r.w > e->w || r.y + r.h > e->h) {
        error("a scissor of %lux%lu at %lu,%lu of %ux%u", r.w, r.h, r.x, r.y,
              e->w, e->h);
        return;
    }
    e->st.sc = r;
}

static void render_cull(id o, SEL s, NSUInteger v)
{
    RENDER(o)
    if (v > 2) {
        error("cull mode %lu", v);
    }
    e->st.cull = (unsigned)v;
}

static void render_winding(id o, SEL s, NSUInteger v) { RENDER(o) e->st.winding = (unsigned)v; }
static void render_clip(id o, SEL s, NSUInteger v) { RENDER(o) e->st.clamp = (unsigned)v; }

static void render_blend(id o, SEL s, float r, float g, float b, float a)
{
    RENDER(o)
    e->st.k[0] = r; e->st.k[1] = g; e->st.k[2] = b; e->st.k[3] = a;
}

static void render_count(id o, SEL s, NSUInteger mode, NSUInteger at)
{
    RENDER(o)
    if (mode && (mode != 2 || !e->pass->counts || at % 8 ||
                 at + 8 > e->pass->counts->n)) {
        error("counts into %lu", at);
    }
    e->st.count_mode = (unsigned)mode;
    e->st.count_at = at;
}

static void render_buffer(id o, SEL s, id b, NSUInteger at, NSUInteger i)
{
    int stage = strstr(s->name, "Fragment") != NULL;
    RENDER(o)
    if (i >= 5 || !is_a(b, C_BUFFER) || at >= ((Buffer *)b)->n) {
        error("%s %lu at %lu", s->name, i, at);
        return;
    }
    free(e->st.buf[stage][i].bytes);
    e->st.buf[stage][i].bytes = NULL;
    e->st.buf[stage][i].b = (Buffer *)b;
    e->st.buf[stage][i].at = at;
    e->st.buf[stage][i].n = ((Buffer *)b)->n - at;
    hold(e->c, b);
}

static void render_offset(id o, SEL s, NSUInteger at, NSUInteger i)
{
    int stage = strstr(s->name, "Fragment") != NULL;
    RENDER(o)
    if (i >= 5 || !e->st.buf[stage][i].b || at >= e->st.buf[stage][i].b->n) {
        error("%s %lu at %lu", s->name, i, at);
        return;
    }
    e->st.buf[stage][i].at = at;
    e->st.buf[stage][i].n = e->st.buf[stage][i].b->n - at;
}

static void render_bytes(id o, SEL s, const void *p, NSUInteger n,
                         NSUInteger i)
{
    int stage = strstr(s->name, "Fragment") != NULL;
    RENDER(o)
    if (i >= 5 || !n || n > 4096) {
        error("%s: %lu of them to %lu", s->name, n, i);
        return;
    }
    e->st.buf[stage][i].bytes = realloc(e->st.buf[stage][i].bytes, n);
    memcpy(e->st.buf[stage][i].bytes, p, n);
    e->st.buf[stage][i].b = NULL;
    e->st.buf[stage][i].n = n;
}

static void render_texture(id o, SEL s, id t, NSUInteger i)
{
    RENDER(o)
    if (i >= 8 || !is_a(t, C_TEXTURE) || !(((Texture *)t)->usage & 1)) {
        error("texture %lu is none that can be read", i);
        return;
    }
    e->st.tex[i] = (Texture *)t;
    hold(e->c, t);
}

static void render_sampler(id o, SEL s, id t, NSUInteger i)
{
    RENDER(o)
    if (i >= 16 || !is_a(t, C_SAMPLER)) {
        error("sampler %lu is none", i);
        return;
    }
    e->st.smp[i] = (Sampler *)t;
    hold(e->c, t);
}

static int bound_ok(Encoder *e, const mtlsim_function_t *f, int stage)
{
    State *st = &e->st;
    unsigned i;

    for (i = 0; i < f->num_args; i++) {
        const mtlsim_arg_t *a = &f->args[i];

        if (a->kind == MTLSIM_BUFFER) {
            if (a->index >= 5 || !(st->buf[stage][a->index].b ||
                                   st->buf[stage][a->index].bytes)) {
                error("%s function's buffer %d is not bound",
                      stage ? "a pixel" : "a vertex", a->index);
                return 0;
            }
            if (st->buf[stage][a->index].at % (a->comps == 16 ? 256 : 4)) {
                error("buffer %d at %zu", a->index,
                      st->buf[stage][a->index].at);
                return 0;
            }
        } else if (a->kind == MTLSIM_TEXTURE) {
            static const unsigned type[3] = { T_2D, T_3D, T_CUBE };
            Texture *t = st->tex[a->index];
            Texture *of = t && t->of ? t->of : t;

            if (!t || t->type != type[a->comps] ||
                a->uint != (t->f == F_X32S8 || t->f == F_R8U)) {
                error("texture %d is %s", a->index,
                      t ? "not of the function's kind" : "not bound");
                return 0;
            }
            if (of == e->pass->c[0].t || of == e->pass->c[1].t ||
                of == e->pass->z.t) {
                error("texture %d is a target", a->index);
                return 0;
            }
        } else if (a->kind == MTLSIM_SAMPLER) {
            const Sampler *m = st->smp[a->index];
            const Texture *t = st->tex[a->index & 7];

            if (!m) {
                error("sampler %d is not bound", a->index);
                return 0;
            }
            if (t && gpu_phone && (t->f == F_RGBA32F || t->f == F_R32F) &&
                (m->min || m->mag || m->mip == 2)) {
                error("a filter for a texture of 32 bit floats");
                return 0;
            }
        }
    }
    return 1;
}

static void render_draw(id o, SEL s, NSUInteger prim, NSUInteger first,
                        NSUInteger n)
{
    Op *op;
    unsigned i, k;
    RENDER(o)

    if (!e->st.p || !e->st.z || !n || (prim != 0 && prim != 1 && prim != 3)) {
        error("a draw of %lu vertices of primitive %lu, %s", n, prim,
              e->st.p ? "with a pipeline state" : "with none");
        return;
    }
    if (!bound_ok(e, e->st.p->vs, 0) || !bound_ok(e, e->st.p->fs, 1)) {
        return;
    }
    op = op_add(e->c, OP_DRAW);
    op->st = e->st;
    for (i = 0; i < 2; i++) {
        for (k = 0; k < 5; k++) {
            if (op->st.buf[i][k].bytes) {
                op->st.buf[i][k].bytes = malloc(e->st.buf[i][k].n);
                memcpy(op->st.buf[i][k].bytes, e->st.buf[i][k].bytes,
                       e->st.buf[i][k].n);
            }
        }
    }
    op->prim = prim;
    op->first = first;
    op->n = n;
    op->pass = e->pass;
    __sync_fetch_and_add(&counts.draws, 1);
}

/* --- What the shaders call --------------------------------------------------------------------- */

/* Derivatives and levels want what a value is in the pixels beside and below:
 * a quad's first three pixels are run to note the values, in the order they
 * are asked for, then each pixel to be had. */
#define NOTES 64
static __thread int noting, need_notes, have_notes, gone;
static __thread unsigned note_no, note_count[3];
static __thread float notes[3][NOTES][3];

static int slopes(const float v[3], float dx[3], float dy[3])
{
    unsigned k = note_no++, i;

    if (k >= NOTES) {
        return 0;
    }
    if (noting) {
        memcpy(notes[noting - 1][k], v, 12);
        note_count[noting - 1] = note_no;
        return 0;
    }
    if (!have_notes) {
        need_notes = 1;
        return 0;
    }
    if (k >= note_count[0] || k >= note_count[1] || k >= note_count[2]) {
        return 0;
    }
    for (i = 0; i < 3; i++) {
        dx[i] = notes[1][k][i] - notes[0][k][i];
        dy[i] = notes[2][k][i] - notes[0][k][i];
    }
    return 1;
}

API float mtlsim_derivative(int down, float x)
{
    float v[3] = { x, 0, 0 }, dx[3] = { 0 }, dy[3] = { 0 };

    slopes(v, dx, dy);
    return down ? dy[0] : dx[0];
}

API float mtlsim_exp2(float x) { return exp2f(x); }
API float mtlsim_log2(float x) { return log2f(x); }
API void mtlsim_discard(void) { gone = 1; }

API void mtlsim_expect(_Bool is)
{
    if (!is) {
        error("a shader asks for what this does not have");
    }
}

static void swizzle(const Texture *t, float *v)
{
    float w[4];
    int i;

    if (t->swizzle[0] == 2 && t->swizzle[1] == 3 && t->swizzle[2] == 4 &&
        t->swizzle[3] == 5) {
        return;
    }
    memcpy(w, v, 16);
    for (i = 0; i < 4; i++) {
        v[i] = t->swizzle[i] == 0 ? 0.0f : t->swizzle[i] == 1 ? 1.0f
                                         : w[t->swizzle[i] - 2];
    }
}

static void texel(const Texture *t, unsigned face, unsigned level, int x,
                  int y, int z, float *o)
{
    unsigned w = side(t->w, level), h = side(t->h, level);
    size_t row = row_of(t->f, w);

    if (is_bc(t->f)) {
        const uint8_t *b = t->p[face][level] +
                           (size_t)(z * ((h + 3) / 4) + y / 4) * row +
                           (size_t)(x / 4) * bytes_of(t->f);

        bc_load(t->f, b, (unsigned)(y % 4 * 4 + x % 4), o);
        return;
    }
    load(t->f, t->p[face][level] + ((size_t)z * h + y) * row +
                   (size_t)x * bytes_of(t->f), o);
}

API void mtlsim_read(const void *texture, int x, int y, int level, int uint,
                     void *out)
{
    const Texture *t = texture;
    uint32_t *u = out;

    if (level < 0 || (unsigned)level >= t->levels || x < 0 || y < 0 ||
        (unsigned)x >= side(t->w, (unsigned)level) ||
        (unsigned)y >= side(t->h, (unsigned)level)) {
        memset(out, 0, 16);
        return;
    }
    if (uint) {
        u[0] = t->f == F_X32S8 ? t->stencil[(size_t)y * t->w + x]
                               : t->p[0][0][(size_t)y * t->w + x];
        u[1] = u[2] = 0;
        u[3] = 1;
        return;
    }
    texel(t, 0, (unsigned)level, x, y, 0, out);
    swizzle(t, out);
}

API int mtlsim_size(const void *texture, int which, int level)
{
    const Texture *t = texture;

    return (int)side(which == 0 ? t->w : which == 1 ? t->h : t->d,
                     (unsigned)level);
}

/* the texel of a coordinate outside, -1: the border */
static int wrap(int v, int n, NSUInteger mode)
{
    int m;

    if (v >= 0 && v < n) {
        return v;
    }
    switch (mode) {
    case 2:
        m = v % n;
        return m < 0 ? m + n : m;
    case 3:
        m = v % (2 * n);
        m = m < 0 ? m + 2 * n : m;
        return m < n ? m : 2 * n - 1 - m;
    case 4: case 5:
        return -1;
    default:
        return v < 0 ? 0 : n - 1;
    }
}

static void sample_level(const Texture *t, const Sampler *m, int linear,
                         unsigned face, unsigned level, const float *uv,
                         int dims, float *o)
{
    const NSUInteger mode[3] = { m->s, m->t, m->r };
    int n[3], at[3][2], i, k, c;
    float f[3] = { 0, 0, 0 };

    n[0] = (int)side(t->w, level);
    n[1] = (int)side(t->h, level);
    n[2] = dims == 3 ? (int)side(t->d, level) : 1;
    for (i = 0; i < 3; i++) {
        double v = i < dims ? (double)uv[i] * n[i] : 0.0;
        int first;

        if (!(fabs(v) < 1e9)) {
            v = 0.0;
        }
        /* (a GPU has some 8 bits of a texel's side for the filter) */
        v = linear && i < dims ? floor((v - 0.5) * 256.0 + 0.5) / 256.0 : v;
        first = (int)floor(v);
        f[i] = linear && i < dims ? (float)(v - first) : 0.0f;
        at[i][0] = i < dims ? wrap(first, n[i], mode[i]) : 0;
        at[i][1] = i < dims ? wrap(first + 1, n[i], mode[i]) : 0;
    }
    o[0] = o[1] = o[2] = o[3] = 0.0f;
    for (k = 0; k < (linear ? dims == 3 ? 8 : 4 : 1); k++) {
        float w = (k & 1 ? f[0] : 1 - f[0]) * (k & 2 ? f[1] : 1 - f[1]) *
                  (k & 4 ? f[2] : 1 - f[2]);
        int x = at[0][k & 1], y = at[1][k >> 1 & 1], z = at[2][k >> 2 & 1];
        float v[4];

        if (w == 0.0f) {
            continue;
        }
        if (x < 0 || y < 0 || z < 0) {
            v[0] = v[1] = v[2] = m->border == 2;
            v[3] = m->border != 0;
        } else {
            texel(t, face, level, x, y, z, v);
        }
        for (c = 0; c < 4; c++) {
            o[c] += v[c] * w;
        }
    }
}

API void mtlsim_sample(const void *texture, const void *sampler, int shape,
                       float u, float v, float w, int has_level, float level,
                       void *out)
{
    const Texture *t = texture;
    const Sampler *m = sampler;
    int dims = shape == 1 ? 3 : 2, linear, i;
    float uv[3] = { u, v, w }, dx[3] = { 0 }, dy[3] = { 0 }, lod;
    float a[4], b[4], *o = out;
    unsigned face = 0, low;

    if (shape == 2) {
        float x = fabsf(u), y = fabsf(v), z = fabsf(w), s, r, l;

        if (z >= x && z >= y) {
            face = w < 0 ? 5 : 4; s = w < 0 ? -u : u; r = -v; l = z;
        } else if (y >= x) {
            face = v < 0 ? 3 : 2; s = u; r = v < 0 ? -w : w; l = y;
        } else {
            face = u < 0 ? 1 : 0; s = u < 0 ? w : -w; r = -v; l = x;
        }
        uv[0] = 0.5f * (s / l + 1.0f);
        uv[1] = 0.5f * (r / l + 1.0f);
        uv[2] = 0.0f;
    }
    if (has_level) {
        lod = level;
    } else if (t->levels > 1 || m->min != m->mag) {
        const double size[3] = { t->w, t->h, dims == 3 ? t->d : 0 };
        double lx = 0, ly = 0;

        slopes(uv, dx, dy);
        for (i = 0; i < dims; i++) {
            lx += (dx[i] * size[i]) * (dx[i] * size[i]);
            ly += (dy[i] * size[i]) * (dy[i] * size[i]);
        }
        lod = lx > ly ? (float)(0.5 * log2(lx))
                      : ly > 0 ? (float)(0.5 * log2(ly)) : -100.0f;
        lod += level;
    } else {
        note_no++; /* the same number in every pixel of the quad */
        if (noting && note_no <= NOTES) {
            note_count[noting - 1] = note_no;
        }
        lod = level;
    }
    lod = MIN(MAX(lod, m->lod_min), m->lod_max);
    linear = lod > 0.0f ? m->min == 1 : m->mag == 1;
    lod = m->mip == 0 ? 0.0f
                      : MIN(MAX(lod, 0.0f), (float)(t->levels - 1));
    if (m->mip == 2) {
        low = (unsigned)lod;
        sample_level(t, m, linear, face, low, uv, dims, a);
        if (lod > (float)low) {
            float k = lod - (float)low;

            sample_level(t, m, linear, face, low + 1, uv, dims, b);
            for (i = 0; i < 4; i++) {
                a[i] += (b[i] - a[i]) * k;
            }
        }
    } else {
        low = lod > 0.5f ? (unsigned)(ceilf(lod + 0.5f) - 1.0f) : 0;
        sample_level(t, m, linear, face, low, uv, dims, a);
    }
    swizzle(t, a);
    memcpy(o, a, 16);
}

/* --- The rasterizer --------------------------------------------------------------------------- */

typedef struct Vertex { float v[24][4]; } Vertex;

/* one primitive, for the pixels it covers */
typedef struct Prim {
    const Op *op;
    const Vertex *v[3];
    void *const *res;
    int n, front, x0, y0, x1, y1;
    /* a screen position's weights: one over w and what is over w are linear
     * on the screen, each value is the plane's through three of them */
    double w[3][3];         /* weight i: w[i][0] x + w[i][1] y + w[i][2] */
    double z[3];            /* z / w, where w is not 0 */
    double iw[3];
    uint64_t passed;
    int point;
    double px, py, half;
} Prim;

static float factor(NSUInteger f, const float *s, const float *d,
                    const float *k, int c)
{
    switch (f) {
    case 0: return 0;
    case 1: return 1;
    case 2: return s[c];
    case 3: return 1 - s[c];
    case 4: return s[3];
    case 5: return 1 - s[3];
    case 6: return d[c];
    case 7: return 1 - d[c];
    case 8: return d[3];
    case 9: return 1 - d[3];
    case 10: return c == 3 ? 1 : MIN(s[3], 1 - d[3]);
    case 11: return k[c];
    case 12: return 1 - k[c];
    case 13: return k[3];
    default: return 1 - k[3];
    }
}

static int passes(NSUInteger f, double a, double b)
{
    switch (f) {
    case 0: return 0;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    default: return 1;
    }
}

static uint8_t stencil_op(NSUInteger op, uint8_t v, uint8_t ref)
{
    switch (op) {
    case 1: return 0;
    case 2: return ref;
    case 3: return v == 255 ? 255 : v + 1;
    case 4: return v ? v - 1 : 0;
    case 5: return (uint8_t)~v;
    case 6: return (uint8_t)(v + 1);
    case 7: return (uint8_t)(v - 1);
    default: return v;
    }
}

static void pixel_run(const Prim *p, int x, int y, float out[8][4], float *z)
{
    const State *st = &p->op->st;
    const Pipeline *pl = st->p;
    const mtlsim_function_t *f = pl->fs;
    float in[28][4];
    double b[3] = { 1, 0, 0 }, q[3], sum = 0, px = x + 0.5, py = y + 0.5;
    unsigned i, nin = 0, var = 0;
    int k, c;

    for (k = 0; k < p->n; k++) {
        b[k] = p->n == 1 ? 1.0 : p->w[k][0] * px + p->w[k][1] * py +
                                 p->w[k][2];
        q[k] = b[k] * p->iw[k];
        sum += q[k];
    }
    if (z) {
        double v = 0;

        for (k = 0; k < p->n; k++) {
            v += b[k] * p->z[k];
        }
        *z = (float)v;
    }
    for (i = 0; i < f->num_args; i++) {
        const mtlsim_arg_t *a = &f->args[i];

        if (a->kind == MTLSIM_VARYING) {
            int from = pl->from[var++];

            if (a->index == 1 || p->n == 1) {
                memcpy(in[nin++], p->v[0]->v[from], 16);
                continue;
            }
            for (c = 0; c < a->comps; c++) {
                double v = 0;

                for (k = 0; k < p->n; k++) {
                    v += (a->index == 2 ? b[k] : q[k] / sum) *
                         p->v[k]->v[from][c];
                }
                in[nin][c] = (float)v;
            }
            nin++;
        } else if (a->kind == MTLSIM_POSITION) {
            in[nin][0] = (float)px;
            in[nin][1] = (float)py;
            in[nin][2] = z ? *z : 0.0f;
            in[nin++][3] = (float)sum;
        } else if (a->kind == MTLSIM_FACE) {
            memcpy(in[nin++], &p->front, 4);
        }
    }
    note_no = 0;
    gone = 0;
    f->run(in[0], p->res, out[0]);
}

static void pixel(Prim *p, int x, int y)
{
    const State *st = &p->op->st;
    const Pipeline *pl = st->p;
    const PassDesc *pass = p->op->pass;
    const Depth *d = st->z;
    const Stencil *face = NULL;
    Texture *zt = pass->z.t;
    float out[8][4], z = 0;
    size_t at = zt ? (size_t)y * zt->w + (size_t)x : 0;
    int ok = 1, i, c, was_noted = have_notes;

    need_notes = 0;
    pixel_run(p, x, y, out, &z);
    if (need_notes && !was_noted) {
        /* the quad's first three */
        int k, qx = x & ~1, qy = y & ~1;
        float other[8][4], oz;

        for (k = 0; k < 3; k++) {
            noting = k + 1;
            note_count[k] = 0;
            pixel_run(p, qx + (k == 1), qy + (k == 2), other, &oz);
        }
        noting = 0;
        have_notes = 1;
        pixel_run(p, x, y, out, &z);
        have_notes = 0;
    }
    if (gone) {
        return;
    }
    if (pl->out_depth >= 0) {
        z = out[pl->out_depth][0];
    }
    z = unit(z);
    if (zt) {
        double was, now;
        uint16_t h = 0;

        if (zt->f == F_D16) {
            h = (uint16_t)rint((double)z * 65535.0);
            now = h;
            memcpy(&h, zt->p[0][0] + at * 2, 2);
            was = h;
        } else {
            float v;

            memcpy(&v, zt->p[0][0] + at * 4, 4);
            was = v;
            now = z;
        }
        if (zt->f == F_D32S8 && (d->has[0] || d->has[1])) {
            int back = !p->front;

            face = d->has[back] ? &d->face[back] : NULL;
        }
        if (face) {
            uint8_t s = zt->stencil[at], to;

            ok = passes(face->compare, st->ref & face->read & 255,
                        s & face->read & 255);
            to = !ok ? stencil_op(face->fail, s, (uint8_t)st->ref) : s;
            if (ok) {
                ok = passes(d->compare, now, was);
                to = stencil_op(ok ? face->pass : face->zfail, s,
                                (uint8_t)st->ref);
            }
            zt->stencil[at] = (uint8_t)((s & ~face->write) |
                                        (to & face->write));
        } else {
            ok = passes(d->compare, now, was);
        }
        if (ok && d->write) {
            if (zt->f == F_D16) {
                h = (uint16_t)now;
                memcpy(zt->p[0][0] + at * 2, &h, 2);
            } else {
                memcpy(zt->p[0][0] + at * 4, &z, 4);
            }
        }
    }
    if (!ok) {
        return;
    }
    p->passed++;
    for (i = 0; i < 2; i++) {
        Texture *t = pass->c[i].t;
        const Blend *b = &pl->c[i];
        float s[4], w[4], v[4];
        uint8_t *to;

        if (!t || pl->target[i] < 0 || !b->mask) {
            continue;
        }
        memcpy(s, out[pl->target[i]], 16);
        for (c = pl->fs->outs[pl->target[i]].comps; c < 4; c++) {
            s[c] = c == 3;
        }
        to = t->p[0][0] + ((size_t)y * t->w + (size_t)x) * bytes_of(t->f);
        if (b->on) {
            load(t->f, to, w);
            for (c = 0; c < 4; c++) {
                s[c] = t->f == F_RG16F ? s[c] : unit(s[c]);
            }
            for (c = 0; c < 4; c++) {
                NSUInteger op = c < 3 ? b->op : b->op_a;
                float sf = factor(c < 3 ? b->src : b->src_a, s, w, st->k, c);
                float df = factor(c < 3 ? b->dst : b->dst_a, s, w, st->k, c);

                v[c] = op == 0 ? s[c] * sf + w[c] * df
                     : op == 1 ? s[c] * sf - w[c] * df
                     : op == 2 ? w[c] * df - s[c] * sf
                     : op == 3 ? MIN(s[c], w[c]) : MAX(s[c], w[c]);
            }
            memcpy(s, v, 16);
        }
        store(t->f, to, s, (unsigned)b->mask);
    }
}

static void bounds(Prim *p, double x0, double y0, double x1, double y1)
{
    const Rect *r = &p->op->st.sc;

    p->x0 = MAX((int)r->x, (int)MAX(floor(x0), -1e6));
    p->y0 = MAX((int)r->y, (int)MAX(floor(y0), -1e6));
    p->x1 = MIN((int)(r->x + r->w), (int)MIN(ceil(x1) + 1, 1e6));
    p->y1 = MIN((int)(r->y + r->h), (int)MIN(ceil(y1) + 1, 1e6));
}

/* A triangle, by its three vertices as they are, however far out or behind
 * they lie: nothing is cut and nothing loses precision. The weights are the
 * inverse of the matrix of (x, y, w): positive inside, in double. Where all
 * are in front and near, the places are rounded to 1/256 of a pixel first,
 * as a GPU has them, and the edges decided exactly. */
static void triangle(Prim *p)
{
    const State *st = &p->op->st;
    int pos = st->p->position, i, k, near = 1, x, y;
    double c[3][3], det, area, zz[3];
    int64_t fx[3], fy[3], e[3], ea[3], eb[3];

    for (i = 0; i < 3; i++) {
        const float *v = p->v[i]->v[pos];

        for (k = 0; k < 4; k++) {
            if (!isfinite(v[k])) {
                return;
            }
        }
        /* to pixels, still times w */
        c[i][0] = (v[0] * 0.5 + v[3] * 0.5) * st->vp.w + st->vp.x * v[3];
        c[i][1] = (v[3] * 0.5 - v[1] * 0.5) * st->vp.h + st->vp.y * v[3];
        c[i][2] = v[3];
        zz[i] = v[2];
        near &= v[3] > 1e-20f && fabs(c[i][0]) < 65536.0 * v[3] &&
                fabs(c[i][1]) < 65536.0 * v[3];
    }
    if (near) {
        for (i = 0; i < 3; i++) {
            fx[i] = llrint(c[i][0] / c[i][2] * 256.0);
            fy[i] = llrint(c[i][1] / c[i][2] * 256.0);
            c[i][0] = fx[i] / 256.0;
            c[i][1] = fy[i] / 256.0;
            p->iw[i] = 1.0 / c[i][2];
            p->z[i] = zz[i] / c[i][2];
            c[i][2] = 1.0;
        }
    } else {
        for (i = 0; i < 3; i++) {
            p->iw[i] = 1.0;
            p->z[i] = zz[i];
        }
    }
    det = c[0][0] * (c[1][1] * c[2][2] - c[2][1] * c[1][2]) -
          c[0][1] * (c[1][0] * c[2][2] - c[2][0] * c[1][2]) +
          c[0][2] * (c[1][0] * c[2][1] - c[2][0] * c[1][1]);
    if (det == 0.0 || !isfinite(det)) {
        return;
    }
    /* on a screen with y down: positive is clockwise */
    area = det;
    p->front = (area > 0) == !st->winding;
    if (st->cull == (p->front ? 1u : 2u)) {
        return;
    }
    for (i = 0; i < 3; i++) {
        const double *a = c[(i + 1) % 3], *b = c[(i + 2) % 3];

        p->w[i][0] = (a[1] * b[2] - b[1] * a[2]) / det;
        p->w[i][1] = (a[2] * b[0] - b[2] * a[0]) / det;
        p->w[i][2] = (a[0] * b[1] - b[0] * a[1]) / det;
    }
    if (near) {
        bounds(p, MIN(MIN(c[0][0], c[1][0]), c[2][0]) - 1,
               MIN(MIN(c[0][1], c[1][1]), c[2][1]) - 1,
               MAX(MAX(c[0][0], c[1][0]), c[2][0]),
               MAX(MAX(c[0][1], c[1][1]), c[2][1]));
        for (i = 0; i < 3; i++) {
            int a = (i + 1) % 3, b = (i + 2) % 3;

            if (det < 0) {
                k = a; a = b; b = k;
            }
            ea[i] = fy[a] - fy[b];
            eb[i] = fx[b] - fx[a];
            e[i] = -(ea[i] * fx[a] + eb[i] * fy[a]);
            /* what lies on an edge is its triangle's, if that is a top or
             * a left one */
            if (!(ea[i] > 0 || (ea[i] == 0 && eb[i] > 0))) {
                e[i] -= 1;
            }
        }
    } else {
        bounds(p, -1e6, -1e6, 1e6, 1e6);
    }
    for (y = p->y0; y < p->y1; y++) {
        for (x = p->x0; x < p->x1; x++) {
            if (near) {
                int64_t sx = x * 256 + 128, sy = y * 256 + 128;

                if ((ea[0] * sx + eb[0] * sy + e[0]) < 0 ||
                    (ea[1] * sx + eb[1] * sy + e[1]) < 0 ||
                    (ea[2] * sx + eb[2] * sy + e[2]) < 0) {
                    continue;
                }
            } else {
                double px = x + 0.5, py = y + 0.5, sum = 0;
                int in = 1;

                for (i = 0; i < 3; i++) {
                    double v = p->w[i][0] * px + p->w[i][1] * py + p->w[i][2];

                    in &= v > 0.0 || (v == 0.0 &&
                                      (p->w[i][0] > 0.0 ||
                                       (p->w[i][0] == 0.0 &&
                                        p->w[i][1] > 0.0)));
                    sum += v;
                }
                if (!in || !(sum > 0.0)) {
                    continue; /* sum is one over w: behind the eye */
                }
            }
            pixel(p, x, y);
        }
    }
}

/* where a vertex is on the screen; 0: nowhere */
static int place(const State *st, const Vertex *v, double *x, double *y,
                 double *z, double *iw)
{
    const float *c = v->v[st->p->position];

    if (!(c[3] > 1e-20f) || !isfinite(c[0]) || !isfinite(c[1])) {
        return 0;
    }
    *x = (c[0] / (double)c[3] * 0.5 + 0.5) * st->vp.w + st->vp.x;
    *y = (0.5 - c[1] / (double)c[3] * 0.5) * st->vp.h + st->vp.y;
    *z = c[2] / (double)c[3];
    *iw = 1.0 / c[3];
    return fabs(*x) < 1e7 && fabs(*y) < 1e7;
}

static void point(Prim *p)
{
    const State *st = &p->op->st;
    double x, y, half;
    int i, k;

    p->n = 1;
    p->front = 1;
    if (!place(st, p->v[0], &x, &y, &p->z[0], &p->iw[0])) {
        return;
    }
    half = (st->p->size < 0 ? 1.0
                            : MAX(1.0f, p->v[0]->v[st->p->size][0])) * 0.5;
    bounds(p, x - half - 1, y - half - 1, x + half, y + half);
    for (i = p->y0; i < p->y1; i++) {
        for (k = p->x0; k < p->x1; k++) {
            if (k + 0.5 >= x - half && k + 0.5 < x + half &&
                i + 0.5 >= y - half && i + 0.5 < y + half) {
                pixel(p, k, i);
            }
        }
    }
}

/* a pixel for each step of the longer side */
static void line(Prim *p)
{
    const State *st = &p->op->st;
    double x[2], y[2], dx, dy, len;
    int i, k, steep, from, to;

    p->n = 2;
    p->front = 1;
    for (i = 0; i < 2; i++) {
        if (!place(st, p->v[i], &x[i], &y[i], &p->z[i], &p->iw[i])) {
            return;
        }
    }
    dx = x[1] - x[0];
    dy = y[1] - y[0];
    len = dx * dx + dy * dy;
    if (len == 0.0) {
        return;
    }
    p->w[1][0] = dx / len;
    p->w[1][1] = dy / len;
    p->w[1][2] = -(x[0] * dx + y[0] * dy) / len;
    p->w[0][0] = -p->w[1][0];
    p->w[0][1] = -p->w[1][1];
    p->w[0][2] = 1.0 - p->w[1][2];
    steep = fabs(dy) > fabs(dx);
    bounds(p, MIN(x[0], x[1]) - 1, MIN(y[0], y[1]) - 1,
           MAX(x[0], x[1]) + 1, MAX(y[0], y[1]) + 1);
    from = steep ? p->y0 : p->x0;
    to = steep ? p->y1 : p->x1;
    for (i = from; i < to; i++) {
        double a = steep ? y[0] : x[0], l = steep ? dy : dx;
        double t = (i + 0.5 - a) / l;

        if (t < 0.0 || t >= 1.0) {
            continue;
        }
        k = (int)floor(steep ? x[0] + dx * t : y[0] + dy * t);
        if (k < (steep ? p->x0 : p->y0) || k >= (steep ? p->x1 : p->y1)) {
            continue;
        }
        pixel(p, steep ? k : i, steep ? i : k);
    }
}

static void resources(const mtlsim_function_t *f, const State *st, int stage,
                      void **out)
{
    unsigned i;

    for (i = 0; i < f->num_args; i++) {
        const mtlsim_arg_t *a = &f->args[i];

        if (a->kind == MTLSIM_BUFFER) {
            *out++ = st->buf[stage][a->index].bytes
                         ? st->buf[stage][a->index].bytes
                         : st->buf[stage][a->index].b->p +
                               st->buf[stage][a->index].at;
        } else if (a->kind == MTLSIM_TEXTURE) {
            *out++ = st->tex[a->index];
        } else if (a->kind == MTLSIM_SAMPLER) {
            *out++ = st->smp[a->index];
        }
    }
}

static void run_draw(const Op *op)
{
    const Pipeline *pl = op->st.p;
    void *vres[32], *fres[32];
    unsigned per = op->prim == 0 ? 1 : op->prim == 1 ? 2 : 3, i, k;
    static __thread Vertex v[3];
    Prim p;

    memset(&p, 0, sizeof(p));
    p.op = op;
    p.res = fres;
    resources(pl->vs, &op->st, 0, vres);
    resources(pl->fs, &op->st, 1, fres);
    for (i = 0; i + per <= op->n; i += per) {
        for (k = 0; k < per; k++) {
            uint32_t in[4] = { (uint32_t)(op->first + i + k), 0, 0, 0 };

            pl->vs->run((const float *)in, vres, v[k].v[0]);
            p.v[k] = &v[k];
        }
        p.n = (int)per;
        if (per == 3) {
            triangle(&p);
        } else if (per == 2) {
            line(&p);
        } else {
            point(&p);
        }
    }
    if (op->st.count_mode) {
        uint64_t n;
        uint8_t *at = op->pass->counts->p + op->st.count_at;

        memcpy(&n, at, 8);
        n += p.passed;
        memcpy(at, &n, 8);
    }
}

static void run_begin(const PassDesc *d)
{
    unsigned i;
    size_t k, n;

    for (i = 0; i < 2; i++) {
        Texture *t = d->c[i].t;

        if (t && d->c[i].load == 2) {
            unsigned b = bytes_of(t->f);
            uint8_t v[16];

            store(t->f, v, d->c[i].c, 15);
            for (k = 0, n = (size_t)t->w * t->h; k < n; k++) {
                memcpy(t->p[0][0] + k * b, v, b);
            }
        } else if (t && d->c[i].load == 0) {
            memset(t->p[0][0], 0x5a, (size_t)t->w * t->h * bytes_of(t->f));
        }
    }
    if (d->z.t && d->z.load == 2) {
        float z = unit((float)d->z.z);
        uint16_t h = (uint16_t)rint(z * 65535.0);

        for (k = 0, n = (size_t)d->z.t->w * d->z.t->h; k < n; k++) {
            if (d->z.t->f == F_D16) {
                memcpy(d->z.t->p[0][0] + k * 2, &h, 2);
            } else {
                memcpy(d->z.t->p[0][0] + k * 4, &z, 4);
            }
        }
    }
    if (d->s.t && d->s.load == 2) {
        memset(d->s.t->stencil, (int)d->s.s, (size_t)d->s.t->w * d->s.t->h);
    }
}

static void run_transfer(const Op *op)
{
    Texture *t = op->t;
    unsigned z, y, rows = is_bc(t->f) ? ((unsigned)op->size.h + 3) / 4
                                      : (unsigned)op->size.h;
    size_t row = op->option == 2 ? op->size.w
                                 : row_of(t->f, (unsigned)op->size.w);

    for (z = 0; z < op->size.d; z++) {
        for (y = 0; y < rows; y++) {
            uint8_t *m = op->b->p + op->at + z * op->image + y * op->row;
            uint8_t *x = (op->option == 2 ? t->stencil
                                          : t->p[op->slice][op->level]) +
                         ((size_t)z * rows + y) * row;

            if (op->kind == OP_FILL) {
                memcpy(x, m, row);
            } else {
                memcpy(m, x, row);
            }
        }
    }
}

static void *queue_run(void *arg)
{
    Queue *q = arg;

    for (;;) {
        Commands *c;
        const Op *op;
        unsigned i;

        pthread_mutex_lock(&q->lock);
        while (!q->head) {
            pthread_cond_wait(&q->cond, &q->lock);
        }
        c = q->head;
        q->head = c->next;
        if (!q->head) {
            q->tail = &q->head;
        }
        pthread_mutex_unlock(&q->lock);
        if (lag) {
            usleep((unsigned)lag * 1000);
        }
        for (op = c->ops; op; op = op->next) {
            switch (op->kind) {
            case OP_BEGIN: run_begin(op->pass); break;
            case OP_DRAW: run_draw(op); break;
            case OP_FILL: case OP_READ: run_transfer(op); break;
            case OP_COPY: {
                size_t n = (size_t)op->t->w * op->t->h;

                memcpy(op->t->p[0][0], op->a->p[0][0], n * bytes_of(op->t->f));
                if (op->t->stencil) {
                    memcpy(op->t->stencil, op->a->stencil, n);
                }
                break;
            }
            default: break;
            }
        }
        commands_let_go(c);
        __atomic_store_n(&c->status, 4, __ATOMIC_RELEASE);
        for (i = 0; i < c->handlers; i++) {
            c->handler[i]->invoke(c->handler[i], &c->o);
        }
        pthread_mutex_lock(&q->lock);
        q->done = c->number;
        pthread_cond_broadcast(&q->cond);
        pthread_mutex_unlock(&q->lock);
        drop(c);
    }
    return NULL;
}

static id new_queue(id dev)
{
    Queue *q = make(C_QUEUE, sizeof(*q), NULL);

    (void)dev;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->cond, NULL);
    q->tail = &q->head;
    pthread_create(&q->thread, NULL, queue_run, q);
    pthread_detach(q->thread);
    m_retain(&q->o); /* the thread's: a queue stays */
    return &q->o;
}

/* --- The device ------------------------------------------------------------------------------------ */

static signed char device_family(id o, SEL s, long f)
{
    (void)o; (void)s;
    return gpu_mac ? 0 : f == 2002 ? !gpu_phone : f >= 1001 && f <= 1007;
}

static signed char device_bc(id o) { (void)o; return !gpu_phone; }
static signed char device_filter(id o) { (void)o; return !gpu_phone; }

API id mtlsim_device(void)
{
    static id device;

    pthread_once(&once, setup);
    if (!device) {
        device = make(C_DEVICE, sizeof(*device), NULL);
    }
    return device;
}

API void mtlsim_counts(MtlsimCounts *out)
{
    *out = counts;
}

#define SETTER(name, type, member, given) \
    static void name(id o, SEL s, given v) \
    { (void)s; ((type *)o)->member = v; }
SETTER(td_type, TextureDesc, type, NSUInteger)
SETTER(td_format, TextureDesc, f, NSUInteger)
SETTER(td_w, TextureDesc, w, NSUInteger)
SETTER(td_h, TextureDesc, h, NSUInteger)
SETTER(td_d, TextureDesc, d, NSUInteger)
SETTER(td_levels, TextureDesc, levels, NSUInteger)
SETTER(td_usage, TextureDesc, usage, NSUInteger)
SETTER(td_storage, TextureDesc, storage, NSUInteger)
SETTER(pd_depth, PipelineDesc, depth, NSUInteger)
SETTER(pd_stencil, PipelineDesc, stencil, NSUInteger)
SETTER(b_f, Blend, f, NSUInteger)
SETTER(b_mask, Blend, mask, NSUInteger)
SETTER(b_on, Blend, on, signed char)
SETTER(b_src, Blend, src, NSUInteger)
SETTER(b_dst, Blend, dst, NSUInteger)
SETTER(b_op, Blend, op, NSUInteger)
SETTER(b_src_a, Blend, src_a, NSUInteger)
SETTER(b_dst_a, Blend, dst_a, NSUInteger)
SETTER(b_op_a, Blend, op_a, NSUInteger)
SETTER(dd_compare, Depth, compare, NSUInteger)
SETTER(dd_write, Depth, write, signed char)
SETTER(sd_compare, Stencil, compare, NSUInteger)
SETTER(sd_fail, Stencil, fail, NSUInteger)
SETTER(sd_zfail, Stencil, zfail, NSUInteger)
SETTER(sd_pass, Stencil, pass, NSUInteger)
SETTER(sd_read, Stencil, read, uint32_t)
SETTER(sd_write, Stencil, write, uint32_t)
SETTER(m_min, Sampler, min, NSUInteger)
SETTER(m_mag, Sampler, mag, NSUInteger)
SETTER(m_mip, Sampler, mip, NSUInteger)
SETTER(m_s, Sampler, s, NSUInteger)
SETTER(m_t, Sampler, t, NSUInteger)
SETTER(m_r, Sampler, r, NSUInteger)
SETTER(m_border, Sampler, border, NSUInteger)
SETTER(a_load, Attachment, load, NSUInteger)
SETTER(a_store, Attachment, store, NSUInteger)

static void method(Class_ *c, const char *name, void *imp)
{
    c->imps[sel_registerName(name)->index] = (Imp)imp;
}

static void setup(void)
{
    static const char *const names[C_COUNT] = {
        "string", "data", "pool", "device", "command queue",
        "command buffer", "blit encoder", "render encoder", "buffer",
        "texture", "library", "function", "pipeline state", "depth state",
        "sampler", "error", "texture descriptor", "pipeline descriptor",
        "list of colours", "colour", "depth descriptor",
        "stencil descriptor", "sampler descriptor", "pass descriptor",
        "list of attachments", "attachment"
    };
    static const struct { int c; const char *name; void *imp; } list[] = {
        { C_POOL, "drain", pool_drain },
        { C_STRING, "UTF8String", string_utf8 },
        { C_STRING, "localizedDescription", error_text },
        { C_DEVICE, "newBufferWithLength:options:", new_buffer },
        { C_DEVICE, "newTextureWithDescriptor:", new_texture },
        { C_DEVICE, "newLibraryWithData:error:", new_library },
        { C_DEVICE, "newRenderPipelineStateWithDescriptor:error:", new_pipeline },
        { C_DEVICE, "newDepthStencilStateWithDescriptor:", new_depth },
        { C_DEVICE, "newSamplerStateWithDescriptor:", new_sampler },
        { C_DEVICE, "newCommandQueue", new_queue },
        { C_QUEUE, "commandBuffer", queue_commands },
        { C_BUFFER, "contents", buffer_contents },
        { C_TEXTURE, "newTextureViewWithPixelFormat:", texture_view },
        { C_LIBRARY, "newFunctionWithName:", library_function },
        { C_COMMANDS, "commit", commands_commit },
        { C_COMMANDS, "status", commands_status },
        { C_COMMANDS, "waitUntilCompleted", commands_wait },
        { C_COMMANDS, "addCompletedHandler:", commands_handler },
        { C_COMMANDS, "error", commands_error },
        { C_COMMANDS, "GPUStartTime", commands_time },
        { C_COMMANDS, "GPUEndTime", commands_time },
        { C_COMMANDS, "blitCommandEncoder", commands_blit },
        { C_COMMANDS, "renderCommandEncoderWithDescriptor:", commands_render },
        { C_BLIT, "endEncoding", encoder_end },
        { C_BLIT, "copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:options:", blit_fill },
        { C_BLIT, "copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:options:", blit_read },
        { C_BLIT, "copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:", blit_copy },
        { C_RENDER, "endEncoding", encoder_end },
        { C_RENDER, "setRenderPipelineState:", render_pipeline },
        { C_RENDER, "setDepthStencilState:", render_depth },
        { C_RENDER, "setStencilReferenceValue:", render_ref },
        { C_RENDER, "setViewport:", render_viewport },
        { C_RENDER, "setScissorRect:", render_scissor },
        { C_RENDER, "setCullMode:", render_cull },
        { C_RENDER, "setFrontFacingWinding:", render_winding },
        { C_RENDER, "setDepthClipMode:", render_clip },
        { C_RENDER, "setBlendColorRed:green:blue:alpha:", render_blend },
        { C_RENDER, "setVisibilityResultMode:offset:", render_count },
        { C_RENDER, "setVertexBuffer:offset:atIndex:", render_buffer },
        { C_RENDER, "setVertexBufferOffset:atIndex:", render_offset },
        { C_RENDER, "setVertexBytes:length:atIndex:", render_bytes },
        { C_RENDER, "setFragmentBuffer:offset:atIndex:", render_buffer },
        { C_RENDER, "setFragmentBufferOffset:atIndex:", render_offset },
        { C_RENDER, "setFragmentBytes:length:atIndex:", render_bytes },
        { C_RENDER, "setFragmentTexture:atIndex:", render_texture },
        { C_RENDER, "setFragmentSamplerState:atIndex:", render_sampler },
        { C_RENDER, "drawPrimitives:vertexStart:vertexCount:", render_draw },
        { C_TEXTURE_DESC, "setTextureType:", td_type },
        { C_TEXTURE_DESC, "setPixelFormat:", td_format },
        { C_TEXTURE_DESC, "setWidth:", td_w },
        { C_TEXTURE_DESC, "setHeight:", td_h },
        { C_TEXTURE_DESC, "setDepth:", td_d },
        { C_TEXTURE_DESC, "setMipmapLevelCount:", td_levels },
        { C_TEXTURE_DESC, "setStorageMode:", td_storage },
        { C_TEXTURE_DESC, "setUsage:", td_usage },
        { C_PIPELINE_DESC, "setVertexFunction:", set_function },
        { C_PIPELINE_DESC, "setFragmentFunction:", set_function },
        { C_PIPELINE_DESC, "colorAttachments", pipeline_desc_colors },
        { C_PIPELINE_DESC, "setDepthAttachmentPixelFormat:", pd_depth },
        { C_PIPELINE_DESC, "setStencilAttachmentPixelFormat:", pd_stencil },
        { C_COLOR_ARRAY, "objectAtIndexedSubscript:", colors_at },
        { C_COLOR, "setPixelFormat:", b_f },
        { C_COLOR, "setWriteMask:", b_mask },
        { C_COLOR, "setBlendingEnabled:", b_on },
        { C_COLOR, "setSourceRGBBlendFactor:", b_src },
        { C_COLOR, "setDestinationRGBBlendFactor:", b_dst },
        { C_COLOR, "setRgbBlendOperation:", b_op },
        { C_COLOR, "setSourceAlphaBlendFactor:", b_src_a },
        { C_COLOR, "setDestinationAlphaBlendFactor:", b_dst_a },
        { C_COLOR, "setAlphaBlendOperation:", b_op_a },
        { C_DEPTH_DESC, "setDepthCompareFunction:", dd_compare },
        { C_DEPTH_DESC, "setDepthWriteEnabled:", dd_write },
        { C_DEPTH_DESC, "setFrontFaceStencil:", set_face },
        { C_DEPTH_DESC, "setBackFaceStencil:", set_face },
        { C_STENCIL_DESC, "setStencilCompareFunction:", sd_compare },
        { C_STENCIL_DESC, "setStencilFailureOperation:", sd_fail },
        { C_STENCIL_DESC, "setDepthFailureOperation:", sd_zfail },
        { C_STENCIL_DESC, "setDepthStencilPassOperation:", sd_pass },
        { C_STENCIL_DESC, "setReadMask:", sd_read },
        { C_STENCIL_DESC, "setWriteMask:", sd_write },
        { C_SAMPLER_DESC, "setMinFilter:", m_min },
        { C_SAMPLER_DESC, "setMagFilter:", m_mag },
        { C_SAMPLER_DESC, "setMipFilter:", m_mip },
        { C_SAMPLER_DESC, "setSAddressMode:", m_s },
        { C_SAMPLER_DESC, "setTAddressMode:", m_t },
        { C_SAMPLER_DESC, "setRAddressMode:", m_r },
        { C_SAMPLER_DESC, "setBorderColor:", m_border },
        { C_SAMPLER_DESC, "setLodMinClamp:", set_lod },
        { C_SAMPLER_DESC, "setLodMaxClamp:", set_lod },
        { C_PASS_DESC, "colorAttachments", pass_colors },
        { C_PASS_DESC, "depthAttachment", pass_depth },
        { C_PASS_DESC, "stencilAttachment", pass_stencil },
        { C_PASS_DESC, "setVisibilityResultBuffer:", pass_counts },
        { C_ATTACHMENTS, "objectAtIndexedSubscript:", attachments_at },
        { C_ATTACHMENT, "setTexture:", attachment_texture },
        { C_ATTACHMENT, "setLoadAction:", a_load },
        { C_ATTACHMENT, "setStoreAction:", a_store },
        { C_ATTACHMENT, "setClearColor:", attachment_color },
        { C_ATTACHMENT, "setClearDepth:", attachment_z },
        { C_ATTACHMENT, "setClearStencil:", attachment_s },
    };
    static void *const news[8] = {
        pool_new, NULL, texture_desc_new, pipeline_desc_new, depth_desc_new,
        stencil_desc_new, sampler_desc_new, pass_desc_new
    };
    const char *gpu = getenv("MTLSIM_GPU");
    unsigned i;

    gpu_mac = gpu && !strcmp(gpu, "mac");
    gpu_phone = gpu && !strcmp(gpu, "phone");
    lag = getenv("MTLSIM_LAG") ? atoi(getenv("MTLSIM_LAG")) : 0;
    for (i = 0; i < C_COUNT; i++) {
        classes[i].name = names[i];
        method(&classes[i], "retain", m_retain);
        method(&classes[i], "release", m_release);
        method(&classes[i], "respondsToSelector:", m_responds);
    }
    for (i = 0; i < 8; i++) {
        metas[i].name = class_names[i];
        class_objects[i].isa = &metas[i];
        class_objects[i].refs = 1;
        class_objects[i].fixed = 1;
        if (news[i]) {
            method(&metas[i], "new", news[i]);
        }
    }
    method(&metas[1], "stringWithUTF8String:", string_with);
    for (i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
        method(&classes[list[i].c], list[i].name, list[i].imp);
    }
    if (!gpu_mac) {
        /* what an older system's device does not answer to */
        method(&classes[C_DEVICE], "supportsFamily:", device_family);
        method(&classes[C_DEVICE], "supportsBCTextureCompression", device_bc);
        method(&classes[C_DEVICE], "supports32BitFloatFiltering",
               device_filter);
        method(&classes[C_TEXTURE], "newTextureViewWithPixelFormat:textureType:levels:slices:swizzle:",
               texture_swizzled);
    }
}
