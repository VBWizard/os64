#include "media_dsp.h"
#include <math.h>

typedef os64_media_event_t Event;
typedef os64_media_segment_t Segment;
typedef os64_media_param_t Param;

static bool ramp(const Event *e)
{
    return e->kind == OS64_PARAM_LINEAR || e->kind == OS64_PARAM_EXPONENTIAL;
}

// Find the first event strictly after t. The last event on a tie controls
// the following interval, the first may terminate an incoming ramp.
static uint32_t after(const Param *p, double t)
{
    uint32_t lo = 0, hi = p->count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (p->segments[mid].event.time <= t) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static float intrinsic(const Segment *s, double t)
{
    const Event *e = &s->event;
    if (e->kind == OS64_PARAM_TARGET && e->duration > 0)
        return e->value + ((double)s->initial - e->value) * exp((e->time - t) / e->duration);
    if (e->kind != OS64_PARAM_CURVE) return e->value;

    // Hold shortens the visible interval, preserving the original scale.
    if (t > s->end) t = s->end;
    double x = ((t - e->time) / e->duration) * (e->points - 1);
    if (x >= e->points - 1) return e->curve[e->points - 1];
    uint32_t i = (uint32_t)x;
    return e->curve[i] + (x - i) * ((double)e->curve[i + 1] - e->curve[i]);
}

static float evaluate(const Param *p, uint32_t next, double t)
{
    if (!next) return p->initial;
    const Segment *prev = p->segments + next - 1;
    if (next == p->count) return intrinsic(prev, t);
    const Segment *s = p->segments + next;
    const Event *e = &s->event;
    if (!ramp(e) || t < s->ramp_start) return intrinsic(prev, t);
    double start = s->initial, end = e->value;
    double fraction = (t - s->ramp_start) / (e->time - s->ramp_start);
    if (e->kind == OS64_PARAM_LINEAR) {
        // A control signal and the same ramp applied directly to a
        // parameter must round alike at quantum boundaries.
        float delta = e->value - s->initial;
        if (isfinite(delta)) return s->initial + (float)fraction * delta;
        return start + fraction * (end - start);
    }
    if (start * end <= 0) return start;
    return start * pow(end / start, fraction);
}

// Exclusive end of a held value. A ramp can begin before its event
// timestamp, and a target or curve can keep changing after its own.
double media_param_constant_until(const Param *p, double time)
{
    uint32_t next = after(p, time);
    if (next) {
        const Segment *s = &p->segments[next - 1];
        if (s->end > time) return time;
        if (s->event.kind == OS64_PARAM_TARGET && intrinsic(s, time) != s->event.value)
            return time;
    }
    if (next == p->count) return INFINITY;
    const Segment *s = &p->segments[next];
    return ramp(&s->event) ? s->ramp_start : s->event.time;
}

float os64_media_param_value(const Param *p, double t)
{
    return evaluate(p, after(p, t), t);
}

void os64_media_param_render(const Param *p, uint64_t first, uint32_t frames,
                             double rate, float *out)
{
    uint32_t next = after(p, first / rate);
    for (uint32_t i = 0; i < frames; ++i) {
        double t = (first + (double)i) / rate;
        while (next < p->count && p->segments[next].event.time <= t) ++next;
        out[i] = evaluate(p, next, t);
    }
}

// Inserting before a chain of targets changes their starting values.
// Cache those anchors on the control side to avoid a backward walk per sample.
static void refresh(Param *p, uint32_t from)
{
    for (uint32_t i = from; i < p->count; ++i) {
        Segment *s = &p->segments[i];
        if (!i) {
            s->initial = p->initial;
            s->ramp_start = 0;
            continue;
        }
        const Segment *prev = s - 1;
        double start = prev->end;
        if (prev->event.kind == OS64_PARAM_TARGET && s->scheduled > start)
            start = s->scheduled;
        s->ramp_start = start;
        s->initial = intrinsic(prev, ramp(&s->event) ? start : s->event.time);
    }
}

static os64_media_param_result_t cancel(Param *p, double t, bool hold)
{
    uint32_t n = after(p, t);
    Segment *list = p->segments;
    if (!hold) {
        // cancelScheduledValues includes both endpoints of a value curve.
        while (n && list[n - 1].end >= t) --n;
        p->count = n;
        return OS64_PARAM_OK;
    }
    if (n && list[n - 1].event.kind == OS64_PARAM_CURVE && list[n - 1].event.time == t) {
        p->count = n - 1;
        return OS64_PARAM_OK;
    }
    float value = evaluate(p, n, t);
    if (n && list[n - 1].end > t) {
        list[n - 1].end = t;
    } else if (n && n < p->count && ramp(&list[n].event) && list[n].ramp_start < t) {
        list[n].event.time = list[n].end = t;
        list[n++].event.value = value;
    } else if (n && list[n - 1].event.kind == OS64_PARAM_TARGET) {
        if (n == p->capacity) return OS64_PARAM_FULL;
        list[n++] = (Segment){.event={.kind=OS64_PARAM_SET, .time=t, .value=value}, .end=t};
    }
    p->count = n;
    return OS64_PARAM_OK;
}

os64_media_param_result_t os64_media_param_schedule(Param *p, Event e, double now)
{
    if (!p || p->count > p->capacity || (p->capacity && !p->segments) ||
        !isfinite(now) || now < 0 || !isfinite(e.time) || e.time < 0 ||
        !isfinite(e.value) || !isfinite(e.duration) || e.duration < 0 ||
        (unsigned)e.kind > OS64_PARAM_HOLD ||
        (e.kind == OS64_PARAM_EXPONENTIAL && e.value == 0)) return OS64_PARAM_INVALID;
    if (e.time < now) e.time = now;
    if (e.kind == OS64_PARAM_CANCEL || e.kind == OS64_PARAM_HOLD)
        return cancel(p, e.time, e.kind == OS64_PARAM_HOLD);

    uint32_t i = after(p, e.time);
    Segment *list = p->segments;
    if (i && list[i - 1].end > e.time) return OS64_PARAM_OVERLAP;
    double end = e.time;
    if (e.kind == OS64_PARAM_CURVE) {
        end += e.duration;
        if (!e.curve || e.points < 2 || e.duration <= 0 || !isfinite(end) || end == e.time)
            return OS64_PARAM_INVALID;
        if (i < p->count && list[i].event.time < end) return OS64_PARAM_OVERLAP;
        for (uint32_t j = 0; j < e.points; ++j)
            if (!isfinite(e.curve[j])) return OS64_PARAM_INVALID;
    }
    bool anchor = !i && ramp(&e);
    uint32_t add = anchor ? 2 : 1;
    if (add > p->capacity - p->count) return OS64_PARAM_FULL;
    for (uint32_t j = p->count; j > i; --j) list[j + add - 1] = list[j - 1];
    if (anchor)
        list[i++] = (Segment){.event={.kind=OS64_PARAM_SET, .time=now, .value=p->initial}, .end=now};
    list[i] = (Segment){.event=e, .end=end, .scheduled=now};
    p->count += add;
    refresh(p, i);
    return OS64_PARAM_OK;
}
