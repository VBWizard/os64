/* A FRAME'S javascript: ADDRESS (IFRAME.md and yonder.c, § A frame's
 * javascript: address): the code runs as a task of the frame's
 * document, and a string it leaves becomes the frame's next document.
 * Values are Chrome 159's (the frames-f3 kit's chrome_f37j.txt to
 * chrome_f37z.txt, rows J to Z); Firefox's are beside them and differ on
 * some rows. Where yonder differs from Chrome the row says so and
 * DEBTS.md books it. With frames off an iframe is no frame and its address
 * runs nothing. Included by test_yonder_scripts_host.c after the load
 * events' helpers it uses. */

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

/* The page's frame `id`, and a task of its document running `code`, its
 * host made if no script of its own has yet. */
static bool fjs_in_frame(const char *id, const char *code) {
    char address[2048];
    Page *c = frames_of(load_root(), id);
    snprintf(address, sizeof(address), "javascript:void(function(){%s}())", code);
    return c != NULL && yonder_scripts_address(frame_join(c), address, NULL) && script_turn();
}

/* `text` as the value of a double-quoted attribute, or as the body of a
 * data: address; both from one ring of buffers, for a few nested uses. */
static char *fjs_ring(void) {
    static char ring[6][8192];
    static unsigned at;
    return ring[at++ % 6];
}
static const char *fjs_attr(const char *text) {
    char *out = fjs_ring();
    size_t n = 0;
    for (; *text != '\0' && n + 8 < 8192; text++) {
        const char *put = *text == '&' ? "&amp;" : *text == '"' ? "&quot;" : NULL;
        if (put != NULL) n += (size_t)snprintf(out + n, 8192 - n, "%s", put);
        else out[n++] = *text;
    }
    out[n] = '\0';
    return out;
}
static const char *fjs_percent(const char *text) {
    char *out = fjs_ring();
    size_t n = 0;
    for (; *text != '\0' && n + 4 < 8192; text++)
        n += (size_t)snprintf(out + n, 8192 - n, "%%%02X", (unsigned char)*text);
    out[n] = '\0';
    return out;
}

/* WHOSE ORIGIN AN ASK IS JUDGED BY (Page § frame_js_origin), rows U: each
 * kind of document that makes frame j, with each way of asking j for code
 * that leaves a string. The first two ways differ only in whether a script
 * of the maker has run, so in whether it has a binding when j is born; an
 * opaque origin is named by its binding, and the answer is the same with
 * none. The third has no script at all but the iframe's `onload`. */
static void fjs_open_at(const char *html, bool file) {
    if (file) {
        stream_window();
        g.scripts_on = true;
        g.script_ms = 5000;
        slurp_path = "/home/page.html";
        slurp_bytes = html;
        open_address(slurp_path, NAV_GO, NULL, NULL);
    } else {
        loop_asked = loop_final = "https://fixture.test/page.html";
        load_open(html);
        loop_asked = loop_final = NULL;
    }
    fload_settle();
    slurp_path = NULL;
}
static void fjs_origin_cases(void) {
#define FJS_J "javascript:'<p id=x>str</p>'"
    /* `loads`: what the iframe hears when the string shows, one L a load,
     * its birth's among them; one less when nothing runs. NULL: nobody
     * listens. */
#define FJS_O "<p id=o></p>"
#define FJS_L " onload=\"document.getElementById('o').textContent+='L'\""
    static const struct { const char *name, *html, *loads; } ways[] = {
        {"its markup, no script run", "<iframe id=j src=\"" FJS_J "\"></iframe>", NULL},
        {"its markup, a script run before", "<script>1</script><iframe id=j src=\"" FJS_J "\"></iframe>", NULL},
        {"its markup, the iframe's onload heard", FJS_O "<iframe id=j src=\"" FJS_J "\"" FJS_L "></iframe>", "L"},
        {"its script, by src", FJS_O "<iframe id=j" FJS_L "></iframe><script>addEventListener('load',function(){"
         "document.getElementById('j').src=\"" FJS_J "\"})</script>", "LL"},
        {"its script, by location", FJS_O "<iframe id=j" FJS_L "></iframe><script>addEventListener('load',function(){"
         "frames[0].location.href=\"" FJS_J "\"})</script>", "LL"},
        {"its script, over a string's document", FJS_O "<iframe id=j src=\"javascript:'<p id=x>old</p>'\"" FJS_L "></iframe>"
         "<script>addEventListener('load',function(){document.getElementById('j').src=\"" FJS_J "\"})</script>", "LL"},
        {"the frame's own location", FJS_O "<iframe id=j srcdoc=\"<script>addEventListener('load',function(){postMessage(1,'*')});"
         "addEventListener('message',function(){location.href=&quot;" FJS_J "&quot;})</script>\"" FJS_L "></iframe>", "LL"},
        {"a sibling's script, by src", FJS_O "<iframe id=j" FJS_L "></iframe><iframe srcdoc=\"<script>parent.document."
         "getElementById('j').src=&quot;" FJS_J "&quot;</script>\"></iframe>", "LL"},
        {"a sibling's script, by location", FJS_O "<iframe id=j" FJS_L "></iframe><iframe srcdoc=\"<script>"
         "parent.frames[0].location.href=&quot;" FJS_J "&quot;</script>\"></iframe>", "LL"},
        {"its script, by window.open and the frame's name", FJS_O "<iframe id=j name=nm" FJS_L "></iframe><script>"
         "addEventListener('load',function(){try{window.open(\"" FJS_J "\",'nm')}catch(e){}})</script>", "LL"},
    };
    enum { PAGE, SRCDOC, DATA, BOXED, FETCHED, STRING, MAKERS };
    static const char *const makers[MAKERS] = {"the page", "its srcdoc frame", "its data: frame",
                                               "its frame sandboxed without allow-same-origin", "its fetched frame",
                                               "its frame of a string's document"};
    for (int file = 0; file < 2; file++)
        for (int m = 0; m < MAKERS; m++)
            for (size_t w = 0; w < sizeof ways / sizeof ways[0]; w++) {
                static char html[16384];
                char name[300];
                const char *body = ways[w].html;
                switch (m) {
                case PAGE:    snprintf(html, sizeof(html), "%s", body); break;
                case SRCDOC:  snprintf(html, sizeof(html), "<iframe id=k srcdoc=\"%s\"></iframe>", fjs_attr(body)); break;
                case DATA:    snprintf(html, sizeof(html), "<iframe id=k src=\"data:text/html,%s\"></iframe>",
                                       fjs_percent(body)); break;
                case BOXED:   snprintf(html, sizeof(html), "<iframe id=k sandbox=allow-scripts srcdoc=\"%s\"></iframe>",
                                       fjs_attr(body)); break;
                case STRING:  snprintf(html, sizeof(html), "<iframe id=k src=\"javascript:unescape('%s')\"></iframe>",
                                       fjs_percent(fjs_percent(body))); break;
                default:      snprintf(html, sizeof(html), "<iframe id=k src=k.html></iframe>");
                              if (file) fake_put("/home/k.html", body, strlen(body));
                              else fake_answer(NULL, "https://fixture.test/k.html", 200, "Content-Type: text/html\r\n", body);
                }
                fjs_open_at(html, file);
                Page *k = m == PAGE ? load_root() : frames_of(load_root(), "k");
                Page *j = k != NULL ? frames_of(k, "j") : NULL;
                /* A sandboxed maker's frame has an opaque origin of its
                 * own, so only its birth's ask and its own run; and a
                 * file's document's string has a new one, so a second ask
                 * does not. */
                bool runs = m != BOXED || w <= 2 || w == 5 || w == 6;
                bool apart = w == 5 && (m == BOXED || (file && m != DATA));
                const char *x = !runs ? "" : apart ? "old" : "str";
                snprintf(name, sizeof(name), "frames javascript U: %s page, %s asks, %s: %s", file ? "a file:" : "an https",
                         makers[m], ways[w].name, runs && !apart ? "the string shows" : "nothing runs");
                bool ok = j != NULL && os64_streq(frames_text_in(j, "x"), x) && s_frames_js == 0 &&
                          load_count_true(load_root()) &&
                          (ways[w].loads == NULL || os64_streq(frames_text_in(k, "o"), ways[w].loads + !(runs && !apart)));
                check(ok, name);
                if (!ok)
                    fprintf(stderr, "  x '%s', o '%s', asked %d\n", j != NULL ? frames_text_in(j, "x") : "(no j)",
                            k != NULL ? frames_text_in(k, "o") : "", (int)s_frames_js);
                load_drop();
            }
    /* Two documents of opaque origins of their own: a frame whose own
     * sandbox refuses it an origin, a file: page's file: frame and a data:
     * frame, each asked by the page's `src`. */
    static const struct { const char *name, *html; } others[] = {
        {"a sandboxed frame at its birth", "<iframe id=j sandbox=allow-scripts src=\"" FJS_J "\"></iframe>"},
        {"a file: frame", "<iframe id=j src=k.html></iframe><script>addEventListener('load',function(){"
         "document.getElementById('j').src=\"" FJS_J "\"})</script>"},
        {"a data: frame", "<iframe id=j src=\"data:text/html,<p id=y>old</p>\"></iframe><script>"
         "addEventListener('load',function(){document.getElementById('j').src=\"" FJS_J "\"})</script>"},
    };
    for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) {
        char name[200];
        fake_put("/home/k.html", "<p id=y>old</p>", 15);
        fjs_open_at(others[i].html, true);
        const Page *j = frames_of(load_root(), "j");
        snprintf(name, sizeof(name), "frames javascript U: a file: page's src asks %s: nothing runs", others[i].name);
        check(j != NULL && os64_streq(frames_text_in(j, "x"), "") && (i == 0 || os64_streq(frames_text_in(j, "y"), "old")) &&
              s_frames_js == 0 && load_count_true(load_root()), name);
        load_drop();
    }
    /* What a string's document is on each page (rows U2): of the page's
     * origin, or on a file: page a file's of its own, which has storage
     * and which neither side reaches from the other. */
    for (int file = 0; file < 2; file++) {
        fjs_open_at("<p id=out>-</p><script>var S=\"<p id=x>-</p><script>var r=[self.origin];"
                         "try{r.push(parent.document.URL.slice(0,5))}catch(e){r.push(e.name)}"
                         "try{localStorage.length;r.push('store')}catch(e){r.push(e.name)}"
                         "document.getElementById('x').textContent=r.join('|')<\\/script>\"</script>"
                         "<iframe id=j src='javascript:parent.S'></iframe>", file);
        (void)frames_js("var j=document.getElementById('j'),r=[String(j.contentDocument&&j.contentDocument.URL)];"
                        "try{r.push(frames[0].document.URL)}catch(e){r.push(e.name)}"
                        "document.getElementById('out').textContent=r.join('|')");
        const char *own = fjs_text("j", "x"), *page = frames_text_in(load_root(), "out");
        bool ok = os64_streq(own, file ? "null|SecurityError|store" : "https://fixture.test|https|store") &&
                  os64_streq(page, file ? "null|SecurityError" : "about:blank|about:blank");
        check(ok, file ? "frames javascript U2: a file: page's string is a file's document of its own origin"
                       : "frames javascript U2: an https page's string is of the page's origin");
        if (!ok) fprintf(stderr, "  the string says '%s', the page '%s'\n", own, page);
        load_drop();
    }
#undef FJS_J
#undef FJS_O
#undef FJS_L
}

/* An iframe in a document whose sandbox refuses it an origin (rows U4):
 * by the maker's `sandbox`, the iframe's own, and when its code is asked.
 * The code writes what it sees of itself and its parent, and so does its
 * string's document; the maker hears the iframe's loads in `o`. */
static void fjs_sandboxed_cases(void) {
#define FJS_SEES(as) "var " as "=self.origin;try{parent.document;" as "+=&quot; reaches&quot;}catch(e){" as "+=&quot; &quot;+e.name}"
#define FJS_CODE "javascript:" FJS_SEES("a") "'<p id=x>'+a+'</p><p id=d>-</p><script>" FJS_SEES("b") \
    "document.getElementById(&quot;d&quot;).textContent=b</script>'"
#define FJS_HEAR " onload=\"document.getElementById('o').textContent+='L'\""
#define FJS_BORN(own) "<p id=o></p><iframe id=j" own " src=\"" FJS_CODE "\"" FJS_HEAR "></iframe>"
    /* A script's turn: `C` the code, `f` an iframe not yet inserted. */
#define FJS_MADE(act) "<p id=o></p><p id=c hidden title=\"" FJS_CODE "\"></p><script>" \
    "var C=document.getElementById('c').title,f=document.createElement('iframe'),o=document.getElementById('o');" \
    "f.id='j';f.onload=function(){o.textContent+='L'};function later(g){addEventListener('load',g)}" act "</script>"
#define FJS_PUT "document.documentElement.appendChild(f);"
    static const char apart[] = "null SecurityError";
    static const struct { const char *name, *maker, *body, *sees, *hears; bool said; } rows[] = {
        {"its markup", "allow-scripts", FJS_BORN(""), apart, "L", false},
        {"the iframe's own allow-scripts", "allow-scripts", FJS_BORN(" sandbox=allow-scripts"), "", "", false},
        {"the iframe's own allow-scripts allow-same-origin", "allow-scripts",
         FJS_BORN(" sandbox=\"allow-scripts allow-same-origin\""), apart, "L", false},
        /* Its maker runs a script, or nobody would hear the load (DEBTS.md). */
        {"the iframe's own allow-same-origin", "allow-scripts", FJS_BORN(" sandbox=allow-same-origin") "<script>0</script>", "",
         "L", true},
        {"the iframe's own empty sandbox", "allow-scripts", FJS_BORN(" sandbox=\"\""), "", "", false},
        {"a maker with an empty sandbox", "", FJS_BORN(""), "", "", true},
        {"a maker with allow-popups alone", "allow-popups", FJS_BORN(""), "", "", true},
        {"a script's iframe, src before its insertion", "allow-scripts", FJS_MADE("f.src=C;" FJS_PUT), apart, "L", false},
        {"a script's iframe, src after, the same task", "allow-scripts", FJS_MADE(FJS_PUT "f.src=C;"), "", "L", false},
        {"a script's iframe, src later", "allow-scripts", FJS_MADE(FJS_PUT "later(function(){f.src=C})"), "", "L", false},
        {"a script's iframe, its location later", "allow-scripts",
         FJS_MADE(FJS_PUT "later(function(){try{f.contentWindow.location.href=C}catch(e){o.textContent+=e.name}})"), "",
         "LSecurityError", false},
        {"born with code, other code later", "allow-scripts",
         FJS_MADE("f.src='javascript:1';" FJS_PUT "later(function(){f.src=C})"), "", "L", false},
        {"inserted with a 204's address, code later", "allow-scripts",
         FJS_MADE("f.src='https://fixture.test/nc.php';" FJS_PUT "later(function(){f.src=C})"), "", "", false},
        {"inserted with a data: that is no page, code later", "allow-scripts",
         FJS_MADE("f.src='data:application/zip,x';" FJS_PUT "later(function(){f.src=C})"), "", "", false},
        {"inserted with a blob: that is no page, code later", "allow-scripts",
         FJS_MADE("f.src=URL.createObjectURL(new Blob(['x'],{type:'application/zip'}));" FJS_PUT "later(function(){f.src=C})"),
         "", "", false},
        {"a script's window.open by the iframe's name", "allow-scripts",
         FJS_MADE("f.name='nm';" FJS_PUT "later(function(){try{o.textContent+="
                  "window.open(C,'nm')===f.contentWindow?'frame':'other'}catch(e){o.textContent+=e.name}})"), "", "Lframe", false},
        /* Its birth's own load is DEBTS.md's. */
        {"born at about:blank#x, code later", "allow-scripts",
         FJS_MADE("f.src='about:blank#x';" FJS_PUT "later(function(){f.src=C})"), "", NULL, false},
    };
    for (int file = 0; file < 2; file++)
        for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
            static char html[16384];
            char name[300];
            snprintf(html, sizeof(html), "<p id=out>-</p><iframe id=k sandbox=\"%s\" srcdoc=\"%s\"></iframe>", rows[i].maker,
                     fjs_attr(rows[i].body));
            fake_answer(NULL, "https://fixture.test/nc.php", 204, "", "");
            fjs_open_at(html, file);
            Page *k = frames_of(load_root(), "k"), *j = k != NULL ? frames_of(k, "j") : NULL;
            const char *code = frames_text_in(j, "x"), *string = frames_text_in(j, "d"), *hears = frames_text_in(k, "o");
            snprintf(name, sizeof(name), "frames javascript U4: %s page, %s: %s", file ? "a file:" : "an https", rows[i].name,
                     rows[i].sees[0] != '\0' ? "the code runs in an origin of its own" : "nothing runs");
            bool ok = j != NULL && os64_streq(code, rows[i].sees) && os64_streq(string, rows[i].sees) &&
                      (rows[i].hears == NULL || os64_streq(hears, rows[i].hears)) && s_frames_js == 0 && load_count_true(load_root()) &&
                      fjs_record_has("a javascript: address (the sandbox has no allow-scripts)") == rows[i].said;
            check(ok, name);
            if (!ok)
                fprintf(stderr, "  the code '%s', the string '%s', the maker '%s', refused aloud %d\n", code, string, hears,
                        (int)fjs_record_has("a javascript: address (the sandbox has no allow-scripts)"));
            load_drop();
        }
    /* The maker a frame inside the sandboxed one, or sandboxed by its
     * response (rows U4 and U6): `m` holds j. */
    static const char *const within[] = {"a grandchild, in a srcdoc", "a grandchild, in a string's document",
                                         "a maker its response sandboxes"};
    for (int i = 0; i < 3; i++) {
        static char html[16384];
        char name[200];
        const char *born = FJS_BORN("");
        if (i < 2) {
            static char inner[8192];
            if (i == 0) snprintf(inner, sizeof(inner), "<iframe id=m srcdoc=\"%s\"></iframe>", fjs_attr(born));
            else snprintf(inner, sizeof(inner), "<iframe id=m src=\"javascript:unescape('%s')\"></iframe>",
                          fjs_percent(fjs_percent(born)));
            snprintf(html, sizeof(html), "<iframe id=k sandbox=allow-scripts srcdoc=\"%s\"></iframe>", fjs_attr(inner));
        } else {
            snprintf(html, sizeof(html), "<iframe id=m src=k.html></iframe>");
            fake_answer(NULL, "https://fixture.test/k.html", 200,
                        "Content-Type: text/html\r\nContent-Security-Policy: sandbox allow-scripts\r\n", born);
        }
        fjs_open_at(html, false);
        Page *m = frames_of(i < 2 ? frames_of(load_root(), "k") : load_root(), "m"), *j = m != NULL ? frames_of(m, "j") : NULL;
        const char *code = frames_text_in(j, "x"), *string = frames_text_in(j, "d");
        snprintf(name, sizeof(name), "frames javascript U4: %s: the code runs in an origin of its own", within[i]);
        bool ok = j != NULL && os64_streq(code, apart) && os64_streq(string, apart) &&
                  os64_streq(frames_text_in(m, "o"), "L") && s_frames_js == 0 && load_count_true(load_root());
        check(ok, name);
        if (!ok) fprintf(stderr, "  the code '%s', the string '%s', the maker '%s'\n", code, string, frames_text_in(m, "o"));
        load_drop();
    }
    /* The maker reaching in is refused too, and the two origins are two. */
    char html[4096];
    snprintf(html, sizeof(html), "<iframe id=k sandbox=allow-scripts srcdoc=\"%s\"></iframe>",
             fjs_attr(FJS_BORN("") "<p id=r>-</p><script>addEventListener('load',function(){var r=String("
                      "document.getElementById('j').contentDocument);try{frames[0].document;r+=' reaches'}"
                      "catch(e){r+=' '+e.name}document.getElementById('r').textContent=r})</script>"));
    fjs_open_at(html, false);
    Page *k = frames_of(load_root(), "k"), *j = k != NULL ? frames_of(k, "j") : NULL;
    way_origin_t maker, frame;
    bool ok = j != NULL && os64_streq(frames_text_in(k, "r"), "null SecurityError") &&
              yonder_scripts_origin(page_host(k), &maker) && yonder_scripts_origin(page_host(j), &frame) &&
              maker.opaque && frame.opaque && !way_origin_same(&maker, &frame);
    check(ok, "frames javascript U4: and the maker does not reach the string's document");
    if (!ok) fprintf(stderr, "  the maker says '%s'\n", frames_text_in(k, "r"));
    load_drop();
#undef FJS_SEES
#undef FJS_CODE
#undef FJS_HEAR
#undef FJS_BORN
#undef FJS_MADE
#undef FJS_PUT
}

#include "test_yonder_frames_javascript_sandbox.inc"

/* A check; a failure shows the log and what each frame holds. */
static void fjs_check(bool ok, const char *name) {
    check(ok, name);
    if (ok) return;
    fprintf(stderr, "  heard '%s', asked %d\n", load_log(), (int)s_frames_js);
    for (const Page *c = load_root()->first_child; c != NULL; c = c->next_sibling)
        fprintf(stderr, "  frame %s: x '%s', r '%s'\n", c->way.url, frames_text_in(c, "x"), frames_text_in(c, "r"));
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
    bool ok = j != NULL && (j->loaded || j->frame_kept) && os64_streq(load_log(), log) &&
              os64_streq(frames_text_in(j, "x"), x) && (line == NULL || fjs_record_has(line)) &&
              load_count_true(load_root()) && s_frames_js == 0;
    fjs_check(ok, name);
    load_drop();
}

static void frames_javascript_cases(void) {
    const char *html_type = "Content-Type: text/html\r\n";
    if (!s_frames_switch) {
        load_open(FJS_PAGE "<iframe id=j src=\"javascript:parent.ran='ran';parent.S\"></iframe><script>hear('j')</script>");
        fload_settle();
        fjs_check(frames_js("note(ran)") && os64_streq(load_log(), "page,not run"),
              "frames javascript (frames off): an iframe's javascript: src runs nothing");
        load_drop();
        return;
    }
    fjs_origin_cases();
    fjs_sandboxed_cases();
    fjs_response_cases();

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

    /* L (chrome_f37l.txt): at the birth a navigation takes the birth load's
     * place, so one load comes, before the page's: begun by the code
     * itself, whatever it answers, or before the code ran, which then
     * never runs. */
    static const struct { const char *address, *what; } own[] = {
        {"javascript:parent.ran='ran';location.href='a.html';parent.S",
         "the code sends its frame to a.html, then answers a string (Lnav)"},
        {"javascript:parent.ran='ran';void(location.href='a.html')",
         "the code sends its frame to a.html, then answers nothing (Lnavv)"},
    };
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) {
        fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
        fjs_birth(NULL, own[i].address, "j,page", "a", NULL, own[i].what);
    }
    /* S (chrome_f37s.txt): so does one that comes to about:blank here and
     * now, whatever way the code began it, its string dropped; one
     * answered 204 leaves the frame hearing nothing. */
    static const struct { const char *address, *log, *what; } blank[] = {
        {"javascript:frameElement.src='about:blank';parent.S", "j,page",
         "the code sets its iframe's src to about:blank, then answers a string (Scblankstr)"},
        {"javascript:frameElement.src='about:blank';void 0", "j,page",
         "the code sets its iframe's src to about:blank, then answers nothing (Scblankvoid)"},
        {"javascript:frameElement.removeAttribute('src');parent.S", "j,page",
         "the code removes its iframe's src, then answers a string (Scrmstr)"},
        {"javascript:frameElement.removeAttribute('src');void 0", "j,page",
         "the code removes its iframe's src, then answers nothing (Scrmvoid)"},
        {"javascript:location.href='about:blank';parent.S", "j,page",
         "the code sends its frame to about:blank, then answers a string (Sclocstr)"},
        {"javascript:location.href='about:blank';void 0", "j,page",
         "the code sends its frame to about:blank, then answers nothing (Sclocvoid)"},
        {"javascript:frameElement.src='nc.php';parent.S", "page",
         "the code asks for an address answered 204, then answers a string (Scnonebstr)"},
        {"javascript:frameElement.src='nc.php';void 0", "page",
         "the code asks for an address answered 204, then answers nothing (Scnonebvoid)"},
    };
    for (size_t i = 0; i < sizeof blank / sizeof blank[0]; i++) {
        fake_answer(NULL, "http://fixture.test/nc.php", 204, "", "");
        fjs_birth(NULL, blank[i].address, blank[i].log, "", NULL, blank[i].what);
    }
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE);
    fload_settle();
    fjs_check(frames_js("var j=document.createElement('iframe');j.id='j';j.src=\"javascript:parent.ran='ran';parent.S\";"
                        "document.body.appendChild(j);hear('j')"), "frames javascript Lset: a script makes frame j");
    frames_turn();
    Page *born = frames_of(load_root(), "j");
    fjs_check(born != NULL && born->js_token != 0 && born->js_birth && !born->js_answered,
              "frames javascript Lset: the birth waits for its code");
    /* The rotation is told j had the last turn, so the page's is next. */
    if (born != NULL) load_root()->turn_last = born->identity;
    fjs_check(frames_js("document.getElementById('j').src='a.html'"),
              "frames javascript Lset: then the page sends j to a.html, before j's turn");
    fload_settle();
    fjs_check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "a") &&
              os64_streq(load_log(), "page,j,not run") && s_frames_js == 0 && load_count_true(load_root()),
              "frames javascript Lset: the code never runs, and one load comes, a.html's");
    load_drop();

    /* J1, J13, K1: set on a frame born blank. The setting task still sees
     * the old body; the string's document is about:blank of the page's
     * origin, in a new window, its referrer the page's address; two loads. */
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("var j=document.getElementById('j');j.contentWindow.g=1;j.src='javascript:parent.S';"
                    "note(j.contentDocument.getElementById('x')?'new':'old')") &&
          os64_streq(load_log(), "page,old"),
          "frames javascript J13: in the setting task the frame's body is still the old one");
    fload_settle();
    Page *j = frames_of(load_root(), "j");
    fjs_check(j != NULL && os64_streq(frames_text_in(j, "x"), "hi") && os64_streq(j->way.url, "about:blank") &&
          !j->frame_origin.opaque && os64_streq(j->frame_origin.host, "fixture.test") &&
          os64_streq(load_log(), "page,old,j") && load_count_true(load_root()) && s_frames_js == 0,
          "frames javascript J1: the string is the frame's document, about:blank of the page's origin, one load more");
    fjs_check(os64_streq(fjs_text("j", "r"), "http://fixture.test/final|undefined"),
          "frames javascript K1: its script runs, in a new window, its referrer the page's address");

    /* J3, J3e, J4: anything but a string navigates nothing; an empty
     * string is a document. */
    static const char *const nots[] = {"void 0", "5", "({})", "null", "new String(parent.T)", "parent.nope.x"};
    for (size_t i = 0; i < sizeof nots / sizeof nots[0]; i++) {
        char code[200], name[200];
        snprintf(code, sizeof(code), "document.getElementById('j').src='javascript:%s'", nots[i]);
        fjs_check(frames_js(code), "frames javascript J3: the page sets a javascript: address");
        fload_settle();
        snprintf(name, sizeof(name), "frames javascript J3/J4: %s navigates nothing, and no load", nots[i]);
        fjs_check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,old,j") && s_frames_js == 0,
              name);
    }
    fjs_check(frames_js("document.getElementById('j').src='javascript:parent.E'"), "frames javascript J3e: set ''");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "") && os64_streq(load_log(), "page,old,j,j"),
          "frames javascript J3e: an empty string is an empty document, one load more");
    /* J11: the string is UTF-8. */
    fjs_check(frames_js("document.getElementById('j').src='javascript:parent.U'"), "frames javascript J11: set U");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "\xc3\xa9\xe4\xb8\xad"),
          "frames javascript J11: the string's text survives as UTF-8");
    load_drop();

    /* J5, J5s, J5r, J8, K5: a same-origin http frame. The code runs in its
     * document; the string's document is at its CURRENT address, its
     * referrer the one the replaced document had (Chrome). */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=a src=a.html></iframe><script>hear('a')</script>");
    fload_settle();
    fjs_check(frames_js("frames[0].location.href=\"javascript:void(document.getElementById('x').textContent="
                    "location.href+'|'+(parent!==window))\""),
          "frames javascript J5r: the page sends frame a to code reading its own document");
    fload_settle();
    fjs_check(os64_streq(fjs_text("a", "x"), "http://fixture.test/a.html|true") && os64_streq(load_log(), "a,page"),
          "frames javascript J5r/J8: the code runs in the frame's document and window, and nothing loads");
    fjs_check(frames_js("frames[0].location.href='javascript:parent.S'"), "frames javascript J5: by location");
    fload_settle();
    Page *a = frames_of(load_root(), "a");
    fjs_check(a != NULL && os64_streq(a->way.url, "http://fixture.test/a.html") && os64_streq(fjs_text("a", "x"), "hi") &&
          os64_streq(fjs_text("a", "r"), "http://fixture.test/final|undefined") && os64_streq(load_log(), "a,page,a"),
          "frames javascript J5/K5: the string's document is at the frame's address, its referrer the page's, one load");
    fjs_check(frames_js("document.getElementById('a').src='javascript:parent.T'"), "frames javascript J5s: by src");
    fload_settle();
    fjs_check(os64_streq(fjs_text("a", "x"), "two") && os64_streq(load_log(), "a,page,a,a"),
          "frames javascript J5s: by src the same");
    load_drop();

    /* K22: the frame's own script asks; the referrer is still the one the
     * replaced document had, not the asker's address. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=a src=a.html></iframe><script>hear('a')</script>");
    fload_settle();
    fjs_check(fjs_in_frame("a", "location.href='javascript:parent.S'"), "frames javascript K22: a's own script asks");
    fload_settle();
    fjs_check(os64_streq(fjs_text("a", "x"), "hi") && os64_streq(fjs_text("a", "r"), "http://fixture.test/final|undefined"),
          "frames javascript K22: asked by the frame itself, the referrer is the replaced document's");
    load_drop();

    /* J6, K6r, K6h, K6x: a cross-origin frame. src: nothing, no load, and
     * the record says so. Location by href or replace(), the scheme in any case: a
     * SecurityError at the setter, nothing queued. */
    fake_answer(NULL, "https://other.test/b.html", 200, html_type, "<p id=x>b</p>");
    load_open(FJS_PAGE "<iframe id=b src=https://other.test/b.html></iframe><script>hear('b')</script>");
    fload_settle();
    fjs_check(frames_js("document.getElementById('b').src=\"javascript:'<p id=x>ran</p>'\""),
          "frames javascript J6: the page sets a cross-origin frame's src to javascript:");
    fload_settle();
    fjs_check(os64_streq(fjs_text("b", "x"), "b") && os64_streq(load_log(), "b,page") && s_frames_js == 0 &&
          fjs_record_has("not run: a javascript: address asked of a frame by a document of another origin"),
          "frames javascript J6: a cross-origin frame's src runs nothing, loads nothing, and is said not run");
    fjs_check(frames_js("var w=frames[0];try{w.location.href='javascript:void 0'}catch(e){note(e.name)}"
                    "try{w.location.href='JavaScript:void 0'}catch(e){note(e.name)}"
                    "try{w.location.replace(\"javascript:'<p id=x>ran</p>'\")}catch(e){note(e.name)}"),
          "frames javascript K6: the page sends a cross-origin frame's location to javascript:");
    fload_settle();
    fjs_check(os64_streq(load_log(), "b,page,SecurityError,SecurityError,SecurityError") &&
          os64_streq(fjs_text("b", "x"), "b") && s_frames_js == 0,
          "frames javascript K6r/K6h/K6x: by href and replace, any case: a SecurityError, and no load");
    load_drop();

    /* R3 and R3b need the asking task and the next to run before the
     * frame's turn comes round: the asker is frame k, after j in tree
     * order, so the rotation serves the page next and j last. */
    load_open(FJS_PAGE "<iframe id=j></iframe><iframe id=k></iframe><script>hear('j')</script>");
    fload_settle();
    /* R3 (J15 across tasks): asked while one waits, the second is dropped. */
    fjs_check(fjs_in_frame("k", "parent.document.getElementById('j').src='javascript:parent.S'"),
          "frames javascript R3: frame k asks j for S");
    frames_turn();
    fjs_check(frames_js("document.getElementById('j').src='javascript:parent.T'"),
          "frames javascript R3: then the page asks j for T, before j's turn");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,j") && s_frames_js == 0,
          "frames javascript R3: the first commits, the second is dropped");
    /* R3b (K17 across tasks): a navigation that begins while the code
     * waits cancels it: it never runs. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    fjs_check(fjs_in_frame("k", "parent.document.getElementById('j').src=\"javascript:parent.ran='ran';parent.T\""),
          "frames javascript R3b: frame k asks j for code");
    frames_turn();
    fjs_check(frames_js("document.getElementById('j').src='a.html'"),
          "frames javascript R3b: then the page sends j to a.html, before j's turn");
    fload_settle();
    fjs_check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "a") &&
          os64_streq(load_log(), "page,j,j,not run") && s_frames_js == 0 && load_count_true(load_root()),
          "frames javascript R3b: the code never runs, and the frame ends on a.html");
    load_drop();

    /* J15, K17 in one task: a frame performs its last src set of a task
     * (DEBTS.md: Chrome commits the first of two javascript: sets). */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("var j=document.getElementById('j');j.src='javascript:parent.S';j.src='javascript:parent.T'"),
          "frames javascript J15: two sets in one task");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "two") && os64_streq(load_log(), "page,j"),
          "frames javascript J15: yonder performs the last set of the task");
    fjs_check(frames_js("var j=document.getElementById('j');j.src=\"javascript:parent.ran='ran';parent.T\";"
                    "j.src='a.html'"),
          "frames javascript K17: javascript: then a.html in one task");
    fload_settle();
    fjs_check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "a") &&
          os64_streq(load_log(), "page,j,j,not run"),
          "frames javascript K17: the code never runs, and the frame ends on a.html");
    load_drop();

    /* J16, Q1: a load in hand when the string comes back drops the string
     * (DEBTS.md: Chrome shows it first, then the load's document). */
    fake_answer(NULL, "http://fixture.test/slow.html", 200, html_type, "<p id=x>slow</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    s_frames_slow_url = "http://fixture.test/slow.html";
    fjs_check(frames_js("document.getElementById('j').src='slow.html'"), "frames javascript Q1: j sent to slow.html");
    fload_settle();
    fjs_check(frames_js("document.getElementById('j').src=\"javascript:parent.ran='ran';parent.T\""),
          "frames javascript Q1: then to code, the load still out");
    fload_settle();
    j = frames_of(load_root(), "j");
    fjs_check(j != NULL && j->load != NULL && s_frames_js == 0 && frames_js("note(ran)") &&
          os64_streq(load_log(), "page,ran"),
          "frames javascript Q1: the code runs, its string dropped for the load in hand");
    s_frames_slow_url = NULL;
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "slow") && os64_streq(load_log(), "page,ran,j"),
          "frames javascript Q1: the frame ends on the load's document");
    load_drop();

    /* K18: the code removes its own frame; K19: it navigates its frame,
     * then answers a string, which the load drops. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("document.getElementById('j').src=\"javascript:parent.ran='ran';frameElement.remove();parent.T\""),
          "frames javascript K18: the code removes its own frame");
    fload_settle();
    fjs_check(frames_js("note(ran)") && frames_of(load_root(), "j") == NULL && os64_streq(load_log(), "page,ran") &&
          s_frames_js == 0 && load_count_true(load_root()),
          "frames javascript K18: it ran, the frame is gone and its string with it");
    load_drop();
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("document.getElementById('j').src=\"javascript:location.href='a.html';parent.T\""),
          "frames javascript K19: the code sends its frame to a.html, then answers a string");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "a") && os64_streq(load_log(), "page,j") && s_frames_js == 0,
          "frames javascript K19: the frame ends on a.html, the string dropped");
    load_drop();

    /* K20: the code navigates its frame's PARENT, then answers a string. */
    fake_answer(NULL, "http://fixture.test/mid.html", 200, html_type, "<iframe id=f></iframe>");
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=m src=mid.html></iframe><script>hear('m')</script>");
    fload_settle();
    fjs_check(frames_js("document.getElementById('m').contentDocument.getElementById('f').src="
                    "\"javascript:parent.location.href='a.html';'<p id=x>k20</p>'\""),
          "frames javascript K20: the page sets m's frame to code that navigates m");
    fload_settle();
    Page *m = frames_of(load_root(), "m");
    fjs_check(m != NULL && os64_streq(m->way.url, "http://fixture.test/a.html") && os64_streq(fjs_text("m", "x"), "a") &&
          os64_streq(load_log(), "m,page,m") && s_frames_js == 0 && load_count_true(load_root()),
          "frames javascript K20: the parent ends on a.html, one load more, nothing of the string left");
    load_drop();

    /* Q4: a same-origin assign() is untouched. */
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("frames[0].location.assign('javascript:parent.S')"), "frames javascript Q4: a same-origin assign");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,j"),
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
    fjs_check(j != NULL && j->loaded && os64_streq(frames_text_in(j, "x"), "") && s_frames_js == 0 &&
          fjs_record_has("FAILED navigation: not run: this page's scripts have stopped") &&
          !yonder_scripts_alive(page_scripts(load_root())),
          "frames javascript (d): the page's scripts stopped, nothing runs and the record says so");
    load_drop();

    /* Scripts off: nothing runs, and it is said; the birth's load. */
    frames_load_page("<iframe id=j src=\"javascript:'<p id=x>s</p>'\"></iframe>", "https://fixture.test/page", false);
    frames_scripts_settle();
    j = frames_of(&g.page, "j");
    fjs_check(j != NULL && j->loaded && os64_streq(frames_text_in(j, "x"), "") && s_frames_js == 0 &&
          fjs_record_has("not run: a javascript: address asked of a frame whose scripts are off"),
          "frames javascript (d): scripts off, nothing runs and the record says so");
    frames_load_drop();

    /* A frame its page touches in the task that made it is born, and
     * admitted for its code, inside the touch: it is admitted once, its
     * code runs, and it can navigate and go. */
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE);
    fload_settle();
    fjs_check(frames_js("var j=document.createElement('iframe');j.id='j';j.src='javascript:parent.S';"
                        "document.body.appendChild(j);hear('j');j.contentWindow.g=1"),
              "frames javascript touched birth: the page makes j and touches its window");
    born = frames_of(load_root(), "j");
    fjs_check(born != NULL && born->frame_host != NULL && !born->frame_refused && born->js_token != 0 &&
              !fjs_record_has("not admitted"), "frames javascript touched birth: admitted once, its code asked");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "page,j") &&
              load_count_true(load_root()) && s_frames_js == 0,
              "frames javascript touched birth: the string is its document, one load");
    fjs_check(frames_js("document.getElementById('j').src='a.html'"), "frames javascript touched birth: then a.html");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "a") && os64_streq(load_log(), "page,j,j"),
              "frames javascript touched birth: the frame navigates on");
    fjs_check(frames_js("document.getElementById('j').remove()"), "frames javascript touched birth: then removed");
    fload_settle();
    fjs_check(frames_of(load_root(), "j") == NULL && load_count_true(load_root()),
              "frames javascript touched birth: and goes");
    load_drop();

    /* M, O (chrome_f37m.txt, chrome_f37n.txt): document.open() on the
     * frame's document. By the code itself: the written document owes the
     * birth's one load, or none while it is open, and a string answered
     * after it navigates over it, open or not (Chrome; Firefox drops it). */
#define FJS_WRITE "parent.ran='ran';document.open();document.write('%3Cp id=x%3Ewr%3C/p%3E');"
    fjs_birth(NULL, "javascript:" FJS_WRITE "document.close();void 0", "j,page", "wr", NULL,
              "the code writes its document (Mwr)");
    fjs_birth(NULL, "javascript:" FJS_WRITE "document.close();parent.S", "j,j,page", "hi", NULL,
              "the code writes its document, then answers a string (Mwrs)");
    fjs_birth(NULL, "javascript:" FJS_WRITE "parent.S", "j,page", "hi", NULL,
              "the code leaves its document open, then answers a string (Mwos)");
    load_open(FJS_PAGE "<iframe id=j src=\"javascript:" FJS_WRITE "void 0\"></iframe><script>hear('j')</script>");
    fload_settle();
    j = frames_of(load_root(), "j");
    fjs_check(j != NULL && !j->loaded && os64_streq(fjs_text("j", "x"), "wr") && os64_streq(load_log(), "-") &&
              s_frames_js == 0 && load_count_true(load_root()),
              "frames javascript Mwo: left open, no load comes, the frame's nor the page's");
    fjs_check(frames_js("frames[0].document.close()"), "frames javascript Mwo: then the page closes it");
    fload_settle();
    fjs_check(os64_streq(load_log(), "j,page"), "frames javascript Mwo: and both loads come");
    load_drop();

    /* By the page, before the code runs: the code never runs. */
    static const struct { const char *code, *end, *log, *what; } opened[] = {
        {"parent.ran='ran';void 0", "d.close();", "page,j,not run", "written to its end (Mpw)"},
        {"parent.ran='ran';parent.S", "d.close();", "page,j,not run", "written to its end, the code with a string (Mpws)"},
        {"parent.ran='ran';parent.S", "", "page,not run", "left open (Mpos)"},
    };
    for (size_t i = 0; i < sizeof opened / sizeof opened[0]; i++) {
        char code[500], name[200];
        load_open(FJS_PAGE);
        fload_settle();
        snprintf(code, sizeof(code), "var j=document.createElement('iframe');j.id='j';j.src=\"javascript:%s\";"
                 "document.body.appendChild(j);hear('j');var d=j.contentDocument;d.open();"
                 "d.write('<p id=x>pw</p>');%s", opened[i].code, opened[i].end);
        snprintf(name, sizeof(name), "frames javascript: the born frame's document is %s", opened[i].what);
        fjs_check(frames_js(code), name);
        fload_settle();
        snprintf(name, sizeof(name), "frames javascript: its document %s, the code never runs", opened[i].what);
        fjs_check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "pw") &&
                  os64_streq(load_log(), opened[i].log) && s_frames_js == 0 && load_count_true(load_root()), name);
        load_drop();
    }
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    load_open(FJS_PAGE "<iframe id=j src=a.html></iframe><iframe id=k></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("frames[0].location.href=\"javascript:" FJS_WRITE "document.close();parent.S\""),
              "frames javascript Owritestr: a loaded frame's code writes, then answers a string");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "hi") && os64_streq(load_log(), "j,page,j,j") && s_frames_js == 0,
              "frames javascript Owritestr: two loads more, the string shown");
    fjs_check(fjs_in_frame("k", "parent.document.getElementById('j').src=\"javascript:parent.ran='again';parent.T\""),
              "frames javascript Oparentwritestr: frame k asks j for code");
    frames_turn();
    fjs_check(frames_js("var d=frames[0].document;d.open();d.write('<p id=x>pw</p>');d.close()"),
              "frames javascript Oparentwritestr: then the page writes j, before j's turn");
    fload_settle();
    fjs_check(frames_js("note(ran)") && os64_streq(fjs_text("j", "x"), "pw") &&
              os64_streq(load_log(), "j,page,j,j,j,ran") && s_frames_js == 0 && load_count_true(load_root()),
              "frames javascript Oparentwritestr: the code never runs, and the writing's load comes");
    /* And written after the code ran, before the frames' turn acted on
     * what it left: the written document is the newer, so it stays. */
    fjs_check(fjs_in_frame("k", "parent.document.getElementById('j').src='javascript:parent.T'"),
              "frames javascript written after the run: frame k asks j for code");
    frames_turn();
    Page *left = frames_of(load_root(), "j");
    for (int turn = 0; turn < 8 && left != NULL && !left->js_answered; turn++)
        (void)script_turn();
    fjs_check(left != NULL && left->js_answered, "frames javascript written after the run: the code left its string");
    fjs_check(frames_js("var d=frames[0].document;d.open();d.write('<p id=x>later</p>');d.close()"),
              "frames javascript written after the run: then the page writes j");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "later") && os64_streq(load_log(), "j,page,j,j,j,ran,j") &&
              s_frames_js == 0 && load_count_true(load_root()),
              "frames javascript written after the run: the string navigates nothing, and the writing's load comes");
    load_drop();

    /* N (chrome_f37m.txt): the string's document keeps the fallback base
     * and the encryption the replaced document had, the base as it was
     * then; an about:blank's string's cookies are about:blank's, which has
     * none (Chrome), so the jar is not asked; a srcdoc document's are the
     * page's, the jar told the address and the transport they are of. */
#define FJS_BASE "<base href=/dir/>" FLOAD_LOG "<script>var S='<p id=x>s</p><a href=x.html>l</a><script>document" \
    ".cookie=\"js=1\"<\\/script>';function base(i){var d=frames[i].document;note(d.links[0].href+' '+d.baseURI)}</script>"
    const char *dir = "http://fixture.test/dir/x.html http://fixture.test/dir/";
    fake_cookie_set[0] = '\0';
    load_open(FJS_BASE "<iframe id=j src='javascript:parent.S'></iframe>"
              "<iframe id=k srcdoc='<base href=/other/><p id=x>sd</p>'></iframe>");
    fload_settle();
    fake_cookie_url[0] = '\0';      /* the page's record has asked the jar for the page's own */
    fjs_check(frames_js("log=[];base(0)") && os64_streq(load_log(), dir),
              "frames javascript Nbirth: a born blank's string resolves against the base its page had");
    fjs_check(fake_cookie_set[0] == '\0' && frames_js("log=[];note('['+frames[0].document.cookie+']')") &&
              os64_streq(load_log(), "[]") && fake_cookie_url[0] == '\0',
              "frames javascript Nbirth: it has no cookies, and its script sets none");
    /* Rows T: a frame inserted with an address has no referrer until a
     * navigation gives it one, and neither has a string that replaces what
     * it was born with; a frame inserted with none has the page's. */
    fjs_check(frames_js("var ref=function(f){note('['+f.contentDocument.referrer+']')};log=[];"
                        "ref(document.getElementById('j'));var t=document.createElement('iframe');"
                        "t.src='javascript:parent.S';document.body.appendChild(t);ref(t);"
                        "var u=document.createElement('iframe');document.body.appendChild(u);ref(u)") &&
              os64_streq(load_log(), "[],[],[http://fixture.test/final]"),
              "frames javascript Tbirth: born with code, no referrer, before the code runs and after");
    fload_settle();
    fjs_check(frames_js("log=[];ref(t);t.src='javascript:parent.S+1';u.src='javascript:parent.S'"),
              "frames javascript Tbirth again: code asked of both");
    fload_settle();
    fjs_check(frames_js("ref(t);ref(u);t.remove();u.remove()") &&
              os64_streq(load_log(), "[],[],[http://fixture.test/final]"),
              "frames javascript Tbirth again: a string over a string keeps none, a blank's string has the page's");
    load_root()->encrypted = true;
    fjs_check(frames_js("frames[1].location.href='javascript:parent.S'"),
              "frames javascript Nsrcdocbase: a srcdoc frame with a base of its own, the page encrypted");
    fload_settle();
    fjs_check(frames_js("log=[];base(1)") && os64_streq(load_log(), dir),
              "frames javascript Nsrcdocbase: its string has the page's base, not the old document's");
    fjs_check(os64_streq(fake_cookie_set, "js=1") && os64_streq(fake_cookie_url, "http://fixture.test/final") &&
              fake_cookie_encrypted == 1,
              "frames javascript Nsrcdocbase: and the page's cookies, as encrypted as the document it replaced");
    fjs_check(frames_js("log=[];document.querySelector('base').href='/later/';base(0)") && os64_streq(load_log(), dir) &&
              frames_js("log=[];base(1)") && os64_streq(load_log(), dir),
              "frames javascript Nlaterbase: the page's base moving later moves neither");
    load_root()->encrypted = false;
    fake_cookie_url[0] = '\0';
    fjs_check(frames_js("frames[1].location.href='javascript:parent.S'"), "frames javascript Ntwice: again");
    fload_settle();
    fjs_check(frames_js("log=[];base(1)") && os64_streq(load_log(), dir) &&
              os64_streq(fake_cookie_url, "http://fixture.test/final") && fake_cookie_encrypted == 1,
              "frames javascript Ntwice: a string over a string keeps what the first was given");
    load_drop();

    /* Q (chrome_f37q.txt): code asked of a frame already loaded, by the
     * page's last script or its DOMContentLoaded, runs before the page's
     * load, and so does the load of the document its string makes. Asked
     * by the frame's location it comes after the page's load here, as an
     * http address so asked does (DEBTS.md: Chrome's page waits for both). */
    static const struct { const char *ask, *log, *what; } late[] = {
        {"j.src=JS+'parent.S'", "j,ran,j,page", "asks for a string by src (Qlastsrcjs)"},
        {"j.src=JS+'void 0'", "j,ran,page", "asks by src for no string (Qlastsrcvoid)"},
        {"document.addEventListener('DOMContentLoaded',function(){j.src=JS+'parent.S'})", "j,ran,j,page",
         "has DOMContentLoaded ask for a string by src (Qdcl)"},
        {"j.contentWindow.location.href=JS+'parent.S'", "j,page,ran,j", "asks for a string by location (Qlast)"},
        {"j.contentWindow.location.href='a.html'", "j,page,j", "asks for a.html by location (Qlasthttp)"},
    };
    fake_answer(NULL, "http://fixture.test/a.html", 200, html_type, "<p id=x>a</p>");
    for (size_t i = 0; i < sizeof late / sizeof late[0]; i++) {
        char html[1500], name[200];
        snprintf(html, sizeof(html), "%s<iframe id=j onload=\"note('j')\"></iframe><script>var j=document."
                 "getElementById('j'),JS=\"javascript:parent.note('ran');\";%s</script>", FJS_PAGE, late[i].ask);
        load_open(html);
        fload_settle();
        snprintf(name, sizeof(name), "frames javascript: the loads' order when the page's last script %s", late[i].what);
        fjs_check(os64_streq(load_log(), late[i].log) && s_frames_js == 0 && load_count_true(load_root()), name);
        load_drop();
    }

    /* S: the page waits for code asked of a frame whose first navigation
     * was answered 204, asked before the frame's turn has let it go. One
     * inserted with that address has heard no load yet, so the code's end
     * gives it one, as in Chrome (Sdvoid; Firefox gives none); one inserted
     * without it had its birth load then, and gets no other. */
#define FJS_KEPT_SRC FJS_PAGE "<iframe id=j src=nc.php onload=\"note('j')\"></iframe>"
#define FJS_KEPT_SET FJS_PAGE "<script>var f=document.createElement('iframe');f.id='j';" \
    "f.onload=function(){note('j')};document.body.appendChild(f);f.src='nc.php';</script>"
    static const struct { const char *html, *heard, *ask, *log, *x; } kept[] = {
        {FJS_KEPT_SRC, "-", "javascript:parent.note('ran');void 0", "ran,j,page", ""},
        {FJS_KEPT_SRC, "-", "javascript:parent.note('ran');parent.S", "ran,j,page", "hi"},
        {FJS_KEPT_SET, "j", "javascript:parent.note('ran');void 0", "j,ran,page", ""},
        {FJS_KEPT_SET, "j", "javascript:parent.note('ran');parent.S", "j,ran,j,page", "hi"},
    };
#undef FJS_KEPT_SRC
#undef FJS_KEPT_SET
    for (size_t i = 0; i < sizeof kept / sizeof kept[0]; i++) {
        fake_answer(NULL, "http://fixture.test/nc.php", 204, "", "");
        load_open(kept[i].html);
        (void)loop_settle();
        Page *j = NULL;
        for (int turn = 0; turn < 8 && (j == NULL || !(j->frame_events_owed & FRAME_OWES_RELEASE)); turn++) {
            frames_turn();
            (void)frame_land("http://fixture.test/nc.php");
            (void)frames_load_turn();
            j = frames_of(load_root(), "j");
        }
        fjs_check(j != NULL && (j->frame_events_owed & FRAME_OWES_RELEASE) && j->frame_counted &&
                  os64_streq(load_log(), kept[i].heard), "frames javascript Sd: a frame answered 204 owes its release");
        /* The src is set by hand: a script's turn would drain the release. */
        fjs_check(j != NULL && os64_html_set_attr(frames_doc(load_root()), (os64_html_node_t *)j->frame, "src",
                                                  kept[i].ask, strlen(kept[i].ask)) == OS64_HTML_OK,
                  "frames javascript Sd: the frame is asked to run code");
        frames_turn();
        fjs_check(j != NULL && j->js_token != 0 && (j->frame_events_owed & FRAME_OWES_RELEASE),
                  "frames javascript Sd: the release is still owed at the ask");
        fload_settle();
        fjs_check(os64_streq(load_log(), kept[i].log) && os64_streq(fjs_text("j", "x"), kept[i].x) &&
                  s_frames_js == 0 && load_count_true(load_root()),
                  "frames javascript Sd: the page's load waits for the code and the frame's one load");
        load_drop();
    }

    /* S (chrome_f37s.txt, Sbsty and Sbifr): code asked of a frame whose
     * born document was written, its load still owed: that load comes, once,
     * and the page's after it and the code. Its place is Firefox's, after
     * the write and before the code: Chrome fires a written style's after
     * the code, and a written iframe's inside the write. */
    static const struct { const char *write, *end, *log, *what; } over[] = {
        {"<style>p{color:red}</style><p id=x>w", "void 0", "j,closed,j,ran,page", "a style, no string (Sbstyvoid)"},
        {"<style>p{color:red}</style><p id=x>w", "parent.S", "j,closed,j,ran,j,page", "a style, a string (Sbstystr)"},
        {"<iframe></iframe><p id=x>w", "void 0", "j,closed,j,ran,page", "an iframe, no string (Sbifrvoid)"},
        {"<iframe></iframe><p id=x>w", "parent.S", "j,closed,j,ran,j,page", "an iframe, a string (Sbifrstr)"},
    };
    for (size_t i = 0; i < sizeof over / sizeof over[0]; i++) {
        char html[1500], name[200];
        snprintf(html, sizeof(html), "%s<iframe id=j onload=\"note('j')\"></iframe><script>var j=document."
                 "getElementById('j'),d=j.contentDocument;d.open();d.write('%s');d.close();note('closed');"
                 "j.src=\"javascript:parent.note('ran');%s\";</script>", FJS_PAGE, over[i].write, over[i].end);
        load_open(html);
        fload_settle();
        snprintf(name, sizeof(name), "frames javascript: asked of a written document holding %s", over[i].what);
        fjs_check(os64_streq(load_log(), over[i].log) && s_frames_js == 0 && load_count_true(load_root()), name);
        load_drop();
    }
    /* And asked while the written document waits for an iframe of its own,
     * the page waiting for that frame alone: the ask is no birth, so the
     * page's load still comes after the written document's. */
    fake_answer(NULL, "http://fixture.test/k.html", 200, html_type, "<p>k</p>");
    fake_answer(NULL, "http://fixture.test/in.html", 200, html_type, "<p>in</p>");
    load_open(FJS_PAGE "<iframe id=j onload=\"note('j')\"></iframe><iframe id=k src=k.html></iframe>");
    (void)loop_settle();
    frames_turn();
    (void)frames_load_turn();
    fjs_check(frames_js("var d=document.getElementById('j').contentDocument;d.open();"
                        "d.write('<iframe src=in.html></iframe><p id=x>w');d.close()"),
              "frames javascript written: the page writes frame j's document while frame k loads");
    frames_turn();
    (void)frame_land("http://fixture.test/k.html");
    for (int turn = 0; turn < 8; turn++) {
        (void)frames_load_turn();
        (void)script_turn();
        frames_turn();
    }
    Page *w = frames_of(load_root(), "j"), *k = frames_of(load_root(), "k");
    fjs_check(w != NULL && k != NULL && w->frame_written && w->frame_counted && !k->frame_counted &&
              os64_streq(load_log(), "j"), "frames javascript written: the page waits for frame j alone");
    fjs_check(w != NULL && os64_html_set_attr(frames_doc(load_root()), (os64_html_node_t *)w->frame, "src",
                                              "javascript:parent.note('ran');void 0", 36) == OS64_HTML_OK,
              "frames javascript written: frame j is asked to run code");
    fload_settle();
    fjs_check(os64_streq(load_log(), "j,ran,j,page") && s_frames_js == 0 && load_count_true(load_root()),
              "frames javascript written: the code, the written document's load, then the page's");
    load_drop();

    /* An iframe whose src an earlier iframe's birth load sets to code, in
     * the same insertion, has had no load of its own: the code's end gives
     * it one (Chrome, row Sevoid; Firefox none), a string's document one. */
    for (int string = 0; string < 2; string++) {
        char html[1500];
        snprintf(html, sizeof(html), "%s<script>var r=document.createDocumentFragment(),a=document.createElement("
                 "'iframe'),b=document.createElement('iframe');b.id='j';a.onload=function(){b.src="
                 "\"javascript:parent.note('ran');%s\"};b.onload=function(){note('b')};r.append(a,b);"
                 "document.body.appendChild(r);note('in')</script>", FJS_PAGE, string ? "parent.S" : "void 0");
        load_open(html);
        fload_settle();
        fjs_check(os64_streq(load_log(), "in,ran,b,page") && os64_streq(fjs_text("j", "x"), string ? "hi" : "") &&
                  s_frames_js == 0 && load_count_true(load_root()),
                  string ? "frames javascript: a string from code a sibling's birth load set (Sestr)"
                         : "frames javascript: no string from code a sibling's birth load set (Sevoid)");
        load_drop();
    }

    /* An ask whose document a commit has replaced (the count moved by
     * hand) is over at once: an ask of the new document, before the
     * frames' turn has seen that, runs. */
    load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
    fload_settle();
    fjs_check(frames_js("var j=document.getElementById('j');j.contentWindow.g=1;j.src='javascript:parent.S'"),
              "frames javascript stale: code asked of j");
    frames_turn();
    j = frames_of(load_root(), "j");
    fjs_check(j != NULL && j->js_token != 0, "frames javascript stale: it waits");
    if (j != NULL) j->frame_commits++;
    /* The src is set by hand: a script's turn would run the old code. */
    fjs_check(j != NULL && os64_html_set_attr(frames_doc(load_root()), (os64_html_node_t *)j->frame, "src",
                                              "javascript:parent.T", 19) == OS64_HTML_OK,
              "frames javascript stale: j's document replaced, then code asked of the new one");
    frames_turn();
    fjs_check(j != NULL && j->js_token != 0 && j->js_commits == j->frame_commits,
              "frames javascript stale: the new ask waits in the old one's place");
    fload_settle();
    fjs_check(os64_streq(fjs_text("j", "x"), "two") && s_frames_js == 0 && load_count_true(load_root()),
              "frames javascript stale: the second ask is the one that shows");
    load_drop();

    /* REFUSAL: allocations from the ask to the string's document, refused
     * in turn: the frame shows the string or is left as it was (a
     * failure's empty document included), the counts true, and the page's
     * drop gives the heap back. With the frame's window made before
     * (`window`), each one until the string's load is in hand (`dense`,
     * counted in the uncut pass), then every 41st of the load's own; with
     * the ask making the window, every 41st, since its admission has a
     * sweep of its own (the frames child refusals). */
    for (int window = 1; window >= 0; window--) {
        unsigned committed = 0, left = 0, rows = 0;
        size_t dense = 0;
        char name[200];
        for (size_t cut = 0; cut <= 8000; cut += cut < dense + 20 ? 1 : 41) {
            size_t before = live;
            load_open(FJS_PAGE "<iframe id=j></iframe><script>hear('j')</script>");
            fload_settle();
            fjs_check(frames_js(window ? "var j=document.getElementById('j');j.contentWindow.g=1;j.src='javascript:parent.T'"
                                       : "document.getElementById('j').src='javascript:parent.T'"),
                      "frames javascript refusal: set");
            if (cut != 0) {
                cut_arm(&engine_cut, attempts + cut);
            } else if (window) {
                const Page *c = frames_of(load_root(), "j");
                size_t from = attempts;
                uint64_t commits = c->frame_commits;
                for (int i = 0; i < 64 && c->load == NULL && c->frame_commits == commits; i++) {
                    frames_turn();
                    if (c->load == NULL && c->frame_commits == commits) (void)script_turn();
                }
                dense = attempts - from;
            }
            fload_settle();
            bool reached = cut != 0 && cut_end(&engine_cut);
            const char *x = fjs_text("j", "x");
            bool shown = os64_streq(x, "two");
            if (shown) committed++; else left++;
            snprintf(name, sizeof(name), "frames javascript refusal %zu: the string's document or the old one, the counts true",
                     cut);
            fjs_check((shown || os64_streq(x, "")) && s_frames_js == 0 && load_count_true(load_root()), name);
            load_drop();
            snprintf(name, sizeof(name), "frames javascript refusal %zu: the page's drop gives the heap back", cut);
            fjs_check(cut == 0 || live == before, name);
            if (cut == 0) {
                fjs_check(shown, "frames javascript refusal: uncut, the string commits");
                continue;
            }
            if (!reached) break;
            rows++;
        }
        printf("frames javascript refusal (%s window): %u allocations refused, the first %zu each; %u showed the string, "
               "%u the old document\n", window ? "its own" : "a new", rows, dense + 20, committed, left);
        fjs_check(rows > 0 && left > 0 && committed > 1, "frames javascript refusal: the sweep reached the ask's allocations");
    }
}
