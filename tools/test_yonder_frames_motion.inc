/* A FRAME'S MOTION (IFRAME.md § F.8): a frame's document animates as a
 * page's does. Its script animations are drawn at its layouts, read
 * through its member (page_script_effects, page_host), and its trees are
 * followed for the member's binding (scripts.c, MemberTrees), so its
 * cluster waits for them and their buried effects are released as they
 * go. Its Web Animations update step runs after the page's, and its
 * document's CSS animations are its frame's timeline (css_animations_of).
 * Pixels are read from view_paint's own surface (stand_in_shot), as the
 * frames' paint cases read them. */

/* A frame filled by one box, `b`, green, under its frame's own script. */
#define FRAMES_MOTION_CHILD(script) \
    "<style>html,body{margin:0}#b{width:200px;height:100px;background:#00ff00}</style><div id=b></div>" \
    "<script>" script "</script>"
/* A script animation holding `b` red for a long while. */
#define FRAMES_MOTION_RED "b.animate([{backgroundColor:'#ff0000'},{backgroundColor:'#ff0000'}],{duration:1000000})"

static void frames_motion_settle(void) {
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
}

/* A frame's script animation drawn, then the frame removed by its parent
 * and the page dropped: the heap it took returned. */
static size_t frames_motion_effects(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_MOTION_CHILD(FRAMES_MOTION_RED));
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint32_t *px=stand_in_shot();
    check(a!=NULL && a->tree!=NULL && frames_px(px,150,100)==0xff0000u,
          "frames motion: a frame's script animation is drawn at its layout, read through its member");
    os64_free(px);
    /* Its tree goes with the frame, which its parent removes: its entry
     * with it, and nothing buried is read after its binding's release. */
    check(frames_js("document.getElementById('a').remove()"),"frames motion: the parent removes the frame");
    frames_motion_settle();
    check(frames_of(&g.page,"a")==NULL,"frames motion: the removed frame's Page is gone");
    frames_load_drop();
    return live-before;
}

/* The frame's document replaced while its tree read the old member's
 * effects and its timeline held the old document's CSS animation: the new
 * document's layout reads the new member's effects alone, and a timeline
 * of its own. */
static size_t frames_motion_navigated(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_MOTION_CHILD(FRAMES_MOTION_RED)
                "<style>@keyframes k{to{margin-left:5px}}#b{animation:k 1000s}</style>");
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,FRAMES_MOTION_CHILD("")
                "<style>@keyframes k{to{margin-left:5px}}#b{animation:k 1000s paused}</style>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    check(frames_of(&g.page,"a")!=NULL && flow_timeline_size(frames_of(&g.page,"a")->timeline)==1,
          "frames motion: a frame's layout builds its CSS animation into its own timeline");
    check(frames_js("document.getElementById('a').src='g.html'"),"frames motion: the parent navigates the frame");
    frames_scripts_settle();
    frames_resources();
    check(frames_of(&g.page,"a")!=NULL && frames_of(&g.page,"a")->way.doc!=NULL &&
          probe_id_in(frames_of(&g.page,"a")->way.doc,"b")!=NULL && frames_of(&g.page,"a")->timeline==NULL,
          "frames motion: a frame's timeline goes with the document it leaves");
    (void)frames_lay_all();
    Page *a=frames_of(&g.page,"a");
    uint32_t *px=stand_in_shot();
    flow_css_animation_t css={0};
    check(a!=NULL && a->tree!=NULL && frames_px(px,150,100)==0x00ff00u && flow_timeline_size(a->timeline)==1 &&
          flow_timeline_at(a->timeline,0,&css) && css.node==probe_id_in(a->way.doc,"b") && css.style_paused,
          "frames motion: a frame's new document is drawn without its old document's animations, its own in its timeline");
    os64_free(px);
    frames_load_drop();
    return live-before;
}

/* A frame's buried effects released as its trees go: the frame is laid
 * out again each round, its tree replacing the last; in the second run of
 * rounds its animation is first given new keyframes, which buries the old
 * (WEB_ANIMATIONS.md § 2). What each buried is freed once no tree laid out
 * before it stands, so those rounds leave the heap as the first run did
 * (a round from the parent's script leaves a little of its own either
 * way). Returns how many blocks the run's rounds left. */
#define FRAMES_MOTION_ROUNDS 16
static size_t frames_motion_buried_rounds(bool bury) {
    char code[512];
    size_t from=live;
    for (int i=1;i<=FRAMES_MOTION_ROUNDS;i++) {
        snprintf(code,sizeof(code),"var w=document.getElementById('a').contentWindow;%sw.document.body.className='r%d'",
                 bury ? "w.anim.effect.setKeyframes([{backgroundColor:'#ff0000',marginLeft:(w.document.body.className"
                        "=='r0'?'1px':'2px')},{backgroundColor:'#ff0000'}]);" : "",i%2);
        check(frames_js(code),"frames motion: the frame laid out again from its parent");
        frames_motion_settle();
    }
    return live-from;
}
static size_t frames_motion_buried(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_MOTION_CHILD("var anim=" FRAMES_MOTION_RED));
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    (void)frames_motion_buried_rounds(true);
    size_t kept=frames_motion_buried_rounds(false), buried=frames_motion_buried_rounds(true);
    Page *a=frames_of(&g.page,"a");
    uint32_t *px=stand_in_shot();
    check(a!=NULL && a->tree!=NULL && frames_px(px,150,100)==0xff0000u && buried==kept,
          "frames motion: a frame's buried effects are released as its trees go");
    if (buried!=kept) printf("  %zu blocks left by burying rounds, %zu by the others\n",buried,kept);
    os64_free(px);
    frames_load_drop();
    return live-before;
}

/* A frame whose trees have all gone holds back none of its page's buried
 * effects: its frame is removed, then the page's own animation is given
 * new keyframes before each of the page's layouts, and those rounds leave
 * the heap as rounds without them do. */
static size_t frames_motion_page_rounds(bool bury) {
    char code[512];
    size_t from=live;
    for (int i=1;i<=FRAMES_MOTION_ROUNDS;i++) {
        snprintf(code,sizeof(code),"%sdocument.body.className='r%d'",
                 bury ? "panim.effect.setKeyframes([{backgroundColor:'#ff0000',marginLeft:(document.body.className"
                        "=='r0'?'1px':'2px')},{backgroundColor:'#ff0000'}]);" : "",i%2);
        check(frames_js(code),"frames motion: the page laid out again");
        frames_motion_settle();
    }
    return live-from;
}
static size_t frames_motion_gone_frame(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_MOTION_CHILD("var anim=" FRAMES_MOTION_RED));
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe><div id=p style=height:10px></div>"
                     "<script>var panim=document.getElementById('p').animate([{backgroundColor:'#ff0000'},"
                     "{backgroundColor:'#ff0000'}],{duration:1000000})</script>","https://fixture.test/page",true);
    frames_motion_settle();
    check(frames_of(&g.page,"a")!=NULL && frames_of(&g.page,"a")->tree!=NULL,"frames motion: the frame laid out");
    check(frames_js("document.getElementById('a').remove()"),"frames motion: the parent removes the frame");
    frames_motion_settle();
    (void)frames_motion_page_rounds(true);
    size_t kept=frames_motion_page_rounds(false), buried=frames_motion_page_rounds(true);
    check(frames_of(&g.page,"a")==NULL && buried==kept,
          "frames motion: a frame whose trees have gone holds back none of its page's buried effects");
    if (buried!=kept) printf("  %zu blocks left by burying rounds, %zu by the others\n",buried,kept);
    frames_load_drop();
    return live-before;
}

/* Passes of the loop in open frames of the display, `ms` apart. */
static void frames_motion_frames(int n, uint64_t ms) {
    for (int i=0;i<n;i++) {
        now_ms+=ms;
        host_frame();
        turns_pass();
        frames_motion_settle();
    }
}

/* A frame's Web Animations and CSS animations advance with the page's: its
 * update step runs after the page's, at the display frame's time, so a
 * script animation's finish and a CSS animation's animationend fire in the
 * frame's realm on time, scrolled out of view as in it; and the frame's
 * document reads its own CSS animations (getAnimations, through the
 * provider its member is given). */
static size_t frames_motion_events(bool scrolled) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
        "<style>html,body{margin:0}@keyframes k{to{margin-left:10px}}#c{animation:k 200ms}</style>"
        "<p id=x>-</p><p id=y>-</p><p id=n>-</p><div id=c>c</div><script>"
        "c.addEventListener('animationend',function(){y.textContent='ended'});"
        "x.animate([{opacity:0},{opacity:1}],200).onfinish=function(){x.textContent='finished'}</script>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe><div style=height:3000px></div>",
                     "https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && a->tree!=NULL,"frames motion: the frame laid out");
    check(frames_js("var d=document.getElementById('a').contentWindow.document;"
                    "d.getElementById('n').textContent=d.getAnimations().length"),
          "frames motion: the parent asks the frame's animations");
    check(os64_streq(frames_text_in(frames_of(&g.page,"a"),"n"),"2"),
          "frames motion: a frame's document sees its CSS animation beside its script animation");
    if (scrolled)
        scroll_to(0,1500);
    frames_motion_frames(4,20);
    check(yonder_scripts_web_animations_next(g.page.scripts)==UINT64_MAX && frame_work_due()<=now_ms,
          "frames motion: a frame's running animations ask for the display's frames, the page's asking none");
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"-") && os64_streq(frames_text_in(a,"y"),"-"),
          "frames motion: before their end, a frame's animations have sent nothing");
    frames_motion_frames(12,20);
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_text_in(a,"x"),"finished"),
          scrolled ? "frames motion: a frame's script animation finishes on time scrolled out of view"
                   : "frames motion: a frame's script animation finishes on time, in its own realm");
    check(a!=NULL && os64_streq(frames_text_in(a,"y"),"ended"),
          scrolled ? "frames motion: a frame's CSS animation sends animationend on time scrolled out of view"
                   : "frames motion: a frame's CSS animation sends animationend on time");
    if (a!=NULL && (!os64_streq(frames_text_in(a,"x"),"finished") || !os64_streq(frames_text_in(a,"y"),"ended")))
        printf("  x %s, y %s\n",frames_text_in(a,"x"),frames_text_in(a,"y"));
    scroll_to(0,0);
    frames_load_drop();
    return live-before;
}
/* THE MOVING LIST (Page.frames_moving): a frame whose layout leaves motion
 * to show is on its root's list, a still one is not; the list moves with
 * the root's frames when the root changes slots (page_move), the frame
 * still naming the root it is under; a frame navigated to a still
 * document, and one removed, leave it. */
static size_t frames_motion_list(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                "<style>@keyframes k{to{margin-left:5px}}#b{animation:k 1s infinite}</style><div id=b>b</div>");
    fake_answer(NULL,"https://fixture.test/s.html",200,html_type,"<div id=b>still</div>");
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<div id=b>still too</div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>"
                     "<iframe id=s src=s.html style=top:200px></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a"), *s=frames_of(&g.page,"s");
    check(a!=NULL && s!=NULL && a->tree!=NULL && s->tree!=NULL && g.page.frames_moving==a && a->moving &&
          a->moving_next==NULL && !s->moving,
          "frames motion: a frame with motion to show is on its root's list, a still one is not");
    Page held;
    page_move(&held,&g.page);
    bool moved=held.frames_moving==a && g.page.frames_moving==NULL && a->parent==&held;
    page_move(&g.page,&held);
    check(moved && g.page.frames_moving==a && a->parent==&g.page && held.frames_moving==NULL,
          "frames motion: the list moves with the root's frames between slots");
    check(frames_js("document.getElementById('a').src='g.html'"),"frames motion: the parent navigates the frame");
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->tree!=NULL && !a->moving && g.page.frames_moving==NULL,
          "frames motion: a frame navigated to a still document leaves the list");
    check(frames_js("document.getElementById('a').src='f.html'"),"frames motion: the parent navigates it back");
    frames_motion_settle();
    check(frames_of(&g.page,"a")!=NULL && g.page.frames_moving==frames_of(&g.page,"a"),
          "frames motion: back to a moving document, it joins again");
    check(frames_js("document.getElementById('a').remove()"),"frames motion: the parent removes the frame");
    frames_motion_settle();
    check(frames_of(&g.page,"a")==NULL && g.page.frames_moving==NULL,
          "frames motion: a removed frame leaves the list");
    frames_load_drop();
    return live-before;
}

static size_t frames_motion_events_shown(void) { return frames_motion_events(false); }
static size_t frames_motion_events_scrolled(void) { return frames_motion_events(true); }

static void frames_motion_cases(void) {
    if (!s_frames_switch) {
        /* Frames off: no Page, no member, nothing of it drawn. */
        fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
                    FRAMES_MOTION_CHILD(FRAMES_MOTION_RED));
        frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
        frames_motion_settle();
        check(g.page.first_child==NULL,"frames motion (frames off): no frame");
        frames_load_drop();
        return;
    }
    frames_budget(false);
    static size_t (*const cases[])(void)={frames_motion_effects,frames_motion_navigated,frames_motion_buried,
        frames_motion_gone_frame,frames_motion_events_shown,frames_motion_events_scrolled,frames_motion_list};
    static const char *const names[]={"frames motion: the effects' drop returns the heap",
        "frames motion: the navigated frame's drop returns the heap",
        "frames motion: the buried effects' drop returns the heap",
        "frames motion: the gone frame's drop returns the heap",
        "frames motion: the events' drop returns the heap",
        "frames motion: the scrolled events' drop returns the heap",
        "frames motion: the moving list's drop returns the heap"};
    /* Each run twice: the second returns the heap (the first may make what
     * the program keeps once made). */
    for (size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        (void)cases[i]();
        size_t left=cases[i]();
        check(left==0,names[i]);
        if (left!=0) printf("  left %zu\n",left);
    }
}
