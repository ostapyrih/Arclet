#include "kernel/playtime.h"
#include "hal/play_log.h"
#include "hal/hal.h"
#include "hal/storage.h"
#include "profiles.h"
#include <cstring>

namespace arclet::playtime {
namespace {
namespace log = hal::playlog;
// Keep the active file inline on LittleFS. Long plain append files cross the
// inline limit and copy/erase data blocks when fsync commits each append.
constexpr uint8_t chunk = 64, tickMark = 0xa5;
constexpr uint8_t none = 0xff;
constexpr char hex[] = "0123456789abcdef";
struct Header {
  uint8_t magic[4] = {'P','L','Y',2};
  uint8_t scope[16], session[16];
  char game[28];
  uint32_t version;
  uint16_t base;  // earlier committed minutes, from previous chunks
  uint8_t slot, reserved;
  uint32_t crc;
};
static_assert(sizeof(Header) == 76 && offsetof(Header, crc) == 72);
struct Record {
  Header header{};
  uint8_t file = none;
  uint16_t minutes = 0;
};
struct Timer {
  Record active{};
  uint32_t last = 0, remainder = 0;
  bool armed = false, started = false, stalled = false;
} timer;
Record fallback;  // one volatile overflow; do not overwrite an unsent record
bool pendingRam = false;
bool checked[Profiles::limit]{};
bool dirty[Profiles::limit] = {true,true,true,true};

uint32_t checksum(const Header &h) {
  uint32_t crc = 0xffffffffu;
  const auto *p = reinterpret_cast<const uint8_t *>(&h);
  for (size_t i = 0; i < offsetof(Header, crc); ++i) {
    crc ^= p[i];
    for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
  }
  return ~crc;
}
std::string encode(const uint8_t *in) {
  std::string result(32, '0');
  for (int i = 0; i < 16; ++i) {
    result[2*i] = hex[in[i] >> 4];
    result[2*i+1] = hex[in[i] & 15];
  }
  return result;
}
bool decode(const std::string &s, uint8_t *out) {
  if (s.size() != 32 || s.find_first_not_of(hex) != std::string::npos) return false;
  for (int i = 0; i < 16; ++i)
    out[i] = uint8_t((strchr(hex,s[2*i])-hex)*16 + (strchr(hex,s[2*i+1])-hex));
  return true;
}
bool validID(const char *str) {
  // Native/J2ME manifests allow 27 characters plus NUL.
  return *str && strspn(str,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == strlen(str);
}
std::string scopeFor(int slot) {
  return hal::kv::getStr(Profiles::key("aid_clock", slot).c_str(),"");
}

bool recover(int slot, uint8_t file, Record &r) {
  uint8_t data[sizeof(Header)+chunk+1];  // detect overlong files
  const auto n = log::read(slot,file,data,sizeof data);
  if (n < int(sizeof(Header)) || n >= int(sizeof data)) return false;
  memcpy(&r.header,data,sizeof(Header));
  const auto &h = r.header;
  if (memcmp(h.magic,"PLY\2",4) || h.slot!=slot || h.crc!=checksum(h) ||
      h.game[sizeof h.game-1] || !validID(h.game) || h.version > 0xffffff ||
      h.base % chunk || unsigned(h.base) + n - sizeof(Header) > 65535) return false;
  // LittleFS commits the old or the new file. Defensively stop at a bad
  // marker if unexpected bytes are ever found; do not credit anything after.
  unsigned i = sizeof(Header);
  while (i < unsigned(n) && data[i] == tickMark) ++i;
  r.file = file;
  r.minutes = h.base+i-sizeof(Header);
  return true;
}

bool recoverSlot(int p, uint8_t slot, Record &r) {
  Record a, b;
  const bool hasA = recover(p,2*slot,a);
  const bool hasB = recover(p,2*slot+1,b);
  if (!hasA && !hasB) return false;
  // A pair always belongs to one session. Never merge inconsistent records.
  if (hasA && hasB && memcmp(a.header.session,b.header.session,sizeof a.header.session)) return false;
  r = hasB && (!hasA || b.minutes>a.minutes) ? b : a;
  return true;
}

bool unlinkSlot(int p, uint8_t authoritative) {
  // Retire the older lane first. Any reset before deleting the newest one
  // retries the same count/id; an older lane can never resurrect afterwards.
  return log::remove(p,authoritative^1) && log::remove(p,authoritative);
}

bool storeStart(Record &r) {
  const int p = r.header.slot;
  if (!log::admit(p)) return false;
  for (uint8_t file = 0; file < 2*log::slots; file+=2) {
    uint8_t byte;
    const int a = log::read(p,file,&byte,1), b = log::read(p,file^1,&byte,1);
    // A cut while creating a previously absent lane can leave a zero-length
    // file. Reusing an empty lane is safe only when its peer is also absent/empty.
    if ((a!=log::missing && a!=0) || (b!=log::missing && b!=0)) continue;
    if (!log::replace(p,file,&r.header,sizeof(Header))) return false;
    r.file = file;
    return true;
  }
  return false;
}

bool checkpoint(Record &r) {
  if (r.minutes == 65535) return false;
  if (r.file != none) {
    if (r.minutes-r.header.base == chunk) {
      // Only after 64 full checkpoint bytes, carry their verified count
      // forward in a CRC header in the other lane. The original lane is
      // not changed, so a failed/truncated rollover preserves its progress.
      auto h = r.header;
      h.base = r.minutes;
      h.crc = checksum(h);
      uint8_t next[sizeof h+1];
      memcpy(next,&h,sizeof h);
      next[sizeof h] = tickMark;
      if (!log::replace(h.slot,r.file^1,next,sizeof next)) return false;
      r.file ^= 1;
      r.header = h;
    } else if (!log::append(r.header.slot,r.file,tickMark)) return false;
  }
  ++r.minutes;
  return true;
}

void retire(int slot, const std::string &scope, const std::string &ack) {
  auto obsolete = [&](const Record &r) {
    return r.header.slot == slot && (encode(r.header.scope) != scope || encode(r.header.session) == ack);
  };
  if (pendingRam && obsolete(fallback)) pendingRam = false;
  if (!log::available()) return;
  for (uint8_t i=0;i<log::slots;++i) {
    Record r;
    if (recoverSlot(slot,i,r) && obsolete(r)) unlinkSlot(slot,r.file);
  }
}
}

void begin(int slot, const std::string &game, uint32_t version) {
  timer = {};
  auto &h = timer.active.header;
  if (slot < 0 || slot >= Profiles::limit || game.empty() || game.size() >= sizeof h.game ||
      strlen(game.c_str()) != game.size() || !validID(game.c_str()) || version > 0xffffff ||
      hal::kv::getStr(Profiles::key("aid_token",slot).c_str(),"").empty() ||
      !decode(scopeFor(slot),h.scope)) return;
  h.slot = slot;
  h.version = version;
  memcpy(h.game,game.data(),game.size());
  for (size_t i = 0; i < sizeof h.session; i += 4) {
    uint32_t random = hal::random32();  // idempotency value, never a credential
    memcpy(h.session+i,&random,4);
  }
  h.crc = checksum(h);
  checked[slot] = false;  // fresh home response before any report
  dirty[slot] = true;
  if (!storeStart(timer.active)) {
    if (pendingRam) {
      hal::log("[play] journal and fallback full/unavailable; this session is not timed\n");
      return;
    }
    hal::log("[play] journal unavailable or full; this session is RAM only\n");
  }
  timer.armed = true;
}

void tick(uint32_t now, bool paused) {
  if (!timer.armed || timer.stalled) return;
  const uint32_t delta = now-timer.last;
  timer.last = now;
  if (!timer.started) { timer.started = true; return; }
  if (paused) return;
  timer.remainder += delta;
  while (timer.remainder >= 60000) {
    timer.remainder -= 60000;
    if (checkpoint(timer.active)) continue;
    timer.stalled = true;  // preserve already committed prefix, no hot-loop retries
    break;
  }
}

void finish() {
  if (timer.armed && !timer.started && timer.active.file != none)
    unlinkSlot(timer.active.header.slot,timer.active.file); // no game entry
  if (timer.armed && timer.started && timer.active.file == none) {
    fallback = timer.active;
    pendingRam = true;
  }
  if (timer.stalled) hal::log("[play] checkpoint unavailable; retaining saved minutes\n");
  timer = {};
}

void forget(int slot) {
  checked[slot] = false;
  dirty[slot] = true;
  if (pendingRam && fallback.header.slot == slot) pendingRam = false;
  // A deliberate local privacy/profile purge can remove any bytes owned by
  // that profile, even a damaged file that cannot be parsed for upload.
  if (log::available()) for (uint8_t file=0;file<2*log::slots;++file)
    log::remove(slot,file);
}

void prepare(int slot, identity::Request &q) {
  if (timer.armed || !checked[slot] || !dirty[slot] ||
      q.op != identity::Op::Sync || q.action != "home") return;
  const auto scope = scopeFor(slot);
  auto pick = [&](const Record &r) {
    if (r.header.slot != slot || scope != encode(r.header.scope)) return false;
    q.play = std::make_shared<identity::PlayReport>(identity::PlayReport{
      r.header.game,scope,encode(r.header.session),r.header.version,r.minutes});
    return true;
  };
  if (log::available()) for (uint8_t i=0;i<log::slots;++i) {
    Record r;
    if (recoverSlot(slot,i,r)) {
      // If the initial sync reported an ambiguous write error, RAM may
      // retain a later count for the same session than the recovered lane.
      if (pendingRam && r.minutes < fallback.minutes &&
          !memcmp(r.header.session,fallback.header.session,sizeof r.header.session) &&
          pick(fallback)) return;
      if (pick(r)) return;
    }
  }
  if (!pendingRam || !pick(fallback)) dirty[slot] = false;
}

void complete(int slot, const identity::Reply &reply, const std::string &sent) {
  if (reply.status != 200 || reply.playScope.empty() || reply.playScope != scopeFor(slot)) {
    checked[slot] = false;
    return;
  }
  const bool exact = !sent.empty() && sent == reply.playAck;
  if (dirty[slot] && (!checked[slot] || exact || reply.playScope == "off"))
    retire(slot,reply.playScope,exact ? sent : std::string{});
  if (reply.playScope == "off") dirty[slot] = false;
  checked[slot] = reply.playScope != "off";
}
}
