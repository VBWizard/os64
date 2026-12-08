/* INPUT REACHES A FRAME (IFRAME.md § Input, F.10; yonder's
 * frames_input.inc): the deep hit, at depth one and two and through a
 * transform; a frame's coordinates; a press, a release and a click heard in
 * the frame's document alone, same-origin and cross-origin; the hover chain
 * and the gesture; the focused document, its window events, activeElement
 * and hasFocus(); keys, and the scroll keys scrolling the frame and never
 * the page round it; a click in a scrolled frame; an
 * untouched frame admitted by a press its handler attributes name and never
 * by a move; a link, a form's sender or a stand-in in a frame doing nothing
 * but say so, and a frame's checkbox and submit control under each input;
 * the frame element's border opening nothing, and a stand-in at the top
 * opening its source; the states let go when a frame goes, by script
 * outside a task or by a handler inside the input's own (ASan reads freed
 * memory as a failure), and when its tree or its box goes; when a press
 * moves the focus; a press whose release is lost, and a gesture ended
 * without its release leaving the frame's binding agreeing; activation;
 * and a move's cost. Each case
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

/* A record line changing the badge lays the window out, which places the
 * view where the window has it: settled first, then the fixture's view
 * again, 800 by 600 at the window's origin. */
static void fi_view(void) {
    badge_follow();
    g.view.bounds=(os64_gui_rect_t){0,0,800,600};
    g.running=true; g.root.bounds=g.view.bounds; g.view.cls=&kViewClass;
}
static void fi_settle(void) {
    frames_scripts_settle();
    frames_resources();
    (void)frames_lay_all();
    script_turn();
    fi_view();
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
static void fi_key_scroll(bool modern);
static void fi_admit(bool modern);
static void fi_doors(bool modern);
static void fi_scrub(bool modern);
static void fi_treeless(bool modern);
static void fi_out_place(bool modern);
static void fi_lost(bool modern);
static void fi_activation(bool modern);
static void fi_going(bool modern);
static void fi_removed_in_task(bool modern);
static void fi_focus_rule(bool modern);
static void fi_release_lost(bool modern);
static void fi_gesture_end(bool modern);
static void fi_controls(bool modern);
static void fi_cost(bool modern);
static void fi_relayout(bool modern);
static void fi_round(bool modern) {
    fi_clicks(modern);
    fi_hover(modern);
    fi_focus(modern);
    fi_key_scroll(modern);
    fi_admit(modern);
    fi_doors(modern);
    fi_scrub(modern);
    fi_treeless(modern);
    fi_out_place(modern);
    fi_lost(modern);
    fi_activation(modern);
    fi_going(modern);
    fi_removed_in_task(modern);
    fi_focus_rule(modern);
    fi_release_lost(modern);
    fi_gesture_end(modern);
    fi_controls(modern);
    fi_cost(modern);
    fi_relayout(modern);
}

/* A frame's listeners that lay out under the input that ran them: its
 * mousedown, its keydown and the scroll a wheel over it makes each write a
 * style in the frame and in the parent and read both layouts back, so the
 * trees the input found its target in are replaced while it runs (ASan
 * reads freed memory as a failure); each is heard once, in order. A
 * classic binding takes no view step (os64_dom_view_step), so there the
 * wheel scrolls the frame and no scroll listener hears it. */
static void fi_relayout(bool modern) {
    char name[240];
    const char *child=FI_CHILD_HEAD "<style>body{height:1000px}</style><script>var k=0;"
        "function poke(tag){k++;document.getElementById('t').style.height=(100+k)+'px';"
        "parent.document.getElementById('bg').style.width=(800-k)+'px';"
        "L(tag+k+':'+(document.body.offsetWidth>0)+':'+(parent.document.body.offsetWidth>0))}"
        "document.addEventListener('mousedown',()=>poke('d'));document.addEventListener('keydown',()=>poke('k'));"
        "addEventListener('scroll',()=>poke('s'))</script>";
    Page *a=fi_page("","https://fixture.test/f.html",child,modern);
    check(a!=NULL && a->tree!=NULL,fi_name(name,sizeof(name),"the relayout fixture lays out"));
    if (a==NULL || a->tree==NULL) { frames_load_drop(); return; }
    fi_click(150,80);
    fi_key('x');
    frames_wheel(150,100,1);
    fi_settle();
    bool heard=fi_log_is(a,modern ? "d1:true:true|k2:true:true|s3:true:true" : "d1:true:true|k2:true:true") &&
               a->frame_scroll.y>0;
    if (!heard) fi_report("relayout",a);
    check(heard,fi_name(name,sizeof(name),"a frame's mousedown, keydown and wheel's scroll listeners lay out the frame "
                                          "and its parent under the input, each heard once (no scroll heard classic)"));
    frames_load_drop();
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

    /* The other way: pressed in the parent, released inside the frame. The
     * release is the parent's, at the frame element (its hit cut at the
     * parent's document), and the frame hears nothing of it. */
    child=FI_CHILD_HEAD "<script>for(const t of ['mousedown','mouseup'])"
        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')))</script>";
    parent="<script>for(const t of ['mousedown','mouseup'])"
        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')))</script>";
    a=fi_page(parent,"https://fixture.test/f.html",child,modern);
    fi_move(500,400,0);
    fi_button(true,500,400);
    fi_move(150,80,1);
    fi_button(false,150,80);
    check(fi_out_is("mousedown:bg|mouseup:a") && fi_log_is(a,""),
          fi_name(name,sizeof(name),"a press in the parent released in a frame is the parent's release, at the frame element"));
    if (!fi_out_is("mousedown:bg|mouseup:a") || !fi_log_is(a,"")) fi_report("release into a frame",a);
    frames_load_drop();
}

/* The focused document: a press in the frame moves the focus into it, the
 * parent's window hearing blur and the frame's focus, the parent's
 * activeElement the frame element and both saying they have the focus;
 * keys are the frame's; the scroll keys leave the parent still; a press in the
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
    check(g.sy==sy && sy==0,fi_name(name,sizeof(name),"a scroll key with the focus in a frame leaves the page round it still"));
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

/* An arrow's bytes, as the keyboard sends them (ESC [ and its letter). */
static void fi_seq(const char *tail) {
    fi_key(0x1b);
    fi_key('[');
    for (const char *c=tail;*c;c++) fi_key(*c);
}
/* The scroll keys with the focus in a frame scroll the frame, held inside
 * its document, on the axes a person may scroll it, and never the page
 * round it; a cancelled key scrolls nothing; a click in the scrolled frame
 * lands on the node under it, its client point the viewport's and its page
 * point the document's. */
static void fi_key_scroll(bool modern) {
    char name[240];
    const char *child=FI_CHILD_HEAD "<style>body{height:1100px;width:1200px}"
        "#u{position:absolute;left:0;top:100px;width:200px;height:100px}</style><div id=u>u</div><script>"
        "var n=0;document.addEventListener('keydown',e=>{if(e.key===' '&&++n===2){L('cancel');e.preventDefault()}});"
        "document.addEventListener('click',e=>L((e.target.id||'-')+':'+e.clientX+','+e.clientY+':'+e.pageX+','+e.pageY))"
        "</script>";
    Page *a=fi_page("","https://fixture.test/f.html",child,modern);
    check(a!=NULL && a->tree!=NULL,fi_name(name,sizeof(name),"the scroll keys' fixture lays out"));
    if (a==NULL || a->tree==NULL) { frames_load_drop(); return; }
    fi_click(150,80);
    int32_t line=line_step(), page=a->laid_height-line<line ? line : a->laid_height-line;
    int32_t most_y=flow_height(a->tree)-a->laid_height;
    uint64_t scrolled=s_frames_scrolled;
    fi_key(' ');
    check(a->frame_scroll.x==0 && a->frame_scroll.y==page && g.sy==0 && s_frames_scrolled==scrolled+1,
          fi_name(name,sizeof(name),"Space with the focus in a frame scrolls the frame a view less a line, the page still"));
    fi_key(' ');
    check(a->frame_scroll.y==page && fi_out_is("") && strstr(frames_text_in(a,"log"),"cancel")!=NULL,
          fi_name(name,sizeof(name),"a scroll key the frame cancels scrolls nothing"));
    fi_seq("B");
    fi_seq("C");
    check(a->frame_scroll.y==page+line && a->frame_scroll.x==line && g.sy==0 && g.sx==0,
          fi_name(name,sizeof(name),"the arrows scroll the frame a line, down and across"));
    /* The click: at the frame's viewport point 46,26, its document's point
     * that plus the frame's scroll, on #u (100 to 200 down) there. */
    flow_point_t at=a->frame_scroll;
    char want[96];
    snprintf(want,sizeof(want),"t:46,26:46,26|cancel|u:46,26:%d,%d",46+at.x,26+at.y);
    fi_click(150,80);
    check(26+at.y>=100 && 26+at.y<200 && fi_log_is(a,want),
          fi_name(name,sizeof(name),"a click in a scrolled frame lands on the node under it, client point the view's, page point the document's"));
    if (!fi_log_is(a,want)) { fprintf(stderr,"want [%s]\n",want); fi_report("scrolled click",a); }
    fi_seq("F");
    check(a->frame_scroll.y==most_y && g.sy==0,fi_name(name,sizeof(name),"End scrolls the frame to its foot, held there"));
    fi_seq("5~");
    check(a->frame_scroll.y==most_y-page,fi_name(name,sizeof(name),"Page Up scrolls the frame a view less a line back"));
    fi_seq("H");
    check(a->frame_scroll.x==0 && a->frame_scroll.y==0 && g.sy==0,
          fi_name(name,sizeof(name),"Home scrolls the frame to its top"));
    frames_load_drop();

    /* scrolling=no: the keys move nothing, and the page round it stays. */
    a=fi_page("<script>document.getElementById('a').setAttribute('scrolling','no')</script>",
              "https://fixture.test/f.html",child,modern);
    fi_settle();
    fi_click(150,80);
    scrolled=s_frames_scrolled;
    fi_key(' ');
    fi_seq("B");
    fi_seq("C");
    check(a!=NULL && a->frame_scroll.x==0 && a->frame_scroll.y==0 && g.sy==0 && s_frames_scrolled==scrolled,
          fi_name(name,sizeof(name),"a frame a person may not scroll is not scrolled by keys, nor the page round it"));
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

/* A frame's link, form and stand-in do nothing but say so on the root's
 * record; the frame element's border opens nothing; a stand-in at the top
 * still opens its source, and a frame refused after its Page was made is
 * no stand-in. */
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
          os64_streq(a->way.url,"https://fixture.test/f.html") &&
          frames_record_count("submit control clicked in a frame")==1,
          fi_name(name,sizeof(name),"a form's sender in a frame sends nothing, and says so once"));
    fi_click(150,70);
    check(frames_record_count("link in a frame")==1 && frames_record_times("link in a frame")==2,
          fi_name(name,sizeof(name),"the record's line counts again, never twice"));
    frames_load_drop();

    /* A stand-in in a frame (a sandboxed frame, which has no Page) is a
     * link in a frame: nothing opens, and the record says so. */
    a=fi_page("","https://fixture.test/f.html",
              "<style>html,body{margin:0}iframe{position:absolute;left:20px;top:10px;width:100px;height:50px}</style>"
              "<iframe id=s sandbox src=x.html></iframe>",modern);
    fi_click(134,74);
    check(a!=NULL && a->first_child==NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          frames_record_count("stand-in clicked in a frame")==1,
          fi_name(name,sizeof(name),"a stand-in in a frame opens nothing, and says so once"));
    frames_load_drop();

    /* A stand-in at the top, frames on: its click opens its source, as
     * with frames off. */
    probe_modern_off=!modern;
    frames_load_page(FI_PARENT "<iframe id=s sandbox src=x.html></iframe>","https://fixture.test/page",true);
    probe_modern_off=false;
    fi_settle();
    fi_click(150,80);
    const yonder_trip_t *trip=pool_work.job;
    check(g.page.first_child==NULL && g.stream.active && trip!=NULL && os64_streq(trip->url,"https://fixture.test/x.html"),
          fi_name(name,sizeof(name),"a stand-in at the top, frames on, opens its source when clicked"));
    if (g.stream.active) stream_drop();
    if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
    frames_load_drop();

    /* A frame refused after its Page was made (its source is the page
     * itself) keeps its Page and shows an empty document: it is a frame,
     * not a stand-in, so its click opens nothing. */
    probe_modern_off=!modern;
    frames_load_page(FI_PARENT "<iframe id=s src=https://fixture.test/page></iframe>","https://fixture.test/page",true);
    probe_modern_off=false;
    fi_settle();
    fi_click(150,80);
    a=g.page.first_child;
    check(a!=NULL && a->frame_failed && a->tree!=NULL && frames_record_has("FAILED frame: recursion") &&
          !g.stream.active && pool_work.job==NULL && os64_streq(g.page.way.url,"https://fixture.test/page"),
          fi_name(name,sizeof(name),"a frame refused after its Page was made shows its empty document and opens nothing"));
    if (g.stream.active) stream_drop();
    if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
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
    check(g.page.first_child==NULL && s_focus_page==NULL && s_press_page==NULL && s_gesture==NULL && s_nhover<=1,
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
    fi_button(true,150,80);
    check(a!=NULL && s_focus_page==a && (s_press_page==a || s_gesture==a),
          fi_name(name,sizeof(name),"the navigation's fixture holds the focus and the press"));
    check(frames_js("document.getElementById('a').setAttribute('src','next.html')"),fi_name(name,sizeof(name),"the frame navigates"));
    fi_settle();
    a=frames_of(&g.page,"a");
    check(a!=NULL && os64_streq(a->way.url,"https://fixture.test/next.html") && s_nhover<=1 && s_press_page==NULL &&
          s_gesture==NULL,
          fi_name(name,sizeof(name),"a navigated frame's hover and press are let go"));
    fi_button(false,150,80);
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
    check(a!=NULL && a->tree==NULL && s_press_page==NULL && s_gesture==NULL && s_nhover<=1 && s_focus_page==a,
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

    /* Its tree gone under the pointer, then navigated: the next document
     * owes nothing for the last one's pointer, and hears it come in. */
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,FI_CHILD_PLACES);
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_move(150,80,0);
    if (a!=NULL) frame_restage_now(a);
    check(frames_js("document.getElementById('a').setAttribute('src','g.html')"),
          fi_name(name,sizeof(name),"the treeless frame is navigated"));
    fi_settle();
    fi_settle();
    check(a!=NULL && !a->frame_pointer_stale,
          fi_name(name,sizeof(name),"a treeless frame navigated owes its next document no word for the last one's pointer"));
    fi_move(152,81,0);
    check(a!=NULL && a->tree!=NULL && fi_log_is(a,"mouseover:48,27|mousemove:48,27"),
          fi_name(name,sizeof(name),"a treeless frame navigated hears the pointer come into its next document, owing nothing for the last"));
    if (a!=NULL && !fi_log_is(a,"mouseover:48,27|mousemove:48,27")) fi_report("navigated treeless",a);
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
 * the Modern Web's input the loss ends the frame's gesture (gesture_end),
 * whose cancel tells it the pointer left; the next move is preceded by a
 * move with no button down, which ends the drain libdom keeps after a
 * cancel, so that move enters it again and none is lost. */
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
    const char *after=modern ? "mouseover|mousemove|mousedown|mouseout|mouseover|mousemove|mousemove|mouseout"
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

/* Whether the root's log ends with `tail`. */
static bool fi_out_ends(const char *tail) {
    const char *out=probe_text_of("out");
    size_t n=strlen(out), t=strlen(tail);
    return n>=t && strcmp(out+n-t,tail)==0;
}

/* A frame that goes is gone for input at once, before the pass marks or
 * frees it: the focused document is its parent's, the parent's script that
 * removed the focused frame reads its own body as the active element (the
 * Modern Web's; the classic DOM has none to read), and a key after it goes
 * to the parent. */
static void fi_going(bool modern) {
    char name[240];
    Page *a=fi_page("<script>document.addEventListener('keydown',e=>L('key:'+e.key));"
                    "function gone(){document.getElementById('a').remove();var e=document.activeElement;"
                    "L((e?e.tagName:'-')+' '+(document.hasFocus?document.hasFocus():'-'))}</script>",
                    "https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_click(150,80);
    check(a!=NULL && s_focus_page==a,fi_name(name,sizeof(name),"the going fixture's frame holds the focus"));
    check(frames_js("gone()"),fi_name(name,sizeof(name),"the parent removes the focused frame"));
    check(g.page.first_child==a && focus_page()==&g.page,
          fi_name(name,sizeof(name),"a removed frame, not yet freed, gives the focused document to its parent at once"));
    if (modern) {
        check(fi_out_is("BODY true"),
              fi_name(name,sizeof(name),"a removed frame's parent reads its body as the active element, in the same script"));
        if (!fi_out_is("BODY true")) fi_report("going focus",a);
    }
    fi_key('q');
    check(fi_out_is(modern ? "BODY true|key:q" : "- -|key:q"),
          fi_name(name,sizeof(name),"a key after a frame was removed goes to the parent"));
    /* The frames' walk marks it going (frames_match, as the pass does);
     * its Page stays until its host departs, holding no focus. */
    frames_match(&g.page,page_doc(&g.page));
    check(a!=NULL && g.page.first_child==a && a->frame_going && s_focus_page==NULL && s_focus_want!=a,
          fi_name(name,sizeof(name),"a frame marked going, not yet freed, holds the focus no more"));
    fi_settle();
    check(g.page.first_child==NULL && s_focus_page==NULL,fi_name(name,sizeof(name),"the removed frame is freed with no focus left in it"));
    frames_load_drop();

    /* An input queued for a frame before the walk marks it going is passed
     * over, its document still the frame's: inputs_run skips a going frame,
     * and its removed context's binding would refuse it besides. */
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    check(a!=NULL && frames_js("document.getElementById('a').remove()"),
          fi_name(name,sizeof(name),"the queued input's frame is removed"));
    if (a!=NULL) {
        HitLevel at={a,NULL,46,26,46,26};
        input_queue_in(a,IN_MOUSEDOWN,page_doc(a)->body,NULL,150,80,&at,0);
        frames_match(&g.page,page_doc(&g.page));
        inputs_run();
    }
    check(a!=NULL && a->frame_going && fi_log_is(a,""),
          fi_name(name,sizeof(name),"an input queued for a frame then marked going is passed over"));
    if (a!=NULL && !fi_log_is(a,"")) fi_report("queued going",a);
    frames_load_drop();

    /* A frame whose element gains `sandbox` goes (frames_iframe) while
     * its element stays connected, its context not removed and its host
     * serving: inputs_run's own check is what passes its queued input
     * over. */
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    check(a!=NULL && frames_js("document.getElementById('a').setAttribute('sandbox','')"),
          fi_name(name,sizeof(name),"the queued input's frame is given a sandbox"));
    if (a!=NULL) {
        HitLevel at={a,NULL,46,26,46,26};
        input_queue_in(a,IN_MOUSEDOWN,page_doc(a)->body,NULL,150,80,&at,0);
        frames_match(&g.page,page_doc(&g.page));
        inputs_run();
    }
    check(a!=NULL && a->frame_going && fi_log_is(a,""),
          fi_name(name,sizeof(name),"an input queued for a frame whose element stays but is no longer framed is passed over"));
    if (a!=NULL && !fi_log_is(a,"")) fi_report("queued sandboxed",a);
    frames_load_drop();
}

/* A frame removed by a handler inside the input task being dispatched:
 * its own (through its parent's document) and its parent's (the parent's
 * window hearing the focus leave it). Whatever ran is let go, and the
 * pointer is the parent's again (ASan reads any later use). */
static void fi_removed_in_task(bool modern) {
    char name[240];
    Page *a=fi_page("<script>document.addEventListener('mousedown',e=>L('down:'+e.target.id))</script>",
                    "https://fixture.test/f.html",
                    FI_CHILD_HEAD "<script>document.addEventListener('mousedown',()=>{L('own');"
                    "parent.document.getElementById('a').remove()})</script>",modern);
    fi_move(150,80,0);
    fi_click(150,80);
    check(a!=NULL && fi_log_is(a,"own"),fi_name(name,sizeof(name),"a frame's own handler removes it during its press"));
    fi_settle();
    fi_move(152,82,0);
    fi_click(152,82);
    check(g.page.first_child==NULL && s_focus_page==NULL && s_press_page==NULL && s_gesture==NULL && fi_out_ends("down:bg"),
          fi_name(name,sizeof(name),"after a frame removed itself in its press the next press is the parent's"));
    frames_load_drop();

    a=fi_page("<script>document.addEventListener('mousedown',e=>L('down:'+e.target.id));"
              "addEventListener('blur',e=>{if(e.target===window){L('blur');document.getElementById('a').remove()}})</script>",
              "https://fixture.test/f.html",FI_CHILD_HEAD,modern);
    fi_move(150,80,0);
    fi_click(150,80);
    check(a!=NULL && fi_out_is("blur"),fi_name(name,sizeof(name),"the parent's handler removes the frame while the press moves the focus into it"));
    fi_key('q');
    fi_settle();
    fi_move(152,82,0);
    fi_click(152,82);
    check(g.page.first_child==NULL && s_focus_page==NULL && s_press_page==NULL && s_gesture==NULL && fi_out_ends("down:bg"),
          fi_name(name,sizeof(name),"after the parent removed the frame in the press's task the next press is the parent's"));
    frames_load_drop();
}

/* One rule, both inputs: an unprevented primary press moves the focused
 * document. A cancelled mousedown, in the frame or in the parent, and a
 * right press leave the focus where it was. */
static void fi_focus_rule(bool modern) {
    char name[240];
    const char *parent="<script>addEventListener('focus',e=>{if(e.target===window)L('wfocus')});"
                       "addEventListener('blur',e=>{if(e.target===window)L('wblur')});"
                       "document.addEventListener('mousedown',e=>{if(window.P)e.preventDefault()})</script>";
    Page *a=fi_page(parent,"https://fixture.test/f.html",
                    FI_CHILD_HEAD "<script>document.addEventListener('mousedown',e=>{"
                    "L('down'+e.button);if(e.button===0&&!window.D){window.D=1;e.preventDefault()}})</script>",
                    modern);
    /* The frame cancels its first primary press. Its log's change lays the
     * frame out again, which it is given before each later press. */
    fi_click(150,80);
    fi_settle();
    check(a!=NULL && s_focus_page==NULL && fi_out_is("") && fi_log_is(a,"down0"),
          fi_name(name,sizeof(name),"a press in a frame whose mousedown is cancelled leaves the focus in the parent"));
    /* A right press: no focus move. */
    if (g.modern && scripts_live()) {
        pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,150,80,OS64_GUI_MOUSE_RIGHT,2);
        pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,150,80,OS64_GUI_MOUSE_RIGHT,0);
    } else {
        os64_gui_event_t ev={.type=OS64_GUI_EVENT_MOUSE_BUTTON_DOWN};
        ev.mouse.x=150; ev.mouse.y=80; ev.mouse.button=OS64_GUI_MOUSE_RIGHT; ev.mouse.buttons=2;
        view_event(&g.view,&g.ui,&ev);
        ev.type=OS64_GUI_EVENT_MOUSE_BUTTON_UP; ev.mouse.buttons=0;
        view_event(&g.view,&g.ui,&ev);
    }
    inputs_run();
    fi_settle();
    check(a!=NULL && s_focus_page==NULL && fi_out_is("") && fi_log_is(a,modern ? "down0|down2" : "down0"),
          fi_name(name,sizeof(name),"a right press in a frame leaves the focus in the parent"));
    fi_click(150,80);
    fi_settle();
    const char *heard=modern ? "down0|down2|down0" : "down0|down0";
    check(a!=NULL && s_focus_page==a && fi_out_is("wblur") && fi_log_is(a,heard),
          fi_name(name,sizeof(name),"a primary press in the frame takes the focus"));
    if (s_focus_page!=a || !fi_out_is("wblur") || !fi_log_is(a,heard)) fi_report("focus rule",a);
    check(frames_js("window.P=1"),fi_name(name,sizeof(name),"the parent cancels its presses"));
    fi_click(500,400);
    check(a!=NULL && s_focus_page==a && fi_out_is("wblur"),
          fi_name(name,sizeof(name),"a press in the parent whose mousedown is cancelled leaves the focus in the frame"));
    frames_load_drop();
}

/* A press in a frame whose release never arrives: the next move saying no
 * button is down ends it, and the next press elsewhere is the parent's. */
static void fi_release_lost(bool modern) {
    char name[240];
    Page *a=fi_page("<script>for(const t of ['mouseover','mousedown'])"
                    "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')))</script>",
                    "https://fixture.test/f.html",FI_CHILD_HEAD,modern);
    fi_button(true,150,80);
    check(a!=NULL && (s_press_page==a || s_gesture==a),fi_name(name,sizeof(name),"the lost release's fixture holds the press"));
    fi_move(500,400,0);
    check(s_press_page==NULL && s_gesture==NULL,fi_name(name,sizeof(name),"a move saying no button is down ends a frame's press"));
    fi_click(500,400);
    check(fi_out_ends("mouseover:bg|mousedown:bg"),
          fi_name(name,sizeof(name),"after a lost release the pointer and the next press are the parent's"));
    if (!fi_out_ends("mouseover:bg|mousedown:bg")) fi_report("release lost",a);
    frames_load_drop();
}

/* Whether frame `a`'s log ends with `tail`. */
static bool fi_log_ends(const Page *a, const char *tail) {
    const char *log=a!=NULL ? frames_text_in(a,"log") : "";
    size_t n=strlen(log), t=strlen(tail);
    return n>=t && strcmp(log+n-t,tail)==0;
}
/* How often `what` is in frame `a`'s log. */
static int fi_log_count(const Page *a, const char *what) {
    int n=0;
    for (const char *s=a!=NULL ? frames_text_in(a,"log") : ""; (s=strstr(s,what))!=NULL; s+=strlen(what)) n++;
    return n;
}

/* A frame's gesture that ends without its own release (gesture_end) leaves
 * its binding agreeing: its capture and its gesture cancelled, and the
 * word that the pointer left owed before the next input reaches it, so
 * that input is delivered whole. */
static void fi_gesture_end(bool modern) {
    char name[240];
    /* A lost release while a node holds the pointer's capture (asked for
     * at its pointerdown, taken at the move after), then a move saying no
     * button is down: a click on another node of the frame is that node's,
     * and the capture was lost once. */
    if (modern) {
        Page *a=fi_page("","https://fixture.test/f.html",
                        "<style>html,body{margin:0}#t,#u{position:absolute;top:0;width:100px;height:100px}#t{left:0}"
                        "#u{left:100px}#log{position:absolute;top:200px}</style><div id=t></div><div id=u></div><p id=log></p>"
                        "<script>function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
                        "for(const t of ['pointerdown','pointerup','mousedown','mouseup','click','gotpointercapture','lostpointercapture'])"
                        "document.addEventListener(t,e=>L(t+':'+(e.target.id||'-')));"
                        "document.getElementById('t').addEventListener('pointerdown',e=>e.target.setPointerCapture(e.pointerId))"
                        "</script>",modern);
        fi_move(150,80,0);
        fi_button(true,150,80);
        fi_move(155,82,1);
        check(a!=NULL && s_gesture==a && fi_log_ends(a,"pointerdown:t|mousedown:t|gotpointercapture:t"),
              fi_name(name,sizeof(name),"the capture's fixture is pressed, its node holding the capture"));
        fi_move(170,85,0);
        fi_click(260,80);
        const char *tail="pointerdown:u|mousedown:u|pointerup:u|mouseup:u|click:u";
        check(a!=NULL && fi_log_ends(a,tail) && fi_log_count(a,"lostpointercapture")==1,
              fi_name(name,sizeof(name),"after a lost release and a move with no button, a click on another node of the frame is that node's, the capture lost once"));
        if (!fi_log_ends(a,tail) || fi_log_count(a,"lostpointercapture")!=1) fi_report("lost release under capture",a);
        frames_load_drop();
    }

    /* Pressed, its frame hidden, a move, the release while hidden, shown
     * again and clicked with no move between: the click is whole. The
     * press's log is laid out before the hide, so the hidden frame has no
     * change to restage and keeps its tree; and the move comes before the
     * display's next frame re-hits the pointer (the pointer is held unknown
     * through the hide's settle, so its turns re-hit nothing, and the move
     * makes it known again), so the move is what finds the gesture's frame
     * unplaceable. */
    const char *whole="mousedown:46,26|mouseup:46,26|click:46,26";
    Page *a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    fi_settle();
    check(frames_js("document.getElementById('a').style.display='none'"),fi_name(name,sizeof(name),"the pressed frame is hidden"));
    s_pointer_known=false;
    fi_settle();
    check(!modern || (s_gesture==a && s_nhover==2 && a->tree!=NULL),
          fi_name(name,sizeof(name),"the hidden frame keeps its tree, its gesture and its hover level until the move"));
    fi_move(160,85,1);
    fi_button(false,160,85);
    check(frames_js("document.getElementById('a').style.display=''"),fi_name(name,sizeof(name),"the hidden frame is shown again"));
    fi_settle();
    fi_click(150,80);
    check(s_gesture==NULL && fi_log_ends(a,whole),
          fi_name(name,sizeof(name),"a frame hidden mid-press, released hidden and shown again takes its next click whole"));
    if (!fi_log_ends(a,whole)) fi_report("hidden mid-press",a);
    frames_load_drop();

    /* A lost release, the pointer out to the parent, then back and a click
     * with no move between: the frame's level was forgotten, so the word
     * that the pointer left still reaches it first, and the click is
     * whole. */
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_move(150,80,0);
    fi_button(true,150,80);
    fi_move(500,400,0);
    fi_click(150,80);
    check(s_gesture==NULL && fi_log_ends(a,whole),
          fi_name(name,sizeof(name),"after a lost release and the pointer out to the parent, a click back in the frame is whole"));
    if (!fi_log_ends(a,whole)) fi_report("lost release, out and back",a);
    frames_load_drop();
}

/* A click on a frame's checkbox, radio button and submit control: with the
 * Modern Web's input the frame's binding runs the click's activation (the
 * checkedness changes, input and change fire, submit fires and no
 * navigation follows), with the classic input none; the record names the
 * submit control's click either way. */
static void fi_controls(bool modern) {
    char name[240];
    Page *a=fi_page("","https://fixture.test/f.html",
                    "<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0}</style>"
                    "<input type=checkbox id=c><input type=radio id=r name=n>"
                    "<form action=send.html onsubmit=\"L('submit')\"><input type=submit id=s value=send></form><p id=log></p>"
                    "<script>function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
                    "for(const id of ['c','r']){const e=document.getElementById(id);"
                    "e.addEventListener('input',()=>L(id+':input'));e.addEventListener('change',()=>L(id+':change:'+e.checked))}</script>",
                    modern);
    fi_click(150,60);
    fi_click(150,85);
    fi_click(150,110);
    const char *want=modern ? "c:input|c:change:true|r:input|r:change:true|submit" : "";
    check(a!=NULL && fi_log_is(a,want) && !g.stream.active && os64_streq(a->way.url,"https://fixture.test/f.html"),
          fi_name(name,sizeof(name),modern ? "a frame's checkbox, radio button and submit control run their activation, and nothing navigates"
                                           : "a frame's checkbox, radio button and submit control run no activation"));
    if (!fi_log_is(a,want)) fi_report("controls",a);
    check(frames_record_count("submit control clicked in a frame")==1,
          fi_name(name,sizeof(name),"the submit control's click is on the record once"));
    frames_load_drop();
}

/* Sixteen boxes of `tag` along the page's foot, after FI_PARENT. */
static const char *fi_sixteen(const char *tag) {
    static char html[2048];
    size_t at=0;
    for (int i=0;i<16;i++)
        at+=(size_t)snprintf(html+at,sizeof(html)-at,
                             "<%s src=f%d.html style=\"left:%dpx;top:450px;width:20px;height:20px\"></%s>",
                             tag,i,10+30*i,tag);
    return html;
}

/* A move's cost: inside a frame nothing listens to, what it is on a page
 * with no frame: no allocation and no clock read. */
/* depth 0 is a page with no frame, 1 a frame, 2 a frame in a frame, the
 * pointer moving over the innermost; 3 a page with seventeen frames, the
 * pointer moving over an ordinary box of the page beside them, and 4 its
 * twin with no frame, the same page with a `div` where each frame is (the
 * parent's iframe rule given to them), which 3 is judged against.
 * YONDER_FRAMES_MOVE_NS=1 prints each move's host nanoseconds too. */
static void fi_cost(bool modern) {
    char name[240];
    unsigned reads[5];
    size_t allocations[5];
    double ns[5];
    for (int depth=0;depth<5;depth++) {
        int32_t x=depth==2 ? 134 : depth>=3 ? 600 : 150, y=depth==2 ? 74 : depth>=3 ? 300 : 80;
        if (depth==1) (void)fi_page("","https://fixture.test/f.html",FI_CHILD_HEAD,modern);
        else if (depth==3) {
            static char urls[16][48];    /* the fake answers keep the address */
            for (int i=0;i<16;i++) {
                snprintf(urls[i],sizeof(urls[i]),"https://fixture.test/f%d.html",i);
                fake_answer(NULL,urls[i],200,FI_HTML_TYPE,FI_CHILD_HEAD);
            }
            (void)fi_page(fi_sixteen("iframe"),"https://fixture.test/f.html",FI_CHILD_HEAD,modern);
            check(g.page.frames_count==17,fi_name(name,sizeof(name),"the move's page holds seventeen frames"));
        } else if (depth==4) {
            static char html[4096];
            snprintf(html,sizeof(html),FI_PARENT "<style>div[src]{position:absolute;left:100px;top:50px;width:200px;"
                     "height:100px;border:4px solid #000;padding:0}</style><div src=f.html></div>%s",fi_sixteen("div"));
            probe_modern_off=!modern;
            frames_load_page(html,"https://fixture.test/page",true);
            probe_modern_off=false;
            fi_settle();
            check(g.page.frames_count==0,fi_name(name,sizeof(name),"the move's twin holds no frame"));
        }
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
        fi_move(x,y,0);
        fi_move(x+1,y,0);
        check(depth==0 || depth>=3 ? s_nhover<=1 : s_nhover==depth+1,
              fi_name(name,sizeof(name),"the move's fixture holds the pointer at its depth"));
        size_t before=attempts;
        frames_micros_reads=0; micros_hook=frames_micros_count;
        for (int i=0;i<100;i++) fi_move(x+(i&7),y+(i&3),0);
        micros_hook=NULL;
        allocations[depth]=attempts-before;
        reads[depth]=frames_micros_reads;
        ns[depth]=0;
        if (getenv("YONDER_FRAMES_MOVE_NS")!=NULL) {
            /* The window's own move, without the harness's checks, timed
             * after a thousand untimed ones: the first moves after a load
             * meet its realms' first collections. */
            struct timespec t0,t1;
            for (int i=-1000;i<2000;i++) {
                if (i==0) clock_gettime(CLOCK_MONOTONIC,&t0);
                os64_gui_event_t ev={.type=OS64_GUI_EVENT_MOUSE_MOVE,.mouse={.x=x+(i&7),.y=y+(i&3)}};
                window_event(NULL,&ev);
                inputs_run();
            }
            clock_gettime(CLOCK_MONOTONIC,&t1);
            check(depth==0 || depth>=3 ? s_nhover<=1 : s_nhover==depth+1,
                  fi_name(name,sizeof(name),"the timed moves were at the fixture's depth"));
            ns[depth]=((t1.tv_sec-t0.tv_sec)*1e9+(t1.tv_nsec-t0.tv_nsec))/2000.0;
        }
        frames_load_drop();
    }
    /* What a page with no frame pays depends on what ran before it (the
     * full suite's earlier cases leave moves reading the clock), so a frame
     * is judged against it: no allocation, and not one clock read more. */
    bool same=allocations[0]==0;
    for (int depth=1;depth<5;depth++) same=same && allocations[depth]==0 && reads[depth]==reads[0];
    check(same,fi_name(name,sizeof(name),"a move inside a frame, a frame in a frame, or beside seventeen frames allocates nothing and reads the clock no more than on a page with none"));
    if (!same || getenv("YONDER_FRAMES_MOVE_NS")!=NULL)
        fprintf(stderr,"move cost (%s): allocations %zu/%zu/%zu/%zu/%zu, clock reads %u/%u/%u/%u/%u, "
                "%.0f/%.0f/%.0f/%.0f/%.0f ns (no frame/a frame/two deep/beside seventeen/their frameless twin)\n",
                modern ? "modern" : "classic",allocations[0],allocations[1],allocations[2],allocations[3],allocations[4],
                reads[0],reads[1],reads[2],reads[3],reads[4],ns[0],ns[1],ns[2],ns[3],ns[4]);
}
