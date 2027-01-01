#include "system/zones.h"

#include <time.h>

namespace arclet::zones {
namespace {

// Daylight saving runs from one Sunday to another; minute: local standard time of the change.
struct Change { uint8_t month, sunday; };  // months from 0; the sunday-th one, 5 = the last
struct Saving { Change from, to; int16_t from_minute, to_minute; };
constexpr Saving kSaving[] = {
    {{2, 5}, {9, 5}, 0, 0},       // Europe: everywhere at 01:00 UTC
    {{2, 2}, {10, 1}, 120, 60},
    {{9, 1}, {3, 1}, 120, 120},
    {{8, 5}, {3, 1}, 120, 120},
};

int monthDays(int month, int year) {
  return month == 1 ? 28 + (year % 4 == 0) : 30 + ((month + (month > 6)) % 2 == 0);
}

// Minutes from the change to `now`; only the sign matters in other months.
int since(const tm &now, Change c, int minute) {
  if (now.tm_mon != c.month) return now.tm_mon - c.month;
  const int first = 1 + (now.tm_mday + 34 - now.tm_wday) % 7;  // the month's first Sunday
  int day = first + 7 * (c.sunday - 1);
  while (day > monthDays(now.tm_mon, now.tm_year + 1900)) day -= 7;
  return (now.tm_mday - day) * 1440 + now.tm_hour * 60 + now.tm_min - minute;
}

}  // namespace

int minutes(int64_t unix_time, int zone) {
  if (unix_time <= 0) return -1;
  if (!valid(zone)) zone = kUtc;
  const time_t standard = time_t(unix_time + offset(zone) * 60);
  tm now{};
  if (!gmtime_r(&standard, &now)) return -1;
  bool summer = false;
  if (rule(zone) != kNone) {
    const Saving &s = kSaving[rule(zone) - 1];
    const int shift = rule(zone) == kEurope ? 60 + offset(zone) : 0;
    const bool after = since(now, s.from, s.from_minute + shift) >= 0;
    const bool before = since(now, s.to, s.to_minute + shift) < 0;
    summer = s.from.month < s.to.month ? after && before : after || before;  // across New Year in the south
  }
  return (now.tm_hour * 60 + now.tm_min + 60 * summer) % 1440;
}

}  // namespace arclet::zones
