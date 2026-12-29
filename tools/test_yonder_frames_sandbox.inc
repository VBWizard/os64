/* AN IFRAME'S SANDBOX, yonder's half (IFRAME.md § Sandbox, as built in
 * F3.3b): every sandboxed iframe gets a Page; its document's word is the
 * attribute as it read when the navigation was performed, ORed with the word
 * of the document holding the iframe; a word refusing an origin makes the
 * document opaque at every commit, keeps no born window and sends no
 * Referer; one refusing scripts runs none of the document's own; the
 * navigation verdict and window.open read it. Autofocus refused in it is
 * the focus cases', which run the rendering update that flushes it.
 * Values are Chrome 159's (the F3.3b captures, probe_f33b.html and
 * f33b_mut.html). Included by test_yonder_scripts_host.c after the blank
 * cases, whose helpers it uses. */

#define SANDBOX_HTML "Content-Type: text/html\r\n"

/* A script of the page reading `expr` into its element `out`, a thrown
 * error read as its name. */
static const char *sandbox_read(const char *expr) {
    char code[2048];
    snprintf(code,sizeof(code),"var r;try{r=String(%s)}catch(e){r=e.name}document.getElementById('out').textContent=r",
             expr);
    (void)frames_js(code);
    return frames_text_in(&g.page,"out");
}
static bool sandbox_is(const char *got, const char *want, const char *what) {
    if (got!=NULL && os64_streq(got,want)) return true;
    printf("frames sandbox: %s read [%s], wanted [%s]\n",what,got!=NULL ? got : "(none)",want);
    return false;
}
/* The page's script run with no load drained first (frames_js drains
 * them), so a navigation it asks is still out when it returns. */
static bool sandbox_js_now(const char *code) {
    char address[2048];
    snprintf(address,sizeof(address),"javascript:void(function(){%s}())",code);
    return yonder_scripts_address(g.page.scripts,address,NULL) && script_turn();
}
/* The Referer the last request for `url` sent: its value, "" for none,
 * NULL when nothing asked for `url`. */
static const char *sandbox_referer_of(const char *url) {
    static char value[512];
    for (int i=nfake_requests-1;i>=0;i--) {
        if (!os64_streq(fake_requests[i].url,url)) continue;
        const char *at=strstr(fake_requests[i].fields,"Referer: ");
        if (at==NULL) at=strstr(fake_requests[i].extra,"Referer: ");
        value[0]='\0';
        if (at!=NULL) {
            at+=9;
            size_t n=strcspn(at,"\r\n");
            if (n>=sizeof(value)) n=sizeof(value)-1;
            memcpy(value,at,n); value[n]='\0';
        }
        return value;
    }
    return NULL;
}
/* The page's frames touched from its script, so each has a binding (a
 * frame whose document runs no script has none until touched). */
static void sandbox_touch(void) {
    (void)sandbox_js_now("document.querySelectorAll('iframe').forEach(function(f){f.contentWindow})");
}
/* Whether frame `c`'s Page and its binding are both opaque, and its
 * binding's origin is not its parent's. */
static bool sandbox_opaque(Page *c) {
    if (c!=NULL && c->parent==&g.page) sandbox_touch();
    way_origin_t bound={0}, above={0};
    bool has=c!=NULL && blank_origin_of(c,&bound), up=c!=NULL && blank_origin_of(c->parent,&above);
    bool ok=c!=NULL && c->frame_origin.opaque && has && bound.opaque && up && !way_origin_same(&bound,&above);
    if (!ok)
        printf("frames sandbox: %s word %#x page %s bound %s%s above %s same %d\n",c!=NULL ? c->way.url : "(none)",
               c!=NULL ? c->sandbox : 0,c!=NULL && c->frame_origin.opaque ? "opaque" : "tuple",
               has ? (bound.opaque ? "opaque" : bound.host) : "(none)",has && bound.file ? " file" : "",
               up ? (above.opaque ? "opaque" : above.host) : "(none)",has && up && way_origin_same(&bound,&above));
    return ok;
}

/* A frame page that runs what its parent posts and says the outcome in
 * its own element `x` and back to its parent: `sib`, `parent`, `kid` and
 * `top` navigate those windows, `sibf` and `topf` navigate the sibling and
 * the top to a fragment of the address each shows, `open` and `named`
 * call window.open. */
#define SANDBOX_LEAF "<p id=x>-</p><iframe id=kid src=k.html></iframe><script>" \
    "onmessage=function(e){var r='ok';try{" \
    "if(e.data=='sib')parent.frames[1].location.href='https://fixture.test/z.html';" \
    "else if(e.data=='parent')parent.location.href='https://fixture.test/z.html';" \
    "else if(e.data=='kid')frames[0].location.href='https://fixture.test/z.html';" \
    "else if(e.data=='top')top.location.href='https://fixture.test/elsewhere';" \
    "else if(e.data=='sibf')parent.frames[1].location.href='https://fixture.test/s.html#f';" \
    "else if(e.data=='topf')top.location.href='https://fixture.test/page#f';" \
    "else if(e.data=='open')r=String(window.open('https://fixture.test/pop.html'));" \
    "else if(e.data=='named')r=String(window.open('https://fixture.test/z.html','sib'))" \
    "}catch(x){r=x.name}document.getElementById('x').textContent=r}</script>"
static const char *const SANDBOX_NAV_REFUSED =
    "FAILED navigation: refused: a sandboxed document asked to navigate a window its sandbox does not allow it to";
static const char *const SANDBOX_CLOSE_REFUSED =
    "FAILED navigation: refused: a sandboxed frame asked to close its top, which its sandbox does not allow";
static const char *const SANDBOX_WINDOW_NAV_REFUSED =
    "FAILED navigation: refused: a sandboxed document asked to navigate a window it did not open";
static const char *const SANDBOX_WINDOW_CLOSE_REFUSED =
    "FAILED navigation: refused: a sandboxed document asked to close a window it did not open";
static const char *const SANDBOX_POPUP_REFUSED =
    "FAILED window: refused: a sandboxed document without allow-popups asked to open a window";

/* The leaf `l` (the page's first frame, sandboxed by `attr`) asked to do
 * `what`: what it says, after the frames settle. */
static const char *sandbox_leaf_does(const char *what) {
    char code[256];
    snprintf(code,sizeof(code),"frames[0].postMessage('%s','*')",what);
    (void)frames_js(code);
    frames_scripts_settle();
    Page *l=frames_of(&g.page,"l");
    return l!=NULL ? frames_text_in(l,"x") : "(no frame)";
}
static void sandbox_leaf_open(const char *attr) {
    fake_answer(NULL,"https://fixture.test/l.html",200,SANDBOX_HTML,SANDBOX_LEAF);
    fake_answer(NULL,"https://fixture.test/k.html",200,SANDBOX_HTML,"<p id=x>k</p>");
    fake_answer(NULL,"https://fixture.test/s.html",200,SANDBOX_HTML,"<p id=x>s</p>");
    fake_answer(NULL,"https://fixture.test/z.html",200,SANDBOX_HTML,"<p id=x>z</p>");
    char page[512];
    snprintf(page,sizeof(page),"<p id=out>-</p><iframe id=l sandbox='%s' src=l.html></iframe>"
             "<iframe id=sib name=sib src=s.html></iframe>",attr);
    frames_load_page(page,"https://fixture.test/page",true);
    frames_scripts_settle();
}

static void frames_sandbox_cases(void) {
    if (!s_frames_switch) {
        frames_load_page("<p id=out>-</p><iframe id=a sandbox src=f.html></iframe>","https://fixture.test/page",true);
        frames_turn();
        check(g.page.first_child==NULL,"frames sandbox (frames off): a sandboxed iframe has no Page");
        frames_load_drop();
        return;
    }

    /* THE WORD AND THE ORIGIN: a sandboxed iframe gets a Page, born and
     * navigated opaque, its word every refusal; allow-scripts and
     * allow-same-origin clear their bits and leave the tuple origin. A
     * frame inside a sandboxed document has its parent's bits with no
     * attribute of its own (invariant 1). */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p>");
        fake_answer(NULL,"https://fixture.test/n.html",200,SANDBOX_HTML,"<iframe id=leaf src=f.html></iframe>");
        frames_load_page("<p id=out>-</p><iframe id=a sandbox></iframe><iframe id=b sandbox src=f.html></iframe>"
                         "<iframe id=c sandbox='allow-scripts allow-same-origin' src=f.html></iframe>"
                         "<iframe id=n sandbox='allow-scripts allow-same-origin' src=n.html></iframe>",
                         "https://fixture.test/page",true);
        frames_turn();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && a->sandbox==WAY_SANDBOX_ALL && sandbox_opaque(a),
              "frames sandbox: a sandboxed iframe gets a Page, born opaque, its word every refusal");
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b"), *c=frames_of(&g.page,"c"), *n=frames_of(&g.page,"n");
        check(b!=NULL && os64_streq(b->way.url,"https://fixture.test/f.html") && b->sandbox==WAY_SANDBOX_ALL &&
              sandbox_opaque(b),
              "frames sandbox: its navigation commits opaque, the word every refusal");
        check(sandbox_is(sandbox_read("frames[1].document.URL"),"SecurityError","b"),
              "frames sandbox: and the page cannot reach it");
        way_origin_t bound, top;
        sandbox_touch();
        check(c!=NULL && !(c->sandbox&(WAY_SANDBOX_SCRIPTS|WAY_SANDBOX_ORIGIN)) &&
              (c->sandbox&WAY_SANDBOX_NAVIGATION) && !c->frame_origin.opaque && blank_origin_of(c,&bound) &&
              blank_origin_of(&g.page,&top) && way_origin_same(&bound,&top),
              "frames sandbox: allow-scripts allow-same-origin clear those bits; the origin is the tuple");
        check(sandbox_is(sandbox_read("frames[2].document.getElementById('x').textContent"),"f","c"),
              "frames sandbox: and the page reaches it");
        Page *leaf=n!=NULL ? frames_of(n,"leaf") : NULL;
        check(leaf!=NULL && leaf->sandbox==n->sandbox && n->sandbox!=0,
              "frames sandbox: a frame in a sandboxed document, with no attribute, has its parent's word");
        frames_load_drop();
    }

    /* A FRAME OF ANOTHER ORIGIN IS FOUND BY NAME, by the page and by a
     * sibling neither can read: one the page has never touched, one that
     * runs scripts, and not one by a name it took for itself. Each asker
     * says which of the window's frames each name gave, `-` for none. */
    {
        #define NAMED_ASK(w) "['far','board','own','none'].map(function(n){var v;try{v=" w "[n]}catch(e){}" \
            "if(!v)return '-';for(var i=0;i<" w ".length;i++)if(" w "[i]===v)return i;return '?'}).join('')"
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p>");
        fake_answer(NULL,"https://fixture.test/own.html",200,SANDBOX_HTML,
                    "<p id=x>-</p><script>window.name='own';document.getElementById('x').textContent=window.name</script>");
        fake_answer(NULL,"https://fixture.test/ask.html",200,SANDBOX_HTML,"<p id=x>-</p><script>onmessage=function(){"
                    "document.getElementById('x').textContent=" NAMED_ASK("parent.frames") "}</script>");
        frames_load_page("<p id=out>-</p><iframe name=far sandbox src=f.html></iframe>"
                         "<iframe name=board sandbox='allow-scripts' src=f.html></iframe>"
                         "<iframe id=unnamed sandbox='allow-scripts' src=own.html></iframe>"
                         "<iframe id=ask sandbox='allow-scripts' src=ask.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        (void)frames_js("frames[3].postMessage('go','*')");
        frames_scripts_settle();
        Page *own=frames_of(&g.page,"unnamed"), *ask=frames_of(&g.page,"ask");
        check(own!=NULL && sandbox_is(frames_text_in(own,"x"),"own","the name it took"),
              "frames sandbox: a frame with no name attribute took a name");
        check(ask!=NULL && sandbox_is(frames_text_in(ask,"x"),"01--","a sibling's names"),
              "frames sandbox: a sibling finds each frame by the name its iframe gives it");
        check(sandbox_is(sandbox_read(NAMED_ASK("window")),"01--","the page's names"),
              "frames sandbox: and so does the page");
        frames_load_drop();
        #undef NAMED_ASK
    }

    /* THE SNAPSHOT IS TAKEN ONCE, WHEN THE NAVIGATION IS PERFORMED at the
     * frames' turn (invariant 3): a sandbox set with the src that navigates
     * reaches that document though it is removed while the load is out;
     * the next navigation reads it again. */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p>");
        fake_answer(NULL,"https://fixture.test/g.html",200,SANDBOX_HTML,"<p id=x>g</p>");
        frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && a->sandbox==0 && !a->frame_origin.opaque,"frames sandbox: an unsandboxed frame's word is 0");
        check(sandbox_js_now("var f=document.getElementById('a');f.setAttribute('sandbox','');f.src='g.html'"),
              "frames sandbox: the page sandboxes the frame and navigates it");
        frames_turn();
        a=frames_of(&g.page,"a");
        check(a!=NULL && a->load!=NULL && a->load->sandbox==WAY_SANDBOX_ALL,
              "frames sandbox: the load carries the word read at the frames' turn");
        check(sandbox_js_now("document.getElementById('a').removeAttribute('sandbox')"),
              "frames sandbox: the sandbox is removed while the load is out");
        frames_scripts_settle();
        a=frames_of(&g.page,"a");
        check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/g.html") && a->sandbox==WAY_SANDBOX_ALL &&
              sandbox_opaque(a),
              "frames sandbox: the document it brings is sandboxed all the same");
        (void)frames_js("document.getElementById('a').src='f.html'");
        frames_scripts_settle();
        a=frames_of(&g.page,"a");
        check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/f.html") && a->sandbox==0 &&
              !a->frame_origin.opaque,
              "frames sandbox: the next navigation reads the attribute again");
        frames_load_drop();
    }
    /* ... and NOT at a script's ask, which is performed at that turn: the
     * attribute changed after the ask in the same task moves the word.
     * Chrome 159 takes it at the ask, the opposite answer in both
     * sequences (chrome_f33b_cold.txt, w7_a and w7_b; DEBTS.md, "A frame's
     * sandbox is read at the frames' turn"): this pins what yonder does. */
    for (int seq=0;seq<2;seq++) {
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p>");
        fake_answer(NULL,"https://fixture.test/g.html",200,SANDBOX_HTML,"<p id=x>g</p>");
        frames_load_page("<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        check(sandbox_js_now(seq==0 ? "var f=document.getElementById('a');f.src='g.html';f.setAttribute('sandbox','')"
                                    : "var f=document.getElementById('a');f.setAttribute('sandbox','');f.src='g.html';"
                                      "f.removeAttribute('sandbox')"),
              "frames sandbox: the attribute changes around the ask in one task");
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/g.html") &&
              a->sandbox==(seq==0 ? WAY_SANDBOX_ALL : 0u),
              seq==0 ? "frames sandbox: src then sandbox in one task commits sandboxed (Chrome: not)"
                     : "frames sandbox: sandbox, src, then none in one task commits unsandboxed (Chrome: sandboxed)");
        frames_load_drop();
    }

    /* EVERY COMMIT PATH IS OPAQUE with the origin bit (invariant 2): a
     * srcdoc, an about:blank the page asks for, and a document its own
     * script blanks under it (the bit wins over the asker's origin), each
     * unreachable; with allow-same-origin the page's. */
    {
        static const char asker[]="<iframe id=kid></iframe><script>onmessage=function(){frames[0].location='about:blank'}"
                                  "</script>";
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,asker);
        frames_load_page("<p id=out>-</p><iframe id=d sandbox=allow-scripts srcdoc='<p id=x>s</p>'></iframe>"
                         "<iframe id=b sandbox=allow-scripts src=f.html></iframe>"
                         "<iframe id=bs sandbox='allow-scripts allow-same-origin' src=f.html></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        Page *d=frames_of(&g.page,"d");
        check(d!=NULL && os64_streq(d->way.url,"about:srcdoc") && sandbox_opaque(d) &&
              sandbox_is(sandbox_read("frames[0].document.URL"),"SecurityError","srcdoc"),
              "frames sandbox: a sandboxed srcdoc is opaque and unreachable");
        (void)frames_js("frames[1].location='about:blank';frames[2].location='about:blank'");
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b"), *bs=frames_of(&g.page,"bs");
        check(b!=NULL && b->frame_asked && os64_streq(b->way.url,"about:blank") && sandbox_opaque(b) &&
              sandbox_is(sandbox_read("frames[1].document.URL"),"SecurityError","asked blank"),
              "frames sandbox: an about:blank the page asks a sandboxed frame for is opaque, unreachable");
        check(bs!=NULL && bs->frame_asked && !bs->frame_origin.opaque &&
              sandbox_is(sandbox_read("frames[2].document.URL"),"about:blank","allow-same-origin blank"),
              "frames sandbox: with allow-same-origin, of the page's origin and reached");
        frames_load_drop();

        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,asker);
        frames_load_page("<p id=out>-</p><iframe id=b sandbox=allow-scripts src=f.html></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        (void)frames_js("frames[0].postMessage('blank','*')");
        frames_scripts_settle();
        b=frames_of(&g.page,"b");
        Page *kid=b!=NULL ? frames_of(b,"kid") : NULL;
        way_origin_t own, blank;
        check(kid!=NULL && kid->frame_asked && os64_streq(kid->way.url,"about:blank") && blank_origin_of(b,&own) &&
              blank_origin_of(kid,&blank) && blank.opaque && !way_origin_same(&own,&blank),
              "frames sandbox: a sandboxed document's own blank is a new opaque origin, not its asker's");
        frames_load_drop();
    }

    /* THE BORN WINDOW: kept for the first document of a frame with
     * allow-same-origin, as any frame's; not for one refused an origin,
     * fetched or srcdoc, whose born window could not be marked (it is
     * opaque already) and whose document is shown in a new window. */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p>");
        Page *a=keep_page("<iframe id=a sandbox='allow-scripts allow-same-origin' src=f.html></iframe>","");
        check(a!=NULL && a->frame_keepable && keep_is(keep_read(""),"true|e1|https://fixture.test/f.html"),
              "frames sandbox: with allow-same-origin the born window is kept, its mark with it");
        frames_load_drop();
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p>");
        a=keep_page("<iframe id=a sandbox=allow-scripts src=f.html></iframe>","");
        uint64_t window=a!=NULL ? yonder_scripts_window_serial(yonder_frame_member(a->frame_host)) : 0;
        /* The mark throws, so the page never holds the proxy: false. */
        check(a!=NULL && a->frame_keepable && window!=0 && keep_is(keep_read(""),"false|SecurityError"),
              "frames sandbox: refused an origin, its born window cannot be marked");
        a=frames_of(&g.page,"a");
        check(a!=NULL && a->frame_navigated && os64_streq(a->way.url,"https://fixture.test/f.html") &&
              yonder_scripts_window_serial(yonder_frame_member(a->frame_host))!=window,
              "frames sandbox: and its document is shown in a new window");
        frames_load_drop();
        /* A srcdoc load names no origin of its own, so the opaque origin
         * of the window it was born with would pass for its document's:
         * still not kept, as the sandbox gives that document a new opaque
         * origin, and HTML reuses the born window only for a document of
         * its origin. */
        a=keep_page("<iframe id=a sandbox=allow-scripts srcdoc='<p id=x>s</p>'></iframe>","");
        window=a!=NULL ? yonder_scripts_window_serial(yonder_frame_member(a->frame_host)) : 0;
        check(a!=NULL && a->frame_keepable && window!=0 && keep_is(keep_read(""),"false|SecurityError"),
              "frames sandbox: a sandboxed srcdoc frame's born window cannot be marked either");
        a=frames_of(&g.page,"a");
        check(a!=NULL && a->frame_navigated && os64_streq(a->way.url,"about:srcdoc") &&
              yonder_scripts_window_serial(yonder_frame_member(a->frame_host))!=window,
              "frames sandbox: and its srcdoc document is shown in a new window");
        frames_load_drop();
    }

    /* SCRIPTS OFF (invariant 4): a frame with allow-same-origin and no
     * allow-scripts runs none of its document's scripts (inline, src,
     * module, handler attribute), parses noscript as markup, and the
     * page's own script still reaches into it. */
    {
        fake_answer(NULL,"https://fixture.test/s.js",200,"Content-Type: text/javascript\r\n",
                    "document.getElementById('x').textContent+=' src'");
        fake_answer(NULL,"https://fixture.test/m.js",200,"Content-Type: text/javascript\r\n",
                    "document.getElementById('x').textContent+=' module'");
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,
                    "<p id=x>-</p><script>document.getElementById('x').textContent+=' inline'</script>"
                    "<script src=s.js></script><script type=module src=m.js></script>"
                    "<noscript><p id=n>ns</p></noscript>"
                    "<button id=b onclick=\"document.getElementById('x').textContent+=' click'\">b</button>");
        frames_load_page("<p id=out>-</p><iframe id=a sandbox=allow-same-origin src=f.html></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        Page *a=frames_of(&g.page,"a");
        check(a!=NULL && (a->sandbox&WAY_SANDBOX_SCRIPTS) && !(a->sandbox&WAY_SANDBOX_ORIGIN) &&
              os64_streq(frames_text_in(a,"x"),"-"),
              "frames sandbox: no inline, src or module script of a scripts-off frame runs");
        check(sandbox_is(sandbox_read("frames[0].document.getElementById('n').textContent"),"ns","noscript"),
              "frames sandbox: its noscript is parsed as markup");
        check(sandbox_is(sandbox_read("frames[0].getComputedStyle(frames[0].document.querySelector('noscript')).display"
                                      "+'|'+(frames[0].document.getElementById('n').offsetHeight>0)"),"inline|true","noscript shown"),
              "frames sandbox: and its layout shows it, the document not in scripting mode");
        (void)frames_js("frames[0].document.getElementById('b').click()");
        frames_scripts_settle();
        check(os64_streq(frames_text_in(a,"x"),"-"),"frames sandbox: its handler attribute does not run");
        check(sandbox_is(sandbox_read("frames[0].eval('1+1')"),"2","eval"),
              "frames sandbox: the page's script still runs in it from outside");
        /* Its document reopened and written by the page: the written
         * script does not run, and its noscript is still markup. */
        (void)frames_js("var d=frames[0].document;d.open();d.write('<p id=x>w</p><script>document.getElementById(\"x\")"
                        ".textContent+=\" ran\"<\\/script><noscript><p id=n>ns2</p></noscript>');d.close()");
        frames_scripts_settle();
        check(sandbox_is(sandbox_read("frames[0].document.getElementById('x').textContent+'|'+"
                                      "frames[0].document.getElementById('n').textContent"),"w|ns2","written"),
              "frames sandbox: a script written into it does not run");
        /* Nor one the page makes in its document and appends there: HTML
         * prepares no script whose document has scripting disabled.
         * Chrome 159: chrome_f33b_mut.txt, append-so. */
        (void)frames_js("var d=frames[0].document,s=d.createElement('script');"
                        "s.textContent=\"document.getElementById('x').textContent='appended'\";d.body.appendChild(s)");
        frames_scripts_settle();
        check(sandbox_is(sandbox_read("frames[0].document.getElementById('x').textContent"),"w","appended"),
              "frames sandbox: a script the page appends into it does not run");
        frames_load_drop();
        /* A script its parser inserted is not marked started (its parser
         * stops at no script), so the page that moves it into its own
         * document runs it there, where HTML marked it at its insertion and
         * runs nothing. This pins the debt (DEBTS.md, "A scripts-off
         * frame's parsed scripts are not marked started"). */
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,
                    "<p id=x>-</p><script id=s>parent.document.getElementById('out').textContent='moved ran'</script>");
        frames_load_page("<p id=out>-</p><iframe id=a sandbox=allow-same-origin src=f.html></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        (void)frames_js("document.body.appendChild(frames[0].document.getElementById('s'))");
        frames_scripts_settle();
        check(sandbox_is(frames_text_in(&g.page,"out"),"moved ran","moved"),
              "frames sandbox: a scripts-off frame's parsed script moved into the page runs there (the debt)");
        frames_load_drop();
    }

    /* THE NAVIGATION GATE: a sandboxed leaf (allow-scripts
     * allow-same-origin) navigates its own child, never its sibling or its
     * parent; window.open by its sibling's name opens nothing. */
    {
        sandbox_leaf_open("allow-scripts allow-same-origin");
        unsigned long refused=frames_record_times(SANDBOX_NAV_REFUSED);
        check(sandbox_is(sandbox_leaf_does("kid"),"ok","kid"),"frames sandbox: a sandboxed leaf navigates its own child");
        Page *l=frames_of(&g.page,"l"), *kid=l!=NULL ? frames_of(l,"kid") : NULL;
        check(kid!=NULL && os64_streq(kid->way.url,"https://fixture.test/z.html"),"frames sandbox: and it goes");
        check(sandbox_is(sandbox_leaf_does("sib"),"SecurityError","sib") &&
              frames_record_times(SANDBOX_NAV_REFUSED)==refused+1,
              "frames sandbox: its sibling, though of its origin, is a SecurityError and a line on the record");
        Page *sib=frames_of(&g.page,"sib");
        check(sib!=NULL && os64_streq(sib->way.url,"https://fixture.test/s.html"),"frames sandbox: the sibling stays");
        check(sandbox_is(sandbox_leaf_does("parent"),"SecurityError","parent") && !g.stream.active,
              "frames sandbox: its parent, the page, is a SecurityError");
        /* A fragment navigation is judged as any other: HTML asks "allowed
         * by sandboxing to navigate" before it tells a fragment apart. */
        refused=frames_record_times(SANDBOX_NAV_REFUSED);
        check(sandbox_is(sandbox_leaf_does("sibf"),"SecurityError","sibf") &&
              frames_record_times(SANDBOX_NAV_REFUSED)==refused+1,
              "frames sandbox: its sibling's fragment is a SecurityError and a line on the record");
        sib=frames_of(&g.page,"sib");
        check(sib!=NULL && os64_streq(sib->way.url,"https://fixture.test/s.html"),
              "frames sandbox: the sibling keeps its address, no fragment");
        frames_load_drop();
    }

    /* TOP NAVIGATION, no activation: allow-top-navigation lets the page go
     * whatever the leaf's origin; without it, a SecurityError. */
    {
        sandbox_leaf_open("allow-scripts");
        check(sandbox_is(sandbox_leaf_does("top"),"SecurityError","top") && !g.stream.active,
              "frames sandbox: a sandboxed leaf without allow-top-navigation may not navigate the page");
        check(sandbox_is(sandbox_leaf_does("topf"),"SecurityError","topf") && !g.stream.active &&
                  os64_streq(g.page.way.url,"https://fixture.test/page"),
              "frames sandbox: nor to a fragment of it, and the page keeps its address");
        frames_load_drop();
        sandbox_leaf_open("allow-scripts allow-top-navigation-by-user-activation");
        check(sandbox_is(sandbox_leaf_does("top"),"SecurityError","top by user") && !g.stream.active,
              "frames sandbox: nor with allow-top-navigation-by-user-activation and no activation");
        frames_load_drop();
        sandbox_leaf_open("allow-scripts allow-top-navigation");
        (void)frames_js("frames[0].postMessage('top','*')");
        frames_scripts_settle();
        const yonder_trip_t *trip=pool_work.job;
        check(g.stream.active && trip!=NULL && os64_streq(trip->url,"https://fixture.test/elsewhere"),
              "frames sandbox: with allow-top-navigation, an opaque leaf navigates the page with no activation");
        if (g.stream.active) stream_drop();
        if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
        frames_load_drop();
    }

    /* CLOSING THE TOP (windows_close_self, which libdom asks for a top a
     * script opened with the document asking): a sandboxed frame without
     * allow-top-navigation may not, and the window stays, a line on the
     * record; with it, or unsandboxed, or the top's own document, it
     * closes. Chrome 159: chrome_f33b_cold_ow.txt, cl_s, cl_st, cl_n. */
    {
        static const char *const words[]={"allow-scripts","allow-scripts allow-top-navigation",
                                          "allow-scripts allow-top-navigation-by-user-activation"};
        for (int i=0;i<3;i++) {
            sandbox_leaf_open(words[i]);
            Page *l=frames_of(&g.page,"l");
            os64_dom_t *leaf=l!=NULL && l->frame_host!=NULL ? yonder_frame_binding(l->frame_host) : NULL;
            unsigned long refused=frames_record_times(SANDBOX_CLOSE_REFUSED);
            g.running=true; s_leaving=NULL;
            bool closed=leaf!=NULL && windows_close_self(NULL,leaf);
            check(leaf!=NULL && closed==(i==1) && g.running==(i!=1) &&
                  frames_record_times(SANDBOX_CLOSE_REFUSED)==refused+(i==1 ? 0 : 1),
                  i==0 ? "frames sandbox: a sandboxed frame may not close its top"
                  : i==1 ? "frames sandbox: with allow-top-navigation it closes its top"
                         : "frames sandbox: nor by user activation with none");
            g.running=true; s_leaving=NULL;
            check(windows_close_self(NULL,yonder_scripts_binding(g.page.scripts)) && !g.running,
                  "frames sandbox: the top's own document closes it all the same");
            g.running=true; s_leaving=NULL;
            frames_load_drop();
        }
        fake_answer(NULL,"https://fixture.test/l.html",200,SANDBOX_HTML,"<p id=x>l</p>");
        frames_load_page("<iframe id=l src=l.html></iframe>","https://fixture.test/page",true);
        frames_scripts_settle();
        sandbox_touch();
        Page *l=frames_of(&g.page,"l");
        check(l!=NULL && l->frame_host!=NULL && windows_close_self(NULL,yonder_frame_binding(l->frame_host)) &&
              !g.running,"frames sandbox: an unsandboxed frame closes its top");
        g.running=true; s_leaving=NULL;
        frames_load_drop();
    }

    /* POPUPS: a sandboxed frame without allow-popups, allow-popups-to-
     * escape-sandbox or not, and one with allow-popups alone (yonder makes
     * no sandboxed window), open nothing, each a line on the record.
     * Chrome 159: chrome_f33b_popups.txt, popper-s; chrome_f33b_mut.txt,
     * popper-spx. */
    {
        static const char *const without[]={"allow-scripts","allow-scripts allow-popups-to-escape-sandbox"};
        for (int i=0;i<2;i++) {
            sandbox_leaf_open(without[i]);
            unsigned long refused=frames_record_times(SANDBOX_POPUP_REFUSED);
            check(sandbox_is(sandbox_leaf_does("open"),"null","open") &&
                  frames_record_times(SANDBOX_POPUP_REFUSED)==refused+1,
                  i==0 ? "frames sandbox: window.open from a frame without allow-popups is null and a line on the record"
                       : "frames sandbox: and so with allow-popups-to-escape-sandbox alone");
            frames_load_drop();
        }
        sandbox_leaf_open("allow-scripts allow-popups");
        check(sandbox_is(sandbox_leaf_does("open"),"null","allow-popups alone"),
              "frames sandbox: allow-popups alone opens nothing (no sandboxed window is made)");
        frames_load_drop();
    }

    /* NO REFERER from a document refused an origin: its picture and its
     * scripts' requests; with allow-same-origin, its address. */
    {
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p><img src=a.png>");
        frames_load_page("<p id=out>-</p><iframe id=a sandbox=allow-scripts src=f.html></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        frames_resources();
        Page *a=frames_of(&g.page,"a");
        const yonder_picture_job_t *pj=frames_picture_out();
        check(a!=NULL && pj!=NULL && pj->generation==a->identity && pj->hooks.referrer[0]=='\0',
              "frames sandbox: an opaque frame's picture is asked for with no Referer");
        /* Touched, so its document has a member to ask. */
        sandbox_touch();
        a=frames_of(&g.page,"a");
        check(a!=NULL && blank_member(a)!=NULL && yonder_scripts_referrer(blank_member(a))==NULL,
              "frames sandbox: and its scripts' requests name none");
        frames_load_drop();
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,"<p id=x>f</p><img src=a.png>");
        frames_load_page("<p id=out>-</p><iframe id=a sandbox='allow-scripts allow-same-origin' src=f.html></iframe>",
                         "https://fixture.test/page",true);
        frames_scripts_settle();
        frames_resources();
        sandbox_touch();
        a=frames_of(&g.page,"a");
        pj=frames_picture_out();
        const char *named=yonder_scripts_referrer(blank_member(a));
        check(a!=NULL && pj!=NULL && os64_streq(pj->hooks.referrer,"https://fixture.test/f.html") && named!=NULL &&
              os64_streq(named,"https://fixture.test/f.html"),
              "frames sandbox: with allow-same-origin, both name its address");
        frames_load_drop();
    }

    /* NOR FOR ITS NAVIGATIONS (page_referrer_address): the Referer of a
     * frame loaded under it, of its own navigation, of a frame's under it
     * and of the top's under allow-top-navigation, and each document's
     * document.referrer, are none; with allow-same-origin its address,
     * without the fragment it was loaded with. Chrome 159:
     * chrome_f33b_cold.txt, nested, self, desc, top and their _so twins. */
    for (int so=0;so<2;so++) {
        static const char leaf[]="<p id=x>-</p><iframe id=n src=n.html></iframe><script>"
            "onmessage=function(e){if(e.data=='self')location.href='https://fixture.test/g.html';"
            "else if(e.data=='kid')frames[0].location.href='https://fixture.test/g.html';"
            "else if(e.data=='top')top.location.href='https://fixture.test/elsewhere'}</script>";
        static const char reads[]="<p id=r>-</p><script>"
            "document.getElementById('r').textContent=document.referrer||'(empty)'</script>";
        const char *want=so ? "https://fixture.test/f.html" : "";
        const char *shown=so ? "https://fixture.test/f.html" : "(empty)";
        char attr[160];
        snprintf(attr,sizeof(attr),"<p id=out>-</p><iframe id=a sandbox='allow-scripts allow-top-navigation%s' "
                 "src=f.html#here></iframe>",so ? " allow-same-origin" : "");
        for (int how=0;how<3;how++) {
            fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,leaf);
            fake_answer(NULL,"https://fixture.test/n.html",200,SANDBOX_HTML,reads);
            fake_answer(NULL,"https://fixture.test/g.html",200,SANDBOX_HTML,reads);
            frames_load_page(attr,"https://fixture.test/page",true);
            frames_scripts_settle();
            Page *a=frames_of(&g.page,"a");
            Page *n=a!=NULL ? frames_of(a,"n") : NULL;
            if (how==0) {
                const char *hdr=sandbox_referer_of("https://fixture.test/n.html");
                check(n!=NULL && hdr!=NULL && os64_streq(hdr,want) && sandbox_is(frames_text_in(n,"r"),shown,"nested"),
                      so ? "frames sandbox (allow-same-origin): a frame loaded under it has its address as Referer "
                           "and document.referrer"
                         : "frames sandbox: a frame loaded under an opaque one has no Referer and an empty "
                           "document.referrer");
            } else {
                (void)frames_js(how==1 ? "frames[0].postMessage('self','*')" : "frames[0].postMessage('kid','*')");
                frames_scripts_settle();
                a=frames_of(&g.page,"a");
                Page *at=how==1 ? a : a!=NULL ? frames_of(a,"n") : NULL;
                const char *hdr=sandbox_referer_of("https://fixture.test/g.html");
                check(at!=NULL && os64_streq(at->way.url,"https://fixture.test/g.html") && hdr!=NULL &&
                      os64_streq(hdr,want) && sandbox_is(frames_text_in(at,"r"),shown,how==1 ? "self" : "kid"),
                      how==1 ? (so ? "frames sandbox (allow-same-origin): its navigation of itself sends its address"
                                   : "frames sandbox: its navigation of itself sends no Referer, and the document it "
                                     "brings reads none")
                             : (so ? "frames sandbox (allow-same-origin): its navigation of a frame under it sends "
                                     "its address"
                                   : "frames sandbox: its navigation of a frame under it sends no Referer, and that "
                                     "document reads none"));
            }
            frames_load_drop();
        }
        fake_answer(NULL,"https://fixture.test/f.html",200,SANDBOX_HTML,leaf);
        fake_answer(NULL,"https://fixture.test/n.html",200,SANDBOX_HTML,reads);
        frames_load_page(attr,"https://fixture.test/page",true);
        frames_scripts_settle();
        (void)frames_js("frames[0].postMessage('top','*')");
        frames_scripts_settle();
        // The trip carries the document's address, its fragment with it,
        // and the request's Referer is made of it without the fragment
        // (libway's way_referrer_for), as the frames' requests above read.
        const yonder_trip_t *trip=pool_work.job;
        check(g.stream.active && trip!=NULL && os64_streq(trip->url,"https://fixture.test/elsewhere") &&
              os64_streq(trip->referrer,so ? "https://fixture.test/f.html#here" : ""),
              so ? "frames sandbox (allow-same-origin): its navigation of the top sends its address"
                 : "frames sandbox: its navigation of the top under allow-top-navigation sends no Referer");
        if (g.stream.active) stream_drop();
        if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
        frames_load_drop();
    }

    /* MIXED CONTENT BY THE ANCESTORS (Mixed Content § 4.3): an opaque
     * frame's requests under an https page carry that page's prohibition,
     * which its own origin cannot say; under an http page they do not. */
    {
        const char *pages[2]={"https://fixture.test/page","http://fixture.test/page"};
        for (int k=0;k<2;k++) {
            frames_load_page("<p id=out>-</p><iframe id=a sandbox=allow-scripts "
                             "srcdoc=\"<script>fetch('http://plain.test/x')</script>"
                             "<script crossorigin src=http://plain.test/s.js></script>\"></iframe>",pages[k],true);
            frames_scripts_settle();
            const yonder_fetch_job_t *asked=NULL;
            for (int i=0;i<nrequest_jobs;i++)
                if (os64_streq(request_jobs[i].job->url,"http://plain.test/x")) asked=request_jobs[i].job;
            check(asked!=NULL && asked->request.origin.opaque && asked->request.prohibits_mixed==(k==0),
                  k==0 ? "frames sandbox: an opaque frame's fetch under an https page is prohibited mixed content"
                       : "frames sandbox: and under an http page it is not");
            const yonder_script_job_t *script=NULL;
            for (int i=0;i<nscript_jobs;i++)
                if (os64_streq(script_jobs[i].job->url,"http://plain.test/s.js")) script=script_jobs[i].job;
            check(script!=NULL && script->cors && script->prohibits_mixed==(k==0),
                  k==0 ? "frames sandbox: and so is its crossorigin script"
                       : "frames sandbox: and under an http page its crossorigin script is not");
            frames_load_drop();
        }
    }
}
