# Metal shaders

`hw/xbox/nv2a/pgraph/d3d/spv-air.c` translates the generators' SPIR-V to
AIR, Metal's binary shader format, in the `.metallib` container
`-[MTLDevice newLibraryWithData:error:]` takes, in memory and without Metal
source. The Metal renderer ([metal-renderer.md](metal-renderer.md)) draws with
it.

## What is made

The AIR is that of Metal 1.1 (macOS 10.11, iOS 9, tvOS 9): bitcode with LLVM
3.5's records and typed pointers. The walk over the SPIR-V module and the
LLVM module it becomes are `spv-llvm.h`'s, which Direct3D 12's DXIL
(`spv-dxil.c`) includes too; the DXIL comes out byte for byte as it did before
the two shared it.

Arithmetic is computed as written (`air.compile.fast_math_disable`), for
passes have to agree on a vertex's place and the shaders test for NaN and
infinity. In a pixel function the instructions that go neither into its depth
nor into such a test carry the fast flag one by one, as on Direct3D 12.

A number of the other kind, an integer from a float or a float from an integer,
is a call of `air.convert.*`, as in what Apple's own compiler writes, and a
constant is made the other kind by the translator. Metal takes LLVM's four
instructions for it as well. The stand-in for Metal refuses them all the same,
so that the translator keeps to the one form.

## No geometry stage

Metal has none, and every primitive but a point goes through a geometry
shader here: it gives a flat colour its provoking vertex, a pixel its
triangle's three vertices and slope, and makes quads triangles. So
`spv_to_air_vertex()` makes one vertex function of the two shaders. A draw of
it is a plain list of points, lines or triangles, `out_verts` vertices for each
primitive of the game's. For vertex *n* the function runs the vertex shader on
every vertex of primitive *n / out_verts*, then the geometry shader up to the
vertex *n % out_verts* it emits, which it gives back. The result is the
geometry shader's own, not an approximation of it. It costs the vertex shader
three runs for each of a triangle's vertices.

A vertex of the draw is then not one of the game's, so Metal's vertex
descriptors do not apply: the function reads indices and attributes out of the
buffers itself, by a description in `SpvAirDraw`. A vertex format is therefore
not part of a pipeline state, nor is whether a draw is indexed. Attributes have
to begin at a multiple of four bytes and be that far apart.

A game's points are squares of two triangles, as in the Direct3D renderers.

## What Metal's samplers lack

A sampler of Metal's has no bias for the level of detail, and a border of three
colours only. A pixel function reads both from `SpvAirSampling`: the bias is
added to the level the derivatives give. For a border of another colour it
samples once more, with a second sampler whose border is white where the
first's is black and clear. What the two differ by is the border's part of the
sample, whatever the filter, and that much of the colour is added. A sampler
with one of Metal's own borders costs one sample, as before.

## Checks

- `make spvairtest`: the translator on recorded modules, each byte for byte the
  library it was, and refusing cut ones.
- `libretro/tests/seedshaders data/shader_seeds.bin <dir> air`: every state of
  the seed dictionary as a renderer over the Direct3D front has it, with what
  it draws with until they are built.
- `libretro/tests/test-spv-air-gpu.py . <dir>`: each library held to LLVM's
  rules and to its own metadata (`metal/air_native.py`), and what it computes
  against its SPIR-V on a Vulkan driver, all vertex formats, strips, lists and
  indexed draws among it. `AIR_OPT35=<opt of LLVM 3.5>` has that LLVM read each
  one too.
- `libretro/tests/test-air-metal.c`, on a Mac: pipeline states of them, by
  Apple's own compiler. The workflow `metal.yml` runs it.

What only a Mac can tell is whether Apple's compiler takes all of it. The
container, the metadata and the calls are the forms other libretro cores' AIR
has; of Metal's functions the dictionary's shaders call `air.exp2`, `air.log2`,
`air.floor`, `air.trunc`, `air.rint`, `air.sqrt`, `air.fma`, `air.fmin` and
`air.fmax` (`.f32`, the exact ones, not `air.fast_*`), `air.discard_fragment`,
the size of a 2D texture, 2D, 3D and cube sampling, and have
`air.front_facing` as an argument. The translator also knows `air.sin`, `cos`,
`tan`, `asin`, `acos`, `atan`, `ceil`, `dfdx`, `dfdy`, `popcount` and
`air.read_texture_2d` (of floats and of unsigned integers).
