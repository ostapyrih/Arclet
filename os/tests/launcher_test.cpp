// The real launcher and engine on a deterministic clock, with a recording display.
#include "engine/api.h"
#include "launcher/sim/sim_host.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace arclet;
namespace {
uint32_t now, presentations, identical, pixelHash, lastPresentedAt;
ArcCaps caps;
std::vector<uint8_t> lastPixels;

void capture(const uint8_t *pixels, size_t size) {
  ++presentations;
  if (lastPixels.size() == size && memcmp(pixels, lastPixels.data(), size) == 0) ++identical;
  lastPixels.assign(pixels, pixels + size);
  pixelHash = 2166136261u;
  for (const auto pixel : lastPixels) pixelHash = (pixelHash ^ pixel) * 16777619u;
  lastPresentedAt = now;
}

void resetCapture() {
  presentations = identical = pixelHash = lastPresentedAt = 0;
  lastPixels.clear();
}

struct Host : launcher::sim::SimHost {
  bool exercise = false, permission = false, trace = false;
  bool rightSent = false;
  uint32_t ticks = 0, polls = 0, response = ARC_BTN_B, inputAt = 0, inputFrame = 0;

  Host() { s["lang_set"] = 1; }
  std::string lastGame() override { return ""; }
  std::string launchRequest() override { return !permission && ticks >= 120 ? "online-clock" : ""; }
  int gameCount() override { return exercise && now >= 1200 ? 5 : 4; }
  int battery() override { return exercise && now >= 1380 ? 14 : 50; }
  int64_t unixTime() override { return exercise ? 1770000059 + now / 1000 : 0; }
  launcher::NetInfo::State netState() override {
    if (!exercise || now < 1400) return launcher::NetInfo::OFF;
    return now >= 1880 ? launcher::NetInfo::CONNECTED : launcher::NetInfo::CONNECTING;
  }
  launcher::CompanionDownload companion() override {
    if (!exercise || now < 450 || now >= 690) return {};
    return {true, "New Game", now < 520 ? -1 : now < 590 ? 20 : 80};
  }

  uint32_t navigation() override {
    ++polls;
    if (permission) {
      // A/B may already arrive on the first poll, but the question must be
      // submitted before that poll is permitted to accept a response.
      assert(presentations == 1);
      return response;
    }
    ++ticks;
    if (trace) printf("%u:%08x\n", now, pixelHash);
    const uint32_t pressedAt = 1007;
    if (!rightSent && exercise && now >= pressedAt) {
      rightSent = true;
      inputAt = pressedAt;
      inputFrame = presentations;
      return ARC_BTN_RIGHT;
    }
    if (rightSent && inputAt) {
      assert(presentations > inputFrame);
      assert(lastPresentedAt - inputAt <= 17);  // no extra render wait at a 60 Hz polling cadence
      printf("input latency: %u simulated ms\n", lastPresentedAt - inputAt);
      inputAt = 0;
    }
    return 0;
  }
};

void bind(uint32_t display) {
  now = 0;
  caps.display_w = display == ARC_DISPLAY_MONO ? 128 : 320;
  caps.display_h = display == ARC_DISPLAY_MONO ? 64 : 240;
  engine::Platform platform{};
  platform.version = "test";
  platform.display_class = display;
  platform.millis = [] { return now; };
  platform.micros = [] { return now * 1000; };
  platform.delay_ms = [](uint32_t ms) { now += ms; };
  platform.random32 = [] { return 0u; };
  platform.buttons = [] { return uint16_t(0); };
  platform.log = [](const char *) {};
  platform.battery = [] { return 50; };
  platform.present_mono = [](const uint8_t *pixels) { capture(pixels, 1024); };
  platform.present_frame = [](const engine::FrameRef &frame) {
    capture(frame.pixels, size_t(frame.w) * frame.h / 2);
  };
  platform.caps = []() -> const ArcCaps * { return &caps; };
  engine::bind(platform);
}

// Render both the library and details, including a cache miss. The same
// visible tile must not be reloaded every frame or on entering details.
std::pair<uint32_t, uint32_t> libraryFrames(uint32_t display, bool artwork) {
  struct LibraryHost : Host {
    bool art = false;
    int reads = 0;
    uint32_t grid = 0;
    int gameCount() override { return 1; }
    launcher::GameEntry game(int) override {
      launcher::GameEntry g;
      g.id = "java-0100000000000000";
      g.title = "Imported game";
      return g;
    }
    std::vector<uint8_t> gameIcon(const std::string &id) override {
      assert(id == "java-0100000000000000");
      ++reads;
      if (!art) return {};
      std::vector<uint8_t> image(256);
      for (int i = 0; i < 256; i++) image[i] = i % 16 < 8 ? 255 : 0;
      return image;
    }
    uint32_t navigation() override {
      ++ticks;
      if (ticks == 3) return ARC_BTN_A;
      if (ticks == 40) { grid = pixelHash; return ARC_BTN_A; }
      return 0;
    }
  } host;
  host.art = artwork;
  bind(display);
  resetCapture();
  engine::beginGame();
  assert(launcher::run(&engine::api(), host) == "online-clock");
  engine::endGame();
  assert(host.reads == 1 && host.grid && pixelHash);
  return {host.grid, pixelHash};
}

void check(uint32_t display, bool exercise, bool metricsOnly) {
  bind(display);
  resetCapture();
  Host host;
  host.exercise = exercise;
  host.trace = exercise && metricsOnly;
  engine::beginGame();
  assert(launcher::run(&engine::api(), host) == "online-clock");
  engine::endGame();
  printf("%s %s: %u frames, %u identical, %u polls, %u ms\n",
         display == ARC_DISPLAY_MONO ? "mono" : "color", exercise ? "events" : "idle",
         presentations, identical, host.polls, now);
  assert(host.polls == 120);
  if (metricsOnly) return;
  if (exercise) assert(host.rightSent && !host.inputAt);
  else {
    assert(presentations >= 8 && presentations <= 30); // initial transition and real color bob
    assert(identical == 0);
  }
  assert(!engine::gfxActive());
  host.permission = true;
  for (const uint32_t buttons : {uint32_t(ARC_BTN_A), uint32_t(ARC_BTN_B), uint32_t(ARC_BTN_RIGHT | ARC_BTN_A)}) {
    resetCapture();
    host.polls = 0;
    host.response = buttons;
    assert(launcher::askOnline(&engine::api(), host, "Network game", "example.invalid,example.test") ==
           (buttons == ARC_BTN_A));
    assert(presentations == 1 && host.polls == 1);  // immediate answer after the first visible frame
    assert(!engine::gfxActive());                 // no launcher buffers stay in the game budget
  }
}
} // namespace

int main(int argc, char **argv) {
  const bool metricsOnly = argc > 1 && strcmp(argv[1], "--metrics-only") == 0;
  for (uint32_t display : {ARC_DISPLAY_MONO, ARC_DISPLAY_COLOR}) {
    const auto fallback = libraryFrames(display, false);
    const auto art = libraryFrames(display, true);
    assert(art.first != fallback.first && art.second != fallback.second);
    check(display, false, metricsOnly);
    check(display, true, metricsOnly);
  }
}
