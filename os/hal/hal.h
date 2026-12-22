// Arclet HAL: what the kernel needs from a chip, and nothing else (spec 3.5).
// The kernel, the drivers and the launcher only include os/hal/*.h; each port
// (os/port/<chip>/) implements these functions. Today: esp32 (ESP32 and ESP32-S3).
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <atomic>

namespace arclet::hal {

// ---- time, randomness, console
uint32_t millis();
uint32_t micros();
uint64_t micros64();
void delayMs(uint32_t ms);
uint32_t random32();
void log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));  // serial console, no newline added
void logV(const char *fmt, va_list args);
int consoleRead();  // next byte from the console, -1 if none
bool consoleReadExact(uint8_t *data, size_t len);  // binary upload; fails after 5s without data
int consoleCommand();  // next command byte; arguments and binary transfers use consoleRead
void consoleBoot(bool allowed);  // sample the one-boot developer flag before starting the kernel; not allowed: say why
bool consoleEnabled();

// ---- chip
enum Arch : uint8_t {  // must match ARC_ARCH_* in arc_format.h
  kArchXtensaEsp32 = 1,
  kArchXtensaEsp32s3 = 2,
  kArchRiscv32 = 3,
  kArchHost = 0x7F,
};
Arch arch();
const char *chipName();
uint32_t flashSize();
void reboot();

// ---- memory
// Game code: executable RAM. Writes go through writeExec (some chips only take
// 32-bit stores there, some need a data-bus alias).
void *allocExec(size_t bytes);
void writeExec(void *dst, const void *src, size_t bytes);  // bytes % 4 == 0
uint32_t readExecWord(const void *at);
void freeExec(void *p);
void *allocData(size_t bytes);  // internal RAM, byte-addressable
void *allocExternal(size_t bytes);
uint32_t largestExternal();
void *allocDma(size_t bytes);   // reachable by peripheral DMA
void freeMem(void *p);
struct MemInfo {
  uint32_t exec_free, data_free, data_largest, psram_free;
  uint32_t psram_total = 0;
};
MemInfo memInfo();
#ifdef ARCLET_STUDIO_QEMU
void runtimeMemory(const char *stage);
#endif
void profileTasksBegin();
void profileTasksReport();
void profileTasksEnd();
#if defined(ESP_PLATFORM) && ARCLET_DEV_MODE
// Called by the loop task only, with a string literal. A new launch replaces
// the previous launch's checkpoints, retaining the boot measurements.
void profileLoopHeap(const char *stage, bool new_launch = false);
#else
inline void profileLoopHeap(const char *, bool = false) {}
#endif

// ---- tasks and synchronisation (an RTOS underneath, one or two cores)
constexpr int kCoreSystem = 0;  // display, input, audio, radio, network and the game watchdog
constexpr int kCoreGame = 1;    // launcher and game task; single-core builds map both to 0
constexpr int kPrioGame = 3, kPrioDisplay = 5, kPrioAudio = 7;
// Equals, for single-core builds: a launcher that redraws without a pause must not stop the
// network, nor a TLS handshake or a signature the menu. With two cores they do not meet.
constexpr int kPrioLauncher = 2, kPrioNetwork = kPrioLauncher;
// A TLS handshake is seconds of arithmetic on the display's core, and servers give up on slow
// ones (Cloudflare after 15 s). While one runs, a colour display draws fewer frames.
inline std::atomic<int> handshakes{0};
struct Handshake {
  Handshake() { ++handshakes; }
  ~Handshake() { --handshakes; }
  Handshake(const Handshake &) = delete;
  Handshake &operator=(const Handshake &) = delete;
};
struct Task;
using TaskFn = void (*)(void *);
Task *taskSpawn(const char *name, TaskFn fn, void *arg, uint32_t stack_bytes, int prio, int core);
void taskSuspend(Task *t);
void taskResume(Task *t);
void taskDelete(Task *t);  // nullptr deletes the calling task
void taskSuspendSelf();
// Run a short callback at the caller's priority on the game core and wait
// for it to finish. The caller must outrank the game task.
bool taskCallOnGameCore(TaskFn fn, void *arg);
int taskSelfPriority();
void taskSetSelfPriority(int prio);
uint32_t taskPc(Task *t);  // where a suspended task stopped (debugging); 0 if unknown
uint32_t taskStackFree(Task *t);  // minimum unused stack in bytes, at any time of its life

struct Sem;
Sem *semBinary(bool given);
Sem *semCounting(uint32_t max, uint32_t initial);
Sem *mutexNew();
constexpr uint32_t kForever = 0xFFFFFFFFu;
bool semTake(Sem *s, uint32_t timeout_ms);
void semGive(Sem *s);
void semGiveFromIsr(Sem *s);
void semDelete(Sem *s);

// Periodic callback in a system context (not an ISR), e.g. the 1 kHz input sampler.
void timerPeriodic(const char *name, uint32_t period_us, void (*fn)(void *), void *arg);

// ---- crash record: survives a panic / watchdog reset, not a power cycle (spec 5.3)
void crashSet(const char *game_id);
void crashClear();
const char *crashTake();  // at boot: the game that crashed the last run, or nullptr

// ---- sound output (the mixer is portable: engine/mixer)
enum class AudioKind : uint8_t {
  NONE,          // no speaker: tones are still timed
  PIEZO,         // square wave on one pin (channel 0 only)
  DAC_INTERNAL,  // on-chip DAC into an amplifier
  I2S,           // I2S amplifier such as MAX98357A
};
struct AudioOutput {
  AudioKind kind;
  int8_t pin;   // PIEZO: output; DAC: 25/26; I2S: data out
  int8_t bclk;  // I2S only
  int8_t ws;    // I2S only
  int8_t enable;  // amplifier enable / shutdown pin, driven high while sound is on; -1 = none
  bool stereo = false;  // two speakers or headphones; otherwise the mixer makes one channel
};
bool audioBegin(const AudioOutput &o);  // also starts the 1 kHz mixer control timer
const char *audioName();

// ---- power
void batteryBegin();
int batteryPercent();  // -1 = unknown
bool externalPower();  // USB power is connected (the battery may be charging); false = no or unknown
#if defined(ARCLET_STUDIO_QEMU) && defined(ARCLET_STUDIO_S3)
bool studioBatteryFull();  // The host explicitly reports full on external power.
#endif

}  // namespace arclet::hal
