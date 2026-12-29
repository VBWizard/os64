// local_read.c — a file: address read for a pool job (local_read.h).

#include "local_read.h"
#include "os64/mem.h"
#include "os64/slurp.h"
#include "os64/str.h"

yonder_local_t yonder_local_read(const way_hooks_t *hooks, const char *url, size_t cap, uint8_t **bytes, size_t *len)
{
    *bytes = NULL;
    *len = 0;
    if (os64_strlen(url) <= 7 || os64_memcmp(url, "file://", 7) != 0)
        return YONDER_LOCAL_NONE;
    if (way_file_refused(&hooks->metadata.origin, url))
        return YONDER_LOCAL_REFUSED;
    return os64_slurp(url + 7, cap, bytes, len) == OS64_SLURP_OK ? YONDER_LOCAL_READ : YONDER_LOCAL_FAILED;
}
