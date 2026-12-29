#ifndef YONDER_LOCAL_READ_H
#define YONDER_LOCAL_READ_H

// A file on this machine, read for a document that names it: the one door
// the pool's jobs (a script, a sheet, a picture, a font) open a file: address
// through, so the question of who may is asked where the file is opened, of
// the address opened, and cannot be left out by a job that reads one.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "way/way.h"

typedef enum {
    YONDER_LOCAL_NONE,              // no file: address: nothing is read
    YONDER_LOCAL_REFUSED,           // way_file_refused, of the hooks' own origin
    YONDER_LOCAL_FAILED,            // no such file, one past `cap`, or no memory
    YONDER_LOCAL_READ               // `*bytes`, the caller's to free, of `*len`
} yonder_local_t;

// What a refusal is called on a page's record.
#define YONDER_LOCAL_REFUSED_WHY "a file on this machine, which this page may not read"

// `url`'s file, whole, for the document `hooks` asks as (its metadata's
// origin). `*bytes` is NULL and `*len` 0 on every answer but READ.
yonder_local_t yonder_local_read(const way_hooks_t *hooks, const char *url, size_t cap, uint8_t **bytes, size_t *len);

#endif
