/* Declarative shadow roots in the DOCUMENT parse (html.h,
 * os64_html_options_t.declarative, and a document of its own's parser with
 * the policy). The trees are written as Chrome 159
 * described the same documents, each parsed in an iframe and read with
 * getHTML({shadowRoots: every root}), in dsd_dump's notation
 * (test_html_declarative.inc), from the html element's children down; the
 * pages' logging script in head is left out. Every case also checks THE
 * CENSUS PIN: a declarative template is freed at the end of the token that
 * takes it off the open stack unless something still refers to it as it
 * leaves, so a document holds no unattached
 * node but the templates it counts as kept. */

static void dsd_doc_census(os64_html_document_t *doc, size_t kept, const char *name)
{
    os64_html_census_t c;
    os64_html_census(doc, &c);
    check(c.templates_kept == kept && c.nodes.unattached == kept && c.elements.unattached == kept,
          "document %s: the census pin (kept %zu, unattached %zu nodes %zu elements; wanted %zu)", name,
          c.templates_kept, c.nodes.unattached, c.elements.unattached, kept);
}

/* What the at_stop hook does at a script inside a root: nothing, a write,
 * holding the host and removing it from the tree, holding the template,
 * taking the census (`dsd_stop_unattached`), or associating the page's
 * inert template document (`dsd_stop_inert`, as a binding made at the
 * page's first script does). */
static const char *dsd_stop_write;
static bool dsd_stop_remove, dsd_stop_hold_template, dsd_stop_census, dsd_stop_templates;
static HNode *dsd_stop_host, *dsd_stop_template, *dsd_stop_inert;
static size_t dsd_stops_in_roots, dsd_stop_unattached;
static void dsd_at_stop(os64_html_parser_t *p)
{
    HNode *script = os64_html_parser_script(p);
    os64_html_document_t *doc = os64_html_parser_document(p);
    const HNode *top = script;
    while (top->parent)
        top = top->parent;
    const HNode *host = os64_html_shadow_host(top);
    if (!host)
        return;
    dsd_stops_in_roots++;
    if (dsd_stop_census) {
        os64_html_census_t c;
        os64_html_census(doc, &c);
        dsd_stop_unattached = c.nodes.unattached;
    }
    if (dsd_stop_templates && !dsd_stop_inert) {
        int64_t status = -1;
        dsd_stop_inert = os64_html_create_document(doc, &status);
        check(dsd_stop_inert && !status && !os64_html_document_keep(doc, dsd_stop_inert) &&
                  os64_html_document_templates(doc, doc->document, dsd_stop_inert) == OS64_HTML_OK,
              "the inert template document associated at the stop");
    }
    if (dsd_stop_hold_template && !dsd_stop_template) {
        /* The parser's current node at the stop is the template whose root
         * the script is in. */
        dsd_stop_template = h_current(p);
        check(dsd_stop_template && dsd_stop_template->template_contents == top,
              "the template holds the script's root at the stop");
        os64_html_hold(doc, dsd_stop_template);
    }
    if (dsd_stop_remove && !dsd_stop_host) {
        dsd_stop_host = (HNode *)host;
        os64_html_hold(doc, dsd_stop_host);
        check(os64_html_remove(doc, dsd_stop_host) == OS64_HTML_OK, "the host removed at the stop");
    }
    if (dsd_stop_write) {
        /* The parse is still stopped at the running script. */
        int64_t why = os64_html_parser_write(p, dsd_stop_write, strlen(dsd_stop_write));
        check(why == OS64_HTML_SCRIPT, "the write at the stop parsed (%lld)", (long long)why);
    }
}

static os64_html_document_t *dsd_doc_parse(const char *markup, size_t chunk, bool scripting,
                                           const os64_html_declarative_t *policy)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    opt.scripting = scripting;
    opt.declarative = policy;
    void (*kept)(os64_html_parser_t *) = at_stop;
    at_stop = dsd_at_stop;
    os64_html_document_t *doc = parse_raw((const unsigned char *)markup, strlen(markup), chunk, &opt);
    at_stop = kept;
    return doc;
}

/* `markup` parsed as a document with the policy, whole and a byte at a
 * time, gives `want`; parsed without it, no root at all. */
static void dsd_doc_case(const char *name, const char *markup, const char *want, DsdPolicy *policy_state)
{
    static const size_t chunkings[] = {0, 1};
    for (size_t c = 0; c < H_ARRAY(chunkings); c++) {
        DsdPolicy own = {0};
        os64_html_declarative_t policy = {dsd_refused, policy_state ? policy_state : &own};
        os64_html_document_t *doc = dsd_doc_parse(markup, chunkings[c], false, &policy);
        check(doc && !doc->refusal, "document %s (chunk %zu) parsed", name, chunkings[c]);
        if (doc) {
            validate(doc);
            char *got = dsd_describe(doc->html->first_child);
            check(!strcmp(got, want), "document %s (chunk %zu): wanted [%s] got [%s]", name, chunkings[c], want, got);
            free(got);
            dsd_doc_census(doc, 0, name);
            os64_html_document_free(doc);
        }
        check(!live, "document %s leak", name);
    }
    os64_html_document_t *doc = dsd_doc_parse(markup, 0, false, NULL);
    check(doc && !doc->refusal, "document %s without the policy parsed", name);
    if (doc) {
        char *got = dsd_describe(doc->html->first_child);
        check(!strstr(got, "#root("), "document %s: a parse without the policy made a root [%s]", name, got);
        free(got);
        os64_html_document_free(doc);
    }
}

/* Chrome 159's trees (captures dsd-document: the actions pages without
 * their scripts, and pages-doors). */
static void dsd_doc_tree_checks(void)
{
    /* The doors a template leaves the open stack by. Its end tag; the end
     * tags that cannot reach past it (each is ignored: the template is a
     * boundary of every scope and a special element); the end of the
     * input; the adoption agency and `</form>`, which stop at the marker
     * the template pushed and at the scope it bounds; a cell's close; and
     * the end tag reached from foreign content. */
    dsd_doc_case("end", "<!doctype html><div id=h><template shadowrootmode=open><p>x</p></template></div><p>after</p>",
                 "head[],body[div id=h #root(open)[p[\"x\"]][],p[\"after\"]]", NULL);
    dsd_doc_case("implied", "<!doctype html><div id=h><template shadowrootmode=open><p>x</div></body></html>y</template>z</div>",
                 "head[],body[div id=h #root(open)[p[\"xy\"]][\"z\"]]", NULL);
    dsd_doc_case("eof", "<!doctype html><div id=h><template shadowrootmode=open><p>x",
                 "head[],body[div id=h #root(open)[p[\"x\"]][]]", NULL);
    dsd_doc_case("adoption", "<!doctype html><b><span id=h><template shadowrootmode=open><i></b>x</template></span></b>after",
                 "head[],body[b[span id=h #root(open)[i[\"x\"]][]],\"after\"]", NULL);
    dsd_doc_case("form", "<!doctype html><form><div id=h><template shadowrootmode=open></form>x</template></div></form>after",
                 "head[],body[form[div id=h #root(open)[\"x\"][]],\"after\"]", NULL);
    dsd_doc_case("cell", "<!doctype html><table><tr><td><span id=h><template shadowrootmode=open><td>c</td></template></span>"
                 "</td></tr></table>",
                 "head[],body[table[tbody[tr[td[span id=h #root(open)[td[\"c\"]][]]]]]]", NULL);
    dsd_doc_case("inner", "<!doctype html><div id=h><template shadowrootmode=open><template>inner</template><p>x</p></template></div>",
                 "head[],body[div id=h #root(open)[template content[\"inner\"][],p[\"x\"]][]]", NULL);
    dsd_doc_case("incontents", "<!doctype html><template><div id=h><template shadowrootmode=open><p>x</p></template></div></template>",
                 "head[template content[div id=h #root(open)[p[\"x\"]][]][]],body[]", NULL);
    dsd_doc_case("foreign", "<!doctype html><div id=h><template shadowrootmode=open><svg><g>a</template>b</div>",
                 "head[],body[div id=h #root(open)[svg[g[\"a\"]]][\"b\"]]", NULL);

    /* Which hosts, and which templates. */
    dsd_doc_case("body-host", "<!doctype html><body><template shadowrootmode=open><p>x</p></template><p>after</p>",
                 "head[],body #root(open)[p[\"x\"]][p[\"after\"]]", NULL);
    dsd_doc_case("head-host", "<!doctype html><head><template shadowrootmode=open><p>x</p></template></head><body><p>after</p>",
                 "head[template shadowrootmode=open content[p[\"x\"]][]],body[p[\"after\"]]", NULL);
    dsd_doc_case("after-head", "<!doctype html><head></head><template shadowrootmode=open><p>x</p></template><body><p>after</p>",
                 "head[template shadowrootmode=open content[p[\"x\"]][]],body[p[\"after\"]]", NULL);
    dsd_doc_case("second", "<!doctype html><div id=h><template shadowrootmode=open><p>1</p></template><template "
                 "shadowrootmode=open><p>2</p></template></div>",
                 "head[],body[div id=h #root(open)[p[\"1\"]][template shadowrootmode=open content[p[\"2\"]][]]]", NULL);
    dsd_doc_case("span-host", "<!doctype html><p>t<span id=h><template shadowrootmode=open><b>x</b></template></span></p>",
                 "head[],body[p[\"t\",span id=h #root(open)[b[\"x\"]][]]]", NULL);
    dsd_doc_case("invalid-host", "<!doctype html><a id=h href=#><template shadowrootmode=open><b>x</b></template></a>",
                 "head[],body[a id=h href=#[template shadowrootmode=open content[b[\"x\"]][]]]", NULL);
    dsd_doc_case("nested", "<!doctype html><div id=h><template shadowrootmode=open><div id=g><template shadowrootmode=open>"
                 "<p>deep</p></template></div></template></div>",
                 "head[],body[div id=h #root(open)[div id=g #root(open)[p[\"deep\"]][]][]]", NULL);
    dsd_doc_case("flags", "<!doctype html><div id=h><template shadowrootmode=OPEN shadowrootclonable shadowrootserializable "
                 "shadowrootdelegatesfocus><p>x</p></template></div>",
                 "head[],body[div id=h #root(open,clonable,serializable,delegatesFocus)[p[\"x\"]][]]", NULL);
    /* A closed root, which Chrome's description cannot show. */
    dsd_doc_case("closed", "<!doctype html><div id=h><template shadowrootmode=closed><p>a</p></template></div>",
                 "head[],body[div id=h #root(closed)[p[\"a\"]][]]", NULL);

    /* The policy, asked once per template that passed every other test. */
    DsdPolicy policy = {"x-no", 0};
    dsd_doc_case("refused", "<!doctype html><x-no><template shadowrootmode=open>x</template></x-no><div><template "
                 "shadowrootmode=open>y</template></div>",
                 "head[],body[x-no[template shadowrootmode=open content[\"x\"][]],div #root(open)[\"y\"][]]", &policy);
    check(policy.asked == 4, "the document policy asked of two hosts, twice each (chunkings), asked %u", policy.asked);
}

/* A script inside a root stops the parse, as one in the document does, and
 * the host acts there (captures dsd-document: base, write-more, write-end,
 * removed). One inside an ordinary template's contents does not. */
static void dsd_doc_stop_checks(void)
{
    static const char base[] = "<!doctype html><div id=h><template shadowrootmode=open><p>a</p><script>s</script><p>b</p>"
                               "</template><i>in-h</i></div><p>after</p>";
    os64_html_declarative_t policy = {NULL, NULL};
    static const size_t chunkings[] = {0, 1, PILE};
    for (size_t c = 0; c < H_ARRAY(chunkings); c++) {
        dsd_stops_in_roots = 0;
        os64_html_document_t *doc = dsd_doc_parse(base, chunkings[c], true, &policy);
        check(doc && !doc->refusal && dsd_stops_in_roots == 1, "the script in a root stopped the parse (chunk %zu, %zu stops)",
              chunkings[c], dsd_stops_in_roots);
        if (doc) {
            char *got = dsd_describe(doc->html->first_child);
            check(!strcmp(got, "head[],body[div id=h #root(open)[p[\"a\"],script[\"s\"],p[\"b\"]][i[\"in-h\"]],p[\"after\"]]"),
                  "the stopped parse's tree (chunk %zu) [%s]", chunkings[c], got);
            free(got);
            dsd_doc_census(doc, 0, "stopped");
            os64_html_document_free(doc);
        }
    }
    dsd_stops_in_roots = 0;
    os64_html_document_t *doc = dsd_doc_parse(base, 0, true, NULL);
    check(doc && dsd_stops_in_roots == 0 && stops == 0, "without the policy the script is in template contents and does not stop");
    if (doc)
        os64_html_document_free(doc);
    dsd_stops_in_roots = 0;
    doc = dsd_doc_parse("<!doctype html><template><div><template shadowrootmode=open><script>s</script></template></div>"
                        "</template>", 0, true, &policy);
    check(doc && stops == 0, "a script in a root inside template contents does not stop");
    if (doc)
        os64_html_document_free(doc);

    /* document.write inside the root, and one that closes the template
     * from inside it: the outer `</template>` then finds none open. */
    static const struct { const char *write, *want; } writes[] = {
        {"<p>w</p>", "head[],body[div id=h #root(open)[p[\"a\"],script[\"s\"],p[\"w\"],p[\"b\"]][i[\"in-h\"]],p[\"after\"]]"},
        {"</template><p>after-w</p>",
         "head[],body[div id=h #root(open)[p[\"a\"],script[\"s\"]][p[\"after-w\"],p[\"b\"],i[\"in-h\"]],p[\"after\"]]"},
    };
    for (size_t i = 0; i < H_ARRAY(writes); i++)
        for (size_t c = 0; c < H_ARRAY(chunkings); c++) {
            dsd_stop_write = writes[i].write;
            doc = dsd_doc_parse(base, chunkings[c], true, &policy);
            dsd_stop_write = NULL;
            check(doc && !doc->refusal, "write %zu (chunk %zu) parsed", i, chunkings[c]);
            if (doc) {
                char *got = dsd_describe(doc->html->first_child);
                check(!strcmp(got, writes[i].want), "write %zu (chunk %zu): wanted [%s] got [%s]", i, chunkings[c],
                      writes[i].want, got);
                free(got);
                dsd_doc_census(doc, 0, "written");
                os64_html_document_free(doc);
            }
            check(!live, "write %zu leak", i);
        }

    /* The host taken out of the tree at the stop: the parser goes on
     * adding to it where it now is, its root included. */
    dsd_stop_remove = true;
    doc = dsd_doc_parse(base, 0, true, &policy);
    dsd_stop_remove = false;
    check(doc && !doc->refusal && dsd_stop_host, "the removed-host parse finished");
    if (doc && dsd_stop_host) {
        char *in = dsd_describe(doc->html->first_child), *kept = dsd_describe(dsd_stop_host);
        check(!strcmp(in, "head[],body[p[\"after\"]]"), "the document without its host [%s]", in);
        check(!strcmp(kept, "div id=h #root(open)[p[\"a\"],script[\"s\"],p[\"b\"]][i[\"in-h\"]]"),
              "the removed host got the rest of its root and its light child [%s]", kept);
        free(in);
        free(kept);
        os64_html_release(doc, dsd_stop_host);
        os64_html_document_free(doc);
    }
    dsd_stop_host = NULL;
    check(!live, "removed-host leak");

    /* A template something holds as it leaves the stack is left charged
     * and counted, never freed under its holder. */
    dsd_stop_hold_template = true;
    doc = dsd_doc_parse(base, 0, true, &policy);
    dsd_stop_hold_template = false;
    check(doc && !doc->refusal && dsd_stop_template, "the held-template parse finished");
    if (doc && dsd_stop_template) {
        check(!dsd_stop_template->template_contents && !strcmp(dsd_stop_template->name, "template"),
              "the held template let go of the root and is readable");
        dsd_doc_census(doc, 1, "held template");
        os64_html_release(doc, dsd_stop_template);
        dsd_doc_census(doc, 1, "held template, released");
        os64_html_document_free(doc);
    }
    dsd_stop_template = NULL;
    check(!live, "held-template leak");

    /* A template is freed at the end of the token that took it off the
     * stack, not when the parse ends: at a stop in the second root the
     * first template is gone, and the one still open is the document's
     * only unattached node. */
    static const char two[] = "<!doctype html><div id=g><template shadowrootmode=open><p>1</p></template></div>"
                              "<div id=h><template shadowrootmode=open><script>s</script></template></div>";
    for (size_t c = 0; c < H_ARRAY(chunkings); c++) {
        dsd_stops_in_roots = 0;
        dsd_stop_unattached = 0;
        dsd_stop_census = true;
        doc = dsd_doc_parse(two, chunkings[c], true, &policy);
        dsd_stop_census = false;
        check(doc && !doc->refusal && dsd_stops_in_roots == 1 && dsd_stop_unattached == 1,
              "at the stop in the second root (chunk %zu): %zu unattached, wanted the open template alone",
              chunkings[c], dsd_stop_unattached);
        if (doc) {
            dsd_doc_census(doc, 0, "freed by the token");
            os64_html_document_free(doc);
        }
        check(!live, "freed-by-the-token leak");
    }
}

/* The root's birth is in the change log as attach_shadow's is: a CHILDREN
 * entry on the host, nothing added or removed. */
static void dsd_doc_log_checks(void)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    os64_html_declarative_t policy = {NULL, NULL};
    opt.declarative = &policy;
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    static const char head[] = "<!doctype html><body><div id=h>light", tail[] = "<template shadowrootmode=open><p>x</p></template></div>";
    char pad[1100];
    memset(pad, ' ', sizeof pad);
    /* Past the sniff window, so the first feed parses. */
    check(p && os64_html_parser_feed(p, head, strlen(head)) == OS64_HTML_OK &&
              os64_html_parser_feed(p, pad, sizeof pad) == OS64_HTML_OK, "log fixture: the host is open");
    if (!p)
        return;
    os64_html_document_t *doc = os64_html_parser_document(p);
    os64_html_reader_t *reader = os64_html_reader_new(doc, os64_html_version(doc));
    check(reader && os64_html_parser_feed(p, tail, strlen(tail)) == OS64_HTML_OK, "log fixture: the template parsed");
    const os64_html_change_entry_t *entries = NULL;
    bool born = false;
    HNode *host = doc->body ? doc->body->first_child : NULL;
    if (reader && os64_html_changes(reader, &entries) >= 0)
        for (const os64_html_change_entry_t *e = entries; e; e = e->next)
            if (e->kind == OS64_HTML_CHANGE_CHILDREN && e->target == host && !e->nadded && !e->nremoved)
                born = true;
    check(host && host->shadow_root && born, "the root's birth is a CHILDREN entry on its host");
    if (reader)
        os64_html_reader_free(reader);
    doc = os64_html_parser_finish(p);
    dsd_doc_census(doc, 0, "log");
    os64_html_document_free(doc);
    check(!live, "log fixture leak");
}

/* The parse ended with a template open: abandoned, destroyed, refused for
 * depth, for work, and for memory. The document handed over keeps the root
 * as far as it was built, read after the parser is gone; nothing leaks. A
 * refused parse may leave a node it made and never linked, a template
 * among them, so the census pin is checked only where the parse ended
 * whole or was abandoned. */
static void dsd_doc_end_checks(void)
{
    /* Ended, the end of the input closes the template; not ended, the
     * parser's release does, with the template still on the open stack.
     * The parser reads its first 1024 bytes for an encoding before it
     * parses any, so a comment carries the markup past them. */
    char open[1400];
    snprintf(open, sizeof(open), "<!doctype html><!-- %01100d --><div id=h><template shadowrootmode=open><p>x</p>", 0);
    os64_html_declarative_t policy = {NULL, NULL};
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    opt.declarative = &policy;
    for (int way = 0; way < 4; way++) {
        os64_html_parser_t *p = os64_html_parser_new(&opt);
        check(p && os64_html_parser_feed(p, open, strlen(open)) == OS64_HTML_OK &&
                  (way >= 2 || os64_html_parser_end(p) == OS64_HTML_OK),
              "teardown fixture fed");
        if (!p)
            continue;
        if (way & 1) {
            os64_html_parser_destroy(p);
        } else {
            os64_html_document_t *doc = os64_html_parser_abandon(p);
            HNode *host = doc->body ? doc->body->first_child : NULL;
            char *got = host ? dsd_describe(host) : NULL;
            check(got && !strcmp(got, "div id=h #root(open)[p[\"x\"]][]"), "abandoned mid-template (way %d): the root kept [%s]",
                  way, got ? got : "");
            free(got);
            dsd_doc_census(doc, 0, "abandoned");
            os64_html_document_free(doc);
        }
        check(!live, "teardown %d leak", way);
    }

    static const char deep[] = "<!doctype html><div id=h><template shadowrootmode=open><p><i><b>x</b></i></p></template></div>";
    size_t whole_depth = 0;
    for (size_t depth = 1; depth < 12; depth++) {
        os64_html_options_t limited = opt;
        limited.max_depth = depth;
        os64_html_document_t *doc = parse_raw((const unsigned char *)deep, strlen(deep), 0, &limited);
        check(doc != NULL, "depth %zu: a document", depth);
        if (!doc)
            continue;
        if (!doc->refusal && !whole_depth)
            whole_depth = depth;
        check(!doc->refusal || doc->refusal == OS64_HTML_TOO_DEEP, "depth %zu: refused for depth or whole", depth);
        validate(doc);
        HNode *host = doc->body ? doc->body->first_child : NULL;
        if (host && host->shadow_root) {
            char *got = dsd_describe(host->shadow_root->first_child);
            free(got);
        }
        /* The template is met three deep (html, body, the div): a limit
         * that leaves it no room refuses the parse before the root is
         * made, so the host handed over keeps no empty root hiding its
         * light children. */
        check(!host || (host->shadow_root != NULL) == (depth > 3), "depth %zu: a root only where the template fits",
              depth);
        if (!doc->refusal)
            dsd_doc_census(doc, 0, "depth");
        os64_html_document_free(doc);
        check(!live, "depth %zu leak", depth);
    }
    check(whole_depth > 0, "a depth limit parses the whole document");

    os64_html_document_t *doc = parse_raw((const unsigned char *)deep, strlen(deep), 0, &opt);
    uint64_t needed = doc ? doc->work : 0;
    if (doc)
        os64_html_document_free(doc);
    for (uint64_t limit = 1; limit < needed; limit++) {
        os64_html_options_t limited = opt;
        limited.max_work = limit;
        doc = parse_raw((const unsigned char *)deep, strlen(deep), 0, &limited);
        check(doc && doc->refusal == OS64_HTML_WORK_EXHAUSTED, "work %llu refused", (unsigned long long)limit);
        if (doc) {
            validate(doc);
            HNode *host = doc->body ? doc->body->first_child : NULL;
            if (host && host->shadow_root)
                free(dsd_describe(host->shadow_root->first_child));
            os64_html_document_free(doc);
        }
        check(!live, "work %llu leak", (unsigned long long)limit);
    }

    bool whole = false;
    for (size_t n = 1; n < 100000 && !whole; n++) {
        allocations = 0;
        fail_at = n;
        os64_html_parser_t *p = os64_html_parser_new(&opt);
        int64_t why = p ? os64_html_parser_feed(p, deep, strlen(deep)) : OS64_HTML_NO_MEMORY;
        doc = p ? os64_html_parser_finish(p) : NULL;
        fail_at = 0;
        if (doc) {
            whole = !doc->refusal && why == OS64_HTML_OK;
            check(whole || doc->refusal == OS64_HTML_NO_MEMORY || doc->refusal == OS64_HTML_ARENA_EXHAUSTED,
                  "allocation %zu: whole or refused as memory (%lld)", n, (long long)doc->refusal);
            validate(doc);
            HNode *host = doc->body ? doc->body->first_child : NULL;
            if (host && host->shadow_root)
                free(dsd_describe(host->shadow_root->first_child));
            if (whole)
                dsd_doc_census(doc, 0, "allocation");
            os64_html_document_free(doc);
        }
        check(!live, "allocation %zu leak", n);
    }
    check(whole, "the document allocation sweep reached a whole parse");
}

/* What the option costs a document with no declarative template (the
 * design state's § 5 E): the same work, nodes, arena bytes and
 * allocations as without it. */
static void dsd_doc_cost_checks(void)
{
    static const char ordinary[] = "<!doctype html><div><template><p>a</p></template><template shadowrootmodx=open>b</template>"
                                   "<table><template>c</template></table></div><template id=t>d</template>";
    os64_html_declarative_t policy = {NULL, NULL};
    size_t before = allocations;
    os64_html_document_t *off = dsd_doc_parse(ordinary, 0, false, NULL);
    size_t off_allocations = allocations - before;
    before = allocations;
    os64_html_document_t *on = dsd_doc_parse(ordinary, 0, false, &policy);
    size_t on_allocations = allocations - before;
    check(off && on && off->work == on->work && off->node_count == on->node_count &&
              off->arena_bytes == on->arena_bytes && off_allocations == on_allocations,
          "the option costs an ordinary document nothing (work %llu/%llu nodes %zu/%zu bytes %zu/%zu allocations %zu/%zu)",
          (unsigned long long)(off ? off->work : 0), (unsigned long long)(on ? on->work : 0), off ? off->node_count : 0,
          on ? on->node_count : 0, off ? off->arena_bytes : 0, on ? on->arena_bytes : 0, off_allocations, on_allocations);
    if (off)
        os64_html_document_free(off);
    if (on)
        os64_html_document_free(on);
    /* With roots made, each template leaves no node behind: the document
     * has one node fewer per root than the same markup with the attribute
     * renamed. */
    static const char real[] = "<!doctype html><div><template shadowrootmode=open><p>a</p></template>b</div>"
                               "<p><template shadowrootmode=closed>x</template></p>",
                      renamed[] = "<!doctype html><div><template shadowrootmodx=open><p>a</p></template>b</div>"
                                  "<p><template shadowrootmodx=closed>x</template></p>";
    os64_html_document_t *roots = dsd_doc_parse(real, 0, false, &policy), *plain = dsd_doc_parse(renamed, 0, false, &policy);
    check(roots && plain && roots->node_count + 2 == plain->node_count,
          "two roots leave two nodes fewer (%zu, %zu)", roots ? roots->node_count : 0, plain ? plain->node_count : 0);
    if (roots)
        os64_html_document_free(roots);
    if (plain)
        os64_html_document_free(plain);
}

/* A document of its own written with the policy
 * (os64_html_parser_for_document_declarative, Document.parseHTMLUnsafe's
 * parse): its templates make roots as a page's do, whole or split between
 * appends; a host whose definition is refused keeps an ordinary template
 * (the policy's own test: Chrome's parseHTMLUnsafe refuses no host, its
 * document having no registry, and libdom's policy for it refuses none);
 * a script in a root is born marked and stops nothing, scripting being
 * off; the doctype decides the mode. Without the policy every template is
 * an ordinary one. The page's own document is untouched throughout. */
static void dsd_doc_made_checks(void)
{
    static const char text[] = "<!doctype html><div id=h><template shadowrootmode=open><p>a</p><script>s()</script>"
                               "</template>l</div><x-no><template shadowrootmode=closed>r</template></x-no>";
    static const char want[] = "head[],body[div id=h #root(open)[p[\"a\"],script[\"s()\"]][\"l\"],"
                               "x-no[template shadowrootmode=closed content[\"r\"][]]]";
    for (int way = 0; way < 3; way++) {
        bool split = way == 1, policed = way < 2;
        os64_html_options_t opt = os64_html_options_default();
        opt.charset = "utf-8";
        static const char page[] = "<!doctype html><p id=page>page</p>";
        os64_html_document_t *doc = parse_raw((const unsigned char *)page, strlen(page), 0, &opt);
        int64_t status = -1;
        HNode *made = doc ? os64_html_create_document(doc, &status) : NULL;
        check(made && !status && !os64_html_document_keep(doc, made), "made %d: a document of its own", way);
        DsdPolicy state = {"x-no", 0};
        os64_html_declarative_t policy = {dsd_refused, &state};
        os64_html_parser_t *p = made ? os64_html_parser_for_document_declarative(doc, made, 0x80, policed ? &policy : NULL,
                                                                                 &status)
                                     : NULL;
        check(p && status == OS64_HTML_OK, "made %d: the parser (%lld)", way, (long long)status);
        if (!p) {
            if (doc)
                os64_html_document_free(doc);
            continue;
        }
        for (size_t at = 0; at < strlen(text); at += split ? 1 : strlen(text))
            check(os64_html_parser_append(p, text + at, split ? 1 : strlen(text)) == OS64_HTML_OK,
                  "made %d: an append parses", way);
        check(!os64_html_parser_status(p)->refusal && os64_html_parser_status(p)->quirks == OS64_HTML_NO_QUIRKS,
              "made %d: no refusal, and the doctype's mode", way);
        os64_html_parser_finish(p);
        validate(doc);
        const HNode *html = made->last_child;
        char *got = html ? dsd_describe(html->first_child) : NULL;
        if (policed)
            check(got && !strcmp(got, want) && state.asked == 2, "made %d: wanted [%s] got [%s], asked %u", way, want,
                  got ? got : "-", state.asked);
        else
            check(got && !strstr(got, "#root(") && state.asked == 0, "made %d: no root without the policy [%s]", way,
                  got ? got : "-");
        free(got);
        const HNode *host = html && html->last_child && html->last_child->first_child ? html->last_child->first_child : NULL;
        const HNode *script = policed && host && host->shadow_root ? host->shadow_root->last_child : NULL;
        check(!policed || (script && (script->binding & 0x80)), "made %d: the root's script is born marked", way);
        check(made->quirks == OS64_HTML_NO_QUIRKS && doc->body && doc->body->first_child &&
              !doc->body->first_child->next && !doc->refusal,
              "made %d: the mode is the made document's, and the page is untouched", way);
        dsd_doc_census(doc, 0, "made");
        os64_html_document_free(doc);
        check(!live, "made %d leak", way);
    }
}

/* The inert template document associated while a declarative template is
 * open: the root is its host's, in the page's document, before the stop and
 * after it; an ordinary template's contents in the page's document go
 * inert, outside the root, inside it before the stop, and inside it after. */
static void dsd_doc_templates_checks(void)
{
    static const char text[] = "<!doctype html><template><b>t</b></template><div id=h><template shadowrootmode=open>"
                               "<p>a</p><template><i>in</i></template><script>s</script><p>b</p>"
                               "<template><u>late</u></template></template>l</div>";
    os64_html_declarative_t policy = {NULL, NULL};
    static const size_t chunkings[] = {0, 1, PILE};
    for (size_t c = 0; c < H_ARRAY(chunkings); c++) {
        dsd_stops_in_roots = 0;
        dsd_stop_templates = true;
        dsd_stop_inert = NULL;
        os64_html_document_t *doc = dsd_doc_parse(text, chunkings[c], true, &policy);
        dsd_stop_templates = false;
        check(doc && !doc->refusal && dsd_stops_in_roots == 1 && dsd_stop_inert,
              "templates (chunk %zu): parsed, stopped in the root", chunkings[c]);
        if (!doc)
            continue;
        validate(doc);
        HNode *inert = dsd_stop_inert;
        const HNode *outer = doc->head ? doc->head->first_child : NULL;
        const HNode *host = doc->body ? doc->body->first_child : NULL;
        const HNode *root = host ? host->shadow_root : NULL;
        const HNode *a = root ? root->first_child : NULL, *in = a ? a->next : NULL;
        const HNode *b = in && in->next ? in->next->next : NULL, *late = b ? b->next : NULL;
        check(root && os64_html_node_document(root) == doc->document && a && os64_html_node_document(a) == doc->document &&
                  b && os64_html_node_document(b) == doc->document,
              "templates (chunk %zu): the root and what was parsed into it before and after the stop are the page's",
              chunkings[c]);
        check(outer && outer->template_contents && os64_html_node_document(outer->template_contents->first_child) == inert &&
                  in && in->template_contents && os64_html_node_document(in->template_contents->first_child) == inert &&
                  late && late->template_contents && os64_html_node_document(late->template_contents->first_child) == inert,
              "templates (chunk %zu): ordinary templates' contents, outside the root and in it, are inert", chunkings[c]);
        dsd_doc_census(doc, 0, "templates");
        os64_html_document_free(doc);
        check(!live, "templates (chunk %zu) leak", chunkings[c]);
    }
}

static void dsd_document_checks(void)
{
    dsd_doc_made_checks();
    dsd_doc_templates_checks();
    dsd_doc_tree_checks();
    dsd_doc_stop_checks();
    dsd_doc_log_checks();
    dsd_doc_end_checks();
    dsd_doc_cost_checks();
}
