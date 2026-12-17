#include "system/java_host.h"
#include "system/system_app.h"
#include <algorithm>
#include <new>
#include <reent.h>
#include "midp/midp.h"
#include "vm/vm.h"

using namespace arclet::j2me;
// First words of the module data segment: a tag and the byte count that
// stays mapped read-only in flash. The rest (and bss) is writable RAM.
asm(".section .arc.xip,\"a\"\n.long 0x31504958\n.long __arc_writable_offset\n.previous");

namespace {
const ArcJavaHost *host;
const SystemApi *sys;
char output[202];
size_t used;
void flush() {
  output[used] = 0;
  host->log("[java] %s\n", output);
  used = 0;
}
}

// The module's C and C++ libraries use the game's allocator, never a second
// libc heap. The OS can reclaim everything even when the game task is stopped.
extern "C" void *malloc(size_t n) { return host->allocate(n); }
extern "C" void free(void *p) { if (p) host->release(p); }
extern "C" void *realloc(void *p, size_t n) { return host->resize(p, n); }
extern "C" double strtod(const char *s, char **end) { return host->parse_double(s, end); }
extern "C" int *__errno() { static int value; return &value; }
extern "C" _reent *__getreent() { static _reent r = _REENT_INIT(r); return &r; }
extern "C" void __assert_func(const char *, int, const char *, const char *) { abort(); }
extern "C" void abort() { host->fail(); __builtin_unreachable(); }
[[noreturn]] static void noMemory() {
  if (host->size >= offsetof(ArcJavaHost, heap_chunk) && host->fail_memory) host->fail_memory();
  abort();
}
void *operator new(size_t n) { if (void *p = malloc(n ? n : 1)) return p; noMemory(); }
void operator delete(void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }

// These libstdc++ failure paths normally construct and throw exceptions. The
// freestanding runtime has no unwinder: leave the session through its host.
namespace std {
void __throw_bad_alloc() { noMemory(); }
void __throw_bad_array_new_length() { noMemory(); }
void __throw_length_error(const char *) { abort(); }
void __throw_logic_error(const char *) { abort(); }
void __throw_out_of_range(const char *) { abort(); }
void __throw_out_of_range_fmt(const char *, ...) { abort(); }
}

extern "C" void *__cxa_allocate_exception(size_t) { abort(); }
extern "C" void __cxa_throw(void *, void *, void (*)(void *)) { abort(); }
extern "C" void *__cxa_begin_catch(void *) { abort(); }
extern "C" void __cxa_end_catch() {}
extern "C" void __cxa_rethrow() { abort(); }
extern "C" void _Unwind_Resume(void *) { abort(); }
extern "C" int __gxx_personality_v0(...) { abort(); }

extern "C" int game_main(const SystemApi *api) {
  sys = api;
  const auto *app = static_cast<const ArcSystemApi *>(sys->system_app());
  constexpr size_t required_app = offsetof(ArcSystemApi, java_host) +
                                  sizeof(ArcSystemApi::java_host);
  if (!app || app->size < required_app || !app->java_host ||
      app->java_host->size < offsetof(ArcJavaHost, fail_memory)) return -1;
  host = app->java_host;
  Program program;
  if (!program.open(host->image, host->image_size)) {
    host->log("[java] failure=image incompatible or invalid\n");
    return -1;
  }
  MidpHost midp;
  const ArcCaps &caps = *sys->caps();
  midp.color = caps.display_class == ARC_DISPLAY_COLOR;
  midp.width = midp.color ? std::min<int>(240, caps.display_w) : 128;
  midp.height = midp.color ? std::min<int>(240, caps.display_h) : 64;
  midp.configureDisplay(program);
  midp.font = [](int s) { return sys->font_builtin(s == 0 ? ARC_FONT_SMALL : s == 2 ? ARC_FONT_LARGE : ARC_FONT_MAIN); };
  midp.next_event = host->next_event;
  midp.buttons = host->buttons;
  midp.should_exit = [] { return sys->should_exit() != 0; };
  midp.present = host->present;
  if (host->size >= offsetof(ArcJavaHost, png_scratch) + sizeof(host->png_scratch))
    midp.png_scratch = host->png_scratch;
  midp.vibrate = [](int ms) { if (sys->rumble) sys->rumble(ms); };
  midp.rms_capacity = kRmsCapacity;
  midp.rms_load = [](void *p, uint32_t n) {
    const auto result = sys->named_save_read("rms", 0, p, n);
    return result == ARC_SAVE_ENOTFOUND ? 0 : result;
  };
  midp.rms_store = [](const void *p, uint32_t n) {
    const auto result = arc_save_write(sys, "rms", p, n);
    return result == 0 ? int32_t(n) : result;
  };
  Host h;
  h.millis = sys->millis;
  if (host->size >= offsetof(ArcJavaHost, unix_time_ms) + sizeof(host->unix_time_ms))
    h.unix_time_ms = host->unix_time_ms;
  h.idle = sys->delay_ms;
  h.micros = sys->micros;
  h.profileSession = host->profile_session;
  h.profileLog = host->log;
  h.out = [](int, uint8_t c) {
    if (c == '\n') flush();
    else { output[used++] = char(c); if (used == sizeof(output) - 1) flush(); }
  };
  Vm::Options options;
  options.heap_bytes = 0;
  options.stack_slots = 1024;
  uint32_t heap = 0;
  if (host->size >= offsetof(ArcJavaHost, png_scratch) && host->heap_chunk) {
    while (heap < 4 * 1024 * 1024) {
      uint32_t size = 0;
      auto *chunk = host->heap_chunk(4 * 1024 * 1024 - heap, &size);
      if (!chunk) break;
      options.chunks.push_back({chunk, size});
      heap += size;
    }
  } else {
    uint32_t available, largest;
    for (;;) {
      host->memory(&available, &largest);
      // Give Java arrays the largest spans first. Taking a temporary 16 KiB
      // allocation here used to bisect one of the few spans left after TLS.
      constexpr uint32_t nativeBudget = 31 * 1024;
      if (available <= nativeBudget) break;
      uint32_t size = std::min({available - nativeBudget, largest, uint32_t(4 * 1024 * 1024) - heap}) & ~7u;
      if (size < 2048) break;
      auto *chunk = static_cast<uint8_t *>(malloc(size));
      if (!chunk) break;
      options.chunks.push_back({chunk, size});
      heap += size;
    }
  }
  host->log("[java] heap %u KB in %u chunks, screen %dx%d %s\n", unsigned(heap / 1024),
            unsigned(options.chunks.size()), midp.width, midp.height, midp.color ? "colour" : "mono");
  if (!heap) {
    host->log("[java] failure=heap setup: no usable segment\n");
    return ARC_JAVA_NO_MEMORY;
  }
  Vm vm(program, h, options);
  vm.user = &midp;
  if (!vm.ready()) {
    host->log("[java] failure=VM initialization\n");
    return -1;
  }
  const int result = vm.runMain("com/arclet/midp/Main");
  if (used) flush();
  if (result == ARC_JAVA_NO_MEMORY) host->log("[java] failure=OutOfMemoryError\n");
  return result;
}
