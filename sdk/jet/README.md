# Jet for native color games

Add `"jet": true` to a native game.json and include `<arclet/jet.h>`.
Declare `"display": ["color"]` unless the game also has a separate mono path.
Only opted-in games compile the [vendored Jet rasterizer](../../third_party/jet);
no extra firmware code, driver, worker task or system framebuffer is needed.

Try [Sunset Circuit](../examples/jet-track) or [Crystal Lab](../examples/jet-lab) from the repository root:

```sh
./arclet sim sdk/examples/jet-track --display color --window
./arclet build sdk/examples/jet-track
./arclet sim sdk/examples/jet-lab --display color --frames 120 --snap 28
python3 studio/tests/run_jet.py
python3 studio/tests/run_jet.py --native  # also package both ESP32 targets
python3 studio/tests/run_jet.py --qemu h1  # requires Studio firmware toolchain + Espressif QEMU
```

Steer with Left/Right, accelerate with A, brake with B. The car cruises by
default. In Crystal Lab, A toggles nearest/bilinear sampling and B toggles directional shadows. The demos request 30 fps; simulated time is not a hardware benchmark.
To capture a frame without SDL, replace `--window` with `--frames 120 --snap 120`.

## Rendering

Use a single local View in game_main, not a global. Keep all calls on the
game task. The SDK owns the palette and resets the camera and clip for blit.

```cpp
arc::jet::View view;
if (!view.begin()) return -1;
while (arc::running()) {
  arc::nextFrame();
  view.clear(0x0000);
  view.triangle({-24, -16, 96}, {24, -16, 96}, {0, 20, 96}, 0xf800);
  view.blit();
  // Draw a regular Arclet HUD here, then present once.
  arc::endFrame();
}
```

## Geometry, materials and light

The public C++17 API is [arclet/jet.h](../include/arclet/jet.h); games
should not include the upstream headers. `triangle` and `quad` take
camera-space points. Use `face` to add material and UVs to an immediate
triangle, or `render` for a world-space scene of indexed meshes.
All paths share color and depth until `clear`. `pixels()` gives you the
RGB565 backdrop without touching depth; it is null before `begin()`.

Coordinates are signed integer units: +X right, +Y up, +Z forward.
The 160×120 projection uses a 96-pixel focal length centered at (80,60);
the View constructor accepts a different horizon Y. Triangles are clipped
against all four screen edges plus Z = 8 and Z = 4096 before projection.
Reciprocal depth maps to 16 bits, with less precision at a distance.
Avoid coplanar overlays. Provide convex planar quads.

Example between `view.clear()` and `view.blit()`:

```cpp
using namespace arc::jet;
static constexpr uint16_t checks[] = {0xffff, 0x001f, 0x001f, 0xffff};
static constexpr Texture paint{checks, 2, 2, 4};
static constexpr Material materials[] = {{0xffff, &paint, true}};
static constexpr Vertex verts[] = {
    {{-24,-24,0},0,1024}, {{-24,24,0},0,0},
    {{24,24,0},1024,0},   {{24,-24,0},1024,1024}};
static constexpr Face faces[] = {{0,1,2}, {0,2,3}};
static constexpr Mesh mesh{verts, 4, faces, 2, materials, 1};
Instance signs[] = {{&mesh, {{-36,0,110},-15}}, {&mesh, {{36,0,110},15}}};
Scene scene{signs, 2};
scene.camera.position = {0, 0, -10};
scene.light = {{1,1,-3}, 210, 45};
if (!view.render(scene)) return -1;
```

- A pose applies roll, pitch, yaw, then translation. Angles are degrees.
  Positive roll lifts +X, positive pitch raises the nose and positive yaw
  turns +Z towards +X. The camera applies the inverse pose.
- Mesh positions, texture data, indices, materials and scene instances are
  borrowed only during the call. Counts are element counts. Every face has
  three zero-based vertex indices and a material index (default 0).
  The caller must provide arrays of at least the declared lengths.
  Invalid indices, missing arrays or malformed textures are skipped and
  cause `render` to return false. A fully clipped face is not an error.
- A texture replaces the solid color. Use tightly packed RGB565, 1…1024
  per side, nearest or bilinear sampling (nearest default). The UV origin is
  top left with 1024 units per repeat. Select repeat or clamp on the Texture.
  Perspective-correct UVs are the default, using the same reciprocal as
  depth; set `material.perspective=false` for the cheaper affine path.
  An optional color key is accepted with nearest sampling only.
- Faces are two-sided by default; optional `Cull::Back` removes triangles
  facing away using the (B − A) × (C − A) right-hand normal. `Cull::Front`
  reverses that. `wireframe(true)` enables depth-free debug outlines.
- Flat, Gouraud and Phong use a world-space directional source plus ambient
  fill. Unlit bypasses both. `Material::lit` selects flat shading when
  `Shading::Legacy` is used. Use consistent winding. Supply a vertex normal
  for smooth shading, or zero to fall back to the face normal. The direction
  points **towards** the source; a zero vector gives ambient only. Intensity
  and ambient are 0…255. Immediate faces use a camera-space light. Phong also
  accepts optional specular and gloss.

## Compositing and effects

Opaque faces write depth. Alpha and additive faces test depth, but do
not write it. `render(scene)` draws all opaque geometry first, then
translucency in submitted order. For automatic sorting, draw
`render(scene, Pass::Opaque)`, apply optional shadows, then call
`translucent(scene, {work, capacity})`. Pass a temporary array of
`TranslucentFace` entries (8 bytes each), large enough for every
nonzero-alpha translucent face across the scene, even if clipped.
The list sorts back-to-front by camera-space triangle centroid,
with submission-order ties. Invalid input or insufficient capacity
returns false and leaves color unchanged. It does not resolve cyclic
overlaps or intersecting translucent geometry; split those surfaces
or arrange the art for a stable order. `depthAt(x,y)`
returns the approximate visible opaque Z (0 for untouched/out of bounds).

For arbitrary opaque receivers use `shadow(scene, DirectionalShadow)`
after the opaque pass and before translucent faces. The map is a
directional, orthographic volume centered in world space. Tune its
half-extents to fit the relevant geometry; a tight volume increases
effective resolution. It reads the already-visible opaque depth,
so it can shadow ground, walls or the model itself without a
second screen-depth buffer. Use the same camera as the opaque pass.
No render flags or driver changes are needed. To exclude a mesh
from casting, set `instance.castsShadow=false`. Translucent and
color-keyed casters are skipped. The mask darkens final opaque color
uniformly (including unlit color); it is not a physically-based
lighting pass.

Supply `resolution²` uint16 cells. Resolutions 16…128 are supported:
64×64 uses 8,192 B and 128×128 uses 32,768 B. Optional 2×2 PCF
softens hard pixel borders. Tune world-space bias to avoid self-shadow
acne without lifting the shadow off the object. Empty depth pixels and
surfaces outside the light volume remain unchanged. The map is
in-place scratch, recomputed per call, and cannot alias the render
buffers. No cascades, point-light maps or shadows from transparent texels.

For a cheaper option, draw planar shadows after opaque geometry and
before translucent geometry. Pass a scene of casters, the same camera/light,
and the rectangular ground receiver. `shadow()` projects caster
geometry away from a light with positive Y and clips to the supplied
world rectangle. The caller must draw that ground surface; there is no
arbitrary receiver or self-shadowing. Prefer opaque dark matte
shadows so overlapping triangles don't accumulate alpha. The pass
uses a small depth bias. Keep the receiver separate from nearby
coplanar props.

Invoke post-FX **after** world rendering and **before** `blit`.
`Scanlines`, `Cel` and `Pixelate` run in place with zero scratch.
`Antialias`, `Bloom`, `Chromatic` and `Motion` use a non-overlapping
caller-owned `EffectBuffer` of width × height RGB565 pixels (38,400 B).
These are bounded Arclet equivalents, not bit-identical Jet PostFX.
Motion retains the previous frame until the same buffer is overwritten
by another buffered effect, or the game resets `hasHistory`. Use a
separate history buffer when combining Motion with other buffered
effects. Strength 0 is a no-op. Effects change color only, so draw HUD
after blit for clean labels.

## Assets and animation

Export triangulated Wavefront OBJ with positions, UVs and optional
normals. Use the same axis convention as the SDK (convert in the
exporter). The converter accepts relative OBJ indices and splits
vertices at UV/normal seams. It flips OBJ V into the SDK's top-left
origin, scales positions to signed world units and normalizes normals.
For texture assets, provide an ASCII P3 PPM and a JSON material map
as in Crystal Lab. An OBJ using named materials must map them
explicitly; arbitrary MTL files, PNG/JPEG and skeletal data are not
parsed by the OBJ converter. The emitted header is an ordinary C++ constant mesh, not a
runtime file or heap allocation:

```sh
python3 sdk/tools/jet_obj.py sdk/examples/jet-lab/assets/crystal.obj \
  sdk/examples/jet-lab/crystal.h --namespace crystal --scale 24 \
  --materials sdk/examples/jet-lab/assets/crystal.json
```

Instanced models share geometry and may override material. Drive an
instance's pose with `samplePose`: provide strictly increasing integer
ticks starting at zero, `Playback::Once` to hold the final pose or
`Playback::Loop` to wrap. Positions are linear; Euler angles take the
shortest arc between adjacent keys. A morph target is a borrowed
second vertex array in the same order and count as the base mesh;
weight 0…255 blends position and normal. Only one morph target is
blended at a time; it does not change texture UVs or topology. For
looping rigid animations match the first and last poses modulo 360°.

For skeletal animation, provide parent-local bind poses and animated
local poses. Bones are parent-first (each parent is either −1 or a lower
index) and capped at 64; multiple roots are allowed. Each vertex needs
one `BoneWeights` record with up to four influences summing to 255.
`skin()` blends transformed positions and normalized normals and
preserves the base UV. It writes into a separate `Vertex` array
(16 B × vertex count) using one `SkinTransform` per bone (96 B).
Point the mesh at those output vertices for the normal render and
shadow paths; the base mesh remains unchanged. A null pose array
copies the bind mesh. Crystal Lab's fluttering pennant uses two
bones, keyed tip poses and blended seam vertices. No runtime glTF
or skeletal asset import, IK, constraints or animation state machine
is bundled. Applications can sample bone tracks with `samplePose()`.

This is an Arclet layer over the pinned Jet rasterizer, not its STL
scene graph. See the [coverage matrix](COVERAGE.md) for supported and
unsupported upstream features. Opted-in modules link the required math
routines, not the C++ runtime.

## Memory and presentation

Two game-owned 38,400-byte buffers (RGB565 and 16-bit depth) plus the
existing double-buffered Color256 canvas (38,400 bytes) total 115,200
bytes before state and allocator overhead. The demo declares 116 KiB of
game heap. Budget static module memory and the task stack separately.
On failure, begin returns false; exit the game to release the system canvas.
PSRAM is preferred for the large allocations but not mandatory.

`render()` does not grow the game heap. It transforms three vertices per
face and clips with two nine-vertex scratch arrays (576 bytes together) on
the game task stack. Memory for meshes and textures belongs to the caller.
Each vertex is 16 bytes, each face is 8 bytes and texture data needs
2 × width × height bytes. Optional post-FX scratch costs 38,400 bytes
per buffer. Increase the game.json heap budget if allocating one. There is no implicit copy of an entire mesh.
Sunset Circuit logs its own heap use. Crystal Lab budgets 124 KiB
to include its 64×64 shadow map. Sort and skin workspaces in that
example are small local arrays. Use the native build report for
code/data and Studio's stack probe to find headroom; check the
physical target separately.

blit converts RGB565 to a fixed RGB332-derived palette one 160-byte row
at a time using the existing sprite API. Entry 255 is transparent, so
white maps to 254. Expect reduced color precision. Measure the conversion,
120 row submissions, display transfer and heap headroom on real hardware
before considering an optional RGB565 presentation API.
