#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace arclet::hal {

// Unix time of an HTTP Date header, "Tue, 22 Dec 2026 22:19:26 GMT"; 0 if it is not one.
inline int64_t httpDate(const char *text) {
  static constexpr char kMonths[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char month[4] = {};
  int day = 0, year = 0, h = 0, m = 0, s = 0, end = 0;
  if (sscanf(text, "%*3s, %2d %3s %4d %2d:%2d:%2d GMT%n", &day, month, &year, &h, &m, &s, &end) != 6 ||
      !end || text[end])
    return 0;
  const char *at = strlen(month) == 3 ? strstr(kMonths, month) : nullptr;
  if (!at || (at - kMonths) % 3 || year < 1970 || day < 1 || day > 31 || h < 0 || h > 23 || m < 0 || m > 59 ||
      s < 0 || s > 60)
    return 0;
  // Days since 1970: the year begins in March, so that a leap day is its last.
  const int number = int(at - kMonths) / 3 + 1;
  const int y = year - (number < 3), era = y / 400, of_era = y - era * 400;
  const int of_year = (153 * (number + (number > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const int64_t days = int64_t(era) * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;
  return days * 86400 + h * 3600 + m * 60 + s;
}

}  // namespace arclet::hal
