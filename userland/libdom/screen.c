#include "internal.h"

/* `screen` and `devicePixelRatio` (CSSOM View § 4, the Screen interface;
 * the Screen Orientation API's ScreenOrientation): the display the host
 * says the page is on, given at creation in device pixels
 * (options.screen), reported in CSS pixels at the page's zoom as it is
 * when asked, which is what a zoomed page in Chrome is told: at 125% a
 * 1920-pixel display is 1536 wide and devicePixelRatio is 1.25. The
 * orientation is the display's shape; it never changes here, so its
 * `change` event never fires, and lock() is refused, as a desktop browser
 * refuses it. Where the window's area begins, Chrome's availLeft and
 * availTop, is a place and not a length, so it may be negative. Under
 * Chrome's agent Screen also has isExtended (chrome.c). window's screen
 * and devicePixelRatio are [Replaceable]: a page may assign over them.
 * Zoom-dependent reads ask the owner's door when the zoom cannot be read: a
 * retired window's answer their inert rows (0), as Chrome 159's do; stored
 * color depth and orientation remain ordinary data. */

static JSClassID screen_slot, orientation_slot;

static bool zoom_read(os64_dom_t *dom, uint32_t *out)
{
    if (!d_provider_enter(dom)) return false;
    uint32_t zoom = dom->options.zoom != NULL ? dom->options.zoom(dom->options.host_opaque) : 1000;
    *out = zoom != 0 ? zoom : 1000;
    d_provider_leave(dom);
    return d_delivery_active(dom);
}

/* A device length at the page's zoom, in whole CSS pixels. */
static int32_t css(uint32_t zoom, int32_t device)
{
    return device > 0 ? (int32_t)((int64_t)device * 1000 / zoom) : 0;
}

/* A device coordinate at the page's zoom, in whole CSS pixels: a place on
 * the display, which may be left of or above its origin. */
static int32_t at(uint32_t zoom, int32_t device)
{
    return (int32_t)((int64_t)device * 1000 / zoom);
}

bool d_screen_media(os64_dom_t *dom, double *width, double *height, double *ratio)
{
    uint32_t zoom;
    *width = *height = *ratio = 0;
    if (!zoom_read(dom, &zoom)) return false;
    *width = css(zoom, dom->options.screen.width);
    *height = css(zoom, dom->options.screen.height);
    *ratio = zoom / 1000.0;
    return true;
}

enum {
    W_SCREEN, W_RATIO, S_WIDTH, S_HEIGHT, S_AVAIL_WIDTH, S_AVAIL_HEIGHT, S_AVAIL_LEFT, S_AVAIL_TOP, S_COLOR_DEPTH,
    S_ORIENTATION,
    O_TYPE, O_ANGLE, O_LOCK, O_UNLOCK
};

/* lock(orientation)'s answer, a promise rejected with the exception
 * pending (WebIDL: a promise-returning operation rejects where another
 * would throw), the member's, or, when none is, the orientation object's
 * promise rejected with its NotSupportedError, the steps' own
 * (d_object_realm says why). */
static JSValue refused(JSContext *ctx, JSValueConst self)
{
    /* A runtime that must stop keeps its exception, uncatchable. */
    if (JS_HasException(ctx) && !d_exception_catchable(ctx)) return JS_EXCEPTION;
    JSValue error = JS_GetException(ctx);
    bool thrown = !JS_IsNull(error) && !JS_IsUninitialized(error);
    JSContext *made = thrown ? ctx : d_object_realm(ctx, self);
    if (!thrown) {
        (void)d_error(made, "NotSupportedError", "screen.orientation.lock() is not available on this device");
        error = JS_GetException(ctx);
    }
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(made, resolving);
    if (JS_IsException(promise)) {
        JS_FreeValue(ctx, error);
        return promise;
    }
    JSValue done = JS_Call(made, resolving[1], JS_UNDEFINED, 1, (JSValueConst *)&error);
    JS_FreeValue(ctx, error);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    if (JS_IsException(done)) {
        JS_FreeValue(ctx, promise);
        return done;
    }
    JS_FreeValue(ctx, done);
    return promise;
}

static JSValue screen_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                             JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    const os64_dom_screen_t *s = &dom->options.screen;
    if (magic == W_SCREEN || magic == W_RATIO) {
        const char *name = magic == W_SCREEN ? "screen" : "devicePixelRatio";
        /* [Replaceable]: the assignment becomes window's own property. */
        if (set) {
            JSValue global = d_binding_global(dom, ctx);
            int done = JS_DefinePropertyValueStr(ctx, global, name, JS_DupValue(ctx, argc > 0 ? argv[0] : JS_UNDEFINED),
                                                 JS_PROP_C_W_E);
            JS_FreeValue(ctx, global);
            return done < 0 ? JS_EXCEPTION : JS_UNDEFINED;
        }
        if (magic == W_RATIO) {
            /* zoom_read fails only for a window whose delivery has ended,
             * which the owner's door answers. */
            uint32_t zoom;
            if (zoom_read(dom, &zoom)) return JS_NewFloat64(ctx, zoom / 1000.0);
            return d_owner_refusal(ctx, d_owner_live(dom, ctx), D_INERT_WINDOW_DEVICEPIXELRATIO);
        }
        return JS_DupValue(ctx, dom->screen->value);
    }
    if (magic <= S_ORIENTATION) {
        /* The screen it is called on answers, from its own window: its
         * zoom, and its orientation object. */
        dom = d_receiver_binding(dom, ctx, self, D_RECEIVER_SCREEN);
        if (dom == NULL) return JS_EXCEPTION;
        s = &dom->options.screen;
        static const unsigned kInert[] = {D_INERT_SCREEN_WIDTH, D_INERT_SCREEN_HEIGHT, D_INERT_SCREEN_AVAILWIDTH,
                                          D_INERT_SCREEN_AVAILHEIGHT, D_INERT_SCREEN_AVAILLEFT, D_INERT_SCREEN_AVAILTOP};
        uint32_t zoom = 1000;
        if (magic >= S_WIDTH && magic <= S_AVAIL_TOP && !zoom_read(dom, &zoom))
            return d_owner_refusal(ctx, d_owner_live(dom, ctx), kInert[magic - S_WIDTH]);
        switch (magic) {
        case S_WIDTH: return JS_NewInt32(ctx, css(zoom, s->width));
        case S_HEIGHT: return JS_NewInt32(ctx, css(zoom, s->height));
        case S_AVAIL_WIDTH: return JS_NewInt32(ctx, css(zoom, s->avail_width));
        case S_AVAIL_HEIGHT: return JS_NewInt32(ctx, css(zoom, s->avail_height));
        case S_AVAIL_LEFT: return JS_NewInt32(ctx, at(zoom, s->avail_left));
        case S_AVAIL_TOP: return JS_NewInt32(ctx, at(zoom, s->avail_top));
        case S_COLOR_DEPTH: return JS_NewUint32(ctx, s->color_depth);
        default: return JS_DupValue(ctx, dom->orientation->value);
        }
    }
    if (JS_GetOpaque(self, os64_js_class_id(&orientation_slot)) == NULL)
        return JS_ThrowTypeError(ctx, "Expected a ScreenOrientation");
    switch (magic) {
    case O_TYPE: return JS_NewString(ctx, s->width >= s->height ? "landscape-primary" : "portrait-primary");
    case O_ANGLE: return JS_NewInt32(ctx, 0);
    case O_LOCK: {
        /* The argument is an OrientationLockType; a lock of any is refused. */
        static const char *const kLocks[] = {"any", "natural", "landscape", "portrait", "portrait-primary",
                                             "portrait-secondary", "landscape-primary", "landscape-secondary"};
        if (argc < 1) {
            JS_ThrowTypeError(ctx, "lock needs an orientation");
            return refused(ctx, self);
        }
        const char *text = JS_ToCString(ctx, argv[0]);
        if (text == NULL) return refused(ctx, self);
        bool known = false;
        for (size_t i = 0; i < sizeof(kLocks) / sizeof(kLocks[0]); i++) known = known || os64_streq(text, kLocks[i]);
        JS_FreeCString(ctx, text);
        if (!known) JS_ThrowTypeError(ctx, "That is not an orientation lock type");
        return refused(ctx, self);
    }
    default: return JS_UNDEFINED;
    }
}

static void clear(JSRuntime *rt, JSValue value)
{
    (void)rt;
    JS_SetOpaque(value, NULL);
}

int d_screen_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef screen_class = {.class_name = "Screen"};
    static const JSClassDef orientation_class = {.class_name = "ScreenOrientation", .finalizer = clear};
    JSClassID screen_id = os64_js_class_id(&screen_slot), orientation_id = os64_js_class_id(&orientation_slot);
    JSValue screen_prototype, orientation_prototype;
    if (d_interface_class(dom, ctx, global, screen_id, &screen_class, &screen_prototype) < 0 ||
        d_interface_class(dom, ctx, global, orientation_id, &orientation_class, &orientation_prototype) < 0)
        return -1;
    static const struct { const char *name; int magic; } kScreen[] = {
        {"width", S_WIDTH}, {"height", S_HEIGHT}, {"availWidth", S_AVAIL_WIDTH},
        {"availHeight", S_AVAIL_HEIGHT}, {"colorDepth", S_COLOR_DEPTH}, {"pixelDepth", S_COLOR_DEPTH},
        {"availLeft", S_AVAIL_LEFT}, {"availTop", S_AVAIL_TOP},
        {"orientation", S_ORIENTATION},
    };
    for (size_t i = 0; i < sizeof(kScreen) / sizeof(kScreen[0]); i++)
        if (d_accessor(dom, ctx, screen_prototype, kScreen[i].name, screen_member, kScreen[i].magic, false) < 0)
            return -1;
    if (d_accessor(dom, ctx, orientation_prototype, "type", screen_member, O_TYPE, false) < 0 ||
        d_accessor(dom, ctx, orientation_prototype, "angle", screen_member, O_ANGLE, false) < 0 ||
        d_method(dom, ctx, orientation_prototype, "lock", screen_member, 1, O_LOCK) < 0 ||
        d_method(dom, ctx, orientation_prototype, "unlock", screen_member, 0, O_UNLOCK) < 0 ||
        d_event_target(dom, ctx, orientation_prototype, orientation_id, NULL) < 0 ||
        d_event_handler(dom, ctx, orientation_prototype, D_EVENT_CHANGE) < 0)
        return -1;
    JSValue screen = JS_NewObjectClass(ctx, (int)screen_id);
    dom->screen = d_retain(dom, ctx, screen);
    if (dom->screen == NULL) return -1;
    /* A plain event target's opaque is its registry entry. */
    JSValue orientation = JS_NewObjectClass(ctx, (int)orientation_id);
    dom->orientation = d_retain(dom, ctx, orientation);
    if (dom->orientation == NULL) return -1;
    JS_SetOpaque(orientation, dom->orientation);
    return d_accessor(dom, ctx, global, "screen", screen_member, W_SCREEN, true) < 0 ||
           d_accessor(dom, ctx, global, "devicePixelRatio", screen_member, W_RATIO, true) < 0 ? -1 : 0;
}
