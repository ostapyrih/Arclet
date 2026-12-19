#include "arclet_serial.h"

ArcSerial Serial;

size_t ArcSerial::write(uint8_t c) {
#if ARCLET_SERIAL_LOG
  if (c == '\n' || _length == sizeof(_line) - 1) {
    _line[_length] = '\0';
    if (arc_sys) arc_sys->core->log(_line);
    _length = 0;
  } else if (c != '\r') {
    _line[_length++] = static_cast<char>(c);
  }
#else
  (void)c;
#endif
  return 1;
}
