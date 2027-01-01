# QuickJS source review

The manifest pins the official 2026-06-04 archive and hashes each retained file.
The five core translation units and their required tables/headers are imported;
quickjs-libc.c, qjs/qjsc, host modules, examples, and upstream test runners are
excluded. Original LICENSE and VERSION are retained. Patch 0001 omits Atomics
without disabling stack checks. Patch 0002 selects os64 allocation/date hooks
and engine API visibility for target builds; patch 0003 adds a private ties-even
diagnostic conversion request without changing JavaScript dtoa rounding. Patch
0004 fixes four allocation-failure paths: unlink a raw context before freeing
it after prototype-table refusal; validate the global uninitialized-variable
object; release a lazy global value if its variable-reference allocation fails;
and avoid freeing Proxy's constructor again after its consuming installation
fails. The first two fail through the actual cross-built engine. The sanitized
constructor sweep also reaches the individual lazy-global and Proxy failures.
Upstream originals remain unchanged; the manifest records the patch and digest.

Patch 0005 retains the error object while assembling its backtrace. Allocating
the backtrace can replace `current_exception`; without an owned reference,
that replacement frees the object still used by the backtrace builder. The
patch also frees the temporary buffer on the builder's early failure paths.
V1's persistent host-allocation refusal during thrown-object conversion
reproduces the crash before this patch and returns HOST_FAILURE after it.
The acceptance suite runs that case against the actual target core and an
ASan-instrumented engine. Source hashes cover the additional patch.

Patch 0010 refuses to make a function from a definition whose bytecode
emit failed. Upstream checks the buffer's failure mark only on the output
of `resolve_variables` and `resolve_labels`, never on the parser's own
bytecode that they read, so a parse whose emit ran out of memory was
transformed as if whole and read one instruction as another (a garbage
atom; an ASan SEGV in yonder's allocation sweeps). The check sits at
`js_create_function`'s entry, which every definition passes through.

Patch 0011a throws out of memory where upstream ignored a failed
allocation and went on: a child definition with no constant-pool slot
(upstream asserted), a closure-variable add in `resolve_scope_var` (upstream
used the -1 as an index, emitted nothing, or let `resolve_variables` read
it as a position), an `arguments` or function-name add there (upstream
captured an enclosing function's -1 as a wild argument slot, and looked
the function's own up as a global), and `get_lvalue` reading a failed bytecode buffer as a
SyntaxError. Upstream still lacks checks on the parser's other allocation
failures (DEBTS.md lists them).

Patch 0012 lets a module compile without resolving its imports
(`JS_EVAL_FLAG_NO_RESOLVE`, with `JS_EVAL_FLAG_COMPILE_ONLY` only) and
names what it imports (`JS_GetModuleRequestCount`, `JS_GetModuleRequest`),
because upstream resolves through a loader that must answer at once, as it
compiles, and a browser has not fetched the imports yet; upstream's own
comment at the spot reads "Could add a flag to avoid resolution if
necessary". It also makes handled, telling the tracker, the promise of a
module body that `js_execute_sync_module` takes as the module's error:
upstream left it rejected with no handler, so a host heard one module
error twice. And `js_resolve_module`, which marks a module resolved before
it resolves its imports, leaves none of them marked when one fails: the
outermost attempt (a loader's compile nests one inside it) stamps each
module it marks and unmarks every stamped one on failure. Upstream
discards a failed module whole, but a browser's module map keeps its
modules across a failed run, and a later graph sharing one linked it
through the NULL of the import never found (a SEGV in
`js_create_module_function`, which WPT's module directory reached), or,
in a cycle whose members resolved back to the failing module, through
that module after the failure freed it (a use-after-free; both are
runtime-suite cases).
CONTRACT.md § Modules is the wrapper built on it.

Patch 0013 gives back, in `JS_SetPrototypeInternal`, the reference it
takes on the new prototype before making the object's shape its own:
when `js_shape_prepare_update` is refused for memory, upstream returned
-1 still holding it, so the prototype was never freed and the runtime's
teardown found it on its object list. libdom's installer allocation
sweep reached it the first time libdom reparented a prototype it had
made (0f's P1b, EventTarget.prototype beneath Node.prototype).

Patch 0014 confines the `v` flag's ClassSetCharacter rules to where
ES2024 puts them: a character class's atoms and a class string's
(`\q{...}`). `get_class_atom` parses the atoms outside a class too, and
upstream applied both rules there, so a `v` RegExp of `a/b` or `a-b`
threw "invalid character in class", and one of `a::b` or `a@@b` "invalid
class set operation" (a `.` outside a class is the term parser's, and
never reached it). HTML compiles every input's
`pattern` with `v` (§ 4.10.5.3.6), and libdom's constraint validation
(0f's P4) found it: `http://www.example.com` would not compile, and a
pattern that does not compile is no constraint. A class string's atoms
are now asked as class atoms, which is what keeps the rules there, and
lets `\-` be escaped in one, as a class allows.

Patch 0015 adds `JS_ReadObjectNamed`, `JS_ReadObject` with a filename:
every function the read makes takes it as its debug name in place of the
one it was written with. A browser that keeps a classic script's
bytecode (BYTECODE_CACHE.md) runs it under a name of the page's, the
script's place there (`os64-script:<n>`), which libdom reads back off a
thrown error to know whose error it is and whether it is muted, and one
bundle is the third script of one page and the seventh of another. The
name is in every function's debug information, so the read has to give
it; nothing else in a classic script's bytecode depends on its name. A
module's own name, its identity for resolution, is not touched.
`JS_ReadObject` reads with none, as it always has.

Not patched, and worked round instead: `JS_WriteObject2` returns its
buffer without asking whether a growth of it failed (`dbuf.error`), and
the writer's callers of `bc_put_atom` ignore a failed atom index, so under
memory pressure it answers with a payload that reads back as a broken
function (yonder's bytecode round trip ran one into a NULL closure
reference). libjs judges a write by its allocator instead: any refusal
during it, and the payload is thrown away (CONTRACT.md § Source and job
turns, `run_bytecode`).

Selected upstream test sources are retained separately in
`tools/js_acceptance/upstream`, with archive/file hashes and the original
licence. Their assertions remain unchanged; separate drivers report individual
pass/fail results and explicit unsupported host-capability skips. This selection
does not retain or run upstream's command-line test runners.

The engine baseline applies patch 0001 to a disposable copy, checks hashes,
builds the five units, and exercises language execution,
Promise draining, absence of Atomics/std/os, and recursion failure. Review
follow-up probes cover continued execution and queued work after script/job
exceptions, unhandled rejection followed by a handler, and repeated class-ID
requests through one engine slot. The profile guard uses the Python dependency
already required by source verification; it has no ripgrep dependency.

R1 adds private target headers, allocation accounting, clock/date conversion,
diagnostic formatting, hidden compiler memory veneers, the freestanding core
build, and target symbol/header/link audits. The adapter fixtures execute both
a sanitized host build and the cross-built core on the host, using host maths
and controlled heap/syscall inputs. The original engine-only host baseline
remains separate.

R2 adds wrapper capability, lifetime, failure and job-budget tests using the
actual target core and M1 maths, plus a sanitized engine build. The wrapper
removes shared-buffer exposure before context publication. Exact guest and host
evidence is recorded in VALIDATION.md. This is not an audit of current upstream
fixes, numerical conformance or complete interrupt coverage. The
initial research's dependency list is in docs/design/pending/JAVASCRIPT.md.
Repeat symbol and required-behaviour audits on R1's actual target objects.

QuickJS inline helpers in the public header have unused context parameters.
The binding syntax check treats that upstream include directory as a system
include, keeping strict warnings on the os64 example without patching those
helpers. Target publication must preserve this scoped upstream-header policy.

Publishing quickjs.h exposes its inline value layout. R0's reviewed ABI check
is enforced before publishing a wrapper-owned engine context. Native bindings remain
trusted code and retain reference-count, GC marking, finalizer, class-ID, and
re-entry obligations. The host probe is not a test of these wrapper contracts.

### UTF-8 export refusal (patch 0017)

`JS_ToCStringLen2` duplicates or produces a source string before allocating
its encoded copy. Its refusal label returned without releasing that reference.
The combined DOM quota fixture exposed a retained 5 MiB wide string; a smaller
C API regression reproduces the same ownership error for Latin-1 and wide
strings. Patch 0017 releases the reference on that label, preserving the
pending exception and NULL/zero-length result. The adapter suite checks both
target and sanitized engines with leak detection enabled.


Patch 0038 checks the length-property insertion in `JS_NewObjectFromShape`.
Shape cloning/growth can refuse an allocation; the upstream "cannot fail"
comment was false. On refusal the object has not joined the GC list, so the
patch frees its current shape, property storage and object directly. The DOM
synchronous callback allocation sweep reproduces the null dereference with
that opt-in disabled as well as enabled, and retains both paths as regression
coverage. The engine identity changes without a public ABI or bytecode layout
change.


Patch 0039 adds explicit native preparation of a trusted implementation script
and its nested bytecode before closure publication. A bounded validation pass
checks exclusive references and realm identity before a nonallocating commit
pass marks the tree. Marked closures carry no author ScriptOrModule; execution
realm, budgets and lifecycle checks retain their existing behavior. The flag is
not serialized and dynamically compiled code does not inherit it. The shared
host/guest `host_implementation.h` fixture covers reentry, resumptions, cache
readmission and atomic refusal. Browser consumers require their own opt-in.

Patch 0040 adds explicit neutral settings admission for trusted native queue
entries. It reuses queue holds, execution/discard paths and the existing neutral
scope save/restore; raw jobs retain their prior behavior. Streams uses it behind
its callback-settings opt-in. The proof and ordinary Promise retirement boundary
are recorded in `docs/design/pending/IFRAME_F4_STREAM_CONTINUATIONS.md`.

Patch 0041 admits explicitly private Promise capabilities and intrinsic-then
adoption without changing ordinary Promise ownership. Native resolving functions
keep actual realm/trace holds while their jobs use neutral settings. Single
observable then lookup, late species construction, custom capabilities, groups,
budgets and failed-code entry guards remain. Bit-packed shared resolver state
preserves its size; the additional queue argument is charged only to private
adoption. See `docs/design/pending/IFRAME_F4_HOST_PROMISE_LIFETIME.md` for the
embedding policy and evidence; this is not blanket native-function neutrality.

Patch 0045 lets a profiler's ledger observe the engine (the JS speed
measurement; `os64_js_ledger_*` in `js_engine.h`). `JS_SetLedgerHooks` installs
an optional owner-thread hook pair for each of: a C-function-with-data
invocation (given the function and magic it was made with), a call into
script from C through `JS_Call`, `JS_CallConstructor(2)` or `JS_EvalFunction`,
and a cycle collection. Pairs nest and always close in order, also when the
bracketed work throws; a hook must not enter the engine. Unobserved, each site
costs one pointer test. `JS_CallConstructor` now calls `JS_CallConstructor2`
with the function as `new_target`, which its body always was, so the
constructor has one observed door. The runtime removes the hooks before it
frees the engine, whose last collection would otherwise call them. Covered by
the runtime host suite's ledger case.

Patch 0046 reports the bytecode function at a depth of the stack (identity,
name, defining file, line and column) without allocation, exception or
refcount change, so the profile can sample it from the interrupt handler; a
native frame reports `[native]`. `JS_AtomGetStrRT` answers an ASCII atom with
its own bytes and writes the caller's buffer only otherwise, so the query
copies whatever it returns. Covered by the runtime host suite's ledger case
(the sampled function's name, file and line).

Patch 0047 counts every cycle collection: runs, those the allocation
threshold asked for (`js_trigger_gc`; the rest come through `JS_RunGC`), the GC
objects the runs walked (one addition per object in `gc_decref`'s pass), the
objects, function bytecodes, async functions and modules they freed from
cycles, the heap's malloc bytes before and after each run, summed,
the most one run walked, and the threshold the next allocation-asked run waits
for. With a clock set (`JS_SetCollectorClock`) each run is timed by two reads
of it, summed with the longest. `JS_GetCollectorCounts` reads them at any
moment, so what a page's collector costs is known without the ledger's
per-call brackets. The runtime sets its ledger clock (the TSC) when it makes
the engine. Covered by the runtime host suite's collector case.

Patch 0048 holds the collector's next threshold below the memory limit.
Upstream sets it to half again the heap a run left, so with the live part
past two thirds of the limit the next run waits for a heap the limit
refuses, and a page making garbage there fails with the collector never
asked. The threshold is now set after every run (`gc_schedule`, also after
a `JS_RunGC` from the host, unless the host turned automatic runs off with
a threshold of -1, which stays): half again what the run left, then
lowered to the limit less a sixteenth (the margin); where that lowered it,
raised to a sixty-fourth of the limit above what the run left, so a heap
whose live part is inside the margin is walked again only after that much
growth; then lowered to the limit less a 256th, so the last stretch still
has a run, which can leave it below the heap. A run the limit scheduled
also waits until the heap has grown by that 256th from its least since the
last run (`js_trigger_gc`): a heap that is all live reaches the limit in at
most eight runs once inside the margin, not a run at every object made,
and a heap that shrank and filled again with garbage is still collected.
The engine collects only where it always has, at an object's creation: a
collection inside any other allocation could mark an object halfway
through a change. A refusal ends the runtime (libjs makes any allocator
refusal sticky, so the page's scripts stop): the collector's job is that
none comes while there is garbage a run at an object's creation could have
freed. One allocation of another kind larger than the room left can still
be refused with the collector unasked (DEBTS.md). The counts gain the runs whose threshold the limit lowered and
the limit itself; libjs's allocator counts each refusal. The public
collector struct grew, so the ABI identifier is os64-js/6. Covered by the
runtime host suite's limit case and `tools/test_collector_limit_mutants.py`.

Patch 0049 makes upstream's own array-index test public as
`JS_AtomGetArrayIndex`: an integer atom is an index, and a string atom is
one when its characters are a canonical number below 2^32 - 1; the atom's
own string is read in place, so the answer makes no string and allocates
nothing. libdom's window proxy asks it to tell an index key, which names a
child window, from a name it can forward to the window's own global. It
adds a function and changes no structure, so the ABI identifier stays.
Covered by the DOM host suite's window proxy cases, which read and write
index keys and names on both sides of 2^31 through the forward.

Patch 0050 lets an owned job carry a host payload inside its queue entry
(`JS_EnqueueJobPayload`, `JSJobPayloadClass`): the entry is allocated with
room after it for the class and the payload's bytes, its body is the
engine's own `js_payload_job`, which calls the class's `run` and then its
`finalize`. An entry that never runs is finalized where it ends:
`js_discard_job` (a host's discard, libjs's teardown included) and
`js_execute_job`'s failed-code branch, which refuses the body, each compare
the entry's body against `js_payload_job` and call `finalize`. So a host's
scheduled callback is one allocation, the entry, where it was the entry, a
holder object for the capture and the holder's record. The payload's
references are held from outside the object graph, as a job's arguments
are, so the collector's cycle walk never lowers them and nothing marks a
payload. An ordinary job is untouched: `JSJobEntry` and `JSJobInfo` keep
their size, the peeks and the executed path ask nothing new, and the entry
helper that both enqueue forms share is `force_inline`, so an ordinary
enqueue's zero `extra` folds away and no helper symbol is left in the
object. The peeks do not tell a payload job apart: a callback reached
inside any job is a borrowed callback, watched by the call the drain runs
in (CONTRACT.md § Fast queries), so no host needs to know. Every public
structure keeps the layout it had before patch 0050, and the identifier
went to os64-js/8 all the same, because an identifier is never reused
(os64-js/7 named the `JSJobInfo` that told payload jobs apart). Covered by
the runtime host suite's job-payload cases (a payload runs and is finalized once;
teardown, failed code and a retired realm each finalize a queued one once,
its body never run) and the DOM host suite's scheduled-settings cases
(teardown with a payload job queued, and each enqueue allocation refused).

Patch 0052 widens 0008's census to a host's own objects. A host marks an
object with `JS_SetMemberMissHeard`, a bit in the second flags byte of
`JSObject`, which had five spare, so the object keeps its size; the one
place objects are made, `JS_NewObjectFromShape`, clears it.
`js_hear_global_miss`, reached from 0008's two ends of a lookup behind its
test of `global_miss`, now also hands a marked object's miss to the
handler `JS_SetMemberMissHandler` installed, with the object, when the
object is the lookup's receiver; an unmarked object, no member handler, or
a lookup forwarded to it for another receiver returns at the first
comparison, as a non-global object always did. The function gains the
receiver for that, so 0008's two calls pass it: `JS_GetPropertyInternal`'s
`this_obj`, and at the inline read's end the object itself, which is the
receiver there. A chain with an exotic object leaves the inline read for
the slow path at that object, with the object the read began on as its
receiver. When the exotic object is a prototype, a miss from there is a
forward's and is not heard, where the same name read with a computed key
starts at the object and is heard. `JSContext` gains the handler and its
opaque pointer. No public structure changes, so the ABI identifier stays. Covered
by the DOM host suite's member-miss cases and pinned by
`tools/test_js_prepare.py`.

Patch 0053 changes how `build_backtrace` gathers a stack. It counts the
frames first, takes one block for them (`JSErrorCapture`: each frame's
kind, its script's compiled-name atom, its function's name string, line
and column), claims the text buffer once, and then lays out `stack` as
it walks, so a stack costs three allocations (the block, the buffer, the
string) where the buffer used to be regrown frame by frame. The block
hangs on the Error's `u.opaque`, which `JS_CLASS_ERROR` never used, and a
new finalizer for the class frees it; a second layout for the same Error
replaces it, and a value of another class gets no block. `stack` itself
is laid out as before but for two things: a script is named by the
address the frame's own realm's handler (`JS_SetScriptAddressHandler`)
gives for its compiled name, asked only of a plain ASCII name, which
`JS_AtomGetStrRT` answers with the atom's own text; and a function the
host prepared as its own implementation (`JS_PrepareHostImplementation`)
is laid out as a native frame. With no handler and no host implementation
the text is byte for byte what it was. `get_prop_string` sits on top of a
new `get_prop_string_value`, which borrows the value instead of copying
its text and answers a rope (the string a page makes by joining a piece
longer than 512 units) as the string it is, where upstream passed one over
as no string: a function whose name is a rope is named in its frame and in
"is not a constructor". A rope is never read as a `JSString`, whose layout
it does not share: `dbuf_put_jsstring` writes either kind from its pieces,
with nothing allocated. `JSContext` gains the dialect byte and the
handler with its opaque pointer. The public structures add
`JSErrorFrame` and two enums and change none, so the ABI identifier
stays. Covered by the runtime host suite's error-stack cases and the DOM
host suite's report and Chrome cases, and pinned by
`tools/test_js_prepare.py`.

Patch 0054 lays out `stack` in V8's form under the `v8` dialect and
leaves the default's text alone. `build_backtrace` becomes a wrapper of
`build_backtrace_until`, which also serves `captureStackTrace`'s
`constructorOpt`, reads the realm's limit under `v8` and writes each frame
with `js_backtrace_put_v8` instead of QuickJS's form; the frames' text becomes the opaque of a new
autoinit kind, `JS_AUTOINIT_ID_ERROR_STACK`, whose function writes the
first line (`js_error_header_part` reads `name` and `message` as data
properties only, a string or a primitive `JS_ToString` writes without
running anything, and `js_error_header_put` writes the line, a rope
whole) at the first read, and whose free frees
the text. The text that waits for the first read is in an escaped form
(`JS_TEXT_ESCAPED`) in which the byte `C0` is an escape: `C0 80` a NUL,
as `dbuf_put_jsstring` writes one in the line and a frame's function
name, and `C0 81` a `C0`, as `dbuf_put_host_text` writes one in a host's
script address (the engine's own UTF-8 never holds a `C0`). The first
read reads every escape back in place before `JS_NewStringLen` makes
the string from its length, so the text is read back as exactly what
was written. The C strings an error's words and the default's frames
are made of (`JS_TEXT_CSTRING`) end at a NUL, as `%s` does, and take the
host's address as given. `js_autoinit_free` gains that free. Under `v8` an Error that
already holds a capture is not laid out again where it is thrown
(`is_backtrace_needed`). `js_error_stack_first` adds `stack`, holding
no frames, to an Error the engine makes under `v8` before its `message`,
so Errors made the same way share a shape; `is_backtrace_needed` reads
that property as no stack yet, and `js_error_stack_define` fills it where
it stands. `build_backtrace_until` takes under `v8` the frames the limit
takes and on to the first with debug data, claims the text's buffer for
those, and shrinks it to what was written before the property keeps it.
`js_object_order_props` moves an object's own shape entries into a given
order and rebuilds the hash chains; an error whose `stack` came after
its `message` and the dialect's members use it for V8's orders. `ctx->error_ctor`
remembers the realm's `Error`, whose own `stackTraceLimit` is read as a
data property with nothing run (`js_stack_trace_limit`).
`js_error_dialect_members` adds or takes away `captureStackTrace` and
`stackTraceLimit` as `JS_SetErrorDialect` changes the dialect, and
`js_error_capture_stack_trace` is V8's `ErrorCaptureStackTrace`, which
refuses a proxy as V8 refuses anything not a `JSObject`, then an object
that is not extensible, then an own `stack` that is not configurable,
before it captures and whatever the limit and `constructorOpt`; the
capture's `JS_BACKTRACE_FLAG_CAPTURE` makes any other refused define
throw. New atoms:
`stackTraceLimit`, `captureStackTrace`, and `isError`, which the orders
name. No public structure
changes, so the ABI identifier stays. Covered by the runtime host suite's
dialect cases and the DOM host suite's Chrome cases, and pinned by
`tools/test_js_prepare.py`.

Patch 0055 words errors in V8's words under the `v8` dialect. The
templates are `JS_V8_*` macros beside QuickJS's own strings, and each
throwing site tests `js_v8` and chooses, so the default's text is the
upstream text. New helpers write a value or a key as V8 does with nothing
run (`js_v8_value_text`, `js_v8_atom_text`, over `js_data_lookup`, which
reads data properties only; a string that is a rope is written from its
pieces, as the same text flat is), name a read-only write's receiver
(`JS_ThrowTypeErrorReadOnlyOf`), and refuse a BigInt mixed with another
type once both are numeric and before either is converted to a double
(`js_v8_bigint_mix`). `call_setter` gains
the key, to name it when there is no setter. JSON's parser counts V8's
position, line and column in UTF-16 units (`js_json_v8_place`) and names an
unexpected token as V8 does (`js_json_v8_unexpected`), reading a word
that begins `true`, `false` or `null` as that literal alone
(`js_json_v8_literal_len`), as V8's `ScanLiteral` does; a regular
expression's refusal is translated where libregexp's reason and V8's name
one fault (`js_v8_regexp_reason`). `JS_ThrowStackOverflow` has V8's words
under `v8` (patch 0075 has its kind), and `js_internal_error_global` takes
away or gives back the global `InternalError` as `JS_SetErrorDialect` changes the
dialect. No public structure changes, so the ABI identifier stays. Covered
by the runtime host suite's wording cases and the DOM host suite's Chrome
cases, and pinned by `tools/test_js_prepare.py`.

Patch 0056 adds the atoms `Symbol.dispose` and `Symbol.asyncDispose` among
the well-known symbols and defines them on `Symbol` beside the others. No
public structure changes, so the ABI identifier stays. Covered by the
runtime host suite and pinned by `tools/test_js_prepare.py`.

Patch 0057 exports `JS_GetLegacyFunctionCaller`, which walks the current
stack as `JS_GetLegacyFunctionArguments` does to the function's innermost
frame and then outward to the caller, passing over an eval's and a script's
top level (frames whose function is the engine's `_eval_`), answering null
at a frame whose function is no bytecode function
(`js_class_has_bytecode`), and censoring a strict or foreign-realm caller
to null. A `JS_NewCFunctionData` function and a bound function link no
frame (`js_c_function_data_call`, `js_call_bound_function`), so the walk
never meets one and passes it, as V8 passes over Blink's natives.
`js_legacy_refuse` gives both helpers their refusals, V8's poison-pill
message under the `v8` dialect. No public structure changes, so the ABI
identifier stays. Covered by the
runtime host suite's caller cases and the DOM host suite's classic cases,
and pinned by `tools/test_js_prepare.py`.

Patch 0058 adds `JSRegExpLegacy` to the context: the last match's subject,
`RegExp.input`, and ten capture pairs and the last group's as offsets,
marked and freed with the context. `js_regexp_legacy_record` fills it
where `js_regexp_exec` and `js_regexp_replace` find a match, and returns at
once until
`JS_InstallLegacyRegExpStatics` enables it, and while `JS_HoldRegExpLegacy`
holds it for a match the host makes for itself; `js_regexp_legacy_get` and
`js_regexp_legacy_set` are the accessors that install defines, a substring
cut when it is read. `js_is_standard_regexp`, which lets
`Symbol.replace` take `js_regexp_replace`'s fast path, also asks that the
regular expression's `exec` be the calling realm's own, since the fast
path records in that realm and V8 records in the realm of the `exec`
that ran. No public structure changes, so the ABI identifier
stays. Covered by the runtime host suite's statics cases and the DOM host
suite's classic cases, and pinned by `tools/test_js_prepare.py`.

Patch 0059 adds `date_zone_namer`, a C function pointer, to the context,
and grows `get_date_string`'s buffer from 64 bytes to 160 so the local text
with an offset can take the name the namer writes into it, in parentheses.
`JS_SetDateZoneNamer` sets it. No public structure changes, so the ABI
identifier stays. Covered by the runtime host suite's Intl zone cases and
pinned by `tools/test_js_prepare.py`.

Patch 0060 replaces `js_math_hypot` with V8's `MathHypot`: the arguments
converted into a stack array of eight, or an allocated one above that, then
the fast path for up to three and Kahan's summation for more. No public
structure changes, so the ABI identifier stays. Covered by the runtime host
suite's hypot cases and pinned by `tools/test_js_prepare.py`.

Patch 0061 adds a second branch at the interpreter's `exception:` label:
where `is_backtrace_needed` says no and the thrown value is an Error whose
`u.opaque` holds no capture (`is_capture_needed`), `build_backtrace` runs
with the new `JS_BACKTRACE_FLAG_FRAMES_ONLY`, which fills 0053's block and
skips the text, the `stack` definition and the key order; its one
allocation is `js_malloc_rt`, so a refusal throws nothing and the error
being thrown stays the pending exception. It takes as many frames as the
dialect in force takes (0054's limit under `v8`). Such an Error is one a
host made with a `stack` of its own (libdom's structured clone reader):
before, it held no frames wherever it was thrown, and a host that reads
the frames, not the text, had no place for it. An Error that already holds frames
costs one more load at each frame the exception passes. No public
structure changes, so the ABI identifier stays. Covered by the runtime
host suite's frameless cases and the DOM host suite's clone report cases,
and pinned by `tools/test_js_prepare.py`.

Patch 0062 gives a captured frame of a host implementation's function
(`is_host_implementation`, which `JS_PrepareHostImplementation` sets) the
kind `JS_ERROR_FRAME_HOST`, appended to 0053's enum so the other kinds keep
their values; its file, line and column are taken as a script frame's.
The laid-out `stack` already writes such a frame as a native one, and a
host finding where a page's error was made passes over it, so an error
the browser's own implementation throws is placed at the page's call, as
Chrome places it. Under `v8`, 0054's walk past `Error.stackTraceLimit`
stops at the first frame with debug data that is not a host
implementation's, so a limit that ends inside the implementation still
takes the page's frame. One enum value is added and no structure
changes, so the ABI identifier stays. Covered by the runtime host suite's
host frame cases and the DOM host suite's own-code report cases, and
pinned by `tools/test_js_prepare.py`.

Patch 0063 adds to 0008's and 0052's census of a script's lookups a
census of its questions and one of its listings, and leaves 0008's and
0052's handlers, and `js_hear_global_miss`, hearing lookups alone. Each
place is behind 0008's test of `global_miss`.
A QUESTION is heard once its answer is in hand, by `js_hear_question`:
`js_operator_in` and `js_reflect_has` when `JS_HasProperty` answered 0, and
`hasOwnProperty`, `Object.hasOwn`, `getOwnPropertyDescriptor` (both of its
callers, by magic) and `propertyIsEnumerable` when
`JS_GetOwnPropertyInternal` answered 0. `JS_HasProperty` itself is left
alone, because global-variable resolution, `with` and the proxy's `has`
forward call it too, and a page making a global would be heard as a miss.
`js_census_object` takes the object asked to the object heard: the
context's `global_this` (0043) is the global object; otherwise the global
object or a marked object itself, or none. `js_census_asked_here` takes
the asker to be the nearest bytecode frame on `rt->current_stack_frame`,
past any builtin's frame, and hears only when that frame's realm is the
context: a builtin runs in its own function's realm, so a frame's script
calling its parent's `hasOwnProperty` on the parent would otherwise be
heard in the parent's record (patch 0064 drops that comparison, below). It does not pass over a host
implementation's frame, whose realm is the context's, and with no bytecode
frame on the stack it answers no, for a host's own call and for a builtin
run as a promise reaction or a timer's callback alike. `js_census_chain_lacks` then
walks the chain by `JS_GetPrototype`, refusing at the first
`JS_CLASS_PROXY` before any object is asked for the name, and for an
own-property question asks each prototype `JS_GetOwnPropertyInternal`
without a descriptor; on a host's exotic object those are the host's
hooks, and an exception they raise is taken and freed, with nothing
heard. The name, made in a stack buffer as `js_hear_global_miss` makes
it, goes through `JS_ENGINE_CALLBACK_VOID` to the ask handler of the object
heard, `global_ask` for the global object and `member_ask`, with the
object, for a marked one, and to nothing when that handler is NULL. A
LISTING is heard by `js_hear_listing` after the names are in
hand: `JS_GetOwnPropertyNames2` (keys, values, entries,
getOwnPropertyNames, Reflect.ownKeys, and JSON.stringify's keys through
`js_object_keys`) when its flags ask for string names, so
`getOwnPropertySymbols` is not one; `getOwnPropertyDescriptors`;
`build_for_in_iterator`, for the object it starts at, on the path its
two branches share, since a fast array (`Array.prototype` is one) is
walked by its count and never asked for names, so there the count is
what is in hand; and
`JS_CopyDataProperties` (spread, rest, `Object.assign`).
`JS_GetOwnPropertyNamesInternal`, which a host's `JS_GetOwnPropertyNames`
reaches, is left alone; a host's `JS_JSONStringify` reaches
`js_object_keys` and is heard under a page's script. `JSContext` gains the
two ask handlers and the list handler, each with its opaque pointer,
`JS_SetGlobalAskHandler`, `JS_SetMemberAskHandler` and
`JS_SetMemberListHandler` are new, and no public structure
changes, so the ABI identifier stays. Covered by the DOM host suite's
member-miss and frames-door cases, and pinned by
`tools/test_js_prepare.py`.

Patch 0064 hears a window's objects in the window that made them.
`js_census_realm` finds the context whose `creation_id` is the object's
`creation_context_id` (0031): the context the act runs in on a field
compare, otherwise a walk of `rt->context_list`, NULL when none matches.
The member
branches of `js_hear_global_miss`, `js_hear_question` and
`js_hear_listing` call that context's handler with its opaque, and only
when its `global_miss` and the handler are set. A question's and a
listing's member branch then fall back (`js_census_hearer`) to the asking
script's context when it has the handler: a window proxy keeps its
maker's `creation_context_id` for life, so a maker that never had the
census would otherwise silence every later window the proxy names. The
host is then handed an object another context made, a proxy or any other
marked object; libdom answers a proxy for the window it names and looks
every other object up in its own realm's table. The miss branch takes no
fallback. The global branches keep
the context the act runs in, whose global object is the only one a lookup
or question reaches. 0063's asker test becomes `js_census_script_realm`,
which answers the realm of the nearest bytecode frame, whatever it is, or
NULL for none, since a window's objects are now heard by their own window
whoever asks; and the asker's census must be on as well, because a builtin
runs in its own realm, so a frame's script calling a parent's builtin on a
parent's object leaves `ctx` the parent's. A question and a listing are
heard only when that realm is not NULL and its `global_miss` is set; a
member miss needs the same of it only when it is not NULL, a host's own
read with no script on the stack staying heard, and asks it after the
object is named and its owner found, so a miss nothing names walks no
stack. 0008's global branch asks the same of it before the global
handler, since a host's forward (libdom's window proxy) reads another
window's global in that window's context for the reading script.
`JS_GetNearestScriptContext` exports that helper for a host's forward. A
second flags bit, `member_instances_heard`, set by `JS_SetMemberInstancesHeard`
and cleared beside 0052's in `JS_NewObjectFromShape`, marks a prototype
for its instances: `js_census_named` answers the object itself when it is
marked, else its `shape->proto` when that carries the bit and the object
is not a `JS_CLASS_PROXY`, reading the object's flags, its shape's
prototype and that prototype's flags. `js_hear_global_miss`
takes the receiver as the object missed and names it that way; when the
lookup did not begin at the receiver, `js_census_resumed` hears it only
when the start is exotic, the receiver is not, and the receiver's chain
reaches the start through plain objects that `find_own_property` finds
without the name, which is GET_FIELD_INLINE's jump to its slow path and
also any other lookup of that shape (`Reflect.get`, `super`).
`js_census_object` gains the instance case for questions (the instance's
chain checked, its prototype heard) and none for listings.
`js_census_chain_lacks` takes a scope in place of 0063's boolean
(`JS_CENSUS_WALKED`, `JS_CENSUS_PROTOTYPES`, and `JS_CENSUS_WHOLE`, which
asks the object too), and `JS_CensusChainLacks` exports the whole-chain
form. `JS_IsLanguagePrototype` compares an object with the context's
`class_proto` below `JS_CLASS_INIT_COUNT`, its native errors' prototypes,
`function_proto` and `async_iterator_proto`. The flags byte had four spare
bits and keeps three; `_Static_assert`s hold the flags' word and
`sizeof(JSObject)`. No public structure changes, so the ABI identifier
stays. Covered by the DOM host suite's member-miss and frames-door cases
and yonder's diagnostics case, and pinned by `tools/test_js_prepare.py`.

Patch 0065 returns `js_call_c_function`'s and `js_c_function_data_call`'s
answer through `JS_NATIVE_ANSWER`, which `port/strict_native.h` defines.
Under `OS64_JS_STRICT_NATIVE` it aborts, naming the native by its
symbolized address and magic, when the answer is `JS_EXCEPTION` and
`JS_HasException` is false; without the macro it is the value. The
include replaces the blank line after the `allocator.h` block, so no line
of the engine moves and `assert`'s line numbers stay. Only the DOM host's
sanitized profile defines the macro. `tools/test_js_prepare.py` pins both
returns and compiles the prepared engine with and without the patch to
the same object bytes, debug information included. No public structure
changes, so the ABI identifier stays.

Patch 0068 counts the bytes the engine's blocks hold, as they are given
out and taken back, in two counters on the malloc context. A small block
adds its size class where the arena hands it out and subtracts, where it
is freed, the size class its own header names (`block_size_idx`), so the
two always agree; a large block adds and subtracts the host's usable size
of the whole block (`js_malloc_usable_size` of the large header, 0 without
the hook), read before it is freed and, for a resize, before and after the
host's realloc, so a failed resize moves nothing. The zero-size block is
never counted. One add in each of the three paths and no branch beyond
the host hook's. `JS_GetMallocUsed` reads the sum (performance.memory's
`usedJSHeapSize`); `JS_WalkMallocSmallUsed` gives the small counter beside
a walk of every arena's used blocks, for the tests; and
`JS_SetMallocUsedAtTeardown` names a place where `JS_FreeRuntime` writes
what is still counted once it has freed everything. The teardown is
REPORTED, never asserted: a shipped program reads it and carries on, and
libjs's runtime and the DOM host's suites stop on a nonzero remainder
(runtime.c's `OS64_JS_TEARDOWN_CHECK`). Under ASan every block is large,
and the walk reads 0 beside a count of 0. No public structure changes, so
the ABI identifier stays. Covered by the runtime host suite's heap case
(the counter against the walk after churn and after a collection, a large
block both ways, and the remainder at every teardown) and pinned by
`tools/test_js_prepare.py`.

Patch 0069 turns `JS_GetPropertyInternal`'s `throw_ref_error` into flags:
bit 0 (`JS_GET_PROPERTY_THROW_REF_ERROR`) is upstream's meaning, so every
caller passing 0, 1, `FALSE` or the interpreter's `opcode -
OP_get_var_undef` passes the same thing, and bit 1
(`JS_GET_PROPERTY_UNHEARD`) skips patch 0008's hearing at the end of the
walk. It is read nowhere else: the inline field read's hearing is a
separate site no flag reaches, and a getter, an exotic object's
`get_property` (whose call upstream already marks as not passing the
flag) or a proxy's trap is called with lookups of its own, so only the
lookup the flag was passed to goes unheard. `JS_GetPropertyUnheard`
(inline) and `JS_GetPropertyStrUnheard` (beside `JS_GetPropertyStr`) pass
it. The prototype's parameter type changes from `JS_BOOL` to `int`, both
`int`, so no caller and no ABI changes. Covered by the DOM host suite's
member-miss cases (a platform object handed as a dictionary is not heard
for the dictionary's members; a getter on it reading a missing member of
another platform object is) and pinned by `tools/test_js_prepare.py`.

Patch 0070 adds a fifth autoinit id, `JS_AUTOINIT_ID_HOST`. It touches
upstream's own encoding in three places, which are to be re-read at every
engine update:
- `realm_and_id` keeps the id in three low bits where upstream keeps it in
  two. `js_autoinit_get_realm` masks 7, `js_autoinit_get_id` masks 7, and
  `JS_DefineAutoInitProperty` asserts the context's address has them
  clear, which `JS_MALLOC_ALIGN >= 8` and the port's allocator assert
  between them.
- `JS_AutoInitProperty` hands the host's id to `js_autoinit_host` before
  upstream's path. Upstream's path frees the autoinit and stores undefined
  before it looks at the init's answer. `js_autoinit_host` also refuses a
  value answered with an exception the init left pending, which rests on
  upstream's `js_function_set_properties` ignoring its defines' failures:
  if upstream starts returning those, the check still holds but its reason
  moves.
- `JS_GetOwnPropertyNames2`'s recheck. Upstream lists every own name
  (`flags & ~JS_GPN_ENUM_ONLY`) and reads each one's descriptor to see
  that it is still enumerable, because a getter run earlier in the same
  walk (Object.values, entries) may have deleted or redefined it. For a
  property that is a host autoinit when its turn comes, the shape's flag
  is read instead. That is sound because nothing changes an autoinit's
  flags without making it first (`JS_DefineProperty`'s "Instantiate
  property and retry"). A name a getter deleted is not found and goes
  upstream's way; one it made is no longer an autoinit and goes upstream's
  way too.
If an update adds an id of upstream's own, changes the encoding, or gives
the recheck another job, the patch is rebased by hand.

Patch 0071 adds `JS_SetHostCodeForEval`, a runtime callback, and two
runtime fields beside the interrupt handler's. eval asks it when its
argument is an object, where upstream returns a non-string unevaluated
(0071 writes the question into `JS_EvalObject`; 0072 moves it to
`js_eval_value`, eval's own way there); `js_function_constructor` asks it for each object
argument, through one helper, `js_function_concat_arg`, in place of the
two `string_buffer_concat_value` calls that convert the parameters and the
body. With no callback both are upstream's: the eval branch is upstream's
two lines, and the helper falls through to `string_buffer_concat_value`.
To be re-read at every engine update: upstream adding a HostGetCodeForEval
of its own (the dynamic code brand checks proposal) replaces this patch;
and a change to how `js_function_constructor` assembles
its source moves the helper's two calls. Covered by
`tools/test_js_runtime_host.c`'s eval code cases, both ways and in both
places, and pinned by `tools/test_js_prepare.py`.

Patch 0072 adds `JS_SetHostCanCompile`, a runtime callback, two runtime
fields after 0071's, and `js_eval_value`, which the two direct eval opcodes
and `js_global_eval` call in place of `JS_EvalObject`. It holds 0071's
question and this one, then calls `JS_EvalObject`, whose text is upstream's.
`js_function_constructor` asks after `string_buffer_end` and before its own
`JS_EvalObject`. To be re-read at every engine update: a new caller of
`JS_EvalObject` compiles a string with nobody asked, unless it goes through
`js_eval_value` or asks for itself; and upstream adding a
HostEnsureCanCompileStrings of its own replaces this patch. Covered by
`tools/test_js_runtime_host.c`'s can compile cases, and pinned by
`tools/test_js_prepare.py`, which holds `JS_EvalObject` to upstream's text.

Patch 0073 takes out the count 0026 and 0037 put on nested settings scopes.
What bounds them is upstream's stack check in `JS_CallInternal` and
`js_call_c_function`. To be re-read at every engine update: a way into script
that skips that check would leave a recursion through scopes unbounded.
Covered by `userland/libjs/tests/settings_scopes.h`'s callback that calls
itself, and pinned by `tools/test_js_prepare.py`.

Patch 0074 keeps, for a host's module loader, which import() call it is
being asked for: `JSRuntime.import_calls`, `import_call` and
`import_name`, read through `JS_GetImportCall`. It rests on three things
of upstream's, to be re-read at every engine update:
- `js_dynamic_import` does its work in a job, so the call's number, taken
  at the call, is the job's seventh argument. A tag of float64 is made by
  hand (`__JS_NewFloat64`) so the job reads one tag whatever the count.
- `JS_LoadModuleInternal` asks the loader for the call's module and then,
  in `js_resolve_module`, for what is left of that module's imports, and
  nothing it calls after that asks the loader again. The call is published
  around those two calls only.
- Every name a loader is asked for passes `js_host_resolve_imported_module`,
  the call's own first, before a loader that compiles it has its imports
  asked for from inside; the name is kept there.
The runtime copies the loader struct a host hands it, and that struct grew
with this patch's user (`baseless`), so the ABI identifier went to os64-js/9.
Covered by the runtime host suite's import-call cases (the address a call
named, from a module two imports down; calls made together and one made
after) and pinned by `tools/test_js_prepare.py`.

Patch 0075 makes a stack that ran out a RangeError in both dialects and
throws it from the parser. To be re-read at every engine update:
- `next_token` and `json_next_token` are where the parsers check the stack.
  A check upstream adds elsewhere in them must throw through
  `js_parse_stack_overflow`.
- `js_parse_skip_parens_token` leaves an error pending that its callers do
  not look for ("should clear the exception", upstream says there), so a
  parse goes on for a while after its stack ran out. The mark in
  `JSParseState` keeps the first error the one thrown: no later token is
  read and `js_parse_error_v` adds nothing.
- libregexp asks `lre_check_stack_overflow`, which marks the runtime
  (`regexp_stack_overflow`) when it says yes. The parser clears the mark
  before it compiles a literal and reads it after a failure; the
  constructor's and `compile()`'s `SyntaxError` is left. A new caller of
  `compile_regexp` in the parser needs the same two lines.
Covered by the runtime host suite's stack overflow cases and pinned by
`tools/test_js_prepare.py`.

Patch 0076 lets a call take 120,000 arguments. The number is safe only while
no callee copies a whole argument list to the native stack. To be re-read at
every engine update:
- `JS_CallInternal`, `js_call_c_function` and `js_c_function_data_call` size
  their `alloca` by what the callee declares, never by `argc`.
- `js_call_bound_function` joins its values and the call's in a heap block
  past `JS_BOUND_STACK_ARGS` and frees it on every way out. It checks the
  stack itself on both paths: `JS_CallInternal` hands a class's call over
  before its own check, so a chain of bound functions meets no other.
- A new `alloca` anywhere that `argc` can size breaks the first rule.
- `JSRuntime.held_args` is the values in the lists of the calls under way.
  `build_arg_list` adds a list's length once it has the block and
  `free_arg_list` takes it off, so each list built is freed there, whichever
  way its call ended; the loop that fills the list takes off what it did not
  reach. `js_call_bound_function` adds and takes off its own values on the
  heap path. A new caller of `build_arg_list` must free with
  `free_arg_list`, or the count grows until every call is refused.
Covered by the runtime host suite's argument cases and pinned by
`tools/test_js_prepare.py`.
