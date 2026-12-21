// Linked peak detector and lookahead gain control. WEB_AUDIO.md records
// the reference implementation and the precision of the signal path.
#include "media_dsp.h"
#include <math.h>

typedef struct {
    float threshold, top, top_db, top_output_db, slope, curvature;
} Transfer;

static float db(float x) { return 20 * (float)log10(x); }
static float linear(float x) { return pow(10, .05f * x); }

static float knee(const Transfer *t, float x)
{
    if (x < t->threshold) return x;
    return t->threshold + (1 - (float)exp(-t->curvature * (x - t->threshold))) / t->curvature;
}

static Transfer transfer(float threshold, float width, float ratio)
{
    Transfer t = {.threshold=linear(threshold), .slope=1 / ratio,
                  .top_db=threshold + width, .curvature=5};
    t.top = linear(t.top_db);
    // Match the dB slope at the upper end of the knee.
    float x = t.top * 1.001, dx = db(x) - t.top_db;
    float lo = .1f, hi = 10000;
    for (unsigned i = 0; i < 15; ++i) {
        float slope = (db(knee(&t, x)) - db(knee(&t, t.top))) / dx;
        if (slope < t.slope) hi = t.curvature;
        else lo = t.curvature;
        t.curvature = sqrt(lo * hi);
    }
    t.top_output_db = db(knee(&t, t.top));
    return t;
}

static float shape(const Transfer *t, float x)
{
    return x < t->top ? knee(t, x) : linear(t->top_output_db + t->slope * (db(x) - t->top_db));
}

static float envelope_rate(MediaCompressor *s, float goal, float attack, float release)
{
    float delta = goal ? db(s->envelope / goal) : 1;
    if (s->envelope >= goal) {
        if (!isfinite(delta)) delta = 1;
        if (s->peak < delta) s->peak = delta;
        return 1 - (float)pow(.25f / fmax(.5, s->peak), 1.f / attack);
    }
    s->peak = -1;
    if (!isfinite(delta)) delta = -1;
    float x = (12 + fmax(-12, fmin(0, delta))) * .25f;
    // Fourth-order fit to the .09, .16, .42 and .98 release zones.
    float x2 = x * x, x3 = x2 * x, x4 = x2 * x2;
    float fraction = .09f + .005988747f*x + .05040951f*x2 + .012655417f*x3 + .0009463206f*x4;
    return release > 0 ? linear(5 / (release * fraction)) : INFINITY;
}

static const float half_pi = 1.5707963267948966f;

static float advance_envelope(MediaCompressor *s, float goal, float speed, float decay)
{
    if (speed < 1) s->envelope += speed * (goal - s->envelope);
    else s->envelope = fmin(1, s->envelope * speed);
    float gain = sin(half_pi * s->envelope);
    float reduction = db(fmax(1e-30, gain));
    if (reduction < s->reduction) s->reduction = reduction;
    else s->reduction += (reduction - s->reduction) * decay;
    return gain;
}

// Delay the channel layout with the signal. Mono remains mono until
// a downstream node applies its own speaker or discrete mixing rule.
static void set_stereo(MediaCompressor *s, unsigned slot, bool stereo)
{
    uint64_t bit = UINT64_C(1) << (slot % 64);
    if (stereo) s->stereo[slot / 64] |= bit;
    else s->stereo[slot / 64] &= ~bit;
}

static unsigned delayed_width(const MediaCompressor *s, unsigned slot)
{
    return 1 + ((s->stereo[slot / 64] >> (slot % 64)) & 1);
}

// Live rendering can sleep once the delay line drains. Advance through
// the missing context frames without producing output or waking the mixer.
// A suspended context has no gap in this clock.
void media_compressor_idle(MediaCompressor *s, double rate, uint64_t from, uint64_t until,
                           const os64_media_param_t *attack, const os64_media_param_t *release)
{
    uint64_t gap = until - from;
    // Write the same silence into the delay line as a continuous render.
    // One ring traversal suffices even after a long idle interval.
    bool stereo = delayed_width(s, (s->write - 1) & 1023) == 2;
    for (unsigned i = 0; i < 1024 && i < gap; ++i) {
        unsigned slot = (s->write + i) & 1023;
        s->history[0][slot] = s->history[1][slot] = 0;
        set_stereo(s, slot, stereo);
    }
    s->write = (s->write + gap) & 1023;
    s->pending = gap >= s->pending ? 0 : s->pending - gap;

    float rise = linear(2 / (.0025f * (float)rate)) - 1;
    float decay = 1 - exp(-1 / (.325 * rate));
    while (from < until) {
        double t = from / rate;
        float a = (float)fmax(.001f, fmin(1, os64_media_param_value(attack, t))) * (float)rate;
        float r = (float)fmax(0, fmin(1, os64_media_param_value(release, t))) * (float)rate;
        unsigned frames = until - from < OS64_GRAPH_FRAMES ? until - from : OS64_GRAPH_FRAMES;
        for (unsigned i = 0; i < frames; i += 32) {
            float detector = s->detector, envelope = s->envelope;
            float goal = (float)asin(detector) / half_pi;
            float speed = envelope_rate(s, goal, a, r);
            unsigned count = frames - i < 32 ? frames - i : 32;
            for (unsigned j = 0; j < count; ++j) {
                s->detector += (1 - s->detector) * rise;
                advance_envelope(s, goal, speed, decay);
            }
            from += count;
            // Once both Float32 recurrences settle, the meter is a
            // one-pole decay toward a constant. Skip even hours in one step.
            if (detector == s->detector && envelope == s->envelope) {
                float target = db(fmax(1e-30, (float)sin(half_pi * envelope)));
                s->reduction = target + (s->reduction - target) * pow(1.0 - decay, until - from);
                return;
            }
        }
    }
}

void media_compress(MediaCompressor *s, float rate, const float values[5], float *const *planes,
                    uint8_t *width, unsigned frames)
{
    if (!s->initialized) {
        s->envelope = 1;
        s->peak = -1;
        s->initialized = true;
    }
    Transfer t = transfer(values[0], values[1], values[2]);
    float makeup = pow(1 / shape(&t, 1), .6f);
    float attack = fmax(.001f, values[3]) * rate, release = values[4] * rate;
    unsigned delay = .006f * rate;
    float decay = 1 - exp(-1 / (.325 * rate));
    for (unsigned base = 0; base < frames; base += 32) {
        float goal = (float)asin(s->detector) / half_pi;
        float speed = envelope_rate(s, goal, attack, release);
        for (unsigned i = base; i < base + 32 && i < frames; ++i) {
            if (s->pending) --s->pending;
            unsigned channels = width[i];
            set_stereo(s, s->write, channels == 2);
            float peak = 0;
            for (unsigned c = 0; c < channels; ++c) {
                float input = planes[c][i];
                s->history[c][s->write] = input;
                if (input != 0) s->pending = delay;
                if (isfinite(input) && fabs(input) > peak) peak = fabs(input);
            }
            float level = peak > .0001f ? shape(&t, peak) / peak : 1;
            if (level <= s->detector) s->detector = level;
            else {
                float rise = linear(fmax(2, -db(level)) / (.0025f * rate)) - 1;
                s->detector = fmin(1, s->detector + (level - s->detector) * rise);
            }
            float gain = advance_envelope(s, goal, speed, decay);
            unsigned read = (s->write - delay) & 1023;
            width[i] = delayed_width(s, read);
            for (unsigned c = 0; c < width[i]; ++c)
                planes[c][i] = s->history[c][read] * (gain * makeup);
            s->write = (s->write + 1) & 1023;
        }
    }
}
