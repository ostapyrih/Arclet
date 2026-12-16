# Arclet Jet coverage

Reference: [CubeCoders/Jet feature inventory](https://github.com/CubeCoders/Jet/blob/601143f95a1dfaa2ef9f5e700b462538e9aa7dcb/README.md#feature-highlights)
at commit `601143f95a1dfaa2ef9f5e700b462538e9aa7dcb`. This is a
game-core RGB565 profile plus Arclet adapters, not a drop-in port of
the entire upstream framework.

| Feature | Arclet SDK coverage | Checks / caveat |
| --- | --- | --- |
| Meshes, per-face materials, quads and instances | Indexed triangle meshes; immediate convex quad; shared instances, optional per-instance material override | Sunset Circuit uses shared signs; Crystal Lab imports a mesh. Indexed faces checked for invalid indices. |
| Scene, camera, projection, clipping | Borrowed instances, pose transform and inverse camera; clip all six planes; only one framebuffer resolution | Contract exercises yaw and frustum crossing. No heap-backed Jet scene graph. |
| Affine, perspective, nearest, bilinear | Both interpolations; nearest/bilinear, clamp/repeat; RGB565 only; nearest optional color key | Contrasting sample at an oblique triangle, mixed bilinear sample, color-key depth behavior. Not tiled megatextures nor animated palette textures. |
| Z-buffer, painter mode, precise sorting | 16-bit monotonic reciprocal depth, manual bias and culling, readback; optional bounded triangle sorting | Contract checks depth, culling and draw order. No painter-only mode or bucket sorting. |
| Flat, Gouraud, Phong, wireframe | Jet shading, smooth vertex normals, optional Phong gloss, wireframe debug switch | Lit, shadow-facing and smooth gradient pixels checked; Crystal Lab showcases Phong. |
| Ambient / directional, depth brightness | Ambient + one directional light, world-relative or camera-relative | Tested in contract. No point-light list, shadow maps or distance darkening. |
| Blending and transparency | Alpha and additive with depth test/no write, color keys, depth-separated passes | Pixel probes distinguish blend modes and occlusion. Opt-in stable centroid sorting across meshes, not order-independent for intersections. No subtract, multiply, average, XOR or screen-door/noise dithering. |
| Shadows | Arclet: bounded planar shadows and a directional 16-bit depth map for arbitrary opaque receivers, optional 2×2 PCF | Tests rectangle clipping, a vertical receiver, nearer-depth occlusion, disabled casters and scratch alias rejection. No volume-wide cascades, point shadows or alpha silhouettes. |
| CRT, cel, pixelate | Arclet in-place effects | Contract covers all three; Crystal Lab toggle shows scanlines. |
| AA, bloom, chromatic, motion | Arclet bounded variants; optional 38,400 B of caller-owned RGB565 scratch/history per buffer | Contract checks pixels/history and alias rejection. Not bit-identical to Jet's FXAA, separable blur or SIMD effects. |
| OBJ loader, primitives and picking | Offline OBJ→C++ with RGB565 material/PPM import; no runtime decoder. Immediate quads/triangles; pixel depth query | Regenerated fixture and malformed/relative indices tested; no runtime primitive generators or primitive ID picking. |
| Animation | Rigid keyframes, one morph target, linear-blend skeletal animation (64 parent-first bones, four influences) | Blended position and normal, child hierarchy, bind pose, capacity/invalid-weight checks; no skin import, IK, constraints or imported tracks. |
| Fog and distance fades | Not exposed | Needs additional per-pixel math and configurable material policy; do not treat as implemented. |
| Half-width, fields, reconstruction, water or SSR | Not exposed | These modes change buffer layout or directly depend on a display/field integration; keep existing Arclet presentation path. |
| Programmable shaders, palette cycling, particles and lens flare | Not exposed | No guarantee for Jet sample-specific effects. Implement custom game-side effects using immediate faces, depth and HUD where sufficient. |
| Jet 2D sprites and alternate display drivers | Not ported here | Use Arclet 2D on the normal canvas after `blit`. This task does not change the 2D engine, OS, Store, drivers or ABI. |

Run `python3 studio/tests/run_jet.py --native` for Studio pixel
assertions and native ESP32/S3 package builds. The optional
`--qemu h1` runs the signed game module through the original
Studio firmware and requires Espressif QEMU and PlatformIO.
A host simulation or a native package build does not verify physical FPS,
device heap layout, or LCD timing.
