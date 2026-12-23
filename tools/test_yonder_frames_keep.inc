/* A FRAME'S FIRST DOCUMENT IN THE WINDOW IT WAS BORN WITH
 * (docs/design/pending/WINDOW_KEPT.md; libdom's door is
 * tools/test_dom_frames_door.c): which arrivals
 * keep the born about:blank's window and which take a new one, what the
 * member host keeps and renews (its two serials, its items, its modules),
 * what the Page keeps (the touch) and gives up (its session entries), the
 * input key that sees a commit in the same arena, and that the arena, both
 * documents in it, is freed once. Frames on alone: with them off a frame
 * has no window. */

/* The root page at https://fixture.test/page holding `frame` and an
 * element `out`, scripts on, its frame `a` touched at once by a script
 * that marks its window (`expando`) and keeps it (`window.kept`), with
 * `more` run in that script after. */
static Page *keep_page(const char *frame, const char *more) {
    char html[1024], code[2048];
    snprintf(html,sizeof(html),"<p id=out>-</p>%s",frame);
    frames_load_page(html,"https://fixture.test/page",true);
    snprintf(code,sizeof(code),
             "var w=document.getElementById('a').contentWindow; w.expando='e1'; window.kept=w; %s",more);
    (void)frames_js(code);
    return frames_of(&g.page,"a");
}

/* What the root's script reads of frame `a` once its loads have settled:
 * whether its window proxy is the one taken (always: a proxy outlives
 * every window it stands for), the mark, which only the window kept still
 * has, and the address its document is at; another origin's window
 * answers SecurityError. */
static const char *keep_read(const char *extra) {
    char code[2048];
    frames_scripts_settle();
    snprintf(code,sizeof(code),
             "var a=document.getElementById('a'), w=a.contentWindow, r;"
             "try { r=[w===window.kept, String(w.expando), w.location.href%s].join('|'); }"
             "catch (e) { r=[w===window.kept, e.name].join('|'); }"
             "document.getElementById('out').textContent=r;",extra);
    (void)frames_js(code);
    return frames_text_in(&g.page,"out");
}
/* Whether `got` begins with `want`, saying what it was when it does not. */
static bool keep_is(const char *got, const char *want) {
    if (got!=NULL && strncmp(got,want,strlen(want))==0) return true;
    printf("frames keep: read [%s], wanted [%s...]\n",got!=NULL ? got : "(none)",want);
    return false;
}

static void frames_keep_cases(void) {
    if (!s_frames_switch) return;
    const char *html_type="Content-Type: text/html\r\n";
    char name[240];

    /* Kept: a frame inserted with a same-origin address, touched before its
     * document arrives. The window, its mark and its member are the same;
     * the member's window serial is the one it was admitted with and its
     * document serial a new one. Twice, the heap counted after the first:
     * the page's drop frees the arena, both documents in it, once. */
    for (int pass=0;pass<2;pass++) {
        size_t before=live;
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        Page *a=keep_page("<iframe id=a src=f.html></iframe>","");
        yonder_frame_t *host=a!=NULL ? a->frame_host : NULL;
        yonder_scripts_t *m=yonder_frame_member(host);
        uint64_t window=yonder_scripts_window_serial(m), commits=a!=NULL ? a->frame_commits : 0;
        check(a!=NULL && a->frame_keepable && !a->frame_navigated && m!=NULL &&
              yonder_scripts_document_serial(m)==window,
              "frames keep: a frame inserted with an address and touched is keepable, its member's serials one");
        check(keep_is(keep_read(",String(!!w.document.getElementById('x'))"),
                      "true|e1|https://fixture.test/f.html|true"),
              "frames keep: its first same-origin document is shown in the window it was born with");
        check(a->frame_host==host && yonder_frame_member(host)==m && !a->frame_keepable && a->frame_navigated &&
              a->frame_doc_cluster && a->frame_commits==commits+1 && yonder_scripts_window_serial(m)==window &&
              yonder_scripts_document_serial(m)!=window &&
              os64_streq(yonder_scripts_url(m),"https://fixture.test/f.html"),
              "frames keep: the member is kept, its window serial too, its document serial a new one");
        frames_load_drop();
        if (pass==1) check(live==before,"frames keep: the page's drop frees the arena, both documents in it, once");
    }

    /* The born about:blank's fallback base is its creator's; the document
     * the kept window shows next is at its own address, its fallback base
     * from then on, in its binding and its member host alike. */
    {
        fake_answer(NULL,"https://fixture.test/dir/f.html",200,html_type,"<p id=x>framed</p>");
        Page *a=keep_page("<iframe id=a src=dir/f.html></iframe>","window.b0=w.document.baseURI;");
        check(keep_is(keep_read(",w.document.baseURI,window.b0,(function(){var l=w.document.createElement('a');"
                                "l.href='rel.html';return l.href})()"),
                      "true|e1|https://fixture.test/dir/f.html|https://fixture.test/dir/f.html|https://fixture.test/page|"
                      "https://fixture.test/dir/rel.html"),
              "frames keep: the about:blank's base was its creator's, the kept document's is its own address");
        check(frames_js("var f=document.getElementById('a').contentDocument,s=f.createElement('script');"
                        "s.src='rel.js';f.body.appendChild(s)"),
              "frames keep: the kept document is given a script with a relative src");
        frames_scripts_settle();
        check(script_land("https://fixture.test/dir/rel.js","document.getElementById('x').textContent='rel'"),
              "frames keep: its member host resolves it against the kept document's address");
        frames_scripts_settle();
        check(a!=NULL && os64_streq(frames_text_in(a,"x"),"rel"),"frames keep: and runs it in the kept document");
        frames_load_drop();
    }

    /* A text body and a picture's page keep the window too (Chrome 159 keeps
     * both); a sound's page and another origin's document do not. */
    {
        static const struct { const char *url, *type, *body, *what; bool kept; } bodies[]={
            {"https://fixture.test/t.txt","Content-Type: text/plain\r\n","plain","text",true},
            {"https://fixture.test/p.png","Content-Type: image/png\r\n","\x89PNG","picture",true},
            {"https://fixture.test/s.mp3","Content-Type: audio/mpeg\r\n","ID3","sound",false},
        };
        for (size_t i=0;i<sizeof(bodies)/sizeof(bodies[0]);i++) {
            fake_answer(NULL,bodies[i].url,200,bodies[i].type,bodies[i].body);
            char frame[256];
            snprintf(frame,sizeof(frame),"<iframe id=a src=%s></iframe>",bodies[i].url);
            (void)keep_page(frame,"");
            snprintf(name,sizeof(name),"frames keep: a %s body %s the window",bodies[i].what,
                     bodies[i].kept?"keeps":"does not keep");
            check(keep_is(keep_read(""),bodies[i].kept ? "true|e1|" : "true|undefined|"),name);
            frames_load_drop();
        }
        fake_answer(NULL,"https://a.test/o.html",200,html_type,"<p id=x>other</p>");
        (void)keep_page("<iframe id=a src=https://a.test/o.html></iframe>","");
        check(keep_is(keep_read(""),"true|SecurityError"),
              "frames keep: another origin's document gets a window of its own");
        frames_load_drop();
    }

    /* Refused: an animation the born window runs keeps it from resting, so
     * libdom's prepare answers BUSY and the frame commits its document as
     * it would without a window to keep: in a new one, the mark gone, the
     * document shown, and the page's drop returning what both windows
     * held. The commit's own refusal and frames that cannot leave need a
     * script to run between yonder's prepare and its commit, or a runtime
     * that failed, which this harness cannot make without reaching inside
     * libdom; libdom's refusals are its door test's. */
    {
        size_t before=live;
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        Page *a=keep_page("<iframe id=a src=f.html></iframe>",
                          "w.document.body.animate([{opacity:0},{opacity:1}],100000);");
        yonder_frame_t *host=a!=NULL ? a->frame_host : NULL;
        check(a!=NULL && host!=NULL && a->frame_keepable,
              "frames keep: a frame whose born window animates is keepable until its document arrives");
        check(keep_is(keep_read(",String(!!w.document.getElementById('x'))"),
                      "true|undefined|https://fixture.test/f.html|true"),
              "frames keep: a window that is not at rest is not kept, and its document is shown in a new one");
        check(a->frame_navigated && !a->frame_keepable && a->frame_host!=NULL,
              "frames keep: the frame committed its document after the refusal, with a window of its own");
        frames_load_drop();
        check(live==before,"frames keep: a refused keep returns every allocation with the page");
    }

    /* Not kept: inserted with no address and given one by script (j), and
     * a navigation to about:blank before the first document (h). */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        Page *a=keep_page("<iframe id=a></iframe>","document.getElementById('a').src='f.html';");
        check(a!=NULL && !a->frame_keepable && keep_is(keep_read(""),"true|undefined|https://fixture.test/f.html"),
              "frames keep: an iframe given its address after its insertion gets a new window");
        frames_load_drop();
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        a=keep_page("<iframe id=a src=f.html></iframe>","");
        (void)frames_js("document.getElementById('a').src='about:blank';");
        frames_turn();
        check(a!=NULL && !a->frame_keepable,"frames keep: a navigation to about:blank before the first document ends it");
        (void)frames_js("document.getElementById('a').src='f.html';");
        check(keep_is(keep_read(""),"true|undefined|https://fixture.test/f.html"),
              "frames keep: and the document after it gets a new window");
        frames_load_drop();
    }

    /* Untouched until its first document committed: that document has no
     * window kept for it, and the window made for it later is not kept for
     * the frame's second document. */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<p id=x>second</p>");
        frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && a->frame_host==NULL && a->frame_navigated && !a->frame_keepable,
              "frames keep: an untouched frame's first document commits with no window to keep");
        (void)frames_js("var w=document.getElementById('a').contentWindow; w.expando='e1'; window.kept=w;"
                        "document.getElementById('a').src='g.html';");
        check(keep_is(keep_read(""),"true|undefined|https://fixture.test/g.html"),
              "frames keep: the window made for it is not kept for its second document");
        frames_load_drop();
    }

    /* The window's: the person's touch on the about:blank. The document's:
     * the about:blank's pushed entry, which the new document does not see
     * (variant f: the page's length as before the push, state null). */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        Page *a=keep_page("<iframe id=a src=f.html></iframe>",
                          "window.before=history.length; w.history.pushState({k:1},'','');");
        frames_touch(a);
        yonder_scripts_activate(yonder_frame_member(a->frame_host));
        check(keep_is(keep_read(",w.history.length-before,String(w.history.state)"),
                      "true|e1|https://fixture.test/f.html|0|null"),
              "frames keep: the new document's history is its own");
        check(a->touched && yonder_scripts_activated(yonder_frame_member(a->frame_host)),
              "frames keep: the touch is the window's, and the window and the Page keep it");
        frames_load_drop();
    }

    /* The window's requests, the document's scripts: a fetch() the
     * about:blank made before the keep is cancelled with its producer and
     * rejects once; the new document's own script runs (the about:blank's
     * member asked for no script once its load was queued: it was
     * superseded), and its fetch() is answered through the window. */
    {
        unsigned request_cut=request_cancels;
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                    "<p id=x>framed</p><script src=d2.js></script>");
        fake_answer(NULL,"https://fixture.test/late",200,"Content-Type: text/plain\r\n","late-body");
        fake_answer(NULL,"https://fixture.test/after",200,"Content-Type: text/plain\r\n","after-body");
        Page *a=keep_page("<iframe id=a src=f.html></iframe>",
                          "window.log=[];"
                          "w.fetch('https://fixture.test/late')"
                          ".then(function(){log.push('late-ok')},function(e){log.push('late-'+e.name)});");
        for (int i=0;i<16 && nrequest_jobs==0;i++) (void)script_turn();
        check(a!=NULL && nrequest_jobs==1,
              "frames keep: the about:blank's fetch() is out before its frame's document arrives");
        frames_scripts_settle();
        check(request_cancels==request_cut+1 && nrequest_jobs==0 && a->frame_host!=NULL &&
              os64_streq(yonder_scripts_url(yonder_frame_member(a->frame_host)),"https://fixture.test/f.html"),
              "frames keep: the keep cancelled the about:blank's fetch()");
        check(script_land("d2.js","parent.log.push('d2'); fetch('after').then(function(r){return r.text()})"
                          ".then(function(t){parent.log.push(t)})"),
              "frames keep: the new document's own script is fetched");
        frames_scripts_settle();
        check(request_land("after"),"frames keep: the new document's fetch() is out");
        frames_answers_settle();
        (void)frames_js("document.getElementById('out').textContent=log.join(',');");
        check(keep_is(frames_text_in(&g.page,"out"),"late-TypeError,d2,after-body"),
              "frames keep: the cut fetch() rejected once, the new document's script ran and its fetch() was answered");
        frames_load_drop();
    }

    /* The input key: a frame's identity and arena survive a keep, its
     * commit count does not, so an input run held across it stops. */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
        Page *a=keep_page("<iframe id=a src=f.html></iframe>","");
        uint64_t identity=a->identity, commits=a->frame_commits;
        const os64_html_document_t *doc=page_doc(a);
        check(frame_input_still(a,identity,commits,doc),"frames keep: an input run stands for the about:blank");
        (void)keep_read("");
        check(page_doc(a)==doc && a->identity==identity && !frame_input_still(a,identity,commits,doc),
              "frames keep: the same arena and Page, and the run held across the keep stops");
        frames_load_drop();
    }
}
