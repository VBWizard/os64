/* A FRAME IS PAINTED (IFRAME.md § The Page tree, F.9.3; yonder.c's
 * pane_frame): its document drawn in its box's content box, cut to it, at
 * its top; a transparent paper showing its parent, dark or not; a frame
 * inside a frame, and one at the depth bound; the stand-in for frames off
 * and for a frame with no Page; a frame's layout and picture marking its
 * content box; what its sheets put behind and over its boxes, masks and
 * pictures, the pixels they make at the top level; and the costs: a page with no frame paints as it did, a
 * repaint away from a frame paints no frame, and a scroll of the parent
 * paints the frame again and lays none out.
 * Pixels are read from view_paint's own surface (stand_in_shot), 800 by
 * 600 at zoom 1000, so a CSS pixel is a pixel. */
static uint32_t frames_px(const uint32_t *px, int32_t x, int32_t y) {
    return px!=NULL ? px[(size_t)y*800+(size_t)x]&0xffffffu : 0xdeadbeu;
}
/* view_paint over `part` alone, as a repaint of one part of the view. */
static uint32_t *frames_shot_part(os64_gui_rect_t part) {
    os64_draw_ctx_t screen={0};
    screen.surf.width=screen.surf.pitch_px=800; screen.surf.height=600;
    screen.surf.pixels=os64_calloc(800u*600u,sizeof(uint32_t));
    g.paint_cache=yonder_paint_cache_new(32u<<20); g.paint_scratch=yonder_scratch_new();
    g.ui.dirty=part;
    view_paint(&g.view,&screen,NULL);
    yonder_paint_cache_free(g.paint_cache); g.paint_cache=NULL;
    yonder_scratch_free(g.paint_scratch); g.paint_scratch=NULL;
    yonder_canvas_keeps_free(g.canvas_keeps); g.canvas_keeps=NULL;
    return screen.surf.pixels;
}
/* The parent every case but the chain uses: blue, its frame at 100,50
 * with a 4px black border, so the content box is 200 by 100 at 104,54. */
#define FRAMES_PAINT_PARENT "<style>html,body{margin:0;background:#0000ff}" \
    "iframe{position:absolute;left:100px;top:50px;width:200px;height:100px;border:4px solid #000;padding:0}</style>"
/* A child with a background, a red strip at its top, a fixed yellow square
 * at (0,60), and more than its box holds. A drop forgets the fake answers,
 * so a case loading it answers it. */
#define FRAMES_PAINT_CHILD "<style>html{background:#00ff00}body{margin:0}#r{height:30px;background:#ff0000}" \
    "#tall{height:500px}#f{position:fixed;left:0;top:60px;width:10px;height:10px;background:#ffff00}</style>" \
    "<div id=r></div><div id=tall></div><div id=f></div>"
static void frames_paint_settle(void) {
    (void)frames_load_settle(NULL);
    frames_resources();
    (void)frames_lay_all();
}
static void frames_paint_round(void);
static void frames_paint_more(const char *html_type);
static const char *frames_read(const char *expr);
static void frames_paint_masks(const char *html_type);
static void frames_paint_cases(void) {
    uint64_t started_cycles=s_started_cycles;
    int64_t started_us=s_started_us, step_was=clock_step;
    frames_paint_round();
    s_started_cycles=started_cycles; s_started_us=started_us; clock_step=step_was;
}
static void frames_paint_round(void) {
    const char *html_type="Content-Type: text/html\r\n";
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    if (!s_frames_switch) {
        /* Frames off: no Page, the stand-in. */
        frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
        frames_paint_settle();
        uint32_t *px=stand_in_shot();
        check(g.page.first_child==NULL && frames_px(px,150,80)==0xf0f0f0u && frames_px(px,50,20)==0x0000ffu,
              "frames paint (frames off): the frame is the stand-in's panel, the page round it its own");
        os64_free(px);
        frames_load_drop();
        return;
    }
    frames_budget(false);

    /* A frame with no tree yet shows its parent; laid out, its document is
     * drawn in its content box, at its top, cut to the box; its content box
     * was marked for it. */
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe><div style=height:2000px></div>",
                     "https://fixture.test/page",true);
    (void)frames_load_settle(NULL);
    frames_resources();
    Page *a=frames_of(&g.page,"a");
    uint32_t *px=stand_in_shot();
    check(a!=NULL && a->tree==NULL && frames_px(px,150,100)==0x0000ffu && frames_px(px,102,80)==0x000000u,
          "frames paint: a frame not laid out yet is transparent over its parent, its border drawn");
    os64_free(px);
    uint32_t marked=s_damage_since.whole[WHOLE_FRAME], parts=s_damage_since.parts_frame;
    s_whole_by=WHOLE_PARTS;
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    (void)frames_lay_all();
    os64_gui_rect_t v=g.view.bounds;
    check(a!=NULL && a->tree!=NULL && s_damage_since.whole[WHOLE_FRAME]==marked &&
          s_damage_since.parts_frame>parts && s_whole_by==WHOLE_PARTS && s_parts_reach.x==v.x+104 &&
          s_parts_reach.y==v.y+54 && s_parts_reach.w==200 && s_parts_reach.h==100,
          "frames paint: a frame's layout marks its content box, as a frame's part");
    /* A repaint of a part away from the frame paints no frame (its paint
     * cache is made at its first paint). */
    px=frames_shot_part((os64_gui_rect_t){0,300,800,300});
    check(a!=NULL && a->frame_paint_cache==NULL && frames_px(px,50,400)==0x0000ffu,
          "frames paint: a repaint that touches no frame's box paints no frame");
    os64_free(px);
    px=stand_in_shot();
    check(frames_px(px,106,56)==0xff0000u && frames_px(px,299,83)==0xff0000u && frames_px(px,150,120)==0x00ff00u &&
          frames_px(px,303,153)==0x00ff00u && frames_px(px,108,118)==0xffff00u,
          "frames paint: the frame's document fills its content box, from its own top");
    check(frames_px(px,102,80)==0x000000u && frames_px(px,150,52)==0x000000u && frames_px(px,150,156)==0x000000u &&
          frames_px(px,150,170)==0x0000ffu && frames_px(px,320,80)==0x0000ffu && frames_px(px,50,20)==0x0000ffu,
          "frames paint: cut to its content box, the border and the page round it its parent's");
    check(a!=NULL && a->frame_paint_cache!=NULL,"frames paint: a frame's paint cache is its own, made at its first paint");
    os64_free(px);

    /* A scroll of the parent moves the frame and lays out no frame; the
     * frame's own scroll stays 0,0, so its fixed square moves with it. */
    s_frames_layout_owed=false;
    uint64_t laid=s_frames_laid, walks=s_frames_layout_walks, painted=s_frames_painted;
    scroll_to(0,20);
    (void)frames_lay_out();
    px=stand_in_shot();
    check(g.sy==20 && s_frames_laid==laid && s_frames_layout_walks==walks && s_frames_painted==painted+1 &&
          frames_px(px,106,36)==0xff0000u &&
          frames_px(px,106,59)==0xff0000u && frames_px(px,150,140)==0x0000ffu &&
          frames_px(px,108,98)==0xffff00u && frames_px(px,108,118)==0x00ff00u,
          "frames paint: a scroll of the parent repaints the frame where it went and lays no frame out");
    os64_free(px);
    scroll_to(0,0);

    /* A picture of the frame's that comes in marks the frame's box, and is
     * drawn in the frame. */
    frames_load_drop();
    fake_answer(NULL,"https://fixture.test/p.html",200,html_type,
                "<style>body{margin:0}img{display:block;width:20px;height:20px}</style><img src=a.png>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=p.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    yonder_picture_job_t *job=(yonder_picture_job_t *)frames_picture_out();
    if (a!=NULL && a->npics==1 && a->pics[0].state==PIC_WAITING && job!=NULL && job->generation==a->identity) {
        /* The pool's own job lands, then is released as a reaped job is. */
        uint32_t *red=os64_calloc(20*20,4);
        for (int i=0;i<20*20;i++) red[i]=0xffff0000u;
        yonder_picture_t product={.status=OS64_IMAGE_OK,.width=20,.height=20,
            .image={.width=20,.height=20,.pixels=red}};
        marked=s_damage_since.whole[WHOLE_FRAME]; parts=s_damage_since.parts_frame;
        s_parts_reach=(os64_gui_rect_t){0,0,0,0};
        picture_arrived(job,&product);
        pool_work.release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work));
        check(s_damage_since.whole[WHOLE_FRAME]==marked && s_damage_since.parts_frame>parts &&
              s_parts_reach.x==v.x+104 && s_parts_reach.y==v.y+54 && s_parts_reach.w==200 && s_parts_reach.h==100,
              "frames paint: a frame's picture coming in marks its content box");
        (void)frames_lay_all();
        px=stand_in_shot();
        check(frames_px(px,110,60)==0xff0000u && frames_px(px,130,60)==0x0000ffu,
              "frames paint: a frame's picture is drawn in the frame");
        os64_free(px);
    } else {
        check(false,"frames paint: the frame's picture is waiting");
    }
    frames_load_drop();

    /* A frame whose document paints nothing shows its parent through it,
     * light and dark; what its document draws is drawn over it. */
    fake_answer(NULL,"https://fixture.test/t.html",200,html_type,
                "<style>body{margin:0}#r{height:10px;background:#ff0000}</style><div id=r></div>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=t.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    px=stand_in_shot();
    check(frames_px(px,150,60)==0xff0000u && frames_px(px,150,100)==0x0000ffu,
          "frames paint: a frame with no background shows its parent where its document paints nothing");
    os64_free(px);
    s_dark=true;
    px=stand_in_shot();
    uint32_t outside=frames_px(px,50,20), inside=frames_px(px,150,100);
    check(inside==outside && inside!=kDark.paper && frames_px(px,150,60)!=inside,
          "frames paint: dark, the frame stays transparent over its parent, relit");
    os64_free(px);
    s_dark=false;
    frames_load_drop();

    /* A frame inside a frame, of another origin, inside a frame. */
    fake_answer(NULL,"https://fixture.test/n.html",200,html_type,
                "<style>html,body{margin:0}iframe{position:absolute;left:20px;top:20px;width:100px;height:50px;"
                "border:0}</style><iframe id=b src=https://b.test/g.html></iframe>");
    fake_answer(NULL,"https://b.test/g.html",200,html_type,"<style>html{background:#ff00ff}</style>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=n.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    Page *b=a!=NULL ? frames_of(a,"b") : NULL;
    px=stand_in_shot();
    check(b!=NULL && b->tree!=NULL && frames_px(px,104+20+50,54+20+25)==0xff00ffu &&
          frames_px(px,104+10,54+10)==0x0000ffu && frames_px(px,104+20+100+2,54+30)==0x0000ffu,
          "frames paint: a frame of another origin inside a frame is drawn in its box, its parent transparent round it");
    os64_free(px);
    frames_load_drop();

    /* A turned frame box turns its document with it: the strip at its top
     * is drawn at the box's bottom. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html style='transform:rotate(180deg)'></iframe>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    px=stand_in_shot();
    check(frames_px(px,150,140)==0xff0000u && frames_px(px,150,60)==0x00ff00u && frames_px(px,150,170)==0x0000ffu,
          "frames paint: a transformed frame box transforms its document with it");
    os64_free(px);
    frames_load_drop();

    /* A frame element (a frameset's, here made by a script) has no Page:
     * the stand-in. */
    frames_load_page(FRAMES_PAINT_PARENT "<style>frame{position:absolute;left:100px;top:50px;width:200px;height:100px;"
                     "border:4px solid #000;padding:0}</style><div id=d></div><script>var f=document.createElement('frame');"
                     "f.id='a';f.src='f.html';document.getElementById('d').after(f)</script>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    px=stand_in_shot();
    check(g.page.first_child==NULL && frames_px(px,150,80)==0xf0f0f0u,
          "frames paint: a frame with no Page is the stand-in");
    os64_free(px);
    frames_load_drop();

    /* THE DEPTH BOUND: a chain of frames, each filling the last, each its
     * own colour; the eighth deep is the deepest with a document, and its
     * colour is what the page shows (the ninth, refused, is about:blank,
     * transparent over it). */
    static char chain_urls[10][48], chain_bodies[10][200];
    for (int d=1;d<=9;d++) {
        snprintf(chain_urls[d],sizeof(chain_urls[d]),"https://fixture.test/c%d",d);
        snprintf(chain_bodies[d],sizeof(chain_bodies[d]),
                 "<style>html{background:#0000%02x}body{margin:0}iframe{display:block;border:0;width:300px;"
                 "height:200px}</style><iframe id=k src=c%d></iframe>",d*16,d+1);
        fake_answer(NULL,chain_urls[d],200,html_type,chain_bodies[d]);
    }
    frames_load_page("<style>body{margin:0}iframe{display:block;border:0;width:300px;height:200px}</style>"
                     "<iframe id=k src=c1></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    int depth=0, laid_depth=0;
    for (Page *k=frames_of(&g.page,"k");k!=NULL;k=frames_of(k,"k")) {
        depth++;
        if (k->tree!=NULL && !os64_streq(k->way.url,"about:blank")) laid_depth=depth;
    }
    px=stand_in_shot();
    check(depth==WAY_FRAME_DEPTH_MAX+1 && laid_depth==WAY_FRAME_DEPTH_MAX &&
          frames_px(px,10,10)==(uint32_t)(WAY_FRAME_DEPTH_MAX*16),
          "frames paint: a chain at the depth bound paints its deepest frame's document");
    os64_free(px);
    frames_load_drop();

    frames_paint_more(html_type);
    frames_paint_masks(html_type);

    /* A page with no frame paints as it did: the same pixels, allocations
     * and clock reads with the switch off and on. */
    frames_load_page("<style>body{margin:0;background:#fff}div{width:300px;height:80px;background:"
                     "linear-gradient(#f00,#00f);border-radius:12px;box-shadow:4px 4px 8px #000}</style>"
                     "<p>Some words</p><div></div>","https://fixture.test/page",true);
    frames_paint_settle();
    s_frames_switch=false;
    uint64_t now_was=now_reads;
    micros_hook=frames_micros_count; frames_micros_reads=0;
    size_t made=attempts;
    uint32_t *off=stand_in_shot();
    size_t made_off=attempts-made;
    uint64_t now_off=now_reads-now_was;
    unsigned micros_off=frames_micros_reads;
    s_frames_switch=true;
    now_was=now_reads; frames_micros_reads=0; made=attempts;
    uint32_t *on=stand_in_shot();
    micros_hook=NULL;
    check(off!=NULL && on!=NULL && memcmp(off,on,800u*600u*4u)==0 && attempts-made==made_off &&
          now_reads-now_was==now_off && frames_micros_reads==micros_off,
          "frames paint: a page with no frame paints the same pixels, allocations and clock reads, frames on or off");
    os64_free(off); os64_free(on);
    frames_load_drop();
}

/* A frame judged where it is painted (frame_on_screen): frame `a`, styled
 * `style`, on a page scrolled to `sy`, is painted in the view though its
 * box lies out of it. With a budget for one layout it is laid out before
 * `b`, an earlier frame out of view, and its layout and a picture landing
 * in it each mark the view: its box, or the whole view for a frame under a
 * transform (damage_unbounded). */
static void frames_seen_where_painted(const char *html_type, const char *style, int32_t sy, const char *what) {
    char html[512], line[160];
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    fake_answer(NULL,"https://fixture.test/p.html",200,html_type,
                "<style>body{margin:0}img{display:block;width:20px;height:20px}</style><img src=a.png>");
    snprintf(html,sizeof(html),FRAMES_PAINT_PARENT "<iframe id=b src=f.html style=top:2000px></iframe>"
             "<iframe id=a src=p.html style='%s'></iframe><div style=height:4000px></div>",style);
    frames_load_page(html,"https://fixture.test/page",true);
    (void)frames_load_settle(NULL);
    frames_resources();
    scroll_to(0,sy);
    uint32_t marked=s_damage_since.whole[WHOLE_FRAME], parts=s_damage_since.parts_frame;
    s_parts_reach=(os64_gui_rect_t){0,0,0,0};
    frames_budget(true);
    (void)frames_lay_out();
    frames_budget(false);
    Page *a=frames_of(&g.page,"a"), *b=frames_of(&g.page,"b");
    os64_gui_rect_t v=g.view.bounds, r=s_parts_reach;
    bool part_in_view=s_damage_since.parts_frame>parts && r.w>0 && r.h>0 &&
                      r.x<v.x+v.w && r.x+r.w>v.x && r.y<v.y+v.h && r.y+r.h>v.y;
    snprintf(line,sizeof(line),"frames paint: %s is laid out first and marks the view",what);
    check(a!=NULL && b!=NULL && a->tree!=NULL && b->tree==NULL &&
          (s_damage_since.whole[WHOLE_FRAME]==marked+1 || part_in_view),line);
    yonder_picture_job_t *job=(yonder_picture_job_t *)frames_picture_out();
    snprintf(line,sizeof(line),"frames paint: a picture landing in %s marks the view",what);
    if (a!=NULL && a->npics==1 && job!=NULL && job->generation==a->identity) {
        uint32_t *red=os64_calloc(20*20,4);
        yonder_picture_t product={.status=OS64_IMAGE_OK,.width=20,.height=20,
            .image={.width=20,.height=20,.pixels=red}};
        marked=s_damage_since.whole[WHOLE_FRAME]; parts=s_damage_since.parts_frame;
        picture_arrived(job,&product);
        pool_work.release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work));
        check(s_damage_since.whole[WHOLE_FRAME]==marked+1 || s_damage_since.parts_frame>parts,line);
    } else {
        check(false,line);
    }
    scroll_to(0,0);
    frames_load_drop();
}

/* The box's own Page, the two cuts, the marks a frame makes and those it
 * does not, its cache refused, the depth the paint stops at, and what a
 * frame's canvas and a script's change draw. */
static void frames_paint_more(const char *html_type) {
    /* Two sibling frames: each box draws its own Page's document. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    fake_answer(NULL,"https://fixture.test/m.html",200,html_type,"<style>html{background:#ff00ff}</style>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe><iframe id=b src=m.html style=left:400px>"
                     "</iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    uint32_t *px=stand_in_shot();
    check(frames_px(px,150,120)==0x00ff00u && frames_px(px,450,120)==0xff00ffu,
          "frames paint: two sibling frames each draw their own document in their own box");
    os64_free(px);
    frames_load_drop();

    /* Cut to what holds it: a frame half inside an overflow:hidden box;
     * past the box's edge is the parent's. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page("<style>html,body{margin:0;background:#0000ff}#o{position:absolute;left:100px;top:50px;"
                     "width:100px;height:100px;overflow:hidden}iframe{display:block;width:200px;height:100px;"
                     "border:0}</style><div id=o><iframe id=a src=f.html></iframe></div>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    px=stand_in_shot();
    check(frames_px(px,150,120)==0x00ff00u && frames_px(px,199,120)==0x00ff00u && frames_px(px,200,120)==0x0000ffu &&
          frames_px(px,250,120)==0x0000ffu,
          "frames paint: a frame inside an overflow:hidden box is cut at the box's edge");
    os64_free(px);
    frames_load_drop();

    /* Cut to the part painted: a repaint of a part through the frame's box
     * leaves what lies outside the part, the frame's strip above it
     * included, as it was (the screen starts black). */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    px=frames_shot_part((os64_gui_rect_t){0,100,800,500});
    check(frames_px(px,150,60)==0 && frames_px(px,150,99)==0 && frames_px(px,50,20)==0 &&
          frames_px(px,150,120)==0x00ff00u && frames_px(px,50,120)==0x0000ffu,
          "frames paint: a repaint of a part through a frame draws the frame inside the part alone");
    os64_free(px);
    frames_load_drop();

    /* A committed navigation lets the frame's tree go: its box is marked,
     * its paint cache emptied, and its box shows the parent until the next
     * document is laid out. */
    fake_answer(NULL,"https://fixture.test/gr.html",200,html_type,
                "<style>body{margin:0}div{height:100px;background:linear-gradient(#ff0000,#0000ff)}</style><div></div>");
    fake_answer(NULL,"https://fixture.test/t2.html",200,html_type,"<p>x</p>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=gr.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    Page *a=frames_of(&g.page,"a");
    os64_free(stand_in_shot());
    check(a!=NULL && yonder_paint_cache_counts(a->frame_paint_cache).entries>0,
          "frames paint: a frame's gradient is kept in its own cache");
    /* The record's paint line counts the frame's cache beside the
     * window's, after a second paint that finds what the first made. */
    if (a!=NULL && a->frame_paint_cache!=NULL && g.page.diag!=NULL) {
        os64_free(stand_in_shot());
        yonder_paint_cache_counts_t k=yonder_paint_cache_counts(a->frame_paint_cache);
        static char record[16384];
        char want[160];
        diag_paint(&g.page);
        yonder_diag_render(g.page.diag,record,sizeof(record));
        os64_snprintf(want,sizeof(want),"; the frames' paint caches (1): %lu blocks found, %lu made, ",
                      (unsigned long)k.hits,(unsigned long)k.made);
        check(k.made>0 && k.hits>0 && strstr(record,want)!=NULL,
              "frames paint: the record's paint line counts the frame's paint cache");
    } else {
        check(false,"frames paint: the page keeps a record for its paint line");
    }
    uint32_t marked=s_damage_since.whole[WHOLE_FRAME], parts=s_damage_since.parts_frame;
    check(frames_js("document.getElementById('a').src='t2.html'"),"frames paint: the parent navigates its frame");
    (void)frames_load_settle(NULL);
    a=frames_of(&g.page,"a");
    px=stand_in_shot();
    check(a!=NULL && a->tree==NULL && s_damage_since.whole[WHOLE_FRAME]==marked && s_damage_since.parts_frame>parts &&
          yonder_paint_cache_counts(a->frame_paint_cache).entries==0 && frames_px(px,150,100)==0x0000ffu,
          "frames paint: a committed navigation marks the frame's box, empties the cache, and shows the parent");
    os64_free(px);
    frames_load_drop();

    /* The painter's counts are the parent's after a frame: a layer refused
     * before the frame is still counted; an opacity group round a frame is
     * laid over its parent. */
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<style>.m{position:absolute;left:0;top:0;width:800px;height:600px;"
                     "mask:linear-gradient(#000 0 0)}</style><div class=m>m</div><div class=m>m</div>"
                     "<div class=m>m</div><div class=m>m</div><div class=m>m</div><div class=m>m</div>"
                     "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    px=stand_in_shot();
    check(yonder_paint_layers_refused>0 && frames_px(px,150,120)==0x00ff00u,
          "frames paint: a layer refused before a frame is still counted after the frame's paint");
    os64_free(px);
    frames_load_drop();
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html style=opacity:0.5></iframe>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    px=stand_in_shot();
    uint32_t half=frames_px(px,150,120);
    check((half>>16)==0 && ((half>>8)&0xff)>=0x70 && ((half>>8)&0xff)<=0x90 && (half&0xff)>=0x70 && (half&0xff)<=0x90,
          "frames paint: an opacity group round a frame lays it at half over its parent");
    os64_free(px);
    frames_load_drop();

    /* A frame that cannot show marks nothing: a hidden frame's picture
     * coming in, and a frame laid out out of view inside an opacity group,
     * which would mark the whole view if it could show. */
    fake_answer(NULL,"https://fixture.test/p.html",200,html_type,
                "<style>body{margin:0}img{display:block;width:20px;height:20px}</style><img src=a.png>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=p.html style=display:none></iframe>",
                     "https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    yonder_picture_job_t *job=(yonder_picture_job_t *)frames_picture_out();
    if (a!=NULL && a->npics==1 && job!=NULL && job->generation==a->identity) {
        uint32_t *red=os64_calloc(20*20,4);
        yonder_picture_t product={.status=OS64_IMAGE_OK,.width=20,.height=20,
            .image={.width=20,.height=20,.pixels=red}};
        marked=s_damage_since.whole[WHOLE_FRAME]; parts=s_damage_since.parts_frame;
        picture_arrived(job,&product);
        pool_work.release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work));
        check(a->tree==NULL && s_damage_since.whole[WHOLE_FRAME]==marked && s_damage_since.parts_frame==parts,
              "frames paint: a hidden frame's picture coming in marks nothing");
    } else {
        check(false,"frames paint: the hidden frame's picture is waiting");
    }
    frames_load_drop();
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html style=top:2000px;opacity:0.5></iframe>"
                     "<div style=height:3000px></div>","https://fixture.test/page",true);
    (void)frames_load_settle(NULL);
    frames_resources();
    marked=s_damage_since.whole[WHOLE_FRAME]; parts=s_damage_since.parts_frame;
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    check(a!=NULL && a->tree!=NULL && s_damage_since.whole[WHOLE_FRAME]==marked && s_damage_since.parts_frame==parts,
          "frames paint: a frame laid out out of view marks nothing");
    frames_load_drop();
    frames_seen_where_painted(html_type,"position:fixed;top:10px",1000,"a fixed frame on a page scrolled past its box");
    frames_seen_where_painted(html_type,"top:2000px;transform:translateY(-1900px)",0,"a frame a transform moves into view");

    /* A paint cache that finds no memory is asked for once, then again
     * only after the frame's next layout. Every allocation of the cache's
     * own size is refused (fail_size), and that size is found by refusing
     * each in turn until one makes the cache fail. */
    size_t cache_size=0;
    for (size_t n=1;n<=4096 && cache_size==0;n++) {
        fail_size=n;
        yonder_paint_cache_t *t=yonder_paint_cache_new(1);
        fail_size=0;
        if (t==NULL) cache_size=n;
        else yonder_paint_cache_free(t);
    }
    fake_answer(NULL,"https://fixture.test/f.html",200,html_type,FRAMES_PAINT_CHILD);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=f.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    a=frames_of(&g.page,"a");
    size_t asked[4];
    fail_size=cache_size;
    for (int i=0;i<4;i++) { asked[i]=attempts; os64_free(stand_in_shot()); }
    size_t shot_end=attempts;
    fail_size=0;
    check(cache_size!=0 && a!=NULL && a->frame_paint_cache==NULL && asked[1]-asked[0]==shot_end-asked[3]+1 &&
          asked[2]-asked[1]==shot_end-asked[3] && asked[3]-asked[2]==shot_end-asked[3],
          "frames paint: a paint cache that found no memory is asked for once, not at every paint");
    check(frames_js("document.getElementById('a').contentDocument.getElementById('r').style.height='20px'"),
          "frames paint: a parent script changes the frame's document");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    os64_free(stand_in_shot());
    check(a!=NULL && a->frame_paint_cache!=NULL,"frames paint: after the frame's next layout its cache is asked for again");
    frames_load_drop();

    /* THE PAINT'S OWN DEPTH: a script builds frames inside frames past any
     * load's bound, each filling the last, each its own colour; the paint
     * stops at FRAME_PAINT_DEPTH, so that level's colour is what shows. */
    frames_load_page("<style>html,body{margin:0;background:#0000ff}</style><p id=r></p>","https://fixture.test/page",true);
    frames_paint_settle();
    const int deep=FRAME_PAINT_DEPTH+4;
    char chain[600];
    snprintf(chain,sizeof(chain),
             "var d=document;for(var i=1;i<=%d;i++){var f=d.createElement('iframe');f.id='k';"
             "f.style.cssText='display:block;border:0;width:300px;height:200px';"
             "(d.body||d.documentElement).appendChild(f);d=f.contentDocument;"
             "d.documentElement.style.backgroundColor='#00'+(256+i*12).toString(16).slice(1)+'00';"
             "if(d.body)d.body.style.margin='0'}",deep);
    check(frames_js(chain),"frames paint: a script builds a chain of frames");
    frames_paint_settle();
    /* The load's bound says so on the record; the badge it raises lays the
     * window out, which in this host has no size, so the view is put back. */
    static char record[4096];
    (void)yonder_diag_render(g.page.diag,record,sizeof(record));
    check(strstr(record,"FAILED frame: too-deep")!=NULL,"frames paint: the chain past a load's bound is on the record");
    g.view.bounds=(os64_gui_rect_t){0,0,800,600};
    int depth=0, laid=0;
    for (Page *k=frames_of(&g.page,"k");k!=NULL;k=frames_of(k,"k")) {
        depth++;
        if (k->tree!=NULL) laid=depth;
    }
    px=stand_in_shot();
    check(depth==deep && laid==FRAME_PAINT_DEPTH && frames_px(px,10,10)==(uint32_t)(FRAME_PAINT_DEPTH*12)<<8,
          "frames paint: the paint stops at its own depth bound, the levels within it laid out and drawn, "
          "none below");
    os64_free(px);
    /* A frame below the bound reads as one with no box: its view 0 by 0,
     * laid out alone at 0 by 0 for a box read, its chain not laid out. */
    uint64_t laid_frames=s_frames_laid;
    char deeper[600];
    snprintf(deeper,sizeof(deeper),
             "(function(){var d=document,w=null;for(var i=0;i<%d;i++){var f=d.getElementById('k');"
             "w=f.contentWindow;d=f.contentDocument}"
             "return [d.documentElement.getBoundingClientRect().width<=1,w.innerWidth,w.innerHeight]})()",
             FRAME_PAINT_DEPTH+2);
    check(os64_streq(frames_read(deeper),"true,0,0") && s_frames_laid==laid_frames+1,
          "frames paint: a frame below the paint's bound reads as one with no box, and only it is laid out");
    frames_load_drop();

    /* A frame's canvas, drawn by the frame's own script, is drawn in the
     * frame's box over the frame's own document (its damage and its
     * keeps: test_yonder_frames_geometry.inc). A parent script's change
     * to the frame's document is drawn at its next layout. */
    fake_answer(NULL,"https://fixture.test/cv.html",200,html_type,
                "<style>html{background:#00ff00}body{margin:0}canvas{display:block}</style>"
                "<canvas id=c width=50 height=50></canvas><script>var x=document.getElementById('c')"
                ".getContext('2d');x.fillStyle='#ff0000';x.fillRect(0,0,50,50)</script>");
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=cv.html></iframe>","https://fixture.test/page",true);
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    a=frames_of(&g.page,"a");
    canvas_bitmap_t bitmap;
    const os64_html_node_t *cv=a!=NULL ? probe_id_in(a->way.doc,"c") : NULL;
    bool drawn=cv!=NULL && yonder_scripts_canvas_bitmap(page_host(a),cv,&bitmap) && bitmap.pixels!=NULL &&
               (bitmap.pixels[0]&0xffffffu)==0xff0000u;
    px=stand_in_shot();
    check(drawn && frames_px(px,120,70)==0xff0000u && frames_px(px,200,120)==0x00ff00u,
          "frames paint: a canvas the frame's script drew is drawn in the frame's box");
    os64_free(px);
    check(frames_js("document.getElementById('a').contentDocument.documentElement.style.background='#ff00ff'"),
          "frames paint: a parent script restyles the frame's document");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    px=stand_in_shot();
    check(frames_px(px,200,120)==0xff00ffu,"frames paint: a script's change to a frame's document is drawn");
    os64_free(px);
    frames_load_drop();
}

/* What a frame's sheets put behind and over its boxes (yonder.c's
 * frame_lay_out, css_pictures): a box masked by an SVG picture, one cut to
 * a ring by gradient masks composited, and one behind which a sheet puts
 * an SVG picture, side by side at the frame's top; and a box the frame's
 * own script, told by a message, later gives a class bringing a mask of
 * its own, which was never asked for until then. White paper, so the top level and the frame paint
 * the same where nothing is drawn. */
#define FRAMES_MASK_SVG(shape) "url(\"data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' " \
    "width='24' height='24'%3E" shape "%3C/svg%3E\")"
/* One picture, a green left half, is #s's mask and #b's background: the
 * host's pool holds one job at a time, so a document's first layout names
 * one picture, and .late's is asked for alone, later. */
#define FRAMES_MASK_HALF FRAMES_MASK_SVG("%3Crect width='12' height='24' fill='%2300ff00'/%3E")
#define FRAMES_MASKED "<style>html{background:#fff}body{margin:0}div{position:absolute;top:0;width:24px;height:24px}" \
    "#s{left:0;background:#f00;mask:" FRAMES_MASK_HALF " 0 0/100% 100% no-repeat}" \
    "#g{left:40px;width:16px;height:16px;padding:4px;background:#f00;" \
    "mask:linear-gradient(#000 0 0) content-box,linear-gradient(#000 0 0);mask-composite:exclude}" \
    "#b{left:80px;background:" FRAMES_MASK_HALF " 0 0/100% 100% no-repeat}" \
    "#k{left:120px;background:#00f}" \
    ".late{mask:" FRAMES_MASK_SVG("%3Crect y='12' width='24' height='12'/%3E") " 0 0/100% 100% no-repeat}</style>" \
    "<div id=s></div><div id=g></div><div id=b></div><div id=k></div>" \
    "<script>addEventListener('message',function(){document.getElementById('k').className='late'})</script>"
/* The pictures out, run and landed one by one as the pool would. */
static void frames_masks_land(void) {
    for (int i=0;i<16 && frames_picture_out()!=NULL;i++) {
        (void)data_run_held();
        frames_resources();
    }
}
/* The points the boxes are judged at, from the document's top left: the
 * SVG mask's kept and cut halves, the ring and the hole it leaves, the
 * picture behind, and the late box's top and bottom. */
static const int32_t frames_mask_points[][2]={{4,12},{20,12},{42,12},{52,12},{84,12},{132,4},{132,20}};
enum { FRAMES_MASK_POINTS = sizeof(frames_mask_points)/sizeof(frames_mask_points[0]) };
static void frames_mask_read(const uint32_t *px, int32_t ox, int32_t oy, uint32_t *out) {
    for (int i=0;i<FRAMES_MASK_POINTS;i++)
        out[i]=frames_px(px,ox+frames_mask_points[i][0],oy+frames_mask_points[i][1]);
}
/* The document at (ox,oy) painted and read once a paint sends for nothing
 * more: an SVG picture is drawn from pixels made for the size it is
 * drawn at, which its first paint asks the workers for. */
static void frames_mask_shot(int32_t ox, int32_t oy, uint32_t *out) {
    for (int round=0;round<4;round++) {
        uint32_t *px=stand_in_shot();
        frames_mask_read(px,ox,oy,out);
        os64_free(px);
        if (frames_picture_out()==NULL) break;
        frames_masks_land();
        (void)page_lay_out(&g.page,800,600,g.zoom,&g.page);
        (void)frames_lay_all();
    }
}
static void frames_paint_masks(const char *html_type) {
    /* At the top level. The probe's page is laid out before its pool is
     * open, so its pictures are gathered here as the walk after a root's
     * layout gathers them (css_pictures), and it is laid out again once
     * they have arrived, as the loop does. */
    frames_load_page(FRAMES_MASKED,"https://fixture.test/page",true);
    frames_paint_settle();
    css_pictures(&g.page);
    frames_masks_land();
    (void)page_lay_out(&g.page,800,600,g.zoom,&g.page);
    uint32_t top[FRAMES_MASK_POINTS], late_top[FRAMES_MASK_POINTS];
    frames_mask_shot(0,0,top);
    check(top[0]==0xff0000u && top[1]==0xffffffu && top[2]==0xff0000u && top[3]==0xffffffu && top[4]==0x00ff00u &&
          top[5]==0x0000ffu && top[6]==0x0000ffu,
          "frames paint: at the top level the SVG mask keeps its half, the ring is cut, and the picture is behind "
          "its box");
    /* With the class, the box keeps its lower half, as #s keeps its left
     * one: the frame is judged against that. */
    memcpy(late_top,top,sizeof(top));
    late_top[5]=0xffffffu;
    frames_load_drop();

    /* In a frame, at its content box's corner (104,54). */
    fake_answer(NULL,"https://fixture.test/k.html",200,html_type,FRAMES_MASKED);
    frames_load_page(FRAMES_PAINT_PARENT "<iframe id=a src=k.html></iframe>","https://fixture.test/page",true);
    frames_paint_settle();
    frames_scripts_settle();
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    frames_masks_land();
    (void)frames_lay_all();
    uint32_t in[FRAMES_MASK_POINTS];
    frames_mask_shot(104,54,in);
    check(memcmp(in,top,sizeof(in))==0,
          "frames paint: a frame's masked boxes and the picture behind its box paint the pixels they paint at "
          "the top level");
    check(frames_js("document.getElementById('a').contentWindow.postMessage('go','*')"),
          "frames paint: the frame's script is told to give its box the class");
    frames_scripts_settle();
    Page *a=frames_of(&g.page,"a");
    const os64_html_node_t *k=a!=NULL ? probe_id_in(a->way.doc,"k") : NULL;
    const os64_html_attr_t *kc=k!=NULL ? os64_html_attr(k,"class") : NULL;
    check(kc!=NULL && os64_streq(kc->value,"late"),"frames paint: the frame's own script gave its box the class");
    s_frames_owed=true;
    frames_resources();
    (void)frames_lay_all();
    frames_masks_land();
    (void)frames_lay_all();
    frames_mask_shot(104,54,in);
    check(memcmp(in,late_top,sizeof(in))==0,
          "frames paint: a mask a frame's class brings after its first layout is sent for and cuts its box as "
          "at the top level");
    frames_load_drop();
}
