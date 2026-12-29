/* Private native WindowProxy surface. The context keeps the last Window on
 * discard; document replacement changes that Window, not the proxy identity.
 * Roots and native records belong to the retained cluster, not JS finalizers. */
static JSClassID window_proxy_slot;

typedef struct DWindowDescriptor {
    struct DWindowDescriptor *next;
    os64_dom_t *source, *target;
    unsigned key;
    DValue *parts;
} DWindowDescriptor;

typedef struct DWindowProxy {
    os64_dom_t *owner;
    DBrowsingContext *context;
    JSAtom keys[17];
    DWindowDescriptor *cache;
} DWindowProxy;

static const char *const window_cross_names[] = {
    "window", "self", "location", "close", "closed", "focus", "blur", "frames",
    "length", "top", "opener", "parent", "postMessage", "then",
    "toStringTag", "hasInstance", "isConcatSpreadable"
};

/* Read from the slot, without the class lock: a proxy exists only after the
 * slot was filled, and an empty slot (0, no class) matches no object. */
os64_dom_t *d_window_proxy_target(JSValueConst value)
{
    DWindowProxy *proxy = JS_GetOpaque(value, window_proxy_slot);
    return proxy ? proxy->context->window : NULL;
}

JSValueConst d_window_this(os64_dom_t *dom)
{
    if (dom->window_identity) return dom->window_identity->value;
    DBrowsingContext *context = dom->browsing_context;
    return context && context->proxy ? context->proxy->value : dom->window->value;
}

JSValue d_window_identity(os64_dom_t *dom, JSContext *ctx)
{
    return JS_DupValue(ctx, d_window_this(dom));
}

/* Whether the raw global's own `globalThis` is still the data property the
 * bootstrap installed, naming that global: 1 yes, 0 no, -1 an exception.
 * Reads it without running a getter. */
static int window_global_pristine(JSContext *ctx, os64_dom_t *dom, JSAtom key)
{
    JSPropertyDescriptor descriptor = {0};
    int found = JS_GetOwnProperty(ctx, &descriptor, dom->window->value, key);
    bool pristine = found > 0 && !(descriptor.flags & JS_PROP_GETSET) &&
        (descriptor.flags & (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE)) ==
            (JS_PROP_CONFIGURABLE | JS_PROP_WRITABLE) &&
        JS_IsObject(descriptor.value) &&
        JS_VALUE_GET_PTR(descriptor.value) == JS_VALUE_GET_PTR(dom->window->value);
    if (found > 0) {
        JS_FreeValue(ctx, descriptor.value);
        JS_FreeValue(ctx, descriptor.getter);
        JS_FreeValue(ctx, descriptor.setter);
    }
    return found < 0 ? -1 : pristine;
}

/* The door's question before it makes a record: could this binding take a
 * window identity now? Its global must still be its own and pristine, and
 * no identity made already. False also when the runtime refuses the
 * question; any exception is cleared. */
bool d_window_identity_fit(os64_dom_t *dom)
{
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (!ctx || dom->window_identity) return false;
    JSValue global = JS_GetGlobalObject(ctx);
    bool own = JS_VALUE_GET_PTR(global) == JS_VALUE_GET_PTR(dom->window->value);
    JS_FreeValue(ctx, global);
    JSAtom key = own ? JS_NewAtom(ctx, "globalThis") : JS_ATOM_NULL;
    int pristine = key != JS_ATOM_NULL ? window_global_pristine(ctx, dom, key) : -1;
    if (key != JS_ATOM_NULL) JS_FreeAtom(ctx, key);
    if (pristine < 0 && own) JS_FreeValue(ctx, JS_GetException(ctx));
    return pristine > 0;
}

/* Trusted preparation, under checked context access and before author code.
 * A prepared candidate must not execute until native context publication:
 * the stable proxy still forwards to the outgoing document until that commit.
 * Storage stays on the raw global; the engine hook changes script receivers. */
int d_window_identity_prepare(JSContext *ctx, os64_dom_t *dom, DBrowsingContext *context)
{
    if (!dom || !context || context->cluster != dom->cluster || context->discarded ||
        !dom->binding_origin || !d_delivery_active(dom) ||
        (dom->browsing_context && (dom->browsing_context != context || context->active != dom))) {
        JS_ThrowTypeError(ctx, "Invalid Window identity preparation");
        return -1;
    }
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return -1;
    JSValue global = JS_GetGlobalObject(ctx);
    bool own = JS_VALUE_GET_PTR(global) == JS_VALUE_GET_PTR(dom->window->value);
    JS_FreeValue(ctx, global);
    if (!own || (dom->window_identity && dom->window_identity != context->proxy)) {
        JS_ThrowTypeError(ctx, "Window identity belongs to another context");
        return -1;
    }
    if (dom->window_identity) return 0;
    JSAtom key = JS_NewAtom(ctx, "globalThis");
    if (key == JS_ATOM_NULL) return -1;
    int pristine = window_global_pristine(ctx, dom, key);
    if (pristine <= 0) {
        JS_FreeAtom(ctx, key);
        if (pristine == 0) JS_ThrowTypeError(ctx, "Window identity requires pristine globalThis");
        return -1;
    }
    JSValue proxy = d_window_proxy(ctx, context);
    if (JS_IsException(proxy)) { JS_FreeAtom(ctx, key); return -1; }
    int result = JS_DefinePropertyValue(ctx, dom->window->value, key, JS_DupValue(ctx, proxy),
        JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE | JS_PROP_THROW);
    JS_FreeAtom(ctx, key);
    if (result < 0) { JS_FreeValue(ctx, proxy); return -1; }
    /* The object-only hook retains without allocation. The old raw global is
     * rooted by the binding, so releasing the old value cannot run a finalizer. */
    JS_SetGlobalThis(ctx, proxy);
    dom->window_identity = context->proxy;
    JS_FreeValue(ctx, proxy);
    return 0;
}

static JSValue window_denied(JSContext *ctx)
{
    return d_error(ctx, "SecurityError", "Window property settings do not permit access");
}

static DWindowProxy *window_proxy_access(JSContext *ctx, JSValueConst value, os64_dom_t **source)
{
    DWindowProxy *proxy = JS_GetOpaque(value, os64_js_class_id(&window_proxy_slot));
    if (!proxy || !d_context(proxy->owner, ctx, OS64_JS_ABI_ID)) return NULL;
    /* Whose code reads, a removed or navigated-away frame's included: the
     * answer is a comparison of origins, which a retired realm's code is
     * held to as a live one's is. */
    *source = d_origin_binding(proxy->owner, OS64_JS_SETTINGS_CURRENT);
    if (!*source) { window_denied(ctx); return NULL; }
    return proxy;
}

static bool window_same_origin(DWindowProxy *proxy, os64_dom_t *source)
{
    return way_origin_same(proxy->context->window->binding_origin, source->binding_origin);
}

/* The context whose window `dom` is, while it is: not discarded, `dom` its
 * active document, and (a frame) its iframe still in its holder's document. */
static DBrowsingContext *window_document_context(os64_dom_t *dom)
{
    DBrowsingContext *context = dom->browsing_context;
    return context && !context->discarded && !context->frame_removed && context->active == dom ? context : NULL;
}

/* The window's frame at `index` (d_frame_count's frames): 1 when there is
 * one, with its live context in `child` (NULL for a frame no context holds
 * yet), 0 when there is none or the hook refused it, -1 with an exception
 * pending. With `make`, a frame no context holds is offered to the host's
 * hook first; without it, nothing is made, so a has-check or a delete never
 * brings a frame into being. */
static int window_frame_at(JSContext *ctx, DBrowsingContext *context, uint32_t index, bool make,
    DBrowsingContext **child)
{
    *child = NULL;
    if (!d_frames_counted(context)) {
        if (context && context->frame_removed) return 0;
        *child = d_browsing_context_child(context, index);
        return *child != NULL;
    }
    const os64_html_node_t *const *at;
    size_t count;
    if (d_frame_list(context->active, ctx, &at, &count) < 0) return -1;
    if (index >= count) return 0;
    const os64_html_node_t *element = at[index];
    *child = d_frame_child(context, element);
    if (!*child && make) {
        if (d_frame_ask(context->active, ctx, element) < 0) return -1;
        *child = d_frame_child(context, element);
    }
    /* A frame the hook refused has no window to give: its index reads as no
     * property, though `length` counts it (DIVERGENCES.md, "A frame can be
     * refused a window"). */
    return *child || !(element->binding & D_BINDING_FRAME_REFUSED);
}

/* WHETHER ITS NAME GIVES A CHILD, asked of the first child of `parent`
 * called the name, whoever asks: a child whose document is same-origin with
 * the parent's, by whatever name it is called; one of another origin while
 * the name it is called is the one its iframe's name attribute reads, which
 * is the parent's own document's to write. A name such a child took for
 * itself gives nothing unless the attribute says it too. Chrome 159's rule; HTML's document-tree child
 * navigable target name property set holds same-origin children alone
 * (DIVERGENCES.md, "A cross-origin frame is found by the name its iframe
 * gives it"). */
static bool window_child_given(const DBrowsingContext *parent, const DBrowsingContext *child)
{
    const os64_dom_t *own = parent->window, *its = child->window;
    if (own->binding_origin && its->binding_origin && way_origin_same(own->binding_origin, its->binding_origin))
        return true;
    const os64_html_attr_t *name = child->frame_element ? os64_html_attr_ns(child->frame_element, NULL, "name") : NULL;
    return name && name->value && os64_strlen(name->value) == child->name_length &&
        !os64_memcmp(name->value, child->name, child->name_length);
}

/* THE FRAME A NAME NAMES while the cluster has a hook: the first iframe of the
 * document tree, in tree order, whose frame is called `name`. A frame a
 * context holds is called by the context's name; a frame none holds yet by
 * its iframe's name attribute as it reads now; a frame the hook refused is
 * called nothing. 1 found, with its live context in `child`, or NULL there
 * and the iframe no context holds in `element`; 0 none; -1 with an
 * exception pending. Nothing is made. */
static int window_frame_by_name(JSContext *ctx, DBrowsingContext *context, const char *name, size_t length,
    DBrowsingContext **child, const os64_html_node_t **element)
{
    *child = NULL;
    *element = NULL;
    const os64_html_node_t *const *at;
    size_t count;
    if (!length || d_frame_list(context->active, ctx, &at, &count) < 0) return length ? -1 : 0;
    for (size_t i = 0; i < count; i++) {
        DBrowsingContext *held = d_frame_child(context, at[i]);
        if (held) {
            if (held->name_length == length && !os64_memcmp(held->name, name, length)) {
                *child = held;
                return 1;
            }
            continue;
        }
        if (at[i]->binding & D_BINDING_FRAME_REFUSED) continue;
        const os64_html_attr_t *attribute = os64_html_attr_ns(at[i], NULL, "name");
        if (attribute && attribute->value && os64_strlen(attribute->value) == length &&
            !os64_memcmp(attribute->value, name, length)) {
            *element = at[i];
            return 1;
        }
    }
    return 0;
}

/* The frame `context`'s window names `name` while the cluster has a hook:
 * window_frame_by_name's. With `make` an iframe no context holds is offered
 * to the hook first, since what may be done with it depends on the context
 * it takes, so 1 comes with `child` set; without it, 1 with `child` NULL is
 * such an iframe, made nothing for. Asking again after an offer is
 * bounded: each offer leaves the iframe holding a context or refused (and a
 * refused one is called nothing, so the search goes on past it), and an
 * offer that does neither (a provider loan, say) ends the search with
 * nothing. */
static int window_frame_named(JSContext *ctx, DBrowsingContext *context, const char *name, size_t length,
    bool make, DBrowsingContext **child)
{
    const os64_html_node_t *element, *offered = NULL;
    int found;
    while ((found = window_frame_by_name(ctx, context, name, length, child, &element)) > 0 && !*child && make) {
        if (element == offered || d_frame_ask(context->active, ctx, element) < 0) {
            found = element == offered ? 0 : -1;
            break;
        }
        offered = element;
    }
    return found;
}

/* The frame a cross-origin reader reaches by name while the cluster has a
 * hook (window_frame_named); whether the name gives it is
 * window_child_given's to say of the context it takes. */
static int window_cross_frame(JSContext *ctx, DBrowsingContext *context, JSAtom key, bool make,
    DBrowsingContext **child)
{
    *child = NULL;
    JSValue value = JS_AtomToValue(ctx, key);
    if (JS_IsException(value)) return -1;
    if (JS_IsSymbol(value)) { JS_FreeValue(ctx, value); return 0; }
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, value);
    JS_FreeValue(ctx, value);
    if (!text) return -1;
    int found = window_frame_named(ctx, context, text, length, make, child);
    JS_FreeCString(ctx, text);
    return found;
}

/* These functions perform the original IDL operation, whatever the target
 * holds under the key and whatever receiver they are called on: the
 * descriptor that hands them out never reads the target's own property, so
 * neither an object the target stored there nor its replacement function
 * reaches a reader of another origin. The anchor fixes relevant Window.
 * Each is made for one reader, in its realm (window_cross_descriptor), and
 * runs there (patch 0051), so what it makes and throws is that reader's:
 * the caller's own, or a same-origin sibling's whose copy it holds. What
 * each returns is a primitive, a WindowProxy or the guarded Location
 * (IFRAME.md, F.7.21, the table of what a cross-origin reader can
 * obtain). Who may call is still asked of NATIVE_CALLER (d_member_access). */
static JSValue window_cross_call(JSContext *ctx, JSValueConst self, int argc,
    JSValueConst *argv, int magic, JSValue *data)
{
    (void)self;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom || !d_member_access(dom, ctx, true)) return JS_EXCEPTION;
    DBrowsingContext *context = window_document_context(dom);
    if (magic & D_SET)
        return location_member(dom, ctx, dom->location->value, argc ? argv[0] : JS_UNDEFINED, L_HREF, true);
    switch (magic) {
    case 0: case 1: case 7: return d_window_identity(dom, ctx);
    case 2: return JS_DupValue(ctx, dom->location->value);
    case 3:
        /* close(): a top window a script opened closes (d_window_close). */
        d_window_close(dom);
        return JS_UNDEFINED;
    case 5: case 6: return JS_UNDEFINED; /* No focus policy. */
    case 4: return JS_NewBool(ctx, dom->closing || !context);
    case 8: {
        size_t count;
        if (d_frame_count(context, ctx, &count) < 0) return JS_EXCEPTION;
        return JS_NewUint32(ctx, (uint32_t)count);
    }
    case 9: return context ? d_window_proxy(ctx, d_browsing_context_top(context)) : JS_NULL;
    case 10: return d_window_opener(dom, ctx);
    case 11: return context ? d_window_proxy(ctx, context->parent ? context->parent : context) : JS_NULL;
    case 12: return d_window_post_message(dom, ctx, argc, argv);
    default: return JS_ThrowInternalError(ctx, "Unknown Window descriptor");
    }
}

static bool window_method(unsigned key)
{
    return key == 3 || key == 5 || key == 6 || key == 12;
}

static void window_descriptor_free(JSContext *ctx, JSPropertyDescriptor *desc)
{
    JS_FreeValue(ctx, desc->value); JS_FreeValue(ctx, desc->getter); JS_FreeValue(ctx, desc->setter);
}

/* The descriptor a reader of another origin gets for cross key `key`, made
 * once for each reader, target and key and kept, so a reader sees one
 * function each time it reads. Its functions are made for the key alone,
 * in the reader's realm: nothing the target holds under the key is read,
 * because what a page stores there may be an object of its own realm. */
static int window_cross_descriptor(DWindowProxy *proxy, JSContext *ctx, os64_dom_t *source,
    unsigned key, JSPropertyDescriptor *desc)
{
    os64_dom_t *target = proxy->context->window;
    DWindowDescriptor *entry = proxy->cache;
    while (entry && !(entry->source == source && entry->target == target && entry->key == key)) entry = entry->next;
    if (!entry) {
        entry = d_alloc(proxy->owner, sizeof(*entry));
        if (!entry) { d_error(ctx, "QuotaExceededError", "Window descriptor quota exceeded"); return -1; }
        JSContext *realm = os64_js_query_realm_context(&source->query, source->realm);
        if (!realm) { d_free(proxy->owner, entry); window_denied(ctx); return -1; }
        JSValue parts = JS_NewArray(ctx);
        if (JS_IsException(parts)) { d_free(proxy->owner, entry); return -1; }
        for (unsigned i = 0; i < 3; ++i) {
            JSValue value = JS_UNDEFINED;
            bool method = window_method(key);
            if ((method && i == 0) || (!method && i == 1) || (key == 2 && i == 2)) {
                value = JS_NewCFunctionDataOwnRealm(realm, window_cross_call,
                    key == 12 || i == 2 ? 1 : 0, (int)key | (i == 2 ? D_SET : 0), 1, &target->anchor->value);
                /* A method is named for its operation, as HTML's
                 * cross-origin functions are. */
                if (method && !JS_IsException(value)) {
                    JSValue name = JS_AtomToString(realm, proxy->keys[key]);
                    if (JS_IsException(name) ||
                        JS_DefinePropertyValueStr(realm, value, "name", name, JS_PROP_CONFIGURABLE) < 0) {
                        JS_FreeValue(ctx, value);
                        goto fail;
                    }
                }
            }
            if (JS_IsException(value)) goto fail;
            if (JS_DefinePropertyValueUint32(ctx, parts, i, value, JS_PROP_C_W_E) < 0) goto fail;
        }
        DValue *held = d_retain(proxy->owner, ctx, parts);
        if (!held) { d_free(proxy->owner, entry); return -1; }
        *entry = (DWindowDescriptor){proxy->cache, source, target, key, held};
        proxy->cache = entry;
        goto ready;
fail:
        JS_FreeValue(ctx, parts); d_free(proxy->owner, entry); return -1;
    }
ready:
    if (desc) {
        *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE | (window_method(key) ? 0 : JS_PROP_GETSET),
            .value = JS_GetPropertyUint32(ctx, entry->parts->value, 0),
            .getter = JS_GetPropertyUint32(ctx, entry->parts->value, 1),
            .setter = JS_GetPropertyUint32(ctx, entry->parts->value, 2)};
    }
    return 1;
}

static int window_child_descriptor(JSContext *ctx, JSPropertyDescriptor *desc,
    DBrowsingContext *child, bool enumerable)
{
    JSValue value = d_window_proxy(ctx, child);
    if (JS_IsException(value)) return -1;
    if (desc) *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE | (enumerable ? JS_PROP_ENUMERABLE : 0),
        .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
    else JS_FreeValue(ctx, value);
    return 1;
}

static int window_get_own(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom key)
{
    os64_dom_t *source;
    DWindowProxy *proxy = window_proxy_access(ctx, object, &source);
    if (!proxy) return -1;
    bool same = window_same_origin(proxy, source);
    uint32_t index;
    int numeric = d_index_key(ctx, key, &index);
    if (numeric < 0) return -1;
    if (numeric) {
        DBrowsingContext *child;
        int frame = window_frame_at(ctx, proxy->context, index, desc != NULL, &child);
        if (frame < 0) return -1;
        if (child) return window_child_descriptor(ctx, desc, child, true);
        if (frame && !desc) return 1;
        if (same) return 0;
        window_denied(ctx); return -1;
    }
    if (same) return JS_GetOwnProperty(ctx, desc, proxy->context->window->window->value, key);
    for (unsigned i = 0; i < 13; ++i)
        if (proxy->keys[i] == key) return window_cross_descriptor(proxy, ctx, source, i, desc);
    /* The first child called the name decides (window_child_given): one it
     * does not give hides a later child of the name, same-origin or not.
     * This compares target names only, never document IDs or arbitrary nodes.
     * While the cluster has a hook the children are the document tree's
     * frames (window_cross_frame); without one, the child contexts. A
     * removed frame's window has none of either, though its contexts stand
     * until the host discards it (window_frame_at keeps the same rule). */
    if (d_frames_counted(proxy->context)) {
        DBrowsingContext *child;
        int found = window_cross_frame(ctx, proxy->context, key, desc != NULL, &child);
        if (found < 0) return -1;
        /* A has-check of a frame no context holds makes nothing, and
         * answers as the same-origin path does for one (window_names.inc). */
        if (found && !child) return 1;
        if (found && window_child_given(proxy->context, child))
            return window_child_descriptor(ctx, desc, child, false);
    } else for (DBrowsingContext *child = proxy->context->frame_removed ? NULL : proxy->context->first_child;
                child; child = child->next_sibling) {
        if (!child->name_length) continue;
        JSAtom name = JS_NewAtomLen(ctx, child->name, child->name_length);
        if (name == JS_ATOM_NULL) return -1;
        bool match = name == key;
        JS_FreeAtom(ctx, name);
        if (!match) continue;
        if (window_child_given(proxy->context, child))
            return window_child_descriptor(ctx, desc, child, false);
        break;
    }
    for (unsigned i = 13; i < 17; ++i) if (proxy->keys[i] == key) {
        if (desc) *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE,
            .value = JS_UNDEFINED, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
        return 1;
    }
    window_denied(ctx); return -1;
}

/* The window behind the proxy when a get, set or has may go straight to its
 * raw global; NULL sends the operation down the full path unchanged.
 *
 * The own-realm rule (d_own_realm), with the current realm as the asking
 * realm, the role window_proxy_access resolves: same realm is same origin
 * by identity, so the full path would take the same-origin branch and land
 * on this global. The rule skips only the search for the source binding
 * and the comparison of origins. The engine's `ctx` must be that realm
 * too, for the census hook and the calls the forward makes. What the full
 * path demands besides is asked as well: the target's delivery flags; the
 * proxy owner's closed flag, which it demands through
 * d_context(proxy->owner); and libjs's admission checks for the two queries
 * it makes, the primary realm's lending (os64_js_query_lendable) and the
 * settings scope (os64_js_query_settings_open), so a refusal is left to its
 * own error. An index key is a child window's, never forwarded:
 * JS_AtomGetArrayIndex reads that off the atom without making its string.
 * Allocation-free and lock-free: the proxy class's id is read from its slot,
 * which was filled before the first proxy, this one included, was made. */
static os64_dom_t *window_proxy_own(JSContext *ctx, JSValueConst object, JSAtom key)
{
    DWindowProxy *proxy = JS_GetOpaque(object, window_proxy_slot);
    if (!proxy) return NULL;
    os64_dom_t *target = proxy->context->window;
    uint32_t index;
    if (ctx != target->own_context || !d_own_realm(target, JS_GetCurrentContext(target->engine)) ||
        !d_delivery_active(target) || proxy->owner->closed || JS_AtomGetArrayIndex(ctx, key, &index) ||
        !os64_js_query_settings_open(&target->query) || !os64_js_query_lendable(&target->query))
        return NULL;
    return target;
}

/* The receiver a forward hands the raw global. A receiver that is the proxy
 * itself becomes the raw global only once the global's window identity is
 * this proxy: the engine then shows every accessor and exotic the proxy as
 * `this` (patch 0043), so script never sees the raw global, and an own
 * property is set in place instead of redefined through the proxy. Any
 * other receiver, `Reflect.get(window, k, other)`'s `other`, is kept. */
static JSValueConst window_forward_receiver(os64_dom_t *target, JSValueConst object, JSValueConst receiver)
{
    bool proxy = JS_IsObject(receiver) && JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(object);
    bool identity = target->window_identity &&
        JS_VALUE_GET_PTR(target->window_identity->value) == JS_VALUE_GET_PTR(object);
    return proxy && identity ? target->window->value : receiver;
}

/* A forwarded get starts its lookup at the raw global in the global's own
 * context, so its misses are heard by the engine's global miss hook as a
 * bare name's are. The census in the tail below serves the full path,
 * which another window's script takes; the way the forward's report
 * differs from it is DEBTS.md's (the forwarded window miss row). */
static JSValue window_proxy_get(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst receiver)
{
    os64_dom_t *own = window_proxy_own(ctx, object, key);
    if (own) return JS_GetPropertyInternal(ctx, own->window->value, key,
        window_forward_receiver(own, object, receiver), false);
    JSPropertyDescriptor desc;
    int found = window_get_own(ctx, &desc, object, key);
    if (found < 0) return JS_EXCEPTION;
    if (found) {
        if (!(desc.flags & JS_PROP_GETSET)) return desc.value;
        JSValue result = JS_IsUndefined(desc.getter) ? JS_UNDEFINED : JS_Call(ctx, desc.getter, receiver, 0, NULL);
        window_descriptor_free(ctx, &desc);
        return result;
    }
    DWindowProxy *proxy = JS_GetOpaque(object, os64_js_class_id(&window_proxy_slot));
    JSValue proto = JS_GetPrototype(ctx, proxy->context->window->window->value);
    if (JS_IsException(proto)) return proto;
    JSValue result = JS_IsNull(proto) ? JS_UNDEFINED : JS_GetPropertyInternal(ctx, proto, key, receiver, false);
    /* The engine hears a miss on the global object only when the lookup
     * starts there, and this one starts at its prototype: a page reading a
     * window for a name nothing has, its own or another same-origin
     * window's (only a same-origin read gets here: window_get_own refuses
     * any other), is told to that window's host here, so `window.x`,
     * `self.x` and `frames[0].x` count as the window's `x` does. Asked only
     * of an undefined answer, while the census listens in the window read,
     * in the context the read runs in (the current settings, another
     * window's when its builtin read) and in the window whose script reads
     * (d_census_script_listens), as the engine asks of its own hearings,
     * with the census's own chain test, which runs no page code (a chain
     * with a Proxy on it is not heard) and drops what a host hook throws; a
     * name that cannot be copied throws here. */
    os64_dom_t *target = proxy->context->window;
    int has = 1;
    if (JS_IsUndefined(result) && target->global_miss != NULL) {
        os64_dom_t *source = d_origin_binding(proxy->owner, OS64_JS_SETTINGS_CURRENT);
        if (source != NULL && source->global_miss != NULL && d_census_script_listens(target, ctx))
            has = JS_IsNull(proto) || JS_CensusChainLacks(ctx, proto, key) ? 0 : 1;
    }
    if (has == 0 && d_global_miss_heard(target, ctx, key) < 0) has = -1;
    JS_FreeValue(ctx, proto);
    return has < 0 ? JS_EXCEPTION : result;
}

/* A page's question that answers no here is heard by the engine where the
 * page asked it (libjs patches 0063 and 0064), as a question about the
 * window's global, told to that window's global ask hook
 * (os64_dom_set_global_asked) and never to the miss hook: through the
 * global branch when the proxy is the window of the context the question
 * runs in, and through the proxy's member mark otherwise (classic.c § THE
 * MEMBER CENSUS), on the engine's terms for whose census must be on (dom.h,
 * os64_dom_set_global_miss). The has-checks below are the forward's, not
 * the page's, and are not heard. Listing the proxy's keys is heard the same
 * way, at the page's listing. */
static int window_proxy_has(JSContext *ctx, JSValueConst object, JSAtom key)
{
    os64_dom_t *own = window_proxy_own(ctx, object, key);
    if (own) return JS_HasProperty(ctx, own->window->value, key);
    int found = window_get_own(ctx, NULL, object, key);
    if (found) return found;
    DWindowProxy *proxy = JS_GetOpaque(object, os64_js_class_id(&window_proxy_slot));
    JSValue proto = JS_GetPrototype(ctx, proxy->context->window->window->value);
    if (JS_IsException(proto)) return -1;
    int result = JS_IsNull(proto) ? 0 : JS_HasProperty(ctx, proto, key);
    JS_FreeValue(ctx, proto);
    return result;
}

static int window_proxy_set(JSContext *ctx, JSValueConst object, JSAtom key,
    JSValueConst value, JSValueConst receiver, int flags)
{
    os64_dom_t *own = window_proxy_own(ctx, object, key);
    if (own) return JS_SetPropertyInternal(ctx, own->window->value, key, JS_DupValue(ctx, value),
        window_forward_receiver(own, object, receiver), flags);
    os64_dom_t *source;
    DWindowProxy *proxy = window_proxy_access(ctx, object, &source);
    if (!proxy) return -1;
    if (window_same_origin(proxy, source)) {
        uint32_t index;
        int numeric = d_index_key(ctx, key, &index);
        if (numeric < 0) return -1;
        if (numeric) {
            /* Use the engine's ordinary refusal path for strict assignment. */
            return JS_SetPropertyInternal(ctx, proxy->owner->index_guard->value, key,
                JS_DupValue(ctx, value), proxy->owner->index_guard->value, flags);
        }
        return JS_SetPropertyInternal(ctx, proxy->context->window->window->value, key, JS_DupValue(ctx, value), receiver, flags);
    }
    JSPropertyDescriptor desc;
    if (window_get_own(ctx, &desc, object, key) < 0) return -1;
    if (JS_IsUndefined(desc.setter)) { window_descriptor_free(ctx, &desc); window_denied(ctx); return -1; }
    JSValue result = JS_Call(ctx, desc.setter, receiver, 1, &value);
    window_descriptor_free(ctx, &desc);
    bool failed = JS_IsException(result); JS_FreeValue(ctx, result);
    return failed ? -1 : 1;
}

static int window_proxy_define(JSContext *ctx, JSValueConst object, JSAtom key,
    JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    os64_dom_t *source;
    DWindowProxy *proxy = window_proxy_access(ctx, object, &source);
    if (!proxy) return -1;
    if (!window_same_origin(proxy, source)) { window_denied(ctx); return -1; }
    uint32_t index;
    int numeric = d_index_key(ctx, key, &index);
    if (numeric < 0) return -1;
    return JS_DefineProperty(ctx, numeric ? proxy->owner->index_guard->value : proxy->context->window->window->value,
        key, value, getter, setter, flags);
}

static int window_proxy_delete(JSContext *ctx, JSValueConst object, JSAtom key)
{
    os64_dom_t *source;
    DWindowProxy *proxy = window_proxy_access(ctx, object, &source);
    if (!proxy) return -1;
    if (!window_same_origin(proxy, source)) { window_denied(ctx); return -1; }
    uint32_t index;
    int numeric = d_index_key(ctx, key, &index);
    if (numeric < 0) return -1;
    if (!numeric) return JS_DeleteProperty(ctx, proxy->context->window->window->value, key, 0);
    DBrowsingContext *child;
    int frame = window_frame_at(ctx, proxy->context, index, false, &child);
    return frame < 0 ? -1 : !frame;
}

static JSValue window_proxy_prototype(JSContext *ctx, JSValueConst object)
{
    os64_dom_t *source;
    DWindowProxy *proxy = window_proxy_access(ctx, object, &source);
    if (!proxy) return JS_EXCEPTION;
    return window_same_origin(proxy, source) ? JS_GetPrototype(ctx, proxy->context->window->window->value) : JS_NULL;
}

static int window_proxy_set_prototype(JSContext *ctx, JSValueConst object, JSValueConst value)
{
    JSValue current = window_proxy_prototype(ctx, object);
    if (JS_IsException(current)) return -1;
    bool same = JS_IsNull(current) ? JS_IsNull(value) : JS_IsObject(value) && JS_VALUE_GET_PTR(current) == JS_VALUE_GET_PTR(value);
    JS_FreeValue(ctx, current); return same;
}

static int window_proxy_extensible(JSContext *ctx, JSValueConst object)
{
    os64_dom_t *source; return window_proxy_access(ctx, object, &source) ? 1 : -1;
}
static int window_proxy_prevent(JSContext *ctx, JSValueConst object)
{
    os64_dom_t *source; return window_proxy_access(ctx, object, &source) ? 0 : -1;
}

static int window_proxy_keys(JSContext *ctx, JSPropertyEnum **out, uint32_t *count, JSValueConst object)
{
    *out = NULL; *count = 0;
    os64_dom_t *source;
    DWindowProxy *proxy = window_proxy_access(ctx, object, &source);
    if (!proxy) return -1;
    JSPropertyEnum *own = NULL; uint32_t own_count = 0;
    bool same = window_same_origin(proxy, source);
    if (same && JS_GetOwnPropertyNames(ctx, &own, &own_count, proxy->context->window->window->value,
        JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK) < 0) return -1;
    size_t children;
    if (d_frame_count(proxy->context, ctx, &children) < 0) goto fail;
    size_t total = children + (same ? own_count : 17);
    JSPropertyEnum *keys = js_malloc(ctx, (total ? total : 1) * sizeof(*keys));
    if (!keys) goto fail;
    for (size_t i = 0; i < children; ++i) {
        JSAtom atom = JS_NewAtomUInt32(ctx, (uint32_t)i);
        if (atom == JS_ATOM_NULL) {
            for (size_t j = 0; j < i; ++j) JS_FreeAtom(ctx, keys[j].atom);
            js_free(ctx, keys); goto fail;
        }
        keys[i] = (JSPropertyEnum){.atom = atom, .is_enumerable = true};
    }
    if (same) for (uint32_t i = 0; i < own_count; ++i) keys[children + i] = own[i];
    else for (unsigned i = 0; i < 17; ++i) keys[children + i] = (JSPropertyEnum){.atom = JS_DupAtom(ctx, proxy->keys[i])};
    js_free(ctx, own); *out = keys; *count = (uint32_t)total; return 0;
fail:
    for (uint32_t i = 0; i < own_count; ++i) JS_FreeAtom(ctx, own[i].atom);
    js_free(ctx, own); return -1;
}

static JSClassExoticMethods window_proxy_methods = {
    .get_own_property = window_get_own, .get_own_property_names = window_proxy_keys,
    .get_property = window_proxy_get, .set_property = window_proxy_set, .has_property = window_proxy_has,
    .define_own_property = window_proxy_define, .delete_property = window_proxy_delete,
    .get_prototype = window_proxy_prototype, .set_prototype = window_proxy_set_prototype,
    .is_extensible = window_proxy_extensible, .prevent_extensions = window_proxy_prevent
};

JSValue d_window_proxy(JSContext *ctx, DBrowsingContext *context)
{
    if (!context) return JS_ThrowTypeError(ctx, "Expected a private browsing context");
    if (!d_context(context->window, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (context->proxy) return JS_DupValue(ctx, context->proxy->value);
    os64_dom_t *owner = context->window;
    JSClassID id = os64_js_class_id(&window_proxy_slot);
    const JSClassDef definition = {.class_name = "Window", .exotic = &window_proxy_methods};
    if (!JS_IsRegisteredClass(owner->engine, id) && JS_NewClass(owner->engine, id, &definition) < 0) return JS_ThrowOutOfMemory(ctx);
    DWindowProxy *proxy = d_alloc(owner, sizeof(*proxy));
    if (!proxy) return d_error(ctx, "QuotaExceededError", "Window proxy quota exceeded");
    *proxy = (DWindowProxy){.owner = owner, .context = context};
    /* Reuse bootstrap-captured well-known symbols; lazy child proxy creation
     * must not consult a mutable global Symbol or run author getters. */
    for (unsigned i = 0; i < 17; ++i) {
        proxy->keys[i] = i < 14 ? JS_NewAtom(ctx, window_cross_names[i])
            : JS_DupAtom(ctx, owner->location_exotic->cross_keys[i - 11]);
        if (proxy->keys[i] == JS_ATOM_NULL) goto fail;
    }
    JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, id);
    if (JS_IsException(object)) goto fail;
    JS_SetOpaque(object, proxy);
    /* Marked for the member census from birth, which is how the engine
     * tells a page's question or listing about a window apart; the census
     * answers it as the window's global (classic.c § THE MEMBER CENSUS). A
     * lookup on the proxy never ends on it (get_property), and the mark is
     * asked only in a context whose census is installed. */
    JS_SetMemberMissHeard(object, true);
    DValue *held = d_retain(owner, ctx, object);
    if (!held) goto fail;
    owner->window_proxy_state = proxy; context->proxy = held;
    return JS_DupValue(ctx, held->value);
fail:
    for (unsigned i = 0; i < 17; ++i) JS_FreeAtom(ctx, proxy->keys[i]);
    d_free(owner, proxy); return JS_EXCEPTION;
}

void d_window_proxy_drain(os64_dom_t *dom)
{
    DWindowProxy *proxy = dom->window_proxy_state;
    if (!proxy) return;
    for (unsigned i = 0; i < 17; ++i) { JS_FreeAtomRT(dom->engine, proxy->keys[i]); proxy->keys[i] = JS_ATOM_NULL; }
}

static void window_proxy_free(os64_dom_t *dom)
{
    DWindowProxy *proxy = dom->window_proxy_state;
    if (!proxy) return;
    while (proxy->cache) {
        DWindowDescriptor *at = proxy->cache; proxy->cache = at->next; d_free(dom, at);
    }
    d_free(dom, proxy); dom->window_proxy_state = NULL;
}
