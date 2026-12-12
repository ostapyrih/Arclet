// Portable port of ATMlib for Arclet.
//
// ATMlib is the tracker-music player used by Arduventure. The original
// implementation (https://github.com/T-arg/ATMlib, BSD-3-Clause, Copyright
// (c) TEAM a.r.g. and Davey Taylor) synthesises four oscillators inside an AVR
// timer interrupt and writes the mixed sample straight to the speaker pin.
// Arclet has no AVR timers or speaker; its mixer already provides four
// independent voices, so this port keeps ATMlib's song parser, tempo handling
// and effect engine unchanged and maps each ATM channel to one mixer channel.
//
// The song data is byte-for-byte the original `songs.h`, so the music, note
// timing and effects are the ones the game shipped with.
#ifndef ARCLET_ATMLIB_H
#define ARCLET_ATMLIB_H

#include <stdint.h>
#include <Arduino.h>

#ifndef ATM_STACK_DEPTH
#define ATM_STACK_DEPTH 7
#endif

class ATMsynth {
 public:
  // Per-channel player state. Public only so the implementation can keep its
  // channel array at file scope; games do not use it directly.
  struct Ch {
    const uint8_t *ptr = nullptr;
    uint8_t note = 0;

    uint16_t stackPointer[ATM_STACK_DEPTH] = {};
    uint8_t stackCounter[ATM_STACK_DEPTH] = {};
    uint8_t stackTrack[ATM_STACK_DEPTH] = {};
    uint8_t stackIndex = 0;
    uint8_t repeatPoint = 0;

    uint16_t delay = 0;
    uint8_t counter = 0;
    uint8_t track = 0;

    uint16_t freq = 0;
    uint8_t vol = 0;

    int8_t volFreSlide = 0;
    uint8_t volFreConfig = 0;
    uint8_t volFreCount = 0;

    uint8_t arpNotes = 0;
    uint8_t arpTiming = 0;
    uint8_t arpCount = 0;

    uint8_t reConfig = 0;
    uint8_t reCount = 0;

    int8_t transConfig = 0;

    uint8_t treviDepth = 0;
    uint8_t treviConfig = 0;
    uint8_t treviCount = 0;

    int8_t glisConfig = 0;
    uint8_t glisCount = 0;
  };

  // Start playing a song in ATMlib format (see songs.h).
  void play(const uint8_t *song);
  void stop();
  void pause();
  void resume();
  void playPause();

  // Mute a channel for a sound effect, then unmute it.
  void muteChannel(uint8_t ch);
  void unMuteChannel(uint8_t ch);

  // One-track sound effect on a channel (music on the other channels continues).
  void playSfx(const uint8_t *track, uint8_t ch);
  void setTempo(uint8_t t);

  // Last ATM_CUE byte from the song (0 = none since the last read).
  uint8_t check();
  uint8_t check(uint8_t id);

  // Advance the player. Call this regularly (every game loop iteration); it
  // runs as many ticks as the elapsed time calls for and updates the mixer.
  void update();

 private:
  void runChannel(Ch *c, uint8_t n);
  void playroutine();
  void applyOutput();
  void stopAllVoices();

  const uint8_t *song_ = nullptr;
  const uint8_t *trackList_ = nullptr;  // first track offset, 2 bytes each
  const uint8_t *trackBase_ = nullptr;  // start of the track data
  uint8_t trackCount_ = 0;
  uint8_t tickRate_ = 25;
  bool playing_ = false;
  bool paused_ = false;
  uint32_t nextTickUs_ = 0;
  uint8_t activeMute_ = 0xF0;  // high nibble: channel active, low nibble: muted
  uint8_t cue_ = 0;
};

#endif  // ARCLET_ATMLIB_H
