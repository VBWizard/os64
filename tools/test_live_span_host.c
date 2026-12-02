// A live seek bar's shown span (userland/apps/yonder/live_span.c) on the
// host, one case per rule of live_span.h. tools/test_live_span_host.sh.

#include <math.h>
#include <stdio.h>

#include "../userland/apps/yonder/live_span.h"

static unsigned checks, failures;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

#define TRACK 600.0   // a bar's track in pixels: "to a pixel" is 1/600 of the span

// A page that keeps an 8 s window and moves both ends 2 s every 2 s of
// play, the position 4 s past the window's start: the P5's mse-live.html.
static void p5_sequence(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    double first = NAN, worst = 0;
    int steps_back = 0;
    double last_from = -INFINITY, last_to = -INFINITY;
    for (int i = 0; i <= 300; i++) {
        double t = i * 0.1;
        double real_to = 10.03 + 2 * floor(t / 2 + 1e-9);
        double real_from = real_to - 8;
        double position = t + 6.03;
        double from, to;
        yonder_live_span_follow(&l, real_from, real_to, position, &from, &to);
        if (from < last_from || to < last_to)
            steps_back++;
        last_from = from;
        last_to = to;
        if (t < 2)
            continue;           // before the first step the span is the real one (rule 4)
        double f = (position - from) / (to - from);
        if (isnan(first))
            first = f;
        if (fabs(f - first) > worst)
            worst = fabs(f - first);
    }
    check(worst * TRACK < 1, "the P5's steps: the thumb holds still to a pixel across twenty-eight seconds");
    check(steps_back == 0, "the P5's steps: neither shown end ever steps back");
    check(fabs(first - 0.5) < 0.01, "the P5's steps: the thumb stands where play stands in the window");
}

// The window's end alone: real ends given, the position given.
static double to_after(yonder_live_span_t *l, double real_to, double position)
{
    double from, to;
    yonder_live_span_follow(l, real_to - 8, real_to, position, &from, &to);
    return to;
}

static void late_and_early(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    (void)to_after(&l, 10, 0);
    (void)to_after(&l, 12, 0);                     // a step of 2 at position 0
    check(to_after(&l, 12, 1.5) == 13.5, "rule 1: the end walks with play, up to its step");
    check(to_after(&l, 12, 3) == 14, "a late step: the end waits at its step");
    check(to_after(&l, 14, 3) == 14, "a late step: when it comes the end moves on, never back");
    check(to_after(&l, 14, 4) == 15, "a late step: and walks again from there");
    // An early step: only 0.5 s of play since the last one.
    (void)to_after(&l, 16, 5);
    check(to_after(&l, 16, 5.5) == 16.5, "the walk after a step");
    check(to_after(&l, 18, 5.5) == 18, "an early step of 2: the end moves forward only");
    // An early step smaller than the play since: rule 3 holds it.
    check(to_after(&l, 18, 7) == 19.5, "the walk again");
    check(to_after(&l, 18.5, 7) == 19.5, "rule 3: a step smaller than the play since never pulls the end back");
    check(to_after(&l, 18.5, 7.5) == 19.5, "rule 3: and the end holds until the new walk passes it");
    check(to_after(&l, 18.5, 8) == 19.5, "rule 1 within rule 3: the small step's walk stops at its own size, below");
    check(to_after(&l, 20.5, 8) == 20.5, "rule 3: the next step past it carries the end on");
}

static void paused(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    (void)to_after(&l, 10, 0);
    (void)to_after(&l, 12, 0);
    double held = to_after(&l, 12, 1.5);           // paused here
    check(held == 13.5, "paused: the end where play left it");
    check(to_after(&l, 12, 1.5) == held, "paused: it stands still");
    check(to_after(&l, 13, 1.5) == held, "paused: a step that does not pass it leaves it");
    check(to_after(&l, 13, 1.5) == held, "paused: and it does not walk while paused");
    check(to_after(&l, 15, 1.5) == 15, "paused: a step past it carries it to the real end");
    check(to_after(&l, 17, 1.5) == 17, "paused: and the next one too, no further");
    check(to_after(&l, 17, 1.5) == 17, "paused: three steps on, it still stands at the real end");
}

static void moved_back(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    (void)to_after(&l, 10, 0);
    (void)to_after(&l, 12, 0);
    (void)to_after(&l, 12, 1);
    check(to_after(&l, 9, 1) == 9, "rule 4: a real end that moves back is shown at once");
    check(to_after(&l, 9, 3) == 9, "rule 4: and not walked before its next forward move");
    check(to_after(&l, 11, 3) == 11 && to_after(&l, 11, 4) == 12, "rule 4: the next forward move walks again");
}

static void huge_step(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    (void)to_after(&l, 10, 0);
    (void)to_after(&l, 40, 0);
    check(to_after(&l, 40, 5) == 45, "the cap: a large step is walked as far as play goes");
    check(to_after(&l, 40, 20) == 40 + YONDER_LIVE_STEP_CAP, "the cap: never further than the cap");
    (void)to_after(&l, 42, 20);
    check(to_after(&l, 42, 20.5) == 50, "rule 3: a step that lands below the walk so far leaves the end held");
    yonder_live_span_reset(&l);
    (void)to_after(&l, 10, 0);
    (void)to_after(&l, 12, 0);
    check(to_after(&l, 12, 0.5) == 12.5, "part way along a walk");
    check(to_after(&l, 12, NAN) == 12.5, "a position that is not a number mid-walk walks no further");
    check(to_after(&l, 12, -3) == 12.5, "a seek back mid-walk leaves the end where it stood");
    /* A seek the controls asked is no play. */
    yonder_live_span_reset(&l);
    (void)to_after(&l, 10, 0);
    (void)to_after(&l, 12, 0);
    check(to_after(&l, 12, 0.5) == 12.5, "the walk before a seek");
    yonder_live_span_jumped(&l, 3);
    check(to_after(&l, 12, 3.5) == 12.5, "rule 2: a seek forward the controls asked does not walk the end");
    check(to_after(&l, 12, 4) == 13, "rule 2: play after it walks on from where it stood");
    yonder_live_span_jumped(&l, NAN);
    check(to_after(&l, 12, 4) == 13, "a jump that is not a number changes nothing");
}

static void first_sight_and_reset(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    double from, to;
    yonder_live_span_follow(&l, 2, 10, 5, &from, &to);
    check(from == 2 && to == 10, "rule 4: a first sight is the real span");
    yonder_live_span_follow(&l, 2, 10, 9, &from, &to);
    check(from == 2 && to == 10, "rule 4: and stays it before any forward move, whatever plays");
    yonder_live_span_follow(&l, 4, 12, 9, &from, &to);
    yonder_live_span_follow(&l, 4, 12, 10, &from, &to);
    check(from == 5 && to == 13, "both ends walk");
    yonder_live_span_reset(&l);
    yonder_live_span_follow(&l, 4, 12, 30, &from, &to);
    check(from == 4 && to == 12, "a reset forgets every step");
    yonder_live_span_follow(&l, 4, 12, NAN, &from, &to);
    check(from == 4 && to == 12, "a position that is not a number is no play");
}

static void never_empty(void)
{
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    double from, to;
    yonder_live_span_follow(&l, 4, 12, 0, &from, &to);
    yonder_live_span_follow(&l, 11, 12, 0, &from, &to);   // the start steps 7, the end not at all
    yonder_live_span_follow(&l, 11, 12, 5, &from, &to);
    check(from < to, "rule 5: a start walked to the end leaves the span non-empty");
    check(from == 11, "rule 5: and is put back at the real start");
}

/* Rule 6: what is buffered, the real span mapped onto the shown one. */
static void mapped(void)
{
    /* The P5's steps, everything in the window buffered: the buffered range
     * is drawn over the whole bar, between steps as at them. */
    yonder_live_span_t l;
    yonder_live_span_reset(&l);
    double worst_end = 0, worst_start = 0;
    for (int i = 0; i <= 300; i++) {
        double t = i * 0.1;
        double real_to = 10.03 + 2 * floor(t / 2 + 1e-9), real_from = real_to - 8;
        double from, to;
        yonder_live_span_follow(&l, real_from, real_to, t + 6.03, &from, &to);
        double af = real_from, at = real_to;
        yonder_live_span_map(real_from, real_to, from, to, &af, &at);
        double end_gap = (to - at) / (to - from), start_gap = (af - from) / (to - from);
        if (end_gap > worst_end)
            worst_end = end_gap;
        if (start_gap > worst_start)
            worst_start = start_gap;
    }
    check(worst_end * TRACK < 1, "rule 6: a buffered range reaching the real end is drawn reaching the bar's end, always");
    check(worst_start * TRACK < 1, "rule 6: and one reaching the real start is drawn from the bar's start");
    /* Leads that differ: the real span is mapped linearly onto the shown
     * one, its ends onto the bar's ends. */
    double af = 4, at = 9;
    yonder_live_span_map(2, 12, 2.5, 13.25, &af, &at);
    check(fabs(af - 4.65) < 1e-9 && fabs(at - 10.025) < 1e-9, "rule 6: leads that differ map the real span linearly");
    af = 2;
    at = 12;
    yonder_live_span_map(2, 12, 2.5, 13.25, &af, &at);
    check(af == 2.5 && at == 13.25, "rule 6: the real ends land on the bar's ends");
    af = 4;
    at = 9;
    yonder_live_span_map(2, 12, 3, 13, &af, &at);
    check(af == 5 && at == 10, "rule 6: with the two leads equal the map is a carry of that lead");
    /* A page that moves one end only: the start's lead is none. */
    yonder_live_span_reset(&l);
    double from, to;
    yonder_live_span_follow(&l, 0, 10, 4, &from, &to);
    yonder_live_span_follow(&l, 0, 12, 4, &from, &to);
    yonder_live_span_follow(&l, 0, 12, 5, &from, &to);
    af = 0;
    at = 12;
    yonder_live_span_map(0, 12, from, to, &af, &at);
    check(from == 0 && to == 13 && af == 0 && at == 13,
          "rule 6: one end moving, the buffered start stays where it is and its end follows the bar's");
    /* Held inside the shown span. */
    af = -5;
    at = 40;
    yonder_live_span_map(2, 12, 3, 13, &af, &at);
    check(af == 3 && at == 13, "rule 6: a range past the span is held inside it");
    af = 1;
    at = 1.5;
    yonder_live_span_map(2, 12, 3, 13, &af, &at);
    check(af == 3 && at == 3, "rule 6: a range wholly before the span is drawn as none");
    /* The start leading by more than the end: a short range near the end
     * stays drawn, in order, inside the bar. */
    af = 11;
    at = 11.8;
    yonder_live_span_map(4, 12, 5.5, 12.5, &af, &at);
    check(af < at && af >= 5.5 && at <= 12.5 && fabs(af - 11.625) < 1e-9 && fabs(at - 12.325) < 1e-9,
          "rule 6: a short range near the edge stays drawn, in order, inside the bar, whatever each end's lead");
    af = 4;
    at = 9;
    yonder_live_span_map(4, 4, 5, 13, &af, &at);
    check(af == 4 && at == 9, "rule 6: an empty real span leaves the range as it is");
}

int main(void)
{
    p5_sequence();
    late_and_early();
    paused();
    moved_back();
    huge_step();
    first_sight_and_reset();
    never_empty();
    mapped();
    printf("live span: %u checks, %u failed\n", checks, failures);
    return failures ? 1 : 0;
}
