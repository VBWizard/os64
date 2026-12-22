/* A FRAME'S FOCUS AT ITS LOAD (FOCUS.md §§ 3 and 4, F2b; m6's frame rows): a
 * frame's own inline focus() takes the window's focus, its parent's
 * activeElement becoming the frame element; a same-origin frame's
 * autofocus candidate is focused when its parent has nothing focused, and
 * nothing is when the parent has, or when the frame is of another origin.
 * Included after the frames input and forms paint helpers (fi_page,
 * fi_widget), whose parent and frame these are. */

/* The id of the element focused in document `p`, "" for none. */
static const char *ff_focused_in(Page *p)
{
    const os64_html_node_t *focused = NULL;
    if (p == NULL || !yonder_scripts_focused(page_host(p), &focused) || focused == NULL)
        return "";
    const os64_html_attr_t *id = os64_html_attr_ns(focused, NULL, "id");
    return id != NULL ? id->value : "?";
}

/* 500 ms on, in a frame of the display: the rendering update, where
 * autofocus is flushed. */
static void ff_rendering_update(void)
{
    now_ms += 500;
    host_frame();
    (void)script_turn();
    fi_settle();
}

static const char *ff_name(char *out, size_t cap, bool modern, const char *what)
{
    snprintf(out, cap, "frame focus at load (%s): %s", modern ? "modern" : "classic", what);
    return out;
}

/* The parent's `body`, its frame `a` answered `child` at `child_url`:
 * then, after the rendering update, the parent document's own focused
 * element is `parent_want` and the frame's `frame_want` ("" for none).
 * When the frame has it, the frame is the focused document, the parent's
 * activeElement is the frame element (as script reads it, with the Modern
 * Web's DOM), and the frame's field matches :focus and :focus-visible with
 * the keyboard in its widget; when the parent's own field has it, that
 * field does. */
static void ff_case(bool modern, const char *how, const char *body, const char *child_url, const char *child,
                    const char *parent_want, const char *frame_want)
{
    char name[200], what[200];
    Page *a = fi_page(body, child_url, child, modern);
    if (a == NULL) {
        check(false, ff_name(name, sizeof(name), modern, "the frame is laid out"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    ff_rendering_update();
    a = frames_of(&g.page, "a");
    const char *pgot = ff_focused_in(&g.page), *fgot = ff_focused_in(a);
    snprintf(what, sizeof(what), "%s: the parent's focus is '%s' and the frame's '%s'", how, parent_want, frame_want);
    check(os64_streq(pgot, parent_want) && os64_streq(fgot, frame_want), ff_name(name, sizeof(name), modern, what));
    if (!os64_streq(pgot, parent_want) || !os64_streq(fgot, frame_want))
        printf("  parent '%s', frame '%s'\n", pgot, fgot);
    if (frame_want[0] != '\0') {
        snprintf(what, sizeof(what), "%s: the frame is the focused document", how);
        check(focus_page() == a, ff_name(name, sizeof(name), modern, what));
        if (modern) {
            (void)frames_js("L(document.activeElement?document.activeElement.id:'-')");
            snprintf(what, sizeof(what), "%s: the parent's activeElement is the frame element", how);
            check(fi_out_is("a"), ff_name(name, sizeof(name), modern, what));
        }
    }
    const Page *owner = frame_want[0] != '\0' ? a : parent_want[0] != '\0' ? &g.page : NULL;
    const char *id = owner == a ? frame_want : parent_want;
    if (owner != NULL) {
        const os64_html_node_t *n = probe_id_in(owner->way.doc, id);
        FormWidget *fw = fi_widget(owner, id);
        snprintf(what, sizeof(what), "%s: '%s' matches :focus and :focus-visible, its widget has the keyboard", how, id);
        check(n != NULL && (n->state & OS64_HTML_STATE_FOCUS) != 0 && (n->state & OS64_HTML_STATE_FOCUS_VISIBLE) != 0 &&
                  fw != NULL && g.ui.focus == fw->w,
              ff_name(name, sizeof(name), modern, what));
    }
    frames_load_drop();
}

static void focus_frames_round(bool modern)
{
    static const char frame_head[] = "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style>";
    char child[512];
    snprintf(child, sizeof(child), "%s<input id=f><script>document.getElementById('f').focus();</script>", frame_head);
    ff_case(modern, "a frame's inline focus()", "", "https://fixture.test/ff-script", child, "", "f");
    snprintf(child, sizeof(child), "%s<input id=f autofocus>", frame_head);
    ff_case(modern, "a frame's autofocus, nothing focused above it", "", "https://fixture.test/ff-auto", child, "",
            "f");
    ff_case(modern, "a frame's autofocus, the parent's field focused",
            "<input id=pa><script>document.getElementById('pa').focus();</script>", "https://fixture.test/ff-auto",
            child, "pa", "");
    ff_case(modern, "a frame's autofocus, the frame of another origin", "", "https://other.test/ff-auto", child, "",
            "");
}

static void focus_frames_cases(void)
{
    if (!s_frames_switch)
        return;
    uint64_t started_cycles = s_started_cycles;
    int64_t started_us = s_started_us, step_was = clock_step;
    frames_budget(false);
    focus_frames_round(true);
    focus_frames_round(false);
    s_started_cycles = started_cycles;
    s_started_us = started_us;
    clock_step = step_was;
}
