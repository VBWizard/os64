#include "internal.h"
#include <os64/fmt.h>

/* TRUSTED TYPES (docs/design/pending/TRUSTED_TYPES.md; the W3C Trusted
 * Types specification, to Chrome 159's behaviour where the two differ).
 * The API: the factory, its policies and their values, the type table,
 * `trustedTypes`, and the two ways a value reaches a sink, d_trusted_text
 * and the engine's eval hook (libjs patch 0071). What a document's policies
 * require of a value, at these and at the sinks that convert nowhere here,
 * is trusted_check.c's.
 *
 * The interfaces are the Trusted Types family (families.c), made whole on
 * the first touch of a name or the getter's first call. Their members are
 * d_trusted_member's, by magic. The objects are four engine classes, each
 * holding a record in engine memory, so a value outlives the binding whose
 * policy made it: a value kept by another realm of the agent is accepted
 * there (TRUSTED_TYPES.md § 2, Realms), and its record names no binding.
 * A factory's and a policy's name the one they were made in, whose window
 * their members answer for (TRUSTED_TYPES.md § 3.3b).
 *
 * | object                   | record                         | made by                                 |
 * |--------------------------|--------------------------------|-----------------------------------------|
 * | a value                  | its kind and its text (string) | a policy's createX, the factory's empty |
 * |                          |                                | values                                  |
 * | a policy                 | its binding, its name and its  | createPolicy                            |
 * |                          | four callbacks                 |                                         |
 * | the factory              | its binding, its default       | the `trustedTypes` getter's first call  |
 * |                          | policy, its two empty values   | in its realm                            |
 * |                          | once read, the names taken     |                                         |
 * | TrustedHTMLParserOptions | none: its `runScripts`, a mark | createParserOptions                     |
 *
 * A record's strings and callbacks are traced by its class's gc_mark and
 * freed by its finalizer. The policies, values and options a member makes
 * are made in the window of the object it was called on, whichever window's
 * member it is, and what it throws in its own realm (LIBDOM.md § The
 * receiver's window). The binding a record names is not counted: a
 * cluster's bindings are freed together, after the engine and its objects
 * are, so a record never outlives it. */

static JSClassID value_slot, policy_slot, factory_slot, options_slot;
/* What an options object's opaque points at: its `runScripts`, false or
 * true. */
static int options_mark, options_run_mark;

typedef struct {
    DTrustedKind kind;
    JSValue text;
} DTrustedValue;

/* The policy's callbacks, by TrustedTypePolicyOptions' members. */
enum { CB_HTML, CB_PARSER_OPTIONS, CB_SCRIPT, CB_SCRIPT_URL, CB_COUNT };

typedef struct {
    os64_dom_t *owner;
    JSValue name;
    DSynchronousCallback callbacks[CB_COUNT]; /* captured.value JS_UNDEFINED where the options named none */
} DTrustedPolicy;

typedef struct {
    os64_dom_t *owner;
    JSValue default_policy;      /* JS_NULL until a policy named "default" is made */
    JSValue empty[2];            /* emptyHTML, emptyScript: JS_UNDEFINED until read */
    JSValue names;               /* a property a name taken, on no prototype; JS_UNDEFINED until one is */
} DTrustedFactory;

static const char *const kKindNames[] = {"TrustedHTML", "TrustedScript", "TrustedScriptURL"};

const char *d_trusted_kind_name(DTrustedKind kind)
{
    return kKindNames[kind];
}

/* ── The classes ───────────────────────────────────────────────────── */

static DTrustedValue *value_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&value_slot));
}

static void value_finalize(JSRuntime *rt, JSValue object)
{
    DTrustedValue *value = value_of(object);
    if (value == NULL) return;
    JS_FreeValueRT(rt, value->text);
    js_free_rt(rt, value);
}

static void value_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *visit)
{
    DTrustedValue *value = value_of(object);
    if (value != NULL) JS_MarkValue(rt, value->text, visit);
}

static DTrustedPolicy *policy_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&policy_slot));
}

static void policy_finalize(JSRuntime *rt, JSValue object)
{
    DTrustedPolicy *policy = policy_of(object);
    if (policy == NULL) return;
    JS_FreeValueRT(rt, policy->name);
    for (int i = 0; i < CB_COUNT; i++) d_synchronous_clear(rt, &policy->callbacks[i]);
    js_free_rt(rt, policy);
}

static void policy_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *visit)
{
    DTrustedPolicy *policy = policy_of(object);
    if (policy == NULL) return;
    JS_MarkValue(rt, policy->name, visit);
    for (int i = 0; i < CB_COUNT; i++) JS_MarkValue(rt, policy->callbacks[i].captured.value, visit);
}

static DTrustedFactory *factory_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&factory_slot));
}

static void factory_finalize(JSRuntime *rt, JSValue object)
{
    DTrustedFactory *factory = factory_of(object);
    if (factory == NULL) return;
    JS_FreeValueRT(rt, factory->default_policy);
    JS_FreeValueRT(rt, factory->empty[0]);
    JS_FreeValueRT(rt, factory->empty[1]);
    JS_FreeValueRT(rt, factory->names);
    js_free_rt(rt, factory);
}

static void factory_mark(JSRuntime *rt, JSValueConst object, JS_MarkFunc *visit)
{
    DTrustedFactory *factory = factory_of(object);
    if (factory == NULL) return;
    JS_MarkValue(rt, factory->default_policy, visit);
    JS_MarkValue(rt, factory->empty[0], visit);
    JS_MarkValue(rt, factory->empty[1], visit);
    JS_MarkValue(rt, factory->names, visit);
}

/* Each class once per runtime: a worker's runtime is its own. */
static int classes_register(os64_dom_t *dom)
{
    static const JSClassDef value_class = {.class_name = "TrustedValue", .finalizer = value_finalize,
                                           .gc_mark = value_mark};
    static const JSClassDef policy_class = {.class_name = "TrustedTypePolicy", .finalizer = policy_finalize,
                                            .gc_mark = policy_mark};
    static const JSClassDef factory_class = {.class_name = "TrustedTypePolicyFactory",
                                             .finalizer = factory_finalize, .gc_mark = factory_mark};
    static const JSClassDef options_class = {.class_name = "TrustedHTMLParserOptions"};
    struct { JSClassID *slot; const JSClassDef *def; } classes[] = {
        {&value_slot, &value_class}, {&policy_slot, &policy_class},
        {&factory_slot, &factory_class}, {&options_slot, &options_class},
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        JSClassID id = os64_js_class_id(classes[i].slot);
        if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, classes[i].def) < 0) return -1;
    }
    return 0;
}


/* An object of `slot`'s class over the family's prototype `name`, made in
 * `dom`'s realm, holding `record`. On a failure the record is the
 * caller's still. */
static JSValue object_new(os64_dom_t *dom, JSContext *ctx, const char *name, JSClassID *slot, void *record)
{
    ctx = d_receiver_realm(dom, ctx);
    JSValue prototype = d_family_prototype(dom, ctx, name);
    JSValue object = JS_IsException(prototype) ? JS_EXCEPTION
        : JS_NewObjectProtoClass(ctx, prototype, os64_js_class_id(slot));
    JS_FreeValue(ctx, prototype);
    if (!JS_IsException(object)) JS_SetOpaque(object, record);
    return object;
}

/* A value of `kind` holding `text` (taken), made in `dom`'s realm. */
static JSValue value_new(os64_dom_t *dom, JSContext *ctx, DTrustedKind kind, JSValue text)
{
    DTrustedValue *value = js_mallocz(ctx, sizeof(*value));
    if (value == NULL) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    value->kind = kind;
    value->text = text;
    JSValue object = object_new(dom, ctx, kKindNames[kind], &value_slot, value);
    if (JS_IsException(object)) {
        JS_FreeValue(ctx, text);
        js_free(ctx, value);
    }
    return object;
}

/* The brand alone: no property of the object is read, so nothing a page
 * put on it or on its prototype is heard. */
bool d_trusted_parser_options(JSValueConst value, bool *run)
{
    if (!JS_IsObject(value) || JS_GetClassID(value) != os64_js_class_id(&options_slot)) return false;
    if (run != NULL) *run = JS_GetOpaque(value, os64_js_class_id(&options_slot)) == &options_run_mark;
    return true;
}

/* ── What a sink and the engine read ───────────────────────────────── */

bool d_trusted_is(JSValueConst value, DTrustedKind kind)
{
    DTrustedValue *trusted = value_of(value);
    return trusted != NULL && trusted->kind == kind;
}

JSValue d_trusted_input(JSContext *ctx, JSValueConst value, DTrustedKind kind, const DTrustedSink *sink, bool *trusted)
{
    *trusted = d_trusted_is(value, kind);
    if (*trusted) return JS_DupValue(ctx, value_of(value)->text);
    DSinkEmpty word = sink != NULL ? sink->empty : D_EMPTY_NONE;
    bool empty = (word != D_EMPTY_NONE && JS_IsNull(value)) || (word == D_EMPTY_NULLISH && JS_IsUndefined(value));
    return empty ? JS_NewString(ctx, "") : JS_ToString(ctx, value);
}

/* The binding of the document that decides for a sink of `node`, or of
 * `dom`'s window with no node (TRUSTED_TYPES.md § 5.6). Converting an
 * argument runs the page's code, which may add a policy or move the node, so
 * this is read, and what it answers asked, after every argument's
 * conversion. */
static os64_dom_t *judge_of(os64_dom_t *dom, const os64_html_node_t *node)
{
    return node != NULL ? d_owner(dom, node) : dom;
}

JSValue d_trusted_text(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, JSValueConst value,
                       DTrustedKind kind, const DTrustedSink *sink)
{
    if (d_trusted_is(value, kind)) return JS_DupValue(ctx, value_of(value)->text);
    if (sink == NULL) return JS_DupValue(ctx, value);
    bool trusted;
    JSValue text = JS_IsString(value) ? JS_DupValue(ctx, value) : d_trusted_input(ctx, value, kind, sink, &trusted);
    return d_trusted_check(judge_of(dom, node), ctx, text, kind, sink);
}

/* Markup converted, `text`, taken: judged by `judge` with the options, or
 * with none to judge (`options` NULL) alone, then `out`. */
static bool markup_judged(os64_dom_t *dom, os64_dom_t *judge, JSContext *ctx, const DTrustedSink *sink, JSValue text,
                          bool trusted, DHtmlOptions *options, DString *out)
{
    if (d_trusted_asks(judge)) {
        if (options != NULL) text = d_trusted_markup_check(judge, ctx, text, trusted, sink, options);
        else if (!trusted) text = d_trusted_check(judge, ctx, text, D_TRUSTED_HTML, sink);
    }
    if (JS_IsException(text)) return false;
    bool converted = d_string(dom, ctx, text, out);
    JS_FreeValue(ctx, text);
    return converted;
}

bool d_trusted_markup(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, const DTrustedSink *sink,
                      int argc, JSValueConst *argv, DHtmlOptions *options, DString *out)
{
    bool trusted;
    JSValue text = d_trusted_input(ctx, argv[0], D_TRUSTED_HTML, sink, &trusted);
    if (JS_IsException(text)) return false;
    if (options->from != D_OPTIONS_NONE && d_html_options(ctx, sink->member, sink->interface, argc, argv, options) < 0) {
        JS_FreeValue(ctx, text);
        return false;
    }
    return markup_judged(dom, judge_of(dom, node), ctx, sink, text, trusted, options, out);
}

bool d_trusted_fragment(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, const DTrustedSink *sink,
                        JSValueConst value, DHtmlOptions *options, DString *out)
{
    bool trusted;
    JSValue text = d_trusted_input(ctx, value, D_TRUSTED_HTML, sink, &trusted);
    if (JS_IsException(text)) return false;
    os64_dom_t *judge = d_owner(dom, node);
    bool html = !node->xml_document && d_document_type(judge, d_node_document(judge, node)) == D_DOCUMENT_HTML;
    return markup_judged(dom, judge, ctx, sink, text, trusted, html ? options : NULL, out);
}

/* document.write's and writeln's arguments, one of them no TrustedHTML:
 * each converted, in order, and one check made of them joined. The string
 * to write in their place, or JS_UNDEFINED when the arguments are to be
 * written as they are: every one is trusted, or none is an object, whose
 * conversion could change the answer, and `judge`'s document asks
 * nothing. */
JSValue d_trusted_written(os64_dom_t *judge, JSContext *ctx, int argc, JSValueConst *argv, bool line)
{
    static const DTrustedSink kWrite = {"Document write", "Document", "write", D_SINK_CALL, D_EMPTY_NONE},
                              kWriteln = {"Document writeln", "Document", "writeln", D_SINK_CALL, D_EMPTY_NONE};
    bool all = true, objects = false;
    for (int i = 0; i < argc; i++) {
        bool trusted = d_trusted_is(argv[i], D_TRUSTED_HTML);
        all = all && trusted;
        objects = objects || (!trusted && JS_IsObject(argv[i]));
    }
    if (all || (!objects && !d_trusted_asks(judge))) return JS_UNDEFINED;
    char *joined = NULL;
    size_t length = 0;
    for (int i = 0; i < argc; i++) {
        bool trusted;
        JSValue text = d_trusted_input(ctx, argv[i], D_TRUSTED_HTML, &kWrite, &trusted);
        size_t more = 0;
        const char *bytes = JS_IsException(text) ? NULL : JS_ToCStringLen(ctx, &more, text);
        JS_FreeValue(ctx, text);
        char *grown = bytes != NULL ? js_realloc(ctx, joined, length + more + 1) : NULL;
        if (grown != NULL) {
            joined = grown;
            os64_memcpy(joined + length, bytes, more);
            length += more;
        }
        if (bytes != NULL) JS_FreeCString(ctx, bytes);
        if (grown == NULL) {
            js_free(ctx, joined);
            return JS_EXCEPTION;
        }
    }
    JSValue text = JS_NewStringLen(ctx, joined, length);
    js_free(ctx, joined);
    return d_trusted_check(judge, ctx, text, D_TRUSTED_HTML, line ? &kWriteln : &kWrite);
}

bool d_trusted_string(os64_dom_t *dom, const os64_html_node_t *node, JSContext *ctx, JSValueConst value,
                      DTrustedKind kind, const DTrustedSink *sink, DString *out)
{
    JSValue given = d_trusted_text(dom, node, ctx, value, kind, sink);
    if (JS_IsException(given)) return false;
    bool converted = d_string(dom, ctx, given, out);
    JS_FreeValue(ctx, given);
    return converted;
}

/* The engine's question (libjs patch 0071, CONTRACT.md): what source text
 * an object handed to eval or to the Function constructor stands for. A
 * TrustedScript's slot; anything else is "not mine". It reads, and runs
 * no script. */
static JSValue host_code(JSContext *ctx, JSValueConst object, void *opaque)
{
    (void)opaque;
    DTrustedValue *trusted = value_of(object);
    if (trusted != NULL && trusted->kind == D_TRUSTED_SCRIPT) return JS_DupValue(ctx, trusted->text);
    return JS_UNDEFINED;
}

/* ── Errors in Chrome's words ──────────────────────────────────────── */

/* A TypeError from member `op` of `interface`: under the V8 dialect with
 * Blink's prefix, otherwise the reason alone. */
JSValue d_failed_to(JSContext *ctx, const char *op, const char *interface, const char *reason)
{
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8) return JS_ThrowTypeError(ctx, "%s", reason);
    return JS_ThrowTypeError(ctx, "Failed to execute '%s' on '%s': %s", op, interface, reason);
}

static JSValue too_few(JSContext *ctx, const char *op, const char *interface, int needed, int argc)
{
    char reason[96];
    os64_snprintf(reason, sizeof(reason), "%d argument%s required, but only %d present.", needed,
                  needed == 1 ? "" : "s", argc);
    return d_failed_to(ctx, op, interface, reason);
}

/* ── The policy ────────────────────────────────────────────────────── */

/* TrustedTypePolicyOptions' members, in WebIDL's order. */
static const char *const kCallbackNames[CB_COUNT] = {
    "createHTML", "createParserOptions", "createScript", "createScriptURL"
};

/* The policy's `callback` called with `first`, then argv[1] onwards as
 * given, `this` undefined; a policy whose options named no such member is
 * refused in Chrome's words, and a callback that can run no more
 * (d_capture_retired) as d_synchronous_call refuses every one. */
static JSValue policy_call(os64_dom_t *dom, JSContext *ctx, DTrustedPolicy *policy, int callback, JSValueConst first, int argc,
                           JSValueConst *argv)
{
    const char *op = kCallbackNames[callback];
    if (JS_IsUndefined(policy->callbacks[callback].captured.value)) {
        const char *name = JS_ToCString(ctx, policy->name);
        if (name == NULL) return JS_EXCEPTION;
        char reason[256];
        os64_snprintf(reason, sizeof(reason), "Policy %s's TrustedTypePolicyOptions did not specify a '%s' member.",
                      name, op);
        JS_FreeCString(ctx, name);
        return d_failed_to(ctx, op, "TrustedTypePolicy", reason);
    }
    int count = argc > 1 ? argc : 1;
    JSValueConst *args = js_malloc(ctx, sizeof(JSValueConst) * (size_t)count);
    if (args == NULL) return JS_EXCEPTION;
    args[0] = first;
    for (int i = 1; i < argc; i++) args[i] = argv[i];
    JSValue answer = d_synchronous_call(dom, ctx, &policy->callbacks[callback], JS_UNDEFINED, count, args);
    js_free(ctx, (void *)args);
    return answer;
}

/* A callback's answer as its type has it: CreateScriptURLCallback's is a
 * USVString. */
static JSValue callback_text(os64_dom_t *dom, JSContext *ctx, DTrustedKind kind, JSValueConst answer)
{
    if (kind != D_TRUSTED_SCRIPT_URL) return JS_ToString(ctx, answer);
    DString scalar;
    if (!d_string_text(dom, ctx, answer, &scalar, true)) return JS_EXCEPTION;
    JSValue text = JS_NewStringLen(ctx, scalar.data, scalar.length);
    d_string_free(dom, &scalar);
    return text;
}

/* createHTML, createScript, createScriptURL (§ 2.3.3, "Create a Trusted
 * Type"): the input converted, the callback called with it and the other
 * arguments as given, and its answer converted, null and undefined giving
 * "" (the capture's `api` rows). The value is made only once everything
 * has passed, so a refusal changes nothing. */
static JSValue policy_create(os64_dom_t *dom, JSContext *ctx, DTrustedPolicy *policy, DTrustedKind kind,
                             int callback, int argc, JSValueConst *argv)
{
    if (argc < 1) return too_few(ctx, kCallbackNames[callback], "TrustedTypePolicy", 1, argc);
    JSValue input = JS_ToString(ctx, argv[0]);
    if (JS_IsException(input)) return input;
    JSValue answer = policy_call(dom, ctx, policy, callback, input, argc, argv);
    JS_FreeValue(ctx, input);
    if (JS_IsException(answer)) return answer;
    JSValue text = JS_IsUndefined(answer) || JS_IsNull(answer) ? JS_NewString(ctx, "")
                                                               : callback_text(dom, ctx, kind, answer);
    JS_FreeValue(ctx, answer);
    if (JS_IsException(text)) return text;
    return value_new(dom, ctx, kind, text);
}

/* createParserOptions(options, ...), Window only: SetHTMLUnsafeOptions in
 * and out, the other arguments handed on as given. Of that dictionary's
 * members yonder refuses `sanitizer` (d_html_options_value; DEBTS.md has
 * it), so one that converts holds `runScripts` alone: the callback is
 * handed a new dictionary with it, and its answer's, taken once, is all a
 * TrustedHTMLParserOptions keeps, as one of two marks. Given
 * or answered, an options object a policy made is a plain dictionary here,
 * its members read like any object's. A value that is no dictionary is
 * refused in createParserOptions' words (the one-off pages' capture). */
static int parser_options_value(JSContext *ctx, JSValueConst value, bool *run)
{
    if (!JS_IsUndefined(value) && !JS_IsNull(value) && !JS_IsObject(value)) {
        d_failed_to(ctx, "createParserOptions", "TrustedTypePolicy",
                    "The provided value is not of type 'SetHTMLUnsafeOptions'.");
        return -1;
    }
    return d_html_options_value(ctx, value, run);
}

/* `policy`'s createParserOptions called with a dictionary whose runScripts is
 * `run`, and `argv` from its second value on: what it answered. */
static JSValue parser_options_ask(os64_dom_t *dom, JSContext *ctx, DTrustedPolicy *policy, bool run, int argc,
                                  JSValueConst *argv)
{
    /* Web IDL makes what it hands a callback in the callback's realm. */
    JSValue given = JS_NewObject(d_object_realm(ctx, policy->callbacks[CB_PARSER_OPTIONS].captured.value));
    if (JS_IsException(given)) return given;
    if (JS_DefinePropertyValueStr(ctx, given, "runScripts", JS_NewBool(ctx, run), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, given);
        return JS_EXCEPTION;
    }
    JSValue answer = policy_call(dom, ctx, policy, CB_PARSER_OPTIONS, given, argc, argv);
    JS_FreeValue(ctx, given);
    return answer;
}

static JSValue policy_parser_options(os64_dom_t *dom, JSContext *ctx, DTrustedPolicy *policy, int argc,
                                     JSValueConst *argv)
{
    bool run;
    if (parser_options_value(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &run) < 0) return JS_EXCEPTION;
    JSValue answer = parser_options_ask(dom, ctx, policy, run, argc, argv);
    if (JS_IsException(answer)) return answer;
    int converted = parser_options_value(ctx, answer, &run);
    JS_FreeValue(ctx, answer);
    if (converted < 0) return JS_EXCEPTION;
    return object_new(dom, ctx, "TrustedHTMLParserOptions", &options_slot, run ? &options_run_mark : &options_mark);
}

/* What a default policy's answer failing to convert says before the error's
 * own message, when it is one of the engine's error objects: Blink names the
 * callback it was invoking (chrome_hand_enforce.txt, the `answer` rows). The
 * exception stays pending. */
static void invoke_prefix(JSContext *ctx, DTrustedKind kind)
{
    static const char *const kCallbacks[] = {"CreateHTMLCallback", "CreateScriptCallback", "CreateURLCallback"};
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8 || !d_exception_catchable(ctx)) return;
    JSValue error = JS_GetException(ctx);
    if (JS_IsError(ctx, error)) {
        JSAtom atom = JS_NewAtom(ctx, "message");
        JSPropertyDescriptor own;
        int found = atom == JS_ATOM_NULL ? -1 : JS_GetOwnProperty(ctx, &own, error, atom);
        if (found > 0) {
            const char *was = (own.flags & JS_PROP_GETSET) == 0 && JS_IsString(own.value)
                ? JS_ToCString(ctx, own.value) : NULL;
            char before[96];
            os64_snprintf(before, sizeof(before), "Failed to execute 'invoke' on '%s': ", kCallbacks[kind]);
            size_t lead = os64_strlen(before), length = was != NULL ? os64_strlen(was) : 0;
            char *text = was != NULL ? js_malloc(ctx, lead + length) : NULL;
            if (text != NULL) {
                os64_memcpy(text, before, lead);
                os64_memcpy(text + lead, was, length);
                JSValue longer = JS_NewStringLen(ctx, text, lead + length);
                if (!JS_IsException(longer))
                    (void)JS_DefinePropertyValue(ctx, error, atom, longer, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
                js_free(ctx, text);
            }
            if (was != NULL) JS_FreeCString(ctx, was);
            JS_FreeValue(ctx, own.value);
            JS_FreeValue(ctx, own.getter);
            JS_FreeValue(ctx, own.setter);
        }
        JS_FreeAtom(ctx, atom);
        /* The words are a nicety: with no memory for them the error is
         * thrown as it was. */
        if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    }
    JS_Throw(ctx, error);
}

/* The default policy of `dom`'s window, or NULL with `*how` saying what it
 * lacks for `callback`. */
static DTrustedPolicy *default_policy(os64_dom_t *dom, int callback, DTrustedDefault *how)
{
    DTrustedFactory *factory = dom->trusted_factory != NULL ? factory_of(dom->trusted_factory->value) : NULL;
    DTrustedPolicy *policy = factory != NULL ? policy_of(factory->default_policy) : NULL;
    *how = policy == NULL ? D_DEFAULT_NO_POLICY : D_DEFAULT_NO_CALLBACK;
    return policy == NULL || JS_IsUndefined(policy->callbacks[callback].captured.value) ? NULL : policy;
}

DTrustedDefault d_trusted_default_options(os64_dom_t *dom, JSContext *ctx, bool run, const char *sink,
                                          JSValue *answer)
{
    DTrustedDefault lacks;
    DTrustedPolicy *policy = default_policy(dom, CB_PARSER_OPTIONS, &lacks);
    if (policy == NULL) return lacks;
    JSValue held = JS_DupValue(ctx, factory_of(dom->trusted_factory->value)->default_policy);
    JSValue args[] = {JS_UNDEFINED, JS_NewString(ctx, "TrustedHTMLParserOptions"), JS_NewString(ctx, sink)};
    *answer = JS_IsException(args[1]) || JS_IsException(args[2]) ? JS_EXCEPTION
        : parser_options_ask(dom, ctx, policy, run, 3, (JSValueConst *)args);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, args[2]);
    JS_FreeValue(ctx, held);
    if (JS_IsException(*answer)) return D_DEFAULT_THREW;
    if (!JS_IsNull(*answer) && !JS_IsUndefined(*answer)) return D_DEFAULT_ANSWERED;
    *answer = JS_UNDEFINED;
    return D_DEFAULT_NULL;
}

DTrustedDefault d_trusted_default(os64_dom_t *dom, JSContext *ctx, DTrustedKind kind, JSValueConst text,
                                  const char *sink, JSValue *answer)
{
    static const int kCallbacks[] = {CB_HTML, CB_SCRIPT, CB_SCRIPT_URL};
    DTrustedDefault lacks;
    DTrustedPolicy *policy = default_policy(dom, kCallbacks[kind], &lacks);
    if (policy == NULL) return lacks;
    JSValue held = JS_DupValue(ctx, factory_of(dom->trusted_factory->value)->default_policy);
    JSValue args[] = {JS_UNDEFINED, JS_NewString(ctx, kKindNames[kind]), JS_NewString(ctx, sink)};
    JSValue given = JS_IsException(args[1]) || JS_IsException(args[2]) ? JS_EXCEPTION
        : policy_call(dom, ctx, policy, kCallbacks[kind], text, 3, (JSValueConst *)args);
    JS_FreeValue(ctx, args[1]);
    JS_FreeValue(ctx, args[2]);
    JS_FreeValue(ctx, held);
    if (JS_IsException(given)) return D_DEFAULT_THREW;
    if (JS_IsNull(given) || JS_IsUndefined(given)) return D_DEFAULT_NULL;
    *answer = callback_text(dom, ctx, kind, given);
    JS_FreeValue(ctx, given);
    if (!JS_IsException(*answer)) return D_DEFAULT_ANSWERED;
    invoke_prefix(ctx, kind);
    return D_DEFAULT_THREW;
}

/* ── The factory ───────────────────────────────────────────────────── */

static void policy_discard(JSContext *ctx, DTrustedPolicy *policy)
{
    JS_FreeValue(ctx, policy->name);
    for (int i = 0; i < CB_COUNT; i++) d_synchronous_clear(JS_GetRuntime(ctx), &policy->callbacks[i]);
    js_free(ctx, policy);
}

/* Whether a policy called `name` was made by this factory: 1, 0, or -1 with
 * an exception pending. A name is taken whether or not a policy was there
 * to limit names then (TRUSTED_TYPES.md § 5.4). */
static int name_taken(JSContext *ctx, const DTrustedFactory *factory, JSValueConst name)
{
    if (JS_IsUndefined(factory->names)) return 0;
    JSAtom atom = JS_ValueToAtom(ctx, name);
    if (atom == JS_ATOM_NULL) return -1;
    int taken = JS_HasProperty(ctx, factory->names, atom);
    JS_FreeAtom(ctx, atom);
    return taken;
}

static int name_take(JSContext *ctx, DTrustedFactory *factory, JSValueConst name)
{
    if (JS_IsUndefined(factory->names)) {
        JSValue names = JS_NewObjectProto(ctx, JS_NULL);
        if (JS_IsException(names)) return -1;
        factory->names = names;
    }
    JSAtom atom = JS_ValueToAtom(ctx, name);
    if (atom == JS_ATOM_NULL) return -1;
    int put = JS_DefinePropertyValue(ctx, factory->names, atom, JS_TRUE, JS_PROP_C_W_E);
    JS_FreeAtom(ctx, atom);
    return put < 0 ? -1 : 0;
}

/* Whether the document's policies, or the rule that there is one "default",
 * refuse a policy called `name`, the TypeError thrown; true with an
 * engine's failure too. `*is_default` says which name it is, the whole
 * string: "default" with a NUL and more after it is an ordinary name. */
static bool name_refused(os64_dom_t *dom, JSContext *ctx, DTrustedFactory *factory, JSValueConst name,
                         bool *is_default)
{
    int taken = name_taken(ctx, factory, name);
    size_t length = 0;
    const char *text = taken < 0 ? NULL : JS_ToCStringLen(ctx, &length, name);
    if (text == NULL) return true;
    *is_default = length == 7 && os64_memcmp(text, "default", 7) == 0;
    DTrustedName verdict = dom->policies == NULL ? D_NAME_ADMITTED
        : d_trusted_name(dom, ctx, text, length, taken != 0);
    if (verdict == D_NAME_ADMITTED && *is_default && !JS_IsNull(factory->default_policy)) verdict = D_NAME_TAKEN;
    if (verdict != D_NAME_ADMITTED) {
        char reason[256];
        os64_snprintf(reason, sizeof(reason),
                      verdict == D_NAME_TAKEN ? "Policy with name \"%s\" already exists." : "Policy \"%s\" disallowed.",
                      text);
        d_failed_to(ctx, "createPolicy", "TrustedTypePolicyFactory", reason);
    }
    JS_FreeCString(ctx, text);
    return verdict != D_NAME_ADMITTED;
}

/* createPolicy(policyName, policyOptions) (§ 2.3.2): the name converted,
 * then the options read in WebIDL's order, each callback member a function
 * or absent; then the document's policies are asked for the name and each
 * refusal's event queued; then the policy is made; only then is the name
 * taken, so a refusal anywhere before takes nothing. A window that has gone
 * (its iframe removed) makes no policy, whatever its name (the capture's
 * `gone` rows), and asks nothing; a second policy named "default" is
 * refused, 'allow-duplicates' or not. `dom` is the factory's binding. */
static JSValue factory_create_policy(os64_dom_t *dom, JSContext *ctx, DTrustedFactory *factory, int argc,
                                     JSValueConst *argv)
{
    static const char op[] = "createPolicy", interface[] = "TrustedTypePolicyFactory";
    if (argc < 1) return too_few(ctx, op, interface, 1, argc);
    DTrustedPolicy *policy = js_mallocz(ctx, sizeof(*policy));
    if (policy == NULL) return JS_EXCEPTION;
    policy->owner = dom;
    for (int i = 0; i < CB_COUNT; i++) policy->callbacks[i] = (DSynchronousCallback)D_SYNCHRONOUS_CALLBACK_INIT;
    policy->name = JS_ToString(ctx, argv[0]);
    bool failed = JS_IsException(policy->name);
    JSValueConst options = argc > 1 ? argv[1] : JS_UNDEFINED;
    if (!failed && !JS_IsUndefined(options) && !JS_IsNull(options) && !JS_IsObject(options)) {
        d_failed_to(ctx, op, interface, "The provided value is not of type 'TrustedTypePolicyOptions'.");
        failed = true;
    }
    for (int i = 0; !failed && JS_IsObject(options) && i < CB_COUNT; i++) {
        JSValue callback = d_dictionary_get(ctx, options, kCallbackNames[i]);
        if (JS_IsException(callback)) {
            failed = true;
        } else if (!JS_IsUndefined(callback) && !JS_IsFunction(ctx, callback)) {
            JS_FreeValue(ctx, callback);
            char reason[160];
            os64_snprintf(reason, sizeof(reason),
                          "Failed to read the '%s' property from 'TrustedTypePolicyOptions': The given value is "
                          "not a function.", kCallbackNames[i]);
            d_failed_to(ctx, op, interface, reason);
            failed = true;
        } else {
            failed = !JS_IsUndefined(callback) && !d_synchronous_capture(dom, ctx, callback, &policy->callbacks[i]);
            JS_FreeValue(ctx, callback);
        }
    }
    if (!failed && dom->realm != NULL && os64_js_realm_is_retired(dom->realm)) {
        d_error(ctx, "InvalidStateError",
                "Failed to execute 'createPolicy' on 'TrustedTypePolicyFactory': The document is detached.");
        failed = true;
    }
    bool is_default = false;
    if (!failed) failed = name_refused(dom, ctx, factory, policy->name, &is_default);
    JSValue object = failed ? JS_EXCEPTION : object_new(dom, ctx, "TrustedTypePolicy", &policy_slot, policy);
    if (JS_IsException(object)) {
        policy_discard(ctx, policy);
        return JS_EXCEPTION;
    }
    if (name_take(ctx, factory, policy->name) < 0) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    if (is_default) factory->default_policy = JS_DupValue(ctx, object);
    return object;
}

/* THE TYPE TABLE (TRUSTED_TYPES.md § 3.2): Chrome's, generated whole from
 * its getTypeMapping() by tools/gen_tt_types.py. */
typedef enum { D_TRUSTED_NS_HTML, D_TRUSTED_NS_SVG, D_TRUSTED_NS_ANY } DTrustedNs;
typedef struct {
    const char *element;
    DTrustedNs ns;
    const char *name;
    DTrustedKind kind;
} DTrustedRow;
#include "tt_types.inc"

static const char kHtmlNs[] = "http://www.w3.org/1999/xhtml", kSvgNs[] = "http://www.w3.org/2000/svg",
                  kMathNs[] = "http://www.w3.org/1998/Math/MathML", kXlinkNs[] = "http://www.w3.org/1999/xlink";

/* An element namespace as the table tells them apart. */
enum { NS_HTML, NS_SVG, NS_MATHML, NS_OTHER };

/* A name as a caller gave it, a string of any length and any bytes, and
 * whether ASCII upper case in it counts as lower. It is compared where it
 * lies, whole: a name longer than a row's, or one with a NUL in it, is
 * another name, and so matches no row for a name of its own, while the rows
 * for every element (`*`, and the handler attributes) never look at it. */
typedef struct {
    const char *text;
    size_t length;
    bool fold;
} DTypeName;

/* `name` against a table's string: below 0, 0 or above it, as os64_strcmp
 * orders them. */
static int name_order(DTypeName name, const char *row)
{
    for (size_t i = 0; i < name.length; i++) {
        unsigned char c = (unsigned char)name.text[i], r = (unsigned char)row[i];
        if (r == 0) return 1;
        if (name.fold && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c != r) return c < r ? -1 : 1;
    }
    return row[name.length] == 0 ? 0 : -1;
}

static bool name_is(DTypeName name, const char *row)
{
    return name_order(name, row) == 0;
}

/* Whether `name` is one of the event-handler attributes Chrome knows (D5),
 * by halving the generated list, which is sorted. */
static bool is_handler(DTypeName name)
{
    size_t low = 0, high = sizeof(kTrustedHandlers) / sizeof(kTrustedHandlers[0]);
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = name_order(name, kTrustedHandlers[middle]);
        if (order == 0) return true;
        if (order < 0) high = middle;
        else low = middle + 1;
    }
    return false;
}

/* The arguments of getAttributeType and getPropertyType, converted in
 * order: the tag and the name, then the optional nullable namespaces.
 * A namespace that is absent, undefined, null or "" is NULL in `text`:
 * the specification reads all four as the HTML namespace for an element
 * and as no namespace for an attribute. */
typedef struct {
    const char *text[4];
    size_t length[4];
} DTypeArgs;

static void type_args_free(JSContext *ctx, DTypeArgs *args)
{
    for (int i = 0; i < 4; i++)
        if (args->text[i] != NULL) JS_FreeCString(ctx, args->text[i]);
}

static int type_args(JSContext *ctx, int argc, JSValueConst *argv, int count, DTypeArgs *args)
{
    os64_memset(args, 0, sizeof(*args));
    for (int i = 0; i < count; i++) {
        if (i >= 2 && (i >= argc || JS_IsUndefined(argv[i]) || JS_IsNull(argv[i]))) continue;
        args->text[i] = JS_ToCStringLen(ctx, &args->length[i], argv[i]);
        if (args->text[i] == NULL) {
            type_args_free(ctx, args);
            return -1;
        }
        if (i >= 2 && args->length[i] == 0) {
            JS_FreeCString(ctx, args->text[i]);
            args->text[i] = NULL;
        }
    }
    return 0;
}

/* Argument `i` as a name; `text` is NULL for a namespace not given. */
static DTypeName type_arg(const DTypeArgs *args, int i, bool fold)
{
    return (DTypeName){args->text[i], args->length[i], fold};
}

static int element_ns(DTypeName ns)
{
    if (ns.text == NULL || name_is(ns, kHtmlNs)) return NS_HTML;
    if (name_is(ns, kSvgNs)) return NS_SVG;
    return name_is(ns, kMathNs) ? NS_MATHML : NS_OTHER;
}

static bool row_ns(DTrustedNs row, int ns)
{
    return row == D_TRUSTED_NS_ANY || (row == D_TRUSTED_NS_HTML && ns == NS_HTML) ||
           (row == D_TRUSTED_NS_SVG && ns == NS_SVG);
}

static JSValue kind_name(JSContext *ctx, DTrustedKind kind)
{
    return JS_NewString(ctx, kKindNames[kind]);
}

/* The kind an attribute takes (§ 2.3.2's "get Trusted Type data for
 * attribute"), or -1: `tag` and `name` folded as their caller folds them,
 * `attr_ns` with no text for no namespace. With no attribute namespace an
 * event-handler attribute of an HTML, SVG or MathML element is a
 * TrustedScript: the capture answers it for an element in no namespace
 * given (the HTML namespace) and null for one in another namespace, whose
 * element has no event handlers. Then the table's rows; an SVG script's
 * `href` also in XLink's namespace. */
static int attribute_kind(DTypeName tag, int ns, DTypeName attr_ns, DTypeName name)
{
    if (attr_ns.text == NULL && ns != NS_OTHER && is_handler(name)) return D_TRUSTED_SCRIPT;
    for (size_t i = 0; i < sizeof(kTrustedAttributes) / sizeof(kTrustedAttributes[0]); i++) {
        const DTrustedRow *row = &kTrustedAttributes[i];
        if (name_is(tag, row->element) && row_ns(row->ns, ns) && name_is(name, row->name) &&
            (attr_ns.text == NULL || (row->ns == D_TRUSTED_NS_SVG && name_is(attr_ns, kXlinkNs))))
            return row->kind;
    }
    return -1;
}

/* getAttributeType(tagName, attribute, elementNs, attrNs): the names
 * compared without ASCII case; anything attribute_kind names no kind for
 * is null. */
static JSValue get_attribute_type(JSContext *ctx, int argc, JSValueConst *argv)
{
    if (argc < 2) return too_few(ctx, "getAttributeType", "TrustedTypePolicyFactory", 2, argc);
    DTypeArgs args;
    if (type_args(ctx, argc, argv, 4, &args) < 0) return JS_EXCEPTION;
    int kind = attribute_kind(type_arg(&args, 0, true), element_ns(type_arg(&args, 2, false)),
                              type_arg(&args, 3, false), type_arg(&args, 1, true));
    type_args_free(ctx, &args);
    return kind < 0 ? JS_NULL : kind_name(ctx, (DTrustedKind)kind);
}

/* The kind the attribute `name` in namespace `attr_ns` (NULL for none) of
 * `element` takes, or -1, and in `sink` Chrome's name for it as a sink:
 * `Element onclick` for a handler, the element's own interface for the
 * table's rows. The names are compared as they are stored: a caller whose
 * member folds one has folded it. */
static int attribute_sink(const os64_html_node_t *element, const char *attr_ns, const char *name, char *sink,
                          size_t cap)
{
    int ns = element->ns == OS64_HTML_NS_HTML ? NS_HTML : element->ns == OS64_HTML_NS_SVG ? NS_SVG
           : element->ns == OS64_HTML_NS_MATHML ? NS_MATHML : NS_OTHER;
    DTypeName tag = {element->name, os64_strlen(element->name), false};
    DTypeName space = {attr_ns, attr_ns != NULL ? os64_strlen(attr_ns) : 0, false};
    DTypeName attribute = {name, os64_strlen(name), false};
    int kind = attribute_kind(tag, ns, space, attribute);
    if (kind < 0) return -1;
    const char *interface = kind == D_TRUSTED_SCRIPT ? "Element" : ns == NS_SVG ? "SVGScriptElement"
        : element->tag == OS64_HTML_TAG_SCRIPT ? "HTMLScriptElement" : element->tag == OS64_HTML_TAG_IFRAME
        ? "HTMLIFrameElement" : element->tag == OS64_HTML_TAG_OBJECT ? "HTMLObjectElement" : "HTMLEmbedElement";
    os64_snprintf(sink, cap, "%s %s", interface, name);
    return kind;
}

/* setAttribute's and setAttributeNS's value is (TrustedType or DOMString),
 * so while nothing is asked a trusted value of any kind is its kept text,
 * whatever the attribute, and its toString is never called (Chrome 159: the
 * strings page of tools/tt_captures). Where the document asks, one of the
 * attribute's own kind passes and any other value is a string judged. The
 * element's document is read once the value is a string (judge_of). */
JSValue d_trusted_attribute_text(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                                 const char *attr_ns, const char *name, JSValueConst value, const DTrustedSink *by)
{
    DTrustedValue *trusted = value_of(value);
    JSValue text = trusted != NULL ? JS_DupValue(ctx, trusted->text) : JS_ToString(ctx, value);
    os64_dom_t *judge = judge_of(dom, element);
    if (JS_IsException(text) || !d_trusted_asks(judge)) return text;
    char name_of[80];
    int kind = attribute_sink(element, attr_ns, name, name_of, sizeof(name_of));
    if (kind < 0 || (trusted != NULL && (int)trusted->kind == kind)) return text;
    DTrustedSink sink = *by;
    sink.name = name_of;
    return d_trusted_check(judge, ctx, text, (DTrustedKind)kind, &sink);
}

/* getPropertyType(tagName, property, elementNs) (§ 2.3.2): the tag
 * compared without ASCII case and the property exactly (the capture:
 * "script SRC" is null), the `*` rows serving every element. */
static JSValue get_property_type(JSContext *ctx, int argc, JSValueConst *argv)
{
    if (argc < 2) return too_few(ctx, "getPropertyType", "TrustedTypePolicyFactory", 2, argc);
    DTypeArgs args;
    if (type_args(ctx, argc, argv, 3, &args) < 0) return JS_EXCEPTION;
    DTypeName tag = type_arg(&args, 0, true), name = type_arg(&args, 1, false);
    int ns = element_ns(type_arg(&args, 2, false));
    JSValue answer = JS_NULL;
    for (size_t i = 0; JS_IsNull(answer) && i < sizeof(kTrustedProperties) / sizeof(kTrustedProperties[0]); i++) {
        const DTrustedRow *row = &kTrustedProperties[i];
        if ((os64_streq(row->element, "*") || name_is(tag, row->element)) && row_ns(row->ns, ns) &&
            name_is(name, row->name))
            answer = kind_name(ctx, row->kind);
    }
    type_args_free(ctx, &args);
    return answer;
}

/* getTypeMapping(ns) (D1): a new object every call, from Chrome's text,
 * with no namespace or ""; null for any other. Its objects are the
 * member's realm's, as Chrome's are, whichever window's factory is asked. */
static JSValue get_type_mapping(JSContext *ctx, int argc, JSValueConst *argv)
{
    if (argc > 0 && !JS_IsUndefined(argv[0])) {
        size_t length;
        const char *ns = JS_ToCStringLen(ctx, &length, argv[0]);
        if (ns == NULL) return JS_EXCEPTION;
        JS_FreeCString(ctx, ns);
        if (length > 0) return JS_NULL;
    }
    return JS_ParseJSON(ctx, kTrustedMapping, sizeof(kTrustedMapping) - 1, "<getTypeMapping>");
}

/* ── The members ───────────────────────────────────────────────────── */

JSValue d_trusted_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    int member = magic & ((1 << D_TRUSTED_KIND_SHIFT) - 1);
    DTrustedKind kind = (DTrustedKind)(magic >> D_TRUSTED_KIND_SHIFT);
    switch (member) {
    case D_TRUSTED_M_TO_JSON:
    case D_TRUSTED_M_TO_STRING: {
        DTrustedValue *value = value_of(self);
        if (value == NULL || value->kind != kind) return d_throw_receiver(ctx, "Illegal invocation");
        return JS_DupValue(ctx, value->text);
    }
    case D_TRUSTED_M_NAME:
    case D_TRUSTED_M_CREATE_HTML:
    case D_TRUSTED_M_CREATE_SCRIPT:
    case D_TRUSTED_M_CREATE_SCRIPT_URL:
    case D_TRUSTED_M_CREATE_PARSER_OPTIONS: {
        DTrustedPolicy *policy = policy_of(self);
        if (policy == NULL) return d_throw_receiver(ctx, "Illegal invocation");
        if (member == D_TRUSTED_M_NAME) return JS_DupValue(ctx, policy->name);
        if ((dom = d_receiver_admit(dom, ctx, policy->owner, "Illegal invocation")) == NULL) return JS_EXCEPTION;
        if (member == D_TRUSTED_M_CREATE_HTML)
            return policy_create(dom, ctx, policy, D_TRUSTED_HTML, CB_HTML, argc, argv);
        if (member == D_TRUSTED_M_CREATE_SCRIPT)
            return policy_create(dom, ctx, policy, D_TRUSTED_SCRIPT, CB_SCRIPT, argc, argv);
        if (member == D_TRUSTED_M_CREATE_SCRIPT_URL)
            return policy_create(dom, ctx, policy, D_TRUSTED_SCRIPT_URL, CB_SCRIPT_URL, argc, argv);
        return policy_parser_options(dom, ctx, policy, argc, argv);
    }
    default:
        break;
    }
    DTrustedFactory *factory = factory_of(self);
    if (factory == NULL) return d_throw_receiver(ctx, "Illegal invocation");
    switch (member) {
    case D_TRUSTED_M_EMPTY_HTML:
    case D_TRUSTED_M_EMPTY_SCRIPT: {
        int which = member == D_TRUSTED_M_EMPTY_HTML ? 0 : 1;
        if ((dom = d_receiver_admit(dom, ctx, factory->owner, "Illegal invocation")) == NULL) return JS_EXCEPTION;
        if (JS_IsUndefined(factory->empty[which])) {
            JSValue text = JS_NewString(ctx, "");
            JSValue made = JS_IsException(text) ? text
                : value_new(dom, ctx, which == 0 ? D_TRUSTED_HTML : D_TRUSTED_SCRIPT, text);
            if (JS_IsException(made)) return made;
            factory->empty[which] = made;
        }
        return JS_DupValue(ctx, factory->empty[which]);
    }
    case D_TRUSTED_M_DEFAULT_POLICY: return JS_DupValue(ctx, factory->default_policy);
    case D_TRUSTED_M_CREATE_POLICY:
        if ((dom = d_receiver_admit(dom, ctx, factory->owner, "Illegal invocation")) == NULL) return JS_EXCEPTION;
        return factory_create_policy(dom, ctx, factory, argc, argv);
    case D_TRUSTED_M_GET_ATTRIBUTE_TYPE: return get_attribute_type(ctx, argc, argv);
    case D_TRUSTED_M_GET_PROPERTY_TYPE: return get_property_type(ctx, argc, argv);
    case D_TRUSTED_M_GET_TYPE_MAPPING: return get_type_mapping(ctx, argc, argv);
    case D_TRUSTED_M_IS_HTML:
    case D_TRUSTED_M_IS_SCRIPT:
    case D_TRUSTED_M_IS_SCRIPT_URL: {
        static const char *const ops[] = {"isHTML", "isScript", "isScriptURL"};
        int asked = member - D_TRUSTED_M_IS_HTML;
        if (argc < 1) return too_few(ctx, ops[asked], "TrustedTypePolicyFactory", 1, argc);
        DTrustedValue *value = value_of(argv[0]);
        return JS_NewBool(ctx, value != NULL && (int)value->kind == asked);
    }
    default:
        return JS_ThrowInternalError(ctx, "an unknown Trusted Types member");
    }
}

/* ── trustedTypes ──────────────────────────────────────────────────── */

/* The `trustedTypes` getter (TRUSTED_TYPES.md § 3.3): the realm's factory,
 * made by the first call, which makes the family. Called on another window
 * of the agent it answers that window's, made there in that window's
 * realm (d_member_callback finds the window and holds the caller to it).
 * A worker's is called on its global. A window whose binding is closed
 * answers undefined, its values released at the drain; one whose realm is
 * retired makes nothing more, and answers undefined if it had made no
 * factory, as a family's name it never touched does there. */
static JSValue trusted_types_get(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (d_is_worker(dom) && !JS_IsUndefined(self) && !JS_IsNull(self) && !d_same_object(self, dom->window))
        return d_throw_receiver(ctx, "Expected a WorkerGlobalScope");
    if (dom->closed) return JS_UNDEFINED;
    if (dom->trusted_factory != NULL) return JS_DupValue(ctx, dom->trusted_factory->value);
    if (dom->realm != NULL && os64_js_realm_is_retired(dom->realm)) return JS_UNDEFINED;
    JSContext *own = d_receiver_realm(dom, ctx);
    if (d_family_make(dom, own, D_FAMILY_TRUSTED_TYPES) < 0) return JS_EXCEPTION;
    DTrustedFactory *factory = js_mallocz(own, sizeof(*factory));
    if (factory == NULL) return JS_EXCEPTION;
    factory->owner = dom;
    factory->default_policy = JS_NULL;
    factory->empty[0] = factory->empty[1] = factory->names = JS_UNDEFINED;
    JSValue object = object_new(dom, own, "TrustedTypePolicyFactory", &factory_slot, factory);
    if (JS_IsException(object)) {
        js_free(own, factory);
        return object;
    }
    dom->trusted_factory = d_retain(dom, own, object);
    if (dom->trusted_factory == NULL) return JS_EXCEPTION;
    return JS_DupValue(ctx, dom->trusted_factory->value);
}

/* The Modern Web's row: the classes on this runtime, the engine's eval
 * hooks (the same callbacks for every binding of a runtime, so setting them
 * again changes nothing), and the getter: the window's own property, or a
 * worker's, which d_worker_scope_settle moves to WorkerGlobalScope's
 * prototype. */
int d_trusted_types_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (classes_register(dom) < 0) return -1;
    JS_SetHostCodeForEval(dom->engine, host_code, NULL);
    JS_SetHostCanCompile(dom->engine, d_trusted_compile, NULL);
    /* Taken before a page's script can replace the global. */
    dom->eval_error_ctor = d_retain(dom, ctx, JS_GetPropertyStr(ctx, global, "EvalError"));
    if (dom->eval_error_ctor == NULL) return -1;
    return d_accessor(dom, ctx, global, "trustedTypes", trusted_types_get, 0, false);
}
