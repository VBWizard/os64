#ifndef OS64_MEDIA_BUFFER_SOURCE_H
#define OS64_MEDIA_BUFFER_SOURCE_H

#include <stdbool.h>
#include <stdint.h>

#pragma GCC visibility push(default)

// A non-looping source on the render thread. The owner retains the immutable
// planes and their pointer table through completion. Separate sources may
// borrow the same samples. Times ending in _frame are on the context clock.
// The position is measured in fractional input frames.
typedef struct {
    const float *const *planes;
    uint32_t channels, length;
    double rate_ratio;
    uint64_t start_frame, stop_frame, next_frame, segment_frame;
    double position, step;
    bool ended;
    uint64_t ended_frame;
} os64_media_buffer_source_t;

// Schedule a fresh voice. Offset is in input frames and is clamped to length.
// Returns false for invalid dimensions, rates, offset or storage.
bool os64_media_buffer_source_init(os64_media_buffer_source_t *source,
        const float *const *planes, uint32_t channels, uint32_t length,
        double buffer_rate, double context_rate, uint64_t start_frame, double offset);

// Replace the scheduled stop until completion. The stop frame itself is silent.
void os64_media_buffer_source_stop(os64_media_buffer_source_t *source, uint64_t frame);

// Add the voice to same-channel Float32 accumulators, or advance it through
// silence with output == NULL. Playback rate and detune (cents) are constant
// over the call. Render adjacent context intervals after the onset. For a
// late first call the initial rate applies from the scheduled start.
// Returns 1 on the transition to ended, 0 otherwise, or -1 for invalid
// arguments (without advancing). ended_frame is the first silent frame at
// completion. The render path neither allocates nor opens a device.
int os64_media_buffer_source_render(os64_media_buffer_source_t *source,
        uint64_t first_frame, uint32_t count, double playback_rate, double detune,
        float *const *output);

// A duration is measured in input frames from the clamped starting offset.
// The signed playhead can change speed or direction between calls.
typedef struct {
    double offset, duration;
} os64_media_buffer_region_t;

// As render, with an optional duration supplied at start. Keep the same
// region through completion. A null region plays to the natural end.
int os64_media_buffer_source_render_region(os64_media_buffer_source_t *source,
        uint64_t first_frame, uint32_t count, double playback_rate, double detune,
        const os64_media_buffer_region_t *region, float *const *output);

#pragma GCC visibility pop
#endif
