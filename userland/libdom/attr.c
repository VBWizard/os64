#include "internal.h"

/* ELEMENT.ATTRIBUTES (DOM § 4.9.1, NamedNodeMap; § 4.9.2, Attr): the
 * surface jQuery 1.x reads at load (its focusin probe is
 * `e.attributes[name].expando`), and with it the attribute-node methods of
 * Document and Element, whose verbs the map's are. Classic surface, on
 * every page; the two interface objects are the interfaces row's.
 *
 * AN ATTR IS A VIEW OF ITS ELEMENT, NOT A TREE NODE. libhtml's tree holds an
 * element's attributes as a list of names and values on the element, never
 * as nodes, so an Attr is what `style`, `classList` and `dataset` are: a
 * registry entry with no `node`, whose `target` is the element it stands
 * for, given a name (DAttr). The binding keeps an element's Attrs in a
 * table by element, namespace and local name, one per attribute, each made
 * the first time it is asked for, so the same object comes back for as long
 * as the attribute exists. That pair is the identity because it is DOM's:
 * an element holds one attribute of a namespace and local name, while two
 * may share a qualified name in two namespaces (setAttribute('foo') beside
 * setAttributeNS('urn:x', 'foo')). A verb that takes a qualified name finds
 * its attribute by that name, first match, and its Attr by the pair.
 *
 * NOTHING IS HELD ACROSS PAGE CODE. An attached Attr's value is read from
 * libhtml by namespace and local name at every read, never through a
 * pointer kept from an earlier one: libhtml retires an attribute's bytes
 * when its value changes.
 * The map trusts no snapshot: `length`, `item(i)` and every indexed or
 * named property answer the element's list as it is at the call, so a
 * getter that removes an attribute in the middle of a walk is seen by the
 * walk's next step, which is the standard's answer too. The last element
 * walked is kept as an array of its attributes, used only while its list
 * is provably the one copied (the walk's cursor, below), so `length` and
 * the i-th attribute are a step each, and a whole walk over n attributes,
 * forwards or back, is linear in n.
 *
 * DETACHMENT HAPPENS AT THE ONE DOOR. An attribute leaves its element by a
 * removal, and every attribute the binding sets or removes goes through
 * the door, by qualified name (d_set_attr: removeAttribute,
 * toggleAttribute and a dataset delete among them) or by namespace and
 * local name (d_set_attr_ns: removeAttributeNS and removeAttributeNode
 * among them). The parser removes
 * none (it sets an element's attributes as it makes the element, and a
 * second html or body tag only adds the ones the element lacks), and
 * libpage keeps a control's state beside the attribute list, never by
 * removing from it; so the door sees every removal, copies the attribute's
 * last value into the Attr (binding-allocated, charged before the removal
 * is made), and clears its `target`. A detached Attr keeps and takes a
 * value of its own and answers ownerElement null. Its entry is in the
 * binding's registry until os64_dom_free, like every entry, and charged to
 * the binding's budget: a page that makes them without end meets
 * QuotaExceededError, not a leak.
 *
 * THE LAZY BACKSTOP names the invariant if it ever stops being true: an
 * attached Attr whose namespace and local name libhtml no longer finds on
 * its element reads as
 * detached with an empty value, and an active host is told (options.broken, which
 * yonder writes as `FAILED page: an attribute left its element outside
 * libdom`). What it cannot see is an attribute removed and set again
 * outside the door, which reads as the same attribute with its new value.
 *
 * MOVING ONE. setAttributeNode takes a detached Attr onto an element (its
 * stored value set through the door, the Attr made the element's), answers
 * the Attr it replaced, now detached, or null; an Attr of
 * another element is InUseAttributeError, and one of this element is
 * answered as it is.
 *
 * A NAMESPACE GOES WITH THE ATTRIBUTE. The door sets and removes by
 * namespace and local name as well as by qualified name (d_set_attr_ns), so
 * an Attr in a namespace (createAttributeNS, or one an SVG element's
 * `xlink:href` stood for) is set onto an element where it says it belongs.
 * One refusal stands: a set keeps the qualified name of an attribute of
 * that namespace and local name already there, so an Attr whose prefix
 * differs from that attribute's is a NotSupportedError rather than an
 * attribute held under a name the Attr does not have. */

static JSClassID attr_slot, map_slot;

/* An Attr's record, on its own entry (DValue.attr) and, while attached, in
 * the binding's table of attached Attrs (os64_dom.attr_table), chained by
 * `hash_next`. */
struct DAttr {
    struct DAttr *hash_next;
    DValue *entry;
    /* The qualified name and the namespace (NULL: none), both the
     * binding's copies, fixed for the Attr's life. */
    char *name, *ns;
    /* While detached: its value (NULL reads ""), and its node document,
     * NULL for the window's. While attached the element says both. */
    char *value;
    size_t length;
    const os64_html_node_t *document;
    /* Its childNodes, an empty NodeList made when first asked for. */
    DValue *child_nodes;
};
typedef struct DAttr DAttr;

static const char kBroken[] = "an attribute left its element outside libdom";

/* Steps taken along an element's attribute list, the cursor's array and the
 * table's chains, for the DOM host, which holds each kind of whole walk over
 * an element's attributes to a number of steps linear in them. */
static uint64_t s_steps;

uint64_t d_attr_steps(void)
{
    return s_steps;
}

static char *copy_bytes(os64_dom_t *dom, const char *text, size_t length)
{
    char *copy = d_alloc_kind(dom, length + 1, OS64_DOM_MEM_ATTR);
    if (copy == NULL) return NULL;
    os64_memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

static bool ns_equal(const char *a, const char *b)
{
    return a == NULL || b == NULL ? a == b : os64_strcmp(a, b) == 0;
}

const char *d_attr_local(const char *name, const char *ns)
{
    const char *colon = ns != NULL ? os64_strchr(name, ':') : NULL;
    return colon != NULL ? colon + 1 : name;
}

static const os64_html_node_t *window_document(os64_dom_t *dom)
{
    return dom->document->document;
}

/* An HTML element's attribute names are folded as a script names them,
 * as getAttribute folds them (LIBDOM.md § Documents of their own says
 * where that reads an XML document's elements as an HTML one's). */
static bool folds(const os64_html_node_t *element)
{
    return element->ns == OS64_HTML_NS_HTML;
}

/* The attribute a namespace and local name name (DOM's "get an attribute
 * by namespace and local name"), NULL for none. */
static const os64_html_attr_t *attr_ns(const os64_html_node_t *element, const char *ns, const char *local)
{
    for (const os64_html_attr_t *a = element->attrs; a != NULL; a = a->next)
        if (ns_equal(a->ns, ns) && os64_strcmp(d_attr_local(a->name, a->ns), local) == 0) return a;
    return NULL;
}

/* THE TABLE OF ATTACHED ATTRS, by element, namespace and local name (an
 * attribute's identity on its element: two may share a qualified name in
 * two namespaces): what makes finding an attribute's Attr a step or two
 * however many Attrs an element has, so a walk over all of an element's
 * attributes stays linear. Made at install; it doubles when it holds twice
 * its slots, and keeps its size when there is no room to double, its
 * chains growing longer. */
static size_t record_slot(const os64_dom_t *dom, const os64_html_node_t *element, const char *ns,
                          const char *local)
{
    uint64_t key = (uint64_t)(uintptr_t)element * 0x9E3779B97F4A7C15ull;
    for (const unsigned char *at = (const unsigned char *)local; *at != 0; at++)
        key = (key ^ *at) * 0x100000001B3ull;
    for (const unsigned char *at = (const unsigned char *)ns; at != NULL && *at != 0; at++)
        key = (key ^ *at) * 0x100000001B3ull;
    return (size_t)(key ^ (key >> 29)) & (dom->attr_capacity - 1);
}

static size_t rec_slot(const os64_dom_t *dom, const DAttr *rec)
{
    return record_slot(dom, rec->entry->target, rec->ns, d_attr_local(rec->name, rec->ns));
}

static DAttr *record_of(os64_dom_t *dom, const os64_html_node_t *element, const char *ns, const char *local)
{
    dom = d_creation_owner(dom, element);
    for (DAttr *rec = dom->attr_table[record_slot(dom, element, ns, local)]; rec != NULL; rec = rec->hash_next) {
        s_steps++;
        if (rec->entry->target == element && ns_equal(rec->ns, ns) &&
            os64_strcmp(d_attr_local(rec->name, rec->ns), local) == 0)
            return rec;
    }
    return NULL;
}

/* The counts an element's record owns on its attached Attrs (attach). A
 * mark must find the same ones on each of a collection's passes, so this
 * reads the table and moves no counter. */
void d_attrs_mark(JSRuntime *rt, const DValue *element, JS_MarkFunc *mark)
{
    const os64_html_node_t *node = element->node;
    os64_dom_t *dom = d_creation_owner(element->dom, node);
    if (dom == NULL || dom->attr_capacity == 0) return;
    for (const os64_html_attr_t *a = node->attrs; a != NULL; a = a->next) {
        const char *local = d_attr_local(a->name, a->ns);
        for (DAttr *rec = dom->attr_table[record_slot(dom, node, a->ns, local)]; rec != NULL; rec = rec->hash_next)
            if (rec->entry->target == node && ns_equal(rec->ns, a->ns) &&
                os64_strcmp(d_attr_local(rec->name, rec->ns), local) == 0)
                JS_MarkValue(rt, rec->entry->value, mark);
    }
}

/* The Attr made for an attribute the element holds, if any. */
static DAttr *record_for(os64_dom_t *dom, const os64_html_node_t *element, const os64_html_attr_t *a)
{
    return record_of(dom, element, a->ns, d_attr_local(a->name, a->ns));
}

static void record_add(os64_dom_t *dom, DAttr *rec)
{
    dom = d_creation_owner(dom, rec->entry->target);
    if (dom->attr_attached >= dom->attr_capacity * 2) {
        size_t capacity = dom->attr_capacity * 2;
        DAttr **table = capacity <= SIZE_MAX / sizeof(*table) ? d_alloc_kind(dom, capacity * sizeof(*table), OS64_DOM_MEM_ATTR) : NULL;
        if (table != NULL) {
            DAttr **old = dom->attr_table;
            size_t old_capacity = dom->attr_capacity;
            dom->attr_table = table;
            dom->attr_capacity = capacity;
            for (size_t i = 0; i < old_capacity; i++)
                for (DAttr *at = old[i], *next; at != NULL; at = next) {
                    next = at->hash_next;
                    size_t slot = rec_slot(dom, at);
                    at->hash_next = table[slot];
                    table[slot] = at;
                }
            d_free(dom, old);
        }
    }
    size_t slot = rec_slot(dom, rec);
    rec->hash_next = dom->attr_table[slot];
    dom->attr_table[slot] = rec;
    dom->attr_attached++;
}

static void record_remove(os64_dom_t *dom, DAttr *rec)
{
    dom = d_creation_owner(dom, rec->entry->target);
    for (DAttr **at = &dom->attr_table[rec_slot(dom, rec)]; *at != NULL;
         at = &(*at)->hash_next)
        if (*at == rec) {
            *at = rec->hash_next;
            rec->hash_next = NULL;
            dom->attr_attached--;
            return;
        }
}

/* A new Attr, detached, with no value: its record and object belong to
 * the selected binding, including its prototype. The registry holds the
 * object. NULL on allocation failure or an unavailable realm. */
static DAttr *attr_make(os64_dom_t *dom, JSContext *ctx, const char *name, const char *ns)
{
    os64_js_outcome_t access;
    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) return NULL;
    DAttr *rec = d_alloc_kind(dom, sizeof(*rec), OS64_DOM_MEM_ATTR);
    if (rec != NULL) {
        rec->name = copy_bytes(dom, name, os64_strlen(name));
        rec->ns = ns != NULL ? copy_bytes(dom, ns, os64_strlen(ns)) : NULL;
    }
    if (rec == NULL || rec->name == NULL || (ns != NULL && rec->ns == NULL)) {
        if (rec != NULL) { d_free(dom, rec->name); d_free(dom, rec->ns); d_free(dom, rec); }
        d_error(ctx, "QuotaExceededError", "DOM attribute quota exceeded");
        return NULL;
    }
    JSValue object = JS_NewObjectClass(ctx, (int)dom->attr_class);
    DValue *entry = JS_IsException(object) ? NULL : d_retain(dom, ctx, object);
    if (entry == NULL) {
        d_free(dom, rec->name);
        d_free(dom, rec->ns);
        d_free(dom, rec);
        return NULL;
    }
    entry->dom = dom;
    entry->attr = rec;
    rec->entry = entry;
    JS_SetOpaque(object, entry);
    return rec;
}

/* Onto the element, reading its value from the element from now on. The
 * element's record, when the element has a wrapper, owns the Attr's count
 * while it is attached (its mark reports it: d_attrs_mark), and the Attr
 * owns one on that wrapper (`holder`), which ownerElement hands back. */
static void attach(os64_dom_t *dom, DAttr *rec, const os64_html_node_t *element)
{
    rec->entry->target = element;
    record_add(dom, rec);
    os64_html_hold(dom->document, element);
    DValue *owner = d_find(dom, element);
    if (owner != NULL) {
        owner->attrs_attached = true;
        d_view_keep(owner, rec->entry);
    }
    d_free(dom, rec->value);
    rec->value = NULL;
    rec->length = 0;
    rec->document = NULL;
}

/* Off it, keeping `value` (the record's from now on) and the document the
 * element was in. The element's own wrapper holds it (an Attr is reached
 * only through its element's wrapper or its map), so letting go of the
 * Attr's hold reclaims nothing. */
static void detach(os64_dom_t *dom, DAttr *rec, char *value, size_t length)
{
    record_remove(dom, rec);
    const os64_html_node_t *element = rec->entry->target;
    const os64_html_node_t *document = d_node_document(dom, element);
    rec->document = document;
    rec->entry->target = NULL;
    d_view_release(dom->engine, rec->entry);
    os64_html_release(dom->document, element);
    d_free(dom, rec->value);
    rec->value = value;
    rec->length = length;
}

/* The attribute an attached Attr stands for, by its namespace and local
 * name (never its qualified name, which another namespace's attribute may
 * share); NULL when its element no longer holds it. */
static const os64_html_attr_t *rec_attr(const DAttr *rec)
{
    return os64_html_attr_ns(rec->entry->target, rec->ns, d_attr_local(rec->name, rec->ns));
}

/* THE BACKSTOP: an attached Attr whose attribute its element no longer has
 * was removed by something other than the door. It reads as detached with
 * an empty value from here on; an active host hears of the broken rule. */
static void attr_live(os64_dom_t *dom, DAttr *rec)
{
    const os64_html_node_t *element = rec->entry->target;
    if (element == NULL || rec_attr(rec) != NULL) return;
    detach(dom, rec, NULL, 0);
    if (dom->options.broken != NULL && d_provider_enter(dom)) {
        dom->options.broken(dom->options.host_opaque, kBroken);
        d_provider_leave(dom);
    }
}

/* The Attr standing for an attribute `element` has: the one made for its
 * namespace and local name, else a new one. */
static JSValue attr_get(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                        const os64_html_attr_t *a)
{
    dom = d_creation_owner(dom, element);
    DAttr *rec = record_for(dom, element, a);
    if (rec == NULL) {
        rec = attr_make(dom, ctx, a->name, a->ns);
        if (rec == NULL) return JS_EXCEPTION;
        attach(dom, rec, element);
    }
    return JS_DupValue(ctx, rec->entry->value);
}

/* THE DOOR, under its two names: `a` is the attribute the change finds (by
 * qualified name, or by namespace and local name), NULL for none. A removal
 * detaches the Attr made for it, if any, keeping the value it leaves with:
 * copied before it goes (the removal retires libhtml's bytes), and the
 * removal refused when there is no room to copy it. */
static int64_t door(os64_dom_t *dom, const os64_html_node_t *node, const os64_html_attr_t *a, bool by_ns,
                    const char *ns, const char *name, const char *value, size_t length, bool remove)
{
    /* HTML's attribute change steps are for the attribute the change
     * touches, so whether it is in no namespace is taken before the
     * change retires it: the one found, whatever namespace a qualified
     * name found it in, or the one a set adds. A removal that finds
     * nothing changes nothing, and DOM runs no change steps for it. */
    bool steps = a != NULL ? a->ns == NULL : !remove && (!by_ns || ns == NULL);
    DAttr *rec = remove && a != NULL ? record_for(dom, node, a) : NULL;
    size_t kept_length = rec != NULL ? os64_strlen(a->value) : 0;
    char *kept = rec != NULL ? copy_bytes(dom, a->value, kept_length) : NULL;
    if (rec != NULL && kept == NULL) return OS64_HTML_NO_MEMORY;
    int64_t status = by_ns ? os64_page_node_set_attr_ns(d_owner(dom, node)->state, node, ns, name, value, length, remove)
                           : os64_page_node_set_attr(d_owner(dom, node)->state, node, name, value, length, remove);
    if (status < 0) {
        d_free(dom, kept);
        return status;
    }
    if (rec != NULL) detach(dom, rec, kept, kept_length);
    if (steps) d_members_attr_changed(dom, node, name);
    return status;
}

int64_t d_set_attr(os64_dom_t *dom, const os64_html_node_t *node, const char *name,
                   const char *value, size_t length, bool remove)
{
    return door(dom, node, os64_html_attr(node, name), false, NULL, name, value, length, remove);
}

int64_t d_set_attr_ns(os64_dom_t *dom, const os64_html_node_t *node, const char *ns, const char *name,
                      const char *value, size_t length, bool remove)
{
    return door(dom, node, os64_html_attr_ns(node, ns, d_attr_local(name, ns)), true, ns, name, value, length,
                remove);
}

bool d_is_attr(os64_dom_t *dom, JSValueConst value)
{
    return dom->attr_class != 0 && JS_GetOpaque(value, dom->attr_class) != NULL;
}

/* An Attr receiver's record, after the backstop has looked at it. NULL with
 * a TypeError (or the closed binding's error) thrown. */
static DAttr *attr_receiver(JSContext *ctx, JSValueConst self)
{
    DValue *entry = JS_GetOpaque(self, os64_js_class_id(&attr_slot));
    if (entry == NULL || entry->attr == NULL) {
        JS_ThrowTypeError(ctx, "Expected an Attr");
        return NULL;
    }
    if (!d_context(entry->dom, ctx, OS64_JS_ABI_ID)) return NULL;
    attr_live(entry->dom, entry->attr);
    return entry->attr;
}

int d_attr_view(os64_dom_t *dom, JSContext *ctx, JSValueConst value, DAttrView *view)
{
    if (!d_is_attr(dom, value)) return 0;
    DAttr *rec = attr_receiver(ctx, value);
    if (rec == NULL) return -1;
    const os64_html_node_t *element = rec->entry->target;
    view->entry = rec->entry;
    view->element = element;
    view->name = rec->name;
    view->ns = rec->ns;
    view->local = d_attr_local(rec->name, rec->ns);
    view->value = element != NULL ? rec_attr(rec)->value :
                  rec->value != NULL ? rec->value : "";
    view->length = element != NULL ? os64_strlen(view->value) : rec->length;
    return 1;
}

/* Its value: the element's, read by namespace and local name, while attached. */
static JSValue attr_value(JSContext *ctx, const DAttr *rec)
{
    const os64_html_node_t *element = rec->entry->target;
    if (element != NULL) return JS_NewString(ctx, rec_attr(rec)->value);
    return JS_NewStringLen(ctx, rec->value != NULL ? rec->value : "", rec->length);
}

/* DOM's "set an existing attribute value": the element's attribute through
 * the door while attached, else the Attr's own. `text` is converted before
 * the Attr is looked at, since converting it runs page code that may move
 * the Attr. */
static JSValue attr_value_set(os64_dom_t *dom, JSContext *ctx, DAttr *rec, DString *text)
{
    attr_live(dom, rec);
    const os64_html_node_t *element = rec->entry->target;
    if (element != NULL) {
        int64_t status = d_set_attr_ns(dom, element, rec->ns, rec->name, text->data, text->length, false);
        return status < 0 ? d_html_error(ctx, status) : JS_UNDEFINED;
    }
    d_free(dom, rec->value);
    rec->value = text->data;
    rec->length = text->length;
    text->data = NULL;
    return JS_UNDEFINED;
}

/* A value a Node member takes as a node: a tree node of this document or an
 * Attr, or (`nullable`) null or undefined, which WebIDL converts to null
 * for a `Node?`. 0, or -1 with the TypeError thrown. */
static int node_argument(os64_dom_t *dom, JSContext *ctx, JSValueConst value, bool nullable)
{
    if (d_is_attr(dom, value) || (nullable && (JS_IsNull(value) || JS_IsUndefined(value)))) return 0;
    return d_node(dom, ctx, value) != NULL ? 0 : -1;
}

/* ── Attr's members, and Node's as an Attr answers them ───────────────── */

enum {
    A_NAME, A_LOCAL_NAME, A_PREFIX, A_NAMESPACE, A_VALUE, A_OWNER_ELEMENT, A_SPECIFIED,
    A_NODE_TYPE, A_NODE_VALUE, A_TEXT_CONTENT, A_NO_NODE, A_OWNER_DOCUMENT, A_CHILD_NODES,
    A_CONNECTED, A_APPEND, A_INSERT, A_REPLACE, A_REMOVE_CHILD, A_CLONE, A_HAS_CHILDREN, A_CONTAINS,
    A_ROOT, A_BASE_URI, A_NORMALIZE,
    /* Node's namespace lookups, each D_NS_* added to the first. */
    A_NAMESPACE_LOOKUP
};

static JSValue empty_child_nodes(os64_dom_t *dom, JSContext *ctx, DAttr *rec)
{
    dom = rec->entry->dom;
    if (rec->child_nodes == NULL) {
        JSValue list = JS_NewObjectProto(ctx, dom->static_list->value);
        if (JS_IsException(list)) return list;
        if (JS_DefinePropertyValueStr(ctx, list, "length", JS_NewUint32(ctx, 0), 0) < 0) {
            JS_FreeValue(ctx, list);
            return JS_EXCEPTION;
        }
        rec->child_nodes = d_retain(dom, ctx, list);
        if (rec->child_nodes == NULL) return JS_EXCEPTION;
    }
    return JS_DupValue(ctx, rec->child_nodes->value);
}

/* An Attr's node document: its element's, or for a detached one the one it
 * records, the window's when it records none. */
static const os64_html_node_t *attr_document(os64_dom_t *dom, const DAttr *rec)
{
    const os64_html_node_t *element = rec->entry->target;
    if (element != NULL) return d_node_document(dom, element);
    return rec->document != NULL ? rec->document : window_document(rec->entry->dom);
}

/* DOM § 4.4, "clone a node": a detached Attr of the same name, namespace
 * and value, whose node document is `document`. */
static JSValue attr_clone(os64_dom_t *dom, JSContext *ctx, DAttr *rec, const os64_html_node_t *document)
{
    dom = d_owner(dom, document);
    const os64_html_node_t *element = rec->entry->target;
    const char *value = element != NULL ? rec_attr(rec)->value :
                        rec->value != NULL ? rec->value : "";
    size_t length = element != NULL ? os64_strlen(value) : rec->length;
    char *copy = copy_bytes(dom, value, length);
    if (copy == NULL) return d_error(ctx, "QuotaExceededError", "DOM attribute quota exceeded");
    DAttr *made = attr_make(dom, ctx, rec->name, rec->ns);
    if (made == NULL) { d_free(dom, copy); return JS_EXCEPTION; }
    made->value = copy;
    made->length = length;
    made->document = document;
    return JS_DupValue(ctx, made->entry->value);
}

JSValue d_attr_import(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const os64_html_node_t *document)
{
    DAttr *rec = attr_receiver(ctx, value);
    return rec != NULL ? attr_clone(dom, ctx, rec, document) : JS_EXCEPTION;
}

/* An Attr on an element is taken off it first, through the door, as other
 * browsers adopt one; DOM's adopt leaves it on its element with another
 * node document, which an attached Attr here cannot have (its document is
 * its element's). */
int d_attr_adopt(os64_dom_t *dom, JSContext *ctx, JSValueConst value, const os64_html_node_t *document)
{
    DAttr *rec = attr_receiver(ctx, value);
    if (rec == NULL) return -1;
    const os64_html_node_t *element = rec->entry->target;
    if (element != NULL) {
        int64_t status = d_set_attr_ns(dom, element, rec->ns, rec->name, NULL, 0, true);
        if (status < 0) { d_html_error(ctx, status); return -1; }
    }
    rec->document = document;
    return 0;
}

/* `text`, about to be `element`'s attribute `rec`'s value, judged as that
 * attribute's (d_trusted_attribute_text), and what is answered put in its
 * place. False with an exception pending. The judging may have given the
 * Attr to another element, or to none. */
static bool attr_text_judged(os64_dom_t *dom, JSContext *ctx, const DAttr *rec, const os64_html_node_t *element,
                             DString *text, const DTrustedSink *sink)
{
    os64_dom_t *judge = d_owner(dom, element);
    if (!d_trusted_asks(judge)) return true;
    JSValue string = JS_NewStringLen(ctx, text->data != NULL ? text->data : "", text->length);
    if (JS_IsException(string)) return false;
    JSValue given = d_trusted_attribute_text(judge, ctx, element, rec->ns, d_attr_local(rec->name, rec->ns), string,
                                             sink);
    JS_FreeValue(ctx, string);
    if (JS_IsException(given)) return false;
    d_string_free(dom, text);
    *text = (DString){0};
    bool converted = d_string(dom, ctx, given, text);
    JS_FreeValue(ctx, given);
    return converted;
}

static JSValue attr_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                           int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    JSValueConst arg = argc > 0 ? argv[0] : JS_UNDEFINED;
    if (set) {
        /* The value converted first (it may run page code), then the Attr
         * looked at: `value` is a DOMString, and nodeValue and textContent
         * are nullable ones, null and undefined the empty string.
         * textContent, Node's, takes a TrustedScript too. On an element
         * each is a sink of the attribute's kind, whatever it was given,
         * since the text is all an Attr keeps (TRUSTED_TYPES.md § 3.1, row
         * 12). */
        if (JS_GetOpaque(self, dom->attr_class) == NULL) return JS_ThrowTypeError(ctx, "Expected an Attr");
        DString text = {0};
        bool empty = magic != A_VALUE && (JS_IsNull(arg) || JS_IsUndefined(arg));
        if (!empty && !(magic == A_TEXT_CONTENT
                        ? d_trusted_string(dom, NULL, ctx, arg, D_TRUSTED_SCRIPT, NULL, &text)
                        : d_string(dom, ctx, arg, &text)))
            return JS_EXCEPTION;
        DAttr *rec = attr_receiver(ctx, self);
        if (rec != NULL && rec->entry->target != NULL) {
            const DTrustedSink *sink = magic == A_VALUE ? D_SINK_OF("Attr", "value", D_SINK_SET, D_EMPTY_NONE)
                : magic == A_NODE_VALUE ? D_SINK_OF("Node", "nodeValue", D_SINK_SET, D_EMPTY_NONE)
                                        : D_SINK_OF("Node", "textContent", D_SINK_SET, D_EMPTY_NONE);
            if (!attr_text_judged(dom, ctx, rec, rec->entry->target, &text, sink)) {
                d_string_free(dom, &text);
                return JS_EXCEPTION;
            }
            rec = attr_receiver(ctx, self);
        }
        JSValue result = rec == NULL ? JS_EXCEPTION : attr_value_set(dom, ctx, rec, &text);
        d_string_free(dom, &text);
        return result;
    }
    /* An Attr is in no tree, so it is its own root (DOM § 4.4); the
     * options are converted first, as the arguments always are. */
    if (magic == A_ROOT) {
        if (JS_GetOpaque(self, dom->attr_class) == NULL) return JS_ThrowTypeError(ctx, "Expected an Attr");
        if (d_root_options(ctx, argc, argv) < 0) return JS_EXCEPTION;
        return attr_receiver(ctx, self) != NULL ? JS_DupValue(ctx, self) : JS_EXCEPTION;
    }
    DAttr *rec = attr_receiver(ctx, self);
    if (rec == NULL) return JS_EXCEPTION;
    const os64_html_node_t *element = rec->entry->target;
    switch (magic) {
    case A_NAME: return JS_NewString(ctx, rec->name);
    case A_LOCAL_NAME: return JS_NewString(ctx, d_attr_local(rec->name, rec->ns));
    case A_PREFIX: {
        const char *local = d_attr_local(rec->name, rec->ns);
        return local == rec->name ? JS_NULL : JS_NewStringLen(ctx, rec->name, (size_t)(local - rec->name) - 1);
    }
    case A_NAMESPACE: return rec->ns != NULL ? JS_NewString(ctx, rec->ns) : JS_NULL;
    case A_VALUE: case A_NODE_VALUE: case A_TEXT_CONTENT: return attr_value(ctx, rec);
    case A_OWNER_ELEMENT: return element != NULL ? d_wrap(dom, ctx, element) : JS_NULL;
    case A_SPECIFIED: return JS_TRUE;
    case A_NODE_TYPE: return JS_NewInt32(ctx, 2);
    case A_NO_NODE: return JS_NULL;
    case A_OWNER_DOCUMENT: return d_wrap(dom, ctx, attr_document(dom, rec));
    case A_BASE_URI:
        return d_base_uri(dom, ctx, element != NULL ? element :
                                    rec->document != NULL ? rec->document : window_document(rec->entry->dom));
    case A_CHILD_NODES: return empty_child_nodes(dom, ctx, rec);
    case A_CONNECTED: case A_HAS_CHILDREN: return JS_FALSE;
    /* No children, so no text to join. */
    case A_NORMALIZE: return JS_UNDEFINED;
    case A_APPEND: case A_INSERT: case A_REPLACE:
        /* DOM's pre-insert and replace refuse an Attr as the parent before
         * looking at anything else; the arguments are WebIDL's Nodes. */
        if (argc < (magic == A_APPEND ? 1 : 2)) return JS_ThrowTypeError(ctx, "Missing node argument");
        if (node_argument(dom, ctx, argv[0], false) < 0 ||
            (magic != A_APPEND && node_argument(dom, ctx, argv[1], magic == A_INSERT) < 0))
            return JS_EXCEPTION;
        return d_error(ctx, "HierarchyRequestError", "An Attr has no children");
    case A_REMOVE_CHILD:
        if (argc < 1) return JS_ThrowTypeError(ctx, "Missing node argument");
        if (node_argument(dom, ctx, argv[0], false) < 0) return JS_EXCEPTION;
        return d_error(ctx, "NotFoundError", "Node is not a child of this parent");
    case A_CLONE: {
        int deep = JS_ToBool(ctx, arg);
        if (deep < 0) return JS_EXCEPTION;
        /* Converting `deep` runs no page code a boolean could not. */
        return attr_clone(dom, ctx, rec, attr_document(dom, rec));
    }
    case A_CONTAINS:
        if (JS_IsNull(arg) || JS_IsUndefined(arg)) return JS_FALSE;
        if (node_argument(dom, ctx, arg, false) < 0) return JS_EXCEPTION;
        return JS_NewBool(ctx, JS_VALUE_GET_PTR(arg) == JS_VALUE_GET_PTR(self));
    /* DOM § 4.4: an Attr's lookups are its element's, none while detached. */
    case A_NAMESPACE_LOOKUP + D_NS_LOOKUP_PREFIX: case A_NAMESPACE_LOOKUP + D_NS_LOOKUP_URI:
    case A_NAMESPACE_LOOKUP + D_NS_IS_DEFAULT:
        return d_namespace_lookup(dom, ctx, element, magic - A_NAMESPACE_LOOKUP, argc, argv);
    default: return JS_ThrowTypeError(ctx, "Unknown Attr member");
    }
}

/* ── The attribute-node methods: Document's and Element's, and the map's ── */

enum {
    M_CREATE, M_CREATE_NS, M_GET, M_GET_NS, M_SET, M_SET_NS, M_REMOVE_NODE,
    M_ITEM, M_REMOVE_NAMED, M_REMOVE_NAMED_NS, M_LENGTH, M_ATTRIBUTES,
    M_GET_VALUE_NS, M_HAS_NS, M_SET_VALUE_NS, M_REMOVE_NS
};

#define NS_XML "http://www.w3.org/XML/1998/namespace"
#define NS_XMLNS "http://www.w3.org/2000/xmlns/"

static bool same(const char *text, size_t length, const char *word)
{
    size_t n = os64_strlen(word);
    return length == n && os64_memcmp(text, word, n) == 0;
}

/* DOM's "validate and extract" for an attribute named `name` in namespace
 * `ns` (`has_ns` false: none), for createAttributeNS and setAttributeNS:
 * split at the first colon as createDocument splits an element's name
 * (implementation.c), the part before a valid prefix and the rest a valid
 * attribute local name, else InvalidCharacterError; then the namespace
 * rules in the standard's order (a prefix with no namespace, `xml` outside
 * the XML namespace, `xmlns` outside the XMLNS one and the XMLNS one
 * without it), each a NamespaceError. JS_UNDEFINED, or the refusal thrown. */
static JSValue attribute_extract(JSContext *ctx, bool has_ns, const DString *ns, const DString *name)
{
    const char *colon = os64_strchr(name->data, ':');
    size_t prefix = colon != NULL ? (size_t)(colon - name->data) : 0;
    const char *local = colon != NULL ? colon + 1 : name->data;
    bool xmlns = same(name->data, name->length, "xmlns") || (colon != NULL && same(name->data, prefix, "xmlns"));
    bool is_xmlns_ns = has_ns && same(ns->data, ns->length, NS_XMLNS);
    if ((colon != NULL && !d_prefix_valid(name->data, prefix)) || !d_attribute_name_valid(local))
        return d_error(ctx, "InvalidCharacterError", "That is not an attribute's qualified name");
    if ((colon != NULL && !has_ns) ||
        (colon != NULL && same(name->data, prefix, "xml") && !(has_ns && same(ns->data, ns->length, NS_XML))) ||
        xmlns != is_xmlns_ns)
        return d_error(ctx, "NamespaceError", "That name and namespace do not go together");
    return JS_UNDEFINED;
}

/* createAttribute(localName): a name setAttribute would take, folded in an
 * HTML document; createAttributeNS(namespace, qualifiedName): DOM's
 * "validate and extract" for an attribute, split at the first colon as
 * createDocument splits an element's name (implementation.c), the local
 * part an attribute's name, then the namespace rules, each a
 * NamespaceError. Either is born detached, in this document, valued "". */
static JSValue create_attribute(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *document,
                                int magic, int argc, JSValueConst *argv)
{
    dom = d_owner(dom, document);
    if (argc < (magic == M_CREATE ? 1 : 2)) return JS_ThrowTypeError(ctx, "Missing attribute name");
    DString ns = {0}, name = {0};
    bool has_ns = magic == M_CREATE_NS && !JS_IsNull(argv[0]) && !JS_IsUndefined(argv[0]);
    if (has_ns && !d_string(dom, ctx, argv[0], &ns)) return JS_EXCEPTION;
    if (!d_string(dom, ctx, argv[magic == M_CREATE ? 0 : 1], &name)) {
        d_string_free(dom, &ns);
        return JS_EXCEPTION;
    }
    if (has_ns && ns.length == 0) has_ns = false;
    JSValue result = JS_UNDEFINED;
    if (magic == M_CREATE) {
        if (!d_attribute_name_valid(name.data))
            result = d_error(ctx, "InvalidCharacterError", "Invalid attribute name");
        else if (d_document_type(dom, document) == D_DOCUMENT_HTML) d_fold(name.data);
    } else {
        result = attribute_extract(ctx, has_ns, &ns, &name);
    }
    DAttr *rec = JS_IsUndefined(result) ? attr_make(dom, ctx, name.data, has_ns ? ns.data : NULL) : NULL;
    d_string_free(dom, &name);
    d_string_free(dom, &ns);
    if (rec == NULL) return JS_EXCEPTION;
    rec->document = document;
    return JS_DupValue(ctx, rec->entry->value);
}

/* `rec`, the Attr `value` is, set on `element`, its text `judged` when a
 * check answered one, else its own. */
static JSValue attribute_node_set(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                                  JSValueConst value, DAttr *rec, const DString *judged)
{
    const os64_html_node_t *at = rec->entry->target;
    if (at != NULL && at != element)
        return d_error(ctx, "InUseAttributeError", "That Attr belongs to another element");
    if (at == element) return JS_DupValue(ctx, value);
    /* The attribute it replaces is the one of its namespace and local name,
     * and the door sets it by those. A set keeps the qualified name of the
     * attribute already there, so one under another prefix would be held
     * under a name the Attr does not have: that one is refused. */
    const os64_html_attr_t *old = attr_ns(element, rec->ns, d_attr_local(rec->name, rec->ns));
    if (old != NULL && os64_strcmp(old->name, rec->name) != 0)
        return d_error(ctx, "NotSupportedError",
                       "This element holds that attribute under another prefix than the Attr's");
    /* Everything that can be refused is asked for before the tree changes:
     * the Attr the old attribute goes as, its last value, and the handler
     * slot an on<type> name takes. */
    JSValue previous = old != NULL ? attr_get(dom, ctx, element, old) : JS_NULL;
    if (JS_IsException(previous)) return previous;
    DAttr *gone = old != NULL ? record_for(dom, element, old) : NULL;
    size_t kept_length = gone != NULL ? os64_strlen(old->value) : 0;
    char *kept = gone != NULL ? copy_bytes(dom, old->value, kept_length) : NULL;
    if (gone != NULL && kept == NULL) {
        JS_FreeValue(ctx, previous);
        return d_error(ctx, "QuotaExceededError", "DOM attribute quota exceeded");
    }
    /* An event handler content attribute is one in no namespace. */
    if (rec->ns == NULL && d_handler_attribute_set(dom, ctx, element, rec->name) < 0) {
        d_free(dom, kept);
        JS_FreeValue(ctx, previous);
        return JS_EXCEPTION;
    }
    const char *text = judged != NULL ? judged->data : rec->value;
    size_t length = judged != NULL ? judged->length : rec->length;
    int64_t status = d_set_attr_ns(dom, element, rec->ns, rec->name, text != NULL ? text : "", length, false);
    if (status < 0) {
        d_free(dom, kept);
        JS_FreeValue(ctx, previous);
        return d_html_error(ctx, status);
    }
    if (gone != NULL) detach(dom, gone, kept, kept_length);
    attach(dom, rec, element);
    return previous;
}

/* setAttributeNode(attr), setAttributeNodeNS, setNamedItem and
 * setNamedItemNS (DOM § 4.9, "set an attribute"). An Attr whose name the
 * Trusted Types table has is a sink, its text judged first: what is judged
 * is what is set, and everything about the Attr and the element is read
 * after. One already on this element is asked about too, and what the
 * policy answers is dropped, as in Chrome (chrome_hand_several.txt). */
static JSValue set_attribute_node(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                                  JSValueConst value, const DTrustedSink *sink)
{
    DAttr *rec = d_is_attr(dom, value) ? attr_receiver(ctx, value) : NULL;
    if (rec == NULL) {
        if (!JS_HasException(ctx)) JS_ThrowTypeError(ctx, "Expected an Attr");
        return JS_EXCEPTION;
    }
    DString judged = {0};
    bool asked = d_trusted_asks(d_owner(dom, element));
    if (asked) {
        attr_live(dom, rec);
        JSValue own = attr_value(ctx, rec);
        bool converted = !JS_IsException(own) && d_string(dom, ctx, own, &judged);
        JS_FreeValue(ctx, own);
        if (!converted) return JS_EXCEPTION;
        rec = attr_text_judged(dom, ctx, rec, element, &judged, sink) ? attr_receiver(ctx, value) : NULL;
    }
    JSValue result = rec == NULL ? JS_EXCEPTION
        : attribute_node_set(dom, ctx, element, value, rec, asked ? &judged : NULL);
    d_string_free(dom, &judged);
    return result;
}

/* removeAttributeNode(attr): this element's own, removed and answered,
 * detached; anything else NotFoundError. */
static JSValue remove_attribute_node(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element,
                                     JSValueConst value)
{
    DAttr *rec = d_is_attr(dom, value) ? attr_receiver(ctx, value) : NULL;
    if (rec == NULL) {
        if (!JS_HasException(ctx)) JS_ThrowTypeError(ctx, "Expected an Attr");
        return JS_EXCEPTION;
    }
    if (rec->entry->target != element) return d_error(ctx, "NotFoundError", "That Attr is not this element's");
    int64_t status = d_set_attr_ns(dom, element, rec->ns, rec->name, NULL, 0, true);
    return status < 0 ? d_html_error(ctx, status) : JS_DupValue(ctx, value);
}

/* The attribute a script's qualified name names on `element`: folded for
 * an HTML element, first match. */
static const os64_html_attr_t *attr_named(const os64_html_node_t *element, DString *name)
{
    if (folds(element)) d_fold(name->data);
    return os64_html_attr(element, name->data);
}

/* getNamedItemNS and friends' (namespace, localName): the namespace's null
 * and "" are none. 0, or -1 with the exception pending. */
static int ns_arguments(os64_dom_t *dom, JSContext *ctx, int argc, JSValueConst *argv,
                        DString *ns, DString *local)
{
    if (argc < 2) { JS_ThrowTypeError(ctx, "Missing namespace and local name"); return -1; }
    if (!JS_IsNull(argv[0]) && !JS_IsUndefined(argv[0]) && !d_string(dom, ctx, argv[0], ns)) return -1;
    if (!d_string(dom, ctx, argv[1], local)) { d_string_free(dom, ns); return -1; }
    if (ns->data != NULL && ns->length == 0) d_string_free(dom, ns);
    return 0;
}

/* setAttributeNS(namespace, qualifiedName, value) (DOM § 4.9): validate and
 * extract, then set the attribute of that namespace and local name, an
 * existing one keeping its own prefix. Not folded, as an HTML element's
 * setAttribute is. An on<type> name in no namespace takes its handler
 * slot first, as setAttribute's does. */
static JSValue set_attribute_ns(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element, int argc,
                                JSValueConst *argv)
{
    if (argc < 3) return JS_ThrowTypeError(ctx, "setAttributeNS needs a namespace, a name and a value");
    DString ns = {0}, name = {0}, value = {0};
    bool has_ns = !JS_IsNull(argv[0]) && !JS_IsUndefined(argv[0]);
    if (has_ns && !d_string(dom, ctx, argv[0], &ns)) return JS_EXCEPTION;
    JSValue result = JS_UNDEFINED;
    if (!d_string(dom, ctx, argv[1], &name)) result = JS_EXCEPTION;
    if (has_ns && ns.length == 0) has_ns = false;
    if (JS_IsUndefined(result)) {
        /* The value of an attribute the Trusted Types table names is a
         * sink (TRUSTED_TYPES.md § 3.1, row 12), looked up by its local
         * name. */
        const char *colon = os64_strchr(name.data, ':');
        JSValue given = d_trusted_attribute_text(d_owner(dom, element), ctx, element, has_ns ? ns.data : NULL,
                                                 colon != NULL ? colon + 1 : name.data, argv[2],
                                                 D_SINK_OF("Element", "setAttributeNS", D_SINK_CALL,
                                                           D_EMPTY_NONE));
        if (JS_IsException(given) || !d_string(dom, ctx, given, &value)) result = JS_EXCEPTION;
        JS_FreeValue(ctx, given);
    }
    if (JS_IsUndefined(result)) result = attribute_extract(ctx, has_ns, &ns, &name);
    if (JS_IsUndefined(result) && !has_ns && d_handler_attribute_set(dom, ctx, element, name.data) < 0)
        result = JS_EXCEPTION;
    if (JS_IsUndefined(result)) {
        int64_t status = d_set_attr_ns(dom, element, has_ns ? ns.data : NULL, name.data, value.data, value.length,
                                       false);
        if (status < 0) result = d_html_error(ctx, status);
    }
    d_string_free(dom, &value);
    d_string_free(dom, &name);
    d_string_free(dom, &ns);
    return result;
}

/* The verbs, on an element (Element's methods, and the map's, whose
 * element is its own). */
static JSValue element_verb(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element, bool map, int magic,
                            int argc, JSValueConst *argv)
{
    if (magic == M_SET || magic == M_SET_NS) {
        if (argc < 1) return JS_ThrowTypeError(ctx, "Missing Attr argument");
        static const DTrustedSink kSets[2][2] = {
            {{"", "Element", "setAttributeNode", D_SINK_CALL, D_EMPTY_NONE},
             {"", "Element", "setAttributeNodeNS", D_SINK_CALL, D_EMPTY_NONE}},
            {{"", "NamedNodeMap", "setNamedItem", D_SINK_CALL, D_EMPTY_NONE},
             {"", "NamedNodeMap", "setNamedItemNS", D_SINK_CALL, D_EMPTY_NONE}},
        };
        return set_attribute_node(dom, ctx, element, argv[0], &kSets[map][magic == M_SET_NS]);
    }
    if (magic == M_REMOVE_NODE) {
        if (argc < 1) return JS_ThrowTypeError(ctx, "Missing Attr argument");
        return remove_attribute_node(dom, ctx, element, argv[0]);
    }
    if (magic == M_SET_VALUE_NS) return set_attribute_ns(dom, ctx, element, argc, argv);
    if (magic == M_GET_VALUE_NS || magic == M_HAS_NS || magic == M_REMOVE_NS) {
        /* getAttributeNS, hasAttributeNS, removeAttributeNS (DOM § 4.9):
         * the attribute of that namespace and local name. */
        DString ns = {0}, local = {0};
        if (ns_arguments(dom, ctx, argc, argv, &ns, &local) < 0) return JS_EXCEPTION;
        const os64_html_attr_t *a = attr_ns(element, ns.data, local.data);
        JSValue result = magic == M_HAS_NS ? JS_NewBool(ctx, a != NULL)
                       : magic == M_GET_VALUE_NS ? (a != NULL ? JS_NewString(ctx, a->value) : JS_NULL)
                                                 : JS_UNDEFINED;
        if (magic == M_REMOVE_NS && a != NULL) {
            /* Addressed by the attribute's own qualified name, copied: the
             * removal retires libhtml's bytes. */
            char *name = copy_bytes(dom, a->name, os64_strlen(a->name));
            int64_t status = name == NULL ? OS64_HTML_NO_MEMORY
                                          : d_set_attr_ns(dom, element, ns.data, name, NULL, 0, true);
            d_free(dom, name);
            if (status < 0) result = d_html_error(ctx, status);
        }
        d_string_free(dom, &ns);
        d_string_free(dom, &local);
        return result;
    }
    if (magic == M_GET_NS || magic == M_REMOVE_NAMED_NS) {
        DString ns = {0}, local = {0};
        if (ns_arguments(dom, ctx, argc, argv, &ns, &local) < 0) return JS_EXCEPTION;
        const os64_html_attr_t *a = attr_ns(element, ns.data, local.data);
        d_string_free(dom, &ns);
        d_string_free(dom, &local);
        if (a == NULL)
            return magic == M_GET_NS ? JS_NULL : d_error(ctx, "NotFoundError", "No such attribute");
        if (magic == M_GET_NS) return attr_get(dom, ctx, element, a);
        /* The Attr's own copies of its namespace and name address the
         * removal: the removal retires libhtml's bytes. */
        JSValue gone = attr_get(dom, ctx, element, a);
        if (JS_IsException(gone)) return gone;
        DAttr *rec = record_for(dom, element, a);
        int64_t status = d_set_attr_ns(dom, element, rec->ns, rec->name, NULL, 0, true);
        if (status < 0) { JS_FreeValue(ctx, gone); return d_html_error(ctx, status); }
        return gone;
    }
    /* M_GET and M_REMOVE_NAMED: a qualified name. */
    if (argc < 1) return JS_ThrowTypeError(ctx, "Missing attribute name");
    DString name = {0};
    if (!d_string(dom, ctx, argv[0], &name)) return JS_EXCEPTION;
    const os64_html_attr_t *a = attr_named(element, &name);
    JSValue result;
    if (a == NULL) {
        result = magic == M_GET ? JS_NULL : d_error(ctx, "NotFoundError", "No such attribute");
    } else {
        result = attr_get(dom, ctx, element, a);
        int64_t status = magic == M_REMOVE_NAMED && !JS_IsException(result)
            ? d_set_attr(dom, element, name.data, NULL, 0, true) : OS64_HTML_OK;
        if (status < 0) { JS_FreeValue(ctx, result); result = d_html_error(ctx, status); }
    }
    d_string_free(dom, &name);
    return result;
}

/* The element's NamedNodeMap, made the first time it is asked for. */
static JSValue attributes_of(os64_dom_t *dom, JSContext *ctx, const os64_html_node_t *element)
{
    DValue *owner = d_find(dom, element);
    if (owner == NULL) return JS_ThrowTypeError(ctx, "Missing node wrapper");
    if (d_more_peek(owner)->attributes != NULL) return JS_DupValue(ctx, d_more_peek(owner)->attributes->value);
    dom = owner->dom;
    os64_js_outcome_t access;
    ctx = os64_js_realm_context(dom->realm, OS64_JS_ABI_ID, &access);
    if (ctx == NULL) return JS_EXCEPTION;
    DValueMore *more = d_more(dom, ctx, owner);
    if (more == NULL) return JS_EXCEPTION;
    JSValue object = JS_NewObjectClass(ctx, (int)dom->named_map_class);
    DValue *entry = JS_IsException(object) ? NULL : d_retain(dom, ctx, object);
    if (entry == NULL) return JS_EXCEPTION;
    entry->dom = dom;
    entry->target = element;
    os64_html_hold(dom->document, element);
    d_view_keep(owner, entry);
    JS_SetOpaque(object, entry);
    more->attributes = entry;
    return JS_DupValue(ctx, object);
}

static JSValue node_verb(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                         int magic, JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const os64_html_node_t *node = d_node(dom, ctx, self);
    if (node == NULL) return JS_EXCEPTION;
    if (magic == M_CREATE || magic == M_CREATE_NS) {
        if (node->kind != OS64_HTML_DOCUMENT) return JS_ThrowTypeError(ctx, "Creation requires a document");
        return create_attribute(dom, ctx, node, magic, argc, argv);
    }
    if (node->kind != OS64_HTML_ELEMENT) return JS_ThrowTypeError(ctx, "Attribute method requires an element");
    if (magic == M_ATTRIBUTES) return attributes_of(dom, ctx, node);
    return element_verb(dom, ctx, node, false, magic, argc, argv);
}

/* ── NamedNodeMap ─────────────────────────────────────────────────────── */

static DValue *map_receiver(JSContext *ctx, JSValueConst object)
{
    DValue *entry = JS_GetOpaque(object, os64_js_class_id(&map_slot));
    if (entry == NULL) {
        JS_ThrowTypeError(ctx, "Expected a NamedNodeMap");
        return NULL;
    }
    return d_context(entry->dom, ctx, OS64_JS_ABI_ID) ? entry : NULL;
}

/* THE WALK'S CURSOR. An element's attributes are a list, so the i-th is i
 * steps from the first, and its length a walk of it all; a walk over them
 * all (an iteration, which reads `length` at every step, a countdown from
 * `length`, Object.keys, for..in) would cost n² steps in one call. So the
 * binding keeps the last element walked as an array of its attributes,
 * with their count: `length` and the i-th are a step, either way round.
 * The array is good only while the element's list is the one it copied:
 * the same element, libhtml's version unmoved, the list starting where it
 * did and its last attribute still the last (a parser's late attribute on
 * html or body goes on the end without moving the version). Nothing is
 * trusted across page code: every use asks again, and the array is made
 * again when the answer is no. It is charged to the binding's budget; with
 * no room for it, the list is walked as it is. */
static bool cursor_good(os64_dom_t *dom, const os64_html_node_t *element)
{
    const struct DAttrCursor *c = &dom->attr_cursor;
    return c->element == element && c->head == element->attrs &&
           c->document == os64_html_node_owner(element) &&
           c->version == os64_html_version(c->document) &&
           (c->count == 0 || c->list[c->count - 1]->next == NULL);
}

/* The cursor made for `element`, or false when there is no room for it. */
static bool cursor_for(os64_dom_t *dom, const os64_html_node_t *element)
{
    if (cursor_good(dom, element)) return true;
    struct DAttrCursor *c = &dom->attr_cursor;
    c->element = NULL;
    size_t count = 0;
    for (const os64_html_attr_t *a = element->attrs; a != NULL && count < UINT32_MAX; a = a->next) {
        count++;
        s_steps++;
    }
    if (count > c->capacity) {
        size_t capacity = c->capacity * 2 > count ? c->capacity * 2 : count < 16 ? 16 : count;
        const os64_html_attr_t **list = capacity <= SIZE_MAX / sizeof(*list) ?
            d_alloc_kind(dom, capacity * sizeof(*list), OS64_DOM_MEM_ATTR) : NULL;
        if (list == NULL) return false;
        d_free(dom, c->list);
        c->list = list;
        c->capacity = capacity;
    }
    size_t i = 0;
    c->namespaced = false;
    for (const os64_html_attr_t *a = element->attrs; i < count; a = a->next) {
        c->namespaced |= a->ns != NULL;
        c->list[i++] = a;
    }
    c->count = (uint32_t)count;
    c->found = 0;
    c->element = element;
    c->head = element->attrs;
    c->document = os64_html_node_owner(element);
    c->version = os64_html_version(c->document);
    return true;
}

/* The index-th attribute. */
static const os64_html_attr_t *attr_at(os64_dom_t *dom, const os64_html_node_t *element, uint32_t index)
{
    if (cursor_for(dom, element)) return index < dom->attr_cursor.count ? dom->attr_cursor.list[index] : NULL;
    const os64_html_attr_t *a = element->attrs;
    for (; a != NULL && index != 0; index--, s_steps++) a = a->next;
    return a;
}

static uint32_t attr_count(os64_dom_t *dom, const os64_html_node_t *element)
{
    if (cursor_for(dom, element)) return dom->attr_cursor.count;
    uint32_t count = 0;
    for (const os64_html_attr_t *a = element->attrs; a != NULL && count < UINT32_MAX; a = a->next, s_steps++)
        count++;
    return count;
}

/* Whether the map lists a name (DOM § 4.9.1's supported property names):
 * an HTML element's names with an ASCII uppercase letter are not listed,
 * since its named getter folds and could never answer them. Two
 * attributes may share a qualified name in two namespaces; the name is
 * listed once (map_own_names). */
static bool name_listed(const os64_html_node_t *element, const char *name, size_t length)
{
    for (size_t i = 0; folds(element) && i < length; i++)
        if (name[i] >= 'A' && name[i] <= 'Z') return false;
    return true;
}

/* The first of the cursor's attributes before index `i` with the qualified
 * name of the one at `i`, else that one: DOM's named getter answers the
 * first of a name. Only an element holding a namespaced attribute can hold
 * two of one name, so only it pays the walk back. */
static uint32_t first_of_name(os64_dom_t *dom, uint32_t i)
{
    struct DAttrCursor *c = &dom->attr_cursor;
    if (!c->namespaced) return i;
    for (uint32_t j = 0; j < i; j++, s_steps++)
        if (os64_strcmp(c->list[j]->name, c->list[i]->name) == 0) return j;
    return i;
}

/* The attribute a listed property name names, NULL for none: looked for
 * in the cursor outward from the last one found, a step after it and a
 * step before it in turn, so names asked for in the list's order, either
 * way round, cost a step or two each; then the first of that name
 * (first_of_name). */
static const os64_html_attr_t *listed(os64_dom_t *dom, const os64_html_node_t *element, const char *name,
                                      size_t length)
{
    if (!name_listed(element, name, length)) return NULL;
    if (!cursor_for(dom, element)) {
        for (const os64_html_attr_t *a = element->attrs; a != NULL; a = a->next, s_steps++)
            if (os64_strlen(a->name) == length && os64_memcmp(a->name, name, length) == 0) return a;
        return NULL;
    }
    struct DAttrCursor *c = &dom->attr_cursor;
    if (c->count == 0) return NULL;
    uint32_t from = c->found < c->count ? c->found : 0;
    for (uint32_t d = 0; d <= c->count / 2; d++)
        for (int side = 0; side < 2; side++) {
            if (side == 1 && (d == 0 || 2 * d == c->count)) continue;
            uint32_t i = side == 0 ? (from + d) % c->count : (from + c->count - d) % c->count;
            const os64_html_attr_t *a = c->list[i];
            s_steps++;
            if (os64_strlen(a->name) == length && os64_memcmp(a->name, name, length) == 0) {
                c->found = first_of_name(dom, i);
                return c->list[c->found];
            }
        }
    return NULL;
}

/* A property key's text, as the engine holds it: 1, 0 for a Symbol, -1
 * with an exception pending. The caller frees it with JS_FreeCString. */
static int key_text(JSContext *ctx, JSAtom atom, const char **text, size_t *length)
{
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    if (!JS_IsString(key)) { JS_FreeValue(ctx, key); return 0; }
    *text = JS_ToCStringLen(ctx, length, key);
    JS_FreeValue(ctx, key);
    return *text != NULL ? 1 : -1;
}

/* WebIDL's named property visibility: a listed name is a property of the
 * map only when the map has no ordinary property of its own by that name
 * (an expando a page set) and its prototype chain has none, so
 * `attributes.item` is always the method and no name is listed twice. The
 * map's own ordinary property is asked of the engine with the map's named
 * properties turned off for the question (`attr_ordinary`), since the
 * engine asks them after its own. 1, 0, or -1 on an exception. */
static int visible(os64_dom_t *dom, JSContext *ctx, JSValueConst object, JSAtom atom)
{
    dom->attr_ordinary = true;
    int own = JS_GetOwnProperty(ctx, NULL, object, atom);
    dom->attr_ordinary = false;
    if (own != 0) return own < 0 ? -1 : 0;
    JSValue prototype = JS_GetPrototype(ctx, object);
    if (JS_IsException(prototype)) return -1;
    int shadowed = JS_IsNull(prototype) ? 0 : JS_HasProperty(ctx, prototype, atom);
    JS_FreeValue(ctx, prototype);
    return shadowed < 0 ? -1 : !shadowed;
}

/* The attribute a non-index key names visibly: 1 (with *found), 0, -1.
 * Visibility is asked first, the prototype chain as a collection asks it,
 * so a read of the map's own members (`length`, `item`) costs no look at
 * the list; and
 * since asking it may run page code (a Proxy prototype's `has`) that changes
 * the element's attributes, the list is read after it. */
static int named(os64_dom_t *dom, JSContext *ctx, JSValueConst object, const os64_html_node_t *element,
                 JSAtom atom, const os64_html_attr_t **found)
{
    const char *text;
    size_t length;
    int is = key_text(ctx, atom, &text, &length);
    if (is <= 0) return is;
    int shown = visible(dom, ctx, object, atom);
    *found = shown > 0 ? listed(dom, element, text, length) : NULL;
    JS_FreeCString(ctx, text);
    return shown < 0 ? -1 : *found != NULL;
}

static int map_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    DValue *entry = map_receiver(ctx, object);
    if (entry == NULL) return -1;
    if (entry->dom->attr_ordinary) return 0;
    const os64_html_node_t *element = entry->target;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    const os64_html_attr_t *a = NULL;
    if (numeric) {
        a = attr_at(entry->dom, element, index);
        if (a == NULL) return 0;
    } else {
        int found = named(entry->dom, ctx, object, element, atom, &a);
        if (found <= 0) return found;
    }
    if (desc != NULL) {
        JSValue value = attr_get(entry->dom, ctx, element, a);
        if (JS_IsException(value)) return -1;
        /* No setter and no deleter; the names are not enumerable
         * ([LegacyUnenumerableNamedProperties]). */
        *desc = (JSPropertyDescriptor){.flags = JS_PROP_CONFIGURABLE | (numeric ? JS_PROP_ENUMERABLE : 0),
                                       .value = value, .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
    }
    return 1;
}

static int map_own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    DValue *entry = map_receiver(ctx, object);
    if (entry == NULL) return -1;
    const os64_html_node_t *element = entry->target;
    uint32_t count = attr_count(entry->dom, element);
    if ((size_t)count * 2 > SIZE_MAX / sizeof(**table)) {
        d_error(ctx, "QuotaExceededError", "Too many attributes");
        return -1;
    }
    JSPropertyEnum *names = count != 0 ? js_malloc(ctx, (size_t)count * 2 * sizeof(*names)) : NULL;
    if (count != 0 && names == NULL) return -1;
    /* The indices, then every listed name that is not an index itself, as
     * the list stands now; each name's visibility after, since asking it
     * may run page code, and the names are the list as it was asked for. */
    uint32_t used = 0, i = 0;
    for (const os64_html_attr_t *a = element->attrs; a != NULL && i < count; a = a->next, i++) {
        names[used].is_enumerable = true;
        names[used].atom = JS_NewAtomUInt32(ctx, i);
        if (names[used].atom == JS_ATOM_NULL) goto fail;
        used++;
    }
    uint32_t indices = used;
    bool namespaced = false;
    for (const os64_html_attr_t *a = element->attrs; a != NULL; a = a->next) namespaced |= a->ns != NULL;
    i = 0;
    for (const os64_html_attr_t *a = element->attrs; a != NULL && i < count; a = a->next, i++) {
        if (!name_listed(element, a->name, os64_strlen(a->name))) continue;
        /* A name shared with an earlier attribute (two namespaces, so only
         * on an element holding a namespaced one) is listed once, at its
         * first. */
        bool earlier = false;
        if (namespaced)
            for (const os64_html_attr_t *b = element->attrs; b != a && !earlier; b = b->next)
                earlier = os64_strcmp(b->name, a->name) == 0;
        if (earlier) continue;
        JSAtom atom = JS_NewAtom(ctx, a->name);
        if (atom == JS_ATOM_NULL) goto fail;
        uint32_t ignored;
        int numeric = d_index_key(ctx, atom, &ignored);
        if (numeric != 0) {
            JS_FreeAtom(ctx, atom);
            if (numeric < 0) goto fail;
            continue;
        }
        names[used].is_enumerable = false;
        names[used++].atom = atom;
    }
    uint32_t kept = indices;
    for (uint32_t k = indices; k < used; k++) {
        int shown = visible(entry->dom, ctx, object, names[k].atom);
        if (shown < 0) {
            for (uint32_t r = k; r < used; r++) JS_FreeAtom(ctx, names[r].atom);
            used = kept;
            goto fail;
        }
        if (!shown) JS_FreeAtom(ctx, names[k].atom);
        else names[kept++] = names[k];
    }
    *table = names;
    *length = kept;
    return 0;
fail:
    while (used != 0) JS_FreeAtom(ctx, names[--used].atom);
    js_free(ctx, names);
    return -1;
}

/* WebIDL's [[DefineOwnProperty]] for a map with no setters: an index, or a
 * name the map lists, is refused (the engine says how, against a
 * non-extensible object); anything else is an ordinary property. */
static int map_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                      JSValueConst getter, JSValueConst setter, int flags)
{
    DValue *entry = map_receiver(ctx, object);
    if (entry == NULL) return -1;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    bool refused = numeric != 0;
    if (!refused) {
        const char *text;
        size_t length;
        int is = key_text(ctx, atom, &text, &length);
        if (is < 0) return -1;
        if (is > 0) {
            refused = listed(entry->dom, entry->target, text, length) != NULL;
            JS_FreeCString(ctx, text);
        }
    }
    return JS_DefineProperty(ctx, refused ? entry->dom->index_guard->value : object, atom, value, getter,
                             setter, flags | JS_PROP_NO_EXOTIC);
}

/* [[Delete]]: an index the map has, or a visible name, cannot go (there is
 * no deleter); anything else is ordinary and already gone. */
static int map_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    int present = map_own_property(ctx, NULL, object, atom);
    return present < 0 ? -1 : !present;
}

static JSClassExoticMethods map_exotic = {
    .get_own_property = map_own_property, .get_own_property_names = map_own_names,
    .define_own_property = map_define, .delete_property = map_delete,
};

static JSValue map_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv,
                          int magic, JSValue *data)
{
    if (d_callback(ctx, data, OS64_JS_ABI_ID) == NULL) return JS_EXCEPTION;
    DValue *entry = map_receiver(ctx, self);
    if (entry == NULL) return JS_EXCEPTION;
    const os64_html_node_t *element = entry->target;
    if (magic == M_LENGTH) return JS_NewUint32(ctx, attr_count(entry->dom, element));
    if (magic == M_ITEM) {
        if (argc < 1) return JS_ThrowTypeError(ctx, "Missing index");
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        /* The conversion may have run page code: the list is walked after. */
        const os64_html_attr_t *a = attr_at(entry->dom, element, index);
        return a != NULL ? attr_get(entry->dom, ctx, element, a) : JS_NULL;
    }
    return element_verb(entry->dom, ctx, element, true, magic, argc, argv);
}

int d_attr_classic(os64_dom_t *dom, JSContext *ctx)
{
    dom->attr_capacity = 64;
    dom->attr_table = d_alloc_kind(dom, dom->attr_capacity * sizeof(*dom->attr_table), OS64_DOM_MEM_ATTR);
    if (dom->attr_table == NULL) {
        dom->attr_capacity = 0;
        d_error(ctx, "QuotaExceededError", "DOM attribute table quota exceeded");
        return -1;
    }
    dom->attr_class = os64_js_class_id(&attr_slot);
    dom->named_map_class = os64_js_class_id(&map_slot);
    static const JSClassDef attr_definition = {.class_name = "Attr", .finalizer = d_view_class_finalize,
                                               .gc_mark = d_view_class_mark};
    static const JSClassDef map_definition = {.class_name = "NamedNodeMap", .finalizer = d_view_class_finalize,
                                              .gc_mark = d_view_class_mark,
                                              .exotic = &map_exotic};
    if ((!JS_IsRegisteredClass(dom->engine, dom->attr_class) &&
         JS_NewClass(dom->engine, dom->attr_class, &attr_definition) < 0) ||
        (!JS_IsRegisteredClass(dom->engine, dom->named_map_class) &&
         JS_NewClass(dom->engine, dom->named_map_class, &map_definition) < 0))
        return -1;
    /* Attr.prototype: Attr's own members, then every Node member as an Attr
     * answers it (tools/test_dom_attributes.inc holds the shadow to cover
     * Node.prototype whole). EventTarget's methods it inherits through
     * Node.prototype, an Attr being registered as a plain event target
     * whose path is itself. */
    JSValueConst attr = dom->prototypes[D_PROTO_ATTR]->value;
    JS_SetClassProto(ctx, dom->attr_class, JS_DupValue(ctx, attr));
    static const struct { const char *name; int magic; bool writable; } kAccessors[] = {
        {"namespaceURI", A_NAMESPACE, false}, {"prefix", A_PREFIX, false},
        {"localName", A_LOCAL_NAME, false}, {"name", A_NAME, false}, {"value", A_VALUE, true},
        {"ownerElement", A_OWNER_ELEMENT, false}, {"specified", A_SPECIFIED, false},
        {"nodeType", A_NODE_TYPE, false}, {"nodeName", A_NAME, false},
        {"nodeValue", A_NODE_VALUE, true}, {"textContent", A_TEXT_CONTENT, true},
        {"parentNode", A_NO_NODE, false}, {"parentElement", A_NO_NODE, false},
        {"firstChild", A_NO_NODE, false}, {"lastChild", A_NO_NODE, false},
        {"previousSibling", A_NO_NODE, false}, {"nextSibling", A_NO_NODE, false},
        {"ownerDocument", A_OWNER_DOCUMENT, false}, {"childNodes", A_CHILD_NODES, false},
        {"isConnected", A_CONNECTED, false},
    };
    static const struct { const char *name; int magic, argc; } kMethods[] = {
        {"appendChild", A_APPEND, 1}, {"insertBefore", A_INSERT, 2}, {"replaceChild", A_REPLACE, 2},
        {"removeChild", A_REMOVE_CHILD, 1}, {"cloneNode", A_CLONE, 0},
        {"hasChildNodes", A_HAS_CHILDREN, 0}, {"contains", A_CONTAINS, 1},
    };
    for (size_t i = 0; i < sizeof(kAccessors) / sizeof(kAccessors[0]); i++)
        if (d_accessor(dom, ctx, attr, kAccessors[i].name, attr_member, kAccessors[i].magic,
                       kAccessors[i].writable) < 0) return -1;
    for (size_t i = 0; i < sizeof(kMethods) / sizeof(kMethods[0]); i++)
        if (d_method(dom, ctx, attr, kMethods[i].name, attr_member, kMethods[i].argc, kMethods[i].magic) < 0)
            return -1;
    if (d_event_target(dom, ctx, attr, dom->attr_class, NULL) < 0) return -1;
    /* NamedNodeMap.prototype. */
    JSValue map = JS_NewObject(ctx);
    dom->named_map_prototype = d_retain(dom, ctx, map);
    if (dom->named_map_prototype == NULL) return -1;
    JS_SetClassProto(ctx, dom->named_map_class, JS_DupValue(ctx, map));
    static const struct { const char *name; int magic, argc; } kMap[] = {
        {"item", M_ITEM, 1}, {"getNamedItem", M_GET, 1}, {"getNamedItemNS", M_GET_NS, 2},
        {"setNamedItem", M_SET, 1}, {"setNamedItemNS", M_SET_NS, 1},
        {"removeNamedItem", M_REMOVE_NAMED, 1}, {"removeNamedItemNS", M_REMOVE_NAMED_NS, 2},
    };
    if (d_accessor(dom, ctx, map, "length", map_member, M_LENGTH, false) < 0) return -1;
    for (size_t i = 0; i < sizeof(kMap) / sizeof(kMap[0]); i++)
        if (d_method(dom, ctx, map, kMap[i].name, map_member, kMap[i].argc, kMap[i].magic) < 0) return -1;
    if (d_iterable(ctx, map, false) < 0) return -1;
    /* Element's and Document's. */
    JSValueConst element = dom->prototypes[D_PROTO_ELEMENT]->value;
    JSValueConst document = dom->prototypes[D_PROTO_DOCUMENT]->value;
    static const struct { const char *name; int magic, argc; bool on_document; } kVerbs[] = {
        {"createAttribute", M_CREATE, 1, true}, {"createAttributeNS", M_CREATE_NS, 2, true},
        {"getAttributeNode", M_GET, 1, false}, {"getAttributeNodeNS", M_GET_NS, 2, false},
        {"setAttributeNode", M_SET, 1, false}, {"setAttributeNodeNS", M_SET_NS, 1, false},
        {"removeAttributeNode", M_REMOVE_NODE, 1, false},
        {"getAttributeNS", M_GET_VALUE_NS, 2, false}, {"hasAttributeNS", M_HAS_NS, 2, false},
        {"setAttributeNS", M_SET_VALUE_NS, 3, false}, {"removeAttributeNS", M_REMOVE_NS, 2, false},
    };
    for (size_t i = 0; i < sizeof(kVerbs) / sizeof(kVerbs[0]); i++)
        if (d_method(dom, ctx, kVerbs[i].on_document ? document : element, kVerbs[i].name, node_verb,
                     kVerbs[i].argc, kVerbs[i].magic) < 0) return -1;
    return d_accessor(dom, ctx, element, "attributes", node_verb, M_ATTRIBUTES, false);
}

int d_attr_nodes_install(os64_dom_t *dom, JSContext *ctx)
{
    JSValueConst attr = dom->prototypes[D_PROTO_ATTR]->value;
    return d_method(dom, ctx, attr, "getRootNode", attr_member, 0, A_ROOT) < 0 ||
           d_method(dom, ctx, attr, "normalize", attr_member, 0, A_NORMALIZE) < 0 ||
           d_method(dom, ctx, attr, "lookupPrefix", attr_member, 1, A_NAMESPACE_LOOKUP + D_NS_LOOKUP_PREFIX) < 0 ||
           d_method(dom, ctx, attr, "lookupNamespaceURI", attr_member, 1, A_NAMESPACE_LOOKUP + D_NS_LOOKUP_URI) < 0 ||
           d_method(dom, ctx, attr, "isDefaultNamespace", attr_member, 1, A_NAMESPACE_LOOKUP + D_NS_IS_DEFAULT) < 0 ||
           d_accessor(dom, ctx, attr, "baseURI", attr_member, A_BASE_URI, false) < 0 ? -1 : 0;
}

JSValue d_attr_map_interface(os64_dom_t *dom, JSContext *ctx)
{
    return d_interface_new(ctx, "NamedNodeMap", 0, NULL, dom->named_map_prototype->value, JS_UNDEFINED);
}

void d_attr_table_free(os64_dom_t *dom)
{
    d_free(dom, dom->attr_table);
    dom->attr_table = NULL;
    d_free(dom, dom->attr_cursor.list);
    dom->attr_cursor.list = NULL;
    dom->attr_cursor.element = NULL;
    dom->attr_capacity = dom->attr_attached = 0;
}

void d_attr_free(os64_dom_t *dom, DValue *entry)
{
    DAttr *rec = entry->attr;
    if (rec == NULL) return;
    d_free(dom, rec->name);
    d_free(dom, rec->ns);
    d_free(dom, rec->value);
    d_free(dom, rec);
    entry->attr = NULL;
}
