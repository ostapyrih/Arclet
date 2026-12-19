// Online API for games (spec 7.4): network state, time, HTTPS to the hosts a game
// listed, and storage for content it downloads. A game reaches the network only if
// its manifest has the net permission (ARC_PERMIT_NET) and the player allowed it on the first start.
#pragma once
#include <stdint.h>

#include <arclet/arc_format.h>

namespace arclet::online {

bool wantsNet(const ArcManifest &m);
bool allowed(const char *game_id);
void setAllowed(const char *game_id, bool on);

void beginGame(const ArcManifest &m);  // before game_main: whose rules apply
void endGame();
void eraseContent(const char *game_id);  // with the game

// ArcSys
int status();
uint32_t timeUnix();
int32_t httpGet(const char *url, void *buf, uint32_t size, int32_t *status);
int32_t contentSave(const char *name, const void *data, uint32_t size);
int32_t contentLoad(const char *name, uint32_t offset, void *buf, uint32_t size);
int32_t contentSize(const char *name);
int32_t contentErase(const char *name);

}  // namespace arclet::online
