#include "internal.h"

/* THE MEMBERS OTHER BROWSERS HAVE (docs/design/pending/MEMBERS.md § One
 * table, not four hundred functions).
 *
 * kMembers is one row per member and interface: the reflection rule it
 * reads and sets its content attribute by (controls.c's d_reflection_get
 * and d_reflection_set), the prototype it is on, and whether it is
 * readonly. A row is brand-checked against its interface as WebIDL
 * checks "implements": the receiver must be a node of this binding
 * cluster whose kind is the row's `where` or inherits it, and for a row of
 * an SVG element interface, an SVG element whose wrapper that interface's
 * prototype serves. So a getter taken off HTMLImageElement.prototype throws
 * on a div, as other browsers' do.
 *
 * A K_STEPS row is a member with HTML's own steps over its attribute
 * (§ R: the reflections, by rule), run by steps() below: the ones that
 * read an ancestor's or the form owner's attribute, the [[CryptographicNonce]]
 * slot, a script's FORCE ASYNC, Document's colours over the body element,
 * contentEditable, the `part` DOMTokenList, and the aria element
 * reflections (§ The aria element reflections).
 *
 * A row of another FORM is a member whose behaviour is a family file's:
 * M_STATE an attribute, M_METHOD an operation. members.c installs it and
 * brand-checks its receiver; the family (kFamilies below) supplies the
 * behaviour through the row's magic number and installs nothing itself,
 * so a member of MEMBERS.md's sort has its place, form and brand check
 * here whoever does its work. A row's place is a node kind's prototype, or
 * one that is no node kind's (internal.h's D_PLACE_*), whose own brand
 * check is here too; a place whose switch is off has no prototype, and its
 * rows are not installed.
 *
 * One row of the Modern Web table, naming nothing of window's. */

enum { M_REFLECT, M_STATE, M_METHOD };

typedef struct {
    /* The rule. Its `on` is unused: `where` (and `svg`) say where a row
     * is and what a receiver must implement. An M_STATE or M_METHOD row
     * uses only its `property`, the member's name. */
    DReflection rule;
    /* A D_PROTO_* kind, or one of internal.h's D_PLACE_* for a prototype
     * that is no node kind's. */
    uint8_t where;
    /* An SVG element interface's name (name_only.c's row), or NULL. */
    const char *svg;
    bool readonly;
    /* An enumerated attribute whose reading is the rule's but whose null
     * or undefined set removes it (Chrome 159's script referrerPolicy). */
    bool null_removes;
    /* M_REFLECT (0, every reflection row), M_STATE or M_METHOD; for the
     * last two the family (F_*, below) and its magic, and a method's
     * length. */
    uint8_t form, family, argc;
    uint16_t magic;
    /* A member that exists only with shadow trees (os64_dom_options_t
     * .shadow_trees), because pages read it as a sign of them. */
    bool shadow_trees;
} DMember;

/* What a K_STEPS row's `number` names: the steps in its low byte, and for
 * an aria element reflection, its slot in the next. */
enum {
    S_TRANSLATE, S_DRAGGABLE, S_SPELLCHECK, S_AUTOCAPITALIZE, S_WRITING_SUGGESTIONS, S_AUTOCORRECT, S_NONCE,
    S_ASYNC, S_COLOR, S_CONTENT_EDITABLE, S_IS_CONTENT_EDITABLE, S_PART, S_ARIA_ELEMENT, S_ARIA_ELEMENTS
};
#define D_ARIA_SLOTS 7
#define ARIA(slot, steps) ((uint32_t)(steps) | (uint32_t)(slot) << 8)

static const char *const kEnterKeyHints[] = {"enter", "done", "go", "next", "previous", "search", "send", NULL};
static const char *const kInputModes[] = {"none", "text", "tel", "url", "email", "numeric", "decimal", "search",
                                          NULL};
static const char *const kKeyboardPolicies[] = {"auto", "manual", NULL};
static const char *const kDecodings[] = {"async", "sync", "auto", NULL};
static const char *const kPriorities[] = {"high", "low", "auto", NULL};
static const char *const kLoadings[] = {"lazy", "eager", NULL};
static const char *const kCors[] = {"anonymous", "use-credentials", NULL};
static const char *const kSlotAssignments[] = {"named", "manual", NULL};
static const char *const kShadowRootModes[] = {"open", "closed", NULL};

#define ROW(where, svg, property, attribute, kind, keywords, missing, invalid, number, readonly) \
    {{property, attribute, kind, 0, keywords, missing, invalid, number}, where, svg, readonly, false, M_REFLECT, 0, 0, \
     0, false}
#define STRING(where, property, attribute) ROW(where, NULL, property, attribute, K_STRING, NULL, NULL, NULL, 0, false)
#define NULLABLE(property, attribute) \
    ROW(D_PROTO_ELEMENT, NULL, property, attribute, K_STRING_NULLABLE, NULL, NULL, NULL, 0, false)
#define BOOLEAN(where, property, attribute) \
    ROW(where, NULL, property, attribute, K_BOOLEAN, NULL, NULL, NULL, 0, false)
#define URL(where, property, attribute) ROW(where, NULL, property, attribute, K_URL, NULL, NULL, NULL, 0, false)
#define UNSIGNED(where, property, attribute) \
    ROW(where, NULL, property, attribute, K_UNSIGNED, NULL, NULL, NULL, 0, false)
/* A NULL `missing` is a nullable one. */
#define ENUM(where, property, attribute, keywords, missing, invalid) \
    ROW(where, NULL, property, attribute, K_ENUM, keywords, missing, invalid, 0, false)
#define STEPS(where, property, attribute, number) \
    ROW(where, NULL, property, attribute, K_STEPS, NULL, NULL, NULL, number, false)
/* A readonly attribute and an operation of `family`'s, `magic` its own. */
#define STATE(where, property, family, magic) \
    {{property, NULL, K_STRING, 0, NULL, NULL, NULL, 0}, where, NULL, true, false, M_STATE, family, 0, magic, false}
#define METHOD(where, property, family, magic, argc) \
    {{property, NULL, K_STRING, 0, NULL, NULL, NULL, 0}, where, NULL, true, false, M_METHOD, family, argc, magic, \
     false}

/* The families, each an index into kFamilies. */
enum { F_ACTION, F_MOUSE, F_VIEW, F_VISIBILITY, F_IMAGE, F_NODE, F_HTML };
/* F_NODE's members (node_member), by magic. */
enum { N_IMAGE_X, N_IMAGE_Y, N_ZOOM, N_REGISTRY, N_WEBKIT_MATCHES, N_TAG_NS, N_NAMESPACE };

static const DMember kMembers[] = {
    /* ARIAMixin (WAI-ARIA 1.3 § 10.1), on Element: role and the ARIA
     * strings, each DOMString?. */
    NULLABLE("role", "role"),
    NULLABLE("ariaAtomic", "aria-atomic"), NULLABLE("ariaAutoComplete", "aria-autocomplete"),
    NULLABLE("ariaBusy", "aria-busy"), NULLABLE("ariaBrailleLabel", "aria-braillelabel"),
    NULLABLE("ariaBrailleRoleDescription", "aria-brailleroledescription"),
    NULLABLE("ariaChecked", "aria-checked"), NULLABLE("ariaColCount", "aria-colcount"),
    NULLABLE("ariaColIndex", "aria-colindex"), NULLABLE("ariaColIndexText", "aria-colindextext"),
    NULLABLE("ariaColSpan", "aria-colspan"), NULLABLE("ariaCurrent", "aria-current"),
    NULLABLE("ariaDescription", "aria-description"), NULLABLE("ariaDisabled", "aria-disabled"),
    NULLABLE("ariaExpanded", "aria-expanded"), NULLABLE("ariaHasPopup", "aria-haspopup"),
    NULLABLE("ariaHidden", "aria-hidden"), NULLABLE("ariaInvalid", "aria-invalid"),
    NULLABLE("ariaKeyShortcuts", "aria-keyshortcuts"), NULLABLE("ariaLabel", "aria-label"),
    NULLABLE("ariaLevel", "aria-level"), NULLABLE("ariaLive", "aria-live"), NULLABLE("ariaModal", "aria-modal"),
    NULLABLE("ariaMultiLine", "aria-multiline"), NULLABLE("ariaMultiSelectable", "aria-multiselectable"),
    NULLABLE("ariaOrientation", "aria-orientation"), NULLABLE("ariaPlaceholder", "aria-placeholder"),
    NULLABLE("ariaPosInSet", "aria-posinset"), NULLABLE("ariaPressed", "aria-pressed"),
    NULLABLE("ariaReadOnly", "aria-readonly"), NULLABLE("ariaRelevant", "aria-relevant"),
    NULLABLE("ariaRequired", "aria-required"), NULLABLE("ariaRoleDescription", "aria-roledescription"),
    NULLABLE("ariaRowCount", "aria-rowcount"), NULLABLE("ariaRowIndex", "aria-rowindex"),
    NULLABLE("ariaRowIndexText", "aria-rowindextext"), NULLABLE("ariaRowSpan", "aria-rowspan"),
    NULLABLE("ariaSelected", "aria-selected"), NULLABLE("ariaSetSize", "aria-setsize"),
    NULLABLE("ariaSort", "aria-sort"), NULLABLE("ariaValueMax", "aria-valuemax"),
    NULLABLE("ariaValueMin", "aria-valuemin"), NULLABLE("ariaValueNow", "aria-valuenow"),
    NULLABLE("ariaValueText", "aria-valuetext"),
    /* ARIAMixin's element reflections (HTML § 2.6.1): one element, then
     * lists of them. */
    STEPS(D_PROTO_ELEMENT, "ariaActiveDescendantElement", "aria-activedescendant", ARIA(0, S_ARIA_ELEMENT)),
    STEPS(D_PROTO_ELEMENT, "ariaControlsElements", "aria-controls", ARIA(1, S_ARIA_ELEMENTS)),
    STEPS(D_PROTO_ELEMENT, "ariaDescribedByElements", "aria-describedby", ARIA(2, S_ARIA_ELEMENTS)),
    STEPS(D_PROTO_ELEMENT, "ariaDetailsElements", "aria-details", ARIA(3, S_ARIA_ELEMENTS)),
    STEPS(D_PROTO_ELEMENT, "ariaErrorMessageElements", "aria-errormessage", ARIA(4, S_ARIA_ELEMENTS)),
    STEPS(D_PROTO_ELEMENT, "ariaFlowToElements", "aria-flowto", ARIA(5, S_ARIA_ELEMENTS)),
    STEPS(D_PROTO_ELEMENT, "ariaLabelledByElements", "aria-labelledby", ARIA(6, S_ARIA_ELEMENTS)),
    /* Element Timing's attribute, and CSS Shadow Parts' list. */
    STRING(D_PROTO_ELEMENT, "elementTiming", "elementtiming"),
    STEPS(D_PROTO_ELEMENT, "part", "part", S_PART),

    /* HTMLElement's own. */
    STEPS(D_PROTO_HTML_ELEMENT, "translate", "translate", S_TRANSLATE),
    STRING(D_PROTO_HTML_ELEMENT, "accessKey", "accesskey"),
    STEPS(D_PROTO_HTML_ELEMENT, "draggable", "draggable", S_DRAGGABLE),
    STEPS(D_PROTO_HTML_ELEMENT, "spellcheck", "spellcheck", S_SPELLCHECK),
    STEPS(D_PROTO_HTML_ELEMENT, "autocapitalize", "autocapitalize", S_AUTOCAPITALIZE),
    STEPS(D_PROTO_HTML_ELEMENT, "writingSuggestions", "writingsuggestions", S_WRITING_SUGGESTIONS),
    STEPS(D_PROTO_HTML_ELEMENT, "autocorrect", "autocorrect", S_AUTOCORRECT),
    STEPS(D_PROTO_HTML_ELEMENT, "contentEditable", "contenteditable", S_CONTENT_EDITABLE),
    ROW(D_PROTO_HTML_ELEMENT, NULL, "isContentEditable", "contenteditable", K_STEPS, NULL, NULL, NULL,
        S_IS_CONTENT_EDITABLE, true),
    ENUM(D_PROTO_HTML_ELEMENT, "enterKeyHint", "enterkeyhint", kEnterKeyHints, "", ""),
    ENUM(D_PROTO_HTML_ELEMENT, "inputMode", "inputmode", kInputModes, "", ""),
    ENUM(D_PROTO_HTML_ELEMENT, "virtualKeyboardPolicy", "virtualkeyboardpolicy", kKeyboardPolicies, "", ""),
    /* HTMLOrSVGElement's, on each interface that includes it. */
    STEPS(D_PROTO_HTML_ELEMENT, "nonce", "nonce", S_NONCE),
    BOOLEAN(D_PROTO_HTML_ELEMENT, "autofocus", "autofocus"),
    STEPS(D_PROTO_SVG, "nonce", "nonce", S_NONCE),
    BOOLEAN(D_PROTO_SVG, "autofocus", "autofocus"),
    STEPS(D_PROTO_MATHML, "nonce", "nonce", S_NONCE),
    BOOLEAN(D_PROTO_MATHML, "autofocus", "autofocus"),

    /* HTMLImageElement's. `loading` reads HTML's default, "eager" (MEMBERS.md
     * difference 16). */
    STRING(D_PROTO_IMAGE, "alt", "alt"), STRING(D_PROTO_IMAGE, "useMap", "usemap"),
    BOOLEAN(D_PROTO_IMAGE, "isMap", "ismap"),
    ENUM(D_PROTO_IMAGE, "referrerPolicy", "referrerpolicy", d_referrer_policies, "", ""),
    ENUM(D_PROTO_IMAGE, "decoding", "decoding", kDecodings, "auto", "auto"),
    ENUM(D_PROTO_IMAGE, "fetchPriority", "fetchpriority", kPriorities, "auto", "auto"),
    ENUM(D_PROTO_IMAGE, "loading", "loading", kLoadings, "eager", "eager"),
    URL(D_PROTO_IMAGE, "lowsrc", "lowsrc"), STRING(D_PROTO_IMAGE, "align", "align"),
    UNSIGNED(D_PROTO_IMAGE, "hspace", "hspace"), UNSIGNED(D_PROTO_IMAGE, "vspace", "vspace"),
    URL(D_PROTO_IMAGE, "longDesc", "longdesc"),
    ROW(D_PROTO_IMAGE, NULL, "border", "border", K_STRING_NULL_EMPTY, NULL, NULL, NULL, 0, false),

    /* The other interfaces' (HTML's obsolete features among them). */
    STRING(D_PROTO_IFRAME, "align", "align"), STRING(D_PROTO_IFRAME, "scrolling", "scrolling"),
    STRING(D_PROTO_IFRAME, "frameBorder", "frameborder"), URL(D_PROTO_IFRAME, "longDesc", "longdesc"),
    ROW(D_PROTO_IFRAME, NULL, "marginHeight", "marginheight", K_STRING_NULL_EMPTY, NULL, NULL, NULL, 0, false),
    ROW(D_PROTO_IFRAME, NULL, "marginWidth", "marginwidth", K_STRING_NULL_EMPTY, NULL, NULL, NULL, 0, false),
    BOOLEAN(D_PROTO_INPUT, "webkitdirectory", "webkitdirectory"),
    BOOLEAN(D_PROTO_LINK, "disabled", "disabled"), STRING(D_PROTO_LINK, "hreflang", "hreflang"),
    ENUM(D_PROTO_LINK, "fetchPriority", "fetchpriority", kPriorities, "auto", "auto"),
    STRING(D_PROTO_LINK, "imageSrcset", "imagesrcset"), STRING(D_PROTO_LINK, "imageSizes", "imagesizes"),
    STRING(D_PROTO_LINK, "charset", "charset"), STRING(D_PROTO_LINK, "rev", "rev"),
    STRING(D_PROTO_LINK, "target", "target"),
    ENUM(D_PROTO_MEDIA, "loading", "loading", kLoadings, "eager", "eager"),
    BOOLEAN(D_PROTO_MEDIA, "disableRemotePlayback", "disableremoteplayback"),
    STRING(D_PROTO_SCRIPT, "charset", "charset"), STEPS(D_PROTO_SCRIPT, "async", "async", S_ASYNC),
    ENUM(D_PROTO_SCRIPT, "crossOrigin", "crossorigin", kCors, NULL, "anonymous"),
    {{"referrerPolicy", "referrerpolicy", K_ENUM, 0, d_referrer_policies, "", "", 0}, D_PROTO_SCRIPT, NULL, false,
     true, M_REFLECT, 0, 0, 0, false},
    ENUM(D_PROTO_SCRIPT, "fetchPriority", "fetchpriority", kPriorities, "auto", "auto"),
    STRING(D_PROTO_SCRIPT, "event", "event"), STRING(D_PROTO_SCRIPT, "htmlFor", "for"),
    STRING(D_PROTO_SCRIPT, "integrity", "integrity"),
    UNSIGNED(D_PROTO_SOURCE, "width", "width"), UNSIGNED(D_PROTO_SOURCE, "height", "height"),
    /* Pages and declarative-shadow polyfills test for shadowRootMode to
     * learn that the document parser makes declarative shadow roots, which
     * yonder's does only with shadow trees on. */
    {{"shadowRootMode", "shadowrootmode", K_ENUM, 0, kShadowRootModes, "", "", 0}, D_PROTO_TEMPLATE, NULL, false,
     false, M_REFLECT, 0, 0, 0, true},
    BOOLEAN(D_PROTO_TEMPLATE, "shadowRootDelegatesFocus", "shadowrootdelegatesfocus"),
    BOOLEAN(D_PROTO_TEMPLATE, "shadowRootClonable", "shadowrootclonable"),
    BOOLEAN(D_PROTO_TEMPLATE, "shadowRootSerializable", "shadowrootserializable"),
    STRING(D_PROTO_TEMPLATE, "shadowRootCustomElementRegistry", "shadowrootcustomelementregistry"),
    STRING(D_PROTO_TEMPLATE, "htmlFor", "for"),
    ENUM(D_PROTO_TEMPLATE, "shadowRootSlotAssignment", "shadowrootslotassignment", kSlotAssignments, "named",
         "named"),
    BOOLEAN(D_PROTO_VIDEO, "disablePictureInPicture", "disablepictureinpicture"),

    /* The SVG element interfaces'. */
    ROW(D_PROTO_SVG, "SVGAElement", "download", "download", K_STRING, NULL, NULL, NULL, 0, false),
    ROW(D_PROTO_SVG, "SVGAElement", "ping", "ping", K_STRING, NULL, NULL, NULL, 0, false),
    ROW(D_PROTO_SVG, "SVGAElement", "rel", "rel", K_STRING, NULL, NULL, NULL, 0, false),
    ROW(D_PROTO_SVG, "SVGAElement", "referrerPolicy", "referrerpolicy", K_ENUM, d_referrer_policies, "", "", 0,
        false),
    ROW(D_PROTO_SVG, "SVGAElement", "hreflang", "hreflang", K_STRING, NULL, NULL, NULL, 0, false),
    ROW(D_PROTO_SVG, "SVGAElement", "type", "type", K_STRING, NULL, NULL, NULL, 0, false),
    ROW(D_PROTO_SVG, "SVGImageElement", "decoding", "decoding", K_ENUM, kDecodings, "auto", "auto", 0, false),
    ROW(D_PROTO_SVG, "SVGImageElement", "crossOrigin", "crossorigin", K_ENUM, kCors, NULL, "anonymous", 0, false),

    /* Document's colours (HTML § 16.3.6): the body element's attributes. */
    STEPS(D_PROTO_DOCUMENT, "fgColor", "text", S_COLOR), STEPS(D_PROTO_DOCUMENT, "linkColor", "link", S_COLOR),
    STEPS(D_PROTO_DOCUMENT, "vlinkColor", "vlink", S_COLOR), STEPS(D_PROTO_DOCUMENT, "alinkColor", "alink", S_COLOR),
    STEPS(D_PROTO_DOCUMENT, "bgColor", "bgcolor", S_COLOR),

    /* HTMLOrSVGElement's focus and blur (HTML § 6.6.3), on HTMLElement,
     * SVGElement and MathMLElement, and HTMLElement's click (§ 6.4.6):
     * window.c's actions. Element has none of them in other browsers. */
    METHOD(D_PROTO_HTML_ELEMENT, "click", F_ACTION, A_CLICK, 0),
    METHOD(D_PROTO_HTML_ELEMENT, "focus", F_ACTION, A_FOCUS, 0),
    METHOD(D_PROTO_HTML_ELEMENT, "blur", F_ACTION, A_BLUR, 0),
    METHOD(D_PROTO_SVG, "focus", F_ACTION, A_FOCUS, 0), METHOD(D_PROTO_SVG, "blur", F_ACTION, A_BLUR, 0),
    METHOD(D_PROTO_MATHML, "focus", F_ACTION, A_FOCUS, 0), METHOD(D_PROTO_MATHML, "blur", F_ACTION, A_BLUR, 0),

    /* MouseEvent's numbers (CSSOM View § 11.1, Pointer Lock § 7.1, and
     * Chrome's layerX and layerY): event.c's. */
    STATE(D_PLACE_MOUSE_EVENT, "offsetX", F_MOUSE, D_MOUSE_OFFSET_X),
    STATE(D_PLACE_MOUSE_EVENT, "offsetY", F_MOUSE, D_MOUSE_OFFSET_Y),
    STATE(D_PLACE_MOUSE_EVENT, "movementX", F_MOUSE, D_MOUSE_MOVEMENT_X),
    STATE(D_PLACE_MOUSE_EVENT, "movementY", F_MOUSE, D_MOUSE_MOVEMENT_Y),
    STATE(D_PLACE_MOUSE_EVENT, "layerX", F_MOUSE, D_MOUSE_LAYER_X),
    STATE(D_PLACE_MOUSE_EVENT, "layerY", F_MOUSE, D_MOUSE_LAYER_Y),

    /* Element.scrollIntoView (CSSOM View § 7.1): view.c's. */
    METHOD(D_PROTO_ELEMENT, "scrollIntoView", F_VIEW, D_VIEW_SCROLL_INTO_VIEW, 0),
    /* Element.checkVisibility (CSSOM View § 6.1): content.c's. */
    METHOD(D_PROTO_ELEMENT, "checkVisibility", F_VISIBILITY, 0, 0),
    /* HTMLImageElement.decode (HTML § 4.8.4.4): canvas_image.c's. */
    METHOD(D_PROTO_IMAGE, "decode", F_IMAGE, 0, 0),
    /* HTMLImageElement.x and .y (CSSOM View § 9): the geometry provider's. */
    STATE(D_PROTO_IMAGE, "x", F_NODE, N_IMAGE_X),
    STATE(D_PROTO_IMAGE, "y", F_NODE, N_IMAGE_Y),
    /* Element.currentCSSZoom (CSSOM View § 6.1): the product of `zoom` up
     * the flat tree, which yonder does not read (an undrawn name), so 1. */
    STATE(D_PROTO_ELEMENT, "currentCSSZoom", F_NODE, N_ZOOM),
    /* customElementRegistry (HTML § 4.13.4): the node document's window's
     * registry, or null for a document with no window. */
    STATE(D_PROTO_ELEMENT, "customElementRegistry", F_NODE, N_REGISTRY),
    STATE(D_PROTO_DOCUMENT, "customElementRegistry", F_NODE, N_REGISTRY),
    STATE(D_PLACE_SHADOW_ROOT, "customElementRegistry", F_NODE, N_REGISTRY),
    /* Element.webkitMatchesSelector (DOM § 4.9): `matches` under its old
     * name, a function of its own. */
    METHOD(D_PROTO_ELEMENT, "webkitMatchesSelector", F_NODE, N_WEBKIT_MATCHES, 1),
    /* getElementsByTagNameNS (DOM § 4.2.6, § 4.5), on Element and Document. */
    METHOD(D_PROTO_ELEMENT, "getElementsByTagNameNS", F_NODE, N_TAG_NS, 2),
    METHOD(D_PROTO_DOCUMENT, "getElementsByTagNameNS", F_NODE, N_TAG_NS, 2),
    /* Node's namespace lookups (DOM § 4.4): node.c's; an Attr has its own
     * (attr.c), which begin at its element. */
    METHOD(D_PROTO_NODE, "isDefaultNamespace", F_NODE, N_NAMESPACE | D_NS_IS_DEFAULT << 4, 1),
    METHOD(D_PROTO_NODE, "lookupNamespaceURI", F_NODE, N_NAMESPACE | D_NS_LOOKUP_URI << 4, 1),
    METHOD(D_PROTO_NODE, "lookupPrefix", F_NODE, N_NAMESPACE | D_NS_LOOKUP_PREFIX << 4, 1),
    /* HTML § 8.5's markup members: setHTMLUnsafe and getHTML on Element
     * and ShadowRoot, the partials on Element, CharacterData and
     * ShadowRoot (content.c). */
    METHOD(D_PROTO_ELEMENT, "setHTMLUnsafe", F_HTML, D_HTML_SET, 1),
    METHOD(D_PROTO_ELEMENT, "getHTML", F_HTML, D_HTML_GET, 0),
    METHOD(D_PROTO_ELEMENT, "appendHTMLUnsafe", F_HTML, D_HTML_APPEND, 1),
    METHOD(D_PROTO_ELEMENT, "prependHTMLUnsafe", F_HTML, D_HTML_PREPEND, 1),
    METHOD(D_PROTO_ELEMENT, "beforeHTMLUnsafe", F_HTML, D_HTML_BEFORE, 1),
    METHOD(D_PROTO_ELEMENT, "afterHTMLUnsafe", F_HTML, D_HTML_AFTER, 1),
    METHOD(D_PROTO_ELEMENT, "replaceWithHTMLUnsafe", F_HTML, D_HTML_REPLACE_WITH, 1),
    METHOD(D_PROTO_CHARACTER_DATA, "beforeHTMLUnsafe", F_HTML, D_HTML_BEFORE, 1),
    METHOD(D_PROTO_CHARACTER_DATA, "afterHTMLUnsafe", F_HTML, D_HTML_AFTER, 1),
    METHOD(D_PROTO_CHARACTER_DATA, "replaceWithHTMLUnsafe", F_HTML, D_HTML_REPLACE_WITH, 1),
    METHOD(D_PLACE_SHADOW_ROOT, "setHTMLUnsafe", F_HTML, D_HTML_SET, 1),
    METHOD(D_PLACE_SHADOW_ROOT, "getHTML", F_HTML, D_HTML_GET, 0),
    METHOD(D_PLACE_SHADOW_ROOT, "appendHTMLUnsafe", F_HTML, D_HTML_APPEND, 1),
    METHOD(D_PLACE_SHADOW_ROOT, "prependHTMLUnsafe", F_HTML, D_HTML_PREPEND, 1),
};
_Static_assert(sizeof(kMembers) / sizeof(kMembers[0]) < D_SET, "a row's index and D_SET share the magic");

/* ── Small readers ──────────────────────────────────────────────────── */

static bool html_is(const os64_html_node_t *node, os64_html_tag_t tag)
{
    return node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == tag;
}

static bool folded_is(const char *text, const char *word)
{
    return text != NULL && os64_streq_nocase(text, word);
}

/* An element's parent element, or NULL. */
static const os64_html_node_t *parent_element(const os64_html_node_t *node)
{
    const os64_html_node_t *parent = node->parent;
    return parent != NULL && parent->kind == OS64_HTML_ELEMENT ? parent : NULL;
}

/* WebIDL's "implements", as the file's head says, for a row whose place a
 * node is. */
static bool implements(os64_dom_t *owner, const os64_html_node_t *node, const DMember *row)
{
    if (row->where == D_PLACE_SHADOW_ROOT) return os64_html_shadow_host(node) != NULL;
    if (row->svg != NULL) {
        JSValueConst want = d_name_only_prototype(owner, row->svg);
        return node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_SVG && JS_IsObject(want) &&
               JS_VALUE_GET_PTR(d_svg_prototype(owner, node)) == JS_VALUE_GET_PTR(want);
    }
    int kind = d_node_kind(node);
    for (int step = 0; kind >= 0 && step <= 4; step++, kind = d_proto_parent(kind))
        if (kind == row->where) return true;
    return false;
}

static JSValue set_text(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *name,
                        const char *text)
{
    int64_t status = d_set_attr(dom, node, name, text, text != NULL ? os64_strlen(text) : 0, text == NULL);
    return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
}

/* A boolean member HTML sets as one of two keywords. */
static JSValue set_keyword(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *name,
                           JSValueConst value, const char *yes, const char *no)
{
    int on = JS_ToBool(ctx, value);
    if (on < 0) return JS_EXCEPTION;
    return set_text(dom, ctx, node, name, on ? yes : no);
}

static JSValue set_string(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, const char *name,
                          JSValueConst value)
{
    DString text = {0};
    if (!d_string(dom, ctx, value, &text)) return JS_EXCEPTION;
    int64_t status = d_set_attr(dom, node, name, text.data != NULL ? text.data : "", text.length, false);
    d_string_free(dom, &text);
    return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
}

/* ── HTML's steps that read an ancestor or the form owner ───────────── */

/* translate (HTML § 3.2.6.6): "yes" or "" enable, "no" disables, anything
 * else inherits the parent element's mode; the root's is enabled. */
static bool translate_enabled(const os64_html_node_t *node)
{
    for (const os64_html_node_t *at = node; at != NULL; at = parent_element(at)) {
        const os64_html_attr_t *attr = os64_html_attr(at, "translate");
        if (attr == NULL) continue;
        if (attr->value[0] == '\0' || folded_is(attr->value, "yes")) return true;
        if (folded_is(attr->value, "no")) return false;
    }
    return true;
}

/* spellcheck (HTML § 6.8.4): "true" or "" true, "false" false, anything
 * else the parent element's; true with none, as other browsers read it. */
static bool spellcheck_enabled(const os64_html_node_t *node)
{
    for (const os64_html_node_t *at = node; at != NULL; at = parent_element(at)) {
        const os64_html_attr_t *attr = os64_html_attr(at, "spellcheck");
        if (attr == NULL) continue;
        if (attr->value[0] == '\0' || folded_is(attr->value, "true")) return true;
        if (folded_is(attr->value, "false")) return false;
    }
    return true;
}

/* writingsuggestions (HTML § 6.8.7): "false" is false; with no state of
 * its own an element takes its parent element's computed value. */
static bool writing_suggestions(const os64_html_node_t *node)
{
    for (const os64_html_node_t *at = node; at != NULL; at = parent_element(at)) {
        const os64_html_attr_t *attr = os64_html_attr(at, "writingsuggestions");
        if (attr == NULL) continue;
        if (folded_is(attr->value, "false")) return false;
        if (attr->value[0] == '\0' || folded_is(attr->value, "true")) return true;
    }
    return true;
}

/* HTML § 6.8.6's autocapitalize-and-autocorrect inheriting elements. */
static bool inherits_from_form(const os64_html_node_t *node)
{
    return html_is(node, OS64_HTML_TAG_BUTTON) || html_is(node, OS64_HTML_TAG_FIELDSET) ||
           html_is(node, OS64_HTML_TAG_INPUT) || html_is(node, OS64_HTML_TAG_OUTPUT) ||
           html_is(node, OS64_HTML_TAG_SELECT) || html_is(node, OS64_HTML_TAG_TEXTAREA);
}

/* The own autocapitalization hint (HTML § 6.8.6): the attribute's keyword
 * when it is present and not empty ("sentences" for an invalid one), else
 * an inheriting element's form owner's, else the default, "". */
static const char *autocapitalize_hint(const os64_html_node_t *node)
{
    const os64_html_attr_t *attr = os64_html_attr(node, "autocapitalize");
    if (attr != NULL && attr->value[0] != '\0') {
        if (folded_is(attr->value, "off") || folded_is(attr->value, "none")) return "none";
        if (folded_is(attr->value, "words")) return "words";
        if (folded_is(attr->value, "characters")) return "characters";
        return "sentences";
    }
    const os64_html_node_t *form = inherits_from_form(node) ? d_form_owner(node) : NULL;
    return form != NULL ? autocapitalize_hint(form) : "";
}

/* The used autocorrection state (HTML § 6.8.6): off for an input that
 * takes a URL, an address or a password; else the attribute's state, "on"
 * or "" on and "off" off; else an inheriting element's form owner's; else
 * on. */
static bool autocorrect_on(const os64_html_node_t *node)
{
    if (html_is(node, OS64_HTML_TAG_INPUT)) {
        const os64_html_attr_t *type = os64_html_attr(node, "type");
        if (type != NULL && (folded_is(type->value, "url") || folded_is(type->value, "email") ||
                             folded_is(type->value, "password")))
            return false;
    }
    const os64_html_attr_t *attr = os64_html_attr(node, "autocorrect");
    if (attr != NULL && (attr->value[0] == '\0' || folded_is(attr->value, "on"))) return true;
    if (attr != NULL && folded_is(attr->value, "off")) return false;
    const os64_html_node_t *form = inherits_from_form(node) ? d_form_owner(node) : NULL;
    return form != NULL ? autocorrect_on(form) : true;
}

/* draggable (HTML § 6.11.6): "true" and "false" say; with neither, an
 * img and an a with an href are draggable. */
static bool draggable(const os64_html_node_t *node)
{
    const os64_html_attr_t *attr = os64_html_attr(node, "draggable");
    if (attr != NULL && folded_is(attr->value, "true")) return true;
    if (attr != NULL && folded_is(attr->value, "false")) return false;
    return html_is(node, OS64_HTML_TAG_IMG) || (html_is(node, OS64_HTML_TAG_A) && os64_html_attr(node, "href"));
}

/* contentEditable's reading (HTML § 6.8.1): its state's keyword, "inherit"
 * for a missing or invalid one. */
static const char *content_editable(const os64_html_node_t *node)
{
    const os64_html_attr_t *attr = os64_html_attr(node, "contenteditable");
    if (attr == NULL) return "inherit";
    if (attr->value[0] == '\0' || folded_is(attr->value, "true")) return "true";
    if (folded_is(attr->value, "false")) return "false";
    if (folded_is(attr->value, "plaintext-only")) return "plaintext-only";
    return "inherit";
}

static JSValue set_content_editable(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                                    JSValueConst value)
{
    DString text = {0};
    if (!d_string(dom, ctx, value, &text)) return JS_EXCEPTION;
    static const char *const kStates[] = {"true", "false", "plaintext-only"};
    const char *state = NULL;
    bool inherit = text.data != NULL && os64_streq_nocase(text.data, "inherit");
    for (size_t i = 0; !inherit && text.data != NULL && i < sizeof(kStates) / sizeof(kStates[0]); i++)
        if (os64_streq_nocase(text.data, kStates[i])) state = kStates[i];
    d_string_free(dom, &text);
    if (!inherit && state == NULL)
        return d_error(ctx, "SyntaxError", "contentEditable must be true, false, plaintext-only or inherit");
    return set_text(dom, ctx, node, "contenteditable", inherit ? NULL : state);
}

/* ── The [[CryptographicNonce]] slot ────────────────────────────────── */

/* Its reading: what a script set, else the attribute in no namespace (the
 * one whose changes fill the slot), else "". */
static JSValue nonce_get(JSContext *ctx, const os64_html_node_t *node, const DValue *entry)
{
    const DValueMore *more = d_more_peek(entry);
    if (more->nonce_set) return JS_NewStringLen(ctx, more->nonce, more->nonce_length);
    const os64_html_attr_t *attr = os64_html_attr_ns(node, NULL, "nonce");
    return JS_NewString(ctx, attr != NULL ? attr->value : "");
}

/* A copy of `text` into the slot of `entry`, which writes no attribute. */
static bool nonce_put(JSContext *ctx, DValue *entry, const char *text, size_t length)
{
    os64_dom_t *dom = entry->dom;
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) return false;
    char *copy = d_alloc(dom, length + 1);
    if (copy == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM string quota exceeded");
        return false;
    }
    os64_memcpy(copy, text, length);
    copy[length] = '\0';
    d_free(dom, more->nonce);
    more->nonce = copy;
    more->nonce_length = length;
    if (!more->nonce_set) dom->nonce_slots++;
    more->nonce_set = true;
    return true;
}

/* The slot is read back by script alone and reaches no native text, so it
 * keeps the string as given, a NUL included, where d_string would put
 * U+FFFD in its place. */
static JSValue nonce_set(JSContext *ctx, DValue *entry, JSValueConst value)
{
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, value);
    if (text == NULL) return JS_EXCEPTION;
    bool put = nonce_put(ctx, entry, text, length);
    JS_FreeCString(ctx, text);
    return put ? JS_UNDEFINED : JS_EXCEPTION;
}

int d_members_cloned(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *from, const os64_html_node_t *to)
{
    /* A slot is counted on the binding that made its wrapper, which an
     * adoption can leave in no relation to either document, so every
     * binding sharing the wrappers is asked. */
    bool any = dom->nonce_slots != 0;
    for (size_t i = 0; !any && dom->cluster != NULL && i < dom->cluster->count; i++)
        any = dom->cluster->members[i]->nonce_slots != 0;
    if (!any) return 0;
    /* The copy has the source's shape, its clonable shadow roots and
     * template contents included, so the two walk in step; where one walk
     * ends and the other goes on (a shallow copy's missing children) the
     * walk stops. */
    for (const os64_html_node_t *a = from, *b = to; a != NULL && b != NULL;) {
        const DValue *was = a->kind == OS64_HTML_ELEMENT ? d_find(dom, a) : NULL;
        if (d_more_peek(was)->nonce_set) {
            JSValue made = d_wrap(dom, ctx, b);
            if (JS_IsException(made)) return -1;
            JS_FreeValue(ctx, made);
            DValue *now = d_find(dom, b);
            const DValueMore *slot = d_more_peek(was);
            if (now == NULL || !nonce_put(ctx, now, slot->nonce, slot->nonce_length)) return -1;
        }
        const os64_html_node_t *next_a = d_clone_walk_next(from, a), *next_b = d_clone_walk_next(to, b);
        if ((next_a == NULL) != (next_b == NULL)) break;
        a = next_a;
        b = next_b;
    }
    return 0;
}

/* ── The aria element reflections ───────────────────────────────────── */

/* The length of an array this file made: a kept list, every index of it
 * defined, or a frozen list from d_frozen_array. Its `length` is its own,
 * so the read asks no prototype; clamped to D_SEQUENCE_MAX, the most a set
 * can keep. -1 with an exception pending. */
static int array_length(JSContext *ctx, JSValueConst array, int64_t *length)
{
    JSValue value = JS_GetPropertyStr(ctx, array, "length");
    int status = JS_IsException(value) ? -1 : JS_ToInt64(ctx, length, value);
    JS_FreeValue(ctx, value);
    if (status < 0) return -1;
    if (*length < 0) *length = 0;
    if (*length > D_SEQUENCE_MAX) *length = D_SEQUENCE_MAX;
    return 0;
}

/* A node's root, by parents. */
static const os64_html_node_t *tree_root(const os64_html_node_t *node)
{
    while (node->parent != NULL) node = node->parent;
    return node;
}

/* Whether `candidate` is a descendant of any of `node`'s shadow-including
 * ancestors: in its tree, or in a tree a shadow host of it is in. */
static bool in_scope(const os64_html_node_t *node, const os64_html_node_t *candidate)
{
    const os64_html_node_t *root = tree_root(candidate);
    if (root == candidate) return false;
    for (const os64_html_node_t *at = tree_root(node); at != NULL;) {
        if (at == root) return true;
        const os64_html_node_t *host = os64_html_shadow_host(at);
        at = host != NULL ? tree_root(host) : NULL;
    }
    return false;
}

/* The first element in tree order of `node`'s tree whose ID is `id`; none
 * for an empty one, since an empty id attribute gives an element no ID. */
static const os64_html_node_t *by_id(const os64_html_node_t *node, const char *id, size_t length)
{
    if (length == 0) return NULL;
    const os64_html_node_t *root = tree_root(node);
    for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at)) {
        if (at->kind != OS64_HTML_ELEMENT) continue;
        const os64_html_attr_t *attr = os64_html_attr(at, "id");
        if (attr != NULL && os64_strlen(attr->value) == length && os64_memcmp(attr->value, id, length) == 0)
            return at;
    }
    return NULL;
}

/* The element `value` wraps, of this binding cluster, or NULL. */
static const os64_html_node_t *element_of(os64_dom_t *dom, JSValueConst value)
{
    DValue *entry = JS_IsObject(value) ? JS_GetOpaque(value, dom->node_class) : NULL;
    const os64_html_node_t *node = entry != NULL ? entry->node : NULL;
    return node != NULL && node->kind == OS64_HTML_ELEMENT && d_same_cluster(entry->dom, dom) ? node : NULL;
}

/* The element's store, made when `make`; NULL with none (and an exception
 * pending when one could not be made). It is an object with no prototype,
 * written only by definition, so a slot never set reads undefined and no
 * prototype a page can change is asked by a read or a write of it. */
static DValue *aria_store(JSContext *ctx, DValue *entry, bool make)
{
    if (entry->more != NULL && entry->more->aria != NULL) return entry->more->aria;
    if (!make) return NULL;
    DValueMore *more = d_more(entry->dom, ctx, entry);
    if (more == NULL) return NULL;
    more->aria = d_retain(entry->dom, ctx, JS_NewObjectProto(ctx, JS_NULL));
    return more->aria;
}

/* Slot `at` of the store becomes `value`, which this takes. */
static int aria_store_put(JSContext *ctx, DValue *store, uint32_t at, JSValue value)
{
    return JS_DefinePropertyValueUint32(ctx, store->value, at, value, JS_PROP_C_W_E);
}

/* Slot `slot`'s explicitly set element or elements: a WeakRef, an array
 * of them, or undefined for none: cleared (`aria_cleared`) or nothing
 * ever set. */
static JSValue aria_explicit(JSContext *ctx, DValue *entry, unsigned slot)
{
    DValue *store = aria_store(ctx, entry, false);
    if (store == NULL || (entry->more->aria_cleared & (1u << slot))) return JS_UNDEFINED;
    return JS_GetPropertyUint32(ctx, store->value, slot);
}

/* A weak reference's element, if it is still one and in scope of `node`;
 * else undefined. */
static JSValue aria_deref(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst weak)
{
    JSValue target = JS_Call(ctx, dom->weak_ref[1]->value, weak, 0, NULL);
    if (JS_IsException(target)) return target;
    const os64_html_node_t *element = element_of(dom, target);
    if (element != NULL && in_scope(node, element)) return target;
    JS_FreeValue(ctx, target);
    return JS_UNDEFINED;
}

static JSValue aria_element_get(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DValue *entry,
                                const DMember *row)
{
    JSValue weak = aria_explicit(ctx, entry, row->rule.number >> 8);
    if (JS_IsException(weak)) return weak;
    if (!JS_IsUndefined(weak)) {
        JSValue target = aria_deref(dom, ctx, node, weak);
        JS_FreeValue(ctx, weak);
        return JS_IsUndefined(target) ? JS_NULL : target;
    }
    const os64_html_attr_t *attr = os64_html_attr(node, row->rule.attribute);
    const os64_html_node_t *element = attr != NULL ? by_id(node, attr->value, os64_strlen(attr->value)) : NULL;
    return element != NULL ? d_wrap(dom, ctx, element) : JS_NULL;
}

/* The elements a list reads now, as wrappers in `*out` (d_alloc'd, the
 * caller frees each and it); 0 for null (no attribute and none set), 1
 * with the list, -1 with an exception pending. */
static int aria_elements(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DValue *entry,
                         const DMember *row, JSValue **out, size_t *count)
{
    *out = NULL;
    *count = 0;
    JSValue weak = aria_explicit(ctx, entry, row->rule.number >> 8);
    if (JS_IsException(weak)) return -1;
    const os64_html_attr_t *attr = JS_IsUndefined(weak) ? os64_html_attr(node, row->rule.attribute) : NULL;
    if (JS_IsUndefined(weak) && attr == NULL) return 0;
    int64_t length = 0;
    if (!JS_IsUndefined(weak) && array_length(ctx, weak, &length) < 0) {
        JS_FreeValue(ctx, weak);
        return -1;
    }
    /* At most one element a set item, or a token: a token takes a byte
     * and the space after it. */
    size_t cap = !JS_IsUndefined(weak) ? (size_t)length : os64_strlen(attr->value) / 2 + 1;
    JSValue *items = cap != 0 ? d_alloc(dom, cap * sizeof(*items)) : NULL;
    if (cap != 0 && items == NULL) {
        JS_FreeValue(ctx, weak);
        d_error(ctx, "QuotaExceededError", "DOM list quota exceeded");
        return -1;
    }
    size_t n = 0;
    int status = 1;
    if (!JS_IsUndefined(weak)) {
        for (int64_t i = 0; status > 0 && i < length; i++) {
            JSValue one = JS_GetPropertyUint32(ctx, weak, (uint32_t)i);
            JSValue target = JS_IsException(one) ? JS_EXCEPTION : aria_deref(dom, ctx, node, one);
            JS_FreeValue(ctx, one);
            if (JS_IsException(target)) status = -1;
            else if (!JS_IsUndefined(target)) items[n++] = target;
        }
    } else {
        for (const char *at = attr->value; status > 0 && *at != '\0';) {
            while (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\f' || *at == '\r') at++;
            const char *end = at;
            while (*end != '\0' && *end != ' ' && *end != '\t' && *end != '\n' && *end != '\f' && *end != '\r')
                end++;
            const os64_html_node_t *element = end > at ? by_id(node, at, (size_t)(end - at)) : NULL;
            if (element != NULL) {
                JSValue made = d_wrap(dom, ctx, element);
                if (JS_IsException(made)) status = -1;
                else items[n++] = made;
            }
            at = end;
        }
    }
    JS_FreeValue(ctx, weak);
    *out = items;
    *count = n;
    return status;
}

static void items_free(os64_dom_t *dom, JSContext *ctx, JSValue *items, size_t count)
{
    for (size_t i = 0; i < count; i++) JS_FreeValue(ctx, items[i]);
    d_free(dom, items);
}

/* A list's reading: the same frozen array while it would hold the same
 * elements, a new one once they differ (HTML's cached attr-associated
 * elements), null with no attribute and none set. */
static JSValue aria_elements_get(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DValue *entry,
                                 const DMember *row)
{
    JSValue *items;
    size_t count;
    int status = aria_elements(dom, ctx, node, entry, row, &items, &count);
    if (status <= 0) {
        items_free(dom, ctx, items, count);
        return status < 0 ? JS_EXCEPTION : JS_NULL;
    }
    uint32_t at = D_ARIA_SLOTS + (row->rule.number >> 8);
    DValue *store = aria_store(ctx, entry, true);
    JSValue cached = store != NULL ? JS_GetPropertyUint32(ctx, store->value, at) : JS_EXCEPTION;
    if (JS_IsException(cached)) {
        items_free(dom, ctx, items, count);
        return JS_EXCEPTION;
    }
    int64_t length = -1;
    bool same = JS_IsArray(ctx, cached) > 0 && array_length(ctx, cached, &length) == 0 && length == (int64_t)count;
    for (size_t i = 0; same && i < count; i++) {
        JSValue one = JS_GetPropertyUint32(ctx, cached, (uint32_t)i);
        same = JS_IsObject(one) && JS_VALUE_GET_PTR(one) == JS_VALUE_GET_PTR(items[i]);
        JS_FreeValue(ctx, one);
    }
    if (same) {
        items_free(dom, ctx, items, count);
        return cached;
    }
    JS_FreeValue(ctx, cached);
    JSValue frozen = d_frozen_array(ctx, items, count);
    items_free(dom, ctx, items, count);
    if (JS_IsException(frozen) || aria_store_put(ctx, store, at, JS_DupValue(ctx, frozen)) < 0) {
        JS_FreeValue(ctx, frozen);
        return JS_EXCEPTION;
    }
    return frozen;
}

/* A set: null, or undefined, which WebIDL converts to null for a nullable
 * type, clears what was set and then removes the attribute, as HTML's
 * setter does: the removal's change steps alone would leave the slot when
 * there is no attribute in no namespace to remove; an element, or a
 * sequence of them, writes the attribute empty and is kept after it, since
 * the attribute's change is what clears the slot; kept by WeakRef, so the
 * reflection adds no hold of its own on an element. Anything else
 * is a TypeError, before anything changes. */
static JSValue aria_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, DValue *entry,
                        const DMember *row, JSValueConst value)
{
    unsigned slot = row->rule.number >> 8;
    if (JS_IsNull(value) || JS_IsUndefined(value)) {
        if (entry->more != NULL) entry->more->aria_cleared |= (uint8_t)(1u << slot);
        return set_text(dom, ctx, node, row->rule.attribute, NULL);
    }
    bool list = (row->rule.number & 0xFF) == S_ARIA_ELEMENTS;
    JSValue *items = NULL;
    size_t count = 0;
    if (list) {
        if (d_element_sequence(dom, ctx, value, D_SEQUENCE_MAX, &items, &count) < 0) return JS_EXCEPTION;
    } else if (element_of(dom, value) == NULL) {
        return JS_ThrowTypeError(ctx, "Expected an Element");
    }
    JSValue kept = list ? JS_NewArray(ctx) : JS_CallConstructor(ctx, dom->weak_ref[0]->value, 1, &value);
    /* A list keeps each element once, at its first place (Chrome 159, the
     * kit's ariascope capture); ids in the attribute are not so folded. */
    uint32_t held = 0;
    for (size_t i = 0; list && !JS_IsException(kept) && i < count; i++) {
        bool again = false;
        for (size_t j = 0; !again && j < i; j++) again = element_of(dom, items[j]) == element_of(dom, items[i]);
        if (again) continue;
        JSValue weak = JS_CallConstructor(ctx, dom->weak_ref[0]->value, 1, &items[i]);
        /* Defined, never assigned: an assignment asks Array.prototype,
         * where a page's index setter would take the reference. */
        if (JS_IsException(weak) || JS_DefinePropertyValueUint32(ctx, kept, held++, weak, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, kept);
            kept = JS_EXCEPTION;
        }
    }
    if (list) d_sequence_free(ctx, items, count);
    if (JS_IsException(kept)) return kept;
    DValue *store = aria_store(ctx, entry, true);
    JSValue written = store != NULL ? set_text(dom, ctx, node, row->rule.attribute, "") : JS_EXCEPTION;
    if (JS_IsException(written)) {
        JS_FreeValue(ctx, kept);
        return written;
    }
    if (aria_store_put(ctx, store, slot, kept) < 0) return JS_EXCEPTION;
    entry->more->aria_cleared &= (uint8_t)~(1u << slot);
    return JS_UNDEFINED;
}

/* ── Document's colours ─────────────────────────────────────────────── */

/* The body element when it is a body (and not a frameset), else NULL. */
static const os64_html_node_t *color_body(const os64_html_node_t *document)
{
    const os64_html_node_t *body = d_document_part(document, true);
    return body != NULL && html_is(body, OS64_HTML_TAG_BODY) ? body : NULL;
}

static JSValue color(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document, const char *name,
                     bool set, JSValueConst value)
{
    if (!set) {
        const os64_html_node_t *body = color_body(document);
        const os64_html_attr_t *attr = body != NULL ? os64_html_attr(body, name) : NULL;
        return JS_NewString(ctx, attr != NULL ? attr->value : "");
    }
    /* LegacyNullToEmptyString, converted before the tree is read. */
    DString text = {0};
    if (!JS_IsNull(value) && !d_string(dom, ctx, value, &text)) return JS_EXCEPTION;
    const os64_html_node_t *body = color_body(document);
    int64_t status = body != NULL ? d_set_attr(dom, body, name, text.data != NULL ? text.data : "", text.length,
                                               false)
                                  : OS64_HTML_OK;
    d_string_free(dom, &text);
    return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
}

/* ── The members ────────────────────────────────────────────────────── */

static JSValue steps(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValueConst self,
                     const DMember *row, bool set, JSValueConst value)
{
    (void)self;
    const char *name = row->rule.attribute;
    /* The receiver's own record: its wrapper is the receiver. */
    DValue *entry = d_find(dom, node);
    switch (row->rule.number & 0xFF) {
    case S_TRANSLATE:
        return set ? set_keyword(dom, ctx, node, name, value, "yes", "no")
                   : JS_NewBool(ctx, translate_enabled(node));
    case S_DRAGGABLE:
        return set ? set_keyword(dom, ctx, node, name, value, "true", "false") : JS_NewBool(ctx, draggable(node));
    case S_SPELLCHECK:
        return set ? set_keyword(dom, ctx, node, name, value, "true", "false")
                   : JS_NewBool(ctx, spellcheck_enabled(node));
    case S_AUTOCAPITALIZE:
        return set ? set_string(dom, ctx, node, name, value) : JS_NewString(ctx, autocapitalize_hint(node));
    case S_WRITING_SUGGESTIONS:
        return set ? set_string(dom, ctx, node, name, value)
                   : JS_NewString(ctx, writing_suggestions(node) ? "true" : "false");
    case S_AUTOCORRECT:
        return set ? set_keyword(dom, ctx, node, name, value, "on", "off") : JS_NewBool(ctx, autocorrect_on(node));
    case S_NONCE:
        return set ? nonce_set(ctx, entry, value) : nonce_get(ctx, node, entry);
    case S_ASYNC: {
        if (!set) return JS_NewBool(ctx, (node->binding & D_BINDING_FORCE_ASYNC) || os64_html_attr_ns(node, NULL, name));
        int on = JS_ToBool(ctx, value);
        if (on < 0) return JS_EXCEPTION;
        os64_html_set_binding(node, (uint8_t)(node->binding & ~D_BINDING_FORCE_ASYNC));
        return set_text(dom, ctx, node, name, on ? "" : NULL);
    }
    case S_COLOR: return color(dom, ctx, node, name, set, value);
    case S_CONTENT_EDITABLE:
        return set ? set_content_editable(dom, ctx, node, value) : JS_NewString(ctx, content_editable(node));
    /* No element is editable in yonder (MEMBERS.md difference 14). */
    case S_IS_CONTENT_EDITABLE: return JS_FALSE;
    case S_PART:
        /* [PutForwards=value]: assigning the list sets the attribute. */
        return set ? set_string(dom, ctx, node, name, value) : d_part_list(dom, ctx, node);
    case S_ARIA_ELEMENT:
        return set ? aria_set(dom, ctx, node, entry, row, value) : aria_element_get(dom, ctx, node, entry, row);
    case S_ARIA_ELEMENTS:
        return set ? aria_set(dom, ctx, node, entry, row, value) : aria_elements_get(dom, ctx, node, entry, row);
    default: return JS_UNDEFINED;
    }
}

/* An action of window.c's (d_element_action): the row's magic is its A_*.
 * focus() reads its FocusOptions there too (d_element_focus). */
static JSValue action(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node, int magic,
                      int argc, JSValueConst *argv)
{
    (void)self;
    if (magic == A_FOCUS) return d_element_focus(dom, ctx, node, argc, argv);
    return d_element_action(dom, ctx, node, magic);
}

/* F_NODE: the rows whose behaviour is a call or two into what libdom
 * already has. */
static JSValue node_member(os64_dom_t *dom, JSContext *ctx, JSValueConst self, const os64_html_node_t *node,
                           int magic, int argc, JSValueConst *argv)
{
    (void)self;
    switch (magic & 0xF) {
    case N_IMAGE_X: case N_IMAGE_Y: {
        // 0 with no box, as for a detached image or one not rendered.
        os64_dom_geometry_t box;
        if (dom->geometry == NULL) return JS_NewInt32(ctx, 0);
        if (d_geometry_read(dom, ctx, node, OS64_DOM_NEED_ALL, &box).is == D_OWNER_THROWN) return JS_EXCEPTION;
        return JS_NewInt32(ctx, !box.boxed ? 0 : magic == N_IMAGE_X ? box.layout_x : box.layout_y);
    }
    case N_ZOOM: return JS_NewFloat64(ctx, 1);
    case N_REGISTRY:
        return dom->custom != NULL && d_window_document(dom, node) ? d_custom_registry(dom, ctx) : JS_NULL;
    case N_WEBKIT_MATCHES:
        if (argc < 1) return JS_ThrowTypeError(ctx, "1 argument required, but only 0 present.");
        return d_selector_test(dom, ctx, node, argv[0], false);
    case N_TAG_NS: {
        if (argc < 2) return JS_ThrowTypeError(ctx, "2 arguments required.");
        // The namespace is a nullable DOMString, "" the same as null.
        DString ns = {0}, local = {0};
        bool no_ns = JS_IsNull(argv[0]) || JS_IsUndefined(argv[0]);
        if ((!no_ns && !d_string(dom, ctx, argv[0], &ns)) || !d_string(dom, ctx, argv[1], &local)) {
            d_string_free(dom, &ns);
            return JS_EXCEPTION;
        }
        JSValue result = d_collection_ns(dom, ctx, node, no_ns || ns.length == 0 ? NULL : ns.data,
                                         local.data != NULL ? local.data : "");
        d_string_free(dom, &ns);
        d_string_free(dom, &local);
        return result;
    }
    default: return d_namespace_lookup(dom, ctx, d_namespace_start(node), magic >> 4, argc, argv);
    }
}

/* Each family's behaviour, by F_*. */
static DMemberFamily *const kFamilies[] = {
    [F_ACTION] = action, [F_MOUSE] = d_mouse_member, [F_VIEW] = d_view_member,
    [F_VISIBILITY] = d_visibility_member, [F_IMAGE] = d_image_decode_member, [F_NODE] = node_member,
    [F_HTML] = d_html_member,
};

static JSValue member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    const DMember *row = &kMembers[magic & ~D_SET];
    /* A place no node is: an event's, whose brand check is its family's
     * record, and whose family is handed no node. */
    if (row->where == D_PLACE_MOUSE_EVENT) {
        if (!d_mouse_event_is(dom, self)) return JS_ThrowTypeError(ctx, "Illegal invocation");
        return kFamilies[row->family](dom, ctx, self, NULL, row->magic | (set ? D_SET : 0), argc, argv);
    }
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    os64_dom_t *owner = d_owner(dom, node);
    if (!implements(owner, node, row)) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (row->form != M_REFLECT)
        return kFamilies[row->family](owner, ctx, self, node, row->magic | (set ? D_SET : 0), argc, argv);
    JSValueConst value = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (row->rule.kind == K_STEPS) return steps(owner, ctx, node, self, row, set, value);
    if (set && row->null_removes && (JS_IsNull(value) || JS_IsUndefined(value)))
        return set_text(owner, ctx, node, row->rule.attribute, NULL);
    return set ? d_reflection_set(owner, ctx, node, &row->rule, value)
               : d_reflection_get(owner, ctx, node, &row->rule);
}

void d_members_made(const os64_html_node_t *made)
{
    for (const os64_html_node_t *at = made; at != NULL; at = d_made_walk_next(made, at))
        if (html_is(at, OS64_HTML_TAG_SCRIPT))
            os64_html_set_binding(at, (uint8_t)(at->binding | D_BINDING_FORCE_ASYNC |
                                                (at->binding & OS64_HTML_BINDING_CUT ? D_BINDING_STARTED : 0)));
}

void d_members_attr_changed(os64_dom_t *dom, const os64_html_node_t *node, const char *name)
{
    if (name == NULL || node->kind != OS64_HTML_ELEMENT) return;
    /* Most changes are to none of these: the first letter passes them by
     * before anything is looked up. */
    if (name[0] != 'a' && name[0] != 'n' && name[0] != 's') return;
    /* A connected script that has not started, given an address, is
     * prepared. An empty one is not looked at, nor is a removal. No script
     * runs here: the host takes a script that has a `src`. */
    if (os64_strcmp(name, "src") == 0) {
        const os64_html_attr_t *src = html_is(node, OS64_HTML_TAG_SCRIPT) ? os64_html_attr_ns(node, NULL, "src") : NULL;
        if (src != NULL && src->value[0] != '\0') (void)d_script_filled(dom, node);
        return;
    }
    if (os64_strcmp(name, "async") == 0) {
        if (html_is(node, OS64_HTML_TAG_SCRIPT))
            os64_html_set_binding(node, (uint8_t)(node->binding & ~D_BINDING_FORCE_ASYNC));
        return;
    }
    DValue *entry = d_find(dom, node);
    if (entry == NULL || entry->more == NULL) return;
    DValueMore *more = entry->more;
    if (os64_strcmp(name, "nonce") == 0) {
        d_free(entry->dom, more->nonce);
        more->nonce = NULL;
        more->nonce_set = false;
        return;
    }
    if (more->aria == NULL) return;
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++) {
        const DReflection *rule = &kMembers[i].rule;
        uint32_t steps = rule->number & 0xFF;
        if (rule->kind == K_STEPS && (steps == S_ARIA_ELEMENT || steps == S_ARIA_ELEMENTS) &&
            os64_strcmp(rule->attribute, name) == 0)
            more->aria_cleared |= (uint8_t)(1u << (rule->number >> 8));
    }
}

int d_members_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    /* The weak references' constructor and reader, before any page ran. */
    dom->weak_ref[0] = d_intrinsic(dom, ctx, global, "WeakRef");
    JSValue prototype = dom->weak_ref[0] != NULL ? JS_GetPropertyStr(ctx, dom->weak_ref[0]->value, "prototype")
                                                 : JS_EXCEPTION;
    if (JS_IsException(prototype)) return -1;
    dom->weak_ref[1] = d_intrinsic(dom, ctx, prototype, "deref");
    JS_FreeValue(ctx, prototype);
    if (dom->weak_ref[1] == NULL) return -1;
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++) {
        const DMember *row = &kMembers[i];
        const DValue *place = row->where == D_PLACE_MOUSE_EVENT ? dom->ui_prototypes[D_UI_MOUSE]
                            : row->where == D_PLACE_SHADOW_ROOT ? dom->shadow_root_proto
                            : dom->prototypes[row->where];
        if ((row->svg == NULL && place == NULL) || (row->shadow_trees && !dom->options.shadow_trees)) continue;
        JSValueConst target = row->svg != NULL ? d_name_only_prototype(dom, row->svg) : place->value;
        if (!JS_IsObject(target)) return -1;
        int made = row->form == M_METHOD
            ? d_method(dom, ctx, target, row->rule.property, member, row->argc, (int)i)
            : d_accessor(dom, ctx, target, row->rule.property, member, (int)i, !row->readonly);
        if (made < 0) return -1;
    }
    return 0;
}
