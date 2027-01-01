// The real launcher and engine on a deterministic clock, with a recording display.
#include "engine/api.h"
#include "launcher/sim/sim_host.h"
#include "system/install_wait.h"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <utility>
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

void bind(uint32_t display, bool (*pointer)(int16_t *, int16_t *) = nullptr) {
  now = 0;
  caps.size = sizeof caps;
  engine::Platform platform{};
  platform.version = "test";
  platform.panel = uint8_t(display);
  platform.panel_w = display == ARC_PANEL_MONO ? 128 : 320;
  platform.panel_h = display == ARC_PANEL_MONO ? 64 : 240;
  platform.millis = [] { return now; };
  platform.micros = [] { return now * 1000; };
  platform.delay_ms = [](uint32_t ms) { now += ms; };
  platform.random32 = [] { return 0u; };
  platform.buttons = [] { return uint16_t(0); };
  platform.pointer = pointer;
  platform.log = [](const char *) {};
  platform.battery = [] { return 50; };
  platform.present_mono = [](const uint8_t *pixels) { capture(pixels, 1024); };
  platform.present_frame = [](const engine::FrameRef &frame) {
    capture(frame.pixels, size_t(frame.w) * frame.h / 2);
  };
  platform.caps = []() -> const ArcCaps * { return &caps; };
  engine::bind(platform);
}

void check(uint32_t display, bool exercise, bool metricsOnly) {
  bind(display);
  resetCapture();
  Host host;
  host.exercise = exercise;
  host.trace = exercise && metricsOnly;
  engine::beginGame();
  assert(launcher::run(&engine::sys(), host) == "online-clock");
  engine::endGame();
  printf("%s %s: %u frames, %u identical, %u polls, %u ms\n",
         display == ARC_PANEL_MONO ? "mono" : "color", exercise ? "events" : "idle",
         presentations, identical, host.polls, now);
  assert(host.polls == 120);
  if (metricsOnly) return;
  if (exercise) assert(host.rightSent && !host.inputAt);
  else {
    assert(presentations == 1);  // nothing moves on Home: it is drawn once
  }
  assert(!engine::gfxActive());
  host.permission = true;
  for (const uint32_t buttons : {uint32_t(ARC_BTN_A), uint32_t(ARC_BTN_B), uint32_t(ARC_BTN_RIGHT | ARC_BTN_A)}) {
    resetCapture();
    host.polls = 0;
    host.response = buttons;
    assert(launcher::askOnline(&engine::sys(), host, "Network game", "example.invalid,example.test") ==
           (buttons == ARC_BTN_A));
    assert(presentations == 1 && host.polls == 1);  // immediate answer after the first visible frame
    assert(!engine::gfxActive());                 // no launcher buffers stay in the game budget
  }
}

// Inspect the ink inside the frame of the chosen place's picture on Mono.
constexpr int glyphW = 28, glyphH = 24;
bool glyphInk(int x, int y) {
  const int px = x + 5, py = y + 15;
  assert(lastPixels.size() == 1024);
  return (lastPixels[px + 128 * (py / 8)] & (1u << (py % 8))) != 0;
}

int glyphComponents(bool ink, bool diagonal) {
  bool visited[glyphH][glyphW]{};
  int components = 0;
  for (int y = 0; y < glyphH; ++y) {
    for (int x = 0; x < glyphW; ++x) {
      if (visited[y][x] || glyphInk(x, y) != ink) continue;
      ++components;
      std::vector<std::pair<int, int>> queue{{x, y}};
      visited[y][x] = true;
      for (size_t i = 0; i < queue.size(); ++i) {
        const auto [qx, qy] = queue[i];
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            if ((!dx && !dy) || (!diagonal && dx && dy)) continue;
            const int nx = qx + dx, ny = qy + dy;
            if (nx < 0 || nx >= glyphW || ny < 0 || ny >= glyphH ||
                visited[ny][nx] || glyphInk(nx, ny) != ink) continue;
            visited[ny][nx] = true;
            queue.emplace_back(nx, ny);
          }
        }
      }
    }
  }
  return components;
}

struct GlyphHost : Host {
  Profiles activePlayers;
  Profiles *profiles() override { return &activePlayers; }
  bool idLinked() override { return true; }  // Include Friends and Chat in Home.
  std::string launchRequest() override { return ticks >= 210 ? "done" : ""; }
  uint32_t navigation() override {
    if (++ticks % 30 != 0) return 0;  // each place is chosen for half a second
    switch (ticks / 30) {
      case 1: // Games: solid outer shape, separate D-pad and two buttons.
      case 5: // Chat: solid bubble with three separate dots.
        assert(glyphComponents(true, true) == 1);
        assert(glyphComponents(false, false) == 4);  // background plus three holes
        break;
      case 3: // Arclet ID: a card with a portrait and lines.
        assert(glyphComponents(true, true) == 5);
        assert(glyphComponents(false, false) == 2);
        break;
      case 4: // Friends: two people, each a head and shoulders.
        assert(glyphComponents(true, true) == 4);
        break;
      case 7: // Players: one of them.
        assert(glyphComponents(true, true) == 2);
        break;
      case 6: // Settings: a hole and balanced teeth on both axes.
        assert(glyphComponents(false, false) == 2);
        for (int y = 0; y < glyphH; ++y)
          for (int x = 0; x < glyphW; ++x) {
            assert(glyphInk(x, y) == glyphInk(glyphW - 1 - x, y));
            assert(glyphInk(x, y) == glyphInk(x, glyphH - 1 - y));
          }
        break;
    }
    return ARC_BTN_RIGHT;
  }
};

void checkHomeGlyphs() {
  bind(ARC_PANEL_MONO);
  resetCapture();
  GlyphHost host;
  engine::beginGame();
  assert(launcher::run(&engine::sys(), host) == "done");
  engine::endGame();
  puts("mono Home glyphs: complete outlines, distinct details, symmetric gear, separate Friends and Players");
}

// Home by finger, in panel pixels: a swipe over the card, a tap on the first place of the
// dock, a tap on the card.
struct FingerHost : Host {
  std::string launchRequest() override { return now > 4000 ? "too late" : ""; }
  bool canRun(const std::string &) override { return true; }
  uint32_t navigation() override { return 0; }
};
bool finger(int16_t *x, int16_t *y) {
  *y = now >= 2000 && now < 2050 ? 176 : 100;
  if (now >= 1000 && now < 1200) *x = int16_t(260 - (now - 1000) / 2);
  else if (now >= 2000 && now < 2050) *x = 86;
  else if (now >= 3000 && now < 3050) *x = 160;
  else return false;
  return true;
}

void checkFinger() {
  bind(ARC_PANEL_COLOR, finger);
  resetCapture();
  FingerHost host;
  engine::beginGame();
  assert(launcher::run(&engine::sys(), host) == "games");
  engine::endGame();
  assert(now >= 3050);
  puts("home by finger: a swipe, the dock, the card");
}

void checkZones() {
  using namespace zones;
  const auto at = [](int64_t t, int zone) { return minutes(t, zone); };
  const int new_york = make(kAmerica, -300), sydney = make(kAustralia, 600), auckland = make(kNewZealand, 720);
  assert(at(0, kKyiv) == -1);
  assert(at(1767268800, kUtc) == 12 * 60 && at(1767268800, kKyiv) == 14 * 60);  // 2026-01-01 12:00 UTC
  assert(at(1767268800, new_york) == 7 * 60 && at(1767268800, sydney) == 23 * 60 && at(1767268800, auckland) == 60);
  assert(at(1782907200, kKyiv) == 15 * 60 && at(1782907200, new_york) == 8 * 60);  // 2026-07-01 12:00 UTC
  assert(at(1782907200, sydney) == 22 * 60 && at(1782907200, auckland) == 0);
  assert(at(1774745999, kKyiv) == 2 * 60 + 59 && at(1774746000, kKyiv) == 4 * 60);  // 2026-03-29 01:00 UTC
  assert(at(1792889999, kKyiv) == 3 * 60 + 59 && at(1792890000, kKyiv) == 3 * 60);  // 2026-10-25 01:00 UTC
  assert(at(1772953199, new_york) == 60 + 59 && at(1772953200, new_york) == 3 * 60);  // 2026-03-08 07:00 UTC
  assert(at(1793512799, new_york) == 60 + 59 && at(1793512800, new_york) == 60);  // 2026-11-01 06:00 UTC
  assert(at(1775318399, sydney) == 2 * 60 + 59 && at(1775318400, sydney) == 2 * 60);  // 2026-04-04 16:00 UTC
  assert(at(1767268800, make(kNone, 345)) == 17 * 60 + 45 && valid(make(kNone, -210)) && !valid(0) && !valid(99999));
  puts("time zones: both hemispheres, the hours the clocks change");
}

void checkInstallWait() {
  using Result = InstallWait::Result;
  constexpr uint32_t idle = InstallWait::kIdleMs;
  constexpr uint32_t start = UINT32_MAX - 1000;  // wrap as a real monotonic ms clock can
  InstallWait still(start);
  assert(still.poll(start + 1, true, false, false, 0, false) == Result::Waiting);
  assert(still.poll(start + idle - 1, false, true, false, 100, false) == Result::Waiting);
  assert(still.poll(start + idle, false, false, true, 100, false) == Result::TimedOut);
  assert(still.poll(start + idle, true, true, false, 100, true) == Result::Done);
  assert(still.poll(start + idle, true, false, true, 0, true) == Result::Failed);
  assert(still.poll(start + idle, false, true, false, 100, true) == Result::Back);

  InstallWait moving(0);
  assert(moving.poll(1, true, false, false, 1, false) == Result::Progress);
  assert(moving.poll(idle, true, false, false, 50, false) == Result::Progress);
  assert(moving.poll(idle + 1, true, false, false, 5, false) == Result::Progress);
  assert(moving.poll(2 * idle - 1, true, false, false, 50, false) == Result::Progress);
  assert(moving.poll(2 * idle, true, false, false, 50, false) == Result::TimedOut);
}
} // namespace

int main(int argc, char **argv) {
  checkInstallWait();
  checkZones();
  const bool metricsOnly = argc > 1 && strcmp(argv[1], "--metrics-only") == 0;
  if (!metricsOnly) checkFinger(), checkHomeGlyphs();
  for (uint32_t display : {ARC_PANEL_MONO, ARC_PANEL_COLOR}) {
    check(display, false, metricsOnly);
    check(display, true, metricsOnly);
  }
}
