/* SHEETS THAT ARRIVE TOGETHER (sheets_settle): the page on screen is laid
 * out once for every sheet a pass of the loop brings, before anything that
 * acts on the layout or reads it, and a pass with none lays out nothing. A
 * sheet comes by its worker's answer (sheet_land); a pass is the window
 * loop's order for it (together_pass). */

static uint64_t s_together_from;
static void together_from(void) { s_together_from=geometry_layout_total; }
static unsigned together_layouts(void) { return (unsigned)(geometry_layout_total-s_together_from); }

static bool together_pass(void) {
    bool ran=script_turn();
    if (g.sheets_owed) sheets_settle();
    pictures_settle();
    return ran;
}
/* Passes until none runs a task: how many it took, 0 for more than `most`. */
static int together_passes(int most) {
    for (int n=1;n<=most;n++) if (!together_pass()) return n;
    return 0;
}
/* A page with `body`, and `n` sheets a script's links ask for: /0.css on,
 * each link's id l0 on, its `load` and `error` the page's own `came(i)`. */
static void together_page(const char *body, int n) {
    char html[2048];
    snprintf(html,sizeof(html),"<!doctype html><style>div{width:10px;height:10px;margin:0}</style>%s"
             "<script>function came(i){}function bring(n){for(let i=0;i<n;i++){var l=document.createElement('link');"
             "l.rel='stylesheet';l.id='l'+i;l.href='/'+i+'.css';l.onload=l.onerror=()=>came(i);document.head.append(l)}}</script>",body);
    frames_load_page(html,"https://fixture.test/page",true);
    char code[64];
    snprintf(code,sizeof(code),"bring(%d)",n);
    check(frames_js(code) && together_passes(20)>0 && nsheet_jobs==n && !g.sheets_owed,"together: the sheets are asked for");
    together_from();
}
/* The page is let go, the answers of the sheets it did not wait for too. */
static void together_drop(void) {
    frames_load_drop();
    while (sheet_land("",NULL)) { }
}
static bool together_land(int i) {
    char tail[16], css[64];
    snprintf(tail,sizeof(tail),"/%d.css",i);
    snprintf(css,sizeof(css),"#c%d{width:%dpx}",i,100+i);
    return sheet_land(tail,css);
}
#define TOGETHER_FIVE "<div id=c0></div><div id=c1></div><div id=c2></div><div id=c3></div><div id=c4></div>"
static bool together_applied(int from, int to) {
    for (int i=from;i<to;i++) {
        char id[16];
        snprintf(id,sizeof(id),"c%d",i);
        if (rules_w(id)!=100+i) return false;
    }
    return true;
}

/* Whether the page's variable `name` reads `want`. The question writes an
 * attribute, so it is asked after the layouts are counted. */
static bool together_said(const char *name, const char *want) {
    char code[128];
    snprintf(code,sizeof(code),"document.getElementById('c0').title=%s",name);
    return frames_js(code) && attr_is(probe_id("c0"),"title",want);
}

/* How many layouts a batch costs, and who makes them. */
static void together_batches(void) {
    /* Five in one pass, then one alone, then a pass with none. */
    together_page(TOGETHER_FIVE,5);
    check(together_land(0) && together_land(1) && together_land(2) && together_land(3) && together_layouts()==0 &&
          g.sheets_owed && rules_w("c0")==10,"together: four sheets come and nothing is laid out as they do");
    sheets_settle();
    check(together_layouts()==1 && together_applied(0,4) && rules_w("c4")==10 && !g.sheets_owed && !g.page.sheets_changed,
          "together: one layout takes all four");
    (void)together_passes(20);
    check(together_layouts()==1,"together: their load events change nothing, so nothing more is laid out");
    check(together_land(4) && together_layouts()==1,"together: one alone waits for the pass too");
    sheets_settle();
    check(together_layouts()==2 && together_applied(0,5),"together: and is laid out in that pass");
    sheets_settle();
    check(together_layouts()==2,"together: a pass no sheet came in lays out nothing");
    together_drop();

    /* The last of them fails: alone, no layout; after others, theirs. */
    together_page(TOGETHER_FIVE,2);
    check(sheet_land("/0.css",NULL) && sheet_land("/1.css",NULL) && !g.sheets_owed && together_layouts()==0,
          "together: sheets that fail owe no layout");
    together_drop();
    together_page(TOGETHER_FIVE,2);
    check(together_land(0) && sheet_land("/1.css",NULL),"together: one comes and the last fails");
    sheets_settle();
    check(together_layouts()==1 && together_applied(0,1),"together: the one that came is laid out");
    together_drop();

    /* A window nothing of is seen settles as one that is. */
    together_page(TOGETHER_FIVE,2);
    g.covered=true;
    check(together_land(0) && together_land(1),"together: two come under a covered window");
    sheets_settle();
    check(together_layouts()==1 && together_applied(0,2),"together: and are laid out");
    g.covered=false;
    together_drop();

    /* A picture's size moved the page in the same pass: one layout. */
    together_page(TOGETHER_FIVE,2);
    check(together_land(0) && together_land(1),"together: two come beside a picture");
    g.pictures_moved=true;
    sheets_settle();
    pictures_settle();
    check(together_layouts()==1 && !g.pictures_moved && together_applied(0,2),"together: one layout pays for the picture as well");
    together_drop();
}

/* What pays before the pass's own layout does. */
static void together_paid_before(void) {
    /* A script's read of the layout, and of the computed style. */
    static const char *const kReads[]={"document.getElementById('c0').offsetWidth",
                                       "parseInt(getComputedStyle(document.getElementById('c0')).width)"};
    for (size_t i=0;i<sizeof(kReads)/sizeof(kReads[0]);i++) {
        char code[256];
        together_page(TOGETHER_FIVE,2);
        check(together_land(0) && together_land(1),"together: two come before a script reads");
        snprintf(code,sizeof(code),"window.v=String(%s)",kReads[i]);
        check(frames_js(code) && together_layouts()==1,"together: the read lays out, once");
        if (g.sheets_owed) sheets_settle();
        check(together_layouts()==1 && !g.sheets_owed,"together: the pass has nothing left to lay out");
        check(together_said("v","100"),"together: the read saw the sheets");
        together_drop();
    }
    /* A script's change: its rebuild takes them in. */
    together_page(TOGETHER_FIVE,2);
    check(together_land(0) && together_land(1) && frames_js("document.getElementById('c4').style.width='77px'") &&
          together_layouts()==1 && together_applied(0,2) && rules_w("c4")==77,"together: a change's rebuild takes the sheets in");
    sheets_settle();
    check(together_layouts()==1,"together: and the pass lays out nothing more");
    together_drop();
    /* A link taken out, or turned off, before the layout: never laid in. */
    static const char *const kGone[]={"document.getElementById('l0').remove()","document.getElementById('l0').disabled=true",
                                      "document.getElementById('l0').sheet.disabled=true"};
    for (size_t i=0;i<sizeof(kGone)/sizeof(kGone[0]);i++) {
        together_page(TOGETHER_FIVE,2);
        check(together_land(0) && together_land(1) && frames_js(kGone[i]),"together: a link goes before its sheet is laid in");
        if (g.sheets_owed) sheets_settle();
        check(together_layouts()==1 && rules_w("c0")==10 && rules_w("c1")==101,"together: one layout, without the sheet that went");
        together_drop();
    }
    /* What a task asked of the window acts on the page with them: a focus,
     * which shows its control, and a fragment's scroll. */
    static const char *const kAsks[]={"document.getElementById('in').focus()","document.getElementById('f').reset()"};
    for (size_t i=0;i<sizeof(kAsks)/sizeof(kAsks[0]);i++) {
        together_page(TOGETHER_FIVE "<form id=f><input id=in></form>",2);
        check(together_land(0) && together_land(1),"together: two come before a focus or a reset");
        check(frames_js(kAsks[i]) && !g.page.sheets_changed && together_applied(0,2),
              "together: what the task asked for is carried out on the page with the sheets in");
        together_from();
        sheets_settle();
        check(together_layouts()==0,"together: and the pass lays out nothing more for them");
        together_drop();
    }
    together_page("<div id=c0></div><p id=at>here</p><div style='height:4000px'></div>",1);
    check(sheet_land("/0.css","#c0{height:900px}"),"together: a sheet that moves the target comes");
    check(frames_js("location.hash='at'"),"together: and the page goes to the target");
    (void)together_passes(20);
    const flow_box_t *at=rules_box("at");
    check(at!=NULL && g.sy>=(int32_t)zoomed_px(900,g.page.laid_zoom) && g.sy==flow_box_doc_rect(at,(flow_point_t){0,0}).y,
          "together: the scroll is to where the sheet puts it");
    together_drop();
    /* A link's `load` focuses a field its sheet makes visible: focus()
     * reads the layout to know whether the field can take it, which lays
     * the sheet in, so the field has the keyboard in that pass. */
    together_page("<div id=c0></div><input id=in style='visibility:hidden'>",1);
    check(frames_js("came=i=>document.getElementById('in').focus({preventScroll:true})"),"together: a load is to focus a field");
    forms_build();
    os64_ui_set_focus(&g.ui,&g.view);
    together_from();
    FormWidget *in=probe_field("in");
    check(in!=NULL && in->w->hidden && sheet_land("/0.css","#in{visibility:visible !important}") && in->w->hidden,
          "together: a sheet that makes it visible comes");
    (void)together_pass();
    in=probe_field("in");
    check(in!=NULL && !in->w->hidden && g.ui.focus==in->w,"together: the keyboard is the field's in that pass");
    together_drop();
    /* A step back within the page, to a place only the sheet's page has. */
    together_page("<div id=c0 style='height:4000px'></div>",1);
    g.page.document=1;
    check(frames_js("scrollTo(0,3000);history.pushState(null,'','?two');scrollTo(0,0);"
                    "document.getElementById('c0').style.height='1000px'") && together_passes(20)>0,
          "together: a page is made shorter than the entry it can step back to");
    together_from();
    check(sheet_land("/0.css","#c0{height:4000px !important}"),"together: a sheet makes it as tall again");
    session_go(-1,WAY_BY_BROWSER,NULL);
    check(together_layouts()==1 && g.sy==(int32_t)zoomed_px(3000,g.page.laid_zoom),"together: the step back is to the entry's own place");
    together_drop();
}

/* What a link's own `load` sees. */
static void together_events(void) {
    together_page(TOGETHER_FIVE,3);
    check(frames_js("window.seen='';came=i=>{seen+=i+':'+document.getElementById('c'+i).offsetWidth+' '}"),"together: the page listens");
    together_from();
    check(together_land(0) && together_land(1) && together_land(2),"together: three come");
    (void)together_passes(20);
    check(together_layouts()==1,"together: one layout answers all their loads");
    check(together_said("seen","0:100 1:101 2:102 "),"together: each load finds its sheet applied");
    together_drop();

    /* The first thing a `load` reads is where the page is scrolled to, and
     * its sheet makes the page shorter: the place it is at with the sheet
     * in, in one layout. The window's size asks for none. */
    static const char *const kPlaces[]={"scrollY","pageYOffset"};
    for (size_t i=0;i<sizeof(kPlaces)/sizeof(kPlaces[0]);i++) {
        char code[256];
        together_page("<div id=c0></div><div id=tall style='height:5000px'></div>",1);
        snprintf(code,sizeof(code),"scrollTo(0,3000);window.was=scrollY;came=i=>{window.w=innerWidth;now=%s;"
                 "document.documentElement.offsetHeight;after=scrollY}",kPlaces[i]);
        check(frames_js(code) && together_passes(20)>0,"together: a tall page is scrolled down");
        together_from();
        check(sheet_land("/0.css","#tall{height:1200px !important}"),"together: a sheet makes it shorter");
        check(frames_js("window.w=innerWidth") && together_layouts()==0,"together: the window's size lays nothing out");
        (void)together_passes(20);
        check(together_layouts()==1,"together: one layout serves its load's reads and the pass");
        check(together_said("[was===3000,now<1300,now===after].join()","true,true,true"),
              "together: its load reads the scroll the page has with it");
        together_drop();
    }

    /* A script that changes the page at every sheet's `load`, the sheets
     * coming one a pass: it ends, with each sheet asked for once, each load
     * told once and at most one rebuild and one sheet's layout a sheet. */
    together_page(TOGETHER_FIVE,5);
    unsigned submits=sheet_submits;
    check(frames_js("window.loads='';came=i=>{loads+=i;document.getElementById('c4').style.marginLeft=(i+1)+'px'}"),
          "together: the page changes itself at every load");
    together_from();
    int came=0, passes=0;
    while (passes<40 && (nsheet_jobs>0 || g.sheets_owed)) {
        for (int i=0;i<5;i++)
            if (together_land(i)) { came++; break; }
        (void)together_pass();
        passes++;
    }
    check(together_passes(20)>0 && nsheet_jobs==0 && came==5 && together_applied(0,5),
          "together: every sheet is answered once and laid in, and the page settles");
    check(together_layouts()<=10,"together: with no more than two layouts a sheet");
    check(sheet_submits==submits,"together: and no sheet asked for a second time");
    check(together_said("loads.length+':'+loads.split('').sort().join('')","5:01234"),"together: each load is told once");
    together_drop();
}

/* The record, and a page with no memory for the layout. */
static void together_record(void) {
    together_page(TOGETHER_FIVE,2);
    check(together_land(0),"together: a sheet comes before the record is written");
    g.page.record_owed=false;
    diag_pictures_in(&g.page);
    check(g.page.record_owed,"together: the record waits for the sheet's layout");
    sheets_settle();
    pictures_settle();
    check(!g.page.record_owed && together_layouts()==1,"together: and is written after it");
    together_drop();

    /* The reading chord reads the page with the sheet in. */
    char dir[sizeof(s_diag.dir)];
    memcpy(dir,s_diag.dir,sizeof(dir));
    os64_strcopy(s_diag.dir,sizeof(s_diag.dir),"/tmp/diag");
    together_page(TOGETHER_FIVE,1);
    check(together_land(0),"together: a sheet comes before a reading is asked for");
    diag_asked();
    check(together_layouts()==1 && !g.page.sheets_changed && together_applied(0,1),"together: the reading is of the page with it");
    together_drop();
    memcpy(s_diag.dir,dir,sizeof(dir));

    together_page(TOGETHER_FIVE,2);
    check(together_land(0),"together: a sheet comes with no memory to lay it out");
    geometry_refuse_layout=true;
    sheets_settle();
    unsigned tried=together_layouts();
    check(tried>=1 && !g.sheets_owed && g.page.sheets_changed,"together: the layout is tried, and still owed to the page");
    for (int i=0;i<5;i++) (void)together_pass();
    check(together_layouts()==tried && frames_record_count("FAILED layout: ")==1 && frames_record_times("FAILED layout: ")==1,
          "together: it is not tried again at each pass");
    geometry_refuse_layout=false;
    check(together_land(1),"together: the next sheet comes");
    sheets_settle();
    check(!g.page.sheets_changed && together_applied(0,2),"together: and its layout takes both");
    together_drop();

    /* A page left with the layout owed: the next one owes nothing. */
    together_page(TOGETHER_FIVE,1);
    check(together_land(0) && g.sheets_owed,"together: a page is left with a sheet to lay in");
    together_drop();
    frames_load_page("<!doctype html><p>next</p>","https://fixture.test/next",true);
    (void)together_passes(20);
    together_from();
    g.sheets_owed=true;
    sheets_settle();
    check(together_layouts()==0 && !g.sheets_owed,"together: a page with no sheet to lay in is not laid out for one");
    together_drop();
}

static void together_bell(uint32_t mask) {
    os64_gui_event_t bell={.type=OS64_GUI_EVENT_DOORBELL,.doorbell={.mask=mask}};
    on_doorbell(&g.ui,&bell);
}
/* A sheet's job given back with no product, as a cancelled one is. */
static bool together_cancelled(const char *tail) {
    for (int i=0;i<nsheet_jobs;i++) {
        yonder_sheet_job_t *job=sheet_jobs[i].job;
        size_t n=strlen(job->url), t=strlen(tail);
        if (n<t || strcmp(job->url+n-t,tail)!=0) continue;
        os64_work_id_t id=sheet_jobs[i].id;
        sheet_jobs[i]=sheet_jobs[--nsheet_jobs];
        reaped(id,job,NULL);
        return true;
    }
    return false;
}
/* The pool breaks: the window hears of it at its bell and lets the pool go,
 * which releases the jobs still out (os64/work.h), and none is reaped. */
static void together_pool_breaks(void) {
    pool_error=-1;
    together_bell(BELL_WORK);
    pool_error=0;
    while (nsheet_jobs>0) yonder_sheet_release(sheet_jobs[--nsheet_jobs].job,NULL);
}

/* The window's pool breaks with sheets still out. */
static void together_no_pool(void) {
    /* On the page on screen: what came is laid in once, and a rebuild after
     * it asks for nothing and leaves nothing out. */
    together_page(TOGETHER_FIVE,4);
    check(frames_js("window.told='';for(let i=0;i<4;i++){var l=document.getElementById('l'+i);"
                    "l.onload=()=>{told+=i+'+'};l.onerror=()=>{told+=i+'-'}}"),"together: the page listens before the pool breaks");
    (void)together_passes(20);
    together_from();
    int32_t sheets=g.page.nsheets;
    unsigned submits=sheet_submits;
    check(together_land(0) && together_cancelled("/1.css"),"together: one sheet comes and one is cancelled");
    together_pool_breaks();
    check(g.pool==NULL && g.sheets_owed && together_layouts()==0,"together: the pool breaks with two out and one to lay in");
    (void)together_passes(20);
    check(together_layouts()==1 && together_applied(0,1) && rules_w("c2")==10 && g.page.nsheets==sheets && g.page.sheets_ready==2,
          "together: one layout takes the one that came, without waiting for the two that never will");
    check(frames_js("document.getElementById('c4').style.width='77px'") && together_passes(20)>0 && rules_w("c4")==77 &&
          together_applied(0,1) && g.page.nsheets==sheets && g.page.sheets_ready==2 && sheet_submits==submits,
          "together: a rebuild keeps the sheet it has, once, and asks for none");
    for (int32_t i=0;i<g.page.nsheets;i++)
        check(!g.page.sheets[i]->waiting,"together: and no sheet is left on its way");
    check(g.page.sheets_waiting==0 && together_said("told","0+1-2-3-"),
          "together: each is told once, the two that were out that they failed");
    together_drop();

    /* On a page whose sheets hold its first paint: it is shown with what
     * came when its time is up. */
    loop_page("<style>div{width:10px}</style><div id=a>a</div><div id=b>b</div>"
              "<link rel=stylesheet href=a.css><link rel=stylesheet href=b.css><link rel=stylesheet href=c.css>");
    check(loop_settle() && g.coming.active && g.coming.page.sheets_waiting==3 && sheet_land("/a.css","#a{width:20px}") &&
          together_cancelled("/c.css") && g.coming.active && g.coming.page.sheets_waiting==1,
          "together: a page waits for the last of its sheets");
    together_from();
    together_pool_breaks();
    check(loop_settle() && g.pool==NULL && g.coming.active && g.page.tree==NULL && together_layouts()==0,
          "together: the pool breaks, and the page is not shown early");
    now_ms=g.coming.due-1;
    together_bell(BELL_TICK);
    check(g.coming.active,"together: nor a millisecond before its time is up");
    now_ms++;
    together_bell(BELL_TICK);
    check(!g.coming.active && g.page.tree!=NULL && together_layouts()==1 && rules_w("a")==20 && rules_w("b")==10 &&
          g.page.nsheets==4 && g.page.sheets_ready==2,"together: its time up, it is shown once with what came, each sheet in its table once");
    check(loop_settle() && together_layouts()==1,"together: and is not laid out again for the one that never will");
    loop_drop();
}

/* A page not yet shown whose scripts change it while its sheets hold the
 * first paint: the table is made again as it is shown. */
static void together_coming(void) {
    static const char kPage[]="<style>div{width:10px}</style><div id=a>a</div><div id=b>b</div><p id=out></p>"
        "<script>function told(e){if(e.target.localName=='link')document.getElementById('out').textContent+=e.type+' '+e.target.id+'|'}"
        "document.addEventListener('load',told,true);document.addEventListener('error',told,true);"
        "setTimeout(()=>{window.w=document.getElementById('a').offsetWidth;var s=document.createElement('style');"
        "s.textContent='#a{height:30px}';document.head.append(s)},10)</script>"
        "<link id=la rel=stylesheet href=a.css><link id=lb rel=stylesheet href=b.css>";
    /* `late`: the second sheet comes after the page has had its time. */
    for (int late=0;late<2;late++) {
        loop_page(kPage);
        check(loop_settle() && g.coming.active && g.coming.page.sheets_waiting==2 && nsheet_jobs==2,
              "together: a page waits for two sheets");
        unsigned submits=sheet_submits;
        check(sheet_land("/a.css","#a{width:20px}") && g.coming.active && g.coming.page.sheets_waiting==1,
              "together: the first comes and the page waits on");
        now_ms+=50;
        check(loop_settle() && g.coming.active && g.page.tree==NULL && g.coming.page.sheets_waiting==1 &&
              os64_html_version(page_doc(&g.coming.page))!=g.coming.page.model_version,
              "together: its timer reads it and changes it, and it is not shown early");
        check(sheet_submits==submits && nsheet_jobs==1,"together: and no sheet is asked for again");
        if (late) {
            now_ms=g.coming.due;
            together_bell(BELL_TICK);
            check(!g.coming.active && g.page.tree!=NULL && rules_w("a")==20 && rules_w("b")==10 && g.page.nsheets==4,
                  "together: its time up, it is shown with the change and the sheet it has");
            check(sheet_submits==submits && nsheet_jobs==1,"together: the table made again keeps the request still out");
            together_from();
        }
        check(sheet_land("/b.css","#b{width:30px}") && loop_settle() && !g.coming.active && g.page.tree!=NULL &&
              rules_w("a")==20 && rules_w("b")==30 && g.page.nsheets==4 && g.page.sheets_ready==4 && g.page.sheets_waiting==0,
              "together: the last sheet is in the page, each in its table once");
        if (late) check(together_layouts()==1,"together: and one layout laid it in");
        check(load_settle() && sheet_submits==submits && nsheet_jobs==0 && probe_text_is("out","load la|load lb|"),
              "together: each sheet was asked for once and told once");
        loop_drop();
    }
}

static void sheets_together_cases(void) {
    together_batches();
    together_paid_before();
    together_events();
    together_record();
    together_no_pool();
    together_coming();
}
