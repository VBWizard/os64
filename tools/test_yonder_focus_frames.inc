/* A FRAME'S FOCUS AT ITS LOAD (FOCUS.md §§ 3 and 4, F2b; m6's frame rows): a
 * frame's own inline focus() takes the window's focus, its parent's
 * activeElement becoming the frame element; a same-origin frame's
 * autofocus candidate is focused when its parent has nothing focused, and
 * nothing is when the parent has, or when the frame is of another origin
 * or sandboxed;
 * then the lifecycle of autofocus's processed flag across the tree, and a
 * frame's focus step asking for the window's frame.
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

/* Whether ff_rendering_update opens a frame only when the window asked for
 * one (host_frame_asked). */
static bool ff_asked_only;

/* 500 ms on, in a frame of the display: the rendering update, where
 * autofocus is flushed. With ff_asked_only, the turn the 500 ms brought,
 * then the frame's turn only if the window asked for one. */
static void ff_rendering_update(void)
{
    now_ms += 500;
    if (ff_asked_only) {
        (void)script_turn();
        fi_settle();
        if (!host_frame_asked())
            return;
    } else {
        host_frame();
    }
    (void)script_turn();
    fi_settle();
}

static const char *ff_name(char *out, size_t cap, bool modern, const char *what)
{
    snprintf(out, cap, "frame focus at load (%s): %s", modern ? "modern" : "classic", what);
    return out;
}

/* The parent's `body`, its frame `a` answered `child` at `child_url`:
 * then, after `updates` rendering updates 500 ms apart, the parent
 * document's own focused element is `parent_want` and the frame's
 * `frame_want` ("" for none, or for a frame gone). When the frame has it,
 * the frame is the focused document, the parent's activeElement is the
 * frame element (as script reads it, with the Modern Web's DOM), and the
 * frame's field matches :focus and :focus-visible with the keyboard in its
 * widget; when the parent's own field has it, that field does. */
static void ff_case_after(bool modern, const char *how, const char *body, const char *child_url, const char *child,
                          int updates, const char *parent_want, const char *frame_want)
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
    for (int i = 0; i < updates; i++)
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

static void ff_case(bool modern, const char *how, const char *body, const char *child_url, const char *child,
                    const char *parent_want, const char *frame_want)
{
    ff_case_after(modern, how, body, child_url, child, 1, parent_want, frame_want);
}

/* Attributes ff_nested gives frame `b`'s element besides its id and src,
 * each with a space before it; "" for none. */
static const char *ff_inner_attrs = "";
/* A frame `a` at `a_url`, its document ending in `a_tail`, whose own frame
 * `b` at `b_url` holds an autofocus candidate: the candidate is focused
 * only when every document above it is of its origin (HTML's insertion
 * steps), no frame document from it up to the root's child is targeted
 * and its own is not sandboxed (FOCUS.md § 4). Says too whether `b` was
 * given a member at all. */
static void ff_nested(bool modern, const char *how, const char *a_url, const char *b_url, const char *a_tail, bool want)
{
    char name[200], what[200], child[500], plain[200];
    fake_answer(NULL, b_url, 200, FI_HTML_TYPE,
                "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style><input id=g autofocus>");
    snprintf(child, sizeof(child),
             "<style>html,body{margin:0}iframe{display:block;width:200px;height:60px;border:0}</style>"
             "<iframe id=b%s src=%s></iframe>%s", ff_inner_attrs, b_url, a_tail);
    // The frame's address with its fragment answers as the one without.
    os64_strcopy(plain, sizeof(plain), a_url);
    char *hash = strchr(plain, '#');
    if (hash != NULL) {
        *hash = '\0';
        fake_answer(NULL, plain, 200, FI_HTML_TYPE, child);
    }
    Page *a = fi_page("", a_url, child, modern);
    fi_settle();
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    ff_rendering_update();
    ff_rendering_update();
    a = frames_of(&g.page, "a");
    Page *b = a != NULL ? frames_of(a, "b") : NULL;
    snprintf(what, sizeof(what), "%s: the inner frame is laid out", how);
    check(b != NULL && b->tree != NULL, ff_name(name, sizeof(name), modern, what));
    printf("  %s (%s): the inner frame %s a member\n", how, modern ? "modern" : "classic",
           b != NULL && b->frame_host != NULL ? "has" : "has no");
    const char *got = ff_focused_in(b);
    snprintf(what, sizeof(what), "%s: the inner frame's candidate %s", how, want ? "is focused" : "is not");
    check(os64_streq(got, want ? "g" : ""), ff_name(name, sizeof(name), modern, what));
    if (!os64_streq(got, want ? "g" : ""))
        printf("  inner frame '%s'\n", got);
    frames_load_drop();
}

/* A same-origin frame whose own script focused its field, then a person's
 * press in the parent, which takes the window's focus to the root while
 * the frame's document keeps its focused element; then a candidate the
 * frame's script inserts is focused, since HTML asks only whether the
 * top-level document's focused area is that document itself. */
static void ff_remembered(bool modern)
{
    char name[200], what[200], child[600];
    static const char how[] = "the frame remembers its field, a press gives the root the focus, then the frame's candidate";
    snprintf(child, sizeof(child),
             "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style>"
             "<input id=f><script>document.getElementById('f').focus();setTimeout(function(){"
             "var i=document.createElement('input');i.id='g';i.autofocus=true;document.body.appendChild(i);},1600);"
             "</script>");
    Page *a = fi_page("", "https://fixture.test/ff-remember", child, modern);
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    ff_rendering_update();
    fi_click(500, 400);
    snprintf(what, sizeof(what), "%s: the press gives the root the window's focus", how);
    check(a != NULL && focus_page() == &g.page, ff_name(name, sizeof(name), modern, what));
    for (int i = 0; i < 4; i++)
        ff_rendering_update();
    a = frames_of(&g.page, "a");
    const char *got = ff_focused_in(a);
    snprintf(what, sizeof(what), "%s: the candidate is focused", how);
    check(os64_streq(got, "g") && focus_page() == a, ff_name(name, sizeof(name), modern, what));
    if (!os64_streq(got, "g"))
        printf("  frame '%s', parent '%s'\n", got, ff_focused_in(&g.page));
    frames_load_drop();
}

/* A FRAME'S FOCUS BEFORE THE UPDATE STEPS' CALLBACKS (focus_asks_now): a
 * same-origin frame's autofocus candidate, or (`by_timer`) the parent's
 * timer focusing the frame's field, then the parent's and the frame's
 * next animation frame callbacks. Each record is the parent's
 * activeElement, the frame's activeElement and the frame's hasFocus(), at
 * the frame's focus and focusin and at each callback; the windows' blur
 * and focus are recorded by name. Chrome 159 (the kit's
 * af-fraf-chrome.json): the windows' pair, the frame's focus and focusin,
 * then both callbacks, each reading the frame element, the field and
 * true. A timer's call reads the split state inside it (DEBTS.md, "A
 * script's focus() into another document of the window is completed
 * after the call").
 * The Modern Web's DOM alone: the classic one has no contentDocument. */
static void ff_raf(bool modern, bool by_timer)
{
    char name[200], what[200], child[900], body[900];
    static const char frame_head[] = "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style>";
    /* The frame keeps the recorder: its parse can come before the
     * parent's scripts after FI_PARENT's have run. */
    snprintf(body, sizeof(body), "%s",
             by_timer ? "<script>setTimeout(function(){var fw=document.getElementById('a').contentWindow;fw.arm();"
                        "fw.document.getElementById('f').focus();fw.S('after');},900);</script>"
                      : "");
    snprintf(child, sizeof(child),
             "%s<input id=f%s><script>var P=parent;function I(e){return e?(e.id||e.tagName):'null'}"
             "function S(t){P.L(t+':'+I(P.document.activeElement)+','+I(document.activeElement)+','+"
             "document.hasFocus())}"
             "function arm(){P.requestAnimationFrame(function(){S('top-raf')});"
             "requestAnimationFrame(function(){S('frame-raf')})}"
             "P.addEventListener('blur',function(){P.L('wblur')});"
             "addEventListener('focus',function(){P.L('wfocus')});"
             "document.addEventListener('focus',function(e){S('focus@'+I(e.target))},true);"
             "document.addEventListener('focusin',function(e){S('focusin@'+I(e.target))},true);%s</script>",
             frame_head, by_timer ? "" : " autofocus", by_timer ? "" : "arm();");
    const char *how = by_timer ? "a timer focuses the frame's field" : "a frame's candidate";
    Page *a = fi_page_around(body, "", "https://fixture.test/ff-raf", child, modern);
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    for (int i = 0; i < 4; i++)
        ff_rendering_update();
    const char *want = by_timer ? "after:BODY,f,false|wblur|wfocus|focus@f:a,f,true|focusin@f:a,f,true|"
                                  "top-raf:a,f,true|frame-raf:a,f,true"
                                : "wblur|wfocus|focus@f:a,f,true|focusin@f:a,f,true|top-raf:a,f,true|frame-raf:a,f,true";
    snprintf(what, sizeof(what), "%s: the focus reaches the window before the animation frame callbacks", how);
    check(a != NULL && fi_out_is(want), ff_name(name, sizeof(name), modern, what));
    if (a == NULL || !fi_out_is(want))
        printf("  out: %s\n", probe_text_of("out"));
    frames_load_drop();
}

/* AUTOFOCUS'S FLAG AND ITS REFUSALS across the tree (FOCUS.md § 4's
 * lifecycle table): a share refused for its origin sets nothing, the
 * root's focus alone is asked, the flag outlives the frame whose candidate
 * set it and refuses a share made after it, an inner frame under one of
 * another origin is refused, a sandboxed frame is, at either depth, a
 * frame's own target refuses its candidates
 * while it stands, and the window's focus in a frame refuses the root's. */
static void focus_frames_autofocus_round(bool modern)
{
    static const char frame_head[] = "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style>";
    static const char late[] = "<script>setTimeout(function(){var i=document.createElement('input');i.id='late';"
                               "i.autofocus=true;document.body.appendChild(i);},800);</script>";
    char child[600], body[600];
    snprintf(child, sizeof(child), "%s<input id=f autofocus>", frame_head);
    ff_case_after(modern, "a frame of another origin refused, then the root's own candidate", late,
                  "https://other.test/ff-auto", child, 4, "late", "");
    ff_remembered(modern);
    snprintf(child, sizeof(child), "%s<input id=f autofocus>", frame_head);
    snprintf(body, sizeof(body),
             "<script>setTimeout(function(){document.getElementById('a').remove();},600);"
             "setTimeout(function(){var i=document.createElement('input');i.id='late';i.autofocus=true;"
             "document.body.appendChild(i);},1200);</script>");
    ff_case_after(modern, "a frame's candidate focused, the frame removed, then the root's candidate", body,
                  "https://fixture.test/ff-gone", child, 5, "", "");
    ff_nested(modern, "a frame of the root's origin inside one of another", "https://other.test/ff-mid",
              "https://fixture.test/ff-gc", "", false);
    ff_nested(modern, "a frame of the root's origin inside one of its origin", "https://fixture.test/ff-mid",
              "https://fixture.test/ff-gc", "", true);
    ff_nested(modern, "a frame of another origin inside one of its own, under the root", "https://other.test/ff-mid",
              "https://other.test/ff-gc", "", false);
    ff_nested(modern, "a frame inside one that is targeted", "https://fixture.test/ff-midt#t",
              "https://fixture.test/ff-gc", "<p id=t style='margin-top:400px'>t</p>", false);
    /* A sandboxed document focuses no candidate, though of the root's
     * origin and running scripts (Chrome 159: chrome_f33b_mut.txt, af-ss
     * and af-nest; af-n, unsandboxed, focuses it). */
    snprintf(child, sizeof(child), "%s<input id=f autofocus>", frame_head);
    fi_frame_attrs = " sandbox='allow-scripts allow-same-origin'";
    ff_case(modern, "a sandboxed frame of the root's origin", "", "https://fixture.test/ff-sandbox", child, "", "");
    fi_frame_attrs = "";
    ff_inner_attrs = " sandbox='allow-scripts allow-same-origin'";
    ff_nested(modern, "a sandboxed frame of the root's origin inside one of its origin", "https://fixture.test/ff-mid",
              "https://fixture.test/ff-gc", "", false);
    ff_inner_attrs = "";
    snprintf(child, sizeof(child), "%s<input id=f autofocus><p id=t style='margin-top:400px'>t</p>", frame_head);
    fake_answer(NULL, "https://fixture.test/ff-frag", 200, FI_HTML_TYPE, child);
    ff_case(modern, "a frame's address names an element of it", "", "https://fixture.test/ff-frag#t", child, "", "");
    /* A frame's trip asks for its address without the fragment, and the
     * case before took that answer. */
    fake_answer(NULL, "https://fixture.test/ff-frag", 200, FI_HTML_TYPE, child);
    ff_case(modern, "a frame's address names none", "", "https://fixture.test/ff-frag#nowhere", child, "", "f");
    /* A frame's target follows its fragment after its load (page_target):
     * its own fragment navigation to an element refuses a candidate
     * inserted after it; arrived at an element, a fragment leaving it lets
     * the next one in. */
    snprintf(child, sizeof(child), "%s<p id=t>t</p><script>setTimeout(function(){location.hash='t';},600);"
             "setTimeout(function(){var i=document.createElement('input');i.id='late';i.autofocus=true;"
             "document.body.appendChild(i);},1200);</script>", frame_head);
    ff_case_after(modern, "a frame's fragment navigation to an element, then its candidate", "",
                  "https://fixture.test/ff-tgo", child, 8, "", "");
    snprintf(child, sizeof(child), "%s<p id=t>t</p><script>setTimeout(function(){location.hash='';},600);"
             "setTimeout(function(){var i=document.createElement('input');i.id='late';i.autofocus=true;"
             "document.body.appendChild(i);},1200);</script>", frame_head);
    fake_answer(NULL, "https://fixture.test/ff-tleave", 200, FI_HTML_TYPE, child);
    ff_case_after(modern, "a frame arrived at an element, its fragment cleared, then its candidate", "",
                  "https://fixture.test/ff-tleave#t", child, 8, "", "late");
    /* A frame refused for its target lets its later candidates in once the
     * target goes: a fragment leaving it, one too long to keep (which names
     * none), or a navigation to another document. */
    static const char refused[] = "%s<input id=f autofocus><p id=t style='margin-top:400px'>t</p><script>"
                                  "setTimeout(function(){%s},600);"
                                  "setTimeout(function(){var i=document.createElement('input');i.id='late';"
                                  "i.autofocus=true;document.body.appendChild(i);},1200);</script>";
    snprintf(child, sizeof(child), refused, frame_head, "location.hash='';");
    fake_answer(NULL, "https://fixture.test/ff-trefuse", 200, FI_HTML_TYPE, child);
    ff_case_after(modern, "a frame refused for its target, its fragment cleared, then its next candidate", "",
                  "https://fixture.test/ff-trefuse#t", child, 8, "", "late");
    snprintf(child, sizeof(child), refused, frame_head, "location.hash='x'.repeat(300);");
    fake_answer(NULL, "https://fixture.test/ff-tlong", 200, FI_HTML_TYPE, child);
    ff_case_after(modern, "a frame refused for its target, a fragment too long to keep, then its next candidate", "",
                  "https://fixture.test/ff-tlong#t", child, 8, "", "late");
    snprintf(body, sizeof(body), "%s<input id=g autofocus>", frame_head);
    fake_answer(NULL, "https://fixture.test/ff-next", 200, FI_HTML_TYPE, body);
    snprintf(child, sizeof(child),
             "%s<input id=f autofocus><p id=t style='margin-top:400px'>t</p><script>"
             "setTimeout(function(){location.href='https://fixture.test/ff-next';},600);</script>", frame_head);
    fake_answer(NULL, "https://fixture.test/ff-tnav", 200, FI_HTML_TYPE, child);
    ff_case_after(modern, "a frame refused for its target, then a document of its own with a candidate", "",
                  "https://fixture.test/ff-tnav#t", child, 8, "", "g");
    /* The window's focus in a frame refuses the root's candidate: the
     * top-level document's focused area is not the document itself. */
    snprintf(child, sizeof(child), "%s<input id=f><script>document.getElementById('f').focus();</script>", frame_head);
    ff_case_after(modern, "a frame's inline focus(), then the root's candidate", late, "https://fixture.test/ff-script",
                  child, 4, "", "f");
    /* The flag set by the root's candidate refuses a frame's share made
     * after it, though the root's field was let go. */
    snprintf(child, sizeof(child),
             "%s<p>a</p><script>setTimeout(function(){location.href='https://fixture.test/ff-next';},900);</script>",
             frame_head);
    ff_case_after(modern, "the root's candidate focused and let go, then a frame's new document with a candidate",
                  "<input id=pa autofocus><script>setTimeout(function(){document.getElementById('pa').blur();},600);"
                  "</script>",
                  "https://fixture.test/ff-flagged", child, 6, "", "");
    if (modern) {
        ff_raf(modern, false);
        ff_raf(modern, true);
    }
}

/* THE ROOT'S PROCESSED FLAG (FOCUS.md § 4): the root's candidate focused,
 * then let go (`gone`, a script that blurs or removes it) so the root
 * document itself has the focus, then a same-origin frame its script adds
 * with a candidate: that frame's share did not exist at the flush, so only
 * the flag refuses it, and nothing is focused. */
static void ff_flagged_new_frame(bool modern, const char *how, const char *gone)
{
    char name[200], what[200], body[700];
    fake_answer(NULL, "https://fixture.test/ff-new", 200, FI_HTML_TYPE,
                "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style><input id=g autofocus>");
    snprintf(body, sizeof(body),
             "<input id=pa autofocus><script>setTimeout(function(){%s},600);"
             "setTimeout(function(){var f=document.createElement('iframe');f.id='n';"
             "f.src='https://fixture.test/ff-new';document.body.appendChild(f);},1200);</script>",
             gone);
    Page *a = fi_page(body, "https://fixture.test/ff-plain", "<p>plain</p>", modern);
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    ff_rendering_update();
    const char *first = ff_focused_in(&g.page);
    bool first_pa = os64_streq(first, "pa");
    for (int i = 0; i < 7; i++)
        ff_rendering_update();
    Page *n = frames_of(&g.page, "n");
    const char *root_now = ff_focused_in(&g.page), *frame_now = ff_focused_in(n);
    snprintf(what, sizeof(what), "%s: the root's candidate focused, then the new frame's refused", how);
    check(a != NULL && first_pa && n != NULL && n->tree != NULL && os64_streq(root_now, "") &&
              os64_streq(frame_now, "") && focus_page() == &g.page,
          ff_name(name, sizeof(name), modern, what));
    if (!first_pa || n == NULL || n->tree == NULL || !os64_streq(root_now, "") || !os64_streq(frame_now, "") ||
        focus_page() != &g.page)
        printf("  first '%s'; frame n %s; root '%s', frame '%s'; the focus page is %s\n", first,
               n == NULL ? "missing" : n->tree == NULL ? "not laid out" : "laid out", root_now, frame_now,
               focus_page() == &g.page ? "the root" : focus_page() == n ? "the new frame" : "another");
    frames_load_drop();
}

/* A frame's focus step asks for the window's frame (focus_frame_due): the
 * frame's field its script focused is let go when its timer disables it,
 * in every frame of the display and (`asked`) with frames opened only when
 * the window asked for one. The timer sets the attribute, which both DOMs
 * have: the classic DOM does not reflect a control's `disabled`. */
static void ff_step_asked(bool modern, bool asked)
{
    char name[200], what[200], child[600];
    const char *how = asked ? "a frame's field disabled by its timer, frames opened only when asked for"
                            : "a frame's field disabled by its timer";
    snprintf(child, sizeof(child),
             "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style><input id=f><script>"
             "document.getElementById('f').focus();"
             "setTimeout(function(){document.getElementById('f').setAttribute('disabled','');},1200);</script>");
    Page *a = fi_page("", "https://fixture.test/ff-step", child, modern);
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    ff_asked_only = asked;
    ff_rendering_update();
    a = frames_of(&g.page, "a");
    const char *before = ff_focused_in(a);
    for (int i = 0; i < 4; i++)
        ff_rendering_update();
    a = frames_of(&g.page, "a");
    const char *after = ff_focused_in(a);
    ff_asked_only = false;
    snprintf(what, sizeof(what), "%s: focused, then let go", how);
    check(os64_streq(before, "f") && os64_streq(after, ""), ff_name(name, sizeof(name), modern, what));
    if (!os64_streq(before, "f") || !os64_streq(after, ""))
        printf("  frame '%s' then '%s'\n", before, after);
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
    // A frame's candidate is itself the window's reason to ask for a frame.
    ff_asked_only = true;
    ff_case(modern, "a frame's autofocus, a frame opened only when asked for", "", "https://fixture.test/ff-auto",
            child, "", "f");
    ff_asked_only = false;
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
    focus_frames_autofocus_round(true);
    focus_frames_autofocus_round(false);
    for (int modern = 1; modern >= 0; modern--) {
        ff_step_asked(modern, true);
        ff_step_asked(modern, false);
        ff_flagged_new_frame(modern, "blurred", "document.getElementById('pa').blur();");
        ff_flagged_new_frame(modern, "removed", "document.getElementById('pa').remove();");
    }
    s_started_cycles = started_cycles;
    s_started_us = started_us;
    clock_step = step_was;
}
