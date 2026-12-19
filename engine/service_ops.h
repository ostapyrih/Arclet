// The engine's calls into the kernel's services (Platform::service). Internal to Arclet
// OS: a module reaches these only through the local, online, database and files
// interfaces (os/abi-1.0.md), so the numbers can change with any firmware.
#pragma once
#include <arclet/local.h>

enum ArcServiceOp {
  ARC_OP_LOCAL_HOST = 0, ARC_OP_LOCAL_SCAN, ARC_OP_LOCAL_JOIN, ARC_OP_LOCAL_READY, ARC_OP_LOCAL_START,
  ARC_OP_LOCAL_POLL, ARC_OP_LOCAL_SEND, ARC_OP_LOCAL_LEAVE,
  ARC_OP_MATCH_POLL = 8, ARC_OP_MATCH_SEND = 9,
  ARC_OP_SESSION_BEGIN = 10, ARC_OP_SESSION_RESULT = 11,  // ArcSessionRequest + extra bytes in ArcLocal.data
  ARC_OP_DATABASE_BEGIN = 12, ARC_OP_DATABASE_WRITE, ARC_OP_DATABASE_POLL, ARC_OP_DATABASE_READ,
  ARC_OP_DATABASE_CANCEL,
  ARC_OP_FILES_BEGIN = 17, ARC_OP_FILES_WRITE, ARC_OP_FILES_POLL, ARC_OP_FILES_READ, ARC_OP_FILES_CANCEL,
};

// Session actions a module may send: 1..7 sessions, 12 RPC, 13..20 rooms, 24..26 queue,
// 27..29 runtime instances. 8..11 (data) and 21..23 (worlds) are retired.
constexpr bool arcSessionActionKnown(unsigned action) {
  return (action >= 1 && action <= 7) || (action >= 12 && action <= 20) || (action >= 24 && action <= 29);
}
