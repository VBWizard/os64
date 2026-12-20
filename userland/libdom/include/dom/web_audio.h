#ifndef OS64_DOM_WEB_AUDIO_H
#define OS64_DOM_WEB_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Program-wide sample admission. libdom also charges the backing allocation
 * to its creating realm and page. Both callbacks run on the JS owner thread
 * and must not enter the engine. Release may run during runtime teardown. */
typedef struct {
    void *opaque;
    bool (*reserve_samples)(void *opaque, size_t bytes);
    void (*release_samples)(void *opaque, size_t bytes);
} os64_dom_web_audio_provider_t;

// A Window owns the opaque context and source handles. close and release
// fence renderer reads before the Window frees the borrowed sample planes.
typedef struct {
    void *(*open)(void);
    void (*close)(void *context);
    void (*run)(void *context, bool running);
    double (*time)(void *context);
    void *(*reserve)(void *context);
    void (*start)(void *context, void *source, const float *const *planes,
                  uint32_t channels, uint32_t length, float sample_rate,
                  double when, double offset, double rate, bool connected);
    void (*update)(void *context, void *source, double rate, bool connected, double stop);
    bool (*ended)(void *context, void *source);
    void (*release)(void *context, void *source);
} os64_dom_audio_live_t;

// Configure the reserved source before start publishes it to the renderer.
typedef void (*os64_dom_audio_source_duration_fn)(void *source, double input_frames);

// Window-thread decode operations. submit copies the encoded bytes before
// returning. poll returns 0 while pending, 1 for a complete planar result,
// and -1 on failure. release fences ownership on completion or cancellation.
typedef struct {
    // Assign a program-unique id on first use of a zero owner. The job may
    // outlive its Window while cancellation unwinds on a worker.
    void *(*submit)(uint64_t *owner, const uint8_t *bytes, size_t length, uint32_t rate);
    int (*poll)(void *job, uint32_t *channels, uint32_t *frames);
    void (*copy)(void *job, float *const *planes);
    void (*release)(void *job);
} os64_dom_audio_decode_t;

// A graph provider owns the render cursor and fences borrowed inputs and
// output planes at close. length zero selects live output. poll consumes a
// transition (0 pending, 1 finished, 2 paused, negative on failure).
struct os64_media_graph_change;
typedef struct {
    void *(*open)(double rate, uint32_t channels, uint32_t length);
    void (*close)(void *);
    double (*time)(void *);
    void (*run)(void *, bool);
    int (*edit)(void *, struct os64_media_graph_change *);
    bool (*render)(void *, float *const *planes);
    int (*poll)(void *);
    bool (*pause_at)(void *, double seconds);
} os64_dom_audio_graph_t;

#endif
