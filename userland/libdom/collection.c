#include "internal.h"
#include "garb/garb.h"
#include "garb/select.h"
#include "os64/fmt.h"

static const os64_html_node_t *query_next(const DQuery *query, const os64_html_node_t *node)
{
    if (!query->descendants) return node->next;
    if (node->first_child != NULL) return node->first_child;
    while (node != query->root) {
        if (node->next != NULL) return node->next;
        node = node->parent;
    }
    return NULL;
}

/* Whether `node`'s class attribute holds every class in `wanted`, a list
 * split at ASCII whitespace (DOM § getElementsByClassName); a quirks-mode
 * document compares them without regard to ASCII case. */
static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }
static bool same_class(const char *a, const char *b, size_t n, bool fold)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (fold && x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (fold && y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return false;
    }
    return true;
}
bool d_has_token(const char *list, const char *token, size_t length, bool fold)
{
    for (const char *at = list; *at != '\0';) {
        while (is_space(*at)) at++;
        const char *end = at;
        while (*end != '\0' && !is_space(*end)) end++;
        if ((size_t)(end - at) == length && length != 0 && same_class(at, token, length, fold)) return true;
        at = end;
    }
    return false;
}
static bool has_classes(const os64_dom_t *dom, const os64_html_node_t *node, const char *wanted)
{
    const os64_html_attr_t *attr = node->kind == OS64_HTML_ELEMENT ? os64_html_attr(node, "class") : NULL;
    bool fold = dom->document->quirks == OS64_HTML_QUIRKS, any = false;
    for (const char *at = wanted; *at != '\0';) {
        while (is_space(*at)) at++;
        const char *end = at;
        while (*end != '\0' && !is_space(*end)) end++;
        if (end != at) {
            if (attr == NULL || !d_has_token(attr->value, at, (size_t)(end - at), fold)) return false;
            any = true;
        }
        at = end;
    }
    return any;
}

static bool html_is(const os64_html_node_t *node, os64_html_tag_t tag)
{
    return node != NULL && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == tag;
}

static bool table_section(const os64_html_node_t *node)
{
    return html_is(node, OS64_HTML_TAG_THEAD) || html_is(node, OS64_HTML_TAG_TBODY) ||
           html_is(node, OS64_HTML_TAG_TFOOT);
}

/* A table's row's group in its rows' order: a thead's first, a tfoot's
 * last, the table's own and its tbodies' between. */
static unsigned row_group(const os64_html_node_t *row)
{
    return html_is(row->parent, OS64_HTML_TAG_THEAD) ? 0 : html_is(row->parent, OS64_HTML_TAG_TFOOT) ? 2 : 1;
}

/* The table kinds (internal.h); `root` is the query's owner. */
static bool table_member(const DQuery *query, const os64_html_node_t *node)
{
    switch (query->kind) {
    case D_QUERY_TBODIES: return html_is(node, OS64_HTML_TAG_TBODY);
    case D_QUERY_SECTION_ROWS: return html_is(node, OS64_HTML_TAG_TR);
    case D_QUERY_CELLS: return html_is(node, OS64_HTML_TAG_TD) || html_is(node, OS64_HTML_TAG_TH);
    case D_QUERY_AREAS: return html_is(node, OS64_HTML_TAG_AREA);
    case D_QUERY_TABLE_ROWS:
        return html_is(node, OS64_HTML_TAG_TR) &&
               (node->parent == query->root || (table_section(node->parent) && node->parent->parent == query->root));
    default: return false;
    }
}

/* Whether element `node`'s qualified name (prefix, ':', local name; the
 * local name alone with no prefix) is `name`. */
static bool qualified_is(const os64_html_node_t *node, const char *name)
{
    if (node->prefix != NULL) {
        size_t prefix = os64_strlen(node->prefix);
        if (os64_strlen(name) <= prefix || os64_memcmp(name, node->prefix, prefix) != 0 || name[prefix] != ':')
            return false;
        name += prefix + 1;
    }
    return os64_strcmp(node->name, name) == 0;
}

static bool matches(const DQuery *query, const os64_html_node_t *node)
{
    if (query->elements && node->kind != OS64_HTML_ELEMENT) return false;
    if (query->kind == D_QUERY_WINDOW_NAMES) return d_window_named_match(node, query->named);
    if (query->kind == D_QUERY_DOCUMENT_ALL) return true;
    if (query->kind == D_QUERY_ALL_NAMED) return d_all_named_match(node, query->named);
    if (query->kind >= D_QUERY_TBODIES) return table_member(query, node);
    if (query->kind == D_QUERY_CLASSES) return has_classes(d_owner(query->dom, query->root), node, query->named);
    if (query->kind == D_QUERY_NAME) {
        const os64_html_attr_t *name = node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML
            ? os64_html_attr(node, "name") : NULL;
        return name != NULL && os64_streq(name->value, query->named);
    }
    /* The option kinds walk the select's list (query_step), so every node
     * they meet is one of its options. */
    if (query->kind == D_QUERY_OPTIONS) return true;
    if (query->kind == D_QUERY_SELECTED_OPTIONS) {
        bool on = false;
        return os64_page_node_option_selected(d_owner(query->dom, node)->state, node, &on) == 0 && on;
    }
    if (query->kind == D_QUERY_LABELS) return d_label_control(node) == query->owner;
    if (query->kind == D_QUERY_SHEETS) return os64_page_names_sheet(node);
    if (query->kind == D_QUERY_TAG_NS) {
        const char *ns = os64_html_namespace_uri(node);
        bool in = query->named == NULL ? ns == NULL :
                  os64_strcmp(query->named, "*") == 0 || (ns != NULL && os64_strcmp(ns, query->named) == 0);
        return in && node->name != NULL && (os64_strcmp(query->name, "*") == 0 || os64_strcmp(node->name, query->name) == 0);
    }
    if (query->kind != D_QUERY_GENERIC && !d_classic_match(query->owner != NULL ? query->owner : query->root, node, query->kind)) return false;
    if (query->named != NULL && !d_named_match(node, query->named)) return false;
    if (query->name == NULL || os64_strcmp(query->name, "*") == 0) return true;
    return node->kind == OS64_HTML_ELEMENT && node->name != NULL &&
        qualified_is(node, node->ns == OS64_HTML_NS_HTML && query->html_document ? query->folded : query->name);
}

/* The next node a query looks at after `at` (NULL: the first): the select's
 * list of options for the option kinds, the root's children or descendants
 * for the rest. */
static const os64_html_node_t *query_step(const DQuery *query, const os64_html_node_t *at)
{
    if (query->kind == D_QUERY_OPTIONS || query->kind == D_QUERY_SELECTED_OPTIONS)
        return os64_page_option_next(query->root, at);
    if (at == NULL) return query->kind == D_QUERY_LABELS ? query->root : query->root->first_child;
    return query_next(query, at);
}

/* Build and hold the full successor before releasing the previous answer:
 * a live query can retain detached nodes until its next successful refresh. */
static bool refresh(DQuery *query, JSContext *ctx)
{
    if (!d_context(query->dom, ctx, OS64_JS_ABI_ID)) return false;
    if ((query->kind == D_QUERY_CONTROLS || query->kind == D_QUERY_LABELS) && query->owner != NULL) {
        const os64_html_node_t *root = query->owner;
        while (root->parent != NULL) root = root->parent;
        if (root->kind != OS64_HTML_DOCUMENT && query->kind == D_QUERY_CONTROLS) root = query->owner;
        if (root != query->root) {
            os64_html_hold(query->dom->document, root);
            os64_html_release(query->dom->document, query->root);
            query->root = root;
            query->version = 0;
        }
    }
    os64_dom_t *owner = d_owner(query->dom, query->root);
    uint64_t version = os64_html_version(owner->document);
    uint64_t state_version = query->kind == D_QUERY_SELECTED_OPTIONS ? os64_page_state_version(owner->state) : 0;
    if (query->observed_document == owner->document && query->version == version &&
        query->state_version == state_version) return true;
    size_t count = 0;
    for (const os64_html_node_t *at = query_step(query, NULL); at != NULL; at = query_step(query, at))
        if (matches(query, at)) count++;
    if (count > SIZE_MAX / sizeof(*query->nodes)) goto quota;
    const os64_html_node_t **nodes = count != 0 ? d_alloc_kind(query->dom, count * sizeof(*nodes), OS64_DOM_MEM_COLLECTION) : NULL;
    if (count != 0 && nodes == NULL) goto quota;
    size_t index = 0;
    /* A table's rows are three groups, each in tree order: a walk each. */
    unsigned groups = query->kind == D_QUERY_TABLE_ROWS ? 3 : 1;
    for (unsigned group = 0; group < groups; group++)
        for (const os64_html_node_t *at = query_step(query, NULL); at != NULL; at = query_step(query, at))
            if (matches(query, at) && (groups == 1 || row_group(at) == group)) {
                os64_html_hold(query->dom->document, at);
                nodes[index++] = at;
            }
    const os64_html_node_t **old = query->nodes;
    size_t old_count = query->count;
    query->nodes = nodes;
    query->count = count;
    query->observed_document = owner->document;
    query->version = version;
    query->state_version = state_version;
    for (size_t i = 0; i < old_count; i++)
        os64_html_release(query->dom->document, old[i]);
    d_free(query->dom, old);
    return true;
quota:
    d_error(ctx, "QuotaExceededError", "DOM collection quota exceeded");
    return false;
}

void d_query_free(os64_dom_t *dom, DQuery *query)
{
    for (size_t i = 0; i < query->count; i++)
        os64_html_release(dom->document, query->nodes[i]);
    os64_html_release(dom->document, query->root);
    d_free(dom, query->nodes);
    d_free(dom, query->folded);
    d_free(dom, query->name);
    d_free(dom, query->named);
    d_free(dom, query);
}

void d_query_finalize(JSRuntime *rt, JSValue value)
{
    DQuery *query = JS_GetOpaque(value, JS_GetClassID(value));
    if (query == NULL) return;
    JS_FreeValueRT(rt, query->holder);
    query->holder = JS_UNDEFINED;
    if (query->entry == NULL) {
        query->dead = true;
        query->dom->queries_dead = true;
    }
}

void d_query_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DQuery *query = JS_GetOpaque(value, JS_GetClassID(value));
    if (query != NULL) JS_MarkValue(rt, query->holder, mark);
}

void d_queries_sweep(os64_dom_t *dom)
{
    if (!dom->queries_dead) return;
    dom->queries_dead = false;
    for (DQuery **link = &dom->queries; *link != NULL;) {
        DQuery *query = *link;
        if (query->dead) {
            *link = query->next;
            d_query_free(dom, query);
        } else {
            link = &query->next;
        }
    }
}

JSValue d_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                     bool descendants, bool elements, const char *name, const DValue *keeper)
{
    return d_collection_of_class(dom, ctx, root, descendants, elements, name, keeper, dom->collection_class);
}

JSValue d_collection_of_class(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root, bool descendants,
                              bool elements, const char *name, const DValue *keeper, JSClassID id)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    d_queries_sweep(dom);
    DQuery *query = d_alloc_kind(dom, sizeof(*query), OS64_DOM_MEM_COLLECTION);
    if (query == NULL) return d_error(ctx, "QuotaExceededError", "DOM query quota exceeded");
    query->dom = dom;
    query->holder = JS_UNDEFINED;
    query->root = root;
    os64_html_hold(dom->document, root);
    query->descendants = descendants;
    query->elements = elements;
    query->html_document = d_document_type(dom, d_node_document(dom, root)) == D_DOCUMENT_HTML;
    if (name != NULL) {
        size_t size = os64_strlen(name) + 1;
        query->name = d_alloc_kind(dom, size, OS64_DOM_MEM_COLLECTION);
        query->folded = d_alloc_kind(dom, size, OS64_DOM_MEM_COLLECTION);
        if (query->name == NULL || query->folded == NULL) {
            d_query_free(dom, query);
            return d_error(ctx, "QuotaExceededError", "DOM query-name quota exceeded");
        }
        os64_memcpy(query->name, name, size);
        os64_memcpy(query->folded, name, size);
        d_fold(query->folded);
    }
    JSValue holder = keeper != NULL ? JS_DupValue(ctx, keeper->value) : d_wrap(dom, ctx, root);
    if (JS_IsException(holder)) { d_query_free(dom, query); return holder; }
    JSValue object = JS_NewObjectClass(ctx, id);
    if (JS_IsException(object)) {
        JS_FreeValue(ctx, holder);
        d_query_free(dom, query);
        return object;
    }
    if (keeper != NULL) {
        /* Set opaque only after native registry storage exists; a failed
         * registry allocation frees the engine object without a dangling
         * query pointer. */
        DValue *entry = d_retain(dom, ctx, object);
        if (entry == NULL) {
            JS_FreeValue(ctx, holder);
            d_query_free(dom, query);
            return JS_EXCEPTION;
        }
        query->entry = entry;
        object = JS_DupValue(ctx, object);
    }
    query->holder = holder;
    JS_SetOpaque(object, query);
    query->next = dom->queries;
    dom->queries = query;
    return object;
}

static JSValue as_node_list(os64_dom_t *dom, JSContext *ctx, JSValue collection);

/* children is an HTMLCollection, childNodes a NodeList. */
JSValue d_children(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                   bool elements)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    DValue *entry = d_find(dom, root);
    if (entry == NULL) return JS_ThrowTypeError(ctx, "Missing node wrapper");
    dom = entry->dom;
    ctx = os64_js_query_realm_context(&dom->query, dom->realm);
    if (ctx == NULL) return JS_EXCEPTION;
    DQuery *query = elements ? d_more_peek(entry)->children : entry->child_nodes;
    if (query != NULL) return JS_DupValue(ctx, query->entry->value);
    DValueMore *more = elements ? d_more(dom, ctx, entry) : NULL;
    if (elements && more == NULL) return JS_EXCEPTION;
    JSValue value = d_collection(dom, ctx, root, false, elements, NULL, entry);
    if (!elements) value = as_node_list(dom, ctx, value);
    if (JS_IsException(value)) return value;
    query = JS_GetOpaque(value, dom->collection_class);
    if (elements) more->children = query;
    else entry->child_nodes = query;
    return value;
}

JSValue d_labels(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *control)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    DValue *entry = d_find(dom, control);
    if (entry == NULL) return JS_ThrowTypeError(ctx, "Missing node wrapper");
    if (d_more_peek(entry)->labels != NULL) return JS_DupValue(ctx, d_more_peek(entry)->labels->entry->value);
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) return JS_EXCEPTION;
    JSValue value = d_special_collection(dom, ctx, control, D_QUERY_LABELS, NULL, entry);
    if (JS_IsException(value)) return value;
    /* refresh() roots it at the control's tree, whose root moves with it. */
    DQuery *query = JS_GetOpaque(value, dom->collection_class);
    query->owner = control;
    value = as_node_list(dom, ctx, value);
    if (JS_IsException(value)) return value;
    more->labels = query;
    return value;
}

/* A collection's named item (HTML § 2.6.2.1): its first entry whose id or
 * name is `name`, none for an empty one; JS_NULL for none. HTMLFormControls-
 * Collection's own (`radios`: its namedItem and named properties, with
 * the modern switch on) answers instead a RadioNodeList of every one of
 * that name when there are two or more (§ 2.6.2.4); HTMLCollection's, called
 * on a form's controls, stays the first. The caller has refreshed the
 * query. */
static JSValue named_item(DQuery *query, JSContext *ctx, const char *name, bool radios)
{
    size_t first = query->count, count = 0;
    for (size_t i = 0; *name != '\0' && i < query->count; i++)
        if (d_named_match(query->nodes[i], name)) {
            if (first == query->count) first = i;
            count++;
        }
    if (count == 0) return JS_NULL;
    if (radios && count > 1 && query->kind == D_QUERY_CONTROLS && query->named == NULL &&
        query->dom->radio_prototype != NULL)
        return d_radio_list(query->dom, ctx, query->owner, name);
    return d_wrap(query->dom, ctx, query->nodes[first]);
}

/* A collection's `index`th entry as script sees it: the node, or for a
 * StyleSheetList the node's CSSStyleSheet. */
static JSValue entry_at(DQuery *query, JSContext *ctx, size_t index)
{
    return query->kind == D_QUERY_SHEETS ? d_sheet(query->dom, ctx, query->nodes[index])
                                         : d_wrap(query->dom, ctx, query->nodes[index]);
}

static JSValue collection_method(JSContext *ctx, JSValueConst self, int argc,
                                 JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DQuery *query = JS_GetOpaque(self, dom->collection_class);
    if (query == NULL) return JS_ThrowTypeError(ctx, "Expected a collection");
    /* namedItem: HTMLCollection's (2), HTMLFormControlsCollection's (3). */
    if (magic == 2 || magic == 3) {
        DString name = {0};
        if (argc < 1) return JS_ThrowTypeError(ctx, "Missing collection name");
        if (!d_string(dom, ctx, argv[0], &name)) return JS_EXCEPTION;
        JSValue result = refresh(query, ctx) ? named_item(query, ctx, name.data != NULL ? name.data : "", magic == 3)
                                             : JS_EXCEPTION;
        d_string_free(dom, &name);
        return result;
    }
    uint32_t index = 0;
    if (magic != 0 && (argc < 1 || JS_ToUint32(ctx, &index, argv[0]) < 0))
        return argc < 1 ? JS_ThrowTypeError(ctx, "Missing collection index") : JS_EXCEPTION;
    if (!refresh(query, ctx)) return JS_EXCEPTION;
    if (magic == 0) return JS_NewFloat64(ctx, (double)query->count);
    return index < query->count ? entry_at(query, ctx, index) : JS_NULL;
}

static DQuery *query_receiver(JSContext *ctx, JSValueConst object)
{
    JSClassID id;
    DQuery *query = JS_GetAnyOpaque(object, &id);
    if (query == NULL) { d_error(ctx, "InvalidStateError", "DOM collection is closed"); return NULL; }
    return d_context(query->dom, ctx, OS64_JS_ABI_ID) ? query : NULL;
}

/* Array-index names are canonical decimal integers below 2^32-1. Symbols,
 * signed numbers and leading-zero strings remain ordinary expando keys. */
int d_index_key(JSContext *ctx, JSAtom atom, uint32_t *result)
{
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    if (JS_IsSymbol(key)) { JS_FreeValue(ctx, key); return 0; }
    size_t length;
    const char *name = JS_ToCStringLen(ctx, &length, key);
    JS_FreeValue(ctx, key);
    if (name == NULL) return -1;
    uint64_t index = 0;
    bool numeric = length != 0 && !(name[0] == '0' && length != 1);
    for (size_t i = 0; numeric && i < length; i++) {
        if (name[i] < '0' || name[i] > '9' || index > (UINT32_MAX - 1u) / 10u) numeric = false;
        else {
            index = index * 10 + (unsigned)(name[i] - '0');
            if (index >= UINT32_MAX) numeric = false;
        }
    }
    JS_FreeCString(ctx, name);
    if (numeric) *result = (uint32_t)index;
    return numeric ? 1 : 0;
}

/* HTMLCollection's own members, which no element's name stands for, even
 * on a collection whose prototype no longer has them. */
static bool named_reserved(const char *name)
{
    return !os64_strcmp(name, "length") || !os64_strcmp(name, "item") || !os64_strcmp(name, "namedItem");
}

/* Whether a collection with named properties has the string `name` as a
 * supported property name (WebIDL), found by a scan that stops at the
 * first and makes nothing: for a question and a delete, where a value's
 * read lets named_item's one walk answer. The caller has refreshed the
 * query. */
static bool named_supplied(const DQuery *query, const char *name)
{
    if (query->kind == D_QUERY_DOCUMENT_ALL) return d_all_supplied(query, name);
    if (named_reserved(name)) return false;
    for (size_t i = 0; *name != '\0' && i < query->count; i++)
        if (d_named_match(query->nodes[i], name)) return true;
    return false;
}

/* The start of WebIDL's named property visibility for a collection's key
 * `atom`, before its query is read: the key as a C string the caller
 * frees (*name, NULL for a Symbol or a collection with no names), or -1
 * with an exception. It asks the prototype chain first, and a Proxy there
 * runs the page's code, which may change the tree and replace the query's
 * array; so the caller refreshes after this and reads nothing it gathered
 * before. A name the chain has (`item`, a page's own) is not visible, and
 * answers *name NULL. */
static int named_key(DQuery *query, JSContext *ctx, JSValueConst object, JSAtom atom, const char **name)
{
    *name = NULL;
    if (!query->elements || query->node_list) return 0;
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    if (!JS_IsString(key)) { JS_FreeValue(ctx, key); return 0; }
    JSValue prototype = JS_GetPrototype(ctx, object);
    int reserved = JS_IsException(prototype) ? -1 : JS_IsNull(prototype) ? 0 : JS_HasProperty(ctx, prototype, atom);
    JS_FreeValue(ctx, prototype);
    if (reserved == 0) {
        *name = JS_ToCString(ctx, key);
        if (*name == NULL) reserved = -1;
    }
    JS_FreeValue(ctx, key);
    return reserved < 0 ? -1 : 0;
}

static int own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    DQuery *query = query_receiver(ctx, object);
    if (query == NULL) return -1;
    if (query->ordinary_only) return 0;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    JSValue value = JS_UNDEFINED;
    if (!numeric) {
        const char *name;
        if (named_key(query, ctx, object, atom, &name) < 0) return -1;
        if (name == NULL) return 0;
        /* The prototype chain may have run page code: the query is asked
         * again, after it (query_receiver says whether it still is). */
        if (query_receiver(ctx, object) != query || !refresh(query, ctx)) {
            JS_FreeCString(ctx, name);
            return -1;
        }
        /* Asking whether it has a name (`in`, hasOwnProperty) makes
         * nothing: a wrapper, or the collection a document.all name two
         * elements share answers, is made only for a value. */
        if (desc == NULL) {
            bool supplied = named_supplied(query, name);
            JS_FreeCString(ctx, name);
            return supplied ? 1 : 0;
        }
        value = query->kind == D_QUERY_DOCUMENT_ALL ? d_all_named(query, ctx, name)
            : named_reserved(name) ? JS_NULL : named_item(query, ctx, name, true);
        JS_FreeCString(ctx, name);
        if (JS_IsException(value)) return -1;
        if (JS_IsNull(value)) return 0;
    } else if (!refresh(query, ctx)) {
        return -1;
    } else if (index >= query->count) {
        return 0;
    }
    if (desc == NULL) {
        JS_FreeValue(ctx, value);
        return 1;
    }
    if (numeric) {
        value = entry_at(query, ctx, index);
        if (JS_IsException(value)) return -1;
    }
    /* An options collection's indices are writable: it has an indexed
     * setter (define_property). */
    desc->flags = JS_PROP_CONFIGURABLE | (numeric ? JS_PROP_ENUMERABLE : 0) |
                  (numeric && query->kind == D_QUERY_OPTIONS ? JS_PROP_WRITABLE : 0);
    desc->value = value;
    desc->getter = JS_UNDEFINED;
    desc->setter = JS_UNDEFINED;
    return 1;
}

/* Whether an element of document.all supplies the string key `atom`: 1,
 * 0 (a Symbol too), or -1 with an exception. */
static int all_supplies(DQuery *query, JSContext *ctx, JSAtom atom)
{
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    if (!JS_IsString(key)) { JS_FreeValue(ctx, key); return 0; }
    const char *name = JS_ToCString(ctx, key);
    JS_FreeValue(ctx, key);
    if (name == NULL) return -1;
    int supplied = !refresh(query, ctx) ? -1 : d_all_supplied(query, name) ? 1 : 0;
    JS_FreeCString(ctx, name);
    return supplied;
}

static int define_property(JSContext *ctx, JSValueConst object, JSAtom atom,
                            JSValueConst value, JSValueConst getter, JSValueConst setter, int flags)
{
    DQuery *query = query_receiver(ctx, object);
    if (query == NULL) return -1;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    if (numeric != 0 && query->kind == D_QUERY_OPTIONS && (flags & JS_PROP_HAS_VALUE) != 0 &&
        (flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) == 0) {
        /* An options collection's indexed setter, for a data definition
         * (WebIDL § 3.9.3: an accessor is refused as below). */
        if (!refresh(query, ctx)) return -1;
        return d_options_set_index(query->dom, ctx, query->root, index, value) < 0 ? -1 : 1;
    }
    if (numeric != 0) {
        /* Let the engine interpret THROW/THROW_STRICT against an ordinary
         * nonextensible object, without creating a shadow of a live index. */
        return JS_DefineProperty(ctx, query->dom->index_guard->value, atom,
                                  value, getter, setter, flags | JS_PROP_NO_EXOTIC);
    }
    if (query->kind == D_QUERY_DOCUMENT_ALL) {
        /* WebIDL's [[DefineOwnProperty]]: with no named setter, a new
         * property of a name an element supplies is refused, as the index
         * above is (Object.defineProperty throws, a strict assignment
         * too). The engine asks this only for a property the object does
         * not hold. */
        int supplied = all_supplies(query, ctx, atom);
        if (supplied < 0) return -1;
        if (supplied)
            return JS_DefineProperty(ctx, query->dom->index_guard->value, atom,
                                      value, getter, setter, flags | JS_PROP_NO_EXOTIC);
    }
    return JS_DefineProperty(ctx, object, atom, value, getter, setter, flags | JS_PROP_NO_EXOTIC);
}

/* WebIDL's [[Delete]], asked by the engine only for a key the object does
 * not hold as an ordinary property (an expando deletes as one): a
 * collection has no deleters, so an index in range and a visible supported
 * name answer false, which a strict `delete` throws for, and anything else
 * deletes, true. Chrome 159 answers the same for document.all and the
 * other collections. */
static int delete_property(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    DQuery *query = query_receiver(ctx, object);
    if (query == NULL) return -1;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    if (numeric != 0) {
        if (!refresh(query, ctx)) return -1;
        return index < query->count ? 0 : 1;
    }
    const char *name;
    if (named_key(query, ctx, object, atom, &name) < 0) return -1;
    if (name == NULL) return 1;
    int deleted = query_receiver(ctx, object) != query || !refresh(query, ctx) ? -1
        : named_supplied(query, name) ? 0 : 1;
    JS_FreeCString(ctx, name);
    return deleted;
}

static int prevent_extensions(JSContext *ctx, JSValueConst object)
{
    return query_receiver(ctx, object) != NULL ? 0 : -1;
}

/* A live list's own names: its indices, 0 to `count`. */
int d_index_names(JSContext *ctx, size_t count, JSPropertyEnum **table, uint32_t *length)
{
    if (count > UINT32_MAX || count > SIZE_MAX / sizeof(**table)) {
        d_error(ctx, "QuotaExceededError", "Too many collection entries");
        return -1;
    }
    JSPropertyEnum *entries = count != 0 ? js_malloc(ctx, count * sizeof(*entries)) : NULL;
    if (count != 0 && entries == NULL) return -1;
    for (uint32_t i = 0; i < (uint32_t)count; i++) {
        entries[i].is_enumerable = true;
        entries[i].atom = JS_NewAtomUInt32(ctx, i);
        if (entries[i].atom == JS_ATOM_NULL) {
            while (i != 0) JS_FreeAtom(ctx, entries[--i].atom);
            js_free(ctx, entries);
            return -1;
        }
    }
    *table = entries;
    *length = (uint32_t)count;
    return 0;
}

static int own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    DQuery *query = query_receiver(ctx, object);
    if (query == NULL) return -1;
    if (!refresh(query, ctx)) return -1;
    if (query->kind == D_QUERY_DOCUMENT_ALL) return d_all_names(query, ctx, object, table, length);
    return d_index_names(ctx, query->count, table, length);
}

JSClassExoticMethods d_collection_exotic = {
    .get_own_property = own_property, .get_own_property_names = own_names,
    .define_own_property = define_property, .delete_property = delete_property,
    .prevent_extensions = prevent_extensions
};

/* WebIDL's indexed iterables iterate as arrays do: `[Symbol.iterator]` IS
 * Array.prototype.values, and a NodeList's forEach, entries, keys and values
 * are Array.prototype's own. They read `length` and the indices, which every
 * list here answers. */
int d_iterable(JSContext *ctx, JSValueConst prototype, bool node_list)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue array = JS_GetPropertyStr(ctx, global, "Array");
    JSValue symbol = JS_GetPropertyStr(ctx, global, "Symbol");
    JSValue methods = JS_GetPropertyStr(ctx, array, "prototype");
    JSValue iterator = JS_GetPropertyStr(ctx, symbol, "iterator");
    JS_FreeValue(ctx, global);
    JS_FreeValue(ctx, array);
    JS_FreeValue(ctx, symbol);
    int result = JS_IsException(methods) || JS_IsException(iterator) ? -1 : 0;
    JSAtom key = result == 0 ? JS_ValueToAtom(ctx, iterator) : JS_ATOM_NULL;
    JSValue values = result == 0 ? JS_GetPropertyStr(ctx, methods, "values") : JS_UNDEFINED;
    if (key == JS_ATOM_NULL || JS_IsException(values)) result = -1;
    if (result == 0)
        result = JS_DefinePropertyValue(ctx, prototype, key, JS_DupValue(ctx, values),
                                        JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    static const char *const from_array[] = {"forEach", "entries", "keys", "values"};
    for (size_t i = 0; node_list && result >= 0 && i < sizeof(from_array) / sizeof(from_array[0]); i++) {
        JSValue method = JS_GetPropertyStr(ctx, methods, from_array[i]);
        result = JS_IsException(method) ? -1 :
            JS_DefinePropertyValueStr(ctx, prototype, from_array[i], method,
                                      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
    }
    if (key != JS_ATOM_NULL) JS_FreeAtom(ctx, key);
    JS_FreeValue(ctx, values);
    JS_FreeValue(ctx, iterator);
    JS_FreeValue(ctx, methods);
    return result < 0 ? -1 : 0;
}

int d_collection_install(os64_dom_t *dom, JSContext *ctx, JSValueConst prototype)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return -1;
    if (d_accessor(dom, ctx, prototype, "length", collection_method, 0, false) < 0) return -1;
    if (d_method(dom, ctx, prototype, "item", collection_method, 1, 1) < 0) return -1;
    if (d_iterable(ctx, prototype, false) < 0) return -1;
    return d_method(dom, ctx, prototype, "namedItem", collection_method, 1, 2);
}

/* A static NodeList's item(): its own index, or null. */
static JSValue static_item(JSContext *ctx, JSValueConst self, int argc,
                           JSValueConst *argv, int magic, JSValue *data)
{
    (void)magic;
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    uint32_t index = 0, length = 0;
    if (argc < 1) return JS_ThrowTypeError(ctx, "Missing list index");
    JSValue count = JS_GetPropertyStr(ctx, self, "length");
    if (JS_IsException(count) || JS_ToUint32(ctx, &length, count) < 0 ||
        JS_ToUint32(ctx, &index, argv[0]) < 0) {
        JS_FreeValue(ctx, count);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, count);
    return index < length ? JS_GetPropertyUint32(ctx, self, index) : JS_NULL;
}

/* NodeList's item() for both kinds: a live one (childNodes,
 * getElementsByName) answers as a collection does, a static one from its
 * own indices. */
static JSValue node_list_item(JSContext *ctx, JSValueConst self, int argc,
                              JSValueConst *argv, int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (JS_GetOpaque(self, dom->collection_class) != NULL)
        return collection_method(ctx, self, argc, argv, 1, data);
    return static_item(ctx, self, argc, argv, magic, data);
}

/* NODELIST'S PROTOTYPE (DOM § 4.2.10.1), which both kinds of NodeList have.
 * THE STATIC NODELIST querySelectorAll answers with: what matched when it
 * was asked, never refreshed. So it is an ordinary object, its elements
 * fixed own indices and its `length` fixed (its own, over the prototype's
 * accessor), owned by the engine like any value a script makes. Kept in
 * the registry as a live collection is, a page asking in a loop would hold
 * every answer it ever had until it left. A live NodeList is a collection
 * (childNodes, getElementsByName) given this prototype, whose `length` and
 * item() answer it as a collection's do; it has no namedItem, which is
 * HTMLCollection's. */
int d_static_list_install(os64_dom_t *dom, JSContext *ctx)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return -1;
    JSValue prototype = JS_NewObject(ctx);
    dom->static_list = d_retain(dom, ctx, prototype);
    if (dom->static_list == NULL) return -1;
    if (d_accessor(dom, ctx, prototype, "length", collection_method, 0, false) < 0 ||
        d_method(dom, ctx, prototype, "item", node_list_item, 1, 0) < 0) return -1;
    return d_iterable(ctx, prototype, true);
}

/* A live collection that is a NodeList, not an HTMLCollection. */
static JSValue as_node_list(os64_dom_t *dom, JSContext *ctx, JSValue collection)
{
    if (JS_IsException(collection)) return collection;
    if (JS_SetPrototype(ctx, collection, dom->static_list->value) < 0) {
        JS_FreeValue(ctx, collection);
        return JS_EXCEPTION;
    }
    ((DQuery *)JS_GetOpaque(collection, dom->collection_class))->node_list = true;
    return collection;
}

/* Selectors API (DOM § ParentNode): the elements among `root`'s descendants,
 * in tree order, that some selector in the list matches, `root` being the
 * scoping root `:scope` names. A selector for a pseudo-element matches no
 * element. The first, or (`all`) a static NodeList of every one. */
/* A selector list from a script's string, into `parsed` (the caller frees
 * it). NULL with the exception thrown: a SyntaxError naming the text. */
static garb_selectors_t *selectors_of(os64_dom_t *dom, JSContext *ctx, JSValueConst text,
                                      garb_parsed_t *parsed)
{
    DString string = {0};
    if (!d_string(dom, ctx, text, &string)) return NULL;
    garb_status_t status = garb_parse_values(string.data, string.length, parsed);
    garb_selectors_t *list = status == GARB_OK && !parsed->incomplete
        ? garb_selectors_parse(parsed, parsed->values, parsed->nvalues, dom->document->quirks,
                               !dom->options.modern) : NULL;
    if (list == NULL) {
        bool short_of_memory = status != GARB_OK || parsed->incomplete;
        /* The message names the selector, so a page's record does. */
        size_t size = string.length + 32;
        char *message = short_of_memory ? NULL : d_alloc_kind(dom, size, OS64_DOM_MEM_COLLECTION);
        if (message != NULL)
            os64_snprintf(message, size, "'%s' is not a valid selector", string.data);
        if (message != NULL) d_error(ctx, "SyntaxError", message);
        else d_error(ctx, "QuotaExceededError", "selector quota exceeded");
        d_free(dom, message);
    }
    d_string_free(dom, &string);
    return list;
}

/* Whether some selector in the list, none for a pseudo-element, matches
 * `element` with `scope` as `:scope`. */
static bool any_matches(const garb_selectors_t *list, const os64_html_node_t *element,
                        const os64_html_node_t *scope)
{
    if (element->kind != OS64_HTML_ELEMENT) return false;
    for (int32_t i = 0; i < garb_selectors_count(list); i++)
        if (garb_selector_pseudo(list, i) == GARB_PSEUDO_NONE &&
            garb_selector_matches_in(list, i, element, scope)) return true;
    return false;
}

/* Element.matches (`closest` false): whether the element matches, as its
 * own scope. Element.closest: the element or its nearest ancestor element
 * that matches, `:scope` still the element asked; null if none does. */
JSValue d_selector_test(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                        JSValueConst text, bool closest)
{
    garb_parsed_t parsed = {0};
    garb_selectors_t *list = selectors_of(dom, ctx, text, &parsed);
    if (list == NULL) { garb_free(&parsed); return JS_EXCEPTION; }
    JSValue result = JS_FALSE;
    if (!closest) result = JS_NewBool(ctx, any_matches(list, element, element));
    else {
        result = JS_NULL;
        for (const os64_html_node_t *at = element; at != NULL && at->kind == OS64_HTML_ELEMENT; at = at->parent)
            if (any_matches(list, at, element)) { result = d_wrap(dom, ctx, at); break; }
    }
    garb_free(&parsed);
    return result;
}

JSValue d_select(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                 JSValueConst text, bool all)
{
    garb_parsed_t parsed = {0};
    garb_selectors_t *list = selectors_of(dom, ctx, text, &parsed);
    if (list == NULL) { garb_free(&parsed); return JS_EXCEPTION; }
    const os64_html_node_t *scope = root->kind == OS64_HTML_DOCUMENT ? NULL : root;
    JSValue result = all ? JS_NewObjectProto(ctx, dom->static_list->value) : JS_NULL;
    uint32_t found = 0;
    for (const os64_html_node_t *at = root->first_child; at != NULL && !JS_IsException(result);) {
        bool matched = any_matches(list, at, scope);
        if (matched && !all) {
            result = d_wrap(dom, ctx, at);
            break;
        }
        if (matched) {
            JSValue element = d_wrap(dom, ctx, at);
            if (JS_IsException(element) ||
                JS_DefinePropertyValueUint32(ctx, result, found++, element, JS_PROP_ENUMERABLE) < 0) {
                JS_FreeValue(ctx, result);
                result = JS_EXCEPTION;
                break;
            }
        }
        if (at->first_child != NULL) { at = at->first_child; continue; }
        while (at != root && at->next == NULL) at = at->parent;
        at = at == root ? NULL : at->next;
    }
    garb_free(&parsed);
    if (all && !JS_IsException(result) &&
        JS_DefinePropertyValueStr(ctx, result, "length", JS_NewUint32(ctx, found), 0) < 0) {
        JS_FreeValue(ctx, result);
        result = JS_EXCEPTION;
    }
    return result;
}

JSValue d_special_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                             unsigned kind, const char *named, const DValue *keeper)
{
    char *copy = NULL;
    if (named != NULL) {
        size_t len = os64_strlen(named) + 1;
        copy = d_alloc_kind(dom, len, OS64_DOM_MEM_COLLECTION);
        if (copy == NULL) return d_error(ctx,"QuotaExceededError","DOM named collection quota exceeded");
        os64_memcpy(copy, named, len);
    }
    JSValue result = d_collection(dom, ctx, root, true, true, NULL, keeper);
    if (JS_IsException(result)) { d_free(dom, copy); return result; }
    DQuery *query = JS_GetOpaque(result, dom->collection_class);
    query->kind = kind;
    query->named = copy;
    return result;
}

JSValue d_collection_ns(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root, const char *ns,
                        const char *local)
{
    char *copy = NULL;
    if (ns != NULL) {
        size_t len = os64_strlen(ns) + 1;
        copy = d_alloc_kind(dom, len, OS64_DOM_MEM_COLLECTION);
        if (copy == NULL) return d_error(ctx, "QuotaExceededError", "DOM named collection quota exceeded");
        os64_memcpy(copy, ns, len);
    }
    JSValue result = d_collection(dom, ctx, root, true, true, local, NULL);
    if (JS_IsException(result)) { d_free(dom, copy); return result; }
    DQuery *query = JS_GetOpaque(result, dom->collection_class);
    query->kind = D_QUERY_TAG_NS;
    query->named = copy;
    return result;
}

DQuery *d_table_query(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *owner, unsigned kind)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return NULL;
    /* The owner may be a node no script has touched (a row's table, asked
     * for its rowIndex): its entry is made with its wrapper. */
    JSValue held;
    DValue *entry = d_wrap_record(dom, ctx, owner, &held);
    if (entry == NULL) return NULL;
    /* The record outlives `held`: the registry owns the wrapper. */
    JS_FreeValue(ctx, held);
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) return NULL;
    DQuery **made = kind == D_QUERY_TBODIES ? &more->bodies : &more->members;
    if (*made != NULL) return *made;
    /* Children, but for a table's rows, which reach into its sections,
     * and a map's areas, which may lie anywhere below it. */
    bool descendants = kind == D_QUERY_TABLE_ROWS || kind == D_QUERY_AREAS;
    JSValue value = d_collection(dom, ctx, owner, descendants, true, NULL, entry);
    if (JS_IsException(value)) return NULL;
    DQuery *query = JS_GetOpaque(value, dom->collection_class);
    query->kind = kind;
    *made = query;
    /* The registry holds the collection (its entry); the object made here
     * is the caller's no more. */
    JS_FreeValue(ctx, value);
    return query;
}

bool d_query_items(DQuery *query, JSContext *ctx, const os64_html_node_t *const **nodes, size_t *count)
{
    if (!refresh(query, ctx)) return false;
    *nodes = query->nodes;
    *count = query->count;
    return true;
}

/* getElementsByClassName (`by_name` false) and getElementsByName: live
 * collections of the descendants whose class attribute holds every class
 * the string names, or whose name attribute is the string. */
JSValue d_attribute_collection(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *root,
                               JSValueConst text, bool by_name)
{
    DString string = {0};
    if (!d_string(dom, ctx, text, &string)) return JS_EXCEPTION;
    JSValue result = d_special_collection(dom, ctx, root, by_name ? D_QUERY_NAME : D_QUERY_CLASSES,
                                          string.data, NULL);
    d_string_free(dom, &string);
    /* getElementsByName's answer is a NodeList, getElementsByClassName's an
     * HTMLCollection. */
    return by_name ? as_node_list(dom, ctx, result) : result;
}

/* ── A form's controls (0f's P3b): HTMLFormControlsCollection and
 * RadioNodeList ───────────────────────────────────────────────────────── */

JSValue d_radio_list(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *form, const char *name)
{
    DValue *entry = dom->radio_prototype != NULL ? d_find(dom, form) : NULL;
    for (DQuery *made = entry != NULL ? d_more_peek(entry)->radio_lists : NULL; made != NULL; made = made->radio_next)
        if (os64_streq(made->named, name)) return JS_DupValue(ctx, made->entry->value);
    DValueMore *more = entry != NULL ? d_more(dom, ctx, entry) : NULL;
    if (entry != NULL && more == NULL) return JS_EXCEPTION;
    /* refresh() roots a form's controls at the document its form is in. */
    JSValue value = d_special_collection(dom, ctx, form, D_QUERY_CONTROLS, name, more != NULL ? entry : NULL);
    if (JS_IsException(value)) return value;
    DQuery *query = JS_GetOpaque(value, dom->collection_class);
    query->owner = form;
    if (dom->radio_prototype == NULL) return value;
    query->node_list = true;
    if (JS_SetPrototype(ctx, value, dom->radio_prototype->value) < 0) {
        JS_FreeValue(ctx, value);
        return JS_EXCEPTION;
    }
    if (more != NULL) {
        query->radio_next = more->radio_lists;
        more->radio_lists = query;
    }
    return value;
}

static bool is_radio(const os64_html_node_t *node)
{
    const os64_html_attr_t *type = node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
        node->tag == OS64_HTML_TAG_INPUT ? os64_html_attr(node, "type") : NULL;
    return type != NULL && os64_streq_nocase(type->value, "radio");
}

/* RadioNodeList's `value` (HTML § 2.6.2.4), over its radio buttons alone:
 * read, the first checked one's value, "" for none; set, the first one
 * whose value it is is checked, and none for no such one. The new value is
 * converted before the list is read. */
static JSValue radio_value(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DQuery *query = JS_GetOpaque(self, dom->collection_class);
    if (query == NULL || query->kind != D_QUERY_CONTROLS || query->named == NULL)
        return JS_ThrowTypeError(ctx, "Expected a RadioNodeList");
    bool set = (magic & D_SET) != 0;
    DString wanted = {0};
    if (set && !d_string(dom, ctx, argc > 0 ? argv[0] : JS_UNDEFINED, &wanted)) return JS_EXCEPTION;
    JSValue result = set ? JS_UNDEFINED : JS_NewString(ctx, "");
    if (!refresh(query, ctx)) {
        JS_FreeValue(ctx, result);
        result = JS_EXCEPTION;
    }
    for (size_t i = 0; !JS_IsException(result) && i < query->count; i++) {
        const os64_html_node_t *node = query->nodes[i];
        if (!is_radio(node)) continue;
        const char *text;
        size_t length;
        int64_t status = os64_page_node_value(d_owner(dom, node)->state, node, &text, &length);
        if (status < 0) {
            JS_FreeValue(ctx, result);
            result = d_page_error(ctx, status);
            break;
        }
        if (set) {
            if (length != wanted.length || os64_memcmp(text, wanted.data != NULL ? wanted.data : "", length) != 0)
                continue;
            status = os64_page_node_set_checked(d_owner(dom, node)->state, node, true);
            if (status < 0) result = d_page_error(ctx, status);
            break;
        }
        bool on = false;
        if (os64_page_node_checked(d_owner(dom, node)->state, node, &on) == 0 && on) {
            JS_FreeValue(ctx, result);
            result = JS_NewStringLen(ctx, text, length);
            break;
        }
    }
    d_string_free(dom, &wanted);
    return result;
}

int d_form_collections_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    /* HTMLFormControlsCollection.prototype, over a collection's, with the
     * namedItem that answers a RadioNodeList; its interface object
     * inherits HTMLCollection's, which the interfaces row made. */
    JSValue collection = JS_GetClassProto(ctx, dom->collection_class);
    JSValue controls = JS_NewObjectProto(ctx, collection);
    JS_FreeValue(ctx, collection);
    if (JS_IsException(controls)) return -1;
    dom->controls_prototype = d_retain(dom, ctx, controls);
    if (dom->controls_prototype == NULL ||
        d_method(dom, ctx, controls, "namedItem", collection_method, 1, 3) < 0)
        return -1;
    /* RadioNodeList.prototype, over a NodeList's. */
    JSValue radio = JS_NewObjectProto(ctx, dom->static_list->value);
    if (JS_IsException(radio)) return -1;
    dom->radio_prototype = d_retain(dom, ctx, radio);
    if (dom->radio_prototype == NULL || d_accessor(dom, ctx, radio, "value", radio_value, 0, true) < 0)
        return -1;
    static const struct { const char *name, *parent; bool controls; } kInterfaces[] = {
        {"HTMLFormControlsCollection", "HTMLCollection", true}, {"RadioNodeList", "NodeList", false},
    };
    for (size_t i = 0; i < sizeof(kInterfaces) / sizeof(kInterfaces[0]); i++) {
        JSValue parent = JS_GetPropertyStr(ctx, global, kInterfaces[i].parent);
        if (JS_IsException(parent)) return -1;
        JSValue interface = d_interface_new(ctx, kInterfaces[i].name, 0, NULL,
                                            kInterfaces[i].controls ? controls : radio, parent);
        JS_FreeValue(ctx, parent);
        if (JS_IsException(interface) ||
            JS_DefinePropertyValueStr(ctx, global, kInterfaces[i].name, interface,
                                      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
            return -1;
    }
    return 0;
}

/* ── A document's style sheets: StyleSheetList (CSSOM § 6.2.3) ────────── */

JSValue d_style_sheets(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document)
{
    if (!d_context(dom, ctx, OS64_JS_ABI_ID)) return JS_EXCEPTION;
    DValue *entry = d_find(dom, document);
    if (entry == NULL) return JS_ThrowTypeError(ctx, "Missing node wrapper");
    if (d_more_peek(entry)->style_sheets != NULL) return JS_DupValue(ctx, d_more_peek(entry)->style_sheets->entry->value);
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) return JS_EXCEPTION;
    JSValue value = d_special_collection(dom, ctx, document, D_QUERY_SHEETS, NULL, entry);
    if (JS_IsException(value)) return value;
    DQuery *query = JS_GetOpaque(value, dom->collection_class);
    /* Its entries are reached by index alone, as a NodeList's are. */
    query->node_list = true;
    if (JS_SetPrototype(ctx, value, dom->sheet_list_prototype->value) < 0) {
        JS_FreeValue(ctx, value);
        return JS_EXCEPTION;
    }
    more->style_sheets = query;
    return value;
}

int d_sheet_list_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    /* StyleSheetList.prototype: `length` and item() as a collection's,
     * iterable by its indices, and no names. */
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype)) return -1;
    dom->sheet_list_prototype = d_retain(dom, ctx, prototype);
    if (dom->sheet_list_prototype == NULL ||
        d_accessor(dom, ctx, prototype, "length", collection_method, 0, false) < 0 ||
        d_method(dom, ctx, prototype, "item", collection_method, 1, 1) < 0 || d_iterable(ctx, prototype, false) < 0)
        return -1;
    JSValue interface = d_interface_new(ctx, "StyleSheetList", 0, NULL, prototype, JS_UNDEFINED);
    return JS_IsException(interface) ||
           JS_DefinePropertyValueStr(ctx, global, "StyleSheetList", interface,
                                     JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
}
