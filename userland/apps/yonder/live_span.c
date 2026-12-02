// live_span.c: a live seek bar's shown span (live_span.h has the rules).

#include "live_span.h"

#include <math.h>

void yonder_live_span_reset(yonder_live_span_t *l)
{
    l->from.known = l->to.known = false;
}

void yonder_live_span_jumped(yonder_live_span_t *l, double by)
{
    if (!isfinite(by))
        return;
    l->from.at += by;
    l->to.at += by;
}

// One end: rules 1 to 4.
static double end_follow(yonder_live_end_t *e, double real, double position)
{
    if (!e->known || real < e->real) {
        e->known = true;
        e->real = e->shown = real;
        e->step = 0;
        e->at = position;
        return real;
    }
    if (real > e->real) {
        double s = real - e->real;
        e->step = s < YONDER_LIVE_STEP_CAP ? s : YONDER_LIVE_STEP_CAP;
        e->at = position;
        e->real = real;
    }
    double played = position - e->at;
    if (!(played > 0))
        played = 0;
    double shown = real + (played < e->step ? played : e->step);
    if (shown < e->shown)
        shown = e->shown;
    e->shown = shown;
    return shown;
}

void yonder_live_span_map(double real_from, double real_to, double shown_from, double shown_to, double *from,
                          double *to)
{
    if (!(real_to > real_from))
        return;
    double scale = (shown_to - shown_from) / (real_to - real_from);
    double f = shown_from + (*from - real_from) * scale, t = shown_from + (*to - real_from) * scale;
    *from = f < shown_from ? shown_from : f > shown_to ? shown_to : f;
    *to = t < shown_from ? shown_from : t > shown_to ? shown_to : t;
}

void yonder_live_span_follow(yonder_live_span_t *l, double real_from, double real_to, double position, double *from,
                             double *to)
{
    *from = end_follow(&l->from, real_from, position);
    *to = end_follow(&l->to, real_to, position);
    if (*from >= *to)
        *from = real_from;
}
