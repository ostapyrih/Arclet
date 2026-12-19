// Portable ATMlib player (see ATMlib.h for provenance).
//
// The control flow below follows ATMlib's `ATM_playroutine()` closely. What
// changed is only the output stage: instead of accumulating four oscillators
// into a PWM register in an ISR, `applyOutput()` tells Arclet's mixer the
// waveform, frequency and volume of each channel. The mixer runs at 22.05 kHz
// and keeps the phase, so notes continue smoothly between ticks.
#include "ATMlib.h"

#include <string.h>

#include <Arduboy2.h>
#include <arclet/system_api.h>

namespace {

// Waveform used for each ATM channel. ATMlib's defaults are pulse, square,
// saw and noise; Arclet's mixer has square, triangle, noise and sample, so the
// saw channel becomes a triangle (the closest available voice).
uint32_t waveFor(uint8_t ch) {
  switch (ch) {
    case 3: return ARC_WAVE_NOISE;
    case 2: return ARC_WAVE_TRIANGLE;
    default: return ARC_WAVE_SQUARE;
  }
}

inline uint8_t rd8(const uint8_t *p) { return *p; }
inline uint16_t rd16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }

// Note numbers are ATMlib note numbers, 1 = C2 (262 Hz), 63 = D7 (9397 Hz).
const uint16_t noteTable[64] PROGMEM = {
    0,    262,  277,  294,  311,  330,  349,  370,  392,  415,  440,  466,  494,  523,  554,
    587,  622,  659,  698,  740,  784,  831,  880,  932,  988,  1047, 1109, 1175, 1245, 1319,
    1397, 1480, 1568, 1661, 1760, 1865, 1976, 2093, 2217, 2349, 2489, 2637, 2794, 2960, 3136,
    3322, 3520, 3729, 3951, 4186, 4435, 4699, 4978, 5274, 5588, 5920, 6272, 6645, 7040, 7459,
    7902, 8372, 8870, 9397,
};

inline uint16_t noteFreq(int note) {
  if (note < 1 || note > 63) return 0;
  return pgm_read_word(&noteTable[note]);
}

// State actually sent to the mixer, so a note is only restarted on a change.
bool appliedOn[4];
uint32_t appliedWave[4];
uint16_t appliedHz[4];
uint8_t appliedVol[4];

ATMsynth::Ch channels[4];
ATMsynth::Ch sfxChannel;
uint8_t sfxOsc = 0xFF;  // 0xFF = no sound effect
uint8_t sfxMask = 0;
bool scorePaused = false;
uint16_t noiseFreq = 1;  // ATMlib's `osc[3].freq`: clock of the noise LFSR

}  // namespace

// The track table is a list of little-endian 16-bit offsets relative to the
// first track. Read it byte-wise: the song arrays are not guaranteed to be
// 16-bit aligned.
static const uint8_t *trackPointer(const uint8_t *song, uint8_t track) {
  const uint8_t *list = song + 1;
  const uint8_t count = rd8(song);
  return song + 1 + 2 * count + 4 + rd16(list + 2 * track);
}

static uint16_t readVle(const uint8_t **pp) {
  uint16_t q = 0;
  uint8_t d;
  do {
    q <<= 7;
    d = *(*pp)++;
    q |= (d & 0x7F);
  } while (d & 0x80);
  return q;
}

void ATMsynth::play(const uint8_t *song) {
  if (!song) {
    stop();
    return;
  }
  song_ = song;
  for (auto &c : channels) c = Ch{};
  sfxChannel = Ch{};
  sfxOsc = 0xFF;
  sfxMask = 0;
  activeMute_ = 0xF0;
  cue_ = 0;
  scorePaused = false;
  for (uint8_t n = 0; n < 4; n++) appliedOn[n] = false;

  trackCount_ = rd8(song);
  trackList_ = song + 1;
  trackBase_ = song + 1 + (trackCount_ << 1) + 4;

  tickRate_ = 25;
  playing_ = true;
  paused_ = false;

  // Four entry-track bytes follow the track table.
  for (uint8_t n = 0; n < 4; n++) {
    const uint8_t entry = rd8(trackList_ + (trackCount_ << 1) + n);
    channels[n].ptr = trackPointer(song_, entry);
  }
  // ATMlib seeds the noise LFSR with 1 so channel 3 is audible before its
  // first retrigger; the Arclet noise voice uses the frequency as its clock.
  noiseFreq = 1;

  // Start voices immediately, then let update() keep time.
  playroutine();
  applyOutput();
  nextTickUs_ = arc_sys->core->micros() + 500000u / tickRate_;
}

void ATMsynth::stop() {
  playing_ = false;
  paused_ = false;
  for (auto &c : channels) c = Ch{};
  sfxChannel = Ch{};
  activeMute_ = 0xF0;
  cue_ = 0;
  scorePaused = false;
  sfxMask = 0;
  sfxOsc = 0xFF;
  noiseFreq = 1;
  stopAllVoices();
}

void ATMsynth::pause() {
  if (paused_) return;
  paused_ = true;
  scorePaused = true;
  stopAllVoices();
}

void ATMsynth::resume() {
  if (!paused_) return;
  paused_ = false;
  scorePaused = false;
  for (uint8_t n = 0; n < 4; n++) appliedOn[n] = false;
}

void ATMsynth::playPause() {
  if (paused_) resume();
  else pause();
}

void ATMsynth::muteChannel(uint8_t n) { activeMute_ |= uint8_t(1 << n); }
void ATMsynth::unMuteChannel(uint8_t n) { activeMute_ &= uint8_t(~(1 << n)); }

void ATMsynth::setTempo(uint8_t t) {
  if (t == 0) t = 1;
  tickRate_ = t;
}

void ATMsynth::playSfx(const uint8_t *track, uint8_t n) {
  if (!track || n > 3) return;
  sfxChannel = Ch{};
  sfxChannel.ptr = track;
  sfxOsc = n;
  sfxMask = uint8_t(1 << n);
  if (!playing_) {
    playing_ = true;
    paused_ = false;
    scorePaused = true;  // no score loaded: do not read song_ / trackBase_
    tickRate_ = tickRate_ ? tickRate_ : 25;
    nextTickUs_ = arc_sys->core->micros();
    activeMute_ = 0xF0;
  }
}

uint8_t ATMsynth::check() {
  const uint8_t v = cue_;
  cue_ = 0;
  return v;
}

uint8_t ATMsynth::check(uint8_t id) { return cue_ == id; }

void ATMsynth::stopAllVoices() {
  for (uint8_t n = 0; n < 4; n++) {
    if (appliedOn[n]) {
      arc_sys->audio->stop(n);
      appliedOn[n] = false;
    }
  }
}

void ATMsynth::applyOutput() {
  // The game uses no Arduboy tones, so all four ATM channels own mixer
  // channels directly. The sound switch in the game's menu still works: when
  // audio is off every voice is stopped until it is switched back on.
  const bool audioOn = Arduboy2Audio::enabled();
  for (uint8_t n = 0; n < 4; n++) {
    const bool active = (activeMute_ & (1 << (n + 4))) != 0;
    const bool muted = (activeMute_ & (1 << n)) != 0;
    const bool sfxOwns = (sfxMask & (1 << n)) != 0;
    const Ch &c = sfxOwns ? sfxChannel : channels[n];

    if (!audioOn || muted || (!sfxOwns && (!active || scorePaused)) || c.vol == 0) {
      if (appliedOn[n]) {
        arc_sys->audio->stop(n);
        appliedOn[n] = false;
      }
      continue;
    }

    const uint32_t wave = waveFor(n);
    const uint16_t hz = (n == 3) ? noiseFreq : c.freq;
    const uint8_t vol = (n == 3) ? uint8_t(c.vol >> 3) : uint8_t(c.vol >> 2);  // 0..15 for the mixer
    if (vol == 0 || hz == 0) {
      if (appliedOn[n]) {
        arc_sys->audio->stop(n);
        appliedOn[n] = false;
      }
      continue;
    }

    if (!appliedOn[n] || appliedWave[n] != wave || appliedHz[n] != hz || appliedVol[n] != vol) {
      arc_sys->audio->note(n, wave, hz, vol, 0);
      appliedOn[n] = true;
      appliedWave[n] = wave;
      appliedHz[n] = hz;
      appliedVol[n] = vol;
    }
  }
}

void ATMsynth::update() {
  if (!playing_) return;

  const uint32_t now = arc_sys->core->micros();
  uint8_t guard = 0;
  while (int32_t(now - nextTickUs_) >= 0 && guard++ < 32) {
    playroutine();
    if (!playing_) break;
    const uint32_t interval = 500000u / (tickRate_ ? tickRate_ : 1);
    nextTickUs_ += interval;
  }
  if (guard >= 32) nextTickUs_ = now + 500000u / (tickRate_ ? tickRate_ : 1);

  applyOutput();
}

void ATMsynth::runChannel(Ch *c, uint8_t n) {
  // Noise retriggering reseeds the LFSR; the Arclet noise voice changes its
  // clock instead, which is the audible equivalent. ATMlib applies this on
  // every channel, always to the noise oscillator.
  if (c->reConfig) {
    if (c->reCount >= (c->reConfig & 0x03)) {
      noiseFreq = noteFreq(c->reConfig >> 2);
      c->reCount = 0;
    } else {
      c->reCount++;
    }
  }

  if (c->glisConfig) {
    if (c->glisCount >= (c->glisConfig & 0x7F)) {
      if (c->glisConfig & 0x80) c->note -= 1;
      else c->note += 1;
      if (c->note < 1) c->note = 1;
      else if (c->note > 63) c->note = 63;
      c->freq = noteFreq(c->note);
      c->glisCount = 0;
    } else {
      c->glisCount++;
    }
  }

  if (c->volFreSlide) {
    if (!c->volFreCount) {
      int16_t vf = (c->volFreConfig & 0x40) ? int16_t(c->freq) : int16_t(c->vol);
      vf += c->volFreSlide;
      if (!(c->volFreConfig & 0x80)) {
        if (vf < 0) vf = 0;
        else if (c->volFreConfig & 0x40) {
          if (vf > 9397) vf = 9397;
        } else if (vf > 63) {
          vf = 63;
        }
      }
      if (c->volFreConfig & 0x40) c->freq = uint16_t(vf);
      else c->vol = uint8_t(vf);
    }
    if (c->volFreCount++ >= (c->volFreConfig & 0x3F)) c->volFreCount = 0;
  }

  if (c->arpNotes && c->note) {
    if ((c->arpCount & 0x1F) < (c->arpTiming & 0x1F)) {
      c->arpCount++;
    } else {
      if ((c->arpCount & 0xE0) == 0x00) c->arpCount = 0x20;
      else if ((c->arpCount & 0xE0) == 0x20 && !(c->arpTiming & 0x40) && c->arpNotes != 0xFF)
        c->arpCount = 0x40;
      else c->arpCount = 0x00;
      uint8_t arpNote = c->note;
      if ((c->arpCount & 0xE0) != 0x00) {
        if (c->arpNotes == 0xFF) arpNote = 0;
        else arpNote += (c->arpNotes >> 4);
      }
      if ((c->arpCount & 0xE0) == 0x40) arpNote += (c->arpNotes & 0x0F);
      c->freq = noteFreq(arpNote + c->transConfig);
    }
  }

  if (c->treviDepth) {
    int16_t vt = (c->treviConfig & 0x40) ? int16_t(c->freq) : int16_t(c->vol);
    vt = (c->treviCount & 0x80) ? (vt + c->treviDepth) : (vt - c->treviDepth);
    if (vt < 0) vt = 0;
    else if (c->treviConfig & 0x40) {
      if (vt > 9397) vt = 9397;
    } else if (vt > 63) {
      vt = 63;
    }
    if (c->treviConfig & 0x40) c->freq = uint16_t(vt);
    else c->vol = uint8_t(vt);
    if ((c->treviCount & 0x1F) < (c->treviConfig & 0x1F)) c->treviCount++;
    else {
      if (c->treviCount & 0x80) c->treviCount = 0;
      else c->treviCount = 0x80;
    }
  }

  if (c->delay) {
    if (c->delay != 0xFFFF) c->delay--;
    return;
  }

  do {
    const uint8_t cmd = rd8(c->ptr++);
    if (cmd < 64) {
      if ((c->note = cmd) != 0) c->note += c->transConfig;
      c->freq = noteFreq(c->note);
      if (!c->volFreConfig) c->vol = c->reCount;
      if (c->arpTiming & 0x20) c->arpCount = 0;
    } else if (cmd < 160) {
      switch (cmd - 64) {
        case 0:  // set volume
          c->vol = rd8(c->ptr++);
          c->reCount = c->vol;
          break;
        case 1: case 4:  // slide volume / frequency on
          c->volFreSlide = int8_t(rd8(c->ptr++));
          c->volFreConfig = (cmd - 64) == 1 ? 0x00 : 0x40;
          break;
        case 2: case 5:  // slide volume / frequency on, advanced
          c->volFreSlide = int8_t(rd8(c->ptr++));
          c->volFreConfig = rd8(c->ptr++);
          if ((cmd - 64) == 5) c->volFreConfig |= 0x40;
          break;
        case 3: case 6:  // slide off
          c->volFreSlide = 0;
          break;
        case 7:  // arpeggio
          c->arpNotes = rd8(c->ptr++);
          c->arpTiming = rd8(c->ptr++);
          break;
        case 8:
          c->arpNotes = 0;
          break;
        case 9:  // noise retrigger
          c->reConfig = rd8(c->ptr++);
          break;
        case 10:
          c->reConfig = 0;
          break;
        case 11:  // add transposition
          c->transConfig = int8_t(uint8_t(c->transConfig) + rd8(c->ptr++));
          break;
        case 12:  // set transposition
          c->transConfig = int8_t(rd8(c->ptr++));
          break;
        case 13:
          c->transConfig = 0;
          break;
        case 14: case 16:  // tremolo / vibrato
          c->treviDepth = rd8(c->ptr++);
          c->treviConfig = rd8(c->ptr++) + ((cmd - 64) == 14 ? 0x00 : 0x40);
          break;
        case 15: case 17:
          c->treviDepth = 0;
          break;
        case 18:  // glissando
          c->glisConfig = int8_t(rd8(c->ptr++));
          break;
        case 19:
          c->glisConfig = 0;
          break;
        case 20:  // note cut
          c->arpNotes = 0xFF;
          c->arpTiming = rd8(c->ptr++);
          break;
        case 21:
          c->arpNotes = 0;
          break;
        case 23:  // cue
          cue_ = rd8(c->ptr++);
          break;
        case 92:  // add tempo
          tickRate_ = uint8_t(tickRate_ + rd8(c->ptr++));
          break;
        case 93:  // set tempo
          tickRate_ = rd8(c->ptr++);
          break;
        case 94:  // goto advanced
          for (uint8_t i = 0; i < 4; i++) channels[i].repeatPoint = rd8(c->ptr++);
          break;
        case 95:  // stop channel
          if (c == &sfxChannel) {
            c->vol = 0;
            c->delay = 0xFFFF;
            sfxOsc = 0xFF;
            sfxMask &= uint8_t(~(1 << n));
          } else {
            activeMute_ ^= uint8_t(1 << (n + 4));
            c->vol = 0;
            c->delay = 0xFFFF;
          }
          break;
        default:
          break;
      }
    } else if (cmd < 224) {
      c->delay = cmd - 159;
    } else if (cmd == 224) {
      c->delay = readVle(&c->ptr) + 65;
    } else if (cmd < 252) {
      // reserved
    } else if (cmd == 252 || cmd == 253) {
      const uint8_t newCounter = cmd == 252 ? 0 : rd8(c->ptr++);
      const uint8_t newTrack = rd8(c->ptr++);
      if (newTrack != c->track) {
        c->stackCounter[c->stackIndex] = c->counter;
        c->stackTrack[c->stackIndex] = c->track;
        c->stackPointer[c->stackIndex] = uint16_t(c->ptr - trackBase_);
        c->stackIndex++;
        c->track = newTrack;
      }
      c->counter = newCounter;
      c->ptr = trackPointer(song_, c->track);
    } else if (cmd == 254) {
      if (c->counter > 0 || c->stackIndex == 0) {
        if (c->counter) c->counter--;
        c->ptr = trackPointer(song_, c->track);
      } else {
        c->stackIndex--;
        c->ptr = trackBase_ + c->stackPointer[c->stackIndex];
        c->counter = c->stackCounter[c->stackIndex];
        c->track = c->stackTrack[c->stackIndex];
      }
    }
  } while (c->delay == 0);

  if (c->delay != 0xFFFF) c->delay--;
}

void ATMsynth::playroutine() {
  for (uint8_t n = 0; n < 4; n++) {
    // Score channel. With no score loaded (SFX only) this is skipped.
    if (!scorePaused) runChannel(&channels[n], n);

    // Sound-effect pass: the effect owns its channel and replaces the score
    // voice for that channel in applyOutput().
    if (sfxOsc == n) runChannel(&sfxChannel, n);
  }

  // If every score channel stopped, repeat the song or stop the player.
  if (!scorePaused && !(activeMute_ & 0xF0)) {
    uint8_t repeatSong = 0;
    for (uint8_t j = 0; j < 4; j++) repeatSong = uint8_t(repeatSong + channels[j].repeatPoint);
    if (repeatSong) {
      for (uint8_t k = 0; k < 4; k++) {
        channels[k].ptr = trackPointer(song_, channels[k].repeatPoint);
        channels[k].delay = 0;
      }
      activeMute_ = 0xF0;
    } else {
      for (auto &c : channels) c = Ch{};
      // Keep the player running while a sound effect is still using a voice.
      if (sfxOsc >= 4) {
        playing_ = false;
        stopAllVoices();
      }
    }
  } else if (scorePaused && sfxOsc >= 4) {
    // A one-shot effect with no score loaded has finished.
    playing_ = false;
    stopAllVoices();
  }
}
