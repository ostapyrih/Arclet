#include "kernel/legacy_service_ops.h"
#include <cstdio>

using arclet::retiredDataOp;
static_assert(ARC_DATA_READ == 8 && ARC_DATA_WRITE == 9 && ARC_DATA_DELETE == 10 && ARC_DATA_LIST == 11);
static_assert(ARC_GAME_RPC == 12);  // never reinterpret retired slots as game RPC or Cloud Data
static_assert(retiredDataOp(ARC_DATA_READ) && retiredDataOp(ARC_DATA_WRITE));
static_assert(retiredDataOp(ARC_DATA_DELETE) && retiredDataOp(ARC_DATA_LIST));
static_assert(!retiredDataOp(0) && !retiredDataOp(ARC_SESSION_LEAVE) && !retiredDataOp(ARC_GAME_RPC));
static_assert(!retiredDataOp(ARC_ROOM_CURRENT) && !retiredDataOp(ARC_WORLD_JOIN));

int main() {
  puts("ok   legacy data ops 8-11 reserved and unavailable; RPC 12 and session/room/world ops remain unchanged");
}
