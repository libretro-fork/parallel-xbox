/* Whether Apple's Metal takes the AIR the core writes (d3d/spv-air.c): on a
 * Mac, the libraries of the seed dictionary's states, each vertex function
 * made into a pipeline state with a pixel function it is drawn with. Apple's
 * compiler has then read both, and found that what the one gives is what the
 * other takes. Nothing is drawn.
 *
 *   test-air-metal <corpus> [every]
 *
 * The corpus is what  seedshaders data/shader_seeds.bin <corpus> air  wrote;
 * every: one state in so many. Exit 77 where there is no Metal device.
 *
 *   clang test-air-metal.c -framework Metal -framework CoreGraphics -lobjc
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>

extern id MTLCreateSystemDefaultDevice(void);

#define PIXEL_BGRA8 80
#define PIXEL_DEPTH32F_STENCIL8 260

#define SEND(type, ...) ((type(*)(id, SEL, ##__VA_ARGS__))objc_msgSend)

static SEL sel(const char *name)
{
    return sel_registerName(name);
}

static const char *text_of(id error)
{
    id s = error ? SEND(id)(error, sel("localizedDescription")) : nil;

    return s ? SEND(const char *)(s, sel("UTF8String")) : "no reason given";
}

/* The one function of a library, or nil: said why */
static id function(id device, const char *dir, const char *name)
{
    char path[1200];
    FILE *f;
    long size;
    void *bytes;
    dispatch_data_t data;
    id error = nil, library, string, fn;

    snprintf(path, sizeof(path), "%s/%s.metallib", dir, name);
    f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    rewind(f);
    bytes = malloc((size_t)size);
    if (fread(bytes, 1, (size_t)size, f) != (size_t)size) {
        exit(2);
    }
    fclose(f);
    data = dispatch_data_create(bytes, (size_t)size, NULL,
                                DISPATCH_DATA_DESTRUCTOR_FREE);
    library = SEND(id, dispatch_data_t, id *)(
        device, sel("newLibraryWithData:error:"), data, &error);
    dispatch_release(data);
    if (!library) {
        printf("%s: no library: %s\n", name, text_of(error));
        return nil;
    }
    string = SEND(id, const char *)((id)objc_getClass("NSString"),
                                    sel("stringWithUTF8String:"), "main0");
    fn = SEND(id, id)(library, sel("newFunctionWithName:"), string);
    SEND(void)(library, sel("release"));
    if (!fn) {
        printf("%s: no function in the library\n", name);
    }
    return fn;
}

int main(int argc, char **argv)
{
    char path[1200], vertex[32], geometry[32], pixel[32], name[80];
    unsigned every, n = 0, made = 0, failed = 0;
    int points;
    FILE *list;
    id device;

    if (argc < 2) {
        fprintf(stderr, "usage: test-air-metal <corpus> [every]\n");
        return 2;
    }
    every = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
    device = MTLCreateSystemDefaultDevice();
    if (!device) {
        printf("no Metal device here\n");
        return 77;
    }
    snprintf(path, sizeof(path), "%s/states.txt", argv[1]);
    list = fopen(path, "r");
    if (!list) {
        fprintf(stderr, "cannot read %s\n", path);
        return 2;
    }
    while (fscanf(list, "%31s %31s %31s %d", vertex, geometry, pixel,
                  &points) == 4) {
        id pool, vs, ps, desc, colour, state = nil, error = nil;

        if (n++ % (every ? every : 1)) {
            continue;
        }
        pool = SEND(id)((id)objc_getClass("NSAutoreleasePool"), sel("new"));
        snprintf(name, sizeof(name), "%s_%s", vertex,
                 points ? "p" : geometry);
        vs = function(device, argv[1], name);
        ps = function(device, argv[1], pixel);
        if (vs && ps) {
            desc = SEND(id)((id)objc_getClass("MTLRenderPipelineDescriptor"),
                            sel("new"));
            SEND(void, id)(desc, sel("setVertexFunction:"), vs);
            SEND(void, id)(desc, sel("setFragmentFunction:"), ps);
            colour = SEND(id, unsigned long)(
                SEND(id)(desc, sel("colorAttachments")),
                sel("objectAtIndexedSubscript:"), 0ul);
            SEND(void, unsigned long)(colour, sel("setPixelFormat:"),
                                      PIXEL_BGRA8);
            SEND(void, unsigned long)(desc, sel("setDepthAttachmentPixelFormat:"),
                                      PIXEL_DEPTH32F_STENCIL8);
            SEND(void, unsigned long)(
                desc, sel("setStencilAttachmentPixelFormat:"),
                PIXEL_DEPTH32F_STENCIL8);
            state = SEND(id, id, id *)(
                device, sel("newRenderPipelineStateWithDescriptor:error:"),
                desc, &error);
            if (!state) {
                printf("%s with %s: no pipeline state: %s\n", name, pixel,
                       text_of(error));
            } else {
                SEND(void)(state, sel("release"));
            }
            SEND(void)(desc, sel("release"));
        }
        made += state != nil;
        failed += state == nil;
        if (vs) {
            SEND(void)(vs, sel("release"));
        }
        if (ps) {
            SEND(void)(ps, sel("release"));
        }
        SEND(void)(pool, sel("release"));
    }
    fclose(list);
    printf("%u of %u states: %u pipeline states made, %u refused\n",
           made + failed, n, made, failed);
    return failed || !made;
}
