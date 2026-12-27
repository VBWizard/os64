#include "internal.h"

/* THE TABLE OF INTERFACES THAT ARE A NAME AND NO MORE (LIBDOM.md § The
 * name-only interfaces). A row is an interface's name, its parent's name
 * and its constants, and that is all it is: d_name_only_prototypes makes
 * its prototype with the binding's node prototypes, and d_name_only_install
 * (the Modern Web's row) makes its interface object, a constructor that
 * throws Illegal constructor, its constants on both (enumerable, neither
 * writable nor configurable, as WebIDL puts a constant) and its window
 * property. The table gives no row a member. A member arrives with the
 * slice that makes it work and goes on the prototype a row made
 * (d_name_only_prototype finds it), as SVG's geometry members do
 * (svg_geometry.c, SVGGeometryElement's isPointInFill for one).
 *
 * A name with nothing behind it is honest where a page can reach its
 * objects only through members that are not there. No object of SVG's
 * value interfaces still without members (SVGLength, the lists, every
 * SVGAnimated* but SVGAnimatedNumber, which `path.pathLength` answers)
 * exists, since they come from members (`circle.cx`,
 * `svg.createSVGLength()`) no element has, so no answer `instanceof`
 * gives about one is wrong; the element
 * interfaces' objects are the elements, which lack the same members with
 * the names as without them, and the names say truly which element each
 * is. A family's rows join the table only when the same can be said of
 * them. The table makes a name cheap; it does not make it true.
 *
 * What a row does change is a page's detection BY the name: `typeof X`,
 * `'X' in window` and an element's `Object.prototype.toString` answer as
 * a browser's do, and a page that takes the name for the feature takes
 * the path it would in a browser, whatever the feature does here. That
 * is weighed before a family's rows go in, and where the feature is
 * owed it is a DEBTS.md row (SVG's are there).
 *
 * A parent is a row of the table, a classic interface named in kRoots, or
 * none (NULL): then the interface inherits Function.prototype and its
 * prototype Object.prototype, as WebIDL has an interface with no parent.
 * The rows are in strcmp order by name, so a row is found by bisection,
 * and a row may come before its parent: each is made after its ancestors,
 * whatever its place. d_name_only_prototypes refuses a table out of order,
 * which fails every binding's creation, so such a table cannot be missed. */

typedef struct { const char *name; int32_t value; } DConstant;
typedef struct {
    const char *name, *parent;
    const DConstant *constants;   /* NULL-terminated, or NULL for none */
} DNameOnly;

/* SVG's interfaces, as a browser's window has them (the DOM host checks
 * them against the capture in tools/svg_captures/). */
static const DNameOnly kRows[] = {
    {"SVGAElement", "SVGGraphicsElement", NULL},
    {"SVGAngle", NULL, (const DConstant[]){
        {"SVG_ANGLETYPE_UNKNOWN", 0}, {"SVG_ANGLETYPE_UNSPECIFIED", 1}, {"SVG_ANGLETYPE_DEG", 2},
        {"SVG_ANGLETYPE_RAD", 3}, {"SVG_ANGLETYPE_GRAD", 4}, {NULL, 0}}},
    {"SVGAnimateElement", "SVGAnimationElement", NULL},
    {"SVGAnimateMotionElement", "SVGAnimationElement", NULL},
    {"SVGAnimateTransformElement", "SVGAnimationElement", NULL},
    {"SVGAnimatedAngle", NULL, NULL},
    {"SVGAnimatedBoolean", NULL, NULL},
    {"SVGAnimatedEnumeration", NULL, NULL},
    {"SVGAnimatedInteger", NULL, NULL},
    {"SVGAnimatedLength", NULL, NULL},
    {"SVGAnimatedLengthList", NULL, NULL},
    {"SVGAnimatedNumber", NULL, NULL},
    {"SVGAnimatedNumberList", NULL, NULL},
    {"SVGAnimatedPreserveAspectRatio", NULL, NULL},
    {"SVGAnimatedRect", NULL, NULL},
    {"SVGAnimatedString", NULL, NULL},
    {"SVGAnimatedTransformList", NULL, NULL},
    {"SVGAnimationElement", "SVGElement", NULL},
    {"SVGCircleElement", "SVGGeometryElement", NULL},
    {"SVGClipPathElement", "SVGElement", NULL},
    {"SVGComponentTransferFunctionElement", "SVGElement", (const DConstant[]){
        {"SVG_FECOMPONENTTRANSFER_TYPE_UNKNOWN", 0}, {"SVG_FECOMPONENTTRANSFER_TYPE_IDENTITY", 1},
        {"SVG_FECOMPONENTTRANSFER_TYPE_TABLE", 2}, {"SVG_FECOMPONENTTRANSFER_TYPE_DISCRETE", 3},
        {"SVG_FECOMPONENTTRANSFER_TYPE_LINEAR", 4}, {"SVG_FECOMPONENTTRANSFER_TYPE_GAMMA", 5}, {NULL, 0}}},
    {"SVGDefsElement", "SVGGraphicsElement", NULL},
    {"SVGDescElement", "SVGElement", NULL},
    {"SVGEllipseElement", "SVGGeometryElement", NULL},
    {"SVGFEBlendElement", "SVGElement", (const DConstant[]){
        {"SVG_FEBLEND_MODE_UNKNOWN", 0}, {"SVG_FEBLEND_MODE_NORMAL", 1}, {"SVG_FEBLEND_MODE_MULTIPLY", 2},
        {"SVG_FEBLEND_MODE_SCREEN", 3}, {"SVG_FEBLEND_MODE_DARKEN", 4}, {"SVG_FEBLEND_MODE_LIGHTEN", 5},
        {"SVG_FEBLEND_MODE_OVERLAY", 6}, {"SVG_FEBLEND_MODE_COLOR_DODGE", 7},
        {"SVG_FEBLEND_MODE_COLOR_BURN", 8}, {"SVG_FEBLEND_MODE_HARD_LIGHT", 9},
        {"SVG_FEBLEND_MODE_SOFT_LIGHT", 10}, {"SVG_FEBLEND_MODE_DIFFERENCE", 11},
        {"SVG_FEBLEND_MODE_EXCLUSION", 12}, {"SVG_FEBLEND_MODE_HUE", 13}, {"SVG_FEBLEND_MODE_SATURATION", 14},
        {"SVG_FEBLEND_MODE_COLOR", 15}, {"SVG_FEBLEND_MODE_LUMINOSITY", 16}, {NULL, 0}}},
    {"SVGFEColorMatrixElement", "SVGElement", (const DConstant[]){
        {"SVG_FECOLORMATRIX_TYPE_UNKNOWN", 0}, {"SVG_FECOLORMATRIX_TYPE_MATRIX", 1},
        {"SVG_FECOLORMATRIX_TYPE_SATURATE", 2}, {"SVG_FECOLORMATRIX_TYPE_HUEROTATE", 3},
        {"SVG_FECOLORMATRIX_TYPE_LUMINANCETOALPHA", 4}, {NULL, 0}}},
    {"SVGFEComponentTransferElement", "SVGElement", NULL},
    {"SVGFECompositeElement", "SVGElement", (const DConstant[]){
        {"SVG_FECOMPOSITE_OPERATOR_UNKNOWN", 0}, {"SVG_FECOMPOSITE_OPERATOR_OVER", 1},
        {"SVG_FECOMPOSITE_OPERATOR_IN", 2}, {"SVG_FECOMPOSITE_OPERATOR_OUT", 3},
        {"SVG_FECOMPOSITE_OPERATOR_ATOP", 4}, {"SVG_FECOMPOSITE_OPERATOR_XOR", 5},
        {"SVG_FECOMPOSITE_OPERATOR_ARITHMETIC", 6}, {NULL, 0}}},
    {"SVGFEConvolveMatrixElement", "SVGElement", (const DConstant[]){
        {"SVG_EDGEMODE_UNKNOWN", 0}, {"SVG_EDGEMODE_DUPLICATE", 1}, {"SVG_EDGEMODE_WRAP", 2},
        {"SVG_EDGEMODE_NONE", 3}, {NULL, 0}}},
    {"SVGFEDiffuseLightingElement", "SVGElement", NULL},
    {"SVGFEDisplacementMapElement", "SVGElement", (const DConstant[]){
        {"SVG_CHANNEL_UNKNOWN", 0}, {"SVG_CHANNEL_R", 1}, {"SVG_CHANNEL_G", 2}, {"SVG_CHANNEL_B", 3},
        {"SVG_CHANNEL_A", 4}, {NULL, 0}}},
    {"SVGFEDistantLightElement", "SVGElement", NULL},
    {"SVGFEDropShadowElement", "SVGElement", NULL},
    {"SVGFEFloodElement", "SVGElement", NULL},
    {"SVGFEFuncAElement", "SVGComponentTransferFunctionElement", NULL},
    {"SVGFEFuncBElement", "SVGComponentTransferFunctionElement", NULL},
    {"SVGFEFuncGElement", "SVGComponentTransferFunctionElement", NULL},
    {"SVGFEFuncRElement", "SVGComponentTransferFunctionElement", NULL},
    {"SVGFEGaussianBlurElement", "SVGElement", NULL},
    {"SVGFEImageElement", "SVGElement", NULL},
    {"SVGFEMergeElement", "SVGElement", NULL},
    {"SVGFEMergeNodeElement", "SVGElement", NULL},
    {"SVGFEMorphologyElement", "SVGElement", (const DConstant[]){
        {"SVG_MORPHOLOGY_OPERATOR_UNKNOWN", 0}, {"SVG_MORPHOLOGY_OPERATOR_ERODE", 1},
        {"SVG_MORPHOLOGY_OPERATOR_DILATE", 2}, {NULL, 0}}},
    {"SVGFEOffsetElement", "SVGElement", NULL},
    {"SVGFEPointLightElement", "SVGElement", NULL},
    {"SVGFESpecularLightingElement", "SVGElement", NULL},
    {"SVGFESpotLightElement", "SVGElement", NULL},
    {"SVGFETileElement", "SVGElement", NULL},
    {"SVGFETurbulenceElement", "SVGElement", (const DConstant[]){
        {"SVG_TURBULENCE_TYPE_UNKNOWN", 0}, {"SVG_TURBULENCE_TYPE_FRACTALNOISE", 1},
        {"SVG_TURBULENCE_TYPE_TURBULENCE", 2}, {"SVG_STITCHTYPE_UNKNOWN", 0}, {"SVG_STITCHTYPE_STITCH", 1},
        {"SVG_STITCHTYPE_NOSTITCH", 2}, {NULL, 0}}},
    {"SVGFilterElement", "SVGElement", NULL},
    {"SVGForeignObjectElement", "SVGGraphicsElement", NULL},
    {"SVGGElement", "SVGGraphicsElement", NULL},
    {"SVGGeometryElement", "SVGGraphicsElement", NULL},
    {"SVGGradientElement", "SVGElement", (const DConstant[]){
        {"SVG_SPREADMETHOD_UNKNOWN", 0}, {"SVG_SPREADMETHOD_PAD", 1}, {"SVG_SPREADMETHOD_REFLECT", 2},
        {"SVG_SPREADMETHOD_REPEAT", 3}, {NULL, 0}}},
    {"SVGGraphicsElement", "SVGElement", NULL},
    {"SVGImageElement", "SVGGraphicsElement", NULL},
    {"SVGLength", NULL, (const DConstant[]){
        {"SVG_LENGTHTYPE_UNKNOWN", 0}, {"SVG_LENGTHTYPE_NUMBER", 1}, {"SVG_LENGTHTYPE_PERCENTAGE", 2},
        {"SVG_LENGTHTYPE_EMS", 3}, {"SVG_LENGTHTYPE_EXS", 4}, {"SVG_LENGTHTYPE_PX", 5},
        {"SVG_LENGTHTYPE_CM", 6}, {"SVG_LENGTHTYPE_MM", 7}, {"SVG_LENGTHTYPE_IN", 8}, {"SVG_LENGTHTYPE_PT", 9},
        {"SVG_LENGTHTYPE_PC", 10}, {NULL, 0}}},
    {"SVGLengthList", NULL, NULL},
    {"SVGLineElement", "SVGGeometryElement", NULL},
    {"SVGLinearGradientElement", "SVGGradientElement", NULL},
    {"SVGMPathElement", "SVGElement", NULL},
    {"SVGMarkerElement", "SVGElement", (const DConstant[]){
        {"SVG_MARKERUNITS_UNKNOWN", 0}, {"SVG_MARKERUNITS_USERSPACEONUSE", 1},
        {"SVG_MARKERUNITS_STROKEWIDTH", 2}, {"SVG_MARKER_ORIENT_UNKNOWN", 0}, {"SVG_MARKER_ORIENT_AUTO", 1},
        {"SVG_MARKER_ORIENT_ANGLE", 2}, {NULL, 0}}},
    {"SVGMaskElement", "SVGElement", NULL},
    {"SVGMatrix", NULL, NULL},
    {"SVGMetadataElement", "SVGElement", NULL},
    {"SVGNumber", NULL, NULL},
    {"SVGNumberList", NULL, NULL},
    {"SVGPathElement", "SVGGeometryElement", NULL},
    {"SVGPatternElement", "SVGElement", NULL},
    {"SVGPoint", NULL, NULL},
    {"SVGPointList", NULL, NULL},
    {"SVGPolygonElement", "SVGGeometryElement", NULL},
    {"SVGPolylineElement", "SVGGeometryElement", NULL},
    {"SVGPreserveAspectRatio", NULL, (const DConstant[]){
        {"SVG_PRESERVEASPECTRATIO_UNKNOWN", 0}, {"SVG_PRESERVEASPECTRATIO_NONE", 1},
        {"SVG_PRESERVEASPECTRATIO_XMINYMIN", 2}, {"SVG_PRESERVEASPECTRATIO_XMIDYMIN", 3},
        {"SVG_PRESERVEASPECTRATIO_XMAXYMIN", 4}, {"SVG_PRESERVEASPECTRATIO_XMINYMID", 5},
        {"SVG_PRESERVEASPECTRATIO_XMIDYMID", 6}, {"SVG_PRESERVEASPECTRATIO_XMAXYMID", 7},
        {"SVG_PRESERVEASPECTRATIO_XMINYMAX", 8}, {"SVG_PRESERVEASPECTRATIO_XMIDYMAX", 9},
        {"SVG_PRESERVEASPECTRATIO_XMAXYMAX", 10}, {"SVG_MEETORSLICE_UNKNOWN", 0}, {"SVG_MEETORSLICE_MEET", 1},
        {"SVG_MEETORSLICE_SLICE", 2}, {NULL, 0}}},
    {"SVGRadialGradientElement", "SVGGradientElement", NULL},
    {"SVGRect", NULL, NULL},
    {"SVGRectElement", "SVGGeometryElement", NULL},
    {"SVGSVGElement", "SVGGraphicsElement", (const DConstant[]){
        {"SVG_ZOOMANDPAN_UNKNOWN", 0}, {"SVG_ZOOMANDPAN_DISABLE", 1}, {"SVG_ZOOMANDPAN_MAGNIFY", 2}, {NULL, 0}}},
    {"SVGScriptElement", "SVGElement", NULL},
    {"SVGSetElement", "SVGAnimationElement", NULL},
    {"SVGStopElement", "SVGElement", NULL},
    {"SVGStringList", NULL, NULL},
    {"SVGStyleElement", "SVGElement", NULL},
    {"SVGSwitchElement", "SVGGraphicsElement", NULL},
    {"SVGSymbolElement", "SVGGraphicsElement", NULL},
    {"SVGTSpanElement", "SVGTextPositioningElement", NULL},
    {"SVGTextContentElement", "SVGGraphicsElement", (const DConstant[]){
        {"LENGTHADJUST_UNKNOWN", 0}, {"LENGTHADJUST_SPACING", 1}, {"LENGTHADJUST_SPACINGANDGLYPHS", 2},
        {NULL, 0}}},
    {"SVGTextElement", "SVGTextPositioningElement", NULL},
    {"SVGTextPathElement", "SVGTextContentElement", (const DConstant[]){
        {"TEXTPATH_METHODTYPE_UNKNOWN", 0}, {"TEXTPATH_METHODTYPE_ALIGN", 1},
        {"TEXTPATH_METHODTYPE_STRETCH", 2}, {"TEXTPATH_SPACINGTYPE_UNKNOWN", 0},
        {"TEXTPATH_SPACINGTYPE_AUTO", 1}, {"TEXTPATH_SPACINGTYPE_EXACT", 2}, {"TEXTPATH_SIDETYPE_UNKNOWN", 0},
        {"TEXTPATH_SIDETYPE_LEFT", 1}, {"TEXTPATH_SIDETYPE_RIGHT", 2}, {NULL, 0}}},
    {"SVGTextPositioningElement", "SVGTextContentElement", NULL},
    {"SVGTitleElement", "SVGElement", NULL},
    {"SVGTransform", NULL, (const DConstant[]){
        {"SVG_TRANSFORM_UNKNOWN", 0}, {"SVG_TRANSFORM_MATRIX", 1}, {"SVG_TRANSFORM_TRANSLATE", 2},
        {"SVG_TRANSFORM_SCALE", 3}, {"SVG_TRANSFORM_ROTATE", 4}, {"SVG_TRANSFORM_SKEWX", 5},
        {"SVG_TRANSFORM_SKEWY", 6}, {NULL, 0}}},
    {"SVGTransformList", NULL, NULL},
    {"SVGUnitTypes", NULL, (const DConstant[]){
        {"SVG_UNIT_TYPE_UNKNOWN", 0}, {"SVG_UNIT_TYPE_USERSPACEONUSE", 1},
        {"SVG_UNIT_TYPE_OBJECTBOUNDINGBOX", 2}, {NULL, 0}}},
    {"SVGUseElement", "SVGGraphicsElement", NULL},
    {"SVGViewElement", "SVGElement", (const DConstant[]){
        {"SVG_ZOOMANDPAN_UNKNOWN", 0}, {"SVG_ZOOMANDPAN_DISABLE", 1}, {"SVG_ZOOMANDPAN_MAGNIFY", 2}, {NULL, 0}}},
};
_Static_assert(sizeof(kRows) / sizeof(kRows[0]) == D_NAME_ONLY_ROWS, "D_NAME_ONLY_ROWS is the table's length");

/* The classic interfaces a row may name as its parent, by their prototype
 * kind. The install borrows a root's interface object from window, so it
 * must be there before the table's are made, and a root missing is a
 * failed install. A family whose root is another classic interface adds
 * it here. */
static const struct { const char *name; int kind; } kRoots[] = {
    {"SVGElement", D_PROTO_SVG},
};
#define ROOTS (sizeof(kRoots) / sizeof(kRoots[0]))

int d_name_only_row(const char *name)
{
    size_t low = 0, high = D_NAME_ONLY_ROWS;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        int order = os64_strcmp(name, kRows[mid].name);
        if (order == 0) return (int)mid;
        if (order < 0) high = mid;
        else low = mid + 1;
    }
    return -1;
}

bool d_name_only_inherits(int row, const char *ancestor)
{
    for (unsigned depth = 0; row >= 0 && depth <= D_NAME_ONLY_ROWS; depth++) {
        if (os64_streq(kRows[row].name, ancestor)) return true;
        row = kRows[row].parent != NULL ? d_name_only_row(kRows[row].parent) : -1;
    }
    return false;
}

static int root_of(const char *name)
{
    for (size_t i = 0; i < ROOTS; i++)
        if (os64_streq(name, kRoots[i].name)) return (int)i;
    return -1;
}

JSValueConst d_name_only_prototype(const os64_dom_t *dom, const char *name)
{
    int row = d_name_only_row(name);
    return row >= 0 && dom->name_only[row] != NULL ? dom->name_only[row]->value : JS_UNDEFINED;
}

/* Row `row`'s prototype, made after its ancestors'. `depth` counts the
 * ancestors made on the way, which a table whose parents loop would pass. */
static int prototype_made(os64_dom_t *dom, JSContext *ctx, int row, unsigned depth)
{
    if (dom->name_only[row] != NULL) return 0;
    const char *parent = kRows[row].parent;
    int above = parent != NULL ? d_name_only_row(parent) : -1;
    int root = parent != NULL && above < 0 ? root_of(parent) : -1;
    JSValue made;
    if (parent == NULL) {
        made = JS_NewObject(ctx);
    } else if (above >= 0) {
        if (depth >= D_NAME_ONLY_ROWS) {
            JS_ThrowInternalError(ctx, "name-only interface %s: its parents loop", kRows[row].name);
            return -1;
        }
        if (prototype_made(dom, ctx, above, depth + 1) < 0) return -1;
        made = JS_NewObjectProto(ctx, dom->name_only[above]->value);
    } else if (root >= 0) {
        made = JS_NewObjectProto(ctx, dom->prototypes[kRoots[root].kind]->value);
    } else {
        JS_ThrowInternalError(ctx, "name-only interface %s: no parent %s", kRows[row].name, parent);
        return -1;
    }
    dom->name_only[row] = d_retain(dom, ctx, made);
    return dom->name_only[row] != NULL ? 0 : -1;
}

int d_name_only_prototypes(os64_dom_t *dom, JSContext *ctx)
{
    for (int row = 1; row < D_NAME_ONLY_ROWS; row++)
        if (os64_strcmp(kRows[row - 1].name, kRows[row].name) >= 0) {
            JS_ThrowInternalError(ctx, "name-only interface %s: out of order", kRows[row].name);
            return -1;
        }
    for (int row = 0; row < D_NAME_ONLY_ROWS; row++)
        if (prototype_made(dom, ctx, row, 0) < 0) return -1;
    return 0;
}

/* Each of `constants` on `target`, as WebIDL defines a constant. */
static int constants_put(JSContext *ctx, JSValueConst target, const DConstant *constants)
{
    for (const DConstant *c = constants; c != NULL && c->name != NULL; c++)
        if (JS_DefinePropertyValueStr(ctx, target, c->name, JS_NewInt32(ctx, c->value), JS_PROP_ENUMERABLE) < 0)
            return -1;
    return 0;
}

/* What the install has made so far: each row's interface object and each
 * root's, borrowed from the window that holds it, or undefined. */
typedef struct {
    JSValue rows[D_NAME_ONLY_ROWS];
    JSValue roots[ROOTS];
    JSAtom tag;
} DNameOnlyMade;

static int interface_made(os64_dom_t *dom, JSContext *ctx, JSValueConst global, DNameOnlyMade *made, int row)
{
    if (!JS_IsUndefined(made->rows[row])) return 0;
    const DNameOnly *r = &kRows[row];
    JSValueConst parent = JS_UNDEFINED;
    if (r->parent != NULL) {
        int above = d_name_only_row(r->parent);
        if (above >= 0) {
            /* The prototypes were made after their ancestors, so a parent's
             * chain is finite by now. */
            if (interface_made(dom, ctx, global, made, above) < 0) return -1;
            parent = made->rows[above];
        } else {
            int root = root_of(r->parent);
            if (root < 0) {
                JS_ThrowInternalError(ctx, "name-only interface %s: no parent %s", r->name, r->parent);
                return -1;
            }
            if (JS_IsUndefined(made->roots[root])) {
                made->roots[root] = JS_GetPropertyStr(ctx, global, kRoots[root].name);
                if (!JS_IsObject(made->roots[root])) {
                    if (!JS_IsException(made->roots[root]))
                        JS_ThrowInternalError(ctx, "name-only interface %s: no %s", r->name, r->parent);
                    made->roots[root] = JS_UNDEFINED;
                    return -1;
                }
            }
            parent = made->roots[root];
        }
    }
    JSValueConst prototype = dom->name_only[row]->value;
    JSValue f = d_interface_tagged(ctx, made->tag, r->name, 0, NULL, prototype, parent);
    if (JS_IsException(f)) return -1;
    if (constants_put(ctx, f, r->constants) < 0 || constants_put(ctx, prototype, r->constants) < 0 ||
        JS_DefinePropertyValueStr(ctx, global, r->name, JS_DupValue(ctx, f),
                                  JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, f);
        return -1;
    }
    made->rows[row] = f;
    return 0;
}

int d_name_only_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    DNameOnlyMade made;
    for (int row = 0; row < D_NAME_ONLY_ROWS; row++) made.rows[row] = JS_UNDEFINED;
    for (size_t root = 0; root < ROOTS; root++) made.roots[root] = JS_UNDEFINED;
    made.tag = d_string_tag_key(ctx);
    if (made.tag == JS_ATOM_NULL) return -1;
    int result = 0;
    for (int row = 0; result == 0 && row < D_NAME_ONLY_ROWS; row++)
        result = interface_made(dom, ctx, global, &made, row);
    for (int row = 0; row < D_NAME_ONLY_ROWS; row++) JS_FreeValue(ctx, made.rows[row]);
    for (size_t root = 0; root < ROOTS; root++) JS_FreeValue(ctx, made.roots[root]);
    JS_FreeAtom(ctx, made.tag);
    return result;
}
