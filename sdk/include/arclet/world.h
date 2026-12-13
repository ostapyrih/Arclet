#pragma once
#include <arclet/arclet.h>

namespace arc {
// Pair with Players::snapshot and Players::command in world_server.h.
template<class State, class Command> class World {
  static_assert(sizeof(State)<=194 && __is_trivially_copyable(State), "invalid state");
  static_assert(sizeof(Command)<=229 && __is_trivially_copyable(Command), "invalid command");
  ArcLocal link{};
  Command pending{};
  unsigned char seq = 0;
  bool waiting = false, synced = false;
  unsigned sent = 0;
 public:
  State state{};
  unsigned players = 0;
  int seat() const { return link.slot; }
  bool ready() const { return synced && link.state == ARC_LOCAL_PLAYING; }
  bool busy() const { return waiting; }
  bool lost() const { return link.state == ARC_LOCAL_LOST; }
  bool send(const Command &cmd) {
    if (!ready() || waiting) return false;
    pending = cmd;
    ++seq;
    waiting = true;
    sent = 0;
    return true;
  }
  // Returns true on a fresh snapshot. Call each frame, even when idle.
  bool poll(unsigned nowMs) {
    if (arc::match(link)<0) { synced=false; return false; }
    bool fresh = link.size == 36+sizeof(State) && link.sender == 255;
    if (fresh) {
      __builtin_memcpy(&players, link.data, 4);
      __builtin_memcpy(&state, link.data+36, sizeof(State));
      synced = true;
      if (link.data[4+seat()] == seq) waiting = false;
    }
    if (ready() && waiting && (!sent || nowMs-sent>=200)) {
      link.data[0] = seq;
      __builtin_memcpy(link.data+1, &pending, sizeof(Command));
      link.size = sizeof(Command)+1;
      if (!arc::match(link, ARC_MATCH_SEND)) sent=nowMs;
    }
    return fresh;
  }
};
}
