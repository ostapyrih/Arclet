#ifdef ARCLET_LOCAL_GAME
#include "engine/local_session.h"
#include <arpa/inet.h>
#include <chrono>
#include <random>
#include <sys/socket.h>
#include <unistd.h>
#include "engine/service_ops.h"

namespace {
int fd = -1;
sockaddr_in group{};
arclet::local::Session session;

bool sendFrame(const void *p, int n) {
  return sendto(fd, p, n, 0, reinterpret_cast<sockaddr *>(&group), sizeof group) == n;
}

int recvFrame(void *p, int n) {
  return recv(fd, p, n, MSG_DONTWAIT | MSG_TRUNC);
}

// Multicast only on loopback. Several simulator processes share the port.
bool openSocket() {
  fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return false;
  int yes = 1;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(48171);
  group = addr;
  group.sin_addr.s_addr = inet_addr("239.255.81.71");
  ip_mreq membership{group.sin_addr, {htonl(INADDR_LOOPBACK)}};
  return setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes) == 0 &&
#ifdef __APPLE__
         setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof yes) == 0 &&
#endif
         bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) == 0 &&
         setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &membership.imr_interface, sizeof(in_addr)) == 0 &&
         setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership, sizeof membership) == 0;
}
}

int32_t simLocal(int32_t op, uint32_t arg, ArcLocal *info) {
  using namespace std::chrono;
  uint32_t now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  if (op == ARC_OP_LOCAL_LEAVE || op == ARC_OP_LOCAL_HOST || op == ARC_OP_LOCAL_SCAN) {
    session.close();
    if (fd >= 0) close(fd);
    fd = -1;
    *info = {};
    if (op == ARC_OP_LOCAL_LEAVE) return 0;
    if (!openSocket()) {
      if (fd >= 0) close(fd);
      fd = -1;
      return -1;
    }
    session.open({sendFrame, recvFrame}, arclet::local::gameKey(ARCLET_LOCAL_GAME, arg),
                 std::random_device{}(), op == ARC_OP_LOCAL_HOST, now);
  }
  return session.step(op, arg, *info, now);
}
#endif
