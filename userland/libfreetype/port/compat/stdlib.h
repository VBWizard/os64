#pragma once
#include <stddef.h>
/* Brotli links its default allocator even when the caller supplies a pair.
 * Refuse that path so a missing callback cannot bypass the engine budget. */
static inline void *malloc(size_t n) { (void)n; return NULL; }
static inline void free(void *p) { (void)p; }
