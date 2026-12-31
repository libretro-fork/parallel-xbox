# Direct3D 9 renderer

Windows only, for hardware with no Direct3D 11: a GPU with shader model 3
(pixel shader 3.0) is what it asks for. With Core Options > Video >
Graphics API (Restart) on Auto, the default, it is the renderer whenever
RetroArch's video driver is `d3d9_hlsl`; choosing Direct3D 9 there makes
RetroArch use that driver.

## One front, three devices

The renderer is the Direct3D 11 renderer's front (`pgraph/d3d11`: surfaces,
textures, shader states, draws, the display) compiled a third time over
`pgraph/d3d9/back.c`, which carries out the device calls the front makes on
a Direct3D 9 device of its own. A fix to the front is a fix to all three;
what [direct3d11-renderer.md](direct3d11-renderer.md) says of the front
holds here but for what follows.

The device is the GPU thread's alone, made without
`D3DCREATE_MULTITHREADED` and with `D3DCREATE_FPU_PRESERVE`, on the
frontend's adapter; Direct3D9Ex where the system has it. Where the GPU has
no vertex shader 3.0 the vertex stage runs in the runtime.

## What the front leaves out for it (`PGRAPH_D3D9`)

- Shaders are shader model 3 tokens, written in the core
  ([direct3d9-shaders.md](direct3d9-shaders.md)). There is no geometry
  stage: quads are drawn as their two triangles, a polygon mode is the
  device's fill mode, and lines are one pixel wide. Flat shading is the
  device's, which takes a triangle's first vertex: quads and, where the
  NV2A's last vertex provokes, triangle lists are turned to put theirs
  first. Strips and fans with the last vertex provoking are not. Wine's
  Direct3D 9 shades shader model 3 colours smooth whatever the shade
  mode, so none of this has been seen working.
- The device does the alpha test, the depth bias and clipping.
- Points are instances of a four-vertex strip, as on Direct3D 11; the
  corner's number comes from a stream of the back's own, shader model 3
  having no vertex number.
- Packed normals (11:11:10) are unpacked on the CPU.
- A state the game's seed does not name is built where it is first met:
  the dynamic sibling the other two draw with meanwhile needs more
  registers than shader model 3 has. The seed (below) is what keeps
  building off the draw path from the second play on.
- No temporal upscaler: there is no second colour target for motion
  vectors here.

## Seeds

As on the other renderers (`pgraph/seed.h`), the shader states a game
drew with are added to its seed file when the renderer goes (section 5,
shared by the three Direct3D renderers, which key a state alike), and
built on the worker from the first frames of its next play: Direct3D 11
and 12 build the dynamic siblings first, Direct3D 9 the states alone. The
log says at shutdown how many states were built ahead and how many at a
draw. The states the embedded dictionary has for a game, kept by the Vulkan
renderer, are the generators' and so the same here: they are queued behind
the game's own (Direct3D 9 leaves out the dynamic combiner covers among
them, which shader model 3 cannot hold). The dictionary covers the arcade
games; any other game's first play on a machine still builds at its draws.

## Depth

A Direct3D 9 depth buffer cannot be locked. Where the device has depth
textures (`INTZ`, all shader model 3 hardware of the three vendors) the
back reads a depth buffer by drawing its depth into a colour target as
bytes, and writes one by drawing bytes back as depth. The stencil is never
read back or written from memory: the CPU sees 0 for it, and a depth
buffer the CPU wrote keeps the stencil it had. Without `INTZ` the CPU
reads zeroes.

## Frames

Finished frames cross to the frontend as on Direct3D 11: four textures in
rotation, published through an atomic. Where both devices are Direct3D9Ex
the frontend's opens the renderer's texture by its shared handle and
RetroArch is given that (`set_texture`); the frontend's device is touched
only then, on RetroArch's thread, under its `lock_context`. Otherwise
(Windows XP, Wine) the frame is read back and handed over as memory.

## A lost device

A Direct3D 9 device can be lost, and with it everything on the GPU: the
older interface loses one to anything that takes the display (a lock
screen, another application's full screen), Direct3D9Ex only to a hung or
removed GPU. The renderer asks at each frame (`x9_lost`), draws no frame
on a lost device, and says so in `xemu_libretro_d3d9.lost`. Once a device
can be made again the glue starts the renderer over on a new one
(`d3d9_restart_renderer`, as a change of the Graphics API option does);
the game draws on from what it has in memory, and the picture is back
with its next frame. Until then RetroArch shows the last frame.

`XEMU_D3D9_LOSE_AT=N` in the environment makes the Nth frame answer as a
lost device does, and those after it until the renderer has started over,
once: the tests' way to this path, as Wine loses no windowed device.

## Not done, or not known

- Nothing here has run on Windows or on real Direct3D 9 hardware: only
  under Wine, whose runtime shares no textures, so the shared-handle path
  has never run at all.
- The lost-device path has run only through `XEMU_D3D9_LOSE_AT`: no
  device was really lost under it, so what a lost device answers to the
  renderer's last calls on it is untested.
- Vertex shaders of long vertex programs can exceed the 512 instructions a
  device must take; see direct3d9-shaders.md.
- Colour keys, window clip regions and the NV2A's depth clamp are not
  done; see direct3d9-shaders.md.
