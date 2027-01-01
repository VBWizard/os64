/* Drive the same page ingress as native events, including libui defaults. */
static void pointer_window(uint8_t type, int x, int y, int button, unsigned buttons)
{
    g.running = true;
    g.root.bounds = g.view.bounds;
    g.view.cls = &kViewClass;
    check(os64_ui_on_gesture_cancel(&g.ui, pointer_widget_canceled), "pointer: native cancellation observer");
    os64_gui_event_t event = {.type=type, .mouse={.x=x,.y=y,.button=button,.buttons=buttons}};
    window_event(NULL,&event);
}
static void pointer_move(int x, int y, unsigned buttons)
{
    pointer_window(OS64_GUI_EVENT_MOUSE_MOVE,x,y,0,buttons);
}
/* An iframe's click, sandboxed or not: a stand-in (a box with no Page:
 * frames off) opens its source after the DOM click, a script's navigation
 * and a cancel or removal taking precedence; with frames on, a framed
 * iframe (a box with a Page, laid out or not,
 * loading or not) is in no link, and its click opens nothing but what the
 * parent's script asks. */
static void pointer_frame_cases(void)
{
    const char *handlers[] = {
        "", "e.preventDefault()", "e.target.remove()",
        "e.target.setAttribute('src','/changed')", "location.href='/chosen'",
        "e.target.removeAttribute('src')", "e.target.setAttribute('src','')"
    };
    const char *destinations[] = {"/frame-source",NULL,NULL,"/changed","/chosen",NULL,NULL};
    for (unsigned sandboxed=0;sandboxed<2;sandboxed++)
    for (unsigned i=0;i<sizeof(handlers)/sizeof(handlers[0]);i++) {
        char html[1024];
        snprintf(html,sizeof(html),"<iframe id=f width=200 height=100 src=/frame-source%s></iframe>"
            "<p id=out>0</p><script>var n=0;document.getElementById('f').onclick=e=>{"
            "document.getElementById('out').textContent=String(++n);%s};</script>",sandboxed ? " sandbox" : "",handlers[i]);
        loop_page(html);
        check(loop_settle() && g.page.tree!=NULL,"pointer frame: fixture arrives");
        bool framed=s_frames_switch;
        check(framed ? g.page.first_child!=NULL : g.page.first_child==NULL,
              "pointer frame: an iframe has a Page with frames on, a sandboxed one included");
        input_click_at("f");
        check(probe_text_is("out","1"),"pointer frame: exactly one DOM click");
        if(framed && i!=4) {
            check(!g.stream.active && g.asker!=ASK_REQUEST,
                  "pointer frame: a framed iframe's click opens nothing, frames on");
        } else if(destinations[i]) {
            char expected[128];snprintf(expected,sizeof(expected),"http://fixture.test%s",destinations[i]);
            const yonder_trip_t *trip=pool_work.job;
            check(g.stream.active && trip && os64_streq(trip->url,expected),
                  "pointer frame: source follows after click, with mutation and script-navigation precedence");
            if(i==0 && trip) check(trip->metadata.activation,"pointer frame: source navigation is user initiated");
        } else check(!g.stream.active,"pointer frame: cancellation/removal prevents source navigation");
        loop_drop();
    }
    for (int off=0;off<2;off++) {
        loop_modern_off=off;
        loop_page("<frameset><frame id=f src=/legacy-frame></frameset>");
        check(loop_settle() && g.page.tree!=NULL,"pointer frame: frameset arrives");
        input_click_at("f");
        const yonder_trip_t *trip=pool_work.job;
        check(g.stream.active && trip && os64_streq(trip->url,"http://fixture.test/legacy-frame"),
              "pointer frame: FRAME source opens with Modern Web on and off");
        loop_drop();
    }
    loop_modern_off=false;
    for (unsigned sandboxed=0;sandboxed<2;sandboxed++) {
        loop_page(sandboxed ? "<iframe id=f sandbox src=#destination></iframe><p id=destination>here</p>"
                            : "<iframe id=f src=#destination></iframe><p id=destination>here</p>");
        check(loop_settle() && g.page.tree!=NULL,"pointer frame: same-document source arrives");
        bool framed=s_frames_switch;
        input_click_at("f");
        if(framed)
            check(!g.stream.active && strstr(g.page.way.url,"#destination")==NULL && scripts_live(),
                  "pointer frame: a framed fragment source's click moves the parent nowhere, frames on");
        else
            check(!g.stream.active && strstr(g.page.way.url,"#destination") && scripts_live(),
                  "pointer frame: fragment source runs outside the completed input task");
        loop_drop();
    }
}
static void pointer_disabled_fieldsets(void)
{
    const char *cases[]={
        "<fieldset disabled>%s</fieldset>",
        "<fieldset disabled><legend><span>%s</span></legend></fieldset>",
        "<fieldset disabled><legend>first</legend><legend>%s</legend></fieldset>",
        "<fieldset disabled><legend>outer first</legend><fieldset><legend>%s</legend></fieldset></fieldset>",
        "<fieldset disabled><legend><fieldset disabled><legend>%s</legend></fieldset></legend></fieldset>",
        "<fieldset disabled><legend><fieldset disabled>%s</fieldset></legend></fieldset>"};
    for(unsigned radio=0;radio<2;++radio)for(unsigned i=0;i<6;++i) {
        char control[128],group[512],html[1400];
        snprintf(control,sizeof(control),"<input id=c type=%s name=g>",radio?"radio":"checkbox");
        snprintf(group,sizeof(group),cases[i],control);
        snprintf(html,sizeof(html),"<input id=other type=radio name=g checked>%s<p id=out>0</p>"
            "<script>var c=document.getElementById('c'),count=0;"
            "c.oninput=c.onchange=()=>document.getElementById('out').textContent=String(++count);"
            "if(c.type==='checkbox')c.indeterminate=true;</script>",group);
        probe_page(html,true);script_turn();ui_click_on("c");
        bool expected=i==1||i==4,checked=false,other=false,indeterminate=false;
        os64_page_state_t *state=os64_page_shared_state(page_model(&g.page));
        check(os64_page_node_checked(state,probe_id("c"),&checked)==0 && checked==expected &&
              probe_field("c")->u.check.checked==expected,
              "pointer: checkbox/radio native activation honors fieldsets and first-legend exceptions");
        check(probe_text_is("out",expected?"2":"0"),
              "pointer: fieldset-disabled controls emit no input/change events");
        if(radio)check(os64_page_node_checked(state,probe_id("other"),&other)==0 && other==!expected,
              "pointer: a disabled radio does not clear its enabled group peer");
        else check(os64_page_node_indeterminate(state,probe_id("c"),&indeterminate)==0 && indeterminate==!expected,
              "pointer: disabled checkbox preactivation preserves indeterminate");
        probe_drop();
    }
    for(unsigned disabled=0;disabled<2;++disabled) {
        char html[700];snprintf(html,sizeof(html),
            "<fieldset id=f %s><input id=c type=checkbox></fieldset>"
            "<script>var f=document.getElementById('f'),c=document.getElementById('c');"
            "c.onpointerdown=()=>f.disabled=%s;</script>",disabled?"disabled":"",disabled?"false":"true");
        probe_page(html,true);script_turn();ui_click_on("c");
        check(probe_field("c")->u.check.checked==(disabled!=0),
              "pointer: activation observes fieldset changes made during pointerdown");
        probe_drop();
    }
}
static void pointer_link_policy(void)
{
    /* Mode 3 is an iframe, mode 4 a sandboxed one: with frames off each
     * is a stand-in whose downgrade is judged, and with frames on each is
     * a frame and opens nothing. */
    for (int mode=0;mode<5;mode++) {
        loop_asked=loop_final="https://fixture.test/page";
        loop_encrypted=true;
        const char *scripts[]={"", "setTimeout(()=>document.getElementById('link').click(),100)",
            "document.getElementById('link').onclick=e=>{e.preventDefault();location.href='http://fixture.test/script'}", "", ""};
        char html[600];
        snprintf(html,sizeof(html),"%s<script>%s</script>",mode==3 ?
            "<iframe id=link width=200 height=100 src=http://fixture.test/source></iframe>" : mode==4 ?
            "<iframe id=link sandbox width=200 height=100 src=http://fixture.test/source></iframe>" :
            "<a id=link href=http://fixture.test/destination>Go</a>",scripts[mode]);
        loop_page(html);
        check(loop_settle() && g.page.tree!=NULL,"pointer: encrypted link fixture arrives");
        if(mode==1) { now_ms+=200;script_turn(); }
        if(mode!=1) input_click_at("link");
        if(mode>=3 && s_frames_switch) {
            check(g.page.first_child!=NULL && g.asker!=ASK_REQUEST && !g.stream.active,
                  "pointer: a framed iframe's click asks nothing and opens nothing, frames on");
        } else if(mode==1 || mode==2) {
            if(g.asker!=ASK_REQUEST || g.stream.active)
                fprintf(stderr,"link policy mode=%d asker=%d stream=%d url=%s\n",mode,g.asker,g.stream.active,
                        pool_work.job ? ((const yonder_trip_t *)pool_work.job)->url : "-");
            check(g.asker==ASK_REQUEST && !g.stream.active,
                  "pointer: script-initiated downgrade retains confirmation, including inside native click");
        } else {
            const yonder_trip_t *trip=pool_work.job;
            check(g.asker!=ASK_REQUEST && g.stream.active && trip && trip->metadata.activation &&
                  os64_streq(trip->url,mode>=3 ? "http://fixture.test/source" : "http://fixture.test/destination"),
                  "pointer: native link/frame downgrade follows without a script-navigation prompt");
        }
        bar_forget();
        loop_drop();
    }
    loop_asked=loop_final=NULL;loop_encrypted=false;
}
static void pointer_chrome_motion(void)
{
    for (int capture=0;capture<2;capture++) {
        char html[1000];snprintf(html,sizeof(html),"<!doctype html><style>body{margin:0}#pad{width:100px;height:80px}</style>"
            "<div id=pad></div><p id=out></p><p id=left>-</p><script>var p=document.getElementById('pad'),log=[];"
            "document.documentElement.onpointerleave=()=>document.getElementById('left').textContent='left';"
            "function note(e){log.push(e.type+':'+(e.target===window?'window':e.target.id||e.target.nodeName));"
            "document.getElementById('out').textContent=log.join('|')}"
            "window.onpointermove=window.onmousemove=note;"
            "p.onpointerout=p.onpointerleave=p.onmouseout=p.onmouseleave=note;"
            "p.onpointerdown=()=>{log=[];if(%d)p.setPointerCapture(1)};</script>",capture);
        probe_page(html,true);
        script_turn();
        pointer_move(10,10,0);
        pointer_move(10,-10,0);
        pointer_move(40,-10,0);
        pointer_move(40,610,0);
        check(probe_text_is("out","pointermove:pad|mousemove:pad|pointerout:pad|pointerleave:pad|mouseout:pad|mouseleave:pad"),
              "pointer: idle chrome motion emits viewport exit boundaries without window move events");
        /* Leaving the view leaves <html> too (kit frames-f3/click
         * CLICK2_STATE.md § B2): the sample from outside hits nothing. */
        check(probe_text_is("left","left"),"pointer: idle motion past the view's edge leaves <html>");
        pointer_move(10,10,0);
        check(strstr(probe_text_of("out"),"mouseleave:pad|pointermove:pad|mousemove:pad")!=NULL,
              "pointer: viewport reentry resumes movement");
        pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
        pointer_move(10,-10,1);
        pointer_move(40,-10,1);
        check(strstr(probe_text_of("out"),capture ?
              "pointermove:pad|mousemove:pad|pointermove:pad|mousemove:pad" :
              "pointermove:HTML|mousemove:HTML|pointermove:HTML|mousemove:HTML")!=NULL,
              "pointer: active captured and uncaptured drags retain outside movement, an uncaptured one at <html>");
        pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,40,-10,0,0);
        probe_drop();
    }
}
/* ONE INPUT, ONE STAMP (CLOCKS.md § 4): every DOM event a person's press
 * makes carries the instant yonder took it, so the pointer's, the mouse's
 * and the click's timeStamps agree, while what the input causes (a field's
 * `input`) is stamped when it is made. The clock moves a millisecond at
 * every read, so a second read would show. */
static void pointer_clock_cases(void)
{
    probe_page("<!doctype html><style>body{margin:0}#pad{width:100px;height:80px}</style>"
        "<div id=pad></div><input id=t><p id=out>-</p><script>var pad=document.getElementById('pad'),s={};"
        "for(let type of ['pointerdown','mousedown','pointerup','mouseup','click'])"
        "pad.addEventListener(type,e=>{s[type]=e.timeStamp;verdict()});"
        "var t=document.getElementById('t');for(let type of ['keydown','keypress','input'])"
        "t.addEventListener(type,e=>{s[type]=e.timeStamp;verdict()});"
        "function verdict(){document.getElementById('out').textContent="
        "s.pointerdown===s.mousedown&&s.pointerup===s.mouseup&&s.mouseup===s.click&&s.pointerdown<s.pointerup"
        "&&s.keydown===s.keypress&&s.input>s.keydown&&s.pointerdown>0&&s.pointerdown<=performance.now()"
        "?'one stamp':JSON.stringify(s)}</script>",true);
    check(script_turn(),"pointer clock: page initializes");
    now_step=1;
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    inputs_run();
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,0,0);
    inputs_run();
    os64_ui_set_focus(&g.ui,probe_field("t")->w);
    os64_gui_event_t key={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='a'}};
    window_event(NULL,&key);
    inputs_run();
    now_step=0;
    check(probe_text_is("out","one stamp"),"pointer clock: one input's events share its stamp; what it causes is later");
    if(!probe_text_is("out","one stamp")) fprintf(stderr,"pointer clock: %s\n",probe_text_of("out"));
    probe_drop();
}
/* A script run on the page by a javascript: address and a turn: the cases
 * have no frames, and this file is built by hosts without the frames
 * helpers. */
static void pointer_page_js(const char *code)
{
    char address[1024];
    snprintf(address,sizeof(address),"javascript:void(function(){%s}())",code);
    if (yonder_scripts_address(g.page.scripts,address,NULL)) (void)script_turn();
}
/* ONE INPUT, ONE STAMP with Modern Web off (CLOCKS.md § 4): a mouse's
 * events are yonder's own input queue's, and a release's mouseup and click
 * still share its instant. What moves under a resting pointer is no input
 * of the person's and is stamped as it is made: a scroll made outside any
 * window event, as a script's is, never with the instant of the input
 * before it, and the pointer entering the
 * window (the window's news), whose mouseout and mouseover are made one
 * after the other. What an input causes is stamped as it is made too: a
 * field's focus, which a Tab gives it, comes after the Tab's keydown. The
 * clock moves a millisecond at every read. */
static void pointer_clock_classic_cases(void)
{
    bool was_off=probe_modern_off;
    probe_modern_off=true;
    probe_page("<!doctype html><style>body{margin:0}div{height:300px}</style>"
        "<div id=a></div><div id=b></div><div id=c></div><div style=height:2000px></div><p id=out>-</p>"
        "<script>var s={};for(let id of ['a','b','c'])for(let type of ['mousedown','mouseup','click','mouseover','mouseout'])"
        "document.getElementById(id).addEventListener(type,e=>{s[type+':'+id]=e.timeStamp});</script>",true);
    check(script_turn(),"pointer clock classic: page initializes");
    now_step=1;
    pointer_move(10,10,0);
    inputs_run();
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    inputs_run();
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,0,0);
    inputs_run();
    /* The pointer rests at 10,10: a scroll made outside any window event,
     * as a script's is, puts b under it. */
    scroll_to(0,300);
    inputs_run();
    /* The window's news: the pointer is over its content at 10,310, c. */
    os64_gui_event_t entered={.type=OS64_GUI_EVENT_POINTER_STATE,.pointer={.x=10,.y=310,.inside=1}};
    window_event(NULL,&entered);
    inputs_run();
    now_step=0;
    pointer_page_js("document.getElementById('out').textContent="
        "s['mouseup:a']===s['click:a']&&s['mousedown:a']<s['mouseup:a']"
        "&&s['mouseover:b']>s['click:a']&&s['mouseout:b']<s['mouseover:c']?'stamped':JSON.stringify(s);");
    check(probe_text_is("out","stamped"),
          "pointer clock classic: a release's events share its stamp; a scroll's and the window's news are stamped as made");
    if(!probe_text_is("out","stamped")) fprintf(stderr,"pointer clock classic: %s\n",probe_text_of("out"));
    probe_drop();
    /* What a key causes is stamped when it is made: the focus a Tab gives
     * a field comes after the Tab's keydown. */
    probe_page("<!doctype html><input id=f><p id=out>-</p>"
        "<script>var s={};document.addEventListener('keydown',e=>{s.keydown=e.timeStamp});"
        "document.getElementById('f').addEventListener('focus',e=>{s.focus=e.timeStamp});</script>",true);
    check(script_turn(),"pointer clock classic: the field's page initializes");
    os64_ui_set_focus(&g.ui,&g.view);
    inputs_run();
    g.running=true;
    now_step=1;
    os64_gui_event_t tab={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='\t'}};
    window_event(NULL,&tab);
    inputs_run();
    now_step=0;
    pointer_page_js("document.getElementById('out').textContent="
        "s.keydown>0&&s.focus>s.keydown?'stamped':JSON.stringify(s);");
    check(probe_text_is("out","stamped"),"pointer clock classic: what a key causes is stamped as it is made");
    if(!probe_text_is("out","stamped")) fprintf(stderr,"pointer clock classic: %s\n",probe_text_of("out"));
    probe_drop();
    probe_modern_off=was_off;
}
/* CLICK-1 (kit frames-f3/click DESIGN_STATE.md § C1.B and condition 2): a
 * pointer over none of a page's elements is heard at <html>, never the
 * window, and a press there still lets the focus go (FOCUS.md m10); a
 * Space's click on a checkbox counts no click (T4: detail 0, pointerId -1,
 * pointerType ""), as Chrome 159's does, and a mouse's click on it one. */
static void pointer_chrome_targets(void)
{
    probe_page("<!doctype html><style>body{margin:0;height:100px}</style><input id=t><input id=c type=checkbox>"
        "<p id=out>-</p><script>var log=[];function note(e){log.push(e.type+':'+"
        "(e.target===window?'window':e.target.id||e.target.nodeName));document.getElementById('out').textContent=log.join('|')}"
        "for(let t of ['pointermove','mousemove','pointerdown','mousedown','click'])addEventListener(t,note);"
        "document.getElementById('c').addEventListener('click',e=>{log.push('box '+e.detail+' '+e.pointerId+' \"'+"
        "e.pointerType+'\" '+e.isTrusted);document.getElementById('out').textContent=log.join('|')});"
        "document.getElementById('t').focus();</script>",true);
    check(script_turn(),"pointer targets: page initializes");
    pointer_move(400,300,0);
    check(probe_text_is("out","pointermove:HTML|mousemove:HTML"),"pointer targets: a move over no element is heard at <html>");
    if(!probe_text_is("out","pointermove:HTML|mousemove:HTML")) fprintf(stderr,"pointer targets: %s\n",probe_text_of("out"));
    pointer_page_js("log=[];");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,400,300,0,1);
    inputs_run();
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,400,300,0,0);
    inputs_run();
    pointer_page_js("document.getElementById('out').textContent=log.join('|')+' '+"
        "(document.activeElement===document.body?'body':document.activeElement.id);");
    check(probe_text_is("out","pointerdown:HTML|mousedown:HTML|click:HTML body"),
          "pointer targets: a press over no element is heard at <html> and lets the focus go");
    if(!probe_text_is("out","pointerdown:HTML|mousedown:HTML|click:HTML body"))
        fprintf(stderr,"pointer targets: %s\n",probe_text_of("out"));
    pointer_page_js("log=[];document.getElementById('c').focus();");
    os64_ui_set_focus(&g.ui,probe_field("c")->w);
    os64_gui_event_t space={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii=' '}};
    window_event(NULL,&space);
    os64_gui_event_t up={.type=OS64_GUI_EVENT_KEY_UP,.key={.ascii=' '}};
    window_event(NULL,&up);
    inputs_run();
    check(strstr(probe_text_of("out"),"box 0 -1 \"\" true")!=NULL,"pointer targets: a Space's click counts no click");
    if(strstr(probe_text_of("out"),"box 0 -1 \"\" true")==NULL) fprintf(stderr,"pointer targets: %s\n",probe_text_of("out"));
    /* The person's click on the same box with the mouse counts one click. */
    pointer_page_js("log=[];");
    ui_click_on("c");
    inputs_run();
    const char *box=strstr(probe_text_of("out"),"box ");
    bool one=box!=NULL && strncmp(box,"box 1 ",6)==0 && strstr(box+4,"box ")==NULL;
    check(one,"pointer targets: a mouse's click on a box counts one click");
    if(!one) fprintf(stderr,"pointer targets: %s\n",probe_text_of("out"));
    probe_drop();
}
/* A page that changes under a still pointer (kit frames-f3/click
 * CLICK2_STATE.md §§ B8 to B10, Chrome 159's c2 capture, phases insert,
 * anim and scroll): the re-hit a frame later sends the boundary events,
 * with no sample between. */
static void pointer_still_cases(void)
{
    static const struct { const char *change, *log, *name; } kCases[] = {
        {"var d=document.createElement('div');d.id='new';d.className='box';area.appendChild(d)",
         "over:area|out:area|over:new", "pointer: an element inserted under a still pointer is entered (B8)"},
        {"area.style.transform='translateX(300px)'",
         "over:area|out:area|over:body", "pointer: a box a transform moves from under the pointer is left (B9)"},
        {"scrollTo(0,300)",
         "over:area|out:area|over:low", "pointer: a scroll under a still pointer moves it to what is under it (B10)"},
    };
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++) {
        char html[1400];
        snprintf(html, sizeof(html), "<!doctype html><style>body{margin:0;height:3000px}"
            ".box,#area{position:absolute;left:0;top:0;width:200px;height:100px}"
            "#low{position:absolute;left:0;top:300px;width:200px;height:100px}</style>"
            "<div id=area></div><div id=low></div><p id=out style='position:absolute;top:2000px'>-</p>"
            "<script>var area=document.getElementById('area'),log=[];"
            "for(const t of ['mouseover','mouseout'])document.addEventListener(t,e=>{"
            "log.push(t.slice(5)+':'+(e.target.id||e.target.localName));"
            "document.getElementById('out').textContent=log.join('|')});"
            "setTimeout(()=>{%s},100);</script>", kCases[i].change);
        probe_page(html, true);
        script_turn(); pointer_move(10, 10, 0);
        now_ms += 200;
        for (int k = 0; k < 6; k++) { host_frame(); script_turn(); frame_close(); now_ms += 20; }
        if (!probe_text_is("out", kCases[i].log)) fprintf(stderr, "%s: %s\n", kCases[i].name, probe_text_of("out"));
        check(probe_text_is("out", kCases[i].log), kCases[i].name);
        probe_drop();
    }
}
/* A press on a disabled control (CLICK2_STATE.md § B13): its pointer
 * events and no mouse press, release or click, and the focused element
 * let go, nothing focused in its place. */
static void pointer_disabled_press(void)
{
    /* The button disabled by its own attribute, by its fieldset (the
     * c2 run's kind-dk4b), and a span inside a disabled button: each press
     * is pointer events alone, and lets the focused field go. */
    static const struct { const char *markup, *hit; } kinds[] = {
        {"<button id=d disabled>d</button>", "d"},
        {"<fieldset disabled style='margin:0;padding:0;border:0'><button id=d>d</button></fieldset>", "d"},
        {"<button id=d disabled><span id=s style='display:block;width:100px;height:30px'>s</span></button>", "s"},
    };
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        char html[1400], want[96];
        snprintf(html, sizeof(html),
            "<!doctype html><style>body{margin:0}#t,#d{position:absolute;left:0;width:100px;height:30px}"
            "#t{top:0}#d{top:100px;padding:0}</style><input id=t>%s"
            "<p id=out style='position:absolute;top:300px'>-</p><script>var log=[];"
            "function note(s){log.push(s);document.getElementById('out').textContent=log.join('|')}"
            "for(const t of ['pointerdown','mousedown','pointerup','mouseup','click'])"
            "document.addEventListener(t,e=>note(t+':'+e.target.id));"
            "document.getElementById('t').onblur=()=>note('blur:t');</script>", kinds[k].markup);
        snprintf(want, sizeof(want), "pointerdown:%s|blur:t|pointerup:%s|active:body", kinds[k].hit, kinds[k].hit);
        probe_page(html, true);
        script_turn();
        pointer_page_js("document.getElementById('t').focus()");
        inputs_run();
        pointer_move(10, 110, 0);
        pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN, 10, 110, 0, 1);
        pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP, 10, 110, 0, 0);
        inputs_run();
        pointer_page_js("note('active:'+(document.activeElement&&document.activeElement.localName))");
        if (!probe_text_is("out", want))
            fprintf(stderr, "pointer: disabled press %zu: %s\n", k, probe_text_of("out"));
        check(probe_text_is("out", want),
              "pointer: a disabled control's press is no mouse press, and lets the focused field go (B13)");
        probe_drop();
    }
}
static void pointer_window_cases(void)
{
    pointer_still_cases();
    pointer_disabled_press();
    pointer_chrome_targets();
    pointer_clock_cases();
    pointer_clock_classic_cases();
    pointer_link_policy();
    pointer_chrome_motion();
    pointer_disabled_fieldsets();
    probe_page("<!doctype html><style>body{margin:0}#pad{width:100px;height:80px;background:green}</style>"
        "<div id=pad></div><p id=out>-</p><script>var pad=document.getElementById('pad'),log=[];"
        "function note(e){log.push(e.type+':'+e.target.id+':'+e.buttons);document.getElementById('out').textContent=log.join('|')}"
        "for(let type of ['pointerdown','pointermove','pointerup','pointercancel','lostpointercapture','click'])pad.addEventListener(type,note);"
        "pad.onpointerdown=e=>{pad.setPointerCapture(e.pointerId);e.preventDefault()};</script>",true);
    check(script_turn(),"pointer: capture page initializes");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    pointer_move(500,300,1);
    g.bar.up = true;
    g.qpanel.bounds = (os64_gui_rect_t){0,-30,800,30};
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,20,-10,0,0);
    g.bar.up = false;
    check(probe_text_is("out","pointerdown:pad:1|pointermove:pad:1|pointerup:pad:0|lostpointercapture:pad:0|click:pad:0"),
          "pointer: native captured release and click survive release over the question bar");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    g.page.diag=yonder_diag_new("https://fixture.test/pointer",1,0);
    check(g.page.diag!=NULL,"pointer: input-loss diagnostic allocated");
    os64_gui_event_t lost={.type=OS64_GUI_EVENT_INPUT_LOST}; window_event(NULL,&lost);
    check(os64_streq(yonder_diag_fact_value(g.page.diag,"pointer input"),
          "native input queue lost events; active gesture canceled"),
          "pointer: input loss records why an active stroke was canceled");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,0,0);
    check(strstr(probe_text_of("out"),"pointercancel:pad:")!=NULL,
          "pointer: input loss cancels capture through window ingress");
    probe_drop();

    probe_page("<input id=c type=checkbox><button id=b>button</button><p id=out>-</p>"
        "<script>var count=0;document.getElementById('c').onclick=e=>{document.getElementById('out').textContent="
        "'checked:'+e.target.checked+':'+e.constructor.name};"
        "document.getElementById('b').onclick=e=>{document.getElementById('out').textContent='button:'+(++count)};</script>",true);
    script_turn();
    ui_click_on("c");
    check(probe_text_is("out","checked:true:PointerEvent") && probe_field("c")->u.check.checked,
          "pointer: checkbox preactivation and native widget agree");
    ui_click_on("b");
    check(probe_text_is("out","button:1"),"pointer: native button dispatches one click");
    probe_drop();

    probe_page("<!doctype html><style>body{margin:0}#pad{position:absolute;left:0;top:0;width:100px;height:80px}</style>"
        "<div id=pad></div><p id=out>-</p><script>var n=0,p=document.getElementById('pad');"
        "p.onpointerenter=()=>{document.getElementById('out').textContent='entered'};"
        "p.onpointerleave=()=>{document.getElementById('out').textContent='left'};"
        "setTimeout(()=>p.style.left='200px',100);</script>",true);
    script_turn();pointer_move(10,10,0);
    check(probe_text_is("out","entered"),"pointer: native entry");
    now_ms+=200; for (int i=0;i<6;i++) { script_turn(); now_ms+=20; }
    check(probe_text_is("out","entered"),"pointer: the re-hit a moved layout owes waits for a frame");
    for (int i=0;i<6;i++) { host_frame(); script_turn(); frame_close(); now_ms+=20; }
    check(probe_text_is("out","left"),"pointer: moving layout under a stationary cursor dispatches leave (in a frame)");
    probe_drop();
    probe_page("<!doctype html><style>body{margin:0}#pad{width:100px;height:80px}</style>"
        "<div id=pad></div><p id=out></p><script>var p=document.getElementById('pad');"
        "p.onpointerdown=e=>{document.getElementById('out').textContent=[e.clientX,e.pageX,e.screenX,e.ctrlKey].join()};</script>",true);
    script_turn(); g.zoom=1500; g.sx=30; g.view.bounds.x=5;
    os64_gui_event_t fractional={.type=OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,
        .mouse={.x=15,.y=15,.button=0,.buttons=1,.modifiers=OS64_GUI_MOD_CTRL}};
    g.running=true;g.root.bounds=(os64_gui_rect_t){0,0,800,600};g.view.cls=&kViewClass;
    window_event(NULL,&fractional);
    check(probe_text_is("out","6.666666666666666,26.666666666666664,75,true"),
          "pointer: native coordinates retain zoom fractions, scroll, window origin and modifiers");
    fractional.type=OS64_GUI_EVENT_MOUSE_BUTTON_UP;fractional.mouse.buttons=0;window_event(NULL,&fractional);
    probe_drop();

    probe_page("<!doctype html><style>body{margin:0}#pad{position:absolute;left:0;top:0;width:100px;height:80px}</style>"
        "<div id=pad></div><p id=out data-hits=0 data-ticks=0></p><script>var p=document.getElementById('pad'),o=document.getElementById('out'),n=0,t=0;"
        "p.onpointerenter=()=>{p.style.left='200px';o.setAttribute('data-hits',++n)};"
        "p.onpointerleave=()=>{p.style.left='0px';o.setAttribute('data-hits',++n)};"
        "setInterval(()=>o.setAttribute('data-ticks',++t),10);</script>",true);
    script_turn();pointer_move(10,10,0);
    for(int i=0;i<6;i++) {
        now_ms+=20;
        int before=atoi(os64_html_attr(probe_id("out"),"data-hits")->value);
        script_turn();
        int after=atoi(os64_html_attr(probe_id("out"),"data-hits")->value);
        check(after-before<=1,"pointer: one self-moving boundary pass per rendering opportunity");
        script_turn();
        check(atoi(os64_html_attr(probe_id("out"),"data-hits")->value)==after,
              "pointer: stationary rehit does not spin at an unchanged clock");
    }
    check(atoi(os64_html_attr(probe_id("out"),"data-ticks")->value)>0,
          "pointer: timers progress beside a self-moving boundary listener");
    probe_drop();

    probe_page("<!doctype html><style>body{margin:0}a{display:block;width:100px;height:80px}</style>"
        "<a id=a rel=noreferrer href=/before>menu</a><p id=out>-</p><script>var a=document.getElementById('a'),log=[];"
        "a.onpointerdown=e=>{e.preventDefault();a.setPointerCapture(e.pointerId);a.href='/after';"
        "log.push('down');document.getElementById('out').textContent=log.join()};"
        "a.onpointercancel=e=>{log.push('cancel');document.getElementById('out').textContent=log.join()};"
        "a.onauxclick=e=>{document.getElementById('out').textContent='BAD auxclick'};</script>",true);
    script_turn();
    g.menus=(os64_ui_menu_session_t *)(uintptr_t)1;
    for (int i=0;i<CONTEXT_MENUS;i++) g.context_menus[i]=(os64_ui_menu_model_t *)(uintptr_t)1;
    unsigned menus=yonder_host_list.menus;
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,OS64_GUI_MOUSE_RIGHT,2);
    check(probe_text_is("out","down,cancel") && yonder_host_list.menus==menus+1,
          "pointer: eligible right press delivers down and cancel before opening the native menu");
    check(strstr(g.context_link,"/before")!=NULL,
          "pointer: menu address is captured before the press listener rewrites the link");
    check(g.context_link_word==WAY_POLICY_NO_REFERRER && g.context_picture_word==WAY_POLICY_UNSAID,
          "pointer: the menu keeps the referrer policy its link says, for a Save of it");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,OS64_GUI_MOUSE_RIGHT,0);
    check(probe_text_is("out","down,cancel"),"pointer: menu release tail cannot emit auxclick");
    g.menus=NULL;
    memset(g.context_menus,0,sizeof(g.context_menus));
    os64_free(g.context_page); g.context_page=NULL;  /* the menu's page address, as yonder's exit frees it */
    probe_drop();

    probe_page("<input id=c type=checkbox><p id=out>-</p>"
        "<script>document.getElementById('c').onpointerdown=e=>e.target.disabled=true;</script>",true);
    script_turn();ui_click_on("c");
    check(!probe_field("c")->u.check.checked && g.ui.grab==NULL,
          "pointer: a control disabled during pointerdown cannot take the native grab or activate");
    probe_drop();

    probe_page("<!doctype html><style>body{margin:0}#pad{width:100px;height:80px}</style>"
        "<div id=pad></div><script>document.getElementById('pad').onpointerdown=e=>{"
        "e.preventDefault();e.target.setPointerCapture(e.pointerId)};</script>",true);
    script_turn();pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    page_departs();probe_drop();
    probe_page("<!doctype html><style>body{margin:0}#pad{width:100px;height:80px}</style>"
        "<div id=pad></div><p id=out>-</p><script>var n=0,p=document.getElementById('pad');"
        "p.onpointerdown=()=>document.getElementById('out').textContent='down';"
        "p.onclick=()=>document.getElementById('out').textContent='click:'+(++n);</script>",true);
    script_turn();
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,OS64_GUI_MOUSE_MIDDLE,5);
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,OS64_GUI_MOUSE_MIDDLE,1);
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,OS64_GUI_MOUSE_LEFT,0);
    check(probe_text_is("out","-"),"pointer: a new document cannot inherit the old drag's chord or release");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,0,0);
    check(probe_text_is("out","click:1"),"pointer: a fresh press works after navigation drains the old gesture");
    probe_drop();

    probe_page("<!doctype html><style>body{margin:0}#pad{width:100px;height:80px}</style>"
        "<div id=pad></div><script>var p=document.getElementById('pad');p.onpointerdown=()=>{"
        "p.style.width='101px';p.offsetWidth};</script>",true);
    script_turn();
    geometry_layout_delay=((int64_t)g.script_ms+1000)*1000;
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,10,10,0,1);
    geometry_layout_delay=0;clock_us=10000000;
    check(!scripts_live() && s_pointer_draining,
          "pointer: a fatal pressed packet retains window-level tail draining after runtime retirement");
    pointer_window(OS64_GUI_EVENT_MOUSE_BUTTON_UP,10,10,0,0);
    check(!s_pointer_draining && g.ui.grab==NULL,"pointer: failed-runtime release drains without a native activation");
    probe_drop();

    pointer_frame_cases();

}
