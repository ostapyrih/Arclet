/* .arc module container, version 0 (Phase 0 prototype; signature and manifest come later).
 *
 *   ArcHeader
 *   text   [text_size]      code + literals, linked at 0, loaded into IRAM (32-bit access only)
 *   data   [data_size]      rodata + data, linked at ARC_DATA_LINK_BASE, loaded into DRAM
 *   relocs [reloc_count]    uint32 each, see ARC_RELOC_*
 *   (bss_size bytes of zeroed DRAM follow data at run time)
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

#endif /* ARCLET_ARC_FORMAT_H */
