/* INPUT REACHES A FRAME (IFRAME.md § Input, F.10; yonder's
 * frames_input.inc): the deep hit, at depth one and two and through a
 * transform; a frame's coordinates; a press, a release and a click heard in
 * the frame's document alone, same-origin and cross-origin; the hover chain
 * and the gesture; the focused document, its window events, activeElement
 * and hasFocus(); keys, and the scroll keys the root does not take; an
 * untouched frame admitted by a press its handler attributes name and never
 * by a move; a link or a form in a frame doing nothing but say so; the
 * frame element's border opening nothing; the states let go when a frame
 * goes (ASan reads freed memory as a failure); and a move's cost. Each case
 * runs with the Modern Web's input and the classic input. The parent is the
 * paint cases' (FRAMES_PAINT_PARENT's frame): its frame's content box is
 * 200 by 100 at 104,54 of an 800 by 600 view at zoom 1000. */

/* A parent log `out`, the frame `a` at 100,50, a background element `bg`
 * under it, and room to scroll. */
#define FI_PARENT FRAMES_PAINT_PARENT "<style>#bg{position:absolute;left:0;top:0;width:800px;height:2000px}</style>" \
    "<div id=bg></div><p id=out></p>" \
    "<script>function L(s){var o=document.getElementById('out');o.textContent+=(o.textContent?'|':'')+s}</script>"
/* A child with its log `log` and a block `t` filling its viewport's top. */
#define FI_CHILD_HEAD "<style>html,body{margin:0}#t{height:100px}</style><div id=t>t</div><p id=log></p>" \
    "<script>function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}</script>"
#define FI_HTML_TYPE "Content-Type: text/html\r\n"

static void fi_settle(void) {
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    script_turn();
}
/* The parent: FI_PARENT, its frame `a` at `child_url` answered `child`,
 * then `body`, for the input `modern` names. */
static Page *fi_page(const char *body, const char *child_url, const char *child, bool modern) {
    static char html[4096];
    fake_answer(NULL,child_url,200,FI_HTML_TYPE,child);
    snprintf(html,sizeof(html),FI_PARENT "<iframe id=a src=%s></iframe>%s",child_url,body);
    probe_modern_off=!modern;
    frames_load_page(html,"https://fixture.test/page",true);
    probe_modern_off=false;
    fi_settle();
    return frames_of(&g.page,"a");
}
/* A button pressed or released at window point (x, y), as the window
 * hands it: the Modern Web's through its pointer, the classic through the
 * view; then the inputs it queued. */
static void fi_button(bool down, int32_t x, int32_t y) {
    if (g.modern && scripts_live()) {
        pointer_window(down ? OS64_GUI_EVENT_MOUSE_BUTTON_DOWN : OS64_GUI_EVENT_MOUSE_BUTTON_UP,x,y,0,down ? 1 : 0);
    } else {
        os64_gui_event_t ev={.type=down ? OS64_GUI_EVENT_MOUSE_BUTTON_DOWN : OS64_GUI_EVENT_MOUSE_BUTTON_UP};
        ev.mouse.x=x; ev.mouse.y=y; ev.mouse.button=OS64_GUI_MOUSE_LEFT; ev.mouse.buttons=down ? 1 : 0;
        if (down) g.pressed_link=-1;
        view_event(&g.view,&g.ui,&ev);
    }
    inputs_run();
}
static void fi_click(int32_t x, int32_t y) { fi_button(true,x,y); fi_button(false,x,y); }
static void fi_move(int32_t x, int32_t y, unsigned buttons) { pointer_move(x,y,buttons); inputs_run(); }
static void fi_key(char ascii) {
    g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; g.running=true;
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii=ascii}};
    window_event(NULL,&ev);
    inputs_run();
    ev.type=OS64_GUI_EVENT_KEY_UP;
    window_event(NULL,&ev);
    inputs_run();
}
/* The case's name, with its input's. */
static const char *fi_name(char *out, size_t cap, const char *what) {
    snprintf(out,cap,"frames input (%s): %s",g.modern ? "modern" : "classic",what);
    return out;
}
static bool fi_out_is(const char *want) { return os64_streq(probe_text_of("out"),want); }
static bool fi_log_is(const Page *a, const char *want) { return os64_streq(frames_text_in(a,"log"),want); }
static void fi_report(const char *what, const Page *a) {
    fprintf(stderr,"%s: out=[%s] log=[%s]\n",what,probe_text_of("out"),frames_text_in(a,"log"));
    static char record[16384];
    yonder_diag_render(g.page.diag,record,sizeof(record));
    fprintf(stderr,"record:\n%s\n",record);
}

static void fi_round(bool modern);
static void fi_frames_off(void);
static void frames_input_cases(void) {
    uint64_t started_cycles=s_started_cycles;
    int64_t started_us=s_started_us, step_was=clock_step;
    if (!s_frames_switch) {
        fi_frames_off();
        return;
    }
    frames_budget(false);
    fi_round(true);
    fi_round(false);
    s_started_cycles=started_cycles; s_started_us=started_us; clock_step=step_was;
}

/* Frames off: no Page, and the click at the frame is the stand-in's, its
 * element's click heard by the parent as it always was. */
static void fi_frames_off(void) {
    for (int modern=0;modern<2;modern++) {
        char name[200];
        Page *a=fi_page("<script>document.getElementById('a').onclick=e=>{L('E');e.preventDefault()}</script>",
                        "https://fixture.test/f.html",FI_CHILD_HEAD,modern);
        fi_click(150,80);
        check(a==NULL && g.page.first_child==NULL && fi_out_is("E") && !g.stream.active,
              fi_name(name,sizeof(name),"frames off: the click at a frame is its stand-in's, as it was"));
        frames_load_drop();
    }
}

static void fi_clicks(bool modern);
static void fi_hover(bool modern);
static void fi_focus(bool modern);
static void fi_admit(bool modern);
static void fi_doors(bool modern);
static void fi_scrub(bool modern);
static void fi_treeless(bool modern);
static void fi_out_place(bool modern);
static void fi_lost(bool modern);
static void fi_activation(bool modern);
static void fi_cost(bool modern);
static void fi_round(bool modern) {
    fi_clicks(modern);
    fi_hover(modern);
    fi_focus(modern);
    fi_admit(modern);
    fi_doors(modern);
    fi_scrub(modern);
    fi_treeless(modern);
    fi_out_place(modern);
    fi_lost(modern);
    fi_activation(modern);
    fi_cost(modern);
}

/* A press, a release and a click in the frame are its document's, at its
 * own coordinates; the parent hears none of them, whatever the frame's
 * origin; deeper and through a transform the same. */
static void fi_clicks(bool modern) {
    char name[240];
    const char *child=FI_CHILD_HEAD "<script>for(const t of ['mousedown','mouseup','click'])"
        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')+':'+e.clientX+','+e.clientY+':'+e.pageY))</script>";
    const char *parent="<script>for(const t of ['mousedown','mouseup','click'])"
        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')));"
        "document.getElementById('a').onclick=()=>L('E')</script>";
    const char *origins[]={"https://fixture.test/f.html","https://a.test/f.html"};
    for (int o=0;o<2;o++) {
        Page *a=fi_page(parent,origins[o],child,modern);
        check(a!=NULL && a->tree!=NULL && a->frame_host!=NULL,fi_name(name,sizeof(name),"the clicks' fixture lays out"));
        fi_click(150,80);
        if (!fi_log_is(a,"mousedown:t:46,26:26|mouseup:t:46,26:26|click:t:46,26:26") || !fi_out_is(""))
            fi_report("clicks",a);
        check(fi_log_is(a,"mousedown:t:46,26:26|mouseup:t:46,26:26|click:t:46,26:26"),
              fi_name(name,sizeof(name),o ? "a cross-origin frame hears its press, release and click at its own point"
                                          : "a same-origin frame hears its press, release and click at its own point"));
        check(fi_out_is("") && !g.stream.active,
              fi_name(name,sizeof(name),o ? "the parent of a cross-origin frame hears nothing of a click in it, and opens nothing"
                                          : "the parent of a same-origin frame hears nothing of a click in it, and opens nothing"));
        frames_load_drop();
    }

    /* Two deep: the click is the inner frame's, at its own point. */
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,FI_CHILD_HEAD
                "<script>document.addEventListener('click',e=>L('g:'+e.target.id+':'+e.clientX+','+e.clientY))</script>");
    Page *a=fi_page("","https://fixture.test/f.html","<style>html,body{margin:0;height:100%}iframe{position:absolute;left:20px;top:10px;"
              "width:100px;height:50px;border:0}</style><p id=log></p><iframe id=g src=g.html></iframe>"
              "<script>document.addEventListener('click',e=>{var o=document.getElementById('log');o.textContent+='f'})</script>",
              modern);
    fi_settle();
    Page *gp=a!=NULL ? frames_of(a,"g") : NULL;
    fi_click(134,74);
    check(gp!=NULL && gp->tree!=NULL && fi_log_is(gp,"g:t:10,10") && fi_log_is(a,""),
          fi_name(name,sizeof(name),"a frame in a frame takes the click at its own point, its parent hearing none"));
    if (gp!=NULL && !fi_log_is(gp,"g:t:10,10")) fi_report("two deep",gp);
    /* The documents a press passed through were told of it as boundaries,
     * never as pressed: none is left holding a gesture. */
    check(!yonder_scripts_pointer_active(g.page.scripts) && (a==NULL || !yonder_scripts_pointer_active(page_host(a))),
          fi_name(name,sizeof(name),"a click two deep leaves no document above it holding a press"));
    fi_click(110,90);
    check(gp!=NULL && fi_log_is(gp,"g:t:10,10") && fi_log_is(a,"f"),
          fi_name(name,sizeof(name),"a click in the frame beside its inner frame is the frame's own"));
    frames_load_drop();

    /* Through a transform: the frame drawn 50px right is hit where it is
     * drawn. */
    a=fi_page("<style>#a{transform:translateX(50px)}</style>","https://fixture.test/f.html",
              FI_CHILD_HEAD "<script>document.addEventListener('click',e=>L(e.clientX+','+e.clientY))</script>",modern);
    fi_click(160,80);
    check(a!=NULL && fi_log_is(a,"6,26") && fi_out_is(""),
          fi_name(name,sizeof(name),"a transformed frame is hit where it is drawn, at its own point"));
    if (a!=NULL && !fi_log_is(a,"6,26")) fi_report("transform",a);
    frames_load_drop();
}

/* The hover chain: the parent hears the pointer go over and out of the
 * frame element, never what it is over inside; the frame hears its own. A
 * press in the frame keeps its samples in the frame until the button is
 * up, the parent hearing no move and no release of the gesture's. */
static void fi_hover(bool modern) {
    char name[240];
    const char *child=FI_CHILD_HEAD "<script>for(const t of ['mouseover','mouseout'])"
        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')))</script>";
    const char *parent="<script>for(const t of ['mouseover','mouseout'])"
        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')))</script>";
    Page *a=fi_page(parent,"https://fixture.test/f.html",child,modern);
    fi_move(50,20,0);
    fi_move(150,80,0);
    check(fi_out_is("mouseover:bg|mouseout:bg|mouseover:a") && fi_log_is(a,"mouseover:t"),
          fi_name(name,sizeof(name),"into a frame: the parent hears its element entered, the frame what it is over"));
    if (!fi_out_is("mouseover:bg|mouseout:bg|mouseover:a") || !fi_log_is(a,"mouseover:t")) fi_report("hover in",a);
    fi_move(160,85,0);
    check(fi_out_is("mouseover:bg|mouseout:bg|mouseover:a") && fi_log_is(a,"mouseover:t"),
          fi_name(name,sizeof(name),"a move inside the frame over the same element tells nobody of a boundary"));
    fi_move(500,400,0);
    check(fi_out_is("mouseover:bg|mouseout:bg|mouseover:a|mouseout:a|mouseover:bg") &&
          fi_log_is(a,"mouseover:t|mouseout:t"),
          fi_name(name,sizeof(name),"out of a frame: the frame hears it left, the parent its element left"));
    if (!fi_log_is(a,"mouseover:t|mouseout:t")) fi_report("hover out",a);
    frames_load_drop();

    /* Two deep: the frame round the inner frame hears its frame element
     * entered at its own point, never at the inner frame's. */
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,FI_CHILD_HEAD);
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_HEAD "<style>iframe{position:absolute;left:20px;top:10px;"
              "width:100px;height:50px;border:0}</style><iframe id=g src=g.html></iframe>"
              "<script>document.addEventListener('mouseover',e=>{if(e.target.id==='g')L('g:'+e.clientX+','+e.clientY)})</script>",
              modern);
    fi_settle();
    fi_move(134,74,0);
    check(a!=NULL && frames_of(a,"g")!=NULL && fi_log_is(a,"g:30,20"),
          fi_name(name,sizeof(name),"two deep: the frame round the inner frame hears its element entered at its own point"));
    if (a!=NULL && !fi_log_is(a,"g:30,20")) fi_report("two deep hover",a);
    frames_load_drop();

    /* The gesture: pressed in the frame, dragged out, released outside;
     * heard at the windows, where a sample outside the document goes. */
    child=FI_CHILD_HEAD "<script>for(const t of ['mousedown','mousemove','mouseup'])"
        "addEventListener(t,e=>L(t))</script>";
    parent="<script>for(const t of ['mousedown','mousemove','mouseup'])"
        "addEventListener(t,e=>L(t))</script>";
    a=fi_page(parent,"https://fixture.test/f.html",child,modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    fi_move(500,400,1);
    fi_button(false,500,400);
    if (modern) {
        check(fi_out_is("") && fi_log_is(a,"mousemove|mousedown|mousemove|mouseup"),
              fi_name(name,sizeof(name),"a press in a frame keeps its gesture's moves and release in the frame"));
    } else {
        /* The classic input follows no drag: the release is the pressed
         * document's alone. */
        check(fi_out_is("") && fi_log_is(a,"mousemove|mousedown|mouseup"),
              fi_name(name,sizeof(name),"a press in a frame keeps its release in the frame"));
    }
    if (!fi_out_is("")) fi_report("gesture",a);
    fi_move(510,410,0);
    check(os64_streq(probe_text_of("out"),"mousemove"),
          fi_name(name,sizeof(name),"after the gesture the page the pointer is over hears its moves"));
    frames_load_drop();
}

/* The focused document: a press in the frame moves the focus into it, the
 * parent's window hearing blur and the frame's focus, the parent's
 * activeElement the frame element and both saying they have the focus;
 * keys are the frame's; the scroll keys scroll nothing; a press in the
 * parent brings the focus back. Other browsers' answer
 * (tools/pages/frames-focus-capture.html). */
static void fi_focus(bool modern) {
    char name[240];
    /* The classic DOM has no activeElement and no hasFocus: there the
     * listeners say '-' for each, and the events' order is what is judged. */
    const char *child=FI_CHILD_HEAD "<script>"
        "var H=()=>document.hasFocus?document.hasFocus():'-';"
        "addEventListener('focus',e=>L('wfocus:'+(e.target===window)+':'+H()));"
        "addEventListener('blur',e=>L('wblur:'+(e.target===window)+':'+(e.relatedTarget==null)));"
        "document.addEventListener('keydown',e=>L('key:'+e.key))</script>";
    const char *parent="<script>"
        "var A=()=>document.activeElement?document.activeElement.tagName:'-',H=()=>document.hasFocus?document.hasFocus():'-';"
        "addEventListener('focus',e=>{if(e.target===window)L('wfocus:'+A()+':'+H())});"
        "addEventListener('blur',e=>{if(e.target===window)L('wblur:'+A()+':'+H())});"
        "document.addEventListener('keydown',e=>L('key:'+e.key))</script>";
    const char *in_parent=modern ? "wblur:IFRAME:true" : "wblur:-:-";
    const char *in_frame=modern ? "wfocus:true:true" : "wfocus:true:-";
    char expect[160];
    Page *a=fi_page(parent,"https://fixture.test/f.html",child,modern);
    fi_click(150,80);
    check(fi_out_is(in_parent) && fi_log_is(a,in_frame),
          fi_name(name,sizeof(name),"a press in a frame: the parent's window blurs, its active element the frame's, and the frame's window focuses"));
    if (!fi_out_is(in_parent) || !fi_log_is(a,in_frame)) fi_report("focus in",a);
    fi_key('q');
    snprintf(expect,sizeof(expect),"%s|key:q",in_frame);
    check(fi_out_is(in_parent) && fi_log_is(a,expect),
          fi_name(name,sizeof(name),"a key with the focus in a frame is the frame's, the parent hearing none"));
    int32_t sy=g.sy;
    fi_key(' ');
    check(g.sy==sy && sy==0,fi_name(name,sizeof(name),"a scroll key with the focus in a frame scrolls nothing"));
    fi_click(500,400);
    char back[80];
    snprintf(back,sizeof(back),"%s|%s",in_parent,modern ? "wfocus:BODY:true" : "wfocus:-:-");
    snprintf(expect,sizeof(expect),"%s|key:q|key: |wblur:true:true",in_frame);
    check(fi_out_is(back) && fi_log_is(a,expect),
          fi_name(name,sizeof(name),"a press in the parent: the frame's window blurs and the parent's focuses"));
    if (!fi_out_is(back) || !fi_log_is(a,expect)) fi_report("focus out",a);
    fi_key(' ');
    check(g.sy>0,fi_name(name,sizeof(name),"with the focus back the scroll keys scroll the page"));
    frames_load_drop();

    /* A cross-origin frame the same, and hasFocus in a frame off the
     * chain says no. */
    fake_answer(NULL,"https://fixture.test/other.html",200,FI_HTML_TYPE,FI_CHILD_HEAD);
    char two[1024];
    snprintf(two,sizeof(two),"%s<iframe id=b src=other.html style=left:400px></iframe>",parent);
    a=fi_page(two,"https://a.test/f.html",child,modern);
    fi_settle();
    Page *b=frames_of(&g.page,"b");
    fi_click(150,80);
    check(b!=NULL && fi_out_is(in_parent) && fi_log_is(a,in_frame),
          fi_name(name,sizeof(name),"a cross-origin frame takes the focus as a same-origin one does"));
    if (b==NULL || !fi_out_is(in_parent) || !fi_log_is(a,in_frame)) fi_report("cross focus",a);
    const os64_html_node_t *focused=NULL;
    check(b!=NULL && !focus_chain_answer(page_doc(b),&focused) && focused==NULL &&
          focus_chain_answer(page_doc(&g.page),&focused) && focused==a->frame,
          fi_name(name,sizeof(name),"a frame off the focus chain has no focus; the parent's active element is the frame's element"));
    frames_load_drop();
}

/* An untouched frame with no script: a press its handler attributes name
 * admits it, a move never does. */
static void fi_admit(bool modern) {
    char name[240];
    Page *a=fi_page("","https://fixture.test/f.html",
                    "<style>html,body{margin:0}#t{height:100px}</style>"
                    "<div id=t onmousemove=\"this.textContent='moved'\" onclick=\"this.textContent='clicked'\">t</div>",modern);
    check(a!=NULL && a->tree!=NULL && a->frame_host==NULL,fi_name(name,sizeof(name),"an untouched frame with no script has no host"));
    fi_move(150,80,0);
    fi_move(160,85,0);
    check(a!=NULL && a->frame_host==NULL && os64_streq(frames_text_in(a,"t"),"t"),
          fi_name(name,sizeof(name),"a move does not admit an untouched frame"));
    fi_click(150,80);
    check(a!=NULL && a->frame_host!=NULL && os64_streq(frames_text_in(a,"t"),"clicked") && a->touched,
          fi_name(name,sizeof(name),"a press admits an untouched frame whose handler attribute names it, and it hears the click"));
    if (a!=NULL && !os64_streq(frames_text_in(a,"t"),"clicked")) fi_report("admit",a);
    frames_load_drop();
}

/* A frame's link and form do nothing but say so on the root's record; the
 * frame element's border opens nothing. */
static void fi_doors(bool modern) {
    char name[240];
    Page *a=fi_page("","https://fixture.test/f.html",
                    "<style>html,body{margin:0}a{display:block;height:50px}</style><a id=l href=next.html>go</a>"
                    "<form action=send.html><input type=submit value=send style=display:block;width:200px;height:50px></form>",
                    modern);
    fi_click(150,70);
    check(a!=NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          os64_streq(a->way.url,"https://fixture.test/f.html") && frames_record_count("link in a frame")==1,
          fi_name(name,sizeof(name),"a link in a frame navigates neither the window nor the frame, and says so once"));
    fi_click(150,130);
    check(a!=NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          os64_streq(a->way.url,"https://fixture.test/f.html") && frames_record_count("form in a frame")==1,
          fi_name(name,sizeof(name),"a form's sender in a frame sends nothing, and says so once"));
    fi_click(150,70);
    check(frames_record_count("link in a frame")==1,fi_name(name,sizeof(name),"the record's line counts again, never twice"));
    frames_load_drop();

    /* The same link in a frame whose script gave it a host: its click is
     * dispatched by the frame's own binding, and its default is the
     * frame's. */
    a=fi_page("","https://fixture.test/f.html",
              "<style>html,body{margin:0}a{display:block;height:50px}</style><a id=l href=next.html>go</a>"
              "<script>document.addEventListener('click',()=>{})</script>",modern);
    fi_click(150,70);
    check(a!=NULL && a->frame_host!=NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          os64_streq(a->way.url,"https://fixture.test/f.html") && frames_record_count("link in a frame")==1,
          fi_name(name,sizeof(name),"a link in a frame with a host navigates neither the window nor the frame, and says so once"));
    frames_load_drop();

    a=fi_page("<script>document.getElementById('a').onclick=()=>L('E')</script>","https://fixture.test/f.html",
              FI_CHILD_HEAD,modern);
    fi_click(102,80);
    check(a!=NULL && a->tree!=NULL && fi_out_is("E") && !g.stream.active,
          fi_name(name,sizeof(name),"a click on a laid-out frame's border is its element's, and opens nothing"));
    frames_load_drop();
}

/* The states let go: a frame removed under the pointer, its gesture and
 * its focus; a frame navigated under them; ASan reads any later use. */
static void fi_scrub(bool modern) {
    char name[240];
    const char *child=FI_CHILD_HEAD "<script>for(const t of ['mouseover','mousedown'])"
        "document.addEventListener(t,e=>L(t))</script>";
    Page *a=fi_page("<script>for(const t of ['mouseover','mouseout'])"
                    "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')))</script>",
                    "https://fixture.test/f.html",child,modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    check(a!=NULL && s_nhover==2 && s_focus_page==a,fi_name(name,sizeof(name),"the scrub's fixture holds the frame"));
    check(frames_js("document.getElementById('a').remove()"),fi_name(name,sizeof(name),"the frame is removed"));
    fi_settle();
    check(g.page.first_child==NULL && s_focus_page==NULL && s_press_page==NULL && s_gesture==NULL &&
          s_hit_memo.frame==NULL && s_nhover<=1,
          fi_name(name,sizeof(name),"a removed frame leaves no input state naming it"));
    fi_move(152,82,1);
    fi_button(false,152,82);
    fi_move(150,80,0);
    check(strstr(probe_text_of("out"),"mouseover:bg")!=NULL,
          fi_name(name,sizeof(name),"after a frame went the pointer is the parent's again"));
    frames_load_drop();

    /* Navigated under the pointer and the focus: its next document starts
     * with nothing. */
    fake_answer(NULL,"https://fixture.test/next.html",200,FI_HTML_TYPE,child);
    a=fi_page("","https://fixture.test/f.html",child,modern);
    fi_move(150,80,0);
    fi_click(150,80);
    check(a!=NULL && s_focus_page==a,fi_name(name,sizeof(name),"the navigation's fixture holds the focus"));
    check(frames_js("document.getElementById('a').setAttribute('src','next.html')"),fi_name(name,sizeof(name),"the frame navigates"));
    fi_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/next.html") && s_nhover<=1 && s_press_page==NULL,
          fi_name(name,sizeof(name),"a navigated frame's hover and press are let go"));
    fi_move(152,82,0);
    check(a!=NULL && fi_log_is(a,"mouseover"),fi_name(name,sizeof(name),"the next document hears the pointer afresh"));
    if (a!=NULL && !fi_log_is(a,"mouseover")) fi_report("navigated",a);
    frames_load_drop();
}

/* A child logging each pointer event it hears with its point, and its keys. */
#define FI_CHILD_PLACES FI_CHILD_HEAD "<script>for(const t of ['mouseover','mouseout','mousemove','mousedown','mouseup','click'])" \
    "document.addEventListener(t,e=>L(t+':'+e.clientX+','+e.clientY));" \
    "document.addEventListener('keydown',e=>L('key:'+e.key))</script>"

/* A frame whose tree goes (a restage; a restaged layout refused) cannot be
 * pointed at: its press is let go, its gesture drained, its hover and the
 * hit's memo forget it, and nothing reaches it with a place nobody
 * computed. The focus stays, so keys still reach it. Laid out again, it
 * hears the pointer come in afresh. A frame whose box goes mid-gesture
 * hears nothing more of the gesture either. */
static void fi_treeless(bool modern) {
    char name[240];
    Page *a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    check(a!=NULL && s_focus_page==a,fi_name(name,sizeof(name),"the tree's fixture is pressed and focused"));
    if (a!=NULL) frame_restage_now(a);
    check(a!=NULL && a->tree==NULL && s_press_page==NULL && s_gesture==NULL && s_hit_memo.frame==NULL &&
          s_nhover<=1 && s_focus_page==a,
          fi_name(name,sizeof(name),"a frame that loses its tree mid-press keeps the focus and no pointer state"));
    fi_move(160,85,1);
    fi_button(false,160,85);
    check(fi_log_is(a,"mouseover:46,26|mousemove:46,26|mousedown:46,26"),
          fi_name(name,sizeof(name),"a frame with no tree hears none of its press's moves or release"));
    if (!fi_log_is(a,"mouseover:46,26|mousemove:46,26|mousedown:46,26")) fi_report("treeless press",a);
    fi_key('k');
    check(fi_log_is(a,"mouseover:46,26|mousemove:46,26|mousedown:46,26|key:k"),
          fi_name(name,sizeof(name),"a key reaches the focused frame while it has no tree"));
    fi_settle();
    fi_move(150,80,0);
    const char *again=modern ? "mouseover:46,26|mousemove:46,26|mousedown:46,26|key:k|mouseout:46,26|mouseover:46,26|mousemove:46,26"
                             : "mouseover:46,26|mousemove:46,26|mousedown:46,26|key:k|mouseover:46,26|mousemove:46,26";
    check(a!=NULL && a->tree!=NULL && fi_log_is(a,again),
          fi_name(name,sizeof(name),"laid out again, the frame hears the pointer come in afresh"));
    if (!fi_log_is(a,again)) fi_report("treeless again",a);
    frames_load_drop();

    /* Hovered, not pressed: nothing while it has no tree. */
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_move(150,80,0);
    if (a!=NULL) frame_restage_now(a);
    fi_move(155,82,0);
    check(a!=NULL && fi_log_is(a,"mouseover:46,26|mousemove:46,26"),
          fi_name(name,sizeof(name),"a frame that lost its tree under the pointer hears nothing while it has none"));
    fi_settle();
    fi_move(150,80,0);
    again=modern ? "mouseover:46,26|mousemove:46,26|mouseout:46,26|mouseover:46,26|mousemove:46,26"
                 : "mouseover:46,26|mousemove:46,26|mouseover:46,26|mousemove:46,26";
    check(a!=NULL && fi_log_is(a,again),fi_name(name,sizeof(name),"its tree back, the pointer over it enters it again"));
    if (!fi_log_is(a,again)) fi_report("treeless hover",a);
    frames_load_drop();

    /* Its box gone mid-gesture: the rest of the gesture is not its. */
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    check(frames_js("document.getElementById('a').style.display='none'"),fi_name(name,sizeof(name),"the gesture's frame is hidden"));
    fi_settle();
    fi_move(160,85,1);
    fi_button(false,160,85);
    check(a!=NULL && fi_log_is(a,"mouseover:46,26|mousemove:46,26|mousedown:46,26"),
          fi_name(name,sizeof(name),"a frame whose box goes mid-gesture hears none of the rest of it"));
    if (!fi_log_is(a,"mouseover:46,26|mousemove:46,26|mousedown:46,26")) fi_report("boxless gesture",a);
    frames_load_drop();
}

/* The frame the pointer leaves hears its mouseout at the pointer's place in
 * it: for a sibling frame and for its parent. */
static void fi_out_place(bool modern) {
    char name[240];
    fake_answer(NULL,"https://fixture.test/b.html",200,FI_HTML_TYPE,FI_CHILD_HEAD);
    Page *a=fi_page("<iframe id=b src=b.html style=left:400px></iframe>","https://fixture.test/f.html",
                    FI_CHILD_HEAD "<script>document.addEventListener('mouseout',e=>L(e.clientX+','+e.clientY))</script>",modern);
    fi_settle();
    Page *b=frames_of(&g.page,"b");
    fi_move(150,80,0);
    fi_move(450,80,0);
    check(a!=NULL && b!=NULL && b->tree!=NULL && fi_log_is(a,"346,26"),
          fi_name(name,sizeof(name),"into a sibling frame: the frame left hears its mouseout at the pointer's place in it"));
    if (!fi_log_is(a,"346,26")) fi_report("out to a sibling",a);
    fi_move(150,80,0);
    fi_move(500,400,0);
    check(fi_log_is(a,"346,26|396,346"),
          fi_name(name,sizeof(name),"out to its parent: the frame left hears its mouseout at the pointer's place in it"));
    if (!fi_log_is(a,"346,26|396,346")) fi_report("out to the parent",a);
    frames_load_drop();
}

/* The window's input lost mid-press lets a frame's press go with the
 * root's: the pointer's moves and boundaries reach the frame again. With
 * the Modern Web's input the loss cancels the frame's gesture, which tells
 * it the pointer left, and libdom takes the first move after a cancel as
 * the end of its drain; the move after that enters it again. */
static void fi_lost(bool modern) {
    char name[240];
    Page *a=fi_page("","https://fixture.test/f.html",
                    FI_CHILD_HEAD "<script>for(const t of ['mouseover','mouseout','mousemove','mousedown'])"
                    "document.addEventListener(t,e=>L(t))</script>",modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; g.running=true;
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_INPUT_LOST};
    window_event(NULL,&ev);
    inputs_run();
    check(s_press_page==NULL && g.pressed_node==NULL,fi_name(name,sizeof(name),"input lost lets the frame's press go"));
    fi_move(160,85,0);
    fi_move(170,88,0);
    fi_move(500,400,0);
    const char *after=modern ? "mouseover|mousemove|mousedown|mouseout|mouseover|mousemove|mouseout"
                             : "mouseover|mousemove|mousedown|mousemove|mousemove|mouseout";
    check(a!=NULL && fi_log_is(a,after),
          fi_name(name,sizeof(name),"after input lost mid-press the frame hears the pointer's moves and its leaving"));
    if (!fi_log_is(a,after)) fi_report("input lost",a);
    frames_load_drop();
}

/* The person's activation is the Page's: a press that admits an untouched
 * frame with handler attributes alone, and the frame round it that had no
 * host, activates both hosts it makes. */
static void fi_activation(bool modern) {
    char name[240];
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,
                "<style>html,body{margin:0}#t{height:100px}</style><div id=t onclick=\"this.textContent='clicked'\">t</div>");
    Page *a=fi_page("","https://fixture.test/f.html","<style>html,body{margin:0}iframe{position:absolute;left:20px;top:10px;"
                    "width:100px;height:50px;border:0}</style><iframe id=g src=g.html></iframe>",modern);
    fi_settle();
    Page *gp=a!=NULL ? frames_of(a,"g") : NULL;
    check(gp!=NULL && gp->tree!=NULL && a->frame_host==NULL && gp->frame_host==NULL,
          fi_name(name,sizeof(name),"the activation's fixture: an untouched frame in a frame with no host"));
    fi_click(134,74);
    check(gp!=NULL && gp->frame_host!=NULL && a->frame_host!=NULL && os64_streq(frames_text_in(gp,"t"),"clicked") &&
          a->touched && gp->touched,
          fi_name(name,sizeof(name),"a press admits the frame and the frame round it, and both are touched"));
    check(gp!=NULL && yonder_scripts_activated(page_host(a)) && yonder_scripts_activated(page_host(gp)),
          fi_name(name,sizeof(name),"the hosts the press made are born with its activation, the parent's realm too"));
    frames_load_drop();
}

/* A move's cost: inside a frame nothing listens to, what it is on a page
 * with no frame: no allocation and no clock read. */
/* depth 0 is a page with no frame, 1 a frame, 2 a frame in a frame, the
 * pointer moving over the innermost. YONDER_FRAMES_MOVE_NS=1 prints each
 * move's host nanoseconds too. */
static void fi_cost(bool modern) {
    char name[240];
    unsigned reads[3];
    size_t allocations[3];
    double ns[3];
    for (int depth=0;depth<3;depth++) {
        int32_t x=depth==2 ? 134 : 150, y=depth==2 ? 74 : 80;
        if (depth==1) (void)fi_page("","https://fixture.test/f.html",FI_CHILD_HEAD,modern);
        else if (depth==2) {
            fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,FI_CHILD_HEAD);
            (void)fi_page("","https://fixture.test/f.html","<style>html,body{margin:0}iframe{position:absolute;"
                          "left:20px;top:10px;width:100px;height:50px;border:0}</style><iframe id=g src=g.html></iframe>",modern);
            fi_settle();
            Page *fa=frames_of(&g.page,"a"), *fg=fa!=NULL ? frames_of(fa,"g") : NULL;
            check(fg!=NULL && fg->tree!=NULL && fg->frame_host!=NULL,
                  fi_name(name,sizeof(name),"the move's frame in a frame is laid out and runs its script"));
        } else {
            probe_modern_off=!modern;
            frames_load_page(FI_PARENT,"https://fixture.test/page",true);
            probe_modern_off=false;
            fi_settle();
        }
        /* A record line changing the badge lays the window out, which
         * places the view where the window has it: settled first, then the
         * fixture's view again. */
        badge_follow();
        g.view.bounds=(os64_gui_rect_t){0,0,800,600};
        g.running=true; g.root.bounds=g.view.bounds; g.view.cls=&kViewClass;
        fi_move(x,y,0);
        fi_move(x+1,y,0);
        check(depth==0 || s_nhover==depth+1,fi_name(name,sizeof(name),"the move's fixture holds the pointer at its depth"));
        size_t before=attempts;
        frames_micros_reads=0; micros_hook=frames_micros_count;
        for (int i=0;i<100;i++) fi_move(x+(i&7),y+(i&3),0);
        micros_hook=NULL;
        allocations[depth]=attempts-before;
        reads[depth]=frames_micros_reads;
        ns[depth]=0;
        if (getenv("YONDER_FRAMES_MOVE_NS")!=NULL) {
            /* The window's own move, without the harness's checks. */
            struct timespec t0,t1;
            clock_gettime(CLOCK_MONOTONIC,&t0);
            for (int i=0;i<2000;i++) {
                os64_gui_event_t ev={.type=OS64_GUI_EVENT_MOUSE_MOVE,.mouse={.x=x+(i&7),.y=y+(i&3)}};
                window_event(NULL,&ev);
                inputs_run();
            }
            clock_gettime(CLOCK_MONOTONIC,&t1);
            check(depth==0 || s_nhover==depth+1,fi_name(name,sizeof(name),"the timed moves were at the fixture's depth"));
            ns[depth]=((t1.tv_sec-t0.tv_sec)*1e9+(t1.tv_nsec-t0.tv_nsec))/2000.0;
        }
        frames_load_drop();
    }
    /* What a page with no frame pays depends on what ran before it (the
     * full suite's earlier cases leave moves reading the clock), so a frame
     * is judged against it: no allocation, and not one clock read more. */
    bool same=allocations[0]==0;
    for (int depth=1;depth<3;depth++) same=same && allocations[depth]==0 && reads[depth]==reads[0];
    check(same,fi_name(name,sizeof(name),"a move inside a frame, or a frame in a frame, allocates nothing and reads the clock no more than on a page with none"));
    if (!same || getenv("YONDER_FRAMES_MOVE_NS")!=NULL)
        fprintf(stderr,"move cost (%s): allocations %zu/%zu/%zu, clock reads %u/%u/%u, %.0f/%.0f/%.0f ns (no frame/a frame/two deep)\n",
                modern ? "modern" : "classic",allocations[0],allocations[1],allocations[2],reads[0],reads[1],reads[2],
                ns[0],ns[1],ns[2]);
}
