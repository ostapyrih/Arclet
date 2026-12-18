#include <arclet/runtime_server.h>
struct View { unsigned score, zone; };
static View view{};
static arc::Players users;
static bool is(const unsigned char *p,const char *literal,int bytes) {
  for (int i=0;i<bytes;i++) if (p[i]!=static_cast<unsigned char>(literal[i])) return false;
  return true;
}
ARC_INSTANCE_KEY(length) {
  if (length==6 && is(packet,"hangar",6)) {view.zone=1;return 1;}
  if (length==7 && is(packet,"outpost",7)) {view.zone=2;return 1;}
  return 0;
}
ARC_INSTANCE_TRANSFER_ALLOWED(account,length) {
  if (!account || !view.zone || length<8 || !is(packet,"pilot",5) || packet[5]) return 0;
  if (view.zone==1) return length==13 && is(packet+6,"outpost",7);
  return length==12 && is(packet+6,"hangar",6);
}
ARC_SESSION_INIT(unsigned seats) { return seats>=1&&seats<=4; }
ARC_SESSION_ACCEPT(unsigned long long account,unsigned seat) { return account!=0&&seat<4; }
int arc_event(int kind,int seat,int bytes) {
  users.event(kind,seat,bytes);
  unsigned char button;
  if (kind==ARC_PACKET && users.command(seat,bytes,button) && button==1 && !view.zone && view.score<2) ++view.score;
  return kind==ARC_TICK ? users.snapshot(view):0;
}
