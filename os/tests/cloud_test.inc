#include "kernel/background.h"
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
  std::vector<uint8_t> remote;
  bool idLinked() { return true; }
  bool idSubmit(const identity::Request &q) { request=q;return true; }
  bool idTake(identity::Reply &r) {
    r=head;
    if (request.action=="cloudPart") {
      if (request.cursor >= remote.size()) r.value.clear();
      else r.value = cloudPart(request.cursor);
    }
    return true;
  }
  std::string cloudPart(size_t offset) const;
  bool identityCall(const identity::Request &q, identity::Reply &r) { return idSubmit(q) && idTake(r); }
  void hideWait() {}
} g_host;
#include "kernel/cloud.inc"

std::string MockHost::cloudPart(size_t offset) const {
  return cloud::hex(remote.data()+offset, std::min<size_t>(cloud::chunkSize, remote.size()-offset));
}

std::string cloudHash(const std::vector<uint8_t> &data) {
  Sha512 hash;
  hash.init();
  hash.update(data.data(), data.size());
  return cloud::checksum(hash);
}

// The background service hashes a save in steps; one call must not read all of it.
bool enqueue(int *steps = nullptr) {
  for (int n = 0;; ++n) {
    const auto state = cloud::enqueue(0);
    if (state == background::Cloud::Preparing) continue;
    if (steps) *steps = n;
    return state == background::Cloud::Sent;
  }
}

void testCloud() {
  const char *path="/saves/test.sav";
  const char *stamp="/saves/test.sav.cloud";
  std::vector<uint8_t> data={'A','R','C','S',2,1,0,0,0,3,'r','m','s',0,0,1,0};
  data.resize(data.size()+65536, 9);
  g_host.head.status=200;
  g_host.head.next=1;
  g_host.head.value=cloudHash(data);
  g_host.remote=data;
  network::online=false;
  assert(cloud::before("test") && !hal::storage.exists(path));
  network::online=true;
  assert(cloud::before("test") && hal::storage.files.at(path)==data);
  hal::storage.files[path].back()=42;
  int steps = 0;
  assert(enqueue(&steps) && steps == 16 && network::queued.action=="cloudBegin" && network::queued.job==1 && network::queued.game=="test");
  identity::Reply ack;
  ack.status = 200;
  ack.next = 2;
  cloud::complete(ack, true);
  size_t bytes = 0;
  do {
    assert(enqueue());
    if (network::queued.action == "cloudCommit") break;
    assert(network::queued.action=="cloudPush" && network::queued.job==2 && network::queued.cursor==bytes);
    bytes += network::queued.operation.size()/2;
    ack.next = bytes;
    cloud::complete(ack, true);
  } while (true);
  assert(bytes==data.size());
  ack.next = 2;
  cloud::complete(ack, true);
  assert(!cloud::uploading());
  hal::storage.files[path].back()=43;
  g_host.head.next=3;
  data.back()=7;
  g_host.head.value=cloudHash(data);
  assert(!cloud::before("test") && hal::storage.files[path].back()==43);
  launcher::choice=2;
  assert(!cloud::before("test") && hal::storage.files[path].back()==43);
  g_host.remote=data;
  assert(cloud::before("test") && hal::storage.files[path]==data);
  assert(hal::storage.exists(stamp));
  assert(saves::eraseProfile() && !hal::storage.exists(stamp) && !hal::storage.exists(path));
  puts("ok   firmware Cloud 64 KiB sync, retry, conflict, damaged download, restore and deletion");
}
}
}
