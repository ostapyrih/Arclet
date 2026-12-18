#pragma once
#include <arclet/local.h>

// The request appends up to 64 UTF-8 bytes + NUL to ArcSessionRequest.
// tag is the template, code is the source Session code for transfer.
// No existing Session or local-radio opcode, struct or packet changes.
enum { ARC_INSTANCE_PREPARE=27, ARC_INSTANCE_JOIN, ARC_INSTANCE_TRANSFER };
typedef struct ArcInstanceResult {
  uint64_t id;
  char code[13]; /* Ephemeral admission room, not the stable instance key. */
} ArcInstanceResult;
