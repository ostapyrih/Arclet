#pragma once
#include <arclet/local.h>
#include "kernel/loader/sha512.h"
#include "engine/service_ops.h"
#include <cstring>
#include <cstdio>
#include <utility>
#ifdef ESP_PLATFORM
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#else
#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#endif

#ifdef ARCLET_SIM_MATCH
#include "link.h"
#include "engine/service_ops.h"
#endif
namespace arclet {
// A way for the datagrams other than a socket of this console. `receive` gives only those of one seat.
struct MatchWire {
  bool (*send)(const uint8_t *data, int size);
  int (*receive)(const uint8_t *id, uint8_t *data, int size);  // negative: none
};
// UDP wire v1. A key is used for one match seat only. Opposite directions
// have distinct type bytes. Neither the account session nor the key is sent.
class Match {
#ifdef ARCLET_SIM_MATCH
  StudioLink link;
#endif
  int fd = -1;
  const MatchWire *wire = nullptr;
  uint8_t key[32]{}, id[8]{};
  uint32_t tx = 0, rx = 0, last = 0, ping = 0;
  uint8_t slot = 0, players = 0;
  bool lost = false, world = false, waiting = false;
  uint32_t presence = 0;

  void tag(const uint8_t *data, int n, uint8_t *out) {
    Sha512 h;
    uint8_t pad[128]{}, hash[64];
    memcpy(pad, key, sizeof key);
    for (auto &v : pad) v ^= 0x36;
    h.init(); h.update(pad, 128); h.update(data, n); h.final(hash);
    for (auto &v : pad) v ^= 0x36 ^ 0x5c;
    h.init(); h.update(pad, 128); h.update(hash, 64); h.final(hash);
    memcpy(out, hash, 16);
  }
  bool emit(int kind, const uint8_t *data = nullptr, int size = 0) {
    uint8_t b[261]{};
    memcpy(b, id, 8);
    ++tx;
    memcpy(b+8, &tx, 4);
    b[12] = kind;
    if (size) memcpy(b+15, data, size);
    tag(b, 15+size, b+15+size);
    if (wire) return wire->send(b, 31+size);
#ifdef ARCLET_SIM_MATCH
    return link.transmit(fd,b,31+size)==31+size;
#else
    return send(fd, b, 31+size, 0) == 31+size;
#endif
  }
 public:
  bool active() const { return fd >= 0 || wire; }
  bool hasAdmission(const char *ticket) const {
    if (!active() || lost || !ticket || strlen(ticket)!=64) return false;
    const char *hex="0123456789abcdef";
    for (unsigned i=0;i<32;++i) {
      if (ticket[i*2]!=hex[key[i]>>4] || ticket[i*2+1]!=hex[key[i]&15]) return false;
    }
    return true;
  }
  void take(Match &candidate) {
    if (this==&candidate) return;
    finish();
    *this=std::move(candidate);
    candidate=Match{};
  }
  bool open(const char *host, const char *ticket, uint32_t now, uint16_t port=8788, const MatchWire *over=nullptr) {
    if (!ticket || strlen(ticket) != 64) return false;
    uint8_t admission[32];
    for (int i=0;i<32;++i) {
      unsigned v;
      if (sscanf(ticket+2*i, "%2x", &v) != 1) return false;
      admission[i] = static_cast<uint8_t>(v);
    }
    if (active() && !lost && memcmp(key,admission,sizeof admission)==0) return true;
    finish();
    memcpy(key,admission,sizeof admission);
    Sha512 h;
    uint8_t hash[64];
    h.init(); h.update(key,32); h.final(hash);
    memcpy(id,hash,8);
    if (over) {
      wire = over;
      last = ping = now;
      emit(1);
      return true;
    }
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    char service[6];snprintf(service,sizeof service,"%u",unsigned(port));
    if (!port || getaddrinfo(host,service,&hints,&res)) { finish(); return false; }
    fd = socket(AF_INET,SOCK_DGRAM,0);
    bool ok = fd >= 0 && connect(fd,res->ai_addr,res->ai_addrlen) == 0;
    freeaddrinfo(res);
    if (!ok) { finish(); return false; }
    last = ping = now;
    emit(1);
    return true;
  }
  void finish() {
    if (active()) {
      if (!lost) emit(3);
      if (!wire) close(fd);
    }
    *this = Match{};
  }
  int poll(int op, ArcLocal &info, uint32_t now) {
    if (!active()) return -1;
    if (op == ARC_OP_MATCH_SEND)
      return !lost && rx && info.size && info.size <= ARC_LOCAL_MAX && emit(2,info.data,info.size) ? 0 : -1;
    info.size = 0;
    if (!lost && now-ping >= (rx ? 1000u : 300u)) { ping=now; emit(1); }
    for (int i=0;!lost && i<12;++i) {
      uint8_t b[262], mac[16];
#ifdef ARCLET_SIM_MATCH
      int n=link.receive(fd,b,sizeof b);
#else
      int n=wire ? wire->receive(id,b,sizeof b) : int(recv(fd,b,sizeof b,MSG_DONTWAIT));
#endif
      if (n<0) break;
      if (n<31 || n>261 || memcmp(id,b,8) || b[12]<129 || b[12]>131) continue;
      uint32_t seq;
      memcpy(&seq,b+8,4);
      if (seq<=rx) continue;
      tag(b,n-16,mac);
      uint8_t diff=0;
      for (int j=0;j<16;++j) diff |= mac[j]^b[n-16+j];
      if (diff) continue;
      if (b[12]==129) {
        world = n == 35 || n == 36;
        waiting = n == 36 && b[19] == 0;
        if (b[13] >= (world ? 32 : 4)) continue;
        slot=b[13];
        if (world) memcpy(&presence,b+15,4);
      }
      else if (!rx) continue;
      last=now; rx=seq; players=b[14];
      if (b[12]==131) lost=true;
      if (b[12]==130) {
        info.sender=b[13]; info.size=n-31;
        memcpy(info.data,b+15,info.size);
        break;
      }
    }
    if (now-last>10000) lost=true;
    info.room=presence; info.players=players; info.slot=slot;
    info.state=lost ? ARC_LOCAL_LOST : waiting ? ARC_LOCAL_LOBBY : rx && (world || ((players&1) && (players&14))) ? ARC_LOCAL_PLAYING : ARC_LOCAL_JOINING;
#ifdef ARCLET_SIM_MATCH
    link.stats(slot,world?presence:players,info.state);
#endif
    return 0;
  }
};
}
