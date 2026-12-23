# Direct3D 9 shaders

Groundwork for a Direct3D 9 renderer, meant for hardware with no Direct3D
11 or 12. There is no such renderer yet: this is how its shaders are made,
and what is tested of them.

## Bytecode written in the core

As on Direct3D 11 and 12, no HLSL and no compiler DLL: the generators'
GLSL goes through the in-tree compiler to SPIR-V, and
`pgraph/d3d/spv-sm3.c` (`spv_to_sm3`) writes shader model 3 tokens from
it, ready for `CreateVertexShader` / `CreatePixelShader`.

Shader model 3 has less than the generators use elsewhere, so they have a
mode for it (`pgraph_glsl_gen_vsh_sm3`, `pgraph_glsl_gen_psh_sm3`):

- no geometry stage: 9 varyings instead of 13
- no bits of a float: bounds are written as numbers, packed normals come
  as plain vectors (the renderer has to unpack them)
- the pixel stage leaves to the device what it does itself: depth and its
  bias, the alpha test, clipping. Depth is written only by the dot-product
  depth replace modes. Colour keys and window clip regions are not done.
- texture sizes come as constants (`sm3TexSize`)
- a product with zero is not kept from an infinity in vertex programs: the
  guard was most of a program's length

and the translator does the rest:

- integers and booleans are floats; masks and shifts are arithmetic
  (fields wider than 24 bits are refused)
- the uniform block is compacted to the registers a shader reads
  (`cb_map`, with `cb_int` marking integer words), literals follow it
- 32 temporaries: values are packed by component over their exact
  lifetimes, dead stores go
- no `continue` or early return (flags), arrays in temporaries as
  selections, loops as `rep` with `break`
- half-pixel offset from a constant the renderer sets (`halfpixel_reg`),
  y negated
- copies and constants are folded, `if`/`else` of plain moves become
  selections

A shader that cannot be written is refused with a reason, never guessed.

## Tests

- `libretro/tests/test-spv-sm3.c` (`make spvsm3test` builds it): shaders with known
  answers, run on a CPU model of the instruction set
  (`libretro/tests/sm3-run.h`), folded and unfolded
- `seedshaders <seeds> <dir> sm3`: every state of the seed dictionary is
  translated, and the folded translation run against the unfolded one
- `libretro/tests/test-sm3-device.c`: gives each of those to a Direct3D 9
  device and draws with it (run by `run.sh` for a Windows core)

## Known limits

- Vertex shaders of long vertex programs are longer than the 512
  instructions a device must take (84 of the seed dictionary's 799; the
  longest 1201). Devices say how many they take
  (`MaxVertexShader30InstructionSlots`); nothing here was run on a real
  one, only on Wine's.
- NaN and infinity are not told apart from numbers.
- Float depth textures and integer vertex inputs are refused.
