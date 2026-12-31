// Arclet desktop simulator: the game is compiled for the host and runs on the same
// portable engine as the console (engine/). Two modes:
//   headless (default, for CI): virtual time, input from a script, PNG frame snapshots,
//            WAV audio, frame hashes on stdout. Deterministic.
//   window   (--window, needs SDL2): real time, keyboard, sound.
// See the Arclet SDK simulator documentation for the options.
#include "../kernel/queue_wire.h"
#include "../kernel/instance_wire.h"
#include <arclet/arc_format.h>
#include <arclet/system_api.h>
#include "engine/render3d.h"
#ifdef ARCLET_SIM_MATCH
#include "engine/match.h"
#include <cerrno>
static arclet::Match onlineMatch;
#endif
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <algorithm>
#include <climits>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "engine/api.h"
#include "engine/game_memory.h"
#include "engine/gfx.h"
#include "engine/mixer.h"
#include "image_out.h"

#ifdef ARCLET_SIM_SDL
#include <SDL.h>
void sdlShow();  // defined below, outside the anonymous namespace
#endif

extern "C" {
const ArcSys *arc_sys;
int game_main(const ArcSys *sys);
#ifdef ARCLET_SIM_R3D
const ArcRender3d *arc_driver_main(const ArcDriverHost *host);
#endif
}

namespace {
using namespace arclet;

struct Options {
  bool color = true;
  bool window = false;
  bool realtime = false;  // pace headless multiplayer peers on the same clock
  int frames = 600;
  int hang_timeout_s = -1;  // -1 = auto: 10 s headless, off in window mode
  std::set<int> snaps;
  std::string out = ".";
  std::string input, record, wav, saves = "sim_saves";
  int lang = ARC_LANG_EN;  // the system default
  int scale = 3;
  uint16_t fg = 0xFFFF, bg = 0x0000;
  bool full_buttons = true;  // --buttons core: only the six Arduboy buttons, like the smallest console
  bool touch = false;        // --touch: the console has a touch panel; in a window, the mouse
  size_t heap_bytes = 160 * 1024;
  size_t psram_bytes = 0;
} O;

engine::GameMemory game_memory;
int g_w = 320, g_h = 240;
std::vector<uint16_t> g_screen;
int g_frame = 0;  // completed loop ticks for the launcher, presented frames for games
uint64_t g_now_us = 0;
std::chrono::steady_clock::time_point g_start;
std::atomic<uint64_t> g_last_frame_us{0};
std::atomic<bool> g_watchdog_stopped{false};
std::vector<int16_t> g_audio;
uint64_t g_audio_done = 0;  // samples rendered (headless)
struct Held {
  uint16_t buttons = 0;
  int x = -1, y = -1;  // the finger on the panel; -1 = none
};
std::map<int, Held> g_script;  // frame -> what is held from then on
Held g_live;
uint16_t g_rec_last = 0xFFFF;
FILE *g_rec = nullptr;
#ifdef ARCLET_SIM_RESOURCES
FILE *g_resource = nullptr;
uint32_t g_resource_size = 0;

int32_t readResource(uint32_t offset, void *buf, uint32_t size) {
  if (offset >= g_resource_size || !size) return 0;
  if (!buf) return -1;
  size = std::min(size, g_resource_size - offset);
  return fseek(g_resource, long(offset), SEEK_SET) == 0 && fread(buf, 1, size, g_resource) == size
      ? int32_t(size) : -1;
}
#endif
int g_exit_frame = -1;

const struct { const char *name; uint16_t bit; } kButtons[] = {
    {"UP", ARC_BTN_UP}, {"DOWN", ARC_BTN_DOWN}, {"LEFT", ARC_BTN_LEFT},
    {"RIGHT", ARC_BTN_RIGHT}, {"A", ARC_BTN_A}, {"B", ARC_BTN_B}, {"X", ARC_BTN_X}, {"Y", ARC_BTN_Y},
    {"L1", ARC_BTN_L1}, {"R1", ARC_BTN_R1}, {"L2", ARC_BTN_L2}, {"R2", ARC_BTN_R2}, {"START", ARC_BTN_START},
    {"SELECT", ARC_BTN_SELECT}, {"L3", ARC_BTN_L3}, {"R3", ARC_BTN_R3}};

// "A+RIGHT", or "@160,120": a finger at that pixel of the panel.
uint16_t parseButtons(const std::string &s) {
  uint16_t b = 0;
  size_t i = 0;
  while (i < s.size()) {
    size_t j = s.find('+', i);
    if (j == std::string::npos) j = s.size();
    const std::string n = s.substr(i, j - i);
    for (auto &k : kButtons) if (n == k.name) b |= k.bit;
    i = j + 1;
  }
  return b;
}
std::string buttonsText(uint16_t b) {
  std::string s;
  for (auto &k : kButtons) if (b & k.bit) { if (!s.empty()) s += '+'; s += k.name; }
  return s.empty() ? "-" : s;
}

void finish(int code);

// ---- time
bool realTime() { return O.window || O.realtime; }
void pumpWindow();
void advance(uint64_t us);
// Headless: every clock read costs 1 us of virtual time, so games that spin on
// millis() (Arduboy2 nextFrame does near the end of a frame) still move forward.
uint32_t pMicros() {
  if (realTime())
    return uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - g_start).count());
  advance(1);
  return uint32_t(g_now_us);
}
uint32_t pMillis() {
  if (realTime()) return pMicros() / 1000;
  advance(1);
  return uint32_t(g_now_us / 1000);
}

void advance(uint64_t us) {  // headless: move virtual time, run the 1 kHz sound control
  const uint64_t end = g_now_us + us;
  while (g_now_us < end) {
    const uint64_t step = std::min<uint64_t>(1000 - g_now_us % 1000, end - g_now_us);
    g_now_us += step;
    if (g_now_us % 1000 == 0) engine::mixer::control(uint32_t(g_now_us / 1000));
  }
  if (!O.wav.empty()) {
    const uint64_t due = g_now_us * engine::mixer::kRate / 1000000;
    if (due > g_audio_done) {
      const size_t n = size_t(due - g_audio_done);
      const size_t at = g_audio.size();
      g_audio.resize(at + n);
      engine::mixer::render(g_audio.data() + at, int(n), 1);
      g_audio_done = due;
    }
  }
}

void pDelay(uint32_t ms) {
  if (realTime()) {
    const uint32_t until = pMillis() + ms;
    do {
      if (O.window) pumpWindow();
      engine::mixer::control(pMillis());
      std::this_thread::sleep_for(std::chrono::microseconds(ms ? 500 : 50));
    } while (int32_t(until - pMillis()) > 0);
  } else {
    advance(ms ? uint64_t(ms) * 1000 : 50);
  }
}

uint32_t g_rng = 0x12345678;
uint32_t pRandom() {  // deterministic in headless runs
  g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5;
  return g_rng;
}
void pLog(const char *m) { printf("[game] %s\n", m); fflush(stdout); }

void advanceFrame();

Held scripted() {
  auto it = g_script.upper_bound(g_frame);
  return it == g_script.begin() ? Held{} : std::prev(it)->second;
}
bool pPointer(int16_t *x, int16_t *y) {
  const Held h = O.window ? g_live : scripted();
  *x = int16_t(h.x), *y = int16_t(h.y);
  return h.x >= 0;
}

uint16_t pButtons() {
#ifdef ARCLET_SIM_LAUNCHER
  // Count the preceding UI tick even if HOME kept its previous picture.
  // Process input only after accounting for that tick's final picture.
  const uint32_t tick = engine::sys().core->frame_count();
  if (tick > 0 && uint32_t(g_frame) < tick - 1) advanceFrame();
#endif
  if (O.window) {
    pumpWindow();
    if (g_rec && g_live.buttons != g_rec_last) {
      fprintf(g_rec, "%d %s\n", g_frame, buttonsText(g_live.buttons).c_str());
      g_rec_last = g_live.buttons;
    }
    return g_live.buttons;
  }
  const uint16_t b = scripted().buttons;
  return O.full_buttons ? b : uint16_t(b & ARC_BTN_CORE);
}
void pInputInfo(ArcInputInfo *out) {
  *out = ArcInputInfo{};
  out->size = sizeof *out;
  out->buttons = O.full_buttons ? 0xFFFFu : ARC_BTN_CORE;
}
int16_t pStick(uint32_t) { return 0; }
int pNetStatus() {
  const char *mode = getenv("ARCLET_SIM_NETWORK");
  if (!mode) return ARC_NET_OFF;
  if (!strcmp(mode, "denied")) return ARC_NET_DENIED;
  if (!strcmp(mode, "connecting")) return ARC_NET_CONNECTING;
  if (!strcmp(mode, "online") || !strcmp(mode, "unavailable")) return ARC_NET_ONLINE;
  return ARC_NET_OFF;
}
const ArcCaps *pCaps() {
  static ArcCaps c;
  c.size = sizeof c;
  const char *mode = getenv("ARCLET_SIM_NETWORK");
  c = ArcCaps{};
  c.size = sizeof c;
  if (mode && !strcmp(mode, "online")) c.services |= ARC_SERVICE_ARCLET_NETWORK;
  c.services |= ARC_SERVICE_CLOUD_DATABASE | ARC_SERVICE_CLOUD_FILES;
  c.audio = 4;
  c.arch = 0x7F;  // host
  const auto memory = game_memory.stats();
  c.ram_free = uint32_t(memory.internal.largest);
  c.psram_free = uint32_t(memory.external.available);
  c.hardware = (O.color ? ARC_HW_COLOR_DISPLAY : ARC_HW_MONO_DISPLAY) | ARC_HW_SPEAKER | ARC_HW_WIFI;
  if (O.psram_bytes) c.hardware |= ARC_HW_PSRAM;
  return &c;
}

// ---- display
void showFrame();
void pPresentMono(const uint8_t *f) {
  if (O.color) {
    const int s = engine::fitScale(128, 64, g_w, g_h);
    for (int y = 0; y < g_h; y++) engine::monoRowRgb565(f, y, g_w, g_h, s, O.fg, O.bg, 0, &g_screen[size_t(y) * g_w]);
  } else {
    for (int y = 0; y < 64; y++)
      for (int x = 0; x < 128; x++) g_screen[y * 128 + x] = (f[(y / 8) * 128 + x] >> (y & 7)) & 1 ? 0xFFFF : 0;
  }
  showFrame();
}
void pPresentFrame(const engine::FrameRef &f) {
  const int s = engine::frameScale(f, g_w, g_h);
  for (int y = 0; y < g_h; y++) engine::frameRowRgb565(f, y, g_w, g_h, s, 0, &g_screen[size_t(y) * g_w]);
  showFrame();
}

void advanceFrame() {
  g_last_frame_us.store(uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now() - g_start).count()), std::memory_order_relaxed);
  g_frame++;
  if (O.snaps.count(g_frame)) {
    uint32_t h = 2166136261u;
    for (uint16_t p : g_screen) h = (h ^ p) * 16777619u;
    char path[512];
    snprintf(path, sizeof path, "%s/frame_%05d.png", O.out.c_str(), g_frame);
    sim::writePng(path, g_w, g_h, g_screen);
    printf("[sim] frame %d hash %08x -> %s\n", g_frame, h, path);
    fflush(stdout);
  }
  if (!O.window && O.frames > 0 && g_frame >= O.frames) {
    if (g_exit_frame < 0) { engine::requestExit(); g_exit_frame = g_frame; }
    else if (g_frame - g_exit_frame > 60) {
      // Like the console after its grace period: the system stops the game.
      printf("[sim] game ignored should_exit() for 60 frames: stopped by the system\n");
      finish(0);
    }
  }
}

void showFrame() {
#ifndef ARCLET_SIM_LAUNCHER
  advanceFrame();
#endif
#ifdef ARCLET_SIM_SDL
  if (O.window) sdlShow();
#endif
}

// ---- saves: one file per record under <saves>/
std::string hexSaveName(const char *name) {
  constexpr char digits[] = "0123456789abcdef";
  std::string key;
  for (auto c = reinterpret_cast<const unsigned char *>(name); *c; ++c) {
    key += digits[*c >> 4];
    key += digits[*c & 15];
  }
  return key;
}

std::string savePath(const char *name) {
  return O.saves + "/" + hexSaveName(name) + (getenv("ARCLET_CLOUD") ? ".bin" : ".named");
}

bool validSaveName(const char *name) {
  return name && *name && strnlen(name, ARC_SAVE_NAME_MAX + 1) <= ARC_SAVE_NAME_MAX;
}

FILE *saveWriter;
std::string saveDestination, saveStage;
uint32_t saveRemaining;

int32_t pNamedRead(const char *name, uint32_t offset, void *buf, uint32_t size) {
  if (!validSaveName(name)) return ARC_SAVE_EBADNAME;
  if ((!buf && size) || size > INT32_MAX) return ARC_SAVE_EINVAL;
  FILE *f = fopen(savePath(name).c_str(), "rb");
  if (!f) return errno == ENOENT ? ARC_SAVE_ENOTFOUND : ARC_SAVE_EIO;
  int32_t result = ARC_SAVE_EIO;
  if (!fseek(f, 0, SEEK_END)) {
    const long end = ftell(f);
    if (end >= 0 && offset >= uint64_t(end)) result = 0;
    else if (end >= 0 && !fseek(f, long(offset), SEEK_SET)) {
      result = size ? int32_t(fread(buf, 1, size, f)) : 0;
      if (ferror(f)) result = ARC_SAVE_EIO;
    }
  }
  fclose(f);
  return result;
}

int32_t pNamedList(uint32_t index, ArcSaveEntry *entry) {
  if (!entry) return ARC_SAVE_EINVAL;
  namespace fs = std::filesystem;
  std::error_code error;
  std::map<std::string, uint32_t> entries;
  const char *extension = getenv("ARCLET_CLOUD") ? ".bin" : ".named";
  fs::directory_iterator cursor(O.saves, error), end;
  if (error == std::errc::no_such_file_or_directory) return 0;
  for (; !error && cursor != end; cursor.increment(error)) {
    const auto &path = cursor->path();
    if (path.extension() != extension) continue;
    if (!cursor->is_regular_file(error)) continue;
    const auto encoded = path.stem().string();
    if (encoded.size() % 2 || encoded.find_first_not_of("0123456789abcdef") != std::string::npos) continue;
    std::string name;
    for (size_t i = 0; i < encoded.size(); i += 2)
      name += char(strtoul(encoded.substr(i, 2).c_str(), nullptr, 16));
    if (name.find('\0') != std::string::npos || !validSaveName(name.c_str())) continue;
    const auto size = cursor->file_size(error);
    if (!error && size <= UINT32_MAX) entries[name] = size;
  }
  if (error) return ARC_SAVE_EIO;
  if (index >= entries.size()) return 0;
  auto found = entries.begin();
  std::advance(found, index);
  strcpy(entry->name, found->first.c_str());
  entry->size = found->second;
  return 1;
}

int32_t pNamedDelete(const char *name) {
  if (!validSaveName(name)) return ARC_SAVE_EBADNAME;
  if (saveWriter) return ARC_SAVE_EBUSY;
  if (remove(savePath(name).c_str()) == 0) return 1;
  return errno == ENOENT ? 0 : ARC_SAVE_EIO;
}

int32_t pNamedBegin(const char *name, uint32_t size) {
  if (!validSaveName(name)) return ARC_SAVE_EBADNAME;
  if (saveWriter) return ARC_SAVE_EBUSY;
  mkdir(O.saves.c_str(), 0755);
  saveDestination = savePath(name);
  saveStage = O.saves + "/.save-stage-XXXXXX";
  const int fd = mkstemp(saveStage.data());
  if (fd < 0) return ARC_SAVE_EIO;
  saveWriter = fdopen(fd, "wb");
  if (!saveWriter) {
    close(fd);
    remove(saveStage.c_str());
    return ARC_SAVE_EIO;
  }
  saveRemaining = size;
  return saveWriter ? 0 : ARC_SAVE_EIO;
}

int32_t pNamedFinish(int commit) {
  if (!saveWriter) return commit ? ARC_SAVE_EINVAL : 0;
  const bool synced = commit && !saveRemaining && fflush(saveWriter) == 0 && fsync(fileno(saveWriter)) == 0;
  const bool closed = fclose(saveWriter) == 0;
  saveWriter = nullptr;
  if (synced && closed && rename(saveStage.c_str(), saveDestination.c_str()) == 0) return 0;
  remove(saveStage.c_str());
  if (!commit) return 0;
  return saveRemaining ? ARC_SAVE_EINVAL : ARC_SAVE_EIO;
}

int32_t pNamedAppend(const void *buf, uint32_t size) {
  if (!saveWriter) return ARC_SAVE_EINVAL;
  if ((!buf && size) || size > INT32_MAX || size > saveRemaining) {
    pNamedFinish(0);
    return ARC_SAVE_EINVAL;
  }
  if (size && fwrite(buf, 1, size, saveWriter) != size) {
    pNamedFinish(0);
    return ARC_SAVE_EIO;
  }
  saveRemaining -= size;
  return size;
}

int pLanguage() { return O.lang; }
int pBattery() { return 100; }

// ---- online (spec 7.4): real time; no network (games see "offline"); content in <saves>/content/

uint32_t pTimeUnix() { return uint32_t(time(nullptr)); }
int32_t pHttpGet(const char *, void *, uint32_t, int32_t *) { return ARC_NET_EOFFLINE; }
bool contentName(const char *n) {
  const size_t len = n ? strlen(n) : 0;
  if (!len || len > 24 || n[0] == '.') return false;
  for (const char *p = n; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.' || *p == '-')) return false;
  return true;
}
std::string contentPath(const char *n) { return O.saves + "/content/" + n; }
int32_t pContentSave(const char *n, const void *d, uint32_t size) {
  if (!contentName(n)) return ARC_CONTENT_EBADNAME;
  if (size > ARC_CONTENT_QUOTA) return ARC_CONTENT_EQUOTA;
  mkdir(O.saves.c_str(), 0755);
  mkdir((O.saves + "/content").c_str(), 0755);
  FILE *f = fopen(contentPath(n).c_str(), "wb");
  if (!f) return ARC_CONTENT_EIO;
  fwrite(d, 1, size, f);
  fclose(f);
  return int32_t(size);
}
int32_t pContentLoad(const char *n, uint32_t off, void *buf, uint32_t size) {
  if (!contentName(n)) return ARC_CONTENT_EBADNAME;
  FILE *f = fopen(contentPath(n).c_str(), "rb");
  if (!f) return 0;
  fseek(f, long(off), SEEK_SET);
  const size_t got = fread(buf, 1, size, f);
  fclose(f);
  return int32_t(got);
}
int32_t pContentSize(const char *n) {
  if (!contentName(n)) return ARC_CONTENT_EBADNAME;
  FILE *f = fopen(contentPath(n).c_str(), "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  const long len = ftell(f);
  fclose(f);
  return int32_t(len);
}
int32_t pContentErase(const char *n) {
  if (!contentName(n)) return ARC_CONTENT_EBADNAME;
  return remove(contentPath(n).c_str()) == 0 ? 1 : 0;
}

// A headless run makes progress when a game presents frames or the launcher ticks (that is how
// --frames, input scripts and snapshots advance). An Arduboy sketch that waits
// for input without calling display() keeps the last frame on the OLED, which is
// fine on hardware but would hang CI forever. Stop such a game after a real-time
// timeout instead of leaving the process spinning.
void startWatchdog(uint32_t timeout_ms) {
  if (!timeout_ms) return;
  g_last_frame_us.store(uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now() - g_start).count()), std::memory_order_relaxed);
  std::thread([timeout_ms] {
    const uint64_t timeout_us = uint64_t(timeout_ms) * 1000;
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      if (g_watchdog_stopped.load(std::memory_order_relaxed)) return;
      const uint64_t last = g_last_frame_us.load(std::memory_order_relaxed);
      const uint64_t now = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now() - g_start).count());
      if (now >= last && now - last >= timeout_us) {
        printf("[sim] no frame for %.1f s: the game is not presenting frames; stopped by the watchdog\n"
               "[sim] keep calling display()/endFrame() while waiting, or return when should_exit() is set\n",
               double(now - last) / 1e6);
        fflush(stdout);
        _exit(1);
      }
    }
  }).detach();
}

void finish(int code) {
  g_watchdog_stopped.store(true, std::memory_order_relaxed);
  pNamedFinish(0);
  engine::endGame();
  game_memory.end();
  if (!O.wav.empty()) {
    sim::writeWav(O.wav, g_audio, engine::mixer::kRate);
    printf("[sim] audio %.2f s -> %s\n", double(g_audio.size()) / engine::mixer::kRate, O.wav.c_str());
  }
  if (g_rec) fclose(g_rec);
#ifdef ARCLET_SIM_RESOURCES
  if (g_resource) fclose(g_resource);
#endif
  printf("[sim] exit code %d after %d frames, %u ms\n", code, g_frame, realTime() ? pMillis() : unsigned(g_now_us / 1000));
  fflush(stdout);
  exit(code < 0 ? 1 : 0);
}

#ifdef ARCLET_SIM_SDL
SDL_Window *g_win;
SDL_Renderer *g_ren;
SDL_Texture *g_tex;
void audioCb(void *, Uint8 *stream, int len) { engine::mixer::render(reinterpret_cast<int16_t *>(stream), len / 2, 1); }
void sdlBegin() {
  SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO);
  g_win = SDL_CreateWindow("Arclet simulator", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, g_w * O.scale,
                           g_h * O.scale, 0);
  g_ren = SDL_CreateRenderer(g_win, -1, 0);  // no vsync: the engine paces frames; macOS throttles vsync of background windows
  SDL_RenderSetLogicalSize(g_ren, g_w, g_h);
  g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, g_w, g_h);
  SDL_AudioSpec want = {}, have;
  want.freq = engine::mixer::kRate;
  want.format = AUDIO_S16SYS;
  want.channels = 1;
  want.samples = 512;
  want.callback = audioCb;
  SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
  if (dev) SDL_PauseAudioDevice(dev, 0);
}
}  // namespace
void sdlShow() {
  SDL_UpdateTexture(g_tex, nullptr, g_screen.data(), g_w * 2);
  SDL_RenderClear(g_ren);
  SDL_RenderCopy(g_ren, g_tex, nullptr, nullptr);
  SDL_RenderPresent(g_ren);
}
namespace {
void pumpWindow() {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    if (e.type == SDL_QUIT) finish(0);
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) engine::requestExit();  // HOME
  }
  const Uint8 *k = SDL_GetKeyboardState(nullptr);
  uint16_t b = 0;
  if (k[SDL_SCANCODE_UP] || k[SDL_SCANCODE_W]) b |= ARC_BTN_UP;
  if (k[SDL_SCANCODE_DOWN] || k[SDL_SCANCODE_S]) b |= ARC_BTN_DOWN;
  if (k[SDL_SCANCODE_LEFT] || k[SDL_SCANCODE_A]) b |= ARC_BTN_LEFT;
  if (k[SDL_SCANCODE_RIGHT] || k[SDL_SCANCODE_D]) b |= ARC_BTN_RIGHT;
  if (k[SDL_SCANCODE_Z] || k[SDL_SCANCODE_J]) b |= ARC_BTN_A;
  if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_K]) b |= ARC_BTN_B;
  if (k[SDL_SCANCODE_C] || k[SDL_SCANCODE_U]) b |= ARC_BTN_X;
  if (k[SDL_SCANCODE_V] || k[SDL_SCANCODE_I]) b |= ARC_BTN_Y;
  if (k[SDL_SCANCODE_Q]) b |= ARC_BTN_L1;
  if (k[SDL_SCANCODE_E]) b |= ARC_BTN_R1;
  if (k[SDL_SCANCODE_1]) b |= ARC_BTN_L2;
  if (k[SDL_SCANCODE_3]) b |= ARC_BTN_R2;
  if (k[SDL_SCANCODE_RETURN]) b |= ARC_BTN_START;
  if (k[SDL_SCANCODE_BACKSPACE] || k[SDL_SCANCODE_TAB]) b |= ARC_BTN_SELECT;
  if (k[SDL_SCANCODE_F]) b |= ARC_BTN_L3;
  if (k[SDL_SCANCODE_G]) b |= ARC_BTN_R3;
  if (!O.full_buttons) b &= ARC_BTN_CORE;
  g_live.buttons = b;
  int mx, my;
  const bool down = SDL_GetMouseState(&mx, &my) & SDL_BUTTON_LMASK;
  g_live.x = down ? std::clamp(mx / O.scale, 0, g_w - 1) : -1;
  g_live.y = down ? std::clamp(my / O.scale, 0, g_h - 1) : -1;
}
#else
void pumpWindow() {}
#endif

void usage() {
  puts("usage: <game> [--display mono|color] [--window] [--realtime] [--frames N] [--snap 1,30,60] [--out DIR]\n"
       "              [--input FILE] [--record FILE] [--wav FILE] [--saves DIR] [--lang uk|en] [--scale N]\n"
       "              [--buttons full|core] [--touch] [--heap-kib N] [--psram-kib N] [--hang-timeout SECONDS]\n"
       "input/record file: lines '<frame> <buttons>', e.g. '30 A+RIGHT', '45 -' (held from that frame on);\n"
       "with --touch also '60 @160,120', a finger on that pixel of the panel");
  exit(2);
}

size_t heapBytes(const std::string &arg) {
  if (arg.empty() || arg.find_first_not_of("0123456789") != std::string::npos) usage();
  const unsigned long long kib = strtoull(arg.c_str(), nullptr, 10);
  if (kib > UINT32_MAX / 1024) usage();
  return size_t(kib) * 1024;
}
}  // namespace

// System apps: os/launcher/sim/sim_sysapp.cpp sets this when it is linked in (only for a
// module with "kind": "system"); for games it stays NULL and system_app() returns NULL.
const ArcInterface *(*arclet_sim_system_app)() = nullptr;

#ifdef ARCLET_SIM_MATCH
#include "engine/service_ops.h"
static int sessionFD = -1;
static int controlAction;
static arclet::Match runtimeCandidate;
static bool runtimeWaiting;
static uint32_t runtimeStart;
static ArcInstanceResult runtimeAdmission;
static int32_t simSession(int32_t op,uint32_t,ArcLocal *msg) {
  if (op==ARC_OP_MATCH_POLL || op==ARC_OP_MATCH_SEND) return onlineMatch.poll(op,*msg,pMillis());
  if (op==ARC_OP_SESSION_BEGIN && !controlAction) {
    ArcSessionRequest req;
    memcpy(&req,msg->data,sizeof req);
    if (req.limit>128 || !arcSessionActionKnown(req.action)) return -1;
    int bytes=sizeof req+(req.action==ARC_GAME_RPC ? req.limit : req.action>=ARC_QUEUE_JOIN ? 65 : 0);
    if (send(sessionFD,msg->data,bytes,MSG_DONTWAIT)!=bytes) return -1;
    controlAction=req.action;
    return 0;
  }
  if (op!=ARC_OP_SESSION_RESULT || !controlAction) return -1;
  if (runtimeWaiting) {
    ArcLocal packet{};
    uint32_t now=pMillis();
    runtimeCandidate.poll(ARC_OP_MATCH_POLL,packet,now);
    if (packet.state==ARC_LOCAL_PLAYING) {
      onlineMatch.take(runtimeCandidate);
      memcpy(msg->data,&runtimeAdmission,sizeof runtimeAdmission);
      runtimeWaiting=false;controlAction=0;
      return 200;
    }
    if (packet.state==ARC_LOCAL_LOST||now-runtimeStart>=3500) {
      runtimeCandidate.finish();
      runtimeWaiting=false;controlAction=0;
      return -1;
    }
    return 0;
  }
  struct Response {int32_t status; ArcSessionResult result; char ticket[65],host[256];} reply{};
  static_assert(sizeof(ArcSessionResult)==184 && sizeof(ArcSessionRequest)==92);
  int n=recv(sessionFD,&reply,sizeof reply,MSG_DONTWAIT);
  if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) return 0;
  int action=controlAction;
  controlAction=0;
  if (n<4) return -1;
  if (reply.status!=200) return reply.status;
  if (action>=ARC_INSTANCE_PREPARE) {
    memcpy(&runtimeAdmission,&reply.result,sizeof runtimeAdmission);
    if (!runtimeAdmission.id) return -1;
    if (action==ARC_INSTANCE_PREPARE) {
      memcpy(msg->data,&runtimeAdmission,sizeof runtimeAdmission);
      return 200;
    }
    if (onlineMatch.hasAdmission(reply.ticket)) {
      memcpy(msg->data,&runtimeAdmission,sizeof runtimeAdmission);
      return 200;
    }
    runtimeStart=pMillis();
    if (!runtimeCandidate.open(reply.host,reply.ticket,runtimeStart)) return -1;
    runtimeWaiting=true;controlAction=action;
    return 0;
  }
  if (reply.ticket[0] && !onlineMatch.open(reply.host,reply.ticket,pMillis())) return -1;
  if (action==ARC_SESSION_LEAVE || action==ARC_ROOM_LEAVE) onlineMatch.finish();
  memcpy(msg->data,&reply.result,sizeof reply.result);
  return 200;
}
#endif
int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { if (i + 1 >= argc) usage(); return argv[++i]; };
    if (a == "--display") O.color = next() == "color";
    else if (a == "--window") O.window = true;
    else if (a == "--realtime") O.realtime = true;
    else if (a == "--frames") O.frames = atoi(next().c_str());
    else if (a == "--heap-kib") O.heap_bytes = heapBytes(next());
    else if (a == "--psram-kib") O.psram_bytes = heapBytes(next());
    else if (a == "--snap") { std::string s = next(); for (char *p = strtok(&s[0], ","); p; p = strtok(nullptr, ",")) O.snaps.insert(atoi(p)); }
    else if (a == "--out") O.out = next();
    else if (a == "--input") O.input = next();
    else if (a == "--record") O.record = next();
    else if (a == "--wav") O.wav = next();
    else if (a == "--saves") O.saves = next();
    else if (a == "--lang") O.lang = next() == "uk" ? ARC_LANG_UK : ARC_LANG_EN;
    else if (a == "--scale") O.scale = atoi(next().c_str());
    else if (a == "--buttons") O.full_buttons = next() != "core";
    else if (a == "--touch") O.touch = true;
    else if (a == "--hang-timeout") O.hang_timeout_s = atoi(next().c_str());
    else usage();
  }
#ifndef ARCLET_SIM_SDL
  if (O.window) { puts("[sim] built without SDL2: window mode is not available, running headless"); O.window = false; }
#endif
  if (!O.color) { g_w = 128; g_h = 64; O.scale *= 2; }
  g_screen.assign(size_t(g_w) * g_h, 0);
  mkdir(O.out.c_str(), 0755);
  if (!O.input.empty()) {
    FILE *f = fopen(O.input.c_str(), "r");
    if (!f) { printf("[sim] cannot read %s\n", O.input.c_str()); return 2; }
    char line[256];
    while (fgets(line, sizeof line, f)) {
      int fr; char btn[200];
      if (line[0] != '#' && sscanf(line, "%d %199s", &fr, btn) == 2) {
        Held &h = g_script[fr];
        h.buttons = parseButtons(btn);
        if (const char *finger = strchr(btn, '@')) sscanf(finger, "@%d,%d", &h.x, &h.y);
      }
    }
    fclose(f);
  }
  if (!O.record.empty()) g_rec = fopen(O.record.c_str(), "w");
  g_start = std::chrono::steady_clock::now();
  const uint32_t watchdog_ms = O.hang_timeout_s >= 0
      ? uint32_t(O.hang_timeout_s) * 1000u
      : (O.window ? 0u : 10000u);
#ifdef ARCLET_SIM_SDL
  if (O.window) sdlBegin();
#endif

  engine::Platform p = {};
#ifdef ARCLET_LOCAL_GAME
  extern int32_t simLocal(int32_t, uint32_t, ArcLocal *);
  p.service = simLocal;
#endif
#ifdef ARCLET_SIM_MATCH
  if (const char *fd = getenv("ARCLET_SESSION_FD")) {
    sessionFD=atoi(fd);
    unsetenv("ARCLET_SESSION_FD");
    p.service=simSession;
  } else if (const char *ticket = getenv("ARCLET_MATCH_TICKET")) {
    const char *host = getenv("ARCLET_MATCH_HOST");
    if (!onlineMatch.open(host ? host : "arcletos.com", ticket, pMillis())) return 1;
    unsetenv("ARCLET_MATCH_TICKET");
    p.service = [](int32_t op, uint32_t, ArcLocal *info) -> int32_t {
      return op == ARC_OP_MATCH_POLL || op == ARC_OP_MATCH_SEND ? onlineMatch.poll(op,*info,pMillis()) : -1;
    };
  }
#endif
  p.version = ARCLET_VERSION;
  p.panel = O.color ? ARC_PANEL_COLOR : ARC_PANEL_MONO;
  p.panel_w = uint16_t(O.color ? g_w : 128);  // a mono panel is 128x64, shown scaled
  p.panel_h = uint16_t(O.color ? g_h : 64);
  p.millis = pMillis; p.micros = pMicros; p.delay_ms = pDelay; p.random32 = pRandom; p.log = pLog;
  p.buttons = pButtons; p.input_info = pInputInfo; p.stick = pStick;
  if (O.touch) p.pointer = pPointer;
  p.present_mono = pPresentMono; p.present_frame = pPresentFrame;
  p.named_save_read = pNamedRead; p.named_save_list = pNamedList; p.named_save_delete = pNamedDelete;
  p.named_save_begin = pNamedBegin; p.named_save_append = pNamedAppend; p.named_save_finish = pNamedFinish;
  p.language = pLanguage; p.battery = pBattery; p.caps = pCaps;
  p.net_status = pNetStatus; p.time_unix = pTimeUnix; p.http_get = pHttpGet;
  p.content_save = pContentSave; p.content_load = pContentLoad; p.content_size = pContentSize;
  p.content_erase = pContentErase;
  p.achievement = [](const char *code, const char *, uint32_t goal, uint32_t progress) -> int32_t {
    if (!code || !goal || progress > goal) return -1;
    auto key = std::string("#ach-") + code;
    uint32_t old = 0;
    if (pNamedRead(key.c_str(), 0, &old, sizeof old) == sizeof old && old >= progress) return 0;
    if (arc_save_write(&engine::sys(), key.c_str(), &progress, sizeof progress) != 0) return -1;
    return progress == goal ? 1 : 0;
  };
  p.system_app = arclet_sim_system_app;
  game_memory.begin({
      [](size_t n, bool) { return malloc(n); }, free,
      [](bool external, size_t &available, size_t &largest) {
        available = largest = external ? O.psram_bytes : O.heap_bytes;
      }}, 0);
  p.memory_alloc = [](size_t n, int external) { return game_memory.allocate(n, external); };
  p.memory_resize = [](void *ptr, size_t n, int external) { return game_memory.resize(ptr, n, external); };
  p.memory_free = [](void *ptr) { game_memory.release(ptr); };
  p.memory_stats = [](ArcMemoryStats *stats) { *stats = game_memory.stats(); };
  p.memory_active = [] { return game_memory.active(); };
#ifdef ARCLET_SIM_RESOURCES
  g_resource = fopen(ARCLET_SIM_RESOURCES, "rb");
  const long bytes = g_resource && fseek(g_resource, 0, SEEK_END) == 0 ? ftell(g_resource) : -1;
  if (bytes < 0 || bytes > INT32_MAX) {
    fputs("[sim] could not open package resources\n", stderr);
    if (g_resource) fclose(g_resource);
    return 1;
  }
  g_resource_size = uint32_t(bytes);
  p.resource_size = [] { return g_resource_size; };
  p.resource_read = readResource;
#endif
  engine::bind(p);
  engine::beginGame();
#ifdef ARCLET_SIM_R3D
  // A board loads the 3D driver module next to the game; here it is linked in.
  if (p.panel == ARC_PANEL_COLOR && !engine::render3dAttach(arc_driver_main))
    fputs("[sim] the 3D driver refused to start\n", stderr);
#endif
  // The game's own view of the interfaces, bound after the driver (3D) is attached.
  static ArcSys game_sys;
  arc_sys_bind(&engine::host(), &game_sys);
  arc_sys = &game_sys;
#ifdef ARCLET_SIM_RAM_MIN
  const auto memory = game_memory.stats();
  if (uint64_t(memory.internal.limit) + memory.external.limit < ARCLET_SIM_RAM_MIN) {
    fputs("[sim] not enough memory for the declared game heap\n", stderr);
    finish(-1);
  }
#endif
  startWatchdog(watchdog_ms);
  const int code = game_main(arc_sys);
#ifdef ARCLET_SIM_MATCH
  onlineMatch.finish();
#endif
  finish(code);
}
