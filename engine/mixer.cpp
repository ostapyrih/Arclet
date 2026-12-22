#include "engine/mixer.h"

#include <math.h>
#include <mutex>

namespace arclet::engine::mixer {

namespace {
struct Channel {
  uint8_t wave = ARC_WAVE_SQUARE, volume = 0;
  bool on = false;
  uint32_t hz = 0;
  uint32_t phase = 0, step = 0;  // 32-bit phase accumulator
  uint32_t end_ms = 0;           // 0 = hold
  bool timed = false;
  // sample playback
  const ArcSample *smp = nullptr;
  uint32_t pos = 0, pos_step = 0;  // 16.16
  // sequence (channel 0)
  const uint16_t *seq = nullptr, *seq_start = nullptr;
  bool from_music = false;
};

Channel g_ch[ARC_SND_CHANNELS];
struct Side { int16_t left = 100, right = 100; } g_pan[ARC_SND_CHANNELS], g_music_pan;  // percent
uint8_t g_music_volume = 15;

Side sideOf(int32_t pan) {
  pan = pan < -100 ? -100 : pan > 100 ? 100 : pan;
  return {int16_t(pan > 0 ? 100 - pan : 100), int16_t(pan < 0 ? 100 + pan : 100)};
}
struct Frame { int32_t left, right; };

bool stereo(const ArcSample &s) {
#ifdef ARC_AUDIO_STEREO  // the pinned SDK has audio 1.2
  return s.channels == 2;
#else
  (void)s;
  return false;
#endif
}
uint16_t g_lfsr = 0xACE1;
uint8_t g_master = 15;
uint32_t g_now = 0;

const ArcSong *g_song = nullptr;
uint32_t g_row = 0, g_next_row_ms = 0;
bool g_paused = false;

struct Stream {
  int16_t *ring = nullptr;  // the game's memory: null = closed
  uint32_t channels = 1;
  uint32_t frames = 0, head = 0, used = 0;
  uint32_t step = 0, frac = 0;  // 16.16 source samples per output sample
} g_stream;
uint32_t g_paused_at = 0;

// The control timer can preempt the PCM task on the same core. A waiting
// timer must block so the task can finish rendering and release the mutex.
std::mutex g_lock;
using Lock = std::lock_guard<std::mutex>;

uint32_t stepFor(uint32_t hz) { return uint32_t((uint64_t(hz) << 32) / kRate); }

void startNote(Channel &c, uint32_t wave, uint32_t hz, uint32_t vol, uint32_t ms) {
  c.wave = uint8_t(wave);
  c.hz = hz & 0x7FFF;  // ArduboyTones high-volume bit
  c.step = stepFor(c.hz);
  c.volume = uint8_t(vol > 15 ? 15 : vol);
  c.on = c.hz != 0 || wave == ARC_WAVE_NOISE;
  c.timed = ms != 0;
  c.end_ms = g_now + ms;
  c.smp = nullptr;
}

bool seqStep(Channel &c) {  // next pair of a tone sequence; false at the end
  if (!c.seq) return false;
  if (c.seq[0] == 0x8001) c.seq = c.seq_start;
  if (c.seq[0] == 0x8000) { c.seq = nullptr; return false; }
  const uint16_t hz = c.seq[0], ms = c.seq[1];
  c.seq += 2;
  startNote(c, ARC_WAVE_SQUARE, hz, 15, ms);
  c.on = true;  // a rest (hz 0) still counts as playing
  c.timed = ms != 0;
  return true;
}

Frame streamFrame() {
  Stream &s = g_stream;
  if (!s.used) return {0, 0};
  const int16_t *a = s.ring + s.head * s.channels;
  const int16_t *b = s.used > 1 ? s.ring + (s.head + 1) % s.frames * s.channels : a;
  auto between = [&](uint32_t i) { return a[i] + int32_t(int64_t(b[i] - a[i]) * s.frac >> 16); };
  Frame v;
  v.left = between(0);
  v.right = s.channels == 2 ? between(1) : v.left;
  s.frac += s.step;
  uint32_t passed = s.frac >> 16;
  s.frac &= 0xFFFF;
  if (passed > s.used) passed = s.used;
  s.head = (s.head + passed) % s.frames;
  s.used -= passed;
  return v;
}

uint32_t midiHz(uint8_t note) { return uint32_t(440.0 * pow(2.0, (note - 69) / 12.0) + 0.5); }

void musicRow() {
  const ArcSong *s = g_song;
  for (int ch = 0; ch < s->channels && ch < ARC_SND_CHANNELS; ch++) {
    const uint8_t *cell = s->cells + (size_t(g_row) * s->channels + ch) * 2;
    Channel &c = g_ch[ch];
    if (c.seq || (c.on && !c.from_music)) continue;  // a sound effect owns the channel right now
    const uint8_t note = cell[0], vw = cell[1];
    if (note == 1) { c.on = false; continue; }
    if (note < 12) continue;
    const uint8_t wave = vw & 0x0F, vol = vw >> 4;
    if (wave == ARC_WAVE_SAMPLE && s->samples && s->samples[ch]) {
      const ArcSample *smp = s->samples[ch];
      c.smp = smp; c.pos = 0; c.volume = vol; c.wave = ARC_WAVE_SAMPLE; c.on = true; c.timed = false;
      // Sample pitch: recorded at C4 (60).
      c.pos_step = uint32_t((double(smp->rate) * pow(2.0, (note - 60) / 12.0) / kRate) * 65536.0);
    } else {
      startNote(c, wave, midiHz(note), vol, 0);
    }
    c.from_music = true;
  }
  if (++g_row >= s->rows) {
    if (s->loop) g_row = s->loop_row < s->rows ? s->loop_row : 0;
    else { g_song = nullptr; for (auto &c : g_ch) if (c.from_music) c.on = false; }
  }
}
}  // namespace

void reset() {
  Lock l(g_lock);
  for (auto &c : g_ch) c = Channel{};
  for (auto &p : g_pan) p = Side{};
  g_music_pan = Side{};
  g_music_volume = 15;
  g_song = nullptr;
  g_stream = Stream{};
  g_paused = false;
}

void setPaused(bool on, uint32_t now_ms) {
  Lock l(g_lock);
  if (on == g_paused) return;
  g_paused = on;
  if (on) { g_paused_at = now_ms; return; }
  const uint32_t d = now_ms - g_paused_at;  // notes and the song carry on where they stopped
  for (auto &c : g_ch)
    if (c.on && c.timed) c.end_ms += d;
  g_next_row_ms += d;
  g_now += d;
}

void setVolume(uint8_t v) { g_master = v > 15 ? 15 : v; }

void control(uint32_t now_ms) {
  Lock l(g_lock);
  if (g_paused) return;
  g_now = now_ms;
  for (auto &c : g_ch) {
    if (c.on && c.timed && int32_t(now_ms - c.end_ms) >= 0) {
      c.on = false;
      if (c.seq && seqStep(c)) continue;
      c.seq = nullptr;
    }
  }
  if (g_song && int32_t(now_ms - g_next_row_ms) >= 0) {
    musicRow();
    g_next_row_ms = now_ms + (g_song ? g_song->row_ms : 0);
  }
}

void render(int16_t *out, int n, int channels) {
  Lock l(g_lock);
  if (g_paused) {
    for (int i = 0; i < n * channels; i++) out[i] = 0;
    return;
  }
  for (int i = 0; i < n; i++) {
    int32_t left = 0, right = 0;  // one speaker uses only left
    for (int ch = 0; ch < ARC_SND_CHANNELS; ch++) {
      Channel &c = g_ch[ch];
      if (!c.on || !c.volume || (c.hz == 0 && c.wave <= ARC_WAVE_TRIANGLE)) continue;  // rests are silent
      int32_t v = 0, other = 0;  // -128..127; the right side when it differs
      bool sides = false;
      switch (c.wave) {
        case ARC_WAVE_SQUARE: v = (c.phase & 0x80000000u) ? 100 : -100; c.phase += c.step; break;
        case ARC_WAVE_TRIANGLE: {
          const uint32_t p = c.phase >> 24;  // 0..255
          v = (p < 128 ? int32_t(p) * 2 - 128 : 383 - int32_t(p) * 2);
          c.phase += c.step;
          break;
        }
        case ARC_WAVE_NOISE: {
          const uint32_t prev = c.phase;
          c.phase += c.step ? c.step : stepFor(4000);
          if ((c.phase ^ prev) & 0x80000000u) g_lfsr = uint16_t((g_lfsr >> 1) ^ (-(g_lfsr & 1) & 0xB400u));
          v = (g_lfsr & 1) ? 90 : -90;
          break;
        }
        case ARC_WAVE_SAMPLE: {
          if (!c.smp) break;
          uint32_t idx = c.pos >> 16;
          if (idx >= c.smp->length) {
            if (c.smp->loop) { c.pos = 0; idx = 0; } else { c.on = false; break; }
          }
          if (stereo(*c.smp)) {
            v = c.smp->pcm[idx * 2];
            other = c.smp->pcm[idx * 2 + 1];
            sides = true;
          } else {
            v = c.smp->pcm[idx];
          }
          c.pos += c.pos_step;
          break;
        }
      }
      if (!sides) other = v;
      const int32_t volume = c.from_music ? c.volume * g_music_volume / 15 : c.volume;
      if (channels == 2) {
        const Side &side = c.from_music ? g_music_pan : g_pan[ch];
        left += v * volume * side.left / 100;  // max 127*15 per channel
        right += other * volume * side.right / 100;
      } else {
        left += (sides ? (v + other) / 2 : v) * volume;
      }
    }
    const Frame own = g_stream.ring ? streamFrame() : Frame{0, 0};
    auto put = [&](int32_t acc, int32_t stream) {
      acc = acc * g_master / 15 * 4 + stream * g_master / 15;  // 4 channels at full volume ~ 30k
      *out++ = int16_t(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
    };
    if (channels == 2) {
      put(left, own.left);
      put(right, own.right);
    } else {
      put(left, (own.left + own.right) / 2);
    }
  }
}

Voice channel0() {
  Lock l(g_lock);
  const Channel &c = g_ch[0];
  return Voice{c.hz, c.wave, uint8_t(c.volume * g_master / 15), c.on && g_master && c.wave != ARC_WAVE_SAMPLE};
}

void note(uint32_t ch, uint32_t wave, uint32_t hz, uint32_t volume, uint32_t ms) {
  if (ch >= ARC_SND_CHANNELS || wave > ARC_WAVE_NOISE) return;
  Lock l(g_lock);
  Channel &c = g_ch[ch];
  c.seq = nullptr;
  c.from_music = false;
  startNote(c, wave, hz, volume, ms);
}

void sample(uint32_t ch, const ArcSample *s, uint32_t volume) {
  if (ch >= ARC_SND_CHANNELS || !s) return;
  Lock l(g_lock);
  Channel &c = g_ch[ch];
  c = Channel{};
  c.smp = s; c.wave = ARC_WAVE_SAMPLE; c.volume = uint8_t(volume > 15 ? 15 : volume); c.on = true;
  c.pos_step = uint32_t(uint64_t(s->rate) * 65536 / kRate);
}

void stop(uint32_t ch) {
  if (ch >= ARC_SND_CHANNELS) return;
  Lock l(g_lock);
  g_ch[ch].on = false;
  g_ch[ch].seq = nullptr;
}

void pan(uint32_t ch, int32_t pan) {
  if (ch >= ARC_SND_CHANNELS) return;
  Lock l(g_lock);
  g_pan[ch] = sideOf(pan);
}

void musicMix(uint32_t volume, int32_t pan) {
  Lock l(g_lock);
  g_music_volume = uint8_t(volume > 15 ? 15 : volume);
  g_music_pan = sideOf(pan);
}

void musicPlay(const ArcSong *song) {
  Lock l(g_lock);
  g_song = song;
  g_row = 0;
  g_next_row_ms = g_now;
}

void musicStop() {
  Lock l(g_lock);
  g_song = nullptr;
  for (auto &c : g_ch) if (c.from_music) { c.on = false; c.from_music = false; }
}

bool musicPlaying() { return g_song != nullptr; }

void sequence(const uint16_t *seq) {
  Lock l(g_lock);
  Channel &c = g_ch[0];
  c = Channel{};
  c.seq = c.seq_start = seq;
  if (!seqStep(c)) c.seq = nullptr;
}

bool channelBusy(uint32_t ch) { return ch < ARC_SND_CHANNELS && (g_ch[ch].on || g_ch[ch].seq); }

int32_t streamOpen(int16_t *buffer, uint32_t frames, uint32_t rate, uint32_t channels) {
  if (!buffer || frames < 2 || frames > (1u << 24) || rate < 4000 || rate > 48000) return -1;
  Lock l(g_lock);
  g_stream = Stream{buffer, channels, frames, 0, 0, uint32_t((uint64_t(rate) << 16) / kRate), 0};
  return 0;
}

uint32_t streamWrite(const int16_t *pcm, uint32_t frames) {
  Lock l(g_lock);
  Stream &s = g_stream;
  if (!s.ring || !pcm) return 0;
  const uint32_t room = s.frames - s.used;
  if (frames > room) frames = room;
  uint32_t at = (s.head + s.used) % s.frames;
  for (uint32_t i = 0; i < frames; i++) {
    for (uint32_t side = 0; side < s.channels; side++) s.ring[at * s.channels + side] = *pcm++;
    if (++at == s.frames) at = 0;
  }
  s.used += frames;
  return frames;
}

uint32_t streamSpace() {
  Lock l(g_lock);
  return g_stream.ring ? g_stream.frames - g_stream.used : 0;
}

void streamClose() {
  Lock l(g_lock);
  g_stream = Stream{};
}

}  // namespace arclet::engine::mixer
