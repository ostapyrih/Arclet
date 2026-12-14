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

// Session control v1 travels inside ArcLocal.data. Credentials stay in the host.
enum { ARC_SESSION_BEGIN=10, ARC_SESSION_RESULT };
enum { ARC_SESSION_CREATE=1, ARC_SESSION_FIND, ARC_SESSION_JOIN, ARC_SESSION_RESUME,
       ARC_SESSION_START, ARC_SESSION_INVITE, ARC_SESSION_LEAVE,
       ARC_DATA_READ, ARC_DATA_WRITE, ARC_DATA_DELETE, ARC_DATA_LIST, ARC_GAME_RPC,
       ARC_ROOM_CURRENT, ARC_ROOM_CREATE, ARC_ROOM_QUICK, ARC_ROOM_JOIN, ARC_ROOM_READY,
       ARC_ROOM_START, ARC_ROOM_TICKET, ARC_ROOM_LEAVE,
       ARC_WORLD_LIST, ARC_WORLD_CREATE, ARC_WORLD_JOIN };
enum { ARC_ROOM_HOST=1, ARC_ROOM_STARTED=2 };
enum { ARC_SESSION_ANY=0, ARC_SESSION_RELAY=1, ARC_SESSION_WASM=2 };
typedef struct ArcSessionRequest {
  uint32_t cursor;
  uint8_t action, limit, flags, mode;
  char code[13], tag[25], save[25], nick[21];
} ArcSessionRequest;
typedef struct ArcSessionEntry {
  char code[13], tag[25];
  uint8_t count, limit, mode;
} ArcSessionEntry;
typedef struct ArcSessionResult {
  uint32_t next;
  char code[13];
  uint8_t count, canCreate;
  ArcSessionEntry entries[4];
} ArcSessionResult;
