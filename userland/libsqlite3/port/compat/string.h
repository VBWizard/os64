#ifndef OS64_SQLITE_STRING_H
#define OS64_SQLITE_STRING_H
#include <os64/str.h>
#define memset os64_memset
#define memcpy os64_memcpy
#define memmove os64_memmove
#define memchr os64_memchr
#define memcmp os64_memcmp
#define strcmp os64_strcmp
#define strlen os64_strlen
#define strchr os64_strchr
#define strrchr os64_strrchr

static inline int strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        int d = (unsigned char)a[i] - (unsigned char)b[i];
        if (d || !a[i]) return d;
    }
    return 0;
}

static inline size_t strspn(const char *s, const char *accept)
{
    size_t n = 0;
    while (s[n] && os64_strchr(accept, s[n])) ++n;
    return n;
}

static inline size_t strcspn(const char *s, const char *reject)
{
    size_t n = 0;
    while (s[n] && !os64_strchr(reject, s[n])) ++n;
    return n;
}
#endif
