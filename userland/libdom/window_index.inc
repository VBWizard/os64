/* THE WINDOW'S NAME INDEX (IFRAME.md § The Page tree, F.7.11 as built).
 *
 * A lookup that reaches the named-properties object (window_names.inc) asks
 * two questions of the document tree: does a connected element supply this
 * name, and which is first in tree order. A walk of every element answers
 * both, and every lookup that passes that object on the global's prototype
 * chain would pay for it, a miss and `addEventListener` alike. The index
 * answers the first from a table and the second from a cache, so a miss
 * walks nothing and a hit walks only to fill the cache, and asking either
 * question allocates no string unless the name is a number or not ASCII.
 *
 * The table maps a name's atom to how many connected elements of the
 * document tree supply it, with the first of them once a lookup has asked
 * for it. One walk builds it at the first named lookup made after the
 * binding is installed (installation's own reads walk), and a consumer of
 * the document's listener (mutation.c), which sees every child list and
 * attribute change the tree takes, keeps it from then on. A page that never
 * asks a named lookup never builds it. The cached first element is a
 * borrowed pointer: every change that counts its name up or down clears
 * it, and removing or moving an element is such a change.
 *
 * Upkeep runs inside libhtml's listener, so it runs no script, throws
 * nothing into the page and polls no budget. It may make an atom, which
 * allocates when the name is new to the engine, and the table grows when a
 * name is new to it. When either fails, or a change is one upkeep cannot
 * read (window_upkeep_attr), the table is dropped, any exception upkeep
 * left pending is cleared, and the next lookup builds it again, or walks
 * the document when that fails too. A slot whose count falls to zero keeps
 * its atom until the table is next resized, so churning the same names
 * allocates nothing. */
#ifdef OS64_DOM_NAME_INDEX_CHECK
#include "os64/io.h"
#endif

/* An attribute value as named access compares it: bytes and their length. */
typedef struct {
    const char *text;
    size_t length;
} DWindowName;

/* WHICH NAMES AN ELEMENT SUPPLIES to the Window's named properties (HTML
 * § 7.2.2.3): its id, and for embed, form, img and object its name too;
 * neither when empty, and a name equal to the id once. The table's build,
 * its upkeep and every walk ask this, so the rule is written here alone. */
static bool window_names_by_name(const os64_html_node_t *node)
{
    return node->ns == OS64_HTML_NS_HTML &&
        (node->tag == OS64_HTML_TAG_EMBED || node->tag == OS64_HTML_TAG_FORM ||
         node->tag == OS64_HTML_TAG_IMG || node->tag == OS64_HTML_TAG_OBJECT);
}

/* `id` and `name` are the values the element's attributes hold (an empty
 * one for an attribute it lacks). */
static size_t window_names_from(const os64_html_node_t *node, DWindowName id, DWindowName name,
    DWindowName out[2])
{
    size_t count = 0;
    if (node->kind != OS64_HTML_ELEMENT) return 0;
    if (id.length) out[count++] = id;
    if (name.length && window_names_by_name(node) &&
        !(name.length == id.length && !os64_memcmp(name.text, id.text, id.length)))
        out[count++] = name;
    return count;
}

static DWindowName window_name_text(const char *text)
{
    return (DWindowName){text, text ? os64_strlen(text) : 0};
}

static size_t window_names_of(const os64_html_node_t *node, DWindowName out[2])
{
    if (node->kind != OS64_HTML_ELEMENT) return 0;
    const os64_html_attr_t *id = os64_html_attr(node, "id");
    const os64_html_attr_t *name = window_names_by_name(node) ? os64_html_attr(node, "name") : NULL;
    return window_names_from(node, window_name_text(id ? id->value : NULL),
        window_name_text(name ? name->value : NULL), out);
}

bool d_window_named_match(const os64_html_node_t *node, const char *name)
{
    DWindowName names[2];
    size_t length = os64_strlen(name), count = window_names_of(node, names);
    for (size_t i = 0; i < count; i++)
        if (names[i].length == length && !os64_memcmp(names[i].text, name, length)) return true;
    return false;
}

/* Inside a page's call a walk answers to its budget, so a page cannot hold
 * the window in a lookup. Outside one (BAD_ARGUMENT) there is no budget to
 * ask and no page's code waiting on the answer, and the walk is bounded by
 * the document. */
static int window_names_poll(os64_dom_t *dom, JSContext *ctx, size_t *steps)
{
    if (++*steps % 64) return 0;
    os64_js_outcome_t out;
    os64_js_status_t status = os64_js_check_budget(dom->runtime, OS64_JS_ABI_ID, &out);
    if (status == OS64_JS_OK || status == OS64_JS_BAD_ARGUMENT) return 0;
    d_error(ctx, "InvalidStateError", "Window name lookup requires a live script budget");
    return -1;
}

/* Named access reads the document tree: not a shadow tree, a template's
 * contents or a subtree of no document, whose roots have no parent. */
static bool window_index_in_tree(const os64_dom_t *dom, const os64_html_node_t *node)
{
    while (node->parent != NULL) node = node->parent;
    return node == dom->document->document;
}

/* ── The table ─────────────────────────────────────────────────────────── */

static DWindowNameSlot *window_index_slot(const struct DWindowIndex *index, JSAtom atom)
{
    uint32_t mask = index->capacity - 1;
    for (uint32_t at = (uint32_t)(atom * 0x9E3779B1u) >> index->shift;; at = (at + 1) & mask) {
        DWindowNameSlot *slot = &index->slots[at];
        if (slot->atom == atom || slot->atom == JS_ATOM_NULL) return slot;
    }
}

/* A table sized for the names still counted and `extra` more, at a load of
 * a quarter, so it grows again only when half full; a zero-count name's atom
 * is released here. False, the old table untouched, when no memory. */
static bool window_index_resize(os64_dom_t *dom, struct DWindowIndex *index, uint32_t extra)
{
    uint64_t live = extra;
    for (uint32_t i = 0; i < index->capacity; i++) live += index->slots[i].count != 0;
    uint32_t capacity = 16, shift = 28;
    while (capacity < 4 * live) {
        if (capacity == (uint32_t)1 << 30) return false;
        capacity *= 2;
        shift--;
    }
    DWindowNameSlot *slots = d_alloc_kind(dom, capacity * sizeof(*slots), OS64_DOM_MEM_NAMES);
    if (slots == NULL) return false;
    DWindowNameSlot *old = index->slots;
    uint32_t old_capacity = index->capacity;
    index->slots = slots;
    index->capacity = capacity;
    index->shift = shift;
    index->held = 0;
    for (uint32_t i = 0; i < old_capacity; i++) {
        if (old[i].atom == JS_ATOM_NULL) continue;
        if (old[i].count == 0) { JS_FreeAtomRT(dom->engine, old[i].atom); continue; }
        *window_index_slot(index, old[i].atom) = old[i];
        index->held++;
    }
    d_free(dom, old);
    return true;
}

static void window_index_release(os64_dom_t *dom, struct DWindowIndex *index)
{
    if (index->slots == NULL) return;
    for (uint32_t i = 0; i < index->capacity; i++)
        if (index->slots[i].atom != JS_ATOM_NULL) JS_FreeAtomRT(dom->engine, index->slots[i].atom);
    d_free(dom, index->slots);
    index->slots = NULL;
    index->capacity = index->held = 0;
}

/* A count that would fall below zero means a change the table missed. A
 * test build stops there (the cross-check below is the same tripwire); the
 * product drops the table, which a lookup builds again from the tree. */
static void window_index_missed(const char *what)
{
#ifdef OS64_DOM_NAME_INDEX_CHECK
    char line[160];
    int length = os64_snprintf(line, sizeof(line), "libdom: the Window's name index %s\n", what);
    os64_write(2, line, length > 0 ? (size_t)length : 0);
    __builtin_trap();
#else
    (void)what;
#endif
}

/* Counts `name` up or down by one for an element joining or leaving the
 * document tree, clearing its cached first element. False when the table
 * cannot keep the name. */
static bool window_index_count(os64_dom_t *dom, struct DWindowIndex *index, JSContext *ctx,
    DWindowName name, int delta)
{
    JSAtom atom = JS_NewAtomLen(ctx, name.text, name.length);
    if (atom == JS_ATOM_NULL) return false;
    DWindowNameSlot *slot = window_index_slot(index, atom);
    if (slot->atom == atom) {
        JS_FreeAtom(ctx, atom);
        if (delta < 0 && slot->count == 0) { window_index_missed("counted a name below zero"); return false; }
        slot->count += delta;
        slot->first = NULL;
        return true;
    }
    if (delta < 0) {
        JS_FreeAtom(ctx, atom);
        window_index_missed("lost an element it never counted");
        return false;
    }
    if ((index->held + 1) * 2 > index->capacity) {
        if (!window_index_resize(dom, index, 1)) { JS_FreeAtom(ctx, atom); return false; }
        slot = window_index_slot(index, atom);
    }
    *slot = (DWindowNameSlot){.atom = atom, .count = 1, .first = NULL};
    index->held++;
    return true;
}

/* The table is dropped with what a failed atom left pending in `ctx`, unless
 * something was pending before upkeep began. */
static void window_index_fail(os64_dom_t *dom, struct DWindowIndex *index, JSContext *ctx, bool pending)
{
    if (ctx != NULL && !pending && JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    window_index_release(dom, index);
    index->drops++;
}

/* ── Upkeep: the document listener's consumer ──────────────────────────── */

/* The binding's own context, asked for once a change has a name to count. */
typedef struct {
    os64_dom_t *dom;
    struct DWindowIndex *index;
    JSContext *ctx;
    bool pending;
} DWindowUpkeep;

static bool window_upkeep_count(DWindowUpkeep *u, DWindowName name, int delta)
{
    if (u->ctx == NULL) {
        os64_js_outcome_t out;
        u->ctx = os64_js_realm_context(u->dom->realm, OS64_JS_ABI_ID, &out);
        if (u->ctx == NULL) return false;
        u->pending = JS_HasException(u->ctx);
    }
    return window_index_count(u->dom, u->index, u->ctx, name, delta);
}

static bool window_upkeep_subtree(DWindowUpkeep *u, const os64_html_node_t *root, int delta)
{
    for (const os64_html_node_t *at = root; at != NULL; at = d_walk_next(root, at)) {
        DWindowName names[2];
        size_t count = window_names_of(at, names);
        for (size_t i = 0; i < count; i++)
            if (!window_upkeep_count(u, names[i], delta)) return false;
    }
    return true;
}

/* A run leaving or joining a parent in the document tree. A run that left
 * a parent outside it (a fragment drained, a node from a disconnected
 * subtree) was never counted; one joining such a parent is not. */
static bool window_upkeep_children(DWindowUpkeep *u, const os64_html_change_t *change)
{
    if (!window_index_in_tree(u->dom, change->target)) return true;
    const os64_html_node_t *node = change->removed;
    for (size_t i = 0; i < change->nremoved && node != NULL; i++, node = node->next)
        if (!window_upkeep_subtree(u, node, -1)) return false;
    node = change->added;
    for (size_t i = 0; i < change->nadded && node != NULL; i++, node = node->next)
        if (!window_upkeep_subtree(u, node, 1)) return false;
    return true;
}

static bool window_name_in(DWindowName name, const DWindowName *names, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (names[i].length == name.length && !os64_memcmp(names[i].text, name.text, name.length)) return true;
    return false;
}

static bool window_attr_ns_same(const char *a, const char *b)
{
    return a == NULL ? b == NULL : b != NULL && os64_streq(a, b);
}

/* An id, or a name on one of the four tags, set, changed or removed on an
 * element in the document tree. The element's names before the change are
 * its names now with the changed attribute's old value put back, as
 * os64_html_attr finds it: the first record of that qualified name. Records
 * of one qualified name in different namespaces are the only way two can
 * share it; when the changed one is gone and another remains, which of the
 * two was first is not known, and the table is dropped instead. */
static bool window_upkeep_attr(DWindowUpkeep *u, const os64_html_change_t *change)
{
    const os64_html_node_t *node = change->target;
    if (node->kind != OS64_HTML_ELEMENT || change->attr_name == NULL) return true;
    bool id = os64_streq(change->attr_name, "id");
    if (!id && !(os64_streq(change->attr_name, "name") && window_names_by_name(node))) return true;
    if (!window_index_in_tree(u->dom, node)) return true;
    const os64_html_attr_t *first = os64_html_attr(node, change->attr_name), *changed = NULL;
    for (const os64_html_attr_t *a = node->attrs; a != NULL && changed == NULL; a = a->next)
        if (os64_streq(a->name, change->attr_name) && window_attr_ns_same(a->ns, change->attr_ns)) changed = a;
    DWindowName before;
    if (changed != NULL && first != changed) before = window_name_text(first->value);
    else if (changed != NULL || first == NULL) {
        /* Stored values end at their first NUL, as the walk reads them. */
        const char *nul = change->attr_old ? os64_memchr(change->attr_old, 0, change->attr_old_len) : NULL;
        before = (DWindowName){change->attr_old,
            change->attr_old ? (nul ? (size_t)(nul - change->attr_old) : change->attr_old_len) : 0};
    } else return false;
    const os64_html_attr_t *other = os64_html_attr(node, id ? "name" : "id");
    DWindowName other_value = window_name_text(other ? other->value : NULL);
    DWindowName old_names[2], new_names[2];
    size_t old_count = id ? window_names_from(node, before, other_value, old_names)
                          : window_names_from(node, other_value, before, old_names);
    size_t new_count = window_names_of(node, new_names);
    for (size_t i = 0; i < old_count; i++)
        if (!window_name_in(old_names[i], new_names, new_count) && !window_upkeep_count(u, old_names[i], -1)) return false;
    for (size_t i = 0; i < new_count; i++)
        if (!window_name_in(new_names[i], old_names, old_count) && !window_upkeep_count(u, new_names[i], 1)) return false;
    return true;
}

static void window_index_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    struct DWindowIndex *index = dom->window_index;
    if (index->slots == NULL) return;
    DWindowUpkeep u = {dom, index, NULL, false};
    bool kept = true;
    if (change->kind == OS64_HTML_CHANGE_CHILDREN) kept = window_upkeep_children(&u, change);
    else if (change->kind == OS64_HTML_CHANGE_ATTR) kept = window_upkeep_attr(&u, change);
    if (!kept) window_index_fail(dom, index, u.ctx, u.pending);
}

/* ── Building ──────────────────────────────────────────────────────────── */

/* 1 with a table; 0 with none (no listener to keep one, or no memory), and
 * the lookup walks; -1 with an exception pending when the budget refused
 * the walk, which leaves no table. A table the listener no longer keeps is
 * released, since nothing tells it of changes. A lookup made before the
 * binding is installed is libdom's own (installing reads absent globals
 * through the chain), not the page's, and builds nothing. */
static int window_index_ready(os64_dom_t *dom, JSContext *ctx)
{
    struct DWindowIndex *index = dom->window_index;
    if (!dom->mutation_installed) {
        if (index != NULL) window_index_release(dom, index);
        return 0;
    }
    if (index != NULL && index->slots != NULL) return 1;
    if (!dom->window_index_open || dom->installing) return 0;
    if (index == NULL) {
        index = d_alloc_kind(dom, sizeof(*index), OS64_DOM_MEM_NAMES);
        if (index == NULL) return 0;
        dom->window_index = index;
    }
    if (!window_index_resize(dom, index, 0)) return 0;
    bool pending = JS_HasException(ctx);
    const os64_html_node_t *root = dom->document->document;
    size_t steps = 0;
    for (const os64_html_node_t *at = root->first_child; at != NULL; at = d_walk_next(root, at)) {
        if (window_names_poll(dom, ctx, &steps) < 0) { window_index_release(dom, index); return -1; }
        DWindowName names[2];
        size_t count = window_names_of(at, names);
        for (size_t i = 0; i < count; i++)
            if (!window_index_count(dom, index, ctx, names[i], 1)) {
                window_index_fail(dom, index, ctx, pending);
                return 0;
            }
    }
    if (!index->listening) {
        d_mutation_register(dom, &index->consumer, window_index_changed);
        index->listening = true;
    }
    index->builds++;
    return 1;
}

/* Atoms belong to the engine, so they are released while it lives (the
 * binding's drain); the storage goes with the binding (its free), which
 * runs after the engine is gone and so releases no atom. */
void d_window_index_drain(os64_dom_t *dom)
{
    if (dom->window_index != NULL) window_index_release(dom, dom->window_index);
}

void d_window_index_free(os64_dom_t *dom)
{
    struct DWindowIndex *index = dom->window_index;
    if (index == NULL) return;
    d_free(dom, index->slots);
    d_free(dom, index);
    dom->window_index = NULL;
}

/* ── Lookups ───────────────────────────────────────────────────────────── */

/* A lookup's key, with its text made only when an answer needs it: a walk
 * without the table, a child's name, a collection's filter. */
typedef struct {
    JSAtom atom;
    JSValue value;
    const char *text;   /* NULL for a symbol */
    size_t length;
    int made;           /* 0 not yet, 1 made, -1 failed */
} DWindowKey;

static int window_key_text(JSContext *ctx, DWindowKey *key)
{
    if (key->made) return key->made < 0 ? -1 : 0;
    key->made = -1;
    key->value = JS_AtomToValue(ctx, key->atom);
    if (JS_IsException(key->value)) { key->value = JS_UNDEFINED; return -1; }
    if (!JS_IsSymbol(key->value)) {
        key->text = JS_ToCStringLen(ctx, &key->length, key->value);
        if (key->text == NULL) return -1;
    }
    key->made = 1;
    return 0;
}

static void window_key_free(JSContext *ctx, DWindowKey *key)
{
    if (key->text != NULL) JS_FreeCString(ctx, key->text);
    JS_FreeValue(ctx, key->value);
}

static int window_named_elements(os64_dom_t *dom, JSContext *ctx, const char *name, size_t length,
    const os64_html_node_t **first, bool *multiple)
{
    const os64_html_node_t *root = dom->document->document;
    size_t steps = 0;
    *first = NULL; *multiple = false;
    /* Native DOM attribute storage is NUL-terminated. A key with an embedded
     * NUL may match a context name, but must not alias an attribute prefix. */
    if (os64_strlen(name) != length) return 0;
    for (const os64_html_node_t *at = root->first_child; at; at = d_walk_next(root, at)) {
        if (window_names_poll(dom, ctx, &steps) < 0) return -1;
        if (!d_window_named_match(at, name)) continue;
        if (*first) { *multiple = true; break; }
        *first = at;
    }
    return 0;
}

#ifdef OS64_DOM_NAME_INDEX_CHECK
/* THE CROSS-CHECK, test builds only: every answer the table gives is the
 * walk's answer too, present or absent, one or more, and the cached first
 * element, and the whole table is checked against the tree once the
 * document has changed (window_index_check_table). A change the upkeep
 * missed stops the suite at the next lookup. The walks poll no budget, so
 * checking changes no outcome. */
static void window_index_check(os64_dom_t *dom, JSContext *ctx, JSAtom atom, uint32_t count,
    const os64_html_node_t *cached)
{
    DWindowKey key = {.atom = atom, .value = JS_UNDEFINED};
    bool pending = JS_HasException(ctx);
    if (window_key_text(ctx, &key) < 0) {
        if (!pending && JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
        window_key_free(ctx, &key);
        return;
    }
    const os64_html_node_t *root = dom->document->document, *first = NULL;
    uint32_t found = 0;
    if (key.text != NULL && key.length && os64_strlen(key.text) == key.length)
        for (const os64_html_node_t *at = root->first_child; at && found < 2; at = d_walk_next(root, at))
            if (d_window_named_match(at, key.text)) { if (!found) first = at; found++; }
    if ((count > 0) != (found > 0) || (count > 1) != (found > 1) || (cached != NULL && cached != first)) {
        char line[200];
        int length = os64_snprintf(line, sizeof(line),
            "libdom: the Window's name index answered %u%s for '%.80s' where the tree holds %u\n",
            count, cached != NULL && cached != first ? " with a stale first element" : "",
            key.text ? key.text : "(symbol)", found);
        os64_write(2, line, length > 0 ? (size_t)length : 0);
        __builtin_trap();
    }
    window_key_free(ctx, &key);
}

static void window_index_table_wrong(JSContext *ctx, JSAtom atom, const char *what, uint32_t table, uint32_t tree)
{
    const char *text = JS_AtomToCString(ctx, atom);
    char line[220];
    int length = os64_snprintf(line, sizeof(line),
        "libdom: the Window's name index %s for '%.80s': the table %u, the tree %u\n",
        what, text ? text : "(unreadable)", table, tree);
    os64_write(2, line, length > 0 ? (size_t)length : 0);
    __builtin_trap();
}

/* The whole table against one walk, at a lookup made once the document has
 * changed since the last time it was checked, so a change the upkeep
 * missed is caught whether or not a later lookup asks its name: every
 * slot's count is the number of connected elements supplying its name, its
 * cached first element is the first of them, and no element supplies a
 * name the table lacks. The tally lives in the check build's own slot
 * fields, so checking allocates nothing a harness counts or cuts; an atom
 * the check cannot make skips it. */
static void window_index_check_table(os64_dom_t *dom, JSContext *ctx, struct DWindowIndex *index)
{
    uint64_t version = os64_html_version(dom->document);
    if (index->checked_version == version) return;
    for (uint32_t i = 0; i < index->capacity; i++) {
        index->slots[i].tally = 0;
        index->slots[i].tally_first = NULL;
    }
    bool pending = JS_HasException(ctx), checked = true;
    const os64_html_node_t *root = dom->document->document;
    for (const os64_html_node_t *at = root->first_child; checked && at != NULL; at = d_walk_next(root, at)) {
        DWindowName names[2];
        size_t count = window_names_of(at, names);
        for (size_t i = 0; i < count && checked; i++) {
            JSAtom atom = JS_NewAtomLen(ctx, names[i].text, names[i].length);
            if (atom == JS_ATOM_NULL) { checked = false; break; }
            DWindowNameSlot *slot = window_index_slot(index, atom);
            if (slot->atom != atom) window_index_table_wrong(ctx, atom, "lacks a name the tree supplies", 0, 1);
            JS_FreeAtom(ctx, atom);
            if (slot->tally++ == 0) slot->tally_first = at;
        }
    }
    for (uint32_t i = 0; checked && i < index->capacity; i++) {
        const DWindowNameSlot *slot = &index->slots[i];
        if (slot->atom == JS_ATOM_NULL) continue;
        if (slot->count != slot->tally) window_index_table_wrong(ctx, slot->atom, "counts wrongly", slot->count, slot->tally);
        if (slot->first != NULL && slot->first != slot->tally_first)
            window_index_table_wrong(ctx, slot->atom, "caches a first element that is not first", slot->count, slot->tally);
    }
    if (!pending && JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    if (checked) index->checked_version = version;
}
#endif

/* How many connected elements of the document tree supply the key: 0, 1,
 * or 2 for more than one. -1 with an exception pending when the budget
 * refused a walk. */
static int window_names_count(os64_dom_t *dom, JSContext *ctx, DWindowKey *key, uint32_t *count)
{
    int ready = window_index_ready(dom, ctx);
    if (ready < 0) return -1;
    *count = 0;
    if (ready) {
        DWindowNameSlot *slot = window_index_slot(dom->window_index, key->atom);
        if (slot->atom == key->atom) *count = slot->count;
#ifdef OS64_DOM_NAME_INDEX_CHECK
        window_index_check_table(dom, ctx, dom->window_index);
        window_index_check(dom, ctx, key->atom, *count, slot->atom == key->atom ? slot->first : NULL);
#endif
        if (*count > 2) *count = 2;
        return 0;
    }
    if (window_key_text(ctx, key) < 0) return -1;
    if (key->text == NULL || !key->length) return 0;
    const os64_html_node_t *first;
    bool multiple;
    if (window_named_elements(dom, ctx, key->text, key->length, &first, &multiple) < 0) return -1;
    *count = first ? multiple ? 2 : 1 : 0;
    return 0;
}

/* The first element in tree order supplying a key that one element was
 * found to supply: the cache, or a walk that fills it. 1 found, 0 none, -1
 * with an exception pending when the budget refused the walk. */
static int window_names_first(os64_dom_t *dom, JSContext *ctx, DWindowKey *key, const os64_html_node_t **first)
{
    struct DWindowIndex *index = dom->window_index;
    DWindowNameSlot *slot = index != NULL && index->slots != NULL ? window_index_slot(index, key->atom) : NULL;
    if (slot != NULL && slot->atom == key->atom && slot->first != NULL) { *first = slot->first; return 1; }
    *first = NULL;
    if (window_key_text(ctx, key) < 0) return -1;
    bool multiple;
    if (key->text != NULL && window_named_elements(dom, ctx, key->text, key->length, first, &multiple) < 0)
        return -1;
    if (slot != NULL && slot->atom == key->atom) slot->first = *first;
    return *first != NULL;
}
