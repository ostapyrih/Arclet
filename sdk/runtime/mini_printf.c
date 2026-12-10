/* sprintf family for modules: %d %i %u %x %X %o %c %s %p %%, flags '-' '0' and width,
 * 'l'/'h' length modifiers. No floating point (avr-libc's default has none either). */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { char *p; size_t left; int total; } Out;

static void put(Out *o, char c) {
  if (o->left > 1) { *o->p++ = c; o->left--; }
  o->total++;
}

static void put_num(Out *o, unsigned long v, int base, int upper, int neg, int width, int zero, int left) {
  char tmp[24];
  int n = 0;
  do { int d = (int)(v % (unsigned)base); tmp[n++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10); v /= (unsigned)base; } while (v);
  int len = n + (neg ? 1 : 0);
  if (!left && !zero) while (width-- > len) put(o, ' ');
  if (neg) put(o, '-');
  if (!left && zero) while (width-- > len) put(o, '0');
  while (n) put(o, tmp[--n]);
  if (left) while (width-- > len) put(o, ' ');
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
  Out o = {buf, size, 0};
  for (; *fmt; fmt++) {
    if (*fmt != '%') { put(&o, *fmt); continue; }
    fmt++;
    int left = 0, zero = 0, width = 0, lng = 0;
    for (;; fmt++) { if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else break; }
    while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
    while (*fmt == 'l' || *fmt == 'h') { if (*fmt == 'l') lng = 1; fmt++; }
    switch (*fmt) {
      case 'd': case 'i': {
        long v = lng ? va_arg(ap, long) : va_arg(ap, int);
        put_num(&o, v < 0 ? (unsigned long)(-v) : (unsigned long)v, 10, 0, v < 0, width, zero, left);
        break;
      }
      case 'u': put_num(&o, lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned), 10, 0, 0, width, zero, left); break;
      case 'x': put_num(&o, lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned), 16, 0, 0, width, zero, left); break;
      case 'X': put_num(&o, lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned), 16, 1, 0, width, zero, left); break;
      case 'o': put_num(&o, lng ? va_arg(ap, unsigned long) : va_arg(ap, unsigned), 8, 0, 0, width, zero, left); break;
      case 'p': put_num(&o, (unsigned long)(uintptr_t)va_arg(ap, void *), 16, 0, 0, width, zero, left); break;
      case 'c': put(&o, (char)va_arg(ap, int)); break;
      case 's': {
        const char *s = va_arg(ap, const char *);
        if (!s) s = "(null)";
        int len = 0;
        while (s[len]) len++;
        if (!left) while (width-- > len) put(&o, ' ');
        while (*s) put(&o, *s++);
        if (left) while (width-- > len) put(&o, ' ');
        break;
      }
      case '%': put(&o, '%'); break;
      case 0: fmt--; break;
      default: put(&o, '%'); put(&o, *fmt); break;
    }
  }
  if (size) *o.p = 0;
  return o.total;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  int r = vsnprintf(buf, size, fmt, ap);
  va_end(ap);
  return r;
}

int sprintf(char *buf, const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  int r = vsnprintf(buf, (size_t)-1 >> 1, fmt, ap);
  va_end(ap);
  return r;
}
