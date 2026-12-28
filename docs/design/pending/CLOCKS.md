# Clocks: a page's timeline, an event's time, a frame's origin

Every time a script reads in milliseconds (`performance.now()`, an event's
`timeStamp`, a requestAnimationFrame argument, a mark's `startTime`) is a
DOMHighResTimeStamp: milliseconds after its document's TIME ORIGIN, floored
to 100 microseconds. A page compares them with each other, so they have to
share one timeline. This is the design of that timeline in libdom and
yonder: which clock it reads, where its origin is, and which instant each
script-visible time names.

The slices:
- **K1** (§§ 3, 4): every script-visible time on its document's timeline,
  through one function; an event stamped at the occurrence it signals.
- **K2** (§ 5): a frame's origin and navigation entry, from the script's act
  that began the navigation.

---

## 1. The standards, and where Chrome departs from them

**HR-Time** § 4: in a Window the time origin "represents the time when
navigation has started"; a *relative high resolution coarse time* is the
duration from the global's time origin to a time coarsened to "100
microseconds, or a higher implementation-defined value" (5 µs when
cross-origin isolated, which yonder never is). § 7.1: `now()` is that
relative time for the current global.

**DOM** § 2.5: an event's `timeStamp` is "the relative high resolution
coarse time given time and event's relevant global object". A constructor
passes **now**, so a script-made event is stamped at its creation on its OWN
realm's origin. *Create an event* passes "the time of the occurrence that
the event is signaling"; the note's example is a platform input event's
timestamp. A person's input carries the input's own time.

**HTML** § 7.2.2.6: a window's time origin is its *Document's* load timing
info's navigation start, so the origin belongs to the document, not to the
Window or the realm. § 7.5.1, *create and initialize a Document object*:
step 15 sets the navigation start to the fetch's start time; step 16, for a
document with no fetch (about:blank), to the coarsened shared current time;
step 10 reuses the initial about:blank's Window for a same-origin first
document.

**Navigation Timing 2**: the entry's `startTime` is 0 and `duration` is
`loadEventEnd`; `fetchStart` is the fetch's; the document members read the
document load timing; the unload pair reads a same-origin previous
document's unload, else 0. § 8.1's legacy `performance.timing` is the same
instants in epoch milliseconds.

Where Chrome 159 and the standards disagree (yonder follows Chrome, under
every agent: Chrome's answers are the ones pages were written against):

| Point | Standard | Chrome 159 | yonder |
|---|---|---|---|
| a message's `timeStamp` | when it is fired, at delivery | **at `postMessage`**: the stamp is the post +5.1 ms (after a 5 ms spin); the listener reads it at −15.4 against `now()` | at the post (K1) |
| `fetchStart` | the navigation's start, so 0 | after the origin by the hand-off: 0.7 ms on the top, 2.2–6.1 ms in a frame | when the request leaves (K2) |
| a frame's first document after its initial about:blank, same origin | a new document, its origin the fetch's start | the same Window and the same Performance, the origin unchanged: both began at the insertion | the same (K2) |
| a detached frame's `timing.navigationStart` | unchanged | 0 | unchanged: not copied (ruled 2026-12-21) |

## 2. What Chrome 159 does (captures)

Taken with Chrome for Testing 159, headless, on local pages. A person's
input was real input events sent through the browser's debugging protocol,
each twice: stamped now, and stamped 400 ms in the past through the input's
own timestamp.

**`timeStamp` minus `now()` read in the listener:**

| Event | Result |
|---|---|
| `new Event` at its creation | 0 |
| `new Event` dispatched 20 ms later | −20.1 |
| `new MouseEvent`, `createEvent` | 0 |
| `element.click()`, a timer's `CustomEvent` | −0.1 |
| `message` | −15.4: stamped at the post |
| `DOMContentLoaded` | −0.2, equal to the entry's `domContentLoadedEventStart` |
| `load` | −0.1, equal to the entry's `loadEventStart` |

| A person's input | Stamped now | Stamped 400 ms past |
|---|---|---|
| keydown / keyup | −0.6 / −0.4 | −400.5 / −400.3 |
| `input` after a key | −0.3 | **−0.1**: its creation, not the key's |
| pointermove / mousemove | −0.7 / −0.7 | −400.9 / −400.9 |
| pointerdown / mousedown | −0.4 / −0.4 | −400.5 / −400.5 |
| mouseup / click | −0.2 / −0.2 | −400.3 / −400.3 |

**One input, one stamp**: pointer* equals mouse*, mouseup equals click.
What the input causes (`input`) is stamped when it is made.

**The floor**: `now()` and `timeStamp` both step 0.1 ms (the smallest step
over 400 events was 0.1000), and in 200 of 200 cases `new Event().timeStamp`
was at or below a `now()` read just after it.

**With frames**: a frame-made `new w.Event` reads 0 against the frame's
`now()` and −9.2 against the top's; a top-made event, dispatched into the
frame or not, +9.2 and 0; a message into the frame −0.5 against the frame's.
**An event is on the origin of the realm that made it, at the time of the
occurrence it signals.**

**A frame's origin** (milliseconds after the act named, against the top's
clock):

| Case | Origin |
|---|---|
| src set, then appended | the append +0.5; the same Window and Performance at its load |
| appended, then a 50 ms spin in the same task | the append +0.4, `fetchStart` 3.7 |
| cross-origin, appended, then a 50 ms spin | the append +0.9 (a new Window; still at the append, not after the spin), `fetchStart` 2.1 |
| first asked 500 ms after its load | the append +0.4: when it is first asked does not matter |
| src set again 100 ms after its load | the src set +0.4 |
| no src | the append +0.4, `readyState` complete at once |
| no src, asked at once, src set 300 ms later | the src set +0.4: the same Window, a NEW Performance, the old object's origin unmoved |
| srcdoc set, then appended | the append +1.8 |
| srcdoc set again 100 ms after its load | the srcdoc set +1.0 |
| srcdoc set while detached, appended 80 ms later | the append +1.1: a detached frame begins nothing |

**The origin is when the navigation that made the document began**, at the
script's act, synchronously. When the Window is made, or first asked for,
does not matter.

**Navigation entries** (ms after the document's origin):

| Member | top | addressed frame (300 ms server delay) | its initial about:blank, read at the append | no src | navigated again | cross-origin |
|---|---|---|---|---|---|---|
| name | address | address | "" | about:blank | address | address |
| fetchStart | 0.7 | 2.2 | 0 | 0 | 1.2 | 2.1 |
| requestStart | 1.3 | 2.7 | 0 | 0 | about 2 | 3.1 |
| responseStart | 1.8 | 303.3 | 0 | 0 | 202.4 | 303.7 |
| responseEnd | 2.1 | 345.4 | 0.2 | 1.8 | 202.8 | 304 |
| unloadEventStart/End | 4.1 | 0 | 0 | 0 | 204.8 | 0 |
| domInteractive | 8.8 | 346.2 | 0.2 | 1.8 | about 208 | 308.3 |
| domComplete | 9.1 | 346.5 | 0.3 | 1.9 | about 208 | 308.4 |
| loadEventStart/End | 9.1 | 346.5 | 0 / 0 | 1.9 | 208.3 | 308.5 |

`performance.timing` gives the same instants in epoch milliseconds, and
`domLoading` about 2 ms after `responseStart` (the parser's start); for a
frame with no src, `fetchStart`, `requestStart` and `responseStart` are 0
(unset). A detached frame's `now()` keeps ticking and its `timeOrigin` is
unchanged.

## 3. One timeline (K1)

**`d_performance_at(dom, at_us)` (libdom `performance.c`) is the page's
time**: the instant `at_us` on the host's microsecond clock
(`options.now_us`; yonder's is `micros()`, one clock for every binding in a
window and every window on the machine) as milliseconds after `dom`'s time
origin, floored to 100 µs, and 0 for an instant before the origin. Every
DOMHighResTimeStamp libdom hands a script takes its value from it, through
`d_performance_now` (the instant now) or with an instant of its own.

**The sweep** (every script-visible DOMHighResTimeStamp, read on
`opus/frame-window-kept`):

| Time | Clock and origin before K1 | K1 |
|---|---|---|
| `Event.timeStamp` | **the host's milliseconds since boot, whole milliseconds**: neither the page's origin nor its floor | `d_performance_at` of the event's instant (§ 4) |
| `performance.now()` | `d_performance_now` | right |
| requestAnimationFrame's argument | the frame's instant through `d_performance_at` (`d_web_animations_sample`) | right |
| `document.timeline.currentTime`, an Animation's `startTime` and `currentTime` | the same sample (`webanimation.c`) | right |
| a mark's and a measure's `startTime`, PerformanceObserver's entries | `d_performance_now`, or the script's own number | right |
| the navigation entry's members | the host's milestones, microseconds after the origin, floored | right (K2 owns where the milestones come from) |
| IntersectionObserverEntry.time | `d_performance_now` | right |
| VideoPlaybackQuality.creationTime | `d_performance_now` | right |
| ResizeObserverEntry | carries no time | — |
| the idle deadline | `timeRemaining()` is a duration; it carries no time | — |
| a media element's `currentTime`, an AudioContext's `currentTime` | the media's and the context's own timelines, which claim nothing about the page's | — |
| `AudioContext.getOutputTimestamp()`, `requestVideoFrameCallback` | not implemented | — |

The instant before the origin clamps to 0 because a time carried from
elsewhere (§ 4) may predate the document it lands in: an input taken while
the page was being swapped in, a milestone on a reused binding.

**A time read through another realm's function is on that realm's origin.**
A page may take its clock from a frame (`frame.contentWindow.performance.now`,
`new frame.contentWindow.Event(...)`) and use it for everything: each reads
the binding of the function's own realm, never the caller's. This holds
across the frame's load, a navigation and its removal (a removed frame's
clock keeps ticking, as Chrome's does).

## 4. An event's time (K1, as built)

`d_event_new_at(dom, ..., at_us)` (libdom `event.c`) makes every event, the
host's and a script's: its `timeStamp` is `d_performance_at(dom, at_us)`,
set once at creation, where `dom` is the realm that MAKES the event and
`at_us` 0 means now (read once, before the object is made). A constructor,
`createEvent` and every event libdom makes for itself pass 0.

**An instant carried in.** `os64_dom_event_t.at_us` (dom.h) is when the
occurrence the host signals happened; 0 is now.

| Event | Its instant |
|---|---|
| **a person's input** (yonder) | `input_us()`: the `micros()` read at the first DOM event made for the window's key or mouse event, shared by every DOM event that IS that input: key*, pointer* and the mouse* and click a sample makes (`pointer_coordinates`), and the mouse* and click yonder queues (`Input.at_us`) |
| what an input causes: `input`, `change`, focus and blur, `submit`, an implicit submission | made now: Chrome's `input` reads its own creation |
| a pointer cancel | made now: no input the person made |
| `load`, `DOMContentLoaded`, root and frame | the instant `page_mark` marked `loadEventStart` / `domContentLoadedEventStart` with, so the `timeStamp` equals the entry's member exactly |
| `message` posted inside a window (window or port) | the post's `d_host_now_us`, kept on the queued message (`DMessage.posted_us`); a port message down a lane from another binding, its arrival |
| `message` from another window, over the pipe | its arrival: the pipe carries no post time (DEBTS § Clocks) |

The input's instant is yonder's, not the kernel's: the window's event
carries only its enqueue tick (10 ms, and it drifts from `micros()` when
ticks are lost), so the wait in yonder's own queue is not in the stamp
(DEBTS § Clocks). It is read lazily, so a key or click that makes no DOM
event reads no clock.

**Cost** (a clock read is a syscall, about 365 ns on the P5): an event made
now reads once, as before. A click reads twice where it read five times
(one read for the press's pointerdown and mousedown, one for the release's
pointerup, mouseup and click); a mouse move once where it read twice; `load` and
`DOMContentLoaded` read nothing, taking their mark's instant; a message's
read moves from its delivery to its post. Nothing allocates.

**Invariants** (host cases):
1. `0 <= timeStamp`, and a `timeStamp` made now `<= now()` read after it:
   one clock, one floor (`tools/test_dom_platform.inc`, "clocks:").
2. A carried instant before the origin reads 0; one after it reads its own
   coarse time.
3. A `load`'s `timeStamp` equals its entry's `loadEventStart`.
4. A message's `timeStamp` is its post, not its delivery.
5. A time read through another realm's function, `now()` or a constructor's
   event, is on that realm's origin (`tools/test_dom_child_install.inc`).
6. One input's events share one stamp; what it causes is later
   (`tools/test_yonder_pointer.inc`, "pointer clock:").

## 5. A frame's clock (K2, as built)

**The origin is the script's act, heard inside libdom.** The act is what
only libdom sees happen; yonder meets the frame a pass later.
- **Connecting an iframe or setting its `src` or `srcdoc`.** While the
  cluster has a hook, each change to a document (libdom
  `browsing_context.inc`, `d_frame_act`, called by the document's listener)
  stamps the host's now, one clock read a change, on the record of the
  wrapper standing for each iframe it connected (shadow-including,
  addressed or not) or whose `src` or `srcdoc` it set or removed while
  connected (`DValueMore.frame_act_us`). yonder takes it
  (`os64_dom_frame_act_take`, which forgets it) when it births the frame
  (`frames_birth`) and when it follows the iframe's navigate mark
  (`frames_follow`). A `src` set or removed under a `srcdoc` navigates
  nothing and stamps nothing, so a srcdoc navigation yonder has not
  followed keeps its own act, and the act that navigates to that `src`,
  the `srcdoc`'s removal, stamps its own. A subtree placed with no iframe
  in it costs one compare of the
  placement stamp.
- **Assigning a frame's `location`.** The request carries the ask's
  instant (`os64_dom_frame_nav_request_t.asked_us`, read in
  `context_navigate` once the policy has accepted it), and yonder's
  perform passes it on (`yonder_navigation_t.asked_us`, `PageAsk.at_us`).
- **A link followed or a form sent in a frame, wherever it is aimed.** Its
  instant is yonder's clock as it is taken (`Followed.at_us`,
  followed.inc), passed on the same way.
- **Everything else begins when yonder starts it**: an iframe with no
  wrapper at the act (the parser's, one inserted by markup) begins at its
  birth.

**The Page owns the timing**, member or not: `Page.frame_timing` is the
document shown, `Page.frame_next` the navigation in flight, from
`frame_navigate_to` (its origin the act, else now) to `frame_commit_facts`,
which makes it the document's. `frame_mark(c, which)` reads the clock once,
marks the Page's timing and the member's when there is one, and returns
the instant (the load and DCL dispatches carry it, § 4). A realm made late
copies the Page's timing (`yonder_frame_document_t.timing`, at admission
and at a renew), so its origin and entry are a realm made at once's.

**The milestones a frame marks**: `fetchStart` when its load takes a slot;
a file's `responseStart` then too and its `responseEnd` when the read is
done; a trip's `responseStart` at its head and `responseEnd` at its
verdict (on the navigation's timing until the commit, `frame_load_mark`);
`domLoading` when the committed document's parser is made; then
`domInteractive` at the parse's end, the DCL pair around its dispatch (with
no member, both at `domInteractive`: nobody hears it), `domComplete` and
the load pair around the window's `load`, with or without a member. An
about:blank, the one a frame is born with and any committed later
(`timing_blank`), has no `fetchStart` or `responseStart` and its response,
parse and DCL at its commit; the born one's load is marked as its
element's `load` is owed. A srcdoc document fetches nothing either: no
`fetchStart` and no `responseStart`, its `responseEnd` when its load takes
a slot, and the parse's milestones as any document's (Chrome 159 reads 0,
0, then real instants). The root marks `fetchStart` when its trip is
handed to the pool.

**A kept window** (dom/frames.h § THE KEEP) is given the arrival's timing
(`os64_dom_keep_arrival_t.timing`). An origin that is the window's keeps
its Performance: the src a frame was born with shares its birth's origin,
as Chrome keeps both. One that is not (a second navigation asked before
the first committed) gives the window that origin, a new
`window.performance` with new `timing` and `navigation` objects, and no
marks or measures (`d_performance_reorigin`), as Chrome makes a new
Performance for the src set after a blank. A window with no Performance
(the modern switch off) is given the origin alone, which its events'
times are read against. The objects it had stay held
by the window's registry: a script may hold them, and a Performance's
listeners hang on its entry. yonder keeps a window only for the
navigation its element was inserted with (Page.frame_keepable), so a src
set after an about:blank committed gets a new window, and with it a
Performance of its own on the src set's origin (DIVERGENCES.md, a
frame's first document).

**The re-origin's sweep**: what in the window holds a time when the
origin moves under it (libdom `window_keep.inc` `keep_swap`).

| What holds a time | On | What the commit does |
|---|---|---|
| the time origin, monotonic and epoch | itself | the arrival's (`d_performance_reorigin`) |
| marks and measures | the old origin | a new, empty buffer |
| the timing sample (`timing_seen`) | offsets from its origin | the arrival's, taken only with that origin, so its offsets and the origin agree; a host's later samples are the member's timing, which yonder copies from the same Page timing at the renew |
| the navigation entry | reads the sample | a new one |
| `document.timeline`'s sample (`wa_time`, `wa_face`) | the old origin | forgotten: the next read samples on the new origin, so the timeline steps back to it (`wa_sampled`) |
| Web Animations; CSS animations and transitions (start and hold times, the seen table) | the timeline | none exists: the keep is refused while the window holds one (`keep_restless`) |
| a queued `requestAnimationFrame` | due on the host's clock | nothing: its argument is the timeline's sample at the frame, on the new origin |
| idle periods and deadlines, timers | the host's clock | nothing: `timeRemaining()` is computed at the call |
| an event's `timeStamp` | set at creation | nothing: an event libdom dispatches is made at dispatch from an instant on the host's clock (a message's post, an input's stamp), so it reads the new origin, 0 for an instant before it; one a script made and holds keeps its time, as an event does anywhere |
| a held old Performance | reads the window | reads the new origin (DEBTS § Clocks, ruled) |
| PerformanceObserver and IntersectionObserver entries queued and not yet delivered | the old origin | kept: delivered after the commit with their old times (DEBTS § Clocks) |

**One source for the legacy interface**: `performance.timing` and the
navigation entry read the same sample (`timing_read`) and the same origin,
so they agree member for member, `domLoading` included; an entry's 0 is a
milestone unset or within 100 µs of the origin, which `timing` gives as 0
or `navigationStart`.

**Named differences** (DEBTS § Clocks): a Performance object a script holds
across a kept window's new origin reads the window's clock (ruled
2026-12-21); a removed frame's `mark()` and `measure()` with no time of
their own throw once yonder has let the frame go, as every member of a
retired realm that needs its host does, while its `now()` keeps ticking
on its origin as Chrome's does (libdom `performance.c` `retired_time`
reads the clock through a member of the cluster that still delivers);
an addressed frame's initial about:blank, read before its
document arrives, names its entry `about:blank`, where Chrome names it
`""`; observer entries queued across a re-origin keep their old times;
a frame's unload pair stays 0 (a top document's is real, LEAVING.md, which
replaces the ruling of 2026-12-21 that both stay 0);
`fetchStart` reads 0 when the request leaves within 100 µs of the origin.

**Host cases**: `tools/test_dom_frames_door.c` (`door_act_cases`: the
stamp at an append, a placed subtree with a shadow tree, a src set and
removed, none for markup, a disconnected element or no hook, and the
request's `asked_us`; `door_keep_clock_cases`: a keep on the window's
origin keeps the objects and stamps the arrived document's first iframe,
one on another makes new ones on it, under each allocation refused, the
held object's listener kept and the timeline sampled again);
`tools/test_yonder_frames_clock.inc` (`YONDER_FRAMES_ONLY=clock`: born with
src and kept, read by the parent before and after its load, across a
navigation and at its removal; a second navigation before the commit
re-origins the kept window; a realm made late reads the birth's origin; a
realm made after the load reads every milestone; each entry against
`performance.timing`); `timing_fetch_case` in
`tools/test_yonder_scripts_host.c` (the root's `fetchStart` after its
origin).
