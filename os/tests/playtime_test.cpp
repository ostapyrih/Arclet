#include "kernel/playtime.h"
#include "hal/play_log.h"
#include "hal/storage.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

// Simulated system Reset clears RAM but not LittleFS or NVS.
#include "kernel/playtime.cpp"
namespace {
using Bytes = std::vector<uint8_t>;
std::map<int,Bytes> files;
std::map<std::string,std::string> nvs;
bool onlineStorage=true, full=false, cutReplace=false, cutAppend=false;
int cutRemove=0;
unsigned appends=0, replacements=0;
int key(int p, int i) { return p*32 + i; }
}
namespace arclet::hal {
void log(const char *, ...) {}
uint32_t random32() { static uint32_t i; return ++i; }
namespace kv {
std::string getStr(const char *k,const char *fallback) {return nvs.count(k)?nvs[k]:fallback;}
}
namespace playlog {
bool available() { return onlineStorage; }
bool admit(int) { return available() && !full; }
int read(int p,uint8_t i,void *out,size_t cap) {
  if (!available()) return -1;
  if (!files.count(key(p,i))) return missing;
  const auto &file=files.at(key(p,i));
  cap=std::min(cap,file.size());
  if (cap) memcpy(out,file.data(),cap);
  return int(cap);
}
bool replace(int p,uint8_t i,const void *in,size_t len) {
  assert(available()&&len<=140);
  if (full) return false;
  ++replacements;
  const auto *b=static_cast<const uint8_t *>(in);
  if (cutReplace) { cutReplace=false;files[key(p,i)].clear();return false; }
  files[key(p,i)].assign(b,b+len);
  return true;
}
bool append(int p,uint8_t i,uint8_t marker) {
  assert(available()&&files.count(key(p,i)));
  auto &f=files.at(key(p,i));
  assert(f.size()<140);
  if (full) return false;
  ++appends;
  if (cutAppend) { cutAppend=false; f.push_back(0xf5); return false; }
  f.push_back(marker);
  return true;
}
bool remove(int p,uint8_t i) {
  assert(available());
  if (cutRemove && --cutRemove==0) return false;
  files.erase(key(p,i));
  return true;
}
}
}
namespace arclet::playtime {
void reset() {
  timer={}; fallback={}; pendingRam=false;
  for (int i=0;i<Profiles::limit;++i) { checked[i]=false;dirty[i]=true; }
}
void runTests() {
  const std::string a(32,'a'), b(32,'b');
  auto home=[](int slot) {
    identity::Request q(identity::Op::Sync);
    q.action="home";
    prepare(slot,q);
    return q.play;
  };
  auto confirm=[](int slot,const std::string &ack="",const std::string &sent="") {
    identity::Reply r;
    r.status=200;r.playScope=scopeFor(slot);r.playAck=ack;
    complete(slot,r,sent);
  };
  auto ack=[&](int slot,const std::string &session) { confirm(slot,session,session); };
  auto start=[](int slot=0) { begin(slot,"metro",256); tick(0,false); };
  start();tick(120000,false);finish(); assert(files.empty());
  nvs["aid_token"]="linked";nvs["aid_clock"]="off";
  start();tick(120000,false);finish(); assert(files.empty());
  nvs["aid_clock"]=a;nvs["aid_clock2"]=b;nvs["aid_token2"]="other";
  start();tick(59999,false);assert(appends==0);
  tick(60000,false);tick(120000,true);tick(179999,false);assert(appends==1);
  reset(); // EN reset, no finish, no Wi-Fi
  assert(!home(0)); confirm(1); assert(!home(1)); confirm(0);
  auto r=home(0); assert(r && r->minutes==1 && r->version==256 && r->scope==a && r->game=="metro");
  complete(0,identity::Reply{},r->session);assert(!home(0));confirm(0);
  assert(home(0)->session==r->session); // lost response; same id
  confirm(0,"wrong",r->session);assert(home(0)->session==r->session);
  confirm(0,r->session,"");assert(home(0)->session==r->session); // unsolicited ACK
  cutRemove=2;ack(0,r->session);assert(files.size()==1);
  reset();confirm(0);assert(home(0)->session==r->session); // cut before unlink
  ack(0,r->session);assert(!home(0)&&files.empty());
  reset();confirm(0);assert(!home(0)); // actual unlink prevents resurrection
  start(1);tick(60000,false);cutAppend=true;tick(120000,false);reset();
  confirm(1);r=home(1);assert(r&&r->minutes==1&&r->scope==b);
  ack(1,r->session);assert(!home(1));
  assert(files.empty());
  // Interrupted dense chunk replacement must leave earlier count visible.
  start();for(unsigned i=1;i<=64;++i) tick(i*60000,false);
  cutReplace=true;tick(65*60000,false);reset();confirm(0);
  r=home(0);assert(r&&r->minutes==64&&files.size()==2);ack(0,r->session);
  assert(!home(0)&&files.empty());
  start();for(unsigned i=1;i<=65;++i) tick(i*60000,false);reset();confirm(0);
  r=home(0);assert(r&&r->minutes==65&&files.size()==2);
  cutRemove=2;ack(0,r->session);assert(files.size()==1);
  reset();confirm(0);assert(home(0)->session==r->session&&home(0)->minutes==65);
  ack(0,r->session);assert(files.empty());
  // 48 hours must be reconstructable in at most one inline data record.
  start();const auto oldAppends=appends, oldReplacements=replacements;
  for(unsigned i=1;i<=2880;++i) tick(i*60000,false);
  assert(appends-oldAppends==2836 && replacements-oldReplacements==44 && files.size()==2);
  reset();confirm(0);r=home(0);assert(r&&r->minutes==2880);
  ack(0,r->session);assert(files.empty());
  // Preserve all offline records and another profile's independent queue.
  for(unsigned i=0;i<16;++i) {start();tick(60000,false);finish();}
  for(unsigned i=0;i<3;++i) {start(1);tick(120000,false);finish();}
  assert(files.size()==19);
  start();tick(180000,false);finish();assert(pendingRam);
  start();tick(240000,false);finish();assert(files.size()==19&&fallback.minutes==3);
  reset();confirm(0);
  int count=0;
  while(auto item=home(0)) {assert(++count<=16&&item->minutes==1);ack(0,item->session);}
  assert(count==16&&files.size()==3);
  // A changed scope never reassigns previous analytics by account/slot.
  nvs["aid_clock2"]="off";confirm(1);
  nvs["aid_clock2"]=a;confirm(1);
  assert(!home(1)&&files.empty());
  start();tick(90000,false);finish();forget(0);confirm(0);assert(!home(0)&&files.empty());
  // Full filesystem detected both before start and when committing a minute.
  full=true; start();tick(120000,false);finish(); assert(files.empty());
  confirm(0);r=home(0);assert(r&&r->minutes==2);ack(0,r->session);
  full=false; start();tick(60000,false);full=true;tick(120000,false);finish();
  reset();confirm(0);r=home(0);assert(r&&r->minutes==1);ack(0,r->session);full=false;
  onlineStorage=false;
  begin(0,"metro",256);tick(0xfffffff0u,false);tick(59984,false);finish();
  confirm(0);r=home(0);assert(r&&r->minutes==1);ack(0,r->session);assert(!home(0));
  printf("ok   OTA-safe play journal: torn minute and rollover, reset, exact-ACK, replay, privacy, 48 h, 16+3 offline, full. Header=%zu, max file=%zu, timer=%zu, overflow=%zu B\n",
         sizeof(Header),sizeof(Header)+chunk,sizeof timer,sizeof fallback);
}
}
int main() {arclet::playtime::runTests();}
