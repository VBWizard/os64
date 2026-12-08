/* A FRAME'S MOTION (IFRAME.md § F.8): a frame's document animates as a
 * page's does. Its script animations are drawn at its layouts, read
 * through its member (page_script_effects, page_host), and its trees are
 * followed for the member's binding (scripts.c, MemberTrees), so its
 * cluster waits for them and their buried effects are released as they
 * go. Pixels are read from view_paint's own surface (stand_in_shot), as
 * the frames' paint cases read them. */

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
 * effects: the new document's layout reads the new member's alone. */
static size_t frames_motion_navigated(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_MOTION_CHILD(FRAMES_MOTION_RED));
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,FRAMES_MOTION_CHILD(""));
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    check(frames_js("document.getElementById('a').src='g.html'"),"frames motion: the parent navigates the frame");
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint32_t *px=stand_in_shot();
    check(a!=NULL && a->tree!=NULL && frames_px(px,150,100)==0x00ff00u,
          "frames motion: a frame's new document is drawn without its old document's animations");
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
        frames_motion_gone_frame};
    static const char *const names[]={"frames motion: the effects' drop returns the heap",
        "frames motion: the navigated frame's drop returns the heap",
        "frames motion: the buried effects' drop returns the heap",
        "frames motion: the gone frame's drop returns the heap"};
    /* Each run twice: the second returns the heap (the first may make what
     * the program keeps once made). */
    for (size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        (void)cases[i]();
        size_t left=cases[i]();
        check(left==0,names[i]);
        if (left!=0) printf("  left %zu\n",left);
    }
}
