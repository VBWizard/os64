// test_html_arrival.inc — an arrival and the promote: an arena that holds
// a finished document (a frame's born about:blank) takes another as its
// own, on the host under the sanitizers. Included by test_html_dom_host.c,
// whose allocator counts and fails allocations.
//
// What each case pins (html.h, "AN ARRIVAL, AND THE PROMOTE"):
//   - construction writes no status: the arena reads as it did, the
//     parser's status is a block of its own, and an abandon or a destroy
//     before the promote gives back all it took;
//   - the constructor's refusals and the promote's, each changing nothing;
//   - at the promote the arena's document, html and parse status become
//     the arrival's, the document left behind keeps its mode, the version
//     and the placement stamp move, and every reader answers -1;
//   - the promoted parser parses as the page parser does and finishes
//     into the arena it does not own, its declarative policy and srcdoc
//     flag included (the flag the page parser's too);
//   - each verb that says "the arena's document" means the current one,
//     with both documents in the arena;
//   - in an arena a verb disturbed before the arrival, the arrived document
//     and its landmarks are what a fresh arena builds from the same bytes;
//   - every allocation failed in turn.

static os64_html_parser_t *arrival(os64_html_document_t *doc, const char *charset, int64_t *status)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = charset;
    return os64_html_parser_for_arrival(doc, &opt, status);
}
// The parse-status fields of an arena block, and its landmarks, as one
// comparable value: what "the arena reads as it did" compares.
typedef struct {
    HNode *document, *html, *head, *body;
    os64_html_quirks_t quirks;
    int64_t refusal;
    bool truncated;
    const char *charset, *unsupported, *late_meta;
    size_t input_bytes, parse_errors, node_count, arena_bytes;
    uint64_t work;
    os64_html_parse_error_t first_error;
} ArenaRead;
static ArenaRead arena_read(const os64_html_document_t *doc)
{
    return (ArenaRead){doc->document, doc->html, doc->head, doc->body, doc->quirks, doc->refusal,
                       doc->truncated, doc->charset, doc->charset_unsupported, doc->charset_late_meta,
                       doc->input_bytes, doc->parse_errors, doc->node_count, doc->arena_bytes, doc->work,
                       doc->first_errors[0]};
}
static bool arena_same(ArenaRead a, ArenaRead b)
{
    return a.document == b.document && a.html == b.html && a.head == b.head && a.body == b.body &&
           a.quirks == b.quirks && a.refusal == b.refusal && a.truncated == b.truncated &&
           a.charset == b.charset && a.unsupported == b.unsupported && a.late_meta == b.late_meta &&
           a.input_bytes == b.input_bytes && a.parse_errors == b.parse_errors && a.node_count == b.node_count &&
           a.arena_bytes == b.arena_bytes && a.work == b.work && a.first_error.byte_offset == b.first_error.byte_offset &&
           a.first_error.name == b.first_error.name;
}

// The status fields alone, for what construction may not touch: the
// arena's accounting moves for what the parser allocates.
static bool status_same(ArenaRead a, ArenaRead b)
{
    a.node_count = b.node_count;
    a.arena_bytes = b.arena_bytes;
    return arena_same(a, b);
}

static void t_arrival_construction(void)
{
    os64_html_document_t *doc = parse("");
    HDoc *d = (HDoc *)doc;
    ArenaRead before = arena_read(doc);
    uint64_t version = os64_html_version(doc);
    int64_t status = -1;
    os64_html_parser_t *p = arrival(doc, "windows-1252", &status);
    check(p && status == OS64_HTML_OK, "an arrival parser is made (%lld)", (long long)status);
    check(status_same(before, arena_read(doc)), "construction writes no status: the arena reads as it did");
    check(os64_html_parser_status(p) != doc, "the arrival's status is a block of its own");
    check(d->writers == 1 && d->arrival == p && d->parser == NULL, "the arrival is a writer and the arena's arrival");
    check(os64_html_version(doc) == version, "construction moves no version");
    // A second while one is unpromoted, and every other refusal.
    status = -1;
    check(!arrival(doc, NULL, &status) && status == OS64_HTML_BAD_ARGUMENT, "a second arrival is refused");
    status = -1;
    check(!os64_html_parser_for_arrival(NULL, NULL, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "no arena is refused");
    // Abandoned before the promote: everything it took is given back.
    check(os64_html_parser_abandon(p) == doc, "abandon answers the arena");
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL && d->parser == NULL,
          "an abandon before the promote leaves the arena as it read, its accounting too");
    check(os64_html_document_may_promote(doc, NULL) == OS64_HTML_BAD_ARGUMENT &&
              os64_html_document_promote(doc, NULL) == OS64_HTML_BAD_ARGUMENT,
          "no parser is refused in an arena with no arrival");
    expect_tree(doc->document, "#document[<html>[<head><body>]]", "the born document is untouched");
    links_ok(d, doc->document, 0);
    // The arenas this driver cannot build, an XML document's and a
    // fragment's staging arena, stood in for by their marks.
    d->pub.is_xml = true;
    status = -1;
    check(!arrival(doc, NULL, &status) && status == OS64_HTML_BAD_ARGUMENT, "an XML arena is refused");
    d->pub.is_xml = false;
    d->node_document = doc->document;
    status = -1;
    check(!arrival(doc, NULL, &status) && status == OS64_HTML_BAD_ARGUMENT, "a fragment's staging arena is refused");
    d->node_document = NULL;
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL,
          "a refused arrival changes nothing");
    // Another may be made once it is gone; destroying it is abandoning it.
    p = arrival(doc, NULL, &status);
    check(p && status == OS64_HTML_OK, "an arrival again once the first is released");
    os64_html_parser_destroy(p);
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL,
          "a destroy before the promote is an abandon");
    // A document of its own's writer is made beside an arrival, and blocks
    // nothing.
    p = arrival(doc, NULL, &status);
    HNode *made = made_document(doc);
    os64_html_parser_t *writer = made_parser(doc, made, 0);
    check(d->writers == 2, "a made writer beside the arrival");
    check(os64_html_document_may_promote(doc, p) == OS64_HTML_OK, "a made writer in flight does not block the promote");
    os64_html_parser_finish(writer);
    os64_html_parser_abandon(p);
    check(d->writers == 0 && d->arrival == NULL, "both released");
    os64_html_document_free(doc);

    // The arena's own parser still open refuses an arrival.
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    os64_html_parser_t *page = os64_html_parser_new(&opt);
    check(!os64_html_parser_feed(page, "<p>open", 7), "a page parse is under way");
    status = -1;
    check(!arrival(os64_html_parser_document(page), NULL, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "an arena whose own parser is open refuses an arrival");
    os64_html_document_free(os64_html_parser_finish(page));
}

static void t_arrival_refused_promotes(void)
{
    os64_html_document_t *doc = parse("");
    os64_html_document_t *other = parse("");
    HDoc *d = (HDoc *)doc;
    int64_t status = -1;
    os64_html_parser_t *p = arrival(doc, NULL, &status);
    os64_html_parser_t *elsewhere = arrival(other, NULL, &status);
    check(os64_html_document_promote(NULL, p) == OS64_HTML_BAD_ARGUMENT &&
              os64_html_document_promote(doc, NULL) == OS64_HTML_BAD_ARGUMENT,
          "no arena or no parser is refused");
    check(os64_html_document_promote(doc, elsewhere) == OS64_HTML_BAD_ARGUMENT,
          "another arena's arrival is refused");
    HNode *made = made_document(doc);
    os64_html_parser_t *writer = made_parser(doc, made, 0);
    check(os64_html_document_promote(doc, writer) == OS64_HTML_BAD_ARGUMENT,
          "a document of its own's parser is no arrival");
    os64_html_parser_finish(writer);
    // A parse that has begun: fed one byte.
    ArenaRead before = arena_read(doc);
    uint64_t version = os64_html_version(doc);
    check(!os64_html_parser_feed(p, "<", 1), "the arrival is fed");
    check(os64_html_document_may_promote(doc, p) == OS64_HTML_BAD_ARGUMENT &&
              os64_html_document_promote(doc, p) == OS64_HTML_BAD_ARGUMENT,
          "an arrival whose parse has begun is refused");
    check(arena_same(before, arena_read(doc)) && os64_html_version(doc) == version && d->arrival == p &&
              d->parser == NULL,
          "a refused promote changes nothing");
    os64_html_parser_abandon(p);
    // Ended with nothing fed, and refused for its own reason.
    p = arrival(doc, NULL, &status);
    check(!os64_html_parser_end(p) && os64_html_document_may_promote(doc, p) == OS64_HTML_BAD_ARGUMENT,
          "an ended arrival is refused");
    os64_html_parser_abandon(p);
    // Promoted once: a second promote is refused.
    p = arrival(doc, NULL, &status);
    check(os64_html_document_promote(doc, p) == OS64_HTML_OK, "the promote is taken");
    check(os64_html_document_promote(doc, p) == OS64_HTML_BAD_ARGUMENT, "a promoted parser is promoted once");
    os64_html_parser_abandon(p);
    os64_html_parser_abandon(elsewhere);
    os64_html_document_free(doc);
    os64_html_document_free(other);
}

static void t_arrival_promote(void)
{
    os64_html_document_t *doc = parse("");
    HDoc *d = (HDoc *)doc;
    HNode *born = doc->document, *born_html = doc->html;
    os64_html_quirks_t born_mode = doc->quirks;
    check(born_mode == OS64_HTML_QUIRKS, "the born about:blank is quirks");
    os64_html_reader_t *reader = os64_html_reader_new(doc, os64_html_version(doc));
    check(reader != NULL, "a reader of the born document");
    int64_t status = -1;
    os64_html_parser_t *p = arrival(doc, NULL, &status);
    const os64_html_document_t *block = os64_html_parser_status(p);
    check(block != doc && doc->document == born, "before the promote the status is the block's");
    uint64_t version = os64_html_version(doc), placed = os64_html_iframe_placed(doc);
    size_t bytes = doc->arena_bytes;
    check(os64_html_document_promote(doc, p) == OS64_HTML_OK, "the promote");
    check(doc->arena_bytes < bytes, "the promote gives back the arrival's status block");
    check(doc->document != born && doc->document->kind == OS64_HTML_DOCUMENT && doc->html != born_html &&
              !doc->html->parent && doc->head == NULL && doc->body == NULL,
          "the arrival's document is the arena's, its html reserved, no head or body yet");
    check(doc->quirks == OS64_HTML_NO_QUIRKS && doc->refusal == OS64_HTML_OK && !doc->truncated &&
              doc->charset == NULL && doc->input_bytes == 0 && doc->work == 0 && doc->parse_errors == 0,
          "the parse status is the arrival's");
    check(born->quirks == (uint8_t)born_mode, "the document left behind keeps its mode on its node");
    check(os64_html_parser_status(p) == doc, "the promoted parser's status is the arena block");
    check(d->parser == p && d->arrival == NULL && d->writers == 0, "the parser is the arena's");
    check(os64_html_version(doc) > version, "the version moved");
    check(os64_html_iframe_placed(doc) > placed, "the placement stamp moved");
    const os64_html_change_entry_t *changes = NULL;
    check(os64_html_changes(reader, &changes) == -1, "a reader answers -1 after the promote");
    os64_html_reader_free(reader);
    // The parse goes on as the page parser's: sniffed, landmarks, limits
    // counted from zero.
    const char *markup = "<!doctype html><meta charset=windows-1252><title>t</title><body><p id=a>\xe9";
    check(!os64_html_parser_feed(p, markup, strlen(markup)), "the promoted parser is fed");
    check(os64_html_parser_finish(p) == doc, "finish answers the arena");
    check(d->parser == NULL && doc->quirks == OS64_HTML_NO_QUIRKS && doc->charset &&
              !strcmp(doc->charset, "windows-1252") && doc->input_bytes == strlen(markup),
          "the arrival's own status: its doctype, its charset, its input");
    expect_tree(doc->document,
                "#document[<!html><html>[<head>[<meta charset='windows-1252'><title>[\"t\"]]<body>[<p id='a'>[\"\xc3\xa9\"]]]]",
                "the arrival's tree");
    check(doc->head && doc->body && doc->head->parent == doc->html && doc->html->parent == doc->document,
          "the arrival's landmarks");
    expect_tree(born, "#document[<html>[<head><body>]]", "the born document is still whole");
    links_ok(d, doc->document, 0);
    links_ok(d, born, 0);
    os64_html_document_free(doc);

    // Every parse-status field the arena held is replaced, whatever it said:
    // each is set here by hand to what no arrival begins with.
    doc = parse("");
    d = (HDoc *)doc;
    static const char unsupported[] = "x-unsupported", late[] = "windows-1252", name[] = "an-error";
    d->pub.refusal = OS64_HTML_TOO_LARGE;
    d->pub.truncated = true;
    d->pub.charset_unsupported = unsupported;
    d->pub.charset_late_meta = late;
    d->pub.input_bytes = 7;
    d->pub.work = 7;
    d->pub.parse_errors = 7;
    d->pub.first_errors[0] = (os64_html_parse_error_t){3, name};
    p = arrival(doc, NULL, &status);
    check(!os64_html_document_promote(doc, p), "promoted over a refused page");
    check(doc->refusal == OS64_HTML_OK && !doc->truncated && !doc->charset_unsupported &&
              !doc->charset_late_meta && doc->input_bytes == 0 && doc->work == 0 && doc->parse_errors == 0 &&
              doc->first_errors[0].byte_offset == 0 && doc->first_errors[0].name == NULL,
          "each parse-status field is the arrival's: refusal, cut, charsets, input, work, errors");
    os64_html_parser_abandon(p);
    os64_html_document_free(doc);

    // The label it was made with is the one it decodes by, ahead of a sniff.
    doc = parse("");
    p = arrival(doc, "utf-8", &status);
    check(!os64_html_document_promote(doc, p), "promoted with a label");
    check(!os64_html_parser_feed(p, "<p>\xc3\xa9", 5), "fed a UTF-8 character, which a sniff would take for two");
    os64_html_parser_finish(p);
    expect_tree(doc->body, "<body>[<p>[\"\xc3\xa9\"]]", "decoded by the label");
    os64_html_document_free(doc);

    // A promoted parser abandoned before any input seats its html.
    doc = parse("");
    p = arrival(doc, NULL, &status);
    check(!os64_html_document_promote(doc, p), "promoted");
    os64_html_parser_abandon(p);
    expect_tree(doc->document, "#document[<html>]", "a promoted parser's release seats the html it reserved");
    check(doc->html && doc->html->parent == doc->document, "and it is the arena's html");
    os64_html_document_free(doc);
}

// Each site that says "the arena's document" means the current one, with
// the born document still in the arena.
static void t_arrival_two_documents(void)
{
    os64_html_document_t *doc = parse("");
    int64_t status = -1;
    HNode *born = doc->document, *born_html = doc->html, *born_body = doc->body;
    os64_html_parser_t *p = arrival(doc, "utf-8", &status);
    check(!os64_html_document_promote(doc, p), "promoted");
    const char *page = "<!doctype html><body><div id=a></div>";
    check(!os64_html_parser_feed(p, page, strlen(page)), "fed");
    os64_html_parser_finish(p);
    HNode *html = doc->html, *body = doc->body;
    // A node the arena makes is its current document's (d_node_register).
    HNode *el = os64_html_create_element(doc, OS64_HTML_NS_HTML, "i", &status);
    check(el && os64_html_node_document(el) == doc->document, "a made element is the current document's");
    os64_html_hold(doc, el);
    // The html-root rules hold for the current document only.
    HNode *div = os64_html_create_element(doc, OS64_HTML_NS_HTML, "div", &status);
    os64_html_hold(doc, div);
    check(os64_html_replace(doc, doc->document, div, html) == OS64_HTML_ROOT_REQUIRED,
          "the current document's element must be html");
    check(os64_html_remove(doc, html) == OS64_HTML_ROOT_REQUIRED, "the current document's html stays");
    check(os64_html_insert(doc, born_body, html, NULL) == OS64_HTML_ROOT_REQUIRED,
          "the current document's html is not moved out");
    check(os64_html_may_adopt(doc, born, html) == OS64_HTML_ROOT_REQUIRED,
          "the current document's html is not adopted");
    check(os64_html_may_adopt(doc, doc->document, born_html) == OS64_HTML_OK,
          "the born document's html may be adopted: it is a made document now");
    check(os64_html_remove(doc, born_html) == OS64_HTML_OK, "the born document's html may be removed");
    check(os64_html_insert(doc, born, div, NULL) == OS64_HTML_OK,
          "the born document takes any element: it is a made document now");
    // The landmarks are the current document's, whichever tree a verb moves.
    os64_html_hold(doc, body);
    check(doc->html == html && doc->body == body, "the landmarks are the arrival's");
    check(os64_html_remove(doc, body) == OS64_HTML_OK && doc->html == html && doc->body == NULL,
          "a body removed from the current document is its landmark gone");
    check(os64_html_insert(doc, html, body, NULL) == OS64_HTML_OK && doc->body == body,
          "and put back is its landmark again");
    HNode *other_body = os64_html_create_element(doc, OS64_HTML_NS_HTML, "body", &status);
    os64_html_hold(doc, other_body);
    check(os64_html_insert(doc, div, other_body, NULL) == OS64_HTML_OK && doc->body == body && doc->html == html,
          "a verb on the born document's tree is no landmark of the arena's");
    // The current document's html may take its own place there, and
    // another html element may take it.
    check(os64_html_replace(doc, doc->document, html, html) == OS64_HTML_OK && doc->html == html,
          "the current document's html replaces itself");
    HNode *other_html = os64_html_create_element(doc, OS64_HTML_NS_HTML, "html", &status);
    os64_html_hold(doc, other_html);
    os64_html_hold(doc, html);
    check(os64_html_replace(doc, doc->document, other_html, html) == OS64_HTML_OK && doc->html == other_html &&
              doc->body == NULL && doc->head == NULL,
          "another html in the current document is its landmark, and the landmarks under it");
    check(os64_html_replace(doc, doc->document, html, other_html) == OS64_HTML_OK && doc->html == html &&
              doc->body == body,
          "and the first put back is the landmark again");
    // A range starts at the current document.
    os64_html_range_t *r = os64_html_range_new(doc);
    const HNode *at = NULL;
    uint32_t offset = 1;
    os64_html_range_get(r, 0, &at, &offset);
    check(at == doc->document && offset == 0, "a new range starts at the current document");
    os64_html_range_free(r);
    // A fragment's nodes are the current document's.
    HNode *frag = os64_html_parse_fragment(doc, body, "<b>x</b>", 8, false, &status);
    check(frag && frag->first_child && os64_html_node_document(frag->first_child) == doc->document,
          "a fragment parsed in the arena is the current document's");
    // A document of its own's parser takes the born document, not the current one.
    status = -1;
    check(!os64_html_parser_for_document(doc, doc->document, 0, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "a made parser of the current document is refused");
    os64_html_parser_t *writer = made_parser(doc, born, 0);
    os64_html_parser_finish(writer);
    links_ok((HDoc *)doc, doc->document, 0);
    links_ok((HDoc *)doc, born, 0);
    os64_html_release(doc, el);
    os64_html_release(doc, div);
    os64_html_release(doc, other_body);
    os64_html_release(doc, body);
    os64_html_release(doc, html);
    os64_html_release(doc, other_html);
    os64_html_document_free(doc);
}

// A DISTURBED ARENA: a script built something in the frame's about:blank
// before its document arrived, so the arena is disturbed and the arrival
// is parsed on the careful path from its first node, its landmarks found
// by landmarks() and not kept by the parser. What it builds must be what a
// fresh arena builds from the same bytes, fed whole, in two halves and a
// byte at a time, with a verb on the born document between feeds.
static bool arrival_under(const HNode *n, const HNode *root)
{
    for (; n; n = n->parent)
        if (n == root)
            return true;
    return false;
}
// A verb on the born document: an element put into its body and taken out.
static void arrival_stir(os64_html_document_t *doc, HNode *born_body)
{
    int64_t status = -1;
    HNode *el = os64_html_create_element(doc, OS64_HTML_NS_HTML, "s", &status);
    os64_html_hold(doc, el);
    check(os64_html_insert(doc, born_body, el, NULL) == OS64_HTML_OK && os64_html_remove(doc, el) == OS64_HTML_OK,
          "a verb on the born document");
    os64_html_release(doc, el);
}
static void arrival_landmark_same(const HNode *got, const HNode *want, const HNode *root, const char *which,
                                  const char *markup, int mode)
{
    char *g = got ? spelled(got) : NULL, *w = want ? spelled(want) : NULL;
    check((!g && !w) || (g && w && !strcmp(g, w)), "disturbed %s (mode %d), %s: %s, fresh %s", markup, mode, which,
          g ? g : "none", w ? w : "none");
    check(!got || arrival_under(got, root), "disturbed %s (mode %d): the %s is in the arrived document", markup, mode,
          which);
    free(g);
    free(w);
}
static void t_arrival_disturbed(void)
{
    // Each page, and what its fresh tree holds that shows the parser took
    // the path the page is here for.
    static const struct {
        const char *markup, *shows;
    } pages[] = {
        // A table's foster parenting.
        {"<!doctype html><table><tr><td>a</td></tr>b<p>c</p><tr><td>d</table>e", "\"b\"<p>[\"c\"]<table>"},
        {"<!doctype html><table><b>x<tr><td>y</td></tr></b>z</table>", "<b>[\"x\"]\"z\"<table>"},
        // The adoption agency.
        {"<!doctype html><p><b>1<i>2</p>3</b>4</i>5", "<b>[<i>[\"3\"]]<i>[\"4\"]"},
        {"<!doctype html><a href=x><p>a</a>b<div><a>c<div>d</a>e</div></div>", "<a href='x'><p>[<a href='x'>"},
        {"<!doctype html><b><table><td><i>x</b>y</table>z", "<i>[\"xy\"]"},
        // A second body, and a body's own start tag after text.
        {"<!doctype html><body a=1><p>x<body b=2 a=3><p>y", "<body a='1' b='2'>"},
        {"<!doctype html>t<body c=1>u", "<body c='1'>"},
        // A frameset that replaces the body a <div> implied, and one that
        // never had one.
        {"<!doctype html><div><frameset cols=50%><frame></frameset>", "<head><frameset cols='50%'>"},
        {"<!doctype html><frameset><frame><noframes>n</noframes></frameset>", "<head><frameset>"},
        // A template.
        {"<!doctype html><template id=t><p>a<td>b</template><table><template><tr><td>c</template></table>",
         "<template id='t'>{<p>"},
        {"<!doctype html><head><template><meta></template></head><body><template>x</template>", "<template>{<meta>}"},
        // A form and its controls.
        {"<!doctype html><form id=f><input id=i><table><tr><td><input id=j></table></form><input id=k form=f>",
         "<input id='j' ^f>"},
        {"<!doctype html><table><form id=g><input id=t></form><tr><td><select id=s></select></table>",
         "<input id='t' ^g><table>[<form id='g'>"},
        // The head after it closed, and what comes after the body and html.
        {"<!doctype html><head><title>t</title></head>\n<link rel=x><body><p>a</body></html> b<!--c-->",
         "<link rel='x'>]"},
        {"<!doctype html><html lang=en><p>a</p></html><html class=h>", "<html lang='en' class='h'>"},
        // Quirks, and a page with no doctype or tags at all.
        {"<p>no doctype<table><tr><td>q</table>", "<p>[\"no doctype\"<table>"},
        {"plain", "<body>[\"plain\"]"},
        {"", "<body>]]"},
    };
    for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        const char *markup = pages[i].markup;
        size_t length = strlen(markup);
        os64_html_document_t *fresh = parse(markup);
        char *want = spelled(fresh->document);
        check(strstr(want, pages[i].shows) != NULL, "disturbed %s: a fresh arena builds %s, which shows %s", markup,
              want, pages[i].shows);
        // Mode 0 feeds whole, 1 in two halves, 2 a byte at a time; each
        // with a verb on the born document between feeds.
        for (int mode = 0; mode < 3; mode++) {
            os64_html_document_t *doc = parse("");
            HDoc *d = (HDoc *)doc;
            HNode *born = doc->document, *born_body = doc->body;
            arrival_stir(doc, born_body);
            check(d->disturbed, "disturbed %s (mode %d): the arena is disturbed before the arrival", markup, mode);
            int64_t status = -1;
            os64_html_parser_t *p = arrival(doc, "utf-8", &status);
            check(p && !os64_html_document_promote(doc, p), "disturbed %s (mode %d): arrival and promote", markup,
                  mode);
            if (!p) {
                os64_html_document_free(doc);
                continue;
            }
            arrival_stir(doc, born_body);
            if (mode == 0) {
                check(!os64_html_parser_feed(p, markup, length), "disturbed %s: fed whole", markup);
            } else if (mode == 1) {
                check(!os64_html_parser_feed(p, markup, length / 2), "disturbed %s: the first half", markup);
                arrival_stir(doc, born_body);
                check(!os64_html_parser_feed(p, markup + length / 2, length - length / 2),
                      "disturbed %s: the second half", markup);
            } else {
                for (size_t at = 0; at < length; at++) {
                    check(!os64_html_parser_feed(p, markup + at, 1), "disturbed %s: byte %zu", markup, at);
                    if (at % 5 == 4)
                        arrival_stir(doc, born_body);
                }
            }
            arrival_stir(doc, born_body);
            check(os64_html_parser_finish(p) == doc, "disturbed %s (mode %d): finished", markup, mode);
            char *got = spelled(doc->document);
            check(!strcmp(got, want), "disturbed %s (mode %d), the tree:\n   got   %s\n   fresh %s", markup, mode, got,
                  want);
            free(got);
            arrival_landmark_same(doc->html, fresh->html, doc->document, "html", markup, mode);
            arrival_landmark_same(doc->head, fresh->head, doc->document, "head", markup, mode);
            arrival_landmark_same(doc->body, fresh->body, doc->document, "body", markup, mode);
            check(doc->quirks == fresh->quirks, "disturbed %s (mode %d): quirks %d, fresh %d", markup, mode,
                  (int)doc->quirks, (int)fresh->quirks);
            expect_tree(born, "#document[<html>[<head><body>]]", "disturbed: the born document is as the verbs left it");
            links_ok(d, doc->document, 0);
            links_ok(d, born, 0);
            os64_html_document_free(doc);
        }
        free(want);
        os64_html_document_free(fresh);
    }
}

static void t_arrival_out_of_memory(void)
{
    for (size_t at = 1;; at++) {
        size_t live_before = live;
        os64_html_document_t *doc = parse("");
        HDoc *d = (HDoc *)doc;
        ArenaRead before = arena_read(doc);
        fail_at = allocations + at;
        int64_t status = OS64_HTML_OK;
        os64_html_parser_t *p = arrival(doc, "utf-8", &status);
        int64_t promoted = p ? os64_html_document_promote(doc, p) : status;
        const char *page = "<!doctype html><body><p>one<p>two";
        int64_t fed = p ? os64_html_parser_feed(p, page, strlen(page)) : status;
        bool failed = fail_at <= allocations;
        fail_at = 0;
        check(p || status == OS64_HTML_NO_MEMORY, "a refused arrival says why (%lld)", (long long)status);
        check(!p || promoted == OS64_HTML_OK, "the promote allocates nothing and is taken");
        check(!p || fed == OS64_HTML_OK || fed == OS64_HTML_NO_MEMORY, "a feed refused for memory says so (%lld)",
              (long long)fed);
        if (p)
            os64_html_parser_finish(p);
        else
            check(arena_same(before, arena_read(doc)), "a refused arrival leaves the arena as it read at %zu", at);
        check(d->writers == 0 && d->arrival == NULL && d->parser == NULL, "every parser released at %zu", at);
        links_ok(d, doc->document, 0);
        os64_html_document_free(doc);
        check(live == live_before, "nothing leaks with allocation %zu failed (%zu live, %zu before)", at, live,
              live_before);
        if (!failed)
            break;
        if (at > 5000) {
            check(false, "the arrival path never stopped allocating");
            break;
        }
    }
}

// An arrival takes its declarative policy from `options` as the page
// parser does: a template with a mode makes its host's root.
static void t_arrival_declarative(void)
{
    static const char markup[] = "<!doctype html><div id=h><template shadowrootmode=open><p>x</p></template></div>";
    os64_html_declarative_t policy = {NULL, NULL};
    for (int with = 0; with < 2; with++) {
        os64_html_document_t *doc = parse("");
        os64_html_options_t opt = os64_html_options_default();
        opt.charset = "utf-8";
        opt.declarative = with ? &policy : NULL;
        int64_t status = -1;
        os64_html_parser_t *p = os64_html_parser_for_arrival(doc, &opt, &status);
        check(p && !os64_html_document_promote(doc, p), "declarative %d: arrival and promote", with);
        check(!os64_html_parser_feed(p, markup, strlen(markup)), "declarative %d: fed", with);
        os64_html_parser_finish(p);
        HNode *host = doc->body ? doc->body->first_child : NULL;
        if (with) {
            check(host && host->shadow_root && !host->first_child && host->shadow_root->first_child &&
                      !strcmp(host->shadow_root->first_child->name, "p"),
                  "with the policy the arrival made the host's root, its p inside");
            os64_html_census_t c;
            os64_html_census(doc, &c);
            check(c.templates_kept == 0 && c.nodes.unattached == 0, "and freed the template (%zu unattached)",
                  c.nodes.unattached);
        } else {
            check(host && !host->shadow_root && host->first_child && !strcmp(host->first_child->name, "template"),
                  "without it the template is an ordinary one");
        }
        os64_html_document_free(doc);
    }
}

// An iframe srcdoc document is in no quirks mode whatever its doctype asks,
// and needs none (HTML § 13.2.6.4.1): the page parser and an arrival both
// take the flag from `options`.
static void t_arrival_srcdoc(void)
{
    static const struct {
        const char *markup;
        os64_html_quirks_t plain;
        bool missing; // a plain parse reports missing-doctype
    } cases[] = {
        {"<p>x", OS64_HTML_QUIRKS, true},
        {"<!doctype html><p>x", OS64_HTML_NO_QUIRKS, false},
        {"<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\"><p>x", OS64_HTML_QUIRKS, false},
        {"<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.0 Transitional//EN\" \"x\"><p>x", OS64_HTML_LIMITED_QUIRKS,
         false},
        {"<!doctype frameset><p>x", OS64_HTML_QUIRKS, false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        for (int srcdoc = 0; srcdoc < 2; srcdoc++)
            for (int arrived = 0; arrived < 2; arrived++) {
                os64_html_options_t opt = os64_html_options_default();
                opt.charset = "utf-8";
                opt.srcdoc = srcdoc;
                os64_html_document_t *doc = NULL, *arena = NULL;
                if (arrived) {
                    arena = parse("");
                    int64_t status = -1;
                    os64_html_parser_t *p = os64_html_parser_for_arrival(arena, &opt, &status);
                    if (p && !os64_html_document_promote(arena, p)) {
                        os64_html_parser_feed(p, cases[i].markup, strlen(cases[i].markup));
                        os64_html_parser_finish(p);
                        doc = arena;
                    }
                } else {
                    doc = parse_with(cases[i].markup, &opt);
                }
                bool missing = false;
                for (size_t e = 0; doc && e < doc->parse_errors && e < 16; e++)
                    missing |= !strcmp(doc->first_errors[e].name, "missing-doctype");
                os64_html_quirks_t want = srcdoc ? OS64_HTML_NO_QUIRKS : cases[i].plain;
                check(doc && doc->quirks == want && missing == (cases[i].missing && !srcdoc),
                      "srcdoc %d, %s, case %zu: mode %d, missing-doctype %d", srcdoc,
                      arrived ? "arrived" : "page parser", i, doc ? (int)doc->quirks : -1, missing);
                if (arena)
                    os64_html_document_free(arena);
                else if (doc)
                    os64_html_document_free(doc);
            }
}

// The container's encoding (os64_html_options_t.inherited_charset) is taken
// by an arrival as by the page parser: an unlabelled document's C3 A9 is one
// character under a UTF-8 container and two under windows-1252, and a
// <meta> still outranks it. The reopen's row is test_html_reopen.inc's.
static void t_arrival_inherited(void)
{
    static const struct {
        const char *markup, *inherited, *want;
        size_t text;
    } cases[] = {
        {"<p id=t>\xc3\xa9", "utf-8", "utf-8", 2},
        {"<p id=t>\xc3\xa9", "windows-1252", "windows-1252", 4},
        {"<meta charset=windows-1252><p id=t>\xc3\xa9", "utf-8", "windows-1252", 4},
        {"<p id=t>\xc3\xa9", NULL, "windows-1252", 4},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        for (int arrived = 0; arrived < 2; arrived++) {
            os64_html_options_t opt = os64_html_options_default();
            opt.inherited_charset = cases[i].inherited;
            os64_html_document_t *doc = NULL;
            int64_t status = -1;
            os64_html_parser_t *p = NULL;
            if (arrived) {
                doc = parse("");
                p = os64_html_parser_for_arrival(doc, &opt, &status);
                if (p && os64_html_document_promote(doc, p)) {
                    os64_html_parser_destroy(p);
                    p = NULL;
                }
            } else {
                p = os64_html_parser_new(&opt);
            }
            if (p) {
                os64_html_parser_feed(p, cases[i].markup, strlen(cases[i].markup));
                os64_html_document_t *done = os64_html_parser_finish(p);
                if (!arrived)
                    doc = done;
            }
            HNode *t = doc ? by_id(doc->document, "t") : NULL;
            size_t got = t && t->first_child ? strlen(t->first_child->text) : 0;
            check(doc && doc->charset && !strcmp(doc->charset, cases[i].want) && got == cases[i].text,
                  "%s, inherited %s, case %zu: charset %s, %zu text bytes", arrived ? "arrived" : "page parser",
                  cases[i].inherited ? cases[i].inherited : "(none)", i, doc && doc->charset ? doc->charset : "(none)",
                  got);
            if (doc)
                os64_html_document_free(doc);
        }
}

static void t_arrival(void)
{
    t_arrival_inherited();
    t_arrival_construction();
    t_arrival_refused_promotes();
    t_arrival_promote();
    t_arrival_declarative();
    t_arrival_srcdoc();
    t_arrival_two_documents();
    t_arrival_disturbed();
    t_arrival_out_of_memory();
}
