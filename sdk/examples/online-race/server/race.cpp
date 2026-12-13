#include <arclet/server.h>

// Accept at most one press per player per tick. Clients repeat an input
// number until the next snapshot acknowledges it.
static unsigned connected;
static unsigned char score[4], last[4], pressed[4], winner;
int arc_event(int event, int seat, int size) {
  if (event == ARC_JOIN) connected |= 1u << seat;
  if (event == ARC_LEAVE) connected &= ~(1u << seat);
  if ((connected & 1) && (connected & 14) && event == ARC_PACKET && size == 1 && !winner && !pressed[seat] &&
      packet[0] == last[seat] + 1) {
    last[seat] = packet[0];
    pressed[seat] = 1;
    if (++score[seat] == 20) winner = seat + 1;
  }
  if (event != ARC_TICK) return 0;
  for (int i = 0; i < 4; ++i) {
    pressed[i] = 0;
    packet[i] = score[i];
  }
  packet[4] = winner;
  return 5;
}
