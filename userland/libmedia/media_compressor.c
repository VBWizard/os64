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

void media_compress(MediaCompressor *s, float rate, const float values[5], float *const *planes,
                    unsigned channels)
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
    const float half_pi = 1.5707963267948966f;
    for (unsigned base = 0; base < OS64_GRAPH_FRAMES; base += 32) {
        float goal = (float)asin(s->detector) / half_pi;
        float speed = envelope_rate(s, goal, attack, release);
        for (unsigned i = base; i < base + 32; ++i) {
            // Advance by rendered frames, independent of wall clock gaps.
            if (s->pending) --s->pending;
            if (channels == 1) s->history[1][s->write] = 0;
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
            if (speed < 1) s->envelope += speed * (goal - s->envelope);
            else s->envelope = fmin(1, s->envelope * speed);
            float gain = sin(half_pi * s->envelope);
            float reduction = db(fmax(1e-30, gain));
            if (reduction < s->reduction) s->reduction = reduction;
            else s->reduction += (reduction - s->reduction) * decay;
            unsigned read = (s->write - delay) & 1023;
            for (unsigned c = 0; c < channels; ++c)
                planes[c][i] = s->history[c][read] * (gain * makeup);
            s->write = (s->write + 1) & 1023;
        }
    }
}
