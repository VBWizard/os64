#ifndef YONDER_SLOW_TASK_H
#define YONDER_SLOW_TASK_H

#include <stdbool.h>
#include <stdint.h>

// The winning task owns its copy. No pointers into a page survive dispatch.
enum { YONDER_SLOW_TEXT = 1792 };

typedef struct {
    uint64_t runtime_id, runs, ticks, overflows;
} yonder_slow_counters_t;

typedef struct {
    int64_t elapsed_us;
    uint32_t frames, channels, rate, segment;
    int status;
} yonder_slow_render_t;

typedef enum {
    SLOW_AUDIO_RENDER, SLOW_CLOSE_BEGIN, SLOW_JOIN_BEGIN, SLOW_JOIN_END, SLOW_CLOSE_END
} yonder_slow_audio_t;

typedef void (*yonder_audio_trace_t)(yonder_slow_audio_t, const yonder_slow_render_t *);

// Window thread, with a process-lifetime marker shared by its runtimes.
void yonder_slow_start(void);
void yonder_slow_stop(void);
uint8_t *yonder_slow_marker(void);
struct os64_js_task_metrics *yonder_slow_metrics(void);
void yonder_slow_begin(int64_t now, yonder_slow_counters_t counters);
void yonder_slow_phase(bool finishing);
void yonder_slow_audio(yonder_slow_audio_t event, const yonder_slow_render_t *render);
void yonder_slow_cancel(void);
// Borrowed until the next end. Empty for a short or discarded task.
const char *yonder_slow_end(int64_t now, yonder_slow_counters_t counters, uint64_t elapsed_ticks);

#endif
