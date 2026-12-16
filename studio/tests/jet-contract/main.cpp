#include <arclet/arclet.h>
#include <arclet/jet.h>
#include <initializer_list>

using namespace arc::jet;

#define CHECK(test) do { if (!(test)) { sys->log("failed: " #test); return -1; } } while (0)

extern "C" int game_main(const SystemApi *sys) {
  View view;
  CHECK(!view.pixels() && !view.render({}));
  CHECK(view.begin() && view.begin());
  ArcMemoryStats before{}, after{};
  sys->memory_stats(&before);
  auto pixel = [&](int x, int y) { return view.pixels()[y * View::width + x]; };
  constexpr uint16_t red = 0xf800, blue = 0x001f;

  // Occlusion in both submission orders, opposite windings, reset.
  auto near = [&] { view.triangle({-20,-20,64}, {20,-20,64}, {0,20,64}, red); };
  auto far = [&] { view.triangle({-20,-20,96}, {0,20,96}, {20,-20,96}, blue); };
  near(); far();
  CHECK(pixel(80,60) == red && view.depthAt(80,60) == 64);
  view.clear(0); far();
  CHECK(pixel(80,60) == blue);
  near();
  CHECK(pixel(80,60) == red);

  // Near-plane crossings must be clipped, not dropped. Exercise all six planes.
  view.clear(0);
  view.triangle({-20,-20,96}, {20,-20,96}, {0,20,-8}, red);
  CHECK(pixel(80,60) == red);
  view.clear(0);
  view.triangle({-30000,-30000,96}, {30000,-30000,96}, {0,30000,5000}, blue);
  CHECK(pixel(80,60) == blue && pixel(3,117) == blue && pixel(157,3) == blue);
  view.triangle({0,0,1}, {5,-5,1}, {-5,-5,1}, red);
  CHECK(pixel(80,61) == blue);

  // Two distinct texture samples and malformed-buffer rejection.
  constexpr uint16_t pixels[] = {red, blue};
  Texture tex{pixels, 2, 1, 2};
  constexpr Vertex verts[] = {{{-20,-20,0},0,0}, {{0,20,0},512,0}, {{20,-20,0},1024,0}};
  Face indices[] = {{0,1,2}};
  Material mat{0, &tex};
  Mesh mesh{verts, 3, indices, 1, &mat, 1};
  Instance item{&mesh, {{15,0,96}}};
  Scene scene{&item, 1};
  scene.camera.position.x = 15;
  view.clear(0);
  CHECK(view.render(scene));
  CHECK(pixel(70,70) == red && pixel(90,70) == blue);
  tex.count = 1;
  CHECK(!view.render(scene));
  tex.count = 2;
  indices[0].a = 3;
  CHECK(!view.render(scene));
  indices[0].a = 0;
  indices[0].material = 1;
  CHECK(!view.render(scene));
  indices[0].material = 0;

  // Matching object/camera yaw keeps the triangle centered. Its normal now
  // points towards -X. Only the ambient component survives back lighting.
  view.clear(0);
  item.pose = {{111,0,0},90};
  scene.camera.yaw = 90;
  mat.lit = true;
  scene.light = {{-1,0,0},255,32};
  CHECK(view.render(scene));
  const uint16_t bright = pixel(70,70);
  CHECK(bright == red);
  scene.light.direction.x = 1;
  view.clear(0);
  CHECK(view.render(scene));
  CHECK(pixel(70,70) > 0 && pixel(70,70) < bright);
  mat.texture = nullptr;
  mat.color = red;
  view.clear(0);
  CHECK(view.render(scene));
  CHECK(pixel(80,60) > 0 && pixel(80,60) < bright);
  // Vertex B is three times as far away; U=~0.37 at this pixel instead
  // of affine U=~0.64. RGB565 sample changes at 0.5 exactly.
  const Vertex a{{-24,-16,48},0,0}, b{{72,-48,144},1024,0}, c{{-24,16,48},0,0};
  Material tilted{0,&tex};
  view.clear(0);
  CHECK(view.face(a,b,c,tilted) && pixel(93,88) == red);
  tilted.perspective = false;
  view.clear(0);
  CHECK(view.face(a,b,c,tilted) && pixel(93,88) == blue);
  tex.filter = Filter::Bilinear;
  view.clear(0);
  CHECK(view.face({a.position,512}, {b.position,512}, {c.position,512}, tilted));
  CHECK(pixel(93,88) != red && pixel(93,88) != blue && pixel(93,88) != 0);

  // The clipped normal and model view transforms must survive both
  // smooth shading modes; only one normal points directly at the light.
  Vertex s0{{-20,-20,96},0,0,{0,0,-1}}, s1{{0,20,96},0,0,{1,0,0}},
         s2{{20,-20,96},0,0,{0,0,1}};
  Material diffuse{0xffff};
  const Light light{{0,0,-1},255,20};
  for (auto mode : {Shading::Gouraud, Shading::Phong}) {
    diffuse.shading = mode;
    view.clear(0);
    CHECK(view.face(s0,s1,s2,diffuse,light));
    CHECK(pixel(66,77) > pixel(94,77) && pixel(94,77) != 0);
  }
  diffuse.cull = Cull::Front;
  view.clear(0);
  CHECK(view.face(s0,s1,s2,diffuse,light) && pixel(80,60) == 0);
  diffuse.cull = Cull::Back;
  CHECK(view.face(s0,s1,s2,diffuse,light) && pixel(80,60) != 0);

  // Transparent faces neither hide geometry drawn later, nor draw
  // through an earlier opaque surface. Additive brightens instead of lerping.
  Material glass{red};
  glass.alpha = 128;
  view.clear(blue);
  CHECK(view.face(s0,s1,s2,glass));
  const uint16_t blended = pixel(80,60);
  CHECK(blended != red && blended != blue && blended != 0);
  glass.blend = Blend::Additive;
  view.clear(blue);
  CHECK(view.face(s0,s1,s2,glass) && (pixel(80,60) & 31) == 31);
  glass.blend = Blend::Alpha;
  view.clear(blue);
  CHECK(view.face({{-20,-20,48}},{{0,20,48}},{{20,-20,48}},glass));
  far();
  CHECK(pixel(80,60) == blue);
  near();
  CHECK(view.face(s0,s1,s2,glass) && pixel(80,60) == red);

  // Chroma-key texels leave both color and depth untouched.
  tex.filter = Filter::Nearest;
  tex.colorKey = true;
  tex.key = red;
  view.clear(0);
  CHECK(view.face({{-20,-20,48}}, {{0,20,48}}, {{20,-20,48}}, {0,&tex}));
  far();
  CHECK(pixel(80,60) == blue);
  tex.colorKey = false;

  // Opaque-pass selection, object-local keyframes, and one morph target.
  const Keyframe keys[] = {{0,{{0,0,96},350}}, {10,{{20,0,96},10}}};
  CHECK(samplePose(keys,2,15,Playback::Loop,item.pose));
  CHECK(item.pose.yaw % 360 == 0 && item.pose.position.x == 10);
  CHECK(samplePose(keys,2,100,Playback::Once,item.pose) && item.pose.yaw == 10);
  CHECK(!samplePose(keys+1,1,0,Playback::Once,item.pose));
  constexpr Vertex morphed[] = {{{-10,-20,0}},{{10,20,0}},{{30,-20,0}}};
  item.pose = {{0,0,96}};
  item.morphTarget = morphed;
  item.morphWeight = 255;
  item.morphCount = 3;
  scene.camera = {};
  item.materialOverride = &glass;
  view.clear(blue);
  CHECK(view.render(scene, Pass::Opaque) && pixel(102,76) == blue);
  CHECK(view.render(scene, Pass::Translucent) && pixel(102,76) != blue);
  item.morphCount = 2;
  CHECK(!view.render(scene));
  item.morphTarget = nullptr;

  // Project a caster onto y=-30; the rectangular receiver constrains it.
  constexpr Vertex casterVertices[] = {{{-12,9,90}},{{0,4,114}},{{12,9,90}}};
  const Mesh caster{casterVertices,3,indices,1,&mat,1};
  const Instance casters[] = {{&caster}};
  const Scene shadows{casters,1,{},{{0,1,0}}};
  view.clear(0);
  view.quad({-40,-30,65},{-40,-30,140},{40,-30,140},{40,-30,65},0xffff);
  CHECK(view.shadow(shadows,{-30,-3,25,65,140},0x4208,255));
  CHECK(pixel(80,90) == 0x4208 && pixel(73,90) == 0xffff);

  // Effects must stay inside the color buffer. Full-frame scratch is
  // explicit, non-aliasing; motion initializes history without a flash.
  CHECK(!view.effect(Effect::Bloom));
  EffectBuffer alias{view.pixels(),View::width*View::height};
  CHECK(!view.effect(Effect::Motion,128,&alias));
  constexpr uint32_t size = View::width*View::height;
  auto *buffer = static_cast<uint16_t *>(sys->memory_alloc(size*sizeof(uint16_t),1));
  CHECK(buffer);
  EffectBuffer work{buffer,size};
  view.clear(red);
  CHECK(view.effect(Effect::Scanlines,128) && pixel(0,0) == red && pixel(0,1) != red);
  CHECK(view.effect(Effect::Cel,128) && pixel(0,0) != red);
  view.clear(0);
  view.pixels()[0] = red;
  CHECK(view.effect(Effect::Pixelate,128) && pixel(1,1) == red);
  view.clear(0);
  view.pixels()[6] = 0xffff;
  CHECK(view.effect(Effect::Chromatic,64,&work) && pixel(4,0) == blue && pixel(8,0) == red);
  view.clear(0);
  view.pixels()[View::width+10] = 0xffff;
  CHECK(view.effect(Effect::Bloom,255,&work) && pixel(10,2) != 0);
  view.clear(0);
  view.pixels()[View::width+10] = 0xffff;
  CHECK(view.effect(Effect::Antialias,255,&work) && pixel(10,2) != 0);
  view.clear(red);
  CHECK(view.effect(Effect::Motion,128,&work) && work.hasHistory && pixel(0,0) == red);
  view.clear(blue);
  CHECK(view.effect(Effect::Motion,128,&work));
  CHECK((pixel(0,0) >> 11) == 16 && (pixel(0,0) & 31) == 15);
  view.clear(0);
  view.wireframe(true);
  near();
  CHECK(pixel(80,60) == 0 && view.depthAt(80,60) == 0);
  CHECK(pixel(80,30) == red);
  view.wireframe(false);
  sys->memory_free(buffer);
  // Sort faces across meshes, with submission order as the explicit tie key.
  constexpr Vertex shared[] = {{{-30,-26,0}},{{0,26,0}},{{30,-26,0}}};
  constexpr Face ids[] = {{0,1,2}};
  Material redPane{red}, bluePane{blue};
  redPane.alpha = bluePane.alpha = 128;
  const Mesh shape{shared,3,ids,1,&redPane,1};
  Instance panes[] = {{&shape,{{0,0,88}},&redPane}, {&shape,{{0,0,100}},&bluePane}};
  const Scene sorted{panes,2};
  TranslucentFace refs[2];
  view.clear(0);
  CHECK(!view.translucent(sorted,{refs,1}) && pixel(80,60) == 0);
  CHECK(view.translucent(sorted,{refs,2}) && refs[0].instance == 1 && refs[1].instance == 0);
  const uint16_t sortedColor = pixel(80,60);
  CHECK((sortedColor>>11) > (sortedColor&31));
  view.clear(0);
  panes[0].pose.position.z = 100;
  CHECK(view.translucent(sorted,{refs,2}) && refs[0].instance == 0 && refs[1].instance == 1);
  CHECK((pixel(80,60)&31) > (pixel(80,60)>>11) && view.depthAt(80,60) == 0);
  view.clear(0);
  panes[1].materialOverride = nullptr;
  redPane.alpha = 255;
  CHECK(view.translucent(sorted,{}));

  // Skinning combines independent influences through a parent hierarchy.
  constexpr Vertex bindVertices[] = {
    {{20,0,0},312,512,{1024,0,0}}, {{20,0,0},0,0,{1024,0,0}},
    {{15,0,0},0,0,{0,0,1024}}
  };
  constexpr Bone bones[] = {{-1,{}},{0,{{10,0,0}}},{1,{{5,0,0}}}};
  const Mesh skinMesh{bindVertices,3,ids,1,&redPane,1};
  const Pose locals[] = {{{4,0,0}},{{10,0,0},0,0,90},{{5,0,0}}};
  BoneWeights weights[] = {{{0,1},{128,127}},{{1},{255}},{{2},{255}}};
  SkinTransform matrices[3];
  Vertex skinned[3];
  CHECK(!skin({bones,3},locals,skinMesh,weights,3,{matrices,2,skinned,3}));
  CHECK(skin({bones,3},nullptr,skinMesh,weights,3,{matrices,3,skinned,3}));
  CHECK(skinned[0].position.x == 20 && skinned[0].position.y == 0);
  CHECK(skin({bones,3},locals,skinMesh,weights,3,{matrices,3,skinned,3}));
  CHECK(skinned[0].position.x == 19 && skinned[0].position.y == 5 &&
        skinned[0].u == 312 && skinned[0].v == 512 && skinned[0].normal.x > skinned[0].normal.y);
  CHECK(skinned[1].position.x == 14 && skinned[1].position.y == 10 && skinned[1].normal.y == 1024);
  CHECK(skinned[2].position.x == 14 && skinned[2].position.y == 5 && skinned[2].normal.z == 1024);
  CHECK(!skin({bones,3},locals,skinMesh,weights,2,{matrices,3,skinned,3}));
  weights[0].joints[1] = 9;
  CHECK(!skin({bones,3},locals,skinMesh,weights,3,{matrices,3,skinned,3}));
  weights[0].joints[1] = 1;
  weights[0].weights[0] = 1;
  CHECK(!skin({bones,3},locals,skinMesh,weights,3,{matrices,3,skinned,3}));

  // Directional depth-map shadows hit vertical geometry too. The caster
  // is deliberately absent from the color pass and still affects the map.
  view.clear(0);
  auto receiver = [&] {
    view.quad({-45,-35,120},{45,-35,120},{45,35,120},{-45,35,120},0xffff);
  };
  receiver();
  Instance occluder{&shape,{{0,0,80}},&redPane};
  Scene volume{&occluder,1,{},{{0,0,-1},255,20}};
  uint16_t depthMap[16*16];
  DirectionalShadow shadowMap{depthMap,16*16,16,{0,0,100},64,100,2,160};
  CHECK(view.shadow(volume,shadowMap));
  CHECK(pixel(80,60) > 0 && pixel(80,60) < 0xffff && pixel(110,75) == 0xffff);
  CHECK(view.depthAt(80,60) == 120);
  view.clear(0);
  receiver();
  view.triangle({-12,-12,64},{12,-12,64},{0,14,64},blue);
  shadowMap.pcf = true;
  CHECK(view.shadow(volume,shadowMap) && pixel(80,60) == blue);
  view.clear(0);
  receiver();
  occluder.castsShadow = false;
  CHECK(view.shadow(volume,shadowMap) && pixel(80,60) == 0xffff);
  occluder.castsShadow = true;
  shadowMap.depth = view.pixels();
  CHECK(!view.shadow(volume,shadowMap) && pixel(80,60) == 0xffff);
  sys->memory_stats(&after);
  CHECK(before.internal.used == after.internal.used && before.external.used == after.external.used);
  sys->log("Jet contract passed");
  return 0;
}
