# Web Audio in Yonder

A page creates a sound in memory or decodes it from bytes, then schedules independent plays of the same buffer. A game effect, a drum machine and an interface chime use the same API. WA.1 covers buffers, sources, gain and a stereo destination. HTML media elements retain their streaming player. The podcast visualizer in DEBTS also needs a media-element source and an analyser. [Implementation tracker](WEB_AUDIO_TRACKER.csv) · [Web Audio specification](https://www.w3.org/TR/webaudio-1.0/)

[Node lifetime and binding changes](WEB_AUDIO_LIFETIME.md)
cover constructor rollback, reclamation, receiver checks and the pressure
tests required before merge. The current implementation is described below.

## Shared graph and offline rendering

The implementation order is WA.1.7 (timeline), WA.1.2 (graph and gain),
WA.2 (offline driver), WA.3 (constant and periodic sources), then WA.4
(compression). These share the [Web Audio processing model](https://www.w3.org/TR/webaudio-1.1/#processing-model).
The separate WA.1 output, latency, hardware and release gates still apply.

**Endpoints.** With modern scripting enabled, `web_audio = on` selects both
contexts. The live command-line opt-in can exercise the same bindings. The
default stays off pending compatibility tests and approval.
An existing `web_audio = on` setting that exposed AudioBuffer now also
allows offline rendering and gesture-activated live sound. To disable the
surface, set `web_audio = off` and omit `--web-audio=live` on relaunch.

Construction does not reserve a mixer slot. Without activation a live context is suspended.
The live driver prepares a voice on scheduled work, retains the clock through
contention and converts the destination to stereo S16. The offline driver
has no activation check, voice, device handle, wall clock, lead or conversion
to integer PCM. It renders fixed-length buffers of 1–32 channels. The first
rate range is the engine's 8–96 kHz, narrower than the reference browser's.
Pass the context rate to decode and preserve it on the delivered buffer.

**Graph.** Use the same libmedia code for each 128-frame block. The Window
owns graph edits and immutable buffer acquisitions. A render pass reads
stable topology, timelines and samples and owns the advancing source
cursors, phase and effect history. Serialize changes at block boundaries.
Build an order over node and parameter edges, mute strongly connected
components lacking delay and keep independent inputs to downstream nodes.
Render a source once per block even with multiple consumers. Mix a node's
inputs before processing it. Mix parameter inputs to mono, add to the
intrinsic value and clamp the result to the nominal range. A k-rate input
uses the first frame of the quantum. Advance disconnected scheduled sources
for completion. Allocate scratch before rendering and bound nodes, edges,
events, copied curve points and wavetable storage separately from PCM.
No JS values or callbacks enter a DSP kernel.

**Window surface.** Both contexts inherit BaseAudioContext on EventTarget.
Keep factories, decode, clock and state there. AudioBufferSourceNode,
ConstantSourceNode and OscillatorNode share AudioScheduledSourceNode on
AudioNode. Expose GainNode, PeriodicWave, ChannelMergerNode, ChannelSplitterNode
and DynamicsCompressorNode with
their working implementations. Keep the JS class installer and native
AudioBuffer. Define enumerable Web IDL members, accessor names, arities,
brands and illegal constructors, and compile the installer with source
stripped as for other built-ins. Compare prototypes and descriptors with a
local reference capture. Record missing interfaces explicitly. Analyser,
biquad, stereo panner, delay, wave shaper and further live members follow
by workload. Worklets, script processors, stream nodes, convolver and
spatial panning are separate work.

### Offline ownership and exits

Use both positional and dictionary constructors. The first contract is a
single render of the specified length. Incremental rendering, indefinite
length and selectable quantum sizes are separate extensions. The job belongs
to the native context in the originating Window's binding. A bell carries
no result or frame index. The Window polls its own contexts while delivery
is active. Unlinking under the renderer lock fences the worker before a
binding can retire. No ticket can transfer to a replacement Window.
Child bindings receive sample admission at installation. The frame task
rotation polls Web Audio readiness and runs the completion in the child's
turn. An iframe test renders a constant into a partial final block, then
discards the frame during a second render and checks the sample budget.
A separate offline worker visits running contexts round-robin, one block
per visit. The limit of eight open contexts per binding and sixteen per
program includes live, unstarted, queued, paused and undelivered work. Reserve the final AudioBuffer through the
normal sample allocator before publishing the job. Keep it private on the
Window. A worker borrows its writable planes and the graph, checks for
cancellation at quantum boundaries and signals the Window on a transition.
Fence the last borrow before dropping any native storage. Pool cancellation
alone is insufficient because a cancelled decode can still be unwinding.

| Transition and observable state | Job, storage and delivery |
|---|---|
| Construct → suspended, time zero | Window owns graph and any acquired source planes. No output buffer or worker required. |
| Invalid shape, budget or queue refusal | Reject unsupported dimensions at construction. Reject allocation failure at start with RangeError, unavailable admission with NotSupportedError. Roll back partial charges and ticket. Leave an unstarted context retryable. |
| startRendering → running | Window retains promise, context and result. Publish the borrowed planes after admission. Reject another start with InvalidStateError. |
| Running | Worker advances the published frame by 128 after each block. currentTime is that frame divided by sampleRate. Copy the valid prefix of the last block. |
| suspend(time) → suspended | Register a future boundary, including before start. Truncate to a sample then round up to a quantum. Reject negative, past, duplicate and out-of-duration requests. At the boundary relinquish the worker, retain the job, graph and buffer and resolve the suspend promise on the Window. |
| resume → running | Reject before start or after close. Resume at the saved cursor with graph edits applied. A running context can resolve immediately. |
| Success → closed | Window consumes the ticket once, freezes the rounded clock, releases render borrows, resolves with the original buffer and dispatches complete with that same buffer in OfflineAudioCompletionEvent. The task checkpoint runs promise reactions. JS retention now governs the result charge. Pending decodes continue on the owning Window, including results awaiting delivery. |
| Node loses its last use | The Window releases the branch after script handles, scheduled inputs and processing tails have gone. See the [node lifecycle table](WEB_AUDIO_LIFETIME.md#lifecycle-and-exits). |
| Explicit close → closed | Stop queued, running or paused work, fence borrows, reject the pending render with AbortError and pending pauses with InvalidStateError. Release the private result, resolve close and suppress complete. A second close rejects. |
| Provider reports failure → closed | Fence and release as for cancellation. Reject the render and pending pauses on the owning Window. No partial buffer escapes. Production worker creation failures use the admission refusal path. |
| Navigation, frame removal or realm retirement | Invalidate delivery first, withdraw the ticket and fence borrows before releasing planes and JS roots. Discard undelivered results. A replacement realm cannot reap the old task. |

Queue statechange on changes of control state. Unlink a ready ticket before
calling script, including promise resolution, which can run a then getter.
The fixed-length lifecycle follows [OfflineAudioContext](https://www.w3.org/TR/webaudio-1.1/#OfflineAudioContext)
and Chromium 159.0.8154.59
[offline_audio_context.cc](https://chromium.googlesource.com/chromium/src/+/159.0.8154.59/third_party/blink/renderer/modules/webaudio/offline_audio_context.cc).
A local Linux 159.0.8154.59 run with 257 frames at 44.1 kHz paused at
frame 128 for a request at frame 1 and closed at frame 384 with a 257-frame
result. The complete listener ran before the promise reaction.

### DSP references and acceptance

Use the algorithms in Chromium 159.0.8154.59 as references for original C
implementations. [periodic_wave_handler.cc](https://chromium.googlesource.com/chromium/src/+/159.0.8154.59/third_party/blink/renderer/modules/webaudio/periodic_wave_handler.cc)
builds normalized, progressively band-limited tables three bands per octave.
[oscillator_handler.cc](https://chromium.googlesource.com/chromium/src/+/159.0.8154.59/third_party/blink/renderer/modules/webaudio/oscillator_handler.cc)
uses a double phase cursor and interpolates between adjacent tables.
[dynamics_compressor.cc](https://chromium.googlesource.com/chromium/src/+/159.0.8154.59/third_party/blink/renderer/platform/audio/dynamics_compressor.cc)
links channels, uses 6 ms lookahead, 32-frame envelope updates, a soft knee,
adaptive release and a separate reduction meter. Keep Float32 signal paths
and disable arithmetic reassociation. Measure numerical differences.

An oscillator advances its phase from the exact start time to the first
sample, including when a late wake skips the first audible block. A buffer
can approach a loop from either side. Once playback enters the loop,
the next sample wraps into the current bounds even if the bounds moved
at a render boundary. See the [scheduled start](https://www.w3.org/TR/webaudio-1.1/#dom-audioscheduledsourcenode-start)
and [buffer playback](https://www.w3.org/TR/webaudio-1.1/#playback-AudioBufferSourceNode) algorithms.

Each compressor delay slot carries a bit for the incoming channel layout.
The output takes that layout when it reads the delayed samples. A change
can fall inside a quantum, so automatic gain stages propagate the layout
and downstream inputs apply their own mixing rules to each run of frames.
See [channel changes during tail time](https://www.w3.org/TR/webaudio-1.1/#tail-time).

The live worker renders on the context's 128-frame grid. After a late
wake it queues the current block from the first frame still due, keeping
k-rate sampling on the original boundaries. The graph can advance a
steady oscillator or buffer directly. A change at the resumed boundary
requires finishing the previous buffer interval at its earlier rate.
For changing pitch, upstream modulation, active compressor input or
pending lookahead, the graph processes missed quanta in dependency order
and discards their output. The worker yields between catch-up steps.

When the last lookahead samples drain, the live worker can sleep. On the
next render, the graph advances the compressor through the skipped context
frames with silent input and scheduled attack and release values. Once the
detector and envelope settle at Float32 precision, the meter advances with
a single exponential decay. Time spent suspended adds no context frames.

- Run sanitizer host tests for event insertion, cancellation, ramps across
  blocks, k-rate, fan-out, fan-in, cycles, disconnect and source retirement.
  Compare a scheduled buffer through a gain ramp sample by sample between
  the C harness and a page. Test quota rollback, close during work,
  pause/edit/resume and replacement of a Window with pending delivery.
- WA.3 supplies one local comparison page for both browsers. Include
  non-aligned lengths, constants, signed frequencies, custom coefficients
  and then compressor attack and release. Record version, maximum absolute
  and RMS error, timing and meter readings alongside surface differences.
- Exercise the pinned Web Platform Tests through Yonder's Window and the
  offline worker. The host aborts if this path touches the output mixer.

### Implementation and test evidence

Graph edits take the context lock between render quanta. This keeps control
changes synchronous. The limits per graph are 512 nodes including the
destination, 2,048 edges, 4,096 reserved timeline entries, 262,144 copied
curve values, four shared built-in waves and eight custom wave banks.
An offline context can queue 128 pauses. A finished source releases its
samples as the Window reaps it. The ended notification snapshots the
controls and retires the node. A Window sweep reclaims unused branches,
preserving routes from held nodes, scheduled sources and pending compressor
output. Abandoned idle contexts can return admission before navigation.
The binding admits eight contexts and the program admits sixteen.
Invalid numeric render size hints outside one frame through six seconds
are rejected before admission. Custom block sizes remain unsupported.
Graph storage has separate capacity limits from the realm PCM budget.
The live driver runs at 48 kHz. Its 1,536-frame queue and lock sharing with
the mixer still need the WA.1.3 latency and contention work below.

### Native graph memory

On x86-64, one `Node` occupies 16,872 bytes,
including 16,384 bytes of planar block storage even for a mono node.
At 512 nodes the nodes alone cost **8,638,464 bytes per graph** or
**138,215,424 bytes across sixteen graphs**. These allocations use
the renderer's allocator outside the page and PCM budgets.

| Additional retained allocation | Bytes per graph at its own limit |
|---|---:|
| Graph including routing tables | 90,216 |
| 4,096 automation segments at 80 bytes | 327,680 |
| 262,144 copied Float32 curve values | 1,048,576 |
| 511 compressor histories and states at 8,344 bytes | 4,263,784 |
| Four built-in and eight custom wave banks at 48 kHz | 7,274,640 |
| The same twelve banks at 96 kHz | 33,816,720 |

A bank holds a 12-byte header and `(bands + 1) × size` floats, including
the transform scratch plane. Adding independent maxima with one bank-rate
row gives a conservative bound of 20.65 MiB at 48 kHz or 45.96 MiB at
96 kHz per graph. Compressors and custom oscillators compete for node
slots. This estimate excludes allocator overhead, temporary replacement
storage, context and binding records, JS objects, PCM and worker stacks.
The Window's `DAudioContext` costs another 16,504 bytes, including its
sweep workspace and token pointers. Each lifetime record takes 12 bytes
before allocator overhead.

### Running the checks

Run `tools/test_media_graph_host.sh`, `tools/test_media_buffer_source_host.sh`
and `tools/test_yonder_media_threads_host.sh`.

The graph test renders ten blocks continuously, then repeats the schedule
with each contiguous gap that leaves at least two blocks after it.
The 1,584 cases cover 36 gaps, looping on and off, two onset and duration
settings, and 11 schedules or signal paths. They include signed and zero
rates, steps, ramps, targets, curves, playbackRate and detune inputs via
gain, resampling and compression. Compare every surviving sample (absolute
error at most 1e-5), the meter (1e-4 dB), the first ended frame and the
next due and audible state. A unit-rate buffer of sample indices stepping
to double speed at frame 256 must emit 256 there even if block 128 was
missed. The worker test also compares stereo PCM, timestamps and queue
lengths for mid-block wakes, including a one-frame suffix.

These tests isolate missed output with a fixed schedule. The Chrome
comparison below checks uninterrupted output against another engine.
The hardware check exercises audible continuity. Neither the synthetic
clock nor a listening test measures device deadlines.

The graph probe also changes loop bounds during playback, checks
fractional oscillator phase against a sine function, and follows mono
and stereo transitions through one and two compressors at 44.1 and 48 kHz.
The DOM Web Audio probe covers sample ownership, rejection, pause, resume,
close and retirement. It completes a render with a decode still running
and with a result ready, then verifies callback and promise identity,
sample data and release counts.
For the browser fixture use `web_audio = on` with modern scripts and
`file:///tests/pages/web-audio-offline.html`. It should show PASS with
six readings. The page needs no output device or gesture.

On `file:///tests/pages/web-audio-lifetime.html`, **Play 600 ticks**
runs the [live endurance check](WEB_AUDIO_LIFETIME.md#hardware-checks).
The separate **Run checks** button runs the silent capacity test and
must show PASS. It times the next creation after dropping
511 gains, refusal with 511 held, and refusal in the next task. It repeats
with 40,000 additional retained objects. The measurements include binding
and graph work. Automatic collection can run before a timed call. The
scripted host uses a synthetic clock. See the
[P5 capacity timings](WEB_AUDIO_LIFETIME.md#p5-capacity-timings) for hardware results.
The graph still rejects excess live nodes. The page exercises that refusal
deliberately.

For a numerical comparison, save the reference browser's headless
`--dump-dom` output after the page shows PASS. Run the host once with
`YONDER_FRAMES=on YONDER_WEB_AUDIO_ONLY=1 YONDER_WEB_AUDIO_SAMPLES=1 bash tools/test_yonder_scripts_host.sh > candidate.txt`
and use `python3 tools/compare_web_audio.py reference.html candidate.txt`.
These are absolute differences from Linux Chrome 159.0.8154.59 for the
44.1 kHz page with the Yonder host in both frame modes.

| Graph | Frames | Largest sample error | RMS error | Reduction error (dB) |
|---|---:|---:|---:|---:|
| Buffer and gain ramp | 257 | 0 | 0 | — |
| Constant | 4,097 | 0 | 0 | — |
| Sine | 4,097 | 1.3113e-6 | 3.3125e-7 | — |
| Triangle | 4,097 | 9.2387e-7 | 2.8984e-7 | — |
| Custom, negative frequency | 4,097 | 2.3842e-7 | 4.5601e-8 | — |
| Compressed triangle | 4,097 | 5.3644e-7 | 1.6741e-7 | 9.5367e-7 |

Use `tools/wpt_fetch.sh` and run each directory under
`tools/wpt/expected/webaudio/the-audio-api/` by its WPT name, for example
`tools/test_yonder_wpt_host.sh webaudio/the-audio-api/the-gainnode-interface`.
The test reports count subtests actually reached. At pin
`a699fb16767be39ba3e61a8e8b6bef60383f08ee`, two runs by file name gave
the following counts. The baseline protects passing assertions. It omits
audit task opening lines with trailing whitespace. The required test in
each directory also lost its pass with modern scripting off.

| Interface | Pass | Fail | Timeout |
|---|---:|---:|---:|
| GainNode | 15 | 0 | 0 |
| OscillatorNode | 114 | 0 | 0 |
| ConstantSourceNode | 67 | 0 | 0 |
| PeriodicWave | 33 | 0 | 0 |
| DynamicsCompressorNode | 17 | 0 | 0 |
| ChannelSplitterNode | 7 | 0 | 0 |
| ChannelMergerNode | 30 | 2 | 0 |
| AudioParam | 729 | 80 | 0 |
| OfflineAudioContext | 47 | 26 | 1 |
| AudioBuffer | 133 | 3 | 0 |
| AudioBufferSourceNode | 310 | 12 | 0 |
| AudioNode | 260 | 5 | 0 |

The offline results include two harness errors (incremental rendering
timed out and the discarded-frame page could not access its child Window).
Other gaps include indefinite rendering, custom block sizes, unsupported
nodes and rates, context and graph limits, resampling precision, destination
port behavior and a missing decoder on the scripted host. Compare the
installed interfaces to the reference capture before release. Hardware
playback and live load measurements remain separate acceptance gates.

## Live acceptance targets and ownership

- **libdom** owns the Window bindings, constructors and prototypes, the graph visible to script, argument checks, state, event listeners and promises. Give it a provider table modeled on `dom/media.h` for submitting a decode, publishing ordered changes, querying the clock and reading completion and accounting records. A fake provider can drive these operations under the DOM host tests.
- **Yonder** supplies the provider, owns page budgets, and routes completions to the owning realm on its window thread. Carry the realm generation across decode, render and event delivery. On explicit close, navigation or frame removal, cancel pending work, settle promises as the API requires for a surviving realm, and release each allocation even when delivery is impossible.
- **libmedia** owns the decoder and a render core callable on a block of memory with no threads or device. Use a bounded program-wide decode pool (two workers, eight outstanding jobs per realm, 32 across the program). One live render worker per program services the live contexts round-robin, one 128-frame quantum per context per pass. Each audible context feeds one voice in the existing program mixer. Source starts create playback state. Starting a source or creating a context must add zero OS threads after worker warm-up.
- Publish commands in sequence through a bounded, preallocated render queue. When it fills, valid `start()`, `connect()` and AudioParam calls return normally without waiting for render space. Keep pending commands in submission order on the control side and charge their storage to the realm. Reserve storage before changing script-visible state; if allocation itself fails, follow the binding's allocation-failure path and leave the operation unapplied. Count deferred commands, peak pending bytes and longest publication delay. Reserve capacity for stop, close and retirement even at saturation. A stop observes earlier scheduled work; retirement may invalidate that realm's pending commands and free them. Apply graph changes between quanta and scheduled events at their frame within the quantum. The output thread reads ready PCM without waiting for a graph. Render overload is measured in missed deadlines: a late context contributes silence for the missed interval and resumes at its current frame, counting the miss. Elapsed audio stays elapsed when deferred commands arrive. Stress two contexts on the shared worker alongside an HTML audio voice to detect starvation.
- Allow eight unclosed contexts per top-level page including its frames, and sixteen per program; reject excess construction with `NotSupportedError`. Closing releases admission when its resources retire; await close() before testing replacement construction. Audible contexts and HTML media draw from the same `OS64_MEDIA_OUTPUT_VOICES` slots. When slots are full or another program owns the device, wait for admission while context time advances. Service waiting contexts fairly. Discard elapsed frames, preserving future scheduled events and firing due completions once.

## Buffer, rate and graph acceptance targets

Default the context rate to the device's 48 kHz. Honor an explicit finite rate from 8–96 kHz, report it in `sampleRate`, and convert at the destination to 48 kHz. Reject unsupported rates with the specified exception. A buffer may independently use any rate in that range and 1–32 channels. Decode complete ArrayBuffers using libav into planar Float32 at the **context** rate, preserving the channel layout. The existing `os64_media_decode` helper produces stereo S16 at 48 kHz and cannot supply this contract. Support promise and legacy callback forms, input detachment, and decode failure.

Budget **128 MiB of sample storage per realm**, shared by its contexts, and **256 MiB per program**, also subject to the existing page memory limit. Three minutes of stereo float at 48 kHz costs about 66 MiB. Reserve against all limits as actual output grows, with checked channel × frame × sample arithmetic. Bound separately the detached encoded inputs and decode scratch (64 MiB of inputs per realm, 128 MiB per program, plus an explicit scratch ceiling per worker in the implementation brief). Use Float32 throughout, preserving decoder precision and script-written samples. Charge acquired backing stores, edits requiring a second copy and JS-visible channel storage once per live allocation. Attribute them to the creating realm in Yonder's memory reading, with current and peak totals for encoded inputs, scratch and samples. Keep the charge while rendering or JS retains the allocation, including during teardown.

A decode that exceeds the admission or memory budget releases partial output and rejects once with `EncodingError`, also invoking the supplied error callback. This is Yonder's decode refusal policy; Web Audio defines no quota-specific decode error. A valid `createBuffer` request refused for lack of storage throws `RangeError`. Test the boundary, subsequent small requests, and a compressed input whose metadata understates its expansion.

Implement `getChannelData`, `copyFromChannel` and `copyToChannel`. Starting a source acquires immutable samples under the AudioBuffer acquisition rules. Consecutive starts can share storage until script obtains a mutable view. A playing source observes the samples it acquired. Preserve the specified detachment of prior views on acquisition. [AudioBuffer acquisition](https://www.w3.org/TR/webaudio-1.0/#acquire-the-content)

Each one-shot source supports buffer assignment, start time, offset, duration, stop, looping, playbackRate, detune and one `ended` event. Use linear interpolation at fractional frame positions, including across a loop wrap. The signed cursor increment is buffer rate / context rate × playbackRate × 2^(detune/1200). Exercise mismatched rates, reverse traversal, zero rate and fractional loop points. Pin scheduled/playing sources, acquired storage and listeners through completion even when script drops its reference. Remove finished render inputs and release the event-delivery reference after dispatch; an independently held wrapper still supports the observable API, including `disconnect`. Drop internal pins on realm retirement.

Implement the AudioParam `value` setter and event ordering, `setValueAtTime`, linear and exponential ramps, `setTargetAtTime`, `setValueCurveAtTime`, `cancelScheduledValues` and `cancelAndHoldAtTime`. Cover overlaps, invalid times/values and same-time events. Gain defaults to a-rate; source playbackRate and detune use k-rate. Apply the standard restrictions on changing automationRate. Sum connected parameter inputs according to their channel and rate rules.

Honor `channelCount`, `channelCountMode` and `channelInterpretation` with the defaults and restrictions of each supported node. Use the standard speaker matrices for mono, stereo, quad and 5.1 and the discrete fallback for other layouts. Mono into stereo speakers duplicates at unity; stereo into mono speakers averages the two channels. Discrete mixing copies common channels by index, zero-fills missing ones and drops excess ones. Preserve multichannel buffers through the graph until an input or the stereo destination requires conversion. Cover fan-out, summing, duplicate edges, disconnect, cross-context errors and silencing cycles without a DelayNode. [Channel mixing](https://www.w3.org/TR/webaudio-1.0/#channel-up-mixing-and-down-mixing)

## Interactive output and the clock

**Target.** For `start(context.currentTime)`, measure wall time at the binding to the *sink taking the first marked frame* from the device ring. At the default 48 kHz context rate, aim for p95 ≤50 ms and maximum ≤80 ms over 360 immediate starts on an available, warmed output, both alone and beside playing HTML media. Test an immediate sink and one modeling a further 150 ms transport delay. Record estimated ear presentation separately from the measured first take. Report the same distribution at 8 kHz and 96 kHz, where 128 frames have different durations; the P5 listening check supplements the instrumented tap.

**Mechanism.** At 48 kHz a 9,600-frame ring holds 200 ms. The WA.1.3 output work builds on [the mixer changes in PR #805](https://github.com/VBWizard/os64/pull/805). A single context can mix hundreds of sources into one program voice. Each accepted source start in a running context requests interactive device lead. Keep shallow lead while it has a playing or scheduled source and for three seconds after the last one finishes. Suspend or close withdraws the request immediately; on resume, re-evaluate pending sources. Mixer writes use the shallow target while any running context requests it. Before the first start and after that idle interval, HTML media uses its ordinary lead. A start that finds a deep media ring is the prefilled case below. Aim for 512–1,024 device frames (11–21 ms) and at most two 128-frame destination quanta of prepared graph output. Cap each write by the remaining headroom as reported by `/dev/audiopos`, accounting for partial writes. Service on room notifications or a deadline before the low watermark; a full ring must still allow command, clock and completion processing. Measure scheduler jitter and underruns under load before tuning. This uses the existing device interface.

A previously deep queue cannot be rewritten. When a context first joins such a stream, drain to the interactive level without flushing another voice. Report that transition separately, with the pre-existing ring fill. For a cold start, measure call-to-open, open-to-first-take and total; target the warm bound plus the measured open time once the device is available. Device contention and reconnects get their own timings. Keep HTML media clocks anchored to device feedback and preserve their existing start-hold safety bound (derived from sink delay and its minimum). A shallower ring reduces actual lead and stall tolerance. Test A/V sync, underruns, and that adjoining or retiring a context neither flushes another voice nor makes its clock jump.

**Silence and ownership.** A running context advances `currentTime` in quanta using a monotonic anchor even during silence or device refusal, as in the mixer's play-on clock policy. Implement resume, suspend, close and statechange in control-message order. Apply Yonder’s document activation rule before allowing audible startup, including auto-resume from source start. A suspended context freezes its clock. Once its last audible tail drains, a silent graph stops requesting sound. The mixer owns device release: when the final voice pauses it keeps the paused stream for `OS64_MEDIA_OUTPUT_PAUSE_KEEP_MS`; when the mix becomes empty it uses `OS64_MEDIA_OUTPUT_IDLE_CLOSE_MS`. Both are currently three seconds. A new effect within the keep can reuse the open handle; a later effect pays the measured cold-open cost. Compare sparse starts on the delayed sink with the time a competing terminal player is held off before tuning the shared keep. Advance time-dependent automation and source completions while silent; sleep until the next relevant deadline when the graph permits. Wake in time for a future onset, and acquire the device for audible output. Preserve frame continuity across handoff and discard stale frames on recovery. The lead request controls writes to an open mixer. It cannot open the device or renew the mixer's keep.

Report `baseLatency` in seconds for the destination's processing and buffering through handoff to the host. Estimate `outputLatency` from the host-side queue and the sink's reported delay to presentation. Keep the two boundaries disjoint, and update the estimate on device or sink changes. The clock may continue during silence with no device handle. [Latency attributes](https://www.w3.org/TR/webaudio-1.1/#dom-audiocontext-outputlatency)

**Headphone keys.** A silent running context or an incidental game effect alone does not take transport controls. For a Web Audio music page with audible output and registered Media Session transport handlers, route Play/Pause to the selected page's handlers through Yonder's existing media-key path. Preserve the paused session's eligibility for Play by the existing selection policy. Without such handlers use the existing HTML media defaults where eligible; a bare AudioContext has no default transport action. Cover an idle game alongside a music player, then a Web Audio music page with explicit handlers. The Media Session spec leaves selection to the browser. Mozilla documents an audible Web Audio page with an explicit session as a real hardware-key interoperability case. [Media Session routing and actions](https://www.w3.org/TR/mediasession/#media-session-routing) · [Mozilla interoperability report](https://bugzilla.mozilla.org/show_bug.cgi?id=2067534)

## Acceptance and release

| Workload | Pass condition |
|---|---|
| Standalone generated drum sequence, no library or network | Capture deterministic PCM in the host core. Verify onsets inside and across quanta, rate interpolation, fades, cancellation, offset/stop and loop wraps. Mono is sample-identical in both ears at unity. Test speaker and discrete downmix of multichannel input. |
| Decode two assets (WAV and MP3), then play 360 starts in pairs over six seconds and a sustained run | Decode each input once. Total worker creations and live workers plateau after warm-up. After tails, event dispatch and forced collection, active sources, gain render inputs and unreferenced wrappers return to baseline. Retained buffers remain usable. |
| Timestamped impulse on immediate and delayed sinks | Run the warm, cold and prefilled-ring cases above; record call, write, first take, presentation estimate, queue depth and underrun deltas. Require the warm latency targets with zero new underruns under the reference workload. Repeat alongside HTML video and record A/V timing. With an otherwise identical video and a running context that never starts a source, require the media-only control's lead policy and no additional underruns. Check return to that policy after the interactive interval expires. |
| Silence, release and contention | With no other audible voice, check the last marked frame drains, then the open handle is released within the applicable mixer keep plus two service intervals. From the end of the burst, allow for queued audio and sink delay as well. Verify an empty ring, no owner, and a successful terminal open while the context still runs. Space effects just inside and outside the keep; record warm-resume and cold-open timings and the competing player's wait. Test a future start across silence, a full mixer, terminal ownership, reconnect, and headphone Play/Pause routing. |
| Lifetime and resource pressure | Test edits after acquisition, source collection with a pending ended listener, close during decode, frame removal, suspension and resume. Fill the render command queue, submit a start, connection and parameter change, and verify their JS return values, ordered application and accounting. Exercise stop and close with a backlog, genuine allocation failure before mutation, and a missed deadline without late replay. Inspect ownership totals and ensure the next realm receives no stale callbacks. |
| Compatibility | Run a direct API page, a library-backed unmodified game and representative pages that feature-detect Web Audio. Record actual audible output, errors, fallback choices and silence after game over on hardware. |

Gate constructors, prototypes and factories together behind `web_audio = on|off` in `yonder.conf`, initially off. Build the switch and test provider first. Under profiling, record requested missing Web Audio members with receiver type, page and count, preserving JS lookup, feature detection and exception behavior. Distinguish a probe from an attempted call when the call site is observable. Collect per-context decode admissions/refusals, worker creations, sources and completions, graph deadlines missed, peak queues, underruns and memory by owner.

For the live-score hardware check, launch `yonder --web-audio=live file:///tests/pages/both-sets-of-rows.html` with scripts and modern features enabled. Play creates a 48 kHz context, writes a stereo pluck and mono bass into 16 kHz buffers, and schedules forty independently pitched sources connected to the destination. Stop closes the context. The page can play again after either a stop or the final completion. The live flag and the configuration switch select the shared graph. The score uses direct buffer connections.

The region fixture at `file:///tests/pages/audio-buffer-regions.html` uses the same live switch. It plays three 125 ms excerpts of one buffer at rates 1, 2 and 0.5, then schedules a zero-duration source. The expected stereo output contains 6,000, 3,000 and 12,000 frames of tone at 48 kHz. The page reports completion after four ended events.

The decode fixture at `file:///tests/pages/audio-decode.html` exercises the promise and callback forms of `decodeAudioData` with a generated WAV and an XHR-loaded MP3. Served over HTTP it fetches the sibling `audio-tone.mp3`. Opened locally it uses an embedded MP3. Encoded inputs are copied before detachment and stay charged to the program through worker cancellation. Workers retain planar blocks under a shared 128 MiB staging ceiling, including block headers. Delivery copies them into the Window's sample-budgeted AudioBuffer and releases the staging blocks before calling script. The two decode workers are created on demand and joined before the window is destroyed.

Before proposing default-on, compare the same compatibility pages with the switch off and on. For each page that newly selects Web Audio, demonstrate working sound or a working fallback and disposition any missing factory that breaks it. Use those observations to rank the remaining follow-ons. Keep WA.1 in review or hardware acceptance until its tests pass and Chris approves the default flip.
