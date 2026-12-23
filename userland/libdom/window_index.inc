/* THE WINDOW'S NAME INDEX (IFRAME.md § The Page tree, F.7.11 as built).
 *
 * A lookup that reaches the named-properties object (window_names.inc) asks
 * two questions of the document tree: does a connected element supply this
 * name, and which is first in tree order. A walk of every element answers
 * both, and every lookup that passes that object on the global's prototype
 * chain would pay for it, a miss and `addEventListener` alike. The index
 * answers both from a table, so a miss of a name no element has walks
 * nothing, and asking allocates no string unless the name is a number or
 * not ASCII.
 *
 * The table maps a name's atom to a slot that is KNOWN, holding how many
 * connected elements of the document tree supply the name (0, 1, or 2 for
 * more) and the first of them in tree order, and, in a table built while
 * the cluster has a hook, how many of the tree's iframes offer it as their
 * frame's name (THE FRAME KIND, counted the same way; a table built the
 * other way is rebuilt at its next lookup), or UNKNOWN. A name with no slot
 * is supplied by no element and offered by no iframe the table counts. One
 * walk builds the table at the first named
 * lookup made after the binding is installed (installation's own reads
 * walk), making a known slot for every name the tree supplies; a page that
 * never asks a named lookup never builds it.
 *
 * A consumer of the document's listener (mutation.c), which hears every
 * child list and attribute change the tree takes, keeps it from then on, and
 * it NEVER DERIVES A COUNT FROM A RECORD: libhtml's records say what changed,
 * not what the tree was before (a node replaced by its own child is already
 * in its new place when its removal is told; two attributes changed at once
 * are told after the final list is in place). A record only says which
 * names may have changed, and upkeep marks each of them unknown: an id or
 * name attribute's old value and the element's id and name now, and the id
 * and name of every element in the subtrees a child list change added or
 * removed (an iframe's name among them, when the table counts the frame
 * kind). It tests no connectivity, pairs no values and depends on no order
 * among the records. A lookup of an unknown name walks the tree for that one
 * name, as a lookup without the table does, and stores the answer, so the
 * truth about a name is always the tree's, read after the change. The first
 * element is a borrowed pointer, and safely so: an element leaves the tree
 * only by a change whose record names it or a subtree holding it, which
 * makes its names unknown and clears the pointer.
 *
 * Upkeep runs inside libhtml's listener, so it runs no script, throws
 * nothing into the page and polls no budget. It may make an atom, which
 * allocates when the name is new to the engine, and the table grows when a
 * name is new to it. When either fails the table is dropped, any exception
 * upkeep left pending is cleared, and the next lookup builds it again, or
 * walks the document when that fails too. A table that would grow mostly to
 * hold unknown names is dropped instead of grown, so names a page churns and
 * never asks for cost it a build, not memory without bound. A slot keeps
 * its atom until the table is next resized, when a known slot whose counts
 * are both zero gives it up, so churning the same names allocates nothing. The
 * listener stopping
 * releases the table (d_mutation_stop), since nothing keeps it then. */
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

/* The attributes are in the null namespace: DOM's ID is the id attribute
 * there, and the name content attribute is too, so one of either name set in
 * another namespace (setAttributeNS) supplies nothing. */
static size_t window_names_of(const os64_html_node_t *node, DWindowName out[2])
{
    if (node->kind != OS64_HTML_ELEMENT) return 0;
    const os64_html_attr_t *id = os64_html_attr_ns(node, NULL, "id");
    const os64_html_attr_t *name = window_names_by_name(node) ? os64_html_attr_ns(node, NULL, "name") : NULL;
    return window_names_from(node, window_name_text(id ? id->value : NULL),
        window_name_text(name ? name->value : NULL), out);
}

/* THE FRAME KIND: the name attribute an iframe of the document tree offers
 * as its frame's target name while no context holds it (window_frame_by_name
 * reads it so; a context, once made, answers by the name it was made with).
 * An iframe offers it beside its id, which it supplies as any element does;
 * the slot counts the two apart (DWindowNameSlot.frames), since a frame's
 * name comes before every element's (HTML § 7.2.2.3). */
static bool window_is_iframe(const os64_html_node_t *node)
{
    return node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML && node->tag == OS64_HTML_TAG_IFRAME;
}

static DWindowName window_frame_name_of(const os64_html_node_t *node)
{
    if (!window_is_iframe(node)) return (DWindowName){NULL, 0};
    const os64_html_attr_t *name = os64_html_attr_ns(node, NULL, "name");
    return window_name_text(name ? name->value : NULL);
}

/* The frame kind is counted only while the cluster has a hook, since only
 * then does a frame's name name anything (window_names.inc); a table built
 * the other way is rebuilt at its next lookup (window_index_ready). */
static bool window_frame_kind(const os64_dom_t *dom)
{
    return dom->cluster && dom->cluster->frame_wanted;
}

static bool window_frame_match(const os64_html_node_t *node, const char *name, size_t length)
{
    DWindowName frame = window_frame_name_of(node);
    return frame.length && frame.length == length && !os64_memcmp(frame.text, name, length);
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
    os64_js_status_t status = os64_js_query_budget(&dom->query);
    if (status == OS64_JS_OK || status == OS64_JS_BAD_ARGUMENT) return 0;
    d_error(ctx, "InvalidStateError", "Window name lookup requires a live script budget");
    return -1;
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

/* A slot a resize lets go: one known to be supplied by no element, which a
 * missing slot says as well. An unknown slot stays, since its name may be
 * in the tree. */
static bool window_index_spare(const DWindowNameSlot *slot)
{
    return slot->known && slot->count == 0 && slot->frames == 0;
}

/* A table sized for the slots worth keeping and `extra` more, at a load of
 * a quarter, so it grows again only when half full; a spare slot's atom is
 * released here. False, the old table untouched, when no memory. */
static bool window_index_resize(os64_dom_t *dom, struct DWindowIndex *index, uint32_t extra)
{
    uint64_t live = extra;
    for (uint32_t i = 0; i < index->capacity; i++)
        live += index->slots[i].atom != JS_ATOM_NULL && !window_index_spare(&index->slots[i]);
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
        if (window_index_spare(&old[i])) { JS_FreeAtomRT(dom->engine, old[i].atom); continue; }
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
    index->capacity = index->held = index->unknown = 0;
}

/* The slot for `name`, made known with no element (the build counts it) or
 * unknown (upkeep's) when the table has none. NULL when the table cannot
 * keep the name: no atom, no memory to grow, or a growth when three
 * quarters or more of what it holds is unknown. The names a build makes
 * known are more than a quarter of what the table holds when it first
 * grows, and the next growth needs the table to hold twice as many, so a
 * table grows at most once to hold names nobody has asked for and stays
 * within a few times the size its build gave it. */
static DWindowNameSlot *window_index_take(os64_dom_t *dom, struct DWindowIndex *index, JSContext *ctx,
    DWindowName name, bool known)
{
    JSAtom atom = JS_NewAtomLen(ctx, name.text, name.length);
    if (atom == JS_ATOM_NULL) return NULL;
    DWindowNameSlot *slot = window_index_slot(index, atom);
    if (slot->atom == atom) {
        JS_FreeAtom(ctx, atom);
        return slot;
    }
    if ((index->held + 1) * 2 > index->capacity) {
        if ((uint64_t)index->unknown * 4 >= (uint64_t)index->held * 3 || !window_index_resize(dom, index, 1)) {
            JS_FreeAtom(ctx, atom);
            return NULL;
        }
        slot = window_index_slot(index, atom);
    }
    *slot = (DWindowNameSlot){.atom = atom, .known = known, .count = 0, .frames = 0, .first = NULL};
    index->held++;
    index->unknown += !known;
    return slot;
}

/* A name a change may have touched: whatever the slot knew is forgotten,
 * and the next lookup of the name walks for it. */
static bool window_index_forget(os64_dom_t *dom, struct DWindowIndex *index, JSContext *ctx, DWindowName name)
{
    DWindowNameSlot *slot = window_index_take(dom, index, ctx, name, false);
    if (slot == NULL) return false;
    if (slot->known) {
        slot->known = false;
        index->unknown++;
    }
    slot->count = 0;
    slot->frames = 0;
    slot->first = NULL;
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

/* The binding's own context, asked for once a change has a name to mark. */
typedef struct {
    os64_dom_t *dom;
    struct DWindowIndex *index;
    JSContext *ctx;
    bool pending;
} DWindowUpkeep;

static bool window_upkeep_forget(DWindowUpkeep *u, DWindowName name)
{
    if (name.length == 0) return true;
    if (u->ctx == NULL) {
        u->ctx = os64_js_query_realm_context(&u->dom->query, u->dom->realm);
        if (u->ctx == NULL) return false;
        u->pending = JS_HasException(u->ctx);
    }
    return window_index_forget(u->dom, u->index, u->ctx, name);
}

/* The names `node` supplies now, its frame's name among them when the table
 * counts the frame kind. */
static bool window_upkeep_node(DWindowUpkeep *u, const os64_html_node_t *node)
{
    DWindowName names[2];
    size_t count = window_names_of(node, names);
    for (size_t i = 0; i < count; i++)
        if (!window_upkeep_forget(u, names[i])) return false;
    return !u->index->frames || window_upkeep_forget(u, window_frame_name_of(node));
}

/* Every element of each run's subtree, as the subtree is now, whatever
 * tree the run left or joined: an element that has since moved out of the
 * subtree has a record of its own that names it. */
static bool window_upkeep_runs(DWindowUpkeep *u, const os64_html_node_t *run, size_t length)
{
    for (size_t i = 0; i < length && run != NULL; i++, run = run->next)
        for (const os64_html_node_t *at = run; at != NULL; at = d_walk_next(run, at))
            if (!window_upkeep_node(u, at)) return false;
    return true;
}

/* An id, or a name on one of the four tags (or on an iframe, when the table
 * counts the frame kind), set, changed or removed: the value it had, and
 * the element's names now. Its other attribute's value when the record was
 * made is not needed: any change to that has a record of its own. */
static bool window_upkeep_attr(DWindowUpkeep *u, const os64_html_change_t *change)
{
    const os64_html_node_t *node = change->target;
    if (node->kind != OS64_HTML_ELEMENT || change->attr_name == NULL) return true;
    if (!os64_streq(change->attr_name, "id") &&
        !(os64_streq(change->attr_name, "name") &&
          (window_names_by_name(node) || (u->index->frames && window_is_iframe(node)))))
        return true;
    if (change->attr_old != NULL) {
        /* Stored values end at their first NUL, as the walk reads them. */
        const char *nul = os64_memchr(change->attr_old, 0, change->attr_old_len);
        DWindowName old = {change->attr_old, nul ? (size_t)(nul - change->attr_old) : change->attr_old_len};
        if (!window_upkeep_forget(u, old)) return false;
    }
    return window_upkeep_node(u, node);
}

static void window_index_changed(os64_dom_t *dom, const os64_html_change_t *change)
{
    struct DWindowIndex *index = dom->window_index;
    if (index->slots == NULL) return;
    DWindowUpkeep u = {dom, index, NULL, false};
    bool kept = true;
    if (change->kind == OS64_HTML_CHANGE_CHILDREN)
        kept = window_upkeep_runs(&u, change->removed, change->nremoved) &&
               window_upkeep_runs(&u, change->added, change->nadded);
    else if (change->kind == OS64_HTML_CHANGE_ATTR) kept = window_upkeep_attr(&u, change);
    if (!kept) window_index_fail(dom, index, u.ctx, u.pending);
}

/* ── Building ──────────────────────────────────────────────────────────── */

/* 1 with a table; 0 with none (no listener to keep one, or no memory), and
 * the lookup walks; -1 with an exception pending when the budget refused
 * the walk, which leaves no table. A lookup made before the binding is
 * installed is libdom's own (installing reads absent globals through the
 * chain), not the page's, and builds nothing. The walk visits elements in
 * tree order, so the first element a slot is given is the first. */
static int window_index_ready(os64_dom_t *dom, JSContext *ctx)
{
    struct DWindowIndex *index = dom->window_index;
    if (!dom->mutation_installed) return 0;
    bool frames = window_frame_kind(dom);
    if (index != NULL && index->slots != NULL) {
        if (index->frames == frames) return 1;
        window_index_release(dom, index);
    }
    if (!dom->window_index_open || dom->installing) return 0;
    if (index == NULL) {
        index = d_alloc_kind(dom, sizeof(*index), OS64_DOM_MEM_NAMES);
        if (index == NULL) return 0;
        dom->window_index = index;
    }
    if (!window_index_resize(dom, index, 0)) return 0;
    index->frames = frames;
    bool pending = JS_HasException(ctx);
    const os64_html_node_t *root = dom->document->document;
    size_t steps = 0;
    for (const os64_html_node_t *at = root->first_child; at != NULL; at = d_walk_next(root, at)) {
        if (window_names_poll(dom, ctx, &steps) < 0) { window_index_release(dom, index); return -1; }
        DWindowName names[2];
        size_t count = window_names_of(at, names);
        for (size_t i = 0; i < count; i++) {
            DWindowNameSlot *slot = window_index_take(dom, index, ctx, names[i], true);
            if (slot == NULL) {
                window_index_fail(dom, index, ctx, pending);
                return 0;
            }
            if (slot->count == 0) slot->first = at;
            if (slot->count < 2) slot->count++;
        }
        DWindowName frame = frames ? window_frame_name_of(at) : (DWindowName){NULL, 0};
        if (frame.length) {
            DWindowNameSlot *slot = window_index_take(dom, index, ctx, frame, true);
            if (slot == NULL) {
                window_index_fail(dom, index, ctx, pending);
                return 0;
            }
            if (slot->frames < 2) slot->frames++;
        }
    }
    if (!index->listening) {
        d_mutation_register(dom, &index->consumer, window_index_changed);
        index->listening = true;
    }
    index->builds++;
    return 1;
}

/* The table goes when the listener stops (d_mutation_stop), which a
 * binding's drain does while the engine that owns the atoms lives; the
 * storage goes with the binding (its free), which runs after the engine is
 * gone and so releases no atom. */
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
 * (no table, or an unknown name), a child's name, a collection's filter. */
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

/* The elements supplying `name` (the first, and whether there are more)
 * and, when `kind` asks for the frame kind, how many iframes offer it as
 * their frame's name (0, 1, or 2 for more). The walk stops once it knows
 * every answer it was asked: without the frame kind, at the second element,
 * as it does with no hook; with it, once the frames are counted too. */
static int window_named_elements(os64_dom_t *dom, JSContext *ctx, const char *name, size_t length, bool kind,
    const os64_html_node_t **first, bool *multiple, uint8_t *frames)
{
    const os64_html_node_t *root = dom->document->document;
    size_t steps = 0;
    *first = NULL; *multiple = false; *frames = 0;
    /* Native DOM attribute storage is NUL-terminated. A key with an embedded
     * NUL may match a context name, but must not alias an attribute prefix. */
    if (os64_strlen(name) != length) return 0;
    for (const os64_html_node_t *at = root->first_child; at; at = d_walk_next(root, at)) {
        if (window_names_poll(dom, ctx, &steps) < 0) return -1;
        if (kind && at->tag == OS64_HTML_TAG_IFRAME && *frames < 2 && window_frame_match(at, name, length))
            ++*frames;
        if (!*multiple && d_window_named_match(at, name)) {
            if (*first) *multiple = true;
            else *first = at;
        }
        if (*multiple && (!kind || *frames == 2)) break;
    }
    return 0;
}

#ifdef OS64_DOM_NAME_INDEX_CHECK
/* THE CROSS-CHECK, test builds only: every answer a lookup gives with the
 * table built is the walk's answer too, present or absent, one or more, the
 * slot's first element and its frames (when the table counts the frame
 * kind), and the whole table is checked against the tree once the document
 * has changed (window_index_check_table). A change
 * upkeep failed to mark stops the suite at the next lookup. The walks poll
 * no budget, so checking changes no outcome. */
static void window_index_check(os64_dom_t *dom, JSContext *ctx, JSAtom atom, uint32_t count, uint8_t frames,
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
    bool kind = dom->window_index->frames;
    uint32_t found = 0, framed = 0;
    if (key.text != NULL && key.length && os64_strlen(key.text) == key.length)
        for (const os64_html_node_t *at = root->first_child; at && (found < 2 || (kind && framed < 2));
             at = d_walk_next(root, at)) {
            if (found < 2 && d_window_named_match(at, key.text)) { if (!found) first = at; found++; }
            if (kind && framed < 2 && window_frame_match(at, key.text, key.length)) framed++;
        }
    if ((count > 0) != (found > 0) || (count > 1) != (found > 1) || (cached != NULL && cached != first) ||
        frames != framed) {
        char line[220];
        int length = os64_snprintf(line, sizeof(line),
            "libdom: the Window's name index answered %u (frames %u)%s for '%.80s' where the tree holds %u (%u)\n",
            count, frames, cached != NULL && cached != first ? " with a stale first element" : "",
            key.text ? key.text : "(symbol)", found, framed);
        os64_write(2, line, length > 0 ? (size_t)length : 0);
        __builtin_trap();
    }
    window_key_free(ctx, &key);
}

static void window_index_table_wrong(JSContext *ctx, JSAtom atom, const char *what, uint32_t table, uint32_t tree)
{
    const char *text = atom != JS_ATOM_NULL ? JS_AtomToCString(ctx, atom) : NULL;
    char line[220];
    int length = os64_snprintf(line, sizeof(line),
        "libdom: the Window's name index %s for '%.80s': the table %u, the tree %u\n",
        what, text ? text : atom != JS_ATOM_NULL ? "(unreadable)" : "(the whole table)", table, tree);
    os64_write(2, line, length > 0 ? (size_t)length : 0);
    __builtin_trap();
}

/* The whole table against one walk, at a lookup made once the document has
 * changed since the last time it was checked, so a change upkeep failed to
 * mark is caught whether or not a later lookup asks its name: every known
 * slot's count is the number of connected elements supplying its name (2
 * for more), its first element the first of them, and its frames the number
 * of iframes offering it as their frame's name (2 for more; none when the
 * table does not count the frame kind), every name an element supplies or
 * an iframe offers has a slot, known or unknown, and the unknown slots are
 * as many as the table says. The tally lives in the check build's own slot fields,
 * so checking allocates nothing a harness counts or cuts; an atom the check
 * cannot make skips it. */
static void window_index_check_table(os64_dom_t *dom, JSContext *ctx, struct DWindowIndex *index)
{
    uint64_t version = os64_html_version(dom->document);
    if (index->checked_version == version) return;
    for (uint32_t i = 0; i < index->capacity; i++) {
        index->slots[i].tally = index->slots[i].tally_frames = 0;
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
        DWindowName frame = index->frames ? window_frame_name_of(at) : (DWindowName){NULL, 0};
        if (checked && frame.length) {
            JSAtom atom = JS_NewAtomLen(ctx, frame.text, frame.length);
            if (atom == JS_ATOM_NULL) { checked = false; break; }
            DWindowNameSlot *slot = window_index_slot(index, atom);
            if (slot->atom != atom) window_index_table_wrong(ctx, atom, "lacks a frame name the tree offers", 0, 1);
            JS_FreeAtom(ctx, atom);
            slot->tally_frames++;
        }
    }
    uint32_t unknown = 0;
    for (uint32_t i = 0; checked && i < index->capacity; i++) {
        const DWindowNameSlot *slot = &index->slots[i];
        if (slot->atom == JS_ATOM_NULL) continue;
        if (!slot->known) { unknown++; continue; }
        uint32_t tree = slot->tally < 2 ? slot->tally : 2;
        if (slot->count != tree) window_index_table_wrong(ctx, slot->atom, "counts wrongly", slot->count, slot->tally);
        if (slot->first != slot->tally_first)
            window_index_table_wrong(ctx, slot->atom, "holds a first element that is not first", slot->count, slot->tally);
        uint32_t frames = slot->tally_frames < 2 ? slot->tally_frames : 2;
        if (slot->frames != frames)
            window_index_table_wrong(ctx, slot->atom, "counts frames wrongly", slot->frames, slot->tally_frames);
    }
    if (checked && unknown != index->unknown)
        window_index_table_wrong(ctx, JS_ATOM_NULL, "miscounts its unknown slots", index->unknown, unknown);
    if (!pending && JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    if (checked) index->checked_version = version;
}
#endif

/* The table's slot for a key, or NULL with no table. */
static DWindowNameSlot *window_key_slot(os64_dom_t *dom, const DWindowKey *key)
{
    struct DWindowIndex *index = dom->window_index;
    return index != NULL && index->slots != NULL ? window_index_slot(index, key->atom) : NULL;
}

/* The tree's answer for a key the table cannot give, from a walk for its
 * name: how many elements supply it (0, 1, or 2 for more), the first, and
 * how many iframes offer it as their frame's name (0, 1, or 2 for more). An
 * unknown slot for the name takes the answer and is known again. -1 with an
 * exception pending when the budget refused the walk. */
static int window_names_walk(os64_dom_t *dom, JSContext *ctx, DWindowKey *key, uint32_t *count,
    const os64_html_node_t **first, uint8_t *frames)
{
    *count = 0;
    *first = NULL;
    *frames = 0;
    if (window_key_text(ctx, key) < 0) return -1;
    if (key->text == NULL || !key->length) return 0;
    bool multiple;
    /* A slot is given the answer the table counts: the frame kind when its
     * build counted it. */
    const struct DWindowIndex *index = dom->window_index;
    bool kind = index != NULL && index->slots != NULL ? index->frames : window_frame_kind(dom);
    if (window_named_elements(dom, ctx, key->text, key->length, kind, first, &multiple, frames) < 0) return -1;
    *count = *first ? multiple ? 2 : 1 : 0;
    DWindowNameSlot *slot = window_key_slot(dom, key);
    if (slot != NULL && slot->atom == key->atom && !slot->known) {
        slot->known = true;
        slot->count = (uint8_t)*count;
        slot->frames = *frames;
        slot->first = *first;
        dom->window_index->unknown--;
        dom->window_index->walks++;
    }
    return 0;
}

/* How many connected elements of the document tree supply the key (0, 1,
 * or 2 for more than one), and how many of its iframes offer it as their
 * frame's name, counted the same way. A known slot answers, a missing one
 * answers 0, and an unknown one or no table walks. -1 with an exception
 * pending when the budget refused a walk. */
static int window_names_count(os64_dom_t *dom, JSContext *ctx, DWindowKey *key, uint32_t *count, uint8_t *frames)
{
    int ready = window_index_ready(dom, ctx);
    if (ready < 0) return -1;
    *count = 0;
    *frames = 0;
    DWindowNameSlot *slot = ready ? window_index_slot(dom->window_index, key->atom) : NULL;
    if (slot != NULL && slot->atom == key->atom && slot->known) {
        *count = slot->count;
        *frames = slot->frames;
    } else if (slot == NULL || slot->atom == key->atom) {
        const os64_html_node_t *first;
        if (window_names_walk(dom, ctx, key, count, &first, frames) < 0) return -1;
    }
#ifdef OS64_DOM_NAME_INDEX_CHECK
    if (ready && (slot = window_key_slot(dom, key)) != NULL) {
        window_index_check_table(dom, ctx, dom->window_index);
        window_index_check(dom, ctx, key->atom, *count, *frames,
            slot->atom == key->atom && slot->known ? slot->first : NULL);
    }
#endif
    return 0;
}

/* The first element in tree order supplying a key: the table's, or a walk's.
 * 1 found, 0 none, -1 with an exception pending when the budget refused the
 * walk. */
static int window_names_first(os64_dom_t *dom, JSContext *ctx, DWindowKey *key, const os64_html_node_t **first)
{
    DWindowNameSlot *slot = window_key_slot(dom, key);
    *first = NULL;
    if (slot != NULL && slot->atom != key->atom) return 0;
    if (slot != NULL && slot->known) *first = slot->first;
    else {
        uint32_t count;
        uint8_t frames;
        if (window_names_walk(dom, ctx, key, &count, first, &frames) < 0) return -1;
    }
    return *first != NULL;
}
