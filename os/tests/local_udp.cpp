#include <arclet/local.h>
#include <chrono>
#include <thread>
#include <cstdio>
#include "engine/service_ops.h"

int32_t simLocal(int32_t, uint32_t, ArcLocal *);
int main(int argc, char **) {
  const bool host = argc > 1;
  ArcLocal room{};
  if (simLocal(host ? ARC_OP_LOCAL_HOST : ARC_OP_LOCAL_SCAN, 1, &room)) return 1;
  int replies = 0;
  for (int tick = 0; tick < 600; ++tick) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    simLocal(ARC_OP_LOCAL_POLL, 0, &room);
    if (room.state == ARC_LOCAL_SEARCH && room.rooms[0])
      simLocal(ARC_OP_LOCAL_JOIN, room.rooms[0], &room);
    else if (room.state == ARC_LOCAL_LOBBY) {
      if (!host && !(room.ready & 2)) simLocal(ARC_OP_LOCAL_READY, 1, &room);
      if (host && room.ready == 3) simLocal(ARC_OP_LOCAL_START, 0, &room);
    } else if (room.state == ARC_LOCAL_PLAYING) {
      if (room.size == 1 && room.data[0] == (host ? 2 : 1)) {
        if (host) return 0;
        ++replies;
      }
      if (!host && !replies) continue;
      room.size = 1;
      room.data[0] = host ? 1 : 2;
      if (simLocal(ARC_OP_LOCAL_SEND, 0, &room)) return 2;
      if (!host) return 0;
    }
  }
  fprintf(stderr, "UDP timeout in state %u\n", room.state);
  return 3;
}
