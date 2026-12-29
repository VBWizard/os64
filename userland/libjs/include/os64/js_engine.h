#ifndef OS64_JS_ENGINE_H
#define OS64_JS_ENGINE_H
#include "os64/js.h"

/* Include quickjs.h for values and bindings. Forward declarations keep the
 * runner independent of the engine's C compatibility headers. */
typedef struct JSContext JSContext;
typedef struct JSValue JSValue;
typedef uint32_t JSClassID;

typedef enum {
    OS64_JS_SETTINGS_ENTRY,
    OS64_JS_SETTINGS_INCUMBENT,
    OS64_JS_SETTINGS_CURRENT,
    OS64_JS_SETTINGS_NATIVE_CALLER
} os64_js_settings_role_t;
typedef JSValue os64_js_settings_body_t(JSContext *entry, void *opaque);
/* Owner-thread checked scope inside an existing turn/task. Entry and optional
 * captured incumbent must be live, published members of the same runtime;
 * private candidate setup is refused.
 * NULL incumbent selects ordinary entry; non-NULL prepares a callback.
 * Nested native bodies borrow the guard/budget; wrapper run/call stays BUSY.
 * No task opening, checkpoint, deadline reset, exception reporting or capture.
 * Body returns normally in C. Refusal leaves value untouched; admission
 * transfers body's result (including JS_EXCEPTION) through value. Initialize
 * value to JS_UNDEFINED and release it even when a sticky failure is reported.
 * EXCEPTION leaves the engine exception pending for the caller. Every nested
 * invocation needs separate outcome storage. See CONTRACT.md. */
os64_js_status_t os64_js_realm_with_settings(os64_js_realm_t *entry,
    os64_js_realm_t *incumbent, const char *caller_abi, os64_js_settings_body_t *body,
    void *opaque, JSValue *value, os64_js_outcome_t *outcome);
/* Borrow a live realm for this role inside a checked scope. NULL on refusal;
 * no fallback for missing/foreign/retired/installing settings. No allocation,
 * clock read, exception consumption or lifetime extension. Recheck after
 * reentry/retirement. NATIVE_CALLER is the pre-entry realm of the innermost
 * active C-function/data/optimized-iterator invocation, retained across its
 * JS reentry; it is not CURRENT or a generic caller. Unknown custom call
 * classes mask CURRENT and supply no native-caller proof to their callees.
 * This is attribution, not an origin permission check. */
os64_js_realm_t *os64_js_settings_realm(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_settings_role_t role, os64_js_outcome_t *outcome);

/* Borrow the primary realm context, including inside native callbacks.
 * The calling unit supplies its compiled-in ABI ID and a separate outcome;
 * mismatch returns NULL/ABI_MISMATCH without exposing the context.
 * No concurrent use, ownership transfer, configuration replacement, or bypass
 * of the top-level re-entry rule. Runtime and context opaque slots belong to
 * the wrapper; bindings keep state in their own objects or function data.
 * See CONTRACT.md. */
JSContext *os64_js_context(os64_js_runtime_t *runtime, const char *caller_abi,
                           os64_js_outcome_t *outcome);
/* A zero-initialized process-lifetime slot receives one process-global ID,
 * reused on later calls, from any thread: a set slot is read without a
 * lock, and the first assignment is serialized. Access the shared slot
 * through this function; a direct read of it is ordered only after this
 * thread has passed it through here. Register the returned ID separately in
 * each runtime. NULL returns zero without engine entry. */
JSClassID os64_js_class_id(JSClassID *slot);

/* A host TASK: one execution deadline and one job cap, armed by task_begin,
 * shared by every call and checkpoint until task_end. One task is open at a
 * time; begin is BUSY while one is open or a turn still has runnable jobs.
 * Rejections are judged only at checkpoints (and task_end's final one), or
 * left for a script host to take (os64_js_set_script_host, below). A
 * sticky failure inside any entry ends the task's work; task_end still
 * closes it and reports the sticky status. See CONTRACT.md § Host tasks. */
os64_js_status_t os64_js_task_begin(os64_js_runtime_t *runtime, const char *caller_abi,
                                    const char *source_name, os64_js_outcome_t *outcome);
/* Calls a function value inside the open task, with eval's outcomes. The
 * host owns function, this and argv. The return value is discarded; a
 * strict `false` is reported through returned_false (may be NULL), which is
 * what an event handler's `return false` needs. The function realm must also
 * remain eligible; choosing a live context does not revive a retired callback.
 * Refused outside a task and
 * from inside a callback; a binding nested under a call uses JS_Call. */
os64_js_status_t os64_js_call(os64_js_runtime_t *runtime, const char *caller_abi,
                              JSValue function, JSValue this_value, int argc,
                              JSValue *argv, bool *returned_false,
                              os64_js_outcome_t *outcome);
/* A microtask checkpoint inside the open task: drains runnable jobs under
 * the task's deadline and cap, reporting the first job exception and
 * carrying on, then judges unhandled rejections (without a script host).
 * With no job exception, its outcome may be a module's late failure
 * (CONTRACT.md § Modules: owed to the call that surfaced it). */
os64_js_status_t os64_js_checkpoint(os64_js_runtime_t *runtime, const char *caller_abi,
                                    os64_js_outcome_t *outcome);
/* A final checkpoint, then the task is closed and eval/run are accepted;
 * its outcome may be a module's late failure, as a checkpoint's may. */
os64_js_status_t os64_js_task_end(os64_js_runtime_t *runtime, const char *caller_abi,
                                  os64_js_outcome_t *outcome);
/* Whether a job queued now (JS_EnqueueJob) will be drained by the turn
 * under way: true inside a call, an eval or a run, and while a task is
 * open. Outside all of them a queued job is left for nobody, and the next
 * task_begin answers BUSY until something drains it, so a binding told of
 * a change by its host (a parser's report, between tasks) asks first and
 * defers the work another way when the answer is no. No engine entry. */
bool os64_js_turn_open(const os64_js_runtime_t *runtime);
/* Replaces the execution limit for tasks and turns started from now on; an
 * open task keeps the deadline it was armed with. Owner thread, outside a
 * call. Zero or unrepresentable is BAD_ARGUMENT, as creation refuses. */
os64_js_status_t os64_js_set_execution_ms(os64_js_runtime_t *runtime, uint64_t ms,
                                          os64_js_outcome_t *outcome);
/* The most the runtime's heap has held since it was made, in bytes: the
 * engine's charge, which its memory limit is held against. Readable from
 * a runtime that has failed. 0 for NULL. No engine entry. */
size_t os64_js_heap_peak(const os64_js_runtime_t *runtime);
/* What the heap holds now, in the same bytes. Readable from a runtime that
 * has failed. 0 for NULL. No engine entry. */
size_t os64_js_heap_bytes(const os64_js_runtime_t *runtime);
/* What the engine's blocks hold now, in bytes: each block given out and not
 * freed, a small one at its size class and a large one at the host's
 * usable size (libjs patch 0068). At most os64_js_heap_bytes, which also
 * pays for what the engine holds beyond its live blocks: the room free in
 * its arenas and its own bookkeeping; garbage not yet collected is
 * counted. Readable from a runtime that has failed; 0 for NULL or a
 * runtime whose engine is gone. No engine entry and no allocation. */
size_t os64_js_heap_used(const os64_js_runtime_t *runtime);
/* The most the heap may hold, in the same bytes: the engine's memory
 * limit, which is the runtime's memory_bytes less the storage the runtime
 * reserves for itself. 0 for NULL. No engine entry. */
size_t os64_js_heap_limit(const os64_js_runtime_t *runtime);
/* What the runtime's cycle collections have cost since it was made, counted
 * by the engine at every run whether or not the ledger runs: runs, and of
 * them those the allocation threshold asked for; the GC objects they walked
 * and the objects, function bytecodes, async functions and modules they
 * freed from cycles, and the most one run walked; the heap's bytes
 * before and after each run, summed (the engine's own count, which the
 * memory limit is not held against); the threshold the next
 * allocation-asked run waits for; and their time on os64_js_ledger_now()'s
 * clock, with the longest.
 * THE LIMIT (patch 0048): the engine's memory limit (0 for none); of the
 * allocation-asked runs, those whose threshold the limit lowered (half
 * again what the last run left, lowered to the limit less a sixteenth,
 * raised where that lowered it to a sixty-fourth above what the run left,
 * then lowered to the limit less a 256th; such a run also waits for the
 * heap to grow by that 256th from its least since the last run, so the
 * threshold alone is not the whole condition); and the allocations the
 * limit refused, each counted. A refusal ends the runtime (it is sticky),
 * so the schedule's job is that none comes while there is garbage a run at
 * an object's creation could have freed. Zeroed for NULL or a runtime
 * whose engine is gone. No engine entry. */
typedef struct {
    uint64_t runs, runs_by_allocation;
    uint64_t walked, freed, walked_most;
    uint64_t bytes_before, bytes_after, threshold;
    uint64_t ticks, ticks_most;
    uint64_t limit, runs_by_limit, refused_by_limit;
} os64_js_collector_t;
void os64_js_collector(const os64_js_runtime_t *runtime, os64_js_collector_t *out);

/* Execution marker for an external sampler. The runtime owner attaches a
 * byte between calls and keeps it alive until detach (NULL) or destruction.
 * The owner may share the byte across runtimes on that thread. Access the
 * byte atomically, e.g. __atomic_load_n(marker, __ATOMIC_RELAXED). There is
 * no synchronization of runtime state through the byte.
 *
 * Entering the runtime or calling script explicitly from C marks ENGINE,
 * including built-ins and compilation. Native functions with data and cycle
 * collections mark NATIVE and GC. As with the ledger below, implicit
 * reentry such as conversion inside a native call can retain NATIVE. Exit
 * restores the enclosing byte, including host-defined categories. Nesting
 * beyond the saved stack marks UNKNOWN and counts each excess frame.
 * Installation may fail with HOST_FAILURE if allocating the saved bytes
 * fails. Neither installation nor detachment changes the current byte.
 *
 * Optional phase callback on the owner thread while attached. It receives
 * false at task admission, on entry to a host callback or module in a
 * task, and before a direct script or scoped execution. It receives true
 * on return from direct execution and before checkpoints and job drains.
 * Notifications can repeat, e.g. a checkpoint between listeners followed
 * by another callback. The observer must not reenter the runtime. */
enum {
    OS64_JS_MARK_UNKNOWN = 0,
    OS64_JS_MARK_ENGINE = 1,
    OS64_JS_MARK_GC = 2,
    OS64_JS_MARK_NATIVE = 3
};
os64_js_status_t os64_js_marker_set(os64_js_runtime_t *runtime, uint8_t *marker,
                                    void (*phase)(bool finishing));
/* Owner thread, since the last attachment. Zero for NULL or detached. */
uint64_t os64_js_marker_overflows(const os64_js_runtime_t *runtime);

/* Optional owner-thread counters for a host dispatch spanning multiple
 * checkpoints. Attach with an idle marker, pass NULL to stop measuring.
 * Keep storage alive until detached, replaced or the runtime dies. Clear
 * and activate per dispatch with a fresh nonzero serial across its ledgers.
 * No engine values are retained. Job ticks use the ledger clock, even when
 * the ledger is off. Profile fields count polls, not elapsed time. */
typedef struct os64_js_task_metrics {
    bool active, clock_invalid, in_job;
    uint64_t serial, jobs, discarded, job_ticks, longest_ticks, longest_index;
    uint64_t polls, job_polls, bytecode, c_frame, other, missed, hottest_pair;
} os64_js_task_metrics_t;
os64_js_status_t os64_js_marker_measure(os64_js_runtime_t *runtime, os64_js_task_metrics_t *metrics);

/* THE LEDGER: where the runtime's script time goes, for measuring a page
 * (JS_SPEED measurement; runtime/ledger.h holds the arithmetic). Off unless
 * enabled explicitly. The ledger shares engine hooks with the execution
 * marker. With both disabled, the engine tests a pointer at each observed
 * native call, call into script from C and collection. With the ledger on,
 * each of those is a frame
 * timed by os64_js_ledger_now()'s clock, as are the runtime's own: ENGINE
 * from a call making the runtime active (a run, an eval, a call, a task, a
 * drain of jobs) to its end, and COMPILE around each compile or bytecode
 * read the runtime makes. A host may add a frame of its own with push and
 * pop, which must pair inside one call into the host (LAYOUT around a
 * layout script forced). A frame's own time (its elapsed less its
 * children's) is charged to its kind, so the kinds add up to the outermost
 * frames' elapsed, and a frame open means script is running.
 *   ENGINE     the runtime's own time: the interpreter, the engine's C
 *              builtins (sort, regular expressions, JSON, string work),
 *              host functions made without data (JS_NewCFunction) and
 *              libjs's own bookkeeping, none of which passes a door;
 *   NATIVE     a host function made with data (JS_NewCFunctionData:
 *              libdom's members, and a few of libjs's own), also charged by
 *              callee (function, magic) with the layouts it forced. Script
 *              a host call runs through JS_Call, JS_CallConstructor(2) or
 *              JS_EvalFunction is ENGINE again; script it reaches another
 *              way (a getter, a conversion, an iterator) stays in its time.
 * With OS64_JS_LEDGER_PROFILE the interrupt handler, which the engine calls
 * when it polls (every so many operations of the interpreter, regular
 * expression matcher and a few long builtins), samples the running
 * function and its caller at most once every `sample_ticks` of the clock,
 * charging each sample the ENGINE time since the previous one and never
 * time inside another kind; a sample taken outside bytecode names
 * "[native]". Everything here is owner thread and enters no engine code. */
typedef enum {
    OS64_JS_LEDGER_ENGINE,
    OS64_JS_LEDGER_COMPILE,
    OS64_JS_LEDGER_COLLECTOR,
    OS64_JS_LEDGER_NATIVE,
    OS64_JS_LEDGER_LAYOUT,
    OS64_JS_LEDGER_KINDS
} os64_js_ledger_kind_t;
#define OS64_JS_LEDGER_PROFILE 0x1u
typedef struct {
    uint64_t self[OS64_JS_LEDGER_KINDS];   /* own time, in the clock's ticks */
    uint64_t count[OS64_JS_LEDGER_KINDS];  /* frames closed */
    uint64_t frames_lost, callees_lost;    /* nested too deep; past a full callee table */
    uint64_t samples, samples_lost;        /* profile samples taken; past a full table */
    unsigned open;                         /* frames open now */
    uint64_t since;                        /* the clock when it was enabled or last reset */
    uint64_t resets;                       /* resets since it was enabled */
} os64_js_ledger_totals_t;
typedef struct {
    const void *function;                  /* the host function, as registered */
    int magic;
    uint64_t calls, self, forced, forced_ticks;
} os64_js_ledger_callee_t;
typedef struct {
    /* Compared, never followed, and with the place below: a freed function's
     * address can be another's later. NULL for a native frame. */
    const void *function;
    char name[64];
    char file[128];
    int line, column;                      /* where the function is defined */
} os64_js_ledger_place_t;
typedef struct {
    os64_js_ledger_place_t at, caller;
    uint64_t samples, ticks;               /* interpreter time charged */
} os64_js_ledger_sample_t;
/* The ledger's clock: the CPU's time-stamp counter. */
uint64_t os64_js_ledger_now(void);
/* Starts the ledger (zeroed), or changes its flags and sample period if it
 * runs. Started only between calls into the runtime: BUSY from inside one.
 * HOST_FAILURE when its memory (the host's, not the engine's heap) cannot be
 * had; BAD_ARGUMENT for NULL, an unknown flag, or PROFILE with a zero
 * period. Profile storage is allocated at first use. Changing flags
 * preserves existing rows, disabling the ledger frees its storage. A
 * failed change leaves the previous settings and rows intact. */
os64_js_status_t os64_js_ledger_enable(os64_js_runtime_t *runtime, unsigned flags, uint64_t sample_ticks);
/* Stops and frees it, frames still open with it; a bracket the engine
 * opened before is closed into nothing. */
void os64_js_ledger_disable(os64_js_runtime_t *runtime);
/* Zeroes the totals, rows and samples; frames open stay open from now. */
void os64_js_ledger_reset(os64_js_runtime_t *runtime);
/* A host's frame, of kind ENGINE or LAYOUT, paired inside one call into
 * the host (a pop must close the host's own push, never a frame the engine
 * or the runtime opened); nothing when the ledger is off. */
void os64_js_ledger_push(os64_js_runtime_t *runtime, os64_js_ledger_kind_t kind);
void os64_js_ledger_pop(os64_js_runtime_t *runtime);

/* The totals; false (and zeroed) when the ledger is off. */
bool os64_js_ledger_totals(const os64_js_runtime_t *runtime, os64_js_ledger_totals_t *out);
/* The next callee row or sample after *cursor (start it at 0); false at
 * the end or when the ledger is off. Rows come in table order. */
bool os64_js_ledger_callee(const os64_js_runtime_t *runtime, size_t *cursor, os64_js_ledger_callee_t *out);
bool os64_js_ledger_sample(const os64_js_runtime_t *runtime, size_t *cursor, os64_js_ledger_sample_t *out);
/* Remaining engine allowance after the runtime wrapper's storage and current
 * allocator charge. Owner thread, including callbacks; no allocation, GC or
 * failure observation. Readable after failure, but not evidence of health.
 * Returns 0 for NULL or exhausted allowance. */
size_t os64_js_heap_headroom(const os64_js_runtime_t *runtime);
/* THE HEAP BY KIND OF THING (MEMORY_CENSUS.md § 5): the engine's own count
 * of what it holds. It walks every object, string, shape and function the
 * heap has, so it costs time in proportion to the heap: for a census, not
 * for every turn. Bytes are the engine's estimates of each kind's own
 * storage; `charged_bytes` is os64_js_heap_bytes, which also pays for what
 * no kind claims (the allocator's headers, the engine's tables). */
typedef struct {
    uint64_t objects, object_bytes, properties, property_bytes;
    uint64_t strings, string_bytes, atoms, atom_bytes;
    uint64_t shapes, shape_bytes;
    uint64_t functions, function_bytes, function_code_bytes;
    uint64_t arrays, fast_array_elements;
    uint64_t binary_objects, binary_bytes;
    uint64_t blocks;
    size_t charged_bytes;
} os64_js_heap_census_t;
/* Owner thread, outside a call. False, and `out` zeroed, for NULL, a
 * runtime that has failed, or one inside a call. Runs no script. */
bool os64_js_heap_census(os64_js_runtime_t *runtime, os64_js_heap_census_t *out);
/* A SCRIPT HOST: a host that reports a script's failures itself, as a
 * browser fires `error` and `unhandledrejection` (CONTRACT.md § A script
 * host). Each hook is called inside the wrapper's guard and must run no
 * script; it may keep the value (JS_DupValue) to act on after the call.
 *   exception: every exception eval, run, a call, a job drain or a
 *     checkpoint catches, before its outcome is written; never one a
 *     sticky failure threw.
 *   rejected: a promise was rejected with no handler and the runtime now
 *     holds it, asked at once, while the code that rejected it may be on
 *     the stack (JS_GetScriptOrModuleName); its answer is kept with the
 *     rejection and handed back by os64_js_take_rejection.
 *   handled: a handler was added to a rejected promise the runtime no
 *     longer holds, which is one the host took (one the runtime could not
 *     hold, its memory refused, failed the runtime, so nothing more is
 *     heard of it).
 * With a host set, unhandled rejections are not judged at checkpoints:
 * they wait, oldest first, for os64_js_take_rejection. NULL clears the
 * host, which is accepted from a failed runtime too; BUSY during a call. */
typedef struct {
    void *opaque;
    void (*exception)(void *opaque, JSContext *context, JSValue error);
    void (*handled)(void *opaque, JSContext *context, JSValue promise);
    uint32_t (*rejected)(void *opaque, JSContext *context, JSValue promise);
} os64_js_script_host_t;
os64_js_status_t os64_js_set_script_host(os64_js_runtime_t *runtime, const char *caller_abi,
                                         const os64_js_script_host_t *host, os64_js_outcome_t *outcome);
/* The oldest rejection still unhandled, its promise and reason handed over
 * as new references, and the host's `rejected` answer for it in *tag (may
 * be NULL; 0 without that hook). False with both JS_UNDEFINED when there is
 * none, and when one may not be taken now: no script host, inside a call, a
 * failed runtime, or jobs still runnable (a rejection is unhandled only
 * once the microtask checkpoint that could have handled it has run). */
bool os64_js_take_rejection(os64_js_runtime_t *runtime, const char *caller_abi,
                            JSValue *promise, JSValue *reason, uint32_t *tag);
/* ── ES MODULES (CONTRACT.md § Modules) ──────────────────────────────────
 * A module is compiled from its source under its NAME, its URL: what its
 * imports are resolved against and what import.meta.url says. It is
 * compiled UNRESOLVED, so a host that must fetch its imports first reads
 * them (os64_js_module_requests), compiles each as it arrives, and runs the
 * entry once every module of the graph is compiled: run finds each import
 * by name among the modules compiled so far, asks the loader for any it
 * cannot find, links, and evaluates. */
typedef struct os64_js_module os64_js_module_t;

/* The host's two answers, both on the owner thread, inside a call (they
 * must run no script):
 *   resolve: the name `specifier` means in the module named `base`,
 *     os64_malloc'd, or NULL when it names nothing (the import throws).
 *   source: the source of the module named `name`, borrowed until the call
 *     returns; false when there is none (the import throws). Asked for a
 *     dynamic import(), and for a module of a graph the engine let go of
 *     (a failed run unlists the modules no run has resolved); it may fetch.
 *   baseless: asked after `resolve` answered NULL for an import() in the
 *     script named `base`: whether that script has no address of its own to
 *     resolve against (another site's, fetched without its leave), which
 *     the words of the throw say.
 *   meta: what import.meta.resolve(`specifier`) answers in the module named
 *     `base`, os64_malloc'd, or NULL when it names nothing (the call throws
 *     a TypeError), with the TypeError's message in *why, os64_malloc'd, or
 *     *why left NULL for libjs's own. It is no import: nothing is loaded.
 *     A NUL in the page's specifier is C0 80 in this one.
 * A NULL loader, or a NULL `resolve` or `source`, throws for every import
 * it would answer, as a NULL `meta` does for every call; a NULL `baseless`
 * is a script with an address. */
typedef struct {
    void *opaque;
    char *(*resolve)(void *opaque, const char *base, const char *specifier);
    bool (*source)(void *opaque, const char *name, const char **bytes, size_t *length);
    bool (*baseless)(void *opaque, const char *base);
    char *(*meta)(void *opaque, const char *base, const char *specifier, char **why);
} os64_js_module_loader_t;
/* The import() a loader is being asked for: `call`, its place among the
 * runtime's import() calls, from 1 (0: the ask is a module's run, or none
 * is going on); `calls`, how many have been made; `own`, in `resolve`,
 * whether the specifier is the call's own rather than an import written in
 * a module it reaches. A call made before a module failed shares that
 * failure and one made after may ask again, so a host keeps the `calls` it
 * failed at. Answered at any time on the owner thread. */
typedef struct {
    uint64_t call, calls;
    bool own;
} os64_js_import_call_t;
void os64_js_realm_import_call(const os64_js_realm_t *realm, os64_js_import_call_t *call);
/* THE WORDS OF AN ERROR (runtime/words.inc), one place for what libjs and
 * its hosts say in them: the format for `which` under `context`'s error
 * dialect, a page's agent's choice, taking one string unless said:
 *   IMPORT_FETCH: the address an import() named, its module or one of its
 *     imports not to be had.
 *   IMPORT_SPECIFIER, STATIC_SPECIFIER: a specifier that names nothing, an
 *     import()'s and an import statement's.
 *   IMPORT_NO_BASE: an import()'s relative specifier in a `baseless` script.
 *   META_SPECIFIER: an import.meta.resolve's specifier that names nothing.
 *   META_BASE: one that is relative, where the module's address is no base.
 *   META_NULL, META_BACKTRACK: one an import map's rule blocks, being null
 *     or by leading out of its own address. Three strings: the specifier,
 *     the specifier as the map was asked for it, and the rule's key.
 * The errors are TypeErrors. */
typedef enum {
    OS64_JS_WORDS_IMPORT_FETCH,
    OS64_JS_WORDS_IMPORT_SPECIFIER,
    OS64_JS_WORDS_STATIC_SPECIFIER,
    OS64_JS_WORDS_IMPORT_NO_BASE,
    OS64_JS_WORDS_META_SPECIFIER,
    OS64_JS_WORDS_META_BASE,
    OS64_JS_WORDS_META_NULL,
    OS64_JS_WORDS_META_BACKTRACK,
    OS64_JS_WORDS
} os64_js_words_t;
const char *os64_js_words(JSContext *context, os64_js_words_t which);
os64_js_status_t os64_js_set_module_loader(os64_js_runtime_t *runtime, const char *caller_abi,
                                           const os64_js_module_loader_t *loader,
                                           os64_js_outcome_t *outcome);
/* Compiles `source` (borrowed) as the module named `name`, unresolved, and
 * hands back the host's handle. `url` is its import.meta.url, NULL for its
 * name: an inline module script is the document's URL there, while each
 * needs a name of its own, since the engine finds modules by name; compile
 * each name once (a second module of one name is never found). Outside a
 * call, task open or not: it runs no script. EXCEPTION for a syntax error,
 * its diagnostic in the outcome alone (not the script host's: no task is
 * running) and *module NULL; LIMIT for a source past the limit. */
os64_js_status_t os64_js_module_compile(os64_js_runtime_t *runtime, const char *caller_abi,
                                        const void *source, size_t length, const char *name,
                                        const char *url, os64_js_module_t **module,
                                        os64_js_outcome_t *outcome);
/* os64_js_module_compile through `bytecode` (os64/js.h; BYTECODE_CACHE.md
 * § 9): the module read from its blob when the blob was written for a module
 * of this same `name` — the name is a module's identity, and a read cannot
 * give it another — else compiled, its blob kept when asked (a read keeps
 * none: nothing was compiled). The source is always required: a refused
 * blob means the source is compiled. A NULL `bytecode` is BAD_ARGUMENT. */
os64_js_status_t os64_js_module_compile_bytecode(os64_js_runtime_t *runtime, const char *caller_abi,
                                                 const void *source, size_t length, const char *name,
                                                 const char *url, os64_js_bytecode_t *bytecode,
                                                 os64_js_module_t **module, os64_js_outcome_t *outcome);
/* Each static import specifier of `module` as written, in source order, to
 * `each` (the string borrowed for the call; `each` may not enter the
 * runtime). Outside a call. */
os64_js_status_t os64_js_module_requests(os64_js_runtime_t *runtime, const char *caller_abi,
                                         os64_js_module_t *module,
                                         void (*each)(void *opaque, const char *specifier),
                                         void *opaque, os64_js_outcome_t *outcome);
/* Inside an open task, once: resolves, links and evaluates `module`. OK
 * with the evaluation begun (os64_js_module_state says how it went);
 * EXCEPTION when resolving or linking threw (an import nobody could load,
 * an export that is not there), or when the evaluation failed at once.
 * Either failure goes to the script host's `exception`, never to
 * `rejected`. An evaluation still pending is watched: when it fails later,
 * the host's `exception` hears it then, and the outcome of the call whose
 * jobs surfaced it carries it (CONTRACT.md § Modules). With host settings
 * on, the run's scope names the module's realm as its backup incumbent
 * (CONTRACT.md § Opt-in host scopes).
 *
 * One that failed may be run again, which evaluates nothing twice: a
 * failed evaluation's error is thrown again, to the outcome and the
 * `exception` hook, and one that never resolved or linked is tried again. */
os64_js_status_t os64_js_module_run(os64_js_runtime_t *runtime, const char *caller_abi,
                                    os64_js_module_t *module, os64_js_outcome_t *outcome);
typedef enum {
    OS64_JS_MODULE_UNRUN = 0,
    OS64_JS_MODULE_PENDING,         /* a top-level await has not finished */
    OS64_JS_MODULE_FULFILLED,
    OS64_JS_MODULE_REJECTED
} os64_js_module_state_t;
/* How `module`'s evaluation stands, asked after each turn's drain: an
 * evaluation that awaits settles whenever what it awaits arrives. With
 * REJECTED and a non-NULL `failure`, the failure's outcome is copied
 * there. Runs no script; owner thread, outside a call. */
os64_js_module_state_t os64_js_module_state(os64_js_runtime_t *runtime, os64_js_module_t *module,
                                            os64_js_outcome_t *failure);
/* The handle let go (the module stays the engine's while anything imports
 * it). Outside a call; NULL is a no-op. Handles still held are let go by
 * destroy. */
void os64_js_module_release(os64_js_runtime_t *runtime, os64_js_module_t *module);

/* Native-callback budget boundary: uses a separate caller-owned outcome.
 * Requires an active budgeted call; does not enter JS, drain jobs, reset a
 * deadline or release the outer call's guard. Observed failures remain sticky.
 * Native work cannot be preempted here; check before and after bounded work. */
os64_js_status_t os64_js_check_budget(os64_js_runtime_t *runtime, const char *caller_abi,
                                      os64_js_outcome_t *outcome);
/* Multiple realms share one engine, queue, owner thread and task budget.
 * Handles/contexts are borrowed until runtime destruction, including after
 * realm retirement. Legacy operations select the primary realm.
 * Realm creation and initial installers may borrow an active task's guard;
 * run/call do not permit wrapper re-entry. Each handle must come from this
 * library and remain live; arbitrary/stale native pointers are not validated.
 * Realm verbs have their legacy counterpart's contract except for selection
 * and the setup exception. Explicit realm service setters also permit
 * non-executing configuration after failure. See CONTRACT.md § Realms. */
typedef struct {
    void *opaque;
    /* Called without script execution while the triggering stack is present.
     * NULL suppresses a new report. A foreign realm fails the runtime.
     * Handling a still-pending promise removes its record before selection.
     * The browser's settings-policy bridge may extend this seam. */
    os64_js_realm_t *(*select)(void *opaque, JSContext *context, JSValue promise, bool handled);
} os64_js_rejection_router_t;

JSContext *os64_js_realm_context(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_outcome_t *outcome);

os64_js_realm_t *os64_js_primary_realm(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_outcome_t *outcome);

os64_js_realm_t *os64_js_realm_from_context(os64_js_runtime_t *runtime, JSContext *context,
    const char *caller_abi, os64_js_outcome_t *outcome);

/* THE FAST QUERIES. A binding asks a few of the questions above on every
 * member access and every callback, and each checked answer costs a zeroed
 * outcome and a comparison of the ABI string, neither of which can change
 * between two calls. A PASS is made once by os64_js_query_open, which
 * compares the ABI as the checked forms do; the fast forms take the pass in
 * place of the ABI and an outcome. Each makes every check of its checked
 * form whose answer can change between calls (the runtime's health, the
 * realm's lifecycle, the settings scope, the budget), and answers NULL,
 * false, or a status, where the checked form refuses; the checked form says
 * why, and the callback forms (js_callbacks.h) name it through their `why`.
 * The two that answer true or false ask a checked form's checks up to
 * where it would resolve something, for a caller that already knows the
 * answer it would resolve.
 * The pass is the caller's storage and libjs's contents: a pass never
 * opened or closed is refused, never trusted, and holds no libjs resource,
 * so it may be freed without a close. A pass is not used after its runtime
 * is destroyed; closing it then is harmless. See CONTRACT.md § Fast queries. */
typedef struct os64_js_query {
    os64_js_runtime_t *_runtime;
    uint64_t _incarnation;
} os64_js_query_t;
#define OS64_JS_QUERY_INIT { NULL, 0 }
os64_js_status_t os64_js_query_open(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_query_t *query, os64_js_outcome_t *outcome);
void os64_js_query_close(os64_js_query_t *query);
/* os64_js_realm_context's answer; NULL also for a realm of another runtime. */
JSContext *os64_js_query_realm_context(const os64_js_query_t *query, os64_js_realm_t *realm);
/* os64_js_realm_from_context's answer for the pass's runtime. */
os64_js_realm_t *os64_js_query_realm_from_context(const os64_js_query_t *query, JSContext *context);
/* Whether os64_js_query_realm_from_context would reach its membership scan:
 * the primary realm's checks alone, with no escape noted. */
bool os64_js_query_lendable(const os64_js_query_t *query);
/* os64_js_settings_realm's answer for the pass's runtime. */
os64_js_realm_t *os64_js_query_settings_realm(const os64_js_query_t *query,
    os64_js_settings_role_t role);
/* Whose code holds a role, for a question of origin alone: as
 * os64_js_query_settings_realm, but a retired realm answers (its functions
 * still run after its frame went), a failed one does not. Never an act's
 * entry, incumbent or source: those ask os64_js_query_settings_realm. */
os64_js_realm_t *os64_js_query_origin_realm(const os64_js_query_t *query,
    os64_js_settings_role_t role);
/* Whether os64_js_query_settings_realm would go on to resolve a role: its
 * checks of the runtime and the settings scope, before the role and the
 * realm. */
bool os64_js_query_settings_open(const os64_js_query_t *query);
/* os64_js_check_budget's status, BAD_ARGUMENT also for a refused pass;
 * the limit and host error of a failure are the checked form's to report. */
os64_js_status_t os64_js_query_budget(const os64_js_query_t *query);

/* Returns no handle on failure. REALM_LIMIT is non-sticky and attempts no
 * allocation; other resource failures affect the shared runtime. */
os64_js_status_t os64_js_realm_create(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_realm_t **out, os64_js_outcome_t *outcome);

/* Irreversible, idempotent owner-thread eligibility mark. Allowed inside a
 * native callback with a separate outcome, and after a sticky failure for
 * cleanup. No allocation, queue mutation, context destruction or cancellation.
 * Existing stacks may unwind; exported ordinary functions remain callable
 * through raw JS_Call under a live caller's budget. New realm entry is refused,
 * and so is a job whose callback is the realm's; a promise reaction the
 * realm's code registered for a live callback still runs (job_eligible).
 * Hosts keep provider records alive through active calls and checkpoints, then
 * clear script/module hooks at their safe point. This is not DOM departure. */
os64_js_status_t os64_js_realm_retire(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_outcome_t *outcome);
/* os64_js_realm_retire for a realm whose frame was REMOVED (not navigated
 * away from): its promise jobs keep running (the job table in runtime.c,
 * job_eligible). A realm already retired keeps the kind it retired with. */
os64_js_status_t os64_js_realm_retire_removed(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_outcome_t *outcome);
/* No job naming a RETIRED realm in any role runs from now on: the page that
 * kept its jobs running is going (libdom's cluster drain). Irreversible and
 * idempotent; ADMISSION_REFUSED for a realm that is not retired. */
os64_js_status_t os64_js_realm_close_jobs(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_outcome_t *outcome);
/* Borrowed handle lifetime is unchanged; false for NULL. No engine entry. */
bool os64_js_realm_is_retired(const os64_js_realm_t *realm);

/* Owner-thread, allocation-free safe-point snapshot. OK means the runtime is
 * healthy with no active call, open task/turn, installer, checkpoint or queued
 * microtask or finalization task. BUSY preserves those operations; FAILED_RUNTIME requires root cleanup.
 * Does not run jobs, sample time, reset budgets, latch failures or detach hosts.
 * An aliased active outcome is refused without writing it. Native bindings
 * must also exclude their own dispatch/reaction/provider borrows, and must
 * not enter engine work between this check and the protected cleanup. */
os64_js_status_t os64_js_quiescent(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_outcome_t *outcome);

/* Owner-thread admission snapshot, including inside a parent's callback with
 * queued jobs. Checks slots and a positive caller-measured installation peak
 * plus sibling headroom; does not allocate, execute jobs, change the enclosing
 * budget/outcome or reserve bytes. REALM_LIMIT and ADMISSION_REFUSED are local.
 * Recheck at creation: intervening allocations can invalidate an OK snapshot.
 * This does not guarantee later allocations or system memory availability. */
os64_js_status_t os64_js_realm_preflight(os64_js_runtime_t *runtime, const char *caller_abi,
    size_t required_headroom, os64_js_outcome_t *outcome);
/* Rechecks preflight immediately before the normal realm creation path.
 * Refusal publishes no handle and consumes no slot. Creation/installation
 * allocator failures retain the shared runtime's existing sticky behavior.
 * Hosts choose the reserve for their bindings; this creates the engine realm
 * only, and does not install or publish DOM services. */
os64_js_status_t os64_js_realm_create_with_headroom(os64_js_runtime_t *runtime,
    const char *caller_abi, size_t required_headroom,
    os64_js_realm_t **out, os64_js_outcome_t *outcome);

/* Private installation: stage consumes a stable slot but refuses ordinary
 * execution/host delivery. Keep its objects unexposed until activation.
 * Setup invokes trusted native installation/private bootstrap only; it may
 * not call siblings, external providers, or publish candidate references.
 * Return OK, ADMISSION_REFUSED (local native refusal), or EXCEPTION with a
 * pending engine exception. Engine resource failures remain runtime-wide.
 * Setup borrows an enclosing turn's deadline/job count and preserves sibling
 * queues; standalone setup requires no prior pending turn. Candidate microtasks
 * drain before success; deferred registry cleanup waits for activation and host
 * task selection. Failure discards both candidate lanes, including neutral jobs.
 * Refusal before guard entry leaves the candidate unchanged; failure
 * after entry retires its slot. Native backing cleanup belongs to the caller.
 * Installers use separate outcomes for nested API calls. Activate enables ordinary entry after successful setup; it does
 * not open a new budget or checkpoint siblings. */
typedef os64_js_status_t (*os64_js_realm_setup_fn)(os64_js_realm_t *realm,
    JSContext *context, void *opaque);
os64_js_status_t os64_js_realm_stage(os64_js_runtime_t *runtime, const char *caller_abi,
    size_t required_headroom, os64_js_realm_t **out, os64_js_outcome_t *outcome);
os64_js_status_t os64_js_realm_setup(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_realm_setup_fn installer, void *opaque, os64_js_outcome_t *outcome);
os64_js_status_t os64_js_realm_activate(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_run(os64_js_realm_t *realm,
                                     const void *source, size_t length,
                                     const char *source_name,
                                     os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_run_bytecode(os64_js_realm_t *realm,
    const void *source, size_t length,
    const char *source_name,
    os64_js_bytecode_t *bytecode,
    os64_js_outcome_t *outcome);

/* A classic script's completion value when it is a string, which HTML's
 * "navigate to a javascript: URL" makes a document of. `cap` is the
 * caller's: the most bytes it takes. `kind` says what the run left: GIVEN,
 * the value as UTF-8 in `text` (os64_malloc'd, NUL-terminated after
 * `length` bytes, the caller's to free), each lone surrogate U+FFFD; NONE,
 * no string (the value is another type, or the run threw or failed);
 * TOO_LONG, a string of more than `cap` bytes; NO_MEMORY, a string the
 * engine's memory or os64_malloc could not copy, which fails nothing else
 * (the engine's refusal is taken back off its sticky flags). */
typedef enum {
    OS64_JS_STRING_NONE = 0,
    OS64_JS_STRING_GIVEN,
    OS64_JS_STRING_TOO_LONG,
    OS64_JS_STRING_NO_MEMORY
} os64_js_string_kind_t;
typedef struct {
    size_t cap;                 /* in */
    os64_js_string_kind_t kind; /* out, and the rest */
    char *text;
    size_t length;
} os64_js_string_result_t;
/* os64_js_realm_run, keeping the completion value as `result` says. It is
 * read when the evaluation returns, before the turn's jobs drain, so what a
 * job does later cannot change it. A NULL `result` is BAD_ARGUMENT. */
os64_js_status_t os64_js_realm_run_string(os64_js_realm_t *realm,
    const void *source, size_t length,
    const char *source_name,
    os64_js_string_result_t *result,
    os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_task_begin(os64_js_realm_t *realm, const char *caller_abi,
    const char *source_name, os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_call(os64_js_realm_t *realm, const char *caller_abi,
    JSValue function, JSValue this_value, int argc,
    JSValue *argv, bool *returned_false,
    os64_js_outcome_t *outcome);

/* NULL may detach a failed child's hooks from its fenced recovery prepare
 * callback. Healthy siblings and other active phases retain BUSY. */
os64_js_status_t os64_js_realm_set_script_host(os64_js_realm_t *realm, const char *caller_abi,
    const os64_js_script_host_t *host,
    os64_js_outcome_t *outcome);

bool os64_js_realm_take_rejection(os64_js_realm_t *realm, const char *caller_abi,
                                     JSValue *promise, JSValue *reason, uint32_t *tag);

/* The same failed-child PREPARING exception permits NULL-only native loader
 * detachment; it does not allow installing providers or changing siblings. */
os64_js_status_t os64_js_realm_set_module_loader(os64_js_realm_t *realm, const char *caller_abi,
    const os64_js_module_loader_t *loader,
    os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_module_compile(os64_js_realm_t *realm, const char *caller_abi,
    const void *source, size_t length, const char *name,
    const char *url, os64_js_module_t **module,
    os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_module_compile_bytecode(os64_js_realm_t *realm, const char *caller_abi,
    const void *source, size_t length, const char *name,
    const char *url, os64_js_bytecode_t *bytecode,
    os64_js_module_t **module, os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_module_requests(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_module_t *module,
    void (*each)(void *opaque, const char *specifier),
    void *opaque, os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_module_run(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_module_t *module, os64_js_outcome_t *outcome);

os64_js_module_state_t os64_js_realm_module_state(os64_js_realm_t *realm, os64_js_module_t *module,
    os64_js_outcome_t *failure);

/* BAD_ARGUMENT for a handle owned by another realm; usable after a sticky
 * failure. NULL module succeeds. Legacy release retains fatal misuse checks. */
os64_js_status_t os64_js_realm_module_release(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_module_t *module, os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_install_output(os64_js_realm_t *realm,
    int32_t handle, uint32_t names,
    os64_js_outcome_t *outcome);

os64_js_status_t os64_js_realm_install_intl(os64_js_realm_t *realm, const char *locale,
    os64_js_outcome_t *outcome);

os64_js_status_t os64_js_set_rejection_router(os64_js_runtime_t *runtime, const char *caller_abi,
    const os64_js_rejection_router_t *router,
    os64_js_outcome_t *outcome);

/* WHERE AN ERROR WAS MADE, as the engine took it (JS_GetErrorFrames,
 * patch 0053) and no script can change: the frames written as QuickJS
 * writes a stack, a frame a line, "    at f (file:line:col)", each script
 * under the name it was compiled under. An Error's `stack` is the page's
 * and names scripts by address; this text is the host's.
 *
 * Its form, which a reader may rest on whatever a page named its
 * functions: every frame is one line, ended by a newline, and a byte below
 * 0x20 or 0x7F in a name or file is written as '?' (the text is a C
 * string, so a name or file holding a NUL is written up to it). A
 * script's frame, a host implementation's among them (which a page's
 * `stack` shows as native), is
 * "    at f (file:line:col)", or "    at f (file)" with no line known,
 * and "    at f (<anonymous>)" with no script known; a native one
 * "    at f (native)"; where a compile failed, "    at file:line:col",
 * or the file alone. The function's name is never the end of a line, so
 * the place a reader takes from a line's end is the frame's own. A line
 * with no newline was cut short.
 *
 * False, with `out` empty, for a value holding no frames. *truncated (may
 * be NULL) when the text did not fit, or stopped where the engine could
 * not allocate a name's text, whose exception is discarded. No script
 * runs. */
bool os64_js_error_stack(JSContext *context, JSValue error, char *out, size_t cap, bool *truncated);

/* AN ERROR'S `name` OR `message` AS AN UNCAUGHT REPORT READS IT (Chrome's,
 * CHROME_LIKE.md CL.40), without running page code: the first object on
 * `value`'s prototype chain, `value` first, that has an own property
 * `key`, read as data. *out is that property's value when it is a string,
 * else undefined: when no object has it, when the first that has it holds
 * an accessor (which is not called) or anything but a string, and when
 * the walk reaches a Proxy (whose traps would be page code, and which is
 * not asked). 0, or -1 with the exception pending when the engine cannot
 * allocate or a host's object refuses the read. */
int os64_js_error_field(JSContext *context, JSValue value, const char *key, JSValue *out);

/* AN ERROR'S HEAD as an uncaught report lays it out, from the name and the
 * message os64_js_error_field reads: "name: message", the name alone when
 * the message is empty, the message alone when the name is (an Error with
 * no string name has none). No script runs. False, with `out` empty and
 * the exception discarded, when the engine could not allocate; *truncated
 * (may be NULL) when the text did not fit. */
bool os64_js_error_head(JSContext *context, JSValue error, char *out, size_t cap, bool *truncated);
#endif
