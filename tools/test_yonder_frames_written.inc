/* A FRAME'S DOCUMENT REOPENED (IFRAME.md § A frame's document reopened):
 * document.open(), write() and close() on a frame's document after its
 * parse, through yonder's own window: the WRITTEN load, its parse, the
 * scripts it runs inside the call that wrote them and those the frame's
 * turn runs, the end and its events inside close() in Chrome's order, what
 * the end leaves owed, the writes a script from a file may not make, and
 * the root's refusal. Each expected answer is Chrome 159's
 * (chrome_f34.txt, the kit's capture) unless its case says it comes from
 * HTML's text. Frames on alone: with them off a frame has no window. */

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
     * its item lives to its end) and an inline script a verb inserted. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p id=x>framed</p><script async src=own.js></script>");
    frames_load_page("<p id=out>-</p><iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    check(script_land("own.js","document.open();document.write('<p id=n>new</p>');document.close();"
                               "parent.ownsaid='survived '+document.getElementById('n').textContent;"),
          "frames written: the frame's own script lands");
    frames_scripts_settle();
    written_is(written_run("r=String(window.ownsaid)+'|'+!!d.getElementById('x')"),"survived new|false",
               "frames written: an async script of the frame opens its document and runs to its end");
    written_is(written_run("var s=d.createElement('script');"
                           "s.textContent='document.open();document.write(\"<p id=m>made</p>\");document.close();"
                           "parent.made=document.getElementById(\"m\").textContent';"
                           "d.body.appendChild(s);r=String(window.made)+'|'+d.readyState;"),
               "made|complete","frames written: an inserted inline script opens its document inside the insert");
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
}
