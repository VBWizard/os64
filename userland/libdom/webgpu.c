#include "internal.h"
#include <os64/fmt.h>
#include <os64/lock.h>

/* WEBGPU WITH NO ADAPTER (docs/design/pending/WEBGPU.md; the W3C WebGPU
 * specification, to Chrome 159's behaviour where the two differ). There is
 * no GPU here for a page to use, and this is what a browser on such a
 * machine has: the interfaces, `navigator.gpu`, a requestAdapter() that
 * answers null, and a canvas context that can never be configured. Nothing
 * here draws, and no page can reach an adapter, a device or anything made
 * from one, so those interfaces' members have no body: families.c refuses
 * each as a call on what is not its object.
 *
 * The interfaces are the WebGPU family (families.c), made at the first
 * touch of a name, of navigator.gpu or of a canvas's context: whole in a
 * secure context, and the context's interface alone in any other, where
 * nothing else can be reached. The objects a page can hold:
 *
 * | object              | its opaque                   | made by                          |
 * |---------------------|------------------------------|----------------------------------|
 * | the GPU             | its binding                  | navigator.gpu's first read       |
 * | WGSLLanguageFeatures| its binding                  | gpu.wgslLanguageFeatures' first  |
 * |                     |                              | read                             |
 * | that set's iterator | a step of kSteps, static     | keys, values, entries            |
 * | a GPUError          | its message, a string        | its interface's constructor      |
 * | a GPUPipelineError  | a DOMException (exception.c) | its constructor                  |
 * | a GPUCanvasContext  | its canvas's record, which   | getContext('webgpu')             |
 * |                     | keeps it (VIEWS)             |                                  |
 *
 * An opaque that names a binding or a record does not count it: a
 * cluster's bindings are freed together, after the engine and its objects
 * are. A member called on another window's object answers for that window,
 * and what it makes is made there (LIBDOM.md § The receiver's window). */

static JSClassID gpu_slot, features_slot, iterator_slot, error_slot, context_slot;

/* ── Errors in Chrome's words ──────────────────────────────────────── */

JSValue d_failed_construct(JSContext *ctx, const char *interface, const char *reason)
{
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8) return JS_ThrowTypeError(ctx, "%s", reason);
    return JS_ThrowTypeError(ctx, "Failed to construct '%s': %s", interface, reason);
}

/* The operation a dictionary is converted for, as the start of a message:
 * "Failed to execute 'op' on 'interface': ", or "Failed to construct
 * 'interface': " with no `op`; nothing, for an agent whose engine's words
 * are not V8's. */
typedef struct {
    const char *op, *interface, *dictionary;
} DAsked;
#define ASKED_BYTES 96

static void asked_words(JSContext *ctx, const DAsked *asked, char out[ASKED_BYTES])
{
    if (JS_GetErrorDialect(ctx) != JS_ERROR_DIALECT_V8) out[0] = '\0';
    else if (asked->op == NULL) os64_snprintf(out, ASKED_BYTES, "Failed to construct '%s': ", asked->interface);
    else os64_snprintf(out, ASKED_BYTES, "Failed to execute '%s' on '%s': ", asked->op, asked->interface);
}

static JSValue refused(JSContext *ctx, const DAsked *asked, const char *reason)
{
    return asked->op == NULL ? d_failed_construct(ctx, asked->interface, reason)
                             : d_failed_to(ctx, asked->op, asked->interface, reason);
}

static JSValue member_refused(JSContext *ctx, const DAsked *asked, const char *member, const char *why)
{
    char reason[192];
    os64_snprintf(reason, sizeof(reason), "Failed to read the '%s' property from '%s': %s", member, asked->dictionary,
                  why);
    return refused(ctx, asked, reason);
}

static JSValue not_of_type(JSContext *ctx, const DAsked *asked)
{
    char reason[96];
    os64_snprintf(reason, sizeof(reason), "The provided value is not of type '%s'.", asked->dictionary);
    return refused(ctx, asked, reason);
}

static JSValue too_few(JSContext *ctx, const DAsked *asked, int needed, int argc)
{
    char reason[96];
    os64_snprintf(reason, sizeof(reason), "%d argument%s required, but only %d present.", needed,
                  needed == 1 ? "" : "s", argc);
    return refused(ctx, asked, reason);
}

/* ── Dictionaries ──────────────────────────────────────────────────── */

/* The enum values a member may have, ending in NULL. */
static const char *const kColorSpaces[] = {"srgb", "display-p3", NULL};
static const char *const kPixelFormats[] = {"unorm8", "float16", NULL};
static const char *const kCanvasPower[] = {"default", "low-power", "high-performance", NULL};
static const char *const kReadFrequently[] = {"true", "false", "undefined", NULL};
static const char *const kAlphaModes[] = {"opaque", "premultiplied", NULL};
static const char *const kAdapterPower[] = {"low-power", "high-performance", NULL};
static const char *const kPipelineReasons[] = {"validation", "internal", NULL};

/* A dictionary member of an enum type, `value` taken: which of `words` it
 * is, or -1 with the refusal pending. */
static int enum_value(JSContext *ctx, const DAsked *asked, const char *member, const char *type,
                      const char *const *words, JSValue value)
{
    size_t length = 0;
    const char *text = JS_ToCStringLen(ctx, &length, value);
    JS_FreeValue(ctx, value);
    if (text == NULL) return -1;
    int found = -1;
    for (int i = 0; words[i] != NULL && found < 0; i++)
        if (os64_strlen(words[i]) == length && os64_memcmp(words[i], text, length) == 0) found = i;
    if (found < 0) {
        char failed[ASKED_BYTES];
        asked_words(ctx, asked, failed);
        d_throw_enum(ctx, failed, member, asked->dictionary, type, text, length);
    }
    JS_FreeCString(ctx, text);
    return found;
}

/* A member no answer here depends on, read and converted as its type is,
 * because a page can see both: a boolean (`type` NULL), or an enum's word.
 * -1 with an exception pending. */
static int member_read(JSContext *ctx, const DAsked *asked, JSValueConst dictionary, const char *member,
                       const char *type, const char *const *words)
{
    JSValue value = d_dictionary_get(ctx, dictionary, member);
    if (JS_IsException(value)) return -1;
    if (JS_IsUndefined(value)) return 0;
    if (type != NULL) return enum_value(ctx, asked, member, type, words, value) < 0 ? -1 : 0;
    int boolean = JS_ToBool(ctx, value);
    JS_FreeValue(ctx, value);
    return boolean < 0 ? -1 : 0;
}

/* ── The classes ───────────────────────────────────────────────────── */

typedef struct {
    JSValue message;
} DGpuError;

static void error_finalize(JSRuntime *rt, JSValue object)
{
    DGpuError *error = JS_GetOpaque(object, os64_js_class_id(&error_slot));
    if (error == NULL) return;
    JS_FreeValueRT(rt, error->message);
    js_free_rt(rt, error);
}

/* The context's own record (more->canvas_gpu) holds the canvas's wrapper
 * (VIEWS), as a 2D context's does. */
static void context_finalize(JSRuntime *rt, JSValue value)
{
    const DValue *e = JS_GetOpaque(value, os64_js_class_id(&context_slot));
    if (e != NULL) d_view_release(rt, e->more->canvas_gpu);
    JS_SetOpaque(value, NULL);
}

static void context_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const DValue *e = JS_GetOpaque(value, os64_js_class_id(&context_slot));
    if (e != NULL) d_view_mark(rt, e->more->canvas_gpu, mark);
}

/* Each class once per runtime: a worker's runtime is its own. */
static int classes_register(os64_dom_t *dom)
{
    static const JSClassDef gpu_class = {.class_name = "GPU"};
    static const JSClassDef features_class = {.class_name = "WGSLLanguageFeatures"};
    static const JSClassDef iterator_class = {.class_name = "WGSLLanguageFeatures Iterator"};
    static const JSClassDef error_class = {.class_name = "GPUError", .finalizer = error_finalize};
    static const JSClassDef context_class = {.class_name = "GPUCanvasContext", .finalizer = context_finalize,
                                             .gc_mark = context_mark};
    const struct { JSClassID *slot; const JSClassDef *def; } classes[] = {
        {&gpu_slot, &gpu_class}, {&features_slot, &features_class}, {&iterator_slot, &iterator_class},
        {&error_slot, &error_class}, {&context_slot, &context_class},
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        JSClassID id = os64_js_class_id(classes[i].slot);
        if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, classes[i].def) < 0) return -1;
    }
    return 0;
}

/* An object of `slot`'s class over the family's prototype `name`, made in
 * `owner`'s realm. */
static JSValue object_new(os64_dom_t *owner, JSContext *ctx, const char *name, JSClassID *slot, void *opaque)
{
    ctx = d_receiver_realm(owner, ctx);
    if (d_family_make(owner, ctx, D_FAMILY_WEBGPU) < 0) return JS_EXCEPTION;
    JSValue prototype = d_family_prototype(owner, ctx, name);
    JSValue object = JS_IsException(prototype) ? JS_EXCEPTION
        : JS_NewObjectProtoClass(ctx, prototype, os64_js_class_id(slot));
    JS_FreeValue(ctx, prototype);
    if (!JS_IsException(object)) JS_SetOpaque(object, opaque);
    return object;
}

/* An object a binding has one of, made at the first ask and held. */
static JSValue object_once(os64_dom_t *owner, JSContext *ctx, DValue **held, const char *name, JSClassID *slot)
{
    if (*held == NULL) {
        JSContext *own = d_receiver_realm(owner, ctx);
        *held = d_retain(owner, own, object_new(owner, own, name, slot, owner));
        if (*held == NULL) return JS_EXCEPTION;
    }
    return JS_DupValue(ctx, (*held)->value);
}

/* ── WGSLLanguageFeatures ──────────────────────────────────────────── */

/* The language features Chrome 159 reports, in the order its window lists
 * them (tools/gpu_captures/chrome159_webgpu.txt); its worker lists the same
 * names in an order of its own, and this one serves both. They describe
 * the shading language a browser compiles, not a machine: Chrome with no
 * adapter lists them all. DIVERGENCES.md has why they are listed where no
 * shader can be compiled. */
static const char *const kFeatures[] = {
    "packed_4x8_integer_dot_product", "subgroup_uniformity", "immediate_address_space", "linear_indexing",
    "subgroup_id", "readonly_and_readwrite_storage_textures", "swizzle_assignment", "unrestricted_pointer_parameters",
    "buffer_view", "pointer_composite_access", "texture_and_sampler_let", "texture_formats_tier1",
    "uniform_buffer_standard_layout",
};
#define FEATURES ((int)(sizeof(kFeatures) / sizeof(kFeatures[0])))

/* An iterator's state is where its opaque points: a kind's row, at the
 * feature it gives next, or at the end. The set never changes, so an
 * iterator needs no record. */
enum { ITERATE_KEYS, ITERATE_ENTRIES, ITERATE_KINDS };
static const char kSteps[ITERATE_KINDS][FEATURES + 1];

static JSValue iterator_next(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    const char *step = JS_GetOpaque(self, os64_js_class_id(&iterator_slot));
    if (step == NULL) return d_throw_receiver(ctx, "Illegal invocation");
    size_t at = (size_t)(step - &kSteps[0][0]);
    size_t kind = at / (FEATURES + 1), index = at % (FEATURES + 1);
    if (index == FEATURES) return d_iterator_result(ctx, JS_UNDEFINED, true);
    JSValue name = JS_NewString(ctx, kFeatures[index]);
    JSValue value = name;
    if (kind == ITERATE_ENTRIES && !JS_IsException(name)) {
        value = JS_NewArray(ctx);
        if (JS_IsException(value) ||
            JS_DefinePropertyValueUint32(ctx, value, 0, JS_DupValue(ctx, name), JS_PROP_C_W_E) < 0 ||
            JS_DefinePropertyValueUint32(ctx, value, 1, JS_DupValue(ctx, name), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, value);
            value = JS_EXCEPTION;
        }
        JS_FreeValue(ctx, name);
    }
    JSValue result = d_iterator_result(ctx, value, false);
    if (!JS_IsException(result)) JS_SetOpaque(self, (void *)(step + 1));
    return result;
}

/* The engine's class of a Set's iterators, whose prototype a WebIDL set's
 * iterators inherit (WebIDL § 3.7.12.2; Chrome's do, by the capture). The
 * engine gives its built-in classes the same numbers in every runtime but
 * names this one nowhere, so it is found by its prototype's toStringTag, at
 * the first install, before a page could change one. Bindings install on
 * several threads (a worker's), so it is published under a lock. */
static JSClassID s_set_iterator;
static os64_lock_t s_set_iterator_lock = OS64_LOCK_INIT;
#define ENGINE_CLASSES 256

static JSClassID set_iterator_class(void)
{
    os64_lock_acquire(&s_set_iterator_lock);
    JSClassID id = s_set_iterator;
    os64_lock_release(&s_set_iterator_lock);
    return id;
}

static int set_iterator_learn(os64_dom_t *dom, JSContext *ctx)
{
    if (set_iterator_class() != 0) return 0;
    JSClassID found = 0;
    for (JSClassID id = 1; id < ENGINE_CLASSES && found == 0; id++) {
        if (!JS_IsRegisteredClass(dom->engine, id)) continue;
        JSValue prototype = JS_GetClassProto(ctx, id);
        JSPropertyDescriptor tag;
        if (JS_IsObject(prototype) && JS_GetOwnProperty(ctx, &tag, prototype, dom->family_tag) > 0) {
            const char *text = JS_IsString(tag.value) ? JS_ToCString(ctx, tag.value) : NULL;
            if (text != NULL && os64_streq(text, "Set Iterator")) found = id;
            if (text != NULL) JS_FreeCString(ctx, text);
            JS_FreeValue(ctx, tag.value);
            JS_FreeValue(ctx, tag.getter);
            JS_FreeValue(ctx, tag.setter);
        }
        JS_FreeValue(ctx, prototype);
        if (JS_HasException(ctx)) return -1;
    }
    if (found == 0) {
        JS_ThrowInternalError(ctx, "The engine has no Set iterator class");
        return -1;
    }
    os64_lock_acquire(&s_set_iterator_lock);
    s_set_iterator = found;
    os64_lock_release(&s_set_iterator_lock);
    return 0;
}

/* The prototype `owner`'s feature iterators share, made with the first.
 * Page code has run by then, so its tag's key is the one the install read,
 * not whatever `Symbol` is now. */
static int iterator_prototype(os64_dom_t *owner, JSContext *ctx)
{
    if (owner->gpu_iterator != NULL) return 0;
    JSValue parent = JS_GetClassProto(ctx, set_iterator_class());
    JSValue prototype = JS_NewObjectProto(ctx, parent);
    JS_FreeValue(ctx, parent);
    if (JS_IsException(prototype)) return -1;
    JSValue tag = JS_NewString(ctx, "WGSLLanguageFeatures Iterator");
    if (JS_IsException(tag) ||
        JS_DefinePropertyValue(ctx, prototype, owner->family_tag, tag, JS_PROP_CONFIGURABLE) < 0 ||
        d_iterator_next(owner, ctx, prototype, iterator_next, 0) < 0) {
        JS_FreeValue(ctx, prototype);
        return -1;
    }
    owner->gpu_iterator = d_retain(owner, ctx, prototype);
    return owner->gpu_iterator != NULL ? 0 : -1;
}

static JSValue iterator_new(os64_dom_t *owner, JSContext *ctx, int kind)
{
    ctx = d_receiver_realm(owner, ctx);
    if (iterator_prototype(owner, ctx) < 0) return JS_EXCEPTION;
    JSValue object = JS_NewObjectProtoClass(ctx, owner->gpu_iterator->value, os64_js_class_id(&iterator_slot));
    if (!JS_IsException(object)) JS_SetOpaque(object, (void *)&kSteps[kind][0]);
    return object;
}

static JSValue features_has(JSContext *ctx, int argc, JSValueConst *argv)
{
    static const DAsked asked = {"has", "WGSLLanguageFeatures", NULL};
    if (argc < 1) return too_few(ctx, &asked, 1, argc);
    if (JS_IsSymbol(argv[0])) return refused(ctx, &asked, "Cannot convert a Symbol value to a string");
    size_t length = 0;
    const char *name = JS_ToCStringLen(ctx, &length, argv[0]);
    if (name == NULL) return JS_EXCEPTION;
    bool has = false;
    for (int i = 0; i < FEATURES; i++)
        has = has || (os64_strlen(kFeatures[i]) == length && os64_memcmp(kFeatures[i], name, length) == 0);
    JS_FreeCString(ctx, name);
    return JS_NewBool(ctx, has);
}

/* Set.prototype.forEach's shape: the callback is given the feature, twice,
 * and the set. */
static JSValue features_for_each(os64_dom_t *dom, JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    static const DAsked asked = {"forEach", "WGSLLanguageFeatures", NULL};
    if (argc < 1) return too_few(ctx, &asked, 1, argc);
    if (!JS_IsFunction(ctx, argv[0])) return refused(ctx, &asked, "parameter 1 is not of type 'Function'.");
    DSynchronousCallback callback;
    if (!d_synchronous_capture(dom, ctx, argv[0], &callback)) return JS_EXCEPTION;
    JSValue result = JS_UNDEFINED;
    for (int i = 0; i < FEATURES && !JS_IsException(result); i++) {
        JSValue name = JS_NewString(ctx, kFeatures[i]);
        JSValueConst args[3] = {name, name, self};
        JSValue done = JS_IsException(name) ? JS_EXCEPTION
            : d_synchronous_call(dom, ctx, &callback, argc > 1 ? argv[1] : JS_UNDEFINED, 3, args);
        JS_FreeValue(ctx, name);
        if (JS_IsException(done)) result = done;
        else JS_FreeValue(ctx, done);
    }
    d_synchronous_clear(dom->engine, &callback);
    return result;
}

JSValue d_gpu_set_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    os64_dom_t *owner = d_receiver_admit(dom, ctx, JS_GetOpaque(self, os64_js_class_id(&features_slot)),
                                         "Illegal invocation");
    if (owner == NULL) return JS_EXCEPTION;
    switch (magic) {
    case D_GPU_SET_SIZE: return JS_NewInt32(ctx, FEATURES);
    case D_GPU_SET_HAS: return features_has(ctx, argc, argv);
    case D_GPU_SET_FOR_EACH: return features_for_each(dom, ctx, self, argc, argv);
    case D_GPU_SET_ENTRIES: return iterator_new(owner, ctx, ITERATE_ENTRIES);
    default: return iterator_new(owner, ctx, ITERATE_KEYS);
    }
}

/* ── The GPU ───────────────────────────────────────────────────────── */

/* The adapter a worker's requestAdapter() answers, `resolve` the promise's
 * resolving function. */
static void adapter_task(os64_dom_t *dom, JSValueConst resolve, uint32_t token, os64_js_outcome_t *outcome)
{
    (void)token;
    char name[OS64_JS_SOURCE_NAME_CAP];
    os64_snprintf(name, sizeof(name), "%.*s#requestAdapter", (int)(sizeof(name) - 20),
                  dom->url != NULL ? dom->url : "about:blank");
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) != OS64_JS_OK) return;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) d_outcome_fold(outcome, &access);
    else {
        JSValueConst null = JS_NULL;
        JSValue done = JS_Call(ctx, resolve, JS_UNDEFINED, 1, &null);
        JS_FreeValue(ctx, done);
    }
    d_task_finish(dom, outcome);
    d_task_close(dom, name, outcome);
}

/* requestAdapter(options): null, as there is no adapter. When it settles is
 * Chrome's (the capture): at once in a window, in a later task in a
 * worker, and never in a window whose frame has gone. The null's promise is
 * the object's window's; a refused argument's is the function's own realm's
 * (LIBDOM.md § The receiver's window). */
static JSValue request_adapter(os64_dom_t *owner, JSContext *ctx, int argc, JSValueConst *argv)
{
    static const DAsked asked = {"requestAdapter", "GPU", "GPURequestAdapterOptions"};
    JSContext *own = d_receiver_realm(owner, ctx);
    if (argc > 0 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0])) {
        if (!JS_IsObject(argv[0])) {
            not_of_type(ctx, &asked);
            return d_promise_settled(ctx, JS_EXCEPTION);
        }
        JSValue level = d_dictionary_get(ctx, argv[0], "featureLevel");
        JSValue text = JS_IsException(level) || JS_IsUndefined(level) ? JS_UNDEFINED : JS_ToString(ctx, level);
        bool failed = JS_IsException(level) || JS_IsException(text);
        JS_FreeValue(ctx, level);
        JS_FreeValue(ctx, text);
        if (failed || member_read(ctx, &asked, argv[0], "forceFallbackAdapter", NULL, NULL) < 0 ||
            member_read(ctx, &asked, argv[0], "powerPreference", "GPUPowerPreference", kAdapterPower) < 0)
            return d_promise_settled(ctx, JS_EXCEPTION);
    }
    bool gone = owner->realm != NULL && os64_js_realm_is_retired(owner->realm);
    if (!gone && !d_is_worker(owner)) return d_promise_settled(own, JS_NULL);
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(own, resolving);
    if (JS_IsException(promise)) return promise;
    if (!gone && d_message_task(owner, own, "WebGPU", adapter_task, resolving[0], 0) < 0) {
        JS_FreeValue(own, promise);
        promise = JS_EXCEPTION;
    }
    JS_FreeValue(own, resolving[0]);
    JS_FreeValue(own, resolving[1]);
    return promise;
}

JSValue d_gpu_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    os64_dom_t *owner = d_receiver_admit(dom, ctx, JS_GetOpaque(self, os64_js_class_id(&gpu_slot)),
                                         "Illegal invocation");
    if (owner == NULL) {
        /* An operation that answers a promise rejects it. */
        if (magic != D_GPU_REQUEST_ADAPTER || !d_exception_catchable(ctx)) return JS_EXCEPTION;
        JS_FreeValue(ctx, JS_GetException(ctx));
        d_failed_to(ctx, "requestAdapter", "GPU", "Illegal invocation");
        return d_promise_settled(ctx, JS_EXCEPTION);
    }
    switch (magic) {
    case D_GPU_REQUEST_ADAPTER: return request_adapter(owner, ctx, argc, argv);
    /* Blue first, as this system's pixel stores are, and what Chrome
     * answers on Windows, the system its user agent string here names. */
    case D_GPU_FORMAT: return JS_NewString(ctx, "bgra8unorm");
    default: return object_once(owner, ctx, &owner->gpu_features, "WGSLLanguageFeatures", &features_slot);
    }
}

/* navigator.gpu. A removed frame's navigator still answers it, at a first
 * read too, as Chrome 159's does (WEBGPU.md), and its family with it. */
static JSValue navigator_gpu(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    os64_dom_t *owner = d_receiver_binding(dom, ctx, self, D_RECEIVER_NAVIGATOR);
    if (owner == NULL) return JS_EXCEPTION;
    if (owner->closed) return JS_UNDEFINED;
    return object_once(owner, ctx, &owner->gpu_object, "GPU", &gpu_slot);
}

/* ── The errors ────────────────────────────────────────────────────── */

bool d_gpu_error_is(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&error_slot)) != NULL;
}

/* A constructor's prototype: new.target's, or the interface's own where a
 * page made that no object. A new reference, or JS_EXCEPTION. */
static JSValue constructed_prototype(os64_dom_t *dom, JSContext *ctx, JSValueConst new_target, const char *interface)
{
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype) || JS_IsObject(prototype)) return prototype;
    JS_FreeValue(ctx, prototype);
    return d_family_prototype(dom, ctx, interface);
}

/* new GPUValidationError(message) and its two sisters: one class, told
 * apart by their prototypes. */
static JSValue error_construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv,
                               const char *interface)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    const DAsked asked = {NULL, interface, NULL};
    if (argc < 1) return too_few(ctx, &asked, 1, argc);
    if (JS_IsSymbol(argv[0])) return refused(ctx, &asked, "Cannot convert a Symbol value to a string");
    JSValue message = JS_ToString(ctx, argv[0]);
    if (JS_IsException(message)) return message;
    JSValue prototype = constructed_prototype(dom, ctx, new_target, interface);
    JSValue object = JS_IsException(prototype) ? JS_EXCEPTION
        : JS_NewObjectProtoClass(ctx, prototype, os64_js_class_id(&error_slot));
    JS_FreeValue(ctx, prototype);
    DGpuError *error = JS_IsException(object) ? NULL : js_malloc(ctx, sizeof(*error));
    if (error == NULL) {
        JS_FreeValue(ctx, object);
        JS_FreeValue(ctx, message);
        return JS_EXCEPTION;
    }
    error->message = message;
    JS_SetOpaque(object, error);
    return object;
}

JSValue d_gpu_validation_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return error_construct(ctx, new_target, argc, argv, "GPUValidationError");
}

JSValue d_gpu_memory_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return error_construct(ctx, new_target, argc, argv, "GPUOutOfMemoryError");
}

JSValue d_gpu_internal_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    return error_construct(ctx, new_target, argc, argv, "GPUInternalError");
}

/* new GPUPipelineError(message = "", {reason}), the init and its reason
 * required: a DOMException named "GPUPipelineError". */
JSValue d_gpu_pipeline_error(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    static const DAsked asked = {NULL, "GPUPipelineError", "GPUPipelineErrorInit"};
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    if (argc < 1) return too_few(ctx, &asked, 1, argc);
    if (JS_IsSymbol(argv[0])) return refused(ctx, &asked, "Cannot convert a Symbol value to a string");
    size_t length = 0;
    const char *message = JS_IsUndefined(argv[0]) ? NULL : JS_ToCStringLen(ctx, &length, argv[0]);
    if (message == NULL && !JS_IsUndefined(argv[0])) return JS_EXCEPTION;
    int reason = -1;
    if (argc < 2 || !JS_IsObject(argv[1])) {
        not_of_type(ctx, &asked);
    } else {
        JSValue value = d_dictionary_get(ctx, argv[1], "reason");
        if (JS_IsUndefined(value)) member_refused(ctx, &asked, "reason", "Required member is undefined.");
        else if (!JS_IsException(value))
            reason = enum_value(ctx, &asked, "reason", "GPUPipelineErrorReason", kPipelineReasons, value);
    }
    JSValue made = JS_EXCEPTION;
    if (reason >= 0) {
        JSValue prototype = constructed_prototype(dom, ctx, new_target, "GPUPipelineError");
        if (!JS_IsException(prototype))
            made = d_dom_exception_derived(ctx, prototype, message != NULL ? message : "", length, "GPUPipelineError",
                                           kPipelineReasons[reason]);
        JS_FreeValue(ctx, prototype);
    }
    if (message != NULL) JS_FreeCString(ctx, message);
    return made;
}

/* GPUError's message and GPUPipelineError's reason. */
JSValue d_gpu_error_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc; (void)argv;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    if (magic == D_GPU_PIPELINE_REASON) {
        const char *reason = d_dom_exception_reason(self);
        return reason != NULL ? JS_NewString(ctx, reason) : d_throw_receiver(ctx, "Illegal invocation");
    }
    DGpuError *error = JS_GetOpaque(self, os64_js_class_id(&error_slot));
    return error != NULL ? JS_DupValue(ctx, error->message) : d_throw_receiver(ctx, "Illegal invocation");
}

/* ── The canvas's context ──────────────────────────────────────────── */

/* The options getContext('webgpu') converts, the members Chrome 159 reads
 * in its order, which is by name. None changes a context that cannot draw;
 * each is read and converted because a page can see both. */
static int context_options(JSContext *ctx, JSValueConst options)
{
    static const DAsked asked = {"getContext", "HTMLCanvasElement", "CanvasContextCreationAttributesModule"};
    static const struct { const char *name, *type; const char *const *words; } members[] = {
        {"alpha", NULL, NULL},
        {"antialias", NULL, NULL},
        {"colorSpace", "PredefinedColorSpace", kColorSpaces},
        {"colorType", "CanvasPixelFormat", kPixelFormats},
        {"depth", NULL, NULL},
        {"desynchronized", NULL, NULL},
        {"failIfMajorPerformanceCaveat", NULL, NULL},
        {"powerPreference", "CanvasPowerPreference", kCanvasPower},
        {"premultipliedAlpha", NULL, NULL},
        {"preserveDrawingBuffer", NULL, NULL},
        {"stencil", NULL, NULL},
        {"willReadFrequently", "CanvasWillReadFrequently", kReadFrequently},
        {"xrCompatible", NULL, NULL},
    };
    if (!JS_IsObject(options)) return 0;
    for (size_t i = 0; i < sizeof(members) / sizeof(members[0]); i++)
        if (member_read(ctx, &asked, options, members[i].name, members[i].type, members[i].words) < 0) return -1;
    return 0;
}

/* The context is made in the realm of the canvas's own wrapper, whichever
 * window's getContext was called. The options come first: a getter among
 * them may give the canvas its context. */
JSValue d_gpu_canvas_context(os64_dom_t *dom, JSContext *ctx, DValue *e, JSValueConst options)
{
    if (context_options(ctx, options) < 0) return JS_EXCEPTION;
    if (d_more_peek(e)->canvas_object != NULL) return JS_NULL;
    if (d_more_peek(e)->canvas_gpu != NULL) return JS_DupValue(ctx, d_more_peek(e)->canvas_gpu->value);
    os64_dom_t *owner = e->dom;
    if (d_more(dom, ctx, e) == NULL) return JS_EXCEPTION;
    JSContext *own = d_receiver_realm(owner, ctx);
    /* Its opaque last: until its record is kept, its finalizer has
     * nothing to let go. */
    JSValue object = object_new(owner, own, "GPUCanvasContext", &context_slot, NULL);
    if (JS_IsException(object)) return object;
    DValue *held = d_retain(owner, own, object);
    if (held == NULL) return JS_EXCEPTION;
    d_view_keep(e, held);
    e->more->canvas_gpu = held;
    JS_SetOpaque(object, e);
    return JS_DupValue(ctx, object);
}

/* configure(configuration): refused at its device, whatever it is, as
 * nothing here is a GPUDevice; the members before it by name are read. */
static JSValue context_configure(JSContext *ctx, int argc, JSValueConst *argv)
{
    static const DAsked asked = {"configure", "GPUCanvasContext", "GPUCanvasConfiguration"};
    if (argc < 1) return too_few(ctx, &asked, 1, argc);
    if (!JS_IsObject(argv[0])) return not_of_type(ctx, &asked);
    if (member_read(ctx, &asked, argv[0], "alphaMode", "GPUCanvasAlphaMode", kAlphaModes) < 0 ||
        member_read(ctx, &asked, argv[0], "colorSpace", "PredefinedColorSpace", kColorSpaces) < 0)
        return JS_EXCEPTION;
    JSValue device = d_dictionary_get(ctx, argv[0], "device");
    if (JS_IsException(device)) return device;
    bool absent = JS_IsUndefined(device);
    JS_FreeValue(ctx, device);
    return member_refused(ctx, &asked, "device", absent ? "Required member is undefined."
                                                        : "Failed to convert value to 'GPUDevice'.");
}

JSValue d_gpu_context_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const DValue *e = JS_GetOpaque(self, os64_js_class_id(&context_slot));
    if (d_receiver_admit(dom, ctx, e != NULL ? e->dom : NULL, "Illegal invocation") == NULL) return JS_EXCEPTION;
    switch (magic) {
    case D_GPU_CONTEXT_CANVAS: return JS_DupValue(ctx, e->value);
    case D_GPU_CONTEXT_CONFIGURE: return context_configure(ctx, argc, argv);
    case D_GPU_CONTEXT_UNCONFIGURE: return JS_UNDEFINED;
    case D_GPU_CONTEXT_CONFIGURATION: return JS_NULL;
    default:
        return d_dom_exception(dom, ctx, "InvalidStateError", JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8
            ? "Failed to execute 'getCurrentTexture' on 'GPUCanvasContext': context is not configured"
            : "context is not configured");
    }
}

/* ── The install ───────────────────────────────────────────────────── */

int d_webgpu_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    (void)global;
    if (classes_register(dom) < 0) return -1;
    if (!dom->family_secure || dom->navigator == NULL) return 0;
    if (set_iterator_learn(dom, ctx) < 0) return -1;
    JSValue prototype = JS_GetPrototype(ctx, dom->navigator->value);
    if (JS_IsException(prototype)) return -1;
    int done = d_accessor(dom, ctx, prototype, "gpu", navigator_gpu, 0, false);
    JS_FreeValue(ctx, prototype);
    return done;
}
