# WORKERS.md — a page's dedicated workers: a thread and a runtime of their own

*Modern Web arc, from MODERN_WEB.md's excluded list ("Workers, service
workers, WebAssembly, WebRTC, WebGL…"). Written by Fable on 2026-11-07 at
`userland` a0af6b11 and made true again on 2026-12-18 against
`opus/chrome-like-2` at 085e2c26b (every function named below was found
in the tree that day), with Chris's three rulings of that day
(§ Rulings), from HTML § 10 (Web workers), § 2.7 (structured clone),
the File API § 9 (blob URLs) and WebIDL's `[Exposed]`. Written the same
day IFRAME.md was revised, because the page that asked for both is one
page: a search engine's unusual-traffic page, whose CAPTCHA is a frame
that constructs a Worker during its `init`, once and with no feature
test, and dies there before it wires the checkbox it just drew. No host
names from the corpus appear here; counts only (`~/os64-corpus`, 349
hosts, read 11/07).*

## What this settles

1. **A dedicated worker is a thread of yonder's with a JavaScript
   runtime of its own.** Not a realm of the page's runtime (a realm
   shares the page's thread and heap, and a worker's whole point is that
   it does not), not a process (os64 has threads; a worker needs the
   page's address space for nothing, but a process per worker would cost
   a task, an ELF and a page table each). The runtime is libjs's, made
   on the worker's thread with its own memory limit, stack limit and
   interrupt flag, and freed on that thread. Two runtimes never share a
   value: everything that crosses is bytes (3), and nothing in libdom's
   page binding is touched from a worker's thread.
2. **The worker's global is a libdom binding with no document.** The
   binding keeps its one struct; a `kind` says whether it is a window's
   or a worker's, and the rows table (modern.c) says for each row which
   globals it is exposed to — WebIDL's `[Exposed=(Window,Worker)]`,
   written down once per row instead of once per member. A worker's
   creation walks the same table with the Worker bit. What a worker gets
   is what the standard exposes to workers and this browser has: events,
   timers, `queueMicrotask`, `console`, `fetch` and its classes, `XMLHttpRequest`,
   `URL`, `TextEncoder`/`TextDecoder`, `atob`/`btoa`, `structuredClone`,
   `Blob`/`File`, `AbortController`, the streams, `crypto`,
   `performance`, `DOMException`, `ImageData`, `createImageBitmap` and
   `ImageBitmap` (IMAGE_BITMAP.md § In a worker), `MessageChannel`, and its
   own: `self`, `name`, `location` (`WorkerLocation`), `navigator`
   (`WorkerNavigator`), `postMessage`, `onmessage`, `onmessageerror`,
   `onerror`, `close()`, `importScripts()`, `WorkerGlobalScope` and
   `DedicatedWorkerGlobalScope`. Nothing of the document's: no `window`,
   no `document`, no node, no `localStorage` (the standard's choice), no
   `alert`.
3. **Everything that crosses is a packed clone.** clone.c's record is no
   realm's but it is the runtime's (its primitives are engine values, its
   keys atoms). It gains a byte form: `d_clone_pack` turns a written
   record into bytes owned by nobody's engine, `d_clone_unpack` turns
   bytes back into a record in the receiving runtime, and `d_clone_read`
   then builds the value as it does for a message between windows. The
   writer, the reader and what is cloneable do not change; a message to a
   worker is "write, pack, cross, unpack, read" and a message to a frame
   stays "write, cross, read" (IFRAME.md § Workers). Transferred
   `ArrayBuffer`s travel as their bytes, which clone.c already copies.
   `SharedArrayBuffer` stays refused: libjs builds without `Atomics`
   (patch 0001) and no page here is cross-origin isolated.
4. **Messages ride mailboxes, and each side's loop takes from its own.**
   The page's `Worker` object owns a pair: the worker's inbox (the page
   writes, the worker thread reads) and the page's inbox (the worker
   writes, the window reads). Each is a locked list of packed clones plus
   a wake: the worker's wake is a bell (`os64/bell.h`: one waiter, many
   ringers, a ring never lost) it waits on with a timeout, so its timers
   need no second mechanism; the window's
   wake is one doorbell bit (`BELL_WORKERS`, beside `BELL_WORK`,
   `BELL_MAIL` and the rest in yonder.c). A message is a task on the
   receiving side, oldest first, as message.c's are: the window's loop
   takes one inbox item per turn per worker and fires `message` at the
   `Worker` object; the worker's loop takes one and fires it at its
   global. Order is kept per direction; the two directions are
   independent, as the standard has them.
5. **A worker's fetches go through the window.** The pool (`os64_work`)
   is the window thread's: "call public operations on the creating
   thread" (work.h). The worker's own script is the window's fetch,
   whole, made by `new Worker` before the worker has a thread, its bytes
   riding the record (§ Threads, step 3). For what the worker's script
   then asks (W2), the worker's binding asks its host for a fetch,
   the host queues the ask on the worker's record, the window submits
   the job as it submits the page's (`request_job_as`, with the worker's
   origin and the referrer its binding resolved), and a streamed body
   travels back through the fetch pipe (fetch_pipe.c) — already a
   two-thread structure with a `ring(ctx)` the writer calls — with the
   worker's thread as the reader and its bell as the ring; an answer
   that comes whole crosses as an item (§ Fetch). `importScripts` is the
   worker script's own fetch, asked again; it and a synchronous
   `XMLHttpRequest` have the worker's loop waiting on its own bell for
   the answer, which blocks the worker alone, as the standard lets a
   worker block.
   Cookies, the cache, mixed content and the record's fetch lines are
   the page's rules, run on the page's thread, so a worker can reach
   nothing the page cannot.
6. **A worker lives from `new Worker` to `terminate()`, `close()`, an
   unrecoverable failure, or its document's departure — whichever is
   first — and its thread outlives it.** A window makes a thread when a
   worker needs one and none is idle; a worker's end frees its runtime
   on its thread and leaves the thread idle for the window's next
   worker; the threads are stopped and joined in the window's leave
   (§ Threads, The window's leave). They are kept because a page
   that starts a worker per job, which many do, would otherwise make and
   end a thread per job, and an ended thread's `thread_t` stays until
   its task is buried (DEBTS: "No PER-THREAD teardown while the task
   lives"; its stacks are released at once, THREAD_STACKS.md). A worker
   is long-lived by default (nothing obliges one to end), so what is
   bounded is workers alive together, `YONDER_WORKERS_LIVE` a window
   (§ Bounds), not threads: a worker past the bound waits for one to
   end.
7. **A worker's script runs under the page's budgets, per task, and an
   overrun ends the worker, not the page.** Each task (the script's own
   run, a message, a timer, a fetch's arrival) has the page's task
   deadline (`execution_ms`, Settings' script time limit); the engine's
   interrupt handler unwinds it as it does the page's; a worker whose
   task overran is ended with a `FAILED worker <address>: over its
   budget` record line and an `error` event at its `Worker` object. The
   standard gives a worker no deadline at all, and a worker spinning
   forever at a whole core is what a tab's spinner does elsewhere; on the
   P5 it is a fan and a slow page, so the page's rule is the worker's
   (§ Rulings 2).
8. **A worker's uncaught error is reported to its page.** HTML's "report
   the error" for a worker: an `ErrorEvent` at the worker's global first
   (its `onerror`); when not handled, an `ErrorEvent` at the page's
   `Worker` object with `message`, `filename`, `lineno`, `colno` and no
   `error` (the value cannot cross); when not handled there either, the
   page's window `error` and the record's `FAILED worker <address>:
   <message>` line. The console lines a worker writes go where the page's
   go (the page's output handle), prefixed with the worker's name or
   address, each line one write (§ Threads, What a worker's thread
   reaches).
9. **Blob URLs come first, as a slice of their own.** `URL.createObjectURL`
   and `revokeObjectURL` are absent today, 112 of 349 hosts call them,
   19 of the 71 hosts that construct a Worker build its script from one
   (`new Worker(URL.createObjectURL(new Blob([code])))`), and both
   challenge pages this doc is for want them (`worker-src blob:` in the
   CDN challenge's CSP; es-module-shims' takeover fetches through them,
   importmap.c's comment). BLOB_URLS.md is W0's design, with FileReader
   beside it. W0 builds the store: `blob:<origin>/<uuid>`,
   one store per page shared by its window and its workers under a lock,
   entries holding the bytes outside any engine, revoked by the verb or
   at the page's departure, fetched by yonder's own door before the pool
   (as `data:` is, `yonder_fetch_data_url`) for pictures, scripts,
   stylesheets, `fetch`, `XMLHttpRequest`, downloads and the worker
   constructor alike. A blob URL made in a worker is in the page's
   store, so a worker can make a picture and the page can show it.
10. **Out of this design, each with its row:** shared workers (4 hosts),
    service workers (34 hosts register one; a service worker is a
    network interposer and a lifetime of its own, and its absence is
    honest: `navigator.serviceWorker` stays undefined so registration is
    feature-tested away), module workers (`type: "module"`: 0 hosts;
    DEBTS "no module workers"), nested workers (`Worker` inside a
    worker), `MessagePort` transfer to a worker (W3; between windows of
    one runtime it is IFRAME.md's F.18, between two yonders
    WINDOW_OPEN.md's lanes),
    `OffscreenCanvas` (33 hosts mention it, every one feature-tested; a
    canvas on another thread is the canvas design's), `WebAssembly` (12
    hosts), `BroadcastChannel`, `IndexedDB` and the Cache API in a
    worker, `Atomics.wait`, `requestAnimationFrame` in a worker, a
    worker's own CSP, and `MediaSource` in a dedicated worker, which
    reaches a `<video>` only through a transferable `MediaSourceHandle`
    and is MSE's design after W3's transfer (DEBTS.md's row for a
    dedicated worker's gaps names it; the window's
    `MediaSource.canConstructInDedicatedWorker` answers `false`). `navigator.hardwareConcurrency` answers in a worker
    what it answers in its page (4, classic.c), which is well under the
    bound on workers alive together: a page sizes its worker farm by it.

## What the tree is today

- **Threads.** `os64_thread(fn, arg)`, `os64_thread_named(fn, arg,
  name)` and `os64_thread_sized(fn, arg, name, stack_bytes)` (libos64
  thread.c) are the verbs, one system call whose fourth argument is the
  name and fifth the stack's size. A thread's stack is
  `THREAD_USER_STACK_SIZE`, 1 MiB, unless its maker asks a size from
  1 MiB to `THREAD_USER_STACK_MAX` (16 MiB) with `os64_thread_sized`
  (§ W1.0, as built). A thread that ends has its stacks released while
  its task lives (THREAD_STACKS.md); its `thread_t` waits for the burial.
  `os64_bell_t` (`os64/bell.h`) is the wait one thread makes for
  another's ring. yonder runs the window thread, the pool's workers
  (`os64_work`, work.c) and the ticker (ticker.c). SCRIPT_STACK.md gave
  the window thread 4 MiB by `PT_GNU_STACK` and the engine 2 MiB of it
  (`yonder_script_stack_limit` over the thread's own `/proc/self/maps`
  row, scripts.c `own_stack_bytes`); its § 6 gives a thread that runs
  no script (the ticker, the work pool) the default 1 MiB, and a thread
  that will run an engine the size it asks with `os64_thread_sized`,
  over which it does its own arithmetic (§ The thread's stack).
- **The engine.** `os64_js_create_with_teardown(&config, policy, …)`
  makes a runtime with `os64_js_limits_t` (memory, stack, source,
  execution ms, jobs per turn); the page's is made in `ensure_runtime`
  (scripts.c) with `OS64_JS_TEARDOWN_RECLAIM`; each runtime has its own
  allocator, memory limit, `JS_SetMaxStackSize`, interrupt handler and
  job queue (runtime.c). QuickJS runtimes are independent of each other
  by construction; what they share process-wide is the class-id counter
  (`JS_NewClassID` is a static counter), which libjs hands out under a
  lock (`os64_js_class_id`, runtime.c), and the statics § Threads
  lists. libjs's standalone default limits assume a 1 MiB native
  stack (`os64_js_default_limits`: 256 KiB of engine stack).
- **The binding.** One runtime holds several since the frames arc:
  yonder (scripts.c) makes a page's in a cluster
  (`os64_dom_cluster_create_with_browser_jobs`, then
  `os64_dom_create_in_realm_with_origin_and_audio` for the window and
  `os64_dom_create_child_with_origin` for a frame's document, a realm
  each; IFRAME.md, LIBDOM.md) or alone
  (`os64_dom_create_with_audio_renderer`). Each installs the classic
  window (classic.c `d_classic_install`, which builds `navigator` beside
  the document's prototypes) and then walks modern.c's rows table,
  `{names[], installer}`, under the `modern` switch; the DOM host holds
  each row to its names. `struct os64_dom` is document-centred
  (`dom->document`, the node prototypes, `dom->url`, `dom->timers`, the
  providers yonder fills). A binding is its owner thread's (dom.h says
  so call by call), which is all a worker needs: its binding is touched
  by its own thread alone.
- **The agent.** Under the Chrome agent a binding's members are Chrome's
  (CHROME_LIKE.md § 4; chrome.c, `d_agent_changed`):
  `os64_dom_set_user_agent`'s provider is read on the owner thread and
  its text copied, and the engine's switches that follow it each take a
  context (`JS_SetErrorDialect`, the member-miss handler, the script
  address handler, the Date zone namer).
- **The clone.** clone.c: `d_clone_write(dom, ctx, value, transfer, n)`
  → `DClone`, `d_clone_read(dom, ctx, clone)`; the record is `DItem`s
  (`JSValue value` for primitives, `JSAtom key`, kind, sub, id, counts)
  and `DData` (bytes, a blob's type and name, an exception's name and
  message, an error's `stack` as a `JSValue`). Blob and File are
  cloneable (blob.c's `DBlob`, bytes the binding owns).
- **Messages.** message.c: `window.postMessage` to itself and
  `MessageChannel`/`MessagePort` (11/07), one queue of tasks run by the
  host (`os64_dom_message_fire`); a port in a transfer list moves to the
  receiving window of the same runtime (IFRAME.md's F.18). Between two
  yonders (`window.open`) a message is a pack on a link and a
  transferred port a lane on it: libdom asks the host with a verb
  (`POST`, `LANE`, `PORT_POST`, `PORT_CLOSE`) and the host hands the
  other side's back (`os64_dom_window_message`, `os64_dom_port_message`,
  `os64_dom_port_closed`; dom/windows.h, WINDOW_OPEN.md §§ WO.2 and
  WO.6, as built). That is the shape a worker's messages take.
- **Fetch.** libdom's fetch.c and xhr.c ask yonder through providers;
  yonder's `request_job` submits to the pool with the page's origin and
  serial; the answer arrives through `yonder_fetch_pipe_t` (head, body
  pieces, end), whose writer runs on a pool worker and whose reader is
  the window, woken by the pipe's `ring` callback; `BELL_BODY` is that
  ring today.
- **Blob URLs.** W0, built as BLOB_URLS.md: the page's store (libdom
  `blob_url.c`, owned by yonder's script host), whose lock is what lets a
  worker name entries in it beside the window.
- **Errors.** event.c carries `ErrorEvent` (its `error`, `message`,
  `filename`, `lineno`, `colno`); the window's `error` event and the
  record's `FAILED script` lines come from scripts.c's `fail_item` and
  `yonder_scripts_failure`.
- **The census.** 71 of 349 hosts construct a Worker; 62 feature-test
  for one (`typeof Worker`, `"Worker" in window`); 72 records say
  `MISSING global Worker`; 3 records die on it (`FAILED … 'Worker' is
  not defined`) — the two challenge pages among them; 18 hosts call
  `importScripts`; 19 construct from a blob URL; 0 ask for a module
  worker; 34 register a service worker (all feature-tested); 4 construct
  a `SharedWorker`.

## The thread's stack

A worker runs scripts on a thread that asked for 4 MiB (ruled, § Rulings
1). The page's engine has 2 MiB under 2 MiB of native headroom because
layout runs under it; a worker's thread runs no layout, no paint and no
parser, only the binding's dispatch frames, the clone and the engine,
whose own worst case SCRIPT_STACK.md measured. It takes the page's
arithmetic all the same (`yonder_script_stack_limit` over the thread's
own `/proc/self/maps` row: 2 MiB of engine in 4 MiB of thread), so a
script recurses as deep in a worker as in its page, and the engine's
stack check does what it does for the page: a script that recurses past
it gets a `RangeError`, never a guard fault. The DOM host's worker
fixture (a deep recursion inside a message handler, under the
sanitizers) proves the headroom is enough.

**The kernel lets a thread ask for its stack** (W1.0, § The cut).
`SYSCALL_THREAD` gains a fifth argument after the name, the stack's size
in bytes:

| The fifth argument | The kernel |
|---|---|
| 0 | the default, `THREAD_USER_STACK_SIZE` (1 MiB): every caller before this one |
| from the default to `THREAD_USER_STACK_MAX` (16 MiB) | that size, rounded up to a page; when the frame table cannot give it the call is refused and no thread is made, as it is when the default cannot be had |
| anything else | `SYSCALL_RESULT_INVALID` and no thread, as a name that breaks its rule |

- **The limit** is the kernel's constant, not the caller's: 16 MiB a
  thread, what a program's main thread may already declare through
  `PT_GNU_STACK`. How many threads a program makes is bounded as it is
  today, by memory.
- **Exact or refused, never silently less.** A caller sizes its engine by
  what it asked. A main thread's fall back to the default
  (`user_stack_frames`) exists because a task must have a first thread;
  a spawned one need not exist.
- **libos64 makes the system call** (thread.c): `os64_thread` and
  `os64_thread_named` pass 0, so a program built before the argument runs
  unchanged over the new library. The header's rule for the name holds
  for the size (every register means something: an old libos64 over a new
  kernel would leave R8 holding whatever it held), so the kernel and the
  library are replaced together. An install does that for the root's
  library; the FAT lifeboat boots the same new kernel over a `/lib` of its
  own that no install delivers, so its programs are refused threads (R8
  read as a size) until the lifeboat is refreshed from a normal boot. A fixture that makes the call raw, to
  hand the kernel addresses and names as they are, writes all five.
- libos64 gains `os64_thread_sized(fn, arg, name, stack_bytes)`.
- **Fixture:** `/tests/threadtest` gains the cases. A sized thread's
  `[stack:<tid>]` row is the size asked and it is that deep (stacktest's
  proof for a main thread); 0 gives 1 MiB; a byte past the limit, and a
  size under the default, make no thread.

It also pays SCRIPT_STACK.md's "a spawned thread keeps 1 MiB" line for
any program that wants otherwise.

yonder's worker threads ask for `YONDER_WORKER_STACK` (4 MiB). A thread
that is refused fails its worker before it runs, with an `error` event at
the `Worker` object and a `FAILED worker <address>: no memory for its
thread` record line: there is one path, and a machine that cannot give
4 MiB would not run the worker's engine either.

**What other browsers give a worker** (their main branches, read
2026-12-18). Firefox asks just under 2 MiB for a worker's thread
(`nsIThreadManager::LargeStackSize()`: 2048 KiB less two pages,
xpcom/threads/nsThreadManager.cpp, asked for in
dom/workers/WorkerThread.cpp) and gives the engine half of it,
`WORKER_CONTEXT_NATIVE_STACK_LIMIT`, 128 × `sizeof(size_t)` KiB, which is
1 MiB on a 64-bit machine: "Half the size of the actual C stack, to be
safe" (dom/workers/RuntimeService.cpp). Blink names no size for a
worker's thread (core/workers/worker_backing_thread.cc; its
`ThreadCreationParams` has no such field), so the thread has its
platform's default, and V8 allows script 984 KB of whatever a thread has
(`V8_DEFAULT_STACK_SIZE_KB`, src/common/globals.h: "Slightly less than
1MB"). Both run a worker's script in about a megabyte. 2 MiB of engine in
4 MiB of thread is above both, and equal to this browser's own page.

### W1.0, as built

- **Kernel.** `syscall_thread` (syscall.c) reads the size from its fifth
  argument and refuses one outside the table with `SYSCALL_RESULT_INVALID`
  before the name is read and before anything is made, logging it under
  `DEBUG_THREAD`. `thread_join_create` carries it to `createThread(task,
  false, stack_bytes, true)`. `user_stack_frames` (thread.c) answers a size
  the frame table cannot give by the kind of thread: one made with
  `mayRefuse`, which is every thread a program asks for, is refused, with
  a `DEBUG_THREAD` line and nothing taken; a task's first thread still
  falls back to the default as SCRIPT_STACK.md § 4 has it. The stack's
  readers already read `esp3Size`, so the maps row, the guard's name and
  the reap follow the size with no change.
- **libos64.** `os64_thread_sized(fn, arg, name, stack_bytes)` (thread.c,
  `os64/thread.h`) makes the call with every register written;
  `os64_thread_named` and `os64_thread` are it with 0. The two fixtures
  that make the call raw (`threadnames`, `badptr`) write the fifth
  register as 0: `badptr`'s bad-name case would otherwise have been
  refused as a size before its name was read.
- **Fixture.** `/tests/threadtest` gains seven cases after its three
  threads: 4 MiB (its row is 4 MiB and a recursion through 3.3 MB of it
  returns), 2 MiB + 1 (its row is 2 MiB + a page), 0 (1 MiB), 1 MiB (the
  lower limit, given: the default asked by its number); 16 MiB + 1
  and 1 MiB − 1, which return negative and never run their function; and
  last 16 MiB, the limit given, with a code of its own (`0x1B2EAD08`),
  since it needs one free 16 MiB run and a correct kernel refuses it on a
  machine with none.
- **Not proved by a test:** that a size in the rule which the frame table
  cannot give refuses the thread instead of handing it the default
  (`user_stack_frames`' `mayRefuse` branch). No size the rule takes is too
  big for a machine this runs on, and the allocator has no way to be told
  to refuse; the branch is five lines read in review.
- **Owed to W1's P5 numbers:** a system call runs with interrupts off
  (wait_if.h), and a sized thread's stack is zeroed and mapped inside it,
  so the longest such stretch grows with the size asked: up to 16 MiB
  where a spawned thread's was 1 MiB. `/sys/cpu/waits` around a loop of
  4 MiB and 16 MiB threads on the P5 says what it costs.
- **The record.** ABI.md's row 33, `os64/syscall_numbers.h`,
  `thread.h`'s `THREAD_USER_STACK_MAX` and `createThread`, SCRIPT_STACK.md
  §§ 4, 6, 8 and 10, and DEBTS.md's stack-size row say so.

### Measured (QEMU, 2026-12-18)

Headless, the default text entry, `-smp 8`: pre-boot tests 40 passed,
0 failed; post-boot 38 passed, 0 failed; late 10 passed, 0 failed.
`testrun threadtest`, `stacktest` and `badptr` pass (`badptr: 204 bad
pointers refused, none followed`); `/tests/threadnames` exits its pass
code `0x7A3E0000`; the whole ring-3 suite, 82 passed, 0 failed, 10
skipped (the GUI fixtures, on a text boot).

## Threads (yonder `worker.c`)

**The threads.** A window makes a worker thread (`os64_thread_sized`,
named for what it is) when a worker needs one and none is idle, and
keeps it until the window leaves, where it is stopped and joined
(below); each runs `worker_thread`: wait on its bell for an assignment,
serve it to its end, free everything on this thread, go back to
waiting. At most `YONDER_WORKERS_LIVE` workers of a window are alive
together (§ Bounds), so that is also the most threads a window makes.
An assignment is a `Worker` record: the script's URL and the page's
base, the script itself once the window has fetched it (step 3), the
worker's name, its credentials mode (parsed, applied by the page's
fetch), the owning document (the binding whose realm ran the
constructor, the window's or a frame's: IFRAME.md § Workers), the agent
it was born under (§ The binding), the two mailboxes, the serving
thread's bell, and the state (`waiting`, `starting`, `running`,
`closing`, `ended`) written under the record's lock. A thread is handed
its record through a slot in the thread's own struct, written by the
window and taken by the thread under the thread's lock; a wake that
finds the slot empty waits again. The bell is the thread's, kept by its
ringers under the record's lock while it serves that record and taken
back under it at the record's end; it is closed after the thread is
joined, when no ringer is left, which is bell.h's rule. A worker past
the bound queues (`new Worker` returns at once in every case, as the
standard's constructor does; the worker's script simply starts when one
alive has ended); the queue is per window, oldest first.

**Serving a worker, on its thread:**

1. Make the runtime: `os64_js_create_with_teardown` with limits
   `{YONDER_WORKER_MEMORY, the stack § The thread's stack gives, the
   page's source bytes, the page's execution_ms, the page's jobs per
   turn}`, `OS64_JS_TEARDOWN_RECLAIM`, the console on the page's output
   handle in line mode with the worker's prefix (What a worker's thread
   reaches, below).
2. Make the binding: `os64_dom_create_worker(runtime, &settings,
   &outcome)` with the script's final URL (what `WorkerLocation` gives
   after a redirect), its origin, the worker's name, agent, the clock
   and the providers (§ The binding), the network provider among them,
   which is the relay (§ Fetch).
3. The script is already in the record. **The window fetched it, whole,
   before the worker was given a thread**: `start` submits it as the
   page submits a `src` script's (a classic script, the worker's URL,
   `Sec-Fetch-Dest: worker`, the page's credentials mode applied, the
   page's cache) and the answer puts the bytes, the MIME verdict and the
   final URL into the record on the window's thread. A refusal (a
   network failure, a non-script type by the standard's MIME rule, a
   blob URL that was revoked, a cross-origin URL — a dedicated worker's
   script must be same-origin or a blob/data URL of the page's) ends the
   record before any thread or runtime is made for it, with an `error`
   event at the `Worker` object and no `ErrorEvent` detail, which is
   what the standard fires for a script that could not be fetched. A
   thread is given only to a record whose script is in hand, so a slow
   fetch holds no thread and does not count toward
   `YONDER_WORKERS_LIVE`; a departure or `terminate()` with the fetch
   out cancels it as a page's request is cancelled. What the worker's
   own script asks for goes through the relay (§ Fetch).
4. Run it as a classic script in the global, under the task deadline;
   drain the job queue (microtasks). Then loop: `os64_bell_wait(bell,
   until the next timer)`; on wake take one: a `closing` mark (→ step
   5) before all; an inbox message (fire `message`), a task the binding
   queued for itself (a port's message) and a due timer in the order they
   were queued (MODERN_WEB.md § The order of the queued tasks); and a
   request's news (a whole answer, or a pipe's head, piece or end, handed
   to the binding as the window does for the page) behind the inbox and
   ahead of the binding's own, but not twice running while it has one due.
   Each is a task: deadline
   armed, microtasks drained after, the outcome read; `LIMIT` or
   `FAILED_RUNTIME` → step 5 with the record line § What this settles 7
   names; an exception → § What this settles 8's report, and the loop
   goes on.
5. End: drain the binding (its timers, listeners and requests, as a
   page's are); take the runtime back under the lock and free it
   (`RECLAIM`) outside it, so the window's cancel never lands on freed
   memory; then `os64_dom_free` the binding, after the runtime as a
   page's is, since the runtime's last collection finalizes the
   binding's objects (a `MessagePort` among them) and they read the
   binding; under the lock drop the worker inbox's items not yet
   taken (a message to an ended worker goes nowhere, as the standard
   says), take the bell back, mark `ended` last and release the lock,
   which is the thread's last touch of the record; ring the window
   (`BELL_WORKERS`) so the `Worker` object learns the end and the record
   gets its line; return to waiting, or return for good when the window
   is leaving.

**The window's side.** `new Worker(url, options)` in the page's binding
calls the host's `worker_start(dom, url, name, credentials, out)`
(a provider, as the fetch is): yonder resolves the URL against the
page's base, refuses what step 3 would (so the constructor throws
`SyntaxError` for an unparseable URL and `SecurityError` for a
cross-origin one, synchronously, as the standard does), makes the record
and the mailboxes, assigns a thread or queues, and hands back a handle
the `Worker` object holds. `Worker.prototype.postMessage` writes, packs
and appends to the worker's inbox and rings the worker's bell;
`terminate()` marks `closing`, cancels the runtime
(`os64_js_cancel`, which js.h already names "the cross-thread
operation": sticky, so the worker's next engine check unwinds with
`CANCELLED` and no task of it runs again), and drops the page's inbox for that worker, so no
message of it is heard after the call returns, as the standard requires.
The window's loop, on `BELL_WORKERS`, walks the window's workers: one
inbox item each per turn, fired at its `Worker` object as a task through
message.c's machinery (the packed clone unpacked and read in the page's
realm); an `ended` note → the `Worker` object's `error` when the end was
a failure, the record line, and the handle's release. **A `Worker`
object is never collected while its worker lives**: the binding keeps a
table of its live workers and holds each object strongly from `start`
until the window hands it the end (`os64_dom_worker_ended`: `error` when
the end was a failure, the object's handle cleared, the object let go
of) or the binding is drained. The commonest use there is depends on it:
`new Promise(r => { const w = new Worker(u); w.onmessage = e =>
r(e.data); })` holds `w` from nothing reachable, and a collector that
freed the pair would end the worker and leave the promise unsettled.
Chrome keeps such a worker and delivers its message (the kit's capture,
`workers/chrome-gc/`, after four forced collections); HTML's entangled
ports are the reason. So no host verb is called from a finalizer, a
`terminate()`d object stays held until its end is taken (which nothing
can observe; libdom drops a message for it), and a page that makes
workers and drops them keeps them until its document departs,
`YONDER_WORKERS_LIVE` bounding that.

**Departure.** A document's departure (`page_departs` for the window's;
a frame's retiring for a frame's, which leaves its parent's workers
alone) drains its binding, and the binding tells the host each worker
it still holds (the provider's `owner_gone`), which marks every worker
that document owns `closing`
and cancels each runtime (`os64_js_cancel`), then goes on; it does not
wait; the record and the mailboxes stay the window's until the thread's
`ended` note, as js.h asks ("callers keep the runtime alive until
requesting threads have stopped using its handle"). A worker's
thread notices at its next engine check or its next wake (the window
rings its bell as well, for a worker asleep in its wait),
unwinds, and ends. The runtime's memory is the worker's thread's to free; the page's
departure holds nothing of it. A navigation away from a page whose
worker is mid-compute therefore costs the page nothing and the worker's
core until the interrupt lands, which the engine checks every few
thousand instructions.

**The window's leave** is not the process's end: yonder's leave (the end
of `main`) is an orderly teardown that stops the ticker, destroys and
joins the pool, departs the page, frees the scripts, joins the media
sessions, writes the cookie jar and closes the window, and a worker
thread alive through it could ring `g.win` after it is closed (the next
handle opened is the cookie file's: bell.h's hazard) or be inside the
blob store as it is freed. So the workers are one more join, in the
pool's manner. Early in the leave, before the pool's destroy so they
unwind while it works: every record `closing`, every runtime cancelled,
every thread told it is leaving, every bell rung. After the pool's
destroy and before `page_departs`: each thread joined by its handle, its
bell closed (its ringers are gone, so bell.h's rule is kept by order),
every record freed, under a leave mark of its own so the leave's times
say what the workers cost. A serving thread ends its record as at any
other end and then returns; an idle one returns on the ring. The window
holds no lock a worker thread takes while it joins.

**What a worker's thread reaches**, beside its runtime and binding, and
how each crosses to the window. None writes the page's record, the
console's store or any other state of the window's.

| Hook | Crosses as |
|---|---|
| console (libjs's output handle) | the page's handle in libjs's line mode (`os64_js_install_output_lines`): each line gathered and written in one `os64_write`, beginning with the worker's prefix, so lines from two threads never interleave inside a line, where the page's mode writes a line in pieces |
| `failed` (an unhandled rejection, a listener's caught error) | an item on the page's inbox, which the window records in order with the messages |
| an uncaught error | an `error` item on the page's inbox (§ What this settles 8) |
| `broken`, `refused` | a count and the first sentence, kept in the record under its lock and taken with the end |
| the census of missed names (CL.29) | a tally of the worker's own, written by its thread alone, stored in the record at its end and folded into the page's record with the end note |
| `entropy`, the clock | system calls; any thread. `timing` is NULL, so the worker's time origin is its binding's creation, as HTML gives a worker |
| the agent's text, the limits, the machine's memory | copies in the record, made on the window's thread by `start` |
| `blobs` | the page's store, which has its own lock (blob_url.c). It must outlive every worker given it: `start` holds it (`os64_dom_blob_store_hold`), freeing a record lets go, and the scripts host's free is the same let-go; whichever comes second frees it, on the window's thread, so a page's departure and its workers' ends may come in either order |
| the document's hooks (`alert`, `write`, `focus`, `zoom`, `script_connected`, `script_ran`, `activate`) | none: NULL in a worker |

**What two runtimes share.** A class id is process-wide
(`JS_NewClassID`'s static counter), and libjs hands them out under a
lock (`os64_js_class_id`, runtime.c): a worker's install takes each of
libdom's slots through that lock before its thread reads one, and finds
there the id the window's install wrote. `JS_NewClass` is per runtime
and needs none. Every other static answers to one sentence: written
before a second thread can exist, or under a lock, or by nobody once the
program has started. libdom's and libjs's, as found on 2026-12-18, for
the audit (W1's line in § The cut; its builder derives the list again
and states each one's rule):

- `s_host_names` (core.c), a table every install writes: it needs a
  rule.
- The buffer classes learned lazily (encoding.c `buffer_classes_known`)
  and the `*_mark` words (crypto.c, encoding.c, subtle.c).
- The shorthand table (view.c `kShort`): a window's alone, so a worker's
  install must never reach it.
- The self-hosted scripts' compiled caches (libdom streams.c, libjs
  intl.c), which claim a slot by state before filling it, and intl.c's
  Date zone under its own lock: written for this, and proved by the
  fixture below.
- Counters the DOM host reads (`s_steps`, `s_record_probes`):
  unsynchronized by their own comments, and read by nothing that
  matters.

The DOM host's two-thread fixture under ThreadSanitizer is the proof
that outlives the list. A static written once is written by the first
case to reach it in a process, so its first write is proved only where
two bindings are made together, and their scripts started together, as a
process's first case: the fixture's script runs that case alone in fresh
processes before the rest. A thread that takes a lock the other released
is ordered after all the other did before it, which is why the scripts
start together and touch the statics learned once before anything that
locks.

## The binding (libdom)

**Kinds.** `struct os64_dom` gains `kind` (`D_KIND_WINDOW`,
`D_KIND_WORKER`). Every door that makes a binding today sets WINDOW;
`os64_dom_create_worker` sets WORKER, takes no document, makes a binding
that stands alone in its runtime (no cluster: a worker has no frames)
with the browser's job and report policy
(`os64_dom_create_with_browser_jobs`'s), and builds the global from the
worker floor plus the rows exposed to workers.

**Exposure.** modern.c's row names what it puts on each kind of global,
per WebIDL's `[Exposed]`: `names` for window (NULL: not a window's) and
`worker` for a worker's (NULL: not a worker's; `kSame`: the same names;
or a list of its own, for a row whose window gets more, whose installer
asks `d_is_worker` for the difference — browsing, message, performance,
DOMRect and EventTarget's rows). An installer run in a worker never
reads `dom->document`, which is NULL there; the event layer's three
helpers that read it (the body's reflected handlers, the document's
place in a path, the attribute mask) answer "none" without one. There is
no classic split: the classic installers are a window's, and a worker's
binding runs none of them; it borrows classic.c's navigator members for
`WorkerNavigator` (`d_worker_navigator_install`), so the two navigators
answer alike. WorkerGlobalScope's members that a window's
global has as its own (the timers, `atob`, `performance`, `origin`, the
error handlers and the rest of WindowOrWorkerGlobalScope's) are
installed on a worker's global by the rows the two share and then moved
to WorkerGlobalScope.prototype, where WebIDL and Chrome have them
(worker.c's `d_worker_scope_settle`). Its floor is the event layer (`Event`,
`EventTarget.prototype`, the global made an event target) and the
timers, installed by core.c's worker install; the rest of what every
global has is the rows' (`CustomEvent`, `ErrorEvent`, `MessageEvent`,
`PromiseRejectionEvent`, `queueMicrotask`, `atob`/`btoa`,
`structuredClone`, `DOMException`), `console` is libjs's, and `self`,
`location` and `navigator` are the worker scope's row. The DOM host
holds a worker's global and WorkerGlobalScope.prototype together to the
floor and the table's worker names exactly, and the prototype to
Chrome's order, as it holds window's to its names (`--worker`, which also refuses each of the creation's allocations
in turn); what the standard exposes to `DedicatedWorkerGlobalScope` is
checked against the kit's Chrome capture run in a worker.
In W1 the fetch, XHR and FileReader rows are a window's: their worker
half is the relay's (W2).

**The worker's own members** (worker.c in libdom, a modern row exposed to
workers alone): `WorkerGlobalScope` and `DedicatedWorkerGlobalScope`
prototypes (the global's prototype chain, so `self instanceof
DedicatedWorkerGlobalScope`), `self`, `name`, `location`
(`WorkerLocation`: `href`, `origin`, `protocol`, `host`, `hostname`,
`port`, `pathname`, `search`, `hash`, every one read-only, answered by
url.c's `d_url_part` over the worker's URL — the same function the
hyperlink mixin brief asks for), `navigator` (`WorkerNavigator`:
`userAgent`, `language`, `languages`, `onLine`, `platform`,
`hardwareConcurrency`, `appName`…, the page's `Navigator` less what
WebIDL exposes to windows alone; under the Chrome agent, § The Chrome
agent in a worker), `postMessage(message,
transfer)` and `postMessage(message, {transfer})` (write, pack, hand to
the host's `worker_post`), `onmessage`, `onmessageerror`, `onerror`
(HTML's `OnErrorEventHandler`: its five-argument special form),
`onlanguagechange`, `onoffline`, `ononline`, `onrejectionhandled`,
`onunhandledrejection`, `close()` (sets the closing flag: the current
task finishes, no further task runs, the host ends the worker), and
`importScripts(...urls)`: each URL resolved against the worker's URL,
fetched through the relay in order with the worker waiting, compiled
and run as a classic script in the global, in order, the first failure
thrown as a `NetworkError` (a fetch) or the script's own error; a call
after `close()` runs nothing and throws nothing, as the standard says.

**The `Worker` interface** (worker.c in libdom, a modern row exposed to
windows and workers both — a nested worker is out of scope, so in a
worker the constructor throws `NotSupportedError` until it is in):
`new Worker(scriptURL, {name, type, credentials})`: `type: "module"`
throws `NotSupportedError` (DEBTS); the URL is parsed against the
global's base, the host asked (§ The window's side), and the object is
an `EventTarget` with `postMessage(message, transfer)`,
`postMessage(message, {transfer})`, `terminate()`, `onmessage`,
`onmessageerror`, `onerror`. Its `postMessage` before the worker's
thread has started queues in the inbox like any other, and the worker
hears it after its script's first run, as the standard orders.

**A worker is a link.** What libdom asks its host for a window another
yonder holds (dom/windows.h: a verb, a pack whose ownership passes on
OK, the other side's messages handed back from the host's loop) is what
it asks for a worker, except that where a window's link answers FULL a
worker's inbox grows (§ Bounds): `POST` both ways,
and for W3 `LANE`, `PORT_POST` and `PORT_CLOSE`, since a pack already
names the lane of each port it carries. The provider is the worker's own
(`os64_dom_workers_t`: `start`, the link verbs, `terminate`), because a
worker has no `closed`, `location`, `focus` or navigation and a window
has no `terminate`; the lanes' code is message.c's and is called, not
copied. Of windows.h's functions a worker's link calls the ask and
answer types and `os64_dom_pack_free` as they are, and the lane
functions in W3; not `os64_dom_window_message`, which fires at the
window, checks a target origin and makes a `source` handle, where a
worker's message fires at the `Worker` object or the worker's global
with origin `""` and no source: `os64_dom_worker_message` beside it
shares its unpack, read, `messageerror` and port-landing body.
**A worker's link token** is `(serial << 4) | 15`. links.c's tokens are
`(generation << 4) | (slot + 1)` with `slot + 1` at most 9, so the two
allocators never meet, and a token stays small and prints as the
record's others do; links.c asserts statically that its slots stay below
14, since the two now depend on each other.

**The Chrome agent in a worker.** CHROME_LIKE.md § 4's state is the
binding's, so a worker born under the Chrome agent is Chrome's worker in
everything a script inside it can see, and a site's check that runs in a
worker meets what it meets in Chrome. `WorkerNavigator` answers what the
page's `Navigator` answers for each member both have, `userAgentData`
and `deviceMemory` among them, and has none of the window's alone; the
worker's context takes the V8 error dialect with its captured frames and
`Error.captureStackTrace` (CL.11, CL.12, CL.30), and prints a native
function as Chrome does (CL.7); every function's name and length (CL.6)
are every agent's, a worker's included. Which members a worker's global
and its navigator have under the Chrome agent is read from the kit's
Chrome for Testing (the Chrome-likeness probe run inside a worker,
§ The oracle), never from memory, and chrome.c's table carries the kind
of global beside the agent so the window's answer and the worker's are
one row. A worker keeps the agent it was born under: its record carries
the text, since the provider is the window's thread's and is never
called from a worker's, and a worker started after the agent changes has
the new one. A worker's requests carry the page's lines in the page's
order, less the client hints (§ Fetch). A worker's member census (CL.29)
is its own tally, handed to the page's record with the `ended` note and
never written across threads.

### Secure contexts

A worker's global is a secure context when its owner is one, and its own
address is not asked: HTML judges a WorkerGlobalScope by its owners, and a
blob: or data: script's address cannot say who made it. The owner's answer
(`os64_dom_secure_context`, `d_secure_context`'s for its binding) is taken
once, inside `new Worker`, carried in the worker's record, and given with
the binding's settings (`os64_dom_worker_settings_t`'s `secure`), before
anything is installed; `d_secure_context` answers it for the worker from
then on. So `isSecureContext` and every `[SecureContext]` member agree:
`crypto.subtle`, `crypto.randomUUID`, `SubtleCrypto` and `CryptoKey`, and
under the Chrome agent `navigator.deviceMemory` and
`navigator.userAgentData`. A worker started by a blob: or data: address
has the members the same owner's worker at its server's address has, name
for name.

Read in Chrome 159 and Firefox (the frames-f3 kit's `*_f37wc_*.txt`, and
`*_f37sf_*.txt` for the frames, each asked from the page's own server), and
answered here for such a page. (A `file:` page is a secure context too, but
its origin is opaque, so the one worker it can make is a data: one.)

| Owner | Worker's address | Chrome 159 | Firefox | yonder |
|---|---|---|---|---|
| a secure page, or its about:blank or srcdoc frame | its server's, blob: or data: | true | true | true |
| an insecure page, or its about:blank or srcdoc frame | its server's, blob: or data: | false | false | false |
| a secure page's sandboxed srcdoc frame | data: | true | true | true |
| a secure page's sandboxed srcdoc frame | blob: | false | true | none is made: the constructor throws (DEBTS.md, a page whose origin is opaque) |
| an insecure page's sandboxed srcdoc frame | data: | false | false | false |
| an insecure page's sandboxed srcdoc frame | blob: | false | false | none is made, as above |

**What a `crypto.subtle` operation meets at a worker's end.** The work is
done on the call, on the worker's thread, and its promise is settled by a
timer of the worker's binding, or on the call too when no timer can be had
(`settle_later`), so an answer never leaves the thread that made it and
none can reach a realm that is gone. The table is the timer's.

| State | The realm's crypto objects | An operation under way | Its promise |
|---|---|---|---|
| running | the worker's own, in its engine's memory and under its limit | done on the call | settled in a task of the worker's |
| `close()` called | alive until the task ends | finishes, being on the call | not settled: no task runs after this one. Firefox's answer; Chrome settles it (DEBTS.md) |
| `terminate()`, or the owner departs | alive until the thread leaves the call | the call is not interrupted: it finishes, and the engine's cancel ends the script after it (a PBKDF2 count can make that long: DEBTS.md) | never settled, and nothing is posted |
| ended | freed with the runtime on its own thread, a key's bytes cleared by its finalizer | none | none |

The proof: `test_dom_host.sh --worker` (a binding made each way, at five
addresses) and `YONDER_WORKERS_ONLY=1 tools/test_yonder_scripts_host.sh`
(each row of the first table, the member sets on a secure and an insecure
page, one operation of each algorithm against Chrome's bytes, the errors,
and a worker terminated with an answer queued).

**The packed clone** is BUILT (`userland/libdom/clone_pack.c`, by
WINDOW_OPEN.md's WO.1, which needed it first; its § WO.1, as built is the
record): `d_clone_pack(ctx, clone, &length) → bytes`, freed with
`d_clone_pack_free` from any thread, and `d_clone_unpack(dom, ctx, bytes,
length, &refusal) → DClone`. A context and not a runtime, because this
engine reads and makes strings and atoms only through one; unpack takes
the binding because a BigInt beyond 64 bits is made through its held
`BigInt`. The item array is written as a header and items; a primitive
`value` becomes a tagged scalar (undefined, null, bool, int32, float64, a
BigInt in 8 bytes or as decimal text, a string as the engine's own UTF-8,
which keeps lone surrogates); a `key` atom becomes its index when it is
one and its text otherwise; a `DData`'s bytes, type, name, message and
`modified` are copied; an error's `stack` string is a string; a CryptoKey
is its shape and its material, and the reader takes only one this browser
makes (WEB_CRYPTO.md § A key in a message). Unpack
rebuilds the items in the receiving runtime (atoms interned there,
strings made there) and `d_clone_read` is unchanged. A pack is charged
to no engine (one buffer of libos64's heap). It is much denser than the
record it makes: the receiver's cost is the record's, about 150 bytes an
item, which is why a pack holds at most 2^20 items, a CryptoKey counted as
8 of them, and 2^20 digits of
long BigInts. A worker meets those bounds too, as a `DataCloneError` at
the sender where `structuredClone` would copy (DEBTS.md). The unpacker
trusts no byte, and its NULL means one of two things a receiver tells
apart: a refusal (a rule named, a `messageerror`), or the receiving
engine's own failure (memory, the deadline), which is not one. A page can
make a pack the reader refuses, though only by contrivance: a getter
that shrinks a resizable buffer under views already written, so their ends
past its bytes sum past the pack's bound (DEBTS.md).
A record unpacked whose `d_clone_read` throws a catchable error is a
`messageerror` too, which is where HTML's deserialization failure goes
anyway.

**The blob URL store** (W0, url.c or a `blob_url.c`): `d_blob_url_create
(store, blob) → "blob:<origin>/<uuid>"` copies the Blob's bytes and type
into an entry the store owns (libdom memory, refcounted so an entry
being read by a fetch outlives its revocation); `revokeObjectURL(url)`
removes the entry when the URL's origin is the caller's; the store is
the page's (`os64_dom_blob_store_t`, made by yonder per Page, handed to
the window's binding and every worker's, locked, since a worker thread
writes it); yonder's fetch door asks `os64_dom_blob_url_take(store, url,
as, answer)`, as the asking document's origin (BLOB_URLS.md § 6), before the pool for every request kind, serving the bytes with the
entry's type as a 200 answer (the standard's "blob URL fetch"), and a
missing or revoked entry is a network error. The uuid is `crypto.c`'s
`randomUUID`. A blob URL's origin is its inner origin (url.c already
answers it), so a page cannot mint one for another origin.

## Fetch (the relay)

A worker's binding has a network provider as the page's does
(`os64_dom_set_network`), called on the worker's thread. A request
crosses to the window and is run there, by the page's rules, as the
page's own requests are; only the answer's bytes cross back, through a
fetch pipe the worker's thread reads. The lifetimes are in W2's design
state (the kit's `workers/W2_DESIGN_STATE.md`, Fable's read folded in);
what follows is the shape.

- **The request.** The provider's `start` makes a relay on the worker's
  thread, and with it the pipe, whose `ring` rings that thread's bell.
  A copy of the request, holding the pipe's writer side and a blob
  entry's hold, goes on a queue of the record's own: not the page inbox,
  which the owner's task turn drains one item a turn while it serves,
  because a request is no task of the owner's. Its bytes count against
  the page direction's inbox bound; one that would pass it fails as a
  network error and the worker lives. The window drains the queue at
  every turn of its loop and builds the job as the page's
  (`request_job_as`), with the worker's origin and its own referrer and
  policy, which its binding resolved against the worker's own address.
  Cookies, the cache, the preflight cache and mixed content are the
  window's, as the page's are.
- **What it says of the browser.** The agent preset's lines, in the order
  a page's request has them, without the client hints (`sec-ch-ua`,
  `-mobile`, `-platform`): Chrome sends the three on a document's
  requests and on none a worker makes. The request says a worker asks
  (`way_metadata_t`'s `from_worker`), which its preflight and every hop of
  its redirects carry; the destination cannot say it, a page's `fetch`
  having the same one. The requests below were read in Chrome 159 over
  HTTP/1.1 (the frames-f3 kit's `workerscope/reports/chrome4-requests.txt`),
  and yonder holds every request of a worker to the one rule they show:

  | The request | Client hints |
  |---|---|
  | a worker's own script | none |
  | a worker's `fetch` and `importScripts`, to its own origin or another | none |
  | a worker's `XMLHttpRequest`, async and sync, to its own origin | none |
  | a worker's `fetch` and `importScripts` a redirect takes to another origin | none on either hop |
  | a `blob:` worker's `fetch`, a `data:` worker's, a frame's worker's | none |
  | a preflight, a page's or a worker's | none |
  | the page's own: scripts, a module and its `import()`, `fetch`, `XMLHttpRequest`, a redirect's hops, while a worker lives and after | all three |

  A page's `fetch` and its worker's share a kept reply, as in Chrome (a
  `data:` worker's does not: DEBTS.md, its cache partition). One whose
  `Vary` names a hint is not shared: Chrome keeps it, finds the other's
  request does not match, and asks again; yonder's fetch job cannot say
  what a `Sec-` line held, so it keeps no such reply (SCRIPT_CACHE.md,
  `request_value`).
- **The answer.** A body from the network streams down the pipe: the
  worker's loop hands its head, its pieces as the binding asks, and its
  end to its own binding's `os64_dom_fetch_head/_body/_end`, the page's
  three verbs on another thread. An answer that comes whole (a blob, a
  data: URL, a cache hit, a refusal, a network error) is the job's
  product, which the window moves at the reap onto an answers queue of
  the record's, never into the pipe: the pipe's writer waits once
  16 MiB are unread, and the window never waits on a worker. Answers
  count against the worker direction's inbox bound; one past it is
  replaced by a network error, with a FAILED line, and the worker lives.
- **The ring.** A writer decides to ring under the pipe's lock and rings
  after releasing it, when the worker may have ended. The bell it rings
  is the thread's, made with the thread and closed after its join in the
  window's leave, which destroys the pool (joining every job) first; a
  late ring wakes a thread that looks and finds nothing. A cancelled pool
  job is never reaped (work.h), so nothing about a record's life waits
  on one.
- **The ends.** The window is the one dropper of a record's request
  queue, at the turn that finds it closing, and cancels that record's
  jobs then. The worker lets go of every live relay's reader side before
  it writes ENDED. With no pool (it broke), every request is a network
  error.

`importScripts` is not the relay: a classic script is fetched `no-cors`
and run whole, and the fetch job's product for a page has no body for an
opaque answer. It is W1's script fetch (the script job, destination
`script`), asked for by the worker and waited for, its whole answer on
the answers queue.

`importScripts` and a synchronous XHR wait: the worker's loop waits on
its bell, inside the task that asked, until that request's answer is
whole, taking nothing else; messages, timers and other requests' news
queue behind. It gives up when the task's deadline passes or the worker
is closing. The window never waits on a worker, only the worker on the
window, so the window's loop cannot deadlock on a worker.

## Bounds

One constant each, with the reason, in worker.h (ruled, § Rulings 3:
constants, each changed in one place, and no `yonder.conf` key):

- `YONDER_WORKERS_LIVE` 16: the workers of one window alive together. A
  page sizes a farm by `navigator.hardwareConcurrency`, which answers 4,
  and the libraries beside the farm each keep a worker that never ends;
  sixteen is room for both. A worker past it queues (§ Risks named).
  Firefox's own bound is 512 a domain (`MAX_WORKERS_PER_DOMAIN`,
  dom/workers/RuntimeService.cpp, read 2026-12-18).
- `YONDER_WORKER_MEMORY` 64 MiB per worker runtime (libjs's standalone
  default), against the page's `script_memory_mb`. A limit and not a
  reservation: a runtime holds what its scripts use.
- `YONDER_WORKER_STACK` 4 MiB a thread (§ The thread's stack), under the
  kernel's 16 MiB limit. These are real frames from the thread's making
  to its join in the window's leave: sixteen threads are 64 MiB.
- The task deadline: the page's (`execution_ms`), ruled (§ Rulings 2).
- `YONDER_WORKER_INBOX_BYTES` 256 MiB a direction. A count would be the
  wrong unit: packs are bytes no engine's memory limit counts, so a side
  posting faster than the other reads would grow this process until the
  machine had no memory. An inbox is a ring (64 slots, doubling under
  its lock, the one allocation that lock is held across), and each item
  tallies its pack's length plus 64 bytes for its slot and allocation.
  An append that would pass the bound is not made: the poster frees the
  pack, the worker ends as a failure (`FAILED worker <address>: its inbox
  passed 256 MiB`, or `its page's inbox passed 256 MiB`), and the page
  hears `error` at the `Worker` object. The record keeps each inbox's
  high-water mark in bytes. A post never waits for its reader: the
  nested wait (§ Fetch) is a request's alone.

## The record and the replay

The record (diag.c) gains one fact line, `workers: <n> started, <m>
ended, <k> terminated, <f> failed, at most <p> at once, <q> waited for
one to end`, and per-worker lines like a script's: `worker <address>: ran
<n> tasks in <t> ms, heap peak <h> MiB, inboxes peak <a> and <b> KiB` on
end (the worker's inbox, then its page's), and the
`FAILED worker <address>: <why>` lines § What this settles 7 and 8 name.
A worker's fetches are the page's fetch lines, marked `(worker)`. With
`keep_pages` on, a worker's script is kept as kind `script` with its
address — the index already has the kind — so a kept page replays with
its worker scripts answered from disk; a blob-URL script is kept with
the blob URL as its address and the bytes as they were. The replay
harness (`tools/test_yonder_replay_host.sh`) runs worker threads for
real on the host (pthreads behind an `os64_thread_sized` shim).
`MISSING global Worker` leaves the census the day W1 lands.

## The oracle

- **WPT** at the runner's pin: `workers/` — `constructors/Worker/`,
  `semantics/structured-clone/`, `semantics/interface-objects/` (the
  exposure test: which names a dedicated worker's global has — the
  `[Exposed]` table's proof, with the expectation file listing what this
  browser lacks by name), `semantics/multiple-workers/`,
  `semantics/reporting-errors/`, `semantics/run-a-worker/`,
  `Worker_terminate*`, `Worker_dispatchEvent_ErrorEvent.htm`,
  `importscripts_*`, `WorkerLocation*`, `WorkerNavigator*`,
  `postMessage_*`, `name_property.html`; `workers/modules/` and
  `workers/shared*`, `workers/semantics/encodings`' service-worker
  pages excluded by name. `FileAPI/url/` for W0 (`url-format.any.js`,
  `url-with-fetch.any.js`, `url-with-xhr.any.js`, `url-revoke`,
  `url-in-tags.window.js`). The `.any.js` pages run in the worker
  scope too (the runner's `.any.worker.html` variants), which is how the
  exposure table is exercised row by row: every `.any.js` test this
  browser passes in the window must pass in a worker unless the
  expectation file says why.
- **DOM host:** a two-runtime, two-thread fixture under the sanitizers
  (the host build's pthreads): a worker binding made with no document,
  every exposed member touched once; the pack/unpack round trip over
  clone.c's whole cloneable list, with a mutant per tag; a message each
  way; `terminate` mid-task (the interrupt lands, the runtime frees
  clean under ASan); `close()` inside a handler; the deep-recursion
  stack case; what two runtimes share (a worker's binding made before
  any window's, and one made while a window's is being made, under
  ThreadSanitizer); the Chrome agent's worker (each member the capture
  lists, present or absent by kind and agent, and the error dialect);
  the blob store under two threads with a revocation racing a read.
- **The kit's Chrome** (Chrome for Testing, headless, on 127.0.0.1): the
  Chrome-likeness probe's page run inside a dedicated worker, captured
  once and kept beside the window's capture; yonder's worker under the
  Chrome agent is compared with it member by member.
- **Scripted-page host (yonder):** a page starting a worker, posting,
  hearing, terminating; the queue (one worker more than the bound, which
  starts when one ends); a frame's worker ended by the frame's departure
  with its parent's left running; departure with a worker mid-loop; the
  fetch relay (a worker's `fetch` answered from the harness's wire, an `importScripts` of two files in
  order, a synchronous XHR); a worker's uncaught error reaching the
  page's `onerror` and the record; a blob-URL worker; the record's lines.
- **QEMU:** `make run-net` loading a page that starts a worker from a
  blob URL and shows what it posts back; then the P5 on the two
  challenge pages, by outcome and not by name (the CAPTCHA frame's
  checkbox wires, which IFRAME.md's F2 then lets it tell its page).

## W1, as built

W1 is yonder's `worker.c` and `worker.h` (the threads, the records, the
loop), libdom's `worker.c` and `dom/workers.h` (the worker's binding,
the `Worker` interface, the provider), and the rows and hooks they
reach. These tables are the design state Fable read
(`workers/W1_DESIGN_STATE.md` in the kit), corrected to the code: where
the code and the state disagreed, the code was right and the table says
what it does.

**The pieces.**

| Piece | Made by | Freed by |
|---|---|---|
| a worker thread (`WThread`: handle, bell, `slot`, `leaving`, guarded by its own lock) | the window thread, in the turn, when a record with its script finds no idle thread and fewer than `YONDER_WORKERS_LIVE` exist | the window thread, after the join at the leave |
| its bell | the window thread, before the thread call | the window thread, after the join |
| a record | the window thread, in the provider's `start` (inside `new Worker`) | the window thread: when the owner takes its end (`yonder_workers_take`), at the turn for a record whose owner is gone, or at the leave |
| the script (source, final URL) | the window's fetch, into the record | the serving thread once it has run, else with the record |
| runtime and binding | the serving thread | the serving thread, at the end |
| the two inboxes (page to worker, worker to page) | in the record | the record's; the serving thread drops the worker inbox's items at the end |
| a pack | the sender's thread | whoever takes it off an inbox, or decides not to put it on one |
| the blob store | the scripts host | the last let-go of the host's and each record's holds |

The record's lock guards the state, both inboxes, `bell`, `runtime`,
`parked`, the end's facts and `broken`. It is held for work that waits
on nothing and takes no lock the window holds, never across a pack, an
unpack, a fetch, an engine entry or a join; the one allocation made
under it is an inbox's ring doubling (64 slots to start). An item costs its pack's bytes plus 64
against 256 MiB a direction; an append past that is refused, the record
closes as a failure ("its inbox passed 256 MiB", "its page's inbox
passed 256 MiB") and the poster keeps its pack.

**The record's states** go one way: `WAITING` (made, its script asked
for) → `STARTING` (the turn gave it a thread: `bell` set, the thread's
`slot` written and rung) → `RUNNING` (the thread published `runtime`)
→ `CLOSING` (the first reason kept) → `ENDED`. The window writes
`WAITING`, `STARTING`, and `ENDED` for a record no thread was given; the
serving thread writes `RUNNING` and `ENDED`; either writes `CLOSING`
(`record_close`, which cancels the runtime and rings the bell). The
window: `terminate()`, the owner gone, the leave, a page post past the
bound, a refused fetch, no thread. The serving thread: `close()`, a task
over its budget (`LIMIT`), a sticky failure, no runtime or binding, a
post past the bound. A record never skips `CLOSING`.

**A thread** is made (`os64_thread_sized(worker_thread, t, "web-worker",
YONDER_WORKER_STACK)`, 4 MiB) by the window's turn, never inside the
constructor, waits on its bell with an empty `slot`, serves a record
taken from `slot`, and returns when it reads `leaving`. A refusal to
make one ends the record as a waiting one ("no memory for its thread",
"no handle for its thread's bell"). The serving thread's release of the
record's lock after writing `ENDED` is its last touch of the record; its
ring after it touches the window's handle alone.

**Serving** (`serve`): `CLOSING` already → the end, nothing made. Make
the runtime (RECLAIM, `YONDER_WORKER_MEMORY`, the stack from
`yonder_script_stack_limit` over 4 MiB, the page's deadline, the console
in line mode with the prefix `[worker <name or address>] `, Intl); under
the lock publish it and go `RUNNING` unless closing. Make the binding
(`os64_dom_create_worker`: the script's final URL, the copied agent, the
clock, entropy, the blob store, the providers). Run the script as a
classic script, draining what it queued if it threw. Then the loop, one
task a pass, the first queued of a message from the page, a task the
binding queued for itself (a port's message) and a due timer
(`serving_task`); with none, park on the bell until the next is due. **The end** (`serving_end`): drain the
binding; take `runtime` back under the lock; destroy it outside the
lock; then free the binding, after the runtime, as a page's are, since
the runtime's last collection finalizes the binding's objects and they
read it (the design state had the binding freed first: that order freed
memory a finalizer then read); under the lock drop the worker inbox,
take the bell back, store the numbers and the census, write `ENDED`;
release; ring the window.

**At each end**, the serving thread frees the runtime and the worker
inbox's items; what differs is the page inbox and who wrote `CLOSING`:

| End | `CLOSING` by | Page inbox |
|---|---|---|
| `terminate()` | the window | dropped at once; nothing more of the worker's is heard (`page_closed`) |
| `close()` | the serving thread, when the task that called it is judged | kept and delivered, then the end |
| a failure | either | kept; the end fires `error` at the object after them |
| the owner gone | the window, from the provider's `owner_gone`, which the owner's binding calls for each worker it holds as it drains (a page's departure, a frame's retiring, the binding's free) | dropped; the record's `owner` cleared, and the turn frees it once ended |
| the window's leave | the window (`yonder_workers_leave_begin`) | dropped; after the pool's destroy each thread is joined, its bell closed, every record freed without its lines, under the leave mark `LEAVE_WEB_WORKERS` |
| a record never given a thread | the window, which also cancels its fetch and ends it | dropped, or never filled |

**What a worker's thread reaches.** The console writes whole lines on
the page's handle with the worker's prefix (`os64_js_install_output_lines`).
An uncaught error is an `ERROR` item, a FAILED line the binding tells is
a note item, both on the page inbox in order with the messages. `broken`
and `refused` are counted in the record under its lock, the first
sentence kept. The census misses are the serving thread's own table,
stored at the end and folded into the page's record with the end's lines
(`worker <address>: ran <n> tasks in <t> ms, heap peak <h> MiB, inboxes
peak <a> and <b> KiB`). Entropy and the clock are system calls; `timing`
is NULL, so the time origin is the binding's creation. The blob store
has its own lock and is held by each record.

**The provider** (`os64_dom_workers_t`) is `start`, `link` (`POST` both
ways), `terminate`, `owner_gone` and `report` (the worker side's error
its global did not cancel). The design named the first three; the
other two are how a departure and an uncaught error cross. A worker's
token is `(serial << 4) | 15`, which links.c's tokens never are (a
static assert holds its slots below 15). `os64_dom_worker_message`
shares the window's arrival body (`d_arrival_event`). No windows.h verb
but `POST` is used.

**The global.** WorkerGlobalScope's members live on its prototype, in
the order the kit's Chrome has them (capture8), `self`, `location` and
`navigator` first; DedicatedWorkerGlobalScope's own (`name`, `postMessage`,
`close`, `onmessage`, `onmessageerror`) are the global's. The Chrome
agent's worker has `NavigatorUAData`, `deviceMemory` and `userAgentData`
where Chrome's does, and no `chrome` object. `navigator.platform`
follows the window's rule for the agent.

**Where it matches Chrome**, from the kit's captures: `new Worker`
throws `SecurityError` synchronously for another origin, `about:blank`
and an unsupported scheme, `SyntaxError` for an unparsable URL
(capture5); a parse error is an `ErrorEvent` "Uncaught SyntaxError: ..."
at the object and then the window, a missing script a plain `error`
(capture7); an `onerror` that throws while handling an error reaches the
owner after the error it handled (capture6); `Worker.prototype` has no
`onmessageerror`; messages posted after `close()` in the same task and
its microtasks are delivered; a worker's script is read in the encoding
its response names, else UTF-8 (capture4); its request is destination
`worker`, mode `same-origin`, no client hints, `omit` sending no
cookies, and kept in the cache apart from a credentialed request's
reply, and a kept reply a redirect took off the origin never answers
it; a worker that could not start (a revoked blob URL, a missing
script) and was terminated before its `error`'s task ran hears none
(capture10).

**Where it differs**, each on purpose or booked:

- A nested `Worker` and `type: "module"` throw `NotSupportedError`;
  Chrome makes both (§ What this settles, item 10). No
  `requestAnimationFrame` in a worker, no OffscreenCanvas.
- Chrome exposes `MediaSource`, `SourceBuffer` and `SourceBufferList` in
  a dedicated worker (the kit's probe run inside a worker); the design
  does not cover them, and yonder's worker lacks them.
- A worker's script is taken whatever its response's type, as a page's
  `src` script is. Chrome refuses `image/*`, and any non-JavaScript type
  under `X-Content-Type-Options: nosniff`, for a worker (capture9):
  Fetch's MIME block, which yonder applies to no script (DEBTS.md).
- `postMessage` after `terminate()` writes and packs the message, so a
  value that cannot be cloned still throws, and then drops it without
  detaching the transfer list: a transferred buffer stays attached where
  HTML would detach it.
- A worker's script compiles from its source every time: the page's
  bytecode cache is not installed in a worker's runtime.
- A stack overflow in a worker is libjs's `InternalError`, Chrome's
  `RangeError`, as on a window.
- `fetch`, `XMLHttpRequest`, `Request`, `Response`, `Headers`,
  `FileReader`, `ProgressEvent` and `importScripts` in a worker came
  with W2 (§ W2, as built); a `MessagePort` sent to one is W3's.

**What two runtimes share** in one process, which the worker made a
second thread's business: libdom's statics are locked or atomic (the
engine classes the clone writer and the encoder learn once, the URL
parser's probe count, the host functions' name table, whose entry once
named is never written again), and `os64_js_class_id` reads a set slot
without its lock, so a host call no longer writes the lock's word on
every thread that runs script. `tools/test_dom_threads_host.sh` runs a page's binding
and a worker's on two threads under ThreadSanitizer (`setarch -R`),
which found the clone writer's race: first two bindings made at the same
moment and their scripts started at the same moment, as a fresh
process's first case, several times, where a static written once is
first written by both (the clone writer's lock or the class-id lock
taken out, it reports the race in one run), then every case in one
process, where they run at once. The design state's statics audit
is that list.

**Proven by:** the DOM host's `--worker` part (both profiles; every
creation allocation refused once); `tools/test_yonder_workers_host.sh`
(the records and threads over pthreads, under ASan and UBSan, then ThreadSanitizer);
the scripted-page host's worker cases (frames off and on, a frame's
worker ending with its frame while the page's answers on);
`tools/test_dom_threads_host.sh`; the replay of a kept page with a
worker; WPT `workers/` (`tools/wpt/expected/workers.txt`, whose
`[excluded]` names each page Chrome fails too and each page that is W2's,
W3's or out of the design); and a QEMU load of the probe inside a
worker, compared with the kit's Chrome.

## W2, as built

W2 is the relay in yonder's `worker.c` (the worker's side and the
window's), its window verbs in `yonder.c` (`workers_request`,
`workers_import`, `workers_reaped`), and libdom's network rows on a
worker (`fetch`, `XMLHttpRequest`, `FileReader`, their interfaces: the
window's, named `kSame` in `modern.c`) with `importScripts` in its
`worker.c`. The design state is the kit's `workers/W2_DESIGN_STATE.md`,
Fable's read folded in; this is the code.

**The pieces.**

| Piece | Made by | Freed by |
|---|---|---|
| a relay (id, binding token, the pipe's reader side) | the serving thread, in the provider's `start` | the serving thread: at the answer's end, its cancel, or `serving_end` |
| a request item (`Request`: the copied request, the pipe's writer side, a blob's hold) | the serving thread, onto the record's request queue | the window: at its submit, which hands the job the writer side, or when it drops the queue; the serving thread, for one it could not queue |
| an `Out` (relay id, job id) | the window, at the submit | the window: at the reap, the cancel, the record's close, or a broken pool (`yonder_workers_orphaned`) |
| an answer item (`Answer`: a whole response or an imported script) | the window, at the reap, onto the record's answer queue | the serving thread, which takes it by relay id, or the record's end |
| the pipe | the relay's `start` | its last holder: the job's release (writer), the relay (reader) |

Both queues are the record's, under its lock. A request's bytes count
against the page direction's inbox bound and an answer's against the
worker direction's, beside the inbox's own items (`beside`). A request
past its bound is a `start` that answers 0, a network error to the
worker's script, and the worker lives; an answer past its bound becomes a
network error with `FAILED worker <address>: a response passed its
inbox's 256 MiB: a network error instead`.

**The way out.** At each turn of the window's loop (`requests_turn`,
before the records are given threads), every record with a request
takes its queue whole. A `FETCH` is built as the page's own request is
(`request_job_as`, the page's builder with the origin and referrer
given): the worker's origin (a `data:` worker's opaque, a `blob:`
worker's its blob's), the referrer its binding resolved against the
worker's address, the owner page's cookies and cache, no client hints. A
`CANCEL` cancels the job its relay names. An `IMPORT` is a script job, as
the worker's own script's: destination `script`, mode `no-cors`, cookies
sent, no client hints, the worker's address as referrer, a `blob:`
address's entry from the owner's store, `data:` read in place. A record
that is closing has its queue dropped and every `Out` cancelled; the
window is the one dropper of that queue.

**The way back.** A job's reap (`workers_reaped`) records the request
on the owner's record, marked `(worker)`, then hands the record its
answer: a body that went down the pipe (the head was written) stays
there for the thread; anything else is whole (a blob, a `data:` body, a
cache hit, a refusal, a network error) and goes on the answer queue as
`fetch_pipe.c`'s `yonder_fetched_response` makes it, the page's own
mapping. An import's arrival (`yonder_workers_imported`) carries the
source and whether it is muted: an address whose final origin is not
the worker's (`yonder_script_muted`). It is kept for the replay as the
worker's own script is, under the worker's token and its own address.

**The worker's side.** A request's news is one task of the serving
loop, taken after a message from the page (`relay_step`): a whole
answer first, to `os64_dom_fetched`, a stray (its relay gone) dropped;
else the next pipe with news, in turn,
its head to `os64_dom_fetch_head`, its pieces to `_body` as the binding
asks for more, its end to `_end`. A relay the binding has stopped
waiting for (`os64_dom_fetch_waiting`) is let go, and with it the
pipe's reader side. The pipe's writer
rings the serving thread's bell, which lives until the thread's join in
the window's leave, after the pool's destroy: a ring never outlives its
bell, and a cancelled job that is never reaped holds nothing up.

**Synchronous XHR and `importScripts`** wait inside their task
(`relay_wait`): on the bell, 50 ms at a time, taking only their own
answer by its relay id; messages, timers and other answers wait behind
it. The wait gives up, sending a `CANCEL`, when the record is closing
or the task's stop answers yes (`d_task_stop`: the runtime cancelled or
the task over its budget). The window never waits on a worker.

**At each end**: `terminate()`, the owner gone and the leave close the
record, and the window's next turn drops its requests and cancels its
jobs (the leave cancels them at once, `outs_cancel`); the serving
thread frees every relay, letting go of each pipe's reader side, and
the answers left, after the binding. A broken pool
(`yonder_workers_orphaned`) answers every job out as a network error,
fails a record still waiting for its script with `its script's fetch
stopped with the window's workers`, and every request after it answers
so at the turn.

**Where it matches Chrome** (the kit's workers/capture11):
`importScripts` parses every URL before it fetches any, a bad one a
`SyntaxError` ("The URL '<text>' is invalid."); a missing script, or
one served over HTTP as anything but JavaScript, a `NetworkError`
("The script at '<url>' failed to load."), and so is any exception of a
script off the worker's origin; a same-origin script's own exception
reaches the caller and stops the rest, and its compile error is a
`SyntaxError` with Chrome's words before its own. A `data:` or `blob:`
import is not judged by its type. The request's referrer is the
worker's address, and it carries the cookies whatever the script's
origin (workers/capture14), where a worker's cross-origin `fetch` and
`XMLHttpRequest` without credentials carry none. A synchronous
`XMLHttpRequest` in a worker may have a `responseType` and a `timeout`,
which a window's may not (workers/capture13): its answer is taken in
that type, and at its timeout `send` throws a `TimeoutError` with no
event, the request at `DONE` with status 0; `responseXML` and the
`document` type are a window's, absent and ignored. An error that leaves an import uncaught, however deep
the imports, is told with the import's own address and place
(workers/capture12): libdom compiles each import under a script name of
its own (report.c's THE SCRIPTS' NAMES), muted as the host judged its
response, so a muted import's function that throws later from a
callback is "Script error." as any other origin's script is, and the
error that left it is held as its own until heard
(`d_script_import_escaped`).

**Where it differs**:

- `FileReaderSync` is not exposed; Chrome's dedicated worker has it.
- A worker's `fetch` and `XMLHttpRequest` answers, like a page's, are
  not kept for the replay; a kept page's worker that fetches asks the
  network again.
- An import, like a page's classic script, is muted by the address it
  ended at, not by every hop on the way (DEBTS.md).

**Proven by:** the DOM host's `--worker` part (the network rows,
capture11's `importScripts` cases, capture12's errors leaving nested
imports, a muted import's later throw, a request's referrer and mode on
a worker's binding, a synchronous request's response type and
timeout); `tools/test_yonder_workers_host.sh` (the relay over
pthreads with libdom stood in: whole and streamed answers, a cancel, a
synchronous request, an import, a broken pool; ASan and UBSan, then
ThreadSanitizer); the scripted-page host's worker cases (a worker's
fetch, synchronous XHR and `importScripts` through the window's real
fetch job); the replay host's kept worker that imports, one script of
its origin and one muted; and WPT's dedicated-worker pages, which the
runner makes as WPT's server does (`.any.worker.html`, `.worker.html`,
the generated `.any.worker.js`), their `importScripts` and `fetch`
lines among the expectations' `[required]`.

## W3, as built

W3 lets a worker's link carry WINDOW_OPEN.md § WO.6's lanes: a
`MessagePort` in the transfer list of a post between a page and its
dedicated worker crosses on a lane, either way, and the lane's far end
is the other thread's runtime. The design state is the kit's
`workers/W3_DESIGN_STATE.md`; this is the code, and where the two
differ, the code is below.

**libdom.** A lane knows its link's kind (`DLane.worker`, and
`DFarPost.worker` and `DLaneSource.worker` where one is born), and
`lanes_tell` takes a worker lane's ask to the workers provider and a
window lane's to the windows provider, so a settle, a relay and a drain
go to the right host whichever lanes they pair: a port from another
yonder handed on to a worker, or one joining two workers through the
page. `post()` in `worker.c`, both doors, is a far post
(`d_worker_post`): a lane reserved for each port, the record packed
naming them, each port's waiting messages packed behind it as the ask's
`follow`, one ask, committed once taken. Arrival
(`os64_dom_worker_message`) opens the lanes of what it unpacks, the
sender's role fixed by the side: the owner is 0, the worker 1. The
owner's lanes on a link end without a word at `terminate()`, at
`os64_dom_worker_ended`, and when the owning document departs
(`d_lanes_link_end`, which `os64_dom_link_ended` shares; the departure's
`d_workers_drain` ends them too, so a lane whose far port is another
document's, a port of the top document's posted through a frame's
`Worker`, does not outlive the frame); a lane relayed to one of them
owes its partner's close. The
worker's lanes drain as its runtime retires, as a window's do.
`windows.h`'s lane calls serve both kinds.

**yonder.** Each inbox carries a lane's records beside the messages:

| Ask | Owner side (the window's thread) | Worker side (the serving thread) |
|---|---|---|
| `LANE` | `(++lanes_given[0] << 1) \| 0`; `CLOSED` when the record is closing or the count is spent | `(++lanes_given[1] << 1) \| 1`; `CLOSED` once the page's side is closed. Each count is written by its own side's thread |
| `POST` and its `follow` | appended to inbox[0] together, all or none, weighed against the bound together; past it the worker fails | onto inbox[1] the same way |
| `PORT_POST` | an item `PORT` (lane, pack) on inbox[0] | on inbox[1] |
| `PORT_CLOSE` | an item `PORT_CLOSE` (lane); answered `FULL`, and still owed, when it cannot be queued for want of memory | the same |

A record and the message that opened its lane travel one inbox in
order, so a record never arrives before its lane. Each side takes its
inbox's items between its tasks, and a record is no task (nothing
judges it against the budget): the window in `yonder_workers_take`,
a `PORT` or `PORT_CLOSE` handed to the owner's runtime
(`os64_dom_port_message`, `os64_dom_port_closed`) and never returned as
an item; the serving thread in its task loop, when the record's number
comes before the binding's own next task's. A take that has handed something on stops before the next
task item and answers nothing, so that item is judged against the
document's timers and messages by its own number (MODERN_WEB.md § The
order of the queued tasks), and it hands on at most
`TAKE_HANDED_MAX` before answering nothing. The turn then asks all the
document's sources again (`queued_task`), its own queue among them, where
a port's message now is, up to `QUEUED_ASKS` times, and past that has the
loop come straight back, so a burst over a port neither holds the page's
loop nor is left waiting. That message is numbered when it is handed over
(`os64_dom_port_message`), not when the worker posted it, so a timer
queued in between runs before it, where a message the worker
posted to the `Worker` at the same moment would run first; HTML orders
nothing between a timer's task and a port's. A record delivered or relayed is
done; one dropped, errored or on a lane no longer known has its pack's
lanes closed back toward the sender (`close_back`, through
`os64_dom_pack_lanes`), and a close back toward the page rings the
window. `REFUSED`, which a call made between tasks is not answered, is
taken as a drop, since leaving the item at the head would ask again for
ever, and the first such drop on each side writes a FAILED line on the
record (`a MessagePort's message was refused between tasks and
dropped`), the worker running on. A relay on the window's side that finds the window
link it relays to full drops its message: a relayed pack names no lane
to close back (DEBTS.md). A message the runtime never unpacked (`refusal.unread`, and the
runner's `REFUSED`) has its lanes closed back the same way
(`yonder_workers_ran` on the window's side). A close back past the
inbox's bound fails the worker, as any item past it does; one with no
memory for the ring is dropped, and so is one toward a side that is
closed. A pack that breaks a lane's rule (`refusal.lane`, or a lane
whose role's bit is the wrong side's) is a thing the two sides, being
one libdom, never do: the worker fails with `a MessagePort's record
broke a lane's rule`. The serving thread settles its runtime's owed
closes after every task and before it parks, and a close it could not
queue for want of memory is asked again 100 ms later; the window
settles its runtimes' every turn, with or without a window link.

A port's record costs one item, its pack, as a message does, and a
close one item with no storage: nothing is allocated per record beyond
what a message costs.

The record's line, when a lane was given: `ports: N lanes given,
records N to the worker and N to the page, closes N and N, dropped N
and N`, the drops being the records each side's runtime did not take
(a closed port's, a refusal, a full relay, no memory).

**At each end.** `terminate()` ends the owner's lanes at the call, so a
page that keeps posting on the port spends nothing on the record; the
worker's runtime drains as it retires, and its closes meet a closed
inbox and are freed. A worker's `close()`, its failure, and its
departure end the owner's lanes at END. A worker still waiting for its
script holds its `PORT`s on inbox[0] behind the message that opened
their lanes; one whose script fails ends at END with them.

**Where it matches Chrome** (the kit's workers/capture15): a port goes
each way, before the worker has started too, with the messages it held
behind it in order; a port's message has origin `""`, source null and
the port as its target; there is no `close` event, and a post on a port
paired with a terminated worker, or of a port to one, throws nothing.

**Where it differs**: the refusals (a port not transferred, one listed
twice, one already shipped) are DataCloneErrors in libdom's words, as
every post's are, where Chrome names the interface and the index; a
port whose waiting messages carry ports is refused (DEBTS.md), as it is
toward another window; a post to a worker that is gone leaves its
transfer list as it was, where HTML transfers first (DEBTS.md); and a
port sent to the worker and back stays paired through the worker's
thread, so it ends with the worker, where Chrome's pair outlives it
(WINDOW_OPEN.md's lanes, DIVERGENCES.md).

**Proven by:** the DOM host's `--worker` part (`dom_worker_port_cases`:
a port each way, waiting messages in order, a close through the settle,
an unread pack closed back, a relay to a second worker, the bound of 64
lanes, `terminate()` ending the lanes and owing a relayed partner's
close, the owner's drain ending its workers' lanes); `tools/test_yonder_workers_host.sh` (`case_ports`: both sides'
lanes, records following a `POST`, closes each way, an unread pack's
lanes closed back from either side, an owed close settled, a dropped
record, the rule, the bound over a `POST` and its records, the take's
bound, the drop counts and a refusal's line; ASan and
UBSan, then ThreadSanitizer); the scripted-page host's
`workers_port_case` (a port each way through yonder's own loop, a
waiting message, `terminate()` with ports live, the record line); and
WPT's worker port pages.

**Played by:** Lamplighter's Beacon Chain level
(`tools/pages/lamplighter.html`). Every lamp is a worker from a `data:`
address that imports a script and fetches before it lights, and a beacon
out of the keeper's reach is lit by the worker a MessagePort joins it to;
a boat terminates every lamp's worker. Its self-check reads a probe of
two such workers, one row a slice. A lamp's flicker is composed by its
worker and run by the page as one animation, not restyled at each
message: in yonder a style changed at every message is a layout at every
message, and five lamps doing that held a QEMU run to 5 frames a second
against 25.

## The cut

| Cut | Builds | Oracle | Owner |
|---|---|---|---|
| W0 | blob URLs. **Built** (BLOB_URLS.md, B1): the store, `URL.createObjectURL`/`revokeObjectURL`, yonder's door for every request kind | `FileAPI/url/`; the scripted-page host's blob cases | done |
| W1.0 | **Built** (§ W1.0, as built): the sized thread (§ The thread's stack): `SYSCALL_THREAD`'s fifth argument, `os64_thread_sized`, `/tests/threadtest`'s cases, the syscall header's and SCRIPT_STACK.md's lines made true | `/tests/threadtest` and `/tests/stacktest` in QEMU; the boot's tests | Opus; **Fable reads** it; Codex (the ring boundary) |
| W1 | **Built** (§ W1, as built): the threads and the worker's loop (yonder worker.c); the binding's kinds and the exposure table; `Worker`, `DedicatedWorkerGlobalScope`, `WorkerLocation`, `WorkerNavigator`; the worker's link and its messages both ways; the Chrome agent's worker; `terminate`, `close`, departure (a window's and a frame's), errors, the budget; the record and the kept script | `workers/` less `importscripts_*` and the module and shared pages; the DOM host's two-thread fixture; the kit's Chrome capture; the scripted-page host's worker cases | Opus; **Fable reads** the design state, then the threads' lifetimes, the link and what two runtimes share, before Codex; the statics audit is in the PR |
| W2 | **Built** (§ W2, as built): the fetch relay: `fetch`, `XMLHttpRequest` (async and sync), `importScripts`, the pipe's reader on the worker's thread, blob and data answers, a worker ending mid-request | `importscripts_*`, `fetch/api/basic/*.any.worker.html` and the XHR pages' worker variants; the scripted-page host's relay cases | Opus; **Fable reads** the pipe's two-thread release before Codex |
| W3 | **Built** (§ W3, as built): `MessagePort` transfer to a worker: a port crossing on a lane of the worker's link, as it crosses between two yonders since WINDOW_OPEN.md's WO.6. What W3 adds is the second thread at the far end of the lane | `workers/` port pages, `webmessaging/`'s worker pages | Opus; Fable reads |

W1.0 first and alone: it is small, it is the kernel's, and W1 cannot be
measured without it. W1 and W2 may be built side by side off one branch
and land in order; W2 without W1 is nothing. **Before W1's code, its
builder writes the design state** and Fable reads it: the worker
record's states and who writes each; a thread's states from its making
to the window's close; who owns each mailbox item, the bell and the
runtime at every end a worker can have (`terminate`, `close()`, a
failure, a departure, the window's close, each of them mid-task and
mid-fetch); and which of windows.h's functions the worker's link calls.

Each is a PR toward `integration-1211`, stacked on the one before, the
first on Chrome-likeness part 2 (`opus/chrome-like-2`), whose engine
patches run through 0062: a patch here follows them. Each has one cold
reader and then Codex for W1.0, W1 and W2 (the ring boundary, threads
and lifetimes are what the budget is for; W3 is reviewed here). Each PR
states its WPT counts before and after, the `MISSING global Worker`
count against the records, and the corpus count; W1's states the P5's
memory with four workers idle, four busy and sixteen idle, beside the
page's own.

## Rulings

Chris ruled all three on 2026-12-18; everything else here is web
semantics, decided and told.

1. **The kernel lets a thread ask for its stack: yes, with a limit on
   what may be asked.** The limit is the kernel's own, 16 MiB a thread
   (`THREAD_USER_STACK_MAX`), and an ask past it is refused
   (§ The thread's stack, which also says what other browsers give a
   worker). It is W1.0.
2. **A worker's task has the page's deadline: yes**
   (§ What this settles 7), where the standard gives it none. A worker
   whose honest work exceeds it (a decoder, a compressor) shows in the
   record as `over its budget` with its address, which is the moment to
   raise the page's knob or give workers one of their own.
3. **The bounds are constants, not settings** (§ Bounds): named in
   worker.h, each changed in one place, with no `yonder.conf` key. The
   numbers are measured on the P5 in W1's PR and revised there if the
   machine says so. One has changed since he ruled: the count bounds
   workers alive together, 16, where it bounded threads, 4, because a
   worker rarely ends and a fifth would have waited for ever
   (§ What this settles 6, § Risks named). It is his to change back.

## Risks named

- **Two runtimes, one process.** QuickJS runtimes are independent; libjs
  and libdom were written for one. § Threads lists the statics found;
  the audit in W1's PR is for the ones not found,
  and the two-thread DOM host fixture (the host build already links
  `-pthread` under ASan and UBSan; TSan is a flag away for this one
  fixture) is the proof that outlives the audit.
- **The pack's fidelity.** A value that survives write/read but not
  write/pack/unpack/read is a bug a page would see as a changed message.
  The round-trip test runs clone.c's whole cloneable list through both
  paths and compares; the mutant per tag keeps it honest.
- **A worker's end racing its page.** The window holds the `Worker`
  record and both mailboxes until the thread marks `ended` and the
  window has taken the note, and frees the record on that note alone
  (no finalizer and no departure frees it); the thread's release of the
  record's lock after marking `ended` is its last touch of the record;
  the thread frees its runtime and binding alone; nothing is freed by
  two sides. The DOM host's terminate-mid-task
  case and the scripted host's departure case carry it under ASan.
- **The queue starving.** A worker rarely ends (an analytics worker
  never does), so a window with sixteen alive makes its seventeenth wait
  for ever with no error, which is silent. The record's `waited for one
  to end` count and the per-worker `ran n tasks` line are the
  instrument; if the P5 shows it, the bound rises, and the row says so.
- **A page that measures `hardwareConcurrency` and starts that many
  workers at once** gets its four, with twelve to spare for whatever
  else the page loads; a page that starts thirty-two regardless queues
  sixteen, and its progress bar waits for them. Common enough in
  benchmark pages, rare in the corpus.
- **Sixteen busy workers on twelve hardware threads.** The page's
  deadline bounds each task, not the sum, and the window's own thread
  competes with them. W1's P5 numbers say whether the page stays
  usable; the bound is the dial.
- **A worker's unread stream holds one of the window's pool threads.**
  The pipe's writer waits once 16 MiB are unread. A worker busy in a
  long task with large bodies arriving holds those pool threads from the
  page's own fetches and pictures.
- **A worker's synchronous request needs a pool thread.** The page's
  synchronous XHR runs its job on the window's thread; a worker's runs on
  the pool, and the worker in its wait reads nothing else, so its own
  unread streams can hold the threads its request waits for. The task's
  deadline bounds it; the failure is a network error where other
  browsers succeed.
- **A busy window delays a worker's requests.** The window submits a
  worker's request and hands it a whole answer at turns of its own loop,
  so a window in a long task holds both back. A streamed body, once out,
  flows without the window.
