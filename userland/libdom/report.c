#include "internal.h"
#include "os64/fmt.h"

/* A SCRIPT'S FAILURES (MODERN_WEB.md § P2a; HTML § 8.1.4.6, runtime script
 * errors, and § 8.1.4.7, unhandled promise rejections). The binding is the
 * runtime's script host (libjs CONTRACT.md § A script host): the wrapper
 * hands it every exception it catches and leaves it the rejections a
 * checkpoint left unhandled, and the binding fires the window's error,
 * unhandledrejection and rejectionhandled events for them, inside the task
 * they happened in, each through one function (fire) called with
 * os64_js_call, so a listener runs under the wrapper's guard and the task's
 * deadline as every other listener does.
 *
 * WHEN. An exception the binding caught itself while a script was running
 * (a nested dispatch's listener, a handler that failed to compile,
 * reportError, an inline script the binding ran inside a verb) has its
 * error event at once, as HTML's "report an exception" does. One the wrapper caught has it at the task's next turn
 * between calls: after the listener or timer callback that threw and
 * before its checkpoint, or after the checkpoint whose job threw. A script
 * the host ran itself is the exception to that order: the wrapper opens no
 * task while jobs wait, so the jobs a script that threw had queued run
 * before its error event, where HTML fires the event first (DEBTS.md, "A
 * script that threw has its microtasks run before its error event"; a
 * string timer the same). A rejection is unhandled when a
 * checkpoint ends with it unhandled, and its unhandledrejection is fired
 * after that checkpoint, in the same task, each followed by a checkpoint
 * of its own. A reported promise a handler reaches later has its
 * rejectionhandled after the checkpoint that follows the handler. HTML
 * queues a task for each of the last two, so there a task the page queued
 * first may run before them; here none can, as nothing runs between a
 * checkpoint and the end of the task it is in.
 *
 * THE RECORD. A rejection no unhandledrejection listener cancelled is the
 * task's failure, UNHANDLED_REJECTION with "unhandled rejection: <reason>",
 * which the host writes as a FAILED line: the first a task meets is its
 * outcome, unless the task already failed, and those after it go to
 * options.failed, sixteen one by one and the rest counted into one line
 * (D_REJECTIONS_TOLD). With the switch off no event is fired and every
 * unhandled rejection is one. An exception's outcome is the wrapper's
 * diagnostic, whatever an error listener did with its event.
 *
 * MUTED ERRORS. What another site's script threw or reported, unless it was
 * fetched with CORS and so the page may read it, is told to the page as
 * "Script error." and nothing more (error_event), and its
 * rejections fire no event, not even a rejectionhandled when a handler
 * reaches one later (unhandled, handled_fire), so no page reads another
 * site's code through them. Whose failure it is is decided one way: by
 * the script that was running when the value was thrown, rejected or
 * reported, as the binding knows each script, by the name it was compiled
 * under (THE SCRIPTS' NAMES below), never by an address or a stack's text.
 * A rejection and reportError are asked of the engine's stack as they
 * happen (running_script). An exception has left its frames by the time
 * it is caught, so it is the script being run, or the one whose callback
 * the binding called: a listener, a timer, a queueMicrotask job, each
 * callback's script asked as it was handed over (d_callback_script). So a
 * function of another site's that the page's own code calls, and that
 * throws through it, is the page's failure, as HTML's "run a classic
 * script" reports it; a rejection that function makes is the other site's.
 * The record keeps them whole: it is the person's, not the page's. */

struct DPending {
    struct DPending *next;
    JSValue value;
    uint32_t script;        // an exception's: the script whose it was
};

/* How many rejections past a task's first failure are each told to the host
 * as a line of their own (options.failed). The rest are only counted, and
 * told as one line when the task closes (d_task_close): a page can leave
 * hundreds of thousands in one task with no script running while they are
 * taken, so what each costs the host must not be what a page sizes, and
 * sixteen lines say what kind of failure it was as well as all of them. */
#define D_REJECTIONS_TOLD 16

static bool sticky(os64_js_status_t status);
static void escape_release(os64_dom_t *dom);

/* The strings remain borrowed through the callback. Recheck for each notice:
 * an earlier notice may retire this document while the task closes. */
static void failed_notice(os64_dom_t *dom, const char *task, const char *message, const char *stack)
{
    if (dom->options.failed == NULL || !d_provider_enter(dom)) return;
    dom->options.failed(dom->options.host_opaque, task, message, stack);
    d_provider_leave(dom);
}

static void task_close_one(os64_dom_t *dom, const char *task, os64_js_outcome_t *outcome)
{
    /* Detach task bookkeeping before native reentry. Callback arguments must
     * not alias the mutable report that a nested close can clear or replace. */
    os64_js_outcome_t report = dom->report;
    uint64_t untold = dom->rejections_untold;
    os64_memset(&dom->report, 0, sizeof(dom->report));
    dom->rejections_told = 0;
    dom->rejections_untold = 0;
    dom->task_script = dom->thrown_script = D_NO_SCRIPT;
    escape_release(dom);
    if (!d_delivery_active(dom)) return;
    bool tell = !sticky(outcome->status);
    /* The binding's own report (d_report's first error) is this task's,
     * whatever its outcome: the outcome when that is OK, under the task's
     * name, else a line told to the host; it never stands to be taken by
     * the next task under that one's name. */
    if (report.status != OS64_JS_OK) {
        if (outcome->status == OS64_JS_OK) {
            *outcome = report;
            if (task != NULL && task[0] != '\0')
                os64_strcopy(outcome->source_name, sizeof(outcome->source_name), task);
        } else if (tell) {
            failed_notice(dom, task != NULL ? task : "", report.message, report.stack_trace);
        }
    }
    if (untold != 0 && tell) {
        char line[96];
        os64_snprintf(line, sizeof(line), "and %llu more unhandled rejections",
                      (unsigned long long)untold);
        failed_notice(dom, task != NULL ? task : "", line, "");
    }
}

void d_task_close(os64_dom_t *dom, const char *task, os64_js_outcome_t *outcome)
{
    /* A shared task can invoke callbacks from several bindings. Their reports
     * belong to this task even when its service owner has since retired. */
    if (dom->cluster) {
        for (size_t i = 0; i < dom->cluster->count; ++i)
            task_close_one(dom->cluster->members[i], task, outcome);
    } else task_close_one(dom, task, outcome);
    d_storage_events_flush(dom);
    d_safe_point(dom);
}

uint64_t *d_tasks(os64_dom_t *dom) { return dom->cluster ? &dom->cluster->tasks : &dom->tasks; }

/* A SAFE POINT: a task and its microtasks are over. Outside any dispatch,
 * this binding's dead collections and dead KeyframeEffects are freed (their
 * releases may free nodes). A shared task can abandon audio in any member.
 * With OS64_DOM_GC_STRESS (host test builds) a whole engine collection
 * runs here every time: a mark that reports a count its object does not
 * own trips the engine's assertion, and one that misses a count leaks,
 * which the suites' leak checks see. */
void d_safe_point(os64_dom_t *dom)
{
    ++*d_tasks(dom);
    size_t dispatching = dom->cluster ? dom->cluster->dispatching : dom->dispatching;
    if (dispatching == 0) {
        d_queries_sweep(dom);
        d_web_animations_sweep(dom);
    }
#ifdef OS64_DOM_GC_STRESS
    JS_RunGC(dom->engine);
#endif
    if (!dispatching) d_audio_sweep(dom);
}

static bool sticky(os64_js_status_t status)
{
    return status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED || status == OS64_JS_HOST_FAILURE ||
        status == OS64_JS_FAILED_RUNTIME;
}

/* An entry's outcome into the task's: what it says of the script, never a
 * refusal of the entry itself (a runtime that failed earlier is already
 * the task's failure, and task_end reports how). */
static void fold(os64_js_outcome_t *into, const os64_js_outcome_t *from)
{
    if (from->status == OS64_JS_FAILED_RUNTIME || from->status == OS64_JS_BAD_ARGUMENT ||
        from->status == OS64_JS_BUSY || from->status == OS64_JS_ABI_MISMATCH) return;
    d_outcome_fold(into, from);
}

static void discard(JSContext *ctx)
{
    JSValue error = JS_GetException(ctx);
    JS_FreeValue(ctx, error);
}

/* A value kept for later, on one of the two lists. Past the binding's
 * budget it is not kept, and its event is not fired. */
static void pending_push(os64_dom_t *dom, JSContext *ctx, JSValueConst value, bool error, uint32_t script)
{
    struct DPending *item = d_alloc(dom, sizeof(*item));
    if (item == NULL) return;
    item->value = JS_DupValue(ctx, value);
    item->script = script;
    dom->pending_held++;
    struct DPending **head = error ? &dom->errors : &dom->handled;
    struct DPending **last = error ? &dom->errors_last : &dom->handled_last;
    if (*last != NULL) (*last)->next = item;
    else *head = item;
    *last = item;
}

static JSValue pending_pop(os64_dom_t *dom, bool error, uint32_t *script)
{
    struct DPending **head = error ? &dom->errors : &dom->handled;
    struct DPending *item = *head;
    *head = item->next;
    if (*head == NULL) *(error ? &dom->errors_last : &dom->handled_last) = NULL;
    JSValue value = item->value;
    if (script != NULL) *script = item->script;
    d_free(dom, item);
    dom->pending_held--;
    return value;
}

/* THE SCRIPTS' NAMES (the MUTED ERRORS paragraph above). A script's name in
 * the engine is the binding's, `os64-script:<n>`, never one the page or the
 * address gives, so a frame or a function names its script by a lookup and
 * nothing is read back out of text a page can shape. `n` is a place in the
 * table of the binding that gave the name. A window's script can call and
 * throw in another's, so a cluster's later windows say which they are,
 * `os64-script:<window>.<n>`: a name is one script's in all of them. */
#define D_SCRIPT_PREFIX "os64-script:"
#define D_SCRIPT_FOREIGN 1u
#define D_SCRIPT_TIMER 2u

static bool foreign(const os64_dom_t *dom, const char *address);

/* A record for `address` (NULL: the page's own), its number or D_NO_SCRIPT
 * when the binding's budget refused it. */
static uint32_t script_record(os64_dom_t *dom, const char *address, bool muted,
                              const os64_dom_script_options_t *options)
{
    if (dom->script_name_count == dom->script_name_cap) {
        uint32_t cap = dom->script_name_cap != 0 ? dom->script_name_cap * 2 : 8;
        struct DScriptName *grown = d_alloc(dom, (size_t)cap * sizeof(*grown));
        if (grown == NULL) return D_NO_SCRIPT;
        if (dom->script_name_count != 0)
            os64_memcpy(grown, dom->script_names, (size_t)dom->script_name_count * sizeof(*grown));
        d_free(dom, dom->script_names);
        dom->script_names = grown;
        dom->script_name_cap = cap;
    }
    char *copy = NULL;
    if (address != NULL) {
        size_t n = os64_strlen(address) + 1;
        copy = d_alloc(dom, n);
        if (copy == NULL) return D_NO_SCRIPT;
        os64_memcpy(copy, address, n);
    }
    dom->script_names[dom->script_name_count] = (struct DScriptName){
        copy, options != NULL ? *options : OS64_DOM_SCRIPT_SAYS_NOTHING, muted};
    return dom->script_name_count++;
}

/* The name of the binding's script `n`, into `out`; false when `cap` is too
 * small for it. */
static bool script_name(const os64_dom_t *dom, uint32_t n, char *out, size_t cap)
{
    int length = dom->script_window == 0
        ? os64_snprintf(out, cap, D_SCRIPT_PREFIX "%u", n)
        : os64_snprintf(out, cap, D_SCRIPT_PREFIX "%u.%u", dom->script_window, n);
    return (size_t)length < cap;
}

/* The binding of `dom`'s cluster that gave `name`, and the script's place
 * in its table in *n. NULL for any other name (a handler attribute's, code
 * a page compiled with eval or Function, a module's), and for one whose
 * binding has no table left. */
static const os64_dom_t *script_owner(const os64_dom_t *dom, const char *name, uint32_t *n)
{
    size_t prefix = sizeof(D_SCRIPT_PREFIX) - 1;
    *n = D_NO_SCRIPT;
    if (name == NULL || os64_memcmp(name, D_SCRIPT_PREFIX, prefix) != 0) return NULL;
    uint64_t part[2] = {0, 0};
    size_t parts = 0, digits = 0;
    for (const char *p = name + prefix; *p != '\0'; p++) {
        if (*p == '.' && parts == 0 && digits != 0) {
            parts = 1;
            digits = 0;
            continue;
        }
        if (*p < '0' || *p > '9' || part[parts] > UINT32_MAX) return NULL;
        part[parts] = part[parts] * 10 + (uint64_t)(*p - '0');
        digits++;
    }
    if (digits == 0) return NULL;
    uint64_t window = parts != 0 ? part[0] : 0;
    const os64_dom_t *its = dom;
    if (window != dom->script_window) {
        if (dom->cluster == NULL || window >= dom->cluster->count) return NULL;
        its = dom->cluster->members[window];
    }
    if (part[parts] >= its->script_name_count) return NULL;
    *n = (uint32_t)part[parts];
    return its;
}

/* The place in the binding's own table a name of its names, or D_NO_SCRIPT
 * for any other name. */
static uint32_t script_named(const os64_dom_t *dom, const char *name)
{
    uint32_t n;
    return script_owner(dom, name, &n) == dom ? n : D_NO_SCRIPT;
}

static bool script_muted(const os64_dom_t *dom, uint32_t script)
{
    return script < dom->script_name_count && dom->script_names[script].muted;
}

/* Whether a script of the binding's is the page's own: an inline one's, a
 * string timer's. */
static bool script_of_page(const os64_dom_t *dom, uint32_t script)
{
    return script < dom->script_name_count && dom->script_names[script].address == NULL &&
        !dom->script_names[script].muted;
}

const char *os64_dom_script_address(const os64_dom_t *dom, const char *name)
{
    if (dom == NULL) return NULL;
    uint32_t script;
    const os64_dom_t *its = script_owner(dom, name, &script);
    return its != NULL ? its->script_names[script].address : NULL;
}

/* The address a stack the engine lays out names a script by
 * (JS_SetScriptAddressHandler, libjs patch 0053): a classic script's own,
 * the document's for the page's inline scripts, and none for any other
 * name, the cross-site placeholder's among them, which the engine then
 * prints as compiled. A closed binding names none. */
static const char *stack_address(void *opaque, const char *name)
{
    const os64_dom_t *dom = opaque;
    if (dom->closed) return NULL;
    uint32_t script = script_named(dom, name);
    if (script_of_page(dom, script)) return dom->url != NULL ? dom->url : "about:blank";
    return script != D_NO_SCRIPT ? dom->script_names[script].address : NULL;
}

void d_report_addresses(os64_dom_t *dom, JSContext *ctx)
{
    JS_SetScriptAddressHandler(ctx, stack_address, dom);
}

const char *os64_dom_frame_script(const os64_dom_t *dom, const os64_dom_frame_t *frame, bool *page)
{
    if (page != NULL) *page = false;
    char name[32];
    if (dom == NULL || frame == NULL || page == NULL || frame->file == NULL || frame->file_length >= sizeof(name))
        return NULL;
    os64_memcpy(name, frame->file, frame->file_length);
    name[frame->file_length] = '\0';
    uint32_t script;
    const os64_dom_t *its = script_owner(dom, name, &script);
    *page = its != NULL && script_of_page(its, script);
    return os64_dom_script_address(dom, name);
}

/* The address an error event names for a script: its own, else the page's. */
static const char *script_address(const os64_dom_t *dom, uint32_t script)
{
    const char *own = script < dom->script_name_count ? dom->script_names[script].address : NULL;
    return own != NULL ? own : dom->url != NULL ? dom->url : "about:blank";
}

/* The script whose failure it is when the stack does not say: the one
 * whose callback the binding is calling, else the last it called in this
 * task, else the one being run, else the page. */
static uint32_t current_script(const os64_dom_t *dom)
{
    if (dom->calling_script != D_NO_SCRIPT) return dom->calling_script;
    if (dom->task_script != D_NO_SCRIPT) return dom->task_script;
    if (dom->running_script != D_NO_SCRIPT) return dom->running_script;
    return D_SCRIPT_PAGE;
}

/* The running script, as the engine's stack names it: the nearest frame of
 * a script a binding named (QuickJS's JS_GetScriptOrModuleName, which
 * answers nothing for a native frame and passes over eval's), else
 * current_script. The walk stops a few native frames past the last script.
 *
 * The number is in the table of the binding that gave the name, `*its`,
 * which is another window's than `dom` where one window's script calls
 * another's member; with no name to say, `*its` is the one whose code is
 * running. A closed binding has no table left: its code is `dom`'s page's. */
static uint32_t running_script_of(os64_dom_t *dom, JSContext *ctx, os64_dom_t **its)
{
    JSContext *realm = JS_GetIncumbentContext(JS_GetRuntime(ctx));
    os64_dom_t *own = realm != NULL ? d_binding_any(realm) : NULL;
    *its = own != NULL && !own->closed ? own : dom;
    if (own != NULL && own->closed) return D_SCRIPT_PAGE;
    /* A handler attribute's code has no script of its own, and the nearest
     * one may be another window's: the code is its window's page's then. */
    JSValue record = JS_GetActiveScriptOrModule(JS_GetRuntime(ctx));
    JSContext *nearest = JS_GetScriptOrModuleContext(record);
    JS_FreeValue(ctx, record);
    if (realm != NULL && nearest != NULL && nearest != realm) return D_SCRIPT_PAGE;
    for (int level = 0, misses = 0; level < 32 && misses < 8; level++) {
        JSAtom atom = JS_GetScriptOrModuleName(ctx, level);
        if (atom == JS_ATOM_NULL) { misses++; continue; }
        misses = 0;
        const char *name = JS_AtomToCString(ctx, atom);
        JS_FreeAtom(ctx, atom);
        if (name == NULL) { discard(ctx); break; }
        uint32_t script;
        os64_dom_t *owner = (os64_dom_t *)script_owner(*its, name, &script);
        JS_FreeCString(ctx, name);
        if (owner != NULL) {
            *its = owner;
            return script;
        }
    }
    return current_script(*its);
}

/* `its` script in `dom`'s own numbers. Another window's script is known
 * here by its address and whether its errors are muted, recorded once
 * however often it is met; one at this page's address, or with no room for
 * its record, is the page's. */
static uint32_t script_here(os64_dom_t *dom, const os64_dom_t *its, uint32_t script)
{
    if (its == dom) return script;
    if (script_muted(its, script)) return D_SCRIPT_FOREIGN;
    const char *address = script_address(its, script);
    if (os64_streq(address, script_address(dom, D_SCRIPT_PAGE))) return D_SCRIPT_PAGE;
    for (uint32_t i = D_SCRIPT_FOREIGN + 1; i < dom->script_name_count; i++)
        if (!dom->script_names[i].muted && dom->script_names[i].address != NULL &&
            os64_streq(dom->script_names[i].address, address))
            return i;
    script = script_record(dom, address, false, NULL);
    return script != D_NO_SCRIPT ? script : D_SCRIPT_PAGE;
}

static uint32_t running_script(os64_dom_t *dom, JSContext *ctx)
{
    os64_dom_t *its;
    uint32_t script = running_script_of(dom, ctx, &its);
    return script_here(dom, its, script);
}

uint32_t d_callback_script(os64_dom_t *dom, JSContext *ctx, JSValueConst function)
{
    uint32_t script = D_NO_SCRIPT;
    /* The getter is the engine's own, so asking runs no page code; it
     * answers undefined for any function that is not a script's. */
    if (dom->filename_getter != NULL && JS_IsFunction(ctx, function)) {
        JSValue name = JS_Call(ctx, dom->filename_getter->value, function, 0, NULL);
        const char *text = JS_IsString(name) ? JS_ToCString(ctx, name) : NULL;
        /* A name with no memory to read it is as none. */
        bool failed = JS_IsException(name) || (text == NULL && JS_IsString(name));
        JS_FreeValue(ctx, name);
        if (failed && !d_exception_catchable(ctx)) return D_SCRIPT_FAILED;
        if (failed) discard(ctx);
        const os64_dom_t *its = script_owner(dom, text, &script);
        if (its != NULL) script = script_here(dom, its, script);
        if (text != NULL) JS_FreeCString(ctx, text);
    }
    return script != D_NO_SCRIPT ? script : running_script(dom, ctx);
}

bool d_synchronous_capture(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                            DSynchronousCallback *record)
{
    *record = (DSynchronousCallback)D_SYNCHRONOUS_CALLBACK_INIT;
    if (!JS_IsObject(value) || !d_settings(dom, synchronous)) {
        record->captured.value = JS_DupValue(ctx, value);
        return true;
    }
    JSContext *associated = JS_GetObjectRealm(ctx, value);
    record->entry = associated ? os64_js_query_realm_from_context(&dom->query, associated) : NULL;
    os64_js_status_t status = record->entry == NULL ? OS64_JS_BAD_ARGUMENT
        : os64_js_query_callback_capture(&dom->query, value, &record->captured);
    /* Code of a window that has gone still runs, and what it hands over is
     * taken with the ordinary answer: the record names that window's realm
     * as its incumbent, which libjs's capture will not, and so is refused
     * where it would be called (d_capture_retired). The value is held as
     * libjs's capture holds one, once, and d_synchronous_clear lets it go. */
    os64_js_realm_t *incumbent = status == OS64_JS_REALM_RETIRED
        ? os64_js_query_origin_realm(&dom->query, OS64_JS_SETTINGS_INCUMBENT) : NULL;
    if (incumbent != NULL) {
        record->captured = (os64_js_callback_t){JS_DupValue(ctx, value), dom->runtime, incumbent};
        return true;
    }
    if (status != OS64_JS_OK) {
        d_error(ctx, "InvalidStateError", "Synchronous callback settings are unavailable");
        return false;
    }
    return true;
}

void d_synchronous_clear(JSRuntime *rt, DSynchronousCallback *record)
{
    DSynchronousCallback held = *record;
    *record = (DSynchronousCallback)D_SYNCHRONOUS_CALLBACK_INIT;
    if (held.captured.runtime) {
        os64_js_outcome_t out;
        os64_js_callback_clear(held.captured.runtime, OS64_JS_ABI_ID, &held.captured, &out);
    } else JS_FreeValueRT(rt, held.captured.value);
}

bool d_capture_retired(const os64_js_realm_t *entry, const os64_js_callback_t *captured)
{
    return captured->runtime != NULL &&
           (os64_js_realm_is_retired(entry) || os64_js_realm_is_retired(captured->incumbent));
}

/* What a synchronous callback that can never run throws: Chrome 159's plain
 * Error (frames-f3 kit chrome_f36b_ce.txt, `A TreeWalker filter`;
 * chrome_f36b_e.txt, the H rows; Blink's own for every callback it will
 * not run). Chrome's message leads with the member, "Failed to execute
 * 'nextNode' on 'TreeWalker': ", and this one keeps only the words after
 * it. It is made in the caller's realm, ctx, where Chrome makes it in the
 * callback's; DEBTS books both differences. */
static JSValue not_runnable(JSContext *ctx)
{
    JSValue error = JS_NewError(ctx);
    if (JS_IsException(error)) return error;
    JSValue text = JS_NewString(ctx, "The provided callback is no longer runnable.");
    if (JS_IsException(text) ||
        JS_DefinePropertyValueStr(ctx, error, "message", text, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, error);
        return JS_EXCEPTION;
    }
    return JS_Throw(ctx, error);
}

bool d_synchronous_live(JSContext *ctx, const DSynchronousCallback *record)
{
    if (d_capture_retired(record->entry, &record->captured)) {
        not_runnable(ctx);
        return false;
    }
    return true;
}

/* The caller owns the guard. Keep callback-interface lookup and return
 * conversion in body so abrupt completion unwinds the same checked scope. */
JSValue d_synchronous_invoke(os64_dom_t *dom, JSContext *ctx, const DSynchronousCallback *record,
                             os64_js_callback_body_t *body, void *opaque)
{
    if (!record->captured.runtime) return body(ctx, record->captured.value, opaque);
    JSValue result = JS_UNDEFINED;
    const char *why = NULL;
    os64_js_status_t status = os64_js_query_callback_with_settings(&dom->query, record->entry,
        &record->captured, body, opaque, &result, &why);
    if (status != OS64_JS_OK && status != OS64_JS_EXCEPTION) {
        if (!JS_IsException(result)) {
            JS_FreeValue(ctx, result);
            result = status == OS64_JS_REALM_RETIRED || status == OS64_JS_REALM_FAILED
                ? not_runnable(ctx)
                : JS_ThrowInternalError(ctx, "Synchronous callback settings refused: %s", why ? why : "");
        }
        if (status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED ||
            status == OS64_JS_HOST_FAILURE || status == OS64_JS_FAILED_RUNTIME)
            JS_SetUncatchableException(ctx, true);
    }
    return result;
}

typedef struct {
    os64_dom_t *dom;
    JSValueConst self;
    int argc;
    JSValueConst *argv;
} SynchronousCall;

static JSValue synchronous_call(JSContext *ctx, JSValueConst callback, void *opaque)
{
    SynchronousCall *call = opaque;
    return d_require_callback(call->dom, ctx, callback)
        ? JS_Call(ctx, callback, call->self, call->argc, call->argv) : JS_EXCEPTION;
}

JSValue d_synchronous_call(os64_dom_t *dom, JSContext *ctx, const DSynchronousCallback *record,
                           JSValueConst self, int argc, JSValueConst *argv)
{
    SynchronousCall call = {dom, self, argc, argv};
    return d_synchronous_invoke(dom, ctx, record, synchronous_call, &call);
}

static bool scheduled_capture(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                              DScheduledCallback *record, bool enabled)
{
    *record = (DScheduledCallback)D_SCHEDULED_CALLBACK_INIT;
    if (enabled) {
        JSContext *associated = JS_GetCallbackRealm(ctx, value);
        record->entry = associated ? os64_js_query_realm_from_context(&dom->query, associated) : NULL;
        if (!record->entry || os64_js_query_callback_capture(&dom->query, value, &record->captured) != OS64_JS_OK) {
            d_error(ctx, "InvalidStateError", "Scheduled callback settings are unavailable");
            return false;
        }
        record->value = record->captured.value;
    } else record->value = JS_DupValue(ctx, value);
    return true;
}

bool d_scheduled_capture(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                          DScheduledCallback *record)
{
    return scheduled_capture(dom, ctx, value, record, d_settings(dom, scheduled));
}

bool d_observer_capture(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                         DScheduledCallback *record)
{
    return scheduled_capture(dom, ctx, value, record, d_settings(dom, observer));
}

bool d_custom_capture(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                       DScheduledCallback *record)
{
    return scheduled_capture(dom, ctx, value, record, d_settings(dom, custom));
}

int d_captured_eligible(os64_dom_t *dom, JSContext *ctx, const DScheduledCallback *record)
{
    if (!d_delivery_active(dom)) return 0;
    if (record->captured.runtime) {
        if (os64_js_realm_is_retired(record->captured.incumbent) ||
            os64_js_realm_is_retired(record->entry)) return 0;
        /* The executable-realm lookup runs no author code. Its revoked-proxy
         * exception belongs to the associated realm, just as invocation does. */
        ctx = os64_js_query_realm_context(&dom->query, record->entry);
        if (!ctx) return 0;
    }
    return d_callback_eligible(dom, ctx, record->value);
}

bool d_scheduled_live(JSContext *ctx, const DScheduledCallback *record)
{
    if (d_capture_retired(record->entry, &record->captured)) {
        d_error(ctx, "InvalidStateError", "Scheduled callback settings have retired");
        return false;
    }
    return true;
}

void d_scheduled_clear(os64_dom_t *dom, DScheduledCallback *record)
{
    DScheduledCallback held = *record;
    *record = (DScheduledCallback)D_SCHEDULED_CALLBACK_INIT;
    if (held.captured.runtime) {
        os64_js_outcome_t out;
        os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, &held.captured, &out);
    } else JS_FreeValueRT(dom->engine, held.value);
}

void d_scheduled_call(os64_dom_t *report, const DScheduledCallback *record,
                       JSValueConst self, int argc, JSValueConst *argv, os64_js_outcome_t *out)
{
    if (record->captured.runtime)
        os64_js_callback_call(report->realm, record->entry, OS64_JS_ABI_ID,
                             &record->captured, self, argc, argv, out);
    else os64_js_realm_call(report->realm, OS64_JS_ABI_ID, record->value, self, argc, argv, NULL, out);
    if (out->status == OS64_JS_REALM_RETIRED || out->status == OS64_JS_REALM_FAILED)
        os64_memset(out, 0, sizeof(*out));
}

typedef struct {
    os64_dom_t *activity;
    JSValueConst self;
    int argc;
    JSValueConst *argv;
    bool construct;
} ScheduledInvocation;

static JSValue scheduled_body(JSContext *ctx, JSValueConst function, void *opaque)
{
    ScheduledInvocation *call = opaque;
    int eligible = d_delivery_eligible(call->activity, ctx, function);
    return eligible < 0 ? JS_EXCEPTION : eligible == 0 ? JS_UNDEFINED
        : call->construct ? JS_CallConstructor(ctx, function, call->argc, call->argv)
        : JS_Call(ctx, function, call->self, call->argc, call->argv);
}

/* An admitted DOM call, native job or binding timer owns the turn and guard.
 * Prepare the author callback, preserving its pending terminal exception. */
static JSValue scheduled_invoke(os64_dom_t *activity, JSContext *ctx, const DScheduledCallback *record,
                                JSValueConst self, int argc, JSValueConst *argv, bool construct)
{
    ScheduledInvocation call = {activity, self, argc, argv, construct};
    if (!record->captured.runtime) return scheduled_body(ctx, record->value, &call);
    JSValue result = JS_UNDEFINED;
    const char *why = NULL;
    os64_js_status_t status = os64_js_query_callback_with_settings(&activity->query, record->entry,
        &record->captured, scheduled_body, &call, &result, &why);
    if (status != OS64_JS_OK && status != OS64_JS_EXCEPTION) {
        if (!JS_IsException(result)) {
            JS_FreeValue(ctx, result);
            result = status == OS64_JS_REALM_RETIRED || status == OS64_JS_REALM_FAILED ? JS_UNDEFINED
                : JS_ThrowInternalError(ctx, "Scheduled callback settings refused: %s", why ? why : "");
        }
        if (status == OS64_JS_LIMIT || status == OS64_JS_CANCELLED ||
            status == OS64_JS_HOST_FAILURE || status == OS64_JS_FAILED_RUNTIME)
            JS_SetUncatchableException(ctx, true);
    }
    return result;
}

JSValue d_scheduled_invoke(os64_dom_t *activity, JSContext *ctx, const DScheduledCallback *record,
                           JSValueConst self, int argc, JSValueConst *argv)
{
    return scheduled_invoke(activity, ctx, record, self, argc, argv, false);
}

JSValue d_scheduled_construct(os64_dom_t *activity, JSContext *ctx, const DScheduledCallback *record)
{
    return scheduled_invoke(activity, ctx, record, JS_UNDEFINED, 0, NULL, true);
}

uint32_t d_callback_record(os64_dom_t *dom, JSContext *ctx, JSValueConst function,
                           os64_dom_t **report_owner)
{
    *report_owner = d_callback_owner(dom, ctx, function);
    if (*report_owner == NULL) {
        if (!d_exception_catchable(ctx)) return D_SCRIPT_FAILED;
        discard(ctx);
        *report_owner = dom;
    }
    return d_callback_script(*report_owner, ctx, function);
}

DScripts d_script_enter(os64_dom_t *dom, uint32_t script)
{
    DScripts before = {dom->running_script, dom->calling_script, dom->task_script, dom->thrown_script};
    dom->calling_script = script;
    if (script != D_NO_SCRIPT) dom->task_script = script;
    return before;
}

void d_script_leave(os64_dom_t *dom, const DScripts *before, bool top)
{
    dom->running_script = before->running;
    dom->calling_script = before->calling;
    dom->thrown_script = before->thrown;
    if (!top) dom->task_script = before->task;
}

void os64_dom_script_options(const os64_html_node_t *element, os64_dom_script_options_t *options)
{
    *options = OS64_DOM_SCRIPT_SAYS_NOTHING;
    const os64_html_attr_t *cors = os64_html_attr_ns(element, NULL, "crossorigin");
    const os64_html_attr_t *policy = os64_html_attr_ns(element, NULL, "referrerpolicy");
    options->cors = cors != NULL;
    if (cors != NULL && os64_streq_nocase(cors->value, "use-credentials"))
        options->credentials = WAY_CREDENTIALS_INCLUDE;
    options->policy = way_policy_written(WAY_POLICY_WRITER_PLAIN, policy != NULL ? policy->value : NULL);
}

/* The number of a script at `address`, or of an inline one: the page's
 * record serves every inline script that says nothing of its imports. With
 * no room for a record, one that says something takes the timer's: its
 * imports name no referrer and carry nobody's cookies to another site,
 * where the page's record would name a page the script asked to keep quiet.
 * Another site's is muted unless it was fetched with CORS, where its server
 * let the page read it; with no room for a record it is muted either way,
 * the shared record standing for no address its errors could name. */
static uint32_t script_number(os64_dom_t *dom, const char *address, const os64_dom_script_options_t *options)
{
    bool says = options != NULL && (options->credentials != WAY_CREDENTIALS_SAME_ORIGIN ||
                                    options->policy != WAY_POLICY_UNSAID);
    if (address == NULL && !says) return D_SCRIPT_PAGE;
    bool far = address != NULL && foreign(dom, address);
    uint32_t script = script_record(dom, address, far && !(options != NULL && options->cors), options);
    return script != D_NO_SCRIPT ? script : far ? D_SCRIPT_FOREIGN : says ? D_SCRIPT_TIMER : D_SCRIPT_PAGE;
}

bool os64_dom_script_name_as(os64_dom_t *dom, const char *address, const os64_dom_script_options_t *options,
                             char *out, size_t cap)
{
    if (dom == NULL || dom->closed || out == NULL || cap == 0) return false;
    dom->running_script = script_number(dom, address, options);
    return script_name(dom, dom->running_script, out, cap);
}

bool os64_dom_script_name(os64_dom_t *dom, const char *address, char *out, size_t cap)
{
    return os64_dom_script_name_as(dom, address, NULL, out, cap);
}

uint32_t d_script_inline(os64_dom_t *dom, const os64_html_node_t *script, char *out, size_t cap)
{
    os64_dom_script_options_t options;
    os64_dom_script_options(script, &options);
    uint32_t number = script_number(dom, NULL, &options);
    script_name(dom, number, out, cap);
    return number;
}

void d_script_timer_name(os64_dom_t *dom, char *out, size_t cap)
{
    dom->running_script = D_SCRIPT_TIMER;
    script_name(dom, D_SCRIPT_TIMER, out, cap);
}

os64_dom_imports_t os64_dom_script_imports(const os64_dom_t *dom, const char *name,
                                           os64_dom_script_options_t *options, const char **address)
{
    *options = OS64_DOM_SCRIPT_SAYS_NOTHING;
    *address = NULL;
    uint32_t script = dom != NULL ? script_named(dom, name) : D_NO_SCRIPT;
    if (script == D_NO_SCRIPT) return OS64_DOM_IMPORT_DOCUMENT;
    const struct DScriptName *record = &dom->script_names[script];
    *options = record->options;
    if (record->muted) return OS64_DOM_IMPORT_NONE;
    if (record->address == NULL) return script == D_SCRIPT_TIMER ? OS64_DOM_IMPORT_TIMER : OS64_DOM_IMPORT_DOCUMENT;
    *address = record->address;
    return OS64_DOM_IMPORT_ADDRESS;
}

uint32_t d_script_import(os64_dom_t *dom, const char *address, bool muted, char *out, size_t cap)
{
    uint32_t script = script_record(dom, address, muted, NULL);
    if (script == D_NO_SCRIPT) script = muted ? D_SCRIPT_FOREIGN : D_SCRIPT_PAGE;
    script_name(dom, script, out, cap);
    return script;
}

/* The escaped error let go of: heard, or its task closed. */
static void escape_release(os64_dom_t *dom)
{
    if (!dom->escape_held) return;
    dom->escape_held = false;
    JS_FreeValueRT(dom->engine, dom->escape_error);
}

void d_script_import_escaped(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script)
{
    if (!JS_IsObject(error)) return;
    if (dom->escape_held && JS_VALUE_GET_PTR(dom->escape_error) == JS_VALUE_GET_PTR(error)) return;
    escape_release(dom);
    dom->escape_error = JS_DupValue(ctx, error);
    dom->escape_script = script;
    dom->escape_held = true;
}

static void nested_hold(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script, bool running);

/* THE SCRIPT HOST'S HOOKS, called inside the wrapper's guard: each keeps
 * the value, or answers, and runs nothing. */
static void host_exception(void *opaque, JSContext *ctx, JSValue error)
{
    os64_dom_t *dom = opaque;
    uint32_t script = dom->thrown_script != D_NO_SCRIPT ? dom->thrown_script : current_script(dom);
    dom->thrown_script = D_NO_SCRIPT;
    if (dom->escape_held && JS_IsObject(error)
        && JS_VALUE_GET_PTR(dom->escape_error) == JS_VALUE_GET_PTR(error))
        script = dom->escape_script;
    escape_release(dom);
    if (!d_delivery_active(dom) || !dom->options.modern) return;
    if (dom->reporting_error) {
        nested_hold(dom, ctx, error, script, false);
        return;
    }
    pending_push(dom, ctx, error, true, script);
}

static uint32_t host_rejected(void *opaque, JSContext *ctx, JSValue promise)
{
    (void)promise;
    os64_dom_t *dom = opaque;
    if (!d_delivery_active(dom) || !dom->options.modern) return D_SCRIPT_PAGE;
    return running_script(dom, ctx);
}

static void host_handled(void *opaque, JSContext *ctx, JSValue promise)
{
    os64_dom_t *dom = opaque;
    if (!d_delivery_active(dom) || !dom->options.modern) return;
    if (JS_VALUE_GET_PTR(promise) == dom->rejection_firing) dom->rejection_handled = true;
    else pending_push(dom, ctx, promise, false, D_SCRIPT_PAGE);
}

bool d_report_host(os64_dom_t *dom)
{
    dom->running_script = dom->calling_script = dom->task_script = dom->thrown_script = D_NO_SCRIPT;
    if (script_record(dom, NULL, false, NULL) != D_SCRIPT_PAGE ||
        script_record(dom, NULL, true, NULL) != D_SCRIPT_FOREIGN ||
        script_record(dom, NULL, false, NULL) != D_SCRIPT_TIMER)
        return false;
    const os64_js_script_host_t host = {dom, host_exception, host_handled, host_rejected};
    os64_js_outcome_t outcome;
    return os64_js_realm_set_script_host(dom->realm, OS64_JS_ABI_ID, &host, &outcome) == OS64_JS_OK;
}

void d_report_drain(os64_dom_t *dom)
{
    if (d_provider_busy(dom)) return;
    os64_js_outcome_t outcome;
    (void)os64_js_realm_set_script_host(dom->realm, OS64_JS_ABI_ID, NULL, &outcome);
    while (dom->errors != NULL) JS_FreeValueRT(dom->engine, pending_pop(dom, true, NULL));
    while (dom->handled != NULL) JS_FreeValueRT(dom->engine, pending_pop(dom, false, NULL));
    escape_release(dom);
    os64_memset(&dom->report, 0, sizeof(dom->report));
    dom->rejections_told = dom->rejections_untold = 0;
}

void d_report_free(os64_dom_t *dom)
{
    for (uint32_t i = 0; i < dom->script_name_count; i++) d_free(dom, dom->script_names[i].address);
    d_free(dom, dom->script_names);
    dom->script_names = NULL;
    dom->script_name_count = dom->script_name_cap = 0;
}

/* `name` as the uncaught report reads it (os64_js_error_field: the
 * prototype chain's data, nothing run), as text. NULL when there is none. */
static const char *data_string(JSContext *ctx, JSValueConst object, const char *name)
{
    JSValue value;
    if (os64_js_error_field(ctx, object, name, &value) < 0) {
        discard(ctx);
        return NULL;
    }
    if (JS_IsUndefined(value)) return NULL;
    const char *text = JS_ToCString(ctx, value);
    JS_FreeValue(ctx, value);
    if (text == NULL) discard(ctx);
    return text;
}

static void name_and_message(char *out, size_t cap, const char *name, const char *message)
{
    if (message != NULL && message[0] != '\0')
        os64_snprintf(out, cap, "%s: %s", name != NULL ? name : "Error", message);
    else os64_strcopy(out, cap, name != NULL ? name : "Error");
}

void d_error_text(os64_dom_t *dom, JSContext *ctx, JSValueConst value, char *out, size_t cap)
{
    (void)dom;
    const char *name, *message;
    if (d_dom_exception_fields(value, &name, &message)) {
        name_and_message(out, cap, name, message);
        return;
    }
    os64_strcopy(out, cap, JS_IsObject(value) ? "an object that is not an Error" : "a symbol");
    if (JS_IsSymbol(value)) return;
    if (!JS_IsObject(value)) {
        const char *text = JS_ToCString(ctx, value);
        if (text != NULL) {
            os64_strcopy(out, cap, text);
            JS_FreeCString(ctx, text);
        } else discard(ctx);
        return;
    }
    /* An Error's head as libjs lays it out for the uncaught report, or an
     * object that carries a message as one does (a library's own error
     * type, made without the Error constructor). */
    if (JS_IsError(ctx, value)) {
        if (!os64_js_error_head(ctx, value, out, cap, NULL)) out[0] = '\0';
        return;
    }
    const char *own_name = data_string(ctx, value, "name");
    const char *own_message = data_string(ctx, value, "message");
    if (own_message != NULL) {
        if (own_name != NULL) name_and_message(out, cap, own_name, own_message);
        else os64_strcopy(out, cap, own_message);
    }
    if (own_name != NULL) JS_FreeCString(ctx, own_name);
    if (own_message != NULL) JS_FreeCString(ctx, own_message);
}

/* The number before position `end` of `text`, read backwards and capped,
 * and where it starts; false when there is no digit there. */
static bool number_before(const char *text, const char *end, const char **start, uint32_t *value)
{
    const char *at = end;
    while (at > text && at[-1] >= '0' && at[-1] <= '9') at--;
    if (at == end) return false;
    uint64_t n = 0;
    for (const char *p = at; p < end; p++) n = n < UINT32_MAX ? n * 10 + (uint64_t)(*p - '0') : n;
    *value = n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
    *start = at;
    return true;
}

bool os64_dom_stack_frame(const char *stack, os64_dom_frame_t *frame)
{
    if (stack == NULL || frame == NULL) return false;
    /* The engine ends every frame with a newline, so a line without one
     * was cut short (an outcome's stack_trace is capped) and is no frame. */
    for (const char *start = stack; *start != '\0';) {
        const char *end = start;
        while (*end != '\0' && *end != '\n') end++;
        if (*end != '\n') break;
        const char *at, *last = end > start && end[-1] == ')' ? end - 1 : end;
        uint32_t line, column;
        if (number_before(start, last, &at, &column) && at > start && at[-1] == ':' &&
            number_before(start, at - 1, &at, &line) && at > start && at[-1] == ':') {
            const char *text = start, *file_end = at - 1;
            while (text < file_end && *text == ' ') text++;
            if (file_end - text >= 3 && os64_memcmp(text, "at ", 3) == 0) text += 3;
            *frame = (os64_dom_frame_t){.file = text, .file_length = (size_t)(file_end - text),
                                        .line = line, .column = column};
            /* "f (file:line:col)": the file is after the last " (", the
             * function before it. A function's name is the page's and may
             * hold " (" too; the search runs back from the place, so it
             * finds the one the writer put before the file, which is a
             * name the binding or the engine gave and holds none. */
            if (last != end)
                for (const char *open = file_end; open > text + 1; open--)
                    if (open[-1] == '(' && open[-2] == ' ') {
                        /* The engine's `<anonymous>` and `<eval>` (a
                         * script's own code) name no function. */
                        size_t length = (size_t)(open - 2 - text);
                        bool anonymous = length >= 2 && text[0] == '<' && text[length - 1] == '>';
                        frame->function = anonymous || length == 0 ? NULL : text;
                        frame->function_length = frame->function != NULL ? length : 0;
                        frame->file = open;
                        frame->file_length = (size_t)(file_end - open);
                        break;
                    }
            /* Text that did not parse, in a file the engine or the binding
             * names in angle brackets, is no script's: JSON (`<input>`,
             * `<body>`, `<response>`) or an eval's source that did not
             * compile. That frame, the parse-error form with no function,
             * is passed over as a native one is, so the place is the script
             * that asked. A function running in eval'd code keeps its own. */
            if (!(last == end && frame->file_length >= 2 && frame->file[0] == '<' &&
                  frame->file[frame->file_length - 1] == '>'))
                return true;
        }
        start = end + 1;
    }
    return false;
}

bool d_error_stack(JSContext *ctx, JSValueConst error, char *out, size_t cap)
{
    bool truncated = false;
    (void)os64_js_error_stack(ctx, error, out, cap, &truncated);
    return truncated;
}

/* Where an error was made, its file, line and column: the first frame the
 * engine captured (JS_GetErrorFrames) that names a place in a script, read
 * from the frames themselves, so no text a page chose (its `stack`, its
 * functions' names) is parsed for it. A native frame has no place; a host
 * implementation's frame (the Streams script's, where the binding prepares
 * it as one) is laid out in `stack` as a native one, and an error it
 * throws is placed at the page's call, as Chrome places it; a compile that
 * failed in a file the engine or the binding names in angle brackets (JSON
 * text, eval'd source) is no script's: each is passed over. It says where,
 * never whose: that is the script's name's (running_script), which no text
 * decides. *file is the name that script was compiled under, a reference
 * the caller frees, or JS_ATOM_NULL with no place. */
static void error_location(JSContext *ctx, JSValueConst error, uint32_t *line, uint32_t *col, JSAtom *file)
{
    *line = *col = 0;
    *file = JS_ATOM_NULL;
    int count = JS_GetErrorFrames(ctx, error, 0, NULL, 0);
    for (int i = 0; i < count; i++) {
        JSErrorFrame frame;
        JS_GetErrorFrames(ctx, error, i, &frame, 1);
        if (frame.kind == JS_ERROR_FRAME_NATIVE || frame.kind == JS_ERROR_FRAME_HOST || frame.file == JS_ATOM_NULL ||
            frame.line <= 0)
            continue;
        if (frame.kind == JS_ERROR_FRAME_COMPILE) {
            const char *name = JS_AtomToCString(ctx, frame.file);
            if (name == NULL) { discard(ctx); continue; }
            size_t length = os64_strlen(name);
            bool bracketed = length >= 2 && name[0] == '<' && name[length - 1] == '>';
            JS_FreeCString(ctx, name);
            if (bracketed) continue;
        }
        *file = JS_DupAtom(ctx, frame.file);
        *line = (uint32_t)frame.line;
        *col = frame.column > 0 ? (uint32_t)frame.column : 0;
        return;
    }
}

/* Where the running script is, for a value thrown with no frames of its own:
 * the place an Error made now says it was made, which is the nearest
 * script frame (the engine leaves out the constructor's own, and a
 * binding's native function has none). */
static void here_location(os64_dom_t *dom, JSContext *ctx, uint32_t *line, uint32_t *col, JSAtom *file)
{
    JSValue here = JS_CallConstructor(ctx, dom->error_constructor->value, 0, NULL);
    if (JS_IsException(here)) { discard(ctx); return; }
    error_location(ctx, here, line, col, file);
    JS_FreeValue(ctx, here);
}

const char *d_running_place(os64_dom_t *dom, JSContext *ctx, uint32_t *line, uint32_t *col)
{
    *line = *col = 0;
    JSAtom file = JS_ATOM_NULL;
    here_location(dom, ctx, line, col, &file);
    os64_dom_t *its;
    uint32_t script = running_script_of(dom, ctx, &its);
    const char *name = file != JS_ATOM_NULL ? JS_AtomToCString(ctx, file) : NULL;
    if (name == NULL && file != JS_ATOM_NULL) discard(ctx);
    JS_FreeAtom(ctx, file);
    const char *address = "";
    /* Code a page compiled with eval or Function is no script's, and a
     * handler attribute's is its page's. */
    if (name != NULL && *line != 0 && name[0] != '<' && name[0] != '\0')
        address = script_address(its, script_named(its, name) != D_NO_SCRIPT ? script : D_SCRIPT_PAGE);
    if (name != NULL) JS_FreeCString(ctx, name);
    return address;
}

/* The error event for `error`, `script`'s: HTML's muted errors make one of
 * another site's script "Script error." and nothing else, so no page reads
 * another site's failure; any other names the place the error was made and
 * the file that is in, the script's own when the error has no place. */
typedef struct {
    char message[OS64_JS_MESSAGE_CAP + 16];
    const char *filename;      /* a binding's of the cluster, while it lives, or `module` */
    char *module;              /* facts_free's */
    uint32_t line, col;
} ErrorFacts;

static void facts_free(os64_dom_t *dom, ErrorFacts *f)
{
    d_free(dom, f->module);
    f->module = NULL;
}

/* Whether a file's name is a host's for an inline module
 * (OS64_DOM_INLINE_MARK). */
static bool inline_module(const char *name)
{
    size_t end = os64_strlen(name), mark = sizeof(OS64_DOM_INLINE_MARK) - 1, digits = end;
    while (digits > 0 && name[digits - 1] >= '0' && name[digits - 1] <= '9') digits--;
    return digits < end && digits >= mark && os64_memcmp(name + digits - mark, OS64_DOM_INLINE_MARK, mark) == 0;
}

/* The address the frame at `file` has, for the event's filename to say the
 * file its line and column count in: a module is compiled under its own
 * address, which has a scheme and no space after it; a script of a
 * window's is named by its record there, whichever window hears the error.
 * Any other name (eval'd code's, an inline module's, a host's own words
 * for a script) is `script`'s, whose failure it is, as another site's
 * script is. */
static void frame_filename(os64_dom_t *dom, JSContext *ctx, JSAtom file, uint32_t script, ErrorFacts *f)
{
    f->filename = script_address(dom, script);
    const char *name = file != JS_ATOM_NULL ? JS_AtomToCString(ctx, file) : NULL;
    if (name == NULL) {
        if (file != JS_ATOM_NULL) discard(ctx);
        return;
    }
    uint32_t framed;
    const os64_dom_t *its = script_owner(dom, name, &framed);
    size_t scheme = 0;
    while ((name[scheme] | 32) >= 'a' && (name[scheme] | 32) <= 'z') scheme++;
    if (its != NULL) {
        if (!script_muted(its, framed)) f->filename = script_address(its, framed);
    } else if (scheme > 1 && name[scheme] == ':' && name[scheme + 1] > ' ' && !inline_module(name)) {
        size_t length = os64_strlen(name) + 1;
        f->module = d_alloc(dom, length);
        if (f->module != NULL) {
            os64_memcpy(f->module, name, length);
            f->filename = f->module;
        }
    }
    JS_FreeCString(ctx, name);
}

static void error_facts(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script, bool running,
                        ErrorFacts *f)
{
    if (script_muted(dom, script)) {
        *f = (ErrorFacts){.filename = ""};
        os64_strcopy(f->message, sizeof(f->message), "Script error.");
        return;
    }
    JSAtom file;
    error_location(ctx, error, &f->line, &f->col, &file);
    char text[OS64_JS_MESSAGE_CAP];
    d_error_text(dom, ctx, error, text, sizeof(text));
    os64_snprintf(f->message, sizeof(f->message), "Uncaught %s", text);
    if (f->line == 0 && running) here_location(dom, ctx, &f->line, &f->col, &file);
    f->module = NULL;
    frame_filename(dom, ctx, file, script, f);
    JS_FreeAtom(ctx, file);
}

static JSValue error_event(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script, const ErrorFacts *f)
{
    return d_error_event_new(dom, ctx, f->message, f->filename, f->line, f->col,
                             script_muted(dom, script) ? JS_NULL : error);
}

/* An error a worker's global did not cancel (nothing listened, or nothing
 * cancelled it) goes on to its owner, where HTML's "report an exception"
 * for a worker continues: an ErrorEvent at the Worker object. */
static void worker_unhandled(os64_dom_t *dom, const ErrorFacts *f)
{
    if (!d_is_worker(dom) || dom->workers.report == NULL) return;
    os64_dom_worker_report_t report = {.message = f->message, .filename = f->filename != NULL ? f->filename : "",
                                       .line = f->line, .column = f->col};
    dom->workers.report(dom->workers.opaque, dom->worker_link, &report);
}

/* AN ERROR THROWN WHILE A WORKER'S GLOBAL FIRES ONE (its onerror threw):
 * HTML's error reporting mode dispatches it at no global, and, not
 * handled, it goes on to the Worker. It is held in the firing frame's
 * slot and told after the error being fired, Chrome's order (the kit's
 * capture: the message handler's error, then the error handler's). One
 * is held: a held error's own dispatch never runs, so none can nest in
 * it. A window's goes no further. */
typedef struct DNested {
    ErrorFacts facts;
    bool held;
} DNested;

static void nested_hold(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script, bool running)
{
    DNested *n = dom->nested_error;
    if (!d_is_worker(dom) || n == NULL || n->held) return;
    error_facts(dom, ctx, error, script, running, &n->facts);
    n->held = true;
}

/* The error event being fired at a worker's global, then any error its
 * handlers threw: each told to the Worker when not handled. */
static void nested_begin(os64_dom_t *dom, DNested *n)
{
    n->held = false;
    dom->nested_error = n;
    dom->reporting_error = true;
}
static void nested_end(os64_dom_t *dom, DNested *n, bool told, const ErrorFacts *facts)
{
    dom->reporting_error = false;
    dom->nested_error = NULL;
    if (told) worker_unhandled(dom, facts);
    if (n->held) {
        worker_unhandled(dom, &n->facts);
        facts_free(dom, &n->facts);
    }
}

/* Fires `event` at window inside the open task, through os64_js_call:
 * whether a listener cancelled it. */
static bool fire_event(os64_dom_t *dom, JSValue event, os64_js_outcome_t *outcome)
{
    if (!d_delivery_active(dom)) return false;
    bool cancelled = false;
    os64_js_outcome_t call;
    os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, dom->report_fire->value, JS_UNDEFINED, 1, &event, &cancelled, &call);
    fold(outcome, &call);
    return cancelled;
}

/* The function fire_event calls: the event dispatched at window, answering
 * false when it was cancelled. */
static JSValue fire(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)self; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    int result = argc > 0 ? d_dispatch(dom, ctx, argv[0], NULL) : -1;
    if (result < 0) return JS_HasException(ctx) ? JS_EXCEPTION : JS_ThrowTypeError(ctx, "Nothing to fire");
    return JS_NewBool(ctx, result != 0);
}

void d_report_error(os64_dom_t *dom, JSContext *ctx, JSValueConst error, uint32_t script)
{
    if (!d_delivery_active(dom) || !dom->options.modern || dom->error_event_prototype == NULL) return;
    if (dom->reporting_error) {
        nested_hold(dom, ctx, error, script, true);
        return;
    }
    os64_js_outcome_t probe;
    os64_js_status_t running = os64_js_check_budget(dom->runtime, OS64_JS_ABI_ID, &probe);
    if (running == OS64_JS_BAD_ARGUMENT) {
        pending_push(dom, ctx, error, true, script);
        return;
    }
    bool listens = os64_dom_listens(dom, "error");
    if (running != OS64_JS_OK || (!listens && !d_is_worker(dom))) return;
    ErrorFacts facts;
    error_facts(dom, ctx, error, script, true, &facts);
    if (!listens) {
        worker_unhandled(dom, &facts);
        facts_free(dom, &facts);
        return;
    }
    JSValue event = error_event(dom, ctx, error, script, &facts);
    if (JS_IsException(event)) {
        discard(ctx);
        facts_free(dom, &facts);
        return;
    }
    DNested nested;
    nested_begin(dom, &nested);
    int result = d_dispatch(dom, ctx, event, NULL);
    nested_end(dom, &nested, result > 0, &facts);
    facts_free(dom, &facts);
    JS_FreeValue(ctx, event);
    /* The callers carry on as after any reported error; a runtime that
     * failed under the dispatch fails their next step again. */
    if (result < 0 && JS_HasException(ctx)) discard(ctx);
}

void d_errors_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    while (dom->errors != NULL) {
        uint32_t script;
        JSValue error = pending_pop(dom, true, &script);
        bool listens = ctx != NULL && os64_dom_listens(dom, "error");
        if (ctx != NULL && d_delivery_active(dom) && !sticky(outcome->status) && (listens || d_is_worker(dom))) {
            ErrorFacts facts;
            error_facts(dom, ctx, error, script, false, &facts);
            JSValue event = listens ? error_event(dom, ctx, error, script, &facts) : JS_UNDEFINED;
            if (JS_IsException(event)) discard(ctx);
            else if (JS_IsUndefined(event)) worker_unhandled(dom, &facts);
            else {
                DNested nested;
                nested_begin(dom, &nested);
                bool cancelled = fire_event(dom, event, outcome);
                nested_end(dom, &nested, !cancelled && !sticky(outcome->status), &facts);
                JS_FreeValue(ctx, event);
            }
            facts_free(dom, &facts);
        }
        JS_FreeValueRT(dom->engine, error);
    }
}

/* HTML puts no muted promise among those a later handler is owed a
 * rejectionhandled for: the binding's set holds each muted promise it
 * took, made with the intrinsic WeakSet at the first, and handled_fire
 * asks it. False when the promise could not be kept (the budget refused
 * the set, or the engine its memory), which the caller remembers as
 * muted_forgotten: from then on no rejectionhandled fires at all, since
 * the binding can no longer tell which are another site's. */
static bool remember_muted(os64_dom_t *dom, JSContext *ctx, JSValueConst promise)
{
    if (dom->weak_set[0] == NULL) return false;
    if (dom->muted_promises == NULL) {
        JSValue set = JS_CallConstructor(ctx, dom->weak_set[0]->value, 0, NULL);
        dom->muted_promises = d_retain(dom, ctx, set);
        if (dom->muted_promises == NULL) {
            discard(ctx);
            return false;
        }
    }
    JSValue added = JS_Call(ctx, dom->weak_set[1]->value, dom->muted_promises->value, 1, &promise);
    bool kept = !JS_IsException(added);
    if (!kept) discard(ctx);
    JS_FreeValue(ctx, added);
    return kept;
}

/* One rejection the runtime handed over: its unhandledrejection, the
 * task's failure unless a listener cancelled it, and, unless a handler
 * reached it during the event, its place among the promises a later
 * handler names (host_handled). One another site's script made (`script`,
 * the running script when it was rejected: host_rejected) is the task's
 * failure and no page's event, as HTML's rejection tracker ignores a muted
 * script's. */
static void unhandled(os64_dom_t *dom, JSValue promise, JSValue reason, const char *task, uint32_t script,
                      os64_js_outcome_t *outcome)
{
    if (!d_delivery_active(dom)) {
        JS_FreeValueRT(dom->engine, promise);
        JS_FreeValueRT(dom->engine, reason);
        return;
    }
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    bool cancelled = false, muted = script_muted(dom, script);
    if (ctx != NULL && muted && !remember_muted(dom, ctx, promise)) dom->muted_forgotten = true;
    if (ctx != NULL && !muted && dom->options.modern && dom->rejection_event_prototype != NULL &&
        !sticky(outcome->status) && os64_dom_listens(dom, "unhandledrejection")) {
        JSValue event = d_rejection_event_new(dom, ctx, "unhandledrejection", promise, reason, true);
        if (JS_IsException(event)) discard(ctx);
        else {
            dom->rejection_firing = JS_VALUE_GET_PTR(promise);
            dom->rejection_handled = false;
            cancelled = fire_event(dom, event, outcome);
            dom->rejection_firing = NULL;
            JS_FreeValue(ctx, event);
        }
    }
    bool first = ctx != NULL && d_delivery_active(dom) && !cancelled && outcome->status == OS64_JS_OK;
    bool told = ctx != NULL && d_delivery_active(dom) && !cancelled && !first && !sticky(outcome->status) && dom->options.failed != NULL;
    if (told && dom->rejections_told == D_REJECTIONS_TOLD) {
        dom->rejections_untold++;
        told = false;
    } else if (told) dom->rejections_told++;
    if (first || told) {
        os64_js_outcome_t failure = {.status = OS64_JS_UNHANDLED_REJECTION};
        char text[OS64_JS_MESSAGE_CAP];
        d_error_text(dom, ctx, reason, text, sizeof(text));
        failure.diagnostic_truncated =
            (size_t)os64_snprintf(failure.message, sizeof(failure.message), "unhandled rejection: %s", text) >=
            sizeof(failure.message);
        failure.diagnostic_truncated |= d_error_stack(ctx, reason, failure.stack_trace, sizeof(failure.stack_trace));
        os64_strcopy(failure.source_name, sizeof(failure.source_name), task);
        if (first) d_outcome_fold(outcome, &failure);
        else failed_notice(dom, task, failure.message, failure.stack_trace);
    }
    JS_FreeValueRT(dom->engine, promise);
    JS_FreeValueRT(dom->engine, reason);
}

/* The rejectionhandled each promise on `due` is owed (a list taken whole
 * from the binding's, `last` its end, whose entries this frees). HTML fires
 * each in a task of its own, so the microtasks one event's listeners queue
 * run before the next: once an event leaves a job runnable, the entries
 * after it go back to the head of the binding's list, for the pass after
 * the next checkpoint, as os64_js_take_rejection waits for one. */
static void handled_fire(os64_dom_t *dom, struct DPending *due, struct DPending *last, os64_js_outcome_t *outcome)
{
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    while (due != NULL) {
        if (d_delivery_active(dom) && JS_IsJobPending(dom->engine)) {
            last->next = dom->handled;
            if (dom->handled == NULL) dom->handled_last = last;
            dom->handled = due;
            return;
        }
        struct DPending *item = due;
        due = item->next;
        JSValue promise = item->value;
        d_free(dom, item);
        dom->pending_held--;
        /* A muted promise leaves the set as its handler is heard; one the
         * set could not be asked about is taken for muted. */
        bool muted = dom->muted_forgotten;
        if (d_delivery_active(dom) && !muted && ctx != NULL && dom->muted_promises != NULL) {
            JSValue gone = JS_Call(ctx, dom->weak_set[2]->value, dom->muted_promises->value, 1, &promise);
            if (JS_IsException(gone)) discard(ctx);
            muted = JS_IsException(gone) || JS_ToBool(ctx, gone) != 0;
            JS_FreeValue(ctx, gone);
        }
        if (ctx != NULL && d_delivery_active(dom) && !muted && !sticky(outcome->status) && os64_dom_listens(dom, "rejectionhandled")) {
            JSValue reason = JS_PromiseResult(ctx, promise);
            JSValue event = JS_IsException(reason) ? JS_EXCEPTION
                : d_rejection_event_new(dom, ctx, "rejectionhandled", promise, reason, false);
            JS_FreeValue(ctx, reason);
            if (JS_IsException(event)) discard(ctx);
            else {
                fire_event(dom, event, outcome);
                JS_FreeValue(ctx, event);
            }
        }
        JS_FreeValueRT(dom->engine, promise);
    }
}

void d_task_settle(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    for (;;) {
        if (sticky(outcome->status)) return;
        os64_js_outcome_t point;
        os64_js_status_t checked = os64_js_checkpoint(dom->runtime, OS64_JS_ABI_ID, &point);
        fold(outcome, &point);
        if (checked != OS64_JS_OK && checked != OS64_JS_EXCEPTION) return;
        /* The rejectionhandled owed now are those a handler reached before
         * this checkpoint: HTML queues each as a task, so a handler added by
         * a listener fired below has its reaction run (the next checkpoint)
         * before its event, which waits for the pass after it. */
        bool owed = false;
        size_t count = dom->cluster ? dom->cluster->count : 1;
        for (size_t i = 0; i < count && !sticky(outcome->status); ++i) {
            os64_dom_t *owner = dom->cluster ? dom->cluster->members[i] : dom;
            struct DPending *due = owner->handled, *last = owner->handled_last;
            owner->handled = owner->handled_last = NULL;
            owed = owed || owner->errors != NULL || due != NULL;
            d_errors_fire(owner, outcome);
            handled_fire(owner, due, last, outcome);
            JSValue promise, reason;
            uint32_t script;
            while (!sticky(outcome->status) &&
                   os64_js_realm_take_rejection(owner->realm, OS64_JS_ABI_ID, &promise, &reason, &script)) {
                owed = true;
                unhandled(owner, promise, reason, point.source_name, script, outcome);
            }
        }
        if (!owed) return;
    }
}

bool os64_dom_finalization_task_pending(const os64_dom_t *dom)
{
    return d_delivery_active(dom) &&
        os64_js_finalization_task_pending(dom->runtime, OS64_JS_ABI_ID);
}

bool os64_dom_finalization_task_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    if (!outcome) return false;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (!os64_dom_finalization_task_pending(dom)) return false;
    bool begun = false;
    os64_js_status_t status = os64_js_finalization_task_begin(dom->runtime, OS64_JS_ABI_ID, &begun, outcome);
    /* Settle errors, rejections and their microtasks before ending the task;
     * no later ordinary task lends them a new deadline or a reporting identity. */
    if (begun) d_task_finish(dom, outcome);
    return begun || status != OS64_JS_BUSY;
}

/* Whether a script came from another origin than the document's
 * (d_document_origin: an about:blank frame's is its parent's), which HTML's
 * muted errors are for when it was fetched without CORS, as the caller
 * knows. Only a name that is an address with a tuple origin can be another
 * site's script: an opaque one (data:), and a name that is no address at
 * all (a handler attribute's, one the address parser refuses), is not.
 * Against a page whose own origin cannot be read, such an address is taken
 * to be another site's. */
static bool origin_of(const char *address, char *out, size_t cap)
{
    /* The query and the fragment name no part of an origin, and the
     * address parser may refuse one (a space the host left unescaped). */
    char head[OS64_DOM_URL_MAX];
    size_t n = 0;
    while (address[n] != '\0' && address[n] != '?' && address[n] != '#' && n + 1 < sizeof(head)) {
        head[n] = address[n];
        n++;
    }
    head[n] = '\0';
    return d_origin(head, out, cap);
}

static bool foreign(const os64_dom_t *dom, const char *address)
{
    char script[OS64_DOM_URL_MAX], page[OS64_DOM_URL_MAX];
    if (!origin_of(address, script, sizeof(script)) || os64_streq(script, "null")) return false;
    return !d_document_origin_text(dom, page, sizeof(page)) || !os64_streq(page, script);
}

void d_script_settle(os64_dom_t *dom, const char *name, os64_js_outcome_t *outcome)
{
    os64_dom_t *driver = d_delivery_active(dom) ? dom : NULL;
    size_t count = dom->cluster ? dom->cluster->count : 1;
    for (size_t i = 0; i < count && driver == NULL; ++i) {
        os64_dom_t *member = dom->cluster ? dom->cluster->members[i] : dom;
        if (d_delivery_active(member)) driver = member;
    }
    if (driver == NULL) return;
    JSValue promise, reason;
    uint32_t script;
    bool taken = false, owed = false;
    os64_dom_t *owner = dom;
    for (size_t i = 0; i < count && !owed; ++i) {
        owner = dom->cluster ? dom->cluster->members[i] : dom;
        taken = os64_js_realm_take_rejection(owner->realm, OS64_JS_ABI_ID, &promise, &reason, &script);
        owed = taken || owner->errors != NULL || owner->handled != NULL;
    }
    if (!owed) return;
    /* The bracket's failures go after the script's own, so a rejection
     * after a script that threw is told to the host (options.failed). */
    os64_js_outcome_t begin, task = *outcome;
    if (os64_js_realm_task_begin(driver->realm, OS64_JS_ABI_ID, name, &begin) != OS64_JS_OK) {
        if (taken) {
            JS_FreeValueRT(dom->engine, promise);
            JS_FreeValueRT(dom->engine, reason);
        }
        return;
    }
    /* The script's own exception came before the checkpoint that left the
     * rejection. Each is muted or not by its own script. */
    d_errors_fire(owner, &task);
    if (taken) unhandled(owner, promise, reason, name, script, &task);
    d_task_finish(driver, &task);
    *outcome = task;
}

bool os64_dom_script_ended(os64_dom_t *dom, const char *name, os64_js_outcome_t *outcome)
{
    if (dom == NULL || dom->closed || name == NULL || outcome == NULL || d_provider_busy(dom)) return false;
    d_script_settle(dom, name, outcome);
    /* A script that left nothing owed opened no task, and a report of its
     * (a nested dispatch's error) is told here all the same. */
    d_task_close(dom, name, outcome);
    dom->running_script = D_NO_SCRIPT;
    return true;
}

static JSValue report_error(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    (void)self; (void)magic;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 1) return JS_ThrowTypeError(ctx, "reportError needs the error to report");
    /* The script that called it is the one reporting (HTML's "report an
     * exception" from the running script). */
    d_report_as(dom, ctx, argv[0], running_script(dom, ctx));
    return JS_UNDEFINED;
}

/* `object`'s own property `name` as the engine made it, before any page
 * ran: its getter when `getter`, else its value; NULL when there is none
 * or no memory. */
static DValue *intrinsic(os64_dom_t *dom, JSContext *ctx, JSValueConst object, const char *name, bool getter)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) return NULL;
    JSPropertyDescriptor descriptor;
    int present = JS_GetOwnProperty(ctx, &descriptor, object, atom);
    JS_FreeAtom(ctx, atom);
    if (present <= 0) return NULL;
    JSValue kept = getter ? descriptor.getter : descriptor.value;
    if (getter) descriptor.getter = JS_UNDEFINED;
    else descriptor.value = JS_UNDEFINED;
    JS_FreeValue(ctx, descriptor.value);
    JS_FreeValue(ctx, descriptor.getter);
    JS_FreeValue(ctx, descriptor.setter);
    if (!JS_IsFunction(ctx, kept)) {
        JS_FreeValue(ctx, kept);
        return NULL;
    }
    return d_retain(dom, ctx, kept);
}

/* What muting needs of the engine, taken now, before any page ran:
 * Function.prototype's fileName getter (d_callback_script), and WeakSet
 * with WeakSet.prototype's add and delete (remember_muted, handled_fire). */
static int muting_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValue function = JS_GetPropertyStr(ctx, global, "Function");
    JSValue prototype = JS_IsException(function) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, function, "prototype");
    JS_FreeValue(ctx, function);
    if (JS_IsException(prototype)) return -1;
    dom->filename_getter = intrinsic(dom, ctx, prototype, "fileName", true);
    JS_FreeValue(ctx, prototype);
    /* The set itself is made at the first muted rejection (remember_muted):
     * a call here could hear an allocation refused earlier in the
     * installer and fail the runtime under it. */
    dom->weak_set[0] = intrinsic(dom, ctx, global, "WeakSet", false);
    JSValue weak_prototype = dom->weak_set[0] != NULL ? JS_GetPropertyStr(ctx, dom->weak_set[0]->value, "prototype")
                                                      : JS_EXCEPTION;
    if (!JS_IsException(weak_prototype)) {
        dom->weak_set[1] = intrinsic(dom, ctx, weak_prototype, "add", false);
        dom->weak_set[2] = intrinsic(dom, ctx, weak_prototype, "delete", false);
    }
    JS_FreeValue(ctx, weak_prototype);
    /* Muting is all of it or no binding: a part missing would tell a page
     * what another site's script failed with. */
    return dom->filename_getter != NULL && dom->weak_set[1] != NULL && dom->weak_set[2] != NULL ? 0 : -1;
}

int d_report_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->report_fire = d_retain(dom, ctx, JS_NewCFunctionData(ctx, fire, 1, 0, 1, &dom->anchor->value));
    dom->error_constructor = dom->report_fire != NULL ? d_retain(dom, ctx, JS_GetPropertyStr(ctx, global, "Error"))
                                                      : NULL;
    if (dom->error_constructor == NULL || muting_install(dom, ctx, global) < 0) return -1;
    /* onerror is GlobalEventHandlers', which event.c installs with the
     * rest of them (HTML § 8.1.8.2): an element's is the plain one-argument
     * handler for an error event dispatched at it, and a body's or
     * frameset's is window's, the five-argument one (event.c,
     * window_reflecting). The two rejection handlers are
     * WindowEventHandlers', which event.c installs too. A worker's global
     * has none of those runs: its onerror and the two rejection handlers
     * are WorkerGlobalScope's, installed here. */
    return d_error_events_install(dom, ctx, global) < 0 ||
        (d_is_worker(dom) && (d_event_handler(dom, ctx, global, D_EVENT_ERROR) < 0 ||
                              d_event_handler(dom, ctx, global, D_EVENT_UNHANDLEDREJECTION) < 0 ||
                              d_event_handler(dom, ctx, global, D_EVENT_REJECTIONHANDLED) < 0)) ||
        d_method(dom, ctx, global, "reportError", report_error, 1, 0) < 0 ? -1 : 0;
}
