#include <arclet/world_server.h>
#include "../shared.h"

ARC_WORLD_SAVE(Board, board)
static arc::Players users;
static Scene scene;
static unsigned painted;
int arc_event(int kind, int seat, int size) {
  users.event(kind, seat, size);
  if (kind == ARC_JOIN) scene.cursor[seat] = {};
  Move move;
  if (kind == ARC_PACKET && users.command(seat, size, move)) {
    if (move.to.x >= 16 || move.to.y >= 8) return 0;
    scene.cursor[seat] = move.to;
    if (move.paint && !(painted & (1u<<seat))) {
      board.row[move.to.y] ^= 1u << move.to.x;
      painted |= 1u << seat;
    }
  }
  if (kind != ARC_TICK) return 0;
  painted = 0;
  scene.board = board;
  return users.snapshot(scene);
}
