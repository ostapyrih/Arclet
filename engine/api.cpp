#include "engine/api.h"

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

ArcPointer g_pointer{};
ArcCanvasMode g_mode{};

void pointerUpdate() {
  const bool was = g_pointer.down;
  int16_t x = 0, y = 0;
  g_pointer.down = P.pointer && g_mode.scale && P.pointer(&x, &y);
  if (g_pointer.down) {
    g_pointer.x = int16_t((x - g_mode.x) / g_mode.scale);
    g_pointer.y = int16_t((y - g_mode.y) / g_mode.scale);
  }
  g_pointer.pressed = g_pointer.down && !was;
  g_pointer.released = !g_pointer.down && was;
}

void inputUpdate() {
  pointerUpdate();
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

// ---- core and input
uint32_t aMillis() { return P.millis(); }
uint32_t aMicros() { return P.micros(); }
void aDelay(uint32_t ms) { P.delay_ms(ms); }
uint16_t aHeld() { return in.now; }
uint16_t aPressed() { return in.now & ~in.prev; }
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

const char *aVersion() { return P.version; }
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
int16_t aStick(uint32_t axis) { return P.stick ? P.stick(axis) : 0; }
void aInputInfo(ArcInputInfo *out) {
  if (!out) return;
  ArcInputInfo i{};
  if (P.input_info) P.input_info(&i);
  else i.buttons = 0xFFFF;
  i.size = sizeof i;
  i.pointer = P.pointer ? 1 : 0;
  *out = i;
}

void *allocateFrame(size_t bytes) { return P.memory_alloc(bytes, true); }
bool managedCanvas() { return P.memory_active && P.memory_active(); }

// ---- display: the canvas modes of this panel (os/abi-1.0.md)

size_t canvasMemory() {
  if (!P.memory_stats || !managedCanvas()) return SIZE_MAX;
  ArcMemoryStats m{};
  P.memory_stats(&m);
  return m.internal.available + m.external.available;
}

void aDisplayInfo(ArcDisplayInfo *out) {
  if (!out) return;
  ArcDisplayInfo d{};
  d.size = sizeof d;
  d.panel = P.panel;
  d.portrait = P.panel_h > P.panel_w;
  d.w = P.panel_w;
  d.h = P.panel_h;
  d.formats = uint16_t(1u << ARC_CANVAS_INDEX4 | 1u << ARC_CANVAS_INDEX8);
  *out = d;
}
int32_t aDisplayChoose(const ArcCanvasRequest *request, ArcCanvasMode *out) {
  if (!request || !out) return ARC_GFX_EINVAL;
  return chooseCanvas(*request, P.panel, P.panel_w, P.panel_h, canvasMemory(), *out);
}
int32_t aDisplayOpen(const ArcCanvasMode *mode) {
  if (!mode || !mode->w || !mode->h || !mode->scale || mode->format > ARC_CANVAS_INDEX8 ||
      mode->w * mode->scale > P.panel_w || mode->h * mode->scale > P.panel_h)
    return ARC_GFX_EINVAL;
  if (P.wait_frame) P.wait_frame();
  CriticalGameCall guard;
  const int bpp = mode->format == ARC_CANVAS_INDEX8 ? 8 : 4;
  const int r = managedCanvas() ? gfxBegin(mode->w, mode->h, bpp, mode->scale, allocateFrame, P.memory_free)
                                : gfxBegin(mode->w, mode->h, bpp, mode->scale);
  if (r) {
    g_mode = {};
    return ARC_GFX_ENOMEM;
  }
  g_mode = *mode;
  g_mode.x = int16_t((P.panel_w - mode->w * mode->scale) / 2);
  g_mode.y = int16_t((P.panel_h - mode->h * mode->scale) / 2);
  return 0;
}
void aDisplayMode(ArcCanvasMode *out) { if (out) *out = g_mode; }

void present(const FrameRef &f) {
  if (P.panel == ARC_PANEL_MONO) {
    static uint8_t mono[2][1024];
    static int cur = 0;
    cur ^= 1;
    frameToMono(f, mono[cur]);  // cheap at 128x64; colour frames are converted by the display task
    P.present_mono(mono[cur]);
  } else {
    P.present_frame(f);  // returns once the previous frame is no longer read
  }
}
void aEndFrame() {
  if (!gfxActive()) return;
  present(gfxSwap());
  gfxFlip();
}

void aPointer(ArcPointer *out) { if (out) *out = g_pointer; }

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
#ifdef ARC_AUDIO_STREAM  // the pinned SDK has audio 1.1
int32_t aStreamOpen(int16_t *buffer, uint32_t frames, uint32_t rate) {
  CriticalGameCall guard;
  if (!P.caps || P.caps()->audio < 4) return -1;  // a piezo has no PCM
  return mixer::streamOpen(buffer, frames, rate);
}
uint32_t aStreamWrite(const int16_t *pcm, uint32_t frames) { CriticalGameCall guard; return mixer::streamWrite(pcm, frames); }
uint32_t aStreamSpace() { CriticalGameCall guard; return mixer::streamSpace(); }
void aStreamClose() { CriticalGameCall guard; mixer::streamClose(); }
#ifdef ARC_AUDIO_STEREO  // audio 1.2
void aSndPan(uint32_t ch, int32_t pan) { CriticalGameCall guard; mixer::pan(ch, pan); }
void aMusicMix(uint32_t volume, int32_t pan) { CriticalGameCall guard; mixer::musicMix(volume, pan); }
int32_t aStreamOpenStereo(int16_t *buffer, uint32_t frames, uint32_t rate) {
  CriticalGameCall guard;
  if (!P.caps || P.caps()->audio < 4) return -1;
  return mixer::streamOpen(buffer, frames, rate, 2);
}
#endif
#endif
const ArcCaps *aCaps() {
  static ArcCaps c;
  c = P.caps ? *P.caps() : ArcCaps{};
  c.size = sizeof(ArcCaps);
  return &c;
}

void aGfxInfo(ArcGfxInfo *out) {
  if (!out) return;
  ArcGfxInfo i{};
  gfxRenderInfo(i, P.panel);
  i.size = sizeof i;
  *out = i;
}

// 3D goes to the game's render3d driver (render3d.h), if one is attached; without one
// the r3d interface is not offered at all.
void r3dInfo(ArcR3dInfo *out) {
  if (!out) return;
  const ArcRender3d *d = render3d();
  ArcR3dInfo i{};
  i.size = sizeof i;
  i.version = d ? uint8_t(d->version) : 0;
  i.view_w = ARC_R3D_WIDTH;
  i.view_h = ARC_R3D_HEIGHT;
  i.effects = d ? d->effects : 0;
  *out = i;
}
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
// ---- the kernel's services (service_ops.h)
int32_t service(int32_t op, uint32_t arg, ArcLocal *info) {
  return P.service && info ? P.service(op, arg, info) : -1;
}
int32_t localHost(uint32_t channel, ArcLocal *s) { return service(ARC_OP_LOCAL_HOST, channel, s); }
int32_t localScan(uint32_t channel, ArcLocal *s) { return service(ARC_OP_LOCAL_SCAN, channel, s); }
int32_t localJoin(uint32_t room, ArcLocal *s) { return service(ARC_OP_LOCAL_JOIN, room, s); }
int32_t localReady(uint32_t ready, ArcLocal *s) { return service(ARC_OP_LOCAL_READY, ready, s); }
int32_t localStart(ArcLocal *s) { return service(ARC_OP_LOCAL_START, 0, s); }
int32_t localPoll(ArcLocal *s) { return service(ARC_OP_LOCAL_POLL, 0, s); }
int32_t localSend(ArcLocal *s) { return service(ARC_OP_LOCAL_SEND, 0, s); }
int32_t localLeave(ArcLocal *s) { return service(ARC_OP_LOCAL_LEAVE, 0, s); }

int32_t onlineBegin(const void *request, uint32_t size) {
  if (!request || size < sizeof(ArcSessionRequest) || size > ARC_LOCAL_MAX) return -1;
  ArcLocal msg{};
  memcpy(msg.data, request, size);
  msg.size = uint8_t(size);
  return service(ARC_OP_SESSION_BEGIN, 0, &msg);
}
int32_t onlineResult(void *out, uint32_t capacity) {
  ArcLocal msg{};
  const int32_t status = service(ARC_OP_SESSION_RESULT, 0, &msg);
  if (status && out) memcpy(out, msg.data, capacity < ARC_LOCAL_MAX ? capacity : ARC_LOCAL_MAX);
  return status;
}
int32_t matchPoll(ArcLocal *s) { return service(ARC_OP_MATCH_POLL, 0, s); }
int32_t matchSend(ArcLocal *s) { return service(ARC_OP_MATCH_SEND, 0, s); }

// Cloud Database and Files: the same calls on two operation ranges.
template <int32_t Base>
struct Cloud {
  static int32_t begin(const ArcDatabaseRequest *request) {
    if (!request) return ARC_DATABASE_INVALID;
    ArcLocal msg{};
    static_assert(sizeof(ArcDatabaseRequest) <= ARC_LOCAL_MAX, "request header fits one message");
    memcpy(msg.data, request, sizeof *request);
    msg.size = uint8_t(sizeof *request);
    return service(Base, 0, &msg);
  }
  static int32_t write(uint32_t offset, const void *data, uint32_t size) {
    if (!data && size) return ARC_DATABASE_INVALID;
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (uint32_t done = 0; done < size;) {
      ArcLocal msg{};
      const uint32_t n = size - done < ARC_LOCAL_MAX ? size - done : ARC_LOCAL_MAX;
      memcpy(msg.data, bytes + done, n);
      msg.size = uint8_t(n);
      if (const int32_t status = service(Base + 1, offset + done, &msg)) return status;
      done += n;
    }
    return 0;
  }
  static int32_t poll(ArcDatabaseResult *result) {
    ArcLocal msg{};
    const int32_t status = service(Base + 2, 0, &msg);
    if (result && msg.size >= sizeof *result) memcpy(result, msg.data, sizeof *result);
    return status;
  }
  static int32_t read(uint32_t offset, void *buf, uint32_t capacity) {
    if (!buf || !capacity) return ARC_DATABASE_INVALID;
    ArcLocal msg{};
    msg.size = uint8_t(capacity < ARC_LOCAL_MAX ? capacity : ARC_LOCAL_MAX);
    const int32_t n = service(Base + 3, offset, &msg);
    if (n > 0) memcpy(buf, msg.data, size_t(n));
    return n;
  }
  static int32_t cancel() {
    ArcLocal msg{};
    return service(Base + 4, 0, &msg);
  }
};

int32_t aAchievement(const char *code, const char *title, uint32_t goal, uint32_t progress) {
  if (!P.achievement) return -1;
  int32_t result = P.achievement(code, title, goal, progress);
  if (result == 1) {
    showSystemScreen(aLanguage() == ARC_LANG_UK ? "Досягнення" : "Unlocked", title);
    for (int i = 0; i < 80 && !exitRequested(); ++i) P.delay_ms(10);
  }
  return result;
}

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

// ---- the interface tables, version 1.0 unless said otherwise. Named initialization: a slot can only be
// filled under its own name. A new minor appends slots and raises the version.
template <class T>
constexpr T table(uint16_t id, uint32_t minor = 0) {
  T t{};
  t.hdr.id = id;
  t.hdr.version = ARC_VERSION(1, minor);
  t.hdr.size = sizeof(T);
  return t;
}

constexpr ArcCoreApi makeCore() {
  auto t = table<ArcCoreApi>(ARC_IF_CORE);
  t.millis = aMillis;
  t.micros = aMicros;
  t.delay_ms = aDelay;
  t.random32 = aRandom;
  t.log = aLog;
  t.system_version = aVersion;
  t.battery_percent = aBattery;
  t.language = aLanguage;
  t.should_exit = aShouldExit;
  t.exit_to_launcher = aExit;
  t.poll_event = aPollEvent;
  t.set_frame_rate = aSetFrameRate;
  t.next_frame = aNextFrame;
  t.frame_count = aFrameCount;
  t.caps = aCaps;
  return t;
}
constexpr ArcDisplayApi makeDisplay() {
  auto t = table<ArcDisplayApi>(ARC_IF_DISPLAY);
  t.info = aDisplayInfo;
  t.choose = aDisplayChoose;
  t.open = aDisplayOpen;
  t.mode = aDisplayMode;
  return t;
}
constexpr ArcGfxApi makeGfx() {
  auto t = table<ArcGfxApi>(ARC_IF_GFX);
  t.info = aGfxInfo;
  t.width = gfxWidth;
  t.height = gfxHeight;
  t.palette = gfxPalette;
  t.mono_map = gfxMonoMap;
  t.remap = gfxRemap;
  t.camera = gfxCamera;
  t.clip = gfxClip;
  t.clear = gfxClear;
  t.pixel = gfxPixel;
  t.line = gfxLine;
  t.rect = gfxRect;
  t.fill_rect = gfxFillRect;
  t.circle = gfxCircle;
  t.fill_circle = gfxFillCircle;
  t.image = gfxImage;
  t.surface = gfxSurface;
  t.touch = gfxTouch;
  t.release = gfxRelease;
  t.draw = gfxDraw;
  t.tilemap = gfxTilemap;
  t.effect = gfxEffect;
  t.tag = gfxTag;
  t.pick = gfxPick;
  t.end_frame = aEndFrame;
  return t;
}
constexpr ArcTextApi makeText() {
  auto t = table<ArcTextApi>(ARC_IF_TEXT);
  t.font = gfxFont;
  t.font_data = fontData;
  t.use = textFontHandle;
  t.draw = textDraw;
  t.width = textWidth;
  t.box = textBox;
  t.tr = aTr;
  return t;
}
constexpr ArcInputApi makeInput() {
  auto t = table<ArcInputApi>(ARC_IF_INPUT);
  t.info = aInputInfo;
  t.update = inputUpdate;
  t.held = aHeld;
  t.pressed = aPressed;
  t.released = aReleased;
  t.repeat = aRepeat;
  t.frames = aButtonFrames;
  t.set_repeat = aSetRepeat;
  t.stick = aStick;
  t.pointer = aPointer;
  t.rumble = aRumble;
  return t;
}
constexpr ArcAudioApi makeAudio() {
#ifdef ARC_AUDIO_STREAM
#ifdef ARC_AUDIO_STEREO
  auto t = table<ArcAudioApi>(ARC_IF_AUDIO, 2);
  t.pan = aSndPan;
  t.music_mix = aMusicMix;
  t.stream_open_stereo = aStreamOpenStereo;
#else
  auto t = table<ArcAudioApi>(ARC_IF_AUDIO, 1);
#endif
  t.stream_open = aStreamOpen;
  t.stream_write = aStreamWrite;
  t.stream_space = aStreamSpace;
  t.stream_close = aStreamClose;
#else
  auto t = table<ArcAudioApi>(ARC_IF_AUDIO);
#endif
  t.tone = aTone;
  t.tone_sequence = aToneSeq;
  t.tone_stop = aToneStop;
  t.tone_playing = aTonePlaying;
  t.note = aSndNote;
  t.sample = aSndSample;
  t.stop = aSndStop;
  t.music_play = aMusicPlay;
  t.music_stop = aMusicStop;
  t.music_playing = aMusicPlaying;
  return t;
}
constexpr ArcSavesApi makeSaves() {
  auto t = table<ArcSavesApi>(ARC_IF_SAVES);
  t.read = namedSave<&Platform::named_save_read>;
  t.list = namedSave<&Platform::named_save_list>;
  t.remove = namedSave<&Platform::named_save_delete>;
  t.begin = namedSave<&Platform::named_save_begin>;
  t.append = namedSave<&Platform::named_save_append>;
  t.finish = namedSave<&Platform::named_save_finish>;
  return t;
}
constexpr ArcMemoryApi makeMemory() {
  auto t = table<ArcMemoryApi>(ARC_IF_MEMORY);
  t.alloc = aMemoryAlloc;
  t.resize = aMemoryResize;
  t.free = aMemoryFree;
  t.stats = aMemoryStats;
  return t;
}
constexpr ArcResourcesApi makeResources() {
  auto t = table<ArcResourcesApi>(ARC_IF_RESOURCES);
  t.size = aResourceSize;
  t.read = aResourceRead;
  t.map = aResourceMap;
  return t;
}
constexpr ArcNetApi makeNet() {
  auto t = table<ArcNetApi>(ARC_IF_NET);
  t.status = aNetStatus;
  t.time_unix = aTimeUnix;
  t.http_get = aHttpGet;
  t.content_save = aContentSave;
  t.content_load = aContentLoad;
  t.content_size = aContentSize;
  t.content_erase = aContentErase;
  return t;
}
constexpr ArcLocalApi makeLocal() {
  auto t = table<ArcLocalApi>(ARC_IF_LOCAL);
  t.host = localHost;
  t.scan = localScan;
  t.join = localJoin;
  t.ready = localReady;
  t.start = localStart;
  t.poll = localPoll;
  t.send = localSend;
  t.leave = localLeave;
  return t;
}
constexpr ArcOnlineApi makeOnline() {
  auto t = table<ArcOnlineApi>(ARC_IF_ONLINE, 1);
  t.begin = onlineBegin;
  t.result = onlineResult;
  t.match_poll = matchPoll;
  t.match_send = matchSend;
  return t;
}
template <int32_t Base>
constexpr ArcCloudApi makeCloud(uint16_t id) {
  auto t = table<ArcCloudApi>(id);
  t.begin = Cloud<Base>::begin;
  t.write = Cloud<Base>::write;
  t.poll = Cloud<Base>::poll;
  t.read = Cloud<Base>::read;
  t.cancel = Cloud<Base>::cancel;
  return t;
}
constexpr ArcAchievementsApi makeAchievements() {
  auto t = table<ArcAchievementsApi>(ARC_IF_ACHIEVEMENTS);
  t.progress = aAchievement;
  return t;
}
constexpr ArcR3dApi makeR3d() {
  auto t = table<ArcR3dApi>(ARC_IF_R3D);
  t.info = r3dInfo;
  t.texture = r3dTexture;
  t.mesh = r3dMesh;
  t.touch = r3dTouch;
  t.release = r3dRelease;
  t.begin = r3dBegin;
  t.draw = r3dDraw;
  t.face = r3dFace;
  t.shadow = r3dShadow;
  t.effect = r3dEffect;
  t.end = r3dEnd;
  t.pick = r3dPick;
  return t;
}

constexpr ArcCoreApi kCore = makeCore();
constexpr ArcDisplayApi kDisplay = makeDisplay();
constexpr ArcGfxApi kGfx = makeGfx();
constexpr ArcTextApi kText = makeText();
constexpr ArcInputApi kInput = makeInput();
constexpr ArcAudioApi kAudio = makeAudio();
constexpr ArcSavesApi kSaves = makeSaves();
constexpr ArcMemoryApi kMemory = makeMemory();
constexpr ArcResourcesApi kResources = makeResources();
constexpr ArcNetApi kNet = makeNet();
constexpr ArcLocalApi kLocal = makeLocal();
constexpr ArcOnlineApi kOnline = makeOnline();
constexpr ArcCloudApi kDatabase = makeCloud<ARC_OP_DATABASE_BEGIN>(ARC_IF_DATABASE);
constexpr ArcCloudApi kFiles = makeCloud<ARC_OP_FILES_BEGIN>(ARC_IF_FILES);
constexpr ArcAchievementsApi kAchievements = makeAchievements();
constexpr ArcR3dApi kR3d = makeR3d();

// The table for an id, whatever the platform offers right now.
const ArcInterface *tableOf(uint32_t id) {
  switch (id) {
    case ARC_IF_CORE: return &kCore.hdr;
    case ARC_IF_DISPLAY: return &kDisplay.hdr;
    case ARC_IF_GFX: return &kGfx.hdr;
    case ARC_IF_TEXT: return &kText.hdr;
    case ARC_IF_INPUT: return &kInput.hdr;
    case ARC_IF_AUDIO: return &kAudio.hdr;
    case ARC_IF_SAVES: return &kSaves.hdr;
    case ARC_IF_MEMORY: return &kMemory.hdr;
    case ARC_IF_RESOURCES: return &kResources.hdr;
    case ARC_IF_NET: return P.net_status ? &kNet.hdr : nullptr;
    case ARC_IF_LOCAL: return P.service ? &kLocal.hdr : nullptr;
    case ARC_IF_ONLINE: return P.service ? &kOnline.hdr : nullptr;
    case ARC_IF_DATABASE: return P.service ? &kDatabase.hdr : nullptr;
    case ARC_IF_FILES: return P.service ? &kFiles.hdr : nullptr;
    case ARC_IF_ACHIEVEMENTS: return &kAchievements.hdr;
    case ARC_IF_R3D: return &kR3d.hdr;
    case ARC_IF_SYSTEM: return P.system_app ? P.system_app() : nullptr;
  }
  return nullptr;
}

const ArcInterface *query(uint32_t id, uint32_t version) {
  // 3D exists only while a driver is attached to this game.
  if (id == ARC_IF_R3D && !render3d()) return nullptr;
  const ArcInterface *t = tableOf(id);
  if (!t || ARC_VERSION_MAJOR(t->version) != ARC_VERSION_MAJOR(version) ||
      ARC_VERSION_MINOR(t->version) < ARC_VERSION_MINOR(version))
    return nullptr;
  return t;
}

constexpr ArcHost kHost = {ARC_ABI_MAJOR, ARC_ABI_MINOR, sizeof(ArcHost), query};
}  // namespace


ArcSys g_sys{};
void bind(const Platform &p) {
  P = p;
  gfxSetPanel(p.panel);
  arc_sys_bind(&kHost, &g_sys);
}
const ArcHost &host() { return kHost; }
const ArcSys &sys() { return g_sys; }
uint16_t interfaceVersion(uint16_t id) {
  const ArcInterface *t = id == ARC_IF_R3D && !render3d() ? nullptr : tableOf(id);
  return t ? t->version : 0;
}
uint16_t interfaceVersionOffered(uint16_t id) {
  const ArcInterface *t = id == ARC_IF_SYSTEM ? nullptr : tableOf(id);
  return t ? t->version : 0;
}

int32_t chooseCanvas(const ArcCanvasRequest &r, uint8_t panel, int W, int H, size_t memory, ArcCanvasMode &out) {
  out = {};
  if (!r.min_w || !r.min_h || (r.max_w && r.max_w < r.min_w) || (r.max_h && r.max_h < r.min_h) ||
      r.policy > ARC_CANVAS_NATIVE)
    return ARC_GFX_EINVAL;
  const unsigned formats = r.formats & (1u << ARC_CANVAS_INDEX4 | 1u << ARC_CANVAS_INDEX8);
  if (!formats || r.min_w > W || r.min_h > H) return ARC_GFX_EUNSUPPORTED;
  (void)panel;
  int scale = 1;
  if (r.policy == ARC_CANVAS_FIT)
    while (r.min_w * (scale + 1) <= W && r.min_h * (scale + 1) <= H) ++scale;
  int w = W / scale, h = H / scale;
  if (r.max_w && w > r.max_w) w = r.max_w;
  if (r.max_h && h > r.max_h) h = r.max_h;
  // Two buffers; the smallest format first. A canvas that does not fit the game's memory
  // is ENOMEM: the game may ask again for a smaller one.
  const uint8_t format = (formats & (1u << ARC_CANVAS_INDEX4)) ? ARC_CANVAS_INDEX4 : ARC_CANVAS_INDEX8;
  const size_t row = format == ARC_CANVAS_INDEX8 ? size_t(w) : size_t(w + 1) / 2;
  if (2 * row * size_t(h) > memory) return ARC_GFX_ENOMEM;
  out.w = uint16_t(w);
  out.h = uint16_t(h);
  out.format = format;
  out.scale = uint8_t(scale);
  out.x = int16_t((W - w * scale) / 2);
  out.y = int16_t((H - h * scale) / 2);
  return 0;
}

void beginGame() {
  g_mode = {};
  g_pointer = {};
  g_exit = false;
  g_exit_reported = false;
  g_event = ARC_EVENT_NONE;
  in = Input{};
  aSetFrameRate(0);
  g_frames = 0;
  g_frame_target = g_last_frame = P.millis();
  mixer::reset();
}

void waitFrame() {
  if (P.wait_frame) P.wait_frame();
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
  const bool managed = managedCanvas();
  if (P.panel == ARC_PANEL_MONO)  // system screens on a mono panel: its 128x64, 16 levels
    return managed ? gfxBegin(128, 64, 4, 1, allocateFrame, P.memory_free) : gfxBegin(128, 64, 4, 1);
  const int r = managed ? gfxBeginUi(w, h, allocateFrame, P.memory_free) : gfxBeginUi(w, h);
  g_mode = {};
  if (r == 0) {  // where the pointer is on this canvas
    g_mode.w = uint16_t(gfxWidth()), g_mode.h = uint16_t(gfxHeight());
    g_mode.format = ARC_CANVAS_INDEX4;
    g_mode.scale = uint8_t(fitScale(g_mode.w, g_mode.h, P.panel_w, P.panel_h));
    g_mode.x = int16_t((P.panel_w - g_mode.w * g_mode.scale) / 2);
    g_mode.y = int16_t((P.panel_h - g_mode.h * g_mode.scale) / 2);
  }
  return r;
}
void presentMono(const uint8_t *page) {
  if (P.present_mono) P.present_mono(page);
}
int beginUi() { return beginUi(P.panel_w ? P.panel_w : 160, P.panel_h ? P.panel_h : 120); }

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
  present(f);
}

void requestExit() { g_exit = true; }
bool exitRequested() { return g_exit; }
void pushEvent(int ev) { g_event = ev; }

}  // namespace arclet::engine
