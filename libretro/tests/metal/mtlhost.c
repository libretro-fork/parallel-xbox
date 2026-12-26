/* Apple's Metal where the harness else has the stand-in (mtlsim.c): the same
 * functions, for a Mac. HARNESS_METAL names the library this makes.
 *
 *   clang -dynamiclib mtlhost.c -framework Metal -framework CoreGraphics -lobjc
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <string.h>

#include "mtlsim_host.h"
#include <objc/runtime.h>

extern id MTLCreateSystemDefaultDevice(void);

typedef unsigned long HostUint;
typedef struct HostSize { HostUint x, y, z; } HostSize;

#define HOST_BGRA8 80
#define HOST_RGBA8 70
#define HOST_COMPLETED 4

static unsigned host_errors;

static id host_get(id o, const char *name)
{
    return ((id (*)(id, SEL))objc_msgSend)(o, sel_registerName(name));
}

static HostUint host_uint(id o, const char *name)
{
    return ((HostUint (*)(id, SEL))objc_msgSend)(o, sel_registerName(name));
}

static void host_do(id o, const char *name)
{
    ((void (*)(id, SEL))objc_msgSend)(o, sel_registerName(name));
}

id mtlsim_device(void)
{
    id device = MTLCreateSystemDefaultDevice();

    if (!device) {
        fprintf(stderr, "harness: no Metal device\n");
        return NULL;
    }
    fprintf(stderr, "harness: Metal device: %s\n",
            ((const char *(*)(id, SEL))objc_msgSend)(
                host_get(device, "name"), sel_registerName("UTF8String")));
    return device;
}

int mtlsim_texture_size(id texture, unsigned *w, unsigned *h)
{
    HostUint format = host_uint(texture, "pixelFormat");

    if (format != HOST_BGRA8 && format != HOST_RGBA8) {
        fprintf(stderr, "harness: a frame of format %lu\n", format);
        return 0;
    }
    *w = (unsigned)host_uint(texture, "width");
    *h = (unsigned)host_uint(texture, "height");
    return 1;
}

void mtlsim_texture_read(id queue, id texture, unsigned w, unsigned h,
                         unsigned char *out)
{
    id pool = host_get((id)objc_getClass("NSAutoreleasePool"), "new");
    HostUint row = ((HostUint)w * 4 + 255) & ~(HostUint)255;
    HostSize from, size;
    const unsigned char *bytes;
    id buffer, commands, blit;
    unsigned y;

    from.x = from.y = from.z = 0;
    size.x = w;
    size.y = h;
    size.z = 1;
    buffer = ((id (*)(id, SEL, HostUint, HostUint))objc_msgSend)(
        host_get(queue, "device"),
        sel_registerName("newBufferWithLength:options:"), row * h, 0);
    commands = host_get(queue, "commandBuffer");
    blit = host_get(commands, "blitCommandEncoder");
    ((void (*)(id, SEL, id, HostUint, HostUint, HostSize, HostSize, id,
               HostUint, HostUint, HostUint))objc_msgSend)(
        blit,
        sel_registerName("copyFromTexture:sourceSlice:sourceLevel:"
                         "sourceOrigin:sourceSize:toBuffer:destinationOffset:"
                         "destinationBytesPerRow:destinationBytesPerImage:"),
        texture, 0, 0, from, size, buffer, 0, row, row * h);
    host_do(blit, "endEncoding");
    host_do(commands, "commit");
    host_do(commands, "waitUntilCompleted");
    if (host_uint(commands, "status") != HOST_COMPLETED) {
        fprintf(stderr, "harness: Metal could not read a frame\n");
        host_errors++;
    }
    bytes = ((const unsigned char *(*)(id, SEL))objc_msgSend)(
        buffer, sel_registerName("contents"));
    for (y = 0; y < h; y++) {
        memcpy(out + (size_t)y * w * 4, bytes + (size_t)y * row,
               (size_t)w * 4);
    }
    host_do(buffer, "release");
    host_do(pool, "drain");
}

void mtlsim_finish(id queue)
{
    id pool = host_get((id)objc_getClass("NSAutoreleasePool"), "new");
    id commands = host_get(queue, "commandBuffer");

    host_do(commands, "commit");
    host_do(commands, "waitUntilCompleted");
    host_do(pool, "drain");
}

/* Metal does not say; the core's own log does */
void mtlsim_counts(MtlsimCounts *out)
{
    memset(out, 0, sizeof(*out));
    out->errors = host_errors;
}
