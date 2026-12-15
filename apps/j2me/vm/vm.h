// The Java machine: heap with a mark-sweep collector, green threads with monitors, and the
// interpreter for linked programs (program.h). Portable: the host supplies time and output.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "vm/program.h"

namespace arclet::j2me {

class Vm;
// A native method: args are the argument slots (`this` first), ret gets up to two slots.
// It may throw with vm.throwNew(); allocations it keeps across another allocation must be
// pinned (vm.pin) or they can be collected.
using NativeFn = void (*)(Vm &vm, int32_t *args, int32_t *ret);

const std::vector<NativeEntry> &nativeTable();  // natives.cpp

struct Host {
  uint32_t (*millis)() = nullptr;
  void (*idle)(uint32_t ms) = nullptr;      // nothing to run for ms
  void (*out)(int fd, uint8_t b) = nullptr;  // System.out (1) and System.err (2)
  uint32_t (*profileSession)() = nullptr;
  uint32_t (*micros)() = nullptr;
  void (*profileLog)(const char *format, ...) = nullptr;
  int64_t (*unix_time_ms)() = nullptr;
};

using Ref = int32_t;  // heap offset, 0 = null

// The Java heap: one or more pieces of memory (a chip's RAM is often split into regions,
// none big enough alone) behind one space of offsets. A reference is an offset into that
// space; a page table turns it into an address. No object crosses a piece.
struct HeapChunk {
  uint8_t *mem;   // malloc'ed; the heap frees it
  uint32_t size;
};

class Heap {
 public:
  bool init(uint32_t bytes);                         // one piece
  bool init(const std::vector<HeapChunk> &chunks);  // takes ownership of the pieces
  ~Heap();
  // Returns 0 when there is no room (the VM then collects and tries again).
  Ref alloc(uint32_t bytes);
  uint8_t *at(Ref r) const { return reinterpret_cast<uint8_t *>(page_[uint32_t(r) >> kPageShift] + uint32_t(r)); }
  bool isObject(int32_t v) const {
    return v >= 8 && uint32_t(v) < vsize_ && !(v & 7) && (starts_[uint32_t(v) >> 8] >> ((uint32_t(v) >> 3) & 31) & 1);
  }
  uint32_t size() const { return size_; }
  uint32_t freeBytes() const { return free_bytes_; }
  uint32_t largestBlock() const;
  size_t chunks() const { return chunks_.size(); }

 private:
  friend class Vm;
  static constexpr uint32_t kPageShift = 12;
  struct Piece {
    uint8_t *mem;
    uint32_t base, size;  // offsets [base, base + size)
  };
  std::vector<Piece> chunks_;
  std::vector<uintptr_t> page_;  // per 4 KB page: address of offset 0 as if the piece went there
  uint32_t size_ = 0, vsize_ = 0, free_bytes_ = 0;
  uint32_t free_ = 0;  // first free block, 0 = none
  std::vector<uint32_t> starts_;  // one bit per 8 bytes; cleared temporarily on marking
  void setStart(uint32_t off, bool on) {
    const uint32_t w = off >> 8, bit = 1u << ((off >> 3) & 31);
    if (on) starts_[w] |= bit;
    else starts_[w] &= ~bit;
  }
};

class Vm {
 public:
  struct Options {
    uint32_t heap_bytes = 256 * 1024;
    std::vector<HeapChunk> chunks;  // if given: the heap is these pieces (heap_bytes unused)
    uint32_t stack_slots = 4096;  // per thread
    uint32_t slice = 2000;        // instructions before switching threads
  };

  Vm(const Program &p, const Host &h, const Options &o);
  ~Vm();
  bool ready() const { return ok_; }

  // Runs static void main(String[]) of the named class until every thread has ended or
  // exit() was called. Returns the exit code (1 after an uncaught exception in main).
  int runMain(const std::string &cls);

  // ---- for natives
  const Program &program() const { return p_; }
  Heap &heap() { return heap_; }
  const Host &host() const { return host_; }
  int64_t currentTimeMillis() const;
  int32_t classOf(Ref r) const { return int32_t(rd32(r)); }
  int32_t length(Ref r) const { return int32_t(rd32(r + 4)); }
  uint8_t *data(Ref r) const { return heap_.at(r) + 8; }  // fields or array elements
  int32_t &field(Ref r, uint32_t slot) { return reinterpret_cast<int32_t *>(data(r))[slot]; }
  Ref newObject(int32_t cls);
  Ref newArray(int32_t cls, int32_t n);
  Ref tryNewByteArray(int32_t n);
  Ref newString(const std::u16string &s);
  Ref newStringUtf8(const std::string &s);
  std::u16string string(Ref s);
  std::string stringUtf8(Ref s);
  Ref classObject(int32_t cls);
  void throwNew(const char *cls, const char *msg = nullptr);
  void pin(Ref r) { pins_.push_back(r); }
  // After the native returns, call this method with `arg` as its only argument (used by
  // Class.newInstance to run the constructor). The native's own result stays below it.
  void callAfter(int32_t method, Ref arg) {
    chain_method_ = method;
    chain_arg_ = arg;
  }
  void exit(int code);
  void collect();
  // Threads
  int32_t currentThread() const { return cur_; }
  Ref threadObject(int32_t t);
  void startThread(Ref thread_obj);
  void sleep(uint32_t ms);
  void yieldNow() { yield_ = true; }
  bool monitorWait(Ref obj, int64_t ms);  // false: IllegalMonitorStateException thrown
  bool notify(Ref obj, bool all);
  void *user = nullptr;        // the host's own context (MIDP: MidpHost)
  int32_t prim_array[8] = {};  // [Z [C [F [D [B [S [I [J, by newarray's atype - 4

 private:
  struct Frame {
    int32_t method;
    uint32_t pc;
    uint32_t base;           // locals start, in stack slots
    Ref sync = 0;            // monitor to release on return
    int32_t init_class = kNone;
    uint8_t call_len = 0;    // length of the call being made; pc moves past it on return
  };
  enum class State : uint8_t { Runnable, Sleeping, Waiting, Blocked, Done };
  struct Thread {
    int32_t *stack = nullptr;
    uint32_t capacity = 0;
    uint32_t sp = 0;  // next free slot
    std::vector<Frame> frames;
    Ref object = 0;   // java.lang.Thread
    State state = State::Runnable;
    uint32_t wake = 0;      // Sleeping / timed Waiting
    bool timed = false;
    Ref monitor = 0;        // Waiting / Blocked on
    uint32_t relock = 0;    // monitor count to take back after wait
  };
  struct Monitor {
    Ref obj;
    int32_t owner;
    uint32_t count;
  };

  const Program &p_;
  Host host_;
  int64_t wall_start_ms_ = 0;
  uint32_t tick_start_ms_ = 0;
  Options opt_;
  Heap heap_;
  bool ok_ = false;
  std::vector<uint8_t> init_;  // per class: 0 not yet, 1 running, 2 done, 3 failed
  std::vector<int32_t> statics_;
  std::vector<Ref> strings_;   // string constants, made on first use
  std::vector<Ref> class_objs_;
  std::vector<Thread> threads_;
  std::vector<Monitor> monitors_;
  std::vector<Ref> pins_;
  std::vector<NativeFn> natives_;
  int32_t cur_ = 0;
  Ref pending_ = 0;  // exception being thrown
  int32_t chain_method_ = kNone;
  Ref chain_arg_ = 0;
  bool yield_ = false, exit_ = false;
  int exit_code_ = 0;
  Ref oom_ = 0;  // reusable throwable even when the heap is exhausted
  uint32_t string_value_ = 0, throwable_message_ = 0, class_id_ = 0, thread_vm_ = 0;
  int32_t string_class_ = kNone, class_class_ = kNone, thread_class_ = kNone;

  uint32_t rd32(Ref r) const {
    uint32_t v;
    memcpy_(&v, heap_.at(r), 4);
    return v;
  }
  static void memcpy_(void *d, const void *s, size_t n);
  uint32_t objectBytes(Ref r) const;
  Ref alloc(uint32_t bytes);
  struct Profile;
  Profile *profile_ = nullptr;
  uint32_t profile_session_ = 0;
  int32_t profile_method_ = kNone;
  void pollProfile(bool final = false);
  void switchProfileMethod(int32_t method);
  void profileAllocation(int32_t cls, uint64_t bytes, Ref result);
  Ref stringConstant(uint32_t i);
  bool pushFrame(Thread &t, int32_t method, uint32_t base);
  bool initClass(Thread &t, int32_t cls);  // true if frames were pushed (re-run the instruction)
  bool invoke(Thread &t, int32_t method);
  void unwind(Thread &t);
  void run(Thread &t, uint32_t budget);
  static constexpr size_t kMaxThreads = 32;  // threads_ never reallocates while one runs
  bool monitorEnter(Thread &t, Ref obj);
  void monitorExit(Ref obj);
  void markFrom(Ref r, std::vector<Ref> &stack);
  void uncaught(Thread &t, Ref e);
};

}  // namespace arclet::j2me
