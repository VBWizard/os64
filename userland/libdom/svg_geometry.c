#include "internal.h"
#include <math.h>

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

/* A float member's get or set: `f[which]`, of `interface`'s `name`. */
static JSValue svg_float_member(JSContext *ctx, SvgFloat *f, int which, bool set, int argc, JSValueConst *argv,
                                const char *interface, const char *name)
{
    if (!set) return JS_NewFloat64(ctx, (double)f[which]);
    double v;
    if (JS_ToFloat64(ctx, &v, argc > 0 ? argv[0] : JS_UNDEFINED) < 0) return JS_EXCEPTION;
    // WebIDL's float: a number whose nearest float would be infinite (from
    // halfway past the largest float) is as non-finite as an infinity.
    if (!isfinite(v) || fabs(v) >= 0x1.ffffffp+127)
        return JS_ThrowTypeError(ctx, "Failed to set the '%s' property on '%s': The provided float value is non-finite.",
                                 name, interface);
    f[which] = (SvgFloat)v;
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
 * Chrome's does, and yonder has no SVGMatrix a page can make, so every
 * argument is refused (DEBTS.md § SVG text). */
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
    (void)argv; (void)magic;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    if (JS_GetOpaque(self, os64_js_class_id(&svg_point_slot)) == NULL)
        return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (argc < 1)
        return JS_ThrowTypeError(ctx, "Failed to execute 'matrixTransform' on 'SVGPoint': 1 argument required, but only 0 present.");
    return JS_ThrowTypeError(ctx, "Failed to execute 'matrixTransform' on 'SVGPoint': parameter 1 is not of type 'SVGMatrix'.");
}

/* What a measuring member asks, and the arguments it takes for the asking:
 * `indices` unsigned longs (index, then count), or a point dictionary. */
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
 * is answered zeros and no characters, as the provider answers an element
 * that draws nothing, and so is one whose window has gone (its frame
 * removed, from the task that removed it on); an owner the door refuses
 * throws, and a live window with no provider is the host's omission and
 * throws. */
static JSValue measured(JSContext *ctx, JSValueConst self, JSValue *data, const MeasureAsk *how, int argc,
                        JSValueConst *argv, os64_dom_svg_answer_t *out)
{
    *out = (os64_dom_svg_answer_t){.none = true, .at = -1};
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (!dom) return JS_EXCEPTION;
    const os64_html_node_t *n = d_node(dom, ctx, self);
    if (!n) return JS_EXCEPTION;
    if (!d_name_only_inherits(tag_row(dom, n), how->brand))
        return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (argc < how->indices)
        return JS_ThrowTypeError(ctx, "Failed to execute '%s' on '%s': %d argument%s required, but only %d present.",
                                 how->name, how->brand, how->indices, how->indices == 1 ? "" : "s", argc);
    os64_dom_svg_query_t query = {.ask = how->ask};
    uint32_t *indices[] = {&query.index, &query.count};
    for (int i = 0; i < how->indices; i++)
        if (JS_ToUint32(ctx, indices[i], argv[i]) < 0) return JS_EXCEPTION;
    if (how->point) {
        double p[4];
        if (d_point_dictionary(ctx, argc ? argv[0] : JS_UNDEFINED, p) < 0) return JS_EXCEPTION;
        query.x = p[0];
        query.y = p[1];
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
    os64_dom_svg_answer_t answer = {.none = true, .at = -1};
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

int d_svg_geometry_install(os64_dom_t *dom,JSContext *ctx,JSValueConst global)
{
    (void)global;
    JSValueConst geometry=d_name_only_prototype(dom,"SVGGeometryElement");
    JSValueConst graphics=d_name_only_prototype(dom,"SVGGraphicsElement");
    JSValueConst svg=d_name_only_prototype(dom,"SVGSVGElement");
    JSValueConst rect=d_name_only_prototype(dom,"SVGRect");
    JSValueConst text=d_name_only_prototype(dom,"SVGTextContentElement");
    JSValueConst point=d_name_only_prototype(dom,"SVGPoint");
    if(!JS_IsObject(geometry)||!JS_IsObject(graphics)||!JS_IsObject(svg)||!JS_IsObject(rect)||
       !JS_IsObject(text)||!JS_IsObject(point)) {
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
    if(d_method(dom,ctx,geometry,"isPointInFill",contains,0,0)<0)return -1;
    if(d_method(dom,ctx,graphics,"getBBox",bbox,0,0)<0)return -1;
    for(int i=0;i<(int)(sizeof(kTextAsks)/sizeof(*kTextAsks));i++)
        if(d_method(dom,ctx,text,kTextAsks[i].name,text_member,kTextAsks[i].indices,i)<0)return -1;
    if(d_method(dom,ctx,svg,"createSVGPoint",create_point,0,0)<0)return -1;
    return d_method(dom,ctx,svg,"createSVGRect",create_rect,0,0);
}
