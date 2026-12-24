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

A container is signed here with the hash the runtime checks, so nothing
stands between the translator and the driver's compiler: what it writes
has to be what the DirectX Shader Compiler's validator (`dxil.dll`,
`IDxcValidator`) passes, or a real driver refuses the pipeline state
(`0x80004005`) where Wine's layer draws with it. The validator checks the
module, and that the container's signature and validation parts are byte
for byte what its own writers make from the module's metadata for the
module's validator version (1.0 here): a name once for each element but
one for all the elements of a system value, the elements by register, an
output's second mask what its first leaves and an input's empty, no
padding after the names; resources listed constant buffers, samplers,
textures; `SV_IsFrontFace` an unsigned integer. The containers
`test-spv-dxil.c` records passed it, and that test checks those rules.
To check a change: build `libdxil` from the compiler's source
(github.com/microsoft/DirectXShaderCompiler, target `dxildll`), and run
the new containers through `IDxcValidator::Validate`; every stage of
every state in the seed dictionary, with and without motion vectors, and
every container the renderer makes over the test ROM and a Dead or Alive 3
attract loop did.

## Frames

The frontend's device is used as it is: it is free-threaded and the one
there is for its adapter. A finished frame is a texture on it; the
frontend's queue is told to wait for the renderer's fence
(`ID3D12CommandQueue::Wait`) and the texture is handed over with
`set_texture`. No thread waits and nothing is copied by the core.

## Temporal upscaler

With RetroArch's temporal upscaler on (DLSS Super Resolution, on its
`d3d12` driver), the renderer hands over what it needs beside each frame
(`RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE`): motion vectors,
depth and the frame's sub-pixel jitter. Nothing changes while it is off.

The NV2A is sent vertices and the constants its vertex stage places them
with, and no camera, so a surface's motion is found by running the vertex
stage twice (`pgraph/glsl/motion.c`): once as the draw has it, once with
the constants the same draw had in the frame before, matched by its shader
state and its place among the frame's draws with that state. The pixel
stage writes the difference, in pixels, to a second target; the stages are
the generators', rewritten as text. A frame's motion vectors and depth are
copied into textures of the frame's slot, since the surfaces are drawn into
again while the frontend reads.

- vertices the game moves on the CPU, and a draw with no match, stand still
- blended draws leave the motion of what is behind them; there is no
  transparency mask
- the frame has the height the upscaler asks for, whatever the Internal
  Resolution option says: the surfaces' scale is a fraction (in 256ths),
  the one that brings the picture shown to that height, and every surface
  is made again when it changes. The width follows from the Xbox's own
  picture, so a 720 wide one is wider than asked. The texture LOD bias of
  the request is added to every sampler's.
- pixels cross between guest memory and a surface at a fractional scale by
  the nearest one
- anti-aliased surface modes give vectors in the wrong unit
- the vertex stage costs twice while the upscaler is on

## What is not in it

- everything the Direct3D 11 renderer lacks
- a pipeline state is where the driver compiles. Before a draw the front
  asks whether the bound state has one; if not it is made on a worker
  (`x12_pso_ready`) and the draw goes with the canonical sibling's shaders,
  as it does while the shaders themselves are built. What is still made at
  a draw: a sibling's own pipeline state the first time it meets a blend,
  depth, rasterizer, layout or target combination, a state that has no
  sibling, and the renderer's own blit and clear passes. In the first 400
  frames of a Dead or Alive 3 fight that is about half of them. Shaders the
  worker has just built go through a pipeline state of no use but this one
  there (`x12_warm`), so that the driver compiles them on the worker and a
  pipeline state a draw then makes with them finds them compiled, where
  the driver keeps what it compiled; one a draw makes with shaders the
  front compiled at that draw is still compiled there.
- the renderer waits for the GPU where it reads a surface back for the CPU,
  and where a ring of allocators, upload pages or descriptor tables has
  come round to an entry the GPU still uses.

## Constants

A constant buffer of the front is memory of its own (`X12Buffer.shadow`),
which a map hands out. At each draw the two bound ones are placed
(`cb_place`): copied into the current page of constants when they were
written since, or when the page they were last put in has been started
over, and left where they are otherwise. A page is started over once the
GPU has run the last command list with a draw that read from it. The front
writes a buffer only when a value in it changes, so a menu's draws go many
frames, and many pages, without a write. `XEMU_D3D12_CB_PAGE` (a test's)
makes the pages small.

## What a session cost

When the content is closed the log has, beside the shader seed's line, how
many surfaces went to RAM because another took their place, how many
command lists were submitted, how often the renderer waited for the GPU and
for which of the reasons above, and how many pipeline states were made at a
draw (and how many of those with shaders the driver had not compiled yet)
against how many ahead. A report of stutter is read from those lines.
- uploads larger than a page and the first page of a kind allocate

## Tests

`libretro/tests/run.sh` runs the Direct3D 11 scenarios on it when
`HARNESS_D3D12` names the DLL that has `D3D12CreateDevice`: `d3d12.dll` on
Windows, `libvkd3d-utils-1.dll` for vkd3d under Wine; and with them a
triangle moved by a constant, whose motion vectors the harness reads as the
upscaler's (`--upscaler`, `--mv`). vkd3d does not copy
a depth-stencil surface's stencil plane to or from memory, which the
renderer finds out at start; the tests then expect the stencil bytes of
the surfaces read back to be zero. Not run in CI, which has no Direct3D
12; `make spvdxiltest` checks the translator there.
