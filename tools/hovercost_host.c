// The host's side of /tests/hovercost (tools/hovercost_host.sh): the parts
// of libos64 that are system calls or the heap, by the C library.
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void os64_exit(int32_t code) { exit(code); }
void *os64_malloc(size_t n) { return malloc(n ? n : 1); }
void *os64_calloc(size_t count, size_t n) { return calloc(count ? count : 1, n ? n : 1); }
void *os64_realloc(void *p, size_t n) { return realloc(p, n ? n : 1); }
void os64_free(void *p) { free(p); }
int64_t os64_write(int32_t handle, const void *bytes, size_t n)
{
    (void)handle;
    int64_t put = (int64_t)fwrite(bytes, 1, n, stdout);
    fflush(stdout);
    return put;
}
int64_t os64_micros(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
