// test_html_reopen.inc — a reopen: document.open() on a window's document
// after its parse builds that document again, in the same node, on the
// host under the sanitizers. Included by test_html_dom_host.c (after
// test_html_arrival.inc, whose ArenaRead it uses), whose allocator counts
// and fails allocations.
//
// What each case pins (html.h, "A REOPEN"):
//   - construction writes no status and links nothing, beside an open page
//     parser too; an abandon, a destroy or a finish before the promote
//     gives back what it took and leaves the document, the live one, where
//     it is;
//   - the constructor's refusals and the promote's, the arena's own parser
//     still open and an element left by the emptying among them;
//   - while reopening the verbs let the document's element go, the
//     landmarks name the parser's html, and a release before the promote
//     seats that html in a document left with none;
//   - the promote keeps the Document node and the charsets, writes no mode
//     on the node, resets the rest of the status, and moves the version;
//   - append, write, resume and end in each state, a script stopping the
//     parse as it stops the page parser's, text appended while it waits,
//     and an append refused while the script runs;
//   - appended text cut anywhere builds what the page parser builds, and so
//     does a `max_bytes` cut at every length;
//   - a late meta is inert, the mode is the parse's own, nodes that are no
//     element left by an emptying bind the parse, an element adopted away
//     refuses the append and
//     the end, two reopens in a row, and every allocation failed in turn.

static os64_html_parser_t *reopen_parser(os64_html_document_t *doc, bool scripting, int64_t *status)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.scripting = scripting;
    return os64_html_parser_for_reopen(doc, &opt, status);
}
static int64_t reopen_append(os64_html_parser_t *p, const char *text)
{
    return os64_html_parser_append(p, text, strlen(text));
}
// The host's half of document.open(): every child of the document removed
// with the verbs.
static void reopen_empty(os64_html_document_t *doc)
{
    while (doc->document->first_child) {
        int64_t removed = os64_html_remove(doc, doc->document->first_child);
        check(removed == OS64_HTML_OK, "the emptying removes a child of the document (%lld)", (long long)removed);
        if (removed)
            break;
    }
}
// A reopen made, the document emptied and the reopen promoted, in an arena
// whose own parse is over.
static os64_html_parser_t *reopened(os64_html_document_t *doc, bool scripting)
{
    int64_t status = -1;
    os64_html_parser_t *p = reopen_parser(doc, scripting, &status);
    check(p && status == OS64_HTML_OK, "a reopen parser is made (%lld)", (long long)status);
    if (!p)
        return NULL;
    reopen_empty(doc);
    int64_t promoted = os64_html_document_promote(doc, p);
    check(promoted == OS64_HTML_OK, "the reopen is promoted (%lld)", (long long)promoted);
    return p;
}

static void t_reopen_construction(void)
{
    os64_html_document_t *doc = parse("<!doctype html><p id=a>x");
    HDoc *d = (HDoc *)doc;
    char *tree = spelled(doc->document);
    ArenaRead before = arena_read(doc);
    uint64_t version = os64_html_version(doc);
    int64_t status = -1;
    os64_html_parser_t *p = reopen_parser(doc, false, &status);
    check(p && status == OS64_HTML_OK, "a reopen parser is made (%lld)", (long long)status);
    check(status_same(before, arena_read(doc)), "construction writes no status: the arena reads as it did");
    check(os64_html_parser_status(p) != doc, "the reopen's status is a block of its own");
    check(d->writers == 1 && d->arrival == p && d->parser == NULL, "the reopen is a writer and the arena's arrival");
    check(os64_html_version(doc) == version, "construction moves no version");
    char *now = spelled(doc->document);
    check(!strcmp(tree, now), "construction links nothing: %s", now);
    free(now);
    // A second while one is unpromoted, an arrival beside it, and the rest.
    status = -1;
    check(!reopen_parser(doc, false, &status) && status == OS64_HTML_BAD_ARGUMENT, "a second reopen is refused");
    status = -1;
    check(!os64_html_parser_for_arrival(doc, NULL, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "an arrival beside a reopen is refused");
    status = -1;
    check(!os64_html_parser_for_reopen(NULL, NULL, &status) && status == OS64_HTML_BAD_ARGUMENT, "no arena is refused");
    // Before the promote: no input of any kind, and nothing refused for it.
    check(reopen_append(p, "<p>early") == OS64_HTML_BAD_ARGUMENT, "an append before the promote is refused");
    check(os64_html_parser_end(p) == OS64_HTML_BAD_ARGUMENT, "an end before the promote is refused");
    check(os64_html_parser_feed(p, "<p>", 3) == OS64_HTML_BAD_ARGUMENT, "a feed is refused");
    check(os64_html_parser_write(p, "<p>", 3) == OS64_HTML_BAD_ARGUMENT, "a write with no script is refused");
    check(os64_html_parser_status(p)->refusal == OS64_HTML_OK && os64_html_parser_status(p)->input_bytes == 0,
          "and none of them refused the parse or took input");
    check(os64_html_document_may_promote(doc, p) == OS64_HTML_BAD_ARGUMENT,
          "it may not be promoted while the document keeps its element");
    // Abandoned before the promote: everything it took is given back, and
    // the document is the arena's still.
    check(os64_html_parser_abandon(p) == doc, "abandon answers the arena");
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL && d->parser == NULL,
          "an abandon before the promote leaves the arena as it read, its accounting too");
    now = spelled(doc->document);
    check(!strcmp(tree, now), "and the document as it was: %s", now);
    free(now);
    links_ok(d, doc->document, 0);
    // The arenas this driver cannot build, stood in for by their marks.
    d->pub.is_xml = true;
    status = -1;
    check(!reopen_parser(doc, false, &status) && status == OS64_HTML_BAD_ARGUMENT, "an XML arena is refused");
    d->pub.is_xml = false;
    d->node_document = doc->document;
    status = -1;
    check(!reopen_parser(doc, false, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "a fragment's staging arena is refused");
    d->node_document = NULL;
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL,
          "a refused reopen changes nothing");
    // Destroying it is abandoning it, and so is finishing it: it parses
    // nothing into the live document, which moves no version.
    p = reopen_parser(doc, false, &status);
    os64_html_parser_destroy(p);
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL,
          "a destroy before the promote is an abandon");
    p = reopen_parser(doc, false, &status);
    check(os64_html_parser_finish(p) == doc, "finish answers the arena");
    check(arena_same(before, arena_read(doc)) && d->writers == 0 && d->arrival == NULL &&
              os64_html_version(doc) == version,
          "a finish before the promote is an abandon: nothing parsed, no version moved");
    now = spelled(doc->document);
    check(!strcmp(tree, now), "and the document has its one html: %s", now);
    free(now);
    // A made writer beside the reopen blocks nothing.
    p = reopen_parser(doc, false, &status);
    HNode *made = made_document(doc);
    os64_html_parser_t *writer = made_parser(doc, made, 0);
    reopen_empty(doc);
    check(d->writers == 2 && os64_html_document_may_promote(doc, p) == OS64_HTML_OK,
          "a made writer beside the reopen blocks nothing");
    os64_html_parser_finish(writer);
    // Finished before the promote from the emptied document: its html is
    // seated, as an abandon seats it, with nothing parsed under it.
    HNode *own = p->html;
    os64_html_parser_finish(p);
    expect_tree(doc->document, "#document[<html>]", "a finish before the promote seats the reopen's html, empty");
    check(doc->html == own && own->parent == doc->document && d->arrival == NULL, "and it is the arena's html");
    links_ok(d, doc->document, 0);
    free(tree);
    os64_html_document_free(doc);

    // The arena's own parser still open: the reopen is made beside it,
    // changes nothing of its parse, and is not promoted until it is closed.
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    for (int promote = 0; promote < 2; promote++) {
        os64_html_parser_t *page = os64_html_parser_new(&opt);
        doc = os64_html_parser_document(page);
        check(!os64_html_parser_feed(page, "<p>open", 7), "a page parse is under way");
        status = -1;
        p = reopen_parser(doc, false, &status);
        check(p && status == OS64_HTML_OK, "a reopen is made beside an open page parser");
        check(os64_html_document_may_promote(doc, p) == OS64_HTML_BAD_ARGUMENT &&
                  os64_html_document_promote(doc, p) == OS64_HTML_BAD_ARGUMENT,
              "it is not promoted while the arena's own parser is open");
        check(!os64_html_parser_feed(page, " still", 6), "the page parse goes on");
        check(os64_html_parser_finish(page) == doc, "the page parser finishes");
        expect_tree(doc->body, "<body>[<p>[\"open still\"]]", "the page parse is the page's");
        if (promote) {
            reopen_empty(doc);
            check(os64_html_document_promote(doc, p) == OS64_HTML_OK, "promoted once the page parser is gone");
            check(reopen_append(p, "<p>new") == OS64_HTML_OK, "the reopen parses");
            os64_html_parser_finish(p);
            expect_tree(doc->document, "#document[<html>[<head><body>[<p>[\"new\"]]]]", "the reopened tree");
        } else {
            os64_html_parser_abandon(p);
            expect_tree(doc->body, "<body>[<p>[\"open still\"]]", "an abandoned reopen left the page");
        }
        links_ok((HDoc *)doc, doc->document, 0);
        os64_html_document_free(doc);
    }
}

// While reopening the document's element may go; without a reopen it may
// not. A release before the promote leaves a document with an element.
static void t_reopen_emptying(void)
{
    os64_html_document_t *doc = parse("<!doctype html><title>t</title><p>x");
    HDoc *d = (HDoc *)doc;
    HNode *html = doc->html;
    check(os64_html_remove(doc, html) == OS64_HTML_ROOT_REQUIRED, "with no reopen the html element stays");
    int64_t status = -1;
    os64_html_parser_t *p = reopen_parser(doc, false, &status);
    os64_html_hold(doc, html);
    check(os64_html_remove(doc, html) == OS64_HTML_OK, "while reopening the html element may be removed");
    check(doc->html == p->html && !doc->html->parent && doc->head == NULL && doc->body == NULL,
          "the landmarks name the reopen's own html, unlinked, and no head or body");
    HNode *div = os64_html_create_element(doc, OS64_HTML_NS_HTML, "div", &status);
    os64_html_hold(doc, div);
    check(os64_html_insert(doc, doc->document, div, NULL) == OS64_HTML_ROOT_REQUIRED,
          "an element put under the document is still an html one");
    check(os64_html_insert(doc, doc->document, html, NULL) == OS64_HTML_OK && doc->html == html && doc->body,
          "an html put back is the landmark again");
    check(os64_html_replace(doc, doc->document, div, html) == OS64_HTML_ROOT_REQUIRED,
          "nor may another element replace it");
    HNode *comment = os64_html_create_comment(doc, "c", 1, &status);
    os64_html_hold(doc, comment);
    check(comment && os64_html_replace(doc, doc->document, comment, html) == OS64_HTML_OK && doc->html == p->html,
          "replaced by a node that is no element, it is gone too");
    check(os64_html_insert(doc, doc->document, html, NULL) == OS64_HTML_OK && doc->html == html,
          "and put back");
    HNode *made = made_document(doc);
    check(os64_html_may_adopt(doc, made, html) == OS64_HTML_OK, "the document's element may be adopted away");
    check(os64_html_insert(doc, made, html, NULL) == OS64_HTML_OK && doc->html == p->html,
          "moved into another document of the arena, it is gone");
    reopen_empty(doc);
    check(doc->document->first_child == NULL && doc->html == p->html, "the document is empty");
    // Released before the promote: its html is seated, and is the arena's.
    os64_html_parser_abandon(p);
    expect_tree(doc->document, "#document[<html>]", "an abandon seats the reopen's html in the empty document");
    check(doc->html && doc->html->parent == doc->document && d->arrival == NULL && d->writers == 0,
          "and it is the arena's html");
    check(os64_html_remove(doc, doc->html) == OS64_HTML_ROOT_REQUIRED, "with the reopen gone, the html stays");
    links_ok(d, doc->document, 0);
    os64_html_release(doc, html);
    os64_html_release(doc, div);
    os64_html_release(doc, comment);
    os64_html_document_free(doc);

    // A reopen of a document that is no longer the arena's embedded one (an
    // arrival's, promoted): abandoned unemptied, the document is untouched.
    doc = parse("");
    d = (HDoc *)doc;
    p = os64_html_parser_for_arrival(doc, NULL, &status);
    check(!os64_html_document_promote(doc, p), "an arrival promoted");
    check(!os64_html_parser_feed(p, "<p id=k>kept", 12), "fed");
    os64_html_parser_finish(p);
    HNode *document = doc->document;
    p = reopen_parser(doc, false, &status);
    os64_html_parser_abandon(p);
    check(doc->document == document && document->first_child, "the arrival's document is still the arena's");
    expect_tree(doc->body, "<body>[<p id='k'>[\"kept\"]]", "and whole after an abandoned reopen");
    HNode *more = os64_html_create_element(doc, OS64_HTML_NS_HTML, "i", &status);
    check(more && !os64_html_insert(doc, doc->body, more, NULL), "and the verbs still build it");
    links_ok(d, doc->document, 0);
    os64_html_document_free(doc);
}

static void t_reopen_promote(void)
{
    // A quirks page: the node's mode is never written, and the status reset.
    os64_html_document_t *doc = parse("<p>no doctype");
    HDoc *d = (HDoc *)doc;
    HNode *document = doc->document;
    check(doc->quirks == OS64_HTML_QUIRKS && document->quirks == 0, "a quirks page, its node's mode unwritten");
    static const char charset[] = "windows-1252", unsupported[] = "x-unsupported", late[] = "iso-8859-2",
                      name[] = "an-error";
    d->pub.charset = charset;
    d->pub.charset_unsupported = unsupported;
    d->pub.charset_late_meta = late;
    d->pub.refusal = OS64_HTML_TOO_LARGE;
    d->pub.truncated = true;
    d->pub.input_bytes = 7;
    d->pub.work = 7;
    d->pub.parse_errors = 7;
    d->pub.first_errors[0] = (os64_html_parse_error_t){3, name};
    os64_html_reader_t *reader = os64_html_reader_new(doc, os64_html_version(doc));
    int64_t status = -1;
    os64_html_parser_t *p = reopen_parser(doc, false, &status);
    reopen_empty(doc);
    uint64_t version = os64_html_version(doc), placed = os64_html_iframe_placed(doc);
    size_t bytes = doc->arena_bytes;
    check(os64_html_document_promote(doc, p) == OS64_HTML_OK, "the promote");
    check(doc->arena_bytes < bytes, "the promote gives back the reopen's status block");
    check(doc->document == document && doc->html == p->html && !doc->html->parent && !doc->head && !doc->body,
          "the same Document node, the reopen's html reserved, no head or body yet");
    check(document->quirks == 0, "the promote writes no mode on the node");
    check(doc->quirks == OS64_HTML_NO_QUIRKS && doc->refusal == OS64_HTML_OK && !doc->truncated &&
              doc->input_bytes == 0 && doc->work == 0 && doc->parse_errors == 0 &&
              doc->first_errors[0].byte_offset == 0 && doc->first_errors[0].name == NULL,
          "the parse status is the reopen's: mode, refusal, cut, input, work, errors");
    check(doc->charset == charset && doc->charset_unsupported == unsupported && doc->charset_late_meta == late,
          "the charsets stay the arena's");
    check(os64_html_parser_status(p) == doc && d->parser == p && d->arrival == NULL && d->writers == 0,
          "the parser is the arena's");
    check(os64_html_version(doc) > version && os64_html_iframe_placed(doc) > placed,
          "the version and the placement stamp moved");
    const os64_html_change_entry_t *changes = NULL;
    check(os64_html_changes(reader, &changes) == -1, "a reader answers -1 after the promote");
    os64_html_reader_free(reader);
    check(os64_html_document_promote(doc, p) == OS64_HTML_BAD_ARGUMENT, "a promoted reopen is promoted once");
    check(os64_html_parser_feed(p, "<p>", 3) == OS64_HTML_BAD_ARGUMENT, "a promoted reopen is fed nothing");
    // Its own parse: a doctype's mode, its input counted from zero.
    const char *markup = "<!doctype html><title>t</title><p id=a>\xc3\xa9";
    check(reopen_append(p, markup) == OS64_HTML_OK, "the reopen parses");
    check(os64_html_parser_finish(p) == doc && d->parser == NULL, "finish answers the arena");
    check(doc->quirks == OS64_HTML_NO_QUIRKS && doc->input_bytes == strlen(markup) && document->quirks == 0,
          "its doctype's mode, its input, the node's mode still unwritten");
    expect_tree(doc->document, "#document[<!html><html>[<head>[<title>[\"t\"]]<body>[<p id='a'>[\"\xc3\xa9\"]]]]",
                "the reopened tree");
    links_ok(d, doc->document, 0);
    os64_html_document_free(doc);

    // A no-quirks page reopened with no doctype: quirks from the first token.
    doc = parse("<!doctype html><p>x");
    p = reopened(doc, false);
    check(doc->quirks == OS64_HTML_NO_QUIRKS, "no-quirks before the first token");
    check(reopen_append(p, "<p>y") == OS64_HTML_OK && doc->quirks == OS64_HTML_QUIRKS,
          "quirks once the first token is no doctype");
    os64_html_parser_finish(p);
    os64_html_document_free(doc);

    // A promoted reopen abandoned before any input seats its html, which
    // the landmarks name, linked.
    doc = parse("<p>x");
    p = reopened(doc, false);
    HNode *seated = p->html;
    os64_html_parser_abandon(p);
    expect_tree(doc->document, "#document[<html>]", "a promoted reopen's release seats the html it reserved");
    check(doc->html == seated && seated->parent == doc->document && !doc->head && !doc->body,
          "the landmarks name the seated html, linked, and no head or body");
    links_ok((HDoc *)doc, doc->document, 0);
    os64_html_document_free(doc);

    // A late meta is inert: written text has no encoding to change.
    doc = parse("");
    p = reopened(doc, false);
    char text[1200];
    memset(text, 'a', sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    check(reopen_append(p, "<p>") == OS64_HTML_OK && reopen_append(p, text) == OS64_HTML_OK &&
              reopen_append(p, "<meta charset=windows-1252>") == OS64_HTML_OK,
          "a meta past the first kilobyte");
    os64_html_parser_finish(p);
    check(doc->charset_late_meta == NULL, "the late meta changed nothing");
    os64_html_document_free(doc);

    // An emptying that left the element: the promote is refused and
    // changes nothing, and the reopen, abandoned, leaves the document as
    // far as the emptying got, its landmarks those of its element.
    doc = parse("<!doctype html><p>old");
    d = (HDoc *)doc;
    check(!d->disturbed, "a plain parse leaves the arena undisturbed");
    HNode *old_html = doc->html, *old_head = doc->head, *old_body = doc->body;
    p = reopen_parser(doc, false, &status);
    check(os64_html_remove(doc, doc->document->first_child) == OS64_HTML_OK, "the doctype removed, the html left");
    version = os64_html_version(doc);
    check(os64_html_document_may_promote(doc, p) == OS64_HTML_BAD_ARGUMENT &&
              os64_html_document_promote(doc, p) == OS64_HTML_BAD_ARGUMENT,
          "a document that keeps its element is refused the promote");
    check(d->arrival == p && d->parser == NULL && os64_html_version(doc) == version &&
              os64_html_parser_status(p) != doc,
          "the refused promote changed nothing: the reopen unpromoted, no version moved");
    check(doc->html == old_html && doc->head == old_head && doc->body == old_body,
          "the landmarks are the element's left");
    os64_html_parser_abandon(p);
    expect_tree(doc->document, "#document[<html>[<head><body>[<p>[\"old\"]]]]",
                "abandoned, the reopen leaves the document as far as the emptying got");
    check(doc->html == old_html && doc->head == old_head && doc->body == old_body && d->arrival == NULL &&
              d->writers == 0,
          "and its landmarks, with no reopen left");
    links_ok(d, doc->document, 0);
    os64_html_document_free(doc);

    // Children left that are no element do not refuse the promote, and
    // bind the parse: what it links under the document goes after them,
    // and no second doctype.
    doc = parse("<!doctype html><!--c--><p>old");
    d = (HDoc *)doc;
    p = reopen_parser(doc, false, &status);
    check(os64_html_remove(doc, doc->html) == OS64_HTML_OK, "the html removed, the doctype and comment left");
    check(os64_html_document_promote(doc, p) == OS64_HTML_OK, "promoted with no element left");
    check(reopen_append(p, "<!doctype html><!--n--><div>new") == OS64_HTML_OK, "the reopen parses");
    os64_html_parser_finish(p);
    expect_tree(doc->document, "#document[<!html><!--c--><!--n--><html>[<head><body>[<div>[\"new\"]]]]",
                "the parse's nodes after what was left, no second doctype");
    check(doc->html == doc->document->last_child && doc->body && doc->body->parent == doc->html,
          "the landmarks are the new parse's");
    links_ok(d, doc->document, 0);
    os64_html_document_free(doc);
}

// A script stops the reopen's parse as it stops the page parser's, and the
// same calls on both build the same tree.
static void t_reopen_scripts(void)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    opt.scripting = true;
    os64_html_parser_t *page = os64_html_parser_new(&opt);
    os64_html_document_t *doc = parse("<p>old");
    os64_html_parser_t *p = reopened(doc, true);
    // The page parser parses nothing before its sniff window is full, so a
    // comment longer than the window comes first, for both.
    static char first[1200 + 64];
    memset(first, 0, sizeof(first));
    memcpy(first, "<!--", 4);
    memset(first + 4, 'c', 1100);
    strcat(first, "--><p>a<script>s1</script><p>b");
    const char *later = "<p>c", *w1 = "<i>w</i><script>s2</script><b>z</b>", *w2 = "<u>n</u>";
    check(os64_html_parser_feed(page, first, strlen(first)) == OS64_HTML_SCRIPT, "the page stops at s1");
    check(reopen_append(p, first) == OS64_HTML_SCRIPT, "the reopen stops at s1");
    HNode *s1 = os64_html_parser_script(p);
    check(s1 && s1->tag == OS64_HTML_TAG_SCRIPT, "its stop is the script");
    check(os64_html_parser_feed(page, later, strlen(later)) == OS64_HTML_SCRIPT, "the page holds what follows");
    check(reopen_append(p, later) == OS64_HTML_SCRIPT && os64_html_parser_script(p) == s1,
          "text appended while stopped waits behind the script");
    check(os64_html_parser_write(page, w1, strlen(w1)) == OS64_HTML_SCRIPT, "the page's s1 writes, stopping at s2");
    check(os64_html_parser_write(p, w1, strlen(w1)) == OS64_HTML_SCRIPT, "the reopen's s1 writes, stopping at s2");
    check(reopen_append(p, "<s>x") == OS64_HTML_BAD_ARGUMENT, "an append while the script runs is refused");
    check(os64_html_parser_status(p)->refusal == OS64_HTML_OK, "and refuses nothing");
    check(os64_html_parser_resume(page) == OS64_HTML_SCRIPT, "the page's next stop is s2");
    check(os64_html_parser_resume(p) == OS64_HTML_SCRIPT, "the reopen's next stop is s2");
    HNode *s2 = os64_html_parser_script(p);
    check(s2 && s2 != s1 && s2->tag == OS64_HTML_TAG_SCRIPT, "a second script");
    check(os64_html_parser_write(page, w2, strlen(w2)) == OS64_HTML_SCRIPT, "the page's s2 writes");
    check(os64_html_parser_write(p, w2, strlen(w2)) == OS64_HTML_SCRIPT, "the reopen's s2 writes");
    check(os64_html_parser_resume(page) == OS64_HTML_OK && os64_html_parser_resume(p) == OS64_HTML_OK,
          "both parse on to the end of what they have");
    check(os64_html_parser_end(page) == OS64_HTML_OK && os64_html_parser_end(p) == OS64_HTML_OK, "both end");
    os64_html_document_t *paged = os64_html_parser_finish(page);
    os64_html_parser_finish(p);
    char *want = paged ? spelled(paged->document) : NULL, *got = spelled(doc->document);
    const char *w = want ? want : "none", *g = got ? got : "none";
    check(!strcmp(g, w), "the reopen built the page's tree:\n   got  %s\n   page %s", g, w);
    check(strstr(g, "<i>[\"w\"]<script>[\"s2\"]<u>[\"n\"]<b>[\"z\"]]<p>[\"b\"]<p>[\"c\"]") != NULL,
          "written text went in at each insertion point: %s", g);
    free(want);
    free(got);
    links_ok((HDoc *)doc, doc->document, 0);
    os64_html_document_free(paged);
    os64_html_document_free(doc);

    // Scripting off: no stop, a noscript is markup.
    doc = parse("");
    p = reopened(doc, false);
    check(reopen_append(p, "<body><noscript><p>n</noscript><script>s</script>") == OS64_HTML_OK &&
              !os64_html_parser_script(p),
          "scripting off never stops");
    os64_html_parser_finish(p);
    check(doc->body && doc->body->first_child && doc->body->first_child->tag == OS64_HTML_TAG_NOSCRIPT &&
              doc->body->first_child->first_child && doc->body->first_child->first_child->kind == OS64_HTML_ELEMENT,
          "the noscript holds markup");
    os64_html_document_free(doc);
}

// `end`, by state: not stopped, stopped and waiting, stopped and running.
static void t_reopen_end(void)
{
    os64_html_document_t *doc = parse("");
    os64_html_parser_t *p = reopened(doc, true);
    check(reopen_append(p, "<p>a") == OS64_HTML_OK && os64_html_parser_end(p) == OS64_HTML_OK,
          "not stopped: the end parses to the end");
    check(os64_html_parser_end(p) == OS64_HTML_OK, "a second end changes nothing");
    check(reopen_append(p, "<p>b") == OS64_HTML_BAD_ARGUMENT, "nothing is appended after the end");
    os64_html_parser_finish(p);
    expect_tree(doc->body, "<body>[<p>[\"a\"]]", "ended where the end was");
    os64_html_document_free(doc);

    doc = parse("");
    p = reopened(doc, true);
    check(reopen_append(p, "<script>x</script>tail") == OS64_HTML_SCRIPT, "stopped");
    check(os64_html_parser_end(p) == OS64_HTML_SCRIPT && os64_html_parser_script(p), "the end waits behind the stop");
    check(os64_html_parser_resume(p) == OS64_HTML_OK, "and is reached after the resume");
    os64_html_parser_finish(p);
    expect_tree(doc->body, "<body>[\"tail\"]", "the text behind the stop was parsed before the end");
    os64_html_document_free(doc);

    doc = parse("");
    p = reopened(doc, true);
    check(reopen_append(p, "<script>x</script>tail") == OS64_HTML_SCRIPT, "stopped");
    check(os64_html_parser_write(p, "w", 1) == OS64_HTML_SCRIPT, "the script runs and writes");
    check(os64_html_parser_end(p) == OS64_HTML_SCRIPT, "an end while it runs is recorded");
    check(os64_html_parser_write(p, "v", 1) == OS64_HTML_SCRIPT, "and a write after it still goes in before the end");
    check(os64_html_parser_resume(p) == OS64_HTML_OK, "the end is reached after the resume");
    os64_html_parser_finish(p);
    expect_tree(doc->body, "<body>[\"wvtail\"]", "what was written went in before the rest");
    os64_html_document_free(doc);
}

// Appended text cut anywhere, and a byte at a time, builds what the page
// parser builds from the whole.
static void t_reopen_cuts(void)
{
    static const char *const pages[] = {
        "<!doctype html><html lang=en><head><title>T</title></head><body><p class=a>one<b>two<i>three</b>four</i>"
        "<table><tr><td>c</table>tail<!--x--></body></html>",
        "<p>no doctype<table>x<tr><td>q</table><select><option>a<option>b</select>",
        "<!doctype html><template><td>a</template><form id=f><input></form>&amp;&lt;&#x41;&notin; ok \xc3\xa9!",
        "plain text & more",
    };
    for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
        const char *markup = pages[i];
        size_t length = strlen(markup);
        os64_html_document_t *fresh = parse(markup);
        char *want = spelled(fresh->document);
        for (size_t cut = 0; cut <= length + 1; cut++) {
            bool bytewise = cut == length + 1;
            if (!bytewise && cut < length && ((unsigned char)markup[cut] & 0xc0) == 0x80)
                continue;
            os64_html_document_t *doc = parse("<p>old");
            os64_html_parser_t *p = reopened(doc, false);
            if (!p) {
                os64_html_document_free(doc);
                continue;
            }
            if (bytewise) {
                for (size_t at = 0; at < length;) {
                    size_t n = 1;
                    while (at + n < length && ((unsigned char)markup[at + n] & 0xc0) == 0x80)
                        n++;
                    check(os64_html_parser_append(p, markup + at, n) == OS64_HTML_OK, "page %zu: a character at %zu", i,
                          at);
                    at += n;
                }
            } else {
                check(os64_html_parser_append(p, markup, cut) == OS64_HTML_OK &&
                          os64_html_parser_append(p, markup + cut, length - cut) == OS64_HTML_OK,
                      "page %zu: cut at %zu", i, cut);
            }
            os64_html_parser_finish(p);
            char *got = spelled(doc->document);
            check(!strcmp(got, want), "page %zu, cut %zu%s:\n   got  %s\n   page %s", i, cut,
                  bytewise ? " (a character at a time)" : "", got, want);
            check(doc->quirks == fresh->quirks, "page %zu, cut %zu: mode %d, page %d", i, cut, (int)doc->quirks,
                  (int)fresh->quirks);
            free(got);
            links_ok((HDoc *)doc, doc->document, 0);
            os64_html_document_free(doc);
        }
        free(want);
        os64_html_document_free(fresh);
    }

    // A running script's write cut anywhere builds what the whole write
    // builds, and both what the page parser builds from the joined text.
    {
        const char *written = "<b class=w>bold<i>both</b>it</i>&amp;<table><td>t</table>\xc3\xa9";
        size_t length = strlen(written);
        os64_html_document_t *fresh = parse("<script>s</script><b class=w>bold<i>both</b>it</i>&amp;<table><td>t"
                                            "</table>\xc3\xa9<p>tail");
        char *want = spelled(fresh->document);
        for (size_t cut = 0; cut <= length; cut++) {
            if (cut < length && ((unsigned char)written[cut] & 0xc0) == 0x80)
                continue;
            os64_html_document_t *doc = parse("<p>old");
            os64_html_parser_t *p = reopened(doc, true);
            if (!p) {
                os64_html_document_free(doc);
                continue;
            }
            check(reopen_append(p, "<script>s</script><p>tail") == OS64_HTML_SCRIPT, "write cut %zu: stopped", cut);
            check(os64_html_parser_write(p, written, cut) == OS64_HTML_SCRIPT &&
                      os64_html_parser_write(p, written + cut, length - cut) == OS64_HTML_SCRIPT,
                  "write cut %zu: two writes", cut);
            check(os64_html_parser_resume(p) == OS64_HTML_OK, "write cut %zu: resumed", cut);
            os64_html_parser_finish(p);
            char *got = spelled(doc->document);
            check(!strcmp(got, want), "write cut %zu:\n   got  %s\n   page %s", cut, got, want);
            free(got);
            os64_html_document_free(doc);
        }
        free(want);
        os64_html_document_free(fresh);
    }

    // `max_bytes` at every length: the page parser's tree, cut, refusal.
    const char *markup = pages[0];
    size_t length = strlen(markup);
    for (size_t limit = 1; limit <= length + 1; limit++) {
        os64_html_options_t opt = os64_html_options_default();
        opt.max_bytes = limit;
        os64_html_document_t *fresh = parse_with(markup, &opt);
        os64_html_document_t *doc = parse_with("", &opt);
        os64_html_parser_t *p = reopened(doc, false);
        if (!p) {
            os64_html_document_free(doc);
            os64_html_document_free(fresh);
            continue;
        }
        int64_t appended = reopen_append(p, markup);
        check(appended == fresh->refusal, "max %zu: the append answers the page's refusal (%lld, %lld)", limit,
              (long long)appended, (long long)fresh->refusal);
        if (fresh->refusal)
            check(reopen_append(p, "<p>later") == fresh->refusal, "max %zu: a later append answers it too", limit);
        os64_html_parser_finish(p);
        char *want = spelled(fresh->document), *got = spelled(doc->document);
        check(!strcmp(got, want), "max %zu:\n   got  %s\n   page %s", limit, got, want);
        check(doc->truncated == fresh->truncated && doc->refusal == fresh->refusal &&
                  doc->input_bytes == fresh->input_bytes,
              "max %zu: cut %d/%d, refusal %lld/%lld, input %zu/%zu", limit, doc->truncated, fresh->truncated,
              (long long)doc->refusal, (long long)fresh->refusal, doc->input_bytes, fresh->input_bytes);
        free(want);
        free(got);
        os64_html_document_free(doc);
        os64_html_document_free(fresh);
    }

    // A cut that falls inside a character keeps the whole character out.
    os64_html_options_t opt = os64_html_options_default();
    opt.max_bytes = 5;
    os64_html_document_t *doc = parse_with("", &opt);
    os64_html_parser_t *p = reopened(doc, false);
    check(reopen_append(p, "abcd\xc3\xa9z") == OS64_HTML_TOO_LARGE && doc->input_bytes == 4 && doc->truncated,
          "cut on a character: four bytes taken");
    os64_html_parser_finish(p);
    expect_tree(doc->body, "<body>[\"abcd\"]", "the character the cut fell in is not parsed");
    os64_html_document_free(doc);
}

// An element the reopen may link under next, adopted into another arena of
// the group, by a verb between two calls or by the script the parse stopped
// at: every call that would parse text or the end is refused before it
// parses anything, and takes none of the text it is given. The stopped
// rows leave text waiting behind the script, which is never parsed.
static void t_reopen_foreign(void)
{
    enum { BY_APPEND, BY_WRITE, BY_RESUME, BY_END, BY_FINISH };
    static const char stopped[] = "<div id=x><script>s</script><iframe></iframe><p>tail";
    static const struct {
        const char *name, *markup;
        bool stops;
    } rows[] = {
        [BY_APPEND] = {"append", "<div id=x>", false},
        [BY_WRITE] = {"write", stopped, true},
        [BY_RESUME] = {"resume", stopped, true},
        [BY_END] = {"end", "<table id=x>abc", false},
        [BY_FINISH] = {"finish", stopped, true},
    };
    for (size_t row = 0; row < sizeof rows / sizeof rows[0]; row++) {
        const char *name = rows[row].name;
        os64_html_document_t *a = parse("<body>"), *b = parse("<body>pre");
        os64_html_group_t *g = os64_html_group_create(16u * 1024u * 1024u);
        check(!os64_html_group_add(g, a, 1) && !os64_html_group_add(g, b, 2), "%s: two arenas in a group", name);
        os64_html_parser_t *p = reopened(a, rows[row].stops);
        check(reopen_append(p, rows[row].markup) == (rows[row].stops ? OS64_HTML_SCRIPT : OS64_HTML_OK),
              "%s: an open element in A%s", name, rows[row].stops ? ", stopped at the script inside it" : "");
        HNode *open = id_in(a, "x");
        check(open && !os64_html_insert(b, b->body, open, NULL), "%s: a verb adopts it into B", name);
        char *b_before = spelled(b->document), *a_before = spelled(a->document);
        uint64_t work = a->work, version = os64_html_version(a);
        size_t input = a->input_bytes;
        int64_t answer = OS64_HTML_OK;
        switch (row) {
        case BY_APPEND: answer = reopen_append(p, "<i>x</i>"); break;
        case BY_WRITE: answer = os64_html_parser_write(p, "<i>w</i>", 8); break;
        case BY_RESUME: answer = os64_html_parser_resume(p); break;
        case BY_END: answer = os64_html_parser_end(p); break;
        case BY_FINISH: os64_html_parser_finish(p); answer = a->refusal; p = NULL; break;
        }
        check(answer == OS64_HTML_NOT_SUPPORTED && a->refusal == OS64_HTML_NOT_SUPPORTED,
              "%s: refused (%lld, status %lld)", name, (long long)answer, (long long)a->refusal);
        check(a->work == work && a->input_bytes == input,
              "%s: nothing parsed and nothing taken (work %llu/%llu, input %zu/%zu)", name,
              (unsigned long long)a->work, (unsigned long long)work, a->input_bytes, input);
        if (p) {
            check(os64_html_version(a) == version, "%s: the version did not move", name);
            check(os64_html_parser_end(p) == OS64_HTML_NOT_SUPPORTED, "%s: a later call answers the refusal", name);
            os64_html_parser_finish(p);
        }
        char *b_after = spelled(b->document), *a_after = spelled(a->document);
        check(!strcmp(b_before, b_after), "%s: nothing was linked in B: %s", name, b_after);
        check(!strcmp(a_before, a_after), "%s: what A held stays as it was: %s", name, a_after);
        free(b_before);
        free(b_after);
        free(a_before);
        free(a_after);
        os64_html_group_free(g);
    }
}

// Two reopens in a row, and the declarative policy taken from `options`.
static void t_reopen_again(void)
{
    os64_html_document_t *doc = parse("<p>first");
    HNode *document = doc->document;
    for (int round = 0; round < 2; round++) {
        os64_html_parser_t *p = reopened(doc, false);
        check(reopen_append(p, round ? "<p>third" : "<p>second") == OS64_HTML_OK, "round %d parses", round);
        os64_html_parser_finish(p);
    }
    check(doc->document == document, "the same Document node throughout");
    expect_tree(doc->document, "#document[<html>[<head><body>[<p>[\"third\"]]]]", "the second reopen's tree alone");
    links_ok((HDoc *)doc, doc->document, 0);
    os64_html_document_free(doc);

    static const char markup[] = "<!doctype html><div id=h><template shadowrootmode=open><p>x</p></template></div>";
    os64_html_declarative_t policy = {NULL, NULL};
    for (int with = 0; with < 2; with++) {
        doc = parse("");
        os64_html_options_t opt = os64_html_options_default();
        opt.declarative = with ? &policy : NULL;
        int64_t status = -1;
        os64_html_parser_t *p = os64_html_parser_for_reopen(doc, &opt, &status);
        reopen_empty(doc);
        check(p && !os64_html_document_promote(doc, p), "declarative %d: reopen and promote", with);
        check(reopen_append(p, markup) == OS64_HTML_OK, "declarative %d: parsed", with);
        os64_html_parser_finish(p);
        HNode *host = doc->body ? doc->body->first_child : NULL;
        if (with)
            check(host && host->shadow_root && !host->first_child, "with the policy the reopen made the host's root");
        else
            check(host && !host->shadow_root && host->first_child && !strcmp(host->first_child->name, "template"),
                  "without it the template is an ordinary one");
        os64_html_document_free(doc);
    }
}

static void t_reopen_out_of_memory(void)
{
    for (size_t at = 1;; at++) {
        size_t live_before = live;
        os64_html_document_t *doc = parse("<p>old");
        HDoc *d = (HDoc *)doc;
        ArenaRead before = arena_read(doc);
        fail_at = allocations + at;
        int64_t status = OS64_HTML_OK;
        os64_html_parser_t *p = reopen_parser(doc, false, &status);
        if (p)
            reopen_empty(doc);
        int64_t promoted = p ? os64_html_document_promote(doc, p) : status;
        const char *page = "<!doctype html><body><p>one<p>two";
        int64_t appended = p ? reopen_append(p, page) : status;
        bool failed = fail_at <= allocations;
        fail_at = 0;
        check(p || status == OS64_HTML_NO_MEMORY, "a refused reopen says why (%lld)", (long long)status);
        check(!p || promoted == OS64_HTML_OK, "the promote allocates nothing and is taken");
        check(!p || appended == OS64_HTML_OK || appended == OS64_HTML_NO_MEMORY,
              "an append refused for memory says so (%lld)", (long long)appended);
        if (p)
            os64_html_parser_finish(p);
        else
            check(arena_same(before, arena_read(doc)), "a refused reopen leaves the arena as it read at %zu", at);
        check(d->writers == 0 && d->arrival == NULL && d->parser == NULL, "every parser released at %zu", at);
        check(doc->html && doc->html->parent == doc->document, "the arena's document has its html at %zu", at);
        links_ok(d, doc->document, 0);
        os64_html_document_free(doc);
        check(live == live_before, "nothing leaks with allocation %zu failed (%zu live, %zu before)", at, live,
              live_before);
        if (!failed)
            break;
        if (at > 5000) {
            check(false, "the reopen path never stopped allocating");
            break;
        }
    }
}

// A reopen's text arrives decoded (os64_html_parser_append takes UTF-8), so
// no encoding is chosen and the container's (inherited_charset) is unread:
// windows-1252 named there leaves C3 A9 one character, and the arena's
// charset is the document's own, unmoved.
static void t_reopen_inherited(void)
{
    os64_html_document_t *doc = parse("");
    const char *before = doc->charset;
    int64_t status = -1;
    os64_html_options_t opt = os64_html_options_default();
    opt.inherited_charset = "windows-1252";
    os64_html_parser_t *p = os64_html_parser_for_reopen(doc, &opt, &status);
    check(p && status == OS64_HTML_OK, "a reopen parser with an inherited charset is made");
    if (p) {
        reopen_empty(doc);
        check(os64_html_document_promote(doc, p) == OS64_HTML_OK, "and promoted");
        check(reopen_append(p, "<p id=t>\xc3\xa9") == OS64_HTML_OK && os64_html_parser_end(p) == OS64_HTML_OK,
              "and fed");
        os64_html_parser_finish(p);
    }
    HNode *t = by_id(doc->document, "t");
    check(t && t->first_child && strlen(t->first_child->text) == 2 && doc->charset == before,
          "a reopen reads its text as given, the inherited charset unread");
    os64_html_document_free(doc);
}

// A document parsed as an iframe srcdoc document stays one: no doctype
// leaves its reopen in no-quirks mode, the option not asked for again, and
// so does a second reopen; one that never was is not made one by the
// option.
static void t_reopen_srcdoc(void)
{
    os64_html_options_t opt = os64_html_options_default();
    opt.srcdoc = true;
    int64_t status = -1;
    os64_html_parser_t *p = os64_html_parser_new(&opt);
    check(p && os64_html_parser_feed(p, "<p>x", 4) == OS64_HTML_OK, "a srcdoc document is parsed");
    os64_html_document_t *doc = p ? os64_html_parser_finish(p) : NULL;
    for (int pass = 0; doc && pass < 2; pass++) {
        p = reopened(doc, false);
        check(p && reopen_append(p, "<p>y") == OS64_HTML_OK && doc->quirks == OS64_HTML_NO_QUIRKS,
              "reopen %d of a srcdoc document with no doctype is in no-quirks mode", pass);
        os64_html_parser_finish(p);
    }
    os64_html_document_free(doc);
    doc = parse("<p>x");
    p = os64_html_parser_for_reopen(doc, &opt, &status);
    reopen_empty(doc);
    check(p && os64_html_document_promote(doc, p) == OS64_HTML_OK && reopen_append(p, "<p>y") == OS64_HTML_OK &&
              doc->quirks == OS64_HTML_QUIRKS, "a reopen's option makes no srcdoc document");
    os64_html_parser_finish(p);
    // What the arena holds after an arrival is what the arrival was.
    for (int srcdoc = 1; srcdoc >= 0; srcdoc--) {
        opt.srcdoc = srcdoc != 0;
        p = os64_html_parser_for_arrival(doc, &opt, &status);
        check(p && os64_html_document_promote(doc, p) == OS64_HTML_OK &&
                  os64_html_parser_feed(p, "<p>z", 4) == OS64_HTML_OK, "a document arrives, srcdoc %d", srcdoc);
        os64_html_parser_finish(p);
        p = reopened(doc, false);
        check(p && reopen_append(p, "<p>y") == OS64_HTML_OK &&
                  doc->quirks == (srcdoc ? OS64_HTML_NO_QUIRKS : OS64_HTML_QUIRKS),
              "a reopened arrival, srcdoc %d, is of the kind that arrived", srcdoc);
        os64_html_parser_finish(p);
    }
    os64_html_document_free(doc);
}

static void t_reopen(void)
{
    t_reopen_srcdoc();
    t_reopen_inherited();
    t_reopen_construction();
    t_reopen_emptying();
    t_reopen_promote();
    t_reopen_scripts();
    t_reopen_end();
    t_reopen_cuts();
    t_reopen_foreign();
    t_reopen_again();
    t_reopen_out_of_memory();
}
