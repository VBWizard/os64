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
    s_started_cycles = started_cycles;
    s_started_us = started_us;
    clock_step = step_was;
}
