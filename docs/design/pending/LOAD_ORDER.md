# The order of a page's load

What runs, and in what order, between the end of a document's parse and its
`load`. It covers the page's own document (the STREAM) and a frame's.

Every row marked with a count was captured in Chrome 159 on a quiet machine,
40 loads each, as the tab's page and in a frame. In the tables `t0` is a 0 ms
timer, `m` a posted message, `port` a port's message, `t5` a 5 ms timer, `DCL`
DOMContentLoaded.

## 1. The rule

**Queued tasks have numbers** (`os64_dom_task_number`): a message as it joins
its queue, a 0 ms timer as it is set, a delayed timer at the first look after
it falls due. When a parse ends, the document takes the next number, N,
*before* anything looks at the timers. Then, in order:

1. **QUEUED.** The queued tasks numbered below N, `readyState` "loading".
   A frame does this only when its parser WAITED (§ 2).
2. **INTERACTIVE.** `readyState` "interactive", and readystatechange.
3. **DEFERRED.** The deferred scripts and modules in document order. A
   deferred classic script in hand runs with no task before it. Just before
   the first inline MODULE the queued tasks below N run, once: every inline
   module has the same number, the parse's end. While the next one's source
   is out, any task runs.
4. **DCL.** DOMContentLoaded.
5. **ASYNC.** When an `async` script is in hand, the document takes a second
   number, A, and what is queued below A runs, then the scripts in hand. One
   still OUT holds `load`: any task runs until it lands, and then it runs.
6. **LOAD.** "complete" and `load`, once nothing holds them. If 5 ran a script,
   the document takes a third number, L, when the last has run, and what is
   queued below L runs first: what an async script queues runs before `load`.

A task queued from N on waits until after `load`, and so does a delayed timer
found due only then, unless something in 3, 5 or 6 is still being waited for
or an `async` script ran in 5.
**This replaces the rule of 10/06 in DOM.md § The stream's turn**, by which a
timer due at the parse's end ran before DOMContentLoaded.

One rule serves every user agent preset: the order of a load is no preset's
business.

## 2. The bit: whether a frame's parser waited

Chrome's tab gives the order above in 50 of 54 pages, all 40 loads. Its frames
do not: a frame whose document was parsed without a pause goes **straight on**
from the parse's end to INTERACTIVE, and its queued tasks run after `load`. A
frame whose parser waited gives the tab's order. The bit is one fact with two
causes: *the parser waited since the commit, or `document.write` gave it
text*. With it the rule covers 52 of the 53 frame pages that have an order.

The tab's page always takes the QUEUED stage.

| What the parse met | The bit | Chrome |
|---|---|---|
| a wait for bytes | set | pieces-late 26 of 40, where either order is Chrome's |
| a parser-blocking script still out | set | blocking-then, 40 of 40, and as `srcdoc` |
| a script-blocking sheet still out | set | sheet-slow-script, 40 of 40 |
| a write of markup, of text, of a script | set | 40 of 40 each |
| an empty write | not set | 40 of 40 |
| a parser-blocking script already in hand | not set | 40 of 40 (`data:`) |
| `srcdoc`, `data:` and `blob:` documents, whole | not set | 40 of 40 |

yonder's parser does not pause for a sheet, so the third row has no setter
until it does.

In yonder the wait for bytes is a frame's load the loads' turn finds with a
parser, not stopped at a script, and nothing in its mailbox
(`frames_load_turn`). A frame parsed over several passes with its bytes in hand
(16 KB a pass) has not waited. What a page writes into a frame's document it has
opened itself does not set the bit: nothing waited there, and Chrome runs a
deferred script in hand before what that document queued (20 of 20).

## 3. The stages

One machine for the stream and for a frame, `apps/yonder/load_order.c`: pure,
so its rules are tested on the host alone (`tools/test_load_order_host.sh`,
which also runs random documents beside a plain model). yonder gathers what it
is told (`load_facts_t`: the oldest queued task's number, the next deferred
script, the `async` ones) and does what it answers. Its state lives in the
document's Page (`Page.load_order`), which `stream_finish` moves to the page
shown.

| Stage | Entered | One turn runs | Left when |
|---|---|---|---|
| PARSING | the commit | as before | the parser says it is done |
| QUEUED | the parse's end, N taken; a frame with the bit clear passes it by | the oldest queued task, if below N | none is below N |
| INTERACTIVE | QUEUED left | the readiness's move and its event | it is dispatched, or nobody hears it |
| DEFERRED | INTERACTIVE left | the next deferred script in hand; before the first inline module, the oldest queued task below N; with the next one's source out, any task | no deferred script is left |
| DCL | DEFERRED left | DOMContentLoaded | dispatched, or nobody hears it |
| ASYNC | DCL left; A taken if a ready script is in hand | the oldest queued task below A, then the scripts that were in hand at A; with one still out, any task, and each script as it lands | no async script is left, in hand or out |
| LOAD | ASYNC left; L taken if ASYNC ran a script | the oldest queued task below L; then as before, "complete" and `load` when nothing holds them | |

**A chain cannot hold a stage** (condition a). QUEUED does not run ready
scripts at all, so one made ready there waits for ASYNC, whatever it queues.
What a task of QUEUED queues is numbered N or later. ASYNC takes A once, for
the scripts in hand as it is entered, in the document's next turn after
DOMContentLoaded, a frame's as a page's; one that lands after runs as it lands.
An async script that connects another async script holds `load` for that one
too, as HTML has it. L is taken once, so a task that queues a task does not
hold LOAD. A script that never comes holds `load` as long as its
request does and no longer: the request's own limits end it, and the element's
`error` stands where the script would have run. DEFERRED runs
tasks below N once and N does not move.

**Leaving early.** Each turn runs one task or one dispatch. A task or listener
may navigate, abort, remove the frame or reopen its document; the turn after
goes on only for the same serial (the stream) or a live frame on the same
document. `document.open()` puts a frame back to PARSING with the bit clear;
an abort goes to "complete" and no DCL.

**The last frame's `load`.** The page's own `load` is judged in the page's
next turn and not as the last frame it counts has loaded, since that frame's
`iframe` hears its load in between: a script or another frame its listener
adds holds the page's `load`, and a timer or a message it queues runs after
it (Chrome 159, 20 loads of 20 each).

**`pageshow`** is fired by the same call as `load`, straight after it
(`page_load_fire`, and a frame's own). It belongs to LOAD, and no task comes
between the two.

**Waking the loop.** A stage left with something to run answers that it has
more, and a frame's stage run after the page's turn is a task, which already
has the pass's close ring once (`s_task_ran`). A stage adds no bell of its own, but where the page is shown with its `load`
still held (`arrive_now`), which leaves the pass's mark for a turn that has work
and ran no task (`work_left`).
A frame's stage that nobody hears runs no script, so its turn answers that it
did nothing: when that leaves the frame a task due, a timer that waited behind
its `load`, the turn leaves the same mark and hands the pass on, so a page's
`load` that the frame let go comes before the timer (Chrome 159: `load`, then
the frame's timer, 20 loads of 20 for a fetched frame and for `srcdoc`).

**Parts of this that already exist.** `written_end` (libdom window.c) and
`d_made_close` (implementation.c) move the readiness to "interactive" before
DOMContentLoaded and are left as they are.

## 4. Where readiness moves and DOMContentLoaded fires (condition d)

| Door | Code | Goes through |
|---|---|---|
| a page's input ends | yonder.c `stream_parse_over`, `stream_finish` | every stage |
| a page cut short (too big or too deep) | `stream_cut_short` | every stage, as a page that ended there: its deferred scripts run, which they did not |
| a frame's input ends | `frame_parse_over`, `frame_loaded_task` | every stage |
| a frame's load stopped | `frame_load_stops` | every stage |
| `document.open`/`write`/`close` in a frame, ended inside the call | `frame_written_over`, libdom `written_end` | its own, inside the call: "interactive", DCL, "complete" |
| the same, held by a deferred or an `async` script, or refused | the same | what is left of the stages, as the frame's tasks |
| a document script made | libdom `d_made_close` | its own; no scripts run in it |
| an `about:blank` frame | born complete | none |
| a `srcdoc`, `data:` or `blob:` frame | as a frame's input | every stage, the bit clear |
| a `javascript:` address's document | as a frame's input | every stage, the bit clear |
| a frame with no member | `frame_parse_over` | LOAD alone; one admitted later is made "interactive" |
| a page with no scripts, or scripts off | `stream_finish` | the readiness moves unheard; no runtime is made, no turn is spent |

The readiness moves by a call of its own, `yonder_scripts_interactive`, which
every row marked "every stage" makes and which a binding made later reads;
`os64_dom_readiness_after` speaks of `load` alone.

A frame navigated again is still to be parsed when its new window is made
(`frame_commit`), so its scripts read "loading" and hear the readiness move.
Before this they read "interactive" from the start.

## 5. What Chrome does, and what yonder does without this

As the tab's page, 40 of 40 in each row:

| Page | Chrome | yonder before |
|---|---|---|
| timer, message, port | t0 m port, interactive, DCL, load, t5 | t0, interactive, DCL, load, m port, t5 |
| message, port, timer | m port t0, interactive, DCL, load | the same |
| two messages | m m2, interactive, DCL, load | interactive, DCL, load, m m2 |
| a 1 ms timer | m, interactive, DCL, load, t1 | m t1, interactive, DCL, load |
| a 4 ms timer due at the parse's end | m, interactive, DCL, load, t4 | m t4, interactive, DCL, load |
| an inline module that queues | interactive, module, DCL, load, its tasks | module, interactive, DCL, load, its tasks |
| two deferred scripts that queue | interactive, js1 js2, DCL, load, their tasks | js1 js2, interactive, DCL, load, their tasks |
| a DCL listener that queues | DCL, load, its tasks | the same |
| an interactive listener that queues | interactive, DCL, load, its tasks | the same |
| the same, a deferred script still out | its tasks, js, DCL, load | |
| a DCL listener that queues, a picture still out | DCL, its tasks, load | DCL, load, its tasks: a picture holds no load (DOM_D7.md § Booked) |
| an async script in hand | DCL, script, load | |
| the same, and a deferred one | deferred, DCL, async, load | |
| the same, and a 4 ms timer due by the end | DCL, t4, async, load | |
| an async script in hand that queues | DCL, script, its tasks, load | |
| an async script that lands 50 ms after DCL, or 120 ms | DCL, script, load | |
| the same, and it queues | DCL, script, its tasks, load | |
| the same, and a DCL listener that queues a 0 ms timer | DCL, the timer, script, load | |
| two that land at 50 and 100 ms | DCL, first, second, load | |
| an async script whose request ends with no answer, or with a 404 | DCL, the element's `error`, its tasks, load | |

In a frame parsed without a pause (`srcdoc`, 40 of 40 each):

| Page | Chrome |
|---|---|
| timer, message, port | interactive, DCL, load, t0 m port |
| a deferred script in hand, tasks queued | interactive, script, DCL, load, tasks |
| two of them, the first queuing | interactive, both, DCL, load, every task |
| deferred, then an inline module | interactive, script, tasks, module, DCL |
| an inline module, then deferred | interactive, tasks, module, script, DCL |
| two modules, the first queuing | interactive, tasks, both modules, DCL, load, the first's tasks |
| an async script in hand | DCL, tasks, script, load |
| an async script that lands 50 ms after DCL, tasks queued at the parse's end | interactive, DCL, tasks, script, load |
| the same, and it queues | interactive, DCL, tasks, script, its tasks, load |
| one whose request ends with no answer, or with a 404 | interactive, DCL, tasks, the element's `error`, its tasks, load |

In a frame's document that its page opens, writes and closes (20 of 20 each),
the events come inside `close()` but for what a script holds:

| Written | Chrome |
|---|---|
| a timer and a message | interactive, DCL, load, `close()` returns, tasks |
| the same, a deferred script in hand | interactive, script, DCL, load, `close()` returns, tasks |
| the same, an inline module | interactive, complete, `close()` returns, tasks, module, DCL, load |
| the same, an async script in hand | interactive, DCL, complete, `close()` returns, tasks, script, load |

yonder runs the second's script, DCL and load just after `close()` and not
inside it, still before the tasks (DEBTS.md).

## 6. What this does not settle

- **The parser giving way.** Chrome's parser pauses on time: a frame's script
  that spins 10 ms gives the tab's order, 3 ms does not (40 of 40 each), and
  so does a document of 20,000 elements but not one of 5,000. yonder parses a
  frame 16 KB a pass whatever the time, so a frame of 5,000 elements gives an
  order Chrome does not. A DEBTS row holds the three.
- **requestAnimationFrame before the parse ends**, a sheet pausing the parse,
  and `document.write`'s script order are other slices.

## 7. The web platform tests that speak of this

Run with frames on at 3fa1aeb55:

| Test | Today | With this |
|---|---|---|
| html/syntax/parsing/DOMContentLoaded-defer.html | fails | still fails, as in Chrome 159 (3 of 3) and Firefox 161 (5 of 5): it wants the opposite order. A note in the expected list, and a DIVERGENCES row that says it differs from the test and the standard's text and not from other browsers |
| the same, `-task-order.tentative.html` | ended at the harness's limit until yonder loaded `data:` scripts; passes since | passes, and the expected list requires it |
| html/syntax/parsing/the-end.html | `order` and `pageshow` pass; two fail on the event's class name | the same |
| dynamic-markup-insertion's `during-readystatechange.window`, `readiness.window`, `tasks.window` | pass, but two of the ten in tasks.window, which ask for `canvas.toBlob()` | the same. They timed out in an earlier run because frames were off: they make iframes |

## 8. What it costs

Counted in the scripted host with frames on, a small page of each kind, before
this and with it. A stream turn is one that did something; a clock read is a
system call.

| Page | Stream turns | Clock reads until shown | until nothing moves | Allocations |
|---|---|---|---|---|
| plain | 1, 1 | 16, 15 | 40, 39 | 237, 237 |
| with a style | 1, 1 | 16, 15 | 40, 39 | 261, 261 |
| one inline script | 3, 3 | 18, 17 | 55, 54 | 2,774, 2,774 |
| DOMContentLoaded and load listeners | 3, 3 | 20, 19 | 57, 56 | 2,785, 2,785 |
| a timer and a message | 5, 6 | 26, 24 | 63, 61 | 2,784, 2,784 |
| an inline module | 3, 3 | 24, 19 | 61, 56 | 2,787, 2,787 |
| a plain `srcdoc` frame | 1, 1 | 18, 17 | 51, 50 | 267, 267 |
| a `srcdoc` frame with a script | 1, 1 | 18, 17 | 70, 69 | 5,237, 5,237 |

A page takes a turn more for a task that now runs before it is shown, and none
for a stage with nothing to run. The parse's end no longer reads the clock.
`order_cost_cases` holds the first, third, fifth and sixth rows.
