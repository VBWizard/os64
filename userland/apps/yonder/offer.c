// offer.c: a file nobody pressed for, drawn as a line in its frame's box
// (offer.h).

#include "offer.h"

#include "os64/draw.h"
#include "os64/fmt.h"
#include "os64/mem.h"
#include "os64/str.h"

#define PAD 8                       // round the texts, and between a text and the button
#define BUTTON_PAD 4                // above and below the button's row
#define TEXT_MIN_ROWS 4             // the least width a text is worth showing in, in rows
#define HOST_END 12                // the least of a long host's end that says whose it is, in bytes
#define SAVE_TEXT "Save"
#define FROM_TEXT "from "

// ── The arithmetic ──────────────────────────────────────────────────────

void yonder_offer_parts(os64_gui_rect_t b, int32_t row, int32_t save_w, int32_t host_w, yonder_offer_parts_t *out)
{
    os64_memset(out, 0, sizeof(*out));
    if (row <= 0 || b.w <= 0 || b.h <= 0)
        return;
    bool saves = save_w > 0, host = host_w > 0;
    int32_t button_h = row + 2 * BUTTON_PAD, rows = host ? 3 : 2;
    int32_t tall = rows * row + (saves ? PAD + button_h : 0);
    int32_t text_w = TEXT_MIN_ROWS * row, least = text_w;
    if (least < save_w)
        least = save_w;
    if (least < host_w)
        least = host_w;
    if (b.h >= tall + 2 * PAD && b.w >= least + 2 * PAD) {
        out->form = YONDER_OFFER_PANEL;
        int32_t x = b.x + PAD, y = b.y + (b.h - tall) / 2, w = b.w - 2 * PAD;
        out->name = (os64_gui_rect_t){x, y, w, row};
        out->about = (os64_gui_rect_t){x, y + row, w, row};
        if (host)
            out->host = (os64_gui_rect_t){x, y + 2 * row, w, row};
        if (saves)
            out->save = (os64_gui_rect_t){b.x + (b.w - save_w) / 2, y + rows * row + PAD, save_w, button_h};
        return;
    }
    if (b.h < row)
        return;
    int32_t h = b.h < button_h ? b.h : button_h, y = b.y + (b.h - h) / 2;
    int32_t room = b.w - 2 * PAD - (saves ? save_w + PAD : 0);
    int32_t name_w = room - (host ? host_w + PAD : 0);
    if (name_w >= text_w) {
        out->form = YONDER_OFFER_LINE;
        // Half each, unless that leaves either under its least.
        if (host && name_w > (room - PAD) / 2)
            name_w = (room - PAD) / 2 > text_w ? (room - PAD) / 2 : text_w;
        int32_t text_y = b.y + (b.h - row) / 2;
        out->name = (os64_gui_rect_t){b.x + PAD, text_y, name_w, row};
        if (host)
            out->host = (os64_gui_rect_t){b.x + PAD + name_w + PAD, text_y, room - name_w - PAD, row};
        if (saves)
            out->save = (os64_gui_rect_t){b.x + b.w - PAD - save_w, y, save_w, h};
    } else if (saves && !host && b.w >= save_w) {
        out->form = YONDER_OFFER_BUTTON;
        out->save = (os64_gui_rect_t){b.x + (b.w - save_w) / 2, y, save_w, h};
    }
}

void yonder_offer_kind(const char *type, char *out, size_t cap)
{
    static const struct { const char *type, *kind; } kinds[] = {
        {"application/pdf", "PDF document"},
        {"application/zip", "ZIP archive"},
        {"application/x-zip-compressed", "ZIP archive"},
        {"application/gzip", "GZIP archive"},
        {"application/x-gzip", "GZIP archive"},
        {"application/x-tar", "TAR archive"},
        {"application/x-7z-compressed", "7-Zip archive"},
        {"application/vnd.rar", "RAR archive"},
        {"application/x-rar-compressed", "RAR archive"},
        {"application/epub+zip", "EPUB book"},
        {"application/rtf", "RTF document"},
        {"application/msword", "Word document"},
        {"application/vnd.openxmlformats-officedocument.wordprocessingml.document", "Word document"},
        {"application/vnd.ms-excel", "Excel spreadsheet"},
        {"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "Excel spreadsheet"},
        {"application/vnd.ms-powerpoint", "PowerPoint slides"},
        {"application/vnd.openxmlformats-officedocument.presentationml.presentation", "PowerPoint slides"},
        {"text/html", "Web page"},
        {"application/xhtml+xml", "Web page"},
        {"text/plain", "Text file"},
        {"text/csv", "CSV file"},
        {"application/octet-stream", "File"},
    };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
        if (os64_streq(type, kinds[i].type)) {
            os64_strcopy(out, cap, kinds[i].kind);
            return;
        }
    static const struct { const char *family, *kind; } families[] = {
        {"audio/", "Sound"}, {"video/", "Video"}, {"image/", "Picture"}, {"font/", "Font"},
    };
    for (size_t i = 0; i < sizeof(families) / sizeof(families[0]); i++) {
        size_t n = os64_strlen(families[i].family);
        if (os64_strlen(type) > n && os64_memcmp(type, families[i].family, n) == 0) {
            os64_strcopy(out, cap, families[i].kind);
            return;
        }
    }
    // A server's own word for it, its odd bytes left out of a line a person
    // reads.
    char plain[80];
    size_t n = 0;
    for (const char *s = type; *s != '\0' && n + 1 < sizeof(plain); s++)
        plain[n++] = *s > 0x20 && *s < 0x7f ? *s : '_';
    plain[n] = '\0';
    if (n > 0)
        os64_snprintf(out, cap, "File (%s)", plain);
    else
        os64_strcopy(out, cap, "File");
}

// `out` as the first `head` bytes of `text`, "..." and its last from
// `tail` on, both snapped to whole characters; its width, or -1.
static int32_t cut_at(const char *text, size_t len, size_t head, size_t tail,
                      int32_t (*wide)(void *ctx, const char *s, size_t len), void *ctx, char *out)
{
    head = os64_ui_text_snap(text, len, head, false);
    tail = os64_ui_text_snap(text, len, tail, true);
    os64_memcpy(out, text, head);
    os64_memcpy(out + head, "...", 3);
    os64_memcpy(out + head + 3, text + tail, len - tail);
    out[head + 3 + len - tail] = '\0';
    return wide(ctx, out, head + 3 + len - tail);
}

void yonder_offer_cut(const char *text, size_t keep, int32_t room, int32_t (*wide)(void *ctx, const char *s, size_t len),
                      void *ctx, char *out, size_t cap)
{
    size_t len = os64_strlen(text);
    out[0] = '\0';
    int32_t all = wide(ctx, text, len);
    if (all < 0 || cap < 4)
        return;
    if (all <= room && len < cap) {
        os64_memcpy(out, text, len + 1);
        return;
    }
    // Widths grow with the bytes, so halving finds the most that fits: of
    // the end alone, or of the start with `keep` bytes of the end.
    bool end = keep == YONDER_OFFER_CUT_START;
    size_t most = cap - 4 < len ? cap - 4 : len;
    if (!end && keep > most)
        keep = most;
    size_t lo = 0, hi = end ? most : most - keep, best = 0;
    bool fits = false;
    while (lo <= hi) {
        size_t mid = lo + (hi - lo) / 2;
        int32_t w = cut_at(text, len, end ? 0 : mid, len - (end ? mid : keep), wide, ctx, out);
        if (w >= 0 && w <= room) {
            fits = true;
            best = mid;
            lo = mid + 1;
        } else if (mid == 0) {
            break;
        } else {
            hi = mid - 1;
        }
    }
    if (fits)
        (void)cut_at(text, len, end ? 0 : best, len - (end ? best : keep), wide, ctx, out);
    else if (!end && keep > 0)
        yonder_offer_cut(text, 0, room, wide, ctx, out, cap);
    else
        out[0] = '\0';
}

// ── Painting ────────────────────────────────────────────────────────────

static int32_t text_wide(void *ctx, const char *s, size_t len)
{
    int32_t w = 0;
    return os64_ui_text_measure(ctx, OS64_UI_FONT_APP, s, len, &w) == OS64_FONT_OK ? w : -1;
}

// The Save button's width in the window's face, 0 for a line without one or
// a face that cannot say.
static int32_t save_width(os64_ui_t *ui, const yonder_offer_says_t *says)
{
    int32_t w = 0;
    if (!says->saves ||
        os64_ui_button_width(ui, OS64_UI_FONT_APP, SAVE_TEXT, sizeof(SAVE_TEXT) - 1, &w) != OS64_FONT_OK)
        return 0;
    return w + 2 * PAD;
}

// The least width that says whose file it is: the whole host, or a long
// one's end. 0 for a line that names none; for a face that cannot measure
// it, more than any box has.
static int32_t host_width(os64_ui_t *ui, const yonder_offer_says_t *says)
{
    size_t len = os64_strlen(says->host);
    if (len == 0)
        return 0;
    char least[3 + HOST_END + 1];
    const char *shown = says->host;
    if (len >= sizeof(least)) {
        os64_snprintf(least, sizeof(least), "...%s", says->host + len - HOST_END);
        shown = least;
    }
    int32_t lead = text_wide(ui, FROM_TEXT, sizeof(FROM_TEXT) - 1), wide = text_wide(ui, shown, os64_strlen(shown));
    return lead > 0 && wide > 0 ? lead + wide : 1 << 24;
}

yonder_offer_form_t yonder_offer_form(os64_ui_t *ui, const yonder_offer_says_t *says, int32_t w, int32_t h)
{
    yonder_offer_parts_t parts;
    yonder_offer_parts((os64_gui_rect_t){0, 0, w, h}, os64_ui_font_row_height(ui, OS64_UI_FONT_APP),
                       save_width(ui, says), host_width(ui, says), &parts);
    return parts.form;
}

// A name's end that is kept when it is cut: its extension, which says what
// the file is, when it has a short one.
static size_t name_keep(const char *name)
{
    size_t len = os64_strlen(name);
    for (size_t n = 1; n <= 12 && n < len; n++)
        if (name[len - n] == '.')
            return n;
    return 0;
}

// The texts are cut again only when the box or the face's row moved since
// they were (`fit_w` and its fellows): a measure lays text out, which no
// paint of an unmoved line repeats.
void yonder_offer_fit(yonder_offer_t *o, yonder_offer_parts_t *parts)
{
    os64_ui_widget_t *w = &o->w;
    int32_t row = os64_ui_font_row_height(w->ui, OS64_UI_FONT_APP);
    bool moved = o->fit_row != row || o->fit_w != w->bounds.w || o->fit_h != w->bounds.h;
    if (moved) {
        o->save_w = save_width(w->ui, &o->says);
        o->host_w = host_width(w->ui, &o->says);
    }
    yonder_offer_parts(w->bounds, row, o->save_w, o->host_w, parts);
    if (!moved)
        return;
    o->fit_row = row;
    o->fit_w = w->bounds.w;
    o->fit_h = w->bounds.h;
    char whole[sizeof(o->name_fit)];
    os64_snprintf(whole, sizeof(whole), "%s  (%s)", o->says.name, o->says.about);
    if (parts->form == YONDER_OFFER_LINE && text_wide(w->ui, whole, os64_strlen(whole)) <= parts->name.w)
        os64_strcopy(o->name_fit, sizeof(o->name_fit), whole);
    else
        yonder_offer_cut(o->says.name, name_keep(o->says.name), parts->name.w, text_wide, w->ui, o->name_fit,
                         sizeof(o->name_fit));
    yonder_offer_cut(o->says.about, 0, parts->about.w, text_wide, w->ui, o->about_fit, sizeof(o->about_fit));
    // A host is read from its end: the start of a long one is where another
    // site's name would be written.
    int32_t lead = text_wide(w->ui, FROM_TEXT, sizeof(FROM_TEXT) - 1);
    os64_strcopy(o->host_fit, sizeof(o->host_fit), FROM_TEXT);
    yonder_offer_cut(o->says.host, YONDER_OFFER_CUT_START, parts->host.w - lead, text_wide, w->ui,
                     o->host_fit + sizeof(FROM_TEXT) - 1, sizeof(o->host_fit) - sizeof(FROM_TEXT) + 1);
}

// One text in its part, from a retained run: centred in the panel, from
// the left in one line. A layout refused leaves it out of this paint.
static void text_paint(yonder_offer_t *o, void **slot, os64_gui_surface_t *s, os64_gui_rect_t r, bool centre,
                       const char *text, uint32_t ink, uint32_t paper)
{
    if (r.w <= 0 || text[0] == '\0')
        return;
    int32_t wide = 0;
    size_t len = os64_strlen(text);
    if (os64_ui_run_width(o->w.ui, slot, OS64_UI_FONT_APP, text, len, &wide) != OS64_FONT_OK)
        return;
    int32_t x = centre && wide < r.w ? r.x + (r.w - wide) / 2 : r.x;
    int32_t y = r.y + (r.h - o->fit_row) / 2;
    os64_ui_draw_run(o->w.ui, *slot, OS64_UI_FONT_APP, s, r, x, y, text, len, ink, paper);
}

static void offer_paint(os64_ui_widget_t *w, os64_draw_ctx_t *ctx, const os64_ui_theme_t *t)
{
    yonder_offer_t *o = (yonder_offer_t *)w;
    if (w->bounds.w <= 0 || w->bounds.h <= 0 || w->ui == NULL)
        return;
    yonder_offer_parts_t parts;
    yonder_offer_fit(o, &parts);
    os64_gui_surface_t *s = &ctx->surf;
    os64_draw_fill_rect(s, w->bounds, t->panel_bg);
    os64_draw_rect(s, w->bounds, t->panel_border);
    bool centre = parts.form == YONDER_OFFER_PANEL;
    text_paint(o, &o->name_run, s, parts.name, centre, o->name_fit, t->label_fg, t->panel_bg);
    text_paint(o, &o->about_run, s, parts.about, centre, o->about_fit, t->label_fg, t->panel_bg);
    text_paint(o, &o->host_run, s, parts.host, centre, o->host_fit, t->label_fg, t->panel_bg);
    if (parts.save.w > 0) {
        // The stock button's furniture, worn by a part of this widget.
        os64_ui_widget_t button = {.bounds = parts.save, .pressed = o->held && o->over, .focused = w->focused,
                                   .ui = w->ui};
        os64_ui_button_face(&button, ctx, t);
        text_paint(o, &o->save_run, s, parts.save, true, SAVE_TEXT, t->button_fg,
                   button.pressed ? t->button_face_pressed : t->button_face);
    }
}

// ── Interaction ─────────────────────────────────────────────────────────

static bool on_save(yonder_offer_t *o, int32_t x, int32_t y)
{
    yonder_offer_parts_t parts;
    yonder_offer_fit(o, &parts);
    os64_gui_rect_t r = parts.save;
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static bool offer_event(os64_ui_widget_t *w, os64_ui_t *ui, const os64_gui_event_t *ev)
{
    yonder_offer_t *o = (yonder_offer_t *)w;
    switch (ev->type) {
    case OS64_GUI_EVENT_MOUSE_BUTTON_DOWN:
        if (ev->mouse.button == OS64_GUI_MOUSE_LEFT && o->says.saves && on_save(o, ev->mouse.x, ev->mouse.y)) {
            o->held = o->over = true;
            os64_ui_set_focus(ui, w);
            os64_ui_mark_dirty(ui, w);
        }
        // Any other press on it is on nothing of the page's.
        return true;
    case OS64_GUI_EVENT_MOUSE_MOVE: {
        if (!o->held)
            return false;
        bool over = on_save(o, ev->mouse.x, ev->mouse.y);
        if (over != o->over) {
            o->over = over;
            os64_ui_mark_dirty(ui, w);
        }
        return true;
    }
    case OS64_GUI_EVENT_MOUSE_BUTTON_UP:
        if (ev->mouse.button == OS64_GUI_MOUSE_LEFT && o->held) {
            bool act = on_save(o, ev->mouse.x, ev->mouse.y);
            o->held = o->over = false;
            os64_ui_mark_dirty(ui, w);
            if (act)
                o->save(o, o->user);
        }
        return true;
    case OS64_GUI_EVENT_MOUSE_WHEEL:
        return o->pass != NULL && o->pass(ev, o->user);
    case OS64_GUI_EVENT_KEY_DOWN:
        if (ev->key.modifiers & (OS64_GUI_MOD_CTRL | OS64_GUI_MOD_ALT))
            return false;
        if (o->says.saves && (ev->key.ascii == ' ' || ev->key.ascii == '\r' || ev->key.ascii == '\n')) {
            o->save(o, o->user);
            return true;
        }
        return false;
    default:
        return false;
    }
}

static void offer_cancel(os64_ui_widget_t *w)
{
    yonder_offer_t *o = (yonder_offer_t *)w;
    o->held = o->over = false;
}

static void offer_destroy(os64_ui_widget_t *w)
{
    yonder_offer_release((yonder_offer_t *)w);
}

const os64_ui_class_t yonder_offer_class = {
    "file offer", offer_paint, offer_event, offer_cancel, NULL, NULL, NULL, offer_destroy, NULL, offer_destroy,
    false,
};

void yonder_offer(yonder_offer_t *o, void (*save)(yonder_offer_t *o, void *user),
                  bool (*pass)(const os64_gui_event_t *ev, void *user), void *user)
{
    os64_memset(o, 0, sizeof(*o));
    o->w.cls = &yonder_offer_class;
    o->save = save;
    o->pass = pass;
    o->user = user;
}

void yonder_offer_say(os64_ui_t *ui, yonder_offer_t *o, const yonder_offer_says_t *says)
{
    o->says = *says;
    o->w.focusable = says->saves;
    o->held = o->over = false;
    o->fit_row = 0;
    os64_ui_mark_dirty(ui, &o->w);
}

// The runs go, and with them the cut, which was measured in their face.
void yonder_offer_release(yonder_offer_t *o)
{
    void **runs[] = {&o->name_run, &o->about_run, &o->host_run, &o->save_run};
    for (size_t i = 0; i < sizeof(runs) / sizeof(runs[0]); i++) {
        os64_ui_run_release(*runs[i]);
        *runs[i] = NULL;
    }
    o->fit_row = 0;
}
