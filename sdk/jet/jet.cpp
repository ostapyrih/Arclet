#include <arclet/arclet.h>
#include <arclet/jet.h>
#include <new>
#include <math.h>
#include "../../third_party/jet/src/Renderer.hpp"

#ifdef __XTENSA__
// Newlib's sqrtf references errno even for a non-negative squared length.
// This freestanding game has one task and does not link the rest of libc.
extern "C" int *__errno() {
  static int error;
  return &error;
}
#endif

// Only nearPlane and farPlane are read by Jet's rasterizer. Arclet supplies
// projection and already-normalized light directions, not Jet Scene angles.
Renderer::Camera::Camera() : fov(0), halfFOV(0), tanHalfFOV(0), fovFactor(0) {
  nearPlane = 0;
  farPlane = 65535;
}
Renderer::AmbientLight::AmbientLight(Color c) : color(c) {}
Renderer::DirectionalLight::DirectionalLight(Vector3 unit, Color c, uint16_t power)
    : direction{}, color(c), intensity(power), worldLightDir(unit), lightDir(unit) {}

namespace arc::jet {
namespace {
constexpr int kPixels = View::width * View::height;
constexpr int kNear = 8, kFar = 4096, kFocal = 96;

// A quarter wave in Q10 keeps trig out of libm and needs just 182 bytes.
float sine(int angle) {
  static constexpr int16_t quarter[] = {
    0, 18, 36, 54, 71, 89, 107, 125, 143, 160, 178, 195, 213,
    230, 248, 265, 282, 299, 316, 333, 350, 367, 384, 400, 416, 433,
    449, 465, 481, 496, 512, 527, 543, 558, 573, 587, 602, 616, 630,
    644, 658, 672, 685, 698, 711, 724, 737, 749, 761, 773, 784, 796,
    807, 818, 828, 839, 849, 859, 868, 878, 887, 896, 904, 912, 920,
    928, 935, 943, 949, 956, 962, 968, 974, 979, 984, 989, 994, 998,
    1002, 1005, 1008, 1011, 1014, 1016, 1018, 1020, 1022, 1023, 1023, 1024, 1024,
  };
  angle %= 360;
  if (angle < 0) angle += 360;
  const int a = angle % 180;
  const int value = quarter[a > 90 ? 180 - a : a];
  return (angle >= 180 ? -value : value) / 1024.f;
}

struct Vec {
  float x, y, z;
  Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
  Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
  Vec operator*(float s) const { return {x * s, y * s, z * s}; }
  Vec cross(Vec b) const { return {y*b.z - z*b.y, z*b.x - x*b.z, x*b.y - y*b.x}; }
  float dot(Vec b) const { return x*b.x + y*b.y + z*b.z; }
  Vector3 unit() const {
    const float d = dot(*this);
    if (!d) return {0, 0, 0};
    const float s = Renderer::FIXED_POINT_SCALE / sqrtf(d);
    return {int(x*s), int(y*s), int(z*s)};
  }
};
Vec vec(Point p) { return {float(p.x), float(p.y), float(p.z)}; }

// Columns of the local-to-world matrix: roll, then pitch, then yaw.
struct Basis {
  Vec right, up, forward;
  explicit Basis(const Pose &p) {
    const float sy = sine(p.yaw), cy = sine(p.yaw + 90);
    const float sp = sine(p.pitch), cp = sine(p.pitch + 90);
    const float sr = sine(p.roll), cr = sine(p.roll + 90);
    forward = {sy*cp, sp, cy*cp};
    const Vec r{cy, 0, -sy}, u = forward.cross(r);
    right = r*cr + u*sr;
    up = u*cr - r*sr;
  }
  Vec rotate(Vec p) const { return right*p.x + up*p.y + forward*p.z; }
  Vec inverse(Vec p) const { return {right.dot(p), up.dot(p), forward.dot(p)}; }
};

struct ClipVertex { Vec p; float u, v; Vec normal; };
ClipVertex vertex(Vertex v) { return {vec(v.position), float(v.u), float(v.v), vec(v.normal)}; }

float distance(Vec p, int plane, int horizon) {
  switch (plane) {
    case 0: return p.z - kNear;
    case 1: return kFar - p.z;
    case 2: return (View::width / 2) * p.z + kFocal * p.x;
    case 3: return (View::width / 2) * p.z - kFocal * p.x;
    case 4: return horizon * p.z - kFocal * p.y;
    default: return (View::height - horizon) * p.z + kFocal * p.y;
  }
}

// Sutherland-Hodgman in camera space. Each plane adds at most one vertex.
// Avoid duplicating an endpoint if an edge lands exactly on a clip plane.
int clip(const ClipVertex *in, int n, ClipVertex *out, int plane, int horizon) {
  int count = 0;
  auto a = in[n-1];
  float da = distance(a.p, plane, horizon);
  for (int i = 0; i < n; ++i) {
    const auto &b = in[i];
    const float db = distance(b.p, plane, horizon);
    if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
      const float t = da / (da - db);
      if (count == 9) return 0;
      out[count++] = {a.p + (b.p - a.p)*t, a.u + (b.u - a.u)*t, a.v + (b.v - a.v)*t,
                      a.normal + (b.normal - a.normal)*t};
    }
    if (db >= 0) {
      if (count == 9) return 0;
      out[count++] = b;
    }
    a = b;
    da = db;
  }
  return count;
}

void project(const ClipVertex &v, int horizon, Renderer::RenderVertex &out) {
  const float inv = 1.f / (v.p.z < kNear ? kNear : v.p.z);
  // Reciprocal depth interpolates linearly on screen. Inside the frustum
  // area <= 160 * 120 and area * max depth fits a signed 32-bit product.
  const auto screen = [](float x, int limit) { return x < 0.f ? 0 : x > limit ? limit : int(x + .5f); };
  out.position = {screen(View::width / 2 + v.p.x*kFocal*inv, View::width),
                  screen(horizon - v.p.y*kFocal*inv, View::height),
                  int(65535.f - (65535*kNear)*inv)};
  out.uv = {int(v.u), int(v.v)};
}

ClipVertex instanceVertex(const Instance &i, unsigned index) {
  auto v = vertex(i.mesh->vertices[index]);
  if (i.morphTarget && i.morphWeight) {
    const auto to = vertex(i.morphTarget[index]);
    const float t = i.morphWeight / 255.f;
    v.p = v.p + (to.p - v.p)*t;
    v.normal = v.normal + (to.normal - v.normal)*t;
  }
  return v;
}

bool valid(const Texture &t) {
  return (!t.colorKey || t.filter == Filter::Nearest) && t.pixels && t.width && t.height && t.width <= 1024 && t.height <= 1024 &&
         uint32_t(t.width)*t.height <= t.count;
}

bool valid(const Instance &i) {
  const auto *m = i.mesh;
  return m && m->vertices && m->faces && m->materials &&
         (!i.morphTarget || i.morphCount == m->vertexCount);
}
bool valid(const Face &f, const Mesh &m) {
  return f.a < m.vertexCount && f.b < m.vertexCount && f.c < m.vertexCount &&
         f.material < m.materialCount;
}
const Material &surface(const Instance &i, const Face &f) {
  return i.materialOverride ? *i.materialOverride : i.mesh->materials[f.material];
}
bool blends(const Material &mat) {
  return mat.alpha < 255 || mat.blend == Blend::Additive;
}

struct WorldTransform {
  Basis basis;
  Vec origin;
  explicit WorldTransform(const Pose &p) : basis(p), origin(vec(p.position)) {}
  Vec point(Vec p) const { return basis.rotate(p) + origin; }
  ClipVertex world(const Instance &i, unsigned index) const {
    auto v = instanceVertex(i,index);
    v.p = point(v.p);
    v.normal = basis.rotate(v.normal);
    return v;
  }
};
ClipVertex fromWorld(ClipVertex v, const WorldTransform &camera) {
  v.p = camera.basis.inverse(v.p - camera.origin);
  v.normal = camera.basis.inverse(v.normal);
  return v;
}

// Heap sort without an allocation or recursive stack frames. The original
// keys make the comparison total and preserve submission order on ties.
bool earlier(TranslucentFace a, TranslucentFace b) {
  if (a.z != b.z) return a.z > b.z;
  if (a.instance != b.instance) return a.instance < b.instance;
  return a.face < b.face;
}
void down(TranslucentFace *a, unsigned count, unsigned i) {
  for (;;) {
    unsigned child = i*2+1;
    if (child >= count) return;
    if (child+1 < count && earlier(a[child],a[child+1])) ++child;
    if (!earlier(a[i],a[child])) return;
    const auto temp = a[i]; a[i] = a[child]; a[child] = temp;
    i = child;
  }
}
void order(TranslucentFace *faces, unsigned count) {
  for (unsigned i = count/2; i; --i) down(faces,count,i-1);
  while (count > 1) {
    --count;
    const auto temp = faces[0]; faces[0] = faces[count]; faces[count] = temp;
    down(faces,count,0);
  }
}

// A rigid transform uses basis columns followed by translation.
Vec column(const float *m, int i) { return {m[i],m[i+1],m[i+2]}; }
Vec rotate(const float *m, Vec v) {
  return column(m,0)*v.x + column(m,3)*v.y + column(m,6)*v.z;
}
Vec unrotate(const float *m, Vec v) {
  return {column(m,0).dot(v),column(m,3).dot(v),column(m,6).dot(v)};
}
void put(float *out, int offset, Vec v) {
  out[offset] = v.x; out[offset+1] = v.y; out[offset+2] = v.z;
}
void rigid(float *out, const WorldTransform &local, const float *parent) {
  for (int i = 0; i < 3; ++i) {
    const Vec r = i == 0 ? local.basis.right : i == 1 ? local.basis.up : local.basis.forward;
    put(out,i*3,parent ? rotate(parent,r) : r);
  }
  put(out,9,parent ? rotate(parent,local.origin)+column(parent,9) : local.origin);
}
int16_t quantize(float v) {
  if (v <= -32768.f) return -32768;
  if (v >= 32767.f) return 32767;
  return int16_t(v < 0.f ? v-.5f : v+.5f);
}

struct LightVolume {
  Vec x, y, z, center;
  float pixelScale, depthScale;
  int resolution;
  Vec project(Vec point) const {
    const auto p = point - center;
    const float h = resolution * .5f;
    return {x.dot(p)*pixelScale + h, y.dot(p)*pixelScale + h, z.dot(p)*depthScale + 32767.f};
  }
};

float edge(Vec a, Vec b, float x, float y) {
  return (b.x-a.x)*(y-a.y) - (b.y-a.y)*(x-a.x);
}
int mapBound(float x, int length) {
  return x < 0.f ? 0 : x >= length ? length-1 : int(x);
}
void castTriangle(uint16_t *depth, int n, Vec a, Vec b, Vec c) {
  const float area = edge(a,b,c.x,c.y);
  if (area > -.00001f && area < .00001f) return;
  auto minimum = [](float p,float q,float r) { return p < q ? (p < r ? p:r) : (q < r ? q:r); };
  auto maximum = [](float p,float q,float r) { return p > q ? (p > r ? p:r) : (q > r ? q:r); };
  const float left = minimum(a.x,b.x,c.x), right = maximum(a.x,b.x,c.x);
  const float top = minimum(a.y,b.y,c.y), bottom = maximum(a.y,b.y,c.y);
  if (right < 0.f || bottom < 0.f || left >= n || top >= n) return;
  const int leftPixel=mapBound(left,n), rightPixel=mapBound(right,n);
  const int topPixel=mapBound(top,n), bottomPixel=mapBound(bottom,n);
  const float inv = 1.f/area;
  for (int y = topPixel; y <= bottomPixel; ++y) {
    for (int x = leftPixel; x <= rightPixel; ++x) {
      const float u = edge(b,c,x+.5f,y+.5f)*inv, v = edge(c,a,x+.5f,y+.5f)*inv;
      const float w = 1.f-u-v;
      if (u < 0.f || v < 0.f || w < 0.f) continue;
      const float z = a.z*u+b.z*v+c.z*w;
      if (z >= 0.f && z < depth[y*n+x]) depth[y*n+x] = uint16_t(z);
    }
  }
}

uint16_t darken(uint16_t color, unsigned loss) {
  const auto scale = 255-loss;
  return uint16_t((((color>>11)*scale+127)/255)<<11 |
      ((((color>>5)&63)*scale+127)/255)<<5 | ((color&31)*scale+127)/255);
}

uint8_t indexFor(uint16_t c) {
  const uint8_t index = ((c >> 8) & 0xe0) | ((c >> 6) & 0x1c) | ((c >> 3) & 3);
  // ArcSprite always treats 255 as transparent. Keep white opaque.
  return index == 255 ? 254 : index;
}
}  // namespace

struct View::State {
  Renderer::Camera camera;
  uint16_t *color, *depth;
  Renderer::Rasterizer raster;
  State(uint16_t *c, uint16_t *d)
      : color(c), depth(d), raster(c, width, height, d, &camera) {}

  bool draw(ClipVertex a, ClipVertex b, ClipVertex c, int horizon,
            const Material &mat, const Light &light, Vector3 direction) {
    const auto *tex = mat.texture;
    if (tex && !valid(*tex)) return false;
    if (!mat.alpha) return true;
    const auto flatNormal = (b.p-a.p).cross(c.p-a.p);
    const auto mode = mat.shading == Shading::Legacy
        ? (mat.lit ? Shading::Flat : Shading::Unlit) : mat.shading;
    const bool lit = mat.blend != Blend::Additive && mode != Shading::Unlit;
    const bool smooth = lit && (mode == Shading::Phong || mode == Shading::Gouraud);
    if (smooth) {
      auto fallback = [&](ClipVertex &v) {
        const auto n = (v.normal.dot(v.normal) ? v.normal : flatNormal).unit();
        v.normal = {float(n.x),float(n.y),float(n.z)};
      };
      fallback(a); fallback(b); fallback(c);
    }
    ClipVertex poly[2][9];
    auto *in = poly[0], *out = poly[1];
    in[0] = a; in[1] = b; in[2] = c;
    int n = 3;
    for (int plane = 0; plane < 6; ++plane) {
      // No work for planes the original triangle lies entirely inside.
      if (distance(a.p, plane, horizon) >= 0 && distance(b.p, plane, horizon) >= 0 &&
          distance(c.p, plane, horizon) >= 0) continue;
      n = clip(in, n, out, plane, horizon);
      if (n < 3) return true;
      auto *temp = in; in = out; out = temp;
    }

    // Jet borrows and only reads the diffuse map; the public API accepts ROM.
    Renderer::Texture texture(tex ? tex->width : 0, tex ? tex->height : 0,
                              tex ? const_cast<uint16_t *>(tex->pixels) : nullptr,
                              tex && tex->colorKey, tex ? tex->key : 0, false,
                              tex && tex->address == Address::Clamp ? Renderer::CLAMP : Renderer::WRAP);
    texture.bilinear = tex && tex->filter == Filter::Bilinear;
    Renderer::Material material(mat.color, tex ? &texture : nullptr);
    using Mode = Renderer::ShadingMode;
    material.shadingMode = mat.blend == Blend::Additive ? Mode::ADDITIVE :
        mode == Shading::Gouraud ? Mode::GOURAUD : mode == Shading::Phong ? Mode::PHONG :
        lit ? Mode::FLAT : Mode::UNLIT;
    material.alpha = mat.alpha;
    material.perspectiveCorrect = mat.perspective;
    if (mode == Shading::Phong) {
      material.specular = mat.specular;
      material.specularExponent = mat.gloss;
    }
    Renderer::DirectionalLight sun(direction, {255,255,255}, light.intensity);
    Renderer::AmbientLight ambient({light.ambient, light.ambient, light.ambient});
    Renderer::RenderVertex v[3]{};
    const Vector3 normal = lit && !smooth ? flatNormal.unit() : Vector3{};
    auto emit = [&](int i, Renderer::RenderVertex &out) {
      project(in[i], horizon, out);
      out.normal = smooth ? in[i].normal.unit() : normal;
    };
    emit(0, v[0]);
    emit(1, v[1]);
    for (int i = 2; i < n; ++i) {
      emit(i, v[2]);
      const auto &p = v[0].position, &q = v[1].position, &r = v[2].position;
      const int area = (q.x - p.x)*(r.y - p.y) - (q.y - p.y)*(r.x - p.x);
      if (area && !(area > 0 ? mat.cull == Cull::Front : mat.cull == Cull::Back)) {
        raster.drawTriangle(v[0], v[area > 0 ? 1 : 2], v[area > 0 ? 2 : 1], &material,
                            lit ? &sun : nullptr, lit ? &ambient : nullptr,
                            false, false, mat.alpha < 255 || mat.blend == Blend::Additive, -int(mat.depthBias));
      }
      v[1] = v[2];
    }
    return true;
  }
};

bool View::begin() {
  if (state) return true;
  if (sys().display_class() != ARC_DISPLAY_COLOR || !(sys().caps()->flags & ARC_CAP_GAME_MEMORY))
    return false;
  if (sys().gfx_begin(ARC_GFX_COLOR256) != 0) return false;
  void *storage = sys().memory_alloc(sizeof(State), 0);
  if (!storage) return false;
  auto *color = static_cast<uint16_t *>(sys().memory_alloc(kPixels * sizeof(uint16_t), 1));
  auto *depth = color ? static_cast<uint16_t *>(sys().memory_alloc(kPixels * sizeof(uint16_t), 1)) : nullptr;
  if (!depth) {
    if (color) sys().memory_free(color);
    sys().memory_free(storage);
    return false;
  }
  state = new (storage) State(color, depth);
  uint16_t palette[256];
  for (int i = 0; i < 256; i++)
    palette[i] = uint16_t(((i >> 5) * 31 / 7 << 11) | (((i >> 2) & 7) * 9 << 5) | ((i & 3) * 31 / 3));
  palette[254] = 0xffff;
  sys().gfx_palette(0, 256, palette);
  clear(0);
  return true;
}

View::~View() {
  if (!state) return;
  auto *color = state->color, *depth = state->depth;
  state->~State();
  sys().memory_free(depth);
  sys().memory_free(color);
  sys().memory_free(state);
}

void View::clear(uint16_t rgb565) {
  if (!state) return;
  for (int i = 0; i < kPixels; i++) {
    state->color[i] = rgb565;
    state->depth[i] = 0xffff;
  }
}

uint16_t *View::pixels() { return state ? state->color : nullptr; }

uint16_t View::depthAt(int x, int y) const {
  if (!state || x < 0 || y < 0 || x >= width || y >= height) return 0;
  const auto encoded = state->depth[y*width+x];
  if (encoded == 65535) return 0;
  const int reciprocal = 65535 - encoded;
  const int z = (65535*kNear + reciprocal/2)/reciprocal;
  return uint16_t(z > kFar ? kFar : z);
}

void View::wireframe(bool enabled) {
  if (state) state->raster.wireframeMode = enabled;
}

void View::triangle(Point a, Point b, Point c, uint16_t rgb565) {
  if (state) state->draw(vertex({a}), vertex({b}), vertex({c}), horizon, {rgb565}, {}, {});
}

bool View::face(Vertex a, Vertex b, Vertex c, const Material &mat, const Light &light) {
  return state && state->draw(vertex(a), vertex(b), vertex(c), horizon, mat, light,
                              vec(light.direction).unit());
}

bool View::render(const Scene &scene, Pass pass) {
  if (!state || (scene.count && !scene.objects)) return false;
  if (pass == Pass::All) {
    const bool opaque = render(scene, Pass::Opaque);
    return render(scene, Pass::Translucent) && opaque;
  }
  const Basis camera(scene.camera);
  const auto direction = camera.inverse(vec(scene.light.direction)).unit();
  bool ok = true;
  for (unsigned i = 0; i < scene.count; ++i) {
    const auto &object = scene.objects[i];
    const auto *m = object.mesh;
    if (!valid(object)) {
      ok = false;
      continue;
    }
    const Basis model(object.pose);
    const Vec offset = vec(object.pose.position) - vec(scene.camera.position);
    auto transform = [&](unsigned index) {
      auto v = instanceVertex(object, index);
      v.p = camera.inverse(model.rotate(v.p) + offset);
      v.normal = camera.inverse(model.rotate(v.normal));
      return v;
    };
    for (unsigned j = 0; j < m->faceCount; ++j) {
      const auto &f = m->faces[j];
      if (!valid(f,*m)) {
        ok = false;
        continue;
      }
      const auto &mat = surface(object,f);
      if (blends(mat) != (pass == Pass::Translucent)) continue;
      if (!state->draw(transform(f.a), transform(f.b), transform(f.c), horizon,
                       mat, scene.light, direction)) ok = false;
    }
  }
  return ok;
}

bool skin(const Skeleton &skeleton, const Pose *localPoses, const Mesh &mesh,
          const BoneWeights *weights, uint16_t weightCount, const SkinWorkspace &work) {
  const unsigned n = skeleton.count;
  if (!n || n > 64 || !skeleton.bones || !weights || !mesh.vertices || !work.vertices ||
      !work.transforms || work.transformCount < n || work.vertexCount < mesh.vertexCount ||
      weightCount != mesh.vertexCount) return false;
  const auto dst = reinterpret_cast<uintptr_t>(work.vertices);
  const auto src = reinterpret_cast<uintptr_t>(mesh.vertices);
  if ((src < dst ? dst-src : src-dst) < mesh.vertexCount*sizeof(Vertex)) return false;
  // Validate hierarchy and all influences before any output is modified.
  for (unsigned i = 0; i < n; ++i) {
    const auto p = skeleton.bones[i].parent;
    if (p < -1 || p >= int(i)) return false;
  }
  for (unsigned i = 0; i < weightCount; ++i) {
    unsigned sum = 0;
    for (unsigned j = 0; j < 4; ++j) {
      const auto w = weights[i].weights[j];
      if (w && weights[i].joints[j] >= n) return false;
      sum += w;
    }
    if (sum != 255) return false;
  }
  if (!localPoses) {
    for (unsigned i = 0; i < mesh.vertexCount; ++i) work.vertices[i] = mesh.vertices[i];
    return true;
  }
  for (unsigned i = 0; i < n; ++i) {
    const auto &bone = skeleton.bones[i];
    const SkinTransform *parent = bone.parent == -1 ? nullptr : work.transforms + bone.parent;
    auto &m = work.transforms[i];
    rigid(m.inBind,WorldTransform(bone.bind),parent ? parent->inBind : nullptr);
    rigid(m.localToMesh,WorldTransform(localPoses[i]),parent ? parent->localToMesh : nullptr);
  }
  for (unsigned i = 0; i < mesh.vertexCount; ++i) {
    const auto base = mesh.vertices[i];
    const auto p = vec(base.position), normal = vec(base.normal);
    Vec skinned{}, normalOut{};
    for (unsigned j = 0; j < 4; ++j) {
      const auto w = weights[i].weights[j];
      if (!w) continue;
      const auto &m = work.transforms[weights[i].joints[j]];
      const float t = w/255.f;
      skinned = skinned + (rotate(m.localToMesh,unrotate(m.inBind,p-column(m.inBind,9))) +
                           column(m.localToMesh,9))*t;
      normalOut = normalOut + rotate(m.localToMesh,unrotate(m.inBind,normal))*t;
    }
    const auto v = normalOut.unit();
    work.vertices[i] = {{quantize(skinned.x),quantize(skinned.y),quantize(skinned.z)},base.u,base.v,
                        {int16_t(v.x),int16_t(v.y),int16_t(v.z)}};
  }
  return true;
}

bool View::translucent(const Scene &scene, const Translucency &sort) {
  if (!state || (scene.count && !scene.objects)) return false;
  const WorldTransform camera(scene.camera);
  unsigned count = 0;
  for (unsigned i = 0; i < scene.count; ++i) {
    const auto &obj = scene.objects[i];
    if (!valid(obj)) return false;
    const auto &m = *obj.mesh;
    const WorldTransform model(obj.pose);
    for (unsigned j = 0; j < m.faceCount; ++j) {
      const auto &f = m.faces[j];
      if (!valid(f,m)) return false;
      const auto &mat = surface(obj,f);
      if (!blends(mat) || !mat.alpha) continue;
      if (!sort.faces || count >= sort.capacity || (mat.texture && !valid(*mat.texture))) return false;
      const Vec center = (instanceVertex(obj,f.a).p + instanceVertex(obj,f.b).p +
                          instanceVertex(obj,f.c).p)*(1.f/3);
      sort.faces[count++] = {camera.basis.forward.dot(model.point(center)-camera.origin),
                             uint16_t(i),uint16_t(j)};
    }
  }
  order(sort.faces, count);
  const auto direction = camera.basis.inverse(vec(scene.light.direction)).unit();
  for (unsigned i = 0; i < count; ++i) {
    const auto &item = sort.faces[i];
    const auto &obj = scene.objects[item.instance];
    const auto &f = obj.mesh->faces[item.face];
    const WorldTransform model(obj.pose);
    auto transform = [&](unsigned index) { return fromWorld(model.world(obj,index),camera); };
    if (!state->draw(transform(f.a),transform(f.b),transform(f.c),horizon,
                     surface(obj,f),scene.light,direction)) return false;
  }
  return true;
}

bool View::shadow(const Scene &scene, const DirectionalShadow &map) {
  if (!state || (scene.count && !scene.objects)) return false;
  if (!map.strength) return true;
  const int n = map.resolution, cells = n*n;
  const Vec sun = vec(scene.light.direction);
  const float length = sun.dot(sun);
  if (n < 16 || n > 128 || map.count < unsigned(cells) || !map.depth ||
      !map.halfExtent || !map.halfDepth || !length) return false;
  const auto store = reinterpret_cast<uintptr_t>(map.depth);
  const auto overlaps = [&](const uint16_t *p) {
    const auto address = reinterpret_cast<uintptr_t>(p);
    return store < address ? address-store < cells*sizeof(uint16_t)
                           : store-address < kPixels*sizeof(uint16_t);
  };
  if (overlaps(state->color) || overlaps(state->depth)) return false;

  const Vec axis = sun*(-1.f/sqrtf(length));
  const Vec ref = (axis.y > .9f || axis.y < -.9f) ? Vec{1,0,0} : Vec{0,1,0};
  const Vec r = ref.cross(axis);
  const Vec x = r*(1.f/sqrtf(r.dot(r))), y = axis.cross(x);
  const float ds = 32767.f/map.halfDepth, ps = n*.5f/map.halfExtent;
  const LightVolume volume{x,y,axis,vec(map.center),ps,ds,n};
  for (int i = 0; i < cells; ++i) map.depth[i] = 0xffff;
  for (unsigned i = 0; i < scene.count; ++i) {
    const auto &obj = scene.objects[i];
    if (!obj.castsShadow) continue;
    if (!valid(obj)) return false;
    const auto &m = *obj.mesh;
    const WorldTransform model(obj.pose);
    for (unsigned j = 0; j < m.faceCount; ++j) {
      const auto &f = m.faces[j];
      if (!valid(f,m)) return false;
      const auto &mat = surface(obj,f);
      if (blends(mat) || (mat.texture && mat.texture->colorKey)) continue;
      auto projectCaster = [&](uint16_t index) {
        return volume.project(model.point(instanceVertex(obj,index).p));
      };
      castTriangle(map.depth,n,projectCaster(f.a),projectCaster(f.b),projectCaster(f.c));
    }
  }

  // Pull the camera-to-light transform out of the per-pixel loop. The
  // receiver is the already visible fragment in the opaque depth buffer.
  const WorldTransform camera(scene.camera);
  const Vec base = volume.project(camera.origin), forward = camera.basis.forward;
  const auto vector = [&](Vec v) { return Vec{x.dot(v)*ps,y.dot(v)*ps,axis.dot(v)*ds}; };
  const Vec dx = vector(camera.basis.right)*(1.f/kFocal);
  const Vec dy = vector(camera.basis.up)*(1.f/kFocal);
  const Vec dz = vector(forward);
  const float bias = map.bias*ds;
  for (int j = 0; j < height; ++j) {
    const Vec row = dz + dy*float(horizon-j) - dx*float(width/2);
    for (int i = 0; i < width; ++i) {
      const int pixel = j*width+i, reciprocal = 65535 - state->depth[pixel];
      if (!reciprocal) continue;
      const Vec p = base + (row+dx*float(i))*(float(65535*kNear)/reciprocal);
      if (p.x < 0.f || p.y < 0.f || p.x >= n || p.y >= n || p.z <= bias || p.z >= 65535.f) continue;
      const auto occluded = [&](int u, int v) -> unsigned {
        return u >= 0 && u < n && v >= 0 && v < n && map.depth[v*n+u] < p.z-bias;
      };
      unsigned loss;
      if (map.pcf) {
        const int u = int(p.x+.5f)-1, v = int(p.y+.5f)-1;
        loss = map.strength*(occluded(u,v)+occluded(u+1,v)+occluded(u,v+1)+occluded(u+1,v+1))/4;
      } else {
        loss = map.strength*occluded(int(p.x),int(p.y));
      }
      if (loss) state->color[pixel] = darken(state->color[pixel], loss);
    }
  }
  return true;
}

bool View::shadow(const Scene &scene, const ShadowPlane &plane, uint16_t color, uint8_t opacity) {
  if (!state || (scene.count && !scene.objects) || scene.light.direction.y <= 0 ||
      plane.minX >= plane.maxX || plane.minZ >= plane.maxZ) return false;
  Material matte{color};
  matte.alpha = opacity;
  // Screen rounding and depth interpolation can put a coplanar shadow
  // slightly behind the receiver. Keep the bias small and opt-in.
  matte.depthBias = -16;
  const Basis camera(scene.camera);
  const Vec eye = vec(scene.camera.position), sun = vec(scene.light.direction);
  bool ok = true;
  for (unsigned i = 0; i < scene.count; ++i) {
    const auto &object = scene.objects[i];
    const auto *mesh = object.mesh;
    if (!mesh || !mesh->vertices || !mesh->faces ||
        (object.morphTarget && object.morphCount != mesh->vertexCount)) {
      ok = false;
      continue;
    }
    const Basis model(object.pose);
    const Vec position = vec(object.pose.position);
    auto projectShadow = [&](unsigned index) {
      auto point = model.rotate(instanceVertex(object, index).p) + position;
      if (point.y > plane.y) point = point - sun * ((point.y - plane.y) / sun.y);
      point.y = plane.y;
      return point;
    };
    for (unsigned j = 0; j < mesh->faceCount; ++j) {
      const auto &f = mesh->faces[j];
      if (f.a >= mesh->vertexCount || f.b >= mesh->vertexCount || f.c >= mesh->vertexCount) {
        ok = false;
        continue;
      }
      Vec poly[2][7];
      auto *in = poly[0], *out = poly[1];
      in[0] = projectShadow(f.a);
      in[1] = projectShadow(f.b);
      in[2] = projectShadow(f.c);
      int n = 3;
      for (int edge = 0; edge < 4 && n >= 3; ++edge) {
        auto evaluate = [&](Vec p) {
          switch (edge) {
            case 0: return p.x - plane.minX;
            case 1: return plane.maxX - p.x;
            case 2: return p.z - plane.minZ;
            default: return plane.maxZ - p.z;
          }
        };
        Vec prev = in[n-1];
        float d = evaluate(prev);
        int count = 0;
        for (int k = 0; k < n; ++k) {
          const Vec cur = in[k];
          const float e = evaluate(cur);
          if ((d > 0 && e < 0) || (d < 0 && e > 0)) {
            if (count == 7) { count = 0; break; }
            out[count++] = prev + (cur - prev)*(d/(d-e));
          }
          if (e >= 0) {
            if (count == 7) { count = 0; break; }
            out[count++] = cur;
          }
          prev = cur;
          d = e;
        }
        n = count;
        auto *temp = in; in = out; out = temp;
      }
      for (int k = 0; k < n; ++k) in[k] = camera.inverse(in[k] - eye);
      for (int k = 2; k < n; ++k) {
        state->draw({in[0],0,0,{}}, {in[k-1],0,0,{}}, {in[k],0,0,{}}, horizon, matte, {}, {});
      }
    }
  }
  return ok;
}

void View::blit() const {
  if (!state) return;
  uint8_t indices[width];
  const ArcSprite row = {width, 1, 8, ARC_NO_COLOR, 1, indices};
  arc::camera(0, 0);
  sys().gfx_clip(0, 0, 0, 0);
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) indices[x] = indexFor(state->color[y * width + x]);
    arc::sprite(row, 0, 0, y);
  }
}
}  // namespace arc::jet
