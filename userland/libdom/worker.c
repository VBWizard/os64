#include "internal.h"

/* A DEDICATED WORKER'S GLOBAL (WORKERS.md § The worker's own members; its
 * § W1, as built, is the record). The global inherits
 * DedicatedWorkerGlobalScope.prototype, which inherits
 * WorkerGlobalScope.prototype, which inherits EventTarget.prototype, so
 * `self instanceof DedicatedWorkerGlobalScope`. Each member is where
 * Chrome puts it (the kit's capture): WorkerGlobalScope's `self`,
 * `location` and `navigator` on that prototype, read-only;
 * DedicatedWorkerGlobalScope's `name` and `close()` the global's own, and
 * `name` [Replaceable], so assigning it gives the global a data property
 * of that name. WorkerLocation reads the worker's URL as a URL's
 * components are read (url.c's d_url_component); WorkerNavigator answers
 * as the window's Navigator does (classic.c). A row of workers alone,
 * installed before the targets row, which gives the scopes' interfaces
 * EventTarget for their parent as it gives every other interface whose
 * prototype inherits EventTarget's. */

static JSClassID location_slot;

enum { W_SELF, W_LOCATION, W_NAVIGATOR, W_NAME, W_CLOSE, W_PART };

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
    DValue *dedicated = d_retain(dom, ctx, JS_NewObjectProto(ctx, scope->value));
    if (dedicated == NULL) return -1;
    JSValue scope_function = JS_UNDEFINED;
    int result = scope_interface(ctx, global, "WorkerGlobalScope", scope->value, JS_UNDEFINED, &scope_function);
    if (result == 0)
        result = scope_interface(ctx, global, "DedicatedWorkerGlobalScope", dedicated->value, scope_function, NULL);
    JS_FreeValue(ctx, scope_function);
    if (result < 0 || JS_SetPrototype(ctx, global, dedicated->value) < 0 ||
        d_accessor(dom, ctx, global, "name", scope_member, W_NAME, true) < 0 ||
        d_method(dom, ctx, global, "close", scope_member, 0, W_CLOSE) < 0)
        return -1;
    return location_install(dom, ctx, global) < 0 || navigator_install(dom, ctx, global) < 0 ? -1 : 0;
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
