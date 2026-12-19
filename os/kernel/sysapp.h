// System apps (os/system/system_app.h): modules of kind "system", such as the Store, that
// get the system's widgets and the privileged ArcSystemApi. Requests and snapshots cross
// to the kernel's main task through AppBridge.
#pragma once
#include <string>

#include "system/system_app.h"

namespace arclet::launcher {
class LauncherHost;
}

namespace arclet::sysapp {

// The kernel's host: only the main task calls it, from open(), service() and close().
void begin(launcher::LauncherHost &host);
// One task does everything (the simulator): the app's own reads serve its requests.
void begin(launcher::LauncherHost &host, bool one_task);

// Around a trusted system app's run. ArcSys::system_app() returns the API in between.
void open(uint32_t permissions);
// Where the app's presses come from, called in its task. Default: buttons_pressed().
void setTaps(uint32_t (*taps)());
void service();  // from the loop that supervises the app
void close();

void setJavaHost(const ArcJavaHost *host);
const ArcInterface *api();  // the engine's system interface hook: nullptr unless an app is open

// The game the app asked to start after it returns ("Play"); "" = none. Clears it.
std::string takeLaunch();

}  // namespace arclet::sysapp
