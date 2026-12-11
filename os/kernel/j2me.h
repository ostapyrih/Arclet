// J2ME games (apps/j2me): a game converted into the spare system slot shows up in the
// library and runs on our Java machine, through the same runner as native games.
#pragma once
#include "kernel/library.h"

namespace arclet::j2me_host {

bool find(library::Game &out);  // the converted game, if the spare slot holds one
int run(const library::Game &g);  // exit code, -1 = stopped or could not start

}  // namespace arclet::j2me_host
