/* THE FOCUS IN THE WINDOW (docs/design/pending/FOCUS.md §§ 3, 8 and 9):
 * what a script's focus() costs the window, and the window following and
 * reconciling with libdom's focused element. */

/* § 9's first count: a hundred focus() calls alternating between two
 * fields, with no focus rule in the sheets, lay nothing out and restyle
 * nothing: no layout, no cascade update, the document's version unmoved.
 * The window follows once, to the last field's widget. */
static void focus_count_case(void) {
    probe_page("<input id=a><input id=b><p id=go "
        "onclick=\"for(let i=0;i<100;i++)document.getElementById(i%2?'a':'b').focus()\">go</p>",true);
    script_turn();
    script_rebuild();
    inputs_run();
    uint64_t layouts=s_cost.layouts, version=os64_html_version(g.page.way.doc);
    uint64_t updates=g.page.cascade!=NULL ? garb_cascade_updates(g.page.cascade) : 0;
    os64_dom_event_t click={.type="click",.bubbles=true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts,probe_id("go"),&click,NULL,&outcome);
    check(outcome.status==OS64_JS_OK && script_rebuild(),"focus count: the hundred calls run");
    asks_perform(g.page.scripts,page_doc(&g.page),true);
    inputs_run();
    const os64_html_node_t *focused=NULL;
    check(yonder_scripts_focused(g.page.scripts,&focused) && focused==probe_id("a"),
          "focus count: the last call's field is focused");
    check(g.ui.focus==probe_field("a")->w,"focus count: the window follows to the last field's widget");
    uint64_t updated=g.page.cascade!=NULL ? garb_cascade_updates(g.page.cascade) : 0;
    if(s_cost.layouts!=layouts || updated!=updates || os64_html_version(g.page.way.doc)!=version)
        fprintf(stderr,"focus count: layouts %llu, cascade updates %llu, version moved %d\n",
                (unsigned long long)(s_cost.layouts-layouts),(unsigned long long)(updated-updates),
                os64_html_version(g.page.way.doc)!=version);
    check(s_cost.layouts==layouts && updated==updates && os64_html_version(g.page.way.doc)==version,
          "focus count: a hundred moves lay out nothing and restyle nothing");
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

static void focus_cases(void) {
    focus_count_case();
    focus_prevented_press_case();
    focus_person_path_case();
}
