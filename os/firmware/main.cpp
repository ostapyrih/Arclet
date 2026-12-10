// Arclet OS entry point. For now: hardware bring-up and Phase 0 measurements.
// The Arduino loop() runs on core 1 = the game core; display/input live on core 0.
#include <Arduino.h>
#include <esp_heap_caps.h>

#include "audio/audio_out.h"
#include "display/mono_canvas.h"
#include "display/display.h"
#include "display/mono_display.h"
#include "engine/mixer.h"
#include "hal/profile.h"
#include "input/input.h"
#include "loader/game_runner.h"
#include "loader/crash.h"
#include "loader/loader.h"
#include "storage/saves.h"

// Phase 0: games are embedded in the firmware. Later they come from the games partition.
#include "embedded_games.h"

using namespace arclet;

static display::MonoCanvas canvas;
static const char *g_crashed = nullptr;  // game that crashed the previous run (spec 5.3)

static void drawButton(int x, int y, bool on) {
  if (on) canvas.fillRect(x, y, 12, 12);
  else canvas.rect(x, y, 12, 12);
}

static void drawFrame(uint32_t tick) {
  const uint16_t h = input::held();
  canvas.clear();
  canvas.rect(0, 0, display::kWidth, display::kHeight);
  drawButton(22, 12, h & BTN_UP);
  drawButton(22, 40, h & BTN_DOWN);
  drawButton(8, 26, h & BTN_LEFT);
  drawButton(36, 26, h & BTN_RIGHT);
  drawButton(80, 34, h & BTN_B);
  drawButton(100, 22, h & BTN_A);
  canvas.fillRect(2 + (tick % 112), 58, 12, 3);  // moving bar: shows the frame rate by eye
  if (h & BTN_HOME) canvas.fillRect(60, 4, 64, 8);  // HOME combo indicator
}

// Phase 0: how fast can we push full frames at each bus clock?
static void measureBus(uint32_t hz) {
  display::setBusClock(hz);
  for (int i = 0; i < 3; i++) { drawFrame(i); display::present(canvas.buf); }  // settle
  const uint32_t start_frames = display::stats().frames_sent;
  const uint32_t t0 = millis();
  uint32_t tick = 0;
  while (millis() - t0 < 2000) {
    input::update();
    drawFrame(tick++);
    display::present(canvas.buf);
  }
  const auto s = display::stats();
  const float fps = (s.frames_sent - start_frames) * 1000.0f / (millis() - t0);
  Serial.printf("[measure] I2C %4u kHz: %5.1f FPS, %5u us per frame\n", unsigned(hz / 1000), fps, unsigned(s.last_send_us));
}

void setup() {
  Serial.begin(115200);
  delay(100);
  const HardwareProfile &hw = profile();
  Serial.printf("\nArclet OS (dev) — profile %s\n", hw.name);

  input::begin(hw);
  if (!display::begin(hw)) Serial.println("[display] display did not start");
  g_crashed = crash::crashedGame();
  if (g_crashed) Serial.printf("[crash] '%s' crashed during the previous run; it is not started automatically\n", g_crashed);
  saves::begin();
  audio::begin(hw);

  input::update();
  delay(20);
  input::update();
  if (input::held() & BTN_B) {  // hold B at boot: Phase 0 bus measurement
    measureBus(400000);
    measureBus(1000000);
    display::setBusClock(hw.i2c_hz);
  }

  Serial.printf("[memory] heap free %u, largest block %u, exec (IRAM) free %u, internal free %u\n",
                heap_caps_get_free_size(MALLOC_CAP_8BIT), heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                heap_caps_get_free_size(MALLOC_CAP_EXEC), heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

static void printMemory(const char *when) {
  Serial.printf("[memory] %s: IRAM(exec) free %u, DRAM free %u, largest DRAM block %u\n", when,
                heap_caps_get_free_size(MALLOC_CAP_EXEC), heap_caps_get_free_size(MALLOC_CAP_8BIT),
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

static void launchGame(const EmbeddedGame &g) {
  const size_t size = g.size;
  printMemory("before load");
  const int64_t t0 = esp_timer_get_time();
  loader::Module m;
  const uint32_t modes = display::displayClass() == ARC_DISPLAY_COLOR ? ARC_MODE_COLOR | ARC_MODE_MONO : ARC_MODE_MONO;
  const loader::Error err = loader::load(g.image, size, m, modes);
  const int64_t t1 = esp_timer_get_time();
  if (err != loader::Error::None) {
    Serial.printf("[loader] %s\n", loader::errorName(err));
    return;
  }
  Serial.printf("[loader] '%s' %u B image: text %u B @%p, data+bss %u B @%p, loaded in %lld us\n", m.name,
                unsigned(size), unsigned(m.text_size), m.text, unsigned(m.data_size + m.bss_size), m.data,
                t1 - t0);
  Serial.printf("[loader] v%u.%u.%u, %s\n", unsigned(m.meta.game_version >> 16), unsigned(m.meta.game_version >> 8 & 0xFF),
                unsigned(m.meta.game_version & 0xFF), m.signer ? m.signer : "UNSIGNED (developer mode)");
  printMemory("game loaded");
  const int code = loader::run(m);
  loader::unload(m);
  Serial.printf("[loader] game exited with code %d\n", code);
  printMemory("after unload");
  while (input::update(), input::held()) delay(10);  // wait until HOME buttons are released
}

// "Connect a gamepad" placeholder (no text renderer here yet): a gamepad outline and a
// blinking pairing dot. The launcher (Phase 3) and Bluetooth (Phase 4) replace it.
static void drawGamepadPrompt(uint32_t tick) {
  canvas.clear();
  canvas.rect(34, 20, 60, 26);                                         // body
  canvas.fillRect(42, 31, 12, 4); canvas.fillRect(46, 27, 4, 12);      // d-pad
  canvas.fillRect(76, 28, 4, 4); canvas.fillRect(83, 34, 4, 4);        // A, B
  if ((tick / 20) % 2) canvas.fillRect(62, 10, 4, 4);                  // pairing
}

// Launcher placeholder: LEFT/RIGHT pick a game (one box per game), A starts it.
void loop() {
  static uint32_t tick = 0;
  static size_t selected = 0;
  input::update();
  const uint16_t p = input::pressed();
  if (p & BTN_RIGHT) selected = (selected + 1) % kEmbeddedGameCount;
  if (p & BTN_LEFT) selected = (selected + kEmbeddedGameCount - 1) % kEmbeddedGameCount;
  if (p & (BTN_LEFT | BTN_RIGHT)) Serial.printf("[launcher] %s\n", kEmbeddedGames[selected].name);

  // Dev aid over serial: 'a' starts the selected game, '0'..'9' pick one.
  bool serial_start = false;
  while (Serial.available()) {
    const int c = Serial.read();
    if (c == 'a') serial_start = true;
    if (c == 'l') saves::list();
    if (c == 'v') {  // dev aid: verify the selected module, then a copy with one byte changed
      const EmbeddedGame &g = kEmbeddedGames[selected];
      ArcMeta meta;
      const char *signer;
      int64_t t0 = esp_timer_get_time();
      loader::Error e = loader::verify(g.image, g.size, ARC_MODE_MONO, &meta, &signer);
      Serial.printf("[verify] %s: %s, signer %s, %lld us\n", g.id, loader::errorName(e), signer ? signer : "-",
                    esp_timer_get_time() - t0);
      if (uint8_t *copy = static_cast<uint8_t *>(malloc(g.size))) {
        memcpy(copy, g.image, g.size);
        copy[g.size / 2] ^= 0x01;
        e = loader::verify(copy, g.size, ARC_MODE_MONO, &meta, &signer);
        Serial.printf("[verify] %s with one bit flipped: %s\n", g.id, loader::errorName(e));
        free(copy);
      }
    }
    if (c == 't') {  // dev aid: play a test melody and time it (no speaker needed)
      static const uint16_t kTest[] = {262, 200, 330, 200, 392, 200, 0, 100, 523, 300, 0x8000};
      const uint32_t t0 = millis();
      engine::mixer::sequence(kTest);
      while (engine::mixer::channelBusy(0)) delay(1);
      Serial.printf("[audio] test melody: %u ms (expected 1000)\n", unsigned(millis() - t0));
    }
    if (c >= '0' && c <= '9' && size_t(c - '0') < kEmbeddedGameCount) selected = c - '0';
  }
  if (p) g_crashed = nullptr;  // any button dismisses the crash notice
  if ((p & BTN_A) || serial_start) {
    Serial.printf("[launcher] start %s\n", kEmbeddedGames[selected].name);
    launchGame(kEmbeddedGames[selected]);
    return;
  }

  if (!input::anyInput()) {  // "buttons: none" and no gamepad yet (spec 6.3)
    static bool told = false;
    if (!told) {
      Serial.println("[input] this board has no buttons: connect a gamepad (Bluetooth pairing arrives in Phase 4)");
      told = true;
    }
    drawGamepadPrompt(tick++);
    display::presentMono(canvas.buf);
    return;
  }

  canvas.clear();
  canvas.rect(0, 0, display::kWidth, display::kHeight);
  const int n = int(kEmbeddedGameCount), box = 20, gap = 6;
  const int x0 = (display::kWidth - (n * box + (n - 1) * gap)) / 2;
  for (int i = 0; i < n; i++) {
    const int x = x0 + i * (box + gap);
    if (size_t(i) == selected) canvas.fillRect(x, 22 + (tick / 8) % 3, box, box);
    else canvas.rect(x, 22, box, box);
  }
  if (g_crashed) {  // a crashed game: say so instead of starting anything (placeholder for the launcher)
    canvas.fillRect(4, 50, 120, 10);
  }
  tick++;
  display::presentMono(canvas.buf);
}
