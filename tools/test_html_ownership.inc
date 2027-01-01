/* Native lifetime groups: a sibling's snapshot delays reclamation once
 * something has left its document for the other since it was taken, and
 * the refusal that can follow is recoverable when it lets go. */
static void t_ownership_groups(void)
{
    os64_html_document_t *a = parse("<body><div>A</div>"), *b = parse("<body>"), *foreign = parse("<body>");
    check(a && b && foreign, "ownership fixtures parse");
    if (!a || !b || !foreign) return;
    os64_html_group_t *g = os64_html_group_create(2u * 1024u * 1024u);
    check(g != NULL, "lifetime group created");
    if (!g) return;
    os64_html_pin_t old = os64_html_pin(a);
    check(!os64_html_group_add(g, a, 3), "first arena retains existing snapshot");
    size_t charged = os64_html_group_bytes(g);
    check(os64_html_group_add(g, a, 4) == OS64_HTML_BAD_ARGUMENT &&
          os64_html_group_bytes(g) == charged, "duplicate admission changes no accounting");
    os64_html_hold(b, b->body);
    check(!os64_html_group_add(g, b, 7), "a later arena joins with a hold standing");
    check(os64_html_group_bytes(g) == charged + b->arena_bytes, "arena charged once on admission");
    os64_html_release(b, b->body);
    check(os64_html_node_creation_realm(a->body) == 3 && os64_html_node_creation_realm(b->body) == 7 &&
          os64_html_node_document(b->body) == b->document, "native node metadata distinct");
    os64_html_group_t *small = os64_html_group_create(sizeof(*g));
    check(small && os64_html_group_add(small, foreign, 1) == OS64_HTML_ARENA_EXHAUSTED,
          "aggregate admission refusal precedes transfer");
    os64_html_group_free(small);
    os64_html_document_free(foreign);

    size_t saved_limit = g->limit, admission_bytes = g->bytes;
    g->limit = admission_bytes + sizeof(HDoc);
    int64_t limited_status = 0;
    HNode *limited = os64_html_parse_fragment(b,b->body,"<p>cap</p>",10,false,&limited_status);
    check(!limited && limited_status == OS64_HTML_ARENA_EXHAUSTED && g->bytes == admission_bytes &&
          b->refusal == OS64_HTML_OK, "aggregate staging cap restores ledgers without sticky refusal");
    g->limit = saved_limit;
    ((HDoc *)b)->budget = 512u * 1024u;
    const char *markup = "<section><p>retained sibling payload</p><input value=x></section>";
    int64_t status = 0;
    // A's old pin borrowed A's tree alone: B's churn is B's to reclaim.
    size_t quiet = b->arena_bytes, quiet_turns = 0;
    for (; quiet_turns < 2000; quiet_turns++) {
        HNode *fragment = os64_html_parse_fragment(b, b->body, markup, strlen(markup), false, &status);
        HNode *root = fragment ? fragment->first_child : NULL;
        if (!root || os64_html_insert(b, b->body, fragment, NULL) || os64_html_remove(b, root)) break;
    }
    check(quiet_turns == 2000 && b->arena_bytes == quiet && !os64_html_retired_bytes(b),
          "an old A pin holds none of B's churn while nothing has left A (%zu turns, B %zu -> %zu)",
          quiet_turns, quiet, b->arena_bytes);
    // A node leaves A for B: A's old snapshot may be borrowing it, so from
    // now on that pin holds what B retires.
    HNode *moved = a->body->first_child;
    check(moved && !os64_html_insert(b, b->body, moved, NULL) && os64_html_node_owner(moved) == b,
          "a node of A's tree moves into B under A's old pin");
    size_t before = b->arena_bytes, turns = 0;
    uint64_t av = os64_html_version(a);
    for (; turns < 10000; turns++) {
        HNode *fragment = os64_html_parse_fragment(b, b->body, markup, strlen(markup), false, &status);
        if (!fragment) break;
        HNode *root = fragment->first_child;
        check(os64_html_node_creation_realm(root) == 7 && os64_html_node_document(root) == b->document,
              "staged nodes preserve destination realm and document");
        check(!os64_html_insert(b, b->body, fragment, NULL) && !os64_html_remove(b, root), "sibling churn");
    }
    size_t stalled = b->arena_bytes;
    check(turns > 0 && turns < 10000 && status == OS64_HTML_ARENA_EXHAUSTED,
          "an old A pin a departure widened drives B to recoverable local refusal");
    check(os64_html_version(a) == av && b->refusal == OS64_HTML_OK, "B churn leaves A version and parse verdict alone");
    check(stalled > before && os64_html_retired_bytes(b) > 0, "B's own retained bytes remain charged");
    check(os64_html_group_bytes(g) == sizeof(*g) + a->arena_bytes + b->arena_bytes, "staging refusal restores aggregate charge");
    os64_html_unpin(a, old);
    check(b->arena_bytes == before && !os64_html_retired_bytes(b), "A release reclaims B storage");
    HNode *fragment = os64_html_parse_fragment(b, b->body, markup, strlen(markup), false, &status);
    check(fragment && !status, "B proceeds after releasing sibling pin");
    if (fragment) {
        HNode *root = fragment->first_child;
        check(!os64_html_insert(b, b->body, fragment, NULL) && !os64_html_remove(b, root), "post-refusal operation commits");
    }
    for (size_t side = 0; side < 2; side++) {
        os64_html_document_t *owner = side ? b : a, *borrower = side ? a : b;
        // Never in the borrower's tree: its pin cannot be reading it.
        HNode *text = os64_html_create_text(owner,"sibling-held",12,NULL);
        check(text && !os64_html_insert(owner,owner->body,text,NULL), "cross-pin mutable text fixture");
        os64_html_pin_t pin = os64_html_pin(borrower);
        check(pin && !os64_html_set_text(owner,text,"replacement",11) && !os64_html_retired_bytes(owner) &&
              !os64_html_retired_bytes(borrower),
              "a sibling's pin keeps no buffer its document never held");
        os64_html_unpin(borrower,pin);
        check(!os64_html_remove(owner,text), "cross-pin mutable text reclaimed");
        // Moved into the borrower before its pin: the borrower's own
        // snapshot may read it, though its ledger is the owner's.
        text = os64_html_create_text(owner,"sibling-held",12,NULL);
        check(text && !os64_html_insert(borrower,borrower->body,text,NULL) &&
              os64_html_node_owner(text) == borrower, "a text made in one arena moves into the other");
        pin = os64_html_pin(borrower);
        const char *bytes = text->text;
        check(pin && !os64_html_set_text(borrower,text,"replacement",11) && !memcmp(bytes,"sibling-held",13) &&
              os64_html_retired_bytes(owner) > 0,
              "the pinned document's own snapshot keeps the replaced buffer on the other ledger");
        os64_html_unpin(borrower,pin);
        check(!os64_html_retired_bytes(owner), "its release reclaims the buffer from the other ledger");
        check(!os64_html_remove(borrower,text), "moved text reclaimed");
    }
    HNode *record = os64_html_create_document(a, &status);
    check(record && !os64_html_document_keep(a, record), "host Document record retained until arena teardown");
    HNode *inert = os64_html_create_document(a, &status);
    check(inert && !os64_html_document_keep(a, inert) &&
          !os64_html_document_templates(a, record, inert), "retained template document association");
    HNode *detached = os64_html_create_text(a, "detached", 8, &status);
    check(detached && !os64_html_adopt(a, record, detached), "unwrapped node names retained Document");
    os64_html_hold(a, detached);
    size_t nodes = a->node_count;
    for (size_t i = 0; i < 1000; ++i) {
        HNode *child = os64_html_create_element(a, OS64_HTML_NS_HTML, "div", &status);
        check(child && !os64_html_insert(a, record, child, NULL) && !os64_html_remove(a, child),
              "retained Document permits child reclamation");
    }
    check(a->node_count == nodes && os64_html_node_document(detached) == record &&
          os64_html_node_owner(detached) == a, "record retention keeps identity without pinning churn");
    os64_html_release(a, detached);
    printf("ownership stalled pin: %zu turns, B %zu -> %zu -> %zu bytes; group peak %zu\n",
           turns, before, stalled, b->arena_bytes, os64_html_group_peak(g));
    os64_html_group_free(g);
    check(live == 0, "lifetime group frees all physical ledgers");
}

/* A document still being parsed may join a group, as its first member or a
 * later one; the parser goes on allocating under the group's charge, and the
 * group refuses to be freed while it does. */
static bool group_charge_exact(os64_html_group_t *g, os64_html_document_t *doc)
{
    return os64_html_group_bytes(g) == sizeof(*g) + doc->arena_bytes;
}
static bool group_charge_exact2(os64_html_group_t *g, os64_html_document_t *a, os64_html_document_t *b)
{
    return os64_html_group_bytes(g) == sizeof(*g) + a->arena_bytes + b->arena_bytes;
}
static void feed_paragraphs(os64_html_parser_t *p, size_t from, size_t count)
{
    char chunk[64];
    for (size_t i = from; i < from + count; i++) {
        int n = snprintf(chunk, sizeof chunk, "<p id=p%zu>paragraph %zu</p>", i, i);
        os64_html_parser_feed(p, chunk, (size_t)n);
    }
}
static void t_ownership_group_parsing(void)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    for (int abandon = 0; abandon < 2; abandon++) {
        os64_html_parser_t *p = os64_html_parser_new(&opt);
        os64_html_group_t *g = os64_html_group_create(64u * 1024u * 1024u);
        check(p && g, "parsing-member fixtures");
        if (!p || !g) return;
        feed_paragraphs(p, 0, 10);
        os64_html_document_t *doc = os64_html_parser_document(p);
        check(!os64_html_group_add(g, doc, 5) && group_charge_exact(g, doc),
              "a parsing document joins as the first member, charged exactly");

        os64_html_parser_t *q = os64_html_parser_new(&opt);
        check(q != NULL, "second parser");
        feed_paragraphs(q, 0, 3);
        os64_html_document_t *later = os64_html_parser_document(q);
        check(!os64_html_group_add(g, later, 6) && group_charge_exact2(g, doc, later),
              "a second parsing document joins as a later member, charged exactly");
        feed_paragraphs(q, 3, 200);
        check(os64_html_parser_finish(q) == later && group_charge_exact2(g, doc, later) &&
              id_in(later, "p202") && os64_html_node_creation_realm(id_in(later, "p202")) == 6,
              "the later member's parse goes on under the group's charge and realm");

        size_t before = doc->arena_bytes;
        feed_paragraphs(p, 10, 2000);
        check(doc->arena_bytes > before && group_charge_exact2(g, doc, later),
              "the parse goes on under the group's exact charge");
        check(id_in(doc, "p2009") && os64_html_node_creation_realm(id_in(doc, "p2009")) == 5,
              "nodes parsed after the join carry the group's realm");

        death_code = 0; death_said[0] = 0; expecting_death = true;
        if (!setjmp(death_landing)) {
            os64_html_group_free(g);
            check(false, "group_free with a member still parsing returned");
        } else check(death_code == OS64_HTML_FATAL_EXIT && strstr(death_said, "libhtml"),
                     "group_free refuses a member still parsing");
        expecting_death = false;

        os64_html_document_t *done = abandon ? os64_html_parser_abandon(p) : os64_html_parser_finish(p);
        check(done == doc && !((HDoc *)doc)->parser && group_charge_exact2(g, doc, later),
              abandon ? "abandon leaves the group's charge exact" : "finish leaves the group's charge exact");
        if (!abandon)
            check(id_in(doc, "p0") && id_in(doc, "p2009") && doc->body, "the finished tree is whole");
        os64_html_group_free(g);
        check(live == 0, abandon ? "abandoned parsing member freed with its group"
                                 : "finished parsing member freed with its group");
    }

    os64_html_document_t *first = parse("<body>");
    os64_html_group_t *g = os64_html_group_create(4u * 1024u * 1024u);
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    check(first && g && p && !os64_html_group_add(g, first, 1), "finished first member");
    feed_paragraphs(p, 0, 3);
    os64_html_document_t *later = os64_html_parser_document(p);
    check(!os64_html_group_add(g, later, 2) && group_charge_exact2(g, first, later),
          "a parsing document joins a finished first member");
    check(os64_html_parser_finish(p) == later, "and finishes as the group's");
    os64_html_group_free(g);
    check(live == 0, "parsing later member freed with its group");
}

/* A LATER member joins with its borrowers (os64_html_group_add's epoch
 * translation): what each borrower holds still reads true afterwards. */
static os64_html_parser_t *lb_parser(bool scripting)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    opt.scripting = scripting;
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    char pad[1200];     // past the encoding sniff's window, so a feed parses at once
    memset(pad, ' ', sizeof pad);
    memcpy(pad, "<!--", 4);
    memcpy(pad + sizeof pad - 4, "-->", 3);
    pad[sizeof pad - 1] = 0;
    if (p) os64_html_parser_feed(p, pad, strlen(pad));
    return p;
}
static bool lb_reads(const char *borrowed, const char *copy, size_t len)
{
    return copy && !memcmp(borrowed, copy, len);
}
static size_t lb_wrong_realm(os64_html_document_t *doc, uint8_t realm)
{
    size_t wrong = 0;
    for (HNode *n = ((HDoc *)doc)->live_nodes; n; n = h_meta(n)->live_next)
        if (h_meta(n)->creation_realm != realm) wrong++;
    return wrong;
}
// A child parsing up to a script stop, holding a pin, a hold, a retired text
// and a removed subtree, joins (or stays alone, to compare); the first member
// then lets go of its pin and every member reclaims. `raise_*` drive either
// document's counter far past the other's, so a pin left with its own number
// lands below the group's stamps or above them.
static char *lb_scenario(bool grouped, int raise_first, int raise_child)
{
    os64_html_group_t *g = os64_html_group_create(64u << 20);
    os64_html_document_t *first = parse("<p id=r>root text</p><div>more</div>");
    HNode *rt = id_in(first, "r")->first_child;
    for (int i = 0; i < raise_first; i++) os64_html_set_text(first, rt, i % 2 ? "root a" : "root b", 6);
    if (grouped) check(!os64_html_group_add(g, first, 0), "later borrowers: the first joins");
    os64_html_pin_t pin_first = os64_html_pin(first);
    os64_html_set_text(first, rt, "root replaced while pinned", 26);

    os64_html_parser_t *p = lb_parser(true);
    os64_html_document_t *child = os64_html_parser_document(p);
    const char *a = "<body><p id=a>alpha text</p><section id=s><span>gone soon</span></section>"
                    "<b><i>x</b>y</i><table><tr>z<td id=w>w</table><script>s()</script>";
    check(os64_html_parser_feed(p, a, strlen(a)) == OS64_HTML_SCRIPT, "later borrowers: the child stops at its script");
    HNode *at = id_in(child, "a")->first_child;
    for (int i = 0; i < raise_child; i++) os64_html_set_text(child, at, i % 2 ? "alpha a" : "alpha b", 7);
    os64_html_set_text(child, at, "alpha text", 10);
    os64_html_pin_t pin_child = os64_html_pin(child);
    const char *borrowed_a = at->text;
    size_t len_a = at->text_len;
    char *copy_a = strndup(borrowed_a, len_a);
    HNode *section = id_in(child, "s");
    const HNode *gone = section->first_child->first_child;
    const char *borrowed_g = gone->text;
    size_t len_g = gone->text_len;
    char *copy_g = strndup(borrowed_g, len_g);
    os64_html_set_text(child, at, "alpha replaced", 14);        // a retired block
    os64_html_remove(child, section);                           // a waiting unit
    HNode *held = id_in(child, "w");
    os64_html_hold(child, held);
    if (grouped) {
        size_t before = allocations;
        check(!os64_html_group_add(g, child, 1),
              "later borrowers: a parsing child with a pin, a hold, a retired block and a waiting unit joins");
        check(allocations == before, "later borrowers: the join allocates nothing");
        check(group_stamps_in_epoch(g), "later borrowers: no stamp past the group's epoch");
    }
    os64_html_unpin(first, pin_first);
    check(lb_reads(borrowed_a, copy_a, len_a), "later borrowers: the child's snapshot reads its replaced text");
    check(lb_reads(borrowed_g, copy_g, len_g), "later borrowers: the child's snapshot reads its removed subtree");
    if (grouped)
        check(((HDoc *)first)->retired_bytes == 0, "later borrowers: the child's pin holds none of the first's retired blocks");
    check(os64_html_parser_resume(p) == OS64_HTML_OK, "later borrowers: the parse resumes");
    const char *b = "<p>after the script</p><p>tail</p></body>";
    os64_html_parser_feed(p, b, strlen(b));
    os64_html_parser_end(p);
    check(os64_html_parser_finish(p) == child, "later borrowers: the parse finishes");
    os64_html_unpin(child, pin_child);
    os64_html_release(child, held);
    if (grouped) {
        check(!lb_wrong_realm(child, 1), "later borrowers: every node of the child names its realm");
        check(os64_html_retired_bytes(child) == 0 && os64_html_retired_bytes(first) == 0,
              "later borrowers: nothing retired once every pin is gone");
        check(group_charge_exact2(g, first, child), "later borrowers: the group's charge is exact");
    }
    char *out = calloc(1, 1 << 16);
    if (out) os64_html_serialize(child->document, true, true, out, 1 << 16);
    free(copy_a);
    free(copy_g);
    if (grouped) os64_html_group_free(g);
    else {
        os64_html_document_free(child);
        os64_html_document_free(first);
        os64_html_group_free(g);
    }
    return out;
}
// A join made inside a parser call, from the document's listener at record
// `join_at` (0: never): after the call advanced the epoch, with a text born
// before the call grown (and its old block retired) and a text born in the
// call grown, on both sides of the join.
static size_t lb_records, lb_join_at;
static os64_html_group_t *lb_group;
static os64_html_document_t *lb_child;
static int64_t lb_joined;
static void lb_listen(void *opaque, const os64_html_change_t *c)
{
    (void)opaque;
    (void)c;
    if (++lb_records == lb_join_at) lb_joined = os64_html_group_add(lb_group, lb_child, 1);
}
static char *lb_inside_call(size_t join_at, size_t *records)
{
    lb_records = 0;
    lb_join_at = join_at;
    lb_joined = 1;
    lb_group = os64_html_group_create(64u << 20);
    os64_html_document_t *first = parse("<p id=r>root text</p>");
    os64_html_group_add(lb_group, first, 0);
    os64_html_pin_t pin_first = os64_html_pin(first);
    os64_html_set_text(first, id_in(first, "r")->first_child, "root replaced while pinned", 26);
    os64_html_parser_t *p = lb_parser(false);
    lb_child = os64_html_parser_document(p);
    os64_html_parser_feed(p, "<p id=g>abc<section id=s><span>kept</span></section>", 52);
    os64_html_pin_t pin = os64_html_pin(lb_child);
    HNode *grow = id_in(lb_child, "g")->first_child;
    const char *borrowed = grow->text;
    size_t len = grow->text_len;
    char *copy = strndup(borrowed, len);
    const HNode *kept = id_in(lb_child, "s")->first_child->first_child;
    const char *borrowed_k = kept->text;
    size_t len_k = kept->text_len;
    char *copy_k = strndup(borrowed_k, len_k);
    os64_html_observe(lb_child, lb_listen, NULL);
    static char call[2048];
    size_t n = 0;
    n += (size_t)snprintf(call + n, sizeof call - n, "</section>");
    memset(call + n, 'g', 300);
    n += 300;
    n += (size_t)snprintf(call + n, sizeof call - n, "</p><b><i>x</b>y</i><table><tr>z<td>w</table>"
                                                     "<a><p>adopt</a>ed</p><p>one<p>two<ul><li>a<li>b</ul>");
    memset(call + n, 'h', 200);
    n += 200;
    n += (size_t)snprintf(call + n, sizeof call - n, "<div><b><i><u>deep</b>tail</i></u></div>");
    os64_html_parser_feed(p, call, n);
    os64_html_observe(lb_child, NULL, NULL);
    bool joined = join_at && join_at <= lb_records;
    if (joined) check(lb_joined == OS64_HTML_OK && group_stamps_in_epoch(lb_group),
                      "inside a parser call: joined at record %zu, no stamp past the epoch", join_at);
    os64_html_unpin(first, pin_first);
    check(lb_reads(borrowed, copy, len), "inside a parser call (%zu): a snapshot reads the text the call grew", join_at);
    check(lb_reads(borrowed_k, copy_k, len_k), "inside a parser call (%zu): a snapshot reads a subtree the call moved", join_at);
    os64_html_parser_feed(p, "<p>after</p>", 12);
    check(os64_html_parser_finish(p) == lb_child, "inside a parser call: finished");
    os64_html_unpin(lb_child, pin);
    if (joined) {
        check(!lb_wrong_realm(lb_child, 1), "inside a parser call (%zu): every node names its realm", join_at);
        check(os64_html_retired_bytes(lb_child) == 0 && os64_html_retired_bytes(first) == 0,
              "inside a parser call (%zu): nothing retired once every pin is gone", join_at);
        check(group_charge_exact2(lb_group, first, lb_child), "inside a parser call (%zu): the charge is exact", join_at);
    }
    char *out = calloc(1, 1 << 16);
    if (out) os64_html_serialize(lb_child->document, true, false, out, 1 << 16);
    free(copy);
    free(copy_k);
    if (!joined) os64_html_document_free(lb_child);
    os64_html_group_free(lb_group);
    *records = lb_records;
    return out;
}
static void t_ownership_later_borrowers(void)
{
    // I1, I2 and I4, with the joiner's counter below the group's and above it.
    int raises[][2] = {{0, 0}, {300, 0}, {0, 300}};
    for (size_t v = 0; v < H_ARRAY(raises); v++) {
        char *alone = lb_scenario(false, raises[v][0], raises[v][1]);
        char *joined = lb_scenario(true, raises[v][0], raises[v][1]);
        check(alone && joined && !strcmp(alone, joined), "later borrowers (%zu): the joined child parses to the same document", v);
        free(alone);
        free(joined);
    }
    check(live == 0, "later borrowers freed");

    // I3: between two calls, no script; a pin from before the join on a text
    // the parser grows after it.
    {
        os64_html_group_t *g = os64_html_group_create(64u << 20);
        os64_html_document_t *first = parse("<p>root</p>");
        os64_html_group_add(g, first, 0);
        os64_html_parser_t *p = lb_parser(true);
        os64_html_document_t *child = os64_html_parser_document(p);
        os64_html_parser_feed(p, "<p id=g>grow", 12);
        os64_html_pin_t pin = os64_html_pin(child);
        HNode *t = id_in(child, "g")->first_child;
        const char *borrowed = t->text;
        size_t len = t->text_len;
        char *copy = strndup(borrowed, len);
        check(!os64_html_group_add(g, child, 1), "growth across the join: joins between two calls");
        char more[6001];
        memset(more, 'm', 6000);
        more[6000] = 0;
        os64_html_parser_feed(p, more, 6000);
        check(lb_reads(borrowed, copy, len), "growth across the join: a snapshot from before it reads what it saw");
        os64_html_parser_finish(p);
        os64_html_unpin(child, pin);
        free(copy);
        os64_html_group_free(g);
        check(live == 0, "growth across the join freed");
    }

    // A join inside a parser call, at every record of the call.
    {
        size_t records = 0;
        char *alone = lb_inside_call(0, &records);
        check(records > 100, "inside a parser call: the call tells %zu records", records);
        for (size_t k = 1; k <= records && !checks_failed; k++) {
            size_t r;
            char *joined = lb_inside_call(k, &r);
            check(alone && joined && !strcmp(alone, joined), "inside a parser call (%zu): the same document", k);
            free(joined);
        }
        free(alone);
        check(live == 0, "inside a parser call freed");
    }

    // I7: a held node in a removed subtree across the join.
    {
        os64_html_group_t *g = os64_html_group_create(4u << 20);
        os64_html_document_t *first = parse("<p>root</p>"), *child = parse("<div id=d><span id=s>x</span></div><p>p</p>");
        os64_html_group_add(g, first, 0);
        size_t nodes = child->node_count;
        HNode *span = id_in(child, "s");
        os64_html_hold(child, span);
        os64_html_remove(child, id_in(child, "d"));
        check(child->node_count == nodes, "a held removed subtree stays before the join");
        check(!os64_html_group_add(g, child, 1), "a child holding a node in a removed subtree joins");
        os64_html_release(child, span);
        check(child->node_count == nodes - 3 && os64_html_retired_bytes(child) == 0,
              "released after the join, the subtree is collected through the first member");
        os64_html_group_free(g);
        check(live == 0, "held removed subtree freed");
    }

    // I5: a reader made before the join hears the change made after it.
    {
        os64_html_group_t *g = os64_html_group_create(4u << 20);
        os64_html_document_t *first = parse("<p>root</p>"), *child = parse("<p id=t>text</p>");
        os64_html_group_add(g, first, 0);
        for (int i = 0; i < 5; i++) os64_html_set_text(first, first->body->first_child->first_child, "r", 1);
        os64_html_reader_t *reader = os64_html_reader_new(child, os64_html_version(child));
        check(reader && !os64_html_group_add(g, child, 1), "a child with a reader joins");
        os64_html_set_text(child, id_in(child, "t")->first_child, "changed", 7);
        const os64_html_change_entry_t *entry = NULL;
        check(os64_html_changes(reader, &entry) == 1 && entry, "the reader hears exactly the change after the join");
        os64_html_reader_free(reader);
        os64_html_group_free(g);
        check(live == 0, "reader across the join freed");
    }

    // I6: a range's boundary points follow a mutation after the join.
    {
        os64_html_group_t *g = os64_html_group_create(4u << 20);
        os64_html_document_t *first = parse("<p>root</p>"), *child = parse("<p id=t>abcdef</p>");
        os64_html_group_add(g, first, 0);
        HNode *t = id_in(child, "t")->first_child;
        os64_html_range_t *range = os64_html_range_new(child);
        check(range && !os64_html_range_set(range, 0, t, 2) && !os64_html_range_set(range, 1, t, 4),
              "a range into the child's text");
        check(!os64_html_group_add(g, child, 1), "a child with a range joins");
        check(!os64_html_replace_data(child, t, 0, 1, "", 0), "one unit deleted before the range");
        const os64_html_node_t *sn = NULL, *en = NULL;
        uint32_t so = 0, eo = 0;
        os64_html_range_get(range, 0, &sn, &so);
        os64_html_range_get(range, 1, &en, &eo);
        check(sn == t && en == t && so == 1 && eo == 3, "the range's boundaries moved with it (%u, %u)", so, eo);
        os64_html_range_free(range);
        os64_html_group_free(g);
        check(live == 0, "range across the join freed");
    }

    // The epoch's room: a later join takes two steps of it.
    {
        os64_html_group_t *g = os64_html_group_create(4u << 20);
        os64_html_document_t *first = parse("<p>root</p>"), *child = parse("<p>c</p>");
        os64_html_group_add(g, first, 0);
        g->epoch = UINT64_MAX - 1;
        check(os64_html_group_add(g, child, 1) == OS64_HTML_BAD_ARGUMENT && !((HDoc *)child)->group,
              "a later join with less than two epochs left is refused, ownership kept");
        g->epoch = UINT64_MAX - 2;
        check(!os64_html_group_add(g, child, 1) && g->epoch == UINT64_MAX, "with two left it joins");
        os64_html_group_free(g);
        check(live == 0, "epoch room freed");
    }

    // A group freed while a joined later member's borrower stands ends the program.
    {
        os64_html_group_t *g = os64_html_group_create(4u << 20);
        os64_html_document_t *first = parse("<p>root</p>"), *child = parse("<p>c</p>");
        os64_html_group_add(g, first, 0);
        os64_html_pin_t pin = os64_html_pin(child);
        os64_html_group_add(g, child, 1);
        death_code = 0; death_said[0] = 0; expecting_death = true;
        if (!setjmp(death_landing)) {
            os64_html_group_free(g);
            check(false, "group_free with a later member's pin standing returned");
        } else check(death_code == OS64_HTML_FATAL_EXIT && strstr(death_said, "live borrowers"),
                     "group_free ends the program on a later member's standing pin");
        expecting_death = false;
        os64_html_unpin(child, pin);
        os64_html_group_free(g);
        check(live == 0, "borrowed later member freed once its pin went");
    }
}

static void t_ownership_adoption(void)
{
    os64_html_document_t *a = parse("<body><section><p>alpha</p></section>"),
        *b = parse("<body><aside>B</aside>"), *c = parse("<body>"), *foreign = parse("<body>");
    os64_html_group_t *g = os64_html_group_create(4u * 1024u * 1024u);
    check(a && b && c && foreign && g, "adoption fixtures");
    check(!os64_html_group_add(g, a, 1) && !os64_html_group_add(g, b, 2) &&
          !os64_html_group_add(g, c, 3), "three native realms admitted");
    HNode *container = a->body->first_child, *paragraph = container->first_child;
    HNode *text = paragraph->first_child;
    size_t remaining_a = a->node_count - 3, remaining_b = b->node_count, remaining_c = c->node_count;
    os64_html_hold(a, container);
    uint32_t identity = container->document_id;
    uint64_t av = os64_html_version(a), bv = os64_html_version(b);
    check(os64_html_insert(b, text, container, NULL) == OS64_HTML_BAD_ARGUMENT &&
          container->parent == a->body && os64_html_version(a) == av && os64_html_version(b) == bv,
          "preflight failure leaves source intact");
    check(os64_html_adopt(foreign, foreign->document, container) == OS64_HTML_BAD_ARGUMENT &&
          container->parent == a->body, "adoption rejects unrelated storage");
    int64_t depth_status;
    const char *deep_html = "<div><span><b>x</b></span></div>";
    HNode *deep = os64_html_parse_fragment(a, container, deep_html, strlen(deep_html), false, &depth_status);
    check(deep && !depth_status, "adoption depth fixture");
    HNode *deep_root = deep->first_child;
    check(!os64_html_insert(a,a->body,deep,NULL), "adoption depth source attached");
    deep = deep_root;
    os64_html_hold(a, deep);
    size_t depth = ((HDoc *)b)->max_depth;
    ((HDoc *)b)->max_depth = 0;
    check(os64_html_adopt(b,b->document,deep) == OS64_HTML_TOO_DEEP &&
          deep->parent == a->body && os64_html_node_document(deep) == a->document, "adoption depth refusal preserves source document");
    ((HDoc *)b)->max_depth = depth;
    check(!os64_html_remove(a,deep), "adoption depth fixture removed");
    os64_html_release(a, deep);
    check(!os64_html_insert(b, b->body, container, NULL), "insertion implicitly adopts");
    check(container->document_id == identity && h_meta(container)->allocation_owner == (HDoc *)a &&
          os64_html_node_creation_realm(container) == 1 && os64_html_node_document(text) == b->document &&
          !os64_html_owns_node(a, text) && os64_html_owns_node(b, text), "identity realm storage and document separate");
    os64_html_pin_t pa = os64_html_pin(a), pb = os64_html_pin(b);
    const char *old = text->text;
    check(!os64_html_set_text(b, text, "bravo", 5) && !strcmp(old, "alpha"), "cross-arena snapshot retains text");
    check(!os64_html_set_attr(b, container, "data-move", "B", 1), "adopted attribute allocates in destination");
    const char *html = "<article><input form=x><span>born in B</span></article>";
    int64_t status;
    HNode *fragment = os64_html_parse_fragment(b, container, html, strlen(html), false, &status);
    HNode *born_b = fragment ? fragment->first_child : NULL;
    check(fragment && !status && !os64_html_insert(b, container, fragment, NULL), "descendants created in B");
    check(!os64_html_insert(c, c->body, container, NULL), "mixed subtree re-adopted to C");
    check(os64_html_node_creation_realm(container) == 1 && os64_html_node_creation_realm(born_b) == 2 &&
          os64_html_node_document(container) == c->document && os64_html_node_document(born_b) == c->document,
          "three-realm unwrapped descendant proof");
    check(os64_html_form_input_count(b) == 0 && os64_html_form_input_count(c) == 1,
          "logical form counters migrate independently of arenas");
    check(!os64_html_set_text(c, text, "charlie", 7) && !os64_html_set_attr(c, container, "data-move", "C", 1),
          "re-adopted payload replacement frees through physical ledger");
    check(!strcmp(old, "alpha") && os64_html_retired_bytes(a) > 0, "B's pin keeps the bytes it may be reading");
    os64_html_unpin(b, pb);
    // The text had left A before A's pin: A's snapshot never saw it.
    check(!os64_html_retired_bytes(a), "an A pin taken after the text left A keeps none of its bytes");
    os64_html_unpin(a, pa);
    check(!os64_html_adopt(b, b->document, container) && !container->parent, "explicit adoption leaves detached root");
    os64_html_range_t *range = os64_html_range_new(b);
    check(range && !os64_html_range_set(range, 0, text, 1) && !os64_html_range_set(range, 1, text, 3),
          "range points into detached subtree");
    check(!os64_html_adopt(c, c->document, container), "detached subtree adopted with live range");
    check(!os64_html_replace_data(c, text, 0, 2, "z", 1), "destination mutation updates migrated range");
    const HNode *boundary;
    uint32_t offset;
    os64_html_range_get(range, 1, &boundary, &offset);
    check(boundary == text && offset == 2, "range registry followed adoption");
    check(!os64_html_range_set(range, 0, b->body, 0), "range setter crosses group documents");
    os64_html_range_get(range, 1, &boundary, &offset);
    check(boundary == b->body && offset == 0, "cross-document range setter collapses other boundary");
    os64_html_range_free(range);
    os64_html_release(c, container);
    check(os64_html_form_input_count(c) == 0, "mixed-tree collection removes destination counts");
    check(a->node_count == remaining_a && b->node_count == remaining_b && c->node_count == remaining_c,
          "mixed-tree collection charges each physical node ledger");
    os64_html_document_free(foreign);
    os64_html_group_free(g);
    check(live == 0, "adoption ledgers and range allocation released");
}

static void ownership_slot_note(void *opaque, const HNode *slot)
{
    (void)slot;
    (*(size_t *)opaque)++;
}
static void t_ownership_templates(void)
{
    os64_html_document_t *a = parse("<body><template><div><template><i>nested</i></template></div></template>"),
        *b = parse("<body>");
    os64_html_group_t *g = os64_html_group_create(4u * 1024u * 1024u);
    check(a && b && g && !os64_html_group_add(g,a,4) && !os64_html_group_add(g,b,5), "template arenas");
    HNode *ia = os64_html_create_document(a,NULL), *ib = os64_html_create_document(b,NULL);
    check(ia && ib && !os64_html_document_templates(a,a->document,ia) &&
          !os64_html_document_templates(b,b->document,ib), "template documents configured");
    HNode *host = a->body->first_child, *contents = host->template_contents;
    HNode *div = contents->first_child, *nested = div->first_child;
    check(os64_html_node_document(host) == a->document && os64_html_node_document(div) == ia &&
          os64_html_node_document(nested->template_contents->first_child) == ia,
          "parsed template content uses associated inert document");
    os64_html_hold(a,host);
    check(!os64_html_insert(b,b->body,host,NULL), "template host adopted");
    check(os64_html_node_document(host) == b->document && os64_html_node_document(contents) == ib &&
          os64_html_node_document(nested->template_contents->first_child) == ib &&
          os64_html_node_creation_realm(div) == 4, "nested template adoption preserves creation realm");
    HNode *fragment = os64_html_parse_fragment(b,div,"<b>new</b>",10,false,NULL);
    HNode *fresh = fragment ? fragment->first_child : NULL;
    check(fresh && os64_html_node_document(fresh) == ib && os64_html_node_creation_realm(fresh) == 5,
          "fragment in adopted template uses destination document and realm");
    check(!os64_html_insert(b,div,fragment,NULL), "inert fragment inserted");
    HNode *held_fragment = os64_html_create_fragment(b,NULL);
    os64_html_hold(b,held_fragment);
    check(!os64_html_insert(b,held_fragment,os64_html_create_text(b,"fragment",8,NULL),NULL) &&
          !os64_html_insert(b,div,held_fragment,NULL) && os64_html_node_document(held_fragment) == b->document,
          "consumed fragment keeps original node document");
    os64_html_release(b,held_fragment);
    held_fragment = os64_html_create_fragment(b,NULL);
    os64_html_hold(b,held_fragment);
    check(!os64_html_insert(b,div,held_fragment,NULL) && os64_html_node_document(held_fragment) == b->document,
          "empty fragment keeps original node document");
    os64_html_release(b,held_fragment);
    HNode *shadow_host = os64_html_create_element(b,OS64_HTML_NS_HTML,"div",NULL);
    HNode *shadow = os64_html_attach_shadow(b,shadow_host,OS64_HTML_SHADOW_OPEN,NULL);
    HNode *child = os64_html_create_element(b,OS64_HTML_NS_HTML,"slot",NULL);
    check(shadow && child && !os64_html_insert(b,shadow,child,NULL) &&
          !os64_html_insert(b,b->body,shadow_host,NULL), "shadow adoption fixture");
    check(os64_html_adopt(a,a->document,shadow) == OS64_HTML_HIERARCHY &&
          os64_html_node_document(shadow) == b->document, "independent shadow adoption refused");
    check(!os64_html_insert(a,a->body,shadow_host,NULL) && os64_html_node_document(child) == a->document &&
          os64_html_node_creation_realm(child) == 5, "shadow descendants follow host document");
    HNode *light = os64_html_create_text(a,"assigned",8,NULL);
    check(light && !os64_html_insert(a,shadow_host,light,NULL), "adopted shadow assignment");
    ((HDoc *)a)->slot_dirty_all = true;
    ((HDoc *)a)->slot_dirty_n = 0;
    size_t notices = 0;
    check(!os64_html_slot_changes(a,ownership_slot_note,&notices) && notices == 1,
          "lost shadow marks recover across physical arenas");
    HNode *inert = os64_html_create_document(a,NULL);
    check(inert && !os64_html_adopt(a,inert,host) && os64_html_node_document(host) == inert,
          "windowless document is an explicit native owner");
    HNode *inert_host = os64_html_create_element(a,OS64_HTML_NS_HTML,"div",NULL);
    check(inert_host && !os64_html_adopt(a,inert,inert_host), "windowless shadow host adoption");
    HNode *inert_shadow = os64_html_attach_shadow(a,inert_host,OS64_HTML_SHADOW_OPEN,NULL);
    check(inert_shadow && os64_html_node_document(inert_shadow) == inert &&
          os64_html_node_creation_realm(inert_shadow) == 4, "new shadow root uses host's current document");
    fragment = os64_html_parse_fragment(a,host,"<strong>windowless</strong>",27,false,NULL);
    check(fragment && os64_html_node_document(fragment->first_child) == inert,
          "windowless fragment records document before wrapping");
    check(!os64_html_insert(a,host,fragment,NULL), "windowless fragment insertion");
    int64_t xml_status = 0;
    HDoc *xml = d_xml_document_new(1024u * 1024u,128,&xml_status);
    check(xml && !os64_html_group_add(g,&xml->pub,6), "XML arena admitted");
    HNode *xml_node = os64_html_create_element_ns(&xml->pub,"http://www.w3.org/1999/xhtml",NULL,"input",NULL);
    check(xml_node && !os64_html_insert(&xml->pub,xml->pub.document,xml_node,NULL) && xml_node->xml_document,
          "XML element starts in XML document");
    check(!os64_html_insert(b,b->body,xml_node,NULL) && !xml_node->xml_document &&
          os64_html_node_creation_realm(xml_node) == 6, "XML to HTML adoption updates document rules");
    check(!os64_html_insert(&xml->pub,xml->pub.document,xml_node,NULL) && xml_node->xml_document,
          "HTML to XML adoption restores XML document rules");
    os64_html_release(b,host);
    os64_html_group_free(g);
    check(live == 0, "template shadow and windowless teardown");
}
