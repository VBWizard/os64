// The same paired-start workload runs on decoded MP3 samples in the guest
// and on a generated signal under the host sanitizers.
#ifndef MEDIATEST_BUFFER_SOURCE_CHECKS_H
#define MEDIATEST_BUFFER_SOURCE_CHECKS_H

#include <os64/media_buffer_source.h>
#include <os64/media_channels.h>
#include <math.h>
#include <stddef.h>

enum { SOURCE_CLIP = 4096, SOURCE_QUANTUM = 128, SOURCE_PAIRS = 180 };

static uint32_t source_rate_change(uint32_t start)
{
    return ((start + SOURCE_QUANTUM * 2 - 1) / SOURCE_QUANTUM) * SOURCE_QUANTUM;
}

// Independent reference in quarter-frames. Each pair starts with speeds
// 0.5 and 2; after a quantum boundary they change to 1.5 and 0.75.
static uint32_t source_quarters(uint32_t start, unsigned side, uint32_t frame)
{
    uint32_t change = source_rate_change(start);
    uint32_t before = (frame < change ? frame : change) - start;
    uint32_t after = frame > change ? frame - change : 0;
    return side ? 8 * before + 3 * after : 2 * before + 6 * after;
}

static int source_pairs(const float *clip)
{
    enum { interval = 1600, slots = 16 };
    struct voice {
        os64_media_buffer_source_t source;
        uint32_t start;
        unsigned side;
        bool active;
    } voices[slots] = {0};
    const float *planes[] = {clip};
    unsigned started = 0, ended = 0;
    for (uint32_t block = 0; block < SOURCE_PAIRS * interval + 2 * SOURCE_CLIP; block += SOURCE_QUANTUM) {
        while (started < 2 * SOURCE_PAIRS && (started / 2) * interval < block + SOURCE_QUANTUM) {
            unsigned slot = 0;
            while (slot < slots && voices[slot].active) ++slot;
            if (slot == slots) return 1;
            struct voice *v = &voices[slot];
            v->start = (started / 2) * interval;
            v->side = started % 2;
            if (!os64_media_buffer_source_init(&v->source, planes, 1, SOURCE_CLIP,
                                               48000, 48000, v->start, 0)) return 2;
            v->active = true;
            ++started;
        }
        float mixed[SOURCE_QUANTUM] = {0};
        float *out[] = {mixed};
        for (unsigned slot = 0; slot < slots; ++slot) {
            struct voice *v = &voices[slot];
            if (!v->active) continue;
            bool changed = block >= source_rate_change(v->start);
            double rate = v->side ? (changed ? .75 : 2) : (changed ? 1.5 : .5);
            int result = os64_media_buffer_source_render(&v->source, block, SOURCE_QUANTUM, rate, 0, out);
            if (result < 0) return 3;
            if (result == 1) {
                uint32_t frame = (uint32_t)v->source.ended_frame;
                if (source_quarters(v->start, v->side, frame) < 4 * SOURCE_CLIP ||
                    source_quarters(v->start, v->side, frame - 1) >= 4 * SOURCE_CLIP) return 4;
                if (os64_media_buffer_source_render(&v->source, block + SOURCE_QUANTUM,
                                                    1, rate, 0, NULL) != 0) return 5;
                v->active = false;
                ++ended;
            }
        }
        float bus[SOURCE_QUANTUM], gain[SOURCE_QUANTUM], left[SOURCE_QUANTUM], right[SOURCE_QUANTUM];
        for (unsigned i = 0; i < SOURCE_QUANTUM; ++i) {
            bus[i] = mixed[i];
            gain[i] = (float)((int)i - SOURCE_QUANTUM / 2) / 32;
            left[i] = .25f;
            right[i] = -.5f;
        }
        float *gain_input[] = {bus};
        const float *mono[] = {bus};
        float *stereo[] = {left, right};
        if (!os64_media_channels_gain(gain_input, 1, SOURCE_QUANTUM, gain, SOURCE_QUANTUM) ||
            !os64_media_channels_add(mono, 1, stereo, 2, SOURCE_QUANTUM, OS64_MEDIA_CHANNELS_SPEAKERS)) return 8;
        for (unsigned i = 0; i < SOURCE_QUANTUM; ++i) {
            uint32_t frame = block + i;
            double expected = 0;
            // At the slowest possible rate the clip spans 2 * SOURCE_CLIP.
            uint32_t oldest = frame > 2 * SOURCE_CLIP ? (frame - 2 * SOURCE_CLIP) / interval : 0;
            for (uint32_t p = oldest; p < SOURCE_PAIRS && p * interval <= frame; ++p) {
                for (unsigned side = 0; side < 2; ++side) {
                    uint32_t q = source_quarters(p * interval, side, frame), index = q / 4;
                    if (index >= SOURCE_CLIP) continue;
                    double a = clip[index], b = index + 1 < SOURCE_CLIP ? clip[index + 1] : 0;
                    expected += ((4 - q % 4) * a + (q % 4) * b) / 4;
                }
            }
            if (!(fabs(mixed[i] - expected) < 2e-5)) return 6;
            expected *= gain[i];
            if (!(fabs(left[i] - (.25 + expected)) < 4e-5 &&
                  fabs(right[i] - (-.5 + expected)) < 4e-5)) return 6;
        }
    }
    return started == 2 * SOURCE_PAIRS && ended == started ? 0 : 7;
}
#endif
