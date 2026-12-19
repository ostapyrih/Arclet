#pragma once
#include <arclet/local.h>
#include <string.h>
#include "engine/service_ops.h"

namespace arclet::local {
// Wire v1, little endian. One broadcast domain per game/protocol. No user identity.
struct Frame {
  uint32_t magic, game, room, sender;
  uint16_t seq;
  uint8_t kind, flags;
  uint8_t bytes[ARC_LOCAL_MAX];
};
constexpr int header = 20;
static_assert(__builtin_offsetof(Frame, bytes) == header && header + ARC_LOCAL_MAX == 250);

struct Transport {
  bool (*send)(const void *, int);
  int (*receive)(void *, int);
};

inline uint32_t gameKey(const char *id, uint32_t protocol) {
  uint32_t h = 2166136261u;
  while (*id) h = (h ^ uint8_t(*id++)) * 16777619u;
  return h ^ protocol;
}

class Session {
  enum { Beacon, Join, Data, Leave };
  static constexpr uint32_t magic = 0x01435241;
  Transport io{};
  uint32_t game = 0, me = 0, host = 0, last = 0;
  uint32_t ids[4]{}, seen[4]{}, rooms[4]{}, heard[4]{};
  uint16_t seq = 0, previous[4]{};
  bool received[4]{}, ready = false;
  uint8_t state = ARC_LOCAL_IDLE, slot = 0, mask = 0;
  bool owner() const { return host == me; }
  int find(uint32_t id) const {
    for (int i = 0; i < 4; ++i) if (ids[i] == id) return i;
    return -1;
  }
  uint8_t players() const {
    uint8_t bits = 0;
    for (int i = 0; i < 4; ++i) if (ids[i]) bits |= 1 << i;
    return bits;
  }
  bool emit(uint8_t kind, const void *data = nullptr, int n = 0) {
    Frame f{magic, game, host, me, ++seq, kind, uint8_t(owner() ?
        mask | (state == ARC_LOCAL_PLAYING ? 16 : 0) : ready), {}};
    if (n) memcpy(f.bytes, data, n);
    return io.send(&f, header + n);
  }
  void drop(int i) {
    ids[i] = 0;
    mask &= ~(1 << i);
    received[i] = false;
  }
  void read(uint32_t now, ArcLocal &out) {
    Frame f;
    for (int count = 0; count < 12; ++count) {
      int n = io.receive(&f, 250);
      if (n <= 0) return;
      if (n < header || n > 250 || f.magic != magic || f.game != game ||
          !f.room || !f.sender || f.sender == me) continue;
      n -= header;
      bool beacon = f.kind == Beacon && f.sender == f.room && n == sizeof ids;
      if (state == ARC_LOCAL_SEARCH) {
        if (!beacon || (f.flags & 16)) continue;
        int pos = -1;
        for (int i = 0; i < 4; ++i) {
          if (rooms[i] == f.room) { pos = i; break; }
          if (pos < 0 && !rooms[i]) pos = i;
        }
        if (pos >= 0) rooms[pos] = f.room, heard[pos] = now;
        continue;
      }
      if (f.room != host) continue;
      int i = find(f.sender);
      if (i < 0 && owner() && state == ARC_LOCAL_LOBBY && f.kind == Join && !n) {
        i = find(0);
        if (i >= 0) ids[i] = f.sender;
      }
      if (i < 0 || (received[i] && int16_t(f.seq - previous[i]) <= 0)) continue;
      if (f.kind == Leave && !n) {
        if (!i) { state = ARC_LOCAL_LOST; return; }
        if (owner()) drop(i);
        continue;
      }
      if (beacon && !owner()) {
        uint32_t roster[4];
        memcpy(roster, f.bytes, sizeof roster);
        if (roster[0] != host) continue;
        for (int j = 1; j < 4; ++j) {
          if (ids[j] != roster[j]) received[j] = false;
          ids[j] = roster[j];
        }
        int mine = find(me);
        if (mine < 0) {
          if (state != ARC_LOCAL_JOINING) { state = ARC_LOCAL_LOST; return; }
          continue;
        }
        slot = mine;
        mask = f.flags & 15;
        state = (f.flags & 16) ? ARC_LOCAL_PLAYING : ARC_LOCAL_LOBBY;
      } else if (owner() && f.kind == Join && !n) {
        if (f.flags & 1) mask |= 1 << i;
        else mask &= ~(1 << i);
      } else if (f.kind == Data && state == ARC_LOCAL_PLAYING && n) {
        out.sender = i;
        out.size = n;
        memcpy(out.data, f.bytes, n);
      } else continue;
      previous[i] = f.seq;
      received[i] = true;
      seen[i] = now;
      if (out.size) return;
    }
  }

 public:
  void open(Transport transport, uint32_t key, uint32_t nonce, bool create, uint32_t now) {
    *this = Session{};
    io = transport;
    game = key;
    me = nonce ? nonce : 1;
    state = create ? ARC_LOCAL_LOBBY : ARC_LOCAL_SEARCH;
    if (create) host = ids[0] = me, mask = 1;
    last = now - 300;
  }
  void close() {
    if (host && state != ARC_LOCAL_LOST) emit(Leave);
    *this = Session{};
  }
  int step(int op, uint32_t arg, ArcLocal &out, uint32_t now) {
    if (state == ARC_LOCAL_IDLE) return -1;
    if (op == ARC_OP_LOCAL_SEND)
      return state == ARC_LOCAL_PLAYING && out.size && out.size <= ARC_LOCAL_MAX &&
             emit(Data, out.data, out.size) ? 0 : -1;
    out.size = 0;
    if (op == ARC_OP_LOCAL_JOIN) {
      if (state != ARC_LOCAL_SEARCH || !arg || arg == me) return -1;
      host = ids[0] = arg;
      seen[0] = now;
      state = ARC_LOCAL_JOINING;
      last = now - 300;
    } else if (op == ARC_OP_LOCAL_READY) {
      if (state != ARC_LOCAL_LOBBY || owner()) return -1;
      ready = arg != 0;
      last = now - 300;
    } else if (op == ARC_OP_LOCAL_START) {
      if (!owner() || state != ARC_LOCAL_LOBBY || players() == 1 || mask != players()) return -1;
      state = ARC_LOCAL_PLAYING;
      last = now - 300;
    }
    if (state != ARC_LOCAL_LOST) read(now, out);
    if (state == ARC_LOCAL_SEARCH) {
      for (int i = 0; i < 4; ++i) if (now - heard[i] > 1800) rooms[i] = 0;
    } else if (state != ARC_LOCAL_LOST) {
      if (owner()) {
        for (int i = 1; i < 4; ++i) if (ids[i] && now - seen[i] > 3500) drop(i);
      } else if (now - seen[0] > 3500) state = ARC_LOCAL_LOST;
      if (state != ARC_LOCAL_LOST && now - last >= 300) {
        last = now;
        if (owner()) emit(Beacon, ids, sizeof ids);
        else emit(Join);
      }
    }
    out.state = state;
    out.slot = slot;
    out.room = host;
    out.players = players();
    out.ready = mask;
    memcpy(out.rooms, rooms, sizeof rooms);
    return 0;
  }
};
}
