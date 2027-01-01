/* FORMS COST (FORMS_PAINT.md § 3, Damage): what a long form's
 * paints cost the window as it renders them (os64_ui_render_list, the view
 * and the widgets over it), for typing, arrow keys, a drag selection and a
 * scroll. 200 fields; in field 150, 20 typed keys, 20 arrow keys and 20
 * drag moves; then 10 scroll steps of the page; and, with frames on, 20
 * keys typed into a field in a frame. Each step is followed by
 * the window's render, and the numbers are read per render: the rects, the
 * boxes handed the painter, the allocations. It uses nothing but what any
 * tree of the window has, so the same case measures a tree before a change
 * and after it, and it bounds each render of a step by what the design
 * says that step costs (fc_bound). */

typedef struct {
    uint32_t renders, rects;
    uint64_t boxes;
    size_t allocations;
    int64_t area;
    /* The most any one render of the steps took. */
    uint32_t most_rects;
    uint64_t most_boxes;
    size_t most_allocations;
    int64_t most_area;
} FormsCost;

/* What one render after a key, an arrow or a drag step costs: the field's
 * own rect, the boxes the walk hands the painter there (the field, the
 * body and the root under it), and what a paint allocates: nothing, since
 * the walk works its group bounds in the paint cache's scratch
 * (paint_cache_walk), which the settling renders before have grown. */
#define FC_STEP_RECTS 1u
#define FC_STEP_BOXES 3u
#define FC_PAINT_ALLOCATIONS 0u

static os64_draw_ctx_t fc_screen;

/* The window's render of what is owed, added to `c`. */
static void fc_render(FormsCost *c)
{
    forms_flush();
    ghosts_spread();
    backdrop_damage();
    os64_gui_rect_t damage[OS64_UI_DAMAGE_MAX];
    uint64_t boxes = yonder_paint_boxes;
    size_t was = attempts;
    uint32_t n = os64_ui_render_list(&g.ui, damage);
    size_t allocations = attempts - was;
    uint64_t painted = yonder_paint_boxes - boxes;
    int64_t area = 0;
    for (uint32_t i = 0; i < n; i++)
        area += (int64_t)damage[i].w * damage[i].h;
    c->allocations += allocations;
    c->boxes += painted;
    c->rects += n;
    c->renders += n > 0;
    c->area += area;
    c->most_rects = n > c->most_rects ? n : c->most_rects;
    c->most_boxes = painted > c->most_boxes ? painted : c->most_boxes;
    c->most_allocations = allocations > c->most_allocations ? allocations : c->most_allocations;
    c->most_area = area > c->most_area ? area : c->most_area;
}

/* Whether each of `steps` renders of a key, an arrow or a drag step cost
 * exactly FC_STEP_RECTS rects, FC_STEP_BOXES boxes and `area` pixels (the
 * field's rect), and at most FC_PAINT_ALLOCATIONS allocations: a total of
 * steps times the value with no render over it is each render at it. */
static bool fc_bound(const FormsCost *c, uint32_t steps, int64_t area)
{
    return c->renders == steps && c->rects == steps * FC_STEP_RECTS && c->most_rects == FC_STEP_RECTS &&
           c->boxes == (uint64_t)steps * FC_STEP_BOXES && c->most_boxes == FC_STEP_BOXES &&
           c->area == (int64_t)steps * area && c->most_area == area &&
           c->most_allocations <= FC_PAINT_ALLOCATIONS;
}

static void fc_event(const os64_gui_event_t *ev)
{
    window_event(NULL, ev);
    inputs_run();
}

static void fc_key(char ascii, uint8_t scancode)
{
    os64_gui_event_t ev = {.type = OS64_GUI_EVENT_KEY_DOWN, .key = {.ascii = ascii, .scancode = scancode}};
    fc_event(&ev);
    ev.type = OS64_GUI_EVENT_KEY_UP;
    fc_event(&ev);
}

static void fc_mouse(uint8_t type, int32_t x, int32_t y, unsigned buttons)
{
    if (g.modern && scripts_live()) {
        if (type == OS64_GUI_EVENT_MOUSE_MOVE)
            pointer_move(x, y, buttons);
        else
            pointer_window(type, x, y, 0, buttons);
        inputs_run();
        return;
    }
    os64_gui_event_t ev = {.type = type};
    ev.mouse.x = x;
    ev.mouse.y = y;
    ev.mouse.button = OS64_GUI_MOUSE_LEFT;
    ev.mouse.buttons = buttons;
    fc_event(&ev);
}

static void fc_say(const char *what, const FormsCost *c, uint32_t steps)
{
    printf("forms cost (%s): %-12s %2u steps, %2u renders, %4u rects, %6llu boxes, %4zu allocations, %9lld px\n",
           g.modern ? "modern" : "classic", what, (unsigned)steps, (unsigned)c->renders, (unsigned)c->rects,
           (unsigned long long)c->boxes, c->allocations, (long long)c->area);
}

static void forms_cost_round(bool modern)
{
    static char html[200 * 64 + 256];
    size_t at = (size_t)snprintf(html, sizeof(html),
                                 "<!doctype html><style>body{margin:0}"
                                 "input{display:block;width:300px;height:24px;margin:4px}</style>");
    for (int i = 0; i < 200; i++)
        at += (size_t)snprintf(html + at, sizeof(html) - at, "<input id=f%d value=\"field %d text\">", i, i);
    probe_modern_off = !modern;
    probe_page(html, true);
    probe_modern_off = false;
    script_turn();
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    fc_screen = (os64_draw_ctx_t){0};
    fc_screen.surf.width = fc_screen.surf.pitch_px = (uint32_t)(g.view.bounds.x + g.view.bounds.w);
    fc_screen.surf.height = (uint32_t)(g.view.bounds.y + g.view.bounds.h);
    fc_screen.surf.pixels = os64_calloc((size_t)fc_screen.surf.width * fc_screen.surf.height, sizeof(uint32_t));
    os64_draw_ctx_t *saved = g.ui.ctx;
    g.ui.ctx = &fc_screen;
    g.paint_cache = yonder_paint_cache_new(32u << 20);
    g.paint_scratch = yonder_scratch_new();
    const os64_html_node_t *n150 = probe_id("f150");
    const flow_box_t *b150 = n150 != NULL ? flow_box_for(g.page.tree, n150) : NULL;
    FormWidget *f = probe_field("f150");
    if (b150 == NULL || f == NULL) {
        check(false, "forms cost: the long form's field 150");
    } else {
        scroll_to(0, b150->rect.y - 100);
        forms_place();
        os64_ui_mark_dirty(&g.ui, &g.root);
        FormsCost settle = {0};
        fc_render(&settle);
        os64_gui_rect_t r = f->w->bounds;
        int32_t y = r.y + r.h / 2;
        fc_mouse(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN, r.x + r.w - 20, y, 1);
        fc_mouse(OS64_GUI_EVENT_MOUSE_BUTTON_UP, r.x + r.w - 20, y, 0);
        fc_render(&settle);
        check(g.ui.focus == f->w, "forms cost: a press focuses field 150");

        FormsCost typed = {0}, arrows = {0}, drags = {0}, scrolls = {0};
        for (int i = 0; i < 20; i++) {
            fc_key((char)('a' + i % 26), 0x1e);
            fc_render(&typed);
        }
        for (int i = 0; i < 20; i++) {
            fc_key(0x1b, 0x4b);
            fc_key('[', 0x4b);
            fc_key('D', 0x4b);
            fc_render(&arrows);
        }
        fc_mouse(OS64_GUI_EVENT_MOUSE_BUTTON_DOWN, r.x + 8, y, 1);
        fc_render(&settle);
        for (int i = 0; i < 20; i++) {
            fc_mouse(OS64_GUI_EVENT_MOUSE_MOVE, r.x + 8 + (i + 1) * 12, y, 1);
            fc_render(&drags);
        }
        fc_mouse(OS64_GUI_EVENT_MOUSE_BUTTON_UP, r.x + 8 + 20 * 12, y, 0);
        fc_render(&settle);
        for (int i = 0; i < 10; i++) {
            os64_gui_event_t wheel = {.type = OS64_GUI_EVENT_MOUSE_WHEEL};
            wheel.mouse.x = g.view.bounds.x + 600;
            wheel.mouse.y = g.view.bounds.y + 300;
            wheel.mouse.dy = 1;
            fc_event(&wheel);
            fc_render(&scrolls);
        }
        fc_say("typed keys", &typed, 20);
        fc_say("arrow keys", &arrows, 20);
        fc_say("drag moves", &drags, 20);
        fc_say("scroll steps", &scrolls, 10);
        check(typed.renders == 20 && arrows.renders == 20 && drags.renders > 0 && scrolls.renders == 10,
              "forms cost: each key, each scroll step and the drag's moves are rendered");
        int64_t field = (int64_t)r.w * r.h;
        check(fc_bound(&typed, 20, field),
              "forms cost: each typed key renders the field's rect alone, its three boxes, libflow's allocations");
        check(fc_bound(&arrows, 20, field),
              "forms cost: each arrow key renders the field's rect alone, its three boxes, libflow's allocations");
        check(fc_bound(&drags, 20, field),
              "forms cost: each drag step renders the field's rect alone, its three boxes, libflow's allocations");
        check(scrolls.most_rects <= 1, "forms cost: each scroll step renders one rect");
    }
    g.ui.ctx = saved;
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(fc_screen.surf.pixels);
    fc_screen.surf.pixels = NULL;
    probe_drop();
}

/* What one render after a key in a frame's field costs beyond FC_STEP_*:
 * the boxes the walk hands the painter at the field in the frame's
 * document and in the parent's, and the allocations of the two documents'
 * paints, each in a scratch of its own document's paint cache. */
#define FC_FRAME_STEP_BOXES 5u
#define FC_FRAME_PAINT_ALLOCATIONS (2u * FC_PAINT_ALLOCATIONS)

/* A field in a frame with no filter round it, in its document or the
 * parent's: each typed key renders its widget's rect alone, as a field in
 * the page does, with the boxes and allocations above (ghost_spread asks
 * the frame's chain and finds nothing to spread). */
static void forms_cost_frame(bool modern)
{
    Page *a = fi_page_around("", "", "https://fixture.test/fc-frame",
                             "<style>html,body{margin:0}input{display:block;width:150px;height:24px;margin:4px}"
                             "</style><input id=f value=framed>",
                             modern);
    FormWidget *f = a != NULL ? fi_widget(a, "f") : NULL;
    if (f == NULL) {
        check(false, "forms cost: the frame's field");
        frames_load_drop();
        return;
    }
    g.running = true;
    g.view.cls = &kViewClass;
    g.root.bounds = g.view.bounds;
    forms_place();
    fc_screen = (os64_draw_ctx_t){0};
    fc_screen.surf.width = fc_screen.surf.pitch_px = (uint32_t)(g.view.bounds.x + g.view.bounds.w);
    fc_screen.surf.height = (uint32_t)(g.view.bounds.y + g.view.bounds.h);
    fc_screen.surf.pixels = os64_calloc((size_t)fc_screen.surf.width * fc_screen.surf.height, sizeof(uint32_t));
    os64_draw_ctx_t *saved = g.ui.ctx;
    g.ui.ctx = &fc_screen;
    g.paint_cache = yonder_paint_cache_new(32u << 20);
    g.paint_scratch = yonder_scratch_new();
    os64_ui_mark_dirty(&g.ui, &g.root);
    FormsCost settle = {0}, typed = {0};
    fc_render(&settle);
    os64_ui_set_focus(&g.ui, f->w);
    fc_render(&settle);
    os64_gui_rect_t r = f->w->bounds;
    for (int i = 0; i < 20; i++) {
        fc_key((char)('a' + i % 26), 0x1e);
        fc_render(&typed);
    }
    fc_say("frame keys", &typed, 20);
    int64_t field = (int64_t)r.w * r.h;
    check(typed.renders == 20 && typed.rects == 20 && typed.most_rects == 1 && typed.most_area == field &&
              typed.area == 20 * field && typed.boxes == 20 * FC_FRAME_STEP_BOXES &&
              typed.most_boxes == FC_FRAME_STEP_BOXES && typed.most_allocations <= FC_FRAME_PAINT_ALLOCATIONS,
          "forms cost: each key typed in a frame with no filter renders the field's rect alone, its boxes, "
          "libflow's allocations");
    g.ui.ctx = saved;
    yonder_paint_cache_free(g.paint_cache);
    g.paint_cache = NULL;
    yonder_scratch_free(g.paint_scratch);
    g.paint_scratch = NULL;
    os64_free(fc_screen.surf.pixels);
    fc_screen.surf.pixels = NULL;
    frames_load_drop();
}

static void forms_cost_cases(void)
{
    forms_cost_round(true);
    forms_cost_round(false);
    if (s_frames_switch) {
        uint64_t started_cycles = s_started_cycles;
        int64_t started_us = s_started_us, step_was = clock_step;
        frames_budget(false);
        forms_cost_frame(true);
        forms_cost_frame(false);
        s_started_cycles = started_cycles;
        s_started_us = started_us;
        clock_step = step_was;
    }
}
