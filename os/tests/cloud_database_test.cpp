#include <arclet/database.h>
#include <arclet/files.h>
#include "kernel/cloud_database_wire.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "engine/service_ops.h"

using namespace arclet::cloud_database;
const ArcSys *arc_sys;
bool full = false;
int staging = 0;
Queue queue;
Stage openStage(uint32_t) {
  if (full) return {};
  ++staging;
  return Stage(tmpfile(), {+[] { --staging; }});
}
Lease lease;
bool connected = true;
uint64_t clockUs = 0;
uint32_t expectedJob = 17;
bool expectedDeveloper = false;
int launches = 0, requests = 0;
uint64_t revision = 0;
std::string stored;
std::string device(64,'a'), paired(64,'b');
std::string leaseToken = "cd1." + std::string(64,'c');

int32_t dispatch(int32_t op, uint32_t arg, ArcLocal *m) {
  return m ? queue.call(op,arg,*m,connected) : ARC_DATABASE_INVALID;
}

// The interface tables as the engine builds them (engine/api.cpp): each call is one
// service operation, so the kernel queue below sees the same wire as on a console.
template <int32_t Base>
struct Cloud {
  static int32_t begin(const ArcDatabaseRequest *request) {
    ArcLocal msg{};
    memcpy(msg.data, request, sizeof *request);
    msg.size = uint8_t(sizeof *request);
    return dispatch(Base, 0, &msg);
  }
  static int32_t write(uint32_t offset, const void *data, uint32_t size) {
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (uint32_t done = 0; done < size;) {
      ArcLocal msg{};
      const uint32_t n = size - done < uint32_t(ARC_LOCAL_MAX) ? size - done : uint32_t(ARC_LOCAL_MAX);
      memcpy(msg.data, bytes + done, n);
      msg.size = uint8_t(n);
      if (const int32_t status = dispatch(Base + 1, offset + done, &msg)) return status;
      done += n;
    }
    return 0;
  }
  static int32_t poll(ArcDatabaseResult *result) {
    ArcLocal msg{};
    const int32_t status = dispatch(Base + 2, 0, &msg);
    if (result && msg.size >= sizeof *result) memcpy(result, msg.data, sizeof *result);
    return status;
  }
  static int32_t read(uint32_t offset, void *buf, uint32_t capacity) {
    ArcLocal msg{};
    msg.size = uint8_t(capacity < uint32_t(ARC_LOCAL_MAX) ? capacity : uint32_t(ARC_LOCAL_MAX));
    const int32_t n = dispatch(Base + 3, offset, &msg);
    if (n > 0) memcpy(buf, msg.data, size_t(n));
    return n;
  }
  static int32_t cancel() {
    ArcLocal msg{};
    return dispatch(Base + 4, 0, &msg);
  }
  static ArcCloudApi table(uint16_t id) {
    ArcCloudApi t{};
    t.hdr = {id, ARC_VERSION(1, 0), sizeof t};
    t.begin = begin; t.write = write; t.poll = poll; t.read = read; t.cancel = cancel;
    return t;
  }
};

static int launchFailure = 0;
Response localServer(void *ctx, const Request &r, char *out, size_t cap) {
  const auto &work = *static_cast<const Work *>(ctx);
  assert(queue.current(work)); // test executes entirely locally
  if (r.method == Method::Launch) {
    ++launches;
    if (launchFailure) return {launchFailure};
    assert(r.path == "/api/v1/id/cloud-data-launch" && r.bearer == paired);
    assert(r.body.find("\"game\":\"demo\"") != std::string::npos);
    assert(r.body.find("\"version\":256") != std::string::npos);
    assert(r.body.find(std::string(128,'f')) != std::string::npos);
    assert(r.body.find(device) != std::string::npos && r.body.find(paired) == std::string::npos);
    assert(r.body.find("\"job\":" + std::to_string(expectedJob) + (expectedDeveloper ? ",\"developer\":true" : "") + (work.files ? ",\"kind\":\"files\"}" : "}")) != std::string::npos);
    const auto body = "{\"credential\":\"" + leaseToken + "\",\"expiresIn\":120}";
    assert(body.size() <= cap);
    memcpy(out,body.data(),body.size());
    return {200,0,0,uint16_t(body.size())};
  }
  ++requests;
  assert(r.files == work.files);
  assert(r.path == (work.files ? "/api/v1/cloud-data/files/record/hello" : "/api/v1/cloud-data/database/record/hello") && r.bearer == leaseToken);
  assert(r.bearer != paired && r.bearer != device);
  if (!connected) return {ARC_DATABASE_OFFLINE};
  if (r.method == Method::Get) {
    if (!revision) return {404};
    if (stored.size() > cap) {
      if (!r.stream) return {413};
      r.stream->stage = r.stream->open(stored.size());
      if (!r.stream->stage) return {507};
      FILE *file = r.stream->stage.get();
      assert(fwrite(stored.data(),1,stored.size(),file) == stored.size());
      rewind(file);
      return {200,revision,1,uint32_t(stored.size())};
    }
    memcpy(out,stored.data(),stored.size());
    return {200,revision,1,uint16_t(stored.size())};
  }
  if (r.schema != 1 || r.revision != revision) return {409};
  if (r.method == Method::Delete) { stored.clear(); revision = 0; return {204}; }
  assert(r.method == Method::Put);
  if (r.stream && r.stream->stage) {
    auto *file = r.stream->stage.get();
    rewind(file);
    stored.resize(payloadSize(r.stream->request));
    assert(fread(stored.data(),1,stored.size(),file) == stored.size());
  } else stored = r.body;
  return {204,++revision,1,0};
}

void pump() {
  Work work;
  assert(queue.take(work));
  Transport wire{localServer, +[](void *ctx) { return queue.current(*static_cast<Work *>(ctx)); },
                +[](void *) -> uint64_t { return clockUs; }, &work};
  const auto response = transact(work,device,paired,lease,wire);
  queue.finish(work,response.status,{response.revision,response.schema,uint16_t(response.length),uint16_t(response.length>>16)});
}

int main() {
  assert(installedRealm("store (via project)", "store", true) == InstalledRealm::Production);
  assert(installedRealm("store (via project)", "store", false) == InstalledRealm::Production);
  assert(installedRealm("", "", true) == InstalledRealm::Development);
  assert(installedRealm("dev", "", true) == InstalledRealm::Development);
  assert(installedRealm("", "", false) == InstalledRealm::None);
  assert(installedRealm("dev", "", false) == InstalledRealm::None);
  assert(installedRealm("system (via project)", "system", true) == InstalledRealm::None);
  assert(installedRealm("unknown", "", true) == InstalledRealm::None);
  ArcSys api{};
  static const ArcCloudApi database = Cloud<ARC_OP_DATABASE_BEGIN>::table(ARC_IF_DATABASE);
  static const ArcCloudApi filesApi = Cloud<ARC_OP_FILES_BEGIN>::table(ARC_IF_FILES);
  api.database = &database;
  api.files = &filesApi;
  arc_sys = &api;
  arc::Database db, other;
  assert(db.get("record","hello") == ARC_DATABASE_UNAVAILABLE);
  Scope scope;
  scope.allowDatabase = true;
  strcpy(scope.game,"demo");
  memset(scope.digest,255,sizeof scope.digest);
  scope.version = 256; scope.job = 17; scope.slot = 3;
  queue.start(scope,openStage);
  assert(queue.active() && queue.scopedOnly());
  assert(db.get("record","../hello") == ARC_DATABASE_INVALID);
  assert(db.get("record","hello") == 0 && db.poll() == 0 && other.get("record","hello") == ARC_DATABASE_BUSY);
  pump(); assert(db.poll() == 404 && requests == 1 && launches == 1);
  const auto payload = "{\"x\":\"" + std::string(ARC_DATABASE_MAX_JSON-8,'q') + "\"}";
  assert(payload.size() == ARC_DATABASE_MAX_JSON);
  assert(db.put("record","hello",1,0,payload.data(),payload.size()+1) == ARC_DATABASE_INVALID);
  assert(db.put("record","hello",1,0,payload.data(),payload.size()) == 0);
  assert(db.poll() == 0);
  pump(); assert(db.poll()==204 && db.result.revision==1 && stored==payload && launches == 1);
  assert(db.get("record","hello") == 0); pump();
  assert(db.poll() == 200 && db.result.length == ARC_DATABASE_MAX_JSON && db.result.revision == 1);
  assert(other.get("record","hello") == ARC_DATABASE_BUSY);
  std::string text;
  char chunk[315];  // SDK bounds each OS call regardless of caller capacity
  while (db.busy()) {
    int got = db.read(chunk,sizeof chunk);
    assert(got>0 && got<=ARC_LOCAL_MAX);
    text.append(chunk,size_t(got));
  }
  assert(text == payload);

  assert(db.put("record","hello",1,0,"{}",2)==0);
  pump(); assert(db.poll() == 409); // no replay on conflict
  assert(db.erase("record","hello",1,1)==0);
  pump(); assert(db.poll()==204 && stored.empty() && db.result.revision==0);
  assert(db.get("record","hello")==0);
  Work abandoned;
  assert(queue.take(abandoned));
  assert(db.cancel() && !queue.current(abandoned));
  assert(other.get("record","hello")==ARC_DATABASE_BUSY); // no second 4 KiB while draining
  queue.finish(abandoned,200,{2,1,2,0});
  assert(other.get("record","hello")==0);
  assert(other.cancel());
  Work never;
  assert(!queue.take(never)); // cancelled before worker reached anything
  connected = false;
  assert(db.get("record","hello") == ARC_DATABASE_OFFLINE);
  connected = true;
  clockUs += 120000000;
  assert(db.get("record","hello") == 0); pump();
  assert(db.poll() == 404 && launches == 2);
  assert(db.get("record","hello") == 0);
  connected = false; pump();
  assert(db.poll() == ARC_DATABASE_OFFLINE && !db.busy()); // transition during work
  connected = true;
  queue.stop();
  assert(db.get("record","hello") == ARC_DATABASE_UNAVAILABLE);
  scope.job = expectedJob = 0;
  queue.start(scope,openStage);
  assert(!queue.scopedOnly());
  assert(db.get("record","hello") == 0); pump();
  assert(db.poll() == 404 && launches == 3);  // new Store launch, do not reuse Testers lease
  assert(sizeof(ArcLocal) == 256 && ARC_GAME_RPC == 12 && ARC_OP_SESSION_BEGIN == 10);
  queue.stop();
  scope.developer = expectedDeveloper = true;
  queue.start(scope,openStage);
  assert(!queue.preflight());
  scope.studio = true;
  queue.start(scope,openStage);
  assert(queue.preflight() && !queue.preflight());
  ArcLocal preflight{};
  const auto before = requests;
  pump();
  assert(queue.call(ARC_OP_DATABASE_POLL,0,preflight,true)==204 && requests==before && launches==4);
  scope.studio = false;
  assert(db.get("record","hello") == 0);
  pump();
  assert(db.poll() == 404 && launches == 4);  // new owner dev session, never reuse Store
  arc::Files files;
  assert(files.get("record","hello") == ARC_DATABASE_UNAVAILABLE);
  queue.stop();
  scope.allowFiles = true;
  queue.start(scope,openStage);
  const char binary[] = {0, 0x7f, 0x10};
  assert(files.put("record","hello",1,0,binary,sizeof binary) == 0);
  assert(db.get("record","hello") == ARC_DATABASE_BUSY);
  pump(); assert(files.poll() == 204 && launches == 5);
  assert(files.get("record","hello") == 0); pump();
  assert(files.poll() == 200 && files.result.length == sizeof binary);
  assert(files.read(chunk,sizeof chunk) == sizeof binary && !memcmp(chunk,binary,sizeof binary));
  assert(files.erase("record","hello",1,files.result.revision) == 0);
  pump(); assert(files.poll() == 204 && !files.result.revision);
  assert(files.put("record","hello",1,0,binary,1) == 0);
  pump(); assert(files.poll() == 204);
  assert(db.get("record","hello") == 0); pump();
  // Fixture storage isn't realm/kind scoped; JSON validation still rejects this binary data.
  assert(db.poll() == ARC_DATABASE_PROTOCOL && launches == 6);
  scope.studio = true;
  queue.stop();
  queue.start(scope,openStage);
  assert(!queue.preflight()); // Ambiguous service.
  scope.allowDatabase = false;
  queue.start(scope,openStage);
  assert(queue.preflight());
  pump();
  assert(queue.call(ARC_OP_FILES_POLL,0,preflight,true)==204);
  assert(db.get("record","hello") == ARC_DATABASE_UNAVAILABLE);
  assert(files.get("record","hello") == 0);
  pump();
  assert(files.poll() == 200 && launches == 7);
  assert(files.cancel());
  std::string large(kFileLimit,0);
  for (size_t i=0;i<large.size();++i) large[i] = char(i ^ (i>>16));
  ArcDatabaseRequest put{};
  strcpy(put.collection,"record");
  strcpy(put.key,"hello");
  put.method = ARC_DATABASE_PUT;
  put.schema = 1;
  put.revision = revision;
  put.reserved = 1 + (kFileLimit >> 16);
  put.length = 1;
  assert(filesApi.begin(&put) == ARC_DATABASE_INVALID);
  put.length = 0;
  full = true;
  assert(filesApi.begin(&put) == ARC_DATABASE_NO_MEMORY);
  full = false;
  assert(filesApi.begin(&put) == 0 && staging == 1);
  assert(filesApi.write(0,large.data(),4096)==0 && filesApi.cancel()==0 && staging==0);
#ifdef ARC_FILES_STREAMING
  assert(files.beginPut("record","hello",1,revision,large.size())==0);
  for (size_t i=0;i<large.size();i+=4096) assert(!files.write(large.data()+i,4096));
  pump();
  assert(files.poll()==204 && stored==large && staging==0);
  assert(files.get("record","hello")==0);
  pump();
  assert(files.poll()==200 && files.result.length==large.size());
  size_t offset=0;
  while (files.busy()) {
    char part[401];
    auto n=files.read(part,sizeof part);
    assert(n>0 && !memcmp(part,large.data()+offset,n));
    offset+=n;
  }
  assert(offset==large.size() && staging==0);
#else
  assert(!filesApi.begin(&put) && !filesApi.write(0,large.data(),large.size()));
  pump();
  ArcDatabaseResult reply{};
  assert(filesApi.poll(&reply)==204 && stored==large && staging==0);
  assert(!files.get("record","hello"));
  pump();
  assert(files.poll()==413);
#endif
  scope.allowDatabase = true;
  scope.allowFiles = false;
  for (const int code : {204, 403}) {
    queue.stop();
    queue.start(scope,openStage);
    launchFailure = code;
    assert(queue.preflight());
    pump();
    assert(queue.call(ARC_OP_DATABASE_POLL,0,preflight,true) == (code == 204 ? ARC_DATABASE_PROTOCOL : 403));
  }
  puts("Cloud Data Files scoped binary wire and SDK verified with synthetic transport.");
  puts("Cloud Database scoped wire + async SDK: 4096-byte CAS/read/delete, exact identity, busy, cancellation/drain, Wi-Fi loss, lease expiry, separate Development/Testers/Store launches; synthetic transport only.");
}
