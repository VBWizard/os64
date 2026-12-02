#ifndef OS64_DOM_WEB_AUDIO_H
#define OS64_DOM_WEB_AUDIO_H

#include <stdbool.h>
#include <stddef.h>

/* Program-wide sample admission. libdom also charges the backing allocation
 * to its creating realm and page. Both callbacks run on the JS owner thread
 * and must not enter the engine. Release may run during runtime teardown. */
typedef struct {
    void *opaque;
    bool (*reserve_samples)(void *opaque, size_t bytes);
    void (*release_samples)(void *opaque, size_t bytes);
} os64_dom_web_audio_provider_t;

#endif
