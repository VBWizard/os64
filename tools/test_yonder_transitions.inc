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
