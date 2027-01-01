/* WHAT A FRAME'S SCRIPT READS AND DRAWS (IFRAME.md § The Page tree,
 * F.9.5.1; yonder.c's canvas_damage_mark, pane_canvas, frames_mark): a
 * frame's canvas drawn in its box, by its own script and by its parent's,
 * each drawing marked as a part where it shows, found by the root's one
 * visit of the cluster; a canvas the frame cannot show acknowledged
 * unseen; what its draws keep kept in the frame's paint cache; a part of
 * a frame's document joined with the backdrops of that document it
 * reaches; and what a frame's script reads (frames_reads_round), under a
 * root on screen or not (frames_reads_unshown). The
 * parent is test_yonder_frames_paint.inc's: the content box is 200 by 100
 * at 104,54. */
#define FRAMES_CANVAS_CHILD "<style>html{background:#00ff00}body{margin:0}" \
    "canvas{display:block;width:100px;height:100px}</style><canvas id=c width=50 height=50></canvas>" \
    "<script>var x=document.getElementById('c').getContext('2d');x.fillStyle='#ff0000';" \
    "x.fillRect(0,0,50,50)</script>"
/* Two paints of the whole view in one keep's life, the second a paint of
 * the window after the first, so a canvas drawn smoothed keeps its blocks
 * in the second: what `a`'s paint cache and the window's made over both,
 * and the blocks the canvases kept. */
static void frames_canvas_two_paints(Page *a, uint64_t *frame_made, uint64_t *root_made, uint64_t *kept) {
    os64_draw_ctx_t screen={0};
    screen.surf.width=screen.surf.pitch_px=800; screen.surf.height=600;
    screen.surf.pixels=os64_calloc(800u*600u,sizeof(uint32_t));
    g.paint_cache=yonder_paint_cache_new(32u<<20); g.paint_scratch=yonder_scratch_new();
    uint64_t was=yonder_paint_cache_counts(a->frame_paint_cache).made;
    for (int i=0;i<2;i++) {
        if (i>0) yonder_canvas_keeps_paint(g.canvas_keeps);
        g.ui.dirty=g.view.bounds;
        view_paint(&g.view,&screen,NULL);
    }
    *frame_made=yonder_paint_cache_counts(a->frame_paint_cache).made-was;
    *root_made=yonder_paint_cache_counts(g.paint_cache).made;
    *kept=yonder_canvas_keep_counts(g.canvas_keeps).kept;
    yonder_paint_cache_free(g.paint_cache); g.paint_cache=NULL;
    yonder_scratch_free(g.paint_scratch); g.paint_scratch=NULL;
    yonder_canvas_keeps_free(g.canvas_keeps); g.canvas_keeps=NULL;
    os64_free(screen.surf.pixels);
}
static void frames_geometry_round(void);
static void frames_reads_round(const char *html_type);
static void frames_reads_boxless(const char *html_type);
static void frames_reads_many(const char *html_type);
static void frames_reads_unshown(const char *html_type);
static void frames_reads_owed(const char *html_type);
static void frames_view_cadence(const char *html_type);
static void frames_view_rule(const char *html_type);
static void frames_view_lost(const char *html_type);
static void frames_view_nested(const char *html_type);
static void frames_doc_slot(const char *html_type);
static void frames_observers_parent(const char *html_type);
static void frames_reads_going(const char *html_type);
static void frames_geometry_cases(void) {
    if (!s_frames_switch)
        return;
    uint64_t started_cycles=s_started_cycles;
    int64_t started_us=s_started_us, step_was=clock_step;
    frames_geometry_round();
    s_started_cycles=started_cycles; s_started_us=started_us; clock_step=step_was;
}
static void frames_geometry_round(void) {
    const char *html_type="Content-Type: text/html\r\n";

    /* THE CANVAS: the frame's own script's drawing is drawn in its box. */
    fake_answer(NULL,"https://fixture.test/cv.html",200,html_type,FRAMES_CANVAS_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<canvas id=k width=10 height=10></canvas><iframe id=a src=cv.html></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    Page *a=frames_of(&g.page,"a");
    if (a==NULL || a->tree==NULL || a->frame_host==NULL) {
        check(false,"frames canvas: the frame is laid out with a host");
        frames_load_drop();
        return;
    }
    uint32_t *px=stand_in_shot();
    check(frames_px(px,124,74)==0xff0000u && frames_px(px,250,120)==0x00ff00u,
          "frames canvas: the frame's own script's drawing is drawn in its box");
    os64_free(px);

    /* A parent script draws on the frame's canvas: the root's visit finds
     * it, though the frame's binding holds it, and marks its texels where
     * they show (a texel more on each side), as one part, a canvas's. */
    uint32_t parts=s_damage_since.parts_canvas, whole=s_damage_since.whole[WHOLE_FRAME];
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    check(frames_js("var x=document.getElementById('a').contentDocument.getElementById('c').getContext('2d');"
                    "x.fillStyle='#ffff00';x.fillRect(10,10,5,5)"),
          "frames canvas: a parent script draws on its frame's canvas");
    check(s_damage_since.parts_canvas==parts+1 && s_damage_since.whole[WHOLE_FRAME]==whole &&
          frames_reach_is(122,72,14,14),
          "frames canvas: a parent script's drawing on a frame's canvas is marked where it shows");
    uint64_t marks=s_cost.canvas_marks;
    for (int i=0;i<100;i++)
        (void)frames_js("document.getElementById('a').contentDocument.getElementById('c').getContext('2d')"
                        ".fillRect(10,10,5,5)");
    /* Each pass draws, so each pass's visit marks the canvas again. */
    check(s_cost.canvas_marks>=marks+100,
          "frames canvas: a frame's canvas damaged in 100 passes in a row is marked in each");
    marks=s_cost.canvas_marks;
    check(frames_js("document.getElementById('k').getContext('2d').fillRect(0,0,5,5)") &&
          s_cost.canvas_marks>marks,
          "frames canvas: the root's damaged canvas is marked too");
    px=stand_in_shot();
    check(frames_px(px,129,79)==0xffff00u && frames_px(px,114,64)==0xff0000u,
          "frames canvas: a parent script's drawing is drawn in the frame");
    os64_free(px);
    /* A draw, then a hundred reads of the frame in the same task: the
     * damage is visited once and marked once, whatever the reads make
     * current (yonder_scripts_canvas_touches), and the covered paint's
     * acknowledgement stays on. */
    uint64_t visits=s_canvas_visits;
    marks=s_cost.canvas_marks;
    check(frames_js("var D=document.getElementById('a').contentDocument,c=D.getElementById('c');"
                    "c.getContext('2d').fillRect(10,10,5,5);"
                    "for(var i=0;i<100;i++)c.getBoundingClientRect()") &&
          s_canvas_visits==visits+1 && s_cost.canvas_marks==marks+1 && !s_marked_canvases_lost,
          "frames canvas: a draw then a hundred reads of the frame visits its damage once and marks it once");
    os64_free(stand_in_shot());

    /* The frame's own task draws: marked and drawn the same way. */
    parts=s_damage_since.parts_canvas;
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    check(frames_js("document.getElementById('a').contentWindow.eval(\"setTimeout(function(){"
                    "var x=document.getElementById('c').getContext('2d');x.fillStyle='#ff00ff';"
                    "x.fillRect(30,30,5,5)},0)\")"),
          "frames canvas: the frame sets a timer that draws");
    frames_scripts_settle();
    check(s_damage_since.parts_canvas>parts && frames_reach_is(162,112,14,14),
          "frames canvas: a frame's task's drawing is marked where it shows");
    px=stand_in_shot();
    check(frames_px(px,169,119)==0xff00ffu && frames_px(px,129,79)==0xffff00u,
          "frames canvas: a frame's task's drawing is drawn");
    os64_free(px);

    /* What its smoothed draws keep is kept in the frame's paint cache. */
    uint64_t frame_made=0, root_made=0, kept=0;
    frames_canvas_two_paints(a,&frame_made,&root_made,&kept);
    check(kept>=1 && frame_made>=kept && root_made==0,
          "frames canvas: what a frame's canvas keeps is kept in the frame's paint cache");

    /* A canvas the frame cannot show: out of the frame's own view, then
     * the frame out of the page's view. Each is acknowledged unseen and
     * marks nothing. */
    check(frames_js("var c=document.getElementById('a').contentDocument.getElementById('c');"
                    "c.style.marginTop='300px'"),
          "frames canvas: the canvas moved below the frame's view");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    os64_free(stand_in_shot());
    parts=s_damage_since.parts_canvas;
    uint64_t offview=s_cost.unseen_offview;
    check(frames_js("document.getElementById('a').contentDocument.getElementById('c').getContext('2d')"
                    ".fillRect(0,0,5,5)"),
          "frames canvas: a parent script draws on the canvas out of view");
    check(s_damage_since.parts_canvas==parts && s_cost.unseen_offview==offview+1,
          "frames canvas: a canvas outside the frame's view is acknowledged unseen and marks nothing");
    check(frames_js("var c=document.getElementById('a').contentDocument.getElementById('c');"
                    "c.style.marginTop='0';document.getElementById('a').style.top='2000px';"
                    "document.body.style.height='4000px'"),
          "frames canvas: the frame moved below the page's view");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    os64_free(stand_in_shot());
    parts=s_damage_since.parts_canvas;
    offview=s_cost.unseen_offview;
    check(frames_js("document.getElementById('a').contentDocument.getElementById('c').getContext('2d')"
                    ".fillRect(0,0,5,5)"),
          "frames canvas: a parent script draws in the frame out of view");
    check(s_damage_since.parts_canvas==parts && s_cost.unseen_offview==offview+1,
          "frames canvas: a canvas in a frame out of the page's view is acknowledged unseen");
    /* A frame with no box, then a going one: their canvases mark nothing. */
    check(frames_js("document.getElementById('a').style.cssText='display:none'"),"frames canvas: the frame loses its box");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    os64_free(stand_in_shot());
    parts=s_damage_since.parts_canvas;
    offview=s_cost.unseen_offview;
    check(frames_js("document.getElementById('a').contentDocument.getElementById('c').getContext('2d')"
                    ".fillRect(0,0,5,5)") &&
          s_damage_since.parts_canvas==parts && s_cost.unseen_offview==offview+1,
          "frames canvas: a canvas in a frame with no box is acknowledged unseen and marks nothing");
    parts=s_damage_since.parts_canvas;
    check(frames_js("var x=document.getElementById('a').contentDocument.getElementById('c').getContext('2d');"
                    "document.getElementById('a').remove();x.fillRect(0,0,5,5)") &&
          s_damage_since.parts_canvas==parts,
          "frames canvas: a canvas drawn in a going frame marks nothing");
    check(page_of_doc(page_doc(a))==a,"frames canvas: a removed frame's document still answers its Page, which is alive");
    frames_load_drop();

    /* Eight frames' canvases drawn in each of 100 passes: each visit finds
     * every one's Page by its document's slot (page_of_doc), and none walks
     * the Pages to find one. The visit is asked again after each pass's
     * task, of the damage no paint has spent, and counted alone. */
    fake_answer(NULL,"https://fixture.test/cv.html",200,html_type,FRAMES_CANVAS_CHILD);
    char eight[2048];
    size_t at=(size_t)snprintf(eight,sizeof(eight),"%s",FRAMES_PAINT_PARENT);
    for (int i=0;i<8 && at<sizeof(eight);i++)
        at+=(size_t)snprintf(eight+at,sizeof(eight)-at,"<iframe id=f%d src=cv.html style='left:%dpx;top:%dpx'></iframe>",
                             i,(i%4)*195,50+(i/4)*120);
    frames_load_page(eight,"https://fixture.test/page",true);
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    frames_scripts_settle();
    os64_free(stand_in_shot());
    bool found=true;
    uint64_t walks=0;
    for (int pass=0;pass<100 && found;pass++) {
        found=frames_js("for(var i=0;i<8;i++)document.getElementById('f'+i).contentDocument.getElementById('c')"
                        ".getContext('2d').fillRect(0,0,5,5)");
        uint64_t before=s_page_walks, marked=s_cost.canvas_marks;
        s_nunseen_canvases=0;
        yonder_scripts_canvas_visit_damage(g.page.scripts,canvas_damage_mark,&g.page);
        canvases_unseen_acknowledge(&g.page);
        walks+=s_page_walks-before;
        found=found && s_cost.canvas_marks==marked+8;
    }
    check(found && walks==0,"frames canvas: eight frames' canvases drawn in 100 passes find their Pages with no walk");
    frames_load_drop();

    frames_doc_slot(html_type);
    frames_observers_parent(html_type);
    frames_reads_going(html_type);

    /* A frame that never had a tree (display:none from the start): its
     * canvas's damage is acknowledged unseen, so a later visit has nothing
     * of it left to visit. */
    fake_answer(NULL,"https://fixture.test/cv.html",200,html_type,FRAMES_CANVAS_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=cv.html style=display:none></iframe>",
                     "https://fixture.test/page",true);
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    uint32_t parts_none=s_damage_since.parts_canvas;
    uint64_t offview_none=s_cost.unseen_offview;
    check(a!=NULL && a->tree==NULL &&
          frames_js("document.getElementById('a').contentDocument.getElementById('c').getContext('2d')"
                    ".fillRect(0,0,5,5)") &&
          s_damage_since.parts_canvas==parts_none && s_cost.unseen_offview==offview_none+1,
          "frames canvas: a canvas in a frame that never had a tree is acknowledged unseen and marks nothing");
    frames_load_drop();
    os64_free(s_unseen_canvases);
    s_unseen_canvases=NULL;
    s_nunseen_canvases=s_unseen_cap=0;

    /* A part of a frame's document is joined with each backdrop of that
     * document it reaches, the backdrop's box and what it paints. */
    fake_answer(NULL,"https://fixture.test/bd.html",200,html_type,
                "<style>html{background:#00ff00}body{margin:0}#bd{position:absolute;left:50px;top:20px;"
                "width:60px;height:40px;backdrop-filter:blur(2px)}</style><div id=bd></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=bd.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    if (a==NULL || a->tree==NULL) {
        check(false,"frames backdrop: the frame is laid out");
        frames_load_drop();
        return;
    }
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    doc_mark(a,(os64_gui_rect_t){46,30,2,2});
    os64_gui_rect_t v=g.view.bounds, r=s_parts_reach;
    check(r.x<=v.x+104+46 && r.y<=v.y+54+20 && r.x+r.w>=v.x+104+110 && r.y+r.h>=v.y+54+60,
          "frames backdrop: a part beside a backdrop in the frame's document is joined with it");
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    doc_mark(a,(os64_gui_rect_t){150,80,4,4});
    check(frames_reach_is(254,134,4,4),"frames backdrop: a part out of a backdrop's reach is not joined");
    frames_load_drop();

    frames_reads_round(html_type);
}

/* A read made by one task of the parent's and put in its hidden #r, read
 * back: `A` is frame a's window and `D` its document, `B` and `E` frame
 * b's (each null with no such frame). `expr` is an expression. The tasks
 * already owed run first, since a frame's view step takes a turn of the
 * rotation as any task does and would take this one's. */
static const char *frames_read(const char *expr) {
    frames_scripts_settle();
    char code[6000];
    snprintf(code,sizeof(code),"var fa=document.getElementById('a'),fb=document.getElementById('b'),"
             "A=fa&&fa.contentWindow,D=A&&A.document,B=fb&&fb.contentWindow,E=B&&B.document;"
             "document.getElementById('r').textContent=String(%s)",expr);
    return frames_js(code) ? probe_text_of("r") : "(no turn)";
}
/* A frame's document for the reads: #b at 300 (its top margin), read by
 * a script while the document is parsed, a scroller #s, more than the
 * frame's view, and a log of what its view announces. */
#define FRAMES_READS_CHILD "<style>html{background:#00ff00}body{margin:0}#b{margin-top:300px;width:50px;height:20px}" \
    "#s{width:80px;height:50px;overflow:auto}#s div{height:200px}#tall{height:1000px}</style>" \
    "<div id=b></div><script>var early=[document.getElementById('b').getBoundingClientRect().top," \
    "document.documentElement.clientWidth]</script><div id=s><div></div></div><div id=tall></div>" \
    "<script>var heard=[];addEventListener('resize',function(){heard.push('resize:'+innerWidth)});" \
    "addEventListener('scroll',function(){heard.push('scroll:'+scrollY)});" \
    "var m=matchMedia('(min-width:250px)');m.addEventListener('change',function(){heard.push('change:'+m.matches)})</script>"
static void frames_reads_settle(void) {
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    frames_scripts_settle();
}
/* WHAT A FRAME'S SCRIPT READS (F9F_RULINGS.md; yonder.c's frame_current,
 * frame_view, frame_view_turn): the frame's own layout, made current with
 * its chain on a read and charged to it, its view its content box, its
 * scroll its own; what its view announces, once, when something it could
 * hear moved; a frame with no box read at 0 by 0 and never painted; the
 * costs counted. */
static void frames_reads_round(const char *html_type) {
    /* Ranges on, so a frame's range reads reach its text rects. */
    bool had_ranges=s_ranges;
    s_ranges=true;
    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,FRAMES_READS_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a src=g.html></iframe>",
                     "https://fixture.test/page",true);
    frames_reads_settle();
    Page *a=frames_of(&g.page,"a");
    if (a==NULL || a->tree==NULL || a->frame_host==NULL) {
        check(false,"frames reads: the frame is laid out with a host");
        frames_load_drop();
        s_ranges=had_ranges;
        return;
    }
    check(os64_streq(frames_read("A.early"),"300,200"),
          "frames reads: a frame's script read while its document is parsed measures it at its box's size");
    check(os64_streq(frames_read("[A.innerWidth,A.innerHeight,A.heard.join(' ')]"),"200,100,"),
          "frames reads: a frame's view is its content box, and its first layout announces nothing");
    uint64_t laid=s_frames_laid;
    check(os64_streq(frames_read("D.getElementById('b').getBoundingClientRect().top"),"300") && s_frames_laid==laid,
          "frames reads: a frame's box read with nothing changed lays nothing out");
    check(os64_streq(frames_read("(D.getElementById('b').style.marginTop='310px',"
                                 "D.getElementById('b').getBoundingClientRect().top)"),"310") &&
          s_frames_laid==laid+1,
          "frames reads: a parent's write read back through the frame lays the frame out once, on the read");

    /* At another zoom the view is the same in CSS pixels, and so is the box. */
    laid=s_frames_laid;
    g.zoom=2000;
    check(os64_streq(frames_read("[A.innerWidth,A.innerHeight,D.getElementById('b').getBoundingClientRect().top]"),
                     "200,100,310") && s_frames_laid==laid+1 && a->laid_zoom==2000 && a->laid_width==400,
          "frames reads: at twice the zoom a frame's view and boxes read the same CSS pixels");
    g.zoom=1000;
    check(os64_streq(frames_read("[A.innerWidth,D.getElementById('b').getBoundingClientRect().top]"),"200,310") &&
          a->laid_zoom==1000,
          "frames reads: back at the first zoom they read the same");
    frames_reads_settle();

    /* Its own scroll: the viewport's, and an element's. */
    uint64_t steps=s_frames_view_steps;
    check(os64_streq(frames_read("(A.scrollTo(0,250),[A.scrollY,D.getElementById('b').getBoundingClientRect().top])"),
                     "250,60") && a->frame_scroll.y==250,
          "frames reads: a frame's scrollTo moves its own view, and its boxes read from there");
    check(os64_streq(frames_read("(D.getElementById('s').scrollTop=30,D.getElementById('s').scrollTop)"),"30"),
          "frames reads: an element's scrollTop in a frame scrolls its own box");
    check(os64_streq(frames_read("[D.elementFromPoint(10,70).id,String(D.elementFromPoint(10,150))]"),"b,null"),
          "frames reads: elementFromPoint in a frame finds its element in its view, and none past it");
    frames_scripts_settle();
    check(os64_streq(frames_read("A.heard.join(' ')"),"scroll:250") && s_frames_view_steps>steps &&
          !a->frame_view_owed && g.page.frames_view_owed==0,
          "frames reads: a frame's scroll is announced once, in its turn");
    /* An image map in the frame: its elementFromPoint answers the area, as
     * the page on screen's does (element_in). Placed out of flow at the
     * frame's scroll, and taken away after, so nothing else moves. */
    check(os64_streq(frames_read("(D.body.insertAdjacentHTML('beforeend',\"<img id=m usemap=#mm style="
                                 "'position:absolute;left:0;top:250px;display:block;width:40px;height:40px'>"
                                 "<map name=mm><area id=ar coords='0,0,20,20' href=/x></map>\"),"
                                 "[D.elementFromPoint(5,5).id,D.elementFromPoint(30,30).id])"),"ar,m"),
          "frames reads: elementFromPoint in a frame answers an image map's area, and the picture beside it");
    check(frames_js("var D=document.getElementById('a').contentDocument;D.getElementById('m').remove();"
                    "D.querySelector('map').remove()"),
          "frames reads: the image map is taken away");

    /* Its box made wider: one resize, and the media list that moved. */
    check(frames_js("document.getElementById('a').style.width='300px'"),"frames reads: the parent widens the frame");
    frames_reads_settle();
    check(a->laid_width==300 && os64_streq(frames_read("[A.innerWidth,A.heard.join(' ')]"),
                                           "300,scroll:250 resize:300 change:true"),
          "frames reads: a frame made wider hears one resize and its media list's change");

    /* Quiet: display frames with nothing moved ask the frame nothing. */
    steps=s_frames_view_steps;
    uint64_t reads=s_frames_view_reads;
    laid=s_frames_laid;
    for (int i=0;i<16;i++) {
        (void)script_turn();
        frames_turn();
        (void)frames_lay_all();
    }
    check(s_frames_view_steps==steps && s_frames_view_reads==reads && s_frames_laid==laid &&
          g.page.frames_view_owed==0,
          "frames reads: display frames with nothing moved ask a frame's view nothing");

    /* The two cross-realm reads: a parent's function reading its child's
     * box, called from the child; a child reading its parent's. */
    check(frames_js("window.measure=function(){return document.getElementById('a').contentDocument"
                    ".getElementById('b').getBoundingClientRect().top+document.getElementById('a').contentWindow.scrollY}"),
          "frames reads: the parent defines a function that reads the frame");
    check(frames_js("document.getElementById('a').contentWindow.eval(\"setTimeout(function(){"
                    "document.getElementById('b').style.marginTop='330px';"
                    "parent.document.getElementById('r').textContent=String(parent.measure())},0)\")"),
          "frames reads: the frame sets a timer that calls it");
    frames_scripts_settle();
    check(os64_streq(probe_text_of("r"),"330"),
          "frames reads: a parent's function called by its frame reads the frame's own current layout");
    check(frames_js("document.getElementById('a').contentWindow.eval(\"setTimeout(function(){"
                    "parent.document.getElementById('a').style.top='70px';"
                    "parent.document.getElementById('r').textContent="
                    "String(parent.document.getElementById('a').getBoundingClientRect().top)},0)\")"),
          "frames reads: the frame sets a timer that moves its own frame in the parent");
    frames_scripts_settle();
    check(os64_streq(probe_text_of("r"),"70"),"frames reads: a frame reads its parent's document as laid out now");

    /* A parent's observer step lays out its frame and itself: neither
     * frees a tree the step holds (ASan says). */
    check(frames_js("document.getElementById('r').textContent='observing';"
                    "window.io=new IntersectionObserver(function(){try{var d=document.getElementById('a').contentDocument;"
                    "d.getElementById('b').style.marginTop='340px';"
                    "var t=d.getElementById('b').getBoundingClientRect().top+d.defaultView.scrollY;"
                    "document.getElementById('a').style.left='110px';"
                    "document.getElementById('r').textContent=t+','+document.getElementById('a')"
                    ".getBoundingClientRect().left}catch(e){document.getElementById('r').textContent=e.name+':'+e.message}})"
                    ".observe(document.getElementById('a'))") && os64_streq(probe_text_of("r"),"observing"),
          "frames reads: the parent observes its frame");
    /* The observers' step is the rendering step's, at a display frame. */
    (void)io_turns();
    frames_reads_settle();
    check(os64_streq(probe_text_of("r"),"340,110"),
          "frames reads: a parent's observer callback lays out its frame and itself as it reads");
    /* Its callback would answer the next case's reads for it. */
    check(frames_js("io.disconnect()"),"frames reads: the parent stops observing");
    /* A read never swallows a resize (told_by_reads stops at the frame's
     * first view step): the parent widens the frame, lays it out and reads
     * its innerWidth in one task, and the frame still hears its resize,
     * once. */
    check(frames_js("var f=document.getElementById('a');f.style.width='333px';document.body.offsetWidth;"
                    "document.getElementById('r').textContent=f.contentWindow.innerWidth"),
          "frames reads: the parent widens the frame and reads its innerWidth");
    frames_reads_settle();
    check(os64_streq(frames_read("[A.innerWidth,A.heard.filter(function(h){return h=='resize:333'}).length]"),"333,1"),
          "frames reads: and the frame hears its resize once, the parent's read swallowing nothing");

    /* A read whose layout of the frame is refused (geometry_refuse_layout:
     * only the frame changed, so the root lays nothing out; a node added,
     * since a style's change alone is restyled in the tree it has) reads
     * zeros, as a frame with no box does, never an exception, and so does
     * a read after it with nothing changed (frame_judged); one after the
     * frame changes lays it out. The read is of the frame's document, so
     * it asks the frame's own provider, the door the frame's scripts read
     * through. */
    static const char *const read_b="var D=document.getElementById('a').contentDocument;"
        "document.getElementById('r').textContent=(function(){try{"
        "var b=D.getElementById('b').getBoundingClientRect();return b.width+','+b.height}"
        "catch(e){return e.name}})()";
    static const char *const change_b="var D=document.getElementById('a').contentDocument;"
        "D.body.appendChild(D.createElement('p'))";
    check(frames_js(change_b),"frames reads: the parent changes the frame");
    frames_scripts_settle();
    /* The root made current first (its own read, off the frame's chain),
     * so the refusal is the frame's. */
    check(frames_js("document.body.offsetWidth"),"frames reads: the parent reads its own layout");
    /* The turn's own rendering layout is refused as well, so what the
     * script wrote is the answer, not frames_js's. */
    geometry_refuse_layout=true;
    (void)frames_js(read_b);
    geometry_refuse_layout=false;
    check(os64_streq(probe_text_of("r"),"0,0") && a->frame_judged.refused,
          "frames reads: a read whose layout of the frame is refused reads zeros, not an exception");
    check(frames_js("document.getElementById('r').textContent='-'") && frames_js(read_b) &&
          os64_streq(probe_text_of("r"),"0,0") && a->frame_judged.refused,
          "frames reads: and so does the next read, nothing changed, the refusal standing");
    check(frames_js("var D=document.getElementById('a').contentDocument;"
                    "document.getElementById('r').textContent=(function(){try{"
                    "return '['+D.defaultView.getComputedStyle(D.getElementById('b')).width+']'}"
                    "catch(e){return e.name}})()") &&
          os64_streq(probe_text_of("r"),"[]") && a->frame_judged.refused,
          "frames reads: and getComputedStyle in the frame answers every property empty, not an exception");
    check(frames_js("document.getElementById('r').textContent=(function(){try{"
                    "document.getElementById('a').contentWindow.scrollTo(0,10);return 'quiet'}"
                    "catch(e){return e.name}})()") &&
          os64_streq(probe_text_of("r"),"quiet") && a->frame_judged.refused,
          "frames reads: and the frame's scroll with nothing laid out is quiet, not an exception");
    /* Every other provider a read in the frame reaches answers the empty
     * success of its kind (read_unlaid_answers), with every layout of the
     * frame refused: no element under a point, no rects for a range, an
     * element's scroll quiet at 0, a point outside an SVG shape's fill,
     * and innerText as an element not rendered answers it, its text. */
    geometry_refuse_layout=true;
    /* The root's own layout after the script is refused too, which ends
     * the turn false: the answer is what the script wrote. */
    (void)frames_js("document.getElementById('r').textContent=(function(){try{"
                    "var D=document.getElementById('a').contentDocument,b=D.getElementById('b'),"
                    "N='http://www.w3.org/2000/svg',s=D.createElementNS(N,'svg'),p=D.createElementNS(N,'path');"
                    "p.setAttribute('d','M0 0H10V10H0Z');s.appendChild(p);D.body.appendChild(s);"
                    "var g=D.createRange();g.selectNodeContents(D.body);b.textContent='bee';"
                    "return [String(D.elementFromPoint(1,1)),"
                    "g.getClientRects().length,(b.scrollTop=5,b.scrollTop),p.isPointInFill({x:5,y:5}),b.innerText]"
                    ".join()}catch(e){return e.name+': '+e.message}})()");
    check(os64_streq(probe_text_of("r"),"null,0,0,false,bee") && a->frame_judged.refused,
          "frames reads: and every other read in it answers its kind's empty success, not an exception");
    if (!os64_streq(probe_text_of("r"),"null,0,0,false,bee") || !a->frame_judged.refused)
        fprintf(stderr,"frames reads: unlaid answers '%s', refused %d\n",probe_text_of("r"),a->frame_judged.refused);
    geometry_refuse_layout=false;
    check(frames_js(change_b) && frames_js(read_b) && os64_streq(probe_text_of("r"),"50,20") && !a->frame_judged.refused,
          "frames reads: a read after the frame changes lays it out");
    /* A refusal with no restage owed keeps the frame's tree (a new zoom,
     * its document unchanged, where the refusals above restaged and gave
     * the tree up): the read still answers zeros, never that tree laid out
     * at the old zoom. The root is made current at the new zoom first,
     * with no turn (a turn would lay the frame out too), so the refusal
     * is the frame's. */
    /* #r cleared, so what the read writes is the answer. */
    (void)frames_js("document.getElementById('r').textContent='-'");
    g.zoom=2000;
    check(script_current(g.view.bounds.w>0 ? g.view.bounds.w : 1,g.view.bounds.h>0 ? g.view.bounds.h : 1,READ_RECTS) &&
          g.page.laid_zoom==2000 && a->laid_zoom==1000,
          "frames reads: the root is laid out at twice the zoom, the frame not yet");
    geometry_refuse_layout=true;
    (void)frames_js(read_b);
    geometry_refuse_layout=false;
    check(os64_streq(probe_text_of("r"),"0,0") && a->frame_judged.refused && a->tree!=NULL && a->laid_zoom==1000,
          "frames reads: a refused layout that keeps the frame's tree reads zeros, not that tree");
    g.zoom=1000;
    frames_load_drop();
    s_ranges=had_ranges;

    frames_reads_boxless(html_type);
    frames_reads_many(html_type);
    frames_reads_unshown(html_type);
    frames_reads_owed(html_type);
    frames_view_cadence(html_type);
    frames_view_rule(html_type);
    frames_view_lost(html_type);
    frames_view_nested(html_type);
}

/* A FRAME'S VIEW STEP BESIDE ITS LOAD'S (realms_frame): a load held by a
 * sheet is not due, so the frame hears its resize and runs its timer
 * while it waits, and its load fires once the sheet is in; and a root's
 * host that retires with a view step marked leaves no mark behind
 * (frames_turn), so an idle pass after it owes nothing. */
#define FRAMES_OWED_SCRIPT "<script>var w0=innerWidth;" \
    "addEventListener('resize',function(){parent.note('resize:'+innerWidth)});" \
    "addEventListener('load',function(){parent.note('load')})</script>"
#define FRAMES_OWED_PARENT "<p id=out>-</p><script>function note(s){out.textContent+=','+s}</script>" \
    "<iframe id=a src=f.html></iframe>"
static void frames_reads_owed(const char *html_type) {
    char *body=frames_long_body("one</p><link rel=stylesheet href=s.css><p>",64*1024);
    size_t cap=strlen(body)+512;
    char *framed=malloc(cap);
    snprintf(framed,cap,"%s" FRAMES_OWED_SCRIPT,body);
    free(body);
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,framed);
    frames_load_page(FRAMES_OWED_PARENT,"https://fixture.test/page",true);
    frames_turn(); (void)frames_load_turn();
    (void)frame_land("https://fixture.test/f.html");
    for (int i=0;i<60;i++) { (void)frames_load_turn(); frames_resources(); frames_turn(); (void)script_turn(); }
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && a->load==NULL && a->nsheets==1 && a->sheets[0]->waiting &&
          (a->frame_events_owed&FRAME_OWES_LOAD) && strstr(probe_text_of("out"),"load")==NULL,
          "frames owed: a frame's load waits for its sheet");
    check(frames_js("var f=document.getElementById('a');f.style.width='260px';f.contentDocument.body.offsetWidth;"
                    "f.contentWindow.eval(\"setTimeout(function(){parent.note('timer')},0)\")") &&
          a->frame_view_owed,
          "frames owed: the parent widens the held frame and reads it, and the frame owes a view step");
    frames_scripts_settle();
    const char *out=probe_text_of("out");
    check(strstr(out,"resize:260")!=NULL && strstr(out,"timer")!=NULL && strstr(out,"load")==NULL &&
          (a->frame_events_owed&FRAME_OWES_LOAD) && !a->frame_view_owed,
          "frames owed: a frame whose load is held hears its resize and runs its timer meanwhile");
    check(sheet_land("s.css","p{color:red}"),"frames owed: the frame's sheet lands");
    frames_scripts_settle();
    out=probe_text_of("out");
    size_t n=strlen(out);
    check(n>5 && os64_streq(out+n-5,",load"),"frames owed: and its load fires after them");
    frames_load_drop();

    /* The root's host retired by a runaway with a view step marked. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,"<p>f</p>" FRAMES_OWED_SCRIPT);
    frames_load_page(FRAMES_OWED_PARENT,"https://fixture.test/page",true);
    frames_reads_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->tree!=NULL && !a->frame_view_owed && g.page.frames_view_owed==0,
          "frames owed: a frame laid out owes no view step");
    yonder_scripts_set_execution_ms(g.page.scripts,50);
    clock_step=1000;
    (void)frames_js("var f=document.getElementById('a');f.style.width='260px';f.contentDocument.body.offsetWidth;"
                    "for(;;){}");
    clock_step=0;
    check(!yonder_scripts_alive(g.page.scripts) && a->frame_view_owed && g.page.frames_view_owed==1,
          "frames owed: a runaway retires the root with its frame's view step marked");
    frames_turn();
    check(!a->frame_view_owed && g.page.frames_view_owed==0,
          "frames owed: the frames' turn after the retire clears the frame's mark and the root's count");
    check(!frame_task_due(a,yonder_now_ms()) && !scripts_owed_at(g.page.scripts,&g.page,yonder_now_ms()),
          "frames owed: an idle pass after it owes nothing");
    /* After the retire nothing can hear the frame's view: a layout at a
     * new zoom (what a window resize does to its box) and a scroll of it
     * mark nothing (frame_view_owe), so an idle pass still owes nothing. */
    g.zoom=1500;
    (void)page_lay_out(&g.page,800,600,g.zoom,&g.page);
    (void)frames_lay_all();
    (void)frame_scroll_set(a,(flow_point_t){0,10});
    g.zoom=1000;
    check(a->laid_zoom==1500 && !a->frame_view_owed && g.page.frames_view_owed==0 &&
          !frame_task_due(a,yonder_now_ms()) && !scripts_owed_at(g.page.scripts,&g.page,yonder_now_ms()),
          "frames owed: after the retire, a layout and a scroll of the frame mark no view step");
    frames_load_drop();
    free(framed);
}

/* A FRAME'S VIEW STEP PACED (frame_view_due): a scroll listener that
 * scrolls again at every event owes a view step at every step, and a
 * timer it sets at the first event runs before the next one, since a view
 * step runs at most once a rendering opportunity (yonder_scripts_view_due,
 * the root's pacing) and the frame's queued task takes the turns between.
 * The settle waits for an owed step as the loop does, the clock moved on
 * to it, so the step owed after the timer runs a rendering opportunity
 * after the first. */
#define FRAMES_CADENCE_CHILD "<style>body{margin:0}#t{height:3000px}</style><div id=t></div><script>" \
    "var n=0,stopped=-1;addEventListener('scroll',function(){n++;" \
    "if(n==1)setTimeout(function(){stopped=n},0);if(stopped<0)scrollBy(0,1)})</script>"
static void frames_view_cadence(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/c.html",200,html_type,FRAMES_CADENCE_CHILD);
    frames_load_page("<p id=r hidden></p><iframe id=a src=c.html></iframe>","https://fixture.test/page",true);
    frames_reads_settle();
    Page *a=frames_of(&g.page,"a");
    uint64_t began=now_ms;
    check(a!=NULL && a->tree!=NULL && frames_js("document.getElementById('a').contentWindow.eval(\"scrollBy(0,1)\")"),
          "frames cadence: the frame scrolls, and its scroll listener scrolls again each time");
    frames_scripts_settle();
    check(os64_streq(frames_read("A.stopped"),"1"),
          "frames cadence: the timer set at the first scroll event runs before the next view step, not after the "
          "scrolls run out");
    check(a!=NULL && os64_streq(frames_read("A.n"),"2") && !a->frame_view_owed &&
          now_ms>=began+YONDER_SCRIPTS_VIEW_CADENCE_MS,
          "frames cadence: the view step owed after it runs a rendering opportunity after the first");
    frames_load_drop();
}

/* A DOCUMENT KNOWS ITS PAGE (page_of_doc, page_doc_set): forty frames, the
 * last read a thousand times in a task, walk no Page more than ten reads
 * do; a touched about:blank, which the cluster keeps, answers no Page once
 * its frame navigates, and the new document answers the frame; a removed
 * frame's reads answer zeros, not an exception; a document the cluster
 * keeps past its frame's free answers no Page; a frame of a root parked
 * outside every role answers none; and a frame marked going, not yet
 * freed, answers its Page and reads zeros. The host build
 * compares every answer with a walk (YONDER_PAGE_OF_DOC_CHECK). */
static void frames_doc_slot(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/q.html",200,html_type,"<style>body{margin:0}</style><p id=x>q</p>");
    char html[8192];
    size_t at=(size_t)snprintf(html,sizeof(html),"%s<p id=r hidden></p>",FRAMES_PAINT_PARENT);
    for (int i=0;i<40 && at<sizeof(html);i++)
        at+=(size_t)snprintf(html+at,sizeof(html)-at,"<iframe id=q%d src=q.html></iframe>",i);
    frames_load_page(html,"https://fixture.test/page",true);
    frames_reads_settle();
    static const char *const reads="(function(){var F=document.getElementById('q39').contentWindow,D=F.document,w=0;"
        "for(var i=0;i<%d;i++){w+=D.getElementById('x').getBoundingClientRect().width>0?1:0;"
        "w+=F.getComputedStyle(D.getElementById('x')).display=='block'?1:0;w+=F.innerWidth>0?1:0}return w})()";
    char code[1024];
    snprintf(code,sizeof(code),reads,10);
    frames_scripts_settle();
    uint64_t before=s_page_walks;
    check(os64_streq(frames_read(code),"30"),"frames doc: the fortieth frame read ten times");
    uint64_t ten=s_page_walks-before;
    snprintf(code,sizeof(code),reads,1000);
    frames_scripts_settle();
    before=s_page_walks;
    check(os64_streq(frames_read(code),"3000") && s_page_walks-before==ten,
          "frames doc: forty frames, the last read a thousand times, walk no Page more than ten reads do");
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/n.html",200,html_type,"<style>body{margin:0}</style><p id=x>n</p>");
    frames_load_page(FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a></iframe>","https://fixture.test/page",true);
    frames_reads_settle();
    Page *a=frames_of(&g.page,"a");
    check(a!=NULL && frames_js("document.getElementById('a').contentDocument.body.textContent='touched'"),
          "frames doc: the parent touches its frame's about:blank");
    const os64_html_document_t *blank=a!=NULL ? page_doc(a) : NULL;
    bool kept=a!=NULL && a->frame_doc_cluster;
    check(kept && page_of_doc(blank)==a,"frames doc: the touched about:blank is the cluster's and answers its frame");
    check(frames_js("document.getElementById('a').src='n.html'"),"frames doc: the frame navigates");
    frames_reads_settle();
    a=frames_of(&g.page,"a");
    check(kept && a!=NULL && page_doc(a)!=blank && page_of_doc(blank)==NULL && page_of_doc(page_doc(a))==a,
          "frames doc: the document the frame left answers no Page, and the new one answers the frame");
    const os64_html_document_t *shown=a!=NULL ? page_doc(a) : NULL;
    bool kept_new=a!=NULL && a->frame_doc_cluster;
    check(os64_streq(frames_read("(function(){var f=document.getElementById('a'),D=f.contentDocument,b=D.body;f.remove();"
                                 "try{return [b.offsetWidth,b.getBoundingClientRect().width,String(D.elementFromPoint(1,1))]"
                                 ".join()}catch(e){return e.name}})()"),"0,0,null"),
          "frames doc: a removed frame's reads answer zeros and no element, not an exception");
    frames_reads_settle();
    check(frames_of(&g.page,"a")==NULL && (!kept_new || page_of_doc(shown)==NULL),
          "frames doc: once the frame is freed, a document the cluster keeps answers no Page");
    frames_load_drop();

    /* A root a page_move holds in a local is in no role, and its frame's
     * document answers no Page until the root is back in one. */
    fake_answer(NULL,"https://fixture.test/n.html",200,html_type,"<style>body{margin:0}</style><p id=x>n</p>");
    frames_load_page(FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a src=n.html></iframe>",
                     "https://fixture.test/page",true);
    frames_reads_settle();
    a=frames_of(&g.page,"a");
    {
        Page held;
        page_move(&held,&g.page);
        check(a!=NULL && a->parent==&held && page_of_doc(page_doc(a))==NULL,
              "frames doc: a frame of a root parked outside every role answers no Page");
        page_move(&g.page,&held);
        check(a!=NULL && page_of_doc(page_doc(a))==a,"frames doc: and answers its frame once the root is back");
    }
    frames_load_drop();
}

/* THE VIEW IS THE FRAME'S BOX IN ITS PARENT'S CURRENT LAYOUT
 * (frame_view_box): read before any walk laid the frame out, it is the
 * box; the parent's write is read back in the same task; the frame's own
 * media queries agree with matchMedia there; a frame widened and then
 * navigated reads the new width while its new document is parsed; and a
 * thousand reads with nothing owed lay nothing out, look up no box and
 * allocate nothing. */
#define FRAMES_VIEW_CHILD "<style>body{margin:0}#b{width:50px;height:20px}</style><div id=b></div>" \
    "<script>var w0=innerWidth</script>"
static void frames_view_rule(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/v.html",200,html_type,FRAMES_VIEW_CHILD);
    fake_answer(NULL,"https://fixture.test/n.html",200,html_type,FRAMES_VIEW_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<style>body{height:3000px}#a{top:2000px}</style><p id=r hidden></p>"
                     "<iframe id=a src=v.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    Page *a=frames_of(&g.page,"a");
    if (a==NULL || a->frame_host==NULL) {
        check(false,"frames view: the frame has a host");
        frames_load_drop();
        return;
    }
    check(a->tree==NULL && os64_streq(frames_read("[A.w0,A.innerWidth,A.innerHeight]"),"200,200,100") && a->tree==NULL,
          "frames view: a frame off screen that no walk laid out reads its box, at its parse and after, "
          "and a view read lays it out no more than that");
    frames_reads_settle();
    (void)frames_read("A.innerWidth");
    /* Each read here is a task of its own, which writes the parent's `r`
     * (frames_read): the parent is laid out again in each, and the frame's
     * box looked up again in that layout, once a task. */
    uint64_t laid=s_frames_laid, total=geometry_layout_total, lookups=s_frames_view_lookups;
    size_t made=attempts;
    check(os64_streq(frames_read("(function(){var w=0;for(var i=0;i<10;i++)w+=A.innerWidth;return w})()"),"2000"),
          "frames view: ten view reads");
    size_t ten=attempts-made;
    uint64_t ten_total=geometry_layout_total-total, ten_lookups=s_frames_view_lookups-lookups;
    made=attempts, total=geometry_layout_total, lookups=s_frames_view_lookups;
    check(os64_streq(frames_read("(function(){var w=0;for(var i=0;i<1000;i++)w+=A.innerWidth;return w})()"),"200000") &&
          attempts-made==ten && s_frames_laid==laid && geometry_layout_total-total==ten_total &&
          s_frames_view_lookups-lookups==ten_lookups && ten_lookups<=1,
          "frames view: a thousand view reads with nothing owed lay out, look up boxes and allocate no more than "
          "ten do, and the frame not at all");
    check(os64_streq(frames_read("(fa.style.width='260px',A.innerWidth)"),"260"),
          "frames view: the parent widens the frame and reads its innerWidth in the same task: the new width");
    /* The frame's own code asks (A.eval, its realm), then the parent calls
     * the frame's members itself: the list is made in the realm of the
     * window it was asked of, so it is the frame's, and its `matches` reads
     * the frame's view. */
    check(os64_streq(frames_read("(fa.style.width='350px',(function(){var s=D.createElement('style');"
                                 "s.textContent='@media (min-width:300px){#b{width:77px}}';D.head.appendChild(s);"
                                 "return A.eval(\"[matchMedia('(min-width:300px)').matches,"
                                 "getComputedStyle(document.getElementById('b')).width]\")})())"),"true,77px") &&
          os64_streq(frames_read("(fa.style.width='280px',A.eval(\"[matchMedia('(min-width:300px)').matches,"
                                 "getComputedStyle(document.getElementById('b')).width]\"))"),"false,50px"),
          "frames view: in the task that resized the frame, matchMedia in it agrees with its own media queries");
    check(os64_streq(frames_read("(function(){var m=A.matchMedia('(min-width:300px)'),"
                                 "c=A.getComputedStyle(A.document.getElementById('b'));"
                                 "return [m.matches,m instanceof A.MediaQueryList,!(m instanceof MediaQueryList),"
                                 "c instanceof A.CSSStyleDeclaration,c.width]})()"),"false,true,true,true,50px"),
          "frames view: the parent's call of the frame's matchMedia and getComputedStyle makes the frame's objects, "
          "and the list reads the frame's view");
    check(frames_js("var f=document.getElementById('a');f.style.width='240px';f.src='n.html'"),
          "frames view: the parent widens the frame and navigates it");
    frames_reads_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(frames_read("[A.location.pathname,A.w0]"),"/n.html,240"),
          "frames view: the new document's script reads the new width while it is parsed");
    frames_load_drop();
}

/* A FRAME'S VIEW LOST AND FOUND (frame_view_found): a laid-out frame that
 * loses its box hears one resize to 0 by 0 and its media list's change,
 * and one more each at its box's size when it has a box again, whether or
 * not it is laid out again; a frame born with no box hears nothing while
 * it has none. */
#define FRAMES_HEAR_CHILD "<script>var log=[],m=matchMedia('(min-width:100px)');" \
    "onresize=function(){log.push('r'+innerWidth+'x'+innerHeight)};" \
    "m.addEventListener('change',function(){log.push('m'+m.matches)})</script>"
static void frames_view_lost(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/h.html",200,html_type,FRAMES_HEAR_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a src=h.html></iframe>"
                     "<iframe id=b src=h.html style=display:none></iframe>","https://fixture.test/page",true);
    frames_reads_settle();
    frames_scripts_settle();
    char base[256];
    snprintf(base,sizeof(base),"%s",frames_read("A.log.join('|')"));
    check(os64_streq(frames_read("B.log.join('|')"),""),"frames view lost: a frame born with no box hears nothing");
    char want[320];
    check(frames_js("document.getElementById('a').style.display='none'"),"frames view lost: the parent hides the frame");
    frames_reads_settle();
    snprintf(want,sizeof(want),"%s%sr0x0|mfalse",base,base[0]!='\0'?"|":"");
    const char *heard=frames_read("A.log.join('|')");
    check(os64_streq(heard,want),"frames view lost: the hidden frame hears one resize to 0 by 0 and its media list's change");
    if (!os64_streq(heard,want)) fprintf(stderr,"frames view lost: heard '%s', wanted '%s'\n",heard,want);
    check(frames_js("document.getElementById('a').style.display=''"),"frames view lost: the parent shows it again");
    frames_reads_settle();
    snprintf(want+strlen(want),sizeof(want)-strlen(want),"|r200x100|mtrue");
    heard=frames_read("A.log.join('|')");
    check(os64_streq(heard,want),"frames view lost: shown again, it hears one resize at its box's size and the change back");
    if (!os64_streq(heard,want)) fprintf(stderr,"frames view lost: heard '%s', wanted '%s'\n",heard,want);
    check(os64_streq(frames_read("B.log.join('|')"),""),"frames view lost: and the frame born with no box still hears nothing");
    frames_load_drop();
}

/* A VIEW CHANGE CARRIED INSIDE (frames_view_inside): the frames inside a
 * frame read their views through its view, so hiding the frame tells
 * them 0 by 0 and showing it tells them their boxes, once each, however
 * deep; a frame resized with the boxes inside it unchanged tells them
 * nothing; and a tree where nothing changes carries nothing, whatever is
 * read or passed. */
#define FRAMES_NEST_MID "<style>body{margin:0}iframe{width:120px;height:60px;border:0}</style><iframe id=b src=h.html></iframe>"
#define FRAMES_NEST_TOP "<style>body{margin:0}iframe{width:150px;height:80px;border:0}</style><iframe id=b src=o.html></iframe>"
#define FRAMES_NEST_B "A.document.getElementById('b').contentWindow"
#define FRAMES_NEST_C FRAMES_NEST_B ".document.getElementById('b').contentWindow"
static bool frames_heard_is(const char *who, const char *want, const char *name) {
    char expr[400];
    snprintf(expr,sizeof(expr),"%s.log.join('|')",who);
    const char *heard=frames_read(expr);
    bool same=os64_streq(heard,want);
    check(same,name);
    if (!same) fprintf(stderr,"%s: heard '%s', wanted '%s'\n",name,heard,want);
    return same;
}
static void frames_view_nested(const char *html_type) {
    for (int deep=2;deep<=3;deep++) {
        const char *who=deep==2 ? FRAMES_NEST_B : FRAMES_NEST_C;
        char name[200];
        fake_answer(NULL,"https://fixture.test/h.html",200,html_type,FRAMES_HEAR_CHILD);
        fake_answer(NULL,"https://fixture.test/o.html",200,html_type,FRAMES_NEST_MID);
        fake_answer(NULL,"https://fixture.test/t.html",200,html_type,FRAMES_NEST_TOP);
        frames_load_page(deep==2 ? FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a src=o.html></iframe>"
                                 : FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a src=t.html></iframe>",
                         "https://fixture.test/page",true);
        for (int i=0;i<4;i++) { frames_reads_settle(); frames_scripts_settle(); }
        char base[256];
        char expr[400];
        snprintf(expr,sizeof(expr),"%s.log.join('|')",who);
        snprintf(base,sizeof(base),"%s",frames_read(expr));
        snprintf(name,sizeof(name),"frames view inside (%d deep): settled, the innermost frame has a log",deep);
        check(!os64_streq(base,"(no turn)"),name);
        /* Nothing changes: reads and passes carry nothing inside. */
        uint64_t carried=s_frames_views_inside;
        snprintf(expr,sizeof(expr),"(function(){var w=0;for(var i=0;i<100;i++)w+=%s.innerWidth;return w})()",who);
        (void)frames_read(expr);
        for (int i=0;i<20;i++) frames_reads_settle();
        snprintf(name,sizeof(name),"frames view inside (%d deep): a hundred view reads and twenty passes carry nothing",deep);
        check(s_frames_views_inside==carried,name);
        char want[400];
        check(frames_js("document.getElementById('a').style.display='none'"),"frames view inside: the parent hides the frame");
        frames_reads_settle();
        snprintf(want,sizeof(want),"%s%sr0x0|mfalse",base,base[0]!='\0'?"|":"");
        snprintf(name,sizeof(name),"frames view inside (%d deep): the frame hidden, the innermost hears 0 by 0 and its change once",deep);
        frames_heard_is(who,want,name);
        check(frames_js("document.getElementById('a').style.display=''"),"frames view inside: the parent shows it again");
        frames_reads_settle();
        snprintf(want+strlen(want),sizeof(want)-strlen(want),"|r120x60|mtrue");
        snprintf(name,sizeof(name),"frames view inside (%d deep): shown again, the innermost hears its box and the change back once",deep);
        frames_heard_is(who,want,name);
        check(frames_js("document.getElementById('a').style.width='250px'"),"frames view inside: the parent widens the frame");
        frames_reads_settle();
        snprintf(name,sizeof(name),"frames view inside (%d deep): widened, its boxes inside unchanged, the innermost hears nothing",deep);
        frames_heard_is(who,want,name);
        frames_load_drop();
    }
    /* Hidden from its birth, the frame is never laid out in a box: its
     * frame's view is 0 by 0 whatever box the frame's tree at 0 by 0 holds
     * for it, after every walk as well as after a read (the walk finds it
     * in that tree: frame_view_found), and a view read there looks nothing
     * up in that tree, however new (frame_view_box); it hears nothing until
     * the frame is shown, then its box once. */
    fake_answer(NULL,"https://fixture.test/h.html",200,html_type,FRAMES_HEAR_CHILD);
    fake_answer(NULL,"https://fixture.test/o.html",200,html_type,FRAMES_NEST_MID);
    frames_load_page(FRAMES_PAINT_PARENT "<p id=r hidden></p><iframe id=a src=o.html style=display:none></iframe>",
                     "https://fixture.test/page",true);
    bool walked_boxed=false;
    for (int i=0;i<4;i++) {
        frames_scripts_settle();
        frames_resources();
        (void)frames_lay_all();
        Page *pa=frames_of(&g.page,"a");
        if (pa!=NULL && pa->first_child!=NULL && (pa->first_child->frame_view_w!=0 || pa->first_child->frame_view_h!=0))
            walked_boxed=true;
        frames_scripts_settle();
        frames_scripts_settle();
    }
    Page *a=frames_of(&g.page,"a");
    Page *b=a!=NULL ? a->first_child : NULL;
    check(a!=NULL && a->laid_width==0 && a->laid_height==0 && b!=NULL && b->frame_view_w==0 && b->frame_view_h==0 &&
          !walked_boxed,
          "frames view inside: a frame hidden from birth is never laid out in a box, and its frame's view is 0 by 0 after every walk");
    uint64_t looked=s_frames_view_lookups;
    check(frames_js("A.document.body.appendChild(A.document.createElement('p'))") &&
          os64_streq(frames_read(FRAMES_NEST_B ".innerWidth"),"0") && s_frames_view_lookups==looked,
          "frames view inside: below the hidden frame, a view read after its layout changed looks nothing up in it");
    frames_heard_is(FRAMES_NEST_B,"","frames view inside: its frame hears nothing while it is hidden");
    check(frames_js("document.getElementById('a').style.display=''"),"frames view inside: the parent shows it");
    frames_reads_settle();
    frames_heard_is(FRAMES_NEST_B,"r120x60|mtrue","frames view inside: shown, its frame hears its box once");
    frames_load_drop();
}

/* A FRAME WITH NO BOX: read before it has one, it says 0 by 0, which a
 * resize corrects once it has; read with none, it is laid out at 0 by 0
 * and never painted. */
static void frames_reads_boxless(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/t.html",200,html_type,
                "<style>body{margin:0}</style><p id=x>x</p><script>var first=innerWidth,heard=[];"
                "addEventListener('resize',function(){heard.push('resize:'+innerWidth)})</script>");
    frames_load_page(FRAMES_PAINT_PARENT "<style>#a{display:none}</style><p id=r hidden></p>"
                     "<iframe id=a src=t.html></iframe>","https://fixture.test/page",true);
    frames_reads_settle();
    Page *a=frames_of(&g.page,"a");
    if (a==NULL || a->frame_host==NULL) {
        check(false,"frames boxless: the frame has a host");
        frames_load_drop();
        return;
    }
    uint64_t laid=s_frames_laid;
    check(a->tree==NULL && os64_streq(frames_read("[A.first,A.innerWidth,A.innerHeight]"),"0,0,0") &&
          s_frames_laid==laid,
          "frames boxless: a frame with no box says its view is 0 by 0, and a view read lays nothing out");
    check(os64_streq(frames_read("D.getElementById('x').getBoundingClientRect().width<=1"),"true") &&
          s_frames_laid==laid+1 && a->tree!=NULL && a->laid_width==0 && a->laid_height==0,
          "frames boxless: a box read in a frame with no box lays it out at 0 by 0");
    check(os64_streq(frames_read("D.getElementById('x').getBoundingClientRect().width<=1"),"true") &&
          s_frames_laid==laid+1,
          "frames boxless: a second read lays it out no more");
    check(frames_js("document.getElementById('a').style.cssText='display:block;width:0;height:0'"),
          "frames boxless: the frame given an empty box");
    frames_reads_settle();
    (void)frames_read("D.getElementById('x').getBoundingClientRect().width");
    uint64_t painted=s_frames_painted;
    os64_free(stand_in_shot());
    check(a->laid_width==0 && s_frames_painted==painted,"frames boxless: a frame laid out at 0 by 0 is not painted");
    check(frames_js("document.getElementById('a').style.cssText='display:block'"),"frames boxless: the frame given its box");
    frames_reads_settle();
    painted=s_frames_painted;
    os64_free(stand_in_shot());
    check(a->laid_width==200 && s_frames_painted>painted &&
          os64_streq(frames_read("[A.innerWidth,A.heard.join(' ')]"),"200,resize:200"),
          "frames boxless: given its box it is painted, and the size its script read is corrected by one resize");
    frames_load_drop();
}

/* MANY FRAMES: 64 quiet ones ask nothing of their views over display
 * frames; two read in turn lay out only the one changed; and the costs. */
static void frames_reads_many(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/q.html",200,html_type,
                "<p>q</p><script>addEventListener('resize',function(){})</script>");
    char html[8192];
    size_t at=(size_t)snprintf(html,sizeof(html),"%s<p id=r hidden></p>",FRAMES_PAINT_PARENT);
    for (int i=0;i<64 && at<sizeof(html);i++)
        at+=(size_t)snprintf(html+at,sizeof(html)-at,"<iframe id=q%d src=q.html></iframe>",i);
    frames_load_page(html,"https://fixture.test/page",true);
    frames_reads_settle();
    int n=0, laid_all=0;
    for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) {
        n++;
        if (c->tree!=NULL) laid_all++;
    }
    uint64_t steps=s_frames_view_steps, reads=s_frames_view_reads, laid=s_frames_laid;
    for (int i=0;i<16;i++) {
        (void)script_turn();
        frames_turn();
        (void)frames_lay_all();
    }
    check(n==64 && laid_all==64 && s_frames_view_steps==steps && s_frames_view_reads==reads &&
          s_frames_laid==laid && g.page.frames_view_owed==0,
          "frames reads: 16 display frames over 64 quiet frames ask none of them anything");
    frames_load_drop();

    fake_answer(NULL,"https://fixture.test/g.html",200,html_type,FRAMES_READS_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<style>#b{left:400px}</style><p id=r hidden></p>"
                     "<iframe id=a src=g.html></iframe><iframe id=b src=g.html></iframe>",
                     "https://fixture.test/page",true);
    frames_reads_settle();
    laid=s_frames_laid;
    check(os64_streq(frames_read("[D.getElementById('b').getBoundingClientRect().top,"
                                 "E.getElementById('b').getBoundingClientRect().top,"
                                 "D.getElementById('b').getBoundingClientRect().top]"),"300,300,300") &&
          s_frames_laid==laid,
          "frames reads: two frames read in turn with nothing changed lay nothing out");
    check(os64_streq(frames_read("(D.getElementById('b').style.marginTop='320px',"
                                 "E.getElementById('b').getBoundingClientRect().top)"),"300") && s_frames_laid==laid,
          "frames reads: a frame's read lays out no frame off its chain");
    check(os64_streq(frames_read("D.getElementById('b').getBoundingClientRect().top"),"320") &&
          s_frames_laid==laid+1,
          "frames reads: the changed frame is laid out at its own read");

    /* The cost of a read with nothing changed: the root's box, a frame's,
     * and two frames' in turn, each over a loop of 2000 (the loop's own
     * cost, a lookup, measured beside them). ASan's host: compare, do not
     * quote as the P5's. */
    static const char *const loops[]={
        "var e=document.getElementById('a');for(var i=0;i<2000;i++)e.getBoundingClientRect()",
        "var e=document.getElementById('a').contentDocument.getElementById('b');"
        "for(var i=0;i<2000;i++)e.getBoundingClientRect()",
        "var e=document.getElementById('a').contentDocument.getElementById('b'),"
        "f=document.getElementById('b').contentDocument.getElementById('b');"
        "for(var i=0;i<1000;i++){e.getBoundingClientRect();f.getBoundingClientRect()}",
        "var e=document.getElementById('a');for(var i=0;i<2000;i++)e.id",
    };
    double ns[4];
    for (int k=0;k<4;k++) {
        double t0=hover_seconds();
        (void)frames_js(loops[k]);
        ns[k]=(hover_seconds()-t0)*1e9/2000.0;
    }
    printf("frames reads: a read with nothing changed, the root's %.0f ns, a frame's %.0f ns, two frames' in turn "
           "%.0f ns, the loop alone %.0f ns\n",ns[0],ns[1],ns[2],ns[3]);
    frames_load_drop();
}

/* A frame's start-up script measuring itself (F9F_RULINGS.md, F9f-1's
 * third deviation): its canvas's box, its body's offsetWidth and its view,
 * written in its #o, or the name of what was thrown. */
#define FRAMES_START_CHILD "<style>body{margin:0}canvas{display:block;width:100%;height:40px}</style>" \
    "<canvas id=c></canvas><p id=o></p><script>var heard=[];" \
    "addEventListener('resize',function(){heard.push('resize:'+innerWidth)});" \
    "try{document.getElementById('o').textContent=[document.getElementById('c').getBoundingClientRect().width," \
    "document.body.offsetWidth,innerWidth].join(',')}catch(e){document.getElementById('o').textContent=e.name}</script>"
/* A frame holding one 120 by 60 frame of the child above. */
#define FRAMES_START_OUTER "<style>body{margin:0}iframe{display:block;border:0;width:120px;height:60px}</style>" \
    "<iframe id=i src=s2.html></iframe>"
/* A child that, once parsed (a timer, so its reads lay it out rather than
 * measure a document still being parsed), reads its width, has its parent
 * narrow its frame to 150, and reads again: the second read lays it out
 * at its new box. */
#define FRAMES_START_RESIZER "<style>body{margin:0}</style><p id=o></p><script>setTimeout(function(){" \
    "try{var w=document.body.offsetWidth;parent.document.getElementById('w').style.width='150px';" \
    "document.getElementById('o').textContent=[w,document.body.offsetWidth].join(',')}" \
    "catch(e){document.getElementById('o').textContent=e.name}},0)</script>"
/* The root's frames, 200 by 100, the reads' #r before them. */
#define FRAMES_START_ROOT "<style>iframe{display:block;border:0;width:200px;height:100px}</style><p id=r hidden></p>"
/* Frame `id` of whichever root holds it: the page on screen, the page
 * held or waiting for its sheets, or the page arriving. */
static Page *frames_start_frame(const char *id) {
    Page *roots[]={&g.page,g.finishing.page,g.coming.active ? &g.coming.page : NULL,
                   g.stream.active ? &g.stream.page : NULL};
    for (size_t i=0;i<sizeof(roots)/sizeof(roots[0]);i++) {
        Page *f=roots[i]!=NULL ? frames_of(roots[i],id) : NULL;
        if (f!=NULL) return f;
    }
    return NULL;
}
/* The window's turns as its loop takes them: the arriving or waiting
 * page's (its own tasks and its frames', loop_settle), the page on
 * screen's and the frames' loads, in turn, enough times for a frame's load,
 * its script and the rest of its parse. */
static void frames_start_settle(void) {
    for (int i=0;i<40;i++) {
        (void)loop_settle();
        frames_scripts_settle();
    }
}
static void frames_start_answers(const char *html_type) {
    fake_answer(NULL,"http://fixture.test/s.html",200,html_type,FRAMES_START_CHILD);
    fake_answer(NULL,"http://fixture.test/s2.html",200,html_type,FRAMES_START_CHILD);
    fake_answer(NULL,"http://fixture.test/s3.html",200,html_type,FRAMES_START_CHILD);
    fake_answer(NULL,"http://fixture.test/o.html",200,html_type,FRAMES_START_OUTER);
    fake_answer(NULL,"http://fixture.test/s4.html",200,html_type,FRAMES_START_RESIZER);
}
/* A ROOT NOT ON SCREEN: a frame's start-up script reads its boxes while
 * its root is shown, held for its sheets, waiting on a blocking script,
 * and still arriving, and none of them throws: each reads the frame's box
 * in the root's measured layout (frame_current), two deep as well, a
 * frame with no box reads zeros, and a frame whose box is narrowed between
 * two of its reads is laid out again at the new one. Once the root is
 * shown a frame whose box changed meanwhile hears one resize and reads the
 * new size. */
/* `code` run as a task of frame `f`'s own host, under whichever root holds
 * it, and the window's turns taken. */
static bool frames_in_js(Page *f, const char *code) {
    char address[8192];
    snprintf(address,sizeof(address),"javascript:void(function(){%s}())",code);
    if (!yonder_scripts_address(page_host(f),address,NULL)) return false;
    frames_start_settle();
    return true;
}
/* Frame a's #c, read into its #o as width,height: after its parent's #r
 * changes (so its root's document is not the one it last measured), or
 * after its own body gains a node, read 100 times. */
#define FRAMES_READ_C "var r=document.getElementById('c').getBoundingClientRect();" \
    "document.getElementById('o').textContent=r.width+','+r.height"
#define FRAMES_READ_C_PARENT_MOVED "parent.document.getElementById('r').textContent=String(Math.random());" FRAMES_READ_C
#define FRAMES_READ_C_100 "document.body.appendChild(document.createElement('p'));" \
    "for(var i=0,w=0,h=0;i<100;i++){var r=document.getElementById('c').getBoundingClientRect();w+=r.width;h+=r.height}" \
    "document.getElementById('o').textContent=w+','+h"
static void frames_reads_unshown(const char *html_type) {
    static const char *const shapes[]={"shown","held for its sheet","waiting on a blocking script","arriving"};
    char name[200];
    for (int shape=0;shape<4;shape++) {
        frames_start_answers(html_type);
        if (shape==3) {
            /* The body sent so far, and no verdict: the page arriving. */
            stream_window();
            g.scripts_on=true; g.script_ms=5000; now_ms=100;
            start_trip("http://fixture.test/p",NULL,NULL,NAV_GO,WAY_BY_BROWSER,NULL);
            char *html=pad_page(FRAMES_START_ROOT "<iframe id=a src=s.html></iframe><p>more");
            way_head_t h=stream_head("text/html","",false);
            yonder_mail_post_head(g.stream.mail,&h);
            stream_post_body((const uint8_t *)html,strlen(html),YONDER_STREAM_CHUNK);
            free(html);
        } else {
            loop_page(shape==0 ? FRAMES_START_ROOT "<iframe id=a src=s.html></iframe>"
                      : shape==1 ? "<link rel=stylesheet href=late.css>" FRAMES_START_ROOT "<iframe id=a src=s.html></iframe>"
                      : FRAMES_START_ROOT "<iframe id=a src=s.html></iframe><iframe id=b src=o.html></iframe>"
                        "<iframe id=z src=s3.html style=display:none></iframe><iframe id=w src=s4.html></iframe>"
                        "<iframe id=y src=o.html style=display:none></iframe>"
                        "<script src=slow.js></script><p>after</p>");
        }
        frames_start_settle();
        Page *a=frames_start_frame("a");
        snprintf(name,sizeof(name),"frames start: under a root %s, a frame's start-up script reads its box, not an exception",
                 shapes[shape]);
        check(a!=NULL && (shape==0)==(page_root(a)==&g.page) && os64_streq(frames_text_in(a,"o"),"200,200,200"),name);
        if (shape==2) {
            Page *b=frames_start_frame("b"), *i=b!=NULL ? frames_of(b,"i") : NULL;
            check(i!=NULL && page_root(i)!=&g.page && os64_streq(frames_text_in(i,"o"),"120,120,120"),
                  "frames start: two deep under a root waiting on a script, the start-up read is the inner frame's box");
            Page *z=frames_start_frame("z");
            check(z!=NULL && os64_streq(frames_text_in(z,"o"),"0,0,0"),
                  "frames start: a frame with no box under a root not on screen reads zeros, not an exception");
            /* A frame with no box holding one: after the inner frame's
             * start-up box read, the outer frame's view is 0 by 0 (its box
             * in the root's measured layout), never the window's, and the
             * inner frame's is too (frame_view_box). */
            Page *y=frames_start_frame("y"), *yi=y!=NULL ? frames_of(y,"i") : NULL;
            check(yi!=NULL && os64_streq(frames_text_in(yi,"o"),"0,0,0") &&
                  frames_in_js(y,"var p=document.createElement('p');p.id='o';document.body.appendChild(p);"
                                 "p.textContent=innerWidth+','+innerHeight") &&
                  os64_streq(frames_text_in(y,"o"),"0,0"),
                  "frames start: under a root not on screen, a frame with no box holding one reads its view 0 by 0");
            /* A frame two deep whose first layout is refused: its boxes
             * read zeros, its view is its box in its parent's layout. */
            Page *ib=frames_start_frame("b"), *ii=ib!=NULL ? frames_of(ib,"i") : NULL;
            bool fresh=ii!=NULL && ii->tree==NULL;
            geometry_refuse_doc=ii!=NULL ? page_doc(ii) : NULL;
            check(fresh && frames_in_js(ii,"var r=document.getElementById('c').getBoundingClientRect();"
                                           "document.getElementById('o').textContent=[r.width,innerWidth,innerHeight].join(',')") &&
                  os64_streq(frames_text_in(ii,"o"),"0,120,60") && ii->frame_judged.refused,
                  "frames start: two deep under a root not on screen, a frame whose first layout is refused reads "
                  "zeros for its boxes and its box in its parent for its view");
            geometry_refuse_doc=NULL;
            Page *w=frames_start_frame("w");
            check(w!=NULL && os64_streq(frames_text_in(w,"o"),"200,150"),
                  "frames start: under a root not on screen, a frame whose box was narrowed is laid out again at it");
            /* ONE FAILURE PATH: a root not on screen that cannot be
             * measured answers its frame's read as a shown root that cannot
             * be laid out does, zeros, and lays nothing out for it; a read
             * once it can be measured answers the frame's layout. */
            int32_t laid_w=a->laid_width, laid_h=a->laid_height;
            geometry_refuse_doc=root_doc(page_root(a));
            check(frames_in_js(a,FRAMES_READ_C_PARENT_MOVED) && os64_streq(frames_text_in(a,"o"),"0,0") &&
                  geometry_refused_doc_tries>0 && a->laid_width==laid_w && a->laid_height==laid_h,
                  "frames start: under a root not on screen that cannot be measured, a frame reads zeros and is not laid out");
            geometry_refuse_doc=NULL;
            check(frames_in_js(a,FRAMES_READ_C_PARENT_MOVED) && os64_streq(frames_text_in(a,"o"),"200,40"),
                  "frames start: and once the root can be measured, the frame reads its layout");
            /* A refusal of the frame's own layout stands as the walk's
             * does (frame_refusal_holds): a hundred reads after one write,
             * with nothing moved between them, try it once. */
            geometry_refuse_doc=page_doc(a);
            geometry_refused_doc_tries=0;
            check(frames_in_js(a,FRAMES_READ_C_100) && os64_streq(frames_text_in(a,"o"),"0,0") &&
                  geometry_refused_doc_tries==1 && a->frame_judged.refused,
                  "frames start: under a root not on screen, a hundred reads after a refused layout try it once");
            check(frames_in_js(a,"document.getElementById('o').textContent=(function(){try{"
                               "return '['+getComputedStyle(document.getElementById('c')).width+']'}"
                               "catch(e){return e.name}})()") &&
                  os64_streq(frames_text_in(a,"o"),"[]"),
                  "frames start: and getComputedStyle there answers every property empty, not an exception");
            /* A frame with no box is tried through the same door
             * (frame_lay_out): hidden by its parent, a hundred reads lay
             * it out at 0 by 0 once, refused, and once more after its
             * document changes. */
            geometry_refused_doc_tries=0;
            check(frames_in_js(a,"parent.document.getElementById('a').style.display='none';" FRAMES_READ_C_100) &&
                  os64_streq(frames_text_in(a,"o"),"0,0") && geometry_refused_doc_tries==1,
                  "frames start: under a root not on screen, a hidden frame's hundred reads try its refused layout once");
            check(frames_in_js(a,FRAMES_READ_C_100) && geometry_refused_doc_tries==2,
                  "frames start: and a hundred more after its document changes try it once more");
            check(frames_in_js(a,"parent.document.getElementById('a').style.display=''"),
                  "frames start: the parent shows the frame again");
            geometry_refuse_doc=NULL;
            check(frames_in_js(a,FRAMES_READ_C_100) && os64_streq(frames_text_in(a,"o"),"20000,4000") && !a->frame_judged.refused,
                  "frames start: and a read after the frame changes lays it out");
            /* The script lands and widens frame a: once the root is shown
             * the frame is laid out at its new box and hears it. */
            check(script_land("slow.js","document.getElementById('a').style.width='250px'"),
                  "frames start: the blocking script lands");
        }
        if (shape==1)
            check(sheet_land("late.css","p{color:red}"),"frames start: the held sheet lands");
        if (shape==3) {
            /* The rest arrives with a script that widens frame a and reads
             * it, which owes its view step on the arriving root, and the
             * page ends: the shown root takes that step with the frame,
             * heard once, its count level with the marks. */
            const char *rest="<script>document.getElementById('a').style.width='250px';"
                "document.getElementById('a').contentDocument.body.offsetWidth</script>";
            stream_post_body((const uint8_t *)rest,strlen(rest),YONDER_STREAM_CHUNK);
            stream_post_verdict(true,OS64_FETCH_OK,"");
            frames_start_settle();
            frames_reads_settle();
            a=frames_start_frame("a");
            check(a!=NULL && page_root(a)==&g.page && g.page.frames_view_owed==0 && !a->frame_view_owed &&
                  os64_streq(frames_read("[A.innerWidth,A.heard.join(' ')]"),"250,resize:250"),
                  "frames start: a view step owed while the page arrived is taken once shown, its count moved with it");
        }
        if (shape!=3) {
            frames_start_settle();
            frames_reads_settle();
            a=frames_start_frame("a");
            /* Waiting on the script, the frame was hidden and shown again
             * (frame_view_found): it heard 0 by 0, then its box, then the
             * width the script gave it. */
            const char *want=shape==2 ? "250,resize:0 resize:200 resize:250,250" : "200,,200";
            snprintf(name,sizeof(name),"frames start: under a root %s, once shown the frame reads %s",shapes[shape],want);
            const char *got=a!=NULL ? frames_read("[A.innerWidth,A.heard.join(' '),D.getElementById('c').getBoundingClientRect().width]") : "";
            check(a!=NULL && page_root(a)==&g.page && os64_streq(got,want),name);
            if (!os64_streq(got,want)) fprintf(stderr,"%s: read '%s'\n",name,got);
        }
        loop_drop();
        fake_fetch_reset();
    }
}
/* A PARENT'S OBSERVERS REACHING INTO A FRAME (F9F2_RULING.md, A): a
 * parent's ResizeObserver on an element of its frame, and its
 * IntersectionObserver whose root is the frame's document, ask the frame's
 * provider in the parent's step. The frame's document answers its kind's
 * empty success, each pair or target as one with no box, and the parent's
 * own observations are made in the same step: a frame's document never
 * refuses the step for the observations around it. */
static void frames_observers_parent(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/o.html",200,html_type,
                "<style>body{margin:0}</style><div id=t style='width:120px;height:40px'></div>"
                "<script>var here=1</script>");
    frames_load_page(FRAMES_PAINT_PARENT "<p id=r hidden></p><div id=own style='width:30px;height:10px'></div>"
                     "<iframe id=a src=o.html></iframe>","https://fixture.test/page",true);
    frames_reads_settle();
    Page *a=frames_of(&g.page,"a");
    if (a==NULL || a->tree==NULL || a->frame_host==NULL) {
        check(false,"frames observers: the frame is laid out with a host");
        frames_load_drop();
        return;
    }
    check(frames_js("var D=document.getElementById('a').contentDocument;window.seen=[];"
                    "window.R=new ResizeObserver(function(es){es.forEach(function(e){"
                    "seen.push('ro:'+e.target.id+':'+e.contentRect.width+'x'+e.contentRect.height)})});"
                    "R.observe(document.getElementById('own'));R.observe(D.getElementById('t'))") &&
          io_turns() && os64_streq(frames_read("seen.join(' ')"),"ro:own:30x10 ro:t:0x0") &&
          !yonder_scripts_resizes_owed(g.page.scripts),
          "frames observers: a parent's ResizeObserver on a frame's element reports its own target in the same step");
    check(frames_js("R.disconnect();var D=document.getElementById('a').contentDocument;window.seen=[];"
                    "new IntersectionObserver(function(es){es.forEach(function(e){"
                    "seen.push('frame:'+e.target.id+':'+e.isIntersecting)})},{root:D}).observe(D.getElementById('t'));"
                    "new IntersectionObserver(function(es){es.forEach(function(e){"
                    "seen.push('own:'+e.target.id+':'+e.isIntersecting)})}).observe(document.getElementById('own'))") &&
          io_turns() && os64_streq(frames_read("seen.join(' ')"),"frame:t:false own:own:true") &&
          !yonder_scripts_intersections_owed(g.page.scripts),
          "frames observers: a parent's IntersectionObserver rooted in a frame's document leaves its own observer reporting");
    frames_load_drop();
}

/* A frame marked going, its Page not freed yet, is still found by its
 * document: a read of an element there is answered, and with zeros, where
 * a document no Page holds has no answer to give and throws. */
static void frames_reads_going(const char *html_type) {
    fake_answer(NULL,"https://fixture.test/o.html",200,html_type,
                "<style>body{margin:0}</style><div id=t style='width:120px;height:40px'></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=o.html></iframe>","https://fixture.test/page",true);
    frames_reads_settle();
    Page *a=frames_of(&g.page,"a");
    const os64_html_document_t *doc=a!=NULL ? page_doc(a) : NULL;
    const os64_html_node_t *t=doc!=NULL ? probe_id_in(doc,"t") : NULL;
    os64_dom_geometry_t shown={.need=OS64_DOM_NEED_ALL}, going={.need=OS64_DOM_NEED_ALL,.width=7};
    check(t!=NULL && script_geometry((void *)(uintptr_t)doc,t,&shown) && shown.width==120,
          "frames reads: a shown frame's element reads its box");
    bool removed=t!=NULL && yonder_scripts_address(g.page.scripts,
                     "javascript:void(document.getElementById('a').remove())",NULL) && script_turn();
    frames_match(&g.page,page_doc(&g.page));
    check(removed && g.page.first_child==a && a->frame_going && page_doc(a)==doc &&
          script_geometry((void *)(uintptr_t)doc,t,&going) && going.width==0 && !going.boxed,
          "frames reads: a going frame's element reads zeros, and the read is answered");
    frames_load_drop();
}
