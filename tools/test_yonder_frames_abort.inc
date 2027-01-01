/* A FRAME'S NAVIGATION ABORTS ITS DOCUMENT AT THE START (IFRAME.md § A
 * frame's navigation aborts its document; yonder.c frame_abort and
 * frame_abort_state; libdom os64_dom_abort): what Chrome 159 does, row by
 * row of the frames-f3 kit's chrome_f315.txt. Each case's navigation is
 * answered 204, so the aborted document is the one the frame keeps and
 * can be read at leisure (kp); a case that wants the moment between the
 * start and a commit takes the frames' turn by hand. Included after
 * test_yonder_no_content.inc, whose NC_KID_LOG and nc_out it uses: the
 * kid's log `L` hears its readystatechanges and its load, and the parent's
 * `out` is where a read lands. */

#define FA_PAGE "<p id=out>-</p><iframe id=a src=kid.html></iframe>"
#define FA_HELD "<p id=x>kid</p><script src=held.js></script><p id=after>after</p>"
#define FA_HTML "Content-Type: text/html\r\n"

/* The parent at https://fixture.test/page with frame `a` showing `kid`,
 * its answer and the 204 at nc.php ready, settled: the frame's Page. */
static Page *fa_open(const char *kid) {
    fake_answer(NULL,"https://fixture.test/nc.php",204,"","");
    fake_answer(NULL,"https://fixture.test/kid.html",200,FA_HTML,kid);
    frames_load_page(FA_PAGE,"https://fixture.test/page",true);
    frames_scripts_settle();
    now_ms+=60;
    frames_scripts_settle();
    return frames_of(&g.page,"a");
}
static void fa_settle(void) {
    frames_scripts_settle();
    now_ms+=60;
    frames_scripts_settle();
}
/* `expr` read in the kid's window `w`, as text, against `want`. */
static bool fa_kid(const char *expr, const char *want) {
    char code[600];
    snprintf(code,sizeof(code),"(function(){var w=document.getElementById('a').contentWindow;return %s})()",expr);
    return nc_out(code,want);
}

static void frames_abort_cases(void) {
    if (!s_frames_switch) return;
    Page *a;

    /* X: a document already complete has nothing to abort. Its log is
     * untouched, it hears no second readystatechange, and the door marks
     * nothing (f, f2, n_frame_kidnav204). */
    a=fa_open(NC_KID_LOG "</script><p id=x>kid</p>");
    check(a!=NULL && fa_kid("w.document.readyState","complete") && frames_js("window.L0=document.getElementById('a').contentWindow.L.join('|')"),
          "frame abort: the kid loaded");
    (void)frames_js("document.getElementById('a').src='nc.php'");
    fa_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && !a->frame_aborted && !(a->frame_events_owed&FRAME_OWES_ABORTED) &&
          fa_kid("[w.L.join('|')==L0,w.document.readyState].join()","true,complete"),
          "frame abort: a complete document navigated is not aborted, and hears nothing");
    frames_load_drop();

    /* v3: a second navigation before the first commits finds the same
     * aborted document, and its one readystatechange fires once. The rest
     * of the parse never comes, nor its DOMContentLoaded and load. */
    a=fa_open(NC_KID_LOG "</script>" FA_HELD);
    check(a!=NULL && a->load!=NULL && a->load->stopped,"frame abort: the kid's parse waits for its script");
    fake_answer(NULL,"https://fixture.test/nc.php?2",204,"","");
    (void)frames_js("document.getElementById('a').src='nc.php'");
    frames_turn();
    a=frames_of(&g.page,"a");
    bool owed=a!=NULL && a->frame_aborted && (a->frame_events_owed&FRAME_OWES_ABORTED);
    (void)frames_js("document.getElementById('a').src='nc.php?2'");
    fa_settle();
    check(owed && !script_land("held.js","L.push('ran')") &&
          fa_kid("[w.L.join('|'),!!w.document.getElementById('after'),w.document.readyState].join()","rs:complete,false,complete"),
          "frame abort: re-navigated before its turn, the aborted document hears one readystatechange");
    check(load_record_says("0 loading, 1 stopped by a navigation"),
          "frame abort: the reading counts the kept aborted document as stopped, not loading");
    frames_load_drop();

    /* The tripwire (s_frames_abort_inside): a door run that finds a script
     * of the frame's running counts, and the reading says so. No case of
     * yonder's reaches one (H1, below), so this one pretends. */
    a=fa_open(NC_KID_LOG "</script>" FA_HELD);
    uint32_t inside=s_frames_abort_inside;
    (void)frames_js("document.getElementById('a').src='nc.php'");
    s_scripts_running_forced=true;
    frames_turn();
    s_scripts_running_forced=false;
    fa_settle();
    check(s_frames_abort_inside==inside+1 && load_record_says("aborted under their own script: 1 (a broken rule)"),
          "frame abort: a door run under the frame's own script is counted, and the reading says so");
    s_frames_abort_inside=inside;
    frames_load_drop();

    /* H4 (mo): a deferred module is released with the defers and never
     * runs, its graph landing harmlessly; an async module runs, and
     * nothing waits on the released one. */
    fake_answer(NULL,"https://fixture.test/d.mjs",200,FMOD_JS,"L.push('d')");
    fake_answer(NULL,"https://fixture.test/m.mjs",200,FMOD_JS,"L.push('m')");
    a=fa_open(NC_KID_LOG "</script><script type=module src=d.mjs></script>"
              "<script type=module async src=m.mjs></script><script>location.href='nc.php'</script>" FA_HELD);
    fmod_settle();
    fa_settle();
    a=frames_of(&g.page,"a");
    yonder_scripts_t *m=a!=NULL ? yonder_frame_member(a->frame_host) : NULL;
    check(a!=NULL && a->frame_aborted && m!=NULL && yonder_scripts_deferred(m)==LOAD_SCRIPT_NONE && !yonder_scripts_pending(m) &&
          fa_kid("[w.L.indexOf('m')>=0,w.L.indexOf('d')>=0,w.document.readyState].join()","true,false,complete"),
          "frame abort: the deferred module never runs, the async one does, and nothing waits");
    frames_load_drop();

    /* A frame with no script of its own has no member when it is aborted:
     * one made later, at the parent's first touch, reads "complete". */
    a=fa_open("<p id=x>kid</p><link rel=stylesheet href=held.css>");
    check(a!=NULL && a->load==NULL && !a->load_begun && (a->frame_host==NULL || yonder_frame_member(a->frame_host)==NULL),
          "frame abort: the scriptless kid's load waits for its sheet, untouched");
    (void)frames_js("document.getElementById('a').src='nc.php'");
    fa_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->frame_aborted && nc_out("document.getElementById('a').contentDocument.readyState","complete"),
          "frame abort: a memberless frame aborted, then joined, reads complete");
    (void)sheet_land("held.css","p{color:#123456}");
    frames_load_drop();

    /* A memberless frame cut while its body is still coming: nothing hears
     * its parse's end, and its timing is not given one either, only the
     * abort's domComplete. */
    char first[1400];
    snprintf(first,sizeof(first),"<!--%1100s--><p id=x>kid</p>","");
    fake_answer(NULL,"https://fixture.test/nc.php",204,"","");
    frames_load_page(FA_PAGE,"https://fixture.test/page",true);
    frames_turn();
    (void)frames_load_turn();
    bool part=frame_land_part("https://fixture.test/kid.html",first,strlen(first));
    (void)frames_load_turn();
    a=frames_of(&g.page,"a");
    check(part && a!=NULL && a->load!=NULL && a->load->state==FRAME_LOAD_PARSING &&
          yonder_frame_member(a->frame_host)==NULL,"frame abort: the scriptless kid's body is still coming");
    (void)frames_js("document.getElementById('a').src='nc.php'");
    fa_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->frame_aborted && a->frame_timing.at[OS64_DOM_TIMING_DOM_COMPLETE]!=OS64_DOM_TIMING_NOT_YET &&
          a->frame_timing.at[OS64_DOM_TIMING_DOM_INTERACTIVE]==OS64_DOM_TIMING_NOT_YET &&
          a->frame_timing.at[OS64_DOM_TIMING_DOM_CONTENT_LOADED_END]==OS64_DOM_TIMING_NOT_YET &&
          nc_out("document.getElementById('a').contentDocument.readyState","complete"),
          "frame abort: cut, it is complete and was never interactive");
    frames_load_drop();

    /* The removal's state half (i2): the parent holds the kid's document,
     * still loading, and removes the frame; the document it holds reads
     * "complete" from then on. */
    a=fa_open(NC_KID_LOG "</script><p id=x>kid</p><link rel=stylesheet href=held.css>");
    check(frames_js("window.held=document.getElementById('a').contentDocument;window.r0=held.readyState;"
                    "document.getElementById('a').remove()") && nc_out("r0","interactive"),
          "frame abort: the parent holds the loading kid's document, and removes its frame");
    fa_settle();
    check(nc_out("held.readyState","complete") && s_frames_abort_inside==0,
          "frame abort: a removed frame's held document reads complete");
    (void)sheet_land("held.css","p{color:#123456}");
    frames_load_drop();

    /* A commit before the turn takes the owed readystatechange with the
     * document it was owed to (ab, y): the new document hears nothing of
     * it, and is not aborted. */
    fake_answer(NULL,"https://fixture.test/g.html",200,FA_HTML,"<p id=x>new</p>");
    a=fa_open(NC_KID_LOG "</script>" FA_HELD);
    (void)frames_js("document.getElementById('a').src='g.html'");
    frames_turn();
    a=frames_of(&g.page,"a");
    owed=a!=NULL && (a->frame_events_owed&FRAME_OWES_ABORTED);
    bool landed=false;
    for (int i=0;i<20 && a!=NULL && a->load!=NULL;i++) {
        landed|=frame_land("https://fixture.test/g.html");
        (void)frames_load_turn();
        a=frames_of(&g.page,"a");
    }
    check(owed && landed && a!=NULL && a->load==NULL && !a->frame_aborted && !(a->frame_events_owed&FRAME_OWES_ABORTED),
          "frame abort: a commit before the turn clears what the aborted document was owed");
    fa_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"new"),"frame abort: and the new document is the frame's");
    frames_load_drop();

    /* An about:blank committed first (the commit's clear): none. */
    a=fa_open(NC_KID_LOG "</script>" FA_HELD);
    (void)frames_js("document.getElementById('a').src='nc.php'");
    frames_turn();
    (void)frames_js("document.getElementById('a').src='about:blank'");
    frames_turn();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(a->way.url,"about:blank") && !a->frame_aborted &&
          !(a->frame_events_owed&FRAME_OWES_ABORTED),
          "frame abort: an about:blank committed before the turn clears what the aborted document was owed");
    fa_settle();
    frames_load_drop();

    /* Reopened first: document.open() erased the document's listeners and
     * made it "loading", so the abort's readystatechange is owed no more;
     * the written document's own end fires as it always does. The kid's
     * own timer asks for the navigation, so the kid ran the last task and
     * the rotation offers the parent's reopen before the kid's next turn. */
    a=fa_open(NC_KID_LOG "setTimeout(function(){location.href='nc.php'},500)</script>" FA_HELD);
    now_ms+=500;
    for (int i=0;i<20 && a!=NULL && !a->frame_aborted;i++) {
        (void)script_turn();
        frames_turn();
        a=frames_of(&g.page,"a");
    }
    bool aborted=a!=NULL && a->frame_aborted && (a->frame_events_owed&FRAME_OWES_ABORTED);
    /* The parent's task asked for directly: frames_js drains the frames'
     * loads first, which would give the kid its turn. */
    check(aborted && g.page.turn_last==a->identity &&
          yonder_scripts_address(g.page.scripts,"javascript:void(function(){"
                                 "var d=document.getElementById('a').contentDocument;d.open();window.heard='';"
                                 "d.addEventListener('readystatechange',function(){heard+=d.readyState+','})}())",NULL) &&
          script_turn(),
          "frame abort: the parent reopens the aborted kid's document before its turn");
    a=frames_of(&g.page,"a");
    owed=!aborted || a==NULL || (a->frame_events_owed&FRAME_OWES_ABORTED) || a->frame_aborted;
    fa_settle();
    bool quiet=nc_out("'['+heard+']'","[]");
    check(frames_js("var d=document.getElementById('a').contentDocument;d.write('<p id=w>w</p>');d.close()"),
          "frame abort: and writes and closes it");
    fa_settle();
    check(!owed && quiet && nc_out("heard.indexOf('complete')>=0","true"),
          "frame abort: a reopened document hears no abort's readystatechange, and its own end fires");
    frames_load_drop();

    /* H1: whoever asks, the abort runs between tasks, with no script of
     * the frame's on the stack: the frame's own frameElement.src, its
     * parent's element reached from the frame, the frame's removal of its
     * element, and its reinsertion (a birth over a live host). */
    static const struct { const char *how, *code; } asks[]={
        {"its frameElement's src","frameElement.src='nc.php'"},
        {"its parent's element, found from the frame","parent.document.querySelector('iframe').src='nc.php'"},
        {"its frameElement removed","frameElement.remove()"},
        {"its frameElement reinserted","if(!parent.once){parent.once=1;var f=frameElement,p=f.parentNode;f.remove();p.appendChild(f)}"},
    };
    for (size_t i=0;i<sizeof(asks)/sizeof(asks[0]);i++) {
        char kid[512], what[200];
        snprintf(kid,sizeof(kid),NC_KID_LOG "</script><p id=x>kid</p><script>%s</script>"
                 "<script src=held.js></script><p id=after>after</p>",asks[i].code);
        uint32_t inside=s_frames_abort_inside;
        a=fa_open(kid);
        fa_settle();
        snprintf(what,sizeof(what),"frame abort: asked by %s, the abort finds no script of the frame's running",
                 asks[i].how);
        check(s_frames_abort_inside==inside,what);
        for (int n=0;n<4 && script_land("held.js","L.push('ran')");n++) fa_settle();
        frames_load_drop();
    }

    /* kp: the kept document, cut mid-parse, gets the parse's end's work:
     * its sheet asked for, its child frame born and loaded, its picture
     * asked for, what followed the cut absent; its timing has domComplete
     * and no domInteractive or load. */
    fake_answer(NULL,"https://fixture.test/kk.html",200,FA_HTML,"<p id=y>grand</p>");
    a=fa_open(NC_KID_LOG "</script><link rel=stylesheet href=k.css><p id=x>kid</p><iframe id=k src=kk.html></iframe>"
              "<img id=i src=pic.png><script>location.href='nc.php'</script>" "<script src=held.js></script>"
              "<p id=after>after</p>");
    frames_resources();
    a=frames_of(&g.page,"a");
    const Page *k=a!=NULL ? frames_of(a,"k") : NULL;
    const yonder_picture_job_t *pj=frames_picture_out();
    check(a!=NULL && a->frame_aborted && probe_id_in(a->way.doc,"after")==NULL && frames_sheet_job("k.css")!=NULL &&
          k!=NULL && os64_streq(frames_text_in(k,"y"),"grand") && pj!=NULL && os64_streq(pj->url,"https://fixture.test/pic.png"),
          "frame abort: the kept document has its sheet and picture asked for, its frame loaded, and nothing past the cut");
    check(fa_kid("(function(t){return [t.domComplete>0,t.domInteractive,t.loadEventStart].join()})(w.performance.timing)",
                 "true,0,0"),
          "frame abort: its timing has domComplete, no domInteractive and no load");
    (void)sheet_land("k.css","p{color:#123456}");
    fa_settle();
    frames_load_drop();

    /* The door's order (its step 2 before step 4): a sheet asked for
     * before the cut lands after the scripts were released, and finds
     * nothing pointing at a released script (under ASan). */
    a=fa_open(NC_KID_LOG "</script><link rel=stylesheet href=slow.css><script>location.href='nc.php'</script>"
              "<script src=never.js></script><p id=after>after</p>");
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->frame_aborted && frames_sheet_job("slow.css")!=NULL,
          "frame abort: aborted with its sheet out and its parse at a script");
    check(sheet_land("slow.css","p{color:#8a1c1c}"),"frame abort: the sheet lands after the abort");
    fa_settle();
    check(!script_land("never.js","L.push('never')") &&
          fa_kid("[w.L.join('|'),!!w.document.getElementById('after'),w.document.readyState].join()","rs:complete,false,complete"),
          "frame abort: the released script never runs, and the document stays complete");
    frames_load_drop();

    /* The readiness decides, not the flags (the kit's wa, wb, wb2): a
     * written document already "complete" moves nothing when its frame
     * navigates, its load held or not; one written and not closed moves
     * once, to "complete", answered by a 204 or by a document. */
    static const struct { const char *how, *write, *src, *heard; bool aborted; } written[]={
        {"written and closed, its load held by a sheet (wa)",
         "d.write('<link rel=stylesheet href=held.css><p id=w>w</p>');d.close()","nc.php","interactive,complete,",false},
        {"written and not closed (wb)","d.write('<p id=w>x')","nc.php","complete,",true},
        {"written and not closed, answered by a document (wb2)","d.write('<p id=w>x')","g.html","complete,",true},
    };
    for (size_t i=0;i<sizeof(written)/sizeof(written[0]);i++) {
        char code[400], what[200];
        fake_answer(NULL,"https://fixture.test/nc.php",204,"","");
        fake_answer(NULL,"https://fixture.test/g.html",200,FA_HTML,"<p id=x>new</p>");
        frames_load_page("<p id=out>-</p><iframe id=a></iframe>","https://fixture.test/page",true);
        fa_settle();
        snprintf(code,sizeof(code),"var f=document.getElementById('a'),d=f.contentDocument;d.open();window.heard='';"
                 "d.addEventListener('readystatechange',function(){heard+=d.readyState+','});%s;"
                 "setTimeout(function(){f.src='%s'},10)",written[i].write,written[i].src);
        check(frames_js(code),"frame abort: the parent writes its srcless frame's document");
        now_ms+=10;
        fa_settle();
        a=frames_of(&g.page,"a");
        bool committed=os64_streq(written[i].src,"g.html");
        snprintf(what,sizeof(what),"frame abort: %s, its navigation hears %s",written[i].how,written[i].heard);
        check(a!=NULL && a->frame_aborted==(written[i].aborted && !committed) &&
              nc_out("heard",written[i].heard),what);
        if (!committed && written[i].aborted) {
            snprintf(what,sizeof(what),"frame abort: %s, kept, is counted stopped",written[i].how);
            check(load_record_says("0 loading, 1 stopped by a navigation"),what);
        }
        if (committed) {
            snprintf(what,sizeof(what),"frame abort: %s, the document committed",written[i].how);
            check(a!=NULL && os64_streq(frames_text_in(a,"x"),"new"),what);
        }
        (void)sheet_land("held.css","p{color:#123456}");
        fa_settle();
        frames_load_drop();
    }

    /* The realm the turn names is the realm of the task it runs: the abort's
     * readystatechange, owed beside an iframe's load (as a blank commit
     * that cannot be made leaves one: frame_blank's refusal, which this
     * harness cannot make, so the case owes it by hand), goes first and
     * runs in the frame's own realm, so its listener's error is filed
     * under the frame (realms_frame). */
    yonder_slow_start();
    a=fa_open(NC_KID_LOG "document.addEventListener('readystatechange',function(){"
              "if(document.readyState=='complete')throw new Error('rs threw')})</script>" FA_HELD);
    (void)frames_js("let a=document.getElementById('a');"
                    "a.addEventListener('load',()=>{a.remove();throw new Error('parent load threw')});"
                    "a.src='nc.php'");
    frames_turn();
    a=frames_of(&g.page,"a");
    if (a!=NULL) frame_owe(a,FRAME_OWES_ELEMENT_LOAD);
    check(a!=NULL && (a->frame_events_owed&FRAME_OWES_ABORTED) && (a->frame_events_owed&FRAME_OWES_ELEMENT_LOAD),
          "frame abort: the abort's readystatechange and an iframe's load owed together");
    check(script_turn() && a && frames_of(&g.page,"a")==a && !(a->frame_events_owed & FRAME_OWES_ABORTED) &&
          (a->frame_events_owed & FRAME_OWES_ELEMENT_LOAD),
          "frame abort: the child hears the abort first");
    check(frames_member_record_has("FAILED script readystatechange event in https://fixture.test/kid.html: Error: rs threw"),
          "frame abort: the readystatechange's error is filed under the frame");
    check(script_turn() && frames_member_record_has("FAILED script load event: Error: parent load threw"),
          "frame abort: the next task belongs to the parent even when its listener removes the frame");
    fa_settle();
    (void)script_land("held.js","");
    frames_load_drop();
    yonder_slow_stop();

    /* document.open() ENDS A FRAME'S NAVIGATION (libdom's open steps, the
     * frame's load in hand ended by frame_reopen_prepare): asked by the
     * frame's own location (h3, h4) or by its parent's (g3), or by a `src`
     * set and not yet followed, nothing navigates and the written document
     * stays; a fetch already out is cancelled. g.html is answered, so a
     * navigation left standing would show it. */
    static const struct { const char *how, *code; } opens[]={
        {"the frame's own location, then its own open (h3)",
         "document.getElementById('a').contentWindow.go()"},
        {"the parent's location on the frame, then its open (g3)",
         "var w=document.getElementById('a').contentWindow;w.location.href='g.html';"
         "var d=w.document;d.open();d.write('<p id=w>w</p>');d.close()"},
        {"a src set and not yet followed, then the open",
         "var f=document.getElementById('a');f.src='g.html';"
         "var d=f.contentDocument;d.open();d.write('<p id=w>w</p>');d.close()"},
    };
    for (size_t i=0;i<sizeof(opens)/sizeof(opens[0]);i++) {
        char what[200];
        fake_answer(NULL,"https://fixture.test/g.html",200,FA_HTML,"<p id=x>new</p>");
        a=fa_open("<p id=x>kid</p><script>window.go=function(){location.href='g.html';"
                  "document.open();document.write('<p id=w>w</p>');document.close()}</script>");
        unsigned submits=frame_submits;
        check(frames_js(opens[i].code),"frame abort: the open runs");
        fa_settle();
        now_ms+=200;
        fa_settle();
        a=frames_of(&g.page,"a");
        snprintf(what,sizeof(what),"frame abort: %s: nothing navigates, the written document stays",opens[i].how);
        check(a!=NULL && frame_submits==submits && os64_streq(frames_text_in(a,"w"),"w") &&
              !os64_streq(frames_text_in(a,"x"),"new"),what);
        frames_load_drop();
    }

    /* A fetch out when the open comes: cancelled, the written document
     * stays. */
    a=fa_open("<p id=x>kid</p>");
    (void)frames_js("document.getElementById('a').src='g.html'");
    frames_turn();
    (void)frames_load_turn();
    unsigned cancels=frame_cancels;
    check(nframe_jobs==1,"frame abort: the frame's fetch is out");
    (void)frames_js("var d=document.getElementById('a').contentDocument;d.open();d.write('<p id=w>w</p>');d.close()");
    fa_settle();
    a=frames_of(&g.page,"a");
    check(frame_cancels==cancels+1 && nframe_jobs==0 && a!=NULL && os64_streq(frames_text_in(a,"w"),"w"),
          "frame abort: a fetch out when the open comes is cancelled, the written document stays");
    frames_load_drop();

    /* The top window's own ask goes on (topopen): the root's trip to
     * next.html starts after the task. yonder's root refuses open() after
     * its parse (DEBTS.md), so the ask stands whatever the open steps
     * would do; libdom cancels a frame's alone. */
    loop_page("<p id=out>-</p>");
    check(loop_settle(),"frame abort: the top page loads");
    check(frames_js("location.href='next.html';document.open();document.write('<p id=w>w</p>');document.close()") &&
          loop_settle() && g.stream.active && pool_work.job!=NULL &&
          os64_streq(((const yonder_trip_t *)pool_work.job)->url,"http://fixture.test/next.html"),
          "frame abort: the top window's own navigation asked before its open goes on");
    loop_drop();
}
