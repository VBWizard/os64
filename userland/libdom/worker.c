#include "internal.h"
#include "os64/fmt.h"

/* DEDICATED WORKERS in libdom (dom/workers.h): the worker's global, the
 * Worker interface a page makes one with, and the host's doors between
 * the two.
 *
 * A DEDICATED WORKER'S GLOBAL (WORKERS.md § The worker's own members; its
 * § W1, as built, is the record). The global inherits
 * DedicatedWorkerGlobalScope.prototype, which inherits
 * WorkerGlobalScope.prototype, which inherits EventTarget.prototype, so
 * `self instanceof DedicatedWorkerGlobalScope`. Each member is where
 * Chrome puts it (the kit's capture): WorkerGlobalScope's `self`,
 * `location` and `navigator` on that prototype, read-only;
 * DedicatedWorkerGlobalScope's `name`, `postMessage` and `close()` the
 * global's own, and `name` [Replaceable], so assigning it gives the global
 * a data property of that name. The rest of WorkerGlobalScope's members,
 * WindowOrWorkerGlobalScope's among them, are installed on the global by
 * the rows a window shares, and moved to its prototype after every row
 * (d_worker_scope_settle). WorkerLocation reads the worker's URL as
 * a URL's components are read (url.c's d_url_component); WorkerNavigator answers
 * as the window's Navigator does (classic.c), and the Chrome agent gives
 * the global what Chrome's worker has (chrome.c's put_in_place). A row of workers alone,
 * installed before the targets row, which gives the scopes' interfaces
 * EventTarget for their parent as it gives every other interface whose
 * prototype inherits EventTarget's. */

static JSClassID location_slot, worker_slot;

enum { W_SELF, W_LOCATION, W_NAVIGATOR, W_NAME, W_CLOSE, W_POST, W_IMPORT, W_PART };

static JSValue post(os64_dom_t *dom, JSContext *ctx, os64_dom_link_t link, int argc, JSValueConst *argv);
static JSValue import_scripts(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv);

/* The global, as a member of the global answers for it: called on it, or
 * as a bare call, with no receiver, as WebIDL's [Global] allows. */
static bool scope_receiver(os64_dom_t *dom, JSContext *ctx, JSValueConst self)
{
    if (JS_IsUndefined(self) || JS_IsNull(self) || d_same_object(self, dom->window)) return true;
    d_throw_receiver(ctx, "Expected a WorkerGlobalScope");
    return false;
}

static JSValue scope_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL || !scope_receiver(dom, ctx, self)) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    switch (magic & ~D_SET) {
    case W_SELF: return d_binding_global(dom, ctx);
    case W_LOCATION: return JS_DupValue(ctx, dom->worker_location->value);
    case W_NAVIGATOR: return JS_DupValue(ctx, dom->navigator->value);
    case W_NAME: {
        if (!set) return JS_NewStringLen(ctx, dom->worker_name != NULL ? dom->worker_name : "", dom->worker_name_length);
        JSValue global = d_binding_global(dom, ctx);
        if (JS_IsException(global)) return global;
        int defined = JS_DefinePropertyValueStr(ctx, global, "name", JS_DupValue(ctx, argc > 0 ? argv[0] : JS_UNDEFINED),
                                                JS_PROP_C_W_E);
        JS_FreeValue(ctx, global);
        return defined < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    /* HTML's close(): the worker's closing flag. The task running goes on
     * to its end, its posts and microtasks with it, as Chrome's does; the
     * host reads the flag between tasks (os64_dom_worker_closed) and
     * starts none after it. */
    case W_CLOSE:
        dom->worker_closing = true;
        return JS_UNDEFINED;
    case W_POST: return post(dom, ctx, dom->worker_link, argc, argv);
    case W_IMPORT: return import_scripts(dom, ctx, argc, argv);
    default: return JS_UNDEFINED;
    }
}

/* WorkerLocation's members: the worker's URL, as its components read. */
static JSValue location_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (!d_same_object(self, dom->worker_location)) return d_throw_receiver(ctx, "Expected a WorkerLocation");
    const char *href = dom->url != NULL ? dom->url : "about:blank";
    return d_url_component(ctx, href, os64_strlen(href), magic - W_PART);
}

/* An interface named `name` over `prototype`, whose parent is `parent`
 * when it is an object, defined on the global. */
static int scope_interface(JSContext *ctx, JSValueConst global, const char *name, JSValueConst prototype,
                           JSValueConst parent, JSValue *out)
{
    JSValue f = d_interface_new(ctx, name, 0, NULL, prototype, parent);
    if (JS_IsException(f)) return -1;
    if (out != NULL) *out = JS_DupValue(ctx, f);
    if (JS_DefinePropertyValueStr(ctx, global, name, f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        if (out != NULL) {
            JS_FreeValue(ctx, *out);
            *out = JS_UNDEFINED;
        }
        return -1;
    }
    return 0;
}

static int location_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef location_class = {.class_name = "WorkerLocation"};
    JSClassID id = os64_js_class_id(&location_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &location_class) < 0) return -1;
    DValue *prototype = d_retain(dom, ctx, JS_NewObject(ctx));
    if (prototype == NULL) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, prototype->value));
    static const struct { const char *name; int part; } kParts[] = {
        {"href", D_URL_HREF}, {"origin", D_URL_ORIGIN}, {"protocol", D_URL_PROTOCOL}, {"host", D_URL_HOST},
        {"hostname", D_URL_HOSTNAME}, {"port", D_URL_PORT}, {"pathname", D_URL_PATHNAME},
        {"search", D_URL_SEARCH}, {"hash", D_URL_HASH},
    };
    for (size_t i = 0; i < sizeof(kParts) / sizeof(kParts[0]); i++)
        if (d_accessor(dom, ctx, prototype->value, kParts[i].name, location_member, W_PART + kParts[i].part, false) < 0)
            return -1;
    /* The stringifier: href. */
    if (d_method(dom, ctx, prototype->value, "toString", location_member, 0, W_PART + D_URL_HREF) < 0 ||
        scope_interface(ctx, global, "WorkerLocation", prototype->value, JS_UNDEFINED, NULL) < 0)
        return -1;
    dom->worker_location = d_retain(dom, ctx, JS_NewObjectClass(ctx, (int)id));
    return dom->worker_location != NULL ? 0 : -1;
}

static int navigator_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    DValue *prototype = d_retain(dom, ctx, JS_NewObject(ctx));
    if (prototype == NULL || d_worker_navigator_install(dom, ctx, prototype->value) < 0 ||
        d_languages_install(dom, ctx) < 0 ||
        scope_interface(ctx, global, "WorkerNavigator", prototype->value, JS_UNDEFINED, NULL) < 0)
        return -1;
    dom->navigator = d_retain(dom, ctx, JS_NewObjectProto(ctx, prototype->value));
    return dom->navigator != NULL ? 0 : -1;
}

int d_worker_scope_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    DValue *scope = d_retain(dom, ctx, JS_NewObjectProto(ctx, dom->event_target_prototype->value));
    if (scope == NULL) return -1;
    static const struct { const char *name; int magic; } kScope[] = {
        {"self", W_SELF}, {"location", W_LOCATION}, {"navigator", W_NAVIGATOR},
    };
    for (size_t i = 0; i < sizeof(kScope) / sizeof(kScope[0]); i++)
        if (d_accessor(dom, ctx, scope->value, kScope[i].name, scope_member, kScope[i].magic, false) < 0) return -1;
    dom->worker_scope = scope;
    DValue *dedicated = d_retain(dom, ctx, JS_NewObjectProto(ctx, scope->value));
    if (dedicated == NULL) return -1;
    JSValue scope_function = JS_UNDEFINED;
    int result = scope_interface(ctx, global, "WorkerGlobalScope", scope->value, JS_UNDEFINED, &scope_function);
    if (result == 0)
        result = scope_interface(ctx, global, "DedicatedWorkerGlobalScope", dedicated->value, scope_function, NULL);
    JS_FreeValue(ctx, scope_function);
    if (result < 0 || JS_SetPrototype(ctx, global, dedicated->value) < 0 ||
        d_accessor(dom, ctx, global, "name", scope_member, W_NAME, true) < 0 ||
        d_method(dom, ctx, global, "postMessage", scope_member, 1, W_POST) < 0 ||
        d_method(dom, ctx, global, "close", scope_member, 0, W_CLOSE) < 0 ||
        /* WorkerGlobalScope's, moved to its prototype with the rest
         * (d_worker_scope_settle). */
        d_method(dom, ctx, global, "importScripts", scope_member, 0, W_IMPORT) < 0)
        return -1;
    return location_install(dom, ctx, global) < 0 || navigator_install(dom, ctx, global) < 0 ||
           d_chrome_worker_install(dom, ctx, global) < 0 ? -1 : 0;
}

/* WHERE WorkerGlobalScope's MEMBERS LIVE: on its prototype. WebIDL puts
 * a [Global] interface's own members on the global and an inherited
 * interface's on that interface's prototype, and WorkerGlobalScope is
 * DedicatedWorkerGlobalScope's parent; Chrome's worker has them there, in
 * this order (the kit's capture), `constructor` after them. A window's
 * global has the same members as its own, so the rows the two share
 * install them on the global; each one the global has is moved here, and
 * each the prototype has already (`self`, `location`, `navigator`) is
 * moved to its place in the order. A name neither has is passed over:
 * no row installed it for this binding. */
int d_worker_scope_settle(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (dom->worker_scope == NULL) return 0;
    static const char *const kOrder[] = {
        "self", "location", "onerror", "onlanguagechange", "navigator", "onrejectionhandled",
        "onunhandledrejection", "origin", "isSecureContext", "crossOriginIsolated", "performance", "trustedTypes",
        "crypto", "atob", "btoa", "clearInterval", "clearTimeout", "fetch", "importScripts", "queueMicrotask",
        "reportError", "setInterval", "setTimeout", "structuredClone", "constructor",
    };
    JSValueConst scope = dom->worker_scope->value;
    for (size_t i = 0; i < sizeof(kOrder) / sizeof(kOrder[0]); i++) {
        JSAtom atom = JS_NewAtom(ctx, kOrder[i]);
        if (atom == JS_ATOM_NULL) return -1;
        JSValueConst from = global;
        JSPropertyDescriptor d;
        int found = JS_GetOwnProperty(ctx, &d, global, atom);
        if (found == 0) {
            from = scope;
            found = JS_GetOwnProperty(ctx, &d, scope, atom);
        }
        int moved = found;
        if (found > 0) {
            int flags = (d.flags & (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE | JS_PROP_ENUMERABLE | JS_PROP_GETSET)) |
                        JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE;
            flags |= d.flags & JS_PROP_GETSET ? JS_PROP_HAS_GET | JS_PROP_HAS_SET
                                              : JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE;
            moved = JS_DeleteProperty(ctx, from, atom, 0) > 0 &&
                    JS_DefineProperty(ctx, scope, atom, d.value, d.getter, d.setter, flags) > 0 ? 1 : -1;
            JS_FreeValue(ctx, d.value);
            JS_FreeValue(ctx, d.getter);
            JS_FreeValue(ctx, d.setter);
        }
        JS_FreeAtom(ctx, atom);
        if (moved < 0) return -1;
    }
    return 0;
}

void d_worker_free(os64_dom_t *dom)
{
    d_free(dom, dom->worker_name);
    dom->worker_name = NULL;
    dom->worker_name_length = 0;
}

bool os64_dom_worker_closed(const os64_dom_t *dom)
{
    return dom != NULL && d_is_worker(dom) && dom->worker_closing;
}

/* ── A message to the other side ────────────────────────────────────── */

/* postMessage(message, transfer) and postMessage(message, {transfer}),
 * from a Worker object or a worker's global: written, then posted as
 * `link`'s POST by d_worker_post, each port in the transfer list crossing
 * on a lane of the link (lanes.inc, A PORT CROSSES A LINK); the transfer
 * list is detached only once the host has taken the pack, so a refusal
 * leaves it as it was. A link that is gone (no worker started,
 * terminated, ended) takes nothing and nothing is thrown, as a post to a
 * terminated worker throws nothing (the kit's workers/capture15). */
static JSValue post(os64_dom_t *dom, JSContext *ctx, os64_dom_link_t link, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "postMessage needs a message");
    JSValue *transfer = NULL;
    size_t count = 0;
    int result = d_post_transfer(dom, ctx, argc, argv, &transfer, &count) < 0 ? -1 : 1;
    DClone *clone = result > 0 ? d_clone_write(dom, ctx, argv[0], transfer, count) : NULL;
    if (result > 0 && clone == NULL) result = -1;
    if (result > 0 && link != OS64_DOM_NO_LINK) result = d_worker_post(dom, ctx, link, clone, transfer, count);
    d_clone_free(dom->engine, clone);
    d_sequence_free(ctx, transfer, count);
    return result < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* ── importScripts ──────────────────────────────────────────────────── */

/* importScripts(...urls) (HTML's "import scripts into worker global
 * scope"), as Chrome runs it (the kit's workers/capture11): every URL
 * parsed against the worker's base before any is fetched, one that does
 * not parse a SyntaxError; then each in order, fetched by the host
 * (os64_dom_workers_t's import) and run in the global inside the task that
 * called, so a script's own exception reaches the caller and stops the
 * rest. A script the host could not have is a NetworkError, and so is any
 * exception of a script off the worker's origin, whose errors are muted.
 * A same-origin script that does not compile throws the compile's error with
 * Chrome's words before its own. */

#define IMPORT_FAILED "Failed to execute 'importScripts' on 'WorkerGlobalScope': "

/* A DOMException `name` whose message is Chrome's: IMPORT_FAILED, `what`,
 * the address in quotes, `after`. */
static JSValue import_refused(os64_dom_t *dom, JSContext *ctx, const char *name, const char *what, const char *address,
                              const char *after)
{
    size_t n = sizeof(IMPORT_FAILED) + os64_strlen(what) + os64_strlen(address) + os64_strlen(after) + 2;
    char *message = d_alloc(dom, n);
    if (message == NULL) return JS_ThrowOutOfMemory(ctx);
    os64_snprintf(message, n, IMPORT_FAILED "%s'%s'%s", what, address, after);
    JSValue thrown = d_dom_exception(dom, ctx, name, message);
    d_free(dom, message);
    return thrown;
}

/* A compile error's message given Chrome's words before it; left as it
 * was when it has none, or on no memory. */
static void import_compile_words(os64_dom_t *dom, JSContext *ctx, JSValueConst error)
{
    if (!JS_IsObject(error)) return;
    JSValue message = JS_GetPropertyStr(ctx, error, "message");
    size_t length = 0;
    const char *text = JS_IsString(message) ? JS_ToCStringLen(ctx, &length, message) : NULL;
    JS_FreeValue(ctx, message);
    char *words = text != NULL ? d_alloc(dom, sizeof(IMPORT_FAILED) + length) : NULL;
    if (words != NULL) {
        os64_memcpy(words, IMPORT_FAILED, sizeof(IMPORT_FAILED) - 1);
        os64_memcpy(words + sizeof(IMPORT_FAILED) - 1, text, length);
        JSValue value = JS_NewStringLen(ctx, words, sizeof(IMPORT_FAILED) - 1 + length);
        if (JS_IsException(value) || JS_SetPropertyStr(ctx, error, "message", value) < 0)
            JS_FreeValue(ctx, JS_GetException(ctx));
        d_free(dom, words);
    }
    if (text != NULL) JS_FreeCString(ctx, text);
    else if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
}

/* `script` run in the global: compiled under a name of the binding's for
 * its own address (report.c's THE SCRIPTS' NAMES, so what it throws later
 * from a callback is muted as its response says), the running script while
 * it runs, then run. An exception no script may catch (the task out of its
 * budget) goes on as it is; any other that leaves it is held as its own
 * (d_script_import_escaped), which an error event names it by. */
static JSValue import_run(os64_dom_t *dom, JSContext *ctx, const char *asked, const os64_dom_import_t *script)
{
    char name[32];
    uint32_t named = d_script_import(dom, script->url != NULL ? script->url : asked, script->muted, name,
                                     sizeof(name));
    uint32_t running = dom->running_script;
    dom->running_script = named;
    JSValue code = JS_Eval(ctx, script->source, script->length, name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    bool compiled = !JS_IsException(code);
    JSValue ran = compiled ? JS_EvalFunction(ctx, code) : JS_EXCEPTION;
    dom->running_script = running;
    if (!JS_IsException(ran)) {
        JS_FreeValue(ctx, ran);
        return JS_UNDEFINED;
    }
    if (!d_exception_catchable(ctx)) return JS_EXCEPTION;
    JSValue error = JS_GetException(ctx);
    if (script->muted) {
        JS_FreeValue(ctx, error);
        return import_refused(dom, ctx, "NetworkError", "The script at ", asked, " failed to load.");
    }
    if (!compiled) import_compile_words(dom, ctx, error);
    d_script_import_escaped(dom, ctx, error, named);
    return JS_Throw(ctx, error);
}

/* The script at `url` had from the host, run, and given back. A retired
 * worker's import loads nothing, and fails as a load does. */
static JSValue import_one(os64_dom_t *dom, JSContext *ctx, const char *url)
{
    d_owner_t owner = d_owner_borrow(dom, ctx);
    if (owner.is == D_OWNER_INERT)
        return import_refused(dom, ctx, "NetworkError", "The script at ", url, " failed to load.");
    if (owner.is != D_OWNER_LIVE) return JS_EXCEPTION;
    os64_dom_workers_t host = dom->workers;
    os64_dom_import_t script = {0};
    bool got = host.import != NULL && host.import(host.opaque, url, d_task_stop, dom, &script);
    d_provider_leave(dom);
    if (!got) return import_refused(dom, ctx, "NetworkError", "The script at ", url, " failed to load.");
    /* Run outside the loan: the script may import too, and the host keeps
     * the source until it is given back. */
    owner = d_owner_live(dom, ctx);
    JSValue result = owner.is == D_OWNER_LIVE  ? import_run(dom, ctx, url, &script)
                     : owner.is == D_OWNER_INERT ? import_refused(dom, ctx, "NetworkError", "The script at ", url,
                                                                  " failed to load.")
                                                 : JS_EXCEPTION;
    d_provider_hold(dom);
    if (host.import_release != NULL) host.import_release(host.opaque, &script);
    d_provider_leave(dom);
    return result;
}

static JSValue import_scripts(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv)
{
    if (argc <= 0) return JS_UNDEFINED;
    struct { JSValue given; char *url; bool trusted; } *each = d_alloc(dom, (size_t)argc * sizeof(*each));
    if (each == NULL) return JS_ThrowOutOfMemory(ctx);
    for (int i = 0; i < argc; i++) {
        each[i].given = JS_UNDEFINED;
        each[i].url = NULL;
    }
    JSValue result = JS_UNDEFINED;
    /* Each a Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 26): all of
     * them converted, then all judged, before an address is parsed. */
    for (int i = 0; i < argc && !JS_IsException(result); i++) {
        each[i].given = d_trusted_input(ctx, argv[i], D_TRUSTED_SCRIPT_URL, NULL, &each[i].trusted);
        if (JS_IsException(each[i].given)) result = JS_EXCEPTION;
    }
    for (int i = 0; i < argc && !JS_IsException(result); i++) {
        if (each[i].trusted) continue;
        each[i].given = d_trusted_check(dom, ctx, each[i].given, D_TRUSTED_SCRIPT_URL,
                                        D_SINK_OF("WorkerGlobalScope", "importScripts", D_SINK_CALL, D_EMPTY_NONE));
        if (JS_IsException(each[i].given)) result = JS_EXCEPTION;
    }
    for (int i = 0; i < argc && !JS_IsException(result); i++) {
        int parsed = d_url_parse(dom, ctx, each[i].given, &each[i].url);
        if (parsed < 0) {
            result = JS_EXCEPTION;
        } else if (parsed == 0) {
            const char *text = JS_ToCString(ctx, each[i].given);
            result = text == NULL ? JS_EXCEPTION
                                  : import_refused(dom, ctx, "SyntaxError", "The URL ", text, " is invalid.");
            JS_FreeCString(ctx, text);
        }
    }
    for (int i = 0; i < argc && !JS_IsException(result); i++) result = import_one(dom, ctx, each[i].url);
    for (int i = 0; i < argc; i++) {
        JS_FreeValue(ctx, each[i].given);
        d_free(dom, each[i].url);
    }
    d_free(dom, each);
    return result;
}

/* ── The Worker interface ───────────────────────────────────────────── */

/* A Worker object: a collectable plain event target, held by its binding
 * from the worker's start until the host hands it the end
 * (os64_dom_worker_ended) or the binding is drained, so a page that
 * drops every reference to a Worker still hears its messages, as
 * Chrome's does: `hold` is the object itself, which nothing traces, so
 * the collector counts it as held from outside. */
typedef struct DWorkerObject {
    DValue target;                 /* first: the collectable plain target's record */
    struct DWorkerObject *next;    /* the binding's live list (workers_live) */
    os64_dom_link_t link;          /* OS64_DOM_NO_LINK while unlisted */
    JSValue hold;
    bool terminated;
} DWorkerObject;

static DWorkerObject *worker_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&worker_slot));
}

static void worker_finalizer(JSRuntime *rt, JSValue value)
{
    DWorkerObject *o = worker_of(value);
    if (o == NULL) return;
    d_event_target_finalize(rt, &o->target);
    js_free_rt(rt, o);
}

static void worker_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DWorkerObject *o = worker_of(value);
    if (o != NULL) d_event_target_mark(rt, &o->target, mark);
}

/* Whether a listener or a handler waits for `type` at the object. */
static bool worker_listens(const DWorkerObject *o, const char *type)
{
    for (const DListener *l = o->target.listeners; l != NULL; l = l->next)
        if (!l->removed && os64_streq(l->type, type) &&
            (l->handler == D_LISTENER || l->handler == D_SLOT_FUNCTION || l->handler == D_SLOT_UNCOMPILED))
            return true;
    return false;
}

static DWorkerObject *worker_find(const os64_dom_t *dom, os64_dom_link_t link)
{
    for (DWorkerObject *o = dom->workers_live; o != NULL && link != OS64_DOM_NO_LINK; o = o->next)
        if (o->link == link) return o;
    return NULL;
}

/* `o` off the live list; its hold, for the caller to let go of once it
 * has done with the object. */
static JSValue worker_unlist(os64_dom_t *dom, DWorkerObject *o)
{
    for (DWorkerObject **at = &dom->workers_live; *at != NULL; at = &(*at)->next)
        if (*at == o) {
            *at = o->next;
            break;
        }
    JSValue hold = o->hold;
    o->next = NULL;
    o->link = OS64_DOM_NO_LINK;
    o->hold = JS_UNDEFINED;
    return hold;
}

/* A document that departs ends its workers, as HTML's do once their owner
 * is no longer fully active: the host told (owner_gone, which calls
 * nothing of ours, so it needs no loan) before the object is let go, and
 * never asked of this binding for them again. The lanes of each worker's
 * link end here, as terminate() ends them, those whose far port is
 * another document's of the runtime too (a port of the top document's
 * posted through a frame's Worker), which that document's own departure
 * would not reach. */
void d_workers_drain(os64_dom_t *dom)
{
    while (dom->workers_live != NULL) {
        DWorkerObject *o = dom->workers_live;
        if (dom->workers.owner_gone != NULL) dom->workers.owner_gone(dom->workers.opaque, o->link);
        d_lanes_link_end(dom, o->link);
        JS_FreeValueRT(dom->engine, worker_unlist(dom, o));
    }
}

/* The plain `error` of a worker whose script could not be fetched or run. */
static JSValue failure_make(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    (void)arg;
    return d_event_new(dom, ctx, "error", false, true, true);
}

/* A worker the host could not start: its object hears that `error` from
 * a task of its own, as `new Worker` returns before any fetch ends, unless
 * terminate() came first (Chrome, workers/capture10). */
static void start_failed(os64_dom_t *dom, JSValueConst held, uint32_t token, os64_js_outcome_t *outcome)
{
    (void)token;
    DWorkerObject *o = worker_of(held);
    if (o != NULL && !o->terminated && worker_listens(o, "error"))
        (void)d_host_dispatch(dom, NULL, &o->target, "error", failure_make, NULL, NULL, outcome);
}

/* An enumeration's value: `kValues[i]`'s index, -1 with WebIDL's TypeError
 * thrown for any other text, -2 with the conversion's exception pending. */
static int enum_value(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const char *const *values, size_t count,
                      const char *type)
{
    DString text = {0};
    if (!d_string_text(dom, ctx, value, &text, false)) return -2;
    int found = -1;
    for (size_t i = 0; i < count && found < 0; i++)
        if (os64_strlen(values[i]) == text.length && os64_memcmp(values[i], text.data, text.length) == 0) found = (int)i;
    d_string_free(dom, &text);
    if (found < 0) JS_ThrowTypeError(ctx, "Not a valid %s", type);
    return found;
}

/* WorkerOptions, its members read in WebIDL's order (by name):
 * credentials, name, type. False with an exception pending. */
static bool worker_options_read(os64_dom_t *dom, JSContext *ctx, JSValueConst options, DString *name,
                                os64_dom_credentials_t *credentials, bool *module)
{
    static const char *const kCredentials[] = {"same-origin", "omit", "include"};
    static const char *const kTypes[] = {"classic", "module"};
    JSValue value = d_dictionary_get(ctx, options, "credentials");
    int index = JS_IsException(value) ? -2 : JS_IsUndefined(value) ? 0
              : enum_value(dom, ctx, value, kCredentials, 3, "RequestCredentials");
    JS_FreeValue(ctx, value);
    if (index < 0) return false;
    *credentials = index == 1 ? OS64_DOM_CREDENTIALS_OMIT
                 : index == 2 ? OS64_DOM_CREDENTIALS_INCLUDE : OS64_DOM_CREDENTIALS_SAME_ORIGIN;
    value = d_dictionary_get(ctx, options, "name");
    bool named = !JS_IsException(value) && (JS_IsUndefined(value) || d_string_text(dom, ctx, value, name, false));
    JS_FreeValue(ctx, value);
    if (!named) return false;
    value = d_dictionary_get(ctx, options, "type");
    index = JS_IsException(value) ? -2 : JS_IsUndefined(value) ? 0 : enum_value(dom, ctx, value, kTypes, 2, "WorkerType");
    JS_FreeValue(ctx, value);
    *module = index == 1;
    return index >= 0;
}

/* A dedicated worker's script is the owner's origin's, or a data: URL
 * (whose worker has an opaque origin of its own). A blob: URL's origin is
 * the one inside it, so the page's own blob: URLs pass. */
static bool script_allowed(const os64_dom_t *dom, const char *address)
{
    if (os64_memcmp(address, "data:", 5) == 0) return true;
    char text[WAY_ORIGIN_TEXT_MAX], theirs[WAY_ORIGIN_TEXT_MAX];
    return d_document_origin_text(dom, text, sizeof(text)) && d_origin(address, theirs, sizeof(theirs)) &&
           !os64_streq(text, "null") && os64_streq(text, theirs);
}

/* `name`'s exception thrown: false, for a chain of steps that stops. */
static bool refuse(JSContext *ctx, const char *name, const char *message)
{
    d_error(ctx, name, message);
    return false;
}

/* new Worker(scriptURL, options): HTML's constructor steps, its errors
 * thrown before anything starts. A worker's own `new Worker` throws
 * NotSupportedError (a nested worker is not built), as does a module
 * worker. The object is made, then the host asked to start the worker;
 * one it cannot start hears `error`. */
static JSValue worker_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    if (!JS_IsObject(new_target)) return JS_ThrowTypeError(ctx, "Worker's constructor needs 'new'");
    if (argc < 1) return JS_ThrowTypeError(ctx, "Worker needs its script's URL");
    DString url = {0}, name = {0};
    os64_dom_credentials_t credentials = OS64_DOM_CREDENTIALS_SAME_ORIGIN;
    bool module = false;
    /* A Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 25), judged once the
     * options have converted too. */
    static const DTrustedSink kSink = {"Worker constructor", "Worker", NULL, D_SINK_CONSTRUCT, D_EMPTY_NONE};
    bool trusted;
    JSValue given = d_trusted_input(ctx, argv[0], D_TRUSTED_SCRIPT_URL, NULL, &trusted);
    int dictionary = JS_IsException(given) ? -1 : d_dictionary(ctx, argc, argv, 1);
    bool ok = dictionary >= 0 &&
        (dictionary == 0 || worker_options_read(dom, ctx, argv[1], &name, &credentials, &module));
    if (ok && !trusted) given = d_trusted_check(dom, ctx, given, D_TRUSTED_SCRIPT_URL, &kSink);
    ok = ok && !JS_IsException(given) && d_string_text(dom, ctx, given, &url, true);
    JS_FreeValue(ctx, given);
    char address[OS64_DOM_URL_MAX];
    if (ok && module) ok = refuse(ctx, "NotSupportedError", "A module worker is not supported");
    if (ok && d_is_worker(dom)) ok = refuse(ctx, "NotSupportedError", "A worker cannot start a worker");
    if (ok && !os64_dom_resolve(dom->document, d_fallback_base(dom) != NULL ? d_fallback_base(dom) : "about:blank",
                                url.data != NULL ? url.data : "", address, sizeof(address)))
        ok = refuse(ctx, "SyntaxError", "The worker's script URL is not valid");
    if (ok && !script_allowed(dom, address))
        ok = refuse(ctx, "SecurityError", "A worker's script must be of the page's origin");
    d_string_free(dom, &url);
    JSValue object = JS_EXCEPTION;
    if (ok) {
        JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
        JSClassID id = os64_js_class_id(&worker_slot);
        object = JS_IsException(prototype) ? JS_EXCEPTION
               : JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id) : JS_NewObjectClass(ctx, (int)id);
        JS_FreeValue(ctx, prototype);
    }
    DWorkerObject *o = JS_IsException(object) ? NULL : js_mallocz(ctx, sizeof(*o));
    if (o == NULL) {
        JS_FreeValue(ctx, object);
        d_string_free(dom, &name);
        return JS_EXCEPTION;
    }
    d_event_target_init(dom, &o->target, object);
    o->hold = JS_UNDEFINED;
    JS_SetOpaque(object, o);
    os64_dom_link_t link = OS64_DOM_NO_LINK;
    if (dom->workers.start != NULL && d_provider_enter(dom)) {
        link = dom->workers.start(dom->workers.opaque, dom, address, name.data != NULL ? name.data : "", name.length,
                                  credentials);
        d_provider_leave(dom);
    }
    d_string_free(dom, &name);
    if (link != OS64_DOM_NO_LINK) {
        o->link = link;
        o->hold = JS_DupValue(ctx, object);
        o->next = dom->workers_live;
        dom->workers_live = o;
    } else if (d_message_task(dom, ctx, "worker", start_failed, object, 0) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

enum { K_POST, K_TERMINATE };

static JSValue worker_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DWorkerObject *o = worker_of(self);
    if (o == NULL) return JS_ThrowTypeError(ctx, "Expected a Worker");
    dom = o->target.dom;
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (magic == K_POST) return post(dom, ctx, o->terminated ? OS64_DOM_NO_LINK : o->link, argc, argv);
    /* terminate(): the object hears nothing more, a start's failure
     * included; a started worker's host is told once, and the object stays
     * held until the end comes back. The ports paired across the link post
     * nowhere from now on: its lanes end here without a word, since the
     * worker is going and nothing there waits for their closes. */
    if (!o->terminated) {
        o->terminated = true;
        if (o->link != OS64_DOM_NO_LINK && dom->workers.terminate != NULL && d_provider_enter(dom)) {
            dom->workers.terminate(dom->workers.opaque, o->link);
            d_provider_leave(dom);
        }
        if (o->link != OS64_DOM_NO_LINK) d_lanes_link_end(dom, o->link);
    }
    return JS_UNDEFINED;
}

int d_worker_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef worker_class = {.class_name = "Worker", .finalizer = worker_finalizer,
                                            .gc_mark = worker_mark};
    JSClassID id = os64_js_class_id(&worker_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &worker_class) < 0) return -1;
    DValue *proto = d_retain(dom, ctx, JS_NewObject(ctx));
    if (proto == NULL) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, proto->value));
    /* Chrome's Worker has no onmessageerror (the kit's capture), though a
     * listener hears the event. */
    if (d_event_target(dom, ctx, proto->value, id, NULL) < 0 ||
        d_event_handler_named(dom, ctx, proto->value, "error") < 0 ||
        d_event_handler_named(dom, ctx, proto->value, "message") < 0 ||
        d_method(dom, ctx, proto->value, "postMessage", worker_member, 1, K_POST) < 0 ||
        d_method(dom, ctx, proto->value, "terminate", worker_member, 0, K_TERMINATE) < 0)
        return -1;
    JSValue interface = d_interface_new(ctx, "Worker", 1, worker_constructor, proto->value, JS_UNDEFINED);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "Worker", interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0
        ? -1 : 0;
}

/* ── The host's doors ───────────────────────────────────────────────── */

void os64_dom_set_workers(os64_dom_t *dom, const os64_dom_workers_t *workers)
{
    if (dom == NULL) return;
    if (workers != NULL) dom->workers = *workers;
    else os64_memset(&dom->workers, 0, sizeof(dom->workers));
}

static JSValue arrival_make(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    return d_arrival_event(dom, ctx, arg, JS_NULL);
}

os64_dom_arrival_t os64_dom_worker_message(os64_dom_t *dom, os64_dom_link_t worker, const uint8_t *pack,
                                           size_t pack_length, os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome)
{
    os64_dom_arrival_refusal_t ignored;
    if (refusal == NULL) refusal = &ignored;
    *refusal = (os64_dom_arrival_refusal_t){.unread = true};
    os64_js_outcome_t spare;
    if (outcome == NULL) outcome = &spare;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || dom->closed || !d_delivery_active(dom)) return OS64_DOM_ARRIVAL_NO_DOCUMENT;
    if ((pack == NULL && pack_length != 0) || worker == OS64_DOM_NO_LINK ||
        d_windows_quiescent(dom, outcome) != OS64_JS_OK) {
        refusal->unread = false;
        return OS64_DOM_ARRIVAL_REFUSED;
    }
    DValue *plain = NULL;
    if (d_is_worker(dom)) {
        /* A worker that called close() runs no task after it. */
        if (worker != dom->worker_link || dom->worker_closing ||
            (!os64_dom_listens(dom, "message") && !os64_dom_listens(dom, "messageerror")))
            return OS64_DOM_ARRIVAL_UNHEARD;
    } else {
        DWorkerObject *o = worker_find(dom, worker);
        if (o == NULL || o->terminated || (!worker_listens(o, "message") && !worker_listens(o, "messageerror")))
            return OS64_DOM_ARRIVAL_UNHEARD;
        plain = &o->target;
    }
    /* Its ports open lanes of the worker's link, whose low bit is the
     * sender's role: 0 the owner, 1 the worker. */
    DLaneSource lanes = {.link = worker, .introducer = d_is_worker(dom) ? 0 : 1, .worker = true};
    DArrival a = {.pack = pack, .pack_length = pack_length, .origin = "", .lanes = &lanes, .refusal = refusal};
    os64_js_status_t status = d_host_dispatch(dom, NULL, plain, "message", arrival_make, &a, NULL, outcome);
    refusal->unread = !a.unpacked;
    if (status != OS64_JS_OK) return OS64_DOM_ARRIVAL_FAILED;
    return a.refused ? OS64_DOM_ARRIVAL_ERROR : OS64_DOM_ARRIVAL_MESSAGE;
}

static JSValue error_make(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const os64_dom_worker_report_t *r = arg;
    return d_error_event_new(dom, ctx, r->message, r->filename, r->line, r->column, JS_NULL);
}

/* Shared opening of the owner's doors: the outcome cleared, the binding a
 * window's, delivering and between tasks. OS64_JS_OK to go on, with
 * *live false when there is no document to tell. */
static os64_js_status_t owner_door(os64_dom_t *dom, os64_js_outcome_t *outcome, bool *live)
{
    *live = false;
    if (outcome == NULL) return OS64_JS_BAD_ARGUMENT;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (dom == NULL || dom->closed || d_is_worker(dom)) return outcome->status = OS64_JS_BAD_ARGUMENT;
    if (!d_delivery_active(dom)) return OS64_JS_OK;
    os64_js_status_t status = d_windows_quiescent(dom, outcome);
    *live = status == OS64_JS_OK;
    return status;
}

os64_js_status_t os64_dom_worker_error(os64_dom_t *dom, os64_dom_link_t worker, const os64_dom_worker_report_t *report,
                                       bool *unhandled, os64_js_outcome_t *outcome)
{
    if (unhandled != NULL) *unhandled = false;
    if (report == NULL || report->message == NULL || report->filename == NULL) {
        if (outcome != NULL) os64_memset(outcome, 0, sizeof(*outcome));
        return outcome != NULL ? (outcome->status = OS64_JS_BAD_ARGUMENT) : OS64_JS_BAD_ARGUMENT;
    }
    bool live;
    os64_js_status_t status = owner_door(dom, outcome, &live);
    DWorkerObject *o = live && dom->error_event_prototype != NULL ? worker_find(dom, worker) : NULL;
    if (status != OS64_JS_OK || o == NULL || o->terminated) return status;
    bool prevented = false;
    if (worker_listens(o, "error"))
        status = d_host_dispatch(dom, NULL, &o->target, "error", error_make, (void *)report, &prevented, outcome);
    /* Not cancelled at the object: reported at the owner's global, as
     * HTML's worker error steps continue. */
    if (status == OS64_JS_OK && !prevented && d_delivery_active(dom) && os64_dom_listens(dom, "error"))
        status = d_host_dispatch(dom, NULL, NULL, "error", error_make, (void *)report, &prevented, outcome);
    if (unhandled != NULL) *unhandled = status == OS64_JS_OK && !prevented;
    return status;
}

os64_js_status_t os64_dom_worker_ended(os64_dom_t *dom, os64_dom_link_t worker, bool failed,
                                       os64_js_outcome_t *outcome)
{
    bool live;
    os64_js_status_t status = owner_door(dom, outcome, &live);
    if (status != OS64_JS_OK) return status;
    /* The link carries nothing more: the ports paired across it post
     * nowhere. */
    d_lanes_link_end(dom, worker);
    DWorkerObject *o = worker_find(dom, worker);
    if (o == NULL) return OS64_JS_OK;
    /* Off the list first, so a listener's post goes nowhere; the hold kept
     * until the event is done with the object. */
    JSValue hold = worker_unlist(dom, o);
    if (live && failed && !o->terminated && worker_listens(o, "error"))
        status = d_host_dispatch(dom, NULL, &o->target, "error", failure_make, NULL, NULL, outcome);
    JS_FreeValueRT(dom->engine, hold);
    return status;
}
