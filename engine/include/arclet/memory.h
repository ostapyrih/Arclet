#ifndef ARCLET_MEMORY_H
#define ARCLET_MEMORY_H

#include <stddef.h>

typedef struct ArcMemoryPool {
  size_t limit;      /* session ceiling at launch */
  size_t used;       /* charged bytes, including manager headers */
  size_t peak;
  size_t available;  /* current headroom after system reserve */
  size_t largest;    /* largest current payload estimate */
} ArcMemoryPool;

enum {
  ARC_MEMORY_OK = 0,
  ARC_MEMORY_BUDGET,
  ARC_MEMORY_CONTIGUOUS,
  ARC_MEMORY_ALLOCATOR
};

typedef struct ArcMemoryStats {
  ArcMemoryPool internal;
  ArcMemoryPool external;
  size_t failed_size; /* most recent failed allocation or resize, zero if none */
  int failure;       /* ARC_MEMORY_* for the last failed attempt */
} ArcMemoryStats;

#endif
