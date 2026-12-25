/* The parser's links across members of a lifetime group (tree.c, attach):
 * a script moves an element the parser still holds open into another
 * member's document, and the markup then reaches it again. Each case is a
 * row of the capture both other browsers agree on: the adoption agency
 * takes the element back into the parsing document, adopted, out of the
 * other document's tree, and everything that document kept about it goes
 * with it. */
typedef struct {
    os64_html_group_t *g;
    os64_html_parser_t *parser;
    os64_html_document_t *a, *b;    /* the parsing document, and the other member */
} TakeBack;
static size_t tb_adds, tb_adopted, tb_foreign;
static const HNode *tb_adopted_from, *tb_added, *tb_doc;
static void tb_listen(void *opaque, const os64_html_change_t *c)
{
    (void)opaque;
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
    tb_adds = tb_adopted = tb_foreign = 0;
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
}
