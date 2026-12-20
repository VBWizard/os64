// Third-octave wavetable selection and interpolation follow the Chromium
// algorithms referenced in WEB_AUDIO.md. Build the tables on the control
// side. The oscillator keeps its phase when a new table is selected.
#include "media_dsp.h"
#include <math.h>

#define PI 3.14159265358979323846

// Real part of an unscaled inverse transform of positive frequencies.
// A coefficient a - ib contributes a cos(wt) + b sin(wt).
static void transform(float *re, float *im, unsigned n)
{
    for (unsigned i = 1, j = 0; i < n; ++i) {
        unsigned bit = n / 2;
        while (j & bit) { j ^= bit; bit >>= 1; }
        j ^= bit;
        if (i < j) {
            float r = re[j], s = im[j];
            re[j] = re[i]; im[j] = im[i];
            re[i] = r; im[i] = s;
        }
    }
    for (unsigned half = 1; half < n; half *= 2) {
        double angle = PI / half;
        double dr = cos(angle), di = sin(angle);
        for (unsigned base = 0; base < n; base += half * 2) {
            double r = 1, s = 0;
            for (unsigned i = base; i < base + half; ++i) {
                unsigned j = i + half;
                float a = re[j] * r - im[j] * s;
                float b = re[j] * s + im[j] * r;
                re[j] = re[i] - a;
                im[j] = im[i] - b;
                re[i] += a;
                im[i] += b;
                double next = r * dr - s * di;
                s = s * dr + r * di;
                r = next;
            }
        }
    }
}

static float harmonic(unsigned shape, unsigned i)
{
    float f = 2 / (i * (float)PI);
    if (shape == 0) return i == 1;
    if (shape == 1) return (i & 1) ? 2 * f : 0;
    if (shape == 2) return (i & 1) ? f : -f;
    if (!(i & 1)) return 0;
    return (i & 2 ? -2 : 2) * (f * f);
}

MediaWave *media_wave_make(float rate, unsigned shape, const float *data, unsigned count,
                           bool normalize, void *(*allocate)(size_t, size_t))
{
    unsigned bits = rate <= 24000 ? 11 : rate <= 88200 ? 12 : 14;
    unsigned n = 1u << bits, bands = bits * 3;
    // Reuse the final plane for the imaginary part at each band.
    MediaWave *wave = allocate(1, sizeof(*wave) + (bands + 1) * n * sizeof(float));
    if (!wave) return NULL;
    wave->size = n;
    wave->bands = bands;
    wave->scale = n / rate;
    float *im = wave->table + bands * n;
    float gain = 1;
    for (unsigned b = 0; b < bands; ++b) {
        float *re = wave->table + b * n;
        unsigned partials = (unsigned)((n / 2) * pow(2, -(double)b / 3.0));
        if (partials == n / 2) --partials;
        if (data && partials >= count / 2) partials = count / 2 - 1;
        for (unsigned i = 0; i < n; ++i) im[i] = 0;
        for (unsigned i = 1; i <= partials; ++i) {
            re[i] = data ? data[i] : 0;
            im[i] = -(data ? data[count / 2 + i] : harmonic(shape, i));
        }
        transform(re, im, n);
        if (!b && normalize) {
            float peak = 0;
            for (unsigned i = 0; i < n; ++i)
                if (fabs(re[i]) > peak) peak = fabs(re[i]);
            if (peak) gain = 1 / peak;
        }
        for (unsigned i = 0; i < n; ++i) re[i] *= gain;
    }
    return wave;
}

static float interpolate(const float *table, unsigned mask, double phase, float step)
{
    unsigned i = (unsigned)phase;
    if (step >= .3f)
        return table[i] + ((float)phase - i) * (table[(i + 1) & mask] - table[i]);
    // Lagrange interpolation with three or five points at small increments.
    int radius = step >= .16f ? 1 : 2;
    double t = phase - i, sum = 0;
    for (int k = -radius; k <= radius; ++k) {
        double weight = 1;
        for (int j = -radius; j <= radius; ++j)
            if (k != j) weight *= (t - j) / (k - j);
        sum += weight * table[(i + k) & mask];
    }
    return sum;
}

static void advance(double *phase, unsigned n, double increment)
{
    *phase += increment;
    *phase -= floor(*phase / n) * n;
    if (*phase >= n) *phase = 0;
}

void media_wave_advance(const MediaWave *wave, double *phase, float frequency, uint64_t frames, double fraction)
{
    // Use the same Float32 step as sampling. Split long runs so the
    // product fits the double significand before reducing modulo the table.
    double step = frequency * wave->scale;
    if (fraction) advance(phase, wave->size, step * fraction);
    while (frames) {
        unsigned chunk = frames & 0xffffff;
        advance(phase, wave->size, fmod(step * chunk, wave->size));
        frames >>= 24;
        step *= 0x1p24;
    }
}

float media_wave_sample(const MediaWave *wave, double *phase, float frequency)
{
    float increment = frequency * wave->scale;
    float step = fabs(increment);
    float band = step > 0 ? 1 + 3 * log2(step) : 0;
    if (band < 0) band = 0;
    if (band > wave->bands - 1) band = wave->bands - 1;
    unsigned b = (unsigned)band, n = wave->size;
    const float *table = wave->table + n * b;
    float a = interpolate(table, n - 1, *phase, step);
    float z = b + 1 < wave->bands ? interpolate(table + n, n - 1, *phase, step) : a;
    advance(phase, n, increment);
    return a + (band - b) * (z - a);
}
