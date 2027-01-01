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
static void fp_focus(bool modern);
static void fp_box_bar(bool modern);
static void fp_no_allocation(bool modern);
static void fp_frame_round(bool modern);
static void fp_frame_focus(bool modern);
static void fp_placeholder(bool modern);
static void fp_placeholder_cut(bool modern);
static void fp_placeholder_blend(bool modern);
static void fp_placeholder_changes(bool modern);
static void fp_field_box(bool modern);
static void fp_ring_ink(bool modern);
static void fp_inks(bool modern);
static void fp_frame_placeholder(bool modern);
static void fp_planes(void);
static void fp_damage(void);
static void fp_frame_damage(const char *what, const char *before, const char *after);
static void forms_paint_cases(void)
{
    fp_round(true);
    fp_round(false);
    fp_focus(true);
    fp_focus(false);
    fp_box_bar(true);
    fp_box_bar(false);
    fp_no_allocation(true);
    fp_no_allocation(false);
    fp_placeholder(true);
    fp_placeholder(false);
    fp_placeholder_cut(true);
    fp_placeholder_blend(true);
    fp_placeholder_blend(false);
    fp_placeholder_changes(true);
    fp_placeholder_changes(false);
    fp_field_box(true);
    fp_field_box(false);
    fp_ring_ink(true);
    fp_ring_ink(false);
    fp_inks(true);
    fp_inks(false);
    if (s_frames_switch) {
        uint64_t started_cycles = s_started_cycles;
        int64_t started_us = s_started_us, step_was = clock_step;
        frames_budget(false);
        fp_frame_round(true);
        fp_frame_round(false);
        fp_frame_focus(true);
        fp_frame_focus(false);
        fp_frame_placeholder(true);
        fp_frame_placeholder(false);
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

/* Tab, as the window hands it. */
static void fp_tab(void)
{
    fp_key('\t', 0x0f);
}

/* Which fields take the focus (FORMS_PAINT.md § 4), as fp3's capture in
 * Chrome says: a field whose box is not drawn for its visibility, its own
 * or inherited, is out of Tab's order and refuses a script's focus(); one
 * covered, off the view, at `opacity: 0` or with `pointer-events: none`
 * takes both. */
static void fp_focus(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input{position:absolute;left:20px;width:200px;height:24px;margin:0}"
             "#b0{top:20px}#hid{top:60px;visibility:hidden}#inh{top:100px}#cov{top:140px}"
             "#cv{position:absolute;left:10px;top:130px;width:240px;height:44px;background:#f00}"
             "#op{position:absolute;left:0;top:180px;width:300px;height:30px;opacity:0}#op0{top:0}"
             "#pe{top:220px;pointer-events:none}#off{top:2000px}</style>"
             "<input id=b0><input id=hid><span style=visibility:hidden><input id=inh></span>"
             "<input id=cov><div id=cv></div><div id=op><input id=op0></div><input id=pe><input id=off>",
             modern);
    FormWidget *b0 = probe_field("b0"), *hid = probe_field("hid"), *inh = probe_field("inh"),
               *cov = probe_field("cov"), *op0 = probe_field("op0"), *pe = probe_field("pe"), *off = probe_field("off");
    if (b0 == NULL || hid == NULL || inh == NULL || cov == NULL || op0 == NULL || pe == NULL || off == NULL) {
        check(false, fp_name(name, sizeof(name), "the focus page's fields have widgets"));
        fp_end();
        return;
    }
    check(hid->w->hidden && inh->w->hidden && !cov->w->hidden && !op0->w->hidden && !pe->w->hidden && !off->w->hidden,
          fp_name(name, sizeof(name), "a field whose box is not visible is out of the focus; covered, off the view, "
                                      "opacity: 0 and pointer-events: none are in"));
    os64_ui_set_focus(&g.ui, b0->w);
    const os64_ui_widget_t *order[4];
    for (int i = 0; i < 4; i++) {
        fp_tab();
        order[i] = g.ui.focus;
    }
    check(order[0] == cov->w && order[1] == op0->w && order[2] == pe->w && order[3] == off->w,
          fp_name(name, sizeof(name), "Tab skips a field not visible, its own or inherited, and reaches the "
                                      "covered, the transparent, the one taking no pointer and the one off the view"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(120, 72);
    check(g.ui.focus != hid->w, fp_name(name, sizeof(name), "a press where a field is not visible does not focus it"));
    os64_ui_set_focus(&g.ui, hid->w);
    fp_key('x', 0x2d);
    check(g.ui.focus != hid->w && strchr(hid->text, 'x') == NULL,
          fp_name(name, sizeof(name), "a field not visible takes neither the focus nor keys"));
    if (modern) {
        static const char *const refused[] = {"hid", "inh"};
        static const char *const taken[] = {"cov", "op0", "pe", "off"};
        char code[160];
        for (int i = 0; i < 2; i++) {
            os64_ui_set_focus(&g.ui, &g.view);
            snprintf(code, sizeof(code), "document.getElementById('%s').focus()", refused[i]);
            (void)frames_js(code);
            inputs_run();
            check(g.ui.focus == &g.view, fp_name(name, sizeof(name), "a script's focus() of a field not visible is refused"));
        }
        for (int i = 0; i < 4; i++) {
            os64_ui_set_focus(&g.ui, &g.view);
            snprintf(code, sizeof(code), "document.getElementById('%s').focus()", taken[i]);
            (void)frames_js(code);
            inputs_run();
            check(g.ui.focus == probe_field(taken[i])->w,
                  fp_name(name, sizeof(name), "a script's focus() of a covered, transparent, pointerless or "
                                              "off-view field takes it"));
        }
    }
    fp_end();
}

/* A press on an inner scroller's bar is the bar's: the full-width field
 * under it is not focused, and one beside the bar is. The box's padding
 * box is 200 by 100 at 20,20, its bar down the right edge. */
static void fp_box_bar(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "#s{position:absolute;left:20px;top:20px;width:200px;height:100px;overflow:auto}"
             "input{display:block;width:100%;height:24px;box-sizing:border-box;margin:0}</style>"
             "<div id=s><input id=w value=WWWWWWWWWWWWWWWWWWWWWWWW><div style=height:600px></div></div>",
             modern);
    FormWidget *w = probe_field("w");
    if (w == NULL) {
        check(false, fp_name(name, sizeof(name), "the scroller's field has a widget"));
        fp_end();
        return;
    }
    fp_paint();
    int32_t bar_x = 20 + 200 - BOX_BAR / 2;
    check(fp_px(bar_x, 22) == (BOX_BAR_THUMB & 0xffffffu),
          fp_name(name, sizeof(name), "an inner box's thumb lies over its full-width field"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(bar_x, 22);
    check(g.ui.focus != w->w, fp_name(name, sizeof(name), "a press on an inner box's bar does not focus the field under it"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(60, 32);
    check(g.ui.focus == w->w, fp_name(name, sizeof(name), "a press on the field beside the bar focuses it"));
    fp_end();

    /* A bar's track cut by an ancestor's overflow: the scroller is 200 by
     * 160 at 20,20 and its parent shows its top 100, so its track runs down
     * the right edge to 180 and is drawn down to 120 alone. Field u lies in
     * the page at 150, under the part of the track that is cut away. */
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "#c{position:absolute;left:20px;top:20px;width:300px;height:100px;overflow:hidden}"
             "#s{width:200px;height:160px;overflow:auto}#t{height:600px}"
             "#u{position:absolute;left:20px;top:150px;width:300px;height:24px;margin:0;box-sizing:border-box}"
             "#a{display:block;width:100%;height:24px;margin:0;box-sizing:border-box}</style>"
             "<div id=c><div id=s><input id=a><div id=t></div></div></div><input id=u>",
             modern);
    FormWidget *a = probe_field("a"), *u = probe_field("u");
    if (a == NULL || u == NULL) {
        check(false, fp_name(name, sizeof(name), "the cut scroller's fields have widgets"));
        fp_end();
        return;
    }
    fp_paint();
    check(fp_px(bar_x, 22) == (BOX_BAR_THUMB & 0xffffffu) && fp_px(bar_x, 160) != (BOX_BAR_THUMB & 0xffffffu) &&
              fp_px(bar_x, 160) != (BOX_BAR_TRACK & 0xffffffu),
          fp_name(name, sizeof(name), "a cut scroller's bar is drawn where its parent shows it alone"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(bar_x, 160);
    check(g.ui.focus == u->w,
          fp_name(name, sizeof(name), "a press under the cut-away part of a bar's track focuses the field there"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(bar_x, 30);
    check(g.ui.focus != a->w && g.ui.focus != u->w,
          fp_name(name, sizeof(name), "a press on the drawn part of a cut scroller's bar focuses no field"));
    fp_end();
}

/* A paint that marks, standing in for a widget whose paint asks to be
 * painted again: os64_ui_paint_widget_at drops the mark. */
static uint32_t s_fp_marking_paints;
static void fp_marking_paint(os64_ui_widget_t *w, os64_draw_ctx_t *ctx, const os64_ui_theme_t *t)
{
    (void)ctx, (void)t;
    s_fp_marking_paints++;
    os64_ui_mark_dirty(w->ui, w);
}
static const os64_ui_class_t fp_marking = {.name = "fp-marking", .paint = fp_marking_paint};

/* libui's entry keeps its promise (os64/ui.h): the widget's bounds and ui
 * and the ui's damage are as they were, though the paint marked; and a
 * widget of no tree of this ui is not painted. `w` is one of the tree's. */
static void fp_entry_keeps(os64_ui_widget_t *w)
{
    char name[160];
    /* One small part owed, away from where the paint marks (its widget's
     * bounds in the sub-surface, at the window's corner). */
    g.ui.any_dirty = false, g.ui.damage_count = 0, g.ui.dirty = (os64_gui_rect_t){0, 0, 0, 0};
    os64_ui_mark_dirty(&g.ui, w);
    os64_gui_rect_t damage[OS64_UI_DAMAGE_MAX], bounds = w->bounds, dirty = g.ui.dirty;
    os64_memcpy(damage, g.ui.damage, sizeof(damage));
    uint32_t count = g.ui.damage_count;
    bool any = g.ui.any_dirty;
    const os64_ui_class_t *cls = w->cls;
    w->cls = &fp_marking;
    s_fp_marking_paints = 0;
    os64_ui_paint_widget_at(&g.ui, w, &fp_screen.surf, (os64_gui_rect_t){400, 300, 60, 20}, g.view.bounds);
    w->cls = cls;
    check(s_fp_marking_paints == 1 && w->ui == &g.ui && os64_memcmp(&w->bounds, &bounds, sizeof(bounds)) == 0 &&
              g.ui.any_dirty == any && g.ui.damage_count == count &&
              os64_memcmp(&g.ui.dirty, &dirty, sizeof(dirty)) == 0 &&
              os64_memcmp(g.ui.damage, damage, sizeof(damage)) == 0,
          fp_name(name, sizeof(name), "the entry puts back the widget and the damage a marking paint changed"));
    os64_ui_widget_t stray = {.cls = &fp_marking, .bounds = {0, 0, 60, 20}};
    s_fp_marking_paints = 0;
    os64_ui_paint_widget_at(&g.ui, &stray, &fp_screen.surf, (os64_gui_rect_t){400, 300, 60, 20}, g.view.bounds);
    check(s_fp_marking_paints == 0 && stray.ui == NULL,
          fp_name(name, sizeof(name), "the entry paints no widget outside the ui's tree"));
}

/* How many pixels of window rect (x, y, w, h) are within `tol` of `c`. */
static int32_t fp_count(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c, int tol)
{
    int32_t n = 0;
    for (int32_t j = y; j < y + h; j++)
        for (int32_t i = x; i < x + w; i++)
            n += fp_near(fp_px(i, j), c, tol);
    return n;
}

/* The pixels within `tol` of `c` inside field `fw`'s widget, its border
 * left out: where its text and its placeholder are drawn. */
static int32_t fp_ink_in(const FormWidget *fw, uint32_t c, int tol)
{
    os64_gui_rect_t r = fw->w->bounds;
    return fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, c, tol);
}
static int32_t fp_ink(const FormWidget *fw, uint32_t c) { return fp_ink_in(fw, c, 16); }

/* 9. The placeholder (FORMS_PAINT.md § 5, P2): an empty field draws its
 * `placeholder` in the user agent's grey, or in its ::placeholder's colour;
 * focused and empty, too; a typed key hides it and clearing the field shows
 * it again; a field with a value, and a type the attribute does not apply
 * to, draw none. A paint of an empty field whose placeholder was drawn
 * before allocates nothing. The red is rgb(200,0,0), which nothing else on
 * the page draws. */
#define FP_RED 0xc80000u
static void fp_placeholder(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input{position:absolute;left:20px;width:300px;height:30px;margin:0}"
             ".r::placeholder{color:rgb(200,0,0)}</style>"
             "<input id=a style=top:20px placeholder=WWWWWWWW>"
             "<input id=b class=r style=top:70px placeholder=WWWWWWWW>"
             "<input id=c class=r style=top:120px placeholder=WWWWWWWW value=x>"
             "<input id=d class=r type=date style=top:170px placeholder=WWWWWWWW>"
             "<textarea id=e class=r style=position:absolute;left:20px;top:220px;width:300px;height:30px;margin:0 "
             "placeholder=WWWW&#10;WWWW></textarea>",
             modern);
    FormWidget *a = probe_field("a"), *b = probe_field("b"), *c = probe_field("c"), *d = probe_field("d"),
               *e = probe_field("e");
    if (a == NULL || b == NULL || c == NULL || d == NULL || e == NULL) {
        check(false, fp_name(name, sizeof(name), "the placeholder page's fields have widgets"));
        fp_end();
        return;
    }
    fp_paint();
    int32_t grey = fp_ink(a, FLOW_PLACEHOLDER_GREY), red = fp_ink(b, FP_RED);
    check(grey > 10 && fp_ink(a, FP_RED) == 0,
          fp_name(name, sizeof(name), "an empty field draws its placeholder in the user agent's grey"));
    check(red > 10, fp_name(name, sizeof(name), "an empty field draws its placeholder in its ::placeholder's colour"));
    check(fp_ink(c, FP_RED) == 0, fp_name(name, sizeof(name), "a field with a value draws no placeholder"));
    check(fp_ink(d, FP_RED) == 0,
          fp_name(name, sizeof(name), "a date drawn as a text field draws no placeholder, as it takes none"));
    check(fp_ink(e, FP_RED) > 10 && strchr(e->placeholder, '\n') == NULL && strlen(e->placeholder) == 8,
          fp_name(name, sizeof(name), "a textarea draws its placeholder, its line break taken out"));
    if (grey <= 10 || red <= 10)
        printf("  grey ink %d, red ink %d\n", (int)grey, (int)red);
    os64_gui_rect_t br = b->w->bounds;
    fp_click(br.x + br.w - 20, br.y + br.h / 2);
    fp_paint();
    check(g.ui.focus == b->w && fp_ink(b, FP_RED) > 10,
          fp_name(name, sizeof(name), "a focused empty field draws its placeholder"));
    // The field's rect cleared to the page's green first, so the red
    // counted is what this paint drew.
    for (int32_t j = br.y; j < br.y + br.h; j++)
        for (int32_t i = br.x; i < br.x + br.w; i++)
            fp_screen.surf.pixels[(size_t)j * fp_screen.surf.pitch_px + (size_t)i] = 0x00ff00u;
    size_t was = attempts;
    os64_ui_paint_widget_at(&g.ui, b->w, &fp_screen.surf, b->w->bounds, g.view.bounds);
    check(attempts == was && fp_ink(b, FP_RED) > 10,
          fp_name(name, sizeof(name), "a paint of an empty field's placeholder draws it and allocates nothing"));
    fp_key('k', 0x25);
    fp_paint();
    check(strcmp(b->text, "k") == 0 && fp_ink(b, FP_RED) == 0,
          fp_name(name, sizeof(name), "a typed key hides the placeholder"));
    fp_key(0x08, 0x0e);
    fp_paint();
    check(b->text[0] == '\0' && fp_ink(b, FP_RED) > 10,
          fp_name(name, sizeof(name), "a field typed into and cleared draws its placeholder again"));
    fp_end();
}

/* Colour `c` laid at `alpha` of 255 over `paper`, os64_draw_blend's sum. */
static uint32_t fp_over(uint32_t c, uint32_t alpha, uint32_t paper)
{
    uint32_t out = 0;
    for (int s = 0; s < 24; s += 8) {
        uint32_t ink = (c >> s) & 0xff, under = (paper >> s) & 0xff;
        out |= ((ink * alpha + under * (255 - alpha) + 127) / 255) << s;
    }
    return out;
}

/* The script's turns and the rebuild after them, until the page's DOM is
 * shown, its widgets placed. */
static void fp_settle(void)
{
    for (int i = 0; i < 5; i++) {
        script_turn();
        script_rebuild();
    }
}

/* 10. The placeholder's edges (FORMS_PAINT.md § 5, P2). The text kept is
 * cut at 511 bytes at a character's start: a 2-byte character across the
 * cap goes whole, a 4-byte one cut after 1, 2 or 3 bytes goes whole, and
 * one that ends at the cap is kept; an attribute of line breaks alone is
 * no placeholder. */
#define FP_CUTS 7
static void fp_placeholder_cut(bool modern)
{
    static const struct {
        int32_t as;
        const char *tail;
        size_t kept;
    } kCuts[FP_CUTS] = {
        {510, "\xc3\xa9", 510},              // a 2-byte character across the cap
        {509, "\xc3\xa9", 511},              // a 2-byte character ending at it
        {510, "\xf0\x9f\x98\x80", 510},      // a 4-byte character cut after 1 byte
        {509, "\xf0\x9f\x98\x80", 509},      // after 2
        {508, "\xf0\x9f\x98\x80", 508},      // after 3
        {507, "\xf0\x9f\x98\x80", 511},      // ending at the cap
        {0, "&#10;&#13;&#10;", 0},           // line breaks alone
    };
    char name[160];
    size_t cap = 2048 + FP_CUTS * 700;
    char *html = os64_malloc(cap), *at = html;
    at += snprintf(at, cap, "<!doctype html><style>body{margin:0;background:#0f0}"
                            "input{position:absolute;left:20px;width:300px;height:24px;margin:0}"
                            ".r::placeholder{color:rgb(200,0,0)}</style>");
    for (int k = 0; k < FP_CUTS; k++) {
        at += snprintf(at, cap - (size_t)(at - html), "<input id=c%d class=r style=top:%dpx placeholder=\"", k,
                       10 + 40 * k);
        for (int32_t i = 0; i < kCuts[k].as; i++)
            *at++ = 'a';
        at += snprintf(at, cap - (size_t)(at - html), "%s\">", kCuts[k].tail);
    }
    fp_begin(html, modern);
    os64_free(html);
    fp_paint();
    for (int k = 0; k < FP_CUTS; k++) {
        char id[16];
        snprintf(id, sizeof(id), "c%d", k);
        FormWidget *fw = probe_field(id);
        bool ok = fw != NULL && fw->placeholder_len == kCuts[k].kept && strlen(fw->placeholder) == kCuts[k].kept;
        if (ok && kCuts[k].kept > (size_t)kCuts[k].as)
            ok = strcmp(fw->placeholder + kCuts[k].as, kCuts[k].tail) == 0;
        if (ok && kCuts[k].kept == 0)
            ok = fw->u.field.placeholder == NULL && fp_ink(fw, FP_RED) == 0;
        char what[100];
        snprintf(what, sizeof(what), "the placeholder kept: %s",
                 k == 0   ? "a 2-byte character across the cap is left out"
                 : k == 1 ? "a 2-byte character ending at the cap is kept"
                 : k == 2 ? "a 4-byte character cut after 1 byte is left out"
                 : k == 3 ? "a 4-byte character cut after 2 bytes is left out"
                 : k == 4 ? "a 4-byte character cut after 3 bytes is left out"
                 : k == 5 ? "a 4-byte character ending at the cap is kept"
                          : "an attribute of line breaks alone shows none");
        check(ok, fp_name(name, sizeof(name), what));
        if (!ok)
            printf("  %s: kept %zu, wanted %zu\n", id, fw != NULL ? fw->placeholder_len : (size_t)0,
                   kCuts[k].kept);
    }
    fp_end();
}

/* 11. A colour that is not opaque is laid over the pixels the page painted
 * under it (FORMS_PAINT.md § 6): the field's computed background, which
 * for a disabled field is the chapter's translucent grey over the page's
 * green, and for a readonly one the enabled field's white. A password
 * field draws its placeholder while empty and none once typed into. The
 * red is rgba(200,0,0,.5). */
static void fp_placeholder_blend(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input{position:absolute;left:20px;width:300px;height:30px;margin:0}"
             ".t::placeholder{color:rgba(200,0,0,.5)}.r::placeholder{color:rgb(200,0,0)}</style>"
             "<input id=en class=t style=top:20px placeholder=WWWWWWWW>"
             "<input id=dis class=t style=top:70px placeholder=WWWWWWWW disabled>"
             "<input id=ro class=t style=top:120px placeholder=WWWWWWWW readonly>"
             "<input id=pw class=r type=password style=top:170px placeholder=WWWWWWWW>",
             modern);
    FormWidget *en = probe_field("en"), *dis = probe_field("dis"), *ro = probe_field("ro"), *pw = probe_field("pw");
    const flow_box_t *box = flow_box_for(g.page.tree, probe_id("en"));
    if (en == NULL || dis == NULL || ro == NULL || pw == NULL || box == NULL) {
        check(false, fp_name(name, sizeof(name), "the translucent placeholder page's fields have widgets"));
        fp_end();
        return;
    }
    fp_paint();
    uint32_t alpha = flow_alpha(box->style->placeholder_color);
    /* The paper, read where no placeholder reaches: the field's right end. */
    os64_gui_rect_t dr = dis->w->bounds;
    uint32_t white = fp_px(en->w->bounds.x + en->w->bounds.w - 8, en->w->bounds.y + en->w->bounds.h / 2);
    uint32_t grey = fp_px(dr.x + dr.w - 8, dr.y + dr.h / 2);
    check(white == 0xffffffu && fp_near(grey, fp_over(0xefefefu, 77, 0x00ff00u), 1),
          fp_name(name, sizeof(name), "the paper under the placeholders is the field's computed background"));
    uint32_t over_field = fp_over(FP_RED, alpha, white);
    uint32_t over_disabled = fp_over(FP_RED, alpha, grey);
    os64_gui_rect_t r = en->w->bounds;
    int32_t en_right = fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, over_field, 1);
    int32_t en_wrong = fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, over_disabled, 8);
    check(alpha > 100 && alpha < 160 && en_right > 10 && en_wrong == 0,
          fp_name(name, sizeof(name), "a translucent placeholder is laid over an enabled field's background"));
    r = dis->w->bounds;
    int32_t dis_right = fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, over_disabled, 1);
    int32_t dis_wrong = fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, over_field, 8);
    check(dis_right > 10 && dis_wrong == 0,
          fp_name(name, sizeof(name), "a translucent placeholder is laid over a disabled field's background"));
    r = ro->w->bounds;
    int32_t ro_right = fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, over_field, 1);
    int32_t ro_wrong = fp_count(r.x + 4, r.y + 4, r.w - 8, r.h - 8, over_disabled, 8);
    check(ro_right > 10 && ro_wrong == 0,
          fp_name(name, sizeof(name), "a translucent placeholder is laid over a readonly field's background"));
    if (en_right <= 10 || en_wrong != 0 || dis_right <= 10 || dis_wrong != 0 || ro_right <= 10 || ro_wrong != 0)
        printf("  alpha %u, over the field %06x: %d (%d of the other); over disabled %06x: %d (%d); readonly %d (%d)\n",
               (unsigned)alpha, (unsigned)over_field, (int)en_right, (int)en_wrong, (unsigned)over_disabled,
               (int)dis_right, (int)dis_wrong, (int)ro_right, (int)ro_wrong);
    check(fp_ink(pw, FP_RED) > 10, fp_name(name, sizeof(name), "an empty password field draws its placeholder"));
    /* A field that paints its own box takes the colour handed to its widget,
     * not the painter's ink: the element's own, at its alpha, over the
     * background the widget fills, a disabled one's the theme's. */
    os64_ui_textfield_bare(&g.ui, &en->u.field, false, 0, 0, 0, 0);
    os64_ui_textfield_bare(&g.ui, &dis->u.field, false, 0, 0, 0, 0);
    fp_paint();
    uint32_t own = g.ui.theme.field_bg & 0xffffffu, own_disabled = g.ui.theme.disabled_bg & 0xffffffu;
    en_right = fp_ink_in(en, fp_over(FP_RED, alpha, own), 1);
    dis_right = fp_ink_in(dis, fp_over(FP_RED, alpha, own_disabled), 1);
    check(en_right > 10 && fp_ink_in(en, own, 0) > 1000,
          fp_name(name, sizeof(name), "a field painting its own box lays its placeholder over its own background"));
    check(own != own_disabled && dis_right > 10 && fp_ink_in(dis, own_disabled, 0) > 1000,
          fp_name(name, sizeof(name), "and a disabled one over the theme's disabled background"));
    os64_gui_rect_t pr = pw->w->bounds;
    fp_click(pr.x + pr.w - 20, pr.y + pr.h / 2);
    fp_key('k', 0x25);
    fp_paint();
    check(pw->u.field.len == 1 && fp_ink(pw, FP_RED) == 0,
          fp_name(name, sizeof(name), "a password field typed into draws no placeholder"));
    fp_end();
}

/* 12. A placeholder a script changes after load is the one drawn, and one
 * it removes is drawn no more; a class that changes the ::placeholder's
 * colour alone is drawn in the new colour, the restyle kept in the shown
 * tree with no layout. The blue is rgb(0,0,200). */
#define FP_BLUE 0x0000c8u
static void fp_placeholder_changes(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input{position:absolute;left:20px;width:300px;height:30px;margin:0}"
             ".r::placeholder{color:rgb(200,0,0)}.b::placeholder{color:rgb(0,0,200)}</style>"
             "<input id=s class=r style=top:20px placeholder=WWWW>"
             "<input id=k class=r style=top:70px placeholder=WWWWWWWW>"
             "<script>var s=document.getElementById('s');"
             "s.addEventListener('focus',function(){s.setAttribute('placeholder','MMMMMMMMMMMM')});"
             "s.addEventListener('blur',function(){s.removeAttribute('placeholder')});</script>",
             modern);
    FormWidget *s = probe_field("s"), *k = probe_field("k");
    if (s == NULL || k == NULL) {
        check(false, fp_name(name, sizeof(name), "the changing placeholder page's fields have widgets"));
        fp_end();
        return;
    }
    fp_paint();
    int32_t before = fp_ink(s, FP_RED);
    os64_gui_rect_t sr = s->w->bounds;
    fp_click(sr.x + sr.w - 20, sr.y + sr.h / 2);
    fp_settle();
    fp_paint();
    int32_t changed = fp_ink(s, FP_RED);
    check(strcmp(s->placeholder, "MMMMMMMMMMMM") == 0 && changed > before && before > 10,
          fp_name(name, sizeof(name), "a placeholder a script changes after load is the one drawn"));
    fp_click(700, 500);
    fp_settle();
    fp_paint();
    check(s->placeholder_len == 0 && s->u.field.placeholder == NULL && fp_ink(s, FP_RED) == 0,
          fp_name(name, sizeof(name), "a placeholder a script removes is drawn no more"));
    if (changed <= before || s->placeholder_len != 0)
        printf("  red ink %d before, %d changed; kept [%s]\n", (int)before, (int)changed, s->placeholder);

    // The class set as a script's classList sets it, on the DOM. The
    // restyle is kept in the shown tree and writes paint alone, and no box
    // moves (s_ticks_moved counts a kept restyle that moved one). Not
    // s_cost.layouts: a kept restyle runs through lay_out_page, which counts it.
    uint64_t moved = s_ticks_moved;
    os64_html_set_attr(g.page.way.doc, probe_id("k"), "class", "b", 1);
    g.ui.any_dirty = false;
    script_rebuild();
    os64_gui_rect_t kr = k->w->bounds, met;
    bool marked = false;
    for (uint32_t i = 0; g.ui.any_dirty && i < g.ui.damage_count && !marked; i++)
        marked = os64_rect_intersect(g.ui.damage[i], kr, &met);
    bool kept = s_change.kept && s_change.kept_kind == FLOW_RESTYLE_PAINT && s_ticks_moved == moved;
    fp_paint();
    check(marked && kept && fp_ink(k, FP_BLUE) > 10 && fp_ink(k, FP_RED) == 0,
          fp_name(name, sizeof(name),
                  "a class changing the ::placeholder colour alone repaints the field, its restyle kept with no layout"));
    if (!marked || !kept)
        printf("  marked %d, kept %d (kind %d), boxes moved %lu\n", (int)marked, (int)s_change.kept,
               (int)s_change.kept_kind, (unsigned long)(s_ticks_moved - moved));
    fp_end();
}

/* 9 in a frame: the frame's field draws its placeholder in its document's
 * ::placeholder colour. The frame's content box is 200 by 100 at 104,54. */
static void fp_frame_placeholder(bool modern)
{
    char name[160];
    Page *a = fi_page("", "https://fixture.test/fp-ph",
                      "<style>html,body{margin:0;background:#0f0}"
                      "input{position:absolute;left:10px;top:10px;width:150px;height:30px;margin:0}"
                      "input::placeholder{color:rgb(200,0,0)}</style><input id=f placeholder=WWWWWW>",
                      modern);
    const FormWidget *f = a != NULL ? fi_widget(a, "f") : NULL;
    if (f == NULL) {
        check(false, fp_name(name, sizeof(name), "a frame's placeholder: its field has a widget"));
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
    fp_paint();
    check(fp_ink(f, FP_RED) > 10 && fp_count(104, 54, 200, 100, FP_RED, 16) == fp_ink(f, FP_RED),
          fp_name(name, sizeof(name), "a frame's empty field draws its placeholder in its ::placeholder colour"));
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(fp_screen.surf.pixels);
    fp_screen.surf.pixels = NULL;
    frames_load_drop();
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
        fp_entry_keeps(a->w);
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
    const FormWidget *wide = fi_widget(a, "w");
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(bar_x, 54 + 2);
    check(wide != NULL && g.ui.focus != wide->w,
          fp_name(name, sizeof(name), "a frame: a press on its bar does not focus the full-width field under it"));
    os64_ui_set_focus(&g.ui, &g.view);
    fp_click(104 + 100, 54 + 12);
    check(wide != NULL && g.ui.focus == wide->w,
          fp_name(name, sizeof(name), "a frame: a press on the full-width field beside its bar focuses it"));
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

/* Which fields of a frame take the focus, fp_focus's rule down the frames:
 * the frame's own field not visible is out of Tab's order and refuses a
 * script's focus(), its field below its view takes both, and a frame whose
 * box is not visible has every field out (its climb is not taken). */
static void fp_frame_focus(bool modern)
{
    char name[160];
    fake_answer(NULL, "https://fixture.test/fp-hidden", 200, FI_HTML_TYPE, "<input id=g>");
    Page *a = fi_page("<iframe id=b src=https://fixture.test/fp-hidden style=left:400px;visibility:hidden></iframe>",
                      "https://fixture.test/fp-focus",
                      "<style>html,body{margin:0}input{display:block;height:24px;margin:0}</style>"
                      "<input id=f1><input id=fh style=visibility:hidden><input id=f2>"
                      "<div style=height:300px></div><input id=foff>",
                      modern);
    Page *b = frames_of(&g.page, "b");
    if (a == NULL || b == NULL) {
        check(false, fp_name(name, sizeof(name), "a frame's focus: both frames laid out"));
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    const FormWidget *f1 = fi_widget(a, "f1"), *fh = fi_widget(a, "fh"), *f2 = fi_widget(a, "f2"),
                     *foff = fi_widget(a, "foff"), *gw = fi_widget(b, "g");
    if (f1 == NULL || fh == NULL || f2 == NULL || foff == NULL || gw == NULL) {
        check(false, fp_name(name, sizeof(name), "a frame's focus: its fields have widgets"));
        frames_load_drop();
        return;
    }
    check(fh->w->hidden && !f1->w->hidden && !f2->w->hidden && !foff->w->hidden && gw->w->hidden,
          fp_name(name, sizeof(name), "a frame: its field not visible and a hidden frame's field are out of the "
                                      "focus, its field below its view is in"));
    os64_ui_set_focus(&g.ui, f1->w);
    fp_tab();
    check(g.ui.focus == f2->w, fp_name(name, sizeof(name), "a frame: Tab skips its field not visible"));
    if (modern) {
        os64_ui_set_focus(&g.ui, &g.view);
        (void)frames_js("document.getElementById('a').contentDocument.getElementById('fh').focus()");
        inputs_run();
        check(g.ui.focus == &g.view, fp_name(name, sizeof(name), "a frame: a script's focus() of its field not visible is refused"));
        (void)frames_js("document.getElementById('a').contentDocument.getElementById('foff').focus()");
        inputs_run();
        check(g.ui.focus == foff->w, fp_name(name, sizeof(name), "a frame: a script's focus() of its field below its view takes it"));
    }
    frames_load_drop();
}

/* Whether every pixel of window rect `r` is the pixel above it in row
 * `ref`, or darker in every channel: ink laid over what the page painted,
 * with no paper of its own behind it (a gradient that varies across alone
 * is the same down a column). */
static bool fp_darker_than_row(os64_gui_rect_t r, int32_t ref)
{
    for (int32_t y = r.y; y < r.y + r.h; y++)
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            uint32_t p = fp_px(x, y), q = fp_px(x, ref);
            for (int s = 0; s < 24; s += 8)
                if (((p >> s) & 0xff) > ((q >> s) & 0xff) + 1)
                    return false;
        }
    return true;
}

/* How many pixels of `r` are darker than the pixel above them in row `ref`
 * by more than 32 in a channel: the ink. */
static int32_t fp_inked(os64_gui_rect_t r, int32_t ref)
{
    int32_t n = 0;
    for (int32_t y = r.y; y < r.y + r.h; y++)
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            uint32_t p = fp_px(x, y), q = fp_px(x, ref);
            bool dark = false;
            for (int s = 0; s < 24; s += 8)
                dark |= (int)((q >> s) & 0xff) - (int)((p >> s) & 0xff) > 32;
            n += dark;
        }
    return n;
}

/* 12. The field's box (FORMS_PAINT.md § 6, P3a): Chrome's native well, a
 * 1px #767676 edge round a white fill, drawn where the field's style draws
 * nothing of its own; the box the page declares where it does, or where
 * `appearance: none`; the focus ring, the user-agent sheet's
 * `:focus-visible` outline (FOCUS.md § 6), drawn for `auto` as Chrome
 * draws it, 2px #101010 inside the border box with 1px of white outside
 * it, on the well and the page's own box alike; the page's own outline
 * instead where it has one, and none where the page says `outline: none`;
 * and the content drawn over what the page painted, so a gradient shows
 * round the glyphs, no paper behind them. */
static void fp_field_box(bool modern)
{
    char name[160];
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input{position:absolute;left:20px;width:200px;height:24px;margin:0;box-sizing:border-box}"
             "#w{top:20px}#ab{top:70px;border:3px solid #f00}#an{top:120px;appearance:none}"
             "#ol{top:170px;outline:2px solid #00f}#on{top:220px;outline:none}"
             ".g{background:linear-gradient(to right,#f00,#00f)}.g::placeholder{color:#000}"
             "#g{top:270px}#gp{top:320px}</style>"
             "<input id=w><input id=ab><input id=an><input id=ol><input id=on>"
             "<input id=g class=g><input id=gp class=g placeholder=WWWWWW>",
             modern);
    FormWidget *w = probe_field("w"), *ol = probe_field("ol"), *on = probe_field("on"), *gf = probe_field("g"),
               *gp = probe_field("gp");
    if (w == NULL || ol == NULL || on == NULL || gf == NULL || gp == NULL) {
        check(false, fp_name(name, sizeof(name), "the field box page's fields have widgets"));
        fp_end();
        return;
    }
    fp_paint();
    check(fp_px(120, 20) == 0x767676u && fp_px(120, 21) == 0xffffffu && fp_px(20, 32) == 0x767676u &&
              fp_px(21, 32) == 0xffffffu && fp_px(20, 20) != 0x767676u,
          fp_name(name, sizeof(name), "a field the page gives no box of its own is the native well, 1px, round"));
    check(fp_px(120, 70) == 0xff0000u && fp_px(120, 72) == 0xff0000u && fp_px(120, 73) == 0xffffffu &&
              fp_px(20, 70) == 0xff0000u,
          fp_name(name, sizeof(name), "a field with the page's border is drawn in it, square"));
    /* The classic reading knows neither `appearance` nor the page's
     * `outline`: there the field is the well, and the outlined field has
     * the user-agent ring, which it does know. */
    if (g.modern)
        check(fp_px(120, 121) != 0xffffffu && fp_px(120, 122) == 0xffffffu,
              fp_name(name, sizeof(name), "appearance: none draws the 2px border the field's style declares"));
    else
        check(fp_px(120, 120) == 0x767676u && fp_px(120, 121) == 0xffffffu,
              fp_name(name, sizeof(name), "appearance, unknown to the classic reading, leaves the well"));

    fp_click(120, 32);
    fp_paint();
    check(g.ui.focus == w->w && fp_px(120, 20) == 0x101010u && fp_px(120, 21) == 0x101010u &&
              fp_px(120, 22) == 0xffffffu && fp_px(20, 32) == 0x101010u && fp_px(21, 32) == 0x101010u &&
              fp_px(219, 32) == 0x101010u && fp_px(120, 43) == 0x101010u && fp_px(120, 19) == 0xffffffu &&
              fp_px(120, 18) == 0x00ff00u && fp_px(19, 32) == 0xffffffu,
          fp_name(name, sizeof(name), "a focused field's ring: 2px #101010 inside its border box, 1px white outside"));
    fp_click(600, 500);
    fp_paint();
    check(g.ui.focus != w->w && fp_px(120, 20) == 0x767676u && fp_px(120, 21) == 0xffffffu,
          fp_name(name, sizeof(name), "blurred, the ring is gone"));

    fp_click(120, 182);
    fp_paint();
    if (g.modern)
        check(g.ui.focus == ol->w && fp_px(120, 170) == 0x767676u && fp_px(120, 168) == 0x0000ffu &&
                  fp_px(120, 169) == 0x0000ffu,
              fp_name(name, sizeof(name), "a field with the page's outline draws that, focused, and no ring"));
    else
        check(g.ui.focus == ol->w && fp_px(120, 170) == 0x101010u && fp_px(120, 169) == 0xffffffu,
              fp_name(name, sizeof(name), "outline, unknown to the classic reading, leaves the ring"));
    fp_click(120, 232);
    fp_paint();
    if (g.modern)
        check(g.ui.focus == on->w && fp_px(120, 220) == 0x767676u && fp_px(120, 221) == 0xffffffu &&
                  fp_px(120, 219) == 0x00ff00u,
              fp_name(name, sizeof(name), "outline: none on a focused field draws no ring"));
    else
        check(g.ui.focus == on->w && fp_px(120, 220) == 0x101010u && fp_px(120, 221) == 0x101010u,
              fp_name(name, sizeof(name), "outline: none, unknown to the classic reading, leaves the ring"));
    /* A field the page boxed, or gave `appearance: none`, has its ring
     * where the well's is, over the border's outer 2px (m11 in the kit:
     * Chrome 159 the same for its own background, a 1px and a 4px
     * border, a radius and `appearance: none`). */
    FormWidget *ab = probe_field("ab"), *an = probe_field("an");
    fp_click(120, 82);
    fp_paint();
    check(ab != NULL && g.ui.focus == ab->w && fp_px(120, 70) == 0x101010u && fp_px(120, 71) == 0x101010u &&
              fp_px(120, 72) == 0xff0000u && fp_px(120, 69) == 0xffffffu && fp_px(120, 68) == 0x00ff00u,
          fp_name(name, sizeof(name), "a field with the page's border: the ring over the border's outer 2px"));
    if (g.modern) {
        fp_click(120, 132);
        fp_paint();
        check(an != NULL && g.ui.focus == an->w && fp_px(120, 120) == 0x101010u && fp_px(120, 121) == 0x101010u &&
                  fp_px(120, 119) == 0xffffffu && fp_px(120, 118) == 0x00ff00u,
              fp_name(name, sizeof(name), "appearance: none: the ring over the border's outer 2px"));
        if (fp_px(120, 121) != 0x101010u)
            printf("  rows 117 to 122: %06x %06x %06x %06x %06x %06x\n", (unsigned)fp_px(120, 117),
                   (unsigned)fp_px(120, 118), (unsigned)fp_px(120, 119), (unsigned)fp_px(120, 120),
                   (unsigned)fp_px(120, 121), (unsigned)fp_px(120, 122));
    }

    fp_click(30, 282);
    for (int k = 0; k < 6; k++)
        fp_key('W', 0x11);
    fp_click(600, 500);
    fp_paint();
    os64_gui_rect_t c = {24, 273, 192, 18};
    int32_t ink = fp_inked(c, 272);
    check(strcmp(gf->text, "WWWWWW") == 0 && ink > 10 && fp_darker_than_row(c, 272),
          fp_name(name, sizeof(name), "typed text over a gradient is blended over it, no paper behind it"));
    if (ink <= 10 || !fp_darker_than_row(c, 272))
        printf("  ink %d; under the text %06x, above it %06x\n", (int)ink, (unsigned)fp_px(60, 282),
               (unsigned)fp_px(60, 272));
    c.y = 323;
    int32_t hinted = fp_inked(c, 322);
    check(gp->u.field.placeholder != NULL && hinted > 10 && fp_darker_than_row(c, 322),
          fp_name(name, sizeof(name), "a placeholder over a gradient is laid over it, no paper behind it"));
    fp_end();

    /* The bare widget is inset by the box's border and padding whatever
     * length kind the padding is: a percentage of the 800px containing
     * block (2% 16px, 5% 40px) and an em (16px). */
    fp_begin("<!doctype html><style>body{margin:0}"
             "input{position:absolute;left:20px;width:300px;height:60px;margin:0;box-sizing:border-box;"
             "border:2px solid #000;font-size:16px}"
             "#pc{top:20px;padding:2% 5%}#em{top:100px;padding:.5em 1em}</style>"
             "<input id=pc><input id=em>",
             modern);
    FormWidget *pc = probe_field("pc"), *em = probe_field("em");
    fp_paint();
    const os64_ui_textfield_t *pf = pc != NULL ? &pc->u.field : NULL, *ef = em != NULL ? &em->u.field : NULL;
    check(pf != NULL && pf->bare && pf->bare_left == 42 && pf->bare_right == 42 && pf->bare_top == 18 &&
              pf->bare_bottom == 18,
          fp_name(name, sizeof(name), "a percentage padding insets the bare widget"));
    check(ef != NULL && ef->bare && ef->bare_left == 18 && ef->bare_right == 18 && ef->bare_top == 10 &&
              ef->bare_bottom == 10,
          fp_name(name, sizeof(name), "an em padding insets the bare widget"));
    fp_end();

    /* A button the face draws is a widget over its box, which would hide
     * a ring on the box: Tab's ring there lies wholly outside the border
     * box, 2px #101010 and 1px white beyond. */
    fp_begin("<!doctype html><style>body{margin:0;background:#0f0}"
             "input,button{position:absolute;left:20px;margin:0;box-sizing:border-box}"
             "input{top:20px;width:200px;height:24px}button{top:70px;width:100px;height:30px}</style>"
             "<input id=w><button id=b>Go</button>",
             modern);
    fp_click(120, 32);
    fp_key('\t', 0x0F);
    fp_paint();
    FormWidget *bw = probe_field("b");
    bool on_button = bw != NULL && g.ui.focus == bw->w;
    check(on_button && fp_px(70, 68) == 0x101010u && fp_px(70, 69) == 0x101010u && fp_px(70, 67) == 0xffffffu &&
              fp_px(18, 85) == 0x101010u && fp_px(17, 85) == 0xffffffu && fp_px(70, 66) == 0x00ff00u,
          fp_name(name, sizeof(name), "a Tab to a button: its ring wholly outside the box its widget draws over"));
    if (!on_button || fp_px(70, 68) != 0x101010u)
        printf("  focused b %d; above the button %06x %06x %06x\n", (int)on_button, (unsigned)fp_px(70, 67),
               (unsigned)fp_px(70, 68), (unsigned)fp_px(70, 69));
    fp_end();
}

/* Whether every pixel painted near element `id`'s box — any not the page's
 * green within 8px of it — lies inside what libflow says the box paints:
 * its overflow grown by its ink, which is what a repaint of the box marks;
 * and whether a repaint of that ink's edge alone paints it again. */
static bool fp_inside_ink(const char *id)
{
    const flow_box_t *b = flow_box_for(g.page.tree, probe_id(id));
    if (b == NULL)
        return false;
    flow_point_t o = flow_box_doc_offset(b, (flow_point_t){0, 0});
    os64_gui_rect_t r = b->rect, ov = b->overflow;
    int32_t x0 = o.x + ov.x - b->ink[FLOW_LEFT], y0 = o.y + ov.y - b->ink[FLOW_TOP];
    int32_t x1 = o.x + ov.x + ov.w + b->ink[FLOW_RIGHT], y1 = o.y + ov.y + ov.h + b->ink[FLOW_BOTTOM];
    bool inside = true;
    for (int32_t y = o.y + r.y - 8; y < o.y + r.y + r.h + 8; y++)
        for (int32_t x = o.x + r.x - 8; x < o.x + r.x + r.w + 8; x++)
            if (x >= 0 && y >= 0 && x < 800 && y < 600 && fp_px(x, y) != 0x00ff00u &&
                (x < x0 || y < y0 || x >= x1 || y >= y1)) {
                if (inside)
                    printf("  %s: painted at (%d, %d), its ink [%d, %d) by [%d, %d)\n", id, (int)x, (int)y, (int)x0,
                           (int)x1, (int)y0, (int)y1);
                inside = false;
            }
    if (!inside)
        return false;
    /* A repaint of the ink's top row alone, which the ring's white edge
     * holds and its border box does not, paints it again as the whole
     * view's paint did: the walk for the outlines a part meets finds it. */
    os64_gui_rect_t row = {x0, y0, x1 - x0, 1};
    uint32_t was[1024];
    if (row.w <= 0 || row.w > 1024 || row.x < 0 || row.y < 0)
        return false;
    uint32_t *line = fp_screen.surf.pixels + (size_t)row.y * fp_screen.surf.pitch_px + (size_t)row.x;
    for (int32_t i = 0; i < row.w; i++) {
        was[i] = line[i];
        line[i] = 0x123456u;
    }
    g.ui.dirty = row;
    view_paint(&g.view, &fp_screen, NULL);
    g.ui.dirty = (os64_gui_rect_t){0, 0, 0, 0};
    for (int32_t i = 0; i < row.w; i++)
        if ((line[i] & 0x00ffffffu) != (was[i] & 0x00ffffffu)) {
            printf("  %s: the ink's top row painted alone differs at x %d: %06x, whole %06x\n", id, (int)(row.x + i),
                   (unsigned)(line[i] & 0x00ffffffu), (unsigned)(was[i] & 0x00ffffffu));
            return false;
        }
    return true;
}

/* The ring page: a field, a button the face draws, a link and a checkbox
 * over green paper, in Tab's order but the link, which Tab passes over. */
static const char kFormsRingPage[] =
    "<!doctype html><style>body{margin:0;background:#0f0;font:13px sans-serif}"
    "input,button,a{position:absolute;left:20px;margin:0}"
    "#f{top:20px;width:200px;height:24px;box-sizing:border-box}"
    "#b{top:70px;width:100px;height:30px;box-sizing:border-box}"
    "#l{top:130px;color:#000}#c{top:170px}</style>"
    "<input id=f><button id=b>Go</button><a id=l href=#x>a link</a><input id=c type=checkbox>";

/* 12b. The focus ring's ink (FOCUS.md § 6): every pixel the ring paints,
 * its white edge included, lies inside the box's ink, so a repaint of the
 * box reaches all of it — on a field, a button the face draws and a
 * checkbox, each reached by Tab so its ring shows, and a link given the
 * keyboard's bits as a document with no binding is. */
static void fp_ring_ink(bool modern)
{
    char name[160];
    fp_begin(kFormsRingPage, modern);
    static const char *const kIds[] = {"f", "b", "c", "l"};
    fp_click(120, 32);
    for (int i = 0; i < 4; i++) {
        if (i == 3) {
            os64_dom_focus_bare(page_doc(&g.page), probe_id("l"), false, true);
            (void)script_rebuild();
        } else if (i > 0) {
            fp_key('\t', 0x0F);
        }
        fp_paint();
        const os64_html_node_t *n = probe_id(kIds[i]);
        bool ringed = n != NULL && (n->state & OS64_HTML_STATE_FOCUS_VISIBLE) != 0;
        char what[96];
        snprintf(what, sizeof(what), "#%s focused: every pixel of its ring lies inside the box's ink", kIds[i]);
        check(ringed && fp_inside_ink(kIds[i]), fp_name(name, sizeof(name), what));
        if (!ringed)
            printf("  #%s has no :focus-visible\n", kIds[i]);
    }
    fp_end();
}

/* How many pixels of `r` are lighter than the pixel above them in row `ref`
 * by more than 32 in a channel: the ink on a dark paper. */
static int32_t fp_lit(os64_gui_rect_t r, int32_t ref)
{
    int32_t n = 0;
    for (int32_t y = r.y; y < r.y + r.h; y++)
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            uint32_t p = fp_px(x, y), q = fp_px(x, ref);
            bool light = false;
            for (int s = 0; s < 24; s += 8)
                light |= (int)((p >> s) & 0xff) - (int)((q >> s) & 0xff) > 32;
            n += light;
        }
    return n;
}

/* 13. The inks (FORMS_PAINT.md § 6): whoever paints the paper decides the
 * ink, so a bare field's value and placeholder are drawn in the colours the
 * painter hands it, the box's text fill and ::placeholder colour as the
 * page's own text is drawn. With dark pages the field's white paper goes
 * dark and its black value light, a disabled field's grey with it; the
 * caret, the selection and the ring stay readable on that paper. On a
 * light page an author's `color` is the value's colour. */
static void fp_inks(bool modern)
{
    char name[160];
    const char *page = "<!doctype html><style>body{margin:0}"
                       "input{position:absolute;left:20px;width:200px;height:24px;margin:0;box-sizing:border-box}"
                       "#v{top:20px}#p{top:70px}#d{top:120px}#c{top:170px}#s{top:220px}</style>"
                       "<input id=v value=WWWWWW><input id=p placeholder=WWWWWW>"
                       "<input id=d disabled value=WWWWWW><input id=c><input id=s value=WWWWWW>";
    s_dark = true;
    fp_begin(page, modern);
    FormWidget *s = probe_field("s");
    fp_paint();
    os64_gui_rect_t c = {24, 23, 192, 18};
    int32_t value = fp_lit(c, 14);
    check(fp_px(120, 30) == 0x101010u && value > 10,
          fp_name(name, sizeof(name), "dark: the field's paper goes dark and its value is drawn light on it"));
    c.y = 73;
    int32_t hint = fp_lit(c, 64);
    check(hint > 10, fp_name(name, sizeof(name), "dark: the placeholder is drawn lighter than the dark paper"));
    c.y = 123;
    int32_t grey = fp_lit(c, 114);
    check(grey > 10, fp_name(name, sizeof(name), "dark: a disabled field's grey value is drawn light"));
    if (value <= 10 || hint <= 10 || grey <= 10)
        printf("  lit: value %d, placeholder %d, disabled %d; paper %06x\n", (int)value, (int)hint, (int)grey,
               (unsigned)fp_px(120, 30));
    fp_click(120, 182);
    fp_paint();
    c.y = 173;
    uint32_t ring = fp_px(120, 170);
    check(fp_lit(c, 164) > 0 && ((ring >> 16) & 0xff) > 0xc0 && ((ring >> 8) & 0xff) > 0xc0 && (ring & 0xff) > 0xc0,
          fp_name(name, sizeof(name), "dark: a focused empty field's caret shows, and its ring is drawn light"));
    if (s != NULL) {
        fp_click(120, 232);
        os64_ui_textfield_select_all(&g.ui, &s->u.field);
        fp_paint();
        uint32_t fill = g.ui.theme.text_sel_bg & 0xffffffu;
        int32_t filled = 0, written = 0;
        for (int32_t y = 223; y < 241; y++)
            for (int32_t x = 24; x < 120; x++) {
                uint32_t p = fp_px(x, y);
                filled += p == fill;
                written += p != fill && p != 0x101010u;
            }
        check(filled > 100 && written > 10,
              fp_name(name, sizeof(name), "dark: a selection is its fill with the text written over it"));
    } else {
        check(false, fp_name(name, sizeof(name), "dark: the selected field has a widget"));
    }
    fp_end();
    s_dark = false;

    fp_begin("<!doctype html><style>body{margin:0}"
             "input{position:absolute;left:20px;top:20px;width:200px;height:24px;margin:0;box-sizing:border-box;"
             "color:#c00000}</style><input value=WWWWWW>",
             modern);
    fp_paint();
    int32_t red = 0;
    for (int32_t y = 23; y < 41; y++)
        for (int32_t x = 24; x < 216; x++) {
            uint32_t p = fp_px(x, y);
            red += ((p >> 16) & 0xff) > 0x80 && ((p >> 8) & 0xff) < 0x60 && (p & 0xff) < 0x60;
        }
    check(red > 10, fp_name(name, sizeof(name), "an author's colour is the value's colour"));
    fp_end();
}

/* 9. Planes: a field after a video in page order, over its picture, is in
 * the layer of what lies over it, opaque but for its well's round corners,
 * inside the edit's overlays, and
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
            /* The well's corners are round (2px), and the picture shows
             * past them. */
            int32_t dx = x - field.x < 2 ? 2 - (x - field.x) : x >= field.x + field.w - 2 ? x - (field.x + field.w - 3) : 0;
            int32_t dy = y - field.y < 2 ? 2 - (y - field.y) : y >= field.y + field.h - 2 ? y - (field.y + field.h - 3) : 0;
            if (dx > 0 && dy > 0)
                continue;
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

/* The render of what a key marked, as glass_paint renders libui's list
 * (the field's marks spread by its filters, each part widened to the
 * backdrops it reaches, the view painted once a part), followed by
 * --damage-check's compare of the whole view. Unlike damage_step, which
 * empties the list before its rebuild, it paints the field's own marks. */
static DamageSaid fp_damage_typed(void)
{
    uint64_t compared = s_damage_compared, differed = s_damage_differed;
    ghosts_spread();
    backdrop_damage();
    DamageSaid said = {0, 0, false, "the key's marks", g.ui.any_dirty ? g.ui.damage_count : 0};
    for (uint32_t i = 0; i < said.rects; i++) {
        g.ui.dirty = g.ui.damage[i];
        view_paint(&g.view, &damage_screen, NULL);
    }
    s_damage_due = said.rects > 0;
    view_damage_check(&g.view, &damage_screen);
    g.ui.any_dirty = false;
    g.ui.dirty = (os64_gui_rect_t){0, 0, 0, 0};
    said.compared = s_damage_compared - compared;
    said.differed = s_damage_differed - differed;
    return said;
}

/* A key typed into the focused field, the window's way, its edit flushed. */
static void fp_damage_key(char ascii, uint8_t scancode)
{
    os64_gui_event_t key = {.type = OS64_GUI_EVENT_KEY_DOWN, .key = {.ascii = ascii, .scancode = scancode}};
    window_event(NULL, &key);
    inputs_run();
    forms_flush();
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
        (void)fp_damage_typed();
        fp_damage_key('q', 0x10);
        DamageSaid said = fp_damage_typed();
        check(said.compared == 1 && said.differed == 0 && strchr(fw->text, 'q') != NULL,
              "forms paint, damage check: typing after an inner scroll, the parts agree with the whole");
        if (said.compared != 1 || said.differed != 0 || strchr(fw->text, 'q') == NULL)
            printf("  rects %u, compared %lu, differed %lu, text [%s]\n", (unsigned)said.rects,
                   (unsigned long)said.compared, (unsigned long)said.differed, fw->text);
    } else {
        check(false, "forms paint, damage check: the page's field and box");
    }
    damage_end();

    /* 13. --damage-check: typing into a field inside a blurred group, the
     * parts painted agree with the whole view painted, the blur's halo
     * past the field's box included; and so for the caret going as the
     * focus leaves, and for a value the page sets (a form's reset) in the
     * field unfocused. */
    damage_begin("<!doctype html><style>body{margin:0}#b{filter:blur(6px);padding:30px;width:260px}"
                 "input{width:200px}</style><form id=b><input id=in value=blurred></form>");
    fw = probe_field("in");
    if (fw != NULL) {
        g.running = true;
        g.view.cls = &kViewClass;
        os64_ui_set_focus(&g.ui, fw->w);
        (void)fp_damage_typed();
        for (int i = 0; i < 3; i++) {
            fp_damage_key('W', 0x11);
            DamageSaid said = fp_damage_typed();
            check(said.compared == 1 && said.differed == 0,
                  "forms paint, damage check: typing in a blurred group, the parts agree with the whole");
            if (said.compared != 1 || said.differed != 0)
                printf("  rects %u, compared %lu, differed %lu, text [%s]\n", (unsigned)said.rects,
                       (unsigned long)said.compared, (unsigned long)said.differed, fw->text);
        }
        os64_ui_set_focus(&g.ui, &g.view);
        DamageSaid left = fp_damage_typed();
        check(left.compared == 1 && left.differed == 0,
              "forms paint, damage check: the focus leaving a blurred field, the parts agree with the whole");
        const os64_page_control_t *c = os64_page_control(page_model(&g.page), widget_control(fw));
        if (c != NULL)
            form_reset(&g.page, c->form);
        DamageSaid reset = fp_damage_typed();
        check(c != NULL && reset.compared == 1 && reset.differed == 0 && strcmp(fw->text, "blurred") == 0,
              "forms paint, damage check: a blurred field's value reset by its form, the parts agree with the whole");
        if (left.differed != 0 || reset.compared != 1 || reset.differed != 0)
            printf("  focus out: rects %u, differed %lu; reset: rects %u, compared %lu, differed %lu, text [%s]\n",
                   (unsigned)left.rects, (unsigned long)left.differed, (unsigned)reset.rects,
                   (unsigned long)reset.compared, (unsigned long)reset.differed, fw->text);
    } else {
        check(false, "forms paint, damage check: the blurred group's field");
    }
    damage_end();

    /* 14. --damage-check: the focus ring moving from a field to a button
     * and a checkbox by Tab, to a link as a document with no binding gives
     * it the keyboard's bits, and off the page, the ring's restyle painted
     * in parts agrees with the whole view each time: the parts reach the
     * ring's white edge, where it comes and where it goes. */
    damage_begin(kFormsRingPage);
    fw = probe_field("f");
    if (fw != NULL) {
        g.running = true;
        g.view.cls = &kViewClass;
        os64_ui_set_focus(&g.ui, fw->w);
        inputs_run();
        (void)fp_damage_typed();
        static const char *const kMoves[] = {"to the button", "to the checkbox", "to the link", "off the page"};
        for (int i = 0; i < 4; i++) {
            g.ui.any_dirty = false;
            if (i == 2) {
                os64_dom_focus_bare(page_doc(&g.page), probe_id("l"), false, true);
                (void)script_rebuild();
            } else if (i == 3) {
                os64_dom_focus_bare(page_doc(&g.page), NULL, false, true);
                (void)script_rebuild();
            } else {
                fp_damage_key('\t', 0x0F);
            }
            DamageSaid said = fp_damage_typed();
            char what[128];
            snprintf(what, sizeof(what), "forms paint, damage check: the focus ring moving %s, the parts agree "
                     "with the whole", kMoves[i]);
            check(said.compared == 1 && said.differed == 0, what);
            if (said.compared != 1 || said.differed != 0)
                printf("  said %s, rects %u, compared %lu, differed %lu\n", said.said, (unsigned)said.rects,
                       (unsigned long)said.compared, (unsigned long)said.differed);
        }
    } else {
        check(false, "forms paint, damage check: the ring page's field");
    }
    damage_end();
    if (s_frames_switch) {
        uint64_t started_cycles = s_started_cycles;
        int64_t started_us = s_started_us, step_was = clock_step;
        frames_budget(false);
        fp_frame_damage("blurred iframe", "<style>#a{filter:blur(6px)}</style>", "");
        fp_frame_damage("iframe in a blurred box", "<div style=filter:blur(6px);width:400px;height:200px>",
                        "</div>");
        fp_frame_damage("iframe with no filter round it", "", "");
        s_started_cycles = started_cycles;
        s_started_us = started_us;
        clock_step = step_was;
    }
}

/* 13 in a frame: the field is in a frame whose element in the parent, or a
 * box round it there, is blurred, the frame's own document having no
 * filter; typing, the focus leaving and a reset each agree with the whole
 * view painted. A key in a frame with no filter round it marks its widget's
 * rect and no more; in a frame with one, the whole view. */
static void fp_frame_damage(const char *what, const char *before, const char *after)
{
    char name[200];
    Page *a = fi_page_around(before, after, "https://fixture.test/fp-blur",
                             "<style>html,body{margin:0}</style><form id=f><input id=in value=framed></form>",
                             true); /* the Modern Web's input: `filter` is its property */
    FormWidget *fw = a != NULL ? fi_widget(a, "in") : NULL;
    if (fw == NULL) {
        snprintf(name, sizeof(name), "forms paint, damage check (%s): the frame's field", what);
        check(false, name);
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    damage_screen = (os64_draw_ctx_t){0};
    damage_screen.surf.width = damage_screen.surf.pitch_px = 800;
    damage_screen.surf.height = 600;
    damage_screen.surf.pixels = os64_calloc(800u * 600u, sizeof(uint32_t));
    g.paint_cache = yonder_paint_cache_new(32u << 20);
    g.paint_scratch = yonder_scratch_new();
    g.ui.dirty = g.view.bounds;
    view_paint(&g.view, &damage_screen, NULL);
    g.ui.dirty = (os64_gui_rect_t){0, 0, 0, 0};
    g.ui.any_dirty = false;
    os64_ui_set_focus(&g.ui, fw->w);
    (void)fp_damage_typed();
    bool filtered = before[0] != '\0';
    bool typed_ok = true, bounded = true;
    for (int i = 0; i < 3; i++) {
        fp_damage_key('W', 0x11);
        /* What the render will paint: the marks spread as it spreads them. */
        ghosts_spread();
        backdrop_damage();
        os64_gui_rect_t widget = fw->w->bounds, view = g.view.bounds;
        uint32_t marks = g.ui.any_dirty ? g.ui.damage_count : 0;
        os64_gui_rect_t first = marks > 0 ? g.ui.damage[0] : (os64_gui_rect_t){0, 0, 0, 0};
        DamageSaid said = fp_damage_typed();
        typed_ok = typed_ok && said.compared == 1 && said.differed == 0;
        /* No filter round the frame: the widget's rect alone. A filter round
         * it: the whole view, frames_mark's answer for any change of a
         * frame drawn through a group (DEBTS). */
        os64_gui_rect_t want = filtered ? view : widget;
        bounded = bounded && marks == 1 && first.x == want.x && first.y == want.y && first.w == want.w &&
                  first.h == want.h;
        if (i == 0 && filtered)
            printf("  %s: a key repaints %u rect of %d by %d px, the view %d by %d\n", what, (unsigned)marks,
                   (int)first.w, (int)first.h, (int)view.w, (int)view.h);
        if (said.compared != 1 || said.differed != 0)
            printf("  %s: rects %u, compared %lu, differed %lu, text [%s]\n", what, (unsigned)said.rects,
                   (unsigned long)said.compared, (unsigned long)said.differed, fw->text);
    }
    snprintf(name, sizeof(name), "forms paint, damage check (%s): typing, the parts agree with the whole", what);
    check(typed_ok, name);
    snprintf(name, sizeof(name), "forms paint, damage check (%s): a key marks %s", what,
             filtered ? "the whole view" : "its widget alone");
    check(bounded, name);
    os64_ui_set_focus(&g.ui, &g.view);
    DamageSaid left = fp_damage_typed();
    snprintf(name, sizeof(name), "forms paint, damage check (%s): the focus leaving, the parts agree with the whole",
             what);
    check(left.compared == 1 && left.differed == 0, name);
    const os64_page_control_t *c = os64_page_control(page_model(a), widget_control(fw));
    if (c != NULL)
        form_reset(a, c->form);
    DamageSaid reset = fp_damage_typed();
    snprintf(name, sizeof(name), "forms paint, damage check (%s): a reset, the parts agree with the whole", what);
    check(c != NULL && reset.compared == 1 && reset.differed == 0 && strcmp(fw->text, "framed") == 0, name);
    if (left.differed != 0 || reset.compared != 1 || reset.differed != 0)
        printf("  %s: focus out rects %u differed %lu; reset rects %u compared %lu differed %lu text [%s]\n", what,
               (unsigned)left.rects, (unsigned long)left.differed, (unsigned)reset.rects,
               (unsigned long)reset.compared, (unsigned long)reset.differed, fw->text);
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(damage_screen.surf.pixels);
    damage_screen.surf.pixels = NULL;
    frames_load_drop();
}
