#ifndef YONDER_LIVE_SPAN_H
#define YONDER_LIVE_SPAN_H

// live_span.h: the span a live stream's seek bar is drawn against (MSE_DOM.md
// § 1, the controls' row). A page moves a live stream's seekable range a
// segment at a time, so a bar drawn straight over the real range has its
// thumb creep along and snap back at every step. The SHOWN span moves each
// end at the pace of play between the page's steps instead, so a page that
// steps S seconds every S seconds of play holds the thumb still. The real
// span (os64_dom_media_view_t's bar_from and bar_to) stays what a seek is
// held to. Pure, so tools/test_live_span_host.sh drives it and
// tools/test_live_span_mutants.py breaks each rule.
//
// THE RULES, for each end on its own:
//   1. When the real end moves FORWARD by S (at most YONDER_LIVE_STEP_CAP),
//      the play position then is kept with S. Shown = real + the play
//      since, up to S.
//   2. Play is measured by the play position, so the shown end stands still
//      while the media is paused, and moves at the media's own rate. A seek
//      the controls ask is no play: yonder_live_span_jumped moves each
//      end's start of play with it.
//   3. A shown end never steps back while its real end moves only forward:
//      it is the larger of rule 1's and what it showed last (an early step,
//      a seek back the page made, a paused page's steps behind it).
//   4. A real end that moves BACK starts that end over: shown = real until
//      its next forward move. So is a first sight: shown = real.
//   5. The shown span is never empty or inverted: a start that reaches the
//      end is put back at the real start.
//   6. What is buffered is drawn by mapping the real span linearly onto the
//      shown one: the real ends land on the bar's ends, so a buffered range
//      reaching the real end is drawn reaching the bar's end between the
//      page's steps as at them, and a range keeps its order whatever each
//      end's lead (a page that removes at the start of its window before it
//      appends at the end leads the two ends by different amounts). When
//      the two leads match the map is a carry of that lead. A time outside
//      the real span maps outside the shown one and is held to it. The
//      position is drawn at its true time (that is what holds the thumb
//      still), and a seek is held to the real span. The player does not map
//      while a seek drag holds the span still (the real span may step past
//      it): then what is buffered is drawn at its real times.

#include <stdbool.h>

#define YONDER_LIVE_STEP_CAP 10.0   // seconds: a larger forward move is walked this far, then waits

typedef struct {
    bool known;         // the end has been seen
    double real;        // the real end last seen
    double shown;       // what was shown last
    double step;        // the last forward move, capped (0 before any)
    double at;          // the play position when it came
} yonder_live_end_t;

typedef struct {
    yonder_live_end_t from, to;
} yonder_live_span_t;

// Forget both ends (a finite duration, a new media, no span).
void yonder_live_span_reset(yonder_live_span_t *l);

// The play position moved by `by` seconds without play (a seek the
// controls asked): each end's walk keeps the play it had.
void yonder_live_span_jumped(yonder_live_span_t *l, double by);

// Rule 6: the range [*from, *to] (what is buffered, in seconds) mapped from
// the real span onto the shown span, in place. A real span that is not
// non-empty leaves the range as it is.
void yonder_live_span_map(double real_from, double real_to, double shown_from, double shown_to, double *from,
                          double *to);

// The real span [real_from, real_to] (non-empty, finite) at play position
// `position` (seconds; not finite counts as no play) folded into the shown
// span, written to *from and *to.
void yonder_live_span_follow(yonder_live_span_t *l, double real_from, double real_to, double position, double *from,
                             double *to);

#endif
