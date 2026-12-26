/*
 * What the Direct3D 11 renderer and the libretro front (ui/libretro.c)
 * share. The renderer draws on a device of its own, on the frontend's
 * adapter: a D3D11 device has one immediate context, and sharing the
 * frontend's would mean taking turns under a lock. Finished frames cross
 * as shared textures the front opens on the frontend's device; nothing
 * waits on either side.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_D3D11_LIBRETRO_SHARED_H
#define PGRAPH_D3D11_LIBRETRO_SHARED_H

#include <stdint.h>
#include <retro_atomic.h>

/* Direct3D 12 and Metal: a back that keeps a draw until its pipeline state
 * is made, and frames that change hands by an exchange of latest */
#if defined(PGRAPH_D3D12) || defined(PGRAPH_METAL)
#define PGRAPH_KEEPS_DRAWS 1
#endif

#ifdef PGRAPH_KEEPS_DRAWS
/* three the frontend may have (one a sync index), one published, one being
 * taken and one being drawn */
#define XEMU_D3D11_FRAME_SLOTS 6
#else
#define XEMU_D3D11_FRAME_SLOTS 4
#endif
#define XEMU_FRAME_SLOTS_MAX 6

/* Direct3D 12: the D3D12_RESOURCE_STATES an upscaler's inputs are left
 * in, readable by any stage (and, the depth, as depth) */
#define X12_REST_READ 0xC0
#define X12_REST_DEPTH 0xE0

typedef struct XemuD3D11Frame {
    void *shared;        /* the texture's shared handle */
    uint8_t *pixels;     /* BGRA rows, when cpu_frames was asked for */
    unsigned width, height;
    unsigned serial;     /* changes when the slot's texture is remade */
    /* for the frontend's temporal upscaler, when inputs is set: the
     * frame's motion vectors (RG16F, pixels moved since the frame before)
     * and depth, complete when the frame is */
    void *motion, *depth;
    unsigned depth_format; /* DXGI_FORMAT to read the depth as */
    unsigned inputs;       /* 1: there are; 2: nothing before applies */
    float jitter_x, jitter_y;
    unsigned complete;     /* Direct3D 12: the fence's value when it is */
} XemuD3D11Frame;

typedef struct XemuLibretroD3D11 {
    /* the front's, set before the renderer starts */
    void *adapter;                 /* IDXGIAdapter, referenced */
    retro_atomic_int_t active;
    /* 1: the frontend's device cannot open shared textures (Wine's): the
     * renderer reads each frame back for the front to hand over as memory */
    retro_atomic_int_t cpu_frames;
    /* the renderer's: (count << 2) | slot of the newest frame, 0: none.
     * A slot is rewritten four publications later; a reader that sees
     * latest unchanged after reading the slot has it whole. */
    retro_atomic_int_t latest;
    XemuD3D11Frame frames[XEMU_FRAME_SLOTS_MAX];
    /* the front's: slot + 1 of the frame the frontend has, which the
     * renderer leaves alone; 0: none */
    retro_atomic_int_t held;
    /* Direct3D 12: adapter is the frontend's ID3D12Device, a frame's
     * shared handle its ID3D12Resource, complete once fence has reached
     * the frame's value. A slot has one owner: whoever exchanged latest,
     * (count << 3) | slot there, for another value has the slot it named.
     * The renderer publishes with an exchange and has the frame nobody
     * took back; the front takes one with 0, and returns it by setting its
     * bit in returned once the frontend is done with it. epoch counts the
     * renderer's starts: what the front has of another is not returned. */
    void *fence;
    retro_atomic_int_t returned;
    retro_atomic_int_t epoch;
    retro_atomic_int_t submitted;
    /* the front's: 1 while the frontend's upscaler takes the frames */
    retro_atomic_int_t upscale;
    /* ...the size it asks frames to be rendered at, width << 16 | height,
     * and the texture LOD bias for that size, in 256ths */
    retro_atomic_int_t render_dims;
    retro_atomic_int_t lod_bias8;
    /* Direct3D 9, the renderer's: its device is lost (d3d9/back.c x9_lost:
     * 1 and none can be made yet, 2 and one can). The front starts the
     * renderer over on a new one. */
    retro_atomic_int_t lost;
    /* Metal: adapter is the frontend's MTLDevice and queue its
     * MTLCommandQueue, which the renderer draws on; a frame's shared handle
     * is its MTLTexture. A frame is published with its command buffers
     * committed, so what the frontend commits after them reads it whole;
     * there is no fence. */
    void *queue;
} XemuLibretroD3D11;

extern XemuLibretroD3D11 xemu_libretro_d3d11;
extern XemuLibretroD3D11 xemu_libretro_d3d12;
/* Direct3D 9: adapter is the frontend's adapter ordinal + 1; a frame's
 * shared handle is a Direct3D9Ex one, and there is none without Ex on
 * both devices (cpu_frames) */
extern XemuLibretroD3D11 xemu_libretro_d3d9;
extern XemuLibretroD3D11 xemu_libretro_metal;

/* The interface ids used, here so that no import library is needed for
 * them */
#ifdef _WIN32
#include <guiddef.h>
static const GUID xemu_IID_ID3D11Texture2D = {
    0x6f15aaf2, 0xd208, 0x4e89,
    { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c }
};
static const GUID xemu_IID_IDXGIDevice = {
    0x54ec77fa, 0x1377, 0x44e6,
    { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c }
};
static const GUID xemu_IID_IDXGIResource = {
    0x035f3ab4, 0x482e, 0x4e50,
    { 0xb4, 0x1f, 0x8a, 0x7f, 0x8b, 0xd8, 0x96, 0x0b }
};
#endif

#endif
