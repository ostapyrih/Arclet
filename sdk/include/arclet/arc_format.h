/* .arc module container, format version 1.
 *
 *   ArcHeader
 *   text   [text_size]      code + literals, linked at 0, loaded into IRAM (32-bit access only)
 *   data   [data_size]      rodata + data, linked at ARC_DATA_LINK_BASE, loaded into DRAM
 *   relocs [reloc_count]    uint32 each, see ARC_RELOC_*
 *   ArcMeta                 game version, API type, display modes, RAM budget, titles (v1)
 *   preview [w*h/8]         optional 1-bit preview, rows of bytes, MSB = leftmost pixel
 *   ArcSignature            optional, always the last 72 bytes: Ed25519 over every byte before it
 *   (bss_size bytes of zeroed DRAM follow data at run time)
 *
 * Version 0 files (no ArcMeta, no signature) still load in developer mode.
 *
 * Every reloc names one 32-bit word that holds a pointer. At pack time the word is
 * rewritten to an offset inside its target segment; the loader adds that segment's base.
 */
#ifndef ARCLET_ARC_FORMAT_H
#define ARCLET_ARC_FORMAT_H

#include <stdint.h>

#define ARC_MAGIC 0x30435241u /* "ARC0" little-endian */
#define ARC_DATA_LINK_BASE 0x20000000u

#define ARC_RELOC_OFFSET_MASK 0x3FFFFFFFu
#define ARC_RELOC_IN_DATA (1u << 31)   /* the word lives in data (else in text) */
#define ARC_RELOC_TO_DATA (1u << 30)   /* the word points into data/bss (else into text) */

typedef struct ArcHeader {
  uint32_t magic;
  uint16_t abi_major;
  uint16_t abi_minor;
  uint32_t text_size;
  uint32_t data_size;
  uint32_t bss_size;
  uint32_t entry;        /* offset of game_main in text */
  uint32_t reloc_count;
  char name[28];         /* NUL-terminated */
} ArcHeader;

#define ARC_META_MAGIC 0x4D435241u /* "ARCM" */
#define ARC_SIG_MAGIC 0x47535241u  /* "ARSG" */
#define ARC_FORMAT_VERSION 1

#define ARC_API_NATIVE 1   /* uses SystemApi directly (Arclet SDK) */
#define ARC_API_ARDUBOY 2  /* Arduboy2 compatibility layer */

#define ARC_MODE_MONO (1u << 0)   /* runs on 128x64 mono displays */
#define ARC_MODE_COLOR (1u << 1)  /* runs on colour displays */

typedef struct ArcMeta {
  uint32_t magic;          /* ARC_META_MAGIC */
  uint16_t format_version; /* ARC_FORMAT_VERSION */
  uint16_t size;           /* sizeof(ArcMeta) + preview bytes */
  uint32_t game_version;   /* major << 16 | minor << 8 | patch */
  uint8_t api_type;        /* ARC_API_* */
  uint8_t display_modes;   /* ARC_MODE_* */
  uint16_t flags;          /* reserved, 0 */
  uint32_t ram_budget;     /* DRAM the game needs at run time beyond data+bss (canvas etc.) */
  uint16_t preview_w, preview_h;
  char id[28];             /* same as ArcHeader.name */
  char title_en[32];       /* UTF-8, NUL-terminated */
  char title_uk[48];
  char author[32];
} ArcMeta;

typedef struct ArcSignature {
  uint32_t magic;   /* ARC_SIG_MAGIC */
  uint32_t key_id;  /* first 4 bytes of the public key, little-endian */
  uint8_t sig[64];  /* Ed25519 */
} ArcSignature;

#endif /* ARCLET_ARC_FORMAT_H */
