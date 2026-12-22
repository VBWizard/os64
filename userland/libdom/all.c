#include "internal.h"

/* document.all: HTML § 2.6.2.1's HTMLAllCollection, every element of its
 * document in tree order, and ECMAScript Annex B.3.6's [[IsHTMLDDA]], which
 * the engine carries as a flag on the object (JS_SetIsHTMLDDA): `typeof`
 * answers "undefined", it converts to false, and it is loosely equal to
 * undefined and null while strictly equal to neither. Every browser has
 * it, and pages test a value with `v || v === document.all`, so a binding
 * without it reads `undefined === document.all` as true and takes every
 * missing value for the collection; it exists in both profiles.
 *
 * The object is of its own class because it is CALLABLE (`document.all(x)`
 * is item(x), the class's `call`), which an HTMLCollection is not. It holds
 * the same DQuery the live collections hold (kind D_QUERY_DOCUMENT_ALL), so
 * `length` and the indices are refreshed and invalidated as theirs are: one
 * version compare on an unchanged tree, one walk after a change. Its exotic
 * methods are the collections' (collection.c), which ask the functions
 * below for its names. A document makes it at the first read
 * of its `all` and keeps it on its entry ([SameObject]), so a page that
 * never reads it pays nothing and a page that reads it on every value pays
 * a slot read. */

static JSClassID all_slot;

JSClassID d_all_class(void)
{
    return os64_js_class_id(&all_slot);
}

enum { ALL_DOCUMENT, ALL_LENGTH, ALL_ITEM, ALL_NAMED_ITEM };

/* HTML's "all"-named elements, whose name attribute names them to
 * document.all as an id does. */
static bool all_named_kind(const os64_html_node_t *node)
{
    if (node->ns != OS64_HTML_NS_HTML) return false;
    switch (node->tag) {
    case OS64_HTML_TAG_A: case OS64_HTML_TAG_BUTTON: case OS64_HTML_TAG_EMBED: case OS64_HTML_TAG_FORM:
    case OS64_HTML_TAG_FRAME: case OS64_HTML_TAG_FRAMESET: case OS64_HTML_TAG_IFRAME: case OS64_HTML_TAG_IMG:
    case OS64_HTML_TAG_INPUT: case OS64_HTML_TAG_MAP: case OS64_HTML_TAG_META: case OS64_HTML_TAG_OBJECT:
    case OS64_HTML_TAG_SELECT: case OS64_HTML_TAG_TEXTAREA:
        return true;
    default:
        return false;
    }
}

bool d_all_named_match(const os64_html_node_t *node, const char *name)
{
    if (node->kind != OS64_HTML_ELEMENT || *name == '\0') return false;
    const os64_html_attr_t *id = os64_html_attr_ns(node, NULL, "id");
    if (id != NULL && os64_streq(id->value, name)) return true;
    const os64_html_attr_t *named = all_named_kind(node) ? os64_html_attr_ns(node, NULL, "name") : NULL;
    return named != NULL && os64_streq(named->value, name);
}

/* Whether `text` is an array index (ECMAScript § 6.1.7): a canonical
 * decimal integer below 2^32 - 1, as d_index_key reads a property key. */
static bool array_index(const char *text, size_t length, uint32_t *result)
{
    if (length == 0 || (text[0] == '0' && length != 1)) return false;
    uint64_t index = 0;
    for (size_t i = 0; i < length; i++) {
        if (text[i] < '0' || text[i] > '9') return false;
        index = index * 10 + (unsigned)(text[i] - '0');
        if (index >= UINT32_MAX) return false;
    }
    *result = (uint32_t)index;
    return true;
}

bool d_all_supplied(const DQuery *query, const char *name)
{
    for (size_t i = 0; *name != '\0' && i < query->count; i++)
        if (d_all_named_match(query->nodes[i], name)) return true;
    return false;
}

/* Its answer is made in the document's realm, as the object itself is
 * (document_all): a parent's script reading a frame's `document.all.x` is
 * answered the frame's HTMLCollection, as Chrome 159 answers it. */
JSValue d_all_named(DQuery *query, JSContext *ctx, const char *name)
{
    JSContext *own = os64_js_query_realm_context(&query->dom->query, query->dom->realm);
    if (own == NULL) {
        if (!JS_HasException(ctx)) d_error(ctx, "InvalidStateError", "Document realm is unavailable");
        return JS_EXCEPTION;
    }
    ctx = own;
    size_t first = query->count, count = 0;
    for (size_t i = 0; *name != '\0' && i < query->count && count < 2; i++)
        if (d_all_named_match(query->nodes[i], name)) {
            if (count++ == 0) first = i;
        }
    if (count == 0) return JS_NULL;
    if (count == 1) return d_wrap(query->dom, ctx, query->nodes[first]);
    /* Two or more: a new live HTMLCollection each time, as the standard
     * and WPT's htmlallcollection.html say, where Chrome answers one object
     * for every lookup of a name (DEBTS: `document.all.x` answers a new
     * collection at every read when two elements are named x). */
    return d_special_collection(query->dom, ctx, query->root, D_QUERY_ALL_NAMED, name, NULL);
}

/* The names, each once, in tree order (an element's id before its name),
 * leaving out a name that is an array index, which reads as an index, and
 * the names WebIDL's named property visibility hides, HTMLAllCollection
 * having no [LegacyOverrideBuiltIns]: one the object holds as an ordinary
 * own property (an expando made before an element took the name), which
 * the engine lists itself and which reads as the expando, and one the
 * prototype chain has, which wins over it. Chrome 159 lists an array
 * index's name and a prototype's too (DEBTS). A page lists these keys
 * rarely; a name is compared with those kept before it.
 *
 * In two phases, because the prototype chain can run the page's code (a
 * Proxy's `has` trap), which can change attributes and the tree and so
 * free the attribute strings and the query's array the walk reads, or end
 * the query. Phase one runs no page code (it reads attributes, makes atoms
 * from C strings and asks the engine for ordinary own properties): it
 * takes the index count and the names into atoms of its own, leaving out
 * the ordinary own properties. Phase two asks the prototype chain of those
 * atoms alone, and nothing after it touches the query or an element. A
 * page that changes the document from a trap is answered the names as they
 * were when the listing began. */
int d_all_names(DQuery *query, JSContext *ctx, JSValueConst object, JSPropertyEnum **table, uint32_t *length)
{
    JSAtom *names = NULL;
    size_t held = 0, capacity = 0;
    int result = 0;
    const size_t indices = query->count;
    for (size_t i = 0; result == 0 && i < query->count; i++) {
        const os64_html_node_t *node = query->nodes[i];
        const os64_html_attr_t *candidates[2] = {
            os64_html_attr_ns(node, NULL, "id"),
            all_named_kind(node) ? os64_html_attr_ns(node, NULL, "name") : NULL,
        };
        for (size_t c = 0; result == 0 && c < 2; c++) {
            const char *text = candidates[c] != NULL ? candidates[c]->value : NULL;
            uint32_t index;
            if (text == NULL || *text == '\0' || array_index(text, os64_strlen(text), &index)) continue;
            JSAtom atom = JS_NewAtom(ctx, text);
            if (atom == JS_ATOM_NULL) { result = -1; break; }
            bool seen = false;
            for (size_t k = 0; !seen && k < held; k++) seen = names[k] == atom;
            if (seen) { JS_FreeAtom(ctx, atom); continue; }
            if (held == capacity) {
                size_t grown = capacity != 0 ? capacity * 2 : 16;
                JSAtom *more = names != NULL ? js_realloc(ctx, names, grown * sizeof(*names))
                                             : js_malloc(ctx, grown * sizeof(*names));
                if (more == NULL) { JS_FreeAtom(ctx, atom); result = -1; break; }
                names = more;
                capacity = grown;
            }
            names[held++] = atom;
        }
    }
    /* An ordinary own property, still in phase one: the exotic answers
     * nothing while the engine looks, and the look runs no page code. */
    size_t kept = 0;
    query->ordinary_only = true;
    for (size_t k = 0; k < held; k++) {
        int own = result == 0 ? JS_GetOwnProperty(ctx, NULL, object, names[k]) : -1;
        if (own < 0) result = -1;
        if (own != 0) JS_FreeAtom(ctx, names[k]);
        else names[kept++] = names[k];
    }
    query->ordinary_only = false;
    held = kept;
    /* Phase two: the prototype chain, which may run page code. */
    JSValue prototype = result == 0 ? JS_GetPrototype(ctx, object) : JS_NULL;
    if (JS_IsException(prototype)) result = -1;
    kept = 0;
    for (size_t k = 0; k < held; k++) {
        int shadowed = result == 0 && !JS_IsNull(prototype) ? JS_HasProperty(ctx, prototype, names[k]) : result;
        if (shadowed < 0) result = -1;
        if (shadowed != 0) JS_FreeAtom(ctx, names[k]);
        else names[kept++] = names[k];
    }
    held = kept;
    JS_FreeValue(ctx, prototype);
    JSPropertyEnum *entries = NULL;
    uint32_t count = 0;
    if (result == 0 && indices + held > UINT32_MAX) {
        d_error(ctx, "QuotaExceededError", "Too many collection entries");
        result = -1;
    }
    if (result == 0) result = d_index_names(ctx, indices, &entries, &count);
    if (result == 0 && held != 0) {
        size_t size = (count + held) * sizeof(*entries);
        JSPropertyEnum *all = entries != NULL ? js_realloc(ctx, entries, size) : js_malloc(ctx, size);
        if (all == NULL) {
            for (uint32_t i = 0; i < count; i++) JS_FreeAtom(ctx, entries[i].atom);
            js_free(ctx, entries);
            result = -1;
        } else {
            /* The table owns the names' atoms from here. */
            for (size_t k = 0; k < held; k++) {
                all[count + k].is_enumerable = false;
                all[count + k].atom = names[k];
            }
            entries = all;
            count += (uint32_t)held;
            held = 0;
        }
    }
    for (size_t k = 0; k < held; k++) JS_FreeAtom(ctx, names[k]);
    js_free(ctx, names);
    if (result < 0) return -1;
    *table = entries;
    *length = count;
    return 0;
}

/* HTML's "getting the 'all'-indexed or named element(s)": item(), and the
 * collection called as a function. No argument, or undefined (an omitted
 * optional DOMString), answers null; else the key's string is an index
 * when it is an array index, and a name otherwise. A non-negative integer
 * is its own index without being made a string. */
static JSValue indexed_or_named(DQuery *query, JSContext *ctx, int argc, JSValueConst *argv)
{
    if (argc < 1 || JS_IsUndefined(argv[0])) return JS_NULL;
    os64_dom_t *dom = query->dom;
    const os64_html_node_t *const *nodes;
    size_t count;
    if (JS_VALUE_GET_TAG(argv[0]) == JS_TAG_INT && JS_VALUE_GET_INT(argv[0]) >= 0) {
        if (!d_query_items(query, ctx, &nodes, &count)) return JS_EXCEPTION;
        uint32_t index = (uint32_t)JS_VALUE_GET_INT(argv[0]);
        return index < count ? d_wrap(dom, ctx, nodes[index]) : JS_NULL;
    }
    DString name = {0};
    if (!d_string(dom, ctx, argv[0], &name)) return JS_EXCEPTION;
    const char *text = name.data != NULL ? name.data : "";
    uint32_t index;
    JSValue result;
    if (!d_query_items(query, ctx, &nodes, &count)) result = JS_EXCEPTION;
    else if (array_index(text, name.length, &index)) result = index < count ? d_wrap(dom, ctx, nodes[index]) : JS_NULL;
    else result = d_all_named(query, ctx, text);
    d_string_free(dom, &name);
    return result;
}

/* The legacy caller: `document.all(x)` is `document.all.item(x)`, whatever
 * `this` is. The class has no constructor bit, so `new` refuses it. */
static JSValue all_call(JSContext *ctx, JSValueConst function, JSValueConst self, int argc, JSValueConst *argv,
                        int flags)
{
    (void)self;
    (void)flags;
    DQuery *query = JS_GetOpaque(function, d_all_class());
    if (query == NULL) return JS_ThrowTypeError(ctx, "Expected an HTMLAllCollection");
    return indexed_or_named(query, ctx, argc, argv);
}

/* A document's `all`: the object kept on its entry, made at the first
 * read in the document's own realm, so every realm that reads it is
 * answered the one object. */
static JSValue document_all(os64_dom_t *dom, JSContext *ctx, JSValueConst self)
{
    JSContext *caller = ctx;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Expected a document");
    DValue *entry = JS_GetOpaque(self, dom->node_class);
    const DQuery *kept = d_more_peek(entry)->all;
    if (kept != NULL) return JS_DupValue(ctx, kept->entry->value);
    dom = entry->dom;
    ctx = os64_js_query_realm_context(&dom->query, dom->realm);
    if (ctx == NULL) {
        if (!JS_HasException(caller)) d_error(caller, "InvalidStateError", "Document realm is unavailable");
        return JS_EXCEPTION;
    }
    DValueMore *more = d_more(dom, ctx, entry);
    if (more == NULL) return JS_EXCEPTION;
    JSValue value = d_collection_of_class(dom, ctx, node, true, true, NULL, entry, d_all_class());
    if (JS_IsException(value)) return value;
    DQuery *query = JS_GetOpaque(value, d_all_class());
    query->kind = D_QUERY_DOCUMENT_ALL;
    JS_SetIsHTMLDDA(ctx, value);
    more->all = query;
    return value;
}

static JSValue all_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                          JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    if (magic == ALL_DOCUMENT) return document_all(dom, ctx, self);
    DQuery *query = JS_GetOpaque(self, d_all_class());
    if (query == NULL) return JS_ThrowTypeError(ctx, "Expected an HTMLAllCollection");
    if (magic == ALL_ITEM) return indexed_or_named(query, ctx, argc, argv);
    if (magic == ALL_LENGTH) {
        const os64_html_node_t *const *nodes;
        size_t count;
        return d_query_items(query, ctx, &nodes, &count) ? JS_NewFloat64(ctx, (double)count) : JS_EXCEPTION;
    }
    /* namedItem(name): a required DOMString, so undefined is "undefined". */
    if (argc < 1) return JS_ThrowTypeError(ctx, "Missing collection name");
    DString name = {0};
    if (!d_string(dom, ctx, argv[0], &name)) return JS_EXCEPTION;
    const os64_html_node_t *const *nodes;
    size_t count;
    JSValue result = d_query_items(query, ctx, &nodes, &count)
        ? d_all_named(query, ctx, name.data != NULL ? name.data : "") : JS_EXCEPTION;
    d_string_free(dom, &name);
    return result;
}

/* The class, HTMLAllCollection.prototype and Document.prototype's `all`.
 * Its operations are enumerable, as WebIDL makes them and Chrome has them
 * (d_idl_members), so a for-in over the collection lists length, item and
 * namedItem after the indices. The prototype's toString tag is set here, in
 * both profiles: a callable object without one reads "[object Function]".
 * Its interface object is
 * the interfaces row's (d_interfaces_install), with the Modern Web's
 * switch, as every interface object is. */
int d_all_install(os64_dom_t *dom, JSContext *ctx)
{
    static const JSClassDef definition = {
        .class_name = "HTMLAllCollection", .finalizer = d_query_finalize, .gc_mark = d_query_mark,
        .call = all_call, .exotic = &d_collection_exotic,
    };
    JSClassID id = d_all_class();
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype)) return -1;
    JSAtom tag = d_string_tag_key(ctx);
    JSValue text = tag != JS_ATOM_NULL ? JS_NewString(ctx, "HTMLAllCollection") : JS_EXCEPTION;
    int result = JS_IsException(text) ? -1 : 0;
    if (result == 0 &&
        (d_accessor(dom, ctx, prototype, "length", all_member, ALL_LENGTH, false) < 0 ||
         d_method(dom, ctx, prototype, "item", all_member, 0, ALL_ITEM) < 0 ||
         d_method(dom, ctx, prototype, "namedItem", all_member, 1, ALL_NAMED_ITEM) < 0 ||
         d_idl_members(ctx, prototype) < 0))
        result = -1;
    /* The tag before the iterator: Chrome lists the prototype's symbols in
     * that order. */
    if (result == 0) {
        result = JS_DefinePropertyValue(ctx, prototype, tag, text, JS_PROP_CONFIGURABLE) < 0 ? -1 : 0;
        text = JS_UNDEFINED;
    }
    if (result == 0) result = d_iterable(ctx, prototype, false);
    JS_FreeValue(ctx, text);
    if (tag != JS_ATOM_NULL) JS_FreeAtom(ctx, tag);
    if (result < 0) {
        JS_FreeValue(ctx, prototype);
        return -1;
    }
    JS_SetClassProto(ctx, id, prototype);
    return d_accessor(dom, ctx, dom->prototypes[D_PROTO_DOCUMENT]->value, "all", all_member, ALL_DOCUMENT, false);
}
