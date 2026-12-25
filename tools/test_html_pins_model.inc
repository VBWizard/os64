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
 * abandoned, which makes a document unit beside the html's. */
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
static os64_html_group_t *pm_group;
static size_t pm_held_tested, pm_departures, pm_arrivals;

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
    static HNode *nodes[PM_NODES];
    HNode *held[PM_HELD] = {0};
    int held_doc[PM_HELD] = {0};
    pm_rng = seed ? seed : 1;
    pm_group = os64_html_group_create(256u << 20);
    for (int i = 0; i < PM_DOCS; i++) {
        pm_docs[i] = parse("<body><div><p>one</p>two</div><section title=s><b>three</b></section>"
                           "<form id=f><input name=q><button>go</button></form><input form=f name=r><iframe></iframe>");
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
        switch (pm_pick(13)) {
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
            if (!pm_member[x]) break;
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
        }
        pm_read_back(seed, step);
        pm_precision(seed, step);
        ++*done;
    }
    for (int i = 0; i < PM_DOCS; i++)
        if (pm_arrival[i]) os64_html_parser_abandon(pm_arrival[i]);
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
    pm_held_tested = pm_departures = pm_arrivals = 0;
    for (unsigned i = 0; i < seeds && checks_failed == failed; i++)
        pm_walk(first + i, steps, &done);
    printf("pins model: seeds %u..%u, %zu steps, %zu departures, %zu arrivals, %zu retirements judged\n",
           first, first + seeds - 1, done, pm_departures, pm_arrivals, pm_held_tested);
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
}
