/* A FRAME'S javascript: ADDRESS AND SANDBOXES (IFRAME.md § A frame's
 * javascript: address): Chrome 159's values, the frames-f3 kit's
 * chrome_f37v.txt to chrome_f37y.txt; a row that is by the rule those show
 * and not by a capture of its own says so. Included by
 * test_yonder_frames_javascript.inc, whose helpers it uses. */

/* WHAT A STRING'S DOCUMENT IS REFUSED (yonder.c, frame_js_commit), rows V
 * and W: the word of the document it replaces, whole, whatever refused it
 * and whatever the iframe's `sandbox` has become. The string's document
 * tries each door and writes what it got; the refusals that throw nothing
 * are lines on the page's record. `acts`: what the page does at each load
 * of the iframe, C the code; the last leaves the document that is read. A
 * born blank's load is heard before its frame has a Page, so there the act
 * waits for the page's. */
static void fjs_response_cases(void) {
#define FJS_TRIES "<p id=x>-</p><script>var r=self.origin;function t(f){try{r+=\" \"+f()}catch(e){r+=\" \"+e.name}}" \
    "t(function(){return parent.document?\"parent\":\"none\"});t(function(){top.location.href=\"https://fixture.test/page.html#t\";return \"top\"});" \
    "t(function(){document.domain=document.domain;return \"domain\"});alert(1);open(\"o.html\");" \
    "var f=document.createElement(\"form\");f.action=\"nc.php\";document.body.appendChild(f);f.submit();" \
    "document.getElementById(\"x\").textContent=r</script>"
#define FJS_S "sandbox allow-scripts allow-same-origin"
#define FJS_BOTH "allow-scripts allow-same-origin"
#define FJS_REFUSED "https://fixture.test parent SecurityError SecurityError"
#define FJS_FREE "https://fixture.test parent top domain"
#define FJS_OPAQUE "null SecurityError SecurityError SecurityError"
#define FJS_OWN "j.contentWindow.postMessage(C,'*')"
#define FJS_GONE "j.removeAttribute('sandbox');j.src=C"
    /* `popups`: "" for the line of a document without allow-popups, "into"
     * for one whose window its sandbox would follow, NULL for neither. */
    static const struct { const char *name, *csp, *own, *src, *acts, *sees; bool forms, modals; const char *popups; } rows[] = {
        {"its response's sandbox", FJS_S, NULL, "r.html", "j.src=C", FJS_REFUSED, true, true, ""},
        {"with allow-forms", FJS_S " allow-forms", NULL, "r.html", "j.src=C", FJS_REFUSED, false, true, ""},
        {"with allow-modals", FJS_S " allow-modals", NULL, "r.html", "j.src=C", FJS_REFUSED, true, false, ""},
        {"with allow-popups", FJS_S " allow-popups", NULL, "r.html", "j.src=C", FJS_REFUSED, true, true, "into"},
        {"with allow-top-navigation", FJS_S " allow-top-navigation", NULL, "r.html", "j.src=C",
         "https://fixture.test parent top SecurityError", true, true, ""},
        {"without allow-scripts", "sandbox allow-same-origin", NULL, "r.html", "j.src=C", "", false, false, NULL},
        {"an empty one", "sandbox", NULL, "r.html", "j.src=C", "", false, false, NULL},
        {"without allow-same-origin, its parent asks", "sandbox allow-scripts", NULL, "r.html", "j.src=C", "", false, false, NULL},
        {"without allow-same-origin, it asks itself", "sandbox allow-scripts", NULL, "r.html", FJS_OWN, FJS_OPAQUE, true, true, ""},
        {"and the iframe's own, each refusing more", FJS_S " allow-forms", FJS_BOTH " allow-modals", "r.html", "j.src=C", FJS_REFUSED,
         true, true, ""},
        {"a string's document over a string's document", FJS_S, NULL, "r.html", "j.src=C|j.src=C", FJS_REFUSED, true, true, ""},
        {"document.open()", FJS_S, NULL, "r.html", "var d=j.contentDocument;d.open();d.write(H);d.close()", FJS_REFUSED, true, true, ""},
        /* By the rule. */
        {"document.open(), then a string", FJS_S, NULL, "r.html",
         "var d=j.contentDocument;d.open();d.write('<p>w</p>');d.close();j.src=C", FJS_REFUSED, true, true, ""},
        {"a string, then a page", FJS_S, NULL, "r.html", "j.src=N|j.src='q.html'", FJS_FREE, false, false, NULL},
        /* By the rule: the capture wrote its about:blank. */
        {"a string, then about:blank, then a string", FJS_S, NULL, "r.html", "j.src=N|j.src='about:blank'|j.src=C", FJS_FREE, false, false, NULL},
        {"no response's, the iframe's own", "", FJS_BOTH, "r.html", "j.src=C", FJS_REFUSED, true, true, ""},
        {"the iframe's own, gone since", "", FJS_BOTH, "r.html", FJS_GONE, FJS_REFUSED, true, true, ""},
        {"the iframe's own, with more tokens since", "", FJS_BOTH, "r.html",
         "j.setAttribute('sandbox','" FJS_BOTH " allow-forms allow-modals allow-popups allow-top-navigation');j.src=C", FJS_REFUSED,
         true, true, ""},
        {"the iframe's own, with fewer tokens since", "", FJS_BOTH " allow-forms allow-modals", "r.html",
         "j.setAttribute('sandbox','" FJS_BOTH "');j.src=C", FJS_REFUSED, false, false, ""},
        {"the iframe's own, come since", "", NULL, "r.html", "j.setAttribute('sandbox','" FJS_BOTH "');j.src=C", FJS_FREE, false,
         false, NULL},
        {"its response's, the iframe's own gone since", FJS_S " allow-forms", FJS_BOTH " allow-modals", "r.html", FJS_GONE,
         FJS_REFUSED, true, true, ""},
        {"the iframe's own gone since, on a born blank", "", FJS_BOTH, "", FJS_GONE, FJS_REFUSED, true, true, ""},
        {"the iframe's own come since, on a born blank", "", NULL, "", "j.setAttribute('sandbox','" FJS_BOTH "');j.src=C", FJS_FREE,
         false, false, NULL},
        /* Rows Y: a born blank whose iframe's sandbox has changed, sent to
         * about:blank, is a new document with the new word. */
        {"a born blank, tokens come, about:blank, then a string", "", NULL, "",
         "j.onload=step;j.setAttribute('sandbox','" FJS_BOTH "');j.src='about:blank'|j.src=C", FJS_REFUSED, true, true, ""},
        {"a born blank, tokens come, an empty src, then a string", "", NULL, "",
         "j.onload=step;j.setAttribute('sandbox','" FJS_BOTH "');j.src=''|j.src=C", FJS_REFUSED, true, true, ""},
        {"a born blank, tokens gone, about:blank, then a string", "", FJS_BOTH, "",
         "j.onload=step;j.removeAttribute('sandbox');j.src='about:blank'|j.src=C", FJS_FREE, false, false, NULL},
        {"a born blank without an origin, tokens gone, about:blank, then a string", "", "allow-scripts", "",
         "j.onload=step;j.removeAttribute('sandbox');j.src='about:blank'|j.src=C", FJS_FREE, false, false, NULL},
        {"a born blank, tokens come, about:blank#x, then a string", "", NULL, "",
         "onmessage=step;j.setAttribute('sandbox','" FJS_BOTH "');j.src='about:blank#x';postMessage(1,'*')|j.src=C", FJS_FREE, false,
         false, NULL},
        {"the iframe's own gone, a string, then a page","", FJS_BOTH, "r.html", "j.removeAttribute('sandbox');j.src=N|j.src='q.html'",
         FJS_FREE, false, false, NULL},
    };
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        static char html[16384];
        char name[200], headers[300], own[200] = "", acts[512], src[32] = "";
        snprintf(headers, sizeof(headers), "Content-Type: text/html\r\n%s%s%s", rows[i].csp[0] ? "Content-Security-Policy: " : "",
                 rows[i].csp, rows[i].csp[0] ? "\r\n" : "");
        if (rows[i].own != NULL) snprintf(own, sizeof(own), " sandbox=\"%s\"", rows[i].own);
        if (rows[i].src[0] != '\0') snprintf(src, sizeof(src), " src=%s", rows[i].src);
        size_t n = 0;
        for (const char *a = rows[i].acts; *a != '\0' && n + 16 < sizeof(acts); a++)
            n += (size_t)snprintf(acts + n, sizeof(acts) - n, *a == '|' ? "},function(){" : "%c", *a);
        fake_answer(NULL, "https://fixture.test/r.html", 200, headers,
                    "<p id=old>r</p><script>onmessage=function(m){location.href=m.data}</script>");
        fake_answer(NULL, "https://fixture.test/q.html", 200, "Content-Type: text/html\r\n", FJS_TRIES);
        fake_answer(NULL, "https://fixture.test/nc.php?", 204, "", "");
        snprintf(html, sizeof(html), "<p id=out>-</p><p id=h hidden title=\"%s\"></p><script>var n=0,acts=[function(){%s}],"
                 "H=document.getElementById('h').title,C=\"javascript:'\"+H+\"'\",N=\"javascript:'<p>n</p>'\";"
                 "function step(){j=document.getElementById('j');var f=acts[n++];if(f)f()}</script>"
                 "<iframe id=j%s%s%s></iframe>%s", fjs_attr(FJS_TRIES), acts, src[0] ? " onload=step()" : "", own, src,
                 src[0] ? "" : "<script>addEventListener('load',step)</script>");
        fjs_open_at(html, false);
        Page *j = frames_of(load_root(), "j");
        const char *sees = frames_text_in(j, "x");
        bool forms = fjs_record_has("a form's submission (the sandbox has no allow-forms)"),
             modals = fjs_record_has("a modal dialog (the sandbox has no allow-modals)"),
             popups = fjs_record_has("a sandboxed document without allow-popups asked to open a window"),
             into = fjs_record_has("asked to open a window its sandbox would follow into");
        snprintf(name, sizeof(name), "frames javascript V: %s: the document shown is refused what Chrome's is", rows[i].name);
        bool ok = j != NULL && os64_streq(sees, rows[i].sees) && forms == rows[i].forms && modals == rows[i].modals &&
                  popups == (rows[i].popups != NULL && rows[i].popups[0] == '\0') &&
                  into == (rows[i].popups != NULL && rows[i].popups[0] != '\0') && s_frames_js == 0 && load_count_true(load_root());
        check(ok, name);
        if (!ok)
            fprintf(stderr, "  it got '%s', forms %d, modals %d, popups %d, into %d, its word %x\n", sees, forms, modals, popups, into,
                    j != NULL ? j->sandbox : 0);
        load_drop();
    }
    /* An open() no sandbox refuses made the windows' table. */
    windows_table_free();

    /* WHO MAY ASK once the iframe's `sandbox` has changed, rows X: nothing
     * runs while the attribute refuses an origin, whoever asks; otherwise
     * what the document is decides, and the string's (y) is of the kind the
     * code ran in (x). A response's sandbox with a later "" or
     * allow-same-origin is by the rule. */
    static const char *const words[] = {NULL, FJS_BOTH, "allow-scripts", "", "allow-same-origin"};
    static const char *const by[] = {"j.src=C", "try{j.contentWindow.location.href=C}catch(e){o.textContent+=e.name}", FJS_OWN};
    static const char *const said[] = {"src", "location", "its own location"};
    static const char *const sent[] = {"", "sandbox allow-scripts", FJS_S};
    for (int s = 0; s < 3; s++)
        for (int from = 0; from < 3; from++)
            for (int to = 0; to < 5; to++)
                for (int how = 0; how < 3; how++) {
                    char html[2048], name[300], headers[200], own[80] = "", now[120];
                    bool boxed = to == 2 || to == 3, opaque = from == 2 || s == 1, runs = !boxed && (!opaque || how == 2);
                    if (words[from] != NULL) snprintf(own, sizeof(own), " sandbox=\"%s\"", words[from]);
                    if (words[to] != NULL) snprintf(now, sizeof(now), "j.setAttribute('sandbox','%s')", words[to]);
                    else snprintf(now, sizeof(now), "j.removeAttribute('sandbox')");
                    snprintf(headers, sizeof(headers), "Content-Type: text/html\r\n%s%s%s", s ? "Content-Security-Policy: " : "",
                             sent[s], s ? "\r\n" : "");
                    fake_answer(NULL, "https://fixture.test/r.html", 200, headers,
                                "<p id=old>r</p><script>onmessage=function(m){location.href=m.data}</script>");
                    snprintf(html, sizeof(html), "<p id=o></p><script>var n=0,o=document.getElementById('o'),"
                             "C=\"javascript:'<p id=x>'+self.origin+'</p><p id=y>-</p><script>document.getElementById(`y`)"
                             ".textContent=self.origin<\\/script>'\";function step(){o.textContent+='L';if(n++)return;"
                             "j=document.getElementById('j');%s;%s}</script><iframe id=j onload=step()%s src=r.html></iframe>",
                             now, by[how], own);
                    fjs_open_at(html, false);
                    Page *j = frames_of(load_root(), "j");
                    const char *want = !runs ? "" : opaque ? "null" : "https://fixture.test";
                    const char *sees = frames_text_in(j, "x"), *string = frames_text_in(j, "y"), *hears = frames_text_in(load_root(), "o");
                    const char *hear = runs ? "LL" : opaque && how == 1 ? "LSecurityError" : "L";
                    snprintf(name, sizeof(name), "frames javascript X: %s, sandbox %s then %s, by %s: %s",
                             s ? sent[s] : "no response's sandbox", words[from] ? words[from] : "none",
                             words[to] ? words[to][0] ? words[to] : "empty" : "none", said[how], runs ? "runs" : "nothing runs");
                    bool ok = j != NULL && os64_streq(sees, want) && os64_streq(string, want) && os64_streq(hears, hear) &&
                              s_frames_js == 0 && load_count_true(load_root());
                    check(ok, name);
                    if (!ok) fprintf(stderr, "  the code '%s', the string '%s', the page '%s'\n", sees, string, hears);
                    load_drop();
                }
#undef FJS_TRIES
#undef FJS_S
#undef FJS_BOTH
#undef FJS_REFUSED
#undef FJS_FREE
#undef FJS_OPAQUE
#undef FJS_OWN
#undef FJS_GONE
}
