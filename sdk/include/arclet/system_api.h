/* SystemApi: the only way a game module talks to Arclet OS.
 *
 * ABI rules (spec 4.2): version is MAJOR.MINOR. New functions are only ever
 * appended to the end of the struct (MINOR++). Anything else is MAJOR++.
 * A game declares the version it was built against; the loader refuses a
 * module whose MAJOR differs or whose MINOR is newer than the system's.
 *
 * Plain C so that games can be written in C or C++.
 */
#ifndef ARCLET_SYSTEM_API_H
#define ARCLET_SYSTEM_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ARCLET_ABI_MAJOR 0
#define ARCLET_ABI_MINOR 4

/* Virtual buttons (same bits as the system Input Manager). */
enum {
  ARC_BTN_UP = 1 << 0,
  ARC_BTN_DOWN = 1 << 1,
  ARC_BTN_LEFT = 1 << 2,
  ARC_BTN_RIGHT = 1 << 3,
  ARC_BTN_A = 1 << 4,
  ARC_BTN_B = 1 << 5,
};

/* Tones */
#define ARC_TONES_END 0x8000
#define ARC_TONES_REPEAT 0x8001
#define ARC_TONE_HIGH_VOLUME 0x8000 /* bit 15 of a frequency */

/* Saves */
#define ARC_SAVE_SLOTS 4
#define ARC_SAVE_EEPROM 0xEE /* the Arduboy EEPROM image, used by sdk/arduino EEPROM.h */
#define ARC_SAVE_QUOTA 4096
enum { ARC_SAVE_ENOGAME = -1, ARC_SAVE_EBADNAME = -2, ARC_SAVE_EQUOTA = -3 };

typedef struct SystemApi {
  uint16_t abi_major;
  uint16_t abi_minor;

  /* time */
  uint32_t (*millis)(void);
  void (*delay_ms)(uint32_t ms);

  /* input: call input_update() once per frame, then read the snapshot */
  void (*input_update)(void);
  uint16_t (*buttons_held)(void);
  uint16_t (*buttons_pressed)(void);

  /* display: 128x64 mono frame, Arduboy layout (8 vertical px per byte, 1024 bytes).
     Blocks only until the previous frame has been picked up. */
  void (*present_mono)(const uint8_t *frame);

  /* true once the player asked to leave (HOME). The game should return from game_main. */
  int (*should_exit)(void);

  /* debug log to the serial console */
  void (*log)(const char *msg);

  /* --- ABI 0.2 --- */
  uint32_t (*micros)(void);
  uint32_t (*random32)(void);  /* hardware RNG */

  /* --- ABI 0.3: saves (spec 7.2) ---
     Each game has its own storage: ARC_SAVE_SLOTS slots plus key-value entries,
     ARC_SAVE_QUOTA bytes in total. Writes land in RAM at once and reach flash
     atomically a moment later (and when the game exits), so a power loss costs
     at most the last seconds. Results: bytes read/stored, 0 = no such entry,
     negative = error (ARC_SAVE_E*). */
  int32_t (*save_load)(uint32_t slot, void *buf, uint32_t size);
  int32_t (*save_store)(uint32_t slot, const void *buf, uint32_t size);
  int32_t (*save_erase)(uint32_t slot);
  /* key: 1..32 chars, must not start with '#' */
  int32_t (*kv_get)(const char *key, void *buf, uint32_t size);
  int32_t (*kv_set)(const char *key, const void *buf, uint32_t size);

  /* --- ABI 0.4: tones (one square-wave voice; the mixer comes later) --- */
  /* play hz for ms milliseconds (ms 0 = until stopped); hz 0 = silence */
  void (*tone)(uint32_t hz, uint32_t ms);
  /* play a sequence {hz, ms}, ..., ARC_TONES_END or ARC_TONES_REPEAT
     (ArduboyTones format). Read while playing: keep it valid until it ends. */
  void (*tone_sequence)(const uint16_t *seq);
  void (*tone_stop)(void);
  int (*tone_playing)(void);
} SystemApi;

/* Every module exports exactly this entry point. Return value is the exit code. */
typedef int (*GameMainFn)(const SystemApi *sys);

#ifdef __cplusplus
}
#endif

#endif /* ARCLET_SYSTEM_API_H */
