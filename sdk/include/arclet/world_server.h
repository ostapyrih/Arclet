#pragma once
#include <arclet/server.h>

// Declare once in the server translation unit. Only the data in save survives
// hibernation. Use plain fixed-width values and arrays, never pointers.
#define ARC_WORLD_SAVE(Type, name) \
  static_assert(sizeof(Type) <= 16384 && __is_trivially_copyable(Type), "invalid save"); \
  static union { Type value; unsigned char bytes[16384]; } arc_storage; \
  static Type &name = arc_storage.value; \
  extern "C" __attribute__((export_name("arc_world"))) unsigned char *arc_world() { return arc_storage.bytes; }

namespace arc {
struct Players {
  unsigned mask = 0;
  unsigned long long id[32]{};
  unsigned char ack[32]{};

  void event(int kind, int seat, int size) {
    if (kind == ARC_JOIN && size == 8) {
      mask |= 1u << seat;
      __builtin_memcpy(&id[seat], packet, 8);
      ack[seat] = 0;
    } else if (kind == ARC_LEAVE) {
      mask &= ~(1u << seat);
      id[seat] = 0;
    }
  }

  // Stop-and-wait RPC. Consume each ordered command once, even on retry.
  template<class T> bool command(int seat, int size, T &out) {
    static_assert(__is_trivially_copyable(T) && sizeof(T) <= 229, "invalid command");
    if (size != sizeof(T)+1 || packet[0] != (unsigned char)(ack[seat]+1)) return false;
    ack[seat] = packet[0];
    __builtin_memcpy(&out, packet+1, sizeof(T));
    return true;
  }

  template<class T> int snapshot(const T &state, int recipient = -1) const {
    static_assert(__is_trivially_copyable(T) && sizeof(T) <= 194, "invalid snapshot");
    __builtin_memcpy(packet, &mask, 4);
    __builtin_memcpy(packet+4, ack, 32);
    __builtin_memcpy(packet+36, &state, sizeof(T));
    return ((recipient+1)<<8) | (36+sizeof(T));
  }
};
}
