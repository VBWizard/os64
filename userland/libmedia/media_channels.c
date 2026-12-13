#include <os64/media_channels.h>

enum { MAX_CHANNELS = 32 };

// Web Audio speaker order: L, R, C, LFE, SL, SR in 5.1, L, R, SL, SR in quad.
// Rows describe one output plane. Unconnected inputs must not enter its sum
// (even a zero coefficient times a NaN would contaminate the output).
#define SURROUND 0.70710678118654752440
typedef struct {
    unsigned inputs, outputs;
    double row[4][6];
} SpeakerMix;

static const SpeakerMix downmixes[] = {
    {2, 1, {{.5, .5}}},
    {4, 1, {{.25, .25, .25, .25}}},
    {4, 2, {{.5, 0, .5}, {0, .5, 0, .5}}},
    {6, 1, {{SURROUND, SURROUND, 1, 0, .5, .5}}},
    {6, 2, {{1, 0, SURROUND, 0, SURROUND}, {0, 1, SURROUND, 0, 0, SURROUND}}},
    {6, 4, {{1, 0, SURROUND}, {0, 1, SURROUND}, {0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 1}}}
};

static void add_plane(float *out, const float *in, uint32_t frames)
{
    for (uint32_t f = 0; f < frames; ++f) out[f] += in[f];
}

static void add_row(float *out, const float *const *input, const double *weights,
                    unsigned channels, uint32_t frames)
{
    const float *planes[6];
    double coefficients[6];
    unsigned count = 0;
    for (unsigned c = 0; c < channels; ++c) {
        if (weights[c] == 0) continue;
        planes[count] = input[c];
        coefficients[count++] = weights[c];
    }
    for (uint32_t f = 0; f < frames; ++f) {
        double sum = 0;
        for (unsigned c = 0; c < count; ++c) sum += planes[c][f] * coefficients[c];
        out[f] += (float)sum;
    }
}

bool os64_media_channels_add(const float *const *input, uint32_t inputs,
        float *const *output, uint32_t outputs, uint32_t frames,
        os64_media_channel_interpretation_t interpretation)
{
    if (!input || !output || !inputs || inputs > MAX_CHANNELS || !outputs || outputs > MAX_CHANNELS ||
        (interpretation != OS64_MEDIA_CHANNELS_DISCRETE && interpretation != OS64_MEDIA_CHANNELS_SPEAKERS))
        return false;
    for (unsigned c = 0; c < inputs; ++c) if (!input[c]) return false;
    for (unsigned c = 0; c < outputs; ++c) if (!output[c]) return false;

    if (interpretation == OS64_MEDIA_CHANNELS_SPEAKERS) {
        if (inputs == 1 && (outputs == 2 || outputs == 4)) {
            add_plane(output[0], input[0], frames);
            add_plane(output[1], input[0], frames);
            return true;
        }
        if (inputs == 1 && outputs == 6) {
            add_plane(output[2], input[0], frames);
            return true;
        }
        if (inputs == 4 && outputs == 6) {
            add_plane(output[0], input[0], frames);
            add_plane(output[1], input[1], frames);
            add_plane(output[4], input[2], frames);
            add_plane(output[5], input[3], frames);
            return true;
        }
        if (inputs > outputs) {
            for (unsigned i = 0; i < sizeof(downmixes) / sizeof(downmixes[0]); ++i) {
                const SpeakerMix *mix = &downmixes[i];
                if (inputs != mix->inputs || outputs != mix->outputs) continue;
                for (unsigned c = 0; c < outputs; ++c)
                    add_row(output[c], input, mix->row[c], inputs, frames);
                return true;
            }
        }
    }
    // Identity, stereo up-mixing and the discrete fallback all preserve indices.
    for (unsigned c = 0; c < inputs && c < outputs; ++c)
        add_plane(output[c], input[c], frames);
    return true;
}

bool os64_media_channels_gain(float *const *planes, uint32_t channels, uint32_t frames,
        const float *gain, uint32_t values)
{
    if (!planes || !channels || channels > MAX_CHANNELS || !gain ||
        (values != 1 && values != frames)) return false;
    for (unsigned c = 0; c < channels; ++c) if (!planes[c]) return false;
    for (unsigned c = 0; c < channels; ++c) {
        if (values == 1) {
            for (uint32_t f = 0; f < frames; ++f) planes[c][f] *= gain[0];
        } else {
            for (uint32_t f = 0; f < frames; ++f) planes[c][f] *= gain[f];
        }
    }
    return true;
}
