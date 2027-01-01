/* A FOCUS DURING THE FIRST LOAD (FOCUS.md § 3's hand-off and § 4's
 * AUTOFOCUS, F2b): a script's focus() at the inline script holds at once
 * and after the load, as in other browsers (i01, i02): activeElement,
 * :focus, and the keyboard in the field's widget, which the first layout
 * makes after the steps ran. A page reached by a navigation from another
 * does the same. Then § 4's autofocus table for the top-level document.
 * Included after the loop's helpers, whose streamed load is the one a
 * window makes. */

/* A navigation from the page on screen to `rest`, streamed as loop_page
 * streams the first. */
static void focus_load_next(const char *rest)
{
    start_trip("http://fixture.test/q", NULL, NULL, NAV_GO, WAY_BY_BROWSER, NULL);
    char *html = pad_page(rest);
    way_head_t h = stream_head("text/html", "", false);
    yonder_mail_post_head(g.stream.mail, &h);
    stream_post_body((const uint8_t *)html, strlen(html), YONDER_STREAM_CHUNK);
    stream_post_verdict(true, OS64_FETCH_OK, "");
    free(html);
}

/* What the page and the window say of field `a` once 500 ms have passed
 * after the load with no window event (whose turn reconciles the keyboard
 * anyway, inputs_run): the focus, :focus and the keyboard all on it. */
static void focus_load_holds(const char *how)
{
    char name[160];
    now_ms += 500;
    (void)script_turn();
    (void)loop_settle();
    const os64_html_node_t *focused = NULL;
    FormWidget *fw = probe_field("a");
    bool dom = yonder_scripts_focused(g.page.scripts, &focused) && focused == probe_id("a");
    snprintf(name, sizeof(name), "focus at load (%s): activeElement holds the field after the load", how);
    check(dom, name);
    snprintf(name, sizeof(name), "focus at load (%s): it matches :focus", how);
    check(probe_id("a") != NULL && (probe_id("a")->state & OS64_HTML_STATE_FOCUS) != 0, name);
    snprintf(name, sizeof(name), "focus at load (%s): its widget has the keyboard", how);
    check(fw != NULL && g.ui.focus == fw->w, name);
    if (fw == NULL || g.ui.focus != fw->w)
        printf("  widget %p hidden %d; the keyboard on %p (view %p)\n", (void *)(fw ? fw->w : NULL),
               fw ? (int)fw->w->hidden : -1, (void *)g.ui.focus, (void *)&g.view);
}

/* The id of the page's focused element 500 ms after its load, in a frame
 * of the display (the rendering update, where autofocus is flushed), ""
 * for none. */
static const char *focus_load_focused(void)
{
    now_ms += 500;
    host_frame();
    (void)script_turn();
    (void)loop_settle();
    const os64_html_node_t *focused = NULL;
    if (!yonder_scripts_focused(g.page.scripts, &focused) || focused == NULL)
        return "";
    const os64_html_attr_t *id = os64_html_attr_ns(focused, NULL, "id");
    return id != NULL ? id->value : "?";
}

/* The same where a frame of the display opens only when the window asked
 * for one (host_frame_asked): the turn the 500 ms brought, then the loop's
 * look and, when it asked, the frame's turn. */
static const char *focus_load_focused_asked(void)
{
    now_ms += 500;
    (void)script_turn();
    (void)loop_settle();
    if (host_frame_asked()) {
        (void)script_turn();
        (void)loop_settle();
    }
    const os64_html_node_t *focused = NULL;
    if (!yonder_scripts_focused(g.page.scripts, &focused) || focused == NULL)
        return "";
    const os64_html_attr_t *id = os64_html_attr_ns(focused, NULL, "id");
    return id != NULL ? id->value : "?";
}

/* WHAT ASKS FOR THE FRAME (FOCUS.md § 4's table of askers): with
 * a frame opening only when the window asks for one, `page` loaded, then
 * after `updates` looks 500 ms apart the focused element is `want` ("" for
 * none); and once it is, a further look asks for no frame, so a page with
 * nothing owed stays idle. */
static void focus_asked_case(const char *how, const char *page, int updates, const char *want)
{
    char name[200];
    loop_page(page);
    bool arrived = loop_settle() && g.page.tree != NULL;
    const char *got = "";
    for (int i = 0; i < updates; i++)
        got = focus_load_focused_asked();
    snprintf(name, sizeof(name), "frame asked for (%s): %s", how,
             want[0] != '\0' ? "the element is focused" : "nothing is focused");
    check(arrived && os64_streq(got, want), name);
    if (!os64_streq(got, want))
        printf("  focused '%s', wanted '%s'\n", got, want);
    now_ms += 500;
    (void)script_turn();
    (void)loop_settle();
    snprintf(name, sizeof(name), "frame asked for (%s): then the page asks for no frame", how);
    check(!host_frame_asked(), name);
    loop_drop();
}

static void focus_asked_cases(void)
{
    // A covered window runs no step, so a page arriving covered asks for no
    // frame for its candidate until it is shown.
    loop_page("<input id=a><input id=b autofocus>");
    g.covered = true;
    bool covered_arrived = loop_settle() && g.page.tree != NULL;
    now_ms += 500;
    (void)script_turn();
    (void)loop_settle();
    bool covered_asked = host_frame_asked();
    g.covered = false;
    const char *uncovered = covered_arrived ? focus_load_focused_asked() : "";
    check(covered_arrived && !covered_asked && os64_streq(uncovered, "b"),
          "frame asked for (a page arriving covered, its candidate): none while covered, then the element is focused");
    if (!covered_arrived || covered_asked || !os64_streq(uncovered, "b"))
        printf("  arrived %d, asked while covered %d, then focused '%s'\n", (int)covered_arrived, (int)covered_asked,
               uncovered);
    loop_drop();
    focus_asked_case("a page with no script, its candidate", "<input id=a><input id=b autofocus>", 1, "b");
    focus_asked_case("a timer and no animation frame, its candidate",
                     "<input id=a autofocus><script>setTimeout(function(){},3000);</script>", 1, "a");
    focus_asked_case("an idle page, a candidate a timer inserts",
                     "<input id=a><script>setTimeout(function(){var i=document.createElement('input');i.id='late';"
                     "i.autofocus=true;document.body.appendChild(i);},600);</script>",
                     3, "late");
    focus_asked_case("a script focuses a field and nothing more",
                     "<input id=a><input id=b><script>document.getElementById('b').focus();</script>", 2, "b");
    focus_asked_case("an idle page, a timer disables the focused field",
                     "<input id=a><input id=b><script>document.getElementById('a').focus();"
                     "setTimeout(function(){document.getElementById('a').disabled=true;},600);</script>",
                     3, "");
    focus_asked_case("an idle page, a timer hides the focused field",
                     "<input id=a><input id=b><script>document.getElementById('a').focus();"
                     "setTimeout(function(){document.getElementById('a').style.display='none';},600);</script>",
                     3, "");
    focus_asked_case("an idle page, a timer removes the focused field",
                     "<input id=a><input id=b><script>document.getElementById('a').focus();"
                     "setTimeout(function(){document.getElementById('a').remove();},600);</script>",
                     3, "");
    // A style sheet's rule moves the style and not the document.
    focus_asked_case("an idle page, a timer's style rule hides the focused field",
                     "<style></style><input id=a><input id=b><script>document.getElementById('a').focus();"
                     "setTimeout(function(){document.styleSheets[0].insertRule('#a{display:none}',0);},600);</script>",
                     3, "");
    focus_asked_case("an idle page, a timer takes the focused element's tabindex",
                     "<div id=a tabindex=0>a</div><input id=b><script>document.getElementById('a').focus();"
                     "setTimeout(function(){document.getElementById('a').removeAttribute('tabindex');},600);</script>",
                     3, "");
}

/* AUTOFOCUS at the top level (FOCUS.md § 4; Chrome's i04, i05 and m6's
 * variants): `page` loaded, then the element focused after the load is
 * `want` ("" for none). */
static void focus_autofocus_case(const char *how, const char *page, const char *want)
{
    char name[200];
    loop_page(page);
    bool arrived = loop_settle() && g.page.tree != NULL;
    const char *got = focus_load_focused();
    snprintf(name, sizeof(name), "autofocus (%s): %s", how, want[0] != '\0' ? "the candidate is focused" : "nothing is focused");
    check(arrived && os64_streq(got, want), name);
    if (!os64_streq(got, want))
        printf("  focused '%s', wanted '%s'\n", got, want);
    if (want[0] != '\0') {
        const os64_html_node_t *n = probe_id(want);
        FormWidget *fw = probe_field(want);
        snprintf(name, sizeof(name), "autofocus (%s): it matches :focus and :focus-visible, its widget has the keyboard", how);
        check(n != NULL && (n->state & OS64_HTML_STATE_FOCUS) != 0 && (n->state & OS64_HTML_STATE_FOCUS_VISIBLE) != 0 &&
              fw != NULL && g.ui.focus == fw->w, name);
    }
    loop_drop();
}

/* The same after `updates` rendering updates 500 ms apart, for a page
 * whose timers move its fragment and insert a candidate after it is
 * shown. */
static void focus_autofocus_case_after(const char *how, const char *page, int updates, const char *want)
{
    char name[200];
    loop_page(page);
    bool arrived = loop_settle() && g.page.tree != NULL;
    const char *got = "";
    for (int i = 0; i < updates; i++)
        got = focus_load_focused();
    snprintf(name, sizeof(name), "autofocus (%s): %s", how, want[0] != '\0' ? "the candidate is focused" : "nothing is focused");
    check(arrived && os64_streq(got, want), name);
    if (!os64_streq(got, want))
        printf("  focused '%s', wanted '%s'\n", got, want);
    loop_drop();
}

/* THE ROOT'S TARGET follows its fragment after the arrival (page_target):
 * a fragment navigation to an element refuses a candidate inserted after
 * it, one that leaves the element lets the next candidate in, a traversal
 * back to the entry before it does too and one back to the element refuses
 * again, and pushState leaves the target
 * as it was (the kit's af-target-chrome.json). */
static void focus_autofocus_target_cases(void)
{
#define FA_LATE "setTimeout(function(){var i=document.createElement('input');i.id='late';i.autofocus=true;" \
                "document.body.appendChild(i);},%d);"
    char page[600];
    snprintf(page, sizeof(page), "<p id=t>t</p><script>setTimeout(function(){location.hash='t';},600);" FA_LATE
             "</script>", 1200);
    focus_autofocus_case_after("a fragment navigation to an element, then a candidate", page, 8, "");
    snprintf(page, sizeof(page), "<p id=t>t</p><script>location.hash='t';"
             "setTimeout(function(){location.hash='';},600);" FA_LATE "</script>", 1200);
    focus_autofocus_case_after("arrived at an element, the fragment cleared, then a candidate", page, 8, "late");
    snprintf(page, sizeof(page), "<p id=t>t</p><script>location.hash='t';"
             "setTimeout(function(){location.hash='nowhere';},600);" FA_LATE "</script>", 1200);
    focus_autofocus_case_after("arrived at an element, a fragment naming none, then a candidate", page, 8, "late");
    /* The fragment navigation waits for the page's load: one a script asks
     * for before it replaces the page's entry (page_navigation_replaces),
     * and there would be no entry to go back to. */
    snprintf(page, sizeof(page), "<p id=t>t</p><script>addEventListener('load',function(){"
             "setTimeout(function(){location.hash='t';},0);});"
             "setTimeout(function(){history.back();},600);" FA_LATE "</script>", 1200);
    focus_autofocus_case_after("at an element after the load, a traversal back to none, then a candidate", page, 8,
                               "late");
    snprintf(page, sizeof(page), "<p id=t>t</p><script>location.hash='t';"
             "setTimeout(function(){location.hash='';},600);setTimeout(function(){history.back();},900);" FA_LATE
             "</script>", 1600);
    focus_autofocus_case_after("arrived at an element, left it, a traversal back to it, then a candidate", page, 8, "");
    snprintf(page, sizeof(page), "<p id=t>t</p><script>setTimeout(function(){history.pushState(null,'','#t');},600);"
             FA_LATE "</script>", 1200);
    focus_autofocus_case_after("pushState to an element's fragment, then a candidate", page, 8, "late");
#undef FA_LATE
}

static void focus_autofocus_cases(void)
{
    focus_autofocus_target_cases();
    // A page with no script: its binding is made for its autofocus.
    focus_autofocus_case("one", "<input id=a><input id=b autofocus>", "b");
    loop_page("<input id=a autofocus><p id=out></p>"
              "<script>document.getElementById('out').textContent=document.activeElement.tagName;</script>");
    check(loop_settle() && probe_text_is("out", "BODY"), "autofocus: not applied at the inline script after it");
    check(os64_streq(focus_load_focused(), "a"), "autofocus: applied after the load");
    loop_drop();
    focus_autofocus_case("a second", "<input id=a autofocus><input id=b autofocus>", "a");
    focus_autofocus_case("the first removed, the second also",
                         "<input id=a autofocus><input id=b autofocus>"
                         "<script>document.getElementById('a').remove();</script>", "b");
    focus_autofocus_case("the first removed, no second",
                         "<input id=a autofocus><input id=b><script>document.getElementById('a').remove();</script>",
                         "");
    focus_autofocus_case("the first disabled, the second also", "<input id=a autofocus disabled><input id=b autofocus>",
                         "b");
    focus_autofocus_case("the first disabled, no second", "<input id=a autofocus disabled><input id=b>", "");
    // The page arrives at the fragment its parse named (loop_hash_unshown).
    focus_autofocus_case("the address names an element",
                         "<input id=a autofocus><p id=t>t</p><script>location.hash='t';</script>", "");
    focus_autofocus_case("the address names none",
                         "<input id=a autofocus><p id=t>t</p><script>location.hash='nowhere';</script>", "a");
    focus_autofocus_case("a script focused another first",
                         "<input id=a autofocus><input id=b><script>document.getElementById('b').focus();</script>",
                         "b");
    focus_autofocus_case("inserted by a script", "<input id=a><script>var i=document.createElement('input');"
                         "i.id='c';i.autofocus=true;document.body.appendChild(i);</script>", "c");
    focus_autofocus_case("the attribute set in the tree adds nothing",
                         "<input id=a><script>document.getElementById('a').autofocus=true;</script>", "");
    // An insertion of several nodes at once takes each.
    focus_autofocus_case("inserted after another node in one insertion",
                         "<input id=a><script>var f=document.createDocumentFragment();"
                         "f.appendChild(document.createElement('input'));var i=document.createElement('input');"
                         "i.id='c';i.autofocus=true;f.appendChild(i);document.body.appendChild(f);</script>", "c");
    // A candidate inserted again moves to the list's end (HTML's insertion
    // steps remove it and append it), so the one after it is first.
    focus_autofocus_case("the first inserted again after the second",
                         "<input id=a autofocus><input id=b autofocus>"
                         "<script>document.body.appendChild(document.getElementById('a'));</script>", "b");
    // One moved into another document is no candidate of this one's.
    focus_autofocus_case("the first moved into another document",
                         "<input id=a autofocus><input id=b autofocus><script>"
                         "var d=document.implementation.createHTMLDocument('');"
                         "d.body.appendChild(document.getElementById('a'));</script>", "b");
    // An element inserted away from the window's tree is no candidate, so a
    // list full of them leaves room for the one inserted into it.
    focus_autofocus_case("a full list's worth inserted outside the document, then one in it",
                         "<input id=a><script>var d=document.createElement('div');"
                         "for(var k=0;k<20;k++){var e=document.createElement('input');e.autofocus=true;d.appendChild(e);}"
                         "var i=document.createElement('input');i.id='c';i.autofocus=true;"
                         "document.body.appendChild(i);</script>", "c");
    // Candidates past the list's room are not taken, and the first is
    // focused all the same.
    char many[1200];
    size_t used = 0;
    for (int k = 0; k < 24 && used < sizeof(many); k++)
        used += (size_t)snprintf(many + used, sizeof(many) - used, "<input id=f%d autofocus>", k);
    focus_autofocus_case("more candidates than the list holds", many, "f0");
    // A press made the last focus: the candidate focused after it shows no
    // ring, as a script's focus() after a press shows none.
    loop_page("<button id=b onclick=\"this.blur();var i=document.createElement('button');i.id='c';"
              "i.textContent='c';i.autofocus=true;document.body.appendChild(i);\">b</button>");
    bool pressed_arrived = loop_settle() && g.page.tree != NULL && probe_field("b") != NULL;
    if (pressed_arrived)
        ui_click_on("b");
    const char *after_press = pressed_arrived ? focus_load_focused() : "";
    const os64_html_node_t *c = probe_id("c");
    check(pressed_arrived && os64_streq(after_press, "c") && c != NULL && (c->state & OS64_HTML_STATE_FOCUS) != 0 &&
              (c->state & OS64_HTML_STATE_FOCUS_VISIBLE) == 0,
          "autofocus (after a press focused another and let it go): the candidate is focused, with no ring");
    if (!os64_streq(after_press, "c"))
        printf("  focused '%s', wanted 'c'\n", after_press);
    loop_drop();
    // A form's reset asked in a frame's turn is no focus ask: the focused
    // field keeps the document's focus and the keyboard.
    loop_page("<form id=f><input id=a></form><script>document.getElementById('a').focus();"
              "setTimeout(function(){document.getElementById('f').reset();},600);</script>");
    bool reset_arrived = loop_settle() && g.page.tree != NULL;
    const char *after_reset = "";
    for (int i = 0; i < 3 && reset_arrived; i++)
        after_reset = focus_load_focused();
    FormWidget *reset_field = probe_field("a");
    check(reset_arrived && os64_streq(after_reset, "a") && reset_field != NULL && g.ui.focus == reset_field->w,
          "autofocus's turn (a form reset in a frame's turn): the focused field keeps the focus and the keyboard");
    loop_drop();
    // A reset asked in a frame's turn is carried out at the turn's end, so
    // the field's widget shows the default value again.
    loop_page("<form id=f><input id=a value=first></form><script>document.getElementById('a').value='typed';"
              "setTimeout(function(){document.getElementById('f').reset();},600);</script>");
    reset_arrived = loop_settle() && g.page.tree != NULL;
    for (int i = 0; i < 3 && reset_arrived; i++)
        (void)focus_load_focused();
    reset_field = probe_field("a");
    check(reset_arrived && reset_field != NULL && os64_streq(reset_field->text, "first"),
          "autofocus's turn (a form reset in a frame's turn): the field shows its default value");
    if (reset_field != NULL && !os64_streq(reset_field->text, "first"))
        printf("  the field shows [%s]\n", reset_field->text);
    loop_drop();
    // A constraint report and then a focus() in one task: the window's
    // keyboard follows the asks in the order they were made, so the field
    // focused last has it, as in Chrome 159 (the kit's
    // `report-focus-chrome.json`: `b` focused, a key typed into it).
    loop_page("<form><input id=a required><input id=b></form><script>setTimeout(function(){"
              "document.getElementById('a').reportValidity();document.getElementById('b').focus();},600);</script>");
    bool report_arrived = loop_settle() && g.page.tree != NULL;
    const char *after_report = "";
    for (int i = 0; i < 3 && report_arrived; i++)
        after_report = focus_load_focused();
    FormWidget *report_a = probe_field("a"), *report_b = probe_field("b");
    check(report_arrived && os64_streq(after_report, "b") && report_b != NULL && g.ui.focus == report_b->w,
          "autofocus's turn (a report, then a focus() in one task): the field focused last has the keyboard");
    if (!os64_streq(after_report, "b") || report_b == NULL || g.ui.focus != report_b->w)
        printf("  focused '%s'; the keyboard on a %d, on b %d\n", after_report,
               (int)(report_a != NULL && g.ui.focus == report_a->w), (int)(report_b != NULL && g.ui.focus == report_b->w));
    loop_drop();
    // A page with no script and no candidate is given no binding.
    loop_page("<input id=a><p>plain</p>");
    check(loop_settle() && g.page.tree != NULL && yonder_scripts_binding(g.page.scripts) == NULL,
          "autofocus (a page with no script and no candidate): no binding is made for it");
    loop_drop();
    // A host whose scripts never needed a binding: the Modern Web skips a
    // `nomodule` script, and the parse's end binds for the candidate.
    focus_autofocus_case("a script host with no binding at the parse's end",
                         "<input id=a autofocus><script nomodule>document.title='ran';</script>", "a");
    // With scripts off a page keeps no candidates (FOCUS.md § 11's row).
    loop_scripts_off = true;
    focus_autofocus_case("scripts off", "<input id=a autofocus>", "");
    loop_scripts_off = false;
    // The Modern Web off: a binding hears candidates only in a frames
    // cluster, so with frames off no binding is made for them (§ 11's row).
    loop_modern_off = true;
    if (s_frames_switch) {
        focus_autofocus_case("the Modern Web off, frames on", "<input id=a autofocus>", "a");
    } else {
        loop_page("<input id=a autofocus>");
        bool arrived = loop_settle() && g.page.tree != NULL;
        check(arrived && os64_streq(focus_load_focused(), "") && yonder_scripts_binding(g.page.scripts) == NULL,
              "autofocus (the Modern Web and frames off): nothing is focused, and no binding is made for it");
        loop_drop();
    }
    loop_modern_off = false;
}

static void focus_load_cases(void)
{
    focus_autofocus_cases();
    focus_asked_cases();
    static const char page[] = "<input id=a value=first> <input id=b value=second>"
                               "<script>document.getElementById('a').focus();</script>";
    loop_page(page);
    check(loop_settle() && g.page.tree != NULL, "focus at load (launched): the page arrives");
    focus_load_holds("launched");
    loop_drop();

    loop_page("<p>before</p>");
    check(loop_settle() && g.page.tree != NULL, "focus at load (navigated): the first page arrives");
    os64_ui_set_focus(&g.ui, &g.view);
    focus_load_next(page);
    check(loop_settle() && g.page.tree != NULL && probe_id("a") != NULL,
          "focus at load (navigated): the second page arrives");
    focus_load_holds("navigated");
    loop_drop();
}
