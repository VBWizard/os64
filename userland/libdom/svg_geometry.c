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

JSValueConst d_svg_prototype(os64_dom_t *dom, const os64_html_node_t *n)
{
    if (n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_SVG) {
        unsigned low = 0, high = D_SVG_TAGS;
        while (low < high) {
            unsigned mid = low + (high - low) / 2;
            int order = os64_strcmp(n->name, kTags[mid].tag);
            if (order == 0) {
                const DValue *proto = dom->name_only[dom->svg_tag_rows[mid]];
                if (proto != NULL) return proto->value;
                break;
            }
            if (order < 0) high = mid;
            else low = mid + 1;
        }
    }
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
int d_svg_geometry_install(os64_dom_t *dom,JSContext *ctx,JSValueConst global)
{
    (void)global;
    JSValueConst geometry=d_name_only_prototype(dom,"SVGGeometryElement");
    if(!JS_IsObject(geometry)) {
        JS_ThrowInternalError(ctx,"no SVGGeometryElement prototype");
        return -1;
    }
    return d_method(dom,ctx,geometry,"isPointInFill",contains,0,0);
}
