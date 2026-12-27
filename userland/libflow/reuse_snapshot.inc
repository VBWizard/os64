// A layout's history cursor advances, but its origin version does not. Dirty
// bits therefore accumulate over the saved membership, never current parents.
// The owning tree pins the document while this index can name removed nodes.
typedef struct {
    const os64_html_node_t *node;
    size_t parent;
    const FBox *box;
    bool changed, dirty, ambiguous, animated;
    // Inside a host whose whole saved flat subtree the slot rule has marked
    // (reuse_mark_host), so marking it again would walk it for nothing.
    bool hosted;
} FReuseNode;

struct FReuseSnapshot {
    os64_html_reader_t *reader;
    flow_reuse_inputs_t inputs;
    flow_env_t env;
    const os64_html_document_t *doc;
    // The tree's styles, which live as long as it does (reuse_told_at).
    const FStyles *styles;
    uint64_t generation, version;
    size_t count, slots, bytes, ncalls, nitems;
    int32_t width;
    bool lost;
    // A change was read since the snapshot's version that adds or removes
    // nodes, changes a text, changes a tree's adopted sheets, or sets an
    // attribute boxes may read (reuse_attr_styled_only), to a node in the
    // page (reuse_in_page): boxes or their text may differ, whatever the
    // styles say, so a tree kept by a restyle in place
    // (flow_restyle_in_place) cannot answer for it. One under an element
    // styled `display: none` is no exception: what a select's options say,
    // a picture's sources, a slot's assignments and more are read there by
    // others than the boxes.
    // `structural_at` and `structural_what`: the element the first such
    // change is told at (reuse_told_at) and what it was, for the record
    // (flow_restyle_t.at, .detail).
    bool structural;
    const os64_html_node_t *structural_at;
    char structural_what[40];
    // Nodes, hash slots and per-box call records share this allocation.
};

_Static_assert(sizeof(FReuseSnapshot) % _Alignof(FReuseNode) == 0,
               "snapshot node array must be aligned");

static FReuseNode *reuse_nodes(FReuseSnapshot *r)
{
    return (FReuseNode *)(r + 1);
}
static uint32_t *reuse_slots(FReuseSnapshot *r)
{
    return (uint32_t *)(reuse_nodes(r) + r->count);
}
static FReuseCall *reuse_calls(FReuseSnapshot *r)
{
    return (FReuseCall *)(reuse_slots(r) + r->slots);
}
static size_t reuse_hash(const os64_html_node_t *node, size_t slots)
{
    uint64_t x = (uintptr_t)node;
    x ^= x >> 33; x *= UINT64_C(0xff51afd7ed558ccd); x ^= x >> 33;
    return (size_t)x & (slots - 1);
}
static size_t reuse_find(FReuseSnapshot *r, const os64_html_node_t *node)
{
    if (!node) return SIZE_MAX;
    uint32_t *slots = reuse_slots(r);
    size_t at = reuse_hash(node, r->slots);
    while (slots[at]) {
        size_t i = slots[at] - 1;
        if (reuse_nodes(r)[i].node == node) return i;
        at = (at + 1) & (r->slots - 1);
    }
    return SIZE_MAX;
}
static void reuse_snapshot_free(FReuseSnapshot *r)
{
    if (!r) return;
    os64_html_reader_free(r->reader);
    FReuseCall *calls = reuse_calls(r);
    for (size_t i = 0; i < r->ncalls; ++i) calls[i].box->reuse_call = NULL;
    os64_free(r);
}
// The snapshot is of what was laid out: the flat tree (internal.h), in
// pre-order, each node's parent its flat parent.
static const os64_html_node_t *reuse_next(const os64_html_document_t *doc, const os64_html_node_t *node)
{
    return flat_after(doc, NULL, node, true);
}
static void reuse_mark(FReuseSnapshot *r, const os64_html_node_t *node)
{
    size_t i = reuse_find(r, node);
    if (i != SIZE_MAX) reuse_nodes(r)[i].changed = reuse_nodes(r)[i].dirty = true;
}
// SHADOW_DOM.md § 5's slot rule. A host and everything saved under it
// changed, so nothing in its flat subtree is reused: the first version of
// the rule, which leaves finer reuse to a measured later step. A pre-order
// subtree is the run after its root whose saved parents are at or past the
// root. Each node it reaches is `hosted`, so a host already covered, by
// an earlier change or by a host round it, is not walked again.
static void reuse_mark_host(FReuseSnapshot *r, const os64_html_node_t *host)
{
    size_t h = host != NULL ? reuse_find(r, host) : SIZE_MAX;
    if (h == SIZE_MAX) return;
    FReuseNode *nodes = reuse_nodes(r);
    if (nodes[h].hosted) return;
    nodes[h].changed = nodes[h].dirty = nodes[h].hosted = true;
    for (size_t i = h + 1; i < r->count && nodes[i].parent != SIZE_MAX && nodes[i].parent >= h; ++i)
        nodes[i].changed = nodes[i].dirty = nodes[i].hosted = true;
}
// Every host whose flat children a change at `target` can move: the host
// `target` is (its children changed), the host it is a child of (it was
// added, removed, or its `slot` attribute set), and the host of the shadow
// tree it is in (a slot or anything round one changed). It over-marks on
// purpose: any change there maps to those hosts, a host child's own text
// or an attribute that is not `slot` included, which costs reuse and never
// correctness.
static void reuse_slot_rule(FReuseSnapshot *r, const os64_html_node_t *target)
{
    if (target == NULL) return;
    if (target->shadow_root) reuse_mark_host(r, target);
    if (target->parent && target->parent->shadow_root) reuse_mark_host(r, target->parent);
    const os64_html_node_t *root = target;
    while (root->parent) root = root->parent;
    reuse_mark_host(r, os64_html_shadow_host(root));
}
// Whether an attribute change is one only the cascade reads, so that the
// styles it makes say everything it can change: `class`, `style` and `id`,
// and the `data-` and `aria-` attributes, which no box reads. Every other
// attribute may be read by box generation or placement themselves (a
// canvas's or an image's size, `colspan`, a list's `start`, an image's
// `src` or `alt`, an input's `type`), and is counted as structural.
static bool reuse_name_begins(const char *n, const char *prefix)
{
    for (; *prefix != '\0'; n++, prefix++)
        if (*n != *prefix)
            return false;
    return true;
}
static bool reuse_attr_styled_only(const os64_html_change_entry_t *e)
{
    const char *n = e->attr_ns == NULL ? e->attr_name : NULL;
    if (n == NULL)
        return false;
    return os64_streq(n, "class") || os64_streq(n, "style") || os64_streq(n, "id") ||
           reuse_name_begins(n, "data-") || reuse_name_begins(n, "aria-");
}

// Whether a change at `n` is in the document the tree lays out: `n`'s
// shadow-including root is that document (a shadow root reaching it
// through its host). No box reads a node outside it, a fragment a script
// builds or a node it removed, and such a node comes into the page only by
// an insertion and leaves it only by a removal, each a change of a node in
// it. Read after the fact, a change to a node that has since left was one
// before a removal, and one to a node that has since come in was one before
// an insertion: either way the page's own change is in the log. NULL is
// taken as in it.
static bool reuse_in_page(const os64_html_document_t *doc, const os64_html_node_t *n)
{
    return n == NULL || os64_html_shadow_including_root(n) == doc->document;
}

// The element a change at `n` is told at: `n` or its nearest flat-tree
// ancestor with a record in the tree's styles, or NULL for none (a node in
// no slot, say). A change's own target may be a node made since the tree
// pinned its document, which may be reclaimed once the change is read; an
// element with a record was styled under that pin, and lives as long as
// the tree.
static const os64_html_node_t *reuse_told_at(const FReuseSnapshot *r, const os64_html_node_t *n)
{
    for (; r->styles != NULL && n != NULL; n = f_flat_parent(r->doc, n))
        if (n->kind == OS64_HTML_ELEMENT && f_style_of(r->styles, n) != NULL)
            return n;
    return NULL;
}

// An element's custom state is the cascade's to read; a STATE change on a
// document or a shadow root is its adopted sheets. An attribute is
// structural unless only the cascade reads it. None is, to a node outside
// the page (reuse_in_page).
bool flow_change_structural(const os64_html_document_t *doc, const os64_html_change_entry_t *entry)
{
    return (entry->kind == OS64_HTML_CHANGE_CHILDREN || entry->kind == OS64_HTML_CHANGE_TEXT ||
            (entry->kind == OS64_HTML_CHANGE_STATE && entry->target != NULL &&
             entry->target->kind != OS64_HTML_ELEMENT) ||
            (entry->kind == OS64_HTML_CHANGE_ATTR && !reuse_attr_styled_only(entry))) &&
           reuse_in_page(doc, entry->target);
}

static bool reuse_read(FReuseSnapshot *r, flow_reuse_stats_t *stats)
{
    if (r->lost) return false;
    const os64_html_change_entry_t *entry;
    if (os64_html_changes(r->reader, &entry) < 0) {
        r->lost = true;
        // A disqualified slow reader must stop retaining history immediately.
        os64_html_reader_free(r->reader); r->reader = NULL;
        return false;
    }
    bool shadows = os64_html_has_shadow_roots(r->doc);
    for (; entry; entry = entry->next) {
        // A user action's bits reach a box through its style alone, which
        // every reuse compares, so where the pointer or the focus is dirties
        // nothing: the elements above it are the page's largest boxes.
        if (os64_html_change_user_action(entry)) continue;
        if (flow_change_structural(r->doc, entry)) {
            if (!r->structural) {
                r->structural_at = reuse_told_at(r, entry->target);
                const char *what = entry->kind == OS64_HTML_CHANGE_CHILDREN ? "children"
                                 : entry->kind == OS64_HTML_CHANGE_TEXT ? "text"
                                 : entry->kind == OS64_HTML_CHANGE_STATE ? "adopted sheets" : "attribute ";
                size_t n = os64_strlen(what);
                os64_memcpy(r->structural_what, what, n);
                if (entry->kind == OS64_HTML_CHANGE_ATTR && entry->attr_name != NULL)
                    for (const char *a = entry->attr_name; *a != '\0' && n + 1 < sizeof(r->structural_what); a++)
                        r->structural_what[n++] = *a;
                r->structural_what[n] = '\0';
            }
            r->structural = true;
        }
        reuse_mark(r, entry->target);
        for (size_t i = 0; i < entry->nadded; ++i) reuse_mark(r, entry->added[i]);
        for (size_t i = 0; i < entry->nremoved; ++i) reuse_mark(r, entry->removed[i]);
        if (shadows) reuse_slot_rule(r, entry->target);
    }
    // Preorder index: the saved parent precedes its children, even if current
    // DOM links have moved those children elsewhere or disconnected them.
    FReuseNode *nodes = reuse_nodes(r);
    for (size_t i = r->count; i-- > 0;) {
        if (nodes[i].dirty && nodes[i].parent != SIZE_MAX)
            nodes[nodes[i].parent].dirty = true;
        stats->dirty_nodes += nodes[i].changed;
        stats->dirty_subtrees += nodes[i].dirty;
    }
    return true;
}
static bool reuse_inputs_equal(const flow_reuse_inputs_t *a, const flow_reuse_inputs_t *b)
{
    return a->resource_owner && a->resource_owner == b->resource_owner &&
           a->fonts_revision == b->fonts_revision && a->replaced_revision == b->replaced_revision &&
           a->state_owner == b->state_owner && a->state_version == b->state_version;
}
static bool reuse_environment_equal(const flow_env_t *a, const flow_env_t *b)
{
    // ctx may name a temporary Page copy. The explicit resource owner/revisions
    // certify the resolver's answers across those copies; pointers alone cannot.
    return a->text == b->text && a->fonts == b->fonts && a->replaced_size == b->replaced_size &&
           a->viewport_font_px == b->viewport_font_px && a->default_generic == b->default_generic &&
           a->ink == b->ink && a->link_ink == b->link_ink && a->paper == b->paper &&
           a->max_arena_bytes == b->max_arena_bytes && a->viewport_height == b->viewport_height &&
           a->zoom == b->zoom && a->static_only == b->static_only && a->scripting == b->scripting &&
           a->svg == b->svg && a->ticks == b->ticks;
}
static void reuse_source_prepare(flow_tree_t *tree, const flow_tree_t *previous,
                                 int32_t width, const flow_env_t *env,
                                 const flow_reuse_inputs_t *inputs)
{
    flow_reuse_stats_t *stats = &tree->reuse_stats;
    if (!inputs->resource_owner) { stats->refused[FLOW_REUSE_INPUTS_CHANGED]++; return; }
    if (previous && previous->incomplete) { stats->refused[FLOW_REUSE_INCOMPLETE]++; return; }
    if (!previous || previous->doc != tree->doc || !previous->reuse) {
        stats->refused[FLOW_REUSE_NO_SOURCE]++; return;
    }
    FReuseSnapshot *r = previous->reuse;
    // Drain the source independently of an environment miss, so a long-lived
    // displayed tree does not lag unnecessarily behind hidden measurements.
    if (!reuse_read(r, stats)) { stats->refused[FLOW_REUSE_HISTORY_LOST]++; return; }
    if (r->width != width || r->doc != tree->doc ||
        r->generation != garb_cascade_generation(env->cascade) ||
        tree->doc->quirks == OS64_HTML_QUIRKS || !reuse_inputs_equal(&r->inputs, inputs) ||
        !reuse_environment_equal(&r->env, env)) {
        stats->refused[FLOW_REUSE_INPUTS_CHANGED]++; return;
    }
    stats->source_ready = true;
}
// Include atomic content in the identity inventory. A node with more than one
// box cannot select a source by identity alone; ordered anonymous children are
// matched separately. The box builder bounds this recursion by F_DEPTH_MAX.
static void reuse_index_boxes(FReuseSnapshot *r, FBox *b)
{
    if (!b) return;
    b->reuse_call = &reuse_calls(r)[r->ncalls++];
    b->reuse_call->box = b;
    r->nitems += b->nitems;
    size_t i = reuse_find(r, b->node);
    if (i != SIZE_MAX) {
        FReuseNode *n = &reuse_nodes(r)[i];
        if (n->box) n->ambiguous = true;
        else n->box = b;
    }
    for (FBox *c = b->first; c; c = c->next) reuse_index_boxes(r, c);
    for (const FItem *it = b->items; it; it = it->next)
        if (it->content) reuse_index_boxes(r, it->content);
}
static FReuseSnapshot *reuse_snapshot_new(flow_tree_t *tree, int32_t width,
                                         const flow_env_t *env, const flow_reuse_inputs_t *inputs)
{
    flow_reuse_stats_t *stats = &tree->reuse_stats;
    if (!inputs->resource_owner) return NULL;
    if (tree->boxes->incomplete || tree->doc->refusal ||
        (tree->model && os64_page_incomplete(tree->model))) {
        stats->refused[FLOW_REUSE_INCOMPLETE]++; return NULL;
    }
    size_t cap = f_arena_budget(env), count = 0;
    if (cap < sizeof(FReuseSnapshot)) goto budget;
    for (const os64_html_node_t *n = tree->doc->document; n; n = reuse_next(tree->doc, n)) {
        if (count >= (cap - sizeof(FReuseSnapshot)) / sizeof(FReuseNode) || count >= UINT32_MAX / 2)
            goto budget;
        ++count;
    }
    size_t slots = 2;
    while (slots < count * 2) slots *= 2;
    size_t bytes = sizeof(FReuseSnapshot) + count * sizeof(FReuseNode);
    if (slots > (cap - bytes) / sizeof(uint32_t)) goto budget;
    bytes += slots * sizeof(uint32_t);
    if (tree->boxes->count > (cap - bytes) / sizeof(FReuseCall)) goto budget;
    bytes += tree->boxes->count * sizeof(FReuseCall);
    FReuseSnapshot *r = os64_calloc(1, bytes);
    if (!r) { stats->refused[FLOW_REUSE_NO_MEMORY]++; return NULL; }
    *r = (FReuseSnapshot){.inputs = *inputs, .env = *env, .doc = tree->doc, .styles = tree->styles,
        .generation = tree->styles->cascade_generation, .version = os64_html_version(tree->doc),
        .count = count, .slots = slots, .bytes = bytes, .width = width};
    // These borrowed context pointers are not comparison inputs. Keep no
    // stale temporary Page/timeline address in the persistent descriptor.
    r->env.ctx = NULL; r->env.cascade = NULL; r->env.timeline = NULL;
    FReuseNode *nodes = reuse_nodes(r);
    uint32_t *hash = reuse_slots(r);
    size_t i = 0;
    for (const os64_html_node_t *n = tree->doc->document; n; n = reuse_next(tree->doc, n), ++i) {
        nodes[i] = (FReuseNode){.node = n, .parent = reuse_find(r, f_flat_parent(tree->doc, n))};
        const FStyled *st = f_style_of(tree->styles, n);
        nodes[i].animated = (nodes[i].parent != SIZE_MAX && nodes[nodes[i].parent].animated) ||
                           (st && (st->motion || st->style.animations.nname || st->style.animating));
        size_t at = reuse_hash(n, slots);
        while (hash[at]) at = (at + 1) & (slots - 1);
        hash[at] = (uint32_t)i + 1;
    }
    reuse_index_boxes(r, tree->boxes->root);
    stats->nodes_indexed = count;
    stats->metadata_bytes = stats->metadata_peak = bytes;
    return r;
budget:
    stats->refused[FLOW_REUSE_BUDGET]++;
    return NULL;
}
static void reuse_snapshot_finish(flow_tree_t *tree)
{
    FReuseSnapshot *r = tree->reuse;
    if (!r) return;
    if (tree->incomplete) {
        tree->reuse_stats.refused[FLOW_REUSE_INCOMPLETE]++;
        goto discard;
    }
    r->reader = os64_html_reader_new((os64_html_document_t *)tree->doc, r->version);
    if (r->reader) return;
    tree->reuse_stats.refused[FLOW_REUSE_NO_MEMORY]++;
discard:
    reuse_snapshot_free(r); tree->reuse = NULL;
    tree->reuse_stats.nodes_indexed = 0;
    tree->reuse_stats.metadata_bytes = 0;
}
