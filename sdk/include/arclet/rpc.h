#pragma once
#include <arclet/server.h>
namespace arc {
struct Rpc {
  unsigned long long account;
  char method[25];
  unsigned char size, storedSize, input[64], stored[128];
  bool is(const char *name) const {
    for (unsigned i=0;i<sizeof method;i++) {
      if (method[i]!=name[i]) return false;
      if (!name[i]) return true;
    }
    return false;
  }
  template<class T> int commit(const T &state) const {
    static_assert(__is_trivially_copyable(T) && sizeof(T)<=128,"invalid RPC state");
    __builtin_memcpy(packet,&state,sizeof(T));
    return sizeof(T);
  }
};
}
#define ARC_RPC(handler) \
  extern "C" __attribute__((export_name("arc_rpc"))) int arc_rpc() { \
    arc::Rpc request{}; __builtin_memcpy(&request,packet,227); return handler(request); }
