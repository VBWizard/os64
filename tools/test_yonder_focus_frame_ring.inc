/* A FRAME'S FIELD FOCUSED AFTER ITS LOAD (FOCUS.md § 6, F2a; Chrome 159's
 * m8 in the kit): its own script answering the parent's message, the
 * parent's script reaching into it (same origin only), Tab from the
 * parent's field, a press on it, and its own script answering a message
 * the parent posts from a button's click. Each way, as in Chrome, leaves
 * the frame the focused document and its field matching :focus and
 * :focus-visible, the keyboard in its widget, and the user-agent ring
 * drawn round it. Then m8's presses across documents: a press in one
 * document and a script's focus() in the other show the ring too. The
 * script ways reach across through contentWindow, contentDocument and
 * parent, which the Modern Web's DOM has, so the classic reading runs the
 * person's ways alone. A script's way into the frame is
 * a task outside any window event, whose windows' blur and focus wait for
 * the next turn (script_turn); the cases settle three turns.
 * Included after the frames input and forms paint helpers
 * (fi_page_around, fi_widget, fp_screen), whose parent and frame these
 * are: the frame's content box is at 104,54. */

#define FR_CHILD_STYLE "<!doctype html><style>html,body{margin:0;background:#0f0}" \
    "input{position:absolute;left:20px;top:20px;width:150px;height:24px;box-sizing:border-box;margin:0}" \
    "button{position:absolute;left:20px;top:60px;width:40px;height:24px;margin:0}</style>" \
    "<button id=fb>fb</button><input id=ff>"
#define FR_CHILD FR_CHILD_STYLE \
    "<script>addEventListener('message',e=>{if(e.data==='focus')document.getElementById('ff').focus()})</script>"
/* The frame for the presses across documents: a press on its field or
 * button tells the parent, whose own script then focuses its field. */
#define FR_CHILD_TELLS FR_CHILD_STYLE \
    "<script>document.addEventListener('click',()=>parent.postMessage('pa','*'))</script>"

/* The parent's field and buttons, clear of the frame, and its keys: `m`
 * posts the frame `focus`, `d` focuses the frame's field from here; `pa`
 * from the frame focuses the parent's field, and the plain button pc
 * focuses the frame's field from here a task after its click. */
#define FR_PARENT_AFTER "<input id=pa style=position:absolute;left:500px;top:20px;width:100px;height:20px;margin:0>" \
    "<button id=pb style=position:absolute;left:500px;top:60px;width:60px;height:24px;margin:0>post</button>" \
    "<button id=pc style=position:absolute;left:500px;top:100px;width:60px;height:24px;margin:0>plain</button>" \
    "<script>const fr=document.getElementById('a');" \
    "document.addEventListener('keydown',e=>{if(e.key==='m'){fr.contentWindow.postMessage('focus','*');" \
    "e.preventDefault()}if(e.key==='d'){fr.contentDocument.getElementById('ff').focus();e.preventDefault()}});" \
    "document.getElementById('pb').addEventListener('click',()=>fr.contentWindow.postMessage('focus','*'));" \
    "document.getElementById('pc').addEventListener('click',()=>setTimeout(()=>" \
    "fr.contentDocument.getElementById('ff').focus()));" \
    "addEventListener('message',e=>{if(e.data==='pa')document.getElementById('pa').focus()})" \
    "</script>"

/* The ways into the frame's field, then the presses across documents
 * (m8's xdoc captures): a press in one document, then a script's focus()
 * in the other, with no key between, shows the ring, because each
 * document keeps its own press flag. */
typedef enum {
    FR_MESSAGE, FR_PARENT_SCRIPT, FR_TAB, FR_PRESS, FR_BUTTON,
    FR_XDOC_FIELD, FR_XDOC_BUTTON, FR_XDOC_PLAIN
} FrWay;

static const char *fr_way_name(FrWay way)
{
    return way == FR_MESSAGE ? "its own script, on the parent's message"
           : way == FR_PARENT_SCRIPT ? "the parent's script"
           : way == FR_TAB ? "Tab from the parent's field"
           : way == FR_PRESS ? "a press on it"
           : way == FR_BUTTON ? "its own script, on a message the parent's button posts"
           : way == FR_XDOC_FIELD ? "a press on the frame's field, then the parent's script focuses its own field"
           : way == FR_XDOC_BUTTON ? "a press on the frame's button, then the parent's script focuses its own field"
                                   : "a press on the parent's plain button, then the parent's script focuses the frame's field";
}

/* Rows of a field's top edge, at x, that the ring's #101010 covers around
 * the border box's top at `top` (fp_field_box). */
static int fr_ring_rows(int32_t x, int32_t top)
{
    int n = 0;
    for (int32_t y = top - 3; y <= top + 4; y++)
        n += fp_px(x, y) == 0x101010u;
    return n;
}

static void fr_case(bool modern, bool same, FrWay way)
{
    char name[400], what[200];
    const char *url = same ? "https://fixture.test/fr-child" : "https://other.test/fr-child";
    bool to_parent = way == FR_XDOC_FIELD || way == FR_XDOC_BUTTON;
    Page *a = fi_page_around("", FR_PARENT_AFTER, url, to_parent ? FR_CHILD_TELLS : FR_CHILD, modern);
    snprintf(what, sizeof(what), "a frame's field (%s origin), focused by %s", same ? "same" : "another", fr_way_name(way));
    FormWidget *ff = fi_widget(a, "ff");
    if (a == NULL || ff == NULL) {
        check(false, fi_name(name, sizeof(name), "the ring frame is laid out with its field's widget"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    fp_screen = (os64_draw_ctx_t){0};
    fp_screen.surf.width = fp_screen.surf.pitch_px = 800;
    fp_screen.surf.height = 600;
    fp_screen.surf.pixels = os64_calloc(800u * 600u, sizeof(uint32_t));
    g.paint_cache = yonder_paint_cache_new(32u << 20);
    g.paint_scratch = yonder_scratch_new();
    /* The parent's field first, by a press, as a person starts; the
     * presses across documents start fresh, as m8's do. */
    if (way < FR_XDOC_FIELD) {
        fi_ui_click(510, 30);
        fi_settle();
    }
    switch (way) {
    case FR_MESSAGE: fi_key('m'); break;
    case FR_PARENT_SCRIPT: fi_key('d'); break;
    case FR_TAB: fi_tab(true); break;
    case FR_PRESS: case FR_XDOC_FIELD: fi_ui_click(104 + 60, 54 + 32); break;
    case FR_BUTTON: fi_ui_click(510, 72); break;
    case FR_XDOC_BUTTON: fi_ui_click(104 + 40, 54 + 72); break;
    case FR_XDOC_PLAIN: fi_ui_click(510, 112); break;
    }
    for (int i = 0; i < 3; i++)
        fi_settle();
    a = frames_of(&g.page, "a");
    /* Where the focus should end: the parent's field, or the frame's. */
    Page *home = to_parent ? &g.page : a;
    const char *id = to_parent ? "pa" : "ff";
    FormWidget *w = fi_widget(home, id);
    const os64_html_node_t *n = home != NULL ? probe_id_in(page_doc(home), id) : NULL;
    fp_paint();
    bool focused = home != NULL && focus_page() == home && w != NULL && g.ui.focus == w->w;
    bool bits = n != NULL && (n->state & OS64_HTML_STATE_FOCUS) != 0 && (n->state & OS64_HTML_STATE_FOCUS_VISIBLE) != 0;
    int rows = to_parent ? fr_ring_rows(550, 20) : fr_ring_rows(104 + 95, 54 + 20);
    char claim[320];
    snprintf(claim, sizeof(claim), "%s: %s focused, its field's widget has the keyboard", what,
             to_parent ? "the parent" : "the frame");
    check(focused, fi_name(name, sizeof(name), claim));
    snprintf(claim, sizeof(claim), "%s: the field matches :focus and :focus-visible", what);
    check(bits, fi_name(name, sizeof(name), claim));
    snprintf(claim, sizeof(claim), "%s: its ring is drawn", what);
    check(rows == 2, fi_name(name, sizeof(name), claim));
    if (!focused || !bits || rows != 2) {
        const os64_html_node_t *fb = a != NULL ? probe_id_in(page_doc(a), "fb") : NULL;
        printf("  focus page %s, keyboard %s, state 0x%x, ring rows %d, the frame's button 0x%x\n",
               focus_page() == home ? "the expected" : "another",
               w != NULL && g.ui.focus == w->w ? "the field" : "elsewhere", n != NULL ? (unsigned)n->state : 0u, rows,
               fb != NULL ? (unsigned)fb->state : 0u);
    }
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(fp_screen.surf.pixels);
    fp_screen.surf.pixels = NULL;
    frames_load_drop();
}

/* DEBTS "A script's focus() into another document of the window is
 * completed after the call": these PIN today's answers, read right after
 * the call and once the turn's queued moves have run, so the slice that
 * pays the debt knows what flips. Chrome 159 (m9 in the kit) answers in
 * the call: the target matches :focus, both activeElements have moved,
 * the target's document says hasFocus() and the other says it does not,
 * and the six events have fired in the call, the left element's blur and
 * focusout, its window's blur, the reached window's focus, the target's
 * focus and focusin. yonder, right after the call, has moved only the
 * target document's own focused element, so its activeElement names the
 * target: the target is not :focus, the left element still is, the left
 * document's activeElement and both hasFocus() answer as before the call.
 * A SPLIT state, which DEBTS names. After the task (a key's at its
 * event's end, a message's before the turn's animation frame callbacks,
 * focus_asks_now) everything has moved and the six events have fired in
 * Chrome's order; cross-origin, the parent hears its three. Direction
 * one: the parent's key handler focuses the frame's field while the
 * parent's field is focused. Direction two: a press on the frame's field,
 * whose click posts the parent, whose message handler focuses the
 * parent's field. */
#define FR_LATE_PARENT "<input id=pa style=position:absolute;left:500px;top:20px;width:100px;height:20px;margin:0>" \
    "<p id=after>-</p><p id=later>-</p><p id=rd>rd</p><script>const fr=document.getElementById('a');var L=[];" \
    "const nm=n=>n?(n.id||n.nodeName.toLowerCase()):'-';" \
    "function hook(d,w,tag){for(const t of ['focus','blur','focusin','focusout']){" \
    "d.addEventListener(t,e=>L.push(tag+t+' '+nm(e.target)),true);" \
    "w.addEventListener(t,e=>{if(e.target===w)L.push(tag+'window '+t)})}}" \
    "hook(document,window,'P:');var hooked=false;" \
    "function frameHook(){if(hooked)return;hooked=true;try{hook(fr.contentDocument,fr.contentWindow,'F:')}catch(e){}}" \
    "function st(){const pa=document.getElementById('pa');" \
    "let s='pa='+(pa.matches(':focus')?'F':'-')+' pact='+nm(document.activeElement)+' phas='+document.hasFocus();" \
    "try{const d=fr.contentDocument,ff=d.getElementById('ff');" \
    "s+=' ff='+(ff.matches(':focus')?'F':'-')+' fact='+nm(d.activeElement)+' fhas='+d.hasFocus()}catch(e){s+=' cross'}" \
    "return s}" \
    "function settle(){document.getElementById('after').textContent=st()+' | '+L.join(',');L=[]}" \
    "document.addEventListener('keydown',e=>{if(e.key==='q'){frameHook();L=[];" \
    "fr.contentDocument.getElementById('ff').focus();settle();e.preventDefault()}});" \
    "addEventListener('message',e=>{if(e.data==='pa'){frameHook();L=[];document.getElementById('pa').focus();settle()}});" \
    "document.getElementById('rd').onclick=()=>{document.getElementById('later').textContent=st()+' | '+L.join(',')}" \
    "</script>"

/* The text of `id` in `doc`, its first child's, "" for none. */
static const char *fr_text(const os64_html_document_t *doc, const char *id)
{
    const os64_html_node_t *n = probe_id_in(doc, id);
    return n && n->first_child && n->first_child->kind == OS64_HTML_TEXT ? n->first_child->text : "";
}

static void fr_late_case(bool same, bool into_frame)
{
    char name[400], what[200];
    const char *url = same ? "https://fixture.test/fr-child" : "https://other.test/fr-child";
    Page *a = fi_page_around("", FR_LATE_PARENT, url, into_frame ? FR_CHILD : FR_CHILD_TELLS, true);
    snprintf(what, sizeof(what), "completed after the call (%s origin, %s)", same ? "same" : "another",
             into_frame ? "the parent focuses the frame's field" : "the parent focuses its own field from the frame");
    if (a == NULL || fi_widget(a, "ff") == NULL) {
        check(false, fi_name(name, sizeof(name), "the late frame is laid out with its field's widget"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    /* Direction one starts at the parent's field; two at the frame's. */
    if (into_frame) {
        fi_ui_click(510, 30);
        fi_settle();
        fi_key('q');
    } else {
        fi_ui_click(104 + 60, 54 + 32);
    }
    for (int i = 0; i < 3; i++)
        fi_settle();
    const char *after = fr_text(page_doc(&g.page), "after");
    os64_dom_event_t click = {.type = "click", .bubbles = true};
    os64_js_outcome_t outcome;
    yonder_scripts_dispatch(g.page.scripts, probe_id_in(page_doc(&g.page), "rd"), &click, NULL, &outcome);
    const char *later = fr_text(page_doc(&g.page), "later");
    const char *want_after, *want_later;
    if (into_frame) {
        want_after = "pa=F pact=pa phas=true ff=- fact=ff fhas=false | ";
        want_later = "pa=- pact=a phas=true ff=F fact=ff fhas=true | "
                     "P:blur pa,P:focusout pa,P:window blur,F:window focus,F:focus ff,F:focusin ff";
    } else if (same) {
        want_after = "pa=- pact=pa phas=true ff=F fact=ff fhas=true | ";
        want_later = "pa=F pact=pa phas=true ff=- fact=body fhas=false | "
                     "F:blur ff,F:focusout ff,F:window blur,P:window focus,P:focus pa,P:focusin pa";
    } else {
        want_after = "pa=- pact=pa phas=true cross | ";
        want_later = "pa=F pact=pa phas=true cross | P:window focus,P:focus pa,P:focusin pa";
    }
    char claim[320];
    snprintf(claim, sizeof(claim), "%s: right after the call (DEBTS: completed after the call)", what);
    check(strcmp(after, want_after) == 0, fi_name(name, sizeof(name), claim));
    if (strcmp(after, want_after) != 0)
        printf("  after: %s\n", after);
    snprintf(claim, sizeof(claim), "%s: after the task, Chrome's order (DEBTS: completed after the call)", what);
    check(strcmp(later, want_later) == 0, fi_name(name, sizeof(name), claim));
    if (strcmp(later, want_later) != 0)
        printf("  later: %s\n", later);
    frames_load_drop();
}

/* The parent's script removing the frame's focused field: the field's
 * blur and focusout reach its own listeners inside the parent's call (it
 * is out of the tree by then, so they reach nothing above it), the
 * frame's focus let go there (FOCUS.md § 5), and nothing more follows at
 * the next turn. The frame's keydown asks the parent by a message. */
#define FR_CHILD_ASKS FR_CHILD_STYLE \
    "<script>document.addEventListener('keydown',e=>{if(e.key==='k')parent.postMessage('rm','*')})</script>"
#define FR_PARENT_REMOVES "<p id=after>-</p><p id=later>-</p><script>const fr=document.getElementById('a');" \
    "const nm=n=>n?(n.id||n.nodeName.toLowerCase()):'-';const put=(id,t)=>document.getElementById(id).textContent=t;" \
    "addEventListener('message',e=>{if(e.data!=='rm')return;const d=fr.contentDocument,ff=d.getElementById('ff'),L=[];" \
    "for(const t of ['blur','focusout'])ff.addEventListener(t,e=>L.push(t+' '+nm(e.target)));" \
    "const pre=nm(d.activeElement)+' '+d.hasFocus();ff.remove();" \
    "put('after',pre+' | '+L.join(',')+' | '+nm(d.activeElement)+' '+d.hasFocus());" \
    "setTimeout(()=>put('later',L.join(',')),0)})</script>"
static void fr_removed_case(void)
{
    char name[300];
    Page *a = fi_page_around("", FR_PARENT_REMOVES, "https://fixture.test/fr-child", FR_CHILD_ASKS, true);
    if (a == NULL || fi_widget(a, "ff") == NULL) {
        check(false, fi_name(name, sizeof(name), "frame removal: the frame is laid out"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    fi_ui_click(104 + 60, 54 + 32);
    for (int i = 0; i < 2; i++)
        fi_settle();
    a = frames_of(&g.page, "a");
    check(a != NULL && focus_page() == a, fi_name(name, sizeof(name), "frame removal: the frame's field is focused"));
    fi_key('k');
    for (int i = 0; i < 3; i++)
        fi_settle();
    const char *after = fr_text(page_doc(&g.page), "after"), *later = fr_text(page_doc(&g.page), "later");
    static const char want[] = "ff true | blur ff,focusout ff | body true";
    check(strcmp(after, want) == 0,
          fi_name(name, sizeof(name), "frame removal: the field's blur and focusout inside the parent's call"));
    check(strcmp(later, "blur ff,focusout ff") == 0,
          fi_name(name, sizeof(name), "frame removal: nothing more at the next turn"));
    if (strcmp(after, want) != 0 || strcmp(later, "blur ff,focusout ff") != 0)
        printf("  after: %s / later: %s\n", after, later);
    frames_load_drop();
}

/* A timer's focus() into the frame queues the windows' blur and focus
 * with no window event to run them: the turn that ran the task runs them
 * too, before its update steps (focus_asks_now), so it ends with the
 * focus moved and nothing waiting, and no turn after it finds any left,
 * so the loop does not ring itself (main's BELL_SCRIPTS on `g.ninputs`). */
static void fr_drain_case(void)
{
    char name[300];
    Page *a = fi_page_around("", FR_PARENT_AFTER, "https://fixture.test/fr-child", FR_CHILD, true);
    if (a == NULL || fi_widget(a, "ff") == NULL) {
        check(false, fi_name(name, sizeof(name), "inputs drained: the frame is laid out"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    fi_ui_click(510, 112);
    /* One script_turn a turn, as main runs it, so nothing between turns
     * runs the inputs early (frames_scripts_settle turns the loop itself). */
    const os64_html_node_t *ff = probe_id_in(page_doc(a), "ff");
    int moved_at = -1, queued_before = 0, queued_then = 0, left_after = 0;
    bool moved = false;
    for (int turn = 0; turn < 12; turn++) {
        script_turn();
        bool focused = ff != NULL && (ff->state & OS64_HTML_STATE_FOCUS) != 0;
        if (moved_at < 0 && focused) {
            moved_at = turn;
            queued_then = g.ninputs;
            moved = focus_page() == frames_of(&g.page, "a");
        } else if (moved_at >= 0) {
            left_after += g.ninputs;
        } else {
            queued_before += g.ninputs;
        }
    }
    check(moved_at >= 0 && moved && queued_before == 0 && queued_then == 0,
          fi_name(name, sizeof(name), "inputs drained: the timer's turn moves the focus, its field :focus, nothing left queued"));
    check(moved_at >= 0 && left_after == 0, fi_name(name, sizeof(name), "inputs drained: no later turn finds any"));
    if (moved_at < 0 || !moved || queued_before != 0 || queued_then != 0 || left_after != 0)
        printf("  moved at turn %d (the frame focused %d, queued before %d, then %d), left after %d\n", moved_at,
               moved, queued_before, queued_then, left_after);
    frames_load_drop();
}

/* Twenty focus moves inside one frame, each its own task (the frame's own
 * script, on the parent's message): each costs the frame one layout, for
 * its :focus rules, and no gathering of its sheets (frame_gather). */
#define FR_CHILD_TOGGLE FR_CHILD_STYLE \
    "<script>var n=0;addEventListener('message',e=>{if(e.data==='focus')" \
    "document.getElementById(++n%2?'ff':'fb').focus()})</script>"
static void fr_moves_case(void)
{
    char name[300];
    Page *a = fi_page_around("", FR_PARENT_AFTER, "https://fixture.test/fr-child", FR_CHILD_TOGGLE, true);
    if (a == NULL || fi_widget(a, "ff") == NULL) {
        check(false, fi_name(name, sizeof(name), "frame moves: the frame is laid out"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    fi_key('m');
    for (int i = 0; i < 3; i++)
        fi_settle();
    uint64_t laid = s_frames_laid, tables = g.pages_made, beyond = os64_html_version_beyond_state(page_doc(a));
    /* The page posts it: the keys are the frame's now. */
    int moves = 0;
    for (int i = 0; i < 20; i++) {
        const os64_html_node_t *f = probe_id_in(page_doc(a), "ff");
        bool was = f != NULL && (f->state & OS64_HTML_STATE_FOCUS) != 0;
        (void)frames_js("document.getElementById('a').contentWindow.postMessage('focus','*')");
        for (int k = 0; k < 3; k++)
            fi_settle();
        moves += f != NULL && ((f->state & OS64_HTML_STATE_FOCUS) != 0) != was;
    }
    a = frames_of(&g.page, "a");
    const os64_html_node_t *ff = a != NULL ? probe_id_in(page_doc(a), "ff") : NULL;
    printf("  frame moves: %d moves, %llu frame layouts, %llu sheet tables, beyond %s\n", moves,
           (unsigned long long)(s_frames_laid - laid), (unsigned long long)(g.pages_made - tables),
           a != NULL && os64_html_version_beyond_state(page_doc(a)) == beyond ? "kept" : "moved");
    check(moves == 20 && ff != NULL && (ff->state & OS64_HTML_STATE_FOCUS) != 0,
          fi_name(name, sizeof(name), "frame moves: twenty of them, and the last one's element"));
    check(a != NULL && g.pages_made == tables && a->frame_gathered_at == os64_html_version(page_doc(a)),
          fi_name(name, sizeof(name), "frame moves: no sheet table is made again for a focus move"));
    check(s_frames_laid - laid <= 20, fi_name(name, sizeof(name), "frame moves: one frame layout a move at most"));
    frames_load_drop();
}

static void focus_frame_ring_cases(void)
{
    if (!s_frames_switch)
        return;
    uint64_t started_cycles = s_started_cycles;
    int64_t started_us = s_started_us, step_was = clock_step;
    frames_budget(false);
    for (int modern = 1; modern >= 0; modern--)
        for (int same = 1; same >= 0; same--)
            for (FrWay way = FR_MESSAGE; way <= FR_XDOC_PLAIN; way++)
                if ((same || (way != FR_PARENT_SCRIPT && way != FR_XDOC_PLAIN)) &&
                    (modern || way == FR_TAB || way == FR_PRESS))
                    fr_case(modern != 0, same != 0, way);
    fr_late_case(true, true);
    fr_late_case(true, false);
    fr_late_case(false, false);
    fr_moves_case();
    fr_removed_case();
    fr_drain_case();
    s_started_cycles = started_cycles;
    s_started_us = started_us;
    clock_step = step_was;
}
