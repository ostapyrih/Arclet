#include <arclet/world_server.h>
struct Counter { unsigned int value; };
ARC_WORLD_SAVE(Counter, counter)
static arc::Players users;
int arc_event(int kind,int seat,int size) {
  users.event(kind,seat,size);
  unsigned char press;
  if (kind==ARC_PACKET && users.command(seat,size,press) && press==1) counter.value++;
  return kind==ARC_TICK ? users.snapshot(counter) : 0;
}

#include <arclet/rpc.h>
static int invoke(const arc::Rpc &r) {
  if ((!r.is("add") && !r.is("shared_add")) || r.size || (r.storedSize && r.storedSize!=4)) return -1;
  unsigned count=0;
  if (r.storedSize) __builtin_memcpy(&count,r.stored,4);
  return r.commit(++count);
}
ARC_RPC(invoke)

ARC_SESSION_INIT(unsigned capacity) { return capacity<=8; }
ARC_SESSION_RECORD("add")
ARC_SESSION_ACCEPT(unsigned long long account,unsigned seat) { return account!=0 && seat<8 && (packet[0]==0 || packet[0]==4); }
