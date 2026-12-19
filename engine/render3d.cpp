#include "engine/render3d.h"

#include "engine/api.h"

namespace arclet::engine {
namespace {
const ArcRender3d *g_driver = nullptr;
}  // namespace

const ArcDriverHost &render3dHost() {
  static const ArcDriverHost host = {sizeof(ArcDriverHost), ARC_R3D_VERSION, &engine::host()};
  return host;
}

bool render3dAttach(ArcDriverMain main) {
  render3dDetach();
  const ArcRender3d *t = main ? main(&render3dHost()) : nullptr;
  if (!t || t->size < sizeof(ArcRender3d) || t->version != ARC_R3D_VERSION || !t->close || !t->texture ||
      !t->mesh || !t->touch || !t->release || !t->begin || !t->draw || !t->face || !t->shadow || !t->effect ||
      !t->end || !t->pick)
    return false;
  g_driver = t;
  return true;
}

const ArcRender3d *render3d() { return g_driver; }

void render3dDetach() {
  const ArcRender3d *t = g_driver;
  g_driver = nullptr;
  if (t) t->close();
}

}  // namespace arclet::engine
