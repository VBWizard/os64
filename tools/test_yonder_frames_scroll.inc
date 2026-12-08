/* A FRAME'S DAMAGE AND SCROLL (IFRAME.md § The Page tree, F.9.4; yonder.c's
 * frames_mark, wheel_in, frame_bars): what a frame's document marks lands
 * where it shows, less its scroll and cut to its content box, or the whole
 * view under an effect, through a frame inside a frame and a scrolled
 * container, where the climb a frame's controls are placed by agrees with
 * it; the wheel scrolls the frame under the pointer while it can,
 * then its parent, passing over a frame drawn through a matrix or past the
 * paint's depth but not one a transform only moves; `scrolling=no`, set
 * in markup or by script, and a hidden root keep it still, the answer
 * kept and not looked up at each paint or notch; its bars are drawn over
 * it, the thumb on its track; a fragment scrolls it; a relayout holds its
 * scroll inside its document. The parent and child are
 * test_yonder_frames_paint.inc's: the content box is 200 by 100 at
 * 104,54, the child 530 tall, so it scrolls 430. */
static bool frames_reach_is(int32_t x, int32_t y, int32_t w, int32_t h) {
    os64_gui_rect_t v=g.view.bounds;
    return s_parts_reach.x==v.x+x && s_parts_reach.y==v.y+y && s_parts_reach.w==w && s_parts_reach.h==h;
}
/* A notch of the wheel at the view point (x, y), as the window delivers it. */
static void frames_wheel(int32_t x, int32_t y, int32_t notches) {
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_MOUSE_WHEEL};
    ev.mouse.x=g.view.bounds.x+x; ev.mouse.y=g.view.bounds.y+y; ev.mouse.dy=notches;
    (void)view_event(&g.view,&g.ui,&ev);
}
/* Whether any pixel of the column x, from y0 to y1, is not `colour`. */
static bool frames_column_differs(const uint32_t *px, int32_t x, int32_t y0, int32_t y1, uint32_t colour) {
    for (int32_t y=y0;y<y1;y++)
        if (frames_px(px,x,y)!=colour) return true;
    return false;
}
static void frames_scroll_round(void);
static void frames_scroll_cases(void) {
    if (!s_frames_switch)
        return;
    uint64_t started_cycles=s_started_cycles;
    int64_t started_us=s_started_us, step_was=clock_step;
    frames_scroll_round();
    s_started_cycles=started_cycles; s_started_us=started_us; clock_step=step_was;
}
static void frames_scroll_round(void) {
    const char *html_type="Content-Type: text/html\r\n";
    frames_budget(false);
    int32_t step=3*line_step();

    /* A part of the frame's document lands where it shows. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe><div style=height:2000px></div>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    Page *a=frames_of(&g.page,"a");
    if (a==NULL || a->tree==NULL) {
        check(false,"frames scroll: the frame is laid out");
        frames_load_drop();
        return;
    }
    uint32_t parts=s_damage_since.parts_frame, whole=s_damage_since.whole[WHOLE_FRAME];
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    doc_mark(a,(os64_gui_rect_t){10,10,20,20});
    check(s_damage_since.parts_frame==parts+1 && frames_reach_is(114,64,20,20),
          "frames scroll: a part of a frame's document is marked where it shows in the page");
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    doc_mark(a,(os64_gui_rect_t){190,90,50,50});
    check(frames_reach_is(294,144,10,10),"frames scroll: cut to the frame's content box");
    parts=s_damage_since.parts_frame;
    doc_mark(a,(os64_gui_rect_t){0,300,10,10});
    check(s_damage_since.parts_frame==parts && s_damage_since.whole[WHOLE_FRAME]==whole,
          "frames scroll: a part outside the frame's view marks nothing");
    check(frame_scroll_set(a,(flow_point_t){0,5}),"frames scroll: the frame scrolled by 5");
    scroll_to(0,20);
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    doc_mark(a,(os64_gui_rect_t){10,10,20,20});
    check(frames_reach_is(114,64-5-20,20,20),"frames scroll: less the frame's scroll and the parent's");
    scroll_to(0,0);
    (void)frame_scroll_set(a,(flow_point_t){0,0});

    /* THE WHEEL: over the frame it scrolls the frame, marking its content
     * box and nothing else; the frame is painted at its scroll, its fixed
     * square where it was, and its bar over its right edge. */
    uint64_t scrolled=s_frames_scrolled, painted=s_frames_painted;
    parts=s_damage_since.parts_frame;
    uint32_t whole_scroll=s_damage_since.whole[WHOLE_SCROLL];
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    frames_wheel(150,100,1);
    check(a->frame_scroll.y==step && g.sy==0 && s_frames_scrolled==scrolled+1 &&
          s_damage_since.parts_frame>parts && s_damage_since.whole[WHOLE_SCROLL]==whole_scroll &&
          frames_reach_is(104,54,200,100),
          "frames scroll: the wheel over a frame scrolls the frame and marks its content box");
    uint32_t *px=stand_in_shot();
    check(step>=30 && frames_px(px,106,56)==0x00ff00u && frames_px(px,108,118)==0xffff00u &&
          s_frames_painted==painted+1,
          "frames scroll: the frame is painted at its scroll, its fixed box where it was");
    check(frames_column_differs(px,301,54,154,0x00ff00u) && frames_px(px,250,100)==0x00ff00u,
          "frames scroll: the frame's bar is drawn over its right edge");
    os64_free(px);
    /* At its end the notch goes to the parent; back up, to the frame. */
    (void)frame_scroll_set(a,(flow_point_t){0,430});
    frames_wheel(150,100,1);
    check(a->frame_scroll.y==430 && g.sy==step,"frames scroll: at the frame's end the wheel scrolls the parent");
    scroll_to(0,0);
    frames_wheel(150,100,-1);
    check(a->frame_scroll.y==430-step && g.sy==0,"frames scroll: the wheel back scrolls the frame first");
    frames_wheel(50,400,1);
    check(a->frame_scroll.y==430-step && g.sy==step,"frames scroll: the wheel away from the frame scrolls the parent");
    scroll_to(0,0);
    /* A relayout holds the scroll inside the new document. */
    check(frames_js("document.getElementById('a').contentDocument.getElementById('tall').style.height='20px'"),
          "frames scroll: a parent script shortens the frame's document");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    check(a->tree!=NULL && a->frame_scroll.y==0,"frames scroll: a relayout holds the scroll inside the document");
    frames_load_drop();

    /* A frame a person may not scroll: `scrolling=no`, and a hidden root.
     * The wheel goes to the parent, and no bar is drawn. */
    for (int k=0;k<2;k++) {
        const char *what=k ? "frames scroll: a frame whose root hides its overflow is not scrolled by the wheel"
                           : "frames scroll: a frame with scrolling=no is not scrolled by the wheel";
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
        fake_answer(NULL,"https://fixture.test/h.html",200,html_type,
                    "<style>html{overflow:hidden;background:#00ff00}body{margin:0}</style><div style=height:500px></div>");
        frames_load_page(k ? FRAMES_PAINT_PARENT "<iframe id=a src=h.html></iframe><div style=height:2000px></div>"
                           : FRAMES_PAINT_PARENT "<iframe id=a src=f.html scrolling=no></iframe>"
                             "<div style=height:2000px></div>",
                         "https://fixture.test/page",true);
        frames_paint_settle();
        a=frames_of(&g.page,"a");
        frames_wheel(150,100,1);
        check(a!=NULL && a->tree!=NULL && a->frame_scroll.y==0 && g.sy==step,what);
        scroll_to(0,0);
        px=stand_in_shot();
        /* Below the child's red strip, the column a bar would take. */
        check(!frames_column_differs(px,301,90,154,0x00ff00u),
              k ? "frames scroll: a hidden root draws no bar" : "frames scroll: scrolling=no draws no bar");
        os64_free(px);
        frames_load_drop();
    }

    /* A frame drawn through a matrix, its own box's or a box's round it:
     * the wheel goes to what holds it. A transform that only moves the box
     * (a lightbox's translate, rotate(0), scale(1)) is no matrix, and the
     * wheel scrolls the frame where it is drawn. The wrapper holds the
     * frame's border box at its own corner, so a half turn draws it where
     * it was. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html style='transform:rotate(180deg)'></iframe>"
                     "<div style=height:2000px></div>","https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    frames_wheel(150,100,1);
    check(a!=NULL && a->frame_scroll.y==0 && g.sy==step,
          "frames scroll: the wheel over a turned frame scrolls what holds it");
    scroll_to(0,0);
    frames_load_drop();
    static const struct { const char *transform; bool through, centred; const char *what; } wraps[] = {
        {"rotate(180deg)",true,false,"frames scroll: the wheel over a frame in a turned box scrolls what holds it"},
        {"translate(10px,20px)",false,false,
         "frames scroll: the wheel over a frame in a translated box scrolls the frame"},
        {"translate(-50%,-50%)",false,true,
         "frames scroll: the wheel over a frame in a box centred by translate scrolls the frame"},
        {"rotate(0deg)",false,false,"frames scroll: rotate(0) is no matrix, and the wheel scrolls the frame"},
        {"scale(1)",false,false,"frames scroll: scale(1) is no matrix, and the wheel scrolls the frame"},
    };
    for (size_t k=0;k<sizeof(wraps)/sizeof(wraps[0]);k++) {
        char page[600];
        /* The centred one is a lightbox: fixed at the view's middle, moved
         * back by half its size, so its frame's content box lies at
         * 300,250 to 500,350 in the 800 by 600 view. */
        bool centred=wraps[k].centred;
        snprintf(page,sizeof(page),FRAMES_PAINT_PARENT "<div style='position:%s;left:%s;top:%s;width:208px;"
                 "height:108px;transform:%s'><iframe id=a src=f.html style=left:0;top:0></iframe></div>"
                 "<div style=height:2000px></div>",centred ? "fixed" : "absolute",centred ? "50%" : "100px",
                 centred ? "50%" : "50px",wraps[k].transform);
        fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
        frames_load_page(page,"https://fixture.test/page",true);
        frames_paint_settle();
        a=frames_of(&g.page,"a");
        frames_wheel(centred ? 400 : 160,centred ? 300 : 110,1);
        check(a!=NULL && a->tree!=NULL && (wraps[k].through ? a->frame_scroll.y==0 && g.sy==step
                                                            : a->frame_scroll.y==step && g.sy==0),wraps[k].what);
        scroll_to(0,0);
        frames_load_drop();
    }

    /* The wheel enters no frame the paint does not draw: a script's chain
     * past FRAME_PAINT_DEPTH, each frame filling the last, the levels from
     * that depth down each taller than its box. The deepest drawn takes
     * the notch; none below it moves. */
    frames_load_page("<style>html,body{margin:0;background:#0000ff}</style><p></p>","https://fixture.test/page",true);
    frames_paint_settle();
    const int deep=FRAME_PAINT_DEPTH+4;
    char chain[800];
    snprintf(chain,sizeof(chain),
             "var d=document;for(var i=1;i<=%d;i++){var f=d.createElement('iframe');f.id='k';"
             "f.style.cssText='display:block;border:0;width:300px;height:200px';"
             "(d.body||d.documentElement).appendChild(f);"
             "if(i-1>=%d){var t=d.createElement('div');t.style.height='1000px';(d.body||d.documentElement).appendChild(t)}"
             "d=f.contentDocument;if(d.body)d.body.style.margin='0'}"
             "var t=d.createElement('div');t.style.height='1000px';(d.body||d.documentElement).appendChild(t)",
             deep,FRAME_PAINT_DEPTH);
    check(frames_js(chain),"frames scroll: a script builds a chain of frames past the paint's depth");
    frames_paint_settle();
    g.view.bounds=(os64_gui_rect_t){0,0,800,600};
    frames_wheel(150,100,1);
    int depth=0, moved_at=0, moved=0;
    for (Page *k=frames_of(&g.page,"k");k!=NULL;k=frames_of(k,"k")) {
        depth++;
        if (k->frame_scroll.y!=0) { moved++; moved_at=depth; }
    }
    check(depth==deep && moved==1 && moved_at==FRAME_PAINT_DEPTH,
          "frames scroll: the wheel enters no frame past the paint's depth, the deepest drawn scrolled");
    frames_load_drop();

    /* THE KEPT ANSWER: repaints and notches over an overflowing frame look
     * up no attribute. `scrolling` set on the element is decided again at
     * the frames' turn, the frame's content box marked so the bar goes at
     * once: set here straight on the document, so the mark is the turn's
     * and not a parent relayout's. A script removing it brings the bar
     * back. The child is unscrolled, so its thumb is at the top of its
     * track, over the child's red strip. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe><div style=height:2000px></div>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    uint64_t decided=s_frames_person_decided;
    for (int k=0;k<4;k++) { os64_free(stand_in_shot()); frames_wheel(150,100,1); frames_wheel(150,100,-1); }
    px=stand_in_shot();
    check(a!=NULL && s_frames_person_decided==decided && a->frame_scroll.y==0 && frames_px(px,301,60)==BOX_BAR_THUMB,
          "frames scroll: repaints and notches over a frame decide nothing again");
    os64_free(px);
    parts=s_damage_since.parts_frame;
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    check(a!=NULL && os64_html_set_attr(frames_doc(&g.page),(os64_html_node_t *)a->frame,"scrolling","no",2)==OS64_HTML_OK,
          "frames scroll: scrolling=no set on the element");
    frames_turn();
    check(a!=NULL && a->frame_person==0 && s_damage_since.parts_frame==parts+1 && frames_reach_is(104,54,200,100),
          "frames scroll: scrolling set is decided at the frames' turn, the frame's content box marked");
    px=stand_in_shot();
    check(frames_px(px,301,60)==0xff0000u,"frames scroll: scrolling set takes the bar");
    os64_free(px);
    frames_wheel(150,100,1);
    check(a!=NULL && a->frame_scroll.y==0 && g.sy==step,"frames scroll: scrolling set stops the wheel");
    scroll_to(0,0);
    check(frames_js("document.getElementById('a').removeAttribute('scrolling')"),
          "frames scroll: a parent script removes scrolling");
    frames_turn();
    px=stand_in_shot();
    check(a!=NULL && a->frame_person==(FRAME_PERSON_X|FRAME_PERSON_Y) && frames_px(px,301,60)==BOX_BAR_THUMB,
          "frames scroll: scrolling removed by script brings the bar back");
    os64_free(px);

    /* The thumb keeps to its track: the frame scrolled to its end, then
     * its box made taller while its layout is not run (as when one is
     * refused), so the scroll was clamped to a shorter view than the one
     * painted. The thumb ends at the foot of its track. */
    (void)frame_scroll_set(a,(flow_point_t){0,430});
    check(frames_js("document.getElementById('a').style.height='400px'"),"frames scroll: a parent script makes the frame taller");
    relayout(true);
    px=stand_in_shot();
    check(a!=NULL && a->frame_scroll.y==430 && a->laid_height==100 && frames_px(px,301,200)==BOX_BAR_THUMB,
          "frames scroll: the thumb stays on its track when the view painted outgrew the one laid out");
    os64_free(px);
    frames_load_drop();

    /* A FRAME INSIDE A FRAME: the child's part less its own scroll and its
     * parent frame's, cut to each content box. The inner frame's content
     * box is 100 by 50 at 20,10 in the outer frame's document, so 124,64
     * in the view. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    fake_answer(NULL,"https://fixture.test/n.html",200,html_type,
                "<style>html{background:#00ff00}body{margin:0}iframe{position:absolute;left:20px;top:10px;"
                "width:100px;height:50px;border:0}</style><iframe id=b src=f.html></iframe>"
                "<div style=height:500px></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=n.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    Page *b=a!=NULL ? frames_of(a,"b") : NULL;
    check(b!=NULL && b->tree!=NULL,"frames scroll: a frame inside a frame is laid out");
    if (b!=NULL) {
        s_parts_reach=(os64_gui_rect_t){0,0,0,0};
        doc_mark(b,(os64_gui_rect_t){10,10,20,20});
        check(frames_reach_is(134,74,20,20),"frames scroll: a frame inside a frame marks where it shows");
        (void)frame_scroll_set(b,(flow_point_t){0,4});
        (void)frame_scroll_set(a,(flow_point_t){0,5});
        s_parts_reach=(os64_gui_rect_t){0,0,0,0};
        doc_mark(b,(os64_gui_rect_t){10,10,20,20});
        check(frames_reach_is(134,74-4-5,20,20),"frames scroll: less its own scroll and its parent frame's");
        (void)frame_scroll_set(b,(flow_point_t){0,0});
        (void)frame_scroll_set(a,(flow_point_t){0,30});
        s_parts_reach=(os64_gui_rect_t){0,0,0,0};
        doc_mark(b,(os64_gui_rect_t){0,0,100,50});
        check(frames_reach_is(124,54,100,30),"frames scroll: cut to its parent frame's content box");
    }
    frames_load_drop();

    /* A frame inside a scrolled container: less the container's scroll.
     * The container is positioned, so the frame's box is placed in it, at
     * 104,54 while the container is at its top. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<div id=s style='position:absolute;left:0;top:0;width:400px;height:300px;"
                     "overflow:auto'><iframe id=a src=f.html></iframe><div style=height:2000px></div></div>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    frames_wheel(50,250,1);
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    if (a!=NULL) doc_mark(a,(os64_gui_rect_t){10,10,20,20});
    check(a!=NULL && g.sy==0 && frames_reach_is(114,64-step,20,20),
          "frames scroll: a frame in a scrolled container marks less the container's scroll");
    frames_load_drop();

    /* THE TWO CLIMBS AGREE: a rect of a frame inside a frame inside a
     * scrolled container, every level scrolled, marked by frames_mark and
     * placed by the climb a frame's controls are placed by
     * (frame_climb_take, frame_climb_rect) lands on the same window rect,
     * so neither can drift from the other unseen. The rect is inside every
     * content box, so the cut and the uncut places are one. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    fake_answer(NULL,"https://fixture.test/n.html",200,html_type,
                "<style>html{background:#00ff00}body{margin:0}iframe{position:absolute;left:20px;top:30px;"
                "width:100px;height:50px;border:0}</style><iframe id=b src=f.html></iframe>"
                "<div style=height:500px></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<div id=s style='position:absolute;left:0;top:40px;width:400px;height:300px;"
                     "overflow:auto'><iframe id=a src=n.html></iframe><div style=height:2000px></div></div>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    b=a!=NULL ? frames_of(a,"b") : NULL;
    frames_wheel(50,320,1);
    if (b!=NULL) {
        (void)frame_scroll_set(a,(flow_point_t){0,7});
        (void)frame_scroll_set(b,(flow_point_t){0,4});
    }
    os64_gui_rect_t r={10,10,20,20}, place={0,0,0,0};
    int64_t cut[4]={0,0,0,0};
    FrameClimb climb;
    bool climbed=b!=NULL && b->tree!=NULL && frame_climb_take(b,&climb)==CLIMB_TAKEN &&
                 frame_climb_rect(&climb,&r,cut,false);
    if (climbed) place=frame_climb_place(&climb,r);
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    if (b!=NULL) doc_mark(b,r);
    os64_gui_rect_t view=g.view.bounds;
    check(climbed && step>0 && g.sy==0 && s_parts_reach.w==20 && s_parts_reach.h==20 &&
          s_parts_reach.x==view.x+place.x-g.sx && s_parts_reach.y==view.y+place.y-g.sy && place.w==20 && place.h==20 &&
          cut[0]==place.x && cut[1]==place.y && cut[2]==(int64_t)place.x+20 && cut[3]==(int64_t)place.y+20 &&
          frames_reach_is(134,54+30+10-7-4+40-step,20,20),
          "frames scroll: a frame's controls' climb and frames_mark place a nested frame's rect in a scrolled container alike");
    frames_load_drop();

    /* An effect round the frame marks the whole view. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html style=opacity:0.5></iframe>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    whole=s_damage_since.whole[WHOLE_FRAME];
    if (a!=NULL) doc_mark(a,(os64_gui_rect_t){10,10,20,20});
    check(a!=NULL && s_damage_since.whole[WHOLE_FRAME]==whole+1,
          "frames scroll: under an effect a frame's part marks the whole view");
    frames_load_drop();

    /* A fragment scrolls the frame to its target, and the parent not. The
     * fake fetch matches the whole address it is asked for, fragment and
     * all (libfetch's own drops it before the wire). */
    fake_answer(NULL,"https://fixture.test/g.html#far",200,html_type,
                "<style>html{background:#00ff00}body{margin:0}#far{margin-top:300px;height:10px;background:#ff0000}"
                "</style><div id=far></div><div style=height:500px></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=g.html#far></iframe><div style=height:2000px></div>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    px=stand_in_shot();
    check(a!=NULL && a->frame_scroll.y==300 && g.sy==0 && frames_px(px,150,56)==0xff0000u,
          "frames scroll: a fragment scrolls the frame to its target, the parent not");
    os64_free(px);
    frames_load_drop();
}
