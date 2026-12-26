/* The parser's links across members of a lifetime group (tree.c, attach):
 * a script moves an element the parser still holds open into another
 * member's document, and the markup then reaches it again. The first
 * cases are rows of the capture both other browsers agree on: the adoption
 * agency takes the element back into the parsing document, adopted, out of
 * the other document's tree, and everything that document kept about it
 * goes with it. The later ones are Chrome 159's rows for the markup the
 * parser builds on under the element where it now is: the other member's,
 * made there and told there. */
typedef struct {
    os64_html_group_t *g;
    os64_html_parser_t *parser;
    os64_html_document_t *a, *b;    /* the parsing document, and the other member */
} TakeBack;
static size_t tb_adds, tb_adopted, tb_foreign, tb_texts;
static const HNode *tb_adopted_from, *tb_added, *tb_doc;
static void tb_listen(void *opaque, const os64_html_change_t *c)
{
    (void)opaque;
    if (c->kind == OS64_HTML_CHANGE_TEXT && os64_html_node_document(c->target) == tb_doc)
        tb_texts++;
    if (c->kind != OS64_HTML_CHANGE_CHILDREN) return;
    if (c->nadded) {
        tb_adds++;
        tb_added = c->added;
    }
    if (os64_html_node_document(c->target) != tb_doc)
        tb_foreign++;
    if (c->adopted_from) {
        tb_adopted++;
        tb_adopted_from = c->adopted_from;
    }
}
/* Counts what the listener of `doc` hears from here on. */
static void tb_heard_nothing(const os64_html_document_t *doc)
{
    tb_doc = doc->document;
    tb_adds = tb_adopted = tb_foreign = tb_texts = 0;
    tb_adopted_from = tb_added = NULL;
}
static bool tb_open(TakeBack *t, const char *b_markup, const char *a_markup)
{
    t->g = os64_html_group_create(64u << 20);
    t->b = parse(b_markup);
    t->parser = lb_parser(false);
    t->a = t->parser ? os64_html_parser_document(t->parser) : NULL;
    if (!t->g || !t->b || !t->a || os64_html_group_add(t->g, t->b, 1) || os64_html_group_add(t->g, t->a, 2))
        return false;
    os64_html_parser_feed(t->parser, a_markup, strlen(a_markup));
    return true;
}
static void tb_feed(TakeBack *t, const char *markup)
{
    os64_html_parser_feed(t->parser, markup, strlen(markup));
}
static void tb_close(TakeBack *t)
{
    os64_html_observe(t->a, NULL, NULL);
    os64_html_observe(t->b, NULL, NULL);
    os64_html_parser_end(t->parser);
    os64_html_parser_finish(t->parser);
    os64_html_group_free(t->g);
}
/* Whether `reader`'s records since it was made include `node` taken out of
 * `parent`. */
static bool tb_read_removal(os64_html_reader_t *reader, const HNode *parent, const HNode *node)
{
    const os64_html_change_entry_t *e = NULL;
    if (os64_html_changes(reader, &e) <= 0) return false;
    for (; e; e = e->next)
        if (e->kind == OS64_HTML_CHANGE_CHILDREN && e->target == parent)
            for (size_t i = 0; i < e->nremoved; i++)
                if (e->removed[i] == node) return true;
    return false;
}

static void t_take_back(void)
{
    TakeBack t;

    /* The capture's first page: the open div holds an iframe, a form and a
     * control tied to it; B's range selects it in B's body. `</b>` makes
     * the adoption agency link it under A's body again. */
    check(tb_open(&t, "<body><p>beta</p>",
                  "<body><b><div id=blk><iframe></iframe><form id=f><input id=i form=f><input id=r><p>kept"),
          "take back: a parsing document and another member share a group");
    HNode *blk = id_in(t.a, "blk"), *form = id_in(t.a, "f"), *input = id_in(t.a, "i"), *tied = id_in(t.a, "r");
    check(blk && form && input && tied && tied->form_owner == form && ((HDoc *)t.a)->records == 1,
          "take back: the open div, its form, a control naming it and one the parser tied to it");
    check(!os64_html_insert(t.b, t.b->body, blk, NULL), "take back: B takes the parser's open div");
    check(os64_html_iframe_count(t.b) == 1 && os64_html_iframe_count(t.a) == 0 &&
          os64_html_form_input_count(t.b) == 1 && os64_html_form_input_count(t.a) == 0 &&
          tied->form_owner == form && ((HDoc *)t.b)->records == 1 && ((HDoc *)t.a)->records == 0,
          "take back: B counts what it took");
    os64_html_range_t *range = os64_html_range_new(t.b);
    check(range && !os64_html_range_set(range, 0, t.b->body, 1) && !os64_html_range_set(range, 1, t.b->body, 2),
          "take back: B's range selects the div");
    uint64_t bv = os64_html_version(t.b);
    os64_html_reader_t *reader = os64_html_reader_new(t.b, bv);
    os64_html_observe(t.a, tb_listen, NULL);
    tb_heard_nothing(t.a);
    tb_feed(&t, "</b>");
    check(blk->parent == t.a->body && os64_html_node_owner(blk) == t.a && os64_html_node_document(blk) == t.a->document,
          "take back: the agency links the div under A's body, A's");
    check(os64_html_version(t.b) > bv && reader && tb_read_removal(reader, t.b->body, blk),
          "take back: B's version moves and its reader sees the div leave its body");
    check(tb_adopted == 1 && tb_adopted_from == t.b->document && !tb_foreign,
          "take back: A hears the div arrive adopted from B, and no change to B's tree");
    check(os64_html_iframe_count(t.a) == 1 && os64_html_iframe_count(t.b) == 0,
          "take back: the iframe's count follows it");
    check(os64_html_form_input_count(t.a) == 1 && os64_html_form_input_count(t.b) == 0,
          "take back: the control naming its form is counted by A");
    check(tied->form_owner == form && ((HDoc *)t.a)->records == 1 && ((HDoc *)t.b)->records == 0,
          "take back: the tied control keeps its form, and its record follows it");
    const HNode *at;
    uint32_t start, end;
    os64_html_range_get(range, 0, &at, &start);
    check(at == t.b->body && start == 1, "take back: B's range starts where the div was");
    os64_html_range_get(range, 1, &at, &end);
    check(at == t.b->body && end == 1, "take back: B's range ends there too, collapsed");
    os64_html_range_free(range);
    os64_html_reader_free(reader);
    check(!os64_html_remove(t.a, blk) && os64_html_iframe_count(t.a) == 1 && os64_html_form_input_count(t.a) == 1,
          "take back: A takes the div out, the parser's hold keeps it counted, and the program goes on");
    tb_close(&t);

    /* The capture's second page: the open div is slotted into B's shadow
     * host, and `</i>` takes it back; the slot is left with nothing. */
    check(tb_open(&t, "<body><div id=host></div>", "<body><i><div id=blk2><span>two"),
          "take back slot: a parsing document and a member with a shadow host");
    HNode *host = id_in(t.b, "host"), *blk2 = id_in(t.a, "blk2");
    HNode *shadow = host ? os64_html_attach_shadow(t.b, host, OS64_HTML_SHADOW_OPEN, NULL) : NULL;
    HNode *slot = os64_html_create_element(t.b, OS64_HTML_NS_HTML, "slot", NULL);
    check(shadow && slot && blk2 && !os64_html_insert(t.b, shadow, slot, NULL) &&
          !os64_html_insert(t.b, host, blk2, NULL) && os64_html_slot_assigned_count(t.b, slot) == 1,
          "take back slot: the div is assigned to B's slot");
    tb_feed(&t, "</i>");
    check(blk2->parent == t.a->body && os64_html_slot_assigned_count(t.b, slot) == 0 && !host->first_child,
          "take back slot: the agency takes it back and B's slot has nothing assigned");
    tb_close(&t);

    /* What the parser makes under an element B took is made B's: a new
     * iframe is counted by B and not by A, B's version moves, and B hears it
     * arrive as one of its own. A character the parser adds to a text of
     * B's is B's change too. */
    check(tb_open(&t, "<body>", "<body><div id=blk3>gr"), "take back born: a parsing document and another member");
    HNode *blk3 = id_in(t.a, "blk3"), *text = blk3 ? blk3->first_child : NULL;
    check(text && !os64_html_insert(t.b, t.b->body, blk3, NULL), "take back born: B takes the open div");
    os64_html_observe(t.b, tb_listen, NULL);
    tb_heard_nothing(t.b);
    bv = os64_html_version(t.b);
    tb_feed(&t, "ow");
    check(text->text_len == 4 && !memcmp(text->text, "grow", 4) && os64_html_version(t.b) > bv && tb_texts == 2,
          "take back born: the parser grows B's text as B's change, told to B's listener");
    char many[257];
    memset(many, 'n', 256);
    many[256] = 0;
    size_t b_bytes = t.b->arena_bytes;
    tb_feed(&t, many);
    check(text->text_len == 260 && tb_texts == 258 && t.b->arena_bytes > b_bytes,
          "take back born: the text grows in B's arena, a character at a time");
    bv = os64_html_version(t.b);
    tb_feed(&t, "<iframe></iframe>");
    HNode *frame = blk3->last_child;
    check(frame && frame->tag == OS64_HTML_TAG_IFRAME && os64_html_node_owner(frame) == t.b &&
          os64_html_iframe_count(t.b) == 1 && os64_html_iframe_count(t.a) == 0 && os64_html_version(t.b) > bv,
          "take back born: a new iframe under B's div is B's and counted by B");
    check(tb_adds == 1 && tb_added == frame && !tb_adopted && !tb_foreign,
          "take back born: B hears it arrive, not adopted");
    check(!os64_html_remove(t.b, blk3) && os64_html_iframe_count(t.b) == 1 && os64_html_iframe_count(t.a) == 0,
          "take back born: B takes the div out, and the parser's hold keeps it counted by B");
    tb_close(&t);

    /* The agency's whole repair inside B: the common ancestor went there,
     * so the clones are made B's before anything is put under them, and
     * nothing is adopted on the way (HTML § 13.2.6.1, a clone's intended
     * parent is the common ancestor). */
    check(tb_open(&t, "<body>", "<body><div id=outer><b><i><div id=fb>x"), "take back agency: a group");
    HNode *outer = id_in(t.a, "outer"), *fb = id_in(t.a, "fb");
    check(outer && fb && !os64_html_insert(t.b, t.b->body, outer, NULL), "take back agency: B takes the common ancestor");
    os64_html_observe(t.a, tb_listen, NULL);
    os64_html_observe(t.b, tb_listen, NULL);
    tb_heard_nothing(t.b);
    tb_feed(&t, "</b>");
    bool all_b = true;
    for (const HNode *n = outer; n; n = os64_html_shadow_including_next(outer, n))
        all_b = all_b && os64_html_node_owner(n) == t.b && os64_html_node_document(n) == t.b->document;
    check(fb->parent && fb->parent->parent == outer && fb->first_child && fb->first_child->first_child &&
          fb->first_child->first_child->kind == OS64_HTML_TEXT, "take back agency: the block under a clone, its text under another");
    check(all_b && !tb_adopted && !tb_foreign, "take back agency: everything B's, nothing adopted, and A hears nothing");
    tb_close(&t);

    /* A node the parser linked once and a verb then took out has no parent
     * and is still in the parsing document, but it is no longer born: the
     * agency's link of it under B's common ancestor adopts it, and B hears
     * where it came from. (A node never linked is born there, adopted from
     * nowhere: the born cases above.) */
    check(tb_open(&t, "<body>", "<body><div id=outer2><b><p id=fb2><iframe></iframe>"), "take back linked: a group");
    HNode *outer2 = id_in(t.a, "outer2"), *fb2 = id_in(t.a, "fb2");
    check(outer2 && fb2 && !os64_html_remove(t.a, fb2) && !os64_html_insert(t.b, t.b->body, outer2, NULL) &&
          !fb2->parent && os64_html_node_document(fb2) == t.a->document && os64_html_iframe_count(t.a) == 1,
          "take back linked: A's removal leaves the block A's with no parent, and B takes the common ancestor");
    os64_html_observe(t.b, tb_listen, NULL);
    tb_heard_nothing(t.b);
    tb_feed(&t, "</b>");
    check(fb2->parent == outer2 && os64_html_node_owner(fb2) == t.b && tb_adopted == 1 &&
          tb_adopted_from == t.a->document && os64_html_iframe_count(t.b) == 1 && os64_html_iframe_count(t.a) == 0,
          "take back linked: the agency links it under B's ancestor adopted from A, its iframe counted by B");
    tb_close(&t);

    /* A link into B that B's verbs refuse is tested before the parser's new
     * control is given to B: the parse is refused, and the control's form
     * record, counted by A when the parser tied it, is A's to take back. */
    check(tb_open(&t, "<body>", "<body><form id=f2><div id=deep>"), "take back refused: a group");
    HNode *f2 = id_in(t.a, "f2"), *deep = id_in(t.a, "deep");
    check(f2 && deep && !os64_html_insert(t.b, t.b->body, f2, NULL), "take back refused: B takes the open form");
    size_t b_depth = ((HDoc *)t.b)->max_depth;
    ((HDoc *)t.b)->max_depth = 1;   /* B's verbs then link nothing at depth 5 */
    tb_feed(&t, "<input id=late>");
    check(t.a->refusal == OS64_HTML_TOO_DEEP && !deep->first_child && ((HDoc *)t.a)->records == 0 &&
          ((HDoc *)t.b)->records == 0, "take back refused: the parse is refused and no record is left counted");
    ((HDoc *)t.b)->max_depth = b_depth;
    tb_close(&t);

    /* HTML's in-body `frameset` takes the body out of its parent, which a
     * script had made B's html element: B's removal takes it out, B's
     * version moves, and the body stays B's (Chrome 159, the kit's
     * takeback/tb7). */
    check(tb_open(&t, "<body>", "<div id=x>"), "take back frameset: a group, and an implied body still open");
    HNode *a_body = t.a->body, *b_html = t.b->body ? t.b->body->parent : NULL;
    check(a_body && b_html && !os64_html_insert(t.b, b_html, a_body, NULL), "take back frameset: B's html takes A's body");
    bv = os64_html_version(t.b);
    tb_feed(&t, "<frameset><frame></frameset>");
    HNode *a_html = t.a->document->first_child;
    while (a_html && a_html->kind != OS64_HTML_ELEMENT) a_html = a_html->next;
    HNode *fs = a_html ? a_html->last_child : NULL;
    check(!a_body->parent && os64_html_node_owner(a_body) == t.b && b_html->last_child == t.b->body &&
          os64_html_version(t.b) > bv && fs && fs->tag == OS64_HTML_TAG_FRAMESET,
          "take back frameset: the body leaves B's html, stays B's, and A's html takes the frameset");
    tb_close(&t);
}
