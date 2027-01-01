#include "internal.h"
#include "dom/canvas.h"
#include "garb/garb.h"
#include "garb/values.h"
#include "os64/fmt.h"
#include <math.h>
#include <stddef.h>

/* Native pixels have a separate page ledger: the small DOM-record quota is
 * not a bitmap quota. The aligned header preserves geometry's allocator ABI. */
#define CANVAS_PAGE_BYTES ((size_t)128 * 1024 * 1024)
typedef union { max_align_t alignment; size_t bytes; } CanvasAllocation;
static JSClassID canvas_slot, gradient_slot;
/* Booked to the canvas or geometry code that asked (os64/mem.h, the `_from`
 * doors): a surface or a path's points. */
os64_geometry_status_t __attribute__((noinline)) d_canvas_allocate(void *opaque, size_t size, void **out)
{
    const void *caller = __builtin_return_address(0);
    os64_dom_t *dom = opaque;
    *out = NULL;
    if (size > SIZE_MAX - sizeof(CanvasAllocation)) return OS64_GEOMETRY_LIMIT;
    size_t total = size + sizeof(CanvasAllocation);
    if (total > CANVAS_PAGE_BYTES - dom->canvas_bytes ||
        (dom->cluster && total > dom->cluster->limits.canvas_bytes - dom->cluster->canvas_bytes))
        return OS64_GEOMETRY_LIMIT;
    CanvasAllocation *p = os64_malloc_from(total, caller);
    if (!p) return OS64_GEOMETRY_NO_MEMORY;
    p->bytes = total;
    dom->canvas_bytes += total;
    if (dom->cluster) dom->cluster->canvas_bytes += total;
    *out = p + 1;
    return OS64_GEOMETRY_OK;
}
void d_canvas_release(void *opaque, void *pointer, size_t size)
{
    (void)size;
    if (!pointer) return;
    os64_dom_t *dom = opaque;
    CanvasAllocation *p = (CanvasAllocation *)pointer - 1;
    dom->canvas_bytes -= p->bytes;
    if (dom->cluster) dom->cluster->canvas_bytes -= p->bytes;
    os64_free(p);
}
static uint32_t dimension(const os64_html_node_t *node, const char *name, uint32_t fallback)
{
    const os64_html_attr_t *a = os64_html_attr(node, name);
    int64_t n = a ? d_non_negative(a->value) : -1;
    return n >= 0 && n <= INT32_MAX ? (uint32_t)n : fallback;
}
static canvas_status_t create(DValue *e)
{
    DValueMore *more = d_more(e->dom, NULL, e);
    if (more == NULL) return CANVAS_NO_MEMORY;
    canvas_options_t options = canvas_options_default((os64_geometry_memory_t){
        .context = e->dom, .alloc = d_canvas_allocate, .free = d_canvas_release});
    options.geometry = os64_freetype_geometry_v1();
    return canvas_create(&options, dimension(e->node, "width", 300),
                         dimension(e->node, "height", 150), &more->canvas);
}
void d_canvas_sync(DValue *e)
{
    /* Pending only on an entry with a canvas or a context, so with its
     * DValueMore made. */
    DValueMore *more = e->more;
    if (more == NULL || !more->canvas_reset_pending) return;
    more->canvas_reset_pending = false;
    canvas_status_t status = more->canvas ? canvas_reset(more->canvas,
        dimension(e->node, "width", 300), dimension(e->node, "height", 150)) : create(e);
    /* A failed DOM resize cannot keep displaying pixels at the old size.
     * Drop the bitmap; the stable JS context is lost until a later resize
     * can allocate it. Reads of a lost context produce transparent pixels. */
    if (status != CANVAS_OK) {
        canvas_destroy(more->canvas);
        more->canvas = NULL;
    }
}
canvas_status_t d_canvas_prepare(DValue *e)
{
    d_canvas_sync(e);
    return d_more_peek(e)->canvas ? CANVAS_OK : d_more_peek(e)->canvas_object ? CANVAS_NO_MEMORY : create(e);
}
static size_t *canvases_away(os64_dom_t *dom)
{
    return dom->cluster ? &dom->cluster->canvases_away : &dom->canvases_away;
}
/* The canvases a visit took off for being out of the window's tree, in the
 * subtree at `root` (its shadow trees too) an insertion just put in: each
 * touched, to tell what it kept while it was away. */
static void canvases_back(os64_dom_t *dom, const os64_html_node_t *root)
{
    for (const os64_html_node_t *n = root; n != NULL;) {
        if (n->kind == OS64_HTML_ELEMENT && d_node_kind(n) == D_PROTO_CANVAS) {
            DValue *e = d_find(dom, n);
            if (e != NULL && e->more != NULL && e->more->canvas_away) d_canvas_touch(e);
        }
        if (n->shadow_root != NULL) canvases_back(dom, n->shadow_root);
        if (n->first_child != NULL) { n = n->first_child; continue; }
        while (n != root && n->next == NULL) n = n->parent;
        if (n == root) break;
        n = n->next;
    }
}
static void changed(os64_dom_t *dom, const os64_html_change_t *c)
{
    d_image_changed(dom,c);
    if (c->kind == OS64_HTML_CHANGE_CHILDREN && *canvases_away(dom) != 0 && d_in_window_tree(dom, c->target)) {
        const os64_html_node_t *n = c->added;
        for (size_t i = 0; i < c->nadded && n != NULL; i++, n = n->next) canvases_back(dom, n);
    }
    if (c->kind != OS64_HTML_CHANGE_ATTR || c->attr_ns ||
        (os64_strcmp(c->attr_local, "width") && os64_strcmp(c->attr_local, "height"))) return;
    DValue *e = d_find(dom, c->target);
    if (e && e->more && (e->more->canvas_object || e->more->canvas)) {
        e->more->canvas_reset_pending = true;
        d_canvas_touch(e);
    }
}
JSValue d_canvas_method(JSContext *ctx, JSValueConst self, JSValue *data, d_canvas_body body, int argc,
                        JSValueConst *argv, int magic)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    DValue *e = JS_GetOpaque(self, dom->canvas_class);
    if (!e || !d_same_cluster(e->dom, dom)) return JS_ThrowTypeError(ctx, "Expected a CanvasRenderingContext2D");
    JSValue result = body(ctx, dom, e, argc, argv, magic);
    d_canvas_touch(e);
    return result;
}
void d_canvas_touch(DValue *e)
{
    DValueMore *more = e->more;
    if (more == NULL || more->canvas_object == NULL) return;
    if (e->dom->cluster) e->dom->cluster->canvas_touches++;
    else e->dom->canvas_touches++;
    if (more->canvas_away) {
        more->canvas_away = false;
        --*canvases_away(e->dom);
    }
    if (more->canvas_listed) return;
    /* get_context made room for every context on this list. */
    os64_dom_t *storage = e->dom;
    storage->canvases[storage->ncanvases++] = e;
    more->canvas_listed = true;
}
void d_canvas_free(DValue *e)
{
    d_path2d_free(e);
    DValueMore *more = e->more;
    if (more == NULL) return;
    if (more->canvas) canvas_destroy(more->canvas);
    more->canvas = NULL;
    canvas_gradient_release(more->canvas_gradient);
    more->canvas_gradient = NULL;
}
JSValue d_canvas_result(JSContext *ctx, canvas_status_t status)
{
    if (status == CANVAS_OK) return JS_UNDEFINED;
    return d_error(ctx, status == CANVAS_LIMIT || status == CANVAS_NO_MEMORY ?
        "QuotaExceededError" : status == CANVAS_UNSUPPORTED ? "NotSupportedError" : "InvalidStateError", "Canvas operation refused");
}
/* CanvasRenderingContext2DSettings, read in WebIDL's order. The
 * unsupported creation profiles are refused (0), so callers do not mistake
 * a transparent sRGB bitmap for an opaque or wide-gamut one; a value no
 * member's type takes throws. willReadFrequently is the enum Chrome 159
 * converts it to (CanvasWillReadFrequently: "true", "false", "undefined"),
 * so `true` is "true" and "yes" a TypeError (kit missing_probe/m2a2):
 * *read_frequently says whether it was "true", the one member
 * getContextAttributes gives back as asked. */
static int settings(JSContext *ctx, JSValueConst object, bool *read_frequently)
{
    *read_frequently = false;
    if (JS_IsUndefined(object) || JS_IsNull(object)) return 1;
    if (!JS_IsObject(object)) return 1;
    const char *names[] = {"alpha", "colorSpace", "colorType", "desynchronized", "willReadFrequently"};
    bool supported = true;
    for (unsigned i = 0; i < 5; ++i) {
        JSValue v = d_dictionary_get(ctx, object, names[i]);
        if (JS_IsException(v)) return -1;
        if (!JS_IsUndefined(v)) {
            if (i == 1 || i == 2 || i == 4) {
                size_t n; const char *s = JS_ToCStringLen(ctx, &n, v);
                if (!s) { JS_FreeValue(ctx, v); return -1; }
                const char *yes = i == 1 ? "srgb" : i == 2 ? "unorm8" : "true";
                const char *no = i == 1 ? "display-p3" : i == 2 ? "float16" : "false";
                bool primary = n == os64_strlen(yes) && !os64_memcmp(s, yes, n);
                bool secondary = n == os64_strlen(no) && !os64_memcmp(s, no, n);
                bool unset = i == 4 && n == 9 && !os64_memcmp(s, "undefined", 9);
                JS_FreeCString(ctx, s);
                if (!primary && !secondary && !unset) {
                    JS_FreeValue(ctx, v); JS_ThrowTypeError(ctx, "Invalid Canvas %s", names[i]); return -1;
                }
                if (i == 4) *read_frequently = primary;
                else supported &= primary;
            } else if (i == 0) supported &= JS_ToBool(ctx, v) != 0;
        }
        JS_FreeValue(ctx, v);
    }
    return supported;
}
static JSValue get_context(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                            int magic, JSValue *data)
{
    (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (!node || d_node_kind(node) != D_PROTO_CANVAS)
        return JS_ThrowTypeError(ctx, "Expected an HTMLCanvasElement");
    if (!argc) return JS_ThrowTypeError(ctx, "getContext requires a context type");
    size_t n; const char *s = JS_ToCStringLen(ctx, &n, argv[0]);
    if (!s) return JS_EXCEPTION;
    bool two = n == 2 && !os64_memcmp(s, "2d", 2);
    bool gpu = n == 6 && !os64_memcmp(s, "webgpu", 6);
    JS_FreeCString(ctx, s);
    DValue *e = d_find(dom, node);
    if (gpu) return d_gpu_canvas_context(dom, ctx, e, argc > 1 ? argv[1] : JS_UNDEFINED);
    /* A canvas keeps the kind of context it first had. */
    if (!two || d_more_peek(e)->canvas_gpu) return JS_NULL;
    if (d_more_peek(e)->canvas_object) return JS_DupValue(ctx, d_more_peek(e)->canvas_object->value);
    bool read_frequently;
    int supported = settings(ctx, argc > 1 ? argv[1] : JS_UNDEFINED, &read_frequently);
    if (supported < 0) return JS_EXCEPTION;
    /* A dictionary getter may itself have created the context, or one of
     * the other kind. */
    if (d_more_peek(e)->canvas_gpu) return JS_NULL;
    if (d_more_peek(e)->canvas_object) return JS_DupValue(ctx, d_more_peek(e)->canvas_object->value);
    /* Room on `canvases` for this context too, so no touch can fail. */
    os64_dom_t *storage = e->dom;
    if (supported && !d_turn_list_room(storage, &storage->canvases, storage->ncanvases, &storage->canvases_cap,
                                       storage->contexts + 1))
        return d_error(ctx, "QuotaExceededError", "Canvas context quota exceeded");
    if (!supported || d_canvas_prepare(e) != CANVAS_OK) return JS_NULL;
    JSValue object = JS_NewObjectClass(ctx, dom->canvas_class);
    if (JS_IsException(object)) { d_canvas_free(e); return object; }
    DValue *held = d_retain(dom, ctx, object);
    if (!held) { d_canvas_free(e); return JS_EXCEPTION; }
    d_view_keep(e, held);
    /* d_canvas_prepare's success made the DValueMore. */
    e->more->canvas_object = held;
    e->more->canvas_read_frequently = read_frequently;
    storage->contexts++;
    JS_SetOpaque(object, e);
    d_canvas_touch(e);
    return JS_DupValue(ctx, object);
}
/* `text` defined as `object`'s `name`, -1 with an exception pending when
 * the string could not be made: made and checked first, as
 * JS_DefinePropertyValueStr would keep an exception as the value. */
static int define_text(JSContext *ctx, JSValueConst object, const char *name, const char *text)
{
    JSValue value = JS_NewString(ctx, text);
    if (JS_IsException(value)) return -1;
    return JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E);
}

/* getContextAttributes(): what the context really is, a new dictionary
 * at each call, its members in WebIDL's order. A context is made only for
 * the profile libcanvas keeps (settings), a transparent 8-bit sRGB store
 * that presents nothing early, so all but willReadFrequently are that
 * store's, and willReadFrequently is what getContext was asked. */
static JSValue context_attributes(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                  JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    DValue *e = JS_GetOpaque(self, dom->canvas_class);
    if (!e || !d_same_cluster(e->dom, dom)) return JS_ThrowTypeError(ctx, "Expected a CanvasRenderingContext2D");
    JSValue object = JS_NewObject(ctx), tone = JS_NewObject(ctx);
    if (JS_IsException(object) || JS_IsException(tone) ||
        define_text(ctx, tone, "mode", "standard") < 0 ||
        JS_DefinePropertyValueStr(ctx, object, "alpha", JS_TRUE, JS_PROP_C_W_E) < 0 ||
        define_text(ctx, object, "colorSpace", "srgb") < 0 || define_text(ctx, object, "colorType", "unorm8") < 0 ||
        JS_DefinePropertyValueStr(ctx, object, "desynchronized", JS_FALSE, JS_PROP_C_W_E) < 0 ||
        JS_DefinePropertyValueStr(ctx, object, "toneMapping", JS_DupValue(ctx, tone), JS_PROP_C_W_E) < 0 ||
        JS_DefinePropertyValueStr(ctx, object, "willReadFrequently",
                                  JS_NewBool(ctx, d_more_peek(e)->canvas_read_frequently), JS_PROP_C_W_E) < 0) {
        JS_FreeValue(ctx, tone);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, tone);
    return object;
}
static int integer(JSContext *ctx, JSValueConst v, int64_t *out)
{
    double d;
    if (JS_ToFloat64(ctx, &d, v) < 0) return -1;
    d = trunc(d);
    if (!isfinite(d) || d < INT32_MIN || d > INT32_MAX) {
        JS_ThrowTypeError(ctx, "Canvas pixel coordinate is outside the long range"); return -1;
    }
    *out = (int64_t)d;
    return 0;
}
static uint8_t byte(double v) { return (uint8_t)(v <= 0 ? 0 : v >= 255 ? 255 : floor(v + .5)); }
/* Repeated palette assignments can avoid setting up a CSS parser. Keep
 * short literals by value, including the unrounded alpha used by getters.
 * Entries belong to the binding and hold no engine or drawing state. */
enum { COLOR_SLOTS = 32, COLOR_BYTES = 64 };
typedef struct {
    double alpha;
    uint32_t argb;
    uint8_t length;
    char text[COLOR_BYTES];
} DCanvasColor;
struct DCanvasColors {
    DCanvasColor entries[COLOR_SLOTS];
    unsigned next;
};

static int color(os64_dom_t *dom, JSContext *ctx, JSValueConst value,
                 uint32_t *out, bool *current, double *alpha)
{
    /* Conversion may run script, even for a familiar color. */
    size_t n; const char *s = JS_ToCStringLen(ctx, &n, value);
    if (!s) return -1;
    bool cacheable = n && n <= COLOR_BYTES;
    struct DCanvasColors *colors = dom->canvas_colors;
    if (cacheable && colors) {
        for (unsigned i = 0; i < COLOR_SLOTS; ++i) {
            const DCanvasColor *entry = &colors->entries[i];
            if (!entry->length) break;
            if (entry->length != n || os64_memcmp(entry->text, s, n)) continue;
            *current = false;
            *alpha = entry->alpha;
            *out = entry->argb;
            JS_FreeCString(ctx, s);
            return 1;
        }
    }
    garb_parsed_t parsed = {0}; garb_color_t c;
    garb_status_t status = n <= 65536 ? garb_parse_values_limited(s, n, 2u * 1024 * 1024, &parsed) : GARB_TOO_BIG;
    bool valid = status == GARB_OK && !parsed.incomplete && garb_read_color(parsed.values, parsed.nvalues, &c);
    *current = valid && c.current;
    if (valid) *alpha = c.current ? 1 : c.a;
    if (valid) *out = c.current ? 0xff000000 : ((uint32_t)byte(c.a * 255) << 24) |
        ((uint32_t)byte(c.r) << 16) | ((uint32_t)byte(c.g) << 8) | byte(c.b);
    bool refused = status == GARB_NO_MEMORY || status == GARB_TOO_BIG || parsed.incomplete;
    garb_free(&parsed);
    /* currentColor must consult the element at assignment time. A missed
     * cache allocation leaves the successful parse usable. */
    if (valid && !c.current && cacheable) {
        if (!colors) dom->canvas_colors = colors = d_alloc(dom, sizeof(*colors));
        if (colors) {
            DCanvasColor *entry = &colors->entries[colors->next];
            colors->next = (colors->next + 1) % COLOR_SLOTS;
            entry->alpha = *alpha;
            entry->argb = *out;
            entry->length = (uint8_t)n;
            os64_memcpy(entry->text, s, n);
        }
    }
    JS_FreeCString(ctx, s);
    if (refused) { d_error(ctx, "QuotaExceededError", "Canvas color parse refused"); return -1; }
    return valid;
}
static JSValue gradient_method(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic,JSValue *data)
{
    os64_dom_t *dom=d_callback(ctx,data,OS64_JS_ABI_ID);
    if(!dom)return JS_EXCEPTION;
    if(magic==3) {
        DValue *g=JS_GetOpaque(self,dom->gradient_class);
        if(!g||!d_same_cluster(g->dom, dom))return JS_ThrowTypeError(ctx,"Expected a CanvasGradient");
        if(argc<2)return JS_ThrowTypeError(ctx,"addColorStop requires offset and color");
        double offset;if(JS_ToFloat64(ctx,&offset,argv[0])<0)return JS_EXCEPTION;
        if(!isfinite(offset))return JS_ThrowTypeError(ctx,"Gradient offset must be finite");
        /* WebIDL converts both arguments before the range check. */
        size_t n;const char *string=JS_ToCStringLen(ctx,&n,argv[1]);if(!string)return JS_EXCEPTION;
        JSValue value=JS_NewStringLen(ctx,string,n);JS_FreeCString(ctx,string);
        if(JS_IsException(value))return value;
        if(offset<0||offset>1){JS_FreeValue(ctx,value);return d_error(ctx,"IndexSizeError","Gradient offset is outside [0,1]");}
        uint32_t argb;bool current;double alpha;int valid=color(g->dom,ctx,value,&argb,&current,&alpha);JS_FreeValue(ctx,value);
        if(valid<0)return JS_EXCEPTION;
        if(!valid)return d_error(ctx,"SyntaxError","Invalid gradient color");
        return d_canvas_result(ctx,canvas_gradient_add_stop(d_more_peek(g)->canvas_gradient,offset,argb));
    }
    DValue *e=JS_GetOpaque(self,dom->canvas_class);
    if(!e||!d_same_cluster(e->dom, dom))return JS_ThrowTypeError(ctx,"Expected a CanvasRenderingContext2D");
    d_canvas_touch(e);
    dom = e->dom;
    unsigned count=magic==0?4:magic==1?6:3;
    if(argc<(int)count)return JS_ThrowTypeError(ctx,"Gradient requires coordinates");
    double v[6];for(unsigned i=0;i<count;++i) {
        if(JS_ToFloat64(ctx,&v[i],argv[i])<0)return JS_EXCEPTION;
        if(!isfinite(v[i]))return JS_ThrowTypeError(ctx,"Gradient coordinates must be finite");
    }
    if(magic==1&&(v[2]<0||v[5]<0))return d_error(ctx,"IndexSizeError","Gradient radius is negative");
    canvas_gradient_t *gradient=NULL;
    canvas_status_t status=canvas_gradient_create((os64_geometry_memory_t){dom,d_canvas_allocate,d_canvas_release},magic,v,&gradient);
    if(status!=CANVAS_OK)return d_canvas_result(ctx,status);
    JSValue object=JS_NewObjectClass(ctx,dom->gradient_class);
    if(JS_IsException(object)){canvas_gradient_release(gradient);return object;}
    DValue *held=d_retain(dom,ctx,object);
    if(!held){canvas_gradient_release(gradient);return JS_EXCEPTION;}
    DValueMore *more=d_more(dom,ctx,held);
    if(!more){d_unretain(dom,ctx,held);canvas_gradient_release(gradient);return JS_EXCEPTION;}
    held->dom=dom;more->canvas_gradient=gradient;JS_SetOpaque(object,held);
    return JS_DupValue(ctx,object);
}
static int gradients_install(os64_dom_t *dom,JSContext *ctx,JSValueConst global,JSValueConst context)
{
    dom->gradient_class=os64_js_class_id(&gradient_slot);
    const JSClassDef definition={.class_name="CanvasGradient"};
    if (!JS_IsRegisteredClass(dom->engine, dom->gradient_class) && JS_NewClass(dom->engine, dom->gradient_class, &definition) < 0)return -1;
    JSValue proto=JS_NewObject(ctx);if(!d_retain(dom,ctx,proto))return -1;
    JS_SetClassProto(ctx,dom->gradient_class,JS_DupValue(ctx,proto));
    JSValue constructor=d_interface_new(ctx,"CanvasGradient",0,NULL,proto,JS_UNDEFINED);
    if(JS_IsException(constructor)||JS_DefinePropertyValueStr(ctx,global,"CanvasGradient",constructor,JS_PROP_WRITABLE|JS_PROP_CONFIGURABLE)<0)return -1;
    if(d_method(dom,ctx,proto,"addColorStop",gradient_method,2,3)<0)return -1;
    const char *names[]={"createLinearGradient","createRadialGradient","createConicGradient"};
    for(unsigned i=0;i<3;++i)if(d_method(dom,ctx,context,names[i],gradient_method,i==0?4:i==1?6:3,i)<0)return -1;
    return 0;
}
enum { C_CANVAS, C_FILL, C_ALPHA, C_SAVE, C_RESTORE, C_FILL_RECT, C_CLEAR_RECT,
       C_CREATE_IMAGE, C_GET_IMAGE, C_PUT_IMAGE, C_LOST, C_RESET, C_STROKE, C_SHADOW_COLOR, C_SHADOW_BLUR, C_SHADOW_X, C_SHADOW_Y };
static JSValue member_on(JSContext *ctx, os64_dom_t *dom, DValue *e, int argc, JSValueConst *argv, int magic)
{
    bool set = magic & D_SET;
    magic &= ~D_SET;
    if (magic == C_CANVAS) return JS_DupValue(ctx, e->value);
    if (magic == C_FILL || magic == C_STROKE || magic == C_SHADOW_COLOR || magic == C_ALPHA) {
        uint32_t fill = 0; double alpha = 1;
        if (set) {
            if (magic == C_FILL || magic == C_STROKE || magic == C_SHADOW_COLOR) {
                DValue *gradient=argc?JS_GetOpaque(argv[0],dom->gradient_class):NULL;
                if(magic!=C_SHADOW_COLOR&&gradient&&d_same_cluster(gradient->dom, dom)) {
                    d_canvas_sync(e);
                    return d_more_peek(e)->canvas?d_canvas_result(ctx,canvas_set_gradient(d_more_peek(e)->canvas,d_more_peek(gradient)->canvas_gradient,magic==C_STROKE)):JS_UNDEFINED;
                }
                bool current = false;
                int ok = color(dom, ctx, argc ? argv[0] : JS_UNDEFINED, &fill, &current, &alpha);
                if (ok > 0 && current) {
                    JSValue resolved = d_computed_color(dom, ctx, e->node);
                    if (JS_IsException(resolved)) return JS_EXCEPTION;
                    ok = color(dom, ctx, resolved, &fill, &current, &alpha);
                    JS_FreeValue(ctx, resolved);
                }
                if (ok < 0) return JS_EXCEPTION;
                if (!ok) return JS_UNDEFINED;
            } else if (JS_ToFloat64(ctx, &alpha, argc ? argv[0] : JS_UNDEFINED) < 0) return JS_EXCEPTION;
        }
        d_canvas_sync(e);
        if (set) return d_more_peek(e)->canvas ? d_canvas_result(ctx, magic == C_FILL ? canvas_set_fill_rgb_alpha(d_more_peek(e)->canvas, fill, alpha) :
                    magic == C_STROKE ? canvas_set_stroke(d_more_peek(e)->canvas, fill, alpha) :
                    magic == C_SHADOW_COLOR ? canvas_set_shadow_color(d_more_peek(e)->canvas, fill, alpha) :
                                                         canvas_set_alpha(d_more_peek(e)->canvas, alpha)) : JS_UNDEFINED;
        canvas_state_t state = {.fill_argb=0xff000000,.global_alpha=1,.fill_alpha=1, .stroke_argb=0xff000000,.stroke_alpha=1};
        if (d_more_peek(e)->canvas) canvas_state(d_more_peek(e)->canvas, &state);
        if (magic == C_ALPHA) return JS_NewFloat64(ctx, state.global_alpha);
        canvas_gradient_t *gradient=magic==C_SHADOW_COLOR?NULL:magic==C_STROKE?state.stroke_gradient:state.fill_gradient;
        if (gradient) {
            size_t members = dom->cluster ? dom->cluster->count : 1;
            for (size_t i = 0; i < members; ++i) {
                os64_dom_t *owner = dom->cluster ? dom->cluster->members[i] : dom;
                for (DValue *held = owner->values; held; held = held->next)
                    if (d_more_peek(held)->canvas_gradient == gradient) return JS_DupValue(ctx, held->value);
            }
        }
        char text[80]; uint32_t p = magic == C_SHADOW_COLOR ? state.shadow_argb : magic == C_STROKE ? state.stroke_argb : state.fill_argb;
        double paint_alpha = magic == C_SHADOW_COLOR ? state.shadow_alpha : magic == C_STROKE ? state.stroke_alpha : state.fill_alpha;
        if (paint_alpha == 1) os64_snprintf(text, sizeof(text), "#%06x", p & 0xffffff);
        else {
            garb_val_t value = {.kind = GARB_V_COLOR, .color = {
                (p >> 16) & 255, (p >> 8) & 255, p & 255, paint_alpha, false}};
            garb_val_dump(&value, text, sizeof(text));
        }
        return JS_NewString(ctx, text);
    }
    if(magic>=C_SHADOW_BLUR && magic<=C_SHADOW_Y) {
        double value=0;
        if(set && JS_ToFloat64(ctx,&value,argc?argv[0]:JS_UNDEFINED)<0)return JS_EXCEPTION;
        d_canvas_sync(e);
        if(set)return d_more_peek(e)->canvas?d_canvas_result(ctx,canvas_set_shadow_value(d_more_peek(e)->canvas,magic-C_SHADOW_BLUR,value)):JS_UNDEFINED;
        canvas_state_t state={0};if(d_more_peek(e)->canvas)canvas_state(d_more_peek(e)->canvas,&state);
        return JS_NewFloat64(ctx,magic==C_SHADOW_BLUR?state.shadow_blur:magic==C_SHADOW_X?state.shadow_x:state.shadow_y);
    }
    if (magic == C_FILL_RECT || magic == C_CLEAR_RECT) {
        if (argc < 4) return JS_ThrowTypeError(ctx, "Canvas rectangle requires four coordinates");
        double v[4];
        for (unsigned i = 0; i < 4; ++i) if (JS_ToFloat64(ctx, &v[i], argv[i]) < 0) return JS_EXCEPTION;
        d_canvas_sync(e);
        if (!d_more_peek(e)->canvas) return JS_UNDEFINED;
        return d_canvas_result(ctx, magic == C_FILL_RECT ? canvas_fill_rect(d_more_peek(e)->canvas, v[0], v[1], v[2], v[3]) :
                                                   canvas_clear_rect(d_more_peek(e)->canvas, v[0], v[1], v[2], v[3]));
    }
    if (magic == C_CREATE_IMAGE || magic == C_GET_IMAGE) {
        int64_t x = 0, y = 0, w = 0, h = 0;
        JSValue array; uint32_t iw, ih;
        if (magic == C_CREATE_IMAGE && argc == 1 && d_image_data_parts(argv[0], &array, &iw, &ih))
            return d_image_data_new(ctx, iw, ih);
        unsigned start = magic == C_GET_IMAGE ? 2 : 0;
        if (argc < (int)start + 2) return JS_ThrowTypeError(ctx, "Canvas pixel read requires dimensions");
        if (start && (integer(ctx, argv[0], &x) < 0 || integer(ctx, argv[1], &y) < 0)) return JS_EXCEPTION;
        if (integer(ctx, argv[start], &w) < 0 || integer(ctx, argv[start+1], &h) < 0) return JS_EXCEPTION;
        if (d_image_data_settings(ctx, argc > (int)start + 2 ? argv[start+2] : JS_UNDEFINED) < 0) return JS_EXCEPTION;
        if (w < 0) { x += w; w = -w; } if (h < 0) { y += h; h = -h; }
        if ((uint64_t)w * h > 8u * 1024 * 1024)
            return d_error(ctx, "QuotaExceededError", "Canvas pixel read exceeds its work budget");
        if(magic==C_GET_IMAGE) {
            d_canvas_sync(e);
            if(w && h && d_more_peek(e)->canvas && !canvas_origin_clean(d_more_peek(e)->canvas))
                return d_error(ctx,"SecurityError","Canvas contains an image from another origin");
        }
        JSValue image = d_image_data_new(ctx, (uint32_t)w, (uint32_t)h);
        if (JS_IsException(image)) return image;
        if (magic == C_GET_IMAGE) {
            d_canvas_sync(e);
            canvas_rgba8_t view;
            if (d_image_data_view(dom, ctx, image, &view) < 0) { JS_FreeValue(ctx, image); return JS_EXCEPTION; }
            if (d_more_peek(e)->canvas) {
                canvas_status_t status = canvas_read_pixels(d_more_peek(e)->canvas, x, y, &view);
                if (status != CANVAS_OK) { JS_FreeValue(ctx, image); return d_canvas_result(ctx, status); }
            }
        }
        return image;
    }
    if (magic == C_PUT_IMAGE) {
        if (argc < 3 || (argc > 3 && argc < 7))
            return JS_ThrowTypeError(ctx, "putImageData requires three or seven arguments");
        JSValue array; uint32_t w, h;
        if (!d_image_data_parts(argv[0], &array, &w, &h)) return JS_ThrowTypeError(ctx, "Expected an ImageData");
        int64_t v[6] = {0, 0, 0, 0, w, h};
        unsigned count = argc >= 7 ? 6 : 2;
        for (unsigned i = 0; i < count; ++i) if (integer(ctx, argv[i+1], &v[i]) < 0) return JS_EXCEPTION;
        if (v[4] < 0) { v[2] += v[4]; v[4] = -v[4]; }
        if (v[5] < 0) { v[3] += v[5]; v[5] = -v[5]; }
        int64_t x0 = v[2] > 0 ? v[2] : 0, y0 = v[3] > 0 ? v[3] : 0;
        int64_t x1 = v[2] + v[4] < w ? v[2] + v[4] : w;
        int64_t y1 = v[3] + v[5] < h ? v[3] + v[5] : h;
        d_canvas_sync(e);
        canvas_rgba8_t view;
        if (d_image_data_view(dom, ctx, argv[0], &view) < 0) return JS_EXCEPTION;
        if (!d_more_peek(e)->canvas || x1 <= x0 || y1 <= y0) return JS_UNDEFINED;
        draw2d_damage_t dirty = {(uint32_t)x0, (uint32_t)y0, (uint32_t)x1, (uint32_t)y1};
        return d_canvas_result(ctx, canvas_put_pixels(d_more_peek(e)->canvas, &view, v[0], v[1], &dirty));
    }
    /* A context's element has its DValueMore. */
    if (magic == C_RESET) e->more->canvas_reset_pending = true;
    d_canvas_sync(e);
    if (magic == C_LOST) return JS_NewBool(ctx, !d_more_peek(e)->canvas);
    if (!d_more_peek(e)->canvas || magic == C_RESET) return JS_UNDEFINED;
    return d_canvas_result(ctx, magic == C_SAVE ? canvas_save(d_more_peek(e)->canvas) : canvas_restore(d_more_peek(e)->canvas));
}
static JSValue member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    return d_canvas_method(ctx, self, data, member_on, argc, argv, magic);
}
/* The context's opaque is its canvas's record, which keeps it; its own
 * record (more->canvas_object) holds the canvas's wrapper (VIEWS). */
static void context_finalize(JSRuntime *rt, JSValue value)
{
    const DValue *e = JS_GetOpaque(value, os64_js_class_id(&canvas_slot));
    if (e != NULL) d_view_release(rt, e->more->canvas_object);
    JS_SetOpaque(value, NULL);
}

static void context_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const DValue *e = JS_GetOpaque(value, os64_js_class_id(&canvas_slot));
    if (e != NULL) d_view_mark(rt, e->more->canvas_object, mark);
}

int d_canvas_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    dom->canvas_class = os64_js_class_id(&canvas_slot);
    const JSClassDef definition = {.class_name = "CanvasRenderingContext2D", .finalizer = context_finalize,
                                   .gc_mark = context_mark};
    if (!JS_IsRegisteredClass(dom->engine, dom->canvas_class) && JS_NewClass(dom->engine, dom->canvas_class, &definition) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    if (!d_retain(dom, ctx, prototype)) return -1;
    JS_SetClassProto(ctx, dom->canvas_class, JS_DupValue(ctx, prototype));
    JSValue constructor = d_interface_new(ctx, "CanvasRenderingContext2D", 0, NULL, prototype, JS_UNDEFINED);
    if (JS_IsException(constructor) || JS_DefinePropertyValueStr(ctx, global, "CanvasRenderingContext2D",
        constructor, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) return -1;
    const char *accessors[] = {"canvas", "fillStyle", "globalAlpha"};
    for (unsigned i = 0; i < 3; ++i)
        if (d_accessor(dom, ctx, prototype, accessors[i], member, i, i != 0) < 0) return -1;
    const char *shadows[]={"shadowColor","shadowBlur","shadowOffsetX","shadowOffsetY"};
    for(unsigned i=0;i<4;i++)if(d_accessor(dom,ctx,prototype,shadows[i],member,C_SHADOW_COLOR+i,true)<0)return -1;
    if (d_accessor(dom, ctx, prototype, "strokeStyle", member, C_STROKE, true) < 0 ||
        d_canvas_paths_install(dom, ctx, prototype) < 0 ||
        d_canvas_images_install(dom,ctx,prototype) < 0 ||
        gradients_install(dom,ctx,global,prototype) < 0 ||
        d_path2d_install(dom,ctx,global) < 0 ||
        d_canvas_text_install(dom,ctx,global,prototype) < 0) return -1;
    const struct { const char *name; int magic, length; } methods[] = {
        {"save", C_SAVE, 0}, {"restore", C_RESTORE, 0}, {"fillRect", C_FILL_RECT, 4},
        {"clearRect", C_CLEAR_RECT, 4}, {"createImageData", C_CREATE_IMAGE, 1},
        {"getImageData", C_GET_IMAGE, 4}, {"putImageData", C_PUT_IMAGE, 3},
        {"isContextLost", C_LOST, 0}, {"reset", C_RESET, 0}};
    for (unsigned i = 0; i < sizeof(methods)/sizeof(*methods); ++i)
        if (d_method(dom, ctx, prototype, methods[i].name, member, methods[i].length, methods[i].magic) < 0)
            return -1;
    if (d_method(dom, ctx, prototype, "getContextAttributes", context_attributes, 0, 0) < 0 ||
        d_method(dom, ctx, dom->prototypes[D_PROTO_CANVAS]->value, "getContext", get_context, 1, 0) < 0)
        return -1;
    d_mutation_register(dom, &dom->canvas_mutations, changed);
    return 0;
}

bool os64_dom_canvas_bitmap(os64_dom_t *dom, const os64_html_node_t *node, canvas_bitmap_t *out)
{
    if (!dom || dom->closed || !out) return false;
    DValue *e = d_find(dom, node);
    if (!e || !d_more_peek(e)->canvas_object) return false;
    d_canvas_sync(e);
    return d_more_peek(e)->canvas && canvas_bitmap(d_more_peek(e)->canvas, out) == CANVAS_OK;
}
/* One listed canvas's damage or reset, visited: false when delivery ended
 * under the visit. *tell: whether it still has either to tell, and so stays
 * listed. A canvas is judged by the binding of the document holding it
 * (d_owner), whichever member visits. One out of that document's window
 * tree, or in a document no member holds, tells nothing and leaves the
 * list (*away), its damage kept for when an insertion brings it back. */
static bool canvas_damage_visit(os64_dom_t *dom,DValue *e,os64_dom_canvas_damage_fn visit,void *opaque,bool *tell,
                                bool *away)
{
    *tell=true;
    *away=false;
    const os64_dom_t *owner=d_owner(dom,e->node);
    if(owner==NULL || !d_in_window_tree(owner,e->node)){*tell=false;*away=true;return true;}
    if(d_more_peek(e)->canvas_reset_pending){
        visit(opaque,e->node,0,0,NULL);
        return d_delivery_active(dom);
    }
    draw2d_damage_t damage;canvas_bitmap_t bitmap;
    if(d_more_peek(e)->canvas && canvas_damage(d_more_peek(e)->canvas,&damage)==CANVAS_OK &&
       damage.x0<damage.x1 && damage.y0<damage.y1 && canvas_bitmap(d_more_peek(e)->canvas,&bitmap)==CANVAS_OK) {
        visit(opaque,e->node,bitmap.width,bitmap.height,&damage);
        return d_delivery_active(dom);
    }
    *tell=false;
    return true;
}
/* Every member's listed canvases, whichever member is asked: a host visits
 * a cluster once, and tells a canvas's document from its node. Each visit
 * marks its own canvas and runs no script, so the order is free; one with
 * nothing to tell, or out of the tree, leaves the list, and a context
 * method, a new size or its return to the tree puts it back
 * (d_canvas_touch). */
void os64_dom_canvas_visit_damage(os64_dom_t *dom,os64_dom_canvas_damage_fn visit,void *opaque)
{
    if(!visit || !d_provider_enter(dom))return;
    uint64_t visited=0;
    bool going=true;
    size_t count = dom->cluster ? dom->cluster->count : 1;
    for (size_t i = 0; i < count && going; ++i) {
        os64_dom_t *storage = dom->cluster ? dom->cluster->members[i] : dom;
        size_t kept = 0, k = 0;
        for (; k < storage->ncanvases && going; k++, visited++) {
            DValue *e = storage->canvases[k];
            bool tell, away;
            going = canvas_damage_visit(dom, e, visit, opaque, &tell, &away);
            if (tell) {
                storage->canvases[kept++] = e;
                continue;
            }
            e->more->canvas_listed = false;
            if (away) {
                e->more->canvas_away = true;
                ++*canvases_away(e->dom);
            }
        }
        // Those a stopped visit never reached stay as they were.
        for (; k < storage->ncanvases; k++) storage->canvases[kept++] = storage->canvases[k];
        storage->ncanvases = kept;
    }
    dom->checks_visited+=visited;
    d_provider_leave(dom);
}
uint64_t os64_dom_canvas_touches(const os64_dom_t *dom)
{
    if (dom == NULL) return 0;
    return dom->cluster ? dom->cluster->canvas_touches : dom->canvas_touches;
}
void os64_dom_canvas_painted(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (!dom || dom->closed) return;
    DValue *e = d_find(dom, node);
    if (e && d_more_peek(e)->canvas) canvas_ack_damage(d_more_peek(e)->canvas);
}
