/* A FRAME'S DOCUMENT REOPENED (IFRAME.md § A frame's document reopened):
 * document.open(), write() and close() on a frame's document after its
 * parse, through yonder's own window: the WRITTEN load, its parse, the
 * scripts it runs inside the call that wrote them and those the frame's
 * turn runs, the end and its events inside close() in Chrome's order, what
 * the end leaves owed, the writes a script from a file may not make, and
 * the root's refusal. Each expected answer is Chrome 159's
 * (chrome_f34.txt, the kit's capture) unless its case says it comes from
 * HTML's text. Frames on alone: with them off a frame has no window. */

static bool frame_land_part(const char *url, const char *body, size_t n);

/* The root page at https://fixture.test/page#top holding `out` and the
 * frame `a` (no src: an about:blank of the page's origin), and `more`,
 * its loads and tasks settled; frame `a`'s Page. */
static Page *written_page(const char *more) {
    char html[2048];
    snprintf(html,sizeof(html),"<p id=out>-</p><iframe id=a></iframe>%s",more);
    frames_load_page(html,"https://fixture.test/page#top",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    return frames_of(&g.page,"a");
}

/* `code` run by the root's script, with `f`, `d` and `w` frame `a`'s
 * element, document and window (null when it has none); what it leaves
 * in `r` (an exception thrown: its name and message) is read back from
 * `out`. */
static const char *written_run(const char *code) {
    static char text[1024];
    char all[8192];
    snprintf(all,sizeof(all),
             "var f=document.getElementById('a'),d=f&&f.contentDocument,w=f&&f.contentWindow,r;"
             "try{%s}catch(e){r='threw '+e.name+': '+e.message;}"
             "document.getElementById('out').textContent=String(r);",code);
    (void)frames_js(all);
    os64_strcopy(text,sizeof(text),frames_text_in(&g.page,"out"));
    return text;
}

/* Whether `got` is `want`, saying what it was when it is not. */
static bool written_is(const char *got, const char *want, const char *name) {
    bool same=got!=NULL && os64_streq(got,want);
    if (!same) printf("%s: read [%s], wanted [%s]\n",name,got!=NULL ? got : "(none)",want);
    check(same,name);
    return same;
}

/* The listeners a case's log is made of, added after the open (which
 * erases the document's and the window's own): the readiness each
 * readystatechange finds, DOMContentLoaded, the window's load and the
 * iframe's load in the root. `log` is the root's. */
#define WRITTEN_LOG                                                                                     \
    "window.log=[];f.onload=function(){log.push('eload')};"                                             \
    "function listen(){d.addEventListener('readystatechange',function(){log.push('rs:'+d.readyState)});" \
    "d.addEventListener('DOMContentLoaded',function(){log.push('dcl')});"                               \
    "w.addEventListener('load',function(){log.push('wload')});}"

/* A DOCUMENT ITS OWN SCRIPT OPENS keeps its address and its fallback base
 * (Chrome 159): what it inherited from its creator, on a
 * page whose base is not its address, or was given. The base a `base` element
 * of the old document set goes with the element. A relative script it then
 * writes loads from there, an about:blank frame it writes inherits from it,
 * its cookies are those it had, and a srcdoc document stays in no-quirks
 * mode. Another document's script opening it later still gives it that
 * script's address and base, which it keeps when it opens itself again. The
 * timer opens it twice. */
static void written_itself_cases(void) {
#define KEPT_AT "https://fixture.test/other/dir/"
    static const struct { const char *name, *frame, *setup, *url, *base; } rows[]={
        {"a srcdoc document","srcdoc='<p>s</p>'","","about:srcdoc",KEPT_AT},
        {"a srcdoc document with a base of its own","srcdoc='<base href=/inner/><p>s</p>'","","about:srcdoc",KEPT_AT},
        {"a born about:blank","","","about:blank",KEPT_AT},
        {"an about:blank its src asked for","","f.src='about:blank'","about:blank",KEPT_AT},
        {"an about:blank a script asked for","","w.location='about:blank'","about:blank",KEPT_AT},
        {"a javascript: address's string","","f.src='javascript:\"<p>j</p>\"'","about:blank",KEPT_AT},
        {"a javascript: address's string over a srcdoc document","srcdoc='<p>s</p>'","w.location='javascript:\"<p>j</p>\"'","about:srcdoc",KEPT_AT},
        {"a document at a fragment","src=/far/f.html#h","","https://fixture.test/far/f.html#h","https://fixture.test/far/f.html#h"},
        {"a blob: document","","f.src=window.blob=URL.createObjectURL(new Blob(['<p>b</p>'],{type:'text/html'}))",NULL,NULL},
        {"a document from the network","src=/far/f.html","","https://fixture.test/far/f.html","https://fixture.test/far/f.html"},
    };
    const char *html_type="text/html; charset=utf-8";
    static char want[1024], page[1024], name[256], inner[512], jar[256];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) for (int timer=0;timer<2;timer++) {
        fake_answer(NULL,"https://fixture.test/far/f.html",200,html_type,"<p>framed</p>");
        snprintf(page,sizeof(page),"<base href=/other/dir/><p id=out>-</p><iframe id=a %s></iframe>",rows[i].frame);
        frames_load_page(page,"https://fixture.test/dir/page",true);
        frames_turn(); (void)frames_load_settle(NULL); frames_scripts_settle();
        if (rows[i].setup[0]!=0) {
            (void)written_run(rows[i].setup);
            frames_turn(); (void)frames_load_settle(NULL); frames_scripts_settle();
        }
        /* A relative address against a blob: is none. */
        bool none=rows[i].base==NULL;
        Page *kept=frames_of(&g.page,"a");
        bool srcdoc=kept!=NULL && kept->frame_srcdoc, memory=kept!=NULL && kept->frame_memory;
        bool asked=kept!=NULL && kept->frame_asked, holders=kept!=NULL && kept->frame_holders_cookies;
        bool encrypted=kept!=NULL && kept->encrypted;
        /* The two rows that have such a fact to keep. */
        snprintf(name,sizeof(name),"frames written: %s is of the kind its row means",rows[i].name);
        check(asked==os64_streq(rows[i].name,"an about:blank a script asked for") &&
              holders==(strstr(rows[i].name,"over a srcdoc")!=NULL),name);
        /* The address the jar is asked for: the page's, for a document with
         * no address of its own that a cookie can be of; none ("-") for a
         * javascript: string over an about:blank, which reads no cookies
         * (tools/test_yonder_frames_javascript.inc). */
        os64_strcopy(fake_cookie_url,sizeof(fake_cookie_url),"-");
        (void)written_run("window.cookies=d.cookie;window.mode=d.compatMode");
        os64_strcopy(jar,sizeof(jar),fake_cookie_url);
        snprintf(want,sizeof(want),"%s",none ? jar : os64_streq(rows[i].name,"a javascript: address's string") ? "-"
                                           : strstr(rows[i].base,"/other/")!=NULL ? "https://fixture.test/dir/page"
                                                                                       : "https://fixture.test/far/f.html");
        jar[strcspn(jar,"#")]=0;
        snprintf(name,sizeof(name),"frames written: the address the cookies of %s are of",rows[i].name);
        written_is(jar,want,name);
        snprintf(inner,sizeof(inner),"var code='%sdocument.open();document.write(\"<img id=i src=rel.png><iframe id=k></iframe>"
                 "<script src=rel.js></'+'script>\");document.close()';%s",
                 timer ? "document.open();document.close();" : "",
                 timer ? "w.setTimeout(code,0)" : "var s=d.createElement('script');s.textContent=code;d.body.appendChild(s)");
        (void)written_run(inner);
        frames_scripts_settle(); frames_turn(); (void)frames_load_settle(NULL);
        const char *rel=none ? "" : !strncmp(rows[i].base,KEPT_AT,sizeof(KEPT_AT)-1) ? "/other/dir/rel.js" : "/far/rel.js";
        snprintf(name,sizeof(name),"frames written: %s opened by its own %s: ",rows[i].name,timer ? "timer" : "script");
        size_t n=strlen(name);
        if (!none) {
            snprintf(name+n,sizeof(name)-n,"%s","its relative script loads");
            check(script_land(rel,"parent.relran='yes'"),name);
        }
        frames_scripts_settle();
        if (none) snprintf(want,sizeof(want),"true|true|rel.png|true|");
        else snprintf(want,sizeof(want),"%s|%s|%.*s/rel.png|%.*s|yes",rows[i].url,rows[i].base,
                      (int)(strrchr(rows[i].base,'/')-rows[i].base),rows[i].base,(int)strcspn(rows[i].base,"#"),rows[i].base);
        snprintf(name+n,sizeof(name)-n,"%s","its address and base are kept");
        written_is(none ? written_run("r=[d.URL===blob,d.baseURI===blob,d.getElementById('i').src,"
                                      "d.getElementById('k').contentDocument.baseURI===blob,window.relran].join('|')")
                        : written_run("r=[d.URL,d.baseURI,d.getElementById('i').src,"
                                      "d.getElementById('k').contentDocument.baseURI.split('#')[0],window.relran].join('|')"),want,name);
        /* Reading the src of an image with no address can queue its error. */
        frames_scripts_settle();
        snprintf(name+n,sizeof(name)-n,"%s","it is of the kind it was");
        check(kept!=NULL && frames_of(&g.page,"a")==kept && kept->frame_srcdoc==srcdoc && kept->frame_memory==memory &&
              kept->frame_asked==asked && kept->frame_holders_cookies==holders && kept->encrypted==encrypted &&
              (none || os64_streq(kept->way.url,rows[i].url)),name);
        snprintf(name+n,sizeof(name)-n,"%s","its cookies are those it had, and its mode the one it had");
        os64_strcopy(fake_cookie_url,sizeof(fake_cookie_url),"-");
        written_is(written_run("r=[d.cookie===cookies,d.compatMode===mode].join('|')"),"true|true",name);
        fake_cookie_url[strcspn(fake_cookie_url,"#")]=0;
        written_is(fake_cookie_url,jar,name);
        snprintf(name+n,sizeof(name)-n,"%s","then the page opens it");
        written_is(written_run("d.open();d.write('<img id=i src=rel.png>');d.close();r=[d.URL,d.baseURI,d.getElementById('i').src].join('|')"),
                   "https://fixture.test/dir/page|https://fixture.test/dir/page|https://fixture.test/dir/rel.png",name);
        check(kept!=NULL && !kept->frame_srcdoc && !kept->frame_memory,name);
        snprintf(name+n,sizeof(name)-n,"%s","and then it opens itself");
        (void)written_run("w.setTimeout(\"document.open();document.write('<img id=i src=rel.png>');document.close()\",0)");
        frames_scripts_settle(); frames_turn(); frames_scripts_settle();
        written_is(written_run("r=[d.URL,d.baseURI,d.getElementById('i').src,d.compatMode===mode].join('|')"),
                   "https://fixture.test/dir/page|https://fixture.test/dir/page|https://fixture.test/dir/rel.png|true",name);
        frames_load_drop();
    }
#undef KEPT_AT
}

/* THE MODE OF A DOCUMENT OPENED AGAIN, and its base after the page moved
 * its own (Chrome 159, 35 rows): five kinds of document, each left as it
 * is, opened by its own timer or by the page, the text written with a
 * doctype or without, and the page's `<base href>` moved before that or
 * not. A srcdoc document is in no-quirks mode in every row; the others are
 * in quirks mode without a doctype. The base is the one the document was
 * made with, until the page opens it. */
static void written_mode_cases(void) {
    static const struct { const char *name, *frame, *setup, *base; bool standard; } kinds[]={
        {"srcdoc","srcdoc='<p>x</p>'","","https://fixture.test/other/dir/",true},
        {"srcdoc with a doctype","srcdoc='<!DOCTYPE html><p>x</p>'","","https://fixture.test/other/dir/",true},
        {"about:blank","","","https://fixture.test/other/dir/",false},
        {"blob:","","f.src=URL.createObjectURL(new Blob(['<p>x</p>'],{type:'text/html'}))",NULL,false},
        {"fetched","src=/dir/f.html","","https://fixture.test/dir/f.html",false},
    };
    enum { NOBODY, ITSELF, THE_PAGE };
    static const struct { const char *name, *text; int opener; bool moved; } rows[]={
        {"left as it is","",NOBODY,false},
        {"opened by itself","<p>y</p>",ITSELF,false},
        {"opened by the page","<p>y</p>",THE_PAGE,false},
        {"opened by itself with a doctype","<!DOCTYPE html><p>y</p>",ITSELF,false},
        {"left as it is, the page's base moved","",NOBODY,true},
        {"opened by itself, the page's base moved","<p>y</p>",ITSELF,true},
        {"opened by the page, the page's base moved","<p>y</p>",THE_PAGE,true},
    };
    static char page[512], code[1024], name[256], want[1024], url[256];
    for (size_t k=0;k<sizeof(kinds)/sizeof(*kinds);k++) for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer(NULL,"https://fixture.test/dir/f.html",200,"text/html; charset=utf-8","<p>x</p>");
        snprintf(page,sizeof(page),"<!DOCTYPE html><base id=b href=/other/dir/><p id=out>-</p><iframe id=a %s></iframe>",
                 kinds[k].frame);
        frames_load_page(page,"https://fixture.test/dir/top",true);
        frames_turn(); (void)frames_load_settle(NULL); frames_scripts_settle();
        if (kinds[k].setup[0]!=0) {
            (void)written_run(kinds[k].setup);
            frames_turn(); (void)frames_load_settle(NULL); frames_scripts_settle();
        }
        /* The document is asked its base before the page's moves (DEBTS: an
         * about:blank frame takes its base when it first needs one). */
        os64_strcopy(url,sizeof(url),written_run("d.baseURI;r=d.URL"));
        if (rows[i].moved) (void)written_run("document.getElementById('b').href='/moved/dir/'");
        if (rows[i].opener!=NOBODY) {
            snprintf(code,sizeof(code),rows[i].opener==ITSELF
                         ? "w.setTimeout(\"document.open();document.write('%s');document.close()\",0)"
                         : "d.open();d.write('%s');d.close()",rows[i].text);
            (void)written_run(code);
            frames_scripts_settle(); frames_turn(); frames_scripts_settle();
        }
        const char *base=rows[i].opener==THE_PAGE ? "https://fixture.test/dir/top" : kinds[k].base!=NULL ? kinds[k].base : url;
        bool standard=kinds[k].standard || !strncmp(rows[i].text,"<!DOCTYPE",9);
        bool none=kinds[k].base==NULL && rows[i].opener!=THE_PAGE;
        snprintf(want,sizeof(want),"%s|%s|%s|%.*srel.js|%.*srel.png",standard ? "CSS1Compat" : "BackCompat",
                 rows[i].opener==THE_PAGE ? base : url,base,none ? 0 : (int)(strrchr(base,'/')-base)+1,base,
                 none ? 0 : (int)(strrchr(base,'/')-base)+1,base);
        snprintf(name,sizeof(name),"frames written: %s, %s: its mode, address and base",kinds[k].name,rows[i].name);
        written_is(written_run("var l=d.createElement('a');l.href='rel.js';d.body.append(l);"
                               "var g=d.createElement('img');g.src='rel.png';d.body.append(g);"
                               "r=[d.compatMode,d.URL,d.baseURI,l.href,g.src].join('|')"),want,name);
        frames_scripts_settle();
        frames_load_drop();
    }
}

static void frames_written_cases(void) {
    if (!s_frames_switch) return;
    const char *html_type="Content-Type: text/html\r\n";
    size_t before;

    /* open(), write() and close() from the parent, Chrome's order: the
     * written inline script runs inside the write that wrote it, changing
     * the written document before write() returns; close() reaches the end
     * and fires inside itself readiness "interactive", DOMContentLoaded,
     * readiness "complete", the window's load and the iframe's, in the
     * parent's realm. The document is the same node, at the parent's
     * address without its fragment, and the record says where the script
     * ran. Twice, the heap counted after the first. */
    for (int pass=0;pass<2;pass++) {
        before=live;
        Page *a=written_page("");
        check(a!=NULL,"frames written: the page and its frame");
        written_is(written_run(WRITTEN_LOG
                               "var same=d;d.open();listen();"
                               "d.write('<p id=x>hi</p><script>document.getElementById(\"x\").textContent+=\"!\";"
                               "parent.seen=document.getElementById(\"x\").textContent<\\/script>');"
                               "log.push('wrote '+window.seen+' '+d.readyState);d.close();"
                               "log.push('closed '+d.readyState);"
                               "r=log.join()+'|'+(same===f.contentDocument)+'|'+d.URL;"),
                   "wrote hi! loading,rs:interactive,dcl,rs:complete,wload,eload,closed complete|true|"
                   "https://fixture.test/page",
                   "frames written: the written script runs inside the write, the end inside close()");
        a=frames_of(&g.page,"a");
        written_is(frames_text_in(a,"x"),"hi!","frames written: the frame's Page shows the written document");
        check(a!=NULL && a->load==NULL && a->loaded && a->parse_over && !a->frame_keepable &&
              !a->frame_inherits && os64_streq(a->way.url,"https://fixture.test/page"),
              "frames written: the WRITTEN load ended at the end, the frame loaded, at the parent's address");
        check(s_frame_loads==0 && s_frame_running_n==0 && s_frame_queued==0,
              "frames written: a WRITTEN load is in none of the loads' counts");
        frames_scripts_settle();
        written_is(written_run("r=log.join('/')"),
                   "wrote hi! loading/rs:interactive/dcl/rs:complete/wload/eload/closed complete",
                   "frames written: nothing the end fired inside close() fires again");
        frames_load_drop();
        if (pass==1) check(live==before,"frames written: the page's drop frees what the written document held");
    }

    /* A second open() replaces the first written document; a write with no
     * open() after the end is an open() of its own (HTML's implicit
     * open), the document "loading" until close(). */
    (void)written_page("");
    written_is(written_run("d.open();d.write('<p id=x>one</p>');d.close();var first=d.getElementById('x').textContent;"
                           "d.open();d.write('<p id=y>two</p>');d.close();"
                           "r=[first,!!d.getElementById('x'),d.getElementById('y').textContent].join('|');"),
               "one|false|two","frames written: a second open() replaces the first written document");
    written_is(written_run("d.write('<p id=z>implicit</p>');var was=d.readyState;"
                           "r=[d.getElementById('z').textContent,!!d.getElementById('y'),was].join('|');d.close();"),
               "implicit|false|loading","frames written: a write after the end opens the document again");
    written_is(written_run("r=d.readyState+'|'+d.getElementById('z').textContent"),"complete|implicit",
               "frames written: and close() ends that one");
    frames_load_drop();

    /* A written style element holds the load past close(), as Chrome 159
     * holds it (its sheet is taken after the call), and the frame's turn
     * fires it; the style applies at once. */
    (void)written_page("");
    written_is(written_run(WRITTEN_LOG "d.open();listen();"
                           "d.write('<style>h2{color:#8a1c1c}</style><h2 id=h>styled</h2>');d.close();"
                           "r=log.join()+'|'+d.readyState+'|'+w.getComputedStyle(d.getElementById('h')).color;"),
               "rs:interactive,dcl,rs:complete|complete|rgb(138, 28, 28)",
               "frames written: a written style element holds the load past close()");
    frames_scripts_settle();
    written_is(written_run("r=log.join()"),"rs:interactive,dcl,rs:complete,wload,eload",
               "frames written: the frame's turn fires the load a written style held");
    frames_load_drop();

    /* The load a written style held is that document's: a second open()
     * ends what was owed, so the frame's turn fires nothing into the
     * document still being written, and its own end fires each once. */
    (void)written_page("");
    written_is(written_run(WRITTEN_LOG "d.open();d.write('<style>h2{color:#8a1c1c}</style>');d.close();"
                           "d.open();listen();d.write('<p id=x>second</p>');r=log.join()+'|'+d.readyState"),
               "|loading","frames written: a document whose style holds its load is opened again");
    frames_scripts_settle();
    written_is(written_run("r=log.join()+'|'+d.readyState"),"|loading",
               "frames written: the load the first document was owed is not the second's");
    written_is(written_run("d.close();r=log.join()+'|'+d.readyState"),
               "rs:interactive,dcl,rs:complete,wload,eload|complete",
               "frames written: whose own end fires each once");
    frames_load_drop();

    /* open() erases the document's listeners and the window's, handler
     * slots included; a timer the window set before survives it. */
    (void)written_page("");
    written_is(written_run("window.heard=[];d.addEventListener('ping',function(){heard.push('doc')});"
                           "w.addEventListener('ping',function(){heard.push('win')});"
                           "w.onresize=function(){heard.push('slot')};"
                           "w.setTimeout(function(){parent.timer='fired'},0);"
                           "d.open();d.dispatchEvent(new w.Event('ping'));w.dispatchEvent(new w.Event('ping'));"
                           "w.dispatchEvent(new w.Event('resize'));d.write('<p>x</p>');d.close();"
                           "r=heard.length+'|'+(w.onresize===null);"),
               "0|true","frames written: open() erases the document's and the window's listeners");
    frames_scripts_settle();
    written_is(written_run("r=String(window.timer)"),"fired","frames written: the window's timer survives open()");
    frames_load_drop();

    /* The root's own document is never reopened: open() and a write after
     * its parse throw, as they did before frames could be written. */
    (void)written_page("");
    written_is(written_run("document.open();r='opened'"),
               "threw InvalidStateError: document.write after the parse has ended would replace the document, "
               "which this browser does not do",
               "frames written: the root's open() after its parse is refused");
    written_is(written_run("document.write('x');r='wrote'"),
               "threw InvalidStateError: document.write after the parse has ended would replace the document, "
               "which this browser does not do",
               "frames written: the root's write() after its parse is refused");
    frames_load_drop();

    /* A script from a file writing with no insertion point is ignored, for
     * a frame's document and the root's (HTML's ignore-destructive-writes
     * counter, which counts any script from a file, inserted by the parser
     * or by a verb: from HTML's text, not captured); the script goes on. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p><script async src=late.js></script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    (void)written_run("var s=document.createElement('script');s.src='root.js';document.body.appendChild(s);r='inserted'");
    check(script_land("root.js","try{document.write('<p id=rl>no</p>');window.rootsaid='ok'}"
                                "catch(e){window.rootsaid=e.name}"),
          "frames written: the root's script from a file lands");
    check(script_land("late.js","try{document.write('<p id=late>no</p>');parent.framesaid='ok'}"
                                "catch(e){parent.framesaid=e.name}"),
          "frames written: the frame's script from a file lands");
    frames_scripts_settle();
    written_is(written_run("r=[window.rootsaid,window.framesaid,!!document.getElementById('rl'),"
                           "!!d.getElementById('late'),d.getElementById('x').textContent].join('|')"),
               "ok|ok|false|false|framed","frames written: a write from a script of a file is ignored");
    frames_load_drop();

    /* A module writing with no insertion point is ignored too (the same
     * counter, which counts a module: from HTML's text, not captured). */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<p id=x>framed</p><script type=module src=m.js></script>");
    fake_answer(NULL,"https://fixture.test/m.js",200,FMOD_JS,
                "try{document.write('<p id=mw>no</p>');parent.modsaid='ok'}catch(e){parent.modsaid=e.name}");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    fmod_settle();
    written_is(written_run("r=[window.modsaid,!!d.getElementById('mw'),d.getElementById('x').textContent].join('|')"),
               "ok|false|framed","frames written: a write from a module is ignored");
    frames_load_drop();

    /* A script the frame's own document runs (one inserted, so no insertion
     * point) opens its own document: the entry document is that document,
     * so the address stays its own, and its close fires the iframe its
     * load inside the call (probe_f34's own-inline-script rows). */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>"
                     "<script>window.loads=0;document.getElementById('a').onload=function(){loads++}</script>",
                     "https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    written_is(written_run("var b=loads,s=d.createElement('script');s.textContent="
                           "'document.open();document.write(\"<p id=own>own</p>\");document.close();window.ownURL=document.URL';"
                           "d.body.appendChild(s);"
                           "r=[w.ownURL,!!d.getElementById('own'),!!d.getElementById('x'),d.readyState,loads-b].join('|')"),
               "https://fixture.test/f.html|true|false|complete|1",
               "frames written: a frame's own script reopens its document at its own address");
    frames_load_drop();

    /* A srcdoc document reopened is one no more: its address is the
     * opener's, and a reload would load that address and not the
     * iframe's srcdoc. */
    frames_load_page("<p id=out>-</p><iframe id=a srcdoc='<p id=s>from srcdoc</p>'></iframe>",
                     "https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    {
        Page *sd=frames_of(&g.page,"a");
        check(sd!=NULL && sd->frame_srcdoc,"frames written: the srcdoc frame shows its srcdoc");
        written_is(written_run("var was=d.URL;d.open();d.write('<p id=w>w</p>');d.close();r=was+'|'+d.URL"),
                   "about:srcdoc|https://fixture.test/page","frames written: a reopened srcdoc document is at the opener's address");
        check(sd!=NULL && !sd->frame_srcdoc,"frames written: and is a srcdoc document no more");
    }
    frames_load_drop();

    written_itself_cases();
    written_mode_cases();

    /* What the old document had in flight does not belong to the new one
     * (Q9): a deferred script and an async one still fetching never run,
     * and a sheet arriving after open() holds nothing and styles nothing. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<link rel=stylesheet href=old.css><p id=x>framed</p>"
                "<script defer src=old-defer.js></script><script async src=old-async.js></script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    written_is(written_run(WRITTEN_LOG "d.open();listen();d.write('<p id=x>new</p>');d.close();r=log.join()"),
               "rs:interactive,dcl,rs:complete,wload,eload",
               "frames written: the old document's sheet and scripts hold none of the new one's end");
    (void)script_land("old-defer.js","parent.oldran='defer';");
    (void)script_land("old-async.js","parent.oldran='async';");
    (void)sheet_land("old.css","p{color:red}");
    frames_scripts_settle();
    written_is(written_run("r=[String(window.oldran),w.getComputedStyle(d.getElementById('x')).color,log.length].join('|')"),
               "undefined|rgb(0, 0, 0)|5",
               "frames written: the old document's scripts never run, its sheet arriving after changes nothing");
    frames_load_drop();

    /* open() from a frame's own scripts: an async script from a file
     * (its write after open() has the written parse's insertion point, and
     * its item lives to its end, so its element hears its load, the
     * listeners added after the open's erase: the kit's chrome_f35_mut.txt)
     * and an inline script a verb inserted. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p><script async src=own.js></script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    check(script_land("own.js","var me=document.currentScript;document.open();"
                               "me.addEventListener('load',function(){parent.ownheard='load '+document.readyState});"
                               "me.onload=function(){parent.ownheard2='onload'};"
                               "document.write('<p id=n>new</p>');document.close();"
                               "parent.ownsaid='survived '+document.getElementById('n').textContent;"),
          "frames written: the frame's own script lands");
    frames_scripts_settle();
    written_is(written_run("r=[window.ownsaid,window.ownheard,window.ownheard2,!!d.getElementById('x')].join('|')"),
               "survived new|load complete|onload|false",
               "frames written: an async script of the frame opens its document, runs to its end and hears its load");
    written_is(written_run("var s=d.createElement('script');"
                           "s.textContent='document.open();document.write(\"<p id=m>made</p>\");document.close();"
                           "parent.made=document.getElementById(\"m\").textContent';"
                           "d.body.appendChild(s);r=String(window.made)+'|'+d.readyState;"),
               "made|complete","frames written: an inserted inline script opens its document inside the insert");
    frames_load_drop();

    /* The insertion point: a script the frame's own parse stopped at
     * writes where it stands; a written script writes where it stands in
     * the write that wrote it, and gives the point back at its end, so a
     * later open() opens; a second write behind a blocking script waits
     * with it, and is parsed after it ran (the kit's chrome_f35_mut.txt). */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<script>document.write('<p id=w>w</p>')</script><p id=after>a</p>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    written_is(written_run("r=[].map.call(d.querySelectorAll('p'),function(p){return p.id}).join()"),"w,after",
               "frames written: a script the frame's parse stopped at writes where it stands");
    frames_load_drop();

    (void)written_page("");
    written_is(written_run("d.open();d.write('<script>document.write(\"<b id=A>A</b>\")<\\/script><i id=B>B</i>');"
                           "d.close();r=[].map.call(d.querySelectorAll('b,i'),function(x){return x.id}).join()"),
               "A,B","frames written: a written script writes where it stands in the write");
    written_is(written_run("d.open();d.write('<p id=second>s</p>');d.close();"
                           "r=!!d.getElementById('second')+'|'+!!d.getElementById('A')"),
               "true|false","frames written: and gives the point back, so a later open() opens");
    frames_load_drop();

    (void)written_page("");
    written_is(written_run("d.open();d.write('<script src=behind.js><\\/script>');d.write('<p id=after2>a</p>');"
                           "r=!!d.getElementById('after2')+'|'+d.readyState"),
               "false|loading","frames written: a second write waits behind a blocking script");
    check(script_land("behind.js","parent.behind=!!document.getElementById('after2');"),
          "frames written: the blocking script lands");
    frames_scripts_settle();
    written_is(written_run("r=window.behind+'|'+!!d.getElementById('after2');d.close();"),"false|true",
               "frames written: and is parsed after the script ran");
    frames_load_drop();

    /* What holds the end: a written blocking script waits for the frame's
     * turn, and what is written behind it waits too; an iframe written in
     * the document holds the load, which is owed; a deferred script holds
     * DOMContentLoaded and the load. The readiness reaches "complete"
     * inside close() whatever is held (Chrome 159), so what fires later
     * finds it already there and moves nothing. */
    (void)written_page("");
    written_is(written_run(WRITTEN_LOG "d.open();listen();"
                           "d.write('<script src=slow.js><\\/script><p id=after>a</p>');"
                           "r=!!d.getElementById('after')+'|'+d.readyState;"),
               "false|loading","frames written: what is written behind a blocking script waits for it");
    check(script_land("slow.js","parent.slow=document.readyState;"),"frames written: the blocking script lands");
    frames_scripts_settle();
    written_is(written_run("d.close();r=!!d.getElementById('after')+'|'+window.slow+'|'+log.join()+'|'+d.readyState"),
               "true|loading|rs:interactive,dcl,rs:complete,wload,eload|complete",
               "frames written: the frame's turn ran it, and close() then reached the end inside itself");
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<p>inner</p>");
    (void)written_page("");
    written_is(written_run(WRITTEN_LOG "d.open();listen();d.write('<iframe src=g.html></iframe>');d.close();"
                           "r=log.join()+'|'+d.readyState;"),
               "rs:interactive,dcl,rs:complete|complete","frames written: an iframe written in it holds the load");
    frames_scripts_settle();
    written_is(written_run("r=log.join()+'|'+d.readyState"),"rs:interactive,dcl,rs:complete,wload,eload|complete",
               "frames written: the held load fires later, the readiness moved once");
    frames_load_drop();

    (void)written_page("");
    written_is(written_run(WRITTEN_LOG "d.open();listen();d.write('<script defer src=late.js><\\/script>');d.close();"
                           "r=log.join()+'|'+d.readyState;"),
               "rs:interactive,rs:complete|complete","frames written: a deferred script holds DOMContentLoaded");
    check(script_land("late.js","parent.log.push('deferred '+document.readyState);"),
          "frames written: the deferred script lands");
    frames_scripts_settle();
    written_is(written_run("r=log.join()+'|'+d.readyState"),
               "rs:interactive,rs:complete,deferred complete,dcl,wload,eload|complete",
               "frames written: DOMContentLoaded and the load later, the readiness moved by neither");
    frames_load_drop();

    /* open() on a frame whose fetched load is still arriving (probe_f34's
     * arriving rows, which QEMU's timing cannot hold mid-load): the
     * document is answered, the parse abandoned, so nothing still to
     * arrive is parsed and no script of it runs, and the written document
     * ends inside close() with one element load. A write with no open()
     * is the same open (HTML's implicit open). The first part is padded
     * past the 1024 bytes the encoding's sniff may wait for. */
    char slow_head[1400], slow_all[1600];
    int slow_n=snprintf(slow_head,sizeof(slow_head),"<p id=early>early</p><!--%01100d-->",0);
    snprintf(slow_all,sizeof(slow_all),"%s<p id=late>late</p><script>parent.lateRan=1</script>",slow_head);
    for (int implicit=0;implicit<2;implicit++) {
        char name[160];
        fake_answer(NULL,"https://fixture.test/slow.html",200,html_type,slow_all);
        frames_load_page("<p id=out>-</p><iframe id=a src=slow.html></iframe>","https://fixture.test/page",true);
        frames_turn();
        (void)frames_load_turn();
        check(frame_land_part("https://fixture.test/slow.html",slow_head,(size_t)slow_n),
              "frames written: the slow frame's first bytes arrive");
        (void)frames_load_turn();
        Page *sa=frames_of(&g.page,"a");
        check(sa!=NULL && sa->load!=NULL && sa->load->state==FRAME_LOAD_PARSING,
              "frames written: the slow frame is parsing what arrived");
        snprintf(name,sizeof(name),"frames written: a %s on a frame still arriving",implicit ? "write" : "open()");
        written_is(written_run(implicit
                                   ? WRITTEN_LOG "var was=d.readyState+','+!!d.getElementById('early');"
                                     "d.write('<p id=sw>sw</p>');listen();var now=d.readyState+','+"
                                     "!!d.getElementById('early');d.close();r=was+'|'+now+'|'+log.join()"
                                   : WRITTEN_LOG "var was=d.readyState+','+!!d.getElementById('early');"
                                     "var same=d.open()===d;listen();d.write('<p id=sw>sw</p>');d.close();"
                                     "r=was+'|'+same+'|'+log.join()"),
                   implicit ? "loading,true|loading,false|rs:interactive,dcl,rs:complete,wload,eload"
                            : "loading,true|true|rs:interactive,dcl,rs:complete,wload,eload",name);
        frames_scripts_settle();
        snprintf(name,sizeof(name),"frames written: nothing more of the old load arrives (%s)",
                 implicit ? "write" : "open()");
        written_is(written_run("r=[!!d.getElementById('late'),String(window.lateRan),!!d.getElementById('sw'),"
                               "log.join()].join('|')"),
                   "false|undefined|true|rs:interactive,dcl,rs:complete,wload,eload",name);
        frames_load_drop();
    }

    /* A write on a frame whose parse is stopped at a script still being
     * fetched (probe_f34's stopped-at-a-script rows): no insertion point,
     * so the write opens a new document; the stopped script never runs and
     * what was behind it is never parsed. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<p id=e>e</p><script src=blk.js></script><p id=l>l</p><script>parent.after=1</script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    written_is(written_run(WRITTEN_LOG "var was=!!d.getElementById('e')+','+!!d.getElementById('l');"
                           "d.write('<p id=bw>bw</p>');listen();"
                           "var now=[!!d.getElementById('e'),!!d.getElementById('bw'),d.readyState].join();"
                           "d.close();r=was+'|'+now+'|'+log.join()"),
               "true,false|false,true,loading|rs:interactive,dcl,rs:complete,wload,eload",
               "frames written: a write on a parse stopped at a script opens a new document");
    (void)script_land("blk.js","parent.slowRan=1;");
    frames_scripts_settle();
    written_is(written_run("r=[String(window.slowRan),String(window.after),!!d.getElementById('l'),log.join()].join('|')"),
               "undefined|undefined|false|rs:interactive,dcl,rs:complete,wload,eload",
               "frames written: the stopped script never runs, and what was behind it is never parsed");
    frames_load_drop();

    /* Every kind of script written at once (probe_f34's kinds row): a
     * deferred one and an inline module hold DOMContentLoaded and the load
     * past close(), and both fire once they have run, the async one's
     * place in the order its own. */
    (void)written_page("");
    written_is(written_run(WRITTEN_LOG "d.open();listen();w.order=[];"
                           "d.write('<script defer src=kd.js><\\/script><script async src=ka.js><\\/script>"
                           "<script type=module>window.order.push(\"module\")<\\/script>"
                           "<script>window.order.push(\"inline\")<\\/script>');d.close();r=log.join()"),
               "rs:interactive,rs:complete","frames written: every kind written, the end held");
    (void)script_land("kd.js","window.order.push('defer');");
    (void)script_land("ka.js","window.order.push('async');");
    fmod_settle();
    frames_scripts_settle();
    written_is(written_run("r=w.order.filter(function(k){return k!=='async'}).join()+'|'+w.order.length+'|'+log.join()"),
               "inline,defer,module|4|rs:interactive,rs:complete,dcl,wload,eload",
               "frames written: every kind ran, and DOMContentLoaded and the load fired after them");
    frames_load_drop();

    /* The iframe hearing its load from the frame's turn: an open() and
     * close() in its listener ends the written document there, and fires
     * the iframe no second load (HTML's muted iframe load). */
    (void)written_page("");
    written_is(written_run("window.loads=0;f.onload=function(){loads++;if(loads===1){var e=f.contentDocument;"
                           "e.open();e.write('<p id=q>quiet</p>');e.close();}};f.src='about:blank';r='set'"),
               "set","frames written: a load listener that writes the document is set");
    frames_scripts_settle();
    written_is(written_run("r=loads+'|'+d.getElementById('q').textContent"),"1|quiet",
               "frames written: open() and close() inside the iframe's load fire it no second load");
    frames_load_drop();

    /* The mute flag is the reopened document's (HTML's mute iframe load
     * flag), not the dispatch's: a listener that reopens the document with
     * something holding its load (a style, a sheet still coming, a written
     * iframe) is heard once, and the load the document owes later reaches
     * nobody, so the turn goes quiet instead of looping. From the frame's
     * turn (the iframe's src set) and from inside close() (libdom's own
     * end, told to the commit). */
    static const char *const held[]={"<style>p{color:#8a1c1c}</style><p>x</p>",
                                     "<link rel=stylesheet href=held.css><p>x</p>",
                                     "<iframe></iframe><p>x</p>"};
    for (int from=0;from<2;from++)
        for (size_t h=0;h<sizeof(held)/sizeof(held[0]);h++) {
            char code[1024], name[160];
            (void)written_page("");
            snprintf(code,sizeof(code),
                     "window.loads=0;f.onload=function(){if(++loads===1){var e=f.contentDocument;"
                     "e.open();e.write('%s');e.close();}};%s",held[h],
                     from==0 ? "f.src='about:blank';r='set'"
                             : "d.open();d.write('<p>first</p>');d.close();r='closed'");
            snprintf(name,sizeof(name),"frames written: the held reopen %zu %s is set",h,from==0 ? "turn" : "close");
            written_is(written_run(code),from==0 ? "set" : "closed",name);
            frames_scripts_settle();
            if (h==1) {
                (void)sheet_land("held.css","p{color:#8a1c1c}");
                frames_scripts_settle();
            }
            Page *m=frames_of(&g.page,"a");
            snprintf(name,sizeof(name),"frames written: a reopen while the iframe hears its load (%zu, %s) is heard once",
                     h,from==0 ? "from the turn" : "inside close()");
            written_is(written_run("r=String(loads)"),"1",name);
            snprintf(name,sizeof(name),"frames written: and its document's own load reaches nobody (%zu, %s)",h,
                     from==0 ? "turn" : "close");
            check(m!=NULL && m->frame_load_muted && !frames_load_owed(&g.page) && m->loaded,name);
            if (from==0 && h==0) {
                /* The flag is that document's: the next one committed is
                 * heard again. */
                fake_answer(NULL,"https://fixture.test/next.html",200,html_type,"<p>next</p>");
                (void)written_run("f.src='next.html';r='set'");
                (void)frames_load_settle(NULL);
                frames_scripts_settle();
                m=frames_of(&g.page,"a");
                written_is(written_run("r=String(loads)"),"2",
                           "frames written: the next document committed in the frame is heard again");
                check(m!=NULL && !m->frame_load_muted,"frames written: its commit cleared the mute flag");
            }
            frames_load_drop();
        }

    /* The load of the document a frame is born with, fired inside
     * appendChild (Chrome 159), then the written document's inside
     * close(): a listener set before the insertion hears both, one set
     * after it the written document's alone, and nothing is left owed for
     * the frames' turn. */
    for (int first=0;first<2;first++) {
        char code[1024], name[160];
        (void)written_page("");
        snprintf(code,sizeof(code),
                 "var g=document.createElement('iframe');g.id='b';window.bl=0;%s"
                 "document.body.appendChild(g);%s"
                 "var e=g.contentDocument;e.open();e.write('<p id=w>w</p>');e.close();r=String(bl);",
                 first ? "g.onload=function(){bl++};" : "",first ? "" : "g.onload=function(){bl++};");
        snprintf(name,sizeof(name),"frames written: the born frame's document written, listener %s, load inside close()",
                 first ? "first" : "after");
        written_is(written_run(code),first ? "2" : "1",name);
        frames_scripts_settle();
        Page *b=frames_of(&g.page,"b");
        snprintf(name,sizeof(name),"frames written: no load heard after the script (listener %s)",
                 first ? "first" : "after");
        written_is(written_run("r=String(bl)+'|'+document.getElementById('b').contentDocument.getElementById('w')"
                               ".textContent"),first ? "2|w" : "1|w",name);
        check(b!=NULL && b->frame_element_loads==0 && !frames_load_owed(&g.page),
              "frames written: nothing of the birth's load is left owed");
        frames_load_drop();
    }

    /* A written document never closed is laid out as it grows, between
     * the calls that write it: its parse may never end (open() and write()
     * with no close(), as other browsers show). */
    (void)written_page("");
    written_is(written_run("d.open();d.write('<p id=x>never closed</p>');r=d.readyState"),"loading",
               "frames written: a document written and not closed");
    frames_scripts_settle();
    frames_resources();
    relayout(true);
    (void)frames_lay_all();
    Page *open_a=frames_of(&g.page,"a");
    check(open_a!=NULL && open_a->load!=NULL && open_a->load->state==FRAME_LOAD_WRITTEN && open_a->tree!=NULL &&
              frames_box_in(open_a,"x")!=NULL,
          "frames written: what was written is laid out while the parse is open");
    written_is(written_run("d.write('<p id=y>and more</p>');r=String(!!d.getElementById('y'))"),"true",
               "frames written: a second write to it");
    frames_scripts_settle();
    frames_resources();
    relayout(true);
    (void)frames_lay_all();
    open_a=frames_of(&g.page,"a");
    check(open_a!=NULL && open_a->load!=NULL && frames_box_in(open_a,"y")!=NULL &&
              open_a->frame_laid_at==os64_html_version(open_a->way.doc),
          "frames written: and laid out again as it grows");
    frames_load_drop();

    /* A written parse libhtml refuses inside the call (past the depth
     * limit; an open element appended into another document) ends the load
     * there with nothing born and nothing departed inside the call: the
     * iframe it wrote is born at the frames' turn, which runs the events
     * the refusal owes. */
    for (int how=0;how<2;how++) {
        (void)written_page("");
        written_is(written_run(how==0 ? "d.open();d.write('<iframe></iframe>'+'<div>'.repeat(600));r=d.readyState"
                                      : "d.open();d.write('<iframe></iframe><div id=x>');"
                                        "document.body.appendChild(d.getElementById('x'));d.write('y');"
                                        "r=d.readyState"),
                   "loading",how==0 ? "frames written: a written parse past the depth limit"
                                    : "frames written: a written parse whose open element left its document");
        Page *ra=frames_of(&g.page,"a");
        check(ra!=NULL && ra->load==NULL && frames_children(ra)==0,
              "frames written: the refusal ends the load inside the call, and births nothing there");
        check(frames_record_count("what was written is bigger or deeper")>=1,
              "frames written: the record says the written parse was refused");
        frames_scripts_settle();
        ra=frames_of(&g.page,"a");
        written_is(written_run("r=d.readyState+'|'+d.querySelectorAll('iframe').length"),"complete|1",
                   "frames written: the frame's turn births its iframe and fires what the refusal owes");
        check(ra!=NULL && frames_children(ra)==1 && ra->loaded,"frames written: the refused document's iframe is born");
        frames_load_drop();
    }

    /* The ignore-destructive-writes counter is lowered before a script's
     * own load fires (HTML: after it has run): a write from the load
     * listener of an async script from a file opens the document. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<p id=x>framed</p><script async src=a.js "
                "onload=\"document.write('<p id=fresh>new</p>');document.close()\"></script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    check(script_land("a.js","parent.aran=true;"),"frames written: the frame's async script lands");
    frames_scripts_settle();
    written_is(written_run("r=[window.aran,!!d.getElementById('fresh'),!!d.getElementById('x')].join('|')"),
               "true|true|false","frames written: a write from a script's own load listener opens the document");
    frames_load_drop();

    /* A reopened document's cookies and encryption are its own: an
     * about:blank frame inside it inherits the encryption it inherited
     * (page_encrypted), and a document reopened by another's script asks
     * for cookies as its new address, not as the creator it inherited
     * from. */
    (void)written_page("");
    g.page.encrypted=true;
    (void)written_run("d.open();d.write('<iframe id=n></iframe>');d.close();r='wrote'");
    frames_scripts_settle();
    fake_cookie_encrypted=-1;
    written_is(written_run("r=typeof d.getElementById('n').contentDocument.cookie"),"string",
               "frames written: a blank frame inside the reopened document reads its cookies");
    check(fake_cookie_encrypted==1,"frames written: and is encrypted as the reopened document it inherits from");
    fake_cookie_encrypted=-1;
    written_is(written_run("r=typeof d.cookie"),"string","frames written: the reopened document reads its cookies");
    check(fake_cookie_encrypted==1,"frames written: as encrypted as it was before the reopen");
    g.page.encrypted=false;
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/dir/f.html",200,html_type,"<iframe id=b></iframe>");
    frames_load_page("<p id=out>-</p><iframe id=a src=dir/f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    fake_cookie_url[0]='\0';
    (void)written_run("var e=d.getElementById('b').contentDocument;var was=e.cookie;r='read'");
    written_is(fake_cookie_url,"https://fixture.test/dir/f.html",
               "frames written: a blank frame asks for cookies as the document it inherits from");
    fake_cookie_url[0]='\0';
    written_is(written_run("var e=d.getElementById('b').contentDocument;e.open();e.write('<p>w</p>');e.close();"
                           "var now=e.cookie;r=e.URL"),
               "https://fixture.test/page","frames written: the root's script reopens it at the root's address");
    written_is(fake_cookie_url,"https://fixture.test/page",
               "frames written: and it asks for cookies as its new address");
    frames_load_drop();

    /* A page dropped while a written parse waits at a blocking script
     * whose source never came: the WRITTEN load ends with its frame, and
     * what it held goes with the page. */
    before=live;
    (void)written_page("");
    written_is(written_run("d.open();d.write('<script src=never.js><\\/script><p>behind</p>');r=d.readyState"),
               "loading","frames written: a written parse waits at a script that never comes");
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && a->load!=NULL && a->load->state==FRAME_LOAD_WRITTEN && a->load->stopped,
          "frames written: its WRITTEN load is stopped for the frame's turn");
    frames_load_drop();
    check(live==before,"frames written: the page's drop with a written parse stopped frees what it held");

    /* The root's scripts retired by a runaway while a frame's written parse
     * waits at a blocking script (Q7): safe, the written load stays stopped
     * (DEBTS.md: no slot walk finds it), the script landing after runs
     * nothing, and the page's drop frees what the load held. */
    before=live;
    (void)written_page("");
    written_is(written_run("d.open();d.write('<script src=held.js><\\/script><p id=behind>b</p>');r=d.readyState"),
               "loading","frames written: a written parse waits at a script before the retire");
    yonder_scripts_set_execution_ms(g.page.scripts,50);
    clock_step=1000;
    (void)frames_js("for(;;){}");
    clock_step=0;
    check(!yonder_scripts_alive(g.page.scripts),"frames written: a runaway retires the root and its frames");
    (void)script_land("held.js","parent.heldran=true;");
    frames_scripts_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->load!=NULL && a->load->state==FRAME_LOAD_WRITTEN && a->load->stopped &&
              probe_id_in(a->way.doc,"behind")==NULL,
          "frames written: after the retire the written load stays stopped, nothing behind its script parsed");
    frames_load_drop();
    check(live==before,"frames written: the page's drop after the retire frees what the written load held");

    /* A frame born about:blank inherits its creator's base; once opened,
     * its document's fallback base is its new address, for the binding
     * (baseURI, a reflected href) and for the scripts it fetches. */
    (void)written_page("<base href=https://base.test/dir/>");
    written_is(written_run("var b=d.baseURI;d.open();"
                           "d.write('<a id=l href=x.html>x</a><script src=k.js><\\/script>');d.close();"
                           "r=b+'|'+d.baseURI+'|'+d.getElementById('l').href;"),
               "https://base.test/dir/|https://fixture.test/page|https://fixture.test/x.html",
               "frames written: the opened document's base is its new address, not its creator's");
    frames_scripts_settle();
    (void)script_land("https://fixture.test/k.js","parent.kran='yes';");
    frames_scripts_settle();
    written_is(written_run("r=String(window.kran)"),"yes",
               "frames written: its scripts are fetched against its new address");
    frames_load_drop();

    /* The frame removed while its written parse waits at a blocking script
     * (Q7): its scripts leave with its window, the script landing after
     * runs nothing, and the page goes on. */
    (void)written_page("");
    written_is(written_run("d.open();d.write('<script src=gone.js><\\/script><p>behind</p>');f.remove();"
                           "r=document.querySelectorAll('iframe').length"),
               "0","frames written: the frame removed while its written parse waits");
    frames_scripts_settle();
    (void)script_land("gone.js","parent.goneran=true;");
    frames_scripts_settle();
    written_is(written_run("r=String(window.goneran)"),"undefined",
               "frames written: the script landing after its frame left runs nothing");
    check(frames_children(&g.page)==0,"frames written: the removed frame's Page is gone");
    frames_load_drop();

    /* ONE END, ONE IFRAME LOAD (chrome_f34_wload.txt): the written
     * document's window load listener reopens it, (a) open() alone, (b)
     * open(), write() and close(). The end inside close() (in-call) and the
     * end a written style holds past close() for the frame's turn (held).
     * (a): the iframe still hears the end's load, the child "loading";
     * (b): the reopened document's end inside the window's load fires its
     * readiness and DOMContentLoaded but no load, and the iframe hears the
     * first end's load once, after close() has returned. (c): as (b), the
     * reopened document holding a style, whose load the frame's turn would
     * otherwise fire later: it is owed as a load nobody hears, so neither
     * the reopened window's load nor a second iframe load is heard. */
    static const struct {
        const char *name, *body, *owc, *inner, *closed, *settled;
    } wloads[] = {
        {"in-call (a)","<p>x</p>","","<p>new</p>",
         "wload:complete,opened:loading,eload:loading,after close:loading",
         "wload:complete,opened:loading,eload:loading,after close:loading|1|loading"},
        {"in-call (b)","<p>x</p>","1","<p>new</p>",
         "wload:complete,opened:loading,n-rs:interactive,n-dcl,n-rs:complete,closed:complete,eload:complete,"
         "after close:complete",
         "wload:complete,opened:loading,n-rs:interactive,n-dcl,n-rs:complete,closed:complete,eload:complete,"
         "after close:complete|1|complete"},
        {"in-call (c)","<p>x</p>","1","<style>p{color:red}</style><p>new</p>",
         "wload:complete,opened:loading,n-rs:interactive,n-dcl,n-rs:complete,closed:complete,eload:complete,"
         "after close:complete",
         "wload:complete,opened:loading,n-rs:interactive,n-dcl,n-rs:complete,closed:complete,eload:complete,"
         "after close:complete|1|complete"},
        {"held (a)","<style>p{color:red}</style><p>x</p>","","<p>new</p>",
         "after close:complete",
         "after close:complete,wload:complete,opened:loading,eload:loading|1|loading"},
        {"held (b)","<style>p{color:red}</style><p>x</p>","1","<p>new</p>",
         "after close:complete",
         "after close:complete,wload:complete,opened:loading,n-rs:interactive,n-dcl,n-rs:complete,"
         "closed:complete,eload:complete|1|complete"},
        {"held (c)","<style>p{color:red}</style><p>x</p>","1","<style>p{color:red}</style><p>new</p>",
         "after close:complete",
         "after close:complete,wload:complete,opened:loading,n-rs:interactive,n-dcl,n-rs:complete,"
         "closed:complete,eload:complete|1|complete"},
    };
    for (size_t i=0;i<sizeof wloads/sizeof wloads[0];i++) {
        char code[4096], name[160];
        snprintf(code,sizeof(code),
                 "window.log=[];d.open();"
                 "f.addEventListener('load',function(){log.push('eload:'+f.contentDocument.readyState)});"
                 "w.addEventListener('load',function(){log.push('wload:'+d.readyState);d.open();"
                 "log.push('opened:'+d.readyState);if('%s'){"
                 "d.addEventListener('readystatechange',function(){log.push('n-rs:'+d.readyState)});"
                 "d.addEventListener('DOMContentLoaded',function(){log.push('n-dcl')});"
                 "w.addEventListener('load',function(){log.push('n-wload')});"
                 "d.write('%s');d.close();log.push('closed:'+d.readyState);}});"
                 "d.write('%s');d.close();log.push('after close:'+d.readyState);r=log.join();",
                 wloads[i].owc,wloads[i].inner,wloads[i].body);
        (void)written_page("");
        snprintf(name,sizeof(name),"frames written: a window load listener reopens, %s, by close()'s return",
                 wloads[i].name);
        written_is(written_run(code),wloads[i].closed,name);
        frames_scripts_settle();
        snprintf(name,sizeof(name),"frames written: a window load listener reopens, %s, one iframe load",
                 wloads[i].name);
        written_is(written_run("r=log.join()+'|'+log.filter(function(x){return x.indexOf('eload')==0}).length+"
                               "'|'+d.readyState"),
                   wloads[i].settled,name);
        frames_load_drop();
    }
    /* (d): as (b), the reopened document holding a `defer` script, which
     * holds its DOMContentLoaded and its load past close() (Chrome 159,
     * the frames-f3 kit's chrome_f39.txt held_deferring, readiness
     * "complete" by close()'s return all the same): when the script has
     * run, its DOMContentLoaded fires, and its load is owed as one nobody
     * hears, as in (c), so neither the reopened window's load nor a second
     * iframe load is heard. */
    (void)written_page("");
    written_is(written_run("window.log=[];d.open();"
                           "f.addEventListener('load',function(){log.push('eload:'+f.contentDocument.readyState)});"
                           "w.addEventListener('load',function(){log.push('wload:'+d.readyState);d.open();"
                           "log.push('opened:'+d.readyState);"
                           "d.addEventListener('readystatechange',function(){log.push('n-rs:'+d.readyState)});"
                           "d.addEventListener('DOMContentLoaded',function(){log.push('n-dcl')});"
                           "w.addEventListener('load',function(){log.push('n-wload')});"
                           "d.write('<script defer src=wd.js><\\/script><p>new</p>');d.close();"
                           "log.push('closed:'+d.readyState);});"
                           "d.write('<p>x</p>');d.close();log.push('after close:'+d.readyState);r=log.join();"),
               "wload:complete,opened:loading,n-rs:interactive,n-rs:complete,closed:complete,eload:complete,"
               "after close:complete",
               "frames written: a window load listener reopens, in-call (d), a defer holding it, by close()'s return");
    (void)script_land("wd.js","parent.log.push('deferred');");
    frames_scripts_settle();
    written_is(written_run("r=log.join()+'|'+log.filter(function(x){return x.indexOf('eload')==0}).length+"
                           "'|'+d.readyState"),
               "wload:complete,opened:loading,n-rs:interactive,n-rs:complete,closed:complete,eload:complete,"
               "after close:complete,deferred,n-dcl|1|complete",
               "frames written: a window load listener reopens, in-call (d), its load heard by nobody");
    frames_load_drop();
}
