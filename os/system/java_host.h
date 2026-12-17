/* Launch contract for the signed Java ME runtime. All pointers are borrowed for
 * one invocation. Allocations belong to the session, including on forced HOME. */
#pragma once
#include <stddef.h>
#include <arclet/system_api.h>

enum { ARC_JAVA_NO_MEMORY = -3 };

struct ArcJavaHost {
  uint32_t size;
  const uint8_t *image;
  size_t image_size;
  void *(*allocate)(size_t);
  void *(*resize)(void *, size_t);
  void (*release)(void *);
  void (*memory)(uint32_t *available, uint32_t *largest);
  int (*next_event)();
  uint32_t (*buttons)();
  void (*present)(const uint8_t *rgb332, int width, int height);
  uint32_t (*profile_session)();
  void (*log)(const char *, ...);
  double (*parse_double)(const char *, char **);
  void (*fail)(); /* abort the runtime invocation, returning control to the runner */
  void (*fail_memory)(); /* optional on the original 0.1.8 host */
  /* Optional: the host chooses the pool and preserves room for native VM data. */
  uint8_t *(*heap_chunk)(uint32_t maximum, uint32_t *actual);
  void (*png_scratch)(bool active); /* optional: tag transient allocations during PNG decoding */
  int64_t (*unix_time_ms)(); /* optional: system clock in UTC milliseconds, or 0 if unset */
};
