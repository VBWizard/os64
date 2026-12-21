/* A TEXT FIELD IN THE PAGE'S PAINT ORDER (FORMS_PAINT.md § 3): the field's
 * widget is painted by the page's walk at its box and pressed by the page's
 * hit. Each case reads pixels of a real render (view_paint) or the window's
 * state after its real event doors (window_event, the Modern Web's pointer),
 * not the page's word, under the Modern Web's input and the classic. The
 * page's paper is green, so whatever is not green was painted by something. */

static os64_draw_ctx_t fp_screen;

/* The page `html`, scripted, under the input `modern` names, with the real
 * builtin face lent to its controls (so a value draws ink), laid out in an
 * 800 by 600 view at the window's origin, its widgets placed. */
static void fp_begin(const char *html, bool modern)
{
    probe_borrow_font = true;
    os64_font_config_defaults(&s_fonts_conf);
    strcpy(s_fonts_conf.roles[OS64_FONT_CONFIG_WEB].face[0], "builtin");
    probe_modern_off = !modern;
    probe_page(html, true);
    probe_modern_off = false;
    script_turn();
    (void)lay_out_page(&g.page, 800, 600);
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
}

static void fp_end(void)
{
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(fp_screen.surf.pixels);
    fp_screen.surf.pixels = NULL;
    probe_drop();
    os64_font_set_release(s_controls_set);
    s_controls_set = NULL;
    s_controls_px = 0;
    memset(&s_fonts_conf, 0, sizeof(s_fonts_conf));
    probe_borrow_font = false;
}

/* The whole view painted the window's way, the page's walk alone: the
 * libui layer after it paints nothing of a ghost. */
static void fp_paint(void)
{
    g.ui.dirty = g.view.bounds;
    view_paint(&g.view, &fp_screen, NULL);
    g.ui.dirty = (os64_gui_rect_t){0, 0, 0, 0};
}

static uint32_t fp_px(int32_t x, int32_t y)
{
    return fp_screen.surf.pixels[(size_t)y * fp_screen.surf.pitch_px + (size_t)x] & 0x00ffffffu;
}

/* Whether `a` is within `tol` of `b` in each channel. */
static bool fp_near(uint32_t a, uint32_t b, int tol)
{
    for (int s = 0; s < 24; s += 8) {
        int d = (int)((a >> s) & 0xff) - (int)((b >> s) & 0xff);
        if (d < -tol || d > tol)
            return false;
    }
    return true;
}

/* Half of `a` over half of `b`, channel by channel. */
static uint32_t fp_half(uint32_t a, uint32_t b)
{
    uint32_t out = 0;
    for (int s = 0; s < 24; s += 8)
        out |= ((((a >> s) & 0xff) + ((b >> s) & 0xff)) / 2) << s;
    return out;
}

/* How many pixels of window rect (x, y, w, h) differ from its first. */
static int32_t fp_varied(int32_t x, int32_t y, int32_t w, int32_t h)
{
    uint32_t first = fp_px(x, y);
    int32_t n = 0;
    for (int32_t j = y; j < y + h; j++)
        for (int32_t i = x; i < x + w; i++)
            n += fp_px(i, j) != first;
    return n;
}

/* A button at window point (x, y), as the window hands it: the Modern
 * Web's through its pointer, whose allowed default replays it into the
 * window's dispatch; the classic through the window's event door. */
static void fp_button(bool down, int32_t x, int32_t y)
{
    uint8_t type = down ? OS64_GUI_EVENT_MOUSE_BUTTON_DOWN : OS64_GUI_EVENT_MOUSE_BUTTON_UP;
    if (g.modern && scripts_live()) {
        pointer_window(type, x, y, 0, down ? 1 : 0);
    } else {
        os64_gui_event_t ev = {.type = type};
        ev.mouse.x = x;
        ev.mouse.y = y;
        ev.mouse.button = OS64_GUI_MOUSE_LEFT;
        ev.mouse.buttons = down ? 1 : 0;
        window_event(NULL, &ev);
    }
    inputs_run();
}

static void fp_click(int32_t x, int32_t y)
{
    fp_button(true, x, y);
    fp_button(false, x, y);
}

static void fp_move(int32_t x, int32_t y, unsigned buttons)
{
    if (g.modern && scripts_live()) {
        pointer_move(x, y, buttons);
    } else {
        os64_gui_event_t ev = {.type = OS64_GUI_EVENT_MOUSE_MOVE};
        ev.mouse.x = x;
        ev.mouse.y = y;
        ev.mouse.buttons = buttons;
        window_event(NULL, &ev);
    }
    inputs_run();
}

static void fp_key(char ascii, uint8_t scancode)
{
    os64_gui_event_t ev = {.type = OS64_GUI_EVENT_KEY_DOWN, .key = {.ascii = ascii, .scancode = scancode}};
    window_event(NULL, &ev);
    inputs_run();
    ev.type = OS64_GUI_EVENT_KEY_UP;
    window_event(NULL, &ev);
    inputs_run();
}

/* Right arrow: the keyboard's VT100 burst, its ESC stamped with an
 * extended key's code (ui_text.c). */
static void fp_right(void)
{
    fp_key(0x1b, 0x4d);
    fp_key('[', 0x4d);
    fp_key('C', 0x4d);
}

static const char *fp_name(char *out, size_t cap, const char *what)
{
    snprintf(out, cap, "forms paint (%s): %s", g.modern ? "modern" : "classic", what);
    return out;
}

/* The page: fields at absolute places over a green page, each with what
 * fp1's rows lay over or round it. */
static const char kFormsPaintPage[] =
    "<!doctype html><style>body{margin:0;background:#0f0;font:13px sans-serif}"
    "input{position:absolute;box-sizing:border-box;width:200px;height:24px;margin:0}"
    "#a{left:20px;top:20px}"
    "#la{position:absolute;left:22px;top:22px;width:40px;height:20px;background:#f00;pointer-events:none}"
    "#b{left:20px;top:70px}"
    "#cb{position:absolute;left:10px;top:60px;width:220px;height:44px;background:rgba(0,0,255,.5)}"
    "#cx{position:absolute;left:20px;top:120px;width:100px;height:40px;overflow:hidden}"
    "#c{left:0;top:0}"
    "#h{left:20px;top:180px}"
    "#hb{position:absolute;left:120px;top:176px;width:120px;height:32px;background:#ff0}"
    "#op{position:absolute;left:300px;top:20px;width:220px;height:30px;opacity:.5}"
    "#o{left:0;top:0}"
    "#z{position:absolute;left:300px;top:70px;width:220px;height:30px;opacity:0}"
    "#zi{left:0;top:0}"
    "#r{position:absolute;left:300px;top:140px;width:220px;height:44px;transform:rotate(10deg)}"
    "#ri{left:10px;top:10px}"
    "#p{left:20px;top:240px}"
    "#tall{position:absolute;left:0;top:0;width:4px;height:3000px}"
    "</style><div id=tall></div>"
    "<input id=a value=AAAAAAAAAAAAAAAA><div id=la></div>"
    "<input id=b value=BBBBBBBBBBBBBBBB><div id=cb></div>"
    "<div id=cx><input id=c value=CCCCCCCCCCCCCCCCCCCCCCCC></div>"
    "<input id=h value=HHHH><div id=hb></div>"
    "<div id=op><input id=o value=O></div>"
    "<div id=z><input id=zi value=Z></div>"
    "<div id=r><input id=ri value=RRRR></div>"
    "<input id=p value=P>"
    "<script>document.getElementById('hb').addEventListener('mousedown',function(){this.textContent='hit'});"
    "document.getElementById('p').addEventListener('mousedown',function(e){e.preventDefault()})</script>";

static void fp_round(bool modern);
static void fp_no_allocation(bool modern);
static void fp_frame_round(bool modern);
static void fp_planes(void);
static void fp_damage(void);
static void forms_paint_cases(void)
{
    fp_round(true);
    fp_round(false);
    fp_no_allocation(true);
    fp_no_allocation(false);
    if (s_frames_switch) {
        uint64_t started_cycles = s_started_cycles;
        int64_t started_us = s_started_us, step_was = clock_step;
        frames_budget(false);
        fp_frame_round(true);
        fp_frame_round(false);
        s_started_cycles = started_cycles;
        s_started_us = started_us;
        clock_step = step_was;
    }
    fp_planes();
    fp_damage();
}

static void fp_round(bool modern)
{
    char name[160];
    fp_begin(kFormsPaintPage, modern);
    FormWidget *a = probe_field("a"), *b = probe_field("b"), *c = probe_field("c"), *h = probe_field("h"),
               *o = probe_field("o"), *zi = probe_field("zi"), *ri = probe_field("ri"), *p = probe_field("p");
    if (a == NULL || b == NULL || c == NULL || h == NULL || o == NULL || zi == NULL || ri == NULL || p == NULL) {
        check(false, fp_name(name, sizeof(name), "the page's fields have widgets"));
        fp_end();
        return;
    }

    /* 10. The ghost: libui's hit finds the view at the field, the widget
     * is not hidden though covered, and its bounds are its box. */
    check(os64_ui_widget_at(&g.ui, 120, 32) == &g.view && !a->w->hidden && !b->w->hidden &&
              a->w->bounds.x == 20 && a->w->bounds.y == 20 && a->w->bounds.w == 200,
          fp_name(name, sizeof(name), "a field is a ghost: libui's hit finds the view, the widget placed, covered or not"));

    fp_paint();
    uint32_t paper = fp_px(110, 190);     /* h's paper, right of its value and left of the box over it */

    /* 1. Inside the walk's clip (fp1 C): the field is cut at its box's
     * overflow edge, its value drawn left of it. */
    check(fp_px(150, 132) == 0x00ff00 && fp_px(70, 132) != 0x00ff00 && fp_varied(22, 122, 96, 20) > 10,
          fp_name(name, sizeof(name), "a field in an overflow: hidden box is cut at the box, its value drawn inside"));
    if (fp_px(150, 132) != 0x00ff00)
        printf("  past the cut: #%06x\n", (unsigned)fp_px(150, 132));

    /* 2. A later box paints after it (fp1 A), the field focused and typed
     * into: the label's red at the label, the typed text in the field. */
    fp_click(180, 32);
    bool focused = g.ui.focus == a->w;
    fp_key('x', 0x2d);
    fp_paint();
    size_t length = strlen(a->text);
    check(focused && length > 0 && a->text[length - 1] == 'x' && fp_px(40, 32) == 0xff0000,
          fp_name(name, sizeof(name), "a later label paints over a focused field typed into"));
    if (!focused || fp_px(40, 32) != 0xff0000)
        printf("  focused %d, at the label #%06x, text [%s]\n", (int)focused, (unsigned)fp_px(40, 32), a->text);

    /* 3. A translucent box over the field (fp1 B): its value's ink blended
     * under the box, not an empty well; and its selection under it. */
    check(fp_near(fp_px(14, 64), fp_half(0x00ff00, 0x0000ff), 3) && fp_varied(26, 76, 160, 12) > 10,
          fp_name(name, sizeof(name), "a translucent box over a field blends over its value's ink"));
    os64_ui_set_focus(&g.ui, b->w);
    b->u.field.anchor = 0;
    b->u.field.cursor = (uint32_t)strlen(b->text);
    b->u.field.selected = true;
    fp_paint();
    uint32_t want = fp_half(g.ui.theme.text_sel_bg & 0xffffff, 0x0000ff);
    int32_t blended = 0;
    for (int32_t y = 72; y < 92; y++)
        for (int32_t x = 22; x < 218; x++)
            blended += fp_near(fp_px(x, y), want, 4);
    check(blended > 20, fp_name(name, sizeof(name), "a translucent box over a field blends over its selection"));
    if (blended <= 20)
        printf("  selection blend #%06x found at %d pixels; at 100,82 #%06x\n", (unsigned)want, (int)blended,
               (unsigned)fp_px(100, 82));
    os64_ui_set_focus(&g.ui, &g.view);

    /* 6. An opacity group fades the field: its paper half over the green. */
    check(fp_near(fp_px(480, 40), fp_half(paper, 0x00ff00), 4),
          fp_name(name, sizeof(name), "a field in an opacity: .5 box fades with it"));
    if (!fp_near(fp_px(480, 40), fp_half(paper, 0x00ff00), 4))
        printf("  paper #%06x, faded #%06x\n", (unsigned)paper, (unsigned)fp_px(480, 40));
    /* At opacity: 0 nothing is painted, and a press still focuses it. */
    bool clear = fp_px(480, 82) == 0x00ff00;
    fp_click(480, 82);
    check(clear && g.ui.focus == zi->w,
          fp_name(name, sizeof(name), "a field at opacity: 0 is not painted, and a press focuses it"));

    /* 4. Press routing: through a label that takes no pointer to the
     * field; on a box over the field to the box; beside the box, the
     * field's. */
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(40, 32);
    check(g.ui.focus == a->w, fp_name(name, sizeof(name), "a press through a pointer-events: none label focuses the field"));
    fp_click(200, 190);
    check(g.ui.focus != h->w && (!modern || os64_streq(probe_text_of("hb"), "hit")),
          fp_name(name, sizeof(name), "a press on a box over a field is the box's"));
    fp_click(60, 190);
    check(g.ui.focus == h->w, fp_name(name, sizeof(name), "a press on the field's uncovered part focuses it"));
    if (modern) {
        /* A mousedown whose default the page prevented presses no field. */
        os64_ui_set_focus(&g.ui, &g.view);
        fp_click(60, 252);
        check(g.ui.focus != p->w, fp_name(name, sizeof(name), "a press whose default the page prevented focuses no field"));
    }

    /* 6. A drag from inside the field past its box selects to the edge;
     * libui's grab holds the moves. */
    os64_ui_set_focus(&g.ui, &g.view);
    fp_button(true, 100, 32);
    fp_move(160, 32, 1);
    fp_move(400, 32, 1);
    fp_button(false, 400, 32);
    check(g.ui.focus == a->w && a->u.field.selected && a->u.field.cursor == (uint32_t)strlen(a->text),
          fp_name(name, sizeof(name), "a drag out of a field selects to its end"));
    if (!(a->u.field.selected && a->u.field.cursor == (uint32_t)strlen(a->text)))
        printf("  selected %d anchor %u cursor %u of %zu\n", (int)a->u.field.selected,
               (unsigned)a->u.field.anchor, (unsigned)a->u.field.cursor, strlen(a->text));

    /* 11. A flat matrix: the field painted with its rotated box, and a
     * press at it focuses it. */
    check(fp_varied(300, 140, 240, 70) > 40, fp_name(name, sizeof(name), "a field in a rotated box is painted there"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(410, 172);
    check(g.ui.focus == ri->w, fp_name(name, sizeof(name), "a press on a field in a rotated box focuses it"));

    /* 7. The wheel over a field scrolls the page. */
    os64_gui_event_t wheel = {.type = OS64_GUI_EVENT_MOUSE_WHEEL};
    wheel.mouse.x = 120;
    wheel.mouse.y = 32;
    wheel.mouse.dy = 3;
    int32_t sy = g.sy;
    window_event(NULL, &wheel);
    inputs_run();
    check(g.sy != sy, fp_name(name, sizeof(name), "the wheel over a field scrolls the page"));

    /* 10. Tab from the view reaches the field, and a focused field
     * scrolled off the view keeps the focus. */
    scroll_to(0, 0);
    os64_ui_set_focus(&g.ui, &g.view);
    os64_gui_event_t tab = {.type = OS64_GUI_EVENT_KEY_DOWN, .key = {.ascii = '\t', .scancode = 0x0f}};
    window_event(NULL, &tab);
    inputs_run();
    bool tabbed = page_widget_node(g.ui.focus) != NULL;
    os64_ui_set_focus(&g.ui, a->w);
    scroll_to(0, 1000);
    forms_place();
    check(tabbed && g.ui.focus == a->w && !a->w->hidden,
          fp_name(name, sizeof(name), "Tab reaches a field, and a field scrolled off the view keeps the focus"));
    scroll_to(0, 0);
    fp_end();
}

/* 8. No allocation per paint: the field's own paint allocates nothing, and
 * the page's paint after an arrow key in the focused field allocates what
 * the same paint did before the key and no more (the page's walk makes
 * room for its group bounds at each paint, field or none). The key's
 * events are the page's, and its script engine allocates for them. */
static void fp_no_allocation(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input{position:absolute;left:20px;top:20px;width:200px;height:24px;margin:0}</style>"
             "<input id=a value=AAAAAAAAAAAAAAAA><div style=position:absolute;left:22px;top:22px;width:40px;"
             "height:20px;background:#f00;pointer-events:none></div>",
             modern);
    FormWidget *a = probe_field("a");
    if (a != NULL) {
        fp_click(180, 32);
        fp_right();
        fp_paint();
        size_t was = attempts;
        fp_paint();
        size_t base = attempts - was;
        fp_right();
        was = attempts;
        fp_paint();
        size_t keyed = attempts - was;
        was = attempts;
        os64_ui_paint_widget_at(&g.ui, a->w, &fp_screen.surf, a->w->bounds, g.view.bounds);
        check(g.ui.focus == a->w && keyed == base && attempts == was,
              fp_name(name, sizeof(name), "the paint after an arrow key in a focused field allocates nothing of its own"));
        if (keyed != base || attempts != was)
            printf("  the page's paint %zu before the key, %zu after; the field's %zu\n", base, keyed, attempts - was);
    } else {
        check(false, fp_name(name, sizeof(name), "the plain page's field has a widget"));
    }
    fp_end();
}

/* 5. The same in a frame: a label over the frame's field and a box over
 * its right part, and a full-width field along its top under the thumb of
 * its bar. The frame's content box is 200 by 100 at 104,54. */
#define FP_FRAME_CHILD "<style>html,body{margin:0;background:#0f0}" \
    "input{position:absolute;left:10px;top:40px;width:150px;height:24px;box-sizing:border-box;margin:0}" \
    "#l{position:absolute;left:12px;top:42px;width:30px;height:20px;background:#f00;pointer-events:none}" \
    "#k{position:absolute;left:100px;top:36px;width:80px;height:32px;background:#ff0}" \
    "#w{top:0;left:0;width:100%}</style>" \
    "<input id=w value=WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW>" \
    "<input id=f value=FFFFFFFF><div id=l></div><div id=k></div><div style=height:600px></div>"

static void fp_frame_round(bool modern)
{
    char name[160];
    Page *a = fi_page("", "https://fixture.test/fp-child", FP_FRAME_CHILD, modern);
    if (a == NULL) {
        check(false, fp_name(name, sizeof(name), "a frame: laid out"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    const FormWidget *f = fi_widget(a, "f");
    if (f == NULL) {
        check(false, fp_name(name, sizeof(name), "a frame: its field has a widget"));
        frames_load_drop();
        return;
    }
    fp_screen = (os64_draw_ctx_t){0};
    fp_screen.surf.width = fp_screen.surf.pitch_px = 800;
    fp_screen.surf.height = 600;
    fp_screen.surf.pixels = os64_calloc(800u * 600u, sizeof(uint32_t));
    g.paint_cache = yonder_paint_cache_new(32u << 20);
    g.paint_scratch = yonder_scratch_new();
    fp_paint();
    check(fp_px(104 + 20, 54 + 50) == 0xff0000 && fp_px(104 + 140, 54 + 50) == 0xffff00 && fp_px(104 + 60, 54 + 50) != 0x00ff00,
          fp_name(name, sizeof(name), "a frame: its label and its box paint over its field"));
    /* The frame scrolls down, so its bar's thumb is at the top of its
     * right edge, over the full-width field: the thumb lies over it. */
    int32_t bar_x = 104 + 200 - BOX_BAR / 2;
    check(fp_px(bar_x, 54 + 2) == (BOX_BAR_THUMB & 0xffffffu) && fp_px(104 + 100, 54 + 2) != 0x00ff00,
          fp_name(name, sizeof(name), "a frame: its bar's thumb lies over a full-width field"));
    if (fp_px(bar_x, 54 + 2) != (BOX_BAR_THUMB & 0xffffffu))
        printf("  at the thumb #%06x, the thumb #%06x\n", (unsigned)fp_px(bar_x, 54 + 2),
               (unsigned)(BOX_BAR_THUMB & 0xffffffu));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(104 + 20, 54 + 50);
    check(g.ui.focus == f->w, fp_name(name, sizeof(name), "a frame: a press through its label focuses its field"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(104 + 140, 54 + 50);
    check(g.ui.focus != f->w, fp_name(name, sizeof(name), "a frame: a press on its box over the field is not the field's"));
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(fp_screen.surf.pixels);
    fp_screen.surf.pixels = NULL;
    frames_load_drop();
}

/* 9. Planes: a field after a video in page order, over its picture, is in
 * the layer of what lies over it, opaque, inside the edit's overlays, and
 * os64_ui_paint_after paints nothing of it; a field before the video is
 * under the picture. */
static void fp_planes(void)
{
    Video *v = &s_videos[0];
    plane_page("<!doctype html><style>body{margin:0;background:#123}"
               "#v{position:absolute;left:40px;top:40px;width:320px;height:180px}"
               "input{position:absolute;box-sizing:border-box;width:120px;height:24px;margin:0}"
               "#u{left:60px;top:150px}#f{left:60px;top:60px}</style>"
               "<input id=u value=under><video id=v></video><input id=f value=over>");
    os64_gui_plane_edit_t edits[OS64_GUI_PLANE_EDITS_MAX];
    forms_place();
    planes_prepare();
    os64_gui_rect_t d = plane_render();
    planes_judge(&d, 0, 1);
    planes_hole(&d, 1);
    os64_gui_rect_t all = d;
    uint32_t n = planes_edits(edits, &all, true, edit_clips, &nedit_clips);
    os64_gui_rect_t field = {g.view.bounds.x + 60, g.view.bounds.y + 60, 120, 24};
    bool opaque = true, covered = true;
    for (int32_t y = field.y; y < field.y + field.h; y++)
        for (int32_t x = field.x; x < field.x + field.w; x++) {
            opaque &= (plane_screen.surf.pixels[(size_t)y * 800 + x] >> 24) == 0xff;
            bool in = false;
            for (uint32_t k = 0; n == 1 && k < edits[0].noverlays && !in; k++)
                in = x >= edits[0].overlay[k].x && x < edits[0].overlay[k].x + edits[0].overlay[k].w &&
                     y >= edits[0].overlay[k].y && y < edits[0].overlay[k].y + edits[0].overlay[k].h;
            covered &= in;
        }
    check(v->place && n == 1 && opaque && covered,
          "forms paint, planes: a field over the picture is opaque in the layer, inside the overlays");
    /* What lies under the video's box is under the picture: the hole. */
    check(plane_screen.surf.pixels[(size_t)(g.view.bounds.y + 160) * 800 + g.view.bounds.x + 100] == 0,
          "forms paint, planes: a field before the video is under its picture");
    /* The toolkit's pass after the view holds nothing of a field. */
    uint32_t at = plane_screen.surf.pixels[(size_t)(field.y + 12) * 800 + field.x + 100];
    plane_screen.surf.pixels[(size_t)(field.y + 12) * 800 + field.x + 100] = 0x12345678u;
    os64_ui_paint_after(&g.ui, &g.view, field);
    check(plane_screen.surf.pixels[(size_t)(field.y + 12) * 800 + field.x + 100] == 0x12345678u,
          "forms paint, planes: the toolkit's pass after the view paints nothing of a field");
    plane_screen.surf.pixels[(size_t)(field.y + 12) * 800 + field.x + 100] = at;
    planes_release();
    plane_drop();
}

/* 12. --damage-check: typing into a field after its box's own scroll, the
 * parts painted agree with the whole view painted, the field included. */
static void fp_damage(void)
{
    damage_begin("<!doctype html><style>body{margin:0}#s{width:300px;height:100px;overflow:auto}"
                 "#t{height:400px}input{width:200px;margin-top:150px}</style>"
                 "<div id=s><div id=t><input id=in value=typed></div></div>");
    FormWidget *fw = probe_field("in");
    const flow_box_t *s = flow_box_for(g.page.tree, probe_id("s"));
    bool ok = fw != NULL && s != NULL;
    if (ok) {
        os64_gui_event_t wheel = {.type = OS64_GUI_EVENT_MOUSE_WHEEL};
        wheel.mouse.x = g.view.bounds.x + 100;
        wheel.mouse.y = g.view.bounds.y + 50;
        wheel.mouse.dy = 3;
        g.running = true;
        g.view.cls = &kViewClass;
        window_event(NULL, &wheel);
        (void)damage_step();
        os64_ui_set_focus(&g.ui, fw->w);
        os64_gui_event_t key = {.type = OS64_GUI_EVENT_KEY_DOWN, .key = {.ascii = 'q', .scancode = 0x10}};
        window_event(NULL, &key);
        forms_flush();
        DamageSaid said = damage_step();
        check(said.differed == 0 && strchr(fw->text, 'q') != NULL,
              "forms paint, damage check: typing after an inner scroll, the parts agree with the whole");
        if (said.differed != 0 || strchr(fw->text, 'q') == NULL)
            printf("  said %s, compared %lu, differed %lu, text [%s]\n", said.said, (unsigned long)said.compared,
                   (unsigned long)said.differed, fw->text);
    } else {
        check(false, "forms paint, damage check: the page's field and box");
    }
    damage_end();
}
