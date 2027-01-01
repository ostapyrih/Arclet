// Time zones of the console. The setting is the zone itself, not a place in a list: a rule
// for daylight saving and the standard offset from UTC.
#pragma once
#include <stdint.h>

namespace arclet::zones {

enum Rule { kNone, kEurope, kAmerica, kAustralia, kNewZealand, kRules };

constexpr int make(Rule rule, int minutes) { return rule << 8 | (minutes / 15 + 64); }
constexpr int offset(int zone) { return ((zone & 255) - 64) * 15; }  // standard time, minutes
constexpr Rule rule(int zone) { return Rule(zone >> 8); }
constexpr bool valid(int zone) {
  return zone >= 0 && zone >> 8 < kRules && offset(zone) >= -12 * 60 && offset(zone) <= 14 * 60;
}
constexpr int kUtc = make(kNone, 0), kKyiv = make(kEurope, 120);

// Local minutes since midnight; -1 before the clock is set.
int minutes(int64_t unix_time, int zone);

}  // namespace arclet::zones
