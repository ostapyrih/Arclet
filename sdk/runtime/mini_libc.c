/* The few C library functions modules need. Modules link no libc of their own. */
#include <stddef.h>
#include <stdint.h>

void *memset(void *d, int c, size_t n) {
  uint8_t *p = d;
  while (n--) *p++ = (uint8_t)c;
  return d;
}
void *memcpy(void *d, const void *s, size_t n) {
  uint8_t *a = d;
  const uint8_t *b = s;
  while (n--) *a++ = *b++;
  return d;
}
void *memmove(void *d, const void *s, size_t n) {
  uint8_t *a = d;
  const uint8_t *b = s;
  if (a < b) { while (n--) *a++ = *b++; }
  else { a += n; b += n; while (n--) *--a = *--b; }
  return d;
}
int memcmp(const void *x, const void *y, size_t n) {
  const uint8_t *a = x, *b = y;
  for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
  return 0;
}
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
int strcmp(const char *a, const char *b) {
  while (*a && *a == *b) { a++; b++; }
  return (uint8_t)*a - (uint8_t)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
  for (; n; n--, a++, b++) { if (*a != *b || !*a) return (uint8_t)*a - (uint8_t)*b; }
  return 0;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *strncpy(char *d, const char *s, size_t n) {
  char *r = d;
  while (n && (*d = *s)) { d++; s++; n--; }
  while (n--) *d++ = 0;
  return r;
}
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }

static char *utoa_impl(unsigned long v, char *buf, int base) {
  char tmp[33];
  int i = 0;
  do { int d = (int)(v % (unsigned)base); tmp[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= (unsigned)base; } while (v);
  char *p = buf;
  while (i) *p++ = tmp[--i];
  *p = 0;
  return buf;
}
char *ultoa(unsigned long v, char *buf, int base) { return utoa_impl(v, buf, base); }
char *utoa(unsigned v, char *buf, int base) { return utoa_impl(v, buf, base); }
char *ltoa(long v, char *buf, int base) {
  if (v < 0 && base == 10) { buf[0] = '-'; utoa_impl((unsigned long)(-v), buf + 1, base); return buf; }
  return utoa_impl((unsigned long)v, buf, base);
}
char *itoa(int v, char *buf, int base) { return ltoa(v, buf, base); }
