#include "audio/tone.h"

#include <Arduino.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace arclet::audio {

namespace {
// --- Output backends: the only board-specific part. Timing below is shared,
// so games behave the same with any output, or with none.
struct Backend {
  const char *name;
  bool (*begin)(const AudioOutput &out);
  void (*set)(uint32_t hz);  // 0 = silence
};

int8_t g_ledc_pin = -1;
bool ledcBegin(const AudioOutput &out) {
  if (out.pin < 0 || !ledcAttach(out.pin, 1000, 10)) return false;
  g_ledc_pin = out.pin;
  ledcWriteTone(g_ledc_pin, 0);
  return true;
}
void ledcSet(uint32_t hz) { ledcWriteTone(g_ledc_pin, hz); }

bool noneBegin(const AudioOutput &) { return true; }
void noneSet(uint32_t) {}

constexpr Backend kNone = {"none", noneBegin, noneSet};
constexpr Backend kLedc = {"piezo (LEDC)", ledcBegin, ledcSet};

// --- Sequencer state; guarded by g_lock.
const Backend *g_out = &kNone;
bool g_muted = false;
SemaphoreHandle_t g_lock = nullptr;
esp_timer_handle_t g_timer = nullptr;
const uint16_t *g_seq = nullptr;   // sequence start (for repeat)
const uint16_t *g_next = nullptr;  // next pair in the sequence
bool g_playing = false;

struct Lock {
  Lock() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_lock); }
};

void output(uint32_t hz) {
  hz &= 0x7FFF;  // high-volume bit: one volume on a single square-wave voice
  g_out->set(g_muted ? 0 : hz);
}

// Start the next note of the sequence; false at its end.
bool stepLocked() {
  if (!g_next) return false;
  if (g_next[0] == kSeqRepeat) g_next = g_seq;
  if (g_next[0] == kSeqEnd) return false;
  const uint16_t hz = g_next[0], ms = g_next[1];
  g_next += 2;
  output(hz);
  // ms == 0 inside a sequence: hold this note until stopped (like ArduboyTones)
  if (ms) esp_timer_start_once(g_timer, uint64_t(ms) * 1000);
  return true;
}

void stopLocked() {
  esp_timer_stop(g_timer);
  g_seq = g_next = nullptr;
  g_playing = false;
  output(0);
}

// esp_timer task: the current note is over.
void onTimer(void *) {
  Lock l;
  if (g_playing && !stepLocked()) stopLocked();
}
}  // namespace

bool begin(const HardwareProfile &hw) {
  g_lock = xSemaphoreCreateMutex();
  esp_timer_create_args_t args = {};
  args.callback = onTimer;
  args.name = "tone";
  esp_timer_create(&args, &g_timer);

  const Backend *b = &kNone;
  if (hw.audio.kind == AudioKind::PIEZO_LEDC) b = &kLedc;
  if (!b->begin(hw.audio)) {
    Serial.printf("[audio] %s output failed, sound is off\n", b->name);
    b = &kNone;
  }
  g_out = b;
  if (hw.audio.kind == AudioKind::PIEZO_LEDC && b == &kLedc)
    Serial.printf("[audio] output: %s on GPIO %d\n", b->name, hw.audio.pin);
  else
    Serial.printf("[audio] output: %s\n", b->name);
  return b != &kNone;
}

void tone(uint32_t hz, uint32_t ms) {
  Lock l;
  stopLocked();
  if (hz == 0 && ms == 0) return;
  output(hz);  // hz 0 with a duration = a timed rest
  g_playing = true;
  if (ms) esp_timer_start_once(g_timer, uint64_t(ms) * 1000);
}

void play(const uint16_t *seq) {
  Lock l;
  stopLocked();
  g_seq = g_next = seq;
  g_playing = stepLocked();
  if (!g_playing) stopLocked();
}

void stop() {
  Lock l;
  stopLocked();
}

bool playing() { return g_playing; }

void setMuted(bool muted) {
  Lock l;
  g_muted = muted;
  if (muted) g_out->set(0);
}

}  // namespace arclet::audio
