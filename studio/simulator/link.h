#pragma once
#include <chrono>
#include <cstdlib>
#include <deque>
#include <vector>

// Studio only. Bound the queue and use steady time independent of game frames.
class StudioLink {
  using Clock=std::chrono::steady_clock;
  struct Packet { Clock::time_point due; std::vector<uint8_t> bytes; };
  std::deque<Packet> pending;
  static int option(const char *name) {
    auto s=std::getenv(name);
    return s?std::atoi(s):0;
  }
  int lag=option("ARCLET_LAG"), loss=option("ARCLET_LOSS"), cut=option("ARCLET_CUT");
  unsigned sent=0,received=0,dropped=0;
  unsigned seed=1;
  Clock::time_point start=Clock::now(), report=start;
 public:
  int receive(int fd,uint8_t *b,int capacity) {
    auto now=Clock::now();
    for (int i=0;i<16;++i) {
      int n=recv(fd,b,capacity,MSG_DONTWAIT);
      if (n<0) break;
      received+=n;
      seed=1664525u*seed+1013904223u;
      if ((cut && now-start>=std::chrono::seconds(cut)) || int(seed%100)<loss || pending.size()>=256) {
        ++dropped;
        continue;
      }
      pending.push_back({now+std::chrono::milliseconds(lag),std::vector<uint8_t>(b,b+n)});
    }
    if (pending.empty() || pending.front().due>now) return -1;
    int n=pending.front().bytes.size();
    memcpy(b,pending.front().bytes.data(),n);
    pending.pop_front();
    return n;
  }
  int transmit(int fd,const uint8_t *b,int n) {
    if (cut && Clock::now()-start>=std::chrono::seconds(cut)) {++dropped;return n;}
    int bytes=send(fd,b,n,0);
    if(bytes>0) sent+=bytes;
    return bytes;
  }
  void stats(int slot,unsigned mask,int state) {
    auto now=Clock::now();
    if (!std::getenv("ARCLET_STATS") || now-report<std::chrono::seconds(1)) return;
    report=now;
    fprintf(stderr,"[net %d] slot=%d mask=%08x state=%d tx=%uB rx=%uB dropped=%u queued=%zu\n",
            int(getpid()),slot,mask,state,sent,received,dropped,pending.size());
  }
};
