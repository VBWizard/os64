#ifndef DOM_AUDIO_BUFFER_H
#define DOM_AUDIO_BUFFER_H

#include "dom/dom.h"
#include "quickjs.h"
#include <stdint.h>

#define D_AUDIO_CHANNELS 32u

/* A source's borrowed render input. Acquire and release on the Window
 * thread. The owner keeps this handle until rendering has finished reading
 * the planes and releases it before freeing the DOM binding. */
typedef struct {
    const float *planes[D_AUDIO_CHANNELS];
    uint32_t channels, length;
    float rate;
} DAudioSamples;

// Private writable planes, valid until delivery or disposal of the result.
JSValue d_audio_render_buffer(os64_dom_t *, JSContext *, uint32_t channels, uint32_t frames,
                              float rate, float **planes);

JSValue d_audio_decoded_buffer(os64_dom_t *, JSContext *, uint32_t channels, uint32_t frames, float rate, void *job);

/* Pass a zero-initialized or released handle. An externally detached channel
 * gives an empty acquisition. On a JS exception return -1, leaving the
 * handle empty. */
int d_audio_buffer_acquire(JSContext *, JSValueConst buffer, DAudioSamples *);
void d_audio_samples_release(DAudioSamples *);

#endif
