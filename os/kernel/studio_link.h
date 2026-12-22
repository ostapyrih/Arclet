// Local services of a game that Studio runs on this console (PLAN 11.4.3): over the developer
// console, the same on a real board and on a virtual one. Studio answers in the place of Arclet
// Network, so there is no Wi-Fi, account or session. Only a one-shot run from USB opens it.
//
// Console to Studio, one line for each piece of a message (up to kPiece bytes, base64):
//   [link] <kind><seq><+ more | . last | ! dropped> <data>
//     s  a session request, as the game wrote it    d f  a Database or Files request and its body
//     c  the id of the instance the game has entered        m  a datagram of the match
//   [link] a          the last frame is read, the next may come
// Studio to console, one frame at a time: 'W', kind, size (2 bytes), data
//   s  seq, status (4), result, ticket      d  seq, Answer; then its body in b frames      m  a datagram
#pragma once
#include <arclet/local.h>

#include "engine/match.h"
#include "kernel/cloud_database.h"

namespace arclet::studio_link {

constexpr size_t kPiece = 177, kFrame = 262;  // the RX buffer holds a frame and the buttons
constexpr size_t kTicket = 65;

struct Reply {
  int32_t status = 0;
  ArcSessionResult result{};
  char ticket[kTicket]{};
};

bool begin(const cloud_database::Scope &scope, cloud_database::OpenStage open);  // before the game
void end();
bool active();

// The runner's task.
void receive();  // after 'W' on the console
void pump();

// The game's task.
int32_t databaseCall(int32_t op, uint32_t arg, ArcLocal &msg);
bool request(const void *data, size_t size);
bool answer(Reply &reply);  // false: not yet
void entered(uint64_t instance);
extern const MatchWire kWire;

}  // namespace arclet::studio_link
