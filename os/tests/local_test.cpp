#include "engine/local_session.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <vector>
#include "engine/service_ops.h"

using namespace arclet::local;
using Bytes = std::vector<uint8_t>;
std::deque<Bytes> inbox[6];
int current;
bool transmit(const void *p, int n) {
  assert(n <= 250);
  auto data = static_cast<const uint8_t *>(p);
  for (int i = 0; i < 6; ++i) if (i != current) inbox[i].emplace_back(data, data + n);
  return true;
}
int receive(void *p, int n) {
  auto &q = inbox[current];
  if (q.empty()) return -1;
  auto packet = q.front();
  q.pop_front();
  assert(int(packet.size()) <= n);
  memcpy(p, packet.data(), packet.size());
  return packet.size();
}

int main() {
  Session peers[6];
  ArcLocal info[6]{};
  uint32_t now = 0xffffff00u; // cross the millis wrap
  for (int i = 0; i < 6; ++i)
    peers[i].open({transmit, receive}, gameKey("race", i == 5 ? 2 : 1), 100+i, !i, now);
  auto step = [&](int i, int op = ARC_OP_LOCAL_POLL, uint32_t arg = 0) {
    current = i;
    return peers[i].step(op, arg, info[i], now);
  };
  step(0);
  step(5);
  assert(!info[5].rooms[0]);
  for (int i = 1; i <= 4; ++i) {
    step(i);
    assert(info[i].rooms[0] == 100);
    step(i, ARC_OP_LOCAL_JOIN, 100);
  }
  now += 310;
  step(0);
  assert(info[0].players == 15 && step(0, ARC_OP_LOCAL_START) < 0);
  step(4);
  assert(info[4].state == ARC_LOCAL_JOINING);
  for (int i = 1; i <= 3; ++i) {
    step(i);
    assert(info[i].slot == i);
    step(i, ARC_OP_LOCAL_READY, 1);
  }
  step(0);
  assert(info[0].ready == 15 && step(0, ARC_OP_LOCAL_START) == 0);
  inbox[1].clear(); // first start announcement is lost
  now += 301;
  step(0);
  for (int i = 1; i <= 3; ++i) {
    step(i);
    assert(info[i].state == ARC_LOCAL_PLAYING);
  }
  info[1].size = ARC_LOCAL_MAX + 1;
  assert(step(1, ARC_OP_LOCAL_SEND) < 0);
  info[1].size = ARC_LOCAL_MAX;
  info[1].data[0] = 3;
  assert(step(1, ARC_OP_LOCAL_SEND) == 0);
  Bytes old = inbox[0].back();
  info[1].data[0] = 4;
  assert(step(1, ARC_OP_LOCAL_SEND) == 0);
  inbox[0].push_back(old);
  inbox[0].push_back(old);
  step(0);
  assert(info[0].sender == 1 && info[0].size == ARC_LOCAL_MAX && info[0].data[0] == 3);
  step(0);
  assert(info[0].data[0] == 4);
  step(0);
  assert(!info[0].size);
  current = 1;
  peers[1].close();
  step(0);
  assert(info[0].players == 13);
  now += 3600;
  step(2);
  assert(info[2].state == ARC_LOCAL_LOST);
  step(4);
  assert(info[4].state == ARC_LOCAL_LOST);
  puts("ok   four players, incompatible protocol, full room, loss, replay, leave, timeout");
}
