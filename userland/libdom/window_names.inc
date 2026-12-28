/* Window's named properties live between Window.prototype and EventTarget's
 * prototype (WebIDL § named properties object), not on the raw global. The
 * opaque DValue holds the ordinary class-string backing and its document
 * owner through grouped teardown; the exotic itself has no own engine slots.
 * Which elements supply a name is the name index's to answer
 * (window_index.inc); what is visible and what a hit returns is here. Every
 * binding's Window has the object, with an origin or without: named access
 * to the document's elements is the Window's own. A binding with no origin
 * (yonder's frames off) has no browsing context, so no child and no frame
 * is ever found for it, and its elements alone answer. The object's own
 * prototype link is immutable in every binding (WebIDL § named properties
 * object); the links of the prototypes around it are immutable only in an
 * origin-bearing one (d_global_prototype). The object sits in the global's
 * chain, and the engine still hears a read of the global that misses on it
 * (`window.x`: libjs patch 0064 hears a walk that resumed at it as the
 * global's miss). */
static JSClassID window_names_slot, global_prototype_slot;

/* The first child with a name decides whether that name is supported. A
 * later same-origin duplicate cannot make an earlier foreign child visible. */
static DBrowsingContext *window_named_child(os64_dom_t *dom, const char *name, size_t length)
{
    DBrowsingContext *context = window_document_context(dom);
    for (DBrowsingContext *at = context ? context->first_child : NULL; at; at = at->next_sibling)
        if (at->name_length == length && !os64_memcmp(at->name, name, length)) return at;
    return NULL;
}

/* Whether the key names something: an element of the document tree (how
 * many, in `count`), or a frame, which comes first (HTML § 7.2.2.3). Without
 * a hook a frame is a child context (in `child`), visible when same-origin.
 * With one it is the document tree's frame of that name
 * (window_frame_by_name): its live context in `child`, under the same rule,
 * or the iframe no context holds yet in `frame`, which is visible, since the
 * context the hook makes for it is the page's to know. The key's text is
 * made only for a document that has a child or a frame name to ask. -1 with
 * an exception pending. */
static int window_names_supplied(os64_dom_t *dom, JSContext *ctx, DWindowKey *key, uint32_t *count,
    DBrowsingContext **child, const os64_html_node_t **frame)
{
    *child = NULL;
    *frame = NULL;
    uint8_t frames;
    if (window_names_count(dom, ctx, key, count, &frames) < 0) return -1;
    DBrowsingContext *context = window_document_context(dom);
    /* Whether frames are counted is asked only of a name with a child
     * context or a frame to find, so a miss on a page with neither (the
     * common lookup) pays nothing for it. */
    if (context == NULL || (context->first_child == NULL && !frames)) return *count != 0;
    bool counted = d_frames_counted(context);
    if (context->first_child == NULL && !counted) return *count != 0;
    if (window_key_text(ctx, key) < 0) return -1;
    if (key->text == NULL || !key->length) return *count != 0;
    if (!counted) *child = window_named_child(dom, key->text, key->length);
    else if (frames || window_named_child(dom, key->text, key->length)) {
        if (window_frame_by_name(ctx, context, key->text, key->length, child, frame) < 0) return -1;
        if (*frame) return 1;
    }
    return *count || (*child && dom->binding_origin && (*child)->window->binding_origin &&
                      way_origin_same(dom->binding_origin, (*child)->window->binding_origin));
}

/* Visibility inspects own descriptors, never getters. Named-properties objects
 * on the prototype chain are skipped; asking them again would recurse through
 * this same algorithm. Retain each prototype while a host-injected Proxy may
 * reenter, mutate the document or replace a browsing context. */
static int window_name_visible(os64_dom_t *dom, JSContext *ctx, JSAtom key)
{
    int own = JS_GetOwnProperty(ctx, NULL, dom->window->value, key);
    if (own != 0) return own < 0 ? -1 : 0;
    JSValue at = JS_GetPrototype(ctx, dom->window->value);
    size_t steps = 0;
    while (!JS_IsNull(at)) {
        if (JS_IsException(at)) return -1;
        if (window_names_poll(dom, ctx, &steps) < 0) { JS_FreeValue(ctx, at); return -1; }
        if (!JS_GetOpaque(at, os64_js_class_id(&window_names_slot))) {
            own = JS_GetOwnProperty(ctx, NULL, at, key);
            if (own != 0) { JS_FreeValue(ctx, at); return own < 0 ? -1 : 0; }
        }
        JSValue next = JS_GetPrototype(ctx, at);
        JS_FreeValue(ctx, at); at = next;
    }
    return 1;
}

static int window_names_get_own(JSContext *ctx, JSPropertyDescriptor *desc,
    JSValueConst object, JSAtom key)
{
    DValue *backing = JS_GetOpaque(object, os64_js_class_id(&window_names_slot));
    if (!backing) return -1;
    int own = JS_GetOwnProperty(ctx, desc, backing->value, key);
    if (own != 0) return own;
    /* A binding that cannot lend its context (closed, cancelled, departed)
     * names nothing. Throwing would make every read of a global the window
     * lacks throw with it, the host's reads after a cancelled run included,
     * since the walk passes through here on its way up. */
    if (!d_context_usable(backing->dom, ctx)) return 0;
    os64_dom_t *dom = backing->dom;
    DWindowKey name = {.atom = key, .value = JS_UNDEFINED};
    uint32_t count;
    DBrowsingContext *child;
    const os64_html_node_t *frame;
    int result = window_names_supplied(dom, ctx, &name, &count, &child, &frame);
    if (result <= 0) goto done;
    result = window_name_visible(dom, ctx, key);
    if (result <= 0) goto done;
    /* Descriptor/prototype traps can change membership. Re-resolve before
     * wrapping a node or returning a context's stable proxy. */
    result = window_names_supplied(dom, ctx, &name, &count, &child, &frame);
    if (result <= 0 || !desc) goto done;
    /* A frame no context holds is offered to the hook, and the name resolved
     * again: the offer leaves the iframe holding a context or refused, which
     * names nothing, so the next answer is another frame or an element. An
     * offer that does neither (under a provider loan) leaves the elements. */
    for (const os64_html_node_t *offered = NULL; frame && frame != offered;) {
        offered = frame;
        if (d_frame_ask(dom, ctx, frame) < 0) { result = -1; goto done; }
        result = window_names_supplied(dom, ctx, &name, &count, &child, &frame);
        if (result <= 0) goto done;
    }
    if (frame && !count) { result = 0; goto done; }
    JSValue value;
    if (child) value = d_window_proxy(ctx, child);
    else if (count > 1)
        value = window_key_text(ctx, &name) < 0 ? JS_EXCEPTION
            : d_special_collection(dom, ctx, dom->document->document, D_QUERY_WINDOW_NAMES, name.text, NULL);
    else {
        const os64_html_node_t *first;
        result = window_names_first(dom, ctx, &name, &first);
        if (result <= 0) goto done;
        value = d_wrap(dom, ctx, first);
    }
    if (JS_IsException(value)) { result = -1; goto done; }
    *desc = (JSPropertyDescriptor){.flags = JS_PROP_C_W_E,
        .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
done:
    window_key_free(ctx, &name);
    return result;
}

static int window_names_keys(JSContext *ctx, JSPropertyEnum **keys, uint32_t *count, JSValueConst object)
{
    DValue *backing = JS_GetOpaque(object, os64_js_class_id(&window_names_slot));
    if (!backing) return -1;
    /* OrdinaryOwnPropertyKeys sees the class string, not virtual DOM names,
     * so the list asks nothing of the binding and needs no context. */
    return JS_GetOwnPropertyNames(ctx, keys, count, backing->value, JS_GPN_STRING_MASK | JS_GPN_SYMBOL_MASK);
}

static int window_names_define(JSContext *ctx, JSValueConst object, JSAtom key,
    JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    DValue *backing = JS_GetOpaque(object, os64_js_class_id(&window_names_slot));
    if (!backing || !d_context(backing->dom, ctx, OS64_JS_ABI_ID)) return -1;
    /* Delegate refusal to the empty nonextensible guard so the engine honors
     * Object.defineProperty's throw flag and strict/sloppy assignment modes. */
    return JS_DefineProperty(ctx, backing->dom->index_guard->value, key, value, getter, setter, flags);
}

static int window_names_delete(JSContext *ctx, JSValueConst object, JSAtom key)
{
    (void)ctx; (void)object; (void)key;
    return 0;
}

static int window_names_prevent(JSContext *ctx, JSValueConst object)
{
    (void)ctx; (void)object;
    return 0;
}

static int global_immutable_prototype(JSContext *ctx, JSValueConst object, JSValueConst prototype)
{
    JSValue current = JS_GetPrototype(ctx, object);
    if (JS_IsException(current)) return -1;
    bool same = JS_IsNull(current) ? JS_IsNull(prototype) :
        JS_IsObject(prototype) && JS_VALUE_GET_PTR(current) == JS_VALUE_GET_PTR(prototype);
    JS_FreeValue(ctx, current);
    return same;
}

static JSClassExoticMethods window_names_methods = {
    .get_own_property = window_names_get_own, .get_own_property_names = window_names_keys,
    .define_own_property = window_names_define, .delete_property = window_names_delete,
    .set_prototype = global_immutable_prototype, .prevent_extensions = window_names_prevent
};
static JSClassExoticMethods global_prototype_methods = {.set_prototype = global_immutable_prototype};

JSValue d_global_prototype(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    if (!dom->binding_origin)
        return JS_IsUndefined(prototype) ? JS_NewObject(ctx) : JS_NewObjectProto(ctx, prototype);
    JSClassID id = os64_js_class_id(&global_prototype_slot);
    const JSClassDef definition = {.class_name = "Object", .exotic = &global_prototype_methods};
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0)
        return JS_ThrowOutOfMemory(ctx);
    if (!JS_IsUndefined(prototype)) return JS_NewObjectProtoClass(ctx, prototype, id);
    JSValue ordinary = JS_NewObject(ctx);
    if (JS_IsException(ordinary)) return ordinary;
    JSValue parent = JS_GetPrototype(ctx, ordinary);
    JS_FreeValue(ctx, ordinary);
    JSValue result = JS_NewObjectProtoClass(ctx, parent, id);
    JS_FreeValue(ctx, parent);
    return result;
}

JSValue d_window_named_prototype(os64_dom_t *dom, JSContext *ctx, JSValueConst parent)
{
    JSClassID id = os64_js_class_id(&window_names_slot);
    const JSClassDef definition = {.class_name = "WindowProperties", .exotic = &window_names_methods};
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0)
        return JS_ThrowOutOfMemory(ctx);
    JSValue ordinary = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(ordinary)) return ordinary;
    if (d_string_tag(ctx, ordinary, "WindowProperties") < 0) { JS_FreeValue(ctx, ordinary); return JS_EXCEPTION; }
    DValue *backing = d_retain(dom, ctx, ordinary);
    if (!backing) return JS_EXCEPTION;
    JSValue names = JS_NewObjectProtoClass(ctx, parent, id);
    if (JS_IsException(names)) return names;
    JS_SetOpaque(names, backing);
    JSValue result = d_global_prototype(dom, ctx, names);
    JS_FreeValue(ctx, names);
    return result;
}
