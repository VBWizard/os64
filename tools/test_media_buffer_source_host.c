#include <stdio.h>
#include <stdlib.h>
#include "buffer_source_checks.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed at line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

// Frame i is an impulse on input i. Read one output at that frame to measure
// the coefficient of that input without assuming the renderer's row layout.
static double expected_coefficient(unsigned inputs, unsigned outputs, unsigned src, unsigned dst)
{
    const double surround = sqrt(.5);
    if (inputs == 1) {
        if (outputs == 2 || outputs == 4) return dst < 2;
        if (outputs == 6) return dst == 2;
    }
    if (inputs == 2 && outputs == 1) return .5;
    if (inputs == 4) {
        if (outputs == 1) return .25;
        if (outputs == 2) return src % 2 == dst ? .5 : 0;
        if (outputs == 6) return dst == (src < 2 ? src : src + 2);
    }
    if (inputs == 6 && (outputs == 1 || outputs == 2 || outputs == 4)) {
        if (src == 3) return 0;
        if (outputs == 1) {
            if (src < 2) return surround;
            return src == 2 ? 1 : .5;
        }
        if (src < 2) return dst == src;
        if (src == 2) return dst < 2 ? surround : 0;
        if (outputs == 2) return dst == src - 4 ? surround : 0;
        return dst == src - 2;
    }
    return src == dst;
}

static void channel_checks(void)
{
    float impulses[32][32] = {{0}}, result[32][32];
    const float *inputs[32];
    float *outputs[32];
    for (unsigned c = 0; c < 32; ++c) {
        inputs[c] = impulses[c];
        outputs[c] = result[c];
        impulses[c][c] = 1;
    }
    for (unsigned ic = 1; ic <= 32; ++ic) {
        for (unsigned oc = 1; oc <= 32; ++oc) {
            for (unsigned speakers = 0; speakers <= 1; ++speakers) {
                for (unsigned c = 0; c < oc; ++c)
                    for (unsigned f = 0; f < ic; ++f) result[c][f] = .25f;
                CHECK(os64_media_channels_add(inputs, ic, outputs, oc, ic,
                      speakers ? OS64_MEDIA_CHANNELS_SPEAKERS : OS64_MEDIA_CHANNELS_DISCRETE));
                for (unsigned c = 0; c < oc; ++c) {
                    for (unsigned f = 0; f < ic; ++f) {
                        double k = speakers ? expected_coefficient(ic, oc, f, c) : f == c;
                        CHECK(fabs(result[c][f] - (.25 + k)) < 1e-6);
                    }
                }
            }
        }
    }

    impulses[3][0] = NAN;
    result[0][0] = result[1][0] = 0;
    CHECK(os64_media_channels_add(inputs, 6, outputs, 2, 1, OS64_MEDIA_CHANNELS_SPEAKERS));
    CHECK(result[0][0] == 1 && result[1][0] == 0);
    const float envelope[] = {-1, 0, 2};
    for (unsigned c = 0; c < 2; ++c)
        for (unsigned f = 0; f < 3; ++f) result[c][f] = (float)(c + 1);
    CHECK(os64_media_channels_gain(outputs, 2, 3, envelope, 3));
    for (unsigned c = 0; c < 2; ++c)
        for (unsigned f = 0; f < 3; ++f) CHECK(result[c][f] == envelope[f] * (c + 1));
    result[0][0] = 1;
    float gain = -2;
    outputs[1] = NULL;
    CHECK(!os64_media_channels_gain(outputs, 2, 1, &gain, 1));
    CHECK(!os64_media_channels_add(inputs, 1, outputs, 2, 1, OS64_MEDIA_CHANNELS_SPEAKERS));
    CHECK(!os64_media_channels_gain(outputs, 1, 4, &gain, 2));
    CHECK(!os64_media_channels_add(inputs, 33, outputs, 1, 1, OS64_MEDIA_CHANNELS_DISCRETE));
    CHECK(result[0][0] == 1);
    CHECK(os64_media_channels_gain(outputs, 1, 1, &gain, 1) && result[0][0] == -2);
}

static void duration_checks(void)
{
    const float data[] = {1, 2, 3, 4, 5, 6, 7, 8};
    const float *input[] = {data};
    float samples[16] = {0};
    float *out[] = {samples};
    os64_media_buffer_source_t v;
    os64_media_buffer_region_t region = {.offset = 1.5, .duration = 2.25};
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 24000, 48000, 3, region.offset));
    CHECK(os64_media_buffer_source_render_region(&v, 0, 5, 1, 0, &region, out) == 0);
    CHECK(samples[2] == 0 && samples[3] == 2.5f && samples[4] == 3);
    // Two input half-frames elapsed. Hold the cursor, then double playback speed.
    float *hold[] = {samples + 5};
    CHECK(os64_media_buffer_source_render_region(&v, 5, 1, 0, 0, &region, hold) == 0);
    CHECK(samples[5] == 3.5f);
    float *tail[] = {samples + 6};
    CHECK(os64_media_buffer_source_render_region(&v, 6, 4, 2, 0, &region, tail) == 1);
    CHECK(samples[6] == 3.5f && samples[7] == 4.5f && samples[8] == 0 && v.ended_frame == 8);
    CHECK(os64_media_buffer_source_render_region(&v, 10, 1, 1, 0, &region, NULL) == 0);

    region.offset = 3;
    region.duration = 2;
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 48000, 48000, 10, 3));
    CHECK(os64_media_buffer_source_render_region(&v, 10, 2, -1, 0, &region, NULL) == 0);
    CHECK(os64_media_buffer_source_render_region(&v, 12, 8, 1, 0, &region, NULL) == 1);
    CHECK(v.ended_frame == 16);
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 48000, 48000, 10, 3));
    CHECK(os64_media_buffer_source_render_region(&v, 100, 1, 1, 0, &region, NULL) == 1);
    CHECK(v.ended_frame == 12);
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 48000, 48000, 10, 3));
    os64_media_buffer_source_stop(&v, 11);
    CHECK(os64_media_buffer_source_render_region(&v, 0, 24, 1, 0, &region, NULL) == 1 && v.ended_frame == 11);

    region.duration = 0;
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 48000, 48000, 10, 3));
    CHECK(os64_media_buffer_source_render_region(&v, 0, 10, -1, 0, &region, NULL) == 1 && v.ended_frame == 10);
    region.duration = 1e-30;
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 48000, 48000, 10, 3));
    CHECK(os64_media_buffer_source_render_region(&v, 10, 8, 1, 0, &region, NULL) == 1 && v.ended_frame == 11);
    region.duration = 1e100;
    CHECK(os64_media_buffer_source_init(&v, input, 1, 8, 48000, 48000, 10, 3));
    CHECK(os64_media_buffer_source_render_region(&v, 10, 8, 1, 0, &region, NULL) == 1 && v.ended_frame == 15);
}

int main(void)
{
    duration_checks();
    channel_checks();
    float left[] = {2, 4, 6, 8}, right[] = {1, 3, 5, 7};
    const float *pcm[] = {left, right};
    float a[12] = {0}, b[12] = {0};
    float *out[] = {a, b};
    os64_media_buffer_source_t voice;
    CHECK(!os64_media_buffer_source_init(&voice, pcm, 2, 4, NAN, 48000, 3, 0));
    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 24000, 48000, 3, .5));
    CHECK(os64_media_buffer_source_render(&voice, 0, 10, 1, 1200, out) == 1);
    CHECK(voice.ended_frame == 7 && a[2] == 0 && a[3] == 3 && b[3] == 2);
    CHECK(a[5] == 7 && b[5] == 6 && a[6] == 4 && b[6] == 3.5 && a[7] == 0);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 0, 4));
    float *reverse[] = {a, b};
    CHECK(os64_media_buffer_source_render(&voice, 0, 3, -1, 0, reverse) == 0);
    CHECK(a[0] == 0 && a[1] == 8 && a[2] == 6);
    CHECK(os64_media_buffer_source_render(&voice, 3, 20, 0, 0, NULL) == 0);
    CHECK(os64_media_buffer_source_render(&voice, 23, 2, -1, 0, NULL) == 1);
    CHECK(voice.ended_frame == 25);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 50, 0));
    os64_media_buffer_source_stop(&voice, 20);
    os64_media_buffer_source_stop(&voice, 30);
    CHECK(os64_media_buffer_source_render(&voice, 0, 29, 1, 0, NULL) == 0);
    CHECK(os64_media_buffer_source_render(&voice, 29, 1, 1, 0, NULL) == 1 && voice.ended_frame == 30);
    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 50, 0));
    CHECK(os64_media_buffer_source_render(&voice, 1000000000, 128, 1, 0, NULL) == 1 && voice.ended_frame == 54);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 0, 1));
    float *bad[] = {a, NULL};
    CHECK(os64_media_buffer_source_render(&voice, 0, 1, 1, 0, bad) == -1);
    CHECK(os64_media_buffer_source_render(&voice, 0, 1, 1, NAN, out) == -1);
    CHECK(os64_media_buffer_source_render(&voice, UINT64_MAX, 1, 1, 0, NULL) == -1);
    CHECK(os64_media_buffer_source_render(&voice, 0, 1, 1, 0, NULL) == 0);
    CHECK(os64_media_buffer_source_render(&voice, 2, 1, 1, 0, NULL) == -1);
    CHECK(os64_media_buffer_source_render(&voice, 1, 127, 1, 0, NULL) == 1 && voice.ended_frame == 3);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 44100, 48000, 100, 0));
    CHECK(os64_media_buffer_source_render(&voice, 100, 2, .5, 0, NULL) == 0);
    os64_media_buffer_source_stop(&voice, 99);
    CHECK(os64_media_buffer_source_render(&voice, 102, 1, .5, 0, NULL) == 1);
    CHECK(voice.ended_frame == 102 && voice.planes == NULL);

    static float clip[SOURCE_CLIP];
    for (unsigned i = 0; i < SOURCE_CLIP; ++i) clip[i] = (float)((int)(i % 93) - 46) / 64;
    CHECK(source_pairs(clip) == 0);
    puts("PASS: source boundaries, rate changes, 360 paired starts and speaker/discrete mixes for 1-32 channels");
    return 0;
}
