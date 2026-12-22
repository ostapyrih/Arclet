#include "kernel/studio_link.h"

#include <string.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <new>

#include "hal/hal.h"

namespace arclet::studio_link {
namespace {
using namespace cloud_database;

struct __attribute__((packed)) Answer {
  int32_t status;
  uint32_t schema;
  uint64_t revision;
  uint32_t length;
};

struct Packet {
  uint16_t size = 0;  // 0: free
  uint8_t data[261];
};
// Datagrams get lost on a real network too: a full ring drops the newest.
template <int N> struct Ring {
  Packet at[N];
  uint8_t first = 0, count = 0;
  bool push(const void *data, size_t size) {
    if (count == N || !size || size > sizeof at[0].data) return false;
    auto &p = at[(first + count++) % N];
    p.size = uint16_t(size);
    memcpy(p.data, data, size);
    return true;
  }
  Packet &front() { return at[first]; }
  void pop() { first = uint8_t((first + 1) % N), --count; }
};

struct State {
  Queue queue;
  Work work;
  bool working = false, answered = false;
  uint8_t seq = 0;        // of the request on its way
  uint32_t at = 0;        // sent of the request, then received of the answer
  uint64_t until = 0;
  Answer result{};

  enum class Ask : uint8_t { Idle, Ready, Sent, Done } ask = Ask::Idle;
  uint8_t askSeq = 0, askSize = 0, askData[ARC_LOCAL_MAX];
  uint64_t askUntil = 0, instance = 0;
  Reply reply;

  Ring<4> in, out;
};
std::unique_ptr<State> g;
std::mutex lock;

void piece(char kind, uint8_t seq, char mark, const uint8_t *data, size_t size) {
  constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char text[(kPiece + 2) / 3 * 4 + 1], *p = text;
  for (size_t i = 0; i < size; i += 3) {
    const uint32_t v = data[i] << 16 | (i + 1 < size ? data[i + 1] << 8 : 0) | (i + 2 < size ? data[i + 2] : 0);
    *p++ = digits[v >> 18];
    *p++ = digits[v >> 12 & 63];
    *p++ = i + 1 < size ? digits[v >> 6 & 63] : '=';
    *p++ = i + 2 < size ? digits[v & 63] : '=';
  }
  *p = 0;
  hal::log("[link] %c%u%c %s\n", kind, unsigned(seq % 10), mark, text);
}
void whole(char kind, uint8_t seq, const uint8_t *data, size_t size) {
  for (size_t at = 0; at < size;) {
    const size_t n = std::min(size - at, kPiece);
    piece(kind, seq, at + n < size ? '+' : '.', data + at, n);
    at += n;
  }
}

void finish(State &s, int32_t status) {
  s.queue.finish(s.work, status, {s.result.revision, s.result.schema, uint16_t(s.result.length), uint16_t(s.result.length >> 16)});
  s.work = Work{};
  s.working = false;
}

// One piece of the request at a time, so that buttons and the match keep moving next to it.
void stepData(State &s) {
  if (!s.working) {
    if (!s.queue.take(s.work)) return;
    s.working = true;
    s.answered = false;
    s.seq = uint8_t((s.seq + 1) % 10);
    s.at = 0;
    s.result = {};
    s.until = hal::micros64() + (s.work.stage || s.work.request.reserved ? 180000000 : 15000000);
  }
  const char kind = s.work.files ? 'f' : 'd';
  constexpr uint32_t head = sizeof(ArcDatabaseRequest);
  const uint32_t size = head + payloadSize(s.work.request) * (s.work.request.method == ARC_DATABASE_PUT);
  if (!s.queue.current(s.work) || hal::micros64() > s.until) {
    if (s.at && s.at < size && !s.answered) piece(kind, s.seq, '!', nullptr, 0);
    finish(s, ARC_DATABASE_OFFLINE);
    return;
  }
  if (s.answered || s.at >= size) return;
  if (!s.at) {
    piece(kind, s.seq, size > head ? '+' : '.', reinterpret_cast<const uint8_t *>(&s.work.request), head);
    s.at = head;
    return;
  }
  uint8_t part[kPiece];
  const size_t n = std::min<size_t>(size - s.at, sizeof part);
  if (s.work.stage) {
    if ((s.at == head && fseek(s.work.stage.get(), 0, SEEK_SET)) || fread(part, 1, n, s.work.stage.get()) != n) {
      piece(kind, s.seq, '!', nullptr, 0);
      finish(s, ARC_DATABASE_PROTOCOL);
      return;
    }
  } else memcpy(part, s.work.payload.get() + s.at - head, n);
  s.at += n;
  piece(kind, s.seq, s.at < size ? '+' : '.', part, n);
}

void onData(State &s, const uint8_t *data, size_t size) {
  if (!s.working || s.answered || size != 1 + sizeof(Answer) || data[0] != s.seq) return;
  memcpy(&s.result, data + 1, sizeof s.result);
  s.answered = true;
  s.at = 0;
  const uint32_t length = s.result.length;
  s.work.stage.reset();
  if (s.result.status == 200 && length) {
    if (length > ARC_DATABASE_MAX_JSON) {
      if (length > kFileLimit || !s.work.request.reserved || !s.work.open || !(s.work.stage = s.work.open(length)))
        finish(s, ARC_DATABASE_NO_MEMORY);
    } else {
      s.work.payload.reset(new (std::nothrow) char[length]);
      if (!s.work.payload) finish(s, ARC_DATABASE_NO_MEMORY);
    }
    return;
  }
  finish(s, s.result.status);
}

void onBody(State &s, const uint8_t *data, size_t size) {
  if (!s.working || !s.answered || size < 2 || data[0] != s.seq || --size > s.result.length - s.at) return;
  if (s.work.stage) {
    if (fwrite(data + 1, 1, size, s.work.stage.get()) != size) {
      finish(s, ARC_DATABASE_NO_MEMORY);
      return;
    }
  } else memcpy(s.work.payload.get() + s.at, data + 1, size);
  s.at += size;
  if (s.at < s.result.length) return;
  if (s.work.stage && (fflush(s.work.stage.get()) || fseek(s.work.stage.get(), 0, SEEK_SET))) finish(s, ARC_DATABASE_NO_MEMORY);
  else finish(s, 200);
}

void onReply(State &s, const uint8_t *data, size_t size) {
  constexpr size_t full = 1 + 4 + sizeof(ArcSessionResult) + kTicket;
  if (s.ask != State::Ask::Sent || (size != 5 && size != full) || data[0] != s.askSeq) return;
  memcpy(&s.reply.status, data + 1, 4);
  if (size == full) {
    memcpy(&s.reply.result, data + 5, sizeof s.reply.result);
    memcpy(s.reply.ticket, data + 5 + sizeof s.reply.result, kTicket);
    s.reply.ticket[kTicket - 1] = 0;
  } else if (s.reply.status == 200) s.reply.status = -1;
  s.ask = State::Ask::Done;
}
}  // namespace

bool begin(const Scope &scope, OpenStage open) {
  std::unique_ptr<State> fresh(new (std::nothrow) State);
  if (!fresh) return false;
  fresh->queue.start(scope, open);
  std::lock_guard<std::mutex> l(lock);
  g = std::move(fresh);
  hal::log("[link] open\n");
  return true;
}
void end() {
  std::lock_guard<std::mutex> l(lock);
  g.reset();
}
bool active() { return g != nullptr; }  // changes only while no game runs

void receive() {
  uint8_t head[3], data[kFrame];
  if (!hal::consoleReadExact(head, sizeof head)) return;
  const size_t size = head[1] | head[2] << 8;
  if (!size || size > sizeof data || !hal::consoleReadExact(data, size)) return;
  std::lock_guard<std::mutex> l(lock);
  if (!g) return;
  switch (head[0]) {
    case 's': onReply(*g, data, size); break;
    case 'd': onData(*g, data, size); break;
    case 'b': onBody(*g, data, size); break;
    case 'm': g->in.push(data, size); break;
  }
  hal::log("[link] a\n");
}

void pump() {
  std::lock_guard<std::mutex> l(lock);
  if (!g) return;
  auto &s = *g;
  const auto now = hal::micros64();
  if (s.instance) {
    whole('c', 0, reinterpret_cast<const uint8_t *>(&s.instance), sizeof s.instance);
    s.instance = 0;
  }
  if (s.ask == State::Ask::Ready) {
    whole('s', s.askSeq, s.askData, s.askSize);
    s.ask = State::Ask::Sent;
    s.askUntil = now + 12000000;
  } else if (s.ask == State::Ask::Sent && now > s.askUntil) {
    s.reply.status = -1;
    s.ask = State::Ask::Done;
  }
  while (s.out.count) {
    whole('m', 0, s.out.front().data, s.out.front().size);
    s.out.pop();
  }
  stepData(s);
}

int32_t databaseCall(int32_t op, uint32_t arg, ArcLocal &msg) {
  std::lock_guard<std::mutex> l(lock);
  return g ? g->queue.call(op, arg, msg, true) : ARC_DATABASE_UNAVAILABLE;
}

bool request(const void *data, size_t size) {
  std::lock_guard<std::mutex> l(lock);
  if (!g || g->ask != State::Ask::Idle || !size || size > sizeof g->askData) return false;
  g->reply = {};
  g->askSeq = uint8_t((g->askSeq + 1) % 10);
  g->askSize = uint8_t(size);
  memcpy(g->askData, data, size);
  g->ask = State::Ask::Ready;
  return true;
}
bool answer(Reply &reply) {
  std::lock_guard<std::mutex> l(lock);
  if (!g) {
    reply = {};
    reply.status = -1;
    return true;
  }
  if (g->ask != State::Ask::Done) return false;
  reply = g->reply;
  g->ask = State::Ask::Idle;
  return true;
}
void entered(uint64_t instance) {
  std::lock_guard<std::mutex> l(lock);
  if (g) g->instance = instance;
}

const MatchWire kWire = {
    [](const uint8_t *data, int size) {
      std::lock_guard<std::mutex> l(lock);
      return g && size > 0 && g->out.push(data, size_t(size));
    },
    // Two seats are open while a game moves between instances: each takes its own.
    [](const uint8_t *id, uint8_t *data, int size) {
      std::lock_guard<std::mutex> l(lock);
      if (!g) return -1;
      int got = -1;
      for (int i = g->in.count; i > 0; --i) {  // once around, so the others keep their order
        const Packet p = g->in.front();
        g->in.pop();
        if (got < 0 && p.size <= size && p.size >= 8 && !memcmp(p.data, id, 8)) {
          memcpy(data, p.data, p.size);
          got = p.size;
        } else g->in.push(p.data, p.size);
      }
      return got;
    }};

}  // namespace arclet::studio_link
