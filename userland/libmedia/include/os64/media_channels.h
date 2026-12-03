#ifndef OS64_MEDIA_CHANNELS_H
#define OS64_MEDIA_CHANNELS_H

#include <stdbool.h>
#include <stdint.h>

#pragma GCC visibility push(default)

typedef enum {
    OS64_MEDIA_CHANNELS_DISCRETE,
    OS64_MEDIA_CHANNELS_SPEAKERS
} os64_media_channel_interpretation_t;

// Add one connection's Float32 output to an input's channel accumulators.
// Use 1–32 channels on each side, with frames samples per plane.
// Output planes must be distinct and disjoint from the input. A caller
// clears accumulators once before summing its incoming connections.
bool os64_media_channels_add(const float *const *input, uint32_t input_channels,
        float *const *output, uint32_t output_channels, uint32_t frames,
        os64_media_channel_interpretation_t interpretation);

// Apply a gain node's rendered parameter to its summed input in place.
// Pass one constant value or one value per frame, disjoint from the planes.
// Both operations validate dimensions and pointers before changing samples.
bool os64_media_channels_gain(float *const *planes, uint32_t channels, uint32_t frames,
        const float *gain, uint32_t gain_values);

// Interleave and quantize a stereo destination at the device boundary.
void os64_media_channels_stereo_s16(const float *left, const float *right, uint32_t frames, int16_t *out);

#pragma GCC visibility pop
#endif
