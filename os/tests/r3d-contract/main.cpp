// The render3d contract as a game sees it: handles, frame order, errors, pick and memory.
// The game cannot read the frame; pixels are checked by frame hashes (run_r3d.py).
#include <arclet/arclet.h>
#include <arclet/r3d.h>
#include <initializer_list>

using namespace arc::r3d;

#define CHECK(test) do { if (!(test)) { sys->core->log("failed: " #test); return -1; } } while (0)

namespace {
// A square facing the camera (-Z), 2 * half wide, at z = 0 in mesh space.
constexpr Vertex kSquare[] = {
  {{-20, -20, 0}, 0, 0, {0, 0, -1024}}, {{20, -20, 0}, 1024, 0, {0, 0, -1024}},
  {{20, 20, 0}, 1024, 1024, {0, 0, -1024}}, {{-20, 20, 0}, 0, 1024, {0, 0, -1024}}};
constexpr Face kFaces[] = {{0, 2, 1, 0}, {0, 3, 2, 0}};
Material kRed[] = {{0xf800, ARC_SHADE_UNLIT}};
constexpr Face kBad[] = {{0, 1, 9, 0}};
}  // namespace

extern "C" int game_main(const ArcSys *sys) {
  ArcR3dInfo driver{};
  if (sys->r3d) sys->r3d->info(&driver);
  CHECK(available() && driver.version == ARC_R3D_VERSION);
  CHECK(hasEffect(ARC_FX3_BLOOM) && hasEffect(ARC_FX3_MOTION) && !hasEffect(15));
  CHECK(canvas());
  ArcMemoryStats start{}, steady{}, later{};
  sys->memory->stats(&start);

  // Resources: checked once, used by handle.
  const Mesh square{kSquare, kFaces, kRed, 4, 2, 1};
  const Mesh broken{kSquare, kBad, kRed, 4, 1, 1};
  static constexpr uint16_t texels[] = {0xf800, 0x001f};
  const Texture good{texels, 2, 1};
  Texture keyedBilinear{texels, 2, 1, ARC_TEX3_BILINEAR | ARC_TEX3_COLOR_KEY};
  CHECK(mesh(broken) == ARC_GFX_EINVAL && texture(keyedBilinear) == ARC_GFX_EINVAL);
  CHECK(sys->r3d->mesh(nullptr) == ARC_GFX_EINVAL);
  const int32_t sq = mesh(square), tex = texture(good);
  CHECK(sq > 0 && tex > 0 && sq != tex);

  // Frame order.
  Draw at;
  CHECK(sys->r3d->draw(sq, &at) == ARC_GFX_EINVAL && sys->r3d->end(0, 0) == ARC_GFX_EINVAL);
  CHECK(pick(80, 60) == 0);
  View view;
  CHECK(sys->r3d->begin(nullptr) == ARC_GFX_EINVAL);

  // Occlusion in both submission orders: pick answers with the nearer tag.
  for (int order = 0; order < 2; ++order) {
    CHECK(begin(view));
    const Pose nearPose{{0, 0, 64}}, farPose{{0, 0, 96}};
    if (order == 0) CHECK(draw(sq, nearPose, 1) && draw(sq, farPose, 2));
    else CHECK(draw(sq, farPose, 2) && draw(sq, nearPose, 1));
    CHECK(end());
    CHECK(pick(80, 60) == 1 && pick(2, 2) == 0 && pick(-1, 60) == 0 && pick(160, 60) == 0);
  }
  // The far square shows around the near one: 20 units at z 96 reach 20 px from the centre.
  CHECK(begin(view) && draw(sq, Pose{{30, 0, 64}}, 1) && draw(sq, Pose{{0, 0, 96}}, 2) && end());
  CHECK(pick(65, 60) == 2 && pick(110, 60) == 1);
  // An untagged opaque triangle in front hides a tagged mesh.
  CHECK(begin(view) && draw(sq, Pose{{0, 0, 96}}, 7));
  CHECK(triangle({-10, -10, 40}, {0, 10, 40}, {10, -10, 40}, 0x07e0));
  CHECK(end() && pick(80, 60) == 0 && pick(98, 45) == 7);
  // A rotated mesh: a quarter turn shows its edge, so nothing is picked at the centre.
  CHECK(begin(view) && draw(sq, Pose{{0, 0, 96}, 90}, 3) && end() && pick(80, 60) == 0);
  // end(x, y) moves the view on the canvas, and pick follows it.
  CHECK(begin(view) && draw(sq, Pose{{0, 0, 96}}, 4) && end(40, 30));
  CHECK(pick(120, 90) == 4 && pick(80, 60) == 0);

  // Shadows and effects are asked for by name.
  CHECK(begin(view) && draw(sq, Pose{{0, 0, 96}}, 1));
  Shadow bad;
  bad.kind = 9;
  CHECK(sys->r3d->shadow(&bad) == ARC_GFX_EINVAL);
  Shadow map;
  CHECK(shadow(map));
  Shadow plane;
  plane.kind = ARC_SHADOW3_PLANE;
  plane.plane_y = -30, plane.min_x = -40, plane.max_x = 40, plane.min_z = 60, plane.max_z = 140;
  CHECK(shadow(plane));
  CHECK(sys->r3d->effect(15, 128) == ARC_GFX_EUNSUPPORTED);
  for (int e : {ARC_FX3_CEL, ARC_FX3_CHROMATIC, ARC_FX3_ANTIALIAS, ARC_FX3_BLOOM, ARC_FX3_MOTION}) CHECK(effect(e, 128));
  CHECK(end() && pick(80, 60) == 1);
  sys->memory->stats(&steady);

  // Frames do not grow the heap.
  for (int i = 0; i < 8; ++i) {
    CHECK(begin(view) && draw(sq, Pose{{0, 0, 96}, int16_t(i * 20)}, 1) && shadow(map));
    CHECK(effect(ARC_FX3_MOTION, 64) && end());
  }
  sys->memory->stats(&later);
  CHECK(later.internal.used == steady.internal.used && later.external.used == steady.external.used);

  // A released handle is gone; its recorded draws too.
  release(sq);
  CHECK(pick(80, 60) == 0);
  CHECK(begin(view) && !draw(sq, Pose{{0, 0, 96}}, 1) && end());
  release(tex);
  CHECK(start.internal.used <= later.internal.used);
  sys->core->log("3D contract passed");
  return 0;
}
