#pragma once
#include <string>

namespace arclet::dashboard {
// Scoped to the console's dashboard screen. After poll(), a mutation may have
// changed the library; its handlers run on the launcher task.
std::string start(const std::string &ip);
void poll();
void stop();
}  // namespace arclet::dashboard
