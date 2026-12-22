#include "hal/http_date.h"
#include <assert.h>
#include <time.h>

#include <initializer_list>

int main() {
  using arclet::hal::httpDate;
  assert(httpDate("Tue, 22 Dec 2026 22:19:26 GMT") == 1797977966);
  // Every sixth hour of 40 years, against the C library.
  for (time_t t = 1700000000; t < 1700000000 + 40LL * 366 * 86400; t += 21601) {
    char text[40];
    strftime(text, sizeof text, "%a, %d %b %Y %H:%M:%S GMT", gmtime(&t));
    assert(httpDate(text) == int64_t(t));
  }
  for (const char *bad : {"", "soon", "Tue, 22 Dec 2026", "Tue, 22 anF 2026 22:19:26 GMT", "Tue, 22 De 2026 22:19:26 GMT",
                          "Tue, 42 Dec 2026 22:19:26 GMT", "Tue, 22 Dec 2026 25:19:26 GMT",
                          "Tue, 22 Dec 2026 22:19:26 PST", "Tue, 22 Dec 2026 22:19:26 GMT+1"})
    assert(httpDate(bad) == 0);
  puts("ok   time from the Date header of a server");
}
