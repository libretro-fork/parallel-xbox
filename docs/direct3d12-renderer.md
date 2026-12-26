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
  flushes (a frame), reads something back or asks for a query's count. The
  draw thread only writes down what goes in it; see "The recorder"
- a pipeline state per bound state (shaders, blend, depth, rasterizer,
  input layout, topology class, target formats), cached
- the four textures and samplers of the pixel stage as descriptor tables;
  constants, vertices and indices in upload pages, a new page taken where
  Direct3D 11 would discard
- what a submitted list still refers to is kept until the queue's fence
  has passed it; nothing is waited for but a read-back, as on Direct3D 11

## Shaders

DXIL, written in the core from the generators' SPIR-V
(`pgraph/d3d/spv-dxil.c`, over the walk of the SPIR-V module in
`spv-llvm.h` that Metal's AIR shares), with the bindings of the DXBC translator. The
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

A driver takes arithmetic without the fast flag for HLSL's `precise`. A
pixel shader's has the flag (`mark_exact`), but for what the depth, a
`precise` value or a test for NaN or infinity is made from: a surface drawn
again with another shader has to come to the same depth. Vertex and geometry
shaders have it nowhere, for the same reason.

## Frames

The frontend's device is used as it is: it is free-threaded and the one
there is for its adapter. A finished frame is a texture on it, complete at
a value of the renderer's fence. The core asks for version 2 of the
interface (`libretro_d3d12.h`): the frontend is given the texture, the fence
and the value (`set_texture_fenced`) and reads the texture where it is.
With version 1 it copies the whole frame first, 5760x3840 at 8x.

A texture is one of six slots (`libretro_shared.h`), each with one owner at
a time: the renderer, the word `latest`, or the front. The renderer
publishes by exchanging `latest` and gets back a frame nobody took; the
front takes one by exchanging it for 0, and gives a slot back through
`returned` when the frontend is done with it. With threaded video there are
three sync indices and `wait_sync_index` says so of the one about to be
used; it waits when the frontend is three frames behind. With one index, or
version 1, the front puts a signal on the frontend's queue behind each frame
and gives back the one before it once the signal is reached, waiting for
nothing.

## Temporal upscaler

With RetroArch's temporal upscaler on (DLSS Super Resolution, on its
`d3d12` driver), the renderer hands over what it needs beside each frame
(`RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE`): motion vectors,
depth and the frame's sub-pixel jitter. Nothing changes while it is off.

The NV2A is sent vertices and the constants its vertex stage places them
with, and no camera, so a surface's motion is found by running the vertex
stage twice (`pgraph/glsl/motion.c`): once as the draw has it, once with
the constants the same draw had in the frame before, matched by its shader
state and its place among the frame's draws with that state, and among those
that draw the same vertices too; where the two find different draws, the one
with the closer constants. The pixel
stage writes the way back from the first to the second, in pixels, to a
second target (what moved right by two has -2); the stages are the
generators', rewritten as text. The jitter is as `vulkan-upscaler.md` has
it. A frame's motion vectors and depth are
copied into textures of the frame's slot, since the surfaces are drawn into
again while the frontend reads.

- vertices the game moves on the CPU, and a draw with no match, stand still
- a draw blended over what is there by its alpha writes its motion where
  that is a half or more; one blended any other way leaves the motion of what
  is behind it. There is no transparency mask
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

## No draw waits for the driver to compile

Making a pipeline state is where the driver compiles, for a tenth of a
second and more with the larger shaders. With Smooth First Play on a draw
whose state has none yet asks a worker for it (`x12_pso_ready`) and goes, in
this order, with

1. the canonical sibling's shaders, if theirs is there,
2. a pipeline state like its own (`x12_pso_near`): the same shaders,
   targets, layout, blending and depth test, with another cull mode, stencil
   test or depth write,
3. nothing: it is left out, and so is one whose shaders are not built.

A picture is short of something for the frames until then. That is only for
pictures drawn anew each frame (`pgraph_d3d11_may_leave_out`: a surface
drawn to in more than two frames running); one a game draws once and then
samples or shows would stay short of it. There, for the renderer's own
passes, and for every draw with Smooth First Play off, the draw is kept:

- What it has bound is noted (`X12Late`): root addresses, views, vertex and
  index ranges, and the recipe of its pipeline state. It has its place among
  the commands for the recorder (`late_draw`), and the thread goes on
  drawing.
- The recorder stops at such a draw until its state has come (`late_run`),
  in order: a scene's missing ones are made by all workers at once, where
  each stopped the draw thread before.
- A draw whose shaders are not built either is kept with the values its
  uniforms have (`D3D11Late` in `d3d11/shaders.c`). The front is asked for
  the shaders until its worker has them (`late_build`), and the constants
  are laid out then.
- While such a draw waits no picture is handed over (`x12_behind`): the
  last one stays, the game goes on up to its next flip but one, and the
  worker that makes a state wakes the thread.

So the draw thread makes no pipeline state and builds no shader, but where
the host gives it no thread. It stands still for them in one place: when a
surface is read back to RAM and a draw to it still waits.

Up to 8 workers make them, as many as the host has threads over three. The
first takes only what draws ask for. The others get their work at flips
(`ahead_step`): the pipeline states of the game's files whose shaders are
built, and then

## The recorder

The calls that fill a command list, the runtime's and the driver's work for a
draw, were half of what the draw thread did, and the emulated CPU waits for
that thread. They are another thread's (`rec_thread`):

- The draw thread writes each command, an operation and its arguments, into
  a ring of 4 MB (`put`), tells of them every few hundred draws and at a
  submit (`rec_tell`), and goes on. No lock: one position each way, and an
  eventcount for the thread to sleep on.
- The recorder replays them (`rec_run`), closes a list where a submit was,
  gives it to the queue and signals its fence value, which the draw thread
  had given out already. It has the lists and their allocators to itself.
- What a command refers to is kept until the fence, as before. Render target
  and depth descriptors, which are read as a command is replayed, are given
  out again once the recorder is past the last that could name them
  (`let_go`).
- Without a thread the draw thread replays the ring itself.

## Pipeline states made in case

For each set of shaders a draw cannot do without (`x12_shaders`, alone: a
sibling, or a state that has none), from each state known for the same
vertex stage, from the files or the session, one with each cull mode and
stencil test the game has used and one with the other depth write
(`case_step`). That is where a character or stage the game has not shown yet
differs from those it has. They are made as fast as the workers can while
the game does not flip, which is while it loads, and one in 32 flips while it
plays (`case_due`): most are never drawn with. They are not written to the seed file unless
drawn with. The log says how many there were and how many were of use, and
how many draws went with a pipeline state like theirs or were left out.

`XEMU_D3D12_SLOW_PSO` (ms) makes each take that long,
`XEMU_D3D12_PSO_WORKERS` sets the number of workers, and
`XEMU_D3D12_HOLD_GUEST` has the game wait while such draws wait, so that
the pictures of a harness whose frames take no time can be checked by
number. `XEMU_D3D12_RECORDER=0` has no recorder. All are for tests.

## What is not in it

- everything the Direct3D 11 renderer lacks
- the first pictures of a scene whose shaders nothing made ahead come when
  the workers have them, the last one staying until then: at the start of
  the Xbox, and right after a savestate is loaded
- the renderer waits for the GPU where it reads a surface back for the CPU,
  and would where a ring of upload pages or descriptor tables
  has come round to an entry the GPU still uses; see "Pacing".

## Pacing

At a flip the front notes the submit it ended the frame with (`x12_flip`),
and the game's next frame starts when the GPU is one flip behind at most
(`X12_FLIPS_AHEAD`): `host_flip_pending` is set and the PGRAPH thread asks
`flip_stall_ready`, as with Vulkan and OpenGL. Nothing blocks: the thread
sleeps, and the fence's event wakes it (`x12_flip_hold`). Without the hold a
game ran ahead of the GPU until a ring was full and then stood still in the
middle of a frame, for as long as the GPU needed for a page of constants.
The rings hold more than the frames that can be on their way, and their
first pages are made when the renderer starts.

A list goes to the GPU before the flip, too, when it has nearly nothing to
do: after 128 draws, or 64 and a change of target, while at most one list is
still on the GPU (`submit_early`), as on Vulkan. Submitted whole at the flip
a frame's drawing only began when the CPU was through with it.

## Pipeline states in the seed file

Beside a game's shader states its seed file keeps the pipeline states it was
drawn with (section 6, `X12Recipe`): the shaders by the hash of their
bytes, and the blend, depth, rasterizer, input layout and target formats as
values. When a worker has built a state's shaders it makes the pipeline
states the file has for them (`seeded_step`), and a draw finds them by what
is bound. The renderer's own passes are made at the same time. A record
whose shaders this build no longer writes is never made, and is the first to
go when the file is full. A field that has no effect (the factors of a
blend that is off, the functions of a stencil test that is off) has one
value in a record whatever the game set, so that states that draw the same
are one; a file of an earlier version is read and folded the same way.

A title's entry in the shader dictionary can have the section too, and then
a first play makes them ahead as well. Such records go by the bytes of the
shaders: a change to what the generators or `spv-dxil.c` write leaves them
unused until the entry is made again (`libretro/tests/seed-title.py`). For
a game with neither, the rules under "What is not in it" are all there is.

## Memory for textures

Sampled textures are placed in blocks of 64 MB (`tex_place`), in units of
64 KB, first fit, and give their units back when the GPU is through with
them. The worker makes the next block when half of the last is taken. A
draw that samples a new texture then makes no call to the system for memory,
where a game that comes to a new place makes hundreds of textures within a
few frames. Render targets, depth surfaces, frames and textures above 16 MB
have memory of their own; targets are made with the value they are cleared
to (`clear_value`).

## Textures let go of

A texture released is kept for the next of the same description, up to 512
MB and 64 of them, oldest out first: making one is a call to the system for
cleared memory. The queue runs in order, so one can be written to again at
once. Frames, which the frontend's queue reads, are not kept.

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

## Where the CPU writes

Constants, vertices and indices go to the GPU upload heap where the device
has one (`gpu_upload_there`): memory of the GPU's that the CPU writes, on a
system with Resizable BAR, a runtime with `D3D12_FEATURE_D3D12_OPTIONS16`
and a driver that offers it. Every draw reads them, and from the upload heap
each read crosses the bus. Without one, or when it is full, they are in the
upload heap as before. What textures are copied from is always there. The
log says at shutdown which it was; `XEMU_D3D12_GPU_UPLOAD=0` turns it off.
vkd3d has none, so the tests run without.

`x12_constants` hands the back the front's own copy of a stage's constants,
so that a draw copies them once, to the page.

## What a session cost

When the content is closed the log has, beside the shader seed's line, how
many surfaces went to RAM because another took their place, how many
command lists were submitted, how often the renderer waited for the GPU and
for which of the reasons above, and how many pipeline states were made at a
draw (and how many of those with shaders the driver had not compiled yet)
against how many ahead. The lines "the draw thread's time" (`cost.h`, on
Direct3D 9 and 11 too) say for surfaces taken from RAM, brought to RAM and
made, for textures, shaders and pipeline states at a draw, and for waits:
how many, how many of 2 ms or more, the longest, and the sum. A report of
stutter is read from those lines.

One more line (`frame_report` in `d3d11/renderer.c`) says how many frames there
were and how far apart, what the draw thread worked for each, how long it was
held at the flip, and here also what the GPU worked (a timestamp at either
end of a command list). A report of a low frame rate is read from that: which
of the thread, the GPU or neither is near the frame's length.
- uploads larger than a page and the first page of a kind allocate

## Tests

`libretro/tests/run.sh` runs the Direct3D 11 scenarios on it when
`HARNESS_D3D12` names the DLL that has `D3D12CreateDevice`: `d3d12.dll` on
Windows, `libvkd3d-utils-1.dll` for vkd3d under Wine; and with them a
triangle moved by a constant, whose motion vectors the harness reads as the
upscaler's (`--upscaler`, `--mv`). vkd3d does not copy
a depth-stencil surface's stencil plane from memory, which the renderer
finds out at start; reading one back goes through a shader and works. Not
run in CI, which has no Direct3D
12; `make spvdxiltest` checks the translator there.
