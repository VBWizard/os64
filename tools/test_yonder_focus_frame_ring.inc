/* A FRAME'S FIELD FOCUSED AFTER ITS LOAD (FOCUS.md § 6, F2a; Chrome 159's
 * m8 in the kit): its own script answering the parent's message, the
 * parent's script reaching into it (same origin only), Tab from the
 * parent's field, a press on it, and its own script answering a message
 * the parent posts from a button's click. Each way, as in Chrome, leaves
 * the frame the focused document and its field matching :focus and
 * :focus-visible, the keyboard in its widget, and the user-agent ring
 * drawn round it. The script ways reach the frame through contentWindow
 * and contentDocument, which the Modern Web's DOM has, so the classic
 * reading runs the person's ways alone. A script's way into the frame is
 * a task outside any window event, whose windows' blur and focus wait for
 * the next turn (script_turn); the cases settle three turns.
 * Included after the frames input and forms paint helpers
 * (fi_page_around, fi_widget, fp_screen), whose parent and frame these
 * are: the frame's content box is at 104,54. */

#define FR_CHILD "<!doctype html><style>html,body{margin:0;background:#0f0}" \
    "input{position:absolute;left:20px;top:20px;width:150px;height:24px;box-sizing:border-box;margin:0}</style>" \
    "<input id=ff><script>addEventListener('message',e=>{if(e.data==='focus')document.getElementById('ff').focus()})" \
    "</script>"

/* The parent's field and button, clear of the frame, and its keys: `m`
 * posts the frame `focus`, `d` focuses the frame's field from here. */
#define FR_PARENT_AFTER "<input id=pa style=position:absolute;left:500px;top:20px;width:100px;height:20px;margin:0>" \
    "<button id=pb style=position:absolute;left:500px;top:60px;width:60px;height:24px;margin:0>post</button>" \
    "<script>const fr=document.getElementById('a');" \
    "document.addEventListener('keydown',e=>{if(e.key==='m'){fr.contentWindow.postMessage('focus','*');" \
    "e.preventDefault()}if(e.key==='d'){fr.contentDocument.getElementById('ff').focus();e.preventDefault()}});" \
    "document.getElementById('pb').addEventListener('click',()=>fr.contentWindow.postMessage('focus','*'))" \
    "</script>"

typedef enum { FR_MESSAGE, FR_PARENT_SCRIPT, FR_TAB, FR_PRESS, FR_BUTTON } FrWay;

static const char *fr_way_name(FrWay way)
{
    return way == FR_MESSAGE ? "its own script, on the parent's message"
           : way == FR_PARENT_SCRIPT ? "the parent's script"
           : way == FR_TAB ? "Tab from the parent's field"
           : way == FR_PRESS ? "a press on it"
                             : "its own script, on a message the parent's button posts";
}

/* Rows of the field's top edge, at its middle, that the ring's #101010
 * covers: the ring is 2px inside the border box (fp_field_box). */
static int fr_ring_rows(void)
{
    int n = 0;
    for (int32_t y = 54 + 17; y <= 54 + 24; y++)
        n += fp_px(104 + 95, y) == 0x101010u;
    return n;
}

static void fr_case(bool modern, bool same, FrWay way)
{
    char name[400], what[200];
    const char *url = same ? "https://fixture.test/fr-child" : "https://other.test/fr-child";
    Page *a = fi_page_around("", FR_PARENT_AFTER, url, FR_CHILD, modern);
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
    /* The parent's field first, by a press, as a person starts. */
    fi_ui_click(510, 30);
    fi_settle();
    switch (way) {
    case FR_MESSAGE: fi_key('m'); break;
    case FR_PARENT_SCRIPT: fi_key('d'); break;
    case FR_TAB: fi_tab(true); break;
    case FR_PRESS: fi_ui_click(104 + 60, 54 + 32); break;
    case FR_BUTTON: fi_ui_click(510, 72); break;
    }
    for (int i = 0; i < 3; i++)
        fi_settle();
    a = frames_of(&g.page, "a");
    ff = fi_widget(a, "ff");
    const os64_html_node_t *n = a != NULL ? probe_id_in(page_doc(a), "ff") : NULL;
    fp_paint();
    bool focused = focus_page() == a && ff != NULL && g.ui.focus == ff->w;
    bool bits = n != NULL && (n->state & OS64_HTML_STATE_FOCUS) != 0 && (n->state & OS64_HTML_STATE_FOCUS_VISIBLE) != 0;
    int rows = fr_ring_rows();
    char claim[320];
    snprintf(claim, sizeof(claim), "%s: the frame focused, its field's widget has the keyboard", what);
    check(focused, fi_name(name, sizeof(name), claim));
    snprintf(claim, sizeof(claim), "%s: the field matches :focus and :focus-visible", what);
    check(bits, fi_name(name, sizeof(name), claim));
    snprintf(claim, sizeof(claim), "%s: its ring is drawn", what);
    check(rows == 2, fi_name(name, sizeof(name), claim));
    if (!focused || !bits || rows != 2)
        printf("  focus page %s, keyboard %s, state 0x%x, ring rows %d\n", focus_page() == a ? "the frame" : "not the frame",
               ff != NULL && g.ui.focus == ff->w ? "the field" : "elsewhere", n != NULL ? (unsigned)n->state : 0u, rows);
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
            for (FrWay way = FR_MESSAGE; way <= FR_BUTTON; way++)
                if ((same || way != FR_PARENT_SCRIPT) && (modern || way == FR_TAB || way == FR_PRESS))
                    fr_case(modern != 0, same != 0, way);
    s_started_cycles = started_cycles;
    s_started_us = started_us;
    clock_step = step_was;
}
