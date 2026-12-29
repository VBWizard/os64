#include "os64/js_engine.h"
#include "os64/js_failure.h"
#include "os64/js_callbacks.h"
#include "os64/js_retention.h"
#include "os64/mem.h"
#include "os64/io.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/fmt.h"
#include "allocator.h"
#include "platform.h"
#include "os64_js_engine_id.h"
#include "../intl/intl.h"
#include "owner_runtime.h"
#include "ledger.h"
#include <limits.h>

#define JS_PUBLIC __attribute__((visibility("default")))

/* A rejected promise nothing handles yet: oldest first on a list, and found
 * by its promise in a table, so a page's thousandth rejection or handler
 * costs what its first did. */
typedef struct Rejection {
    struct Rejection *next, *prev;
    JSValue promise, reason;
    uint32_t tag;           // the script host's answer when it was rejected
    /* A stable slot fits beside tag without growing each pending record.
     * Rejection floods must retain the runtime's existing memory bound. */
    uint32_t realm_index;
} Rejection;

/* Realm slots remain stable through engine finalization. Their enclosing
 * wrapper allocation is reserved against the configured memory ceiling. */
struct os64_js_realm {
    os64_js_runtime_t *runtime;
    JSContext *context;
    os64_js_script_host_t host;
    os64_js_module_loader_t loader;
    os64_js_import_base_t *import_base;
    void *import_base_opaque;
    bool import_base_configured;
    struct os64_js_module *modules;
    JSValue promise_then;
    bool retired; /* eligibility only; contexts and values stay retained */
    /* Retired by its frame's removal (os64_js_realm_retire_removed): its
     * callbacks keep running as promise jobs (job_eligible). Decided when
     * the realm retires and never changed after. */
    bool retired_by_removal;
    /* A retired realm none of whose jobs runs again (os64_js_realm_close_jobs). */
    bool jobs_closed;
    bool failed; /* irreversible executable containment; backing stays charged */
    bool staged, setup_complete;
    JSJobGroup setup_jobs; /* stable until engine teardown releases entries */
    bool hosted, host_configured, loader_configured;
    bool evaluated, output_installed, args_installed, intl_installed;
    unsigned installing;
    int32_t output_handle;
    uint32_t console_depth;
    /* Line mode (os64_js_install_output_lines): `line` gathers what the
     * output writes until a line ends, starting with the prefix, so each
     * line reaches the handle in one write. NULL in the plain mode, which
     * writes each piece as it comes. A host allocation, freed by destroy. */
    char *line;
    size_t line_used, line_prefix;
    bool line_continues;
};

typedef struct SetupCall {
    struct SetupCall *previous;
    os64_js_realm_t *realm;
    os64_js_outcome_t *outcome;
    bool borrowed, inherited, nested, prepared;
    unsigned facility;
    const char *name;
} SetupCall;
typedef struct SettingsCall {
    struct SettingsCall *previous;
    os64_js_realm_t *entry;
    os64_js_outcome_t *outcome;
    os64_js_settings_body_t *body;
    void *opaque;
} SettingsCall;
typedef struct {
    JSOwnerId owner;
    size_t realm_index;
    bool assigned;
} OwnerBinding;
typedef enum { OWNER_CALLBACK_FREE, OWNER_CALLBACK_LIVE,
    OWNER_CALLBACK_QUEUED, OWNER_CALLBACK_CLEARING } OwnerCallbackState;
typedef struct {
    uint64_t serial;
    JSOwnerTicket incumbent;
    JSValue value;
    OwnerCallbackState state;
} OwnerCallback;
typedef struct {
    _Alignas(max_align_t) JSOwnerTickets table;
    uint64_t incarnation;
    size_t requested_bytes, charged_bytes, wrapper_bytes;
    OwnerBinding *bindings;
    OwnerCallback *callbacks;
    size_t callback_capacity, callback_invocations;
    uint64_t callback_serial;
    JSOwnerIncarnationIssuer context_issuer;
    bool callback_cleaning;
} OwnerMetadata;
struct JSOwnerRuntimeScope {
    os64_js_runtime_t *runtime;
    os64_js_realm_t *realm;
    JSOwnerLoan loan;
};
typedef struct {
    uint8_t *byte;
    void (*phase)(bool finishing);
    uint64_t overflows;
    os64_js_task_metrics_t *metrics;
    uint8_t saved[LEDGER_DEPTH + 1];
} ExecutionMarker;
struct os64_js_runtime {
    JSRuntime *engine;
    JSPortAllocator allocator;
    os64_js_limits_t limits;
    os64_js_outcome_t *active_outcome;
    SetupCall *setup_calls;
    os64_js_realm_t *setup_realm;
    SettingsCall *settings_calls;
    union { uint64_t incarnation; OwnerMetadata *metadata; } owner;
    os64_js_realm_t realms[OS64_JS_MAX_REALMS];
    size_t realm_count;
    os64_js_realm_t *turn_owner;
    os64_js_rejection_router_t router;
    Rejection *rejections, *rejections_last;
    /* Promise identity is runtime-wide, including handling from a different
     * realm. Removed slots participate in the growth threshold. */
    Rejection **rejection_table;
    size_t rejection_capacity, rejection_count, rejection_used;
    int64_t deadline, host_error;
    uint64_t jobs, discarded_jobs;
    /* Where the evaluation under way leaves its completion value when it
     * is a string (os64_js_realm_run_string); NULL for every other run. */
    os64_js_string_result_t *string_result;
    os64_js_status_t failure;
    os64_js_limit_t failed_limit;
    os64_js_failure_record_t failure_record;
    const JSJobInfo *failure_job;
    bool failure_records_enabled;
    bool recovery_enabled, interrupt_observation, recovery_finalized;
    os64_js_recovery_state_t recovery_state;
    uint64_t recovery_generation, recovery_final_jobs, recovery_final_discarded;
    JSRecoveryBarrier recovery_barrier;
    os64_js_recovery_host_t recovery_host;
    unsigned cancelled;
    bool active, turn, task, checkpointing, source_truncated, destroying;
    bool ran_jobs, host_settings_enabled, metadata_selected;
    bool finalization_tasks_enabled, browser_jobs_enabled;
    /* The outcome a fast callback form lends the checked form when it must
     * enter a call from an open task (os64_js_query_callback_with_settings). */
    os64_js_outcome_t spare_outcome;
    uint64_t owed_count;
    char source_name[OS64_JS_SOURCE_NAME_CAP];
    /* The ledger (os64_js_ledger_*), NULL while off; samples every
     * ledger_period ticks once ledger_profile, the last at ledger_sampled. */
    ledger_t *ledger;
    bool ledger_profile, ledger_entered;
    unsigned observer_depth;
    uint64_t ledger_period, ledger_sampled, ledger_since;
    ExecutionMarker *marker;
};

uint64_t js_owner_runtime_incarnation(const os64_js_runtime_t *runtime)
{
    if (runtime == NULL) return 0;
    return runtime->metadata_selected ? runtime->owner.metadata->incarnation : runtime->owner.incarnation;
}

bool js_owner_runtime_metadata(const os64_js_runtime_t *runtime, JSOwnerRuntimeMetadata *out)
{
    if (!runtime || !out || !runtime->metadata_selected) return false;
    const OwnerMetadata *metadata = runtime->owner.metadata;
    JSOwnerSummary summary;
    if (js_owner_summary(&metadata->table, metadata->incarnation, &summary) != JS_OWNER_OK)
        jsport_fatal("owner metadata identity", __FILE__, __LINE__);
    size_t assigned = 0;
    for (size_t i = 0; i < metadata->table._limits.owners; i++) assigned += metadata->bindings[i].assigned;
    *out = (JSOwnerRuntimeMetadata){metadata->incarnation, metadata->table._limits, summary,
        metadata->requested_bytes, metadata->charged_bytes, metadata->wrapper_bytes,
        runtime->allocator.allocation_limit, assigned, summary.owners - assigned};
    return true;
}

/* The map is charged in the selected arena. A consumed reservation keeps
 * its ID even if construction never assigns a usable realm. */
static bool owner_metadata_size(JSOwnerLimits limits, size_t callbacks,
    size_t *bytes, size_t *pool_offset, size_t *callback_offset)
{
    size_t pool;
    if (js_owner_tickets_size(limits, &pool) != JS_OWNER_OK ||
        limits.owners > (SIZE_MAX - sizeof(OwnerMetadata)) / sizeof(OwnerBinding)) return false;
    size_t prefix = sizeof(OwnerMetadata) + limits.owners * sizeof(OwnerBinding);
    size_t remainder = prefix % _Alignof(max_align_t);
    size_t padding = remainder ? _Alignof(max_align_t) - remainder : 0;
    if (padding > SIZE_MAX - prefix) return false;
    prefix += padding;
    *callback_offset = prefix;
    if (callbacks > (SIZE_MAX - prefix) / sizeof(OwnerCallback)) return false;
    prefix += callbacks * sizeof(OwnerCallback);
    remainder = prefix % _Alignof(max_align_t);
    padding = remainder ? _Alignof(max_align_t) - remainder : 0;
    if (padding > SIZE_MAX - prefix) return false;
    prefix += padding;
    if (pool > SIZE_MAX - prefix) return false;
    *pool_offset = prefix;
    *bytes = prefix + pool;
    return true;
}
static bool owner_callback_cleanup_active(const os64_js_runtime_t *runtime)
{
    return runtime && runtime->metadata_selected && runtime->owner.metadata->callback_cleaning;
}
static void owner_legacy_escape(os64_js_runtime_t *runtime)
{
    if (runtime && runtime->metadata_selected)
        js_owner_note_unknown_escape(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation);
}
static OwnerBinding *owner_binding(const os64_js_runtime_t *runtime, JSOwnerId owner)
{
    if (!runtime || !runtime->metadata_selected) return NULL;
    OwnerMetadata *metadata = runtime->owner.metadata;
    for (size_t i = 0; i < metadata->table._limits.owners; i++) {
        OwnerBinding *binding = &metadata->bindings[i];
        if (binding->owner.incarnation == owner.incarnation && binding->owner.serial == owner.serial)
            return binding;
    }
    return NULL;
}
static OwnerBinding *owner_realm_binding(const os64_js_runtime_t *runtime, const os64_js_realm_t *realm)
{
    if (!runtime || !runtime->metadata_selected) return NULL;
    OwnerMetadata *metadata = runtime->owner.metadata;
    for (size_t i = 0; i < metadata->table._limits.owners; i++) {
        OwnerBinding *binding = &metadata->bindings[i];
        if (binding->assigned && binding->realm_index < runtime->realm_count &&
            &runtime->realms[binding->realm_index] == realm) return binding;
    }
    return NULL;
}
static JSOwnerStatus owner_reserve_realm(os64_js_runtime_t *runtime, size_t realm_index,
    JSOwnerTicket *ticket, OwnerBinding **out)
{
    OwnerMetadata *metadata = runtime->owner.metadata;
    size_t at = 0;
    while (at < metadata->table._limits.owners && metadata->bindings[at].owner.serial) at++;
    if (at == metadata->table._limits.owners) return JS_OWNER_CAPACITY;
    JSOwnerId id;
    JSOwnerStatus result;
    if (ticket) {
        result = js_owner_ticket_create(&metadata->table, metadata->incarnation, ticket);
        if (result != JS_OWNER_OK) return result;
        id = ticket->owner;
    } else {
        result = js_owner_reserve(&metadata->table, metadata->incarnation, &id);
        if (result != JS_OWNER_OK) return result;
    }
    metadata->bindings[at] = (OwnerBinding){.owner=id, .realm_index=realm_index};
    *out = &metadata->bindings[at];
    return JS_OWNER_OK;
}
static JSOwnerStatus owner_ticket_realm(const os64_js_runtime_t *runtime, JSOwnerTicket ticket,
    os64_js_realm_t **out)
{
    if (!runtime || !runtime->metadata_selected) return JS_OWNER_INVALID;
    OwnerMetadata *metadata = runtime->owner.metadata;
    JSOwnerId id;
    JSOwnerStatus result = js_owner_ticket_resolve(&metadata->table, metadata->incarnation, ticket, &id);
    if (result != JS_OWNER_OK) return result;
    OwnerBinding *binding = owner_binding(runtime, id);
    if (!binding || !binding->assigned || binding->realm_index >= runtime->realm_count) return JS_OWNER_STALE;
    *out = (os64_js_realm_t *)&runtime->realms[binding->realm_index];
    return JS_OWNER_OK;
}

/* What the engine still counted given out once it had freed everything
 * (patch 0068's report), after a teardown whose leak report is clean. The
 * suites build with OS64_JS_TEARDOWN_CHECK and stop on a remainder: a
 * count gone wrong, or, where blocks are not tracked, a value or string
 * the embedder never freed. A shipped program carries on, since those
 * bytes are not worth a crash at a page's close. */
static void teardown_checked(const JSPortAllocator *allocator)
{
#ifdef OS64_JS_TEARDOWN_CHECK
    if (allocator->engine_left_at_teardown != 0)
        jsport_fatal("engine blocks still counted at runtime teardown", __FILE__, __LINE__);
#else
    (void)allocator;
#endif
}

static os64_js_realm_t *primary(os64_js_runtime_t *runtime)
{
    return runtime != NULL ? &runtime->realms[0] : NULL;
}

static os64_js_realm_t *realm_for_context(os64_js_runtime_t *runtime, JSContext *context)
{
    for (size_t i = 0; i < runtime->realm_count; i++)
        if (runtime->realms[i].context == context) return &runtime->realms[i];
    return NULL;
}

static bool realm_member(os64_js_runtime_t *runtime, const os64_js_realm_t *realm)
{
    for (size_t i = 0; i < runtime->realm_count; i++)
        if (&runtime->realms[i] == realm) return true;
    return false;
}

JSOwnerStatus js_owner_runtime_primary_ticket(os64_js_runtime_t *runtime, JSOwnerTicket *out)
{
    if (!runtime || !runtime->metadata_selected || runtime->destroying || !out) return JS_OWNER_INVALID;
    OwnerBinding *binding = owner_realm_binding(runtime, primary(runtime));
    if (!binding) return JS_OWNER_STALE;
    return js_owner_ticket_open(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
        binding->owner, out);
}
JSOwnerStatus js_owner_runtime_realm_ticket(os64_js_runtime_t *runtime,
    const os64_js_realm_t *realm, JSOwnerTicket *out)
{
    if (!runtime || !runtime->metadata_selected || runtime->destroying || !out) return JS_OWNER_INVALID;
    OwnerBinding *binding = owner_realm_binding(runtime, realm);
    if (!binding) return JS_OWNER_STALE;
    owner_legacy_escape(runtime);
    return js_owner_ticket_open(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
        binding->owner, out);
}
JSOwnerStatus js_owner_runtime_duplicate(os64_js_runtime_t *runtime, JSOwnerTicket ticket, JSOwnerTicket *out)
{
    if (!runtime || !runtime->metadata_selected || runtime->destroying) return JS_OWNER_INVALID;
    return js_owner_ticket_duplicate(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation, ticket, out);
}
JSOwnerStatus js_owner_runtime_close(os64_js_runtime_t *runtime, JSOwnerTicket ticket)
{
    if (!runtime || !runtime->metadata_selected) return JS_OWNER_INVALID;
    return js_owner_ticket_close(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation, ticket);
}
JSOwnerStatus js_owner_runtime_owner(const os64_js_runtime_t *runtime, JSOwnerTicket ticket,
    JSOwnerRealmSnapshot *out)
{
    if (!out) return JS_OWNER_INVALID;
    os64_js_realm_t *realm;
    JSOwnerStatus result = owner_ticket_realm(runtime, ticket, &realm);
    if (result != JS_OWNER_OK) return result;
    *out = (JSOwnerRealmSnapshot){ticket.owner, realm == &runtime->realms[0],
        realm->staged, realm->retired, realm->failed};
    return JS_OWNER_OK;
}

JSOwnerStatus js_owner_runtime_owner_snapshot(const os64_js_runtime_t *runtime, JSOwnerId owner,
    JSOwnerRealmSnapshot *out)
{
    if (!out || !owner.incarnation || !owner.serial) return JS_OWNER_INVALID;
    OwnerBinding *binding = owner_binding(runtime, owner);
    if (!binding || !binding->assigned || binding->realm_index >= runtime->realm_count) return JS_OWNER_STALE;
    const os64_js_realm_t *realm = &runtime->realms[binding->realm_index];
    *out = (JSOwnerRealmSnapshot){owner, binding->realm_index == 0,
        realm->staged, realm->retired, realm->failed};
    return JS_OWNER_OK;
}

JSOwnerStatus js_owner_runtime_context_id(os64_js_runtime_t *runtime, JSOwnerContextId *out)
{
    if (!runtime || !runtime->metadata_selected || runtime->destroying || !out) return JS_OWNER_INVALID;
    OwnerMetadata *metadata = runtime->owner.metadata;
    uint64_t serial;
    JSOwnerStatus result = js_owner_incarnation_reserve(&metadata->context_issuer, &serial);
    if (result != JS_OWNER_OK) return result;
    *out = (JSOwnerContextId){metadata->incarnation, serial};
    return JS_OWNER_OK;
}

/* CFunctionData callbacks receive their caller's context in QuickJS. Keep
 * the service owner's stable slot in function data instead of inferring it
 * from that context when a method or promise resolver crosses realms. */
static os64_js_realm_t *data_realm(JSContext *context, JSValue slot)
{
    os64_js_runtime_t *runtime = JS_GetRuntimeOpaque(JS_GetRuntime(context));
    int32_t index = JS_VALUE_GET_INT(slot);
    if (JS_VALUE_GET_TAG(slot) != JS_TAG_INT || index < 0 ||
        (size_t)index >= runtime->realm_count)
        jsport_fatal("native service realm slot", __FILE__, __LINE__);
    return &runtime->realms[index];
}

/* A module the host compiled: a reference of its own to the engine's
 * module, and once run, its evaluation's promise; a rejection of that
 * promise is the module's failure, kept here as its outcome rather than
 * judged as an unhandled rejection (HTML reports it as an error). A failure
 * after its run returned is `owed` (its place among the owed, from 1; 0
 * when nothing is owed): no call of its own carries it, so the call whose
 * jobs surfaced it does (module_owed_fold). */
struct os64_js_module {
    struct os64_js_module *next, *prev;
    JSValue module, promise;
    os64_js_realm_t *realm;
    bool run, rejected;
    uint64_t owed;
    os64_js_outcome_t failure;
};

static bool outcome_in_use(const os64_js_runtime_t *runtime, const os64_js_outcome_t *out)
{
    if (runtime == NULL) return false;
    if (runtime->active_outcome == out) return true;
    for (const SetupCall *c = runtime->setup_calls; c != NULL; c = c->previous)
        if (c->outcome == out) return true;
    for (const SettingsCall *c = runtime->settings_calls; c != NULL; c = c->previous)
        if (c->outcome == out) return true;
    return false;
}

static unsigned class_lock;

static bool copy_text(char *destination, size_t capacity, const char *source)
{
    size_t n = 0;
    if (source != NULL)
        while (n + 1 < capacity && source[n] != 0) {
            destination[n] = source[n];
            n++;
        }
    destination[n] = 0;
    return source != NULL && source[n] != 0;
}

static os64_js_status_t status(os64_js_outcome_t *out, os64_js_status_t value,
                                const char *message)
{
    out->status = value;
    if (message != NULL)
        out->diagnostic_truncated |= copy_text(out->message, sizeof(out->message), message);
    return value;
}

#include "failure.inc"

static void latch(os64_js_runtime_t *runtime, os64_js_status_t value,
                  os64_js_limit_t limit, int64_t error)
{
    if (runtime->failure == OS64_JS_OK) {
        runtime->failure = value;
        runtime->failed_limit = limit;
        runtime->host_error = error;
        if (runtime->failure_records_enabled) failure_capture(runtime, value, limit, error);
        if (runtime->recovery_enabled) {
            runtime->recovery_finalized = false;
            runtime->recovery_final_jobs = runtime->recovery_final_discarded = 0;
            if (runtime->recovery_generation == UINT64_MAX) {
                runtime->recovery_state = OS64_JS_RECOVERY_GLOBAL;
            } else {
                runtime->recovery_generation++;
                runtime->recovery_state = recovery_capture_eligible(runtime)
                    ? OS64_JS_RECOVERY_ABORTED : OS64_JS_RECOVERY_GLOBAL;
            }
        }
    }
    if (runtime->failure_records_enabled &&
        !(value == OS64_JS_LIMIT && limit == OS64_JS_LIMIT_EXECUTION) &&
        runtime->failure_record.global.status == OS64_JS_OK)
        runtime->failure_record.global = (os64_js_failure_cause_t){value, limit, error};
    if (runtime->recovery_enabled && runtime->failure_record.global.status != OS64_JS_OK)
        runtime->recovery_state = OS64_JS_RECOVERY_GLOBAL;
}

/* Latches the verdicts that need no clock, cancellation and the allocator's
 * failures; true when the runtime has failed. */
static bool observe_sticky(os64_js_runtime_t *runtime)
{
    if (__atomic_load_n(&runtime->cancelled, __ATOMIC_ACQUIRE))
        latch(runtime, OS64_JS_CANCELLED, OS64_JS_LIMIT_NONE, 0);
    if (runtime->allocator.failures & JSPORT_ALLOC_LIMIT)
        latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_MEMORY, 0);
    if (runtime->allocator.failures & JSPORT_ALLOC_OOM)
        latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, 0);
    return runtime->failure != OS64_JS_OK;
}

/* An interrupt or allocator refusal is sticky even if script catches the
 * engine's exception. The host observes the structured verdict on return. */
static bool observe(os64_js_runtime_t *runtime)
{
    observe_sticky(runtime);
    /* A diagnostic runtime keeps observing global health after a timeout;
     * the original terminal verdict and deadline are never replaced. */
    bool after_timeout = runtime->failure != OS64_JS_OK && runtime->failure_records_enabled &&
        runtime->failure_record.original.status == OS64_JS_LIMIT &&
        runtime->failure_record.original.limit == OS64_JS_LIMIT_EXECUTION &&
        runtime->failure_record.global.status == OS64_JS_OK;
    if ((runtime->failure == OS64_JS_OK && runtime->turn) || after_timeout) {
        int64_t now = os64_micros();
        if (now < 0)
            latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, now);
        else if (runtime->failure == OS64_JS_OK && now >= runtime->deadline)
            latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_EXECUTION, 0);
    }
    return runtime->failure != OS64_JS_OK;
}

/* The engine's hooks (patch 0045) and runtime activation serve the
 * execution marker and the ledger independently. The ledger also times
 * compiles. A marker alone needs no clock. The engine closes each bracket
 * with the hooks that opened it, even if the ledger was disabled inside. */
JS_PUBLIC uint64_t os64_js_ledger_now(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

/* A host task can alternate listeners and checkpoints. Report the
 * admitted boundary each time so the next listener resumes callback time. */
static void marker_phase(os64_js_runtime_t *runtime, bool finishing)
{
    if (runtime->marker != NULL && runtime->marker->phase != NULL)
        runtime->marker->phase(finishing);
}

static inline os64_js_task_metrics_t *dispatch_metrics(os64_js_runtime_t *runtime)
{
    os64_js_task_metrics_t *m = runtime->marker ? runtime->marker->metrics : NULL;
    return m && m->active ? m : NULL;
}

/* Track shared hook nesting even with just the ledger attached. A raw
 * JS_Call can open brackets outside a runtime activation. Do not attach
 * either observer partway through one. The extra saved byte restores the
 * enclosing category after the entire overflow region unwinds. */
static void marker_push(os64_js_runtime_t *runtime, uint8_t category)
{
    unsigned at = runtime->observer_depth++;
    ExecutionMarker *marker = runtime->marker;
    if (marker == NULL) return;
    if (at >= LEDGER_DEPTH) {
        marker->overflows++;
        if (at > LEDGER_DEPTH) return;
        category = OS64_JS_MARK_UNKNOWN;
    }
    marker->saved[at] = __atomic_load_n(marker->byte, __ATOMIC_RELAXED);
    __atomic_store_n(marker->byte, category, __ATOMIC_RELAXED);
}

static void marker_pop(os64_js_runtime_t *runtime)
{
    unsigned at = --runtime->observer_depth;
    ExecutionMarker *marker = runtime->marker;
    if (marker != NULL && at <= LEDGER_DEPTH)
        __atomic_store_n(marker->byte, marker->saved[at], __ATOMIC_RELAXED);
}

static void ledger_native_enter(void *opaque, JSCFunctionData *function, int magic)
{
    os64_js_runtime_t *runtime = opaque;
    marker_push(runtime, OS64_JS_MARK_NATIVE);
    if (runtime->ledger != NULL)
        ledger_push(runtime->ledger, LEDGER_NATIVE, os64_js_ledger_now(), (const void *)function, magic);
}

static void ledger_script_enter(void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    marker_push(runtime, OS64_JS_MARK_ENGINE);
    if (runtime->ledger != NULL)
        ledger_push(runtime->ledger, LEDGER_ENGINE, os64_js_ledger_now(), NULL, 0);
}

static void ledger_collector_enter(void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    marker_push(runtime, OS64_JS_MARK_GC);
    if (runtime->ledger != NULL)
        ledger_push(runtime->ledger, LEDGER_COLLECTOR, os64_js_ledger_now(), NULL, 0);
}

static void ledger_leave(void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    marker_pop(runtime);
    if (runtime->ledger != NULL)
        ledger_pop(runtime->ledger, os64_js_ledger_now());
}

static const JSLedgerHooks ledger_hooks = {
    ledger_native_enter, ledger_leave, ledger_script_enter, ledger_leave,
    ledger_collector_enter, ledger_leave,
};

/* A frame the runtime itself opens (a compile); nothing while off. */
static void ledger_begin(os64_js_runtime_t *runtime, ledger_kind_t kind)
{
    if (runtime != NULL && runtime->ledger != NULL)
        ledger_push(runtime->ledger, kind, os64_js_ledger_now(), NULL, 0);
}

static void ledger_end(os64_js_runtime_t *runtime)
{
    if (runtime != NULL && runtime->ledger != NULL)
        ledger_pop(runtime->ledger, os64_js_ledger_now());
}

/* The runtime's own ENGINE frame, from the moment a call makes it active
 * (enter) to the moment it is not: so script time is the runtime's time,
 * the host's own work around a call is not, and "a frame is open" means
 * "script is running". A ledger cannot be started during a call
 * (os64_js_ledger_enable); one disabled during a call has nothing to close. */
static void ledger_activate(os64_js_runtime_t *runtime)
{
    if (runtime->marker != NULL) marker_push(runtime, OS64_JS_MARK_ENGINE);
    if (runtime->ledger != NULL && !runtime->ledger_entered) {
        ledger_push(runtime->ledger, LEDGER_ENGINE, os64_js_ledger_now(), NULL, 0);
        runtime->ledger_entered = true;
    }
}

static void ledger_deactivate(os64_js_runtime_t *runtime)
{
    if (runtime->marker != NULL) marker_pop(runtime);
    if (runtime->ledger_entered && runtime->ledger != NULL)
        ledger_pop(runtime->ledger, os64_js_ledger_now());
    runtime->ledger_entered = false;
}

static void ledger_place_of(const JSFrameLocation *from, ledger_place_t *to)
{
    to->function = from->function;
    os64_strcopy(to->name, sizeof(to->name), from->name);
    os64_strcopy(to->file, sizeof(to->file), from->file);
    to->line = from->line;
    to->column = from->column;
}

/* The profile's sample, from the interrupt handler, which the engine calls
 * when it polls (the interpreter, the regular expression matcher, a few long
 * builtins and each call's entry): the running function and its caller,
 * once a period has passed since the last; outside bytecode the innermost
 * frame is "[native]". */
static void ledger_profile_sample(os64_js_runtime_t *runtime)
{
    uint64_t now = os64_js_ledger_now();
    if (now - runtime->ledger_sampled < runtime->ledger_period || runtime->realm_count == 0)
        return;
    runtime->ledger_sampled = now;
    JSFrameLocation at, caller;
    ledger_place_t here = {0}, from = {0};
    os64_js_task_metrics_t *m = dispatch_metrics(runtime);
    if (m) {
        m->polls++;
        if (m->in_job) m->job_polls++;
    }
    if (!JS_GetFrameLocation(runtime->realms[0].context, 0, &at)) {
        if (m) m->other++;
        return;
    }
    ledger_place_of(&at, &here);
    if (JS_GetFrameLocation(runtime->realms[0].context, 1, &caller))
        ledger_place_of(&caller, &from);
    ledger_sample_t *row = ledger_sample(runtime->ledger, now, &here, &from);
    if (!m) return;
    // Classify ENGINE polls by the profiler's existing frame identity.
    // A C frame can also be an unmarked host operation.
    ledger_t *l = runtime->ledger;
    if (!l->depth || l->depth > LEDGER_DEPTH || l->stack[l->depth - 1].kind != LEDGER_ENGINE) {
        m->other++;
    } else if (!here.function) {
        m->c_frame++;
    } else {
        m->bytecode++;
        if (!row || !m->serial) {
            m->missed++;
            return;
        }
        if (row->dispatch != m->serial) {
            row->dispatch = m->serial;
            row->hits = 0;
        }
        if (++row->hits > m->hottest_pair) m->hottest_pair = row->hits;
    }
}

static int interrupt(JSRuntime *engine, void *opaque)
{
    (void)engine;
    os64_js_runtime_t *runtime = opaque;
    if (runtime->ledger != NULL && runtime->ledger_profile)
        ledger_profile_sample(runtime);
    bool previous = runtime->interrupt_observation;
    runtime->interrupt_observation = true;
    int result = observe(runtime);
    runtime->interrupt_observation = previous;
    return result;
}

/* The table's removed slot: no Rejection lives at this address. */
static Rejection rejection_removed;

static size_t rejection_slot(const os64_js_runtime_t *runtime, const void *promise)
{
    uint64_t key = (uint64_t)(uintptr_t)promise * 0x9E3779B97F4A7C15ull;
    return (size_t)(key >> 32) & (runtime->rejection_capacity - 1);
}

static Rejection **rejection_place(os64_js_runtime_t *runtime, const void *promise)
{
    if (runtime->rejection_capacity == 0) return NULL;
    for (size_t at = rejection_slot(runtime, promise);; at = (at + 1) & (runtime->rejection_capacity - 1)) {
        Rejection *item = runtime->rejection_table[at];
        if (item == NULL) return NULL;
        if (item != &rejection_removed && JS_VALUE_GET_PTR(item->promise) == promise)
            return &runtime->rejection_table[at];
    }
}

/* Room for one more, keeping the table at most half full of live and
 * removed slots; a growth rebuilds it from the list. False when the engine
 * would not give the memory (the rejection then goes untracked). */
static bool rejection_room(os64_js_runtime_t *runtime)
{
    if ((runtime->rejection_used + 1) * 2 <= runtime->rejection_capacity) return true;
    size_t capacity = 16;
    while (capacity < (runtime->rejection_count + 1) * 4) capacity *= 2;
    Rejection **table = js_mallocz_rt(runtime->engine, capacity * sizeof(*table));
    if (table == NULL) return false;
    js_free_rt(runtime->engine, runtime->rejection_table);
    runtime->rejection_table = table;
    runtime->rejection_capacity = capacity;
    runtime->rejection_used = runtime->rejection_count;
    for (Rejection *item = runtime->rejections; item != NULL; item = item->next) {
        size_t at = rejection_slot(runtime, JS_VALUE_GET_PTR(item->promise));
        while (table[at] != NULL) at = (at + 1) & (capacity - 1);
        table[at] = item;
    }
    return true;
}

/* Off the list and out of the table; its references are the caller's. */
static void rejection_unlink(os64_js_runtime_t *runtime, Rejection **place)
{
    Rejection *item = *place;
    *place = &rejection_removed;
    runtime->rejection_count--;
    if (item->prev != NULL) item->prev->next = item->next;
    else runtime->rejections = item->next;
    if (item->next != NULL) item->next->prev = item->prev;
    else runtime->rejections_last = item->prev;
}

static void clear_rejections(os64_js_runtime_t *runtime)
{
    while (runtime->rejections != NULL) {
        Rejection *item = runtime->rejections;
        runtime->rejections = item->next;
        JS_FreeValueRT(runtime->engine, item->promise);
        JS_FreeValueRT(runtime->engine, item->reason);
        js_free_rt(runtime->engine, item);
    }
    runtime->rejections_last = NULL;
    js_free_rt(runtime->engine, runtime->rejection_table);
    runtime->rejection_table = NULL;
    runtime->rejection_capacity = runtime->rejection_count = runtime->rejection_used = 0;
}

static char *module_normalize(JSContext *context, const char *base, const char *specifier, void *opaque);
static JSModuleDef *module_load(JSContext *context, const char *name, void *opaque);
static void module_free(os64_js_runtime_t *runtime, struct os64_js_module *module);
static void caught(os64_js_runtime_t *runtime, JSContext *context, JSValueConst error);
static void discard_exception(JSContext *context);
static int error_fields(JSContext *context, JSValueConst error, JSValue fields[3]);
static void rejection_diagnostic(os64_js_runtime_t *runtime, JSContext *context, JSValueConst value,
                                 os64_js_outcome_t *out);

/* The handle whose evaluation `promise` is, or NULL. */
static struct os64_js_module *module_of(os64_js_realm_t *realm, JSValueConst promise)
{
    for (struct os64_js_module *m = realm->modules; m != NULL; m = m->next)
        if (m->run && JS_VALUE_GET_TAG(m->promise) == JS_TAG_OBJECT &&
            JS_VALUE_GET_PTR(m->promise) == JS_VALUE_GET_PTR(promise))
            return m;
    return NULL;
}

/* A module's evaluation rejected: its failure, kept for os64_js_module_state
 * under the module's name and reported as an exception (the script host's
 * `exception`), which is what HTML does with a module script's error; one
 * that comes after the run returned is `owed` to a later call's outcome.
 * Runs no script. */
static void module_failed(os64_js_runtime_t *runtime, JSContext *context,
                          struct os64_js_module *module, JSValueConst reason, bool owed)
{
    if (module->rejected) return;
    module->rejected = true;
    module->owed = owed ? ++runtime->owed_count : 0;
    os64_memset(&module->failure, 0, sizeof(module->failure));
    module->failure.status = OS64_JS_EXCEPTION;
    rejection_diagnostic(runtime, context, reason, &module->failure);
    JSAtom name = JS_GetModuleName(context, JS_VALUE_GET_PTR(module->module));
    const char *text = name != JS_ATOM_NULL ? JS_AtomToCString(context, name) : NULL;
    if (text != NULL) {
        module->failure.diagnostic_truncated |=
            copy_text(module->failure.source_name, sizeof(module->failure.source_name), text);
        JS_FreeCString(context, text);
    } else if (name != JS_ATOM_NULL) discard_exception(context);
    JS_FreeAtom(context, name);
    // Its fallback names an unhandled rejection, which this is not.
    if (os64_strcmp(module->failure.message, "unhandled Promise rejection") == 0)
        copy_text(module->failure.message, sizeof(module->failure.message), "module evaluation failed");
    caught(runtime, module->realm->context, reason);
}

/* Promise.prototype.then from a context no script has run in yet; undefined
 * when it cannot be read (no memory). */
static JSValue intrinsic_then(JSContext *context)
{
    JSValue global = JS_GetGlobalObject(context);
    JSValue constructor = JS_GetPropertyStr(context, global, "Promise");
    JSValue prototype = JS_IsException(constructor) ? JS_EXCEPTION
                                                    : JS_GetPropertyStr(context, constructor, "prototype");
    JSValue then = JS_IsException(prototype) ? JS_EXCEPTION : JS_GetPropertyStr(context, prototype, "then");
    JS_FreeValue(context, prototype);
    JS_FreeValue(context, constructor);
    JS_FreeValue(context, global);
    if (JS_IsException(then)) {
        discard_exception(context);
        return JS_UNDEFINED;
    }
    if (!JS_IsFunction(context, then)) {
        JS_FreeValue(context, then);
        return JS_UNDEFINED;
    }
    return then;
}

/* A watched evaluation rejected (module_watch); its promise is the
 * function's data, and a handle released since finds none. */
static JSValue module_rejected(JSContext *context, JSValueConst self, int argc, JSValueConst *argv,
                               int magic, JSValue *data)
{
    (void)self; (void)magic;
    os64_js_realm_t *realm = data_realm(context, data[1]);
    os64_js_runtime_t *runtime = realm->runtime;
    struct os64_js_module *module = module_of(realm, data[0]);
    if (module != NULL) module_failed(runtime, realm->context, module, argc > 0 ? argv[0] : JS_UNDEFINED, true);
    return JS_UNDEFINED;
}

/* A module still evaluating when its evaluation returns is watched, inside
 * its run's settings scope (module_body), with a
 * rejection handler of libjs's own, through the engine's own `then`, so its
 * failure is heard whatever else handles the promise: an import() of the
 * module puts a handler on it too, and then the tracker never hears it.
 * `then` reads the promise's `constructor` and that constructor's species,
 * which a page can replace, and so could run the page's code here, or
 * throw and leave the module unwatched. The evaluation's promise is the
 * engine's own and no script ever holds it (an import() is answered with a
 * promise of its own), so it is given an own `constructor` of undefined
 * first, which makes `then` take the realm's Promise and ask the page
 * nothing. (A refused allocation here ends the runtime, as one anywhere
 * does.) */
static void module_watch(os64_js_realm_t *realm, JSValueConst promise)
{
    JSContext *context = realm->context;
    if (JS_DefinePropertyValueStr(context, promise, "constructor", JS_UNDEFINED, JS_PROP_CONFIGURABLE) < 0) {
        discard_exception(context);
        return;
    }
    JSValue data[2] = {promise, JS_NewInt32(context, (int32_t)(realm - realm->runtime->realms))};
    JSValue heard = JS_NewCFunctionData(context, module_rejected, 1, 0, 2, data);
    if (JS_IsException(heard)) {
        discard_exception(context);
        return;
    }
    JSValueConst args[2] = {JS_UNDEFINED, heard};
    JSValue derived = JS_Call(context, realm->promise_then, promise, 2, args);
    if (JS_IsException(derived)) discard_exception(context);
    JS_FreeValue(context, derived);
    JS_FreeValue(context, heard);
}

/* An owed failure (module_failed) is the outcome of the call whose jobs
 * surfaced it, the first of them while that outcome is still OK; another
 * waits for the next call that runs jobs or checkpoints (never a task's
 * begin, whose outcome decides whether the task runs at all), so each is
 * reported once, under its module's name. The host's exception hook heard
 * it when it failed (a page's window error event comes from there); this
 * is the report a host keeps. */
static void module_owed_fold(os64_js_runtime_t *runtime, os64_js_outcome_t *out)
{
    if (out->status != OS64_JS_OK) return;
    struct os64_js_module *first = NULL;
    for (size_t r = 0; r < runtime->realm_count; r++)
      for (struct os64_js_module *m = runtime->realms[r].modules; m != NULL; m = m->next)
        if (!runtime->realms[r].retired && m->owed != 0 && (first == NULL || m->owed < first->owed)) first = m;
    if (first == NULL) return;
    first->owed = 0;
    out->status = OS64_JS_EXCEPTION;
    out->line = first->failure.line;
    out->column = first->failure.column;
    out->diagnostic_truncated |= first->failure.diagnostic_truncated;
    copy_text(out->message, sizeof(out->message), first->failure.message);
    copy_text(out->stack_trace, sizeof(out->stack_trace), first->failure.stack_trace);
    copy_text(out->source_name, sizeof(out->source_name), first->failure.source_name);
}

/* The engine's tracker: a promise rejected with no handler, or a handler
 * added to one. A handler for a promise this table no longer holds, which a
 * host claimed, is the host's to hear of. A module's
 * evaluation never comes here as one: one that fails at once is taken back
 * by os64_js_module_run as the module's failure, and one still pending is
 * watched (module_watch), so it has a handler. */
static void rejection(JSContext *context, JSValueConst promise,
                      JSValueConst reason, JS_BOOL handled, void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    if (observe(runtime)) return;
    Rejection **place = rejection_place(runtime, JS_VALUE_GET_PTR(promise));
    if (place != NULL) {
        if (handled) {
            Rejection *item = *place;
            rejection_unlink(runtime, place);
            JS_FreeValueRT(runtime->engine, item->promise);
            JS_FreeValueRT(runtime->engine, item->reason);
            js_free_rt(runtime->engine, item);
        }
        return;
    }
    os64_js_realm_t *realm = realm_for_context(runtime, context);
    if (realm != NULL && !realm->staged && runtime->router.select != NULL) {
        owner_legacy_escape(runtime);
        realm = runtime->router.select(runtime->router.opaque, context, promise, handled);
    }
    if (observe(runtime) || realm == NULL) return;
    if (!realm_member(runtime, realm)) {
        latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, 0);
        return;
    }
    if (realm->retired) return;
    if (handled) {
        if (!realm->staged && realm->hosted && realm->host.handled != NULL) {
            owner_legacy_escape(runtime);
            realm->host.handled(realm->host.opaque, context, promise);
        }
        return;
    }
    if (!rejection_room(runtime)) return;
    Rejection *item = js_malloc_rt(runtime->engine, sizeof(*item));
    if (item == NULL) return;
    *item = (Rejection){.realm_index = (uint32_t)(realm - runtime->realms),
                        .promise = JS_DupValue(context, promise),
                        .reason = JS_DupValue(context, reason),
                        .prev = runtime->rejections_last};
    if (runtime->rejections_last != NULL) runtime->rejections_last->next = item;
    else runtime->rejections = item;
    runtime->rejections_last = item;
    size_t at = rejection_slot(runtime, JS_VALUE_GET_PTR(promise));
    while (runtime->rejection_table[at] != NULL && runtime->rejection_table[at] != &rejection_removed)
        at = (at + 1) & (runtime->rejection_capacity - 1);
    if (runtime->rejection_table[at] == NULL) runtime->rejection_used++;
    runtime->rejection_table[at] = item;
    runtime->rejection_count++;
    /* Asked now, while the script that rejected may still be on the stack;
     * kept with the rejection for the host that takes it. */
    if (!realm->staged && realm->hosted && realm->host.rejected != NULL) {
        owner_legacy_escape(runtime);
        item->tag = realm->host.rejected(realm->host.opaque, context, promise);
    }
}

/* An exception the wrapper caught, for a host that reports script failures
 * itself; never one a sticky failure threw. */
static void caught(os64_js_runtime_t *runtime, JSContext *context, JSValueConst error)
{
    os64_js_realm_t *realm = realm_for_context(runtime, context);
    if (realm == NULL) jsport_fatal("exception context membership", __FILE__, __LINE__);
    if (!realm->retired && !realm->staged && realm->hosted && realm->host.exception != NULL && !observe(runtime)) {
        owner_legacy_escape(runtime);
        realm->host.exception(realm->host.opaque, context, error);
    }
}

static void discard_exception(JSContext *context)
{
    JSValue secondary = JS_GetException(context);
    JS_FreeValue(context, secondary);
}

/* Appends a frame's line at *at: each of `parts` (NULL ends them), then
 * the newline that ends it; false once one did not fit, leaving what did.
 * A byte of a part below 0x20, and 0x7F, is written as '?': a function's
 * name is the page's to write, and a line break in one would make a frame
 * two lines, the first of them in any place it liked. */
static bool stack_put(char *out, size_t cap, size_t *at, const char *const *parts)
{
    for (; *parts != NULL; parts++)
        for (const char *p = *parts; *p != 0; p++) {
            if (*at + 1 >= cap) return false;
            unsigned char c = (unsigned char)*p;
            out[(*at)++] = c < 0x20 || c == 0x7F ? '?' : (char)c;
            out[*at] = 0;
        }
    if (*at + 1 >= cap) return false;
    out[(*at)++] = '\n';
    out[*at] = 0;
    return true;
}

JS_PUBLIC bool os64_js_error_stack(JSContext *context, JSValue error, char *out, size_t cap, bool *truncated)
{
    if (truncated != NULL) *truncated = false;
    if (out == NULL || cap == 0) return false;
    out[0] = 0;
    int count = context != NULL ? JS_GetErrorFrames(context, error, 0, NULL, 0) : -1;
    if (count < 0) return false;
    size_t at = 0;
    bool whole = true;
    for (int i = 0; i < count && whole; i++) {
        JSErrorFrame frame;
        JS_GetErrorFrames(context, error, i, &frame, 1);
        const char *file = frame.file != JS_ATOM_NULL ? JS_AtomToCString(context, frame.file) : NULL;
        const char *name = JS_IsString(frame.name) ? JS_ToCString(context, frame.name) : NULL;
        if ((frame.file != JS_ATOM_NULL && file == NULL) || (JS_IsString(frame.name) && name == NULL)) {
            discard_exception(context);
            whole = false;
        }
        char place[32] = "";
        if (frame.line != 0)
            os64_snprintf(place, sizeof(place), ":%d:%d", frame.line, frame.column);
        const char *shown = name != NULL && name[0] != 0 ? name : "<anonymous>";
        /* A frame with a function and no script is "f (<anonymous>)", as
         * V8 writes it, so that a name is never the last thing on a line,
         * where a reader takes the place from. A host implementation's
         * frame is written as a script's: the record is the host's, and
         * keeps the place a page's `stack` does not show. */
        if (whole && frame.kind == JS_ERROR_FRAME_COMPILE)
            whole = stack_put(out, cap, &at, (const char *const[]){"    at ", file, place, NULL});
        else if (whole && frame.kind == JS_ERROR_FRAME_NATIVE)
            whole = stack_put(out, cap, &at, (const char *const[]){"    at ", shown, " (native)", NULL});
        else if (whole)
            whole = stack_put(out, cap, &at, (const char *const[]){"    at ", shown, " (",
                                                                   file != NULL ? file : "<anonymous>", place, ")", NULL});
        if (file != NULL) JS_FreeCString(context, file);
        if (name != NULL) JS_FreeCString(context, name);
    }
    if (truncated != NULL) *truncated = !whole;
    return true;
}

JS_PUBLIC int os64_js_error_field(JSContext *context, JSValueConst value, const char *key, JSValue *out)
{
    *out = JS_UNDEFINED;
    if (!JS_IsObject(value)) return 0;
    JSAtom atom = JS_NewAtom(context, key);
    if (atom == JS_ATOM_NULL) return -1;
    int status = 0;
    JSValue at = JS_DupValue(context, value);
    while (JS_IsObject(at) && JS_GetValueKind(context, at) != JS_VALUE_KIND_PROXY) {
        JSPropertyDescriptor desc;
        int has = JS_GetOwnProperty(context, &desc, at, atom);
        if (has < 0) {
            status = -1;
            break;
        }
        if (has > 0) {
            if (!(desc.flags & JS_PROP_GETSET) && JS_IsString(desc.value)) *out = desc.value;
            else JS_FreeValue(context, desc.value);
            JS_FreeValue(context, desc.getter);
            JS_FreeValue(context, desc.setter);
            break;
        }
        JSValue next = JS_GetPrototype(context, at);
        JS_FreeValue(context, at);
        at = next;
        if (JS_IsException(at)) {
            at = JS_UNDEFINED;
            status = -1;
        }
    }
    JS_FreeValue(context, at);
    JS_FreeAtom(context, atom);
    return status;
}

typedef struct {
    const char *text;
    size_t length;
} ErrorPiece;

/* The pieces of an Error's head, from its name and message by length
 * (either may be empty, neither NULL; a NUL inside is text):
 * os64_js_error_head says how they are laid out. How many of pieces[] to
 * write. */
static int error_head_pieces(const char *name, size_t name_length, const char *message,
                             size_t message_length, ErrorPiece pieces[3])
{
    if (name_length == 0 || message_length == 0) {
        pieces[0] = name_length == 0 ? (ErrorPiece){message, message_length} : (ErrorPiece){name, name_length};
        return 1;
    }
    pieces[0] = (ErrorPiece){name, name_length};
    pieces[1] = (ErrorPiece){": ", 2};
    pieces[2] = (ErrorPiece){message, message_length};
    return 3;
}

JS_PUBLIC bool os64_js_error_head(JSContext *context, JSValueConst error, char *out, size_t cap, bool *truncated)
{
    if (truncated != NULL) *truncated = false;
    if (out == NULL || cap == 0) return false;
    out[0] = 0;
    JSValue fields[3];
    if (error_fields(context, error, fields) < 0) {
        discard_exception(context);
        return false;
    }
    size_t lengths[2] = {0, 0};
    const char *name = JS_IsUndefined(fields[0]) ? "" : JS_ToCStringLen(context, &lengths[0], fields[0]);
    const char *message = JS_IsUndefined(fields[1]) ? "" : JS_ToCStringLen(context, &lengths[1], fields[1]);
    bool made = name != NULL && message != NULL;
    if (!made) {
        discard_exception(context);
    } else {
        ErrorPiece pieces[3];
        int count = error_head_pieces(name, lengths[0], message, lengths[1], pieces);
        size_t at = 0;
        bool whole = true;
        for (int i = 0; i < count; i++) {
            size_t n = pieces[i].length < cap - 1 - at ? pieces[i].length : cap - 1 - at;
            os64_memcpy(out + at, pieces[i].text, n);
            at += n;
            whole = whole && n == pieces[i].length;
        }
        out[at] = 0;
        if (truncated != NULL) *truncated = !whole;
    }
    if (name != NULL && !JS_IsUndefined(fields[0])) JS_FreeCString(context, name);
    if (message != NULL && !JS_IsUndefined(fields[1])) JS_FreeCString(context, message);
    for (int i = 0; i < 3; i++) JS_FreeValue(context, fields[i]);
    return made;
}

/* An Error's head as the uncaught report lays it out (os64_js_error_head):
 * no getter, no trap. */
static void diagnostic_error(JSContext *context, JSValueConst error, os64_js_outcome_t *out)
{
    char head[sizeof(out->message)];
    bool cut = false;
    if (!os64_js_error_head(context, error, head, sizeof(head), &cut)) return;
    copy_text(out->message, sizeof(out->message), head);
    out->diagnostic_truncated |= cut;
}

/* The uncaught report runs what other browsers run for it (CHROME_LIKE.md
 * CL.40): nothing for an Error (its head, diagnostic_error) or a Proxy;
 * ToString for anything else, a Symbol by String(), which runs nothing.
 * Conversion can execute script, so keep the original turn armed and the
 * public entry guard held while extracting diagnostics. */
static void diagnostic(os64_js_runtime_t *runtime, JSContext *context, JSValueConst value,
                       os64_js_outcome_t *out)
{
    copy_text(out->message, sizeof(out->message), "JavaScript exception; diagnostic unavailable");
    if (observe(runtime)) return;
    JSValueKind kind = JS_GetValueKind(context, value);
    if (kind == JS_VALUE_KIND_ERROR) {
        diagnostic_error(context, value, out);
    } else if (kind == JS_VALUE_KIND_PROXY) {
        copy_text(out->message, sizeof(out->message), "[object Proxy]");
    } else {
        JSValue string = JS_IsSymbol(value) ? JS_StringFunction(context, value) : JS_ToString(context, value);
        const char *text = JS_IsException(string) ? NULL : JS_ToCString(context, string);
        JS_FreeValue(context, string);
        if (text != NULL) {
            out->diagnostic_truncated |= copy_text(out->message, sizeof(out->message), text);
            JS_FreeCString(context, text);
        } else {
            discard_exception(context);
        }
    }
    if (!JS_IsObject(value) || observe(runtime)) return;
    /* The frames are the engine's capture, which no script can change, and
     * only those: a host reads a place from this text, and a `stack` is
     * the page's to write, so a value holding no capture leaves it empty. */
    bool cut = false;
    if (os64_js_error_stack(context, value, out->stack_trace, sizeof(out->stack_trace), &cut))
        out->diagnostic_truncated |= cut;
}

/* A checkpoint must not create more jobs by calling a rejection reason's
 * toString. Read string data on a real Error (its own `message`, and its
 * frames from the engine's capture, os64_js_error_stack, never its
 * `stack`, as diagnostic says), or render a primitive; other objects keep
 * the fixed fallback. Error proxies do not pass JS_IsError. */
static void rejection_diagnostic(os64_js_runtime_t *runtime, JSContext *context, JSValueConst value,
                                 os64_js_outcome_t *out)
{
    copy_text(out->message, sizeof(out->message), "unhandled Promise rejection");
    if (!JS_IsObject(value)) {
        diagnostic(runtime, context, value, out);
        return;
    }
    if (!JS_IsError(context, value) || observe(runtime)) return;
    JSAtom name = JS_NewAtom(context, "message");
    if (name == JS_ATOM_NULL) {
        discard_exception(context);
    } else {
        JSPropertyDescriptor descriptor = {0};
        int present = JS_GetOwnProperty(context, &descriptor, value, name);
        JS_FreeAtom(context, name);
        if (present < 0) discard_exception(context);
        if (present > 0) {
            if (JS_IsString(descriptor.value)) {
                const char *text = JS_ToCString(context, descriptor.value);
                if (text != NULL) {
                    out->diagnostic_truncated |= copy_text(out->message, sizeof(out->message), text);
                    JS_FreeCString(context, text);
                } else discard_exception(context);
            }
            JS_FreeValue(context, descriptor.value);
            JS_FreeValue(context, descriptor.getter);
            JS_FreeValue(context, descriptor.setter);
        }
    }
    bool cut = false;
    if (!observe(runtime) && os64_js_error_stack(context, value, out->stack_trace, sizeof(out->stack_trace), &cut))
        out->diagnostic_truncated |= cut;
}

static os64_js_status_t enter(os64_js_runtime_t *runtime, os64_js_outcome_t *out)
{
    if (out == NULL) return OS64_JS_BAD_ARGUMENT;
    /* A callback must use its own outcome. Refuse an alias before clearing
     * storage that belongs to the active outer call. */
    if (outcome_in_use(runtime, out)) return OS64_JS_BUSY;
    os64_memset(out, 0, sizeof(*out));
    if (runtime == NULL) return status(out, OS64_JS_BAD_ARGUMENT, "runtime is required");
    if (runtime->active) return status(out, OS64_JS_BUSY, "runtime is executing");
    if (runtime->failure != OS64_JS_OK)
        return status(out, OS64_JS_FAILED_RUNTIME, "runtime has failed");
    runtime->active = true;
    runtime->active_outcome = out;
    ledger_activate(runtime);
    JS_UpdateStackTop(runtime->engine);
    return OS64_JS_OK;
}

static os64_js_status_t refuse(os64_js_runtime_t *runtime, os64_js_outcome_t *out,
                               os64_js_status_t value, const char *message)
{
    out->jobs_pending = JS_IsJobPending(runtime->engine);
    out->jobs_executed = runtime->jobs;
    out->jobs_discarded = runtime->discarded_jobs;
    runtime->active_outcome = NULL;
    ledger_deactivate(runtime);
    runtime->active = false;
    return status(out, value, message);
}

static void sticky(os64_js_runtime_t *runtime, os64_js_outcome_t *out)
{
    const char *message = "host service failed";
    if (runtime->failure == OS64_JS_CANCELLED) message = "execution cancelled";
    else if (runtime->failure == OS64_JS_LIMIT) message = "runtime limit exceeded";
    else if (runtime->allocator.failures & JSPORT_ALLOC_OOM) message = "host allocation failed";
    status(out, runtime->failure, message);
    out->limit = runtime->failed_limit;
    out->host_error = runtime->host_error;
}

/* Which retired realms a job may name and still run. `retired` is any
 * retirement; `removed` is a realm os64_js_realm_retire_removed retired
 * (its frame was removed, not navigated away from). A failed realm, a
 * staged one outside its own setup, and a retired realm whose jobs were
 * closed (os64_js_realm_close_jobs: the page that kept it is going) never
 * run anything.
 *
 *   job                          realm named    runs when retired?  Chrome 159 (kit chrome_f36_nav.txt)
 *   promise job                  incumbent      yes, either kind    old code's .then(pageCb): 1 removed, 1 navigated
 *   promise job                  owner, entry   only removed        old async after await: 1 removed, 0 navigated;
 *                                                                   page .then(oldFn): 1 removed, 0 navigated
 *   finalization cleanup job     any            no
 *   finalization task            any            no
 *   host job (no callback        owner,         no                  old code's queueMicrotask: 0 navigated
 *     settings)                  activity                           (a removed frame's: DEBTS.md)
 *   Web IDL callback             entry,         no                  old code's setTimeout: 0
 *     (settings_call_admits)     incumbent
 *
 * A promise job here is one with callback settings, which it has once the
 * host has called os64_js_enable_promise_settings; before that it is judged
 * as a host job. A neutral reaction (os64_js_enable_neutral_promise_settings,
 * the browser jobs) names no entry or incumbent, so its owner decides.
 * A promise job (a reaction, a dynamic import) is queued with no activity;
 * a FinalizationRegistry's cleanup job carries its registry's realm as
 * activity, which is how job_eligible tells them apart. A promise job's
 * owner is its handler's realm and its entry the realm the handler runs
 * in, so a removed frame's `await` resumes and a page reaction whose
 * handler is the removed frame's function runs, while after a navigation
 * neither does. Whoever registered the reaction (the incumbent) does not
 * stop it in either case. What a job then does is still each act's own
 * gate: a retired realm acts on nothing. A retired realm's jobs are bound
 * as a live realm's are: they count against the turn's jobs_per_turn, and
 * a job's code against the time budget. */
static bool job_context_eligible(os64_js_runtime_t *runtime, JSContext *context, bool removed_runs,
                                 bool retired_runs)
{
    if (context == NULL) return true;
    os64_js_realm_t *realm = realm_for_context(runtime, context);
    if (realm == NULL) jsport_fatal("job owner membership", __FILE__, __LINE__);
    bool retired_ok = !realm->retired || retired_runs || (removed_runs && realm->retired_by_removal);
    return !realm->failed && !realm->jobs_closed && retired_ok && (!realm->staged || runtime->setup_realm == realm);
}

static bool job_eligible(os64_js_runtime_t *runtime, const JSJobInfo *info, JSJobGroup *group, bool task)
{
    if (realm_for_context(runtime, info->context) == NULL)
        jsport_fatal("job execution context membership", __FILE__, __LINE__);
    JSContext *entry, *incumbent;
    if (task) {
        bool owner = job_context_eligible(runtime, info->owner, false, false);
        bool activity = job_context_eligible(runtime, info->activity, false, false);
        if (JS_PeekFinalizationTaskSettings(runtime->engine, group, &entry, &incumbent, NULL))
            return owner && activity && job_context_eligible(runtime, entry, false, false) &&
                   job_context_eligible(runtime, incumbent, false, false);
        return owner && activity;
    }
    if (JS_PeekJobCallbackSettings(runtime->engine, group, &entry, &incumbent, NULL)) {
        bool promise = info->activity == NULL;
        return job_context_eligible(runtime, info->owner, promise, false) &&
               job_context_eligible(runtime, info->activity, false, false) &&
               job_context_eligible(runtime, entry, promise, false) &&
               job_context_eligible(runtime, incumbent, promise, promise);
    }
    return job_context_eligible(runtime, info->owner, false, false) &&
           job_context_eligible(runtime, info->activity, false, false);
}

// Keep timing state out of the ordinary job path. Grouped setup jobs and
// finalization tasks have separate lifetimes. A nested drain sharing this
// dispatch counts its own jobs, with time included in the enclosing job.
static __attribute__((noinline)) int marked_job(os64_js_runtime_t *runtime)
{
    os64_js_task_metrics_t *m = dispatch_metrics(runtime);
    if (!m) return JS_ExecuteJobGroup(runtime->engine, NULL, NULL);
    uint64_t index = ++m->jobs;
    if (m->in_job) return JS_ExecuteJobGroup(runtime->engine, NULL, NULL);

    m->in_job = true;
    uint64_t start = os64_js_ledger_now();
    int result = JS_ExecuteJobGroup(runtime->engine, NULL, NULL);
    uint64_t end = os64_js_ledger_now();
    m->in_job = false;
    if (end < start || end - start > UINT64_MAX - m->job_ticks) {
        m->clock_invalid = true;
    } else {
        uint64_t elapsed = end - start;
        m->job_ticks += elapsed;
        if (!m->longest_index || elapsed > m->longest_ticks) {
            m->longest_ticks = elapsed;
            m->longest_index = index;
        }
    }
    return result;
}

/* One visit: 2 discarded, 1 executed, -1 exception, 0 empty/limited.
 * Manual, task and candidate drains charge live execution after eligibility. */
static int step_job(os64_js_runtime_t *runtime, JSJobGroup *group, bool task, JSContext **context, JSContext **report_context)
{
    JSJobInfo info;
    if (!(task ? JS_PeekFinalizationTask : JS_PeekJobGroup)(runtime->engine, group, &info)) return 0;
    if (!job_eligible(runtime, &info, group, task)) {
        os64_js_task_metrics_t *m = !task && !group ? dispatch_metrics(runtime) : NULL;
        if (m) m->discarded++;
        (task ? JS_DiscardFinalizationTask : JS_DiscardJobGroup)(runtime->engine, group);
        runtime->discarded_jobs++;
        return 2;
    }
    if (runtime->jobs == runtime->limits.jobs_per_turn) {
        latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_JOBS, 0);
        return 0;
    }
    runtime->jobs++;
    runtime->ran_jobs = true;
    const JSJobInfo *previous = runtime->failure_job;
    if (runtime->failure_records_enabled) runtime->failure_job = &info;
    JSContext *entry, *incumbent;
    JSContext *report = NULL;
    bool prepared = (task ? JS_PeekFinalizationTaskSettings : JS_PeekJobCallbackSettings)
        (runtime->engine, group, &entry, &incumbent, &report);
    SettingsCall settings = {runtime->settings_calls, prepared && entry ? realm_for_context(runtime, entry) : NULL,
                             runtime->active_outcome, NULL, NULL};
    /* Admit queries under the existing job guard. Prepared neutral reactions
     * have no entry; their invoked code can still supply current/incumbent. */
    if (prepared) runtime->settings_calls = &settings;
    int result;
    if (!task && !group && runtime->marker)
        result = marked_job(runtime);
    else
        result = (task ? JS_ExecuteFinalizationTask : JS_ExecuteJobGroup)(runtime->engine, group, NULL);
    if (prepared) runtime->settings_calls = settings.previous;
    if (runtime->failure_records_enabled) runtime->failure_job = previous;
    *context = report ? report : info.owner != NULL ? info.owner : info.context;
    /* A neutral job has no reporting global. Browser policy keeps its
     * diagnostic without delivering an error event to a guessed window. */
    if (report_context)
        *report_context = runtime->browser_jobs_enabled && prepared && !entry && !report
            ? NULL : *context;
    return result;
}

static int step_job_group(os64_js_runtime_t *runtime, JSJobGroup *group, JSContext **context, JSContext **report)
{
    return step_job(runtime, group, false, context, report);
}

/* A turn ends at microtask queue exhaustion, except that an open task keeps its turn
 * (and so its deadline and job count) until os64_js_task_end closes it.
 * Without a script host, that is where rejections are judged; with one,
 * they wait for the host to take them. */
static os64_js_status_t leave(os64_js_runtime_t *runtime, os64_js_outcome_t *out)
{
    bool pending = JS_IsJobPending(runtime->engine);
    if (pending && runtime->jobs == runtime->limits.jobs_per_turn) {
        JSJobInfo info;
        if (JS_PeekPendingJob(runtime->engine, &info) && job_eligible(runtime, &info, NULL, false))
            latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_JOBS, 0);
    }
    if (!observe(runtime) && !pending && runtime->turn &&
        (!runtime->task || runtime->checkpointing)) {
        Rejection *item = runtime->rejections;
        while (item != NULL && !observe(runtime)) {
            Rejection *next = item->next;
            os64_js_realm_t *realm = &runtime->realms[item->realm_index];
            if (realm->retired || !realm->hosted) {
                if (!realm->retired && out->status == OS64_JS_OK) {
                    out->status = OS64_JS_UNHANDLED_REJECTION;
                    rejection_diagnostic(runtime, realm->context, item->reason, out);
                }
                rejection_unlink(runtime, rejection_place(runtime, JS_VALUE_GET_PTR(item->promise)));
                JS_FreeValueRT(runtime->engine, item->promise);
                JS_FreeValueRT(runtime->engine, item->reason);
                js_free_rt(runtime->engine, item);
            }
            item = next;
        }
        pending = JS_IsJobPending(runtime->engine);
    }
    if (observe(runtime)) sticky(runtime, out);
    out->jobs_pending = pending;
    out->jobs_executed = runtime->jobs;
    out->jobs_discarded = runtime->discarded_jobs;
    out->diagnostic_truncated |= runtime->source_truncated |
        copy_text(out->source_name, sizeof(out->source_name), runtime->source_name);
    if (runtime->ran_jobs || runtime->checkpointing) module_owed_fold(runtime, out);
    runtime->ran_jobs = false;
    if ((!pending && !runtime->task) || runtime->failure != OS64_JS_OK) runtime->turn = false;
    runtime->active_outcome = NULL;
    ledger_deactivate(runtime);
    runtime->active = false;
    return out->status;
}

static bool realm_initialize(os64_js_realm_t *realm)
{
    realm->promise_then = JS_UNDEFINED;
    realm->context = JS_NewContext(realm->runtime->engine);
    if (realm->context == NULL) return false;
    JS_SetContextOpaque(realm->context, realm);
    JSValue global = JS_GetGlobalObject(realm->context);
    JSAtom name = JS_NewAtom(realm->context, "SharedArrayBuffer");
    bool ready = name != JS_ATOM_NULL &&
        JS_DeleteProperty(realm->context, global, name, JS_PROP_THROW) == 1;
    JS_FreeAtom(realm->context, name);
    JS_FreeValue(realm->context, global);
    if (ready) {
        realm->promise_then = intrinsic_then(realm->context);
        ready = JS_IsFunction(realm->context, realm->promise_then);
    }
    return ready;
}

/* Setup can own an idle turn or borrow the task that synchronously creates
 * a child. The stack of setup outcomes protects each caller's storage. */
static os64_js_status_t setup_enter(os64_js_realm_t *realm, os64_js_outcome_t *out,
                                    bool nested, SetupCall *call)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (out == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, out)) return OS64_JS_BUSY;
    os64_memset(out, 0, sizeof(*out));
    if (runtime == NULL) return status(out, OS64_JS_BAD_ARGUMENT, "realm is required");
    if (owner_callback_cleanup_active(runtime))
        return status(out, OS64_JS_BUSY, "callback cleanup is executing");
    if (runtime->destroying || runtime->failure != OS64_JS_OK)
        return status(out, OS64_JS_FAILED_RUNTIME, "runtime has failed");
    if (realm->retired)
        return status(out, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged && runtime->setup_realm != realm)
        return status(out, OS64_JS_REALM_INSTALLING, "realm requires its setup guard");
    bool borrowed = runtime->active;
    if (borrowed && (!nested || !runtime->turn))
        return status(out, OS64_JS_BUSY, "runtime is executing");
    if (nested && !borrowed && !runtime->task &&
        (runtime->turn || JS_IsJobPending(runtime->engine)))
        return status(out, OS64_JS_BUSY, "the previous turn has queued jobs");
    if (!borrowed) {
        os64_js_status_t result = enter(runtime, out);
        if (result != OS64_JS_OK) return result;
    }
    *call = (SetupCall){.previous = runtime->setup_calls, .realm = realm, .outcome = out,
        .borrowed = borrowed, .inherited = runtime->turn, .nested = nested};
    runtime->setup_calls = call;
    return OS64_JS_OK;
}

static os64_js_status_t setup_leave(SetupCall *call)
{
    os64_js_realm_t *realm = call->realm;
    os64_js_runtime_t *runtime = realm->runtime;
    os64_js_outcome_t *out = call->outcome;
    realm->installing &= ~call->facility;
    runtime->setup_calls = call->previous;
    if (call->inherited) {
        if (call->prepared && observe(runtime)) sticky(runtime, out);
        out->jobs_pending = JS_IsJobPending(runtime->engine);
        out->jobs_executed = runtime->jobs;
        out->jobs_discarded = runtime->discarded_jobs;
        if (call->name != NULL)
            out->diagnostic_truncated |= copy_text(out->source_name, sizeof(out->source_name), call->name);
        if (!call->borrowed) {
            ledger_deactivate(runtime);
            runtime->active = false;
            runtime->active_outcome = NULL;
        }
        return out->status;
    }
    return call->prepared ? leave(runtime, out) : refuse(runtime, out, out->status, NULL);
}

static os64_js_status_t setup_refuse(SetupCall *call, os64_js_status_t value, const char *message)
{
    status(call->outcome, value, message);
    return setup_leave(call);
}

static os64_js_status_t setup_prepare(SetupCall *call, bool installed, unsigned facility, const char *name)
{
    os64_js_realm_t *realm = call->realm;
    os64_js_runtime_t *runtime = realm->runtime;
    if ((facility != 0 && (realm->evaluated || installed || (realm->installing & facility))) ||
        (!call->nested && (runtime->turn || JS_IsJobPending(runtime->engine))))
        return setup_refuse(call, OS64_JS_BAD_ARGUMENT, "installer requires unused setup");
    call->name = name;
    call->facility = facility;
    realm->installing |= facility;
    if (!call->inherited) {
        int64_t now = os64_micros();
        if (now < 0) latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, now);
        else if (runtime->limits.execution_ms * 1000 > (uint64_t)(INT64_MAX - now))
            return setup_refuse(call, OS64_JS_BAD_ARGUMENT, "deadline is not representable");
        else {
            runtime->deadline = now + (int64_t)(runtime->limits.execution_ms * 1000);
            runtime->turn = true;
            runtime->turn_owner = realm;
            runtime->jobs = 0;
            runtime->discarded_jobs = 0;
            runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), name);
        }
    }
    call->prepared = true;
    return OS64_JS_OK;
}

static os64_js_status_t create_with_teardown(const os64_js_config_t *config,
                                         os64_js_teardown_policy_t policy,
                                        const char *caller_abi,
                                        os64_js_runtime_t **out,
                                        os64_js_outcome_t *outcome,
                                        const JSOwnerLimits *metadata_limits,
                                        const size_t *callback_capacity)
{
    if (out != NULL) *out = NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (out == NULL || config == NULL || caller_abi == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "configuration, ABI and output are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "runtime header ABI mismatch");
    if (policy != OS64_JS_TEARDOWN_FATAL && policy != OS64_JS_TEARDOWN_RECLAIM)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "unknown teardown policy");
    const os64_js_limits_t *limits = &config->limits;
    if (limits->memory_bytes == 0 || limits->stack_bytes == 0 ||
        limits->stack_bytes > PTRDIFF_MAX || limits->source_bytes == 0 ||
        limits->source_bytes == SIZE_MAX || limits->execution_ms == 0 ||
        limits->execution_ms > INT64_MAX / 1000 || limits->jobs_per_turn == 0)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "limits must be positive and representable");
    int64_t now = os64_micros();
    if (now < 0) {
        outcome->host_error = now;
        return status(outcome, OS64_JS_HOST_FAILURE, "monotonic clock unavailable");
    }
    if (limits->execution_ms * 1000 > (uint64_t)(INT64_MAX - now))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "deadline is not representable");
    /* Keep subtraction of the configured downward-growing stack budget away
     * from zero, including the engine frames below this construction frame. */
    if (limits->stack_bytes > (uintptr_t)&now / 2)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "stack limit exceeds the address range");
    if (sizeof(os64_js_runtime_t) >= limits->memory_bytes) {
        outcome->limit = OS64_JS_LIMIT_MEMORY;
        return status(outcome, OS64_JS_LIMIT, "runtime storage exceeds memory limit");
    }
    size_t metadata_bytes = 0, metadata_pool = 0, callback_offset = 0;
    size_t callbacks = callback_capacity ? *callback_capacity : 0;
    if (callback_capacity && (!callbacks || !metadata_limits))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "callback capacity must be positive");
    if (metadata_limits && !owner_metadata_size(*metadata_limits, callbacks,
            &metadata_bytes, &metadata_pool, &callback_offset))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "invalid owner metadata capacities");
    uint64_t incarnation;
    if (js_owner_incarnation_next(&incarnation) != JS_OWNER_OK)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "runtime incarnation namespace exhausted");
    os64_js_runtime_t *runtime = os64_malloc(sizeof(*runtime));
    if (runtime == NULL)
        return status(outcome, OS64_JS_HOST_FAILURE, "host allocation failed");
    size_t storage = os64_malloc_size(runtime);
    os64_memset(runtime, 0, sizeof(*runtime));
    runtime->owner.incarnation = incarnation;
    os64_js_realm_t *realm = primary(runtime);
    realm->runtime = runtime;
    realm->promise_then = JS_UNDEFINED;
    runtime->limits = *limits;
    size_t reserved = storage;
    if (metadata_limits) {
        if (storage >= limits->memory_bytes || metadata_bytes >= limits->memory_bytes - storage) {
            os64_free(runtime);
            outcome->limit = OS64_JS_LIMIT_MEMORY;
            return status(outcome, OS64_JS_LIMIT, "owner metadata exceeds memory limit");
        }
        OwnerMetadata *metadata = os64_malloc(metadata_bytes);
        if (!metadata) {
            os64_free(runtime);
            return status(outcome, OS64_JS_HOST_FAILURE, "owner metadata allocation failed");
        }
        size_t charge = os64_malloc_size(metadata);
        if (charge >= limits->memory_bytes - storage) {
            os64_free(metadata);
            os64_free(runtime);
            outcome->limit = OS64_JS_LIMIT_MEMORY;
            return status(outcome, OS64_JS_LIMIT, "owner metadata charge exceeds memory limit");
        }
        os64_memset(metadata, 0, metadata_pool);
        metadata->incarnation = incarnation;
        metadata->requested_bytes = metadata_bytes;
        metadata->charged_bytes = charge;
        metadata->wrapper_bytes = storage;
        metadata->bindings = (OwnerBinding *)((unsigned char *)metadata + sizeof(*metadata));
        metadata->callback_capacity = callbacks;
        metadata->callbacks = callbacks ? (OwnerCallback *)((unsigned char *)metadata + callback_offset) : NULL;
        if (js_owner_tickets_init(&metadata->table, incarnation, *metadata_limits,
                (unsigned char *)metadata + metadata_pool, metadata_bytes - metadata_pool) != JS_OWNER_OK)
            jsport_fatal("owner metadata initialization", __FILE__, __LINE__);
        runtime->owner.metadata = metadata;
        runtime->metadata_selected = true;
        OwnerBinding *binding;
        if (owner_reserve_realm(runtime, 0, NULL, &binding) != JS_OWNER_OK) {
            os64_free(metadata);
            os64_free(runtime);
            return status(outcome, OS64_JS_ADMISSION_REFUSED, "primary owner metadata refused");
        }
        reserved += charge;
    }
    runtime->allocator.tracked = policy == OS64_JS_TEARDOWN_RECLAIM;
    runtime->allocator.allocation_limit = reserved < limits->memory_bytes
        ? limits->memory_bytes - reserved : 0;
    if (reserved < limits->memory_bytes)
        runtime->engine = JS_NewRuntime2(runtime->allocator.tracked
            ? &jsport_tracked_malloc_functions : &jsport_malloc_functions, &runtime->allocator);
    if (runtime->engine != NULL) {
        JS_SetMemoryLimit(runtime->engine, runtime->allocator.allocation_limit);
        JS_SetMallocUsedAtTeardown(runtime->engine, &runtime->allocator.engine_left_at_teardown);
        JS_SetMaxStackSize(runtime->engine, limits->stack_bytes);
        JS_SetRuntimeOpaque(runtime->engine, runtime);
        JS_SetCollectorClock(runtime->engine, os64_js_ledger_now);
    }
    bool ready = runtime->engine != NULL && realm_initialize(realm);
    if (!ready || runtime->allocator.failures != 0) {
        bool limited = reserved >= limits->memory_bytes ||
            (runtime->allocator.failures & JSPORT_ALLOC_LIMIT);
        if (realm->context != NULL) {
            JS_FreeValue(realm->context, realm->promise_then);
            JS_FreeContext(realm->context);
        }
        if (runtime->engine != NULL) {
            JS_FreeRuntime(runtime->engine);
            teardown_checked(&runtime->allocator);
        }
        /* Construction owns no caller handles; leftovers here are an invariant
         * failure, not the binding-leak exception selected for normal destroy. */
        if (runtime->allocator.blocks != NULL)
            jsport_fatal("construction allocator ledger", __FILE__, __LINE__);
        if (runtime->metadata_selected) os64_free(runtime->owner.metadata);
        os64_free(runtime);
        if (limited) outcome->limit = OS64_JS_LIMIT_MEMORY;
        return status(outcome, limited ? OS64_JS_LIMIT : OS64_JS_HOST_FAILURE,
                      limited ? "runtime construction exceeds memory limit" : "runtime construction failed");
    }
    runtime->realm_count = 1;
    if (runtime->metadata_selected) runtime->owner.metadata->bindings[0].assigned = true;
    JS_SetInterruptHandler(runtime->engine, interrupt, runtime);
    JS_SetHostPromiseRejectionTracker(runtime->engine, rejection, runtime);
    JS_SetModuleLoaderFunc(runtime->engine, module_normalize, module_load, runtime);
    *out = runtime;
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_create_with_teardown(const os64_js_config_t *config,
    os64_js_teardown_policy_t policy, const char *caller_abi,
    os64_js_runtime_t **out, os64_js_outcome_t *outcome)
{
    return create_with_teardown(config, policy, caller_abi, out, outcome, NULL, NULL);
}

os64_js_status_t js_owner_runtime_create(const os64_js_config_t *config,
    os64_js_teardown_policy_t policy, const char *caller_abi, JSOwnerLimits metadata_limits,
    os64_js_runtime_t **out, os64_js_outcome_t *outcome)
{
    return create_with_teardown(config, policy, caller_abi, out, outcome, &metadata_limits, NULL);
}

os64_js_status_t js_owner_runtime_create_with_callbacks(const os64_js_config_t *config,
    os64_js_teardown_policy_t policy, const char *caller_abi, JSOwnerLimits limits,
    size_t capacity, os64_js_runtime_t **out, os64_js_outcome_t *outcome)
{
    return create_with_teardown(config, policy, caller_abi, out, outcome, &limits, &capacity);
}

os64_js_status_t js_owner_runtime_create_with_failure_records(const os64_js_config_t *config,
    os64_js_teardown_policy_t policy, const char *caller_abi, JSOwnerLimits limits,
    os64_js_runtime_t **out, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = js_owner_runtime_create(config, policy, caller_abi, limits, out, outcome);
    if (result == OS64_JS_OK) {
        (*out)->failure_records_enabled = true;
        JS_EnableExecutionScopeTracking((*out)->engine);
    }
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_create(const os64_js_config_t *config,
                                         const char *caller_abi,
                                         os64_js_runtime_t **out,
                                         os64_js_outcome_t *outcome)
{
    return os64_js_create_with_teardown(config, OS64_JS_TEARDOWN_FATAL, caller_abi, out, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_create_with_failure_records(const os64_js_config_t *config,
    os64_js_teardown_policy_t policy, const char *caller_abi,
    os64_js_runtime_t **out, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_create_with_teardown(config, policy, caller_abi, out, outcome);
    if (result == OS64_JS_OK) {
        (*out)->failure_records_enabled = true;
        JS_EnableExecutionScopeTracking((*out)->engine);
    }
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_observe_failure(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_failure_record_t *record)
{
    if (runtime == NULL || caller_abi == NULL || record == NULL) return OS64_JS_BAD_ARGUMENT;
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0) return OS64_JS_ABI_MISMATCH;
    if (!runtime->failure_records_enabled) return OS64_JS_ADMISSION_REFUSED;
    if (runtime->destroying) return OS64_JS_FAILED_RUNTIME;
    observe(runtime);
    owner_legacy_escape(runtime);
    *record = runtime->failure_record;
    return OS64_JS_OK;
}

/* Terminal diagnostic runtimes cannot admit/rebind slots after capture. The
 * cumulative map also retains unpublished construction reservations. Compare
 * addresses without dereferencing a record's borrowed realm pointer. */
static JSOwnerFailureRef owner_failure_ref(const os64_js_runtime_t *runtime,
    const os64_js_realm_t *realm, bool *mapped)
{
    JSOwnerFailureRef result = {0};
    if (!realm) return result;
    const OwnerMetadata *metadata = runtime->owner.metadata;
    const OwnerBinding *found = NULL;
    for (size_t i = 0; i < metadata->table._limits.owners; i++) {
        const OwnerBinding *binding = &metadata->bindings[i];
        if (binding->owner.serial && binding->realm_index < OS64_JS_MAX_REALMS &&
            &runtime->realms[binding->realm_index] == realm) {
            if (found) { found = NULL; break; }
            found = binding;
        }
    }
    if (found) {
        result.owner = found->owner;
        result.kind = found->assigned ? JS_OWNER_FAILURE_ASSIGNED : JS_OWNER_FAILURE_UNPUBLISHED;
    } else {
        result.kind = JS_OWNER_FAILURE_UNMAPPED;
        *mapped = false;
    }
    return result;
}

os64_js_status_t js_owner_runtime_observe_failure(os64_js_runtime_t *runtime,
    const char *caller_abi, JSOwnerFailureSnapshot *out)
{
    if (!runtime || !caller_abi || !out) return OS64_JS_BAD_ARGUMENT;
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID)) return OS64_JS_ABI_MISMATCH;
    if (!runtime->metadata_selected || !runtime->failure_records_enabled || runtime->recovery_enabled)
        return OS64_JS_ADMISSION_REFUSED;
    if (runtime->destroying) return OS64_JS_FAILED_RUNTIME;
    observe(runtime);
    const os64_js_failure_record_t *record = &runtime->failure_record;
    JSOwnerFailureSnapshot snapshot = {
        .incarnation=runtime->owner.metadata->incarnation,
        .original=record->original, .global=record->global, .deadline=record->deadline,
        .jobs_executed=record->jobs_executed, .jobs_discarded=record->jobs_discarded,
        .realm_count=record->realm_count, .scope_issues=record->scope_issues,
        .turn_open=record->turn_open, .explicit_task=record->explicit_task,
        .scopes_classified=record->scopes_classified, .owners_mapped=true
    };
    snapshot.task_owner = owner_failure_ref(runtime, record->task_owner, &snapshot.owners_mapped);
    for (size_t i = 0; i < snapshot.realm_count; i++)
        snapshot.realms[i] = owner_failure_ref(runtime, record->realms[i], &snapshot.owners_mapped);
    snapshot.job_execution = owner_failure_ref(runtime, record->job_execution, &snapshot.owners_mapped);
    snapshot.job_callback = owner_failure_ref(runtime, record->job_callback, &snapshot.owners_mapped);
    snapshot.job_activity = owner_failure_ref(runtime, record->job_activity, &snapshot.owners_mapped);
    *out = snapshot;
    return OS64_JS_OK;
}

#include "recovery.inc"

JS_PUBLIC JSContext *os64_js_context(os64_js_runtime_t *runtime, const char *caller_abi,
                                    os64_js_outcome_t *outcome)
{
    return os64_js_realm_context(primary(runtime), caller_abi, outcome);
}

/* Whether a realm's context may be lent now: the checks whose answers can
 * change between two calls, which the checked and the fast forms share. */
static os64_js_status_t realm_lendable(os64_js_realm_t *realm, const char **why)
{
    os64_js_runtime_t *runtime = realm->runtime;
    if (runtime->destroying || runtime->failure != OS64_JS_OK ||
        __atomic_load_n(&runtime->cancelled, __ATOMIC_ACQUIRE)) {
        *why = "runtime has failed";
        return OS64_JS_FAILED_RUNTIME;
    }
    if (realm->failed) {
        *why = "realm executable state has failed";
        return OS64_JS_REALM_FAILED;
    }
    return OS64_JS_OK;
}

static JSContext *realm_context(os64_js_realm_t *realm, const char *caller_abi,
                                os64_js_outcome_t *outcome, bool exported)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL || outcome_in_use(runtime, outcome)) return NULL;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL) {
        status(outcome, OS64_JS_BAD_ARGUMENT, "realm and ABI are required");
        return NULL;
    }
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0) {
        status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
        return NULL;
    }
    const char *why = NULL;
    os64_js_status_t refused = realm_lendable(realm, &why);
    if (refused != OS64_JS_OK) {
        status(outcome, refused, why);
        return NULL;
    }
    if (exported) owner_legacy_escape(runtime);
    return realm->context;
}

JS_PUBLIC JSContext *os64_js_realm_context(os64_js_realm_t *realm, const char *caller_abi,
                                         os64_js_outcome_t *outcome)
{
    return realm_context(realm, caller_abi, outcome, true);
}

JS_PUBLIC os64_js_realm_t *os64_js_primary_realm(os64_js_runtime_t *runtime, const char *caller_abi,
                                                os64_js_outcome_t *outcome)
{
    return os64_js_context(runtime, caller_abi, outcome) != NULL ? primary(runtime) : NULL;
}

JS_PUBLIC os64_js_realm_t *os64_js_realm_from_context(os64_js_runtime_t *runtime, JSContext *context,
                                                     const char *caller_abi, os64_js_outcome_t *outcome)
{
    if (os64_js_context(runtime, caller_abi, outcome) == NULL) return NULL;
    os64_js_realm_t *realm = realm_for_context(runtime, context);
    if (realm == NULL) status(outcome, OS64_JS_BAD_ARGUMENT, "context is not a runtime member");
    return realm;
}

static os64_js_status_t realm_create(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_realm_t **out, JSOwnerTicket *ticket_out, size_t headroom, bool checked,
    os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    if (out != NULL) *out = NULL;
    if (realm_context(primary(runtime), caller_abi, outcome, false) == NULL) return outcome->status;
    if (out == NULL || (checked && (!ticket_out || !headroom)))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "realm outputs and positive checked headroom are required");
    if (checked && !runtime->metadata_selected)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "runtime owner metadata is not selected");
    if (runtime->setup_realm != NULL)
        return status(outcome, OS64_JS_BUSY, "realm installation is executing");
    if (runtime->realm_count == OS64_JS_MAX_REALMS)
        return status(outcome, OS64_JS_REALM_LIMIT, "runtime realm slots are full");
    if (checked && runtime->allocator.failures)
        return status(outcome, OS64_JS_FAILED_RUNTIME, "engine allocator has failed");
    if (checked && headroom > os64_js_heap_headroom(runtime))
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "insufficient engine admission headroom");
    os64_js_realm_t *realm = &runtime->realms[runtime->realm_count];
    os64_memset(realm, 0, sizeof(*realm));
    realm->runtime = runtime;
    realm->promise_then = JS_UNDEFINED;
    SetupCall call;
    os64_js_status_t result = setup_enter(realm, outcome, true, &call);
    if (result != OS64_JS_OK) return result;
    result = setup_prepare(&call, false, 0, "<realm setup>");
    if (result != OS64_JS_OK) return result;
    OwnerBinding *binding = NULL;
    JSOwnerTicket ticket = {0};
    if (runtime->metadata_selected &&
        owner_reserve_realm(runtime, runtime->realm_count, checked ? &ticket : NULL, &binding) != JS_OWNER_OK)
        return setup_refuse(&call, OS64_JS_ADMISSION_REFUSED, "realm owner metadata refused");
    bool ready = !observe(runtime) && realm_initialize(realm);
    if (!ready && !observe(runtime))
        latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, 0);
    result = setup_leave(&call);
    if (result != OS64_JS_OK) {
        if (realm->context != NULL) {
            JS_FreeValue(realm->context, realm->promise_then);
            JS_FreeContext(realm->context);
            realm->context = NULL;
            realm->promise_then = JS_UNDEFINED;
        }
        if (ticket.serial && js_owner_runtime_close(runtime, ticket) != JS_OWNER_OK)
            jsport_fatal("unpublished owner ticket", __FILE__, __LINE__);
    } else {
        runtime->realm_count++;
        if (binding) binding->assigned = true;
        if (checked) *ticket_out = ticket;
        else owner_legacy_escape(runtime);
        *out = realm;
    }
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_realm_create(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_realm_t **out, os64_js_outcome_t *outcome)
{
    return realm_create(runtime, caller_abi, out, NULL, 0, false, outcome);
}

os64_js_status_t js_owner_runtime_child(os64_js_runtime_t *runtime, const char *caller_abi,
    size_t required_headroom, JSOwnerTicket *out, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    return realm_create(runtime, caller_abi, &realm, out, required_headroom, true, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_realm_retire(os64_js_realm_t *realm,
                                              const char *caller_abi,
                                              os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL || !realm_member(runtime, realm))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "member realm and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->destroying) return status(outcome, OS64_JS_FAILED_RUNTIME, "runtime is destroying");
    realm->retired = true;
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_realm_retire_removed(os64_js_realm_t *realm,
                                                      const char *caller_abi,
                                                      os64_js_outcome_t *outcome)
{
    /* The kind is decided by the retirement that happens: a realm already
     * retired (a navigation left it) stays as it was. */
    bool first = realm != NULL && !realm->retired;
    os64_js_status_t result = os64_js_realm_retire(realm, caller_abi, outcome);
    if (result == OS64_JS_OK && first) realm->retired_by_removal = true;
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_realm_close_jobs(os64_js_realm_t *realm, const char *caller_abi,
                                                  os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL || !realm_member(runtime, realm))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "member realm and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (!realm->retired) return status(outcome, OS64_JS_ADMISSION_REFUSED, "realm is not retired");
    realm->jobs_closed = true;
    return OS64_JS_OK;
}

os64_js_status_t js_owner_runtime_retire(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, os64_js_outcome_t *outcome)
{
    if (!outcome) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (!runtime || !caller_abi) return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID)) return status(outcome, OS64_JS_ABI_MISMATCH, "owner header ABI mismatch");
    os64_js_realm_t *realm;
    if (owner_ticket_realm(runtime, ticket, &realm) != JS_OWNER_OK)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    return os64_js_realm_retire(realm, caller_abi, outcome);
}

JS_PUBLIC bool os64_js_realm_is_failed(const os64_js_realm_t *realm)
{
    return realm != NULL && realm->failed;
}

JS_PUBLIC bool os64_js_realm_is_retired(const os64_js_realm_t *realm)
{
    return realm != NULL && realm->retired;
}

/* Whether settings may be read now, and whether a realm may answer for a
 * role: the checks whose answers can change between two calls, which the
 * checked and the fast forms share. */
static os64_js_status_t settings_open(os64_js_runtime_t *runtime, const char **why)
{
    if (owner_callback_cleanup_active(runtime)) {
        *why = "callback cleanup is executing";
        return OS64_JS_BUSY;
    }
    if (runtime->destroying || runtime->failure != OS64_JS_OK || runtime->allocator.failures ||
        __atomic_load_n(&runtime->cancelled, __ATOMIC_ACQUIRE)) {
        *why = "runtime requires root cleanup";
        return OS64_JS_FAILED_RUNTIME;
    }
    if (runtime->setup_realm != NULL) {
        *why = "private setup cannot expose published settings";
        return OS64_JS_REALM_INSTALLING;
    }
    return OS64_JS_OK;
}
/* Whether `realm` may answer for a role. `origin` asks only whose code is
 * running (os64_js_query_origin_realm): a retired realm still answers that,
 * since its functions still run; a failed one does not. Every other caller
 * asks whether the realm may act, which a retired realm may not. */
static os64_js_status_t settings_admits_as(os64_js_runtime_t *runtime, os64_js_realm_t *realm, bool origin,
                                          const char **why)
{
    if (realm == NULL || !realm_member(runtime, realm)) {
        *why = "settings realm is not a member";
        return OS64_JS_ADMISSION_REFUSED;
    }
    if (realm->retired && (!origin || realm->failed)) {
        *why = "settings realm has retired";
        return realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED;
    }
    if (realm->staged) {
        *why = "settings realm is installing";
        return OS64_JS_REALM_INSTALLING;
    }
    return OS64_JS_OK;
}

static os64_js_status_t settings_admits(os64_js_runtime_t *runtime, os64_js_realm_t *realm, const char **why)
{
    return settings_admits_as(runtime, realm, false, why);
}

/* Querying attribution must not consume an exception or run the clock while
 * a caller is unwinding. Execution admission separately observes its budget. */
static os64_js_status_t settings_ready(os64_js_runtime_t *runtime, const char *abi,
                                       os64_js_outcome_t *out)
{
    if (out == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, out)) return OS64_JS_BUSY;
    os64_memset(out, 0, sizeof(*out));
    if (runtime == NULL || abi == NULL)
        return status(out, OS64_JS_BAD_ARGUMENT, "runtime and ABI are required");
    if (os64_strcmp(abi, OS64_JS_ABI_ID) != 0)
        return status(out, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    const char *why = NULL;
    os64_js_status_t refused = settings_open(runtime, &why);
    return refused == OS64_JS_OK ? OS64_JS_OK : status(out, refused, why);
}

static os64_js_status_t settings_eligible(os64_js_runtime_t *runtime, os64_js_realm_t *realm,
                                          os64_js_outcome_t *out)
{
    const char *why = NULL;
    os64_js_status_t refused = settings_admits(runtime, realm, &why);
    return refused == OS64_JS_OK ? OS64_JS_OK : status(out, refused, why);
}

static JSValue scoped_settings_body(JSContext *context, void *opaque)
{
    SettingsCall *call = opaque;
    call->entry->evaluated = true;
    return call->body(context, call->opaque);
}
static JSValue settings_body(JSContext *context, void *opaque)
{
    SettingsCall *call = opaque;
    owner_legacy_escape(call->entry->runtime);
    return scoped_settings_body(context, opaque);
}

/* A settings call's admission, which the checked and the fast forms share:
 * both realms may answer, and there is a turn to run in, borrowed from an
 * active call or entered from an open task. */
static os64_js_status_t settings_call_admits(os64_js_runtime_t *runtime, os64_js_realm_t *entry,
                                             os64_js_realm_t *incumbent, const char **why)
{
    os64_js_status_t refused = settings_admits(runtime, entry, why);
    if (refused == OS64_JS_OK && incumbent != NULL) refused = settings_admits(runtime, incumbent, why);
    if (refused != OS64_JS_OK) return refused;
    if (!runtime->turn || (!runtime->active && !runtime->task)) {
        *why = "settings require an active turn or open task";
        return OS64_JS_BAD_ARGUMENT;
    }
    return OS64_JS_OK;
}

/* The scope itself: publishes the call to settings queries, then runs body
 * under entry and incumbent. False when the engine refuses the scope. */
static bool settings_scope_run(os64_js_runtime_t *runtime, os64_js_realm_t *entry,
    os64_js_realm_t *incumbent, os64_js_outcome_t *outcome, os64_js_settings_body_t *body,
    void *opaque, JSValue *value)
{
    SettingsCall call = {runtime->settings_calls, entry, outcome, body, opaque};
    runtime->settings_calls = &call;
    bool admitted = JS_RunWithSettings(entry->context, incumbent ? incumbent->context : NULL,
                                      settings_body, &call, value);
    runtime->settings_calls = call.previous;
    return admitted;
}

JS_PUBLIC os64_js_status_t os64_js_realm_with_settings(os64_js_realm_t *entry,
    os64_js_realm_t *incumbent, const char *caller_abi, os64_js_settings_body_t *body,
    void *opaque, JSValue *value, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = entry != NULL ? entry->runtime : NULL;
    os64_js_status_t result = settings_ready(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    if (body == NULL || value == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "settings body and value output are required");
    const char *why = NULL;
    result = settings_call_admits(runtime, entry, incumbent, &why);
    if (result != OS64_JS_OK) return status(outcome, result, why);
    bool borrowed = runtime->active;
    if (observe(runtime)) { sticky(runtime, outcome); return outcome->status; }
    if (!borrowed) {
        result = enter(runtime, outcome);
        if (result != OS64_JS_OK) return result;
    }
    bool admitted = settings_scope_run(runtime, entry, incumbent, outcome, body, opaque, value);
    if (!admitted) status(outcome, OS64_JS_ADMISSION_REFUSED, "the engine refused the settings scope");
    else if (JS_IsException(*value)) outcome->status = OS64_JS_EXCEPTION;
    if (observe(runtime)) sticky(runtime, outcome);
    outcome->jobs_pending = JS_IsJobPending(runtime->engine);
    outcome->jobs_executed = runtime->jobs;
    outcome->jobs_discarded = runtime->discarded_jobs;
    if (!borrowed) {
        runtime->active_outcome = NULL;
        ledger_deactivate(runtime);
        runtime->active = false;
    }
    return outcome->status;
}

/* Opt in before the host has started a task or evaluated a realm. Existing
 * embeddings retain their entry behavior unless explicitly configured. */
JS_PUBLIC os64_js_status_t os64_js_enable_host_settings(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = settings_ready(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    if (runtime->active || runtime->turn || JS_IsJobPending(runtime->engine) ||
        JS_IsFinalizationTaskPending(runtime->engine))
        return status(outcome, OS64_JS_BUSY, "settings configuration requires an idle runtime");
    for (size_t i = 0; i < runtime->realm_count; i++)
        if (runtime->realms[i].evaluated)
            return status(outcome, OS64_JS_BUSY, "settings configuration precedes execution");
    runtime->host_settings_enabled = true;
    return OS64_JS_OK;
}

static os64_js_realm_t *settings_lookup_as(os64_js_runtime_t *runtime, os64_js_settings_role_t role,
                                           bool origin, os64_js_status_t *refused, const char **why);

/* The incumbent a job's registration records, or -1 when none may be. A
 * promise reaction (`retired_ok`) may be registered by a retired realm's
 * code: job_eligible's table runs it whichever way the realm retired. A
 * FinalizationRegistry's registration may not. */
static int job_incumbent_capture_as(os64_js_runtime_t *runtime, JSContext **incumbent, bool retired_ok)
{
    *incumbent = NULL;
    /* Private interface installation is trusted bootstrap. It cannot expose
     * checked author settings; its transaction keeps the existing job policy. */
    if (runtime->setup_realm != NULL) return 0;
    /* os64_js_settings_realm's checks, without an outcome to zero: the
     * engine asks once a registration. */
    const char *why;
    os64_js_status_t refused;
    if (settings_open(runtime, &why) != OS64_JS_OK) return -1;
    os64_js_realm_t *realm = settings_lookup_as(runtime, OS64_JS_SETTINGS_INCUMBENT, retired_ok, &refused, &why);
    if (!realm) return -1;
    *incumbent = realm->context;
    return 0;
}

static int promise_incumbent_capture(JSContext *context, JSContext **incumbent, void *opaque)
{
    (void)context;
    return job_incumbent_capture_as(opaque, incumbent, true);
}

static int job_incumbent_capture(JSContext *context, JSContext **incumbent, void *opaque)
{
    (void)context;
    return job_incumbent_capture_as(opaque, incumbent, false);
}

JS_PUBLIC os64_js_status_t os64_js_enable_promise_settings(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_enable_host_settings(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    JS_SetHostPromiseIncumbent(runtime->engine, promise_incumbent_capture, runtime);
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_enable_finalization_settings(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_enable_promise_settings(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    JS_SetHostFinalizationRegistryIncumbent(runtime->engine, job_incumbent_capture, runtime);
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_enable_finalization_tasks(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_enable_finalization_settings(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    JS_SetFinalizationTaskQueue(runtime->engine, true);
    runtime->finalization_tasks_enabled = true;
    return OS64_JS_OK;
}

JS_PUBLIC bool os64_js_finalization_task_pending(os64_js_runtime_t *runtime, const char *caller_abi)
{
    return runtime && caller_abi && os64_strcmp(caller_abi, OS64_JS_ABI_ID) == 0 &&
        !runtime->destroying && runtime->finalization_tasks_enabled &&
        JS_IsFinalizationTaskPending(runtime->engine);
}

static JSValue import_base_current(JSContext *context, void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    os64_js_outcome_t out;
    os64_js_realm_t *realm = os64_js_settings_realm(runtime, OS64_JS_ABI_ID,
                                                    OS64_JS_SETTINGS_CURRENT, &out);
    if (!realm || realm->context != context || !realm->import_base)
        return JS_ThrowTypeError(context, "current import base settings unavailable");
    owner_legacy_escape(runtime);
    JSValue result = realm->import_base(context, realm->import_base_opaque);
    if (realm->retired || realm->staged || observe(runtime)) {
        JS_FreeValue(context, result);
        return JS_ThrowTypeError(context, "current import settings became inactive");
    }
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_enable_import_settings(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_enable_finalization_settings(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    JS_SetHostImportBase(runtime->engine, import_base_current, runtime);
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_enable_neutral_promise_settings(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_enable_import_settings(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    JS_SetPromiseNeutralSettings(runtime->engine, true);
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_enable_browser_jobs(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_enable_neutral_promise_settings(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    result = os64_js_enable_finalization_tasks(runtime, caller_abi, outcome);
    if (result == OS64_JS_OK) runtime->browser_jobs_enabled = true;
    return result;
}

/* Called inside an admitted wrapper entry. It keeps the same guard, task and
 * deadline; the scope also makes checked queries available to native bindings. */
static JSValue host_settings_dispatch(os64_js_realm_t *entry, os64_js_realm_t *incumbent,
    os64_js_settings_body_t *body, void *opaque, os64_js_outcome_t *outcome, bool scoped)
{
    os64_js_runtime_t *runtime = entry->runtime;
    SettingsCall call = {runtime->settings_calls, entry, outcome, body, opaque};
    JSValue value = JS_UNDEFINED;
    runtime->settings_calls = &call;
    bool admitted = JS_RunWithSettings(entry->context, incumbent ? incumbent->context : NULL,
                                      scoped ? scoped_settings_body : settings_body, &call, &value);
    runtime->settings_calls = call.previous;
    if (!admitted)
        return JS_ThrowInternalError(entry->context, "the engine refused the settings scope");
    return value;
}

static JSValue host_settings(os64_js_realm_t *entry, os64_js_realm_t *incumbent,
    os64_js_settings_body_t *body, void *opaque, os64_js_outcome_t *outcome)
{
    return host_settings_dispatch(entry, incumbent, body, opaque, outcome, false);
}

/* Callers validate their admission before reading engine settings frames. */
static bool settings_role_valid(os64_js_settings_role_t role)
{
    return role == OS64_JS_SETTINGS_ENTRY || role == OS64_JS_SETTINGS_INCUMBENT ||
        role == OS64_JS_SETTINGS_CURRENT || role == OS64_JS_SETTINGS_NATIVE_CALLER;
}
static JSContext *settings_context(os64_js_runtime_t *runtime, os64_js_settings_role_t role)
{
    switch (role) {
    case OS64_JS_SETTINGS_ENTRY: return JS_GetEntryContext(runtime->engine);
    case OS64_JS_SETTINGS_INCUMBENT: return JS_GetIncumbentContext(runtime->engine);
    case OS64_JS_SETTINGS_CURRENT: return JS_GetCurrentContext(runtime->engine);
    case OS64_JS_SETTINGS_NATIVE_CALLER: return JS_GetNativeCallerContext(runtime->engine);
    default: return NULL;
    }
}

/* Whether a checked settings scope is active, inside a call and a turn: the
 * scope settings_lookup demands before it resolves a role. */
static bool settings_scope_active(const os64_js_runtime_t *runtime)
{
    return runtime->settings_calls != NULL && runtime->active && runtime->turn;
}

/* The realm answering for a role, once settings_open has passed; NULL with
 * the refusal and its reason otherwise. Shared by the checked and the fast
 * forms. `origin` admits a retired realm (settings_admits_as). */
static os64_js_realm_t *settings_lookup_as(os64_js_runtime_t *runtime, os64_js_settings_role_t role,
                                           bool origin, os64_js_status_t *refused, const char **why)
{
    if (!settings_role_valid(role)) {
        *refused = OS64_JS_BAD_ARGUMENT;
        *why = "unknown settings role";
        return NULL;
    }
    if (!settings_scope_active(runtime)) {
        *refused = OS64_JS_ADMISSION_REFUSED;
        *why = "no checked settings scope is active";
        return NULL;
    }
    os64_js_realm_t *realm = realm_for_context(runtime, settings_context(runtime, role));
    *refused = settings_admits_as(runtime, realm, origin, why);
    if (*refused != OS64_JS_OK) return NULL;
    owner_legacy_escape(runtime);
    return realm;
}

static os64_js_realm_t *settings_lookup(os64_js_runtime_t *runtime, os64_js_settings_role_t role,
                                        os64_js_status_t *refused, const char **why)
{
    return settings_lookup_as(runtime, role, false, refused, why);
}

JS_PUBLIC os64_js_realm_t *os64_js_settings_realm(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_settings_role_t role, os64_js_outcome_t *outcome)
{
    if (settings_ready(runtime, caller_abi, outcome) != OS64_JS_OK) return NULL;
    os64_js_status_t refused;
    const char *why = NULL;
    os64_js_realm_t *realm = settings_lookup(runtime, role, &refused, &why);
    if (realm == NULL) status(outcome, refused, why);
    return realm;
}

/* Whether a value and a record may be captured: the arguments' own check. */
static bool capture_arguments(JSValueConst value, const os64_js_callback_t *record)
{
    return record != NULL && record->runtime == NULL && record->incumbent == NULL &&
        JS_IsUndefined(record->value) && JS_IsObject(value);
}

JS_PUBLIC os64_js_status_t os64_js_callback_capture(os64_js_runtime_t *runtime,
    const char *caller_abi, JSValueConst value, os64_js_callback_t *record,
    os64_js_outcome_t *outcome)
{
    os64_js_status_t result = settings_ready(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    if (!capture_arguments(value, record))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "an object and empty callback record are required");
    os64_js_realm_t *incumbent = os64_js_settings_realm(runtime, caller_abi,
        OS64_JS_SETTINGS_INCUMBENT, outcome);
    if (incumbent == NULL) return outcome->status;
    *record = (os64_js_callback_t){JS_DupValueRT(runtime->engine, value), runtime, incumbent};
    return OS64_JS_OK;
}

/* Empties a populated record, then releases what it held: finalizers can
 * reenter native cleanup, and the holder already looks empty to them. */
static void callback_drop(os64_js_callback_t *record)
{
    JSRuntime *engine = record->runtime->engine;
    JSValue held = record->value;
    *record = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
    JS_FreeValueRT(engine, held);
}

JS_PUBLIC os64_js_status_t os64_js_callback_clear(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_callback_t *record, os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL || record == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime, ABI and callback record are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (record->runtime == NULL) {
        if (record->incumbent == NULL && JS_IsUndefined(record->value)) return OS64_JS_OK;
        return status(outcome, OS64_JS_BAD_ARGUMENT, "callback record is not initialized");
    }
    if (record->runtime != runtime)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "callback belongs to another runtime");
    callback_drop(record);
    return OS64_JS_OK;
}

JS_PUBLIC void os64_js_callback_mark(JSRuntime *engine, const os64_js_callback_t *record,
                                    JS_MarkFunc *mark)
{
    if (record == NULL || record->runtime == NULL) return;
    if (record->runtime->engine != engine)
        jsport_fatal("callback mark runtime ownership", __FILE__, __LINE__);
    JS_MarkValue(engine, record->value, mark);
}

typedef struct CallbackInvocation {
    const os64_js_callback_t *record;
    os64_js_callback_body_t *body;
    void *opaque;
} CallbackInvocation;

/* Whether a record, body and output may be invoked: the arguments' own
 * check, which the checked and the fast forms share. */
static bool callback_invocable(const os64_js_runtime_t *runtime, const os64_js_callback_t *record,
                               os64_js_callback_body_t *body, const JSValue *value)
{
    return record != NULL && record->runtime == runtime && record->incumbent != NULL &&
        JS_IsObject(record->value) && body != NULL && value != NULL;
}

static JSValue callback_settings_body(JSContext *entry, void *opaque)
{
    CallbackInvocation *call = opaque;
    JSValue held = JS_DupValue(entry, call->record->value);
    /* Do not touch the record after author reentry: its holder may be gone. */
    owner_legacy_escape(call->record->runtime);
    JSValue result = call->body(entry, held, call->opaque);
    JS_FreeValue(entry, held);
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_callback_with_settings(os64_js_realm_t *entry,
    const char *caller_abi, const os64_js_callback_t *record,
    os64_js_callback_body_t *body, void *opaque, JSValue *value,
    os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = entry != NULL ? entry->runtime : NULL;
    os64_js_status_t result = settings_ready(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    if (!callback_invocable(runtime, record, body, value))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "a matching callback record, body and value output are required");
    CallbackInvocation call = {record, body, opaque};
    return os64_js_realm_with_settings(entry, record->incumbent, caller_abi,
        callback_settings_body, &call, value, outcome);
}

JS_PUBLIC void os64_js_callback_release(JSRuntime *engine, os64_js_callback_t *record)
{
    if (record == NULL || record->runtime == NULL) return;
    if (record->runtime->engine != engine)
        jsport_fatal("callback release runtime ownership", __FILE__, __LINE__);
    callback_drop(record);
}

static bool query_open(const os64_js_query_t *query);

/* os64_js_callback_with_settings for a pass, without an outcome. Inside an
 * active call it borrows that call, as the checked form does; entering a
 * call from an open task needs an outcome to own, so that case is the
 * checked form's, with the runtime's own spare outcome, which no other call
 * can be using then (a call entered that way makes every call inside it a
 * borrowing one). A borrowed callback reads no clock: the call it borrows
 * observed the budget as it began, the engine's interrupt handler observes
 * it once every 10000 polls of a context, and leave() observes it as the
 * call ends, so the callback is watched as any code in that call is. At
 * its entry and its return it latches only the verdicts no clock decides,
 * cancellation and the allocator's failures (CONTRACT.md § Fast queries). */
JS_PUBLIC os64_js_status_t os64_js_query_callback_with_settings(const os64_js_query_t *query,
    os64_js_realm_t *entry, const os64_js_callback_t *record,
    os64_js_callback_body_t *body, void *opaque, JSValue *value, const char **why)
{
    const char *reason = NULL;
    if (why == NULL) why = &reason;
    if (!query_open(query)) { *why = "pass is not open"; return OS64_JS_BAD_ARGUMENT; }
    os64_js_runtime_t *runtime = query->_runtime;
    os64_js_status_t refused = settings_open(runtime, why);
    if (refused != OS64_JS_OK) return refused;
    if (entry == NULL || !callback_invocable(runtime, record, body, value)) {
        *why = "a matching callback record, body and value output are required";
        return OS64_JS_BAD_ARGUMENT;
    }
    refused = settings_call_admits(runtime, entry, record->incumbent, why);
    if (refused != OS64_JS_OK) return refused;
    if (!runtime->active) {
        os64_js_outcome_t *out = &runtime->spare_outcome;
        os64_js_status_t result = os64_js_callback_with_settings(entry, OS64_JS_ABI_ID, record,
            body, opaque, value, out);
        *why = out->message;
        return result;
    }
    if (observe_sticky(runtime)) {
        *why = "runtime has failed";
        return runtime->failure;
    }
    CallbackInvocation invocation = {record, body, opaque};
    bool admitted = settings_scope_run(runtime, entry, record->incumbent, NULL,
                                       callback_settings_body, &invocation, value);
    os64_js_status_t result = !admitted ? OS64_JS_ADMISSION_REFUSED
        : JS_IsException(*value) ? OS64_JS_EXCEPTION : OS64_JS_OK;
    if (!admitted) *why = "the engine refused the settings scope";
    if (observe_sticky(runtime)) {
        *why = "runtime has failed";
        result = runtime->failure;
    }
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_quiescent(os64_js_runtime_t *runtime,
                                            const char *caller_abi,
                                            os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    /* Observe raw allocator/cancellation failure without changing the latch
     * or calling the clock beneath an entry that is still unwinding. */
    if (runtime->destroying || runtime->failure != OS64_JS_OK || runtime->allocator.failures ||
        __atomic_load_n(&runtime->cancelled, __ATOMIC_ACQUIRE))
        return status(outcome, OS64_JS_FAILED_RUNTIME, "runtime requires root cleanup");
    if (runtime->active || runtime->turn || runtime->task || runtime->checkpointing ||
        runtime->setup_calls || runtime->settings_calls || runtime->setup_realm ||
        JS_IsJobPending(runtime->engine) || JS_IsFinalizationTaskPending(runtime->engine))
        return status(outcome, OS64_JS_BUSY, "runtime has unfinished engine work");
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_realm_preflight(os64_js_runtime_t *runtime,
                                                 const char *caller_abi,
                                                 size_t required_headroom,
                                                 os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    if (os64_js_context(runtime, caller_abi, outcome) == NULL) return outcome->status;
    if (required_headroom == 0)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "positive admission headroom is required");
    /* Raw engine allocation can fail inside a callback before observe() has
     * latched it. Do not disguise that failure as a local admission refusal. */
    if (runtime->allocator.failures != 0)
        return status(outcome, OS64_JS_FAILED_RUNTIME, "engine allocator has failed");
    if (runtime->realm_count == OS64_JS_MAX_REALMS)
        return status(outcome, OS64_JS_REALM_LIMIT, "runtime realm slots are full");
    if (required_headroom > os64_js_heap_headroom(runtime))
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "insufficient engine admission headroom");
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_realm_create_with_headroom(os64_js_runtime_t *runtime,
                                                            const char *caller_abi,
                                                            size_t required_headroom,
                                                            os64_js_realm_t **out,
                                                            os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    if (out != NULL) *out = NULL;
    os64_js_status_t result = os64_js_realm_preflight(runtime, caller_abi, required_headroom, outcome);
    if (result != OS64_JS_OK) return result;
    return os64_js_realm_create(runtime, caller_abi, out, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_realm_stage(os64_js_runtime_t *runtime,
                                              const char *caller_abi,
                                              size_t required_headroom,
                                              os64_js_realm_t **out,
                                              os64_js_outcome_t *outcome)
{
    os64_js_status_t result = os64_js_realm_create_with_headroom(runtime, caller_abi,
                                                              required_headroom, out, outcome);
    if (result == OS64_JS_OK) {
        (*out)->staged = true;
        JS_InitJobGroup(&(*out)->setup_jobs, (*out)->context);
    }
    return result;
}

os64_js_status_t js_owner_runtime_stage(os64_js_runtime_t *runtime, const char *caller_abi,
    size_t required_headroom, JSOwnerTicket *out, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    os64_js_status_t result = realm_create(runtime, caller_abi, &realm, out, required_headroom, true, outcome);
    if (result == OS64_JS_OK) {
        realm->staged = true;
        JS_InitJobGroup(&realm->setup_jobs, realm->context);
    }
    return result;
}

static os64_js_status_t owner_operation_realm(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, os64_js_realm_t **realm, os64_js_outcome_t *outcome)
{
    if (!outcome) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    if (!realm_context(primary(runtime), caller_abi, outcome, false)) return outcome->status;
    if (owner_ticket_realm(runtime, ticket, realm) != JS_OWNER_OK)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    return OS64_JS_OK;
}

/* Candidate rejections are private installation failures, not host reports.
 * Releasing them must not consume a sibling's pending rejection record. */
static void setup_rejections(os64_js_realm_t *realm, os64_js_outcome_t *out)
{
    os64_js_runtime_t *runtime = realm->runtime;
    Rejection *item = runtime->rejections;
    while (item != NULL) {
        Rejection *next = item->next;
        if (&runtime->realms[item->realm_index] == realm) {
            if (out->status == OS64_JS_OK && !observe(runtime)) {
                out->status = OS64_JS_UNHANDLED_REJECTION;
                rejection_diagnostic(runtime, realm->context, item->reason, out);
            }
            rejection_unlink(runtime, rejection_place(runtime, JS_VALUE_GET_PTR(item->promise)));
            JS_FreeValueRT(runtime->engine, item->promise);
            JS_FreeValueRT(runtime->engine, item->reason);
            js_free_rt(runtime->engine, item);
        }
        item = next;
    }
}

static os64_js_status_t realm_setup(os64_js_realm_t *realm,
                                              const char *caller_abi,
                                              os64_js_realm_setup_fn installer,
                                              JSOwnerSetupBody *scoped_installer,
                                              const JSOwnerTicket *ticket,
                                              void *opaque,
                                              os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    if (realm_context(realm, caller_abi, outcome, ticket == NULL) == NULL) return outcome->status;
    if (realm->retired) return status(outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (!realm->staged || realm->setup_complete || (installer == NULL && scoped_installer == NULL))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "unused staged realm and installer are required");
    if (runtime->setup_realm != NULL)
        return status(outcome, OS64_JS_BUSY, "realm installation is executing");
    /* A local loan refusal must not disguise a raw allocator failure that
     * native code caught before the wrapper observed its terminal signal. */
    if (ticket && runtime->allocator.failures)
        return status(outcome, OS64_JS_FAILED_RUNTIME, "engine allocator has failed");
    runtime->setup_realm = realm;
    SetupCall call;
    os64_js_status_t result = setup_enter(realm, outcome, true, &call);
    if (result != OS64_JS_OK) { runtime->setup_realm = NULL; return result; }
    JSOwnerRuntimeScope scope = {.runtime=runtime, .realm=realm};
    if (ticket && js_owner_loan_begin(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            *ticket, &scope.loan) != JS_OWNER_OK) {
        result = setup_refuse(&call, OS64_JS_ADMISSION_REFUSED, "owner setup invocation capacity exhausted");
        runtime->setup_realm = NULL;
        return result;
    }
    result = setup_prepare(&call, false, 0, "<staged realm setup>");
    if (result != OS64_JS_OK) {
        runtime->setup_realm = NULL;
        if (scope.loan.serial && js_owner_loan_end(&runtime->owner.metadata->table,
                runtime->owner.metadata->incarnation, scope.loan) != JS_OWNER_OK)
            jsport_fatal("owner setup preparation unwind", __FILE__, __LINE__);
        return result;
    }
    JSJobGroup *previous = JS_SetJobGroup(runtime->engine, &realm->setup_jobs);
    if (!observe(runtime)) {
        if (ticket) result = scoped_installer(&scope, realm->context, opaque);
        else {
            owner_legacy_escape(runtime);
            result = installer(realm, realm->context, opaque);
        }
        if (result == OS64_JS_EXCEPTION) {
            JSValue error = JS_GetException(realm->context);
            outcome->status = result;
            diagnostic(runtime, realm->context, error, outcome);
            JS_FreeValue(realm->context, error);
        } else if (result != OS64_JS_OK) {
            status(outcome, result == OS64_JS_ADMISSION_REFUSED ? result : OS64_JS_BAD_ARGUMENT,
                   "native candidate installation refused");
        }
    }
    JSJobInfo info;
    while (outcome->status == OS64_JS_OK && !realm->retired && !observe(runtime) &&
           JS_PeekJobGroup(runtime->engine, &realm->setup_jobs, &info)) {
        JSContext *context = NULL;
        if (step_job_group(runtime, &realm->setup_jobs, &context, NULL) < 0) {
            JSValue error = JS_GetException(context);
            outcome->status = OS64_JS_EXCEPTION;
            diagnostic(runtime, context, error, outcome);
            JS_FreeValue(context, error);
        }
    }
    setup_rejections(realm, outcome);
    if (observe(runtime)) sticky(runtime, outcome);
    else if (realm->retired && outcome->status == OS64_JS_OK)
        status(outcome, OS64_JS_REALM_RETIRED, "candidate retired during installation");
    if (outcome->status != OS64_JS_OK) {
        realm->retired = true;
        /* Releasing either lane can enqueue transaction work through native
         * finalizers. Keep the group selected until both lanes are empty. */
        while (JS_DiscardJobGroup(runtime->engine, &realm->setup_jobs) ||
               JS_DiscardFinalizationTask(runtime->engine, &realm->setup_jobs))
            runtime->discarded_jobs++;
    } else {
        realm->setup_complete = true;
    }
    JS_SetJobGroup(runtime->engine, previous);
    runtime->setup_realm = NULL;
    result = setup_leave(&call);
    /* Candidate cleanup, group restoration and guard unwind precede loan end. */
    if (scope.loan.serial && js_owner_loan_end(&runtime->owner.metadata->table,
            runtime->owner.metadata->incarnation, scope.loan) != JS_OWNER_OK)
        jsport_fatal("owner setup invocation unwind", __FILE__, __LINE__);
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_realm_setup(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_realm_setup_fn installer, void *opaque, os64_js_outcome_t *outcome)
{
    return realm_setup(realm, caller_abi, installer, NULL, NULL, opaque, outcome);
}
os64_js_status_t js_owner_runtime_setup(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, JSOwnerSetupBody *installer, void *opaque, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    os64_js_status_t result = owner_operation_realm(runtime, caller_abi, ticket, &realm, outcome);
    if (result != OS64_JS_OK) return result;
    return realm_setup(realm, caller_abi, NULL, installer, &ticket, opaque, outcome);
}

static os64_js_status_t realm_activate(os64_js_realm_t *realm,
                                                 const char *caller_abi,
                                                 os64_js_outcome_t *outcome, bool exported)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    if (realm_context(realm, caller_abi, outcome, exported) == NULL) return outcome->status;
    if (realm->retired) return status(outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (!realm->staged || !realm->setup_complete || runtime->setup_realm != NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "candidate setup has not completed");
    JSJobInfo info;
    if (JS_PeekJobGroup(runtime->engine, &realm->setup_jobs, &info))
        return status(outcome, OS64_JS_BUSY, "candidate setup has queued work");
    if (observe(runtime)) { sticky(runtime, outcome); return outcome->status; }
    realm->staged = false;
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_realm_activate(os64_js_realm_t *realm, const char *caller_abi,
    os64_js_outcome_t *outcome)
{
    return realm_activate(realm, caller_abi, outcome, true);
}
os64_js_status_t js_owner_runtime_activate(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    os64_js_status_t result = owner_operation_realm(runtime, caller_abi, ticket, &realm, outcome);
    if (result != OS64_JS_OK) return result;
    return realm_activate(realm, caller_abi, outcome, false);
}

/* The budget's verdict inside an active budgeted call: OK, the sticky
 * failure observe() latched, or BAD_ARGUMENT outside such a call. */
static os64_js_status_t budget_status(os64_js_runtime_t *runtime)
{
    if (!runtime->active || !runtime->turn) return OS64_JS_BAD_ARGUMENT;
    return observe(runtime) ? runtime->failure : OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_check_budget(os64_js_runtime_t *runtime,
                                               const char *caller_abi,
                                               os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    os64_js_status_t result = budget_status(runtime);
    if (result == OS64_JS_OK) return OS64_JS_OK;
    if (result == OS64_JS_BAD_ARGUMENT)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "an active budgeted callback is required");
    outcome->limit = runtime->failed_limit;
    outcome->host_error = runtime->host_error;
    return status(outcome, result, "native work exceeded the active runtime budget");
}

/* ── The fast queries (os64_js_query_*, js_engine.h § THE FAST QUERIES) ──
 * Each answers what its checked form answers, from the same shared checks
 * (realm_lendable, settings_open, settings_scope_active, settings_lookup,
 * budget_status); os64_js_query_lendable and os64_js_query_settings_open
 * answer only whether a query's checks pass up to where it would resolve.
 * What a fast form leaves out is what cannot change while its pass is open,
 * the ABI the pass compared when it opened, and what only an outcome needs:
 * the outcome's zeroing and the walk that refuses an outcome in use. */
static bool query_open(const os64_js_query_t *query)
{
    return query != NULL && query->_runtime != NULL &&
        query->_incarnation == js_owner_runtime_incarnation(query->_runtime);
}

JS_PUBLIC os64_js_status_t os64_js_query_open(os64_js_runtime_t *runtime, const char *caller_abi,
    os64_js_query_t *query, os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL || query == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime, ABI and pass are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->destroying) return status(outcome, OS64_JS_FAILED_RUNTIME, "runtime is being destroyed");
    *query = (os64_js_query_t){runtime, js_owner_runtime_incarnation(runtime)};
    return OS64_JS_OK;
}

JS_PUBLIC void os64_js_query_close(os64_js_query_t *query)
{
    if (query != NULL) *query = (os64_js_query_t)OS64_JS_QUERY_INIT;
}

JS_PUBLIC JSContext *os64_js_query_realm_context(const os64_js_query_t *query, os64_js_realm_t *realm)
{
    if (!query_open(query) || realm == NULL || realm->runtime != query->_runtime) return NULL;
    const char *why;
    if (realm_lendable(realm, &why) != OS64_JS_OK) return NULL;
    owner_legacy_escape(realm->runtime);
    return realm->context;
}

JS_PUBLIC os64_js_realm_t *os64_js_query_realm_from_context(const os64_js_query_t *query, JSContext *context)
{
    if (os64_js_query_realm_context(query, primary(query != NULL ? query->_runtime : NULL)) == NULL) return NULL;
    return realm_for_context(query->_runtime, context);
}

JS_PUBLIC bool os64_js_query_lendable(const os64_js_query_t *query)
{
    if (!query_open(query)) return false;
    os64_js_realm_t *realm = primary(query->_runtime);
    const char *why;
    return realm != NULL && realm_lendable(realm, &why) == OS64_JS_OK;
}

JS_PUBLIC bool os64_js_query_settings_open(const os64_js_query_t *query)
{
    if (!query_open(query)) return false;
    const char *why;
    return settings_open(query->_runtime, &why) == OS64_JS_OK && settings_scope_active(query->_runtime);
}

JS_PUBLIC os64_js_realm_t *os64_js_query_settings_realm(const os64_js_query_t *query,
    os64_js_settings_role_t role)
{
    if (!query_open(query)) return NULL;
    const char *why;
    os64_js_status_t refused;
    if (settings_open(query->_runtime, &why) != OS64_JS_OK) return NULL;
    return settings_lookup(query->_runtime, role, &refused, &why);
}

JS_PUBLIC os64_js_realm_t *os64_js_query_origin_realm(const os64_js_query_t *query,
    os64_js_settings_role_t role)
{
    if (!query_open(query)) return NULL;
    const char *why;
    os64_js_status_t refused;
    if (settings_open(query->_runtime, &why) != OS64_JS_OK) return NULL;
    return settings_lookup_as(query->_runtime, role, true, &refused, &why);
}

JS_PUBLIC os64_js_status_t os64_js_query_budget(const os64_js_query_t *query)
{
    if (!query_open(query)) return OS64_JS_BAD_ARGUMENT;
    return budget_status(query->_runtime);
}

JS_PUBLIC os64_js_status_t os64_js_query_callback_capture(const os64_js_query_t *query,
    JSValueConst value, os64_js_callback_t *record)
{
    if (!query_open(query)) return OS64_JS_BAD_ARGUMENT;
    os64_js_runtime_t *runtime = query->_runtime;
    const char *why;
    os64_js_status_t refused = settings_open(runtime, &why);
    if (refused != OS64_JS_OK) return refused;
    if (!capture_arguments(value, record)) return OS64_JS_BAD_ARGUMENT;
    os64_js_realm_t *incumbent = settings_lookup(runtime, OS64_JS_SETTINGS_INCUMBENT, &refused, &why);
    if (incumbent == NULL) return refused;
    *record = (os64_js_callback_t){JS_DupValueRT(runtime->engine, value), runtime, incumbent};
    return OS64_JS_OK;
}

/* A set slot is read without the lock: it is written once, by the release
 * store below, so a thread that sees it non-zero sees the id whole, and
 * the lock's word is shared by every thread that runs script only while a
 * slot is first assigned (a binding calls this on nearly every host call).
 * The engine allocates into a local, so the slot has that one writer. A
 * caller that reads a slot directly is ordered after the store as long as
 * the slot passed through this function on its own thread first, which is
 * what a binding's installation does. */
JS_PUBLIC JSClassID os64_js_class_id(JSClassID *slot)
{
    if (slot == NULL) return 0;
    JSClassID id = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (id != 0) return id;
    while (__atomic_exchange_n(&class_lock, 1, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause");
    id = __atomic_load_n(slot, __ATOMIC_RELAXED);
    if (id == 0) {
        JSClassID fresh = 0;
        id = JS_NewClassID(&fresh);
        __atomic_store_n(slot, id, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&class_lock, 0, __ATOMIC_RELEASE);
    return id;
}

JS_PUBLIC bool os64_js_turn_open(const os64_js_runtime_t *runtime)
{
    return runtime != NULL && (runtime->active || runtime->turn);
}

/* ── Bytecode blobs (BYTECODE_CACHE.md § 4) ─────────────────────────────
 *
 * A blob is a fixed head and the engine's bytes:
 *
 *     "os64-jsbc 1\n"     magic, 12 bytes
 *     engine identity     OS64_JS_ENGINE_ID, 64 hex digits
 *     kind                'c', a classic script, or 'm', a module; three
 *                         zero bytes after
 *     payload length      8 bytes, little-endian
 *     payload digest      FNV-1a 64 of the payload, 8 bytes, little-endian
 *     a module's name     its length (8 bytes, little-endian), then its
 *                         bytes; a classic script has none
 *
 * JS_ReadObject trusts what it reads, so nothing reaches it that this head
 * does not describe exactly: the identity says the engine that wrote it is
 * this one (a patch can change what the compiler emits without changing
 * upstream's BC_VERSION), and the digest that the bytes are the bytes it
 * wrote. A module's name is in the head because reading a module enters it
 * in the context's modules under the name it was written with, which is
 * its identity for resolution, and no read undoes that: a module blob is
 * read only by a compile of that same name (BYTECODE_CACHE.md § 9). */
#define BLOB_MAGIC "os64-jsbc 1\n"
#define BLOB_MAGIC_LENGTH 12
#define BLOB_ENGINE_LENGTH 64
#define BLOB_KIND_CLASSIC 'c'
#define BLOB_KIND_MODULE 'm'
#define BLOB_HEAD (BLOB_MAGIC_LENGTH + BLOB_ENGINE_LENGTH + 4 + 8 + 8)

_Static_assert(sizeof(BLOB_MAGIC) - 1 == BLOB_MAGIC_LENGTH, "blob magic length");
_Static_assert(sizeof(OS64_JS_ENGINE_ID) - 1 == BLOB_ENGINE_LENGTH, "engine identity length");

static uint64_t blob_digest(const uint8_t *bytes, size_t length)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    for (size_t i = 0; i < length; i++) {
        h ^= bytes[i];
        h *= UINT64_C(0x100000001b3);
    }
    return h;
}

static void put_u64(uint8_t *at, uint64_t v)
{
    for (int i = 0; i < 8; i++) at[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get_u64(const uint8_t *at)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)at[i] << (8 * i);
    return v;
}

/* The payload of a blob this engine wrote of `want` kind — a module's, of
 * the module `name` — or NULL. */
static const uint8_t *blob_payload(const uint8_t *blob, size_t length, char want, const char *name,
                                   size_t *payload_length)
{
    if (blob == NULL || length < BLOB_HEAD ||
        os64_memcmp(blob, BLOB_MAGIC, BLOB_MAGIC_LENGTH) != 0 ||
        os64_memcmp(blob + BLOB_MAGIC_LENGTH, OS64_JS_ENGINE_ID, BLOB_ENGINE_LENGTH) != 0)
        return NULL;
    const uint8_t *kind = blob + BLOB_MAGIC_LENGTH + BLOB_ENGINE_LENGTH;
    if (kind[0] != want || kind[1] != 0 || kind[2] != 0 || kind[3] != 0)
        return NULL;
    size_t at = BLOB_HEAD;
    if (want == BLOB_KIND_MODULE) {
        size_t nlen = os64_strlen(name);
        if (length - at < 8 || get_u64(blob + at) != nlen || length - at - 8 < nlen ||
            os64_memcmp(blob + at + 8, name, nlen) != 0)
            return NULL;
        at += 8 + nlen;
    }
    uint64_t said = get_u64(kind + 4);
    if (said != length - at) return NULL;
    const uint8_t *payload = blob + at;
    if (get_u64(kind + 12) != blob_digest(payload, (size_t)said)) return NULL;
    *payload_length = (size_t)said;
    return payload;
}

/* The compiled script `function` as a blob, into the bytecode's `kept`.
 * Keeping is the host's convenience, never the script's work: a write that
 * runs out of the runtime's memory leaves nothing, and its refusal is taken
 * back off the allocator's sticky flags, since nothing of the engine's
 * state was half made (the writer frees all it took on failure).
 * The writer is judged by the allocator, not by its answer: upstream's
 * returns what it wrote whatever a failed growth of its buffer or a failed
 * atom index left out of it, a payload that reads back as a broken function
 * (yonder's round trip, under a cut allocation, crashed running one). So a
 * write the allocator refused anything during is no blob. */
static void blob_keep(os64_js_realm_t *realm, JSValueConst value, os64_js_bytecode_t *bytecode, char kind_of,
                      const char *name)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    unsigned failures = runtime->allocator.failures;
    size_t size = 0;
    uint8_t *payload = JS_WriteObject(realm->context, &size, value, JS_WRITE_OBJ_BYTECODE);
    if (payload == NULL || runtime->allocator.failures != failures) {
        if (payload != NULL) js_free(realm->context, payload);
        discard_exception(realm->context);
        runtime->allocator.failures = failures;
        return;
    }
    size_t nlen = kind_of == BLOB_KIND_MODULE ? os64_strlen(name) : 0;
    size_t head = BLOB_HEAD + (kind_of == BLOB_KIND_MODULE ? 8 + nlen : 0);
    uint8_t *blob = size <= SIZE_MAX - head ? os64_malloc(head + size) : NULL;
    if (blob != NULL) {
        os64_memcpy(blob, BLOB_MAGIC, BLOB_MAGIC_LENGTH);
        os64_memcpy(blob + BLOB_MAGIC_LENGTH, OS64_JS_ENGINE_ID, BLOB_ENGINE_LENGTH);
        uint8_t *kind = blob + BLOB_MAGIC_LENGTH + BLOB_ENGINE_LENGTH;
        kind[0] = (uint8_t)kind_of;
        kind[1] = kind[2] = kind[3] = 0;
        put_u64(kind + 4, size);
        put_u64(kind + 12, blob_digest(payload, size));
        if (kind_of == BLOB_KIND_MODULE) {
            put_u64(blob + BLOB_HEAD, nlen);
            os64_memcpy(blob + BLOB_HEAD + 8, name, nlen);
        }
        os64_memcpy(blob + head, payload, size);
        bytecode->kept = blob;
        bytecode->kept_length = head + size;
    }
    js_free(realm->context, payload);
}

/* The script to run: the blob's, read under `source_name`, when it is this
 * engine's and whole; else the source compiled, its blob kept when asked.
 * A read the engine refuses is a miss like any other, unless the runtime
 * failed under it (its memory, its deadline), which is sticky as a
 * compile's failure would be. Unlike the writer (blob_keep), the reader
 * answers every allocation it is refused with an exception: the suite's
 * read sweep refuses each in turn, and none comes back a function. */
static JSValue prepare(os64_js_realm_t *realm, const char *source, size_t length,
                       const char *source_name, os64_js_bytecode_t *bytecode)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    size_t payload_length = 0;
    const uint8_t *payload =
        blob_payload(bytecode->blob, bytecode->blob_length, BLOB_KIND_CLASSIC, NULL, &payload_length);
    if (payload != NULL) {
        JSValue function = JS_ReadObjectNamed(realm->context, payload, payload_length,
                                              JS_READ_OBJ_BYTECODE, source_name);
        if (JS_VALUE_GET_TAG(function) == JS_TAG_FUNCTION_BYTECODE) {
            bytecode->from_blob = true;
            return function;
        }
        if (JS_IsException(function)) {
            if (observe(runtime)) return function;
            discard_exception(realm->context);
        } else {
            JS_FreeValue(realm->context, function);
        }
    }
    JSValue function = JS_Eval(realm->context, source, length, source_name,
                               JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (!JS_IsException(function) && bytecode->keep) blob_keep(realm, function, bytecode, BLOB_KIND_CLASSIC, NULL);
    return function;
}

#ifdef OS64_JS_BYTECODE_ROUND_TRIP
/* The test build's oracle (BYTECODE_CACHE.md § 8), never a product build:
 * every classic evaluation is compiled under a name of its own, written,
 * read back under its real name and run from what was read, so a host
 * suite run in this build proves everything it proves through the blob.
 * A compile that throws is compiled again under its real name, for the
 * error the suite expects, and so is one whose blob could not be had for
 * memory (a suite's injected failure lands on the trip's own allocations);
 * a blob made and then not read back is fatal. */
size_t os64_js_round_trips, os64_js_round_trips_skipped;

static JSValue round_trip(os64_js_realm_t *realm, const char *source, size_t length,
                          const char *source_name)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    os64_js_bytecode_t written = {.keep = true};
    JSValue function = prepare(realm, source, length, "os64-round-trip", &written);
    if (JS_IsException(function)) {
        if (observe(runtime)) return function;
        discard_exception(realm->context);
        return JS_Eval(realm->context, source, length, source_name,
                       JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    }
    JS_FreeValue(realm->context, function);
    if (written.kept == NULL) {
        if (observe(runtime)) return JS_EXCEPTION;
        os64_js_round_trips_skipped++;
        return JS_Eval(realm->context, source, length, source_name,
                       JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    }
    os64_js_bytecode_t read = {.blob = written.kept, .blob_length = written.kept_length};
    function = prepare(realm, source, length, source_name, &read);
    os64_free(written.kept);
    if (!JS_IsException(function) && !read.from_blob)
        jsport_fatal("bytecode round trip: a blob was not read back", __FILE__, __LINE__);
    os64_js_round_trips += read.from_blob;
    return function;
}
#endif

typedef struct {
    os64_js_realm_t *realm;
    const char *source, *source_name;
    size_t length;
    os64_js_bytecode_t *bytecode;
} EvalBody;

/* `value`, the evaluation's completion, into `out` as os64_js_string_result_t
 * says. The engine's UTF-8 keeps a lone surrogate as its three bytes
 * (ED A0..BF xx), which the replacement character's three bytes overwrite in
 * place. A copy the engine's memory refuses leaves nothing half made, so its
 * refusal is taken back off the allocator's sticky flags, as blob_keep's is. */
static void string_take(os64_js_realm_t *realm, JSValueConst value, os64_js_string_result_t *out)
{
    if (!JS_IsString(value)) return;
    os64_js_runtime_t *runtime = realm->runtime;
    unsigned failures = runtime->allocator.failures;
    size_t length = 0;
    const char *text = JS_ToCStringLen(realm->context, &length, value);
    if (text == NULL) {
        discard_exception(realm->context);
        runtime->allocator.failures = failures;
        out->kind = OS64_JS_STRING_NO_MEMORY;
        return;
    }
    char *copy = length <= out->cap ? os64_malloc(length + 1) : NULL;
    if (copy == NULL) {
        out->kind = length > out->cap ? OS64_JS_STRING_TOO_LONG : OS64_JS_STRING_NO_MEMORY;
    } else {
        os64_memcpy(copy, text, length);
        copy[length] = '\0';
        for (size_t i = 0; i + 2 < length; ++i)
            if ((uint8_t)copy[i] == 0xED && ((uint8_t)copy[i + 1] & 0xE0) == 0xA0) {
                copy[i] = (char)0xEF;
                copy[i + 1] = (char)0xBF;
                copy[i + 2] = (char)0xBD;
                i += 2;
            }
        out->kind = OS64_JS_STRING_GIVEN;
        out->text = copy;
        out->length = length;
    }
    JS_FreeCString(realm->context, text);
}

static JSValue eval_body(JSContext *context, void *opaque)
{
    EvalBody *call = opaque;
    os64_js_realm_t *realm = call->realm;
    const char *source = call->source, *source_name = call->source_name;
    size_t length = call->length;
    os64_js_bytecode_t *bytecode = call->bytecode;
    JSValue value;
#ifdef OS64_JS_BYTECODE_ROUND_TRIP
    if (bytecode == NULL) {
        value = round_trip(realm, source, length, source_name);
        if (!JS_IsException(value)) value = JS_EvalFunction(context, value);
    } else {
#else
    if (bytecode == NULL && realm->runtime->ledger == NULL) {
        value = JS_Eval(context, source, length, source_name, JS_EVAL_TYPE_GLOBAL);
    } else if (bytecode == NULL) {
        /* Measured: the compile and the run JS_Eval would make as one, made
         * apart so the ledger can tell them apart. */
        ledger_begin(realm->runtime, LEDGER_COMPILE);
        value = JS_Eval(context, source, length, source_name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        ledger_end(realm->runtime);
        if (!JS_IsException(value)) value = JS_EvalFunction(context, value);
    } else {
#endif
        ledger_begin(realm->runtime, LEDGER_COMPILE);
        value = prepare(realm, source, length, source_name, bytecode);
        ledger_end(realm->runtime);
        if (!JS_IsException(value)) value = JS_EvalFunction(context, value);
    }
    if (realm->runtime->string_result != NULL && !JS_IsException(value))
        string_take(realm, value, realm->runtime->string_result);
    return value;
}

/* Invoke under the caller's admitted guard and budget. The returned value
 * and diagnostics finish before the caller releases its temporary roots. */
static void invoke_body(os64_js_realm_t *realm, os64_js_settings_body_t *body,
    void *opaque, bool scoped, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm->runtime;
    realm->evaluated = true;
    JSValue value = runtime->host_settings_enabled
        ? host_settings_dispatch(realm, NULL, body, opaque, outcome, scoped)
        : body(realm->context, opaque);
    if (JS_IsException(value)) {
        JSValue error = JS_GetException(realm->context);
        caught(runtime, realm->context, error);
        outcome->status = OS64_JS_EXCEPTION;
        diagnostic(runtime, realm->context, error, outcome);
        JS_FreeValue(realm->context, error);
    }
    JS_FreeValue(realm->context, value);
}

/* Source and scoped native execution open a fresh turn. Task borrowers use
 * invoke_body directly, preserving the open task's deadline and counters. */
static os64_js_status_t execute_body(os64_js_realm_t *realm, const char *source_name,
    os64_js_settings_body_t *body, void *opaque, bool scoped, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    int64_t now = os64_micros();
    if (now < 0) latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, now);
    else if (runtime->limits.execution_ms * 1000 > (uint64_t)(INT64_MAX - now))
        return OS64_JS_BAD_ARGUMENT;
    else {
        runtime->jobs = 0;
        runtime->discarded_jobs = 0;
        runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), source_name);
        runtime->deadline = now + (int64_t)(runtime->limits.execution_ms * 1000);
        runtime->turn = true;
        runtime->turn_owner = realm;
        marker_phase(runtime, false);
        invoke_body(realm, body, opaque, scoped, outcome);
        marker_phase(runtime, true);
    }
    return OS64_JS_OK;
}

/* Both buffer and file entry points own an accounted, terminated source here.
 * Loading and source copying finish before the execution deadline starts; a
 * blob's read and a compile are inside it, as the compile always was. */
static os64_js_status_t evaluate(os64_js_realm_t *realm, const char *source,
    size_t length, const char *source_name, os64_js_bytecode_t *bytecode, os64_js_outcome_t *outcome)
{
    EvalBody call = {realm, source, source_name, length, bytecode};
    return execute_body(realm, source_name, eval_body, &call, false, outcome);
}

static os64_js_status_t eval_text_owner(os64_js_runtime_t *runtime, os64_js_realm_t *realm,
    const void *source, size_t length, const char *source_name, os64_js_bytecode_t *bytecode,
    os64_js_outcome_t *outcome, const char *owner_abi, const JSOwnerTicket *ticket, JSOwnerLoan *loan)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (ticket) {
        if (!owner_abi) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "owner ABI is required");
        if (os64_strcmp(owner_abi, OS64_JS_ABI_ID))
            return refuse(runtime, outcome, OS64_JS_ABI_MISMATCH, "owner header ABI mismatch");
        if (owner_ticket_realm(runtime, *ticket, &realm) != JS_OWNER_OK)
            return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    }
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if ((source == NULL && length != 0) || source_name == NULL) {
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "source bytes and name are required");
    }
    if (runtime->turn || JS_IsJobPending(runtime->engine)) {
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    }
    if (length > runtime->limits.source_bytes) {
        runtime->jobs = 0;
        runtime->discarded_jobs = 0;
        runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), source_name);
        latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_SOURCE, 0);
        return leave(runtime, outcome);
    }
    if (observe(runtime)) return leave(runtime, outcome);
    if (ticket && js_owner_loan_begin(&runtime->owner.metadata->table,
            runtime->owner.metadata->incarnation, *ticket, loan) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner invocation capacity exhausted");
    char *copy = js_malloc_rt(runtime->engine, length + 1);
    if (copy == NULL) return leave(runtime, outcome);
    if (length != 0) os64_memcpy(copy, source, length);
    copy[length] = 0;
    result = evaluate(realm, copy, length, source_name, bytecode, outcome);
    js_free_rt(runtime->engine, copy);
    if (result == OS64_JS_BAD_ARGUMENT)
        return refuse(runtime, outcome, result, "deadline is not representable");
    return leave(runtime, outcome);
}

static os64_js_status_t eval_text(os64_js_realm_t *realm, const void *source, size_t length,
    const char *name, os64_js_bytecode_t *bytecode, os64_js_outcome_t *outcome)
{
    return eval_text_owner(realm ? realm->runtime : NULL, realm, source, length, name,
        bytecode, outcome, NULL, NULL, NULL);
}

JS_PUBLIC os64_js_status_t os64_js_eval(os64_js_runtime_t *runtime,
                                      const void *source, size_t length,
                                      const char *source_name,
                                      os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm = primary(runtime);
    return eval_text(realm, source, length, source_name, NULL, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_drain_jobs(os64_js_runtime_t *runtime,
                                            uint64_t slice_jobs,
                                            os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (slice_jobs == 0) {
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "job slice must be positive");
    }
    if (runtime->task)
        return refuse(runtime, outcome, OS64_JS_BUSY, "a task is open; its checkpoints drain jobs");
    if (!runtime->turn && JS_IsJobPending(runtime->engine))
        jsport_fatal("jobs outside a runtime turn", __FILE__, __LINE__);
    if (runtime->turn) marker_phase(runtime, true);
    uint64_t count = 0;
    while (JS_IsJobPending(runtime->engine) && count < slice_jobs && !observe(runtime)) {
        count++;
        JSContext *context = NULL, *report = NULL;
        if (step_job_group(runtime, NULL, &context, &report) < 0) {
            if (context == NULL) jsport_fatal("job context lifetime", __FILE__, __LINE__);
            JSValue error = JS_GetException(context);
            if (report) caught(runtime, report, error);
            outcome->status = OS64_JS_EXCEPTION;
            diagnostic(runtime, context, error, outcome);
            JS_FreeValue(context, error);
            break;
        }
    }
    if (outcome->status == OS64_JS_OK && JS_IsJobPending(runtime->engine))
        outcome->status = OS64_JS_MORE_JOBS;
    return leave(runtime, outcome);
}

static os64_js_status_t complete_run(os64_js_runtime_t *runtime,
                                    os64_js_status_t result,
                                    os64_js_outcome_t *outcome)
{
    if (result != OS64_JS_OK) return result;
    while (outcome->jobs_pending) {
        result = os64_js_drain_jobs(runtime, UINT64_MAX, outcome);
        if (result != OS64_JS_OK && result != OS64_JS_MORE_JOBS) return result;
    }
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_realm_run(os64_js_realm_t *realm,
                                     const void *source, size_t length,
                                     const char *source_name,
                                     os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    return complete_run(runtime, eval_text(realm, source, length, source_name, NULL, outcome), outcome);
}

JS_PUBLIC os64_js_status_t os64_js_realm_run_string(os64_js_realm_t *realm,
                                     const void *source, size_t length,
                                     const char *source_name,
                                     os64_js_string_result_t *result,
                                     os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (result == NULL) {
        os64_js_status_t entered = enter(runtime, outcome);
        if (entered != OS64_JS_OK) return entered;
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "a string result is required");
    }
    result->kind = OS64_JS_STRING_NONE;
    result->text = NULL;
    result->length = 0;
    if (runtime == NULL)
        return complete_run(runtime, eval_text(realm, source, length, source_name, NULL, outcome), outcome);
    /* A run asked inside another's turn is refused BUSY before it
     * evaluates; putting the field back leaves the outer run's result
     * where its value lands. */
    os64_js_string_result_t *saved = runtime->string_result;
    runtime->string_result = result;
    os64_js_status_t status = eval_text(realm, source, length, source_name, NULL, outcome);
    runtime->string_result = saved;
    status = complete_run(runtime, status, outcome);
    /* A runtime that failed after the value was read, in this turn's end or
     * its jobs, gives no string: a failed run leaves NONE. */
    if (runtime->failure != OS64_JS_OK) {
        os64_free(result->text);
        result->kind = OS64_JS_STRING_NONE;
        result->text = NULL;
        result->length = 0;
    }
    return status;
}

os64_js_status_t js_owner_runtime_run(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, const void *source, size_t length, const char *name, os64_js_outcome_t *outcome)
{
    JSOwnerLoan loan = {0};
    os64_js_status_t result = eval_text_owner(runtime, NULL, source, length, name, NULL,
        outcome, caller_abi, &ticket, &loan);
    result = complete_run(runtime, result, outcome);
    /* The same admitted loan spans copying, execution, diagnostic/value
     * cleanup and draining. Reentrant holder close cannot end this record. */
    if (loan.serial && js_owner_loan_end(&runtime->owner.metadata->table,
            runtime->owner.metadata->incarnation, loan) != JS_OWNER_OK)
        jsport_fatal("owner invocation unwind", __FILE__, __LINE__);
    return result;
}

JSOwnerStatus js_owner_scope_owner(const JSOwnerRuntimeScope *scope, JSOwnerId *out)
{
    if (!scope) return JS_OWNER_INVALID;
    OwnerMetadata *metadata = scope->runtime->owner.metadata;
    return js_owner_loan_owner(&metadata->table, metadata->incarnation, scope->loan, out);
}
JSOwnerStatus js_owner_scope_settings(const JSOwnerRuntimeScope *scope,
    os64_js_settings_role_t role, JSOwnerSettingsSnapshot *out)
{
    if (!scope || !out || !settings_role_valid(role)) return JS_OWNER_INVALID;
    JSOwnerId admitting;
    JSOwnerStatus result = js_owner_scope_owner(scope, &admitting);
    if (result != JS_OWNER_OK) return result;
    os64_js_runtime_t *runtime = scope->runtime;
    if (runtime->destroying || !runtime->active || !runtime->turn || !runtime->settings_calls)
        return JS_OWNER_INVALID;
    JSContext *context = settings_context(runtime, role);
    JSOwnerSettingsSnapshot snapshot = {.admitting_owner=admitting, .kind=JS_OWNER_SETTINGS_ABSENT};
    if (context) {
        snapshot.kind = JS_OWNER_SETTINGS_UNMAPPED;
        os64_js_realm_t *realm = realm_for_context(runtime, context);
        OwnerBinding *binding = owner_realm_binding(runtime, realm);
        if (binding) {
            snapshot.kind = JS_OWNER_SETTINGS_MAPPED;
            snapshot.realm = (JSOwnerRealmSnapshot){.owner=binding->owner, .primary=realm == primary(runtime),
                .staged=realm->staged, .retired=realm->retired, .failed=realm->failed};
        }
    }
    *out = snapshot;
    return JS_OWNER_OK;
}
JSOwnerStatus js_owner_scope_promote(JSOwnerRuntimeScope *scope, JSOwnerTicket *out)
{
    if (!scope) return JS_OWNER_INVALID;
    OwnerMetadata *metadata = scope->runtime->owner.metadata;
    return js_owner_loan_promote(&metadata->table, metadata->incarnation, scope->loan, out);
}
JSOwnerStatus js_owner_scope_export(JSOwnerRuntimeScope *scope, JSContext **out)
{
    if (!out) return JS_OWNER_INVALID;
    JSOwnerId owner;
    JSOwnerStatus result = js_owner_scope_owner(scope, &owner);
    if (result != JS_OWNER_OK) return result;
    os64_js_outcome_t outcome;
    JSContext *context = realm_context(scope->realm, OS64_JS_ABI_ID, &outcome, true);
    if (!context) return JS_OWNER_INVALID;
    *out = context;
    return JS_OWNER_OK;
}

bool js_owner_callback_summary(const os64_js_runtime_t *runtime, JSOwnerCallbackSummary *out)
{
    if (!runtime || !out || !runtime->metadata_selected) return false;
    const OwnerMetadata *metadata = runtime->owner.metadata;
    if (!metadata->callback_capacity) return false;
    JSOwnerCallbackSummary summary = {.incarnation=metadata->incarnation,
        .capacity=metadata->callback_capacity, .invocations=metadata->callback_invocations};
    for (size_t i = 0; i < metadata->callback_capacity; i++) {
        OwnerCallbackState state = metadata->callbacks[i].state;
        summary.live += state == OWNER_CALLBACK_LIVE;
        summary.closing += state == OWNER_CALLBACK_QUEUED || state == OWNER_CALLBACK_CLEARING;
    }
    *out = summary;
    return true;
}
static JSOwnerStatus owner_callback_find(os64_js_runtime_t *runtime, JSOwnerCallbackKey key,
    OwnerCallback **out)
{
    if (!runtime || !runtime->metadata_selected || !runtime->owner.metadata->callback_capacity ||
        !key.incarnation || !key.serial) return JS_OWNER_INVALID;
    OwnerMetadata *metadata = runtime->owner.metadata;
    if (key.incarnation != metadata->incarnation) return JS_OWNER_FOREIGN;
    for (size_t i = 0; i < metadata->callback_capacity; i++) {
        OwnerCallback *cell = &metadata->callbacks[i];
        if (cell->state == OWNER_CALLBACK_LIVE && cell->serial == key.serial) {
            *out = cell;
            return JS_OWNER_OK;
        }
    }
    return JS_OWNER_STALE;
}
/* Native finalizers may invalidate another key; the outer cleanup releases
 * queued payloads. Capture is blocked until the loop ends, bounding its work
 * by the reserved cells without another native cleanup recursion layer. */
static void owner_callbacks_cleanup(os64_js_runtime_t *runtime, JSValue value)
{
    OwnerMetadata *metadata = runtime->owner.metadata;
    bool nested = metadata->callback_cleaning, borrowed = runtime->active;
    if (!borrowed) {
        runtime->active = true;
        JS_UpdateStackTop(runtime->engine);
    }
    metadata->callback_cleaning = true;
    JS_FreeValueRT(runtime->engine, value);
    if (!nested) {
        for (;;) {
            OwnerCallback *cell = NULL;
            for (size_t i = 0; i < metadata->callback_capacity; i++) {
                if (metadata->callbacks[i].state == OWNER_CALLBACK_QUEUED) {
                    cell = &metadata->callbacks[i];
                    break;
                }
            }
            if (!cell) break;
            cell->state = OWNER_CALLBACK_CLEARING;
            JSValue held = cell->value;
            cell->value = JS_UNDEFINED;
            JS_FreeValueRT(runtime->engine, held);
            if (js_owner_ticket_close(&metadata->table, metadata->incarnation, cell->incumbent) != JS_OWNER_OK)
                jsport_fatal("callback incumbent cleanup", __FILE__, __LINE__);
            *cell = (OwnerCallback){.value=JS_UNDEFINED};
        }
        metadata->callback_cleaning = false;
    }
    if (!borrowed) runtime->active = false;
}
JSOwnerStatus js_owner_callback_close(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerCallbackKey key)
{
    if (!caller_abi || os64_strcmp(caller_abi, OS64_JS_ABI_ID)) return JS_OWNER_INVALID;
    OwnerCallback *cell;
    JSOwnerStatus result = owner_callback_find(runtime, key, &cell);
    if (result != JS_OWNER_OK) return result;
    cell->serial = 0;
    cell->state = OWNER_CALLBACK_QUEUED;
    owner_callbacks_cleanup(runtime, JS_UNDEFINED);
    return JS_OWNER_OK;
}
JSOwnerStatus js_owner_callback_capture(JSOwnerRuntimeScope *scope, const char *caller_abi,
    JSValueConst callback, JSOwnerCallbackKey *out)
{
    if (!scope || !caller_abi || os64_strcmp(caller_abi, OS64_JS_ABI_ID) ||
        !out || !JS_IsObject(callback)) return JS_OWNER_INVALID;
    os64_js_runtime_t *runtime = scope->runtime;
    OwnerMetadata *metadata = runtime->owner.metadata;
    if (!metadata->callback_capacity || metadata->callback_cleaning || runtime->destroying ||
        runtime->setup_realm || runtime->failure != OS64_JS_OK || runtime->allocator.failures ||
        __atomic_load_n(&runtime->cancelled, __ATOMIC_ACQUIRE)) return JS_OWNER_INVALID;
    JSOwnerSettingsSnapshot facts;
    if (js_owner_scope_settings(scope, OS64_JS_SETTINGS_INCUMBENT, &facts) != JS_OWNER_OK ||
        facts.kind != JS_OWNER_SETTINGS_MAPPED || facts.realm.retired || facts.realm.failed || facts.realm.staged)
        return JS_OWNER_INVALID;
    size_t index = 0;
    while (index < metadata->callback_capacity && metadata->callbacks[index].state != OWNER_CALLBACK_FREE) index++;
    if (index == metadata->callback_capacity) return JS_OWNER_CAPACITY;
    uint64_t serial;
    JSOwnerStatus result = js_owner_callback_serial_next(&metadata->callback_serial, &serial);
    if (result != JS_OWNER_OK) return result;
    JSOwnerTicket incumbent;
    result = js_owner_ticket_open(&metadata->table, metadata->incarnation, facts.realm.owner, &incumbent);
    if (result != JS_OWNER_OK) return result;
    metadata->callbacks[index] = (OwnerCallback){.serial=serial, .incumbent=incumbent,
        .value=JS_DupValueRT(runtime->engine, callback), .state=OWNER_CALLBACK_LIVE};
    *out = (JSOwnerCallbackKey){metadata->incarnation, serial};
    return JS_OWNER_OK;
}
static void owner_callbacks_shutdown(os64_js_runtime_t *runtime)
{
    if (!runtime->metadata_selected || !runtime->owner.metadata->callback_capacity) return;
    OwnerMetadata *metadata = runtime->owner.metadata;
    for (size_t i = 0; i < metadata->callback_capacity; i++) {
        OwnerCallback *cell = &metadata->callbacks[i];
        if (cell->state == OWNER_CALLBACK_LIVE) {
            cell->serial = 0;
            cell->state = OWNER_CALLBACK_QUEUED;
        }
    }
    owner_callbacks_cleanup(runtime, JS_UNDEFINED);
}
typedef struct {
    JSOwnerRuntimeScope scope;
    JSOwnerScopedBody *body;
    void *opaque;
} OwnerScopedCall;
static JSValue owner_scoped_body(JSContext *context, void *opaque)
{
    OwnerScopedCall *call = opaque;
    return call->body(&call->scope, context, call->opaque);
}
typedef struct {
    OwnerScopedCall call;
    os64_js_outcome_t *outcome;
    JSOwnerCallbackBody *callback_body;
    JSValue callback;
    bool callback_held;
} OwnerSettingsInvocation;
static JSValue owner_settings_invoke(JSContext *context, void *opaque)
{
    OwnerSettingsInvocation *invocation = opaque;
    os64_js_runtime_t *runtime = invocation->call.scope.runtime;
    JSValue value = invocation->callback_body
        ? invocation->callback_body(&invocation->call.scope, context, invocation->callback, invocation->call.opaque)
        : owner_scoped_body(context, &invocation->call);
    if (JS_IsException(value)) {
        JSValue error = JS_GetException(context);
        invocation->outcome->status = OS64_JS_EXCEPTION;
        diagnostic(invocation->call.scope.runtime, context, error, invocation->outcome);
        if (invocation->callback_body) owner_callbacks_cleanup(runtime, error);
        else JS_FreeValue(context, error);
    }
    if (invocation->callback_body) owner_callbacks_cleanup(runtime, value);
    else JS_FreeValue(context, value);
    if (invocation->callback_held) {
        invocation->callback_held = false;
        owner_callbacks_cleanup(runtime, invocation->callback);
        runtime->owner.metadata->callback_invocations--;
    }
    return JS_UNDEFINED;
}
static os64_js_status_t owner_with_settings(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket entry_ticket, const JSOwnerTicket *incumbent_ticket,
    JSOwnerScopedBody *body, void *opaque, os64_js_outcome_t *outcome,
    const JSOwnerCallbackKey *callback_key, JSOwnerCallbackBody *callback_body)
{
    os64_js_status_t result = settings_ready(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    if ((!callback_key && !body) || (callback_key && !callback_body))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "settings body is required");
    OwnerCallback *callback = NULL;
    JSOwnerTicket captured_incumbent;
    if (callback_key) {
        if (owner_callback_find(runtime, *callback_key, &callback) != JS_OWNER_OK)
            return status(outcome, OS64_JS_ADMISSION_REFUSED, "callback key does not resolve");
        captured_incumbent = callback->incumbent;
        incumbent_ticket = &captured_incumbent;
    }
    os64_js_realm_t *entry, *incumbent = NULL;
    if (owner_ticket_realm(runtime, entry_ticket, &entry) != JS_OWNER_OK)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "entry ticket does not resolve");
    result = settings_eligible(runtime, entry, outcome);
    if (result != OS64_JS_OK) return result;
    if (incumbent_ticket) {
        if (owner_ticket_realm(runtime, *incumbent_ticket, &incumbent) != JS_OWNER_OK)
            return status(outcome, OS64_JS_ADMISSION_REFUSED, "incumbent ticket does not resolve");
        result = settings_eligible(runtime, incumbent, outcome);
        if (result != OS64_JS_OK) return result;
    }
    bool borrowed = runtime->active;
    if (!runtime->turn || (!borrowed && !runtime->task))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "settings require an active turn or open task");
    if (observe(runtime)) { sticky(runtime, outcome); return outcome->status; }
    OwnerSettingsInvocation invocation = {
        .call={.scope={.runtime=runtime, .realm=entry}, .body=body, .opaque=opaque},
        .outcome=outcome, .callback_body=callback_body};
    JSOwnerLoan incumbent_loan = {0};
    OwnerMetadata *metadata = runtime->owner.metadata;
    if (js_owner_loan_begin(&metadata->table, metadata->incarnation,
            entry_ticket, &invocation.call.scope.loan) != JS_OWNER_OK)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "entry invocation capacity exhausted");
    if (incumbent && js_owner_loan_begin(&metadata->table, metadata->incarnation,
            *incumbent_ticket, &incumbent_loan) != JS_OWNER_OK) {
        status(outcome, OS64_JS_ADMISSION_REFUSED, "incumbent invocation capacity exhausted");
    } else if (borrowed || enter(runtime, outcome) == OS64_JS_OK) {
        if (callback) {
            invocation.callback = JS_DupValueRT(runtime->engine, callback->value);
            invocation.callback_held = true;
            metadata->callback_invocations++;
        }
        SettingsCall call = {runtime->settings_calls, entry, outcome, owner_settings_invoke, &invocation};
        runtime->settings_calls = &call;
        JSValue value = JS_UNDEFINED;
        bool admitted = JS_RunWithSettings(entry->context, incumbent ? incumbent->context : NULL,
                                          scoped_settings_body, &call, &value);
        JS_FreeValue(entry->context, value);
        if (invocation.callback_held) {
            invocation.callback_held = false;
            owner_callbacks_cleanup(runtime, invocation.callback);
            metadata->callback_invocations--;
        }
        runtime->settings_calls = call.previous;
        if (!admitted) status(outcome, OS64_JS_ADMISSION_REFUSED, "the engine refused the settings scope");
        if (observe(runtime)) sticky(runtime, outcome);
        outcome->jobs_pending = JS_IsJobPending(runtime->engine);
        outcome->jobs_executed = runtime->jobs;
        outcome->jobs_discarded = runtime->discarded_jobs;
        if (!borrowed) {
            runtime->active_outcome = NULL;
            ledger_deactivate(runtime);
            runtime->active = false;
        }
    }
    /* End role loans after settings/value cleanup and any guard opened here. */
    if (incumbent_loan.serial && js_owner_loan_end(&metadata->table, metadata->incarnation,
            incumbent_loan) != JS_OWNER_OK)
        jsport_fatal("owner incumbent settings unwind", __FILE__, __LINE__);
    if (js_owner_loan_end(&metadata->table, metadata->incarnation, invocation.call.scope.loan) != JS_OWNER_OK)
        jsport_fatal("owner entry settings unwind", __FILE__, __LINE__);
    return outcome->status;
}
os64_js_status_t js_owner_runtime_with_settings(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket entry, const JSOwnerTicket *incumbent, JSOwnerScopedBody *body,
    void *opaque, os64_js_outcome_t *outcome)
{
    return owner_with_settings(runtime, caller_abi, entry, incumbent, body, opaque, outcome, NULL, NULL);
}
os64_js_status_t js_owner_callback_invoke(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerCallbackKey key, JSOwnerTicket entry, JSOwnerCallbackBody *body,
    void *opaque, os64_js_outcome_t *outcome)
{
    return owner_with_settings(runtime, caller_abi, entry, NULL, NULL, opaque, outcome, &key, body);
}
os64_js_status_t js_owner_runtime_scoped_run(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, const char *name, JSOwnerScopedBody *body, void *opaque, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (!caller_abi) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "owner ABI is required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID))
        return refuse(runtime, outcome, OS64_JS_ABI_MISMATCH, "owner header ABI mismatch");
    os64_js_realm_t *realm;
    if (owner_ticket_realm(runtime, ticket, &realm) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (!name || !body) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "scope name and body are required");
    if (runtime->turn || JS_IsJobPending(runtime->engine))
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    if (observe(runtime)) return leave(runtime, outcome);
    OwnerScopedCall call = {.scope={.runtime=runtime, .realm=realm}, .body=body, .opaque=opaque};
    if (js_owner_loan_begin(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            ticket, &call.scope.loan) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner invocation capacity exhausted");
    result = execute_body(realm, name, owner_scoped_body, &call, true, outcome);
    result = result == OS64_JS_BAD_ARGUMENT
        ? refuse(runtime, outcome, result, "deadline is not representable") : leave(runtime, outcome);
    result = complete_run(runtime, result, outcome);
    /* The scope's view and returned value cleanup precede its loan's end. */
    if (js_owner_loan_end(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            call.scope.loan) != JS_OWNER_OK)
        jsport_fatal("owner scoped invocation unwind", __FILE__, __LINE__);
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_realm_run_bytecode(os64_js_realm_t *realm,
                                              const void *source, size_t length,
                                              const char *source_name,
                                              os64_js_bytecode_t *bytecode,
                                              os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (bytecode == NULL) {
        os64_js_status_t result = enter(runtime, outcome);
        if (result != OS64_JS_OK) return result;
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "bytecode is required");
    }
    bytecode->kept = NULL;
    bytecode->kept_length = 0;
    bytecode->from_blob = false;
    return complete_run(runtime, eval_text(realm, source, length, source_name, bytecode, outcome),
                        outcome);
}

JS_PUBLIC os64_js_status_t os64_js_run_file(os64_js_runtime_t *runtime,
                                          const char *path,
                                          os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm = primary(runtime);
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (path == NULL || path[0] == 0)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "file path is required");
    if (runtime->turn || JS_IsJobPending(runtime->engine))
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    if (observe(runtime)) return leave(runtime, outcome);
    int64_t opened = os64_open(path, "r");
    if (opened < 0) {
        latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, opened);
        runtime->jobs = 0;
        runtime->discarded_jobs = 0;
        runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), path);
        return leave(runtime, outcome);
    }
    size_t capacity = runtime->limits.source_bytes < 4096
        ? runtime->limits.source_bytes + 1 : 4096;
    size_t length = 0;
    char *source = js_malloc_rt(runtime->engine, capacity);
    while (source != NULL && !observe(runtime)) {
        if (length == runtime->limits.source_bytes) {
            char extra;
            int64_t n = os64_read((int32_t)opened, &extra, 1);
            if (n < 0) latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, n);
            else if (n != 0) latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_SOURCE, 0);
            break;
        }
        if (length + 1 == capacity) {
            /* The current buffer can terminate an exact-boundary file. Probe
             * for more input before charging a larger allocation. */
            char extra;
            int64_t n = os64_read((int32_t)opened, &extra, 1);
            if (n < 0) { latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, n); break; }
            if (n == 0) break;
            if (n != 1) {
                latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, 0);
                break;
            }
            if (observe(runtime)) break;
            size_t ceiling = runtime->limits.source_bytes + 1;
            size_t next = capacity > ceiling / 2 ? ceiling : capacity * 2;
            char *grown = js_realloc_rt(runtime->engine, source, next);
            if (grown == NULL) break;
            source = grown;
            capacity = next;
            source[length++] = extra;
            continue;
        }
        size_t room = capacity - length - 1;
        int64_t n = os64_read((int32_t)opened, source + length, room);
        if (n < 0) { latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, n); break; }
        if (n == 0) break;
        if ((uint64_t)n > room) {
            latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, 0);
            break;
        }
        length += (size_t)n;
    }
    observe(runtime);
    /* Close consumes this owned input even after a read/allocation refusal.
     * A nonzero close verdict is failure; keep the first failure. */
    int64_t closed = os64_close((int32_t)opened);
    if (closed != 0) latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, closed);
    if (source != NULL && !observe(runtime)) {
        source[length] = 0;
        result = evaluate(realm, source, length, path, NULL, outcome);
    }
    js_free_rt(runtime->engine, source);
    if (result == OS64_JS_BAD_ARGUMENT)
        return refuse(runtime, outcome, result, "deadline is not representable");
    if (runtime->failure != OS64_JS_OK && !runtime->turn) {
        runtime->jobs = 0;
        runtime->discarded_jobs = 0;
        runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), path);
    }
    return complete_run(runtime, leave(runtime, outcome), outcome);
}

/* The task entries share enter()'s guard, and the ABI check that the engine
 * values crossing os64_js_call need. */
static os64_js_status_t enter_task(os64_js_runtime_t *runtime, const char *caller_abi,
                                   bool open, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (caller_abi == NULL)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "ABI is required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return refuse(runtime, outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->task != open)
        return refuse(runtime, outcome, open ? OS64_JS_BAD_ARGUMENT : OS64_JS_BUSY,
                      open ? "no task is open" : "a task is already open");
    return OS64_JS_OK;
}

/* Requires enter_task admission. Finalization and ordinary host tasks share
 * the same deadline and microtask budget initialization. */
static os64_js_status_t begin_task(os64_js_runtime_t *runtime, os64_js_realm_t *realm,
    const char *source_name, os64_js_outcome_t *outcome)
{
    if (observe(runtime)) return leave(runtime, outcome);
    int64_t now = os64_micros();
    if (now < 0) {
        latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, now);
        return leave(runtime, outcome);
    }
    if (runtime->limits.execution_ms * 1000 > (uint64_t)(INT64_MAX - now))
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "deadline is not representable");
    runtime->jobs = 0;
    runtime->discarded_jobs = 0;
    runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), source_name);
    runtime->deadline = now + (int64_t)(runtime->limits.execution_ms * 1000);
    runtime->turn = true;
    runtime->turn_owner = realm;
    runtime->task = true;
    realm->evaluated = true;
    marker_phase(runtime, false);
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_realm_task_begin(os64_js_realm_t *realm, const char *caller_abi,
                                            const char *source_name, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    os64_js_status_t result = enter_task(runtime, caller_abi, false, outcome);
    if (result != OS64_JS_OK) return result;
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (source_name == NULL)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "task name is required");
    if (runtime->turn || JS_IsJobPending(runtime->engine))
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    result = begin_task(runtime, realm, source_name, outcome);
    return result == OS64_JS_OK ? leave(runtime, outcome) : result;
}

typedef struct {
    JSContext *context;
    JSValue function, this_value;
    int argc;
    JSValue *argv;
} CallBody;

static JSValue call_body(JSContext *entry, void *opaque)
{
    (void)entry;
    CallBody *call = opaque;
    return JS_Call(call->context, call->function, call->this_value, call->argc, call->argv);
}

static os64_js_status_t realm_call(os64_js_realm_t *realm, const char *caller_abi,
                                      JSValue function, JSValue this_value, int argc,
                                      JSValue *argv, bool *returned_false,
                                      os64_js_outcome_t *outcome,
                                      os64_js_realm_t *entry, os64_js_realm_t *incumbent)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (returned_false != NULL) *returned_false = false;
    os64_js_status_t result = enter_task(runtime, caller_abi, true, outcome);
    if (result != OS64_JS_OK) return result;
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (argc < 0 || (argc != 0 && argv == NULL))
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "argument array is invalid");
    if (entry != NULL) {
        result = settings_eligible(runtime, entry, outcome);
        if (result == OS64_JS_OK) result = settings_eligible(runtime, incumbent, outcome);
        if (result != OS64_JS_OK) return refuse(runtime, outcome, result, "callback settings unavailable");
    }
    if (observe(runtime)) return leave(runtime, outcome);
    realm->evaluated = true;
    /* Realm discovery can allocate a revoked-proxy error. Keep the callback
     * rooted before that allocation can run native finalizers. */
    CallBody call = {entry ? entry->context : realm->context,
                     JS_DupValue(realm->context, function), this_value, argc, argv};
    JSContext *callback_context = JS_GetFunctionRealm(call.context, call.function);
    if (callback_context != NULL && !job_context_eligible(runtime, callback_context, false, false)) {
        JS_FreeValue(realm->context, call.function);
        return refuse(runtime, outcome,
            realm_for_context(runtime, callback_context)->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED,
            "callback realm is no longer executable");
    }
    JSValue value = JS_EXCEPTION;
    if (callback_context != NULL) {
        marker_phase(runtime, false);
        if (entry != NULL || runtime->host_settings_enabled)
            value = host_settings(entry ? entry : realm, incumbent, call_body, &call, outcome);
        else
            value = call_body(realm->context, &call);
    }
    JS_FreeValue(realm->context, call.function);
    if (JS_IsException(value)) {
        JSValue error = JS_GetException(realm->context);
        caught(runtime, realm->context, error);
        outcome->status = OS64_JS_EXCEPTION;
        diagnostic(runtime, realm->context, error, outcome);
        JS_FreeValue(realm->context, error);
    } else if (returned_false != NULL && JS_VALUE_GET_TAG(value) == JS_TAG_BOOL &&
               !JS_VALUE_GET_BOOL(value)) {
        *returned_false = true;
    }
    JS_FreeValue(realm->context, value);
    return leave(runtime, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_realm_call(os64_js_realm_t *realm, const char *caller_abi,
    JSValue function, JSValue this_value, int argc, JSValue *argv, bool *returned_false,
    os64_js_outcome_t *outcome)
{
    return realm_call(realm, caller_abi, function, this_value, argc, argv, returned_false,
                      outcome, NULL, NULL);
}

JS_PUBLIC os64_js_status_t os64_js_callback_call(os64_js_realm_t *report,
    os64_js_realm_t *entry, const char *caller_abi, const os64_js_callback_t *record,
    JSValue this_value, int argc, JSValue *argv, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = report ? report->runtime : NULL;
    os64_js_status_t result = settings_ready(runtime, caller_abi, outcome);
    if (result != OS64_JS_OK) return result;
    if (!entry || !record || record->runtime != runtime || !record->incumbent ||
        !JS_IsObject(record->value))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "a captured callback and entry are required");
    /* realm_call holds the value before reentry; it never reads record. */
    return realm_call(report, caller_abi, record->value, this_value, argc, argv, NULL,
                      outcome, entry, record->incumbent);
}

/* A checkpoint drains to exhaustion. A job that throws is reported (the first
 * one is the outcome's) and the checkpoint carries on, so a task never ends
 * with runnable jobs it could not run. */
static void checkpoint(os64_js_runtime_t *runtime, os64_js_outcome_t *outcome)
{
    marker_phase(runtime, true);
    while (JS_IsJobPending(runtime->engine) && !observe(runtime)) {
        JSContext *context = NULL, *report = NULL;
        if (step_job_group(runtime, NULL, &context, &report) < 0) {
            if (context == NULL) jsport_fatal("job context lifetime", __FILE__, __LINE__);
            JSValue error = JS_GetException(context);
            if (report) caught(runtime, report, error);
            if (outcome->status == OS64_JS_OK) {
                outcome->status = OS64_JS_EXCEPTION;
                diagnostic(runtime, context, error, outcome);
            }
            JS_FreeValue(context, error);
        }
    }
    runtime->checkpointing = true;
}

/* One checked native invocation owns this task and its ordinary checkpoint.
 * Its loan outlives value/job/rejection cleanup and the final guard unwind. */
os64_js_status_t js_owner_runtime_task_run(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, const char *name, JSOwnerScopedBody *body, void *opaque,
    os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter_task(runtime, caller_abi, false, outcome);
    if (result != OS64_JS_OK) return result;
    os64_js_realm_t *realm;
    if (owner_ticket_realm(runtime, ticket, &realm) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (!name || !body) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "task name and body are required");
    if (runtime->turn || JS_IsJobPending(runtime->engine))
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    if (observe(runtime)) return leave(runtime, outcome);
    OwnerScopedCall call = {.scope={.runtime=runtime, .realm=realm}, .body=body, .opaque=opaque};
    if (js_owner_loan_begin(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            ticket, &call.scope.loan) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner invocation capacity exhausted");
    result = begin_task(runtime, realm, name, outcome);
    if (result == OS64_JS_OK) {
        invoke_body(realm, owner_scoped_body, &call, true, outcome);
        checkpoint(runtime, outcome);
        runtime->task = false;
        result = leave(runtime, outcome);
        runtime->checkpointing = false;
    }
    if (js_owner_loan_end(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            call.scope.loan) != JS_OWNER_OK)
        jsport_fatal("owner task invocation unwind", __FILE__, __LINE__);
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_checkpoint(os64_js_runtime_t *runtime, const char *caller_abi,
                                            os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter_task(runtime, caller_abi, true, outcome);
    if (result != OS64_JS_OK) return result;
    checkpoint(runtime, outcome);
    result = leave(runtime, outcome);
    runtime->checkpointing = false;
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_task_end(os64_js_runtime_t *runtime, const char *caller_abi,
                                          os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    /* A sticky failure ended the task's work, not the task: closing it is
     * what lets the host see one verdict and go on to drain and destroy. */
    if (runtime != NULL && !runtime->active && runtime->task && runtime->failure != OS64_JS_OK) {
        if (runtime->failure_records_enabled) observe(runtime);
        os64_memset(outcome, 0, sizeof(*outcome));
        runtime->task = false;
        runtime->turn = false;
        sticky(runtime, outcome);
        outcome->jobs_pending = JS_IsJobPending(runtime->engine);
        outcome->jobs_executed = runtime->jobs;
        outcome->jobs_discarded = runtime->discarded_jobs;
        copy_text(outcome->source_name, sizeof(outcome->source_name), runtime->source_name);
        return outcome->status;
    }
    os64_js_status_t result = enter_task(runtime, caller_abi, true, outcome);
    if (result != OS64_JS_OK) return result;
    checkpoint(runtime, outcome);
    runtime->task = false;
    result = leave(runtime, outcome);
    runtime->checkpointing = false;
    return result;
}

/* The host selects one JavaScript-engine task between ordinary tasks. A
 * cleanup cannot borrow an open task or jump ahead of its microtasks. */
static os64_js_status_t finalization_task(os64_js_runtime_t *runtime,
    const char *caller_abi, bool complete, bool *begun, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter_task(runtime, caller_abi, false, outcome);
    if (result != OS64_JS_OK) return result;
    if (!begun) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "task admission output is required");
    *begun = false;
    if (!runtime->finalization_tasks_enabled)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "finalization tasks are not configured");
    if (runtime->turn || JS_IsJobPending(runtime->engine))
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    runtime->jobs = runtime->discarded_jobs = 0;
    if (observe(runtime)) return leave(runtime, outcome);
    JSJobInfo info;
    if (!JS_PeekFinalizationTask(runtime->engine, NULL, &info)) return leave(runtime, outcome);
    os64_js_realm_t *realm = realm_for_context(runtime, info.activity);
    if (!realm) jsport_fatal("finalization task global", __FILE__, __LINE__);
    if (realm->staged && !realm->retired)
        return refuse(runtime, outcome, OS64_JS_BUSY, "finalization task awaits candidate activation");
    /* Discard may release native finalizers. Keep that release and any jobs
     * it enqueues inside the same bounded task, even for a retired owner. */
    result = begin_task(runtime, realm, "<FinalizationRegistry cleanup>", outcome);
    if (result != OS64_JS_OK) return result;
    *begun = true;
    JSContext *context = NULL, *report = NULL;
    if (step_job(runtime, NULL, true, &context, &report) < 0) {
        JSValue error = JS_GetException(context);
        if (report) caught(runtime, report, error);
        outcome->status = OS64_JS_EXCEPTION;
        diagnostic(runtime, context, error, outcome);
        JS_FreeValue(context, error);
    }
    if (complete) {
        checkpoint(runtime, outcome);
        runtime->task = false;
    }
    result = leave(runtime, outcome);
    runtime->checkpointing = false;
    return result;
}

JS_PUBLIC os64_js_status_t os64_js_finalization_task_begin(os64_js_runtime_t *runtime,
    const char *caller_abi, bool *begun, os64_js_outcome_t *outcome)
{
    return finalization_task(runtime, caller_abi, false, begun, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_run_finalization_task(os64_js_runtime_t *runtime,
    const char *caller_abi, os64_js_outcome_t *outcome)
{
    bool begun;
    return finalization_task(runtime, caller_abi, true, &begun, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_set_execution_ms(os64_js_runtime_t *runtime, uint64_t ms,
                                                  os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (ms == 0 || ms > INT64_MAX / 1000)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "limits must be positive and representable");
    runtime->limits.execution_ms = ms;
    return refuse(runtime, outcome, OS64_JS_OK, NULL);
}

JS_PUBLIC size_t os64_js_heap_peak(const os64_js_runtime_t *runtime)
{
    return runtime != NULL ? runtime->allocator.peak_bytes : 0;
}

JS_PUBLIC size_t os64_js_heap_bytes(const os64_js_runtime_t *runtime)
{
    return runtime != NULL ? runtime->allocator.charged_bytes : 0;
}

JS_PUBLIC size_t os64_js_heap_used(const os64_js_runtime_t *runtime)
{
    return runtime != NULL && runtime->engine != NULL ? JS_GetMallocUsed(runtime->engine) : 0;
}

JS_PUBLIC size_t os64_js_heap_limit(const os64_js_runtime_t *runtime)
{
    return runtime != NULL ? runtime->allocator.allocation_limit : 0;
}

JS_PUBLIC void os64_js_collector(const os64_js_runtime_t *runtime, os64_js_collector_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (runtime == NULL || runtime->engine == NULL)
        return;
    JSCollectorCounts c;
    JS_GetCollectorCounts(runtime->engine, &c);
    *out = (os64_js_collector_t){c.runs, c.runs_by_allocation, c.walked, c.freed, c.walked_most,
                                 c.bytes_before, c.bytes_after, c.threshold, c.ticks, c.ticks_most,
                                 c.limit == UINT64_MAX ? 0 : c.limit, c.runs_by_limit,
                                 runtime->allocator.refused_by_limit};
}

/* The public kinds are the ledger's, one for one. */
_Static_assert((int)OS64_JS_LEDGER_ENGINE == (int)LEDGER_ENGINE && (int)OS64_JS_LEDGER_COMPILE == (int)LEDGER_COMPILE &&
               (int)OS64_JS_LEDGER_COLLECTOR == (int)LEDGER_COLLECTOR && (int)OS64_JS_LEDGER_NATIVE == (int)LEDGER_NATIVE &&
               (int)OS64_JS_LEDGER_LAYOUT == (int)LEDGER_LAYOUT && (int)OS64_JS_LEDGER_KINDS == (int)LEDGER_KINDS,
               "os64_js_ledger_kind_t and ledger_kind_t disagree");

JS_PUBLIC os64_js_status_t os64_js_marker_set(os64_js_runtime_t *runtime, uint8_t *marker,
                                              void (*phase)(bool finishing))
{
    if (runtime == NULL || runtime->engine == NULL) return OS64_JS_BAD_ARGUMENT;
    if (runtime->active || runtime->observer_depth != 0) return OS64_JS_BUSY;
    if (marker == NULL) {
        if (runtime->marker != NULL) {
            if (runtime->ledger == NULL) JS_SetLedgerHooks(runtime->engine, NULL, NULL);
            os64_free(runtime->marker);
            runtime->marker = NULL;
        }
        return OS64_JS_OK;
    }
    if (runtime->marker == NULL) {
        runtime->marker = os64_malloc(sizeof(*runtime->marker));
        if (runtime->marker == NULL) return OS64_JS_HOST_FAILURE;
        JS_SetLedgerHooks(runtime->engine, &ledger_hooks, runtime);
    }
    *runtime->marker = (ExecutionMarker){.byte = marker, .phase = phase};
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_marker_measure(os64_js_runtime_t *runtime, os64_js_task_metrics_t *metrics)
{
    if (runtime == NULL || runtime->marker == NULL) return OS64_JS_BAD_ARGUMENT;
    if (runtime->active || runtime->observer_depth) return OS64_JS_BUSY;
    runtime->marker->metrics = metrics;
    return OS64_JS_OK;
}

JS_PUBLIC uint64_t os64_js_marker_overflows(const os64_js_runtime_t *runtime)
{
    return runtime != NULL && runtime->marker != NULL ? runtime->marker->overflows : 0;
}

JS_PUBLIC os64_js_status_t os64_js_ledger_enable(os64_js_runtime_t *runtime, unsigned flags, uint64_t sample_ticks)
{
    if (runtime == NULL || runtime->engine == NULL || (flags & ~OS64_JS_LEDGER_PROFILE) != 0 ||
        ((flags & OS64_JS_LEDGER_PROFILE) && sample_ticks == 0))
        return OS64_JS_BAD_ARGUMENT;
    if (runtime->ledger == NULL && (runtime->active || runtime->observer_depth != 0))
        /* A ledger started inside a call would see the engine close brackets
         * it never saw open. */
        return OS64_JS_BUSY;
    /* Allocate on the host before publishing hooks or changing an existing
     * ledger. The interrupt handler can then sample without allocating. */
    ledger_t *l = runtime->ledger;
    if (!l) {
        l = os64_malloc(sizeof(*l));
        if (!l) return OS64_JS_HOST_FAILURE;
        os64_memset(l, 0, sizeof(*l));
    }
    if ((flags & OS64_JS_LEDGER_PROFILE) && !l->profile) {
        l->profile = os64_malloc(sizeof(*l->profile));
        if (!l->profile) {
            if (!runtime->ledger) os64_free(l);
            return OS64_JS_HOST_FAILURE;
        }
        ledger_profile_clear(l->profile);
    }
    if (!runtime->ledger) {
        runtime->ledger = l;
        JS_SetLedgerHooks(runtime->engine, &ledger_hooks, runtime);
        runtime->ledger_since = os64_js_ledger_now();
    }
    runtime->ledger_profile = (flags & OS64_JS_LEDGER_PROFILE) != 0;
    runtime->ledger_period = sample_ticks;
    runtime->ledger_sampled = os64_js_ledger_now();
    return OS64_JS_OK;
}

JS_PUBLIC void os64_js_ledger_disable(os64_js_runtime_t *runtime)
{
    if (runtime == NULL || runtime->ledger == NULL)
        return;
    if (runtime->engine != NULL && runtime->marker == NULL)
        JS_SetLedgerHooks(runtime->engine, NULL, NULL);
    if (runtime->ledger->profile) os64_free(runtime->ledger->profile);
    os64_free(runtime->ledger);
    runtime->ledger = NULL;
    runtime->ledger_entered = false;
    runtime->ledger_profile = false;
}

JS_PUBLIC void os64_js_ledger_reset(os64_js_runtime_t *runtime)
{
    if (runtime != NULL && runtime->ledger != NULL) {
        runtime->ledger_since = os64_js_ledger_now();
        ledger_reset(runtime->ledger, runtime->ledger_since);
    }
}

JS_PUBLIC void os64_js_ledger_push(os64_js_runtime_t *runtime, os64_js_ledger_kind_t kind)
{
    if (runtime != NULL && runtime->ledger != NULL &&
        (kind == OS64_JS_LEDGER_ENGINE || kind == OS64_JS_LEDGER_LAYOUT))
        ledger_push(runtime->ledger, (ledger_kind_t)kind, os64_js_ledger_now(), NULL, 0);
}

JS_PUBLIC void os64_js_ledger_pop(os64_js_runtime_t *runtime)
{
    if (runtime != NULL && runtime->ledger != NULL)
        ledger_pop(runtime->ledger, os64_js_ledger_now());
}

JS_PUBLIC bool os64_js_ledger_totals(const os64_js_runtime_t *runtime, os64_js_ledger_totals_t *out)
{
    if (out == NULL)
        return false;
    os64_memset(out, 0, sizeof(*out));
    if (runtime == NULL || runtime->ledger == NULL)
        return false;
    const ledger_t *l = runtime->ledger;
    for (int k = 0; k < LEDGER_KINDS; k++) {
        out->self[k] = l->self[k];
        out->count[k] = l->count[k];
    }
    out->frames_lost = l->frames_lost;
    out->callees_lost = l->callees_lost;
    out->samples = l->samples;
    out->samples_lost = l->samples_lost;
    out->resets = l->resets;
    out->open = l->depth;
    out->since = runtime->ledger_since;
    return true;
}

JS_PUBLIC bool os64_js_ledger_callee(const os64_js_runtime_t *runtime, size_t *cursor, os64_js_ledger_callee_t *out)
{
    if (runtime == NULL || runtime->ledger == NULL || cursor == NULL || out == NULL)
        return false;
    for (; *cursor < LEDGER_CALLEES; (*cursor)++) {
        const ledger_callee_t *c = &runtime->ledger->callees[*cursor];
        if (!c->used || c->calls == 0)
            continue;
        *out = (os64_js_ledger_callee_t){c->function, c->magic, c->calls, c->self, c->forced, c->forced_ticks};
        (*cursor)++;
        return true;
    }
    return false;
}

static void ledger_place_out(const ledger_place_t *from, os64_js_ledger_place_t *to)
{
    to->function = from->function;
    os64_strcopy(to->name, sizeof(to->name), from->name);
    os64_strcopy(to->file, sizeof(to->file), from->file);
    to->line = from->line;
    to->column = from->column;
}

JS_PUBLIC bool os64_js_ledger_sample(const os64_js_runtime_t *runtime, size_t *cursor, os64_js_ledger_sample_t *out)
{
    if (runtime == NULL || runtime->ledger == NULL || cursor == NULL || out == NULL)
        return false;
    const ledger_profile_t *p = runtime->ledger->profile;
    if (!p || *cursor >= p->count) return false;
    const ledger_sample_t *s = &p->rows[(*cursor)++];
    ledger_place_out(&s->at, &out->at);
    ledger_place_out(&s->caller, &out->caller);
    out->samples = s->samples;
    out->ticks = s->ticks;
    return true;
}

JS_PUBLIC size_t os64_js_heap_headroom(const os64_js_runtime_t *runtime)
{
    if (runtime == NULL || runtime->allocator.charged_bytes >= runtime->allocator.allocation_limit)
        return 0;
    return runtime->allocator.allocation_limit - runtime->allocator.charged_bytes;
}

JS_PUBLIC bool os64_js_heap_census(os64_js_runtime_t *runtime, os64_js_heap_census_t *out)
{
    if (out == NULL) return false;
    os64_memset(out, 0, sizeof(*out));
    if (runtime == NULL || runtime->engine == NULL || runtime->failure != OS64_JS_OK || runtime->active)
        return false;
    JSMemoryUsage use;
    JS_ComputeMemoryUsage(runtime->engine, &use);
    out->objects = (uint64_t)use.obj_count;
    out->object_bytes = (uint64_t)use.obj_size;
    out->properties = (uint64_t)use.prop_count;
    out->property_bytes = (uint64_t)use.prop_size;
    out->strings = (uint64_t)use.str_count;
    out->string_bytes = (uint64_t)use.str_size;
    out->atoms = (uint64_t)use.atom_count;
    out->atom_bytes = (uint64_t)use.atom_size;
    out->shapes = (uint64_t)use.shape_count;
    out->shape_bytes = (uint64_t)use.shape_size;
    out->functions = (uint64_t)use.js_func_count;
    out->function_bytes = (uint64_t)use.js_func_size;
    out->function_code_bytes = (uint64_t)use.js_func_code_size;
    out->arrays = (uint64_t)use.array_count;
    out->fast_array_elements = (uint64_t)use.fast_array_elements;
    out->binary_objects = (uint64_t)use.binary_object_count;
    out->binary_bytes = (uint64_t)use.binary_object_size;
    out->blocks = (uint64_t)use.malloc_count;
    out->charged_bytes = runtime->allocator.charged_bytes;
    return true;
}

/* Not through enter(): a host clears itself from a runtime that has failed
 * as readily as from one that has not, before its opaque goes away. */
JS_PUBLIC os64_js_status_t os64_js_realm_set_script_host(os64_js_realm_t *realm, const char *caller_abi,
                                                 const os64_js_script_host_t *host,
                                                 os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->destroying) return status(outcome, OS64_JS_FAILED_RUNTIME, "runtime is being destroyed");
    if (realm->retired && host != NULL)
        return status(outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    bool recovery_detach = host == NULL && runtime->recovery_enabled &&
        runtime->recovery_state == OS64_JS_RECOVERY_PREPARING && realm->failed;
    if (runtime->active && !recovery_detach && (host == NULL || realm->evaluated || realm->host_configured))
        return status(outcome, OS64_JS_BUSY, "runtime is executing");
    realm->hosted = host != NULL;
    realm->host_configured |= host != NULL;
    if (host != NULL) realm->host = *host;
    else os64_memset(&realm->host, 0, sizeof(realm->host));
    return OS64_JS_OK;
}

/* Resolve without getter/health admission: detachment remains possible after
 * failure or retirement, before native opaque storage goes away. */
static os64_js_status_t owner_registration_realm(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, os64_js_realm_t **realm, os64_js_outcome_t *outcome)
{
    if (!outcome) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (!runtime || !caller_abi)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID))
        return status(outcome, OS64_JS_ABI_MISMATCH, "owner header ABI mismatch");
    if (owner_ticket_realm(runtime, ticket, realm) != JS_OWNER_OK)
        return status(outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    return OS64_JS_OK;
}

os64_js_status_t js_owner_runtime_set_script_host(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, const os64_js_script_host_t *host, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    os64_js_status_t result = owner_registration_realm(runtime, caller_abi, ticket, &realm, outcome);
    return result == OS64_JS_OK ? os64_js_realm_set_script_host(realm, caller_abi, host, outcome) : result;
}

typedef struct {
    JSOwnerRuntimeScope scope;
    JSOwnerRejectionBody *body;
    void *opaque;
    Rejection *item;
    bool *consumed;
} OwnerRejectionCall;

static Rejection *owner_rejection_first(os64_js_realm_t *realm)
{
    Rejection *item = realm->runtime->rejections;
    while (item && &realm->runtime->realms[item->realm_index] != realm) item = item->next;
    return item;
}

static JSValue owner_rejection_body(JSContext *context, void *opaque)
{
    OwnerRejectionCall *call = opaque;
    os64_js_runtime_t *runtime = call->scope.runtime;
    if (observe(runtime)) return JS_UNDEFINED;
    /* Settings admission precedes selection. No queue node crosses a
     * potentially reentrant preparation; the detached node is ours to free. */
    Rejection *item = owner_rejection_first(call->scope.realm);
    if (!item) return JS_UNDEFINED;
    rejection_unlink(runtime, rejection_place(runtime, JS_VALUE_GET_PTR(item->promise)));
    call->item = item;
    *call->consumed = true;
    return call->body(&call->scope, context, item->promise, item->reason, item->tag, call->opaque);
}

os64_js_status_t js_owner_runtime_consume_rejection(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, const char *name, JSOwnerRejectionBody *body, void *opaque,
    bool *consumed, os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (!caller_abi) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "owner ABI is required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID))
        return refuse(runtime, outcome, OS64_JS_ABI_MISMATCH, "owner header ABI mismatch");
    os64_js_realm_t *realm;
    if (owner_ticket_realm(runtime, ticket, &realm) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner ticket does not resolve");
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (!name || !body || !consumed)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "rejection name, body and consumed output are required");
    if (!realm->hosted) return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "realm has no script host");
    if (JS_IsJobPending(runtime->engine) || (runtime->turn && !runtime->task))
        return refuse(runtime, outcome, OS64_JS_BUSY, "the previous turn has queued jobs");
    if (observe(runtime)) return leave(runtime, outcome);
    if (!owner_rejection_first(realm)) {
        *consumed = false;
        return leave(runtime, outcome);
    }
    OwnerRejectionCall call = {.scope={.runtime=runtime, .realm=realm}, .body=body,
                              .opaque=opaque, .consumed=consumed};
    if (js_owner_loan_begin(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            ticket, &call.scope.loan) != JS_OWNER_OK)
        return refuse(runtime, outcome, OS64_JS_ADMISSION_REFUSED, "owner invocation capacity exhausted");
    bool borrowed = runtime->task;
    if (borrowed) invoke_body(realm, owner_rejection_body, &call, true, outcome);
    else result = execute_body(realm, name, owner_rejection_body, &call, true, outcome);
    bool claimed = call.item != NULL;
    /* Returned-value and exception cleanup completed with these roots alive.
     * Their release can run native finalizers, still under guard and loan. */
    if (call.item) {
        JS_FreeValueRT(runtime->engine, call.item->promise);
        JS_FreeValueRT(runtime->engine, call.item->reason);
        js_free_rt(runtime->engine, call.item);
    }
    result = result == OS64_JS_BAD_ARGUMENT
        ? refuse(runtime, outcome, result, "deadline is not representable") : leave(runtime, outcome);
    if (!borrowed) result = complete_run(runtime, result, outcome);
    if (!claimed && result == OS64_JS_OK) *consumed = false;
    if (js_owner_loan_end(&runtime->owner.metadata->table, runtime->owner.metadata->incarnation,
            call.scope.loan) != JS_OWNER_OK)
        jsport_fatal("owner rejection invocation unwind", __FILE__, __LINE__);
    return result;
}

JS_PUBLIC bool os64_js_realm_take_rejection(os64_js_realm_t *realm, const char *caller_abi,
                                     JSValue *promise, JSValue *reason, uint32_t *tag)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (promise != NULL) *promise = JS_UNDEFINED;
    if (reason != NULL) *reason = JS_UNDEFINED;
    if (tag != NULL) *tag = 0;
    if (runtime == NULL || caller_abi == NULL || promise == NULL || reason == NULL ||
        os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0 || realm->retired || realm->staged || !realm->hosted || runtime->active ||
        runtime->failure != OS64_JS_OK || runtime->rejections == NULL || JS_IsJobPending(runtime->engine))
        return false;
    Rejection *item = runtime->rejections;
    while (item != NULL && &runtime->realms[item->realm_index] != realm) item = item->next;
    if (item == NULL) return false;
    rejection_unlink(runtime, rejection_place(runtime, JS_VALUE_GET_PTR(item->promise)));
    owner_legacy_escape(runtime);
    *promise = item->promise;
    *reason = item->reason;
    if (tag != NULL) *tag = item->tag;
    js_free_rt(runtime->engine, item);
    return true;
}

static bool write_handle(os64_js_realm_t *realm, const char *bytes, size_t size)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    /* output_ready's rule, held at each write too. */
    while (size != 0 && !realm->failed && !realm->staged && !observe(runtime)) {
        int64_t n = os64_write(realm->output_handle, bytes, size);
        if (n <= 0 || (uint64_t)n > size) {
            latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, n < 0 ? n : 0);
            return false;
        }
        bytes += (size_t)n;
        size -= (size_t)n;
    }
    return !realm->failed && !realm->staged && !observe(runtime);
}

#define OUTPUT_LINE_CAP 1024u
#define OUTPUT_PREFIX_MAX 64u

/* What the line holds so far, written in one call; a line longer than the
 * buffer goes in pieces, only the first carrying the prefix. */
static bool line_flush(os64_js_realm_t *realm, bool ended)
{
    bool written = write_handle(realm, realm->line, realm->line_used);
    realm->line_used = 0;
    realm->line_continues = !ended;
    return written;
}

/* The output: straight to the handle, or in line mode into the line until
 * a line ends. The prefix is kept past the line's OUTPUT_LINE_CAP bytes and
 * copied to the front of each line. */
static bool write_output(os64_js_realm_t *realm, const char *bytes, size_t size)
{
    if (realm->line == NULL) return write_handle(realm, bytes, size);
    while (size != 0) {
        if (realm->line_used == 0 && !realm->line_continues) {
            os64_memcpy(realm->line, realm->line + OUTPUT_LINE_CAP, realm->line_prefix);
            realm->line_used = realm->line_prefix;
        }
        size_t room = OUTPUT_LINE_CAP - realm->line_used, n = 0;
        while (n < size && n < room && bytes[n] != '\n') n++;
        bool ended = n < size && n < room;
        os64_memcpy(realm->line + realm->line_used, bytes, n + (ended ? 1 : 0));
        realm->line_used += n + (ended ? 1 : 0);
        bytes += n + (ended ? 1 : 0);
        size -= n + (ended ? 1 : 0);
        if ((ended || realm->line_used == OUTPUT_LINE_CAP) && !line_flush(realm, ended)) return false;
    }
    return !realm->failed && !realm->staged && !observe(realm->runtime);
}

/* Deeper console groups still count; their lines stop moving right. */
#define CONSOLE_INDENT_MAX 32

static const char kSpaces[2 * CONSOLE_INDENT_MAX] =
    "                                                                ";

/* Two spaces for each of `depth` open groups, capped. */
static size_t indent_size(uint32_t depth)
{
    return 2 * (size_t)(depth < CONSOLE_INDENT_MAX ? depth : CONSOLE_INDENT_MAX);
}

/* Where `print` writes an Error (write_error): its pieces gather here and
 * reach the output a buffer at a time. */
typedef struct {
    os64_js_realm_t *realm;
    bool failed;
    size_t used;
    char buffer[512];
} ErrorSink;

static void sink_flush(ErrorSink *sink)
{
    if (sink->used != 0 && !sink->failed && !write_output(sink->realm, sink->buffer, sink->used))
        sink->failed = true;
    sink->used = 0;
}

static void error_sink(ErrorSink *sink, const char *bytes, size_t size)
{
    while (size != 0 && !sink->failed) {
        if (sink->used == sizeof(sink->buffer)) sink_flush(sink);
        size_t room = sizeof(sink->buffer) - sink->used, n = size < room ? size : room;
        os64_memcpy(sink->buffer + sink->used, bytes, n);
        sink->used += n;
        bytes += n;
        size -= n;
    }
}

/* `key` as a string `object` holds as its own data, else JS_UNDEFINED: a
 * getter is not called, and `object` is no Proxy, so its own properties
 * are read without running page code. -1
 * with the exception pending when the engine cannot allocate. */
static int error_field(JSContext *context, JSValueConst object, const char *key, JSValue *out)
{
    *out = JS_UNDEFINED;
    JSAtom atom = JS_NewAtom(context, key);
    if (atom == JS_ATOM_NULL) return -1;
    JSPropertyDescriptor desc;
    int has = JS_GetOwnProperty(context, &desc, object, atom);
    JS_FreeAtom(context, atom);
    if (has <= 0) return has;
    if (!(desc.flags & JS_PROP_GETSET) && JS_IsString(desc.value)) *out = desc.value;
    else JS_FreeValue(context, desc.value);
    JS_FreeValue(context, desc.getter);
    JS_FreeValue(context, desc.setter);
    return 0;
}

/* An Error's `name` and `message` (fields[0] and [1]) as an uncaught report
 * reads them (os64_js_error_field: the prototype chain's data, no getter,
 * no trap), and its own `stack` (fields[2], error_field). Each a string or
 * undefined, all undefined on -1. */
static int error_fields(JSContext *context, JSValueConst error, JSValue fields[3])
{
    for (int i = 0; i < 3; i++) fields[i] = JS_UNDEFINED;
    int status = os64_js_error_field(context, error, "name", &fields[0]);
    if (status == 0) status = os64_js_error_field(context, error, "message", &fields[1]);
    if (status == 0 && JS_GetValueKind(context, error) != JS_VALUE_KIND_PROXY)
        status = error_field(context, error, "stack", &fields[2]);
    if (status < 0)
        for (int i = 0; i < 3; i++) {
            JS_FreeValue(context, fields[i]);
            fields[i] = JS_UNDEFINED;
        }
    return status;
}

/* An Error as `print` writes one, with no page code run (a console runs
 * its ToString instead: console.inc): its head as an uncaught report lays
 * it out (error_fields, error_head_pieces), then its own stack on the
 * lines after, less one line break at its end. Under the v8 error dialect
 * a `stack` that is a string is printed alone, less that line break, as
 * Chrome's console prints it: V8 lays the head out at its start, and one
 * the page wrote is shown as written. The dialect asked is the realm's
 * now, which is not the one an Error made before a change of dialect was
 * laid out in (DEBTS.md).
 * -1 with the exception pending when the engine cannot allocate. */
static int write_error(ErrorSink *sink, JSContext *context, JSValueConst error)
{
    JSValue fields[3];
    int status = error_fields(context, error, fields);
    if (status == 0 && JS_IsString(fields[2]) && JS_GetErrorDialect(context) == JS_ERROR_DIALECT_V8) {
        size_t length;
        const char *text = JS_ToCStringLen(context, &length, fields[2]);
        if (text == NULL) status = -1;
        else {
            error_sink(sink, text, length != 0 && text[length - 1] == '\n' ? length - 1 : length);
            JS_FreeCString(context, text);
        }
        for (int i = 0; i < 3; i++) JS_FreeValue(context, fields[i]);
        return status;
    }
    if (status == 0) {
        size_t lengths[2] = {0, 0};
        const char *name = JS_IsUndefined(fields[0]) ? "" : JS_ToCStringLen(context, &lengths[0], fields[0]);
        const char *message = JS_IsUndefined(fields[1]) ? "" : JS_ToCStringLen(context, &lengths[1], fields[1]);
        if (name == NULL || message == NULL) {
            status = -1;
        } else {
            ErrorPiece pieces[3];
            int count = error_head_pieces(name, lengths[0], message, lengths[1], pieces);
            for (int i = 0; i < count; i++) error_sink(sink, pieces[i].text, pieces[i].length);
        }
        if (name != NULL && !JS_IsUndefined(fields[0])) JS_FreeCString(context, name);
        if (message != NULL && !JS_IsUndefined(fields[1])) JS_FreeCString(context, message);
    }
    if (status == 0 && !JS_IsUndefined(fields[2])) {
        size_t length;
        const char *text = JS_ToCStringLen(context, &length, fields[2]);
        if (text == NULL) status = -1;
        else {
            error_sink(sink, "\n", 1);
            error_sink(sink, text, length != 0 && text[length - 1] == '\n' ? length - 1 : length);
            JS_FreeCString(context, text);
        }
    }
    for (int i = 0; i < 3; i++) JS_FreeValue(context, fields[i]);
    return status;
}

/* `print`'s line: each value by QuickJS string conversion, spaces between
 * them, but an Error as write_error writes one. */
static bool write_values(os64_js_realm_t *realm, JSContext *context, int argc,
                         JSValueConst *args, bool *thrown)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    for (int i = 0; i < argc && !observe(runtime); i++) {
        if (JS_IsError(context, args[i])) {
            ErrorSink sink = {.realm = realm};
            if (i != 0 && !write_output(realm, " ", 1)) return false;
            int status = write_error(&sink, context, args[i]);
            sink_flush(&sink);
            if (status < 0) {
                *thrown = true;
                return false;
            }
            if (sink.failed) return false;
            continue;
        }
        size_t length;
        const char *text = JS_ToCStringLen(context, &length, args[i]);
        if (text == NULL) {
            *thrown = true;
            return false;
        }
        bool written = (i == 0 || write_output(realm, " ", 1)) &&
                       write_output(realm, text, length);
        JS_FreeCString(context, text);
        if (!written) return false;
    }
    return !observe(runtime);
}

static JSValue output_ready(os64_js_realm_t *realm, JSContext *context)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (!runtime->active || !runtime->turn)
        jsport_fatal("output outside a runtime turn", __FILE__, __LINE__);
    /* Property traps can see a staged function before setup commits. It must
     * not use a borrowed handle until the entire installation succeeds. A
     * retired realm's line goes out as a live realm's does, as other
     * browsers log a removed or navigated-away frame's console.log: the
     * runtime and the handle outlive the realm. A failed realm's natives
     * are refused by the engine before they get here ("execution
     * environment has failed"); `failed` keeps this door shut too. */
    if (realm->staged || realm->failed)
        return JS_ThrowTypeError(context, "output realm is not active");
    if (!realm->output_installed)
        return JS_ThrowTypeError(context, "output installation is incomplete");
    return JS_UNDEFINED;
}

static JSValue output_call(JSContext *context, JSValueConst self, int argc,
                           JSValueConst *args)
{
    (void)self;
    os64_js_realm_t *realm = JS_GetContextOpaque(context);
    JSValue ready = output_ready(realm, context);
    if (JS_IsException(ready)) return ready;
    bool thrown = false;
    if (write_values(realm, context, argc, args, &thrown) && write_output(realm, "\n", 1))
        return JS_UNDEFINED;
    return thrown ? JS_EXCEPTION : JS_ThrowInternalError(context, "host output failed");
}

#include "console.inc"

/* THE CONSOLE NAMESPACE (the WHATWG Console Standard): a method that writes
 * writes its line through console_line, indented two spaces per open group.
 * The levels (info, warn, error...) are all one stream here, so they print
 * as log does; dir, dirxml, table and timeLog's data have no Formatter, and
 * profile, profileEnd and timeStamp convert their label and write nothing.
 * The counts and timers are kept in the methods' function data, the group
 * depth on the realm. The methods are installed in Chrome's order, which a
 * page can list. */
enum {
    CONSOLE_LOG, CONSOLE_DATA, CONSOLE_ASSERT, CONSOLE_CLEAR, CONSOLE_GROUP, CONSOLE_GROUP_END,
    CONSOLE_COUNT, CONSOLE_COUNT_RESET, CONSOLE_TIME, CONSOLE_TIME_LOG, CONSOLE_TIME_END,
    CONSOLE_LABEL_ONLY
};

static const struct { const char *name; int kind; } console_methods[] = {
    {"debug", CONSOLE_LOG}, {"error", CONSOLE_LOG}, {"info", CONSOLE_LOG},
    {"log", CONSOLE_LOG}, {"warn", CONSOLE_LOG},
    {"dir", CONSOLE_DATA}, {"dirxml", CONSOLE_DATA}, {"table", CONSOLE_DATA},
    {"trace", CONSOLE_LOG}, {"group", CONSOLE_GROUP}, {"groupCollapsed", CONSOLE_GROUP},
    {"groupEnd", CONSOLE_GROUP_END}, {"clear", CONSOLE_CLEAR},
    {"count", CONSOLE_COUNT}, {"countReset", CONSOLE_COUNT_RESET}, {"assert", CONSOLE_ASSERT},
    {"profile", CONSOLE_LABEL_ONLY}, {"profileEnd", CONSOLE_LABEL_ONLY},
    {"time", CONSOLE_TIME}, {"timeLog", CONSOLE_TIME_LOG}, {"timeEnd", CONSOLE_TIME_END},
    {"timeStamp", CONSOLE_LABEL_ONLY},
};
#define CONSOLE_METHODS (sizeof(console_methods) / sizeof(console_methods[0]))

/* `<label>: <text>`, or the standard's warning `<before> '<label>' <after>`. */
static JSValue console_labelled(os64_js_realm_t *realm, JSContext *context, JSAtom label,
                                const char *before, const char *after, int argc, JSValueConst *args)
{
    const char *name = JS_AtomToCString(context, label);
    if (name == NULL) return JS_EXCEPTION;
    const char *said[] = {name, ": ", after};
    const char *warned[] = {before, " '", name, "' ", after};
    JSValue result = before == NULL ? console_line(realm, context, said, 3, false, argc, args)
                                    : console_line(realm, context, warned, 5, false, argc, args);
    JS_FreeCString(context, name);
    return result;
}

static JSValue console_call(JSContext *context, JSValueConst self, int argc,
                            JSValueConst *args, int kind, JSValue *data)
{
    (void)self;
    os64_js_realm_t *realm = data_realm(context, data[2]);
    context = realm->context;
    JSValue ready = output_ready(realm, context);
    if (JS_IsException(ready)) return ready;
    switch (kind) {
    case CONSOLE_LOG:
    case CONSOLE_DATA:
        return console_line(realm, context, NULL, 0, kind == CONSOLE_LOG, argc, args);
    case CONSOLE_ASSERT: {
        if (argc > 0 && JS_ToBool(context, args[0])) return JS_UNDEFINED;
        /* A message that is a string ends the sentence; any other is a value. */
        const char *head[] = {argc > 1 && JS_IsString(args[1]) ? "Assertion failed:" : "Assertion failed"};
        return console_line(realm, context, head, 1, true, argc > 1 ? argc - 1 : 0, args + 1);
    }
    case CONSOLE_CLEAR:
        /* A stream cannot be cleared; the groups it was in can. */
        realm->console_depth = 0;
        return JS_UNDEFINED;
    case CONSOLE_LABEL_ONLY: {
        /* No profiler and no timeline to mark: the label is converted, as
         * other browsers convert it, and nothing is written. */
        if (argc == 0 || JS_IsUndefined(args[0])) return JS_UNDEFINED;
        JSAtom label = console_label(context, argc, args);
        if (label == JS_ATOM_NULL) return JS_EXCEPTION;
        JS_FreeAtom(context, label);
        return JS_UNDEFINED;
    }
    case CONSOLE_GROUP: {
        JSValue result = argc > 0 ? console_line(realm, context, NULL, 0, true, argc, args) : JS_UNDEFINED;
        if (!JS_IsException(result) && realm->console_depth != UINT32_MAX) realm->console_depth++;
        return result;
    }
    case CONSOLE_GROUP_END:
        if (realm->console_depth != 0) realm->console_depth--;
        return JS_UNDEFINED;
    default:
        break;
    }
    /* The counts and timers: data[0] and data[1], each label to a number. */
    bool counting = kind == CONSOLE_COUNT || kind == CONSOLE_COUNT_RESET;
    JSValueConst table = data[counting ? 0 : 1];
    JSAtom label = console_label(context, argc, args);
    if (label == JS_ATOM_NULL) return JS_EXCEPTION;
    JSValue result = JS_UNDEFINED;
    int has = JS_HasProperty(context, table, label);
    if (has < 0) {
        result = JS_EXCEPTION;
    } else if (kind == CONSOLE_COUNT) {
        int64_t count = 0;
        JSValue was = has ? JS_GetProperty(context, table, label) : JS_UNDEFINED;
        if (JS_IsException(was) || (has && JS_ToInt64(context, &count, was) < 0)) result = JS_EXCEPTION;
        JS_FreeValue(context, was);
        char text[24];
        os64_snprintf(text, sizeof(text), "%ld", (long)(count + 1));
        if (!JS_IsException(result) && JS_SetProperty(context, table, label, JS_NewInt64(context, count + 1)) < 0)
            result = JS_EXCEPTION;
        if (!JS_IsException(result))
            result = console_labelled(realm, context, label, NULL, text, 0, NULL);
    } else if (kind == CONSOLE_COUNT_RESET) {
        if (!has)
            result = console_labelled(realm, context, label, "Count for", "does not exist", 0, NULL);
        else if (JS_SetProperty(context, table, label, JS_NewInt32(context, 0)) < 0)
            result = JS_EXCEPTION;
    } else if (kind == CONSOLE_TIME) {
        if (has)
            result = console_labelled(realm, context, label, "Timer", "already exists", 0, NULL);
        else if (JS_SetProperty(context, table, label, JS_NewInt64(context, os64_micros())) < 0)
            result = JS_EXCEPTION;
    } else if (!has) {
        result = console_labelled(realm, context, label, "Timer", "does not exist", 0, NULL);
    } else {
        int64_t began = 0;
        JSValue was = JS_GetProperty(context, table, label);
        if (JS_IsException(was) || JS_ToInt64(context, &began, was) < 0) result = JS_EXCEPTION;
        JS_FreeValue(context, was);
        int64_t elapsed = os64_micros() - began;
        if (elapsed < 0) elapsed = 0;
        char text[40];
        os64_snprintf(text, sizeof(text), "%ld.%03ldms", (long)(elapsed / 1000), (long)(elapsed % 1000));
        if (!JS_IsException(result) && kind == CONSOLE_TIME_END &&
            JS_DeleteProperty(context, table, label, 0) < 0)
            result = JS_EXCEPTION;
        if (!JS_IsException(result))
            result = console_labelled(realm, context, label, NULL, text,
                                      kind == CONSOLE_TIME_LOG && argc > 1 ? argc - 1 : 0, args + 1);
    }
    JS_FreeAtom(context, label);
    return result;
}

/* A method named as the standard names it (data functions are born nameless). */
static JSValue console_method(JSContext *context, size_t i, JSValue *tables)
{
    JSValue method = JS_NewCFunctionData(context, console_call, 0, console_methods[i].kind, 3, tables);
    if (JS_IsException(method)) return method;
    if (JS_DefinePropertyValueStr(context, method, "name", JS_NewString(context, console_methods[i].name),
                                  JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(context, method);
        return JS_EXCEPTION;
    }
    return method;
}

/* A new namespace object shaped as other browsers make it, which a page can
 * see: an empty object between it and Object.prototype, and its own
 * @@toStringTag "console", configurable only. The symbol is read off the
 * global's Symbol before any script of this realm has run. */
static JSValue console_namespace(JSContext *context, JSValueConst global)
{
    JSValue between = JS_NewObject(context);
    JSValue console = JS_IsException(between) ? JS_EXCEPTION : JS_NewObjectProto(context, between);
    JS_FreeValue(context, between);
    JSValue symbol = JS_GetPropertyStr(context, global, "Symbol");
    JSValue tag = JS_IsException(symbol) ? JS_EXCEPTION : JS_GetPropertyStr(context, symbol, "toStringTag");
    JS_FreeValue(context, symbol);
    JSAtom name = JS_IsSymbol(tag) ? JS_ValueToAtom(context, tag) : JS_ATOM_NULL;
    if (!JS_IsSymbol(tag) && !JS_IsException(tag)) JS_ThrowTypeError(context, "Symbol.toStringTag is missing");
    JS_FreeValue(context, tag);
    if (name == JS_ATOM_NULL || JS_IsException(console) ||
        JS_DefinePropertyValue(context, console, name, JS_NewString(context, "console"),
                               JS_PROP_CONFIGURABLE | JS_PROP_THROW) < 0) {
        JS_FreeValue(context, console);
        console = JS_EXCEPTION;
    }
    JS_FreeAtom(context, name);
    return console;
}

static void setup_exception(os64_js_realm_t *realm, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    JSValue error = JS_GetException(realm->context);
    outcome->status = OS64_JS_EXCEPTION;
    diagnostic(runtime, realm->context, error, outcome);
    JS_FreeValue(realm->context, error);
}

typedef struct {
    JSValue object, value;
    JSAtom name;
    JSPropertyDescriptor previous;
    int present, flags;
    bool attempted;
} OutputProperty;

static void free_descriptor(JSContext *context, JSPropertyDescriptor *descriptor)
{
    JS_FreeValue(context, descriptor->value);
    JS_FreeValue(context, descriptor->getter);
    JS_FreeValue(context, descriptor->setter);
}

/* Retain the complete descriptor before changing it. Validation and function
 * allocation precede publication; no console getter is used for discovery.
 * The property is to be writable, enumerable and configurable unless the
 * caller changes `flags`. */
static int prepare_output_property(JSContext *context, OutputProperty *property,
                                   JSValueConst object, const char *name, JSValue value)
{
    property->object = object;
    property->value = value;
    property->flags = JS_PROP_C_W_E;
    if (JS_IsException(value)) return -1;
    property->name = JS_NewAtom(context, name);
    if (property->name == JS_ATOM_NULL) return -1;
    property->present = JS_GetOwnProperty(context, &property->previous, object, property->name);
    if (property->present < 0) return -1;
    if (property->present > 0 && !(property->previous.flags & JS_PROP_CONFIGURABLE)) {
        JS_ThrowTypeError(context, "output property is not configurable");
        return -1;
    }
    if (property->present == 0) {
        int extensible = JS_IsExtensible(context, object);
        if (extensible < 0) return -1;
        if (!extensible) {
            JS_ThrowTypeError(context, "output object is not extensible");
            return -1;
        }
    }
    return 0;
}

static void restore_output_property(os64_js_realm_t *realm, OutputProperty *property)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    JSContext *context = realm->context;
    int restored;
    if (property->present == 0) {
        restored = JS_DeleteProperty(context, property->object, property->name, JS_PROP_THROW);
    } else {
        const JSPropertyDescriptor *old = &property->previous;
        int flags = (old->flags & JS_PROP_C_W_E) | JS_PROP_HAS_CONFIGURABLE |
                    JS_PROP_HAS_ENUMERABLE | JS_PROP_THROW;
        if (old->flags & JS_PROP_GETSET) flags |= JS_PROP_HAS_GET | JS_PROP_HAS_SET;
        else flags |= JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE;
        restored = JS_DefineProperty(context, property->object, property->name,
                                    old->value, old->getter, old->setter, flags);
    }
    if (restored <= 0) {
        discard_exception(context);
        observe(runtime);
        /* A host-supplied trap or allocation refusal may prevent restoration.
         * Retire instead of exposing a reusable partially installed runtime. */
        latch(runtime, OS64_JS_HOST_FAILURE, OS64_JS_LIMIT_NONE, 0);
    }
}

/* `prefix` NULL installs the plain mode; otherwise line mode, the prefix
 * copied (OUTPUT_PREFIX_MAX bytes at most). */
static os64_js_status_t install_output(os64_js_realm_t *realm,
                                                int32_t handle, uint32_t names, const char *prefix,
                                                os64_js_outcome_t *outcome, bool nested)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    SetupCall call;
    os64_js_status_t result = setup_enter(realm, outcome, nested, &call);
    if (result != OS64_JS_OK) return result;
    const uint32_t valid = OS64_JS_OUTPUT_PRINT | OS64_JS_OUTPUT_CONSOLE;
    if (handle < 0 || names == 0 || (names & ~valid) != 0)
        return setup_refuse(&call, OS64_JS_BAD_ARGUMENT, "output handle and selected names are required");
    size_t prefix_length = prefix != NULL ? os64_strlen(prefix) : 0;
    if (prefix_length > OUTPUT_PREFIX_MAX)
        return setup_refuse(&call, OS64_JS_BAD_ARGUMENT, "output prefix is longer than 64 bytes");
    result = setup_prepare(&call, realm->output_installed, 1, "<output setup>");
    if (result != OS64_JS_OK) return result;
    if (observe(runtime)) return setup_leave(&call);
    char *line = NULL;
    if (prefix != NULL) {
        line = os64_malloc(OUTPUT_LINE_CAP + OUTPUT_PREFIX_MAX);
        if (line == NULL) return setup_refuse(&call, OS64_JS_HOST_FAILURE, "no memory for the output's line");
        os64_memcpy(line + OUTPUT_LINE_CAP, prefix, prefix_length);
    }
    JSContext *context = realm->context;
    JSValue global = JS_GetGlobalObject(context), console = JS_UNDEFINED;
    JSPropertyDescriptor console_descriptor = {0};
    OutputProperty properties[CONSOLE_METHODS + 2] = {0};
    size_t count = 0;
    int console_present = 0;
    int installed = 0;
    if (names & OS64_JS_OUTPUT_CONSOLE) {
        JSAtom name = JS_NewAtom(context, "console");
        console_present = name == JS_ATOM_NULL ? -1 : JS_GetOwnProperty(context, &console_descriptor, global, name);
        JS_FreeAtom(context, name);
        if (console_present == 0) console = console_namespace(context, global);
        else if (console_present > 0) {
            if (JS_IsObject(console_descriptor.value)) console = JS_DupValue(context, console_descriptor.value);
            else console = JS_ThrowTypeError(context, "console must be an own data object");
        }
        if (console_present < 0 || JS_IsException(console)) installed = -1;
        /* Each method retains its label tables and installing realm slot. */
        JSValue tables[3] = {JS_UNDEFINED, JS_UNDEFINED,
                            JS_NewInt32(context, (int32_t)(realm - runtime->realms))};
        if (installed >= 0) {
            tables[0] = JS_NewObjectProto(context, JS_NULL);
            tables[1] = JS_NewObjectProto(context, JS_NULL);
            if (JS_IsException(tables[0]) || JS_IsException(tables[1])) installed = -1;
        }
        for (size_t i = 0; installed >= 0 && i < CONSOLE_METHODS; i++)
            installed = prepare_output_property(context, &properties[count++], console,
                          console_methods[i].name,
                          console_method(context, i, tables));
        JS_FreeValue(context, tables[0]);
        JS_FreeValue(context, tables[1]);
    }
    if (installed >= 0 && (names & OS64_JS_OUTPUT_PRINT))
        installed = prepare_output_property(context, &properties[count++], global, "print",
                      JS_NewCFunction(context, output_call, "print", 1));
    /* The global's console is not enumerable, as other browsers have it. */
    if (installed >= 0 && (names & OS64_JS_OUTPUT_CONSOLE) && console_present == 0) {
        installed = prepare_output_property(context, &properties[count], global, "console",
                      JS_DupValue(context, console));
        properties[count++].flags = JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE;
    }
    for (size_t i = 0; installed >= 0 && i < count && !observe(runtime); i++) {
        OutputProperty *property = &properties[i];
        /* DefineProperty may change the value before a later flags allocation
         * fails, so an attempted write also needs restoration on refusal. */
        property->attempted = true;
        installed = JS_DefineProperty(context, property->object, property->name, property->value,
                      JS_UNDEFINED, JS_UNDEFINED, property->flags | JS_PROP_HAS_VALUE |
                      JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_WRITABLE | JS_PROP_HAS_ENUMERABLE | JS_PROP_THROW);
        if (installed == 0) installed = -1;
    }
    if (installed < 0 || observe(runtime)) {
        JSValue error = JS_GetException(context);
        for (size_t i = count; i != 0; i--)
            if (properties[i-1].attempted) restore_output_property(realm, &properties[i-1]);
        if (installed < 0) {
            outcome->status = OS64_JS_EXCEPTION;
            diagnostic(runtime, realm->context, error, outcome);
        }
        JS_FreeValue(context, error);
        os64_free(line);
    } else {
        realm->output_handle = handle;
        realm->output_installed = true;
        realm->line = line;
        realm->line_prefix = prefix_length;
    }
    for (size_t i = 0; i < count; i++) {
        OutputProperty *property = &properties[i];
        if (property->present > 0) free_descriptor(context, &property->previous);
        JS_FreeAtom(context, property->name);
        JS_FreeValue(context, property->value);
    }
    if (console_present > 0) free_descriptor(context, &console_descriptor);
    JS_FreeValue(context, console);
    JS_FreeValue(context, global);
    return setup_leave(&call);
}

JS_PUBLIC os64_js_status_t os64_js_install_args(os64_js_runtime_t *runtime,
                                              size_t count, const char *const *args,
                                              os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm = primary(runtime);
    SetupCall call;
    os64_js_status_t result = setup_enter(realm, outcome, false, &call);
    if (result != OS64_JS_OK) return result;
    if (count > UINT32_MAX || (count != 0 && args == NULL))
        return setup_refuse(&call, OS64_JS_BAD_ARGUMENT, "argument array is invalid");
    for (size_t i = 0; i < count; i++)
        if (args[i] == NULL)
            return setup_refuse(&call, OS64_JS_BAD_ARGUMENT, "argument entries must be strings");
    result = setup_prepare(&call, realm->args_installed, 4, "<argument setup>");
    if (result != OS64_JS_OK) return result;
    if (observe(runtime)) return setup_leave(&call);
    JSContext *context = realm->context;
    JSValue array = JS_NewArray(context);
    int installed = JS_IsException(array) ? -1 : 0;
    for (size_t i = 0; installed >= 0 && i < count && !observe(runtime); i++) {
        JSValue text = JS_NewString(context, args[i]);
        if (JS_IsException(text)) installed = -1;
        else installed = JS_DefinePropertyValueUint32(context, array, (uint32_t)i, text,
                                                      JS_PROP_C_W_E | JS_PROP_THROW);
    }
    if (installed >= 0 && !observe(runtime)) {
        JSValue global = JS_GetGlobalObject(context);
        installed = JS_DefinePropertyValueStr(context, global, "scriptArgs", array, JS_PROP_C_W_E | JS_PROP_THROW);
        array = JS_UNDEFINED;
        JS_FreeValue(context, global);
    }
    JS_FreeValue(context, array);
    if (installed < 0) setup_exception(realm, outcome);
    else if (!observe(runtime)) realm->args_installed = true;
    return setup_leave(&call);
}

/* ECMA-402 (INTL.md): the Intl object, made by intl.c and published as a
 * global property is (writable, configurable, not enumerable). Nothing is
 * defined unless the whole object was made; the built-ins ECMA-402
 * redefines are the script's last step (CONTRACT.md), and any refusal
 * after them (an allocation, the deadline, a cancel) is the runtime's
 * sticky failure. */
static os64_js_status_t install_intl(os64_js_realm_t *realm, const char *locale,
                                              os64_js_outcome_t *outcome, bool nested)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    SetupCall call;
    os64_js_status_t result = setup_enter(realm, outcome, nested, &call);
    if (result != OS64_JS_OK) return result;
    if (locale == NULL || locale[0] == '\0')
        return setup_refuse(&call, OS64_JS_BAD_ARGUMENT, "a default locale is required");
    result = setup_prepare(&call, realm->intl_installed, 2, "<intl setup>");
    if (result != OS64_JS_OK) return result;
    if (observe(runtime)) return setup_leave(&call);
    JSContext *context = realm->context;
    JSValue intl = js_intl_build(context, locale);
    int installed = JS_IsException(intl) ? -1 : 0;
    if (installed >= 0 && !observe(runtime)) {
        JSValue global = JS_GetGlobalObject(context);
        installed = JS_DefinePropertyValueStr(context, global, "Intl", intl,
                                              JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_THROW);
        intl = JS_UNDEFINED;
        JS_FreeValue(context, global);
    }
    JS_FreeValue(context, intl);
    /* An install that defines no Intl leaves Date's text unnamed too. */
    if (installed < 0 || observe(runtime)) JS_SetDateZoneNamer(context, NULL);
    if (installed < 0) setup_exception(realm, outcome);
    else if (!observe(runtime)) realm->intl_installed = true;
    return setup_leave(&call);
}

JS_PUBLIC void os64_js_cancel(os64_js_runtime_t *runtime)
{
    if (runtime != NULL) __atomic_store_n(&runtime->cancelled, 1, __ATOMIC_RELEASE);
}

/* ── Modules (CONTRACT.md § Modules) ─────────────────────────────────── */

#include "words.inc"

/* The specifier a page gave, as the host's C string (js_malloc'd, NULL with
 * the conversion's throw). A lone surrogate, three bytes the engine writes
 * for it, is U+FFFD, as a URL's parse reads it. A NUL is C0 80, which no
 * other text makes, since what a parse makes of one depends on where it is:
 * the host's to say. */
static char *specifier_text(JSContext *context, JSValueConst value)
{
    size_t length, at = 0;
    const char *text = JS_ToCStringLen(context, &length, value);
    if (text == NULL) return NULL;
    size_t nuls = 0;
    for (size_t i = 0; i < length; i++) nuls += text[i] == '\0';
    char *out = js_malloc(context, length + nuls + 1);
    for (size_t i = 0; out != NULL && i < length; i++) {
        if (text[i] == '\0') {
            os64_memcpy(out + at, "\xC0\x80", 2);
            at += 2;
        } else if ((uint8_t)text[i] == 0xED && i + 2 < length && (uint8_t)text[i + 1] >= 0xA0) {
            os64_memcpy(out + at, "\xEF\xBF\xBD", 3);
            at += 3;
            i += 2;
        } else {
            out[at++] = text[i];
        }
    }
    if (out != NULL) out[at] = '\0';
    JS_FreeCString(context, text);
    return out;
}

/* HTML's import.meta.resolve(specifier), for the module whose name `data`
 * holds: the host's answer (os64_js_module_loader_t's `meta`), asked of
 * the loader of the realm that made the function, whoever calls it. */
static JSValue meta_resolve(JSContext *context, JSValueConst self, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    (void)self; (void)argc; (void)magic;
    char *specifier = specifier_text(context, argv[0]);
    if (specifier == NULL) return JS_EXCEPTION;
    const char *base = JS_ToCString(context, data[0]);
    if (base == NULL) {
        js_free(context, specifier);
        return JS_EXCEPTION;
    }
    /* Looked for after the conversion, which may run a page's toString. */
    os64_js_realm_t *realm = realm_for_context(JS_GetRuntimeOpaque(JS_GetRuntime(context)), context);
    char *why = NULL;
    char *url = realm != NULL && realm->loader.meta != NULL
        ? realm->loader.meta(realm->loader.opaque, base, specifier, &why) : NULL;
    JSValue answer = JS_EXCEPTION;
    if (url != NULL) answer = JS_NewString(context, url);
    else if (why != NULL) whole_throw(context, "%s", why);
    else words_throw(context, OS64_JS_WORDS_META_SPECIFIER, specifier);
    os64_free(url);
    os64_free(why);
    JS_FreeCString(context, base);
    js_free(context, specifier);
    return answer;
}

/* The module's import.meta (HTML's host-defined properties, in its order):
 * `url`, and `resolve`, which answers for the module `name`, the name the
 * loader knows it by. The object is marked for the member census
 * (JS_SetMemberMissHeard), so a host that listens hears what a page finds
 * missing on it. */
static int module_meta(JSContext *context, JSModuleDef *m, const char *name, const char *url)
{
    JSValue meta = JS_GetImportMeta(context, m);
    if (JS_IsException(meta)) return -1;
    int defined = JS_DefinePropertyValueStr(context, meta, "url", JS_NewString(context, url), JS_PROP_C_W_E);
    JSValue base = defined < 0 ? JS_EXCEPTION : JS_NewString(context, name);
    JSValue resolve = JS_IsException(base) ? JS_EXCEPTION
        : JS_NewCFunctionDataOwnRealm(context, meta_resolve, 1, 0, 1, (JSValueConst *)&base);
    JS_FreeValue(context, base);
    if (!JS_IsException(resolve) &&
        JS_DefinePropertyValueStr(context, resolve, "name", JS_NewString(context, "resolve"), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(context, resolve);
        resolve = JS_EXCEPTION;
    }
    defined = JS_IsException(resolve) ? -1
        : JS_DefinePropertyValueStr(context, meta, "resolve", resolve, JS_PROP_C_W_E);
    if (defined >= 0) JS_SetMemberMissHeard(meta, true);
    JS_FreeValue(context, meta);
    return defined < 0 ? -1 : 0;
}

/* The engine's normaliser: the host's resolve, its answer moved into the
 * engine's allocator, which frees it. A specifier that names nothing
 * throws the words of who asked: an import()'s own specifier, or an import
 * written in a module, however that module was reached. */
static char *module_normalize(JSContext *context, const char *base, const char *specifier, void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    os64_js_realm_t *realm = realm_for_context(runtime, context);
    if (realm == NULL) jsport_fatal("module context membership", __FILE__, __LINE__);
    if (realm->retired || realm->staged) {
        JS_ThrowTypeError(context, "module realm is not active");
        return NULL;
    }
    char *name = realm->loader.resolve != NULL
        ? realm->loader.resolve(realm->loader.opaque, base, specifier) : NULL;
    if (realm->retired || realm->staged) {
        os64_free(name);
        JS_ThrowTypeError(context, "module realm is not active");
        return NULL;
    }
    if (name == NULL) {
        JSImportCall call;
        bool own = JS_GetImportCall(runtime->engine, &call) && call.module == JS_ATOM_NULL;
        words_throw(context,
                    !own ? OS64_JS_WORDS_STATIC_SPECIFIER
                    : realm->loader.baseless != NULL && realm->loader.baseless(realm->loader.opaque, base)
                        ? OS64_JS_WORDS_IMPORT_NO_BASE : OS64_JS_WORDS_IMPORT_SPECIFIER,
                    specifier);
        return NULL;
    }
    size_t length = os64_strlen(name);
    char *copy = js_malloc(context, length + 1);
    if (copy != NULL) os64_memcpy(copy, name, length + 1);
    os64_free(name);
    return copy;
}

/* The engine's loader, for a name no compiled module has: the host's source,
 * compiled (resolving through this same loader), the module left to the
 * engine's list, which keeps it, as quickjs-libc's loader does. */
static JSModuleDef *module_load(JSContext *context, const char *name, void *opaque)
{
    os64_js_runtime_t *runtime = opaque;
    os64_js_realm_t *realm = realm_for_context(runtime, context);
    if (realm == NULL) jsport_fatal("module context membership", __FILE__, __LINE__);
    if (realm->retired || realm->staged) {
        JS_ThrowTypeError(context, "module realm is not active");
        return NULL;
    }
    const char *bytes = NULL;
    size_t length = 0;
    bool loaded = realm->loader.source != NULL &&
        realm->loader.source(realm->loader.opaque, name, &bytes, &length);
    /* The wrapper's active-call barrier keeps the source loan alive. A host
     * that retires its document cannot start another compilation on return. */
    if (realm->retired || realm->staged) {
        JS_ThrowTypeError(context, "module realm is not active");
        return NULL;
    }
    if (!loaded || (bytes == NULL && length != 0)) {
        /* An import() fails with the address it named, whichever module of
         * its graph could not be had. */
        JSImportCall call;
        const char *named = JS_GetImportCall(runtime->engine, &call) && call.module != JS_ATOM_NULL
            ? JS_AtomToCString(context, call.module) : NULL;
        words_throw(context, OS64_JS_WORDS_IMPORT_FETCH, named != NULL ? named : name);
        JS_FreeCString(context, named);
        return NULL;
    }
    if (length > runtime->limits.source_bytes) {
        latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_SOURCE, 0);
        JS_ThrowRangeError(context, "module '%s' exceeds the source limit", name);
        return NULL;
    }
    char *copy = js_malloc(context, length + 1);
    if (copy == NULL) return NULL;
    if (length != 0) os64_memcpy(copy, bytes, length);
    copy[length] = 0;
    ledger_begin(runtime, LEDGER_COMPILE);
    JSValue value = JS_Eval(context, copy, length, name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    ledger_end(runtime);
    js_free(context, copy);
    if (JS_IsException(value)) return NULL;
    JSModuleDef *m = JS_VALUE_GET_PTR(value);
    int meta = module_meta(context, m, name, name);
    JS_FreeValue(context, value);
    return meta < 0 ? NULL : m;
}

JS_PUBLIC void os64_js_realm_import_call(const os64_js_realm_t *realm, os64_js_import_call_t *call)
{
    JSImportCall engine = {0};
    if (realm != NULL) JS_GetImportCall(realm->runtime->engine, &engine);
    *call = (os64_js_import_call_t){engine.call, engine.calls, engine.call != 0 && engine.module == JS_ATOM_NULL};
}

JS_PUBLIC os64_js_status_t os64_js_realm_set_module_loader(os64_js_realm_t *realm, const char *caller_abi,
                                                         const os64_js_module_loader_t *loader,
                                                         os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "realm and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->destroying)
        return status(outcome, OS64_JS_FAILED_RUNTIME, "runtime is being destroyed");
    if (realm->retired && loader != NULL)
        return status(outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    bool recovery_detach = loader == NULL && runtime->recovery_enabled &&
        runtime->recovery_state == OS64_JS_RECOVERY_PREPARING && realm->failed;
    if (runtime->active && !recovery_detach && (loader == NULL || realm->evaluated || realm->loader_configured))
        return status(outcome, OS64_JS_BUSY, "runtime is executing");
    if (loader != NULL) realm->loader = *loader;
    else os64_memset(&realm->loader, 0, sizeof(realm->loader));
    realm->loader_configured |= loader != NULL;
    return OS64_JS_OK;
}

JS_PUBLIC os64_js_status_t os64_js_realm_set_import_base(os64_js_realm_t *realm,
    const char *caller_abi, os64_js_import_base_t *base, void *opaque,
    os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (!outcome) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (!runtime || !caller_abi || (!base && opaque))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "realm, ABI and provider are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->destroying)
        return status(outcome, OS64_JS_FAILED_RUNTIME, "runtime is being destroyed");
    if (realm->retired && base)
        return status(outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    bool recovery_detach = !base && runtime->recovery_enabled &&
        runtime->recovery_state == OS64_JS_RECOVERY_PREPARING && realm->failed;
    if (runtime->active && !recovery_detach && (!base || realm->evaluated || realm->import_base_configured))
        return status(outcome, OS64_JS_BUSY, "runtime is executing");
    realm->import_base = base;
    realm->import_base_opaque = opaque;
    realm->import_base_configured |= base != NULL;
    return OS64_JS_OK;
}

/* Registered opaque lives until detach/root shutdown; returned source bytes
 * keep their enclosing-call loan. Resolving a holder publishes no view. */
os64_js_status_t js_owner_runtime_set_module_loader(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, const os64_js_module_loader_t *loader, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    os64_js_status_t result = owner_registration_realm(runtime, caller_abi, ticket, &realm, outcome);
    return result == OS64_JS_OK ? os64_js_realm_set_module_loader(realm, caller_abi, loader, outcome) : result;
}

os64_js_status_t js_owner_runtime_set_import_base(os64_js_runtime_t *runtime, const char *caller_abi,
    JSOwnerTicket ticket, os64_js_import_base_t *base, void *opaque, os64_js_outcome_t *outcome)
{
    os64_js_realm_t *realm;
    os64_js_status_t result = owner_registration_realm(runtime, caller_abi, ticket, &realm, outcome);
    return result == OS64_JS_OK ? os64_js_realm_set_import_base(realm, caller_abi, base, opaque, outcome) : result;
}

/* A module compiled, or read from its blob when `bytecode` gives one framed
 * for this module's name (and is this engine's, and whole), its blob kept
 * when asked. A read the engine refuses is a miss, as a classic script's
 * is, unless the runtime failed under it. `through_bytecode` is the
 * bytecode verb's, which requires one. */
static os64_js_status_t module_compile(os64_js_realm_t *realm, const char *caller_abi, const void *source,
                                       size_t length, const char *name, const char *url, bool through_bytecode,
                                       os64_js_bytecode_t *bytecode, os64_js_module_t **module,
                                       os64_js_outcome_t *outcome);

JS_PUBLIC os64_js_status_t os64_js_realm_module_compile(os64_js_realm_t *realm, const char *caller_abi,
                                                const void *source, size_t length, const char *name,
                                                const char *url, os64_js_module_t **module,
                                                os64_js_outcome_t *outcome)
{
    return module_compile(realm, caller_abi, source, length, name, url, false, NULL, module, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_realm_module_compile_bytecode(os64_js_realm_t *realm, const char *caller_abi,
                                                         const void *source, size_t length, const char *name,
                                                         const char *url, os64_js_bytecode_t *bytecode,
                                                         os64_js_module_t **module, os64_js_outcome_t *outcome)
{
    if (bytecode != NULL) {
        bytecode->kept = NULL;
        bytecode->kept_length = 0;
        bytecode->from_blob = false;
    }
    return module_compile(realm, caller_abi, source, length, name, url, true, bytecode, module, outcome);
}

static os64_js_status_t module_compile(os64_js_realm_t *realm, const char *caller_abi, const void *source,
                                       size_t length, const char *name, const char *url, bool through_bytecode,
                                       os64_js_bytecode_t *bytecode, os64_js_module_t **module,
                                       os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (module != NULL) *module = NULL;
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (caller_abi == NULL || os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return refuse(runtime, outcome, caller_abi == NULL ? OS64_JS_BAD_ARGUMENT : OS64_JS_ABI_MISMATCH,
                      "binding header ABI mismatch");
    if ((source == NULL && length != 0) || name == NULL || module == NULL)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "source bytes, name and handle are required");
    if (through_bytecode && bytecode == NULL)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "bytecode is required");
    runtime->source_truncated = copy_text(runtime->source_name, sizeof(runtime->source_name), name);
    if (length > runtime->limits.source_bytes) {
        latch(runtime, OS64_JS_LIMIT, OS64_JS_LIMIT_SOURCE, 0);
        return leave(runtime, outcome);
    }
    if (observe(runtime)) return leave(runtime, outcome);
    struct os64_js_module *handle = js_mallocz_rt(runtime->engine, sizeof(*handle));
    char *copy = handle != NULL ? js_malloc_rt(runtime->engine, length + 1) : NULL;
    if (copy == NULL) {
        js_free_rt(runtime->engine, handle);
        return leave(runtime, outcome);
    }
    if (length != 0) os64_memcpy(copy, source, length);
    copy[length] = 0;
    JSValue value = JS_UNDEFINED;
    size_t payload_length = 0;
    const uint8_t *payload = bytecode != NULL ? blob_payload(bytecode->blob, bytecode->blob_length, BLOB_KIND_MODULE,
                                                             name, &payload_length)
                                              : NULL;
    ledger_begin(runtime, LEDGER_COMPILE);
    if (payload != NULL) {
        value = JS_ReadObject(realm->context, payload, payload_length, JS_READ_OBJ_BYTECODE);
        if (JS_VALUE_GET_TAG(value) == JS_TAG_MODULE) {
            bytecode->from_blob = true;
        } else if (JS_IsException(value) && !observe(runtime)) {
            discard_exception(realm->context);
            value = JS_UNDEFINED;
        } else if (!JS_IsException(value)) {
            JS_FreeValue(realm->context, value);
            value = JS_UNDEFINED;
        }
    }
    if (JS_IsUndefined(value)) {
        value = JS_Eval(realm->context, copy, length, name,
                        JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY | JS_EVAL_FLAG_NO_RESOLVE);
        if (!JS_IsException(value) && bytecode != NULL && bytecode->keep)
            blob_keep(realm, value, bytecode, BLOB_KIND_MODULE, name);
    }
    ledger_end(runtime);
    js_free_rt(runtime->engine, copy);
    if (!JS_IsException(value) &&
        module_meta(realm->context, JS_VALUE_GET_PTR(value), name, url != NULL ? url : name) < 0) {
        JS_FreeValue(realm->context, value);
        value = JS_EXCEPTION;
    }
    if (JS_IsException(value)) {
        js_free_rt(runtime->engine, handle);
        if (!observe(runtime)) {
            // The compile's own, not the script host's: no task is running
            // to report it, and a browser reports a module's syntax error
            // when the script that imports it runs.
            JSValue error = JS_GetException(realm->context);
            outcome->status = OS64_JS_EXCEPTION;
            diagnostic(runtime, realm->context, error, outcome);
            JS_FreeValue(realm->context, error);
        }
        return leave(runtime, outcome);
    }
    handle->realm = realm;
    handle->module = value;
    handle->promise = JS_UNDEFINED;
    handle->next = realm->modules;
    if (realm->modules != NULL) realm->modules->prev = handle;
    realm->modules = handle;
    owner_legacy_escape(runtime);
    *module = handle;
    return leave(runtime, outcome);
}

static bool module_owned(const os64_js_realm_t *realm, const os64_js_module_t *module)
{
    if (realm == NULL || module == NULL) return false;
    for (const os64_js_module_t *m = realm->modules; m != NULL; m = m->next)
        if (m == module) return true;
    return false;
}

JS_PUBLIC os64_js_status_t os64_js_realm_module_requests(os64_js_realm_t *realm, const char *caller_abi,
                                                 os64_js_module_t *module,
                                                 void (*each)(void *opaque, const char *specifier),
                                                 void *opaque, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    if (caller_abi == NULL || os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return refuse(runtime, outcome, caller_abi == NULL ? OS64_JS_BAD_ARGUMENT : OS64_JS_ABI_MISMATCH,
                      "binding header ABI mismatch");
    if (!module_owned(realm, module) || each == NULL)
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "module and callback are required");
    JSModuleDef *m = JS_VALUE_GET_PTR(module->module);
    int count = JS_GetModuleRequestCount(realm->context, m);
    for (int i = 0; i < count && !observe(runtime); i++) {
        JSAtom request = JS_GetModuleRequest(realm->context, m, i);
        const char *text = JS_AtomToCString(realm->context, request);
        JS_FreeAtom(realm->context, request);
        if (text == NULL) {
            discard_exception(realm->context);
            break;
        }
        each(opaque, text);
        JS_FreeCString(realm->context, text);
    }
    return leave(runtime, outcome);
}

/* A module run's body, inside its settings scope when host settings are
 * on. A pending evaluation is watched here, under the scope's backup,
 * because a browser job policy captures an incumbent for the watch's
 * handler as for any other. */
static JSValue module_body(JSContext *context, void *opaque)
{
    os64_js_module_t *module = opaque;
    if (JS_ResolveModule(context, module->module) < 0) return JS_EXCEPTION;
    JSValue promise = JS_EvalFunction(context, JS_DupValue(context, module->module));
    if (!JS_IsException(promise) && JS_PromiseState(context, promise) == JS_PROMISE_PENDING)
        module_watch(module->realm, promise);
    return promise;
}

JS_PUBLIC os64_js_status_t os64_js_realm_module_run(os64_js_realm_t *realm, const char *caller_abi,
                                            os64_js_module_t *module, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    os64_js_status_t result = enter_task(runtime, caller_abi, true, outcome);
    if (result != OS64_JS_OK) return result;
    if (realm->retired)
        return refuse(runtime, outcome, realm->failed ? OS64_JS_REALM_FAILED : OS64_JS_REALM_RETIRED, "realm has retired");
    if (realm->staged)
        return refuse(runtime, outcome, OS64_JS_REALM_INSTALLING, "realm is installing");
    if (!module_owned(realm, module) ||
        (module->run && os64_js_realm_module_state(realm, module, NULL) != OS64_JS_MODULE_REJECTED))
        return refuse(runtime, outcome, OS64_JS_BAD_ARGUMENT, "a module is run once, and again only when it failed");
    if (observe(runtime)) return leave(runtime, outcome);
    if (module->run && JS_VALUE_GET_TAG(module->promise) == JS_TAG_OBJECT) {
        /* It was evaluated, and evaluates once: its failure is thrown again. */
        JSValue reason = JS_PromiseResult(realm->context, module->promise);
        caught(runtime, realm->context, reason);
        JS_FreeValue(realm->context, reason);
        (void)os64_js_realm_module_state(realm, module, outcome);
        return leave(runtime, outcome);
    }
    module->run = true;
    module->rejected = false;
    realm->evaluated = true;
    marker_phase(runtime, false);
    /* The realm is the run's backup incumbent. A classic script needs none:
     * all of it runs inside its own script frame. A module's root is async,
     * and the engine does the root's continuation work after the root's
     * frame has left the stack, where only a backup can name the incumbent.
     * Its settings are the ones HTML's script-having context, the module's
     * own, would name there, since a realm runs only the modules it owns. */
    JSValue promise = runtime->host_settings_enabled
        ? host_settings(realm, realm, module_body, module, outcome)
        : module_body(realm->context, module);
    if (JS_IsException(promise)) {
        // Resolving or linking threw: no evaluation, so no promise.
        JSValue error = JS_GetException(realm->context);
        caught(runtime, realm->context, error);
        outcome->status = OS64_JS_EXCEPTION;
        diagnostic(runtime, realm->context, error, outcome);
        module->rejected = true;
        module->failure = *outcome;
        JS_FreeValue(realm->context, error);
        return leave(runtime, outcome);
    }
    module->promise = promise;
    if (JS_PromiseState(realm->context, promise) == JS_PROMISE_REJECTED) {
        /* It failed before the handle held its promise, so the tracker took
         * it for an unhandled rejection: it is this module's failure. */
        Rejection **place = rejection_place(runtime, JS_VALUE_GET_PTR(promise));
        if (place != NULL && *place != NULL && *place != &rejection_removed) {
            Rejection *item = *place;
            rejection_unlink(runtime, place);
            JS_FreeValueRT(runtime->engine, item->promise);
            JS_FreeValueRT(runtime->engine, item->reason);
            js_free_rt(runtime->engine, item);
        }
        JSValue reason = JS_PromiseResult(realm->context, promise);
        module_failed(runtime, realm->context, module, reason, false);
        JS_FreeValue(realm->context, reason);
        *outcome = module->failure;
        outcome->status = OS64_JS_EXCEPTION;
    }
    return leave(runtime, outcome);
}

JS_PUBLIC os64_js_module_state_t os64_js_realm_module_state(os64_js_realm_t *realm, os64_js_module_t *module,
                                                    os64_js_outcome_t *failure)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (failure != NULL) os64_memset(failure, 0, sizeof(*failure));
    if (runtime == NULL || !module_owned(realm, module)) {
        if (failure != NULL) failure->status = OS64_JS_BAD_ARGUMENT;
        return OS64_JS_MODULE_UNRUN;
    }
    if (!module->run) return OS64_JS_MODULE_UNRUN;
    if (module->rejected) {
        if (failure != NULL) *failure = module->failure;
        return OS64_JS_MODULE_REJECTED;
    }
    switch (JS_PromiseState(realm->context, module->promise)) {
    case JS_PROMISE_FULFILLED: return OS64_JS_MODULE_FULFILLED;
    case JS_PROMISE_REJECTED:
        // Rejected with a handler already on it, which no tracker reports.
        if (failure != NULL) {
            failure->status = OS64_JS_EXCEPTION;
            copy_text(failure->message, sizeof(failure->message), "module evaluation failed");
        }
        return OS64_JS_MODULE_REJECTED;
    default: return OS64_JS_MODULE_PENDING;
    }
}

static void module_free(os64_js_runtime_t *runtime, struct os64_js_module *module)
{
    os64_js_realm_t *realm = module->realm;
    if (module->prev != NULL) module->prev->next = module->next;
    else realm->modules = module->next;
    if (module->next != NULL) module->next->prev = module->prev;
    JS_FreeValueRT(runtime->engine, module->module);
    JS_FreeValueRT(runtime->engine, module->promise);
    js_free_rt(runtime->engine, module);
}

JS_PUBLIC os64_js_status_t os64_js_realm_module_release(os64_js_realm_t *realm, const char *caller_abi,
                                                        os64_js_module_t *module, os64_js_outcome_t *outcome)
{
    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL)
        return status(outcome, OS64_JS_BAD_ARGUMENT, "realm and ABI are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->active) return status(outcome, OS64_JS_BUSY, "runtime is executing");
    if (module == NULL) return OS64_JS_OK;
    if (!module_owned(realm, module))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "module belongs to another realm");
    module_free(runtime, module);
    return OS64_JS_OK;
}

JS_PUBLIC void os64_js_module_release(os64_js_runtime_t *runtime, os64_js_module_t *module)
{
    if (runtime == NULL || module == NULL) return;
    os64_js_outcome_t out;
    if (os64_js_realm_module_release(primary(runtime), OS64_JS_ABI_ID, module, &out) != OS64_JS_OK)
        jsport_fatal("module release ownership or active call", __FILE__, __LINE__);
}

JS_PUBLIC void os64_js_destroy_report(os64_js_runtime_t *runtime,
                                      os64_js_teardown_report_t *report)
{
    if (report != NULL) os64_memset(report, 0, sizeof(*report));
    if (runtime == NULL) return;
    if (runtime->active) jsport_fatal("destroy during an active runtime call", __FILE__, __LINE__);
    if (runtime->marker != NULL) os64_js_marker_set(runtime, NULL, NULL);
    runtime->active = true;
    runtime->destroying = true;
    runtime->failure = OS64_JS_FAILED_RUNTIME;
    /* Off before anything is freed: freeing the engine runs a collection,
     * which would otherwise call the ledger's hook. */
    os64_js_ledger_disable(runtime);
    owner_callbacks_shutdown(runtime);
    for (size_t i = 0; i < runtime->realm_count; i++) runtime->realms[i].hosted = false;
    runtime->router = (os64_js_rejection_router_t){0};
    JS_SetHostPromiseRejectionTracker(runtime->engine, NULL, NULL);
    clear_rejections(runtime);
    // The host's module handles go before the context they belong to.
    for (size_t i = 0; i < runtime->realm_count; i++) {
        os64_js_realm_t *realm = &runtime->realms[i];
        while (realm->modules != NULL) module_free(runtime, realm->modules);
        JS_FreeValue(realm->context, realm->promise_then);
        realm->promise_then = JS_UNDEFINED;
    }
    for (size_t i = 0; i < runtime->realm_count; i++) JS_FreeContext(runtime->realms[i].context);
    if (runtime->allocator.tracked) {
        bool leaked = jsport_free_runtime_report(runtime->engine) != 0;
        /* A clean engine verdict may still leave raw buffers/strings retained
         * by C. They also belong to this dead runtime's allocator ledger. */
        leaked |= runtime->allocator.blocks != NULL;
        if (report != NULL) {
            report->leaked = leaked;
            report->reclaimed_blocks = runtime->allocator.live_blocks;
            report->reclaimed_bytes = runtime->allocator.live_bytes;
        }
        runtime->engine = NULL;
        // A leak has its own report; a clean teardown counts nothing left.
        if (!leaked) teardown_checked(&runtime->allocator);

        jsport_allocator_reclaim(&runtime->allocator);
    } else {
        JS_FreeRuntime(runtime->engine);
        teardown_checked(&runtime->allocator);
    }
    /* Native metadata remains valid through engine finalizers and tracked
     * bailout. Its independent host allocation ends after that unwind. */
    if (runtime->metadata_selected) os64_free(runtime->owner.metadata);
    for (size_t i = 0; i < runtime->realm_count; i++) os64_free(runtime->realms[i].line);
    os64_free(runtime);
}

JS_PUBLIC void os64_js_destroy(os64_js_runtime_t *runtime)
{
    os64_js_destroy_report(runtime, NULL);
}

/* Compatibility entries keep the single-document primary realm. */
JS_PUBLIC os64_js_status_t os64_js_run(os64_js_runtime_t *runtime,
                                     const void *source, size_t length,
                                     const char *source_name,
                                     os64_js_outcome_t *outcome)
{
    return os64_js_realm_run(primary(runtime), source, length, source_name, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_run_bytecode(os64_js_runtime_t *runtime,
                                              const void *source, size_t length,
                                              const char *source_name,
                                              os64_js_bytecode_t *bytecode,
                                              os64_js_outcome_t *outcome)
{
    return os64_js_realm_run_bytecode(primary(runtime), source, length, source_name, bytecode, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_task_begin(os64_js_runtime_t *runtime, const char *caller_abi,
                                            const char *source_name, os64_js_outcome_t *outcome)
{
    return os64_js_realm_task_begin(primary(runtime), caller_abi, source_name, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_call(os64_js_runtime_t *runtime, const char *caller_abi,
                                      JSValue function, JSValue this_value, int argc,
                                      JSValue *argv, bool *returned_false,
                                      os64_js_outcome_t *outcome)
{
    return os64_js_realm_call(primary(runtime), caller_abi, function, this_value, argc, argv, returned_false, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_set_script_host(os64_js_runtime_t *runtime, const char *caller_abi,
                                                 const os64_js_script_host_t *host,
                                                 os64_js_outcome_t *outcome)
{
    if (runtime != NULL && runtime->active) {
        if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
        if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
        os64_memset(outcome, 0, sizeof(*outcome));
        return status(outcome, OS64_JS_BUSY, "runtime is executing");
    }
    return os64_js_realm_set_script_host(primary(runtime), caller_abi, host, outcome);
}

JS_PUBLIC bool os64_js_take_rejection(os64_js_runtime_t *runtime, const char *caller_abi,
                                     JSValue *promise, JSValue *reason, uint32_t *tag)
{
    return os64_js_realm_take_rejection(primary(runtime), caller_abi, promise, reason, tag);
}

JS_PUBLIC os64_js_status_t os64_js_set_module_loader(os64_js_runtime_t *runtime, const char *caller_abi,
                                                   const os64_js_module_loader_t *loader,
                                                   os64_js_outcome_t *outcome)
{
    os64_js_status_t result = enter(runtime, outcome);
    if (result != OS64_JS_OK) return result;
    /* The realm setter runs no script; release the compatibility guard before
     * delegating, preserving its BUSY/FAILED_RUNTIME entry behavior. */
    refuse(runtime, outcome, OS64_JS_OK, NULL);
    return os64_js_realm_set_module_loader(primary(runtime), caller_abi, loader, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_module_compile(os64_js_runtime_t *runtime, const char *caller_abi,
                                                const void *source, size_t length, const char *name,
                                                const char *url, os64_js_module_t **module,
                                                os64_js_outcome_t *outcome)
{
    return os64_js_realm_module_compile(primary(runtime), caller_abi, source, length, name, url, module, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_module_compile_bytecode(os64_js_runtime_t *runtime, const char *caller_abi,
                                                         const void *source, size_t length, const char *name,
                                                         const char *url, os64_js_bytecode_t *bytecode,
                                                         os64_js_module_t **module, os64_js_outcome_t *outcome)
{
    return os64_js_realm_module_compile_bytecode(primary(runtime), caller_abi, source, length, name, url, bytecode, module, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_module_requests(os64_js_runtime_t *runtime, const char *caller_abi,
                                                 os64_js_module_t *module,
                                                 void (*each)(void *opaque, const char *specifier),
                                                 void *opaque, os64_js_outcome_t *outcome)
{
    return os64_js_realm_module_requests(primary(runtime), caller_abi, module, each, opaque, outcome);
}

JS_PUBLIC os64_js_status_t os64_js_module_run(os64_js_runtime_t *runtime, const char *caller_abi,
                                            os64_js_module_t *module, os64_js_outcome_t *outcome)
{
    return os64_js_realm_module_run(primary(runtime), caller_abi, module, outcome);
}

JS_PUBLIC os64_js_module_state_t os64_js_module_state(os64_js_runtime_t *runtime, os64_js_module_t *module,
                                                    os64_js_outcome_t *failure)
{
    return os64_js_realm_module_state(primary(runtime), module, failure);
}

JS_PUBLIC os64_js_status_t os64_js_install_output(os64_js_runtime_t *runtime,
                                                int32_t handle, uint32_t names,
                                                os64_js_outcome_t *outcome)
{
    return install_output(primary(runtime), handle, names, NULL, outcome, false);
}

JS_PUBLIC os64_js_status_t os64_js_install_output_lines(os64_js_runtime_t *runtime,
                                                int32_t handle, uint32_t names, const char *prefix,
                                                os64_js_outcome_t *outcome)
{
    if (prefix == NULL) prefix = "";
    return install_output(primary(runtime), handle, names, prefix, outcome, false);
}

JS_PUBLIC os64_js_status_t os64_js_realm_install_output(os64_js_realm_t *realm,
                                                int32_t handle, uint32_t names,
                                                os64_js_outcome_t *outcome)
{
    return install_output(realm, handle, names, NULL, outcome, true);
}

JS_PUBLIC os64_js_status_t os64_js_install_intl(os64_js_runtime_t *runtime, const char *locale,
                                              os64_js_outcome_t *outcome)
{
    return install_intl(primary(runtime), locale, outcome, false);
}

JS_PUBLIC os64_js_status_t os64_js_realm_install_intl(os64_js_realm_t *realm, const char *locale,
                                              os64_js_outcome_t *outcome)
{
    return install_intl(realm, locale, outcome, true);
}

/* The browser supplies its settings policy here. The default embedding uses
 * the native operation context, which alone is not HTML caller attribution. */
JS_PUBLIC os64_js_status_t os64_js_set_rejection_router(os64_js_runtime_t *runtime, const char *caller_abi,
                                                       const os64_js_rejection_router_t *router,
                                                       os64_js_outcome_t *outcome)
{
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    if (outcome_in_use(runtime, outcome)) return OS64_JS_BUSY;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (runtime == NULL || caller_abi == NULL || (router != NULL && router->select == NULL))
        return status(outcome, OS64_JS_BAD_ARGUMENT, "runtime, ABI and selector are required");
    if (os64_strcmp(caller_abi, OS64_JS_ABI_ID) != 0)
        return status(outcome, OS64_JS_ABI_MISMATCH, "binding header ABI mismatch");
    if (runtime->active) return status(outcome, OS64_JS_BUSY, "runtime is executing");
    runtime->router = router != NULL ? *router : (os64_js_rejection_router_t){0};
    return OS64_JS_OK;
}

#include "retention.inc"
