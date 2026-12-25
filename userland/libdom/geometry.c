#include "internal.h"

enum {
    G_OFFSET_LEFT, G_OFFSET_TOP, G_OFFSET_WIDTH, G_OFFSET_HEIGHT, G_OFFSET_PARENT,
    G_CLIENT_LEFT, G_CLIENT_TOP, G_CLIENT_WIDTH, G_CLIENT_HEIGHT, G_SCROLL_LEFT, G_SCROLL_TOP, G_RECT
};

void os64_dom_set_geometry(os64_dom_t *dom, os64_dom_geometry_provider_t provider, void *opaque)
{
    if (dom == NULL || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    dom->geometry = provider;
    dom->geometry_opaque = opaque;
}

os64_dom_geometry_stats_t os64_dom_geometry_stats(os64_dom_t *dom, bool reset)
{
    os64_dom_geometry_stats_t result = {0};
    if (dom != NULL) {
        result = dom->geometry_stats;
        if (reset) dom->geometry_stats = (os64_dom_geometry_stats_t){0};
    }
    return result;
}

static uint64_t add_count(uint64_t a, uint64_t b)
{
    return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

/* The work counter (d_work) before a provider call, which throws only when
 * the last check failed, and after it, by what the call made. */
static bool budget(os64_dom_t *dom, JSContext *ctx)
{
    return d_work(dom, ctx, 0, "Geometry requires a live script budget");
}

static bool budget_after(os64_dom_t *dom, JSContext *ctx, uint64_t layouts)
{
    return d_work_after_layout(dom, ctx, layouts, "Geometry requires a live script budget");
}

d_owner_t d_geometry_read(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                          os64_dom_geometry_need_t need, os64_dom_geometry_t *out)
{
    static const d_owner_t thrown = {D_OWNER_THROWN};
    dom = d_owner(dom, element);
    os64_memset(out, 0, sizeof(*out));
    out->need = need;
    // Foreign elements share the Element prototype but their geometry is
    // outside the HTML provider contract: the empty snapshot.
    if (element->ns != OS64_HTML_NS_HTML) return budget_after(dom, ctx, 0) ? (d_owner_t){D_OWNER_LIVE} : thrown;
    if (dom->geometry == NULL) {
        // A departed window has no providers and still answers as retired.
        d_owner_t owner = d_owner_live(dom, ctx);
        if (owner.is != D_OWNER_LIVE) return owner;
        d_error(ctx, "InvalidStateError", "No layout provider is installed");
        return thrown;
    }
    if (!budget(dom, ctx)) return thrown;
    d_owner_t owner = d_owner_borrow(dom, ctx);
    if (owner.is != D_OWNER_LIVE) return owner;
    bool ready = dom->geometry(dom->geometry_opaque, element, out);
    d_provider_leave(dom);
    dom->geometry_stats.layouts = add_count(dom->geometry_stats.layouts, out->layouts);
    dom->geometry_stats.elapsed_us = add_count(dom->geometry_stats.elapsed_us, out->elapsed_us);
    if (!budget_after(dom, ctx, out->layouts)) return thrown;
    if ((owner = d_owner_live(dom, ctx)).is != D_OWNER_LIVE) {
        // What the provider wrote is a live window's; a retired one's is empty.
        os64_memset(out, 0, sizeof(*out));
        out->need = need;
        return owner;
    }
    if (!ready) {
        d_error(ctx, "InvalidStateError", "A current layout could not be produced");
        return thrown;
    }
    return owner;
}

static JSValue geometry(JSContext *ctx, JSValueConst self, int argc,
                         JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc;
    (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    if (node->kind != OS64_HTML_ELEMENT)
        return JS_ThrowTypeError(ctx, "Geometry requires an element");
    os64_dom_geometry_t snapshot = {0};
    os64_dom_geometry_need_t need = magic == G_RECT ? OS64_DOM_NEED_ALL
                                  : magic == G_SCROLL_LEFT || magic == G_SCROLL_TOP ? OS64_DOM_NEED_REACH
                                  : OS64_DOM_NEED_BOXES;
    if (d_geometry_read(dom, ctx, node, need, &snapshot).is == D_OWNER_THROWN) return JS_EXCEPTION;
    switch (magic) {
    case G_OFFSET_LEFT: return JS_NewInt32(ctx, snapshot.offset_left);
    case G_OFFSET_TOP: return JS_NewInt32(ctx, snapshot.offset_top);
    case G_OFFSET_WIDTH: return JS_NewInt32(ctx, snapshot.offset_width);
    case G_OFFSET_HEIGHT: return JS_NewInt32(ctx, snapshot.offset_height);
    case G_OFFSET_PARENT: return d_wrap(dom, ctx, snapshot.offset_parent);
    case G_CLIENT_LEFT: return JS_NewInt32(ctx, snapshot.client_left);
    case G_CLIENT_TOP: return JS_NewInt32(ctx, snapshot.client_top);
    case G_CLIENT_WIDTH: return JS_NewInt32(ctx, snapshot.client_width);
    case G_CLIENT_HEIGHT: return JS_NewInt32(ctx, snapshot.client_height);
    case G_SCROLL_LEFT: return JS_NewInt32(ctx, snapshot.scroll_left);
    case G_SCROLL_TOP: return JS_NewInt32(ctx, snapshot.scroll_top);
    default: break;
    }
    /* A DOMRect where the Modern Web's row made one (rect.c); without it,
     * the same eight numbers on a plain object. */
    if (dom->options.modern)
        return d_rect_new(dom, ctx, false, snapshot.x, snapshot.y, snapshot.width, snapshot.height);
    JSValue rect = JS_NewObject(ctx);
    if (JS_IsException(rect)) return rect;
    const char *const names[] = {"x", "y", "width", "height", "left", "top", "right", "bottom"};
    const double values[] = {snapshot.x, snapshot.y, snapshot.width, snapshot.height,
                            snapshot.x, snapshot.y, snapshot.x + snapshot.width,
                            snapshot.y + snapshot.height};
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        // Define own properties: Object.prototype setters cannot intercept a
        // native geometry result or execute script while it is assembled.
        if (JS_DefinePropertyValueStr(ctx, rect, names[i], JS_NewFloat64(ctx, values[i]),
                                     JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, rect);
            return JS_EXCEPTION;
        }
    }
    return rect;
}

int d_geometry_install(os64_dom_t *dom, JSContext *ctx)
{
    JSValueConst prototype = dom->prototypes[D_PROTO_ELEMENT]->value;
    static const char *const names[] = {
        "offsetLeft", "offsetTop", "offsetWidth", "offsetHeight", "offsetParent",
        "clientLeft", "clientTop", "clientWidth", "clientHeight", "scrollLeft", "scrollTop"
    };
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (d_accessor(dom, ctx, prototype, names[i], geometry, (int)i, false) < 0)
            return -1;
    return d_method(dom, ctx, prototype, "getBoundingClientRect", geometry, 0, G_RECT);
}
