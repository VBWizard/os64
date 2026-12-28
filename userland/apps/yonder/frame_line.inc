// frame_line.inc: THE LINE A FRAME SHOWS FOR A FILE NOBODY PRESSED FOR
// (IFRAME.md § A file nobody pressed for), part of yonder.c.
//
// A page that embeds a file, a PDF in a box or an archive in a hidden frame,
// has asked nothing of the person, so no question comes up for it. The
// frame's box says instead what came, and offers it (offer.h): a widget over
// the frame's view, first of the frame's own run of the widget list
// (forms_run), so it is placed and reached by Tab as a control of the
// frame's is, and it is cut to what the page leaves clear of the frame
// (frame_line_clear). It is no element: a press or a key on it is the
// window's, and no document hears of it.
//
// WHAT IT KEEPS is what the question will be asked with. Nothing past the
// file's head is fetched for it. A press on Save is the person's own act and
// goes through the page's one door (download_ask), whose refusals stand; the
// line stays, to be pressed again.
//
// ITS LIFE:
//   made       frame_line_set, for a file whose navigation nobody pressed
//              for in a frame still showing the document it was born with; a
//              second such file's replaces it
//   judged     frame_lines_turn, once the frame's place in the page is
//              known, and again when that can have moved: SHOWN; or HIDDEN,
//              by a frame not drawn, too small to say it in, or holding
//              something a script put there. The page's record follows it,
//              and the status line says a hidden one, once
//   gone       with the frame's document (frame_document_drop): another
//              committed, one written over it, the frame or the page left
//
// A hidden frame's file is said and not offered (DEBTS.md).

typedef enum { LINE_UNJUDGED, LINE_SHOWN, LINE_HIDDEN } LineState;

typedef struct FrameLine {
    // os64_malloc'd, and NULL for a file that cannot be saved from here.
    char *url, *referrer, *disposition;
    way_policy_t policy;            // what `referrer` is named under
    way_origin_t initiator;
    os64_dom_blob_t *blob;          // a blob: address's entry, held
    yonder_offer_says_t says;
    char type[HTTP_TYPE_MAX];
    char fact[16 + 160];            // its fact's key on the page's record
    LineState state;
    // The status line said it; Save was pressed, for the next turn; the
    // question was asked, so the record says that and no longer where the
    // line is; its server sent it to be saved (FrameFile.attachment).
    bool told, pressed, asked, attachment;
} FrameLine;

// How many frames of the program have one; whether one is owed a judgement
// or a pressed Save its question; and what the last judgement was made from:
// the frames' layout walks and the root's version shown.
static int32_t s_frame_lines;
static bool s_frame_lines_owed;
static uint64_t s_frame_lines_walks, s_frame_lines_shown_version;

static void frame_line_free(FrameLine *line)
{
    os64_free(line->url);
    os64_free(line->referrer);
    os64_free(line->disposition);
    os64_dom_blob_release(line->blob);
    os64_free(line);
}

// The widget showing `c`'s line, NULL for none.
static FormWidget *frame_line_widget(const Page *c)
{
    for (int32_t i = 0; i < g.nfw; i++)
        if (g.fw[i]->kind == FW_OFFER && g.fw[i]->page == c)
            return g.fw[i];
    return NULL;
}

// `c`'s line goes with its document. A widget still standing for it (a
// document written over the born one keeps the widgets until the task is
// over) goes at the next build.
static void frame_line_drop(Page *c)
{
    if (c->line == NULL)
        return;
    frame_line_free(c->line);
    c->line = NULL;
    s_frame_lines--;
    s_frame_forms_build |= frame_line_widget(c) != NULL;
}

// The host a file is said to come from, in `out`: "" when its site is the
// top page's. The file's origin is its address's; one with none of its own
// (a data: address) is its asker's.
static void frame_line_host(Page *c, const FrameFile *f, char *out, size_t cap)
{
    way_origin_t top, from;
    page_origin(page_root(c), &top);
    way_origin_of(f->url, 0, &from);
    if (from.opaque)
        from = *f->initiator;
    if (way_origin_same_site(&from, &top))
        out[0] = '\0';
    else
        os64_strcopy(out, cap, from.opaque ? "another page" : from.host);
}

// The file's fact on the page's record as the line stands now. One that
// cannot be saved has its FAILED line instead.
static void frame_line_fact(Page *c)
{
    const FrameLine *line = c->line;
    if (line->url == NULL)
        return;
    const char *now = line->asked ? "offered to save, by the line in the frame"
                    : line->state == LINE_SHOWN ? "a line in the frame offers it"
                    : line->state == LINE_HIDDEN ? "its frame is not shown, so nothing offers it"
                    : "its frame is not drawn yet, so nothing offers it yet";
    char said[HTTP_TYPE_MAX + 96];
    os64_snprintf(said, sizeof(said), "%s, %s: %s", line->type[0] != '\0' ? line->type : "no type",
                  line->attachment ? "sent as an attachment" : "not a page", now);
    yonder_diag_fact(frames_diag(c), line->fact, said);
}

// `f`, which nobody pressed for, came to `c` while it shows the document it
// was born with: its line, in place of one the frame had. On no memory the
// file is said unsaved.
static void frame_line_set(Page *c, const FrameFile *f)
{
    const char *why = f->why_not != NULL ? f->why_not
                    : !downloadable(f->url, f->blob) ? "no address yonder saves from" : NULL;
    FrameLine *line = os64_calloc(1, sizeof(*line));
    if (line != NULL && why == NULL) {
        line->url = text_copy(f->url);
        line->referrer = text_copy(f->referrer.page);
        line->policy = f->referrer.policy;
        line->disposition = text_copy(f->disposition != NULL ? f->disposition : "");
        if (line->url == NULL || line->referrer == NULL || line->disposition == NULL) {
            frame_line_free(line);
            line = NULL;
        }
    }
    if (line == NULL || why != NULL)
        frame_file_unsaved(c, f->url, line == NULL ? "no memory" : why);
    if (line == NULL)
        return;
    line->attachment = f->attachment;
    line->initiator = *f->initiator;
    line->blob = why == NULL ? os64_dom_blob_hold(f->blob) : NULL;
    os64_strcopy(line->type, sizeof(line->type), f->type);
    os64_snprintf(line->fact, sizeof(line->fact), "frame file %.160s", f->url);
    yonder_offer_says_t *says = &line->says;
    char name[YONDER_DOWNLOAD_NAME_MAX];
    yonder_download_name(f->disposition, f->url, name, sizeof(name));
    os64_strcopy(says->name, sizeof(says->name), name);
    says->saves = why == NULL;
    if (why != NULL) {
        os64_strcopy(says->about, sizeof(says->about), "It cannot be saved from here.");
    } else {
        yonder_offer_kind(f->type, says->about, sizeof(says->about));
        if (f->length >= 0) {
            char size[32];
            yonder_download_size((uint64_t)f->length, size, sizeof(size));
            size_t n = os64_strlen(says->about);
            os64_snprintf(says->about + n, sizeof(says->about) - n, ", %s", size);
        }
    }
    frame_line_host(c, f, says->host, sizeof(says->host));
    if (c->line != NULL)
        frame_line_free(c->line);
    else
        s_frame_lines++;
    c->line = line;
    s_frame_lines_owed = true;
    frame_line_fact(c);
    FormWidget *fw = frame_line_widget(c);
    if (fw != NULL)
        yonder_offer_say(&g.ui, &fw->u.offer, says);
    // Its widget is the frame's first, made by the build owed here, or at
    // the frame's next layout when it has no tree to stand in yet.
    frame_forms_set(c, page_rows(c));
    c->forms_doc_at = 0;
    s_frame_forms_build |= page_root(c) == &g.page;
    frame_forms_moved(c);
}

// Whether window point (x, y) is on a line shown.
static bool frame_line_at(int32_t x, int32_t y)
{
    const os64_ui_widget_t *w = s_frame_lines > 0 ? os64_ui_widget_at(&g.ui, x, y) : NULL;
    return w != NULL && w->cls == &yonder_offer_class;
}

// Save pressed on a line: noted for frame_lines_turn, since the press is
// inside libui's dispatch and the question may move the window's focus.
static void frame_line_save(yonder_offer_t *o, void *user)
{
    (void)o;
    const FormWidget *fw = user;
    if (fw->page->line == NULL)
        return;
    fw->page->line->pressed = true;
    s_frame_lines_owed = true;
    (void)os64_gui_event_ring(g.win, BELL_FRAMES);
}

// `c`'s line into the run being built (forms_run): its widget kept, or
// made. False on no memory.
static bool player_pass(const os64_gui_event_t *ev, void *user);
static bool frame_line_one(Page *c, FormWidget **fresh, int32_t *n)
{
    FormWidget *fw = frame_line_widget(c);
    if (fw == NULL) {
        fw = os64_calloc(1, sizeof(*fw));
        if (fw == NULL)
            return false;
        fw->page = c;
        fw->kind = FW_OFFER;
        yonder_offer(&fw->u.offer, frame_line_save, player_pass, fw);
        yonder_offer_say(&g.ui, &fw->u.offer, &c->line->says);
        fw->w = &fw->u.offer.w;
        fw->w->hidden = true;
        os64_ui_widget_app_face(&g.ui, fw->w, true);
    }
    fresh[(*n)++] = fw;
    return true;
}

// Where `c`'s line goes in the root's document, by the climb `k` from it:
// the frame's whole view less its bars.
static os64_gui_rect_t frame_line_rect(const Page *c, const FrameClimb *k)
{
    os64_gui_rect_t content = yonder_content_rect(k->box[0]);
    flow_point_t s = page_scroll(c);
    int32_t w = content.w, h = content.h;
    frame_view_unbarred(c, &w, &h);
    return frame_climb_place(k, (os64_gui_rect_t){s.x, s.y, w, h});
}

// Whether `c`'s frame can say its line: drawn, by every frame round it too,
// with room for one of the line's forms, and holding nothing a script has
// put in the document it was born with. One scrolled out of sight can.
static bool frame_line_fits(Page *c)
{
    const os64_html_document_t *doc = page_doc(c);
    FrameClimb k;
    if (c->tree == NULL || (doc->body != NULL && doc->body->first_child != NULL) ||
        frame_climb_take(c, &k) != CLIMB_TAKEN)
        return false;
    for (int32_t i = 0; i < k.n; i++)
        if (k.box[i]->unpainted)
            return false;
    os64_gui_rect_t r = frame_line_rect(c, &k);
    return yonder_offer_form(&g.ui, &c->line->says, r.w, r.h) != YONDER_OFFER_NONE;
}

// Whether the frame's place in the page on screen is settled: the root's
// tree is its document's, and `c` and every frame round it have been looked
// up in their parent's present tree (frame_layout_owes).
static bool frame_line_placed(const Page *c)
{
    if (g.page.tree == NULL || page_rebuild_owed(&g.page))
        return false;
    for (; c->parent != NULL; c = c->parent)
        if (c->parent->tree != NULL && c->frame_parent_tree != c->parent->tree_given)
            return false;
    return true;
}

// The question for a pressed line, through the page's door as the person's
// own act, asked as the frame's load was.
static void frame_line_ask(Page *c)
{
    FrameLine *line = c->line;
    line->pressed = false;
    if (line->url == NULL)
        return;
    way_metadata_t asked;
    way_metadata_frame(&asked, &line->initiator);
    asked.activation = true;
    const char *why = download_ask(line->url, (Referrer){line->referrer, line->policy}, &asked,
                                   line->disposition[0] != '\0' ? line->disposition : NULL, line->blob);
    if (why != NULL) {
        frame_file_unsaved(c, line->url, why);
        return;
    }
    line->asked = true;
    frame_line_fact(c);
}

// THE LINES' TURN, after the frames' layouts and before their widgets are
// placed (forms_frames_turn): while no frame has a line, one compare; while
// nothing they are judged from moved, three more. A line whose frame's place
// is not settled stays owed, as does one of a page still arriving, whose
// frames are not the page on screen's yet. A pressed Save asks here, one a
// turn; one whose turn comes while a question is up is refused by the page's
// door, as any other ask is.
static void frame_lines_turn(void)
{
    if (s_frame_lines == 0 || (!s_frame_lines_owed && s_frame_lines_walks == s_frames_layout_walks &&
                               s_frame_lines_shown_version == g.page.rendered_version))
        return;
    s_frame_lines_owed = false;
    s_frame_lines_walks = s_frames_layout_walks;
    s_frame_lines_shown_version = g.page.rendered_version;
    Page *asks = NULL;
    int32_t seen = 0;
    for (Page *c = (Page *)frames_next_in(&g.page, &g.page); c != NULL; c = (Page *)frames_next_in(&g.page, c)) {
        FrameLine *line = c->line;
        if (line == NULL)
            continue;
        seen++;
        if (page_gone_for_input(c))
            continue;
        if (line->pressed) {
            if (asks == NULL)
                asks = c;
            else
                s_frame_lines_owed = true;
        }
        if (!frame_line_placed(c)) {
            s_frame_lines_owed = true;
            continue;
        }
        LineState now = frame_line_fits(c) ? LINE_SHOWN : LINE_HIDDEN;
        if (now == line->state)
            continue;
        line->state = now;
        frame_forms_moved(c);
        frame_line_fact(c);
        if (now == LINE_HIDDEN && !line->told) {
            line->told = true;
            char said[64 + YONDER_OFFER_NAME_MAX];
            os64_snprintf(said, sizeof(said), "A file came for a part of this page that is not shown: %s.",
                          line->says.name);
            status_rest(said);
        }
    }
    s_frame_lines_owed |= seen < s_frame_lines;
    if (asks != NULL)
        frame_line_ask(asks);
}
