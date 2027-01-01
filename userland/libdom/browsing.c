#include "internal.h"
#include "way/origin.h"

/* THE WINDOW AS A BROWSING CONTEXT (HTML's Window object, and CSSOM View's
 * members of it): P1-W's members of window (WINDOW_DOCUMENT.md § P1-W),
 * rows of the Modern Web table. Each answer below is what HTML gives a
 * top-level window; a window a script opened (os64_dom_window_opened,
 * window_open.inc) answers differently where a row says. Private
 * proxy-bearing contexts instead answer length/top/parent and closed from
 * their retained native context record (closed: discarded, replaced, or a
 * frame whose iframe left its document):
 *
 *   - open() is window_open.inc's d_window_open;
 *   - opener is the opened window's handle for its opener
 *     (d_window_opener), null in a frame, in a window no script opened,
 *     and once disowned; assigning null disowns it, and assigning anything
 *     else makes it window's own data property, as HTML's setter defines
 *     one;
 *   - closed is false, and close() does nothing, except in a window a
 *     script opened, where close() asks the host to close it and closed
 *     then reads true (d_window_close): HTML lets a script close a
 *     top-level window whose session history holds one entry, and this
 *     browser lets no page close the person's window (DIVERGENCES.md);
 *   - moveTo, moveBy, resizeTo and resizeBy do nothing, as CSSOM View
 *     makes them for any window a script did not open, and in a window a
 *     script opened too (yonder takes no feature but the size at the open:
 *     WINDOW_OPEN.md § 9); their arguments are still converted, as WebIDL
 *     converts them before any step;
 *   - frameElement, length, top, parent, origin, isSecureContext and
 *     originAgentCluster are what the window's browsing context answers,
 *     asked of one function (context_answer, below) and none installed as
 *     a constant; for a root: frameElement null (no frame holds it),
 *     length 0, top and parent the window itself, origin its document's
 *     origin serialized (d_document_origin's, which storage keys on),
 *     isSecureContext whether the page is a secure context
 *     (d_secure_context, below), and
 *     originAgentCluster true (each page's runtime is its own, so its
 *     agent cluster is keyed by no more than its origin). top, parent and
 *     length are every page's (d_browsing_classic), the rest this file's
 *     rows';
 *   - crossOriginIsolated is false (yonder sends no COOP or COEP
 *     isolation);
 *   - captureEvents() and releaseEvents() do nothing, as HTML defines them;
 *   - clientInformation is the navigator object again;
 *   - the six BarProps (locationbar, menubar, personalbar, scrollbars,
 *     statusbar, toolbar) are six objects whose `visible` is true, and
 *     false in a window the host says was opened as a popup
 *     (d_window_popup);
 *   - external's AddSearchProvider() and IsSearchProviderInstalled() do
 *     nothing, as HTML's obsolete section defines them;
 *   - ononline, onoffline and onlanguagechange are window's handler slots
 *     (and the body's content attributes for them are window's). Their
 *     events are owed when navigator.onLine or the person's languages
 *     change, and yonder has neither to change, so nothing fires them;
 *     a handler that exists for an event never owed is no promise broken
 *     (WINDOW_DOCUMENT.md § The handler hazard);
 *   - queueMicrotask(callback) queues the callback on the engine's job
 *     queue, the one promise reactions are on, so the two run in the
 *     order they were queued, and whatever drains the queue calls it with
 *     `this` undefined. A callback that throws is a job that throws:
 *     reported as the failure of the task that drained it, never thrown
 *     into the script that queued it, and the jobs after it still run (a
 *     checkpoint carries on past it, and a host drains on past a script
 *     whose jobs threw, as yonder's scripts.c does).
 *
 * [Replaceable] members (clientInformation, origin, length, parent, the
 * BarProps, external) take an assignment as window's own data property;
 * top, [LegacyUnforgeable], has no setter and cannot be redefined. */

static JSClassID bar_slot, external_slot;
static int bar_mark, external_mark;

/* What window answers from its browsing context (context_answer). */
enum { C_FRAME_ELEMENT, C_LENGTH, C_TOP, C_PARENT, C_ORIGIN, C_SECURE, C_AGENT_CLUSTER };

enum {
    B_OPENER, B_CLOSED, B_CLOSE, B_CLIENT_INFORMATION, B_MOVE_TO, B_MOVE_BY, B_RESIZE_TO, B_RESIZE_BY,
    B_CAPTURE_EVENTS, B_RELEASE_EVENTS, B_QUEUE_MICROTASK, B_ISOLATED, B_EXTERNAL, B_SEARCH_PROVIDER,
    B_VISIBLE, B_NAME, B_OPEN,
    /* window's members that ask the browsing context, each B_CONTEXT + its
     * C_ question. */
    B_CONTEXT, B_BAR = B_CONTEXT + C_AGENT_CLUSTER + 1
};

static const char *const kBars[6] = {"locationbar", "menubar", "personalbar", "scrollbars", "statusbar",
                                     "toolbar"};

/* An assignment to a [Replaceable] member or to opener: window's own data
 * property from now on, which shadows the accessor for good. */
static JSValue own_property(os64_dom_t *dom, JSContext *ctx, const char *name, int argc, JSValueConst *argv)
{
    JSValue global = d_binding_global(dom, ctx);
    int done = JS_DefinePropertyValueStr(ctx, global, name, JS_DupValue(ctx, argc > 0 ? argv[0] : JS_UNDEFINED),
                                         JS_PROP_C_W_E);
    JS_FreeValue(ctx, global);
    return done < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

/* The job queueMicrotask queues: its callback, called with no arguments
 * and `this` undefined. What it throws is the job's failure, which the
 * draining checkpoint reports as the callback's script's (argv[1],
 * d_callback_script). */
static JSValue microtask(JSContext *ctx, int argc, JSValueConst *argv)
{
    (void)argc;
    JSValue result = JS_Call(ctx, argv[0], JS_UNDEFINED, 0, NULL);
    os64_dom_t *dom = JS_IsException(result) ? d_binding(ctx) : NULL;
    uint32_t script;
    if (dom != NULL && JS_ToUint32(ctx, &script, argv[1]) == 0) dom->thrown_script = script;
    return result;
}

/* A queued microtask's payload, inside the engine's job entry
 * (JS_EnqueueJobPayload): the job owns the capture, a root of the collector
 * as a job's arguments are, and the engine finalizes it once, whether the
 * job runs or is discarded. */
typedef struct {
    os64_dom_t *activity, *report;
    DScheduledCallback callback;
    uint32_t script;
} ScheduledJob;

static JSValue scheduled_run(JSContext *ctx, void *payload)
{
    ScheduledJob *job = payload;
    JSValue result = d_scheduled_invoke(job->activity, ctx, &job->callback, JS_UNDEFINED, 0, NULL);
    /* The report binding is retained with the cluster. Avoid a checked
     * context lookup here: terminal failure must keep its pending exception. */
    if (JS_IsException(result)) job->report->thrown_script = job->script;
    return result;
}

/* Needs no binding: the record names its runtime. */
static void scheduled_finalize(JSRuntime *rt, void *payload)
{
    ScheduledJob *job = payload;
    if (job->callback.captured.runtime) os64_js_callback_release(rt, &job->callback.captured);
    else JS_FreeValueRT(rt, job->callback.value);
    job->callback = (DScheduledCallback)D_SCHEDULED_CALLBACK_INIT;
}

static const JSJobPayloadClass scheduled_job_class = {scheduled_run, scheduled_finalize};

static JSValue queue_callback(os64_dom_t *dom, JSContext *ctx, JSValueConst function)
{
    DScheduledCallback callback = D_SCHEDULED_CALLBACK_INIT;
    if (!d_scheduled_capture(dom, ctx, function, &callback)) {
        /* A retired window's queueMicrotask called by its own code, whose
         * incumbent no capture holds: taken, and nothing queued, as Chrome
         * 159 takes it (frames-f3 kit chrome_f36_k4.txt, gmicro). What the
         * capture threw is that refusal and goes unseen. */
        if (d_owner_look(dom, ctx).is != D_OWNER_INERT || !d_exception_catchable(ctx)) return JS_EXCEPTION;
        JS_FreeValue(ctx, JS_GetException(ctx));
        d_quiet_act(dom);
        return JS_UNDEFINED;
    }
    /* A retired window's queueMicrotask goes on (below), so its door
     * answer is no quiet act. */
    d_owner_t door = d_owner_look(dom, ctx);
    if (door.is == D_OWNER_THROWN) {
        d_scheduled_clear(dom, &callback);
        return JS_EXCEPTION;
    }
    /* A callback that can never run (d_capture_retired) is not queued, a
     * quiet act. */
    if (d_capture_retired(callback.entry, &callback.captured)) {
        d_quiet_act(dom);
        d_scheduled_clear(dom, &callback);
        return JS_UNDEFINED;
    }
    os64_dom_t *report;
    uint32_t script = d_callback_record(dom, ctx, function, &report);
    if (script == D_SCRIPT_FAILED) goto fail;
    JSContext *owner = JS_GetFunctionRealm(ctx, function);
    if (!owner) {
        if (!d_exception_catchable(ctx)) goto fail;
        JS_FreeValue(ctx, JS_GetException(ctx));
        owner = ctx;
    }
    /* A retired window's microtask is queued as its callback's window's
     * (`report`, the callback's own window): it runs when that window lives
     * and, at the call, when its incumbent does, as Chrome 159 runs it
     * (frames-f3 kit chrome_f36w_mq.txt). Queued as the retired window's,
     * the engine's host-job row and the delivery check would both refuse
     * it. The queue it joins is the same either way: the engine appends a
     * job to the current group whatever its activity, so it keeps its place
     * among the page's own microtasks. */
    os64_dom_t *queued = door.is == D_OWNER_INERT ? report : dom;
    JSContext *activity = os64_js_query_realm_context(&queued->query, queued->realm);
    JSContext *report_context = os64_js_query_realm_context(&report->query, report->realm);
    if (!activity || !report_context) goto fail;
    ScheduledJob job = {queued, report, callback, script};
    /* Enqueueing takes the capture; a refusal leaves it here. */
    if (JS_EnqueueJobPayload(report_context, owner, activity, &scheduled_job_class, &job, sizeof(job)) < 0)
        goto fail;
    return JS_UNDEFINED;
fail:
    d_scheduled_clear(dom, &callback);
    return JS_EXCEPTION;
}

static const char *page_address(const os64_dom_t *dom)
{
    return dom->url != NULL ? dom->url : "about:blank";
}

/* WHAT WINDOW ANSWERS FROM ITS BROWSING CONTEXT (IFRAME.md § What the open
 * slices do now): frameElement, length, top, parent, origin,
 * isSecureContext and originAgentCluster, every one asked here and none
 * installed as a constant, so the frame slice teaches this one function
 * what a frame's context answers instead of reshaping seven members.
 * `context` is the binding whose window is asked. Proxy-bearing contexts
 * count their frames for length (d_frame_count: the document tree's iframes
 * while the cluster has a hook, the child contexts without one), use their
 * native tree for top/parent and their frame element (dom/frames.h) for
 * frameElement, and answer as a closed window (length 0, top and parent
 * null) once their own iframe has left its document (frame_removed);
 * ordinary bindings keep the standalone answers. Ancestor-based secure context calculation remains part of the
 * browser tree integration. */
/* A SECURE CONTEXT: a page whose address is potentially trustworthy
 * (libway's one judgement, way_url_trustworthy, which counts about:blank,
 * what a binding with no address is), or a page read from disk. Secure
 * Contexts would count a file: URL only through its origin, which the URL
 * standard leaves opaque, and so not at all; Chrome and Firefox both count
 * a file page secure, and a page yonder opens from /tests/pages is one, so
 * this does too. Only the secure context changes: libway's trustworthiness,
 * which the mixed-content rules ask, is untouched.
 * A document that INHERITS its origin (an about: address, about:blank or
 * about:srcdoc, bound with a tuple origin: its creator's) is judged by that
 * origin (way_origin_trustworthy), as Secure Contexts judges an
 * environment's origin, and not by its address, which libway counts
 * trustworthy whoever made it: a frame's about:blank under an http page is
 * not secure, and under an https page it is. That is also what keeps the
 * answer the same when a kept window's first document arrives: the window
 * is kept only for a document of the same origin, and the members installed
 * once at install (crypto.subtle, the Chrome agent's secure members) were
 * installed by this answer. An about: document of an opaque origin (a
 * sandboxed srcdoc or about:blank frame's, an about:blank frame's of a data:
 * or file: document) has neither to be judged by, so it takes the answer of
 * the document that holds its frame, said by the host before the binding is
 * made (options.holder); one no frame holds, and one bound with no origin,
 * keep the address's answer. A data:
 * or blob: document is judged by its origin alone, as Secure Contexts
 * judges it: libway counts both schemes trustworthy, but a data: document's
 * origin is opaque, and so is a sandboxed blob: one's, so neither is secure
 * (Chrome 159's), while a blob: document of an https page's origin is.
 * Whether the ancestors are secure too is not asked (DEBTS.md).
 * A WORKER'S ANSWER IS ITS OWNER'S, taken when it was made and kept: HTML
 * makes a worker's global a secure context when its owners are, and its own
 * address is never asked, since a blob: or data: script's cannot say who
 * made it. */
bool d_secure_context(const os64_dom_t *context)
{
    if (d_is_worker(context)) return context->worker_secure;
    const char *url = page_address(context);
    char scheme[OS64_URL_SCHEME_MAX];
    bool known = os64_url_scheme_of(url, scheme, sizeof(scheme));
    if (known && os64_streq(scheme, "file")) return true;
    if (known && os64_streq(scheme, "about") && context->binding_origin) {
        if (!context->binding_origin->opaque) return way_origin_trustworthy(context->binding_origin);
        if (context->options.holder != OS64_DOM_HOLDER_NONE)
            return context->options.holder == OS64_DOM_HOLDER_SECURE;
    }
    if (known && (os64_streq(scheme, "data") || os64_streq(scheme, "blob")))
        return context->binding_origin && !context->binding_origin->opaque &&
               way_origin_trustworthy(context->binding_origin);
    return way_url_trustworthy(url);
}

bool os64_dom_secure_context(const os64_dom_t *dom) { return d_secure_context(dom); }

static JSValue context_answer(os64_dom_t *context, JSContext *ctx, int question)
{
    DBrowsingContext *browsing = context->browsing_context;
    if (browsing && browsing->proxy) {
        bool attached = !browsing->discarded && !browsing->frame_removed && browsing->active == context;
        if (question == C_LENGTH) {
            size_t count = 0;
            if (attached && d_frame_count(browsing, ctx, &count) < 0) return JS_EXCEPTION;
            return JS_NewUint32(ctx, (uint32_t)count);
        }
        if (question == C_TOP || question == C_PARENT) {
            if (!attached) return JS_NULL;
            DBrowsingContext *related = question == C_TOP ? d_browsing_context_top(browsing)
                : browsing->parent ? browsing->parent : browsing;
            return d_window_proxy(ctx, related);
        }
        /* The element holding this window, wrapped in its own (the
         * parent's) realm, when the link passes the read gate and this
         * window's document, which a caller reaching this member is same
         * origin with, is same origin with the holder's. */
        if (question == C_FRAME_ELEMENT) {
            const os64_dom_t *holder = browsing->frame_holder;
            if (!attached || !d_frame_link_live(browsing) || !context->binding_origin ||
                !holder->binding_origin || !way_origin_same(context->binding_origin, holder->binding_origin))
                return JS_NULL;
            return d_wrap(browsing->frame_holder, ctx, browsing->frame_element);
        }
    }
    switch (question) {
    case C_FRAME_ELEMENT: return JS_NULL;
    case C_LENGTH: return JS_NewInt32(ctx, 0);
    case C_TOP: case C_PARENT: return d_binding_global(context, ctx);
    case C_ORIGIN: {
        char origin[WAY_ORIGIN_TEXT_MAX];
        return JS_NewString(ctx, d_document_origin_text(context, origin, sizeof(origin)) ? origin : "null");
    }
    case C_SECURE: return JS_NewBool(ctx, d_secure_context(context));
    case C_AGENT_CLUSTER: return JS_TRUE;
    default: return JS_ThrowTypeError(ctx, "Unknown browsing-context member");
    }
}

bool d_window_gone(const os64_dom_t *dom)
{
    const DBrowsingContext *context = dom->browsing_context;
    return dom->closing || (context && context->proxy &&
        (context->discarded || context->frame_removed || context->active != dom));
}

static JSValue browsing_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    /* The members answered from the browsing context answer for the window
     * it shows now (d_context_window), each held with its own cross-origin
     * word (core.c d_window_member_magic): the getters of closed, opener,
     * length, top and parent and the close method are offered across
     * origins, name, frameElement and the opener's setter are not. A
     * [Replaceable] member's set stays the window's own property. */
    bool context_member = magic == B_NAME || magic == B_CLOSED || magic == B_CLOSE || magic == B_OPENER ||
        (!set && (magic == B_CONTEXT + C_LENGTH || magic == B_CONTEXT + C_TOP ||
                  magic == B_CONTEXT + C_PARENT || magic == B_CONTEXT + C_FRAME_ELEMENT));
    if (context_member) {
        bool cross = magic == B_CLOSED || magic == B_CLOSE || (magic == B_OPENER && !set) ||
            (magic >= B_CONTEXT && magic != B_CONTEXT + C_FRAME_ELEMENT);
        dom = d_context_window(dom, ctx, cross);
        if (dom == NULL) return JS_EXCEPTION;
    }
    switch (magic) {
    case B_NAME: {
        /* The window's name, from whichever store the binding uses
         * (browsing_context.inc § THE WINDOW'S NAME); a binding that holds
         * none reads "" and its sets change nothing. A window navigated away
         * from answers for the window its context shows now, above, as
         * Chrome 159 does (frames-f3 kit chrome_f36_wname.txt and
         * chrome_f36x.txt); one whose context is discarded, its frame
         * removed, reads "" and its sets convert and change nothing, as
         * Chrome answers a removed frame's code (chrome_f36_wname.txt,
         * `read own` and `write own`). */
        DBrowsingContext *context = dom->browsing_context;
        bool gone = context && context->discarded;
        os64_dom_t *shown = context && !gone ? context->active : dom;
        if (!set) {
            size_t length;
            const char *name = gone ? NULL : os64_dom_window_name(shown, &length);
            return name ? JS_NewStringLen(ctx, name, length) : JS_NewString(ctx, "");
        }
        uint64_t generation = context ? context->generation : 0;
        /* WebIDL conversion follows receiver/security validation, even when
         * no context is associated. Reentry cannot authorize a stale commit. */
        size_t length;
        const char *name = JS_ToCStringLen(ctx, &length, argc ? argv[0] : JS_UNDEFINED);
        if (!name) return JS_EXCEPTION;
        JSValue result = JS_UNDEFINED;
        os64_js_status_t status = OS64_JS_OK;
        if (!d_member_access(dom, ctx, false))
            result = JS_EXCEPTION;
        else if (gone) {}
        else if (context)
            status = d_browsing_context_rename(context, generation, shown, name, length);
        else if (!dom->cluster)
            status = d_frameless_name_store(dom, name, length);
        if (status == OS64_JS_ADMISSION_REFUSED)
            result = d_error(ctx, "QuotaExceededError", "Window name does not fit in the page's memory");
        else if (status != OS64_JS_OK)
            result = d_error(ctx, "InvalidStateError", "Window name target changed during conversion");
        JS_FreeCString(ctx, name);
        return result;
    }
    case B_OPENER:
        /* The opener's handle while the link to it is live; `opener = null`
         * lets the opener go for good, and any other value shadows it. */
        if (!set) return d_window_opener(dom, ctx);
        if (argc > 0 && JS_IsNull(argv[0])) {
            d_window_disown(dom);
            return JS_UNDEFINED;
        }
        return own_property(dom, ctx, "opener", argc, argv);
    case B_CLOSED:
        return JS_NewBool(ctx, d_window_gone(dom));
    case B_CLOSE:
        d_window_close(dom);
        return JS_UNDEFINED;
    case B_CAPTURE_EVENTS: case B_RELEASE_EVENTS: return JS_UNDEFINED;
    case B_OPEN: return d_window_open(dom, ctx, argc, argv);
    case B_CLIENT_INFORMATION:
        return set ? own_property(dom, ctx, "clientInformation", argc, argv) : JS_DupValue(ctx, dom->navigator->value);
    case B_MOVE_TO: case B_MOVE_BY: case B_RESIZE_TO: case B_RESIZE_BY: {
        if (argc < 2) return JS_ThrowTypeError(ctx, "This needs two numbers");
        int32_t x, y;
        if (JS_ToInt32(ctx, &x, argv[0]) < 0 || JS_ToInt32(ctx, &y, argv[1]) < 0) return JS_EXCEPTION;
        return JS_UNDEFINED;
    }
    case B_QUEUE_MICROTASK: {
        if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
            return JS_ThrowTypeError(ctx, "queueMicrotask needs a function");
        if (d_settings(dom, scheduled)) return queue_callback(dom, ctx, argv[0]);
        /* A cluster made without scheduled callback settings (a host that
         * did not ask os64_dom_cluster_create_with_scheduled_settings for
         * them) captures none to queue the callback as its own window's,
         * so a retired window answers its row and queues nothing. */
        d_owner_t door = d_owner_live(dom, ctx);
        if (door.is != D_OWNER_LIVE) return d_owner_refusal(ctx, door, D_INERT_WINDOW_QUEUEMICROTASK);
        os64_dom_t *report_owner;
        uint32_t script = d_callback_record(dom, ctx, argv[0], &report_owner);
        if (script == D_SCRIPT_FAILED) return JS_EXCEPTION;
        JSContext *owner = JS_GetFunctionRealm(ctx, argv[0]);
        if (!owner) {
            /* Enqueueing a revoked proxy keeps the ordinary callback error
             * for execution. Discovery itself must not throw or hide a
             * sticky engine failure. */
            if (!d_exception_catchable(ctx)) return JS_EXCEPTION;
            JS_FreeValue(ctx, JS_GetException(ctx));
            owner = ctx;
        }
        JSContext *activity = os64_js_query_realm_context(&dom->query, dom->realm);
        JSContext *report_context = os64_js_query_realm_context(&report_owner->query, report_owner->realm);
        if (!activity || !report_context) return JS_EXCEPTION;
        JSValueConst job[2] = {argv[0], JS_NewUint32(ctx, script)};
        /* The job writes thrown_script through its execution binding. Keep
         * that binding with the callable's report host, not the service owner. */
        return JS_EnqueueJobOwned(report_context, owner, activity, microtask, 2, job) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    case B_ISOLATED: return JS_FALSE;
    case B_EXTERNAL:
        return set ? own_property(dom, ctx, "external", argc, argv) : JS_DupValue(ctx, dom->external->value);
    case B_SEARCH_PROVIDER:
        if (JS_GetOpaque(self, os64_js_class_id(&external_slot)) == NULL)
            return JS_ThrowTypeError(ctx, "Expected an External");
        return JS_UNDEFINED;
    case B_VISIBLE:
        if (JS_GetOpaque(self, os64_js_class_id(&bar_slot)) == NULL)
            return JS_ThrowTypeError(ctx, "Expected a BarProp");
        /* A window opened as a popup shows none of its bars. */
        return JS_NewBool(ctx, !d_window_popup(dom));
    default:
        if (magic >= B_CONTEXT && magic < B_BAR) {
            /* length, parent and origin are [Replaceable]; the others have
             * no setter. */
            static const char *const kReplaceable[C_AGENT_CLUSTER + 1] = {
                [C_LENGTH] = "length", [C_PARENT] = "parent", [C_ORIGIN] = "origin"};
            int question = magic - B_CONTEXT;
            if (set)
                return kReplaceable[question] != NULL ? own_property(dom, ctx, kReplaceable[question], argc, argv)
                                                      : JS_UNDEFINED;
            return context_answer(dom, ctx, question);
        }
        int bar = magic - B_BAR;
        if (bar < 0 || bar >= 6) return JS_ThrowTypeError(ctx, "Unknown window member");
        return set ? own_property(dom, ctx, kBars[bar], argc, argv) : JS_DupValue(ctx, dom->bars[bar]->value);
    }
}

/* name, top, parent and length: every page's, the Modern Web switch on or
 * off, a window with frames or none (name's store is the binding's then:
 * browsing_context.inc § THE WINDOW'S NAME); top, parent and length as they
 * were when core.c installed them as the window itself and 0. top is
 * [LegacyUnforgeable], so its accessor is not configurable. */
int d_browsing_classic(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (d_accessor(dom, ctx, global, "name", browsing_member, B_NAME, true) < 0)
        return -1;
    if (d_accessor(dom, ctx, global, "parent", browsing_member, B_CONTEXT + C_PARENT, true) < 0 ||
        d_accessor(dom, ctx, global, "length", browsing_member, B_CONTEXT + C_LENGTH, true) < 0)
        return -1;
    JSAtom atom = JS_NewAtom(ctx, "top");
    if (atom == JS_ATOM_NULL) return -1;
    JSValue get = JS_NewCFunctionDataOwnRealm(ctx, browsing_member, 0, d_window_member_magic(dom, ctx, global, "top", B_CONTEXT + C_TOP, 1), 1, &dom->anchor->value);
    if (!JS_IsException(get) && d_function_name(ctx, get, "get ", "top") < 0) {
        JS_FreeValue(ctx, get);
        get = JS_EXCEPTION;
    }
    int result = JS_IsException(get) ? -1 : JS_DefinePropertyGetSet(ctx, global, atom, get, JS_UNDEFINED,
                                                                     JS_PROP_ENUMERABLE);
    JS_FreeAtom(ctx, atom);
    return result;
}

int d_browsing_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    /* `worker`: a dedicated worker's global has it too (WebIDL's
     * [Exposed]; WindowOrWorkerGlobalScope's and WorkerGlobalScope's). */
    static const struct { const char *name; int magic; bool writable, worker; } kAttributes[] = {
        {"opener", B_OPENER, true, false}, {"closed", B_CLOSED, false, false},
        {"clientInformation", B_CLIENT_INFORMATION, true, false},
        {"isSecureContext", B_CONTEXT + C_SECURE, false, true},
        {"frameElement", B_CONTEXT + C_FRAME_ELEMENT, false, false}, {"origin", B_CONTEXT + C_ORIGIN, true, true},
        {"crossOriginIsolated", B_ISOLATED, false, true},
        {"originAgentCluster", B_CONTEXT + C_AGENT_CLUSTER, false, false},
    };
    static const struct { const char *name; int magic, length; bool worker; } kMethods[] = {
        {"close", B_CLOSE, 0, false}, {"moveTo", B_MOVE_TO, 2, false}, {"moveBy", B_MOVE_BY, 2, false},
        {"resizeTo", B_RESIZE_TO, 2, false}, {"resizeBy", B_RESIZE_BY, 2, false},
        {"captureEvents", B_CAPTURE_EVENTS, 0, false}, {"releaseEvents", B_RELEASE_EVENTS, 0, false},
        {"queueMicrotask", B_QUEUE_MICROTASK, 1, true}, {"open", B_OPEN, 0, false},
    };
    bool worker = d_is_worker(dom);
    for (size_t i = 0; i < sizeof(kAttributes) / sizeof(kAttributes[0]); i++)
        if ((!worker || kAttributes[i].worker) &&
            d_accessor(dom, ctx, global, kAttributes[i].name, browsing_member, kAttributes[i].magic,
                       kAttributes[i].writable) < 0)
            return -1;
    for (size_t i = 0; i < sizeof(kMethods) / sizeof(kMethods[0]); i++)
        if ((!worker || kMethods[i].worker) &&
            d_method(dom, ctx, global, kMethods[i].name, browsing_member, kMethods[i].length,
                     kMethods[i].magic) < 0)
            return -1;
    /* A window's ononline, onoffline and onlanguagechange are
     * WindowEventHandlers', which event.c installs. A worker's
     * onlanguagechange is WorkerGlobalScope's, installed here; Chrome's
     * worker has no ononline or onoffline, the standard's though they are. */
    return worker && d_event_handler(dom, ctx, global, D_EVENT_LANGUAGECHANGE) < 0 ? -1 : 0;
}

int d_bars_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef bar_class = {.class_name = "BarProp"};
    JSClassID id = os64_js_class_id(&bar_slot);
    JSValue prototype;
    if (d_interface_class(dom, ctx, global, id, &bar_class, &prototype) < 0 ||
        d_accessor(dom, ctx, prototype, "visible", browsing_member, B_VISIBLE, false) < 0)
        return -1;
    for (int i = 0; i < 6; i++) {
        JSValue bar = JS_NewObjectClass(ctx, (int)id);
        dom->bars[i] = d_retain(dom, ctx, bar);
        if (dom->bars[i] == NULL) return -1;
        JS_SetOpaque(bar, &bar_mark);
        if (d_accessor(dom, ctx, global, kBars[i], browsing_member, B_BAR + i, true) < 0) return -1;
    }
    return 0;
}

int d_external_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef external_class = {.class_name = "External"};
    JSClassID id = os64_js_class_id(&external_slot);
    JSValue prototype;
    if (d_interface_class(dom, ctx, global, id, &external_class, &prototype) < 0 ||
        d_method(dom, ctx, prototype, "AddSearchProvider", browsing_member, 0, B_SEARCH_PROVIDER) < 0 ||
        d_method(dom, ctx, prototype, "IsSearchProviderInstalled", browsing_member, 0, B_SEARCH_PROVIDER) < 0)
        return -1;
    JSValue external = JS_NewObjectClass(ctx, (int)id);
    dom->external = d_retain(dom, ctx, external);
    if (dom->external == NULL) return -1;
    JS_SetOpaque(external, &external_mark);
    return d_accessor(dom, ctx, global, "external", browsing_member, B_EXTERNAL, true);
}
