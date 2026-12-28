/* A FILE NOBODY PRESSED FOR (IFRAME.md, the section of that name; yonder's
 * frame_line.inc and offer.c): come to a frame still showing the document
 * it was born with, it raises no question. The frame's box says what came
 * and offers it, and a press there asks as the page's own door does. Every
 * way a first document can be a file is here, since the window coming up by
 * itself by any one of them is the fault this is against. */

#define FL_PDF "Content-Type: application/pdf\r\nContent-Length: 1258300\r\n"

/* The loop's steps after the scripts: what the frames name gathered, their
 * layouts, the lines' turn and the widgets' place, until all is still. A
 * record line that changed the badge laid the window out: the fixture's
 * view is put back, and the widgets with it. */
static void fl_settle(void) {
    for (int i=0;i<3;i++) { frames_scripts_settle(); frames_resources(); (void)frames_lay_all(); }
    badge_follow();
    if (g.view.bounds.x!=0 || g.view.bounds.y!=0) { fi_view(); forms_place(); }
}
static void fl_view(void) { g.running=true; g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; }
/* `c`'s line is on the glass, over its frame's view and cut to it, saying
 * `name`, `about` and `host`; and no question is up. */
static bool fl_is(const Page *c, const char *name, const char *about, const char *host) {
    FrameClimb k;
    const FormWidget *fw=c!=NULL ? frame_line_widget(c) : NULL;
    if (s_ask.url!=NULL || fw==NULL || c->line==NULL || c->line->state!=LINE_SHOWN || fw->w->hidden) return false;
    if (frame_climb_take((Page *)c,&k)!=CLIMB_TAKEN) return false;
    os64_gui_rect_t in=frame_line_rect(c,&k);
    const yonder_offer_says_t *s=&fw->u.offer.says;
    return os64_streq(s->name,name) && os64_streq(s->about,about) && os64_streq(s->host,host) &&
           fw->w->bounds.x==g.view.bounds.x+in.x-g.sx && fw->w->bounds.y==g.view.bounds.y+in.y-g.sy &&
           fw->w->bounds.w==in.w && fw->w->bounds.h==in.h && fw->w->clipped;
}
/* What `c` has instead, for a case that failed. */
static void fl_say(const Page *c) {
    const FormWidget *fw=c!=NULL ? frame_line_widget(c) : NULL;
    if (fw==NULL || c->line==NULL) { fprintf(stderr,"  no line, or no widget for it\n"); return; }
    fprintf(stderr,"  line [%s] [%s] [%s], state %d, widget %s at %d,%d %dx%d\n",c->line->says.name,c->line->says.about,
            c->line->says.host,(int)c->line->state,fw->w->hidden ? "hidden" : "shown",fw->w->bounds.x,fw->w->bounds.y,
            fw->w->bounds.w,fw->w->bounds.h);
}
static bool fl_shown(const Page *c, const char *name, const char *about, const char *host) {
    bool ok=fl_is(c,name,about,host);
    if (!ok) fl_say(c);
    return ok;
}
/* `c` has a line and shows none of it: nothing on the glass, no question. */
static bool fl_hidden(const Page *c) {
    const FormWidget *fw=c!=NULL ? frame_line_widget(c) : NULL;
    return s_ask.url==NULL && c!=NULL && c->line!=NULL && c->line->state==LINE_HIDDEN && (fw==NULL || fw->w->hidden);
}
static bool fl_none(const Page *c) {
    return s_ask.url==NULL && c!=NULL && c->line==NULL && frame_line_widget(c)==NULL;
}
static os64_gui_rect_t fl_save(const Page *c) {
    const FormWidget *fw=frame_line_widget(c);
    yonder_offer_parts_t parts={0};
    if (fw!=NULL) yonder_offer_fit((yonder_offer_t *)&fw->u.offer,&parts);
    return parts.save;
}
/* A button down or up at a window point, through the window's own door,
 * with what it queued run. */
static void fl_button_of(int which, bool down, int32_t x, int32_t y) {
    fl_view();
    os64_gui_event_t ev={.type=down ? OS64_GUI_EVENT_MOUSE_BUTTON_DOWN : OS64_GUI_EVENT_MOUSE_BUTTON_UP};
    ev.mouse.x=x; ev.mouse.y=y; ev.mouse.button=which;
    ev.mouse.buttons=!down ? 0 : which==OS64_GUI_MOUSE_LEFT ? 1 : which==OS64_GUI_MOUSE_RIGHT ? 2 : 4;
    window_event(NULL,&ev);
    inputs_run();
}
static void fl_button(bool down, int32_t x, int32_t y) { fl_button_of(OS64_GUI_MOUSE_LEFT,down,x,y); }
static bool fl_press(const Page *c) {
    os64_gui_rect_t r=c!=NULL ? fl_save(c) : (os64_gui_rect_t){0};
    if (r.w<=0) return false;
    const char *up=s_ask.url;
    fl_button(true,r.x+r.w/2,r.y+r.h/2);
    bool early=s_ask.url!=up;
    fl_button(false,r.x+r.w/2,r.y+r.h/2);
    (void)frames_lay_all();
    return !early;
}

/* A page at https://fixture.test/page whose frame `a` is `attrs`, its own
 * script and every document's listeners in the log. */
#define FL_HEAR "['pointerdown','mousedown','pointerup','mouseup','click','auxclick','contextmenu','keydown','keyup','focusin']" \
    ".forEach(function(t){document.addEventListener(t,function(){L(t)},true)});"
/* The same of frame `a`'s own document, and the page's own moves: for a
 * modern page, the classic one having no way to the first and hearing the
 * pointer move under any drag of the window's. */
#define FL_HEAR_IN "['pointerdown','mousedown','pointerup','mouseup','click','auxclick','contextmenu'].forEach(function(t){" \
    "document.getElementById('a').contentDocument.addEventListener(t,function(){L('in '+t)},true)});"
#define FL_HEAR_MOVES "['pointermove','mousemove'].forEach(function(t){document.addEventListener(t,function(){L(t)},true)});"
static Page *fl_page(const char *attrs, const char *rest, bool modern) {
    static char html[4096];
    snprintf(html,sizeof(html),FI_PARENT "<iframe id=a %s></iframe>%s",attrs,rest);
    probe_modern_off=!modern;
    frames_load_page(html,"https://fixture.test/page",true);
    probe_modern_off=false;
    fl_settle();
    return frames_of(&g.page,"a");
}

/* A press on Save, and only there, asks: as the person's own act, with the
 * frame's own request's referrer and origin; the page hears none of it and
 * is not touched by it; the line stays, and asks again. */
static void fl_pressing(void) {
    char what[240];
    for (int modern=1;modern>=0;modern--) {
        const char *m=modern ? "modern" : "classic";
        fake_answer(NULL,"https://fixture.test/report.pdf",200,FL_PDF,"%PDF");
        Page *a=fl_page("src=/report.pdf",modern ? "<script>" FL_HEAR FL_HEAR_IN FL_HEAR_MOVES "</script>"
                                                 : "<script>" FL_HEAR "</script>",modern);
        snprintf(what,sizeof(what),"frame line (%s): a PDF in a frame is a line saying its name, its kind and its size",m);
        ff_check(fl_shown(a,"report.pdf","PDF document, 1.2 MB","") && g.status_rest[0]!='O' &&
                 frames_record_has("frame file https://fixture.test/report.pdf: application/pdf, not a page: a line in the frame offers it") &&
                 !frames_record_has("FAILED"),what);
        const FormWidget *fw=a!=NULL ? frame_line_widget(a) : NULL;
        if (fw==NULL) { frames_load_drop(); continue; }
        os64_gui_rect_t box=fw->w->bounds, save=fl_save(a);
        bool was=g.page.touched;
        bool active=false;
        static const int buttons[]={OS64_GUI_MOUSE_LEFT,OS64_GUI_MOUSE_RIGHT,OS64_GUI_MOUSE_MIDDLE};
        for (size_t i=0;i<sizeof(buttons)/sizeof(*buttons);i++) {
            fl_button_of(buttons[i],true,box.x+3,box.y+3); active|=s_pressed;
            fl_button_of(buttons[i],false,box.x+3,box.y+3); (void)frames_lay_all();
        }
        snprintf(what,sizeof(what),"frame line (%s): a press of any button on the line beside Save does nothing, and makes nothing :active",m);
        ff_check(save.w>0 && !active && fl_shown(a,"report.pdf","PDF document, 1.2 MB",""),what);
        fl_button(true,save.x+2,save.y+2); fl_button(false,box.x+3,box.y+3); (void)frames_lay_all();
        snprintf(what,sizeof(what),"frame line (%s): a press on Save let go beside it does nothing",m);
        ff_check(fl_shown(a,"report.pdf","PDF document, 1.2 MB",""),what);
        fl_button_of(OS64_GUI_MOUSE_RIGHT,true,save.x+2,save.y+2); fl_button_of(OS64_GUI_MOUSE_RIGHT,false,save.x+2,save.y+2);
        fl_button(true,box.x+3,box.y+3); fl_button(false,save.x+2,save.y+2); (void)frames_lay_all();
        snprintf(what,sizeof(what),"frame line (%s): another button on Save presses nothing, for a later release to find",m);
        ff_check(fl_shown(a,"report.pdf","PDF document, 1.2 MB",""),what);
        fl_button(true,save.x+2,save.y+2);
        os64_gui_event_t off={.type=OS64_GUI_EVENT_MOUSE_MOVE};
        off.mouse.x=700; off.mouse.y=500; off.mouse.buttons=1;
        window_event(NULL,&off);
        inputs_run();
        fl_button(false,700,500); (void)frames_lay_all();
        snprintf(what,sizeof(what),"frame line (%s): a press on Save dragged off over the page and let go there is no document's",m);
        ff_check(fl_shown(a,"report.pdf","PDF document, 1.2 MB","") && fi_out_is(""),what);
        bool pressed=fl_press(a);
        yonder_host_rung=0;
        ff_forget();
        if (a->line!=NULL) a->line->pressed=s_frame_lines_owed=true;
        frame_lines_turn();
        snprintf(what,sizeof(what),"frame line (%s): the ask, made after the pass's downloads turn, rings for another pass to open the dialog",m);
        ff_check((yonder_host_rung&BELL_DOWNLOAD)!=0 && s_ask.url!=NULL,what);
        snprintf(what,sizeof(what),"frame line (%s): a press on Save asks, at its release, as a person's act and the frame's request",m);
        ff_check(pressed && ff_asks("https://fixture.test/report.pdf","report.pdf") && s_ask.asked.activation &&
                 s_ask.asked.dest==WAY_DEST_IFRAME && os64_streq(s_ask.referrer,"https://fixture.test/page") &&
                 os64_streq(s_ask.asked.origin.host,"fixture.test") &&
                 frames_record_has("application/pdf, not a page: offered to save, by the line in the frame"),what);
        frames_scripts_settle();
        snprintf(what,sizeof(what),"frame line (%s): no document hears a press on it, and the page is not touched or activated by it",m);
        ff_check(fi_out_is("") && g.page.touched==was && !yonder_scripts_activated(g.page.scripts),what);
        ff_forget();
        snprintf(what,sizeof(what),"frame line (%s): the line stays after the question, and asks again",m);
        ff_check(fl_shown(a,"report.pdf","PDF document, 1.2 MB","") && fl_press(a) &&
                 ff_asks("https://fixture.test/report.pdf","report.pdf"),what);
        os64_work_id_t (*hook)(const os64_work_t *)=pool_submit_hook;
        int32_t row=s_ndownloads;
        const yonder_download_job_t *job=csp_download_yes();
        snprintf(what,sizeof(what),"frame line (%s): yes to it fetches the file as the frame's own request asked",m);
        ff_check(job!=NULL && os64_streq(job->hooks.referrer,"https://fixture.test/page") && job->hooks.metadata.activation &&
                 job->hooks.metadata.dest==WAY_DEST_IFRAME,what);
        if (door_download!=NULL) yonder_download_release(door_download,NULL);
        while (s_ndownloads>row) download_forget(s_ndownloads-1);
        pool_submit_hook=hook;
        frames_load_drop();
    }
}

/* Tab reaches it in the frame's place; Enter and the space bar are Save; a
 * line with nothing to save is passed over. */
static void fl_keys(void) {
    static const struct { char key; const char *name; } keys[]={{'\r',"Enter"},{' ',"the space bar"}};
    char what[200];
    for (size_t i=0;i<sizeof(keys)/sizeof(*keys);i++) {
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        Page *a=fl_page("src=/f.zip","<input id=after><script>" FL_HEAR "</script>",true);
        const FormWidget *fw=a!=NULL ? frame_line_widget(a) : NULL;
        os64_ui_set_focus(&g.ui,&g.view);
        fi_tab(false);
        bool there=fw!=NULL && g.ui.focus==fw->w;
        check(frames_js("document.getElementById('out').textContent=''"),"frame line: the log is emptied");
        fi_key(keys[i].key);
        (void)frames_lay_all();
        frames_scripts_settle();
        snprintf(what,sizeof(what),"frame line: Tab reaches the line, and %s on it asks, no document hearing the key",keys[i].name);
        ff_check(there && ff_asks("https://fixture.test/f.zip","f.zip") && s_ask.asked.activation && fi_out_is(""),what);
        ff_forget();
        fi_tab(false);
        check(probe_field("after")!=NULL && g.ui.focus==probe_field("after")->w,
              "frame line: Tab goes on to the page's control after the frame");
        frames_load_drop();
    }
    Page *a=fl_page("src='data:application/zip,abc'","<input id=after>",true);
    const FormWidget *fw=a!=NULL ? frame_line_widget(a) : NULL;
    os64_ui_set_focus(&g.ui,&g.view);
    fi_tab(false);
    ff_check(fw!=NULL && !fw->w->focusable && probe_field("after")!=NULL && g.ui.focus==probe_field("after")->w,
             "frame line: Tab passes over a line with nothing to save");
    frames_load_drop();
}

/* The other ways to a frame's first file, nobody pressing: each a line. */
static void fl_roads(void) {
    static const struct { const char *how, *attrs, *code, *name, *about; } rows[]={
        {"its src set later, on a frame that had none","","document.getElementById('a').src='/f.zip'","f.zip","ZIP archive"},
        {"its window's location, set by the page","","document.getElementById('a').contentWindow.location.href='/f.zip'",
         "f.zip","ZIP archive"},
        {"a link clicked by a script","name=a","var l=document.createElement('a');l.href='/f.zip';l.target='a';"
         "document.body.appendChild(l);l.click()","f.zip","ZIP archive"},
        {"a form sent by a script","name=a","var f=document.createElement('form');f.action='/f.zip';f.target='a';"
         "document.body.appendChild(f);f.submit()","f.zip","ZIP archive"},
        {"a blob: address, revoked since","","var u=URL.createObjectURL(new Blob(['abc'],{type:'application/pdf'}));"
         "document.getElementById('a').src=u;URL.revokeObjectURL(u)",NULL,"PDF document, 1 KB"},
        {"a timer, as a page whose download starts by itself does","",
         "setTimeout(function(){document.getElementById('a').src='/f.zip'},40)","f.zip","ZIP archive"},
    };
    char what[240];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        fake_answer(NULL,"https://fixture.test/f.zip?",200,FF_PLAIN_ZIP,"PK");
        Page *a=fl_page(rows[i].attrs,"",true);
        check(a!=NULL && a->line==NULL && frames_js(rows[i].code),"frame line: an empty frame is sent to a file");
        ff_settle();
        fl_settle();
        a=frames_of(&g.page,"a");
        const char *name=rows[i].name!=NULL ? rows[i].name : a!=NULL && a->line!=NULL ? a->line->says.name : "";
        snprintf(what,sizeof(what),"frame line: %s: the line, and no question",rows[i].how);
        ff_check(name[0]!='\0' && fl_shown(a,name,rows[i].about,""),what);
        snprintf(what,sizeof(what),"frame line: %s: Save asks for it",rows[i].how);
        ff_check(fl_press(a) && s_ask.url!=NULL && s_ask.asked.activation &&
                 (rows[i].name!=NULL ? s_ask.blob==NULL : s_ask.blob!=NULL && os64_dom_blob_length(s_ask.blob)==3),what);
        ff_forget();
        frames_load_drop();
    }
    /* A second file, nobody pressing, takes the first one's line. */
    fake_answer(NULL,"https://fixture.test/1.zip",200,FF_PLAIN_ZIP,"PK");
    fake_answer(NULL,"https://fixture.test/2.pdf",200,FL_PDF,"%PDF");
    Page *a=fl_page("src=/1.zip","",true);
    check(fl_shown(a,"1.zip","ZIP archive",""),"frame line: a first file's line");
    check(frames_js("document.getElementById('a').src='/2.pdf'"),"frame line: the frame is sent to a second");
    ff_settle();
    fl_settle();
    a=frames_of(&g.page,"a");
    ff_check(fl_shown(a,"2.pdf","PDF document, 1.2 MB","") && s_frame_lines==1 && g.nfw==1 &&
             frames_record_has("frame file https://fixture.test/1.zip: ") && frames_record_has("frame file https://fixture.test/2.pdf: "),
             "frame line: a second file nobody pressed for is said in the first one's place, both on the record");
    ff_check(fl_press(a) && ff_asks("https://fixture.test/2.pdf","2.pdf"),"frame line: and Save asks for the second");
    ff_forget();
    frames_load_drop();
}

/* A page whose scripts are off: the line is the window's own and needs
 * none. */
static void fl_no_scripts(void) {
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    frames_load_page(FI_PARENT "<iframe id=a src=/f.zip></iframe>","https://fixture.test/page",false);
    fl_settle();
    Page *a=frames_of(&g.page,"a");
    ff_check(fl_shown(a,"f.zip","ZIP archive","") && fl_press(a) && ff_asks("https://fixture.test/f.zip","f.zip"),
             "frame line: with scripts off a frame's file has its line, and Save asks");
    ff_forget();
    frames_load_drop();
}

/* The page reloaded, and come back to: its frame's file is no more pressed
 * for than it was. */
static void fl_again(void) {
    static const struct { NavKind kind; const char *name; } kinds[]={
        {NAV_RELOAD,"the page reloaded"},{NAV_BACK,"the page come back to"},{NAV_FORWARD,"the page gone forward to"}};
    static const char page[]=FLOAD_LOG "<iframe id=b src=http://fixture.test/f.zip onload=\"note('b')\"></iframe>";
    char what[200];
    for (size_t i=0;i<sizeof(kinds)/sizeof(*kinds);i++) {
        fake_answer(NULL,"http://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        load_open(page);
        fload_settle();
        fl_settle();
        check(fl_shown(frames_of(load_root(),"b"),"f.zip","ZIP archive",""),"frame line: a page's frame says its file");
        yonder_scripts_activate(g.page.scripts);        /* the person used the page that is left */
        storage_page_as("http://fixture.test/p",page,kinds[i].kind);
        fload_settle();
        fl_settle();
        snprintf(what,sizeof(what),"frame line: %s: the line again, and no question",kinds[i].name);
        ff_check(fl_shown(frames_of(load_root(),"b"),"f.zip","ZIP archive","") && s_frame_lines==1 &&
                 os64_streq(load_log(),"page"),what);
        ff_forget();
        load_drop();
        check(s_frame_lines==0,"frame line: the page's drop leaves none counted");
    }
}

/* PRESSED: the asking document's own live activation, and no other's. */
static void fl_activation(void) {
    static const char download[]="var f=document.createElement('iframe');f.id='n';f.style.display='none';f.src='/f.zip';"
                                 "document.body.appendChild(f)";
    static const struct { const char *name; bool spent, late, asks; } rows[]={
        {"live: a Download button's hidden frame asks, where a person can see it",false,false,true},
        {"spent already: nothing asks",true,false,false},
        {"run out: nothing asks",false,true,false},
    };
    char what[240];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        check(fl_page("","",true)!=NULL,"frame line: a page with a Download button");
        yonder_scripts_activate(g.page.scripts);
        if (rows[i].spent)
            check(yonder_scripts_activation_consume(g.page.scripts,yonder_now_us()),"frame line: the activation is spent");
        if (rows[i].late) now_ms+=YONDER_ACTIVATION_US/1000+1000;
        check(frames_js(download),"frame line: its listener makes the frame");
        ff_settle();
        fl_settle();
        Page *n=frames_of(&g.page,"n");
        snprintf(what,sizeof(what),"frame line: the page's activation %s",rows[i].name);
        ff_check(rows[i].asks ? ff_asks("https://fixture.test/f.zip","f.zip") && !s_ask.asked.activation && n!=NULL && n->line==NULL
                              : fl_hidden(n),what);
        ff_forget();
        frames_load_drop();
    }
    /* The page used while it arrives: an iframe its markup brings has
     * nobody's press behind it, by its own src; one a listener writes as
     * markup, or gives another src, has. */
    static const struct { const char *how, *attrs, *code; bool asks; } brought[]={
        {"an iframe the page's own markup brings has no press behind it","src=/f.zip",NULL,false},
        {"an iframe a listener writes with innerHTML has","","document.getElementById('out').innerHTML='<iframe id=n src=/f.zip></iframe>'",true},
        {"the page's iframe given a src by a listener has","","document.getElementById('a').src='/f.zip'",true},
        {"the page's iframe given a src before the window met it has","src=/other.zip","document.getElementById('a').src='/f.zip'",true},
    };
    for (size_t i=0;i<sizeof(brought)/sizeof(*brought);i++) {
        static char html[1024];
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        fake_answer(NULL,"https://fixture.test/other.zip",200,FF_PLAIN_ZIP,"PK");
        snprintf(html,sizeof(html),FI_PARENT "<iframe id=a %s></iframe>",brought[i].attrs);
        frames_load_page(html,"https://fixture.test/page",true);
        yonder_scripts_activate(g.page.scripts);
        if (brought[i].code!=NULL) check(frames_js(brought[i].code),"frame line: the listener runs");
        fl_settle(); ff_settle(); fl_settle();
        Page *a=frames_of(&g.page,"a");
        snprintf(what,sizeof(what),"frame line: the page just pressed: %s",brought[i].how);
        ff_check(brought[i].asks ? ff_asks("https://fixture.test/f.zip","f.zip") : fl_shown(a,"f.zip","ZIP archive",""),what);
        ff_forget();
        frames_load_drop();
    }
    /* The same as the page arrives, pressed while its parse waits: the
     * parser puts the iframe there, and an inline script after it gives it
     * another src before the window meets it. */
    fake_answer(NULL,"http://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    fake_answer(NULL,"http://fixture.test/other.zip",200,FF_PLAIN_ZIP,"PK");
    load_open(FLOAD_LOG "<script src=held.js></script><iframe id=b src=/other.zip></iframe>"
              "<script>document.getElementById('b').src='/f.zip'</script>");
    check(loop_settle() && g.stream.stopped && g.stream.scripts!=NULL,"frame line: the page's parse waits for a script");
    yonder_scripts_activate(g.stream.scripts);
    check(script_land("/held.js",""),"frame line: which comes");
    fload_settle();
    fl_settle();
    ff_check(ff_asks("http://fixture.test/f.zip","f.zip"),
             "frame line: the page just pressed: the parser's iframe given a src by a script after it has a press behind it");
    ff_forget();
    load_drop();
    /* A press in the page: another site's frame in it, whose own script
     * embeds a file, has no press behind it. The same frame, pressed in
     * itself, has. */
    for (int own=0;own<2;own++) {
        fake_answer(NULL,"https://other.test/k.html",200,FI_HTML_TYPE,
                    "<style>body{margin:0}</style><p id=x>k</p><script>setTimeout(function(){var f=document.createElement('iframe');"
                    "f.id='n';f.style.cssText='position:absolute;left:0;top:0;width:240px;height:150px;border:0';f.src='/f.zip';"
                    "document.body.appendChild(f)},400)</script>");
        fake_answer(NULL,"https://other.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        Page *a=fl_page("style='width:300px;height:200px' src=https://other.test/k.html","",true);
        fi_view();
        if (own) fi_click(150,80); else fi_click(700,500);
        check(a!=NULL && yonder_scripts_activation_transient(g.page.scripts) &&
              yonder_scripts_activation_transient(page_host(a))==(own!=0),"frame line: whose window the press activates");
        now_ms+=500;
        fl_settle();
        a=frames_of(&g.page,"a");
        Page *n=a!=NULL ? frames_of(a,"n") : NULL;
        ff_check(own ? ff_asks("https://other.test/f.zip","f.zip") : fl_shown(n,"f.zip","ZIP archive","other.test"),
                 own ? "frame line: a press in another site's frame is behind the file its script then embeds"
                     : "frame line: a press in the page is not behind a file another site's frame in it embeds");
        ff_forget();
        frames_load_drop();
    }
    /* The asker is who sends the frame, not whose frame it is: the page,
     * pressed, sends its frame's window by location. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    check(fl_page("name=a","",true)!=NULL,"frame line: an empty frame");
    static const char *const sent[]={
        "document.getElementById('a').contentWindow.location.href='/f.zip'",
        "document.getElementById('a').src='/f.zip'",
        "var l=document.createElement('a');l.href='/f.zip';l.target='a';document.body.appendChild(l);l.click()"};
    for (size_t i=0;i<sizeof(sent)/sizeof(*sent);i++) {
        yonder_scripts_activate(g.page.scripts);
        check(frames_js(sent[i]),"frame line: the pressed page sends the frame to a file");
        ff_settle();
        fl_settle();
        snprintf(what,sizeof(what),"frame line: a page just pressed sends its empty frame to a file (%zu): the question",i);
        ff_check(ff_asks("https://fixture.test/f.zip","f.zip"),what);
        ff_forget();
    }
    frames_load_drop();
}

/* A file refused by the sandbox is refused for good: allow-downloads given
 * later grows no line for it. And the door's refusals stand at Save. */
static void fl_refused(void) {
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    Page *a=fl_page("sandbox=allow-scripts src=/f.zip","",true);
    ff_check(fl_none(a) && frames_record_has("FAILED sandbox: a file (the sandbox has no allow-downloads)"),
             "frame line: a sandboxed frame without allow-downloads has no line");
    check(frames_js("document.getElementById('a').setAttribute('sandbox','allow-scripts allow-downloads')"),
          "frame line: the page gives it allow-downloads");
    ff_settle();
    fl_settle();
    ff_check(fl_none(frames_of(&g.page,"a")) && s_frame_lines==0,"frame line: and no line comes for the file already refused");
    frames_load_drop();
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    a=fl_page("src=/f.zip","",true);
    s_ask.url=text_copy("https://fixture.test/another");
    s_ask.referrer=text_copy("");
    bool pressed=fl_press(a);
    ff_check(pressed && os64_streq(s_ask.url,"https://fixture.test/another") &&
             frames_record_has("FAILED frame: a file, not saved (another file's question is up): https://fixture.test/f.zip"),
             "frame line: Save meets the page's door's refusals, on the record");
    ff_forget();
    ff_check(fl_press(a) && ff_asks("https://fixture.test/f.zip","f.zip"),"frame line: and asks once nothing refuses it");
    ff_forget();
    frames_load_drop();
}

/* Where it cannot be saved from here: said in the frame, with no button,
 * and FAILED on the record as a page's own is. */
static void fl_unsavable(void) {
    static const struct { const char *how, *attrs, *code, *record; } rows[]={
        {"a data: file","src='data:application/zip,abc'",NULL,
         "FAILED frame: a file, not saved (no address yonder saves from): data:application/zip,abc"},
        {"a POST's answer","name=a","var f=document.createElement('form');f.method='post';f.action='/make';f.target='a';"
         "document.body.appendChild(f);f.submit()","FAILED frame: a file, not saved (that is application/zip"},
    };
    char what[200];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer("POST","https://fixture.test/make",200,FF_PLAIN_ZIP,"PK");
        Page *a=fl_page(rows[i].attrs,"",true);
        if (rows[i].code!=NULL) { check(frames_js(rows[i].code),"frame line: the form is sent"); ff_settle(); fl_settle(); }
        a=frames_of(&g.page,"a");
        const char *name=a!=NULL && a->line!=NULL ? a->line->says.name : "";
        snprintf(what,sizeof(what),"frame line: %s: the line says it cannot be saved, with no Save, and the record why",rows[i].how);
        ff_check(fl_shown(a,name,"It cannot be saved from here.","") && fl_save(a).w==0 && frames_record_has(rows[i].record) &&
                 !frames_record_has("a line in the frame offers it") && g.status_rest[0]=='\0',what);
        frames_load_drop();
    }
}

/* Whose file it is, when it is not the page's. */
static void fl_hosts(void) {
    static const struct { const char *how, *kid, *host; } rows[]={
        {"another site's frame's own file","<iframe id=n src=/f.zip></iframe>","other.test"},
        {"another site's frame's data: file, which names no site","<iframe id=n src='data:application/zip,abc'></iframe>","other.test"},
        {"another site's frame's file from the page's own site","<iframe id=n src=https://fixture.test/f.zip></iframe>",""},
    };
    char what[220];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer(NULL,"https://other.test/k.html",200,FI_HTML_TYPE,rows[i].kid);
        fake_answer(NULL,"https://other.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        Page *a=fl_page("style='width:500px;height:400px' src=https://other.test/k.html","",true);
        Page *n=a!=NULL ? frames_of(a,"n") : NULL;
        snprintf(what,sizeof(what),"frame line: %s: the line says whose, [%s]",rows[i].how,rows[i].host);
        ff_check(n!=NULL && n->line!=NULL && fl_shown(n,n->line->says.name,n->line->says.about,rows[i].host),what);
        if (n!=NULL && fl_save(n).w>0) {
            snprintf(what,sizeof(what),"frame line: %s: Save asks as the document that embeds it, not as the page",rows[i].how);
            ff_check(fl_press(n) && s_ask.url!=NULL && os64_streq(s_ask.asked.origin.host,"other.test"),what);
            ff_forget();
        }
        frames_load_drop();
    }
    /* In every box the line shows in, the host drawn is the host, or enough
     * of its end to say whose it is; in a box too small for that, no line.
     * A long one whose start is another site's name shows its end. */
    static const char *const whose[]={"other.test","fixture.test.a-long-name-of-another.other.test"};
    for (size_t i=0;i<sizeof(whose)/sizeof(*whose);i++) {
        char at[160], page[200];
        snprintf(at,sizeof(at),"https://%s/f.zip",whose[i]);
        snprintf(page,sizeof(page),"src=%s",at);
        fake_answer(NULL,at,200,FF_PLAIN_ZIP,"PK");
        Page *f=fl_page(page,"",true);
        FormWidget *fw=f!=NULL ? frame_line_widget(f) : NULL;
        ff_check(fl_shown(f,"f.zip","ZIP archive",whose[i]),"frame line: another site's file in the page's own frame");
        bool legible=true, named=true;
        int shown=0, none=0;
        os64_gui_rect_t was=fw!=NULL ? fw->w->bounds : (os64_gui_rect_t){0};
        for (int32_t h=20;fw!=NULL && h<=140;h+=40)
            for (int32_t w=20;w<=500;w+=4) {
                yonder_offer_parts_t p;
                fw->w->bounds=(os64_gui_rect_t){0,0,w,h};
                yonder_offer_fit(&fw->u.offer,&p);
                if (p.form==YONDER_OFFER_NONE) { none++; continue; }
                shown++;
                const char *drawn=fw->u.offer.host_fit, *end=whose[i]+strlen(whose[i])-(i==0 ? 10 : 12);
                int32_t wide=0;
                legible&=p.form!=YONDER_OFFER_BUTTON && strncmp(drawn,"from ",5)==0 && strlen(drawn)>=strlen(end) &&
                         strcmp(drawn+strlen(drawn)-strlen(end),end)==0 && (strcmp(drawn+5,whose[i])==0 || strncmp(drawn+5,"...",3)==0) &&
                         os64_ui_text_measure(&g.ui,OS64_UI_FONT_APP,drawn,strlen(drawn),&wide)==OS64_FONT_OK && wide<=p.host.w+1;
                named&=fw->u.offer.name_fit[0]!='\0';
            }
        if (fw!=NULL) fw->w->bounds=was;
        snprintf(what,sizeof(what),"frame line: a file from %s: whose it is can be read in every box that shows it",whose[i]);
        ff_check(legible && shown>0 && none>0,what);
        ff_check(named,"frame line: and so can the start of its name");
        frames_load_drop();
    }
    /* A document its sandbox gives no origin embeds a data: file: there is
     * no host to name, and it is not the page's. */
    fake_answer(NULL,"https://fixture.test/k.html",200,FI_HTML_TYPE,"<iframe id=n src='data:application/zip,abc'></iframe>");
    Page *a=fl_page("sandbox='allow-scripts allow-downloads' style='width:500px;height:400px' src=/k.html","",true);
    Page *n=a!=NULL ? frames_of(a,"n") : NULL;
    ff_check(n!=NULL && n->line!=NULL && fl_shown(n,n->line->says.name,n->line->says.about,"another page"),
             "frame line: a file from a document with no origin is said to be another page's");
    frames_load_drop();
}

/* Not shown, by each road, and shown again: the glass, the record and, once
 * a file, the status line. */
static void fl_seen(void) {
    static const struct { const char *how, *hide, *show; } rows[]={
        {"not displayed","e.style.display='none'","e.style.display=''"},
        {"visibility: hidden","e.style.visibility='hidden'","e.style.visibility=''"},
        {"opacity: 0","e.style.opacity='0'","e.style.opacity=''"},
        {"too small to say it in","e.style.width='6px';e.style.height='6px'","e.style.width='';e.style.height=''"},
        {"something put in the empty document by a script","e.contentDocument.body.appendChild(e.contentDocument.createElement('p'))",
         "e.contentDocument.body.textContent=''"},
    };
    char what[240], code[300];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        Page *a=fl_page("src=/f.zip","",true);
        check(fl_shown(a,"f.zip","ZIP archive","") && g.status_rest[0]=='\0',"frame line: shown, and nothing on the status line");
        for (int round=0;round<2;round++) {
            snprintf(code,sizeof(code),"var e=document.getElementById('a');%s",rows[i].hide);
            check(frames_js(code),"frame line: the page hides it");
            fl_settle();
            a=frames_of(&g.page,"a");
            snprintf(what,sizeof(what),"frame line: %s: nothing on the glass, and the record says so",rows[i].how);
            ff_check(fl_hidden(a) && frames_record_has("application/zip, not a page: its frame is not shown, so nothing offers it"),what);
            snprintf(what,sizeof(what),"frame line: %s: the status line says it, and once",rows[i].how);
            ff_check(os64_streq(g.status_rest,round==0 ? "A file came for a part of this page that is not shown: f.zip." : ""),what);
            g.status_rest[0]='\0';
            snprintf(code,sizeof(code),"var e=document.getElementById('a');%s",rows[i].show);
            check(frames_js(code),"frame line: the page shows it");
            fl_settle();
            a=frames_of(&g.page,"a");
            snprintf(what,sizeof(what),"frame line: %s no more: the line is back",rows[i].how);
            ff_check(fl_shown(a,"f.zip","ZIP archive","") && frames_record_has("a line in the frame offers it"),what);
        }
        frames_load_drop();
    }
    /* A page drawing over the frame covers the line, as it does a control:
     * no press meant for what is drawn reaches Save. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    Page *a=fl_page("src=/f.zip","<div id=over style='position:absolute;left:0;top:0;width:700px;height:400px;background:#fff'></div>",true);
    ff_check(a!=NULL && a->line!=NULL && a->line->state==LINE_SHOWN && frame_line_widget(a)!=NULL && frame_line_widget(a)->w->hidden,
             "frame line: what the page draws over its frame covers the line");
    check(frames_js("document.getElementById('over').remove()"),"frame line: the page takes it away");
    fl_settle();
    ff_check(fl_shown(frames_of(&g.page,"a"),"f.zip","ZIP archive",""),"frame line: and the line shows");
    frames_load_drop();
    /* Drawn over in part, or cut by a box round it: the line is cut to what
     * is clear, by the side that loses less at a corner, and a press on what
     * covers it is the page's. The frame's view is 200 by 100 at 104,54. */
    static const struct { const char *how, *rest; int32_t x, y, w, h, px, py; } parts[]={
        {"a header fixed over its top","<div style='position:fixed;left:0;top:0;width:800px;height:80px;background:#fff'></div>",104,80,200,74,110,60},
        {"a box over its corner","<div style='position:absolute;left:250px;top:120px;width:100px;height:100px;background:#fff'></div>",104,54,146,100,280,140},
        {"a wide box over its corner","<div style='position:absolute;left:220px;top:140px;width:200px;height:100px;background:#fff'></div>",104,54,200,86,290,150},
        {"a bar down its left","<div style='position:absolute;left:0;top:0;width:150px;height:400px;background:#fff'></div>",150,54,154,100,120,90},
    };
    for (size_t i=0;i<sizeof(parts)/sizeof(*parts);i++) {
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        a=fl_page("src=/f.zip",parts[i].rest,true);
        const FormWidget *fw=a!=NULL ? frame_line_widget(a) : NULL;
        os64_gui_rect_t c=fw!=NULL ? fw->w->clip : (os64_gui_rect_t){0};
        snprintf(what,sizeof(what),"frame line: %s: cut to what is clear, and no more",parts[i].how);
        bool cut=c.x==parts[i].x && c.y==parts[i].y && c.w==parts[i].w && c.h==parts[i].h;
        if (!cut) fprintf(stderr,"  cut to %d,%d %dx%d\n",c.x,c.y,c.w,c.h);
        ff_check(fl_shown(a,"f.zip","ZIP archive","") && cut,what);
        fl_view();
        snprintf(what,sizeof(what),"frame line: %s: what covers it is not the line's",parts[i].how);
        ff_check(!frame_line_at(parts[i].px,parts[i].py) && frame_line_at(parts[i].x+parts[i].w/2,parts[i].y+2),what);
        frames_load_drop();
    }
    /* The header stays as the page scrolls under it, by the scroll's own
     * placing. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    a=fl_page("src=/f.zip",parts[0].rest,true);
    scroll_to(0,8);
    forms_place_scrolled();
    os64_gui_rect_t under=a!=NULL && frame_line_widget(a)!=NULL ? frame_line_widget(a)->w->clip : (os64_gui_rect_t){0};
    ff_check(under.y==80 && under.h==66,"frame line: the page scrolled under a fixed header: the line is cut at the header still");
    frames_load_drop();
    /* A frame half out of a box that scrolls. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    a=fl_page("srcdoc=x","<div style='position:absolute;left:400px;top:60px;width:300px;height:90px;overflow:hidden'>"
              "<iframe id=b src=/f.zip style='position:absolute;left:0;top:0;width:200px;height:140px;border:0'></iframe></div>",true);
    Page *half=frames_of(&g.page,"b");
    os64_gui_rect_t in=half!=NULL && frame_line_widget(half)!=NULL ? frame_line_widget(half)->w->clip : (os64_gui_rect_t){0};
    ff_check(fl_shown(half,"f.zip","ZIP archive","") && in.x==400 && in.y==60 && in.w==200 && in.h==90,
             "frame line: a box round the frame that cuts it cuts the line");
    frames_load_drop();
    /* The page scrolled: the line goes with its frame, cut to the view. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    a=fl_page("src=/f.zip","",true);
    int32_t y=a!=NULL && frame_line_widget(a)!=NULL ? frame_line_widget(a)->w->bounds.y : 0;
    scroll_to(0,60);
    forms_place();
    ff_check(fl_shown(a,"f.zip","ZIP archive","") && frame_line_widget(a)->w->bounds.y==y-60 &&
             frame_line_widget(a)->w->clip.y>=g.view.bounds.y,"frame line: the page scrolled takes the line with it, cut to the view");
    frames_load_drop();
}

/* What ends it: the frame's document replaced, written over or gone. */
static void fl_ends(void) {
    static const struct { const char *how, *code; } rows[]={
        {"the frame sent to a page","document.getElementById('a').src='/d.html'"},
        {"the frame written into","var d=document.getElementById('a').contentDocument;d.open();d.write('<p id=x>w</p>');d.close()"},
        {"the frame given a srcdoc","document.getElementById('a').srcdoc='<p id=x>s</p>'"},
        {"the frame removed","document.getElementById('a').remove()"},
    };
    char what[200];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
        fake_answer(NULL,"https://fixture.test/d.html",200,FI_HTML_TYPE,"<p id=x>d</p>");
        Page *a=fl_page("src=/f.zip","",true);
        const FormWidget *fw=a!=NULL ? frame_line_widget(a) : NULL;
        if (fw!=NULL) os64_ui_set_focus(&g.ui,fw->w);
        check(s_frame_lines==1 && frames_js(rows[i].code),"frame line: its document ends");
        ff_settle();
        fl_settle();
        snprintf(what,sizeof(what),"frame line: %s: the line and its widget are gone, the focus not left on them",rows[i].how);
        ff_check(s_frame_lines==0 && g.nfw==0 && s_ask.url==NULL && (g.ui.focus==NULL || g.ui.focus==&g.view),what);
        frames_load_drop();
    }
    /* A question the line put up outlives the frame, as the page's does. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    Page *a=fl_page("src=/f.zip","",true);
    bool asked=fl_press(a);
    check(frames_js("document.getElementById('a').remove()"),"frame line: the frame goes with its question up");
    fl_settle();
    ff_check(asked && ff_asks("https://fixture.test/f.zip","f.zip") && s_frame_lines==0,
             "frame line: a question the line put up outlives its frame");
    ff_forget();
    frames_load_drop();
    /* Pressed, and its frame gone before the lines' turn: nothing asks. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    a=fl_page("src=/f.zip","",true);
    if (a!=NULL && a->line!=NULL) a->line->pressed=s_frame_lines_owed=true;
    check(frames_js("document.getElementById('a').remove()"),"frame line: the frame goes with Save just pressed");
    fl_settle();
    ff_check(s_ask.url==NULL && s_frame_lines==0,"frame line: a frame gone before its Save was taken asks nothing");
    frames_load_drop();
}

/* Two frames, two lines, each its own; one question at a time. */
static void fl_two(void) {
    fake_answer(NULL,"https://fixture.test/1.zip",200,FF_PLAIN_ZIP,"PK");
    fake_answer(NULL,"https://fixture.test/2.pdf",200,FL_PDF,"%PDF");
    Page *a=fl_page("src=/1.zip","<iframe id=b src=/2.pdf style='position:absolute;left:100px;top:300px;width:300px;height:150px'></iframe>",true);
    Page *b=frames_of(&g.page,"b");
    ff_check(fl_shown(a,"1.zip","ZIP archive","") && fl_shown(b,"2.pdf","PDF document, 1.2 MB","") && s_frame_lines==2,
             "frame line: two frames' files have a line each, and nothing is lost to the other");
    ff_check(fl_press(b) && ff_asks("https://fixture.test/2.pdf","2.pdf"),"frame line: the second's Save asks for the second");
    ff_forget();
    ff_check(fl_press(a) && ff_asks("https://fixture.test/1.zip","1.zip"),"frame line: and the first's for the first");
    ff_forget();
    /* Both marked before a turn: one asks, and the other waits for its own. */
    if (a!=NULL && b!=NULL && a->line!=NULL && b->line!=NULL) a->line->pressed=b->line->pressed=s_frame_lines_owed=true;
    frame_lines_turn();
    bool first=ff_asks("https://fixture.test/1.zip","1.zip");
    ff_forget();
    frame_lines_turn();
    ff_check(first && ff_asks("https://fixture.test/2.pdf","2.pdf") && !frames_record_has("FAILED"),
             "frame line: two pressed before a turn ask one after the other");
    if (a!=NULL && b!=NULL && a->line!=NULL && b->line!=NULL) a->line->pressed=b->line->pressed=s_frame_lines_owed=true;
    ff_forget();
    frame_lines_turn();
    frame_lines_turn();
    ff_check(ff_asks("https://fixture.test/1.zip","1.zip") &&
             frames_record_has("FAILED frame: a file, not saved (another file's question is up): https://fixture.test/2.pdf"),
             "frame line: and with the first's question still up, the second's is refused as any other is");
    ff_forget();
    frames_load_drop();
    /* It takes the window out of nothing: full screen stays until Save. */
    fake_answer(NULL,"https://fixture.test/f.zip",200,FF_PLAIN_ZIP,"PK");
    a=fl_page("","",true);
    s_fs.active=true;
    check(frames_js("document.getElementById('a').src='/f.zip'"),"frame line: a frame in a page shown full screen");
    ff_settle();
    fl_settle();
    ff_check(s_fs.active && s_ask.url==NULL && a!=NULL && a->line!=NULL,"frame line: a file nobody pressed for leaves full screen as it is");
    s_fs.active=false;
    frames_load_drop();
}

/* The drawing's arithmetic: every part inside its box and off the others,
 * whatever the box; another site's file never a bare button. */
static bool fl_inside(os64_gui_rect_t in, os64_gui_rect_t r) {
    return r.w==0 || (r.w>0 && r.h>0 && r.x>=in.x && r.y>=in.y && r.x+r.w<=in.x+in.w && r.y+r.h<=in.y+in.h);
}
static bool fl_apart(os64_gui_rect_t a, os64_gui_rect_t b) {
    return a.w==0 || b.w==0 || a.x+a.w<=b.x || b.x+b.w<=a.x || a.y+a.h<=b.y || b.y+b.h<=a.y;
}
static void fl_parts(void) {
    bool inside=true, apart=true, whose=true, whole=true, button=true;
    int seen[4]={0};
    static const int32_t hosts[]={0,30,90,200};
    for (size_t k=0;k<sizeof(hosts)/sizeof(*hosts);k++)
        for (int32_t save=0;save<=50;save+=50)
            for (int32_t w=0;w<=320;w+=3)
                for (int32_t h=0;h<=160;h++) {
                    os64_gui_rect_t box={-7,11,w,h};
                    yonder_offer_parts_t p;
                    const int32_t host=hosts[k];
                    yonder_offer_parts(box,16,save,host,&p);
                    seen[p.form]++;
                    const os64_gui_rect_t r[]={p.name,p.about,p.host,p.save};
                    for (int i=0;i<4;i++) {
                        inside&=fl_inside(box,r[i]);
                        for (int j=0;j<i;j++) apart&=fl_apart(r[i],r[j]);
                    }
                    whose&=p.form==YONDER_OFFER_NONE || (host!=0 ? p.host.w>=host : p.host.w==0);
                    whole&=p.form==YONDER_OFFER_NONE || p.form==YONDER_OFFER_BUTTON || p.name.w>=64;
                    button&=(p.save.w>0)==(save>0 && p.form!=YONDER_OFFER_NONE);
                }
    check(inside,"file offer: no part leaves its box, whatever the box");
    check(apart,"file offer: no part lies on another");
    check(whose,"file offer: a file of another site has room to read its host in every form it has");
    check(whole,"file offer: every form but Save alone has room to name the file");
    check(button,"file offer: Save is there when there is something to save, and only then");
    check(seen[0]>0 && seen[1]>0 && seen[2]>0 && seen[3]>0,"file offer: a small box gives each smaller form in turn");
    static const struct { const char *type, *kind; } kinds[]={
        {"application/pdf","PDF document"},{"application/zip","ZIP archive"},{"application/octet-stream","File"},
        {"text/html","Web page"},{"application/xhtml+xml","Web page"},{"text/plain","Text file"},{"text/csv","CSV file"},
        {"audio/flac","Sound"},{"video/x","Video"},{"image/x-raw","Picture"},{"","File"},{"audio/","File (audio/)"},
        {"application/x-thing","File (application/x-thing)"},{"a/b\x01\xffz","File (a/b__z)"}};
    for (size_t i=0;i<sizeof(kinds)/sizeof(*kinds);i++) {
        char out[96];
        yonder_offer_kind(kinds[i].type,out,sizeof(out));
        check(os64_streq(out,kinds[i].kind),"file offer: a type's kind in a person's words");
        if (!os64_streq(out,kinds[i].kind)) fprintf(stderr,"kind of [%s]: [%s]\n",kinds[i].type,out);
    }
}
static int32_t fl_wide(void *ctx, const char *s, size_t len) {
    (void)s;
    return ctx!=NULL ? -1 : (int32_t)len*10;
}
static void fl_cut(void) {
    static const struct { const char *text; size_t keep; int32_t room; const char *out; } rows[]={
        {"report.pdf",4,100,"report.pdf"},{"report.pdf",4,99,"re....pdf"},{"report.pdf",4,70,"....pdf"},
        {"report.pdf",4,69,"rep..."},{"report.pdf",4,29,""},{"report.pdf",0,60,"rep..."},{"report.pdf",0,30,"..."},{"report.pdf",0,29,""},
        {"files.other.test",YONDER_OFFER_CUT_START,130,"...other.test"},{"files.other.test",YONDER_OFFER_CUT_START,160,"files.other.test"},
        {"abc\xc3\xa9z",YONDER_OFFER_CUT_START,50,"...z"},{"r\xc3\xa9sum\xc3\xa9.pdf",4,90,"r....pdf"},
        {"r\xc3\xa9sum\xc3\xa9.pdf",4,80,"r....pdf"},{"r\xc3\xa9sum\xc3\xa9.pdf",4,100,"r\xc3\xa9....pdf"},{"",0,0,""}};
    char out[64];
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        yonder_offer_cut(rows[i].text,rows[i].keep,rows[i].room,fl_wide,NULL,out,sizeof(out));
        check(os64_streq(out,rows[i].out),"file offer: a text cut to its room, its end kept, never through a character");
        if (!os64_streq(out,rows[i].out)) fprintf(stderr,"cut [%s] to %d: [%s], want [%s]\n",rows[i].text,rows[i].room,out,rows[i].out);
    }
    int32_t mute=0;
    yonder_offer_cut("report.pdf",4,1000,fl_wide,&mute,out,sizeof(out));
    check(out[0]=='\0',"file offer: a face that cannot measure draws nothing");
    char longest[400], small[24];
    memset(longest,'x',sizeof(longest)-1); longest[sizeof(longest)-1]='\0';
    yonder_offer_cut(longest,4,100000,fl_wide,NULL,small,sizeof(small));
    check(strlen(small)==sizeof(small)-1 && strstr(small,"...")!=NULL,"file offer: a text longer than its buffer is cut to it");
}
/* A name its server made to be read as something else, or too long: cleaned
 * as the question's is, and what is drawn fits its part. */
static void fl_names(void) {
    static const struct { const char *how, *sent; } rows[]={
        {"a path","../../etc/passwd"},{"control bytes and quotes","a\\\"\x01 b.pdf"},
        {"longer than any box","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.pdf"}};
    char what[200], headers[400], want[YONDER_DOWNLOAD_NAME_MAX];
    int cut=0;
    for (size_t i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        snprintf(headers,sizeof(headers),"Content-Type: application/pdf\r\nContent-Disposition: attachment; filename=\"%s\"\r\n",rows[i].sent);
        fake_answer(NULL,"https://fixture.test/f",200,headers,"%PDF");
        Page *a=fl_page("src=/f","",true);
        snprintf(headers,sizeof(headers),"attachment; filename=\"%s\"",rows[i].sent);
        yonder_download_name(headers,"https://fixture.test/f",want,sizeof(want));
        const FormWidget *fw=a!=NULL ? frame_line_widget(a) : NULL;
        bool fits=false;
        if (fw!=NULL) {
            yonder_offer_parts_t parts;
            yonder_offer_fit((yonder_offer_t *)&fw->u.offer,&parts);
            int32_t w=0;
            const char *drawn=fw->u.offer.name_fit;
            fits=drawn[0]!='\0' && os64_ui_text_measure(&g.ui,OS64_UI_FONT_APP,drawn,os64_strlen(drawn),&w)==OS64_FONT_OK &&
                 w<=parts.name.w;
            /* One that was cut still says what the file is. */
            if (strstr(drawn,"...")!=NULL) {
                const size_t len=strlen(drawn), end=sizeof("....pdf")-1;
                fits&=len>=end && os64_streq(drawn+len-end,"....pdf");
                cut++;
            }
        }
        snprintf(what,sizeof(what),"frame line: a server's name that is %s: cleaned as the question's is, and cut to its room",rows[i].how);
        ff_check(fl_shown(a,want,"PDF document","") && fits,what);
        ff_check(fl_press(a) && os64_streq(s_ask.name,want),"frame line: and the question offers the name the line said");
        ff_forget();
        frames_load_drop();
    }
    check(cut>0,"frame line: a name too long for its frame was cut");
}

static void frame_line_cases(void) {
    fl_parts();
    fl_cut();
    fl_pressing();
    fl_keys();
    fl_roads();
    fl_no_scripts();
    fl_again();
    fl_activation();
    fl_refused();
    fl_unsavable();
    fl_hosts();
    fl_seen();
    fl_ends();
    fl_two();
    fl_names();
    check(s_frame_lines==0,"frame line: every frame gone, none is counted");
}
