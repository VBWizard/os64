#ifndef MEDIA_DSP_H
#define MEDIA_DSP_H
#include <os64/media_graph.h>

typedef struct {
    unsigned size, bands;
    float scale;
    float table[];
} MediaWave;

// The custom format concatenates real and imaginary coefficients.
MediaWave *media_wave_make(float rate, unsigned shape, const float *data, unsigned count,
                           bool normalize, void *(*allocate)(size_t, size_t));
float media_wave_sample(const MediaWave *, double *phase, float frequency);

typedef struct {
    float history[2][1024];
    unsigned write;
    float detector, envelope, reduction, peak;
    bool initialized;
    uint16_t pending;
} MediaCompressor;

void media_compress(MediaCompressor *, float rate, const float values[5], float *const *planes,
                    unsigned channels);
#endif
