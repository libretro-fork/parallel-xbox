# Direct3D 12 renderer

Windows only. With Core Options > Video > Graphics API (Restart) on Auto,
the default, it is the renderer whenever RetroArch's video driver is
`d3d12`; choosing Direct3D 12 there makes RetroArch use that driver.

## One front, two devices

The renderer is the Direct3D 11 renderer's front (`pgraph/d3d11`: surfaces,
textures, shader states, draws, the display) compiled a second time over
`pgraph/d3d12/back.c`, which carries out the device calls the front makes
on Direct3D 12. A fix to the front is a fix to both; what is said in
[direct3d11-renderer.md](direct3d11-renderer.md) about what the front does
and does not do holds here.

The back:

- one open command list on a queue of its own, submitted when the front
  flushes (a frame), reads something back or asks for a query's count
- a pipeline state per bound state (shaders, blend, depth, rasterizer,
  input layout, topology class, target formats), cached
- the four textures and samplers of the pixel stage as descriptor tables;
  constants, vertices and indices in upload pages, a new page taken where
  Direct3D 11 would discard
- what a submitted list still refers to is kept until the queue's fence
  has passed it; nothing is waited for but a read-back, as on Direct3D 11

## Shaders

DXIL, written in the core from the generators' SPIR-V
(`pgraph/d3d/spv-dxil.c`), with the bindings of the DXBC translator. The
root signature is written as its container here too: no HLSL, no compiler
or serializer DLL.

## Frames

The frontend's device is used as it is: it is free-threaded and the one
there is for its adapter. A finished frame is a texture on it; the
frontend's queue is told to wait for the renderer's fence
(`ID3D12CommandQueue::Wait`) and the texture is handed over with
`set_texture`. No thread waits and nothing is copied by the core.

## What is not in it

- everything the Direct3D 11 renderer lacks
- a pipeline state is made where its state is first drawn with: a compile
  on the draw path, as the first use of a shader state is on Direct3D 11.
  The shaders themselves are built on the worker.
- uploads larger than a page and the first page of a kind allocate

## Tests

`libretro/tests/run.sh` runs the Direct3D 11 scenarios on it when
`HARNESS_D3D12` names the DLL that has `D3D12CreateDevice`: `d3d12.dll` on
Windows, `libvkd3d-utils-1.dll` for vkd3d under Wine. vkd3d does not copy
a depth-stencil surface's stencil plane to or from memory, which the
renderer finds out at start; the tests then expect the stencil bytes of
the surfaces read back to be zero. Not run in CI, which has no Direct3D
12; `make spvdxiltest` checks the translator there.
