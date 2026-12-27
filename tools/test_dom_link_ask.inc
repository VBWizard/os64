/* A LINK IS READ ONCE, when its click's listeners have run
 * (os64_dom_navigation_t.link; os64_page_link_ask): what a script does to
 * the link after that, or to the document round it, changes nothing the
 * host follows. The rows are Chrome 159's. */
#define LINK_PAGE "https://example.test/dir/page.html"
#define LINK_HTML "<!doctype html><html><head></head><body><a id=a href=first target=t rel='nofollow NoReferrer' " \
    "download=n.txt>x</a><a id=b href=second>y</a><div id=here>here</div></body></html>"

typedef struct {
    const char *name, *script;
    const char *url, *target, *rel, *download;  /* `url` NULL: nothing asked */
} LinkRow;

static bool link_text_is(const char *got, const char *want)
{
    return got == NULL || want == NULL ? got == want : strcmp(got, want) == 0;
}

static bool link_taken(DomFixture *f, os64_page_link_ask_t **link)
{
    os64_dom_navigation_t ask;
    bool asked = os64_dom_take_navigation(f->binding, &ask);
    check(!asked || (ask.kind == OS64_DOM_NAVIGATE_FOLLOW && ask.node == NULL && ask.submitter == NULL && !ask.url[0]),
          "link ask: a click asks for a link followed, and holds no node");
    os64_dom_blob_release(ask.blob);
    *link = ask.link;
    return asked;
}

static void link_read_cases(void)
{
#define LINK_FIRST "https://example.test/dir/first", "t", "nofollow NoReferrer", "n.txt"
    static const LinkRow rows[] = {
        {"kept", "a.click()", LINK_FIRST},
        {"removed after", "a.click();a.remove()", LINK_FIRST},
        {"removed in a listener", "a.onclick=()=>a.remove();a.click()", LINK_FIRST},
        {"removed before", "a.remove();a.click()", LINK_FIRST},
        {"the page emptied after", "a.click();document.documentElement.innerHTML=''", LINK_FIRST},
        {"clicked by dispatchEvent, then removed",
         "a.dispatchEvent(new MouseEvent('click',{bubbles:true,cancelable:true}));a.remove()", LINK_FIRST},
        {"never in the page", "const n=document.createElement('a');n.href='made';n.click()",
         "https://example.test/dir/made", NULL, NULL, NULL},
        {"everything changed in a listener",
         "a.onclick=()=>{a.href='heard';a.target='u';a.rel='opener';a.download='m.txt'};a.click()",
         "https://example.test/dir/heard", "u", "opener", "m.txt"},
        {"everything changed after", "a.click();a.href='after';a.target='u';a.rel='opener';a.download='m.txt'",
         LINK_FIRST},
        {"every attribute gone after", "a.click();for(const n of ['href','target','rel','download'])a.removeAttribute(n)",
         LINK_FIRST},
        {"moved in the page after", "a.click();document.getElementById('here').appendChild(a)", LINK_FIRST},
        {"moved to another document after",
         "a.click();document.implementation.createHTMLDocument('').body.appendChild(a)", LINK_FIRST},
        {"none of the four before, all after", "b.click();b.target='u';b.rel='noreferrer';b.download=''",
         "https://example.test/dir/second", NULL, NULL, NULL},
        {"a bare download", "b.download='';b.click();b.remove()", "https://example.test/dir/second", NULL, NULL, ""},
        {"a base made after", "a.click();const e=document.createElement('base');e.href='/other/';e.target='v';"
         "document.head.appendChild(e)", LINK_FIRST},
        {"a base there at the click, gone after",
         "const e=document.createElement('base');e.href='/other/';e.target='v';document.head.appendChild(e);"
         "a.click();e.remove()", "https://example.test/other/first", "t", "nofollow NoReferrer", "n.txt"},
        {"a base's target, for a link with none",
         "const e=document.createElement('base');e.target='v';document.head.appendChild(e);b.click();e.remove()",
         "https://example.test/dir/second", "v", NULL, NULL},
        {"an empty target of its own over a base's",
         "const e=document.createElement('base');e.target='v';document.head.appendChild(e);b.target='';b.click()",
         "https://example.test/dir/second", "", NULL, NULL},
        {"a script's address, changed after", "a.href='javascript:one()';a.click();a.href='javascript:two()'",
         "javascript:one()", "t", "nofollow NoReferrer", "n.txt"},
        {"an area", "const n=document.createElement('area');n.href='map';n.rel='noreferrer';document.body.appendChild(n);"
         "n.click();n.remove()", "https://example.test/dir/map", NULL, "noreferrer", NULL},
        {"two clicked, both removed", "a.click();a.remove();b.click();b.remove()",
         "https://example.test/dir/second", NULL, NULL, NULL},
        {"an address, then a link", "location.href='/loc';b.click();b.remove()",
         "https://example.test/dir/second", NULL, NULL, NULL},
        {"cancelled, then removed", "a.onclick=e=>e.preventDefault();a.click();a.remove()", NULL, NULL, NULL, NULL},
        {"its href gone in a listener", "a.onclick=()=>a.removeAttribute('href');a.click()", NULL, NULL, NULL, NULL},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        DomFixture f = event_fixture(LINK_HTML, LINK_PAGE);
        if (!fixture_ready(&f)) return;
        char source[1024], name[160];
        snprintf(source, sizeof(source), "{const a=document.getElementById('a'),b=document.getElementById('b');%s}",
                 rows[i].script);
        snprintf(name, sizeof(name), "link ask: %s", rows[i].name);
        dom_script(&f, source, name);
        os64_page_link_ask_t *link;
        bool asked = link_taken(&f, &link);
        bool right = rows[i].url == NULL ? !asked
                     : asked && link != NULL && link->href.refused == OS64_PAGE_REASON_OK &&
                       link_text_is(link->href.url, rows[i].url) && link_text_is(link->target, rows[i].target) &&
                       link_text_is(link->rel, rows[i].rel) && link_text_is(link->download, rows[i].download);
        if (!right)
            fprintf(stderr, "%s: asked %d url %s target %s rel %s download %s\n", name, asked,
                    link != NULL && link->href.url ? link->href.url : "-", link != NULL && link->target ? link->target : "-",
                    link != NULL && link->rel ? link->rel : "-", link != NULL && link->download ? link->download : "-");
        check(right, name);
        os64_page_link_ask_free(link);
        fixture_free(&f);
    }
#undef LINK_FIRST
}

/* The ask outlives the link: one no script has named goes from memory as it
 * leaves the page, while the ask still waits. (A node a script has named
 * keeps its wrapper, and so its storage, until the binding ends.) */
static void link_reclaimed_case(void)
{
    DomFixture f = event_fixture("<!doctype html><html><body><p id=p><a href=first target=t><i id=i>x</i></a></p>"
                                 "</body></html>", LINK_PAGE);
    if (!fixture_ready(&f)) return;
    size_t nodes = f.document->node_count;
    dom_script(&f, "{const i=document.getElementById('i');i.click();i.remove();"
               "document.getElementById('p').textContent=''}", "link ask: reclaimed.js");
    os64_js_outcome_t gc;
    JS_RunGC(JS_GetRuntime(os64_js_context(f.runtime, OS64_JS_ABI_ID, &gc)));
    check(f.document->node_count == nodes - 1, "link ask: the removed link is reclaimed, the ask waiting");
    os64_page_link_ask_t *link;
    check(link_taken(&f, &link) && link != NULL && link_text_is(link->href.url, "https://example.test/dir/first") &&
          link_text_is(link->target, "t"), "link ask: it is whole after its link was reclaimed");
    os64_page_link_ask_free(link);
    fixture_free(&f);
}

/* An ask nobody took goes with what replaced it, or with the binding: the
 * fixture's end counts every allocation. */
static void link_dropped_cases(void)
{
    DomFixture f = event_fixture(LINK_HTML, LINK_PAGE);
    if (!fixture_ready(&f)) return;
    os64_dom_navigation_t ask;
    dom_script(&f, "document.getElementById('a').click();location.href='/loc'", "link ask: an address after it.js");
    check(os64_dom_take_navigation(f.binding, &ask) && ask.kind == OS64_DOM_NAVIGATE_URL && ask.link == NULL &&
          !strcmp(ask.url, "https://example.test/loc"), "link ask: an address asked for after it takes its place whole");
    dom_script(&f, "document.getElementById('b').click();document.getElementById('b').remove()",
               "link ask: never taken.js");
    fixture_free(&f);
}

/* No length is cut: an address past what one may be is refused by name,
 * and the longest there is, a long fragment and long words are whole. */
static void link_long_cases(void)
{
    static const struct { const char *name, *make; os64_page_reason_t refused; size_t url, fragment, target; } rows[] = {
        {"the longest address", "a.href='/'+'p'.repeat(8191-21)", OS64_PAGE_REASON_OK, 8191, 0, 1},
        {"one byte longer", "a.href='/'+'p'.repeat(8192-21)", OS64_PAGE_REASON_TOO_LONG, 0, 0, 1},
        {"a long fragment", "a.href='x#'+'f'.repeat(100000)", OS64_PAGE_REASON_OK, 26, 100000, 1},
        {"a long target", "a.target='t'.repeat(70000)", OS64_PAGE_REASON_OK, 30, 0, 70000},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        DomFixture f = event_fixture(LINK_HTML, LINK_PAGE);
        if (!fixture_ready(&f)) return;
        char source[256], name[96];
        snprintf(source, sizeof(source), "{const a=document.getElementById('a');%s;a.click();a.remove()}", rows[i].make);
        snprintf(name, sizeof(name), "link ask: %s", rows[i].name);
        dom_script(&f, source, name);
        os64_page_link_ask_t *link;
        bool asked = link_taken(&f, &link) && link != NULL;
        size_t url = asked && link->href.url != NULL ? strlen(link->href.url) : 0;
        size_t fragment = asked && link->href.fragment != NULL ? strlen(link->href.fragment) : 0;
        size_t target = asked && link->target != NULL ? strlen(link->target) : 0;
        if (asked && (link->href.refused != rows[i].refused || url != rows[i].url || fragment != rows[i].fragment))
            fprintf(stderr, "%s: refused %d url %zu fragment %zu\n", name, link->href.refused, url, fragment);
        check(asked && link->href.refused == rows[i].refused && url == rows[i].url && fragment == rows[i].fragment &&
              target == rows[i].target, name);
        os64_page_link_ask_free(link);
        fixture_free(&f);
    }
}

/* Each allocation the read makes refused in turn: an ask with no link, and
 * the ask after it is whole. The read is made once by itself to count its
 * allocations, and is the first thing an ask allocates for. */
static void link_sweep_case(void)
{
    DomFixture f = event_fixture(LINK_HTML, LINK_PAGE);
    if (!fixture_ready(&f)) return;
    size_t start = attempts;
    os64_page_link_ask_t *whole = os64_page_link_ask(f.document, LINK_PAGE, LINK_PAGE,
                                                     native_id(f.document->document, "a"));
    size_t count = attempts - start;
    check(whole != NULL && count > 1, "link ask: the read allocates");
    os64_page_link_ask_free(whole);
    for (size_t cut = 1; cut <= count; cut++) {
        size_t held = live;
        cut_arm(&engine_cut, attempts + cut);
        d_navigate(f.binding, OS64_DOM_NAVIGATE_FOLLOW, native_id(f.document->document, "a"), NULL, NULL, 0);
        cut_disarm(&engine_cut);
        os64_page_link_ask_t *link;
        check(link_taken(&f, &link) && link == NULL, "link ask: with no memory it is asked with no link read");
        check(live == held, "link ask: a refused read leaves nothing allocated");
        d_navigate(f.binding, OS64_DOM_NAVIGATE_FOLLOW, native_id(f.document->document, "a"), NULL, NULL, 0);
        check(link_taken(&f, &link) && link != NULL && link_text_is(link->href.url, "https://example.test/dir/first"),
              "link ask: the ask after a refused one is whole");
        os64_page_link_ask_free(link);
        dom_sweeps++;
    }
    fixture_free(&f);
}

static void dom_link_ask_cases(void)
{
    link_read_cases();
    link_reclaimed_case();
    link_dropped_cases();
    link_long_cases();
    link_sweep_case();
}
