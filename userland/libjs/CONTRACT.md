# JavaScript runtime API contract

Status: embedding ABI 5, including the owner-thread quiescence query, 2026-11-12.
`libjs.so` exports the embedding operations `js.h` and `js_engine.h` declare:
create (fatal or reporting teardown), context access, class-ID allocation, eval,
run, file execution, job draining, output/argument setup, cancellation, callback
budget checking, destruction, the host-task entries (§ Host tasks) and the
script host's (§ A script host). Their review/merge state
and Opus's C1 integration are tracked in JAVASCRIPT_TASKS.md. The default image
installs the runner, library, dependencies and QuickJS licence;
`js-runtime-test` builds an optional guest consumer.

## Creation and ownership

`os64_js_create` takes a configuration, `OS64_JS_ABI_ID`, an output runtime
pointer, and a caller-owned outcome. These pointers must be valid. It clears
`*out` before attempting creation and returns an independent runtime on success.
Input configuration, ABI, source/name/path and argument buffers must not overlap
output runtime-pointer or outcome storage. A null configuration, zero limits, or
unrepresentable deadline is a bad
argument. There is no unlimited sentinel; zero is rejected.
`os64_js_default_limits()` supplies the standalone profile: 64 MiB engine
memory, 256 KiB engine stack, 4 MiB source, 60,000 ms per turn and `UINT64_MAX`
jobs. This header helper initializes values; it grants no capabilities and
does not make a null configuration valid. Hosts may override individual fields.
The runner uses this profile; the job-count option supplies a practical
deterministic cap when wanted, while the default execution deadline bounds
ordinary Promise work. Native operations need their own bounded behavior.
The helper changes no struct layout, engine profile or exported symbol, so the
embedding ABI identifier remains unchanged. J2's guest measurements and the
profile's limits are recorded in VALIDATION.md.

The ABI identifier covers the engine release, os64 wrapper revision, LP64
layout, 16-byte JSValue, 64-bit limbs, and Atomics configuration. Creation and
the context accessor compare each calling unit's identifier before exposing a
context. A binding built separately from the host must pass its own compiled-in
identifier, not one supplied by the host. Publish matching os64 and QuickJS
headers as one port profile. Relevant public configuration changes
require a new identifier, and so does a new layout of a public structure:
the runtime copies a module loader whole, so a host built with a shorter one
would have it read past the end. This detects accidental header/library disagreement;
it does not validate or isolate native code.

Creation installs language built-ins, including Promise and Date, but no host
output, arguments, file, network, process, worker, Atomics, or shared-buffer
capabilities. Disabling Atomics alone leaves shared-buffer exposure in the core.
This wrapper deletes the shared-buffer global
before publishing its context. No filesystem module loader is installed.

Creation also reserves a private, non-reusing process-local incarnation. If
that finite namespace is exhausted, creation returns ADMISSION_REFUSED before
allocation/publication; later construction failure does not reuse its number.
This numeric identity adds no caller-visible lifetime or release authority.

Creation binds the runtime to the creating thread. The same thread owns setup,
evaluation, jobs, diagnostic extraction, and destruction. This is a caller
obligation: os64 does not expose a current-thread identifier for a runtime to
compare. Concurrent calls on one runtime must not overlap. Wrapper evaluation,
drain and setup entry points reject active-call re-entry with BUSY without
replacing the outer call's result or budget, except initial realm setup
(§ Realms). Native bindings must obey this rule when using the raw engine API. Independent runtimes may execute on different
threads; class IDs use `os64_js_class_id(&slot)`. The library serializes the
slot check and engine allocation together process-wide: a zero-initialized,
process-lifetime slot receives an ID once; later calls reuse it. Bindings access
shared slots through this function rather than reading/writing them separately.
NULL returns the invalid ID zero without entering the engine. The caller
registers the returned ID in each runtime with QuickJS's class API; allocation
and per-runtime registration are different operations.

`os64_js_context(runtime, OS64_JS_ABI_ID, outcome)` borrows the primary context.
It is available for idle setup and inside native callbacks executing in an
evaluation/job call; it is unavailable during destruction. Its caller-owned
outcome is required and must be separate from an active outer call's outcome.
It returns NULL with ABI_MISMATCH on header disagreement, BAD_ARGUMENT for a
null runtime/ABI argument, or FAILED_RUNTIME for a failed runtime, without
changing the runtime or active budgets. On success it initializes the outcome
with OK. Each translation unit using engine inline helpers checks through this
accessor before using the context. Consumers must
not free it, create contexts through the raw engine API, migrate its runtime, or replace the
library's allocator, interrupt hook, Promise tracker, or loader configuration.
The runtime and context opaque slots both hold wrapper state. Custom bindings
must leave them unchanged and keep native state in their own objects and
function data. A raw engine runtime constructed outside this wrapper has its
ordinary engine configuration, including shared-buffer exposure; this contract
governs the wrapper-owned contexts.

### Embedding global this

`JS_SetGlobalThis(context, value)` retains an object as the engine context's
default script/sloppy-call receiver. A trusted binding calls it on the owner
thread during setup before author execution, using a value from that runtime.
Like other raw JSValue arguments, cross-runtime values are outside the API
contract; the engine does not discover their runtime from an arbitrary object.
Non-objects return false without changing the receiver or pending exception.
Success duplicates the reference before releasing the old hold, which may
invoke native finalizers. The context marks the hold during GC and releases
it on destruction. A configured global object also retains and traces its
context so property callbacks can select that object's receiver across realms
and after the caller releases its context handle. The global finalizer releases
that context edge. The unconfigured default adds no hold. This is retained
reachability, not permission to execute a departed realm.

Global name/lexical storage and `JS_GetGlobalObject` keep their meaning.
The setter does not rewrite `globalThis` or DOM aliases. Script evaluation,
compiled script evaluation, indirect eval and sloppy null/undefined this
selection use the receiver; explicit `JS_EvalThis` and strict/module semantics
remain separate. The prepared-engine identity changes with this hook; public
wrapper layouts and ABI 5 are unchanged.

Property getters, setters, native exotic callbacks and author Proxy traps
substitute a configured global receiver. Stock Proxy internal forwarding keeps
the original storage receiver when no trap is present; substitution happens
when invoking an actual trap or accessor, preserving ordinary global writes.
Selection follows the receiver's global, including a foreign accessor invoked
in another realm. Alternate non-global receivers pass through. Bytecode global
reference operations reach these shared property paths. `Object.groupBy` and
`Map.groupBy` pass undefined to callbacks; sloppy functions then select their
own realm's global receiver, while strict and native functions see undefined.

Patch 0044 preserves nonconfigurable, nonwritable global data properties when
JS_DefineProperty reaches their variable-reference storage. Changed values refuse;
SameValue redefinitions, writable properties and configurable properties retain
their ordinary behavior. The global receiver host/guest fixture covers this
independently of the private DOM WindowProxy consumer.

This primitive does not install a WindowProxy, protect exported global values,
or implement browser property security. DOM aliases, event values and proxy
publication still need the F.4 integration. Existing consumers do not opt in.
See [receiver evidence](../../docs/design/pending/IFRAME_F4_GLOBAL_RECEIVERS.md)
and [the F.4 brief](../../docs/design/pending/IFRAME_F4_SECURITY.md).

## Dormant engine execution observations

The raw engine exposes explicitly enabled execution-scope observations for
trusted diagnostics. `JS_EnableExecutionScopeTracking` must run on the owner
thread outside engine entry, before code to be observed executes. Default wrapper
setup leaves tracking disabled. `JS_VisitExecutionScopes` is allocation-free and
visits borrowed incoming-context/code-environment facts, innermost first,
including pending calls before their interrupt poll. Its visitor must not
allocate, reenter the engine, release values or mutate runtime state.

Unknown proxy/custom dispatch, eval preparation and native job provenance are
explicit; observations do not certify complete interrupted-environment
attribution, browser caller authority or native consistency. Scope tracking
does not change eligibility, failure or budget behavior and cannot recover a
runtime. See [the F16 scope checkpoint](../../docs/design/pending/IFRAME_F16_SCOPES_VALIDATION.md).

## Dormant executable containment

`JS_MarkContextExecutableFailed` is an irreversible raw-engine mark, separate
from document retirement and wrapper failure. A trusted owner calls it after
engine/native unwind, with scope tracking enabled; tracked active entry is
refused without changing the mark. It allocates/releases nothing and does not
change queues, pending exceptions, cancellation or task budgets. Marking alone
grants no permission to resume a failed wrapper; reuse follows its results
and task contract.

Marked function/code contexts cannot be reentered through raw calls,
constructors, native/data/neutral functions, eval, module handles or suspended
resumptions. Marked execution/callback/activity contexts also block native job
bodies. Unknown custom call classes and over-deep wrapper chains refuse
conservatively once executable failure has been seen. Healthy callers receive
a catchable TypeError unless an uncatchable exception remains pending; that
original exception is preserved. A consumed exception marker does not suppress
a fresh refusal. Allocation/host failure retains the existing sticky contract.

Identity, ordinary data and initialized namespace exports remain retained.
Property access that invokes code still crosses the guard. Module creation
contexts are explicitly retained and GC-marked, including for native/unlinked
modules. These are ownership facts; they grant no origin authority and prove
no interrupted native algorithm consistent. Ordinary departed functions retain
their existing behavior. See [the engine checkpoint](../../docs/design/pending/IFRAME_F16_ENGINE_VALIDATION.md).

## Opt-in failure records

`os64/js_failure.h` adds `os64_js_create_with_failure_records`, with the existing
configuration, teardown policy, ABI and publication rules. It enables engine
scope tracking before publishing the runtime. Default constructors leave
tracking disabled. The fixed record is part of the charged wrapper allocation;
capture and observation add no allocations or retained engine roots. Existing
public layouts and embedding ABI 5 are unchanged.

`os64_js_observe_failure` runs on the owner thread, including native callbacks
and after failure/task closure. It returns OK when it copied a record, not when
the runtime is healthy. NULL arguments return BAD_ARGUMENT; ABI mismatch returns
ABI_MISMATCH; a default runtime returns ADMISSION_REFUSED; destruction returns
FAILED_RUNTIME. Refusal leaves record storage unchanged. Use separate storage
from active outcomes. The operation runs no script, consumes no exception,
drains no jobs and renews no budget.

`original` freezes the first terminal verdict, its armed deadline, task owner,
explicit/implicit task state and counts at that observation, before unwind.
The owner can name an unpublished setup slot; it is a diagnostic role, not a
published-realm or settings capability.
Outside a turn, owner/deadline/counts are zero rather than inherited from an
earlier task. Final task-close counters remain in the existing outcome;
`jobs_pending` reflects the queue even on failure-close, without draining it.
`global` independently preserves the first non-EXECUTION cause observed: JOBS,
SOURCE, memory refusal, OOM, cancellation or host failure. An EXECUTION timeout
does not suppress later cancellation/allocator observation or negative-clock
polling, including after turn/task closure. Once a global cause is recorded it
remains first; the original task verdict is not replaced. Healthy idle
observation does not sample a deadline. These are observed causes, not an
atomic guarantee against a cancellation arriving after the poll.

The record contains up to 65 deduplicated code-candidate realm handles. Capture
uses engine scope facts; incoming native call context and task ownership do not
invent author frames. Native definition realms are not added as author code.
Wrapper job execution/callback/activity handles are recorded separately, and a
job ownership slot is not treated as author code. Raw-only jobs have no wrapper
provenance; a nested raw job retains the enclosing wrapper dispatch's facts,
which do not identify the nested job. Membership uses the wrapper table rather than context
opaque storage. Handles remain borrowed until runtime destruction.

`scope_issues` exposes unknown code, foreign contexts, native/job scopes, setup,
checked settings bodies, missing scopes and capacity failure. Incomplete eval
and module preparation remain unknown. `scopes_classified` means the visited
scope facts were classified, not that native cleanup or affected-set coverage
has been certified. Primary author frames can be present even when that flag
is true. An empty `global` cause, a classified scope set or a closed task
grants no admission: these constructors retain terminal runtime-wide failures.
The diagnostic constructor supplies no recovery protocol. The distinct native
policy below adds recovery for a supported subset; native/provider/Streams
consistency for browser adoption remains a separate F16 obligation.

Evidence and the next protocol boundary:
[IFRAME_F16_FAILURE_RECORDS.md](../../docs/design/pending/IFRAME_F16_FAILURE_RECORDS.md).


## Opt-in child execution recovery

`os64_js_create_with_child_recovery` in `os64/js_failure.h` requires a native
host preparation callback at construction and enables scope tracking before
exposure. The default and failure-record constructors retain their terminal
contract. Public config/outcome layouts and ABI 5 remain unchanged. The prepared
engine identity changes; rebuild engine-dependent objects together.

A candidate is a LIMIT/EXECUTION episode whose complete observed author-code
set contains child realms, with no primary author frame or unsupported scope.
A primary incoming call context alone is neutral. Ordinary script eval and
callable child tasks are supported. Compiler-only/unknown attribution,
foreign contexts, native callbacks, raw/checked settings and setup, GC, jobs, modules
and suspended resumptions fall back globally. JOBS exhaustion stays global;
no next job is blamed and no pending engine job receives a replacement budget.

The owner closes the failed task, inspects the record, then calls
`os64_js_recovery_prepare`. Admission requires wrapper/engine/native idle,
empty engine jobs and rejection bookkeeping, no wrapper module handles, no
pending exception and no observed global failure. A raw engine fence blocks
executable entry before every affected context is irreversibly marked failed
and its wrapper realm is made failed/retired. Retained objects and slots stay
charged; data mutations survive, including mutations made before interruption.
Uncatchable interruption does not run abandoned author catch/finally blocks.

Only then does the guarded native host callback certify shared state and
remove affected activity. It must return normally without author execution,
release affected callback/registry roots, preserve healthy native task order,
and keep provider opaque storage alive through native loans. BUSY retains the
same generation and engine fence for a later retry after pure native loan
release; it publishes no completion token or storage-release permission. OK
certifies complete preparation and returns a runtime/generation token. A native
failure, late health failure, newly queued work or pending exception requires
root cleanup. Once acquired, a failed preparation's engine fence stays closed.

`os64_js_recovery_commit` requires that exact prepared runtime/generation,
closed work, native/engine idle, empty bookkeeping and good late health. It
clears the approved local execution latch and residual consumed interruption
flag only. It does not resume the task, reset its counters or deadline, execute
jobs, clear cancellation/allocator flags, or undo a global cause. The next
independent native event must use ordinary task admission to arm a fresh budget.
Cancellation racing commit is checked again by that normal admission.

`recovery_inspect` preserves original first-failure facts and final abandoned
job counts across later healthy tasks; a new failure episode advances the
generation and replaces that episode's record. Stale/foreign tokens, guessed
unprepared generations and repeated commits refuse. `REALM_FAILED` distinguishes
wrapper refusal for contained realms; raw retained failed aliases remain subject
to the engine's catchable failed-code guard. Ordinary retirement still permits
retained direct-function execution. Root destruction retains both teardown
policies and the zero-leaked-roots obligation.

This interface delegates native safety to an audited host; it does not supply a
DOM/Streams/provider certificate. Libdom supplies a separate paired opt-in
constructor and coordinator for its audited native subset; Yonder remains
opted out. During guarded PREPARING, NULL-only module-loader/script-host detach
is permitted for failed realms. Healthy realms, replacement services and other
active phases retain their existing BUSY/retirement checks. See
[the DOM policy](../../docs/design/pending/IFRAME_F16_DOM_RECOVERY.md). Source audit,
proofs and reproducible commands: [F16 child recovery](../../docs/design/pending/IFRAME_F16_CHILD_RECOVERY.md).

The DOM host adapter preserves the original terminal task outcome and returns
a separate generation-bound ROOT_REQUIRED/WAIT/READY decision. The shared
host/guest consumer verifies native unwind, independent sibling scheduling and
global fallback; Yonder's primary-only constructor remains terminal. See
[F16 host acceptance](../../docs/design/pending/IFRAME_F16_HOST_ACCEPTANCE.md).

## Realms

`os64/js_retention.h` supplies an owner-thread, by-value scalar wrapper
snapshot. It copies known slot/cache/module-owner/rejection/allocator state
and activity flags without observing failure, polling clocks, collecting or
consuming work. Snapshot OK describes the read, not runtime health or
reclamation eligibility; cancellation/allocator facts can precede the copied
latch. Unknown incoming graph, job-role, callback-context and export/exposure
coverage stays explicit even when visible counters are zero. Destruction
refuses partial engine reads. This does not change the stable realm lifetime
or cumulative slot limit. [F15 diagnostics](../../docs/design/pending/IFRAME_F15_RETENTION_DIAGNOSTICS.md)
records the precise counts, native companion and proofs.

One runtime owns one engine and up to `OS64_JS_MAX_REALMS` (65) contexts:
the primary plus 64 additional realms. `os64_js_primary_realm` returns the
primary handle; `os64_js_realm_create` creates an independent global and
intrinsics with the same capability profile. Both require the binding ABI.
`os64_js_realm_context` borrows a realm's context and
`os64_js_realm_from_context` checks membership without trusting a foreign
context's opaque slot. A context or realm handle remains borrowed until
runtime destruction, including after retirement.

The wrapper reserves a fixed descriptor table in its enclosing allocation,
charged before the engine memory ceiling is set. Contexts, retained values,
modules and rejection records use the shared engine allocator. A full table
returns non-sticky `OS64_JS_REALM_LIMIT` before allocation; failed construction
publishes no handle. Memory, cancellation, clock, execution and job-limit
failures remain sticky for the entire runtime. Ordinary engine stack overflow
remains EXCEPTION unless another sticky condition is observed. A failing child
does not isolate its parent from shared-runtime failures.

`os64_js_heap_headroom` reports the remaining engine allowance after the
runtime wrapper's storage and current allocator charge. It is an owner-thread
snapshot, usable inside callbacks and after failure, with no allocation, GC
or failure observation. A positive number does not certify runtime health.
`os64_js_heap_used` reports what the engine's blocks hold now (each block
given out and not freed, garbage not yet collected included), at most
`os64_js_heap_bytes`, which also pays for what the engine holds beyond its
live blocks (the room free in its arenas, its own bookkeeping);
`os64_js_heap_limit` reports the engine's memory limit, the runtime's
`memory_bytes` less its own storage. Neither enters the engine or
allocates, and both are readable after failure (see "The engine's own
count").
`os64_js_realm_preflight` checks the ABI, runtime health, available slot and
a positive caller-supplied headroom requirement. An insufficient allowance
returns non-sticky `OS64_JS_ADMISSION_REFUSED`; a full table returns REALM_LIMIT.
Neither allocates, consumes a slot, touches the parent's outcome, advances its
deadline/job count, or drains queued work. A pending allocator failure cannot
be reported as local refusal. Invalid input and ABI mismatch remain refusals.

The headroom requirement is the host's measured peak installation cost plus
its sibling operating margin. Preflight does not reserve bytes; subsequent
allocations can invalidate it. `os64_js_realm_create_with_headroom` repeats
the check immediately before ordinary realm creation, including when nested
inside a parent callback. It publishes no handle on refusal. The legacy
`os64_js_realm_create` keeps its existing slot-only admission. Neither path
promises that arbitrary later allocations or system OOM are recoverable.
libdom's `os64_dom_create_child` supplies staged installation and native
rollback; its 8 MiB admission allowance includes the measured interface peak
and sibling margin. [F.3b's measurements](../../docs/design/pending/IFRAME_F3_DOM_VALIDATION.md)
cover both allocator profiles. A bare engine realm's size is not the cost of
an installed DOM binding.

`os64_js_realm_stage` performs guarded creation and reserves an Installing
slot. It exposes a native handle for private installation, but ordinary
source/module/task entry returns non-sticky REALM_INSTALLING. Keep its objects
unexposed until `os64_js_realm_activate` succeeds. Activation requires a
successful `os64_js_realm_setup` and no pending candidate microtasks; deferred
registry cleanup remains on its separate task lane. Activation does not
open a turn or change the budget. A slot remains consumed if setup fails. Refusal before guard entry (such as
BUSY or invalid input) leaves the private candidate unchanged for retry or
explicit retirement. Once the guard starts, failure retires it.

`os64_js_realm_setup` calls a trusted native installer, permits its private
bootstrap, and drains its candidate-tagged microtasks before returning success.
With deferred registry task selection enabled, candidate cleanup tasks wait for
activation and host dispatch; rollback discards both candidate lanes.
The callback returns OK, ADMISSION_REFUSED with no pending engine exception,
or EXCEPTION with a pending exception. An ordinary exception/native refusal
retires the candidate without poisoning healthy siblings; engine memory,
cancellation, clock and budget failures still poison the shared runtime.
An unhandled candidate rejection is a private setup failure, without calling
script-host reporting hooks. Native partial-state cleanup belongs to the host.

A standalone setup guard requires no earlier pending turn. Nested setup borrows
the enclosing task or evaluation's deadline and executed-job count, protects
its outcome storage, and neither runs nor reorders sibling jobs. Setup cannot
nest another candidate installation. Installers may use separate outcomes for
nested installation APIs, but may not call siblings/external providers or
publish candidate references. Output and module providers remain closed until
activation, including after their hooks have been installed privately.

Patch 0020 attaches a stable transaction group independently of execution
ownership. An intrusive second queue permits constant-time selection of the
next candidate job while preserving the global sibling FIFO. Neutral jobs
and descendants enqueued under the guard belong to the candidate. Abort
releases that group's entries without executing them or settling promises.
GC may enqueue an existing sibling registry's cleanup during a candidate
allocation; that cleanup stays outside the candidate group. Group storage
lives in the retained realm slot through engine teardown. The raw group APIs
are trusted embedding machinery, not a way to bypass wrapper job budgets.

`os64_js_realm_retire` irreversibly marks a realm ineligible. It is owner-thread,
idempotent and allocation-free, including inside a native callback with a
separate outcome. It also remains available after failure for native cleanup;
it does not change the failure latch. `os64_js_realm_is_retired` reads the mark.
New source/file/bytecode/module execution, installers and realm tasks return
non-sticky REALM_RETIRED. Host function calls also check the function's realm,
so selecting A's context cannot schedule a departed B callback. Existing
JavaScript stacks may finish/unwind, and live scripts may directly call
retained ordinary functions. Retirement neither frees context/global/native
storage nor removes queued entries under an active stack.

A retirement has a kind, decided when it happens and never changed after.
`os64_js_realm_retire_removed` retires a realm whose frame was REMOVED; a
realm `os64_js_realm_retire` retired (its frame navigated away) stays
navigated if it is later removed. The kind decides which of its jobs still
run (the table above `job_eligible` in runtime.c, each row beside Chrome
159's answer): a promise job whose incumbent is retired runs either way;
one whose owner or entry is retired runs only for a removed realm; host
jobs, finalization and Web IDL callbacks never run for a retired realm.
`os64_js_realm_close_jobs` ends that for good, so no job naming the realm
runs again: libdom calls it when the page that kept the frame's jobs
running goes. It refuses a realm that is not retired.

`os64_js_quiescent` is an owner-thread, allocation-free snapshot for native
cleanup. It returns BUSY while an engine call, task/turn, checkpoint, installer
or queued job remains. The queue check also rejects malformed raw work outside
a turn; it does not authorize executing such work. FAILED_RUNTIME covers latched failure, unobserved allocator
failure or cancellation, and destruction; that result requires the root cleanup
path after its normal unwind. An ordinary sibling exception does not prevent a
later OK result. Argument and ABI errors are ordinary refusals, and an aliased
active outcome is left untouched.

The query does not run jobs, sample the clock, change budgets or latch a failure.
OK is not a lock or permission to free arbitrary binding state: the host must
also exclude native dispatch, reactions and provider borrows, and perform no
intervening engine entry before the protected cleanup. ABI 5 publishes this
entry; the bytecode engine identity is unchanged because the engine sources
and compilation profile are unchanged.

Script reporting and new module-provider/output activity stop at the mark.
At the host's safe point after active entries and checkpoints, clear script
and module hooks before freeing their opaque storage. Context/member queries
and module release remain available while their ordinary runtime-health rules
allow them. The libjs mark is not DOM departure: a DOM host must separately
stop its timers, observers, network activity and binding providers.
libdom's `os64_dom_depart_finish` joins this engine barrier with native walk
and provider-loan checks, clears obsolete work and detaches providers while
retaining exported objects. Its successful return permits releasing provider
opaque storage; a sticky failure requires root teardown instead.

Queued work carries native execution context, callback/code owner and an
optional activity owner. Patch 0019 retains these independently. Promise
reaction ownership follows the handler, thenable work follows `then`, and
handlerless propagation is explicitly neutral. Custom capability resolve/reject
functions use ordinary Call inside an admitted job. Native data functions and
async continuations retain their creation/code realm; bound/proxy traversal is
iterative, with revoked proxies falling back to the enqueue context without
allocating or throwing at enqueue. FinalizationRegistry work additionally
checks the registry's activity realm. Dynamic imports retain importing context
ownership. Binding jobs default to the enqueuing context; native hosts can use
`JS_EnqueueJobOwned` for explicit or neutral ownership and must gate records
inside a neutral shared delivery queue themselves.

Patch 0021 adds `JS_NewCFunctionDataNeutral` for trusted native continuations
used by self-hosted bindings. It retains the ordinary function realm and data
holds, including `JS_GetFunctionRealm` results, but promise-job discovery treats
it as neutral through direct, bound and proxy references. It does not exempt a
job from execution budgets or installation transaction tagging. The binding
must check author callback eligibility inside the continuation. Libdom uses
this constructor only behind its private Streams factory; page JavaScript has
no API for assigning neutral ownership. The generated engine identity changes
with the patch; the wrapper's public configuration and value layouts do not.

Patch 0051 adds `JS_NewCFunctionDataOwnRealm` for a host binding's members:
its body is handed the function's defining context, as a generic C function's
is, instead of the incoming one, so what the body makes, throws or queues with
its `ctx` is its own realm's whoever calls it. Only the body's argument
follows the flag: the native call pair still records the incoming context,
NATIVE_CALLER is still the realm that was current at entry, and CURRENT the
defining realm. `JS_GetFunctionRealm`, job ownership, budget charging and
installation tagging are those of `JS_NewCFunctionData`. The flag shares the
four bytes 0021's flag used, so the per-function record stays 24 bytes, which
the engine asserts at build. An exception the body throws is still the
runtime's one pending exception, caught by whichever caller's frame is
running.

Patch 0040 adds `JS_EnqueueJobNeutralSettings` for a trusted native algorithm
that needs checked execution settings without an author entry, backup or source
record. Unlike raw neutral ownership, its explicit bit admits settings queries
and clears/restores an enclosing scope. The host still gates author callbacks;
ordinary Promise adoption keeps its existing realm ownership and discard rule.

Patch 0041 adds `JS_NewHostPromiseCapability` for explicitly private native
Promise conversion. Direct resolving functions retain their actual realm but
have neutral job ownership; author bound/proxy wrappers do not inherit it. Resolution still reads `then` once; a direct built-in
Promise `then` uses a neutral native adoption job and private forwarding
functions. Bound/proxy/author replacements retain ordinary job ownership and
capture. The intrinsic executes normally, including mutable constructor/species
lookup and custom capability calls. Native adoption has no author entry, backup
incumbent or source record; actual script/native execution supplies its settings.
Ordinary Promise constructors and resolvers do not acquire this admission.
A directly admitted native resolver supplied as a handler still uses its
explicit native contract. Failed-code checks, task
budgets, groups and terminal failure remain in force. See
[the native lifetime contract](../../docs/design/pending/IFRAME_F4_HOST_PROMISE_LIFETIME.md).

Manual drains, task checkpoints and candidate drains inspect before execution. Dead entries release their holds without
running a job or settling its promises, preserving surviving FIFO order.
Foreign contexts are invariant failures, not neutral work. Discarded entries
count against slice visits and the original deadline, but not executed jobs.
Dead heads can be removed at the job cap; the next eligible entry still fails
with LIMIT/JOBS. Obsolete reporting records/owed module errors do not surface
in a live sibling's checkpoint.

Legacy verbs select the primary realm. Explicit realm verbs select the owner
for source/bytecode execution, task begin/call, module operations, script hosts,
rejection taking, output and Intl. They do not swap a runtime context pointer.
There is no realm-specific eval, file or argument installer: legacy eval/file/
arguments retain their primary-only behavior. A realm module handle is refused
by another realm's module operations, even within the same engine; release
returns BAD_ARGUMENT rather than releasing a foreign handle. Release remains
available after runtime failure. Module state without an ABI parameter assumes
the caller already obtained the realm through the checked binding interface.

Tasks, the engine job queue, deadline, job count, guard and active outcome are
shared. A task begun for A can call B with `os64_js_realm_call`; raw native
bindings can call shared-runtime values through `JS_Call`. Neither changes the
enclosing task's budget. Checkpoints drain the shared queue. Exceptions from a
job use the context returned by the engine; late module failures use their
module's owner and source name, with runtime-wide first-failure ordering.
Values from a different engine must not be passed to these calls.

The opt-in `os64_js_realm_with_settings` bridge supplies checked native entry
and callback scopes without changing these legacy execution verbs. It requires
an existing active turn, or an open task between calls. Entry and an optional
captured incumbent must be published, non-retired members of the same wrapper
runtime. Private candidate setup, failed/cancelled runtimes, foreign realms,
invalid ABI and missing arguments refuse before the native body runs. Scope
nesting is bounded by the engine's stack check and nothing else (patch 0073): a
recursion through scopes ends at a call inside one, with the exception any
other recursion gets, and each scope on the way out returns it. A null incumbent means ordinary script entry;
a non-null incumbent prepares callback suppression and backup selection. The
host supplies that captured realm explicitly; this API does not capture it.

An outer bridge call acquires the wrapper guard; nested native calls borrow it
without updating the stack origin. Separate outcome storage is required at
each level, including queries. The guard covers the native body's whole
lifetime, so task closure, top-level run/call, destruction and quiescent cleanup
cannot pass through the interval between its JS calls. The body must return
normally in C. Entry counts as evaluated when the admitted body starts.
No task is opened, deadline renewed, queue drained, rejection reported, or
engine exception consumed. Existing failure observation runs before/after the
body. Outcomes report queued/executed/discarded job counts without checkpointing.

Initialize the `JSValue` output to JS_UNDEFINED. Refusal leaves it untouched;
admission transfers the body's value after restoring engine scopes. Release
the value even when post-body failure observation returns LIMIT/CANCELLED/
HOST_FAILURE. A body returning JS_EXCEPTION produces EXCEPTION with the engine
exception still pending, unless a sticky failure takes precedence. The caller
must propagate or consume that exception; no diagnostic conversion or script
host exception callback runs in this bridge. These semantics differ from the
reporting/discarding `os64_js_realm_call` API.

`os64_js_settings_realm` maps ENTRY, INCUMBENT, CURRENT or NATIVE_CALLER to a borrowed wrapper handle
inside an active checked scope. It checks membership and current wrapper
lifecycle on each query; missing settings, a raw-only scope, or an unregistered
engine context give ADMISSION_REFUSED. Retired/installing contexts give their
lifecycle refusal. Unknown roles are BAD_ARGUMENT. Queries do not allocate,
read the clock, latch a failure, consume an exception, or extend lifetime.
Recheck after reentry or retirement. Runtime health checks include pending
cancellation and allocator failure, without converting them into a new latch.

The opt-in `os64/js_callbacks.h` adds a native-owned inline callback record.
Initialize `os64_js_callback_t` with `OS64_JS_CALLBACK_INIT`; populated records
own one engine value reference and must not be shallow-copied. Their wrapper
runtime must outlive them. The binding accounts for the record storage as part
of its holder and supplies values from the same engine, as for raw engine APIs.
Output/result storage must not overlap the record or the invocation's inputs.

`os64_js_callback_capture` runs at the conversion point after binding-specific
type validation. It accepts an object and an empty record, retains the value,
and captures the checked INCUMBENT realm. It neither calls JavaScript nor
reads properties, allocates, infers the associated entry realm, or checks
callability. Missing checked settings, invalid input and health/lifecycle
refusals leave the record and pending exception untouched. The callback's
value, the native registration binding and the captured incumbent may all
belong to different realms within the runtime.

`os64_js_callback_with_settings` takes a separately established associated
entry realm and an invocation adapter. The bridge's guard, budget, eligibility,
outcome-alias and exception rules apply. The adapter runs property lookup,
argument/result conversion and invocation under the prepared settings; it
must apply the binding's callback type and activity/security checks. This
helper does not infer entry from `JS_GetFunctionRealm`, a bound/proxy target,
`handleEvent`, the registration binding or the task owner. The held value and
captured incumbent are fixed for that invocation. The adapter borrows the
value, returns an owned result as usual, and may clear/reuse the record or
release its enclosing holder. The temporary value hold is freed before the
checked scope exits, including normal native finalization. Refusal before
admission leaves the caller's value output untouched.

`os64_js_callback_clear` empties the record before releasing its value so
reentrant native cleanup sees an empty record. Clearing an empty initialized
record is idempotent. Clear remains available after cancellation, failure and
realm retirement, and during an engine holder's destruction. It validates
runtime/ABI and rejects active outcome aliases, without sampling time,
consuming exceptions or acquiring a guard. Normal value finalization can run.
C-root records must be cleared before destroying the runtime. An engine-owned
holder instead calls `os64_js_callback_mark` from its `gc_mark` and clears the
record in its finalizer; marking the engine edge permits cycle collection.
A C root must not be reported as an engine edge. Captured realm handles do not
extend realm eligibility: retirement prevents later delivery, while cleanup
can still release the retained value.

CURRENT follows the executing realm: explicit host preparation, bytecode
activation/resumption, native function entry and supported built-in call
classes. It is independent of script-provenance presence and incumbent
suppression. C-function-data and optimized-iterator bodies retain their
incoming `ctx` argument while CURRENT reports their defining realm; a data
function made with `JS_NewCFunctionDataOwnRealm` (patch 0051) is handed its
defining context instead, while CURRENT still reports the defining realm and
NATIVE_CALLER the realm that was current at entry. Bound and
proxy dispatch preserve current until a target or trap enters its own context.
Unknown custom call classes mask CURRENT; the wrapper refuses the query
instead of assigning the surrounding caller's realm to unclassified code.
Property exotics themselves do not create a function execution context.

NATIVE_CALLER is the snapshot of current immediately before the innermost
active C-function/data or optimized-iterator entry. It remains that native
invocation's snapshot across JavaScript reentry, while CURRENT follows the
reentrant execution. This is not a general caller query, the incoming C
argument, or automatic WebIDL authorization. A binding must use it at its own
native boundary and apply the operation-specific pre-member check before
conversions/reentry. Missing proof is refusal, including a native call from
an unclassified custom call. Relevant settings still come from the target
binding. Neither role guesses from task owner, function prototype or incumbent.

The underlying `JS_GetCurrentContext` and `JS_GetNativeCallerContext` require
an explicit raw settings scope but do not check wrapper lifecycle. Engine
bookkeeping adds two runtime pointers and automatic saved pointers; it adds no
retained roots or allocations beyond the runtime's existing allocation. The
prepared engine identity changes, so engine objects and headers must rebuild
together and incompatible cached bytecode is refused. Existing public layouts
and ABI 5 remain unchanged. Native job execution does not establish HTML entry
or capture a Promise incumbent: the host must prepare its job scope separately.

These interfaces have no production browser consumer. Relevant role
integration, WebIDL conversion-site integration and associated-object realm
proofs, Promise reaction/thenable capture, DOM entry-site integration and origin
security checks remain separate work. A settings handle is not a permission.
The opt-in child recovery policy rejects overruns inside checked settings
bodies and synchronizes wrapper failed/retired state with the engine before
native preparation. Raw engine marking alone grants no wrapper admission.

Creation and the explicit realm output/Intl installers support three setup
modes: idle setup owns a bounded turn; setup between calls of an open task
borrows its budget and acquires the guard; setup inside a native callback
borrows the existing guard and budget. The last mode preserves the outer
outcome and stack origin. Each nested operation needs separate outcome storage.
An installer requires an unevaluated realm and an uninstalled facility; a
recursive install of the same facility is refused. A binding can install host
objects or traps between creation and installation, so those traps remain
inside this guard. Setup that queues jobs leaves them with its enclosing task,
or with its own idle setup turn for draining. Legacy installers retain their
idle-only rule. Wrapper run/call re-entry remains BUSY.

A child's script host and module loader may be installed for the first time
inside a native callback while that realm is unused. Replacing or clearing
configured services during a call is BUSY. Outside a call, explicit realm
service setters can copy or clear their non-executing configuration after
a sticky failure; this does not restore execution. The legacy module-loader
setter retains its FAILED_RUNTIME entry refusal. Script hosts, loaders, module lists and captured
Promise `then` belong to each realm. A borrowed script function's dynamic
import uses its code realm's loader. Output handles, console group depth,
counts, timers and Intl belong to the installing realm. QuickJS data-bearing
native callbacks made with `JS_NewCFunctionData` receive the caller's context
(an own-realm one, patch 0051, receives its own), so console methods and module
watchers retain their owner's slot explicitly in their function data.

Rejection lookup is keyed by promise identity across the engine. Each record
also carries a reporting realm; taking A's oldest record leaves B's records
alone. Handling a promise before take removes its pending record regardless
of the attaching realm or routing policy. Handling after take uses the policy
at that later moment. Hosted realms retain records for their hosts; unhosted
realms are judged at checkpoints without consuming hosted siblings' records.

The optional runtime rejection router selects a reporting realm while the
native callback stack is present; absent a router, the engine callback context
selects it. The router must execute no script. NULL suppresses a new report;
a foreign handle causes sticky HOST_FAILURE. Host hooks receive the triggering
native context even when policy selects a different host. Pending-record removal
precedes router invocation. This is a native policy seam, not HTML settings-
object attribution; the browser bridge and any needed record changes belong
to F.4. F.1 does not expose arbitrary realm selection to page JavaScript.

Destroy disables service reporting, releases per-realm retained values and
module handles, drops all contexts, then destroys the engine before freeing
the fixed descriptor table. Both teardown policies apply to this whole set.

## Capabilities and native bindings

`os64_js_install_output` borrows an already-open output handle and installs
only the names selected by its bitmask: OS64_JS_OUTPUT_PRINT grants `print`,
OS64_JS_OUTPUT_CONSOLE grants the WHATWG Console Standard's `console`
namespace, shaped and ordered as Chrome's (CHROME_LIKE.md § 5 CL.39). Its
levels (`log`, `info`, `debug`, `warn`, `error`, `trace`, `dir`, `dirxml`,
`table`) all print as `log` does, to the one handle. `print` writes each
value as its string conversion, but an Error with no page code run: its
head as the uncaught report makes it (`os64_js_error_head`), then its
own data stack. A console method runs the
page code Chrome's console runs for the call and no other, and writes the
line it makes as one write, or nothing (CHROME_LIKE.md § 5 CL.37 and CL.38;
DIVERGENCES.md § The console's text): the Formatter where Chrome runs it,
each argument's text by its kind, an Error by its own data `stack` or its
ToString, the later lines indented with the line's console group; a throw
in an argument's text leaves that argument's text empty and the next
argument is described, one in the Formatter or a label leaves the call,
and so does one no script can catch (the interrupt, the memory limit, a
throw a native marked uncatchable), wherever it happens; a line holding
nothing past its indent is not written;
`assert` prints `Assertion failed` (with its message) when its condition is
falsy; `group`/`groupCollapsed` print their label and indent later console
lines two spaces per level, `groupEnd` closes one and `clear` closes all;
`count`/`countReset` and `time`/`timeLog`/`timeEnd` keep per-label counts and
start times (microseconds, printed as milliseconds), and print the
standard's warnings for a missing or repeated label. Zero or unknown bits return
BAD_ARGUMENT without installing anything. The runner selects both; a browser
can select only logging and retain ownership of the web's `print` function.
Unselected names are untouched. Selected properties and functions are staged
before publication. A reusable setup exception restores original data/accessor
descriptors and removes newly published names; the handle is borrowed only
after the complete installation commits. A staged callback cannot write before
that commit.
If a host property trap or allocation failure prevents restoration, the runtime
is retired instead of returning a reusable partial installation. Unrelated
side effects of host-supplied traps are outside the property rollback.
The host keeps a successfully installed handle valid until destruction;
the library does not close it. `print` converts values with QuickJS string
conversion; in both, spaces separate arguments and one newline terminates a
call. Conversion may execute script and remains subject to the active
execution budget. A `print` conversion exception is a script exception. A
write failure is HOST_FAILURE with its os64 error code. Partial writes are
retried; zero progress is HOST_FAILURE with `host_error` zero because no
service code is available. Embedded NUL bytes in converted values are
written by length. `print` may already have written earlier arguments' bytes
when a later conversion/write fails; a console line is written only once all
of it is made.
A blocking handle operation has the handle's ordinary blocking
semantics; the engine interrupt does not cancel a blocked native write. Hosts
needing bounded output must choose an appropriate handle or custom binding.

`os64_js_install_args` copies UTF-8 argument strings into `scriptArgs`; count
zero permits a null argument array. Other null entries are invalid. The caller
may release its array/strings when installation returns. The runner supplies
the filename as argument zero; the library does not invent it. Installers run
while idle, before the first evaluation, and are each installed once. Calling
one again, or attempting setup after evaluation starts, returns BAD_ARGUMENT.
The count must fit the engine array's uint32 index range. Both installers use
the runtime's memory budget and hold the re-entry guard. A setup operation has
its own execution budget, including property traps and exception diagnostics;
it does not mark the first source evaluation as started. If host-supplied traps
queue jobs, their setup turn must drain before other setup or source execution.
For console-only setup, an existing own data object is retained and its
members outside the namespace are untouched. An accessor or non-object console is a setup exception;
the installer does not invoke a global console getter to discover the object.

`os64_js_install_intl` installs ECMA-402's `Intl` (docs/design/pending/INTL.md)
with `locale` as the realm's default locale; NULL or empty is BAD_ARGUMENT, and
a tag the data does not hold (it holds `en` and `en-US`, as written) is a setup
exception: ECMA-402 requires the default to be an available locale. It follows the installers' rules above: idle, before the first
evaluation, once, under the setup budget and the runtime's memory. The object
is published as one global property (writable, configurable, not enumerable)
only once all of it is made, so a refused allocation or a failed definition
leaves no `Intl`. As the script's last step it redefines the built-ins
ECMA-402 redefines (`Date.prototype.toLocaleString` and its date and time
halves, `Number`'s and `BigInt`'s `toLocaleString`,
`String.prototype.localeCompare`, `toLocaleUpperCase` and
`toLocaleLowerCase`). `Array.prototype.toLocaleString` and the typed
arrays' stay the engine's, which hand each element the locales and the
options (§ A join's cycle check); every refusal that can come
before that step (a default locale the data does not hold among them)
leaves them as they were, and any after it (an allocation refused, the
setup deadline, a cancel) is the runtime's sticky failure. Its script captures the built-ins it calls
as it loads, which is why it must run before any page script. Its CLDR data is evaluated
by the realm's first construction (a constructor or `supportedLocalesOf`),
not by the install, the number tables within it by the realm's first
`NumberFormat`, `PluralRules` or `RelativeTimeFormat`, and the collation by
its first `Collator`, each inside whatever call made it and under
that call's budget: a refused allocation there is the runtime's sticky
failure, as in any script. The compiled script and data are kept for the process and read
by every later runtime; that bytecode never leaves the process. The
machine's zone is `TZ`'s, by the policy `Date`'s local time follows
(`os64/date.h`), resolved to a zone name as INTL.md § 5 says.

Custom bindings use QuickJS values and lifetime rules directly. `examples/binding.c`
shows argument conversion, a thrown callback exception, and ownership on
property-install failure. Custom setup failure can leave partially installed objects;
the host destroys that runtime and must not proceed to evaluation. Engine
exceptions from custom setup belong to the host until consumed/freed through
QuickJS. The wrapper does not take ownership of arbitrary native host context.
Bindings define their own finalizers and GC marking, including cleanup of
native resources. Finalizers must not execute JavaScript.

## Source and job turns

`eval` executes a classic source buffer and discards its completion value after
checking for an exception. Callers needing script-visible results can expose a
binding or read a global with QuickJS. `run` evaluates then drains runnable jobs
through the same library machinery. Modules and top-level await are excluded.
The source pointer can be null only for length zero. The library copies bounded
source bytes and supplies QuickJS's required trailing NUL; source names are
borrowed during the call and copied/truncated for diagnostics. The source-size
limit is checked before copying, and retained source storage is included in
runtime memory accounting.

`run_file` loads a bounded file, closes its owned input handle, and uses `run`.
Reading the file grants no script-visible file capability. File read/close
errors are HOST_FAILURE, preserving the first failure's code; any nonzero close
verdict is an error. After a successful open, read/allocation/size/cancellation
failure still closes the owned input. Empty and exact-limit files are accepted;
one byte beyond the source ceiling produces LIMIT/SOURCE. The growing input
buffer is charged to the engine allocator and passed directly to evaluation,
without a second source copy by the wrapper. At buffer boundaries, a one-byte
probe checks for EOF before growth; confirmed extra input is retained after
expansion. BUSY or invalid-path refusal does not open a file.
Non-file handles are outside this helper's contract.
The execution deadline starts immediately before compilation/evaluation, after
file loading. Input size and memory cap bound loading; the initial helper does
not promise an I/O deadline. Native bindings likewise supply their own bounds.

`run_bytecode` is `run` through an `os64_js_bytecode_t`, for a host that keeps
a classic script's compiled form (BYTECODE_CACHE.md § 4). Given a blob, it
reads and runs it; asked to keep, it hands back the blob of the compile it
made, `os64_malloc`'d and the caller's. A blob is libjs's framing round the
engine's bytes: a magic, the engine's build identity (`OS64_JS_ENGINE_ID`,
generated by `tools/js_prepare.py` from the prepared sources), the kind, and
the payload's length and FNV-1a digest. All are checked before the engine
reads a byte, because `JS_ReadObject` trusts its input; a blob that fails any
check, or that the engine refuses to read, is a miss, and the source, which
is always required, is compiled instead and its blob kept when asked. A read
that fails for the runtime's own reasons (its memory, its deadline) is the
runtime's failure, as the compile's would be. The blob is read under the
run's source name (patch 0015), so errors carry the name the host gives now.
Keeping never fails the script: a write the runtime's memory refuses keeps
nothing, and its refusal is taken back off the allocator's sticky flags (the
writer frees everything it took). The write is judged by the allocator
rather than by its answer: upstream's writer returns what it wrote whatever
a failed buffer growth or atom index left out of it, so a write during which
the allocator refused anything is no blob. The reader needs no such judge:
it answers every refused allocation with an exception (the runtime suite's
read sweep refuses each in turn). A compile
that throws keeps nothing; one whose run then fails keeps its blob, which
describes the source whatever became of the run. Reading and compiling are
both inside the deadline. A build with `OS64_JS_BYTECODE_ROUND_TRIP` (host
test builds only) runs every classic evaluation through a blob it writes and
reads back, so a suite proves the bytecode path with everything it runs.

One turn starts at evaluation and ends when its runnable job queue is empty.
It has one monotonic execution deadline and one total executed-job cap. Time
spent between manual job slices counts against that deadline; slicing does not
refresh either budget. `eval` can return OK with `jobs_pending` true.
`drain_jobs` visits up to positive `slice_jobs` entries (executed or discarded),
returning MORE_JOBS if the queue remains nonempty. `run` drains until the queue empties or a non-success
outcome occurs.
No new top-level evaluation is accepted while a turn has runnable jobs; return
BUSY and preserve the turn. Reaching a slice boundary with an empty queue is OK;
if another job is runnable after the turn's total cap, the result is LIMIT/JOBS.

An empty queue does not establish that all promises resolved. Unresolved
promises without runnable work do not keep the runner alive or produce host
work. A script that creates one can complete successfully. The API reports
runnable pending jobs, not a count of every unresolved Promise.

The rejection tracker retains rejected/unhandled promises until they acquire
handlers or the turn reaches a checkpoint. Intermediate MORE_JOBS outcomes do
not report an unhandled rejection that a later job in the turn could handle.
At queue exhaustion, remaining unhandled rejections produce
UNHANDLED_REJECTION with a diagnostic for the first observed one. Their retained
values and bookkeeping count against the memory budget. At that checkpoint the
wrapper releases the reported bookkeeping and retained values; those rejections
are not reported again on the next turn. Engine notification of a later handler
for an already-reported rejection is harmless. If an exception is the primary
outcome at the same queue exhaustion, EXCEPTION takes precedence and checkpoint
bookkeeping is still released. The standalone outcome carries one diagnostic;
a browser that fires an event per rejection sets a script host instead
(§ A script host), and then that realm's records wait for its host. A
browser's tasks and checkpoints use § Host tasks; the standalone profile does
not implement the HTML event loop. The tracker finds a rejection by its
promise in a table, so neither the thousandth rejection of a turn nor a
handler added to it costs more than the first.

## Results, limits, and reuse

Outcomes use caller-owned fixed-capacity diagnostic arrays. Each operation
initializes its outcome, with NUL-terminated fields, even when formatting fails.
Truncation sets `diagnostic_truncated`; unavailable locations are zero. The
structured status and limit identify failure without parsing text.
`jobs_executed` and `jobs_discarded` are cumulative for the current turn, not
just the last slice; only executed jobs consume the execution cap. Diagnostics
may use engine conversions, which can fail or invoke script; the original turn
budget and entry guard remain active during exception extraction, with a fixed
fallback when conversion fails. Rejection checkpoint diagnostics avoid executing
reason objects: primitive conversion or real Error own string data is used;
accessors, proxies and other objects retain the fallback. Locations remain zero
because the retained API does not expose structured line/column data; no error
message is parsed. Returned status equals the
outcome's status. There is no release operation for an outcome.

OK and MORE_JOBS keep the runtime usable. BAD_ARGUMENT and BUSY reject the
operation without changing its runtime. REALM_LIMIT and ADMISSION_REFUSED
refuse realm admission before allocation and leave the runtime usable.
ABI_MISMATCH publishes no runtime at
creation and no context at access; an existing runtime stays unchanged.

EXCEPTION and UNHANDLED_REJECTION report script outcomes and keep the runtime
usable. An exception does not resume the failed script or job. Jobs already
queued remain queued: `jobs_pending` reports them, and the host drains them or
destroys the runtime. If jobs remain, the current turn and its original deadline
and executed-job count remain active; new top-level evaluation stays BUSY until
the queue empties. An exception with no runnable jobs ends the turn after the
outcome is captured. Capture the original exception before any later execution
can replace it. UNHANDLED_REJECTION is reported at queue exhaustion and ends that
turn. The runner stops on either outcome and destroys its runtime; other hosts
may continue with the documented draining rule.

Under the default and diagnostic policies, LIMIT, CANCELLED, and HOST_FAILURE
make the runtime failed: no further script or
jobs run, and pending work is discarded at destruction. An already-failed runtime
returns FAILED_RUNTIME. A browser can continue showing the document without its
script environment. Sticky limit/cancellation/host-failure signals take precedence
over an engine exception sentinel so they cannot become ordinary reusable errors.

Limit classification must be reliable when the wrapper detects it: SOURCE,
MEMORY, EXECUTION, and JOBS are wrapper-owned counters/flags. STACK is reported
only when the engine exposes a reliable signal; do not recognize it by matching
exception text. Otherwise stack overflow remains EXCEPTION. Memory accounting
uses `os64_malloc_size` plus documented metadata charges; realloc failures keep
old allocation/accounting intact. The wrapper reserves its rounded allocation
capacity before constructing the engine; its allocator ceiling is the remainder
of the configured memory limit. Engine arenas, source copies, rejection
bookkeeping and opt-in teardown ledger headers are charged through the same allocator. Native binding allocations
outside the engine require their host's own budget. DOM allocations have their
separate budget. `host_error` preserves negative monotonic-clock service codes;
file and output operations preserve their service verdicts too;
allocation refusal has no service error code and reports zero rather than an
invented errno. The target adapter's fatal wall-clock invariant remains distinct
from recoverable monotonic-clock failure.

The stack budget must fit the caller's native thread stack, leaving room for
native callbacks and host frames. Creation rejects zero, values above PTRDIFF_MAX,
and values above half its local stack address to keep engine subtraction away
from unsigned underflow. This representability guard does not discover the
thread's actual stack extent. J2 measures the standalone 256 KiB profile and
the runner's 768 KiB option cap on os64's 1 MiB mapped thread stacks, including
a bounded 64 KiB native frame. These sampled workloads establish their own
headroom, not a guarantee for arbitrary native callbacks. Browser bindings
must measure their script-to-layout paths separately.

`os64_js_cancel` atomically latches cancellation and is the cross-thread
operation. The owner observes it before execution/job entry and through the
interrupt hook. Cancellation is sticky, with no reset/reuse operation. The
caller keeps the runtime alive until cancellation callers have finished. It is
not a signal-handler API and does not interrupt arbitrary blocking native code.

Destroy runs on the owner outside active callbacks, frees queued values and
contexts, and runs eligible native finalizers before releasing the engine.
NULL is a no-op. The wrapper holds its entry guard and closes context access
before running finalizers. Native state remains alive through destruction.
`os64_js_create` selects fatal teardown: a leaked object/weak reference or
engine invariant diagnoses and exits with `OS64_JS_FATAL_EXIT`.

### Opt-in reporting destruction

`os64_js_create_with_teardown` has the same creation arguments and outcomes,
plus `OS64_JS_TEARDOWN_FATAL` or `OS64_JS_TEARDOWN_RECLAIM`. Unknown policies
return BAD_ARGUMENT and publish no handle. This additive entry does not change
the existing config, outcome, limits or binding ABI layouts.

RECLAIM is restricted to audited hosts: C-held values are in registries drained
before destruction; native cleanup does not depend on an engine finalizer; no
process-global reference retains a runtime handle; cross-thread cancellation
users have stopped. External ArrayBuffer backing stores, custom finalizers
owning host allocations/handles and shared-buffer callbacks violate this
profile unless their host releases those resources independently. Built-in
engine allocations belong to the runtime's allocator ledger.

`os64_js_destroy_report(runtime, report)` consumes the runtime under its selected
policy and writes an allocation-free report. A NULL report discards it;
`os64_js_destroy` calls this entry with NULL. A NULL runtime clears a supplied
report. A clean tracked result has `leaked == false` and zero reclaimed counts.
FATAL retains the object/weakref assertions and has no allocator ledger or
raw-buffer/string leak reporting; if it returns, its report is zero.
In RECLAIM mode the engine returns at its object/weakref assertions if objects
remain. The wrapper then frees the allocator ledger without engine entry or
additional finalizers. After clean engine destruction, remaining raw buffers
or ordinary strings are also detected and reclaimed through that ledger.
`leaked == true` is a binding bug, not successful reference ownership.
`reclaimed_blocks/bytes` describe storage freed by bulk reclamation, including
ledger metadata; they do not count leaked JavaScript values. Hosts log/count
leaks and fixtures fail on unexpected counts. Both entries invalidate every
context, value and buffer from that runtime, including leaked handles.

Ledger headers are aligned and charged to the memory budget. Fatal-profile
allocations retain their original header-free adapter. Reallocation preserves
links, payload and charge on refusal, with the existing temporary-copy budget
semantics. Other engine aborts, allocator corruption and destroy during active
calls remain fatal in both policies. Reclamation is not safe continuation of a
failed engine. Detection, allocation/global audits, native ownership and
acceptance evidence are recorded in [TEARDOWN.md](TEARDOWN.md).

### A run's string result

`os64_js_realm_run_string` is `os64_js_realm_run` that also keeps the
script's completion value when it is a string: HTML's "navigate to a
javascript: URL" makes a document of that string. The value is read when
the evaluation returns, before the turn's jobs drain, so a job cannot
change it. The caller sets `cap`, the most bytes it takes; the run sets
`kind`. GIVEN: the string as UTF-8 in `text`, os64_malloc'd,
NUL-terminated after `length` bytes, the caller's to free, a lone surrogate
written as U+FFFD. NONE: no string (another type, a throw, a run that
failed or never ran). TOO_LONG: more than `cap` bytes. NO_MEMORY: the copy
was refused, by the engine's memory or by os64_malloc. The copy's refusal
fails nothing else: the engine's sticky memory flag it raised is taken back,
and the run's status is the run's own. A NULL `result` is BAD_ARGUMENT and
runs nothing. `tools/test_js_runtime_host.sh --string-results` proves each
kind and refuses every allocation of a string run in turn.

## Host tasks

A browser runs script in TASKS (a timer's callback, the listeners of one
event), and a task is more than one entry into the engine: each listener is
a call, and HTML puts a microtask checkpoint after each. D7a builds the two
extensions DOM.md reserved for that, declared in `js_engine.h` because they
take engine values:

- `os64_js_task_begin(runtime, abi, name, outcome)` opens a task: it arms one
  execution deadline (`now + execution_ms`) and zeroes the job count. The
  name is the outcome's source name for everything the task reports.
- `os64_js_call(runtime, abi, function, this, argc, argv, returned_false,
  outcome)` calls a function value inside the open task, with eval's
  outcomes. The host owns the function, `this` and the arguments; the return
  value is discarded, except that a strict `false` is reported through
  `returned_false`.
- `os64_js_checkpoint(runtime, abi, outcome)` drains runnable jobs to
  exhaustion and judges unhandled rejections.
- `os64_js_task_end(runtime, abi, outcome)` is a final checkpoint, then closes
  the task.
- `os64_js_set_execution_ms(runtime, ms, outcome)` replaces the execution
  limit for tasks and turns started from then on.
- `os64_js_turn_open(runtime)` answers whether a job queued now would be
  drained by the turn under way: inside a call, an eval or a run, or while
  a task is open. A binding a host tells of a change between tasks (custom
  element reactions, told by the parser) asks it before queueing a job:
  a job queued outside every turn is drained by nobody, and makes the next
  `task_begin` BUSY.

The rules:

- **One task at a time.** `task_begin` is BUSY while a task is open, or while
  an earlier turn still has runnable jobs (eval's own rule). Inside an open
  task, eval, run, run_file, drain_jobs and the installers are BUSY: the
  task's checkpoints are what drain its jobs.
- **One budget per task.** The deadline and the job cap armed by
  `task_begin` hold across every call and checkpoint until `task_end`.
  Neither a call nor a checkpoint opens a fresh budget, and a checkpoint is
  not a turn's end: the task keeps its turn until it is closed.
- **Rejections are judged at checkpoints.** A call that leaves a rejected
  promise unhandled reports nothing; the next checkpoint (or `task_end`'s)
  reports UNHANDLED_REJECTION, with eval's diagnostic rules, and releases
  the bookkeeping once. With a script host, the host takes them instead
  (§ A script host).
- **A checkpoint never stops early for an exception.** A Promise reaction
  that throws is a rejection, not a job exception; what a job can throw is
  a host job's own error. The first such exception is the outcome and the
  checkpoint drains the rest, so a task never ends with runnable jobs it
  could not run.
- **A sticky failure ends the task's work.** LIMIT, CANCELLED and
  HOST_FAILURE inside any entry make every later entry of the task answer
  FAILED_RUNTIME, except `task_end`, which closes the task and reports the
  sticky status. Script execution stays refused; non-executing access, service
  cleanup and module release retain their documented failure-state contracts.
- **Calls are not re-entrant.** `os64_js_call` and `task_begin` are refused
  from inside a callback, as eval is. A native binding that must run script
  synchronously under a call (a script's `dispatchEvent`) uses the raw
  engine call: it runs inside the task, so the interrupt hook bounds it by
  the task's deadline. A raw call OUTSIDE an open task or turn is not
  bounded by anything; that is what the task bracket exists to prevent.
- **A new limit applies to the next task.** `set_execution_ms` is refused
  during a call and accepted between them; the task that is open keeps the
  deadline it was armed with. Zero or an unrepresentable value is
  BAD_ARGUMENT, as creation refuses.

`os64_js_run` is unchanged: a script element is one eval-and-drain turn, the
same budget a one-call task would have.

`tools/test_js_runtime_host.c`'s task cases hold each rule: refusals outside
and inside a task, a throwing callback followed by a call that still runs,
`returned_false`, a rejection left for the checkpoint, a throwing host job,
the job cap spanning checkpoints, a nested raw call overrunning, every later
entry answering FAILED_RUNTIME, and a changed limit arming the next task
only.

## A script host

A browser reports a script's failures to the page itself: an uncaught
exception is an `error` event at the window, and a rejection nothing handled
by the end of a microtask checkpoint is an `unhandledrejection` event, a
handler added to it later a `rejectionhandled` (HTML § Runtime script errors,
§ Unhandled promise rejections). The outcome's one diagnostic cannot carry
that: the event needs the thrown value and the promise, and needs one per
failure. `os64_js_set_script_host(runtime, abi, host, outcome)`
(`js_engine.h`) gives them to the host:

- **`exception(opaque, context, error)`** is called with every exception
  eval, run, run_file, a call, a job drain or a checkpoint catches, before
  the outcome's diagnostic is written, every job exception of a checkpoint
  and not only the first. One a sticky failure threw (the interrupt that
  ends an overrun) is not handed over: the runtime is finished with.
- **Rejections are the host's to take.** With a host set, no checkpoint and
  no turn's end judges a rejection or releases one: each waits, oldest
  first, until `os64_js_take_rejection(runtime, abi, &promise, &reason,
  &tag)` hands its promise and reason over as new references, with the
  host's `rejected` answer for it. A rejection a later
  handler reaches before it is taken leaves as it always did. Taking is
  refused (false, both values undefined, the tag 0) inside a call, on a failed
  runtime, without a host, and while jobs are runnable, since a rejection
  is unhandled only once the checkpoint that could have handled it has run.
- **`rejected(opaque, context, promise)`** is called when a promise is
  rejected with no handler and the runtime starts holding it, at once,
  while the code that rejected it may still be on the stack
  (`JS_GetScriptOrModuleName`); its answer is kept with the rejection and
  handed back by `os64_js_take_rejection`'s `tag`. A browser decides there
  which script's rejection it is, which it cannot once the stack is gone.
- **`handled(opaque, context, promise)`** is called when a handler is added
  to a rejected promise the runtime no longer holds, which is one the host
  took: what `rejectionhandled` is fired from. The engine asks once per
  promise. A rejection the runtime could not hold (its table's or its
  record's memory refused) is no exception to "one the host took": every
  refused allocation fails the runtime, and a failed runtime's tracker
  calls no hook again.
- The hooks run inside the wrapper's guard, so they must run no script and
  make no wrapper call; they keep what they need (`JS_DupValue`) and act on
  it after the call returns. The outcome is unchanged by a host: a call that
  threw is still EXCEPTION with its diagnostic.
- `NULL` clears the host, and is accepted from a failed runtime too, so a
  host can clear itself before its opaque goes away; setting or clearing is
  BUSY during a call. A cleared host leaves the rejections it did not take
  to the next checkpoint's judging. Destruction releases whatever is left.

`tools/test_js_runtime_host.c`'s script host cases hold each rule:
exceptions from eval, a call and a checkpoint's job reaching the host beside
their outcome; rejections taken oldest first, never inside a call or with
jobs runnable; a rejection's tag, `rejected`'s answer asked while the
script that rejected it was on the stack; one handled before it was taken
gone, and five thousand
handled newest first leaving nothing; a handler added to a taken one
reaching `handled`; a cleared host handing rejections back to the
checkpoint; an overrun's exception kept from the host; and a host cleared
from a failed runtime.

## Modules

An ES module cannot be run the way a classic script is, in one call from
its source: its imports are other files, which a browser fetches, and the
module cannot be linked until every one of them is compiled. The pinned
engine resolves a module's imports as it compiles it, through a loader that
must answer at once, so an entry compiled before its imports are fetched
fails. Patch 0012 (`JS_EVAL_FLAG_NO_RESOLVE`) lets it wait, and the
wrapper's module entry (`js_engine.h`) is built on that:

- **A module is compiled under its name**, which is its URL: what its
  imports are resolved against and, unless the host gives another,
  `import.meta.url`. `os64_js_module_compile(runtime, abi, source, length,
  name, url, &module, outcome)` compiles it UNRESOLVED and hands back the
  host's handle; it runs no script, so it is accepted outside a call
  whether a task is open or not. A syntax error is EXCEPTION, its
  diagnostic in the outcome and nowhere else: no task is running to report
  it to, so a script host's `exception` does not hear it (a browser reports
  a module's syntax error when the script that imports it runs).
  `url` is for an inline module script, which HTML gives the document's
  URL while each still needs a name of its own: the engine finds modules
  by name, and a second module of one name is never found. Compile each
  name once.
- **Its requests are read before it is resolved**:
  `os64_js_module_requests(runtime, abi, module, each, opaque, outcome)`
  hands each static import and export-from specifier, as written, in
  source order. A host fetches what they name and compiles each as it
  arrives, and asks each of those for its own.
- **The loader** (`os64_js_set_module_loader`) is the host's answers:
  `resolve(base, specifier)`, the name a specifier means in the module
  named `base` (os64_malloc'd; NULL names nothing and the import throws),
  and `source(name)`, a module's source (borrowed for the call; false for
  none). Resolving always asks `resolve`; `source` is asked only for a name
  no compiled module has: a dynamic `import()`, a static import nobody
  compiled, and a module the engine let go of. That last is the engine's
  rule, not the host's: a failed resolve unlists every module no run has
  resolved, other graphs' included (the handles keep theirs alive, but
  they are no longer found by name), so a host answers `source` for any
  name of its map, not only for names it has not fetched. Both run inside
  a call and must run no script; `source` may block (a browser fetches a
  dynamic import there). `baseless(base)` may be NULL: it is asked when an
  `import()`'s own specifier resolved to nothing, and says the script named
  `base` has no address to resolve against (a classic script of another
  site), which the thrown words then say. `meta(base, specifier, why)`
  answers `import.meta.resolve`, and may be NULL, which throws.
- **`import.meta`** has HTML's two properties, made as the module is
  compiled: `url`, and `resolve(specifier)`, a function of the module's
  realm that asks the loader's `meta` what the specifier means in the
  module it was made for, however and by whomever it is called. It loads
  nothing. The argument is turned to a string, a lone surrogate in it to
  U+FFFD, as a URL's parse reads it (Chrome 159 throws, Firefox does not),
  and a NUL to C0 80, for the host to read as a URL's parse does: nothing
  at either end, `%00` inside; in the words of a throw it is U+FFFD. No answer is a
  TypeError in the host's words, or libjs's when it gave none. The object
  is marked for the member census (patch 0052), so a host that has set
  those handlers hears of it, a marked object it never marked itself.
- **Which `import()` is asking** is `os64_js_realm_import_call`'s answer
  (patch 0074), for a loader and at any other time: the call's place in the
  runtime's count, how many calls have been made, and whether the
  specifier in hand is the call's own or an import written in a module it
  reached. HTML has calls made before a module failed share the failure
  and a later one ask for it again; the engine's promise jobs run each
  call's load long after it was made, so a host compares the call's place
  with the count it kept at the failure.
- **An import that fails throws a TypeError in one table's words**
  (`runtime/words.inc`, `os64_js_words`), by the context's error dialect.
  An `import()` whose module, or any module under it, could not be had
  names the address the call named; a specifier that names nothing is
  named as written.
- **A module runs once, inside an open task**: `os64_js_module_run(runtime,
  abi, module, outcome)` resolves its imports by name among the modules
  compiled so far (asking `source` for any it cannot find), links and
  evaluates, under the task's deadline and job cap. OK means the
  evaluation began; EXCEPTION means resolving or linking threw (an import
  nobody could load, an export that is not there) or the evaluation failed
  at once. A module that failed may be run again, for a second script
  element naming it: the error its evaluation threw is thrown again and
  nothing is evaluated twice, and one that never resolved or linked is
  tried again. Any other second run is BAD_ARGUMENT.
- **Its evaluation settles when it settles.** A module with a top-level
  `await` can leave the task with nothing runnable and its evaluation still
  pending, because what it awaits (a timer, a fetch) has not come:
  "drained" is not "finished". `os64_js_module_state(runtime, module,
  &failure)` answers UNRUN, PENDING, FULFILLED or REJECTED (with the
  failure's outcome), and a host asks it after every turn's drain, not only
  the first.
- **A module's failure is an exception, never an unhandled rejection.**
  HTML reports a module script's error as it reports a classic script's
  (an `error` event). The engine rejects the evaluation's promise instead,
  so the wrapper takes that rejection as the module's failure: kept for
  `module_state` under the module's name, and handed to a script host's
  `exception`, not its `rejected`. A failure at once is the run's own
  outcome. A module still evaluating when its run returns is **watched**:
  the wrapper attaches a rejection handler of its own through the engine's
  `then`, read at construction before any script ran (a page may replace
  the one it can reach), so its failure is heard even when an `import()`
  of it has handled the promise and the tracker stays silent. `then` asks
  the promise's `constructor` for its species, which a page can replace;
  the evaluation's promise is the engine's own and no script holds it, so
  the wrapper gives it an own `constructor` of undefined first, and
  watching asks the page nothing. A failure heard after the run returned
  has no call of its own, so it is **owed** to the outcome of the call
  whose jobs surfaced it, as an EXCEPTION naming the module, when that
  outcome is still OK; another waits for the next call that runs jobs or
  checkpoints (never a task's begin), in the order they failed, so each is
  in exactly one outcome. Any call that drains jobs can therefore answer
  EXCEPTION for a module that is not its own. A host that keeps one
  failure a task keeps the first: a second late failure in a task that
  already failed is heard by the host's `exception` and no further. Patch 0012 also makes
  handled the inner promise of a module body the engine takes as the
  module's error, which the tracker otherwise heard as a second, unhandled
  rejection.
- **A handle is the host's until it lets go**: `os64_js_module_release`, or
  destroy for the ones still held (TEARDOWN.md). The module stays the
  engine's while anything imports it.
- **A module's bytecode is kept and read as a classic script's is**
  (`os64_js_module_compile_bytecode`, BYTECODE_CACHE.md § 9): the same
  framing, kind `m`, with the module's NAME in the head. Reading a module
  enters it among the context's modules under the name it was written
  with, and no read can give it another, so a blob is read only by a
  compile of that same name; any other is a miss and the source compiled.
  `url` is the compile's, as it is uncached: `import.meta.url` is set
  after the read and is not in the blob. A module is written unresolved,
  as it was compiled, and read unresolved. A read keeps nothing, and a
  NULL bytecode is BAD_ARGUMENT. Patch 0016 makes a read that fails part
  way leave nothing listed.

`tools/test_js_runtime_host.c`'s module cases hold each rule: a graph
compiled before it is resolved and run once found by name, with no load
asked; its request named first; an inline module's `import.meta.url` and
its import not evaluated again; a cycle; a module nobody compiled loaded,
and a dynamic `import()` answered inside the task; requests in source
order; a syntax error (the compile's alone, the host hearing nothing), an
import nobody can load, a missing export and an evaluation that throws,
each the module's own and the last heard once as an exception and never as
a rejection; a top-level await pending after its
task and fulfilled, or rejected in a later one and that call's outcome,
reported once; a late failure an `import()` also waits on; two late
failures surfaced by one call, the first its outcome and the second the
next call's; a page's counting species getter, which watching a module
reads no more than running it does; and a failed resolve
reached again, by a graph sharing a module whose import failed and, for a
cycle whose entry failed, by a later graph and by `import()`. The module
sweep fails
every allocation of a graph's run in turn, on the target core and the
instrumented engine, under RECLAIM; it compiles uncut, because a compile
under memory pressure is DEBTS.md's 0011b row. The watch sweep does the
same to a watched module's life, its run and the later task that fails
it: each refusal either leaves the failure reported or ends the runtime,
and destroy reclaims all. The module bytecode cases
run a graph compiled keeping its blobs, then read from them in another
runtime (requests named, imports found by name, nothing loaded); an inline
module's blob read under another URL; blobs refused for another module's
name, a classic script's kind, and a module's offered to a classic run;
and a throwing compile keeping nothing. Their sweeps fail each allocation
of a read, and, for the same 0011b reason, each from a keeping compile's
last back through its write's first.

## Reserved for later work

Nothing. The three extensions DOM.md reserved are built: the host tasks
above (D7a), the callback budget check (D10, § Native callback budget
checking) and the creation-selected reporting destruction (D8, § Opt-in
reporting destruction). Each was reviewed as its own slice. The script host
(§ A script host) came later, with the Modern Web arc's P2a.

## Review and implementation gates

Fable's first review approved the interface shape and continuous budget across
manual slices. The reviewed interface includes reusable script exceptions,
serialized class-ID slots, per-binding ABI checks and selected output names.
R0's header and examples have syntax checks; R2's maintained host/guest fixtures
provide implementation evidence in VALIDATION.md.
R1 supplies target C adaptation and compatibility-header publication without
bringing host libc into the exported binding header. R2 implements and tests
the lifecycle, limits, installers, error fallback, job tracking, cancellation,
header mismatch, custom callbacks, and fatal teardown contracts. J2 records
the standalone production profile's guest evidence. M1 supplies the maths library.

## Fast queries

A binding asks some questions on every member access and every callback:
which realm a context belongs to, whether a realm's context may be lent,
which realm answers for a settings role, whether the budget still holds, and
the incumbent of a callback it captures. The checked forms answer each with
a zeroed outcome, an ABI string comparison and a walk refusing an outcome in
use; for a caller that asks a million times a second those are most of the
cost, and none of them can change between two calls.

`os64_js_query_open` makes a pass (`os64_js_query_t`, js_engine.h § THE FAST
QUERIES): it compares the caller's ABI with libjs's once, as every checked
form does, and records the runtime and its incarnation. It refuses a runtime
being destroyed. The pass is the caller's storage; it holds no libjs
resource, so it may be freed without a close, and `os64_js_query_close`
clears it. A fast query refuses a pass never opened, closed, absent, or one
whose incarnation is not its runtime's.

| Fast form | Its checked form | What the fast form keeps | What it leaves out |
|---|---|---|---|
| `os64_js_query_realm_context(q, realm)` | `os64_js_realm_context` | the realm belongs to the pass's runtime; runtime destroying, failed or cancelled; realm failed; the legacy escape | the ABI comparison, the outcome's zeroing and in-use walk |
| `os64_js_query_realm_from_context(q, ctx)` | `os64_js_realm_from_context` | the primary realm's checks above, then the membership scan | the same |
| `os64_js_query_lendable(q)` | the checks `os64_js_query_realm_from_context` makes before its scan | the primary realm's checks above: runtime destroying, failed or cancelled; primary realm failed | the same, the legacy escape (no context is lent), and the scan |
| `os64_js_query_settings_realm(q, role)` | `os64_js_settings_realm` | callback cleanup executing; runtime destroying, failed, allocation-failed or cancelled; private setup; the role; an active checked scope and turn; the realm a member, not retired, not staged; the legacy escape | the same |
| `os64_js_query_origin_realm(q, role)` | none: whose code holds a role, for a question of origin alone | every check of `os64_js_query_settings_realm` except retirement: a retired realm answers (its functions still run after its frame went), a failed or staged one does not | the same as `os64_js_query_settings_realm`; never an act's entry, incumbent or source, which ask `os64_js_query_settings_realm` |
| `os64_js_query_settings_open(q)` | the checks `os64_js_query_settings_realm` makes before it resolves a role | callback cleanup executing; runtime destroying, failed, allocation-failed or cancelled; private setup; an active checked scope and turn | the same, the role, the realm's admission and the legacy escape (no realm is answered) |
| `os64_js_query_budget(q)` | `os64_js_check_budget` | an active budgeted call; the deadline, cancellation and sticky failure through the same observation | the same, and the failure's limit and host error, which only an outcome carries |
| `os64_js_query_callback_capture(q, value, record)` | `os64_js_callback_capture` | every check of the settings query for `INCUMBENT`, once; an object and an empty record | the same, and the second readiness check the checked form makes through its own settings call |
| `os64_js_query_callback_with_settings(q, entry, record, body, opaque, value, why)` | `os64_js_callback_with_settings` | the pass open; callback cleanup executing; runtime destroying, failed, allocation-failed or cancelled; private setup; a matching record, a body and an output; entry and incumbent members, not retired, not staged; an active turn or open task; cancellation and the allocator's failures latched before and after the body; the scope's nesting limit | the ABI comparison, the outcome's zeroing and in-use walk, the failure's limit and host error, and, inside an active call, the clock read before and after the body |

Each fast form shares its checks with the checked form's code, so the two
cannot drift apart; the origin query shares the settings query's, with
the one admission it relaxes. Each answers NULL, false, or a status, where its checked
form refuses; a callback form names the refusal through `why`, and a caller
of any other that needs to know why asks the checked form. No form allocates
anything of its own, and no owner-thread check is made by either form.

A callback form inside an active call borrows that call, as its checked form
does. From an open task with no call active it is its checked form, given
an outcome the runtime keeps for it: entering a call needs an outcome to
own, and every callback made inside a call entered that way borrows it.

A borrowed callback reads no clock. It is watched as any code in the call
it borrows is: the call observed the budget as it began; the engine calls
libjs's interrupt handler, which observes it, once every 10000 polls of a
context (a poll at every function call and every backward branch); and the
call observes it as it leaves, as does the drain before each job it runs.
At its entry and its return the callback latches only the verdicts no clock
decides, cancellation and the allocator's failures, so a callback that finds
the runtime cancelled or out of memory is refused, and one that leaves it so
answers that failure. A deadline spent inside a borrowed callback is noticed
by the next of those observations, never later than 10000 polls of the
context that polls, and not as the callback returns: a later listener of
the same dispatch and its caller's code run first, up to that bound. The
counter is the context's, so code that takes turns across several realms
can run 10000 polls in each between two observations (DEBTS.md). This is
the bound a callback had with no settings policy, which reads no clock
either. The clock is read where a call or a task begins and ends, and by
the drain, not by the callbacks they contain, because on os64 a read is a
system call.

## Native callback budget checking

`os64_js_check_budget` accepts the runtime, caller ABI and a separate outcome.
It requires an active turn and observes its existing deadline, cancellation and
sticky failure state without entering JavaScript, draining jobs or restarting
the clock. Passing the outer active outcome is refused as BUSY without changing
it. Hosts can check before and after synchronous native work; elapsed native
work belongs to that turn, even when JavaScript catches the resulting exception.
A native operation still needs its own bounded behavior because this check
cannot interrupt it midway.

Yonder selects a 128 KiB engine stack for synchronous geometry callbacks. The
standalone default remains 256 KiB. Combined native/engine guest evidence and
the integration boundary are recorded in [DOM_D10.md](../../../docs/design/pending/DOM_D10.md).

### Explicit browser legacy arguments helper

The patched binding header exports `JS_GetLegacyFunctionArguments`. A browser
may install an accessor which calls it; standalone context construction leaves
QuickJS's throwing `Function.prototype.arguments` unchanged. The helper accepts
an ordinary non-strict function from the calling context, copies its innermost
active frame into an unmapped arguments object, and returns null if inactive.
Strict, arrow, native and other unsupported function kinds throw TypeError.
The snapshot owns its values and does not expose or alias stack storage. The
calling binding charges this synchronous work to its active task. D11's
consumer and regression evidence is in
[DOM_D11.md](../../../docs/design/pending/DOM_D11.md).

### Explicit browser global-miss handler

The patched binding header exports `JS_SetGlobalMissHandler(ctx, handler,
opaque)`. While a handler is installed, it hears each string name that a
lookup on the context's global object runs out of prototype chain for. The
lookup can end in either of the engine's two places that answer "not
found": the general property read, or the interpreter's inline field read.
A symbol or an integer index is not heard, and neither is an `in`,
`hasOwnProperty` or descriptor query, because none of those is a lookup
(patch 0063 tells those to handlers of their own, the section below).
The handler runs before the lookup answers, and the answer is the engine's
own (undefined, or the ReferenceError). The name is in the engine's stack
buffer, truncated to its atom-print size, so hearing it allocates nothing.
The handler must not enter the engine. A standalone context installs none.
While a script of another context is on the stack, that context must have
a handler installed too (patch 0064, below). libdom's
`os64_dom_set_global_miss` is the browser's door to it, and yonder's page
file is the consumer
([YONDER_DIAGNOSTICS.md](../../../docs/design/pending/YONDER_DIAGNOSTICS.md)).

### Explicit browser member-miss handler

Patch 0052 exports `JS_SetMemberMissHandler(ctx, handler, opaque)` and
`JS_SetMemberMissHeard(obj, heard)`. A host marks the objects whose
members it wants counted; while a member handler AND a global-miss handler
are installed, the member handler hears each string name that a lookup on
a marked object itself runs out of prototype chain for, with that object,
when the object is also the lookup's receiver. A lookup that starts at a
prototype for another receiver (a proxy's or an exotic object's forward,
`super`) is the miss of the object it started from, not of that
prototype, and is not heard. The one exception is patch 0064's RESUMED
walk: the interpreter's inline field read walks plain objects itself and
hands the lookup to the first exotic object on the chain for the
receiver, so a lookup that starts at an exotic object for a receiver that
is not exotic, whose chain reaches it through plain objects none of which
has the name, is the receiver's miss and is heard as the receiver's.
Any other lookup of that shape, whatever made it (`Reflect.get` asked of
such an object for such a receiver, or `super` from a home object whose
prototype is such an object), looks the same and is heard the same. A
marked object whose class reads its properties through a hook of its own
(`get_property`) answers there and is not heard
by the engine; its host tells such a miss itself if it wants it counted.
It is heard at the global-miss handler's two places and behind its one
test, so a context with no global-miss handler hears nothing and pays
nothing new on the lookup path. A lookup on an unmarked object whose chain
passes through a marked one is not heard, unless the marked one is its
immediate prototype marked for its instances (below). The terms are the
global handler's: no symbol, index, `in`, `hasOwnProperty` or descriptor
query; the answer is the engine's own; the name is in a stack buffer; the
handler must not enter the engine. The object is borrowed for the call.
The mark is a bit of the object, cleared when any object is made, so it
dies with the object and is never inherited from a freed one. libdom's
`os64_dom_set_member_miss` is the browser's door to it.

### Whose census hears an object, and instances (patch 0064)

A member hearing (a miss, a question, a listing) goes to the handlers of
the context that MADE the object (its creation identity, patch 0031),
whichever context's script reached it: a window's objects are its own
census's, and another window's script reading, asking about or listing
them is heard there. The handler is called only while a global-miss
handler is installed in each of three contexts: the object's; the asking
script's, the realm of the nearest script frame on the stack; and the
context the act runs in, which is the asking script's own unless a builtin
of another window does it (a builtin runs in the realm it belongs to, so a
frame's `parent.Object.keys(parent.navigator)` runs in the parent's). A
page that installs the census in every window hears every window's
objects, and a context without one pays only its one test, which is made
on the context the act runs in. The corner this leaves: a script that
calls a builtin of a third window whose census is off is not heard, even
when its own window's and the object's are on. A question and a listing
need an asking script; with none on the stack they are not heard (below).
A miss with no script on the stack, a host's own read, needs the object's
context and the one the read runs in. The global object reached by a
lookup or a question is always the context's own that the act runs in,
and a miss on it is heard on the same terms: its context's handler, and
the asking script's when a script is on the stack (a host's forward may
read another window's global in that window's context). The owner is
found by a field compare for the objects of the context the act runs in
and by a walk of the runtime's contexts otherwise; a miss on an object
whose context is gone is heard by nobody.

A question or a listing about a marked object whose maker cannot hear it
(the context is gone, or its global-miss handler or the ask or list
handler is not set) goes to the asking script's context instead, when that
one has the handler. This is for a window's proxy, which keeps the context
that made it for its life while the window it names changes: for a proxy,
"the object's window" is the window it names now, and its maker does not
matter, so a frame's first window with no census, whose proxy the parent
kept, does not silence the next window's census. Any marked object takes
that step, not only a proxy, so an ask or list handler may be handed an
object another context made and must not take it for one of its own:
libdom answers a proxy for the window it names and looks every other
object up in its own realm's table (one corner of that look-up is booked
in DEBTS.md). A miss takes no such step: a proxy answers a read through
its own hook and tells its own miss.

`JS_SetMemberInstancesHeard(proto, heard)` marks a prototype for its
INSTANCES: a miss on, or a question about, an object whose immediate
prototype it is goes to the member handlers with `proto`, as if `proto`
itself had been missed or asked, so a platform object's instance is heard
as its interface. The test is the immediate prototype's alone, which for
any other object reads its flags, its shape's prototype and that
prototype's flags: `Object.create(proto)` is heard as an
instance, a page's subclass instance (whose immediate prototype is the
page's) is not, and a `Proxy` never is. A listing of an instance is not
heard. The mark is a second spare bit of the same flags byte, cleared when
an object is made; a static assertion holds `JSObject`'s size.

`JS_IsLanguagePrototype(ctx, obj)` answers whether `obj` is one of the
prototypes `ctx` made for the language's own classes and errors (Object,
Array, Function, Promise, Map, the typed arrays, the native errors, the
iterators), which a host leaves unmarked for instances.
`JS_CensusChainLacks(ctx, obj, prop)` answers 1 when nothing on `obj`'s
chain, `obj` included, has `prop` and no `Proxy` is on it, asked as the
question census asks (the chain walked for a Proxy first, then each
object for an own property without a descriptor, a host hook's exception
dropped), 0 otherwise: for a host whose own forward ends in a miss it
tells the census itself, without running a page's code.
`JS_GetNearestScriptContext(ctx)` answers the context of the nearest
script function on the stack, below any builtin's frame, or NULL when no
script is on it: the asking script's context of the three above, which
such a forward must ask too, since the context it runs in is a builtin's
when another window's builtin read.

### A get no census hears (patch 0069)

`JS_GetPropertyUnheard(ctx, obj, atom)` and
`JS_GetPropertyStrUnheard(ctx, obj, name)` are `JS_GetProperty` and
`JS_GetPropertyStr` whose own miss is told to no handler, global or
member: for a host reading members of an object a caller handed it, a
WebIDL dictionary, which is the page's object read for what it holds and
no page's reach for a member. The answer is the engine's own and the same.
Only that lookup is unheard: a getter (the page's or the host's) or a
proxy's trap it runs makes lookups of its own, each heard as any is; an exotic
object's `get_property` hook is called without the flag, so a host's
forward (a window proxy's, `Location`'s) and any hearing of its own are as
for any read. Underneath,
`JS_GetPropertyInternal`'s last argument is flags:
`JS_GET_PROPERTY_THROW_REF_ERROR` (upstream's `throw_ref_error`) and
`JS_GET_PROPERTY_UNHEARD`. libdom's dictionary reads use it
(`d_dictionary_get`).

### Host autoinits (patch 0070)

`JS_DefineAutoInitHostProperty(ctx, obj, atom, host, flags)` defines a
property whose value the host makes the first time something asks for it.
Until then it costs its property slot and no allocation. `host` is a
`JSAutoInitHost` the host owns, whose first member is the init; the engine
never frees it, and every such property points at it until the property is
made or freed. It must therefore outlive every context in which a property
points at it. libdom's records live in the binding, which is freed after
the engine.

`obj` must be an ordinary extensible object: an exotic object answers for
its properties through its own hooks, which would not see this one. Any
other object, or a property already on `obj`, is refused (TypeError, -1).
`flags` are its writable, enumerable and configurable bits, and they stay
exactly those while it is unmade: `JS_DefineProperty` makes an autoinit
before it redefines one.

The init runs in the realm that defined the property, whichever realm
touched it. It is given the object and the name, and must not change the
object's properties. What it returns becomes the value. On the global
object the value becomes a global variable, and its reference is allocated
before the init runs. An exception leaves the property an autoinit that
asks again at its next touch.

The init has failed when it answers JS_EXCEPTION, and also when it answers
a value while an exception is pending that was not pending when it was
called: the engine's function constructors return a function whose
`length` or `name` could not be defined and leave the exception pending,
so an init that misses the check fails rather than making a half-made
value permanent. The value it answered is freed, the property stays an
autoinit, and the pending exception is the one the reader sees. An
exception already pending when the init was called is the caller's, and
the init is judged by its answer alone, so what cannot be told apart is
an init that failed silently while the caller's exception was pending: its
value is kept.

| pending when called | pending after | the init answered | the property |
|---|---|---|---|
| no | no | a value | made with it |
| no | yes | a value | still an autoinit; the value freed, the exception the reader's |
| yes | yes | a value | made with it (a silent failure cannot be told apart) |
| yes | no | a value | made with it |
| either | either | JS_EXCEPTION | still an autoinit |

What asks:
- a get, including Object.values, Object.entries, a spread and
  Object.assign, which get each enumerable value;
- a define;
- a read of its descriptor, including Object.getOwnPropertyDescriptors,
  which must make every one;
- on the global object, a script that NAMES it. A script binds the global
  names it uses when it starts, before any of its code runs, so a name in
  a branch never taken is made, and a refused init fails the whole script,
  outside any `try` it holds.

What does not ask:
- `in`;
- the name listings (getOwnPropertyNames, Reflect.ownKeys);
- for-in, and a spread or Object.assign of a non-enumerable one, which
  filter on its enumerable flag first;
- Object.keys and JSON.stringify. They read the flag from the property's
  shape where upstream reads a descriptor, so an enumerable one is listed
  unmade.

An exotic object whose own-property hook forwards to the object holding
one (a window proxy) is upstream's: its listings read each name's
descriptor through the hook, and so make it.

A delete removes it unasked.

### What an object handed to eval or to the Function constructor stands for (patch 0071)

`JS_SetHostCodeForEval(rt, callback, opaque)` is ECMA-262's
HostGetCodeForEval, for the whole runtime. The callback is asked what code
an object stands for, and is given the realm of the eval function or
constructor being called (the engine calls a C function in its own realm),
never the caller's. It answers:
- a string: the code the object stands for;
- any other value, JS_UNDEFINED among them: "not mine";
- an exception, which is thrown from the call that asked.

The callback reads; it must run no script. It is asked in the middle of a
conversion whose other steps call a page's code in a fixed order, and a
callback that ran script would put its effects among them.

Two places ask it, and nothing else does:
- **eval**, direct or indirect, handed an object. A string answer is
  evaluated exactly as that string handed to the same eval would be,
  direct eval's scope included; "not mine" gives the object back
  unevaluated, as upstream does for every object.
- **The Function constructor** and its generator, async and async-generator
  kin. Left to right, each argument that is an object is asked about
  before its ToString. A string answer is that argument's text, and the
  object's own toString is not called; "not mine" goes through ToString as
  upstream's, which may call it. An exception, the callback's or a
  toString's, ends the conversion there: no later argument is asked about
  or converted.

A string, and a primitive that is not one, are never asked about, in
either place. Passing NULL takes the callback away, and both places are
upstream's again. With no callback the patch changes nothing.

### Whether a string may be compiled as code (patch 0072)

`JS_SetHostCanCompile(rt, callback, opaque)` is ECMA-262's
HostEnsureCanCompileStrings, for the whole runtime. The callback is asked
about a string that is about to be compiled, before it is parsed, and is
given the realm of the eval function or constructor being called. 0 lets it
compile. Nonzero, with an exception pending, refuses it, and that exception
is what eval or the constructor throws, a syntax error in the string never
being reached. It cannot change the string.

- **eval**, direct or indirect (`JS_HOST_COMPILE_EVAL`): asked about its
  argument when that is a string, the empty one too, or about the code
  patch 0071's callback gave for an object, `trusted` then being true. eval
  of anything else compiles nothing and asks nothing.
- **The Function constructor** and its generator, async and async-generator
  kin (`JS_HOST_COMPILE_FUNCTION`): asked about the whole function they
  assembled, after every argument has been converted, with `trusted` false
  whatever the arguments were.

Unlike 0071's, **this callback may run script**, compiling included: it is
then asked about that too, and one with no end stops at the engine's stack
check. The string asked about is held by the engine across the call and is
the one compiled.

`JS_Eval` and its kin do not ask: a host's own compile is the host's to
judge. Passing NULL takes the callback away, and with none everything
compiles as upstream does.

### Explicit browser questions and listings

Patch 0063 adds to the census of a script's lookups a census of its
questions and one of its listings, under the same switch: each is heard
only while a global-miss handler is installed, and each place it is heard
tests that handler's pointer first, so a context with none pays one test
there and nothing else. The two miss handlers keep hearing lookups alone:
a question is a different act from a lookup, and a host that heard both
on one handler could not tell afterwards which names a script only asked
about.

`JS_SetGlobalAskHandler(ctx, handler, opaque)` and
`JS_SetMemberAskHandler(ctx, handler, opaque)` hear each QUESTION that
finds a name missing, the first for the global object, the second for a
marked object, with the object, on the miss handlers' terms (the name in a
stack buffer, the handler never entering the engine), once the question
has its answer, which is unchanged. With no ask handler for the object
asked, the question is heard by nobody. A question is `in`
and `Reflect.has` answering false, and `hasOwnProperty`, `Object.hasOwn`,
`Object.getOwnPropertyDescriptor`, `Reflect.getOwnPropertyDescriptor` and
`propertyIsEnumerable` answering that the object has no own property of
the name, when no object on its prototype chain has one either. The object
asked must be the global object, the context's own `global_this` (patch
0043), which is heard as the global object, a marked object itself, or an
instance of a prototype marked for its instances (heard as that
prototype, its own chain the one checked); any other object whose chain
passes through a marked one is not heard. A chain with a
`Proxy` on it is not heard, and is asked nothing: the walk finds the Proxy
by the prototypes before it asks any object for the name, and asks each
prototype for an own property without a descriptor, so no getter or trap
runs. An exception raised by a host's exotic hook during that walk is
dropped and nothing is heard. A symbol or an index is not heard. Questions
are heard at the operator and the builtins, never inside `JS_HasProperty`,
which also resolves global variables, a `with` scope and a proxy's
forward. libdom's `os64_dom_set_global_asked` and
`os64_dom_set_member_asked` are the browser's doors to them.

A question or listing is heard when a script made it: a script frame is
on the stack, below any builtin's, whichever context's it is, on the
three contexts' terms above. A builtin runs in the realm of the method
called, so another window's script calling this window's `hasOwnProperty`
or `Object.keys` on this window is heard by this window when the calling
window's census is on too, as patch 0064 hears every window's objects in
their own. A host implementation's script (`JS_PrepareHostImplementation`) is a
script here, so what it asks or lists is heard as a page's. With no script
on the stack nothing is heard: that is a host's own call, and also a
builtin run as a callback with nothing beneath it (one given to a promise
as its reaction, or to a host's timer), which the engine does not tell
apart.

`JS_SetMemberListHandler(ctx, handler, opaque)` hears each LISTING of the
own names of the global object, the context's `global_this` (as the global
object) or a marked object (never an instance), with the object, after the
names are in hand
(for a fast array's `for-in`, which is walked by its count, the count):
`Object.keys`, `values` and `entries`, `getOwnPropertyNames`,
`getOwnPropertyDescriptors`, `Reflect.ownKeys`, `JSON.stringify`'s list of
an object's keys, `for-in` (the object it starts at, not the prototypes it
walks), and the copy a spread, a rest and `Object.assign` make. A listing of
symbols alone (`getOwnPropertySymbols`) is not heard, and neither is a
host's listing through `JS_GetOwnPropertyNames`; a host's
`JS_JSONStringify` lists as `JSON.stringify` does, and is heard when a
script of the context is on the stack. The object is borrowed for
the call, and the handler must not enter the engine. libdom's
`os64_dom_set_member_listed` is the browser's door to it.

### Where an error was made, and the error dialect

Patch 0053 keeps the frames an Error's `stack` is laid out from on the
Error itself, where no script can reach them, and exports four calls.

`JS_GetErrorFrames(ctx, error, first, out, cap)` copies up to `cap` of
those frames, from the `first`th, into `out` and answers how many the
Error holds, or -1 for a value that is no Error made by this engine with
frames (a plain object, a proxy, an Error whose capture was refused). An
Error a host makes with a `stack` of its own, as libdom's structured
clone reader does, holds none until script throws it; patch 0061 then
takes the frames of that first throw onto it, under either dialect,
leaving `stack` as it was, and a later throw changes nothing. One that is
rejected and never thrown still holds none. A frame is its kind
(`JS_ERROR_FRAME_SCRIPT`, `NATIVE`, `COMPILE`, the place a script
that did not compile stopped, or `HOST`, patch 0062's: a function of a
script prepared with `JS_PrepareHostImplementation`, with its file and
place as a script frame has them, which `stack` lays out as a native
frame, so a host finding where a page's error was made passes over it),
the script's name as it was compiled (an
atom, `JS_ATOM_NULL` for a native frame or a function with no debug
information), the function's name (a string, which may be a rope,
so it is read through the engine's string calls and never as a
`JSString`; `JS_UNDEFINED` for a compile frame), and the 1-based line and column (0 when not known). Everything is borrowed
from the Error and valid while the caller holds it; nothing is allocated
and no script runs. A script that writes, deletes or redefines `stack`
changes none of it.

`os64_js_error_stack(ctx, error, out, cap, &truncated)` writes those
frames as the classic text, one `    at name (file:line:column)` a line
(`    at name (<anonymous>)` for a script frame with no script known,
`    at file:line:column` for a compile frame, `    at name (native)` for
a native one), under the compiled names, and answers whether the value
held frames; `out` is "" when it held none, and `truncated` says whether
a frame did not fit or a name could not be read. It runs no script. A
function's name is the page's, so its form holds whatever the page named
a function: every frame is one line ended by a newline, a byte below
0x20 or 0x7F in a name or file is written as `?` (the text is a C string,
so a name or file holding a NUL is written up to it), and a name never ends a
line, so the place a reader takes from a line's end is the frame's own
(js_engine.h says the same beside the declaration). The runtime's outcome
and a rejection's record read it, so neither can be moved by what a page
wrote in `stack` or named a function; a value with no frames leaves the
outcome's `stack_trace` empty, since a `stack` it carries is the page's
text.

`os64_js_error_field(ctx, value, key, &out)` finds an Error's `name` or
`message` as the uncaught report reads it (CHROME_LIKE.md § 5 CL.40):
the first property of that name on the value's prototype chain, taken
only when it is a data string; an accessor or another value there gives
`JS_UNDEFINED`, running nothing and asking nothing further up, and a
Proxy on the chain ends the walk, asking it nothing. It answers 0, or -1
when an allocation failed or a host refused a property read (the
exception left pending). `os64_js_error_head(ctx, error, out, cap,
&truncated)` lays those two out as the report does: `name: message`, one
alone when the other is empty or absent, `out` empty when both are, cut
to `cap` with `truncated` saying so; it answers false, with `out` empty
and the exception discarded, when an allocation failed. The runtime's
outcome, `print` and libdom's report all call it.

`JS_SetScriptAddressHandler(ctx, handler, opaque)` names scripts in the
page-visible `stack` (and a SyntaxError's `fileName`): when the engine
lays out a frame of a function from that realm, it asks the handler for
the script's name as compiled and prints the answer, or the compiled name
when it answers NULL or the name is not ASCII. The handler runs during a
throw: it must not enter the engine, and the engine copies its answer at
once. NULL removes it.

`JS_SetErrorDialect(ctx, dialect)` / `JS_GetErrorDialect(ctx)` keep a
per-realm dialect, `JS_ERROR_DIALECT_DEFAULT` (QuickJS's forms) or
`JS_ERROR_DIALECT_V8`. An unknown value is refused with a TypeError and
the dialect stays. A realm is born in the default. libdom's Chrome agent
sets V8's as the last of Chrome's members goes in and the default as the
first is taken away (CHROME_LIKE.md § 4).

Patch 0054 gives the `v8` dialect V8's `stack` and adds no export. Under
it an error's `stack` is laid out as V8 lays it out (`Name: message`, then
`    at name (address:line:column)`, `    at address:line:column` or
`    at name (<anonymous>)` a frame), the frames written when the error is
made and the first line at the first read of `stack`; it is a lazy data
property the engine keeps (`JS_PROP_AUTOINIT`), and every read, write,
descriptor query or delete sees an ordinary one. The realm's `Error` gains
`Error.captureStackTrace(target[, constructorOpt])` and
`Error.stackTraceLimit` (10; a number limits the frames laid out, and
anything else, or none, lays out no `stack`). A SyntaxError made under
`v8` has no `fileName`, `lineNumber` or `columnNumber`, and an error made
under `v8`
has `stack` before `message`; `Error`'s and `Error.prototype`'s own keys
take V8's order. Setting the default takes the two members away and puts
QuickJS's orders back, and a `captureStackTrace` a page kept refuses with
`TypeError: Illegal invocation` while the dialect is the default. Under
`v8` the block `JS_GetErrorFrames` reads holds the frames the limit takes
and on past them to the first frame of a script with debug data that is
no host implementation's (patch 0062), so a host still finds where the
error was made; under the default it holds
every frame. `os64_js_error_stack` lays it out in the classic text in
both dialects.
The runtime's console prints a `stack` that is a string alone under `v8`,
since it begins with the error's head (CHROME_LIKE.md § 5 CL.12).

Patch 0055 gives the `v8` dialect V8's words for the errors a page meets
most and adds no export: a read or write on null or undefined, a call of
what is no function and `new` of what is no constructor (the value written
as V8 writes one, with nothing run), a name not defined or read before its
initialization, `this` before `super()` and a primitive returned from a
derived constructor, a constant assigned, a read-only or getter-only
property written in strict code, iteration of what is not iterable, `in`
on a primitive, BigInt and Symbol conversions, a revoked proxy, lengths and
digit and radix ranges, JSON's errors with V8's position, line and column,
and a regular expression's refusals. A stack that runs out says `Maximum
call stack size exceeded`. The global `InternalError`
is taken away while the dialect is `v8`, if it is still the realm's own,
and given back, not enumerable, where the global has none when the default
returns. Under the default every message is QuickJS's (CHROME_LIKE.md § 5
CL.11).

A stack that runs out is a `RangeError` in both dialects (patch 0075), in
a call or a builtin, or in the parser, for `eval`, `Function`, a script, a
module and `JSON.parse`. Its stack is that of the frames running, so a
script the host compiles with no script running has no place in it. A
regular expression whose compile runs out of stack is the parse's
`RangeError` when it is a literal in the source, and a `SyntaxError` from
the `RegExp` constructor and `compile()`, as in V8.

A list spread into a call, or handed to `apply`, `Reflect.apply` or
`Reflect.construct`, holds at most 120,000 values (patch 0076). A longer one
is a `RangeError`, in V8's words for a stack that ran out under the `v8`
dialect. The list is a block of the runtime's heap, 16 bytes a value, and a
bound function whose own values and the call's come to more than 1,024 takes
one more, so both count against `memory_bytes`, and one the heap has no
room for is any refused allocation: the runtime has failed, whatever the
script caught.

The lists of the calls under way hold at most 480,000 values together, a
bound function's own values among them where they are joined on the heap. A
call past that is the `RangeError` of a stack that ran out, so a recursion
that hands a long list on ends there with the runtime sound.

### Well-known symbols of explicit resource management

Patch 0056 adds no export. `Symbol.dispose` and `Symbol.asyncDispose` are
well-known symbols in every context, non-writable, non-enumerable and
non-configurable, described as `Symbol.dispose` and `Symbol.asyncDispose`,
and not in the registry. Nothing of the proposal that names them comes with
them: no `using`, no `DisposableStack`, and no built-in has a
`[Symbol.dispose]` method (CHROME_LIKE.md § 5 CL.31).

### Explicit browser legacy caller helper

Patch 0057 exports `JS_GetLegacyFunctionCaller`, for a browser's
`Function.prototype.caller` accessor; a standalone context leaves QuickJS's
throwing `Function.prototype.caller` unchanged. For an ordinary non-strict
function of the calling context it answers the function that called the
function's innermost active frame, or null when it is not running. The
search passes over an eval's and a script's top level and ends at a native
frame, and a strict caller, a caller of another realm and a host caller are
answered as null. A function that links no frame of its own (one made
with `JS_NewCFunctionData` or `JS_NewCFunctionDataOwnRealm`, or a bound
function) is not on the stack the search walks, so the search passes it
and answers the function below it, as V8 passes over Blink's natives; a
host's ordinary C function (`JS_NewCFunction2` and its kin) links a
frame, which ends the search as an engine built-in's does. Every other
function kind is refused
with a TypeError, in V8's words under the `v8` dialect, as
`JS_GetLegacyFunctionArguments`'s refusals are (CHROME_LIKE.md § 5 CL.32). Nothing is allocated.

### Explicit browser RegExp legacy statics

Patch 0058 exports `JS_InstallLegacyRegExpStatics(ctx)`, which gives the
context's `RegExp` the legacy statics as V8 has them: `input` and `$_`,
`lastMatch` and `$&`, `lastParen` and `$+`, `leftContext` and `` $` ``,
`rightContext` and `$'`, then `$1` to `$9`, each an accessor pair, not
enumerable, ahead of `escape`. From the install on, each successful match
the context's own regular-expression built-ins make, for a subclass too and
whoever calls them, records the subject and its captures in the context
with nothing allocated; a failed match changes nothing. The getters answer for any
receiver, and only `input` and `$_` store what is assigned. A second
install changes nothing; a context that does not install them keeps no
match (CHROME_LIKE.md § 5 CL.33).

`JS_HoldRegExpLegacy(ctx, hold)` holds them for a match the host makes
for itself: while held, the context's matches record nothing. It returns
whether they were held before, which the host gives back once its match
is done, whatever the match did. libdom holds them around a control's
`pattern`.

### Explicit browser Date zone name

Patch 0059 exports `JS_SetDateZoneNamer(ctx, namer)`. Once set, the
context's local Date text (`toString`, `toTimeString` and `Date()` called
as a function) asks the namer, a C function, for the zone's name at the
instant, giving it the time value and the offset the text shows (minutes
east) and a buffer of the text's own; the name it writes follows the
offset in parentheses, as V8 writes it, and a namer that writes nothing
leaves the text at the offset. No script runs and nothing is allocated
for it beyond the text's string. `NULL` takes it away, and with none set
the text is QuickJS's. libjs's Intl install sets it to the namer of the
machine's zone (intl.c; CHROME_LIKE.md § 5 CL.14).

### Math.hypot as V8 computes it

Patch 0060 computes `Math.hypot` as V8 does, in every context and dialect,
so its last digit is V8's (CHROME_LIKE.md § 5 CL.13). It adds no export.

### A value's kind, and the builtins' own conversions

Patch 0066 exports what the console needs to run exactly what Chrome's
runs (CHROME_LIKE.md § 5 CL.37). `JS_GetValueKind` names a value's kind
(primitive, Proxy, Array, Error, function, RegExp, Date, a String, Number,
Boolean, Symbol or BigInt object, or another object) by its class, running nothing and
asking a Proxy nothing; `JS_GetWrappedPrimitive` gives a wrapper's
primitive without its `valueOf`. `JS_StringFunction`, `JS_ParseIntDecimal`,
`JS_ParseFloat` and `JS_ObjectProtoToString` are the engine's own
`String(x)`, `parseInt(x, 10)`, `parseFloat(x)` and intrinsic
`Object.prototype.toString`, so a page that replaces the globals changes
nothing they do; each runs what the builtin runs. `JS_IsUncatchableException`
says the pending exception is one no script can catch (the engine's
interrupt, or one a native marked with `JS_SetUncatchableException`).

### A join's cycle check

Patch 0067 gives each context the set of objects its joins are joining,
as V8 keeps it, in every context and dialect: `Array.prototype.join`,
`toLocaleString` and the typed arrays' two answer the empty string for a
receiver their own realm is joining already (CHROME_LIKE.md § 5 CL.41).
The two toLocaleStrings hand each element's `toLocaleString` the locales
and the options, two arguments whatever the caller passed, as ECMA-402
has them, so the Intl install leaves them in place and a realm with Intl
runs these same functions; under the v8 dialect an element whose
`toLocaleString` is no function throws in V8's words for a builtin's
callee (`number 5 is not a function`). It adds no export. A context is
freed with no join in progress, which `JS_FreeContext` asserts: the join's
function object holds its realm for the whole call.

### The engine's own count

Patch 0068 counts the bytes the engine's blocks hold as they are given
out and freed: a small block at its size class, a large one at the host's
usable size. It exports `JS_GetMallocUsed` (the count, which
`os64_js_heap_used` reads), `JS_WalkMallocSmallUsed` (the small blocks'
count beside a walk of the arenas, for tests) and
`JS_SetMallocUsedAtTeardown` (where `JS_FreeRuntime` reports what is still
counted once everything is freed). libjs's runtime asks for that report
on every runtime it makes; it is never an abort in a shipped program, and
a build with `OS64_JS_TEARDOWN_CHECK` (libjs's and the DOM host's suites)
stops with `jsport_fatal` on a nonzero remainder from a teardown that
leaked nothing of its own.

### Named "not a function"

Patch 0009 adds no export. When a call's method was fetched (`obj.m(...)`)
and found not callable, the call's TypeError reads `'m' is not a function`
instead of `not a function`. The context keeps one record: the name (a
duplicated atom), the frame, stack slot and value the method was pushed
as, and where the fetch's bytecode ends. A method call names it only when
it can prove it is that fetch's call: same frame, slot and value;
straight-line bytecode from the fetch to the call (no jump, call, return,
throw, handler, iteration, suspension or other method fetch between), so
the only way to the call is through the fetch; and the fetched value
never popped on the way (each op's pops and pushes followed, as
compute_stack_size does), sitting under exactly the call's arguments.
Anything else keeps the plain message: a call whose arguments call or
branch (`o.m(f())`), a bare call (`x()`), and every case Quinn found on
#239 (a skipped optional call, a failing or abandoned argument, a `with`
lookup, a private getter, an increment's fetch consumed before a `super`
or private call). The record is replaced by the next such fetch, dropped
at the call that reads it, and released at teardown.

### A compile that ran out of memory

Patch 0010 adds no export. What it changes: a parse whose bytecode emit
ran out of memory is an exception (`InternalError: out of memory`), never
a function. The parser writes bytecode through a buffer that, on a failed
allocation, stops growing and marks itself failed, a mark the parser never
reads; `js_create_function` checks it on entry, before anything is
transformed, and that is the one place every function definition becomes
a function (eval, `new Function`, modules, class bodies, and each child
definition through the same call). `tools/test_js_runtime_host.sh
--compile-failure` fails each allocation of such a compile in turn, on the
target core and on the instrumented engine.

### Allocations the parser ignored

Patch 0011a adds no export. What it changes: an out-of-memory during a
parse is an exception (`InternalError: out of memory`) through more paths
where the parser ignored a failed allocation and went on:

- a child definition whose constant-pool slot could not be added
  (`js_create_function` asserted on it, which ended the program);
- a closure variable `resolve_scope_var` could not add (its failure was
  used as an index, emitted as nothing, or taken by `resolve_variables`
  as the next position to read);
- an `arguments` or function-name binding `resolve_scope_var` could not
  add (an enclosing function's failure was captured as a wild argument
  slot, which crashed; the function's own was looked up as a global,
  which answered wrongly);
- a bytecode buffer that failed to grow, which `get_lvalue` reported as a
  SyntaxError about the script's assignment.

This is not yet every path: a parse that reaches `resolve_labels` with a
failed output buffer can still crash, a failed atom in the tokenizer's
lookahead still reads as a SyntaxError, a failed pseudo-variable add can
still compile to a wrong value, and `add_eval_variables` still ignores a
failed closure-variable add. DEBTS.md books them.

### A module compiled unresolved

Patch 0012 adds `JS_EVAL_FLAG_NO_RESOLVE` and two exports,
`JS_GetModuleRequestCount` and `JS_GetModuleRequest` (a new atom, or
`JS_ATOM_NULL` past the end): a compiled-only module is kept unresolved
and names its imports, where upstream resolved them through the loader as
it compiled (its own comment marked the spot, "Could add a flag to avoid
resolution if necessary"). The flag is refused (a TypeError) with any
other eval type and without `JS_EVAL_FLAG_COMPILE_ONLY`, since an
unresolved module is never run. `js_execute_sync_module`, which takes a
module body's rejected promise as the module's error, now makes that
promise handled and tells the tracker, as `perform_promise_then` does.
And a failed resolve leaves no module it marked resolved: every module
the attempt marked, including those a loader's nested compile resolved
inside it, is unresolved again. A later run that reaches one resolves it
afresh instead of linking through the NULL of an import never found or,
in a cycle (whose members point back at the module that failed), through
a module the failure unlisted or freed. § Modules is the wrapper built
on it.

### A module read that fails part way

Patch 0016 adds no export. A module read from bytecode is born holding two
references, the context's list's and the value the read returns, and
upstream's failure path dropped one: a read that failed part way (an
allocation refused) left a half-read module listed under its name, found
by the next import of it, and walked by the GC through entry counts read
before their arrays were allocated. The read now unlists and frees it,
zeroing first any count whose array it never got.

### Refused UTF-8 exports

Patch 0017 releases the reference `JS_ToCStringLen2` holds on its source
when allocation of the encoded copy fails. It still returns NULL and a
zero length with the engine exception pending. This includes a rope
linearized by `JS_ToString`; the temporary string belongs to the conversion
until it is returned or released. `tools/test_js_port_host.sh` refuses the
conversion of both a Latin-1 and a wide string and checks teardown ownership.

## Native call context facts

`JS_GetNativeCallContexts` is an additive raw-engine query for the innermost
active C-function/data invocation, including optimized native iterator dispatch.
It copies borrowed `incoming` and `defining` contexts without allocation,
reference changes or exception access.
No invocation (or a null runtime) returns false and clears a supplied output;
a null output returns false. Query on the owner thread and do not retain the
borrowed pair beyond the native invocation.

Generic C functions receive their defining context as their callback argument;
data functions receive the incoming context while retaining their defining
context, except that an own-realm data function (patch 0051) receives its
defining context and the pair still records the incoming one. Optimized `iterator_next` callbacks also receive the incoming context;
their direct dispatcher checks executable containment and records an opt-in
native execution scope before invoking the callback, without boxing its result.
The query preserves those conventions. Nested calls restore the
enclosing pair on normal or abrupt return. During JS reentry, that enclosing
pair still describes the native invocation, not the current JS realm. Other
class/provider callbacks do not establish a new pair.

These are dispatcher facts, not browser security authority, entry/incumbent
settings, job ownership or an interrupted-environment set. Raw host callers can
choose the incoming context. Production DOM/Yonder do not use the query; the
remaining browser attribution obligations are in
[the F.4b interface note](../../docs/design/pending/IFRAME_F4_SETTINGS.md).
Wrapper ABI 5 is unchanged; use matching rebuilt engine objects and headers.

### Opt-in host scopes and reporting callbacks

`os64_js_enable_host_settings(runtime, abi, out)` configures an idle runtime
before a task or realm evaluation. It refuses active/queued work, private setup,
late configuration and failed health. The opt-in is irreversible. Classic roots
(including file and cached bytecode), module roots and `os64_js_realm_call`
prepare checked ordinary entries under their existing guard and task budget.
No implicit incumbent is supplied, except that a module root's scope names
its own realm as the backup incumbent. The engine does a module root's
continuation work, such as an `await`'s reaction, after the root's script
frame has left, and libjs watches a pending evaluation inside that scope, so
the promise opt-in below finds an incumbent there: the realm whose settings
HTML's script-having context, the module's own, names, since a realm runs
only the modules it owns. Jobs do not inherit a completed root scope;
Promise callback capture/preparation requires the additional opt-in below.
Existing constructors and callers do not opt in implicitly.

`os64_js_enable_promise_settings` adds reaction/thenable incumbent capture and
prepared job invocation, with the same pre-execution configuration gate.
Each callable reaction retains its captured engine context and exact active
ScriptOrModule while pending and traces both edges during GC; enqueue transfers
retained copies to the job.
Delivery, discard and teardown release those holds. Job entry follows
**enqueue-time executable realm**, independently of capture, proxy creation
and settlement. The wrapper checks executable and incumbent eligibility.
A prepared job supplies its entry as the continuation backup; the handler call
pushes its own captured incumbent and restores the continuation backup before
capability resolve/reject. This makes returned-thenable assimilation possible
without leaking the previous handler's capture into it. Script-bearing frames
still take precedence. Raw unprepared capture refuses; trusted private setup
and neutral internal continuations keep their existing job policy.

`JS_PeekPromiseJobSettings` borrows the selected head's settings; it does not
extend lifetime. The wrapper installs a checked-query marker while the engine
prepares scopes, under the existing job guard and budget. Neither `JSJobInfo`
nor wrapper ABI 5 changes; engine headers and objects must be rebuilt together.
The callback pushes a synthetic activation for its captured ScriptOrModule
when present, then unwinds it before capability resolution. Dynamic-import
continuations prepare their module entry and backup for evaluation and Promise
chaining. Realm-less capability and finalization-job policies remain separate
contracts. This is not complete browser integration. See the
[Promise settings chapter](../../docs/design/pending/IFRAME_F4_PROMISE_SETTINGS.md).

`os64_js_enable_finalization_settings` extends the Promise opt-in to registry
cleanup. Construction retains a traced incumbent and exact script record;
queued cleanup checks registry activity, executable realm and incumbent before
execution. Entry follows the executable realm; exceptions report to the registry
realm. The existing bounded engine queue remains in use; browser task-source
scheduling is a separate integration gate. Ownership, bootstrap refusal and
validation are in the [finalization chapter](../../docs/design/pending/IFRAME_F4_FINALIZATION_SETTINGS.md).

`os64_js_enable_finalization_tasks` additionally separates cleanup from ordinary
microtasks. Hosts poll `os64_js_finalization_task_pending` and call
`os64_js_run_finalization_task` between ordinary tasks. Each dispatch visits one
cleanup and checkpoints its microtasks under one budget. Pending cleanup keeps
its registry alive and cells remain unregisterable until delivery. Microtask
outcomes retain their existing meaning; quiescence and recovery inspect both
queues. The DOM constructor composes this with Streams settings; the default
Yonder configuration stays unchanged. See the
[task contract and proof](../../docs/design/pending/IFRAME_F4_FINALIZATION_TASKS.md).

`os64_js_callback_call(report, entry, abi, record, this, argc, argv, out)` requires
an open task. `report` selects exception/script-host reporting; `entry` is the
binding's independently proven associated realm. The owned record supplies the
captured incumbent. These realms must be live published members of the runtime.
The call separately checks executable-target eligibility, holds the callback
through reentry and uses realm_call's exception reporting. It does not consume
the record or retain the argument array after return. Retirement can suppress a
call with REALM_RETIRED; contained environments refuse with REALM_FAILED.
There is no checkpoint or budget renewal. The enclosing
host owns activity, arguments, callback type conversion and security policy.

Raw `JS_GetCallbackRealm(ctx, value)` returns a borrowed associated context for
supported callable classes, or NULL without changing the exception. Defining
contexts supply ordinary/native functions; bound functions inherit their target
object's associated context; proxies retain their constructor context even when
revoked. No property lookup or trap occurs. This is distinct from executable
`JS_GetFunctionRealm`, and is not an arbitrary object's birth-realm API.


Raw `JS_GetObjectRealm(ctx, value)` uses that callable policy for functions;
for noncallable objects it matches immutable construction-context IDs against
live contexts. It returns NULL if that context has been collected, without
substituting a prototype's context or a reused context address. It borrows the
result and adds no context root, allocation, property access, trap or exception
mutation. This is a trusted same-runtime API; lifecycle admission and security
remain embedding responsibilities. Wrapper contexts already stay retained
through root destruction. Each engine object/context/runtime accounts for one
additional uint64_t in its allocation. The [listener settings chapter](../../docs/design/pending/IFRAME_F4_LISTENER_SETTINGS.md)
records the consumer and collection policy.

### Inline-handler provenance

Raw `JS_ClearFunctionScriptProvenance(function, source, length)` is a trusted
owner-thread operation for fresh, unexposed inline-handler bytecode closures.
It releases the closure's retained ScriptOrModule only when the saved
function text exactly matches the supplied source span. Other classes, missing
source and mismatches refuse without modifying the closure or pending
exception. It performs no allocation, lookup or executable-realm change.
An active invocation has its own record hold and is unaffected. The embedding
must supply a readable source span and keep the value alive; this is not a script-facing operation or a general parser.

HTML handler compilation uses the source check to prevent a concatenation
escape from selecting another function for provenance mutation. It then
captures the document's explicitly prepared incumbent. The operation does
not create records, change a suspended/active invocation's record, enter a task
or grant recovery authority. Patches 0032 and 0034 change engine identity;
engine objects and prepared headers must be rebuilt together. Wrapper ABI 5
and public wrapper layouts remain unchanged.


### Exact active ScriptOrModule

Patch 0034 stores an owned record on bytecode closures: the compiled root
bytecode for a classic script, or the exact module object. Nested closures and
dynamic functions inherit the active record; direct eval inherits its immediate
caller's record and indirect eval's root has none. Null-provenance execution
does not hide an older record. Code realm and record realm can differ.

`JS_GetActiveScriptOrModule` returns an owned opaque engine value or undefined.
Compare identity, retain/release it with the engine value APIs, and query its
borrowed realm with `JS_GetScriptOrModuleContext`; do not expose these internal
tags to script. The owner-thread query follows active records independently of
incumbent suppression. It is provenance, not admission or origin authority.
Activations retain their records through reentry and release after unwinding;
closures and pending reactions trace their record edges during GC. Queue
entries keep separate roots through delivery, discard and teardown. Retaining
a classic record keeps its root's compiled constants alive, including nested
bytecode; this is retained storage for F15 to account for, not reclamation.

`JS_GetScriptOrModuleName(ctx, 0)` names the active record, including restored
native Promise callbacks and stripped bytecode. Positive depths keep the
physical diagnostic stack walk. `import.meta` uses exact module identity, not
a filename lookup. Dynamic import captures the referrer before coercion and
keeps it through queued loading; source realm selects the module provider while
the resulting Promise belongs to the executing realm. With
`os64_js_enable_import_settings`, a null referrer uses the executing realm's
checked current settings and registered `os64_js_realm_set_import_base` provider.
The owned base string is captured after argument conversions and retained through
queueing; later document edits cannot change it. Providers run no author code,
and their opaque storage remains valid until detachment or runtime destruction.
Missing/ineligible settings or an invalid base refuses the import; legacy opt-ins
keep the null-referrer rejection. The DOM constructor and lifetime/failure proof
are in the [import-settings chapter](../../docs/design/pending/IFRAME_F4_IMPORT_SETTINGS.md).

Semantic source names survive stripping and serialization; named classic-script
reads rebind them to the embedding's supplied name. The bytecode version is 6, so
older layouts refuse. The engine identity is
`944d3d773802c9c4fdaa4f0c53f84eecae8eea75f58860a4618388295518b9b5`.
Wrapper ABI 5 and public wrapper layouts are unchanged. Rebuild consumers
against matching prepared headers and objects. The
[active-script chapter](../../docs/design/pending/IFRAME_F4_ACTIVE_SCRIPT.md)
records validation and remaining browser gates.


### Empty-handler Promise capabilities

`os64_js_enable_neutral_promise_settings` extends the import-settings opt-in
before execution. An empty-handler reaction has no job entry or backup
incumbent. Executing capability code can supply checked current settings and a
script-bearing incumbent; a native-only capability cannot invent an incumbent
for callback capture. Nested explicit callback scopes restore the neutral scope
on success or throw. Generic raw jobs remain unprepared, and legacy constructors
do not opt in.

`JS_PeekJobCallbackSettings` (also `JS_PeekPromiseJobSettings`) returns true for
these opted-in reactions with null entry/incumbent/report outputs. True admits
checked queries under the existing job guard; it does not promise those roles
exist. Actual current/incumbent queries retain lifecycle checks. The raw engine
scope borrows execution contexts, adds no roots, and restores enclosing settings.
It shares existing cancellation and job caps and does not authorize child-local
recovery. Custom-capability throws retain queue-context diagnostic reporting,
not a new HTML reporting-global claim. The unresolved HTML case and DOM
integration proof are in the [neutral Promise chapter](../../docs/design/pending/IFRAME_F4_NEUTRAL_PROMISE_SETTINGS.md).

The explicit `os64_js_enable_browser_jobs` composition keeps prepared neutral
job exceptions in host outcomes without selecting a realm exception hook when
entry/reporting settings are absent. Diagnostic context does not supply a
reporting global. Other opt-ins keep their policy; generic raw jobs and registry
tasks keep their destinations. Split `os64_js_finalization_task_begin` lets a
host settle its reporting obligations before `os64_js_task_end`, under the
original cleanup budget. See the [browser job chapter](../../docs/design/pending/IFRAME_F4_BROWSER_JOBS.md)
for task selection and the unresolved HTML reporting case.
