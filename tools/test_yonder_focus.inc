/* THE FOCUS IN THE WINDOW (docs/design/pending/FOCUS.md §§ 3, 6 and 8):
 * what a script's focus() costs the window, the window following and
 * reconciling with libdom's focused element, and a person's presses and
 * keys. */

/* § 6's first count: a hundred focus() calls alternating between two
 * fields, with no focus rule in the sheets. Each call asks whether its
 * target is rendered, which brings the page's style current: the bits the
 * call before it moved are restyled as the UA ring alone reads them, kept
 * in the shown tree, the model never rebuilt, and nothing but the focus's
 * bits moved the document. The window follows once, to the last field's
 * widget. Then the hot paths a focus rides: a key with no press since,
 * and the window's loss and activation with nothing focused, cost nothing;
 * and with an element focused the loss leaves hasFocus() false and the
 * active element standing (j01). */
static void focus_count_case(void) {
    probe_page("<!doctype html><input id=a><input id=b><p id=warm onclick=\"document.getElementById('b').focus()\">"
        "warm</p><p id=go onclick=\"for(let i=0;i<100;i++)document.getElementById(i%2?'a':'b').focus()\">go</p>"
        "<p id=out onclick=\"document.activeElement.blur()\">out</p>"
        "<p id=ask onclick=\"document.getElementById('log').textContent=document.hasFocus()+' '+document.activeElement.id\">ask</p><p id=log></p>",true);
    script_turn();
    script_rebuild();
    inputs_run();
    /* One move first, so the tree measured from is a script's rebuild's,
     * laid out in the window's own environment, not the fixture's. */
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts,probe_id("warm"),&click,NULL,&outcome);
    script_rebuild();
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    script_rebuild();
    uint64_t beyond=os64_html_version_beyond_state(g.page.way.doc), version=os64_html_version(g.page.way.doc);
    const flow_tree_t *tree=g.page.tree;
    const os64_page_t *model=page_model(&g.page);
    yonder_scripts_dispatch(g.page.scripts,probe_id("go"),&click,NULL,&outcome);
    check(outcome.status==OS64_JS_OK && script_rebuild(),"focus count: the hundred calls run");
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a"),
          "focus count: the last call's field is focused");
    check(g.ui.focus==probe_field("a")->w,"focus count: the window follows to the last field's widget");
    script_rebuild();
    check(os64_html_version(g.page.way.doc)!=version && os64_html_version_beyond_state(g.page.way.doc)==beyond,
          "focus count: the focus's bits alone moved the document");
    check(page_model(&g.page)==model,"focus count: the model is never rebuilt");
    check(g.page.tree==tree && g.page.rendered_version==os64_html_version(g.page.way.doc),
          "focus count: each restyle is kept in the shown tree");
    uint64_t before=os64_html_version(g.page.way.doc);
    size_t made=attempts;
    os64_gui_event_t key={.type=OS64_GUI_EVENT_KEY_DOWN};
    focus_modality_note(&key);
    check(os64_html_version(g.page.way.doc)==before && attempts==made,
          "focus count: a key with no press since writes no change and allocates nothing");
    /* j01: without the GUI window's focus the page has none, and its
     * active element stands. */
    g.ui.window_blurred=true;
    focus_state_sync();
    yonder_scripts_dispatch(g.page.scripts,probe_id("ask"),&click,NULL,&outcome);
    const char *asked=probe_text_of("log");
    check(asked!=NULL && strcmp(asked,"false a")==0,"focus count: a window without the focus: hasFocus() false, activeElement a");
    g.ui.window_blurred=false;
    focus_state_sync();
    yonder_scripts_dispatch(g.page.scripts,probe_id("ask"),&click,NULL,&outcome);
    asked=probe_text_of("log");
    check(asked!=NULL && strcmp(asked,"true a")==0,"focus count: the window's focus back: hasFocus() true");
    yonder_scripts_dispatch(g.page.scripts,probe_id("out"),&click,NULL,&outcome);
    script_rebuild();
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    script_rebuild();
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL,"focus count: nothing is focused");
    before=os64_html_version(g.page.way.doc);
    made=attempts;
    g.ui.window_blurred=true;
    focus_state_sync();
    g.ui.window_blurred=false;
    focus_state_sync();
    check(os64_html_version(g.page.way.doc)==before && attempts==made,
          "focus count: the window's loss and activation with nothing focused cost nothing");
    probe_drop();
}

/* p01: a person's press on b whose mousedown a listener prevents leaves the
 * focus on a, with its caret where it was, and the next key types into a.
 * The press may move libui's focus inside it; the reconcile after the
 * press puts it back, ask or no ask (§ 3). */
static void focus_prevented_press_case(void) {
    probe_page("<input id=a><input id=b><p id=log>-</p>"
        "<script>document.getElementById('b').addEventListener('mousedown',e=>e.preventDefault());</script>",true);
    script_turn();
    ui_click_on("a");
    input_key('x');
    input_key('y');
    FormWidget *a=probe_field("a");
    size_t caret=a->u.field.cursor;
    ui_click_on("b");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a"),
          "focus prevented press: activeElement stays the field focused before");
    check(g.ui.focus==a->w && a->u.field.cursor==caret,
          "focus prevented press: the field keeps the keyboard focus and its caret");
    input_key('z');
    FormWidget *b=probe_field("b");
    if(!os64_streq(a->text,"xyz") || b->text[0]!='\0')
        fprintf(stderr,"focus prevented press: a [%s] b [%s]\n",a->text,b->text);
    check(os64_streq(a->text,"xyz") && b->text[0]=='\0',"focus prevented press: the next key types where it did");
    probe_drop();
}

/* p02: a press on b whose focus listener blurs it leaves nothing focused,
 * the view holding the keyboard focus, and the next key types nowhere. The
 * press reached a widget, so its focus is the widget's move and nothing
 * more: b hears one focus, not a second from the press's own steps. */
static void focus_refused_press_case(void) {
    probe_page("<input id=a><input id=b><p id=n>0</p>"
        "<script>document.getElementById('b').addEventListener('focus',function(){"
        "document.getElementById('n').textContent++;this.blur()});</script>",true);
    script_turn();
    ui_click_on("a");
    ui_click_on("b");
    const char *heard=probe_text_of("n");
    if(strcmp(heard,"1")!=0) fprintf(stderr,"focus refused press: %s focus events\n",heard);
    check(strcmp(heard,"1")==0,"focus refused press: the press on a widget moves the focus once");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL,
          "focus refused press: nothing is focused");
    check(g.ui.focus==&g.view,"focus refused press: the view holds the keyboard focus");
    input_key('y');
    check(probe_field("a")->text[0]=='\0' && probe_field("b")->text[0]=='\0',
          "focus refused press: the next key types into no field");
    probe_drop();
}

/* p03, the plain person's path: click a field, type, Tab to the next, type,
 * click empty page. The events in Chrome 159's order, the change before
 * the blur. */
static void focus_person_path_case(void) {
    probe_page("<input id=a><input id=b><p id=empty>empty</p><p id=log>-</p>"
        "<script>var log=[];function note(n){log.push(n);document.getElementById('log').textContent=log.join('|');}"
        "for(const id of ['a','b']){const c=document.getElementById(id);"
        "for(const t of ['focus','blur','focusin','focusout','change'])"
        "c.addEventListener(t,e=>note(t+' '+id+' '+(e.relatedTarget?e.relatedTarget.id:'-')))}</script>",true);
    script_turn();
    ui_click_on("a");
    input_key('x');
    input_key('\t');
    input_key('y');
    check(g.ui.focus==probe_field("b")->w,"person path: Tab takes the next field's widget");
    input_click_at("empty");
    const os64_html_node_t *focused=NULL;
    check(!yonder_scripts_focused(g.page.scripts,&focused) || focused==NULL,
          "person path: a press on empty page leaves nothing focused");
    const char *got=probe_text_of("log");
    const char *want="focus a -|focusin a -|change a -|blur a b|focusout a b|focus b a|focusin b a|"
                     "change b -|blur b -|focusout b -";
    if(strcmp(got,want)!=0) fprintf(stderr,"person path: %s\n",got);
    check(strcmp(got,want)==0,"person path: the events in other browsers' order, each change before its blur");
    probe_drop();
}

/* A key down and up at whatever holds the keyboard. */
static void focus_key_both(char ascii) {
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii=ascii}};
    if(!key_event(&ev)) os64_ui_dispatch(&g.ui,&ev);
    inputs_run();
    ev.type=OS64_GUI_EVENT_KEY_UP;
    if(!key_event(&ev)) os64_ui_dispatch(&g.ui,&ev);
    inputs_run();
}

/* A binding made after the person focused a field: a page with no script
 * whose textarea counts its characters on keyup. The first keyup makes the
 * runtime, which takes the window's focus with no events, so the field
 * keeps the keyboard, the second key types into it, and activeElement
 * names it. */
static void focus_late_binding_case(void) {
    probe_page("<textarea id=t onkeyup=\"document.getElementById('n').textContent="
               "this.value.length+' '+(document.activeElement===this)\"></textarea><p id=n>-</p>",true);
    /* Focused with no press (a press's pointer events would make the
     * runtime first, under the Modern Web), as Tab focuses it. */
    os64_ui_set_focus(&g.ui,probe_field("t")->w);
    inputs_run();
    const os64_html_node_t *focused=NULL;
    check(!yonder_scripts_focused(g.page.scripts,&focused),"late binding: no runtime before the first key");
    focus_key_both('a');
    focus_key_both('b');
    check(g.ui.focus==probe_field("t")->w,"late binding: the field keeps the keyboard");
    check(strcmp(probe_field("t")->text,"ab")==0,"late binding: both keys type into the field");
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("t"),
          "late binding: the binding knows the field is focused");
    const char *got=probe_text_of("n");
    if(strcmp(got,"2 true")!=0) fprintf(stderr,"late binding: %s\n",got);
    check(strcmp(got,"2 true")==0,"late binding: the counter counts both, and activeElement names the field");
    probe_drop();
}

/* A field focused before its page had a runtime keeps its `change`: the
 * window takes the value it holds as the one `change` is judged by, and the
 * binding a keyup makes later keeps it. Its only handler, onkeyup, installs
 * onchange; Tab away after typing hears one change with the typed value,
 * and after typing and taking it back again hears none. */
static void focus_late_change_case(bool edited) {
    probe_page("<input id=f onkeyup=\"this.onchange=()=>{const n=document.getElementById('n');"
               "n.textContent+=(n.textContent?'|':'')+'change '+this.value}\"><input id=g><p id=n></p>",true);
    os64_ui_set_focus(&g.ui,probe_field("f")->w);
    inputs_run();
    const os64_html_node_t *focused=NULL;
    check(!yonder_scripts_focused(g.page.scripts,&focused),"late change: no runtime before the first key");
    focus_key_both('x');
    if(!edited) focus_key_both('\b');
    os64_ui_set_focus(&g.ui,probe_field("g")->w);
    inputs_run();
    const char *got=probe_text_of("n"), *want=edited ? "change x" : "";
    if(strcmp(got,want)!=0) fprintf(stderr,"late change (%s): '%s'\n",edited?"edited":"unedited",got);
    check(strcmp(got,want)==0,edited ? "late change: the field left hears one change with its value"
                                     : "late change: the field left unedited hears none");
    probe_drop();
}

/* The page's log, its events and the element each happened at: the script's
 * text, for a page's one script (script_turn runs one). */
#define FOCUS_LOG_JS \
    "var log=[];const nm=n=>n?(n.id||n.nodeName.toLowerCase()):'-';" \
    "function note(s){log.push(s);document.getElementById('log').textContent=log.join('|');}" \
    "for(const t of ['focus','blur','keydown'])document.addEventListener(t,e=>note(t+' '+nm(e.target)+" \
    "(t==='keydown'?' '+e.key:' '+nm(e.relatedTarget))),true);"
#define FOCUS_PAGE_LOG "<script>" FOCUS_LOG_JS "</script>"

/* A script's focus() while the address field holds the keyboard: the
 * document's focus moves (a field, then a tabindex box) and the keyboard
 * stays in the address field. The window's focus is not the page's then
 * (FOCUS.md § 6), so the moves send no event, as Chrome sends none while
 * its address bar has the focus. A press on the box gives the page the
 * keyboard where the script left the focus: the window's focus coming
 * back sends the box its `focus` (no relatedTarget), and nothing more. */
static void focus_window_controls_case(void) {
    probe_page("<input id=f><div id=box tabindex=0>box</div><p id=go>go</p><p id=log>-</p>"
               "<script>" FOCUS_LOG_JS "document.getElementById('go').onclick=()=>{"
               "document.getElementById('f').focus();document.getElementById('box').focus()};</script>",true);
    script_turn();
    /* The probe's window has no bar: the address field is made, as the
     * window makes it, for this page. */
    os64_ui_textfield(&g.field,g.field_buf,sizeof(g.field_buf),NULL,NULL,NULL);
    os64_ui_add_child(&g.root,&g.field.w);
    os64_ui_set_focus(&g.ui,&g.field.w);
    inputs_run();
    check(g.ui.focus==&g.field.w,"window controls: the address field holds the keyboard");
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts,probe_id("go"),&click,NULL,&outcome);
    check(outcome.status==OS64_JS_OK && script_rebuild(),"window controls: the script runs");
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("box"),
          "window controls: the document's focus is the box");
    check(g.ui.focus==&g.field.w,"window controls: the address field keeps the keyboard");
    input_click_at("box");
    check(g.ui.focus==&g.view && yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("box"),
          "window controls: a press on the box gives the page the keyboard at the box");
    input_key('x');
    const char *got=probe_text_of("log"), *want="focus box -|keydown box x";
    if(strcmp(got,want)!=0) fprintf(stderr,"window controls: %s\n",got);
    check(strcmp(got,want)==0,"window controls: no event more for the press, and the key reaches the box");
    probe_drop();
}

/* A script click at `id`, its asks performed and the inputs run. */
static void focus_script_click(const char *id) {
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts,probe_id(id),&click,NULL,&outcome);
    if(script_rebuild()) asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
}

/* b01: host.blur() with the focus inside a delegating host's shadow tree
 * lets it go, and the window's keyboard leaves the shadow field's widget
 * for the view. */
static void focus_host_blur_case(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    probe_page("<div id=h></div><p id=fo>f</p><p id=bl>b</p><script>const h=document.getElementById('h');"
               "h.attachShadow({mode:'open',delegatesFocus:true}).innerHTML='<input>';"
               "document.getElementById('fo').onclick=()=>h.focus();"
               "document.getElementById('bl').onclick=()=>h.blur();</script>",true);
    script_turn();
    focus_script_click("fo");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused!=NULL && g.ui.focus!=&g.view &&
          page_widget_node(g.ui.focus)==focused,"host blur: the host's focus gives its shadow field the keyboard");
    focus_script_click("bl");
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL && g.ui.focus==&g.view,
          "host blur: host.blur() lets the field go, and the view takes the keyboard");
    probe_drop();
    s_shadow_dom=had;
}

/* A script's focus() on a box with no widget, from a field: the reconcile
 * gives the view the keyboard, and that move is the window's own, not a
 * person's, so the inputs run after it leave the box focused. */
static void focus_reconcile_seen_case(void) {
    probe_page("<input id=a><div id=box tabindex=0>box</div><p id=go>go</p>"
               "<script>document.getElementById('go').onclick=()=>document.getElementById('box').focus();</script>",true);
    script_turn();
    ui_click_on("a");
    focus_script_click("go");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("box") && g.ui.focus==&g.view,
          "reconcile seen: the box is focused and the view holds the keyboard");
    inputs_run();
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("box"),
          "reconcile seen: the inputs run after it leave the box focused");
    probe_drop();
}

/* A script's focus() on an audio with controls: its player is the widget
 * that stands for it, and takes the keyboard. */
static void focus_player_case(void) {
    probe_page("<input id=a><p><audio id=m controls src=a.mp3></audio></p><p id=go>go</p>"
               "<script>document.getElementById('go').onclick=()=>document.getElementById('m').focus();</script>",true);
    script_turn();
    ui_click_on("a");
    focus_script_click("go");
    const os64_html_node_t *focused=NULL;
    check(g.nplayers==1 && yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("m") &&
          g.ui.focus==&g.players[0]->p.w,"focus player: the audio's player takes the keyboard");
    probe_drop();
}

/* Tab, Shift+Tab with `shift`, as the window hands it. */
static void focus_tab(bool shift) {
    g.root.bounds=g.view.bounds; g.view.cls=&kViewClass; g.running=true;
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='\t',.modifiers=shift ? OS64_GUI_MOD_SHIFT : 0}};
    window_event(NULL,&ev);
    ev.type=OS64_GUI_EVENT_KEY_UP;
    window_event(NULL,&ev);
}

/* What Tab may land on is the document's answer: a control inside an inert
 * subtree has a widget, but the document refuses it, so Tab from the first
 * field passes over it to the third, and Shift+Tab comes back. */
static void focus_tab_refused_case(void) {
    probe_page("<input id=a><div inert><input id=mid></div><input id=c><script>void 0</script>",true);
    script_turn();
    ui_click_on("a");
    focus_tab(false);
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("c") &&
          g.ui.focus==probe_field("c")->w,"tab refused: Tab passes over the inert field to the third");
    focus_tab(true);
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a") &&
          g.ui.focus==probe_field("a")->w,"tab refused: Shift+Tab passes over it back to the first");
    probe_drop();
}

/* p04: a press on a span inside a tabindex box, which has no widget,
 * focuses the box, naming it as the field's relatedTarget; the view holds
 * the keyboard focus. A press on empty page then lets the box go. With the
 * Modern Web's input, and with the classic one (`classic`), where the view
 * takes the keyboard as the button goes down and the mousedown's own task
 * decides the focus after it; the classic DOM's events have no
 * relatedTarget. */
static void focus_box_press_case(bool classic) {
    probe_modern_off=classic;
    probe_page("<input id=a><div id=box tabindex=0><span id=inner>inner</span></div><p id=empty>empty</p>"
               "<p id=log>-</p>" FOCUS_PAGE_LOG,true);
    probe_modern_off=false;
    script_turn();
    ui_click_on("a");
    input_click_at("inner");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("box"),
          "focus box: a press on a span focuses its tabindex box");
    check(g.ui.focus==&g.view,"focus box: the view holds the keyboard focus");
    input_click_at("empty");
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL,
          "focus box: a press on empty page lets the box go");
    const char *got=probe_text_of("log");
    const char *want=classic ? "focus a -|blur a -|focus box -|blur box -" : "focus a -|blur a box|focus box a|blur box -";
    if(strcmp(got,want)!=0) fprintf(stderr,"focus box: %s\n",got);
    check(strcmp(got,want)==0,classic ? "focus box: p04's events with the classic input"
                                      : "focus box: p04's events, each relatedTarget named");
    probe_drop();
}

/* A press on text, where no widget is, whose mousedown a listener prevents
 * leaves the focus on the field: the field hears no blur, though the view
 * takes the keyboard as the button goes down with the classic input
 * (`classic`), and the next key types into it. */
static void focus_prevented_text_press_case(bool classic) {
    probe_modern_off=classic;
    probe_page("<input id=a><p id=stop>stop</p><p id=log>-</p><script>" FOCUS_LOG_JS
               "document.getElementById('stop').addEventListener('mousedown',e=>e.preventDefault())</script>",true);
    probe_modern_off=false;
    script_turn();
    ui_click_on("a");
    input_click_at("stop");
    const os64_html_node_t *focused=NULL;
    const char *got=probe_text_of("log");
    if(strcmp(got,"focus a -")!=0) fprintf(stderr,"focus prevented text press (%s): %s\n",classic?"classic":"modern",got);
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a") && strcmp(got,"focus a -")==0,
          classic ? "focus prevented text press: the field hears no blur, with the classic input"
                  : "focus prevented text press: the field hears no blur");
    input_key('z');
    check(os64_streq(probe_field("a")->text,"z"),"focus prevented text press: the next key types into the field");
    probe_drop();
}

/* p05 and p06: with the tabindex box focused, its keys are its own, and a
 * Space nobody prevents scrolls the page as it did with the body as
 * target; one the box prevents does not. */
static void focus_box_keys_case(void) {
    for (int stop=0; stop<2; stop++) {
        char html[1024];
        snprintf(html,sizeof(html),"<p id=log>-</p><div id=box tabindex=0>box</div><div style=height:3000px></div>"
                 "<script>" FOCUS_LOG_JS "document.getElementById('box').addEventListener('keydown',e=>{"
                 "if(e.key===' '&&%s)e.preventDefault()});</script>",stop?"true":"false");
        probe_page(html,true);
        script_turn();
        input_click_at("box");
        int32_t sy=g.sy;
        input_key(' ');
        if(stop) check(g.sy==sy,"focus keys: p06 a Space the box prevents scrolls nothing");
        else check(g.sy>sy,"focus keys: p05 a Space at the focused box scrolls the page");
        const char *got=probe_text_of("log"), *want="focus box -|keydown box  ";
        if(strcmp(got,want)!=0) fprintf(stderr,"focus keys: %s\n",got);
        check(strcmp(got,want)==0,"focus keys: the key goes to the focused box");
        probe_drop();
    }
}

/* p09: a person's press on a label lets the field go, and the label's
 * click focuses its control, whose widget takes the keyboard focus. */
static void focus_label_press_case(void) {
    probe_page("<input id=a><label id=lab for=c>label for c</label><input id=c><p id=log>-</p>" FOCUS_PAGE_LOG,true);
    script_turn();
    ui_click_on("a");
    input_click_at("lab");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("c"),
          "focus label: a press on a label focuses its control");
    check(g.ui.focus==probe_field("c")->w,"focus label: the control's widget takes the keyboard focus");
    input_key('q');
    check(os64_streq(probe_field("c")->text,"q"),"focus label: the next key types into the control");
    const char *got=probe_text_of("log"), *want="focus a -|blur a -|focus c -|keydown c q";
    if(strcmp(got,want)!=0) fprintf(stderr,"focus label: %s\n",got);
    check(strcmp(got,want)==0,"focus label: p09's events");
    probe_drop();
}

/* A binding the move itself makes: a page with no script whose field's
 * onfocus attribute is the only handler. The move to it makes the runtime,
 * and its steps are the new binding's first word, so the field hears its
 * focus and activeElement names it there. */
static void focus_move_makes_binding_case(void) {
    probe_page("<input id=a onfocus=\"document.getElementById('n').textContent='focus '+"
               "(document.activeElement===this)\"><p id=n>-</p>",true);
    const os64_html_node_t *focused=NULL;
    check(!yonder_scripts_focused(g.page.scripts,&focused),"move makes binding: no runtime before the move");
    /* Focused with no press, as Tab focuses it (focus_late_binding_case). */
    os64_ui_set_focus(&g.ui,probe_field("a")->w);
    inputs_run();
    const char *got=probe_text_of("n");
    if(strcmp(got,"focus true")!=0) fprintf(stderr,"move makes binding: %s\n",got);
    check(strcmp(got,"focus true")==0,"move makes binding: the field hears its focus, and activeElement names it");
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a"),
          "move makes binding: the binding's focus is the field");
    probe_drop();
}

/* A page with no script whose only handlers are onfocusin and onfocusout
 * attributes: the person's move makes the binding and both run. With the
 * Modern Web switch off they are ordinary attributes, so the move makes
 * no binding at all. */
static void focus_in_out_attributes_case(void) {
    static const char page[]="<input id=a onfocusin=\"document.getElementById('n').textContent+=' in'\" "
                             "onfocusout=\"document.getElementById('n').textContent+=' out'\">"
                             "<input id=b><p id=n>-</p>";
    probe_page(page,true);
    const os64_html_node_t *focused=NULL;
    check(!yonder_scripts_focused(g.page.scripts,&focused),"focusin attributes: no runtime before the move");
    os64_ui_set_focus(&g.ui,probe_field("a")->w);
    inputs_run();
    os64_ui_set_focus(&g.ui,probe_field("b")->w);
    inputs_run();
    const char *got=probe_text_of("n");
    if(strcmp(got,"- in out")!=0) fprintf(stderr,"focusin attributes: %s\n",got);
    check(strcmp(got,"- in out")==0,"focusin attributes: the move makes the binding, and both handlers run");
    probe_drop();
    probe_modern_off=true;
    probe_page(page,true);
    probe_modern_off=false;
    os64_ui_set_focus(&g.ui,probe_field("a")->w);
    inputs_run();
    check(!yonder_scripts_focused(g.page.scripts,&focused) && strcmp(probe_text_of("n"),"-")==0,
          "focusin attributes: with the switch off, the move makes no binding");
    probe_drop();
}

/* `change` is judged against the value a field held when it took the
 * focus: a field with a value of its own, left as it was, hears none,
 * after the field before it was edited and left. */
static void focus_change_own_value_case(void) {
    probe_page("<input id=a><input id=b value=hello><input id=c><p id=log>-</p>"
               "<script>var log=[];for(const id of ['a','b','c'])document.getElementById(id).addEventListener("
               "'change',()=>{log.push('change '+id);document.getElementById('log').textContent=log.join('|')});"
               "</script>",true);
    script_turn();
    ui_click_on("a");
    input_key('x');
    input_key('\t');
    input_key('\t');
    check(g.ui.focus==probe_field("c")->w,"change own value: two Tabs reach the third field");
    const char *got=probe_text_of("log");
    if(strcmp(got,"change a")!=0) fprintf(stderr,"change own value: %s\n",got);
    check(strcmp(got,"change a")==0,"change own value: the edited field hears change, the one left as it was none");
    probe_drop();
}

/* A blur listener reads what the person typed: the editor's text reaches
 * the element before the focus's steps run. The move by a press and by
 * Tab: a press's own events bring the forms current first, and a key no
 * listener hears brings nothing, so Tab's move is the focus task's alone. */
static void focus_blur_reads_value_case(bool tab) {
    probe_page("<input id=a><input id=b><p id=log>-</p>"
               "<script>document.getElementById('a').addEventListener('blur',function(){"
               "document.getElementById('log').textContent='blur '+this.value});</script>",true);
    script_turn();
    ui_click_on("a");
    input_key('x');
    if(tab) input_key('\t');
    else ui_click_on("b");
    const char *got=probe_text_of("log");
    if(strcmp(got,"blur x")!=0) fprintf(stderr,"blur reads value (%s): %s\n",tab?"Tab":"a press",got);
    check(strcmp(got,"blur x")==0,tab ? "blur reads value: left by Tab, the field's blur listener reads the typed value"
                                      : "blur reads value: the field's blur listener reads the typed value");
    probe_drop();
}

/* A script's focus() on a control whose widget is hidden, scrolled out of
 * the view: the document focuses it, and it has no widget to hold the
 * keyboard, so the view does, not the field the focus left. */
static void focus_hidden_widget_case(void) {
    probe_page("<input id=a><p id=go>go</p><div style=height:3000px></div><input id=c type=checkbox>"
               "<script>document.getElementById('go').onclick=()=>document.getElementById('c').focus();</script>",true);
    script_turn();
    ui_click_on("a");
    check(probe_field("c")->w->hidden,"hidden widget: the control below the view has its widget hidden");
    focus_script_click("go");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("c") && g.ui.focus==&g.view,
          "hidden widget: focus() on it focuses it, and the view holds the keyboard");
    input_key('x');
    check(probe_field("a")->text[0]=='\0',"hidden widget: the next key types nothing into the field left");
    probe_drop();
}

/* A binding whose scripts were stopped has no answer for the focus: false,
 * which is not "nothing is focused", so the window keeps the keyboard where
 * the person has it and the next key types there. */
static void focus_dead_binding_case(void) {
    probe_page("<input id=a><p id=go>go</p>"
               "<script>document.getElementById('go').onclick=()=>{for(;;){}};</script>",true);
    script_turn();
    ui_click_on("a");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a"),
          "dead binding: the field is focused while the page's scripts run");
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    clock_step=1000;
    yonder_scripts_dispatch(g.page.scripts,probe_id("go"),&click,NULL,&outcome);
    clock_step=0;
    check(!yonder_scripts_alive(g.page.scripts),"dead binding: the script that never ends stops the page's scripts");
    check(!yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL,"dead binding: it has no answer for the focus");
    input_key('x');
    check(g.ui.focus==probe_field("a")->w && os64_streq(probe_field("a")->text,"x"),
          "dead binding: the field keeps the keyboard, and the next key types into it");
    probe_drop();
}

/* A press on a field the document refuses (inside an inert subtree) moves
 * libui's focus onto its widget. The press's steps climb from the field
 * and find nothing focusable, so the field the document held goes, as a
 * press on nothing focusable lets it go (Chrome's p04), and the reconcile
 * after the inputs gives the keyboard to the view, not to the refused
 * field's widget. */
static void focus_refused_widget_press_case(void) {
    probe_page("<input id=a><div inert><input id=mid></div><input id=c><script>void 0</script>",true);
    script_turn();
    ui_click_on("a");
    ui_click_on("mid");
    const os64_html_node_t *focused=probe_id("a");
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL && g.ui.focus==&g.view,
          "refused widget press: the document lets its field go, and the keyboard is the view's");
    probe_drop();
}

/* A Tab on a page with no page scripts moves nothing a document refuses,
 * and leaves no mark: a press on a scripted page's refused field after it
 * is no Tab, so it does not carry on to the next field, and nothing is
 * focused. */
static void focus_quiet_tab_case(void) {
    probe_page("<input id=a><input id=b>",false);
    ui_click_on("a");
    focus_tab(false);
    inputs_run();
    check(g.ui.focus==probe_field("b")->w,"quiet tab: Tab on a page with no scripts takes the next field");
    probe_drop();
    probe_page("<input id=a><div inert><input id=mid></div><input id=c><script>void 0</script>",true);
    script_turn();
    ui_click_on("mid");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==NULL && g.ui.focus!=probe_field("c")->w,
          "quiet tab: a later press on a refused field carries on nowhere, as a Tab would");
    probe_drop();
}

/* A script's focus() on a field an element covers: the document focuses it,
 * and its widget, which a cover does not hide (FORMS_PAINT.md § 4's focus
 * column, from Chrome), takes the keyboard, so typing goes into it. */
static void focus_covered_widget_case(void) {
    probe_page("<style>#cover{position:absolute;left:0;top:0;width:400px;height:60px;background:white}</style>"
               "<input id=a style=position:absolute;left:0;top:100px><input id=c style=position:absolute;left:0;top:10px>"
               "<div id=cover></div><p id=go style=position:absolute;top:200px>go</p>"
               "<script>document.getElementById('go').onclick=()=>document.getElementById('c').focus();</script>",true);
    script_turn();
    ui_click_on("a");
    check(!probe_field("c")->w->hidden,"covered widget: the covered field's widget is not hidden");
    focus_script_click("go");
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("c") &&
              g.ui.focus==probe_field("c")->w,
          "covered widget: focus() on a covered field focuses it, its widget holding the keyboard");
    probe_drop();
}

/* f15 (Chrome 159): a person's press skips the rendered test for the
 * element it hit and for nothing reached from it. A press on a delegating
 * host's background focuses the first VISIBLE input of its root, passing
 * a display:none or visibility:hidden one, also through a nested
 * delegating host and past a hidden autofocus input; a press on a visible
 * child of a visibility:hidden or display:contents tabindex box focuses
 * nothing, and of a plain one, the box. `want` is the id the focus lands
 * on, deep in the shadow trees, or "-" for nothing. */
static void focus_press_reached_case(void) {
#define F15_LOG "<p id=log>-</p><script>document.addEventListener('focusin',e=>{" \
    "document.getElementById('log').textContent=e.composedPath()[0].id||'?'});" \
    "function mk(id,inner){const h=document.getElementById(id);" \
    "h.attachShadow({mode:'open',delegatesFocus:true}).innerHTML=inner;return h}"
#define F15_HOST "<div id=h style=display:block;width:300px;padding:20px;background:#eef></div>"
    static const struct { const char *name, *html, *press, *want; } rows[]={
        {"A display:none first", F15_HOST F15_LOG "mk('h','<input id=x style=display:none><input id=v>')</script>","h","v"},
        {"B visibility:hidden first", F15_HOST F15_LOG "mk('h','<input id=x style=visibility:hidden><input id=v>')</script>","h","v"},
        {"C through a nested delegating host", F15_HOST F15_LOG
         "mk('h','<div id=n style=display:block;margin:30px;width:200px></div>');"
         "document.getElementById('h').shadowRoot.getElementById('n').attachShadow({mode:'open',delegatesFocus:true})"
         ".innerHTML='<input id=x style=display:none><input id=v>'</script>","h","v"},
        {"F a hidden autofocus input", F15_HOST F15_LOG "mk('h','<input id=x autofocus style=display:none><input id=v>')</script>","h","v"},
        {"D a visibility:hidden box", "<div id=box tabindex=0 style=visibility:hidden><span id=s style=visibility:visible>child</span></div>"
         F15_LOG "</script>","s","-"},
        {"E a display:contents box", "<div id=box tabindex=0 style=display:contents><span id=s>child</span></div>" F15_LOG "</script>","s","-"},
        {"G a plain box", "<div id=box tabindex=0><span id=s>child</span></div>" F15_LOG "</script>","s","box"},
    };
#undef F15_HOST
#undef F15_LOG
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    for (size_t i=0;i<sizeof(rows)/sizeof(rows[0]);i++) {
        char name[160];
        probe_page(rows[i].html,true);
        script_turn();
        input_click_at(rows[i].press);
        inputs_run();
        const char *got=probe_text_of("log");
        if (!os64_streq(got,rows[i].want)) fprintf(stderr,"press reached %s: %s\n",rows[i].name,got);
        snprintf(name,sizeof(name),"press reached (f15 %s): the focus lands where Chrome's does",rows[i].name);
        check(os64_streq(got,rows[i].want),name);
        probe_drop();
    }
    s_shadow_dom=had;
}

/* The transitions' case: a focus move reaches style as a class toggle
 * does, a state change the cascade's update marks and the restyle kept in
 * the shown tree writes, so whatever starts a transition at a style that
 * restyle changes starts one at :focus as at a class (FOCUS.md § 10: the
 * transitions' own cases are run here once both arcs are in one tree). */
static void focus_like_a_class_case(void) {
    probe_page("<!doctype html><style>#a:focus,.on{color:rgb(255,0,0)}</style><input id=a><input id=w><p id=b>b</p>"
        "<p id=warm onclick=\"document.getElementById('w').focus()\">warm</p>"
        "<p id=go onclick=\"document.getElementById('a').focus()\">go</p>"
        "<p id=cls onclick=\"document.getElementById('b').className='on'\">cls</p>",true);
    g.page.diag=diag_new_claimed("https://fixture.test/focus-like-a-class",1);
    s_layout_profile=true;
    script_turn();
    script_rebuild();
    inputs_run();
    /* One move first, so the tree compared from is laid out in the
     * window's own environment (focus_count_case). */
    static const char *const ids[]={"warm","go","cls"}, *const subjects[]={NULL,"a","b"};
    static const char *const names[]={NULL,"focus like a class: a focus move","focus like a class: a class toggle"};
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    for (int i=0;i<3;i++) {
        const char *kept=yonder_diag_fact_value(g.page.diag,"layout kept");
        const char *at=kept?strstr(kept,"paint only "):NULL;
        int painted=at?atoi(at+11):0;
        const flow_tree_t *tree=g.page.tree;
        const flow_style_t *s=subjects[i]?flow_style_for(g.page.tree,probe_id(subjects[i])):NULL;
        uint32_t was=s?s->color:0;
        yonder_scripts_dispatch(g.page.scripts,probe_id(ids[i]),&click,NULL,&outcome);
        script_rebuild();
        asks_perform(g.page.scripts,page_doc(&g.page),true);
        inputs_run();
        script_rebuild();
        if (subjects[i]==NULL)
            continue;
        garb_update_marks_t marks=garb_cascade_update_marks(g.page.cascade);
        kept=yonder_diag_fact_value(g.page.diag,"layout kept");
        char want[32];
        snprintf(want,sizeof(want),"paint only %d",painted+1);
        s=flow_style_for(g.page.tree,probe_id(subjects[i]));
        char name[96];
        snprintf(name,sizeof(name),"%s is marked by the cascade's update and kept as paint",names[i]);
        check(marks.marked>0 && g.page.tree==tree && kept && strstr(kept,want) && s && s->color!=was,name);
        if (!(kept && strstr(kept,want))) printf("  layout kept: %s\n",kept?kept:"(none)");
    }
    s_layout_profile=false;
    probe_drop();
}

/* A binding born while the GUI window is without the focus is told so
 * before its first script (scripts.c focus_born): the page's own
 * focus() of a field sends nothing and lights :focus-within alone (j01,
 * j03), the next input's word changes nothing, and the window's focus
 * coming back sends the field one focus. */
static void focus_born_away_case(void) {
    const uint8_t F=OS64_HTML_STATE_FOCUS, V=OS64_HTML_STATE_FOCUS_VISIBLE, W=OS64_HTML_STATE_FOCUS_WITHIN;
    probe_page("<input id=a><p id=log>-</p><script>" FOCUS_LOG_JS "document.getElementById('a').focus();</script>",true);
    g.ui.window_blurred=true;
    script_turn();
    script_rebuild();
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    const os64_html_node_t *a=probe_id("a"), *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==a,"born away: the script's field is focused");
    const char *got=probe_text_of("log");
    if(strcmp(got,"-")!=0) fprintf(stderr,"born away: %s\n",got);
    check(strcmp(got,"-")==0,"born away: the focus() sends nothing, nor the input after it");
    check(a!=NULL && (a->state&(F|V|W))==W,"born away: the field holds :focus-within alone");
    g.ui.window_blurred=false;
    focus_state_sync();
    got=probe_text_of("log");
    if(strcmp(got,"focus a -")!=0) fprintf(stderr,"born away, the gain: %s\n",got);
    check(strcmp(got,"focus a -")==0,"born away: the window's focus back sends one focus");
    check(a!=NULL && (a->state&(F|V|W))==(F|V|W),"born away: the gain lights :focus and :focus-visible");
    probe_drop();
}

/* hasFocus() and the binding's word are one answer: the address field
 * holding the keyboard is the page without the focus for both, as Chrome
 * answers false with its address bar focused. */
static void focus_has_focus_controls_case(void) {
    probe_page("<input id=a><p id=ask onclick=\"const a=document.getElementById('a');"
               "document.getElementById('st').textContent=document.hasFocus()+' '+a.matches(':focus')\">ask</p><p id=st>-</p>"
               "<script>document.getElementById('a').focus();</script>",true);
    script_turn();
    script_rebuild();
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts,probe_id("ask"),&click,NULL,&outcome);
    const char *got=probe_text_of("st");
    check(strcmp(got,"true true")==0,"hasFocus controls: the page's own, true and :focus");
    os64_ui_textfield(&g.field,g.field_buf,sizeof(g.field_buf),NULL,NULL,NULL);
    os64_ui_add_child(&g.root,&g.field.w);
    os64_ui_set_focus(&g.ui,&g.field.w);
    inputs_run();
    yonder_scripts_dispatch(g.page.scripts,probe_id("ask"),&click,NULL,&outcome);
    got=probe_text_of("st");
    if(strcmp(got,"false false")!=0) fprintf(stderr,"hasFocus controls: %s\n",got);
    check(strcmp(got,"false false")==0,"hasFocus controls: the address field's keyboard, false and no :focus");
    probe_drop();
}

/* A binding made for a person's move takes the move as its first word,
 * and the bits written bare before it (os64_dom_focus_bare) go at its
 * birth: no element keeps :focus while the binding focuses another. */
static void focus_born_in_move_case(void) {
    const uint8_t F=OS64_HTML_STATE_FOCUS, V=OS64_HTML_STATE_FOCUS_VISIBLE, W=OS64_HTML_STATE_FOCUS_WITHIN;
    probe_page("<input id=a><input id=b onfocus=\"this.dataset.heard='1'\">",true);
    const os64_html_node_t *a=probe_id("a"), *b=probe_id("b"), *focused=NULL;
    check(!yonder_scripts_focused(g.page.scripts,&focused),"born in a move: no runtime before the move");
    os64_dom_focus_bare(page_doc(&g.page),a,false,true);
    check(a!=NULL && (a->state&(F|V|W))==(F|V|W),"born in a move: the bare bits on a");
    os64_js_outcome_t outcome;
    check(yonder_scripts_focus(g.page.scripts,b,OS64_DOM_FOCUS_KEY,&outcome),"born in a move: the move makes the binding");
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==b && os64_html_attr(b,"data-heard")!=NULL,
          "born in a move: b focused and heard it");
    check((a->state&(F|V|W))==0 && (b->state&(F|V|W))==(F|V|W),"born in a move: a's bare bits gone, b's set");
    probe_drop();
}

/* m10: a key that moves no focus rings a pressed button, a page with a
 * binding and one with none alike (os64_dom_key_seen, the bare path's
 * press flag); and a key typed into the address field is not the page's,
 * so it leaves the press flag as it was. */
static void focus_key_rings_pressed_case(bool scripts) {
    const uint8_t F=OS64_HTML_STATE_FOCUS, V=OS64_HTML_STATE_FOCUS_VISIBLE;
    probe_page(scripts ? "<button id=bt>b</button><input id=f><script>var ran=1;</script>"
                       : "<button id=bt>b</button><input id=f>",scripts);
    if(scripts) script_turn();
    script_rebuild();
    inputs_run();
    char name[96];
    const char *how=scripts?"a binding":"no binding";
    ui_click_on("bt");
    const os64_html_node_t *bt=probe_id("bt");
    snprintf(name,sizeof(name),"key rings (%s): the pressed button shows no ring",how);
    check(bt!=NULL && (bt->state&(F|V))==F,name);
    os64_gui_event_t key={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='x'}};
    focus_modality_note(&key);
    input_key('x');
    snprintf(name,sizeof(name),"key rings (%s): a key rings it",how);
    check((bt->state&(F|V))==(F|V),name);
    if(!scripts) {
        os64_ui_set_focus(&g.ui,&g.view);
        inputs_run();
        ui_click_on("bt");
        check(s_focus_pressed,"key rings: a press on the button marks the bare flag");
        os64_ui_textfield(&g.field,g.field_buf,sizeof(g.field_buf),NULL,NULL,NULL);
        os64_ui_add_child(&g.root,&g.field.w);
        os64_ui_set_focus(&g.ui,&g.field.w);
        inputs_run();
        focus_modality_note(&key);
        check(s_focus_pressed,"key rings: a key in the address field leaves the bare flag");
    }
    probe_drop();
}

/* Twenty focus moves on a page whose faces have unicode-ranges, each its
 * own task and rebuild: a focus restyle kept in the shown tree moves no
 * character, so the document's characters are not walked again for it
 * (webfonts_chars keys on the version beyond the state bits); a kept
 * restyle that is not the focus's (a class) walks them. */
static void focus_webfonts_walk_case(void) {
    probe_page("<!doctype html><style>@font-face{font-family:Web;src:url(w.ttf);unicode-range:U+61-7F}"
        "p,input{font-family:Web}.x{color:red}</style><input id=a><input id=b><p id=t>hello</p>"
        "<p id=go onclick=\"window.n=(window.n|0)+1;document.getElementById(n%2?'a':'b').focus()\">go</p>"
        "<p id=cls onclick=\"document.getElementById('t').classList.toggle('x')\">cls</p>",true);
    script_turn();
    script_rebuild();
    inputs_run();
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts,probe_id("go"),&click,NULL,&outcome);
    script_rebuild();
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    script_rebuild();
    uint64_t beyond=os64_html_version_beyond_state(g.page.way.doc), walks=0;
    int kept=0;
    for (int i=0;i<20;i++) {
        const flow_tree_t *was=g.page.tree;
        uint64_t counted=s_webfonts_counted;
        yonder_scripts_dispatch(g.page.scripts,probe_id("go"),&click,NULL,&outcome);
        script_rebuild();
        asks_perform(g.page.scripts,page_doc(&g.page),true);
        inputs_run();
        script_rebuild();
        if (g.page.tree==was) {
            kept++;
            walks+=s_webfonts_counted-counted;
        }
    }
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a"),"webfonts walk: the twentieth move's field");
    printf("  webfonts walk: %d of 20 moves kept the shown tree, %llu walks in them\n",kept,(unsigned long long)walks);
    check(os64_html_version_beyond_state(g.page.way.doc)==beyond && kept>=19,
          "webfonts walk: the moves are focus restyles, kept in the shown tree");
    check(walks==0,"webfonts walk: no walk of the document's characters for a kept focus move");
    const flow_tree_t *was=g.page.tree;
    uint64_t counted=s_webfonts_counted;
    yonder_scripts_dispatch(g.page.scripts,probe_id("cls"),&click,NULL,&outcome);
    script_rebuild();
    check(g.page.tree==was && s_webfonts_counted==counted+1,"webfonts walk: a kept class restyle walks them once");
    probe_drop();
}

/* A focus move's restyle kept in the shown tree under the same model
 * builds no widgets again (script_rebuild's forms_build is skipped), and a
 * :focus rule that changes the control's look still reaches it: its box's
 * background, painted from the tree, and its ::placeholder colour, which
 * the placement hands the field's widget (field_placeholder). */
static void focus_kept_look_case(void) {
    probe_page("<!doctype html><style>input:focus{background:rgb(255,255,0)}"
        "input:focus::placeholder{color:rgb(255,0,0)}</style><input id=w><input id=a placeholder=hi>"
        "<p id=warm onclick=\"document.getElementById('w').focus()\">warm</p>"
        "<p id=go onclick=\"document.getElementById('a').focus()\">go</p>",true);
    script_turn();
    script_rebuild();
    inputs_run();
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    static const char *const ids[]={"warm","go"};
    const flow_tree_t *tree=NULL;
    FormWidget **widgets=NULL;
    for (int i=0;i<2;i++) {
        tree=g.page.tree;
        widgets=g.fw;
        yonder_scripts_dispatch(g.page.scripts,probe_id(ids[i]),&click,NULL,&outcome);
        script_rebuild();
        asks_perform(g.page.scripts,page_doc(&g.page),true);
        inputs_run();
        script_rebuild();
    }
    const flow_style_t *s=flow_style_for(g.page.tree,probe_id("a"));
    FormWidget *fw=form_widget_of(probe_id("a"));
    check(g.page.tree==tree && g.fw==widgets,"kept look: the focus move kept the tree and built no widgets");
    check(s!=NULL && s->has_background && (s->background&0xffffffu)==0xffff00u,
          "kept look: the field's box takes :focus's background");
    check(fw!=NULL && fw->placeholder_len==2 && fw->u.field.placeholder_fg==0xff0000u,
          "kept look: the field's widget takes :focus's placeholder colour");
    if (fw!=NULL && fw->u.field.placeholder_fg!=0xff0000u)
        printf("  placeholder: %u bytes, fg %06x\n",(unsigned)fw->placeholder_len,(unsigned)fw->u.field.placeholder_fg);
    probe_drop();
}

/* A press on a link that takes the focus: the restyle its :focus rule
 * makes is laid out from the same model, so the press is still on the
 * link afterwards (script_rebuild keeps g.pressed_link). One move first,
 * so the tree compared from is laid out in the window's own environment
 * (focus_count_case). */
static void focus_pressed_link_case(void) {
    probe_page("<!doctype html><style>a:focus{background:rgb(255,255,0)}</style><input id=w><p><a id=l href=#there>link</a></p>"
        "<p id=there>there</p><script>document.getElementById('w').focus()</script>",true);
    g.page.diag=diag_new_claimed("https://fixture.test/focus-pressed-link",1);
    s_layout_profile=true;
    script_turn();
    script_rebuild();
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    script_rebuild();
    const flow_box_t *b=flow_box_for(g.page.tree,probe_id("l"));
    int32_t x=g.view.bounds.x+b->rect.x+2-g.sx, y=g.view.bounds.y+b->rect.y+2-g.sy;
    os64_gui_event_t ev={.type=OS64_GUI_EVENT_MOUSE_BUTTON_DOWN};
    ev.mouse.x=x; ev.mouse.y=y; ev.mouse.button=OS64_GUI_MOUSE_LEFT;
    view_event(&g.view,&g.ui,&ev);
    int32_t pressed=g.pressed_link;
    const flow_tree_t *tree=g.page.tree;
    inputs_run();
    script_rebuild();
    const os64_html_node_t *l=probe_id("l");
    check(pressed>=0 && (l->state&OS64_HTML_STATE_FOCUS)!=0 && g.page.tree==tree,
          "pressed link: the press focuses the link, its restyle kept in the shown tree");
    check(g.pressed_link==pressed,"pressed link: the press survives the focus restyle");
    if (pressed<0 || (l->state&OS64_HTML_STATE_FOCUS)==0 || g.page.tree!=tree) {
        const char *kept=yonder_diag_fact_value(g.page.diag,"layout kept");
        const char *why=yonder_diag_fact_value(g.page.diag,"layout kept, declined at");
        printf("  pressed %d (now %d), link state %#x, tree kept %d; kept %s; declined %s\n",pressed,g.pressed_link,
               l->state,g.page.tree==tree,kept?kept:"-",why?why:"-");
    }
    s_layout_profile=false;
    probe_drop();
}

/* A slot's :focus-within read by its `::slotted()` rule restyles what is
 * assigned to it: the focus moving onto a field slotted there turns the
 * caption slotted beside it, and moving away turns it back, through the
 * cascade's update (libgarb's state gate, mark_state). */
static void focus_slotted_within_case(void) {
    bool had=s_shadow_dom;
    s_shadow_dom=true;
    probe_page("<!doctype html><input id=w><div id=h><input id=a><span id=cap class=caption>cap</span></div>"
        "<p id=warm onclick=\"document.getElementById('w').focus()\">warm</p>"
        "<p id=go onclick=\"document.getElementById('a').focus()\">go</p>"
        "<script>document.getElementById('h').attachShadow({mode:'open'}).innerHTML="
        "'<style>slot:focus-within::slotted(.caption){color:rgb(255,0,0)}</style><slot></slot>'</script>",true);
    script_turn();
    script_rebuild();
    inputs_run();
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    static const char *const ids[]={"warm","go","warm"};
    static const bool red[]={false,true,false};
    static const char *const names[]={"slotted within: blurred at first","slotted within: the caption turns red",
                                      "slotted within: the caption turns back"};
    for (int i=0;i<3;i++) {
        yonder_scripts_dispatch(g.page.scripts,probe_id(ids[i]),&click,NULL,&outcome);
        script_rebuild();
        asks_perform(g.page.scripts,page_doc(&g.page),true);
        inputs_run();
        script_rebuild();
        const flow_style_t *s=flow_style_for(g.page.tree,probe_id("cap"));
        check(s!=NULL && ((s->color&0xffffffu)==0xff0000u)==red[i],names[i]);
        if (s==NULL || ((s->color&0xffffffu)==0xff0000u)!=red[i])
            printf("  caption colour %06x%s\n",s?(unsigned)(s->color&0xffffffu):0u,s?"":" (no style)");
    }
    probe_drop();
    s_shadow_dom=had;
}

static void focus_cases(void) {
    focus_slotted_within_case();
    focus_kept_look_case();
    focus_pressed_link_case();
    focus_count_case();
    focus_webfonts_walk_case();
    focus_key_rings_pressed_case(true);
    focus_key_rings_pressed_case(false);
    focus_born_away_case();
    focus_has_focus_controls_case();
    focus_born_in_move_case();
    focus_like_a_class_case();
    focus_move_makes_binding_case();
    focus_in_out_attributes_case();
    focus_change_own_value_case();
    focus_blur_reads_value_case(false);
    focus_blur_reads_value_case(true);
    focus_hidden_widget_case();
    focus_dead_binding_case();
    focus_prevented_press_case();
    focus_refused_press_case();
    focus_late_binding_case();
    focus_late_change_case(true);
    focus_late_change_case(false);
    focus_window_controls_case();
    focus_tab_refused_case();
    focus_host_blur_case();
    focus_reconcile_seen_case();
    focus_player_case();
    focus_person_path_case();
    focus_box_press_case(false);
    focus_box_press_case(true);
    focus_prevented_text_press_case(false);
    focus_prevented_text_press_case(true);
    focus_box_keys_case();
    focus_label_press_case();
    focus_refused_widget_press_case();
    focus_quiet_tab_case();
    focus_covered_widget_case();
    focus_press_reached_case();
}
