#ifndef MEDIA_DSP_H
#define MEDIA_DSP_H
#include <os64/media_graph.h>
#include <os64/media_param.h>

typedef struct {
    unsigned size, bands;
    float scale;
    float table[];
} MediaWave;

double media_param_constant_until(const os64_media_param_t *, double time);

// The custom format concatenates real and imaginary coefficients.
MediaWave *media_wave_make(float rate, unsigned shape, const float *data, unsigned count,
                           bool normalize, void *(*allocate)(size_t, size_t));
void media_wave_advance(const MediaWave *, double *phase, float frequency, uint64_t frames, double fraction);
float media_wave_sample(const MediaWave *, double *phase, float frequency);

typedef struct {
    float history[2][1024];
    uint64_t stereo[16];
    unsigned write;
    float detector, envelope, reduction, peak;
    bool initialized;
    uint16_t pending;
} MediaCompressor;

void media_compressor_idle(MediaCompressor *, double rate, uint64_t from, uint64_t until,
                           const os64_media_param_t *attack, const os64_media_param_t *release);
// Both planes are writable. Each width entry is the input channel count
// on entry and the delayed output channel count on return.
void media_compress(MediaCompressor *, float rate, const float values[5], float *const *planes,
                    uint8_t *width, unsigned frames);
#endif
