// The render3d driver of the running game (PLAN 2.7, render3d.h): the kernel or
// the simulator loads a driver module and attaches its table here; SystemApi's
// r3d_* calls go to it. No driver: the calls answer ARC_GFX_EUNSUPPORTED.
#pragma once
#include <arclet/render3d.h>

namespace arclet::engine {

// What a driver gets from the engine when it starts (ArcDriverHost).
const ArcDriverHost &render3dHost();
// Starts the driver at `main` for the next game. False: it refused the host or
// returned a table this engine does not speak; nothing is attached then.
bool render3dAttach(ArcDriverMain main);
// The attached table, or NULL.
const ArcRender3d *render3d();
// The game exited: the driver frees what it holds and is detached.
void render3dDetach();

}  // namespace arclet::engine
