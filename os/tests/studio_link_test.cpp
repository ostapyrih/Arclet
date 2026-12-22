// The console's side of Local services over USB: what it writes, what it takes, what it ignores.
#undef NDEBUG
#include "kernel/studio_link.h"

#include <assert.h>
#include <stdarg.h>

#include <deque>
#include <string>
#include <vector>

#include "hal/hal.h"

namespace wire = arclet::studio_link;
using namespace arclet;
static uint64_t now = 1000000;
static std::deque<uint8_t> rx;
static std::vector<std::string> lines;
namespace arclet::hal {
uint64_t micros64() { return now; }
void log(const char *fmt, ...) {
  char b[256];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  assert(n < int(sizeof b));  // hal::log cuts longer lines
  lines.emplace_back(b, size_t(n) - 1);
}
bool consoleReadExact(uint8_t *data, size_t n) {
  while (n--) {
    if (rx.empty()) return false;
    *data++ = rx.front();
    rx.pop_front();
  }
  return true;
}
}  // namespace arclet::hal

static std::string decode(const std::string &t) {
  static const std::string d = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  int bits = 0, v = 0;
  for (char c : t) {
    if (c == '=') break;
    v = (v << 6 | int(d.find(c))) & 0xffffff;
    if ((bits += 6) >= 8) out += char(v >> (bits -= 8));
  }
  return out;
}
struct Message { char kind, seq; std::string data; };
static std::vector<Message> take() {
  static std::string part;
  std::vector<Message> out;
  for (auto &l : lines) {
    if (l.rfind("[link] ", 0) || l.size() < 11 || l[10] != ' ') continue;
    part += decode(l.substr(11));
    if (l[9] == '+') continue;
    out.push_back({l[7], l[8], part});
    part.clear();
  }
  lines.clear();
  return out;
}
static void frame(char kind, const std::string &data) {
  rx.push_back(uint8_t(kind));
  rx.push_back(uint8_t(data.size()));
  rx.push_back(uint8_t(data.size() >> 8));
  rx.insert(rx.end(), data.begin(), data.end());
  wire::receive();
  assert(rx.empty());
}
template <class T> static std::string raw(const T &v) { return {reinterpret_cast<const char *>(&v), sizeof v}; }
static std::string result(char seq, int32_t status, uint32_t length) {
  return std::string(1, char(seq - '0')) + raw(status) + raw(uint32_t(1)) + raw(uint64_t(7)) + raw(length);
}
static int call(int op, uint32_t arg, ArcLocal &m) { return wire::databaseCall(op, arg, m); }
static void begin(int method, uint32_t length, uint64_t revision = 0) {
  ArcLocal m{};
  ArcDatabaseRequest q{};
  q.method = uint8_t(method);
  q.length = uint16_t(length);
  q.schema = method == ARC_DATABASE_GET ? 0 : 1;
  q.revision = revision;
  strcpy(q.collection, "scores");
  strcpy(q.key, "me");
  m.size = sizeof q;
  memcpy(m.data, &q, sizeof q);
  assert(call(ARC_OP_DATABASE_BEGIN, 0, m) == 0);
}

int main() {
  ArcLocal m{};
  assert(!wire::active() && call(ARC_OP_DATABASE_POLL, 0, m) == ARC_DATABASE_UNAVAILABLE);
  frame('m', "late");  // after a game: read away, no answer
  assert(lines.empty());
  cloud_database::Scope scope;
  strcpy(scope.game, "test");
  scope.version = 1, scope.slot = 0, scope.allowDatabase = true;
  assert(wire::begin(scope, nullptr) && wire::active());
  assert(call(ARC_OP_FILES_POLL, 0, m) == ARC_DATABASE_UNAVAILABLE);

  // PUT of the largest document, then its answer.
  std::string doc(4096, 'x');
  begin(ARC_DATABASE_PUT, 4096);
  for (uint32_t at = 0; at < doc.size(); at += m.size) {
    m.size = uint8_t(std::min<size_t>(ARC_LOCAL_MAX, doc.size() - at));
    memcpy(m.data, doc.data() + at, m.size);
    assert(call(ARC_OP_DATABASE_WRITE, at, m) == 0);
  }
  for (int i = 0; i < 40; ++i) wire::pump();
  auto got = take();
  assert(got.size() == 1 && got[0].kind == 'd' && got[0].data.substr(sizeof(ArcDatabaseRequest)) == doc);
  assert(call(ARC_OP_DATABASE_POLL, 0, m) == 0);
  frame('d', result('0' + (got[0].seq - '0' + 1) % 10, 204, 0));  // of another request
  assert(call(ARC_OP_DATABASE_POLL, 0, m) == 0);
  frame('d', result(got[0].seq, 204, 0));
  assert(call(ARC_OP_DATABASE_POLL, 0, m) == 204);

  // GET with a body in two frames; a frame too long is ignored.
  begin(ARC_DATABASE_GET, 0);
  wire::pump();
  lines.erase(lines.begin(), lines.end() - 1);
  got = take();
  assert(got.size() == 1 && got[0].data.size() == sizeof(ArcDatabaseRequest));
  const std::string seq(1, char(got[0].seq - '0'));
  frame('d', result(got[0].seq, 200, 5));
  frame('b', seq + "abc");
  frame('b', seq + "defg");
  assert(call(ARC_OP_DATABASE_POLL, 0, m) == 0);
  frame('b', seq + "de");
  assert(call(ARC_OP_DATABASE_POLL, 0, m) == 200);
  m.size = 5;
  assert(call(ARC_OP_DATABASE_READ, 0, m) == 5 && !memcmp(m.data, "abcde", 5));

  // Nobody answers; then a cancelled request does not hold the next one.
  begin(ARC_DATABASE_GET, 0);
  wire::pump();
  now += 16000000;
  wire::pump();
  assert(call(ARC_OP_DATABASE_POLL, 0, m) == ARC_DATABASE_OFFLINE);
  begin(ARC_DATABASE_GET, 0);
  wire::pump();
  assert(call(ARC_OP_DATABASE_CANCEL, 0, m) == 0);
  wire::pump();
  begin(ARC_DATABASE_GET, 0);
  call(ARC_OP_DATABASE_CANCEL, 0, m);

  // A session request with its answer.
  lines.clear();
  const std::string ask(157, 'q');
  assert(wire::request(ask.data(), ask.size()) && !wire::request(ask.data(), ask.size()));
  wire::Reply reply;
  assert(!wire::answer(reply));
  wire::pump();
  got = take();
  assert(got.size() == 1 && got[0].kind == 's' && got[0].data == ask);
  std::string full = std::string(1, char(got[0].seq - '0')) + raw(int32_t(200)) + std::string(184, 'r') + std::string(64, 'a') + '\0';
  frame('s', full);
  assert(wire::answer(reply) && reply.status == 200 && std::string(reply.ticket) == std::string(64, 'a'));
  assert(wire::request(ask.data(), 92));
  wire::pump();
  now += 13000000;
  wire::pump();
  assert(wire::answer(reply) && reply.status == -1);

  // Two seats share the wire, each takes its own datagrams; a full ring drops.
  lines.clear();
  uint8_t b[262];
  const auto id = [](const char *s) { return reinterpret_cast<const uint8_t *>(s); };
  frame('m', "AAAAAAAA1"), frame('m', "BBBBBBBB2"), frame('m', "AAAAAAAA3");
  assert(wire::kWire.receive(id("BBBBBBBB"), b, sizeof b) == 9 && b[8] == '2');
  assert(wire::kWire.receive(id("BBBBBBBB"), b, sizeof b) < 0);
  for (char c : {'1', '3'}) assert(wire::kWire.receive(id("AAAAAAAA"), b, sizeof b) == 9 && b[8] == c);
  const std::string big(261, 'z');
  for (int i = 0; i < 6; ++i) assert(wire::kWire.send(id(big.data()), 261) == (i < 4));
  wire::entered(9);
  wire::pump();
  got = take();
  assert(got.size() == 5 && got[0].kind == 'c' && got[0].data == raw(uint64_t(9)) && got[4].data == big);
  wire::end();
  assert(!wire::active());
}
