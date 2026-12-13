#pragma once
#include <stdint.h>

enum { ARC_LOCAL_MAX = 230, ARC_LOCAL_PLAYERS = 4 };
enum { ARC_LOCAL_IDLE, ARC_LOCAL_SEARCH, ARC_LOCAL_JOINING, ARC_LOCAL_LOBBY,
       ARC_LOCAL_PLAYING, ARC_LOCAL_LOST };
enum { ARC_LOCAL_HOST, ARC_LOCAL_SCAN, ARC_LOCAL_JOIN, ARC_LOCAL_READY,
       ARC_LOCAL_START, ARC_LOCAL_POLL, ARC_LOCAL_SEND, ARC_LOCAL_LEAVE, ARC_MATCH_POLL, ARC_MATCH_SEND };

typedef struct ArcLocal {
  uint32_t room, rooms[4];
  uint8_t state, slot, players, ready; /* players and ready are bit masks */
  uint8_t sender, size, data[ARC_LOCAL_MAX];
} ArcLocal;
