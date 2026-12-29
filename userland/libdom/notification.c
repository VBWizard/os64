#include "internal.h"
#include <os64/fmt.h>

/* NOTIFICATIONS, WHERE THE ANSWER IS NO (docs/design/pending/NOTIFICATION.md
 * is the design; the Notifications API standard, § 3 on). os64 has nowhere
 * to show a page's notification, so permission is `denied` in every realm,
 * from the start and for good, which is what a browser answers when the
 * person has blocked notifications. A page can ask, and is told no; it can
 * make a Notification, whose members read back, and which fires `error` once
 * instead of being shown. What Chrome 159 answers with notifications
 * blocked is tools/notification_captures/chrome159_blocked.txt.
 *
 * Nothing here opens, fetches or draws anything: icon, badge and image are
 * parsed to addresses and never asked for.
 *
 * | State of an object | Entered by        | What waits                 | Left by                         |
 * |--------------------|-------------------|----------------------------|---------------------------------|
 * | MADE               | the constructor   | its one error, a task that | the task runs (the event is     |
 * |                    |                   | holds the object           | fired: TOLD); the page is left  |
 * |                    |                   |                            | (the queue drops the task       |
 * |                    |                   |                            | unrun, and with it the object)  |
 * | TOLD               | the task          | nothing                    | the collector                   |
 *
 * A permission asked for is a task in the same way: its answer is already
 * known, and a page hears it in a task of its own as it would if a person
 * had been asked. */

static JSClassID notification_slot;

typedef struct {
    DValue target;                   /* first: the collectable plain target's record */
    JSValue held[D_NOTE_VALUES];     /* what each attribute reads, by its magic */
} DNote;

static DNote *note_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&notification_slot));
}

static void note_finalize(JSRuntime *rt, JSValue value)
{
    DNote *note = note_of(value);
    if (note == NULL) return;
    d_event_target_finalize(rt, &note->target);
    for (int i = 0; i < D_NOTE_VALUES; i++) JS_FreeValueRT(rt, note->held[i]);
    js_free_rt(rt, note);
}

static void note_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DNote *note = note_of(value);
    if (note == NULL) return;
    d_event_target_mark(rt, &note->target, mark);
    for (int i = 0; i < D_NOTE_VALUES; i++) JS_MarkValue(rt, note->held[i], mark);
}

/* ── The options ───────────────────────────────────────────────────── */

static const DAsked kNote = {NULL, "Notification", "NotificationOptions", NULL};
static const DAsked kAction = {NULL, "Notification", "NotificationAction",
                               "Failed to read the 'actions' property from 'NotificationOptions': "};
static const char *const kDirections[] = {"auto", "ltr", "rtl", NULL};
static const char *const kActionTypes[] = {"button", "text", NULL};

/* The Vibration API's limits as Chrome keeps them: the longest one buzz or
 * pause, and the entries kept of a pattern. */
#define VIBRATE_LONGEST_MS 10000
#define VIBRATE_ENTRIES 99

/* A member of a dictionary, JS_UNDEFINED where the page gives the member
 * or the whole dictionary none. */
static JSValue option_get(JSContext *ctx, JSValueConst dictionary, const char *member)
{
    return JS_IsObject(dictionary) ? d_dictionary_get(ctx, dictionary, member) : JS_UNDEFINED;
}

/* A string member of `dictionary`: its text, JS_UNDEFINED where the page
 * gives none, or JS_EXCEPTION. */
static JSValue string_read(JSContext *ctx, const DAsked *asked, JSValueConst dictionary, const char *member)
{
    JSValue value = option_get(ctx, dictionary, member);
    if (JS_IsException(value) || JS_IsUndefined(value)) return value;
    JSValue text = JS_IsSymbol(value)
        ? d_asked_member_refused(ctx, asked, member, "Cannot convert a Symbol value to a string")
        : JS_ToString(ctx, value);
    JS_FreeValue(ctx, value);
    return text;
}

/* The same for a member whose default is the empty string. */
static JSValue string_or_empty(JSContext *ctx, JSValueConst options, const char *member)
{
    JSValue text = string_read(ctx, &kNote, options, member);
    return JS_IsUndefined(text) ? JS_NewString(ctx, "") : text;
}

/* Whether a string is empty, or -1 with an exception pending. */
static int string_empty(JSContext *ctx, JSValueConst text)
{
    size_t length = 0;
    const char *bytes = JS_ToCStringLen(ctx, &length, text);
    if (bytes == NULL) return -1;
    JS_FreeCString(ctx, bytes);
    return length == 0;
}

/* A boolean member, false where the page gives none: 1, 0, or -1 with an
 * exception pending. */
static int boolean_read(JSContext *ctx, JSValueConst dictionary, const char *member)
{
    JSValue value = option_get(ctx, dictionary, member);
    int answer = JS_IsException(value) ? -1 : JS_ToBool(ctx, value);
    JS_FreeValue(ctx, value);
    return answer;
}

/* `value`'s @@iterator, read once: JS_UNDEFINED for a value with none, or
 * JS_EXCEPTION, which one that is no function is too. */
static JSValue iterator_method(os64_dom_t *dom, JSContext *ctx, const char *member, JSValueConst value)
{
    JSAtom symbol = JS_ValueToAtom(ctx, dom->iterator_symbol->value);
    if (symbol == JS_ATOM_NULL) return JS_EXCEPTION;
    JSValue method = JS_GetProperty(ctx, value, symbol);
    JS_FreeAtom(ctx, symbol);
    if (JS_IsNull(method)) return JS_UNDEFINED;
    if (JS_IsException(method) || JS_IsUndefined(method) || JS_IsFunction(ctx, method)) return method;
    JS_FreeValue(ctx, method);
    return d_asked_member_refused(ctx, &kNote, member, "The object must have a callable @@iterator property.");
}

/* One NotificationAction, converted and counted: a page can see each
 * member read, and none is kept, since a Notification a page makes itself
 * may have no action. */
static int action_read(void *opaque, JSContext *ctx, JSValueConst item)
{
    if (!JS_IsObject(item)) {
        d_asked_not_of_type(ctx, &kAction);
        return -1;
    }
    static const struct { const char *member; bool required; } strings[] = {
        {"action", true}, {"icon", false}, {"placeholder", false}, {"title", true},
    };
    for (size_t i = 0; i < sizeof(strings) / sizeof(strings[0]); i++) {
        JSValue text = string_read(ctx, &kAction, item, strings[i].member);
        if (JS_IsUndefined(text) && strings[i].required)
            text = d_asked_member_refused(ctx, &kAction, strings[i].member, "Required member is undefined.");
        JS_FreeValue(ctx, text);
        if (JS_IsException(text)) return -1;
    }
    if (d_asked_read(ctx, &kAction, item, "type", "NotificationActionType", kActionTypes) < 0) return -1;
    ++*(uint32_t *)opaque;
    return 0;
}

/* How many actions the page gives, into *count: 0, or -1. */
static int actions_read(os64_dom_t *dom, JSContext *ctx, JSValueConst options, uint32_t *count)
{
    *count = 0;
    JSValue value = option_get(ctx, options, "actions");
    if (JS_IsException(value)) return -1;
    if (JS_IsUndefined(value)) return 0;
    int status = -1;
    if (!JS_IsObject(value)) {
        d_asked_member_refused(ctx, &kNote, "actions", "The provided value cannot be converted to a sequence.");
    } else {
        JSValue method = iterator_method(dom, ctx, "actions", value);
        if (JS_IsUndefined(method))
            d_asked_member_refused(ctx, &kNote, "actions", "The object must have a callable @@iterator property.");
        else if (!JS_IsException(method))
            status = d_sequence_each(dom, ctx, value, method, action_read, count);
        JS_FreeValue(ctx, method);
    }
    JS_FreeValue(ctx, value);
    return status;
}

/* Whether `value`, given for a member that is a number, is of a type that
 * converts to none: thrown, naming the member. */
static bool number_refused(JSContext *ctx, const char *member, JSValueConst value)
{
    bool symbol = JS_IsSymbol(value);
    if (!symbol && !JS_IsBigInt(ctx, value)) return false;
    d_asked_member_refused(ctx, &kNote, member, symbol ? "Cannot convert a Symbol value to a number"
                                                       : "Cannot convert a BigInt value to a number");
    return true;
}

typedef struct {
    uint32_t entries[VIBRATE_ENTRIES];
    size_t count;
} DVibration;

static int vibration_entry(void *opaque, JSContext *ctx, JSValueConst item)
{
    DVibration *pattern = opaque;
    if (number_refused(ctx, "vibrate", item)) return -1;
    uint32_t ms;
    if (JS_ToUint32(ctx, &ms, item) < 0) return -1;
    if (pattern->count < VIBRATE_ENTRIES)
        pattern->entries[pattern->count++] = ms < VIBRATE_LONGEST_MS ? ms : VIBRATE_LONGEST_MS;
    return 0;
}

/* The vibration pattern, a number or a list of them, as a frozen array;
 * *given is whether the page gave the member at all. A pattern alternates
 * buzz and pause, so one that ends in a pause loses it. */
static JSValue vibration_read(os64_dom_t *dom, JSContext *ctx, JSValueConst options, bool *given)
{
    JSValue value = option_get(ctx, options, "vibrate");
    if (JS_IsException(value)) return value;
    *given = !JS_IsUndefined(value);
    DVibration pattern;
    pattern.count = 0;
    int status = 0;
    JSValue method = JS_IsObject(value) ? iterator_method(dom, ctx, "vibrate", value) : JS_UNDEFINED;
    if (JS_IsException(method)) status = -1;
    else if (!JS_IsUndefined(method)) status = d_sequence_each(dom, ctx, value, method, vibration_entry, &pattern);
    else if (*given) status = vibration_entry(&pattern, ctx, value);
    JS_FreeValue(ctx, method);
    JS_FreeValue(ctx, value);
    if (status < 0) return JS_EXCEPTION;
    if (pattern.count != 0 && pattern.count % 2 == 0) pattern.count--;
    JSValue numbers[VIBRATE_ENTRIES];
    for (size_t i = 0; i < pattern.count; i++) numbers[i] = JS_NewUint32(ctx, pattern.entries[i]);
    return d_frozen_array(ctx, numbers, pattern.count);
}

/* The time the notification is of, in milliseconds since 1970: the page's,
 * an unsigned long long, or now. */
static JSValue timestamp_read(JSContext *ctx, JSValueConst options)
{
    JSValue value = option_get(ctx, options, "timestamp");
    if (JS_IsException(value)) return value;
    int64_t ms = 0;
    if (JS_IsUndefined(value)) {
        ms = d_now_epoch_ms();
    } else {
        int status = number_refused(ctx, "timestamp", value) ? -1 : JS_ToInt64(ctx, &ms, value);
        JS_FreeValue(ctx, value);
        if (status < 0) return JS_EXCEPTION;
    }
    return JS_NewFloat64(ctx, (double)(uint64_t)ms);
}

/* `text` (taken) as an address against the page's base; "" for none, for
 * the empty string, and for one that does not parse, whose own text is not
 * kept. */
static JSValue address_parsed(os64_dom_t *dom, JSContext *ctx, JSValue text)
{
    if (JS_IsUndefined(text)) return JS_NewString(ctx, "");
    int empty = string_empty(ctx, text);
    if (empty > 0) return text;
    char *address = NULL;
    int parsed = empty < 0 ? -1 : d_url_parse(dom, ctx, text, &address);
    JS_FreeValue(ctx, text);
    if (parsed < 0) return JS_EXCEPTION;
    JSValue answer = JS_NewString(ctx, parsed > 0 ? address : "");
    d_free(dom, address);
    return answer;
}

/* The page's `data` as the notification keeps it: a structured clone, so
 * what the page changes later does not show, or null for none. */
static JSValue data_cloned(os64_dom_t *dom, JSContext *ctx, JSValueConst data)
{
    if (JS_IsUndefined(data)) return JS_NULL;
    DClone *clone = d_clone_write(dom, ctx, data, NULL, 0);
    if (clone == NULL) return JS_EXCEPTION;
    JSValue copy = d_clone_read(dom, ctx, clone);
    d_clone_free(dom->engine, clone);
    return copy;
}

/* The options, `options` an object, undefined or null: each member read and
 * converted once in WebIDL's order, by name; then what the standard refuses,
 * in Chrome's order; and `held` filled, all but the title. 0, or -1 with an
 * exception pending; what is in `held` is the caller's to free either way. */
static int options_read(os64_dom_t *dom, JSContext *ctx, JSValueConst options, JSValue *held)
{
    uint32_t actions = 0;
    bool vibrates = false;
    JSValue data = JS_UNDEFINED;
    int status = -1, direction = 0, renotify = 0, interaction = 0, silent = 0;
    if (actions_read(dom, ctx, options, &actions) < 0) return -1;
    held[D_NOTE_BADGE] = string_read(ctx, &kNote, options, "badge");
    if (JS_IsException(held[D_NOTE_BADGE])) return -1;
    held[D_NOTE_BODY] = string_or_empty(ctx, options, "body");
    if (JS_IsException(held[D_NOTE_BODY])) return -1;
    data = option_get(ctx, options, "data");
    if (JS_IsException(data)) return -1;
    JSValue dir = option_get(ctx, options, "dir");
    if (JS_IsException(dir)) goto done;
    if (!JS_IsUndefined(dir)) direction = d_asked_enum(ctx, &kNote, "dir", "NotificationDirection", kDirections, dir);
    if (direction < 0) goto done;
    held[D_NOTE_DIR] = JS_NewString(ctx, kDirections[direction]);
    if (JS_IsException(held[D_NOTE_DIR])) goto done;
    held[D_NOTE_ICON] = string_read(ctx, &kNote, options, "icon");
    if (JS_IsException(held[D_NOTE_ICON])) goto done;
    held[D_NOTE_IMAGE] = string_read(ctx, &kNote, options, "image");
    if (JS_IsException(held[D_NOTE_IMAGE])) goto done;
    held[D_NOTE_LANG] = string_or_empty(ctx, options, "lang");
    if (JS_IsException(held[D_NOTE_LANG])) goto done;
    if ((renotify = boolean_read(ctx, options, "renotify")) < 0) goto done;
    if ((interaction = boolean_read(ctx, options, "requireInteraction")) < 0) goto done;
    if ((silent = boolean_read(ctx, options, "silent")) < 0) goto done;
    held[D_NOTE_TAG] = string_or_empty(ctx, options, "tag");
    if (JS_IsException(held[D_NOTE_TAG])) goto done;
    held[D_NOTE_TIMESTAMP] = timestamp_read(ctx, options);
    if (JS_IsException(held[D_NOTE_TIMESTAMP])) goto done;
    held[D_NOTE_VIBRATE] = vibration_read(dom, ctx, options, &vibrates);
    if (JS_IsException(held[D_NOTE_VIBRATE])) goto done;

    int untagged = string_empty(ctx, held[D_NOTE_TAG]);
    if (untagged < 0) goto done;
    if (actions != 0) {
        d_asked_refused(ctx, &kNote, "Actions are only supported for persistent notifications shown using "
                                     "ServiceWorkerRegistration.showNotification().");
        goto done;
    }
    if (silent && vibrates) {
        d_asked_refused(ctx, &kNote, "Silent notifications must not specify vibration patterns.");
        goto done;
    }
    if (renotify && untagged) {
        d_asked_refused(ctx, &kNote, "Notifications which set the renotify flag must specify a non-empty tag.");
        goto done;
    }
    held[D_NOTE_DATA] = data_cloned(dom, ctx, data);
    if (JS_IsException(held[D_NOTE_DATA])) goto done;
    held[D_NOTE_ACTIONS] = d_frozen_array(ctx, NULL, 0);
    if (JS_IsException(held[D_NOTE_ACTIONS])) goto done;
    static const int kAddresses[] = {D_NOTE_BADGE, D_NOTE_ICON, D_NOTE_IMAGE};
    for (size_t i = 0; i < sizeof(kAddresses) / sizeof(kAddresses[0]); i++) {
        held[kAddresses[i]] = address_parsed(dom, ctx, held[kAddresses[i]]);
        if (JS_IsException(held[kAddresses[i]])) goto done;
    }
    held[D_NOTE_RENOTIFY] = JS_NewBool(ctx, renotify);
    held[D_NOTE_INTERACTION] = JS_NewBool(ctx, interaction);
    held[D_NOTE_SILENT] = JS_NewBool(ctx, silent);
    status = 0;
done:
    JS_FreeValue(ctx, data);
    return status;
}

/* ── The object ────────────────────────────────────────────────────── */

static void task_name(const os64_dom_t *dom, const char *what, char name[OS64_JS_SOURCE_NAME_CAP])
{
    os64_snprintf(name, OS64_JS_SOURCE_NAME_CAP, "%.*s#%s", (int)(OS64_JS_SOURCE_NAME_CAP - 32),
                  dom->url != NULL ? dom->url : "about:blank", what);
}

/* A failure of the task's own, no memory in a runtime that goes on: the
 * page is told, as of any failure of its own. */
static void failure_told(os64_dom_t *dom, JSContext *ctx)
{
    if (!JS_HasException(ctx) || !d_exception_catchable(ctx)) return;
    JSValue error = JS_GetException(ctx);
    d_report(dom, ctx, error);
    JS_FreeValue(ctx, error);
}

/* The one event a notification that may not be shown fires (the standard's
 * constructor, its last step). */
static void error_task(os64_dom_t *dom, JSValueConst self, uint32_t token, os64_js_outcome_t *outcome)
{
    (void)token;
    char name[OS64_JS_SOURCE_NAME_CAP];
    task_name(dom, "notification", name);
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) != OS64_JS_OK) return;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) {
        d_outcome_fold(outcome, &access);
    } else {
        JSValue event = d_event_new(dom, ctx, "error", false, false, true);
        int fired = JS_IsException(event) ? -1
            : d_dispatch_plain_task(dom, ctx, event, &note_of(self)->target, outcome);
        JS_FreeValue(ctx, event);
        if (fired < 0) failure_told(dom, ctx);
    }
    d_task_finish(dom, outcome);
    d_task_close(dom, name, outcome);
}

JSValue d_notification_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 1) return d_asked_too_few(ctx, &kNote, 1, argc);
    if (JS_IsSymbol(argv[0])) return d_asked_refused(ctx, &kNote, "Cannot convert a Symbol value to a string");
    JSValue held[D_NOTE_VALUES];
    for (int i = 0; i < D_NOTE_VALUES; i++) held[i] = JS_UNDEFINED;
    held[D_NOTE_TITLE] = JS_ToString(ctx, argv[0]);
    JSValue object = JS_EXCEPTION;
    JSValueConst options = argc > 1 ? argv[1] : JS_UNDEFINED;
    bool given = JS_IsObject(options);
    if (JS_IsException(held[D_NOTE_TITLE])) goto done;
    if (!given && !JS_IsUndefined(options) && !JS_IsNull(options)) {
        d_asked_not_of_type(ctx, &kNote);
        goto done;
    }
    if (options_read(dom, ctx, options, held) < 0) goto done;
    JSValue prototype = d_family_constructed(dom, ctx, new_target, "Notification");
    /* A window whose frame has gone makes none: its error would never be
     * heard. Asked after every step that runs the page's own code, any of
     * which may be what removes the frame, so what those steps throw comes
     * first, as in Chrome. */
    if (!JS_IsException(prototype) && dom->realm != NULL && os64_js_realm_is_retired(dom->realm)) {
        JS_FreeValue(ctx, prototype);
        prototype = d_asked_refused(ctx, &kNote, "Illegal invocation.");
    }
    if (!JS_IsException(prototype))
        object = JS_NewObjectProtoClass(ctx, prototype, os64_js_class_id(&notification_slot));
    JS_FreeValue(ctx, prototype);
    DNote *note = JS_IsException(object) ? NULL : js_mallocz(ctx, sizeof(*note));
    if (note == NULL) {
        JS_FreeValue(ctx, object);
        object = JS_EXCEPTION;
        goto done;
    }
    d_event_target_init(dom, &note->target, object);
    for (int i = 0; i < D_NOTE_VALUES; i++) {
        note->held[i] = held[i];
        held[i] = JS_UNDEFINED;
    }
    JS_SetOpaque(object, note);
    if (d_message_task(dom, ctx, "notification", error_task, object, 0) < 0) {
        JS_FreeValue(ctx, object);
        object = JS_EXCEPTION;
    }
done:
    for (int i = 0; i < D_NOTE_VALUES; i++) JS_FreeValue(ctx, held[i]);
    return object;
}

JSValue d_notification_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const DNote *note = note_of(self);
    if (d_receiver_admit(dom, ctx, note != NULL ? note->target.dom : NULL, "Illegal invocation") == NULL)
        return JS_EXCEPTION;
    /* close(): nothing is on a screen to take down, and the error stands. */
    return magic == D_NOTE_CLOSE ? JS_UNDEFINED : JS_DupValue(ctx, note->held[magic]);
}

/* ── The permission ────────────────────────────────────────────────── */

/* A permission asked for: the promise's resolving function, and the page's
 * callback (the API's first form), which hears the answer before it. */
typedef struct {
    os64_dom_t *dom, *report_owner;
    JSValue resolve;
    DScheduledCallback callback;
    uint32_t script;
} DAsk;

static void ask_release(void *native)
{
    DAsk *ask = native;
    d_scheduled_clear(ask->dom, &ask->callback);
    JS_FreeValueRT(ask->dom->engine, ask->resolve);
    d_free(ask->dom, ask);
}

static void ask_task(os64_dom_t *dom, void *native, os64_js_outcome_t *outcome)
{
    DAsk *ask = native;
    char name[OS64_JS_SOURCE_NAME_CAP];
    task_name(dom, "requestPermission", name);
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) != OS64_JS_OK) return;
    os64_js_outcome_t access, call;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) {
        d_outcome_fold(outcome, &access);
    } else {
        JSValue answer = JS_NewString(ctx, "denied");
        if (JS_IsException(answer)) failure_told(dom, ctx);
        else if (!JS_IsUndefined(ask->callback.value)) {
            DScripts before = d_script_enter(ask->report_owner, ask->script);
            d_scheduled_call(ask->report_owner, &ask->callback, JS_UNDEFINED, 1, &answer, &call);
            d_script_leave(ask->report_owner, &before, true);
            d_outcome_fold(outcome, &call);
            /* What it threw is reported, and what it left owed runs, before
             * the promise settles, as after any callback. */
            if (call.status == OS64_JS_EXCEPTION) d_errors_fire(ask->report_owner, outcome);
            if (outcome->status == OS64_JS_OK || outcome->status == OS64_JS_EXCEPTION) {
                os64_js_checkpoint(dom->runtime, OS64_JS_ABI_ID, &call);
                d_outcome_fold(outcome, &call);
            }
        }
        /* The callback may have taken its own page away. */
        if (!JS_IsException(answer) && d_delivery_active(dom) &&
            (outcome->status == OS64_JS_OK || outcome->status == OS64_JS_EXCEPTION))
            JS_FreeValue(ctx, JS_Call(ctx, ask->resolve, JS_UNDEFINED, 1, &answer));
        JS_FreeValue(ctx, answer);
    }
    d_task_finish(dom, outcome);
    d_task_close(dom, name, outcome);
}

static JSValue permission_request(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv)
{
    static const DAsked asked = {"requestPermission", "Notification", NULL, NULL};
    JSValueConst function = argc > 0 && !JS_IsNull(argv[0]) ? argv[0] : JS_UNDEFINED;
    if (!JS_IsUndefined(function) && !JS_IsFunction(ctx, function)) {
        d_asked_refused(ctx, &asked, "parameter 1 is not of type 'Function'.");
        return d_promise_settled(ctx, JS_EXCEPTION);
    }
    if (dom->realm != NULL && os64_js_realm_is_retired(dom->realm)) return JS_UNDEFINED;
    DAsk *ask = d_alloc(dom, sizeof(*ask));
    if (ask == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
        return JS_EXCEPTION;
    }
    *ask = (DAsk){.dom = dom, .report_owner = dom, .resolve = JS_UNDEFINED, .callback = D_SCHEDULED_CALLBACK_INIT};
    if (!JS_IsUndefined(function)) {
        if (!d_scheduled_capture(dom, ctx, function, &ask->callback)) goto failed;
        /* One that can never run is as none (d_capture_retired). */
        if (d_capture_retired(ask->callback.entry, &ask->callback.captured)) d_scheduled_clear(dom, &ask->callback);
        else if ((ask->script = d_callback_record(dom, ctx, function, &ask->report_owner)) == D_SCRIPT_FAILED)
            goto failed;
    }
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving);
    if (JS_IsException(promise)) goto failed;
    ask->resolve = resolving[0];
    JS_FreeValue(ctx, resolving[1]);
    if (d_message_native(dom, "notification permission", ask_task, ask, ask_release)) return promise;
    JS_FreeValue(ctx, promise);
    d_error(ctx, "QuotaExceededError", "DOM message quota exceeded");
failed:
    ask_release(ask);
    return JS_EXCEPTION;
}

JSValue d_notification_static(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    (void)self;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    switch (magic) {
    case D_NOTE_PERMISSION: return JS_NewString(ctx, "denied");
    /* The buttons a shown notification may have, Chrome's number. */
    case D_NOTE_MAX_ACTIONS: return JS_NewInt32(ctx, 2);
    default: return permission_request(dom, ctx, argc, argv);
    }
}

/* ── The install ───────────────────────────────────────────────────── */

/* The class, its objects plain event targets. The name and the prototype
 * are the family's (families.c). */
int d_notification_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef note_class = {.class_name = "Notification", .finalizer = note_finalize,
                                          .gc_mark = note_mark};
    JSClassID id = os64_js_class_id(&notification_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &note_class) < 0) return -1;
    /* What `data` is cloned with. */
    if (d_clone_setup(dom, ctx, global) < 0) return -1;
    return d_event_target(dom, ctx, dom->event_target_prototype->value, id, NULL);
}
