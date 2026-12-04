#include "internal.h"

/* THE FRAMES ROW (IFRAME.md § The cluster and the window proxy, whose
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
 * made none. contentDocument is null too when the getter's own
 * document (the current settings object's) is not same origin with the
 * frame's, or the frame's document can take no work. getSVGDocument is
 * null: a frame's document is never an SVG one here.
 *
 * The rest reflect their attributes (HTML § 4.8.5), by controls.c's rules,
 * and libdom gives them no other meaning: srcdoc and sandbox change no
 * frame here. `sandbox`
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

/* The members that are no plain reflection, numbered after the rows. */
enum { F_CONTENT_WINDOW = 64, F_CONTENT_DOCUMENT, F_SVG_DOCUMENT, F_SANDBOX };
_Static_assert(sizeof(kRows) / sizeof(kRows[0]) < F_CONTENT_WINDOW, "the rows are numbered below the members");

/* The live context `element` holds, through no table: the binding whose
 * document owns the element, that binding's context (it must be the active
 * one), and that context's children, whose links pass d_frame_link_live.
 * Sixty-five records at most; no allocation. */
static DBrowsingContext *frame_context(os64_dom_t *dom, const os64_html_node_t *element)
{
    os64_dom_t *holder = d_owner(dom, element);
    DBrowsingContext *parent = holder ? holder->browsing_context : NULL;
    if (!parent || parent->discarded || parent->active != holder) return NULL;
    for (DBrowsingContext *at = parent->first_child; at; at = at->next_sibling)
        if (at->frame_element == element && at->frame_holder == holder && d_frame_link_live(at)) return at;
    return NULL;
}

/* An iframe with no context, connected in a document that is a context's
 * active one, is offered to the host's hook (dom/frames.h § THE HOST'S
 * HOOK), which may make the child then and there. Not under a provider
 * loan, since a child's creation refuses one. -1 when the task failed
 * meanwhile (the runtime's budget, as context_navigate asks after its
 * policy), so the getter throws; 0 otherwise, whatever the host did. */
static int frame_ask(os64_dom_t *dom, const os64_html_node_t *element)
{
    os64_dom_t *holder = d_owner(dom, element);
    os64_dom_cluster_t *cluster = holder ? holder->cluster : NULL;
    if (!cluster || !cluster->frame_wanted || cluster->provider_borrows) return 0;
    DBrowsingContext *parent = holder->browsing_context;
    const os64_html_node_t *document = holder->document->document;
    if (!parent || parent->discarded || parent->active != holder || !d_delivery_active(holder) ||
        os64_html_node_document(element) != document || os64_html_shadow_including_root(element) != document)
        return 0;
    cluster->frame_wanted(cluster->frame_wanted_opaque, holder, element);
    os64_js_outcome_t out;
    return os64_js_check_budget(holder->runtime, OS64_JS_ABI_ID, &out) == OS64_JS_OK ? 0 : -1;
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
        return set ? d_reflection_set(owner, ctx, node, &kRows[magic], value)
                   : d_reflection_get(owner, ctx, node, &kRows[magic]);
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
        if (frame_ask(dom, node) < 0) return JS_EXCEPTION;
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
        d_method_named(dom, ctx, prototype, "getSVGDocument", frame_member, 0, F_SVG_DOCUMENT) < 0 ||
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
