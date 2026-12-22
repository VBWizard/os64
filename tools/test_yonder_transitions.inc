/* CSS TRANSITIONS IN THE WINDOW (TRANSITIONS.md §§ 6 and 7): which of a
 * page's layouts are style change events, the display's frame that gives a
 * pending transition its start and owes the frame its ends, the frame's
 * update steps that settle them, and a read between script writes that is
 * a style change event in a document that declares a transition. Each pass
 * is the window loop's, in its order (tr_window_pass). */

static flow_transition_counts_t tr_window_counts(void) {
    flow_transition_counts_t c={0};
    if(g.page.timeline!=NULL) flow_timeline_transition_counts(g.page.timeline,&c);
    return c;
}
static int tr_window_opacity(const char *id) {
    const flow_style_t *s=g.page.tree!=NULL ? flow_style_for(g.page.tree,probe_id(id)) : NULL;
    return s!=NULL ? s->opacity : -1;
}
static int32_t tr_window_width(const char *id) {
    const flow_box_t *b=g.page.tree!=NULL ? flow_box_for(g.page.tree,probe_id(id)) : NULL;
    return b!=NULL ? b->rect.w : -1;
}
/* One pass of the window loop in an open frame of the display at `at`:
 * the transitions readied, the page's turn, the settle its update steps
 * owe, the motion's tick and layouts, the paint, and the frame's close. */
static void tr_window_pass(uint64_t at) {
    now_ms=at;
    host_frame();
    bool ready=transitions_ready();
    (void)script_turn();
    if(transitions_settle_owed(ready)) transitions_settle();
    motion_tick();
    ticks_before_paint();
    host_paint(1000);
    motion_painted();
    frame_close();
}

static void transitions_window_cases(void) {
    bool was_animations=s_animations;
    s_animations=true;

    /* A PAGE WITH NO TRANSITION PAYS NOTHING for the settle (§ 10): over
     * twenty passes in open frames of a page with a script and nothing
     * moving (no step runs, so nothing marks it stepped),
     * transitions_settle asks its binding nothing; a page with a record
     * is asked. */
    now_ms=1000;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}</style><div id=a style='width:10px;height:10px'></div>"
               "<script>document.getElementById('a').textContent='';</script>",true);
    script_turn();
    uint64_t asked=s_tr_owed_asked;
    for(int i=1;i<=20;i++) tr_window_pass(1000+16*(uint64_t)i);
    check(s_tr_owed_asked==asked,"transitions window: a page with no transition asks its binding nothing in 20 passes");
    probe_drop();
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><script></script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions window: a page with a transition");
    asked=s_tr_owed_asked;
    tr_window_pass(1016);
    tr_window_pass(1032);
    check(s_tr_owed_asked>asked,"transitions window: a page with a transition record is asked");
    probe_drop();

    /* A ZOOM IS NO STYLE CHANGE EVENT: the width's device pixels double
     * and nothing starts (§ 14 Q1). */
    now_ms=1000;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}</style>"
               "<div id=a></div>",false);
    page_timeline(&g.page);
    check(lay_out_page(&g.page,800,600) && g.page.timeline!=NULL && tr_window_width("a")==100,
          "transitions window: the page laid out at 100%");
    zoom_to(2000);
    check(lay_out_page(&g.page,800,600) && g.page.laid_zoom==2000 && tr_window_width("a")==200,
          "transitions window: the zoomed layout doubles the width");
    check(tr_window_counts().started==0,"transitions window: a zoom starts no transition");
    probe_drop();

    /* A PARSER'S SHEET IS NO STYLE CHANGE EVENT (§ 6): the layout a sheet
     * the parser met is laid out with compares nothing, whatever else
     * changed since. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div>",false);
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK,
          "transitions window: a class change before a parser's sheet lands");
    g.page.parser_fresh=1;
    check(script_rebuild() && tr_window_width("a")==300 && tr_window_counts().started==0,
          "transitions window: a layout with a parser's sheet starts no transition");
    probe_drop();
    /* An @import of a parser's sheet, landed and laid out, is taken over
     * by every rebuild's table with its parse: as ready as it was, no
     * sheet arriving, so a class change after it transitions. */
    now_ms=1000;
    probe_page("<!doctype html><style>@import '/i.css';body{margin:0}"
               "#a{transition:width 1s linear;width:100px;height:10px}#a.off{width:300px}</style>"
               "<div id=a></div>",false);
    int32_t imported=-1;
    for(int32_t i=0;i<g.page.nsheets;i++)
        if(g.page.sheets[i]->url!=NULL && strstr(g.page.sheets[i]->url,"i.css")!=NULL) imported=i;
    check(imported>=0 && g.page.sheets[imported]->parser,"transitions window: a parser's sheet imports another");
    if(imported>=0) {
        Sheet *im=g.page.sheets[imported];
        const char css[]="p{margin:0}";
        im->source=sheet_parse_new();
        check(im->source!=NULL && garb_parse_sheet_text(css,strlen(css),&im->source->parsed)==GARB_OK,
              "transitions window: the import's text parses");
        sheet_ready(&g.page,imported);
    }
    page_timeline(&g.page);
    check(lay_out_page(&g.page,800,600) && g.page.parser_fresh==0 && tr_window_width("a")==100,
          "transitions window: the landed import is laid out");
    check(script_rebuild(),"transitions window: a rebuild takes the import over");
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions window: a class change after the rebuild");
    check(tr_window_counts().started==1 && tr_window_width("a")==100,
          "transitions window: the import taken over is no sheet arriving, and the change transitions");
    probe_drop();

    /* A SCRIPT'S SHEET IS (§ 6): one a script adds after the parse is a
     * change like any other. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}</style>"
               "<div id=a></div><script>0</script>",true);
    script_turn();
    g.page.parse_over=true;
    check(yonder_scripts_address(g.page.scripts,"javascript:void(function(){var s=document.createElement('style');"
                                 "s.textContent='#a{width:300px}';document.head.appendChild(s)}())",NULL) &&
          script_turn() && script_rebuild(),
          "transitions window: a script adds a sheet after the parse");
    check(tr_window_counts().started==1,"transitions window: a script's sheet starts the transition");
    probe_drop();

    /* THE FRAME: a transition a change starts waits for the display's
     * frame (pending, and due at once), takes the frame's time as its
     * start, runs, and owes the frame of its end, which settles it. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div>",false);
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions window: a class change is laid out");
    flow_transition_counts_t c=tr_window_counts();
    check(c.started==1 && c.live==1 && transitions_next()<=now_ms && frame_work_due()<=now_ms,
          "transitions window: a started transition owes the display's next frame");
    tr_window_pass(1016);
    tr_window_pass(1516);
    check(tr_window_width("a")>=198 && tr_window_width("a")<=202,
          "transitions window: the frame's time was its start, half way 500 ms later");
    check(transitions_next()==2016,"transitions window: a running transition is due at its end");
    tr_window_pass(2016);
    c=tr_window_counts();
    check(tr_window_width("a")==300 && c.finished==1 && c.live==0 && transitions_next()==YONDER_NEVER,
          "transitions window: its end's frame shows the end and settles it");
    probe_drop();

    /* THE SETTLE FOLLOWS THE UPDATE STEPS: a pass whose turn stops short
     * of them (here a frame whose batch of callbacks waits for its paint)
     * leaves the finished transition unsettled, for the frame whose turn
     * reaches them; a page no script hears settles at every frame. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><script>0</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions window: a scripted page's class change is laid out");
    tr_window_pass(1016);
    now_ms=1200;host_frame();
    bool ready=transitions_ready();
    g.raf_painting=true;
    (void)script_turn();
    check(ready && !s_update_steps_ran,"transitions window: a turn says it stopped short of the update steps");
    check(!transitions_settle_owed(ready),"transitions window: a turn short of the update steps owes no settle");
    g.raf_painting=false;
    frame_close();
    check(tr_window_counts().finished==0,"transitions window: unsettled, it is not counted finished");
    tr_window_pass(1316);
    check(s_update_steps_ran && tr_window_counts().finished==1,
          "transitions window: the frame whose turn reaches them settles it");
    probe_drop();
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div>",false);
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions window: an unscripted page's class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1200);
    check(!s_update_steps_ran && tr_window_counts().finished==1,
          "transitions window: a page with no script settles at the frame");
    probe_drop();

    /* A READ BETWEEN WRITES (§ 6; Chrome t4 q01): an inline write, a read
     * that flushes, then the class that names the transition: the write's
     * value is the start, the end reached in the transition's second. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#b{width:50px;height:10px}"
               ".shown{opacity:1;transition:opacity 1s linear}</style><div id=b></div>"
               "<script>var e=document.getElementById('b');e.style.opacity='0';void e.offsetWidth;"
               "e.classList.add('shown');e.style.opacity='';</script>",true);
    script_turn();
    c=tr_window_counts();
    check(c.started==1,"transitions window: a read between writes starts the class's transition");
    check(tr_window_opacity("b")==0,"transitions window: from the write's value (Chrome: t0 0)");
    tr_window_pass(1016);
    tr_window_pass(1500);
    check(tr_window_opacity("b")>=470 && tr_window_opacity("b")<=500,
          "transitions window: half way at 500 ms (Chrome: 0.467 to 0.483)");
    tr_window_pass(2200);
    check(tr_window_opacity("b")==1000,"transitions window: at its end (Chrome: t1200 1)");
    probe_drop();
    /* And no read between: one change, nothing runs (Chrome t4 q04). */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#b{width:50px;height:10px}"
               ".shown{opacity:1;transition:opacity 1s linear}</style><div id=b></div>"
               "<script>var e=document.getElementById('b');e.style.opacity='0';"
               "e.classList.add('shown');e.style.opacity='';</script>",true);
    script_turn();
    check(tr_window_counts().started==0 && tr_window_opacity("b")==1000,
          "transitions window: with no read between, nothing runs (Chrome: 1 throughout)");
    probe_drop();
    /* The document's mark that it declares a transition outlives the sheet
     * that declared it, through the cascade rebuilt without it. */
    now_ms=1000;
    probe_page("<!doctype html><style id=s>#b{transition:opacity 1s}</style><div id=b></div><script>0</script>",true);
    script_turn();
    garb_cascade_t *was_cascade=g.page.cascade;
    check(garb_cascade_declares_transitions(was_cascade),"transitions window: a sheet declares a transition");
    check(yonder_scripts_address(g.page.scripts,"javascript:void(document.getElementById('s').remove())",NULL) &&
          script_turn() && script_rebuild(),"transitions window: the sheet is removed");
    check(g.page.cascade!=was_cascade && garb_cascade_declares_transitions(g.page.cascade),
          "transitions window: the rebuilt cascade still says the document declared one");
    probe_drop();

    s_animations=was_animations;
}

/* THE EVENTS THROUGH THE WINDOW (TRANSITIONS.md § 8): made in the frame's
 * update steps, never inside a layout; a listener's change during
 * transitionend starts the next transition at the following frame (Chrome
 * t3 o09); a cancel when the element is no longer rendered (o10); a
 * reversal's cancel before the new run, its time the change's (o06); and with
 * yonder's animations off, the born-finished transition's run, start and
 * end in one frame. The page's listeners write #log. */
#define TR_EVENTS_PAGE \
    "<!doctype html><style>body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}" \
    "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>var L=document.getElementById('log');" \
    "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])" \
    "document.getElementById('a').addEventListener(t,e=>{L.textContent+=e.type+':'+e.propertyName+':'+" \
    "e.elapsedTime+'|'});"
/* Two elements, #a (100 ms) and #b (200 ms), whose events write #log as
 * `id.kind:elapsed|`. */
#define TR_TWO_PAGE \
    "<!doctype html><style>body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}" \
    "#b{transition:width 200ms linear;width:100px;height:10px}#a.off,#b.off{width:300px}</style>" \
    "<div id=a></div><div id=b></div><p id=log>-</p><script>var L=document.getElementById('log');" \
    "for(const id of ['a','b'])for(const t of ['transitionrun','transitionstart','transitionend'," \
    "'transitioncancel'])document.getElementById(id).addEventListener(t,e=>{L.textContent+=id+'.'+" \
    "e.type.slice(10)+':'+e.elapsedTime+'|'});"
static void transitions_event_cases(void) {
    bool was_animations=s_animations;
    s_animations=true;

    now_ms=1000;clock_step=0;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events: a class change is laid out");
    check(tr_window_counts().started==1 && os64_streq(probe_text_of("log"),"-"),
          "transitions events: the layout that started it sent nothing");
    tr_window_pass(1016);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|"),
          "transitions events: run and start in the frame that gave it its start");
    tr_window_pass(1066);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|"),
          "transitions events: nothing while it runs");
    tr_window_pass(1116);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"),
          "transitions events: its end in the frame of its end");
    probe_drop();

    /* A listener that changes style during transitionend (o09): the next
     * transition's run comes at the following frame. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "document.getElementById('a').addEventListener('transitionend',"
               "e=>e.target.classList.toggle('off'));</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events again: a class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1116);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"),
          "transitions events again: the end's frame sends the end and no run");
    tr_window_pass(1132);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"
                     "transitionrun:width:0|transitionstart:width:0|"),
          "transitions events again: the listener's change runs at the following frame");
    probe_drop();

    /* display:none cancels (o10), at its active time then. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events cancel: a class change is laid out");
    tr_window_pass(1016);
    now_ms=1066;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"style","display:none",12)==OS64_HTML_OK && script_rebuild(),
          "transitions events cancel: the element is no longer rendered");
    tr_window_pass(1082);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitioncancel:width:0.05|"),
          "transitions events cancel: transitioncancel at the active time it reached");
    probe_drop();

    /* Two transitions of one property cancelled between two frames: a
     * change, a second change that retargets it, and back to the start
     * value. Each record is kept until a step lists it, so the frame sends
     * each one's run, start and cancel (§ 7's pending cells), in turn. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}"
               "#a.off{width:300px}#a.mid{width:200px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log');"
               "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
               "document.getElementById('a').addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});"
               "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events two cancelled: the first change");
    now_ms=1004;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","mid",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events two cancelled: the second change retargets it");
    now_ms=1008;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","",0)==OS64_HTML_OK && script_rebuild(),
          "transitions events two cancelled: back to the start value");
    tr_window_pass(1016);
    tr_window_pass(1032);
    check(os64_streq(probe_text_of("log"),"-transitionrun:0|transitionstart:0|transitioncancel:0|"
                     "transitionrun:0|transitionstart:0|transitioncancel:0|"),
          "transitions events two cancelled: each one's run, start and cancel");
    probe_drop();

    /* A negative delay cancelled while it runs (§ 7, Chrome t5 n01 and
     * n02, t6 d02): run and start carry 0.3, and the cancel 200 ms after
     * the start the active time it reached, 0.3 + 0.2, whether the
     * transition is taken away or the element hidden. */
    for(int hide=0;hide<2;hide++){
        now_ms=1000;
        probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear -300ms;width:100px;height:10px}"
                   "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>var L=document.getElementById('log');"
                   "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
                   "document.getElementById('a').addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});"
                   "</script>",true);
        script_turn();
        check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
              "transitions events negative delay: a class change is laid out");
        tr_window_pass(1016);
        now_ms=1216;
        check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"style",hide?"display:none":"transition:none",
                                 hide?12:15)==OS64_HTML_OK && script_rebuild(),
              hide?"transitions events negative delay: hidden 200 ms after the start"
                  :"transitions events negative delay: taken away 200 ms after the start");
        tr_window_pass(1232);
        check(os64_streq(probe_text_of("log"),"-transitionrun:0.3|transitionstart:0.3|transitioncancel:0.5|"),
              hide?"transitions events negative delay: hidden, the cancel at the active time it reached"
                  :"transitions events negative delay: taken away, the cancel at the active time it reached");
        probe_drop();
    }

    /* A reversal half way (o06's shape): the old one's cancel at the
     * active time it reached, and the new one's end after the shortened
     * duration, both from the change's time. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events reversed: a class change is laid out");
    tr_window_pass(1016);
    now_ms=1066;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","",0)==OS64_HTML_OK && script_rebuild(),
          "transitions events reversed: the class goes half way");
    tr_window_pass(1082);
    tr_window_pass(1132);
    tr_window_pass(1148);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitioncancel:width:0.05|"
                     "transitionrun:width:0|transitionstart:width:0|transitionend:width:0.05|"),
          "transitions events reversed: the cancel and the shortened end agree");
    probe_drop();

    /* The same reversal made by a timer in a frame's turn: the timer runs
     * before the update steps, and the layout its change owes comes after
     * them, in the turn's rendering step, which cancels the old one. The
     * cancel waits for the next frame's step (transitions_stepped settles
     * only what the step listed), sent at the change's time, before the new
     * one's run. #b's end makes that frame's step due. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "setTimeout(()=>document.getElementById('a').className='',66);</script>"
               "<div id=b style='transition:width 50ms linear;width:10px;height:10px'></div>",true);
    script_turn();
    const char *b_wider="transition:width 50ms linear;width:20px;height:10px";
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK &&
          os64_html_set_attr(g.page.way.doc,probe_id("b"),"style",b_wider,strlen(b_wider))==OS64_HTML_OK &&
          script_rebuild(),
          "transitions events reversed in a frame: a class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1066);
    check(tr_window_counts().started==3,"transitions events reversed in a frame: the timer's change reversed it");
    /* A layout before the next frame (a script's read, a motion layout)
     * keeps the cancelled record for the step that has not seen it. */
    now_ms=1070;
    check(os64_html_set_attr(g.page.way.doc,probe_id("b"),"title","x",1)==OS64_HTML_OK && script_rebuild(),
          "transitions events reversed in a frame: a layout before the next frame");
    tr_window_pass(1082);
    tr_window_pass(1132);
    tr_window_pass(1148);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitioncancel:width:0.05|"
                     "transitionrun:width:0|transitionstart:width:0|transitionend:width:0.05|"),
          "transitions events reversed in a frame: the cancel at the change, before the new run");
    probe_drop();

    /* A listener that reads layout inside the step (the reset idiom, in
     * #a's transitionend): that layout cancels #b's, which the step never
     * listed, so the step settles nothing (transitions_stepped) and the
     * next frame's step sends #b's cancel, at the time it was cancelled. */
    now_ms=1000;
    probe_page(TR_TWO_PAGE "document.getElementById('a').addEventListener('transitionend',()=>{"
               "var b=document.getElementById('b');b.style.transition='none';b.style.width='100px';"
               "void b.offsetWidth;b.style.transition='';});</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK &&
          os64_html_set_attr(g.page.way.doc,probe_id("b"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events read in a step: two class changes are laid out");
    tr_window_pass(1016);
    tr_window_pass(1116);
    tr_window_pass(1132);
    check(os64_streq(probe_text_of("log"),"-a.run:0|a.start:0|b.run:0|b.start:0|a.end:0.1|b.cancel:0.1|"),
          "transitions events read in a step: the cancel its layout made, at its time, the frame after");
    probe_drop();

    /* A FINISHED RECORD NO STEP HAS LISTED is carried, superseded, until a
     * step lists it, which sends its end before any event of what replaced
     * it (§ 8). A change laid out after its end and before the next
     * frame's step: its end, then the new one's run and start. */
    const char *const tr_kept_log="-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"
                                  "transitionrun:width:0|transitionstart:width:0|";
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events superseded: a class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1100);
    now_ms=1120;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","",0)==OS64_HTML_OK && script_rebuild(),
          "transitions events superseded: another change after its end, before a frame");
    tr_window_pass(1132);
    check(os64_streq(probe_text_of("log"),tr_kept_log),
          "transitions events superseded: its end, then the new one's run and start");
    probe_drop();
    /* Hidden just after its end: its end, and no cancel. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events hidden after the end: a class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1100);
    now_ms=1120;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"style","display:none",12)==OS64_HTML_OK && script_rebuild(),
          "transitions events hidden after the end: the element is no longer rendered");
    tr_window_pass(1132);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"),
          "transitions events hidden after the end: its end and no cancel");
    check(os64_dom_transitions_unlisted(yonder_scripts_binding(g.page.scripts))==0,
          "transitions events hidden after the end: none went from the list unlisted");
    probe_drop();
    /* A covered window: no frame while it ends and is changed again; at
     * the first frame after, its end, then the new one's run and start. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events covered: a class change is laid out");
    tr_window_pass(1016);
    g.covered=true;
    now_ms=1150;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","",0)==OS64_HTML_OK && script_rebuild(),
          "transitions events covered: another change while covered, after its end");
    bool covered_ready=script_turn();
    if(transitions_settle_owed(covered_ready)) transitions_settle();
    g.covered=false;
    tr_window_pass(1216);
    check(os64_streq(probe_text_of("log"),tr_kept_log),
          "transitions events covered: its end, then the new one's run and start");
    check(os64_dom_transitions_unlisted(yonder_scripts_binding(g.page.scripts))==0,
          "transitions events covered: none went from the list unlisted");
    probe_drop();

    /* A requestAnimationFrame callback adds the listener and makes the
     * change (§ 8's seeding): the frame's step ran before it, an animation
     * keeping the steps coming, and the record is made at that frame's
     * time. The next step hears the listener first and sends the record's
     * run and start: it was made after the step listed what it listed. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><div id=c style='width:10px;height:10px'></div>"
               "<p id=log>-</p><script>var L=document.getElementById('log'),a=document.getElementById('a');"
               "document.getElementById('c').animate({opacity:[0,1]},100000);"
               "requestAnimationFrame(()=>{for(const t of ['transitionrun','transitionstart','transitionend'])"
               "a.addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});a.className='off';});"
               "</script>",true);
    script_turn();
    tr_window_pass(1016);
    tr_window_pass(1032);
    tr_window_pass(1048);
    tr_window_pass(1148);
    check(os64_streq(probe_text_of("log"),"-transitionrun:0|transitionstart:0|transitionend:0.1|"),
          "transitions events from a frame's callback: run, start and end, though made at the step's time");
    probe_drop();

    /* A listener that comes after a transition was cancelled unheard: the
     * host settles the record at the next frame, no step being owed, and
     * nothing lays the page out again to drop it, so the step the listener
     * brings lists it settled and takes it where it stands (§ 8's
     * seeding): nothing of it is sent. */
    now_ms=1000;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log'),a=document.getElementById('a');"
               "setTimeout(()=>{for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
               "a.addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});},100);</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events heard late: a class change is laid out");
    tr_window_pass(1016);
    now_ms=1050;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"style","display:none",12)==OS64_HTML_OK && script_rebuild(),
          "transitions events heard late: hidden, unheard");
    for(uint64_t at=1064;at<=1096;at+=16)
        tr_window_pass(at);
    flow_css_transition_t settled={0};
    check(flow_timeline_transition_at(g.page.timeline,0,&settled) && settled.reported,
          "transitions events heard late: cancelled unheard, the record settled and still listed");
    tr_window_pass(1112);
    tr_window_pass(1128);
    check(os64_streq(probe_text_of("log"),"-"),
          "transitions events heard late: a listener after the cancel hears nothing of it");
    probe_drop();

    /* Animations off (§ 6): born finished, and its three events at once. */
    s_animations=false;
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events off: a class change is laid out");
    check(tr_window_width("a")==300,"transitions events off: the end at once");
    tr_window_pass(1016);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"),
          "transitions events off: run, start and end in one frame");
    probe_drop();
    /* Two changes before a frame: each born finished, the first superseded
     * and kept, and both heard whole. */
    now_ms=1000;
    probe_page(TR_EVENTS_PAGE "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events off twice: a class change is laid out");
    now_ms=1005;
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","",0)==OS64_HTML_OK && script_rebuild(),
          "transitions events off twice: and changed back before a frame");
    tr_window_pass(1016);
    check(os64_streq(probe_text_of("log"),"-transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"
                     "transitionrun:width:0|transitionstart:width:0|transitionend:width:0.1|"),
          "transitions events off twice: run, start and end of each");
    probe_drop();
    /* And a listener's read inside the step makes another, born finished,
     * which the step never listed; the listener's next write is laid out
     * by the turn's rendering step before the next frame, and a record
     * settled would go with that layout. Its run, start and end come at
     * the next frame's step. */
    now_ms=1000;
    probe_page(TR_TWO_PAGE "document.getElementById('a').addEventListener('transitionend',()=>{"
               "var b=document.getElementById('b');b.style.width='50px';void b.offsetWidth;b.title='x';});"
               "</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions events off, read in a step: a class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1032);
    check(os64_streq(probe_text_of("log"),"-a.run:0|a.start:0|a.end:0.1|b.run:0|b.start:0|b.end:0.2|"),
          "transitions events off, read in a step: the read's transition is heard whole");
    probe_drop();

    s_animations=was_animations;
}

/* A script's CSSTransition in the window (TRANSITIONS.md § 7, A script's
 * CSSTransition; Chrome t7 g02 and g05): getAnimations hands the running
 * transition as one; a pause holds the element's value where the pause's
 * frame found it; a cancel shows the element's own value at once, starts
 * nothing, and its transitioncancel carries the time it had reached. A
 * timer runs in the pass's turn before its update step, so it reads the
 * timeline as the frame before left it, and the pause takes effect at
 * that pass's step. */
static void transitions_object_cases(void) {
    bool was_animations=s_animations;
    s_animations=true;
    now_ms=1000;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log'),A=document.getElementById('a'),T;"
               "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
               "A.addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});"
               "setTimeout(()=>{const all=A.getAnimations();T=all[0];"
               "L.textContent+=all.length+':'+(T instanceof CSSTransition)+':'+T.transitionProperty+':'+T.playState+':'"
               "+T.currentTime+'|';T.pause();},100);"
               "setTimeout(()=>{L.textContent+=T.playState+':'+T.currentTime+':'+getComputedStyle(A).width+'|';"
               "T.cancel();L.textContent+=T.playState+':'+getComputedStyle(A).width+':'+A.getAnimations().length+'|';},"
               "400);</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions object: a class change is laid out");
    tr_window_pass(1016);
    tr_window_pass(1116);
    check(tr_window_width("a")==120, "transitions object: held where the pause's frame found it");
    tr_window_pass(1216);
    check(tr_window_width("a")==120, "transitions object: held through a frame");
    tr_window_pass(1416);
    check(tr_window_width("a")==300, "transitions object: cancelled, the element's own value");
    tr_window_pass(1432);
    check(os64_streq(probe_text_of("log"),"-transitionrun:0|transitionstart:0|1:true:width:running:0|"
                     "paused:100:120px|idle:300px:0|transitioncancel:0.1|"),
          probe_text_of("log"));
    flow_transition_counts_t c=tr_window_counts();
    check(c.started==1 && c.cancelled==1 && c.live==0, "transitions object: one started, cancelled, nothing more");
    probe_drop();

    /* Paused and sought to its end: the record is held there, which the
     * window hands on, and its end is heard at the full duration. */
    now_ms=1500;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log'),A=document.getElementById('a');"
               "A.addEventListener('transitionend',e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});"
               "setTimeout(()=>{const t=A.getAnimations()[0];t.pause();t.currentTime=1000;},100);</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions object: the sought one's change is laid out");
    tr_window_pass(1516);
    tr_window_pass(1616);
    tr_window_pass(1632);
    tr_window_pass(1648);
    check(os64_streq(probe_text_of("log"),"-transitionend:1|"), probe_text_of("log"));
    probe_drop();

    /* Run back past its end (Chrome t15 s02): sought to 1100 at rate -1
     * (by the timer at 2916, on the timeline as 2884's frame left it), its
     * end is heard at the seek; heading back, it stays, its start is heard
     * as it comes back inside and it is drawn there, and its end again at
     * its start. */
    now_ms=2500;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log'),A=document.getElementById('a');"
               "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
               "A.addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});"
               "setTimeout(()=>{L.textContent='-';const t=A.getAnimations()[0];t.playbackRate=-1;"
               "t.currentTime=1100;},400);</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions object: the one run back's change is laid out");
    tr_window_pass(2516);
    tr_window_pass(2884);
    tr_window_pass(2916);
    tr_window_pass(2932);
    check(tr_window_width("a")==300, "transitions object: sought past its end, its end drawn");
    tr_window_pass(3032);
    tr_window_pass(3184);
    int back=tr_window_width("a");
    check(back>=258 && back<=262, "transitions object: run back inside, drawn there");
    tr_window_pass(4032);
    tr_window_pass(4048);
    check(os64_streq(probe_text_of("log"),"-transitionend:1|transitionstart:1|transitionend:0|"),
          probe_text_of("log"));
    probe_drop();

    /* Run back past its end and cancelled by the script before a frame
     * (Chrome t15 s05): cancelled, not finished, its cancel at 1.1 and no
     * end; the element shows its own value. */
    now_ms=4500;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s linear;width:100px;height:10px}"
               "#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log'),A=document.getElementById('a');"
               "for(const t of ['transitionrun','transitionstart','transitionend','transitioncancel'])"
               "A.addEventListener(t,e=>{L.textContent+=e.type+':'+e.elapsedTime+'|'});"
               "setTimeout(()=>{L.textContent='-';const t=A.getAnimations()[0];t.playbackRate=-1;"
               "t.currentTime=1100;t.cancel();L.textContent+=t.playState+'|';},400);</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions object: the one cancelled run back's change is laid out");
    tr_window_pass(4516);
    tr_window_pass(4884);
    tr_window_pass(4916);
    tr_window_pass(4932);
    tr_window_pass(4948);
    check(tr_window_width("a")==300, "transitions object: cancelled run back, the element's own value");
    check(os64_streq(probe_text_of("log"),"-idle|transitioncancel:1.1|"), probe_text_of("log"));
    c=tr_window_counts();
    check(c.cancelled==1 && c.finished==0 && c.live==0, "transitions object: cancelled run back, counted cancelled");
    probe_drop();

    /* The longest timing function the computed style writes (its y held
     * to GARB_EASING_Y_MAX, its numbers at twenty decimals) is handed on
     * whole: its CSSTransition reads the curve the style has. */
    now_ms=2000;clock_step=0;
    probe_page("<!doctype html><style>body{margin:0}#a{transition:width 1s "
               "cubic-bezier(1.23456e-15,-1e300,1.23456e-15,-1.23456e-15);width:100px;"
               "height:10px}#a.off{width:300px}</style><div id=a></div><p id=log>-</p><script>"
               "var L=document.getElementById('log'),A=document.getElementById('a');"
               "setTimeout(()=>{const t=A.getAnimations()[0];L.textContent+=(t?t.effect.getTiming().easing:'none')+'|'"
               "+getComputedStyle(A).transitionTimingFunction+'|';},100);</script>",true);
    script_turn();
    check(os64_html_set_attr(g.page.way.doc,probe_id("a"),"class","off",3)==OS64_HTML_OK && script_rebuild(),
          "transitions object: the longest curve's change is laid out");
    tr_window_pass(2016);
    tr_window_pass(2116);
    tr_window_pass(2132);
    check(os64_streq(probe_text_of("log"),"-cubic-bezier(0.00000000000000123456, -1000000, 0.00000000000000123456, "
                     "-0.00000000000000123456)|cubic-bezier(0.00000000000000123456, -1000000, "
                     "0.00000000000000123456, -0.00000000000000123456)|"), probe_text_of("log"));
    probe_drop();
    s_animations=was_animations;
}
#undef TR_EVENTS_PAGE
#undef TR_TWO_PAGE
