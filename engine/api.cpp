#include "engine/api.h"
#include "engine/native_abi_layout.h"

#include <atomic>
#include <string.h>

#include "engine/mixer.h"
#include "engine/render3d.h"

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
uint32_t g_frame_ms = 33, g_frame_target = 0, g_last_frame = 0, g_frames = 0;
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
  const uint32_t target = g_frame_target + period;
  for (;;) {
    const uint32_t now = P.millis();
    const int32_t left = int32_t(target - now);
    if (left <= 0 || g_exit) break;
    P.delay_ms(left > 1 ? uint32_t(left - 1) : 1);
  }
  const uint32_t now = P.millis();
  const uint32_t dt = g_frames ? now - g_last_frame : period;
  g_last_frame = now;
  // Keep the cadence through small overruns, but rebase it after a hiccup.
  // The actual start sample above, not this pacing target, measures elapsed time.
  g_frame_target = (now - g_frame_target > period * 2) ? now : target;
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
  if (!t || !t->strings || id >= t->count) return "";
  // ABI 0.1 assets contain exactly two rows, EN then UK, with no row count.
  // New system languages must fall back to EN rather than reading a new row.
  const unsigned row = aLanguage() == ARC_LANG_UK ? 1u : 0u;
  const char *s = t->strings[row * t->count + id];
  if (!s) s = t->strings[id];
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
  static ArcCaps c;
  if (P.caps) {
    c = *P.caps();
  } else {  // a platform without caps: the Arduboy-class minimum
    c = ArcCaps{};
    c.display_class = uint8_t(P.display_class);
    c.buttons = ARC_BTN_CORE;
  }
  c.size = sizeof(ArcCaps);
  gfxRenderCaps(c);  // the engine knows how frames are drawn
  const ArcRender3d *r3d = render3d();
  c.render3d = r3d ? uint8_t(r3d->version) : 0;
  c.effects3d = r3d ? r3d->effects : 0;
  return &c;
}

// 3D goes to the game's render3d driver (render3d.h), if one is attached.
int32_t r3dTexture(const ArcTexture3 *t) { auto *d = render3d(); return d ? d->texture(t) : ARC_GFX_EUNSUPPORTED; }
int32_t r3dMesh(const ArcMesh3 *m) { auto *d = render3d(); return d ? d->mesh(m) : ARC_GFX_EUNSUPPORTED; }
void r3dTouch(int32_t h) { if (auto *d = render3d()) d->touch(h); }
void r3dRelease(int32_t h) { if (auto *d = render3d()) d->release(h); }
int32_t r3dBegin(const ArcView3 *v) { auto *d = render3d(); return d ? d->begin(v) : ARC_GFX_EUNSUPPORTED; }
int32_t r3dDraw(int32_t mesh, const ArcDraw3 *dr) {
  auto *d = render3d();
  return d ? d->draw(mesh, dr) : ARC_GFX_EUNSUPPORTED;
}
int32_t r3dFace(const ArcVertex3 *v, const ArcMaterial3 *m) {
  auto *d = render3d();
  return d ? d->face(v, m) : ARC_GFX_EUNSUPPORTED;
}
int32_t r3dShadow(const ArcShadow3 *s) { auto *d = render3d(); return d ? d->shadow(s) : ARC_GFX_EUNSUPPORTED; }
int32_t r3dEffect(uint32_t e, uint32_t strength) {
  auto *d = render3d();
  return d ? d->effect(e, strength) : ARC_GFX_EUNSUPPORTED;
}
int32_t r3dEnd(int x, int y) { auto *d = render3d(); return d ? d->end(x, y) : ARC_GFX_EUNSUPPORTED; }
uint32_t r3dPick(int x, int y) { auto *d = render3d(); return d ? d->pick(x, y) : 0; }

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

// Named initialization makes a stale positional initializer impossible when a
// new compatible slot is appended. This table is immutable across sessions.
constexpr SystemApi makeGameApi() {
  SystemApi api{};
  api.abi_major = ARCLET_ABI_MAJOR;
  api.abi_minor = ARCLET_ABI_MINOR;
  api.millis = aMillis;
  api.delay_ms = aDelay;
  api.input_update = aInputUpdate;
  api.buttons_held = aHeld;
  api.buttons_pressed = aPressed;
  api.present_mono = aPresentMono;
  api.should_exit = aShouldExit;
  api.log = aLog;
  api.micros = aMicros;
  api.random32 = aRandom;
  api.tone = aTone;
  api.tone_sequence = aToneSeq;
  api.tone_stop = aToneStop;
  api.tone_playing = aTonePlaying;
  api.system_version = aVersion;
  api.display_class = aDisplayClass;
  api.battery_percent = aBattery;
  api.rumble = aRumble;
  api.exit_to_launcher = aExit;
  api.poll_event = aPollEvent;
  api.language = aLanguage;
  api.set_frame_rate = aSetFrameRate;
  api.next_frame = aNextFrame;
  api.frame_count = aFrameCount;
  api.buttons_released = aReleased;
  api.button_frames = aButtonFrames;
  api.set_repeat = aSetRepeat;
  api.buttons_repeat = aRepeat;
  api.input_sources = aSources;
  api.stick = aStick;
  api.gfx_begin = aGfxBegin;
  api.gfx_width = gfxWidth;
  api.gfx_height = gfxHeight;
  api.gfx_palette = gfxPalette;
  api.gfx_mono_map = gfxMonoMap;
  api.gfx_remap = gfxRemap;
  api.gfx_camera = gfxCamera;
  api.gfx_clip = gfxClip;
  api.gfx_clear = gfxClear;
  api.gfx_pixel = gfxPixel;
  api.gfx_line = gfxLine;
  api.gfx_rect = gfxRect;
  api.gfx_fill_rect = gfxFillRect;
  api.gfx_circle = gfxCircle;
  api.gfx_fill_circle = gfxFillCircle;
  api.gfx_image = gfxImage;
  api.gfx_surface = gfxSurface;
  api.gfx_touch = gfxTouch;
  api.gfx_release = gfxRelease;
  api.gfx_draw = gfxDraw;
  api.gfx_tilemap = gfxTilemap;
  api.gfx_effect = gfxEffect;
  api.gfx_tag = gfxTag;
  api.gfx_pick = gfxPick;
  api.gfx_end_frame = aEndFrame;
  api.r3d_texture = r3dTexture;
  api.r3d_mesh = r3dMesh;
  api.r3d_touch = r3dTouch;
  api.r3d_release = r3dRelease;
  api.r3d_begin = r3dBegin;
  api.r3d_draw = r3dDraw;
  api.r3d_face = r3dFace;
  api.r3d_shadow = r3dShadow;
  api.r3d_effect = r3dEffect;
  api.r3d_end = r3dEnd;
  api.r3d_pick = r3dPick;
  api.gfx_font = gfxFont;
  api.font_data = fontData;
  api.text_font = textFontHandle;
  api.text_draw = textDraw;
  api.text_width = textWidth;
  api.text_box = textBox;
  api.tr = aTr;
  api.snd_note = aSndNote;
  api.snd_sample = aSndSample;
  api.snd_stop = aSndStop;
  api.music_play = aMusicPlay;
  api.music_stop = aMusicStop;
  api.music_playing = aMusicPlaying;
  api.caps = aCaps;
  api.net_status = aNetStatus;
  api.time_unix = aTimeUnix;
  api.http_get = aHttpGet;
  api.content_save = aContentSave;
  api.content_load = aContentLoad;
  api.content_size = aContentSize;
  api.content_erase = aContentErase;
  api.system_app = aSystemApp;
  api.achievement = aAchievement;
  api.local = aLocal;
  api.memory_alloc = aMemoryAlloc;
  api.memory_resize = aMemoryResize;
  api.memory_free = aMemoryFree;
  api.memory_stats = aMemoryStats;
  api.resource_size = aResourceSize;
  api.resource_read = aResourceRead;
  api.resource_map = aResourceMap;
  api.named_save_read = namedSave<&Platform::named_save_read>;
  api.named_save_list = namedSave<&Platform::named_save_list>;
  api.named_save_delete = namedSave<&Platform::named_save_delete>;
  api.named_save_begin = namedSave<&Platform::named_save_begin>;
  api.named_save_append = namedSave<&Platform::named_save_append>;
  api.named_save_finish = namedSave<&Platform::named_save_finish>;
  return api;
}

constexpr SystemApi g_api = makeGameApi();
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
  g_frame_target = g_last_frame = P.millis();
  mixer::reset();
}

void endGame() {
  if (P.wait_frame) P.wait_frame();
  mixer::reset();
  render3dDetach();  // before the canvas: the driver releases its surface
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
