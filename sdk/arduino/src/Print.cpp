#include <Arduino.h>

size_t Print::write(const uint8_t *buf, size_t n) {
  size_t done = 0;
  while (n--) done += write(*buf++);
  return done;
}
size_t Print::write(const char *s) { return s ? write(reinterpret_cast<const uint8_t *>(s), strlen(s)) : 0; }
size_t Print::print(const __FlashStringHelper *s) { return write(reinterpret_cast<const char *>(s)); }
size_t Print::print(const char *s) { return write(s); }
size_t Print::print(char c) { return write(uint8_t(c)); }
size_t Print::print(unsigned char n, int base) { return print((unsigned long)n, base); }
size_t Print::print(int n, int base) { return print((long)n, base); }
size_t Print::print(unsigned int n, int base) { return print((unsigned long)n, base); }
size_t Print::print(long n, int base) {
  if (base == DEC && n < 0) return print('-') + printNumber((unsigned long)(-n), DEC);
  return printNumber((unsigned long)n, uint8_t(base));
}
size_t Print::print(unsigned long n, int base) { return printNumber(n, uint8_t(base)); }
size_t Print::print(double n, int digits) {
  size_t out = 0;
  if (n < 0) { out += print('-'); n = -n; }
  double rounding = 0.5;
  for (int i = 0; i < digits; i++) rounding /= 10.0;
  n += rounding;
  unsigned long whole = (unsigned long)n;
  out += printNumber(whole, DEC);
  if (digits > 0) out += print('.');
  double rest = n - double(whole);
  while (digits-- > 0) {
    rest *= 10.0;
    const int d = int(rest);
    out += print(char('0' + d));
    rest -= d;
  }
  return out;
}
size_t Print::println() { return write(uint8_t('\r')) + write(uint8_t('\n')); }
size_t Print::printNumber(unsigned long n, uint8_t base) {
  if (base < 2) base = 10;
  char buf[33];
  char *p = buf + sizeof(buf) - 1;
  *p = 0;
  do {
    const unsigned d = n % base;
    n /= base;
    *--p = char(d < 10 ? '0' + d : 'A' + d - 10);
  } while (n);
  return write(p);
}
