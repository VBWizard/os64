#include "internal.h"

static size_t bucket(const os64_html_node_t *node)
{
    uintptr_t key = (uintptr_t)node;
    key ^= key >> 17;
    key ^= key >> 9;
    return (key >> 3) % D_BUCKETS;
}

/* THE DOOR to a node's wrapper: every lookup of the record for a node goes
 * through here, and a dead record is no wrapper. */
DValue *d_find(os64_dom_t *dom, const os64_html_node_t *node)
{
    DValue **table = dom->cluster ? dom->cluster->buckets : dom->buckets;
    for (DValue *entry = table[bucket(node)]; entry != NULL; entry = entry->hash_next)
        if (entry->node == node && !entry->dead) return entry;
    return NULL;
}

void d_view_keep(const DValue *owner, DValue *view)
{
    view->holder = JS_VALUE_GET_PTR(JS_DupValueRT(owner->dom->engine, owner->value));
}

void d_view_mark(JSRuntime *rt, const DValue *view, JS_MarkFunc *mark)
{
    if (view != NULL && view->holder != NULL) JS_MarkValue(rt, JS_MKPTR(JS_TAG_OBJECT, view->holder), mark);
}

void d_view_release(JSRuntime *rt, DValue *view)
{
    if (view == NULL || view->holder == NULL) return;
    void *holder = view->holder;
    view->holder = NULL;
    JS_FreeValueRT(rt, JS_MKPTR(JS_TAG_OBJECT, holder));
}

void d_view_class_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    d_view_mark(rt, JS_GetOpaque(value, JS_GetClassID(value)), mark);
}

void d_view_class_finalize(JSRuntime *rt, JSValue value)
{
    d_view_release(rt, JS_GetOpaque(value, JS_GetClassID(value)));
    JS_SetOpaque(value, NULL);
}

static void mark_kept(JSRuntime *rt, const DValue *view, JS_MarkFunc *mark)
{
    if (view != NULL) JS_MarkValue(rt, view->value, mark);
}

static void mark_kept_query(JSRuntime *rt, const DQuery *query, JS_MarkFunc *mark)
{
    if (query != NULL && query->entry != NULL) JS_MarkValue(rt, query->entry->value, mark);
}

/* Each count the record owns: its listeners' callbacks, and the views it
 * keeps (VIEWS), its attached Attrs among them. */
void d_node_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    const DValue *entry = JS_GetOpaque(value, JS_GetClassID(value));
    if (entry == NULL) return;
    for (const DListener *listener = entry->listeners; listener != NULL; listener = listener->next)
        if (listener->engine) JS_MarkValue(rt, listener->callback, mark);
    mark_kept_query(rt, entry->child_nodes, mark);
    if (entry->attrs_attached) d_attrs_mark(rt, entry, mark);
    const DValueMore *more = entry->more;
    if (more == NULL) return;
    const DValue *const records[] = {
        more->style, more->class_list, more->rel_list, more->for_list, more->sandbox_list, more->part_list,
        more->dataset, more->attributes, more->aria, more->decodes,
        more->sheet, more->validity, more->files, more->implementation, more->canvas_object,
    };
    for (size_t i = 0; i < sizeof(records) / sizeof(records[0]); i++)
        mark_kept(rt, records[i], mark);
    const DQuery *const queries[] = {
        more->children, more->images, more->forms, more->links, more->scripts, more->elements, more->options,
        more->selected_options, more->labels, more->members, more->bodies, more->style_sheets, more->all,
    };
    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); i++)
        mark_kept_query(rt, queries[i], mark);
    for (const DQuery *query = more->radio_lists; query != NULL; query = query->radio_next)
        mark_kept_query(rt, query, mark);
    d_adopted_mark(rt, more, mark);
}

JSValue d_holder_take(os64_dom_t *dom, const os64_html_node_t *node)
{
    /* A closed binding's records are freed after its engine is gone, so
     * they take no engine value; in a cluster, neither may a wrapper be
     * made on a member that has closed, whose drain has passed. */
    if (node == NULL || dom->closed) return JS_UNDEFINED;
    if (dom->cluster) {
        uint8_t slot = os64_html_node_creation_realm(node);
        if (slot >= dom->cluster->count || dom->cluster->members[slot]->closed) return JS_UNDEFINED;
    }
    JSContext *ctx = os64_js_query_realm_context(&dom->query, dom->realm);
    if (ctx == NULL) return JS_UNDEFINED;
    JSValue wrapper = d_wrap(dom, ctx, node);
    if (!JS_IsException(wrapper)) return wrapper;
    JS_FreeValue(ctx, JS_GetException(ctx));
    return JS_UNDEFINED;
}

DValue *d_wrap_record(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, JSValue *held)
{
    *held = d_wrap(dom, ctx, node);
    if (JS_IsException(*held)) return NULL;
    DValue *entry = JS_GetOpaque(*held, dom->node_class);
    if (entry == NULL) {
        JS_FreeValue(ctx, *held);
        *held = JS_UNDEFINED;
        JS_ThrowTypeError(ctx, "Missing node wrapper");
    }
    return entry;
}

os64_dom_t *d_owner(os64_dom_t *dom, const os64_html_node_t *node)
{
    if (!dom->cluster || !node) return dom;
    os64_html_document_t *document = os64_html_node_owner(node);
    for (size_t i = 0; i < dom->cluster->count; ++i)
        if (dom->cluster->members[i]->document == document) return dom->cluster->members[i];
    return NULL;
}

bool d_same_cluster(const os64_dom_t *a, const os64_dom_t *b)
{
    return a && b && (a == b || (a->cluster && a->cluster == b->cluster));
}

os64_dom_t *d_creation_owner(os64_dom_t *dom, const os64_html_node_t *node)
{
    return dom->cluster ? dom->cluster->members[os64_html_node_creation_realm(node)] : dom;
}

/* HTML's element interface for a tag libhtml names (§ 3.2.3.1), as the
 * binding's kinds; 0 (Node's, which no element is) for HTMLElement's,
 * whether HTML gives the name that interface or one the binding does not
 * have. The obsolete names HTML gives HTMLUnknownElement are UNKNOWN, and
 * so are menuitem, and math and svg in HTML's namespace, which HTML gives
 * no interface and which are no custom element names. */
static const uint8_t kTagKinds[OS64_HTML_TAG_COUNT] = {
    [OS64_HTML_TAG_INPUT] = D_PROTO_INPUT, [OS64_HTML_TAG_TEXTAREA] = D_PROTO_TEXTAREA,
    [OS64_HTML_TAG_SELECT] = D_PROTO_SELECT, [OS64_HTML_TAG_BUTTON] = D_PROTO_BUTTON,
    [OS64_HTML_TAG_FORM] = D_PROTO_FORM, [OS64_HTML_TAG_IMG] = D_PROTO_IMAGE,
    [OS64_HTML_TAG_SOURCE] = D_PROTO_SOURCE, [OS64_HTML_TAG_AUDIO] = D_PROTO_AUDIO,
    [OS64_HTML_TAG_VIDEO] = D_PROTO_VIDEO,
    [OS64_HTML_TAG_SCRIPT] = D_PROTO_SCRIPT, [OS64_HTML_TAG_A] = D_PROTO_ANCHOR,
    [OS64_HTML_TAG_LINK] = D_PROTO_LINK, [OS64_HTML_TAG_IFRAME] = D_PROTO_IFRAME,
    [OS64_HTML_TAG_OBJECT] = D_PROTO_OBJECT, [OS64_HTML_TAG_EMBED] = D_PROTO_EMBED,
    [OS64_HTML_TAG_FRAME] = D_PROTO_FRAME, [OS64_HTML_TAG_FRAMESET] = D_PROTO_FRAMESET,
    [OS64_HTML_TAG_OPTION] = D_PROTO_OPTION, [OS64_HTML_TAG_OPTGROUP] = D_PROTO_OPTGROUP,
    [OS64_HTML_TAG_TEMPLATE] = D_PROTO_TEMPLATE, [OS64_HTML_TAG_LABEL] = D_PROTO_LABEL,
    [OS64_HTML_TAG_FIELDSET] = D_PROTO_FIELDSET, [OS64_HTML_TAG_LEGEND] = D_PROTO_LEGEND,
    [OS64_HTML_TAG_OUTPUT] = D_PROTO_OUTPUT, [OS64_HTML_TAG_STYLE] = D_PROTO_STYLE,
    [OS64_HTML_TAG_META] = D_PROTO_META, [OS64_HTML_TAG_CANVAS] = D_PROTO_CANVAS,
    [OS64_HTML_TAG_TIME] = D_PROTO_TIME, [OS64_HTML_TAG_DIV] = D_PROTO_DIV, [OS64_HTML_TAG_BODY] = D_PROTO_BODY,
    [OS64_HTML_TAG_OL] = D_PROTO_OLIST, [OS64_HTML_TAG_UL] = D_PROTO_ULIST, [OS64_HTML_TAG_DL] = D_PROTO_DLIST,
    [OS64_HTML_TAG_LI] = D_PROTO_LI, [OS64_HTML_TAG_HEAD] = D_PROTO_HEAD, [OS64_HTML_TAG_DATA] = D_PROTO_DATA,
    [OS64_HTML_TAG_AREA] = D_PROTO_AREA, [OS64_HTML_TAG_BASE] = D_PROTO_BASE, [OS64_HTML_TAG_MAP] = D_PROTO_MAP,
    [OS64_HTML_TAG_INS] = D_PROTO_MOD, [OS64_HTML_TAG_DEL] = D_PROTO_MOD,
    [OS64_HTML_TAG_Q] = D_PROTO_QUOTE, [OS64_HTML_TAG_BLOCKQUOTE] = D_PROTO_QUOTE,
    [OS64_HTML_TAG_TD] = D_PROTO_TABLE_CELL, [OS64_HTML_TAG_TH] = D_PROTO_TABLE_CELL,
    [OS64_HTML_TAG_COL] = D_PROTO_TABLE_COL, [OS64_HTML_TAG_COLGROUP] = D_PROTO_TABLE_COL,
    [OS64_HTML_TAG_TABLE] = D_PROTO_TABLE, [OS64_HTML_TAG_TR] = D_PROTO_TABLE_ROW,
    [OS64_HTML_TAG_THEAD] = D_PROTO_TABLE_SECTION, [OS64_HTML_TAG_TBODY] = D_PROTO_TABLE_SECTION,
    [OS64_HTML_TAG_TFOOT] = D_PROTO_TABLE_SECTION, [OS64_HTML_TAG_CAPTION] = D_PROTO_TABLE_CAPTION,
    [OS64_HTML_TAG_BR] = D_PROTO_BR, [OS64_HTML_TAG_DIR] = D_PROTO_DIRECTORY, [OS64_HTML_TAG_FONT] = D_PROTO_FONT,
    [OS64_HTML_TAG_HR] = D_PROTO_HR, [OS64_HTML_TAG_H1] = D_PROTO_HEADING, [OS64_HTML_TAG_H2] = D_PROTO_HEADING,
    [OS64_HTML_TAG_H3] = D_PROTO_HEADING, [OS64_HTML_TAG_H4] = D_PROTO_HEADING, [OS64_HTML_TAG_H5] = D_PROTO_HEADING,
    [OS64_HTML_TAG_H6] = D_PROTO_HEADING, [OS64_HTML_TAG_HTML] = D_PROTO_HTML, [OS64_HTML_TAG_MENU] = D_PROTO_MENU,
    [OS64_HTML_TAG_P] = D_PROTO_PARAGRAPH, [OS64_HTML_TAG_PRE] = D_PROTO_PRE, [OS64_HTML_TAG_LISTING] = D_PROTO_PRE,
    [OS64_HTML_TAG_XMP] = D_PROTO_PRE, [OS64_HTML_TAG_SPAN] = D_PROTO_SPAN, [OS64_HTML_TAG_TITLE] = D_PROTO_TITLE,
    [OS64_HTML_TAG_APPLET] = D_PROTO_UNKNOWN, [OS64_HTML_TAG_BGSOUND] = D_PROTO_UNKNOWN,
    [OS64_HTML_TAG_ISINDEX] = D_PROTO_UNKNOWN, [OS64_HTML_TAG_KEYGEN] = D_PROTO_UNKNOWN,
    [OS64_HTML_TAG_MENUITEM] = D_PROTO_UNKNOWN, [OS64_HTML_TAG_MATH] = D_PROTO_UNKNOWN,
    [OS64_HTML_TAG_SVG] = D_PROTO_UNKNOWN,
};

int d_node_kind(const os64_html_node_t *node)
{
    if (node->kind == OS64_HTML_DOCUMENT) return D_PROTO_DOCUMENT;
    if (node->kind == OS64_HTML_FRAGMENT) return D_PROTO_FRAGMENT;
    if (node->kind == OS64_HTML_TEXT) return D_PROTO_TEXT;
    if (node->kind == OS64_HTML_COMMENT) return D_PROTO_COMMENT;
    if (node->kind == OS64_HTML_DOCTYPE) return D_PROTO_DOCTYPE;
    if (node->kind != OS64_HTML_ELEMENT) return D_PROTO_NODE;
    if (node->ns == OS64_HTML_NS_HTML) {
        /* A name libhtml does not know is HTML's to judge: a custom
         * element's is HTMLElement's, any other HTMLUnknownElement's. One
         * whose constructor failed is HTMLUnknownElement's too, which is
         * what createElement answers then; an upgrade that fails leaves
         * the wrapper it already had, since this is asked only when a
         * wrapper is first made. */
        if (node->tag == OS64_HTML_TAG_UNKNOWN)
            return os64_html_custom_name(node->name) && node->ce != OS64_HTML_CE_FAILED
                ? D_PROTO_HTML_ELEMENT : D_PROTO_UNKNOWN;
        int kind = node->tag < OS64_HTML_TAG_COUNT ? kTagKinds[node->tag] : 0;
        return kind != 0 ? kind : D_PROTO_HTML_ELEMENT;
    }
    if (node->ns == OS64_HTML_NS_SVG) return D_PROTO_SVG;
    if (node->ns == OS64_HTML_NS_MATHML) return D_PROTO_MATHML;
    return D_PROTO_ELEMENT;
}

/* A wrapper for a node of `node`'s kind, not yet attached: its prototype is
 * the kind's as d_node_prototype refines it (a shadow root's, a slot's,
 * SVG's), or `prototype` when that is an object (a constructor's
 * new.target's, d_wrap_constructed). */
static DValue *wrapper_prepare(os64_dom_t *dom, JSContext *ctx,
                                const os64_html_node_t *node, JSValueConst prototype)
{
    DValue *entry = d_alloc_kind(dom, sizeof(*entry), OS64_DOM_MEM_WRAPPER);
    if (entry == NULL) { d_error(ctx, "QuotaExceededError", "DOM wrapper quota exceeded"); return NULL; }
    /* An image's room on `images`, so wrapper_attach cannot fail. */
    if (node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_IMG &&
        !d_turn_list_room(dom, &dom->images, dom->nimages, &dom->images_cap, dom->nimages + 1)) {
        d_free(dom, entry);
        d_error(ctx, "QuotaExceededError", "DOM wrapper quota exceeded");
        return NULL;
    }
    JSValue value = JS_NewObjectProtoClass(ctx, JS_IsObject(prototype) ? prototype :
        d_node_prototype(dom, node), dom->node_class);
    if (JS_IsException(value)) { d_free(dom, entry); return NULL; }
    entry->value = value;
    entry->next = dom->values;
    dom->values = entry;
    dom->retained++;
    return entry;
}

static JSValue wrapper_attach(os64_dom_t *dom, JSContext *ctx, DValue *entry,
                                const os64_html_node_t *node)
{
    entry->dom = dom;
    JS_SetOpaque(entry->value, entry);
    entry->node = node;
    os64_html_hold(dom->document, node);
    size_t slot = bucket(node);
    DValue **table = dom->cluster ? dom->cluster->buckets : dom->buckets;
    entry->hash_next = table[slot];
    table[slot] = entry;
    if (node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_IMG) {
        dom->images[dom->nimages++] = entry;
        d_images_moved(dom);
    }
    return JS_DupValue(ctx, entry->value);
}

JSValue d_node_clone(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node, bool deep,
                     const os64_html_node_t *document)
{
    dom = d_owner(dom, document);
    int64_t status;
    DValue *entry = wrapper_prepare(dom, ctx, node, JS_UNDEFINED);
    if (entry == NULL) return JS_EXCEPTION;
    os64_dom_t *source = d_owner(dom, node);
    os64_html_node_t *copy = os64_page_node_import(dom->state, source->state, node, deep, &status);
    /* HTML's cloning steps carry a script's ALREADY STARTED to its copy;
     * every script of the copy is one a script made (FORCE ASYNC). */
    if (copy != NULL) d_script_made(dom, copy);
    if (copy != NULL && d_script_copy_marks(dom, node, copy) >= 0 &&
        (status = d_made_in(dom, copy, document)) == OS64_HTML_OK) {
        JSValue made = wrapper_attach(dom, ctx, entry, copy);
        /* And each element's [[CryptographicNonce]] to its copy's. */
        if (!JS_IsException(made) && d_members_cloned(dom, ctx, node, copy) < 0) {
            JS_FreeValue(ctx, made);
            return JS_EXCEPTION;
        }
        /* [CEReactions]: the copy's elements with a definition come back
         * upgraded (custom.c), which asks the document just recorded. */
        if (d_custom_upgrade_new(dom, ctx, copy) < 0) {
            JS_FreeValue(ctx, made);
            return JS_EXCEPTION;
        }
        /* A clonable host's copy has its own slots' first assignment to
         * report, and no change the dispatcher saw made them. */
        d_slots_changed(dom);
        return made;
    }
    if (copy != NULL) status = OS64_HTML_NO_MEMORY;
    d_unretain(dom, ctx, entry);
    return d_html_error(ctx, status);
}

JSValue d_wrap(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    return d_wrap_constructed(dom, ctx, node, JS_UNDEFINED);
}

JSValue d_wrap_constructed(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                           JSValueConst prototype)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    if (node == NULL) return JS_NULL;
    DValue *entry = d_find(dom, node);
    if (entry != NULL) return JS_DupValue(ctx, entry->value);
    if (dom->cluster) {
        if (!os64_html_same_group(dom->document, os64_html_node_owner(node)))
            return JS_ThrowTypeError(ctx, "Node is not a member of this cluster");
        uint8_t slot = os64_html_node_creation_realm(node);
        if (slot >= dom->cluster->count)
            return d_error(ctx, "InvalidStateError", "Node creation realm is unavailable");
        dom = dom->cluster->members[slot];
        ctx = os64_js_query_realm_context(&dom->query, dom->realm);
        if (!ctx) return JS_EXCEPTION;
    }
    entry = wrapper_prepare(dom, ctx, node, prototype);
    return entry != NULL ? wrapper_attach(dom, ctx, entry, node) : JS_EXCEPTION;
}

const os64_html_node_t *d_node(os64_dom_t *dom, JSContext *ctx, JSValueConst value)
{
    DValue *entry = JS_GetOpaque(value, dom->node_class);
    const os64_html_node_t *node = entry != NULL ? entry->node : NULL;
    if (node == NULL && d_is_attr(dom, value)) {
        JS_ThrowTypeError(ctx, "An Attr is a Node with no place in the tree");
        return NULL;
    }
    if (node == NULL || (entry->dom != dom &&
        (!dom->cluster || entry->dom->cluster != dom->cluster))) {
        JS_ThrowTypeError(ctx, "Expected a node from this binding cluster");
        return NULL;
    }
    return node;
}

/* HTML's adopting steps as the binding keeps them (DOM § 4.2.3, adopt):
 * the images answer to another binding, which a provider's answers for
 * either document need not show, the decodes their old binding kept are
 * rejected, and each custom element is owed an adoptedCallback. */
void d_documents_adopted(os64_dom_t *dom, const os64_html_node_t *root, const os64_html_node_t *from,
                         const os64_html_node_t *to)
{
    os64_dom_t *was = d_owner(dom, from);
    d_images_moved(dom);
    if (was != NULL && was != dom) d_images_moved(was);
    d_image_decodes_adopted(was, root);
    d_custom_adopted(dom, root, from, to);
}
int64_t d_insert(os64_dom_t *dom, os64_html_node_t *parent, os64_html_node_t *node,
                  os64_html_node_t *before)
{
    dom = d_owner(dom, parent);
    d_ranges_sweep(dom);
    DNativeVerb verb;
    d_verb_begin(dom, &verb);
    int64_t status = os64_page_node_insert(dom->state, parent, node, before);
    d_verb_end(dom, &verb);
    return status;
}
int64_t d_remove(os64_dom_t *dom, os64_html_node_t *node)
{
    dom = d_owner(dom, node);
    d_ranges_sweep(dom);
    return os64_page_node_remove(d_owner(dom, node)->state, node);
}
int64_t d_replace(os64_dom_t *dom, os64_html_node_t *parent, os64_html_node_t *node,
                   os64_html_node_t *old)
{
    dom = d_owner(dom, parent);
    d_ranges_sweep(dom);
    DNativeVerb verb;
    d_verb_begin(dom, &verb);
    int64_t status = os64_page_node_replace(dom->state, parent, node, old);
    d_verb_end(dom, &verb);
    return status;
}

/* A tree change a script asked for: D_APPEND/D_INSERT put `child` under
 * `parent` before `other` (NULL: last), D_REPLACE puts it where `other` is,
 * D_REPLACE_CHILDREN puts it (or nothing, when NULL) in place of all
 * `parent`'s children, D_REMOVE takes it out. What the move may connect is
 * found before it, while a fragment still holds its children: the scripts,
 * when the host takes them, and the iframes, when the cluster has frames.
 * A `parent` that is a script still waiting to run (d_script_waiting) is
 * prepared by what goes into it, and first. After the move each is turned
 * in that order, then the tree's (d_connected_run): a script handed to the
 * host, which may run it at once, inside the verb; an iframe owed its
 * birth load hears it there. 0, or -1 with the exception thrown: the
 * verb's own failure, or a sticky one a script or listener run inside it
 * left pending, which is kept as it is. */
int d_tree_change(os64_dom_t *dom, JSContext *ctx, int op, const os64_html_node_t *parent,
            const os64_html_node_t *child, const os64_html_node_t *other)
{
    dom = d_owner(dom, op == D_REMOVE ? child : parent);
    const os64_html_node_t *few[8], **connects = few;
    size_t found = 0;
    bool scripts = dom->options.script_connected != NULL;
    bool iframes = dom->cluster != NULL && dom->cluster->frame_wanted != NULL;
    if (op != D_REMOVE && child != NULL && (scripts || iframes)) {
        size_t own = scripts && (child->kind != OS64_HTML_FRAGMENT || child->first_child != NULL) &&
            d_script_waiting(parent);
        found = own + d_connect_collect(dom, child, scripts, iframes, few + own, 8 - own);
        if (found > 8) {
            connects = d_alloc(dom, found * sizeof(*connects));
            if (connects == NULL) {
                d_error(ctx, "QuotaExceededError", "DOM connection list quota exceeded");
                return -1;
            }
            d_connect_collect(dom, child, scripts, iframes, connects + own, found - own);
        }
        if (own) connects[0] = parent;
        for (size_t i = 0; i < found; i++) os64_html_hold(dom->document, connects[i]);
    }
    int64_t status = op == D_REMOVE ? d_remove(dom, (os64_html_node_t *)child) :
        op == D_REPLACE_CHILDREN ? d_replace_content(dom, (os64_html_node_t *)parent, (os64_html_node_t *)child) :
        op == D_REPLACE ? d_replace(dom, (os64_html_node_t *)parent, (os64_html_node_t *)child,
                                    (os64_html_node_t *)other) :
        d_insert(dom, (os64_html_node_t *)parent, (os64_html_node_t *)child, (os64_html_node_t *)other);
    int ran = status >= 0 ? d_connected_run(dom, connects, found) : 0;
    for (size_t i = 0; i < found; i++) os64_html_release(dom->document, connects[i]);
    if (connects != few) d_free(dom, connects);
    if (status < 0) { d_html_error(ctx, status); return -1; }
    return ran < 0 ? -1 : 0;
}

/* A node's nodeType (DOM § 4.4) by libhtml's kind, a CDATA section's being
 * its own. */
int d_node_type(const os64_html_node_t *node)
{
    static const uint8_t types[] = {9, 11, 10, 1, 3, 8, 7};
    _Static_assert(sizeof(types) == OS64_HTML_PI + 1, "a nodeType for each node kind");
    return node->kind == OS64_HTML_TEXT && node->cdata ? 4 : types[node->kind];
}

/* nodeName, and an element's tagName: its qualified name (prefix and local
 * name), uppercased for an HTML element of an HTML document (DOM § 4.9's
 * "HTML-uppercased qualified name"). */
static JSValue node_name(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node)
{
    const char *name;
    switch (node->kind) {
    case OS64_HTML_DOCUMENT: name = "#document"; break;
    case OS64_HTML_FRAGMENT: name = "#document-fragment"; break;
    case OS64_HTML_TEXT: name = node->cdata ? "#cdata-section" : "#text"; break;
    case OS64_HTML_COMMENT: name = "#comment"; break;
    default: name = node->name != NULL ? node->name : ""; break;
    }
    if (node->kind != OS64_HTML_ELEMENT) return JS_NewString(ctx, name);
    bool upper = node->ns == OS64_HTML_NS_HTML &&
                 d_document_type(dom, d_node_document(dom, node)) == D_DOCUMENT_HTML;
    size_t prefix = node->prefix != NULL ? os64_strlen(node->prefix) + 1 : 0, length = os64_strlen(name);
    if (!upper && prefix == 0) return JS_NewString(ctx, name);
    char *qualified = d_alloc(dom, prefix + length + 1);
    if (qualified == NULL) return d_error(ctx, "QuotaExceededError", "DOM name quota exceeded");
    if (prefix != 0) {
        os64_memcpy(qualified, node->prefix, prefix - 1);
        qualified[prefix - 1] = ':';
    }
    os64_memcpy(qualified + prefix, name, length + 1);
    for (size_t i = 0; upper && i < prefix + length; i++)
        if (qualified[i] >= 'a' && qualified[i] <= 'z') qualified[i] -= 'a' - 'A';
    JSValue value = JS_NewStringLen(ctx, qualified, prefix + length);
    d_free(dom, qualified);
    return value;
}

static const os64_html_node_t *element_sibling(const os64_html_node_t *at, bool forward)
{
    while (at != NULL && at->kind != OS64_HTML_ELEMENT) at = forward ? at->next : at->prev;
    return at;
}

static bool filename_input(const os64_html_node_t *node)
{
    if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML ||
        node->tag != OS64_HTML_TAG_INPUT) return false;
    const os64_html_attr_t *type = os64_html_attr(node, "type");
    if (type == NULL) return false;
    const char *value = type->value;
    const char *file = "file";
    for (size_t i = 0; i < 4; i++) {
        char c = value[i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != file[i]) return false;
    }
    return value[4] == '\0';
}

/* A document's element: its element child, which is the window's
 * document's `html` once the parser has seated it. Read from the tree
 * either way, so a document of its own has one too. */
const os64_html_node_t *d_document_element(const os64_html_node_t *document)
{
    const os64_html_node_t *at = document->first_child;
    while (at != NULL && at->kind != OS64_HTML_ELEMENT) at = at->next;
    return at;
}

/* Its head or body (HTML § 3.1): the first such child of its element, when
 * that element is an HTML `html`; a frameset is a body. */
const os64_html_node_t *d_document_part(const os64_html_node_t *document, bool body)
{
    const os64_html_node_t *html = d_document_element(document);
    if (html == NULL || html->ns != OS64_HTML_NS_HTML || html->tag != OS64_HTML_TAG_HTML)
        return NULL;
    for (const os64_html_node_t *at = html->first_child; at != NULL; at = at->next)
        if (at->kind == OS64_HTML_ELEMENT && at->ns == OS64_HTML_NS_HTML &&
            (body ? at->tag == OS64_HTML_TAG_BODY || at->tag == OS64_HTML_TAG_FRAMESET :
                    at->tag == OS64_HTML_TAG_HEAD)) return at;
    return NULL;
}

/* A control's `type` (HTML § 4.10): an input's state, the keyword its
 * attribute names in any case or "text"; a button's, "submit" unless the
 * attribute says "reset" or "button"; a select's, by its `multiple`; a
 * textarea's, always "textarea". */
static JSValue control_type(JSContext *ctx, const os64_html_node_t *node)
{
    static const char *const kInput[] = {
        "hidden", "text", "search", "tel", "url", "email", "password", "date", "month", "week", "time",
        "datetime-local", "number", "range", "color", "checkbox", "radio", "file", "submit", "image",
        "reset", "button", NULL
    };
    static const char *const kButton[] = {"submit", "reset", "button", NULL};
    if (node->tag == OS64_HTML_TAG_TEXTAREA) return JS_NewString(ctx, "textarea");
    if (node->tag == OS64_HTML_TAG_SELECT)
        return JS_NewString(ctx, os64_html_attr(node, "multiple") != NULL ? "select-multiple" : "select-one");
    const char *const *keywords = node->tag == OS64_HTML_TAG_INPUT ? kInput : kButton;
    const os64_html_attr_t *type = os64_html_attr(node, "type");
    for (size_t i = 0; type != NULL && keywords[i] != NULL; i++) {
        const char *a = type->value, *b = keywords[i];
        while (*a != '\0' && *b != '\0' && (*a >= 'A' && *a <= 'Z' ? *a + ('a' - 'A') : *a) == *b) { a++; b++; }
        if (*a == '\0' && *b == '\0') return JS_NewString(ctx, keywords[i]);
    }
    return JS_NewString(ctx, keywords == kInput ? "text" : "submit");
}

/* Setting it sets the attribute, as a reflected attribute does; a select's
 * and a textarea's are read-only and ignore it. */
static JSValue control_type_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                                JSValueConst value)
{
    if (node->tag == OS64_HTML_TAG_TEXTAREA || node->tag == OS64_HTML_TAG_SELECT) return JS_UNDEFINED;
    DString string = {0};
    if (!d_string(dom, ctx, value, &string)) return JS_EXCEPTION;
    int64_t status = d_set_attr(dom, node, "type", string.data, string.length, false);
    d_string_free(dom, &string);
    return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
}

static JSValue property(JSContext *ctx, JSValueConst self, int argc,
                        JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    dom = d_owner(dom, node);
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    JSValueConst value = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (set && magic == D_TEXT_CONTENT) {
        /* Node.textContent takes a TrustedScript whatever the node, and a
         * script's is a Trusted Types sink (TRUSTED_TYPES.md § 3.1, row
         * 14). */
        bool script = node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
                      node->tag == OS64_HTML_TAG_SCRIPT;
        JSValue own = d_trusted_text(dom, ctx, value, D_TRUSTED_SCRIPT, script
                                     ? D_SINK_OF("HTMLScriptElement", "textContent", D_SINK_SET, D_EMPTY_NULLISH)
                                     : NULL);
        if (JS_IsException(own)) return own;
        JSValue result = d_content_set(dom, ctx, node, magic, own);
        JS_FreeValue(ctx, own);
        return result;
    }
    if (magic >= D_TEXT_CONTENT && magic <= D_OUTER_HTML)
        return set ? d_content_set(dom, ctx, node, magic, value) : d_content_get(dom, ctx, node, magic);
    if (magic == D_ID || magic == D_CLASS) {
        if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "Attribute property requires an element");
        const char *name = magic == D_ID ? "id" : "class";
        if (!set) {
            const os64_html_attr_t *attr = os64_html_attr(node, name);
            return JS_NewString(ctx, attr != NULL ? attr->value : "");
        }
        DString string = {0};
        if (!d_string(dom, ctx, value, &string)) return JS_EXCEPTION;
        int64_t status = d_set_attr(dom, node, name, string.data, string.length, false);
        d_string_free(dom, &string);
        return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
    }
    if (magic == D_VALUE) {
        if (set) {
            DString string = {0};
            JSValue empty = JS_UNDEFINED;
            if (JS_IsNull(value) && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
                (node->tag == OS64_HTML_TAG_INPUT || node->tag == OS64_HTML_TAG_TEXTAREA)) {
                empty = JS_NewString(ctx, "");
                if (JS_IsException(empty)) return empty;
                value = empty;
            }
            bool converted = d_string(dom, ctx, value, &string);
            JS_FreeValue(ctx, empty);
            if (!converted) return JS_EXCEPTION;
            if (string.length != 0 && filename_input(node)) {
                d_string_free(dom, &string);
                return d_error(ctx, "InvalidStateError", "A filename input accepts only an empty value");
            }
            int64_t status = os64_page_node_set_value(d_owner(dom, node)->state, node, string.data, string.length);
            d_string_free(dom, &string);
            return status < 0 ? d_page_error(ctx, status) : JS_UNDEFINED;
        }
        const char *text; size_t length;
        int64_t status = os64_page_node_value(d_owner(dom, node)->state, node, &text, &length);
        return status < 0 ? d_page_error(ctx, status) : JS_NewStringLen(ctx, text, length);
    }
    if (magic == D_CHECKED) {
        bool on;
        int64_t status;
        if (set) {
            int boolean = JS_ToBool(ctx, value);
            if (boolean < 0) return JS_EXCEPTION;
            status = os64_page_node_set_checked(d_owner(dom, node)->state, node, boolean != 0);
        } else status = os64_page_node_checked(d_owner(dom, node)->state, node, &on);
        return status < 0 ? d_page_error(ctx, status) : set ? JS_UNDEFINED : JS_NewBool(ctx, on);
    }
    if (magic == D_CONTROL_TYPE) {
        if (node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_HTML ||
            (node->tag != OS64_HTML_TAG_INPUT && node->tag != OS64_HTML_TAG_BUTTON &&
             node->tag != OS64_HTML_TAG_SELECT && node->tag != OS64_HTML_TAG_TEXTAREA))
            return JS_ThrowTypeError(ctx, "type requires a form control");
        return set ? control_type_set(dom, ctx, node, value) : control_type(ctx, node);
    }
    if (magic == D_SELECTED_INDEX) {
        int32_t index;
        int64_t status;
        if (set) {
            if (JS_ToInt32(ctx, &index, value) < 0) return JS_EXCEPTION;
            status = os64_page_node_set_selected_index(d_owner(dom, node)->state, node, index);
        } else status = os64_page_node_selected_index(d_owner(dom, node)->state, node, &index);
        return status < 0 ? d_page_error(ctx, status) : set ? JS_UNDEFINED : JS_NewInt32(ctx, index);
    }
    switch (magic) {
    case D_PARENT: return d_wrap(dom, ctx, node->parent);
    case D_PARENT_ELEMENT: return d_wrap(dom, ctx, node->parent != NULL &&
                                        node->parent->kind == OS64_HTML_ELEMENT ? node->parent : NULL);
    case D_FIRST: return d_wrap(dom, ctx, node->first_child);
    case D_LAST: return d_wrap(dom, ctx, node->last_child);
    case D_PREV: return d_wrap(dom, ctx, node->prev);
    case D_NEXT: return d_wrap(dom, ctx, node->next);
    case D_OWNER: return d_wrap(dom, ctx, node->kind == OS64_HTML_DOCUMENT ? NULL : d_node_document(dom, node));
    case D_CHILD_NODES: return d_children(dom, ctx, node, false);
    case D_CHILDREN: return d_children(dom, ctx, node, true);
    case D_FIRST_ELEMENT: return d_wrap(dom, ctx, element_sibling(node->first_child, true));
    case D_LAST_ELEMENT: return d_wrap(dom, ctx, element_sibling(node->last_child, false));
    case D_PREV_ELEMENT: return d_wrap(dom, ctx, element_sibling(node->prev, false));
    case D_NEXT_ELEMENT: return d_wrap(dom, ctx, element_sibling(node->next, true));
    case D_CHILD_ELEMENT_COUNT: {
        uint32_t count = 0;
        for (const os64_html_node_t *at = node->first_child; at != NULL; at = at->next)
            if (at->kind == OS64_HTML_ELEMENT) count++;
        return JS_NewUint32(ctx, count);
    }
    case D_TYPE: return JS_NewInt32(ctx, d_node_type(node));
    case D_NAME: return node_name(dom, ctx, node);
    case D_TAG:
        if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "tagName requires an element");
        return node_name(dom, ctx, node);
    case D_DOCUMENT_ELEMENT: case D_HEAD: case D_BODY:
        if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Document getter requires a document");
        if (set) return d_body_set(dom, ctx, node, value);
        return d_wrap(dom, ctx, magic == D_DOCUMENT_ELEMENT ? d_document_element(node) :
                               d_document_part(node, magic == D_BODY));
    default: return JS_ThrowTypeError(ctx, "Unknown DOM property");
    }
}

const os64_html_node_t *d_walk_next(const os64_html_node_t *root, const os64_html_node_t *node)
{
    if (node->first_child != NULL) return node->first_child;
    while (node != root) {
        if (node->next != NULL) return node->next;
        node = node->parent;
    }
    return NULL;
}

static JSValue attribute(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *node,
                          int argc, JSValueConst *argv, int magic)
{
    if (node->kind != OS64_HTML_ELEMENT || argc < (magic == D_SET_ATTR ? 2 : 1))
        return JS_ThrowTypeError(ctx, "Attribute method requires an element and arguments");
    DString name = {0}, value = {0};
    if (!d_string(dom, ctx, argv[0], &name)) return JS_EXCEPTION;
    if (node->ns == OS64_HTML_NS_HTML) d_fold(name.data);
    /* The value of an attribute the Trusted Types table names is a sink
     * (TRUSTED_TYPES.md § 3.1, row 12). */
    if (magic == D_SET_ATTR) {
        JSValue given = d_trusted_attribute_text(d_owner(dom, node), ctx, node, NULL, name.data, argv[1],
                                                 D_SINK_OF("Element", "setAttribute", D_SINK_CALL, D_EMPTY_NONE));
        bool converted = !JS_IsException(given) && d_string(dom, ctx, given, &value);
        JS_FreeValue(ctx, given);
        if (!converted) {
            d_string_free(dom, &name);
            return JS_EXCEPTION;
        }
    }
    if (magic == D_SET_ATTR && !d_attribute_name_valid(name.data)) {
        d_string_free(dom, &value);
        d_string_free(dom, &name);
        return d_error(ctx, "InvalidCharacterError", "Invalid attribute name");
    }
    JSValue result;
    if (magic == D_GET_ATTR || magic == D_HAS_ATTR) {
        const os64_html_attr_t *attr = os64_html_attr(node, name.data);
        result = magic == D_HAS_ATTR ? JS_NewBool(ctx, attr != NULL) :
                 attr != NULL ? JS_NewString(ctx, attr->value) : JS_NULL;
    } else if (magic == D_REMOVE_ATTR && os64_html_attr(node, name.data) == NULL) {
        /* Reading/removing an absent qualified name does not validate it. */
        result = JS_UNDEFINED;
    } else if (d_handler_attribute_set(dom, ctx, node, name.data) < 0) {
        /* An on<type> attribute's handler slot takes its place among the
         * listeners now, before the attribute it will read exists. */
        result = JS_EXCEPTION;
    } else {
        int64_t status = d_set_attr(dom, node, name.data, value.data, value.length, magic == D_REMOVE_ATTR);
        result = status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
    }
    d_string_free(dom, &value);
    d_string_free(dom, &name);
    return result;
}

static JSValue method(JSContext *ctx, JSValueConst self, int argc,
                      JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    dom = d_owner(dom, node);
    if (magic >= D_GET_ATTR && magic <= D_HAS_ATTR)
        return attribute(dom, ctx, node, argc, argv, magic);
    if (magic == D_HAS_CHILDREN) return JS_NewBool(ctx, node->first_child != NULL);
    if (magic <= D_REPLACE) {
        int needed = magic == D_INSERT || magic == D_REPLACE ? 2 : 1;
        if (argc < needed) return JS_ThrowTypeError(ctx, "Missing node argument");
        /* An Attr is a Node no tree holds (attr.c). Both arguments are
         * WebIDL's Nodes, insertBefore's reference a nullable one; then
         * DOM's steps: a reference that is not this parent's child (an Attr
         * never is) is NotFoundError, as is removing one, and an Attr to be
         * inserted is HierarchyRequestError. */
        if (d_is_attr(dom, argv[0]) || (needed == 2 && d_is_attr(dom, argv[1]))) {
            if (!d_is_attr(dom, argv[0]) && d_node(dom, ctx, argv[0]) == NULL) return JS_EXCEPTION;
            const os64_html_node_t *reference = NULL;
            if (needed == 2 && !d_is_attr(dom, argv[1]) &&
                !(magic == D_INSERT && (JS_IsNull(argv[1]) || JS_IsUndefined(argv[1])))) {
                reference = d_node(dom, ctx, argv[1]);
                if (reference == NULL) return JS_EXCEPTION;
            }
            if (magic == D_REMOVE || (needed == 2 && (d_is_attr(dom, argv[1]) ||
                                                      (reference != NULL && reference->parent != node))))
                return d_error(ctx, "NotFoundError", "Node is not a child of this parent");
            return d_error(ctx, "HierarchyRequestError", "An Attr has no place in the tree");
        }
        const os64_html_node_t *child = d_node(dom, ctx, argv[0]);
        if (child == NULL) return JS_EXCEPTION;
        const os64_html_node_t *other = NULL;
        if (needed == 2 && !(magic == D_INSERT && (JS_IsNull(argv[1]) || JS_IsUndefined(argv[1])))) {
            other = d_node(dom, ctx, argv[1]);
            if (other == NULL) return JS_EXCEPTION;
        }
        if (magic == D_REMOVE && child->parent != node)
            return d_error(ctx, "NotFoundError", "Node is not a child of this parent");
        JSValue result = d_wrap(dom, ctx, magic == D_REPLACE ? other : child);
        if (JS_IsException(result)) return result;
        if (d_tree_change(dom, ctx, magic, node, child, other) < 0) { JS_FreeValue(ctx, result); return JS_EXCEPTION; }
        return result;
    }
    if (magic == D_CLONE) {
        int deep = argc > 0 ? JS_ToBool(ctx, argv[0]) : 0;
        if (deep < 0) return JS_EXCEPTION;
        return d_node_clone(dom, ctx, node, deep != 0, d_node_document(dom, node));
    }
    if (magic == D_QUERY_ONE || magic == D_QUERY_ALL) {
        if (argc < 1 || (node->kind != OS64_HTML_DOCUMENT && node->kind != OS64_HTML_ELEMENT &&
                         node->kind != OS64_HTML_FRAGMENT))
            return JS_ThrowTypeError(ctx, "Query requires a supported receiver and argument");
        return d_select(dom, ctx, node, argv[0], magic == D_QUERY_ALL);
    }
    if (magic == D_GET_TAG || magic == D_GET_ID) {
        if (argc < 1 || (magic == D_GET_TAG ?
            node->kind != OS64_HTML_DOCUMENT && node->kind != OS64_HTML_ELEMENT :
            node->kind != OS64_HTML_DOCUMENT && node->kind != OS64_HTML_FRAGMENT))
            return JS_ThrowTypeError(ctx, "Query requires a supported receiver and argument");
        DString string = {0};
        if (!d_string(dom, ctx, argv[0], &string)) return JS_EXCEPTION;
        JSValue result = JS_NULL;
        if (magic == D_GET_TAG) result = d_collection(dom, ctx, node, true, true, string.data, NULL);
        else if (string.length != 0) {
            for (const os64_html_node_t *at = node->first_child; at != NULL; at = d_walk_next(node, at)) {
                const os64_html_attr_t *id = os64_html_attr(at, "id");
                if (at->kind == OS64_HTML_ELEMENT && id != NULL && os64_strcmp(id->value, string.data) == 0) {
                    result = d_wrap(dom, ctx, at);
                    break;
                }
            }
        }
        d_string_free(dom, &string);
        return result;
    }
    if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Creation requires a document");
    if (magic != D_CREATE_FRAGMENT && argc < 1) return JS_ThrowTypeError(ctx, "Missing creation argument");
    DString string = {0};
    if (magic != D_CREATE_FRAGMENT && !d_string(dom, ctx, argv[0], &string)) return JS_EXCEPTION;
    /* An HTML document folds an element's name; an XML document keeps it,
     * and makes HTML elements only when it was made for that namespace
     * (DOM § 4.5's createElement: an XHTML document); any other makes an
     * element in no namespace, which no custom element definition names. */
    int type = d_document_type(dom, node);
    bool no_namespace = magic == D_CREATE_ELEMENT && (type == D_DOCUMENT_XML || type == D_DOCUMENT_SVG);
    if (magic == D_CREATE_ELEMENT) {
        if (!d_element_name_valid(string.data)) {
            d_string_free(dom, &string);
            return d_error(ctx, "InvalidCharacterError", "Invalid element name");
        }
        if (type == D_DOCUMENT_HTML) d_fold(string.data);
    }
    if (magic == D_CREATE_ELEMENT && !no_namespace) {
        /* An element with a definition is constructed (custom.c), inside
         * [CEReactions]: what its constructor queued runs before this
         * returns. */
        JSValue made = JS_UNDEFINED;
        if (d_reactions_push(dom, ctx) < 0) {
            d_string_free(dom, &string);
            return JS_EXCEPTION;
        }
        int constructed = d_custom_create(dom, ctx, node, string.data, &made);
        if (d_reactions_pop(dom, ctx) < 0 && constructed && !JS_IsException(made)) {
            JS_FreeValue(ctx, made);
            made = JS_EXCEPTION;
        }
        if (constructed) {
            d_string_free(dom, &string);
            return made;
        }
        if (JS_HasException(ctx)) {
            d_string_free(dom, &string);
            return JS_EXCEPTION;
        }
    }
    int64_t status;
    os64_html_node_t *created = no_namespace ?
        os64_html_create_element_ns(dom->document, NULL, NULL, string.data, &status) :
        magic == D_CREATE_ELEMENT ?
        os64_html_create_element(dom->document, OS64_HTML_NS_HTML, string.data, &status) :
        magic == D_CREATE_TEXT ? os64_html_create_text(dom->document, string.data, string.length, &status) :
        magic == D_CREATE_COMMENT ? os64_html_create_comment(dom->document, string.data, string.length, &status) :
        os64_html_create_fragment(dom->document, &status);
    d_string_free(dom, &string);
    if (created == NULL) return d_html_error(ctx, status);
    d_script_made(dom, created);
    return d_wrap_in(dom, ctx, created, node);
}

static d_kinds_t property_prototypes(int magic)
{
    switch (magic) {
    case D_CHILDREN: case D_CHILD_ELEMENT_COUNT: case D_FIRST_ELEMENT: case D_LAST_ELEMENT:
        return D_KIND(D_PROTO_DOCUMENT) | D_KIND(D_PROTO_ELEMENT) | D_KIND(D_PROTO_FRAGMENT);
    case D_PREV_ELEMENT: case D_NEXT_ELEMENT:
        return D_KIND(D_PROTO_ELEMENT) | D_KIND(D_PROTO_CHARACTER_DATA);
    case D_TAG: case D_ID: case D_CLASS: case D_INNER_HTML: case D_OUTER_HTML:
        return D_KIND(D_PROTO_ELEMENT);
    case D_DOCUMENT_ELEMENT: case D_HEAD: case D_BODY:
        return D_KIND(D_PROTO_DOCUMENT);
    case D_DATA:
        return D_KIND(D_PROTO_CHARACTER_DATA);
    case D_VALUE:
        return D_KIND(D_PROTO_INPUT) | D_KIND(D_PROTO_TEXTAREA) | D_KIND(D_PROTO_SELECT) | D_KIND(D_PROTO_BUTTON);
    case D_CHECKED:
        return D_KIND(D_PROTO_INPUT);
    case D_SELECTED_INDEX:
        return D_KIND(D_PROTO_SELECT);
    case D_CONTROL_TYPE:
        return D_KIND(D_PROTO_INPUT) | D_KIND(D_PROTO_TEXTAREA) | D_KIND(D_PROTO_SELECT) | D_KIND(D_PROTO_BUTTON);
    default:
        return D_KIND(D_PROTO_NODE);
    }
}

static d_kinds_t method_prototypes(int magic)
{
    switch (magic) {
    case D_GET_ID: return D_KIND(D_PROTO_DOCUMENT) | D_KIND(D_PROTO_FRAGMENT);
    case D_GET_TAG: return D_KIND(D_PROTO_DOCUMENT) | D_KIND(D_PROTO_ELEMENT);
    case D_QUERY_ONE: case D_QUERY_ALL:
        return D_KIND(D_PROTO_DOCUMENT) | D_KIND(D_PROTO_ELEMENT) | D_KIND(D_PROTO_FRAGMENT);
    case D_CREATE_ELEMENT: case D_CREATE_TEXT: case D_CREATE_COMMENT: case D_CREATE_FRAGMENT:
        return D_KIND(D_PROTO_DOCUMENT);
    case D_GET_ATTR: case D_SET_ATTR: case D_REMOVE_ATTR: case D_HAS_ATTR:
        return D_KIND(D_PROTO_ELEMENT);
    default: return D_KIND(D_PROTO_NODE);
    }
}

int d_proto_parent(int kind)
{
    switch (kind) {
    case D_PROTO_NODE: return -1;
    case D_PROTO_DOCUMENT: case D_PROTO_ELEMENT: case D_PROTO_CHARACTER_DATA:
    case D_PROTO_FRAGMENT: case D_PROTO_DOCTYPE: case D_PROTO_ATTR:
        return D_PROTO_NODE;
    case D_PROTO_TEXT: case D_PROTO_COMMENT: return D_PROTO_CHARACTER_DATA;
    case D_PROTO_HTML_ELEMENT: case D_PROTO_SVG: case D_PROTO_MATHML: return D_PROTO_ELEMENT;
    case D_PROTO_AUDIO: case D_PROTO_VIDEO: return D_PROTO_MEDIA;
    default: return D_PROTO_HTML_ELEMENT;
    }
}

int d_node_install(os64_dom_t *dom, JSContext *ctx)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return -1;
    // Each prototype is made after the one it inherits (d_proto_parent).
    // The registry retains these engine values through the same drain as
    // wrappers.
    for (int kind = 0; kind < D_PROTO_COUNT; kind++) {
        int parent = d_proto_parent(kind);
        JSValue value = kind == D_PROTO_NODE ? JS_NewObject(ctx) :
            JS_NewObjectProto(ctx, dom->prototypes[parent]->value);
        if (JS_IsException(value)) return -1;
        dom->prototypes[kind] = d_retain(dom, ctx, value);
        if (dom->prototypes[kind] == NULL) return -1;
    }
    static const struct { const char *name; int magic; bool writable; } properties[] = {
        {"parentNode", D_PARENT, false}, {"parentElement", D_PARENT_ELEMENT, false},
        {"firstChild", D_FIRST, false}, {"lastChild", D_LAST, false},
        {"previousSibling", D_PREV, false}, {"nextSibling", D_NEXT, false},
        {"ownerDocument", D_OWNER, false}, {"childNodes", D_CHILD_NODES, false},
        {"children", D_CHILDREN, false}, {"childElementCount", D_CHILD_ELEMENT_COUNT, false},
        {"firstElementChild", D_FIRST_ELEMENT, false}, {"lastElementChild", D_LAST_ELEMENT, false},
        {"previousElementSibling", D_PREV_ELEMENT, false}, {"nextElementSibling", D_NEXT_ELEMENT, false},
        {"nodeType", D_TYPE, false}, {"nodeName", D_NAME, false}, {"tagName", D_TAG, false},
        {"documentElement", D_DOCUMENT_ELEMENT, false}, {"head", D_HEAD, false}, {"body", D_BODY, true},
        {"textContent", D_TEXT_CONTENT, true}, {"nodeValue", D_NODE_VALUE, true}, {"data", D_DATA, true},
        {"innerHTML", D_INNER_HTML, true}, {"outerHTML", D_OUTER_HTML, true},
        {"id", D_ID, true}, {"className", D_CLASS, true}, {"value", D_VALUE, true},
        {"checked", D_CHECKED, true}, {"selectedIndex", D_SELECTED_INDEX, true},
        {"type", D_CONTROL_TYPE, true}
    };
    static const struct { const char *name; int magic, argc; } methods[] = {
        {"appendChild", D_APPEND, 1}, {"insertBefore", D_INSERT, 2},
        {"removeChild", D_REMOVE, 1}, {"replaceChild", D_REPLACE, 2}, {"cloneNode", D_CLONE, 0},
        {"getElementById", D_GET_ID, 1}, {"getElementsByTagName", D_GET_TAG, 1},
        {"querySelector", D_QUERY_ONE, 1}, {"querySelectorAll", D_QUERY_ALL, 1},
        {"createElement", D_CREATE_ELEMENT, 1}, {"createTextNode", D_CREATE_TEXT, 1},
        {"createComment", D_CREATE_COMMENT, 1}, {"createDocumentFragment", D_CREATE_FRAGMENT, 0},
        {"getAttribute", D_GET_ATTR, 1}, {"setAttribute", D_SET_ATTR, 2},
        {"removeAttribute", D_REMOVE_ATTR, 1}, {"hasAttribute", D_HAS_ATTR, 1},
        {"hasChildNodes", D_HAS_CHILDREN, 0}
    };
    for (int kind = 0; kind < D_PROTO_COUNT; kind++) {
        JSValueConst prototype = dom->prototypes[kind]->value;
        for (size_t i = 0; i < sizeof(properties) / sizeof(properties[0]); i++)
            if ((property_prototypes(properties[i].magic) & D_KIND(kind)) != 0 &&
                d_accessor(dom, ctx, prototype, properties[i].name, property,
                           properties[i].magic, properties[i].writable) < 0) return -1;
        for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
            if ((method_prototypes(methods[i].magic) & D_KIND(kind)) != 0 &&
                d_method(dom, ctx, prototype, methods[i].name, method, methods[i].argc, methods[i].magic) < 0) return -1;
    }
    if (d_name_only_prototypes(dom, ctx) < 0 || d_svg_prototypes(dom, ctx) < 0) return -1;
    if (d_shadow_prototypes(dom, ctx) < 0 || d_data_prototypes(dom, ctx) < 0 ||
        d_document_prototypes(dom, ctx) < 0) return -1;
    return d_geometry_install(dom, ctx);
}

size_t os64_dom_wrappers(const os64_dom_t *dom, const os64_html_node_t **out, size_t cap, os64_dom_wrappers_t *counts)
{
    *counts = (os64_dom_wrappers_t){0};
    if (dom == NULL || dom->document == NULL)
        return 0;
    const os64_html_node_t *root = dom->document->document;
    size_t n = 0;
    for (const DValue *entry = dom->values; entry != NULL; entry = entry->next) {
        if (entry->node == NULL || !JS_IsObject(entry->value) || JS_GetClassID(entry->value) != dom->node_class)
            continue;
        counts->wrappers++;
        if (os64_html_shadow_including_root(entry->node) == root) {
            counts->connected++;
            continue;
        }
        counts->elsewhere++;
        // The registry's own reference is one; any other is script's,
        // another engine value's (a closure, a property, a queued job), or
        // one of the binding's holders' (a view, a queued record).
        if (__js_rc(JS_VALUE_GET_PTR(entry->value))->ref_count == 1)
            counts->elsewhere_only_ours++;
        if (n < cap)
            out[n] = entry->node;
        n++;
    }
    for (const DQuery *query = dom->queries; query != NULL; query = query->next) {
        if (query->dead) {
            counts->collections_dead++;
            continue;
        }
        counts->collections++;
        if (query->entry == NULL)
            counts->collections_script++;
    }
    return n;
}

/* ── Namespace lookups (DOM § 4.4, "locate a namespace" and "locate a
 * namespace prefix") ─────────────────────────────────────────────────── */

#define NS_XML "http://www.w3.org/XML/1998/namespace"
#define NS_XMLNS "http://www.w3.org/2000/xmlns/"

static const os64_html_node_t *parent_element(const os64_html_node_t *node)
{
    const os64_html_node_t *parent = node->parent;
    return parent != NULL && parent->kind == OS64_HTML_ELEMENT ? parent : NULL;
}

const os64_html_node_t *d_namespace_start(const os64_html_node_t *node)
{
    switch (node->kind) {
    case OS64_HTML_ELEMENT: return node;
    case OS64_HTML_DOCUMENT: return d_document_element(node);
    case OS64_HTML_FRAGMENT: case OS64_HTML_DOCTYPE: return NULL;
    default: return parent_element(node);
    }
}

// An attribute's prefix is the part of its qualified name before the
// first colon, when it is in a namespace.
static bool attr_prefix_is(const os64_html_attr_t *attr, const char *prefix)
{
    const char *colon = attr->ns != NULL ? os64_strchr(attr->name, ':') : NULL;
    if (prefix == NULL) return colon == NULL;
    size_t length = os64_strlen(prefix);
    return colon != NULL && (size_t)(colon - attr->name) == length && os64_memcmp(attr->name, prefix, length) == 0;
}

// "Locate a namespace" from `element` for `prefix` (NULL: null): the
// namespace, or NULL for null.
static const char *locate_namespace(const os64_html_node_t *element, const char *prefix)
{
    if (element != NULL && prefix != NULL && os64_strcmp(prefix, "xml") == 0) return NS_XML;
    if (element != NULL && prefix != NULL && os64_strcmp(prefix, "xmlns") == 0) return NS_XMLNS;
    for (const os64_html_node_t *at = element; at != NULL; at = parent_element(at)) {
        const char *ns = os64_html_namespace_uri(at);
        if (ns != NULL && (prefix == NULL ? at->prefix == NULL : at->prefix != NULL && os64_strcmp(at->prefix, prefix) == 0))
            return ns;
        for (const os64_html_attr_t *attr = at->attrs; attr != NULL; attr = attr->next) {
            if (attr->ns == NULL || os64_strcmp(attr->ns, NS_XMLNS) != 0) continue;
            const char *local = d_attr_local(attr->name, attr->ns);
            bool declares = prefix != NULL ? attr_prefix_is(attr, "xmlns") && os64_strcmp(local, prefix) == 0
                                           : attr_prefix_is(attr, NULL) && os64_strcmp(local, "xmlns") == 0;
            if (declares) return attr->value[0] != '\0' ? attr->value : NULL;
        }
    }
    return NULL;
}

// "Locate a namespace prefix" from `element` for `ns`: the prefix, or NULL.
static const char *locate_prefix(const os64_html_node_t *element, const char *ns)
{
    for (const os64_html_node_t *at = element; at != NULL; at = parent_element(at)) {
        const char *own = os64_html_namespace_uri(at);
        if (own != NULL && at->prefix != NULL && os64_strcmp(own, ns) == 0) return at->prefix;
        for (const os64_html_attr_t *attr = at->attrs; attr != NULL; attr = attr->next)
            if (attr_prefix_is(attr, "xmlns") && os64_strcmp(attr->value, ns) == 0)
                return d_attr_local(attr->name, attr->ns);
    }
    return NULL;
}

JSValue d_namespace_lookup(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *start, int magic, int argc,
                           JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "1 argument required, but only 0 present.");
    // The argument is a nullable DOMString: undefined and null are null.
    DString text = {0};
    bool null = JS_IsNull(argv[0]) || JS_IsUndefined(argv[0]);
    if (!null && !d_string(dom, ctx, argv[0], &text)) return JS_EXCEPTION;
    const char *arg = null || text.length == 0 ? NULL : text.data;
    JSValue result;
    if (magic == D_NS_LOOKUP_PREFIX) {
        const char *prefix = arg != NULL ? locate_prefix(start, arg) : NULL;
        result = prefix != NULL ? JS_NewString(ctx, prefix) : JS_NULL;
    } else if (magic == D_NS_LOOKUP_URI) {
        const char *ns = locate_namespace(start, arg);
        result = ns != NULL ? JS_NewString(ctx, ns) : JS_NULL;
    } else {
        const char *ns = locate_namespace(start, NULL);
        result = JS_NewBool(ctx, ns == NULL ? arg == NULL : arg != NULL && os64_strcmp(ns, arg) == 0);
    }
    d_string_free(dom, &text);
    return result;
}
