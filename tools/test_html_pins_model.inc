/* The pin rule's model (libhtml core.c, Pins and retirement): a random walk
 * over a lifetime group of three documents, one of which joins halfway.
 *
 * Safety: every pin keeps a snapshot of what its document's tree held when
 * it was taken, each node and each text and attribute value with a copy of
 * its bytes, and every live snapshot is read back after every step: a freed
 * block is the sanitizer's report, a changed one a FAIL.
 * Precision: every retired block and every waiting unit the library keeps
 * must be held under the rule, with the departures taken from the model's
 * own record of what it watched and the judging document from the library
 * (a block's `retired_by`, a unit's owner): by a pin of that document below
 * its stamp, or by another member's pin below its stamp taken before
 * something last left that member. A block judged by the wrong document is
 * the safety check's to catch.
 * Accounting: with every pin gone, nothing is retired or waiting.
 *
 * The trees carry every node whose free reads its document node: an iframe
 * (the document's iframe count), a form's controls (its form-owner
 * records), an input with a `form` attribute (its explicit inputs) and a
 * shadow root (its slot tables). An arrival in a member's arena is opened,
 * mostly with such nodes, its html element perhaps removed by a verb, and
 * abandoned, which makes a document unit beside the html's.
 *
 * The first member is still being parsed when the walk begins: its parser
 * is fed between the verbs' steps, so the parser adds to elements a verb
 * may have moved into another member, grows texts a pin can see, takes
 * back what its adoption agency names and fosters out of tables, until a
 * step finishes or abandons it. Its arrivals wait until it is done. */
typedef struct {
    const HNode *node;
    os64_html_node_kind_t kind;
    const char *bytes;
    size_t len;
    char *copy;
} PinItem;
typedef struct {
    int doc;
    os64_html_pin_t pin;
    uint64_t epoch;
    PinItem *items;
    size_t count, cap;
} PinSnap;
enum { PM_DOCS = 3, PM_SNAPS = 9, PM_NODES = 4096, PM_HELD = 8 };
static uint32_t pm_rng;
static uint32_t pm_pick(uint32_t n)
{
    pm_rng ^= pm_rng << 13;
    pm_rng ^= pm_rng >> 17;
    pm_rng ^= pm_rng << 5;
    return pm_rng % n;
}
static os64_html_document_t *pm_docs[PM_DOCS];
static bool pm_member[PM_DOCS];
static uint64_t pm_left[PM_DOCS];       /* the epoch after the latest departure the model saw */
static PinSnap pm_snaps[PM_SNAPS];
static os64_html_parser_t *pm_arrival[PM_DOCS];
static os64_html_parser_t *pm_parser;   /* the first member's, until a step ends it */
static os64_html_group_t *pm_group;
static size_t pm_held_tested, pm_departures, pm_arrivals, pm_feeds, pm_made;

static uint64_t pm_epoch(int doc)
{
    return d_epoch((const HDoc *)pm_docs[doc]);
}
static void pm_item(PinSnap *s, const HNode *n, const char *bytes, size_t len)
{
    if (s->count == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 64;
        s->items = realloc(s->items, s->cap * sizeof(*s->items));
    }
    PinItem *it = &s->items[s->count++];
    it->node = n;
    it->kind = n->kind;
    it->bytes = bytes;
    it->len = len;
    it->copy = NULL;
    if (bytes) {
        it->copy = malloc(len + 1);
        memcpy(it->copy, bytes, len);
    }
}
/* Preorder over a document's tree, template contents and shadow trees left
 * out: what a taker's snapshot walks. */
static const HNode *pm_next(const HNode *root, const HNode *n)
{
    if (n->first_child) return n->first_child;
    while (n != root) {
        if (n->next) return n->next;
        n = n->parent;
    }
    return NULL;
}
static void pm_take(int doc)
{
    PinSnap *s = NULL;
    for (size_t i = 0; i < PM_SNAPS && !s; i++)
        if (!pm_snaps[i].pin) s = &pm_snaps[i];
    if (!s) return;
    uint64_t epoch = pm_epoch(doc);
    s->pin = os64_html_pin(pm_docs[doc]);
    if (!s->pin) return;
    s->doc = doc;
    s->epoch = epoch;
    s->count = 0;
    const HNode *root = pm_docs[doc]->document;
    for (const HNode *n = root; n; n = pm_next(root, n)) {
        pm_item(s, n, n->text, n->text ? n->text_len : 0);
        for (const HAttr *a = n->attrs; a; a = a->next)
            pm_item(s, n, a->value, a->value ? strlen(a->value) + 1 : 0);
    }
}
static void pm_drop(PinSnap *s)
{
    os64_html_unpin(pm_docs[s->doc], s->pin);
    for (size_t i = 0; i < s->count; i++) free(s->items[i].copy);
    s->pin = 0;
    s->count = 0;
}
static void pm_read_back(uint32_t seed, unsigned step)
{
    for (size_t i = 0; i < PM_SNAPS; i++) {
        const PinSnap *s = &pm_snaps[i];
        if (!s->pin) continue;
        for (size_t j = 0; j < s->count; j++) {
            const PinItem *it = &s->items[j];
            bool same = it->node->kind == it->kind && (!it->bytes || !memcmp(it->bytes, it->copy, it->len));
            if (!same) {
                check(false, "pins model seed %u step %u: document %d's snapshot read changed bytes", seed, step, s->doc);
                return;
            }
        }
    }
}
/* Whether the model holds what was retired from `from` at `stamp`. */
static bool pm_held(const HDoc *from, uint64_t stamp)
{
    int y = -1;
    for (int i = 0; i < PM_DOCS; i++)
        if ((const HDoc *)pm_docs[i] == from) y = i;
    if (y < 0) return true;     /* retired from a document the model did not make: not judged */
    for (size_t i = 0; i < PM_SNAPS; i++) {
        const PinSnap *s = &pm_snaps[i];
        if (!s->pin || s->epoch >= stamp) continue;
        if (s->doc == y) return true;
        if (pm_member[y] && pm_member[s->doc] && s->epoch < pm_left[s->doc]) return true;
    }
    return false;
}
static size_t pm_unheld;
static void pm_visit(const HDoc *from, uint64_t stamp, void *context)
{
    (void)context;
    pm_held_tested++;
    if (!pm_held(from, stamp)) pm_unheld++;
}
static void pm_precision(uint32_t seed, unsigned step)
{
    pm_unheld = 0;
    for (int i = 0; i < PM_DOCS; i++)
        h_retired_each((const HDoc *)pm_docs[i], pm_visit, NULL);
    size_t blocks = pm_unheld;
    for (int i = 0; i < PM_DOCS; i++) {
        const HDoc *d = (const HDoc *)pm_docs[i];
        if (d->group && d->group->first != d) continue;
        for (const HNode *n = d->waiting_nodes; n; n = h_meta(n)->pending_next) {
            /* A document unit also waits while a waiting unit names it. */
            bool named = false;
            for (const HNode *w = d->waiting_nodes; w && n->kind == OS64_HTML_DOCUMENT; w = h_meta(w)->pending_next)
                if (w != n && h_meta(w)->document == n) named = true;
            if (named) pm_held_tested++;
            else pm_visit(d_node_document_owner(n), h_meta(n)->stamp, NULL);
        }
    }
    check(!pm_unheld, "pins model seed %u step %u: %zu blocks and %zu units kept that no pin holds",
          seed, step, blocks, pm_unheld - blocks);
}
/* What the parser moved out of a member as it was fed or ended: a node a
 * member owned that has had a parent or carries something, and belongs to
 * another member afterwards (the adoption agency, fostering, adding to an
 * element a verb carried away). The parser keeps references the model
 * cannot see, among them elements the verbs removed, which a snapshot taken
 * while they were in the tree may have read; so "has had a parent" is read
 * off the node, and every live node of every member's arena is asked, each
 * held across the parse. A node the parser makes and gives to another
 * member alone is none, a template whose contents are still empty too.
 * Owners are compared before and after the step, so a node born and moved
 * on within one piece, or moved out and back, is not seen: each piece of
 * `feeding` makes at most one cross-member move of a node. */
static int pm_member_of(const os64_html_document_t *doc)
{
    for (int i = 0; i < PM_DOCS; i++)
        if (pm_member[i] && pm_docs[i] == doc) return i;
    return -1;
}
static os64_html_document_t *pm_feed(const char *f, bool end)
{
    size_t cap = 0;
    for (int i = 0; i < PM_DOCS; i++)
        if (pm_member[i])
            for (HNode *n = ((HDoc *)pm_docs[i])->live_nodes; n; n = h_meta(n)->live_next) cap++;
    HNode **was = malloc((cap ? cap : 1) * sizeof(*was));
    int *from = malloc((cap ? cap : 1) * sizeof(*from));
    size_t had = 0;
    for (int i = 0; i < PM_DOCS; i++) {
        if (!pm_member[i]) continue;
        for (HNode *n = ((HDoc *)pm_docs[i])->live_nodes; n && had < cap; n = h_meta(n)->live_next) {
            int owner = pm_member_of(os64_html_node_owner(n));
            if (owner < 0 || n->kind == OS64_HTML_DOCUMENT) continue;
            if (!(h_meta(n)->flags & H_NODE_LINKED) && !n->first_child && !n->shadow_root &&
                (!n->template_contents || !n->template_contents->first_child))
                continue;
            os64_html_hold(pm_docs[owner], n);
            was[had] = n;
            from[had++] = owner;
        }
    }
    os64_html_document_t *done = NULL;
    if (f) os64_html_parser_feed(pm_parser, f, strlen(f));
    else if (end) {
        os64_html_parser_end(pm_parser);
        done = os64_html_parser_finish(pm_parser);
    } else done = os64_html_parser_abandon(pm_parser);
    bool left[PM_DOCS] = {false};
    for (size_t k = 0; k < had; k++)
        if (os64_html_node_owner(was[k]) != pm_docs[from[k]]) left[from[k]] = true;
    for (size_t k = 0; k < had; k++)
        os64_html_release((os64_html_document_t *)os64_html_node_owner(was[k]), was[k]);
    free(was);
    free(from);
    for (int i = 0; i < PM_DOCS; i++)
        if (left[i]) {
            pm_left[i] = pm_epoch(i);
            pm_departures++;
        }
    if (f) pm_feeds++;
    return done;
}
static size_t pm_nodes(int doc, HNode **out, bool movable)
{
    size_t count = 0;
    HNode *root = pm_docs[doc]->document;
    for (HNode *n = root; n && count < PM_NODES; n = (HNode *)pm_next(root, n)) {
        bool frame = n->kind == OS64_HTML_DOCUMENT || n == pm_docs[doc]->html ||
                     n == pm_docs[doc]->head || n == pm_docs[doc]->body;
        if (movable ? !frame : n->kind == OS64_HTML_ELEMENT && n != pm_docs[doc]->html && n != pm_docs[doc]->head)
            out[count++] = n;
    }
    return count;
}
static void pm_walk(uint32_t seed, unsigned steps, size_t *done)
{
    static const char *const words[] = {"a", "be", "sea", "long text that is long", "caf\xc3\xa9"};
    static const char *const markup[] = {"<p>x</p>", "<div id=a><span>y</span>z</div>", "w", "<b title=t>v</b><i>u</i>",
                                         "<iframe></iframe>", "<form><input name=a><button>b</button></form>",
                                         "<input form=f name=c>"};
    static const char *const arriving[] = {"<p>hello", "<p>hello<iframe></iframe>",
                                           "<form><input name=q></form><input form=f>"};
    // What the first member's parser is fed, a piece a step: text for the
    // open element, elements left open, end tags the adoption agency and
    // the open stack act on, a table to foster out of, counted nodes.
    static const char *const feeding[] = {"more text", "<p>a new paragraph", "</b>", "<b><i>bold and",
                                          "</i> after</b>", "<div><b>open", "</div>", "</p>",
                                          "<table><tr><td>cell", "</td></tr></table>",
                                          "<table>fostered<b>text", "</table>", "<iframe></iframe>",
                                          "<form id=g><input name=z>", "</form>", "<input form=f name=w>",
                                          "<button>press", "<template><p>kept</template>",
                                          "<select><option>one", "</select>", "<svg><g><text>s</text></g></svg>"};
    static HNode *nodes[PM_NODES];
    HNode *held[PM_HELD] = {0};
    int held_doc[PM_HELD] = {0};
    pm_rng = seed ? seed : 1;
    pm_group = os64_html_group_create(256u << 20);
    static const char *const start = "<body><div><p>one</p>two</div><section title=s><b>three</b></section>"
                                     "<form id=f><input name=q><button>go</button></form><input form=f name=r>"
                                     "<iframe></iframe>";
    // The first member is a parse under way, left with elements open.
    pm_parser = lb_parser(false);
    os64_html_parser_feed(pm_parser, start, strlen(start));
    os64_html_parser_feed(pm_parser, "<b><div id=blk><p>kept", 22);
    for (int i = 0; i < PM_DOCS; i++) {
        pm_docs[i] = i ? parse(start) : os64_html_parser_document(pm_parser);
        pm_arrival[i] = NULL;
        pm_member[i] = false;
        pm_left[i] = 0;
    }
    check(!os64_html_group_add(pm_group, pm_docs[0], 1) && !os64_html_group_add(pm_group, pm_docs[1], 2),
          "pins model seed %u: two members join", seed);
    pm_member[0] = pm_member[1] = true;
    unsigned join = steps / 2;
    for (unsigned step = 1; step <= steps && !checks_failed; step++) {
        if (step == join) {
            uint64_t g = pm_group->epoch;
            check(!os64_html_group_add(pm_group, pm_docs[2], 3), "pins model seed %u: the third joins", seed);
            pm_member[2] = true;
            for (size_t i = 0; i < PM_SNAPS; i++)
                if (pm_snaps[i].pin && pm_snaps[i].doc == 2) pm_snaps[i].epoch = g + 1;
        }
        int x = (int)pm_pick(PM_DOCS), y = (int)pm_pick(PM_DOCS);
        if (!pm_member[x] && pm_member[y]) y = x;
        if (!pm_member[y] && pm_member[x]) y = x;
        size_t movable = pm_nodes(x, nodes, true);
        HNode *n = movable ? nodes[pm_pick((uint32_t)movable)] : NULL;
        int64_t status = 0;
        switch (pm_pick(15)) {
        case 0: case 1: pm_take(x); break;
        case 2: {
            size_t i = pm_pick(PM_SNAPS);
            if (pm_snaps[i].pin) pm_drop(&pm_snaps[i]);
            break;
        }
        case 3:
            if (n && n->kind == OS64_HTML_TEXT) {
                const char *w = words[pm_pick(H_ARRAY(words))];
                os64_html_set_text(pm_docs[x], n, w, strlen(w));
            }
            break;
        case 4:
            if (n && n->kind == OS64_HTML_ELEMENT) {
                const char *w = words[pm_pick(H_ARRAY(words))];
                os64_html_set_attr(pm_docs[x], n, pm_pick(2) ? "title" : "class", w, strlen(w));
            }
            break;
        case 5: case 6: {
            // A move, within a document or into another member's.
            size_t targets = pm_nodes(y, nodes, false);
            HNode *parent = targets ? nodes[pm_pick((uint32_t)targets)] : NULL;
            if (!n || !parent) break;
            const os64_html_document_t *was = os64_html_node_owner(n);
            os64_html_insert(pm_docs[y], parent, n, NULL);
            if (os64_html_node_owner(n) != was) {
                pm_left[x] = pm_epoch(x);
                pm_departures++;
            }
            break;
        }
        case 7:
            if (n) os64_html_remove(pm_docs[x], n);
            break;
        case 8: {
            // Removed and held: it may leave later, detached.
            size_t slot = pm_pick(PM_HELD);
            if (held[slot]) {
                HNode *h = held[slot];
                int from = held_doc[slot];
                if (pm_pick(2) && pm_member[from] && pm_member[y]) {
                    const os64_html_document_t *was = os64_html_node_owner(h);
                    os64_html_insert(pm_docs[y], pm_docs[y]->body, h, NULL);
                    if (os64_html_node_owner(h) != was) {
                        pm_left[from] = pm_epoch(from);
                        pm_departures++;
                    }
                    os64_html_release(pm_docs[y], h);
                } else os64_html_release((os64_html_document_t *)os64_html_node_owner(h), h);
                held[slot] = NULL;
            } else if (n) {
                os64_html_hold(pm_docs[x], n);
                if (os64_html_remove(pm_docs[x], n)) os64_html_release(pm_docs[x], n);
                else {
                    held[slot] = n;
                    held_doc[slot] = x;
                }
            }
            break;
        }
        case 9: {
            const char *m = markup[pm_pick(H_ARRAY(markup))];
            HNode *f = os64_html_parse_fragment(pm_docs[x], pm_docs[x]->body, m, strlen(m), false, &status);
            if (f) os64_html_insert(pm_docs[x], pm_docs[x]->body, f, NULL);
            break;
        }
        case 10:
            // Leave: every pin of one document goes.
            for (size_t i = 0; i < PM_SNAPS; i++)
                if (pm_snaps[i].pin && pm_snaps[i].doc == x) pm_drop(&pm_snaps[i]);
            break;
        case 11:
            // A shadow root on an element, whose free reads its document node.
            if (n && n->kind == OS64_HTML_ELEMENT && !n->shadow_root) {
                int64_t why = 0;
                os64_html_attach_shadow(pm_docs[x], n, OS64_HTML_SHADOW_OPEN, &why);
            }
            break;
        case 12: {
            // An arrival in a member's arena: opened with counted nodes, its
            // html perhaps removed by a verb, then abandoned.
            os64_html_parser_t *p = pm_arrival[x];
            if (!pm_member[x] || (x == 0 && pm_parser)) break;
            if (!p) {
                os64_html_options_t opt = os64_html_options_default();
                opt.charset = "utf-8";
                p = os64_html_parser_for_arrival(pm_docs[x], &opt, &status);
                if (!p) break;
                char pad[1300];     // past the encoding sniff's window, then character data
                memset(pad, ' ', sizeof pad);
                memcpy(pad, "<!--", 4);
                memcpy(pad + sizeof pad - 5, "-->", 3);
                pad[sizeof pad - 2] = 'y';
                pad[sizeof pad - 1] = 0;
                os64_html_parser_feed(p, pad, strlen(pad));
                const char *a = arriving[pm_pick(H_ARRAY(arriving))];
                os64_html_parser_feed(p, a, strlen(a));
                pm_arrival[x] = p;
                pm_arrivals++;
            } else if (p->html->parent && pm_pick(2))
                os64_html_remove(pm_docs[x], p->html);
            else {
                os64_html_parser_abandon(p);
                pm_arrival[x] = NULL;
            }
            break;
        }
        case 13:
            // The first member's parser: a piece fed, or the parse ended.
            if (!pm_parser) break;
            if (pm_pick(24)) {
                pm_feed(feeding[pm_pick(H_ARRAY(feeding))], false);
            } else {
                os64_html_document_t *was = pm_docs[0];
                if (pm_pick(4))
                    check(pm_feed(NULL, true) == was,
                          "pins model seed %u step %u: the parse finishes its own document", seed, step);
                else
                    check(pm_feed(NULL, false) == was,
                          "pins model seed %u step %u: the abandoned parse leaves its document", seed, step);
                pm_parser = NULL;
            }
            break;
        case 14: {
            // A node made in one member and put in another, as a script
            // builds a frame's document from its parent's: alone it was
            // never anything a pin could read, and is no departure; with a
            // child put under it first, it is one.
            if (x == y || !pm_member[x] || !pm_member[y]) break;
            int64_t why = 0;
            HNode *made = pm_pick(2) ? os64_html_create_element(pm_docs[x], OS64_HTML_NS_HTML, "span", &why)
                                     : os64_html_create_text(pm_docs[x], "made", 4, &why);
            if (!made) break;
            bool carries = made->kind == OS64_HTML_ELEMENT && pm_pick(2);
            if (carries) {
                HNode *inside = os64_html_create_text(pm_docs[x], "inside", 6, &why);
                if (!inside || os64_html_insert(pm_docs[x], made, inside, NULL)) carries = false;
            }
            const os64_html_document_t *was = os64_html_node_owner(made);
            if (os64_html_insert(pm_docs[y], pm_docs[y]->body, made, NULL) == OS64_HTML_OK &&
                os64_html_node_owner(made) != was) {
                pm_made++;
                if (carries) {
                    pm_left[x] = pm_epoch(x);
                    pm_departures++;
                }
            }
            break;
        }
        }
        pm_read_back(seed, step);
        pm_precision(seed, step);
        ++*done;
    }
    for (int i = 0; i < PM_DOCS; i++)
        if (pm_arrival[i]) os64_html_parser_abandon(pm_arrival[i]);
    if (pm_parser) {
        os64_html_parser_end(pm_parser);
        check(os64_html_parser_finish(pm_parser) == pm_docs[0], "pins model seed %u: the parse finishes", seed);
        pm_parser = NULL;
    }
    for (size_t i = 0; i < PM_HELD; i++)
        if (held[i]) os64_html_release((os64_html_document_t *)os64_html_node_owner(held[i]), held[i]);
    for (size_t i = 0; i < PM_SNAPS; i++)
        if (pm_snaps[i].pin) pm_drop(&pm_snaps[i]);
    size_t retired = 0;
    for (int i = 0; i < PM_DOCS; i++) retired += os64_html_retired_bytes(pm_docs[i]);
    check(!retired && !((HDoc *)pm_docs[0])->waiting_nodes,
          "pins model seed %u: with every pin gone, %zu bytes still retired", seed, retired);
    os64_html_group_free(pm_group);
    for (size_t i = 0; i < PM_SNAPS; i++) {
        free(pm_snaps[i].items);
        pm_snaps[i].items = NULL;
        pm_snaps[i].cap = 0;
    }
}
static void t_pins_model(uint32_t first, unsigned seeds, unsigned steps)
{
    size_t done = 0, failed = checks_failed;
    pm_held_tested = pm_departures = pm_arrivals = pm_feeds = pm_made = 0;
    for (unsigned i = 0; i < seeds && checks_failed == failed; i++)
        pm_walk(first + i, steps, &done);
    printf("pins model: seeds %u..%u, %zu steps, %zu departures, %zu arrivals, %zu feeds, %zu made and given, %zu retirements judged\n",
           first, first + seeds - 1, done, pm_departures, pm_arrivals, pm_feeds, pm_made, pm_held_tested);
}

/* The rule's cases, one fresh group each (libhtml core.c, Pins and
 * retirement): what a pin holds, by where its document's nodes went. */
typedef struct {
    os64_html_group_t *g;
    os64_html_document_t *d[3];
} PinCase;
static PinCase pc_open(void)
{
    PinCase c = {os64_html_group_create(64u << 20), {0}};
    for (int i = 0; i < 3; i++) {
        c.d[i] = parse("<body><p>alpha</p><div>beta</div>");
        check(c.d[i] && !os64_html_group_add(c.g, c.d[i], (uint8_t)(i + 1)), "pin case: member %d joins", i);
    }
    return c;
}
static void pc_close(PinCase *c)
{
    os64_html_group_free(c->g);
}
/* A text node in `doc`'s body, its bytes the ledger of `doc`. */
static HNode *pc_text(os64_html_document_t *doc)
{
    return doc->body->first_child->first_child;
}
/* The arena's listener for the arrival case: the arrival's html element,
 * linked under the arrival's own document node. */
static os64_html_document_t *pa_arena;
static HNode *pa_html;
static void pa_listen(void *opaque, const os64_html_change_t *c)
{
    (void)opaque;
    if (!pa_html && c->kind == OS64_HTML_CHANGE_CHILDREN && c->target &&
        c->target->kind == OS64_HTML_DOCUMENT && c->target != pa_arena->document &&
        c->added && c->added->kind == OS64_HTML_ELEMENT)
        pa_html = (HNode *)c->added;
}
/* Whether putting `n` at the end of `to`'s body recorded a departure from
 * the member that owned it: its `left_at` moved. */
static bool pd_departs(os64_html_document_t *to, HNode *n, const char *what)
{
    HDoc *from = d_node_document_owner(n);
    uint64_t was = from->left_at;
    check(!os64_html_insert(to, to->body, n, NULL), "departure: %s is put in another member", what);
    return from->left_at != was;
}
/* A departure is recorded when a node a pin of its member could have read
 * leaves it (dom.c, may_be_borrowed): never for a lone node that never had
 * a parent, hangs off no host, is no landmark and carries nothing. */
static void t_departure_cases(void)
{
    int64_t why = 0;
    // A leaf made in A and put in B: no departure, and A's pin then holds
    // none of what B retires.
    PinCase c = pc_open();
    os64_html_document_t *a = c.d[0], *b = c.d[1], *x = c.d[2];
    os64_html_pin_t pin = os64_html_pin(a);
    HNode *made = os64_html_create_element(a, OS64_HTML_NS_HTML, "span", &why);
    check(made && !pd_departs(b, made, "a leaf element made in A"), "departure: a made leaf is none");
    made = os64_html_create_text(a, "made", 4, &why);
    check(made && !pd_departs(b, made, "a text made in A"), "departure: a made text is none");
    // A template's contents are born with it, empty: nothing a pin names.
    made = os64_html_create_element(a, OS64_HTML_NS_HTML, "template", &why);
    check(made && made->template_contents && !made->template_contents->first_child &&
          !pd_departs(b, made, "a template made in A, its contents empty"),
          "departure: a made template with empty contents is none");
    HNode *text = pc_text(b);
    check(!os64_html_set_text(b, text, "gamma", 5) && !os64_html_retired_bytes(b),
          "departure: after a made leaf, A's pin holds nothing B replaces");
    os64_html_unpin(a, pin);
    pc_close(&c);

    // A subtree made in A, never in its tree: a departure, which holds more
    // than it needs (DEBTS § the script-built subtree).
    c = pc_open();
    a = c.d[0], b = c.d[1];
    made = os64_html_create_element(a, OS64_HTML_NS_HTML, "div", &why);
    HNode *inside = os64_html_create_text(a, "inside", 6, &why);
    check(made && inside && !os64_html_insert(a, made, inside, NULL) && pd_departs(b, made, "a made subtree"),
          "departure: a made subtree is one");
    pc_close(&c);

    // A root never linked, carrying a node that was in A's tree: a
    // departure, and A's pin holds what B then replaces of it.
    c = pc_open();
    a = c.d[0], b = c.d[1];
    pin = os64_html_pin(a);
    made = os64_html_create_element(a, OS64_HTML_NS_HTML, "div", &why);
    HNode *p = a->body->first_child;
    text = pc_text(a);
    const char *bytes = text->text;
    check(made && !os64_html_insert(a, made, p, NULL) && !(h_meta(made)->flags & H_NODE_LINKED) &&
          pd_departs(b, made, "an unlinked root carrying what was in A's tree"),
          "departure: an unlinked root carrying a once-linked child is one");
    check(!os64_html_set_text(b, text, "gamma", 5) && !memcmp(bytes, "alpha", 5),
          "departure: A's pin holds B's replacement of what the root carried");
    os64_html_unpin(a, pin);
    pc_close(&c);

    // A host made in A whose shadow root carries a node of A's tree, and a
    // template whose contents do: each a departure, with A's pin holding
    // what B then replaces of it.
    for (int contents = 0; contents < 2; contents++) {
        c = pc_open();
        a = c.d[0], b = c.d[1];
        pin = os64_html_pin(a);
        made = os64_html_create_element(a, OS64_HTML_NS_HTML, contents ? "template" : "div", &why);
        HNode *holder = !made ? NULL : contents ? made->template_contents
                                               : (HNode *)os64_html_attach_shadow(a, made, OS64_HTML_SHADOW_OPEN, &why);
        p = a->body->first_child;
        text = pc_text(a);
        bytes = text->text;
        check(holder && !os64_html_insert(a, holder, p, NULL) &&
              pd_departs(b, made, contents ? "a template carrying A's node" : "a host carrying A's node"),
              "departure: a %s carrying a node of A's tree is one", contents ? "template" : "shadow host");
        check(!os64_html_set_text(b, text, "gamma", 5) && !memcmp(bytes, "alpha", 5),
              "departure: A's pin holds B's replacement of what the %s carried", contents ? "template" : "host");
        os64_html_unpin(a, pin);
        pc_close(&c);
    }
    // The shadow root itself is no node to adopt.
    c = pc_open();
    a = c.d[0], b = c.d[1];
    HNode *host = os64_html_create_element(a, OS64_HTML_NS_HTML, "div", &why);
    HNode *root = host ? (HNode *)os64_html_attach_shadow(a, host, OS64_HTML_SHADOW_OPEN, &why) : NULL;
    check(root && os64_html_adopt(b, b->document, root) == OS64_HTML_HIERARCHY,
          "departure: a shadow root is refused adoption");
    pc_close(&c);

    // A leaf linked once in C, adopted into A detached, put in B: a
    // departure from A, though A's tree never held it (the over-hold LINKED
    // buys: a node's past in another member is not told apart).
    c = pc_open();
    a = c.d[0], b = c.d[1], x = c.d[2];
    p = pc_text(x);
    os64_html_hold(x, p);
    check(!os64_html_remove(x, p) && !os64_html_adopt(a, a->document, p) && !p->first_child &&
              pd_departs(b, p, "a leaf linked in C"),
          "departure: a leaf once linked elsewhere, passed through A, is one");
    os64_html_release(b, p);
    pc_close(&c);

    // A template's contents, which hang off their template: a departure.
    c = pc_open();
    a = c.d[0], b = c.d[1];
    made = os64_html_create_element(a, OS64_HTML_NS_HTML, "template", &why);
    check(made && made->template_contents && !os64_html_insert(a, a->body, made, NULL),
          "departure: a template joins A's tree");
    HDoc *from = d_node_document_owner(made->template_contents);
    uint64_t was = from->left_at;
    check(!os64_html_adopt(b, b->document, made->template_contents) && from->left_at != was,
          "departure: a template's contents adopted into B are one");
    pc_close(&c);

    // A node a landmark names while unlinked (a document with no element
    // names its parser's html element): a departure, whatever else it is.
    c = pc_open();
    a = c.d[0], b = c.d[1];
    made = os64_html_create_element(a, OS64_HTML_NS_HTML, "html", &why);
    HDoc *ad = (HDoc *)a;
    os64_html_node_t *landmark = ad->pub.html;
    ad->pub.html = made;
    bool departed = made && pd_departs(b, made, "an unlinked landmark");
    ad->pub.html = landmark;
    check(departed, "departure: an unlinked landmark is one");
    pc_close(&c);
}
static void t_pins_cases(void)
{
    // A node of B's tree moves into A after B's pin; A replaces its text,
    // then removes it: both wait for B's pin.
    PinCase c = pc_open();
    os64_html_document_t *a = c.d[0], *b = c.d[1], *x = c.d[2];
    os64_html_pin_t pin = os64_html_pin(b);
    HNode *p = b->body->first_child, *text = pc_text(b);
    const char *bytes = text->text;
    check(!os64_html_insert(a, a->body, p, NULL) && !os64_html_set_text(a, text, "gamma", 5) &&
          !memcmp(bytes, "alpha", 5) && os64_html_retired_bytes(b) > 0,
          "a pin of B holds A's replacement of what left B after it");
    const HDoc *first = ((HDoc *)a)->group->first;
    check(!os64_html_remove(a, p) && first->waiting_nodes == p && p->first_child == text,
          "and A's removal of it waits for that pin");
    os64_html_unpin(b, pin);
    check(!os64_html_retired_bytes(b) && !first->waiting_nodes, "its release reclaims both");
    pc_close(&c);

    // B -> C -> A after B's pin: B's pin holds A's replacement.
    c = pc_open();
    a = c.d[0], b = c.d[1], x = c.d[2];
    pin = os64_html_pin(b);
    p = b->body->first_child, text = pc_text(b), bytes = text->text;
    check(!os64_html_insert(x, x->body, p, NULL) && !os64_html_insert(a, a->body, p, NULL) &&
          !os64_html_set_text(a, text, "gamma", 5) && !memcmp(bytes, "alpha", 5) && os64_html_retired_bytes(b) > 0,
          "a pin of B holds what went on from C to A");
    os64_html_unpin(b, pin);
    check(!os64_html_retired_bytes(b), "and lets it go at its release");
    pc_close(&c);

    // B -> A before B's pin: B's pin holds nothing A retires of it.
    c = pc_open();
    a = c.d[0], b = c.d[1];
    p = b->body->first_child, text = pc_text(b);
    check(!os64_html_insert(a, a->body, p, NULL), "a node of B moves into A before B's pin");
    pin = os64_html_pin(b);
    check(!os64_html_set_text(a, text, "gamma", 5) && !os64_html_retired_bytes(b),
          "a pin of B taken after the node left B holds none of its bytes");
    os64_html_unpin(b, pin);
    pc_close(&c);

    // A joiner's retirements before its join: its own pins hold them; an
    // older member's pin does not.
    c = pc_open();
    a = c.d[0];
    os64_html_document_t *joiner = parse("<body><p>alpha</p>");
    os64_html_pin_t older = os64_html_pin(a), own = os64_html_pin(joiner);
    text = pc_text(joiner), bytes = text->text;
    check(!os64_html_set_text(joiner, text, "gamma", 5) && os64_html_retired_bytes(joiner) > 0 &&
          !os64_html_group_add(c.g, joiner, 4) && !memcmp(bytes, "alpha", 5),
          "a joiner's pin holds what it retired before the join");
    os64_html_unpin(joiner, own);
    check(!os64_html_retired_bytes(joiner), "an older member's pin holds none of it");
    os64_html_unpin(a, older);
    pc_close(&c);

    // Strictness (a): pin A, change nothing, move an attached node of A
    // into B, replace its text through B.
    c = pc_open();
    a = c.d[0], b = c.d[1];
    pin = os64_html_pin(a);
    p = a->body->first_child, text = pc_text(a), bytes = text->text;
    check(!os64_html_insert(b, b->body, p, NULL) && !os64_html_set_text(b, text, "gamma", 5) &&
          !memcmp(bytes, "alpha", 5) && os64_html_retired_bytes(a) > 0,
          "(a) a pin taken just before a departure holds what left");
    // (d) A pin of A taken after the departure holds B's next replacement
    // of it not at all.
    os64_html_pin_t later = os64_html_pin(a);
    os64_html_unpin(a, pin);
    check(!os64_html_retired_bytes(a), "(d) the first pin's release reclaims");
    check(!os64_html_retired_bytes(b), "(d) nothing is retired on B before its next replacement");
    check(!os64_html_set_text(b, text, "delta", 5) && !os64_html_retired_bytes(a) && !os64_html_retired_bytes(b),
          "(d) a pin taken after the departure holds nothing that left");
    os64_html_unpin(a, later);
    pc_close(&c);

    // (b) and (c): a node detached from A, before A's pin or after it,
    // then moved into B; B replaces its text.
    for (int after = 0; after < 2; after++) {
        c = pc_open();
        a = c.d[0], b = c.d[1];
        p = a->body->first_child, text = pc_text(a), bytes = text->text;
        if (after) pin = os64_html_pin(a);
        os64_html_hold(a, p);
        check(!os64_html_remove(a, p), "(%c) a node of A is detached and held", after ? 'c' : 'b');
        if (!after) pin = os64_html_pin(a);
        check(!os64_html_insert(b, b->body, p, NULL) && !os64_html_set_text(b, text, "gamma", 5) &&
              !memcmp(bytes, "alpha", 5) && os64_html_retired_bytes(a) > 0,
              "(%c) A's pin holds what a detached node's departure took", after ? 'c' : 'b');
        os64_html_release(b, p);
        os64_html_unpin(a, pin);
        check(!os64_html_retired_bytes(a), "(%c) and its release reclaims it", after ? 'c' : 'b');
        pc_close(&c);
    }

    // The parser takes back an element a verb moved away: its adoption
    // agency links the open div under A's body again through A's insert,
    // which adopts it from B, a departure from B, so B's pin holds what A
    // then retires of it.
    os64_html_group_t *g = os64_html_group_create(64u << 20);
    b = parse("<body><p>beta</p>");
    os64_html_parser_t *parser = lb_parser(false);
    a = os64_html_parser_document(parser);
    const char *open = "<body><b><div id=blk><p>kept";
    os64_html_parser_feed(parser, open, strlen(open));
    HNode *blk = id_in(a, "blk");
    check(b && blk && !os64_html_group_add(g, b, 1) && !os64_html_group_add(g, a, 2),
          "taken back: a parsing document and another member share a group");
    check(!os64_html_insert(b, b->body, blk, NULL), "taken back: B takes the parser's open div");
    text = blk->first_child->first_child;
    check(!os64_html_set_text(b, text, "beta", 4), "taken back: B replaces its text");
    pin = os64_html_pin(b);
    bytes = text->text;
    os64_html_parser_feed(parser, "</b>", 4);
    check(d_node_document_owner(blk) == (HDoc *)a, "taken back: the adoption agency links it in A again");
    check(!os64_html_set_text(a, text, "gamma", 5) && !memcmp(bytes, "beta", 4) &&
          os64_html_retired_bytes(b) > 0, "taken back: B's pin holds A's replacement of it");
    os64_html_parser_end(parser);
    check(os64_html_parser_finish(parser) == a && !memcmp(bytes, "beta", 4) && blk->kind == OS64_HTML_ELEMENT,
          "taken back: the parse finishes with B's snapshot still reading");
    os64_html_unpin(b, pin);
    check(!os64_html_retired_bytes(a) && !os64_html_retired_bytes(b), "taken back: B's release reclaims it");
    os64_html_group_free(g);

    // The parser grows a text whose paragraph a verb moved into B; B's pin
    // holds the block the growth replaces, since B's tree holds the node.
    g = os64_html_group_create(64u << 20);
    b = parse("<body><p>beta</p>");
    parser = lb_parser(false);
    a = os64_html_parser_document(parser);
    os64_html_parser_feed(parser, "<body><p id=g>grow", 18);
    HNode *grown = id_in(a, "g");
    check(b && grown && !os64_html_group_add(g, b, 1) && !os64_html_group_add(g, a, 2) &&
          !os64_html_insert(b, b->body, grown, NULL), "grown: B takes the paragraph the parser is filling");
    text = grown->first_child;
    pin = os64_html_pin(b);
    bytes = text->text;
    size_t had = text->text_len;
    char more[4096];
    memset(more, 'x', sizeof more);
    os64_html_parser_feed(parser, more, sizeof more);
    check(text->text_len > had && !memcmp(bytes, "grow", 4), "grown: B's snapshot still reads what it borrowed");
    os64_html_unpin(b, pin);
    os64_html_parser_end(parser);
    check(os64_html_parser_finish(parser) == a && !os64_html_retired_bytes(a) && !os64_html_retired_bytes(b),
          "grown: B's release reclaims it");
    os64_html_group_free(g);

    // An abandoned arrival's html element, removed by a verb while the
    // parser referred to it, waits under a pin at the epoch it was taken,
    // while its document node, detached fresh by the abandon, would not:
    // the document node it is judged through waits with it. At the release
    // the html goes before its document node: an iframe or a form's input
    // under it is counted on its document, found through that node. The
    // arena's listener hears the arrival's links, which is how its html is
    // found.
    static const char *const arrivals[] = { "<p>hello", "<p>hello<iframe>", "<form><input>" };
    for (size_t i = 0; i < sizeof arrivals / sizeof arrivals[0]; i++) {
        pa_arena = parse("<body>x");
        pa_html = NULL;
        os64_html_options_t opt = os64_html_options_default();
        opt.charset = "utf-8";
        int64_t status = 0;
        parser = os64_html_parser_for_arrival(pa_arena, &opt, &status);
        check(parser && !status, "arrival: it opens");
        os64_html_observe(pa_arena, pa_listen, NULL);
        char pad[1300];     // past the encoding sniff's window, then character data
        memset(pad, ' ', sizeof pad);
        memcpy(pad, "<!--", 4);
        memcpy(pad + sizeof pad - 5, "-->", 3);
        pad[sizeof pad - 2] = 'y';
        pad[sizeof pad - 1] = 0;
        os64_html_parser_feed(parser, pad, strlen(pad));
        os64_html_parser_feed(parser, arrivals[i], strlen(arrivals[i]));
        os64_html_observe(pa_arena, NULL, NULL);
        check(pa_html && !os64_html_remove(pa_arena, pa_html), "arrival: a verb removes the html it linked");
        pin = os64_html_pin(pa_arena);
        os64_html_parser_abandon(parser);
        os64_html_unpin(pa_arena, pin);
        check(!((HDoc *)pa_arena)->waiting_nodes && !os64_html_retired_bytes(pa_arena),
              "arrival: the html element and its document go at the pin's release");
        os64_html_document_free(pa_arena);
        pa_arena = NULL;
    }
    t_departure_cases();
}
