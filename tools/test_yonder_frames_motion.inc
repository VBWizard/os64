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
    check(frames_of(&g.page,"a")!=NULL && flow_timeline_size(frames_of(&g.page,"a")->timeline)==1 &&
          frames_of(&g.page,"a")->laid_ticks!=0,
          "frames motion: a frame's layout builds its CSS animation into its own timeline, and its time is kept");
    check(frames_js("document.getElementById('a').src='g.html'"),"frames motion: the parent navigates the frame");
    frames_scripts_settle();
    frames_resources();
    check(frames_of(&g.page,"a")!=NULL && frames_of(&g.page,"a")->way.doc!=NULL &&
          probe_id_in(frames_of(&g.page,"a")->way.doc,"b")!=NULL && frames_of(&g.page,"a")->timeline==NULL,
          "frames motion: a frame's timeline goes with the document it leaves");
    check(frames_of(&g.page,"a")!=NULL && frames_of(&g.page,"a")->laid_ticks==0 &&
          frames_of(&g.page,"a")->least_ticks==0,
          "frames motion: and so do its layouts' times");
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
 * the frame's first layout: 1 is the entry's, 0 none. A cut must be met
 * unless `sweeping`, where the cut past the last allocation is the sweep's
 * end (cut_end; *span says which it was). Whether the frame is
 * laid out after rounds that bury, and drawn when `held` is asked for (a
 * refused allocation may cost a frame a sheet, which nothing here mends);
 * whether those rounds held everything they buried (`held`; NULL: one
 * round that buries, nothing measured); how many allocations the making
 * and the first layout asked for; and the blocks live once the frame is
 * removed with its page still shown (`removed`, when asked). */
static char frames_motion_fake_tree[1];
static bool frames_motion_refused_entry(size_t cut, bool sweeping, bool *held, size_t *span, size_t *removed) {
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
    if (cut!=0) cut_arm(&engine_cut,attempts+cut);
    yonder_scripts_tree_made(m,frames_motion_fake_tree);
    (void)frames_lay_all();
    if (sweeping) (void)cut_end(&engine_cut);
    else cut_disarm(&engine_cut);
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
    check(frames_motion_refused_entry(0,false,&held,&span,&plain) && held,
          "frames motion: a member's standing tree holds what the binding buries past its later trees");
    check(frames_motion_refused_entry(1,false,&held,&span,&refused) && held,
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
        if (!frames_motion_refused_entry(cut,true,NULL,&span,NULL)) {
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
 * the heap as rounds without them do. What the cascade retains between its
 * renewals rises and falls with where a renewal lands, and rounds that
 * bury renew it sooner, so the heap is read at renewals: the rounds run
 * until the cascade has been renewed twice, and what stayed between the two
 * is the rounds' own, counted with the rounds it took. */
typedef struct { size_t blocks; int rounds; } frames_motion_rounds_t;
static frames_motion_rounds_t frames_motion_page_rounds(bool bury) {
    char code[512];
    size_t floor=0;
    int renewed=0, at=0;
    uint64_t generation=garb_cascade_generation(g.page.cascade);
    for (int i=1;renewed<2 && i<=FRAMES_MOTION_ROUNDS*4;i++) {
        snprintf(code,sizeof(code),"%sdocument.body.className='r%d'",
                 bury ? "panim.effect.setKeyframes([{backgroundColor:'#ff0000',marginLeft:(document.body.className"
                        "=='r0'?'1px':'2px')},{backgroundColor:'#ff0000'}]);" : "",i%2);
        check(frames_js(code),"frames motion: the page laid out again");
        frames_motion_settle();
        if (garb_cascade_generation(g.page.cascade)==generation) continue;
        generation=garb_cascade_generation(g.page.cascade);
        if (renewed++==0) floor=live, at=i;
        else return (frames_motion_rounds_t){live-floor,i-at};
    }
    check(false,"frames motion: the rounds renewed the page's cascade twice");
    return (frames_motion_rounds_t){0,0};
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
    frames_motion_rounds_t kept=frames_motion_page_rounds(false), buried=frames_motion_page_rounds(true);
    check(frames_of(&g.page,"a")==NULL && kept.rounds>0 && buried.rounds>0 &&
              buried.blocks*(size_t)kept.rounds==kept.blocks*(size_t)buried.rounds,
          "frames motion: a frame whose trees have gone holds back none of its page's buried effects");
    if (buried.blocks*(size_t)kept.rounds!=kept.blocks*(size_t)buried.rounds)
        printf("  %zu blocks left by %d burying rounds, %zu by %d others\n",buried.blocks,buried.rounds,
               kept.blocks,kept.rounds);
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
    /* A page that takes another's frames alone (an arriving page takes
     * the stream's) takes the list too. */
    Page taken={0};
    page_children_move(&taken,&g.page);
    bool took=taken.frames_moving==a && g.page.frames_moving==NULL && a->parent==&taken;
    page_children_move(&g.page,&taken);
    check(took && g.page.frames_moving==a && a->parent==&g.page && taken.frames_moving==NULL,
          "frames motion: the list moves with the frames to a page that takes them");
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
    host_paint(paint_us);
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
    host_paint(3000);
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
    host_paint(1000);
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
    host_paint(2000);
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

/* The counter's rate pinned at COST_TICKS_PER_US for a case that makes
 * work slow (cost_spend), the clock's start set far enough back that the
 * case's own steps barely move it; and the rate the cases run at
 * otherwise, put back. */
static uint64_t motion_rate_cycles;
static int64_t motion_rate_us;
static void motion_rate_pin(void) {
    motion_rate_cycles=s_started_cycles; motion_rate_us=s_started_us;
    s_started_us=clock_us-10000000000ll;
    s_started_cycles=os64_js_ledger_now()-10000000000ull*COST_TICKS_PER_US;
    (void)counter_per_ms();
}
static void motion_rate_unpin(void) {
    s_started_cycles=motion_rate_cycles; s_started_us=motion_rate_us;
    cost_doc=NULL; cost_tree=NULL; cost_frames=cost_every_tick=false; cost_us=0;
    (void)counter_per_ms();
}

/* Three moving frames: one clock read for all their ticks; and the
 * budget, kept on the counter: once their ticks have taken
 * FRAMES_TICK_BUDGET_MS, the rest wait for the next display frame, which
 * begins with the first put off, so each is ticked in its turn. */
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
    check(s_frames_ticked==ticked+3 && reads==1,"frames motion: three frames' ticks read the clock once");
    if (reads!=1) printf("  micros %u\n",reads);
    host_paint(1000);
    motion_painted();
    frame_close();
    /* Each tick now takes 5 ms on the counter: one tick a display frame. */
    Page *first=g.page.frames_moving, *second=first->moving_next, *third=second->moving_next;
    uint64_t put_off=s_frames_ticks_put_off;
    motion_rate_pin();
    cost_every_tick=true; cost_us=5000;
    frames_motion_one(start+600,0);
    bool one=s_frames_ticked==ticked+4 && s_frames_ticks_put_off==put_off+1 && g.page.frames_moving==second;
    frames_motion_one(start+700,0);
    bool two=s_frames_ticked==ticked+5 && g.page.frames_moving==third;
    frames_motion_one(start+800,0);
    motion_rate_unpin();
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

/* A frame whose box is `visibility: hidden` is not drawn (the painter's
 * own test, yonder_box_visible), and is treated as one out of view: not
 * ticked, marking nothing and asking for no display frame; made visible
 * again, it comes in, is brought to now, and ticks. The change is a
 * restyle, which gives its parent a tree and so moves the place stamp.
 * One inside a hidden frame is not drawn either. */
static size_t frames_motion_unseen(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0 && frame_place(a),"frames motion: the frame moves");
    frames_motion_one(start+500,0);
    uint64_t ticked=s_frames_ticked;
    check(frames_js("document.getElementById('a').style.visibility='hidden'"),"frames motion: the parent hides the frame");
    frames_motion_settle();
    check(!frame_place(a) && frames_motion_next()==YONDER_NEVER,
          "frames motion: a frame whose box is hidden asks for no display frame");
    g.ui.any_dirty=false;
    frames_motion_one(start+540,0);
    frames_motion_one(start+580,0);
    check(s_frames_ticked==ticked && !g.ui.any_dirty,"frames motion: a hidden frame is not ticked and marks nothing");
    check(frames_js("document.getElementById('a').style.visibility='visible'"),"frames motion: the parent shows it again");
    frames_motion_settle();
    frames_motion_one(start+620,0);
    frames_motion_one(start+660,1000);
    check(frame_place(a) && s_frames_ticked>ticked && a->motion.tick.began==start+660,
          "frames motion: shown again, the frame comes in and ticks");
    frames_load_drop();
    /* Two levels: the outer frame hidden, the moving frame inside it. */
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    fake_answer(NULL,"https://fixture.test/o.html",200,html_type,
                "<style>html,body{margin:0}iframe{position:absolute;left:20px;top:30px;width:60px;height:40px;border:0}</style>"
                "<iframe id=i src=go.html></iframe>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=o.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    Page *i=a!=NULL ? frames_of(a,"i") : NULL;
    start=frames_motion_start(i);
    check(i!=NULL && i->moving && start!=0 && frame_place(i),"frames motion: a moving frame inside a frame");
    frames_motion_one(start+500,0);
    ticked=s_frames_ticked;
    check(frames_js("document.getElementById('a').style.visibility='hidden'"),"frames motion: the page hides the outer frame");
    frames_motion_settle();
    g.ui.any_dirty=false;
    frames_motion_one(start+540,0);
    check(!frame_place(i) && frames_motion_next()==YONDER_NEVER && s_frames_ticked==ticked && !g.ui.any_dirty,
          "frames motion: a frame inside a hidden frame is not ticked, marks nothing and asks for no display frame");
    frames_load_drop();
    return live-before;
}

/* AN ANIMATION of `visibility`, on the iframe and on an element around it
 * (a menu or a dialog shown by one; a CSS transition of it, when yonder
 * runs transitions, is the same animation): hidden to visible, the value
 * is visible from the animation's first moment, so the frame comes in and
 * ticks in its first display frames; visible to hidden, the value stays
 * visible until the animation's end, so the frame ticks until then and
 * stops when it flips. Each flip is the parent's layout (visibility is
 * outside libflow's tick set, since it inherits), which gives the parent a
 * tree and so moves the place stamp. */
#define FRAMES_MOTION_SHOW_HIDE "<style>@keyframes show{from{visibility:hidden}to{visibility:visible}}" \
    "@keyframes hide{from{visibility:visible}to{visibility:hidden}}</style>"
static size_t frames_motion_unseen_animated(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    for (int around=0; around<2; around++) {
        const char *who=around ? "an element around the frame" : "the frame";
        fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        frames_load_page(around ? FRAMES_PAINT_PARENT FRAMES_MOTION_SHOW_HIDE
                                  "<div id=w style=visibility:hidden>" FRAMES_MOTION_MOVING("a") "</div>"
                                : FRAMES_PAINT_PARENT FRAMES_MOTION_SHOW_HIDE
                                  "<iframe id=a src=go.html style=visibility:hidden></iframe>",
                         "https://fixture.test/page",true);
        frames_motion_settle();
        Page *a=frames_of(&g.page,"a");
        uint64_t start=frames_motion_start(a);
        char name[200];
        snprintf(name,sizeof(name),"frames motion: a moving frame hidden by %s asks for no display frame",who);
        check(a!=NULL && a->moving && start!=0 && !frame_place(a) && frames_motion_next()==YONDER_NEVER,name);
        uint64_t ticked=s_frames_ticked, t0=now_ms+1000;
        now_ms=t0;
        snprintf(name,sizeof(name),"frames motion: the parent shows %s by an animation",who);
        check(frames_js(around ? "document.getElementById('w').style.animation='show 400ms linear forwards'"
                               : "document.getElementById('a').style.animation='show 400ms linear forwards'"),name);
        frames_motion_settle();
        /* The display frame that paints the write's layout makes no other
         * (frame_unpainted); the next lays the parent's animation out, which
         * shows the frame: it comes in there, and ticks in the one after. */
        frames_motion_one(t0+40,1000);
        bool hidden_still=!frame_place(a);
        frames_motion_one(t0+80,1000);
        bool came=frame_place(a) && s_frames_ticked==ticked;
        frames_motion_one(t0+120,1000);
        snprintf(name,sizeof(name),"frames motion: shown by an animation on %s, the frame comes in at its first layout and ticks in the next display frame",who);
        check(hidden_still && came && s_frames_ticked==ticked+1 && a->motion.tick.began==t0+120,name);
        /* Hidden by an animation: visible until its end. */
        uint64_t t1=t0+1000;
        frames_motion_one(t1-40,1000);
        now_ms=t1;
        check(frames_js(around ? "document.getElementById('w').style.animation='hide 400ms linear forwards'"
                               : "document.getElementById('a').style.animation='hide 400ms linear forwards'"),
              "frames motion: the parent hides the frame by an animation");
        frames_motion_settle();
        frames_motion_one(t1+200,1000);
        snprintf(name,sizeof(name),"frames motion: hidden by an animation on %s, the frame ticks until the animation's end",who);
        check(frame_place(a) && a->motion.tick.began==t1+200,name);
        frames_motion_one(t1+440,1000);
        frames_motion_one(t1+480,1000);
        ticked=s_frames_ticked;
        g.ui.any_dirty=false;
        frames_motion_one(t1+520,1000);
        frames_motion_one(t1+560,1000);
        snprintf(name,sizeof(name),"frames motion: hidden by an animation on %s, the frame stops when the value flips",who);
        check(!frame_place(a) && frames_motion_next()==YONDER_NEVER && s_frames_ticked==ticked && !g.ui.any_dirty,name);
        frames_load_drop();
    }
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

/* The shown page's record, rendered. */
static const char *frames_motion_record(void) {
    static char record[16384];
    (void)motion_pause_said();
    yonder_diag_render(g.page.diag,record,sizeof(record));
    return record;
}
#define FRAMES_MOTION_OVER ((uint64_t)MOTION_COST_MS*1000)

/* EACH PAGE ITS OWN COST (cold read A): the page on screen and a frame laid
 * out for their animations in one display frame, the frame's layout slow:
 * each is charged its own layout and the paint they share, so the frame's
 * layouts stop and the page's go on. */
#define FRAMES_MOTION_ROOT_SLIDE "<style>@keyframes r{to{margin-left:50px}}" \
    "#r{width:10px;height:10px;margin-top:300px;background:#fff;animation:r 1s linear infinite}</style>"
static size_t frames_motion_own_root(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_ROOT_SLIDE FRAMES_MOTION_MOVING("a") "<div id=r></div>",
                     "https://fixture.test/page",true);
    relayout(true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0 && motion_next()!=YONDER_NEVER,
          "frames motion: the page and a frame each have an animation for their layouts");
    motion_rate_pin();
    cost_doc=page_doc(a); cost_us=(int64_t)FRAMES_MOTION_OVER+50000;
    frames_motion_one(start+500,1000);
    cost_doc=NULL;
    bool laid=g.page.motion.layout.had && a->motion.layout.had;
    uint64_t root_us=g.page.motion.layout.us, frame_us=a->motion.layout.us;
    /* The page's charge is its own layout and the paint, 1 ms. */
    check(laid && root_us>=1000 && root_us<FRAMES_MOTION_OVER && frame_us>FRAMES_MOTION_OVER,
          "frames motion: each page laid out in a display frame is charged its own layout and the paint");
    if (!laid || root_us<1000 || root_us>=FRAMES_MOTION_OVER || frame_us<=FRAMES_MOTION_OVER)
        printf("  root %d %lu us, frame %d %lu us\n",g.page.motion.layout.had,(unsigned long)root_us,
               a->motion.layout.had,(unsigned long)frame_us);
    const char *record=frames_motion_record();
    check(motion_next()!=YONDER_NEVER && g.motion_pause[0]=='\0' && motion_next_of(a)==YONDER_NEVER &&
          strstr(record,"animations in frame https://fixture.test/go.html: paused: a layout's frame took")!=NULL,
          "frames motion: a frame's slow layout stops its layouts, and the page's go on");
    motion_rate_unpin();
    frames_load_drop();
    /* The same for ticks: the page's and a slow frame's in one display
     * frame. */
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT "<style>@keyframes r{to{transform:translateX(50px)}}"
                     "#r{width:10px;height:10px;margin-top:300px;background:#fff;animation:r 1s linear infinite}</style>"
                     FRAMES_MOTION_MOVING("a") "<div id=r></div>","https://fixture.test/page",true);
    relayout(true);
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0 && tick_next()!=YONDER_NEVER,"frames motion: the page and a frame each tick");
    motion_rate_pin();
    cost_tree=a->tree; cost_us=(int64_t)FRAMES_MOTION_OVER+50000;
    frames_motion_one(start+500,1000);
    cost_tree=NULL;
    root_us=g.page.motion.tick.us, frame_us=a->motion.tick.us;
    check(g.page.motion.tick.had && a->motion.tick.had && root_us>=1000 && root_us<FRAMES_MOTION_OVER &&
          frame_us>FRAMES_MOTION_OVER && ticks_run(&g.page) && !ticks_run(a),
          "frames motion: a frame's slow tick stops its ticks, and the page's, charged its own tick and the paint, go on");
    if (root_us<1000 || root_us>=FRAMES_MOTION_OVER || frame_us<=FRAMES_MOTION_OVER)
        printf("  root %lu us, frame %lu us\n",(unsigned long)root_us,(unsigned long)frame_us);
    motion_rate_unpin();
    frames_load_drop();
    /* The mirror: the page's tick slow, the frame's cheap. */
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT "<style>@keyframes r{to{transform:translateX(50px)}}"
                     "#r{width:10px;height:10px;margin-top:300px;background:#fff;animation:r 1s linear infinite}</style>"
                     FRAMES_MOTION_MOVING("a") "<div id=r></div>","https://fixture.test/page",true);
    relayout(true);
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    start=frames_motion_start(a);
    motion_rate_pin();
    cost_tree=g.page.tree; cost_us=(int64_t)FRAMES_MOTION_OVER+50000;
    frames_motion_one(start+500,1000);
    cost_tree=NULL;
    root_us=g.page.motion.tick.us, frame_us=a!=NULL ? a->motion.tick.us : 0;
    check(a!=NULL && g.page.motion.tick.had && a->motion.tick.had && root_us>FRAMES_MOTION_OVER &&
          frame_us>=1000 && frame_us<FRAMES_MOTION_OVER && !ticks_run(&g.page) && ticks_run(a),
          "frames motion: the page's slow tick stops its ticks, and the frame's, charged its own tick and the paint, go on");
    if (root_us<=FRAMES_MOTION_OVER || frame_us>=FRAMES_MOTION_OVER)
        printf("  root %d %lu us, frame %d %lu us, start %lu\n",(int)g.page.motion.tick.had,(unsigned long)root_us,
               a!=NULL && a->motion.tick.had,(unsigned long)frame_us,(unsigned long)start);
    motion_rate_unpin();
    frames_load_drop();
    return live-before;
}

/* Two frames laid out for their animations in one display frame, the first
 * cheap and the second slow: only the slow one's layouts stop. */
static size_t frames_motion_own_frames(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    fake_answer(NULL,"https://fixture.test/go2.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT "<style>#b{top:200px}</style>"
                     "<iframe id=a src=go.html></iframe><iframe id=b src=go2.html></iframe>",
                     "https://fixture.test/page",true);
    frames_motion_settle();
    Page *first=g.page.frames_moving, *second=first!=NULL ? first->moving_next : NULL;
    uint64_t start=frames_motion_start(first);
    check(first!=NULL && second!=NULL && start!=0,"frames motion: two frames have animations for their layouts");
    motion_rate_pin();
    cost_doc=page_doc(second); cost_us=(int64_t)FRAMES_MOTION_OVER+50000;
    frames_motion_one(start+500,1000);
    cost_doc=NULL;
    check(first->motion.layout.had && second->motion.layout.had &&
          first->motion.layout.us<FRAMES_MOTION_OVER && second->motion.layout.us>FRAMES_MOTION_OVER &&
          motion_next_of(first)!=YONDER_NEVER && motion_next_of(second)==YONDER_NEVER,
          "frames motion: of two frames laid out in one display frame, only the slow one's layouts stop");
    if (first->motion.layout.us>=FRAMES_MOTION_OVER)
        printf("  first %lu us\n",(unsigned long)first->motion.layout.us);
    motion_rate_unpin();
    frames_load_drop();
    return live-before;
}

/* NOTHING UNRECORDED IS SHARED: a page's tick that is not taken, 250 ms on
 * the counter, beside pages that tick cheaply in the same display frame,
 * painted in 1 ms. Laid out instead, the layout's frame costs the tick's
 * work too, and with its layouts stopped the tick is its half's last;
 * either way the others are charged their own ticks and the paint alone,
 * and tick in the next display frame. The page on screen's tick, beside a
 * frame; then a frame's, beside the page and a frame ticked before it. */
#define FRAMES_MOTION_ROOT_GO "<style>@keyframes r{to{transform:translateX(50px)}}" \
    "#r{width:10px;height:10px;margin-top:300px;background:#fff;animation:r 1s linear infinite}</style>"
#define FRAMES_MOTION_SLOW_TICK ((int64_t)FRAMES_MOTION_OVER+50000)
static bool frames_motion_cheap(const Page *p) {
    return p->motion.tick.had && p->motion.tick.us>=1000 && p->motion.tick.us<FRAMES_MOTION_OVER;
}
static size_t frames_motion_unrecorded(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    for (int stopped=0;stopped<2;stopped++) {
        fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_ROOT_GO FRAMES_MOTION_MOVING("a") "<div id=r></div>",
                         "https://fixture.test/page",true);
        relayout(true);
        frames_motion_settle();
        Page *a=frames_of(&g.page,"a");
        uint64_t start=frames_motion_start(a);
        check(a!=NULL && a->moving && start!=0 && tick_next()!=YONDER_NEVER,"frames motion: the page and a frame each tick");
        motion_rate_pin();
        if (stopped) least_layout_set(&g.page,MOTION_COST_MS+100);
        cost_tree=g.page.tree; cost_us=FRAMES_MOTION_SLOW_TICK; tick_refuse_tree=g.page.tree;
        /* The ticks' stop is recorded as a failure, and a new count on the
         * badge lays the host's bars out again in a window of no size,
         * leaving no view for the frame: the record is held aside. */
        yonder_diag_t *diag=g.page.diag;
        g.page.diag=NULL;
        frames_motion_one(start+500,1000);
        g.page.diag=diag;
        tick_refuse_tree=NULL; cost_tree=NULL;
        uint64_t root_us=g.page.motion.tick.us, ticked=s_frames_ticked;
        bool cheap=frames_motion_cheap(a);
        frames_motion_one(start+540,0);
        check(g.page.motion.tick.had && (stopped ? root_us==UINT64_MAX : root_us>FRAMES_MOTION_OVER) && cheap &&
              s_frames_ticked==ticked+1 && a->motion.tick.began==start+540,
              stopped ? "frames motion: the page's tick not taken with its layouts stopped charges a frame nothing"
                      : "frames motion: the page's tick laid out instead costs the page its tick, and a frame nothing");
        if (!cheap) printf("  frame %lu us\n",(unsigned long)a->motion.tick.us);
        motion_rate_unpin();
        frames_load_drop();
    }
    for (int stopped=0;stopped<2;stopped++) {
        fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        fake_answer(NULL,"https://fixture.test/go2.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_ROOT_GO "<style>#b{top:200px}</style>"
                         "<iframe id=a src=go.html></iframe><iframe id=b src=go2.html></iframe><div id=r></div>",
                         "https://fixture.test/page",true);
        relayout(true);
        frames_motion_settle();
        Page *first=g.page.frames_moving, *second=first!=NULL ? first->moving_next : NULL;
        uint64_t start=frames_motion_start(first);
        check(first!=NULL && second!=NULL && start!=0 && tick_next()!=YONDER_NEVER,
              "frames motion: the page and two frames each tick");
        motion_rate_pin();
        if (stopped) least_layout_set(second,MOTION_COST_MS+100);
        cost_tree=second->tree; cost_us=FRAMES_MOTION_SLOW_TICK; tick_refuse_tree=second->tree;
        frames_motion_one(start+500,1000);
        tick_refuse_tree=NULL; cost_tree=NULL;
        uint64_t second_us=second->motion.tick.us, ticked=s_frames_ticked;
        bool cheap=frames_motion_cheap(&g.page) && frames_motion_cheap(first);
        frames_motion_one(start+540,0);
        check(second->motion.tick.had && (stopped ? second_us==UINT64_MAX : second_us>FRAMES_MOTION_OVER) && cheap &&
              g.page.motion.tick.began==start+540 && first->motion.tick.began==start+540 && s_frames_ticked>ticked,
              stopped ? "frames motion: a frame's tick not taken with its layouts stopped charges the page and a frame nothing"
                      : "frames motion: a frame's tick laid out instead costs it its tick, and the page and a frame nothing");
        if (!cheap)
            printf("  page %lu us, frame %lu us\n",(unsigned long)g.page.motion.tick.us,(unsigned long)first->motion.tick.us);
        motion_rate_unpin();
        frames_load_drop();
    }
    return live-before;
}

/* JUDGED BY ITS OWN LAYOUT (cold read B): before its first frame of the
 * layouts' half, a frame is held to its own quickest layout, so a slow page
 * on screen stops none of a cheap frame's animations, and a frame whose
 * own first layout was slow moves none until one of its layouts is quick
 * (let_go_case, test_yonder_stopped.inc). */
static size_t frames_motion_own_last(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), owed=s_frames_motion_owed;
    least_layout_set(&g.page,MOTION_COST_MS+100);
    bool due=motion_next_of(a)!=YONDER_NEVER;
    frames_motion_one(start+500,0);
    const char *record=frames_motion_record();
    check(a!=NULL && start!=0 && due && s_frames_motion_owed==owed+1 && a->motion.layout.had &&
          strstr(record,"animations in frame")==NULL,
          "frames motion: a slow page on screen stops none of a cheap frame's animations, nor is it said of the frame");
    frames_load_drop();
    /* A frame whose own first layout was slow. */
    motion_rate_pin();
    cost_frames=true; cost_us=(int64_t)FRAMES_MOTION_OVER+50000;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    cost_frames=false;
    a=frames_of(&g.page,"a");
    record=frames_motion_record();
    check(a!=NULL && a->moving && !a->motion.layout.had && counter_us(a->least_ticks)>FRAMES_MOTION_OVER &&
          motion_next_of(a)==YONDER_NEVER && frames_motion_next()==YONDER_NEVER &&
          strstr(record,"animations in frame https://fixture.test/go.html: paused: the layout took")!=NULL,
          "frames motion: a frame whose own first layout was slow is held before its first frame, and it is said");
    motion_rate_unpin();
    frames_load_drop();
    return live-before;
}

/* A REFUSED LAYOUT (cold read C): a layout the frame's animations asked
 * for and refused is no frame of the layouts' half; the refusal holds
 * that half still, said on the page's record, and answers what was owed,
 * while the ticks go on. */
#define FRAMES_MOTION_BOTH FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO \
    "<style>@keyframes sl{to{margin-left:20px}}#m{width:10px;height:10px;animation:sl 1s linear infinite}</style><div id=m></div>"
static size_t frames_motion_refused_layout(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_BOTH);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame has animations for its layouts and its ticks");
    now_ms=start+500;
    host_frame();
    motion_tick();
    bool owed=a->motion_owed && !a->motion_owed_tick;
    geometry_refuse_doc=page_doc(a);
    (void)frames_lay_all();
    geometry_refuse_doc=NULL;
    ticks_before_paint();
    motion_painted();
    frame_close();
    check(owed && !a->motion_owed && !a->motion_owed_tick && !a->motion.layout.had && !a->motion.layout.painting &&
          motion_refused(a) && motion_next_of(a)==YONDER_NEVER,
          "frames motion: a refused layout is no frame of the layouts' half, answers what was owed and holds the half still");
    const char *record=frames_motion_record();
    check(strstr(record,"animations in frame https://fixture.test/go.html: some paused: its layout was refused")!=NULL,
          "frames motion: a refused layout's pause is said on the page's record, the ticks going on");
    uint64_t ticked=s_frames_ticked;
    frames_motion_one(start+540,0);
    frames_motion_one(start+580,0);
    check(s_frames_ticked==ticked+2 && !a->motion_owed,"frames motion: a frame whose layout was refused still ticks");
    /* Its tick not taken while the refusal holds: no layout can stand in,
     * so the ticks stop, and nothing is owed. */
    uint64_t owed_count=s_frames_motion_owed;
    tick_refuse=true;
    frames_motion_one(start+620,0);
    tick_refuse=false;
    check(s_frames_motion_owed==owed_count && !a->motion_owed && !ticks_run(a),
          "frames motion: a tick not taken while a refusal holds stops the ticks and owes nothing");
    /* A layout owed whatever asked for it, at the door every attempt goes
     * through: the refusal standing there answers it, with no attempt. */
    uint64_t given=a->tree_given;
    a->motion_owed=true;
    frame_lay_out_run(a,(os64_gui_rect_t){0,0,a->frame_judged.w,a->frame_judged.h},g.page.laid_zoom);
    check(motion_refused(a) && a->tree_given==given && !a->motion_owed,
          "frames motion: a refusal that stands answers a layout owed, which is not made");
    frames_load_drop();
    return live-before;
}

/* A FRAME FREED BETWEEN THE TWO PARTS of one rendering step, here with no
 * script of the step's own run: the callbacks due, found before it went,
 * may name it, so they are found again and it is not among them. */
static size_t frames_motion_freed_between(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p>f</p>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    check(frames_js("document.getElementById('a').contentWindow.requestAnimationFrame(function(){})"),
          "frames motion: a frame asks for an animation frame");
    host_frame();
    PassClock pass={0};
    FramesRendering rendering={0};
    (void)frames_web_animations(&pass,animation_time_us(),&rendering);
    bool named=rendering.callbacks.n==1 && !rendering.ran;
    uint64_t freed=s_frames_freed;
    check(frames_js("document.getElementById('a').remove()"),"frames motion: the parent removes the frame");
    frames_motion_settle();
    check(named && frames_of(&g.page,"a")==NULL && s_frames_freed!=freed,
          "frames motion: a frame whose callback is due is freed before the callbacks run");
    (void)frames_animation_frames(&pass,animation_time_us(),&rendering);
    check(rendering.callbacks.n==0,"frames motion: the callbacks due are found again once a frame is freed");
    frame_close();
    frames_load_drop();
    return live-before;
}

/* A FRAME PAST THE PAINT'S BOUND has no place, whatever size its tree was
 * laid out at: the levels a place holds are as many as the paint draws,
 * and the climb answers that such a frame may be on the screen. A script
 * builds the chain, and a read lays out the frame past the bound. */
static size_t frames_motion_past_the_depth(void) {
    size_t before=live;
    frames_load_page("<style>html,body{margin:0}</style>","https://fixture.test/page",true);
    frames_motion_settle();
    char code[600];
    snprintf(code,sizeof(code),
             "var d=document,f;for(var i=0;i<%d;i++){f=d.createElement('iframe');f.id='k';"
             "f.style.cssText='display:block;border:0;width:300px;height:200px';"
             "(d.body||d.documentElement).appendChild(f);d=f.contentDocument}",FRAME_PAINT_DEPTH+1);
    check(frames_js(code),"frames motion: a script builds a chain of frames one past the paint's bound");
    frames_motion_settle();
    /* The record's badge lays the window out, which has no size here. */
    g.view.bounds=(os64_gui_rect_t){0,0,800,600};
    snprintf(code,sizeof(code),"var d=document;for(var i=0;i<%d;i++)d=d.getElementById('k').contentDocument;"
             "d.documentElement.getBoundingClientRect()",FRAME_PAINT_DEPTH+1);
    check(frames_js(code),"frames motion: a script reads a box in the last of them");
    Page *past=&g.page;
    for (Page *k=frames_of(past,"k");k!=NULL;k=frames_of(k,"k")) past=k;
    Page *last=past->parent;
    bool built=frame_depth(past)==FRAME_PAINT_DEPTH+1 && past->tree!=NULL && last!=NULL && last->tree!=NULL;
    check(built,"frames motion: the frame past the bound has a tree, as has the last one drawn");
    if (built) {
        check(frame_place(last) && last->place.depth==FRAME_PAINT_DEPTH,
              "frames motion: a frame at the paint's bound has a place, a level for each frame down to it");
        int32_t w=past->laid_width, h=past->laid_height;
        past->laid_width=300; past->laid_height=200;
        past->place.judged=false;
        check(!frame_place(past),"frames motion: a frame past the paint's bound has none");
        past->laid_width=w; past->laid_height=h;
    }
    frames_load_drop();
    return live-before;
}

/* A layout owed since an earlier display frame and made in a later one is
 * a frame of that later one, not of the display frame it was asked in. */
static size_t frames_motion_owed_later(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a), owed=s_frames_motion_owed;
    check(a!=NULL && a->moving && start!=0,"frames motion: the frame has an animation for its layouts");
    now_ms=start+500;
    host_frame();
    motion_tick();
    bool asked=a->motion_owed && a->motion_owed_at==start+500;
    motion_painted();
    frame_close();
    frames_motion_one(start+540,1000);
    check(asked && s_frames_motion_owed==owed+1 && a->motion.layout.had && a->motion.layout.began==start+540,
          "frames motion: a layout owed since an earlier display frame begins in the one it is made in");
    if (a->motion.layout.began!=start+540)
        printf("  began %lu after the start\n",(unsigned long)(a->motion.layout.began-start));
    frames_load_drop();
    return live-before;
}

/* WHAT THE FRAMES' MOTION COSTS (cold read D): sixteen moving frames ticked
 * in one display frame read the clock once; the record's pauses, with
 * every frame within the cost rule, walk no tree; and of a page of
 * sixty-four still frames, the loop's question asks each frame once for
 * both halves of its rendering step, and a rendering step's two parts,
 * with no script run, ask each once between them: what the loop asked
 * before the frames had an update step (once each for the callbacks). The
 * asks of whole passes, and the host time of the step's walk, are
 * printed. */
static size_t frames_motion_counts(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    static char html[4096];
    int at=snprintf(html,sizeof(html),"%s<style>iframe{width:40px;height:20px}</style>",FRAMES_PAINT_PARENT);
    for (int i=0;i<16;i++)
        at+=snprintf(html+at,sizeof(html)-at,"<iframe id=f%d src=go.html style=left:%dpx;top:%dpx></iframe>",
                     i,10+(i%4)*60,10+(i/4)*40);
    frames_load_page(html,"https://fixture.test/page",true);
    frames_motion_settle();
    int moving=0;
    for (const Page *c=g.page.frames_moving;c!=NULL;c=c->moving_next) moving++;
    uint64_t start=frames_motion_start(g.page.frames_moving), ticked=s_frames_ticked;
    check(moving==16 && start!=0,"frames motion: sixteen moving frames are on the list");
    frames_motion_one(start+460,0);
    micros_hook=frames_micros_count; frames_micros_reads=0;
    now_ms=start+500;
    host_frame();
    motion_tick();
    unsigned reads=frames_micros_reads;
    micros_hook=NULL;
    check(s_frames_ticked==ticked+32 && reads==1,"frames motion: sixteen frames' ticks read the clock once");
    if (reads!=1) printf("  micros %u\n",reads);
    motion_painted();
    frame_close();
    pending_walks=0;
    (void)motion_pause_said();
    check(pending_walks==0,"frames motion: the record's pauses, every frame within the cost rule, walk no tree");
    if (pending_walks!=0) printf("  walks %lu\n",(unsigned long)pending_walks);
    frames_load_drop();
    /* Sixty-four still frames, each admitted. */
    int n=snprintf(html,sizeof(html),"<p id=out>-</p>");
    for (int i=0;i<64;i++)
        n+=snprintf(html+n,sizeof(html)-n,"<iframe></iframe>");
    snprintf(html+n,sizeof(html)-n,"<script>var f=document.querySelectorAll('iframe');"
             "for(var i=0;i<f.length;i++)f[i].contentWindow;</script>");
    probe_script_memory=(size_t)512<<20;
    probe_page(html,true);
    probe_script_memory=0;
    script_turn(); frames_turn(); frames_loads_drain();
    int hosts=0;
    for (const Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) hosts+=c->frame_host!=NULL;
    turns_pass();
    frame_close();
    uint64_t asks=rendering_asks;
    turns_pass();
    uint64_t closed=rendering_asks-asks;
    host_frame();
    asks=rendering_asks;
    turns_pass();
    uint64_t open=rendering_asks-asks;
    frame_close();
    /* The loop's question (animation_next) asks each frame once, and so do
     * the two parts of a rendering step together when no script runs. */
    asks=rendering_asks;
    (void)animation_next();
    uint64_t loop=rendering_asks-asks;
    host_frame();
    PassClock pass={0};
    FramesRendering rendering={0};
    asks=rendering_asks;
    (void)frames_web_animations(&pass,animation_time_us(),&rendering);
    (void)frames_animation_frames(&pass,animation_time_us(),&rendering);
    uint64_t step=rendering_asks-asks;
    frame_close();
    check(hosts==64 && loop==64 && step==64,
          "frames motion: sixty-four still frames are asked once each by the loop's question, and once each by a rendering step");
    if (loop!=64 || step!=64) printf("  loop %lu, step %lu\n",(unsigned long)loop,(unsigned long)step);
    printf("frames motion: sixty-four still frames, asks a pass %lu, in a display frame %lu\n",
           (unsigned long)closed,(unsigned long)open);
    FramesDue steps, callbacks;
    struct timespec t0,t1;
    clock_gettime(CLOCK_MONOTONIC,&t0);
    for (int i=0;i<1000;i++) frames_rendering_due(now_ms,&steps,&callbacks);
    clock_gettime(CLOCK_MONOTONIC,&t1);
    printf("frames motion: the rendering step's walk of sixty-four still frames: %.0f ns (host)\n",
           ((t1.tv_sec-t0.tv_sec)*1e9+(t1.tv_nsec-t0.tv_nsec))/1000.0);
    probe_drop();
    return live-before;
}

/* WHAT STRIKES A PLACE (cold read E): a frame holding a moving frame that
 * loses its tree, or goes, under the full screen layer as well, leaves the
 * moving frame not shown. */
static size_t frames_motion_struck(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    for (int how=0;how<3;how++) {
        fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        fake_answer(NULL,"https://fixture.test/o.html",200,html_type,
                    "<style>html,body{margin:0}iframe{width:100px;height:50px;border:0}</style><iframe id=i src=go.html></iframe>");
        frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=o.html></iframe>","https://fixture.test/page",true);
        frames_motion_settle();
        frames_motion_settle();
        Page *a=frames_of(&g.page,"a"), *i=a!=NULL ? frames_of(a,"i") : NULL;
        bool shown=i!=NULL && i->moving && frame_place(i);
        /* Under the full screen layer frame_on_screen answers yes without
         * a look, so the place's own walk is what sees the frame going. */
        bool active=s_fs.active; const os64_html_node_t *top=s_fs.top;
        if (how==2 && a!=NULL) s_fs.active=true, s_fs.top=a->frame;
        if (how==0) frame_tree_drop(a);
        else frames_going(a,true);
        bool after=i!=NULL && frame_place(i);
        s_fs.active=active; s_fs.top=top;
        static const char *const what[]={"frames motion: a frame holding a moving frame loses its tree: it is not shown",
            "frames motion: a frame holding a moving frame goes: it is not shown",
            "frames motion: a frame holding a moving frame goes under the full screen layer: it is not shown"};
        check(shown && !after,what[how]);
        frames_load_drop();
    }
    return live-before;
}

/* A TREE LET GO FOR THE ROOM, whose layout stopped partway and whose retry
 * is refused, strikes the places of the moving frames inside it: with no
 * tree given in its place, nothing else says they moved. The frame holding
 * the moving one, then the page on screen. */
static size_t frames_motion_reclaimed(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    for (int root=0;root<2;root++) {
        fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        fake_answer(NULL,"https://fixture.test/o.html",200,html_type,
                    "<style>html,body{margin:0}iframe{width:100px;height:50px;border:0}</style><iframe id=i src=go.html></iframe>");
        frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=o.html></iframe>","https://fixture.test/page",true);
        frames_motion_settle();
        frames_motion_settle();
        Page *a=frames_of(&g.page,"a"), *i=a!=NULL ? frames_of(a,"i") : NULL;
        bool shown=i!=NULL && i->moving && frame_place(i);
        uint64_t given=s_trees_given;
        Page *held=root ? &g.page : a;
        geometry_partial_doc=held!=NULL ? page_doc(held) : NULL;
        geometry_refused_doc_tries=0;
        if (root) (void)relayout(true);
        else if (a!=NULL) frame_lay_out_run(a,(os64_gui_rect_t){0,0,a->laid_width,a->laid_height},g.page.laid_zoom);
        bool gone=held!=NULL && held->tree==NULL && geometry_refused_doc_tries==1 && s_trees_given==given;
        geometry_partial_doc=geometry_refuse_doc=NULL;
        check(shown && gone,root ? "frames motion: the page on screen's tree goes for the room, its retry refused"
                                 : "frames motion: a frame's tree goes for the room, its retry refused");
        check(i!=NULL && !frame_place(i),"frames motion: and the moving frame inside it is not shown");
        (void)relayout(true);
        frames_load_drop();
    }
    return live-before;
}

/* A TICK NOT TAKEN AS A FRAME COMES IN (cold read F) asks for nothing: the
 * paint that brought it in is not its animations' frame; its next display
 * frame's tick, finding no room, has its layout stand in there. */
static size_t frames_motion_came_in_refused(void) {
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
    scroll_to(0,1500);
    frames_motion_one(start+1500,0);
    uint64_t owed=s_frames_motion_owed;
    scroll_to(0,0);
    tick_refuse=true;
    frames_motion_one(start+1750,0);
    bool asked=s_frames_motion_owed!=owed || a->motion_owed || a->motion.tick.began!=start+1250;
    frames_motion_one(start+1790,1000);
    tick_refuse=false;
    check(!asked,"frames motion: a tick not taken as a frame comes in asks for nothing");
    check(s_frames_motion_owed==owed+1 && a->motion.tick.had && a->motion.tick.began==start+1790,
          "frames motion: its next display frame's tick, not taken, has its layout stand in there");
    frames_load_drop();
    return live-before;
}

/* SCRIPT IN THE FRAMES' UPDATE STEP (cold read G): a frame's finish event,
 * sent in its update step, removes its own iframe, a sibling's whose step
 * is due in the same display frame, its parent's iframe, or navigates its
 * frame; each is answered (under ASan, nothing freed is read), and a
 * sibling's own finish still runs where it should. */
static size_t frames_motion_step_script_how(int how) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    static const char *const act[]={"parent.document.getElementById('a').remove()",
        "parent.document.getElementById('c').remove()",
        "top.document.getElementById('a').remove()",
        "parent.document.getElementById('a').src='g.html'"};
    char script[512];
    snprintf(script,sizeof(script),"b.animate([{opacity:0},{opacity:1}],50).onfinish=function(){%s}",act[how]);
    char child[1024];
    snprintf(child,sizeof(child),FRAMES_MOTION_CHILD("%s"),script);
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,"<p>g</p>");
    fake_answer(NULL,"https://fixture.test/c.html",200,html_type,
                "<p id=x>-</p><script>x.animate([{opacity:0},{opacity:1}],50).onfinish=function(){x.textContent='fin'}</script>");
    if (how==2) {
        fake_answer(NULL,"https://fixture.test/in.html",200,html_type,child);
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<iframe id=n src=in.html></iframe>");
    } else
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,child);
    frames_load_page(FRAMES_PAINT_PARENT "<style>#c{top:200px}</style><iframe id=a src=f.html></iframe>"
                     "<iframe id=c src=c.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    frames_motion_settle();
    frames_motion_frames(8,20);
    Page *a=frames_of(&g.page,"a"), *c=frames_of(&g.page,"c");
    static const char *const what[]={"a frame's finish removes its own iframe, its sibling's finish still running",
        "a frame's finish removes its sibling's iframe",
        "a frame's finish removes its parent's iframe, its parent's sibling's finish still running",
        "a frame's finish navigates its frame, its sibling's finish still running"};
    bool done=how==0 || how==2 ? a==NULL : how==1 ? c==NULL
             : a!=NULL && strstr(page_address(a,&(size_t){0}),"g.html")!=NULL;
    bool sibling=how==1 || (c!=NULL && os64_streq(frames_text_in(c,"x"),"fin"));
    char name[160];
    snprintf(name,sizeof(name),"frames motion: %s",what[how]);
    check(done && sibling,name);
    if (!done || !sibling) printf("  a %p c %p x %s\n",(void *)a,(void *)c,c!=NULL ? frames_text_in(c,"x") : "-");
    frames_load_drop();
    return live-before;
}
static size_t frames_motion_step_script(void) {
    size_t left=0;
    for (int how=0;how<4;how++) left+=frames_motion_step_script_how(how);
    return left;
}

/* An animation frame asked for in a frame's update step, or in the root's
 * callbacks, is called in the same display frame (HTML runs the callbacks
 * asked for before they begin). */
static size_t frames_motion_asked_in_step(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                FRAMES_MOTION_CHILD("b.animate([{opacity:0},{opacity:1}],50).onfinish=function(){"
                                    "b.textContent='fin';requestAnimationFrame(function(){b.textContent+='+raf'})}"));
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    bool same=false, fin=false;
    for (int i=0;i<10 && !fin;i++) {
        frames_motion_frames(1,20);
        Page *a=frames_of(&g.page,"a");
        const char *text=a!=NULL ? frames_text_in(a,"b") : "";
        fin=text[0]!='\0';
        same=os64_streq(text,"fin+raf");
    }
    check(fin && same,"frames motion: an animation frame asked for in a frame's update step is called in that display frame");
    frames_load_drop();
    /* Asked of another frame, one with a host of its own and nothing due,
     * which no walk before the step found. Read after the display frame's
     * one pass: a later pass in the same open frame walks again and would
     * find it whether or not the step's script said it ran. */
    fake_answer(NULL,"https://fixture.test/c.html",200,html_type,"<p id=x>-</p><script>window.k=1</script>");
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,
                FRAMES_MOTION_CHILD("b.animate([{opacity:0},{opacity:1}],50).onfinish=function(){"
                                    "b.textContent='fin';var d=parent.document.getElementById('c').contentDocument;"
                                    "d.defaultView.requestAnimationFrame(function(){d.getElementById('x').textContent='raf'})}"));
    frames_load_page(FRAMES_PAINT_PARENT "<style>#c{top:200px}</style><iframe id=a src=f.html></iframe>"
                     "<iframe id=c src=c.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    frames_motion_settle();
    same=false, fin=false;
    const char *other="";
    for (int i=0;i<10 && !fin;i++) {
        now_ms+=20;
        host_frame();
        (void)turns_pass();
        Page *a=frames_of(&g.page,"a"), *c=frames_of(&g.page,"c");
        fin=a!=NULL && frames_text_in(a,"b")[0]!='\0';
        other=c!=NULL ? frames_text_in(c,"x") : "";
        same=os64_streq(other,"raf");
        frames_motion_settle();
    }
    check(fin && same,"frames motion: an animation frame a frame's update step asks of another frame, with nothing "
          "due, is called in that display frame");
    if (!fin || !same) printf("  fin %d x %s\n",(int)fin,other);
    frames_load_drop();
    check(turns_open(),"frames motion: the root's callbacks ask for a frame's");
    check(frames_js("requestAnimationFrame(function(){A.requestAnimationFrame(function(){note('a')})})"),
          "frames motion: the root asks, from its callback, for a frame's");
    host_frame();
    turns_pass();
    frame_close();
    check(probe_text_is("out","a"),"frames motion: an animation frame the root's callbacks ask for is called in that display frame");
    probe_drop();
    return live-before;
}

/* THE SCROLLS THAT MOVE A PLACE (cold read G): a moving frame inside a
 * scrolling box of the page, the box scrolled by script
 * (view_scroll_element), by the wheel (wheel_in) and to a target
 * (page_reveal): each has the frame's place judged again. */
static size_t frames_motion_scrolls(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page("<style>html,body{margin:0;background:#0000ff}"
                     "#s{position:absolute;left:0;top:0;width:400px;height:300px;overflow:auto}"
                     "iframe{position:absolute;left:100px;top:50px;width:200px;height:100px;border:4px solid #000;padding:0}"
                     "</style><div id=s><div style=height:2000px></div>" FRAMES_MOTION_MOVING("a")
                     "<p id=t style=position:absolute;top:1500px>t</p></div>","https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0 && frame_place(a),"frames motion: a moving frame in a scrolling box");
    static const char *const how[]={"script","the wheel","a target"};
    for (int k=0;k<3;k++) {
        (void)frame_place(a);
        uint64_t places=s_frames_places;
        if (k==0) (void)frames_js("document.getElementById('s').scrollTop=10");
        else if (k==1) frames_wheel(20,100,1);
        else {
            flow_point_t to;
            const os64_html_node_t *t=NULL;
            if (os64_page_resolve_fragment(page_model(&g.page),"t",&t)==OS64_PAGE_REASON_OK)
                (void)page_reveal(&g.page,t,g.view.bounds.w,&to);
        }
        (void)frame_place(a);
        char name[128];
        snprintf(name,sizeof(name),"frames motion: the box scrolled by %s has the moving frame's place judged again",how[k]);
        check(s_frames_places==places+1,name);
    }
    frames_load_drop();
    return live-before;
}

/* THROUGH TWO LEVELS (cold read G): a moving frame inside a frame that
 * scrolls (frame_scroll_set): its place is judged again, and its tick
 * marks where it shows now, the outer frame's scroll taken off. */
static size_t frames_motion_two_levels(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    fake_answer(NULL,"https://fixture.test/o.html",200,html_type,
                "<style>html,body{margin:0}iframe{position:absolute;left:20px;top:30px;width:60px;height:40px;border:0}</style>"
                "<iframe id=i src=go.html></iframe><div style=height:500px></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=o.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a"), *i=a!=NULL ? frames_of(a,"i") : NULL;
    uint64_t start=frames_motion_start(i);
    check(i!=NULL && i->moving && start!=0 && frame_place(i),"frames motion: a moving frame inside a frame");
    frames_motion_one(start+400,0);
    uint64_t places=s_frames_places;
    bool moved=frame_scroll_set(a,(flow_point_t){0,20});
    frames_motion_one(start+440,0);
    bool judged=s_frames_places==places+1;
    g.ui.any_dirty=false;
    now_ms=start+480;
    host_frame();
    motion_tick();
    os64_gui_rect_t d=g.ui.dirty;
    frame_close();
    check(moved && judged,"frames motion: the outer frame scrolled has the inner moving frame's place judged again");
    check(g.ui.any_dirty && d.x>=124 && d.y>=64 && d.x+d.w<=184 && d.y+d.h<=104,
          "frames motion: through two levels, a tick marks where the frame shows, the outer frame's scroll taken off");
    if (!(d.x>=124 && d.y>=64 && d.x+d.w<=184 && d.y+d.h<=104)) printf("  marked %d,%d %dx%d\n",d.x,d.y,d.w,d.h);
    frames_load_drop();
    return live-before;
}

/* THE STAMP'S VIEW (cold read G): the window's view changing size, and the
 * full screen element's layer coming up, each has a moving frame's place
 * judged again. */
static size_t frames_motion_stamp_view(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && a->moving && frame_place(a),"frames motion: the frame moves");
    os64_gui_rect_t view=g.view.bounds;
    uint64_t places=s_frames_places;
    g.view.bounds.w--;
    (void)frame_place(a);
    bool w=s_frames_places==places+1;
    g.view.bounds.h--;
    (void)frame_place(a);
    bool h=s_frames_places==places+2;
    g.view.bounds=view;
    (void)frame_place(a);
    places=s_frames_places;
    bool active=s_fs.active; const os64_html_node_t *top=s_fs.top;
    s_fs.active=true; s_fs.top=a->frame;
    (void)frame_place(a);
    bool fs=s_frames_places==places+1;
    s_fs.active=active; s_fs.top=top;
    check(w && h,"frames motion: the window's view changing size has a moving frame's place judged again");
    check(fs,"frames motion: the full screen layer coming up has a moving frame's place judged again");
    frames_load_drop();
    return live-before;
}

/* UNDER A GROUP (cold read G): a moving frame inside a box drawn as a group
 * of the page, by opacity and by a transform: its tick marks the whole
 * view, as frames_mark does under a group, which holds where it shows. */
static size_t frames_motion_grouped(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    static const char *const group[]={"opacity:.5","transform:translateX(30px)"};
    for (int k=0;k<2;k++) {
        fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
        char page[1024];
        snprintf(page,sizeof(page),FRAMES_PAINT_PARENT "<div style=%s><iframe id=a src=go.html></iframe></div>",group[k]);
        frames_load_page(page,"https://fixture.test/page",true);
        frames_motion_settle();
        Page *a=frames_of(&g.page,"a");
        uint64_t start=frames_motion_start(a);
        check(a!=NULL && a->moving && start!=0,"frames motion: a moving frame in a group");
        frames_motion_one(start+400,0);
        g.ui.any_dirty=false;
        now_ms=start+440;
        uint64_t framed=s_damage_since.whole[WHOLE_FRAME];
        host_frame();
        motion_tick();
        os64_gui_rect_t d=g.ui.dirty;
        frame_close();
        int32_t dx=k==1 ? 30 : 0;
        /* The box moves from 40px to 44px of the frame: what is marked
         * holds both of its places, where the frame shows; a group's
         * change cannot be bounded, so it is the whole view (frames_mark's
         * rule, kept by the frame's place). */
        bool holds=g.ui.any_dirty && d.x<=104+dx+40 && d.x+d.w>=104+dx+200 && d.y<=54 && d.y+d.h>=154;
        bool whole=s_damage_since.whole[WHOLE_FRAME]>framed;
        char name[128];
        snprintf(name,sizeof(name),"frames motion: under a group (%s), a frame's tick marks where it shows, the whole "
                 "view",group[k]);
        check(holds && whole,name);
        if (!holds || !whole) printf("  marked %d,%d %dx%d whole %d\n",d.x,d.y,d.w,d.h,(int)whole);
        frames_load_drop();
    }
    return live-before;
}

/* WHAT A FRAME'S MOTION FORGETS (cold read G): leaving the moving list
 * with a layout owed ends the ask; a new document starts with no cost of
 * the old one's, so a frame whose ticks stopped moves again once
 * navigated. */
static size_t frames_motion_resets(void) {
    const char *html_type="Content-Type: text/html\r\n";
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/go.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE);
    frames_load_page(FRAMES_PAINT_PARENT FRAMES_MOTION_MOVING("a"),"https://fixture.test/page",true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(a);
    now_ms=start+500;
    host_frame();
    motion_tick();
    bool owed=a->motion_owed;
    frame_moving_set(a,false);
    check(owed && !a->motion_owed && !a->motion_owed_tick,"frames motion: a frame leaving the list with a layout owed owes it no more");
    frame_moving_set(a,true);
    frame_close();
    motion_painted();
    frames_load_drop();
    fake_answer(NULL,"https://fixture.test/tick.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    fake_answer(NULL,"https://fixture.test/tick2.html",200,html_type,FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=tick.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    start=frames_motion_start(a);
    frames_motion_one(start+500,(int64_t)(MOTION_COST_MS+50)*1000);
    bool stopped=a!=NULL && tick_next_of(a)==YONDER_NEVER;
    check(frames_js("document.getElementById('a').src='tick2.html'"),"frames motion: the parent navigates the stopped frame");
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    start=frames_motion_start(a);
    uint64_t ticked=s_frames_ticked;
    frames_motion_one(start+500,0);
    check(stopped && a!=NULL && a->moving && s_frames_ticked==ticked+1,
          "frames motion: a frame whose ticks stopped moves again in its new document");
    frames_load_drop();
    return live-before;
}

static size_t frames_motion_events_shown(void) { return frames_motion_events(false); }
static size_t frames_motion_events_scrolled(void) { return frames_motion_events(true); }

/* A FORCED WHOLE VIEW IS NO ANIMATION'S COST (whole_forced): a paint over
 * the cost rule in a display frame where a frame ticked stops its ticks
 * when the paint was of parts, or of parts that grew to the whole view,
 * and charges it nothing when something else forced the whole view. Each
 * reason marked once, as whole_forced lists them, inside an animation's
 * work or outside it (s_motion_work), then the two measured on the
 * acceptance page made for real: the parent scrolled, the parent laid out.
 * The mirror: a frame whose own tick, or its own animations' layout, marks
 * the whole view (under a group of its parent's) is still paused by a
 * paint over the rule. The root's own cases are tick_forced_cases; the
 * charged that win over a forced one are frames_motion_charged. */
#define FRAMES_MOTION_TALL "<div style='height:3000px'></div>"
static Page *frames_motion_forced_load(const char *child, const char *around_open, const char *around_close) {
    char html[1024];
    os64_snprintf(html,sizeof(html),"%s%s%s%s%s",FRAMES_PAINT_PARENT,around_open,FRAMES_MOTION_MOVING("a"),
                  around_close,FRAMES_MOTION_TALL);
    fake_answer(NULL,"https://fixture.test/go.html",200,"Content-Type: text/html\r\n",child);
    frames_load_page(html,"https://fixture.test/page",true);
    frames_motion_settle();
    return frames_of(&g.page,"a");
}
/* One display frame at `at` whose paint takes past the rule, `mark` run
 * between the frame's motion and its paint, from glass a paint left clean
 * (host_glass_clean). */
static void frames_motion_forced_frame(uint64_t at, void (*mark)(void *), void *ctx) {
    now_ms=at;
    host_frame();
    host_glass_clean();
    motion_tick();
    (void)frames_lay_all();
    ticks_before_paint();
    if (mark!=NULL)
        mark(ctx);
    host_paint((int64_t)(MOTION_COST_MS+50)*1000);
    motion_painted();
    frame_close();
}
typedef struct { WholeBy by; bool work, charged; const char *name; } ForcedRow;
static const ForcedRow kForcedRows[]={
    {WHOLE_PARTS,false,true,"parts that reached across the view"},
    {WHOLE_REFUSED,false,true,"an animations' layout that could not repaint only its parts"},
    {WHOLE_BIG_PART,false,true,"one part as big as the view"},
    {WHOLE_BACKDROP,true,true,"the canvas's background a tick moved"},
    {WHOLE_BACKDROP,false,false,"the canvas's background a picture's frame moved"},
    {WHOLE_FRAME,true,true,"a frame's change under a group, in an animation's work"},
    {WHOLE_FRAME,false,false,"a frame's other change under a group"},
    {WHOLE_SCROLL,true,true,"a scroll, in an animation's work"},
    {WHOLE_LAYOUT,false,false,"the page's layout"},
    {WHOLE_SCRIPT,false,false,"a script's rebuild"},
    {WHOLE_SCROLL,false,false,"a scroll"},
    {WHOLE_PICTURE,false,false,"a picture"},
    {WHOLE_FACE,false,false,"a face"},
    {WHOLE_WINDOW,false,false,"the window"},
};
static void forced_row_mark(void *ctx) {
    const ForcedRow *r=ctx;
    bool was=s_motion_work;
    s_motion_work=r->work;
    mark_whole(r->by,false);
    s_motion_work=was;
}
static void forced_scroll(void *ctx) { (void)ctx; scroll_to(0,20); }
static void forced_layout(void *ctx) { (void)ctx; relayout(true); }
static size_t frames_motion_forced(void) {
    size_t before=live;
    char what[160];
    for (size_t i=0;i<sizeof(kForcedRows)/sizeof(kForcedRows[0]);i++) {
        const ForcedRow *r=&kForcedRows[i];
        Page *a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,"","");
        uint64_t start=frames_motion_start(a);
        frames_motion_forced_frame(start+500,forced_row_mark,(void *)r);
        bool paused=a!=NULL && !ticks_run(a) && tick_next_of(a)==YONDER_NEVER;
        os64_snprintf(what,sizeof(what),"frames motion: a paint past the rule with the whole view marked by %s %s",
                      r->name,r->charged ? "is charged to the frame's tick, which stops"
                                         : "is charged to no tick: the frame goes on");
        check(a!=NULL && paused==r->charged &&
              (r->charged ? a->motion.tick.us>=(uint64_t)MOTION_COST_MS*1000 : a->motion.tick.us<10000),what);
        if (a!=NULL && paused!=r->charged) printf("  tick us %lu\n",(unsigned long)a->motion.tick.us);
        frames_load_drop();
    }
    /* The two measured, for real: the parent scrolled, the parent laid out. */
    void (*const real[])(void *)={forced_scroll,forced_layout};
    const char *const real_names[]={"the parent scrolled","the parent laid out"};
    const WholeBy real_by[]={WHOLE_SCROLL,WHOLE_LAYOUT};
    for (int i=0;i<2;i++) {
        Page *a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,"","");
        uint64_t start=frames_motion_start(a), ticked=s_frames_ticked, marked=s_damage_since.whole[real_by[i]];
        frames_motion_forced_frame(start+500,real[i],NULL);
        os64_snprintf(what,sizeof(what),"frames motion: %s in a display frame its frame ticked in: the paint "
                      "past the rule is charged to no tick",real_names[i]);
        check(a!=NULL && s_damage_since.whole[real_by[i]]>marked && s_frames_ticked==ticked+1 && ticks_run(a) &&
              a->motion.tick.us<10000,what);
        frames_motion_one(start+540,1000);
        os64_snprintf(what,sizeof(what),"frames motion: after %s, the frame ticks at its next display frame",
                      real_names[i]);
        check(a!=NULL && s_frames_ticked==ticked+2 && ticks_run(a),what);
        frames_load_drop();
    }
    /* The mirror, for real: the frame under a group of its parent's, so its
     * own tick, and its own animations' layout, mark the whole view. */
    Page *a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,"<div style='opacity:.5'>","</div>");
    uint64_t start=frames_motion_start(a), framed=s_damage_since.whole[WHOLE_FRAME];
    frames_motion_forced_frame(start+500,NULL,NULL);
    check(a!=NULL && s_damage_since.whole[WHOLE_FRAME]>framed && !ticks_run(a) &&
          a->motion.tick.us>=(uint64_t)MOTION_COST_MS*1000,
          "frames motion: a frame's own tick marking the whole view, its paint past the rule, stops its ticks");
    frames_load_drop();
    a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE,"<div style='opacity:.5'>","</div>");
    start=frames_motion_start(a);
    framed=s_damage_since.whole[WHOLE_FRAME];
    frames_motion_forced_frame(start+500,NULL,NULL);
    check(a!=NULL && s_damage_since.whole[WHOLE_FRAME]>framed && a->motion.layout.had &&
          motion_cost_us(a)>=(uint64_t)MOTION_COST_MS*1000 &&
          motion_next_of(a)==YONDER_NEVER,
          "frames motion: a frame's own animations' layout marking the whole view, its paint past the rule, "
          "stops its layouts");
    frames_load_drop();
    return live-before;
}

/* A CHARGED WHOLE VIEW WINS, WHOEVER MARKS IT (whole_take, s_motion_work):
 * a whole view an animation's work made is charged whatever door its mark
 * came through, and a forced one beside it in the same display frame does
 * not exempt the paint. A frame's tick under a backdrop of its parent's as
 * big as the view, which widens the tick's part to the whole view at the
 * paint (backdrop_damage); the page's animation resizing a frame with no
 * animation of its own under a group, the frame's layout marking the whole
 * view (frames_mark, carried by motion_tree_given); a frame's animation
 * resizing a frame inside it the same way; a frame's own animations'
 * layout under a group; the page's tick, then a frame's under a group, the
 * frame's inside the motion's work after the page's has ended. Each with
 * its paint past the rule stops the animation, alone and with the page
 * scrolled after the work or before it, when the view is whole as the work
 * begins. Then a tick not taken before a whole view's paint, whose layout
 * resizes a frame under a group, stops the page's ticks, and so does one
 * whose layout of parts gives the page the tree a frame under a group
 * owing a layout of its own is laid out after; and the mirror, a
 * layout of the page at another zoom resizing a frame under a group beside
 * a frame that ticks, is forced. The page's own are tick_charged_cases;
 * the measured ones that stay exempt are frames_motion_forced and
 * tick_forced_cases. */
#define FRAMES_MOTION_GLASS "<div style='position:fixed;left:0;top:0;width:100%;height:100%;" \
    "backdrop-filter:blur(2px)'></div>"
#define FRAMES_MOTION_WIDEN(id) "<style>@keyframes w{to{width:300px}}#" id "{animation:w 1s linear infinite}</style>"
#define FRAMES_MOTION_HOLDER "<style>html,body{margin:0}iframe{width:100px;height:50px;border:0}</style>" \
    FRAMES_MOTION_WIDEN("k") "<div style='opacity:.5'><iframe id=k src=kid.html></iframe></div>"
/* The page laid out at another zoom, and the frames after it. */
static void forced_zoom(void *ctx) {
    (void)ctx;
    g.zoom=1100;
    relayout(true);
    (void)frames_lay_all();
}
/* When the page scrolls in the display frame frames_motion_charged_frame
 * runs: not at all, after the animations' work, or before it, when the
 * view is whole as their work begins. */
typedef enum { CHARGED_ALONE, CHARGED_SCROLL_AFTER, CHARGED_SCROLL_BEFORE } ChargedWhen;
/* frames_motion_forced_frame with the page scrolled `when` says. */
static void frames_motion_charged_frame(uint64_t at, ChargedWhen when) {
    now_ms=at;
    host_frame();
    host_glass_clean();
    if (when==CHARGED_SCROLL_BEFORE)
        forced_scroll(NULL);
    motion_tick();
    (void)frames_lay_all();
    ticks_before_paint();
    if (when==CHARGED_SCROLL_AFTER)
        forced_scroll(NULL);
    host_paint((int64_t)(MOTION_COST_MS+50)*1000);
    motion_painted();
    frame_close();
}
static size_t frames_motion_charged(void) {
    size_t before=live;
    char what[200];
    for (ChargedWhen when=CHARGED_ALONE;when<=CHARGED_SCROLL_BEFORE;when++) {
        const char *beside=when==CHARGED_SCROLL_AFTER ? ", the page scrolled after it in the same display frame,"
                         : when==CHARGED_SCROLL_BEFORE ? ", the page scrolled before it in the same display frame,"
                         : "";
        /* A frame's tick under the parent's backdrop. */
        Page *a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,"",FRAMES_MOTION_GLASS);
        uint64_t start=frames_motion_start(a);
        frames_motion_charged_frame(start+500,when);
        os64_snprintf(what,sizeof(what),"frames motion: a frame's tick under a backdrop as big as the view%s its "
                      "paint past the rule, stops its ticks",beside);
        check(a!=NULL && a->motion.tick.had && !ticks_run(a) && a->motion.tick.us>=(uint64_t)MOTION_COST_MS*1000,
              what);
        if (a!=NULL && ticks_run(a)) printf("  tick us %lu\n",(unsigned long)a->motion.tick.us);
        frames_load_drop();
        /* The page's animation resizing a frame under a group. */
        (void)frames_motion_forced_load(FRAMES_MOTION_CHILD(""),"<div style='opacity:.5'>" FRAMES_MOTION_WIDEN("a"),
                                        "</div>");
        relayout(true);
        frames_motion_settle();
        a=frames_of(&g.page,"a");
        start=frames_motion_start(&g.page);
        uint64_t framed=s_damage_since.whole[WHOLE_FRAME], laid=s_frames_laid;
        frames_motion_charged_frame(start+500,when);
        os64_snprintf(what,sizeof(what),"frames motion: the page's animation resizing a frame under a group%s its "
                      "paint past the rule, stops the page's layouts",beside);
        check(a!=NULL && !a->moving && s_frames_laid>laid && s_damage_since.whole[WHOLE_FRAME]>framed &&
              g.page.motion.layout.had && g.page.motion.layout.us>=(uint64_t)MOTION_COST_MS*1000 &&
              motion_next()==YONDER_NEVER,what);
        if (motion_next()!=YONDER_NEVER)
            printf("  laid %lu framed %lu layout us %lu\n",(unsigned long)(s_frames_laid-laid),
                   (unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),(unsigned long)g.page.motion.layout.us);
        frames_load_drop();
        /* A frame's animation resizing a frame inside it under a group. */
        fake_answer(NULL,"https://fixture.test/kid.html",200,"Content-Type: text/html\r\n",FRAMES_MOTION_CHILD(""));
        a=frames_motion_forced_load(FRAMES_MOTION_HOLDER,"","");
        Page *k=a!=NULL ? frames_of(a,"k") : NULL;
        start=frames_motion_start(a);
        framed=s_damage_since.whole[WHOLE_FRAME];
        laid=s_frames_laid;
        frames_motion_charged_frame(start+500,when);
        os64_snprintf(what,sizeof(what),"frames motion: a frame's animation resizing a frame inside it under a "
                      "group%s its paint past the rule, stops its layouts",beside);
        check(a!=NULL && k!=NULL && !k->moving && s_frames_laid>=laid+2 && s_damage_since.whole[WHOLE_FRAME]>framed &&
              a->motion.layout.had && a->motion.layout.us>=(uint64_t)MOTION_COST_MS*1000 &&
              motion_next_of(a)==YONDER_NEVER,what);
        if (a!=NULL && motion_next_of(a)!=YONDER_NEVER)
            printf("  k %d laid %lu framed %lu layout us %lu\n",k!=NULL,(unsigned long)(s_frames_laid-laid),
                   (unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),(unsigned long)a->motion.layout.us);
        frames_load_drop();
        /* A frame's own animations' layout under a group. */
        a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_SLIDE,"<div style='opacity:.5'>","</div>");
        start=frames_motion_start(a);
        frames_motion_charged_frame(start+500,when);
        os64_snprintf(what,sizeof(what),"frames motion: a frame's own animations' layout under a group%s its "
                      "paint past the rule, stops its layouts",beside);
        check(a!=NULL && a->motion.layout.had && motion_cost_us(a)>=(uint64_t)MOTION_COST_MS*1000 &&
              motion_next_of(a)==YONDER_NEVER,what);
        frames_load_drop();
        /* The page's tick, then a frame's tick under a group, in one
         * display frame: the frame's is inside the motion's work still,
         * after the page's has ended. */
        a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,
                                    FRAMES_MOTION_ROOT_GO "<div id=r></div><div style='opacity:.5'>","</div>");
        relayout(true);
        frames_motion_settle();
        a=frames_of(&g.page,"a");
        start=frames_motion_start(a);
        uint64_t root_ticks=s_cost.ticks, ticked=s_frames_ticked;
        frames_motion_charged_frame(start+500,when);
        os64_snprintf(what,sizeof(what),"frames motion: the page's tick, then a frame's under a group%s the paint "
                      "past the rule, stops the frame's ticks",beside);
        check(a!=NULL && s_cost.ticks>=root_ticks+2 && s_frames_ticked==ticked+1 && !ticks_run(a) &&
              a->motion.tick.us>=(uint64_t)MOTION_COST_MS*1000,what);
        frames_load_drop();
    }
    /* A tick not taken before a whole view's paint, the page scrolled
     * before it: its layout is the ticks' frame (LAID_FOR_TICK), and a
     * frame it resized under a group marks the whole view as its work. */
    (void)frames_motion_forced_load(FRAMES_MOTION_CHILD(""),
                                    FRAMES_MOTION_ROOT_GO "<div id=r></div><div style='opacity:.5'>"
                                    FRAMES_MOTION_WIDEN("a"),"</div>");
    relayout(true);
    frames_motion_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t start=frames_motion_start(&g.page), framed=s_damage_since.whole[WHOLE_FRAME];
    now_ms=start+500;
    host_frame();
    host_glass_clean();
    forced_scroll(NULL);
    tick_refuse_tree=g.page.tree;
    ticks_before_paint();
    tick_refuse_tree=NULL;
    (void)frames_lay_all();
    host_paint((int64_t)(MOTION_COST_MS+50)*1000);
    motion_painted();
    frame_close();
    check(a!=NULL && s_damage_since.whole[WHOLE_FRAME]>framed && g.page.motion.tick.had &&
          g.page.motion.tick.us>=(uint64_t)MOTION_COST_MS*1000 && !ticks_run(&g.page),
          "frames motion: a tick not taken before a whole view's paint, its layout resizing a frame under a group, "
          "the paint past the rule, stops the page's ticks");
    if (ticks_run(&g.page))
        printf("  framed %lu tick had %d us %lu\n",(unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),
               (int)g.page.motion.tick.had,(unsigned long)g.page.motion.tick.us);
    frames_load_drop();
    /* A tick not taken before a whole view's paint, a script's rebuild
     * before it, its layout repainting only its parts, beside a frame
     * under a group that owes a layout of its own: the tick's work gave
     * the page its tree, so the frame's layout is counted the animation's
     * (frame_lay_out, motion_tree_given) and its whole view is charged. */
    (void)frames_motion_forced_load(FRAMES_MOTION_CHILD(""),
                                    FRAMES_MOTION_ROOT_GO "<div id=r></div><div style='opacity:.5'>","</div>");
    relayout(true);
    frames_motion_settle();
    a=frames_of(&g.page,"a");
    start=frames_motion_start(&g.page);
    framed=s_damage_since.whole[WHOLE_FRAME];
    uint64_t refused=s_damage_since.whole[WHOLE_REFUSED];
    now_ms=start+500;
    host_frame();
    host_glass_clean();
    mark_whole(WHOLE_SCRIPT,false);
    if (a!=NULL)
        frame_owes(a);
    tick_refuse_tree=g.page.tree;
    ticks_before_paint();
    tick_refuse_tree=NULL;
    bool parts=s_damage_since.whole[WHOLE_REFUSED]==refused;
    (void)frames_lay_all();
    host_paint((int64_t)(MOTION_COST_MS+50)*1000);
    motion_painted();
    frame_close();
    check(a!=NULL && parts && s_damage_since.whole[WHOLE_FRAME]>framed && g.page.motion.tick.had &&
          g.page.motion.tick.us>=(uint64_t)MOTION_COST_MS*1000 && !ticks_run(&g.page),
          "frames motion: a tick not taken before a whole view's paint, a script's rebuild before it, its layout of "
          "parts beside a frame under a group owing a layout of its own, the paint past the rule, stops the page's "
          "ticks");
    if (!parts || ticks_run(&g.page))
        printf("  refused %d parts %d framed %lu tick had %d us %lu\n",(int)s_cost.refused_last,(int)parts,
               (unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),(int)g.page.motion.tick.had,
               (unsigned long)g.page.motion.tick.us);
    frames_load_drop();
    /* The mirror: the page laid out at another zoom, which resizes a frame
     * under a group, beside a frame that ticks, is forced: the tick goes on. */
    fake_answer(NULL,"https://fixture.test/still.html",200,"Content-Type: text/html\r\n",FRAMES_MOTION_CHILD(""));
    a=frames_motion_forced_load(FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,
                                "<div style='opacity:.5'><iframe id=g src=still.html style='top:200px'></iframe></div>",
                                "");
    start=frames_motion_start(a);
    framed=s_damage_since.whole[WHOLE_FRAME];
    uint32_t zoom_was=g.zoom;
    frames_motion_forced_frame(start+500,forced_zoom,NULL);
    g.zoom=zoom_was;
    check(a!=NULL && s_damage_since.whole[WHOLE_FRAME]>framed && a->motion.tick.had && ticks_run(a) &&
          a->motion.tick.us<10000,
          "frames motion: the page laid out at another zoom, resizing a frame under a group, beside a frame that "
          "ticks: the paint past the rule is charged to no tick");
    if (a==NULL || !ticks_run(a) || s_damage_since.whole[WHOLE_FRAME]==framed || !a->motion.tick.had)
        printf("  a %d framed %lu had %d tick us %lu\n",a!=NULL,(unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),
               a!=NULL && a->motion.tick.had,a!=NULL ? (unsigned long)a->motion.tick.us : 0ul);
    frames_load_drop();
    return live-before;
}

/* WHAT A FRAME HAS ANSWERED OF ITS PARENT'S ANIMATIONS (frame_motion_seen):
 * the layout of a frame with a tree is an animation's work when its parent
 * was given a tree by an animation's work the frame has not answered, and a
 * frame answers it by looking at its box there, by a layout there, refused
 * or not. A document's first layout, the frame with no tree, is never on
 * its parent's account: it is its arrival's. Each with a small tick of the
 * page's in the same display frame and a paint past the rule, which the
 * frame's whole view under a group forces when the frame's layout is not
 * the animation's, so the tick goes on: a frame navigated after its
 * parent's animation gave the page a tree, a frame born after it, a frame
 * that looked at that tree, was laid out in it, or had its layout there
 * refused, laid out again for its own document, and the ordinary order: a
 * new document, then the parent's tick giving the page a tree that leaves
 * the frame's box alone, then the document's first layout, in one display
 * frame. The true charge, a parent's animation resizing a frame, is
 * frames_motion_charged's; and when the parent's animation resizes a frame
 * whose document changes in the same display frame, before its tree or
 * after it, the new document's first layout is its arrival's and the paint
 * is still charged, by the parent's own layout, whose parts the resize
 * moved (WHOLE_REFUSED). */
#define FRAMES_MOTION_ANSWERED_PAGE FRAMES_MOTION_ROOT_GO "<div id=r></div><div id=gr style='opacity:.5'>"
/* A display frame at `at` whose tick of the page's refuses its parts, so
 * the page is given a tree inside the animation's work; `owes`, when not
 * NULL, owing a layout of its own before it, and its layout refused when
 * `refuse`; the paint inside the rule. */
static void frames_motion_tree_frame(uint64_t at, Page *owes, bool refuse) {
    now_ms=at;
    host_frame();
    host_glass_clean();
    if (owes!=NULL)
        frame_owes(owes);
    tick_refuse_tree=g.page.tree;
    motion_tick();
    tick_refuse_tree=NULL;
    geometry_refuse_doc=refuse && owes!=NULL ? owes->way.doc : NULL;
    (void)frames_lay_all();
    geometry_refuse_doc=NULL;
    host_paint(1000);
    motion_painted();
    frame_close();
}
/* A display frame at the time it is that only paints, inside the rule: a
 * script's layout waits for its paint before an animation's frame begins
 * (motion_unpainted). */
static void frames_motion_paint_once(void) {
    host_frame();
    host_paint(1000);
    motion_painted();
    frame_close();
}
/* The next display frame, at `at`: the page's tick, `owes` owing a layout
 * of its own when not NULL, the frames' layouts, and a paint past the rule.
 * Whether the page's tick goes on, charged nothing. */
static bool frames_motion_tick_survives(uint64_t at, Page *owes) {
    now_ms=at;
    host_frame();
    host_glass_clean();
    motion_tick();
    if (owes!=NULL)
        frame_owes(owes);
    frames_turn();
    frames_resources();
    (void)frames_lay_all();
    ticks_before_paint();
    host_paint((int64_t)(MOTION_COST_MS+50)*1000);
    motion_painted();
    frame_close();
    if (!ticks_run(&g.page) || g.page.motion.tick.us>=10000)
        printf("  tick runs %d had %d us %lu\n",(int)ticks_run(&g.page),(int)g.page.motion.tick.had,
               (unsigned long)g.page.motion.tick.us);
    return g.page.motion.tick.had && ticks_run(&g.page) && g.page.motion.tick.us<10000;
}
/* The page loaded with the small tick and frame a under a group, settled,
 * and given a tree by its tick's work (frames_motion_tree_frame); the
 * animation's start through `start`. With `owes_in` not NULL, frame a owes
 * a layout in that display frame, refused when `refuse`, and is handed back
 * through it. */
static Page *frames_motion_answered_load(uint64_t *start, Page **owes_in, bool refuse) {
    (void)frames_motion_forced_load(FRAMES_MOTION_CHILD(""),FRAMES_MOTION_ANSWERED_PAGE,"</div>");
    relayout(true);
    frames_motion_settle();
    frames_motion_paint_once();
    Page *a=frames_of(&g.page,"a");
    *start=frames_motion_start(&g.page);
    uint64_t given=g.page.motion_tree_given;
    frames_motion_tree_frame(*start+500,owes_in!=NULL ? a : NULL,refuse);
    if (owes_in!=NULL)
        *owes_in=a;
    check(a!=NULL && g.page.motion_tree_given>given && (!refuse || a->frame_judged.refused),
          "frames motion: the page's tick, its parts refused, gives the page a tree inside the animation's work");
    return a;
}
/* A whole view's marks taken alone across `step`: whether it charged one
 * and whether it forced one, the marks before it kept. */
static void frames_motion_marks_of(void (*step)(void), bool *charged, bool *forced) {
    bool charged_was=s_whole_charged, forced_was=s_whole_forced;
    s_whole_charged=s_whole_forced=false;
    step();
    *charged=s_whole_charged;
    *forced=s_whole_forced;
    s_whole_charged=s_whole_charged || charged_was;
    s_whole_forced=s_whole_forced || forced_was;
}
static void frames_motion_lay_step(void) {
    frames_resources();
    (void)frames_lay_all();
}
static void frames_motion_turn_lay_step(void) {
    frames_turn();
    frames_motion_lay_step();
}
static size_t frames_motion_answered(void) {
    size_t before=live;
    uint64_t start;
    /* Navigated after the parent's animation gave it a tree. */
    Page *a=frames_motion_answered_load(&start,NULL,false);
    fake_answer(NULL,"https://fixture.test/a2.html",200,"Content-Type: text/html\r\n",FRAMES_MOTION_CHILD(""));
    check(frames_js("document.getElementById('a').contentWindow.location.href='a2.html'"),
          "frames motion: the page sends frame a to a2.html");
    frames_scripts_settle();
    frames_motion_paint_once();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/a2.html") && a->tree==NULL,
          "frames motion: frame a has a2.html's document, not yet laid out");
    uint64_t framed=s_damage_since.whole[WHOLE_FRAME];
    bool survives=frames_motion_tick_survives(now_ms>start+600 ? now_ms+100 : start+600,NULL);
    check(a!=NULL && a->tree!=NULL && s_damage_since.whole[WHOLE_FRAME]>framed && survives,
          "frames motion: a frame navigated after its parent's animation gave the page a tree: its new document's "
          "first layout under a group is no animation's, and the page's small tick goes on past a paint over the rule");
    frames_load_drop();
    /* Born after the parent's animation gave it a tree. */
    (void)frames_motion_answered_load(&start,NULL,false);
    fake_answer(NULL,"https://fixture.test/n.html",200,"Content-Type: text/html\r\n",FRAMES_MOTION_CHILD(""));
    check(frames_js("var f=document.createElement('iframe');f.id='n';f.src='n.html';"
                    "document.getElementById('gr').appendChild(f)"),
          "frames motion: the page adds frame n under its group");
    frames_scripts_settle();
    relayout(true);
    frames_motion_paint_once();
    Page *n=frames_of(&g.page,"n");
    check(n!=NULL && n->tree==NULL && n->parent==&g.page,"frames motion: frame n is born, not yet laid out");
    framed=s_damage_since.whole[WHOLE_FRAME];
    survives=frames_motion_tick_survives(now_ms>start+600 ? now_ms+100 : start+600,NULL);
    n=frames_of(&g.page,"n");
    check(n!=NULL && n->tree!=NULL && s_damage_since.whole[WHOLE_FRAME]>framed && survives,
          "frames motion: a frame born after its parent's animation gave the page a tree: its first layout under a "
          "group is no animation's, and the page's small tick goes on past a paint over the rule");
    frames_load_drop();
    /* Looked at its box in that tree, laid out in it, and refused there:
     * each answers it, so a layout for its own document after is not the
     * animation's. */
    static const char *const answers[]={"looked at its unchanged box in it","was laid out in it",
                                        "had its layout refused in it"};
    for (int i=0;i<3;i++) {
        Page *owes=NULL;
        a=frames_motion_answered_load(&start,i>0 ? &owes : NULL,i==2);
        framed=s_damage_since.whole[WHOLE_FRAME];
        survives=frames_motion_tick_survives(start+600,a);
        char what[240];
        os64_snprintf(what,sizeof(what),"frames motion: a frame that %s, then owing a layout for its own document: "
                      "its layout under a group is no animation's, and the page's small tick goes on",answers[i]);
        check(a!=NULL && a->tree!=NULL && !a->frame_judged.refused && s_damage_since.whole[WHOLE_FRAME]>framed &&
              survives,what);
        frames_load_drop();
    }
    /* Both in one display frame: the parent's animation resizes frame a,
     * whose document changes before the animation's tree, then after it.
     * The frame's mark is read alone (frames_motion_marks_of): forced both
     * times; the charge is the parent's own mark (WHOLE_REFUSED). */
    for (int after=0;after<2;after++) {
        (void)frames_motion_forced_load(FRAMES_MOTION_CHILD(""),"<div style='opacity:.5'>" FRAMES_MOTION_WIDEN("a"),
                                        "</div>");
        relayout(true);
        frames_motion_settle();
        start=frames_motion_start(&g.page);
        check(frames_js("document.getElementById('a').src='about:blank'"),"frames motion: the page sends frame a to about:blank");
        if (!after)
            frames_turn();
        frames_motion_paint_once();
        a=frames_of(&g.page,"a");
        int32_t width=a!=NULL ? a->laid_width : 0;
        uint64_t refused=s_damage_since.whole[WHOLE_REFUSED];
        framed=s_damage_since.whole[WHOLE_FRAME];
        now_ms=start+500;
        host_frame();
        host_glass_clean();
        motion_tick();
        bool charged, forced;
        frames_motion_marks_of(after ? frames_motion_turn_lay_step : frames_motion_lay_step,&charged,&forced);
        a=frames_of(&g.page,"a");
        bool blank=a!=NULL && os64_streq(a->way.url,"about:blank") && a->tree!=NULL;
        ticks_before_paint();
        host_paint((int64_t)(MOTION_COST_MS+50)*1000);
        motion_painted();
        frame_close();
        check(blank && s_damage_since.whole[WHOLE_FRAME]>framed && s_damage_since.whole[WHOLE_REFUSED]>refused &&
              !charged && forced && motion_next()==YONDER_NEVER,
              after ? "frames motion: the parent's animation resizing a frame, then its new document: the document's "
                      "first layout is its arrival's, and the paint is charged by the parent's own mark"
                    : "frames motion: a frame's new document, then the parent's animation resizing it: the document's "
                      "first layout is its arrival's, and the paint is charged by the parent's own mark");
        if (!blank || charged || !forced || motion_next()!=YONDER_NEVER)
            printf("  blank %d width %d->%d charged %d forced %d framed %lu refused %lu next %lu\n",(int)blank,
                   (int)width,a!=NULL ? (int)a->laid_width : 0,(int)charged,(int)forced,
                   (unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),
                   (unsigned long)(s_damage_since.whole[WHOLE_REFUSED]-refused),(unsigned long)motion_next());
        frames_load_drop();
    }
    /* The ordinary order: a parent whose tick gives it a tree each display
     * frame (its parts refused, a layout standing in for it that leaves
     * every box laid out alike, so its parts are marked), a frame under its
     * group given a new document, then the tick's tree, then the
     * document's first layout in the same display frame, the paint past
     * the rule. The first layout is the document's arrival's: its whole
     * view is forced, and the parent's tick goes on. */
    (void)frames_motion_forced_load(FRAMES_MOTION_CHILD(""),FRAMES_MOTION_ANSWERED_PAGE,"</div>");
    relayout(true);
    frames_motion_settle();
    start=frames_motion_start(&g.page);
    check(frames_js("document.getElementById('a').src='about:blank'"),"frames motion: the page sends frame a to about:blank");
    frames_turn();
    frames_motion_paint_once();
    a=frames_of(&g.page,"a");
    bool fresh=a!=NULL && os64_streq(a->way.url,"about:blank") && a->tree==NULL;
    uint64_t refused=s_damage_since.whole[WHOLE_REFUSED], given=g.page.motion_tree_given;
    framed=s_damage_since.whole[WHOLE_FRAME];
    now_ms=start+500;
    host_frame();
    host_glass_clean();
    tick_refuse_tree=g.page.tree;
    motion_tick();
    tick_refuse_tree=NULL;
    bool built=g.page.motion_tree_given>given;
    bool charged, forced;
    frames_motion_marks_of(frames_motion_turn_lay_step,&charged,&forced);
    ticks_before_paint();
    host_paint((int64_t)(MOTION_COST_MS+50)*1000);
    motion_painted();
    frame_close();
    a=frames_of(&g.page,"a");
    bool goes_on=g.page.motion.tick.had && ticks_run(&g.page) && g.page.motion.tick.us<10000;
    check(fresh && built && a!=NULL && a->tree!=NULL && s_damage_since.whole[WHOLE_REFUSED]==refused &&
          s_damage_since.whole[WHOLE_FRAME]>framed && !charged && forced && goes_on,
          "frames motion: a frame's new document, then the parent's tick giving the page a tree that leaves the "
          "frame's box alone, then the document's first layout: it is the arrival's, and the parent's tick goes on "
          "past a paint over the rule");
    if (!built || charged || !forced || !goes_on || s_damage_since.whole[WHOLE_REFUSED]!=refused)
        printf("  fresh %d built %d charged %d forced %d framed %lu refused %lu tick had %d us %lu runs %d\n",
               (int)fresh,(int)built,(int)charged,(int)forced,(unsigned long)(s_damage_since.whole[WHOLE_FRAME]-framed),
               (unsigned long)(s_damage_since.whole[WHOLE_REFUSED]-refused),(int)g.page.motion.tick.had,
               (unsigned long)g.page.motion.tick.us,(int)ticks_run(&g.page));
    frames_load_drop();
    return live-before;
}

/* A FRAME'S CONTROLS FOLLOW ITS TICK: a tick that moves a frame's boxes,
 * with no layout, owes its controls' widgets a place, which the frames'
 * controls' step of the same display frame answers: a field a transform
 * moves, in the frame's own display frame and in the tick that brings it
 * to now as it comes into view, and a field in a frame inside one whose
 * tick moves the inner frame; and the root's tick moving the iframe, whose
 * place of every widget takes the frame's. The cost pinned: a moving
 * frame owes no place while no frame has a control. */
#define FRAMES_MOTION_SLIDES(sel) "<style>@keyframes sl{to{transform:translateX(100px)}}" sel \
    "{animation:sl 1s linear infinite}</style>"

/* Whether `fw`'s widget is where placing every widget again puts it, that
 * place's left edge left in `x`. */
static bool frames_motion_widget_placed(FormWidget *fw, int32_t *x) {
    os64_gui_rect_t had=fw->w->bounds, clip=fw->w->clip;
    bool hidden=fw->w->hidden;
    forms_place();
    *x=fw->w->bounds.x;
    bool same=hidden==fw->w->hidden && os64_memcmp(&had,&fw->w->bounds,sizeof(had))==0 &&
              os64_memcmp(&clip,&fw->w->clip,sizeof(clip))==0;
    if (!same) printf("  widget at %d,%d, placed again at %d,%d\n",had.x,had.y,fw->w->bounds.x,fw->w->bounds.y);
    return same;
}

/* One display frame at `at` up to its paint, as the window loop runs it
 * with nothing for a layout to do: the animations, the work before the
 * paint, the frames' controls' step. */
static void frames_motion_controls_frame(uint64_t at) {
    now_ms=at;
    host_frame();
    motion_tick();
    ticks_before_paint();
    forms_frames_turn();
}
static void frames_motion_controls_painted(void) {
    host_paint(0);
    motion_painted();
    frame_close();
}

/* What owes a frame's controls a place without a layout of the root
 * (frame_forms_moved). One owed it is not staged: a frame whose layout
 * discards its tree to retry in the room it held, the retry refused,
 * which takes a frame's layout coming back incomplete (the text
 * engine's budget spent), and the host stages that only for the page on
 * screen (reclaim-retry-strikes-nothing in the motion mutants says the
 * same). */
static size_t frames_motion_controls(void) {
    size_t before=live;
    Page *a=fi_page("","https://fixture.test/f.html",
                    FI_W_CHILD FRAMES_MOTION_SLIDES("#f1") "<input id=f1><p id=log></p>",true);
    frames_motion_settle();
    FormWidget *fw=fi_widget(a,"f1");
    uint64_t start=frames_motion_start(a);
    int32_t was=0, x=0;
    check(a!=NULL && a->moving && start!=0 && fw!=NULL && !fw->w->hidden && frames_motion_widget_placed(fw,&was),
          "frames motion: a frame whose field a transform moves, its widget placed");
    uint64_t laid=s_frames_laid;
    const flow_tree_t *tree=g.page.tree;
    frames_motion_controls_frame(start+1500);
    bool ticked=a!=NULL && a->motion.tick.began==start+1500;
    check(ticked && fw!=NULL && frames_motion_widget_placed(fw,&x) && x!=was && s_frames_laid==laid &&
          g.page.tree==tree,
          "frames motion: a frame's tick moving its field places the field's widget in that display frame, "
          "with no layout");
    frames_motion_controls_painted();
    /* Out of view while it does not tick, then back: the tick before the
     * paint brings it to now, and places the field as it moves it. */
    scroll_to(0,1200);
    frames_motion_controls_painted();
    scroll_to(0,0);
    now_ms=start+2750;
    was=fw!=NULL ? fw->w->bounds.x : 0;
    ticks_before_paint();
    forms_frames_turn();
    check(fw!=NULL && frames_motion_widget_placed(fw,&x) && x!=was && s_frames_laid==laid,
          "frames motion: the tick bringing a frame come into view to now places its field's widget");
    frames_load_drop();

    /* A field in a frame inside the frame whose tick moves it. */
    fake_answer(NULL,"https://fixture.test/i.html",200,FI_HTML_TYPE,FI_W_CHILD "<input id=g1><p id=log></p>");
    a=fi_page("","https://fixture.test/m.html",
              "<style>html,body{margin:0}iframe{border:0;width:150px;height:60px}</style>" FRAMES_MOTION_SLIDES("#m")
              "<div id=m><iframe id=i src=i.html></iframe></div>",true);
    fi_settle();
    frames_motion_settle();
    Page *in=a!=NULL ? frames_of(a,"i") : NULL;
    fw=fi_widget(in,"g1");
    start=frames_motion_start(a);
    check(a!=NULL && a->moving && start!=0 && fw!=NULL && !fw->w->hidden && frames_motion_widget_placed(fw,&was),
          "frames motion: a field in a frame inside a moving frame, its widget placed");
    laid=s_frames_laid;
    frames_motion_controls_frame(start+1500);
    check(a!=NULL && a->motion.tick.began==start+1500 && fw!=NULL && frames_motion_widget_placed(fw,&x) && x!=was &&
          s_frames_laid==laid,
          "frames motion: a frame's tick moving the frame inside it places that frame's field's widget");
    frames_motion_controls_painted();
    frames_load_drop();

    /* The root's tick moving the iframe of a frame with a field: the
     * root's place of every widget takes the frame's too. */
    a=fi_page(FRAMES_MOTION_SLIDES("#a"),"https://fixture.test/f.html",FI_W_CHILD "<input id=f1><p id=log></p>",true);
    relayout(true);
    frames_motion_settle();
    fw=fi_widget(a,"f1");
    check(a!=NULL && fw!=NULL && !fw->w->hidden && tick_next()!=YONDER_NEVER && frames_motion_widget_placed(fw,&was),
          "frames motion: a frame whose iframe the root's transform moves, its field's widget placed");
    laid=s_frames_laid;
    uint64_t moves=s_ticks_moved;
    frames_motion_controls_frame(tick_next()+500);
    check(s_ticks_moved>moves && fw!=NULL && frames_motion_widget_placed(fw,&x) && x!=was && s_frames_laid==laid,
          "frames motion: the root's tick moving a frame's iframe places the frame's field's widget");
    frames_motion_controls_painted();
    frames_load_drop();

    /* Moving, and no frame with a control: nothing owed. */
    a=fi_page("<input id=p1 style=position:absolute;left:400px;top:20px>","https://fixture.test/go.html",
              FRAMES_MOTION_CHILD("") FRAMES_MOTION_GO,true);
    frames_motion_settle();
    start=frames_motion_start(a);
    uint64_t places=s_frame_forms_places;
    now_ms=start+1500;
    host_frame();
    motion_tick();
    bool owed=s_frame_forms_place || (a!=NULL && a->fw_place_owed);
    forms_frames_turn();
    check(a!=NULL && a->moving && a->motion.tick.began==start+1500 && g.page.frames_with_controls==0 && !owed &&
          s_frame_forms_places==places,
          "frames motion: a frame's tick owes no place while no frame has a control");
    frames_motion_controls_painted();
    frames_load_drop();
    return live-before;
}

/* A FRAME'S TRANSITION EVENTS, the reset idiom in its own realm
 * (TRANSITIONS.md § 8): a listener on #a's transitionend that reads layout
 * lays the frame out inside the frame's update step, which cancels #b's
 * transition; that step never listed the cancel, so the frame's Page is
 * not settled (transitions_stepped), and the next display frame's step
 * sends #b's cancel at the time it was cancelled, after #a's end. A pass
 * here is the window loop's, in its order: the display frame's start, the
 * turns, the settle, the motion's tick, the frames' gathering (a task may
 * have written into the frame's document) and their layouts, and the
 * paint. */
static void frames_tr_pass(uint64_t at) {
    now_ms=at;
    host_frame();
    bool ready=transitions_ready();
    (void)turns_pass();
    if (transitions_settle_owed(ready)) transitions_settle();
    motion_tick();
    frames_resources();
    (void)frames_lay_all();
    ticks_before_paint();
    host_paint(1000);
    motion_painted();
    frame_close();
}
static size_t frames_motion_transition_events(void) {
    size_t before=live;
    fake_answer(NULL,"https://fixture.test/f.html",200,"Content-Type: text/html\r\n",
        "<style>html,body{margin:0}#a{transition:width 100ms linear;width:100px;height:10px}"
        "#b{transition:width 200ms linear;width:100px;height:10px}#a.off,#b.off{width:300px}</style>"
        "<div id=a></div><div id=b></div><p id=log>-</p><script>var L=document.getElementById('log');"
        "for(const id of ['a','b'])for(const t of ['transitionrun','transitionstart','transitionend',"
        "'transitioncancel'])document.getElementById(id).addEventListener(t,e=>{L.textContent+=id+'.'+"
        "e.type.slice(10)+':'+e.elapsedTime+'|'});"
        "document.getElementById('a').addEventListener('transitionend',()=>{var b=document.getElementById('b');"
        "b.style.transition='none';b.style.width='100px';void b.offsetWidth;b.style.transition='';});</script>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_motion_settle();
    uint64_t at=now_ms;
    check(frames_js("var d=document.getElementById('a').contentWindow.document;"
                    "d.getElementById('a').className='off';d.getElementById('b').className='off'"),
          "frames motion transitions: the frame's two class changes");
    for (int i=1;i<=20;i++)
        frames_tr_pass(at+(uint64_t)i*20);
    Page *a=frames_of(&g.page,"a");
    const char *got=a!=NULL ? frames_text_in(a,"log") : "(no frame)";
    check(os64_streq(got,"-a.run:0|a.start:0|b.run:0|b.start:0|a.end:0.1|b.cancel:0.1|"),
          "frames motion transitions: the cancel a listener's read made, at its time, after the end");
    if (!os64_streq(got,"-a.run:0|a.start:0|b.run:0|b.start:0|a.end:0.1|b.cancel:0.1|"))
        printf("  log %s\n",got);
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
        frames_motion_gone_frame,frames_motion_events_shown,frames_motion_events_scrolled,frames_motion_list,
        frames_motion_ticks,frames_motion_layouts,frames_motion_three,frames_motion_hidden,frames_motion_unseen,
        frames_motion_unseen_animated,frames_motion_over,
        frames_motion_root_moves,frames_motion_refused,frames_motion_nested,frames_motion_part,
        frames_motion_steady,frames_motion_settings,frames_motion_own_root,frames_motion_own_frames,
        frames_motion_unrecorded,frames_motion_own_last,frames_motion_refused_layout,frames_motion_owed_later,frames_motion_counts,
        frames_motion_struck,frames_motion_came_in_refused,frames_motion_step_script,frames_motion_asked_in_step,
        frames_motion_scrolls,frames_motion_two_levels,frames_motion_stamp_view,frames_motion_grouped,
        frames_motion_resets,frames_motion_forced,frames_motion_charged,frames_motion_answered,frames_motion_controls,
        frames_motion_transition_events,frames_motion_freed_between,frames_motion_past_the_depth,
        frames_motion_reclaimed};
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
        "frames motion: the frame hidden by its visibility's drop returns the heap",
        "frames motion: the frame shown and hidden by an animation's drop returns the heap",
        "frames motion: the paused frame's drop returns the heap",
        "frames motion: the page's moving boxes' drop returns the heap",
        "frames motion: the refused tick's drop returns the heap",
        "frames motion: the nested frame's drop returns the heap",
        "frames motion: the small box's drop returns the heap",
        "frames motion: the steady groups' drop returns the heap",
        "frames motion: the settings' drop returns the heap",
        "frames motion: the own costs' drop returns the heap",
        "frames motion: the two frames' costs' drop returns the heap",
        "frames motion: the ticks not taken's drop returns the heap",
        "frames motion: the own last layouts' drop returns the heap",
        "frames motion: the refused layout's drop returns the heap",
        "frames motion: the later layout's drop returns the heap",
        "frames motion: the counts' drop returns the heap",
        "frames motion: the struck places' drop returns the heap",
        "frames motion: the tick refused coming in's drop returns the heap",
        "frames motion: the update step's scripts' drop returns the heap",
        "frames motion: the frames asked in a step's drop returns the heap",
        "frames motion: the scrolls' drop returns the heap",
        "frames motion: the two levels' drop returns the heap",
        "frames motion: the stamp's view's drop returns the heap",
        "frames motion: the groups' drop returns the heap",
        "frames motion: the resets' drop returns the heap",
        "frames motion: the forced whole views' drop returns the heap",
        "frames motion: the charged whole views' drop returns the heap",
        "frames motion: the answered trees' drop returns the heap",
        "frames motion: the moving controls' drop returns the heap",
        "frames motion: the transition events' drop returns the heap",
        "frames motion: the frame freed between the parts' drop returns the heap",
        "frames motion: the chain past the bound's drop returns the heap",
        "frames motion: the trees let go for the room's drop returns the heap"};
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
