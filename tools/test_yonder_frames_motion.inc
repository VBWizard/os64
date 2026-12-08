/* A FRAME'S MOTION (IFRAME.md § F.8): a frame's document animates as a
 * page's does. Its script animations are drawn at its layouts, read
 * through its member (page_script_effects, page_host), and its trees are
 * followed for the member's binding (scripts.c, MemberTrees), so its
 * cluster waits for them and their buried effects are released as they
 * go. Its Web Animations update step runs after the page's, and its
 * document's CSS animations are its frame's timeline (css_animations_of).
 * A frame whose layout leaves motion to show is on its root's moving list,
 * and while it can be seen its animations tick, or ask for its layout, in
 * the display's frames, held to the page's cost rule and a budget for the
 * frames' ticks (frames_motion). Pixels are read from view_paint's own
 * surface (stand_in_shot), as the frames' paint cases read them. */

/* A frame filled by one box, `b`, green, under its frame's own script. */
#define FRAMES_MOTION_CHILD(script) \
    "<style>html,body{margin:0}#b{width:200px;height:100px;background:#00ff00}</style><div id=b></div>" \
    "<script>" script "</script>"
/* A script animation holding `b` red for a long while. */
#define FRAMES_MOTION_RED "b.animate([{backgroundColor:'#ff0000'},{backgroundColor:'#ff0000'}],{duration:1000000})"

/* Settled, and painted as the window loop paints: the work before a paint
 * first (ticks_before_paint), which judges a frame new to the list and
 * brings it to now. */
static void frames_motion_settle(void) {
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    ticks_before_paint();
}
static uint64_t frames_motion_start(const Page *c);
static void frames_motion_one(uint64_t at, int64_t paint_us);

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

/* A tree of the member's that its entry found no memory for, standing
 * while the member's later trees are laid out and go: nothing the binding
 * buried is released while the member lives (member_marks' `refused_in`),
 * since that tree may still read it. `fake_tree` stands for it (a tree of
 * the member's that outlives the frame's later layouts, as its measured
 * layout may), and `cut` fails the cut-th allocation from its making through
 * the frame's first layout: 1 is the entry's, 0 none. Whether the frame is
 * laid out after rounds that bury, and drawn when `held` is asked for (a
 * refused allocation may cost a frame a sheet, which nothing here mends);
 * whether those rounds held everything they buried (`held`; NULL: one
 * round that buries, nothing measured); how many allocations the making
 * and the first layout asked for; and the blocks live once the frame is
 * removed with its page still shown (`removed`, when asked). */
static char frames_motion_fake_tree[1];
static bool frames_motion_refused_entry(size_t cut, bool *held, size_t *span, size_t *removed) {
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_MOTION_CHILD("var anim=" FRAMES_MOTION_RED));
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    frames_resources();
    Page *a=frames_of(&g.page,"a");
    yonder_scripts_t *m=a!=NULL && a->tree==NULL ? page_host(a) : NULL;
    *span=0;
    if (m==NULL) {
        frames_load_drop();
        return false;
    }
    size_t from=attempts;
    fail_at=attempts+cut;
    yonder_scripts_tree_made(m,frames_motion_fake_tree);
    (void)frames_lay_all();
    fail_at=0;
    *span=attempts-from;
    frames_motion_settle();
    if (held!=NULL) {
        size_t kept=frames_motion_buried_rounds(false), buried=frames_motion_buried_rounds(true);
        *held=buried>kept;
    } else {
        (void)frames_js("var w=document.getElementById('a').contentWindow;w.anim.effect.setKeyframes("
                        "[{backgroundColor:'#ff0000',marginLeft:'1px'},{backgroundColor:'#ff0000'}]);"
                        "w.document.body.className='r1'");
        frames_motion_settle();
    }
    a=frames_of(&g.page,"a");
    uint32_t *px=stand_in_shot();
    bool drawn=a!=NULL && a->tree!=NULL && (held==NULL || frames_px(px,150,100)==0xff0000u);
    if (!drawn)
        printf("  cut %zu: frame %s, tree %s, refused %d, pixel %06x\n",cut,a!=NULL ? "kept" : "gone",
               a!=NULL && a->tree!=NULL ? "laid" : "none",a!=NULL && a->frame_judged.refused,frames_px(px,150,100));
    os64_free(px);
    /* The tree it stands for goes before its frame, as a frame's trees do. */
    yonder_scripts_tree_gone(frames_motion_fake_tree);
    if (removed!=NULL) {
        check(frames_js("document.getElementById('a').remove()"),"frames motion: the frame removed");
        frames_motion_settle();
        *removed=live;
    }
    frames_load_drop();
    return drawn;
}
static void frames_motion_refused_entries(void) {
    bool held=false;
    size_t span=0, before=live, plain=0, refused=0;
    /* cut 0 refuses nothing: the same rounds with the entry made, which
     * follows the standing tree and so holds as much. */
    check(frames_motion_refused_entry(0,&held,&span,&plain) && held,
          "frames motion: a member's standing tree holds what the binding buries past its later trees");
    check(frames_motion_refused_entry(1,&held,&span,&refused) && held,
          "frames motion: a member's tree with no entry holds what the binding buries past the member's later trees");
    check(refused==plain,"frames motion: what a member held for a tree with no entry goes when the member is freed");
    if (refused!=plain) printf("  %zu blocks with the entry refused, %zu with it made\n",refused,plain);
    check(live==before,"frames motion: and its cluster goes with its page");
    if (live!=before) printf("  left %zu\n",live-before);
    /* Every allocation from the fake tree's making through the frame's
     * first layout refused in turn: the frame is laid out after the burying
     * rounds each time, and ASan reads nothing freed. */
    bool all=true;
    size_t cut=1;
    for (; cut<4000; cut++) {
        if (!frames_motion_refused_entry(cut,NULL,&span,NULL)) {
            all=false;
            break;
        }
        if (span<cut) break;
    }
    check(all && cut<4000,"frames motion: every allocation of a frame's first layout with effects refused in turn, it is laid out after");
    if (cut>=4000) printf("  the sweep stopped at %zu cuts\n",cut);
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
    uint64_t owed=s_frames_motion_owed, start=frames_motion_start(a);
    frames_motion_one(start+500,0);
    check(start!=0 && s_frames_motion_owed==owed+1 && a->motion.layout.had,
          "frames motion: moved between slots and back, the frame's animations still move");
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

/* A frame's ticking animation (a transform of `b`, 100px a second) and one
 * for its layouts (a margin of `b`, likewise). */
#define FRAMES_MOTION_GO "<style>@keyframes go{to{transform:translateX(100px)}}#b{animation:go 1s linear infinite}</style>"
#define FRAMES_MOTION_SLIDE "<style>@keyframes go{to{margin-left:100px}}#b{animation:go 1s linear infinite}</style>"
#define FRAMES_MOTION_MOVING(n) "<iframe id=" n " src=go.html></iframe>"

/* The time a frame's first CSS animation started, on the window's clock. */
static uint64_t frames_motion_start(const Page *c) {
    flow_css_animation_t css={0};
    return c!=NULL && flow_timeline_at(c->timeline,0,&css) ? (uint64_t)css.clock.start_ms : 0;
}
/* One display frame at `at`: the frame answered, its motion run, the work
 * before its paint done, its paint ended `paint_us` later. */
static void frames_motion_one(uint64_t at, int64_t paint_us) {
    now_ms=at;
    host_frame();
    motion_tick();
    (void)frames_lay_all();
    ticks_before_paint();
    clock_us+=paint_us;
    motion_painted();
    frame_close();
}

/* THE FRAME'S TICK: a frame's ticking animation moves in an open frame of
 * the display, at the frame's time, marking where it shows in the page on
 * screen and nothing outside the frame; the paint's time is charged to the
 * frame's tick and not to a page that did not move; the clock is read once
 * for it. Its place is judged once and not again while nothing moves
 * around it. */
static size_t frames_motion_ticks(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0 && frames_motion_next()!=YONDER_NEVER &&
          frame_work_due()!=YONDER_NEVER && motion_next()==YONDER_NEVER && tick_next()==YONDER_NEVER,
          "frames motion: a frame's ticking animation asks for the display's frames, the page's own asking none");
    uint64_t ticked=s_frames_ticked, places=s_frames_places, now_was;
    g.ui.any_dirty=false;
    micros_hook=frames_micros_count; frames_micros_reads=0;
    now_ms=start+500;
    host_frame();
    now_was=now_reads;
    motion_tick();
    unsigned reads=frames_micros_reads;
    uint64_t now_used=now_reads-now_was;
    micros_hook=NULL;
    os64_gui_rect_t d=g.ui.dirty;
    check(s_frames_ticked==ticked+1 && a->motion.tick.painting && a->motion.tick.began==start+500 &&
          !g.page.motion.tick.had && !g.page.motion.layout.had,
          "frames motion: a frame's tick runs in the display's frame, the page beside it untouched");
    check(g.ui.any_dirty && d.x>=104 && d.y>=54 && d.x+d.w<=304 && d.y+d.h<=154,
          "frames motion: a frame's tick marks where it shows in the page on screen, inside the frame");
    check(reads==1 && now_used==1,"frames motion: one frame's tick reads the clock once, beside the page's one read");
    if (reads!=1 || now_used!=1) printf("  micros %u, window clock %lu\n",reads,(unsigned long)now_used);
    clock_us+=3000;
    motion_painted();
    check(!a->motion.tick.painting && a->motion.tick.us==3000 && !g.page.motion.tick.had,
          "frames motion: the paint is charged to the frame that ticked, and not to the page that did not");
    uint32_t *px=stand_in_shot();
    check(frames_px(px,120,100)!=0x00ff00u && frames_px(px,200,100)==0x00ff00u,
          "frames motion: the frame's animation is drawn where its tick moved it");
    os64_free(px);
    frame_close();
    /* Steady, with nothing moving around it: its place is not judged again. */
    for (int i=1;i<=5;i++)
        frames_motion_one(start+500+i*40,1000);
    check(s_frames_ticked==ticked+6 && s_frames_places==places,
          "frames motion: a steady frame's place, judged before its first tick, is not judged again at its ticks");
    if (s_frames_places!=places) printf("  places judged %lu\n",(unsigned long)(s_frames_places-places));
    /* Off the list with its paint to come, it owes its animations nothing:
     * back on it, it ticks again. */
    now_ms=start+800;
    host_frame();
    motion_tick();
    bool painting=a->motion.tick.painting;
    frame_moving_set(a,false);
    check(painting && !a->moving && !a->motion.tick.painting,
          "frames motion: a frame leaving the list with its paint to come ends that frame");
    frame_moving_set(a,true);
    frame_close();
    /* Back on it, it is judged afresh, comes in, is brought to now before
     * that display frame's paint, and ticks in the next. */
    frames_motion_one(start+840,0);
    bool caught=s_frames_ticked==ticked+7;
    frames_motion_one(start+880,0);
    check(caught && s_frames_ticked==ticked+8,"frames motion: back on the list, the frame comes in and ticks again");
    frames_load_drop();
    return live-before;
}

/* A tick its lists find no room for is a layout instead, asked of the
 * frames' walk, which with its paint is the tick's frame. */
static size_t frames_motion_refused(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), owed=s_frames_motion_owed, laid=s_frames_laid, ticked=s_frames_ticked;
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame moves");
    tick_refuse=true;
    now_ms=start+500;
    host_frame();
    motion_tick();
    tick_refuse=false;
    (void)frames_lay_all();
    check(s_frames_ticked==ticked && s_frames_motion_owed==owed+1 && s_frames_laid==laid+1 &&
          a->motion.tick.had && a->motion.tick.painting && a->motion.tick.began==start+500 && !a->motion.layout.had,
          "frames motion: a frame's tick not taken lays it out instead, which is the tick's frame");
    clock_us+=1000;
    motion_painted();
    frame_close();
    uint32_t *px=stand_in_shot();
    check(!a->motion.tick.painting && frames_px(px,120,100)!=0x00ff00u && frames_px(px,200,100)==0x00ff00u,
          "frames motion: the layout standing in for the tick draws the animation at the frame's time");
    os64_free(px);
    frames_load_drop();
    return live-before;
}

/* A frame holding a frame inside the box its animation moves: its ticks
 * move what lies inside it, as a box that moved does (s_ticks_moved). */
static size_t frames_motion_nested(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,
                "<style>html,body{margin:0}iframe{width:50px;height:30px;border:0}</style>" FRAMES_MOTION_GO
                "<div id=b><iframe src=in.html></iframe></div>");
    fake_answer(NULL,"https://fixture.test/in.html",200,html_type,"<p>in</p>");
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), ticked=s_frames_ticked, moves=s_ticks_moved;
    check(a!=NULL && a->moving && a->first_child!=NULL && start!=0,
          "frames motion: a moving frame holds a frame");
    frames_motion_one(start+500,0);
    check(s_frames_ticked==ticked+1 && s_ticks_moved==moves+1,
          "frames motion: a frame's tick that moves boxes moves what lies inside it");
    frames_load_drop();
    return live-before;
}

/* A small box moving in a frame: its tick marks the box's old and new
 * places, not the frame. */
static size_t frames_motion_part(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,
                "<style>html,body{margin:0}#b{width:20px;height:20px;background:#00ff00}</style><div id=b></div>"
                FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0,"frames motion: the small box's frame moves");
    frames_motion_one(start+400,0);
    g.ui.any_dirty=false;
    now_ms=start+440;
    host_frame();
    motion_tick();
    os64_gui_rect_t d=g.ui.dirty;
    frame_close();
    check(g.ui.any_dirty && d.w<=40 && d.h<=24 && d.x>=104 && d.y>=54,
          "frames motion: a small box's tick marks its places in the frame, not the frame");
    if (d.w>40 || d.h>24) printf("  marked %d,%d %dx%d\n",d.x,d.y,d.w,d.h);
    frames_load_drop();
    return live-before;
}

/* A frame's animation for its layouts asks the frames' walk for a layout
 * in the display's frame, its frame of the layouts' half, and its paint
 * ends that frame. */
static size_t frames_motion_layouts(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), owed=s_frames_motion_owed, laid=s_frames_laid;
    check(a!=NULL && a->moving && start!=0,"frames motion: a frame with an animation for its layouts moves");
    now_ms=start+500;
    host_frame();
    motion_tick();
    check(a->motion_owed && s_frames_motion_owed==owed+1 && frames_motion_next()==YONDER_NEVER,
          "frames motion: a frame's layout for its animations is asked of the walk, and nothing more while it waits");
    (void)frames_lay_all();
    check(!a->motion_owed && s_frames_laid==laid+1 && a->motion.layout.had && a->motion.layout.painting &&
          a->motion.layout.began==start+500,
          "frames motion: the walk lays the frame out for its animations, the layouts' frame begun in the display's");
    clock_us+=2000;
    motion_painted();
    frame_close();
    uint32_t *px=stand_in_shot();
    check(!a->motion.layout.painting && a->motion.layout.us>=2000 &&
          frames_px(px,120,100)!=0x00ff00u && frames_px(px,200,100)==0x00ff00u,
          "frames motion: the frame is drawn at its layout, and the paint ends its frame");
    os64_free(px);
    frames_load_drop();
    return live-before;
}

/* Three moving frames: one clock read before their ticks and one after
 * each tick with another after it; and the budget: once their ticks have
 * taken FRAMES_TICK_BUDGET_MS, the rest wait for the next display frame,
 * which begins with the first put off, so each is ticked in its turn. */
static size_t frames_motion_three(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT "<style>#b{top:200px}#c{top:350px}</style>"
                     FRAMES_MOTION_MOVING("a") FRAMES_MOTION_MOVING("b") FRAMES_MOTION_MOVING("c"),
                     "https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a"), *b=frames_of(&g.page,"b"), *c=frames_of(&g.page,"c");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && b!=NULL && c!=NULL && a->moving && b->moving && c->moving && start!=0,
          "frames motion: three moving frames are on the list");
    uint64_t ticked=s_frames_ticked;
    micros_hook=frames_micros_count; frames_micros_reads=0;
    now_ms=start+500;
    host_frame();
    motion_tick();
    unsigned reads=frames_micros_reads;
    micros_hook=NULL;
    check(s_frames_ticked==ticked+3 && reads==3,
          "frames motion: three frames' ticks read the clock before the first and after each but the last");
    if (reads!=3) printf("  micros %u\n",reads);
    clock_us+=1000;
    motion_painted();
    frame_close();
    /* Each read now finds 5 ms gone: one tick a display frame. */
    Page *first=g.page.frames_moving, *second=first->moving_next, *third=second->moving_next;
    uint64_t put_off=s_frames_ticks_put_off;
    clock_step=5000;
    frames_motion_one(start+600,0);
    bool one=s_frames_ticked==ticked+4 && s_frames_ticks_put_off==put_off+1 && g.page.frames_moving==second;
    frames_motion_one(start+700,0);
    bool two=s_frames_ticked==ticked+5 && g.page.frames_moving==third;
    frames_motion_one(start+800,0);
    clock_step=0;
    check(one && two && s_frames_ticked==ticked+6 && g.page.frames_moving==first &&
          first->motion.tick.began==start+600 && second->motion.tick.began==start+700 &&
          third->motion.tick.began==start+800,
          "frames motion: past the budget, the rest wait, and the next display frame begins with them");
    frames_load_drop();
    return live-before;
}

/* A frame scrolled out of view is not ticked and asks for no frame; back
 * in view, it is brought to now before the paint. */
static size_t frames_motion_hidden(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a") "<div style=height:3000px></div>",
                     "https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame moves");
    frames_motion_one(start+1250,0);
    uint64_t ticked=s_frames_ticked;
    scroll_to(0,1500);
    check(!frame_place(a) && frames_motion_next()==YONDER_NEVER,
          "frames motion: a frame scrolled out of view asks for no display frame");
    g.ui.any_dirty=false;
    frames_motion_one(start+1500,0);
    frames_motion_one(start+1600,0);
    check(s_frames_ticked==ticked && !g.ui.any_dirty,
          "frames motion: a frame out of view is not ticked and marks nothing");
    /* Back in view by a scroll whose paint takes longer than the cost
     * rule allows: not the frame's animations' frame. */
    scroll_to(0,0);
    frames_motion_one(start+1750,(int64_t)(MOTION_COST_MS+50)*1000);
    uint32_t *px=stand_in_shot();
    check(s_frames_ticked==ticked && a->motion.tick.began==start+1250 && ticks_run(a) &&
          frames_px(px,164,100)!=0x00ff00u && frames_px(px,200,100)==0x00ff00u,
          "frames motion: back in view, a frame's animation is brought to now before the paint, which is not its frame");
    os64_free(px);
    frames_motion_one(start+1790,1000);
    check(s_frames_ticked==ticked+1 && a->motion.tick.us==1000,
          "frames motion: in view again, the frame ticks in the next display frame");
    frames_load_drop();
    return live-before;
}

/* A frame's tick that, with its paint, costs more than MOTION_COST_MS is
 * its ticks' last: the page's record names the frame, the status row stays
 * the page's, and the page, which did not move, is charged nothing. */
static size_t frames_motion_over(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame moves");
    frames_motion_one(start+500,(int64_t)(MOTION_COST_MS+50)*1000);
    (void)motion_pause_said();
    static char record[16384];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    check(!ticks_run(a) && tick_next_of(a)==YONDER_NEVER && frames_motion_next()==YONDER_NEVER &&
          strstr(record,"animations in frame https://fixture.test/go.html: paused: a tick's frame took")!=NULL,
          "frames motion: a frame's tick over the cost rule stops its ticks, said on the page's record");
    check(!g.page.motion.tick.had && g.motion_pause[0]=='\0',
          "frames motion: the page that did not move is charged nothing, and its status row says nothing");
    frames_load_drop();
    return live-before;
}

/* A root animation that moves a box each tick, beside a moving frame: each
 * of its ticks moves the place stamp, so the frame's place is judged once
 * a display frame (the DEBTS row on a root animation beside moving
 * frames). Also the host time of one judgement. */
static size_t frames_motion_root_moves(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT "<style>@keyframes r{to{transform:translateX(50px)}}"
                     "#r{width:10px;height:10px;margin-top:300px;background:#fff;animation:r 1s linear infinite}</style>"
                     FRAMES_MOTION_MOVING("a") "<div id=r></div>","https://fixture.test/page",true);
    relayout(true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), ticked=s_frames_ticked;
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame moves beside the page's animation");
    frames_motion_one(start+500,0);
    uint64_t places=s_frames_places;
    for (int i=1;i<=4;i++)
        frames_motion_one(start+500+i*40,0);
    check(s_frames_ticked==ticked+5 && s_frames_places==places+4,
          "frames motion: a page animation that moves boxes has the moving frame's place judged each display frame");
    if (s_frames_places!=places+4) printf("  places judged %lu\n",(unsigned long)(s_frames_places-places));
    struct timespec t0,t1;
    clock_gettime(CLOCK_MONOTONIC,&t0);
    for (int i=0;i<1000;i++) { s_scrolls_moved++; (void)frame_place(a); }
    clock_gettime(CLOCK_MONOTONIC,&t1);
    printf("frames motion: a moving frame's place judged again, one level: %.0f ns (host)\n",
           ((t1.tv_sec-t0.tv_sec)*1e9+(t1.tv_nsec-t0.tv_nsec))/1000.0);
    frames_load_drop();
    return live-before;
}

/* A steady display frame with the page and a frame each ticking a group
 * (an opacity animation): neither tick allocates, since the bounds of
 * every group a tick marks are worked in its tree's own storage. */
#define FRAMES_MOTION_FADE "<style>@keyframes go{from{opacity:.5}to{opacity:.4}}#b{animation:go 1s linear infinite}</style>"
static size_t frames_motion_steady(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/fade.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_FADE);
    frames_load_page(FRAMES_PAINT_PARENT "<style>@keyframes r{from{opacity:.5}to{opacity:.4}}"
                     "#r{width:10px;height:10px;margin-top:300px;background:#fff;animation:r 1s linear infinite}</style>"
                     "<iframe id=a src=fade.html></iframe><div id=r></div>","https://fixture.test/page",true);
    relayout(true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), ticked=s_frames_ticked;
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame's group ticks beside the page's");
    frames_motion_one(start+500,0);
    size_t asked=attempts;
    for (int i=1;i<=4;i++)
        frames_motion_one(start+500+i*40,0);
    asked=attempts-asked;
    check(s_frames_ticked==ticked+5 && g.page.motion.tick.had,"frames motion: the page and the frame tick in each display frame");
    check(asked==0,"frames motion: a steady tick of a page's group and a frame's allocates nothing");
    if (asked!=0) printf("  %zu allocations in four display frames\n",asked);
    frames_load_drop();
    return live-before;
}

/* THE SETTINGS A FRAME'S LAYOUT WAS MADE UNDER: Run animations turned off
 * lays the frame out again with no timeline, so it leaves the moving list
 * and shows its element where its rules put it; turned on, it moves
 * again. Positioning off, dark pages and reduce motion, each turned on and
 * off, lay it out again too. */
static size_t frames_motion_settings(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame moves with animations running");
    frames_motion_one(start+500,0);
    uint32_t *px=stand_in_shot();
    bool moved=frames_px(px,120,100)!=0x00ff00u;
    os64_free(px);
    motion_use(false,s_reduce_motion);
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    px=stand_in_shot();
    check(moved && a!=NULL && !a->moving && frames_px(px,120,100)==0x00ff00u,
          "frames motion: Run animations off lays a moving frame out again, still, at its rules' styles");
    os64_free(px);
    motion_use(true,s_reduce_motion);
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->moving,"frames motion: Run animations on lays a frame out again with its animations");
    /* Each of the other settings, on and back off: the frame laid out again
     * each time, under the settings now. */
    static const char *const said[]={"positioning","dark pages","reduce motion"};
    for (int k=0;k<3;k++)
        for (int on=1;on>=0;on--) {
            uint64_t given=a!=NULL ? a->tree_given : 0;
            if (k==0) toggle_positioning();
            else if (k==1) dark_use(on!=0);
            else motion_use(s_animations,on!=0);
            frames_motion_settle();
            char what[96];
            snprintf(what,sizeof(what),"frames motion: %s turned %s lays a frame out again",said[k],on ? "on" : "off");
            check(a!=NULL && a->tree_given!=given && a->laid_settings==layout_settings_now(),what);
        }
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
        frames_motion_gone_frame,frames_motion_events_shown,frames_motion_events_scrolled,frames_motion_list,
        frames_motion_ticks,frames_motion_layouts,frames_motion_three,frames_motion_hidden,frames_motion_over,
        frames_motion_root_moves,frames_motion_refused,frames_motion_nested,frames_motion_part,
        frames_motion_steady,frames_motion_settings};
    static const char *const names[]={"frames motion: the effects' drop returns the heap",
        "frames motion: the navigated frame's drop returns the heap",
        "frames motion: the buried effects' drop returns the heap",
        "frames motion: the gone frame's drop returns the heap",
        "frames motion: the events' drop returns the heap",
        "frames motion: the scrolled events' drop returns the heap",
        "frames motion: the moving list's drop returns the heap",
        "frames motion: the ticks' drop returns the heap",
        "frames motion: the layouts' drop returns the heap",
        "frames motion: the three frames' drop returns the heap",
        "frames motion: the hidden frame's drop returns the heap",
        "frames motion: the paused frame's drop returns the heap",
        "frames motion: the page's moving boxes' drop returns the heap",
        "frames motion: the refused tick's drop returns the heap",
        "frames motion: the nested frame's drop returns the heap",
        "frames motion: the small box's drop returns the heap",
        "frames motion: the steady groups' drop returns the heap",
        "frames motion: the settings' drop returns the heap"};
    /* Each run twice: the second returns the heap (the first may make what
     * the program keeps once made). */
    for (size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        (void)cases[i]();
        size_t left=cases[i]();
        check(left==0,names[i]);
        if (left!=0) printf("  left %zu\n",left);
    }
    frames_motion_refused_entries();
}
