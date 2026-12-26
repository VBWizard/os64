// :hover AND :active IN THE TREE ON SCREEN (HOVER.md § 3), included by
// yonder.c before pointer_input.inc, whose samples a binding writes the two
// states from by itself (dom/pointer.h).
//
// What is left is the host's, and is here: the documents no binding's
// pointer is told of (scripts off or ended, the classic input, a frame no
// script has, a gesture its frame's native defaults have), whose states are
// kept by a record each (Page.pointer_bare); and a press in a frame, which
// the documents round it hear no event of and match :active for at its
// frame's element.

static const os64_html_node_t *pointer_hit_in(Page *p, const os64_html_node_t *hit, bool left);
static bool pointer_in_view(int32_t x, int32_t y);

// Whether document `p` of the tree writes the two states itself, from the
// samples the Modern Web's input sends it. The root's binding is made by
// its first sample, so it is told even before it has one; a frame's is
// asked only once it has a host, and not while a gesture its press reached
// no binding of is held (s_gesture_native).
static bool pointer_bound(const Page *p)
{
    if (!g.modern || !scripts_live())
        return false;
    return p == &g.page ||
           (p->frame_host != NULL && yonder_frame_serves(p->frame_host) && !(p == s_gesture && s_gesture_native));
}

// `p`'s record let go, its bits cleared: before its document goes, and
// before a binding's dispatch writes the same bits from its own record.
static void pointer_bare_drop(Page *p)
{
    os64_dom_pointer_bare_free(p->pointer_bare);
    p->pointer_bare = NULL;
}

// The record of `p`, made when there is a node to record; NULL when there
// is none, or no memory for one, and then the document matches neither.
static os64_dom_pointer_bare_t *pointer_bare(Page *p, const os64_html_node_t *node)
{
    if (p->pointer_bare == NULL && node != NULL)
        p->pointer_bare = os64_dom_pointer_bare_new(page_doc(p));
    return p->pointer_bare;
}

// Whether what is written here moved the root's document, which nothing
// else restyles for it (pointer_states_shown).
static bool s_states_moved;

// THE PRESS. `s_pressed`: a button went down in the page and is held, and
// :active stands for it. `s_pressed_in`: the document it went down in, NULL
// once that document has gone (input_scrub); the documents round it keep
// their :active until the release all the same.
static bool s_pressed;
static Page *s_pressed_in;

// Document `p` is going (input_scrub), or it goes with the page.
static void pointer_states_scrub(Page *p)
{
    pointer_bare_drop(p);
    if (s_pressed_in == p)
        s_pressed_in = NULL;
}

// The first button down at deep hit `h`, its element `inner`: every
// document on the way matches :active at the element of the next frame in,
// and the innermost at the element pressed, which its own dispatch writes
// when it is bound. A second button pressed meanwhile moves nothing.
static void press_states(const PageHit *h, const os64_html_node_t *inner)
{
    if (s_pressed)
        return;
    uint64_t was = os64_html_version(page_doc(&g.page));
    s_pressed = true;
    s_pressed_in = h->at[h->n - 1].page;
    for (int32_t k = 0; k < h->n; k++) {
        Page *p = h->at[k].page;
        const os64_html_node_t *node = k == h->n - 1 ? inner : h->at[k + 1].page->frame;
        if (!pointer_bound(p))
            os64_dom_pointer_bare_press(pointer_bare(p, node), node);
        else if (p != s_pressed_in)
            yonder_scripts_frame_press(page_host(p), node, true);
    }
    s_states_moved |= os64_html_version(page_doc(&g.page)) != was;
}

// The last button up, or the press over without its release: no document
// matches :active. A bound document pressed in is cleared here too, ahead
// of its dispatch, which would clear it first thing.
static void press_states_end(void)
{
    if (!s_pressed)
        return;
    s_pressed = false;
    s_pressed_in = NULL;
    const os64_html_document_t *doc = page_doc(&g.page);
    uint64_t was = doc != NULL ? os64_html_version(doc) : 0;
    for (Page *p = &g.page; p != NULL; p = (Page *)frames_next_in(&g.page, p)) {
        os64_dom_pointer_bare_press(p->pointer_bare, NULL);
        if (pointer_bound(p))
            yonder_scripts_frame_press(page_host(p), NULL, false);
    }
    s_states_moved |= doc != NULL && os64_html_version(doc) != was;
}

// Whether libui's grab is one of the window's own parts (a scroll bar, a
// menu): the drag is not the page's, whatever is under the pointer.
static bool pointer_grabbed_off_page(void)
{
    if (g.ui.grab == NULL || g.ui.grab == &g.view)
        return false;
    for (int32_t i = 0; i < g.nfw; i++)
        if (g.fw[i]->w == g.ui.grab)
            return false;
    return true;
}

// Every unbound document told what the pointer is over in it, as the hover
// chain tells the bound ones: its own element in the innermost document,
// the frame's element in each round it, nothing in the rest. While a press
// is held the document it began in keeps the pointer, its hit cut at that
// document (its root element once the pointer has left it), the ones round
// it stay as they were, and no other is entered (kit frames-f3/click, the
// h1f capture's press-* and drag-out-* rows).
static void hover_states(void)
{
    bool bare = false;
    for (Page *p = &g.page; p != NULL; p = (Page *)frames_next_in(&g.page, p)) {
        if (!pointer_bound(p))
            bare = true;
        else if (p->pointer_bare != NULL)
            pointer_bare_drop(p);
    }
    if (!bare || pointer_grabbed_off_page())
        return;
    int32_t x = g.pointer_x, y = g.pointer_y;
    PageHit h;
    page_hit_deep(x, y, &h);
    const os64_html_node_t *inner =
        pointer_hit_in(h.at[h.n - 1].page, element_deep(&h, NULL), !pointer_in_view(x, y));
    uint64_t was = os64_html_version(page_doc(&g.page));
    for (Page *p = &g.page; p != NULL; p = (Page *)frames_next_in(&g.page, p)) {
        if (pointer_bound(p) || page_doc(p) == NULL || page_gone_for_input(p))
            continue;
        const os64_html_node_t *node = element_cut(&h, p, inner);
        if (s_pressed_in != NULL) {
            if (p != s_pressed_in && page_in(s_pressed_in, p))
                continue;
            node = p == s_pressed_in ? pointer_hit_in(p, node, false) : NULL;
        }
        os64_dom_pointer_bare_hover(pointer_bare(p, node), node);
    }
    s_states_moved |= os64_html_version(page_doc(&g.page)) != was;
}

// The window's event `ev` as the unbound documents' states, once it has
// been dispatched and before the events queued from it run: a listener for
// a mouseover or a mousedown reads the state after it. The Modern Web's
// input tells its press and its release itself (pointer_frames), where the
// first event of each is sent.
static void pointer_states(const os64_gui_event_t *ev)
{
    bool down = ev->type == OS64_GUI_EVENT_MOUSE_BUTTON_DOWN, up = ev->type == OS64_GUI_EVENT_MOUSE_BUTTON_UP;
    if ((!down && !up && ev->type != OS64_GUI_EVENT_MOUSE_MOVE && ev->type != OS64_GUI_EVENT_POINTER_STATE) ||
        page_doc(&g.page) == NULL)
        return;
    if (ev->type != OS64_GUI_EVENT_POINTER_STATE && (ev->mouse.buttons & 7) == 0)
        press_states_end();
    if (down && !(g.modern && scripts_live())) {
        // The first button down: a press whose release was lost ends here.
        if ((ev->mouse.buttons & 7 & (ev->mouse.buttons - 1)) == 0)
            press_states_end();
        if (pointer_in_view(ev->mouse.x, ev->mouse.y) && !pointer_grabbed_off_page()) {
            PageHit h;
            page_hit_deep(ev->mouse.x, ev->mouse.y, &h);
            press_states(&h, pointer_hit_in(h.at[h.n - 1].page, element_deep(&h, NULL), false));
        }
    }
    hover_states();
}

// The bits written here into the shown document restyled: a document with
// no binding has no rendering step to do it. A covered window pays it when
// it is seen (window_seen), and a frame's walk gathers its own document
// again when it has moved (frame_gather).
static void pointer_states_shown(void)
{
    if (s_states_moved && !g.covered && page_doc(&g.page) != NULL && page_rebuild_owed(&g.page))
        (void)script_rebuild();
    s_states_moved = false;
}

// One window event counted for the reading (s_moves, yonder.c), from its
// arrival to its end. Off, neither reads the clock nor looks at the page.
static void moves_begin(const os64_gui_event_t *ev)
{
    if (!s_layout_profile ||
        (ev->type != OS64_GUI_EVENT_MOUSE_MOVE && ev->type != OS64_GUI_EVENT_MOUSE_BUTTON_DOWN &&
         ev->type != OS64_GUI_EVENT_MOUSE_BUTTON_UP))
        return;
    const os64_html_document_t *doc = page_doc(&g.page);
    if (doc == NULL || layout_profile_diag(&g.page) == NULL)
        return;
    s_moves.counting = true;
    s_moves.version = os64_html_version(doc);
    s_moves.beyond = os64_html_version_beyond_state(doc);
    s_moves.began = os64_micros();
}

static void moves_end(uint64_t serial)
{
    if (!s_moves.counting)
        return;
    s_moves.counting = false;
    const os64_html_document_t *doc = page_doc(&g.page);
    if (serial != g.page_serial || doc == NULL)
        return;     // the event took the page away, and its document's counts
    // Every version that is not beyond the state bits' is one change of
    // them (os64_html_version_beyond_state).
    uint64_t changes = (os64_html_version(doc) - s_moves.version) -
                       (os64_html_version_beyond_state(doc) - s_moves.beyond);
    s_moves.events++;
    s_moves.moved += changes != 0;
    s_moves.changes += changes;
}
