/* SPIR-V to AIR (hw/xbox/nv2a/pgraph/d3d/spv-air.c): what the translated
 * functions compute, against the SPIR-V they are from on a Vulkan driver.
 *
 *   test-spv-air-gpu <native.so> <module dir> <list> [rounds]
 *
 * native.so is what metal/air_native.py made of the libraries: the AIR as
 * this machine's code. A line of the list is a state: its vertex, geometry
 * (or -) and pixel module, whether its vertices are points, and the places
 * of its vertex and its pixel function in native.so (or -1).
 *
 * Both sides are given the same values, drawn at random. The vertex and the
 * geometry stage are run by the driver as the two they are, with their
 * outputs captured, for lists, strips, indexed draws and every vertex
 * format the renderer has; the AIR has all of that in its one function. The
 * pixel stage is drawn over a few pixels, with a depth, and says what it
 * discards.
 *
 * Exit 1 where they differ by more than the drivers' own exp2 and the like
 * do. Where exp2 leaves what a float holds, or log2 is asked for none, a
 * driver gives what it likes, and what is made of it is not compared; how
 * often that was is said. The slope of a triangle that is next to a line
 * hangs on the last bits of its vertices: where the two sides' slopes differ
 * each has to be right for the vertices that side gave. And a vertex's place
 * is rounded to sixteenths of a pixel: one between two may go either way, in
 * no more than one value of a thousand. SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <spirv/unified1/spirv.h>
#include <vulkan/vulkan.h>

#include "hw/xbox/nv2a/pgraph/d3d/spv-air.h"
#include "hw/xbox/nv2a/pgraph/spv/glslc.h"
#include "metal/mtlsim.h"

#define CHECK(x) \
    do { \
        VkResult result_ = (x); \
        if (result_) { \
            fprintf(stderr, "%s:%d: Vulkan %d\n", __FILE__, __LINE__, \
                    result_); \
            exit(2); \
        } \
    } while (0)
#define SIDE 4           /* pixels, and texels */
#define VERTICES 24
#define UBO_BYTES 65536

static VkPhysicalDevice gpu;
static VkDevice dev;
static VkQueue queue;
static VkCommandPool pool;
static VkPhysicalDeviceMemoryProperties memory;
static unsigned long long rng = 0x9e3779b97f4a7c15ull;
static unsigned compared, failures, unsaid;
static unsigned slopes, sixteenths;
static int edge; /* the function run last met a value without an answer */
static double worst;

static unsigned rnd(void)
{
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    return (unsigned)(rng >> 33);
}

static float rndf(void)
{
    return (float)((int)(rnd() % 4001) - 2000) / 1000.0f;
}

/* --- Vulkan ---------------------------------------------------------------- */

typedef struct Buffer {
    VkBuffer b;
    VkDeviceMemory m;
    void *p;
} Buffer;

static VkDeviceMemory memory_for(const VkMemoryRequirements *r, unsigned want)
{
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    VkDeviceMemory m;
    unsigned i;

    for (i = 0; i < memory.memoryTypeCount; i++) {
        if ((r->memoryTypeBits >> i & 1) &&
            (memory.memoryTypes[i].propertyFlags & want) == want) {
            break;
        }
    }
    assert(i < memory.memoryTypeCount);
    ai.allocationSize = r->size;
    ai.memoryTypeIndex = i;
    CHECK(vkAllocateMemory(dev, &ai, NULL, &m));
    return m;
}

static Buffer buffer(size_t size, VkBufferUsageFlags usage)
{
    VkBufferCreateInfo ci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    VkMemoryRequirements r;
    Buffer b;

    ci.size = size;
    ci.usage = usage;
    CHECK(vkCreateBuffer(dev, &ci, NULL, &b.b));
    vkGetBufferMemoryRequirements(dev, b.b, &r);
    b.m = memory_for(&r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    CHECK(vkBindBufferMemory(dev, b.b, b.m, 0));
    CHECK(vkMapMemory(dev, b.m, 0, size, 0, &b.p));
    return b;
}

typedef struct Image {
    VkImage i;
    VkImageView v;
} Image;

/* shape: 0 2D, 1 3D, 2 a cube */
static Image image(VkFormat format, VkImageUsageFlags usage,
                   VkImageAspectFlags aspect, unsigned shape)
{
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    VkMemoryRequirements r;
    Image im;

    ci.flags = shape == 2 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = shape == 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent.width = ci.extent.height = SIDE;
    ci.extent.depth = shape == 1 ? SIDE : 1;
    ci.mipLevels = 1;
    ci.arrayLayers = shape == 2 ? 6 : 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = usage;
    CHECK(vkCreateImage(dev, &ci, NULL, &im.i));
    vkGetImageMemoryRequirements(dev, im.i, &r);
    CHECK(vkBindImageMemory(dev, im.i, memory_for(&r, 0), 0));
    vi.image = im.i;
    vi.viewType = shape == 1 ? VK_IMAGE_VIEW_TYPE_3D
                : shape == 2 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = ci.arrayLayers;
    CHECK(vkCreateImageView(dev, &vi, NULL, &im.v));
    return im;
}

static VkCommandBuffer begin(void)
{
    VkCommandBufferAllocateInfo ai = {
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO
    };
    VkCommandBufferBeginInfo bi = {
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
    };
    VkCommandBuffer c;

    ai.commandPool = pool;
    ai.commandBufferCount = 1;
    CHECK(vkAllocateCommandBuffers(dev, &ai, &c));
    CHECK(vkBeginCommandBuffer(c, &bi));
    return c;
}

static void finish(VkCommandBuffer c)
{
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };

    CHECK(vkEndCommandBuffer(c));
    si.commandBufferCount = 1;
    si.pCommandBuffers = &c;
    CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
    CHECK(vkQueueWaitIdle(queue));
    vkFreeCommandBuffers(dev, pool, 1, &c);
}

static void barrier(VkCommandBuffer c, VkImage i, VkImageAspectFlags aspect,
                    unsigned layers, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };

    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = i;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = layers;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                         NULL, 1, &b);
}

static VkShaderModule module(const uint32_t *w, size_t n)
{
    VkShaderModuleCreateInfo ci = {
        VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO
    };
    VkShaderModule m;

    ci.codeSize = n * 4;
    ci.pCode = w;
    CHECK(vkCreateShaderModule(dev, &ci, NULL, &m));
    return m;
}

/* --- The modules ------------------------------------------------------------ */

typedef struct Spv {
    uint32_t *w;
    size_t n;
} Spv;

static Spv spv_read(const char *dir, const char *name)
{
    char path[1024];
    FILE *f;
    Spv s;
    long size;

    snprintf(path, sizeof(path), "%s/%s.spv", dir, name);
    f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    s.w = malloc((size_t)size);
    s.n = (size_t)size / 4;
    if (fread(s.w, 4, s.n, f) != s.n) {
        exit(2);
    }
    fclose(f);
    return s;
}

/* What of a module the test has to know */
typedef struct Var {
    unsigned id, storage, type, location, binding, builtin, comps, block;
    int is_int;
} Var;

typedef struct Info {
    Var v[80];
    unsigned nv;
    unsigned ubo_type;
} Info;

#define NONE 0xffffffffu
#define EACH(s, p) \
    for (p = (s).w + 5; p < (s).w + (s).n; p += p[0] >> 16)
#define OP(p) ((p)[0] & 0xffff)

static const uint32_t *def_of(Spv s, unsigned id, unsigned from, unsigned to)
{
    const uint32_t *p;

    EACH (s, p) {
        if (OP(p) >= from && OP(p) <= to && p[1] == id) {
            return p;
        }
    }
    return NULL;
}

static unsigned decoration(Spv s, unsigned id, unsigned what)
{
    const uint32_t *p;

    EACH (s, p) {
        if (OP(p) == SpvOpDecorate && p[1] == id && p[2] == what) {
            return (p[0] >> 16) > 3 ? p[3] : 1;
        }
    }
    return NONE;
}

static unsigned member_decoration(Spv s, unsigned id, unsigned m, unsigned what)
{
    const uint32_t *p;

    EACH (s, p) {
        if (OP(p) == SpvOpMemberDecorate && p[1] == id && p[2] == m &&
            p[3] == what) {
            return (p[0] >> 16) > 4 ? p[4] : 1;
        }
    }
    return NONE;
}

static const uint32_t *type_of(Spv s, unsigned id)
{
    return def_of(s, id, SpvOpTypeVoid, SpvOpTypeFunction);
}

static Info info_of(Spv s)
{
    const uint32_t *p;
    Info in;

    memset(&in, 0, sizeof(in));
    EACH (s, p) {
        const uint32_t *t;
        Var *v;

        if (OP(p) != SpvOpVariable || p[3] == SpvStorageClassFunction ||
            p[3] == SpvStorageClassPrivate) {
            continue;
        }
        assert(in.nv < 80);
        v = &in.v[in.nv++];
        v->id = p[2];
        v->storage = p[3];
        t = type_of(s, p[1]);
        v->type = t[3];
        t = type_of(s, v->type);
        if (OP(t) == SpvOpTypeArray || OP(t) == SpvOpTypeRuntimeArray) {
            if (v->storage == SpvStorageClassInput) {
                t = type_of(s, t[2]); /* a geometry shader's */
            }
        }
        v->location = decoration(s, v->id, SpvDecorationLocation);
        v->binding = decoration(s, v->id, SpvDecorationBinding);
        v->builtin = decoration(s, v->id, SpvDecorationBuiltIn);
        v->block = OP(t) == SpvOpTypeStruct ? t[1] : 0;
        v->comps = OP(t) == SpvOpTypeVector ? t[3] : 1;
        if (OP(t) == SpvOpTypeVector) {
            t = type_of(s, t[2]);
        }
        v->is_int = OP(t) == SpvOpTypeInt;
        if (v->storage == SpvStorageClassUniform) {
            in.ubo_type = v->block;
        }
    }
    return in;
}

/* The uniform block moved out of the textures' numbers, which are their own
 * in Metal */
#define UBO_BINDING 20

static void move_ubo(Spv s)
{
    Info in = info_of(s);
    unsigned i;
    uint32_t *p;

    for (i = 0; i < in.nv; i++) {
        if (in.v[i].storage != SpvStorageClassUniform) {
            continue;
        }
        for (p = s.w + 5; p < s.w + s.n; p += p[0] >> 16) {
            if (OP(p) == SpvOpDecorate && p[1] == in.v[i].id &&
                p[2] == SpvDecorationBinding) {
                p[3] = UBO_BINDING;
            }
        }
    }
}

/* The last stage before the rasterizer with its outputs captured: slot i of
 * 16 bytes is output variable i, the position and the size behind them */
static Spv captured(Spv s, const Info *in, unsigned *slots)
{
    const uint32_t *p;
    Spv o;
    unsigned entry = 0, i, k = 0, done = 0, slot = 0;

    o.w = malloc((s.n + 1024) * 4);
    memcpy(o.w, s.w, 20);
    k = 5;
    EACH (s, p) {
        if (OP(p) == SpvOpEntryPoint) {
            entry = p[2];
        }
    }
    *slots = 2;
    for (i = 0; i < in->nv; i++) {
        *slots += in->v[i].storage == SpvStorageClassOutput &&
                  in->v[i].location != NONE;
    }
    EACH (s, p) {
        unsigned n = p[0] >> 16, op = OP(p), j;

        if ((op == SpvOpDecorate || op == SpvOpMemberDecorate) && !done) {
            const unsigned what[3] = { SpvDecorationXfbBuffer,
                                       SpvDecorationXfbStride,
                                       SpvDecorationOffset };

            done = 1;
            for (i = 0; i < in->nv; i++) {
                const Var *v = &in->v[i];
                unsigned of[3];

                if (v->storage != SpvStorageClassOutput) {
                    continue;
                }
                of[0] = 0;
                of[1] = *slots * 16;
                of[2] = (v->location != NONE ? slot
                         : v->builtin == SpvBuiltInPointSize ? *slots - 1
                                                             : *slots - 2) * 16;
                for (j = 0; j < (v->block ? 2u : 3u); j++) {
                    o.w[k++] = 4u << 16 | SpvOpDecorate;
                    o.w[k++] = v->id;
                    o.w[k++] = what[j];
                    o.w[k++] = of[j];
                }
                slot += v->location != NONE;
                for (j = 0; v->block && j < 2; j++) {
                    unsigned b = j ? SpvBuiltInPointSize : SpvBuiltInPosition;
                    unsigned m;

                    for (m = 0; m < 4; m++) {
                        if (member_decoration(s, v->block, m,
                                              SpvDecorationBuiltIn) == b) {
                            o.w[k++] = 5u << 16 | SpvOpMemberDecorate;
                            o.w[k++] = v->block;
                            o.w[k++] = m;
                            o.w[k++] = SpvDecorationOffset;
                            o.w[k++] = (*slots - 2 + j) * 16;
                        }
                    }
                }
            }
        }
        memcpy(o.w + k, p, n * 4);
        k += n;
        if (op == SpvOpCapability && k == 5 + n) {
            o.w[k++] = 2u << 16 | SpvOpCapability;
            o.w[k++] = SpvCapabilityTransformFeedback;
        }
        if (op == SpvOpEntryPoint) {
            o.w[k++] = 3u << 16 | SpvOpExecutionMode;
            o.w[k++] = entry;
            o.w[k++] = SpvExecutionModeXfb;
        }
    }
    o.n = k;
    return o;
}

/* --- Values ----------------------------------------------------------------- */

/* A uniform block's worth of values that mean something */
static void fill(Spv s, unsigned type, unsigned at, unsigned char *to,
                 const char *name)
{
    const uint32_t *t = type_of(s, type);
    unsigned i, v;
    float f;

    switch (OP(t)) {
    case SpvOpTypeStruct:
        for (i = 0; i + 2 < (t[0] >> 16); i++) {
            const uint32_t *p;
            const char *n = "";

            EACH (s, p) {
                if (OP(p) == SpvOpMemberName && p[1] == type && p[2] == i) {
                    n = (const char *)(p + 3);
                }
            }
            fill(s, t[2 + i], at + member_decoration(s, type, i,
                                                     SpvDecorationOffset),
                 to, n);
        }
        break;
    case SpvOpTypeArray: {
        const uint32_t *n = NULL, *p;
        unsigned stride = decoration(s, type, SpvDecorationArrayStride);

        EACH (s, p) {
            if (OP(p) == SpvOpConstant && p[2] == t[3]) {
                n = p;
            }
        }
        for (i = 0; i < n[3]; i++) {
            fill(s, t[2], at + i * stride, to, name);
        }
        break;
    }
    case SpvOpTypeMatrix:
        for (i = 0; i < t[3]; i++) {
            fill(s, t[2], at + i * 16, to, name);
        }
        break;
    case SpvOpTypeVector:
        for (i = 0; i < t[3]; i++) {
            fill(s, t[2], at + i * 4, to, name);
        }
        if (!strcmp(name, "clipRegion")) {
            /* most of the time none of the picture is cut away */
            unsigned r[4] = { rnd() % 5 == 0 ? 1 : 0, 0, 100, 100 };

            memcpy(to + at, r, 16);
        } else if (!strcmp(name, "clipRange")) {
            float r[4] = { 0.0f, 16777215.0f, -1e30f, 1e30f };

            memcpy(to + at, r, 16);
        } else if (!strcmp(name, "surfaceScale")) {
            float r[2] = { 1.0f, 1.0f };

            memcpy(to + at, r, 8);
        } else if (!strcmp(name, "surfaceSize")) {
            float r[2] = { 640.0f, 480.0f };

            memcpy(to + at, r, 8);
        }
        break;
    case SpvOpTypeInt:
        v = rnd() % 16;
        if (!strcmp(name, "alphaFunc")) {
            v = rnd() % 2 ? 7 : rnd() % 8;
        } else if (!strncmp(name, "comb", 4) || !strncmp(name, "colorKey", 8)) {
            v = rnd() << 8 ^ rnd();
            if (!strcmp(name, "combCtl")) {
                /* as many stages as there are, and the bit that keeps the
                 * choice between two sums from being made of any float */
                v = (v & 0xffffff00u) | 0x100 | rnd() % 9;
            }
        }
        memcpy(to + at, &v, 4);
        break;
    default:
        f = rndf();
        memcpy(to + at, &f, 4);
        break;
    }
}

/* The stage that runs any program gets one of the corpus's */
static unsigned char *programs;
static unsigned num_programs;
#define PROGRAM_BYTES (136 * 16)

static void programs_read(const char *dir)
{
    char path[1024];
    FILE *f;
    long size;

    snprintf(path, sizeof(path), "%s/programs.bin", dir);
    f = fopen(path, "rb");
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    programs = malloc((size_t)size + 1);
    num_programs = (unsigned)size / (4 + PROGRAM_BYTES);
    if (fread(programs, 1, (size_t)size, f) != (size_t)size) {
        num_programs = 0;
    }
    fclose(f);
}

static void put_program(unsigned char *to, Spv s, unsigned type)
{
    const uint32_t *t = type_of(s, type), *p;
    const unsigned char *from = NULL;
    unsigned i;

    for (i = 0; i + 2 < (t[0] >> 16); i++) {
        EACH (s, p) {
            const char *name = (const char *)(p + 3);
            unsigned at;

            if (OP(p) != SpvOpMemberName || p[1] != type || p[2] != i ||
                (strcmp(name, "vpCode") && strcmp(name, "vpFlags"))) {
                continue;
            }
            if (!num_programs) {
                fprintf(stderr, "no programs.bin in the corpus\n");
                exit(2);
            }
            if (!from) {
                from = programs + (size_t)(rnd() % num_programs) *
                                      (4 + PROGRAM_BYTES);
            }
            at = member_decoration(s, type, i, SpvDecorationOffset);
            if (!strcmp(name, "vpCode")) {
                memcpy(to + at, from + 4, PROGRAM_BYTES);
            } else {
                memcpy(to + at, from, 4);
            }
        }
    }
}

static int differ(const float *a, const float *b, unsigned n, double *by)
{
    unsigned i;
    int bad = 0;

    *by = 0;
    for (i = 0; i < n; i++) {
        double d, scale;

        if (isnan(a[i]) || isnan(b[i])) {
            bad |= isnan(a[i]) != isnan(b[i]);
            continue;
        }
        if (a[i] == b[i]) {
            continue;
        }
        if (isinf(a[i]) || isinf(b[i])) {
            /* past what a float holds on one side alone */
            bad |= fabs((double)(isinf(a[i]) ? b[i] : a[i])) < 1e30;
            continue;
        }
        scale = fmax(1.0, fmax(fabs(a[i]), fabs(b[i])));
        d = fabs((double)a[i] - b[i]) / scale;
        *by = fmax(*by, d);
    }
    return bad || *by > 2e-3;
}

/* --- The AIR's side ----------------------------------------------------------- */

typedef struct Texture {
    int shape, uint;
    float t[6 * SIDE * SIDE][4];
} Texture;

static int discarded;
static Texture textures[4]; /* 2D, 3D, cube, 2D of uints */

void mtlsim_expect(_Bool is) { assert(is); }
void mtlsim_discard(void) { discarded = 1; }
float mtlsim_derivative(int down, float x)
{
    (void)down;
    (void)x;
    return 0.0f; /* every pixel has the same */
}
float mtlsim_exp2(float x)
{
    edge |= !(fabsf(x) <= 120.0f);
    return exp2f(x);
}
float mtlsim_log2(float x)
{
    edge |= !(x >= 1e-37f && x <= 3e38f);
    return log2f(x);
}
int mtlsim_size(const void *t, int side, int level)
{
    (void)t;
    (void)side;
    assert(level == 0);
    return SIDE;
}
static int texel(float u)
{
    int v = (int)floorf(u * SIDE);

    return u != u ? 0 : v < 0 || u < 0 ? 0 : v >= SIDE || u >= 1 ? SIDE - 1 : v;
}
void mtlsim_sample(const void *texture, const void *sampler, int shape, float u,
                   float v, float w, int has_level, float level, void *out)
{
    const Texture *t = texture;
    unsigned layer = 0;

    (void)sampler;
    (void)has_level;
    (void)level;
    assert(t->shape == shape && !t->uint);
    if (shape == 1) {
        layer = (unsigned)texel(w);
    } else if (shape == 2) {
        float x = fabsf(u), y = fabsf(v), z = fabsf(w), s, r, m;

        if (z >= x && z >= y) {
            layer = w < 0 ? 5 : 4; s = w < 0 ? -u : u; r = -v; m = z;
        } else if (y >= x) {
            layer = v < 0 ? 3 : 2; s = u; r = v < 0 ? -w : w; m = y;
        } else {
            layer = u < 0 ? 1 : 0; s = u < 0 ? w : -w; r = -v; m = x;
        }
        u = 0.5f * (s / m + 1.0f);
        v = 0.5f * (r / m + 1.0f);
    }
    memcpy(out, t->t[(layer * SIDE + (unsigned)texel(v)) * SIDE +
                     (unsigned)texel(u)], 16);
}
void mtlsim_read(const void *texture, int x, int y, int level, int uint,
                 void *out)
{
    const Texture *t = texture;

    assert(level == 0 && uint == t->uint);
    memset(out, 0, 16);
    if (x >= 0 && y >= 0 && x < SIDE && y < SIDE) {
        memcpy(out, t->t[y * SIDE + x], 16);
    }
}

/* --- The vertex stages --------------------------------------------------------- */

static PFN_vkCmdBindTransformFeedbackBuffersEXT bind_capture;
static PFN_vkCmdBeginTransformFeedbackEXT begin_capture;
static PFN_vkCmdEndTransformFeedbackEXT end_capture;
static Buffer ubo, vertices, indices, capture, staging;
static VkDescriptorSetLayout set_layout;
static VkPipelineLayout layout;
static VkDescriptorSet set;

static const struct {
    VkFormat vk;
    unsigned air, words;
} formats[] = {
    { VK_FORMAT_R32_SFLOAT, SPV_AIR_FMT_FLOAT | 0, 1 },
    { VK_FORMAT_R32G32_SFLOAT, SPV_AIR_FMT_FLOAT | 1, 2 },
    { VK_FORMAT_R32G32B32_SFLOAT, SPV_AIR_FMT_FLOAT | 2, 3 },
    { VK_FORMAT_R32G32B32A32_SFLOAT, SPV_AIR_FMT_FLOAT | 3, 4 },
    { VK_FORMAT_R8G8B8A8_UNORM, SPV_AIR_FMT_UNORM8 | 3, 1 },
    { VK_FORMAT_B8G8R8A8_UNORM, SPV_AIR_FMT_UNORM8 | SPV_AIR_FMT_BGRA | 3, 1 },
    { VK_FORMAT_R16G16_SNORM, SPV_AIR_FMT_SNORM16 | 1, 1 },
    { VK_FORMAT_R16G16B16A16_SNORM, SPV_AIR_FMT_SNORM16 | 3, 2 },
};

static void complain(const char *what, const char *a, const char *b,
                     unsigned n, unsigned out, const float *want,
                     const float *got, double by)
{
    if (failures++ < 20) {
        printf("%s %s %s: vertex or pixel %u, output %u: "
               "%g %g %g %g, AIR %g %g %g %g (%g)\n", what, a, b, n, out,
               want[0], want[1], want[2], want[3], got[0], got[1], got[2],
               got[3], by);
    }
}

/* An output's location by its name, NONE: there is none */
static unsigned named(Spv s, const Info *in, const char *name)
{
    const uint32_t *p;
    unsigned i;

    EACH (s, p) {
        if (OP(p) != SpvOpName || strcmp((const char *)(p + 2), name)) {
            continue;
        }
        for (i = 0; i < in->nv; i++) {
            if (in->v[i].id == p[1] &&
                in->v[i].storage == SpvStorageClassOutput) {
                return in->v[i].location;
            }
        }
    }
    return NONE;
}

/* Whether m is what glsl/geom.c's calc_triz makes of three vertices, by z
 * or by w */
static int slope_is(float m, const float *a, const float *b, const float *c)
{
    double ux = (double)b[0] - a[0], uy = (double)b[1] - a[1];
    double vx = (double)c[0] - a[0], vy = (double)c[1] - a[1];
    double det = ux * vy - vx * uy;
    int w;

    for (w = 0; w < 2; w++) {
        double p = w ? ((double)a[3] - b[3]) / ((double)b[3] * a[3])
                     : (double)b[2] - a[2];
        double q = w ? ((double)a[3] - c[3]) / ((double)c[3] * a[3])
                     : (double)c[2] - a[2];
        double dx = fabs((p * vy - q * uy) / det);
        double dy = fabs((q * ux - p * vx) / det);
        double d = fmax(dx, dy);
        /* what rounding the two differences alone comes to */
        double most = (fabs(p) + fabs(q)) *
                      (fabs(ux) + fabs(uy) + fabs(vx) + fabs(vy)) /
                      fabs(det) * 2.4e-7;

        if (fabs(d - m) <= 5e-3 * fmax(1.0, d) + most) {
            return 1;
        }
    }
    return 0;
}

static void compare_vertices(const char *vn, const char *gn, Spv vs, Spv gs,
                             int points, const mtlsim_function_t *f)
{
    Info vi = info_of(vs), gi, *oi;
    Spv last = gs.w ? gs : vs, cap;
    VkShaderModule vm, gm = VK_NULL_HANDLE;
    unsigned slope_at, corner_at[3];
    unsigned slots, i, n, in_verts = 1, out_verts = 1, out_prim = 1, prims;
    int strip = rnd() & 1, indexed = rnd() & 1, turn = 0;
    unsigned base = rnd() % 3, start = rnd() % 2, step;
    VkPipelineShaderStageCreateInfo st[2];
    VkVertexInputBindingDescription bd[16];
    VkVertexInputAttributeDescription ad[16];
    VkPipelineVertexInputStateCreateInfo vis = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO
    };
    VkPipelineInputAssemblyStateCreateInfo ia = {
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO
    };
    VkPipelineRasterizationStateCreateInfo rs = {
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO
    };
    VkPipelineRenderingCreateInfo pr = {
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
    };
    VkGraphicsPipelineCreateInfo pi = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
    };
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    VkPipeline pipe;
    VkCommandBuffer c;
    SpvAirDraw d;
    unsigned nb = 0;
    float *words = vertices.p;
    unsigned *idx = indices.p;
    VkDeviceSize zero = 0, whole = VK_WHOLE_SIZE;

    memset(&d, 0, sizeof(d));
    memset(st, 0, sizeof(st));
    for (i = 0; i < 65536 / 4; i++) {
        words[i] = rnd() & 1 ? rndf() : (float)rnd() * 1e-9f;
    }
    memset(ubo.p, 0, UBO_BYTES);
    if (vi.ubo_type) {
        fill(vs, vi.ubo_type, 0, ubo.p, "");
        put_program(ubo.p, vs, vi.ubo_type);
    }
    for (i = 0; i < vi.nv; i++) {
        const Var *v = &vi.v[i];
        unsigned k, stride, off;

        if (v->storage != SpvStorageClassInput || v->location == NONE) {
            continue;
        }
        k = rnd() % (sizeof(formats) / sizeof(formats[0]));
        off = rnd() % 64;
        stride = 4 + rnd() % 4;
        bd[nb].binding = nb;
        bd[nb].stride = stride * 4;
        bd[nb].inputRate = points ? VK_VERTEX_INPUT_RATE_INSTANCE
                                  : VK_VERTEX_INPUT_RATE_VERTEX;
        ad[nb].location = v->location;
        ad[nb].binding = nb;
        ad[nb].format = v->is_int ? VK_FORMAT_R32_SINT : formats[k].vk;
        ad[nb].offset = 0;
        d.attrs[v->location].offset = off + nb * 700;
        d.attrs[v->location].stride = stride;
        d.attrs[v->location].format = formats[k].air;
        nb++;
    }
    if (gs.w) {
        if (!spv_air_geometry(gs.w, gs.n, &in_verts, &out_verts, &out_prim)) {
            fprintf(stderr, "%s: not a geometry shader\n", gn);
            exit(2);
        }
        if (in_verts == 4) {
            /* quads and strips of them: only the second's asks for the
             * primitive's number, to leave out every other */
            Info g4 = info_of(gs);

            for (strip = 0, i = 0; i < g4.nv; i++) {
                strip |= g4.v[i].builtin == SpvBuiltInPrimitiveId;
            }
        }
    } else {
        strip = 0;
        if (points) {
            out_verts = 6;
        }
    }
    step = !strip ? in_verts : in_verts == 4 ? 2 : 1;
    n = strip ? VERTICES - in_verts % 2 : VERTICES / in_verts * in_verts;
    prims = strip ? (n - in_verts) / step + 1 : n / in_verts;
    turn = strip && in_verts == 3;
    for (i = 0; i < n + start; i++) {
        idx[i] = rnd() % 40;
    }
    d.flags = (indexed ? SPV_AIR_DRAW_INDEXED : 0) |
              (turn ? SPV_AIR_DRAW_STRIP : 0);
    d.start = start;
    d.base_vertex = base;
    d.step = step;

    vm = module(vs.w, vs.n);
    gi = gs.w ? info_of(gs) : vi;
    oi = &gi;
    cap = captured(last, oi, &slots);
    slope_at = named(last, oi, "triMZ");
    corner_at[0] = named(last, oi, "vtxPos0");
    corner_at[1] = named(last, oi, "vtxPos1");
    corner_at[2] = named(last, oi, "vtxPos2");
    if (gs.w) {
        gm = module(cap.w, cap.n);
    } else {
        vkDestroyShaderModule(dev, vm, NULL);
        vm = module(cap.w, cap.n);
    }
    for (i = 0; i < 2; i++) {
        st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[i].pName = "main";
    }
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vm;
    st[1].stage = VK_SHADER_STAGE_GEOMETRY_BIT;
    st[1].module = gm;
    vis.vertexBindingDescriptionCount = nb;
    vis.pVertexBindingDescriptions = bd;
    vis.vertexAttributeDescriptionCount = nb;
    vis.pVertexAttributeDescriptions = ad;
    ia.topology =
        !gs.w ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
        : in_verts == 2 ? (strip ? VK_PRIMITIVE_TOPOLOGY_LINE_STRIP
                                 : VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
        : in_verts == 3 ? (strip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                 : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        : strip ? VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY
                : VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY;
    rs.rasterizerDiscardEnable = VK_TRUE;
    rs.lineWidth = 1.0f;
    pi.pNext = &pr;
    pi.stageCount = gs.w ? 2 : 1;
    pi.pStages = st;
    pi.pVertexInputState = &vis;
    pi.pInputAssemblyState = &ia;
    pi.pRasterizationState = &rs;
    pi.layout = layout;
    CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, NULL, &pipe));
    /* what is never written shows */
    for (i = 0; i < 1u << 20 >> 2; i++) {
        ((float *)capture.p)[i] = 12345.0f;
    }
    c = begin();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &set, 0, NULL);
    for (i = 0; i < nb; i++) {
        VkDeviceSize off = d.attrs[ad[i].location].offset * 4;

        vkCmdBindVertexBuffers(c, i, 1, &vertices.b, &off);
    }
    vkCmdBindIndexBuffer(c, indices.b, 0, VK_INDEX_TYPE_UINT32);
    ri.renderArea.extent.width = ri.renderArea.extent.height = 1;
    ri.layerCount = 1;
    vkCmdBeginRendering(c, &ri);
    bind_capture(c, 0, 1, &capture.b, &zero, &whole);
    begin_capture(c, 0, 0, NULL, NULL);
    if (points) {
        if (indexed) {
            for (i = 0; i < n; i++) {
                vkCmdDraw(c, 4, 1, 0, idx[start + i] + base);
            }
        } else {
            vkCmdDraw(c, 4, n, 0, start + base);
        }
    } else if (indexed) {
        vkCmdDrawIndexed(c, n, 1, start, (int)base, 0);
    } else {
        vkCmdDraw(c, n, 1, start + base, 0);
    }
    end_capture(c, 0, 0, NULL, NULL);
    vkCmdEndRendering(c);
    finish(c);

    for (i = 0; i < prims * out_verts; i++) {
        float in[56][4], out[40][4];
        void *res[56];
        const float *want = (const float *)capture.p + i * slots * 4;
        unsigned a, nin = 0, nres = 0, o, slot;

        if (points) {
            static const unsigned char corner[6] = { 0, 1, 2, 3, 2, 1 };

            want = (const float *)capture.p +
                   (i / 6 * 4 + corner[i % 6]) * slots * 4;
        }
        memset(in, 0, sizeof(in));
        for (a = 0; a < f->num_args; a++) {
            const mtlsim_arg_t *arg = &f->args[a];

            if (arg->kind == MTLSIM_VERTEX_ID) {
                memcpy(in[nin++], &i, 4);
            } else {
                assert(arg->kind == MTLSIM_BUFFER);
                res[nres++] = arg->index == SPV_AIR_BUF_UNIFORMS ? ubo.p
                            : arg->index == SPV_AIR_BUF_DRAW ? (void *)&d
                            : arg->index == SPV_AIR_BUF_VERTICES ? vertices.p
                                                                 : indices.p;
            }
        }
        edge = 0;
        f->run(in[0], res, out[0]);
        if (edge) {
            unsaid++;
            continue;
        }
        for (o = 0; o < f->num_outs; o++) {
            const mtlsim_arg_t *arg = &f->outs[o];
            const float *w = want;
            double by;

            if (arg->kind == MTLSIM_POSITION) {
                w += (slots - 2) * 4;
                out[o][1] = -out[o][1];
            } else if (arg->kind == MTLSIM_SIZE) {
                w += (slots - 1) * 4;
            } else {
                unsigned at = (unsigned)atoi(arg->name + 9), k;

                slot = 0;
                for (k = 0; k < oi->nv; k++) {
                    if (oi->v[k].storage == SpvStorageClassOutput &&
                        oi->v[k].location != NONE) {
                        if (oi->v[k].location == at) {
                            break;
                        }
                        slot++;
                    }
                }
                assert(k < oi->nv);
                w += slot * 4;
            }
            compared++;
            if (differ(w, out[o], (unsigned)arg->comps, &by)) {
                float both[2][4] = { { 0 }, { 0 } };

                memcpy(both[0], w, 4u * (unsigned)arg->comps);
                memcpy(both[1], out[o], 4u * (unsigned)arg->comps);
                if (arg->kind == MTLSIM_VARYING && arg->comps == 4) {
                    unsigned at = (unsigned)atoi(arg->name + 9);
                    double rest;

                    if ((at == corner_at[0] || at == corner_at[1] ||
                         at == corner_at[2]) &&
                        fabsf(w[0] - out[o][0]) <= 0.0626f &&
                        fabsf(w[1] - out[o][1]) <= 0.0626f &&
                        !differ(w + 2, out[o] + 2, 2, &rest)) {
                        sixteenths++;
                        continue;
                    }
                }
                if (arg->kind == MTLSIM_VARYING && arg->comps == 1 &&
                    slope_at != NONE &&
                    (unsigned)atoi(arg->name + 9) == slope_at) {
                    const float *a[2][3];
                    unsigned k, at;

                    for (k = 0; k < 3; k++) {
                        a[0][k] = a[1][k] = NULL;
                        for (at = 0, slot = 0; at < oi->nv; at++) {
                            if (oi->v[at].storage != SpvStorageClassOutput ||
                                oi->v[at].location == NONE) {
                                continue;
                            }
                            if (oi->v[at].location == corner_at[k]) {
                                a[0][k] = want + slot * 4;
                            }
                            slot++;
                        }
                        for (at = 0; at < f->num_outs; at++) {
                            if (f->outs[at].kind == MTLSIM_VARYING &&
                                (unsigned)atoi(f->outs[at].name + 9) ==
                                    corner_at[k]) {
                                a[1][k] = out[at];
                            }
                        }
                    }
                    if (a[0][0] && a[0][1] && a[0][2] && a[1][0] && a[1][1] &&
                        a[1][2] &&
                        slope_is(w[0], a[0][0], a[0][1], a[0][2]) &&
                        slope_is(out[o][0], a[1][0], a[1][1], a[1][2])) {
                        slopes++;
                        continue;
                    }
                }
                complain("vertex", vn, gn, i, o, both[0], both[1], by);
            } else {
                worst = fmax(worst, by);
            }
        }
    }
    vkDestroyPipeline(dev, pipe, NULL);
    vkDestroyShaderModule(dev, vm, NULL);
    vkDestroyShaderModule(dev, gm, NULL);
    free(cap.w);
}

/* --- The pixel stage ------------------------------------------------------------ */

static Buffer varyings;
static Image target, zbuffer, tex[4];
static VkSampler sampler;

static VkShaderModule vertex_for(const Info *in)
{
    char src[8192];
    size_t n;
    unsigned i;
    GlslcResult r;
    VkShaderModule m;

    n = (size_t)sprintf(src, "#version 450\nlayout(binding = 21, std140) "
                        "uniform V { vec4 v[32]; };\n");
    for (i = 0; i < in->nv; i++) {
        const Var *v = &in->v[i];

        if (v->storage == SpvStorageClassInput && v->location != NONE) {
            n += (size_t)sprintf(src + n, "layout(location = %u) out %s%.0u "
                                 "o%u;\n", v->location,
                                 v->comps > 1 ? "vec" : "float",
                                 v->comps > 1 ? v->comps : 0, v->location);
        }
    }
    n += (size_t)sprintf(src + n, "void main() {\n");
    for (i = 0; i < in->nv; i++) {
        const Var *v = &in->v[i];

        if (v->storage == SpvStorageClassInput && v->location != NONE) {
            n += (size_t)sprintf(src + n, "    o%u = v[%u]%s;\n", v->location,
                                 v->location, v->comps == 1 ? ".x"
                                 : v->comps == 2 ? ".xy"
                                 : v->comps == 3 ? ".xyz" : "");
        }
    }
    sprintf(src + n, "    float x = float((gl_VertexIndex & 1) << 2);\n"
            "    float y = float((gl_VertexIndex & 2) << 1);\n"
            "    gl_Position = vec4(x - 1.0, y - 1.0, v[31].x, 1.0);\n}\n");
    memset(&r, 0, sizeof(r));
    if (!glslc_compile(GLSLC_STAGE_VERTEX, src, NULL, &r)) {
        fprintf(stderr, "%s\n%s line %d\n", src, r.error, r.error_line);
        exit(2);
    }
    m = module(r.words, r.num_words);
    glslc_result_free_words(&r);
    free(r.uniforms.members);
    free(r.push_constants.members);
    return m;
}

static void compare_pixels(const char *fn, Spv fs, const mtlsim_function_t *f)
{
    Info in = info_of(fs);
    float (*v)[4] = varyings.p, z;
    VkWriteDescriptorSet w[16];
    VkDescriptorImageInfo ii[16];
    VkShaderModule vm, fm;
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vis = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO
    };
    VkPipelineInputAssemblyStateCreateInfo ia = {
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO
    };
    VkViewport vp = { 0, 0, SIDE, SIDE, 0, 1 };
    VkRect2D sc = { { 0, 0 }, { SIDE, SIDE } };
    VkPipelineViewportStateCreateInfo vs = {
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO
    };
    VkPipelineRasterizationStateCreateInfo rs = {
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO
    };
    VkPipelineMultisampleStateCreateInfo ms = {
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO
    };
    VkPipelineDepthStencilStateCreateInfo ds = {
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO
    };
    VkPipelineColorBlendAttachmentState ba;
    VkPipelineColorBlendStateCreateInfo bs = {
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO
    };
    VkFormat format = VK_FORMAT_R32G32B32A32_SFLOAT;
    VkPipelineRenderingCreateInfo pr = {
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO
    };
    VkGraphicsPipelineCreateInfo pi = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO
    };
    VkRenderingAttachmentInfo ca = {
        VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO
    }, da = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    VkBufferImageCopy copy[2];
    VkPipeline pipe;
    VkCommandBuffer c;
    unsigned i, k, nw = 0, x, y, seen = 0;
    int shapes[16];

    memset(ubo.p, 0, UBO_BYTES);
    if (in.ubo_type) {
        fill(fs, in.ubo_type, 0, ubo.p, "");
    }
    for (i = 0; i < 32; i++) {
        for (k = 0; k < 4; k++) {
            v[i][k] = rndf();
        }
        v[i][3] = 0.25f * (float)(1 + rnd() % 8);
    }
    v[31][0] = z = (float)(rnd() % 1000) / 1000.0f;
    memset(w, 0, sizeof(w));
    memset(ii, 0, sizeof(ii));
    for (i = 0; i < in.nv; i++) {
        const Var *u = &in.v[i];
        const uint32_t *t, *of;
        unsigned shape;

        if (u->storage != SpvStorageClassUniformConstant) {
            continue;
        }
        t = type_of(fs, u->type);
        t = type_of(fs, t[2]); /* the sampled image's image */
        of = type_of(fs, t[2]);
        shape = t[3] == SpvDim3D ? 1 : t[3] == SpvDimCube ? 2 : 0;
        shapes[u->binding] = OP(of) == SpvOpTypeInt ? 3 : (int)shape;
        ii[nw].sampler = sampler;
        ii[nw].imageView = tex[shapes[u->binding]].v;
        ii[nw].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        w[nw].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[nw].dstSet = set;
        w[nw].dstBinding = u->binding;
        w[nw].descriptorCount = 1;
        w[nw].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[nw].pImageInfo = &ii[nw];
        nw++;
    }
    if (nw) {
        vkUpdateDescriptorSets(dev, nw, w, 0, NULL);
    }
    vm = vertex_for(&in);
    fm = module(fs.w, fs.n);
    memset(st, 0, sizeof(st));
    for (i = 0; i < 2; i++) {
        st[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[i].pName = "main";
    }
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vm;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fm;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vs.viewportCount = vs.scissorCount = 1;
    vs.pViewports = &vp;
    vs.pScissors = &sc;
    rs.lineWidth = 1.0f;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE; /* it is seen from the front */
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    memset(&ba, 0, sizeof(ba));
    ba.colorWriteMask = 15;
    bs.attachmentCount = 1;
    bs.pAttachments = &ba;
    pr.colorAttachmentCount = 1;
    pr.pColorAttachmentFormats = &format;
    pr.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    pi.pNext = &pr;
    pi.stageCount = 2;
    pi.pStages = st;
    pi.pVertexInputState = &vis;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vs;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &bs;
    pi.layout = layout;
    CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, NULL, &pipe));
    c = begin();
    ca.imageView = target.v;
    ca.imageLayout = da.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ca.loadOp = da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    for (i = 0; i < 4; i++) {
        ca.clearValue.color.float32[i] = 12345.0f;
    }
    da.imageView = zbuffer.v;
    da.clearValue.depthStencil.depth = 0.0f;
    ri.renderArea = sc;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ri.pDepthAttachment = &da;
    vkCmdBeginRendering(c, &ri);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &set, 0, NULL);
    vkCmdDraw(c, 3, 1, 0, 0);
    vkCmdEndRendering(c);
    barrier(c, target.i, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_GENERAL,
            VK_IMAGE_LAYOUT_GENERAL);
    barrier(c, zbuffer.i, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    memset(copy, 0, sizeof(copy));
    copy[0].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy[0].imageSubresource.layerCount = 1;
    copy[0].imageExtent.width = copy[0].imageExtent.height = SIDE;
    copy[0].imageExtent.depth = 1;
    copy[1] = copy[0];
    copy[1].imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    copy[1].bufferOffset = 4096;
    vkCmdCopyImageToBuffer(c, target.i, VK_IMAGE_LAYOUT_GENERAL, staging.b, 1,
                           &copy[0]);
    vkCmdCopyImageToBuffer(c, zbuffer.i, VK_IMAGE_LAYOUT_GENERAL, staging.b, 1,
                           &copy[1]);
    finish(c);
    vkDestroyPipeline(dev, pipe, NULL);
    vkDestroyShaderModule(dev, vm, NULL);
    vkDestroyShaderModule(dev, fm, NULL);

    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            const float *want = (const float *)staging.p + (y * SIDE + x) * 4;
            const float depth = ((const float *)staging.p)[1024 + y * SIDE + x];
            float args[56][4], out[4][4];
            void *res[56];
            unsigned a, nin = 0, nres = 0;
            const unsigned yes = 1;

            memset(args, 0, sizeof(args));
            for (a = 0; a < f->num_args; a++) {
                const mtlsim_arg_t *arg = &f->args[a];

                switch (arg->kind) {
                case MTLSIM_VARYING:
                    memcpy(args[nin++], v[atoi(arg->name + 9)], 16);
                    break;
                case MTLSIM_POSITION:
                    args[nin][0] = (float)x + 0.5f;
                    args[nin][1] = (float)y + 0.5f;
                    args[nin][2] = z;
                    args[nin++][3] = 1.0f;
                    break;
                case MTLSIM_FACE:
                    memcpy(args[nin++], &yes, 4);
                    break;
                case MTLSIM_BUFFER:
                    if (arg->index == SPV_AIR_BUF_SAMPLING) {
                        /* a border of a colour there is none of: the two
                         * samplers are one here, and give what one does */
                        static SpvAirSampling both[SPV_AIR_MAX_TEX];
                        unsigned t;

                        for (t = 0; t < SPV_AIR_MAX_TEX; t++) {
                            both[t].border = 1;
                            both[t].colour[t & 3] = 0.75f;
                        }
                        res[nres++] = both;
                        break;
                    }
                    assert(arg->index == SPV_AIR_BUF_UNIFORMS);
                    res[nres++] = ubo.p;
                    break;
                case MTLSIM_TEXTURE:
                    assert(shapes[arg->index] == (arg->uint ? 3 : arg->comps));
                    res[nres++] = &textures[shapes[arg->index]];
                    break;
                default:
                    assert(arg->kind == MTLSIM_SAMPLER);
                    res[nres++] = NULL;
                    break;
                }
            }
            discarded = edge = 0;
            f->run(args[0], res, out[0]);
            if (edge) {
                unsaid++;
                continue;
            }
            compared++;
            if (discarded != (want[0] == 12345.0f && want[1] == 12345.0f)) {
                float one[4] = { (float)discarded, 0, 0, 0 };

                complain("discard", fn, "-", y * SIDE + x, 0, want, one, 0);
                continue;
            }
            if (discarded) {
                continue;
            }
            seen = 1;
            for (a = 0; a < f->num_outs; a++) {
                double by;

                if (f->outs[a].kind == MTLSIM_DEPTH) {
                    float d[4] = { depth, 0, 0, 0 };

                    out[a][0] = fminf(fmaxf(out[a][0], 0.0f), 1.0f);
                    out[a][1] = out[a][2] = out[a][3] = 0.0f;
                    if (differ(d, out[a], 1, &by)) {
                        complain("depth", fn, "-", y * SIDE + x, a, d, out[a],
                                 by);
                    }
                } else if (differ(want, out[a], (unsigned)f->outs[a].comps,
                                  &by)) {
                    complain("colour", fn, "-", y * SIDE + x, a, want, out[a],
                             by);
                }
                worst = fmax(worst, by <= 2e-3 ? by : 0);
            }
        }
    }
    (void)seen;
}

/* --- Setup ------------------------------------------------------------------------ */

static void setup(void)
{
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    VkPhysicalDeviceTransformFeedbackFeaturesEXT tf = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT
    };
    VkPhysicalDeviceVulkan13Features f13 = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES
    };
    VkPhysicalDeviceFeatures2 f2 = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2
    };
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    VkDescriptorSetLayoutBinding b[18];
    VkDescriptorSetLayoutCreateInfo li = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO
    };
    VkPipelineLayoutCreateInfo pi = {
        VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO
    };
    VkDescriptorPoolSize ps[2];
    VkDescriptorPoolCreateInfo dp = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO
    };
    VkDescriptorSetAllocateInfo ai = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO
    };
    VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    VkWriteDescriptorSet w[2];
    VkDescriptorBufferInfo bi[2];
    VkPhysicalDeviceProperties props;
    static const char *const ext[] = { VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME };
    const float one = 1.0f;
    uint32_t n = 1;
    VkInstance inst;
    VkDescriptorPool dpool;
    VkCommandBuffer c;
    unsigned i, k;

    app.apiVersion = VK_API_VERSION_1_3;
    ii.pApplicationInfo = &app;
    CHECK(vkCreateInstance(&ii, NULL, &inst));
    vkEnumeratePhysicalDevices(inst, &n, &gpu);
    if (!n) {
        fprintf(stderr, "no Vulkan device\n");
        exit(77);
    }
    vkGetPhysicalDeviceProperties(gpu, &props);
    printf("reference: %s\n", props.deviceName);
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
    f2.pNext = &tf;
    tf.transformFeedback = VK_TRUE;
    tf.pNext = &f13;
    f13.dynamicRendering = VK_TRUE;
    f13.shaderDemoteToHelperInvocation = VK_TRUE;
    f2.features.geometryShader = VK_TRUE;
    f2.features.shaderTessellationAndGeometryPointSize = VK_TRUE;
    qi.queueCount = 1;
    qi.pQueuePriorities = &one;
    di.pNext = &f2;
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = 1;
    di.ppEnabledExtensionNames = ext;
    CHECK(vkCreateDevice(gpu, &di, NULL, &dev));
    bind_capture = (PFN_vkCmdBindTransformFeedbackBuffersEXT)
        vkGetDeviceProcAddr(dev, "vkCmdBindTransformFeedbackBuffersEXT");
    begin_capture = (PFN_vkCmdBeginTransformFeedbackEXT)
        vkGetDeviceProcAddr(dev, "vkCmdBeginTransformFeedbackEXT");
    end_capture = (PFN_vkCmdEndTransformFeedbackEXT)
        vkGetDeviceProcAddr(dev, "vkCmdEndTransformFeedbackEXT");
    vkGetDeviceQueue(dev, 0, 0, &queue);
    CHECK(vkCreateCommandPool(dev, &ci, NULL, &pool));
    ubo = buffer(UBO_BYTES, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    varyings = buffer(512, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    vertices = buffer(65536, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    indices = buffer(4096, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    capture = buffer(1u << 20,
                     VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT);
    staging = buffer(65536, VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    memset(b, 0, sizeof(b));
    for (i = 0; i < 18; i++) {
        b[i].binding = i < 16 ? i : UBO_BINDING + i - 16;
        b[i].descriptorType = i < 16 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                     : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS;
    }
    li.bindingCount = 18;
    li.pBindings = b;
    CHECK(vkCreateDescriptorSetLayout(dev, &li, NULL, &set_layout));
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &set_layout;
    CHECK(vkCreatePipelineLayout(dev, &pi, NULL, &layout));
    ps[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps[0].descriptorCount = 16;
    ps[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ps[1].descriptorCount = 2;
    dp.maxSets = 1;
    dp.poolSizeCount = 2;
    dp.pPoolSizes = ps;
    CHECK(vkCreateDescriptorPool(dev, &dp, NULL, &dpool));
    ai.descriptorPool = dpool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &set_layout;
    CHECK(vkAllocateDescriptorSets(dev, &ai, &set));
    memset(w, 0, sizeof(w));
    for (i = 0; i < 2; i++) {
        bi[i].buffer = i ? varyings.b : ubo.b;
        bi[i].offset = 0;
        bi[i].range = VK_WHOLE_SIZE;
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = UBO_BINDING + i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(dev, 2, w, 0, NULL);
    si.addressModeU = si.addressModeV = si.addressModeW =
        VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 1000.0f;
    CHECK(vkCreateSampler(dev, &si, NULL, &sampler));
    target = image(VK_FORMAT_R32G32B32A32_SFLOAT,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, 0);
    zbuffer = image(VK_FORMAT_D32_SFLOAT,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    VK_IMAGE_ASPECT_DEPTH_BIT, 0);
    for (i = 0; i < 4; i++) {
        Texture *t = &textures[i];
        unsigned layers = i == 2 ? 6 : 1, count = i == 1 ? 64 : 16 * layers;
        VkBufferImageCopy copy;

        t->shape = i == 3 ? 0 : (int)i;
        t->uint = i == 3;
        for (k = 0; k < count * 4; k++) {
            unsigned u = rnd() & 0xffffff;

            t->t[0][k] = (float)(rnd() % 256) / 255.0f;
            if (i == 3) {
                memcpy(&t->t[0][k], &u, 4);
            }
        }
        tex[i] = image(i == 3 ? VK_FORMAT_R32G32B32A32_UINT
                              : VK_FORMAT_R32G32B32A32_SFLOAT,
                       VK_IMAGE_USAGE_SAMPLED_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, i == 3 ? 0 : i);
        memcpy(staging.p, t->t, count * 16);
        c = begin();
        barrier(c, tex[i].i, VK_IMAGE_ASPECT_COLOR_BIT, layers,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        memset(&copy, 0, sizeof(copy));
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = layers;
        copy.imageExtent.width = copy.imageExtent.height = SIDE;
        copy.imageExtent.depth = i == 1 ? SIDE : 1;
        vkCmdCopyBufferToImage(c, staging.b, tex[i].i, VK_IMAGE_LAYOUT_GENERAL,
                               1, &copy);
        finish(c);
    }
    c = begin();
    barrier(c, target.i, VK_IMAGE_ASPECT_COLOR_BIT, 1,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    barrier(c, zbuffer.i, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    finish(c);
}

int main(int argc, char **argv)
{
    const mtlsim_function_t *fns;
    void *so;
    FILE *list;
    char vn[32], gn[32], fn[32];
    int points, vat, fat;
    unsigned rounds, r, states = 0;

    if (argc < 4) {
        fprintf(stderr, "usage: test-spv-air-gpu <native.so> <modules> <list> "
                        "[rounds]\n");
        return 2;
    }
    rounds = argc > 4 ? (unsigned)atoi(argv[4]) : 2;
    so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!so) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    fns = dlsym(so, "mtlsim_functions");
    list = fopen(argv[3], "r");
    assert(fns && list);
    programs_read(argv[2]);
    setup();
    while (fscanf(list, "%31s %31s %31s %d %d %d", vn, gn, fn, &points, &vat,
                  &fat) == 6) {
        Spv none = { NULL, 0 };

        states++;
        if (vat >= 0) {
            Spv vs = spv_read(argv[2], vn);
            Spv gs = strcmp(gn, "-") ? spv_read(argv[2], gn) : none;

            move_ubo(vs);
            for (r = 0; r < rounds; r++) {
                compare_vertices(vn, gn, vs, gs, points, &fns[vat]);
            }
            free(vs.w);
            free(gs.w);
        }
        if (fat >= 0) {
            Spv fs = spv_read(argv[2], fn);

            move_ubo(fs);
            for (r = 0; r < rounds; r++) {
                compare_pixels(fn, fs, &fns[fat]);
            }
            free(fs.w);
        }
    }
    printf("%u lines, %u values or pixels compared, %u differ, %u runs "
           "without an answer, %u slopes right for their own vertices, %u "
           "places rounded the other way; the most among those that agree "
           "%g\n", states, compared, failures, unsaid, slopes, sixteenths,
           worst);
    return failures || !compared || sixteenths > 20 + compared / 1000;
}
