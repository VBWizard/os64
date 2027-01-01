// test_html_made.inc — a document of its own, written (MDW.1): the parser
// os64_html_parser_for_document makes, in place in an arena that also holds
// the page, on the host under the sanitizers. Included by
// test_html_dom_host.c, whose allocator counts and fails allocations.
//
// What each case pins (html.h, "A DOCUMENT OF ITS OWN, WRITTEN"):
//   - the parse's status is its own in both directions: a made parser's
//     refusal, mode, landmarks and input are never the page's, and the
//     page parser's refusal is never the made one's;
//   - its caps are the arena's own parser's;
//   - text split between appends, scripts born marked and never stopping,
//     noscript as markup, the page parser's verbs refused, a parse error's
//     offset in the text appended;
//   - an open element moved into the page, into another document of the
//     arena, into a fragment, or removed, goes on receiving appends; foster
//     parenting, a template and the html/body attributes after a move;
//   - two parsers open at once, the page's stopped at a script or between
//     feeds;
//   - no allocation per append in the steady state but the nodes' own;
//   - an open element, or an open template's contents, adopted into another
//     arena of the group refuses the append whole, and the end too;
//   - the writers count guards both frees; abandon, destroy and finish
//     release, an html element never linked included; every allocation
//     failed in turn.

static HNode *made_document(os64_html_document_t *doc)
{
    int64_t status = OS64_HTML_OK;
    HNode *made = os64_html_create_document(doc, &status);
    check(made && !status && !os64_html_document_keep(doc, made), "a document of its own is made and kept");
    return made;
}
static os64_html_parser_t *made_parser(os64_html_document_t *doc, HNode *made, uint8_t bits)
{
    int64_t status = -1;
    os64_html_parser_t *p = os64_html_parser_for_document(doc, made, bits, &status);
    check(p && status == OS64_HTML_OK, "a parser for a document of its own (%lld)", (long long)status);
    return p;
}
static int64_t made_append(os64_html_parser_t *p, const char *text)
{
    return os64_html_parser_append(p, text, strlen(text));
}

static void t_made_status(void)
{
    // The page is no-quirks and finished; the made parser meets no doctype,
    // a body and a cut, and none of it is said of the page.
    os64_html_options_t opt = os64_html_options_default();
    opt.max_bytes = 4096;
    os64_html_document_t *doc = parse_with("<!doctype html><body><div id=host></div>", &opt);
    HNode *page_body = doc->body, *page_head = doc->head;
    HNode *made = made_document(doc);
    os64_html_parser_t *p = made_parser(doc, made, 0);
    check(made_append(p, "<p id=x>hi") == OS64_HTML_OK, "an append parses");
    const os64_html_document_t *st = os64_html_parser_status(p);
    check(st->quirks == OS64_HTML_QUIRKS && doc->quirks == OS64_HTML_NO_QUIRKS,
          "no doctype makes the made parse quirks, and the page stays no-quirks");
    check(doc->body == page_body && doc->head == page_head && doc->html->parent == doc->document,
          "the page's landmarks are the page's");
    check(st->input_bytes == 10 && doc->input_bytes == 40 && st->work > 0, "input and work are the made parser's");
    expect_tree(made, "#document[<html>[<head><body>[<p id='x'>[\"hi\"]]]]", "the first append's tree");
    char big[5000];
    memset(big, 'a', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    check(made_append(p, big) == OS64_HTML_TOO_LARGE && st->refusal == OS64_HTML_TOO_LARGE && st->truncated,
          "the page's max_bytes cuts the made parser's input");
    check(doc->refusal == OS64_HTML_OK && !doc->truncated, "a made parser's refusal is not the page's");
    check(made_append(p, "<b>") == OS64_HTML_TOO_LARGE, "after a refusal an append answers it");
    check(os64_html_parser_finish(p) == doc, "finish answers the arena's document");
    os64_html_document_free(doc);

    // The other direction: the page's parser, still open, is refused; a made
    // parser in its arena parses on.
    opt = os64_html_options_default();
    opt.charset = "utf-8";
    opt.max_bytes = 64;
    os64_html_parser_t *page = os64_html_parser_new(&opt);
    const char *long_page = "<body><p>0123456789012345678901234567890123456789012345678901234567890123456789";
    check(os64_html_parser_feed(page, long_page, strlen(long_page)) == OS64_HTML_TOO_LARGE,
          "the page's parse is refused");
    doc = os64_html_parser_document(page);
    made = made_document(doc);
    p = made_parser(doc, made, 0);
    check(made_append(p, "<i>ok</i>") == OS64_HTML_OK && os64_html_parser_status(p)->refusal == OS64_HTML_OK,
          "the page's refusal is not the made parser's");
    expect_tree(made, "#document[<html>[<head><body>[<i>[\"ok\"]]]]", "made beside a refused page");
    os64_html_parser_abandon(p);
    os64_html_parser_destroy(page);

    // The arena's work cap is the made parser's, counted from zero.
    opt = os64_html_options_default();
    opt.max_work = 4000;
    doc = parse_with("<body>", &opt);
    made = made_document(doc);
    p = made_parser(doc, made, 0);
    char work[8 * 1000 + 1];
    for (size_t i = 0; i < 1000; i++)
        memcpy(work + 8 * i, "<i>x</i>", 8);
    work[sizeof(work) - 1] = 0;
    check(made_append(p, work) == OS64_HTML_WORK_EXHAUSTED && doc->refusal == OS64_HTML_OK,
          "the page's max_work exhausts the made parser alone");
    os64_html_parser_abandon(p);
    os64_html_document_free(doc);

    // A written doctype gives the made parse its mode.
    doc = parse("<!doctype html><body>");
    made = made_document(doc);
    p = made_parser(doc, made, 0);
    check(made_append(p, "<!DOCTYPE html><p>") == OS64_HTML_OK &&
          os64_html_parser_status(p)->quirks == OS64_HTML_NO_QUIRKS, "a written doctype: no-quirks");
    os64_html_parser_abandon(p);
    HNode *other = made_document(doc);
    p = made_parser(doc, other, 0);
    check(made_append(p, "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\"><p>") == OS64_HTML_OK &&
          os64_html_parser_status(p)->quirks == OS64_HTML_QUIRKS && doc->quirks == OS64_HTML_NO_QUIRKS,
          "4.01 Transitional without a system id: quirks, for the made parse alone");
    expect_tree(other, "#document[<!html><html>[<head><body>[<p>]]]", "the doctype goes to the made document");
    os64_html_parser_abandon(p);
    check(other->quirks == OS64_HTML_QUIRKS && doc->document->quirks == OS64_HTML_NO_QUIRKS,
          "abandon leaves the parse's mode on the made document, and none on the page's");

    // The mode outlives the parser, the end's included: nothing written
    // ends in quirks, a written doctype in its own mode.
    HNode *empty = made_document(doc);
    check(empty->quirks == OS64_HTML_NO_QUIRKS, "a made document is born no-quirks");
    os64_html_parser_finish(made_parser(doc, empty, 0));
    check(empty->quirks == OS64_HTML_QUIRKS, "finish with nothing written: the end made it quirks");
    HNode *typed = made_document(doc);
    p = made_parser(doc, typed, 0);
    check(made_append(p, "<!DOCTYPE html>") == OS64_HTML_OK, "a doctype");
    os64_html_parser_finish(p);
    check(typed->quirks == OS64_HTML_NO_QUIRKS, "finish after a doctype: no-quirks");
    os64_html_document_free(doc);
}

static void t_made_input(void)
{
    os64_html_document_t *doc = parse("<body>");
    HNode *made = made_document(doc);
    os64_html_parser_t *p = made_parser(doc, made, 0x40);
    // A tag, an attribute and a character reference split between appends.
    check(made_append(p, "<di") == OS64_HTML_OK && !made->first_child, "a split tag makes nothing yet");
    check(made_append(p, "v id=q cla") == OS64_HTML_OK && made_append(p, "ss=ab>t&am") == OS64_HTML_OK &&
          made_append(p, "p;u\n</div>") == OS64_HTML_OK, "the rest of it");
    expect_tree(made, "#document[<html>[<head><body>[<div id='q' class='ab'>[\"t&u\n\"]]]]", "one div from four appends");
    check(os64_html_node_document(by_id(made, "q")) == made && os64_html_node_document(made->first_child) == made,
          "the nodes are the made document's, not the arena's");
    // A script is born marked, never stops the parse, and what follows it
    // is parsed in the same append.
    check(made_append(p, "<script>window.ran=1</script><p id=after>") == OS64_HTML_OK,
          "a script does not stop the parse");
    HNode *script = by_id(made, "after") ? by_id(made, "after")->prev : NULL;
    check(script && script->tag == OS64_HTML_TAG_SCRIPT && script->binding == 0x40 && by_id(made, "after"),
          "the script carries the host's bits and the parse went past it");
    check(made_append(p, "<template id=tm><script>1</script></template>") == OS64_HTML_OK && by_id(made, "tm") &&
          by_id(made, "tm")->template_contents->first_child->tag == OS64_HTML_TAG_SCRIPT &&
          by_id(made, "tm")->template_contents->first_child->binding == 0,
          "a script in a template's contents carries none of them");
    check(!os64_html_parser_script(p), "a made parser is never stopped at a script");
    // noscript is markup with scripting off.
    check(made_append(p, "<noscript><b id=ns>x</b></noscript>") == OS64_HTML_OK && by_id(made, "ns") &&
          by_id(made, "ns")->parent->tag == OS64_HTML_TAG_NOSCRIPT, "noscript holds elements");
    // A meta charset changes nothing; an empty append changes nothing.
    uint64_t v = os64_html_version(doc);
    check(made_append(p, "") == OS64_HTML_OK && os64_html_version(doc) == v, "an empty append moves nothing");
    check(made_append(p, "<meta charset=windows-1252>é") == OS64_HTML_OK && os64_html_version(doc) != v,
          "a meta charset is parsed as an element");
    check(os64_html_parser_append(p, "a\0b", 3) == OS64_HTML_BAD_TEXT && os64_html_parser_append(p, "\xff", 1) == OS64_HTML_BAD_TEXT,
          "text that is not UTF-8 or holds a NUL is refused and nothing is parsed");
    check(os64_html_parser_status(p)->refusal == OS64_HTML_OK, "a bad text append is no refusal");
    // The arena's parser's doors are shut to it, and its door to the page's.
    v = os64_html_version(doc);
    check(os64_html_parser_feed(p, "x", 1) == OS64_HTML_BAD_ARGUMENT &&
          os64_html_parser_write(p, "x", 1) == OS64_HTML_BAD_ARGUMENT &&
          os64_html_parser_resume(p) == OS64_HTML_BAD_ARGUMENT && os64_html_parser_end(p) == OS64_HTML_BAD_ARGUMENT,
          "feed, write, resume and end are not a made parser's");
    check(os64_html_version(doc) == v && made_append(p, "") == OS64_HTML_OK,
          "and they change nothing: the input has not ended");
    check(os64_html_parser_finish(p) == doc, "close");
    const char *after_close = "#document[<html>[<head><body>[<div id='q' class='ab'>[\"t&u\n\"]<script>[\"window.ran=1\"]"
                              "<p id='after'>[<template id='tm'>{<script>[\"1\"]}<noscript>[<b id='ns'>[\"x\"]]<meta charset='windows-1252'>\"\xc3\xa9\"]]]]";
    expect_tree(made, after_close, "the whole made document after close");
    // Arguments.
    os64_html_parser_t *page = os64_html_parser_new(NULL);
    check(os64_html_parser_append(page, "x", 1) == OS64_HTML_BAD_ARGUMENT, "append is not the page parser's");
    os64_html_parser_destroy(page);
    int64_t status = 0;
    check(!os64_html_parser_for_document(doc, doc->document, 0, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "the arena's own document is its parser's");
    check(!os64_html_parser_for_document(doc, doc->body, 0, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "an element is not a document");
    os64_html_document_t *elsewhere = parse("<body>");
    check(!os64_html_parser_for_document(elsewhere, made, 0, &status) && status == OS64_HTML_BAD_ARGUMENT,
          "a document of another arena");
    os64_html_document_free(elsewhere);

    // A parse error's offset is its place in the text appended, across appends.
    HNode *errs = made_document(doc);
    p = made_parser(doc, errs, 0);
    check(made_append(p, "<!DOCTYPE html><p>") == OS64_HTML_OK && os64_html_parser_status(p)->parse_errors == 0,
          "a clean start");
    check(made_append(p, "ab</q>") == OS64_HTML_OK && os64_html_parser_status(p)->parse_errors == 1,
          "a stray end tag is one parse error");
    const os64_html_parse_error_t *first = &os64_html_parser_status(p)->first_errors[0];
    check(first->byte_offset == 23, "its offset is its '>' in the text appended (%zu, %s)", first->byte_offset,
          first->name);
    os64_html_parser_abandon(p);
    os64_html_document_free(doc);
}

static void t_made_cut(void)
{
    // A script the input ends inside of is marked by whatever parser read
    // it, and by that alone: the bits a made parser gave it go.
    os64_html_options_t opt = os64_html_options_default();
    os64_html_document_t *doc = parse_with("<!doctype html><body><script id=a>1</script><div id=host></div><script id=b>2", &opt);
    check(by_id(doc->document, "a")->binding == 0 && by_id(doc->document, "b")->binding == OS64_HTML_BINDING_CUT,
          "a page's: the last script, whose end tag never came");
    HNode *made = made_document(doc);
    os64_html_parser_t *p = made_parser(doc, made, 0x40);
    check(made_append(p, "<script id=c>1</script><script id=d>2</scri") == OS64_HTML_OK && by_id(made, "d")->binding == 0x40,
          "a made document's, while more may come: its maker's bits");
    check(os64_html_parser_finish(p) == doc && by_id(made, "c")->binding == 0x40 &&
          by_id(made, "d")->binding == OS64_HTML_BINDING_CUT, "a made document's, once the text has ended");
    static const char *const kEnds[] = {"<p><script>1</script><script id=e>2", "<template><script>1</script><script id=e>2",
                                        "<p><script id=e>"};
    for (size_t i = 0; i < sizeof(kEnds) / sizeof(kEnds[0]); i++) {
        int64_t status = -1;
        HNode *part = os64_html_parse_fragment(doc, by_id(doc->document, "host"), kEnds[i], strlen(kEnds[i]), true, &status);
        HNode *in = part ? part->first_child : NULL;
        if (in && in->template_contents) in = in->template_contents;
        check(in && in->last_child->binding == OS64_HTML_BINDING_CUT &&
              (in->last_child == in->first_child || in->first_child->binding == 0), "a fragment's (%zu)", i);
    }
    int64_t status = -1;
    HNode *style = os64_html_parse_fragment(doc, by_id(doc->document, "host"), "<style>p", 8, true, &status);
    check(style && style->first_child->binding == 0, "no other element whose text is cut");
    os64_html_document_free(doc);
}

static void t_made_moves(void)
{
    os64_html_document_t *doc = parse("<!doctype html><body><div id=host></div>");
    HNode *made = made_document(doc), *host = id_in(doc, "host");
    os64_html_parser_t *p = made_parser(doc, made, 0);

    // Into the page: later appends land in it, as the page's nodes.
    check(made_append(p, "<div id=a><p>one") == OS64_HTML_OK, "first piece");
    HNode *a = by_id(made, "a");
    check(a && !os64_html_insert(doc, host, a, NULL), "the open element moves into the page");
    check(made_append(p, "</p><p id=two>two</p>") == OS64_HTML_OK, "a piece after the move");
    expect_tree(host, "<div id='host'>[<div id='a'>[<p>[\"one\"]<p id='two'>[\"two\"]]]", "the page holds both");
    check(os64_html_node_document(by_id(host, "two")) == doc->document, "a node made after the move is the page's");
    expect_tree(made, "#document[<html>[<head><body>]]", "the made document gave its element away");

    // Text appended to an open text node in the page.
    check(made_append(p, "<span id=s>ab") == OS64_HTML_OK && made_append(p, "cd") == OS64_HTML_OK,
          "text in two pieces");
    check(by_id(host, "s") && by_id(host, "s")->first_child && !strcmp(by_id(host, "s")->first_child->text, "abcd") &&
          !by_id(host, "s")->first_child->next, "one text node grows");

    // Removed and held by script alone: it keeps receiving.
    HNode *s = by_id(host, "s");
    os64_html_hold(doc, s);
    check(!os64_html_remove(doc, s) && made_append(p, "<i>held</i>") == OS64_HTML_OK, "removed, then appended to");
    expect_tree(s, "<span id='s'>[\"abcd\"<i>[\"held\"]]", "the detached element has it");

    // Into another document of the arena, and into a fragment.
    HNode *second = made_document(doc);
    check(!os64_html_insert(doc, second, s, NULL) && made_append(p, "<u id=u>") == OS64_HTML_OK, "into another document");
    check(os64_html_node_document(by_id(second, "u")) == second, "the new node is that document's");
    int64_t status;
    HNode *fragment = os64_html_create_fragment(doc, &status);
    os64_html_hold(doc, fragment);
    check(fragment && !os64_html_insert(doc, fragment, s, NULL) && made_append(p, "<em id=em>") == OS64_HTML_OK &&
          by_id(fragment->first_child, "em"), "into a fragment");
    check(made_append(p, "</em></u></span></div>") == OS64_HTML_OK, "the open elements close");
    os64_html_release(doc, s);

    // Foster parenting goes to the table's parent, wherever the table is.
    check(made_append(p, "<table id=t>") == OS64_HTML_OK, "a table opens");
    HNode *t = by_id(made, "t");
    check(t && !os64_html_insert(doc, host, t, NULL) && made_append(p, "<b>stray</b>") == OS64_HTML_OK,
          "the table moves, then a stray element");
    check(t->prev && t->prev->kind == OS64_HTML_ELEMENT && !strcmp(t->prev->name, "b") && t->prev->parent == host,
          "the stray element is fostered before the table, in the page");
    check(made_append(p, "</table>") == OS64_HTML_OK, "the table closes");

    // A template open across a move keeps its contents an inert document's.
    check(made_append(p, "<template id=tp><i>") == OS64_HTML_OK, "a template opens");
    HNode *tp = by_id(made, "tp");
    check(tp && !os64_html_insert(doc, host, tp, NULL) && made_append(p, "in</i></template>") == OS64_HTML_OK,
          "it moves and is written to");
    expect_tree(tp, "<template id='tp'>{<i>[\"in\"]}", "the template's contents");

    // html and body attributes go to the made document's own elements.
    check(made_append(p, "<body class=c><html lang=x>") == OS64_HTML_OK, "attribute tags");
    check(os64_html_attr(made->first_child, "lang") && !os64_html_attr(doc->html, "lang") &&
          !os64_html_attr(doc->body, "class"), "the made html takes lang and the page's elements nothing");
    check(made->first_child->last_child && os64_html_attr(made->first_child->last_child, "class"),
          "the made body takes class");
    os64_html_parser_finish(p);
    os64_html_release(doc, fragment);
    links_ok((HDoc *)doc, doc->document, 0);
    links_ok((HDoc *)doc, made, 0);
    links_ok((HDoc *)doc, second, 0);
    os64_html_document_free(doc);
}

// The page's parser stopped at a script, and between feeds, while the
// script streams into a made document and moves its element into the part
// of the page already parsed.
static void t_made_beside_page(void)
{
    for (int between = 0; between < 2; between++) {
        os64_html_options_t opt = os64_html_options_default();
        opt.charset = "utf-8";
        opt.scripting = !between;
        os64_html_parser_t *page = os64_html_parser_new(&opt);
        // Past the sniff window, so the page is parsed as it is fed.
        char first[1200];
        memset(first, ' ', 1024);
        strcpy(first + 1024, between ? "<!doctype html><body><div id=early></div><p id=mid>par"
                                     : "<!doctype html><body><div id=early></div><script>s</script><p id=late>after</p>");
        int64_t fed = os64_html_parser_feed(page, first, strlen(first));
        check(fed == (between ? OS64_HTML_OK : OS64_HTML_SCRIPT), "the page parse waits (%d: %lld)", between,
              (long long)fed);
        os64_html_document_t *doc = os64_html_parser_document(page);
        HNode *made = made_document(doc);
        os64_html_parser_t *p = made_parser(doc, made, 0);
        check(made_append(p, "<section id=s>one") == OS64_HTML_OK, "the made parse begins");
        HNode *s = by_id(made, "s");
        int64_t moved = s ? os64_html_insert(doc, id_in(doc, "early"), s, NULL) : -1;
        check(!moved, "its element moves into the page (%lld)", (long long)moved);
        check(made_append(p, "two</section>") == OS64_HTML_OK, "the made parse goes on");
        if (between) {
            const char *rest = "tial</p><p id=late>after</p>";
            check(os64_html_parser_feed(page, rest, strlen(rest)) == OS64_HTML_OK, "the page goes on");
        } else
            check(os64_html_parser_resume(page) == OS64_HTML_OK, "the page resumes");
        check(os64_html_parser_finish(p) == doc, "the made parse closes");
        check(os64_html_parser_finish(page) == doc, "the page ends");
        const char *want = between
            ? "<body>[<div id='early'>[<section id='s'>[\"onetwo\"]]<p id='mid'>[\"partial\"]<p id='late'>[\"after\"]]"
            : "<body>[<div id='early'>[<section id='s'>[\"onetwo\"]]<script>[\"s\"]<p id='late'>[\"after\"]]";
        expect_tree(doc->body, want, between ? "the page between feeds" : "the page stopped at a script");
        expect_tree(made, "#document[<html>[<head><body>]]", "the made document");
        check(doc->quirks == OS64_HTML_NO_QUIRKS && doc->refusal == OS64_HTML_OK, "the page's status");
        links_ok((HDoc *)doc, doc->document, 0);
        os64_html_document_free(doc);
    }
}

// The steady state allocates nothing but the nodes' own blocks: every
// allocation the appends make is still alive after them, held by a node
// (its record or its text), so none was the append's own scratch.
static void t_made_allocations(void)
{
    os64_html_document_t *doc = parse("<body><div id=host></div>");
    HNode *made = made_document(doc);
    os64_html_parser_t *p = made_parser(doc, made, 0);
    check(made_append(p, "<div id=open>") == OS64_HTML_OK, "an open element");
    check(!os64_html_insert(doc, id_in(doc, "host"), by_id(made, "open"), NULL), "moved into the page");
    for (int i = 0; i < 8; i++)
        made_append(p, "<span>x</span><spa");
    made_append(p, "n>x</span>");
    size_t before = allocations, live_before = live, nodes = doc->node_count;
    char *buffer = p->written;
    size_t capacity = p->written_cap;
    for (int i = 0; i < 1000; i++)
        made_append(p, "<span>x</span>");
    size_t made_nodes = doc->node_count - nodes, spent = allocations - before, kept = live - live_before;
    check(made_nodes == 2000, "a thousand appends made their nodes (%zu)", made_nodes);
    check(spent == kept, "the appends allocated only what their nodes keep (%zu made, %zu alive, %zu nodes)", spent,
          kept, made_nodes);
    check(p->written == buffer && p->written_cap == capacity, "the input buffer kept its storage");
    printf("made appends: 1000 writes made %zu nodes with %zu allocations, all kept by the nodes\n", made_nodes, spent);
    // A split tag carries its tail and still allocates nothing of its own.
    before = allocations;
    live_before = live;
    for (int i = 0; i < 500; i++) {
        made_append(p, "<spa");
        made_append(p, "n>x</span>");
    }
    spent = allocations - before;
    kept = live - live_before;
    check(spent == kept && p->written == buffer, "split tags allocate only what their nodes keep (%zu, %zu)", spent,
          kept);
    os64_html_parser_finish(p);
    os64_html_document_free(doc);
}

// An open element, or an open template's contents, adopted into another
// arena of the group: the append is refused whole, the end too, `end` is
// refused as not the made parser's, and nothing is linked there.
static void t_made_foreign(void)
{
    for (int closing = 0; closing < 2; closing++) {
        os64_html_document_t *a = parse("<body>"), *b = parse("<body><p id=bp></p>");
        os64_html_group_t *g = os64_html_group_create(16u * 1024u * 1024u);
        check(!os64_html_group_add(g, a, 1) && !os64_html_group_add(g, b, 2), "two arenas in a group");
        HNode *made = made_document(a);
        os64_html_parser_t *p = made_parser(a, made, 0);
        check(made_append(p, closing ? "<table id=t>abc" : "<div id=d>") == OS64_HTML_OK, "an open element in A");
        HNode *open = by_id(made, closing ? "t" : "d");
        check(open && !os64_html_insert(b, b->body, open, NULL), "a verb adopts it into B");
        char *b_before = spelled(b->document);
        if (!closing) {
            check(made_append(p, "<i>x</i>") == OS64_HTML_NOT_SUPPORTED &&
                  os64_html_parser_status(p)->refusal == OS64_HTML_NOT_SUPPORTED, "the append is refused whole");
            check(made_append(p, "more") == OS64_HTML_NOT_SUPPORTED, "and the next");
        }
        os64_html_parser_finish(p);
        char *b_after = spelled(b->document);
        check(!strcmp(b_before, b_after), "nothing was linked in B (%s)", closing ? "at the end" : "by an append");
        free(b_before);
        free(b_after);
        os64_html_group_free(g);
    }

    // Codex's sequence: table text held back, the table adopted into B, whose
    // body holds text, and the end asked for by `end` and by finish. Neither
    // links the held text into B (it would join B's "pre").
    os64_html_document_t *a = parse("<body>"), *b = parse("<body>pre");
    os64_html_group_t *g = os64_html_group_create(16u * 1024u * 1024u);
    check(!os64_html_group_add(g, a, 1) && !os64_html_group_add(g, b, 2), "two arenas in a group");
    HNode *made = made_document(a);
    os64_html_parser_t *p = made_parser(a, made, 0);
    check(made_append(p, "<table id=t>abc") == OS64_HTML_OK, "table text held back");
    check(!os64_html_insert(b, b->body, by_id(made, "t"), NULL), "the table adopted into B");
    char *b_before = spelled(b->document);
    check(os64_html_parser_end(p) == OS64_HTML_BAD_ARGUMENT && os64_html_parser_status(p)->refusal == OS64_HTML_OK,
          "end is not a made parser's, and refuses nothing");
    os64_html_parser_finish(p);
    char *b_after = spelled(b->document);
    check(!strcmp(b_before, b_after) && b->body->first_child->text_len == 3,
          "finish linked nothing in B: its text is still \"pre\" (%s)", b_after);
    free(b_before);
    free(b_after);
    os64_html_group_free(g);

    // An open template's contents adopted alone: the next append is refused
    // whole, and the template's text, now B's, does not grow.
    a = parse("<body>");
    b = parse("<body>");
    g = os64_html_group_create(16u * 1024u * 1024u);
    check(!os64_html_group_add(g, a, 1) && !os64_html_group_add(g, b, 2), "two arenas in a group");
    made = made_document(a);
    p = made_parser(a, made, 0);
    check(made_append(p, "<template id=tp>abc") == OS64_HTML_OK, "an open template with text");
    HNode *template = by_id(made, "tp");
    HNode *contents = template ? template->template_contents : NULL;
    HNode *text = contents ? contents->first_child : NULL;
    check(text && text->kind == OS64_HTML_TEXT && text->text_len == 3, "its contents hold \"abc\"");
    check(contents && !os64_html_adopt(b, b->document, contents), "the contents adopted into B alone");
    check(template->template_contents == contents && os64_html_owns_node(b, contents),
          "still the template's contents, now B's");
    check(made_append(p, "def<i>x</i>") == OS64_HTML_NOT_SUPPORTED &&
          os64_html_parser_status(p)->refusal == OS64_HTML_NOT_SUPPORTED, "the append is refused whole");
    check(text->text_len == 3 && text->next == NULL, "the text in B did not grow and nothing joined it");
    os64_html_parser_finish(p);
    check(text->text_len == 3 && text->next == NULL, "nor at the end");
    os64_html_group_free(g);
}

static void t_made_lifetimes(void)
{
    // Abandon with open elements: the tree stays, the references go.
    os64_html_document_t *doc = parse("<body><div id=host></div>");
    HNode *made = made_document(doc);
    os64_html_parser_t *p = made_parser(doc, made, 0);
    made_append(p, "<div id=x><p><b>open");
    HNode *x = by_id(made, "x");
    check(x && h_meta(x)->parser_refs == 1, "an open element is the parser's");
    check(os64_html_parser_abandon(p) == doc && !h_meta(x)->parser_refs && ((HDoc *)doc)->writers == 0,
          "abandon drops the references and the count");
    check(!h_meta(made)->parser_refs && !h_meta(made->first_child)->parser_refs,
          "and the references it took on its document and html element");
    expect_tree(made, "#document[<html>[<head><body>[<div id='x'>[<p>[<b>[\"open\"]]]]]]", "the tree stays");
    // destroy is abandon.
    p = made_parser(doc, made, 0);
    os64_html_parser_destroy(p);
    check(((HDoc *)doc)->writers == 0 && doc->document->first_child, "destroy abandons and frees nothing of the arena");

    // The writers count guards both frees.
    p = made_parser(doc, made, 0);
    expecting_death = true;
    death_code = 0;
    if (setjmp(death_landing) == 0) {
        os64_html_document_free(doc);
        check(false, "a document was freed with a made parser open");
    }
    check(death_code == (int32_t)OS64_HTML_FATAL_EXIT && strstr(death_said, "second parser"),
          "freeing the arena under a made parser dies by name: %s", death_said);
    os64_html_parser_abandon(p);
    os64_html_document_t *other = parse("<body>");
    os64_html_group_t *g = os64_html_group_create(16u * 1024u * 1024u);
    check(!os64_html_group_add(g, doc, 1) && !os64_html_group_add(g, other, 2), "a group");
    HNode *later = made_document(other);
    p = made_parser(other, later, 0);
    death_code = 0;
    if (setjmp(death_landing) == 0) {
        os64_html_group_free(g);
        check(false, "a group was freed with a made parser open");
    }
    check(death_code == (int32_t)OS64_HTML_FATAL_EXIT, "freeing the group under a made parser dies");
    expecting_death = false;
    os64_html_parser_abandon(p);
    os64_html_group_free(g);

    // A parser abandoned before its first token leaves nothing: its html
    // element was never linked, and goes with it. Once round first, so the
    // arena's free lists hold what one round takes.
    doc = parse("<body>");
    made = made_document(doc);
    os64_html_parser_abandon(made_parser(doc, made, 0));
    size_t nodes = doc->node_count, bytes = doc->arena_bytes, live_before = live, opened = 0;
    for (int i = 0; i < 1000; i++) {
        os64_html_parser_t *round = os64_html_parser_for_document(doc, made, 0, NULL);
        opened += round != NULL;
        os64_html_parser_abandon(round);
    }
    check(opened == 1000, "1,000 opens (%zu)", opened);
    check(doc->node_count == nodes && doc->arena_bytes == bytes && live == live_before && !made->first_child,
          "1,000 opens abandoned unparsed leave the arena as it was (nodes %zu to %zu, bytes %zu to %zu)", nodes,
          doc->node_count, bytes, doc->arena_bytes);
    // Finished with no input, the html element is linked and stays.
    os64_html_parser_finish(made_parser(doc, made, 0));
    check(made->first_child && made->first_child->tag == OS64_HTML_TAG_HTML, "finish with no input links one");
    os64_html_document_free(doc);
}

// Every allocation the made path makes, failed in turn: the constructor
// answers why, an append refuses, and nothing leaks.
static void t_made_out_of_memory(void)
{
    for (size_t at = 1;; at++) {
        size_t live_before = live;
        os64_html_document_t *doc = parse("<body><div id=host></div>");
        HNode *made = made_document(doc);
        fail_at = allocations + at;
        int64_t status = OS64_HTML_OK;
        os64_html_parser_t *p = os64_html_parser_for_document(doc, made, 0, &status);
        int64_t r1 = p ? made_append(p, "<div id=a><p>one<template><i>t") : status;
        // The move may itself be refused for memory; the parse goes on either way.
        if (p && r1 == OS64_HTML_OK && by_id(made, "a"))
            os64_html_insert(doc, id_in(doc, "host"), by_id(made, "a"), NULL);
        int64_t r2 = p && r1 == OS64_HTML_OK ? made_append(p, "</i></template>two</p><span>x</span>") : r1;
        bool failed = fail_at <= allocations;
        fail_at = 0;
        check(p || status == OS64_HTML_NO_MEMORY, "a refused constructor says why (%lld)", (long long)status);
        check(r2 == OS64_HTML_OK || r2 == OS64_HTML_NO_MEMORY, "an append refused for memory says so (%lld)",
              (long long)r2);
        if (p)
            os64_html_parser_finish(p);
        check(((HDoc *)doc)->writers == 0 && doc->refusal == OS64_HTML_OK,
              "the writer is released and the page unrefused at %zu", at);
        links_ok((HDoc *)doc, doc->document, 0);
        links_ok((HDoc *)doc, made, 0);
        os64_html_document_free(doc);
        check(live == live_before, "nothing leaks with allocation %zu failed (%zu live, %zu before)", at, live,
              live_before);
        if (!failed)
            break;
        if (at > 5000) {
            check(false, "the made path never stopped allocating");
            break;
        }
    }
}

// Text written into a moved element is told a character at a time, as the
// page parser tells it (DEBTS.md, the per-character tell): one placement for
// the text node, then one text change per character after its first. This
// counts the tells and the change-log records of one 4 KiB write, and with
// `timing` prints the host time of that write with and without a listener
// beside the page parser's time for the same bytes.
static size_t made_tells, made_tell_allocations;
static void made_count_tell(void *opaque, const os64_html_change_t *change)
{
    (void)opaque;
    (void)change;
    made_tells++;
}
static double made_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static double made_text_write(bool listen, bool read_log, size_t *records)
{
    char text[4097];
    for (size_t i = 0; i < 4096; i++)
        text[i] = 'a' + i % 26;
    text[4096] = 0;
    os64_html_document_t *doc = parse("<body><div id=host></div>");
    HNode *made = made_document(doc);
    os64_html_parser_t *p = made_parser(doc, made, 0);
    made_append(p, "<p id=open>");
    os64_html_insert(doc, id_in(doc, "host"), by_id(made, "open"), NULL);
    os64_html_reader_t *reader = read_log ? os64_html_reader_new(doc, os64_html_version(doc)) : NULL;
    if (listen)
        os64_html_observe(doc, made_count_tell, NULL);
    made_tells = 0;
    size_t before = allocations;
    double start = made_now();
    check(made_append(p, text) == OS64_HTML_OK, "a 4 KiB text write");
    double spent = made_now() - start;
    made_tell_allocations = allocations - before;
    if (records) {
        *records = 0;
        const os64_html_change_entry_t *entry = NULL;
        if (reader && os64_html_changes(reader, &entry) > 0)
            for (; entry; entry = entry->next)
                ++*records;
    }
    os64_html_observe(doc, NULL, NULL);
    os64_html_reader_free(reader);
    os64_html_parser_finish(p);
    os64_html_document_free(doc);
    return spent;
}
static void t_made_text_tells(bool timing)
{
    size_t records = 0;
    made_text_write(true, false, NULL);
    size_t tells = made_tells, heard_allocations = made_tell_allocations;
    check(tells == 4096, "one placement and 4095 text changes for 4096 characters (%zu)", tells);
    made_text_write(false, true, &records);
    printf("made text: one 4 KiB write is %zu tells to a listener (%zu allocations); a change-log reader "
           "keeps %zu records (%zu allocations)\n", tells, heard_allocations, records, made_tell_allocations);
    if (!timing)
        return;
    double quiet = 0, heard = 0, page = 0;
    char input[4200];
    strcpy(input, "<body><p>");
    for (size_t i = 0; i < 4096; i++)
        input[9 + i] = 'a' + i % 26;
    input[9 + 4096] = 0;
    for (int round = 0; round < 50; round++) {
        quiet += made_text_write(false, false, NULL);
        heard += made_text_write(true, false, NULL);
        double start = made_now();
        os64_html_document_free(parse(input));
        page += made_now() - start;
    }
    printf("made text timing (50 rounds, mean): no listener %.1f us, a listener %.1f us; "
           "the page parser's whole parse of the same text %.1f us\n",
           quiet / 50 * 1e6, heard / 50 * 1e6, page / 50 * 1e6);
}

static void t_made(void)
{
    t_made_status();
    t_made_input();
    t_made_cut();
    t_made_moves();
    t_made_beside_page();
    t_made_allocations();
    t_made_foreign();
    t_made_lifetimes();
    t_made_out_of_memory();
    t_made_text_tells(false);
}
