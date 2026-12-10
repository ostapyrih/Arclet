// PROGMEM on ESP32: no separate flash address space, so reads are plain loads.
// Module rodata lives in DRAM (byte-addressable), so byte reads are safe.
#pragma once
#include <stdint.h>
#include <string.h>

#define PROGMEM
#define PGM_P const char *
#define PSTR(s) (s)
#define pgm_read_byte(a) (*(const uint8_t *)(a))
#define pgm_read_word(a) (*(const uint16_t *)(a))
#define pgm_read_dword(a) (*(const uint32_t *)(a))
#define pgm_read_float(a) (*(const float *)(a))
#define pgm_read_ptr(a) (*(void *const *)(a))
#define pgm_read_byte_near(a) pgm_read_byte(a)
#define pgm_read_word_near(a) pgm_read_word(a)
#define pgm_read_byte_far(a) pgm_read_byte(a)
#define memcpy_P memcpy
#define strlen_P strlen
#define strcpy_P strcpy
#define strcmp_P strcmp
typedef char prog_char;
typedef uint8_t prog_uchar;
#define sprintf_P sprintf
#define snprintf_P snprintf
#define vsnprintf_P vsnprintf
