/* A NAVIGATION ANSWERED 204 OR 205 MAKES NO DOCUMENT (IFRAME.md § No
 * content; yonder.c stream_no_content and frame_no_content; libway's
 * way_open, which refuses the head): what Chrome 159 does, row by row of
 * the frames-f3 kit's chrome_f39.txt. The top-level trips are run for real
 * against the fake libfetch (fd_trip_land), so the head yonder never sees
 * is the one libway refused; a frame's trips are run for real too
 * (frames_scripts_settle). A script's own requests answered 204 are as they
 * were: a fetch and an XMLHttpRequest read the status and an empty body. */

/* The page each top case leaves: a counter its interval moves, and a
 * global its document holds, so the document that stays can be told from a
 * new one. */
#define NC_PAGE "<p id=out>-</p><form id=f method=post action=/nc><input name=a value=1></form>" \
    "<script>window.ticks=0;window.mine='kept';setInterval(function(){ticks++},10)</script>"

/* The page, ready, with a record directory so the trip's record is written. */
static void nc_page(void) {
    fake_reset();
    memset(&s_diag,0,sizeof(s_diag)); s_diag.next=1;
    snprintf(saved_diagnostics,sizeof(saved_diagnostics),"/tmp/diag");
    (void)diag_dir_open();
    fake_fetch_reset();
    loop_page(NC_PAGE);
    (void)loop_settle(); (void)view_turns();
}
/* The page on screen is still the one NC_PAGE made, and still running: its
 * global, and its interval moved since now. */
static bool nc_alive(void) {
    if(!frames_js("window.t0=ticks")) return false;
    now_ms+=60;
    (void)loop_settle(); (void)view_turns();
    bool ok=frames_js("document.getElementById('out').textContent=mine+(ticks>t0?' ticking':' still')") &&
            view_turns() && probe_text_is("out","kept ticking");
    if(!ok) fprintf(stderr,"no content: the page reads %s\n",probe_text_of("out"));
    return ok;
}
/* The page's script runs `code`, its trip is answered `status` (with
 * `headers`) at `url`, and the trip runs for real: true when it ended with
 * no page coming. `record` gets the trip's record file name. */
static bool nc_answered(const char *code, const char *method, const char *url, int status, const char *headers,
                        char *record, size_t cap) {
    fake_answer(method,url,status,headers,"");
    if(!frames_js(code) || fnav_until_trip()==NULL) return false;
    if(record!=NULL) {
        record[0]='\0';
        if(g.stream.diag!=NULL) yonder_diag_file_name(g.stream.diag,record,cap);
    }
    return fd_trip_land() && loop_settle() && !g.stream.active && !g.coming.active;
}

static void no_content_top_cases(const char *mode) {
    char what[240], record[64], status[sizeof(g.status_text)];

    /* A link answered 204: the page stays, its address, its place in the
     * session, its scripts and its status line; the record says what came
     * and fails nothing (chrome_f39.txt n_link204). */
    nc_page();
    os64_strcopy(status,sizeof(status),g.status_text);
    snprintf(what,sizeof(what),"no content (%s): a link answered 204 leaves the page where it is",mode);
    check(nc_answered("location.href='/nc'","GET","http://fixture.test/nc",204,"",record,sizeof(record)) &&
          session_is("","/final","") && g.page.tree!=NULL,what);
    snprintf(what,sizeof(what),"no content (%s): the status line is the page's own again",mode);
    check(os64_streq(g.status_text,status),what);
    if(!os64_streq(g.status_text,status)) fprintf(stderr,"no content: status [%s], was [%s]\n",g.status_text,status);
    snprintf(what,sizeof(what),"no content (%s): the page's document and its timers run on",mode);
    check(nc_alive(),what);
    const char *file=record[0]!='\0' ? diag_file("/tmp/diag",record) : NULL;
    snprintf(what,sizeof(what),"no content (%s): the trip's record says no content: 204 and fails nothing",mode);
    check(has(file,"no content: 204") && !has(file,"FAILED"),what);
    loop_drop();

    /* A 205 is the same (n_link205), and a form answered 205 keeps what was
     * typed in it: nothing is reset (n_form205_reset). */
    nc_page();
    snprintf(what,sizeof(what),"no content (%s): a 205 leaves the page too",mode);
    check(nc_answered("location.href='/nc'","GET","http://fixture.test/nc",205,"Content-Length: 0\r\n",NULL,0) &&
          session_is("","/final","") && nc_alive(),what);
    loop_drop();
    nc_page();
    snprintf(what,sizeof(what),"no content (%s): a form answered 205 keeps its field as typed",mode);
    check(nc_answered("var f=document.getElementById('f');f.a.value='typed';f.submit()","POST","http://fixture.test/nc",
                      205,"",NULL,0) &&
          session_is("","/final","") && frames_js("document.getElementById('out').textContent="
                                                  "document.getElementById('f').a.value") &&
          view_turns() && probe_text_is("out","typed"),what);
    loop_drop();

    /* A 204's Set-Cookie is kept (n_cookie204), and a 204 carrying the
     * opener policy leaves the window's name, since no head is committed
     * (n_coop204). */
    nc_page();
    g.way.jar=way_jar_new();
    check(frames_js("name='kept'"),"no content: the page names its window");
    snprintf(what,sizeof(what),"no content (%s): a 204's cookie is kept, and its opener policy clears no name",mode);
    char sent[256]="";
    os64_url_t to; os64_url_parse("http://fixture.test/",&to);
    bool landed=nc_answered("location.href='/nc'","GET","http://fixture.test/nc",204,
                            "Set-Cookie: f39=kept\r\nCross-Origin-Opener-Policy: same-origin\r\n",NULL,0);
    (void)way_jar_cookies(g.way.jar,&to,false,js_test_clock.epoch,sent,sizeof(sent),NULL);
    check(landed && os64_streq(sent,"f39=kept") &&
          frames_js("document.getElementById('out').textContent=name") && view_turns() && probe_text_is("out","kept"),
          what);
    if(!os64_streq(sent,"f39=kept")) fprintf(stderr,"no content: the jar sends [%s]\n",sent);
    loop_drop();
    way_jar_free(g.way.jar);
    g.way.jar=NULL;

    /* A redirect to a 204 (n_redirect204). */
    nc_page();
    fake_answer("GET","http://fixture.test/r",302,"Location: http://fixture.test/nc\r\n","");
    snprintf(what,sizeof(what),"no content (%s): a redirect to a 204 leaves the page",mode);
    check(nc_answered("location.href='/r'","GET","http://fixture.test/nc",204,"",NULL,0) &&
          session_is("","/final","") && nc_alive(),what);
    loop_drop();

    /* location.replace answered 204 replaces nothing (n_replace204). */
    nc_page();
    snprintf(what,sizeof(what),"no content (%s): location.replace answered 204 replaces no entry",mode);
    check(nc_answered("location.replace('/nc')","GET","http://fixture.test/nc",204,"",NULL,0) &&
          session_is("","/final","") && nc_alive(),what);
    loop_drop();

    /* A form sent by POST and by GET (n_form_post204, n_form_get204). */
    nc_page();
    snprintf(what,sizeof(what),"no content (%s): a form sent by POST and answered 204 leaves the page",mode);
    check(nc_answered("document.getElementById('f').submit()","POST","http://fixture.test/nc",204,"",NULL,0) &&
          session_is("","/final","") && nc_alive(),what);
    loop_drop();
    nc_page();
    snprintf(what,sizeof(what),"no content (%s): a form sent by GET and answered 204 leaves the page",mode);
    check(nc_answered("var f=document.getElementById('f');f.method='get';f.submit()","GET","http://fixture.test/nc?a=1",
                      204,"",NULL,0) &&
          session_is("","/final","") && nc_alive(),what);
    loop_drop();

    /* A reload answered 204 keeps the document it reloaded (n_reload204). */
    nc_page();
    fake_answer("GET","http://fixture.test/final",204,"","");
    click_reload(NULL,NULL);
    snprintf(what,sizeof(what),"no content (%s): a reload answered 204 keeps the document",mode);
    check(fnav_trip()!=NULL && fd_trip_land() && loop_settle() && !g.stream.active && session_is("","/final","") &&
          nc_alive(),what);
    loop_drop();

    /* Back to an entry answered 204: the traversal goes nowhere and ends,
     * the session as it was (n_back204). */
    nc_page();
    fake_answer("GET","http://fixture.test/two",200,"Content-Type: text/html\r\n",NC_PAGE);
    check(frames_js("location.href='/two'") && fnav_until_trip()!=NULL && fd_trip_land() && loop_settle() &&
          view_turns() && session_is("/final","/two",""),"no content: the second page");
    fake_answer("GET","http://fixture.test/final",204,"","");
    click_back(NULL,NULL);
    snprintf(what,sizeof(what),"no content (%s): Back answered 204 stays, the traversal ended and the session kept",mode);
    check(fnav_trip()!=NULL && fd_trip_land() && loop_settle() && !g.stream.active && !g.traversing &&
          session_is("/final","/two","") && nc_alive(),what);
    loop_drop();

    /* A window whose first navigation is answered 204 stays open and shows
     * nothing: it has no page, and its status line is at rest. A window a
     * script opens onto a 204 is one such (n_open204: its opener finds it
     * open, on about:blank with an empty body). */
    stream_window(); g.scripts_on=true; g.script_ms=5000; now_ms=100; g.modern=true;
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/nc",204,"","");
    status_rest("");
    os64_strcopy(status,sizeof(status),g.status_text);
    start_trip("http://fixture.test/nc",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
    snprintf(what,sizeof(what),"no content (%s): a new window's first navigation answered 204 leaves it empty and open, "
             "its status line at rest",mode);
    check(fd_trip_land() && loop_settle() && !g.stream.active && g.page.tree==NULL && os64_streq(g.status_text,status),
          what);
    if(!os64_streq(g.status_text,status))
        fprintf(stderr,"no content: the empty window's status [%s], at rest [%s]\n",g.status_text,status);
    loop_drop();
    fake_fetch_reset();
    saved_diagnostics[0]='\0';
}

/* A FRAME'S NAVIGATION ANSWERED 204: the frame keeps its document, aborted
 * at the start and alive, and its iframe hears no load for it
 * (n_frame_alive204, n_frame_kidnav204,
 * n_frame_srcset204, n_frame_src204, n_markup_frame204). A link aimed at a
 * frame and a form submitted in one are IFRAME_TRACKER.csv's F.10.3. */
static const char *nc_kid_html =
    "<p id=x>kid</p>"
    "<script>window.kt=0;setInterval(function(){kt++},10)</script>";
/* The parent at https://fixture.test/page with frame `a` showing kid.html,
 * its loads counted by the iframe's onload; the frame's Page. */
static Page *nc_frame_page(void) {
    fake_answer(NULL,"https://fixture.test/kid.html",200,"Content-Type: text/html\r\n",nc_kid_html);
    frames_load_page("<p id=out>-</p><iframe id=a src=kid.html onload='loads++'></iframe><script>var loads=0</script>",
                     "https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_settle(NULL);
    frames_scripts_settle();
    return frames_of(&g.page,"a");
}
static bool nc_out(const char *expr, const char *want) {
    char code[512];
    snprintf(code,sizeof(code),"document.getElementById('out').textContent=String(%s)",expr);
    bool ok=frames_js(code) && probe_text_is("out",want);
    if(!ok) fprintf(stderr,"no content: %s reads %s, wanted %s\n",expr,probe_text_of("out"),want);
    return ok;
}

static void no_content_frame_cases(void) {
    static const struct { const char *how, *code; } navs[]={
        {"location.href","document.getElementById('a').contentWindow.location.href='nc.php'"},
        {"its src set","document.getElementById('a').src='nc.php'"},
    };
    char what[240];
    for (size_t i=0;i<sizeof(navs)/sizeof(navs[0]);i++) {
        Page *a=nc_frame_page();
        check(a!=NULL && nc_out("loads","1"),"no content: the frame's first document loaded once");
        fake_answer(NULL,"https://fixture.test/nc.php",204,"","");
        (void)frames_js("window.k0=document.getElementById('a').contentWindow.kt");
        (void)frames_js(navs[i].code);
        frames_scripts_settle();
        now_ms+=60;
        frames_scripts_settle();
        a=frames_of(&g.page,"a");
        snprintf(what,sizeof(what),"no content (frames on): a frame sent by %s to a 204 keeps its document, "
                 "hears no load, and its timers run on",navs[i].how);
        /* The frame's trip asked for the 204, and the window made none. */
        check(a!=NULL && fnav_trip()==NULL && nfake_requests>=2 &&
              os64_streq(fake_requests[nfake_requests-1].url,"https://fixture.test/nc.php") &&
              os64_streq(frames_text_in(a,"x"),"kid") &&
              nc_out("[loads,document.getElementById('a').contentWindow.location.pathname,"
                     "document.getElementById('a').contentWindow.kt>k0].join()","1,/kid.html,true"),what);
        if (i==0) {
            /* The kept document, aborted, still asks for scripts: a src
             * script and an inline one it is given after the 204 both run. */
            check(frames_js("var d=document.getElementById('a').contentDocument,s=d.createElement('script');"
                            "s.src='late.js';d.body.appendChild(s);var t=d.createElement('script');"
                            "t.textContent=\"document.getElementById('x').title='inline'\";d.body.appendChild(t)"),
                  "no content: the kept document is given a src script and an inline one");
            frames_scripts_settle();
            check(script_land("https://fixture.test/late.js","document.getElementById('x').textContent='late'"),
                  "no content (frames on): the kept document's src script is fetched");
            frames_scripts_settle();
            a=frames_of(&g.page,"a");
            const os64_html_node_t *x=a!=NULL ? probe_id_in(a->way.doc,"x") : NULL;
            const os64_html_attr_t *title=x!=NULL ? os64_html_attr(x,"title") : NULL;
            check(a!=NULL && os64_streq(frames_text_in(a,"x"),"late") && title!=NULL && os64_streq(title->value,"inline"),
                  "no content (frames on): and both run in it");
        }
        frames_load_drop();
    }

    /* A frame whose src is set to a 204 while its page parses keeps the
     * about:blank it was born with, its one load that document's; the
     * page's load is not held for it (n_markup_frame204). A frame a script
     * inserts after the load with a 204 src keeps its about:blank, empty,
     * and hears no load at all (n_frame_src204). */
    fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
    load_open(FLOAD_LOG "<iframe id=b onload=\"note('b')\"></iframe>"
              "<script>document.getElementById('b').src='nc.php';addEventListener('load',function(){"
              "var c=document.createElement('iframe');c.id='c';c.src='nc.php';c.onload=function(){note('c')};"
              "document.body.appendChild(c)})</script>");
    fload_settle();
    now_ms+=60;
    fload_settle();
    check(os64_streq(load_log(),"b,page"),
          "no content (frames on): a frame sent to a 204 as its page parses has its blank document's load alone, "
          "and the page's load comes");
    if(!os64_streq(load_log(),"b,page")) fprintf(stderr,"no content: the born frames' log %s\n",load_log());
    check(nc_out("['b','c'].map(function(i){var d=document.getElementById(i).contentDocument;"
                 "return d.URL+'|'+d.body.innerHTML}).join()","about:blank|,about:blank|"),
          "no content (frames on): both frames keep an empty about:blank");
    /* Neither frame is loading: the record counts both as kept. */
    check(load_record_says("0 loaded, 0 refused or failed, 0 loading, 2 stopped by a navigation"),
          "no content (frames on): the record counts the frames sent to a 204 as kept, not loading");
    load_drop();
}

/* A FRAME STILL LOADING WHEN ITS NAVIGATION STARTS is aborted at the start
 * (frame_abort), as Chrome 159 aborts it (the frames-f3 kit's
 * chrome_f39.txt kept_loading, chrome_f315.txt), and keeps that state when
 * the answer is a 204: its DOMContentLoaded and load never fire, its
 * iframe hears no load, a script its parse waited for never runs and the
 * rest of the parse never comes, its readyState reads "complete" with one
 * readystatechange saying so, while its timers run on and a script it is
 * given later runs, and the parent's load waits for the kept document's
 * sheets in flight (FRAME_OWES_RELEASE). Where yonder and Chrome part
 * (DIVERGENCES.md, a frame's abort): yonder's readiness reaches
 * "interactive" only at a DOMContentLoaded its defers have let go, where
 * Chrome's is "interactive" before them. `land` is what
 * the kid was waiting for, landed after the 204; `want` is the kid's log,
 * whether `#after` was parsed, its readyState, and the parent's log
 * (FLOAD_LOG: `page` its load, `a` the iframe's) as the 204 settled and at
 * the end. */
#define NC_KID_LOG "<script>window.kt=0;setInterval(function(){kt++},10);window.L=[];" \
    "document.addEventListener('readystatechange',function(){L.push('rs:'+document.readyState)});" \
    "addEventListener('load',function(){L.push('load')});"
static void no_content_loading_cases(void) {
    static const struct { const char *what, *kid, *land, *want; } shapes[]={
        /* Chrome: rs:interactive|dcl|rs:complete,false,complete,,page */
        {"its load owed (a sheet out), it sends itself at DOMContentLoaded",
         NC_KID_LOG "addEventListener('DOMContentLoaded',function(){L.push('dcl');location.href='nc.php'})</script>"
         "<p id=x>kid</p><link rel=stylesheet href=held.css>","held.css",
         "rs:interactive|dcl|rs:complete,false,complete,,page"},
        /* Chrome: rs:interactive|dcl|rs:complete,false,complete,,page */
        {"its load owed (a sheet out), its parent sets its src at its DOMContentLoaded",
         NC_KID_LOG "addEventListener('DOMContentLoaded',function(){L.push('dcl');"
         "parent.document.getElementById('a').src='nc.php'})</script>"
         "<p id=x>kid</p><link rel=stylesheet href=held.css>","held.css",
         "rs:interactive|dcl|rs:complete,false,complete,,page"},
        /* Chrome: rs:interactive|rs:complete,false,complete,page,page */
        {"its DOMContentLoaded owed (a defer out), a timer its parse set sends it",
         NC_KID_LOG "addEventListener('DOMContentLoaded',function(){L.push('dcl')});"
         "setTimeout(function(){location.href='nc.php'},0)</script><script defer src=held.js></script>"
         "<p id=x>kid</p>","held.js","rs:complete,false,complete,page,page"},
        /* Chrome: rs:complete,false,complete,page,page */
        {"its parse running (a script out), it sends itself from an inline script",
         NC_KID_LOG "addEventListener('DOMContentLoaded',function(){L.push('dcl')});location.href='nc.php'</script>"
         "<p id=x>kid</p><script src=held.js></script><p id=after>after</p>","held.js",
         "rs:complete,false,complete,page,page"},
    };
    char what[300];
    for (size_t i=0;i<sizeof(shapes)/sizeof(shapes[0]);i++) {
        fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
        fake_answer(NULL,"http://fixture.test/kid.html",200,"Content-Type: text/html\r\n",shapes[i].kid);
        load_open(FLOAD_LOG "<iframe id=a src=kid.html onload=\"note('a')\"></iframe>");
        fload_settle();
        now_ms+=60;
        fload_settle();
        (void)frames_js("window.log0=log.join('|')");
        if (strstr(shapes[i].land,".css")!=NULL) (void)sheet_land(shapes[i].land,"p{color:#8a1c1c}");
        else (void)script_land(shapes[i].land,"L.push('ran')");
        fload_settle();
        now_ms+=60;
        fload_settle();
        Page *a=frames_of(load_root(),"a");
        snprintf(what,sizeof(what),"no content (frames on): a frame still loading, %s: what was owed never comes",
                 shapes[i].what);
        check(a!=NULL && fnav_trip()==NULL &&
              nc_out("(function(){var w=document.getElementById('a').contentWindow;return [w.L.join('|'),"
                     "!!w.document.getElementById('after'),w.document.readyState,log0,log.join('|')].join()})()",
                     shapes[i].want),
              what);
        (void)frames_js("window.k0=document.getElementById('a').contentWindow.kt;"
                        "var d=document.getElementById('a').contentDocument,t=d.createElement('script');"
                        "t.textContent=\"L.push('given')\";d.body.appendChild(t)");
        fload_settle();
        now_ms+=60;
        fload_settle();
        snprintf(what,sizeof(what),"no content (frames on): a frame still loading, %s: it runs on",shapes[i].what);
        check(nc_out("(function(){var w=document.getElementById('a').contentWindow;"
                     "return [w.kt>k0,w.L[w.L.length-1]].join()})()","true,given"),what);
        load_drop();
    }
}

/* THE KEPT DOCUMENT'S RELEASE (FRAME_OWES_RELEASE; IFRAME.md § No
 * content): a frame its parent's count holds, answered 204, leaves that
 * count once nothing holds the document it keeps, and exactly once,
 * whichever leave comes first. The kid sends itself to the 204 at its
 * DOMContentLoaded with its sheet still out, so the parent's load waits
 * (Chrome 159: kept_loading a, the sheet holding the parent's load). Each
 * shape checks the parent's log (FLOAD_LOG: `page` its load, `a` the
 * iframe's) and that the count never went below zero. */
#define NC_HOLD_KID NC_KID_LOG "addEventListener('DOMContentLoaded',function(){location.href='nc.php'})</script>" \
    "<p id=x>kid</p><link rel=stylesheet href=held.css>"
static Page *nc_hold_open(const char *kid) {
    fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
    fake_answer(NULL,"http://fixture.test/kid.html",200,"Content-Type: text/html\r\n",kid);
    load_open(FLOAD_LOG "<iframe id=a src=kid.html onload=\"note('a')\"></iframe>");
    fload_settle();
    now_ms+=60;
    fload_settle();
    return frames_of(load_root(),"a");
}
static bool nc_held(const Page *a) {
    return a!=NULL && a->frame_kept && a->frame_counted && (a->frame_events_owed&FRAME_OWES_RELEASE) &&
           os64_streq(load_log(),"-");
}
static void no_content_release_cases(void) {
    uint32_t broken=s_frames_count_broken;

    /* Held by its sheet, let go when the sheet lands: the parent's load
     * comes then, once, and the frames line counts the kept document as
     * stopped, not loading. */
    Page *a=nc_hold_open(NC_HOLD_KID);
    check(nc_held(a) && load_record_says("0 loaded, 0 refused or failed, 0 loading, 1 stopped by a navigation"),
          "no content release: the kept document's sheet holds the parent's load, and the record counts it kept");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"page") && a!=NULL && !a->frame_counted && a->frame_events_owed==0 &&
          s_frames_count_broken==broken,
          "no content release: the sheet landed, the frame leaves the count once and the parent's load comes");
    load_drop();

    /* Held by a frame of its own that never loads: the parent's bounded
     * wait lets it go, the release goes with that leave, and the count is
     * not left again. */
    fake_answer(NULL,"http://fixture.test/g.html",200,"Content-Type: text/html\r\n","<script src=never.js></script>");
    a=nc_hold_open(NC_HOLD_KID "<iframe id=g src=g.html></iframe>");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    fload_settle();
    a=frames_of(load_root(),"a");
    check(nc_held(a) && a->frames_loading==1,
          "no content release: a frame of the kept document's own, still loading, holds the release");
    now_ms+=FRAMES_WAIT_MS+100;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"page") && a!=NULL && !a->frame_counted && a->frame_held &&
          !(a->frame_events_owed&FRAME_OWES_RELEASE) && s_frames_count_broken==broken,
          "no content release: the parent's wait runs out on it, the release goes with it, the count left once");
    (void)script_land("never.js","");
    load_drop();

    /* Held by a frame of its own until that frame's document loads: the
     * release goes with that load, before the parent's wait runs out. */
    fake_answer(NULL,"http://fixture.test/g.html",200,"Content-Type: text/html\r\n","<p id=g>g</p>");
    s_frames_slow_url="http://fixture.test/g.html";
    a=nc_hold_open(NC_HOLD_KID "<iframe id=g src=g.html></iframe>");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    fload_settle();
    a=frames_of(load_root(),"a");
    check(nc_held(a) && a->frames_loading==1,
          "no content release: the kept document's own frame, its document not yet answered, holds the release");
    s_frames_slow_url=NULL;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"page") && a!=NULL && !a->frame_counted && !a->frame_held &&
          a->frames_loading==0 && !(a->frame_events_owed&FRAME_OWES_RELEASE) && s_frames_count_broken==broken,
          "no content release: that frame's document loaded, the release goes with it, the count left once");
    load_drop();

    /* A new navigation while it is owed drops the release: the kept
     * document's sheet landing while the next document is still out lets
     * nothing go, and the parent's load waits for that document (Chrome
     * 159: wa2, s). */
    a=nc_hold_open(NC_HOLD_KID);
    fake_answer(NULL,"http://fixture.test/slow.html",200,"Content-Type: text/html\r\n","<p id=x>slow</p>");
    s_frames_slow_url="http://fixture.test/slow.html";
    (void)frames_js("document.getElementById('a').src='slow.html'");
    fload_settle();
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"-") && a!=NULL && a->frame_counted &&
          !(a->frame_events_owed&FRAME_OWES_RELEASE) && s_frames_count_broken==broken,
          "no content release: the kept document's sheet landing after a new navigation lets nothing go");
    s_frames_slow_url=NULL;
    fload_settle();
    now_ms+=60;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"a,page") && a!=NULL && os64_streq(frames_text_in(a,"x"),"slow") &&
          !a->frame_counted && s_frames_count_broken==broken,
          "no content release: the next document's load lets the frame go, and the parent's load follows");
    load_drop();

    /* A new navigation while it is owed: the next document's load lets the
     * frame go, and the parent's load waits for it. */
    a=nc_hold_open(NC_HOLD_KID);
    fake_answer(NULL,"http://fixture.test/next.html",200,"Content-Type: text/html\r\n","<p id=x>next</p>");
    (void)frames_js("document.getElementById('a').src='next.html'");
    fload_settle();
    now_ms+=60;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"a,page") && a!=NULL && os64_streq(frames_text_in(a,"x"),"next") &&
          !a->frame_counted && s_frames_count_broken==broken,
          "no content release: a navigation while the release is owed keeps the count for the next document's load");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    load_drop();

    /* Removed while it is owed: it leaves once, and the parent's load
     * comes. */
    a=nc_hold_open(NC_HOLD_KID);
    (void)frames_js("document.getElementById('a').remove()");
    fload_settle();
    check(os64_streq(load_log(),"page") && s_frames_count_broken==broken,
          "no content release: the frame removed while the release is owed leaves the count once");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    load_drop();

    /* Answered 204 after its parent's load: it was never counted, so it
     * owes no release and leaves nothing. */
    fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
    fake_answer(NULL,"http://fixture.test/kid.html",200,"Content-Type: text/html\r\n",NC_KID_LOG "</script><p id=x>kid</p>");
    load_open(FLOAD_LOG "<iframe id=a src=kid.html onload=\"note('a')\"></iframe>");
    fload_settle();
    now_ms+=60;
    fload_settle();
    (void)frames_js("document.getElementById('a').src='nc.php'");
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"a,page") && a!=NULL && a->frame_kept && !a->frame_counted &&
          !(a->frame_events_owed&FRAME_OWES_RELEASE) && s_frames_count_broken==broken,
          "no content release: a frame answered 204 after its parent's load owes no release");
    load_drop();

    /* The page leaving while it is owed: the frames leave their counts, the
     * release with them. */
    a=nc_hold_open(NC_HOLD_KID);
    page_departs();
    a=frames_of(&g.page,"a");
    check(a!=NULL && !a->frame_counted && !(a->frame_events_owed&FRAME_OWES_RELEASE) &&
          s_frames_count_broken==broken,
          "no content release: the page leaving takes the release with the count, once");
    load_drop();

    /* The kept document reopened by its parent while it is owed: the
     * written document's end lets the frame go, its iframe hears one load,
     * and the parent's load follows (Chrome 159: g2). */
    a=nc_hold_open(NC_HOLD_KID);
    (void)frames_js("var d=document.getElementById('a').contentDocument;d.open();d.write('<p id=w>w</p>');d.close()");
    fload_settle();
    now_ms+=60;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"a,page") && a!=NULL && os64_streq(frames_text_in(a,"w"),"w") &&
          !a->frame_counted && s_frames_count_broken==broken,
          "no content release: the kept document reopened leaves the count at the written document's end, once");
    if (!os64_streq(load_log(),"a,page")) fprintf(stderr,"no content release: reopened, the log %s\n",load_log());
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    load_drop();

    /* What holds the release is one rule (frame_release_ready): a frame of
     * the kept document's own still loading, whatever made it, and its
     * sheets only when a navigation parsed it. A document document.open()
     * began, closed or not, is let go at the navigation with its sheet
     * still out (Chrome 159: wa, wbs); one holding a frame still loading is
     * held (waf). Frame b holds the parent's load throughout, so the
     * release is read off the frame itself. */
    static const struct { const char *how, *write; bool held, sheet; } written[]={
        {"written and closed, a sheet out (wa)","d.write('<link rel=stylesheet href=held.css><p id=w>w</p>');d.close()",false,true},
        {"written and not closed, a sheet out (wbs)","d.write('<link rel=stylesheet href=held.css><p id=w>x')",false,true},
        {"written and closed, a frame of its own loading (waf)","d.write('<iframe src=g.html></iframe><p id=w>w</p>');d.close()",true,false},
    };
    for (size_t i=0;i<sizeof(written)/sizeof(written[0]);i++) {
        char code[300], what[200];
        fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
        fake_answer(NULL,"http://fixture.test/b.html",200,"Content-Type: text/html\r\n","<script src=never.js></script>");
        fake_answer(NULL,"http://fixture.test/g.html",200,"Content-Type: text/html\r\n","<script src=never2.js></script>");
        load_open(FLOAD_LOG "<iframe id=a></iframe><iframe id=b src=b.html></iframe>");
        fload_settle();
        now_ms+=60;
        fload_settle();
        snprintf(code,sizeof(code),"var d=document.getElementById('a').contentDocument;d.open();%s",written[i].write);
        (void)frames_js(code);
        fload_settle();
        a=frames_of(load_root(),"a");
        snprintf(what,sizeof(what),"no content release: %s, the written document joins the parent's count",written[i].how);
        check(a!=NULL && a->frame_written && a->frame_counted && os64_streq(load_log(),"-"),what);
        /* The frames' subresources step, with the mark the writing task
         * left (task_begin; frames_js runs no task): a written document's
         * sheet is asked for as it is written, closed or not, as Chrome 159
         * asks it (wbs: its sheet-load before the close) and yonder in
         * QEMU (the kit's f315c_wbs.sh), so the sheet is out when the
         * navigation comes, and what lets the document go is its being
         * written. */
        s_frames_owed=true;
        frames_resources();
        fload_settle();
        a=frames_of(load_root(),"a");
        snprintf(what,sizeof(what),"no content release: %s, %s",written[i].how,
                 written[i].sheet ? "its sheet is out" : "no sheet is out");
        check(a!=NULL && sheet_out("held.css")==written[i].sheet,what);
        if (a!=NULL && sheet_out("held.css")!=written[i].sheet)
            fprintf(stderr,"no content release: %s: nsheets %d due %llu\n",written[i].how,(int)a->nsheets,
                    (unsigned long long)a->frame_sheets_due);
        (void)frames_js("document.getElementById('a').src='nc.php'");
        fload_settle();
        now_ms+=60;
        fload_settle();
        a=frames_of(load_root(),"a");
        snprintf(what,sizeof(what),"no content release: %s, kept, %s",written[i].how,
                 written[i].held ? "holds the release" : "is let go at the navigation");
        check(a!=NULL && a->frame_kept && a->frame_counted==written[i].held &&
              ((a->frame_events_owed&FRAME_OWES_RELEASE)!=0)==written[i].held &&
              os64_streq(load_log(),"-") && s_frames_count_broken==broken,what);
        (void)sheet_land("held.css","p{color:#8a1c1c}");
        (void)script_land("never2.js","");
        (void)script_land("never.js","");
        load_drop();
    }

    /* The written mark goes with the written document: navigated from it to
     * a parsed one whose sheet is out, and that one's next navigation
     * answered 204, the sheet holds the release. */
    fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
    fake_answer(NULL,"http://fixture.test/b.html",200,"Content-Type: text/html\r\n","<script src=never.js></script>");
    fake_answer(NULL,"http://fixture.test/kid.html",200,"Content-Type: text/html\r\n",
                "<p id=x>kid</p><link rel=stylesheet href=held.css>");
    load_open(FLOAD_LOG "<iframe id=a></iframe><iframe id=b src=b.html></iframe>");
    fload_settle();
    now_ms+=60;
    fload_settle();
    (void)frames_js("var d=document.getElementById('a').contentDocument;d.open();d.write('<p id=w>w</p>');d.close()");
    fload_settle();
    (void)frames_js("document.getElementById('a').src='kid.html'");
    fload_settle();
    now_ms+=60;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(a!=NULL && !a->frame_written && os64_streq(frames_text_in(a,"x"),"kid"),
          "no content release: a navigation from a written document clears its mark");
    (void)frames_js("document.getElementById('a').src='nc.php'");
    fload_settle();
    now_ms+=60;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(a!=NULL && a->frame_kept && a->frame_counted && (a->frame_events_owed&FRAME_OWES_RELEASE) &&
          s_frames_count_broken==broken,
          "no content release: the parsed document it committed, kept with a sheet out, holds the release");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    (void)script_land("never.js","");
    load_drop();

    /* A document a navigation parsed, cut mid-parse by its next navigation
     * with a sheet out: the sheet holds the release (Chrome 159: pm). */
    fake_answer(NULL,"http://fixture.test/nc.php",204,"","");
    fake_answer(NULL,"http://fixture.test/kid.html",200,"Content-Type: text/html\r\n",
                "<link rel=stylesheet href=held.css><script src=slow.js></script><p id=x>after</p>");
    load_open(FLOAD_LOG "<iframe id=a src=kid.html onload=\"note('a')\"></iframe>");
    fload_settle();
    now_ms+=60;
    fload_settle();
    (void)frames_js("document.getElementById('a').src='nc.php'");
    fload_settle();
    now_ms+=60;
    fload_settle();
    a=frames_of(load_root(),"a");
    check(a!=NULL && a->frame_kept && !a->frame_written && a->frame_counted &&
          (a->frame_events_owed&FRAME_OWES_RELEASE) && os64_streq(load_log(),"-"),
          "no content release: a parsed document cut mid-parse with a sheet out holds the release");
    (void)sheet_land("held.css","p{color:#8a1c1c}");
    fload_settle();
    a=frames_of(load_root(),"a");
    check(os64_streq(load_log(),"page") && a!=NULL && !a->frame_counted && s_frames_count_broken==broken,
          "no content release: its sheet landed, the parent's load comes");
    (void)script_land("slow.js","");
    load_drop();
}

/* A SCRIPT'S OWN REQUESTS ANSWERED 204 are as they were: no navigation is
 * involved, so a fetch and an XMLHttpRequest read 204 and an empty body. */
static void no_content_request_cases(const char *mode) {
    char what[200];
    fake_fetch_reset();
    fake_answer("GET","http://fixture.test/nc",204,"","");
    loop_page("<p id=out>-</p><script>fetch('/nc').then(function(r){return r.text().then(function(t){"
              "document.getElementById('out').textContent=r.status+'|['+t+']'})})</script>");
    check(loop_settle() && nrequest_jobs==1 && request_land("/nc") && loop_settle() && view_turns(),
          "no content: a fetch of a 204 is a request job, run and reaped");
    snprintf(what,sizeof(what),"no content (%s): a fetch reads 204 and an empty body",mode);
    check(probe_text_is("out","204|[]"),what);
    request_drop();
    fake_answer("GET","http://fixture.test/nc",204,"","");
    loop_page("<p id=out>-</p><script>var x=new XMLHttpRequest();x.open('GET','/nc');"
              "x.onload=function(){document.getElementById('out').textContent=x.status+'|['+x.responseText+']'};"
              "x.send()</script>");
    check(loop_settle() && nrequest_jobs==1 && request_land("/nc") && loop_settle() && view_turns(),
          "no content: an XMLHttpRequest of a 204 is a request job, run and reaped");
    snprintf(what,sizeof(what),"no content (%s): an XMLHttpRequest reads 204 and an empty body",mode);
    check(probe_text_is("out","204|[]"),what);
    request_drop();
}

static void no_content_cases(void) {
    const char *mode=s_frames_switch ? "frames on" : "frames off";
    no_content_top_cases(mode);
    no_content_request_cases(mode);
    if (s_frames_switch) {
        no_content_frame_cases();
        no_content_loading_cases();
        no_content_release_cases();
    }
}
