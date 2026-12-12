// System apps (engine/include/arclet/system_app.h): modules of kind "system", such as
// the Store, that get the launcher's widgets and the privileged ArcSystemApi.
#pragma once
#include <string>

#include <arclet/system_app.h>


namespace arclet::launcher {
class LauncherHost;
}

namespace arclet::sysapp {

// The host the launcher uses: the apps' widgets and store calls go through it.
void begin(launcher::LauncherHost &host);


// While a trusted system app runs: SystemApi::system_app() returns the API.
void setActive(bool on);
void setJavaHost(const ArcJavaHost *host);
const void *api();  // the engine's system_app hook: nullptr unless active

// The game the app asked to start after it returns ("Play"); "" = none. Clears it.
std::string takeLaunch();

}  // namespace arclet::sysapp
