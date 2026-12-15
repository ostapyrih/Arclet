#include "vm/vm.h"
#include <arclet/java_host.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <new>
#include <cstdlib>

namespace arclet::j2me {

namespace {
constexpr uint32_t kFree = 0xFFFFFFFFu;  // class word of a free block
constexpr uint32_t kMinBlock = 16;
#if defined(ARCLET_DEV_MODE) && !ARCLET_DEV_MODE
constexpr bool kProfile = false;
#else
constexpr bool kProfile = true;
#endif

inline uint32_t align8(uint32_t n) { return (n + 7) & ~7u; }

inline int64_t getL(const int32_t *p) { return int64_t((uint64_t(uint32_t(p[1])) << 32) | uint32_t(p[0])); }
inline void putL(int32_t *p, int64_t v) {
  p[0] = int32_t(uint32_t(uint64_t(v)));
  p[1] = int32_t(uint32_t(uint64_t(v) >> 32));
}
inline float getF(const int32_t *p) {
  float f;
  memcpy(&f, p, 4);
  return f;
}
inline void putF(int32_t *p, float f) { memcpy(p, &f, 4); }
inline double getD(const int32_t *p) {
  const int64_t b = getL(p);
  double d;
  memcpy(&d, &b, 8);
  return d;
}
inline void putD(int32_t *p, double d) {
  int64_t b;
  memcpy(&b, &d, 8);
  putL(p, b);
}
int32_t f2i(double v) {
  if (v != v) return 0;
  if (v >= 2147483647.0) return INT32_MAX;
  if (v <= -2147483648.0) return INT32_MIN;
  return int32_t(v);
}
int64_t f2l(double v) {
  if (v != v) return 0;
  if (v >= 9223372036854775807.0) return INT64_MAX;
  if (v <= -9223372036854775808.0) return INT64_MIN;
  return int64_t(v);
}
template <typename T>
int32_t cmpg(T a, T b, int nan) {
  if (a != a || b != b) return nan;
  return a < b ? -1 : (a > b ? 1 : 0);
}
uint32_t elemSize(char e) {
  switch (e) {
    case 'Z': case 'B': return 1;
    case 'C': case 'S': return 2;
    case 'J': case 'D': return 8;
    default: return 4;
  }
}
}  // namespace

void Vm::memcpy_(void *d, const void *s, size_t n) { memcpy(d, s, n); }

// ---------------------------------------------------------------- heap

bool Heap::init(uint32_t bytes) {
  uint8_t *m = static_cast<uint8_t *>(malloc(bytes));
  if (!m) return false;
  return init(std::vector<HeapChunk>{{m, bytes}});
}

bool Heap::init(const std::vector<HeapChunk> &chunks) {
  // Each piece starts on a page of the offset space; offset 0 stays unused (null).
  uint32_t base = 0;
  for (const HeapChunk &c : chunks) {
    const uint32_t size = c.size & ~7u;
    if (size < 64) {  // too small to be worth a piece
      free(c.mem);
      continue;
    }
    chunks_.push_back({c.mem, base, size});
    base = (base + size + (1u << kPageShift) - 1) & ~((1u << kPageShift) - 1);
  }
  vsize_ = base;
  page_.assign((vsize_ >> kPageShift) + 1, 0);
  for (const Piece &p : chunks_)
    for (uint32_t o = p.base; o < p.base + p.size; o += 1u << kPageShift)
      page_[o >> kPageShift] = reinterpret_cast<uintptr_t>(p.mem) - p.base;
  starts_.assign((vsize_ >> 8) + 1, 0);
  // One free block per piece, listed in order.
  uint32_t last = 0;
  for (const Piece &p : chunks_) {
    const uint32_t start = p.base ? p.base : 8;
    const uint32_t hdr[3] = {kFree, p.base + p.size - start, 0};
    memcpy(at(Ref(start)), hdr, 12);
    if (last) memcpy(at(Ref(last)) + 8, &start, 4);
    else free_ = start;
    last = start;
    size_ += p.size;
    free_bytes_ += hdr[1];
  }
  return free_ != 0 && size_ >= 64;
}

Heap::~Heap() {
  for (const Piece &p : chunks_) free(p.mem);
}

uint32_t Heap::largestBlock() const {
  uint32_t largest = 0;
  for (uint32_t b = free_; b;) {
    uint32_t info[2];  // block size, next free block
    memcpy(info, at(Ref(b)) + 4, sizeof info);
    largest = std::max(largest, info[0]);
    b = info[1];
  }
  return largest;
}

// Sparse, bounded method counters; keep the unlisted methods in one explicit
// overflow bucket. All mutations and reporting happen on the VM thread.
struct Vm::Profile {
  int32_t imageClass = kNone, pixels = kNone, alpha = kNone, mutableFlag = kNone;
  int32_t imageAsset = kNone, imageWidth = kNone, imageHeight = kNone;
  struct Row {
    int32_t method = kNone;
    uint32_t us = 0, bytes = 0, allocs = 0;
  };
  static constexpr unsigned capacity = 64;
  Row rows[capacity], other;
  struct Memory { uint32_t live = 0, objects = 0, allocated = 0; };
  Memory memory[6]{};
  static unsigned memoryGroup(char elem) {
    switch (elem) {
      case 0: return 0;
      case 'B': return 1;
      case 'C': return 2;
      case 'I': return 3;
      case 'L': return 4;
      default: return 5;
    }
  }
  Row *current = nullptr;
  uint32_t start = 0, since = 0, reclaimed = 0, collections = 0, gc_us = 0;

  Row *row(int32_t method) {
    unsigned slot = unsigned(method) % capacity;
    for (unsigned i = 0; i < capacity; i++, slot = (slot + 1) % capacity) {
      if (rows[slot].method == method) return &rows[slot];
      if (rows[slot].method == kNone) {
        rows[slot].method = method;
        return &rows[slot];
      }
    }
    return &other;
  }
};

void Vm::switchProfileMethod(int32_t method) {
  const uint32_t now = host_.micros();
  if (profile_->current) profile_->current->us += now - profile_->since;
  profile_->since = now;
  profile_method_ = method;
  profile_->current = method == kNone ? nullptr : profile_->row(method);
}

void Vm::pollProfile(bool final) {
  if (!kProfile || !host_.profileSession) return;
  const uint32_t session = host_.profileSession();
  if (session != profile_session_) {
    if (profile_) profile_->~Profile();
    std::free(profile_);
    profile_ = nullptr;
    profile_session_ = session;
    profile_method_ = kNone;
    if (session) {
      if (void *storage = std::malloc(sizeof(Profile))) profile_ = new (storage) Profile;
      if (profile_) {
        const char *image = "javax/microedition/lcdui/Image";
        profile_->imageClass = p_.findClass(image);
        profile_->pixels = p_.fieldSlot(image, "pixels");
        profile_->alpha = p_.fieldSlot(image, "alpha");
        profile_->mutableFlag = p_.fieldSlot(image, "mutable");
        profile_->imageAsset = p_.fieldSlot(image, "asset");
        profile_->imageWidth = p_.fieldSlot(image, "width");
        profile_->imageHeight = p_.fieldSlot(image, "height");
        profile_->start = host_.micros();
      }
      else host_.profileLog("[profile] java method counters unavailable: low RAM\n");
    }
  }
  if (!profile_ || (!final && host_.micros() - profile_->start < 1000000)) return;
  Profile &p = *profile_;
  uint64_t total = p.other.us;
  for (const auto &row : p.rows) total += row.us;
  host_.profileLog("[profile] java used=%u free=%u largest=%u capacity=%u gc=%u gc_us=%u reclaimed=%u\n",
                   heap_.size() - heap_.freeBytes(), heap_.freeBytes(), heap_.largestBlock(), heap_.size(),
                   p.collections, p.gc_us, p.reclaimed);
  // Walk between interpreter slices on the VM thread. These are occupied
  // blocks (including unreachable objects not yet collected), not GC roots.
  uint32_t mutablePixels = 0, immutablePixels = 0, masks = 0;
  uint32_t packedBytes = 0, unpackedBytes = 0;
  for (const auto &piece : heap_.chunks_) {
    for (uint32_t b = piece.base ? piece.base : 8; b < piece.base + piece.size;) {
      const auto cls = rd32(Ref(b));
      if (cls == kFree) {
        b += rd32(Ref(b + 4));
      } else {
        const uint32_t size = objectBytes(Ref(b));
        auto &group = p.memory[Profile::memoryGroup(p_.cls(cls).elem)];
        group.live += size;
        group.objects++;
        if (int32_t(cls) == p.imageClass && p.pixels != kNone && p.alpha != kNone && p.mutableFlag != kNone) {
          const Ref pixels = field(Ref(b), p.pixels), alpha = field(Ref(b), p.alpha);
          if (pixels) {
            if (field(Ref(b), p.mutableFlag)) mutablePixels += length(pixels);
            else immutablePixels += length(pixels);
          }
          if (alpha) masks += length(alpha);
          if (p.imageAsset != kNone && p.imageWidth != kNone && p.imageHeight != kNone) {
            const int32_t asset = field(Ref(b), p.imageAsset);
            if (asset >= -3 && asset < 0) {
              const uint32_t area = uint32_t(field(Ref(b), p.imageWidth)) * field(Ref(b), p.imageHeight);
              if (pixels && (-asset & 1)) {
                packedBytes += length(pixels);
                unpackedBytes += area;
              }
              if (alpha && (-asset & 2)) {
                packedBytes += length(alpha);
                unpackedBytes += area;
              }
            }
          }
        }
        b += size;
      }
    }
  }
  constexpr const char *groups[] = {"objects", "byte[]", "char[]", "int[]", "ref[]", "other_primitive[]"};
  if (p.imageClass != kNone)
    host_.profileLog("[profile] image_arrays mutable_pixel_bytes=%u immutable_pixel_bytes=%u alpha_bytes=%u\n",
                     mutablePixels, immutablePixels, masks);
  if (packedBytes)
    host_.profileLog("[profile] image_compression packed_bytes=%u original_bytes=%u\n", packedBytes, unpackedBytes);
  for (unsigned i = 0; i < 6; i++) {
    auto &g = p.memory[i];
    if (g.live || g.allocated)
      host_.profileLog("[profile] java_type=%s occupied=%u blocks=%u alloc_bytes=%u\n",
                       groups[i], g.live, g.objects, g.allocated);
    g = {};
  }
  // List the most expensive methods by time AND allocation volume without
  // flooding the UART with a line per allocation or bytecode instruction.
  auto print = [&](const Profile::Row &row) {
    unsigned tenth = total ? unsigned(row.us * 1000ULL / total) : 0;
    const MethodRec *m = row.method == kNone ? nullptr : &p_.method(row.method);
    host_.profileLog("[profile] method=%s%s%s%s vm_time=%u.%u%% us=%u alloc_bytes=%u allocs=%u\n",
                     m ? p_.className(m->cls) : "(unlisted)", m ? "." : "", m ? p_.name(m->name) : "",
                     m ? p_.name(m->desc) : "", tenth / 10, tenth % 10, row.us, row.bytes, row.allocs);
  };
  bool printed[Profile::capacity]{};
  for (bool by_bytes : {false, true}) {
    for (unsigned rank = 0; rank < 4; rank++) {
      unsigned best = Profile::capacity, max = 0;
      for (unsigned i = 0; i < Profile::capacity; i++) {
        const unsigned value = by_bytes ? p.rows[i].bytes : p.rows[i].us;
        if (!printed[i] && value > max) { best = i; max = value; }
      }
      if (!max) break;
      print(p.rows[best]);
      printed[best] = true;
    }
  }
  if (p.other.us || p.other.allocs) print(p.other);
  for (auto &row : p.rows) row = {};
  p.other = {};
  p.collections = p.reclaimed = p.gc_us = 0;
  p.start = host_.micros();
}

void Vm::profileAllocation(int32_t cls, uint64_t bytes, Ref result) {
  if (result) {
    const uint32_t size = std::max(align8(uint32_t(bytes)), kMinBlock);
    profile_->memory[Profile::memoryGroup(p_.cls(cls).elem)].allocated += size;
    if (profile_->current) {
      profile_->current->bytes += size;
      profile_->current->allocs++;
    }
  } else if (!result) {
    const MethodRec *m = profile_method_ == kNone ? nullptr : &p_.method(profile_method_);
    host_.profileLog("[profile] java OOM type=%s request=%llu free=%u largest=%u at=%s.%s%s\n", p_.className(cls),
                     (unsigned long long)bytes, heap_.freeBytes(), heap_.largestBlock(), m ? p_.className(m->cls) : "?",
                     m ? p_.name(m->name) : "?", m ? p_.name(m->desc) : "");
  }
}

Ref Heap::alloc(uint32_t bytes) {
  bytes = std::max(align8(bytes), kMinBlock);
  uint32_t prev = 0;
  uint32_t best = 0, best_prev = 0, best_size = UINT32_MAX, best_next = 0;
  for (uint32_t b = free_; b;) {
    uint32_t hdr[3];
    memcpy(hdr, at(Ref(b)), 12);
    const uint32_t size = hdr[1], next = hdr[2];
    if (size >= bytes && size < best_size) {
      best = b;
      best_prev = prev;
      best_size = size;
      best_next = next;
      if (size == bytes) break;
    }
    prev = b;
    b = next;
  }
  // Leave the larger contiguous regions available for arrays and screen
  // buffers, even if their chunks happen to come first in virtual memory.
  if (!best) return 0;
  const uint32_t b = best;
  uint32_t rest = best_size - bytes, link = best_next;
  if (rest >= kMinBlock) {  // split: the rest stays free
    const uint32_t r = b + bytes;
    const uint32_t h2[3] = {kFree, rest, best_next};
    memcpy(at(Ref(r)), h2, 12);
    link = r;
  } else if (rest) {  // an 8-byte gap: marked free so the heap stays walkable, not listed
    const uint32_t h2[2] = {kFree, rest};
    memcpy(at(Ref(b + bytes)), h2, 8);
    free_bytes_ -= rest;
  }
  if (best_prev) memcpy(at(Ref(best_prev)) + 8, &link, 4);
  else free_ = link;
  memset(at(Ref(b)), 0, bytes);
  setStart(b, true);
  free_bytes_ -= bytes;
  return Ref(b);
}

uint32_t Vm::objectBytes(Ref r) const {
  const int32_t c = classOf(r);
  const ClassRec &k = p_.cls(c);
  if (k.elem) return std::max(align8(8 + uint32_t(length(r)) * elemSize(k.elem)), kMinBlock);
  return std::max(align8(8 + k.slots * 4), kMinBlock);
}

Ref Vm::alloc(uint32_t bytes) {
  Ref r = heap_.alloc(bytes);
  if (!r) {
    collect();
    r = heap_.alloc(bytes);
    if (!r && host_.profileLog)
      host_.profileLog("[java] Java heap allocation %u B failed: %u B free, largest %u B\n",
                       unsigned(bytes), unsigned(heap_.freeBytes()), unsigned(heap_.largestBlock()));
  }
  return r;
}

void Vm::markFrom(Ref r, std::vector<Ref> &stack) {
  // During stop-the-world GC a set bit means a valid, not-yet-visited
  // object. Sweep identifies allocated blocks by their headers independently.
  if (!heap_.isObject(r)) return;
  heap_.setStart(uint32_t(r), false);
  stack.push_back(r);
}

void Vm::collect() {
  const uint32_t before = heap_.freeBytes();
  const uint32_t start = kProfile && profile_ ? host_.micros() : 0;
  std::vector<Ref> stack;
  stack.reserve(256);
  for (const Thread &t : threads_) {
    for (uint32_t i = 0; i < t.sp; i++) markFrom(t.stack[i], stack);  // conservative
    for (const Frame &f : t.frames) markFrom(f.sync, stack);
    markFrom(t.object, stack);
    markFrom(t.monitor, stack);
  }
  for (uint32_t i = 0; i < p_.statics(); i++)
    if (p_.staticIsRef(i)) markFrom(statics_[i], stack);
  for (Ref r : strings_) markFrom(r, stack);
  for (Ref r : class_objs_) markFrom(r, stack);
  for (Ref r : pins_) markFrom(r, stack);
  for (const Monitor &m : monitors_) markFrom(m.obj, stack);
  markFrom(pending_, stack);
  markFrom(oom_, stack);
  while (!stack.empty()) {
    const Ref r = stack.back();
    stack.pop_back();
    const ClassRec &k = p_.cls(classOf(r));
    const int32_t *d = reinterpret_cast<const int32_t *>(data(r));
    if (k.elem == 'L') {
      for (int32_t i = 0, n = length(r); i < n; i++) markFrom(d[i], stack);
    } else if (!k.elem) {
      const uint8_t *refs = p_.bytes(k.refs);
      for (uint32_t i = 0; i < k.slots; i++)
        if (refs[i]) markFrom(d[i], stack);
    }
  }
  // Sweep: walk every block, free the unmarked, merge neighbours into runs, rebuild the
  // free list. Runs under 16 bytes stay marked free but are not listed.
  uint32_t free_head = 0, last_listed = 0, total_free = 0, run = 0, run_size = 0;
  auto close_run = [&] {
    if (!run_size) return;
    if (run_size >= kMinBlock) {
      const uint32_t h[3] = {kFree, run_size, 0};
      memcpy(heap_.at(Ref(run)), h, 12);
      if (last_listed) memcpy(heap_.at(Ref(last_listed)) + 8, &run, 4);
      else free_head = run;
      last_listed = run;
      total_free += run_size;
    } else {
      const uint32_t h[2] = {kFree, run_size};
      memcpy(heap_.at(Ref(run)), h, 8);
    }
    run_size = 0;
  };
  for (const Heap::Piece &piece : heap_.chunks_) {
    for (uint32_t b = piece.base ? piece.base : 8; b < piece.base + piece.size;) {
      uint32_t cls;
      memcpy(&cls, heap_.at(Ref(b)), 4);
      uint32_t size;
      bool is_free;
      if (cls == kFree) {
        memcpy(&size, heap_.at(Ref(b)) + 4, 4);
        is_free = true;
      } else {
        size = objectBytes(Ref(b));
        is_free = heap_.isObject(Ref(b));
        heap_.setStart(b, !is_free);  // restore starts for survivors only
      }
      if (is_free) {
        if (!run_size) run = b;
        run_size += size;
      } else {
        close_run();
      }
      b += size;
    }
    close_run();  // runs never go on into the next piece
  }
  heap_.free_ = free_head;
  heap_.free_bytes_ = total_free;
  if (kProfile && profile_) {
    profile_->collections++;
    profile_->gc_us += host_.micros() - start;
    profile_->reclaimed += total_free - before;
  }
}

// ---------------------------------------------------------------- objects

Ref Vm::newObject(int32_t cls) {
  const uint32_t bytes = 8 + p_.cls(cls).slots * 4;
  const Ref r = alloc(bytes);
  if (kProfile && profile_) profileAllocation(cls, bytes, r);
  if (!r) {
    throwNew("java/lang/OutOfMemoryError");
    return 0;
  }
  const uint32_t c = uint32_t(cls);
  memcpy(heap_.at(r), &c, 4);
  return r;
}

Ref Vm::newArray(int32_t cls, int32_t n) {
  if (n < 0) {
    throwNew("java/lang/NegativeArraySizeException");
    return 0;
  }
  const uint64_t bytes = 8 + uint64_t(n) * elemSize(char(p_.cls(cls).elem));
  const Ref r = bytes < heap_.size() ? alloc(uint32_t(bytes)) : 0;
  if (kProfile && profile_) profileAllocation(cls, bytes, r);
  if (!r) {
    throwNew("java/lang/OutOfMemoryError");
    return 0;
  }
  const uint32_t h[2] = {uint32_t(cls), uint32_t(n)};
  memcpy(heap_.at(r), h, 8);
  return r;
}

Ref Vm::tryNewByteArray(int32_t n) {
  // An optional optimization must not trigger GC or throw on allocation failure.
  const int32_t cls = prim_array[4];
  const uint32_t bytes = 8 + uint32_t(n);
  const Ref r = n >= 0 && bytes < heap_.size() ? heap_.alloc(bytes) : 0;
  if (r) {
    if (kProfile && profile_) profileAllocation(cls, bytes, r);
    const uint32_t h[2] = {uint32_t(cls), uint32_t(n)};
    memcpy(heap_.at(r), h, sizeof h);
  }
  return r;
}

Ref Vm::newString(const std::u16string &s) {
  const Ref chars = newArray(prim_array[1], int32_t(s.size()));
  if (!chars) return 0;
  if (!s.empty()) memcpy(data(chars), s.data(), s.size() * 2);
  pins_.push_back(chars);
  const Ref str = newObject(string_class_);
  pins_.pop_back();
  if (str) field(str, string_value_) = chars;
  return str;
}

Ref Vm::newStringUtf8(const std::string &s) {
  std::u16string u;
  for (size_t i = 0; i < s.size();) {
    const uint8_t c = uint8_t(s[i]);
    uint32_t cp = c;
    int n = 0;
    if (c >= 0xF0) { cp = c & 7; n = 3; }
    else if (c >= 0xE0) { cp = c & 15; n = 2; }
    else if (c >= 0xC0) { cp = c & 31; n = 1; }
    i++;
    for (; n > 0 && i < s.size(); n--, i++) cp = (cp << 6) | (uint8_t(s[i]) & 0x3F);
    if (cp >= 0x10000) {
      cp -= 0x10000;
      u += char16_t(0xD800 + (cp >> 10));
      u += char16_t(0xDC00 + (cp & 0x3FF));
    } else {
      u += char16_t(cp);
    }
  }
  return newString(u);
}

std::u16string Vm::string(Ref s) {
  if (!s) return u"null";
  const Ref chars = field(s, string_value_);
  std::u16string u(size_t(length(chars)), 0);
  if (!u.empty()) memcpy(&u[0], data(chars), u.size() * 2);
  return u;
}

std::string Vm::stringUtf8(Ref s) {
  std::string out;
  const std::u16string u = string(s);
  for (size_t i = 0; i < u.size(); i++) {
    uint32_t c = u[i];
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < u.size() && u[i + 1] >= 0xDC00 && u[i + 1] < 0xE000) {
      c = 0x10000 + ((c - 0xD800) << 10) + (u[++i] - 0xDC00);
    }
    if (c < 0x80) {
      out += char(c);
    } else if (c < 0x800) {
      out += char(0xC0 | (c >> 6));
      out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out += char(0xE0 | (c >> 12));
      out += char(0x80 | ((c >> 6) & 0x3F));
      out += char(0x80 | (c & 0x3F));
    } else {
      out += char(0xF0 | (c >> 18));
      out += char(0x80 | ((c >> 12) & 0x3F));
      out += char(0x80 | ((c >> 6) & 0x3F));
      out += char(0x80 | (c & 0x3F));
    }
  }
  return out;
}

Ref Vm::stringConstant(uint32_t i) {
  if (!strings_[i]) {
    uint32_t n;
    const char16_t *t = p_.string(i, &n);
    strings_[i] = newString(std::u16string(t, n));
  }
  return strings_[i];
}

Ref Vm::classObject(int32_t cls) {
  if (!class_objs_[cls]) {
    const Ref o = newObject(class_class_);
    if (!o) return 0;
    field(o, class_id_) = cls;
    class_objs_[cls] = o;
  }
  return class_objs_[cls];
}

void Vm::throwNew(const char *cls, const char *msg) {
  if (strcmp(cls, "java/lang/OutOfMemoryError") == 0) {
    if (oom_) pending_ = oom_;
    else exit(ARC_JAVA_NO_MEMORY);
    return;
  }
  const int32_t c = p_.findClass(cls);
  if (c == kNone) {
    if (host_.out)
      for (const char *p = "fatal: no exception class\n"; *p; p++) host_.out(2, uint8_t(*p));
    exit(1);
    return;
  }
  Ref m = msg ? newStringUtf8(msg) : 0;
  if (pending_ || exit_) return;
  pins_.push_back(m);
  const Ref e = newObject(c);
  pins_.pop_back();
  if (!e) {
    return;
  }
  field(e, throwable_message_) = m;
  pending_ = e;
}

void Vm::exit(int code) {
  exit_ = true;
  exit_code_ = code;
}

// ---------------------------------------------------------------- setup

Vm::Vm(const Program &p, const Host &h, const Options &o) : p_(p), host_(h), opt_(o) {
  // Sample wall time once at launch. A later SNTP correction must not move
  // Java timers or elapsed-time calculations in this session.
  if (h.unix_time_ms && h.millis) {
    wall_start_ms_ = h.unix_time_ms();
    tick_start_ms_ = h.millis();
  }
  if (!(o.chunks.empty() ? heap_.init(o.heap_bytes) : heap_.init(o.chunks))) return;
  init_.assign(p.classCount(), 0);
  statics_.assign(p.statics(), 0);
  strings_.assign(p.header().n_strings, 0);
  class_objs_.assign(p.classCount(), 0);
  // natives by name: a library native without an implementation fails only when called
  natives_.assign(p.nativeCount(), nullptr);
  for (uint32_t i = 0; i < p.nativeCount(); i++)
    for (const NativeEntry &e : nativeTable())
      if (strcmp(e.name, p.nativeName(i)) == 0) natives_[i] = reinterpret_cast<NativeFn>(e.fn);
  static const char *kArr[8] = {"[Z", "[C", "[F", "[D", "[B", "[S", "[I", "[J"};
  for (int i = 0; i < 8; i++) prim_array[i] = p.findClass(kArr[i]);
  string_class_ = p.findClass("java/lang/String");
  class_class_ = p.findClass("java/lang/Class");
  thread_class_ = p.findClass("java/lang/Thread");
  const int32_t sv = p.fieldSlot("java/lang/String", "value"), tm = p.fieldSlot("java/lang/Throwable", "message");
  const int32_t ci = p.fieldSlot("java/lang/Class", "id"), tv = p.fieldSlot("java/lang/Thread", "vmThread");
  if (string_class_ == kNone || class_class_ == kNone || sv == kNone || tm == kNone || ci == kNone) return;
  string_value_ = uint32_t(sv);
  throwable_message_ = uint32_t(tm);
  class_id_ = uint32_t(ci);
  thread_vm_ = tv == kNone ? 0 : uint32_t(tv);
  const int32_t oom = p.findClass("java/lang/OutOfMemoryError");
  if (oom != kNone) oom_ = newObject(oom);
  ok_ = true;
}

Vm::~Vm() {
  if (profile_) profile_->~Profile();
  std::free(profile_);
  for (Thread &t : threads_) free(t.stack);
}

int64_t Vm::currentTimeMillis() const {
  const uint32_t now = host_.millis ? host_.millis() : 0;
  return wall_start_ms_ ? wall_start_ms_ + uint32_t(now - tick_start_ms_) : now;
}

// ---------------------------------------------------------------- threads and monitors

Ref Vm::threadObject(int32_t t) {
  Thread &th = threads_[size_t(t)];
  if (!th.object && thread_class_ != kNone) {
    th.object = newObject(thread_class_);  // the main thread gets one on first ask
    if (th.object) field(th.object, thread_vm_) = t + 1;
  }
  return th.object;
}

void Vm::startThread(Ref obj) {
  size_t slot = 1;  // slot zero is reserved for main
  while (slot < threads_.size() && threads_[slot].state != State::Done) ++slot;
  if (slot >= kMaxThreads) {
    throwNew("java/lang/OutOfMemoryError", "too many threads");
    return;
  }
  const int32_t entry = p_.findMethod(thread_class_, "entry", "()V");
  Thread t;
  if (entry == kNone) { throwNew("java/lang/LinkageError", "Thread.entry"); return; }
  if (!pushFrame(t, entry, 0)) {
    free(t.stack);
    return;
  }
  t.object = obj;
  t.stack[0] = obj;
  field(obj, thread_vm_) = int32_t(slot) + 1;
  if (slot == threads_.size()) threads_.push_back(std::move(t));
  else threads_[slot] = std::move(t);
}

void Vm::sleep(uint32_t ms) {
  Thread &t = threads_[size_t(cur_)];
  t.state = State::Sleeping;
  t.wake = host_.millis() + ms;
  yield_ = true;
}

bool Vm::monitorEnter(Thread &t, Ref obj) {
  const int32_t me = int32_t(&t - threads_.data());
  for (Monitor &m : monitors_) {
    if (m.obj != obj) continue;
    if (m.owner == me) {
      m.count++;
      return true;
    }
    if (m.count == 0) {
      m.owner = me;
      m.count = 1;
      return true;
    }
    t.state = State::Blocked;
    t.monitor = obj;
    return false;
  }
  monitors_.push_back({obj, me, 1});
  return true;
}

void Vm::monitorExit(Ref obj) {
  for (size_t i = 0; i < monitors_.size(); i++) {
    Monitor &m = monitors_[i];
    if (m.obj != obj) continue;
    if (m.count && --m.count == 0) {
      // drop it unless someone waits on this object
      bool used = false;
      for (const Thread &t : threads_)
        if (t.monitor == obj && t.state != State::Done) used = true;
      if (!used) monitors_.erase(monitors_.begin() + long(i));
    }
    return;
  }
}

bool Vm::monitorWait(Ref obj, int64_t ms) {
  Thread &t = threads_[size_t(cur_)];
  for (Monitor &m : monitors_) {
    if (m.obj == obj && m.owner == cur_ && m.count) {
      t.relock = m.count;
      m.count = 0;
      t.state = State::Waiting;
      t.monitor = obj;
      t.timed = ms > 0;
      t.wake = host_.millis() + uint32_t(ms > 0 ? ms : 0);
      yield_ = true;
      return true;
    }
  }
  throwNew("java/lang/IllegalMonitorStateException");
  return false;
}

bool Vm::notify(Ref obj, bool all) {
  bool owner = false;
  for (const Monitor &m : monitors_)
    if (m.obj == obj && m.owner == cur_ && m.count) owner = true;
  if (!owner) {
    throwNew("java/lang/IllegalMonitorStateException");
    return false;
  }
  for (Thread &t : threads_) {
    if (t.state == State::Waiting && t.monitor == obj) {
      t.state = State::Blocked;  // takes the monitor back when it is free
      if (!all) break;
    }
  }
  return true;
}

// ---------------------------------------------------------------- calls

bool Vm::pushFrame(Thread &t, int32_t method, uint32_t base) {
  const MethodRec &m = p_.method(method);
  const uint32_t top = base + std::max<uint32_t>(m.max_locals, m.args) + m.max_stack;
  if (top > opt_.stack_slots || t.frames.size() > 2000) {
    throwNew("java/lang/StackOverflowError");
    return false;
  }
  if (top > t.capacity || !t.stack) {
    const uint32_t capacity = std::min(opt_.stack_slots, std::max(top, std::max<uint32_t>(64, t.capacity * 2)));
    // Two scratch slots for native constructor chaining and exception delivery.
    const size_t bytes = (size_t(capacity) + 2) * sizeof(int32_t);
    auto *stack = static_cast<int32_t *>(realloc(t.stack, bytes));
    if (!stack) {
      if (host_.profileLog)
        host_.profileLog("[java] failure=native allocation stage=thread-stack bytes=%u\n", unsigned(bytes));
      throwNew("java/lang/OutOfMemoryError", "thread stack");
      return false;
    }
    t.stack = stack;
    t.capacity = capacity;
  }
  for (uint32_t i = base + m.args; i < base + m.max_locals; i++) t.stack[i] = 0;
  t.frames.push_back({method, 0, base, 0, kNone});
  t.sp = base + std::max<uint32_t>(m.max_locals, m.args);
  return true;
}

bool Vm::initClass(Thread &t, int32_t cls) {
  // Superclasses first: collect the chain that still needs it, push from the bottom.
  std::vector<int32_t> chain;
  for (int32_t c = cls; c != kNone; c = p_.cls(c).super) {
    if (init_[c] == 2) break;
    if (init_[c] == 3) {
      throwNew("java/lang/NoClassDefFoundError", p_.className(c));
      return false;
    }
    if (init_[c] == 1) break;  // running in this thread (recursion is allowed)
    chain.push_back(c);
  }
  bool pushed = false;
  for (int32_t c : chain) {
    init_[c] = 1;
    const ClassRec &k = p_.cls(c);
    const uint32_t *kc = p_.words(k.constants);
    for (uint32_t i = 0; i < k.n_constants * 4; i += 4) {
      const uint32_t slot = kc[i], tag = kc[i + 1], a = kc[i + 2], b = kc[i + 3];
      if (tag == CP_LONG || tag == CP_DOUBLE) {
        statics_[slot] = int32_t(b);
        statics_[slot + 1] = int32_t(a);
      } else if (tag == CP_STRING) {
        statics_[slot] = stringConstant(a);
      } else {
        statics_[slot] = int32_t(a);
      }
    }
    if (k.clinit == kNone) {
      init_[c] = 2;
      continue;
    }
    if (!pushFrame(t, k.clinit, t.sp)) return pushed;
    t.frames.back().init_class = c;
    pushed = true;
  }
  return pushed;
}

// Calls a method whose arguments are on top of the stack. True if execution goes on in
// the caller (a native ran), false if a new frame was pushed or an exception is pending.
bool Vm::invoke(Thread &t, int32_t mid) {
  const MethodRec &m = p_.method(mid);
  const uint32_t base = t.sp - m.args;
  if (m.flags & ACC_NATIVE) {
    if (m.native == kNone || !natives_[size_t(m.native)]) {
      std::string why = std::string(p_.className(m.cls)) + "." + p_.name(m.name) + p_.name(m.desc);
      throwNew("java/lang/LinkageError", ("no native " + why).c_str());
      return false;
    }
    int32_t ret[2] = {0, 0};
    if (kProfile && profile_) switchProfileMethod(mid);
    natives_[size_t(m.native)](*this, t.stack + base, ret);
    pins_.clear();
    if (pending_) return false;
    t.sp = base;
    if (m.ret == 'J' || m.ret == 'D') {
      t.stack[t.sp++] = ret[0];
      t.stack[t.sp++] = ret[1];
    } else if (m.ret != 'V') {
      t.stack[t.sp++] = ret[0];
    }
    return true;
  }
  if (!m.code_len) {
    throwNew("java/lang/AbstractMethodError", (std::string(p_.className(m.cls)) + "." + p_.name(m.name)).c_str());
    return false;
  }
  Ref sync = 0;
  if (m.flags & ACC_SYNCHRONIZED) {
    sync = (m.flags & ACC_STATIC) ? classObject(m.cls) : t.stack[base];
    if (!monitorEnter(t, sync)) return false;  // blocked: the call is made again later
  }
  if (!pushFrame(t, mid, base)) {
    if (sync) monitorExit(sync);
    return false;
  }
  t.frames.back().sync = sync;
  return false;
}

void Vm::uncaught(Thread &t, Ref e) {
  (void)t;
  std::string msg = std::string("Uncaught exception: ") + p_.className(classOf(e));
  const Ref m = field(e, throwable_message_);
  if (m) msg += ": " + stringUtf8(m);
  for (char &c : msg)
    if (c == '/') c = '.';
  msg += "\n";
  if (host_.out)
    for (char c : msg) host_.out(2, uint8_t(c));
}

// Throws pending_ in thread t: finds a handler or pops frames.
void Vm::unwind(Thread &t) {
  const Ref e = pending_;
  const int32_t ec = classOf(e);
  while (!t.frames.empty()) {
    Frame &f = t.frames.back();
    const MethodRec &m = p_.method(f.method);
    const uint32_t *hs = p_.words(m.handlers);
    for (uint32_t i = 0; i < m.n_handlers; i++) {
      const uint32_t start = hs[i * 4], end = hs[i * 4 + 1], hpc = hs[i * 4 + 2];
      const int32_t hc = int32_t(hs[i * 4 + 3]);
      if (f.pc >= start && f.pc < end && (hc == kNone || p_.isSubclass(ec, hc))) {
        f.pc = hpc;
        f.call_len = 0;
        t.sp = f.base + std::max<uint32_t>(m.max_locals, m.args);
        t.stack[t.sp++] = e;
        pending_ = 0;
        return;
      }
    }
    if (f.sync) monitorExit(f.sync);
    if (f.init_class != kNone) init_[f.init_class] = 3;
    t.sp = f.base;
    t.frames.pop_back();
  }
  pending_ = 0;
  uncaught(t, e);
  if (oom_ && p_.isSubclass(ec, classOf(oom_))) exit(ARC_JAVA_NO_MEMORY);
  else if (&t == &threads_[0]) exit_code_ = 1;
  t.state = State::Done;
}

int Vm::runMain(const std::string &cls) {
  if (!ok_) return 2;
  const int32_t c = p_.findClass(cls.c_str());
  const int32_t m = c == kNone ? kNone : p_.findMethod(c, "main", "([Ljava/lang/String;)V");
  if (m == kNone) return 2;
  pollProfile();
  Thread t;
  threads_.reserve(kMaxThreads);
  threads_.push_back(t);
  cur_ = 0;
  Thread &mt = threads_[0];
  const int32_t sarr = p_.findClass("[Ljava/lang/String;");
  if (!pushFrame(mt, m, 0)) return 2;
  mt.stack[0] = 0;
  mt.stack[0] = sarr == kNone ? 0 : newArray(sarr, 0);
  initClass(mt, c);

  for (;;) {
    pollProfile();
    if (exit_) break;
    // pick the next thread that can run
    const uint32_t now = host_.millis();
    int32_t next = kNone;
    uint32_t soonest = UINT32_MAX;
    bool alive = false;
    for (size_t k = 1; k <= threads_.size(); k++) {
      const size_t i = (size_t(cur_) + k) % threads_.size();
      Thread &th = threads_[i];
      if (th.state == State::Done) continue;
      alive = true;
      if ((th.state == State::Sleeping || (th.state == State::Waiting && th.timed)) && int32_t(now - th.wake) >= 0) {
        th.state = th.state == State::Sleeping ? State::Runnable : State::Blocked;
      }
      if (th.state == State::Blocked) {  // wants a monitor back (after wait) or for the first time
        bool taken = false;
        for (const Monitor &mo : monitors_)
          if (mo.obj == th.monitor && mo.count && mo.owner != int32_t(i)) taken = true;
        if (!taken) {
          if (th.relock) {
            bool found = false;
            for (Monitor &mo : monitors_)
              if (mo.obj == th.monitor) {
                mo.owner = int32_t(i);
                mo.count = th.relock;
                found = true;
              }
            if (!found) monitors_.push_back({th.monitor, int32_t(i), th.relock});
            th.relock = 0;
          }
          th.monitor = 0;
          th.state = State::Runnable;  // a monitorenter is re-run and now succeeds
        }
      }
      if (th.state == State::Sleeping || (th.state == State::Waiting && th.timed))
        soonest = std::min(soonest, th.wake - now);
      if (th.state == State::Runnable && next == kNone) next = int32_t(i);
    }
    if (!alive) break;
    if (next == kNone) {
      if (soonest == UINT32_MAX) break;  // deadlock: everyone waits forever
      if (host_.idle) host_.idle(soonest);
      continue;
    }
    cur_ = next;
    run(threads_[size_t(cur_)], opt_.slice);
    Thread &ran = threads_[size_t(cur_)];
    if (ran.state == State::Done) {
      free(ran.stack);
      ran = Thread{};
      ran.state = State::Done;
    }
    if (kProfile && profile_) switchProfileMethod(kNone);
  }
  pollProfile(true);
  for (Thread &th : threads_) free(th.stack);
  threads_.clear();
  return exit_code_;
}

// ---------------------------------------------------------------- the interpreter

void Vm::run(Thread &t, uint32_t budget) {
  yield_ = false;
  while (budget-- && !yield_ && !exit_) {
    if (pending_) {
      unwind(t);
      if (t.state == State::Done) return;
      continue;
    }
    if (t.frames.empty()) {
      t.state = State::Done;
      return;
    }
    Frame &f = t.frames.back();
    if (kProfile && profile_ && profile_method_ != f.method) switchProfileMethod(f.method);
    const MethodRec &m = p_.method(f.method);
    const uint32_t *ldc = p_.words(p_.cls(m.cls).ldc);
    const uint8_t *code = p_.code(m);
    int32_t *st = t.stack;
    int32_t *loc = st + f.base;
    uint32_t &sp = t.sp;
    const uint32_t pc = f.pc;
    const uint8_t op = code[pc];
    auto u1 = [&](uint32_t o) { return code[pc + o]; };
    auto s1 = [&](uint32_t o) { return int8_t(code[pc + o]); };
    auto u2 = [&](uint32_t o) { return uint16_t((code[pc + o] << 8) | code[pc + o + 1]); };
    auto s2 = [&](uint32_t o) { return int16_t(u2(o)); };
    auto s4 = [&](uint32_t o) {
      return int32_t((uint32_t(code[o]) << 24) | (uint32_t(code[o + 1]) << 16) | (uint32_t(code[o + 2]) << 8) | code[o + 3]);
    };
    auto next = [&](uint32_t n) { f.pc = pc + n; };
    auto jump = [&](int32_t off) { f.pc = uint32_t(int32_t(pc) + off); };
    auto npe = [&]() { throwNew("java/lang/NullPointerException"); };
    auto push_ = [&](int32_t x) { st[sp++] = x; };
#define POP() st[--sp]
#define PUSH(v) push_(int32_t(v))  // a call: the value is complete before sp moves
#define TOP st[sp - 1]

    // array access helpers: null and bounds checks
    auto arr = [&](Ref a, int32_t i, uint8_t *&p, uint32_t size) {
      if (!a) {
        npe();
        return false;
      }
      if (uint32_t(i) >= uint32_t(length(a))) {
        throwNew("java/lang/ArrayIndexOutOfBoundsException", std::to_string(i).c_str());
        return false;
      }
      p = data(a) + uint32_t(i) * size;
      return true;
    };

    switch (op) {
      case 0x00: next(1); break;  // nop
      case 0x01: PUSH(0); next(1); break;  // aconst_null
      case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08:
        PUSH(int32_t(op) - 3); next(1); break;  // iconst_m1..5
      case 0x09: case 0x0A: putL(st + sp, op - 0x09); sp += 2; next(1); break;  // lconst
      case 0x0B: case 0x0C: case 0x0D: putF(st + sp, float(op - 0x0B)); sp++; next(1); break;
      case 0x0E: case 0x0F: putD(st + sp, double(op - 0x0E)); sp += 2; next(1); break;
      case 0x10: PUSH(s1(1)); next(2); break;  // bipush
      case 0x11: PUSH(s2(1)); next(3); break;  // sipush
      case 0x12: PUSH(ldc[u1(1)]); next(2); break;  // ldc int/float
      case 0x13: PUSH(ldc[u2(1)]); next(3); break;
      case 0x14: {  // ldc2_w: table has high word first
        const uint16_t i = u2(1);
        PUSH(ldc[i + 1]);
        PUSH(ldc[i]);
        next(3);
        break;
      }
      case Q_LDC_STRING: case Q_LDC_W_STRING: {
        const uint32_t i = ldc[op == Q_LDC_STRING ? u1(1) : u2(1)];
        const Ref s = stringConstant(i);
        if (!s) break;
        PUSH(s);
        next(op == Q_LDC_STRING ? 2 : 3);
        break;
      }
      case Q_LDC_CLASS: case Q_LDC_W_CLASS: {
        const Ref c = classObject(int32_t(ldc[op == Q_LDC_CLASS ? u1(1) : u2(1)]));
        if (!c) break;
        PUSH(c);
        next(op == Q_LDC_CLASS ? 2 : 3);
        break;
      }
      // loads and stores
      case 0x15: case 0x17: case 0x19: PUSH(loc[u1(1)]); next(2); break;
      case 0x16: case 0x18: PUSH(loc[u1(1)]); PUSH(loc[u1(1) + 1]); next(2); break;
      case 0x1A: case 0x1B: case 0x1C: case 0x1D: PUSH(loc[op - 0x1A]); next(1); break;
      case 0x1E: case 0x1F: case 0x20: case 0x21: PUSH(loc[op - 0x1E]); PUSH(loc[op - 0x1E + 1]); next(1); break;
      case 0x22: case 0x23: case 0x24: case 0x25: PUSH(loc[op - 0x22]); next(1); break;
      case 0x26: case 0x27: case 0x28: case 0x29: PUSH(loc[op - 0x26]); PUSH(loc[op - 0x26 + 1]); next(1); break;
      case 0x2A: case 0x2B: case 0x2C: case 0x2D: PUSH(loc[op - 0x2A]); next(1); break;
      case 0x36: case 0x38: case 0x3A: loc[u1(1)] = POP(); next(2); break;
      case 0x37: case 0x39: loc[u1(1) + 1] = POP(); loc[u1(1)] = POP(); next(2); break;
      case 0x3B: case 0x3C: case 0x3D: case 0x3E: loc[op - 0x3B] = POP(); next(1); break;
      case 0x3F: case 0x40: case 0x41: case 0x42: loc[op - 0x3F + 1] = POP(); loc[op - 0x3F] = POP(); next(1); break;
      case 0x43: case 0x44: case 0x45: case 0x46: loc[op - 0x43] = POP(); next(1); break;
      case 0x47: case 0x48: case 0x49: case 0x4A: loc[op - 0x47 + 1] = POP(); loc[op - 0x47] = POP(); next(1); break;
      case 0x4B: case 0x4C: case 0x4D: case 0x4E: loc[op - 0x4B] = POP(); next(1); break;
      // array loads
      case 0x2E: case 0x30: case 0x32: {  // iaload faload aaload
        const int32_t i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 4)) break;
        int32_t v;
        memcpy(&v, p, 4);
        PUSH(v);
        next(1);
        break;
      }
      case 0x2F: case 0x31: {  // laload daload
        const int32_t i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 8)) break;
        memcpy(st + sp, p, 8);
        sp += 2;
        next(1);
        break;
      }
      case 0x33: {  // baload (byte and boolean)
        const int32_t i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 1)) break;
        PUSH(int8_t(*p));
        next(1);
        break;
      }
      case 0x34: case 0x35: {  // caload saload
        const int32_t i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 2)) break;
        uint16_t v;
        memcpy(&v, p, 2);
        PUSH(op == 0x34 ? int32_t(v) : int32_t(int16_t(v)));
        next(1);
        break;
      }
      // array stores
      case 0x4F: case 0x51: {  // iastore fastore
        const int32_t v = POP(), i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 4)) break;
        memcpy(p, &v, 4);
        next(1);
        break;
      }
      case 0x50: case 0x52: {  // lastore dastore
        sp -= 2;
        int32_t v[2] = {st[sp], st[sp + 1]};
        const int32_t i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 8)) break;
        memcpy(p, v, 8);
        next(1);
        break;
      }
      case 0x53: {  // aastore
        const Ref v = POP();
        const int32_t i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 4)) break;
        if (v && !p_.isSubclass(classOf(v), p_.cls(classOf(a)).elem_class)) {
          throwNew("java/lang/ArrayStoreException");
          break;
        }
        memcpy(p, &v, 4);
        next(1);
        break;
      }
      case 0x54: {  // bastore
        const int32_t v = POP(), i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 1)) break;
        *p = uint8_t(p_.cls(classOf(a)).elem == 'Z' ? (v & 1) : v);
        next(1);
        break;
      }
      case 0x55: case 0x56: {  // castore sastore
        const int32_t v = POP(), i = POP();
        const Ref a = POP();
        uint8_t *p;
        if (!arr(a, i, p, 2)) break;
        const uint16_t s = uint16_t(v);
        memcpy(p, &s, 2);
        next(1);
        break;
      }
      // stack
      case 0x57: sp--; next(1); break;
      case 0x58: sp -= 2; next(1); break;
      case 0x59: st[sp] = st[sp - 1]; sp++; next(1); break;
      case 0x5A: {  // dup_x1
        const int32_t a = st[sp - 1], b = st[sp - 2];
        st[sp - 2] = a; st[sp - 1] = b; st[sp] = a; sp++;
        next(1);
        break;
      }
      case 0x5B: {  // dup_x2
        const int32_t a = st[sp - 1], b = st[sp - 2], c = st[sp - 3];
        st[sp - 3] = a; st[sp - 2] = c; st[sp - 1] = b; st[sp] = a; sp++;
        next(1);
        break;
      }
      case 0x5C: st[sp] = st[sp - 2]; st[sp + 1] = st[sp - 1]; sp += 2; next(1); break;  // dup2
      case 0x5D: {  // dup2_x1
        const int32_t a = st[sp - 1], b = st[sp - 2], c = st[sp - 3];
        st[sp - 3] = b; st[sp - 2] = a; st[sp - 1] = c; st[sp] = b; st[sp + 1] = a; sp += 2;
        next(1);
        break;
      }
      case 0x5E: {  // dup2_x2
        const int32_t a = st[sp - 1], b = st[sp - 2], c = st[sp - 3], d = st[sp - 4];
        st[sp - 4] = b; st[sp - 3] = a; st[sp - 2] = d; st[sp - 1] = c; st[sp] = b; st[sp + 1] = a; sp += 2;
        next(1);
        break;
      }
      case 0x5F: std::swap(st[sp - 1], st[sp - 2]); next(1); break;
      // int arithmetic (wrapping)
      case 0x60: sp--; TOP = int32_t(uint32_t(TOP) + uint32_t(st[sp])); next(1); break;
      case 0x64: sp--; TOP = int32_t(uint32_t(TOP) - uint32_t(st[sp])); next(1); break;
      case 0x68: sp--; TOP = int32_t(uint32_t(TOP) * uint32_t(st[sp])); next(1); break;
      case 0x6C: case 0x70: {  // idiv irem
        const int32_t b = POP(), a = POP();
        if (b == 0) {
          throwNew("java/lang/ArithmeticException", "/ by zero");
          break;
        }
        if (a == INT32_MIN && b == -1) PUSH(op == 0x6C ? a : 0);
        else PUSH(op == 0x6C ? a / b : a % b);
        next(1);
        break;
      }
      case 0x74: TOP = int32_t(0u - uint32_t(TOP)); next(1); break;
      case 0x78: sp--; TOP = int32_t(uint32_t(TOP) << (st[sp] & 31)); next(1); break;
      case 0x7A: sp--; TOP = TOP >> (st[sp] & 31); next(1); break;
      case 0x7C: sp--; TOP = int32_t(uint32_t(TOP) >> (st[sp] & 31)); next(1); break;
      case 0x7E: sp--; TOP &= st[sp]; next(1); break;
      case 0x80: sp--; TOP |= st[sp]; next(1); break;
      case 0x82: sp--; TOP ^= st[sp]; next(1); break;
      case 0x84: loc[u1(1)] = int32_t(uint32_t(loc[u1(1)]) + uint32_t(int32_t(s1(2)))); next(3); break;  // iinc
      // long arithmetic
      case 0x61: case 0x65: case 0x69: case 0x6D: case 0x71: case 0x7F: case 0x81: case 0x83: {
        sp -= 2;
        const uint64_t b = uint64_t(getL(st + sp));
        const uint64_t a = uint64_t(getL(st + sp - 2));
        uint64_t r = 0;
        switch (op) {
          case 0x61: r = a + b; break;
          case 0x65: r = a - b; break;
          case 0x69: r = a * b; break;
          case 0x7F: r = a & b; break;
          case 0x81: r = a | b; break;
          case 0x83: r = a ^ b; break;
          default: {  // ldiv lrem
            const int64_t sa = int64_t(a), sb = int64_t(b);
            if (sb == 0) break;
            if (sa == INT64_MIN && sb == -1) r = op == 0x6D ? a : 0;
            else r = uint64_t(op == 0x6D ? sa / sb : sa % sb);
          }
        }
        if ((op == 0x6D || op == 0x71) && b == 0) {
          throwNew("java/lang/ArithmeticException", "/ by zero");
          break;
        }
        putL(st + sp - 2, int64_t(r));
        next(1);
        break;
      }
      case 0x75: putL(st + sp - 2, int64_t(0ull - uint64_t(getL(st + sp - 2)))); next(1); break;
      case 0x79: case 0x7B: case 0x7D: {  // lshl lshr lushr
        const int32_t s = POP() & 63;
        const int64_t a = getL(st + sp - 2);
        int64_t r = op == 0x79 ? int64_t(uint64_t(a) << s) : op == 0x7B ? a >> s : int64_t(uint64_t(a) >> s);
        putL(st + sp - 2, r);
        next(1);
        break;
      }
      // float / double arithmetic
      case 0x62: case 0x66: case 0x6A: case 0x6E: case 0x72: {
        const float b = getF(st + sp - 1), a = getF(st + sp - 2);
        float r = op == 0x62 ? a + b : op == 0x66 ? a - b : op == 0x6A ? a * b : op == 0x6E ? a / b : fmodf(a, b);
        sp--;
        putF(st + sp - 1, r);
        next(1);
        break;
      }
      case 0x63: case 0x67: case 0x6B: case 0x6F: case 0x73: {
        const double b = getD(st + sp - 2), a = getD(st + sp - 4);
        double r = op == 0x63 ? a + b : op == 0x67 ? a - b : op == 0x6B ? a * b : op == 0x6F ? a / b : fmod(a, b);
        sp -= 2;
        putD(st + sp - 2, r);
        next(1);
        break;
      }
      case 0x76: putF(st + sp - 1, -getF(st + sp - 1)); next(1); break;
      case 0x77: putD(st + sp - 2, -getD(st + sp - 2)); next(1); break;
      // conversions
      case 0x85: { const int32_t v = POP(); putL(st + sp, v); sp += 2; next(1); break; }  // i2l
      case 0x86: { const int32_t v = POP(); putF(st + sp, float(v)); sp++; next(1); break; }
      case 0x87: { const int32_t v = POP(); putD(st + sp, double(v)); sp += 2; next(1); break; }
      case 0x88: { sp -= 2; PUSH(int32_t(getL(st + sp))); next(1); break; }  // l2i
      case 0x89: { sp -= 2; putF(st + sp, float(getL(st + sp))); sp++; next(1); break; }
      case 0x8A: { putD(st + sp - 2, double(getL(st + sp - 2))); next(1); break; }
      case 0x8B: { TOP = f2i(getF(st + sp - 1)); next(1); break; }  // f2i
      case 0x8C: { const float v = getF(st + sp - 1); sp--; putL(st + sp, f2l(v)); sp += 2; next(1); break; }
      case 0x8D: { const float v = getF(st + sp - 1); sp--; putD(st + sp, v); sp += 2; next(1); break; }
      case 0x8E: { sp -= 2; PUSH(f2i(getD(st + sp))); next(1); break; }  // d2i
      case 0x8F: { putL(st + sp - 2, f2l(getD(st + sp - 2))); next(1); break; }
      case 0x90: { sp -= 2; putF(st + sp, float(getD(st + sp))); sp++; next(1); break; }
      case 0x91: TOP = int8_t(TOP); next(1); break;
      case 0x92: TOP = uint16_t(TOP); next(1); break;
      case 0x93: TOP = int16_t(TOP); next(1); break;
      // comparisons
      case 0x94: {  // lcmp
        sp -= 4;
        const int64_t a = getL(st + sp), b = getL(st + sp + 2);
        PUSH(a < b ? -1 : (a > b ? 1 : 0));
        next(1);
        break;
      }
      case 0x95: case 0x96: {  // fcmpl fcmpg
        sp -= 2;
        PUSH(cmpg(getF(st + sp), getF(st + sp + 1), op == 0x95 ? -1 : 1));
        next(1);
        break;
      }
      case 0x97: case 0x98: {  // dcmpl dcmpg
        sp -= 4;
        PUSH(cmpg(getD(st + sp), getD(st + sp + 2), op == 0x97 ? -1 : 1));
        next(1);
        break;
      }
      // branches
      case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: {
        const int32_t v = POP();
        const bool c = op == 0x99 ? v == 0 : op == 0x9A ? v != 0 : op == 0x9B ? v < 0 : op == 0x9C ? v >= 0 : op == 0x9D ? v > 0 : v <= 0;
        if (c) jump(s2(1));
        else next(3);
        break;
      }
      case 0x9F: case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: case 0xA6: {
        const int32_t b = POP(), a = POP();
        const bool c = (op == 0x9F || op == 0xA5) ? a == b : (op == 0xA0 || op == 0xA6) ? a != b : op == 0xA1 ? a < b : op == 0xA2 ? a >= b : op == 0xA3 ? a > b : a <= b;
        if (c) jump(s2(1));
        else next(3);
        break;
      }
      case 0xC6: case 0xC7: {  // ifnull ifnonnull
        const int32_t v = POP();
        if ((v == 0) == (op == 0xC6)) jump(s2(1));
        else next(3);
        break;
      }
      case 0xA7: jump(s2(1)); break;  // goto
      case 0xC8: jump(s4(pc + 1)); break;  // goto_w
      case 0xA8: PUSH(pc + 3); jump(s2(1)); break;  // jsr
      case 0xC9: PUSH(pc + 5); jump(s4(pc + 1)); break;
      case 0xA9: f.pc = uint32_t(loc[u1(1)]); break;  // ret
      case 0xAA: {  // tableswitch
        const uint32_t p = (pc + 4) & ~3u;
        const int32_t v = POP(), lo = s4(p + 4), hi = s4(p + 8);
        jump(v < lo || v > hi ? s4(p) : s4(p + 12 + uint32_t(v - lo) * 4));
        break;
      }
      case 0xAB: {  // lookupswitch (sorted keys: binary search)
        const uint32_t p = (pc + 4) & ~3u;
        const int32_t v = POP(), n = s4(p + 4);
        int32_t lo = 0, hi = n - 1, off = s4(p);
        while (lo <= hi) {
          const int32_t mid = (lo + hi) / 2, key = s4(p + 8 + uint32_t(mid) * 8);
          if (key == v) {
            off = s4(p + 12 + uint32_t(mid) * 8);
            break;
          }
          if (key < v) lo = mid + 1;
          else hi = mid - 1;
        }
        jump(off);
        break;
      }
      // returns
      case 0xAC: case 0xAD: case 0xAE: case 0xAF: case 0xB0: case 0xB1: {
        const int n = (op == 0xAD || op == 0xAF) ? 2 : op == 0xB1 ? 0 : 1;
        int32_t v[2] = {0, 0};
        for (int i = n - 1; i >= 0; i--) v[i] = POP();
        if (f.sync) monitorExit(f.sync);
        if (f.init_class != kNone) init_[f.init_class] = 2;
        sp = f.base;
        t.frames.pop_back();
        for (int i = 0; i < n; i++) PUSH(v[i]);
        if (t.frames.empty()) {
          t.state = State::Done;
          return;
        }
        Frame &caller = t.frames.back();
        caller.pc += caller.call_len;
        caller.call_len = 0;
        break;
      }
      // fields
      case Q_GETSTATIC: case Q_GETSTATIC2: case Q_PUTSTATIC: case Q_PUTSTATIC2: {
        const uint16_t slot = u2(1);
        const int32_t owner = p_.staticOwner(slot);
        if (init_[owner] != 2 && init_[owner] != 1) {
          if (initClass(t, owner) || pending_) break;
        }
        if (op == Q_GETSTATIC) PUSH(statics_[slot]);
        else if (op == Q_GETSTATIC2) { PUSH(statics_[slot]); PUSH(statics_[slot + 1]); }
        else if (op == Q_PUTSTATIC) statics_[slot] = POP();
        else { statics_[slot + 1] = POP(); statics_[slot] = POP(); }
        next(3);
        break;
      }
      case Q_GETFIELD: {
        const Ref o = TOP;
        if (!o) { npe(); break; }
        TOP = field(o, u2(1));
        next(3);
        break;
      }
      case Q_GETFIELD2: {
        const Ref o = TOP;
        if (!o) { npe(); break; }
        memcpy(st + sp - 1, &field(o, u2(1)), 8);
        sp++;
        next(3);
        break;
      }
      case Q_PUTFIELD: {
        const int32_t v = st[sp - 1];
        const Ref o = st[sp - 2];
        if (!o) { npe(); break; }
        field(o, u2(1)) = v;
        sp -= 2;
        next(3);
        break;
      }
      case Q_PUTFIELD2: {
        const Ref o = st[sp - 3];
        if (!o) { npe(); break; }
        memcpy(&field(o, u2(1)), st + sp - 2, 8);
        sp -= 3;
        next(3);
        break;
      }
      // calls
      case Q_INVOKESTATIC: case Q_INVOKEDIRECT: case Q_INVOKEVIRTUAL: case Q_INVOKEINTERFACE: case Q_INVOKESELECTOR: {
        int32_t target;
        const uint16_t operand = u2(1);
        const uint32_t len = op == Q_INVOKEINTERFACE ? 5 : 3;
        if (op == Q_INVOKESTATIC) {
          target = operand;
          const int32_t owner = p_.method(target).cls;
          if (init_[owner] != 2 && init_[owner] != 1) {
            if (initClass(t, owner) || pending_) break;
          }
        } else {
          const uint32_t args = op == Q_INVOKEDIRECT || op == Q_INVOKEVIRTUAL ? p_.method(operand).args
                                                                              : p_.selectorArgs(operand);
          if (op == Q_INVOKEDIRECT) {
            target = operand;
            if (!st[sp - args]) { npe(); break; }
          } else if (op == Q_INVOKEVIRTUAL) {
            const MethodRec &sm = p_.method(operand);
            const Ref recv = st[sp - sm.args];
            if (!recv) { npe(); break; }
            target = int32_t(p_.words(p_.cls(classOf(recv)).vtable)[sm.vindex]);
          } else {
            const Ref recv = st[sp - args];
            if (!recv) { npe(); break; }
            const ClassRec &rc = p_.cls(classOf(recv));
            const uint32_t *bs = p_.words(rc.by_selector);  // (selector, method) pairs, sorted
            int32_t lo = 0, hi = int32_t(rc.n_by_selector) - 1;
            target = kNone;
            while (lo <= hi) {
              const int32_t mid = (lo + hi) / 2;
              if (bs[mid * 2] == operand) { target = int32_t(bs[mid * 2 + 1]); break; }
              if (bs[mid * 2] < operand) lo = mid + 1;
              else hi = mid - 1;
            }
            if (target == kNone) {
              throwNew("java/lang/AbstractMethodError", p_.selector(operand));
              break;
            }
          }
        }
        // pc stays at the call (exception handlers are found by it); it moves on return
        f.call_len = uint8_t(len);
        if (invoke(t, target)) {  // a native: done already
          if (chain_method_ != kNone) {  // it asked for a follow-up call (a constructor)
            const int32_t cm = chain_method_;
            chain_method_ = kNone;
            st[sp++] = chain_arg_;
            if (!invoke(t, cm) && pending_) t.frames.back().call_len = 0;
            break;
          }
          Frame &caller = t.frames.back();
          caller.pc += caller.call_len;
          caller.call_len = 0;
        } else if (t.state == State::Blocked || pending_) {
          t.frames.back().call_len = 0;  // a pending throw or a blocked call is made again
          if (t.state == State::Blocked) yield_ = true;
        }
        break;
      }
      // objects
      case Q_NEW: {
        const int32_t c = u2(1);
        if (init_[c] != 2 && init_[c] != 1) {
          if (initClass(t, c) || pending_) break;
        }
        const Ref o = newObject(c);
        if (!o) break;
        PUSH(o);
        next(3);
        break;
      }
      case 0xBC: {  // newarray
        const uint8_t type = u1(1);
        if (type < 4 || type > 11) { throwNew("java/lang/LinkageError"); break; }
        const Ref a = newArray(prim_array[type - 4], TOP);
        if (!a) break;
        TOP = a;
        next(2);
        break;
      }
      case Q_ANEWARRAY: {
        const Ref a = newArray(u2(1), TOP);
        if (!a) break;
        TOP = a;
        next(3);
        break;
      }
      case Q_MULTIANEWARRAY: {
        const int dims = u1(3);
        int32_t counts[255];
        for (int i = dims - 1; i >= 0; i--) counts[i] = POP();
        // builds level by level; the outer array is pinned while inner ones are made
        struct Builder {
          Vm &vm;
          Ref make(int32_t cls, const int32_t *n, int dims) {
            const Ref a = vm.newArray(cls, n[0]);
            if (!a || dims == 1) return a;
            vm.pins_.push_back(a);
            const int32_t inner = vm.p_.cls(cls).elem_class;
            for (int32_t i = 0; i < n[0]; i++) {
              const Ref s = make(inner, n + 1, dims - 1);
              if (!s) return 0;
              reinterpret_cast<int32_t *>(vm.data(a))[i] = s;
            }
            return a;
          }
        } b{*this};
        const size_t pins = pins_.size();
        bool bad = false;
        for (int i = 0; i < dims; i++) if (counts[i] < 0) bad = true;
        if (bad) { throwNew("java/lang/NegativeArraySizeException"); break; }
        const Ref a = b.make(u2(1), counts, dims);
        pins_.resize(pins);
        if (!a) break;
        PUSH(a);
        next(4);
        break;
      }
      case 0xBE: {  // arraylength
        const Ref a = TOP;
        if (!a) { npe(); break; }
        TOP = length(a);
        next(1);
        break;
      }
      case 0xBF: {  // athrow
        const Ref e = POP();
        if (!e) { npe(); break; }
        pending_ = e;
        break;
      }
      case Q_CHECKCAST: {
        const Ref o = TOP;
        if (o && !p_.isSubclass(classOf(o), u2(1))) {
          std::string n = std::string(p_.className(classOf(o))) + " cannot be cast to " + p_.className(u2(1));
          for (char &c : n) if (c == '/') c = '.';
          throwNew("java/lang/ClassCastException", n.c_str());
          break;
        }
        next(3);
        break;
      }
      case Q_INSTANCEOF: {
        const Ref o = TOP;
        TOP = o && p_.isSubclass(classOf(o), u2(1)) ? 1 : 0;
        next(3);
        break;
      }
      case 0xC2: {  // monitorenter
        const Ref o = TOP;
        if (!o) { npe(); break; }
        if (!monitorEnter(t, o)) {
          yield_ = true;  // blocked: run again when the monitor is free
          break;
        }
        sp--;
        next(1);
        break;
      }
      case 0xC3: {  // monitorexit
        const Ref o = POP();
        if (!o) { npe(); break; }
        monitorExit(o);
        next(1);
        break;
      }
      case 0xC4: {  // wide
        const uint8_t w = u1(1);
        const uint16_t i = u2(2);
        switch (w) {
          case 0x15: case 0x17: case 0x19: PUSH(loc[i]); break;
          case 0x16: case 0x18: PUSH(loc[i]); PUSH(loc[i + 1]); break;
          case 0x36: case 0x38: case 0x3A: loc[i] = POP(); break;
          case 0x37: case 0x39: loc[i + 1] = POP(); loc[i] = POP(); break;
          case 0x84: loc[i] = int32_t(uint32_t(loc[i]) + uint32_t(int32_t(s2(4)))); next(6); continue;
          case 0xA9: f.pc = uint32_t(loc[i]); continue;
          default: throwNew("java/lang/LinkageError", "bad wide"); continue;
        }
        next(4);
        break;
      }
      default:
        throwNew("java/lang/LinkageError", ("bad opcode " + std::to_string(op)).c_str());
    }
#undef POP
#undef PUSH
#undef TOP
    // a throw from a call keeps pc at the call, so the handler search sees it
  }
}

}  // namespace arclet::j2me
