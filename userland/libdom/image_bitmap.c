#include "internal.h"
#include <math.h>
#include <os64/fmt.h>

/* IMAGE BITMAPS (docs/design/pending/IMAGE_BITMAP.md): createImageBitmap()
 * and what it hands back, a picture whole and still, whatever becomes of
 * the img, the canvas or the bytes it was made from.
 *
 * THE PIXELS are one block of premultiplied sRGB, 4 bytes each, among the
 * bytes the page keeps outside the engine (kept.c), so they are charged to
 * the page's body bound and freed with the binding if no finalizer runs.
 * The block is written once, before the object exists, and only read after:
 * a draw borrows it and copies nothing, and a clone inside the page's
 * runtime is another reference to it (clone.c). One that crosses to a
 * worker or another window is a copy (clone_pack.c), charged where it
 * lands.
 *
 * WHEN IT SETTLES is Chrome 159's: a Blob is decoded by the host, a
 * window's on threads of its own and a worker's on the worker's, and
 * answered in a task of its own, in the order asked; everything else is
 * copied inside the call and its promise fulfilled in a microtask; what is
 * refused is a promise already rejected. A window that has gone answers a
 * Blob undefined and anything else with a promise that waits for good, and
 * a Blob asked before it went is dropped with its promise unsettled
 * (tools/bitmap_captures). */

/* A bitmap past its source's own size, by a crop or a resize, holds at
 * most what a canvas may (canvas_options_default). */
#define BITMAP_PIXELS ((uint64_t)8 << 20)
/* A window's Blobs with the host's decoder at once: each holds a whole
 * picture from its decode until its task runs. A worker's go one at a
 * time: its decoder does nothing until it is asked for the oldest's, and
 * another out would be a copy of its bytes that waits. */
#define JOBS_OUT 4

static JSClassID bitmap_slot;
typedef struct {
    os64_dom_t *dom;
    DKept *pixels;              /* NULL once closed */
    uint32_t width, height;
    bool origin_clean;
} DImageBitmap;

/* What one call asked for, its arguments and options converted. */
typedef struct {
    const DAsked *as;           /* the function as an error names it */
    int64_t x, y;               /* the rectangle's corner, and its size */
    uint32_t w, h;
    bool cut;                   /* a rectangle was given */
    uint32_t to_w, to_h;        /* resizeWidth, resizeHeight; 0 not given */
    bool flip, pixelated;
} DBitmapAsked;

/* The picture a bitmap is made from, borrowed until the next call that can
 * run a script. */
typedef struct {
    draw2d_surface_t surface;
    bool rgba;                  /* an ImageData's bytes, straight */
    bool origin_clean;
} DBitmapSource;

typedef struct DBitmapJob {
    struct DBitmapJob *next;
    DKept *bytes;               /* the Blob's, until the decoder has them */
    void *handle;
    int status;                 /* 0 waits, 1 a picture, -1 none */
    DBitmapAsked asked;
    JSValue resolve, reject;
    draw2d_surface_t pixels;
} DBitmapJob;

static const DAsked kWindow = {"createImageBitmap", "Window", "ImageBitmapOptions", NULL};
static const DAsked kWorker = {"createImageBitmap", "WorkerGlobalScope", "ImageBitmapOptions", NULL};

static void bitmap_finalize(JSRuntime *rt, JSValue value)
{
    DImageBitmap *bitmap = JS_GetOpaque(value, os64_js_class_id(&bitmap_slot));
    if (bitmap == NULL) return;
    d_kept_unref(bitmap->pixels);
    js_free_rt(rt, bitmap);
}

static DImageBitmap *bitmap_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&bitmap_slot));
}

bool d_image_bitmap_view(JSValueConst value, draw2d_surface_t *surface, bool *origin_clean)
{
    const DImageBitmap *bitmap = bitmap_of(value);
    if (bitmap == NULL) return false;
    *surface = (draw2d_surface_t){0};
    *origin_clean = bitmap->origin_clean;
    if (bitmap->pixels != NULL)
        *surface = (draw2d_surface_t){(void *)d_kept_bytes(bitmap->pixels), bitmap->width, bitmap->height,
                                      (size_t)bitmap->width * 4, d_kept_length(bitmap->pixels),
                                      DRAW2D_ARGB8_PREMULTIPLIED};
    return true;
}

bool d_image_bitmap_parts(JSValueConst value, DPicture *picture, bool *origin_clean)
{
    const DImageBitmap *bitmap = bitmap_of(value);
    if (bitmap == NULL) return false;
    *picture = (DPicture){bitmap->pixels, bitmap->width, bitmap->height};
    *origin_clean = bitmap->origin_clean;
    return true;
}

/* ── The pixels ────────────────────────────────────────────────────── */

/* `count` pixels of row `y` from column `x`, all of them the source's, as
 * premultiplied ARGB. */
static void row_read(const DBitmapSource *source, uint32_t x, uint32_t y, uint32_t count, uint32_t *out)
{
    const draw2d_surface_t *s = &source->surface;
    const uint8_t *row = (const uint8_t *)s->pixels + (size_t)y * s->stride;
    if (source->rgba) {
        const uint8_t *p = row + (size_t)x * 4;
        for (uint32_t i = 0; i < count; i++, p += 4)
            out[i] = draw2d_pack(draw2d_color((uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2],
                                              65535, 65535));
    } else if (s->format == DRAW2D_ARGB16_PREMULTIPLIED) {
        const draw2d_pixel_t *p = (const draw2d_pixel_t *)row + x;
        for (uint32_t i = 0; i < count; i++) out[i] = draw2d_pack(p[i]);
    } else if (s->format == DRAW2D_ARGB8_STRAIGHT) {
        const uint32_t *p = (const uint32_t *)row + x;
        for (uint32_t i = 0; i < count; i++) out[i] = draw2d_pack(draw2d_color(p[i], 65535, 65535));
    } else {
        os64_memcpy(out, (const uint32_t *)row + x, (size_t)count * 4);
    }
}

/* The w by h rectangle at (x, y) of the source, clear where it leaves the
 * source, turned over top to bottom when `flip`. */
static void rectangle_read(const DBitmapSource *source, int64_t x, int64_t y, uint32_t w, uint32_t h, bool flip,
                           uint32_t *out)
{
    int64_t left = x < 0 ? 0 : x, right = x + w < source->surface.width ? x + w : source->surface.width;
    for (uint32_t i = 0; i < h; i++) {
        uint32_t *row = out + (size_t)(flip ? h - 1 - i : i) * w;
        int64_t at = y + i;
        if (at < 0 || at >= source->surface.height || right <= left) {
            os64_memset(row, 0, (size_t)w * 4);
            continue;
        }
        size_t before = (size_t)(left - x), inside = (size_t)(right - left);
        os64_memset(row, 0, before * 4);
        row_read(source, (uint32_t)left, (uint32_t)at, (uint32_t)inside, row + before);
        os64_memset(row + before + inside, 0, (w - before - inside) * 4);
    }
}

/* `picture`, all of it, drawn w by h into the cleared `out`, as a canvas
 * draws one: `smooth` blends neighbours, and otherwise each pixel is the
 * nearest one. False when there is no memory to draw with. */
static bool scaled(os64_dom_t *dom, const draw2d_surface_t *picture, uint32_t w, uint32_t h, bool flip, bool smooth,
                   uint32_t *out)
{
    uint8_t *rows = d_alloc(dom, h);
    if (rows == NULL) return false;
    os64_memset(rows, 255, h);
    os64_memset(out, 0, (size_t)w * h * 4);
    draw2d_surface_t to = {out, w, h, (size_t)w * 4, (size_t)w * h * 4, DRAW2D_ARGB8_PREMULTIPLIED};
    double down = (double)picture->height / h;
    draw2d_image_t image = {*picture,
                            {(double)picture->width / w, 0, 0, flip ? -down : down, 0, flip ? picture->height : 0},
                            smooth};
    draw2d_status_t status = draw2d_paint_image_rows_at(&to, rows, h, &image, 0, 0,
                                                        (draw2d_composite_t){DRAW2D_SOURCE_OVER, 65535},
                                                        (uint64_t)w * h, NULL);
    d_free(dom, rows);
    return status == DRAW2D_OK;
}

/* The size a w by h rectangle's bitmap has: one side given keeps the shape,
 * the other rounded up. */
static void size_asked(const DBitmapAsked *asked, uint32_t w, uint32_t h, uint64_t *to_w, uint64_t *to_h)
{
    *to_w = asked->to_w != 0 ? asked->to_w : asked->to_h != 0 ? ((uint64_t)asked->to_h * w + h - 1) / h : w;
    *to_h = asked->to_h != 0 ? asked->to_h : asked->to_w != 0 ? ((uint64_t)asked->to_w * h + w - 1) / w : h;
}

/* The bitmap's pixels and size, or NULL with *why it could not be made. */
static DKept *pixels_made(os64_dom_t *dom, const DBitmapSource *source, const DBitmapAsked *asked, uint32_t *width,
                          uint32_t *height, const char **why)
{
    const draw2d_surface_t *s = &source->surface;
    int64_t x = asked->cut ? asked->x : 0, y = asked->cut ? asked->y : 0;
    uint32_t w = asked->cut ? asked->w : s->width, h = asked->cut ? asked->h : s->height;
    uint64_t to_w, to_h;
    size_asked(asked, w, h, &to_w, &to_h);
    uint64_t most = (uint64_t)s->width * s->height;
    if (most < BITMAP_PIXELS) most = BITMAP_PIXELS;
    *width = to_w > UINT32_MAX ? UINT32_MAX : (uint32_t)to_w;
    *height = to_h > UINT32_MAX ? UINT32_MAX : (uint32_t)to_h;
    *why = "more pixels than one may hold";
    if ((uint64_t)w * h > most || to_w > UINT32_MAX || to_h > UINT32_MAX || to_w * to_h > most) return NULL;
    *why = "over the page's picture memory";
    DKept *made = d_kept_new_whole(dom, (size_t)to_w * (size_t)to_h * 4);
    if (made == NULL) return NULL;
    uint32_t *out = (uint32_t *)d_kept_room(made);
    /* A picture that draws nothing (an SVG whose view box is empty) is lent
     * with no pixels, and is clear. */
    if (s->pixels == NULL) {
        os64_memset(out, 0, (size_t)to_w * (size_t)to_h * 4);
        return made;
    }
    if (to_w == w && to_h == h) {
        rectangle_read(source, x, y, w, h, asked->flip, out);
        return made;
    }
    /* Scaled from the source where it lies, or, when the rectangle leaves
     * the source or its bytes are no surface's, from a copy with the clear
     * part in it: the painter repeats a picture's edge outside it. */
    DKept *copy = NULL;
    draw2d_surface_t cut = *s;
    if (!source->rgba && x >= 0 && y >= 0 && x + w <= s->width && y + h <= s->height) {
        size_t offset = (size_t)y * s->stride +
                        (size_t)x * (s->format == DRAW2D_ARGB16_PREMULTIPLIED ? sizeof(draw2d_pixel_t) : 4);
        cut.pixels = (uint8_t *)s->pixels + offset;
        cut.capacity -= offset;
        cut.width = w;
        cut.height = h;
    } else {
        copy = d_kept_new_whole(dom, (size_t)w * h * 4);
        if (copy == NULL) {
            d_kept_unref(made);
            return NULL;
        }
        uint32_t *room = (uint32_t *)d_kept_room(copy);
        rectangle_read(source, x, y, w, h, false, room);
        cut = (draw2d_surface_t){room, w, h, (size_t)w * 4, (size_t)w * h * 4, DRAW2D_ARGB8_PREMULTIPLIED};
    }
    bool drawn = scaled(dom, &cut, *width, *height, asked->flip, !asked->pixelated, out);
    d_kept_unref(copy);
    if (drawn) return made;
    d_kept_unref(made);
    return NULL;
}

/* The page's record told of a picture this browser has and does not give. */
static void refusal_told(os64_dom_t *dom, uint32_t width, uint32_t height, const char *why)
{
    if (dom->image_provider.bitmap_refused == NULL || !d_provider_enter(dom)) return;
    dom->image_provider.bitmap_refused(dom->image_provider.opaque, width, height, why);
    d_provider_leave(dom);
}

/* ── The object ────────────────────────────────────────────────────── */

static JSValue refused(JSContext *ctx, const DAsked *as, const char *name, const char *reason)
{
    char whole[256];
    if (JS_GetErrorDialect(ctx) == JS_ERROR_DIALECT_V8)
        os64_snprintf(whole, sizeof(whole), "Failed to execute '%s' on '%s': %s", as->op, as->interface, reason);
    else os64_snprintf(whole, sizeof(whole), "%s", reason);
    return d_error(ctx, name, whole);
}

/* A new ImageBitmap in the realm `ctx` of these pixels, whose reference it
 * takes, or an exception pending and the reference dropped. */
static JSValue bitmap_wrap(os64_dom_t *dom, JSContext *ctx, DPicture picture, bool origin_clean)
{
    JSValue object = JS_NewObjectClass(ctx, os64_js_class_id(&bitmap_slot));
    DImageBitmap *bitmap = JS_IsException(object) ? NULL : js_mallocz(ctx, sizeof(*bitmap));
    if (bitmap == NULL) {
        JS_FreeValue(ctx, object);
        d_kept_unref(picture.pixels);
        return JS_EXCEPTION;
    }
    *bitmap = (DImageBitmap){dom, picture.pixels, picture.width, picture.height, origin_clean};
    JS_SetOpaque(object, bitmap);
    return object;
}

JSValue d_image_bitmap_of(os64_dom_t *dom, JSContext *ctx, const DPicture *picture)
{
    d_kept_ref(picture->pixels);
    return bitmap_wrap(dom, ctx, *picture, true);
}

/* close(): the object keeps nothing of its picture. */
static void bitmap_empty(DImageBitmap *bitmap)
{
    d_kept_unref(bitmap->pixels);
    bitmap->pixels = NULL;
    bitmap->width = bitmap->height = 0;
}

bool d_image_bitmap_close(JSValueConst value)
{
    DImageBitmap *bitmap = bitmap_of(value);
    if (bitmap != NULL) bitmap_empty(bitmap);
    return bitmap != NULL;
}

/* A new ImageBitmap of `source` in the realm `ctx`, or an exception
 * pending: InvalidStateError when its pixels cannot be had. */
static JSValue bitmap_new(os64_dom_t *dom, JSContext *ctx, const DBitmapSource *source, const DBitmapAsked *asked)
{
    uint32_t width, height;
    const char *why;
    DKept *pixels = pixels_made(dom, source, asked, &width, &height, &why);
    if (pixels == NULL) {
        refusal_told(dom, width, height, why);
        return refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.");
    }
    return bitmap_wrap(dom, ctx, (DPicture){pixels, width, height}, source->origin_clean);
}

static JSValue construct(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    (void)new_target; (void)argc; (void)argv;
    return d_throw_illegal_constructor(ctx, "ImageBitmap");
}

enum { B_WIDTH, B_HEIGHT, B_CLOSE };
static JSValue member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DImageBitmap *bitmap = bitmap_of(self);
    if (d_receiver_admit(dom, ctx, bitmap != NULL ? bitmap->dom : NULL, "Illegal invocation") == NULL)
        return JS_EXCEPTION;
    if (magic != B_CLOSE) return JS_NewUint32(ctx, magic == B_WIDTH ? bitmap->width : bitmap->height);
    bitmap_empty(bitmap);
    return JS_UNDEFINED;
}

/* ── The arguments ─────────────────────────────────────────────────── */

/* WebIDL's [EnforceRange] unsigned long, where 0 is refused later: *side is
 * left alone, and *zero set, for a side of none. */
static int side_read(JSContext *ctx, const DAsked *as, JSValueConst options, const char *name, uint32_t *side,
                     bool *zero)
{
    JSValue value = d_dictionary_get(ctx, options, name);
    if (JS_IsException(value)) return -1;
    if (JS_IsUndefined(value)) return 0;
    const char *why = JS_IsSymbol(value) ? "Cannot convert a Symbol value to a number"
                    : JS_IsBigInt(ctx, value) ? "Cannot convert a BigInt value to a number" : NULL;
    double number = 0;
    int status = why == NULL ? JS_ToFloat64(ctx, &number, value) : 0;
    JS_FreeValue(ctx, value);
    if (status < 0) return -1;
    if (why == NULL) {
        if (isnan(number)) why = "Value is not of type 'unsigned long'.";
        else if (isinf(number)) why = "Value is infinite and not of type 'unsigned long'.";
        else if (trunc(number) < 0 || trunc(number) > UINT32_MAX)
            why = "Value is outside the 'unsigned long' value range.";
    }
    if (why != NULL) {
        d_asked_member_refused(ctx, as, name, why);
        return -1;
    }
    *side = (uint32_t)number;
    if (*side == 0) *zero = true;
    return 0;
}

/* The dictionary, its members read in the order WebIDL reads them.
 * premultiplyAlpha and colorSpaceConversion are read for their words and
 * change nothing a page can see: a 2D canvas reads back the same pixels
 * for all three of the first, and a picture is kept as its file stores it
 * whatever the second asks (DEBTS.md). `from-image` and `none` are one
 * picture in Chrome 159, a JPEG's turn applied in both. */
static int options_read(JSContext *ctx, JSValueConst options, DBitmapAsked *asked, bool *zero)
{
    static const char *const conversions[] = {"none", "default", NULL};
    static const char *const orientations[] = {"from-image", "flipY", "none", NULL};
    static const char *const alphas[] = {"none", "premultiply", "default", NULL};
    static const char *const qualities[] = {"low", "medium", "high", "pixelated", NULL};
    if (JS_IsUndefined(options) || JS_IsNull(options)) return 0;
    if (!JS_IsObject(options)) {
        d_asked_not_of_type(ctx, asked->as);
        return -1;
    }
    if (d_asked_read(ctx, asked->as, options, "colorSpaceConversion", "ColorSpaceConversion", conversions) < 0)
        return -1;
    JSValue value = d_dictionary_get(ctx, options, "imageOrientation");
    if (JS_IsException(value)) return -1;
    if (!JS_IsUndefined(value)) {
        int word = d_asked_enum(ctx, asked->as, "imageOrientation", "ImageOrientation", orientations, value);
        if (word < 0) return -1;
        asked->flip = word == 1;
    }
    if (d_asked_read(ctx, asked->as, options, "premultiplyAlpha", "PremultiplyAlpha", alphas) < 0 ||
        side_read(ctx, asked->as, options, "resizeHeight", &asked->to_h, zero) < 0)
        return -1;
    value = d_dictionary_get(ctx, options, "resizeQuality");
    if (JS_IsException(value)) return -1;
    if (!JS_IsUndefined(value)) {
        int word = d_asked_enum(ctx, asked->as, "resizeQuality", "ResizeQuality", qualities, value);
        if (word < 0) return -1;
        asked->pixelated = word == 3;
    }
    return side_read(ctx, asked->as, options, "resizeWidth", &asked->to_w, zero);
}

/* sx, sy, sw and sh, each a WebIDL long: a size below none is measured the
 * other way from the corner. A side with no pixels, or one past where a
 * long reaches, is 0. */
static int rectangle_asked(JSContext *ctx, JSValueConst *argv, DBitmapAsked *asked)
{
    int32_t n[4];
    for (int i = 0; i < 4; i++) {
        if (JS_IsSymbol(argv[i]) || JS_IsBigInt(ctx, argv[i])) {
            d_asked_refused(ctx, asked->as, JS_IsSymbol(argv[i]) ? "Cannot convert a Symbol value to a number"
                                                               : "Cannot convert a BigInt value to a number");
            return -1;
        }
        if (JS_ToInt32(ctx, &n[i], argv[i]) < 0) return -1;
    }
    int64_t w = n[2], h = n[3];
    asked->cut = true;
    asked->x = w < 0 ? n[0] + w : n[0];
    asked->y = h < 0 ? n[1] + h : n[1];
    asked->w = w > 0 && n[0] + w > INT32_MAX ? 0 : (uint32_t)(w < 0 ? -w : w);
    asked->h = h > 0 && n[1] + h > INT32_MAX ? 0 : (uint32_t)(h < 0 ? -h : h);
    return 0;
}

/* ── The sources ───────────────────────────────────────────────────── */

typedef enum { S_NONE, S_BLOB, S_IMAGE, S_CANVAS, S_BITMAP, S_DATA, S_VIDEO, S_UNLENT } DBitmapKind;

/* What `value` is to createImageBitmap; S_UNLENT an interface that may be
 * a source and lends no picture here (SVG's `image`: DEBTS.md). */
static DBitmapKind kind_of(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const os64_html_node_t **node)
{
    const uint8_t *bytes;
    size_t length;
    const char *type;
    JSValue array;
    uint32_t w, h;
    if (bitmap_of(value) != NULL) return S_BITMAP;
    if (d_image_data_parts(value, &array, &w, &h)) return S_DATA;
    if (d_blob_get(value, &bytes, &length, &type)) return S_BLOB;
    if (JS_GetOpaque(value, dom->node_class) == NULL) return S_NONE;
    *node = d_node(dom, ctx, value);
    if (*node == NULL) {
        if (d_exception_catchable(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
        return S_NONE;
    }
    if ((*node)->kind != OS64_HTML_ELEMENT) return S_NONE;
    if ((*node)->ns == OS64_HTML_NS_SVG) return (*node)->name != NULL && os64_streq((*node)->name, "image") ? S_UNLENT : S_NONE;
    if ((*node)->ns != OS64_HTML_NS_HTML) return S_NONE;
    return (*node)->tag == OS64_HTML_TAG_IMG ? S_IMAGE : (*node)->tag == OS64_HTML_TAG_CANVAS ? S_CANVAS
         : (*node)->tag == OS64_HTML_TAG_VIDEO ? S_VIDEO : S_NONE;
}

static JSValue unusable(JSContext *ctx, const DBitmapAsked *asked)
{
    return refused(ctx, asked->as, "InvalidStateError", "The image source is not usable.");
}

/* A bitmap of `source`, whose own size must be some, made in `made`; what
 * is refused is thrown in `ctx`. */
static JSValue bitmap_from(os64_dom_t *dom, JSContext *ctx, JSContext *made, const DBitmapSource *source,
                           const DBitmapAsked *asked)
{
    if (source->surface.width == 0)
        return refused(ctx, asked->as, "InvalidStateError", "The image source's width is 0.");
    if (source->surface.height == 0)
        return refused(ctx, asked->as, "InvalidStateError", "The image source's height is 0.");
    return bitmap_new(dom, made, source, asked);
}

static JSValue from_image(os64_dom_t *dom, JSContext *ctx, JSContext *made, const os64_html_node_t *node,
                          const DBitmapAsked *asked)
{
    os64_dom_t *shown = d_owner(dom, node);
    d_owner_t live = d_owner_live(shown, ctx);
    if (live.is != D_OWNER_LIVE) return live.is == D_OWNER_INERT ? unusable(ctx, asked) : JS_EXCEPTION;
    os64_dom_image_view_t view;
    DImageLoan loan;
    /* What the img shows is asked first, and its pixels once the size they
     * are wanted at is known: an SVG is drawn once, and one too large to
     * draw at its own size can still be drawn at a smaller. */
    os64_dom_image_status_t status = d_image_borrow(shown, node, false, 0, 0, &view, &loan);
    JSValue bitmap;
    if (view.pending || view.empty || status == OS64_DOM_IMAGE_PENDING) bitmap = unusable(ctx, asked);
    else if (status == OS64_DOM_IMAGE_BROKEN)
        bitmap = refused(ctx, asked->as, "InvalidStateError", "The HTMLImageElement provided is in the 'broken' state.");
    else if (view.vector && (view.surface.width == 0 || view.surface.height == 0))
        /* One of no width or height is refused as such, whatever is asked
         * of it. */
        bitmap = bitmap_from(dom, ctx, made, &(DBitmapSource){view.surface, false, view.origin_clean}, asked);
    else if (status != OS64_DOM_IMAGE_READY || view.rows_missing) {
        if (status == OS64_DOM_IMAGE_REFUSED) refusal_told(dom, 0, 0, "from an img whose picture is not kept");
        bitmap = refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.");
    } else if (view.no_size && (asked->to_w == 0 || asked->to_h == 0))
        bitmap = refused(ctx, asked->as, "InvalidStateError", "The image element contains an SVG image without natural "
                                                   "dimensions, and no resize options are specified.");
    else {
        /* An SVG with a size, whole, is drawn at the size asked. One with
         * none takes the size asked as its own, and a rectangle is cut
         * from it at that size (DIVERGENCES.md: Chrome 159's is clear). */
        uint32_t w = view.surface.width, h = view.surface.height;
        uint64_t to_w = w, to_h = h;
        bool vector = view.vector, redrawn = view.no_size;
        DBitmapAsked rest = *asked;
        if (redrawn) {
            to_w = asked->to_w;
            to_h = asked->to_h;
        } else if (vector && (!asked->cut || (asked->x == 0 && asked->y == 0 && asked->w == w && asked->h == h))) {
            size_asked(asked, w, h, &to_w, &to_h);
            redrawn = to_w != w || to_h != h;
            rest.cut = false;
        }
        d_image_return(&loan, &view);
        if (redrawn && (to_w > BITMAP_PIXELS || to_h > BITMAP_PIXELS || to_w * to_h > BITMAP_PIXELS))
            status = OS64_DOM_IMAGE_REFUSED;
        else
            status = d_image_borrow(shown, node, true, redrawn ? (uint32_t)to_w : 0, redrawn ? (uint32_t)to_h : 0,
                                    &view, &loan);
        if (status == OS64_DOM_IMAGE_READY)
            bitmap = bitmap_from(dom, ctx, made, &(DBitmapSource){view.surface, false, view.origin_clean}, &rest);
        else {
            refusal_told(dom, to_w > UINT32_MAX ? UINT32_MAX : (uint32_t)to_w,
                         to_h > UINT32_MAX ? UINT32_MAX : (uint32_t)to_h,
                         vector ? "an SVG too large to draw" : "from an img whose picture is not kept");
            bitmap = refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.");
        }
    }
    d_image_return(&loan, &view);
    return bitmap;
}

/* The picture the video shows at this call, whatever it shows later. */
static JSValue from_video(os64_dom_t *dom, JSContext *ctx, JSContext *made, const os64_html_node_t *node,
                          const DBitmapAsked *asked)
{
    os64_dom_t *shown = d_owner(dom, node);
    d_owner_t live = d_owner_live(shown, ctx);
    if (live.is != D_OWNER_LIVE) return live.is == D_OWNER_INERT ? unusable(ctx, asked) : JS_EXCEPTION;
    os64_dom_image_view_t view;
    DImageLoan loan;
    os64_dom_image_status_t status = d_image_borrow(shown, node, true, 0, 0, &view, &loan);
    JSValue bitmap = status == OS64_DOM_IMAGE_READY
        ? bitmap_from(dom, ctx, made, &(DBitmapSource){view.surface, false, view.origin_clean}, asked)
        : status == OS64_DOM_IMAGE_REFUSED
        ? refused(ctx, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.")
        : unusable(ctx, asked);
    d_image_return(&loan, &view);
    return bitmap;
}

static JSValue from_canvas(os64_dom_t *dom, JSContext *ctx, JSContext *made, const os64_html_node_t *node,
                           const DBitmapAsked *asked)
{
    DValue *entry = d_find(dom, node);
    canvas_bitmap_t held;
    if (entry == NULL || d_canvas_prepare(entry) != CANVAS_OK ||
        canvas_bitmap(d_more_peek(entry)->canvas, &held) != CANVAS_OK)
        return unusable(ctx, asked);
    DBitmapSource source = {{(void *)held.pixels, held.width, held.height, held.stride, held.capacity,
                             DRAW2D_ARGB8_PREMULTIPLIED}, false, canvas_origin_clean(d_more_peek(entry)->canvas)};
    return bitmap_from(dom, ctx, made, &source, asked);
}

static JSValue from_data(os64_dom_t *dom, JSContext *ctx, JSContext *made, JSValueConst value,
                         const DBitmapAsked *asked)
{
    canvas_rgba8_t held;
    if (d_image_data_view(dom, ctx, value, &held) < 0) {
        if (!d_exception_catchable(ctx)) return JS_EXCEPTION;
        JS_FreeValue(ctx, JS_GetException(ctx));
        return refused(ctx, asked->as, "InvalidStateError", "The source data has been detached.");
    }
    DBitmapSource source = {{(void *)held.bytes, held.width, held.height, held.stride, held.capacity,
                             DRAW2D_ARGB8_STRAIGHT}, true, true};
    return bitmap_from(dom, ctx, made, &source, asked);
}

static JSValue from_bitmap(os64_dom_t *dom, JSContext *ctx, JSContext *made, JSValueConst value,
                           const DBitmapAsked *asked)
{
    DBitmapSource source = {.rgba = false};
    if (!d_image_bitmap_view(value, &source.surface, &source.origin_clean) || source.surface.pixels == NULL)
        return unusable(ctx, asked);
    return bitmap_from(dom, ctx, made, &source, asked);
}

/* ── A Blob's, by the host's decoder ───────────────────────────────── */

void os64_dom_set_bitmap_decode(os64_dom_t *dom, const os64_dom_bitmap_decode_t *provider)
{
    if (dom != NULL && dom->bitmap_jobs == NULL)
        dom->bitmap_decode = provider != NULL && provider->submit != NULL && provider->poll != NULL &&
                             provider->release != NULL ? provider : NULL;
}

static void job_drop(os64_dom_t *dom, DBitmapJob *job)
{
    if (job->handle != NULL) dom->bitmap_decode->release(job->handle);
    d_kept_unref(job->bytes);
    JS_FreeValueRT(dom->engine, job->resolve);
    JS_FreeValueRT(dom->engine, job->reject);
    d_free(dom, job);
}

/* The oldest few handed to the decoder, which copies the bytes. One it will
 * not take waits for another of ours to come back, and with none out has no
 * picture. */
static void jobs_submit(os64_dom_t *dom)
{
    unsigned at = 0, out = 0, most = d_is_worker(dom) ? 1 : JOBS_OUT;
    for (DBitmapJob *job = dom->bitmap_jobs; job != NULL && at < most; job = job->next, at++) {
        if (job->handle != NULL) out++;
        if (job->handle != NULL || job->status != 0) continue;
        size_t length = d_kept_length(job->bytes);
        if (dom->bitmap_decode != NULL && length != 0)
            job->handle = dom->bitmap_decode->submit(&dom->bitmap_decode_owner, d_kept_bytes(job->bytes), length);
        if (job->handle == NULL) {
            if (dom->bitmap_decode != NULL && length != 0 && out != 0) return;
            job->status = -1;
        } else out++;
        d_kept_unref(job->bytes);
        job->bytes = NULL;
    }
}

bool d_bitmap_jobs_poll(const os64_dom_t *dom)
{
    DBitmapJob *job = dom->bitmap_jobs;
    if (job != NULL && job->status == 0 && job->handle != NULL)
        job->status = dom->bitmap_decode->poll(job->handle, &job->pixels);
    return job != NULL && job->status != 0;
}

bool d_bitmap_jobs_fire(os64_dom_t *dom, os64_js_outcome_t *outcome)
{
    DBitmapJob *job = dom->bitmap_jobs;
    if (!d_bitmap_jobs_poll(dom)) return false;
    const char *name = "[createImageBitmap]";
    if (os64_js_realm_task_begin(dom->realm, OS64_JS_ABI_ID, name, outcome) != OS64_JS_OK) return false;
    dom->bitmap_jobs = job->next;
    os64_js_outcome_t access;
    JSContext *ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx != NULL) {
        JSValue answer = JS_EXCEPTION;
        if (job->status > 0) answer = bitmap_new(dom, ctx, &(DBitmapSource){job->pixels, false, true}, &job->asked);
        else d_error(ctx, "InvalidStateError", "The source image could not be decoded.");
        bool made = !JS_IsException(answer);
        /* A runtime that must stop keeps its exception, and nothing settles. */
        if (made || d_exception_catchable(ctx)) {
            if (!made) answer = JS_GetException(ctx);
            os64_js_outcome_t call;
            os64_js_realm_call(dom->realm, OS64_JS_ABI_ID, made ? job->resolve : job->reject, JS_UNDEFINED, 1,
                               (JSValueConst *)&answer, NULL, &call);
            d_outcome_fold(outcome, &call);
            JS_FreeValue(ctx, answer);
        }
    } else d_outcome_fold(outcome, &access);
    job_drop(dom, job);
    jobs_submit(dom);
    d_task_finish(dom, outcome);
    d_task_close(dom, name, outcome);
    return true;
}

void d_bitmap_jobs_close(os64_dom_t *dom)
{
    while (dom->bitmap_jobs != NULL) {
        DBitmapJob *job = dom->bitmap_jobs;
        dom->bitmap_jobs = job->next;
        job_drop(dom, job);
    }
}

/* A worker has no media queue for its host to turn, so each Blob asked puts
 * one of these among its messages, and it settles the oldest one owed. */
static void job_message(os64_dom_t *dom, void *native, os64_js_outcome_t *outcome)
{
    (void)native;
    d_bitmap_jobs_fire(dom, outcome);
}

/* A Blob's bytes are held as the page's bytes are, a reference, so that the
 * Blob's own end changes nothing. */
static JSValue from_blob(os64_dom_t *dom, JSContext *made, JSValueConst value, const DBitmapAsked *asked)
{
    const uint8_t *bytes;
    size_t length;
    const char *type;
    d_blob_get(value, &bytes, &length, &type);
    DKept *kept = d_blob_kept(value);
    /* A Blob's own bytes may be part of a longer body's. */
    if (kept != NULL && d_kept_bytes(kept) == bytes && d_kept_length(kept) == length) d_kept_ref(kept);
    else if ((kept = d_kept_new_whole(dom, length)) != NULL) d_kept_append(kept, bytes, length);
    DBitmapJob *job = kept != NULL ? d_alloc(dom, sizeof(*job)) : NULL;
    if (job == NULL) {
        d_kept_unref(kept);
        refusal_told(dom, 0, 0, "over the page's memory for a Blob's bytes");
        return refused(made, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.");
    }
    *job = (DBitmapJob){.bytes = kept, .asked = *asked, .resolve = JS_UNDEFINED, .reject = JS_UNDEFINED};
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(made, resolving);
    if (JS_IsException(promise)) {
        job_drop(dom, job);
        return promise;
    }
    job->resolve = resolving[0];
    job->reject = resolving[1];
    if (d_is_worker(dom) && !d_message_native(dom, "createImageBitmap", job_message, NULL, NULL)) {
        job_drop(dom, job);
        JS_FreeValue(made, promise);
        return refused(made, asked->as, "InvalidStateError", "The ImageBitmap could not be allocated.");
    }
    DBitmapJob **tail = &dom->bitmap_jobs;
    while (*tail != NULL) tail = &(*tail)->next;
    *tail = job;
    jobs_submit(dom);
    return promise;
}

/* ── createImageBitmap ─────────────────────────────────────────────── */

/* The call as WebIDL and then the steps judge it: how many arguments, what
 * the source is, the numbers, the options, a rectangle or a size of none.
 * -1 with the exception pending. */
static int asked_read(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv, DBitmapAsked *asked,
                      DBitmapKind *kind, const os64_html_node_t **node)
{
    if (argc < 1) {
        d_asked_too_few(ctx, asked->as, 1, argc);
        return -1;
    }
    if (argc == 3 || argc == 4) {
        d_asked_refused(ctx, asked->as, "Overload resolution failed.");
        return -1;
    }
    *kind = kind_of(dom, ctx, argv[0], node);
    if (*kind == S_NONE) {
        if (!JS_HasException(ctx))
            d_asked_refused(ctx, asked->as,
                            "The provided value is not of type '(Blob or HTMLCanvasElement or HTMLImageElement or "
                            "HTMLVideoElement or ImageBitmap or ImageData or OffscreenCanvas or SVGImageElement or "
                            "VideoFrame)'.");
        return -1;
    }
    bool zero = false;
    if (argc > 4 && rectangle_asked(ctx, argv + 1, asked) < 0) return -1;
    JSValueConst options = argc > 5 ? argv[5] : argc == 2 ? argv[1] : JS_UNDEFINED;
    if (options_read(ctx, options, asked, &zero) < 0) return -1;
    if (asked->cut && (asked->w == 0 || asked->h == 0))
        refused(ctx, asked->as, "RangeError", asked->w == 0 ? "The crop rect width is 0." : "The crop rect height is 0.");
    else if (zero) refused(ctx, asked->as, "InvalidStateError", "The options's resizeWidth or resizeHeight is 0.");
    else return 0;
    return -1;
}

static JSValue fulfil_job(JSContext *ctx, int argc, JSValueConst *argv)
{
    (void)argc;
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 1, &argv[1]);
}

/* A promise of `made` for a bitmap already made, which it is given in a
 * microtask of its own: a page's own microtask asked after the call may
 * run before the bitmap is heard of, where a refusal is there at once
 * (Chrome 159's order). */
static JSValue promised(JSContext *made, JSValue bitmap)
{
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(made, resolving);
    if (!JS_IsException(promise)) {
        JSValueConst job[2] = {resolving[0], bitmap};
        if (JS_EnqueueJobOwned(made, NULL, NULL, fulfil_job, 2, job) < 0) {
            JS_FreeValue(made, promise);
            promise = JS_EXCEPTION;
        }
        JS_FreeValue(made, resolving[0]);
        JS_FreeValue(made, resolving[1]);
    }
    JS_FreeValue(made, bitmap);
    return promise;
}

static JSValue create(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    DBitmapAsked asked = {.as = dom != NULL && d_is_worker(dom) ? &kWorker : &kWindow};
    DBitmapKind kind = S_NONE;
    const os64_html_node_t *node = NULL;
    if (dom == NULL || asked_read(dom, ctx, argc, argv, &asked, &kind, &node) < 0)
        return d_promise_settled(ctx, JS_EXCEPTION);
    /* What is refused is the function's window's; the bitmap and its
     * promise are the window's it was called on. */
    JSContext *made = d_receiver_realm(dom, ctx);
    if (!d_activity_eligible(dom)) {
        if (kind == S_BLOB) return JS_UNDEFINED;
        JSValue resolving[2];
        JSValue promise = JS_NewPromiseCapability(made, resolving);
        if (JS_IsException(promise)) return promise;
        JS_FreeValue(ctx, resolving[0]);
        JS_FreeValue(ctx, resolving[1]);
        return promise;
    }
    JSValue bitmap;
    switch (kind) {
    case S_BLOB:
        bitmap = from_blob(dom, made, argv[0], &asked);
        return JS_IsException(bitmap) ? d_promise_settled(ctx, bitmap) : bitmap;
    case S_IMAGE: bitmap = from_image(dom, ctx, made, node, &asked); break;
    case S_VIDEO: bitmap = from_video(dom, ctx, made, node, &asked); break;
    case S_CANVAS: bitmap = from_canvas(dom, ctx, made, node, &asked); break;
    case S_DATA: bitmap = from_data(dom, ctx, made, argv[0], &asked); break;
    case S_BITMAP: bitmap = from_bitmap(dom, ctx, made, argv[0], &asked); break;
    default:
        refusal_told(dom, 0, 0, "from an SVG image element");
        bitmap = unusable(ctx, &asked);
    }
    return JS_IsException(bitmap) ? d_promise_settled(ctx, bitmap) : promised(made, bitmap);
}

int d_image_bitmap_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef definition = {.class_name = "ImageBitmap", .finalizer = bitmap_finalize};
    JSClassID id = os64_js_class_id(&bitmap_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype) || !d_retain(dom, ctx, prototype)) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, prototype));
    if (d_accessor(dom, ctx, prototype, "width", member, B_WIDTH, false) < 0 ||
        d_accessor(dom, ctx, prototype, "height", member, B_HEIGHT, false) < 0 ||
        d_method(dom, ctx, prototype, "close", member, 0, B_CLOSE) < 0)
        return -1;
    JSValue constructor = d_interface_new(ctx, "ImageBitmap", 0, construct, prototype, JS_UNDEFINED);
    if (JS_IsException(constructor)) return -1;
    if (JS_DefinePropertyValueStr(ctx, global, "ImageBitmap", constructor, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        return -1;
    return d_method(dom, ctx, global, "createImageBitmap", create, 1, 0);
}
