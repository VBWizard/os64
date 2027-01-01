#include "internal.h"

/* HTML § 4.8's embedded content: the frames row, then the embedded content
 * row (object and embed), then the frameset row (HTML § 16.3's frame and
 * frameset, at the end of the file).
 *
 * THE FRAMES ROW (IFRAME.md § The cluster and the window proxy, whose
 * HTMLIFrameElement this is): the interface over the binding's iframe
 * prototype, D_PROTO_IFRAME, and its members. A modern row, so the modern
 * switch takes the interface and every member away whole; the prototype
 * itself is every page's, as each kind's is, and with the switch off an
 * iframe has HTMLElement's members alone.
 *
 * `src`: the address the frame's stand-in names, which libpage lists as a
 * link, so a frame a script inserts and gives its address this way, as
 * scripts most often do, is the stand-in a parsed one is. Setting it sets
 * the attribute and loads nothing: loading is the host's.
 *
 * `contentWindow` and `contentDocument` answer for the context a host made
 * for the element through the door (dom/frames.h), and null for an iframe
 * that holds none once the host's hook, if it has one, has been asked and
 * made none (d_frame_ask: an iframe it made nothing for is not offered again
 * until it is removed or moved). contentDocument is null too when the getter's own
 * document (the current settings object's) is not same origin with the
 * frame's, or the frame's document can take no work. getSVGDocument is
 * null: a frame's document is never an SVG one here.
 *
 * The rest reflect their attributes (HTML § 4.8.5), by controls.c's rules,
 * and libdom gives them no other meaning: srcdoc and sandbox change no
 * frame here (a srcdoc set or removed navigates by libhtml's navigate
 * mark, which the host reads, as a src set does). `sandbox`
 * is a DOMTokenList, made once, and assigning it sets the attribute
 * ([PutForwards=value]). */

static const char *const kLoading[] = {"lazy", "eager", NULL};

#define FRAME_STRING(property, attribute) \
    {property, attribute, K_STRING, D_KIND(D_PROTO_IFRAME), NULL, NULL, NULL, 0}
static const DReflection kRows[] = {
    FRAME_STRING("srcdoc", "srcdoc"), FRAME_STRING("name", "name"), FRAME_STRING("allow", "allow"),
    FRAME_STRING("width", "width"), FRAME_STRING("height", "height"),
    {"allowFullscreen", "allowfullscreen", K_BOOLEAN, D_KIND(D_PROTO_IFRAME), NULL, NULL, NULL, 0},
    {"referrerPolicy", "referrerpolicy", K_ENUM, D_KIND(D_PROTO_IFRAME), d_referrer_policies, "", "", 0},
    {"loading", "loading", K_ENUM, D_KIND(D_PROTO_IFRAME), kLoading, "eager", "eager", 0},
};

/* srcdoc's row, and the members that are no plain reflection, numbered
 * after the rows. */
enum { F_SRCDOC = 0, F_CONTENT_WINDOW = 64, F_CONTENT_DOCUMENT, F_SVG_DOCUMENT, F_SANDBOX };
_Static_assert(sizeof(kRows) / sizeof(kRows[0]) < F_CONTENT_WINDOW, "the rows are numbered below the members");

/* The live context `element` holds, through no table: the binding whose
 * document owns the element, that binding's context (it must be the active
 * one, and not removed: a frame under a removed frame is gone with it), and
 * that context's children (d_frame_child). Sixty-five records at
 * most; no allocation. */
static DBrowsingContext *frame_context(os64_dom_t *dom, const os64_html_node_t *element)
{
    os64_dom_t *holder = d_owner(dom, element);
    DBrowsingContext *parent = holder ? holder->browsing_context : NULL;
    if (!parent || parent->discarded || parent->frame_removed || parent->active != holder) return NULL;
    return d_frame_child(parent, element);
}

static JSValue frame_member(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, this_value);
    if (node == NULL) return JS_EXCEPTION;
    if (d_node_kind(node) != D_PROTO_IFRAME) return JS_ThrowTypeError(ctx, "Illegal invocation");
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    JSValueConst value = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (magic < F_CONTENT_WINDOW) {
        os64_dom_t *owner = d_owner(dom, node);
        if (!set) return d_reflection_get(owner, ctx, node, &kRows[magic]);
        /* srcdoc is a Trusted Types sink (TRUSTED_TYPES.md § 3.1, row 11). */
        if (magic != F_SRCDOC) return d_reflection_set(owner, ctx, node, &kRows[magic], value);
        JSValue given = d_trusted_text(dom, node, ctx, value, D_TRUSTED_HTML,
                                       D_SINK_OF("HTMLIFrameElement", "srcdoc", D_SINK_SET, D_EMPTY_NONE));
        if (JS_IsException(given)) return given;
        /* What was asked may have moved the element to another document. */
        owner = d_owner(dom, node);
        JSValue result = d_reflection_set(owner, ctx, node, &kRows[magic], given);
        JS_FreeValue(ctx, given);
        return result;
    }
    if (magic == F_SANDBOX) {
        os64_dom_t *owner = d_owner(dom, node);
        if (!set) return d_sandbox_list(owner, ctx, node);
        size_t length;
        const char *text = JS_ToCStringLen(ctx, &length, value);
        if (text == NULL) return JS_EXCEPTION;
        int64_t status = d_set_attr(owner, node, "sandbox", text, length, false);
        JS_FreeCString(ctx, text);
        return status == OS64_HTML_OK ? JS_UNDEFINED : d_page_error(ctx, status);
    }
    if (magic == F_SVG_DOCUMENT) return JS_NULL;
    DBrowsingContext *child = frame_context(dom, node);
    if (!child) {
        if (d_frame_ask(d_owner(dom, node), ctx, node) < 0) return JS_EXCEPTION;
        child = frame_context(dom, node);
    }
    if (magic == F_CONTENT_WINDOW) return child ? d_window_proxy(ctx, child) : JS_NULL;
    /* `dom` is the getter's own binding: the current settings object. */
    os64_dom_t *active = child ? child->active : NULL;
    if (!active || !d_delivery_active(active) || !dom->binding_origin || !active->binding_origin ||
        !way_origin_same(dom->binding_origin, active->binding_origin))
        return JS_NULL;
    return d_wrap(active, ctx, active->document->document);
}

int d_frames_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValueConst prototype = dom->prototypes[D_PROTO_IFRAME]->value;
    if (d_url_reflection(dom, ctx, prototype, "src") < 0 ||
        d_accessor(dom, ctx, prototype, "contentWindow", frame_member, F_CONTENT_WINDOW, false) < 0 ||
        d_accessor(dom, ctx, prototype, "contentDocument", frame_member, F_CONTENT_DOCUMENT, false) < 0 ||
        d_method(dom, ctx, prototype, "getSVGDocument", frame_member, 0, F_SVG_DOCUMENT) < 0 ||
        d_accessor(dom, ctx, prototype, "sandbox", frame_member, F_SANDBOX, true) < 0)
        return -1;
    for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++)
        if (d_accessor(dom, ctx, prototype, kRows[i].property, frame_member, (int)i, true) < 0) return -1;
    /* HTMLElement's interface, the interfaces row's, read before any page
     * ran. */
    JSValue parent = JS_GetPropertyStr(ctx, global, "HTMLElement");
    if (JS_IsException(parent)) return -1;
    JSValue f = d_interface_new(ctx, "HTMLIFrameElement", 0, NULL, prototype, parent);
    JS_FreeValue(ctx, parent);
    if (JS_IsException(f)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "HTMLIFrameElement", f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0
        ? -1 : 0;
}

/* THE EMBEDDED CONTENT ROW (HTML § 4.8.6 and § 4.8.7): HTMLObjectElement
 * and HTMLEmbedElement over D_PROTO_OBJECT's and D_PROTO_EMBED's
 * prototypes, a modern row as the frames row is. No host makes a context
 * for an object or shows an embed's plugin, so an object's contentDocument
 * and contentWindow are null, and so is either's getSVGDocument(): a page
 * asks them to tell an object it may script from one it may not, and null
 * is the answer for one that holds nothing. The rest reflect their
 * attributes by controls.c's rules, the current ones only (DEBTS.md names
 * the members left out). */
#define OBJECT_ROW(property, attribute, kind) \
    {property, attribute, kind, D_KIND(D_PROTO_OBJECT), NULL, NULL, NULL, 0}
#define EMBED_ROW(property, attribute, kind) \
    {property, attribute, kind, D_KIND(D_PROTO_EMBED), NULL, NULL, NULL, 0}
static const DReflection kEmbeddedRows[] = {
    OBJECT_ROW("data", "data", K_URL), OBJECT_ROW("type", "type", K_STRING), OBJECT_ROW("name", "name", K_STRING),
    OBJECT_ROW("useMap", "usemap", K_STRING), OBJECT_ROW("width", "width", K_STRING),
    OBJECT_ROW("height", "height", K_STRING),
    EMBED_ROW("src", "src", K_URL), EMBED_ROW("type", "type", K_STRING), EMBED_ROW("width", "width", K_STRING),
    EMBED_ROW("height", "height", K_STRING),
};
enum { E_CONTENT_WINDOW = 64, E_CONTENT_DOCUMENT, E_SVG_DOCUMENT };
_Static_assert(sizeof(kEmbeddedRows) / sizeof(kEmbeddedRows[0]) < E_CONTENT_WINDOW,
               "the rows are numbered below the members");

static JSValue embedded_member(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, this_value);
    if (node == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    int kind = d_node_kind(node);
    d_kinds_t on = magic < E_CONTENT_WINDOW ? kEmbeddedRows[magic].on
                 : magic == E_SVG_DOCUMENT ? D_KIND(D_PROTO_OBJECT) | D_KIND(D_PROTO_EMBED) : D_KIND(D_PROTO_OBJECT);
    if ((on & D_KIND(kind)) == 0) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (magic >= E_CONTENT_WINDOW) return JS_NULL;
    os64_dom_t *owner = d_owner(dom, node);
    if (!set) return d_reflection_get(owner, ctx, node, &kEmbeddedRows[magic]);
    /* Their URL rows, an object's data and an embed's src, are Trusted
     * Types sinks (TRUSTED_TYPES.md § 3.1, row 19). */
    JSValueConst value = argc > 0 ? argv[0] : JS_UNDEFINED;
    JSValue given = kEmbeddedRows[magic].kind != K_URL ? JS_DupValue(ctx, value)
        : d_trusted_text(dom, node, ctx, value, D_TRUSTED_SCRIPT_URL, kind == D_PROTO_OBJECT
                         ? D_SINK_OF("HTMLObjectElement", "data", D_SINK_SET, D_EMPTY_NONE)
                         : D_SINK_OF("HTMLEmbedElement", "src", D_SINK_SET, D_EMPTY_NONE));
    if (JS_IsException(given)) return given;
    /* What was asked may have moved the element to another document. */
    owner = d_owner(dom, node);
    JSValue result = d_reflection_set(owner, ctx, node, &kEmbeddedRows[magic], given);
    JS_FreeValue(ctx, given);
    return result;
}

int d_embedded_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValueConst object = dom->prototypes[D_PROTO_OBJECT]->value, embed = dom->prototypes[D_PROTO_EMBED]->value;
    if (d_accessor(dom, ctx, object, "contentDocument", embedded_member, E_CONTENT_DOCUMENT, false) < 0 ||
        d_accessor(dom, ctx, object, "contentWindow", embedded_member, E_CONTENT_WINDOW, false) < 0 ||
        d_method(dom, ctx, object, "getSVGDocument", embedded_member, 0, E_SVG_DOCUMENT) < 0 ||
        d_method(dom, ctx, embed, "getSVGDocument", embedded_member, 0, E_SVG_DOCUMENT) < 0)
        return -1;
    for (size_t i = 0; i < sizeof(kEmbeddedRows) / sizeof(kEmbeddedRows[0]); i++) {
        JSValueConst prototype = kEmbeddedRows[i].on == D_KIND(D_PROTO_OBJECT) ? object : embed;
        if (d_accessor(dom, ctx, prototype, kEmbeddedRows[i].property, embedded_member, (int)i, true) < 0) return -1;
    }
    JSValue parent = JS_GetPropertyStr(ctx, global, "HTMLElement");
    if (JS_IsException(parent)) return -1;
    const struct { const char *name; JSValueConst prototype; } kInterfaces[] = {
        {"HTMLObjectElement", object}, {"HTMLEmbedElement", embed},
    };
    for (size_t i = 0; i < sizeof(kInterfaces) / sizeof(kInterfaces[0]); i++) {
        JSValue f = d_interface_new(ctx, kInterfaces[i].name, 0, NULL, kInterfaces[i].prototype, parent);
        if (JS_IsException(f) ||
            JS_DefinePropertyValueStr(ctx, global, kInterfaces[i].name, f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
            JS_FreeValue(ctx, parent);
            return -1;
        }
    }
    JS_FreeValue(ctx, parent);
    return 0;
}

/* THE FRAMESET ROW (HTML § 16.3, obsolete but conforming to implement):
 * HTMLFrameElement and HTMLFrameSetElement over D_PROTO_FRAME's and
 * D_PROTO_FRAMESET's prototypes, a modern row as the rows above are. Their
 * members reflect their attributes by controls.c's rules, marginHeight and
 * marginWidth taking null as "" (LegacyNullToEmptyString). No host makes a
 * context for a frame, so a frame's contentDocument and contentWindow are
 * null wherever it stands (DEBTS.md: Chrome 159 loads one, in a frameset
 * and in a body alike). A frameset's handlers are a body's, window's
 * reflected: event.c installs them with the body's. */
#define FRAME_ROW(property, attribute, kind) \
    {property, attribute, kind, D_KIND(D_PROTO_FRAME), NULL, NULL, NULL, 0}
#define FRAMESET_ROW(property, attribute) \
    {property, attribute, K_STRING, D_KIND(D_PROTO_FRAMESET), NULL, NULL, NULL, 0}
static const DReflection kFramesetRows[] = {
    FRAME_ROW("name", "name", K_STRING), FRAME_ROW("scrolling", "scrolling", K_STRING),
    FRAME_ROW("src", "src", K_URL), FRAME_ROW("frameBorder", "frameborder", K_STRING),
    FRAME_ROW("longDesc", "longdesc", K_URL), FRAME_ROW("noResize", "noresize", K_BOOLEAN),
    FRAME_ROW("marginHeight", "marginheight", K_STRING_NULL_EMPTY),
    FRAME_ROW("marginWidth", "marginwidth", K_STRING_NULL_EMPTY),
    FRAMESET_ROW("cols", "cols"), FRAMESET_ROW("rows", "rows"),
};
/* The two margin rows, from F_FRAME_MARGINS, follow contentDocument and
 * contentWindow on a frame's prototype, as HTML's IDL lists them. */
enum { F_FRAME_MARGINS = 6, F_FRAME_CONTENT_DOCUMENT = 64, F_FRAME_CONTENT_WINDOW };
_Static_assert(sizeof(kFramesetRows) / sizeof(kFramesetRows[0]) < F_FRAME_CONTENT_DOCUMENT,
               "the rows are numbered below the members");

static JSValue frameset_member(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, this_value);
    if (node == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    d_kinds_t on = magic < F_FRAME_CONTENT_DOCUMENT ? kFramesetRows[magic].on : D_KIND(D_PROTO_FRAME);
    if ((on & D_KIND(d_node_kind(node))) == 0) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (magic >= F_FRAME_CONTENT_DOCUMENT) return JS_NULL;
    os64_dom_t *owner = d_owner(dom, node);
    return set ? d_reflection_set(owner, ctx, node, &kFramesetRows[magic], argc > 0 ? argv[0] : JS_UNDEFINED)
               : d_reflection_get(owner, ctx, node, &kFramesetRows[magic]);
}

int d_frameset_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSValueConst frame = dom->prototypes[D_PROTO_FRAME]->value, frameset = dom->prototypes[D_PROTO_FRAMESET]->value;
    for (size_t i = 0; i < sizeof(kFramesetRows) / sizeof(kFramesetRows[0]); i++) {
        if (i == F_FRAME_MARGINS &&
            (d_accessor(dom, ctx, frame, "contentDocument", frameset_member, F_FRAME_CONTENT_DOCUMENT, false) < 0 ||
             d_accessor(dom, ctx, frame, "contentWindow", frameset_member, F_FRAME_CONTENT_WINDOW, false) < 0))
            return -1;
        JSValueConst prototype = kFramesetRows[i].on == D_KIND(D_PROTO_FRAME) ? frame : frameset;
        if (d_accessor(dom, ctx, prototype, kFramesetRows[i].property, frameset_member, (int)i, true) < 0) return -1;
    }
    JSValue parent = JS_GetPropertyStr(ctx, global, "HTMLElement");
    if (JS_IsException(parent)) return -1;
    const struct { const char *name; JSValueConst prototype; } kInterfaces[] = {
        {"HTMLFrameElement", frame}, {"HTMLFrameSetElement", frameset},
    };
    for (size_t i = 0; i < sizeof(kInterfaces) / sizeof(kInterfaces[0]); i++) {
        JSValue f = d_interface_new(ctx, kInterfaces[i].name, 0, NULL, kInterfaces[i].prototype, parent);
        if (JS_IsException(f) ||
            JS_DefinePropertyValueStr(ctx, global, kInterfaces[i].name, f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
            JS_FreeValue(ctx, parent);
            return -1;
        }
    }
    JS_FreeValue(ctx, parent);
    return 0;
}
