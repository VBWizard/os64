/* WINDOWS A SCRIPT OPENS (dom/windows.h; WINDOW_OPEN.md § WO.2, as built):
 * window.open, the handle a page holds for a window the host started, the
 * mirror Location behind the handle's `location`, and an opened window's
 * own `opener` and `close()`.
 *
 * THE HANDLE is a "Window" of its own class, with the shape a cross-origin
 * WindowProxy has (window_cross_names' 17 keys) whatever the two origins
 * are: the other window is another program, so no reader is ever the same
 * window as it. It holds the host's token for its link and nothing else of
 * the link; `closed` and `location` ask the provider's `state` at each read.
 *
 * ONE HANDLE A LINK, WHILE SCRIPT HOLDS ONE. A handle is listed on its
 * holder's list (DHandleList): the browsing context the link is filed under,
 * or the binding itself for one with no context. d_handle finds a listed one
 * or makes one, so window.open, open("", name), `opener` and a message's
 * source agree while a page holds the object. The list is weak: the
 * finalizer unlists, and nothing else holds a handle, so one nobody holds is
 * collected and the next d_handle makes another no script can tell apart.
 * What a handle holds (its descriptor functions, its Location, its href
 * string) it TRACES (handle_mark) rather than roots, since those functions
 * carry the handle as their data and a root would keep every handle a page
 * ever made. A drain (d_handles_drain) clears every listed handle's list and
 * link before any record is freed, so a finalizer that runs later touches
 * nothing freed and the handle reads closed.
 *
 * THE MIRROR LOCATION gives a reader of another origin than the mirror's
 * document what a cross-origin Location gives (the href setter, replace(),
 * `then` and three symbols as undefined), and a reader of the mirror's
 * origin also href, the parts, toString() and assign(). Every other key,
 * reload() and ancestorOrigins among them, and the part setters throw
 * SecurityError for every reader (DEBTS.md). A navigation
 * through it is resolved against the entry document and asked of the host
 * as the link's NAVIGATE, the incumbent its source. A CLOSED MIRROR IS AN
 * EMPTY LOCATION FOR EVERY READER: the same-origin keys, every read ""
 * and `origin` "null", and a navigation asked of a host that answers
 * CLOSED; so a page polling `w.location.href` and then `w.closed` reaches
 * its `closed` check. The keys it does not have, and the part setters,
 * still throw.
 *
 * A POLL COSTS NO ALLOCATION. Past the first read in a realm, `w.closed` is
 * one call into the host's table, and `w.location.href` from the mirror's
 * origin one call, the origin check (mirror_same) and the href string kept
 * from the last read while the state's serial has not moved. */
static JSClassID handle_slot, mirror_slot;

/* The handle's keys, window_cross_names' order. */
enum {
    HK_WINDOW, HK_SELF, HK_LOCATION, HK_CLOSE, HK_CLOSED, HK_FOCUS, HK_BLUR, HK_FRAMES, HK_LENGTH, HK_TOP,
    HK_OPENER, HK_PARENT, HK_POST, HK_THEN, HK_TAG, HK_HAS_INSTANCE, HK_SPREADABLE, HK_COUNT
};

/* The mirror Location's keys: the six a cross-origin Location shows first,
 * then the ones a reader of the mirror's origin, or of a closed mirror,
 * also reads. */
enum {
    MK_HREF, MK_REPLACE, MK_THEN, MK_TAG, MK_HAS_INSTANCE, MK_SPREADABLE, MK_ORIGIN, MK_PROTOCOL, MK_HOST,
    MK_HOSTNAME, MK_PORT, MK_PATHNAME, MK_SEARCH, MK_HASH, MK_TO_STRING, MK_ASSIGN, MK_COUNT
};
#define MK_CROSS 6

static const char *const mirror_names[MK_COUNT] = {
    "href", "replace", "then", NULL, NULL, NULL, "origin", "protocol", "host", "hostname", "port", "pathname",
    "search", "hash", "toString", "assign"
};

/* A part key's Location member (url_part). */
static int mirror_part(unsigned key)
{
    static const int parts[] = {L_ORIGIN, L_PROTOCOL, L_HOST, L_HOSTNAME, L_PORT, L_PATHNAME, L_SEARCH, L_HASH};
    return parts[key - MK_ORIGIN];
}

/* One reader's functions for one key, made in the reader's realm the first
 * time it reads the key: a method's value, an accessor's getter and setter.
 * Engine memory, freed by the object's finalizer. */
typedef struct DHandleDescriptor {
    struct DHandleDescriptor *next;
    os64_dom_t *reader;
    unsigned key;
    JSValue parts[3];
} DHandleDescriptor;

struct DHandle {
    struct DHandle *previous, *next;
    DHandleList *list;                 /* NULL once drained */
    JSValue object;                    /* the handle itself, not counted: the list is weak */
    os64_dom_link_t link;
    bool parent;                       /* the opened window's handle for its opener, else a child's */
    JSAtom keys[HK_COUNT];
    DHandleDescriptor *cache;
    JSValue location;                  /* the mirror Location, made at the first read */
    JSValue href;                      /* the mirror's address as last read */
    uint64_t href_serial;              /* the state serial `href` was made at */
    const os64_dom_t *same_reader;     /* a binding with no origin settings found of the mirror's origin */
    uint64_t same_serial;              /* the state serial it was found at */
};

typedef struct {
    JSValue handle;
    JSAtom keys[MK_COUNT];
    DHandleDescriptor *cache;
} DMirror;

static DHandle *handle_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&handle_slot));
}

static DMirror *mirror_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&mirror_slot));
}

/* The list a binding files its links' handles under: its browsing
 * context's, or its own when it has none. */
static DHandleList *handle_list(os64_dom_t *dom)
{
    DBrowsingContext *context = dom->browsing_context;
    DHandleList *list = context ? &context->handles : &dom->handles;
    if (context) list->context = context;
    else list->dom = dom;
    return list;
}

/* The binding whose provider answers for a handle's link: the holder
 * context's document now, or the holder binding; NULL once drained, and for
 * a context with no document. */
static os64_dom_t *handle_holder(const DHandle *h)
{
    if (!h->list) return NULL;
    if (h->list->context) return h->list->context->discarded ? NULL : h->list->context->active;
    return h->list->dom;
}

/* A binding of the holder's runtime and cluster, whatever document the
 * holder shows now: what the realm searches and the key atoms start from. */
static os64_dom_t *handle_any(const DHandle *h)
{
    if (!h->list) return NULL;
    return h->list->context ? h->list->context->window : h->list->dom;
}

static void handle_unlist(DHandle *h)
{
    if (!h->list) return;
    if (h->previous) h->previous->next = h->next;
    else h->list->first = h->next;
    if (h->next) h->next->previous = h->previous;
    h->previous = h->next = NULL;
    h->list = NULL;
}

void d_handles_drain(DHandleList *list)
{
    while (list->first) {
        DHandle *h = list->first;
        list->first = h->next;
        h->previous = h->next = NULL;
        h->list = NULL;
        h->link = OS64_DOM_NO_LINK;
    }
}

/* The provider's state for the handle's link, under a loan the caller
 * leaves with handle_leave when it returns a holder: the address is the
 * host's, read while the loan holds. NULL, and `out` closed, for a handle
 * drained, a holder with no document or no provider, and a holder whose
 * document is not delivering. */
static os64_dom_t *handle_ask(const DHandle *h, os64_dom_window_state_t *out)
{
    *out = (os64_dom_window_state_t){.closed = true, .address = "", .origin = {.opaque = true}};
    os64_dom_t *holder = handle_holder(h);
    if (!holder || h->link == OS64_DOM_NO_LINK || !holder->windows.state || !d_provider_enter(holder))
        return NULL;
    holder->windows.state(holder->windows.opaque, h->link, out);
    if (out->closed || !out->address) {
        out->closed = true;
        out->address = "";
        out->origin = (way_origin_t){.opaque = true};
    }
    return holder;
}

static void handle_leave(os64_dom_t *holder)
{
    if (holder) d_provider_leave(holder);
}

bool d_handle_live(struct DHandle *h)
{
    os64_dom_window_state_t state;
    os64_dom_t *holder = handle_ask(h, &state);
    handle_leave(holder);
    return !state.closed;
}

os64_dom_link_t d_handle_link(const DHandle *h)
{
    return h->list != NULL ? h->link : OS64_DOM_NO_LINK;
}

os64_dom_link_answer_t d_handle_tell(struct DHandle *h, const os64_dom_link_ask_t *ask)
{
    os64_dom_t *holder = handle_holder(h);
    if (!holder || h->link == OS64_DOM_NO_LINK || !holder->windows.link || !d_provider_enter(holder))
        return OS64_DOM_LINK_CLOSED;
    os64_dom_link_answer_t answer = holder->windows.link(holder->windows.opaque, h->link, ask);
    d_provider_leave(holder);
    return answer;
}

/* The binding whose realm reads: the current realm's, in a cluster, a
 * removed or navigated-away frame's included, since what it is asked is an
 * origin (Chrome 159's such code reads an opened window's `opener`: kit
 * chrome_f36_retired.txt, `open`); the binding itself without origin
 * settings, which shares its runtime with no other. NULL with a
 * SecurityError pending. */
static os64_dom_t *handle_reader(const DHandle *h, JSContext *ctx)
{
    os64_dom_t *any = handle_any(h);
    os64_dom_t *reader = !any ? NULL : any->binding_origin ? d_origin_binding(any, OS64_JS_SETTINGS_CURRENT) : any;
    if (!reader) window_denied(ctx);
    return reader;
}

/* The origin a binding's script is judged by: its origin settings, or its
 * address's origin without them (message.c's rule). */
static void reader_origin(const os64_dom_t *reader, way_origin_t *out)
{
    if (reader->binding_origin) *out = *reader->binding_origin;
    else way_origin_of(page_url(reader), 0, out);
}

/* The well-known symbol `i` (toStringTag, hasInstance, isConcatSpreadable)
 * as the binding took it before any page ran. */
static JSAtom handle_symbol(const os64_dom_t *dom, unsigned i)
{
    return dom->location_exotic ? dom->location_exotic->cross_keys[3 + i] : dom->handle_symbols[i];
}

static int key_index(const JSAtom *keys, unsigned count, JSAtom key)
{
    for (unsigned i = 0; i < count; i++)
        if (keys[i] == key) return (int)i;
    return -1;
}

static DHandleDescriptor *descriptor_find(DHandleDescriptor *cache, const os64_dom_t *reader, unsigned key)
{
    while (cache && !(cache->reader == reader && cache->key == key)) cache = cache->next;
    return cache;
}

static void descriptors_free(JSRuntime *rt, DHandleDescriptor *cache)
{
    while (cache) {
        DHandleDescriptor *next = cache->next;
        for (unsigned i = 0; i < 3; i++) JS_FreeValueRT(rt, cache->parts[i]);
        js_free_rt(rt, cache);
        cache = next;
    }
}

static void descriptors_mark(JSRuntime *rt, const DHandleDescriptor *cache, JS_MarkFunc *mark)
{
    for (; cache; cache = cache->next)
        for (unsigned i = 0; i < 3; i++) JS_MarkValue(rt, cache->parts[i], mark);
}

/* A new entry for `reader` and `key` whose parts are `fn` functions of the
 * reader's realm, data the reader's anchor and `object`: a method's value
 * (`method`), or a getter (`getter`) and a setter (`setter`). A method is
 * named for its operation, as HTML's cross-origin functions are. */
static DHandleDescriptor *descriptor_make(JSContext *ctx, DHandleDescriptor **cache, os64_dom_t *reader,
    unsigned key, JSValueConst object, JSCFunctionData *fn, JSAtom name, bool method, bool getter, bool setter,
    int length)
{
    JSContext *realm = os64_js_query_realm_context(&reader->query, reader->realm);
    if (!realm) { window_denied(ctx); return NULL; }
    DHandleDescriptor *entry = js_mallocz(ctx, sizeof(*entry));
    if (!entry) return NULL;
    *entry = (DHandleDescriptor){.reader = reader, .key = key,
                                 .parts = {JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED}};
    JSValue data[2] = {reader->anchor->value, (JSValue)object};
    bool wanted[3] = {method, getter, setter};
    for (unsigned i = 0; i < 3; i++) {
        if (!wanted[i]) continue;
        JSValue made = JS_NewCFunctionDataOwnRealm(realm, fn, i == 0 ? length : i == 2 ? 1 : 0,
                                                   (int)key | (i == 2 ? D_SET : 0), 2, data);
        if (!JS_IsException(made) && i == 0) {
            JSValue text = JS_AtomToString(realm, name);
            if (JS_IsException(text) || JS_DefinePropertyValueStr(realm, made, "name", text, JS_PROP_CONFIGURABLE) < 0) {
                JS_FreeValue(ctx, made);
                made = JS_EXCEPTION;
            }
        }
        if (JS_IsException(made)) {
            for (unsigned j = 0; j < 3; j++) JS_FreeValue(ctx, entry->parts[j]);
            js_free(ctx, entry);
            return NULL;
        }
        entry->parts[i] = made;
    }
    entry->next = *cache;
    *cache = entry;
    return entry;
}

static void descriptor_fill(JSContext *ctx, const DHandleDescriptor *entry, JSPropertyDescriptor *desc, bool method)
{
    *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE | (method ? 0 : JS_PROP_GETSET),
        .value = JS_DupValue(ctx, entry->parts[0]), .getter = JS_DupValue(ctx, entry->parts[1]),
        .setter = JS_DupValue(ctx, entry->parts[2])};
}

static void undefined_fill(JSPropertyDescriptor *desc)
{
    if (desc) *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE, .value = JS_UNDEFINED,
                                             .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
}

/* NAVIGATE through a handle: `value` converted, resolved against the entry
 * document (a failure is SyntaxError), and asked of the host with the
 * incumbent as its source. A closed link does nothing; one the host refuses
 * (the source's sandbox) throws SecurityError. A removed or navigated-away
 * frame's code navigates nothing and is told nothing, as a window's own
 * Location answers it (window.c, location_member). */
static JSValue handle_navigate(DHandle *h, os64_dom_t *reader, JSContext *ctx, JSValueConst value, bool replace)
{
    DString text = {0};
    if (!d_string_text(reader, ctx, value, &text, true)) return JS_EXCEPTION;
    os64_dom_t *entry = reader->binding_origin ? origin_settings(reader, OS64_JS_SETTINGS_ENTRY) : reader;
    os64_dom_t *source = reader->binding_origin ? origin_settings(reader, OS64_JS_SETTINGS_INCUMBENT) : reader;
    if (!source && d_origin_binding(reader, OS64_JS_SETTINGS_INCUMBENT)) {
        d_string_free(reader, &text);
        return JS_UNDEFINED;
    }
    if (!entry || !source || !d_delivery_active(entry) || !d_delivery_active(source)) {
        d_string_free(reader, &text);
        return navigation_denied(ctx);
    }
    char address[OS64_DOM_URL_MAX];
    bool resolved = os64_dom_resolve(entry->document, page_base(entry), text.data ? text.data : "", address,
                                     sizeof(address));
    d_string_free(reader, &text);
    if (!resolved) return d_error(ctx, "SyntaxError", "The address cannot be resolved against the entry document");
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_NAVIGATE, .source = source, .address = address,
                               .replace = replace};
    if (d_handle_tell(h, &ask) == OS64_DOM_LINK_REFUSED) return navigation_denied(ctx);
    return JS_UNDEFINED;
}

/* `opener` read through a handle: a child's is the window holding it (its
 * context's WindowProxy, or the binding's own window); the opened window's
 * handle for its opener answers null, as a window's opener's opener is no
 * business of the opened one's. */
static JSValue handle_opener(const DHandle *h, JSContext *ctx)
{
    if (h->parent || !h->list) return JS_NULL;
    if (h->list->context) return h->list->context->discarded ? JS_NULL : d_window_proxy(ctx, h->list->context);
    return d_window_identity(h->list->dom, ctx);
}

static JSValue handle_location(DHandle *h, JSContext *ctx);

/* What a key of the handle answers, for a getter, a method's call and a
 * get alike. */
static JSValue handle_answer(DHandle *h, os64_dom_t *reader, JSContext *ctx, unsigned key, int argc,
                             JSValueConst *argv)
{
    switch (key) {
    case HK_WINDOW: case HK_SELF: case HK_FRAMES: case HK_TOP: case HK_PARENT:
        return JS_DupValue(ctx, h->object);
    case HK_LOCATION: return handle_location(h, ctx);
    case HK_CLOSE:
        /* A window does not close its opener. The incumbent asks, whose
         * sandbox the host holds the close to. */
        if (!h->parent) {
            os64_dom_t *source = reader->binding_origin ? origin_settings(reader, OS64_JS_SETTINGS_INCUMBENT) : reader;
            os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_CLOSE, .source = source};
            if (source) (void)d_handle_tell(h, &ask);
        }
        return JS_UNDEFINED;
    case HK_CLOSED: return JS_NewBool(ctx, !d_handle_live(h));
    case HK_FOCUS: {
        os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_FOCUS};
        (void)d_handle_tell(h, &ask);
        return JS_UNDEFINED;
    }
    case HK_BLUR: return JS_UNDEFINED;
    case HK_LENGTH: return JS_NewInt32(ctx, 0);
    case HK_OPENER: return handle_opener(h, ctx);
    case HK_POST: return d_link_post(reader, ctx, h, argc, argv);
    default: return JS_UNDEFINED;
    }
}

/* The handle's descriptor functions: they act on the handle they were made
 * for, whatever receiver they are called with, as window_cross_call's do. */
static JSValue handle_call(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    (void)self;
    os64_dom_t *reader = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!reader) return JS_EXCEPTION;
    DHandle *h = handle_of(data[1]);
    if (!h) return JS_ThrowTypeError(ctx, "Expected a Window");
    if (magic & D_SET) return handle_navigate(h, reader, ctx, argc ? argv[0] : JS_UNDEFINED, false);
    return handle_answer(h, reader, ctx, (unsigned)magic, argc, argv);
}

static bool handle_method(unsigned key)
{
    return key == HK_CLOSE || key == HK_FOCUS || key == HK_BLUR || key == HK_POST;
}

static DHandleDescriptor *handle_descriptor(DHandle *h, JSContext *ctx, os64_dom_t *reader, unsigned key)
{
    DHandleDescriptor *entry = descriptor_find(h->cache, reader, key);
    if (entry) return entry;
    bool method = handle_method(key);
    return descriptor_make(ctx, &h->cache, reader, key, h->object, handle_call, h->keys[key], method, !method,
                           key == HK_LOCATION, key == HK_POST ? 1 : 0);
}

static int handle_get_own(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom key)
{
    DHandle *h = handle_of(object);
    os64_dom_t *reader = h ? handle_reader(h, ctx) : NULL;
    if (!reader) return -1;
    int index = key_index(h->keys, HK_COUNT, key);
    if (index < 0) { window_denied(ctx); return -1; }
    if (index >= HK_THEN) { undefined_fill(desc); return 1; }
    DHandleDescriptor *entry = handle_descriptor(h, ctx, reader, (unsigned)index);
    if (!entry) return -1;
    if (desc) descriptor_fill(ctx, entry, desc, handle_method((unsigned)index));
    return 1;
}

static JSValue handle_get(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst receiver)
{
    (void)receiver;
    DHandle *h = handle_of(object);
    os64_dom_t *reader = h ? handle_reader(h, ctx) : NULL;
    if (!reader) return JS_EXCEPTION;
    int index = key_index(h->keys, HK_COUNT, key);
    if (index < 0) return window_denied(ctx);
    if (index >= HK_THEN) return JS_UNDEFINED;
    if (!handle_method((unsigned)index)) return handle_answer(h, reader, ctx, (unsigned)index, 0, NULL);
    DHandleDescriptor *entry = handle_descriptor(h, ctx, reader, (unsigned)index);
    return entry ? JS_DupValue(ctx, entry->parts[0]) : JS_EXCEPTION;
}

static int handle_has(JSContext *ctx, JSValueConst object, JSAtom key)
{
    DHandle *h = handle_of(object);
    if (!h || !handle_reader(h, ctx)) return -1;
    if (key_index(h->keys, HK_COUNT, key) >= 0) return 1;
    window_denied(ctx);
    return -1;
}

/* Only `location` has a setter, and it navigates. */
static int handle_set(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst receiver,
                      int flags)
{
    (void)receiver; (void)flags;
    DHandle *h = handle_of(object);
    os64_dom_t *reader = h ? handle_reader(h, ctx) : NULL;
    if (!reader) return -1;
    if (key != h->keys[HK_LOCATION]) { window_denied(ctx); return -1; }
    JSValue result = handle_navigate(h, reader, ctx, value, false);
    if (JS_IsException(result)) return -1;
    JS_FreeValue(ctx, result);
    return 1;
}

static int handle_define(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst getter,
                         JSValueConst setter, int flags)
{
    (void)object; (void)key; (void)value; (void)getter; (void)setter; (void)flags;
    window_denied(ctx);
    return -1;
}

static int handle_delete(JSContext *ctx, JSValueConst object, JSAtom key)
{
    (void)object; (void)key;
    window_denied(ctx);
    return -1;
}

static int handle_keys(JSContext *ctx, JSPropertyEnum **out, uint32_t *count, JSValueConst object)
{
    *out = NULL;
    *count = 0;
    DHandle *h = handle_of(object);
    if (!h || !handle_reader(h, ctx)) return -1;
    JSPropertyEnum *keys = js_malloc(ctx, HK_COUNT * sizeof(*keys));
    if (!keys) return -1;
    for (unsigned i = 0; i < HK_COUNT; i++) keys[i] = (JSPropertyEnum){.atom = JS_DupAtom(ctx, h->keys[i])};
    *out = keys;
    *count = HK_COUNT;
    return 0;
}

static JSValue handle_prototype(JSContext *ctx, JSValueConst object)
{
    DHandle *h = handle_of(object);
    return h && handle_reader(h, ctx) ? JS_NULL : JS_EXCEPTION;
}

static int handle_set_prototype(JSContext *ctx, JSValueConst object, JSValueConst value)
{
    JSValue current = handle_prototype(ctx, object);
    return JS_IsException(current) ? -1 : JS_IsNull(value);
}

static int handle_extensible(JSContext *ctx, JSValueConst object)
{
    DHandle *h = handle_of(object);
    return h && handle_reader(h, ctx) ? 1 : -1;
}

static int handle_prevent(JSContext *ctx, JSValueConst object)
{
    DHandle *h = handle_of(object);
    return h && handle_reader(h, ctx) ? 0 : -1;
}

static void handle_finalizer(JSRuntime *rt, JSValue value)
{
    DHandle *h = handle_of(value);
    if (!h) return;
    handle_unlist(h);
    descriptors_free(rt, h->cache);
    JS_FreeValueRT(rt, h->location);
    JS_FreeValueRT(rt, h->href);
    for (unsigned i = 0; i < HK_COUNT; i++) JS_FreeAtomRT(rt, h->keys[i]);
    JS_SetOpaque(value, NULL);
    js_free_rt(rt, h);
}

static void handle_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DHandle *h = handle_of(value);
    if (!h) return;
    descriptors_mark(rt, h->cache, mark);
    JS_MarkValue(rt, h->location, mark);
}

static JSClassExoticMethods handle_methods = {
    .get_own_property = handle_get_own, .get_own_property_names = handle_keys,
    .get_property = handle_get, .set_property = handle_set, .has_property = handle_has,
    .define_own_property = handle_define, .delete_property = handle_delete,
    .get_prototype = handle_prototype, .set_prototype = handle_set_prototype,
    .is_extensible = handle_extensible, .prevent_extensions = handle_prevent
};

/* ── The mirror Location ─────────────────────────────────────────────── */

/* Whether the reader may read the mirror: its document of the reader's
 * origin, or no document at all, since a closed mirror is an empty Location
 * with nothing left to guard. A binding with no origin settings is judged
 * by its address, which is a parse and an allocation, so a yes for an open
 * mirror is kept for the state's serial (the serial moves with the origin);
 * a no is asked again, as a refused allocation answers no, and a closed
 * mirror's yes is not kept, since its serial may be the open one's. */
static bool mirror_same(DHandle *h, const os64_dom_window_state_t *state, const os64_dom_t *reader)
{
    if (state->closed) return true;
    if (!reader->binding_origin && h->same_reader == reader && h->same_serial == state->serial) return true;
    way_origin_t origin;
    reader_origin(reader, &origin);
    bool same = way_origin_same(&state->origin, &origin);
    if (same && !reader->binding_origin) {
        h->same_reader = reader;
        h->same_serial = state->serial;
    }
    return same;
}

/* The mirror's address as a string: the one kept from the last read while
 * the serial has not moved. */
static JSValue mirror_href(DHandle *h, JSContext *ctx, const os64_dom_window_state_t *state)
{
    if (JS_IsUndefined(h->href) || h->href_serial != state->serial) {
        JSValue made = JS_NewString(ctx, state->address);
        if (JS_IsException(made)) return made;
        JS_FreeValue(ctx, h->href);
        h->href = made;
        h->href_serial = state->serial;
    }
    return JS_DupValue(ctx, h->href);
}

/* A read a reader of the mirror's origin may make: href and toString's
 * answer, or a part. SecurityError for any other reader. A closed mirror
 * answers every reader "", and "null" for its origin, as Firefox does
 * (Chrome keeps the last address: WINDOW_OPEN.md § WO.2, as built). */
static JSValue mirror_read(DHandle *h, os64_dom_t *reader, JSContext *ctx, unsigned key)
{
    os64_dom_window_state_t state;
    os64_dom_t *holder = handle_ask(h, &state);
    JSValue result;
    char origin[WAY_ORIGIN_TEXT_MAX];
    if (!mirror_same(h, &state, reader)) result = navigation_denied(ctx);
    else if (state.closed) result = JS_NewString(ctx, key == MK_ORIGIN ? "null" : "");
    else if (key == MK_HREF || key == MK_TO_STRING) result = mirror_href(h, ctx, &state);
    /* The document's origin, which an about:blank's address does not say. */
    else if (key == MK_ORIGIN)
        result = JS_NewString(ctx, way_origin_serialize(&state.origin, origin, sizeof(origin)) ? origin : "null");
    else result = url_part(ctx, state.address, mirror_part(key));
    handle_leave(holder);
    return result;
}

static bool mirror_reader_same(DHandle *h, os64_dom_t *reader)
{
    os64_dom_window_state_t state;
    os64_dom_t *holder = handle_ask(h, &state);
    bool same = mirror_same(h, &state, reader);
    handle_leave(holder);
    return same;
}

static DHandle *mirror_handle(JSValueConst object, DMirror **m)
{
    *m = mirror_of(object);
    return *m ? handle_of((*m)->handle) : NULL;
}

static JSValue mirror_call(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    (void)self;
    os64_dom_t *reader = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!reader) return JS_EXCEPTION;
    DMirror *m;
    DHandle *h = mirror_handle(data[1], &m);
    if (!h) return JS_ThrowTypeError(ctx, "Expected a Location");
    JSValueConst value = argc ? argv[0] : JS_UNDEFINED;
    if (magic & D_SET) return handle_navigate(h, reader, ctx, value, false);
    if (magic == MK_REPLACE) return handle_navigate(h, reader, ctx, value, true);
    if (magic == MK_ASSIGN)
        return mirror_reader_same(h, reader) ? handle_navigate(h, reader, ctx, value, false) : navigation_denied(ctx);
    return mirror_read(h, reader, ctx, (unsigned)magic);
}

static bool mirror_method(unsigned key)
{
    return key == MK_REPLACE || key == MK_TO_STRING || key == MK_ASSIGN;
}

static DHandleDescriptor *mirror_descriptor(DMirror *m, JSValueConst object, JSContext *ctx, os64_dom_t *reader,
                                            unsigned key)
{
    DHandleDescriptor *entry = descriptor_find(m->cache, reader, key);
    if (entry) return entry;
    bool method = mirror_method(key);
    return descriptor_make(ctx, &m->cache, reader, key, object, mirror_call, m->keys[key], method, !method,
                           key == MK_HREF, method && key != MK_TO_STRING ? 1 : 0);
}

/* The reader and the key's index, or -1 with nothing pending for a key the
 * mirror does not have; NULL reader with a SecurityError pending. */
static DHandle *mirror_access(JSContext *ctx, JSValueConst object, JSAtom key, DMirror **m, os64_dom_t **reader,
                              int *index)
{
    DHandle *h = mirror_handle(object, m);
    *reader = h ? handle_reader(h, ctx) : NULL;
    if (!*reader) return NULL;
    *index = key_index((*m)->keys, MK_COUNT, key);
    return h;
}

static int mirror_get_own(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom key)
{
    DMirror *m;
    os64_dom_t *reader;
    int index;
    DHandle *h = mirror_access(ctx, object, key, &m, &reader, &index);
    if (!h) return -1;
    if (index >= MK_THEN && index < MK_CROSS) { undefined_fill(desc); return 1; }
    bool same = mirror_reader_same(h, reader);
    if (index < 0 || (index >= MK_CROSS && !same)) { navigation_denied(ctx); return -1; }
    DHandleDescriptor *entry = mirror_descriptor(m, object, ctx, reader, (unsigned)index);
    if (!entry) return -1;
    if (!desc) return 1;
    descriptor_fill(ctx, entry, desc, mirror_method((unsigned)index));
    /* href's getter is shown only to a reader that may read the mirror. */
    if (index == MK_HREF && !same) {
        JS_FreeValue(ctx, desc->getter);
        desc->getter = JS_UNDEFINED;
    }
    return 1;
}

static JSValue mirror_get(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst receiver)
{
    (void)receiver;
    DMirror *m;
    os64_dom_t *reader;
    int index;
    DHandle *h = mirror_access(ctx, object, key, &m, &reader, &index);
    if (!h) return JS_EXCEPTION;
    if (index >= MK_THEN && index < MK_CROSS) return JS_UNDEFINED;
    if (index == MK_REPLACE || ((index == MK_TO_STRING || index == MK_ASSIGN) && mirror_reader_same(h, reader))) {
        DHandleDescriptor *entry = mirror_descriptor(m, object, ctx, reader, (unsigned)index);
        return entry ? JS_DupValue(ctx, entry->parts[0]) : JS_EXCEPTION;
    }
    if (index < 0 || index == MK_TO_STRING || index == MK_ASSIGN) return navigation_denied(ctx);
    return mirror_read(h, reader, ctx, (unsigned)index);
}

static int mirror_has(JSContext *ctx, JSValueConst object, JSAtom key)
{
    DMirror *m;
    os64_dom_t *reader;
    int index;
    DHandle *h = mirror_access(ctx, object, key, &m, &reader, &index);
    if (!h) return -1;
    if (index >= 0 && index < MK_CROSS) return 1;
    if (index >= 0 && mirror_reader_same(h, reader)) return 1;
    navigation_denied(ctx);
    return -1;
}

/* Only href has a setter, and it navigates; the part setters refuse
 * (DEBTS.md). */
static int mirror_set(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst receiver,
                      int flags)
{
    (void)receiver; (void)flags;
    DMirror *m;
    os64_dom_t *reader;
    int index;
    DHandle *h = mirror_access(ctx, object, key, &m, &reader, &index);
    if (!h) return -1;
    if (index != MK_HREF) { navigation_denied(ctx); return -1; }
    JSValue result = handle_navigate(h, reader, ctx, value, false);
    if (JS_IsException(result)) return -1;
    JS_FreeValue(ctx, result);
    return 1;
}

static int mirror_define(JSContext *ctx, JSValueConst object, JSAtom key, JSValueConst value, JSValueConst getter,
                         JSValueConst setter, int flags)
{
    (void)object; (void)key; (void)value; (void)getter; (void)setter; (void)flags;
    navigation_denied(ctx);
    return -1;
}

static int mirror_delete(JSContext *ctx, JSValueConst object, JSAtom key)
{
    (void)object; (void)key;
    navigation_denied(ctx);
    return -1;
}

static int mirror_keys(JSContext *ctx, JSPropertyEnum **out, uint32_t *count, JSValueConst object)
{
    *out = NULL;
    *count = 0;
    DMirror *m;
    DHandle *h = mirror_handle(object, &m);
    os64_dom_t *reader = h ? handle_reader(h, ctx) : NULL;
    if (!reader) return -1;
    unsigned shown = mirror_reader_same(h, reader) ? MK_COUNT : MK_CROSS;
    JSPropertyEnum *keys = js_malloc(ctx, shown * sizeof(*keys));
    if (!keys) return -1;
    for (unsigned i = 0; i < shown; i++) keys[i] = (JSPropertyEnum){.atom = JS_DupAtom(ctx, m->keys[i])};
    *out = keys;
    *count = shown;
    return 0;
}

static JSValue mirror_prototype(JSContext *ctx, JSValueConst object)
{
    DMirror *m;
    DHandle *h = mirror_handle(object, &m);
    return h && handle_reader(h, ctx) ? JS_NULL : JS_EXCEPTION;
}

static int mirror_set_prototype(JSContext *ctx, JSValueConst object, JSValueConst value)
{
    JSValue current = mirror_prototype(ctx, object);
    return JS_IsException(current) ? -1 : JS_IsNull(value);
}

static int mirror_extensible(JSContext *ctx, JSValueConst object)
{
    DMirror *m;
    DHandle *h = mirror_handle(object, &m);
    return h && handle_reader(h, ctx) ? 1 : -1;
}

static int mirror_prevent(JSContext *ctx, JSValueConst object)
{
    DMirror *m;
    DHandle *h = mirror_handle(object, &m);
    return h && handle_reader(h, ctx) ? 0 : -1;
}

static void mirror_finalizer(JSRuntime *rt, JSValue value)
{
    DMirror *m = mirror_of(value);
    if (!m) return;
    descriptors_free(rt, m->cache);
    for (unsigned i = 0; i < MK_COUNT; i++) JS_FreeAtomRT(rt, m->keys[i]);
    JS_SetOpaque(value, NULL);
    JSValue handle = m->handle;
    js_free_rt(rt, m);
    JS_FreeValueRT(rt, handle);
}

static void mirror_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DMirror *m = mirror_of(value);
    if (!m) return;
    JS_MarkValue(rt, m->handle, mark);
    descriptors_mark(rt, m->cache, mark);
}

static JSClassExoticMethods mirror_methods = {
    .get_own_property = mirror_get_own, .get_own_property_names = mirror_keys,
    .get_property = mirror_get, .set_property = mirror_set, .has_property = mirror_has,
    .define_own_property = mirror_define, .delete_property = mirror_delete,
    .get_prototype = mirror_prototype, .set_prototype = mirror_set_prototype,
    .is_extensible = mirror_extensible, .prevent_extensions = mirror_prevent
};

static bool class_ready(JSRuntime *engine, JSClassID *slot, const JSClassDef *definition)
{
    JSClassID id = os64_js_class_id(slot);
    return JS_IsRegisteredClass(engine, id) || JS_NewClass(engine, id, definition) >= 0;
}

/* The handle's Location, made at its first read and kept. */
static JSValue handle_location(DHandle *h, JSContext *ctx)
{
    if (!JS_IsUndefined(h->location)) return JS_DupValue(ctx, h->location);
    static const JSClassDef definition = {.class_name = "Location", .exotic = &mirror_methods,
                                          .finalizer = mirror_finalizer, .gc_mark = mirror_mark};
    if (!class_ready(JS_GetRuntime(ctx), &mirror_slot, &definition)) return JS_ThrowOutOfMemory(ctx);
    DMirror *m = js_mallocz(ctx, sizeof(*m));
    if (!m) return JS_EXCEPTION;
    for (unsigned i = 0; i < MK_COUNT; i++) {
        m->keys[i] = mirror_names[i] ? JS_NewAtom(ctx, mirror_names[i])
                                     : JS_DupAtom(ctx, h->keys[HK_TAG + (i - MK_TAG)]);
        if (m->keys[i] == JS_ATOM_NULL) {
            for (unsigned j = 0; j < i; j++) JS_FreeAtom(ctx, m->keys[j]);
            js_free(ctx, m);
            return JS_EXCEPTION;
        }
    }
    JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, os64_js_class_id(&mirror_slot));
    if (JS_IsException(object)) {
        for (unsigned i = 0; i < MK_COUNT; i++) JS_FreeAtom(ctx, m->keys[i]);
        js_free(ctx, m);
        return object;
    }
    m->handle = JS_DupValue(ctx, h->object);
    JS_SetOpaque(object, m);
    h->location = object;
    return JS_DupValue(ctx, object);
}

JSValue d_handle(os64_dom_t *holder, JSContext *ctx, os64_dom_link_t link, bool parent)
{
    DHandleList *list = handle_list(holder);
    for (DHandle *h = list->first; h; h = h->next)
        if (h->link == link && h->parent == parent) return JS_DupValue(ctx, h->object);
    static const JSClassDef definition = {.class_name = "Window", .exotic = &handle_methods,
                                          .finalizer = handle_finalizer, .gc_mark = handle_mark};
    if (!class_ready(holder->engine, &handle_slot, &definition)) return JS_ThrowOutOfMemory(ctx);
    DHandle *h = js_mallocz(ctx, sizeof(*h));
    if (!h) return JS_EXCEPTION;
    for (unsigned i = 0; i < HK_COUNT; i++) {
        h->keys[i] = i < HK_TAG ? JS_NewAtom(ctx, window_cross_names[i])
                                : JS_DupAtom(ctx, handle_symbol(holder, i - HK_TAG));
        if (h->keys[i] == JS_ATOM_NULL) {
            for (unsigned j = 0; j < i; j++) JS_FreeAtom(ctx, h->keys[j]);
            js_free(ctx, h);
            return i < HK_TAG ? JS_EXCEPTION : JS_ThrowTypeError(ctx, "This window has no Window keys");
        }
    }
    JSValue object = JS_NewObjectProtoClass(ctx, JS_NULL, os64_js_class_id(&handle_slot));
    if (JS_IsException(object)) {
        for (unsigned i = 0; i < HK_COUNT; i++) JS_FreeAtom(ctx, h->keys[i]);
        js_free(ctx, h);
        return object;
    }
    h->object = object;
    h->link = link;
    h->parent = parent;
    h->location = h->href = JS_UNDEFINED;
    h->list = list;
    h->next = list->first;
    if (h->next) h->next->previous = h;
    list->first = h;
    JS_SetOpaque(object, h);
    return object;
}

/* ── window.open's steps (HTML's window open steps) ─────────────────── */

/* HTML's feature separators: ASCII whitespace, "=" and ",". */
static bool feature_separator(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == '=' || c == ',';
}

static char ascii_lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static bool span_is(const char *text, size_t length, const char *word)
{
    size_t n = os64_strlen(word);
    if (n != length) return false;
    for (size_t i = 0; i < n; i++)
        if (ascii_lower(text[i]) != word[i]) return false;
    return true;
}

typedef struct { const char *text; size_t length; bool set; } FeatureValue;

/* The features window.open reads, by name after HTML's normalization. */
enum { F_POPUP, F_LOCATION, F_TOOLBAR, F_MENUBAR, F_RESIZABLE, F_SCROLLBARS, F_STATUS, F_NOOPENER, F_NOREFERRER,
       F_WIDTH, F_HEIGHT, F_COUNT };

static int feature_named(const char *name, size_t length)
{
    static const char *const names[F_COUNT] = {"popup", "location", "toolbar", "menubar", "resizable", "scrollbars",
                                               "status", "noopener", "noreferrer", "width", "height"};
    /* HTML's normalization of a feature name. */
    if (span_is(name, length, "innerwidth")) return F_WIDTH;
    if (span_is(name, length, "innerheight")) return F_HEIGHT;
    for (int i = 0; i < F_COUNT; i++)
        if (span_is(name, length, names[i])) return i;
    return -1;
}

/* HTML's rules for parsing integers, saturating at int32's bounds: false
 * on an error (no digit). */
static bool parse_integer(const char *text, size_t length, int32_t *out)
{
    size_t at = 0;
    while (at < length && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\f' ||
                           text[at] == '\r'))
        at++;
    bool negative = false;
    if (at < length && (text[at] == '-' || text[at] == '+')) negative = text[at++] == '-';
    if (at >= length || text[at] < '0' || text[at] > '9') return false;
    int64_t value = 0;
    for (; at < length && text[at] >= '0' && text[at] <= '9'; at++)
        if (value <= INT32_MAX) value = value * 10 + (text[at] - '0');
    if (negative) value = -value;
    *out = value > INT32_MAX ? INT32_MAX : value < INT32_MIN ? INT32_MIN : (int32_t)value;
    return true;
}

/* HTML's "parse a boolean feature". */
static bool parse_boolean(const FeatureValue *value)
{
    if (value->length == 0 || span_is(value->text, value->length, "yes") ||
        span_is(value->text, value->length, "true"))
        return true;
    int32_t parsed;
    return parse_integer(value->text, value->length, &parsed) && parsed != 0;
}

/* HTML's "tokenize the features argument", keeping the last value of each
 * name window.open reads, then its "check if a popup window is requested"
 * over the features but noopener and noreferrer, the noopener and
 * noreferrer it gets, and the size it asks for. */
static void features_parse(const char *text, size_t length, os64_dom_window_features_t *out)
{
    FeatureValue values[F_COUNT] = {{0}};
    size_t at = 0, named = 0;
    while (at < length) {
        while (at < length && feature_separator(text[at])) at++;
        size_t name_at = at;
        while (at < length && !feature_separator(text[at])) at++;
        size_t name_length = at - name_at;
        while (at < length && text[at] != '=') {
            if (text[at] == ',' || !feature_separator(text[at])) break;
            at++;
        }
        size_t value_at = at, value_length = 0;
        if (at < length && feature_separator(text[at])) {
            while (at < length && feature_separator(text[at])) {
                if (text[at] == ',') break;
                at++;
            }
            value_at = at;
            while (at < length && !feature_separator(text[at])) at++;
            value_length = at - value_at;
        }
        if (name_length == 0) continue;
        int feature = feature_named(text + name_at, name_length);
        /* HTML's open steps take noopener and noreferrer out of the
         * features before the popup check reads them, so neither makes the
         * features non-empty. */
        if (feature != F_NOOPENER && feature != F_NOREFERRER) named++;
        if (feature >= 0) values[feature] = (FeatureValue){text + value_at, value_length, true};
    }
    *out = (os64_dom_window_features_t){.width = -1, .height = -1};
    if (values[F_WIDTH].set && !parse_integer(values[F_WIDTH].text, values[F_WIDTH].length, &out->width))
        out->width = -1;
    if (values[F_HEIGHT].set && !parse_integer(values[F_HEIGHT].text, values[F_HEIGHT].length, &out->height))
        out->height = -1;
    if (named == 0) out->popup = false;
    else if (values[F_POPUP].set) out->popup = parse_boolean(&values[F_POPUP]);
    else {
        bool location = values[F_LOCATION].set && parse_boolean(&values[F_LOCATION]);
        bool toolbar = values[F_TOOLBAR].set && parse_boolean(&values[F_TOOLBAR]);
        bool menubar = values[F_MENUBAR].set && parse_boolean(&values[F_MENUBAR]);
        bool resizable = !values[F_RESIZABLE].set || parse_boolean(&values[F_RESIZABLE]);
        bool scrollbars = values[F_SCROLLBARS].set && parse_boolean(&values[F_SCROLLBARS]);
        bool status = values[F_STATUS].set && parse_boolean(&values[F_STATUS]);
        out->popup = (!location && !toolbar) || !menubar || !resizable || !scrollbars || !status;
    }
    out->noopener = values[F_NOOPENER].set && parse_boolean(&values[F_NOOPENER]);
    out->noreferrer = values[F_NOREFERRER].set && parse_boolean(&values[F_NOREFERRER]);
    if (out->noreferrer) out->noopener = true;
}

static bool context_named(const DBrowsingContext *context, const char *name, size_t length)
{
    return !context->discarded && !context->frame_removed && context->active &&
        d_delivery_active(context->active) && context->name_length == length &&
        os64_memcmp(context->name, name, length) == 0;
}

/* HTML's "familiar with", the asking window's question about `found`: its
 * own top, or `found` or one of its ancestors whose document is of the
 * asking document's origin. */
static bool context_familiar(const os64_dom_t *asker, const DBrowsingContext *found)
{
    if (found == d_browsing_context_top(asker->browsing_context)) return true;
    way_origin_t origin;
    reader_origin(asker, &origin);
    for (const DBrowsingContext *at = found; at; at = at->parent) {
        if (!at->active) continue;
        way_origin_t theirs;
        reader_origin(at->active, &theirs);
        if (way_origin_same(&theirs, &origin)) return true;
    }
    return false;
}

/* A context of the cluster named `name` the asking window is familiar
 * with: its own first; then, while the cluster has a hook, its document's
 * frames in tree order (window_frame_named), an iframe no context holds yet
 * offered to the hook as a reader's name lookup offers it, each one the
 * asker's child and so familiar; then the cluster's other contexts in
 * registry order (not HTML's tree order: DEBTS.md). 1 found, in `found`;
 * 0 none; -1 with an exception pending. */
static int context_by_name(os64_dom_t *asker, JSContext *ctx, const char *name, size_t length,
    DBrowsingContext **found)
{
    DBrowsingContext *current = asker->browsing_context;
    *found = NULL;
    if (!current || !length) return 0;
    if (context_named(current, name, length)) {
        *found = current;
        return 1;
    }
    if (d_frames_counted(current)) {
        DBrowsingContext *child;
        int made = window_frame_named(ctx, current, name, length, true, &child);
        if (made < 0) return -1;
        if (made > 0 && child && context_named(child, name, length)) {
            *found = child;
            return 1;
        }
    }
    for (DBrowsingContext *at = current->cluster->contexts; at; at = at->registry_next)
        if (at != current && context_named(at, name, length) && context_familiar(asker, at)) {
            *found = at;
            return 1;
        }
    return 0;
}

/* An existing context navigated as `<its window>.location.href = address`
 * is: the same door and its permission. `window` is the window a
 * standalone binding opens in, which has no context. */
static JSValue open_navigate(os64_dom_t *window, DBrowsingContext *context, JSContext *ctx, const char *address)
{
    os64_dom_t *target = context ? d_browsing_context_target(context, d_browsing_context_generation(context)) : window;
    if (!target) return JS_UNDEFINED;
    /* A javascript: address asked of another origin's document runs nothing,
     * and open() throws nothing for it, where a location's setter does
     * (context_navigate). */
    os64_dom_t *source = target->binding_origin ? origin_settings(target, OS64_JS_SETTINGS_INCUMBENT) : NULL;
    if (source && source->binding_origin && javascript_address(address) &&
        !way_origin_same(source->binding_origin, target->binding_origin))
        return JS_UNDEFINED;
    JSValue text = JS_NewString(ctx, address);
    if (JS_IsException(text)) return text;
    JSValue result = location_member(target, ctx, target->location->value, text, L_HREF, true);
    JS_FreeValue(ctx, text);
    return result;
}

/* HTML's "fully active" for a window: its binding delivering and, when it
 * shows a browsing context, that context still its own
 * (window_document_context): a frame whose iframe left its document, or a
 * discarded context, is not. */
static bool window_fully_active(os64_dom_t *dom)
{
    return d_delivery_active(dom) && (!dom->browsing_context || window_document_context(dom));
}

/* HTML's window open steps for `dom`'s window: a window or entry not fully
 * active answered null; the address resolved against the entry document,
 * which is also the initiator the host snapshots; the target chosen among
 * `dom`'s window's own contexts (the keywords, then a frame by name);
 * anything else asked of the host, and the handle for its link filed where
 * `dom` files them (handle_list). */
JSValue d_window_open(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv)
{
    DString url = {0}, target = {0}, features = {0};
    /* `features` is [LegacyNullToEmptyString]: null asks for nothing.
     * A null address or name is the text "null", as WebIDL has them. */
    bool converted = (argc < 1 || JS_IsUndefined(argv[0]) || d_string_text(dom, ctx, argv[0], &url, true)) &&
        (argc < 2 || JS_IsUndefined(argv[1]) || d_string_text(dom, ctx, argv[1], &target, false)) &&
        (argc < 3 || JS_IsUndefined(argv[2]) || JS_IsNull(argv[2]) ||
         d_string_text(dom, ctx, argv[2], &features, false));
    JSValue result = JS_EXCEPTION;
    os64_dom_t *entry = !converted ? NULL : dom->binding_origin ? origin_settings(dom, OS64_JS_SETTINGS_ENTRY) : dom;
    char address[OS64_DOM_URL_MAX];
    address[0] = 0;
    if (!converted) goto done;
    /* Asked after the conversions, which run script that may remove this
     * window's frame: a window or an entry not fully active asks nothing
     * and answers null, as Chrome 159 does (Firefox 161 throws an error no
     * standard names). */
    if (!entry || !d_delivery_active(entry) || !window_fully_active(dom)) {
        result = JS_NULL;
        goto done;
    }
    if (url.data && url.length &&
        !os64_dom_resolve(entry->document, page_base(entry), url.data, address, sizeof(address))) {
        d_error(ctx, "SyntaxError", "open's address cannot be resolved against the entry document");
        goto done;
    }
    const char *name = target.data && target.length ? target.data : "_blank";
    size_t name_length = target.data && target.length ? target.length : 6;
    os64_dom_window_features_t asked;
    features_parse(features.data ? features.data : "", features.data ? features.length : 0, &asked);
    DBrowsingContext *current = dom->browsing_context;
    bool keyword = true;
    DBrowsingContext *chosen = NULL;
    if (span_is(name, name_length, "_self")) chosen = current;
    else if (span_is(name, name_length, "_parent")) chosen = current && current->parent ? current->parent : current;
    else if (span_is(name, name_length, "_top")) chosen = current ? d_browsing_context_top(current) : NULL;
    else if (span_is(name, name_length, "_blank")) keyword = false, name_length = 0;
    else {
        keyword = false;
        if (context_by_name(dom, ctx, name, name_length, &chosen) < 0) goto done;
    }
    if (keyword || chosen) {
        /* An existing window: navigated when an address was given, and
         * returned, except a named frame asked with noopener (other
         * browsers differ: WINDOW_OPEN.md § WO.2, as built). */
        if (address[0]) {
            JSValue navigated = open_navigate(dom, chosen, ctx, address);
            if (JS_IsException(navigated)) goto done;
            JS_FreeValue(ctx, navigated);
        }
        if (!keyword && asked.noopener) result = JS_NULL;
        else result = chosen ? d_window_proxy(ctx, chosen) : d_window_identity(dom, ctx);
        goto done;
    }
    result = JS_NULL;
    if (!dom->windows.open) goto done;
    /* Asked, whatever the host answers: a window started unlinked still
     * ends with the frame that asked for it. */
    DBrowsingContext *filed = current && current->parent ? current : NULL;
    if (filed) filed->asked_window = true;
    if (!d_provider_enter(dom)) goto done;
    os64_dom_link_t link = dom->windows.open(dom->windows.opaque, entry, filed, address, name, name_length, &asked);
    d_provider_leave(dom);
    if (link != OS64_DOM_NO_LINK && !asked.noopener) result = d_handle(dom, ctx, link, false);
done:
    d_string_free(dom, &url);
    d_string_free(dom, &target);
    d_string_free(dom, &features);
    return result;
}

/* ── The opened window's own members ─────────────────────────────────── */

static bool window_top(const os64_dom_t *dom)
{
    return !dom->browsing_context || !dom->browsing_context->parent;
}

JSValue d_window_opener(os64_dom_t *dom, JSContext *ctx)
{
    if (!window_top(dom) || dom->parent_link == OS64_DOM_NO_LINK || dom->disowned) return JS_NULL;
    os64_dom_window_state_t state;
    os64_dom_t *holder = NULL;
    if (dom->windows.state && d_provider_enter(dom)) {
        holder = dom;
        dom->windows.state(dom->windows.opaque, dom->parent_link, &state);
    } else state.closed = true;
    handle_leave(holder);
    return state.closed ? JS_NULL : d_handle(dom, ctx, dom->parent_link, true);
}

void d_window_disown(os64_dom_t *dom)
{
    if (!window_top(dom) || dom->parent_link == OS64_DOM_NO_LINK || dom->disowned) return;
    dom->disowned = true;
    if (!dom->windows.link || !d_provider_enter(dom)) return;
    os64_dom_link_ask_t ask = {.verb = OS64_DOM_LINK_DISOWN};
    (void)dom->windows.link(dom->windows.opaque, dom->parent_link, &ask);
    d_provider_leave(dom);
}

void d_window_close(os64_dom_t *dom)
{
    if (!window_top(dom) || !(dom->opened_flags & OS64_DOM_OPENED_BY_SCRIPT) || dom->closing ||
        !dom->windows.close_self)
        return;
    os64_dom_t *source = dom->binding_origin ? origin_settings(dom, OS64_JS_SETTINGS_INCUMBENT) : dom;
    if (!source || !d_provider_enter(dom))
        return;
    dom->closing = true;
    dom->closing = dom->windows.close_self(dom->windows.opaque, source);
    d_provider_leave(dom);
}

bool d_window_popup(const os64_dom_t *dom)
{
    const DBrowsingContext *context = dom->browsing_context;
    const os64_dom_t *top = context ? d_browsing_context_top(context)->window : dom;
    return top && (top->opened_flags & OS64_DOM_OPENED_POPUP);
}

/* The well-known symbols a binding with no Location exotic keeps for its
 * handles' keys, taken before any page ran. */
int d_window_open_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (dom->location_exotic) return 0;
    static const char *const names[3] = {"toStringTag", "hasInstance", "isConcatSpreadable"};
    JSValue symbol = JS_GetPropertyStr(ctx, global, "Symbol");
    if (JS_IsException(symbol)) return -1;
    for (unsigned i = 0; i < 3; i++) {
        JSValue key = JS_GetPropertyStr(ctx, symbol, names[i]);
        dom->handle_symbols[i] = JS_IsException(key) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, key);
        JS_FreeValue(ctx, key);
        if (dom->handle_symbols[i] == JS_ATOM_NULL) {
            JS_FreeValue(ctx, symbol);
            return -1;
        }
    }
    JS_FreeValue(ctx, symbol);
    return 0;
}

void d_windows_drain(os64_dom_t *dom)
{
    d_handles_drain(&dom->handles);
    for (unsigned i = 0; i < 3; i++) {
        JS_FreeAtomRT(dom->engine, dom->handle_symbols[i]);
        dom->handle_symbols[i] = JS_ATOM_NULL;
    }
}

void os64_dom_set_windows(os64_dom_t *dom, const os64_dom_windows_t *windows)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    if (windows != NULL) dom->windows = *windows;
    else os64_memset(&dom->windows, 0, sizeof(dom->windows));
}

/* The quiescence a host's call into this header asks. */
os64_js_status_t d_windows_quiescent(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    if (dom->cluster) return d_browsing_quiescent(dom->cluster, outcome);
    os64_js_status_t status = os64_js_quiescent(dom->runtime, OS64_JS_ABI_ID, outcome);
    if (status != OS64_JS_OK) return status;
    return d_provider_busy(dom) ? (outcome->status = OS64_JS_BUSY) : OS64_JS_OK;
}

os64_js_status_t os64_dom_window_opened(os64_dom_t *top, os64_dom_link_t parent, uint32_t flags,
                                        os64_js_outcome_t *outcome)
{
    if (!outcome) return OS64_JS_BAD_ARGUMENT;
    os64_memset(outcome, 0, sizeof(*outcome));
    if (!top || top->closed || !d_delivery_active(top) || !window_top(top))
        return outcome->status = OS64_JS_BAD_ARGUMENT;
    os64_js_status_t status = d_windows_quiescent(top, outcome);
    if (status != OS64_JS_OK) return status;
    top->parent_link = parent;
    top->opened_flags = flags & (OS64_DOM_OPENED_BY_SCRIPT | OS64_DOM_OPENED_POPUP | OS64_DOM_OPENED_DISOWNED);
    top->disowned = (flags & OS64_DOM_OPENED_DISOWNED) != 0;
    return OS64_JS_OK;
}

/* ── A message from another window ───────────────────────────────────── */

typedef struct {
    os64_dom_link_t link;
    const os64_dom_window_message_t *message;
    DArrival arrival;
} Arrival;

JSValue d_arrival_event(os64_dom_t *dom, JSContext *ctx, DArrival *a, JSValueConst source)
{
    DUnpackRefusal broke = {0};
    DClone *clone = d_clone_unpack(dom, ctx, a->pack, a->pack_length, a->lanes, &broke);
    a->unpacked = clone != NULL;
    a->refusal->lane = broke.rule == D_UNPACK_LANE;
    JSValue data = JS_EXCEPTION, ports = JS_UNDEFINED;
    if (clone) {
        data = d_clone_read(dom, ctx, clone);
        if (!JS_IsException(data)) ports = d_clone_ports(ctx, clone);
        if (JS_IsException(ports)) {
            JS_FreeValue(ctx, data);
            d_clone_free(dom->engine, clone);
            return JS_EXCEPTION;
        }
    } else if (broke.rule == D_UNPACK_NONE) {
        return JS_EXCEPTION;
    }
    const char *type = "message";
    if (!clone || JS_IsException(data)) {
        if (clone && !d_exception_catchable(ctx)) {
            d_clone_free(dom->engine, clone);
            return JS_EXCEPTION;
        }
        if (clone) JS_FreeValue(ctx, JS_GetException(ctx));
        bool lane = a->refusal->lane;
        *a->refusal = (os64_dom_arrival_refusal_t){.rule = (uint32_t)broke.rule, .at = broke.at, .lane = lane};
        a->refused = true;
        type = "messageerror";
        data = JS_NULL;
    }
    /* A message from another window carries no post time over the pipe, so
     * it is stamped at its arrival here (CLOCKS.md § 4). */
    JSValue event = d_message_event_new(dom, ctx, type, data, a->origin, source, ports, 0);
    /* Only a message's ports land: a messageerror's record is freed, which
     * gives up the ports it carried, as its read reached them or not. */
    if (!JS_IsException(event) && !a->refused) d_clone_land(ctx, clone);
    d_clone_free(dom->engine, clone);
    return event;
}

/* A window's message: its source the handle for the link it came by. */
static JSValue arrival_make(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    Arrival *a = arg;
    bool parent = window_top(dom) && a->link == dom->parent_link;
    JSValue source = d_handle(dom, ctx, a->link, parent);
    if (JS_IsException(source)) return source;
    JSValue event = d_arrival_event(dom, ctx, &a->arrival, source);
    JS_FreeValue(ctx, source);
    return event;
}

os64_dom_arrival_t os64_dom_window_message(os64_dom_t *dom, os64_dom_link_t link,
                                           const os64_dom_window_message_t *message,
                                           os64_dom_arrival_refusal_t *refusal,
                                           os64_js_outcome_t *outcome)
{
    os64_dom_arrival_refusal_t ignored;
    if (!refusal) refusal = &ignored;
    *refusal = (os64_dom_arrival_refusal_t){0};
    os64_js_outcome_t spare;
    if (!outcome) outcome = &spare;
    os64_memset(outcome, 0, sizeof(*outcome));
    /* A message dropped before its pack is read opens none of the lanes
     * the pack names: `unread` asks the host to close them. */
    refusal->unread = true;
    if (!dom || dom->closed || !d_delivery_active(dom) || !dom->windows.state) return OS64_DOM_ARRIVAL_NO_DOCUMENT;
    if (!message || !message->origin || !message->target_origin || (!message->pack && message->pack_length) ||
        d_windows_quiescent(dom, outcome) != OS64_JS_OK) {
        refusal->unread = false;
        return OS64_DOM_ARRIVAL_REFUSED;
    }
    /* HTML's target origin check, as the task runs. */
    if (!(message->target_origin[0] == '*' && message->target_origin[1] == '\0')) {
        way_origin_t asked, mine;
        way_origin_of(message->target_origin, 0, &asked);
        reader_origin(dom, &mine);
        if (!way_origin_same(&asked, &mine)) return OS64_DOM_ARRIVAL_MISMATCH;
    }
    if (!os64_dom_listens(dom, "message") && !os64_dom_listens(dom, "messageerror"))
        return OS64_DOM_ARRIVAL_UNHEARD;
    DLaneSource lanes = {.link = link, .introducer = message->introducer};
    Arrival a = {.link = link, .message = message,
                 .arrival = {.pack = message->pack, .pack_length = message->pack_length, .origin = message->origin,
                             .lanes = &lanes, .refusal = refusal}};
    os64_js_status_t status = d_host_dispatch(dom, NULL, NULL, "message", arrival_make, &a, NULL, outcome);
    refusal->unread = !a.arrival.unpacked;
    if (status != OS64_JS_OK) return OS64_DOM_ARRIVAL_FAILED;
    return a.arrival.refused ? OS64_DOM_ARRIVAL_ERROR : OS64_DOM_ARRIVAL_MESSAGE;
}

void os64_dom_pack_free(uint8_t *pack)
{
    d_clone_pack_free(pack);
}
