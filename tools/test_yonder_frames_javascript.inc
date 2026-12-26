/* A FRAME'S javascript: ADDRESS (IFRAME.md § F.12.5, as built; yonder.c
 * § A frame's javascript: address): the code runs as a task of the frame's
 * document, and a string it leaves becomes the frame's next document.
 * Values are Chrome 159's and Firefox's, which agree on every row here
 * (the frames-f3 kit's chrome_f37j.txt and chrome_f37k.txt, rows J and K);
 * where yonder differs the row says so and DEBTS.md books it. With frames
 * off an iframe is no frame and its address runs nothing. Included by
 * test_yonder_scripts_host.c after the load events' helpers it uses. */

/* The strings the frames' addresses answer, read from the page by
 * `javascript:parent.S` and its siblings: a string primitive, and no `%`
 * (a frames_js address is percent-decoded). S's own script says the
 * document's referrer and whether a global the old window held is there. */
#define FJS_PAGE FLOAD_LOG "<script>var S='<p id=x>hi</p><p id=r>-</p><script>document.getElementById(\"r\")" \
    ".textContent=document.referrer+\"|\"+window.g<\\/script>',T='<p id=x>two</p>',E=''," \
    "U='<p id=x>\\u00e9\\u4e2d</p>',ran='not run'</script>"

/* The text of element `id` in the frame of the page whose id is `frame`. */
static const char *fjs_text(const char *frame, const char *id) {
    return frames_text_in(frames_of(load_root(), frame), id);
}

/* Whether the page's record holds `line`, all of it rendered. */
static bool fjs_record_has(const char *line) {
    static char record[256 * 1024];
    yonder_diag_render(frames_diag(load_root()), record, sizeof(record));
    return strstr(record, line) != NULL;
}

/* A check of the frame whose id is `frame`; a failure shows what it saw. */
static void fjs_check(bool ok, const char *frame, const char *name) {
    check(ok, name);
    if (ok) return;
    const Page *c = frames_of(load_root(), frame);
    printf("  heard '%s'; %s: %s, x '%s', r '%s', asked %d\n", load_log(), frame, c != NULL ? c->way.url : "(none)",
           frames_text_in(c, "x"), frames_text_in(c, "r"), (int)s_frames_js);
}

/* The birth table (K21, J7): a frame born with a javascript: address
 * and `sandbox`, its load count as `log` hears it. */
static void fjs_birth(const char *sandbox, const char *address, const char *log, const char *x, const char *line,
                      const char *what) {
    char html[1024], name[200];
    snprintf(html, sizeof(html), FJS_PAGE "<iframe id=j%s%s%s src=\"%s\"></iframe><script>hear('j')</script>",
             sandbox != NULL ? " sandbox=\"" : "", sandbox != NULL ? sandbox : "", sandbox != NULL ? "\"" : "",
             address);
    load_open(html);
    fload_settle();
    Page *j = frames_of(load_root(), "j");
    snprintf(name, sizeof(name), "frames javascript birth: %s", what);
    bool ok = j != NULL && j->loaded && os64_streq(load_log(), log) && os64_streq(frames_text_in(j, "x"), x) &&
              (line == NULL || fjs_record_has(line)) && load_count_true(load_root()) && s_frames_js == 0;
    fjs_check(ok, "j", name);
    load_drop();
}

static void frames_javascript_cases(void) {
    const char *html_type = "Content-Type: text/html\r\n";
    if (!s_frames_switch) {
        load_open(FJS_PAGE "<iframe id=j src=\"javascript:parent.ran='ran';parent.S\"></iframe><script>hear('j')</script>");
        fload_settle();
        check(frames_js("note(ran)") && os64_streq(load_log(), "page,not run"),
              "frames javascript (frames off): an iframe's javascript: src runs nothing");
        load_drop();
        return;
    }

    /* J2, K21: born with one. Its string's document, about:blank, one load
     * before the page's; the sandbox rows; nothing but a string commits. */
    fjs_birth(NULL, "javascript:parent.S", "j,page", "hi", NULL,
              "a string's document, one load, before the page's (J2)");
    fjs_birth(NULL, "javascript:void 0", "j,page", "", NULL, "void 0: the birth's own load (K21)");
    fjs_birth(NULL, "javascript:throw 1", "j,page", "", NULL, "a throw: the birth's own load (K21)");
    fjs_birth("", "javascript:parent.S", "page", "", NULL,
              "sandbox \"\": the frame's origin is opaque, so nothing runs and no load comes (K21)");
    fjs_birth("allow-scripts", "javascript:parent.S", "page", "", NULL,
              "sandbox allow-scripts: no load either (K21)");
    fjs_birth("allow-same-origin", "javascript:parent.S", "j,page", "",
              "FAILED sandbox: a javascript: address (the sandbox has no allow-scripts)",
              "sandbox allow-same-origin: scripts refused, said, and the birth's load (K21)");
    fjs_birth("allow-same-origin allow-scripts", "javascript:parent.S", "j,page", "hi", NULL,
              "sandbox with both tokens: the string's document (K21)");

    /* J1, J13, K1: set on a frame born blank. The setting task still sees
     * the old body; the string's document is about:blank of the page's
     * origin, in a new window, its referrer the page's address; two loads. */
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    check(frames_js("var j=document.getElementById('j');j.contentWindow.g=1;j.src='javascript:parent.S';"
                    "note(j.contentDocument.getElementById('x')?'new':'old')") &&
          os64_streq(load_log(), "page,old"),
          "frames javascript J13: in the setting task the frame's body is still the old one");
    fload_settle();
    Page *j = frames_of(load_root(), "j");
    check(j != NULL && os64_streq(frames_text_in(j, "x"), "hi") && os64_streq(j->way.url, "about:blank") &&
          !j->frame_origin.opaque && os64_streq(j->frame_origin.host, "fixture.test") &&
          os64_streq(load_log(), "page,old,j") && load_count_true(load_root()) && s_frames_js == 0,
          "frames javascript J1: the string is the frame's document, about:blank of the page's origin, one load more");
    check(os64_streq(fjs_text("j", "r"), "http://fixture.test/p|undefined"),
          "frames javascript K1: its script runs, in a new window, its referrer the page's address");

    /* J3, J3e, J4: anything but a string navigates nothing; an empty
     * string is a document. */
    static const char *const nots[] = {"void 0", "5", "({})", "null", "new String(parent.T)", "parent.nope.x"};
    for (size_t i = 0; i < sizeof nots / sizeof nots[0]; i++) {
        char code[200], name[200];
        snprintf(code, sizeof(code), "document.getElementById('j').src='javascript:%s'", nots[i]);
        check(frames_js(code), "frames javascript J3: the page sets a javascript: address");
        fload_settle();
        snprintf(name, sizeof(name), "frames javascript J3/J4: %s navigates nothing, and no load", nots[i]);
        check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,old,j") && s_frames_js == 0,
              name);
    }
    check(frames_js("document.getElementById('j').src='javascript:parent.E'"), "frames javascript J3e: set ''");
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "") && os64_streq(load_log(), "page,old,j,j"),
          "frames javascript J3e: an empty string is an empty document, one load more");
    /* J11: the string is UTF-8. */
    check(frames_js("document.getElementById('j').src='javascript:parent.U'"), "frames javascript J11: set U");
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "\xc3\xa9\xe4\xb8\xad"),
          "frames javascript J11: the string's text survives as UTF-8");
    load_drop();

    /* J5, J5s, J5r, J8, K5: a same-origin http frame. The code runs in its
     * document; the string's document is at its CURRENT address, its
     * referrer the one the replaced document had (Chrome). */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=a src=a.html></iframe><script>hear('a')</script>");
    fload_settle();
    check(frames_js("frames[0].location.href=\"javascript:void(document.getElementById('x').textContent="
                    "location.href+'|'+(parent!==window))\""),
          "frames javascript J5r: the page sends frame a to code reading its own document");
    fload_settle();
    check(os64_streq(fjs_text("a", "x"), "http://fixture.test/a.html|true") && os64_streq(load_log(), "a,page"),
          "frames javascript J5r/J8: the code runs in the frame's document and window, and nothing loads");
    check(frames_js("frames[0].location.href='javascript:parent.S'"), "frames javascript J5: by location");
    fload_settle();
    Page *a = frames_of(load_root(), "a");
    check(a != NULL && os64_streq(a->way.url, "http://fixture.test/a.html") && os64_streq(fjs_text("a", "x"), "hi") &&
          os64_streq(fjs_text("a", "r"), "http://fixture.test/p|undefined") && os64_streq(load_log(), "a,page,a"),
          "frames javascript J5/K5: the string's document is at the frame's address, its referrer the page's, one load");
    check(frames_js("document.getElementById('a').src='javascript:parent.T'"), "frames javascript J5s: by src");
    fload_settle();
    check(os64_streq(fjs_text("a", "x"), "two") && os64_streq(load_log(), "a,page,a,a"),
          "frames javascript J5s: by src the same");
    load_drop();

    /* K22: the frame's own script asks; the referrer is still the one the
     * replaced document had, not the asker's address. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=a src=a.html></iframe><script>hear('a')</script>");
    fload_settle();
    check(fjs_in_frame("a", "location.href='javascript:parent.S'"), "frames javascript K22: a's own script asks");
    fload_settle();
    check(os64_streq(fjs_text("a", "x"), "hi") && os64_streq(fjs_text("a", "r"), "http://fixture.test/p|undefined"),
          "frames javascript K22: asked by the frame itself, the referrer is the replaced document's");
    load_drop();

    /* J6, K6r, K6h, K6x: a cross-origin frame. src: nothing, no load, no
     * line. Location by href or replace(), the scheme in any case: a
     * SecurityError at the setter, nothing queued. */
    fake_answer(NULL, "https://other.test/b.html", 200, html_type, "<p id=x>b</p>");
    load_open(FJS_PAGE "<iframe id=b src=https://other.test/b.html></iframe><script>hear('b')</script>");
    fload_settle();
    check(frames_js("document.getElementById('b').src=\"javascript:'<p id=x>ran</p>'\""),
          "frames javascript J6: the page sets a cross-origin frame's src to javascript:");
    fload_settle();
    check(os64_streq(fjs_text("b", "x"), "b") && os64_streq(load_log(), "b,page") && s_frames_js == 0 &&
          !fjs_record_has("javascript: address"),
          "frames javascript J6: a cross-origin frame's src runs nothing, loads nothing and says nothing");
    check(frames_js("var w=frames[0];try{w.location.href='javascript:void 0'}catch(e){note(e.name)}"
                    "try{w.location.href='JavaScript:void 0'}catch(e){note(e.name)}"
                    "try{w.location.replace(\"javascript:'<p id=x>ran</p>'\")}catch(e){note(e.name)}"),
          "frames javascript K6: the page sends a cross-origin frame's location to javascript:");
    fload_settle();
    check(os64_streq(load_log(), "b,page,SecurityError,SecurityError,SecurityError") &&
          os64_streq(fjs_text("b", "x"), "b") && s_frames_js == 0,
          "frames javascript K6r/K6h/K6x: by href and replace, any case: a SecurityError, and no load");
    load_drop();

    /* R3 and R3b need the asking task and the next to run before the
     * frame's turn comes round: the asker is frame k, after j in tree
     * order, so the rotation serves the page next and j last. */
    load_open(FJS_PAGE "<iframe id=j></iframe><iframe id=k></iframe><script>hear('j')</script>");
    fload_settle();
    /* R3 (J15 across tasks): asked while one waits, the second is dropped. */
    check(fjs_in_frame("k", "parent.document.getElementById('j').src='javascript:parent.S'"),
          "frames javascript R3: frame k asks j for S");
    frames_turn();
    check(frames_js("document.getElementById('j').src='javascript:parent.T'"),
          "frames javascript R3: then the page asks j for T, before j's turn");
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,j") && s_frames_js == 0,
          "frames javascript R3: the first commits, the second is dropped");
    /* R3b (K17 across tasks): a navigation that begins while the code
     * waits cancels it: it never runs. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    check(fjs_in_frame("k", "parent.document.getElementById('j').src=\"javascript:parent.ran='ran';parent.T\""),
          "frames javascript R3b: frame k asks j for code");
    frames_turn();
    check(frames_js("document.getElementById('j').src='a.html'"),
          "frames javascript R3b: then the page sends j to a.html, before j's turn");
    fload_settle();
    check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "a") &&
          os64_streq(load_log(), "page,j,j,not run") && s_frames_js == 0 && load_count_true(load_root()),
          "frames javascript R3b: the code never runs, and the frame ends on a.html");
    load_drop();

    /* J15, K17 in one task: a frame performs its last src set of a task
     * (DEBTS.md: Chrome commits the first of two javascript: sets). */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    check(frames_js("var j=document.getElementById('j');j.src='javascript:parent.S';j.src='javascript:parent.T'"),
          "frames javascript J15: two sets in one task");
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "two") && os64_streq(load_log(), "page,j"),
          "frames javascript J15: yonder performs the last set of the task");
    check(frames_js("var j=document.getElementById('j');j.src=\"javascript:parent.ran='ran';parent.T\";"
                    "j.src='a.html'"),
          "frames javascript K17: javascript: then a.html in one task");
    fload_settle();
    check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "a") &&
          os64_streq(load_log(), "page,j,j,not run"),
          "frames javascript K17: the code never runs, and the frame ends on a.html");
    load_drop();

    /* J16, Q1: a load in hand when the string comes back drops the string
     * (DEBTS.md: Chrome shows it first, then the load's document). */
    fake_answer(NULL, "http://fixture.test/slow.html", 200, html_type, "<p id=x>slow</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    s_frames_slow_url = "http://fixture.test/slow.html";
    check(frames_js("document.getElementById('j').src='slow.html'"), "frames javascript Q1: j sent to slow.html");
    fload_settle();
    check(frames_js("document.getElementById('j').src=\"javascript:parent.ran='ran';parent.T\""),
          "frames javascript Q1: then to code, the load still out");
    fload_settle();
    j = frames_of(load_root(), "j");
    check(j != NULL && j->load != NULL && s_frames_js == 0 && frames_js("note(ran)") &&
          os64_streq(load_log(), "page,ran"),
          "frames javascript Q1: the code runs, its string dropped for the load in hand");
    s_frames_slow_url = NULL;
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "slow") && os64_streq(load_log(), "page,ran,j"),
          "frames javascript Q1: the frame ends on the load's document");
    load_drop();

    /* K18: the code removes its own frame; K19: it navigates its frame,
     * then answers a string, which the load drops. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    check(frames_js("document.getElementById('j').src=\"javascript:parent.ran='ran';frameElement.remove();parent.T\""),
          "frames javascript K18: the code removes its own frame");
    fload_settle();
    check(frames_js("note(ran)") && frames_of(load_root(), "j") == NULL && os64_streq(load_log(), "page,ran") &&
          s_frames_js == 0 && load_count_true(load_root()),
          "frames javascript K18: it ran, the frame is gone and its string with it");
    load_drop();
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    check(frames_js("document.getElementById('j').src=\"javascript:location.href='a.html';parent.T\""),
          "frames javascript K19: the code sends its frame to a.html, then answers a string");
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "a") && os64_streq(load_log(), "page,j") && s_frames_js == 0,
          "frames javascript K19: the frame ends on a.html, the string dropped");
    load_drop();

    /* K20: the code navigates its frame's PARENT, then answers a string. */
    fake_answer(NULL, "http://fixture.test/mid.html", 200, html_type, "<iframe id=f></iframe>");
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=m src=mid.html></iframe><script>hear('m')</script>");
    fload_settle();
    check(frames_js("document.getElementById('m').contentDocument.getElementById('f').src="
                    "\"javascript:parent.location.href='a.html';'<p id=x>k20</p>'\""),
          "frames javascript K20: the page sets m's frame to code that navigates m");
    fload_settle();
    Page *m = frames_of(load_root(), "m");
    check(m != NULL && os64_streq(m->way.url, "http://fixture.test/a.html") && os64_streq(fjs_text("m", "x"), "a") &&
          os64_streq(load_log(), "m,page,m") && s_frames_js == 0 && load_count_true(load_root()),
          "frames javascript K20: the parent ends on a.html, one load more, nothing of the string left");
    load_drop();

    /* Q4: a same-origin assign() is untouched. */
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    check(frames_js("frames[0].location.assign('javascript:parent.S')"), "frames javascript Q4: a same-origin assign");
    fload_settle();
    check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,j"),
          "frames javascript Q4: a same-origin assign() to javascript: runs and commits");
    load_drop();

    /* Scripts stopped: a frame born after the page's scripts ran out runs
     * nothing, says so, and has its birth's load. */
    pool_open = true; g.pool = (os64_work_pool_t *)&pool_fake;
    loop_page("<script>for(;;){}</script><iframe id=j src=\"javascript:'<p id=x>s</p>'\"></iframe>");
    stream_turn();
    clock_step = 1000;
    stream_turn();
    clock_step = 0;
    fload_settle();
    j = frames_of(load_root(), "j");
    check(j != NULL && j->loaded && os64_streq(frames_text_in(j, "x"), "") && s_frames_js == 0 &&
          fjs_record_has("FAILED navigation: not run: this page's scripts have stopped") &&
          !yonder_scripts_alive(page_scripts(load_root())),
          "frames javascript (d): the page's scripts stopped, nothing runs and the record says so");
    load_drop();

    /* Scripts off: nothing runs, nothing is said, the birth's load. */
    frames_load_page("<iframe id=j src=\"javascript:'<p id=x>s</p>'\"></iframe>", "https://fixture.test/page", false);
    frames_scripts_settle();
    j = frames_of(&g.page, "j");
    check(j != NULL && j->loaded && os64_streq(frames_text_in(j, "x"), "") && s_frames_js == 0 &&
          !fjs_record_has("javascript"),
          "frames javascript (d): scripts off, nothing runs and nothing is said");
    frames_load_drop();

    /* REFUSAL: every allocation from the ask to the string's document,
     * refused in turn: the frame shows the string or is left as it was
     * (a failure's empty document included), the counts true, and the
     * page's drop gives the heap back. */
    {
        unsigned committed = 0, left = 0, rows = 0;
        char name[200];
        for (size_t cut = 0; cut <= 6000; cut++) {
            size_t before = live;
            load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
            fload_settle();
            check(frames_js("document.getElementById('j').src='javascript:parent.T'"), "frames javascript refusal: set");
            if (cut != 0) cut_arm(&engine_cut, attempts + cut);
            fload_settle();
            bool reached = cut != 0 && cut_end(&engine_cut);
            const char *x = fjs_text("j", "x");
            bool shown = os64_streq(x, "two");
            if (shown) committed++; else left++;
            snprintf(name, sizeof(name), "frames javascript refusal %zu: the string's document or the old one, the counts true",
                     cut);
            check((shown || os64_streq(x, "")) && s_frames_js == 0 && load_count_true(load_root()), name);
            load_drop();
            snprintf(name, sizeof(name), "frames javascript refusal %zu: the page's drop gives the heap back", cut);
            check(cut == 0 || live == before, name);
            if (cut == 0) {
                check(shown, "frames javascript refusal: uncut, the string commits");
                continue;
            }
            if (!reached) break;
            rows++;
        }
        printf("frames javascript refusal: %u allocations refused in turn; %u showed the string, %u the old document\n",
               rows, committed, left);
        check(rows > 0 && left > 0 && committed > 1, "frames javascript refusal: the sweep reached the ask's allocations");
    }
}
