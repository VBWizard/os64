#include "internal.h"

/* THE PAGE'S STYLE SHEETS AS A SCRIPT SEES THEM (CSSOM § 6.1-6.3; HTML's
 * LinkStyle): `document.styleSheets`, a live StyleSheetList (collection.c,
 * D_QUERY_SHEETS) of the sheets the document names by libpage's rule
 * (os64_page_names_sheet, the one the cascade ranks by); each a
 * CSSStyleSheet, a `style` or `link`'s kept on the node's record until its
 * element's sheet is made again (rules.c Detaches it); and a `style`'s (an
 * SVG one's too) or `link`'s `sheet`.
 *
 * A sheet says what it is (type, href, ownerNode, title, disabled,
 * parentStyleSheet, ownerRule) here; what it holds, its rules and its
 * disabled flag, is rules.c's. It has no media list. A page
 * that loads late CSS counts document.styleSheets to see its sheet arrive
 * and finds it by its ownerNode. DEBTS.md lists the rest.
 *
 * `disabled` is three things. A sheet's is its flag. A `style`'s is its
 * sheet's flag, and no attribute (HTML § 4.2.6): with no sheet it reads
 * false, and setting it does nothing. A `link`'s reflects its attribute
 * (members.c), which decides whether the link has a sheet at all.
 * With the shadow surface on, CSSStyleSheet also constructs: a constructed
 * sheet, its replace and replaceSync, and adoption are adopted.c's.
 *
 * One row of the Modern Web table, naming StyleSheetList, StyleSheet and
 * CSSStyleSheet on window. */

static JSClassID sheet_slot;

enum { S_TYPE, S_HREF, S_OWNER_NODE, S_PARENT, S_OWNER_RULE, S_TITLE, S_DISABLED, S_STYLE_SHEETS, S_SHEET,
       S_STYLE_DISABLED };

JSClassID d_sheet_class(void)
{
    return os64_js_class_id(&sheet_slot);
}

/* Whether `node` has a sheet now: it names one by libpage's rule and is
 * connected, a shadow tree's own `style` included. A sheet whose node does
 * not keeps its object, and says it has no owner. */
static bool associated(const os64_html_node_t *node)
{
    return os64_page_names_sheet(node) && d_connected(node);
}

/* A new sheet object is made in the binding and realm of the node's record,
 * as the node's style is, so a frame's sheet read from its parent is the
 * frame's CSSStyleSheet; its rules are heard by the binding whose document
 * holds the node now (rules.c's owned list). */
JSValue d_sheet(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    /* The node's record holds its sheet, so it needs one. */
    JSValue held;
    DValue *owner = d_wrap_record(dom, ctx, node, &held);
    if (owner == NULL) return JS_EXCEPTION;
    JSValue result = JS_EXCEPTION;
    if (d_more_peek(owner)->sheet != NULL) {
        result = JS_DupValue(ctx, d_more_peek(owner)->sheet->value);
        JS_FreeValue(ctx, held);
        return result;
    }
    os64_dom_t *home = owner->dom->sheet_prototype != NULL ? owner->dom : dom;
    JSContext *home_ctx = ctx;
    if (home != dom) {
        os64_js_outcome_t outcome;
        home_ctx = os64_js_realm_context(home->realm, OS64_JS_ABI_ID, &outcome);
    }
    os64_dom_t *hearer = d_owner(dom, node);
    if (hearer == NULL) hearer = home;
    DValueMore *more = home_ctx != NULL ? d_more(home, ctx, owner) : NULL;
    struct DSheetRules *rules = more != NULL && d_sheet_owned_room(hearer) ? d_sheet_rules_make(home, node) : NULL;
    if (home_ctx == NULL) {
        JS_ThrowTypeError(ctx, "The sheet's realm is gone");
    } else if (more != NULL && rules == NULL) {
        d_error(ctx, "QuotaExceededError", "DOM sheet quota exceeded");
    } else if (rules != NULL) {
        JSValue object = JS_NewObjectClass(home_ctx, (int)os64_js_class_id(&sheet_slot));
        DValue *entry = d_retain(home, ctx, object);
        DValueMore *own = entry != NULL ? d_more(home, ctx, entry) : NULL;
        if (own != NULL) {
            own->rules = rules;
            rules = NULL;
            entry->target = node;
            os64_html_hold(home->document, node);
            d_view_keep(owner, entry);
            JS_SetOpaque(object, entry);
            more->sheet = entry;
            d_sheet_own(hearer, entry, node);
            result = JS_DupValue(ctx, object);
        } else if (entry != NULL) {
            d_unretain(home, ctx, entry);
        }
    }
    if (rules != NULL) d_free(home, rules);
    JS_FreeValue(ctx, held);
    return result;
}

/* A title as CSSOM keeps one: the attribute's value, null when it is
 * missing or empty. */
static JSValue title(JSContext *ctx, const os64_html_node_t *node)
{
    const os64_html_attr_t *attr = os64_html_attr(node, "title");
    return attr != NULL && attr->value[0] != '\0' ? JS_NewString(ctx, attr->value) : JS_NULL;
}

/* A linked sheet's address, resolved as the page resolves its `href`; the
 * attribute as written when it will not resolve. Null for a `style`'s. */
static JSValue href(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    const os64_html_attr_t *attr = node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_LINK
        ? os64_html_attr(node, "href") : NULL;
    if (attr == NULL) return JS_NULL;
    char *absolute = d_alloc(dom, OS64_DOM_URL_MAX);
    if (absolute == NULL) return d_error(ctx, "QuotaExceededError", "DOM address quota exceeded");
    JSValue result = os64_dom_resolve(dom->document, d_fallback_base(dom), attr->value, absolute, OS64_DOM_URL_MAX)
        ? JS_NewString(ctx, absolute) : JS_NewString(ctx, attr->value);
    d_free(dom, absolute);
    return result;
}

/* A `style` element, HTML's or SVG's. */
static bool style_element(const os64_html_node_t *node)
{
    if (node->kind != OS64_HTML_ELEMENT) return false;
    return node->ns == OS64_HTML_NS_HTML ? node->tag == OS64_HTML_TAG_STYLE
                                         : node->ns == OS64_HTML_NS_SVG && os64_streq(node->name, "style");
}

/* A `style`'s `disabled`, read, or set to argument 0. The flag is on the
 * sheet's object, so setting it makes the object; a style whose object no
 * script has asked for is enabled, and reading or clearing that makes
 * none. */
static JSValue style_disabled(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, bool set, int argc,
                              JSValueConst *argv)
{
    int disabled = set ? JS_ToBool(ctx, argc > 0 ? argv[0] : JS_UNDEFINED) : 0;
    if (disabled < 0) return JS_EXCEPTION;
    if (!associated(node)) return set ? JS_UNDEFINED : JS_FALSE;
    DValue *record = d_find(dom, node);
    DValue *sheet = record != NULL ? d_more_peek(record)->sheet : NULL;
    if (!set) return JS_NewBool(ctx, sheet != NULL && d_sheet_disabled(sheet));
    if (sheet == NULL && !disabled) return JS_UNDEFINED;
    JSValue object = d_sheet(dom, ctx, node);
    if (JS_IsException(object)) return object;
    int status = d_sheet_set_disabled(ctx, JS_GetOpaque(object, os64_js_class_id(&sheet_slot)), disabled != 0);
    JS_FreeValue(ctx, object);
    return status < 0 ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue sheet_member(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv, int magic,
                            JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    if (magic == S_STYLE_SHEETS || magic == S_SHEET || magic == S_STYLE_DISABLED) {
        const os64_html_node_t *node = d_node(dom, ctx, this_value);
        if (node == NULL) return JS_EXCEPTION;
        if (magic == S_STYLE_SHEETS) {
            if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Illegal invocation");
            return d_style_sheets(dom, ctx, node);
        }
        bool link = node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_LINK;
        if (!style_element(node) && (magic == S_STYLE_DISABLED || !link))
            return JS_ThrowTypeError(ctx, "Illegal invocation");
        if (magic == S_STYLE_DISABLED) return style_disabled(dom, ctx, node, set, argc, argv);
        /* LinkStyle's `sheet`: the node's, while it has one. */
        return associated(node) ? d_sheet(dom, ctx, node) : JS_NULL;
    }
    DValue *entry = JS_GetOpaque(this_value, os64_js_class_id(&sheet_slot));
    bool constructed = d_sheet_constructed(entry);
    if (!constructed && (entry == NULL || entry->target == NULL))
        return JS_ThrowTypeError(ctx, "Expected a CSSStyleSheet");
    if (magic == S_DISABLED) {
        if (!set) return JS_NewBool(ctx, d_sheet_disabled(entry));
        int disabled = JS_ToBool(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
        return disabled < 0 || d_sheet_set_disabled(ctx, entry, disabled != 0) < 0 ? JS_EXCEPTION : JS_UNDEFINED;
    }
    /* A constructed sheet (adopted.c): no owner, no address, no title. */
    if (constructed) return magic == S_TYPE ? JS_NewString(ctx, "text/css") : JS_NULL;
    const os64_html_node_t *node = entry->target;
    switch (magic) {
    case S_TYPE: return JS_NewString(ctx, "text/css");
    case S_HREF: return href(dom, ctx, node);
    case S_OWNER_NODE: return !d_sheet_detached(entry) && associated(node) ? d_wrap(dom, ctx, node) : JS_NULL;
    case S_TITLE: return title(ctx, node);
    default: return JS_NULL;    /* S_PARENT, S_OWNER_RULE: a top-level sheet's */
    }
}

int d_sheets_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSClassID id = os64_js_class_id(&sheet_slot);
    static const JSClassDef definition = {.class_name = "CSSStyleSheet", .finalizer = d_view_class_finalize,
                                          .gc_mark = d_sheet_class_mark};
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0) return -1;
    if (d_sheet_list_install(dom, ctx, global) < 0) return -1;
    /* StyleSheet.prototype, with every member a sheet has here, and
     * CSSStyleSheet.prototype over it. */
    JSValue base = JS_NewObject(ctx);
    if (JS_IsException(base)) return -1;
    DValue *kept = d_retain(dom, ctx, base);
    if (kept == NULL) return -1;
    static const struct { const char *name; int magic; } kMembers[] = {
        {"type", S_TYPE}, {"href", S_HREF}, {"ownerNode", S_OWNER_NODE}, {"parentStyleSheet", S_PARENT},
        {"title", S_TITLE}, {"disabled", S_DISABLED},
    };
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++)
        if (d_accessor(dom, ctx, base, kMembers[i].name, sheet_member, kMembers[i].magic,
                       kMembers[i].magic == S_DISABLED) < 0)
            return -1;
    JSValue sheet = JS_NewObjectProto(ctx, base);
    if (JS_IsException(sheet)) return -1;
    dom->sheet_prototype = d_retain(dom, ctx, sheet);
    if (dom->sheet_prototype == NULL ||
        d_accessor(dom, ctx, sheet, "ownerRule", sheet_member, S_OWNER_RULE, false) < 0)
        return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, sheet));
    JSValue parent = d_interface_new(ctx, "StyleSheet", 0, NULL, base, JS_UNDEFINED);
    if (JS_IsException(parent)) return -1;
    /* Constructible with the shadow surface, which adoption belongs to. */
    JSValue child = d_interface_new(ctx, "CSSStyleSheet", 0,
                                    dom->options.shadow_trees ? d_sheet_constructor : NULL, sheet, parent);
    if (JS_IsException(child)) {
        JS_FreeValue(ctx, parent);
        return -1;
    }
    if (JS_DefinePropertyValueStr(ctx, global, "StyleSheet", parent, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, child);
        return -1;
    }
    if (
        JS_DefinePropertyValueStr(ctx, global, "CSSStyleSheet", child, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        return -1;
    /* document.styleSheets, LinkStyle's `sheet` on a link and on both
     * styles, and a style's `disabled`. */
    if (d_accessor(dom, ctx, dom->prototypes[D_PROTO_DOCUMENT]->value, "styleSheets", sheet_member, S_STYLE_SHEETS,
                   false) < 0 ||
        d_accessor(dom, ctx, dom->prototypes[D_PROTO_LINK]->value, "sheet", sheet_member, S_SHEET, false) < 0)
        return -1;
    JSValueConst styles[] = {dom->prototypes[D_PROTO_STYLE]->value, d_name_only_prototype(dom, "SVGStyleElement")};
    for (size_t i = 0; i < sizeof(styles) / sizeof(styles[0]); i++)
        if (d_accessor(dom, ctx, styles[i], "disabled", sheet_member, S_STYLE_DISABLED, true) < 0 ||
            d_accessor(dom, ctx, styles[i], "sheet", sheet_member, S_SHEET, false) < 0)
            return -1;
    return 0;
}
