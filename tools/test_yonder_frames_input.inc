/* INPUT REACHES A FRAME (IFRAME.md § Input, F.10; yonder's
 * frames_input.inc): the deep hit, at depth one and two and through a
 * transform; a frame's coordinates; a press, a release and a click heard in
 * the frame's document alone, same-origin and cross-origin; the hover chain
 * and the gesture; the focused document, its window events, activeElement
 * and hasFocus(); keys, and the scroll keys scrolling the frame and never
 * the page round it; a click in a scrolled frame; an
 * untouched frame admitted by a press its handler attributes name and never
 * by a move, nor when its sandbox refuses it scripts; a link, a form's
 * sender or a stand-in in a frame doing nothing but say so, and a frame's
 * checkbox and submit control under each input;
 * a frame's controls' widgets: their order and place, Tab and Shift+Tab
 * across a frame's edge and over a frame with none, in a frame inside a
 * frame, the events at the edge, a key, Enter at each kind of control and
 * reset in a frame, and
 * what they cost;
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
/* Attributes fi_page gives frame `a`'s element besides its id and src,
 * each with a space before it; "" for none. */
static const char *fi_frame_attrs="";
/* The parent: FI_PARENT, its frame `a` at `child_url` answered `child`,
 * then `body`, for the input `modern` names. */
static Page *fi_page(const char *body, const char *child_url, const char *child, bool modern) {
    static char html[4096];
    fake_answer(NULL,child_url,200,FI_HTML_TYPE,child);
    snprintf(html,sizeof(html),FI_PARENT "<iframe id=a%s src=%s></iframe>%s",fi_frame_attrs,child_url,body);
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
static void fi_click(int32_t x, int32_t y);
static FormWidget *fi_widget(const Page *p, const char *id);
/* A click at window point (x, y) as the window hands it to a control's
 * widget there: the Modern Web's through its pointer, the classic through
 * the window's dispatch, which gives it to a text field's ghost the page's
 * hit finds there, or else to the widget libui hits (or the view). */
static void fi_ui_click(int32_t x, int32_t y) {
    if (g.modern && scripts_live()) { fi_click(x,y); return; }
    g.root.bounds=g.view.bounds;
    for (int down=1;down>=0;down--) {
        os64_gui_event_t ev={.type=down ? OS64_GUI_EVENT_MOUSE_BUTTON_DOWN : OS64_GUI_EVENT_MOUSE_BUTTON_UP};
        ev.mouse.x=x; ev.mouse.y=y; ev.mouse.button=OS64_GUI_MOUSE_LEFT; ev.mouse.buttons=down ? 1 : 0;
        ui_dispatch(&ev);
        inputs_run();
    }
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
/* How many requests went out to an address starting `address`: what a
 * frame's link or form sent. One answered 204 leaves the frame showing what
 * it showed. */
static int fi_asked(const char *address) {
    int n=0;
    for (int i=0;i<nfake_requests;i++) n+=strncmp(fake_requests[i].url,address,strlen(address))==0;
    return n;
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
        Page *a=fi_page("<input id=p style=position:absolute;left:400px;top:20px>"
                        "<script>document.getElementById('a').onclick=e=>{L('E');e.preventDefault()}</script>",
                        "https://fixture.test/f.html",FI_CHILD_HEAD "<input id=f>",modern);
        fi_click(150,80);
        check(a==NULL && g.page.first_child==NULL && fi_out_is("E") && !g.stream.active,
              fi_name(name,sizeof(name),"frames off: the click at a frame is its stand-in's, as it was"));
        check(g.nfw==1 && g.fw[0]->page==&g.page && g.page.frames_with_controls==0,
              fi_name(name,sizeof(name),"frames off: the page's controls are the root's alone, as they were"));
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
static void fi_user_activation(bool modern);
static void fi_going(bool modern);
static void fi_removed_in_task(bool modern);
static void fi_focus_rule(bool modern);
static void fi_release_lost(bool modern);
static void fi_gesture_end(bool modern);
static void fi_controls(bool modern);
static void fi_widgets(bool modern);
static void fi_widget_forms(bool modern);
static void fi_enter(bool modern);
static void fi_widget_cost(bool modern);
static void fi_still(bool modern);
static void fi_span_button(bool modern);
static void fi_scriptless(bool modern);
static void fi_late_change(bool modern);
static void fi_commit_going(bool modern);
static void fi_press_in_focused(bool modern);
static void fi_fieldset_press(bool modern);
static void fi_script_takes(bool modern);
static void fi_script_blur_takes_nothing(bool modern);
static void fi_tab_admits(bool modern);
static void fi_door_gesture(bool modern);
static void fi_validate(bool modern);
static void fi_form_door(bool modern);
static void fi_sandbox_forms(bool modern);
static void fi_sandbox_no_form(bool modern);
static void fi_reset_no_form(bool modern);
static void fi_bars(bool modern);
static void fi_chain(bool modern);
static void fi_drag(bool modern);
static void fi_forms_cost(bool modern);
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
    fi_user_activation(modern);
    fi_going(modern);
    fi_removed_in_task(modern);
    fi_focus_rule(modern);
    fi_release_lost(modern);
    fi_gesture_end(modern);
    fi_controls(modern);
    fi_widgets(modern);
    fi_widget_forms(modern);
    fi_enter(modern);
    fi_widget_cost(modern);
    fi_still(modern);
    fi_span_button(modern);
    fi_scriptless(modern);
    fi_late_change(modern);
    fi_commit_going(modern);
    fi_press_in_focused(modern);
    fi_fieldset_press(modern);
    fi_script_takes(modern);
    fi_script_blur_takes_nothing(modern);
    fi_tab_admits(modern);
    fi_door_gesture(modern);
    fi_validate(modern);
    fi_form_door(modern);
    fi_sandbox_forms(modern);
    fi_sandbox_no_form(modern);
    fi_reset_no_form(modern);
    fi_bars(modern);
    fi_chain(modern);
    fi_drag(modern);
    fi_forms_cost(modern);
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

    if (modern) {
        /* A frame's document is entered and left as a page's is: from and
         * to nothing, the document too (kit frames-f3/click
         * CLICK2_STATE.md §§ B1, B2, B12). */
        child=FI_CHILD_HEAD "<script>for(const t of ['pointerenter','mouseenter','pointerleave','mouseleave'])"
            "document.addEventListener(t,e=>{if(e.target===document)L(t+':doc')},true)</script>";
        a=fi_page("","https://fixture.test/f.html",child,modern);
        fi_move(50,20,0);
        fi_move(150,80,0);
        fi_move(160,85,0);
        fi_move(500,400,0);
        check(fi_log_is(a,"pointerenter:doc|mouseenter:doc|pointerleave:doc|mouseleave:doc"),
              fi_name(name,sizeof(name),"a frame's document is entered from nothing and left for nothing"));
        if (!fi_log_is(a,"pointerenter:doc|mouseenter:doc|pointerleave:doc|mouseleave:doc")) fi_report("frame document",a);
        frames_load_drop();
    }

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
 * admits it, a move never does, and a press in one whose sandbox refuses
 * it scripts does not. */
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
    /* One whose sandbox refuses it scripts runs no handler attribute, so a
     * press admits nothing there, whatever its attributes name. */
    fi_frame_attrs=" sandbox=allow-same-origin";
    a=fi_page("","https://fixture.test/f.html",
              "<style>html,body{margin:0}#t{height:100px}</style>"
              "<div id=t onclick=\"this.textContent='clicked'\">t</div>",modern);
    fi_frame_attrs="";
    fi_click(150,80);
    check(a!=NULL && a->tree!=NULL && (a->sandbox&WAY_SANDBOX_SCRIPTS) && a->frame_host==NULL &&
          os64_streq(frames_text_in(a,"t"),"t"),
          fi_name(name,sizeof(name),"a press admits no frame whose sandbox refuses it scripts, and nothing runs"));
    frames_load_drop();
}

/* A frame's link and form take the frame alone to their address (each a
 * request of its own; test_yonder_followed.inc is the whole of it); its
 * stand-in does nothing but say so on the root's
 * record; the frame element's border opens nothing; a stand-in at the top
 * still opens its source, and a frame refused after its Page was made is
 * no stand-in. */
static void fi_doors(bool modern) {
    char name[240];
    fake_answer(NULL,"https://fixture.test/stay.html",204,"","");
    fake_answer(NULL,"https://fixture.test/send.html?",200,FI_HTML_TYPE,"<p>sent</p>");
    Page *a=fi_page("","https://fixture.test/f.html",
                    "<style>html,body{margin:0}a{display:block;height:50px}</style><a id=l href=stay.html>go</a>"
                    "<form action=send.html><input type=submit value=send style=display:block;width:200px;height:50px></form>",
                    modern);
    fi_click(150,70);
    fi_settle();
    check(a!=NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          os64_streq(a->way.url,"https://fixture.test/f.html") && fi_asked("https://fixture.test/stay.html")==1,
          fi_name(name,sizeof(name),"a link in a frame is asked for once, and a 204 leaves the frame as it is"));
    fi_click(150,70);
    fi_settle();
    check(fi_asked("https://fixture.test/stay.html")==2,
          fi_name(name,sizeof(name),"a link in a frame a 204 left is followed again"));
    fi_click(150,130);
    fi_settle();
    check(a!=NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          os64_streq(a->way.url,"https://fixture.test/send.html?"),
          fi_name(name,sizeof(name),"a form's sender in a frame takes the frame to the answer, and not the window"));
    frames_load_drop();

    /* A stand-in in a frame (a frameset's frame, which has no Page) is a
     * link in a frame: nothing opens, and the record says so. */
    a=fi_page("","https://fixture.test/f.html","<frameset><frame id=s src=x.html></frameset>",modern);
    fi_click(134,74);
    check(a!=NULL && a->first_child==NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          frames_record_count("stand-in clicked in a frame")==1,
          fi_name(name,sizeof(name),"a stand-in in a frame opens nothing, and says so once"));
    frames_load_drop();

    /* The click's own listener takes the frame out of the page: the click
     * has no default action left to have, so nothing is said of it. */
    a=fi_page("","https://fixture.test/f.html",
              "<head><script>addEventListener('click',function(){parent.L('gone');"
              "parent.document.getElementById('a').remove()})</script></head><frameset><frame id=s src=x.html></frameset>",
              modern);
    fi_click(134,74);
    check(a!=NULL && fi_out_is("gone") && !g.stream.active && frames_record_count("stand-in clicked in a frame")==0,
          fi_name(name,sizeof(name),"a stand-in's click in a frame its listener removes is not recorded"));
    if (!fi_out_is("gone")) fi_report("stand-in in a removed frame",a);
    fi_settle();
    frames_load_drop();

    /* The click's listener makes its target a link: the link the document
     * holds once the listeners have run is the one followed. Following it is
     * the frame's model's work with the classic input alone: the Modern
     * Web's DOM follows its own links. */
    if (!modern) {
        a=fi_page("","https://fixture.test/f.html",
                  "<style>html,body{margin:0}a{display:block;height:50px}</style><a id=l>go</a><script>"
                  "document.getElementById('l').addEventListener('click',function(e){e.target.href='made.html'})</script>",
                  modern);
        fake_answer(NULL,"https://fixture.test/made.html",204,"","");
        fi_click(150,70);
        fi_settle();
        check(a!=NULL && !g.stream.active && fi_asked("https://fixture.test/made.html")==1,
              fi_name(name,sizeof(name),"an address a link in a frame is given by its click's own listener is asked for once"));
        frames_load_drop();
    }

    /* A stand-in at the top, frames on (a frameset's frame): its click
     * opens its source, as with frames off. */
    probe_modern_off=!modern;
    frames_load_page("<frameset><frame id=s src=x.html></frameset>","https://fixture.test/page",true);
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
    fake_answer(NULL,"https://fixture.test/next.html",200,FI_HTML_TYPE,"<p>next</p>");
    check(a!=NULL && a->frame_host!=NULL,fi_name(name,sizeof(name),"a frame with a listener has a host"));
    fi_click(150,70);
    fi_settle();
    check(a!=NULL && !g.stream.active && os64_streq(g.page.way.url,"https://fixture.test/page") &&
          os64_streq(a->way.url,"https://fixture.test/next.html") && fi_asked("https://fixture.test/next.html")==1,
          fi_name(name,sizeof(name),"a link in a frame with a host takes the frame to its address, and not the window"));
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

/* The activation notification and consumption across a page's windows,
 * as Chrome 159 has them (kit frames-f3/click CLICK3_STATE.md, the rows
 * each check names): the top, two same-origin frames, a cross-origin one
 * and two sandboxed ones from one address, each with a script so each has
 * a host from its load; then a same-origin frame with no script beside
 * one with a script. */
#define FI_UA_CHILD "<style>html,body{margin:0}</style><div id=t style=height:50px>t</div><script>0</script>"
#define FI_UA_FRAME(id, extra, src, left) "<iframe id=" id extra " src=" src \
    " style=left:" left "px;top:300px;width:100px;height:50px;border:0></iframe>"
static const char *const kUaFrames[] = {"same", "same2", "cross", "sb1", "sb2"};
static bool fi_out_ends(const char *tail);
static bool s_ua_loaded;
static void fi_ua_page(void) {
    if (s_ua_loaded) frames_load_drop();
    s_ua_loaded=true;
    fake_answer(NULL,"https://fixture.test/ua.html",200,FI_HTML_TYPE,FI_UA_CHILD);
    fake_answer(NULL,"https://other.test/ua.html",200,FI_HTML_TYPE,FI_UA_CHILD);
    frames_load_page(FI_PARENT FI_UA_FRAME("same","","ua.html","0") FI_UA_FRAME("same2","","ua.html","120")
                     FI_UA_FRAME("cross","","https://other.test/ua.html","240")
                     FI_UA_FRAME("sb1"," sandbox=allow-scripts","ua.html","360")
                     FI_UA_FRAME("sb2"," sandbox=allow-scripts","ua.html","480"),
                     "https://fixture.test/page",true);
    fi_settle();
}
/* Each window's activation, top first then kUaFrames: A transient, H
 * sticky, `-` for neither; `??` for a frame with no host. */
static const char *fi_ua_state(void) {
    static char out[64];
    size_t n=0;
    for (int i=-1;i<5;i++) {
        const Page *p=i<0 ? &g.page : frames_of(&g.page,kUaFrames[i]);
        yonder_scripts_t *h=p!=NULL ? page_host(p) : NULL;
        n+=(size_t)snprintf(out+n,sizeof(out)-n,"%s%s",i<0 ? "" : " ",
                            h==NULL ? "??" : yonder_scripts_activation_transient(h) ?
                            (yonder_scripts_activated(h) ? "AH" : "A-") : (yonder_scripts_activated(h) ? "-H" : "--"));
    }
    return out;
}
/* A key pressed at frame `id`'s block, as its input reaches the frame. */
static void fi_ua_key(const char *id, const char *key) {
    Page *p=frames_of(&g.page,id);
    os64_dom_event_t ev={.type="keydown",.bubbles=true,.cancelable=true,.kind=OS64_DOM_EVENT_KEY,.key=key};
    os64_js_outcome_t out;
    bool prevented=false;
    if (p!=NULL && p->frame_host!=NULL)
        (void)yonder_frame_input_fire(p->frame_host,probe_id_in(p->way.doc,"t"),&ev,&prevented,&out);
}
static void fi_ua_check(const char *want, const char *what) {
    char name[240];
    const char *got=fi_ua_state();
    check(os64_streq(got,want),fi_name(name,sizeof(name),what));
    if (!os64_streq(got,want)) fprintf(stderr,"%s: [%s], want [%s]\n",what,got,want);
}
static void fi_user_activation(bool modern) {
    char name[240];
    if (!modern) return;
    fi_ua_page();
    fi_ua_check("-- -- -- -- -- --","userActivation: nobody has touched the page (U1)");
    check(frames_js("L(navigator.userActivation.isActive+' '+navigator.userActivation.hasBeenActive+' '+"
                    "document.getElementById('same').contentWindow.navigator.userActivation.hasBeenActive)") &&
          fi_out_is("false false false"),
          fi_name(name,sizeof(name),"userActivation: the top and a frame read false before any input"));
    fi_click(50,325);
    fi_ua_check("AH AH AH -- -- --","userActivation: a press in a same-origin frame reaches it, the top and its "
                "same-origin sibling (U5)");
    check(frames_js("var u=document.getElementById('same2').contentWindow.navigator.userActivation;"
                    "L(navigator.userActivation.isActive+' '+u.isActive+' '+u.hasBeenActive)") &&
          fi_out_ends("true true true"),
          fi_name(name,sizeof(name),"userActivation: the windows' own objects read what their hosts hold"));
    check(yonder_scripts_activation_consume(page_host(frames_of(&g.page,"same2")),(int64_t)yonder_now_us()),
          fi_name(name,sizeof(name),"userActivation: a frame uses its activation up"));
    fi_ua_check("-H -H -H -- -- --","userActivation: using it up clears every window's transient activation (U10)");
    check(!yonder_scripts_activation_consume(g.page.scripts,(int64_t)yonder_now_us()),
          fi_name(name,sizeof(name),"userActivation: the top has none left to use"));

    fi_ua_page();
    fi_click(290,325);
    fi_ua_check("AH -- -- AH -- --","userActivation: a press in a cross-origin frame reaches it and the top (U6)");
    fi_ua_page();
    fi_click(700,100);
    fi_ua_check("AH AH AH -- -- --","userActivation: a press in the top reaches its same-origin frames (U7)");
    fi_ua_page();
    fi_click(410,325);
    fi_ua_check("AH -- -- -- AH --","userActivation: a press in a sandboxed frame reaches it and the top, not its "
                "sandboxed sibling from the same address (U13)");
    (void)yonder_scripts_activation_consume(g.page.scripts,(int64_t)yonder_now_us());
    fi_click(700,100);
    fi_ua_check("AH AH AH -- -H --","userActivation: a press in the top reaches no sandboxed frame (U13)");

    /* U3: which keys. */
    fi_ua_page();
    const char *const nots[]={"Shift","Control","Alt","AltGraph","Meta","CapsLock","Escape"};
    for (size_t i=0;i<sizeof nots/sizeof nots[0];i++)
        fi_ua_key("same",nots[i]);
    fi_ua_check("-- -- -- -- -- --","userActivation: Escape and a modifier pressed alone activate nothing (U3)");
    fi_ua_key("same","c");
    fi_ua_check("AH AH AH -- -- --","userActivation: a key in a frame notifies as a press does (U3, U8)");
    fi_ua_page();
    fi_ua_key("cross","Tab");
    fi_ua_check("AH -- -- AH -- --","userActivation: Tab is an activating key (U3)");

    /* U5 for a frame no script hears: no door dispatches its press, and its
     * same-origin sibling and the top are notified all the same. */
    frames_load_drop();
    fake_answer(NULL,"https://fixture.test/ua.html",200,FI_HTML_TYPE,FI_UA_CHILD);
    fake_answer(NULL,"https://fixture.test/bare.html",200,FI_HTML_TYPE,
                "<style>html,body{margin:0}</style><div id=t style=height:50px>t</div>");
    frames_load_page(FI_PARENT FI_UA_FRAME("same","","ua.html","0") FI_UA_FRAME("bare","","bare.html","120"),
                     "https://fixture.test/page",true);
    fi_settle();
    fi_click(170,325);
    {
        Page *bare=frames_of(&g.page,"bare"), *same=frames_of(&g.page,"same");
        check(bare!=NULL && bare->frame_host==NULL && same!=NULL && page_host(same)!=NULL &&
              yonder_scripts_activation_transient(page_host(same)) && yonder_scripts_activated(page_host(same)) &&
              yonder_scripts_activation_transient(g.page.scripts),
              fi_name(name,sizeof(name),"userActivation: a press in a frame with no script reaches its same-origin "
                      "sibling and the top (U5)"));
    }
    /* A frame no script has touched whose one handler is a keyup's: the
     * press admits nothing, and the key let go in it, which activates
     * nothing itself, gives it its host. The host is for the document the
     * person pressed, so its activation is that press. */
    frames_load_drop();
    {
        Page *a=fi_page("","https://fixture.test/f.html","<style>html,body{margin:0}#t{height:100px}</style>"
                        "<body onkeyup=\"var u=navigator.userActivation;"
                        "document.getElementById('t').textContent=u.isActive+' '+u.hasBeenActive\"><div id=t>t</div>",modern);
        fi_click(150,80);
        check(a!=NULL && a->frame_host==NULL && a->touched && focus_page()==a,
              fi_name(name,sizeof(name),"userActivation: a press in a frame that hears only keyup gives it no host"));
        os64_gui_event_t up={.type=OS64_GUI_EVENT_KEY_UP,.key={.ascii='x'}};
        window_event(NULL,&up);
        inputs_run();
        check(a!=NULL && a->frame_host!=NULL && os64_streq(frames_text_in(a,"t"),"true true"),
              fi_name(name,sizeof(name),"userActivation: a host made for a frame already pressed reads the press"));
        if (a!=NULL && !os64_streq(frames_text_in(a,"t"),"true true"))
            fprintf(stderr,"a host made for a pressed frame: [%s]\n",frames_text_in(a,"t"));
    }
    s_ua_loaded=true;

    /* U14: a removed frame's kept object reads false. */
    fi_ua_page();
    fi_click(50,325);
    check(frames_js("var f=document.getElementById('same');window.k=f.contentWindow.navigator.userActivation;f.remove()"),
          fi_name(name,sizeof(name),"userActivation: the top keeps a frame's object and removes the frame"));
    fi_settle();
    (void)yonder_scripts_activation_consume(g.page.scripts,(int64_t)yonder_now_us());
    fi_click(700,100);
    check(frames_js("L(k.isActive+' '+k.hasBeenActive)") && fi_out_ends("false false"),
          fi_name(name,sizeof(name),"userActivation: a removed frame's kept object reads false (U14)"));
    frames_load_drop();
    s_ua_loaded=false;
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

    /* The focused frame removed with an input queued for it, and nothing
     * else run before the walk marks it going: the mark itself lets the
     * focus go (input_going), with no key or press between to move it, and
     * the queued input is passed over. */
    a=fi_page("","https://fixture.test/f.html",FI_CHILD_PLACES,modern);
    fi_click(150,80);
    static char before[512];
    snprintf(before,sizeof(before),"%s",a!=NULL ? frames_text_in(a,"log") : "");
    check(a!=NULL && s_focus_page==a && frames_js("document.getElementById('a').remove()"),
          fi_name(name,sizeof(name),"the focused frame is removed"));
    if (a!=NULL) {
        HitLevel at={a,NULL,46,26,46,26};
        input_queue_in(a,IN_MOUSEDOWN,page_doc(a)->body,NULL,150,80,&at,0);
        frames_match(&g.page,page_doc(&g.page));
    }
    check(a!=NULL && a->frame_going && g.page.first_child==a && s_focus_page==NULL && s_focus_want!=a,
          fi_name(name,sizeof(name),"marked going with an input queued, not yet freed, it holds the focus no more"));
    if (a!=NULL) inputs_run();
    check(a!=NULL && fi_log_is(a,before),
          fi_name(name,sizeof(name),"and the input queued for it is passed over"));
    if (a!=NULL && !fi_log_is(a,before)) fi_report("queued focused going",a);
    frames_load_drop();

    /* The controls of a frame marked going, and of the scriptless frame
     * inside it, which is not marked itself: their widgets go at the mark,
     * so none holds a place in Tab's order until the frame is freed, and
     * the widgets built again meanwhile are the parent's alone. So are the
     * widgets built before the mark, the frame's element already out of the
     * page: the frame inside is gone with the one round it. */
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,"<input id=gi>");
    a=fi_page("<input id=pi>","https://fixture.test/f.html",
              "<script>var hosted=1</script><input id=ai><iframe id=g src=/g.html></iframe>",modern);
    fi_settle();
    Page *in=a!=NULL ? frames_of(a,"g") : NULL;
    check(fi_widget(&g.page,"pi")!=NULL && fi_widget(a,"ai")!=NULL && in!=NULL && in->frame_host==NULL &&
          fi_widget(in,"gi")!=NULL && frames_js("document.getElementById('a').remove()"),
          fi_name(name,sizeof(name),"a frame with a control, and a control in a frame inside it, is removed"));
    forms_build();
    check(a!=NULL && !a->frame_going && g.nfw==1 && fi_widget(&g.page,"pi")!=NULL,
          fi_name(name,sizeof(name),"not yet marked going, the widgets built are the parent's alone"));
    if (g.nfw!=1) fprintf(stderr,"widgets with a removed frame: %d\n",(int)g.nfw);
    frames_match(&g.page,page_doc(&g.page));
    check(a!=NULL && a->frame_going && g.page.first_child==a && in!=NULL && !in->frame_going && g.nfw==1 &&
          fi_widget(&g.page,"pi")!=NULL,
          fi_name(name,sizeof(name),"marked going, not yet freed, its controls and its frame's have no widget"));
    forms_build();
    check(g.nfw==1 && fi_widget(&g.page,"pi")!=NULL,
          fi_name(name,sizeof(name),"and the widgets built again before it is freed are the parent's alone"));
    fi_settle();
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
 * Modern Web's input the frame's binding runs the click's activation, with
 * the classic input the control's widget does (the checkedness changes,
 * input and change fire, submit fires); the form is sent once either way
 * (answered 204, so the frame stays). */
static void fi_controls(bool modern) {
    char name[240];
    fake_answer(NULL,"https://fixture.test/send.html?",204,"","");
    Page *a=fi_page("","https://fixture.test/f.html",
                    "<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0}</style>"
                    "<input type=checkbox id=c><input type=radio id=r name=n>"
                    "<form action=send.html onsubmit=\"L('submit')\"><input type=submit id=s value=send></form><p id=log></p>"
                    "<script>function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
                    "for(const id of ['c','r']){const e=document.getElementById(id);"
                    "e.addEventListener('click',()=>L(id+':click:'+e.checked));"
                    "e.addEventListener('input',()=>L(id+':input'));e.addEventListener('change',()=>L(id+':change:'+e.checked))}</script>",
                    modern);
    fi_ui_click(150,60);
    fi_ui_click(150,85);
    fi_ui_click(150,110);
    fi_settle();
    const char *want="c:click:true|c:input|c:change:true|r:click:true|r:input|r:change:true|submit";
    check(a!=NULL && fi_log_is(a,want) && !g.stream.active && os64_streq(a->way.url,"https://fixture.test/f.html"),
          fi_name(name,sizeof(name),"a frame's checkbox, radio button and submit control run their activation, and the window stays"));
    if (!fi_log_is(a,want)) fi_report("controls",a);
    check(fi_asked("https://fixture.test/send.html")==1,
          fi_name(name,sizeof(name),"the submit control's click sends its form once"));
    frames_load_drop();
}

/* A FRAME'S CONTROLS' WIDGETS (IFRAME.md § Input, F.10.2; yonder.c's
 * forms_run, frame_controls_place, focus_follow, frame_input_run). */

/* W(ids): the log (L, the root's `out` or a child's `log`) says each focus
 * and blur of the controls `ids`, with its relatedTarget's id or '-', and
 * its window's own as w:focus and w:blur. */
#define FI_W "<script>function W(ids){addEventListener('focus',e=>{if(e.target===window)L('w:focus')});" \
    "addEventListener('blur',e=>{if(e.target===window)L('w:blur')});" \
    "for(const id of ids){const e=document.getElementById(id),r=x=>x.relatedTarget?x.relatedTarget.id:'-';" \
    "e.addEventListener('focus',x=>L(id+':focus:'+r(x)));e.addEventListener('blur',x=>L(id+':blur:'+r(x)))}}</script>"
/* A child's log and W, and its inputs as 100 by 25 blocks from its top. */
#define FI_W_CHILD "<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0;padding:0}</style>" \
    "<script>function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}</script>" FI_W
/* The parent's controls p1 (before the frame), p2 and p3 (after it, a frame
 * `e` with no controls between them), 100 by 20 at 400 across. */
#define FI_W_BEFORE "<style>body>input{position:absolute;left:400px;width:100px;height:20px;margin:0}</style>" FI_W \
    "<input id=p1 style=top:20px>"
#define FI_W_AFTER "<input id=p2 style=top:60px><iframe id=e src=e.html style=top:300px></iframe>" \
    "<input id=p3 style=top:100px><script>W(['p1','p2','p3'])</script>"

/* The parent FI_PARENT at `url`, `before`, its frame `a` at `child_url`
 * answered `child`, then `after`, for the input `modern` names; the frame
 * `e` answered a document with no control. fi_page_around's parent is at
 * https://fixture.test/page. */
/* Whether fi_page_around_at's parent is a standards-mode page: the
 * fixture's pages are quirks-mode, whose restyles are never kept. */
static bool fi_standards;
static Page *fi_page_around_at(const char *url, const char *before, const char *after, const char *child_url,
                               const char *child, bool modern) {
    static char html[8192];
    fake_answer(NULL,child_url,200,FI_HTML_TYPE,child);
    fake_answer(NULL,"https://fixture.test/e.html",200,FI_HTML_TYPE,"<p>nothing to press</p>");
    snprintf(html,sizeof(html),"%s" FI_PARENT "%s<iframe id=a src=%s></iframe>%s",fi_standards ? "<!doctype html>" : "",
             before,child_url,after);
    probe_modern_off=!modern;
    frames_load_page(html,url,true);
    probe_modern_off=false;
    fi_settle();
    fi_settle();
    return frames_of(&g.page,"a");
}
static Page *fi_page_around(const char *before, const char *after, const char *child_url, const char *child,
                            bool modern) {
    return fi_page_around_at("https://fixture.test/page",before,after,child_url,child,modern);
}
/* The widget of the control `id` of `p`'s document, NULL for none. */
static FormWidget *fi_widget(const Page *p, const char *id) {
    const os64_html_node_t *n=p!=NULL ? probe_id_in(page_doc(p),id) : NULL;
    FormWidget *fw=n!=NULL ? form_widget_of(n) : NULL;
    return fw!=NULL && fw->page==p ? fw : NULL;
}
/* Whether the control `id` of `p`'s document has the focus, by its widget. */
static bool fi_focused(const Page *p, const char *id) {
    FormWidget *fw=fi_widget(p,id);
    return fw!=NULL && g.ui.focus==fw->w;
}
/* Whether the widget list holds exactly `ids` (each `page:id`, `r` the
 * root, `a` frame a, `g` its frame g), in that order. */
static bool fi_widgets_are(Page *a, Page *gf, const char *const *ids, int n) {
    if (g.nfw!=n) return false;
    for (int i=0;i<n;i++) {
        Page *p=ids[i][0]=='r' ? &g.page : ids[i][0]=='a' ? a : gf;
        if (p==NULL || g.fw[i]!=fi_widget(p,ids[i]+2)) return false;
    }
    return true;
}
/* Tab, Shift+Tab with `shift`, as the window hands it. */
static void fi_tab(bool shift) {
    g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; g.running=true;
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='\t',.modifiers=shift ? OS64_GUI_MOD_SHIFT : 0}};
    window_event(NULL,&ev);
    inputs_run();
    ev.type=OS64_GUI_EVENT_KEY_UP;
    window_event(NULL,&ev);
    inputs_run();
}
/* Tab, the focus's inputs it queues (focus_follow) read before they run:
 * whether they are, in order, `kinds` of the Pages `pages`, every
 * relatedTarget none. The window's own steps for a key (key_event, then
 * libui), which window_event follows with the inputs' run. */
static bool fi_tab_queues(const InputKind *kinds, Page *const *pages, int n) {
    g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; g.running=true;
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='\t'}};
    if (!key_event(&ev)) os64_ui_dispatch(&g.ui,&ev);
    focus_follow();
    bool same=g.ninputs==n;
    if (!same) fprintf(stderr,"tab queued %d inputs, %d wanted\n",(int)g.ninputs,n);
    for (int i=0;same && i<n;i++)
        same=g.inputs[i].kind==kinds[i] && g.inputs[i].page==pages[i] && g.inputs[i].related==NULL;
    if (!same)
        for (int i=0;i<g.ninputs;i++)
            fprintf(stderr,"queued %d: kind %d page %s related %p\n",i,(int)g.inputs[i].kind,
                    g.inputs[i].page==&g.page ? "root" : "frame",(const void *)g.inputs[i].related);
    inputs_run();
    ev.type=OS64_GUI_EVENT_KEY_UP;
    window_event(NULL,&ev);
    inputs_run();
    return same;
}

/* A frame's controls have widgets of their own, in Tab's order at their
 * frame's place: built at its layout and placed where its document shows
 * them; the focus crosses into and out of a frame by Tab and Shift+Tab, a
 * frame with no controls passed over, in a frame inside a frame too, with
 * other browsers' events at the boundary (Chrome's capture: the control's
 * blur, the window blur of the document left, the window focus of the one
 * reached, the control's focus, no relatedTarget across two documents);
 * keys typed are the frame's field's; the frame going while its field has
 * the focus leaves no widget and the focus on the view, from its mark
 * when its host takes turns to depart. */
static void fi_widgets(bool modern) {
    char name[240];
    Page *a=fi_page_around(FI_W_BEFORE,FI_W_AFTER,"https://fixture.test/f.html",
                           FI_W_CHILD "<form onsubmit=\"L('submit')\"><input id=f1></form><input id=f2><p id=log></p>"
                           "<script>W(['f1','f2']);const f1=document.getElementById('f1');"
                           "f1.addEventListener('input',()=>L('f1:input:'+f1.value))</script>",modern);
    static const char *const order[]={"r:p1","a:f1","a:f2","r:p2","r:p3"};
    FormWidget *f1=fi_widget(a,"f1");
    check(a!=NULL && fi_widgets_are(a,NULL,order,5) && g.page.frames_with_controls==1 && a->form_controls==2,
          fi_name(name,sizeof(name),"a frame's controls have widgets, spliced in at their iframe's place, a frame with none adding nothing"));
    /* A text field's widget is a ghost (FORMS_PAINT.md § 3): placed at its
     * box, clipped to nothing; the frame's walk paints it, cut to the
     * frame's view (forms_paint_cases). */
    check(f1!=NULL && !f1->w->hidden && f1->w->bounds.x==104 && f1->w->bounds.y==54 && f1->w->bounds.w==100 &&
          f1->w->bounds.h==25 && f1->w->clipped && f1->w->clip.w==0 && f1->w->clip.h==0,
          fi_name(name,sizeof(name),"a frame's text field's widget is a ghost at the box its document shows"));
    if (f1!=NULL && (f1->w->hidden || f1->w->bounds.y!=54 || f1->w->clip.h!=0))
        fprintf(stderr,"f1 at %d,%d %dx%d clip %d,%d %dx%d%s\n",f1->w->bounds.x,f1->w->bounds.y,f1->w->bounds.w,
                f1->w->bounds.h,f1->w->clip.x,f1->w->clip.y,f1->w->clip.w,f1->w->clip.h,f1->w->hidden ? " hidden" : "");
    /* p1 focused, then Tab into the frame: the order at the boundary. */
    fi_ui_click(410,25);
    check(fi_focused(&g.page,"p1") && fi_out_is("p1:focus:-"),
          fi_name(name,sizeof(name),"the parent's control before the frame takes the focus"));
    static const InputKind into[]={IN_BLUR,IN_WBLUR,IN_WFOCUS,IN_FOCUS};
    Page *into_pages[]={&g.page,&g.page,a,a};
    check(fi_tab_queues(into,into_pages,4),
          fi_name(name,sizeof(name),"Tab into a frame: the control's blur, the parent's window blur, the frame's window focus, its control's focus, none naming the other"));
    check(f1!=NULL && g.ui.focus==f1->w && fi_out_is("p1:focus:-|p1:blur:-|w:blur") && fi_log_is(a,"w:focus|f1:focus:-") &&
          s_focus_page==a && g.focus_doc==page_doc(a),
          fi_name(name,sizeof(name),"Tab from the parent's control reaches the frame's first, each document hearing its own"));
    fi_key('x');
    check(f1!=NULL && os64_streq(f1->text,"x") && fi_log_ends(a,"f1:input:x") && fi_out_is("p1:focus:-|p1:blur:-|w:blur"),
          fi_name(name,sizeof(name),"a key typed in a frame's field is the field's, its input event the frame's"));
    fi_tab(false);
    /* The classic DOM has no relatedTarget: there every one says '-'. */
    check(fi_log_ends(a,modern ? "f1:blur:f2|f2:focus:f1" : "f1:blur:-|f2:focus:-"),
          fi_name(name,sizeof(name),"Tab inside a frame moves between its controls, each naming the other"));
    static const InputKind out_of[]={IN_BLUR,IN_WBLUR,IN_WFOCUS,IN_FOCUS};
    Page *out_pages[]={a,a,&g.page,&g.page};
    check(fi_tab_queues(out_of,out_pages,4),
          fi_name(name,sizeof(name),"Tab out of a frame's last control: its blur, the frame's window blur, the parent's window focus, the parent's control's focus"));
    check(fi_focused(&g.page,"p2") && fi_log_ends(a,"f2:blur:-|w:blur") &&
          fi_out_ends("w:blur|w:focus|p2:focus:-") && s_focus_page==NULL,
          fi_name(name,sizeof(name),"Tab out of a frame's last control reaches the parent's next control after the iframe"));
    fi_tab(false);
    check(fi_focused(&g.page,"p3") && fi_out_ends(modern ? "p2:blur:p3|p3:focus:p2" : "p2:blur:-|p3:focus:-"),
          fi_name(name,sizeof(name),"Tab passes over a frame with no controls"));
    fi_tab(true);
    fi_tab(true);
    check(fi_focused(a,"f2") && fi_log_ends(a,"w:focus|f2:focus:-") && fi_out_ends("p2:blur:-|w:blur"),
          fi_name(name,sizeof(name),"Shift+Tab from the parent's control after a frame reaches the frame's last control"));
    fi_tab(true);
    fi_tab(true);
    check(fi_focused(&g.page,"p1") && fi_log_ends(a,"f1:blur:-|w:blur") && fi_out_ends("w:focus|p1:focus:-"),
          fi_name(name,sizeof(name),"Shift+Tab from a frame's first control reaches the parent's control before the iframe"));
    /* A press on a frame's field focuses it, as on the root's: f2 is 25
     * tall at 95, below f1's form and its margin. */
    fi_ui_click(110,100);
    check(fi_focused(a,"f2") && s_focus_page==a && fi_log_ends(a,"w:focus|f2:focus:-"),
          fi_name(name,sizeof(name),"a press on a frame's field gives its widget the focus and the frame's document the focus"));
    if (!fi_focused(a,"f2")) fi_report("press a frame's field",a);
    /* The frame goes with its field focused: no widget of it is left, the
     * focus is the view's, and nothing it held is read again. */
    check(frames_js("document.getElementById('a').remove()"),fi_name(name,sizeof(name),"the focused frame is removed"));
    frames_scripts_settle();
    check(g.nfw==3,fi_name(name,sizeof(name),"a removed frame's widgets are gone after the frames' turn that marks it going"));
    fi_settle();
    static const char *const left[]={"r:p1","r:p2","r:p3"};
    check(fi_widgets_are(a,NULL,left,3) && g.ui.focus==&g.view && g.focus_node==NULL && g.page.frames_with_controls==0,
          fi_name(name,sizeof(name),"a frame going with its field focused leaves no widget of it, and the focus on the view"));
    if (!fi_widgets_are(a,NULL,left,3) || g.ui.focus!=&g.view || g.focus_node!=NULL || g.page.frames_with_controls!=0)
        fprintf(stderr,"after the going: %d widgets, focus %s, focus node %s, %d frames with controls, %d frames\n",
                (int)g.nfw,g.ui.focus==&g.view ? "view" : g.ui.focus==NULL ? "none" :
                page_widget_node(g.ui.focus)!=NULL ? "a control" : "other",g.focus_node!=NULL ? "held" : "none",
                (int)g.page.frames_with_controls,(int)g.page.frames_count);
    fi_key('y');
    fi_tab(false);
    frames_load_drop();

    /* A FRAME GOING WHOSE HOST CANNOT DEPART YET (its binding's finish
     * refused, as a runtime not yet quiet refuses it): the Page stays,
     * going, for turns. From its mark its widgets are gone and the focus
     * its field held is the parent's; Tab from the parent never lands in
     * it, and a key typed goes to the parent's field. Then the host
     * departs, the Page is freed, and nothing of it is left. */
    a=fi_page_around(FI_W_BEFORE,FI_W_AFTER,"https://fixture.test/f.html",
                     FI_W_CHILD "<input id=f1><input id=f2><input id=f3><p id=log></p>"
                     "<script>W(['f1','f2','f3'])</script>",modern);
    static const char *const held_order[]={"r:p1","a:f1","a:f2","a:f3","r:p2","r:p3"};
    check(a!=NULL && fi_widgets_are(a,NULL,held_order,6),
          fi_name(name,sizeof(name),"a frame of three fields: their widgets at its place"));
    fi_ui_click(110,60);
    check(fi_focused(a,"f1") && s_focus_page==a,fi_name(name,sizeof(name),"the held frame's first field has the focus"));
    frames_refuse_finish=1000000;
    check(frames_js("document.getElementById('a').remove()"),
          fi_name(name,sizeof(name),"the frame whose host cannot depart is removed with its field focused"));
    fi_settle();
    fi_settle();
    bool held=false;
    for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) held=held || (c==a && c->frame_going);
    check(held,fi_name(name,sizeof(name),"its host refusing to finish, the removed frame's Page stays, going"));
    bool any=false;
    for (int i=0;i<g.nfw;i++) any=any || g.fw[i]->page==a;
    static const char *const held_left[]={"r:p1","r:p2","r:p3"};
    check(!any && fi_widgets_are(&g.page,NULL,held_left,3),
          fi_name(name,sizeof(name),"a going frame whose host has not departed has no widget, placed or drawn"));
    if (any || g.nfw!=3)
        for (int i=0;i<g.nfw;i++)
            fprintf(stderr,"held widget %d: %s%s\n",i,g.fw[i]->page==a ? "frame" : g.fw[i]->page==&g.page ? "root" : "other",
                    g.fw[i]->w->hidden ? " hidden" : "");
    /* The focused control is let go at the next window event (focus_follow),
     * which tells the going document nothing. */
    check(g.ui.focus==&g.view && s_focus_page==NULL,
          fi_name(name,sizeof(name),"the focus its field held is the parent's document's, before its host departs"));
    fi_key('j');
    check(g.focus_node==NULL && g.ui.focus==&g.view && fi_log_is(a,"w:focus|f1:focus:-"),
          fi_name(name,sizeof(name),"a key typed then lets the going field go, and the going document hears nothing"));
    fi_ui_click(410,25);
    fi_tab(false);
    check(fi_focused(&g.page,"p2") && s_focus_page==NULL,
          fi_name(name,sizeof(name),"Tab from the parent's control passes the going frame by to the next"));
    fi_key('k');
    FormWidget *p2=fi_widget(&g.page,"p2");
    check(p2!=NULL && os64_streq(p2->text,"k"),
          fi_name(name,sizeof(name),"a key typed while the frame waits to go is the parent's field's"));
    frames_refuse_finish=0;
    fi_settle();
    fi_settle();
    held=false;
    for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) held=held || c==a;
    check(!held && fi_widgets_are(&g.page,NULL,held_left,3) && fi_focused(&g.page,"p2"),
          fi_name(name,sizeof(name),"its host departed, the frame is freed and nothing of it is left"));
    frames_load_drop();

    /* A FRAME INSIDE A FRAME: its controls between the outer frame's at
     * its iframe's place, and Tab in and out of it. Its control a checkbox,
     * a widget libui paints, so its clip is the inner frame's view. */
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,
                FI_W_CHILD "<input id=g1 type=checkbox><p id=log></p><script>W(['g1'])</script>");
    a=fi_page_around(FI_W_BEFORE,FI_W_AFTER,"https://fixture.test/f.html",
                     FI_W_CHILD "<input id=f1><iframe id=g src=g.html style=display:block;width:100px;height:30px;border:0>"
                     "</iframe><input id=f2><p id=log></p><script>W(['f1','f2'])</script>",modern);
    Page *gf=a!=NULL ? frames_of(a,"g") : NULL;
    static const char *const nested[]={"r:p1","a:f1","g:g1","a:f2","r:p2","r:p3"};
    check(gf!=NULL && fi_widgets_are(a,gf,nested,6) && g.page.frames_with_controls==2,
          fi_name(name,sizeof(name),"a frame inside a frame has its controls' widgets at its iframe's place in its parent's"));
    if (gf!=NULL && !fi_widgets_are(a,gf,nested,6)) fprintf(stderr,"nested widgets: %d\n",g.nfw);
    FormWidget *g1=fi_widget(gf,"g1");
    check(g1!=NULL && !g1->w->hidden && g1->w->bounds.x==104 && g1->w->bounds.y==54+25 && g1->w->clip.y==54+25 &&
          g1->w->clip.h==30,
          fi_name(name,sizeof(name),"a frame inside a frame's control is shown where it shows, clipped to the inner frame"));
    fi_ui_click(110,60);
    fi_tab(false);
    check(g1!=NULL && g.ui.focus==g1->w && fi_log_ends(a,"f1:blur:-|w:blur") && fi_log_is(gf,"w:focus|g1:focus:-") &&
          s_focus_page==gf,
          fi_name(name,sizeof(name),"Tab from a frame's control reaches the control of the frame inside it"));
    fi_tab(false);
    check(fi_focused(a,"f2") && fi_log_ends(gf,"g1:blur:-|w:blur") && fi_log_ends(a,"w:focus|f2:focus:-"),
          fi_name(name,sizeof(name),"Tab out of the inner frame reaches its parent frame's next control"));
    fi_tab(true);
    check(g1!=NULL && g.ui.focus==g1->w && fi_log_ends(gf,"w:focus|g1:focus:-"),
          fi_name(name,sizeof(name),"Shift+Tab goes back into the inner frame"));
    frames_load_drop();
}

/* ENTER'S DOOR IN A FRAME (kit frames-f3/click T5_STATE.md § 3a): the
 * frame's document hears what the root's does (input_enter_door), through
 * the one door and the one implicit submission: beforeinput at a text
 * field, the default button's keyed click, positionless in the frame,
 * then submit; a held Enter a whole Enter each repeat; a textarea nothing;
 * a box a submission; a button clicked before its keyup; a link no
 * keypress; a cancelled beforeinput or click stopping what follows; a
 * submit button the click's listener puts first changing no submitter
 * (input_enter_mutations has the rest of that table). Under
 * the Modern Web, whose events carry what is read here. The keypress
 * entries are dropped from what is compared: the root's case reads them. */
static void fi_enter_key(bool down) {
    g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; g.running=true;
    os64_gui_event_t ev={.type=down ? OS64_GUI_EVENT_KEY_DOWN : OS64_GUI_EVENT_KEY_UP,.key={.ascii='\r',.scancode=0x1c}};
    window_event(NULL,&ev);
    inputs_run();
}
static size_t fi_enter_focus(Page *a, const char *id) {
    page_focus_in(a,probe_id_in(page_doc(a),id),OS64_DOM_FOCUS_KEY);
    inputs_run();
    return strlen(frames_text_in(a,"log"));
}
static const char *fi_enter_said(const Page *a, size_t from) {
    const char *all=frames_text_in(a,"log");
    size_t n=strlen(all);
    return from<n ? all+from+(all[from]=='|') : "";
}
static void fi_enter(bool modern) {
    if (!modern) return;
    char name[240];
    Page *a=fi_page("","https://fixture.test/f.html",
        "<style>html,body{margin:0}input,button,textarea{display:block;height:8px;font-size:4px;padding:0;border:0;"
        "margin:0}</style><form action=/s><input id=t name=t><textarea id=ta name=ta></textarea>"
        "<input id=ck type=checkbox name=ck><input id=cbi name=cbi data-cancel=beforeinput>"
        "<input id=pl type=button value=p><button id=go>g</button></form>"
        "<form action=/s><input id=t2 name=t2><button id=go2 data-cancel=click>g</button></form>"
        "<form action=/s><input id=t3 name=t3><button id=go3>g</button></form>"
        "<form action=/s><input id=t4 name=t4 data-disable=keydown><button id=go4>g</button></form>"
        "<a id=ln href=#x>l</a><p id=log></p>"
        "<script>function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
        "document.getElementById('go3').addEventListener('click',e=>{var b=document.createElement('button');"
        "b.id='in3';e.target.form.insertBefore(b,e.target)});"
        "var short={keydown:'kd',keypress:'kp',beforeinput:'bi',click:'ck',submit:'sb',keyup:'ku'};"
        "for(const t in short)document.addEventListener(t,e=>{"
        "var s=short[t]+' '+(t==='submit'?(e.submitter?e.submitter.id:null):e.target.id);"
        "if(t==='keydown')s+=' '+e.repeat;if(t==='beforeinput')s+=' '+e.inputType;"
        "if(t==='click')s+=' '+e.isTrusted+' '+e.detail+' '+e.clientX+','+e.clientY+' '+(e.pageY===scrollY)+' '+"
        "e.offsetX+' '+e.pointerId;"
        "if(t==='submit')e.preventDefault();"
        "if(e.target.dataset&&e.target.dataset.cancel===t){e.preventDefault();s+=' X'}"
        "if(e.target.dataset&&e.target.dataset.disable===t)e.target.disabled=true;L(s)},true)</script>",modern);
    check(a!=NULL && a->tree!=NULL,fi_name(name,sizeof(name),"Enter's fixture lays out"));
    if (a==NULL || a->tree==NULL) { frames_load_drop(); return; }
    static const struct { const char *id, *said; int downs; } rows[]={
        {"t","kd t false|bi t insertLineBreak|ck go true 0 0,0 true 0 -1|sb go|ku t",1},
        {"t","kd t false|bi t insertLineBreak|ck go true 0 0,0 true 0 -1|sb go|"
             "kd t true|bi t insertLineBreak|ck go true 0 0,0 true 0 -1|sb go|ku t",2},
        {"ta","kd ta false|bi ta insertLineBreak|ku ta",1},
        {"ck","kd ck false|ck go true 0 0,0 true 0 -1|sb go|ku ck",1},
        {"cbi","kd cbi false|bi cbi insertLineBreak X|ku cbi",1},
        {"pl","kd pl false|ck pl true 0 0,0 true 0 -1|ku pl",1},
        {"go","kd go false|ck go true 0 0,0 true 0 -1|sb go|ku go",1},
        {"t2","kd t2 false|bi t2 insertLineBreak|ck go2 true 0 0,0 true 0 -1 X|ku t2",1},
        /* The default button's click put another submit button before it:
         * the submission is still the clicked one's (button_activate). */
        {"t3","kd t3 false|bi t3 insertLineBreak|ck go3 true 0 0,0 true 0 -1|sb go3|ku t3",1},
        {"ln","kd ln false|ku ln",1},
    };
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        char what[120];
        size_t at=fi_enter_focus(a,rows[i].id);
        for (int k=0;k<rows[i].downs;k++) fi_enter_key(true);
        fi_enter_key(false);
        snprintf(what,sizeof(what),"Enter at the frame's #%s%s does what Chrome's does",rows[i].id,
                 rows[i].downs>1 ? ", held" : "");
        const char *got=fi_enter_said(a,at);
        char plain[1024];
        size_t n=0;
        for (const char *s=got;*s;) {
            const char *bar=strchr(s,'|');
            size_t len=bar!=NULL ? (size_t)(bar-s) : strlen(s);
            if (strncmp(s,"kp ",3)!=0 && n+len+2<sizeof(plain)) {
                if (n>0) plain[n++]='|';
                memcpy(plain+n,s,len); n+=len;
            }
            s+=len+(bar!=NULL);
        }
        plain[n]='\0';
        check(os64_streq(plain,rows[i].said),fi_name(name,sizeof(name),what));
        if (!os64_streq(plain,rows[i].said)) fprintf(stderr,"  got [%s]\n  want [%s]\n",got,rows[i].said);
    }
    check(!g.stream.active,fi_name(name,sizeof(name),"Enter in the frame sent nothing its listeners cancelled"));
    /* A field its own keydown listener disables: the key's default finds
     * a disabled control, which neither edits nor submits. */
    size_t at=fi_enter_focus(a,"t4");
    fi_enter_key(true);
    fi_enter_key(false);
    const char *said=fi_enter_said(a,at);
    check(strstr(said,"kd t4")!=NULL && strstr(said,"bi t4")==NULL && strstr(said,"sb ")==NULL,
          fi_name(name,sizeof(name),"Enter at a field its keydown disabled neither edits nor submits"));
    if (strstr(said,"kd t4")==NULL || strstr(said,"bi t4")!=NULL || strstr(said,"sb ")!=NULL)
        fprintf(stderr,"  got [%s]\n",said);
    frames_load_drop();
}

/* A frame's forms: Enter in a field whose form would submit fires submit
 * and sends the form each time it is pressed (answered 204, so the frame
 * stays); a reset button resets its own document's form and
 * not the root's form of the same index; a script's focus() in a frame
 * moves the focus to its control's widget; a frame's script writing its
 * field is seen in the widget after its task. */
static void fi_widget_forms(bool modern) {
    char name[240];
    fake_answer(NULL,"https://fixture.test/stay?",204,"","");
    Page *a=fi_page_around("<form id=rf><input id=pr value=root style=position:absolute;left:400px;top:20px></form>",
                           "<script>document.getElementById('pr').value='edited'</script>",
                           "https://fixture.test/f.html",
                           FI_W_CHILD "<form action=stay onsubmit=\"L('submit')\"><input id=cf value=child><input type=reset id=rs></form>"
                           "<input id=lone><p id=log></p><script>document.getElementById('cf').value='edited'</script>",modern);
    FormWidget *cf=fi_widget(a,"cf"), *pr=fi_widget(&g.page,"pr");
    check(cf!=NULL && pr!=NULL && os64_streq(cf->text,"edited") && os64_streq(pr->text,"edited"),
          fi_name(name,sizeof(name),"the forms' fixture's fields hold what their scripts wrote"));
    fi_ui_click(110,85);
    check(cf!=NULL && pr!=NULL && os64_streq(cf->text,"child") && os64_streq(pr->text,"edited"),
          fi_name(name,sizeof(name),"a frame's reset button resets the frame's form, and not the root's of the same index"));
    if (cf!=NULL && !os64_streq(cf->text,"child")) fi_report("frame reset",a);
    fi_ui_click(110,60);
    fi_key('\r');
    fi_settle();
    fi_key('\r');
    fi_settle();
    check(fi_log_is(a,"submit|submit") && fi_asked("https://fixture.test/stay")==2 && !g.stream.active &&
          os64_streq(a->way.url,"https://fixture.test/f.html"),
          fi_name(name,sizeof(name),"Enter in a frame's field fires its form's submit and sends the form, each time"));
    if (!fi_log_is(a,"submit|submit")) fi_report("enter in a frame",a);
    /* `lone` is 25 tall at 120, below the form and its margin, in the
     * fixture's view (fi_view): the
     * press is routed by the page's hit there. */
    fi_view();
    fi_ui_click(110,125);
    check(fi_focused(a,"lone"),fi_name(name,sizeof(name),"a press on the frame's field in no form focuses it"));
    fi_key('\r');
    fi_settle();
    check(fi_log_is(a,"submit|submit") && nfake_requests>0 && fi_asked("https://fixture.test/stay")==2,
          fi_name(name,sizeof(name),"Enter in a frame's field in no form submits nothing"));
    /* A parent's script writing the frame's field and focusing another
     * (the Modern Web's DOM: the classic one has no contentDocument). */
    if (modern) {
        check(frames_js("var d=document.getElementById('a').contentDocument;d.getElementById('lone').value='set';"
                        "d.getElementById('cf').focus()"),
              fi_name(name,sizeof(name),"the parent's script writes the frame's field and focuses another"));
        script_turn();
        FormWidget *lone=fi_widget(a,"lone");
        check(lone!=NULL && os64_streq(lone->text,"set") && cf!=NULL && g.ui.focus==cf->w,
              fi_name(name,sizeof(name),"a script's value and focus() in a frame are its widgets' after the task"));
    }
    /* The frame navigated while its field has the focus: the old
     * document's widgets go with it, the new one's come at its layout.
     * The press lands on cf's widget wherever it is: the records above
     * count on the badge, which lays the window's rows out and moves the
     * view once a task reports. */
    if (cf!=NULL) fi_ui_click(cf->w->bounds.x+6,cf->w->bounds.y+6);
    check(fi_focused(a,"cf"),fi_name(name,sizeof(name),"the frame's field has the focus before its frame navigates"));
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,
                FI_W_CHILD "<input id=g1><p id=log></p>");
    check(frames_js("document.getElementById('a').setAttribute('src','g.html')"),
          fi_name(name,sizeof(name),"the parent's script navigates the frame"));
    fi_settle();
    fi_settle();
    a=frames_of(&g.page,"a");
    bool old_left=true;
    for (int32_t i=0;i<g.nfw;i++) old_left&=g.fw[i]->page!=a || g.fw[i]->document==page_doc(a);
    check(a!=NULL && old_left && fi_widget(a,"g1")!=NULL && g.ui.focus==&g.view && g.focus_node==NULL,
          fi_name(name,sizeof(name),"a frame navigated with its field focused leaves no widget of the old document, the new one's built, the focus on the view"));
    frames_load_drop();

    /* A checkbox, a list and an audio player in a frame: a cancelled click
     * puts the box back in the frame's model, a choice is the frame's model's
     * and its events the frame's, and the player has no widget (DEBTS.md). */
    a=fi_page_around("","","https://fixture.test/f.html",
                     FI_W_CHILD "<input type=checkbox id=nb><select id=sl size=3><option>a<option>b<option>c</select>"
                     "<audio controls src=none.mp3></audio><p id=log></p><script>"
                     "var nb=document.getElementById('nb'),sl=document.getElementById('sl');"
                     "nb.addEventListener('click',function(e){L('nb:click');e.preventDefault()});"
                     "sl.addEventListener('input',function(){L('sl:input')});"
                     "sl.addEventListener('change',function(){L('sl:change')})</script>",modern);
    FormWidget *nb=fi_widget(a,"nb"), *sl=fi_widget(a,"sl");
    check(nb!=NULL && sl!=NULL && nb->kind==FW_CHECK && sl->kind==FW_LIST && g.nfw==2 && g.nplayers==0,
          fi_name(name,sizeof(name),"a frame's checkbox and list have widgets, and its audio player none"));
    fi_ui_click(110,60);
    const os64_page_t *fm=a!=NULL ? page_model(a) : NULL;
    const os64_page_control_t *box=fm!=NULL ? os64_page_control(fm,os64_page_control_for(fm,probe_id_in(page_doc(a),"nb"))) : NULL;
    check(fi_log_is(a,"nb:click") && box!=NULL && !box->checked && nb!=NULL && !nb->u.check.checked,
          fi_name(name,sizeof(name),"a cancelled click on a frame's checkbox leaves it unticked, in its model and its widget"));
    if (box==NULL || box->checked || !fi_log_is(a,"nb:click")) fi_report("cancelled tick in a frame",a);
    if (sl!=NULL) option_chosen(sl,1);
    inputs_run();
    script_turn();
    fm=a!=NULL ? page_model(a) : NULL;
    const os64_page_control_t *list=fm!=NULL ? os64_page_control(fm,os64_page_control_for(fm,probe_id_in(page_doc(a),"sl"))) : NULL;
    check(fi_log_is(a,"nb:click|sl:input|sl:change") && list!=NULL && list->noptions==3 && list->options[1].selected,
          fi_name(name,sizeof(name),"a choice in a frame's list is its model's, its input and change the frame's"));
    if (!fi_log_is(a,"nb:click|sl:input|sl:change")) fi_report("list in a frame",a);
    frames_load_drop();
}

/* The view painted into the window's pixels, as the loop's paint draws
 * it; the surface and the paint's caches made at the first paint and kept
 * until fi_paint_end. */
static os64_draw_ctx_t s_fi_screen;
static void fi_paint(void) {
    if (s_fi_screen.surf.pixels==NULL) {
        s_fi_screen.surf.width=s_fi_screen.surf.pitch_px=800; s_fi_screen.surf.height=600;
        s_fi_screen.surf.pixels=os64_calloc(800u*600u,sizeof(uint32_t));
        g.paint_cache=yonder_paint_cache_new(32u<<20); g.paint_scratch=yonder_scratch_new();
    }
    g.ui.dirty=g.view.bounds;
    view_paint(&g.view,&s_fi_screen,NULL);
}
static void fi_paint_end(void) {
    if (s_fi_screen.surf.pixels==NULL) return;
    os64_free(s_fi_screen.surf.pixels);
    s_fi_screen.surf.pixels=NULL;
    yonder_paint_cache_free(g.paint_cache); g.paint_cache=NULL;
    yonder_scratch_free(g.paint_scratch); g.paint_scratch=NULL;
    yonder_canvas_keeps_free(g.canvas_keeps); g.canvas_keeps=NULL;
}
/* One pass of the window's loop as far as a page's controls go, in the
 * loop's order: the scripts' step, motion, the frames' turn, their
 * resources, layouts and controls, a paint, and the followup; then the
 * fixture's view again (fi_view), since a record line the pass's scripts
 * wrote lays the window out and would leave the view where the window has
 * it, below and beside the points every later click is aimed at. */
static void fi_pass(void) {
    bool ready=script_turn();
    motion_tick();
    frames_turn();
    frames_resources();
    (void)frames_lay_out();
    forms_frames_turn();
    fi_paint();
    (void)script_followup(ready,false);
    fi_view();
}

/* What a frame's controls cost: the splice's tree-order compares are made
 * only where the list is built, which ten Tabs do only where the page's
 * cascade is renewed (libgarb's retained budget, met in a few moves on a
 * page this small), laying it out whole; an idle pass of the
 * loop (fi_pass's steps) over 64 frames with controls builds, places and
 * climbs nothing, allocates nothing outside its paint, and its paint
 * allocates what the same frames' does with no controls; a frame's scroll
 * places once, with one climb for its widgets, and so does a scroll of the
 * page round it. */
static void fi_widget_cost(bool modern) {
    char name[240];
    /* Nothing listens, so a Tab moves only the focus's state bits: they
     * restyle, kept in the trees of standards-mode pages, and the list,
     * whose build is where the compares go, is built again only with a
     * tree laid out whole. */
    fi_standards=true;
    Page *a=fi_page_around("<style>body>input{position:absolute;left:400px;width:100px;height:20px;margin:0}</style>"
                           "<input id=p1 style=top:20px>","<input id=p2 style=top:60px>","https://fixture.test/f.html",
                           "<!doctype html>" FI_W_CHILD "<input id=f1><input id=f2><input id=c type=checkbox><p id=log></p>"
                           "<div style=height:600px></div>",modern);
    fi_standards=false;
    check(a!=NULL && s_forms_tree_compares>0,fi_name(name,sizeof(name),"the list's build compared tree order"));
    fi_ui_click(410,25);
    uint64_t compares=s_forms_tree_compares, builds=s_frame_forms_builds, lists=s_forms_lists;
    int renewals=0;
    for (int i=0;i<10;i++) {
        const garb_cascade_t *was=g.page.cascade;
        fi_tab(false);
        renewals+=g.page.cascade!=was;
    }
    check(s_frame_forms_builds==builds && s_forms_lists-lists==(uint64_t)renewals &&
              (renewals>0 || s_forms_tree_compares==compares),
          fi_name(name,sizeof(name),"ten Tabs build no frame's list, and the page's only where its cascade is renewed"));
    uint64_t places=s_frame_forms_places, climbs=s_frame_climbs;
    FormWidget *f1=fi_widget(a,"f1");
    check(a!=NULL && frame_scroll_set(a,(flow_point_t){0,5}),fi_name(name,sizeof(name),"the frame scrolled by 5"));
    climbs=s_frame_climbs;  /* the scroll's own (frame_on_screen) apart */
    forms_frames_turn();
    check(s_frame_forms_places==places+1 && s_frame_climbs==climbs+1 && f1!=NULL && f1->w->bounds.y==54-5,
          fi_name(name,sizeof(name),"a frame's scroll places its widgets once, with one climb, at their new place"));
    if (s_frame_climbs!=climbs+1) fprintf(stderr,"frame scroll: %llu climbs\n",(unsigned long long)(s_frame_climbs-climbs));
    climbs=s_frame_climbs;
    scroll_to(0,10);
    check(s_frame_climbs==climbs+1 && f1!=NULL && f1->w->bounds.y==54-5-10,
          fi_name(name,sizeof(name),"a scroll of the page round a frame places its widgets with one climb for the frame"));
    if (s_frame_climbs!=climbs+1) fprintf(stderr,"page scroll: %llu climbs\n",(unsigned long long)(s_frame_climbs-climbs));
    /* A text field's ghost is never hidden for being off the view
     * (control_ghost); the checkbox's widget is. */
    FormWidget *c=fi_widget(a,"c");
    scroll_to(0,300);
    check(c!=NULL && c->w->hidden && f1!=NULL && !f1->w->hidden,
          fi_name(name,sizeof(name),"a frame scrolled out of the view hides its widgets, a text field's ghost kept"));
    scroll_to(0,0);
    check(c!=NULL && !c->w->hidden,fi_name(name,sizeof(name),"and shows them when it comes back"));
    frames_load_drop();

    /* A frame covered by its parent's box: its checkbox's widget hidden,
     * the pointer not reaching it, its text field's ghost kept; shown once
     * the cover goes. */
    a=fi_page_around("","<div id=cv style=\"position:absolute;left:0;top:0;width:800px;height:400px;z-index:5;"
                     "background:#fff\"></div>","https://fixture.test/f.html",
                     FI_W_CHILD "<input id=f1><input id=c type=checkbox>",modern);
    f1=fi_widget(a,"f1");
    c=fi_widget(a,"c");
    check(c!=NULL && c->w->hidden && f1!=NULL && !f1->w->hidden,
          fi_name(name,sizeof(name),"a frame covered by its parent's box hides its widget, a text field's ghost kept"));
    check(frames_js("document.getElementById('cv').remove()"),fi_name(name,sizeof(name),"the cover is removed"));
    fi_settle();
    check(c!=NULL && !c->w->hidden,fi_name(name,sizeof(name),"the covered frame's widget is shown once the cover goes"));
    frames_load_drop();

    /* 64 frames with a control each, quiet. */
    static char html[16384];
    static char urls[64][48];
    size_t at=0;
    at+=(size_t)snprintf(html+at,sizeof(html)-at,"%s",FI_PARENT);
    for (int i=0;i<64;i++) {
        snprintf(urls[i],sizeof(urls[i]),"https://fixture.test/q%d.html",i);
        fake_answer(NULL,urls[i],200,FI_HTML_TYPE,"<input id=q>");
        at+=(size_t)snprintf(html+at,sizeof(html)-at,"<iframe src=q%d.html style=\"left:%dpx;top:%dpx;width:40px;"
                             "height:30px\"></iframe>",i,10+(i%16)*48,200+(i/16)*40);
    }
    probe_modern_off=!modern;
    frames_load_page(html,"https://fixture.test/page",true);
    probe_modern_off=false;
    fi_settle();
    fi_settle();
    check(g.page.frames_with_controls==64 && g.nfw==64,
          fi_name(name,sizeof(name),"64 frames with a control each have a widget each"));
    if (g.page.frames_with_controls!=64 || g.nfw!=64)
        fprintf(stderr,"64 frames: %d with controls, %d widgets, %d frames\n",(int)g.page.frames_with_controls,
                (int)g.nfw,(int)g.page.frames_count);
    size_t painted[2];
    for (int twin=0;twin<2;twin++) {
        if (twin) {
            /* The twin: the same frames, each holding a box the field's
             * size and no control. */
            for (int i=0;i<64;i++) fake_answer(NULL,urls[i],200,FI_HTML_TYPE,"<div style=width:150px;height:20px></div>");
            probe_modern_off=!modern;
            frames_load_page(html,"https://fixture.test/page",true);
            probe_modern_off=false;
            fi_settle();
            fi_settle();
        }
        fi_pass();      /* the paint's surface and caches made */
        fi_pass();
        uint64_t lists=s_forms_lists;
        builds=s_frame_forms_builds; places=s_frame_forms_places; climbs=s_frame_climbs;
        compares=s_forms_tree_compares;
        size_t before=attempts, paint=0;
        for (int i=0;i<10;i++) {
            bool ready=script_turn();
            motion_tick();
            frames_turn();
            frames_resources();
            (void)frames_lay_out();
            forms_frames_turn();
            size_t at=attempts;
            fi_paint();
            paint+=attempts-at;
            (void)script_followup(ready,false);
        }
        painted[twin]=paint;
        if (!twin) {
            check(s_forms_lists==lists && s_frame_forms_builds==builds && s_frame_forms_places==places &&
                  s_frame_climbs==climbs && s_forms_tree_compares==compares && attempts-before==paint,
                  fi_name(name,sizeof(name),"an idle pass over 64 frames with controls builds, places and climbs nothing, "
                          "and allocates nothing outside its paint"));
            if (attempts-before!=paint || s_frame_climbs!=climbs)
                fprintf(stderr,"idle pass: %zu allocations (%zu the paint's), %llu climbs, %llu places\n",attempts-before,
                        paint,(unsigned long long)(s_frame_climbs-climbs),
                        (unsigned long long)(s_frame_forms_places-places));
        }
        fi_paint_end();
        frames_load_drop();
    }
    check(painted[0]==painted[1],
          fi_name(name,sizeof(name),"and its paint allocates no more than the same frames' with no controls"));
    if (painted[0]!=painted[1])
        fprintf(stderr,"idle paints: %zu allocations with controls, %zu without\n",painted[0],painted[1]);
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

/* What typing, a task and a scroll of the page cost the frames' controls.
 * Ten keys in a scripted frame's field, sixteen other frames with a
 * control each: no build of the list (whose allocations are the build's),
 * no tree-order compare, at most a place a key, all of them that frame's,
 * and no frame visited by script_rebuild's compare; ten keys in the page's
 * own field visit none either, nor do ten ticks of a frame's checkbox and
 * ten choices in its list. A task writing the page's field: one visit a
 * frame. A scroll of the page with twenty frames with a field, five on
 * screen: five climbs, the frames off screen staying off unclimbed. */
static const os64_page_control_t *fi_control(const Page *p, const char *id);
static void fi_forms_cost(bool modern) {
    char name[240];
    static char urls[16][48];
    for (int i=0;i<16;i++) {
        snprintf(urls[i],sizeof(urls[i]),"https://fixture.test/f%d.html",i);
        fake_answer(NULL,urls[i],200,FI_HTML_TYPE,"<style>input{width:10px}</style><input id=q>");
    }
    Page *a=fi_page_around(FI_W_BEFORE "<script>var n=0;document.getElementById('p1').addEventListener('input',"
                           "function(){n++})</script>",fi_sixteen("iframe"),"https://fixture.test/f.html",
                           FI_W_CHILD "<input id=f1><input type=checkbox id=fc><select id=fs size=2><option>a<option>b</select>"
                           "<p id=log></p><script>var n=0;"
                           "document.getElementById('f1').addEventListener('input',function(){n++})"
                           "</script>",modern);
    check(a!=NULL && g.page.frames_with_controls==17,fi_name(name,sizeof(name),"seventeen frames with controls"));
    /* The frames' compare is skipped while the epochs stand still, so a
     * state born, which reads a version nothing moved, moves the epoch. */
    uint64_t epoch=os64_page_state_epoch();
    os64_page_state_t *born=os64_page_state_create((os64_html_document_t *)page_doc(&g.page),0);
    check(born!=NULL && os64_page_state_epoch()!=epoch,
          fi_name(name,sizeof(name),"a form state born moves the epoch the frames' compare is gated on"));
    os64_page_state_free(born);
    fi_ui_click(410,25);
    fi_pass();
    FormWidget *p1=fi_widget(&g.page,"p1");
    check(fi_focused(&g.page,"p1"),fi_name(name,sizeof(name),"the page's own field has the focus"));
    uint64_t visits=s_forms_frame_visits;
    for (int i=0;i<10;i++) {
        fi_key((char)('a'+i));
        fi_pass();
    }
    check(p1!=NULL && os64_streq(p1->text,"abcdefghij") && s_forms_frame_visits==visits,
          fi_name(name,sizeof(name),"ten keys in the page's own field, its frames holding controls, visit no frame in the compare"));
    if (p1==NULL || !os64_streq(p1->text,"abcdefghij") || s_forms_frame_visits!=visits)
        fprintf(stderr,"page typing: [%s], %llu frame visits\n",p1!=NULL ? p1->text : "",
                (unsigned long long)(s_forms_frame_visits-visits));
    fi_ui_click(110,60);
    fi_pass();
    uint64_t lists=s_forms_lists, compares=s_forms_tree_compares, own=a!=NULL ? a->fw_places : 0, others=0;
    visits=s_forms_frame_visits;
    for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) others+=c!=a ? c->fw_places : 0;
    for (int i=0;i<10;i++) {
        fi_key((char)('a'+i));
        fi_pass();
    }
    /* The compare's walk visits every frame when it runs, so a key that
     * owed it anything would cost seventeen visits; the person's own write
     * owes it nothing. */
    check(s_forms_frame_visits==visits,
          fi_name(name,sizeof(name),"ten keys in a frame's field beside sixteen frames with controls visit no frame in the compare"));
    if (s_forms_frame_visits!=visits)
        fprintf(stderr,"frame typing: %llu frame visits\n",(unsigned long long)(s_forms_frame_visits-visits));
    uint64_t others_now=0;
    for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) others_now+=c!=a ? c->fw_places : 0;
    FormWidget *f1=fi_widget(a,"f1");
    check(f1!=NULL && os64_streq(f1->text,"abcdefghij"),fi_name(name,sizeof(name),"ten keys typed in a scripted frame's field"));
    check(s_forms_lists==lists && s_forms_tree_compares==compares && a->fw_places-own<=10 && others_now==others,
          fi_name(name,sizeof(name),"ten keys in a frame's field build no list, compare no tree order, and place only that frame, at most once a key"));
    if (s_forms_lists!=lists || a->fw_places-own>10 || others_now!=others)
        fprintf(stderr,"typing: %llu builds, %llu compares, %llu places of the frame, %llu of the others\n",
                (unsigned long long)(s_forms_lists-lists),(unsigned long long)(s_forms_tree_compares-compares),
                (unsigned long long)(a->fw_places-own),(unsigned long long)(others_now-others));
    /* A tick and a choice are the person's own writes too: ten of each in
     * the frame, its sixteen siblings holding controls, visit no frame. */
    fi_tab(false);
    check(fi_focused(a,"fc"),fi_name(name,sizeof(name),"Tab reaches the frame's checkbox"));
    visits=s_forms_frame_visits;
    int flips=0;
    bool was=false;
    for (int i=0;i<10;i++) {
        fi_key(' ');
        fi_pass();
        const os64_page_control_t *fc=fi_control(a,"fc");
        if (fc!=NULL && fc->checked!=was) { flips++; was=fc->checked; }
    }
    check(flips==10 && s_forms_frame_visits==visits,
          fi_name(name,sizeof(name),"ten ticks of a frame's checkbox beside sixteen frames with controls visit no frame in the compare"));
    if (flips!=10 || s_forms_frame_visits!=visits)
        fprintf(stderr,"ticks: %d flips, %llu frame visits\n",flips,(unsigned long long)(s_forms_frame_visits-visits));
    FormWidget *fs=fi_widget(a,"fs");
    visits=s_forms_frame_visits;
    int chosen=0;
    for (int i=0;i<10 && fs!=NULL;i++) {
        option_chosen(fs,(i+1)&1);
        inputs_run();
        fi_pass();
        const os64_page_control_t *fsc=fi_control(a,"fs");
        chosen+=fsc!=NULL && fsc->noptions==2 && fsc->options[(i+1)&1].selected;
    }
    check(chosen==10 && s_forms_frame_visits==visits,
          fi_name(name,sizeof(name),"ten choices in a frame's list beside sixteen frames with controls visit no frame in the compare"));
    if (chosen!=10 || s_forms_frame_visits!=visits)
        fprintf(stderr,"choices: %d chosen, %llu frame visits\n",chosen,(unsigned long long)(s_forms_frame_visits-visits));
    /* The page's own field takes the focus back from the frame's. */
    fi_ui_click(410,25);
    fi_pass();
    check(fi_focused(&g.page,"p1") && s_focus_page==NULL && g.badge_missing==0,
          fi_name(name,sizeof(name),"a press on the page's own field after typing in a frame's takes the focus back, and the cases record nothing missing"));
    fi_paint_end();
    frames_load_drop();

    /* A task that writes a form state makes the compare's walk: one visit a
     * frame of the tree, sixteen here, building, laying out and allocating
     * nothing more than the same page whose frames hold no control (which
     * makes no walk at all). A task changing a document makes the same walk
     * and lays the document out too, which rebuilds the list. */
    size_t walked[2];
    for (int twin=0;twin<2;twin++) {
        for (int i=0;i<16;i++)
            fake_answer(NULL,urls[i],200,FI_HTML_TYPE,twin ? "<p>no control</p>" : "<style>input{width:10px}</style><input id=q>");
        static char ticking[4096];
        snprintf(ticking,sizeof(ticking),FI_PARENT "<input id=n value=0>%s<script>var k=0;setInterval(function(){"
                 "document.getElementById('n').value=++k},10)</script>",fi_sixteen("iframe"));
        probe_modern_off=!modern;
        frames_load_page(ticking,"https://fixture.test/page",true);
        probe_modern_off=false;
        fi_settle();
        fi_settle();
        fi_pass();
        fi_pass();
        uint64_t v0=s_forms_frame_visits, l0=s_forms_lists, laid0=s_frames_laid;
        size_t before=attempts;
        FormWidget *n=fi_widget(&g.page,"n");
        long ran=-atol(n!=NULL ? n->text : "0");
        for (int i=0;i<10;i++) {
            now_ms+=10;
            fi_pass();
        }
        ran+=atol(n!=NULL ? n->text : "0");
        walked[twin]=attempts-before;
        if (!twin) {
            check(g.page.frames_with_controls==16 && ran>0 && s_forms_frame_visits-v0<=16*(uint64_t)ran &&
                  s_forms_lists==l0 && s_frames_laid==laid0,
                  fi_name(name,sizeof(name),"a timer writing the page's field each task, sixteen frames with controls: "
                          "at most sixteen frame visits a task, no list built, no frame laid out"));
            if (s_forms_frame_visits-v0>16*(uint64_t)ran || s_frames_laid!=laid0 || s_forms_lists!=l0 || ran<=0)
                fprintf(stderr,"task walk: %ld tasks, %llu visits, %llu lists, %llu frames laid\n",ran,
                        (unsigned long long)(s_forms_frame_visits-v0),(unsigned long long)(s_forms_lists-l0),
                        (unsigned long long)(s_frames_laid-laid0));
        } else
            check(g.page.frames_with_controls==0 && ran>0,
                  fi_name(name,sizeof(name),"and the same page whose frames hold no control runs the same tasks"));
        fi_paint_end();
        frames_load_drop();
    }
    check(walked[0]==walked[1],
          fi_name(name,sizeof(name),"and its walk allocates nothing: the same allocations as the page whose frames hold no control"));
    if (walked[0]!=walked[1])
        fprintf(stderr,"task walk allocations: %zu with controls, %zu without\n",walked[0],walked[1]);

    static char html[8192];
    static char qurls[20][48];
    size_t at=(size_t)snprintf(html,sizeof(html),"%s",FI_PARENT);
    for (int i=0;i<20;i++) {
        snprintf(qurls[i],sizeof(qurls[i]),"https://fixture.test/q%d.html",i);
        fake_answer(NULL,qurls[i],200,FI_HTML_TYPE,"<input id=q>");
        at+=(size_t)snprintf(html+at,sizeof(html)-at,"<iframe src=q%d.html style=\"left:10px;top:%dpx;width:40px;"
                             "height:30px\"></iframe>",i,i<5 ? 10+i*110 : 1000+(i-5)*60);
    }
    probe_modern_off=!modern;
    frames_load_page(html,"https://fixture.test/page",true);
    probe_modern_off=false;
    fi_settle();
    fi_settle();
    check(g.page.frames_with_controls==20 && g.nfw==20,fi_name(name,sizeof(name),"twenty frames with a field each"));
    uint64_t climbs=s_frame_climbs;
    scroll_to(0,10);
    check(s_frame_climbs-climbs==5,
          fi_name(name,sizeof(name),"a scroll of the page with twenty frames with a field, five on screen, climbs five"));
    if (s_frame_climbs-climbs!=5) fprintf(stderr,"page scroll: %llu climbs\n",(unsigned long long)(s_frame_climbs-climbs));
    climbs=s_frame_climbs;
    scroll_to(0,20);
    check(s_frame_climbs-climbs==5,fi_name(name,sizeof(name),"and the next scroll five again"));
    frames_load_drop();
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

/* A press or a release at window point (x, y) as the window hands it to a
 * control's widget there: the Modern Web's through its pointer, the
 * classic through the window's dispatch (fi_ui_click). */
static void fi_ui_button(bool down, int32_t x, int32_t y) {
    if (g.modern && scripts_live()) { fi_button(down,x,y); return; }
    g.root.bounds=g.view.bounds;
    os64_gui_event_t ev={.type=down ? OS64_GUI_EVENT_MOUSE_BUTTON_DOWN : OS64_GUI_EVENT_MOUSE_BUTTON_UP};
    ev.mouse.x=x; ev.mouse.y=y; ev.mouse.button=OS64_GUI_MOUSE_LEFT; ev.mouse.buttons=down ? 1 : 0;
    ui_dispatch(&ev);
    inputs_run();
}
/* The control `id` of `p`'s document in its model, its widgets' edits
 * flushed to it first; NULL for none. */
static const os64_page_control_t *fi_control(const Page *p, const char *id) {
    forms_flush();
    const os64_page_t *m=p!=NULL ? page_model(p) : NULL;
    return m!=NULL ? os64_page_control(m,os64_page_control_for(m,probe_id_in(page_doc(p),id))) : NULL;
}

/* THE TREE A DISPATCH LEAVES (frame_input_still, pointer_still,
 * inputs_run): a frame's handler for each kind of input a person makes
 * there asks the window to go to a local file, by the parent's own
 * function or by setting parent.location or top.location. The frame is
 * the page's own origin, so its ask is accepted where it is made (HTML's
 * familiar-with, IFRAME.md § As built, F.7.22), throws nothing, and waits
 * for the frames' turn; there the page, which is from the network, may not
 * go to a file (libway's refusal, one "link refused" line on the record),
 * and the input ends in the tree it began in, nothing of it read after a
 * page departed (ASan reads freed memory as a failure). The page round
 * the frame may take the window elsewhere itself in the middle of the
 * frame's input, and nothing of the old tree is read after. A frame
 * re-inserted by its own handler, inside the input's task, is gone for
 * the input at once: Enter's change handler re-inserting it sends no
 * submit and no record line, and a submit control's click handler doing
 * it records nothing. */
static void fi_still(bool modern) {
    char name[240], what[160];
    static const char *const kinds[]={"click","mousedown","mouseover","mouseout","keydown","focus","blur","input",
                                      "change","submit"};
    static const char *const asks[]={"parent.go()","parent.location='file:///pages/next.html'",
                                     "top.location='file:///pages/next.html'"};
    slurp_path="/pages/next.html";
    slurp_bytes="<p id=out>next</p>";
    for (int k=0;k<10;k++)
        for (int v=0;v<3;v++) {
            /* f is 25 tall at 54, its form's margin below it, then d, 40
             * tall at 95. */
            static char child[1536];
            snprintf(child,sizeof(child),FI_W_CHILD "<form id=fm><input id=f></form><div id=d style=height:40px></div>"
                     "<p id=log></p><script>document.getElementById('%s').addEventListener('%s',function(){L('%s');"
                     "try{%s}catch(x){L(x.name)}})</script>",k<4 ? "d" : k<9 ? "f" : "fm",kinds[k],kinds[k],asks[v]);
            Page *a=fi_page_around("<script>function go(){location='file:///pages/next.html'}</script>","",
                                   "https://fixture.test/f.html",child,modern);
            uint64_t id=a!=NULL ? a->identity : 0;
            if (k==0) {
                fi_click(150,110);
            } else if (k==1) {
                fi_button(true,150,110);
                fi_button(false,150,110);
            } else if (k<4) {
                fi_move(600,300,0);
                fi_move(150,110,0);
                if (k==3) fi_move(600,300,0);
            } else {
                fi_ui_click(110,60);
                if (k==4 || k==7 || k==8) fi_key('x');
                if (k==6 || k==8) fi_click(600,300);
                if (k==9) fi_key('\r');
            }
            snprintf(what,sizeof(what),"a frame's %s handler asking the window to a local file by %s throws nothing, "
                     "and its input ends in its tree",kinds[k],asks[v]);
            check(a!=NULL && page_of_identity(id)==a && fi_log_is(a,kinds[k]) && scripts_live() && !g.stream.active &&
                  os64_streq(g.page.way.url,"https://fixture.test/page"),fi_name(name,sizeof(name),what));
            if (a==NULL || page_of_identity(id)!=a || !fi_log_is(a,kinds[k])) fi_report(what,a);
            (void)loop_settle();
            fi_settle();
            check(page_of_identity(id)==a && os64_streq(g.page.way.url,"https://fixture.test/page") &&
                  frames_record_times("link refused")==1,
                  fi_name(name,sizeof(name),"and at the frames' turn the file is refused, the window where it was"));
            frames_load_drop();
        }

    /* The page round the frame departing in the middle of a frame's input,
     * by its own script: its window's blur, which a press in the frame's
     * field fires before the field's focus, and, with the Modern Web's
     * input, its iframe's mouseover, which a move into the frame fires
     * before the frame's own boundary events (hover_chain_modern). The
     * page is a file's, so it may go to another file (a page from the
     * network may not): the window goes at once (its scripts no longer
     * live) and arrives at a later turn, the frames' Pages freed then;
     * nothing of the old tree is read after it (ASan). */
    for (int k=0;k<(modern ? 2 : 1);k++) {
        Page *a=fi_page_around_at("file:///pages/page.html","",
                                  k==0 ? "<script>addEventListener('blur',function(){L('wblur');"
                                         "location='file:///pages/next.html'})</script>"
                                       : "<script>document.getElementById('a').addEventListener('mouseover',function(){"
                                         "L('over');location='file:///pages/next.html'})</script>",
                                  "https://fixture.test/f.html",
                                  FI_W_CHILD "<input id=f><p id=log></p><script>var f=document.getElementById('f');"
                                  "f.addEventListener('focus',function(){L('focus')});"
                                  "document.addEventListener('mouseover',function(){L('over')})</script>",modern);
        uint64_t id=a!=NULL ? a->identity : 0;
        if (k==0) {
            fi_ui_click(110,60);
        } else {
            fi_move(600,300,0);
            fi_move(150,110,0);
        }
        bool departed=!scripts_live() || g.stream.active;
        /* What the frame heard after the page departed: nothing of the
         * input that followed the departure (the field's focus, the
         * frame's own mouseover). */
        bool deaf=a!=NULL && page_of_identity(id)==a &&
                  strstr(frames_text_in(a,"log"),k==0 ? "focus" : "over")==NULL;
        (void)loop_settle();
        fi_settle();
        if (g.stream.active) stream_drop();
        /* The arrival writes the address field, which this window holds
         * outside its widget tree, so the font's release does not let its
         * text go. */
        os64_ui_run_release(g.field.w.run); g.field.w.run=NULL;
        os64_ui_run_release(g.field.w.run_staged); g.field.w.run_staged=NULL;
        snprintf(what,sizeof(what),k==0 ? "a file's page whose window blur, fired by a press into a frame's field, goes to "
                                          "another file departs at once, the field hearing no focus, and arrives with the "
                                          "frames gone"
                                        : "a file's page whose iframe's mouseover, fired by a move into the frame, goes to "
                                          "another file departs at once, the frame hearing no mouseover, and arrives with "
                                          "the frames gone");
        check(a!=NULL && departed && deaf && page_of_identity(id)==NULL &&
              os64_streq(g.page.way.url,"file:///pages/next.html") && os64_streq(probe_text_of("out"),"next"),
              fi_name(name,sizeof(name),what));
        if (!departed || !deaf || !os64_streq(g.page.way.url,"file:///pages/next.html"))
            fprintf(stderr,"%s: departed %d, deaf %d, url %s, out [%s]\n",what,(int)departed,(int)deaf,g.page.way.url,
                    probe_text_of("out"));
        frames_load_drop();
    }
    slurp_path=NULL;

    /* The classic DOM makes no new window for an iframe re-inserted
     * (contentWindow), so only the Modern Web's marks it going in the task. */
    if (!modern)
        return;
    Page *a=fi_page_around("","","https://fixture.test/f.html",
                           FI_W_CHILD "<form id=fm><input id=f></form><p id=log></p><script>"
                           "document.getElementById('f').addEventListener('change',function(){L('change');"
                           "var e=parent.document.getElementById('a');parent.document.body.appendChild(e);e.contentWindow});"
                           "document.getElementById('fm').addEventListener('submit',function(){L('submit')})</script>",modern);
    fi_ui_click(110,60);
    fi_key('x');
    fi_key('\r');
    check(a!=NULL && a->frame_going && fi_log_is(a,"change") && s_pages_followed==0 && frames_record_count("form refused")==0,
          fi_name(name,sizeof(name),"a frame re-inserted by its own change handler during Enter hears no submit and sends nothing"));
    if (a==NULL || !fi_log_is(a,"change")) fi_report("re-inserted during Enter",a);
    fi_settle();
    frames_load_drop();

    a=fi_page_around("","","https://fixture.test/f.html",
                     FI_W_CHILD "<form><input type=submit id=s style=display:block;width:100px;height:25px;margin:0;border:0>"
                     "</form><p id=log></p><script>document.getElementById('s').addEventListener('click',function(){L('click');"
                     "var e=parent.document.getElementById('a');parent.document.body.appendChild(e);e.contentWindow})</script>",
                     modern);
    fi_ui_click(110,60);
    check(a!=NULL && a->frame_going && fi_log_is(a,"click") && s_pages_followed==0,
          fi_name(name,sizeof(name),"a frame re-inserted by its submit control's click handler sends nothing"));
    if (a==NULL || !fi_log_is(a,"click")) fi_report("re-inserted by its click",a);
    fi_settle();
    frames_load_drop();
}

/* A press on a span inside a frame's button is the button's: its widget
 * takes the focus and shows itself pressed while the press is held, the
 * release clicks it once, and Space then activates it. */
static void fi_span_button(bool modern) {
    char name[240];
    Page *a=fi_page_around("","","https://fixture.test/f.html",
                           FI_W_CHILD "<button id=b style=display:block;width:100px;height:25px;margin:0;border:0;padding:0 "
                           "onclick=\"L('click')\"><span id=sp style=display:block;height:25px>go</span></button>"
                           "<p id=log></p>",modern);
    FormWidget *b=fi_widget(a,"b");
    check(b!=NULL && b->kind==FW_BUTTON,fi_name(name,sizeof(name),"a frame's button holding a span has a widget"));
    fi_ui_button(true,110,60);
    check(b!=NULL && g.ui.grab==b->w && g.ui.focus==b->w,
          fi_name(name,sizeof(name),"a press on the span inside a frame's button focuses the button and shows it pressed"));
    fi_ui_button(false,110,60);
    check(fi_log_is(a,"click"),fi_name(name,sizeof(name),"its release clicks the button once"));
    fi_key(' ');
    check(fi_log_is(a,"click|click"),fi_name(name,sizeof(name),"and Space then activates it"));
    if (!fi_log_is(a,"click|click")) fi_report("span in a frame's button",a);
    frames_load_drop();
}

/* A frame with controls and no script takes a person's input: a press
 * focuses its field, keys type into it, Tab reaches its checkbox and Space
 * ticks it, all of it in the frame's form state; a host made for the frame
 * later reads what the person left. With scripts off altogether the same. */
static void fi_scriptless(bool modern) {
    char name[240];
    static const char child[]="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}"
                              "</style><input id=t><input type=checkbox id=c>";
    for (int off=0;off<2;off++) {
        Page *a;
        if (off) {
            static char html[2048];
            fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,child);
            snprintf(html,sizeof(html),FI_PARENT "<iframe id=a src=f.html></iframe>");
            probe_modern_off=!modern;
            frames_load_page(html,"https://fixture.test/page",false);
            probe_modern_off=false;
            fi_settle();
            fi_settle();
            a=frames_of(&g.page,"a");
        } else {
            a=fi_page_around("","","https://fixture.test/f.html",child,modern);
        }
        const char *with=off ? " (scripts off)" : "";
        char what[160];
        check(a!=NULL && a->frame_host==NULL && fi_widget(a,"t")!=NULL && fi_widget(a,"c")!=NULL,
              fi_name(name,sizeof(name),off ? "a scriptless frame's controls have widgets (scripts off)"
                                            : "a scriptless frame's controls have widgets, and it no host"));
        fi_ui_click(110,60);
        snprintf(what,sizeof(what),"a press on a scriptless frame's field focuses it%s",with);
        check(fi_focused(a,"t"),fi_name(name,sizeof(name),what));
        fi_key('a');
        fi_key('b');
        fi_tab(false);
        snprintf(what,sizeof(what),"keys type into a scriptless frame's field, and Tab reaches its checkbox%s",with);
        FormWidget *t=fi_widget(a,"t");
        check(t!=NULL && os64_streq(t->text,"ab") && fi_focused(a,"c"),fi_name(name,sizeof(name),what));
        fi_key(' ');
        const os64_page_control_t *tc=fi_control(a,"t"), *cc=fi_control(a,"c");
        snprintf(what,sizeof(what),"Space ticks a scriptless frame's checkbox, and its form state holds both%s",with);
        check(tc!=NULL && cc!=NULL && tc->value!=NULL && os64_streq(tc->value,"ab") && cc->checked,
              fi_name(name,sizeof(name),what));
        /* The classic DOM reaches no frame's document. */
        if (!off && modern) {
            check(frames_js("var d=document.getElementById('a').contentDocument;"
                            "L(d.getElementById('t').value+':'+d.getElementById('c').checked)"),
                  fi_name(name,sizeof(name),"the parent's script reads the scriptless frame's controls"));
            check(a->frame_host!=NULL && fi_out_is("ab:true"),
                  fi_name(name,sizeof(name),"a host made for the frame later reads what the person left"));
        }
        frames_load_drop();
    }
}

/* A frame's field focused before its frame had a host keeps the keyboard
 * and its `change` (member_bound's adoption, focus_window_takes): the
 * press finds no handler a control's input fires, the first keyup admits
 * the frame and installs onchange, and Tab away hears one change with the
 * typed value, or none when the key was taken back. */
static void fi_late_change(bool modern) {
    if (!modern) return;
    char name[240];
    static const char child[]="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}"
                              "</style><input id=t onkeyup=\"this.onchange=()=>{const n=document.getElementById('n');"
                              "n.textContent+=(n.textContent?'|':'')+'change '+this.value}\"><input id=u><p id=n></p>";
    for (int edited=1;edited>=0;edited--) {
        Page *a=fi_page_around("","","https://fixture.test/f.html",child,modern);
        fi_ui_click(110,60);
        check(a!=NULL && a->frame_host==NULL && fi_focused(a,"t"),
              fi_name(name,sizeof(name),"a press focuses a frame's field and makes it no host"));
        fi_key('x');
        check(a!=NULL && a->frame_host!=NULL && fi_focused(a,"t"),
              fi_name(name,sizeof(name),"the keyup that admits a frame leaves its field the keyboard"));
        if (!edited) fi_key('\b');
        fi_tab(false);
        const char *got=a!=NULL ? frames_text_in(a,"n") : "", *want=edited ? "change x" : "";
        if (!os64_streq(got,want)) fprintf(stderr,"frame late change: '%s'\n",got);
        check(fi_focused(a,"u") && os64_streq(got,want),
              fi_name(name,sizeof(name),edited ? "a frame's field focused before its host hears one change"
                                               : "a frame's field focused before its host, left unedited, hears none"));
        frames_load_drop();
    }
}

/* A frame's field the focus took, which `change` is judged by, then the
 * frame removed and freed: the window lets go of that field with the
 * document (input_scrub), so a root field taking the focus after lets go
 * of nothing of the freed document (ASan reads a release there as a
 * failure). */
static void fi_commit_going(bool modern) {
    if (!modern) return;
    char name[240];
    static const char child[]="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}"
                              "</style><input id=t onfocus=\"document.getElementById('n').textContent+='focus '\">"
                              "<p id=n></p>";
    Page *a=fi_page_around("<style>body>input{position:absolute;left:400px;width:100px;height:20px;margin:0}</style>"
                           "<input id=p1 style=top:20px>","","https://fixture.test/f.html",child,modern);
    fi_ui_click(110,60);
    check(a!=NULL && fi_focused(a,"t") && g.commit_node!=NULL && g.commit_doc==page_doc(a),
          fi_name(name,sizeof(name),"a press on a frame's field makes it the field `change` is judged by"));
    check(frames_js("document.getElementById('a').remove()"),fi_name(name,sizeof(name),"the parent removes the frame"));
    frames_match(&g.page,page_doc(&g.page));
    fi_settle();
    check(g.page.first_child==NULL && g.commit_node==NULL,
          fi_name(name,sizeof(name),"a freed frame leaves no field of its to judge `change` by"));
    fi_ui_click(410,25);
    check(fi_focused(&g.page,"p1") && g.commit_doc==page_doc(&g.page),
          fi_name(name,sizeof(name),"a root field takes the focus after the frame that held it is freed"));
    frames_load_drop();
}

/* A press in a frame off its widgets, the focus on its field: the press's
 * document decides (focus_press under the Modern Web's input, the
 * mousedown's default under the classic), so one whose mousedown is
 * cancelled leaves the field focused with no blur, and one on a focusable
 * element focuses it by the document's steps. */
static void fi_press_in_focused(bool modern) {
    char name[240];
    static const char child[]="<style>html,body{margin:0}input,div{display:block;width:100px;height:25px;margin:0;border:0}"
        "</style><input id=f><div id=d>d</div><div id=e tabindex=0>e</div><p id=log></p><script>"
        "function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
        "for(const id of ['f','e']){const n=document.getElementById(id);"
        "n.addEventListener('focus',()=>L('focus '+id));n.addEventListener('blur',()=>L('blur '+id))}"
        "document.getElementById('d').addEventListener('mousedown',e=>e.preventDefault())</script>";
    Page *a=fi_page_around("","","https://fixture.test/f.html",child,modern);
    fi_ui_click(110,60);
    check(a!=NULL && fi_focused(a,"f") && fi_log_is(a,"focus f"),
          fi_name(name,sizeof(name),"a press on a frame's field focuses it"));
    fi_click(110,90);
    fi_settle();
    check(a!=NULL && fi_focused(a,"f") && fi_log_is(a,"focus f"),
          fi_name(name,sizeof(name),"a cancelled press in the focused frame leaves its field focused, unblurred"));
    if (!fi_log_is(a,"focus f")) fi_report("cancelled press in a focused frame",a);
    fi_click(110,115);
    fi_settle();
    check(a!=NULL && fi_log_is(a,"focus f|blur f|focus e"),
          fi_name(name,sizeof(name),"a press on a focusable element of the focused frame focuses it, the field blurred once"));
    if (!fi_log_is(a,"focus f|blur f|focus e")) fi_report("press on a focusable element in a focused frame",a);
    frames_load_drop();
}

/* A press on a frame's button its fieldset disables, the frame's field
 * focused: the button's widget takes no press and the field lets go of the
 * focus, as the root's does (kit frames-f3/click CLICK2_STATE.md § B13),
 * in a frame with a binding, which answers, and in one without, whose page
 * model answers (its document holds no handler attribute, which would
 * admit a binding at the press); and a press on a button in a disabled
 * fieldset's first legend, which is no disabled control, taken by its
 * widget. */
static void fi_fieldset_press(bool modern) {
    if (!modern) return;
    char name[240];
    static const char head[]="<style>html,body{margin:0}input,button{display:block;width:100px;height:25px;margin:0;"
        "border:0;padding:0}fieldset,legend{margin:0;padding:0;border:0}</style><input id=f>"
        "<fieldset disabled><button id=b>b</button></fieldset>"
        "<fieldset disabled><legend><button id=lb>l</button></legend></fieldset><p id=log></p>";
    static const char script[]="<script>"
        "function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
        "const f=document.getElementById('f');f.addEventListener('focus',()=>L('focus f'));"
        "f.addEventListener('blur',()=>L('blur f'));"
        "document.getElementById('b').addEventListener('click',()=>L('click'))</script>";
    for (int scripted=1;scripted>=0;scripted--) {
        char child[1024];
        snprintf(child,sizeof(child),"%s%s",head,scripted ? script : "");
        Page *a=fi_page_around("","","https://fixture.test/f.html",child,modern);
        fi_ui_click(110,60);
        check(a!=NULL && fi_focused(a,"f"),fi_name(name,sizeof(name),"a press focuses the frame's field"));
        FormWidget *b=fi_widget(a,"b");
        fi_ui_button(true,110,90);
        check(b!=NULL && g.ui.grab!=b->w && g.ui.focus!=b->w && !fi_focused(a,"f"),
              fi_name(name,sizeof(name),scripted ? "a press on a frame's fieldset-disabled button lets its field go"
                                                 : "a press on a scriptless frame's fieldset-disabled button lets its field go"));
        fi_ui_button(false,110,90);
        fi_settle();
        if (scripted) {
            check(a!=NULL && fi_log_is(a,"focus f|blur f"),
                  fi_name(name,sizeof(name),"the field hears its blur, and the button no click"));
            if (!fi_log_is(a,"focus f|blur f")) fi_report("fieldset-disabled press in a frame",a);
        }
        /* A button in a disabled fieldset's first legend is no disabled
         * control: its widget takes the press, the fieldset's attribute
         * notwithstanding. */
        FormWidget *lb=fi_widget(a,"lb");
        fi_ui_button(true,110,115);
        check(lb!=NULL && (g.ui.grab==lb->w || g.ui.focus==lb->w),
              fi_name(name,sizeof(name),scripted ? "a frame's button in a disabled fieldset's first legend takes the press"
                                                 : "a scriptless frame's button in a disabled fieldset's first legend "
                                                   "takes the press"));
        fi_ui_button(false,110,115);
        fi_settle();
        frames_load_drop();
    }
}

/* A script's focus() in the parent while a frame's field holds the focus:
 * the field is let go in its own document (it hears its blur) before the
 * parent's field takes the keyboard. */
static void fi_script_takes(bool modern) {
    char name[240];
    static const char child[]="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}"
        "</style><input id=f><p id=log></p><script>"
        "function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
        "const f=document.getElementById('f');f.addEventListener('focus',()=>L('focus f'));"
        "f.addEventListener('blur',()=>L('blur f'))</script>";
    Page *a=fi_page_around("<style>body>input{position:absolute;left:400px;width:100px;height:20px;margin:0}</style>"
                           "<input id=p1 style=top:20px>","","https://fixture.test/f.html",child,modern);
    fi_ui_click(110,60);
    check(a!=NULL && fi_focused(a,"f") && fi_log_is(a,"focus f"),
          fi_name(name,sizeof(name),"the script's-focus fixture's frame field holds the focus"));
    check(frames_js("document.getElementById('p1').focus()"),fi_name(name,sizeof(name),"the parent's script focuses its field"));
    inputs_run();
    fi_settle();
    check(a!=NULL && fi_focused(&g.page,"p1") && s_focus_page==NULL && fi_log_is(a,"focus f|blur f"),
          fi_name(name,sizeof(name),"a parent's focus() takes the keyboard from a frame's field, which hears its blur"));
    if (!fi_log_is(a,"focus f|blur f")) fi_report("parent's focus() from a frame's field",a);
    frames_load_drop();
}

/* One task's focus() and blur() calls in two documents: the window's focus
 * goes to a document at each focus() made in it and at no blur(), though a
 * blur() is performed with that document's next field already focused. So
 * the parent's window hears the frame take the focus, its own field take it
 * back, and the frame take it again, and nothing between for the blur().
 * The Modern Web's DOM alone: the classic one has no contentDocument. */
static void fi_script_blur_takes_nothing(bool modern) {
    if (!modern) return;
    char name[240];
    static const char child[]="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}"
        "</style><input id=f><input id=g>";
    Page *a=fi_page_around("<style>body>input{position:absolute;left:400px;width:100px;height:20px;margin:0}</style>"
                           "<input id=p1 style=top:20px><input id=p2 style=top:60px>","","https://fixture.test/f.html",
                           child,modern);
    fi_ui_click(410,25);
    check(a!=NULL && fi_focused(&g.page,"p1"),fi_name(name,sizeof(name),"the two documents' fixture's parent field holds the focus"));
    check(frames_js("addEventListener('blur',e=>{if(e.target===window)L('wblur')});"
                    "addEventListener('focus',e=>{if(e.target===window)L('wfocus')});"
                    "const d=document.getElementById('a').contentDocument,at=(t,i)=>t.getElementById(i);"
                    "at(d,'f').focus();at(document,'p2').focus();at(d,'f').blur();at(document,'p1').focus();at(d,'g').focus()"),
          fi_name(name,sizeof(name),"one task moves the focus between two documents"));
    inputs_run();
    fi_settle();
    check(a!=NULL && s_focus_page==a,fi_name(name,sizeof(name),"the last focus()'s document is the focused one"));
    check(fi_out_is("wblur|wfocus|wblur"),
          fi_name(name,sizeof(name),"a blur() in a document without the window's focus does not bring it there"));
    if (!fi_out_is("wblur|wfocus|wblur")) fi_report("focus() and blur() across two documents",a);
    frames_load_drop();
}

/* Tab into a frame no host serves, its field's onfocus the only handler:
 * the move admits the frame and is its binding's first word on the focus,
 * so the field hears its focus (s_focus_admitting) and keeps the
 * keyboard. */
static void fi_tab_admits(bool modern) {
    if (!modern) return;
    char name[240];
    static const char child[]="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;border:0}"
                              "</style><input id=t onfocus=\"document.getElementById('n').textContent+='focus '\">"
                              "<p id=n></p>";
    Page *a=fi_page_around("<style>body>input{position:absolute;left:400px;width:100px;height:20px;margin:0}</style>"
                           "<input id=p1 style=top:20px>","","https://fixture.test/f.html",child,modern);
    fi_ui_click(410,25);
    check(a!=NULL && a->frame_host==NULL && fi_focused(&g.page,"p1"),
          fi_name(name,sizeof(name),"a frame with only onfocus has no host, the parent's field the focus"));
    fi_tab(false);
    const char *got=a!=NULL ? frames_text_in(a,"n") : "";
    if (!os64_streq(got,"focus ")) fprintf(stderr,"frame tab admits: '%s'\n",got);
    check(a!=NULL && a->frame_host!=NULL && fi_focused(a,"t") && os64_streq(got,"focus "),
          fi_name(name,sizeof(name),"Tab into a frame admits it, and its field hears the focus once"));
    frames_load_drop();
}

/* ONE DOOR A GESTURE (press_door_types, s_gesture_native): in a frame no
 * script element serves, each control on a page of its own, untouched
 * until the person's first use of it, whose handler attributes alone can
 * hear it. The first click on a checkbox with onchange ticks it and fires
 * change once, and with the Modern Web's input admits the frame at the
 * press, so its binding hears the move that follows (onmousemove); the
 * first choice in a list with onchange, the first key in a field with
 * oninput and the first click on a button with onclick are heard once
 * each. A press that reached no binding keeps its release native when the
 * frame is admitted between the two (a parent's script reading its
 * document): the box is ticked. */
#define FI_DOOR_STYLE "<style>html,body{margin:0}input,button{display:block;width:100px;height:25px;margin:0;border:0;padding:0}" \
    "select{display:block;width:100px;margin:0}</style>"
#define FI_DOOR_LOG(s) "document.getElementById('log').textContent+='" s "'"
static void fi_door_gesture(bool modern) {
    char name[240];
    Page *a=fi_page_around("","","https://fixture.test/f.html",FI_DOOR_STYLE
                           "<input type=checkbox id=c onchange=\"" FI_DOOR_LOG("c") "\" onmousemove=\"" FI_DOOR_LOG("m")
                           "\"><p id=log></p>",modern);
    check(a!=NULL && a->frame_host==NULL && fi_widget(a,"c")!=NULL,fi_name(name,sizeof(name),"an untouched scriptless frame's checkbox with onchange"));
    if (modern) {
        fi_button(true,110,60);
        fi_move(112,62,1);
        fi_button(false,112,62);
    } else {
        fi_ui_click(110,60);
    }
    const os64_page_control_t *c=fi_control(a,"c");
    const char *want=modern ? "mc" : "c";
    check(c!=NULL && c->checked && fi_log_is(a,want),
          fi_name(name,sizeof(name),modern ? "the first click on a scriptless frame's checkbox ticks it, its binding hearing the press's move, and fires change once"
                                           : "the first click on a scriptless frame's checkbox ticks it and fires change once"));
    if (c==NULL || !c->checked || !fi_log_is(a,want)) fi_report("first click on a checkbox with onchange",a);
    frames_load_drop();

    a=fi_page_around("","","https://fixture.test/f.html",FI_DOOR_STYLE
                     "<select id=s size=3 onchange=\"" FI_DOOR_LOG("s") "\"><option>a<option>b<option>c</select><p id=log></p>",modern);
    fi_ui_click(110,58);
    c=fi_control(a,"s");
    check(c!=NULL && c->noptions==3 && c->options[0].selected && fi_log_is(a,"s"),
          fi_name(name,sizeof(name),"the first choice in a scriptless frame's list chooses and fires change once"));
    if (c==NULL || c->noptions!=3 || !c->options[0].selected || !fi_log_is(a,"s")) fi_report("first choice in a list with onchange",a);
    frames_load_drop();

    a=fi_page_around("","","https://fixture.test/f.html",FI_DOOR_STYLE
                     "<input id=t oninput=\"" FI_DOOR_LOG("t") "\"><p id=log></p>",modern);
    fi_ui_click(110,60);
    fi_key('x');
    FormWidget *t=fi_widget(a,"t");
    check(t!=NULL && os64_streq(t->text,"x") && fi_log_is(a,"t"),
          fi_name(name,sizeof(name),"the first key in a scriptless frame's field with oninput types and fires input once"));
    if (t==NULL || !os64_streq(t->text,"x") || !fi_log_is(a,"t")) fi_report("first key in a field with oninput",a);
    frames_load_drop();

    a=fi_page_around("","","https://fixture.test/f.html",FI_DOOR_STYLE
                     "<button id=b onclick=\"" FI_DOOR_LOG("b") "\">go</button><p id=log></p>",modern);
    fi_ui_click(110,60);
    check(fi_log_is(a,"b"),fi_name(name,sizeof(name),"the first click on a scriptless frame's button with onclick is heard once"));
    if (!fi_log_is(a,"b")) fi_report("first click on a button with onclick",a);
    frames_load_drop();

    if (!modern)
        return;
    a=fi_page_around("","","https://fixture.test/f.html",FI_DOOR_STYLE "<input type=checkbox id=c><p id=log></p>",modern);
    fi_button(true,110,60);
    check(a!=NULL && a->frame_host==NULL && frames_js("document.getElementById('a').contentDocument.body") && a->frame_host!=NULL,
          fi_name(name,sizeof(name),"a frame whose press reached no binding is admitted before its release"));
    fi_button(false,110,60);
    c=fi_control(a,"c");
    check(c!=NULL && c->checked,
          fi_name(name,sizeof(name),"a release whose press reached no binding stays native when the frame is admitted between: the box is ticked"));
    if (c==NULL || !c->checked) fi_report("release after a mid-gesture admission",a);
    frames_load_drop();
}

/* A frame's submission is validated before its submit event, as the
 * root's is, by Enter, by a submit control's keyboard activation and by its
 * click, each on a page of its own: an empty required field fires invalid,
 * and no submit, and sends nothing; with novalidate each fires submit and
 * is sent (answered 204, so the frame stays). The classic DOM has no
 * constraint validation (libdom
 * validates only in the Modern Web's): there submit fires, and the model's
 * validation sends nothing, as at the root. */
static void fi_validate(bool modern) {
    char name[240];
    static const char *const by[]={"Enter in its empty required field","a key on its submit control",
                                   "a click on its submit control"};
    for (int nv=0;nv<2;nv++)
        for (int how=0;how<3;how++) {
            static char child[1024];
            fake_answer(NULL,"https://fixture.test/stay?",204,"","");
            snprintf(child,sizeof(child),FI_W_CHILD "<form id=fm action=stay%s><input id=rq required><input type=submit id=s "
                     "style=display:block;width:100px;height:25px;margin:0;border:0></form><p id=log></p><script>"
                     "document.getElementById('rq').addEventListener('invalid',function(){L('invalid')});"
                     "document.getElementById('fm').addEventListener('submit',function(){L('submit')})</script>",
                     nv ? " novalidate" : "");
            Page *a=fi_page_around("","","https://fixture.test/f.html",child,modern);
            const char *heard=nv || !modern ? "submit" : "invalid";
            /* rq is 25 tall at 54, s below it. */
            if (how==0) {
                fi_ui_click(110,60);
                fi_key('\r');
            } else if (how==1) {
                fi_ui_click(110,60);
                fi_tab(false);
                fi_key(' ');
            } else {
                fi_ui_click(110,90);
            }
            fi_settle();
            char what[200];
            snprintf(what,sizeof(what),nv ? "a frame's novalidate form is submitted by %s, and sent once"
                                          : modern ? "a frame's form is validated at %s: invalid fires, no submit, nothing sent"
                                                   : "a frame's invalid form submitted by %s fires submit and is not sent",
                     by[how]);
            const int sent=fi_asked("https://fixture.test/stay");
            check(fi_log_is(a,heard) && sent==(nv ? 1 : 0),fi_name(name,sizeof(name),what));
            if (!fi_log_is(a,heard) || sent!=(nv ? 1 : 0)) fi_report(what,a);
            frames_load_drop();
        }
}

/* A FRAME'S FORM HAS THE ROOT'S DOOR (form_send): the same form beside
 * the frame at the root, the same input at each, and the same outcome,
 * each in its own window. With scripts off and on, each of: Enter in an
 * empty required field (refused, the control's sentence said, its widget
 * focused, nothing sent), Enter in a field with no form and Enter where
 * implicit submission is blocked (refused, nothing sent, the reason
 * said; a field with no form's only with scripts off, whose scripts own
 * it), a submit button on an empty required field (refused as Enter's),
 * and what is sent, the frame's once: a submit button and an
 * image button on a valid form, a formnovalidate button on an empty
 * required field. Then a frame's script's requestSubmit() and submit():
 * requestSubmit()
 * validates and fires `invalid` or `submit` as the root's does, submit()
 * fires neither and sends the form as it is. */
enum { FD_REQUIRED, FD_NO_FORM, FD_BLOCKED, FD_BUTTON_REQUIRED, FD_BUTTON, FD_IMAGE, FD_FORMNOVALIDATE, FD_KINDS };
static const char *fd_form(int kind, const char *pre) {
    static char out[2][512];
    char *o=out[pre[0]=='r'];
    const char *at=pre[0]=='r' ? " style=position:absolute;left:400px;top:20px" : "";
    switch (kind) {
    case FD_REQUIRED:
        snprintf(o,512,"<form action=/send%s><input id=%sf name=q required></form>",at,pre); break;
    case FD_NO_FORM:
        snprintf(o,512,"<div%s><input id=%sf name=q></div>",at,pre); break;
    case FD_BLOCKED:
        snprintf(o,512,"<form action=/send%s><input id=%sf name=q><input id=%sg name=r></form>",at,pre,pre); break;
    case FD_BUTTON_REQUIRED:
        snprintf(o,512,"<form action=/send%s><input id=%sf name=q required><input type=submit id=%ss></form>",at,pre,pre);
        break;
    case FD_IMAGE:
        snprintf(o,512,"<form action=/send%s><input id=%sf name=q value=v><input type=image alt=go id=%ss></form>",at,
                 pre,pre);
        break;
    case FD_FORMNOVALIDATE:
        snprintf(o,512,"<form action=/send%s><input id=%sf name=q required><input type=submit formnovalidate id=%ss>"
                 "</form>",at,pre,pre);
        break;
    default:
        snprintf(o,512,"<form action=/send%s><input id=%sf name=q value=v><input type=submit id=%ss></form>",at,pre,pre);
        break;
    }
    return o;
}
/* A PERSON'S SUBMISSION IN A SANDBOX WITHOUT allow-forms (yonder.c
 * form_sandbox_refuses): the submit button, Enter in the field with and
 * without a submit button in the form, an image
 * button and a button aimed at _blank in a sandboxed frame each submit
 * nothing, fire no submit event, never reach the blank door and say one
 * line on the record; with allow-forms each is sent
 * (answered 204; a _blank one through the blank door). In a frame whose
 * scripts run, and in one whose sandbox refuses them (no listener there to
 * hear). */
static void fi_sandbox_forms(bool modern) {
    static const char *const kinds[]={"the submit button","Enter in the field","an image button",
                                      "a button aimed at _blank","Enter in a field with a submit button"};
    static const char *const refused_line="FAILED sandbox: a form's submission (the sandbox has no allow-forms)";
    char name[240], what[240];
    for (int scripted=0;scripted<2;scripted++)
        for (int forms=0;forms<2;forms++)
            for (int kind=0;kind<5;kind++) {
                static char child[1024], html[1024];
                snprintf(child,sizeof(child),"<style>html,body{margin:0}input{display:block;width:100px;height:25px;"
                         "margin:0;border:0}</style><p id=log style=position:absolute;left:300px;top:0></p>"
                         "<script>document.addEventListener('submit',function(){var o=document.getElementById('log');"
                         "o.textContent+='submit'})</script>"
                         "<form action=/send%s><input id=f name=q value=v>%s</form>",
                         kind==3 ? " target=_blank" : "",
                         kind==0 || kind>=3 ? "<input type=submit id=s>" : kind==2 ? "<input type=image alt=go id=s>" : "");
                fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,child);
                /* An image button's point goes with it, as 0,0 (DEBTS.md). */
                const char *to=kind==2 ? "https://fixture.test/send?q=v&x=0&y=0" : "https://fixture.test/send?q=v";
                fake_answer(NULL,to,204,"","");
                snprintf(html,sizeof(html),FI_PARENT "<iframe id=a sandbox='allow-same-origin%s%s' src=f.html></iframe>",
                         scripted ? " allow-scripts allow-popups allow-popups-to-escape-sandbox" : "",
                         forms ? " allow-forms" : "");
                probe_modern_off=!modern;
                frames_load_page(html,"https://fixture.test/page",true);
                probe_modern_off=false;
                fi_settle();
                fi_settle();
                Page *a=frames_of(&g.page,"a");
                unsigned long refused=frames_record_times(refused_line);
                /* _blank under `popups = off` is sent in place and counted
                 * (s_aimed_in_place), so that it was aimed at a window shows. */
                links_popups_t popups=s_popups;
                if (kind==3) s_popups=LINKS_POPUPS_OFF;
                uint64_t in_place=s_aimed_in_place;
                fi_ui_click(110,60);
                if (kind==1 || kind==4) fi_key('\r'); else fi_ui_click(110,85);
                fi_settle();
                bool heard=a!=NULL && fi_log_is(a,"submit");
                unsigned long now_refused=frames_record_times(refused_line);
                int sent=fi_asked(to);
                s_popups=popups;
                /* With allow-forms a scripted frame
                 * hears its submit, but for the classic input's image
                 * button, whose click yonder sends with no submit event
                 * (frame_click_default). */
                bool hears=scripted && (modern || kind!=2);
                bool ok=forms ? now_refused==refused && heard==hears && sent==1 &&
                                s_aimed_in_place==in_place+(kind==3 ? 1u : 0u)
                              : now_refused==refused+1 && !heard && sent==0 && s_aimed_in_place==in_place;
                snprintf(what,sizeof(what),"%s in a sandboxed frame%s %s: %s",kinds[kind],
                         scripted ? " that runs scripts" : " that runs none", forms ? "with allow-forms" : "without",
                         forms ? "sends the form, once" : "submits nothing, fires no submit, one line on the record");
                check(a!=NULL && ok,fi_name(name,sizeof(name),what));
                if (a==NULL || !ok)
                    fprintf(stderr,"%s: to %s heard [%s] refused %lu->%lu sent %d in place %lu->%lu\n",name,
                            nfake_requests>0 ? fake_requests[nfake_requests-1].url : "",
                            a!=NULL ? frames_text_in(a,"log") : "(no frame)",refused,now_refused,sent,(unsigned long)in_place,(unsigned long)s_aimed_in_place);
                if (g.stream.active) stream_drop();
                if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
                frames_load_drop();
            }
}

/* A submit button and a field in no form have no submission for that
 * sandbox to refuse: the button's click and Enter in the field send nothing
 * and put no such line on the record, in a frame whose scripts run and in
 * one whose sandbox refuses them, where the submission's door is asked. */
static void fi_sandbox_no_form(bool modern) {
    static const char *const child="<style>html,body{margin:0}input{display:block;width:100px;height:25px;margin:0;"
                                   "border:0}</style><input id=f name=q value=v><input type=submit id=s>";
    char name[240], what[240], html[1024];
    for (int scripted=0;scripted<2;scripted++)
        for (int enter=0;enter<2;enter++) {
            fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,child);
            snprintf(html,sizeof(html),FI_PARENT "<iframe id=a sandbox='allow-same-origin%s' src=f.html></iframe>",
                     scripted ? " allow-scripts" : "");
            probe_modern_off=!modern;
            frames_load_page(html,"https://fixture.test/page",true);
            probe_modern_off=false;
            fi_settle();
            fi_settle();
            Page *a=frames_of(&g.page,"a");
            int asked=nfake_requests;
            fi_ui_click(110,60);
            if (enter) fi_key('\r'); else fi_ui_click(110,85);
            fi_settle();
            unsigned long refused=frames_record_times("FAILED sandbox: a form's submission (the sandbox has no allow-forms)");
            int sent=nfake_requests-asked;
            snprintf(what,sizeof(what),"%s in no form, in a sandboxed frame %s, without allow-forms: sends nothing, and "
                     "no refused submission is on the record",enter ? "Enter in a field" : "a submit button",
                     scripted ? "that runs scripts" : "that runs none");
            check(a!=NULL && refused==0 && sent==0,fi_name(name,sizeof(name),what));
            if (refused!=0 || sent!=0) fprintf(stderr,"%s: refused %lu sent %d\n",name,refused,sent);
            frames_load_drop();
        }
}

/* A reset button in no form resets nothing and fires no reset event, in a
 * frame and at the root, with scripts and without: the edit typed into the
 * field beside it, in no form either, stays. */
static void fi_reset_no_form(bool modern) {
    static const char *const fields="<input id=%sf value=v><input type=reset id=%ss>";
    static const char *const style="input{display:block;width:100px;height:25px;margin:0;border:0}";
    static const char *const heard="<script>addEventListener('reset',()=>{document.getElementById('%s').textContent"
                                   "+='reset'})</script>";
    char name[240], what[240], child[1024], html[2048], own[256], root[256], said[256];
    for (int on=0;on<2;on++) {
        snprintf(own,sizeof(own),fields,"","");
        snprintf(said,sizeof(said),heard,"log");
        snprintf(child,sizeof(child),"<style>html,body{margin:0}%s</style>%s<p id=log></p>%s",style,own,said);
        fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,child);
        snprintf(root,sizeof(root),fields,"r","r");
        snprintf(said,sizeof(said),heard,"out");
        snprintf(html,sizeof(html),FI_PARENT "<style>%s</style><div style=position:absolute;left:400px;top:20px>%s</div>"
                 "<iframe id=a src=f.html></iframe>%s",style,root,said);
        probe_modern_off=!modern;
        frames_load_page(html,"https://fixture.test/page",on);
        probe_modern_off=false;
        fi_settle();
        fi_settle();
        Page *a=frames_of(&g.page,"a");
        for (int at_root=0;at_root<2;at_root++) {
            Page *p=at_root ? &g.page : a;
            int32_t x=at_root ? 410 : 110, y=at_root ? 25 : 60;
            fi_view();
            fi_ui_click(x,y);
            fi_key('x');
            FormWidget *f=fi_widget(p,at_root ? "rf" : "f");
            char typed[64]="";
            if (f!=NULL) os64_strcopy(typed,sizeof(typed),f->text);
            fi_ui_click(x,y+25);
            fi_settle();
            f=fi_widget(p,at_root ? "rf" : "f");
            bool ok=f!=NULL && strlen(typed)==2 && os64_streq(f->text,typed) && (at_root ? fi_out_is("") : fi_log_is(a,""));
            snprintf(what,sizeof(what),"a reset button in no form, %s, scripts %s: resets nothing and fires no reset",
                     at_root ? "at the root" : "in a frame",on ? "on" : "off");
            check(ok,fi_name(name,sizeof(name),what));
            if (!ok) fprintf(stderr,"%s: typed [%s] left [%s]\n",what,typed,f!=NULL ? f->text : "(no widget)");
        }
        frames_load_drop();
    }
}

static void fi_form_door(bool modern) {
    static const char *const kinds[]={"Enter in an empty required field","Enter in a field with no form",
                                      "Enter where implicit submission is blocked",
                                      "the submit button on an empty required field","the submit button on a valid form",
                                      "an image button on a valid form",
                                      "a formnovalidate button on an empty required field"};
    char name[240], what[240];
    for (int on=0;on<2;on++)
        for (int kind=0;kind<FD_KINDS;kind++) {
            static char child[1024], html[2048];
            snprintf(child,sizeof(child),"<style>html,body{margin:0}input{display:block;width:100px;height:25px;"
                     "margin:0;border:0}</style>%s",fd_form(kind,""));
            fake_answer(NULL,"https://fixture.test/f.html",200,FI_HTML_TYPE,child);
            fake_answer(NULL,"https://fixture.test/send?q=v",200,FI_HTML_TYPE,"<p>sent</p>");
            snprintf(html,sizeof(html),FI_PARENT "<style>body>form input,body>div input{display:block;width:100px;"
                     "height:25px;margin:0;border:0}</style>%s<iframe id=a src=f.html></iframe>",fd_form(kind,"r"));
            probe_modern_off=!modern;
            frames_load_page(html,"https://fixture.test/page",on);
            probe_modern_off=false;
            fi_settle();
            fi_settle();
            Page *a=frames_of(&g.page,"a");
            bool button=kind>=FD_BUTTON_REQUIRED;
            /* The frame's first: f at 54..79 in it, s below. */
            fi_ui_click(110,60);
            if (button) fi_ui_click(110,85); else fi_key('\r');
            bool frame_focus=fi_focused(a,"f");
            char frame_status[sizeof(g.status_text)];
            memcpy(frame_status,g.status_text,sizeof(frame_status));
            fi_settle();
            int frame_times=fi_asked("https://fixture.test/send?");
            /* Then the root's: rf at 20..45, rs below. */
            fi_view();
            fi_ui_click(410,25);
            if (button) fi_ui_click(410,50); else fi_key('\r');
            bool root_focus=fi_focused(&g.page,"rf");
            bool same_status=os64_streq(frame_status,g.status_text);
            (void)loop_settle();
            bool root_sent=g.stream.active;
            /* What each would do, by the root's rule. */
            bool sends=kind==FD_BUTTON || kind==FD_IMAGE || kind==FD_FORMNOVALIDATE;
            const char *said=kind==FD_REQUIRED || kind==FD_BUTTON_REQUIRED ? "Please fill out this field."
                             : kind==FD_BLOCKED ? os64_page_reason_name(OS64_PAGE_REASON_IMPLICIT_BLOCKED)
                             : kind==FD_NO_FORM && !on ? os64_page_reason_name(OS64_PAGE_REASON_NO_FORM) : "";
            snprintf(what,sizeof(what),"%s in a frame, scripts %s: %s, as the root's beside it",kinds[kind],
                     on ? "on" : "off",sends ? "sent once into the frame" : "refused and said, nothing sent");
            bool ok=a!=NULL && frame_times==(sends ? 1 : 0) && root_sent==sends && (sends || same_status) &&
                    os64_streq(frame_status,sends ? "" : said) && frame_focus==!sends && root_focus==!sends;
            /* With the Modern Web's input and scripts the root's own click
             * on a control that sends its form starts no trip in this
             * fixture, so those cells judge the frame's half alone:
             * sent once, nothing said. */
            if (sends && on && modern)
                ok=a!=NULL && frame_times==1 && os64_streq(frame_status,"") && !frame_focus;
            check(ok,fi_name(name,sizeof(name),what));
            if (!ok)
                fprintf(stderr,"%s: frame focus %d status [%s] times %d; root focus %d sent %d same status %d\n",what,
                        frame_focus,frame_status,frame_times,root_focus,root_sent,same_status);
            if (g.stream.active) stream_drop();
            if (pool_work.job!=NULL) { yonder_trip_release(pool_work.job,NULL); memset(&pool_work,0,sizeof(pool_work)); }
            frames_load_drop();
        }
    /* A frame's script's submissions: the root's own are the scripts
     * suite's (requestSubmit()'s validation and submit; submit() sends,
     * "a form sent in onload"). The classic DOM has no constraint
     * validation, and the model judges a submitter's submission alone, so an
     * empty required field's requestSubmit() with none is sent there, as the
     * root's is. */
    const struct { const char *field, *call, *log, *sent, *what; } asks[]={
        {"required","f.requestSubmit()",modern ? "invalid|after" : "submit|after",modern ? NULL : "https://fixture.test/send?q=",
         modern ? "a frame's script's requestSubmit() on an empty required field fires invalid, no submit, and sends "
                  "nothing"
                : "a frame's script's requestSubmit() on an empty required field fires submit and sends the form"},
        {"value=v","f.requestSubmit()","submit|after","https://fixture.test/send?q=v",
         "a frame's script's requestSubmit() on a valid form fires submit and sends the form"},
        {"required","f.submit()","after","https://fixture.test/send?q=",
         "a frame's script's submit() fires neither invalid nor submit, and sends the form"},
    };
    for (size_t i=0;i<sizeof(asks)/sizeof(asks[0]);i++) {
        static char child[1024];
        snprintf(child,sizeof(child),"<p id=log></p><form action=/send><input name=q %s></form><script>"
                 "function L(s){var o=document.getElementById('log');o.textContent+=(o.textContent?'|':'')+s}"
                 "var f=document.forms[0];f.addEventListener('submit',function(){L('submit')});"
                 "f.elements[0].addEventListener('invalid',function(){L('invalid')});"
                 "setTimeout(function(){%s;L('after')},0)</script>",asks[i].field,asks[i].call);
        if (asks[i].sent!=NULL) fake_answer("GET",asks[i].sent,204,"","");
        Page *a=fi_page_around("","","https://fixture.test/f.html",child,modern);
        (void)loop_settle();
        fi_settle();
        bool ok=a!=NULL && fi_log_is(a,asks[i].log) && fi_asked("https://fixture.test/send")==(asks[i].sent!=NULL) &&
                (asks[i].sent==NULL || fi_asked(asks[i].sent)==1) && !g.stream.active &&
                os64_streq(g.page.way.url,"https://fixture.test/page");
        check(ok,fi_name(name,sizeof(name),asks[i].what));
        if (!ok) fi_report(asks[i].what,a);
        if (g.stream.active) stream_drop();
        frames_load_drop();
    }
}

/* A frame's widgets are clipped to what of its view its own bars leave
 * (frame_view_unbarred): a full-width button in a frame that scrolls down
 * stops short of the bar down its right edge. */
static void fi_bars(bool modern) {
    char name[240];
    Page *a=fi_page_around("","","https://fixture.test/f.html",
                           FI_W_CHILD "<input id=w type=button value=w style=width:100%><div style=height:600px></div>"
                           "<p id=log></p>",modern);
    FormWidget *w=fi_widget(a,"w");
    check(w!=NULL && !w->w->hidden && w->w->bounds.w==200 && w->w->clip.x==104 && w->w->clip.w==200-BOX_BAR &&
          w->w->clip.y==54 && w->w->clip.h==100,
          fi_name(name,sizeof(name),"a full-width button in a scrolling frame is clipped short of the frame's bar"));
    if (w!=NULL && w->w->clip.w!=200-BOX_BAR)
        fprintf(stderr,"barred button: %dx%d clip %d,%d %dx%d\n",w->w->bounds.w,w->w->bounds.h,w->w->clip.x,
                w->w->clip.y,w->w->clip.w,w->w->clip.h);
    frames_load_drop();
}

/* "GOING" IS THE CHAIN'S (page_gone_for_input): a frame inside a frame
 * that goes is gone for input with it. Its field's input handler moving
 * the outer frame (re-inserted: going at once) leaves it no change and no
 * blur; its change handler doing so during Enter leaves it no submit and
 * sends nothing; a timer removing the outer frame while its
 * host is slow to depart leaves its field nothing to hear of what the
 * person does next. The outer frame moves when the root's `moveA` names
 * the event. */
static void fi_chain_inner(void) {
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,
                FI_W_CHILD "<form id=gf><input id=g1></form><p id=log></p><script>var g1=document.getElementById('g1');"
                "function moveA(type){if(top.moveA!==type)return;var a=top.document.getElementById('a');"
                "top.document.body.appendChild(a);a.contentWindow}"
                "g1.addEventListener('input',function(){L('input');moveA('input')});"
                "g1.addEventListener('change',function(){L('change');moveA('change')});"
                "g1.addEventListener('blur',function(){L('blur')});"
                "document.getElementById('gf').addEventListener('submit',function(){L('submit')})"
                "</script>");
}
static void fi_chain(bool modern) {
    char name[240];
    static const char outer[]=FI_W_CHILD "<iframe id=g src=g.html style=display:block;width:100px;height:30px;border:0>"
                              "</iframe><p id=log></p>";
    Page *a, *gf;
    /* The classic DOM makes no new window for an iframe re-inserted
     * (contentWindow), so only the Modern Web's marks it going in the task. */
    if (modern) {
        fi_chain_inner();
        a=fi_page_around("<script>var moveA='input'</script>","","https://fixture.test/f.html",outer,modern);
        gf=a!=NULL ? frames_of(a,"g") : NULL;
        fi_ui_click(110,60);
        check(gf!=NULL && fi_focused(gf,"g1"),fi_name(name,sizeof(name),"the inner frame's field has the focus"));
        fi_key('x');
        check(a!=NULL && a->frame_going && fi_log_is(gf,"input"),
              fi_name(name,sizeof(name),"the inner frame's input handler moves the outer frame, which goes"));
        fi_tab(false);
        fi_click(600,300);
        check(fi_log_is(gf,"input") && g.ui.focus==&g.view,
              fi_name(name,sizeof(name),"a frame inside a going frame hears no change and no blur"));
        if (!fi_log_is(gf,"input")) fi_report("inside a going frame",gf);
        fi_settle();
        frames_load_drop();

        fi_chain_inner();
        a=fi_page_around("<script>var moveA='change'</script>","","https://fixture.test/f.html",outer,modern);
        gf=a!=NULL ? frames_of(a,"g") : NULL;
        fi_ui_click(110,60);
        fi_key('x');
        fi_key('\r');
        check(a!=NULL && a->frame_going && fi_log_is(gf,"input|change") && s_pages_followed==0 &&
              frames_record_count("form refused")==0,
              fi_name(name,sizeof(name),"Enter in a frame inside a frame its change handler moves hears no submit and sends nothing"));
        if (!fi_log_is(gf,"input|change")) fi_report("Enter inside a going frame",gf);
        fi_settle();
        frames_load_drop();
    }

    fi_chain_inner();
    a=fi_page_around("<script>var moveA=false</script>","","https://fixture.test/f.html",outer,modern);
    gf=a!=NULL ? frames_of(a,"g") : NULL;
    fi_ui_click(110,60);
    check(gf!=NULL && fi_focused(gf,"g1"),fi_name(name,sizeof(name),"the slow frame's inner field has the focus"));
    if (gf==NULL || !fi_focused(gf,"g1")) fi_report("the slow frame's inner field",gf);
    uint64_t gid=gf!=NULL ? gf->identity : 0;
    frames_refuse_finish=1000000;
    check(frames_js("setTimeout(function(){document.getElementById('a').remove()},0)"),
          fi_name(name,sizeof(name),"a timer will remove the outer frame"));
    now_ms+=100;
    fi_settle();
    fi_settle();
    bool held=false;
    for (Page *c=g.page.first_child;c!=NULL;c=c->next_sibling) held=held || (c==a && c->frame_going);
    check(held && page_of_identity(gid)==gf,
          fi_name(name,sizeof(name),"the timer removed the outer frame, whose host is slow to depart, its inner frame with it"));
    if (!held || page_of_identity(gid)!=gf)
        fprintf(stderr,"slow outer frame: %s, inner %s\n",held ? "held" : "gone",page_of_identity(gid)==gf ? "here" : "gone");
    fi_key('y');
    fi_tab(false);
    fi_click(600,300);
    check(fi_log_is(gf,""),fi_name(name,sizeof(name),"the inner frame of a frame waiting to depart hears nothing the person does"));
    if (!fi_log_is(gf,"")) fi_report("inside a departing frame",gf);
    frames_refuse_finish=0;
    fi_settle();
    fi_settle();
    frames_load_drop();
}

/* A frame that navigates lets go of its own widgets' gestures and of no
 * other's: a press held elsewhere in the window stays held (the page's own
 * field's here, a widget libui holds as it holds the window's scroll bar,
 * which this harness's window does not build), and a press held on the
 * frame's own field ends. */
static void fi_drag(bool modern) {
    char name[240];
    fake_answer(NULL,"https://fixture.test/g.html",200,FI_HTML_TYPE,FI_W_CHILD "<input id=g1><p id=log></p>");
    Page *a=fi_page_around(FI_W_BEFORE,"","https://fixture.test/f.html",FI_W_CHILD "<input id=f1><p id=log></p>",modern);
    FormWidget *p1=fi_widget(&g.page,"p1");
    fi_ui_button(true,410,25);
    check(p1!=NULL && g.ui.grab==p1->w,fi_name(name,sizeof(name),"a press is held on the page's own field"));
    check(a!=NULL && frames_js("document.getElementById('a').setAttribute('src','g.html')"),
          fi_name(name,sizeof(name),"the frame navigates while the page's field is pressed"));
    fi_settle();
    fi_settle();
    a=frames_of(&g.page,"a");
    check(fi_widget(a,"g1")!=NULL && p1!=NULL && g.ui.grab==p1->w,
          fi_name(name,sizeof(name),"a frame navigating cuts off no press held elsewhere in the window"));
    fi_ui_button(false,410,25);
    FormWidget *g1=fi_widget(a,"g1");
    fi_ui_button(true,110,60);
    check(g1!=NULL && g.ui.grab==g1->w,fi_name(name,sizeof(name),"a press is held on the frame's field"));
    check(frames_js("document.getElementById('a').setAttribute('src','f.html')"),
          fi_name(name,sizeof(name),"the frame navigates while its field is pressed"));
    fi_settle();
    fi_settle();
    check(g.ui.grab==NULL,fi_name(name,sizeof(name),"a frame navigating ends the press held on its own field"));
    fi_ui_button(false,110,60);
    frames_load_drop();
}
