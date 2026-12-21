# CSS transitions in yonder

The design state for CSS Transitions 1 and the parts of CSS Transitions 2
other browsers ship: the five longhands and the shorthand, transitions
started, reversed and cancelled at each style change event, the
transitioned value drawn, laid out and read, the four events with their
handler properties, DOM's legacy `webkit` event types, and `CSSTransition`
in `getAnimations()`.

It builds on PILE3.md §§ Animations (S8a, S8b), WEB_ANIMATIONS.md and
BRIEF_LAYOUT_NEEDS.md N1/N2, and replaces PILE3.md § Transitions, whose
plan for the before-change values cannot work (§ 3 says why). Every value
said here to be Chrome's was captured in the kit's headless Chrome 159 on
a 127.0.0.1 page (§ 11).

## 1. What a page sees when this is built

- `transition-property`, `-duration`, `-timing-function`, `-delay` and
  `-behavior`, the `transition` shorthand, and the `-webkit-` twins of all
  six, parsed, cascaded and computed; `getComputedStyle` writes them as
  Chrome does (§ 9), and `CSS.supports` answers for them.
- A change of a property a transition names, made by a script, a read
  between writes or a resize, moves from the old value to the new one over
  the duration, after the delay, on the easing: drawn, laid out, and
  answered by `getComputedStyle` as a CSS animation's value is.
- `transitionrun`, `transitionstart`, `transitionend`, `transitioncancel`
  (`TransitionEvent`: `propertyName`, `elapsedTime`, `pseudoElement`), sent
  at the frame's update, and their `on...` handler properties on elements,
  documents and windows.
- `webkitAnimationStart`, `webkitAnimationEnd`, `webkitAnimationIteration`
  and `webkitTransitionEnd` heard where nobody listens for the standard
  type at that object, and the four `onwebkit...` handler properties.
- `element.getAnimations()` and `document.getAnimations()` list running
  transitions as `CSSTransition`s, with `transitionProperty`, which a script
  may pause, seek, finish and cancel.

## 2. Where each part lives

| Part | Where | Slice |
|---|---|---|
| The longhands, the shorthand, the `-webkit-` twins, `CSS.supports` | `userland/libgarb/props.c` (grammar, `transition_one`/`transition` beside `animation_one`, the aliases beside `-webkit-animation`'s) | T1 |
| The computed lists on an element's style | `flow_style_t` (`flow.h`), read in `style.c`, deep-copied by `style_copy.inc` like the animation lists | T1 |
| `getComputedStyle` of them | `computed.c` | T1 |
| The start, reverse and cancel rules (§ 5) | `userland/libflow/transition.c`, new: pure over two styles, a list and the old records, so the host tests drive the rules alone | T2 |
| A transition's record and its styles | `motion.c`'s timeline: a record of kind transition (§ 4) | T2 |
| A transition's value | `motion.c`'s mix: each transition is an `FAnimation` of the element's `FMotion`, first in composite order | T2 |
| Which layouts are style change events | yonder: `page_lay_out`'s caller sets `flow_env_t.transitions_from` (§ 6) | T2 |
| A read between writes | `pending.inc` (N2) and `restyle.inc` (N1) (§ 6) | T2 |
| The start time a frame gives | yonder's frame work calls `flow_timeline_ready` before the frame's layout or tick (§ 7) | T2 |
| The events, `TransitionEvent`, the handler properties | `libdom/webanimation.c` (the transitions' seen table, beside the CSS animations'), `libdom/event.c` (the kinds, the handler slots) | T3 |
| The legacy types | `libdom/event.c`'s inner invoke (§ 8) | T3 |
| `CSSTransition` in `getAnimations()` | `libdom/webanimation.c` over the host's records, driven through `flow_timeline_drive` | T4 |

## 3. The before-change style

Transitions 1 § 3 compares, for each property the AFTER-CHANGE
`transition-property` names, the element's before-change value with its
after-change value. PILE3.md § Transitions planned to keep, on the
timeline, each element's before-change values of the properties its
`transition-property` names. That cannot work: the list that decides is
the after-change one, so an element that named no transition before the
change still transitions. Chrome (capture c01): a class that adds
`opacity: 0; transition: opacity 400ms linear` to an element at once fades
it, `transitionrun` and `transitionstart` sent, the value 0.5417 200 ms
later. A timeline holding only named properties would hold nothing for
that element.

Every element's before-change style already exists, for free: **the shown
tree's styles**. A layout is made beside the tree on screen (yonder hands
it in as the tree a restyle comes from), and that tree's `FStyles` map
every styled element to its style as of the last style change event. So:

- The before-change style of an element is the shown tree's style of the
  same node (`f_style_of`), with each property a live transition record
  moves replaced by that record's value at the layout's time (mixed into a
  scratch style in the layout's arena, only for an element that has such a
  record).
- An element the shown tree did not style (new, or inside a `display:
  none` element, whose children the style pass does not walk) has no
  before-change style and starts nothing, and nor does one the shown tree
  styled `display: none` itself: Chrome c07, an element going from
  `display: none` to shown with a changed value, starts nothing. On the
  after-change side the same: an element styled `display: none` runs no
  transitions, as it runs no CSS animations (`animate`).
- A property a live CSS animation or script effect sets, before the change
  or after it, is not compared. The spec gives it the animation's value at
  the current time on both sides, which are equal while the animation goes
  on; the shown tree holds that value at an older time, so comparing it
  would start a transition nobody asked for. Chrome c10: `transition: all`
  beside an animation of `opacity` transitions `color` alone.
- `FStyles.previous`, which style reuse reads, is not this: it is dropped
  on any change of the environment, and the before-change style is wanted
  across a resize. `transitions_from` is its own input (§ 6).

What it costs: an element whose style names no transition with a combined
duration above 0, and has no live record, pays one test of a flag its
style carries (`flow_style_t.transitions`, set when its lists are read)
and nothing else; an element whose style is reused unchanged compares
nothing, since its before and after are the same style. An element that
transitions pays the comparison of the named longhands (every animatable
one for `all`) at each layout that restyles it, and its records' styles
(§ 4).

## 4. A transition's record

A transition is a record on the page's timeline, the record kind CSS
animations have (`FRecord`), so the timeline's rules hold for it: a layout
builds its timeline from the shown one and changes nothing in it, a layout
that fails or a tree the face discards takes its timeline with it, and the
timeline is committed with the tree (`page_show`). The record adds:

- the longhand (`garb_prop_t`) and its name, which `propertyName` and
  `transitionProperty` read;
- its clock: the start time (unresolved while pending, § 7), the delay,
  the duration with the shortening factor applied, the easing, and the
  pause, hold and rate a script's `CSSTransition` drives (T4);
- the reversing shortening factor;
- its styles: references to the start value, the end value and the
  reversing-adjusted start value, each one of the styles of a block
  (`FTransitionStyles`): whole `flow_style_t`s with their lists copied in
  an arena of the block's (`style_copy.inc`), made when a transition
  starts, never changed, and counted, so a timeline built from the shown
  one shares the block instead of copying it. The transitions one style
  change event starts on one element share one block of two styles (the
  before-change style and the after-change style), whatever their number,
  and a reversed one's reversing-adjusted start value is its old record's
  end value, a style of the old record's block, which it holds a count
  of;
- its state: pending, running, finished or cancelled, and for a
  cancelled one the time of the cancel.

A running record is carried into each new timeline while its element is
styled with the property's transition still named; a finished one until
the first layout at or after its end time is shown (that tree's own style
then holds the end value, which is what the next before-change style
reads); a cancelled one until the frame's update after its cancel has run
(`flow_timeline_settle`, § 7), so that a transition started and cancelled
between two frames still sends its events (Chrome c08: run, start and
cancel all sent for one cancelled by the second write).

Memory: a block is two styles of 1448 bytes plus the lists they name, and
an element keeps at most the blocks its live records refer to (two while
a reversed transition runs); nothing on an element without a record.

Allocation: a block when transitions start on an element (an event, not a
frame or a layout); the timeline's records as it allocates CSS animation
records today, one per record per layout, and only while there are
records. A tick allocates nothing. A layout with no transition record and
no element with a transition allocates nothing for transitions. (Q2 asks
whether the per-record allocation the timeline already makes for CSS
animations stands for transitions.)

## 5. The rules at a style change event

At each style change event, for each element the layout restyles and each
longhand `p` its after-change `transition-property` names (the last
matching item wins, a shorthand names its longhands, `all` names every
animatable longhand, an alias names its standard longhand, an unknown name
names nothing), Transitions 1 § 3 in yonder's words (`transition.c`):

1. **Start** when `p` has no running record, the before and after values
   differ and interpolate (`mix_prop` says when a pair is discrete: it
   then reports so instead of flipping), the item's combined duration
   (`max(duration, 0) + delay`) is above 0, and no finished record of `p`
   has the after-change value as its end. The new record: start value the
   before-change value, end value the after-change value,
   reversing-adjusted start value the start value, factor 1, pending
   (§ 7).
2. A finished record whose end value differs from the after-change value
   is dropped.
3. A running record of a property no longer named is **cancelled**
   (Chrome c05).
4. A running record whose end value differs from the after-change value:
   - (4a) **cancelled**, nothing started, when its current value equals
     the after-change value, or the two do not interpolate, or the combined
     duration is 0 or less (Chrome c08: the read made a transition from 1
     to 0, the write back to 1 cancels it at its start value);
   - (4b) else **reversed** when its reversing-adjusted start value equals
     the after-change value: cancelled, and a new record from its current
     value to the after-change value, reversing-adjusted start value its
     end value, factor `clamp(|eased progress(now) x old factor + 1 - old
     factor|, 0, 1)`, duration x factor, a negative delay x factor;
   - (4c) else **retargeted**: cancelled, and a new record from its
     current value with factor 1.
5. A running record whose end value is the after-change value goes on,
   whatever happened to the transition's other longhands: a change of the
   `transition-*` values does not touch a running transition.

Elements that stop running transitions (removed from the document,
styled `display: none`, or inside such an element) cancel their running
records when the layout ends its timeline (`f_timeline_end`, which finds
their records unmet): Chrome c06 and c19 send `transitioncancel`, at the
removed element itself.

### The lifecycle of one transition

States: NONE (no record), PENDING (made, no frame has given it a start
time), DELAY (started, the delay not run), RUNNING (in its active
interval; a reversed transition is a running one whose factor is below 1),
FINISHED (past its end, kept until a layout at its end is shown),
CANCELLED (kept until the next frame's update). Events are listed in the
order sent; "run, start" means both at that frame's update.

| What happens | NONE | PENDING | DELAY | RUNNING | FINISHED | CANCELLED |
|---|---|---|---|---|---|---|
| The value changes to a new value | Rule 1: PENDING; at the next frame run (and start, with no positive delay) | Retargeted (4c): this CANCELLED, a new PENDING; cancel, then run, start | Retargeted: cancel (elapsed 0), then run of the new | Retargeted: cancel (elapsed = active time), then run, start of the new (Chrome c20 sees only the last of two writes in one task) | Rule 2 drops it; rule 1 starts a new: run, start | Rule 1 as from NONE |
| The value changes back to the start value | — | Cancelled (4a: its current value is still its start value): run, start (with no positive delay), cancel; nothing new (Chrome c08) | Cancelled (4a, the same reason): cancel, elapsed 0; nothing new | Reversed (4b): cancel, then run, start of the shortened one; its end's `elapsedTime` is the shortened duration (Chrome c04: 0.1833 for a reverse at 183 ms of 400; c27: reversed twice, factor 0.8335) | Rule 1 starts a new one back | as NONE |
| The property leaves `transition-property` (or `transition: none`) | — | CANCELLED: run, start (with no positive delay), cancel | CANCELLED: cancel | CANCELLED: cancel (Chrome c05) | dropped at the next layout | — |
| The duration becomes 0, value unchanged | — | goes on | goes on | goes on (rule 5) | — | — |
| The duration is 0 and the value changes | nothing starts | cancelled (4a) | cancelled: cancel | cancelled: cancel | dropped | — |
| The value changes between values that do not interpolate | nothing starts, the value jumps (Chrome c12 `float`, c17 `width: auto` to a length) | cancelled (4a) | cancelled: cancel | cancelled: cancel | dropped | — |
| The element leaves the document | — | CANCELLED | CANCELLED: cancel | CANCELLED: cancel, at the removed element (Chrome c19) | dropped | its cancel is still sent |
| `display: none` on it or an ancestor | — | CANCELLED | CANCELLED: cancel | CANCELLED: cancel (Chrome c06) | dropped | sent |
| `display: none` to shown, with a change | nothing starts (Chrome c07) | — | — | — | — | — |
| The document goes away (navigation, a frame's document replaced) | — | the timeline goes with the page: no events | no events | no events | — | unsent events are dropped |
| The window is covered, then shown | — | stays PENDING: no frame, no start | the clock runs on | the clock runs on; the first frame after shows its value now, and its update sends what was crossed, in order (for one finished while covered: start, end) | — | sent at the first frame |
| yonder's animations are turned off (`s_animations`) | layouts run with no timeline: nothing starts, values jump | the page's records stand still until animations are on again | | | | |

yonder keeps no page to bring back: going back loads the document anew,
whose first layout starts nothing. The covered window is the nearest case
yonder has, and its row is above.

## 6. What a style change event is in yonder

**A layout is a style change event when its caller says so**: yonder
passes the tree on screen as `flow_env_t.transitions_from`, and NULL
otherwise. NULL means this layout starts, reverses and cancels nothing,
and carries the running records as they are.

- **Yes**: the layout of a script's changes (`script_rebuild`, at a task's
  end or a read's), a layout after a resize of the window or a frame's box
  (Chrome transitions a value in `vw` on a resize), and the animations'
  own layouts (harmless: nothing the cascade gives changed).
- **No**: a page's first layout; layouts as the page's own sheets arrive
  (the brief's ruling, PILE3.md G4: a sheet that arrives late does not
  fade the page in); a change of zoom, whose layout is in other device
  units than the styles it would compare (Q1 asks what a running
  transition does then); measurements and other layouts of a page not on
  screen.
- **One task's writes are one change**: they reach the layout together
  (Chrome c09: `opacity: 0` then `opacity: 1` with no read between starts
  nothing; c20: `0.5` then `0` fades to 0 from 1).
- **A read between writes is a change** (Chrome c08 for `offsetWidth`,
  c09b for `getComputedStyle`: the first write's transition runs, starts
  and is cancelled by the second). A read that lays out already does it.
  A read N2 answers from the kept tree with only PAINT pending does not
  lay out, so: **while the shown tree has a transition record or an
  element whose style names a transition with a combined duration above 0
  (a flag of the tree), a pending PAINT verdict is answered as RESTYLE**,
  and the read lays out. pending.inc's comment on this becomes the rule it
  describes. (Q5: a flag of the tree, or the pending elements and their
  descendants.)
- **N1 declines** a restyle in place when any element it would restyle
  (an inheriting descendant as much as the written one) has an old or new
  style that names a transition with a combined duration above 0, or a
  transition record: writing the new value into the shown tree would show
  the end value with no transition, and the tree it writes into is the
  next layout's before-change style.

## 7. The clock, the frame, and the numeric contract

- **One clock: the face's**, in ms (`flow_env_t.now_ms`, yonder's
  `animation_time_ms`: the open frame's time, else now), the clock CSS
  animations and `document.timeline` already share. Record times are
  doubles in ms, like the CSS animation records'.
- **A new transition is pending until a frame**: Transitions 2 plays a
  transition's `CSSTransition`, and a play waits for the next frame to
  resolve its start time. Chrome (c01): 200 ms after the change, a 400 ms
  linear fade reads 0.5417, so it started about 17 ms after, at the frame;
  `getAnimations()` at once shows it running with `currentTime` 0 (c16).
  While pending, a record is at local time 0: its start value, or with a
  negative delay its value at `-delay`. At the frame, before the frame's
  layout or tick, yonder calls `flow_timeline_ready(timeline, frame_ms)`,
  which gives every pending record that start time (the shown timeline is
  changed in place, as `flow_timeline_drive` changes it). The value at that
  time is the one already shown, so nothing jumps. A pending record is due
  at once (`flow_motion_due`), so a frame is asked for.
- **Local time** = `(now - start) x rate`; the active interval is
  `[delay, delay + duration x factor)`; the easing is applied to the
  progress in it; before it, the start value (a transition fills
  backwards: Chrome c02 reads 1 during a 300 ms delay); at and after its
  end, the end value. A combined duration of 0 or less starts nothing; a
  duration of 0 with a positive delay jumps at the delay's end (Chrome
  c18: start and end at 207 ms, both with `elapsedTime` 0).
- **A negative delay** starts the transition part way: its run and start
  carry `elapsedTime = min(-delay, duration) / 1000` and its end comes
  `duration + delay` after the start (Chrome c03: 0.2 for -200 ms, the end
  200 ms after). A reversed transition's negative delay is multiplied by
  the factor (rule 4b).
- **The reversing-adjusted start value and the factor** follow rule 4b
  exactly, the progress the old record's eased progress at the style
  change's time (a pending record's progress is 0). Chrome c27 confirms the
  arithmetic twice over: reversed at a quarter of the way (factor 0.25),
  then reversed again a third of the way into that (factor 0.334 x 0.25 +
  0.75 = 0.8335, a 333 ms end).
- **Values** are on S8a's grids: lengths to 1/64 px, colours 8-bit
  premultiplied, opacity to the thousandth, and the input domain clamps of
  PILE3.md (times to +-1e12 ms).
- **`elapsedTime`** is in seconds, the record's times in ms over 1000,
  which with frame times in whole ms gives whole ms (Chrome's carries the
  fractional ms of its own clock, 0.18330699993930755; the times are a
  frame apart, not equal, and the lines compare all but times):

| Event | `elapsedTime` | Scheduled at (the sort's time) |
|---|---|---|
| `transitionrun` | `min(max(-delay, 0), active duration)` | the start time |
| `transitionstart` | the same | the start time + `max(delay, 0)` |
| `transitionend` | the active duration (duration x factor) | its end |
| `transitioncancel` | the active time at the cancel, clamped to the active interval; 0 for one cancelled pending or in its delay | the cancel's time |

- **Which events a step sends** (Transitions 2 § 6.1, the phase table, by
  the phase libdom last saw and the phase now: idle, before, active, after,
  cancelled):

| Last seen | Now | Sent |
|---|---|---|
| idle | before | run |
| idle | active | run, start |
| idle | after | run, start, end |
| before | active | start |
| before | after | start, end |
| active | after | end |
| active | before (a script's negative rate) | end |
| after | active | start |
| after | before | start, end |
| before, active or after | cancelled | cancel |
| idle (never seen) | cancelled | run, then start if it was in its active interval at the cancel, then cancel (Chrome c08) |
- **The order of one frame's events**: by scheduled time, then composite
  order, which puts transitions before CSS animations, transitions in tree
  order of their elements, then the order they were made, then the
  longhand's name by code point. Chrome sends `transitionend`s in that
  order (c13, c14, c14b, c14c) but `transitionrun` and `transitionstart`
  in another (c14c sends the second element's first; c14 `width` before
  `opacity`); Q3 asks which to follow.
- **Events are sent at the frame's update** (`os64_dom_web_animations_update`,
  where the CSS animation events are), never from inside a layout or a
  script's read. After the step yonder calls `flow_timeline_settle`, which
  marks the cancelled and finished records the step has seen as reported;
  the next layout drops them.

## 8. The events, the handlers, the legacy types

- **The host lists transition records to libdom** as it lists CSS
  animations (`os64_dom_css_animations_t`'s `at` gives a record with its
  kind, longhand name, clock, state and cancel time), in composite order.
- **libdom keeps a seen table of transitions only while a page listens**
  for one of the four types or `webkitTransitionEnd`, by a listener or a
  handler property, at any target (`os64_dom_listens` counts both). A
  page that does not listen makes no table, no event and no step work for
  transitions; the host's records are kept and settled all the same.
  Listening that begins seeds the table with the phases records have,
  sending nothing for the past, as the CSS animations' table does.
- **`TransitionEvent`** (constructor with `propertyName`, `elapsedTime`,
  `pseudoElement` and their defaults, Chrome s16), and the handler slots
  `ontransitionrun`, `ontransitionstart`, `ontransitionend`,
  `ontransitioncancel`, `onwebkitanimationstart`, `onwebkitanimationend`,
  `onwebkitanimationiteration`, `onwebkittransitionend` on elements,
  documents and windows (Chrome: all present, and own properties of the
  window). The events bubble from the element to the window (Chrome c25
  hears `window.ontransitionrun`).
- **The legacy types** (DOM § 2.10, inner invoke): a trusted
  `animationstart`, `animationend`, `animationiteration` or `transitionend`
  that finds no listener of its type at an object (a handler property that
  holds a function counts as one) is offered at that object again under
  its legacy name, the event's `type` that name while its listeners run.
  So `onwebkittransitionend` alone hears it (Chrome c24, as a
  `TransitionEvent` of type `webkitTransitionEnd`), and with
  `ontransitionend` set it does not (c23); a `transitionend` listener on
  the document keeps the document's `webkitTransitionEnd` listener from
  hearing it (c15). The legacy names count as listening for the standard
  type's events (`css_listening` and its transition twin ask for them
  too), so a page listening for a legacy name alone gets the events made,
  and no page that listens for neither pays anything.

## 9. Parsing and computing (Chrome's answers)

From capture s01 to s16:

- An element with nothing declared computes `transition` as `all`, the
  longhands `all`, `0s`, `ease`, `0s`, `normal`.
- The shorthand writes an item as its property, then the duration, the
  easing and the delay, each left out when it is the initial value, the
  property `all` left out when anything else is written (`all 3s` is
  `3s`; `all 0s` is `all`), `allow-discrete` last when set:
  `opacity 1s, transform 2s ease-in 0.5s`, `opacity 1s allow-discrete`.
- The longhands keep their own list lengths in `getComputedStyle`
  (`transition-duration: 1s, 2s` beside three properties stays `1s, 2s`);
  the shorthand repeats them to the length of `transition-property`
  (`opacity 1s, color 2s, width 1s`); the style declaration's shorthand of
  such longhands is empty.
- Times in seconds (`500ms` computes `0.5s`); a written order of
  `500ms 1s ease opacity` computes `opacity 0.5s 1s`.
- `none` is the whole value or nothing (`none, opacity 1s` is invalid;
  `CSS.supports('transition-property', 'none, opacity')` is false).
- An unknown name and `-webkit-transform` are kept as written; shorthand
  names stay shorthand names (`border 1s, margin 2s`).
- A negative time where the duration would be is taken as the delay:
  `opacity -1s` computes duration `0s`, delay `-1s` (Q4).
- `-webkit-transition` is the same property as `transition`;
  `CSS.supports('transition-behavior', 'allow-discrete')` is true.

## 10. Cost when nothing transitions

What it is, by construction:

- Parsing: the five longhands' lists on a style that declares none are
  empty (no allocation); `flow_style_t` gains a list pointer, a count and
  the `transitions` flag.
- The style pass: one flag test per restyled element; no lookup in the
  shown tree, no scratch style, no comparison.
- The timeline: no record, no block; a timeline with no transition record
  skips the per-element lookup entirely (a count of the timeline's).
- N2 and N1: one flag of the tree, one test per element N1 restyles.
- libdom: no table, no event, nothing in the step.
- Per frame: nothing.

What gets measured, in T1 and again in T2, written in this file's As
built: the host driver's style pass and whole layout of the tree's
largest pages (`tools/pages/`), median of 20, before and after the slice,
fenced and niced, beside the same for a page whose every element has
`transition: all 0.2s` and no change (the worst case for parsing and the
flag, still no comparison), and one that changes a class on 1000 such
elements (the comparison's cost).

## 11. The capture

`~/os64-opus-kit/transitions/captures/t1.html`, served from 127.0.0.1 by a
scratch server and loaded in the kit's Chrome 159 (headless, its README's
flags, real time), wrote `t1-chrome159.json` beside it: 30 cases each
watched for 2.5 s with listeners for the four types, and 16 computed-style
facts. The cases this file cites by number (c01 to c27, s01 to s16) are
that file's. What it settled is cited where it is used; what it did not
cover (a transition on a pseudo-element, `@starting-style`, a zoom) is in
§ 12 or Q1.

## 12. Booked, and what a page sees

| Booked | What a page sees |
|---|---|
| Transitions of `::before` and `::after` (DEBTS.md's pseudo-element row) | Their values change at once and no event is sent |
| `transition-behavior: allow-discrete` and `@starting-style` | The value is parsed and computed; a discrete property, and an element's first style, change at once |
| A late sheet's changes (G4) | Values a sheet arriving after the first layout changes jump |
| A property whose CSS animation ends at the same change that names its transition | It jumps from the value underneath, where Chrome starts from the animation's value at that moment (§ 3) |
| Two cancelled transitions of one property between two frames | Only the later one's run, start and cancel are sent (a record per element and longhand waits for the frame) |
| yonder's animations turned off | Values change at once and no event is sent; other browsers run transitions whatever the user's motion preference |
| A transition through `auto` (`interpolate-size`) | Discrete: nothing starts (Chrome does the same without `interpolate-size`) |
| `transition-*` on the SVG documents yonder shows as pages | As the HTML page's, untested |

DEBTS.md's row "There are no CSS transitions" goes in the slice that makes
it false (T2 for the running half, T3 for the events), with these rows
written in its place.

## 13. The slices

Each slice is buildable, testable and reviewable alone; each ends with
its host tests and its mutants written (run on Fable's word only).

- **T1. Parse and compute.** libgarb's five longhands, the shorthand, the
  `-webkit-` twins and `CSS.supports`; the lists on `flow_style_t`;
  `computed.c`; DEBTS.md row 613's shorthand for `transition`. Proof: the
  garb host suite, libflow `--computed` cases from § 9, and motion.html's
  `computed transition`, `CSS.supports` and `style.WebkitTransition` lines
  agreeing with Chrome. Nothing moves yet.
- **T2. Transitions run.** `transition.c`'s rules, the records and blocks
  on the timeline, transitions in `FMotion` (values drawn, laid out, ticked
  in place when the tick set allows, answered by `getComputedStyle`),
  `transitions_from` and yonder's choice of style change events, pending
  starts and `flow_timeline_ready`, N2's RESTYLE and N1's decline. Proof:
  host tests of every row of § 5's table as a sequence of layouts at given
  times (`tools/test_libflow_transitions.inc`); `tools/pages/transitions.html`
  with a reversal, a read between writes, a cancel, two longhands of two
  durations, a delay, `transition: none` and `all`, judged by eye in QEMU;
  motion.html's `opacity on the way` line.
- **T3. Events, handlers, legacy types.** The host's transition records
  to libdom, the seen table, the phase table, the sort, `TransitionEvent`,
  the handler slots, the legacy types and their four handlers (which
  serve CSS animations as much as transitions). Proof: libdom host tests
  (`test_dom_webanimation.inc`'s shape) of the phase table and the order;
  motion.html's transition and animation event lines; WPT
  `css/css-transitions` added to `tools/wpt_fetch.sh` with its expectations
  written.
- **T4. `CSSTransition` in `getAnimations()`.** The records as
  `CSSTransition`s in composite order, `transitionProperty`, and a script's
  pause, seek, finish and cancel through `flow_timeline_drive` (a cancelled
  one stays cancelled through later layouts, and sends `transitioncancel`).
  Proof: libdom host tests; WPT `getAnimations.html` un-excluded in
  `tools/wpt/expected/web-animations.txt` (its "Triggers a style change
  event" test waits for a `transitionrun`, which T3 sends).

## 14. Questions for the architect

- **Q1. A zoom change during a transition.** The records' styles are in
  the old zoom's device units. Lean: the zoom's layout finishes every
  running transition at once (its end value, `transitionend` with the full
  duration), so a page waiting for the end goes on; the alternative,
  cancelling, leaves such a page waiting forever.
- **Q2. Allocation per layout.** The timeline allocates each CSS animation
  record anew at each layout; transitions as records do the same, only
  while they exist. Lean: keep the timeline's way for this arc (a page
  with no transition allocates nothing for them), and book one array per
  timeline for both kinds if a measurement shows the cost.
- **Q3. The order of one frame's run and start events.** Lean: Transitions
  2 § 6.1's composite order for all four types, as Chrome's
  `transitionend`s already have it; WPT's event-order tests are written to
  the spec.
- **Q4. `transition: opacity -1s`.** Lean: Chrome's reading (the negative
  time is the delay), as the computed lines are Chrome's.
- **Q5. N2's test.** Lean: a flag of the tree (any transition anywhere
  turns a PAINT read into a restyle); the precise test (the pending
  elements and their descendants) waits for a measurement that asks for it.
- **Q6. Which layouts compare.** Lean: the caller says, as § 6 lists; the
  layout-reason tags (`lt_why`) are a record, not a switch, and stay one.
- **Q7. Animated properties.** Lean: not compared on either side (§ 3),
  the ending-animation edge booked.
- **Q8. `CSSTransition`.** Lean: built, as T4: it is the records libdom
  already reads plus a brand, and `getAnimations.html` needs a
  `transitionrun` anyway.
