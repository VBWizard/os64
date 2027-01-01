#ifndef OS64_MEDIA_PARAM_H
#define OS64_MEDIA_PARAM_H
#include <stdbool.h>
#include <stdint.h>

#pragma GCC visibility push(default)

typedef enum {
    OS64_PARAM_SET, OS64_PARAM_LINEAR, OS64_PARAM_EXPONENTIAL,
    OS64_PARAM_TARGET, OS64_PARAM_CURVE, OS64_PARAM_CANCEL, OS64_PARAM_HOLD
} os64_media_automation_t;

typedef struct {
    os64_media_automation_t kind;
    double time, duration; // Seconds. For a target, duration is the time constant.
    float value;
    const float *curve;
    uint32_t points;
} os64_media_event_t;

typedef struct {
    os64_media_event_t event;
    double end, ramp_start, scheduled;
    float initial;
} os64_media_segment_t;

// The owner supplies storage and keeps curve data immutable until removal.
// Mutate between render calls. A zero-event timeline uses its initial value.
typedef struct {
    os64_media_segment_t *segments;
    uint32_t count, capacity;
    float initial;
} os64_media_param_t;

typedef enum {
    OS64_PARAM_OK, OS64_PARAM_INVALID, OS64_PARAM_OVERLAP, OS64_PARAM_FULL
} os64_media_param_result_t;

// Insert in time order, preserving call order on ties. A first ramp may
// need a second slot for its implicit anchor. Failure leaves the list intact.
os64_media_param_result_t os64_media_param_schedule(os64_media_param_t *,
        os64_media_event_t event, double current_time);

// Evaluate intrinsic values without modulation or nominal-range clamping.
// Use one value for a k-rate quantum and one per frame for a-rate.
float os64_media_param_value(const os64_media_param_t *, double time);
void os64_media_param_render(const os64_media_param_t *, uint64_t first,
        uint32_t frames, double sample_rate, float *out);

#pragma GCC visibility pop
#endif
