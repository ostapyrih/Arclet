#include "engine/api.h"

#include <atomic>
#include <string.h>

#include "engine/mixer.h"

namespace arclet::engine {

namespace {
Platform P;
std::atomic<bool> g_exit{false};
bool g_exit_reported = false;
volatile int g_event = ARC_EVENT_NONE;

// ---- input state (spec 4.4 "Введення")
struct Input {
  uint16_t now = 0, prev = 0;
  uint16_t frames[16] = {};
  uint16_t repeat = 0;
  uint32_t rep_delay = 0, rep_rate = 0;
  uint32_t rep_next[16] = {};  // one per button bit
} in;

void inputUpdate() {
  in.prev = in.now;
  in.now = P.buttons();
  in.repeat = 0;
  const uint32_t t = P.millis();
  for (int b = 0; b < 16; b++) {
    const uint16_t bit = uint16_t(1 << b);
    if (!(in.now & bit)) { in.frames[b] = 0; continue; }
    if (in.frames[b] < 0xFFFF) in.frames[b]++;
    if (!(in.prev & bit)) {
      in.repeat |= bit;
      in.rep_next[b] = t + in.rep_delay;
    } else if (in.rep_delay && int32_t(t - in.rep_next[b]) >= 0) {
      in.repeat |= bit;
      in.rep_next[b] = t + (in.rep_rate ? in.rep_rate : in.rep_delay);
    }
  }
}

// ---- frame timing
uint32_t g_frame_ms = 33, g_last_frame = 0, g_frames = 0;
uint32_t g_frame_rate = 0, g_frame_remainder = 0, g_frame_fraction = 0;

// ---- SystemApi functions
uint32_t aMillis() { return P.millis(); }
uint32_t aMicros() { return P.micros(); }
void aDelay(uint32_t ms) { P.delay_ms(ms); }
void aInputUpdate() { inputUpdate(); }
uint16_t aHeld() { return in.now; }
uint16_t aPressed() { return in.now & ~in.prev; }
void aPresentMono(const uint8_t *f) { P.present_mono(f); }
int aShouldExit() { return g_exit ? 1 : 0; }
void aLog(const char *m) { P.log(m); }
uint32_t aRandom() { return P.random32(); }

// saves: slots "#0".."#3", EEPROM "#E", key-value by name
bool slotName(uint32_t slot, char out[3]) {
  out[0] = '#'; out[2] = 0;
  if (slot < ARC_SAVE_SLOTS) out[1] = char('0' + slot);
  else if (slot == ARC_SAVE_EEPROM) out[1] = 'E';
  else return false;
  return true;
}
int32_t aSaveLoad(uint32_t s, void *b, uint32_t n) { char k[3]; return slotName(s, k) ? P.save_get(k, b, n) : ARC_SAVE_EBADNAME; }
int32_t aSaveStore(uint32_t s, const void *b, uint32_t n) { char k[3]; return slotName(s, k) ? P.save_set(k, b, n) : ARC_SAVE_EBADNAME; }
int32_t aSaveErase(uint32_t s) { char k[3]; return slotName(s, k) ? P.save_erase(k) : ARC_SAVE_EBADNAME; }
int32_t aKvGet(const char *k, void *b, uint32_t n) { return (k && k[0] != '#') ? P.save_get(k, b, n) : ARC_SAVE_EBADNAME; }
int32_t aKvSet(const char *k, const void *b, uint32_t n) { return (k && k[0] != '#') ? P.save_set(k, b, n) : ARC_SAVE_EBADNAME; }

// tones: channel 0 of the mixer
uint16_t g_tone_buf[2][3];
int g_tone_cur = 0;
void aTone(uint32_t hz, uint32_t ms) {
  CriticalGameCall guard;
  if (hz == 0 && ms == 0) return mixer::stop(0);
  g_tone_cur ^= 1;
  uint16_t *b = g_tone_buf[g_tone_cur];
  b[0] = uint16_t(hz); b[1] = uint16_t(ms ? ms : 0); b[2] = 0x8000;
  mixer::sequence(b);
}
void aToneSeq(const uint16_t *s) { CriticalGameCall guard; mixer::sequence(s); }
void aToneStop() { CriticalGameCall guard; mixer::stop(0); }
int aTonePlaying() { CriticalGameCall guard; return mixer::channelBusy(0) ? 1 : 0; }

// 0.5
const char *aVersion() { return P.version; }
uint32_t aDisplayClass() { return P.display_class; }
int aBattery() { return P.battery ? P.battery() : -1; }
void aRumble(uint32_t ms) { if (P.rumble) P.rumble(ms); }
void aExit() { requestExit(); }
int aPollEvent() {
  if (g_exit && !g_exit_reported) { g_exit_reported = true; return ARC_EVENT_EXIT; }
  const int e = g_event;
  g_event = ARC_EVENT_NONE;
  return e;
}
int aLanguage() { return P.language ? P.language() : ARC_LANG_EN; }

void aSetFrameRate(uint32_t fps) {
  g_frame_rate = fps;
  g_frame_ms = fps ? 1000 / fps : 33;
  g_frame_remainder = fps ? 1000 % fps : 0;
  g_frame_fraction = fps / 2;
}
uint32_t aNextFrame() {
  // Carry fractional milliseconds so 60 FPS alternates between 16 and 17 ms.
  uint32_t period = g_frame_ms;
  if (g_frame_rate) {
    g_frame_fraction += g_frame_remainder;
    if (g_frame_fraction >= g_frame_rate) {
      g_frame_fraction -= g_frame_rate;
      ++period;
    }
  }
  for (;;) {
    const uint32_t now = P.millis();
    const int32_t left = int32_t(g_last_frame + period - now);
    if (left <= 0 || g_exit) break;
    P.delay_ms(left > 1 ? uint32_t(left - 1) : 1);
  }
  const uint32_t now = P.millis();
  const uint32_t dt = g_frames ? now - g_last_frame : period;
  // Late frames do not try to catch up (no bursts after a hiccup).
  g_last_frame = (now - g_last_frame > period * 2) ? now : g_last_frame + period;
  g_frames++;
  inputUpdate();
  return dt;
}
uint32_t aFrameCount() { return g_frames; }

uint16_t aReleased() { return in.prev & ~in.now; }
uint16_t aButtonFrames(uint32_t button) {
  for (int b = 0; b < 16; b++) if (button == (1u << b)) return in.frames[b];
  return 0;
}
void aSetRepeat(uint32_t d, uint32_t r) { in.rep_delay = d; in.rep_rate = r; }
uint16_t aRepeat() { return in.repeat; }
uint32_t aSources() { return P.input_sources ? P.input_sources() : ARC_INPUT_BUTTONS; }
int16_t aStick(uint32_t axis) { return P.stick ? P.stick(axis) : 0; }

void *allocateFrame(size_t bytes) { return P.memory_alloc(bytes, true); }
bool managedCanvas() { return P.memory_active && P.memory_active(); }

int aGfxBegin(uint32_t mode) {
  if (P.wait_frame) P.wait_frame();
  CriticalGameCall guard;
  if (managedCanvas()) return gfxBegin(mode, P.display_class, allocateFrame, P.memory_free);
  return gfxBegin(mode, P.display_class);
}
void aEndFrame() {
  if (!gfxActive()) return;
  const FrameRef f = gfxSwap();
  if (f.w == 128 && f.h == 64 && P.display_class == ARC_DISPLAY_MONO) {
    static uint8_t mono[2][1024];
    static int cur = 0;
    cur ^= 1;
    frameToMono(f, mono[cur]);  // cheap at 128x64; colour frames are converted by the display task
    P.present_mono(mono[cur]);
  } else {
    P.present_frame(f);  // returns once the previous frame is no longer read
  }
  gfxFlip();
}

const char *aTr(const ArcStrings *t, uint32_t id) {
  if (!t || id >= t->count) return "";
  const int lang = aLanguage();
  const char *s = (lang >= 0 && lang < ARC_LANG_COUNT) ? t->strings[lang * t->count + id] : nullptr;
  if (!s) s = t->strings[ARC_LANG_EN * t->count + id];
  return s ? s : "";
}

void aSndNote(uint32_t ch, uint32_t w, uint32_t hz, uint32_t v, uint32_t ms) {
  CriticalGameCall guard;
  mixer::note(ch, w, hz, v, ms);
}
void aSndSample(uint32_t ch, const ArcSample *s, uint32_t v) { CriticalGameCall guard; mixer::sample(ch, s, v); }
void aSndStop(uint32_t ch) { CriticalGameCall guard; mixer::stop(ch); }
void aMusicPlay(const ArcSong *s) { CriticalGameCall guard; mixer::musicPlay(s); }
void aMusicStop() { CriticalGameCall guard; mixer::musicStop(); }
int aMusicPlaying() { CriticalGameCall guard; return mixer::musicPlaying() ? 1 : 0; }
const ArcCaps *aCaps() {
  static ArcCaps fallback;  // a platform without caps: the Arduboy-class minimum
  if (P.caps) return P.caps();
  fallback.size = sizeof(ArcCaps);
  fallback.display_class = uint8_t(P.display_class);
  fallback.buttons = ARC_BTN_CORE;
  return &fallback;
}

int aNetStatus() { return P.net_status ? P.net_status() : ARC_NET_OFF; }
uint32_t aTimeUnix() { return P.time_unix ? P.time_unix() : 0; }
int32_t aHttpGet(const char *url, void *buf, uint32_t size, int32_t *status) {
  if (status) *status = 0;
  return P.http_get ? P.http_get(url, buf, size, status) : ARC_NET_EOFFLINE;
}
int32_t aContentSave(const char *n, const void *d, uint32_t size) {
  return P.content_save ? P.content_save(n, d, size) : ARC_CONTENT_EIO;
}
int32_t aContentLoad(const char *n, uint32_t off, void *b, uint32_t size) {
  return P.content_load ? P.content_load(n, off, b, size) : 0;
}
int32_t aContentSize(const char *n) { return P.content_size ? P.content_size(n) : 0; }
int32_t aContentErase(const char *n) { return P.content_erase ? P.content_erase(n) : 0; }
int32_t aLocal(int32_t op, uint32_t arg, ArcLocal *info) {
  return P.local && info ? P.local(op, arg, info) : -1;
}

int32_t aAchievement(const char *code, const char *title, uint32_t goal, uint32_t progress) {
  if (!P.achievement) return -1;
  int32_t result = P.achievement(code, title, goal, progress);
  if (result == 1) {
    showSystemScreen(aLanguage() == ARC_LANG_UK ? "Досягнення" : "Unlocked", title);
    for (int i = 0; i < 80 && !exitRequested(); ++i) P.delay_ms(10);
  }
  return result;
}

const void *aSystemApp() { return P.system_app ? P.system_app() : nullptr; }
void *aMemoryAlloc(size_t bytes, int external) { return P.memory_alloc ? P.memory_alloc(bytes, external) : nullptr; }
void *aMemoryResize(void *ptr, size_t bytes, int external) {
  return P.memory_resize ? P.memory_resize(ptr, bytes, external) : nullptr;
}
void aMemoryFree(void *ptr) { if (P.memory_free) P.memory_free(ptr); }
void aMemoryStats(ArcMemoryStats *stats) {
  if (!stats) return;
  if (P.memory_stats) P.memory_stats(stats);
  else *stats = {};
}

uint32_t aResourceSize() { return P.resource_size ? P.resource_size() : 0; }
int32_t aResourceRead(uint32_t offset, void *buf, uint32_t size) {
  return P.resource_read ? P.resource_read(offset, buf, size) : 0;
}
const uint8_t *aResourceMap() { return P.resource_map ? P.resource_map() : nullptr; }

template <auto Hook, typename... Args>
int32_t namedSave(Args... args) {
  auto call = P.*Hook;
  return call ? call(args...) : ARC_SAVE_EIO;
}

SystemApi g_api = {
    ARCLET_ABI_MAJOR, ARCLET_ABI_MINOR,
    aMillis, aDelay, aInputUpdate, aHeld, aPressed, aPresentMono, aShouldExit, aLog,
    aMicros, aRandom,
    aSaveLoad, aSaveStore, aSaveErase, aKvGet, aKvSet,
    aTone, aToneSeq, aToneStop, aTonePlaying,
    aVersion, aDisplayClass, aBattery, aRumble, aExit, aPollEvent, aLanguage,
    aSetFrameRate, aNextFrame, aFrameCount,
    aReleased, aButtonFrames, aSetRepeat, aRepeat, aSources, aStick,
    aGfxBegin, gfxWidth, gfxHeight, gfxPalette, gfxMonoMap, gfxRemap, gfxCamera, gfxClip, gfxClear,
    gfxPixel, gfxGetPixel, gfxLine, gfxRect, gfxFillRect, gfxCircle, gfxFillCircle, gfxSprite,
    gfxTilemap, aEndFrame,
    fontBuiltin, textFont, textDraw, textWidth, textBox, aTr,
    aSndNote, aSndSample, aSndStop, aMusicPlay, aMusicStop, aMusicPlaying,
    aCaps,
    aNetStatus, aTimeUnix, aHttpGet, aContentSave, aContentLoad, aContentSize, aContentErase,
    aSystemApp, aAchievement, aLocal,
    aMemoryAlloc, aMemoryResize, aMemoryFree, aMemoryStats,
    aResourceSize, aResourceRead, aResourceMap,
    namedSave<&Platform::named_save_read>, namedSave<&Platform::named_save_list>,
    namedSave<&Platform::named_save_delete>, namedSave<&Platform::named_save_begin>,
    namedSave<&Platform::named_save_append>, namedSave<&Platform::named_save_finish>,
};
}  // namespace

void bind(const Platform &p) { P = p; }
const SystemApi &api() { return g_api; }

void beginGame() {
  g_exit = false;
  g_exit_reported = false;
  g_event = ARC_EVENT_NONE;
  in = Input{};
  aSetFrameRate(0);
  g_frames = 0;
  g_last_frame = P.millis();
  mixer::reset();
}

void endGame() {
  if (P.wait_frame) P.wait_frame();
  mixer::reset();
  gfxShutdown();
}

CriticalGameCall::CriticalGameCall() {
  if (P.critical_game_call) P.critical_game_call(true);
}

CriticalGameCall::~CriticalGameCall() {
  if (P.critical_game_call) P.critical_game_call(false);
}

int beginUi(int w, int h) {
  if (P.wait_frame) P.wait_frame();
  CriticalGameCall guard;
  if (managedCanvas()) return gfxBeginUi(w, h, allocateFrame, P.memory_free);
  return gfxBeginUi(w, h);
}

void showSystemScreen(const char *title, const char *text) {
  // The overlay shares one palette between its two pixel buffers.
  if (P.wait_frame) P.wait_frame();
  FrameRef f;
  {
    CriticalGameCall guard;
    if (!gfxSystemBegin()) return;
    constexpr uint32_t kInk = 7;  // white in the default palette
    gfxClear(0);
    textDraw(title, 64, 3, kInk, ARC_ALIGN_CENTER);
    gfxLine(4, 15, 123, 15, kInk);
    textBox(text, 4, 21, 120, kInk, ARC_ALIGN_CENTER);
    f = gfxSystemEnd();
  }
  if (!f.pixels) return;
  if (P.display_class == ARC_DISPLAY_MONO) {
    static uint8_t mono[1024];
    frameToMono(f, mono);
    P.present_mono(mono);
  } else {
    P.present_frame(f);
  }
}

void requestExit() { g_exit = true; }
bool exitRequested() { return g_exit; }
void pushEvent(int ev) { g_event = ev; }

}  // namespace arclet::engine
