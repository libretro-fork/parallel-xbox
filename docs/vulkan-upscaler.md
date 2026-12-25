# The Vulkan renderer and the frontend's temporal upscaler

With RetroArch's temporal upscaler on (DLSS Super Resolution, on its
`vulkan` driver), the Vulkan renderer hands over what it needs beside each
frame (`RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE`): motion
vectors, depth and the frame's sub-pixel jitter. The Direct3D 12 renderer
does the same (`direct3d12-renderer.md`). Nothing changes while it is off.

## How

The NV2A is sent vertices and the constants its vertex stage places them
with, and no camera, so a surface's motion is found by running the vertex
stage twice (`pgraph/glsl/motion.c`): once as the draw has it, once with
the constants the same draw had in the frame before, matched by its vertex
stage and its place among the frame's draws with that stage. The pixel
stage writes the way back from the first position to the second, in pixels,
to a second colour target: what moved right by two has -2, as DLSS, FSR and
XeSS take it and `libretro.h` has it since 24 December 2026. The
stages are the generators', rewritten as text and compiled by the core's
own compiler; the emitters that write SPIR-V directly are not used then.

The renderer is in this mode for its whole life (`PGRAPHVkState.motion`).
The glue asks the frontend before each frame (`ui/libretro.c`
`vk_upscaler_poll`) and, when the upscaler comes or goes, takes the
renderer off the device and puts it back, as it does around a context
change: every shader module, render pass and pipeline is another, and
there is no telling them apart afterwards. The same when the upscaler asks
for another texture LOD bias, which is in every sampler.

In this mode:

- every colour surface has a second image, RG16F, for its motion vectors
  (`SurfaceBinding.mv_image`), the last attachment of its render pass. A
  clear of all colour channels clears it too. A draw blended over what is
  there by its alpha writes its own where that is a half or more (a HUD,
  hair, leaves) and leaves the other's elsewhere; one blended any other way,
  as light that is added is, leaves it (`pgraph_motion_blend`). That
  needs the GPU's `independentBlend`, without which the upscaler is not
  used at all.
- the shader object route and its prepared stages are off: they draw with
  dynamic rendering and stages that write no motion. Pipelines are made as
  on a GPU without shader objects, ahead where the dynamic states and
  pipeline libraries allow and at the draw where not.
- the two values a draw's motion needs between its stages take six
  components at locations 13 and 14, which is what a geometry stage's
  inputs have left on a GPU that takes 64.
- the frame shown is the surface as large as it was drawn, and its motion
  vectors and depth are copied into images of the frame's slot, in the
  frame's own command buffer: the surfaces are drawn into again while the
  frontend reads. A frame drawn without a depth surface goes with a depth
  image at the far plane.
- the surfaces' scale is the whole number that brings the picture nearest
  the height the upscaler asks for, and not past the largest size it takes,
  whatever the Internal Resolution option says. The Direct3D 12 renderer
  scales by a fraction and meets the size exactly; this renderer's scale is
  a whole number throughout.

- the jitter goes over eight offsets for each pixel of the output that one
  drawn covers: 18 at two thirds of the output's size, 32 at half, and 16
  at least. How much is upscaled is told from the LOD bias asked for.

## What it does not do

- vertices the game moves on the CPU, and a draw with no match in the frame
  before, stand still to it
- there is no transparency mask
- a picture composed from several surfaces or from memory goes to the
  frontend without motion vectors, and is shown as it is
- anti-aliased surface modes are not tested
- the vertex stage costs twice while the upscaler is on, and each colour
  surface takes as much memory again

## Tests

`libretro/tests/run.sh`, on any Vulkan device (Mesa's lavapipe in CI): a
triangle moved two pixels a frame by a constant, whose motion vectors and
depth the harness reads from the images handed to its upscaler interface
(`--upscaler`, `--mv`); the same at a render size asked for
(`--upscaler-size`); and the upscaler turned on and off while the content
runs (`--upscaler-from`, `--upscaler-until`).
