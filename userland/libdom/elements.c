#include "internal.h"

/* THE ELEMENT KINDS WHOSE MEMBERS ARE REFLECTIONS (0f's P6a;
 * INTERFACES_FORMS.md § P6).
 *
 * HTML gives these element kinds interfaces of their own whose members
 * are content attributes, read and set by HTML's reflection rules
 * (controls.c's engine, d_reflection_get and d_reflection_set). kRows is
 * those members, one row per member and interface, the WebIDL shape: a
 * row's one kind is its interface, so its accessor called on an element
 * of any other is a TypeError, as WebIDL's brand check is. Beside them, a
 * title's and a script's text (its child text: where a page sets a
 * script's code before connecting it, and reads a script's code to copy
 * it), an anchor's text (its descendants') and a body's
 * window-reflecting handlers,
 * which are window's (event.c's handler property answers window's for the
 * body). The table kinds' tree verbs (rows, cells, insertRow and the
 * rest) and a map's areas are not reflections; INTERFACES_FORMS.md § P6
 * tracks them.
 *
 * One row of the Modern Web table, naming nothing of window's: the
 * interfaces row (classic.c) names the interfaces. */

/* What a link's `as` reflects: the values Chrome 159 answers
 * (tools/members/chrome159_link_as.txt). HTML's list is longer, and a page
 * reads this to learn what a preload may be for (DIVERGENCES.md). The
 * loaders read the attribute, not this. */
static const char *const kLinkDestinations[] = {"fetch", "font", "image", "script", "style", "track", NULL};
static const char *const kScopes[] = {"row", "col", "rowgroup", "colgroup", NULL};
const char *const d_referrer_policies[] = {
    "", "no-referrer", "no-referrer-when-downgrade", "same-origin", "origin", "strict-origin",
    "origin-when-cross-origin", "strict-origin-when-cross-origin", "unsafe-url", NULL,
};

#define STRING(interface, property, attribute) \
    {property, attribute, K_STRING, D_KIND(interface), NULL, NULL, NULL, 0}
/* WebIDL's LegacyNullToEmptyString: the body's colors, the table's. */
#define NULL_EMPTY(interface, property, attribute) \
    {property, attribute, K_STRING_NULL_EMPTY, D_KIND(interface), NULL, NULL, NULL, 0}
#define BOOLEAN(interface, property, attribute) \
    {property, attribute, K_BOOLEAN, D_KIND(interface), NULL, NULL, NULL, 0}
#define NUMBER(interface, property, attribute, kind, number) \
    {property, attribute, kind, D_KIND(interface), NULL, NULL, NULL, number}

static const DReflection kRows[] = {
    STRING(D_PROTO_META, "name", "name"), STRING(D_PROTO_META, "httpEquiv", "http-equiv"),
    STRING(D_PROTO_META, "content", "content"), STRING(D_PROTO_META, "media", "media"),
    STRING(D_PROTO_META, "scheme", "scheme"),
    STRING(D_PROTO_STYLE, "media", "media"), STRING(D_PROTO_STYLE, "type", "type"),
    STRING(D_PROTO_IMAGE, "srcset", "srcset"), STRING(D_PROTO_IMAGE, "sizes", "sizes"),
    STRING(D_PROTO_SOURCE, "srcset", "srcset"), STRING(D_PROTO_SOURCE, "sizes", "sizes"),
    STRING(D_PROTO_SOURCE, "media", "media"), STRING(D_PROTO_SOURCE, "type", "type"),
    {"src", "src", K_URL, D_KIND(D_PROTO_SOURCE), NULL, NULL, NULL, 0},
    STRING(D_PROTO_LINK, "media", "media"), STRING(D_PROTO_LINK, "type", "type"),
    STRING(D_PROTO_LINK, "integrity", "integrity"),
    {"as", "as", K_ENUM, D_KIND(D_PROTO_LINK), kLinkDestinations, "", "", 0},
    {"referrerPolicy", "referrerpolicy", K_ENUM, D_KIND(D_PROTO_LINK), d_referrer_policies, "", "", 0},
    NUMBER(D_PROTO_CANVAS, "width", "width", K_UNSIGNED, 300),
    NUMBER(D_PROTO_CANVAS, "height", "height", K_UNSIGNED, 150),
    STRING(D_PROTO_TIME, "dateTime", "datetime"), STRING(D_PROTO_DATA, "value", "value"),
    {"cite", "cite", K_URL, D_KIND(D_PROTO_MOD), NULL, NULL, NULL, 0}, STRING(D_PROTO_MOD, "dateTime", "datetime"),
    {"cite", "cite", K_URL, D_KIND(D_PROTO_QUOTE), NULL, NULL, NULL, 0},
    BOOLEAN(D_PROTO_OLIST, "reversed", "reversed"), NUMBER(D_PROTO_OLIST, "start", "start", K_LONG, 1),
    STRING(D_PROTO_OLIST, "type", "type"), BOOLEAN(D_PROTO_OLIST, "compact", "compact"),
    BOOLEAN(D_PROTO_ULIST, "compact", "compact"), STRING(D_PROTO_ULIST, "type", "type"),
    NUMBER(D_PROTO_LI, "value", "value", K_LONG, 0), STRING(D_PROTO_LI, "type", "type"),
    BOOLEAN(D_PROTO_DLIST, "compact", "compact"), BOOLEAN(D_PROTO_DIRECTORY, "compact", "compact"),
    BOOLEAN(D_PROTO_MENU, "compact", "compact"),
    {"href", "href", K_BASE_URL, D_KIND(D_PROTO_BASE), NULL, NULL, NULL, 0}, STRING(D_PROTO_BASE, "target", "target"),
    STRING(D_PROTO_MAP, "name", "name"),
    STRING(D_PROTO_ANCHOR, "target", "target"), STRING(D_PROTO_ANCHOR, "download", "download"),
    STRING(D_PROTO_ANCHOR, "ping", "ping"), STRING(D_PROTO_ANCHOR, "hreflang", "hreflang"),
    STRING(D_PROTO_ANCHOR, "type", "type"),
    {"referrerPolicy", "referrerpolicy", K_ENUM, D_KIND(D_PROTO_ANCHOR), d_referrer_policies, "", "", 0},
    STRING(D_PROTO_ANCHOR, "coords", "coords"), STRING(D_PROTO_ANCHOR, "charset", "charset"),
    STRING(D_PROTO_ANCHOR, "name", "name"), STRING(D_PROTO_ANCHOR, "rev", "rev"),
    STRING(D_PROTO_ANCHOR, "shape", "shape"),
    {"href", "href", K_URL, D_KIND(D_PROTO_AREA), NULL, NULL, NULL, 0},
    STRING(D_PROTO_AREA, "alt", "alt"), STRING(D_PROTO_AREA, "coords", "coords"),
    STRING(D_PROTO_AREA, "shape", "shape"), STRING(D_PROTO_AREA, "target", "target"),
    STRING(D_PROTO_AREA, "download", "download"), STRING(D_PROTO_AREA, "ping", "ping"),
    STRING(D_PROTO_AREA, "rel", "rel"), STRING(D_PROTO_AREA, "hreflang", "hreflang"),
    STRING(D_PROTO_AREA, "type", "type"),
    {"referrerPolicy", "referrerpolicy", K_ENUM, D_KIND(D_PROTO_AREA), d_referrer_policies, "", "", 0},
    BOOLEAN(D_PROTO_AREA, "noHref", "nohref"),
    NULL_EMPTY(D_PROTO_BODY, "text", "text"), NULL_EMPTY(D_PROTO_BODY, "link", "link"),
    NULL_EMPTY(D_PROTO_BODY, "vLink", "vlink"), NULL_EMPTY(D_PROTO_BODY, "aLink", "alink"),
    NULL_EMPTY(D_PROTO_BODY, "bgColor", "bgcolor"), STRING(D_PROTO_BODY, "background", "background"),
    STRING(D_PROTO_TABLE, "align", "align"), STRING(D_PROTO_TABLE, "border", "border"),
    STRING(D_PROTO_TABLE, "frame", "frame"), STRING(D_PROTO_TABLE, "rules", "rules"),
    STRING(D_PROTO_TABLE, "summary", "summary"), STRING(D_PROTO_TABLE, "width", "width"),
    NULL_EMPTY(D_PROTO_TABLE, "bgColor", "bgcolor"), NULL_EMPTY(D_PROTO_TABLE, "cellPadding", "cellpadding"),
    NULL_EMPTY(D_PROTO_TABLE, "cellSpacing", "cellspacing"),
    STRING(D_PROTO_TABLE_CAPTION, "align", "align"),
    NUMBER(D_PROTO_TABLE_COL, "span", "span", K_SPAN, 1), STRING(D_PROTO_TABLE_COL, "align", "align"),
    STRING(D_PROTO_TABLE_COL, "ch", "char"), STRING(D_PROTO_TABLE_COL, "chOff", "charoff"),
    STRING(D_PROTO_TABLE_COL, "vAlign", "valign"), STRING(D_PROTO_TABLE_COL, "width", "width"),
    STRING(D_PROTO_TABLE_SECTION, "align", "align"), STRING(D_PROTO_TABLE_SECTION, "ch", "char"),
    STRING(D_PROTO_TABLE_SECTION, "chOff", "charoff"), STRING(D_PROTO_TABLE_SECTION, "vAlign", "valign"),
    STRING(D_PROTO_TABLE_ROW, "align", "align"), STRING(D_PROTO_TABLE_ROW, "ch", "char"),
    STRING(D_PROTO_TABLE_ROW, "chOff", "charoff"), STRING(D_PROTO_TABLE_ROW, "vAlign", "valign"),
    NULL_EMPTY(D_PROTO_TABLE_ROW, "bgColor", "bgcolor"),
    NUMBER(D_PROTO_TABLE_CELL, "colSpan", "colspan", K_SPAN, 1),
    NUMBER(D_PROTO_TABLE_CELL, "rowSpan", "rowspan", K_ROW_SPAN, 1),
    STRING(D_PROTO_TABLE_CELL, "headers", "headers"),
    {"scope", "scope", K_ENUM, D_KIND(D_PROTO_TABLE_CELL), kScopes, "", "", 0},
    STRING(D_PROTO_TABLE_CELL, "abbr", "abbr"), STRING(D_PROTO_TABLE_CELL, "align", "align"),
    STRING(D_PROTO_TABLE_CELL, "axis", "axis"), STRING(D_PROTO_TABLE_CELL, "height", "height"),
    STRING(D_PROTO_TABLE_CELL, "width", "width"), STRING(D_PROTO_TABLE_CELL, "ch", "char"),
    STRING(D_PROTO_TABLE_CELL, "chOff", "charoff"), BOOLEAN(D_PROTO_TABLE_CELL, "noWrap", "nowrap"),
    STRING(D_PROTO_TABLE_CELL, "vAlign", "valign"), NULL_EMPTY(D_PROTO_TABLE_CELL, "bgColor", "bgcolor"),
    /* Obsolete, and still read. */
    STRING(D_PROTO_DIV, "align", "align"), STRING(D_PROTO_PARAGRAPH, "align", "align"),
    STRING(D_PROTO_HEADING, "align", "align"),
    STRING(D_PROTO_HR, "align", "align"), STRING(D_PROTO_HR, "color", "color"),
    BOOLEAN(D_PROTO_HR, "noShade", "noshade"), STRING(D_PROTO_HR, "size", "size"),
    STRING(D_PROTO_HR, "width", "width"),
    NUMBER(D_PROTO_PRE, "width", "width", K_LONG, 0), STRING(D_PROTO_BR, "clear", "clear"),
    NULL_EMPTY(D_PROTO_FONT, "color", "color"), STRING(D_PROTO_FONT, "face", "face"),
    STRING(D_PROTO_FONT, "size", "size"), STRING(D_PROTO_HTML, "version", "version"),
};

/* The members that are no plain reflection, numbered after the rows. */
enum { E_TITLE_TEXT = 256, E_LINK_CORS, E_ANCHOR_TEXT, E_SCRIPT_TEXT, E_SCRIPT_CONTENT, E_SCRIPT_INNER };
_Static_assert(sizeof(kRows) / sizeof(kRows[0]) < E_TITLE_TEXT, "the rows are numbered below E_TITLE_TEXT");

static JSValue element_member(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, this_value);
    if (node == NULL) return JS_EXCEPTION;
    dom = d_owner(dom, node);
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    JSValueConst value = argc > 0 ? argv[0] : JS_UNDEFINED;
    d_kinds_t own = magic == E_TITLE_TEXT ? D_KIND(D_PROTO_TITLE)
                   : magic == E_LINK_CORS ? D_KIND(D_PROTO_LINK)
                   : magic == E_ANCHOR_TEXT ? D_KIND(D_PROTO_ANCHOR)
                   : magic >= E_SCRIPT_TEXT ? D_KIND(D_PROTO_SCRIPT) : kRows[magic].on;
    if (D_KIND(d_node_kind(node)) != own) return JS_ThrowTypeError(ctx, "Illegal invocation");
    if (magic == E_LINK_CORS) {
        if (!set) {
            const os64_html_attr_t *cors = os64_html_attr(node, "crossorigin");
            return cors == NULL ? JS_NULL : JS_NewString(ctx,
                os64_streq_nocase(cors->value, "use-credentials") ? "use-credentials" : "anonymous");
        }
        // A DOMString?: undefined converts to null, which removes it.
        if (JS_IsNull(value) || JS_IsUndefined(value)) {
            int64_t status = d_set_attr(dom, node, "crossorigin", NULL, 0, true);
            return status == OS64_HTML_OK ? JS_UNDEFINED : d_page_error(ctx, status);
        }
        size_t n;
        const char *text = JS_ToCStringLen(ctx, &n, value);
        if (text == NULL) return JS_EXCEPTION;
        int64_t status = d_set_attr(dom, node, "crossorigin", text, n, false);
        JS_FreeCString(ctx, text);
        return status == OS64_HTML_OK ? JS_UNDEFINED : d_page_error(ctx, status);
    }
    if (magic == E_SCRIPT_INNER)
        return d_rendered_text_member(dom, ctx, node, D_RENDERED_SCRIPT, set, value);
    if (magic < E_TITLE_TEXT)
        return set ? d_reflection_set(dom, ctx, node, &kRows[magic], value)
                   : d_reflection_get(dom, ctx, node, &kRows[magic]);
    /* A title's and a script's text is its child text, an anchor's its
     * descendants' (textContent's answer). */
    if (!set)
        return magic == E_ANCHOR_TEXT || magic == E_SCRIPT_CONTENT ? d_content_get(dom, ctx, node, D_TEXT_CONTENT)
                                                                   : d_child_text(dom, ctx, node);
    /* String replace all: textContent's setter, with the value a string
     * first (null is "null" here, and "" for textContent). A script's two
     * are Trusted Types sinks (TRUSTED_TYPES.md § 3.1, rows 13 and 14). */
    bool script = magic == E_SCRIPT_TEXT || magic == E_SCRIPT_CONTENT;
    JSValue given = !script ? JS_DupValue(ctx, value)
        : d_trusted_text(d_owner(dom, node), ctx, value, D_TRUSTED_SCRIPT, magic == E_SCRIPT_TEXT
                         ? D_SINK_OF("HTMLScriptElement", "text", D_SINK_SET, D_EMPTY_NONE)
                         : D_SINK_OF("HTMLScriptElement", "textContent", D_SINK_SET, D_EMPTY_NULLISH));
    if (JS_IsException(given)) return given;
    bool empty = magic == E_SCRIPT_CONTENT && (JS_IsNull(given) || JS_IsUndefined(given));
    JSValue text = empty ? JS_NewString(ctx, "") : JS_ToString(ctx, given);
    JS_FreeValue(ctx, given);
    if (JS_IsException(text)) return text;
    JSValue result = d_content_set(dom, ctx, node, script ? D_SCRIPT_CONTENT : D_TEXT_CONTENT, text);
    JS_FreeValue(ctx, text);
    return result;
}

int d_elements_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    (void)global;
    for (int kind = 0; kind < D_PROTO_COUNT; kind++) {
        JSValueConst prototype = dom->prototypes[kind]->value;
        for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); i++)
            if (kRows[i].on == D_KIND(kind) &&
                d_accessor(dom, ctx, prototype, kRows[i].property, element_member, (int)i, true) < 0)
                return -1;
    }
    if (d_accessor(dom, ctx, dom->prototypes[D_PROTO_TITLE]->value, "text", element_member, E_TITLE_TEXT, true) <
        0)
        return -1;
    if (d_accessor(dom, ctx, dom->prototypes[D_PROTO_ANCHOR]->value, "text", element_member, E_ANCHOR_TEXT,
                   true) < 0)
        return -1;
    /* A script's textContent and innerText are its own, and its sinks: the
     * ones it would inherit check nothing. */
    static const struct { const char *name; int magic; } kScript[] = {
        {"text", E_SCRIPT_TEXT}, {"textContent", E_SCRIPT_CONTENT}, {"innerText", E_SCRIPT_INNER}};
    for (size_t i = 0; i < sizeof(kScript) / sizeof(kScript[0]); i++)
        if (d_accessor(dom, ctx, dom->prototypes[D_PROTO_SCRIPT]->value, kScript[i].name, element_member,
                       kScript[i].magic, true) < 0)
            return -1;
    /* A body's WindowEventHandlers are event.c's, with window's. */
    return d_accessor(dom, ctx, dom->prototypes[D_PROTO_LINK]->value, "crossOrigin", element_member,
                      E_LINK_CORS, true) < 0 ? -1 : 0;
}
