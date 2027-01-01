# Direct3D 11 renderer

Windows only. With Core Options > Video > Graphics API (Restart) on Auto,
the default, it is the renderer whenever RetroArch's video driver is
`d3d11`; choosing Direct3D 11 there makes RetroArch use that driver.

## Shaders

There is no HLSL and no compiler DLL. The GLSL the generators in
`hw/xbox/nv2a/pgraph/glsl` write (the Vulkan flavour) goes through the core's
own compiler to SPIR-V and from there to a Shader Model 5.0 container
(`hw/xbox/nv2a/pgraph/d3d/spv-dxbc.c`). The stages share one mapping, so
they link by construction:

| SPIR-V                         | DXBC                               |
|--------------------------------|------------------------------------|
| uniform block, binding b       | constant buffer `cb<b>`            |
| push constants                 | `cb13`                             |
| sampler, binding b             | `t<b>` and `s<b>`                  |
| position                       | register 0 (`SV_Position`)         |
| varying, location l            | register 1 + l (`TEXCOORD<l>`)     |
| vertex input, location l       | register l (`ATTR<l>`)             |

Clip space y is negated on the way out of the last vertex stage, which makes
the picture and the winding the same as on Vulkan.

A state not met before is built by a worker thread on the device (which is
free-threaded; only its context is not), while its draws go out with the
canonical dynamic sibling of the state, the same image with combiners and
alpha test carried in uniforms. Jobs and results cross in two SPSC rings of
slot numbers; nothing is locked and the draw path waits for nothing. Only a
state whose sibling is not built yet either is built where it is first met:
that is the remaining compile on the draw path. The states a game drew
with are kept in its seed file and built ahead the next time
(direct3d9-renderer.md, Seeds).

A state is three stages, and a stage is compiled once: every state whose
generator writes the same source for it has the same shader, with its own
blocks of values (`stage_get`). A sibling has its state's vertex and
geometry stages, a new combiner setup the vertex stage it was already
drawn under, so a state built where it is first met mostly compiles one
stage, or none: only a draw that compiled something counts as built at a
draw in the log line at shutdown, which also says how many stages were
compiled and how many were had from another state. A vertex program met for the first time has one more way round a compile
at its draw (Direct3D 11 and 12): the vertex stage that runs any program.
It is the generators' interpreter (`glsl/vsh-interpreter.inc`, the stage
the Vulkan renderer's Prepared Shaders build at startup), which reads the
program's words and its point, fog and specular controls from its block of
values and runs them, so it is one stage for every program drawn with the
same vertex format. In the cache it is the state with no program and a
program length of -1 (`runs_any_state`); it is built by the worker the
first time a program has nothing else to draw with, kept in the game's
seed file, and built ahead from the seed and the dictionary. A first
meeting goes, in this order: the sibling if it is built; the state itself
if all its stages are other states' already; the any-program stage if it
and the pixel stage are there; and only then a compile at the draw. The
log line at shutdown counts the first meetings drawn through it. It is not
used while a temporal upscaler takes the frames (nothing rewrites it to
run a program twice for motion vectors), nor on Direct3D 9, whose shader
model has neither the integers nor the loop. `XEMU_D3D_VSH_ANY=1` in the
environment sends every draw with a vertex program through it, for the
tests.

A draw makes its shader state, hashes it and looks it up only when one of the
registers it is made from was written, as with Vulkan and OpenGL: the map of
written registers is cleared where the state is made. In two Dead or Alive 3
fights that is one draw of four. A draw that goes with another state's shaders
(a sibling, the any-program stage, one that is kept until its own are built)
sets `sibling_retry`, and the next draw looks again whatever was written. For
textures, `texture_memo()` finds one whose memory was not written since it was
last bound; one it does not find has all its memory hashed.

The table of stages is
written by the draw thread and the worker with no lock (a slot is claimed,
filled, published, and not touched again); it is emptied on the draw
thread when the renderer is gone and the worker has nothing in hand.

The dictionary the core carries goes by the name of a game's image, which
suits the arcade games. A console game's image can have any name, so its
entry goes by the title ID (`title:54430001`, Dead or Alive 3) and is read
when the game has started, on Direct3D and Vulkan. It holds the shader
states seed files recorded, on either:

    python3 libretro/tests/seed-title.py data/shader_seeds.bin <title ID> <seed files>

A list of the 160 pixel stage families the arcade games draw with was tried
for games with no entry. With Dead or Alive 3 as one 28 states were still
compiled at draws, so there is none.

## Points

Direct3D draws a point one pixel wide and has no point coordinates. A point
is drawn as an instance of four vertices: its attributes step once an
instance, the vertex stage moves each vertex to its corner of the point's
square and hands the corner on as texture coordinate set 3, where the NV2A
puts a sprite's coordinates. Indexed points go a run of consecutive indices
at a time.

## Frames

The renderer creates its own device on the frontend's adapter and draws
there. A finished frame is copied into one of four shared textures and its
number published in one atomic word; the frontend's thread opens the texture
on its device and binds it for RetroArch (`RETRO_HW_FRAME_BUFFER_VALID`).
The frontend's `lock_context` is never taken. Where the frontend's device
cannot open shared textures (Wine's), the renderer reads the frame back and
it is handed over as memory.

## The video overlay

Movies some games play through the video overlay (PVIDEO) are laid over the
frame as it is handed over: one pass reads the frame and the overlay's
picture, converted from YUY2 in memory, and writes the slot's texture, with
the overlay where its registers put it, scaled as they say, and only over
the key colour when it is keyed. While an overlay is on, every frame is
composed again, since its picture changes with no draw.

## Surfaces to and from RAM

Above 1x Internal Resolution a surface the game wrote in RAM is sent up at
the Xbox's size and stretched by the GPU (`surface_upload_scaled`), and one
the CPU reads is shrunk by the GPU before it is copied out. Each trip then
costs what it does at 1x, where it grew with the square of the scale: Dead
or Alive 3's anti-aliased target is 354 MB at 8x. A clear that covers a
surface drops the trip up before it. Depth is stretched by a pass that
writes depth, and depth and stencil come back as the Xbox's words, put
together by a shader that reads the stencil plane as integers. A surface
whose RAM has more than one stencil value is still filled by the CPU. The
Direct3D 9 renderer does all of this on the CPU.

## What is not in it

- Force Texture LOD0, High Resolution Depth Textures, quality filtering and
  the prepared-shader options: they have no effect
- line width above one pixel, line stipple
- GPU tiles inside a framebuffer the CPU draws are composed at the Xbox's
  resolution, not the internal one
- a surface the CPU reads is read back whole
- a surface replaced by one of another format, size or pitch at its address
  goes to RAM first, which waits for the GPU. One that only changes between
  swizzled and not is the same picture and stays where it is, as on the
  other renderers: a game that draws a cube map's faces binds their depth
  buffer so by turns (Dead or Alive 3, some 1500 trips in its first five
  thousand frames before). The log counts these trips when the content is
  closed.

## Tests

`libretro/tests/run.sh` runs the GPU scenarios of the other two renderers on
it for a Windows core (under Wine in CI): the display, 2x, texture views of
surfaces, palettes the GPU drew, cube and depth sources, partial clears,
wide points and point sprites and
a state saved and loaded. `make spvdxbctest` checks the translator against
captured modules. Wine has no shared textures between devices, so CI runs
the memory hand-over; the shared-texture one needs a Windows machine.

The Direct3D 12 renderer is this front over another device:
[direct3d12-renderer.md](direct3d12-renderer.md).
