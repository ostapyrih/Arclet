#include <arclet/arclet.h>
#include <arclet/jet.h>
#include "crystal.h"

using namespace arc::jet;

namespace {
constexpr uint16_t grid[] = {0x1b2c, 0x1b2c, 0x1b2c, 0x0a28,
                             0x1b2c, 0x2250, 0x2250, 0x0a28,
                             0x1b2c, 0x2250, 0x2250, 0x0a28,
                             0x0a28, 0x0a28, 0x0a28, 0x0a28};
constexpr Texture tiles{grid, 4, 4, 16};
constexpr Vertex floorVerts[] = {
    {{-135,-30,42},0,0}, {{-135,-30,330},0,8192},
    {{135,-30,330},8192,8192}, {{135,-30,42},8192,0}};
constexpr Face planeFaces[] = {{0,1,2}, {0,2,3}};
constexpr Material floorMaterial[] = {{0, &tiles}};
constexpr Mesh floorMesh{floorVerts,4,planeFaces,2,floorMaterial,1};
// A two-joint pennant: root pins the left edge, tip rotates the right.
constexpr Vertex flagBind[] = {
    {{0,-10,0},0,1024}, {{0,10,0},0,0},
    {{14,-10,0},512,1024}, {{14,10,0},512,0},
    {{30,-10,0},1024,1024}, {{30,10,0},1024,0}};
constexpr Face flagFaces[] = {{0,1,3},{0,3,2},{2,3,5,1},{2,5,4,1}};
constexpr Bone flagBones[] = {{-1,{}},{0,{{14,0,0}}}};
constexpr BoneWeights flagWeights[] = {
    {{0},{255}},{{0},{255}},{{0,1},{128,127}},{{0,1},{128,127}},{{1},{255}},{{1},{255}}};
constexpr Keyframe flutter[] = {
    {0,{{14,0,0},-35,-7,-12}}, {14,{{14,0,0},35,13,16}}, {28,{{14,0,0},-35,-7,-12}}};
constexpr Material pennant[] = {{0xfd10,nullptr,true}, {0xfc4d,nullptr,true}};
constexpr Mesh flagBase{flagBind,6,flagFaces,4,pennant,2};
constexpr Vertex panesVerts[] = {{{-10,-9,0}},{{-10,9,0}},{{10,9,0}},{{10,-9,0}}};
constexpr Vertex mastVerts[] = {{{-1,-30,0}},{{-1,24,0}},{{1,24,0}},{{1,-30,0}}};
constexpr Material mastPaint[] = {{0x6bb2}};
constexpr Mesh mast{mastVerts,4,planeFaces,2,mastPaint,1};
constexpr Material glass[] = {{0xf833,nullptr,false,Shading::Unlit,Blend::Alpha,Cull::None,120},
                              {0x1edf,nullptr,false,Shading::Unlit,Blend::Alpha,Cull::None,128}};
constexpr Mesh paneMesh{panesVerts,4,planeFaces,2,glass,2};
constexpr Keyframe turn[] = {
    {0, {{0,4,139},-25,-8}}, {28, {{-5,16,136},55,12}},
    {56, {{0,4,139},135,8}}, {84, {{5,16,142},215,-12}},
    {112, {{0,4,139},335,-8}}};
constexpr uint16_t sky[] = {
    0x084b,0x106d,0x10ae,0x18cf,0x1930,0x1a30,0x2253,0x3a55,0x4a95,0x4a96,0x3a55,0x224e};
}  // namespace

extern "C" int game_main(const SystemApi *sys) {
  if (sys->display_class() != ARC_DISPLAY_COLOR) {
    sys->log("Crystal Lab needs a color display");
    return 0;
  }
  View view(55);
  if (!view.begin()) {
    sys->log("Jet: no color canvas or insufficient game memory");
    return -1;
  }
  arc::frameRate(30);
  arc::font(ARC_FONT_SMALL);
  Material crystalMat = crystal::materials[0];
  crystalMat.specular = 75;
  crystalMat.gloss = 24;
  Texture paint = *crystalMat.texture;
  crystalMat.texture = &paint;
  Vertex flagOutput[6];
  SkinTransform flagMatrices[2];
  Mesh flagMesh = flagBase;
  flagMesh.vertices = flagOutput;
  Instance objects[] = {{&floorMesh}, {&crystal::mesh, {}, &crystalMat},
                        {&flagMesh, {{-67,14,126}}}, {&paneMesh,{{54,13,111},-18},&glass[0]},
                        {&paneMesh,{{66,16,130},28},&glass[1]}, {&mast,{{-67,0,126}}}};
  objects[0].castsShadow = false;  // floor receives, but does not cast
  Scene scene{objects, 6, {{0,12,0},0,-6}, {{-1,2,-2},230,80}};
  constexpr unsigned cells = 64*64;
  auto *shadowCells = static_cast<uint16_t *>(sys->memory_alloc(cells*sizeof(uint16_t),1));
  DirectionalShadow map{shadowCells,cells,64,{0,0,145},130,180,4,156,true};
  TranslucentFace sorter[4];
  bool filter = false, shadowMap = shadowCells != nullptr;
  unsigned tick = 0;
  while (arc::running()) {
    arc::nextFrame();
    if (arc::pressed(ARC_BTN_A)) filter = !filter;
    if (arc::pressed(ARC_BTN_B) && shadowCells) shadowMap = !shadowMap;
    paint.filter = filter ? Filter::Bilinear : Filter::Nearest;
    samplePose(turn, sizeof turn / sizeof *turn, tick, Playback::Loop, objects[1].pose);
    Pose waving[2]{};
    samplePose(flutter, sizeof flutter / sizeof *flutter, tick++, Playback::Loop, waving[1]);
    if (!skin({flagBones,2},waving,flagBase,flagWeights,6,{flagMatrices,2,flagOutput,6})) break;
    view.clear(0);
    for (int y = 0; y < View::height; ++y) {
      auto *row = view.pixels()+y*View::width;
      for (int x = 0; x < View::width; ++x) {
        const int dx = x-118, dy = y-32;
        row[x] = dx*dx+dy*dy < 121 ? 0xfeb7 : sky[y/10];
      }
    }
    view.render(scene, Pass::Opaque);
    if (shadowMap) view.shadow(scene, map);
    else if (!shadowCells) {
      const Scene casts{objects+1, 1, scene.camera, scene.light};
      view.shadow(casts, {-30,-135,135,42,330}, 0x090d, 255);
    }
    view.translucent(scene, {sorter,4});
    Material glow{0x459f};
    glow.alpha = 104;
    glow.blend = Blend::Additive;
    for (int i = 0; i < 4; ++i) {
      const auto x = int16_t((i & 1 ? -1 : 1)*(32 + i*6) + int(tick % 22));
      const auto y = int16_t(16 + (tick + i*13) % 35);
      const auto z = int16_t(108 + i*7);
      view.face({{x,y,z}}, {{int16_t(x+5),int16_t(y+9),z}},
                {{int16_t(x+9),y,z}}, glow);
    }
    view.blit();
    arc::fillRect(5, 5, 60, 12, 0);
    arc::text("CRYSTAL LAB", 8, 8, 254);
    arc::fillRect(5, 110, 150, 8, 0);
    arc::text(filter ? "A  BILINEAR" : "A  NEAREST", 9, 111, 254);
    arc::text(shadowMap ? "B  SHADOWS ON" : "B  SHADOWS OFF", 76, 111, 254);
    arc::endFrame();
  }
  if (shadowCells) sys->memory_free(shadowCells);
  sys->log("Crystal Lab exited cleanly");
  return 0;
}
