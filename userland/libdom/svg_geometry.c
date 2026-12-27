#include "internal.h"
#include <math.h>
#include <svg/svg.h>

bool d_svg_geometry_node(const os64_html_node_t *n)
{
    if(!n || n->kind!=OS64_HTML_ELEMENT || n->ns!=OS64_HTML_NS_SVG)return false;
    const char *names[]={"path","rect","circle","ellipse","line","polyline","polygon"};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)if(os64_streq(n->name,names[i]))return true;
    return false;
}
/* The SVG tag names with an interface of their own, exact in case, in
 * strcmp order, and the interface each is made as (a row of name_only.c's
 * table). Every other name in the SVG namespace is SVGElement's, as in a
 * browser: `clippath` from createElementNS is, and the HTML parser's
 * `<clippath>` is `clipPath` by the time it is a node (libhtml adjusts
 * SVG's tag names). A wrapper is made for each node a page reaches, so the
 * table is bisected, a handful of compares and nothing allocated. */
static const struct { const char *tag, *interface; } kTags[] = {
    {"a", "SVGAElement"},
    {"animate", "SVGAnimateElement"},
    {"animateMotion", "SVGAnimateMotionElement"},
    {"animateTransform", "SVGAnimateTransformElement"},
    {"circle", "SVGCircleElement"},
    {"clipPath", "SVGClipPathElement"},
    {"defs", "SVGDefsElement"},
    {"desc", "SVGDescElement"},
    {"ellipse", "SVGEllipseElement"},
    {"feBlend", "SVGFEBlendElement"},
    {"feColorMatrix", "SVGFEColorMatrixElement"},
    {"feComponentTransfer", "SVGFEComponentTransferElement"},
    {"feComposite", "SVGFECompositeElement"},
    {"feConvolveMatrix", "SVGFEConvolveMatrixElement"},
    {"feDiffuseLighting", "SVGFEDiffuseLightingElement"},
    {"feDisplacementMap", "SVGFEDisplacementMapElement"},
    {"feDistantLight", "SVGFEDistantLightElement"},
    {"feDropShadow", "SVGFEDropShadowElement"},
    {"feFlood", "SVGFEFloodElement"},
    {"feFuncA", "SVGFEFuncAElement"},
    {"feFuncB", "SVGFEFuncBElement"},
    {"feFuncG", "SVGFEFuncGElement"},
    {"feFuncR", "SVGFEFuncRElement"},
    {"feGaussianBlur", "SVGFEGaussianBlurElement"},
    {"feImage", "SVGFEImageElement"},
    {"feMerge", "SVGFEMergeElement"},
    {"feMergeNode", "SVGFEMergeNodeElement"},
    {"feMorphology", "SVGFEMorphologyElement"},
    {"feOffset", "SVGFEOffsetElement"},
    {"fePointLight", "SVGFEPointLightElement"},
    {"feSpecularLighting", "SVGFESpecularLightingElement"},
    {"feSpotLight", "SVGFESpotLightElement"},
    {"feTile", "SVGFETileElement"},
    {"feTurbulence", "SVGFETurbulenceElement"},
    {"filter", "SVGFilterElement"},
    {"foreignObject", "SVGForeignObjectElement"},
    {"g", "SVGGElement"},
    {"image", "SVGImageElement"},
    {"line", "SVGLineElement"},
    {"linearGradient", "SVGLinearGradientElement"},
    {"marker", "SVGMarkerElement"},
    {"mask", "SVGMaskElement"},
    {"metadata", "SVGMetadataElement"},
    {"mpath", "SVGMPathElement"},
    {"path", "SVGPathElement"},
    {"pattern", "SVGPatternElement"},
    {"polygon", "SVGPolygonElement"},
    {"polyline", "SVGPolylineElement"},
    {"radialGradient", "SVGRadialGradientElement"},
    {"rect", "SVGRectElement"},
    {"script", "SVGScriptElement"},
    {"set", "SVGSetElement"},
    {"stop", "SVGStopElement"},
    {"style", "SVGStyleElement"},
    {"svg", "SVGSVGElement"},
    {"switch", "SVGSwitchElement"},
    {"symbol", "SVGSymbolElement"},
    {"text", "SVGTextElement"},
    {"textPath", "SVGTextPathElement"},
    {"title", "SVGTitleElement"},
    {"tspan", "SVGTSpanElement"},
    {"use", "SVGUseElement"},
    {"view", "SVGViewElement"},
};
_Static_assert(sizeof(kTags) / sizeof(kTags[0]) == D_SVG_TAGS, "D_SVG_TAGS is the tag table's length");

/* Each tag's row, looked up once a binding. A table out of order, or a tag
 * naming no row, fails the binding's creation, so neither can be missed. */
int d_svg_prototypes(os64_dom_t *dom, JSContext *ctx)
{
    for (unsigned i = 0; i < D_SVG_TAGS; i++) {
        int row = d_name_only_row(kTags[i].interface);
        if ((i > 0 && os64_strcmp(kTags[i - 1].tag, kTags[i].tag) >= 0) || row < 0) {
            JS_ThrowInternalError(ctx, "SVG tag %s: out of order, or no interface %s", kTags[i].tag,
                                  kTags[i].interface);
            return -1;
        }
        dom->svg_tag_rows[i] = (uint8_t)row;
    }
    return 0;
}

/* The name-only row an SVG element is made as, -1 for SVGElement's. */
static int tag_row(const os64_dom_t *dom, const os64_html_node_t *n)
{
    if (n == NULL || n->kind != OS64_HTML_ELEMENT || n->ns != OS64_HTML_NS_SVG) return -1;
    unsigned low = 0, high = D_SVG_TAGS;
    while (low < high) {
        unsigned mid = low + (high - low) / 2;
        int order = os64_strcmp(n->name, kTags[mid].tag);
        if (order == 0) return dom->svg_tag_rows[mid];
        if (order < 0) high = mid;
        else low = mid + 1;
    }
    return -1;
}

JSValueConst d_svg_prototype(os64_dom_t *dom, const os64_html_node_t *n)
{
    int row = tag_row(dom, n);
    if (row >= 0 && dom->name_only[row] != NULL) return dom->name_only[row]->value;
    return dom->prototypes[d_node_kind(n)]->value;
}
void os64_dom_set_svg_hit(os64_dom_t *dom,os64_dom_svg_hit_provider_t provider,void *opaque)
{
    if(!dom||dom->closed||dom->departure_finishing||dom->departure_finished)return;
    dom->svg_hit=provider;dom->svg_hit_opaque=opaque;
}
static uint64_t add_sat(uint64_t a,uint64_t b) {return b>UINT64_MAX-a?UINT64_MAX:a+b;}
static bool cancelled(void *opaque)
{
    os64_dom_t *dom=opaque;os64_js_outcome_t out;
    return os64_js_check_budget(dom->runtime,OS64_JS_ABI_ID,&out)!=OS64_JS_OK;
}
static JSValue contains(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic,JSValue *data)
{
    (void)magic;
    os64_dom_t *dom=d_callback(ctx,data,OS64_JS_ABI_ID);if(!dom)return JS_EXCEPTION;
    const os64_html_node_t *n=d_node(dom,ctx,self);if(!n)return JS_EXCEPTION;
    if(!d_svg_geometry_node(n))return JS_ThrowTypeError(ctx,"Expected SVG geometry");
    double p[4];if(d_point_dictionary(ctx,argc?argv[0]:JS_UNDEFINED,p)<0)return JS_EXCEPTION;
    if(!isfinite(p[0])||!isfinite(p[1]))return JS_FALSE;
    dom=d_owner(dom,n);
    // A window gone draws nothing, so no point is inside (measured's rule).
    if(!dom||d_window_gone(dom))return JS_FALSE;
    if(!dom->svg_hit)return d_error(ctx,"InvalidStateError","No SVG geometry provider");
    if(cancelled(dom))return d_error(ctx,"InvalidStateError","SVG query requires a live script budget");
    /* A retired window has no layout, so no point is inside. */
    d_owner_t owner=d_owner_borrow(dom,ctx);
    if(owner.is!=D_OWNER_LIVE)return owner.is==D_OWNER_INERT?JS_FALSE:JS_EXCEPTION;
    os64_geometry_memory_t memory={dom,d_canvas_allocate,d_canvas_release};
    os64_dom_geometry_stats_t cost={0};bool inside=false;
    os64_geometry_status_t result=dom->svg_hit(dom->svg_hit_opaque,n,p[0],p[1],
        &memory,cancelled,dom,&inside,&cost);
    d_provider_leave(dom);
    dom->geometry_stats.layouts=add_sat(dom->geometry_stats.layouts,cost.layouts);
    dom->geometry_stats.elapsed_us=add_sat(dom->geometry_stats.elapsed_us,cost.elapsed_us);
    if(cancelled(dom))return d_error(ctx,"InvalidStateError","SVG query requires a live script budget");
    if((owner=d_owner_live(dom,ctx)).is!=D_OWNER_LIVE)return owner.is==D_OWNER_INERT?JS_FALSE:JS_EXCEPTION;
    if(result!=OS64_GEOMETRY_OK)return d_error(ctx,
        result==OS64_GEOMETRY_LIMIT||result==OS64_GEOMETRY_NO_MEMORY?"QuotaExceededError":"InvalidStateError",
        "SVG fill query refused");
    return JS_NewBool(ctx,inside);
}
void os64_dom_set_svg_measure(os64_dom_t *dom, os64_dom_svg_measure_provider_t provider, void *opaque)
{
    if (!dom || dom->closed || dom->departure_finishing || dom->departure_finished) return;
    dom->svg_measure = provider;
    dom->svg_measure_opaque = opaque;
}

/* SVGRECT (SVG 2 § 4.6.8, Geometry Interfaces' DOMRect by another name):
 * four WebIDL floats, kept as floats, so a number written is read back as
 * the nearest a float holds, as a browser's reads it. An object is made by
 * getBBox, getExtentOfChar and createSVGRect in the realm of the function
 * called (a frame's element, called through its own prototype, answers its
 * frame's SVGRect). Its constructor stays the row's Illegal one. */
static JSClassID svg_rect_slot;
typedef float SvgFloat; // SVGRect's and SVGPoint's storage
typedef struct { SvgFloat v[4]; } SvgRect;
static const char *const kRectNames[] = {"x", "y", "width", "height"};

static void svg_rect_finalizer(JSRuntime *rt, JSValue value)
{
    js_free_rt(rt, JS_GetOpaque(value, os64_js_class_id(&svg_rect_slot)));
}

/* A new object of `slot`'s class holding `n` floats (SvgRect's four,
 * SvgPoint's two). */
static JSValue svg_floats_new(JSContext *ctx, JSClassID *slot, const double *v, int n)
{
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(slot));
    if (JS_IsException(object)) return object;
    SvgFloat *f = js_malloc(ctx, (size_t)n * sizeof(*f));
    if (f == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    for (int i = 0; i < n; i++) f[i] = (SvgFloat)v[i];
    JS_SetOpaque(object, f);
    return object;
}

static JSValue svg_rect_new(JSContext *ctx, const double v[4])
{
    return svg_floats_new(ctx, &svg_rect_slot, v, 4);
}

/* WebIDL's float: a number whose nearest float would be infinite (from
 * halfway past the largest float) is as non-finite as an infinity. */
static bool svg_float_finite(double v)
{
    return !(!isfinite(v) || fabs(v) >= 0x1.ffffffp+127);
}

/* A float member's get or set: `f[which]`, of `interface`'s `name`. */
static JSValue svg_float_member(JSContext *ctx, SvgFloat *f, int which, bool set, int argc, JSValueConst *argv,
                                const char *interface, const char *name)
{
    if (!set) return JS_NewFloat64(ctx, (double)f[which]);
    double v;
    if (JS_ToFloat64(ctx, &v, argc > 0 ? argv[0] : JS_UNDEFINED) < 0) return JS_EXCEPTION;
    if (!svg_float_finite(v))
        return JS_ThrowTypeError(ctx, "Failed to set the '%s' property on '%s': The provided float value is non-finite.",
                                 name, interface);
    f[which] = (SvgFloat)v;
    return JS_UNDEFINED;
}

/* An operation's arguments, checked as WebIDL orders it: too few is a
 * TypeError naming the count, before any is converted. */
static bool svg_arity(JSContext *ctx, int argc, int need, const char *operation, const char *interface)
{
    if (argc >= need) return true;
    JS_ThrowTypeError(ctx, "Failed to execute '%s' on '%s': %d argument%s required, but only %d present.", operation,
                      interface, need, need == 1 ? "" : "s", argc);
    return false;
}

/* `n` WebIDL float arguments into out[], in order, each rounded to a float
 * (translate(0.1, 0).e reads 0.10000000149011612, chrome_slice3.txt
 * prec.translate); the first one non-finite throws. */
static bool svg_float_arguments(JSContext *ctx, JSValueConst *argv, int n, double *out, const char *operation,
                                const char *interface)
{
    for (int i = 0; i < n; i++) {
        double v;
        if (JS_ToFloat64(ctx, &v, argv[i]) < 0) return false;
        if (!svg_float_finite(v)) {
            JS_ThrowTypeError(ctx, "Failed to execute '%s' on '%s': The provided float value is non-finite.", operation,
                              interface);
            return false;
        }
        out[i] = (double)(float)v;
    }
    return true;
}

/* SVGMATRIX AND SVGTRANSFORM (SVG 2 § 4.6.11 and § 8.6, as Chrome 159 has
 * them: chrome_slice3.txt's kind.*, m.*, tf.* and prec.* rows). An
 * SVGMatrix is six doubles, a to f, and no DOMMatrix: its members write
 * doubles (1e300 is kept), its operations take floats, and each answers a
 * new matrix, this times the operation's. An SVGTransform is a kind, an
 * angle and six doubles, set only by its six setters.
 *
 * A transform's `matrix` is a TEAR-OFF: the same object at every read, with
 * no doubles of its own. It reads and writes its transform's, so a setter
 * shows through it, and a write through it makes the transform a plain
 * matrix (type MATRIX, angle 0). The tear-off holds its transform and the
 * transform holds its tear-off; each class marks the other, so the engine's
 * cycle collector frees the pair, and the tear-off's view cannot outlive the
 * doubles it points at. Nothing here reaches a document, so a retired
 * window changes nothing for them. */
enum { SVG_TRANSFORM_UNKNOWN, SVG_TRANSFORM_MATRIX, SVG_TRANSFORM_TRANSLATE, SVG_TRANSFORM_SCALE,
       SVG_TRANSFORM_ROTATE, SVG_TRANSFORM_SKEWX, SVG_TRANSFORM_SKEWY };
static JSClassID svg_matrix_slot, svg_transform_slot;
static const char *const kMatrixNames[] = {"a", "b", "c", "d", "e", "f"};

typedef struct {
    double m[6];
    uint16_t type;
    float angle;
    JSValue tear_off; // the matrix's object once read, else undefined
} SvgTransform;

typedef struct {
    double own[6];
    SvgTransform *view; // a tear-off's transform, whose doubles it reads
    JSValue holder;     // the transform's object a tear-off holds, else undefined
} SvgMatrix;

static double *svg_matrix_values(SvgMatrix *x)
{
    return x->view ? x->view->m : x->own;
}

/* out = l × r, the affine product in a to f order (out may be l or r). */
static void svg_affine_multiply(const double l[6], const double r[6], double out[6])
{
    const double p[6] = {
        l[0] * r[0] + l[2] * r[1],        l[1] * r[0] + l[3] * r[1],
        l[0] * r[2] + l[2] * r[3],        l[1] * r[2] + l[3] * r[3],
        l[0] * r[4] + l[2] * r[5] + l[4], l[1] * r[4] + l[3] * r[5] + l[5],
    };
    memcpy(out, p, sizeof(p));
}

/* `m` rotated by `radians`: m × [cos sin -sin cos 0 0]. */
static void svg_affine_rotate(const double m[6], double radians, double out[6])
{
    const double c = cos(radians), s = sin(radians);
    const double r[6] = {c, s, -s, c, 0, 0};
    svg_affine_multiply(m, r, out);
}

static double svg_radians(double degrees)
{
    return degrees * 3.14159265358979323846 / 180.0;
}

static void svg_matrix_finalizer(JSRuntime *rt, JSValue value)
{
    SvgMatrix *x = JS_GetOpaque(value, os64_js_class_id(&svg_matrix_slot));
    if (x == NULL) return;
    JS_FreeValueRT(rt, x->holder);
    js_free_rt(rt, x);
}

static void svg_matrix_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    SvgMatrix *x = JS_GetOpaque(value, os64_js_class_id(&svg_matrix_slot));
    if (x != NULL) JS_MarkValue(rt, x->holder, mark);
}

static void svg_transform_finalizer(JSRuntime *rt, JSValue value)
{
    SvgTransform *t = JS_GetOpaque(value, os64_js_class_id(&svg_transform_slot));
    if (t == NULL) return;
    JS_FreeValueRT(rt, t->tear_off);
    js_free_rt(rt, t);
}

static void svg_transform_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    SvgTransform *t = JS_GetOpaque(value, os64_js_class_id(&svg_transform_slot));
    if (t != NULL) JS_MarkValue(rt, t->tear_off, mark);
}

/* A new detached SVGMatrix of `v`, in the realm of the function called. */
static JSValue svg_matrix_new(JSContext *ctx, const double v[6])
{
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(&svg_matrix_slot));
    if (JS_IsException(object)) return object;
    SvgMatrix *x = js_mallocz(ctx, sizeof(*x));
    if (x == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    memcpy(x->own, v, sizeof(x->own));
    x->holder = JS_UNDEFINED;
    JS_SetOpaque(object, x);
    return object;
}

/* The SVGMatrix that `value` is, or NULL: an operation taking an SVGMatrix
 * takes nothing else, neither a DOMMatrix nor a dictionary (m.multiply.dict,
 * m.multiply.dom, pt.dom, tf.setMatrix.dict). */
static SvgMatrix *svg_matrix_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&svg_matrix_slot));
}

/* argv[0] as the SVGMatrix `operation` of `interface` takes, after its
 * count: NULL and thrown when it is missing or another kind. */
static SvgMatrix *svg_matrix_argument(JSContext *ctx, int argc, JSValueConst *argv, const char *operation,
                                      const char *interface)
{
    if (!svg_arity(ctx, argc, 1, operation, interface)) return NULL;
    SvgMatrix *x = svg_matrix_of(argv[0]);
    if (x == NULL)
        JS_ThrowTypeError(ctx, "Failed to execute '%s' on '%s': parameter 1 is not of type 'SVGMatrix'.", operation,
                          interface);
    return x;
}

static JSValue svg_matrix_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgMatrix *x = svg_matrix_of(self);
    if (x == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    int which = magic & ~D_SET;
    double *m = svg_matrix_values(x);
    if (!(magic & D_SET)) return JS_NewFloat64(ctx, m[which]);
    double v;
    if (JS_ToFloat64(ctx, &v, argc > 0 ? argv[0] : JS_UNDEFINED) < 0) return JS_EXCEPTION;
    if (!isfinite(v))
        return JS_ThrowTypeError(ctx,
                                 "Failed to set the '%s' property on 'SVGMatrix': The provided double value is non-finite.",
                                 kMatrixNames[which]);
    m[which] = v;
    if (x->view != NULL) {
        x->view->type = SVG_TRANSFORM_MATRIX;
        x->view->angle = 0;
    }
    return JS_UNDEFINED;
}

/* SVGMatrix's operations, each answering a new matrix. */
enum { M_MULTIPLY, M_INVERSE, M_TRANSLATE, M_SCALE, M_SCALE_NON_UNIFORM, M_ROTATE, M_ROTATE_FROM_VECTOR, M_FLIP_X,
       M_FLIP_Y, M_SKEW_X, M_SKEW_Y };
static const struct {
    const char *name;
    int floats; // its float arguments; multiply's one is an SVGMatrix
} kMatrixOperations[] = {
    [M_MULTIPLY] = {"multiply", 0}, [M_INVERSE] = {"inverse", 0},
    [M_TRANSLATE] = {"translate", 2}, [M_SCALE] = {"scale", 1},
    [M_SCALE_NON_UNIFORM] = {"scaleNonUniform", 2}, [M_ROTATE] = {"rotate", 1},
    [M_ROTATE_FROM_VECTOR] = {"rotateFromVector", 2}, [M_FLIP_X] = {"flipX", 0},
    [M_FLIP_Y] = {"flipY", 0}, [M_SKEW_X] = {"skewX", 1},
    [M_SKEW_Y] = {"skewY", 1},
};

static JSValue svg_matrix_operation(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                    JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgMatrix *x = svg_matrix_of(self);
    if (x == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    const char *name = kMatrixOperations[magic].name;
    int floats = kMatrixOperations[magic].floats;
    double a[2] = {0, 0};
    if (!svg_arity(ctx, argc, floats, name, "SVGMatrix") ||
        !svg_float_arguments(ctx, argv, floats, a, name, "SVGMatrix"))
        return JS_EXCEPTION;
    const double *m = svg_matrix_values(x);
    double out[6];
    switch (magic) {
    case M_MULTIPLY: {
        SvgMatrix *other = svg_matrix_argument(ctx, argc, argv, name, "SVGMatrix");
        if (other == NULL) return JS_EXCEPTION;
        svg_affine_multiply(m, svg_matrix_values(other), out);
        break;
    }
    case M_INVERSE: {
        const double det = m[0] * m[3] - m[1] * m[2];
        if (!isfinite(det) || det == 0)
            return d_error(ctx, "InvalidStateError", "Failed to execute 'inverse' on 'SVGMatrix': The matrix is not invertible.");
        const double v[6] = {m[3] / det, -m[1] / det, -m[2] / det, m[0] / det,
                             (m[2] * m[5] - m[3] * m[4]) / det, (m[1] * m[4] - m[0] * m[5]) / det};
        memcpy(out, v, sizeof(out));
        break;
    }
    case M_ROTATE_FROM_VECTOR:
        if (a[0] == 0 || a[1] == 0)
            return d_error(ctx, "InvalidAccessError",
                           "Failed to execute 'rotateFromVector' on 'SVGMatrix': Arguments cannot be zero.");
        svg_affine_rotate(m, atan2(a[1], a[0]), out);
        break;
    case M_ROTATE: svg_affine_rotate(m, svg_radians(a[0]), out); break;
    default: {
        double r[6] = {1, 0, 0, 1, 0, 0};
        if (magic == M_TRANSLATE) r[4] = a[0], r[5] = a[1];
        else if (magic == M_SCALE) r[0] = r[3] = a[0];
        else if (magic == M_SCALE_NON_UNIFORM) r[0] = a[0], r[3] = a[1];
        else if (magic == M_FLIP_X) r[0] = -1;
        else if (magic == M_FLIP_Y) r[3] = -1;
        // A tangent is answered however steep: skewX(90) is 16331239353195370 (m.skewX90).
        else if (magic == M_SKEW_X) r[2] = tan(svg_radians(a[0]));
        else r[1] = tan(svg_radians(a[0]));
        svg_affine_multiply(m, r, out);
        break;
    }
    }
    return svg_matrix_new(ctx, out);
}

/* A new SVGTransform of type MATRIX, angle 0, holding `v`. */
static JSValue svg_transform_new(JSContext *ctx, const double v[6])
{
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(&svg_transform_slot));
    if (JS_IsException(object)) return object;
    SvgTransform *t = js_mallocz(ctx, sizeof(*t));
    if (t == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    memcpy(t->m, v, sizeof(t->m));
    t->type = SVG_TRANSFORM_MATRIX;
    t->tear_off = JS_UNDEFINED;
    JS_SetOpaque(object, t);
    return object;
}

/* SVGTransform's type, angle and matrix. The matrix is made at its first
 * read, in that read's realm, and is the same object at every read after. */
enum { T_TYPE, T_ANGLE, T_MATRIX };
static const char *const kTransformMembers[] = {"type", "angle", "matrix"};
static JSValue svg_transform_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                    JSValue *data)
{
    (void)argc; (void)argv;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgTransform *t = JS_GetOpaque(self, os64_js_class_id(&svg_transform_slot));
    if (t == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (magic == T_TYPE) return JS_NewInt32(ctx, t->type);
    if (magic == T_ANGLE) return JS_NewFloat64(ctx, (double)t->angle);
    if (JS_IsUndefined(t->tear_off)) {
        const double unused[6] = {0};
        JSValue view = svg_matrix_new(ctx, unused);
        if (JS_IsException(view)) return view;
        SvgMatrix *x = svg_matrix_of(view);
        x->view = t;
        x->holder = JS_DupValue(ctx, self);
        t->tear_off = view;
    }
    return JS_DupValue(ctx, t->tear_off);
}

/* SVGTransform's setters, each setting the kind, the angle and the doubles
 * together. Their arguments are floats (prec.tf); setRotate folds its
 * centre in, translate(cx, cy) rotate(angle) translate(-cx, -cy) (tf.rotate). */
enum { T_SET_MATRIX, T_SET_TRANSLATE, T_SET_SCALE, T_SET_ROTATE, T_SET_SKEW_X, T_SET_SKEW_Y };
static const struct {
    const char *name;
    int floats;
    uint16_t type;
} kTransformSetters[] = {
    [T_SET_MATRIX] = {"setMatrix", 0, SVG_TRANSFORM_MATRIX},
    [T_SET_TRANSLATE] = {"setTranslate", 2, SVG_TRANSFORM_TRANSLATE},
    [T_SET_SCALE] = {"setScale", 2, SVG_TRANSFORM_SCALE},
    [T_SET_ROTATE] = {"setRotate", 3, SVG_TRANSFORM_ROTATE},
    [T_SET_SKEW_X] = {"setSkewX", 1, SVG_TRANSFORM_SKEWX},
    [T_SET_SKEW_Y] = {"setSkewY", 1, SVG_TRANSFORM_SKEWY},
};
static JSValue svg_transform_set(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgTransform *t = JS_GetOpaque(self, os64_js_class_id(&svg_transform_slot));
    if (t == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    const char *name = kTransformSetters[magic].name;
    int floats = kTransformSetters[magic].floats;
    double a[3] = {0, 0, 0};
    if (!svg_arity(ctx, argc, floats, name, "SVGTransform") ||
        !svg_float_arguments(ctx, argv, floats, a, name, "SVGTransform"))
        return JS_EXCEPTION;
    double m[6] = {1, 0, 0, 1, 0, 0};
    float angle = 0;
    switch (magic) {
    case T_SET_MATRIX: {
        SvgMatrix *x = svg_matrix_argument(ctx, argc, argv, name, "SVGTransform");
        if (x == NULL) return JS_EXCEPTION;
        memcpy(m, svg_matrix_values(x), sizeof(m));
        break;
    }
    case T_SET_TRANSLATE: m[4] = a[0], m[5] = a[1]; break;
    case T_SET_SCALE: m[0] = a[0], m[3] = a[1]; break;
    case T_SET_ROTATE: {
        const double there[6] = {1, 0, 0, 1, a[1], a[2]}, back[6] = {1, 0, 0, 1, -a[1], -a[2]};
        svg_affine_rotate(there, svg_radians(a[0]), m);
        svg_affine_multiply(m, back, m);
        angle = (float)a[0];
        break;
    }
    case T_SET_SKEW_X: m[2] = tan(svg_radians(a[0])), angle = (float)a[0]; break;
    default: m[1] = tan(svg_radians(a[0])), angle = (float)a[0]; break;
    }
    memcpy(t->m, m, sizeof(t->m));
    t->type = kTransformSetters[magic].type;
    t->angle = angle;
    return JS_UNDEFINED;
}

static JSValue svg_rect_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgRect *r = JS_GetOpaque(self, os64_js_class_id(&svg_rect_slot));
    if (r == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    int which = magic & ~D_SET;
    return svg_float_member(ctx, r->v, which, magic & D_SET, argc, argv, "SVGRect", kRectNames[which]);
}

/* SVGPOINT (SVG 2's alias of Geometry Interfaces' DOMPoint, though not one
 * in Chrome, whose SVGPoint is no DOMPoint): two WebIDL floats, held as
 * SVGRect holds its four, made by the character-position members and
 * createSVGPoint in the realm of the function called, its constructor the
 * row's Illegal one. matrixTransform takes an SVGMatrix and nothing else, as
 * Chrome's does, and answers a new SVGPoint, its floats the nearest to the
 * product (chrome_slice3.txt pt.svgm, pt.transform.prec). */
static JSClassID svg_point_slot;
typedef struct { SvgFloat v[2]; } SvgPoint;
static const char *const kPointNames[] = {"x", "y"};

static void svg_point_finalizer(JSRuntime *rt, JSValue value)
{
    js_free_rt(rt, JS_GetOpaque(value, os64_js_class_id(&svg_point_slot)));
}

static JSValue svg_point_new(JSContext *ctx, const double v[2])
{
    return svg_floats_new(ctx, &svg_point_slot, v, 2);
}

static JSValue svg_point_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgPoint *p = JS_GetOpaque(self, os64_js_class_id(&svg_point_slot));
    if (p == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    int which = magic & ~D_SET;
    return svg_float_member(ctx, p->v, which, magic & D_SET, argc, argv, "SVGPoint", kPointNames[which]);
}

static JSValue svg_point_transform(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                   JSValue *data)
{
    (void)magic;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    SvgPoint *p = JS_GetOpaque(self, os64_js_class_id(&svg_point_slot));
    if (p == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    SvgMatrix *x = svg_matrix_argument(ctx, argc, argv, "matrixTransform", "SVGPoint");
    if (x == NULL) return JS_EXCEPTION;
    const double *m = svg_matrix_values(x), px = p->v[0], py = p->v[1];
    const double q[2] = {m[0] * px + m[2] * py + m[4], m[1] * px + m[3] * py + m[5]};
    return svg_point_new(ctx, q);
}

/* What a measuring member asks, and the arguments it takes for the asking:
 * `indices` unsigned longs (index, then count), or a point dictionary; a
 * point along an outline takes its distance, one float. */
typedef struct {
    const char *name, *brand;
    os64_dom_svg_ask_t ask;
    int indices;
    bool point;
} MeasureAsk;

/* `self`'s measure (an element whose interface inherits `how`'s brand) from
 * the measure provider of the document that owns it, through the owner's
 * door, into *out: JS_UNDEFINED, or the exception that refused it. The
 * receiver is checked first, then the arguments are converted, as WebIDL
 * orders an operation's steps. A retired window (INERT) draws nothing and
 * is answered zeros, no characters, no outline and identity, as the
 * provider answers an element that draws nothing, and so is one whose
 * window has gone (its frame removed, from the task that removed it on);
 * an owner the door refuses throws, and a live window with no provider is
 * the host's omission and throws. */
static JSValue measured(JSContext *ctx, JSValueConst self, JSValue *data, const MeasureAsk *how, int argc,
                        JSValueConst *argv, os64_dom_svg_answer_t *out)
{
    *out = (os64_dom_svg_answer_t){.none = true, .at = -1, .matrix = {1, 0, 0, 1, 0, 0}};
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *n = d_node(dom, ctx, self);
    if (!n) return JS_EXCEPTION;
    if (!d_name_only_inherits(tag_row(dom, n), how->brand))
        return JS_ThrowTypeError(ctx, "Illegal invocation");
    bool distance = how->ask == OS64_DOM_SVG_POINT_AT;
    if (!svg_arity(ctx, argc, distance ? 1 : how->indices, how->name, how->brand)) return JS_EXCEPTION;
    os64_dom_svg_query_t query = {.ask = how->ask};
    if (distance && !svg_float_arguments(ctx, argv, 1, &query.x, how->name, how->brand)) return JS_EXCEPTION;
    uint32_t *indices[] = {&query.index, &query.count};
    for (int i = 0; i < how->indices; i++)
        if (JS_ToUint32(ctx, indices[i], argv[i]) < 0) return JS_EXCEPTION;
    if (how->point) {
        double p[4];
        if (d_point_dictionary(ctx, argc ? argv[0] : JS_UNDEFINED, p) < 0) return JS_EXCEPTION;
        query.x = p[0];
        query.y = p[1];
        // No stroke covers a point that is nowhere.
        if (how->ask == OS64_DOM_SVG_STROKE && (!isfinite(p[0]) || !isfinite(p[1]))) return JS_UNDEFINED;
    }
    // The window deciding is the one whose document holds the element
    // (d_owner), whichever realm the receiver was made in.
    os64_dom_t *owner = d_owner(dom, n);
    // A window gone before the owner's door says retired (its frame removed
    // in this task) already draws nothing, and Chrome 159 answers it zeros.
    if (owner == NULL || d_window_gone(owner)) return JS_UNDEFINED;
    d_owner_t door;
    if (!owner->svg_measure) {
        // A departed window has no providers and still answers as retired.
        if ((door = d_owner_live(owner, ctx)).is != D_OWNER_LIVE)
            return door.is == D_OWNER_INERT ? JS_UNDEFINED : JS_EXCEPTION;
        return d_error(ctx, "InvalidStateError", "No SVG geometry provider");
    }
    if (cancelled(owner)) return d_error(ctx, "InvalidStateError", "SVG query requires a live script budget");
    if ((door = d_owner_borrow(owner, ctx)).is != D_OWNER_LIVE)
        return door.is == D_OWNER_INERT ? JS_UNDEFINED : JS_EXCEPTION;
    os64_geometry_memory_t memory = {owner, d_canvas_allocate, d_canvas_release};
    os64_dom_geometry_stats_t cost = {0};
    os64_dom_svg_answer_t answer = {.none = true, .at = -1, .matrix = {1, 0, 0, 1, 0, 0}};
    os64_geometry_status_t result =
        owner->svg_measure(owner->svg_measure_opaque, n, &query, &memory, cancelled, owner, &answer, &cost);
    d_provider_leave(owner);
    owner->geometry_stats.layouts = add_sat(owner->geometry_stats.layouts, cost.layouts);
    owner->geometry_stats.elapsed_us = add_sat(owner->geometry_stats.elapsed_us, cost.elapsed_us);
    if (cancelled(owner)) return d_error(ctx, "InvalidStateError", "SVG query requires a live script budget");
    // What the provider answered is a live window's; a retired one's is zeros.
    if ((door = d_owner_live(owner, ctx)).is != D_OWNER_LIVE)
        return door.is == D_OWNER_INERT ? JS_UNDEFINED : JS_EXCEPTION;
    if (result != OS64_GEOMETRY_OK)
        return d_error(ctx,
                       result == OS64_GEOMETRY_LIMIT || result == OS64_GEOMETRY_NO_MEMORY ? "QuotaExceededError"
                                                                                          : "InvalidStateError",
                       "SVG measure refused");
    *out = answer;
    return JS_UNDEFINED;
}

/* getBBox (SVG 2 § 5.4.1): an SVGGraphicsElement's box (measured). */
static JSValue bbox(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    (void)magic;
    static const MeasureAsk how = {"getBBox", "SVGGraphicsElement", OS64_DOM_SVG_BOX, 0, false};
    os64_dom_svg_answer_t answer;
    if (JS_IsException(measured(ctx, self, data, &how, argc, argv, &answer))) return JS_EXCEPTION;
    const double box[4] = {answer.x, answer.y, answer.width, answer.height};
    return svg_rect_new(ctx, box);
}

/* getCTM and getScreenCTM (SVG 2 § 5.4.1): an SVGGraphicsElement's matrix
 * (measured), a new SVGMatrix at each read, which writing to does not move
 * the element. */
static JSValue ctm(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    static const MeasureAsk asks[] = {{"getCTM", "SVGGraphicsElement", OS64_DOM_SVG_CTM, 0, false},
                                      {"getScreenCTM", "SVGGraphicsElement", OS64_DOM_SVG_SCREEN, 0, false}};
    os64_dom_svg_answer_t answer;
    if (JS_IsException(measured(ctx, self, data, &asks[magic], argc, argv, &answer))) return JS_EXCEPTION;
    return svg_matrix_new(ctx, answer.matrix);
}

/* getTotalLength, getPointAtLength and isPointInStroke (SVG 2 § 7.11): an
 * SVGGeometryElement's outline and its stroke (measured). An element with
 * no outline to ask about throws in Chrome's words: a shape outside the
 * document or either in a retired window (`none`), and, for a point, an
 * outline with nothing in it (`empty`). isPointInStroke answers false for
 * all of them. */
enum { OUTLINE_LENGTH, OUTLINE_POINT, OUTLINE_STROKE };
static const MeasureAsk kOutlineAsks[] = {
    [OUTLINE_LENGTH] = {"getTotalLength", "SVGGeometryElement", OS64_DOM_SVG_LENGTH, 0, false},
    [OUTLINE_POINT] = {"getPointAtLength", "SVGGeometryElement", OS64_DOM_SVG_POINT_AT, 0, false},
    [OUTLINE_STROKE] = {"isPointInStroke", "SVGGeometryElement", OS64_DOM_SVG_STROKE, 0, true},
};
static JSValue outline_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    os64_dom_svg_answer_t a;
    if (JS_IsException(measured(ctx, self, data, &kOutlineAsks[magic], argc, argv, &a))) return JS_EXCEPTION;
    if (magic == OUTLINE_STROKE) return JS_NewBool(ctx, a.inside);
    if (magic == OUTLINE_LENGTH)
        return a.none ? d_error(ctx, "InvalidStateError",
                                "Failed to execute 'getTotalLength' on 'SVGGeometryElement': "
                                "This element is non-rendered element.")
                      : JS_NewFloat64(ctx, (double)(float)a.length);
    if (a.none || a.empty)
        return d_error(ctx, "InvalidStateError",
                       a.none ? "Failed to execute 'getPointAtLength' on 'SVGGeometryElement': "
                                "The element is in an inactive document."
                              : "Failed to execute 'getPointAtLength' on 'SVGGeometryElement': "
                                "The element's path is empty.");
    return svg_point_new(ctx, a.start);
}

/* SVGANIMATEDNUMBER (SVG 2 § 4.6.2), as an SVGGeometryElement's pathLength
 * answers it: a view of the element that keeps no number of its own. Both
 * values read the attribute as it is now, and a write to baseVal writes
 * it, so setAttribute shows through the object a page holds and the other
 * way round. yonder animates no attribute, so animVal is baseVal. An
 * attribute that is absent or is not one number (`5px`, `7 8`, one past a
 * float) reads 0. Neither value asks for a layout or for the window, so
 * they answer in a retired one, as Chrome's do. */
static JSClassID svg_number_slot;
enum { NUMBER_BASE, NUMBER_ANIMATED };

/* `v`, a float, as Chrome writes it to the attribute: toPrecision(6) with
 * the zeros that end a plain decimal taken off, and one with an exponent as
 * it stands (0.1, 123457, 1.00000e+21). */
static int64_t svg_number_store(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *n, float v)
{
    JSValue number = JS_NewFloat64(ctx, (double)v), digits = JS_NewInt32(ctx, 6);
    JSValue text = JS_Call(ctx, dom->number_to_precision->value, number, 1, (JSValueConst *)&digits);
    JS_FreeValue(ctx, number);
    if (JS_IsException(text)) return -1;
    size_t length;
    const char *s = JS_ToCStringLen(ctx, &length, text);
    JS_FreeValue(ctx, text);
    if (s == NULL) return -1;
    if (memchr(s, 'e', length) == NULL && memchr(s, '.', length) != NULL) {
        while (s[length - 1] == '0') length--;
        if (s[length - 1] == '.') length--;
    }
    int64_t status = d_set_attr(dom, n, "pathLength", s, length, false);
    JS_FreeCString(ctx, s);
    if (status >= 0) return 0;
    d_html_error(ctx, status);
    return -1;
}

static JSValue svg_number_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                 JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DValue *entry = JS_GetOpaque(self, os64_js_class_id(&svg_number_slot));
    if (entry == NULL || entry->target == NULL) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (magic & D_SET) {
        double v;
        if (JS_ToFloat64(ctx, &v, argc > 0 ? argv[0] : JS_UNDEFINED) < 0) return JS_EXCEPTION;
        if (!svg_float_finite(v))
            return JS_ThrowTypeError(ctx, "Failed to set the 'baseVal' property on 'SVGAnimatedNumber': "
                                          "The provided float value is non-finite.");
        return svg_number_store(dom, ctx, entry->target, (float)v) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    const os64_html_attr_t *attr = os64_html_attr(entry->target, "pathLength");
    double v = 0;
    if (attr != NULL && attr->value != NULL)
        svg_number_attribute((svg_string_t){attr->value, os64_strlen(attr->value)}, &v);
    return JS_NewFloat64(ctx, v);
}

/* pathLength: the element's one SVGAnimatedNumber, made at the first read
 * in the element's own window, whichever window's getter is called. */
static JSValue path_length(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *n = d_node(dom, ctx, self);
    if (n == NULL) return JS_EXCEPTION;
    if (!d_name_only_inherits(tag_row(dom, n), "SVGGeometryElement"))
        return JS_ThrowTypeError(ctx, "Illegal invocation");
    DValue *owner = d_find(dom, n);
    if (owner == NULL) return JS_ThrowTypeError(ctx, "Missing node wrapper");
    if (d_more_peek(owner)->path_length != NULL)
        return JS_DupValue(ctx, d_more_peek(owner)->path_length->value);
    dom = owner->dom;
    os64_js_outcome_t access;
    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) return JS_EXCEPTION;
    DValueMore *more = d_more(dom, ctx, owner);
    if (more == NULL) return JS_EXCEPTION;
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(&svg_number_slot));
    DValue *entry = d_retain(dom, ctx, object);
    if (entry == NULL) return JS_EXCEPTION;
    entry->dom = dom;
    entry->target = n;
    os64_html_hold(dom->document, n);
    d_view_keep(owner, entry);
    JS_SetOpaque(object, entry);
    more->path_length = entry;
    return JS_DupValue(ctx, object);
}

/* SVGTextContentElement's measuring members (SVG 2 § 11.10.2), each a
 * MeasureAsk; an index at or past the element's characters is answered
 * `none` and thrown as IndexSizeError. Floats are WebIDL's, so a length
 * is read back as the nearest float. */
enum { TEXT_LENGTH, TEXT_COUNT, TEXT_SUBSTRING, TEXT_START, TEXT_END, TEXT_EXTENT, TEXT_ROTATION, TEXT_AT,
       TEXT_SELECT };
static const MeasureAsk kTextAsks[] = {
    [TEXT_LENGTH] = {"getComputedTextLength", "SVGTextContentElement", OS64_DOM_SVG_BOX, 0, false},
    [TEXT_COUNT] = {"getNumberOfChars", "SVGTextContentElement", OS64_DOM_SVG_COUNT, 0, false},
    [TEXT_SUBSTRING] = {"getSubStringLength", "SVGTextContentElement", OS64_DOM_SVG_SUBSTRING, 2, false},
    [TEXT_START] = {"getStartPositionOfChar", "SVGTextContentElement", OS64_DOM_SVG_CHAR, 1, false},
    [TEXT_END] = {"getEndPositionOfChar", "SVGTextContentElement", OS64_DOM_SVG_CHAR, 1, false},
    [TEXT_EXTENT] = {"getExtentOfChar", "SVGTextContentElement", OS64_DOM_SVG_CHAR, 1, false},
    [TEXT_ROTATION] = {"getRotationOfChar", "SVGTextContentElement", OS64_DOM_SVG_CHAR, 1, false},
    [TEXT_AT] = {"getCharNumAtPosition", "SVGTextContentElement", OS64_DOM_SVG_AT, 0, true},
    // It selects nothing: SVG text has no selection in yonder (DEBTS.md
    // § SVG text). It checks what Chrome checks, so a script calling it
    // meets the same refusals.
    [TEXT_SELECT] = {"selectSubString", "SVGTextContentElement", OS64_DOM_SVG_SUBSTRING, 2, false},
};
static JSValue text_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    const MeasureAsk *how = &kTextAsks[magic];
    os64_dom_svg_answer_t a;
    if (JS_IsException(measured(ctx, self, data, how, argc, argv, &a))) return JS_EXCEPTION;
    if ((how->ask == OS64_DOM_SVG_CHAR || how->ask == OS64_DOM_SVG_SUBSTRING) && a.none)
        return d_error(ctx, "IndexSizeError", "The index provided is greater than or equal to the number of characters.");
    switch (magic) {
    case TEXT_LENGTH:
    case TEXT_SUBSTRING: return JS_NewFloat64(ctx, (double)(float)a.length);
    case TEXT_COUNT: return JS_NewInt64(ctx, a.chars);
    case TEXT_START: return svg_point_new(ctx, a.start);
    case TEXT_END: return svg_point_new(ctx, a.end);
    case TEXT_EXTENT: {
        const double box[4] = {a.x, a.y, a.width, a.height};
        return svg_rect_new(ctx, box);
    }
    case TEXT_ROTATION: return JS_NewFloat64(ctx, 0); // A rotated text is one yonder omits.
    case TEXT_AT: return JS_NewInt32(ctx, a.at);
    default: return JS_UNDEFINED;
    }
}

/* createSVGPoint (SVG 2 § 5.10.2): a new SVGPoint of zeros. */
static JSValue create_point(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *n = d_node(dom, ctx, self);
    if (!n) return JS_EXCEPTION;
    if (!d_name_only_inherits(tag_row(dom, n), "SVGSVGElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");
    const double zeros[2] = {0, 0};
    return svg_point_new(ctx, zeros);
}

/* createSVGRect (SVG 2 § 5.10.2): a new SVGRect of zeros. */
static JSValue create_rect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    (void)argc; (void)argv; (void)magic;
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *n = d_node(dom, ctx, self);
    if (!n) return JS_EXCEPTION;
    if (!d_name_only_inherits(tag_row(dom, n), "SVGSVGElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");
    const double zeros[4] = {0, 0, 0, 0};
    return svg_rect_new(ctx, zeros);
}

/* createSVGMatrix, createSVGTransform and createSVGTransformFromMatrix
 * (SVG 2 § 5.10.2): a new identity SVGMatrix, a new identity SVGTransform
 * of type MATRIX, and a new SVGTransform of type MATRIX holding a copy of
 * the SVGMatrix given (tf.fromMatrix.copy). */
enum { CREATE_MATRIX, CREATE_TRANSFORM, CREATE_TRANSFORM_FROM };
static JSValue create_transform(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                                JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *n = d_node(dom, ctx, self);
    if (!n) return JS_EXCEPTION;
    if (!d_name_only_inherits(tag_row(dom, n), "SVGSVGElement")) return JS_ThrowTypeError(ctx, "Illegal invocation");
    static const double identity[6] = {1, 0, 0, 1, 0, 0};
    if (magic == CREATE_MATRIX) return svg_matrix_new(ctx, identity);
    if (magic == CREATE_TRANSFORM) return svg_transform_new(ctx, identity);
    SvgMatrix *x = svg_matrix_argument(ctx, argc, argv, "createSVGTransformFromMatrix", "SVGSVGElement");
    return x == NULL ? JS_EXCEPTION : svg_transform_new(ctx, svg_matrix_values(x));
}

int d_svg_geometry_install(os64_dom_t *dom,JSContext *ctx,JSValueConst global)
{
    JSValueConst geometry=d_name_only_prototype(dom,"SVGGeometryElement");
    JSValueConst graphics=d_name_only_prototype(dom,"SVGGraphicsElement");
    JSValueConst svg=d_name_only_prototype(dom,"SVGSVGElement");
    JSValueConst rect=d_name_only_prototype(dom,"SVGRect");
    JSValueConst text=d_name_only_prototype(dom,"SVGTextContentElement");
    JSValueConst point=d_name_only_prototype(dom,"SVGPoint");
    JSValueConst matrix=d_name_only_prototype(dom,"SVGMatrix");
    JSValueConst transform=d_name_only_prototype(dom,"SVGTransform");
    JSValueConst animated=d_name_only_prototype(dom,"SVGAnimatedNumber");
    if(!JS_IsObject(geometry)||!JS_IsObject(graphics)||!JS_IsObject(svg)||!JS_IsObject(rect)||
       !JS_IsObject(text)||!JS_IsObject(point)||!JS_IsObject(matrix)||!JS_IsObject(transform)||
       !JS_IsObject(animated)) {
        JS_ThrowInternalError(ctx,"no SVG geometry prototypes");
        return -1;
    }
    JSClassID id=os64_js_class_id(&svg_rect_slot);
    JSClassDef definition={.class_name="SVGRect",.finalizer=svg_rect_finalizer};
    if(!JS_IsRegisteredClass(dom->engine,id)&&JS_NewClass(dom->engine,id,&definition)<0)return -1;
    JS_SetClassProto(ctx,id,JS_DupValue(ctx,rect));
    for(int i=0;i<4;i++)
        if(d_accessor(dom,ctx,rect,kRectNames[i],svg_rect_member,i,true)<0)return -1;
    id=os64_js_class_id(&svg_point_slot);
    JSClassDef point_definition={.class_name="SVGPoint",.finalizer=svg_point_finalizer};
    if(!JS_IsRegisteredClass(dom->engine,id)&&JS_NewClass(dom->engine,id,&point_definition)<0)return -1;
    JS_SetClassProto(ctx,id,JS_DupValue(ctx,point));
    if(d_method(dom,ctx,point,"matrixTransform",svg_point_transform,1,0)<0)return -1;
    for(int i=0;i<2;i++)
        if(d_accessor(dom,ctx,point,kPointNames[i],svg_point_member,i,true)<0)return -1;
    id=os64_js_class_id(&svg_matrix_slot);
    JSClassDef matrix_definition={.class_name="SVGMatrix",.finalizer=svg_matrix_finalizer,.gc_mark=svg_matrix_mark};
    if(!JS_IsRegisteredClass(dom->engine,id)&&JS_NewClass(dom->engine,id,&matrix_definition)<0)return -1;
    JS_SetClassProto(ctx,id,JS_DupValue(ctx,matrix));
    for(int i=0;i<6;i++)
        if(d_accessor(dom,ctx,matrix,kMatrixNames[i],svg_matrix_member,i,true)<0)return -1;
    for(int i=0;i<(int)(sizeof(kMatrixOperations)/sizeof(*kMatrixOperations));i++)
        if(d_method(dom,ctx,matrix,kMatrixOperations[i].name,svg_matrix_operation,
                    i==M_MULTIPLY?1:kMatrixOperations[i].floats,i)<0)return -1;
    id=os64_js_class_id(&svg_transform_slot);
    JSClassDef transform_definition={.class_name="SVGTransform",.finalizer=svg_transform_finalizer,
                                     .gc_mark=svg_transform_mark};
    if(!JS_IsRegisteredClass(dom->engine,id)&&JS_NewClass(dom->engine,id,&transform_definition)<0)return -1;
    JS_SetClassProto(ctx,id,JS_DupValue(ctx,transform));
    for(int i=0;i<3;i++)
        if(d_accessor(dom,ctx,transform,kTransformMembers[i],svg_transform_member,i,false)<0)return -1;
    for(int i=0;i<(int)(sizeof(kTransformSetters)/sizeof(*kTransformSetters));i++)
        if(d_method(dom,ctx,transform,kTransformSetters[i].name,svg_transform_set,
                    i==T_SET_MATRIX?1:kTransformSetters[i].floats,i)<0)return -1;
    id=os64_js_class_id(&svg_number_slot);
    static const JSClassDef number_definition={.class_name="SVGAnimatedNumber",.finalizer=d_view_class_finalize,
                                               .gc_mark=d_view_class_mark};
    if(!JS_IsRegisteredClass(dom->engine,id)&&JS_NewClass(dom->engine,id,&number_definition)<0)return -1;
    JS_SetClassProto(ctx,id,JS_DupValue(ctx,animated));
    JSValue number=JS_GetPropertyStr(ctx,global,"Number");
    if(JS_IsException(number))return -1;
    JSValue number_prototype=JS_GetPropertyStr(ctx,number,"prototype");
    JS_FreeValue(ctx,number);
    if(JS_IsException(number_prototype))return -1;
    dom->number_to_precision=d_intrinsic(dom,ctx,number_prototype,"toPrecision");
    JS_FreeValue(ctx,number_prototype);
    if(dom->number_to_precision==NULL)return -1;
    if(d_accessor(dom,ctx,animated,"baseVal",svg_number_member,NUMBER_BASE,true)<0||
       d_accessor(dom,ctx,animated,"animVal",svg_number_member,NUMBER_ANIMATED,false)<0)return -1;
    // In the order Chrome's prototype lists them.
    if(d_accessor(dom,ctx,geometry,"pathLength",path_length,0,false)<0||
       d_method(dom,ctx,geometry,"getPointAtLength",outline_member,1,OUTLINE_POINT)<0||
       d_method(dom,ctx,geometry,"getTotalLength",outline_member,0,OUTLINE_LENGTH)<0||
       d_method(dom,ctx,geometry,"isPointInFill",contains,0,0)<0||
       d_method(dom,ctx,geometry,"isPointInStroke",outline_member,0,OUTLINE_STROKE)<0)return -1;
    if(d_method(dom,ctx,graphics,"getBBox",bbox,0,0)<0)return -1;
    if(d_method(dom,ctx,graphics,"getCTM",ctm,0,0)<0||d_method(dom,ctx,graphics,"getScreenCTM",ctm,0,1)<0)return -1;
    for(int i=0;i<(int)(sizeof(kTextAsks)/sizeof(*kTextAsks));i++)
        if(d_method(dom,ctx,text,kTextAsks[i].name,text_member,kTextAsks[i].indices,i)<0)return -1;
    if(d_method(dom,ctx,svg,"createSVGPoint",create_point,0,0)<0||
       d_method(dom,ctx,svg,"createSVGMatrix",create_transform,0,CREATE_MATRIX)<0||
       d_method(dom,ctx,svg,"createSVGTransform",create_transform,0,CREATE_TRANSFORM)<0||
       d_method(dom,ctx,svg,"createSVGTransformFromMatrix",create_transform,1,CREATE_TRANSFORM_FROM)<0)return -1;
    return d_method(dom,ctx,svg,"createSVGRect",create_rect,0,0);
}
