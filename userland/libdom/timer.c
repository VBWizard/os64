#include "internal.h"
#include "os64/fmt.h"

/* HTML's timers. The table holds the callbacks and their arguments, so it is
 * one of the registry's lists; the host drives it with its own clock, and
 * each firing is one task. LIBDOM.md § Timers. */

static uint64_t now_ms(const os64_dom_t *dom)
{
    return d_host_now_ms(dom);
}

static void release_values(os64_dom_t *dom, DTimer *timer)
{
    if (timer->captured.runtime) {
        os64_js_outcome_t out;
        os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, &timer->captured, &out);
    } else if (!JS_IsUndefined(timer->callback)) JS_FreeValueRT(dom->engine, timer->callback);
    for (int i = 0; i < timer->argc; i++) JS_FreeValueRT(dom->engine, timer->argv[i]);
    timer->callback = JS_UNDEFINED;
    timer->argc = 0;
}

/* timers_held counts values, as the registry count promises: a callback and
 * each argument it was set with. */
static size_t held_values(const DTimer *timer)
{
    return (JS_IsUndefined(timer->callback) ? 0 : 1) + (size_t)timer->argc;
}

static void timer_free(os64_dom_t *dom, DTimer *timer)
{
    dom->timers_held -= held_values(timer);
    release_values(dom, timer);
    d_free(dom, timer->argv);
    d_free(dom, timer->source);
    d_free(dom, timer);
}

/* THE LIST. A timer that waits for no time is a queued task: it has its
 * number (os64_dom_task_number) and stands with the others that do, in
 * their order, at the front. One with a delay stands behind them by its due
 * time, then by id (two due together in the order they were set, as HTML's
 * "run steps after a timeout" orders them), until a look finds its time come
 * (queue_due) and numbers it then: behind what was queued while it waited,
 * as other browsers put it (MODERN_WEB.md § The order of the queued tasks). */
static void insert(os64_dom_t *dom, DTimer *timer)
{
    DTimer **link = dom->timers_queued != NULL ? &dom->timers_queued->next : &dom->timers;
    uint64_t walked = 0;
    timer->number = timer->delay == 0 ? os64_dom_task_number() : 0;
    if (timer->number != 0) dom->timers_queued = timer;
    while (timer->number == 0 && *link != NULL && ((*link)->due < timer->due ||
           ((*link)->due == timer->due && (*link)->id < timer->id))) {
        link = &(*link)->next;
        walked++;
    }
    /* Counted for the host's record only while it asked for the sites. */
    if (dom->timer_sites != NULL) {
        dom->timer_arms++;
        dom->timer_walked += walked;
    }
    timer->next = *link;
    *link = timer;
}

/* The timer at `link` out of the list, still counted. A link past the first
 * is its timer's `next`, the first member, which names the one before. */
_Static_assert(offsetof(DTimer, next) == 0, "a link in the list names its timer");
static DTimer *unlink_at(os64_dom_t *dom, DTimer **link)
{
    DTimer *timer = *link;
    if (dom->timers_queued == timer) dom->timers_queued = link == &dom->timers ? NULL : (DTimer *)link;
    *link = timer->next;
    return timer;
}

/* The waiting timers whose time has come by `now`, numbered in their order. */
static void queue_due(os64_dom_t *dom, uint64_t now)
{
    DTimer *timer = dom->timers_queued != NULL ? dom->timers_queued->next : dom->timers;
    for (; timer != NULL && timer->due <= now; timer = timer->next) {
        timer->number = os64_dom_task_number();
        dom->timers_queued = timer;
    }
}

/* The timer `id`, unlinked: one the page set (clearTimeout's), or with
 * `binding` one the binding set for itself (d_timer_cancel's). */
static DTimer *unlink_id(os64_dom_t *dom, uint32_t id, bool binding)
{
    for (DTimer **link = &dom->timers; *link != NULL; link = &(*link)->next)
        if ((*link)->id == id && (*link)->binding == binding) {
            dom->timer_count--;
            return unlink_at(dom, link);
        }
    return NULL;
}

/* HTML clamps a deeply nested timer to 4 ms. The host's tick is coarser than
 * that, which makes the clamp moot, but a page can tell the nesting level. */
static uint64_t clamp(uint64_t delay, uint32_t nesting)
{
    return nesting > 5 && delay < 4 ? 4 : delay;
}

enum { T_TIMEOUT, T_INTERVAL, T_CLEAR };

/* THE SITES (os64_dom_timer_sites): each distinct calling function once, by
 * its identity and where it is defined. A freed function's address can be
 * another's later, so the place is compared too. */
struct DTimerSites {
    uint16_t n;
    struct {
        const void *function;
        int line, column;
        char text[OS64_DOM_TIMER_SITE_TEXT];
    } at[OS64_DOM_TIMER_SITES];
};

static uint16_t site_of(os64_dom_t *dom, JSContext *ctx)
{
    DTimerSites *sites = dom->timer_sites;
    JSFrameLocation where;
    if (sites == NULL || !JS_GetFrameLocation(ctx, 0, &where)) return 0;
    char text[OS64_DOM_TIMER_SITE_TEXT];
    if (where.function != NULL) {
        /* The engine knows a script by the binding's name for it (report.c's
         * THE SCRIPTS' NAMES): a script with an address is said by it, an
         * inline one is the page's. */
        const char *address = os64_dom_script_address(dom, where.file);
        bool bindings_name = os64_strlen(where.file) >= 12 && os64_memcmp(where.file, "os64-script:", 12) == 0;
        os64_snprintf(text, sizeof(text), "%s at %s:%d:%d", where.name[0] ? where.name : "a function",
                      address != NULL ? address : bindings_name ? "the page" : where.file, where.line, where.column);
    }
    else
        os64_strcopy(text, sizeof(text), where.name);
    for (uint16_t i = 0; i < sites->n; i++)
        if (sites->at[i].function == where.function && sites->at[i].line == where.line &&
            sites->at[i].column == where.column && os64_streq(sites->at[i].text, text))
            return (uint16_t)(i + 1);
    if (sites->n == OS64_DOM_TIMER_SITES) return D_TIMER_SITE_PAST;
    sites->at[sites->n].function = where.function;
    sites->at[sites->n].line = where.line;
    sites->at[sites->n].column = where.column;
    os64_strcopy(sites->at[sites->n].text, sizeof(sites->at[sites->n].text), text);
    return ++sites->n;
}

bool os64_dom_timer_sites(os64_dom_t *dom, bool on)
{
    if (dom == NULL) return false;
    if (!on) {
        d_free(dom, dom->timer_sites);
        dom->timer_sites = NULL;
        dom->timer_site_ran = 0;
        for (DTimer *timer = dom->timers; timer != NULL; timer = timer->next) timer->site = 0;
        return true;
    }
    if (dom->timer_sites == NULL) {
        dom->timer_sites = d_alloc_kind(dom, sizeof(*dom->timer_sites), OS64_DOM_MEM_TIMER);
        if (dom->timer_sites == NULL) return false;
        dom->timer_sites->n = 0;
    }
    return true;
}

void os64_dom_timer_counts(const os64_dom_t *dom, os64_dom_timer_counts_t *out)
{
    *out = dom != NULL ? (os64_dom_timer_counts_t){dom->timer_count, dom->timer_arms, dom->timer_walked}
                       : (os64_dom_timer_counts_t){0};
}

const char *os64_dom_timer_site(const os64_dom_t *dom)
{
    if (dom == NULL || dom->timer_sites == NULL || dom->timer_site_ran == 0) return NULL;
    if (dom->timer_site_ran == D_TIMER_SITE_PAST) return "a site past the table";
    return dom->timer_sites->at[dom->timer_site_ran - 1].text;
}

static void clear_capture(os64_dom_t *dom, os64_js_callback_t *record)
{
    os64_js_outcome_t out;
    os64_js_callback_clear(dom->runtime, OS64_JS_ABI_ID, record, &out);
}

/* setTimeout's steps (T_TIMEOUT) or setInterval's over `argv`, the handler
 * first: the owner's door's answer, the timer's id in `*id` on LIVE (a
 * callback that can never run, or a window whose sandbox runs no script,
 * is given an id and nothing is queued). `binding` makes it one the
 * binding set for a page's function (d_timer_page). */
static d_owner_t timer_set(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, int magic, bool binding,
                           uint32_t *id)
{
    d_owner_t owner = {D_OWNER_THROWN};
    /* Capture the callable at its WebIDL conversion, before delay.valueOf
     * can reenter or retire a realm. String conversion has the same argument
     * order; quota admission follows both conversions and counts nested work. */
    JSValueConst handler = argc > 0 ? argv[0] : JS_UNDEFINED;
    DString source = {0};
    bool function = JS_IsFunction(ctx, handler);
    os64_js_callback_t captured = OS64_JS_CALLBACK_INIT;
    os64_js_realm_t *entry = NULL;
    if (function && d_settings(dom, timer)) {
        JSContext *associated = JS_GetCallbackRealm(ctx, handler);
        entry = associated ? os64_js_query_realm_from_context(&dom->query, associated) : NULL;
        if (!entry || os64_js_query_callback_capture(&dom->query, handler, &captured) != OS64_JS_OK)
        {
            /* A callable with no capture is answered before the delay is
             * converted, so the delay's code never runs against settings
             * that are not there. The door answers it first: a retired
             * window's timer set by its own code, whose incumbent no
             * capture holds, is taken and nothing queued, as Chrome 159
             * takes it (frames-f3 kit chrome_f36_k4.txt, gtimer). */
            d_owner_t door = d_owner_live(dom, ctx);
            if (door.is != D_OWNER_LIVE) return door;
            d_error(ctx, "InvalidStateError", "Timer callback settings are unavailable");
            return owner;
        }
    }
    // The old web's setTimeout("tick()", 1000): a string is a script, and
    // a Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 24), judged once the
    // delay has converted too.
    JSValue code = JS_UNDEFINED;
    bool trusted = true;
    if (!function) {
        code = d_trusted_input(ctx, handler, D_TRUSTED_SCRIPT, NULL, &trusted);
        if (JS_IsException(code)) return owner;
    }
    /* WebIDL's long wraps as a 32-bit integer; negative delays become zero. */
    int32_t delay = 0;
    if (argc > 1 && JS_ToInt32(ctx, &delay, argv[1]) < 0) {
        JS_FreeValue(ctx, code);
        goto fail;
    }
    if (delay < 0) delay = 0;
    if (!trusted)
        code = d_trusted_check(dom, ctx, code, D_TRUSTED_SCRIPT,
                               d_is_worker(dom)
                                   ? (magic == T_INTERVAL
                                      ? D_SINK_OF("WorkerGlobalScope", "setInterval", D_SINK_CALL, D_EMPTY_NONE)
                                      : D_SINK_OF("WorkerGlobalScope", "setTimeout", D_SINK_CALL, D_EMPTY_NONE))
                                   : (magic == T_INTERVAL
                                      ? D_SINK_OF("Window", "setInterval", D_SINK_CALL, D_EMPTY_NONE)
                                      : D_SINK_OF("Window", "setTimeout", D_SINK_CALL, D_EMPTY_NONE)));
    if (!function) {
        bool converted = !JS_IsException(code) && d_string(dom, ctx, code, &source);
        JS_FreeValue(ctx, code);
        if (!converted) return owner;
    }
    d_owner_t door = d_owner_live(dom, ctx);
    if (door.is != D_OWNER_LIVE) {
        owner = door;
        goto fail;
    }
    /* A window whose sandbox refuses scripts answers a page's timer with an
     * id and queues nothing: HTML's timer steps compile and call nothing
     * there, so the timer would never run, and waiting for it costs
     * nothing. A callback that can never run is answered the same way
     * (d_capture_retired), and counted as a quiet act. */
    bool retired = d_capture_retired(entry, &captured);
    if ((!binding && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS)) || retired) {
        if (dom->timer_id == INT32_MAX) {
            d_error(ctx, "QuotaExceededError", "Too many timers");
            goto fail;
        }
        if (retired) d_quiet_act(dom);
        clear_capture(dom, &captured);
        d_free(dom, source.data);
        *id = ++dom->timer_id;
        return (d_owner_t){D_OWNER_LIVE};
    }
    os64_dom_t *report_owner = dom;
    uint32_t script = function ? d_callback_record(dom, ctx, handler, &report_owner) : D_SCRIPT_PAGE;
    if (script == D_SCRIPT_FAILED) goto fail;
    if (dom->timer_count >= OS64_DOM_TIMERS_MAX || dom->timer_id == INT32_MAX) {
        d_error(ctx, "QuotaExceededError", "Too many timers");
        goto fail;
    }
    DTimer *timer = d_alloc_kind(dom, sizeof(*timer), OS64_DOM_MEM_TIMER);
    if (timer == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM timer quota exceeded");
        goto fail;
    }
    timer->callback = JS_UNDEFINED;
    timer->captured = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
    timer->report_owner = report_owner;
    if (function) {
        int extra = argc > 2 ? argc - 2 : 0;
        if (extra != 0) {
            timer->argv = d_alloc_kind(dom, (size_t)extra * sizeof(*timer->argv), OS64_DOM_MEM_TIMER);
            if (timer->argv == NULL) {
                d_free(dom, timer);
                d_error(ctx, "QuotaExceededError", "DOM timer quota exceeded");
                goto fail;
            }
            for (int i = 0; i < extra; i++) timer->argv[i] = JS_DupValue(ctx, argv[i + 2]);
            timer->argc = extra;
        }
        /* Transfer the captured reference into the registry, without a second
         * callback root. Legacy and internal timers retain their direct value. */
        timer->captured = captured;
        captured = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
        timer->callback_entry = entry;
        timer->callback = timer->captured.runtime ? timer->captured.value : JS_DupValue(ctx, handler);
        timer->script = script;
        dom->timers_held += held_values(timer);
    } else {
        timer->source = source.data;
        timer->source_length = source.length;
    }
    timer->id = ++dom->timer_id;
    timer->site = site_of(dom, ctx);
    timer->interval = magic == T_INTERVAL;
    timer->binding = binding;
    timer->nesting = dom->timer_nesting + 1;
    timer->delay = clamp((uint64_t)delay, timer->nesting);
    timer->due = now_ms(dom) + timer->delay;
    door = d_owner_live(dom, ctx);
    if (door.is != D_OWNER_LIVE) {
        timer_free(dom, timer);
        return door;
    }
    /* What ran since the first check can have retired the callback's
     * realm or its incumbent: its id stands and nothing is queued. */
    *id = timer->id;
    if (d_capture_retired(entry, &timer->captured)) {
        d_quiet_act(dom);
        timer_free(dom, timer);
        return door;
    }
    insert(dom, timer);
    dom->timer_count++;
    return door;
fail:
    clear_capture(dom, &captured);
    d_free(dom, source.data);
    return owner;
}

static JSValue timer_method(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                            int magic, JSValue *data)
{
    (void)self;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (magic == T_CLEAR) {
        uint32_t id = 0;
        if (argc > 0 && JS_ToUint32(ctx, &id, argv[0]) < 0) return JS_EXCEPTION;
        DTimer *timer = id != 0 ? unlink_id(dom, id, false) : NULL;
        if (timer != NULL) timer_free(dom, timer);
        return JS_UNDEFINED;
    }
    uint32_t id = 0;
    d_owner_t owner = timer_set(dom, ctx, argc, argv, magic, false, &id);
    if (owner.is == D_OWNER_LIVE) return JS_NewUint32(ctx, id);
    return d_owner_refusal(ctx, owner, magic == T_INTERVAL ? D_INERT_WINDOW_SETINTERVAL : D_INERT_WINDOW_SETTIMEOUT);
}

d_owner_t d_timer_page(os64_dom_t *dom, JSContext *ctx, JSValueConst function, JSValueConst argument)
{
    JSValueConst argv[3] = {function, JS_UNDEFINED, argument};
    uint32_t id;
    return timer_set(dom, ctx, 3, argv, T_TIMEOUT, true, &id);
}

d_owner_t d_timer_add(os64_dom_t *dom, JSContext *ctx, JSValue callback, uint64_t delay, uint32_t *id)
{
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) {
        JS_FreeValue(ctx, callback);
        return owner;
    }
    if (dom->timer_count >= OS64_DOM_TIMERS_MAX || dom->timer_id == INT32_MAX) {
        JS_FreeValue(ctx, callback);
        d_error(ctx, "QuotaExceededError", "Too many timers");
        return (d_owner_t){D_OWNER_THROWN};
    }
    DTimer *timer = d_alloc_kind(dom, sizeof(*timer), OS64_DOM_MEM_TIMER);
    if (timer == NULL) {
        JS_FreeValue(ctx, callback);
        d_error(ctx, "QuotaExceededError", "DOM timer quota exceeded");
        return (d_owner_t){D_OWNER_THROWN};
    }
    timer->captured = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
    timer->callback = callback;
    timer->report_owner = dom;
    timer->binding = true;
    dom->timers_held += held_values(timer);
    timer->id = ++dom->timer_id;
    timer->nesting = dom->timer_nesting + 1;
    timer->delay = delay;
    timer->due = now_ms(dom) + delay;
    owner = d_owner_live(dom, ctx);
    if (owner.is != D_OWNER_LIVE) {
        timer_free(dom, timer);
        return owner;
    }
    insert(dom, timer);
    dom->timer_count++;
    *id = timer->id;
    return owner;
}

void d_timer_cancel(os64_dom_t *dom, uint32_t id)
{
    DTimer *timer = id != 0 ? unlink_id(dom, id, true) : NULL;
    if (timer != NULL) timer_free(dom, timer);
}

int d_timer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (d_method(dom, ctx, global, "setTimeout", timer_method, 1, T_TIMEOUT) < 0 ||
        d_method(dom, ctx, global, "setInterval", timer_method, 1, T_INTERVAL) < 0 ||
        d_method(dom, ctx, global, "clearTimeout", timer_method, 0, T_CLEAR) < 0) return -1;
    return d_method(dom, ctx, global, "clearInterval", timer_method, 0, T_CLEAR);
}

/* Custom element reactions owed between tasks are due now, ahead of any
 * timer (os64_dom_reactions_run): the backstop for a change no parser call
 * made. */
uint64_t os64_dom_timer_next(const os64_dom_t *dom)
{
    if (!d_delivery_active(dom)) return UINT64_MAX;
    if (os64_dom_reactions_owed(dom)) return 0;
    if (dom == NULL || dom->closed || dom->timers == NULL) return UINT64_MAX;
    /* The first queued and the first waiting: a waiting one's time may have
     * come before the queued one was set, if nothing has looked since. */
    const DTimer *waiting = dom->timers_queued != NULL ? dom->timers_queued->next : NULL;
    return waiting != NULL && waiting->due < dom->timers->due ? waiting->due : dom->timers->due;
}

uint64_t d_timer_number(const os64_dom_t *dom)
{
    return dom->timers_queued != NULL ? dom->timers->number : UINT64_MAX;
}

os64_dom_task_t os64_dom_task_due(os64_dom_t *dom, uint64_t now, uint64_t *number)
{
    *number = UINT64_MAX;
    if (dom == NULL || !d_delivery_active(dom)) return OS64_DOM_TASK_NONE;
    if (os64_dom_reactions_owed(dom)) {
        *number = 0;
        return OS64_DOM_TASK_TIMER;
    }
    uint64_t message = d_message_number(dom);
    if (!dom->closed) queue_due(dom, now);
    if (!dom->closed && d_timer_number(dom) < message) {
        *number = d_timer_number(dom);
        return OS64_DOM_TASK_TIMER;
    }
    *number = message;
    return message != UINT64_MAX ? OS64_DOM_TASK_MESSAGE : OS64_DOM_TASK_NONE;
}

static void fold(os64_js_outcome_t *into, const os64_js_outcome_t *from)
{
    if (from->status == OS64_JS_OK || from->status == OS64_JS_MORE_JOBS) return;
    bool sticky = from->status == OS64_JS_LIMIT || from->status == OS64_JS_CANCELLED ||
        from->status == OS64_JS_HOST_FAILURE || from->status == OS64_JS_FAILED_RUNTIME;
    if (into->status == OS64_JS_OK || sticky) *into = *from;
}

bool os64_dom_timer_fire(os64_dom_t *dom, uint64_t now, os64_js_outcome_t *outcome)
{
    if (dom != NULL) dom->timer_site_ran = 0;
    if (!d_delivery_active(dom)) {
        if (outcome) os64_memset(outcome, 0, sizeof(*outcome));
        return false;
    }
    if (os64_dom_reactions_run(dom, outcome)) return true;
    if (outcome != NULL) os64_memset(outcome, 0, sizeof(*outcome));
    /* A page's timers set before the window took a word refusing scripts
     * (a keep's arrival) never run: they go unrun, a binding's stay. */
    if (dom != NULL && d_sandboxed(dom, WAY_SANDBOX_SCRIPTS))
        for (DTimer **link = &dom->timers; *link != NULL;) {
            if ((*link)->binding) {
                link = &(*link)->next;
                continue;
            }
            dom->timer_count--;
            timer_free(dom, unlink_at(dom, link));
        }
    if (outcome == NULL || dom == NULL || dom->closed) return false;
    queue_due(dom, now);
    if (dom->timers_queued == NULL) return false;
    DTimer *timer = unlink_at(dom, &dom->timers);
    dom->timer_site_ran = timer->site;
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_snprintf(name, sizeof(name), "%.*s#timer-%u", (int)(sizeof(name) - 24),
                  dom->url != NULL ? dom->url : "about:blank", timer->id);
    /* The call holds its own references: a callback that clears its own
     * timer frees the table's, not the ones running. */
    JSValue held = JS_UNDEFINED;
    os64_js_callback_t captured = OS64_JS_CALLBACK_INIT;
    os64_js_realm_t *entry = timer->callback_entry;
    JSValue *args = NULL;
    int argc = timer->argc;
    char *source = NULL;
    size_t source_length = timer->source_length;
    bool refused = false;
    if (timer->interval) {
        timer->nesting++;
        timer->delay = clamp(timer->delay, timer->nesting);
        timer->due = now + timer->delay;
        insert(dom, timer);
        if (!JS_IsUndefined(timer->callback)) {
            held = JS_DupValueRT(dom->engine, timer->callback);
            if (timer->captured.runtime)
                captured = (os64_js_callback_t){held, dom->runtime, timer->captured.incumbent};
            if (argc != 0) {
                args = d_alloc_kind(dom, (size_t)argc * sizeof(*args), OS64_DOM_MEM_TIMER);
                refused = args == NULL;
                if (refused) argc = 0;
                for (int i = 0; i < argc; i++) args[i] = JS_DupValueRT(dom->engine, timer->argv[i]);
            }
        } else if (timer->source != NULL) {
            source = d_alloc_kind(dom, source_length + 1, OS64_DOM_MEM_TIMER);
            refused = source == NULL;
            if (source != NULL) os64_memcpy(source, timer->source, source_length + 1);
        }
    } else {
        /* A timeout leaves the table before it runs; its values move into
         * this call and leave the registry with it. */
        dom->timer_count--;
        dom->timers_held -= held_values(timer);
        held = timer->callback;
        captured = timer->captured;
        timer->captured = (os64_js_callback_t)OS64_JS_CALLBACK_INIT;
        args = timer->argv;
        source = timer->source;
        timer->callback = JS_UNDEFINED;
        timer->argv = NULL;
        timer->argc = 0;
        timer->source = NULL;
    }
    os64_dom_t *report_owner = timer->report_owner;
    uint32_t nesting = timer->nesting, script = timer->script, id = timer->id;
    bool interval = timer->interval, binding = timer->binding;
    if (!timer->interval) d_free(dom, timer);
    dom->timer_nesting = nesting;
    if (refused) {
        /* A firing the binding cannot copy is reported, never run short of
         * its arguments; the interval stays armed for its next turn. */
        outcome->status = OS64_JS_EXCEPTION;
        os64_strcopy(outcome->message, sizeof(outcome->message), "QuotaExceededError: DOM timer quota exceeded");
        os64_strcopy(outcome->source_name, sizeof(outcome->source_name), name);
    } else if (!JS_IsUndefined(held)) {
        os64_js_outcome_t call;
        if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) == OS64_JS_OK) {
            /* What the callback throws is its script's (report.c). */
            DScripts before = d_script_enter(report_owner, script);
            if (captured.runtime)
                os64_js_callback_call(report_owner->realm, entry, OS64_JS_ABI_ID, &captured,
                                      d_window_this(dom), argc, args, &call);
            else
                os64_js_realm_call(report_owner->realm, OS64_JS_ABI_ID, held, d_window_this(dom), argc, args, NULL, &call);
            if (call.status == OS64_JS_REALM_RETIRED || call.status == OS64_JS_REALM_FAILED) {
                /* The callback cannot become eligible again. In particular,
                 * do not leave its interval waking the live document. */
                DTimer *discarded = interval ? unlink_id(dom, id, binding) : NULL;
                if (discarded) timer_free(dom, discarded);
                os64_memset(&call, 0, sizeof(call));
            }
            d_script_leave(report_owner, &before, true);
            fold(outcome, &call);
            /* Its exception is reported before the checkpoint after it,
             * as a listener's is (event.c's invoke_target). */
            if (call.status == OS64_JS_EXCEPTION) d_errors_fire(report_owner, outcome);
            /* What the callback left owed (report.c) runs in its task. */
            d_task_finish(dom, outcome);
        }
    } else if (source != NULL) {
        /* A string is the page's script, as HTML's timer steps make it
         * (no muted errors), compiled under a name of the page's
         * (report.c's THE SCRIPTS' NAMES); the outcome keeps the timer's. */
        char engine_name[32];
        d_script_timer_name(dom, engine_name, sizeof(engine_name));
        os64_js_realm_run(dom->realm, source, source_length, engine_name, outcome);
        /* A string that threw leaves the jobs it queued: `run` drains only
         * after a source that finishes, and the binding is this run's host
         * (CONTRACT.md § Results). Until they run every later task is
         * refused as busy, so they run here, as HTML's checkpoint runs them
         * after any callback; the string's own failure stays, a sticky one
         * replaces it (fold). */
        os64_js_outcome_t jobs = *outcome;
        while (outcome->status == OS64_JS_EXCEPTION && jobs.jobs_pending) {
            os64_js_status_t r = os64_js_drain_jobs(dom->runtime, UINT64_MAX, &jobs);
            fold(outcome, &jobs);
            if (r != OS64_JS_OK && r != OS64_JS_MORE_JOBS && r != OS64_JS_EXCEPTION &&
                r != OS64_JS_UNHANDLED_REJECTION)
                break;
        }
        os64_strcopy(outcome->source_name, sizeof(outcome->source_name), name);
        /* What the string left owed (report.c), in a task of its own. */
        d_script_settle(dom, name, outcome);
        dom->running_script = D_NO_SCRIPT;
    }
    dom->timer_nesting = 0;
    if (captured.runtime) clear_capture(dom, &captured);
    else if (!JS_IsUndefined(held)) JS_FreeValueRT(dom->engine, held);
    for (int i = 0; i < argc; i++) JS_FreeValueRT(dom->engine, args[i]);
    d_free(dom, args);
    d_free(dom, source);
    /* A report the timer's code left is the timer's (d_task_close), told
     * whatever its outcome, never left for the next task. */
    d_task_close(dom, name, outcome);
    return true;
}

void d_timer_drain(os64_dom_t *dom)
{
    for (DTimer *timer = dom->timers; timer != NULL; timer = timer->next)
        release_values(dom, timer);
    dom->timers_held = 0;
}

void d_timer_free(os64_dom_t *dom)
{
    while (dom->timers != NULL) {
        DTimer *timer = dom->timers;
        dom->timers = timer->next;
        d_free(dom, timer->argv);
        d_free(dom, timer->source);
        d_free(dom, timer);
    }
    dom->timers_queued = NULL;
    dom->timer_count = 0;
    d_free(dom, dom->timer_sites);
    dom->timer_sites = NULL;
    dom->timer_site_ran = 0;
}
