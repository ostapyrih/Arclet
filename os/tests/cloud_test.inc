// Exercise the actual firmware synchronizer against a simulated Network worker.
namespace arclet {
namespace hal { void delayMs(uint32_t) {} }
namespace engine {
void beginGame() {}
void endGame() {}
int apiValue; int &api() { return apiValue; }
}
namespace network {
bool online=true;
bool serviceAvailable() { return online; }
identity::Request queued(identity::Op::Lobby);
bool submitSync(int,identity::Request q) {queued=std::move(q);return true;}
}
namespace launcher {
int choice=0;
template<class A,class B> int chooseCloud(A,B &,const std::string &,const std::string &) {return choice;}
}
namespace kernel {
struct MockHost {
  identity::Request request{identity::Op::Lobby};
  identity::Reply head;
  std::string part;
  bool idLinked() { return true; }
  bool idSubmit(const identity::Request &q) { request=q;return true; }
  bool idTake(identity::Reply &r) {
    r=head;
    if (request.action=="cloudPart") r.value=part;
    return true;
  }
} g_host;
#include "kernel/cloud.inc"

void testCloud() {
  const char *path="/saves/test.sav";
  const char *stamp="/saves/test.sav.cloud";
  std::vector<uint8_t> data={'A','R','C','S',1,1,3,'r','m','s',1,0,9};
  g_host.head.status=200;
  g_host.head.next=1;
  g_host.head.value=cloud::checksum(data);
  g_host.part=cloud::hex(data.data(),data.size());
  network::online=false;
  assert(cloud::before("test") && !hal::storage.exists(path));
  network::online=true;
  assert(cloud::before("test") && hal::storage.files.at(path)==data);
  hal::storage.files[path].back()=42;
  assert(cloud::enqueue(0) && network::queued.job==1 && network::queued.game=="test");
  g_host.head.next=2;
  data.back()=7;
  g_host.head.value=cloud::checksum(data);
  assert(!cloud::before("test") && hal::storage.files[path].back()==42);
  launcher::choice=2;
  assert(!cloud::before("test") && hal::storage.files[path].back()==42);
  g_host.part=cloud::hex(data.data(),data.size());
  assert(cloud::before("test") && hal::storage.files[path]==data);
  assert(hal::storage.exists(stamp));
  assert(saves::eraseProfile() && !hal::storage.exists(stamp) && !hal::storage.exists(path));
  puts("ok   firmware Cloud offline, retry, conflict, damaged download, restore and deletion");
}
}
}
