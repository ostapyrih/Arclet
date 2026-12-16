# Jet (rasterizer subset)

Source: [CubeCoders/Jet, 601143f95a1dfaa2ef9f5e700b462538e9aa7dcb](https://github.com/CubeCoders/Jet/tree/601143f95a1dfaa2ef9f5e700b462538e9aa7dcb).
Copyright (c) 2026 CubeCoders Limited. [MIT license](LICENSE).

The files in src are from that revision: Material.cpp, Renderer.cpp,
Texture.cpp, TrigLUT.cpp and the headers they require. Renderer.cpp has one
profile-gated adaptation: reconstruct perspective-correct attributes from
Arclet's existing packed reciprocal depth, to keep opaque depth linear
in screen space and avoid per-pixel double precision division. The other
upstream sources remain unchanged. JetConfig.hpp comes from
[sdk/jet](../../sdk/jet) instead, where the Arclet adapter also provides
minimal Camera and light constructors. This adapter works with a normalized
light vector, not Jet Scene angles. Do not mix in Camera.cpp, Light.cpp or
Scene.cpp: they assume the upstream coordinate and allocation model.
The SDK embeds the MIT notice in each Jet game payload. Keep LICENSE with
any other distribution of these sources or binaries.
