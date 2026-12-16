// Optional Jet rasterizer profile. Set "jet": true in game.json.
#pragma once

#include <stdint.h>

namespace arc::jet {

// Integer coordinates: x right, y up, z forward.
struct Point {
  int16_t x, y, z;
};

// Scene objects and all their arrays are borrowed for one render() call.
// Positions are integer world units; angles are signed degrees. +Z is forward.
struct Pose {
  Point position{};
  int16_t yaw = 0, pitch = 0, roll = 0;
};
using Camera = Pose;

struct Vertex {
  Point position;
  int16_t u = 0, v = 0;  // 0..1024 = one repeat, origin top left
  Point normal{};      // zero = face normal fallback for smooth shading
};

enum class Filter : uint8_t { Nearest, Bilinear };
enum class Address : uint8_t { Repeat, Clamp };
enum class Shading : uint8_t { Legacy, Unlit, Flat, Gouraud, Phong };
enum class Blend : uint8_t { Alpha, Additive };
enum class Cull : uint8_t { None, Back, Front };
enum class Pass : uint8_t { All, Opaque, Translucent };

struct Texture {
  const uint16_t *pixels;             // row-major RGB565
  uint16_t width, height;
  uint32_t count;                      // available pixels, not bytes
  Filter filter = Filter::Nearest;
  Address address = Address::Repeat;
  bool colorKey = false;              // nearest only
  uint16_t key = 0;
};

struct Material {
  uint16_t color = 0xffff;
  const Texture *texture = nullptr;    // replaces color when present
  bool lit = false;                    // Legacy shading: true = Flat
  Shading shading = Shading::Legacy;
  Blend blend = Blend::Alpha;
  Cull cull = Cull::None;
  uint8_t alpha = 255;
  bool perspective = true;
  int16_t depthBias = 0;                // negative = closer; reciprocal depth units
  uint8_t specular = 0, gloss = 0;      // optional Phong highlight
};

struct Light {
  Point direction{-1, 2, -2};          // towards source, world coordinates
  uint8_t intensity = 192, ambient = 64;
};

struct Face { uint16_t a, b, c, material = 0; };
struct Mesh {
  const Vertex *vertices;
  uint16_t vertexCount;
  const Face *faces;
  uint16_t faceCount;
  const Material *materials;
  uint16_t materialCount;
};
struct Instance {
  const Mesh *mesh;
  Pose pose{};
  const Material *materialOverride = nullptr;
  const Vertex *morphTarget = nullptr;  // position + normal; same vertex order as mesh
  uint16_t morphCount = 0;
  uint8_t morphWeight = 0;
  bool castsShadow = true;
};
struct Scene {
  const Instance *objects;
  uint16_t count;
  Camera camera{};
  Light light{};
};

struct Keyframe { uint16_t tick; Pose pose; };
enum class Playback : uint8_t { Once, Loop };
// Sorted keyframes, strictly increasing ticks starting at zero.
bool samplePose(const Keyframe *keys, uint16_t count, uint32_t tick,
                Playback playback, Pose &pose);

struct Bone {
  int16_t parent = -1;        // earlier bone index, or -1 for a root
  Pose bind{};                // parent-local bind transform, in mesh space
};
struct BoneWeights {
  uint8_t joints[4]{};        // ignored where weight is zero
  uint8_t weights[4]{};       // sum must be 255
};
struct SkinTransform {
  float localToMesh[12];      // internal scratch, one entry per bone
  float inBind[12];
};
struct Skeleton {
  const Bone *bones;
  uint8_t count;              // max 64
};
struct SkinWorkspace {
  SkinTransform *transforms;
  uint8_t transformCount;
  Vertex *vertices;
  uint16_t vertexCount;
};
// Produce caller-owned skinned vertices. Pass local pose array of at least
// skeleton.count entries (null = bind pose) and one weight record per vertex.
bool skin(const Skeleton &skeleton, const Pose *localPoses, const Mesh &mesh,
          const BoneWeights *weights, uint16_t weightCount, const SkinWorkspace &work);

struct TranslucentFace {
  float z;                    // camera-space centroid; internal workspace
  uint16_t instance, face;
};
struct Translucency {
  TranslucentFace *faces;
  uint16_t capacity;
};

struct DirectionalShadow {
  uint16_t *depth;             // caller-owned, resolution² 16-bit cells
  uint32_t count;
  uint8_t resolution = 64;     // 16…128
  Point center{};
  uint16_t halfExtent = 128;  // X/Y extent in light space
  uint16_t halfDepth = 128;   // extends both ways from center along light axis
  uint16_t bias = 2;          // world units
  uint8_t strength = 112;     // 0 = off, 255 = black
  bool pcf = false;           // optional 2×2 percentage-closer filtering
};

struct ShadowPlane {
  int16_t y;
  int16_t minX, maxX, minZ, maxZ;
};

enum class Effect : uint8_t { Scanlines, Cel, Pixelate, Chromatic, Antialias, Bloom, Motion };
struct EffectBuffer {
  uint16_t *pixels = nullptr;
  uint32_t count = 0;
  bool hasHistory = false;            // set/reset by caller on buffer reuse
};

class View {
 public:
  static constexpr int width = 160, height = 120;
  explicit View(int16_t horizonY = height / 2) : horizon(horizonY) {}
  ~View();
  View(const View &) = delete;
  View &operator=(const View &) = delete;

  // Game task only. One view owns the canvas until the game exits.
  bool begin();
  void clear(uint16_t rgb565);
  void triangle(Point a, Point b, Point c, uint16_t rgb565);
  void quad(Point a, Point b, Point c, Point d, uint16_t rgb565) {
    triangle(a, b, c, rgb565);
    triangle(a, c, d, rgb565);
  }
  // Draw into the current color + depth buffers. Returns false if not ready
  // or if any input is invalid. Valid faces still render on a partial error.
  bool face(Vertex a, Vertex b, Vertex c, const Material &material, const Light &light = {});
  bool render(const Scene &scene, Pass pass = Pass::All);
  bool translucent(const Scene &scene, const Translucency &sort);
  // Build a bounded orthographic shadow map from world casters and darken
  // receivers in the current opaque depth buffer. Call before translucency.
  bool shadow(const Scene &scene, const DirectionalShadow &map);
  // Project world geometry onto a horizontal receiver plane. Draw between
  // opaque and translucent passes; cap shadow with the opaque depth buffer.
  bool shadow(const Scene &scene, const ShadowPlane &plane, uint16_t color, uint8_t opacity = 160);
  // Operate on RGB565 before blit. Full-frame scratch needed by Chromatic,
  // Antialias, Bloom and Motion; Motion retains history in that buffer.
  bool effect(Effect effect, uint8_t strength = 64, EffectBuffer *scratch = nullptr);
  // Copy to the Arclet canvas, allowing regular HUD calls before arc::endFrame().
  void blit() const;
  uint16_t *pixels();  // RGB565 backdrop; does not change depth.
  // Read back view-space integer Z. Zero means no depth hit (or out of bounds).
  uint16_t depthAt(int x, int y) const;
  void wireframe(bool enabled);  // debug overlay; bypasses depth and shading
 private:
  const int16_t horizon;
  struct State;
  State *state = nullptr;
};

}  // namespace arc::jet
