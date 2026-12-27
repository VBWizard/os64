// ── Input in frames (IFRAME.md § The Page tree, as built F.10.1) ────────
//
// A person's pointer and keys reach the document they are in, whichever
// frame of the page on screen's tree that is. Three things say where:
// - THE DEEP HIT (page_hit_deep): the window point taken down through each
//   laid-out frame whose content box holds it, to the document it lands in.
// - THE HOVER CHAIN (s_hover): what each document from the root down was
//   last told the pointer is over. A document hears its own boundary events
//   when its own entry changes, and a parent hears only those at the frame
//   element (E), never a move, a press or a coordinate inside the frame.
// - THE GESTURE'S DOCUMENT: in the Modern Web's input (s_gesture), a press
//   in a frame gives that frame every sample until every button is up, its
//   hit cut at its own document (other browsers' implicit capture across
//   documents), and a press in the root is the root binding's own gesture,
//   which it keeps itself. The classic input follows no drag: a press in a
//   frame is held there (s_press_page) for its release alone.
// And focus is in one document at a time (s_focus_page), whose window hears
// focus and blur as focus enters and leaves it; keys go to it.
//
// A page with no frame pays a few compares an input (frames_count and the
// states below, all empty) and none of this runs. Every Page and node these
// hold is let go by input_scrub before
// the Page is freed or its document leaves it, which is what keeps each of
// them pointing at live memory.

// One level of the deep hit: a document of the tree, the box the point is
// in there, and the point in its viewport and in its document, in its
// tree's pixels.
typedef struct {
    Page *page;
    const flow_box_t *box;      // NULL for none (outside the view, or nothing there)
    int32_t view_x, view_y;
    int32_t doc_x, doc_y;       // the viewport point plus page_scroll
} HitLevel;

// The levels from the root (at[0]) to the document the point lands in
// (at[n - 1]); n is 1 for the root alone, whose box is NULL outside the view.
typedef struct {
    HitLevel at[FRAME_PAINT_DEPTH + 1];
    int32_t n;
} PageHit;

// THE HOVER CHAIN, one level a document from the root down, as the last
// sample left it. In the Modern Web's input (pointer_frames), `told` is the
// frame element a level's document was last told as a boundary, NULL for
// the document the pointer was in, which its binding follows itself. In
// the classic input (hover_frames), it is the node the document was last
// told the pointer is over, at every level but the root's, whose node is
// g.hover_node as it always was. Each `told` is held in its level's
// document, and every level from s_nhover up is empty. Its Pages are the
// hit's memo too (frame_page_at): every one is let go (input_scrub,
// input_treeless, input_going) before its Page is freed or stops being one
// the pointer can go into.
typedef struct {
    Page *page;
    const os64_html_node_t *told;
} HoverLevel;
static HoverLevel s_hover[FRAME_PAINT_DEPTH + 1];
static int32_t s_nhover;

// The frame Page `b` in `p`'s tree is the element of, laid out or not:
// NULL for any other box and for a stand-in (a box with no Page, or a
// going Page's). A box that is no iframe costs a tag compare. The frames
// the pointer rests in are the hover chain's levels, so a move that stays
// in them finds each one by a compare a level; only an iframe the pointer
// has just come to walks its parent's frames.
static Page *frame_page_at(const Page *p, const flow_box_t *b)
{
    if (b == NULL || b->node == NULL || p->first_child == NULL)
        return NULL;
    const os64_html_node_t *n = b->node;
    if (n->kind != OS64_HTML_ELEMENT || n->ns != OS64_HTML_NS_HTML || n->tag != OS64_HTML_TAG_IFRAME)
        return NULL;
    for (int32_t k = 1; k < s_nhover; k++) {
        Page *c = s_hover[k].page;
        if (c != NULL && c->parent == p && c->frame == n && !c->frame_going)
            return c;
    }
    return frames_child_of((Page *)p, n);
}

// The frame `b` in `p`'s tree shows, when it is a laid-out frame's element
// (frame_page_at with a tree): what the pointer may go down into.
static Page *frame_at(const Page *p, const flow_box_t *b)
{
    Page *c = frame_page_at(p, b);
    return c != NULL && c->tree != NULL ? c : NULL;
}

// The window point (x, y) taken down the tree: at each level the box under
// it, and when that box is a laid-out frame's and its content box holds the
// point (the box's own coordinates, through every matrix it is drawn
// through: flow_box_point), the frame's viewport point is that point less
// the content box's corner, as pane_frame paints it, and its document point
// adds the frame's scroll. A frame deeper than FRAME_PAINT_DEPTH is not
// painted, so the hit stops above it.
static void page_hit_deep(int32_t x, int32_t y, PageHit *h)
{
    os64_gui_rect_t v = g.view.bounds;
    HitLevel *l = &h->at[0];
    h->n = 1;
    *l = (HitLevel){&g.page, NULL, x - v.x, y - v.y, x - v.x + g.sx, y - v.y + g.sy};
    if (g.page.tree == NULL || x < v.x || y < v.y || x >= v.x + v.w || y >= v.y + v.h)
        return;
    l->box = page_hit(l->doc_x, l->doc_y, scroll_now());
    if (g.page.frames_count == 0)
        return;
    while (h->n <= FRAME_PAINT_DEPTH) {
        Page *c = frame_at(l->page, l->box);
        flow_point_t at;
        if (c == NULL || !flow_box_point(l->box, page_scroll(l->page), l->doc_x, l->doc_y, &at))
            return;
        os64_gui_rect_t content = yonder_content_rect(l->box);
        int64_t vx = (int64_t)at.x - content.x, vy = (int64_t)at.y - content.y;
        if (vx < 0 || vy < 0 || vx >= content.w || vy >= content.h)
            return;
        flow_point_t scroll = page_scroll(c);
        HitLevel *next = &h->at[h->n++];
        *next = (HitLevel){c, NULL, (int32_t)vx, (int32_t)vy, (int32_t)vx + scroll.x, (int32_t)vy + scroll.y};
        next->box = flow_hit(c->tree, next->doc_x, next->doc_y, scroll);
        l = next;
    }
}

// The level `p` is at in `h`, -1 when the point is not in its viewport.
static int32_t hit_level_of(const PageHit *h, const Page *p)
{
    for (int32_t k = 0; k < h->n; k++)
        if (h->at[k].page == p)
            return k;
    return -1;
}

// The window point taken down to frame `c` whether or not its viewport
// holds it, for a gesture's samples once the pointer has left the frame: at
// each level the frame element's box (flow_box_for) and the same steps as
// page_hit_deep. False when a frame on the way has no box or no tree.
static bool page_point_down(const Page *c, int32_t x, int32_t y, HitLevel *out)
{
    const Page *chain[FRAME_PAINT_DEPTH + 1];
    int32_t n = 0;
    for (const Page *p = c; p != NULL && n <= FRAME_PAINT_DEPTH; p = p->parent)
        chain[n++] = p;
    if (chain[n - 1] != &g.page)
        return false;
    os64_gui_rect_t v = g.view.bounds;
    *out = (HitLevel){&g.page, NULL, x - v.x, y - v.y, x - v.x + g.sx, y - v.y + g.sy};
    for (int32_t k = n - 2; k >= 0; k--) {
        const Page *p = chain[k + 1], *f = chain[k];
        const flow_box_t *b = flow_box_for(p->tree, f->frame);
        flow_point_t at;
        if (b == NULL || f->tree == NULL || !flow_box_point(b, page_scroll(p), out->doc_x, out->doc_y, &at))
            return false;
        os64_gui_rect_t content = yonder_content_rect(b);
        flow_point_t scroll = page_scroll(f);
        out->page = (Page *)f;
        out->view_x = at.x - content.x;
        out->view_y = at.y - content.y;
        out->doc_x = out->view_x + scroll.x;
        out->doc_y = out->view_y + scroll.y;
    }
    return true;
}

// Level `k` of the hover chain forgotten: its node let go.
static void hover_level_clear(int32_t k)
{
    if (s_hover[k].told != NULL)
        os64_html_release(page_doc(s_hover[k].page), s_hover[k].told);
    s_hover[k] = (HoverLevel){NULL, NULL};
}

// Level `k` is `p`, told `node` (held now). Every level from s_nhover up
// is empty, so the chain grows to take it.
static void hover_level_set(int32_t k, Page *p, const os64_html_node_t *node)
{
    if (node != NULL)
        os64_html_hold(page_doc(p), node);
    hover_level_clear(k);
    s_hover[k] = (HoverLevel){p, node};
    if (k >= s_nhover)
        s_nhover = k + 1;
}

// The chain forgotten, from level `from` down.
static void hover_chain_clear(int32_t from)
{
    for (int32_t k = from; k < s_nhover; k++)
        hover_level_clear(k);
    if (s_nhover > from)
        s_nhover = from;
}

// The hover chain forgets `p`'s level and the levels under it, which name
// its frames. With the Modern Web's input each one's binding owes the word
// that the pointer left (frame_pointer_stale), since nothing tells it now;
// with the classic DOM a level forgotten is told nothing.
static void hover_forget(const Page *p)
{
    for (int32_t k = 1; k < s_nhover; k++)
        if (s_hover[k].page == p) {
            for (int32_t j = k; j < s_nhover && g.modern; j++)
                if (s_hover[j].page != NULL)
                    s_hover[j].page->frame_pointer_stale = true;
            hover_chain_clear(k);
            return;
        }
}

// The frame a press began in, which takes every sample until every button
// is up; NULL when no press is, or when the root's binding has it. It is
// set by the press and cleared by the release that ends it (pointer_frames)
// or by gesture_end.
static Page *s_gesture;

// Whether s_gesture's press reached no binding (pointer_packet_in): its
// door is decided at its press, for the whole gesture, so the frame's
// native defaults take its moves and its release too, even when something
// admits the frame meanwhile. A binding born mid-gesture never saw the
// press its release would end, and would make no click of it. Set by the
// press, cleared with s_gesture.
static bool s_gesture_native;

// A FRAME'S GESTURE THAT ENDS WITHOUT ITS OWN RELEASE ends here (a sample
// saying no button is down, input lost, its frame unplaceable, its tree or
// its document gone, the page replaced), and its binding is left agreeing:
// owed the cancel of its gesture (libdom's, which tells pointercancel and
// lostpointercapture and clears the capture, the capture asked for and the
// compatibility events' suppression, at the binding's next sample or now
// by the caller's CANCEL sample), and its hover levels forgotten, which
// marks its binding stale (hover_forget): the chain holds the gesture's
// frame from its press, which put it at the chain's foot, and nothing
// forgets that level while the gesture lasts without marking it stale,
// except its document going, whose next document owes nothing. So the next
// sample that reaches the frame is preceded by the word that the pointer
// left (pointer_out_owed): a move with no button down, which runs the
// cancel and ends the drain libdom keeps after one, so a press after it is
// delivered whole. The frame whose gesture it was, NULL for none.
static Page *gesture_end(void)
{
    Page *c = s_gesture;
    if (c == NULL)
        return NULL;
    s_gesture = NULL;
    s_gesture_native = false;
    yonder_scripts_pointer_cancel(page_host(c));
    hover_forget(c);
    return c;
}

// THE FOCUSED DOCUMENT: the Page whose document holds the focus while the
// view has it, NULL for the root. An unprevented primary press in a
// document, or focus reaching a root control, asks for it (s_focus_want,
// &g.page naming the root), and after the input that asked it moves:
// focus_follow moves it with the window events, focus_quiet with none when
// there are no page scripts. A frame that goes gives it to the document
// round it with no event, at its mark (input_going) and again at its free
// (input_scrub). s_focus_press is the document a press off any widget
// moves the focus in (focus_press): that press's own steps let go of the
// element it leaves, inside that document, so focus_follow does not.
static Page *s_focus_page, *s_focus_want, *s_focus_press;

// The focused document as input and script see it: s_focus_page, unless it
// or a frame round it is gone for input, going or its element out of its
// parent's document (a script removed it, and the pass has not marked it
// yet), when it is the document round the outermost such frame.
static Page *focus_page(void)
{
    Page *at = s_focus_page != NULL ? s_focus_page : &g.page;
    for (Page *p = s_focus_page; p != NULL && p->parent != NULL; p = p->parent)
        if (p->frame_going || !node_in_document(p->frame_doc, p->frame))
            at = p->parent;
    return at;
}

static void input_queue_in(Page *p, InputKind kind, const os64_html_node_t *node, const os64_html_node_t *related,
                           int32_t x, int32_t y, const HitLevel *at, uint8_t was);

// The focused document is `to` now: the window of the one left hears blur,
// then the window of the one reached hears focus, neither naming another
// node. No frame element hears focus or blur, and no document either: what
// tools/pages/frames-focus-capture.html records in other browsers, Chrome's
// order where they differ. Queued, so they run after the input that moved
// the focus (inputs_run), or at the next turn for a task's move outside a
// window event (script_turn); with no page scripts the focus moves and
// nobody is told.
static void focus_page_move(Page *to)
{
    Page *from = focus_page();
    if (to == from)
        return;
    s_focus_page = to == &g.page ? NULL : to;
    if (!scripts_live())
        return;
    input_queue_in(from, IN_WBLUR, NULL, NULL, 0, 0, NULL, 0);
    input_queue_in(to, IN_WFOCUS, NULL, NULL, 0, 0, NULL, 0);
}

// The document of the page the window is bringing in, NULL while it brings
// in none: the newest that has one, the stream's (once its parse has a
// document, and from the parse's finish until stream_drop clears the
// stream, the span in which the finish makes its bindings), then the
// one whose DOMContentLoaded runs (g.finishing), then the one waiting for
// its sheets (g.coming). HTML makes a navigation's document the window's
// own as it commits, before its parse, so this is the window's top-level
// document and the page on screen is the one leaving (CHROME_LIKE.md § 5,
// CL.27).
static const os64_html_document_t *arriving_doc(void)
{
    if (g.stream.active && g.stream.parser != NULL)
        return os64_html_parser_document(g.stream.parser);
    if (g.stream.active && g.stream.finished != NULL)
        return g.stream.finished;
    if (g.finishing.page != NULL)
        return page_doc(g.finishing.page);
    if (g.coming.active)
        return page_doc(&g.coming.page);
    return NULL;
}

// Whether the page has the system's focus at all: the GUI window holds it
// and the keyboard is the page's, not the window's own controls
// (focus_is_page). hasFocus() and the word a binding is given are both
// judged by it, so a script reads one answer whichever it asks.
static bool focus_is_page(void);
static bool focus_window_word(void)
{
    return !g.ui.window_blurred && focus_is_page();
}

// The window's word for the document `opaque` as its binding is born
// (scripts.h window_word), before it takes the keyboard's element
// (keyboard_at): what focus_state_sync tells the document of the tree on
// screen the focus is in, and the arriving page's document, which is the
// window's own as it commits (arriving_doc) and so is told the word at
// once. A binding born without the window's focus lights no :focus and
// sends no focus events until the word comes (os64_dom_window_focus).
static bool script_window_word(void *opaque)
{
    if (!focus_window_word())
        return false;
    const os64_html_document_t *arriving = arriving_doc();
    if (arriving != NULL && arriving == opaque)
        return true;
    Page *fp = focus_page();
    return fp != NULL && page_doc(fp) == opaque;
}

// document.activeElement's and hasFocus()'s answer for the document
// `opaque` (script_focus). A page arriving has the focus, its active
// element its body, since the window's controls are the page on screen's
// until it is shown; no document of the page on screen has it, nor any
// frame's of the arriving page. With none arriving, a
// document on the focus chain, the focused one or one of its frames'
// ancestors, has the focus. Above the focused document, the active element
// is the frame element the focus is inside; a document's own focused
// element is its binding's (os64_dom_focused), which libdom reads first.
// Any other document has neither. While the window's word is that the page
// is without the focus (focus_window_word) no document has it, and the
// active element stands (Chrome's j01: hasFocus() false, activeElement
// unchanged; and false while the address field holds the keyboard, as
// Chrome answers with its address bar focused).
static bool focus_chain_answer(const void *opaque, const os64_html_node_t **focused)
{
    *focused = NULL;
    bool window = focus_window_word();
    const os64_html_document_t *arriving = arriving_doc();
    if (arriving != NULL)
        return window && arriving == opaque;
    for (const Page *p = focus_page(), *below = NULL; p != NULL; below = p, p = p->parent)
        if (page_doc(p) == opaque) {
            if (below != NULL)
                *focused = below->frame;
            return window;
        }
    return false;
}

// A press in a frame is held from its mousedown until its mouseup, in its
// frame's document, where yonder makes the click: the classic input's, and
// the Modern Web's in a frame no script serves. The root's press is
// g.pressed_node.
static Page *s_press_page;
static const os64_html_node_t *s_press_node;

// The frame press is `node` of `p`'s document now (held), or none for a
// NULL `p`; the one before is let go.
static void frame_press_hold(Page *p, const os64_html_node_t *node)
{
    if (s_press_page != NULL && s_press_node != NULL)
        os64_html_release(page_doc(s_press_page), s_press_node);
    s_press_page = p;
    s_press_node = p != NULL ? node : NULL;
    if (s_press_node != NULL)
        os64_html_hold(page_doc(p), s_press_node);
}

// Every press the window holds is let go: the root's (g.pressed_node) and
// a frame's (s_press_page) together, so a frame's press never outlives the
// root's (input lost, the page replaced, a release, a move saying no
// button is down). A frame's gesture in the Modern Web's input ends with
// them: its cancel is owed, and pointer_cancel_run ends it (gesture_end)
// and delivers the cancel at the loop's next turn. Each path that ends the
// root's press ends it here.
static void press_let_go(void)
{
    if (g.pressed_node != NULL)
        os64_html_release(g.pointer_doc, g.pressed_node);
    g.pressed_node = NULL;
    frame_press_hold(NULL, NULL);
    if (s_gesture != NULL)
        s_pointer_cancel_owed = true;
}

// Whether `p` is `c` or a frame inside it.
static bool page_in(const Page *p, const Page *c)
{
    for (; p != NULL; p = p->parent)
        if (p == c)
            return true;
    return false;
}

// `c` lost its tree (frame_tree_goes), so neither it nor a frame inside it
// can be pointed at until it is laid out again. The hover chain (the hit's
// memo too) forgets their levels (hover_forget), since no place in them
// can be computed to say the pointer left now, and with the classic DOM a
// mouseout is not sent for want of a place; a gesture in one ends
// (gesture_end), the rest of it drained as one in a document that goes
// is; a press held in one is let go. The focus stays: a restage passes,
// and a person typing in a frame whose sheets restage it goes on typing
// there, since a key needs no place.
static void input_treeless(Page *c)
{
    hover_forget(c);
    if (s_gesture != NULL && page_in(s_gesture, c)) {
        (void)gesture_end();
        if (s_pointer_buttons)
            s_pointer_draining = true;
    }
    if (s_press_page != NULL && page_in(s_press_page, c))
        frame_press_hold(NULL, NULL);
}

// `c` is marked going (frames_going): it is gone for input from now, not
// from its free. The pointer's states in it and its frames are let go as
// for a frame with no tree (input_treeless), its controls' widgets and
// its frames' go (forms_scrub), and a focus in it, or asked for it, passes
// to the document round it with no event, as HTML's focus fixup fires none:
// a focused control's widget leaving queues no blur, its document being
// gone for input (focus_follow), and an input already queued for it is not
// dispatched (inputs_run).
static void input_going(Page *c)
{
    input_treeless(c);
    forms_scrub(c, true);
    if (s_focus_want != NULL && page_in(s_focus_want, c))
        s_focus_want = c->parent;
    if (s_focus_page != NULL && page_in(s_focus_page, c))
        s_focus_page = c->parent == &g.page ? NULL : c->parent;
}

static void input_release(const Input *in);

// `c`'s document is going (it is freed, or a navigation commits another):
// every input state naming `c` or a node of its document lets go. The
// hover chain (the hit's memo too) forgets its level and the levels under
// it, which name its frames; a gesture in it ends (gesture_end), the rest
// of the gesture draining as a page replaced under it drains
// (s_pointer_draining); its classic press and queued inputs are let go, and
// its record of :hover and :active (pointer_states_scrub); its controls'
// widgets go (forms_scrub), and the focused control, when it is one of its
// document's, is let go with no event. A FREED frame that
// holds the focus gives it to its parent's document with no event (HTML's
// focus fixup fires none); one whose document only changes keeps it.
// Nothing stale is left owed: the next document has a binding of its own
// (yonder_frame_navigate makes one), which never held the pointer.
static void input_scrub(Page *c, bool freed)
{
    if (g.focus_node != NULL && g.focus_doc == page_doc(c)) {
        os64_html_release(g.focus_doc, g.focus_node);
        g.focus_node = NULL;
    }
    if (g.commit_node != NULL && g.commit_doc == page_doc(c)) {
        os64_html_release(g.commit_doc, g.commit_node);
        g.commit_node = NULL;
    }
    forms_scrub(c, false);
    for (int32_t k = 1; k < s_nhover; k++)
        if (s_hover[k].page == c) {
            hover_chain_clear(k);
            break;
        }
    if (s_gesture != NULL && page_in(s_gesture, c)) {
        (void)gesture_end();
        if (s_pointer_buttons)
            s_pointer_draining = true;
    }
    if (s_press_page == c)
        frame_press_hold(NULL, NULL);
    for (int32_t i = 0; i < g.ninputs; i++)
        if (g.inputs[i].page == c) {
            input_release(&g.inputs[i]);
            g.inputs[i].page = NULL;
            g.inputs[i].node = g.inputs[i].related = NULL;
        }
    activating_let_go(page_doc(c));
    if (freed && s_focus_want == c)
        s_focus_want = c->parent;
    if (freed && s_focus_page == c)
        s_focus_page = c->parent == &g.page ? NULL : c->parent;
    c->frame_handlers_scanned = false;
    c->frame_pointer_stale = false;
    pointer_states_scrub(c);
}

// The press types: a press of a button, its release and the click it makes.
// A person's press admits an untouched frame whose handler attributes name
// one of them (frame_door), or, for a primary press that may move the focus
// or press a control, one of the control types (press_door_types); a key
// admits it by the key types; a move never does.
static os64_dom_handler_mask_t press_types(void)
{
    static os64_dom_handler_mask_t mask;
    if (mask == 0) {
        static const char *const types[] = {"pointerdown", "mousedown", "pointerup", "mouseup",
                                            "click", "auxclick", "dblclick", "contextmenu"};
        for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
            mask |= os64_dom_handler_bit(types[i]);
    }
    return mask;
}

// The types a control's input sends: what its widget's edit, choice, focus
// and activation fire, a submission's validation (`invalid`,
// page_validates_in) among them. Its input admits an untouched frame whose
// handler attributes name one of them, as a press's does.
static os64_dom_handler_mask_t control_types(void)
{
    static os64_dom_handler_mask_t mask;
    if (mask == 0) {
        static const char *const types[] = {"input", "change", "focus", "blur", "focusin", "focusout", "reset",
                                            "submit", "invalid"};
        for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
            mask |= os64_dom_handler_bit(types[i]);
        mask |= press_types();
    }
    return mask;
}

static os64_dom_handler_mask_t key_types(void)
{
    static os64_dom_handler_mask_t mask;
    if (mask == 0)
        mask = os64_dom_handler_bit("keydown") | os64_dom_handler_bit("keypress") | os64_dom_handler_bit("keyup");
    return mask;
}

// Which types `c`'s document's on<type> attributes name (libdom's own
// walk): once per version of the document, and asked only for a frame no
// script has admitted.
static os64_dom_handler_mask_t frame_handler_types(Page *c)
{
    const os64_html_document_t *doc = page_doc(c);
    uint64_t version = os64_html_version(doc);
    if (!c->frame_handlers_scanned || c->frame_handlers_version != version) {
        c->frame_handlers = os64_dom_handler_attributes(doc);
        c->frame_handlers_version = version;
        c->frame_handlers_scanned = true;
    }
    return c->frame_handlers;
}

// The frame host a person's input in `c` runs through: its own while it
// serves, else, for an input of the types `names` (a press's, a key's or a
// control's input's, none for anything else), one admitted now when its document's handler
// attributes name one of them, as its first script would admit it
// (frame_join: its parent first, the window cap and a refusal on the
// record). NULL when nothing in it can hear the input: a document that runs
// no scripts of its own (frame_runs_own_scripts: scripts off, or a sandbox
// refusing them) admits nothing, whatever its attributes name; and NULL for
// a frame gone for input (page_gone_for_input), whose host may serve while
// a frame round it is the one going. A frame still parsing is admitted by
// its parse, not by input.
static yonder_frame_t *frame_door(Page *c, os64_dom_handler_mask_t names)
{
    if (page_gone_for_input(c))
        return NULL;
    if (c->frame_host == NULL) {
        if (names == 0 || !frame_runs_own_scripts(c, c->sandbox) || c->load != NULL || c->frame_refused ||
            c->frame_windowless ||
            page_doc(c) == NULL || (frame_handler_types(c) & names) == 0)
            return NULL;
        (void)frame_join(c);
    }
    return c->frame_host != NULL && yonder_frame_serves(c->frame_host) ? c->frame_host : NULL;
}

// A person pressed or typed in frame `c`: HTML's activation notification,
// which reaches the frame's ancestors. The activation is the DOCUMENT's
// each frame Page on the way up shows now: each is touched (`touched`,
// `touched_us`), whether or not it has a host, and a host made for that
// document later is born with it (frame_join), so the order of this and
// an admission the same input makes does not matter; a commit of another
// document in a new window ends it (frame_commit), as a new Window has had
// no activation, and one in the window kept keeps it (frame_commit_kept).
// The host of each ancestor's document that has one is noted as activated
// now: `c`'s own is noted by the dispatch its input goes through
// (yonder_frame_pointer_fire, yonder_frame_input_fire), which also
// notifies the windows of `c`'s origin (scripts.c activation_notify),
// and the root's Page by page_touch_note. The ancestors are marked one by
// one rather than notified: a notification there would carry a
// cross-origin frame's press to the top's same-origin frames.
static void frames_touch(Page *c)
{
    int64_t now = (int64_t)yonder_now_us();
    for (Page *p = c; p->parent != NULL; p = p->parent) {
        p->touched = true;
        p->touched_us = now;
        yonder_scripts_activate(page_host(p->parent));
    }
    // A frame with no serving host hears no event, so no door notifies for
    // it: its same-origin windows are notified here. One whose host is
    // admitted by this input is notified twice, which marks nothing more.
    if (c->frame_host == NULL || !yonder_frame_serves(c->frame_host)) {
        way_origin_t origin;
        page_origin(c, &origin);
        yonder_scripts_activation_notify_origin(page_host(page_root(c)), &origin);
    }
}

// A click nobody cancelled in frame `c` at `node`, on a link, a control
// that sends its form or a stand-in (a frame element with no Page, whose
// click in the root opens its source): the frame's own navigation,
// which needs a frame to navigate by address (IFRAME_TRACKER.csv, F.10.3;
// DEBTS.md). The window's address and the frame's stay where they are, and
// the root's record says what was clicked, but for a link aimed at _blank
// while windows are allowed: that opens a new window, which needs no
// frame navigation (windows_blank). A submit control's click goes
// through the frame's door (form_send_as), which opens a new window for a
// GET aimed at _blank and records the rest only when the model would send
// its form. `bound`: the frame's binding has run the
// click's activation first (its validation, which it reported, a submit
// control's `submit`, which the page may cancel, and a navigation its
// context refuses), so the door says no refusal of its own, but for a
// button in no form, which the binding has nothing to report of: whether
// that is said is the door's to decide (form_refusal_say). The record's
// line names the click, since nothing here sees whether a listener
// cancelled the submit. The frame's model is brought up to its document
// first (frame_model): this may run inside the click's own task, whose
// listeners may have changed the document.
static void form_send_as(Page *p, int32_t control, os64_page_activation_t how, NavKind kind, way_initiator_t by,
                         bool validated, bool quiet);
static void frame_click_record(Page *c, const os64_html_node_t *node, bool bound)
{
    if (node->kind == OS64_HTML_ELEMENT && node->ns == OS64_HTML_NS_HTML &&
        (node->tag == OS64_HTML_TAG_IFRAME || node->tag == OS64_HTML_TAG_FRAME)) {
        if (frames_child_of(c, node) == NULL)
            yonder_diag_missing(frames_diag(c), "frame", "stand-in clicked in a frame", 1);
        return;
    }
    const os64_page_t *model = frame_model(c) ? page_model(c) : NULL;
    const os64_html_document_t *doc = page_doc(c);
    for (const os64_html_node_t *n = node; n != NULL && model != NULL; n = os64_html_flat_parent(doc, n)) {
        int32_t link = os64_page_link_for(model, n);
        if (link >= 0) {
            // A link aimed at _blank needs no frame navigation: its new
            // window is opened as the root's is (windows_blank).
            const os64_page_link_t *l = os64_page_link(model, link);
            admit_t door = link_door(model, l->node);
            char address[OS64_FETCH_URL_MAX];
            if ((door.door == ADMIT_BLANK_UNLINKED || door.door == ADMIT_BLANK_LINKED) &&
                s_popups != LINKS_POPUPS_OFF && l->href.refused == OS64_PAGE_REASON_OK && l->href.url != NULL &&
                !(os64_strlen(l->href.url) >= 11 && os64_memcmp(l->href.url, "javascript:", 11) == 0) &&
                blank_address(l->href.url, l->href.fragment, l->href.has_fragment, address, sizeof(address))) {
                windows_blank(c, address, door, true);
                return;
            }
            yonder_diag_missing(frames_diag(c), "frame", "link in a frame", 1);
            return;
        }
        int32_t at = os64_page_control_for(model, n);
        const os64_page_control_t *control = os64_page_control(model, at);
        if (control != NULL) {
            if ((control->submits || control->input == OS64_PAGE_INPUT_IMAGE) && !control->disabled)
                form_send_as(c, at, OS64_PAGE_ACTIVATE_CONTROL, NAV_GO, WAY_BY_PERSON, false,
                             bound && control->form >= 0);
            return;
        }
    }
}

// A form of frame `c`'s the model would send (form_send_as), by `how`,
// Enter in a field or its submit control: nothing is sent, since a frame's
// navigation is not built (IFRAME_TRACKER.csv, F.10.3), and the root's
// record says how it was asked, once, its count rising with each ask.
static void frame_form_record(Page *c, os64_page_activation_t how)
{
    yonder_diag_missing(frames_diag(c), "frame",
                        how == OS64_PAGE_ACTIVATE_IMPLICIT ? "form sent by Enter in a frame's field"
                                                           : "submit control clicked in a frame",
                        1);
}

// Whether frame Page `p`, its Page identity `identity`, its commit count
// `commits` and its document `doc` taken before a dispatch, still stands
// for the input after it: the same Page, showing the same document, and not
// gone for input (page_gone_for_input). A task's listeners may mark a frame
// going (an iframe removed or re-inserted) or have it navigate, so what
// follows a frame's dispatch reads its Page, model, widgets and nodes only
// after asking this, and finds its control again by node, as the root's
// default actions find theirs after a dispatch. The commit count
// (Page.frame_commits) is what tells a document committed in the same arena
// (a frame keeping its window for its next document, frame_commit_kept);
// the arena pointer tells the rest. The Page's serial would not do: it is
// its sheet table's too, and moves when a listener's restyle restages it.
// The identity is compared before `p` is read, so a Page freed meanwhile is
// never read.
static bool frame_input_still(const Page *p, uint64_t identity, uint64_t commits, const os64_html_document_t *doc)
{
    return page_of_identity(identity) == p && p->frame_commits == commits && page_doc(p) == doc &&
           !page_gone_for_input(p);
}
