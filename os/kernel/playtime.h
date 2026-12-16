#pragma once
#include "identity.h"

namespace arclet::playtime {
void begin(int slot, const std::string &game, uint32_t version);
void tick(uint32_t now, bool paused);
void finish();
void forget(int slot);
void prepare(int slot, identity::Request &q);
void complete(int slot, const identity::Reply &reply, const std::string &sent);
}
