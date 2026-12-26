# Metal renderer

macOS. With Core Options > Video > Graphics API (Restart) on Auto, the default,
it is the renderer whenever RetroArch's video driver is `metal`; choosing Metal
there makes RetroArch use that driver. With any other driver macOS has the
OpenGL renderer, as before.

**It has not been run on a Mac.** What is said below was checked on a stand-in
for Metal (see Checks).

## One front, a fourth device

The renderer is the front the Direct3D renderers share (`pgraph/d3d11`:
surfaces, textures, shader states, draws, the display) compiled over
`pgraph/metal/back.c`, as Direct3D 12 and 9 compile it over theirs. What
[direct3d11-renderer.md](direct3d11-renderer.md) says of the front holds here.
`metal/d3d.h` has the descriptions of Direct3D the front fills in, for systems
without its headers. There is no temporal upscaler on Metal.

The back talks to Metal through the Objective-C runtime, from C. It uses the
frontend's device and its command queue. The queue runs what it is given in
order, so there is no fence between the two: a frame is on the queue before the
frontend is told of it, and is handed over as the texture it is. A frame's
texture is drawn into again once the frontend has said, by its sync index, that
it is done with it. When the frontend's video comes back on another device or
queue, the renderer starts over from the guest's memory.

## Draws

What the front does is written down in a ring and carried out into Metal's
encoders by the same thread. A target's clear is kept until it is next drawn
into, where it is the pass's load action and costs nothing. New textures are
filled in a command buffer of their own ahead of the frame's, so a texture met
in the middle of a pass does not end it.

There is no geometry stage and no vertex descriptor: see
[metal-shaders.md](metal-shaders.md). **Every primitive but a point goes
through the geometry stage's part of the vertex function.** None can be a plain
indexed draw: every pixel shader works out the console's depth from its
triangle's three vertices and slope, which only that stage has. That is so of
all 868 pixel shaders of the dictionary.

## Pipeline states

One is a vertex function, a pixel shader, the blending and the targets'
formats. Culling, depth, stencil and the vertex format are not part of it. None
is made by the thread that draws. A draw that has none yet goes with the
shaders that stand in for its own, as on the other renderers, when those have
one; else it is kept, in its place, until a worker has made it, and what follows
waits behind it. The game goes on to its next flip and the last picture stays.
No draw is left out, and none is made with a state that is only like its own.

What a game drew with is kept in its seed file (section 7) and made by the
workers when it is next played.

## Differences between GPUs

- depth is a 32-bit float with 8 bits of stencil, on every GPU: none of Apple's
  has 24 bits. A float has each of the 24-bit values, and the pixel shaders
  round to them
- the compressed texture formats are decoded where a GPU has none
- a texture of 32-bit floats (the guest's depth formats sampled as textures) is
  not filtered where a GPU cannot
- a surface sampled without its alpha is a view with an alpha of one, or a copy
  where there is no such view

## Settings for tests

`XEMU_METAL_PSO_WORKERS`, `XEMU_METAL_SLOW_PSO` (ms), `XEMU_METAL_CB_PAGE`
(bytes), as Direct3D 12's; `XEMU_D3D12_HOLD_GUEST` holds the guest here too.

## Checks

`make HAVE_METAL=1` on Linux builds the renderer and `libmtlsim.so`
(`libretro/tests/metal/mtlsim.c`), a stand-in for Metal and the Objective-C
runtime. It runs the shaders' own AIR, made into the machine's code by
`air_native.py`, and fails a test for what Metal's validation would refuse:
messages to what is gone, formats, bindings, alignments, rectangles, encoders
left open, objects not let go of. It needs LLVM 14 to 18.

- `libretro/tests/run.sh` with such a core draws the test ROM's scenarios with
  it (`harness --metal`), with what is only this renderer's
- `make HAVE_METAL=1 metalbacktest`: the back alone, for what no ROM comes to
- `libretro/tests/metal/compare-pictures.py`: whole pictures against another
  renderer's
- `libretro/tests/metal/mac.sh`: the test ROM on a Mac's own Metal, with
  `mtlhost.c` in the stand-in's place. The workflow `metal.yml` runs it and
  writes what Metal refused as annotations, which are read without signing in

What only a Mac can tell: whether its Metal takes the shaders and the calls,
how fast it is, and what its GPU makes of precision.
