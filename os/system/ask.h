// Questions to Arclet Network from a system app's screens (ArcSystemApi::id_request).
#pragma once
#include "system/ui.h"

namespace arc::ui {

// Asks, shows "Connecting..." and waits. False: the answer was no and the player has been
// told why, or HOME. Only a refused sign-in with a code (409) is left to the app. The answer and its items stay readable until the next call.
bool ask(const ArcIdRequest &request, ArcIdAnswer &answer);

// For apps that are nothing without an account: offers Arclet ID when the player is not
// signed in. Needs the "launch" permission; false = return from game_main.
bool signedIn(const char *title);

}  // namespace arc::ui
