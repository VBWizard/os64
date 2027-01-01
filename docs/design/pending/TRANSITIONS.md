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
a 127.0.0.1 page (§ 11). The architect's review and rulings are in § 14.

## 1. What a page sees when this is built

- `transition-property`, `-duration`, `-timing-function`, `-delay` and
  `-behavior`, the `transition` shorthand, and the `-webkit-` twins of all
  but `-behavior` (which came after the prefix: Chrome reads no
  `-webkit-transition-behavior`), parsed, cascaded and computed;
  `getComputedStyle` writes them as Chrome does (§ 9), and `CSS.supports`
  answers for them.
- A change of a property a transition names, made by a script, a read
  between writes or a resize, moves from the old value to the new one over
  the duration, after the delay, on the easing: drawn, laid out, and
  answered by `getComputedStyle` as a CSS animation's value is.
- `transitionrun`, `transitionstart`, `transitionend`, `transitioncancel`
  (`TransitionEvent`: `propertyName`, `elapsedTime`, `pseudoElement`), sent
  at the frame's update, and their `on...` handler properties on elements,
  documents and windows.
- All of it inside a frame's document too, on the frame's own timeline,
  drawn in the frame's box, its events in the frame's own window (§ 6).
- With yonder's animations turned off, a transition is born finished: the
  value is the end value at once, and its run, start and end are still
  sent (§ 6), so a page that waits for `transitionend` goes on.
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
| Which layouts are style change events, animations on or off | yonder: `page_lay_out`'s caller sets `flow_env_t.transitions_from` and `flow_env_t.animations_off` (§ 6) | T2 |
| A read between writes | `pending.inc` (N2) and `restyle.inc` (N1) (§ 6) | T2 |
| The start time a frame gives | yonder's frame work calls `flow_timeline_ready` before the frame's layout or tick (§ 7) | T2 |
| Finishing at once (born finished, a zoom, a half the cost rule has stopped) | `motion.c` (`f_timeline_transitions_put`, `tr_finish`), one rule for all (§ 6); yonder's `motion_stopped` and `motion_finish_due` say when for the last (§ 10) | T2 |
| The reading's `transitions:` line | yonder's reading (Ctrl+Shift+D) from the timeline's counts (§ 10) | T2 |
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
  record). At either end of its run a record lays the stored value
  itself, never a mix at progress 0 or 1, which is not always that value
  (a colour going to `currentColor` loses the mark, a rotation going to a
  translation blends): a finished record's end read back as anything else
  is a change nobody made, and starts another transition. A record a
  script cancelled lays its end too, into the first layout after the
  cancel that meets its element, unless a newer record of the same
  longhand is kept (§ 7, A script's `CSSTransition`); one the style
  cancelled lays nothing. A record's age is its id: an element's records
  are a chain in no order a reader may use, since each layout that
  carries them reverses it.
- An element the shown tree did not style (new, or inside a `display:
  none` element, whose children the style pass does not walk) has no
  before-change style and starts nothing, and nor does one the shown tree
  styled `display: none` itself: Chrome c07, an element going from
  `display: none` to shown with a changed value, starts nothing. On the
  after-change side the same: an element styled `display: none` runs no
  transitions, as it runs no CSS animations (`animate`).
- A property an element's own CSS animation or script effect supplies,
  before the change or after it, is not compared (for one above, see
  "What an element takes of an animation above" below). The spec gives it
  the animation's value at the current time on both sides, which are
  equal while the animation goes
  on; the shown tree holds that value at an older time, so comparing it
  would start a transition nobody asked for. Chrome c10: `transition: all`
  beside an animation of `opacity` transitions `color` alone. SUPPLIES
  means in effect, active or filling: on the after side at the layout's
  time, on the before side in the tree on screen (`FMotion.effect`, which
  a tick never makes false, since a tick stops at a phase edge and the
  layout moves on from it). An animation that has finished with no fill,
  or waits in a delay it does not fill, supplies nothing, though its name
  is still declared: a fade-in that has ended leaves `opacity` to a hover
  transition.
- **An animation is laid over a transition of the same longhand**: an
  element's transitions come first in its composite order and its CSS
  animations after (§ 2), and that order is the value's too. An animation
  put on part way through a transition shows at once, and the transition
  runs on beneath it, listed and sending its end. The cascade of
  Transitions 1 ranks transition declarations above animation ones, which
  would keep the transition's value showing until its end; Chrome does
  not (t5 o01: an opacity transition 1 to 0 at 0.75 when a constant
  `opacity: 0.2` animation is put on 250 ms in reads 0.2 at once, at 300
  and 900 ms and after the end; the transition stays in `getAnimations()`
  until its end, which is sent at 1000 ms with `elapsedTime` 1), and
  yonder does as Chrome does.
- **The after-change style inherits from the parent's after-change
  style** (Transitions 1 § 3), not from the value the parent's motion
  gives at this layout's time. The style pass carries down the walk
  (`FMovedDown`, style.c) the longhands an ancestor's motion moves, and
  each element keeps those it takes from its parent: one inherited by
  default that it declares no value of its own for, or any it declares by
  `inherit` (a child that writes `opacity: inherit` takes its parent's
  moving opacity). Those a pending or running transition moves take, on
  the after-change side, the ancestor's after-change value, so a parent's
  transition starts the child's once, at the change, and not again at
  each frame.
- **What an element takes of an animation above changes like any other
  value at a style change**, put on or taken off, and a change that is
  only the animation's time moving starts nothing (Chrome t14). Putting a
  colour animation on the parent starts the child's colour transition
  once (p01), and taking it off starts another, from the animation's
  value to the parent's own (p07; two levels up the grandchild starts one
  through a parent with no transition, and with a parent that transitions
  too, both start, p12). The style pass carries down, beside the
  longhands an animation supplies now (`FMovedDown.anim`), those of every
  animation still on an element, in effect or not
  (`FMovedDown.attached`, `f_motion_attached`), and the step
  (`transitions_step`) does not compare a longhand the element takes of
  an animation above while one stays on and supplied it on screen or
  supplies it now: the frames between, the first frame after a delay
  (nothing changed at the put-on), and the end with no fill. One
  animation above replaced by another on the same longhand is left out
  too, a style change taken for a tick (§ 12, t14 p15). A
  live record is left as it is when an animation arrives above it,
  whatever the after-change value (`FTrChange.held`; p06, the record runs
  on beneath the animation's value to its end, not cancelled and not
  started again). What an element's own animation supplies is never
  compared, now or on screen, put on or taken off (p05, p08: a colour
  animation taken off its own element shows its colour at once, with a
  transition of that colour declared).
- **A length in `em` moves with its font size**, and the computed style
  keeps no mark of which lengths were worked from it (a value in `em`
  also comes by inheritance, through `calc()`, a keyframe or `var()`). So
  `FMovedDown` follows the font size apart (`font`, `font_here`,
  `font_attached`; an element's own `font-size` declaration cuts the
  chain only when it is absolute, `font_size_follows`). A length in
  `rem` moves with the root element's font size instead, whatever lies
  between, so that one is followed apart too (`root_font`,
  `root_attached`, set at the root and handed down with no descendant's
  own font size cutting them). While the element's own animation moves
  its font size, no longhand of it that may hold a length
  (`may_hold_length`) is compared (Chrome t14 p14: a `10em` width under
  its own 30 px animation reads 300 px at once, nothing started; yonder's
  keeps the value its base font size gave it there, a gap of the
  animation's with a DEBTS.md row, so nothing starts either way). Under
  motion above, the lengths take
  the rule of an animation above: putting a font-size animation on the
  parent, or on the root under a length in `rem`, starts the length's
  transition once (Chrome t14 p09, p02), and the frames after start
  nothing while the tree on screen had the font size moving. When the
  font size's motion on screen has ended since, the lengths are `stale`
  (`FTrChange.stale`): the tree's lengths are a frame behind its font
  size there, so nothing starts from them, while a record of one answers
  the change as any record does (one the put-on started is reversed to
  the font size's own). § 12 has what this leaves out. A
  colour that is `currentColor` on both sides is the same value whatever
  colour it resolves to (`f_value_same`), so under `transition: all` an
  inherited colour's border and outline do not start transitions of their
  own.
- `FStyles.previous`, which style reuse reads, is not this: it is dropped
  on any change of the environment, and the before-change style is wanted
  across a resize. `transitions_from` is its own input (§ 6).

What it costs: an element whose style names no transition with a combined
duration above 0, and has no live record, pays one test of a flag its
style carries (`flow_style_t.transitions.runs`, set when the style is
finished)
and nothing else; an element whose style is reused unchanged compares
nothing, since its before and after are the same style. An element that
transitions pays the comparison of the named longhands (every animatable
one for `all`, by `same_value`, motion.c's per-longhand equality) at each
layout that restyles it, and its records' styles (§ 4).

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
- its state: pending, running, finished or cancelled, whether it was born
  finished (§ 6), and for a cancelled one the time of the cancel.

A running record is carried into each new timeline while its element is
styled with the property's transition still named; a finished one until
the first layout at or after its end time is shown (that tree's own style
then holds the end value, which is what the next before-change style
reads) and its end has been through a frame's update; a finished one a
change superseded (rule 2) or whose element went, superseded, laying
nothing, until a frame's update has listed its end; a cancelled one
until the frame's update after its cancel has run (`flow_timeline_settle`,
§ 7), so that a transition started and cancelled between two frames still
sends its events (Chrome c08: run, start and cancel all sent for one
cancelled by the second write).

Memory: a block is two styles of 1512 bytes plus the lists they name, and
an element keeps at most the blocks its live records refer to (two while
a reversed transition runs); nothing on an element without a record.

Allocation (ruled, § 14 Q2): a block when transitions start on an element
(an event, not a frame or a layout); the timeline's records as it
allocates CSS animation records, one per record per layout, and only
while there are records. **A tick allocates nothing.** A layout with no
transition record and no element with a transition allocates nothing for
transitions. T2's As built states the allocations one layout makes for N
live records.

## 5. The rules at a style change event

At each style change event, for each element the layout restyles and each
longhand `p` its after-change `transition-property` names (the last
matching item wins, a shorthand names its longhands, `all` names every
animatable longhand, an alias names its standard longhand, an unknown name
names nothing, and so does a custom property's: nothing in yonder registers
one, so none has a type to interpolate by), Transitions 1 § 3 in yonder's
words (`transition.c`):

1. **Start** when `p` has no running record, the before and after values
   differ (`same_value`) and interpolate (`mix_prop` says when a pair is
   discrete: it then reports so instead of flipping), the item's combined
   duration (`max(duration, 0) + delay`) is above 0, and no finished
   record of `p` has the after-change value as its end. The new record:
   start value the before-change value, end value the after-change value,
   reversing-adjusted start value the start value, factor 1, pending
   (§ 7). With animations off it is born finished instead (§ 6).
2. A finished record whose end value differs from the after-change value
   leaves the element's completed transitions: it lays nothing into a
   later before-change style and blocks no start (`F_TR_OUTDATE`). It
   finished, and a page waiting on its `transitionend` must hear it, so
   the record is kept, superseded, until a frame's update step has listed
   it finished, which sends its end (with its run and start first if they
   were never sent), elapsed its duration, before any event of the record
   that replaced it; the next layout after that leaves it out.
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
removed element itself. A finished record of such an element that no
frame's update has listed is kept superseded, as rule 2 keeps one, and
sends its end, not a cancel.

### The lifecycle of one transition

States: NONE (no record), PENDING (made, no frame has given it a start
time), DELAY (started, the delay not run), RUNNING (in its active
interval; a reversed transition is a running one whose factor is below 1),
FINISHED (past its end while its clock does not run backwards,
`garb_transition_over`, which the host and the binding both ask: one a
script runs backwards past its end is heading back into its interval
and stays RUNNING, Chrome t15 s02; kept until a frame's update has listed it
finished and a layout at its end is shown; superseded, laying nothing,
when a change or its element's going came first), CANCELLED (kept until
the next frame's update). Events are listed in the order sent; "run,
start" means both at that frame's update. In the FINISHED column, "its
end if unsent" is the end of a record no frame's update has listed yet,
sent before anything that replaced it.

| What happens | NONE | PENDING | DELAY | RUNNING | FINISHED | CANCELLED |
|---|---|---|---|---|---|---|
| The value changes to a new value | Rule 1: PENDING; at the next frame run (and start, with no positive delay) | Retargeted (4c): this CANCELLED, a new PENDING; cancel, then run, start | Retargeted: cancel (elapsed 0), then run of the new | Retargeted: cancel (elapsed = active time), then run, start of the new (Chrome c20 sees only the last of two writes in one task) | Rule 2 supersedes it; rule 1 starts a new: its end if unsent, then run, start of the new | Rule 1 as from NONE |
| The value changes back to the start value | — | Cancelled (4a: its current value is still its start value): run, start (with no positive delay), cancel; nothing new (Chrome c08) | Cancelled (4a, the same reason): cancel, elapsed 0; nothing new | Reversed (4b): cancel, then run, start of the shortened one; its end's `elapsedTime` is the shortened duration (Chrome c04: 0.1833 for a reverse at 183 ms of 400; c27: reversed twice, factor 0.8335) | Rule 2 supersedes it, rule 1 starts a new one back: its end if unsent, then run, start | as NONE |
| The property leaves `transition-property` (or `transition: none`) | — | CANCELLED: run, start (with no positive delay), cancel | CANCELLED: cancel | CANCELLED: cancel (Chrome c05) | its end if unsent; then gone at the next layout | — |
| The duration becomes 0, value unchanged | — | goes on | goes on | goes on (rule 5) | — | — |
| The duration is 0 and the value changes | nothing starts | cancelled (4a) | cancelled: cancel | cancelled: cancel | superseded (rule 2): its end if unsent | — |
| The value changes between values that do not interpolate | nothing starts, the value jumps (Chrome c12 `float`, c17 `width: auto` to a length) | cancelled (4a) | cancelled: cancel | cancelled: cancel | superseded (rule 2): its end if unsent | — |
| The element leaves the document | — | CANCELLED | CANCELLED: cancel | CANCELLED: cancel, at the removed element (Chrome c19) | superseded: its end if unsent, no cancel | its cancel is still sent |
| `display: none` on it or an ancestor | — | CANCELLED | CANCELLED: cancel | CANCELLED: cancel (Chrome c06) | superseded: its end if unsent, no cancel | sent |
| `display: none` to shown, with a change | nothing starts (Chrome c07) | — | — | — | — | — |
| A script cancels its `CSSTransition` (T4) | — | CANCELLED: run, start (with no positive delay), cancel | CANCELLED: cancel | CANCELLED: cancel, at the local time it held (Chrome t7 g05) | one its clock took past its end, either way, is CANCELLED there: its cancel at the local time it held, unless a step saw it end, then nothing more (§ 7, Chrome t7 g06, t15 s05 to s07); one the host finished (born finished, the zoom, the switch, a stopped half) stays FINISHED | — |
| The zoom changes | nothing starts | FINISHED at once: run, start, end (full duration) | FINISHED: start, end | FINISHED: end (full duration) | — | — |
| The document goes away (navigation, a frame's document replaced) | — | the timeline goes with the page: no events | no events | no events | — | unsent events are dropped |
| The window is covered, then shown | — | stays PENDING: no frame, no start | the clock runs on | the clock runs on; the first frame after shows its value now, and its update sends what was crossed, in order (for one finished while covered: start, end) | — | sent at the first frame |
| yonder's animations are off when it would start | born FINISHED (§ 6): run, start, end (full duration) at the next frame | — | — | — | — | — |
| yonder's animations are turned off while it runs | — | FINISHED at once: run, start, end | FINISHED: start, end | FINISHED: end | — | — |
| The cost rule has stopped the half that would move it (§ 10) | born FINISHED: run, start, end (full duration) at the next frame | FINISHED: run, start, end | FINISHED: start, end | FINISHED: end | — | — |

yonder keeps no page to bring back: going back loads the document anew,
whose first layout starts nothing. The covered window is the nearest case
yonder has, and its row is above.

## 6. What a style change event is in yonder

**A layout is a style change event when its caller says so**: yonder
passes the tree on screen as `flow_env_t.transitions_from`, and NULL
otherwise. NULL means this layout starts, reverses and cancels nothing,
and carries the running records as they are (ruled, § 14 Q6: the caller
says; the layout-reason tags, `lt_why`, are a record and not a switch).

- **Yes**: the layout of a script's changes (`script_rebuild`, at a task's
  end or a read's), a layout after a resize of the window or a frame's box
  (Chrome transitions a value in `vw` on a resize), and the animations'
  own layouts (harmless: nothing the cascade gives changed).
- **No**: a page's first layout; a layout that lays in a sheet the parser
  found (below); a change of zoom; measurements and other layouts of a
  page not on screen.
- **One task's writes are one change**: they reach the layout together
  (Chrome c09: `opacity: 0` then `opacity: 1` with no read between starts
  nothing; c20: `0.5` then `0` fades to 0 from 1).
- **A layout that compares nothing keeps the next one honest.** A finished
  record lays its end into the next before-change style (§ 4), because the
  tree on screen may hold a value from before it. A layout that is no style
  change event may change that value under it: a zoom finishes a running
  record at its pre-zoom end, a parser's sheet changes what the cascade
  gives. Such a layout marks every record it leaves finished whose end is
  not the element's new value OUTDATED (`F_TR_OUTDATE`), and an outdated
  record lays nothing in, so the next event compares from the value the
  tree took and starts nothing.

### Sheets: the parser's and a script's

A sheet the parser found, arriving after the first layout, starts nothing
(PILE3.md G4: a sheet that arrives late does not fade the page in). A
sheet a script adds or changes is a script's change and does start
transitions, as in other browsers: a `<style>` or `<link>` it inserts,
`insertRule` and the other CSSOM edits, a constructed sheet it adopts, a
`disabled` it flips.

How they reach a layout: everything but a linked sheet's bytes is read
when the staged rebuild builds its sheet table (`sheets_start` in
`script_rebuild`, which reads the model's sheets, a `<style>`'s text as
the CSSOM left it, and the adopted sheets), so it is in the layout of the
script's change, which compares. A linked sheet's bytes arrive later
(`sheet_arrived`), and the page on screen is laid out again in that pass
of the loop, once for every sheet the pass brought (`sheets_settle`), a
frame by `frame_owes`. The page arrives after its parse is
over (`stream_finish`, then `arrive`, whose `sheets_start` builds the
table the page arrives with). So the caller tells a linked sheet's
arrival apart by where its entry came from:

- A sheet entry is the **parser's** when it was gathered no later than
  the gathering made when the document's parse ended: for the page on
  screen, the table it arrived with; for a frame, whose sheets are
  gathered again whenever its document changes (`frame_gather`, from the
  frames' resources step), every gathering up to and including the one at
  `frame_parse_over`. It keeps that mark when a later table reuses it
  (`sheet_add` reuses by node). An entry a later gathering added (a staged
  rebuild, or a frame's gathering after its parse, found a `<link>` the
  table did not have) is a **script's**.
- The Page counts the parser's sheets that became ready since its shown
  tree was laid out. **A layout that lays in one or more of them passes
  NULL**, whatever else reached it: when such a sheet and a script's
  change reach one layout (a rebuild owed when the sheet arrives is paid
  before any other layout of the page, and its staged table takes the
  ready sheet), that layout starts none, and its styles
  become the next layout's before-change style. A script's sheet arriving
  alone gives a layout that compares.
- A script's `<link>` inserted before the parse ended is in the arrival
  table, so it counts as the parser's (booked, § 12).

### Animations off: born finished

Today a layout with yonder's animations off is handed no timeline
(`page_lay_out`: `s_env.timeline = s_animations ? p->timeline : NULL`,
`s_env.ticks` false), so no CSS animation runs, and the page keeps its
timeline untouched (`motion_use`): turned on again, its animations are as
far along as their start times say.

With transitions, the layout is handed the timeline whatever the switch
says, and a new `flow_env_t.animations_off` carries the switch:

- **CSS animations keep today's behaviour**: `animate` runs them only
  without `animations_off`, and a layout with it carries every CSS animation
  record into its timeline as it was (unmet but kept), so turned on again
  they are as far along as their start times say. Ticks stay off with it.
  Script effects run either way, as they do today.
- **A transition that would start is born finished**: its record is made
  FINISHED at the layout's time, its value the end value at once, nothing
  drawn on the way. At the next frame's update it sends `transitionrun`,
  `transitionstart` and `transitionend`, in that order, `elapsedTime` 0, 0
  and the full duration (a negative delay's run and start carry their
  `-delay`, as § 7 says). It sends all three because a page waits for the
  end (a menu that hides its panel at `transitionend`, a test's
  `waitForTransitionEnd`), and one that heard a run with no end, or nothing
  at all, would wait for ever.
- **This is not `prefers-reduced-motion`.** That media query is the page's
  to read, and Chrome runs a page's transitions as written whatever it
  answers (the page decides what reducing means). yonder's switch is the
  reader's own and is applied whatever the page asks, so its rule is
  yonder's: nothing moves, and every event a page could wait for is sent.
- **The switch turned off while transitions run** (`motion_use`'s
  relayout) finishes them at once, the same way.
- **One rule, whatever asks**: a transition finished at once (born
  finished, the switch turned off, a zoom changed, ruled § 14 Q1, a half
  the cost rule has stopped, § 10) is one function of `motion.c`
  (`tr_finish`); its record's end is the layout's time, and the frame
  update's table (§ 7) sends what a record seen idle, or last seen before
  or active, crosses into after.
- **A frame comes for the events**: yonder's `animation_next` is not gated
  by the switch, and the transitions' step is due at once while a
  finished record is unreported and a page listens (§ 8).
- **What it costs**: with animations off, a layout now builds a timeline
  as it does with them on (the timeline object, its vectors and one record
  per carried CSS animation or live transition), where today it builds
  none. A page with neither animations nor transitions pays the empty
  timeline.

CSS animations' own gap with the switch off (`animationend` never sent,
so a page waiting for it waits) is not this arc's: DEBTS.md gets a row.

### A read between writes

**A read between writes is a change** (Chrome c08 for `offsetWidth`, c09b
for `getComputedStyle`: the first write's transition runs, starts and is
cancelled by the second). A read that lays out already does it. A read
N2 answers from the kept tree with only PAINT pending does not lay out.
The idiom that needs it most writes the start value, reads, then names
the transition: `el.style.opacity = 0; el.offsetWidth;
el.classList.add('shown')`, where nothing about the element named a
transition at the read (Chrome t4 q01: 0 at once, 0.47 to 0.48 half way,
1 at the end; with no read, q04, 1 throughout). So the test is the
document's, not the element's (ruled with the T2 review, replacing § 14
Q5's per-element test): **in a document that declares a transition
anywhere, every pending inline write is RESTYLE** at a read, so the read
runs the style change event (the restyle in place). The cascade keeps the
mark (`garb_cascade_declares_transitions`): set when it reads a
declaration of any `transition-*` longhand in any sheet or inline style,
and never cleared for the document's life (yonder carries it into each
cascade it rebuilds, `garb_cascade_declares_transitions_from`), since
the sheet that declared one may be gone by the read while its record
runs on.

A document that declares no transition pays nothing: every PAINT answer
stands (the graft's sweep over `tools/pages`: none of the pages that
declare no transition has the mark). One shape is left out: a document
with no transition declared anywhere until after the read, which then
names one inline. Its read is PAINT, so the write's value is never laid
out and nothing starts (§ 12, DEBTS.md).

**N1 declines** a restyle in place when any element it would restyle (an
inheriting descendant as much as the written one) has an old or new style
that names a transition with a combined duration above 0, or a transition
record (N1 already declines an element with `motion`): writing the new
value into the shown tree would show the end value with no transition,
and the tree it writes into is the next layout's before-change style.

### Frames

Transitions work in frames as in the page on screen (ruled: a
requirement, with proof in T2 and T3, § 13). CSS animations already do:
a frame's document has its own timeline, its animations are laid out and
ticked by the frames' motion (`frames_motion`, `frame_animations_tick`),
and its binding has the CSS animations provider (scripts.c, the member's
options, `opaque` the frame's document), so its events reach its own
window. Transitions ride the same paths:

- **Its own timeline, drawn in its own box.** A frame's document is a
  Page of its own, with its own tree and its own timeline (`page_timeline`
  in `frame_lay_out_run`), laid out by the frames' walk through the same
  `page_lay_out`; its transitions' records live there and never in its
  parent's, and their values are drawn in the frame's box as its CSS
  animations' are.
- **Its own window.** Its events are sent by its own update step, in its
  own window (`yonder_frame_web_animations_update`, run in the root's
  display frame by `frames_rendering_part`), to its own elements, and
  bubble to its own document and window, where the path ends: nothing
  reaches the parent's document or window.
- **Its own style change events.** A change of the frame's document, made
  by a script of the frame or by a script of a same-origin parent reaching
  into it, is laid out by the frame's next layout, which restyles from the
  frame's shown tree (`page_lay_out` with the frame's `Page.tree`): that
  layout passes it as `transitions_from` and compares inside the frame. A
  change of the frame's box by the parent (the parent's layout moved or
  resized the `iframe`) reaches the frame as a layout of the frame's
  document in a new box (`frame_view_found`); that layout compares too, so
  a value in `vw` or a percentage of the frame's viewport transitions. In
  the parent that change is whatever the parent's layout was. A frame's
  first layout, and the first layout of a document that replaced the
  frame's last one, start nothing.
- **A frame not on screen.** Its pending records are given their start at
  the display frame as anyone's (`flow_timeline_ready` runs for every Page
  whose timeline holds a pending record, seen or not: it needs no layout),
  so a running transition's clock runs whether or not it is seen; its
  update step sends their events, since that step runs for every frame
  whose step is due; its motion waits until it can be seen (`frames_motion`
  passes over a frame `frame_place` refuses), and coming into view it is
  brought to now before the paint (`frames_ticks_before_paint`), a
  transition that ended meanwhile showing its end value.
- **A frame of another origin** is served in its root's process like any
  frame (yonder has no process per origin): its transitions run as a
  same-origin frame's do, and only the parent's script reaching into its
  document is refused.
- **A document replaced, its window kept.** A frame's commit leaves the
  old document (`frame_document_leave`), which frees its timeline: every
  record goes, and no event is sent for any of them (the document has
  gone, § 5). A window is kept across a commit only from its initial
  document (libdom `keep_restless`), and is refused the keep while its
  last step saw a CSS animation or a transition (`wa_nseen`,
  `wa_tr_nseen`), so a kept window never carries a record of the old
  document into the new one. The new document's first layout starts
  nothing.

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
  the factor (rule 4b). Cancelled while it runs, its `transitioncancel`
  carries the active time it reached, `-delay` included: Chrome t5 n01
  and n02, a width transition of 1 s with a delay of -300 ms taken away
  or hidden 200 ms after its start, send run and start 0.300 and the
  cancel 0.500, a frame after the change (t6 d01 to d05 say the same
  with no delay, 0.2, and with +100 ms, 0.1). yonder sends the same
  three numbers in that case (the scripts host's negative-delay cases).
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
| `transitionrun` | `min(max(-delay, 0), active duration)` | the start time (for one cancelled before it had a start, the style change that made it) |
| `transitionstart` | the same | the start time + `max(delay, 0)` |
| `transitionend` | the active duration (duration x factor) | its end |
| `transitioncancel` | the active time at the cancel, not held at the duration past its end (a script's cancel there: Chrome t15 s05, s07b, s08b); 0 for one cancelled pending or in its delay | the cancel's time |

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
| before or active | cancelled | cancel |
| before or active, its running clock ended (at its end, or run back to its start) by the cancel's time, asked of the clock as it stood at the cancel (its `CSSTransition`'s: paused at 50 by a script, it owes a cancel at 50, Chrome t15 s01) | cancelled | what that ending owes, and no cancel: its `CSSTransition` finished first (Chrome t13 r07) |
| after | cancelled | nothing (Transitions 2 § 6.1: only a transition neither idle nor after sends `transitioncancel`) |
| idle (never seen) | cancelled | run, then start if it was in its active interval at the cancel, then cancel (Chrome c08) |

  The phase is the CSS animations' (`garb_clock_at`, `tr_clock`): a
  boundary belongs to the phase the clock moves into, so a clock run back
  is before at its delay's end, and its end is sent there (t13 r03, r05,
  r06). Each event is dated where its clock crossed the boundary
  (`tr_crossed`): a clock its `CSSTransition` now holds, finished, is
  dated by the clock it ran on at the step before, no later than the
  step, so a faster transition's end comes ahead of a slower one's
  crossed in the same frame (t13 r01). Every crossing is dated no later
  than the step that sees it, since it happened by then: a clock a script
  sought back past a boundary places that boundary ahead (t15 s02, an end
  at the seek; s03, a new transition's run and then its start, at its
  first step).

- **The order of one frame's events** (ruled, § 14 Q3): by scheduled time,
  then composite order for all four types, which puts transitions before
  CSS animations, transitions in tree order of their elements, then the
  order they were made, then the longhand's name by code point. Chrome
  sends `transitionend`s in that order (c13, c14, c14b, c14c; t3 o01 to
  o05 and o16: three elements end in tree order whichever changed first,
  one element's longhands end `color`, `opacity`, `width`, by code point,
  whatever order the rule lists them in). `transitionrun` and
  `transitionstart` it sends in an order of its own, which yonder does not
  copy (§ 12): one element's three longhands run `width`, `color`,
  `opacity` however the rule lists them (o04, o05), and three elements'
  runs came in a different order on different loads of the same page (o01
  and o03 `b`, `a`, `c`; o02 `c`, `a`, `b`), so no rule of the page's
  decides it.
- **Within one record** the events keep their order: run, start, end or
  cancel (Chrome o06, o10 to o13). A retargeted record's
  `transitioncancel` comes in the same frame as the new record's run and
  before it (Chrome o06, and o15 for one longhand leaving as another
  starts); in yonder the cancel's time is the style change's, before the
  frame that gives the new record its start, so the sort puts it first.
- **Events are sent at the frame's update** (`os64_dom_web_animations_update`,
  where the CSS animation events are), never from inside a layout or a
  script's read. Right after a document's step yonder calls
  `flow_timeline_settle` (`transitions_stepped`), which marks the
  cancelled and finished records the step has seen as reported; the next
  layout drops them. When the step itself laid the document out (a
  listener that read layout, the reset idiom in a `transitionend`
  listener), that layout made a new tree and timeline whose cancelled and
  born-finished records the step never listed, so the settle runs only
  when the document still holds the tree its step began with
  (`Page.tree_given`); otherwise the records wait, unsettled, for the
  next frame's step. It is called there and not at the end of the turn
  because the turn's rendering step comes after the update steps: a task's
  change laid out then may cancel a record the step never listed, and that
  record must wait, listed, for the next frame's step, which sends its
  cancel at the time it was cancelled, before the new record's run. The
  settle follows the step, not the frame: a turn that stops short of the
  frame's update steps (a realm's task that said, a rebuild retried, a
  batch of callbacks waiting for its paint) says so
  (`s_update_steps_ran`), and the records wait, unsettled, for the frame
  whose step sees them (`transitions_settle_owed`). A document whose step
  did not run settles at the turn's end unless a step is owed, so a page
  no script hears settles at every frame, since nothing would send its
  events.

### A script's `CSSTransition` (T4)

Chrome's answers are `captures/t7-chrome.json` (g01 to g10, a width
transition of 1 s, linear unless said).

- **What it is.** `getAnimations()` makes a `CSSTransition` the first
  time it answers a record that is relevant (pending, or before or in its
  active interval, and not cancelled), and the same object every time
  after, while the record lives; the transitions come before the CSS
  animations, in their composite order (§ 7; Chrome g08:
  `CSSTransition:opacity, CSSTransition:width, CSSAnimation:spin`). Its
  `transitionProperty` is the longhand; its effect is a `KeyframeEffect`
  at the element with the record's timing: `duration` the record's
  duration (the factor in it), `delay`, `fill: "backwards"`, `easing` the
  transition's timing function, one iteration (g01: `ease-in` on the
  effect, linear keyframes). A pending record's object is `running` and
  `pending`, at `currentTime` 0 with no `startTime` (g09). The first
  look drives the record held at 0, which takes it out of pending, so the
  host's frame gives it no start (`flow_timeline_ready` skips a driven
  record); its start is the one the object's pending play gives at
  libdom's next step, at that frame's time, pushed back to the record.
  Merely calling `getAnimations()` therefore drives every relevant record
  it answers once.
- **A script drives the record** (`flow_timeline_drive`, as a
  `CSSAnimation` drives its CSS animation): every change of the object's
  clock goes to the host, the record takes it, and the tree shows the
  value at once. A pending record so driven has its start. Its state
  follows the clock it was given: `pause()` holds the value and sends
  nothing (g02); a seek moves the value at once, and its end comes where
  the new clock puts it (g03: `currentTime = 500` at 100 ms, the end at
  600); `finish()` puts the record at its end, so the next step sends its
  `transitionend` at the full duration and it is no longer relevant (g04);
  a rate moves the end (g07).
- **A script's cancel** is the host's at the time it is made: the record
  is CANCELLED there, wherever its clock had reached and whichever way it
  ran, its clock held at the local time it had reached, which its
  `transitioncancel` carries (g05: 0.183, the `currentTime` then; past its
  end that time less the delay, not held at the duration: t15 s07,
  `finish()` then `cancel()`, 1.000; s05, sought to 1100 at rate -1, then
  cancelled, 1.100; s08b, a delay of 300 sought to 1500, 1.200; in its
  delay, 0, s08). Whether the cancel is heard is the phase the step
  before saw (§ 7's table): one a step saw past its end, its end sent,
  sends nothing more (g06: finished, a step, then cancelled; s05b and
  s07c the same 40 ms after a seek past it), and one a step saw back at
  its start, its end sent there, still sends its cancel (s06c, 0). It
  applies nothing from then on, so the
  element shows its style's value (g05: 300px), and later layouts carry it
  as it is until a step has listed it (§ 8), and start nothing (g05: a
  color changed after, the width still 300px). That needs a rule of § 3's:
  the tree on screen may still show the value the record had reached
  (a script reads the style straight after its cancel, before any frame),
  so a record a script cancelled lays its end into the before-change
  style, the element's own value, unless a newer record of its longhand
  (a larger id) is kept — and only into the first layout after the cancel
  that meets its element (`cancel_met`). That layout's tree holds the
  element's value, which a change since may have moved with no record of
  its own: the reset idiom, `transition: none`, a new value, a flush, the
  transition named again, starts nothing (t13 r08: opacity 0.5, no
  animation); laying the old end there would start one from it.
- **The style's own end of it.** A record the style cancels (a retarget,
  a reversal, `display: none`, the longhand leaving the list) cancels its
  object at the next step: `idle`, no owning element (g09, g10); the new
  record, if any, is a new object. A record that goes from the list
  finished leaves its object `finished`. The object's end follows the
  record, at the step's look (and at `getAnimations()`), which keeps the
  state each listing gives (`tr_listed`): a record the host finishes by
  itself (a zoom, the animations turned off, a half the cost rule has
  stopped, § 10) finishes its object, running or held, as `finish()`
  would, its finished promise resolved and nothing cancelled
  (`tr_settle`); a record that goes, or is listed cancelled,
  cancels its object unless the record was last listed ended, by its
  state or its clock (`css_vanish`). An object that had finished when the
  style cancelled its record stays `finished` (t13 r07: a transition
  reversed to its start, finished there, then the value moved back; Chrome
  sends no `transitioncancel` and the object stays `finished`, its promise
  resolved), and the step sends that record what its ending owed and no
  `transitioncancel`. Both are judged at the record's cancel time, not at
  the step that looks: a transition cancelled at 90 ms of its 100 and
  looked at first at 112 is cancelled, though its object's own clock has
  run past its end by then; one that ended at 100 and was cancelled at
  105 stays finished and sends its `transitionend`.
  Chrome also counts a transition run back to its start completed — its end goes into the
  before-change style and a fresh transition starts from it (r07: 300px to
  100px) — where yonder's record is still running at its start, so the
  change cancels it and the element shows the new value at once (DEBTS.md).
  A reversal of a paused transition
  shortens by the progress it holds (g10: held at 0.2, the reversed one's
  end 0.200).
- **Booked** (§ 12): the effect's `getKeyframes()` answers none, as a
  `CSSAnimation`'s does, where Chrome's has the two values (g01); a
  `CSSTransition` played again after its end is not designed: a record
  that ended by its own clock moves again while it is kept, and one
  cancelled, or finished by the host, stays as it ended, its object
  running as a script's animation with no effect on the element; a clock
  run backwards past its start leaves the record running.

## 8. The events, the handlers, the legacy types

- **The host lists transition records to libdom** as it lists CSS
  animations (`os64_dom_css_animations_t`'s `at` gives a record with its
  kind, longhand name, clock, state and cancel time), in composite order.
- **libdom keeps a seen table of transitions only while a page listens**
  for one of the four types or `webkitTransitionEnd`, by a listener or a
  handler property, at any target (`os64_dom_listens` counts both). A
  page that does not listen makes no table and no event for transitions;
  a step that runs for it (for its animations) only reads the host's ids,
  and the host's records are kept and settled all the same. Listening
  that begins seeds the table with the phases records have, sending
  nothing for the past, as the CSS animations' table does: a record a
  step listed, or one the host has `settled` (a frame's time passed its
  end or cancel with no step owed, as none is while nobody listens), is
  taken where it stands. A step keeps the
  highest id it listed, and the host's ids only grow, so this is a test of
  the id and not of the time: a record made after that step is heard
  from idle even when made in the same millisecond (a
  `requestAnimationFrame` callback runs after the frame's step, and a
  record it makes takes that frame's time), so a listener added in the
  script that made the change hears its run. No step runs while nobody
  listens and nothing else is due, so a listener added later hears the
  run and start of every record no step has listed, however long it has
  run (§ 12).
- **A listener's change is the next frame's.** A `transitionend`
  listener that changes a style starts nothing inside the dispatch: the
  change is laid out by the next layout, and its transition's run comes at
  the frame after that (Chrome o09: the end at one frame, the next run at
  the frame after).
- **`display: none` and removal cancel** (Chrome o10, o11): the record
  is cancelled with the element's box, and the step sends
  `transitioncancel` for a record it last saw before or active, with the
  active time at the cancel. One that had finished by the clock and that
  no step has listed is kept superseded and sends its end instead.
- **A record's events are owed until a frame's update step has listed it
  in the state it is in**, and nothing else marks it seen or drops it: the
  host settles only what its step listed (§ 7), libflow drops only a
  settled record, and a finished record a change superseded before a step
  saw it end is carried, laying nothing, until one does (§ 5 rule 2). A
  record that leaves the list unlisted breaks that; libdom counts it
  (`os64_dom_transitions_unlisted`) and sends its cancel at the step.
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
  `opacity -1s` computes duration `0s`, delay `-1s` (Chrome's reading,
  ruled § 14 Q4).
- `-webkit-transition` is the same property as `transition`;
  `CSS.supports('transition-behavior', 'allow-discrete')` is true.

From capture u01 to u32 (`t2.html`, for T1's parser):

- A name is matched without case and written in its own spelling when the
  browser reads it (`OPACITY` is `opacity`, `-WEBKIT-TRANSFORM` is
  `-webkit-transform`, an alias stays the alias: `word-wrap`), and as
  written otherwise (`FooBar`); a name may come twice.
- The shorthand's parts come in any order (`linear 1s color` is
  `color 1s linear`; `allow-discrete opacity` is valid), each at most once
  (`opacity ease ease` and `opacity normal normal` are invalid); a time
  needs its unit (`opacity 0` is invalid); a trailing comma is invalid; a
  CSS-wide keyword is the whole value (`initial, opacity` is invalid); a
  string is no name.
- `none 1s` is valid and computes property `none`, duration `1s`.
- No longhand inherits; `transition-duration` refuses a negative time,
  `transition-delay` takes one.
- There is no `-webkit-transition-behavior` (`CSS.supports` is false, and
  no `webkitTransitionBehavior` member); the other four longhands have
  their `-webkit-` names.
- Chrome reads a time written as `calc()` (`calc(1s + 500ms)` is `1.5s`)
  and writes a computed `step-start` as `steps(1, start)`; yonder does
  neither (DEBTS.md, both booked with T1).

## 10. What transitions cost

### When nothing transitions

What it is, by construction:

- Parsing: the five longhands' lists on a style that declares none are
  empty (no allocation); `flow_style_t` gains `flow_transitions_t`: five
  list pointers, five counts and the `runs` flag, 64 bytes (a style is
  1512).
- The style pass: one flag test per restyled element; no lookup in the
  shown tree, no scratch style, no comparison.
- The timeline: no record, no block; a timeline with no transition record
  skips the per-element lookup entirely (a count of the timeline's). With
  animations off, the layout builds the empty timeline it builds with them
  on (§ 6).
- N2: one test of the written element's flag per judged write, and the
  tree's flag for an inheriting longhand; N1: one test per element it
  restyles.
- libdom: no table, no event; a step that runs for something else asks
  the host how many transitions it lists, and with none walks nothing.
- Per frame: one count of each Page's timeline (`transitions_settle`
  asks it before anything else, and a Page with no record never costs a
  question to its binding: the scripts host counts none in twenty passes,
  `s_tr_owed_asked`).

What gets measured, in T1 and again in T2, written in this file's As
built: the host driver's style pass and whole layout of the tree's
largest pages (`tools/pages/`), median of 20, before and after the slice,
fenced and niced, beside the same for a page whose every element has
`transition: all 0.2s` and no change (the worst case for parsing and the
flag, still no comparison), and one that changes a class on 1000 such
elements (the comparison's cost). T2 adds N2's count (§ 6).

### While a transition runs

A running transition costs what a CSS animation of the same longhand
costs, because it is one in `FMotion`:

- **No layout, a tick a frame** for the longhands that move in place
  (`ticks_in_place`, motion.c): `transform`, `translate`, `rotate`,
  `scale`, `transform-origin`, `opacity`, `background-color`,
  `background-position-x`/`-y`, `background-size`, `mask-position-x`/`-y`,
  `mask-size`, the four `border-*-color`s and `box-shadow`, when the
  element meets the style pass's other conditions for ticking (`ticks()`
  in style.c: no list refused, no text-clipped background, no picture
  sized by it).
- **A layout a frame, repainted in place**, for `color`,
  `-webkit-text-fill-color`, `visibility`, `text-shadow` and the four
  border radii (`repaints_in_place`): the layout is made, its paint is
  only where the element draws.
- **A layout a frame, and whatever it moves**, for every other longhand (a
  height, a margin, a padding, a font size): on a page where one layout is
  tens of ms, that is one such layout every frame for the transition's
  duration, held to yonder's motion cost rule (`MOTION_COST_MS`,
  `frame_plan_half_due`) as an animation's is: past it the transition is
  over, its end shown (When the cost rule has stopped it, below).
- **The update step reads every record's id** when it runs, listening or
  not (§ 8's seeding): one look a record through the host's loan, beside
  the CSS animations' own walk in the same step. While nobody listens and
  nothing else is due, no step runs.

### When the cost rule has stopped it

**A page may be too slow to animate; it may never be too slow to show its
style.** The cost rule (`MOTION_COST_MS`) stops a page's or a frame's
layouts for its animations, or its ticks, once one costs too much. A
paused CSS animation stands where it is, which is a picture its author
drew. A transition paused at its start stands at the BEFORE-change value:
a hover that shows nothing, a menu that never opens. So a transition a
stopped half would have moved is finished at once, by the rule that
finishes one for a zoom or the switch (§ 6), with the same events.

Which half a transition is of:

- **The layouts have stopped** (`motion_stopped`, `STOPPED_LAYOUTS`):
  every transition. One that ticks between needs a layout too, to leave
  its start value and to reach its end: a start and an end are phase
  edges, and a tick moves no element across one.
- **The ticks alone have stopped** (`STOPPED_TICKS`): those of an element
  whose motion ticks, all its longhands together, since an element ticks
  or lays out as a whole. The others go on by layouts. A layout finds
  these by their longhands (`flow_env_t.ticks_stopped`), before the
  values that can also keep an element from ticking are worked, so an
  element of a background sized by its picture or cut to its text
  finishes with them.

| The transition is | The page is within the rule | The half had stopped before | The rule stops the half now |
|---|---|---|---|
| Not started: the change is made | PENDING, the start value shown; the next frame starts it | Born FINISHED: the end shown by the layout the change makes; run, start, end at the next frame's update | — |
| PENDING, its frame not come | the start value; run, start (with no positive delay) at that frame | — (it would have been born finished) | FINISHED: the end shown; run, start, end |
| In its DELAY | the start value until its end; start | — | FINISHED: the end shown; start, end |
| RUNNING | the value of the moment, by a tick or a layout; end when its time comes | — | FINISHED: the end shown; end |
| FINISHED or CANCELLED | the style's own value | the same | the same |

Each end's `elapsedTime` is the full duration, as § 5's rows for the zoom
and the switch have it. Without scripts, or with nobody listening, the
values are the same and nothing is sent.

- **When "now" is.** What a frame costs is whole once it is painted, so
  the rule stops a half after that paint, and the layout that finishes its
  transitions (`motion_finish_due`, `LAID_FOR_FINISH`) is made in the
  display's next frame, waiting for no pace. One layout finishes them all.
  A covered window's, and those of a frame scrolled out of view, are
  finished when they can be seen.
- **That layout is no frame of the rule's**: its cost is charged to
  neither half, so a half stopped by an animation frame stays stopped by
  it. Before the page's first one it counts as any other layout does (What
  a page costs before its first animation frame, below), so a quick one
  lets the layouts go. It brings the page's CSS animations to its time, as
  every layout does, and they stand there.
- **One that is refused** (no memory) is not asked for again for the tree
  on screen; the page's next layout finishes them, whatever it is for.
- **A read in a script** (`getComputedStyle` after the write) answers the
  end value on such a page, where one within the rule answers the start.
- **A transition a script paused** (§ 9) is finished with the rest, as the
  zoom finishes it; in a frame with nothing else moving, which the display's
  frames do not ask, at the frame's next layout. A script's own animations
  (`element.animate`) stay paused with the CSS animations.
- **A page that starts a transition at each `transitionend`** has nothing
  to pace it once its layouts have stopped: the end is sent at the next
  frame, and each new start is a layout of the page. DEBTS.md has the row.

Chrome has no such rule, so there is nothing of its to match but the
events, which are the born-finished ones.

#### What a page costs before its first animation frame

Its layouts are judged by the **quickest** it has had since it arrived
(`Page.least_ticks`, kept by `page_layout_least`, read by
`motion_cost_us`), a frame of the page by its own. A page is slow to load
because everything in it is laid out from nothing; what an animation asks
for is a layout of what changed, and a hover's or a script's change is
that too. It is a guess, and a hopeful one: a page let go whose animation
frames are slow after all shows one slow frame, which stops it.

An animation frame here is one of the layouts' half: a layout made for an
animation. The ticks' half has no stand-in and is judged by its own frames
alone, so a page whose animations have only ticked is still judged by its
quickest layout for what would be laid out.

| Before its first animation frame | The page |
|---|---|
| Its load was within the rule | moves |
| Its load was over it, and nothing has been laid out since | stopped, the load's time named |
| Then a layout within the rule: a hover's or a script's change, a resize, a zoom, a picture or a font that came, the one that finishes what a stopped page was moving | let go |
| Then others, each over the rule | stopped, the quickest of them named |
| Let go, or loaded within the rule, and then a slow layout | moves: the least never rises, so the page is let go once, and what stops it after that is an animation frame: one that is slow, or one that is refused |
| Its first animation frame | judged by that frame, and by each after it; the page's refused is past every limit, and a frame's holds it still while the refusal stands |

A layout is no measure of what an animation's will cost, and does not
count, where:

- it is **a script's read of a page or a frame still arriving**
  (`measured_layout`): made on a copy to answer the script, and laid out
  again to be shown, which counts. A read of one that is shown is the
  layout it is next shown by, made early, and counts;
- it was **kept in the shown tree** (`restyle_kept_shown`): the styles
  are written into the tree that is there and nothing is laid out, a door
  an animation's own layout does not take. A change that starts a
  transition does not take it either (`FLOW_RESTYLE_MOTION`), so a hover
  that fades is a layout that counts;
- it was **refused**, or stopped partway: it was quick for not finishing;
- it was a **frame's with no size**: it shows nothing.

The page's layouts do not count for a frame in it, nor a frame's for the
page: other documents, other animations.

So on a page slow only to load, the first hover shows its end at once,
judged before what its own layout costs is known, and the second fades.
A CSS animation the load's cost held goes on from where its clock is.

#### What a stopped page says

A page that shows every end at once looks broken to a person who expects a
fade, so it says why, where a pause is said: a mode of the status row
before every message (PILE3.md § Animations), and the record's
`animations:` line. The page keeps a mark for each half
(`Motion.ended_by`), set when a layout made while that half was stopped
ended a transition the half's stop ends by itself
(`flow_transitions_ended`).

**Whose ending it is**, the same whether the transition was under way and
finished by the stop or was born finished:

| The transition's element | The layouts alone stopped | The ticks alone stopped | Both stopped |
|---|---|---|---|
| Its motion ticks (a colour, an opacity: Which half, above) | the layouts': `TOO SLOW TO ANIMATE: a layout's frame …` | the ticks': `TOO SLOW FOR SOME ANIMATIONS: a tick's frame …` | both halves': `TOO SLOW TO ANIMATE: a layout's frame …` |
| It is laid out (a width; a width and an opacity on one element, which lays out as a whole) | the layouts', the same words | neither: it goes on by layouts, and nothing is said | the layouts' alone, the same words |

One that ticks is both halves' when both are stopped, because either stop
alone would have ended it: a tick shows it moving, and a layout shows its
start and its end. So with the layouts let go, a page that ended a colour
still says what its ticks do to one, and a page that ended only widths
says nothing.

`motion_says` is the rule:

| The page | The status row | The record's `animations:` |
|---|---|---|
| Within the rule | nothing | nothing new |
| Stopped, no transition ended by it | nothing | nothing new |
| Stopped, the layout that ends its transitions still to come (`motion_finish_owed`), a covered window's among them | what it said before | the same |
| Stopped, one ended by the stop, or born finished since (by a script's read too) | `TOO SLOW TO ANIMATE: a layout's frame took 412 ms, over 200` | `too slow: …` |
| The same, the ticks alone stopped, or the layouts alone while a CSS animation still ticks | `TOO SLOW FOR SOME ANIMATIONS: a tick's frame took …` | `some too slow: …` |
| The same, stopped by a frame that FAILED (no memory) and not by what one cost | nothing: there is no time to name | `stopped: a frame failed` (`some stopped: …`), beside the failure's own entry, which says what failed and not that nothing will fade |
| Also holding something still, a CSS or script animation, or a transition whose ending layout was refused | `ANIMATIONS PAUSED: …` alone: a picture stands part of the way in front of the person | `paused: …` |
| That gone, the half still stopped | `TOO SLOW TO ANIMATE: …` again | `too slow: …` |
| A frame of the page, any of these | nothing: the row is the page's | its own line, `animations in frame <address>: …` |

What the line names is what stopped the page:

| What stopped it | The words after the colon |
|---|---|
| Its cost before its first animation frame: the quickest layout it has had, which is its load's until another counts | `the layout took 300 ms, over 200` |
| A frame's cost before its first animation frame: the quickest of its own | the same, on the record |
| An animation frame whose layout was measured | `a layout's frame took 412 ms, over 200` |
| An animation frame that ticked, with the layouts ending none, or stopped by one that failed | `a tick's frame took 412 ms, over 200` |

Each half is let go by itself, and its mark counts while it is stopped and
no longer: the next layout made with the half running forgets it, so one
stopped again says nothing until it has ended another.

| It ends by | The layouts' half | The ticks' half | What the page says after |
|---|---|---|---|
| A quick layout, before a first animation frame, of those that count (What a page costs before its first animation frame, above) | let go | stays stopped, if it was | what the ticks' half ended, or nothing |
| A quick layout after an animation frame that cost too much | stays stopped | stays stopped | the same as before it: the page is stopped until it is left |
| A quick tick's frame | — | there is none: stopped ticks make no frame (`ticks_run`), so it is stopped until the page is left | the same |
| A reload, a navigation, Back, a frame's next document | starts over | starts over | nothing (`Motion`) |
| Animations turned off | as it was | as it was | nothing; `off` on the record |
| Animations turned on again | said again if it has been stopped throughout; one let go meanwhile has forgotten | the same | what the marks still say |
| A zoom | let go by its layout if that is quick, as by any that counts | stays stopped, if it was | as after any such layout. What it ends it ends on any page (§ 6), so that is not the stop's and is not kept |

- **An ended transition nobody could see**, of an element scrolled away or
  hidden, is said too: telling those apart is a walk of the page at each
  layout, and the next hover in view ends the same way.
- **It costs nothing between layouts**: the halves are kept where a
  layout's tree is taken, and read where a pause's costs are already compared.

**yonder's reading** (Ctrl+Shift+D) gains a `transitions:` line beside
the motion lines: transitions started, finished, cancelled and born
finished since the page arrived, the layouts and ticks made for them
(the animation layouts and ticks made while their page or frame held a
transition pending or running, which counts a CSS animation's beside it
too), and the longest such layout. The counts are the timeline's (carried from
timeline to timeline like its record ids), so a slow page's record says
whether its transitions are what it spent its frames on.

## 11. The capture

`~/os64-opus-kit/transitions/captures/t1.html`, served from 127.0.0.1 by
`serve.py` beside it and loaded in the kit's Chrome 159 (headless, its
README's flags, real time), wrote `t1-chrome159.json` beside it: 30 cases
each watched for 2.5 s with listeners for the four types, and 16
computed-style facts. The cases this file cites by number (c01 to c27,
s01 to s16) are that file's. `t2.html` beside it, the same way, wrote
`t2-chrome.json`: 32 parsing facts for T1 (u01 to u32, § 9). `t5.html`
wrote `t5-chrome.json`: an animation put on over a running transition
(o01, § 3) and a transition with a negative delay cancelled while it runs
(n01, n02). `t6.html` wrote `t6-chrome.json`: five transitions taken
away 200 ms after the change (d01 to d05: width with no delay, -300 ms
and +100 ms, opacity with none and -300 ms), each with the timeline's
time at the change and at the cancel and the transition's `startTime`
and `currentTime` (§ 7, § 12). What they
settled is cited where it is used;
what it did not cover (a transition on a pseudo-element, `@starting-style`,
a zoom, a frame) is in § 12 or follows a ruling (§ 14).

## 12. Booked, and what a page sees

| Booked | What a page sees |
|---|---|
| Transitions of `::before` and `::after` (DEBTS.md's pseudo-element row) | Their values change at once and no event is sent |
| `transition-behavior: allow-discrete` and `@starting-style` | The value is parsed and computed; a discrete property, and an element's first style, change at once |
| A script's `<link>` inserted before the parse ended (§ 6) | Counted as the parser's: its arrival after the first layout starts nothing |
| A property whose CSS animation ends at the same change that names its transition (ruled, § 14 Q7) | It jumps from the value underneath, where Chrome starts from the animation's value at that moment (§ 3) |
| A transition's start time, from which its cancel's `elapsedTime` and its value are measured (§ 7, Chrome t6) | The time of the first display frame after the change, so a cancel's `elapsedTime` counts from that frame and the clock at the cancel's change. Chrome's is the timeline's time when the change is made, the begin time of the frame then under way, at or before the change (width, d01 to d03: `startTime` that time, the cancel at the timeline's time in the cancelling task); an opacity transition it may run on the compositor starts a frame later (d05: 0.4833 where width gave 0.5000; t1 c04: 0.1833 for a reversal 200 ms in). The difference is under a frame either way |
| A change, or the element's going, after a transition's end by the clock and before the frame whose step would send its end (§ 5 rule 2) | Its `transitionend` is sent, elapsed its duration, before anything of what replaced it: it finished by yonder's clock. Chrome's transition is timed by the frame's time, which had not reached the end when the change came, so Chrome cancels it there instead (`transitioncancel` at the active time it reached) |
| A zoom during a transition (ruled, § 14 Q1) | It finishes at once: the end value, `transitionend` with the full duration, where Chrome's goes on |
| CSS animations with yonder's animations off (DEBTS.md row) | No `animationend`, so a page waiting for it waits |
| A transition through `auto` (`interpolate-size`) | Discrete: nothing starts (Chrome does the same without `interpolate-size`) |
| A custom property (DEBTS.md row): nothing registers one, `@property` and `CSS.registerProperty` included | `transition: --x 1s` starts nothing; the value changes at once |
| `transition-*` on the SVG documents yonder shows as pages | As the HTML page's, untested |
| An inherited value a parent's CSS animation moves (Chrome t4 p01, p03) | The child's transition of it starts nothing while the animation runs (putting it on and taking it off start one each, § 3): the after-change style inherits from the parent's after-change style, Transitions 1 § 3. Chrome restarts the child's transition about once a duration (4 runs in 60 frames under an infinite 1 s colour animation, one at a time) |
| An inherited value a parent's transition moves (Chrome t4 p02) | The child's transition starts once, as Chrome's; when it ends while the parent's still runs, the next starts a layout after the end, where Chrome's starts at the end's frame (by 1100 ms of a 1 s parent and a 300 ms child: 3 runs, Chrome 4) |
| A font-size animation taken off above, with a length in `em` below it, or off the root with one in `rem` (§ 3, DEBTS.md row) | Nothing starts: the length stands at the font size's own at once, and a record of it still running is reversed to that. Chrome 159 starts a transition from the animated font size's value (t14 p10: a `10em` width under a 30 px animation taken off a 10 px parent reads 300 px, then 270 px ten frames on; p11, the root's under `10rem`, 279 px). yonder's tree on screen holds the lengths a frame behind the font size there, so a compare would start a small transition from a stale value |
| A colour animation put on above whose first value is the child's own (a `to` keyframe alone; t14 p04) | Nothing starts: the value is the same at the change, and the frames after are the animation's time moving. Chrome starts one at the animation's first frame (255 to 253 of blue ten frames on), and never again |
| A brief animation put on above that ends with no fill while the child's transition the put-on started runs (t14 p13) | The end starts nothing in its frame; the next frame reverses the child's record back to its own value. Chrome lets the record run on to its end and then shows the element's own value at once. A page counting events hears two runs from yonder, the first record cancelled (`transitioncancel`) and the second ended (`transitionend`), and from Chrome one run and one end |
| A length while its element's own animation moves its font size, or while the tree on screen had its font size moving by motion above, and every length below the root while the root's font size moves (§ 3, DEBTS.md row) | Starts nothing, whether or not it is in `em` or `rem`. A change of it made while the font size moves (a class that widens a box in `px`) jumps; under a moving root font size, that is any length change anywhere in the document. Under a transitioning font size above, the specification's after-change style would start the element's own transition of an `em` length once, to the value at the end font size; yonder's follows the font size instead |
| An animation put on above replaced by another on the same property (an ancestor's `animation-name` changing from a constant red animation of `color` to a constant blue one; t14 p15; DEBTS.md row) | Nothing starts: the longhand is supplied by an animation above before the change and now, which is how a tick is told from a style change (§ 3), so the child jumps to the replacement's value. Chrome 159 starts one, from red (ten frames on, rgb(217, 0, 38)); Firefox 161 jumps, as yonder does. The element's own animation replaced starts nothing in either (p16). Telling a replacement from a continuing animation needs the identity of the effect supplying each longhand carried down the tree; a coarser mark (one for the whole set) would start false transitions at a continuing animation's ticks whenever a sibling animation changed |
| A transition that starts on an element taking a longhand from an ancestor whose transition of it runs, and the fields in `currentColor` of an element whose own colour transition runs (§ 3, DEBTS.md row) | It starts from the value in the tree on screen, which is as old as the last layout: on a shown page one frame of the ancestor's motion old (its transition asks for a frame at every refresh); longer only while the window is covered and nothing is seen. So with `background-color: currentColor` and the element's own `color` transitioning, a change of `background-color` between layouts starts from the colour resolved at the last layout, not the colour record's value at the event's time |
| A read between writes in a document that declares no transition until after the read, then names one inline (§ 6, DEBTS.md row) | The read lays nothing out, so the write's value is never the start and nothing starts |
| The order of `transitionrun` and `transitionstart` among records one frame sends (§ 7) | yonder's composite order (tree order, then the order made, then the longhand by code point); Chrome's differs, and for elements is not the same from one load to the next (t3 o01 to o05) |
| A transition and a CSS animation one change starts on one element (Chrome t3 o07, o08) | The animation's `animationstart` comes before the transition's run and start, and its `animationend` before the `transitionend` of one as long: a CSS animation's clock starts at the change, a transition's at the frame after, and the sort is by those times. Chrome sends the transition's first |
| A listener added after a transition was made, with no frame's step between (§ 8, DEBTS.md row), which on a page with nothing else moving is any time while it runs: no step runs while nobody listens | It hears the record's run and start late, at its first step, where Chrome's step had already sent them to nobody |
| A value read while a transition runs (DEBTS.md row) | A read answers from the tree on screen, which the last tick laid out; a frame's scripts, `requestAnimationFrame` callbacks among them, run before its tick, so they read the frame before's values, a frame behind Chrome (a page of its own, an 80 ms fade read by timers: `16: 1, 22: 1, 41: 0.806, 64: 0.57, 105: 0.409, 207: 0.4`) |
| A style changed before the page is first laid out to be shown (DEBTS.md row) | A read at load is answered by a measured layout, which starts no transition, and the first layout to be shown compares with no tree: nothing starts. WPT's event pages change their styles at load, so none of their transitions run (`tools/wpt/expected/css/css-transitions.txt`) |
| The transition handlers on an element | Own properties of `Element.prototype`, as every handler libdom gives an element is; Chrome's are `HTMLElement.prototype`'s (WPT `idlharness.html`'s four `HTMLElement interface: attribute ontransition*` lines) |
| A `CSSTransition`'s keyframes (§ 7, A script's `CSSTransition`; DEBTS.md row) | `effect.getKeyframes()` answers an empty list, as a `CSSAnimation`'s does; Chrome's has the two values, linear (t7 g01) |
| A `CSSTransition` played again after its end (§ 7; DEBTS.md row, with the next) | One whose record ended by its own clock moves the element again while the record is kept; one cancelled, or finished by the host, runs as a script's animation and moves nothing |
| A `CSSTransition` whose clock a script runs backwards past its start (§ 7) | Its record stays running, filling backwards at its start value (not captured in Chrome) |

DEBTS.md's row "There are no CSS transitions" went in the slices that made
it false (T2 for the running half, T3 for the events, T4 for the
`CSSTransition` objects), with these rows
written in its place.

## 13. The slices

T1, T2, T3, T4, in that order. T3 is the slice the stalled pages wait
for, so nothing goes before it that it does not need. Each slice is
buildable, testable and reviewable alone; each ends with its host tests
and its mutants written (run on the architect's word only), and writes
its As built here.

T3 is built in two parts: the names (the legacy types, the handler
properties, `TransitionEvent`, `css_listening` counting a legacy name)
beside T1 and T2, on a branch of their own, by § 8's rules; the events
made from records after T2, on top of that branch.

- **T1. Parse and compute.** libgarb's five longhands, the shorthand, the
  `-webkit-` twins and `CSS.supports`; the lists on `flow_style_t`;
  `computed.c`; DEBTS.md row 613's shorthand for `transition`. Proof: the
  garb host suite, libflow `--computed` cases from § 9, and motion.html's
  `computed transition`, `CSS.supports` and `style.WebkitTransition` lines
  agreeing with Chrome. Nothing moves yet.
- **T2. Transitions run.** `transition.c`'s rules, the records and blocks
  on the timeline, transitions in `FMotion` (values drawn, laid out, ticked
  in place when the tick set allows, answered by `getComputedStyle`),
  `transitions_from` and yonder's choice of style change events (sheets
  included), `flow_env_t.animations_off` and born finished, finishing at once
  on a zoom, pending starts and `flow_timeline_ready` (frames included),
  N2's per-element RESTYLE and N1's decline, the reading's `transitions:`
  line. Proof: host tests of every row of § 5's table as a sequence of
  layouts at given times (`tools/test_libflow_transitions.inc`);
  `tools/pages/transitions.html` with a reversal, a read between writes, a
  cancel, two longhands of two durations, a delay, `transition: none` and
  `all`, judged by eye in QEMU, with animations on and off, and a frame
  case: the same transition inside an iframe, judged by eye beside the
  one in the parent, started by the frame's script, by the parent's
  script reaching into the frame, and by the parent resizing the frame
  (a value in `vw`); host tests of a frame's layouts (its own timeline,
  its box change comparing, its parent's timeline untouched, a frame not
  on screen keeping its clock, a replaced document leaving no record);
  the frames door suite (`tools/test_dom_frames_door.c`) run; motion.html's
  `opacity on the way` line; N2's count and the allocations for N records
  in the As built.
- **T3. Events, handlers, legacy types.** The host's transition records
  to libdom, the seen table, the phase table, the sort, `TransitionEvent`,
  the handler slots, the legacy types and their four handlers (which
  serve CSS animations as much as transitions), and the events of born
  finished and finished-at-once records. Proof: libdom host tests
  (`test_dom_webanimation.inc`'s shape) of the phase table and the order;
  libdom tests that send the events inside a frame's document and check
  that none reaches the parent's document or window, and that a kept
  window refuses the keep while its transitions' table holds a record;
  the frames door suite run; motion.html's transition and animation event
  lines; WPT `css/css-transitions` added to `tools/wpt_fetch.sh` with its
  expectations written.
- **T4. `CSSTransition` in `getAnimations()`.** The records as
  `CSSTransition`s in composite order, `transitionProperty`, and a script's
  pause, seek, finish and cancel through `flow_timeline_drive` (a cancelled
  one stays cancelled through later layouts, and sends `transitioncancel`
  unless it had finished). Proof: the libdom, libflow and window host
  tests. WPT `getAnimations.html` stays excluded in
  `tools/wpt/expected/web-animations.txt`: its proof waits on the WPT
  runner opening display frames, without which no update step runs there
  and the page times out before its "Triggers a style change event" test.

## 14. Rulings

The architect's review of the first draft
(`~/os64-opus-kit/transitions/DESIGN_REVIEW_1.md`) accepted the
architecture and asked for six changes, all made above: animations off
gives transitions born finished (§ 6); N2's test is per element (§ 6); a
script's sheet compares and only a parser's sheet does not (§ 6); a
finished transition that is cancelled sends nothing (§ 7); what frames
get (§ 6); what a running transition costs, and the reading's line
(§ 10). The questions of the first draft were ruled:

- **Q1, a zoom change during a transition**: it finishes at once, its end
  value, `transitionend` with the full duration; the same move as born
  finished (§ 6).
- **Q2, allocation**: the timeline's way (one allocation per record per
  layout, only while there are records); a tick allocates nothing, and
  T2's As built states the allocations one layout makes for N records.
- **Q3, the order of one frame's events**: the spec's composite order for
  all four types (§ 7).
- **Q4, `transition: opacity -1s`**: Chrome's reading, the negative time
  is the delay (§ 9).
- **Q5, N2's test**: per document, ruled with the T2 review (§ 6): a
  pending inline write is RESTYLE in a document that has declared a
  transition anywhere. The per-element test first ruled missed the
  write-read-then-name idiom.
- **Q6, which layouts compare**: the caller says (§ 6), sheets as § 6's
  "the parser's and a script's" says.
- **Q7, animated properties**: not compared on either side (§ 3); the
  ending-animation edge booked (§ 12).
- **Q8, `CSSTransition`**: built, as T4, last.
- **Frames** (Chris's ruling, on top of the review): transitions work in
  frames, not only described there: a frame's own timeline, box, events
  and window, its own style change events (§ 6, Frames), proved in T2 and
  T3 (§ 13).

## 15. As built

### T1, parse and compute

- **libgarb** (`props.c`, `values.h`, `cascade.c`): the five longhands sit
  in `garb_prop_t` right after the animation longhands. They and
  `will-change` are what `garb_prop_animatable` calls not animatable, so
  no animation sets them (`motion.c` `animatable`) and no script's
  keyframe reads them (`webanimation.c` `animation_props`); the range
  `GARB_ANIMATION_NAME..GARB_TRANSITION_BEHAVIOR` is, but for
  `animation-timing-function` (a keyframe's own easing), what no
  `@keyframes` keyframe keeps (`garb_key_dropped`).
  `transition-property` is a list of STRING names, `prop_spelling` giving
  a known name (an alias included) in the table's
  spelling and any other as written, or `all` as a keyword, or `none`
  alone. The shorthand is `transition_one` (parts in any order, each once,
  the time rule of § 9) and `transition` (the five lists).
  `-webkit-transition`, `-webkit-transition-property`,
  `-webkit-transition-duration`, `-webkit-transition-timing-function` and
  `-webkit-transition-delay` are aliases.
- **libflow**: `flow_style_t.transitions` is `flow_transitions_t`, the five
  lists each at its own declared length (a reader cycles them, as Chrome's
  computed lists do, s07), and `runs`, set in `finish()`: some item's name
  is not `none` (the initial list is `all`; an unknown name counts too, so
  the flag may say yes for names that name nothing) and has
  `max(duration, 0) + delay > 0`, the lists cycled to the names' count.
  That flag is the one test § 10 promises T2's style pass for an element
  with no live transition record; an element with one is visited whatever
  its new style says, since a style that names no transition cancels it
  (§ 5, rules 3 and 4a). The style is
  1512 bytes (was 1448). `style_copy.inc` copies and compares the lists
  like every other list; `computed.c` writes the five longhands.
- **libdom** (`view.c`): `getComputedStyle(...).transition` is written from
  the five computed texts, an item at a time (`transition_value`, Chrome's
  rule from § 9: the lists cycled to the property count, a part left out
  when initial, the duration kept when a delay follows, `all` left out when
  anything else is written).
- **Booked** (DEBTS.md): a time written as `calc()` is invalid (Chrome
  reads it); a computed `step-start` reads `steps(1, jump-start)` (Chrome
  writes `steps(1, start)`). Row 613 now lists `transition` among the
  shorthands written out.
- **Proved by**: the garb host suite (`declarations.txt`'s Transitions
  section, the keyframes page that drops transition longhands); libflow
  `--computed` (the computed lists, the heir's initial values, and every
  case of `runs`); libflow's restyle cases (a kept style's lists copied, a
  change of delay alone not taken for no change); the DOM host suite
  (`test_dom_view.inc`'s captured shorthand cases, `test_dom_modern.inc`'s
  `CSS.supports` and accessor facts, u31 and u32). motion.html's lines were
  not run: they need yonder in QEMU, and the facts they check are the host
  cases above. Mutants are written, not run: `test_garb_mutants.py`'s
  Transitions block and `test_dom_mutants.py`'s `view` set.
- **What it costs** (§ 10's first reading; host, `-O2`, no sanitizers,
  800x600, `f_style_build` and `flow_layout`, the median of 20 a round,
  five rounds interleaved before and after on one fenced CPU; the minimum
  and the median of the rounds, in µs):

  | Page | Style, before | Style, after | Layout, before | Layout, after |
  |---|---|---|---|---|
  | lamplighter | 34 / 35 | 35 / 36 | 126 / 128 | 127 / 131 |
  | js-bench-startup | 529 / 546 | 533 / 572 | 9425 / 9549 | 9553 / 10241 |
  | 3000 elements, no transition | 3845 / 4452 | 3860 / 3921 | 12013 / 13386 | 11790 / 12145 |
  | `div,p,span{transition:all 0.2s}`, 3000 elements | 2657 / 2789 | 3628 / 3734 | 10364 / 11314 | 11707 / 11914 |

  A page without transitions is within the noise. The last page costs
  about 0.3 µs a styled element for five lists, what any declared list
  longhand costs (it lands beside the 3000-element page, which declares
  one inherited colour); before T1 its `transition` was dropped unread,
  which is why it was the cheaper page then. Comparing styles at a change
  is T2's, and is measured there.

### T2, transitions run

- **libgarb** (`props.c`): `garb_prop_longhands` names the longhands a
  property name stands for, a shorthand's every one and an alias's
  standard one, which is how a `transition-property` item names
  longhands (`transition.c` `named_items`).
- **libflow**: `transition.c` is § 5 for one element at one style change
  event (`f_transitions_change`): each record's fate and what starts,
  the lists cycled to the names' count, `all` naming every animatable
  longhand. The records live on the timeline (`motion.c`): a record with
  `transition` set, kept in the timeline's map of transitions by element
  and carried from timeline to timeline as a CSS animation's is; the
  before-change and after-change styles of one element's change are one
  block (`FTransitionStyles`), copied with their lists and shared by the
  records that change started, so a record outlives the trees. A pending
  or running record is an `FAnimation` of two keyframes, the block's two
  styles, first in its element's `FMotion` (`ntr`), so it is drawn, laid
  out and ticked in place as a CSS animation of the same longhand is, and
  `getComputedStyle` reads it. A finished or cancelled record is not one.
  The step is `style.c` `transitions_step`, run for an element whose
  style has `runs` or which has a record: the before-change style is the
  tree on screen's style for the element with each record's value at the
  layout's time laid in (`f_transitions_before`; a finished record's end,
  since the tree may hold a value from before it, but not an outdated or
  superseded one's, § 5 rule 2), the after-change style
  the element's computed one, and what an animation sets is not compared.
  `flow_env_t` gains `transitions_from` (the tree on screen, given for a
  style change event), `animations_off` (each start born finished,
  each running one finished at once) and `transitions_finish` (a zoom's
  finish at once). `flow_timeline_ready` gives every pending record the
  frame's time as its start; `flow_timeline_settle` marks the cancelled
  and the finished seen, and the next layout leaves them out;
  `flow_timeline_transitions_due` says when they next owe a frame;
  `flow_timeline_transition_counts` and `flow_timeline_transitions_live`
  are the reading's. `same_value` answers from the bytes each longhand's
  copy writes when they are equal (`spans_found`), which is every answer
  for an element that did not change.
- **N2 and N1** (`pending.inc`, `restyle.inc`): § 6 as written. A
  pending inline write is RESTYLE in a document whose cascade has read a
  transition declaration (`garb_cascade_declares_transitions`, libgarb's
  `read_decl`); N1 declines a restyle in place over an element whose old
  or new style names a transition or which has a record, as `motion`.
- **yonder**: every layout of a Page is a style change event, handed the
  tree on screen, but a zoom's (which finishes what runs) and one made
  while a sheet the parser named has arrived since the last layout
  (`Sheet.parser`, `kept_ready`, `Page.parse_over`, `parser_fresh`). Each
  Page's timeline, the page shown's and each frame's, is served at the
  display's frame: `transitions_next` in the frame plan,
  `transitions_ready` before the update steps, `transitions_settle` after
  them. Animations off sets `animations_off`. The reading's
  `transitions:` line gives the page's counts and its frames' apart,
  then the animation layouts and ticks made while their Page held a live
  transition, and the longest such layout.
- **Found while judging the page by eye, and fixed**: a ticking element's
  tree on screen holds its last tick's value, so the layout at a
  transition's end compared from that value and started a smaller
  transition to the same end, again at each end (a tail that crept; an
  80 ms fade took over 200). The before-change style now takes a
  finished record's end (the case "a layout past the end starts nothing").
- **Booked** (DEBTS.md): § 12's rows, and one for the block's two whole
  styles (below). The row "There are no CSS transitions" is now "CSS
  transitions send no events" (T3).
- **Proved by**: libflow `--transitions` (96 checks: § 5's rows as
  layouts at given times, a frame's own timeline and its box change, the
  parent's untouched, a frame laid out late at its clock), `--motion`,
  `--restyle` (N1's two declines) and the graft's pending cases (N2's
  four); the yonder host and the scripts host's frames; the frames door
  suite. `tools/pages/transitions.html` with `transitions-frame.html`,
  over HTTP with frames on, judged by eye in QEMU: with animations on,
  every row moved as written, the frame's box by its own script, by the
  parent's and by the parent narrowing the frame (its `50vw` box); with
  animations off, everything at its end, the frame's too, every
  transition counted born finished (that run was made before the fix
  above; the tree on screen already holds a born finished record's end,
  which is what the fix lays in). motion.html's `opacity on the way`:
  `310: 1, 340: 1, 500: 0.534` beside Chrome's `1, 0.576, 0.4`; on that
  page in QEMU yonder's timers fire about 80 ms late as it loads (its
  `class added later` line says `added @380` for a 300 ms timer), so the
  class came late and the reads with it. A page of its own, the class
  added by a timer and read by timers after it, read `16: 1, 22: 1, 41:
  0.806, 64: 0.57, 105: 0.409, 207: 0.4` for the same 80 ms fade: started
  at the frame after the change, ended on time.
- **What it costs** (host, `-O2`, no sanitizers, 800x600; the minimum
  and the median of five rounds interleaved before and after on one
  fenced CPU, in µs; before is T1's tree):

  | Page | Style, before | Style, after | Layout, before | Layout, after |
  |---|---|---|---|---|
  | lamplighter | 36 / 37 | 35 / 36 | 130 / 133 | 129 / 130 |
  | js-bench-startup | 535 / 553 | 535 / 554 | 9258 / 9471 | 9238 / 9510 |
  | 3000 elements, no transition | 3796 / 3948 | 3727 / 3824 | 11331 / 11904 | 11136 / 11652 |
  | `transition:all 0.2s`, 3000 elements | 3652 / 3736 | 3492 / 4762 | 11398 / 11600 | 11047 / 14447 |

  Nothing that is not a style change event costs more (the last row's
  medians are one noisy round; its minimum is lower). A style change
  event, on `div{transition:all 0.2s}` pages (layout, median of nine a
  round, three rounds, the quiet two given):

  | Change | Layout, before | Layout, after | Allocations, before | after |
  |---|---|---|---|---|
  | a class on all of 1000 starts 1000 | 2.5 ms | 15.1 ms | 79 | 8163 |
  | nothing, 3000 elements, whole layout | 8.8 ms | 26.3 ms | 164 | 239 |
  | nothing, 3000 elements, restyled | 9.1 ms | 9.1 ms | 186 | 186 |
  | a class on 1000 of 3000, restyled | 5.5 ms | 21.4 ms | 183 | 8268 |

  An element whose style is copied (a script's change elsewhere) is not
  compared; one restyled with `all` compares every animatable longhand,
  about 6 µs an element. A transition started costs about 8 allocations
  an element, whatever how many of its longhands start: its block's two
  styles copied with their lists, and its records. That copy is the row
  "Starting a transition copies two whole styles".
- **N2's count**: the reads N2 answers without a restyle are unchanged on
  every page that declares no transition, by construction: the graft's
  sweep reads each of `tools/pages`' pages without `transition` in its
  text and finds the document mark set on none, and every new RESTYLE
  answer needs it.
- **The T2 review's fixes** (one commit on T2's branch): the after-change
  style inherits from the parent's after-change style (`FMovedDown`, § 3:
  under an infinite parent colour animation a child's transition starts
  0 times in 60 frames, and frames 31 to 60 allocate no more than the
  same page whose child transitions another longhand); a layout that
  compares nothing outdates the finished records whose end it changed
  (§ 6, the zoom's and the parser's sheet's cases); the settle follows the
  frame's update steps (§ 7); N2's test is the document's (§ 6, the
  forced-read idiom at Chrome's values); rule 1's test of a finished
  record went, since the before-change style already holds its end and an
  outdated record must not block a start; `f_props_differ` went, having no
  caller. Cases: libflow `--transitions` gained the inherited shapes, the
  two outdating shapes, the coordinated lists (a longhand named twice, a
  shorthand named, names past the durations and delays), a second
  reversal, a finished record superseded by a change before its frame
  (dropped then; T3 keeps it until a step has listed its end), a
  seen cancel dropped, and the frames case now lays the parent and the
  frame out in turn through one environment; the scripts host gained
  `tools/test_yonder_transitions.inc` (`YONDER_TRANSITIONS_ONLY=1`): a
  zoom, a parser's sheet and a script's sheet, the frame that readies and
  settles, a turn short of the update steps, the forced-read idiom, and
  the document's mark across a rebuilt cascade.
- **Codex's first round on T2** (one commit on T2's branch): an
  `@import` a rebuild's table takes over with the parse the replaced
  table had ready is no parser's sheet arriving (`Sheet.kept_ready`, set
  in `sheet_fetch`'s reuse, which is how an import is taken over: a
  `style` or `link` already had it from `sheet_add`); a length while its
  font size moves is not compared (§ 3, the conservative rule, chosen
  because the computed style cannot say which lengths were in `em`: an
  exact answer would need a dependency walk through inheritance,
  `calc()`, keyframes and `var()`); and what an animation taken off since
  showed is not compared (§ 3). Cases: the scripts host's parser sheet
  with a landed `@import`, a rebuild and a class change that transitions;
  libflow's animated font size above (no start in ten frames, the `em`
  width following it, a font size of its own in `px` unmoved), a
  transitioning font size above (its own transition only, the width
  following it, nothing at its end), a colour animation taken off one
  level and two levels up, and a font-size animation taken off.
- **Codex's second round on T2** (one commit on T2's branch): a longhand
  is kept from the comparison only while an animation supplies it (§ 3,
  `FMotion.effect`, `f_motion_in_effect`), which needs the CSS
  animations' records on the layout's timeline before the transitions'
  step (`animate` makes them first now); what motion above moves reaches
  an element for the longhands it takes from its parent, `inherit` on one
  that does not inherit included (`moved_inherit` keeps them,
  `moved_join` carries every longhand); and a record at either end lays
  its stored value (`f_transition_value`, `f_value_take` copies the value
  whole). Cases, libflow's: a finished fade with no fill, the same
  filling forwards, a delay not yet begun with no fill and filling
  backwards, an ancestor's finished colour animation; a child taking a
  transitioning opacity by `inherit` (one start, following it) with a
  grandchild that does not, the same under an animated opacity (none); a
  colour going to `currentColor`, a rotation going to a translation (with
  no delay, a delay, a negative one, and born finished), each one start
  over its whole run and no frame owed after.
- **Codex's third round on T2** (one commit on T2's branch): a length in
  `rem` follows the root's font size, so motion of that one keeps every
  longhand that may hold a length out of the comparison below the root
  (§ 3, `FMovedDown.root_font`); an animation put on over a running
  transition of the same longhand shows at once, as Chrome's does (§ 3,
  t5 o01), which needed no change and has a case; and the start beneath an ancestor's
  running transition, one layout old, is booked (§ 12, DEBTS.md row).
  Cases, libflow's: a root animating its font size over a body in `px`
  (no start in ten frames, a `10rem` width following to 200px), a root
  transitioning it (its own transition only, the width following, nothing
  at its end), a still root (a `rem` width's change transitions), and the
  t5 o01 numbers (0.76 before, 0.2 at once and after the end, the
  transition live until its end).
- **Mutants**: `tools/test_transitions_mutants.py`, breaks (the review's
  and the three Codex rounds' fixes included) of transition.c, the
  step, the records and their clock, N2, N1, yonder's style change events
  and its sheets, every anchor found once.
  `test_motion_mutants.py` and `test_web_animations_mutants.py` have
  their anchors moved where T2 changed the lines. Run after the review,
  T2's 72 across the three: the survivors gained cases (a sheet landing
  over a running transition retargets from its value then; an item of no
  time beside one with time starts nothing, Chrome t14 p03; animations off
  keep a CSS animation's record, which runs on from its start when they
  come back on), four breaks' texts were made to build, and one was
  dropped as equivalent: an outdated record a later layout keeps has its
  end equal to its element's value there, so laying it changes nothing.
  Two survivors were no missing case but a rule: leaving out what an
  animation above supplies, or a length while the root's font size
  moves, on the AFTER side changed nothing the cases could see, because
  the shown side left the same longhands out at every frame after; the
  one layout they decided alone was the put-on, where they kept the
  child from starting. Chrome starts it, so the ruling was to match.
- **The put-on ruling on #921** (one commit on T2's branch): what an
  element takes of an animation above changes like any other value at a
  style change, put on (Chrome t14 p01, p02, p09) or taken off (p07,
  p12), and the animation's time moving starts nothing (§ 3,
  `FMovedDown.attached`, `f_motion_attached`, `FTrChange.held`); a live
  record is left as it is when an animation arrives above it (p06), and
  what the element's own animation supplied is never compared (p05, p08),
  which the shown element's own effect now decides alone, so the break
  that removes it is a catch again (the cases p07 beside p08 tell the
  two apart). Lengths under a font size whose motion on screen has
  ended since are `stale` rather than left out (`FTrChange.stale`). Divergences written
  in § 12: a font-size animation taken off above (p10, p11), an
  animation whose first value is the child's own (p04), and a brief one
  ending with no fill over the put-on's record (p13). Cases, libflow's:
  colour put on and taken off, two levels up with and without a
  transitioning parent between, its own taken off, a first value the
  child's own, a delay ending, a brief animation ending, a running
  record left, a font size put on and taken off (and taken off while its
  length runs), a length's record left under a font size put on, a font
  size's delay ending above and the root's, its own font size's
  animation (p14), and the root's put on and taken off under `rem`.

### T3, events

- **The host lists its transitions to libdom** beside its CSS animations:
  `os64_dom_css_animations_t` gained `transitions` and `transition_at`,
  which give an `os64_dom_css_transition_t` (the element, the longhand,
  the state, `settled`, whether it has a start, when the style change
  made it, its start, delay, active duration and cancel time) in
  composite order. yonder answers from the Page whose document the
  binding serves (`css_transitions_count`, `css_transitions_at`), so a
  frame's binding lists the frame's records alone. libflow's
  `flow_motion_anim_t` says which records are transitions (`transition`),
  and yonder's reading names one "a transition": a transition's name is
  its longhand's, not NUL-terminated.
- **libdom's step** (`webanimation.c`): `tr_step` runs inside `css_step`
  before the CSS animations, in the same loan of the host. Its seen table
  (`DWaTrSeen`, the phase each record was last seen in) exists only while
  `tr_listening` hears a listener or handler for one of the four types or
  `webkitTransitionEnd`; `tr_events` applies § 7's phase table and queues
  each event at its scheduled time through the CSS animations' queue,
  sorted stably by time and dispatched with `TransitionEvent`'s
  prototype. The host keeps every record until a step has listed it
  finished or cancelled, so a seen record gone from its list, last seen
  before or active, is the host's fault: counted
  (`os64_dom_transitions_unlisted`, the end of yonder's `transitions`
  reading line, whose expected number is 0) and sent its cancel at the
  step. A record the change made finished (animations off) sends its run,
  start and end at the change's time, so a later change's come after
  them. `css_due` asks for a step at
  once when listening begins, the host's records change, or a record waits
  for its start, and otherwise at the next boundary a seen record crosses;
  `keep_restless` refuses a window's keep while the table holds a record.
- **The handlers** came with the names slice (§ 13): the four
  `ontransition*` on elements, documents and windows, `TransitionEvent`,
  and the legacy types.
- **Chrome's order, captured** (t3, `captures/t3-chrome.json` in the
  kit's transitions folder, o01 to o17, real time, 127.0.0.1): ends in
  tree order and by code point (o01 to o05, o16); runs and starts in an
  order of Chrome's own that changed between loads (o01 to o03); a
  retarget's cancel before the new run (o06, o15); a transition's run and
  start before an animation's start, its end before the animation's end
  (o07, o08); a listener's change running at the frame after the end
  (o09); `display: none` and removal cancelling at 0.1 and 0.083 (o10,
  o11); a 150 ms delay's run a frame after the change and its start 150 ms
  later (o12); a -100 ms delay's run and start at 0.1 (o13); a delay past
  the duration sending nothing (o14); the legacy name heard as a
  `TransitionEvent` (o17). `test_dom_webanimation.inc`'s `wa_tr_events`
  pins the ends' order, the retarget, the delays, the cancels and born
  finished, and the order beside a CSS animation as yonder sends it.
- **Cases**: libdom `--web-animations` gained `wa_tr_events`,
  `wa_tr_seeding` and `wa_tr_legacy`; the frames door suite sends a
  frame's run, start and end in its own realm with nothing in the
  parent's, and refuses a kept window while its table holds a record
  (`door_keep_transition_cases`); the scripts host's
  `transitions_event_cases` lays out a page whose listeners log: nothing
  sent by a layout, run and start at the frame, the end at its frame, a
  listener's change starting the next at the frame after, `display: none`
  cancelling, a reversal half way (between frames, and by a timer in a
  frame's turn), and born finished sending run, start and end in one
  frame.
- **WPT `css/css-transitions`** is fetched (`tools/wpt_fetch.sh`) and its
  expectations written: 677 passes of 3176, the required ones
  `TransitionEvent`'s interface and handlers and T1's parsing. The event
  pages time out (§ 12, the row for a style changed before the page is
  first shown, and the runner answers no display frame).
- **By eye in QEMU** (frames on): `transitions.html` prints what each
  row heard and, at 7 s, every event of the cycle in order. The reversal
  hears run and start, its cancel at 1.2 s with the elapsed time the new
  record's end then gives (1.04 and 1.04), run and start again; the fade
  its end at 4.0; the cancel row its cancel at 2.1 s; two longhands and
  `all` one record each, cancels at the cycle's restart before the new
  runs; `transition: none` nothing. The frame's counter heard its own
  document's events (r24 s24 e11 c12), and the page heard none of them.
  With animations off every row heard run, start and end in one frame
  and no cancel (the frame r24 s24 e24 c0).
- **The settle moved to the step** (§ 7), found by eye in QEMU: on
  `transitions.html` the reversal row heard the new record's run before
  the old one's cancel, and the cancel's `elapsedTime` (1.15) did not
  match the new record's end (1.00). The reversal was laid out by the
  turn's rendering step after that frame's update step, the settle at the
  turn's end marked the cancelled record reported though no step had seen
  it, a layout dropped it, and the next step sent it as a record gone
  unseen, at its own time. The scripts host's "reversed in a frame" case
  holds it (it fails with the settle at the turn's end).
- **A fix beside it**: libos64's `%.*s` read up to the precision and
  no further (`fmt.c`; it measured the whole string first, which ran off
  the end of a transition's unterminated name in yonder's reading, under
  ASan in the WPT run), with cases in `tools/test_fmt_host.c`.
- **The architect's cold read** held every route against one rule: a
  record's events are owed until a frame's update step has listed it in
  the state it is in (§ 8). The settle runs only after a step that did not
  lay its document out (`Page.tree_given`, § 7). A finished record a
  change or its element's going superseded before a step listed it is
  kept, laying nothing, and sends its end before its replacement's events
  (§ 5 rule 2, `F_TR_OUTDATE`; a change no longer drops a record); a born-finished
  record's events are scheduled at its change, so two changes before one
  frame send each one's whole, in turn. libdom's path for a record gone
  from the list became a counted tripwire (`os64_dom_transitions_unlisted`,
  the end of yonder's `transitions` reading line). The first step that
  hears a listener seeds by id, not by time: every step keeps the highest
  id it listed (`wa_tr_listed`, the window keep's commit setting it back
  for the new document), and a record above it is heard from idle, so a
  `requestAnimationFrame` callback that adds a listener and makes a
  change in the frame's own millisecond hears the run and start. The
  turn's settle asks a Page's timeline for records before it asks the
  binding whether a step is owed (`s_tr_owed_asked` counts the questions),
  so a page with no transition pays a count a frame. A negative delay's
  cancel carries the active time it reached (§ 7, Chrome t5 and t6), and
  where Chrome's start time differs from yonder's is § 12's row. Cases:
  libflow's superseded record kept, laying nothing, and an element hidden
  just after its end; the scripts host's change after the end and before
  the frame, the element hidden then, the covered window, animations off
  with two changes in one frame, a listener's read in a step, with frames
  off and in a frame's document (`frames_motion_transition_events`), the
  `requestAnimationFrame` callback, a page with no transition asked
  nothing in twenty passes, two records of one property cancelled between
  two frames, and a negative delay taken away and hidden; the DOM host's cancel listed a
  step late before its replacement's run, the superseded end before its
  replacement's run, two born finished in turn, the tripwire counting one
  dropped running, and seeding by what a step listed
  (`wa_tr_seeding_listed`). The keep's reset has no case of its own.
- **Mutants written, not run**: `tools/test_transitions_mutants.py`
  gained 21 breaks of the step, the seen table, the scheduling, the sort,
  the keep, yonder's listing and its settle, and the cold read's breaks
  of the superseded record, born finished's times, the tripwire, the
  seeding and the settle's order (97 in all), every anchor found once.
  `test_web_animations_mutants.py` has its anchors moved where T3 and the
  T2 review changed the lines; 15 of its anchors, and 48 of
  `test_motion_mutants.py`'s, were already stale where this branch began
  and are left as they were.

### T4, `CSSTransition` in `getAnimations()`

- **The host hands libdom the record's clock** as a CSS animation's is
  handed: `os64_dom_css_transition_t` gained `paused`, `hold_ms`, `rate`
  and `easing` (the timing function as the computed style writes it,
  `flow_easing_text`, libflow's own serializer), from libflow's
  `flow_css_transition_t`, which gained the same. `started` is
  `tr_started`: a record cancelled while pending has no start, and one a
  script holds keeps the one it has.
- **libflow drives a transition's record** (`flow_timeline_drive` →
  `tr_drive`): the script's clock from then on, out of PENDING with it,
  `flow_timeline_ready` and the frame leaving it alone. A canceled clock
  is a cancel at `start_ms` where the local time had reached `hold_ms`:
  CANCELLED there with `canceled` set (the tree built before applies
  nothing from then on), wherever that is (t15 s05 to s07). Every
  cancel, the style's and the script's, goes through `tr_cancel`, which
  keeps a held or re-rated clock as the local time it had reached, from a
  start at rate 1, so `transitioncancel`'s elapsed time is read the one
  way. `flow_timeline_transitions_due` owes no end to a held clock or
  one run back.
- **libdom's `CSSTransition`** (`webanimation.c` § CSS transitions):
  `tr_wrap` makes it on first sight of a relevant record (pending, or
  running short of its end, or running back) and `css_find` finds it
  again by the record's id; `getAnimations()` lists the transitions
  first, in the host's composite order. One whose record the host has
  cancelled is cancelled (`css_vanish`) after the host's loan, since a
  cancel may run a page's getter; `css_vanish` leaves a finished one
  finished. Its cancel keeps the current time it had (`css_cancel_local`),
  which `css_push` sends with the time of the cancel. The step's seen
  table reads the clock it is handed (`tr_seen_local`, `tr_when`), so a
  held transition sends its end when a script moves it there and a rate
  moves when it is sent. `transitionProperty` answers the longhand, and
  `animationName` refuses a `CSSTransition`, on a prototype of its own
  (`wa_tr_prototype`).
- **Found by the window case**: a script's cancel followed at once by a
  read of the style laid the element out against the tree on screen,
  which still showed the value the record had reached, and so started a
  second transition from there (the log read `idle:120px:1`, then a
  second run and start). § 3's rule since: a record a script cancelled
  lays its end into the before-change style of the first layout after
  the cancel that meets its element, unless a newer record of its
  longhand (a larger id) is kept, which the libflow cases pin both ways,
  the older record before the newer in the chain and after it.
- **Chrome's answers, captured** (t7, `captures/t7-chrome.json` in the
  kit's transitions folder, g01 to g10): § 7's subsection cites each.
- **Cases**: libdom `--web-animations` gained `wa_tr_objects` (the
  order and the same objects, the timing, the drive, pause, seek, finish,
  cancel at the time reached, finish then cancel, the host's cancel
  turning its object idle and the new record's object pending); libflow
  `--transitions` gained `transition_driven_cases` (held at 0 out of
  pending and owing no frame, the script's start, a pause and a seek
  shown at once, a rate's end, a cancel where it had reached carried
  through a layout and counted, a restyle at the cancel starting
  nothing, a newer record speaking over the cancelled one, a cancel past
  the end finishing, a pending one cancelled with no start, the style
  cancelling a held one where it held); the scripts host's
  `transitions_object_cases` runs a page whose timers pause and cancel
  the `CSSTransition` in the window loop.
- **WPT `getAnimations.html` stays excluded**: the WPT runner opens no
  display frame, so no update step runs there and the page times out
  before its "Triggers a style change event" test. Its proof waits on the
  runner's display frames, the change on `opus/wpt-frames` (PR #926)
  (DEBTS.md's row for the exclusion).
- **Mutants written, not run**: `tools/test_transitions_mutants.py`
  gained 28 breaks of the drive, the cancel, the before-change rule, the
  hand-out, yonder's copy and libdom's object, clock and cancel (125 in
  all), with the T2 and T3 anchors T4's lines moved put back where the
  lines are now, and one name made unique; every anchor found once. No
  other mutant harness has an anchor T4's lines moved.

### T4, the cold read

A cold reader's eight findings, each answered on the T4 branch.

- **A cancel's end is laid once**: a script's cancel, then a change of
  the longhand under `transition: none`, then the transition back on,
  started a second transition from the cancelled record's end. The end
  now goes into the first layout after the cancel that meets the element
  (`cancel_met`, carried with the record; § 3), Chrome t13 r08.
- **A clock run back sends its end**: the seen phase is `garb_clock_at`'s
  with the clock's direction (`tr_clock`), and `tr_seen_next` dues the
  boundaries it places both ways; a crossing is dated by the clock it
  ran on (`tr_crossed`). § 7's phase table and the note under it.
- **A clock is asked as it stands** (Codex's round 3; Chrome t15,
  `captures/t15.html` in the kit's transitions folder, s01 to s04): a
  cancel is judged on the clock as it stood at the cancel, its
  `CSSTransition`'s when it has one (s01); a transition is over only past
  its end while it does not run backwards, one rule in libgarb
  (`garb_transition_over`) that libflow's `tr_state` and libdom's listing
  and relevance ask (s02; s04, restyled there, its `CSSTransition` goes
  idle and sends nothing); a crossing is dated no later than the step
  (s03). Cases: libdom `--web-animations` `wa_tr_script_clocks`, the
  libflow case "run back past its end", the window's probe of the same.
  DEBTS.md holds what is left: the ending a cancel finds owed is dated
  on the clock last seen, and a crossing a forward seek jumped is dated
  at its clock's time rather than at the seek.
- **A script's cancel always cancels** (Codex's round 4; Chrome t15 s05
  to s08): `tr_drive` asks nothing of the clock at a cancel, so one a
  script finished, sought past its end or ran back past its start is
  CANCELLED where it had reached, and § 7's table decides from the phase
  the step before saw whether its `transitioncancel` is sent; its elapsed
  time is not held at the duration (`tr_active_at`). Cases: libflow's
  "a cancel at its end" and "run back past its end" cancels, libdom's
  `wa_tr_script_clocks` (s05, s05b, s06) and its finished-then-cancelled
  case (s07). DEBTS.md holds s06b's negative elapsed time.
- **The host's finish finishes the object**: `tr_listed` keeps each
  listing's state and whether its clock had ended, `tr_settle` finishes
  the object once a listing says finished, and `css_vanish` leaves an
  object whose record ended alone. A transition run back to its start
  then restyled stays `finished` and sends no cancel (t13 r07, the
  architect's ruling); Chrome's counting it completed is a DEBTS.md row.
- **Text**: § 7's pending start, `flow.h`'s carry, `dom.h`'s easing size
  (it has room for the longest text the computed style writes: the
  parser holds a `cubic-bezier()`'s y to `GARB_EASING_Y_MAX`, so no
  number is written out digit by digit, and `linear()` is not read),
  WEB_ANIMATIONS.md's "relevant", `wa_replaceable`'s comment, and the
  WPT exclusion's reason.
- **Chrome's answers, captured** (t13, `captures/t13-chrome.json`, r01 to
  r08): a rate's end, each direction row of the phase table, the host's
  cancel of one run back, and the cancel then reset.
- **Cases**: libdom `--web-animations` gained `wa_tr_rates` (r01 to r07,
  and a rate's start at half its delay) and `wa_tr_host_finish`; libflow
  `--transitions` the cancel then reset; the window the longest curve,
  handed on whole.
- **Mutants written, not run**: `tools/test_transitions_mutants.py`
  gained 14 (139 in all), with the anchors this round moved put back
  where the lines are now; every anchor found once.

### T4, Codex's first round

Two findings, both real, answered in one commit on T4's branch.

- **A cancel is judged at its time**: the step finishes an object by its
  own clock before it looks at the transitions, so a transition the style
  cancelled short of its end and the step saw only past it read
  `finished`, and `css_vanish` kept it. The object's finish now counts
  only when its clock had reached its end, or its start run back, by the
  record's cancel time (`finished_by`, `css_tr_cancel`), and the events
  judge the seen clock at that time too (`tr_ended_by`): cancelled at 90
  of 100 and looked at at 112 goes idle, its promise rejected, with its
  `transitioncancel`; ended at 100, cancelled at 105, looked at at 112
  stays finished with its `transitionend` (`wa_tr_late_cancel`). r07's
  case is the second kind.
- **The before-change value reads the clock as it is drawn**: a
  transition's progress for a retarget took the delay's end as forwards
  whatever the clock's direction, so a clock held there running back drew
  the start value and handed the replacement the end. The record's timing
  is now one function (`tr_timing`) that both the drawn animation and
  `tr_progress` take, through the same `clock_at` with the clock's
  direction and the same easing of the interval; libflow `--transitions`
  gained the `steps(1, start)` case and a retarget mid-run on a clock run
  back.
- **Mutants written, not run**: 6 more, 3 re-anchored (145 in all); every
  anchor found once.
