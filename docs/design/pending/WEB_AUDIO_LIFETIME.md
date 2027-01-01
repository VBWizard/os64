# Web Audio lifetime review

**Reviewed design against `4dc76fada`.**
The [tracker](WEB_AUDIO_TRACKER.csv) carries WA.2.13–21 and WA.1.18.
The [current engine](WEB_AUDIO.md) keeps its two drivers, one libmedia
graph, 128-frame blocks, audio algorithms and admission limits.

The Window can reclaim a branch when no script handle, scheduled source
or pending output can still use it. Use a bounded forward walk of the
existing graph on the control side.
It must preserve a route through a shared gain and the final delayed
samples from a compressor. A source ending is one reason to run the walk.
A page can abandon a branch without starting a source at all.

Three rules govern behavior under pressure.

1. Protect a route from a held source even before its scheduled start.
   A gain with no wrapper may still be needed when playback begins.
2. Let a private lifetime record survive either the binding or its wrapper.
   Run destruction on the Window, outside the collector.
3. Allow a single collection and retry at a capacity boundary. Measure the
   stall against page heap size. After an unsuccessful collection wait
   one second before forcing another for the same graph. A page that
   drops handles after a genuine refusal can still see refusals during
   that second if the dropped objects need cycle collection.

## Evidence and order

The Yonder scripted host reproduced three failures on `4dc76fada`.
The [configuration change and rollback](WEB_AUDIO.md#shared-graph-and-offline-rendering)
and [measured graph sizes](WEB_AUDIO.md#native-graph-memory) address review
items 6 and 7. Include the configuration change in the PR description.

| In one Window | Observed | Required |
|---|---|---|
| Drop each newly created gain on a live context | 511 creations succeed, then the graph refuses another | Reuse unreachable nodes. Keep refusing a genuinely full graph. The destination occupies slot zero. |
| Catch 511 exceptions from `new GainNode(c, {gain: NaN})` | The next valid gain also throws | A failed constructor consumes no capacity, even before collection. |
| Discard eight unstarted offline contexts | The ninth throws `NotSupportedError` | Recover abandoned slots. Eight retained contexts still occupy eight slots. |

Land constructor rollback first, then receiver checks, branch reclamation
and abandoned context cleanup. Review the binding changes independently of the DSP.
Reproduce each failure before fixing it. Keep the graph limit in force
throughout. Do not add node types, change audio algorithms or enable Web
Audio by default in this work.

## Ownership from script to the worker

**Script.** QuickJS's `js_map_mark` traces the value of a weak-map entry.
A context map whose value names its key through `c.context` would keep
the context alive. A parameter map would have a similar path through
`p.s.gain`. The binding avoids both paths and keeps the context's control
and meter references weak.

* Put context, node and parameter state in private fields. Use lexical
  accessors inside the installer. A node and its parameters share the
  same state and lifetime token. A parameter can outlive its node wrapper.
  Keep the context reachable from that state. Keep `c.active` strong until
  completion so a source dropped by script can still fire `ended`.
* Replace the strong lists used at close with a bounded table of weak
  references to node state. Use a stable binding slot and a fresh node ID,
  independent of libmedia's compacted array index. Overwrite a retired
  slot on reuse. Snapshot reachable controls and meters before close and
  source controls before `ended`. Neither table nor graph holds a JS node
  alive for bookkeeping. Test collection of a context/destination cycle,
  a parameter cycle and a listener that closes over its node.
* Use the original private operations captured during installation for
  bookkeeping. Do not call page-overridable setters or iterators while
  publishing, retiring or taking a snapshot.

**Binding.** Give each graph node and each context a private JS token.
The destination shares the context lifetime. The token owns one reference to a small native lifetime
record. The binding holds the other reference. The record has a
dead bit and carries no JS value, graph pointer or borrowed binding pointer.
The finalizer sets the bit and drops its reference. Explicit retirement
detaches the record and drops the binding reference. Either side can be
last. A later finalizer can affect only its own record. No finalizer runs
script, edits a graph, takes a renderer lock, joins a thread or frees PCM.

**Renderer.** The Window maps live records to context-local IDs. Add a graph
sweep operation to the provider. The binding's existing `OS64_GRAPH_RELEASE`
path looks up a `DAudioSource` and would silently ignore an effect ID.
Pass protected slot numbers to the sweep in a fixed-size table. libmedia
retains no pointer to this table and computes the keep
set under the same context lock as `edit`. Workers never inspect JS state.
The legacy direct-source provider keeps its own release protocol.
A collected wrapper can leave a live processor behind. Keep its occupied
binding slot until the graph reports its retirement. A context that never submitted
a render can retire as a unit, including internally scheduled sources,
once the context and all its external handles are unreachable and no
operation needs delivery. Hold a live context
explicitly while a started source can progress or awaits activation, and
while a promise or callback needs delivery. Polling timers may come and
go independently. User suspension without pending work permits collection.
A submitted offline render owns its context through the completion callback.
An unsubmitted render with a pending suspension promise keeps its context.
A pending decode retains its JS delivery callback. Successful offline
rendering releases the native graph while the Window keeps the decode
job through delivery or realm retirement.

## Lifecycle and exits

| Transition | Owner and action |
|---|---|
| Construct | Convert dictionary members once in binding order, including inherited options. A getter can re-enter or close the context. Revalidate the context after conversion. Prepare JS state, weak slot and token before native publication. |
| Commit or throw | Stage node defaults, channels, events and optional wave on an unpublished node. Check budgets under the edit lock. Publish in one final step with no fallible script work left. On error discard tentative ownership, restore counts and propagate the original exception. Preserve edits performed by reentrant script. |
| Wrapper dropped | Keep the DSP node while a parameter, a route from a protected node or delayed audio still needs it. A dropped wrapper and no remaining use make it eligible at the next sweep. |
| Scheduled, playing or paused | Protect started sources including future, silent, disconnected and looping ones until completion is acknowledged. A suspended clock cannot expire a tail. Preserve the existing immutable plane borrow. |
| Source ends | Release its acquisition once rendering has stopped reading it. Freeze controls, remove the source and its edges, then deliver one `ended` event. Recheck the context after listeners. A retained wrapper stays usable. |
| Disconnect, last handle lost or tail drained | Recompute reachability from current roots. Retire unmarked nodes and their incident edges. Return automation slots, curve data, custom waves and compressor history once. Built-in tables stay context-owned. |
| Idle live or unstarted offline context abandoned | At a Window safe point, silently retire a dead context with no submitted job, running source, pending output or outstanding operation requiring delivery. Fence the graph and release unrendered sources and admission. No completion event. |
| Render submitted, paused or awaiting delivery | The pending callback and private buffer stay rooted through delivery or cancellation. Dropping the caller's reference cannot suppress a promised result. A pending decode keeps its delivery rights. |
| Explicit close, frame removal or realm retirement | Follow the [existing exit table](WEB_AUDIO.md#offline-ownership-and-exits). Invalidate admission records, unlink under the renderer list lock, fence worker borrows and release native storage. Late collection cannot touch a replacement Window. |

A throw after a getter closed the context must leave no published node.
If construction needs a new built-in table, stage that allocation too.
Use the same transaction for factories and direct construction. Inject
failure at each allocation, including allocation of the tracking record.
The node ID may advance on failure. It must never wrap onto a live ID.

## Reclamation algorithm

1. At `d_safe_point`, process abandoned contexts first. Check for
   deaths and sweep affected graphs after collection, source acknowledgment,
   topology changes or tail expiry. Include affected child bindings at the
   outer task boundary. Reuse the dispatch guard in `libdom/report.c`. No JS
   callback or collection runs under a renderer or mixer lock.
2. Seed the destination, all live node or parameter records, started
   sources awaiting acknowledgment and compressors with pending signal.
   Walk **outgoing** audio and parameter edges, including splitter and
   merger ports. A held unstarted source protects a route it can use later.
   An input to the destination alone confers no protection upstream.
   An isolated cycle without a root disappears as a unit. Any processor
   that can emit sound without upstream input must itself be a root for
   as long as it can do so, including future filters, delays and convolvers.
3. Mark before moving anything. Use preallocated marks, a worklist and an
   old-to-new index map bounded by 512 nodes. Use a direct slot mapping
   and a temporary outgoing adjacency list. The transitive render order
   can be stale when topology is dirty. Compact the survivors and
   rewrite the 2,048 or fewer edges in one pass, preserving their order.
   Invalidate the render order and reachability cache. Return retired slots
   to the binding. Detach storage under the lock and free it on the Window
   after unlocking. Keep sweep work linear in nodes and edges.
4. Check capacity before mutating the graph or acquiring samples so a
   retry cannot repeat either action. This path runs inside event dispatch
   too. The dispatch guard applies to the periodic safe point.
   Drain already-dead records first.
   If still full, allow one cycle collection on the owning runtime outside
   locks, then one sweep and retry. Collection records deaths without
   modifying the binding's lists. The command holds the current context
   through its script state. Recheck capacity before committing. Suppress further
   forced collections for a second on that graph or binding if the
   collection freed nothing. Keep genuine allocation errors distinct.
   At the program limit, reclaim known dead records on the owning Window.
   Do not enter another runtime to force collection. Test context, node,
   edge, event, curve and custom-wave capacity separately. Collection
   cannot reclaim events on a still-live timeline.

**Tail proof.** The graph-wide `tail` reports pending output to the Window. It
cannot identify which processor still has samples in its delay line.
Track pending signal per compressor in rendered frames using the kernel's
actual delay. Carry the input layout through the same delay as its samples.
A second compressor can acquire a tail during the first one's drain.
Keep the downstream route through the last affected block, then request
Window cleanup even if no source remains to run the polling timer. PCM
already copied to a live voice belongs to the queue. Reclamation must not
flush it. Compare the final samples against an otherwise identical graph
with all wrappers held. See [Web Audio tail time and node lifetime](https://www.w3.org/TR/webaudio-1.1/#AudioNode-lifetime).

**Review cases.** A page drops a gain shared by two sources. The first
ends while the second is scheduled for later. Its route must still work.
A page drops both sources and retains only `gain.gain`. The parameter
must still read and accept automation. A page drops a silent feedback
loop. The cycle must release without waiting for an `ended` event.

## Binding review

* **Receiver checks (2).** Check the declaring interface before argument
  conversion, including setters. A gain cannot borrow an oscillator getter.
  An offline context cannot borrow a live method. Accept subclasses and
  valid inherited receivers. Check same-origin cross-Window borrowing
  separately so a realm-local private field does not reject a valid peer.
  A synchronous operation throws `TypeError("Illegal invocation")`.
  Promise operations reject with that error, including `startRendering`.
  Test that a bad receiver does not run a supplied conversion hook.
* **Order (3).** For prototypes created by the audio class installer,
  save the constructor descriptor, remove the property and define it last
  with the same descriptor. Check key order, enumerability, constructor
  identity, inheritance and function lengths. Leave native `AudioBuffer`
  and the shared binding helpers to their separate review.
* **Diagnostics (4).** Keep error types and DOMException names under test.
  Use captured messages as references where the implemented behavior
  agrees. Keep actual supported limits in diagnostics. The offline range
  here is 8–96 kHz. Defer general constructor wording and any engine-wide
  adjustment to the binding review. No new interfaces in this change.

## Acceptance before merge

| Test | Evidence required |
|---|---|
| Host graph | Two inputs, future start, fan-out, param modulation, multiple ports, orphan cycle, disconnect and reconnect. Compare PCM and source IDs across compaction. |
| Long-lived live context | With a fake sink, play 4,096 completed notes in bounded batches, a fresh source and gain per note. Drop references. Verify heard frames, one end per note, unchanged worker count and return to the destination after collection and drain. Repeat with a retained master gain. |
| Script and GC | Discard 4,096 gains and unstarted sources, also inside a listener. Retain only a parameter across collection. Hold 511 nodes, observe refusal, release one and admit one. Repeat invalid options 1,024 times with no capacity loss. Test constructor reentry and getter throws. |
| Context pressure | Discard 32 of each context kind in one binding. Hold eight, refuse the ninth, drop one and retry. Fill sixteen across bindings. Keep a pending pause, render and decode alive through collection. Test an abandoned graph containing acquired input. |
| Tail and teardown | Test mono and stereo impulses, chained compressors, suspend, final disconnect, close inside `ended`, navigation while ready and late finalization after slot reuse. Check allocation counts and sample charges independently. |
| Browser | Rerun both DOM engines, media thread and graph tests, Yonder with frames off and on, the six numerical renders, interface comparison and the twelve pinned WPT directories. Inspect new failures individually. Keep ASan, UBSan and leak detection enabled. |

### Host results

* With a collection at each safe point, both Web Audio DOM probes pass
  321 checks each. In two runs of 4,096 one-frame notes, the fake sink
  verifies both stereo channels, intervening silence and one end per note.
  Each batch of 64 returns to the destination plus any held master gain.
  These runs use a synchronous graph provider and do not measure threads.
* The DOM probes run the live fixture script against a synthetic clock.
  They check stereo sample levels in each of the 600 tick intervals, event
  counts, a full binding, playback after refusal and stopping during resume.
  The device and Bluetooth path require the listening check below.
* The same probes exercise a 4,096-gain listener, cycles through source
  listeners, a parameter without its wrapper, 32 contexts of each kind,
  a future live source whose handler closes its context, a loop before
  and after suspension,
  custom waves, timelines, curves, routing limits and the cooldown clock.
* The graph probe compares mono and stereo impulses through two compressors
  with and without sweeping after each block. Allocation refusal during
  setup restores the graph's allocation count.
* The Yonder media thread probe drives an admitted voice for 4,096 notes.
  It reads the queued stereo output after retiring each branch and checks
  that the thread count stays fixed. It also fills the sixteen-context
  program limit, closes one context and admits a replacement.
* The [browser checks](WEB_AUDIO.md#running-the-checks) exercise the
  silent capacity test in both frame modes. The twelve Web Audio directories
  retain their pinned passes. Three render size checks previously passed
  through unrelated admission failures. Both constructors now validate
  the size bounds with no other contexts open.

**Forced collection.** With collection at each safe point, drop a playing
context whose handler closes it, a future source, a loop and a context
explicitly suspended during playback. Check delivery and admission separately.

### P5 capacity timings

On 2026-12-19 the P5 reported **PASS** for `web-audio-lifetime.html` on
`10c652a02`. The click handler created 32 live contexts, 32 offline
contexts and 4,096 gains before the two timed runs.

| Extra objects retained by the page | Reuse after dropping 511 gains | Refusal with 511 held | Refusal in the next task |
|---:|---:|---:|---:|
| 0 | 3.40 ms | 0.80 ms | 0.00 ms |
| 40,000 | 3.80 ms | 2.10 ms | 0.00 ms |

Each cell is one elapsed `createGain()` call on an offline context.
The first refusal took 1.30 ms longer with the larger heap. Both repeat
refusals registered 0.00 ms at the page's timer precision, consistent
with the one-second cooldown. The host clock test checks its expiry.
The page times the whole call, including binding and graph work. It
does not isolate GC time or measure playback latency.

### Hardware checks

**Live endurance (WA.2.21).** With modern scripting and `web_audio = on`,
open `file:///tests/pages/web-audio-lifetime.html` and press **Play 600 ticks**.
The page schedules ten short sounds per second for one minute. It retains
one master gain and a shared buffer, then creates a source and gain for each
tick. It schedules half a second ahead against the audio clock. A missed
deadline fails the run instead of starting overdue sounds together.

Listen for steady spacing through the last tick and check for
**Complete · 600 started · 600 ended · 0 refusals**. The counters check
scheduling and event delivery. A run with missing, bunched or interrupted
sound fails the listening check even if the counters agree. Record the
output route, counts and any audible gaps. **Stop** cancels a run.

**P5 live endurance passed, 2026-12-19.** The `5ad0aaab2` fixture reported
**Complete · 600 started · 600 ended · 0 refusals** on the P5. The listener
heard a steady beat through Bose Bluetooth headphones for the full minute,
with no audible gaps or bunching.

**Installation cost (8).** Before default-on approval, measure the same
root and twelve actual child bindings on hardware with the switch off and
on, without the live flag. Force child Window creation, verify the count,
and time binding installation separately from navigation, layout and
audio jobs. Alternate the order across ten paired launches. Report the
root, total and median per-child time, spread and heap delta. Measure
installer evaluation separately if the difference is reproducible. A cache
proposal would need to preserve each realm's constructors, closures and
provider. No cache is proposed here.
