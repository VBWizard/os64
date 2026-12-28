// Native page samples enter here outside libui. Each sample completes its
// pointer/compatibility packet before the next native window event is read.
static void pointer_widget_canceled(os64_ui_t *ui, os64_ui_widget_t *widget)
{
    (void)ui; (void)widget;
    if (s_pointer_ignore_cancel) return;
    yonder_scripts_pointer_cancel(g.page.scripts);
    s_pointer_cancel_owed = true;
}

static void pointer_native_release(void)
{
    s_pointer_ignore_cancel = true;
    os64_ui_cancel_gestures(&g.ui);
    s_pointer_ignore_cancel = false;
}

typedef struct {
    os64_gui_event_t native;
    uint64_t serial;
    bool replayed;
    const os64_html_node_t *frame; // held until the task's navigation/default is chosen
    Page *page;                    // the document of the tree the sample is for
    // A frame's Page identity, commit count and document when the sample
    // was routed to it (pointer_route_to), which its defaults ask after
    // (frame_input_still).
    uint64_t identity, page_commits;
    const os64_html_document_t *doc;
} PointerDefault;

// The sample's defaults are for document `p` of the tree from now on.
static void pointer_route_to(PointerDefault *action, Page *p)
{
    if (action == NULL)
        return;
    action->page = p;
    action->identity = p->identity;
    action->page_commits = p->frame_commits;
    action->doc = page_doc(p);
}

// A sample's hit in document `p`: what is there, else the document's root
// element, which is what a page hears a pointer over none of its elements
// at, a drag carried past its viewport included (Chrome 159 never targets
// the window: kit frames-f3/click, the c1 capture's margin, drag and
// frame-drag rows). A sample saying the pointer LEFT the document (`left`:
// a boundary sample from outside the view) keeps its NULL hit, which is how
// a document hears that; the samples telling a document the pointer left
// it for another (hover_chain_modern's first loop) never ask.
static const os64_html_node_t *pointer_hit_in(Page *p, const os64_html_node_t *hit, bool left)
{
    if (hit != NULL || left) return hit;
    const os64_html_document_t *doc = page_doc(p);
    return doc != NULL ? os64_html_document_element(doc) : NULL;
}

// Whether window point (x, y) is in the root's viewport.
static bool pointer_in_view(int32_t x, int32_t y)
{
    os64_gui_rect_t v = g.view.bounds;
    return x >= v.x && y >= v.y && (int64_t)x < (int64_t)v.x + v.w && (int64_t)y < (int64_t)v.y + v.h;
}

// The control's widget of frame `c`'s holding libui's grab (a press held on
// it), NULL for none: looked for in `c`'s run of the list (forms_spans).
static const FormWidget *frame_widget_held(const Page *c)
{
    int32_t end = c->fw_first + c->fw_count < g.nfw ? c->fw_first + c->fw_count : g.nfw;
    for (int32_t i = c->fw_first; g.ui.grab != NULL && i < end; i++)
        if (g.fw[i]->w == g.ui.grab && g.fw[i]->page == c && g.fw[i]->kind != FW_OFFER)
            return g.fw[i];
    return NULL;
}

// Whether a press at `node` of `p`'s document is at a disabled form control
// or inside one (HTML § 4.10.18.5), as the document stands at the press: the
// binding's answer, the one its dispatch withholds the mouse events by, which
// counts a control its fieldset turns off and never the fieldset itself. A
// page with no live binding goes by its page model's controls, whose
// `disabled` is the same rule as of the model's last rebuild.
static bool pointer_disabled_at(Page *p, const os64_html_node_t *node)
{
    bool disabled = false;
    if (yonder_scripts_press_disabled(page_host(p), node, &disabled)) return disabled;
    const os64_page_t *model = page_model(p);
    const os64_html_document_t *doc = page_doc(p);
    if (model == NULL || doc == NULL) return false;
    for (const os64_html_node_t *n = node; n != NULL; n = os64_html_flat_parent(doc, n)) {
        int32_t i = os64_page_control_for(model, n);
        if (i >= 0 && os64_page_control(model, i)->disabled) return true;
    }
    return false;
}

// The widget of frame `c`'s a primary press on `node` at window point (x,
// y) lands on: the widget of the nearest control holding `node` (a span in
// a button is the button's), when it is showing, its control enabled, and
// `node` is still what the pointer is on (element_at_in), so a listener
// that removed or moved the hit focuses no control under the cursor; NULL
// otherwise. The root's own press reaches its widget the same way, libui
// hitting the widget at the point once the hit is found unchanged
// (pointer_default).
static const FormWidget *frame_widget_pressed(Page *c, const os64_html_node_t *node, int32_t x, int32_t y)
{
    const os64_html_document_t *doc = page_doc(c);
    int32_t end = c->fw_first + c->fw_count < g.nfw ? c->fw_first + c->fw_count : g.nfw;
    for (const os64_html_node_t *n = node; n != NULL && c->fw_own > 0; n = os64_html_flat_parent(doc, n))
        for (int32_t i = c->fw_first; i < end; i++) {
            const FormWidget *fw = g.fw[i];
            if (fw->node != n || fw->page != c)
                continue;
            if (fw->w->hidden || pointer_disabled_at(c, n) || element_at_in(c, x, y) != node)
                return NULL;
            return fw;
        }
    return NULL;
}

// A frame's defaults, for a sample its own pointer state dispatched: a
// click's activation, a link's and a form's sender's among them, is
// libdom's, and what it leaves is frame_click_default's. An uncancelled
// primary press on a control of the frame's, or inside one, whose widget is
// showing (frame_widget_pressed) is replayed into libui as the root's is
// (pointer_default), which gives the widget the focus, the caret and its
// pressed state, the widget's own callbacks suppressed; and while that
// widget holds the press, the frame's moves and its release are replayed
// too. Any other uncancelled primary press, off the bars (press_on_bar),
// gives the view the focus and the frame's document the focused one
// (focus_follow moves it after the task). A listener may have marked the
// frame going or navigated it during the sample: nothing is done for a
// frame that no longer stands for the sample (frame_input_still), asked
// only where something would be done.
static bool pointer_default_frame(PointerDefault *p, const os64_html_node_t *node,
                                  const os64_dom_event_t *event, bool prevented)
{
    bool click = os64_streq(event->type, "click");
    if (click || os64_streq(event->type, "auxclick")) {
        if (!prevented && node != NULL && click && frame_input_still(p->page, p->identity, p->page_commits, p->doc))
            frame_click_default(p->page, node, true);
        return true;
    }
    bool down = os64_streq(event->type, "mousedown");
    const FormWidget *held = down ? NULL : frame_widget_held(p->page);
    if (prevented) {
        if (held != NULL && os64_streq(event->type, "mouseup"))
            pointer_native_release();
        return true;
    }
    if ((held == NULL && !(down && event->button == 0)) ||
        !frame_input_still(p->page, p->identity, p->page_commits, p->doc))
        return true;
    if (held != NULL ||
        frame_widget_pressed(p->page, node, p->native.mouse.x, p->native.mouse.y) != NULL) {
        s_pointer_replay = true;
        ui_dispatch(&p->native);
        s_pointer_replay = false;
        p->replayed = true;
        return p->serial == g.page_serial;
    }
    if (press_on_bar(p->native.mouse.x, p->native.mouse.y)) return true;
    os64_ui_set_focus(&g.ui, &g.view);
    s_focus_want = p->page;
    focus_press(p->page, node);
    return true;
}

static bool pointer_default(void *opaque, const os64_html_node_t *node,
                              const os64_dom_event_t *event, bool prevented)
{
    PointerDefault *p = opaque;
    if (p->serial != g.page_serial || !scripts_live()) return false;
    if (p->page != &g.page) return pointer_default_frame(p, node, event, prevented);
    // Standard click activation belongs to libdom. Frame placeholders are
    // Yonder's own source-opening affordance, deferred until the task ends:
    // a stand-in's alone, a box no Page shows; a laid-out frame's element
    // opens nothing. Native replay supplies focus, editor selection and
    // widget pressed state, with activation callbacks
    // suppressed so checkboxes and forms cannot act twice.
    if (os64_streq(event->type, "click")) {
        if (!prevented && node && node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
            (node->tag == OS64_HTML_TAG_FRAME || node->tag == OS64_HTML_TAG_IFRAME) &&
            frames_child_of(&g.page, node) == NULL) {
            os64_html_hold(page_doc(&g.page), node);
            p->frame = node;
        }
        // A click on a <video controls>' picture plays or pauses it (one on
        // its drawn strip was the strip's, handed the press by the replay);
        // the player only queues the ask, which runs at the loop's next turn.
        if (!prevented && node != NULL)
            (void)player_click(node, p->native.mouse.x, p->native.mouse.y, p->native.tick);
        return true;
    }
    if (os64_streq(event->type, "auxclick")) return true;
    if (prevented) {
        if (os64_streq(event->type, "mouseup")) pointer_native_release();
        return true;
    }
    if (event->button > 0 && !os64_streq(event->type, "mousemove")) return true;
    // A press inside a component is in the page: the test is connectedness.
    if (node && os64_html_shadow_including_root(node) != page_doc(&g.page)->document) return true;
    // A press in the root's document while a frame's holds the focus brings
    // it back (focus_follow moves it after the task).
    if (s_focus_page != NULL && os64_streq(event->type, "mousedown")) s_focus_want = &g.page;
    if (os64_streq(event->type, "mousedown")) {
        // A listener may remove the hit or capture a chord to another node.
        // Do not focus an unrelated native control under the physical cursor.
        // The hit is compared as the sample made it (pointer_hit_in), so a
        // press over no element, the root element's, still replays and
        // still lets the focus go (FOCUS.md m10).
        if (node != pointer_hit_in(&g.page, element_at(p->native.mouse.x, p->native.mouse.y, NULL), false))
            return true;
        // A disabled control's widget takes no press, and a press at one or
        // inside one still lets the focused element go, as other browsers do
        // (libdom sends the press no mousedown but runs this default).
        if (node && pointer_disabled_at(&g.page, node)) {
            if (!press_on_bar(p->native.mouse.x, p->native.mouse.y)) {
                os64_ui_set_focus(&g.ui, &g.view);
                focus_press(&g.page, node);
            }
            return true;
        }
    }
    s_pointer_replay = true;
    ui_dispatch(&p->native);
    s_pointer_replay = false;
    p->replayed = true;
    // A press the view took, on no widget, moves the focus by its own steps;
    // one on a bar moves none (press_on_bar).
    if (p->serial == g.page_serial && os64_streq(event->type, "mousedown") &&
        !press_on_bar(p->native.mouse.x, p->native.mouse.y))
        focus_press(&g.page, node);
    return p->serial == g.page_serial;
}

// A sample's event at window point (x, y), stamped with the input's instant
// (input_us: 0 outside a window event's input, where libdom stamps each
// event as it is made).
static os64_dom_event_t pointer_coordinates(int32_t x, int32_t y, unsigned modifiers)
{
    double scale = 1000.0 / (g.zoom ? g.zoom : 1000);
    os64_gui_rect_t content = {0};
    (void)os64_gui_window_get_content_rect(g.win, &content);
    return (os64_dom_event_t){
        .client_x = ((double)x - g.view.bounds.x) * scale,
        .client_y = ((double)y - g.view.bounds.y) * scale,
        .page_x = ((double)x - g.view.bounds.x + g.sx) * scale,
        .page_y = ((double)y - g.view.bounds.y + g.sy) * scale,
        .screen_x = (double)content.x + x, .screen_y = (double)content.y + y,
        .page_coordinates = true, .button = -1, .buttons = s_pointer_buttons, .at_us = input_us(),
        .shift = (modifiers & OS64_GUI_MOD_SHIFT) != 0,
        .ctrl = (modifiers & OS64_GUI_MOD_CTRL) != 0,
        .alt = (modifiers & OS64_GUI_MOD_ALT) != 0};
}

static void pointer_packet(const os64_dom_pointer_sample_t *sample, PointerDefault *action)
{
    yonder_scripts_t *host = g.page.scripts;
    const os64_html_document_t *doc = page_doc(&g.page);
    if (!g.modern || !scripts_live() || !doc) return;
    pointer_bare_drop(&g.page);
    if (sample->hit) os64_html_hold(doc, sample->hit);
    forms_flush();
    os64_js_outcome_t out;
    bool ran;
    int64_t began = task_begin(host);
    yonder_scripts_pointer(host, sample, action ? pointer_default : NULL, action, &ran, &out);
    task_said(host, ran, "pointer", &out, began);
    if (!scripts_live()) {
        if (s_pointer_buttons) s_pointer_draining = true;
        pointer_native_release();
    }
    // Keep native editors consistent even if a click changes no DOM version.
    forms_sync_from_model(false);
    if (sample->hit) os64_html_release(doc, sample->hit);
    const os64_html_node_t *frame = action ? action->frame : NULL;
    if (action) action->frame = NULL;
    if (frame && !scripts_live()) {
        os64_html_release(doc, frame);
        frame = NULL;
    }
    if (script_rebuild()) asks_perform_with_fallback(host, doc, true, frame);
    else if (frame) os64_html_release(doc, frame);
}

// The coordinates of a sample for document `p` of the tree: the root's are
// the window's (pointer_coordinates); a frame's client and page points are
// its own viewport's and document's at `at`, at its root's zoom, its screen
// point the window's. A frame's `at` is the point taken down to it; a
// sample whose point cannot be is not sent, so none stands in for a place
// nobody computed.
static os64_dom_event_t pointer_coordinates_at(const Page *p, const HitLevel *at, int32_t x, int32_t y,
                                               unsigned modifiers)
{
    os64_dom_event_t e = pointer_coordinates(x, y, modifiers);
    if (p == &g.page)
        return e;
    double scale = 1000.0 / (g.zoom ? g.zoom : 1000);
    e.client_x = at->view_x * scale;
    e.client_y = at->view_y * scale;
    e.page_x = at->doc_x * scale;
    e.page_y = at->doc_y * scale;
    return e;
}

// The types a person's press in frame `c` (`s`, `action` its defaults) may
// make heard there, which decide whether it admits the frame no script has
// (frame_door): its own and its click's (press_types), and when it is
// primary and may move the focus or activate a control, every type a
// control's input sends (control_types): a press on a control's widget
// (frame_widget_pressed: its focus, its input and change, its activation),
// a press while the focus is in another document (this window's focus), and
// a press while a control of this document holds the focus (its change and
// blur). The handler attributes a frame is admitted by are its document's,
// whichever element holds them, so which node the press would focus does
// not narrow it further.
static os64_dom_handler_mask_t press_door_types(Page *c, const os64_dom_pointer_sample_t *s,
                                                const PointerDefault *action)
{
    if (action == NULL || s->event.button != 0)
        return press_types();
    if (focus_page() != c || (g.focus_node != NULL && g.focus_doc == page_doc(c)) ||
        frame_widget_pressed(c, s->hit, action->native.mouse.x, action->native.mouse.y) != NULL)
        return control_types();
    return press_types();
}

// pointer_packet for document `p` of the tree. A frame's sample runs
// through its own pointer state (yonder_frame_pointer_fire), one task of
// the frame's judged at the root as every frame's task is, its asks
// reaching the page on screen as the root's do. A gesture's door is decided
// at its press: the press admits a frame no script has when its document
// can hear anything the press may cause (press_door_types), before the
// press is dispatched, so its binding hears the press and the release
// alike; a press that reaches no binding leaves the whole gesture to the
// frame's native defaults (s_gesture_native), whatever admits the frame
// before its release; any other release asks by the press types. With nothing to hear it, a primary press's defaults are the
// frame's own all the same: on
// a control of the frame's, or inside one, whose widget is showing
// (frame_widget_pressed), the sample goes to libui as the Classic Web's
// does, the widget's own callbacks live, since no binding ran the
// activation they would repeat, and so do the moves and the release while
// that widget holds the press; anywhere else the focus, and a click's
// record when its release lands on the node pressed (held meanwhile as the
// frame's press, s_press_page). A press is the person's activation of the
// frame and its ancestors (frames_touch). A frame gone for input
// (page_gone_for_input) takes nothing.
static void pointer_packet_in(Page *p, const os64_dom_pointer_sample_t *sample, PointerDefault *action)
{
    if (p == &g.page) {
        pointer_packet(sample, action);
        return;
    }
    yonder_scripts_t *root = g.page.scripts;
    if (!g.modern || !scripts_live() || page_gone_for_input(p)) return;
    bool down = sample->action == OS64_DOM_POINTER_DOWN;
    bool press = down || sample->action == OS64_DOM_POINTER_UP;
    if (down && action != NULL) frames_touch(p);
    bool native = p == s_gesture && s_gesture_native;
    yonder_frame_t *f = native ? NULL : frame_door(p, down ? press_door_types(p, sample, action) : press ? press_types() : 0);
    if (f == NULL && down && p == s_gesture)
        s_gesture_native = true;
    if (f == NULL) {
        if (action == NULL)
            return;
        if ((!down && frame_widget_held(p) != NULL) ||
            (down && sample->event.button == 0 &&
             frame_widget_pressed(p, sample->hit, action->native.mouse.x, action->native.mouse.y) != NULL)) {
            ui_dispatch(&action->native);
            action->replayed = true;
            return;
        }
        if (sample->event.button != 0) return;
        if (sample->action == OS64_DOM_POINTER_DOWN) {
            os64_ui_set_focus(&g.ui, &g.view);
            s_focus_want = p;
            frame_press_hold(p, sample->hit);
        } else if (sample->action == OS64_DOM_POINTER_UP) {
            if (s_press_page == p && sample->hit != NULL && sample->hit == s_press_node)
                frame_click_default(p, sample->hit, false);
            frame_press_hold(NULL, NULL);
        }
        return;
    }
    const os64_html_document_t *doc = page_doc(p);
    pointer_bare_drop(p);
    if (sample->hit) os64_html_hold(doc, sample->hit);
    forms_flush();
    os64_js_outcome_t out;
    bool ran = false;
    int64_t began = task_begin(root);
    if (yonder_frame_pointer_fire(f, sample, action ? pointer_default : NULL, action, &ran, &out)) {
        s_task_realm = yonder_frame_member(f);
        task_said(root, ran, "pointer", &out, began);
    }
    if (!scripts_live()) {
        if (s_pointer_buttons) s_pointer_draining = true;
        pointer_native_release();
    }
    forms_sync_from_model(false);
    if (sample->hit) os64_html_release(doc, sample->hit);
    if (script_rebuild()) asks_perform(root, page_doc(&g.page), true);
}

// Whether a gesture is in a binding's hands: the root's own, or a frame's
// (s_gesture).
static bool pointer_gesture_active(void)
{
    return s_gesture != NULL || yonder_scripts_pointer_active(g.page.scripts);
}

// The samples of one pointer event may be several tasks, and a task may end
// the page's scripts or start a page of its own: the rest are not sent then.
static bool pointer_still(uint64_t serial)
{
    return serial == g.page_serial && scripts_live();
}

// A frame whose binding was told a place for the pointer and never told it
// left (Page.frame_pointer_stale: its tree went, or the pointer left it at
// a place that could not be taken down to it) is told it is over nothing,
// at the point of the sample about to reach it, before that sample: so a
// binding back under the pointer hears it come in again. A binding still
// holding a gesture, or draining after a cancel (its gesture ended without
// its release, gesture_end), is told by a move over nothing with no button
// down: a cancel owed runs at that move and tells it the pointer left, and
// the move ends the drain libdom keeps after a cancel, so the sample after
// it is heard. Any other is told by a boundary, which sends no move.
static void pointer_out_owed(Page *p, const os64_dom_event_t *at)
{
    if (!p->frame_pointer_stale)
        return;
    p->frame_pointer_stale = false;
    bool gesture = yonder_scripts_pointer_active(page_host(p));
    os64_dom_pointer_sample_t out = {.action = gesture ? OS64_DOM_POINTER_MOVE : OS64_DOM_POINTER_BOUNDARY,
                                     .event = *at};
    out.event.buttons = 0;
    out.event.button = 0;
    pointer_packet_in(p, &out, NULL);
}

// The hover chain brought up to date for deep hit `h` (s_hover): each
// document the pointer left is told it is over nothing, the innermost
// first, at the pointer's place in it (one it cannot be taken down to is
// told when the pointer next reaches it, pointer_out_owed); each document
// above the one it is in whose frame element changed is told the element,
// the outermost first, as a boundary sample (libdom sends no event for a
// hit that did not change), at its own point; then the one it is in gets
// the sample itself (`act`, `inner` its hit, `action` its defaults). The
// boundary samples say no button is down: a binding takes a sample's
// buttons for its own pressed state, and only the document the sample
// itself goes to is pressed in. The hit is found before any task runs, and
// held across them: after a task a level's Page and points are read only
// while pointer_still says the page on screen is the one the hit was found
// in, its scripts live (a navigation a task asks departs the page at once,
// its scripts no longer live, and the page that replaces it, freeing its
// frames' Pages, comes under a new g.page_serial), and a level's box never.
static void hover_chain_modern(const PageHit *h, const os64_html_node_t *inner, os64_dom_pointer_action_t act,
                               int button, PointerDefault *action, int32_t x, int32_t y)
{
    uint64_t serial = g.page_serial;
    Page *in = h->at[h->n - 1].page;
    const os64_html_document_t *inner_doc = page_doc(in);
    if (inner != NULL) os64_html_hold(inner_doc, inner);
    for (int32_t j = s_nhover - 1; j >= 1 && pointer_still(serial); j--) {
        Page *gone = s_hover[j].page;
        if (gone == NULL || (j < h->n && gone == h->at[j].page)) continue;
        hover_level_clear(j);
        HitLevel off;
        if (!page_point_down(gone, x, y, &off)) {
            gone->frame_pointer_stale = true;
            continue;
        }
        os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_BOUNDARY,
            .event = pointer_coordinates_at(gone, &off, x, y, s_pointer_modifiers)};
        sample.event.buttons = 0;
        gone->frame_pointer_stale = false;
        pointer_packet_in(gone, &sample, NULL);
    }
    for (int32_t k = 0; k < h->n - 1 && pointer_still(serial); k++) {
        Page *p = h->at[k].page;
        const os64_html_node_t *e = h->at[k + 1].page->frame;
        if (k < s_nhover && s_hover[k].page == p && s_hover[k].told == e) continue;
        hover_level_set(k, p, e);
        os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_BOUNDARY,
            .event = pointer_coordinates_at(p, &h->at[k], x, y, s_pointer_modifiers), .hit = e};
        sample.event.buttons = 0;
        pointer_out_owed(p, &sample.event);
        if (pointer_still(serial))
            pointer_packet_in(p, &sample, NULL);
    }
    if (pointer_still(serial)) {
        int32_t k = h->n - 1;
        hover_level_set(k, in, NULL);
        s_nhover = h->n;
        os64_dom_pointer_sample_t sample = {.action = act,
            .event = pointer_coordinates_at(in, &h->at[k], x, y, s_pointer_modifiers),
            .hit = pointer_hit_in(in, inner, act == OS64_DOM_POINTER_BOUNDARY && !pointer_in_view(x, y))};
        sample.event.button = button;
        pointer_route_to(action, in);
        pointer_out_owed(in, &sample.event);
        if (pointer_still(serial) && act == OS64_DOM_POINTER_DOWN) {
            press_states_end();     // a press whose release was lost
            press_states(h, sample.hit);
        }
        if (pointer_still(serial))
            pointer_packet_in(in, &sample, action);
    }
    if (inner != NULL) os64_html_release(inner_doc, inner);
}

// THE MODERN WEB'S INPUT IN A PAGE WITH FRAMES: a sample at window point
// (x, y). While a gesture is in a binding's hands, its document alone gets
// the sample, its hit cut at that document (element_cut: the frame element
// when the pointer is in a frame of it, nothing outside its viewport), at
// its own point; when the last button is up the hover chain catches up with
// where the pointer is, the document it is in told by a boundary sample. A
// press of any button in a frame makes that frame the gesture's document. A
// gesture cannot outlive its buttons: a sample saying none is down ends a
// frame's, whose release was lost on the way (gesture_end), and goes to the
// hover chain (libdom ends the root's itself, taking the buttons from every
// sample).
// Otherwise the hover chain takes the sample (hover_chain_modern).
static void pointer_frames(int32_t x, int32_t y, os64_dom_pointer_action_t act, int button, PointerDefault *action)
{
    if (s_gesture != NULL && s_pointer_buttons == 0 && act != OS64_DOM_POINTER_UP)
        (void)gesture_end();
    PageHit h;
    page_hit_deep(x, y, &h);
    const os64_html_node_t *inner = element_deep(&h, NULL);
    Page *gesture = s_gesture != NULL ? s_gesture : yonder_scripts_pointer_active(g.page.scripts) ? &g.page : NULL;
    if (gesture == NULL) {
        if (act == OS64_DOM_POINTER_DOWN && h.at[h.n - 1].page != &g.page) {
            s_gesture = h.at[h.n - 1].page;
            s_gesture_native = false;
        }
        hover_chain_modern(&h, inner, act, button, action, x, y);
        return;
    }
    uint64_t serial = g.page_serial;
    int32_t k = hit_level_of(&h, gesture);
    HitLevel off;
    const HitLevel *where = k >= 0 ? &h.at[k] : gesture != &g.page && page_point_down(gesture, x, y, &off) ? &off : NULL;
    if (where == NULL && gesture != &g.page) {
        // The gesture's frame cannot be pointed at (a frame on the way has
        // no box or no tree): the gesture ends (gesture_end) as one in a
        // document that goes does, the rest of it drained (input_treeless's
        // rule).
        (void)gesture_end();
        if (s_pointer_buttons)
            s_pointer_draining = true;
        pointer_native_release();
        return;
    }
    os64_dom_pointer_sample_t sample = {.action = act,
        .event = pointer_coordinates_at(gesture, where, x, y, s_pointer_modifiers),
        .hit = pointer_hit_in(gesture, element_cut(&h, gesture, inner), false)};
    sample.event.button = button;
    pointer_route_to(action, gesture);
    if (act == OS64_DOM_POINTER_UP && s_pointer_buttons == 0)
        press_states_end();
    pointer_packet_in(gesture, &sample, action);
    if (act != OS64_DOM_POINTER_UP || s_pointer_buttons != 0 || !pointer_still(serial)) return;
    s_gesture = NULL;
    s_gesture_native = false;
    page_hit_deep(x, y, &h);
    hover_chain_modern(&h, element_deep(&h, NULL), OS64_DOM_POINTER_BOUNDARY, -1, NULL, x, y);
}

// The cancel owed: the root binding's, and a frame's gesture ends with it
// (gesture_end), its cancel delivered now by the same CANCEL sample.
static void pointer_cancel_run(void)
{
    if (!s_pointer_cancel_owed) return;
    s_pointer_cancel_owed = false;
    press_states_end();
    Page *gesture = gesture_end();
    if (!g.modern || !scripts_live()) return;
    os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_CANCEL};
    pointer_packet(&sample, NULL);
    if (gesture != NULL && pointer_still(g.page_serial))
        pointer_packet_in(gesture, &sample, NULL);
    pointer_native_release();
}

// A cancel owed is due at once and is the loop's next turn's (pointer_turn),
// frame or none: whatever input comes next must find the gesture it ends
// already ended.
static uint64_t pointer_cancel_due(void)
{
    return g.modern && !g.covered && scripts_live() && s_pointer_cancel_owed ? 0 : YONDER_NEVER;
}

// A re-hit owed is due at once: it runs in the next frame of the display
// (pointer_turn), which is what paces a pointer resting over content that
// keeps moving to one re-hit a frame.
static uint64_t pointer_next(void)
{
    return g.modern && !g.covered && scripts_live() && s_pointer_known && s_pointer_rehit ? 0 : YONDER_NEVER;
}

static bool pointer_turn(void)
{
    if (pointer_cancel_due() != YONDER_NEVER) { pointer_cancel_run(); return true; }
    if (!s_frames.open || pointer_next() == YONDER_NEVER) return false;
    // The hit sees transforms, visibility and pointer-events: a rebuild a
    // covered window left owed (script_rendering_step) is made first.
    if (page_rebuild_owed(&g.page) && !script_rebuild()) return false;
    uint64_t revision = s_pointer_revision;
    s_pointer_rehit = false;
    if (g.page.frames_count > 0 || s_nhover > 1 || s_gesture != NULL) {
        pointer_frames(g.pointer_x, g.pointer_y, OS64_DOM_POINTER_BOUNDARY, -1, NULL);
    } else {
        os64_dom_pointer_sample_t sample = {.action = OS64_DOM_POINTER_BOUNDARY,
            .event = pointer_coordinates(g.pointer_x, g.pointer_y, s_pointer_modifiers),
            .hit = pointer_hit_in(&g.page, element_at(g.pointer_x, g.pointer_y, NULL),
                                  !pointer_in_view(g.pointer_x, g.pointer_y))};
        pointer_packet(&sample, NULL);
    }
    if (revision != s_pointer_revision) s_pointer_rehit = true;
    return true;
}

static bool pointer_route(const os64_gui_event_t *ev)
{
    bool motion = ev->type == OS64_GUI_EVENT_MOUSE_MOVE;
    bool presence = ev->type == OS64_GUI_EVENT_POINTER_STATE;
    bool down = ev->type == OS64_GUI_EVENT_MOUSE_BUTTON_DOWN;
    bool up = ev->type == OS64_GUI_EVENT_MOUSE_BUTTON_UP;
    if (!motion && !presence && !down && !up) return false;
    if (s_pointer_draining) {
        // This belongs to the window, not the departing page's controller.
        // A passive presence snapshot cannot finish a discarded gesture.
        if (!presence) {
            s_pointer_buttons = ev->mouse.buttons & 7;
            if (!s_pointer_buttons) s_pointer_draining = false;
        }
        pointer_native_release();
        return true;
    }
    if (!g.modern || !scripts_live()) return false;
    int32_t x = presence ? (ev->pointer.inside ? ev->pointer.x : -1) : ev->mouse.x;
    int32_t y = presence ? (ev->pointer.inside ? ev->pointer.y : -1) : ev->mouse.y;
    bool inside = pointer_in_view(x, y);
    bool active = pointer_gesture_active();
    // Idle chrome motion reconciles viewport exit without exposing movement
    // to page listeners. A page-owned drag still receives outside motion.
    bool boundary_only = presence || (motion && !inside && !active);
    // Chrome owns a gesture it began. Presence still reconciles the page's
    // boundary when the cursor leaves the viewport.
    if (!active && !inside && !motion && !presence) return false;
    if (!active && pointer_grabbed_off_page()) return false;
    // A press on a frame's line for a file is the window's, and no document
    // round it hears of it (frame_line.inc), nor of its release: a left
    // button's goes by the grab, and another button takes none.
    if ((down || up) && !active && frame_line_at(x, y)) return false;
    if (!script_rebuild()) {
        yonder_scripts_pointer_cancel(g.page.scripts);
        s_pointer_cancel_owed = true;
        return true;
    }
    uint64_t revision = s_pointer_revision, serial = g.page_serial;
    s_pointer_known = true;
    s_pointer_rehit = false;
    g.pointer_x = x; g.pointer_y = y;
    if (!presence) { s_pointer_buttons = ev->mouse.buttons & 7; s_pointer_modifiers = ev->mouse.modifiers; }
    os64_dom_pointer_action_t act = boundary_only ? OS64_DOM_POINTER_BOUNDARY : down ? OS64_DOM_POINTER_DOWN :
                                    up ? OS64_DOM_POINTER_UP : OS64_DOM_POINTER_MOVE;
    int button = !down && !up ? -1 : ev->mouse.button == OS64_GUI_MOUSE_RIGHT ? 2 :
                 ev->mouse.button == OS64_GUI_MOUSE_MIDDLE ? 1 : 0;
    // Snapshot menu addresses before script can remove or change the link.
    os64_ui_menu_model_t *menu = NULL;
    if (down && ev->mouse.button == OS64_GUI_MOUSE_RIGHT && inside && g.menus &&
        g.context_menus[CONTEXT_MENUS - 1]) {
        menu = context_model_at(x, y);
    }
    PointerDefault action = {.native = *ev, .serial = serial, .page = &g.page};
    // A page with frames, or a chain or a gesture one left behind, goes by
    // the deep hit (pointer_frames); any other by the root's hit alone.
    if (g.page.frames_count > 0 || s_nhover > 1 || s_gesture != NULL) {
        pointer_frames(x, y, act, button, boundary_only ? NULL : &action);
    } else {
        if (s_nhover != 0) hover_chain_clear(0);
        os64_dom_pointer_sample_t sample = {.action = act, .event = pointer_coordinates(x, y, s_pointer_modifiers),
                                            .hit = pointer_hit_in(&g.page, element_at(x, y, NULL),
                                                                  boundary_only && !inside)};
        sample.event.button = button;
        pointer_packet(&sample, boundary_only ? NULL : &action);
    }
    if (serial != g.page_serial) return true;
    if (up && ev->mouse.button == OS64_GUI_MOUSE_LEFT && !action.replayed) pointer_native_release();
    if (revision != s_pointer_revision) s_pointer_rehit = true;
    if (menu) {
        yonder_scripts_pointer_cancel(g.page.scripts);
        s_pointer_cancel_owed = true;
        pointer_cancel_run();
        (void)os64_ui_actions_refresh(g.action_view);
        os64_ui_status_code_t rc = os64_ui_menu_open(g.menus, menu, g.action_view,
                                                   (os64_gui_rect_t){x,y,0,0}, OS64_UI_MENU_CONTEXT);
        if (rc != OS64_UI_OK && rc != OS64_UI_BUSY) status_rest("The menu would not open.");
    }
    // Keep native hover decoration even when no compatibility motion is due.
    if (presence) ui_dispatch(ev);
    return inside || active || presence;
}
