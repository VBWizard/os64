// tools/test_libflow_transitions.inc — CSS transitions (TRANSITIONS.md, T2,
// and the listing T3's events read),
// included by test_libflow_host.c after test_libflow_motion.inc, whose
// Moving page and finders it uses. Each case is a sequence of layouts at
// given times, as yonder lays a page out: a style change event is a layout
// handed the tree on screen (flow_env_t.transitions_from), a frame gives
// pending transitions their start (flow_timeline_ready), and its update
// settles the finished and cancelled (flow_timeline_settle). Every
// expected value is worked by hand from Transitions 1 § 3 and the rules'
// rows of TRANSITIONS.md § 5, linear easings unless a case says, so a
// value at a time is its fraction of the way; the behaviours they stand
// for are Chrome's, named by capture (c04, c08...).

#define TR_STYLE "<!doctype html><style>body{margin:0} div{width:100px;height:40px}"

// The page on screen and its timeline, as Moving keeps them, with the
// times a frame came; and whether the last layout ended a transition at
// once, and one of the stopped ticks' (flow_transitions_ended), asked
// before its tree was shown.
typedef struct {
    Moving m;
    bool ended, ended_ticks;
} Trans;

// The page's first layout, for a face that ticks as yonder's does.
static void trans_open(Trans *t, const char *html, uint64_t now)
{
    moving_open_for(&t->m, html, now, true);
}

// The page laid out again at `now` with the tree on screen as its
// before-change styles (a style change event), or without (`change`
// false: a first layout's, a parser's sheet's, a zoom's), and shown.
static void trans_layout(Trans *t, uint64_t now, bool change)
{
    flow_tree_t *shown = t->m.tree;
    t->m.p.env.now_ms = now;
    t->m.p.env.transitions_from = change ? shown : NULL;
    t->m.tree = flow_layout(t->m.p.doc, t->m.p.page, 800, &t->m.p.env);
    t->m.p.env.transitions_from = NULL;
    t->ended = flow_transitions_ended(t->m.tree, false);
    t->ended_ticks = flow_transitions_ended(t->m.tree, true);
    flow_timeline_commit(&t->m.tl, t->m.tree);
    t->m.p.env.timeline = t->m.tl;
    flow_free(shown);
}

// Element `id`'s attribute set, the cascade brought up to date, and the
// page laid out at `now` as the layout of a script's change.
static void trans_set(Trans *t, const char *id, const char *attr, const char *value, uint64_t now)
{
    os64_html_node_t *n = (os64_html_node_t *)motion_find(t->m.p.doc->document, id);
    os64_html_set_attr(t->m.p.doc, n, attr, value, strlen(value));
    expect("transitions: the cascade follows the change", garb_cascade_update(t->m.p.cascade), NULL);
    trans_layout(t, now, true);
}

// A frame at `now`: pending transitions start, the page is laid out at
// that time (an animation layout compares, harmlessly), and the frame's
// update settles.
static void trans_frame(Trans *t, uint64_t now)
{
    (void)flow_timeline_ready(t->m.tl, now);
    trans_layout(t, now, true);
    flow_timeline_settle(t->m.tl, now);
}

static int trans_opacity(const Trans *t, const char *id)
{
    const flow_style_t *s = moving_style(&t->m, id);
    return s != NULL ? s->opacity : -1;
}

static int trans_width(const Trans *t, const char *id)
{
    const flow_box_t *b = moving_box(&t->m, id);
    return b != NULL ? b->rect.w : -1;
}

static flow_transition_counts_t trans_counts(const Trans *t)
{
    flow_transition_counts_t c;
    flow_timeline_transition_counts(t->m.tl, &c);
    return c;
}

static void expect_int(const char *name, long got, long want)
{
    char detail[64];
    snprintf(detail, sizeof(detail), "got %ld, want %ld", got, want);
    expect(name, got == want, got == want ? NULL : detail);
}

// A value within one of its unit's steps of the hand-worked one: an
// opacity is kept in thousandths, rounded.
static void expect_near(const char *name, long got, long want, long by)
{
    char detail[64];
    snprintf(detail, sizeof(detail), "got %ld, want %ld", got, want);
    bool ok = got >= want - by && got <= want + by;
    expect(name, ok, ok ? NULL : detail);
}

static void close_trans(Trans *t)
{
    moving_close(&t->m);
}

// ── § 5's rules ─────────────────────────────────────────────────────────

static void transition_start_cases(void)
{
    Trans t;
    // Rule 1 (Chrome c01): a class change fades it; pending until a frame,
    // its value at the layout the start value.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    expect_int("transitions: pending shows the start value", trans_opacity(&t, "a"), 1000);
    expect_int("transitions: pending owes a frame at once", (long)flow_timeline_transitions_due(t.m.tl, 12), 12);
    expect("transitions: pending is due at once", flow_motion_due(t.m.tree, (os64_gui_rect_t){0, 0, 800, 600},
                                                                  (flow_point_t){0, 0}) <= 10, NULL);
    flow_transition_counts_t c = trans_counts(&t);
    expect_int("transitions: one started", (long)c.started, 1);
    expect_int("transitions: one live", c.live, 1);
    trans_frame(&t, 100);
    expect_int("transitions: the frame's time is its start", trans_opacity(&t, "a"), 1000);
    expect_int("transitions: running owes a frame at its end", (long)flow_timeline_transitions_due(t.m.tl, 200),
               1100);
    // Ticked in place, as the face does between layouts: opacity is
    // painted, so the tree laid out at 100 shows it at 350.
    (void)flow_motion_tick(t.m.tree, 350, (flow_point_t){0, 0}, NULL, NULL, NULL);
    expect_near("transitions: ticked in place", trans_opacity(&t, "a"), 750, 1);
    expect("transitions: a running one is due", flow_motion_due(t.m.tree, (os64_gui_rect_t){0, 0, 800, 600},
                                                                (flow_point_t){0, 0}) != FLOW_NEVER, NULL);
    trans_frame(&t, 600);
    expect_near("transitions: half way at 500 ms", trans_opacity(&t, "a"), 500, 1);
    trans_frame(&t, 1100);
    expect_int("transitions: the end value at its end", trans_opacity(&t, "a"), 0);
    c = trans_counts(&t);
    expect_int("transitions: finished at the update", (long)c.finished, 1);
    expect_int("transitions: none live", c.live, 0);
    trans_frame(&t, 1200);
    expect_int("transitions: a seen finished record is gone", f_timeline_records(t.m.tl), 0);
    close_trans(&t);

    // An item of no time beside one with time (Chrome t14 p03): only the
    // one with time starts; the other's value is the new one at once.
    trans_open(&t, TR_STYLE "#a{transition:opacity 0s,width 1s linear}#a.go{opacity:0;width:200px}</style>"
                            "<div id=a></div>", 0);
    trans_set(&t, "a", "class", "go", 10);
    expect_int("transitions: an item of no time starts nothing beside one with time",
               (long)trans_counts(&t).started, 1);
    expect_int("transitions: and its value is the new one", trans_opacity(&t, "a"), 0);
    close_trans(&t);

    // Nothing starts: a duration of 0, `none`.
    trans_open(&t, TR_STYLE "#a{transition:opacity 0s}#b{transition:none}.off{opacity:0}</style>"
                            "<div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_set(&t, "b", "class", "off", 20);
    expect_int("transitions: a duration of 0 jumps", trans_opacity(&t, "a"), 0);
    expect_int("transitions: none jumps", trans_opacity(&t, "b"), 0);
    expect_int("transitions: none started", (long)trans_counts(&t).started, 0);
    close_trans(&t);

    // A name that names nothing, and a custom property's, keep their
    // places in the lists: the opacity after each is timed by its own item.
    trans_open(&t, TR_STYLE "#c{transition:frobnicate 1s linear,opacity 2s linear}"
                            "#d{transition:--x 1s linear,opacity 4s linear;--x:1}.off{opacity:0;--x:2}</style>"
                            "<div id=c></div><div id=d></div>", 0);
    trans_set(&t, "c", "class", "off", 0);
    trans_set(&t, "d", "class", "off", 0);
    expect_int("transitions: an unknown name and a custom property start nothing of their own",
               (long)trans_counts(&t).started, 2);
    trans_frame(&t, 0);
    trans_frame(&t, 1000);
    expect_near("transitions: after an unknown name, its own item's time", trans_opacity(&t, "c"), 500, 1);
    expect_near("transitions: after a custom property, its own item's time", trans_opacity(&t, "d"), 750, 1);
    close_trans(&t);

    // A longhand named twice takes the last item; a shorthand names every
    // one of its longhands; names past the durations and delays repeat
    // them (Values 4's coordinated lists).
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear,opacity 4s linear}"
                            "#b{transition:padding 1s linear}#b.off{padding:0 50px}"
                            "#c{transition-property:opacity,width;transition-duration:1s;"
                            "transition-timing-function:linear}"
                            "#d{transition-property:opacity,width;transition-duration:1s,1s;transition-delay:500ms;"
                            "transition-timing-function:linear}"
                            ".off{opacity:0;width:300px}</style>"
                            "<div id=a></div><div id=b></div><div id=c></div><div id=d></div>", 0);
    trans_layout(&t, 0, true);
    for (const char *const *id = (const char *const[]){"a", "b", "c", "d", NULL}; *id != NULL; id++)
        os64_html_set_attr(t.m.p.doc, (os64_html_node_t *)motion_find(t.m.p.doc->document, *id), "class", "off", 3);
    expect("transitions: the cascade follows the lists' changes", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 0, true);
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    expect_near("transitions: a longhand named twice takes the last", trans_opacity(&t, "a"), 875, 1);
    // Its width jumps to 300 (`padding` names no width), its sides move.
    expect_near("transitions: a shorthand moves each of its longhands", trans_width(&t, "b"), 350, 1);
    expect_near("transitions: a duration repeats for the names past it", trans_width(&t, "c"), 200, 1);
    trans_frame(&t, 1000);
    expect_near("transitions: a delay repeats for the names past it", trans_width(&t, "d"), 200, 1);
    close_trans(&t);

    // A delay (fill backwards: the start value through it), a negative one
    // (begun part way), `all`, and two longhands of two durations.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear 500ms}#b{transition:opacity 1s linear -500ms}"
                            "#c{transition:all 1s linear}#d{transition:opacity 1s linear,width 2s linear}"
                            ".off{opacity:0;width:300px}</style>"
                            "<div id=a></div><div id=b></div><div id=c></div><div id=d></div>", 0);
    trans_layout(&t, 0, true);
    for (const char *const *id = (const char *const[]){"a", "b", "c", "d", NULL}; *id != NULL; id++) {
        os64_html_node_t *n = (os64_html_node_t *)motion_find(t.m.p.doc->document, *id);
        os64_html_set_attr(t.m.p.doc, n, "class", "off", 3);
    }
    expect("transitions: the cascade follows four changes", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 0, true);
    trans_frame(&t, 0);
    expect_near("transitions: a negative delay starts part way", trans_opacity(&t, "b"), 500, 1);
    trans_frame(&t, 250);
    expect_int("transitions: a delay shows the start value", trans_opacity(&t, "a"), 1000);
    trans_frame(&t, 1000);
    expect_near("transitions: past the delay it moves", trans_opacity(&t, "a"), 500, 1);
    expect_int("transitions: all moves the width too", trans_width(&t, "c"), 300);
    expect_int("transitions: the shorter is done", trans_opacity(&t, "d"), 0);
    expect_near("transitions: the longer half way", trans_width(&t, "d"), 200, 1);
    trans_frame(&t, 500 + 250);
    close_trans(&t);
}

static void transition_change_cases(void)
{
    Trans t;
    // 4b: reversed at a quarter (Chrome c04's shape): from its value now
    // back, shortened to a quarter of the duration.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 250);
    expect_near("transitions: a quarter of the way", trans_opacity(&t, "a"), 750, 1);
    trans_set(&t, "a", "class", "", 250);
    expect_near("transitions: a reversal starts where it is", trans_opacity(&t, "a"), 750, 1);
    trans_frame(&t, 250);
    trans_frame(&t, 375);
    expect_near("transitions: reversed in a quarter of the time", trans_opacity(&t, "a"), 875, 1);
    trans_frame(&t, 500);
    expect_int("transitions: reversed home", trans_opacity(&t, "a"), 1000);
    flow_transition_counts_t c = trans_counts(&t);
    expect_int("transitions: the reversed one cancelled", (long)c.cancelled, 1);
    expect_int("transitions: the reversal finished", (long)c.finished, 1);
    close_trans(&t);

    // 4b twice: a reversal reversed half way home is a reversal too (its
    // reversing-adjusted start is the first one's end), shortened by its
    // own progress and factor: 0.5 x 0.25 + 1 - 0.25 = 0.875, so 875 ms
    // from 0.875 to 0.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 250);
    trans_set(&t, "a", "class", "", 250);
    trans_frame(&t, 250);
    trans_frame(&t, 375);
    expect_near("transitions: half way home", trans_opacity(&t, "a"), 875, 1);
    trans_set(&t, "a", "class", "off", 375);
    trans_frame(&t, 375);
    trans_frame(&t, 812);
    expect_near("transitions: a second reversal is shortened by both factors", trans_opacity(&t, "a"), 438, 2);
    close_trans(&t);

    // Rule 2: a finished record whose end is no longer the value leaves the
    // element's completed transitions at the event that changes it, and is
    // kept, superseded, until a frame's update has seen it end: its end is
    // owed. Its end is the new transition's start, and it lays nothing
    // after; the layout after the frame that settles it leaves it out.
    trans_open(&t, TR_STYLE "#a{transition:opacity 100ms linear}#a.off{opacity:0}#a.off.half{opacity:.5}</style>"
                            "<div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_set(&t, "a", "class", "off half", 150);
    expect_int("transitions: a finished record superseded before a frame saw it is kept",
               f_timeline_records(t.m.tl), 2);
    expect_int("transitions: the new one starts from the superseded one's end", trans_opacity(&t, "a"), 0);
    trans_frame(&t, 166);
    expect_near("transitions: and runs from it", trans_opacity(&t, "a"), 0, 1);
    trans_frame(&t, 216);
    expect_int("transitions: the layout after the frame that saw it end leaves it out",
               f_timeline_records(t.m.tl), 1);
    expect_near("transitions: the new one half way", trans_opacity(&t, "a"), 250, 1);
    close_trans(&t);
    // A superseded record kept lays nothing: superseded by a change that
    // starts nothing (its value jumps to .5), the next change before a
    // frame starts from .5, not from the superseded one's end.
    trans_open(&t, TR_STYLE "#a{transition:opacity 100ms linear}#a.off{opacity:0}"
                            "#a.off.none{opacity:.5;transition:none}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_set(&t, "a", "class", "off none", 150);
    expect_int("transitions: superseded by a change that starts nothing, kept", f_timeline_records(t.m.tl), 1);
    trans_set(&t, "a", "class", "off", 155);
    expect_int("transitions: a superseded record lays nothing into the next change", trans_opacity(&t, "a"), 500);
    close_trans(&t);

    // Turned off, born finished at its end: an event before a frame has
    // seen it compares from that end and starts nothing more.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    t.m.p.env.animations_off = true;
    trans_set(&t, "a", "class", "off", 0);
    trans_set(&t, "a", "title", "x", 5);
    expect_int("transitions: born finished lays its end", (long)trans_counts(&t).started, 1);
    close_trans(&t);

    // An animation on screen that a change removes: its value is not
    // compared with the value under it.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear;animation:fade 10s linear}#a.still{animation:none}"
                            "@keyframes fade{from{opacity:0}to{opacity:0}}</style><div id=a></div>", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 100);
    trans_set(&t, "a", "class", "still", 200);
    expect_int("transitions: what an animation on screen set starts nothing", (long)trans_counts(&t).started, 0);
    close_trans(&t);

    // 4a (Chrome c08): written back before a frame, it is cancelled at its
    // start value and nothing starts.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_set(&t, "a", "class", "", 10);
    expect_int("transitions: written back is the start value", trans_opacity(&t, "a"), 1000);
    c = trans_counts(&t);
    expect_int("transitions: written back starts no second", (long)c.started, 1);
    expect_int("transitions: written back leaves none live", c.live, 0);
    trans_frame(&t, 20);
    expect_int("transitions: the cancel is counted at the update", (long)trans_counts(&t).cancelled, 1);
    close_trans(&t);

    // 4c: retargeted half way to a third value, from where it is, the
    // whole duration.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}#a.mid{opacity:0.2}</style>"
                            "<div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    trans_set(&t, "a", "class", "mid", 500);
    trans_frame(&t, 500);
    trans_frame(&t, 1000);
    expect_near("transitions: retargeted from where it was", trans_opacity(&t, "a"), 350, 1);
    close_trans(&t);

    // Rule 3 (Chrome c05): the property leaves the list; rule 5: a change
    // of duration alone leaves it running.
    trans_open(&t, TR_STYLE "#a,#b{transition:opacity 1s linear}.off{opacity:0}#a.off.none{transition:none}"
                            "#b.off.slow{transition-duration:3s}</style><div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_set(&t, "b", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 250);
    trans_set(&t, "a", "class", "off none", 250);
    trans_set(&t, "b", "class", "off slow", 250);
    expect_int("transitions: leaving the list jumps to the value", trans_opacity(&t, "a"), 0);
    trans_frame(&t, 500);
    expect_near("transitions: a new duration leaves it running", trans_opacity(&t, "b"), 500, 1);
    expect_int("transitions: leaving the list cancels", (long)trans_counts(&t).cancelled, 1);
    close_trans(&t);

    // A pair that does not interpolate (Chrome c17: auto to a length)
    // starts nothing; nor does a property a live animation sets (c10:
    // `all` beside an animation of opacity moves the width alone).
    trans_open(&t, TR_STYLE "#a{transition:width 1s linear;width:auto}#a.off{width:50px}"
                            "#b{transition:all 1s linear;animation:spin 10s linear}#b.off{opacity:0.5;width:300px}"
                            "@keyframes spin{from{opacity:0}to{opacity:1}}</style>"
                            "<div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    expect_int("transitions: auto to a length starts nothing", (long)trans_counts(&t).started, 0);
    trans_set(&t, "b", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    expect_int("transitions: auto to a length jumps", trans_width(&t, "a"), 50);
    expect_near("transitions: beside an animation the width moves", trans_width(&t, "b"), 200, 1);
    expect_int("transitions: one started beside an animation", (long)trans_counts(&t).started, 1);
    close_trans(&t);
}

// The face's ticks stopped alone (§ 10): what a layout then finishes is the
// transitions of an element whose whole motion ticks, those it starts and
// less those it cancels; and what flow_transitions_shown finds before and
// after one.
static void trans_ticks_stopped_cases(void)
{
    static const char *const ids[] = {"a", "b", "c", "d", "e", "f", "g"};
    Trans t;
    // `a` ticks; `b` lays out; `c` has one of each; `d`'s own animation
    // lays out, `e`'s ticks; `f` keeps the one that ticks of its two, `g`
    // is given one that lays out beside the one it has.
    trans_open(&t, TR_STYLE "@keyframes m{to{margin-left:50px}}@keyframes s{to{transform:scale(2)}}"
                            "#a,#d,#e{transition:opacity 1s linear}#b{transition:width 1s linear}"
                            "#c,#f,#g{transition:opacity 1s linear,width 1s linear}"
                            "#d{animation:m 9s linear}#e{animation:s 9s linear}"
                            ".off{opacity:0}#b.off,#c.off,#f.off,#g.two{width:200px}#g.two{opacity:0}"
                            "#f.one{opacity:0;width:200px;transition-property:opacity}</style>"
                            "<div id=a></div><div id=b></div><div id=c></div><div id=d></div>"
                            "<div id=e></div><div id=f></div><div id=g></div>", 0);
    expect("transitions: none is shown at first", !flow_transitions_shown(t.m.tree, false), NULL);
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
        trans_set(&t, ids[i], "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    expect("transitions: running, they are shown", flow_transitions_shown(t.m.tree, false) &&
                                                       flow_transitions_shown(t.m.tree, true), NULL);
    t.m.p.env.ticks_stopped = true;
    // Read before another layout, which would find the cancelled one gone.
    trans_set(&t, "f", "class", "one", 500);
    expect_int("transitions: ticks stopped, the one that lays out cancelled", trans_opacity(&t, "f"), 0);
    trans_set(&t, "g", "class", "two", 500);
    expect_int("transitions: ticks stopped, one that ticks is at its end", trans_opacity(&t, "a"), 0);
    expect_near("transitions: ticks stopped, one that lays out goes on", trans_width(&t, "b"), 150, 1);
    expect_near("transitions: ticks stopped, one of each goes on", trans_opacity(&t, "c"), 500, 1);
    expect_near("transitions: ticks stopped, an animation that lays out keeps it going", trans_opacity(&t, "d"), 500,
                1);
    expect_int("transitions: ticks stopped, an animation that ticks does not", trans_opacity(&t, "e"), 0);
    // `g`'s opacity was finished by the layout before the one that gave it
    // a width.
    expect_int("transitions: ticks stopped, a width starts beside a finished one", trans_width(&t, "g"), 100);
    expect("transitions: ticks stopped, what ticks is over and the rest is shown",
           !flow_transitions_shown(t.m.tree, true) && flow_transitions_shown(t.m.tree, false), NULL);
    trans_frame(&t, 700);
    expect_near("transitions: ticks stopped, the rest goes on by layouts", trans_width(&t, "b"), 170, 1);
    t.m.p.env.ticks_stopped = false;
    close_trans(&t);

    // A width started beside an opacity that runs, in the layout that finds
    // the ticks stopped, makes the element lay out: neither is finished.
    // And a change that starts one of each.
    trans_open(&t, TR_STYLE "#a,#b{transition:opacity 1s linear,width 1s linear}.off{opacity:0}"
                            "#a.two,#b.two{opacity:0;width:200px}</style><div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    t.m.p.env.ticks_stopped = true;
    trans_set(&t, "a", "class", "two", 500);
    expect_near("transitions: ticks stopped, a width begun beside it keeps it going", trans_opacity(&t, "a"), 500, 1);
    trans_set(&t, "b", "class", "off", 500);
    expect_int("transitions: ticks stopped, one that ticks is born finished", trans_opacity(&t, "b"), 0);
    expect_int("transitions: ticks stopped, it is counted so", (long)trans_counts(&t).born_finished, 1);
    trans_set(&t, "b", "class", "", 500);
    trans_set(&t, "b", "class", "two", 500);
    expect_int("transitions: ticks stopped, one of each is not", trans_opacity(&t, "b"), 1000);
    t.m.p.env.ticks_stopped = false;
    close_trans(&t);

    // One its clock took past its end since the tree was laid out is shown
    // short of it still, reported or not, until a layout finishes it.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 900);
    flow_timeline_settle(t.m.tl, 1200);
    expect_int("transitions: past its end, no more is live", trans_counts(&t).live, 0);
    expect("transitions: past its end, it is shown short of it", flow_transitions_shown(t.m.tree, true), NULL);
    t.m.p.env.transitions_finish = true;
    trans_layout(&t, 1200, true);
    t.m.p.env.transitions_finish = false;
    expect("transitions: laid out, it is not", !flow_transitions_shown(t.m.tree, false), NULL);
    expect_int("transitions: laid out, its end is", trans_opacity(&t, "a"), 0);
    expect("transitions: over by its own clock, that layout did not end it", !t.ended, NULL);
    close_trans(&t);

    // Which layouts end one at once: those asked to that find one under
    // way or start one, each asked of its own tree.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#b{transition:width 1s linear}.off{opacity:0}"
                            "#b.off{width:200px}</style><div id=a></div><div id=b></div>", 0);
    t.m.p.env.ticks_stopped = true;
    trans_set(&t, "b", "class", "off", 0);
    expect("transitions: ticks stopped, a width started is not ended", !t.ended, NULL);
    trans_set(&t, "a", "class", "off", 0);
    expect("transitions: ticks stopped, one that ticks is ended as it starts", t.ended && t.ended_ticks, NULL);
    expect("transitions: once its tree is shown, there is nothing to ask",
           !flow_transitions_ended(t.m.tree, false) && !flow_transitions_ended(t.m.tree, true), NULL);
    trans_layout(&t, 0, true);
    expect("transitions: a layout after it ended none", !t.ended, NULL);
    t.m.p.env.ticks_stopped = false;
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    expect("transitions: one that runs on is not ended", !t.ended && trans_width(&t, "b") == 150, NULL);
    t.m.p.env.transitions_finish = true;
    trans_layout(&t, 500, true);
    expect("transitions: one under way is ended by the layout asked to", t.ended && trans_width(&t, "b") == 200, NULL);
    t.m.p.env.transitions_finish = false;
    expect("transitions: no tree ended any", !flow_transitions_ended(NULL, false), NULL);
    close_trans(&t);

    // Every one ended, and the ticks stopped too: the ticks' are those they
    // end by themselves, one under way or one that starts.
    trans_open(&t, TR_STYLE "#a,#c{transition:opacity 1s linear}#b,#d{transition:width 1s linear}"
                            "#e{transition:opacity 1s linear,width 1s linear}.off{opacity:0;width:200px}</style>"
                            "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div>", 0);
    trans_set(&t, "b", "class", "off", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 500);
    t.m.p.env.transitions_finish = t.m.p.env.ticks_stopped = true;
    trans_layout(&t, 500, true);
    expect("transitions: both stopped, a width under way is not the ticks'", t.ended && !t.ended_ticks, NULL);
    trans_set(&t, "d", "class", "off", 500);
    expect("transitions: both stopped, nor is a width that starts", t.ended && !t.ended_ticks, NULL);
    trans_set(&t, "e", "class", "off", 500);
    expect("transitions: both stopped, nor one of each", t.ended && !t.ended_ticks, NULL);
    trans_set(&t, "c", "class", "off", 500);
    expect("transitions: both stopped, one that ticks is both's", t.ended && t.ended_ticks, NULL);
    t.m.p.env.transitions_finish = t.m.p.env.ticks_stopped = false;
    trans_set(&t, "a", "class", "off", 500);
    trans_frame(&t, 500);
    trans_frame(&t, 700);
    t.m.p.env.transitions_finish = t.m.p.env.ticks_stopped = true;
    trans_layout(&t, 700, true);
    expect("transitions: both stopped, and one that ticks under way", t.ended && t.ended_ticks, NULL);
    // A layout that does not compare ends what runs too, by the ticks'
    // stop alone or by both.
    for (int both = 0; both < 2; both++) {
        t.m.p.env.transitions_finish = t.m.p.env.ticks_stopped = false;
        trans_set(&t, both ? "c" : "a", "class", "", 700);
        trans_frame(&t, 700);
        trans_frame(&t, 800);
        expect("transitions: one that ticks is under way", !t.ended && !t.ended_ticks, NULL);
        t.m.p.env.transitions_finish = both != 0;
        t.m.p.env.ticks_stopped = true;
        trans_layout(&t, 800, false);
        expect(both ? "transitions: both stopped, a layout that does not compare ends it, both's"
                    : "transitions: ticks stopped, a layout that does not compare ends it", t.ended && t.ended_ticks, NULL);
    }
    t.m.p.env.ticks_stopped = false;
    trans_set(&t, "a", "class", "off", 700);
    expect("transitions: the ticks running, none is theirs", t.ended && !t.ended_ticks, NULL);
    t.m.p.env.transitions_finish = false;
    close_trans(&t);
}

static void transition_life_cases(void)
{
    Trans t;
    // display: none cancels (Chrome c06); from none to shown with a change
    // starts nothing (c07); an element removed cancels (c19).
    trans_open(&t, TR_STYLE "#a,#b,#c{transition:opacity 1s linear}.off{opacity:0}.gone{display:none}</style>"
                            "<div id=a></div><div id=b class=gone></div><div id=c></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_set(&t, "c", "class", "off", 0);
    trans_frame(&t, 0);
    trans_set(&t, "a", "class", "off gone", 100);
    trans_set(&t, "b", "class", "off", 100);
    expect_int("transitions: from none starts nothing", trans_opacity(&t, "b"), 0);
    os64_html_node_t *c = (os64_html_node_t *)motion_find(t.m.p.doc->document, "c");
    os64_html_remove(t.m.p.doc, c);
    expect("transitions: the cascade follows the removal", garb_cascade_update(t.m.p.cascade), NULL);
    os64_page_t *page = os64_page_rebuild(t.m.p.page);
    expect("transitions: the model follows the removal", page != NULL, NULL);
    os64_page_free(t.m.p.page);
    t.m.p.page = page;
    trans_layout(&t, 200, true);
    flow_transition_counts_t n = trans_counts(&t);
    expect_int("transitions: none and removal leave none live", n.live, 0);
    trans_frame(&t, 200);
    expect_int("transitions: none and removal cancel", (long)trans_counts(&t).cancelled, 2);
    trans_frame(&t, 300);
    expect_int("transitions: seen, the cancelled records are gone", f_timeline_records(t.m.tl), 0);
    expect_int("transitions: seen, each cancel is counted once", (long)trans_counts(&t).cancelled, 2);
    close_trans(&t);

    // Hidden just after its end, before a frame's update saw it end: it
    // finished, so it is kept finished, not cancelled, until a frame sees
    // its end, and goes at the layout after.
    trans_open(&t, TR_STYLE "#a{transition:opacity 100ms linear}.off{opacity:0}.gone{display:none}</style>"
                            "<div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    trans_set(&t, "a", "class", "off gone", 105);
    flow_css_transition_t hid;
    expect("transitions: hidden after its end, it is kept",
           flow_timeline_transitions(t.m.tl) == 1 && flow_timeline_transition_at(t.m.tl, 0, &hid) &&
               hid.state != FLOW_TRANSITION_CANCELLED, NULL);
    trans_frame(&t, 116);
    expect_int("transitions: hidden after its end, it is seen finished", (long)trans_counts(&t).finished, 1);
    expect_int("transitions: and not cancelled", (long)trans_counts(&t).cancelled, 0);
    trans_frame(&t, 132);
    expect_int("transitions: and goes at the layout after", f_timeline_records(t.m.tl), 0);
    close_trans(&t);

    // A layout that is no style change event (a parser's sheet, a zoom
    // without the finish) starts nothing and carries the running on.
    trans_open(&t, TR_STYLE "#a,#b{transition:opacity 1s linear}.off{opacity:0}</style>"
                            "<div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    os64_html_set_attr(t.m.p.doc, (os64_html_node_t *)motion_find(t.m.p.doc->document, "b"), "class", "off", 3);
    expect("transitions: the cascade follows the sheet", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 250, false);
    expect_int("transitions: no event jumps", trans_opacity(&t, "b"), 0);
    expect_near("transitions: no event carries the running", trans_opacity(&t, "a"), 750, 1);
    close_trans(&t);

    // Animations off: born finished at the end value; turned off while one
    // runs, it finishes at once; a zoom's finish does the same.
    trans_open(&t, TR_STYLE "#a,#b{transition:opacity 1s linear}.off{opacity:0}</style>"
                            "<div id=a></div><div id=b></div>", 0);
    t.m.p.env.animations_off = true;
    trans_set(&t, "a", "class", "off", 0);
    expect_int("transitions: born finished shows the end", trans_opacity(&t, "a"), 0);
    flow_transition_counts_t f = trans_counts(&t);
    expect_int("transitions: born finished counted", (long)f.born_finished, 1);
    expect_int("transitions: born finished is not live", f.live, 0);
    trans_frame(&t, 10);
    expect_int("transitions: born finished ends at the update", (long)trans_counts(&t).finished, 1);
    t.m.p.env.animations_off = false;
    trans_set(&t, "b", "class", "off", 20);
    trans_frame(&t, 20);
    t.m.p.env.transitions_finish = true;
    trans_layout(&t, 100, false);
    t.m.p.env.transitions_finish = false;
    expect_int("transitions: a zoom finishes it", trans_opacity(&t, "b"), 0);
    expect_int("transitions: a zoom leaves none live", trans_counts(&t).live, 0);
    // Its end is the layout's time: a clock the page reads off its start is
    // then at its duration.
    flow_css_transition_t ended;
    expect("transitions: one finished at once ends at the layout that finished it",
           flow_timeline_transitions(t.m.tl) == 1 && flow_timeline_transition_at(t.m.tl, 0, &ended) &&
               ended.state == FLOW_TRANSITION_FINISHED && ended.start_ms == 100 - 1000,
           NULL);
    close_trans(&t);
    trans_ticks_stopped_cases();

    // A layout that does not compare outdates a record whose end is no
    // longer its element's value, which then lays nothing into the next
    // event's before-change style. A zoom finishes a width at its end in
    // the old zoom's pixels, while the element is twice that now: seen by
    // a frame, the next event starts nothing from the old end.
    trans_open(&t, TR_STYLE "#a{transition:width 1s linear}#a.wide{width:200px}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "wide", 0);
    trans_frame(&t, 0);
    trans_frame(&t, 250);
    expect_near("transitions: a width a quarter of the way", trans_width(&t, "a"), 125, 1);
    t.m.p.env.transitions_finish = true;
    t.m.p.env.zoom = 2000;
    trans_layout(&t, 300, false);
    t.m.p.env.transitions_finish = false;
    flow_timeline_settle(t.m.tl, 300);
    expect_int("transitions: zoomed, the width is the new zoom's", trans_width(&t, "a"), 400);
    trans_frame(&t, 400);
    expect_int("transitions: after a zoom the old end starts nothing", (long)trans_counts(&t).started, 1);
    expect_int("transitions: after a zoom the width stays", trans_width(&t, "a"), 400);
    close_trans(&t);

    // A parser's sheet lands past a record's end, before a frame has seen
    // it finish, and changes the value: its tree shows the sheet's, and
    // once seen the next event starts nothing from the old end.
    trans_open(&t, TR_STYLE "#a{transition:opacity 100ms linear}.off{opacity:0}.off.half{opacity:0.5}</style>"
                            "<div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    os64_html_set_attr(t.m.p.doc, (os64_html_node_t *)motion_find(t.m.p.doc->document, "a"), "class", "off half",
                       8);
    expect("transitions: the cascade follows the sheet", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 150, false);
    flow_timeline_settle(t.m.tl, 150);
    expect_int("transitions: past its end, the sheet's value", trans_opacity(&t, "a"), 500);
    trans_frame(&t, 200);
    expect_int("transitions: after the sheet the old end starts nothing", (long)trans_counts(&t).started, 1);
    expect_int("transitions: after the sheet the value stays", trans_opacity(&t, "a"), 500);
    close_trans(&t);

    // The sheet lands while the record runs: it is not left finished, so
    // not outdated, and the next event compares from its value then (400
    // ms in, 600), retargeting to the sheet's half.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}.off{opacity:0}.off.half{opacity:0.5}</style>"
                            "<div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_frame(&t, 0);
    os64_html_set_attr(t.m.p.doc, (os64_html_node_t *)motion_find(t.m.p.doc->document, "a"), "class", "off half",
                       8);
    expect("transitions: the cascade follows the sheet", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 250, false);
    trans_frame(&t, 400);
    expect_int("transitions: a sheet over a running one retargets from its value then", trans_opacity(&t, "a"),
               600);
    expect_int("transitions: and starts one more", (long)trans_counts(&t).started, 2);
    close_trans(&t);

    // The tree on screen last laid out halfway: a layout past the end, seen
    // by a frame's update (#a) or not yet (#b), compares from the end value,
    // not from the half the tree holds, and starts nothing more.
    trans_open(&t, TR_STYLE "#a{transition:opacity 100ms linear}#b{transition:opacity 110ms linear}"
                            ".off{opacity:0}</style><div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "off", 0);
    trans_set(&t, "b", "class", "off", 0);
    trans_frame(&t, 0);
    trans_layout(&t, 50, true);
    expect_near("transitions: halfway on screen", trans_opacity(&t, "a"), 500, 1);
    flow_timeline_settle(t.m.tl, 105);
    trans_layout(&t, 130, true);
    flow_transition_counts_t e = trans_counts(&t);
    expect_int("transitions: a layout past the end starts nothing", (long)e.started, 2);
    expect_int("transitions: past the end, seen, it shows the end", trans_opacity(&t, "a"), 0);
    expect_int("transitions: past the end, unseen, it shows the end", trans_opacity(&t, "b"), 0);
    flow_timeline_settle(t.m.tl, 130);
    expect_int("transitions: past the end and seen, none live", trans_counts(&t).live, 0);
    close_trans(&t);
}

// ── The listing for the events (TRANSITIONS.md §§ 7, 8, T3) ─────────────
//
// What the host hands libdom: the records in composite order, elements in
// tree order whichever was changed first, each element's by the change
// that made them, then by name (Chrome sends the ends so, t3 o01 to o05),
// a removed element's cancelled after them; and each record's clock.

// The listing as "id:property:state" words, `|` between elements.
static void trans_listing(const Trans *t, char *out, size_t cap)
{
    size_t k = 0;
    out[0] = '\0';
    const os64_html_node_t *last = NULL;
    for (int32_t i = 0; i < flow_timeline_transitions(t->m.tl); i++) {
        flow_css_transition_t r;
        if (!flow_timeline_transition_at(t->m.tl, i, &r))
            break;
        const os64_html_attr_t *id = os64_html_attr(r.node, "id");
        k += (size_t)snprintf(out + k, cap - k, "%s%s:%.*s:%d", i == 0 ? "" : last != r.node ? "|" : " ",
                              id != NULL && id->value != NULL ? id->value : "?", (int)r.property_len, r.property,
                              (int)r.state);
        last = r.node;
        if (k >= cap)
            break;
    }
}

static void transition_listing_cases(void)
{
    Trans t;
    char got[512];
    trans_open(&t, TR_STYLE "div{transition:opacity 1s linear,width 1s linear,color 1s linear}"
                            ".on{opacity:0;width:50px;color:rgb(255,0,0)}.bg{background-color:rgb(0,0,255);"
                            "transition:opacity 1s linear,width 1s linear,color 1s linear,background-color 1s linear}"
                            "</style><div id=a></div><div id=b></div><div id=c></div>", 0);
    expect_int("transitions: listing: none before a change", flow_timeline_transitions(t.m.tl), 0);
    // c, then a, then b, in one change.
    const char *order[] = {"c", "a", "b"};
    for (int i = 0; i < 3; i++)
        os64_html_set_attr(t.m.p.doc, (os64_html_node_t *)motion_find(t.m.p.doc->document, order[i]), "class", "on",
                           2);
    expect("transitions: listing: the cascade follows", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 100, true);
    trans_listing(&t, got, sizeof(got));
    expect("transitions: listing: tree order, then by name, all pending",
           !strcmp(got, "a:color:0 a:opacity:0 a:width:0|b:color:0 b:opacity:0 b:width:0|c:color:0 c:opacity:0 "
                        "c:width:0"),
           got);
    flow_css_transition_t r;
    expect("transitions: listing: a pending one has no start",
           flow_timeline_transition_at(t.m.tl, 0, &r) && !r.started && r.made_ms == 100 && r.active_ms == 1000 &&
               r.delay_ms == 0 && !r.reported,
           NULL);
    (void)flow_timeline_ready(t.m.tl, 116);
    expect("transitions: listing: the frame gives its start",
           flow_timeline_transition_at(t.m.tl, 0, &r) && r.started && r.start_ms == 116 &&
               r.state == FLOW_TRANSITION_RUNNING,
           NULL);
    // A later change of a: its new longhand after its older ones, whatever
    // its name.
    os64_html_set_attr(t.m.p.doc, (os64_html_node_t *)motion_find(t.m.p.doc->document, "a"), "class", "on bg", 5);
    expect("transitions: listing: the cascade follows a", garb_cascade_update(t.m.p.cascade), NULL);
    trans_layout(&t, 200, true);
    trans_listing(&t, got, sizeof(got));
    expect("transitions: listing: a later change after the earlier",
           !strcmp(got, "a:color:1 a:opacity:1 a:width:1 a:background-color:0|b:color:1 b:opacity:1 b:width:1|"
                        "c:color:1 c:opacity:1 c:width:1"),
           got);
    // b removed: its records cancelled, after the rest.
    os64_html_node_t *b = (os64_html_node_t *)motion_find(t.m.p.doc->document, "b");
    os64_html_remove(t.m.p.doc, b);
    expect("transitions: listing: the cascade follows the removal", garb_cascade_update(t.m.p.cascade), NULL);
    os64_page_t *page = os64_page_rebuild(t.m.p.page);
    expect("transitions: listing: the model follows the removal", page != NULL, NULL);
    os64_page_free(t.m.p.page);
    t.m.p.page = page;
    trans_layout(&t, 300, true);
    trans_listing(&t, got, sizeof(got));
    expect("transitions: listing: a removed element's cancelled, last",
           !strcmp(got, "a:color:1 a:opacity:1 a:width:1 a:background-color:0|c:color:1 c:opacity:1 c:width:1|"
                        "b:color:3 b:opacity:3 b:width:3"),
           got);
    expect("transitions: listing: a cancel's time and start",
           flow_timeline_transition_at(t.m.tl, 7, &r) && r.state == FLOW_TRANSITION_CANCELLED && r.started &&
               r.start_ms == 116 && r.cancel_ms == 300,
           NULL);
    // Settled: still listed, seen, until the next layout drops it.
    flow_timeline_settle(t.m.tl, 300);
    expect("transitions: listing: a settled one says so",
           flow_timeline_transition_at(t.m.tl, 7, &r) && r.reported, NULL);
    trans_layout(&t, 310, true);
    expect_int("transitions: listing: the next layout drops it", flow_timeline_transitions(t.m.tl), 7);
    close_trans(&t);
}

// ── What an ancestor's motion hands down (Transitions 1 § 3) ────────────
//
// An after-change style inherits from the parent's after-change style. A
// parent's CSS animation is in both of a child's styles at the event's
// time, so a child that inherits it starts nothing however many frames
// lay it out; a parent's transition is left out of the parent's
// after-change style, so the child that inherits it runs a transition of
// its own to the parent's end value (Chrome t4 p02: the child at blue by
// 300 ms while the parent is not), and once it ends and is dropped it
// shows the parent's value again, which starts the next (p02: four runs by
// 1100 ms).

static int trans_red(const Trans *t, const char *id)
{
    const flow_style_t *s = moving_style(&t->m, id);
    return s != NULL ? (int)((s->color >> 16) & 0xff) : -1;
}

// Frames every 16 ms from `from` to `to`.
static void trans_frames(Trans *t, uint64_t from, uint64_t to)
{
    for (uint64_t now = from; now <= to; now += 16)
        trans_frame(t, now);
}

// ── An animation put on above, or taken off ─────────────────────────────
//
// What an element takes of an animation above changes like any other
// value at a style change: putting the animation on starts the element's
// transition once, and taking it off starts another; the frames between,
// the animation's time moving, start nothing (TRANSITIONS.md § 3, Chrome
// t14 p01, p02, p07, p09, p12, p13). A live record is left as it is when
// an animation arrives above it (p06), and what an element's own
// animation supplied never transitions (p05, p08), nor do the lengths
// its own font size's animation moves (p14). The lengths worked
// from a font size an animation moved start nothing when it is taken off,
// where Chrome starts one (§ 12, p10, p11).

#define TR_RED "@keyframes red{from,to{color:rgb(255,0,0)}}"

static void transition_put_on_cases(void)
{
    Trans t;
    // A colour animation put on the parent, then taken off.
    trans_open(&t, TR_STYLE TR_RED "#p{color:rgb(0,0,255)}#p.on{animation:red 10s}"
                            "#c{transition:color 1s linear}</style><div id=p><span id=c>x</span></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    expect_int("transitions: an animation put on above starts one", (long)trans_counts(&t).started, 1);
    trans_frames(&t, 32, 512);
    // Started at the frame after, 32 ms: 480 ms in at 512.
    expect_near("transitions: the child runs to the animation's colour", trans_red(&t, "c"), 122, 2);
    trans_frames(&t, 528, 1200);
    expect_int("transitions: the animation's frames start nothing more", (long)trans_counts(&t).started, 1);
    expect_int("transitions: the child shows the parent's animation", trans_red(&t, "c"), 255);
    trans_set(&t, "p", "class", "", 1208);
    expect_int("transitions: an animation taken off above starts one", (long)trans_counts(&t).started, 2);
    expect_int("transitions: the child starts from the animation's colour", trans_red(&t, "c"), 255);
    trans_frames(&t, 1216, 1696);
    expect_near("transitions: and runs to the parent's own", trans_red(&t, "c"), 133, 2);
    close_trans(&t);

    // Put on above beside an animation already on there, of another
    // longhand: what was attached on screen does not hide the new one's.
    trans_open(&t, TR_STYLE TR_RED "@keyframes ls{from,to{letter-spacing:2px}}#p{color:rgb(0,0,255);"
                            "animation:ls 10s}#p.on{animation:ls 10s,red 10s}#c{transition:color 1s linear}"
                            "</style><div id=p><span id=c>x</span></div>", 0);
    trans_frames(&t, 16, 48);
    trans_set(&t, "p", "class", "on", 56);
    expect_int("transitions: one put on above beside another starts one", (long)trans_counts(&t).started, 1);
    close_trans(&t);

    // Taken off two levels up, through a parent with no transition.
    trans_open(&t, TR_STYLE TR_RED "#p{color:rgb(0,0,255)}#p.on{animation:red 10s}"
                            "#c{transition:color 1s linear}</style>"
                            "<div id=p class=on><div id=m><span id=c>x</span></div></div>", 0);
    trans_frames(&t, 16, 48);
    expect_int("transitions: an animation on above from the first layout starts nothing",
               (long)trans_counts(&t).started, 0);
    trans_set(&t, "p", "class", "", 56);
    expect_int("transitions: an animation taken off two levels up starts one", (long)trans_counts(&t).started, 1);
    trans_frames(&t, 64, 544);
    expect_near("transitions: the grandchild runs to the parent's own colour", trans_red(&t, "c"), 133, 2);
    close_trans(&t);
    // The parent between transitioning too: both start (p12).
    trans_open(&t, TR_STYLE TR_RED "#p{color:rgb(0,0,255)}#p.on{animation:red 10s}"
                            "#m,#c{transition:color 1s linear}</style>"
                            "<div id=p class=on><div id=m><span id=c>x</span></div></div>", 0);
    trans_frames(&t, 16, 48);
    trans_set(&t, "p", "class", "", 56);
    expect_int("transitions: taken off two levels up, the parent between starts one too",
               (long)trans_counts(&t).started, 2);
    close_trans(&t);

    // Its own animation taken off over its own transition: nothing
    // starts, its own colour at once (p08).
    trans_open(&t, TR_STYLE TR_RED "#a{color:rgb(0,0,255);transition:color 1s linear}#a.on{animation:red 10s}"
                            "</style><div id=a class=on>x</div>", 0);
    trans_frames(&t, 16, 48);
    trans_set(&t, "a", "class", "", 56);
    expect_int("transitions: its own animation taken off starts nothing", (long)trans_counts(&t).started, 0);
    expect_int("transitions: and shows its own colour at once", trans_red(&t, "a"), 0);
    close_trans(&t);

    // An animation above replaced by another on the same property: the
    // longhand is supplied before and now, so it is taken for a tick and
    // the child jumps (Chrome t14 p15 starts one, Firefox jumps; § 12 and
    // the DEBTS.md row "An animation above replaced by another on the same
    // property starts no transition in the element that takes it", whose
    // fix makes this case start one).
    trans_open(&t, TR_STYLE TR_RED "@keyframes blue2{from,to{color:rgb(0,0,200)}}#p{color:rgb(0,0,255)}"
                            "#p.on{animation:red 10s}#p.swap{animation:blue2 10s}#c{transition:color 1s linear}"
                            "</style><div id=p class=on><span id=c>x</span></div>", 0);
    trans_frames(&t, 16, 48);
    trans_set(&t, "p", "class", "swap", 56);
    trans_frames(&t, 64, 512);
    expect_int("transitions: an animation above replaced on the same property starts nothing",
               (long)trans_counts(&t).started, 0);
    expect_int("transitions: and the child shows the replacement's value at once", trans_red(&t, "c"), 0);
    close_trans(&t);

    // An animation whose first value is the child's own, put on above:
    // no change at the style change, and its frames start nothing (p04:
    // Chrome starts one at the first frame, § 12).
    trans_open(&t, TR_STYLE "@keyframes tored{to{color:rgb(255,0,0)}}#p{color:rgb(0,0,255)}"
                            "#p.on{animation:tored 1s linear}#c{transition:color 1s linear}</style>"
                            "<div id=p><span id=c>x</span></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    trans_frames(&t, 32, 512);
    expect_int("transitions: an animation from the child's own value starts nothing",
               (long)trans_counts(&t).started, 0);
    expect_int("transitions: the child follows the parent's animation", trans_red(&t, "c"), trans_red(&t, "p"));
    close_trans(&t);

    // Put on above in a delay it does not fill: nothing changes at the
    // style change, and its first frame after the delay starts nothing.
    trans_open(&t, TR_STYLE TR_RED "#p{color:rgb(0,0,255)}#p.on{animation:red 10s 100ms}"
                            "#c{transition:color 1s linear}</style><div id=p><span id=c>x</span></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    trans_frames(&t, 32, 400);
    expect_int("transitions: an animation's delay ending above starts nothing", (long)trans_counts(&t).started, 0);
    expect_int("transitions: the child shows it", trans_red(&t, "c"), 255);
    close_trans(&t);

    // A brief animation put on above, ending with no fill: its end starts
    // nothing in the frame it comes. The record the put-on started is
    // reversed at the next frame, back to the parent's own colour, where
    // Chrome lets it run to its end and then shows that colour at once
    // (p13, § 12).
    trans_open(&t, TR_STYLE TR_RED "#p{color:rgb(0,0,255)}#p.on{animation:red 100ms}"
                            "#c{transition:color 1s linear}</style><div id=p><span id=c>x</span></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    trans_frames(&t, 32, 128);
    expect_int("transitions: an animation above ending with no fill starts nothing",
               (long)trans_counts(&t).started, 1);
    trans_frame(&t, 144);
    expect_int("transitions: the next frame reverses the put-on's record", (long)trans_counts(&t).started, 2);
    trans_frames(&t, 160, 1200);
    expect_int("transitions: past it, the parent's own colour", trans_red(&t, "c"), 0);
    expect_int("transitions: and nothing more started", (long)trans_counts(&t).started, 2);
    close_trans(&t);

    // Put on above while the child's transition of that colour runs: the
    // record is left, and runs on to its end beneath the animation's value
    // (p06).
    trans_open(&t, TR_STYLE TR_RED "#p{color:rgb(0,0,255)}#p.green{color:rgb(0,255,0)}"
                            "#p.green.on{animation:red 10s}#c{transition:color 1s linear}</style>"
                            "<div id=p><span id=c>x</span></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "green", 24);
    trans_frames(&t, 32, 256);
    trans_set(&t, "p", "class", "green on", 264);
    expect_int("transitions: an animation put on above a running transition starts nothing",
               (long)trans_counts(&t).started, 1);
    expect_int("transitions: the record runs on", trans_counts(&t).live, 1);
    trans_frames(&t, 272, 1104);
    expect_int("transitions: and ends", trans_counts(&t).live, 0);
    expect_int("transitions: having started nothing more", (long)trans_counts(&t).started, 1);
    close_trans(&t);

    // A font size's animation put on above: the lengths worked from it
    // start one; its frames, moving the font size on, start nothing;
    // taken off, they start nothing and stand at the font size's own at
    // once (§ 12).
    trans_open(&t, TR_STYLE "@keyframes fs{from{font-size:30px}to{font-size:40px}}#p{font-size:10px}"
                            "#p.on{animation:fs 10s linear}#c{width:10em;transition:width 1s linear}</style>"
                            "<div id=p><div id=c></div></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    expect_int("transitions: a font size's animation put on above starts one", (long)trans_counts(&t).started, 1);
    trans_frames(&t, 32, 512);
    expect_near("transitions: a length in em runs to the animated font size's", trans_width(&t, "c"), 196, 2);
    trans_frames(&t, 528, 1200);
    expect_int("transitions: the font size's frames start nothing more", (long)trans_counts(&t).started, 1);
    // 30 px and a tenth of 10 px a second, 1176 ms in.
    expect_near("transitions: a length in em under an animated font size", trans_width(&t, "c"), 311, 1);
    trans_set(&t, "p", "class", "", 1208);
    expect_int("transitions: a font size's animation taken off above starts nothing",
               (long)trans_counts(&t).started, 1);
    expect_int("transitions: its lengths stand at the font size's own at once", trans_width(&t, "c"), 100);
    close_trans(&t);
    // Taken off while the length's record runs: the record answers the
    // change as any does, reversed to the font size's own.
    trans_open(&t, TR_STYLE "@keyframes fs{from,to{font-size:30px}}#p{font-size:10px}#p.on{animation:fs 10s}"
                            "#c{width:10em;transition:width 1s linear}</style>"
                            "<div id=p><div id=c></div></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    trans_frames(&t, 32, 256);
    trans_set(&t, "p", "class", "", 264);
    expect_int("transitions: taken off while its length runs, the record is reversed",
               (long)trans_counts(&t).started, 2);
    trans_frames(&t, 272, 1104);
    expect_int("transitions: and the length ends at the font size's own", trans_width(&t, "c"), 100);
    close_trans(&t);

    // Its own font size's animation put on: its lengths in em start
    // nothing (p14, Chrome and Firefox both).
    trans_open(&t, TR_STYLE "@keyframes fs{from,to{font-size:30px}}#a{font-size:10px;width:10em;"
                            "transition:width 1s linear}#a.on{animation:fs 10s}</style><div id=a></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "a", "class", "on", 24);
    trans_frames(&t, 32, 200);
    expect_int("transitions: its own font size's animation starts nothing in its lengths",
               (long)trans_counts(&t).started, 0);
    close_trans(&t);

    // Put on above while the length's own transition runs: the record is
    // left, as a colour's is (p06).
    trans_open(&t, TR_STYLE "@keyframes fs{from,to{font-size:30px}}#p{font-size:10px}#p.on{animation:fs 10s}"
                            "#c{width:10em;transition:width 1s linear}#c.w{width:20em}</style>"
                            "<div id=p><div id=c></div></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "c", "class", "w", 24);
    trans_frames(&t, 32, 256);
    trans_set(&t, "p", "class", "on", 264);
    expect_int("transitions: a font size's animation put on above a running length starts nothing",
               (long)trans_counts(&t).started, 1);
    close_trans(&t);
    // Put on above in a delay it does not fill, and the root's the same:
    // the first frame after the delay starts nothing in the lengths.
    trans_open(&t, TR_STYLE "@keyframes fs{from,to{font-size:30px}}#p{font-size:10px}"
                            "#p.on{animation:fs 10s 100ms}#c{width:10em;transition:width 1s linear}</style>"
                            "<div id=p><div id=c></div></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "p", "class", "on", 24);
    trans_frames(&t, 32, 400);
    expect_int("transitions: a font size's delay ending above starts nothing", (long)trans_counts(&t).started, 0);
    expect_int("transitions: the length follows it", trans_width(&t, "c"), 300);
    close_trans(&t);
    trans_open(&t, "<!doctype html><html id=r><style>body{margin:0} div{width:100px;height:40px}"
                   "@keyframes fs{from,to{font-size:30px}}html{font-size:10px}html.on{animation:fs 10s 100ms}"
                   "body{font-size:16px}#c{width:10rem;transition:width 1s linear}</style><div id=c></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "r", "class", "on", 24);
    trans_frames(&t, 32, 400);
    expect_int("transitions: the root's font size delay ending starts nothing in rem",
               (long)trans_counts(&t).started, 0);
    expect_int("transitions: the length in rem follows it", trans_width(&t, "c"), 300);
    close_trans(&t);

    // The root's font size animation put on: a length in rem starts one,
    // then taken off, starts nothing.
    trans_open(&t, "<!doctype html><html id=r><style>body{margin:0} div{width:100px;height:40px}"
                   "@keyframes fs{from,to{font-size:30px}}html{font-size:10px}html.on{animation:fs 10s}"
                   "body{font-size:16px}#c{width:10rem;transition:width 1s linear}</style><div id=c></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "r", "class", "on", 24);
    expect_int("transitions: the root's font size animation put on starts one in rem",
               (long)trans_counts(&t).started, 1);
    trans_frames(&t, 32, 512);
    expect_near("transitions: a length in rem runs to the root's animated font size", trans_width(&t, "c"), 196, 2);
    trans_frames(&t, 528, 1200);
    expect_int("transitions: the root's frames start nothing more", (long)trans_counts(&t).started, 1);
    trans_set(&t, "r", "class", "", 1208);
    expect_int("transitions: the root's animation taken off starts nothing in rem",
               (long)trans_counts(&t).started, 1);
    expect_int("transitions: a length in rem stands at the root's own at once", trans_width(&t, "c"), 100);
    close_trans(&t);
}
#undef TR_RED

static void transition_inherit_cases(void)
{
    Trans t;
    trans_open(&t, TR_STYLE "@keyframes hue{from{color:rgb(255,0,0)}to{color:rgb(0,0,255)}}"
                            "#p{animation:hue 1s linear infinite}#c{transition:color 300ms linear}"
                            "</style><div id=p><span id=c>x</span></div>", 0);
    size_t spent = 0;
    for (uint64_t f = 1; f <= 60; f++) {
        size_t before = allocations;
        trans_frame(&t, f * 16);
        if (f > 30)
            spent += allocations - before;
    }
    expect_int("transitions: an animated parent starts nothing in its child over 60 frames",
               (long)trans_counts(&t).started, 0);
    expect_int("transitions: the child shows the parent's animated colour", trans_red(&t, "c"), trans_red(&t, "p"));
    close_trans(&t);
    // What its frames allocate is what the same page's allocate with the
    // child's transition on a longhand the parent does not move: the
    // parent's moving colour costs the child's transitions nothing a frame
    // (a record started would cost its block, and its timeline row).
    trans_open(&t, TR_STYLE "@keyframes hue{from{color:rgb(255,0,0)}to{color:rgb(0,0,255)}}"
                            "#p{animation:hue 1s linear infinite}#c{transition:background-color 300ms linear}"
                            "</style><div id=p><span id=c>x</span></div>", 0);
    size_t plain = 0;
    for (uint64_t f = 1; f <= 60; f++) {
        size_t before = allocations;
        trans_frame(&t, f * 16);
        if (f > 30)
            plain += allocations - before;
    }
    expect_int("transitions: an animated parent's child allocates nothing more a frame", (long)spent, (long)plain);
    close_trans(&t);

    // The same under a rule that transitions everything on every element.
    trans_open(&t, TR_STYLE "@keyframes hue{from{color:rgb(255,0,0)}to{color:rgb(0,0,255)}}"
                            "*{transition:all 300ms linear}#p{animation:hue 1s linear infinite}"
                            "</style><div id=p><span id=c>x<b id=g>y</b></span></div>", 0);
    for (uint64_t f = 1; f <= 60; f++)
        trans_frame(&t, f * 16);
    expect_int("transitions: all, an animated ancestor starts nothing below it", (long)trans_counts(&t).started, 0);
    close_trans(&t);

    // A child with a colour of its own hands that down, not the parent's.
    trans_open(&t, TR_STYLE "@keyframes hue{from{color:rgb(255,0,0)}to{color:rgb(0,0,255)}}"
                            "#p{animation:hue 1s linear infinite}#c{color:rgb(0,128,0)}#g{transition:color 300ms linear}"
                            "#c.on{color:rgb(9,9,9)}</style><div id=p><span id=c>x<b id=g>y</b></span></div>", 0);
    trans_frame(&t, 16);
    trans_set(&t, "c", "class", "on", 32);
    expect_int("transitions: a colour of its own between starts the grandchild's", (long)trans_counts(&t).started,
               1);
    close_trans(&t);

    // A transitioning parent: the child runs to the parent's end value.
    trans_open(&t, TR_STYLE "#p{transition:color 1s linear;color:rgb(255,0,0)}#p.to{color:rgb(0,0,255)}"
                            "#c{transition:color 300ms linear}</style><div id=p><span id=c>x</span></div>", 0);
    trans_set(&t, "p", "class", "to", 0);
    expect_int("transitions: a transitioning parent starts its child's at once", (long)trans_counts(&t).started, 2);
    long runs[5] = {0};
    int red[5] = {0};
    const uint64_t at[5] = {0, 150, 300, 600, 1100};
    for (uint64_t now = 16, k = 0; now <= 1104; now += 16) {
        trans_frame(&t, now);
        for (; k < 5 && at[k] <= now; k++) {
            runs[k] = (long)trans_counts(&t).started - 1;
            red[k] = trans_red(&t, "c");
        }
    }
    // Chrome's red, t4 p02 at the same times: 255 142 14 20 6, and its
    // runs 0 1 1 2 4 (a run event comes at the frame after the change,
    // which the started count does not wait for). yonder drops a finished
    // record at the layout after the frame that settles it, so its child
    // starts again a frame or two later than Chrome's: three runs by
    // 1100 ms where Chrome has four (TRANSITIONS.md § 12).
    char got[128];
    snprintf(got, sizeof(got), "runs %ld %ld %ld %ld %ld red %d %d %d %d %d", runs[0], runs[1], runs[2], runs[3],
             runs[4], red[0], red[1], red[2], red[3], red[4]);
    expect("transitions: a transitioning parent's child, run by run",
           !strcmp(got, "runs 1 1 1 2 3 red 255 133 10 35 0"), got);
    close_trans(&t);

    // A length in `em` moves with an animated font size above it (Codex
    // #921): not compared, so nothing starts, and it follows the font. The
    // middle element's font size is worked from its parent's, so it moves
    // too; the third box's own font size in px does not.
    trans_open(&t, TR_STYLE "@keyframes fs{from{font-size:10px}to{font-size:30px}}"
                            "#p{animation:fs 1s linear infinite}#m{font-size:1em}"
                            "#c,#d{width:10em;transition:width 1s linear}#d{font-size:20px}"
                            "</style><div id=p><div id=m><div id=c></div><div id=d></div></div></div>", 0);
    for (uint64_t f = 1; f <= 10; f++)
        trans_frame(&t, f * 16);
    expect_int("transitions: an animated font size above starts nothing in its lengths",
               (long)trans_counts(&t).started, 0);
    const flow_style_t *pf = moving_style(&t.m, "p");
    expect_near("transitions: a length in em follows the animated font size", trans_width(&t, "c"),
                pf != NULL ? pf->font_size * 10 / FLOW_UNITS_PER_PX : -1, 1);
    expect_int("transitions: a font size of its own is not moved", trans_width(&t, "d"), 200);
    close_trans(&t);

    // A transitioning font size above: the child's lengths are not compared
    // while it runs, and follow it; then the end, with nothing started.
    trans_open(&t, TR_STYLE "#p{transition:font-size 1s linear;font-size:10px}#p.big{font-size:30px}"
                            "#c{width:10em;transition:width 300ms linear}</style>"
                            "<div id=p><div id=c></div></div>", 0);
    trans_set(&t, "p", "class", "big", 0);
    expect_int("transitions: a transitioning font size starts its own transition only",
               (long)trans_counts(&t).started, 1);
    for (uint64_t now = 16; now <= 496; now += 16)
        trans_frame(&t, now);
    expect_near("transitions: a length in em follows the transitioning font size", trans_width(&t, "c"), 198, 2);
    for (uint64_t now = 512; now <= 1104; now += 16)
        trans_frame(&t, now);
    expect_int("transitions: past the font size's end, its lengths started nothing", (long)trans_counts(&t).started,
               1);
    expect_int("transitions: and stand at the end font size's", trans_width(&t, "c"), 300);
    close_trans(&t);

    transition_put_on_cases();

    // A length in `rem` moves with the root's font size, whatever font
    // size lies between (Codex #921): the root animating it, body's own in
    // px, the width neither compared nor started, following the root.
    trans_open(&t, TR_STYLE "@keyframes fs{from{font-size:10px}to{font-size:20px}}"
                            "html{animation:fs 160ms linear forwards}body{font-size:16px}"
                            "#c{width:10rem;transition:width 1s linear}</style><div id=c></div>", 0);
    for (uint64_t f = 1; f <= 10; f++)
        trans_frame(&t, f * 16);
    expect_int("transitions: an animated root font size starts nothing in a length in rem",
               (long)trans_counts(&t).started, 0);
    expect_int("transitions: a length in rem follows the root's animated font size", trans_width(&t, "c"), 200);
    close_trans(&t);
    // The root's font size transitioning: its own transition only.
    trans_open(&t, "<!doctype html><html id=r><style>body{margin:0} div{width:100px;height:40px}"
                   "html{transition:font-size 160ms linear;font-size:10px}html.big{font-size:20px}"
                   "body{font-size:16px}#c{width:10rem;transition:width 1s linear}</style>"
                   "<div id=c></div>", 0);
    trans_set(&t, "r", "class", "big", 0);
    for (uint64_t f = 1; f <= 6; f++)
        trans_frame(&t, f * 16);
    expect_int("transitions: a transitioning root font size starts its own transition only",
               (long)trans_counts(&t).started, 1);
    // Started at the first frame, 16 ms: 80 ms in at 96, so 15px.
    expect_near("transitions: a length in rem follows the root's transitioning font size", trans_width(&t, "c"),
                150, 2);
    for (uint64_t f = 7; f <= 16; f++)
        trans_frame(&t, f * 16);
    expect_int("transitions: past the root font size's end, its lengths started nothing",
               (long)trans_counts(&t).started, 1);
    expect_int("transitions: and stand at the root's end font size", trans_width(&t, "c"), 200);
    close_trans(&t);
    // A root font size that does not move leaves a length in rem compared.
    trans_open(&t, TR_STYLE "html{font-size:10px}#c{width:10rem;transition:width 1s linear}#c.w{width:20rem}"
                            "</style><div id=c></div>", 0);
    trans_set(&t, "c", "class", "w", 0);
    expect_int("transitions: a length in rem under a still root font transitions",
               (long)trans_counts(&t).started, 1);
    close_trans(&t);
}

// ── What an animation keeps from the transitions (Codex #921) ───────────
//
// A longhand is left out of the comparison only while an animation
// supplies its value: in effect now (active, or filling) for the after
// side, in effect in the tree on screen for the before side. And what
// motion above moves reaches an element for the longhands it takes from
// its parent: inherited and not declared, or declared by `inherit`.

#define TR_FADE "@keyframes fade{from{opacity:0}to{opacity:1}}"

// A fade on #a whose `animation` is `anim`, frames to 112 ms, a layout at
// 200, and #a's opacity changed at 300: how many started.
static long trans_after_fade(const char *anim)
{
    char html[512];
    snprintf(html, sizeof(html),
             TR_STYLE TR_FADE "#a{animation:%s;transition:opacity 1s linear}#a.off{opacity:0.5}"
                              "</style><div id=a></div>",
             anim);
    Trans t;
    trans_open(&t, html, 0);
    for (uint64_t now = 16; now <= 112; now += 16)
        trans_frame(&t, now);
    trans_frame(&t, 200);
    trans_set(&t, "a", "class", "off", 300);
    long started = (long)trans_counts(&t).started;
    close_trans(&t);
    return started;
}

static void transition_effect_cases(void)
{
    expect_int("transitions: a finished fade, fill none, leaves its longhand to transition",
               trans_after_fade("fade 100ms linear"), 1);
    expect_int("transitions: a finished fade that fills forwards keeps it", trans_after_fade("fade 100ms linear forwards"),
               0);
    expect_int("transitions: a fade whose delay has not begun, fill none, leaves it",
               trans_after_fade("fade 100ms linear 1s"), 1);
    expect_int("transitions: a fade whose delay fills backwards keeps it",
               trans_after_fade("fade 100ms linear 1s backwards"), 0);

    // An ancestor's finished animation of an inherited longhand: the
    // child's change of it transitions.
    Trans t;
    trans_open(&t, TR_STYLE "@keyframes red{from,to{color:rgb(255,0,0)}}#p{color:rgb(0,0,0);animation:red 100ms}"
                            "#p.on{color:rgb(0,0,255)}#c{transition:color 1s linear}</style>"
                            "<div id=p><span id=c>x</span></div>", 0);
    for (uint64_t now = 16; now <= 112; now += 16)
        trans_frame(&t, now);
    trans_frame(&t, 200);
    trans_set(&t, "p", "class", "on", 300);
    expect_int("transitions: an ancestor's finished animation leaves the child's change to transition",
               (long)trans_counts(&t).started, 1);
    close_trans(&t);

    // A child that takes a transitioning longhand that does not inherit,
    // by `inherit`: its after-change value is the parent's, so one starts
    // and it follows. The grandchild does not take it: the chain ends.
    trans_open(&t, TR_STYLE "#p{transition:opacity 1s linear}#p.off{opacity:0}"
                            "#c{opacity:inherit;transition:opacity 1s linear}#g{transition:opacity 1s linear}"
                            "</style><div id=p><div id=c><div id=g></div></div></div>", 0);
    trans_set(&t, "p", "class", "off", 0);
    for (uint64_t now = 16; now <= 160; now += 16)
        trans_frame(&t, now);
    expect_int("transitions: a child taking a transitioning opacity by inherit starts one",
               (long)trans_counts(&t).started, 2);
    expect_near("transitions: and follows the parent", trans_opacity(&t, "c"), trans_opacity(&t, "p"), 1);
    expect_int("transitions: a grandchild that does not take it is left alone", trans_opacity(&t, "g"), 1000);
    close_trans(&t);
    // Under an animated parent, the child that takes it starts nothing.
    trans_open(&t, TR_STYLE "@keyframes out{from{opacity:1}to{opacity:0}}#p{animation:out 1s linear infinite}"
                            "#c{opacity:inherit;transition:opacity 1s linear}</style>"
                            "<div id=p><div id=c></div></div>", 0);
    for (uint64_t now = 16; now <= 160; now += 16)
        trans_frame(&t, now);
    expect_int("transitions: a child taking an animated opacity by inherit starts nothing",
               (long)trans_counts(&t).started, 0);
    expect_near("transitions: and shows the parent's", trans_opacity(&t, "c"), trans_opacity(&t, "p"), 1);
    close_trans(&t);

    // An animation of a longhand a transition runs, put on part way: the
    // animation's value shows at once, over the transition's, which runs
    // on to its end unseen (Chrome t5 o01: 0.75 before, then 0.2 at 300,
    // 900 and past the end; the transition is listed until its end).
    trans_open(&t, TR_STYLE "@keyframes low{from,to{opacity:0.2}}#a{opacity:1;transition:opacity 1s linear}"
                            "#a.out{opacity:0}#a.out.anim{animation:low 10s linear}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "out", 0);
    for (uint64_t now = 16; now <= 256; now += 16)
        trans_frame(&t, now);
    // Started at the first frame, 16 ms: 240 ms in at 256.
    expect_near("transitions: an opacity transition a quarter run", trans_opacity(&t, "a"), 760, 1);
    trans_set(&t, "a", "class", "out anim", 260);
    for (uint64_t now = 272; now <= 304; now += 16)
        trans_frame(&t, now);
    expect_int("transitions: an animation put on over a running transition shows at once", trans_opacity(&t, "a"),
               200);
    expect_int("transitions: the transition runs on beneath it", trans_counts(&t).live, 1);
    for (uint64_t now = 320; now <= 1104; now += 16)
        trans_frame(&t, now);
    expect_int("transitions: past the transition's end, the animation's value", trans_opacity(&t, "a"), 200);
    expect_int("transitions: and the transition has ended", trans_counts(&t).live, 0);
    close_trans(&t);
}
#undef TR_FADE

// ── A finished record's end (Codex #921) ────────────────────────────────
//
// What a finished record lays into a before-change style is its end, the
// stored value itself: a mix at progress 1 is not always it, and the
// unchanged target would read as a change.

// The page laid out every frame from `from` to `to`: how many started over
// the whole run, and whether a frame is owed after it.
static void trans_run_once(Trans *t, const char *what, uint64_t from, uint64_t to, long want)
{
    for (uint64_t now = from; now <= to; now += 16)
        trans_frame(t, now);
    char name[160];
    snprintf(name, sizeof(name), "transitions: %s starts one over the run", what);
    expect_int(name, (long)trans_counts(t).started, want);
    snprintf(name, sizeof(name), "transitions: %s owes no frame after its end", what);
    expect(name, flow_timeline_transitions_due(t->m.tl, to + 16) == FLOW_NEVER &&
                     flow_motion_due(t->m.tree, (os64_gui_rect_t){0, 0, 800, 600}, (flow_point_t){0, 0}) ==
                         FLOW_NEVER,
           NULL);
}

static void transition_end_cases(void)
{
    Trans t;
    // A colour going to currentColor: its end keeps the mark.
    trans_open(&t, TR_STYLE "#a{border:2px solid rgb(255,0,0);color:rgb(0,0,255);"
                            "transition:border-top-color 100ms linear}#a.on{border-top-color:currentColor}"
                            "</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "on", 0);
    trans_run_once(&t, "a colour going to currentColor", 16, 600, 1);
    close_trans(&t);
    // A rotation going to a translation: its end is the list itself, not a
    // blend of the two at 1.
    trans_open(&t, TR_STYLE "#a{transform:rotate(30deg);transition:transform 100ms linear}"
                            "#a.on{transform:translateX(20px)}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "on", 0);
    trans_run_once(&t, "a rotation going to a translation", 16, 600, 1);
    close_trans(&t);
    // The same with a delay before it.
    trans_open(&t, TR_STYLE "#a{transform:rotate(30deg);transition:transform 100ms linear 50ms}"
                            "#a.on{transform:translateX(20px)}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "on", 0);
    trans_run_once(&t, "a delayed rotation going to a translation", 16, 600, 1);
    close_trans(&t);
    // A negative delay part way in, and one past the end, which starts
    // nothing (a combined duration of 0 or less, Transitions 1 § 3).
    trans_open(&t, TR_STYLE "#a{transform:rotate(30deg);transition:transform 100ms linear -50ms}"
                            "#b{transform:rotate(30deg);transition:transform 100ms linear -200ms}"
                            ".on{transform:translateX(20px)!important}</style><div id=a></div><div id=b></div>", 0);
    trans_set(&t, "a", "class", "on", 0);
    trans_set(&t, "b", "class", "on", 0);
    trans_run_once(&t, "a negative delay", 16, 600, 1);
    close_trans(&t);
    // Born finished, with the animations off (§ 6).
    trans_open(&t, TR_STYLE "#a{transform:rotate(30deg);transition:transform 100ms linear}"
                            "#a.on{transform:translateX(20px)}</style><div id=a></div>", 0);
    t.m.p.env.animations_off = true;
    trans_set(&t, "a", "class", "on", 0);
    trans_run_once(&t, "a rotation born finished", 16, 600, 1);
    close_trans(&t);
}

// ── A frame's document (TRANSITIONS.md § 6, Frames) ─────────────────────
//
// A frame is a document of its own with a timeline of its own: libflow
// knows no parent. What the frame's cases prove at this level: two
// documents laid out in turn through one environment, as a face lays a
// page and its frames out, start nothing in each other; a change of the
// frame's box (a value in `vw`) is
// compared when the face says so; a frame laid out late shows its clock's
// value at that time; a document replaced leaves nothing.

static void transition_frame_cases(void)
{
    Trans parent, frame;
    trans_open(&parent, TR_STYLE "#a{transition:opacity 1s linear}.off{opacity:0}</style><div id=a></div>", 0);
    trans_open(&frame, TR_STYLE "#v{transition:width 1s linear;width:50vw}</style><div id=v></div>", 0);
    trans_set(&frame, "v", "class", "x", 0);    // nothing changes: nothing starts
    // The frame's box narrows to 400: its own layout at that width, handed
    // its tree on screen, is a style change event.
    flow_tree_t *shown = frame.m.tree;
    garb_cascade_t *was = frame.m.p.cascade;
    frame.m.p.env.now_ms = 0;
    frame.m.p.env.transitions_from = shown;
    garb_sheet_in_t in[16];
    for (int32_t i = 0; i < frame.m.p.n; i++)
        in[i] = (garb_sheet_in_t){.sheet = &frame.m.p.sheets[i]};
    garb_env_t narrow = garb_cascade_env(was);
    narrow.width = 400;
    frame.m.p.cascade = garb_cascade(in, frame.m.p.n, frame.m.p.doc, narrow);
    frame.m.p.env.cascade = frame.m.p.cascade;
    frame.m.tree = flow_layout(frame.m.p.doc, frame.m.p.page, 400, &frame.m.p.env);
    frame.m.p.env.transitions_from = NULL;
    flow_timeline_commit(&frame.m.tl, frame.m.tree);
    frame.m.p.env.timeline = frame.m.tl;
    // The tree on screen goes before the cascade it was laid out with.
    flow_free(shown);
    garb_cascade_free(was);
    expect_int("transitions: a frame's box change starts one", (long)trans_counts(&frame).started, 1);
    // The parent laid out next through the frame's environment, as a face
    // lays every document of a page out through one: what the frame's
    // layout left in it starts nothing in the parent, whose element did
    // not change.
    flow_env_t shared = frame.m.p.env;
    shared.cascade = parent.m.p.cascade;
    shared.timeline = parent.m.tl;
    shared.transitions_from = parent.m.tree;
    flow_tree_t *again = flow_layout(parent.m.p.doc, parent.m.p.page, 800, &shared);
    flow_timeline_commit(&parent.m.tl, again);
    parent.m.p.env.timeline = parent.m.tl;
    flow_free(parent.m.tree);
    parent.m.tree = again;
    expect_int("transitions: a frame's change starts nothing in its parent laid out after it",
               (long)trans_counts(&parent).started, 0);
    (void)flow_timeline_ready(frame.m.tl, 0);
    // Not laid out for 750 ms (not on screen): its clock ran on.
    frame.m.p.env.now_ms = 750;
    flow_tree_t *late = flow_layout(frame.m.p.doc, frame.m.p.page, 400, &frame.m.p.env);
    flow_timeline_commit(&frame.m.tl, late);
    frame.m.p.env.timeline = frame.m.tl;
    flow_free(frame.m.tree);
    frame.m.tree = late;
    expect_near("transitions: a frame laid out late is at its time", trans_width(&frame, "v"), 250, 1);
    // And the parent's change, then the frame laid out through the
    // parent's environment at the same time: the frame starts nothing.
    trans_set(&parent, "a", "class", "off", 750);
    shared = parent.m.p.env;
    shared.cascade = frame.m.p.cascade;
    shared.timeline = frame.m.tl;
    shared.transitions_from = frame.m.tree;
    shared.now_ms = 750;
    again = flow_layout(frame.m.p.doc, frame.m.p.page, 400, &shared);
    flow_timeline_commit(&frame.m.tl, again);
    frame.m.p.env.timeline = frame.m.tl;
    flow_free(frame.m.tree);
    frame.m.tree = again;
    expect_int("transitions: a parent's change starts nothing in its frame laid out after it",
               (long)trans_counts(&frame).started, 1);
    expect_int("transitions: and the parent's own started", (long)trans_counts(&parent).started, 1);
    // The document replaced: its timeline goes with it, and leaves no
    // record (the sanitizer counts what is left).
    close_trans(&frame);
    close_trans(&parent);
}

// ── A script's CSSTransition (TRANSITIONS.md § 7, Chrome t7) ────────────

static flow_css_transition_t trans_record(const Trans *t, int32_t i)
{
    flow_css_transition_t r;
    memset(&r, 0, sizeof(r));
    (void)flow_timeline_transition_at(t->m.tl, i, &r);
    return r;
}

static void trans_drive(Trans *t, bool paused, bool canceled, double start, double hold, double rate)
{
    flow_css_clock_t clock = {.paused = paused, .canceled = canceled, .start_ms = start, .hold_ms = hold,
                              .rate = rate};
    expect("transitions: driven: a transition's id is driven",
           flow_timeline_drive(t->m.tl, trans_record(t, 0).id, &clock), NULL);
}

static int trans_ticked_opacity(Trans *t, const char *id, uint64_t now)
{
    (void)flow_motion_tick(t->m.tree, now, (flow_point_t){0, 0}, NULL, NULL, NULL);
    return trans_opacity(t, id);
}

static void transition_driven_cases(void)
{
    Trans t;
    const char *page = TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}#a.gone{display:none}"
                                "</style><div id=a></div>";
    // Made while pending, its CSSTransition holds it at 0: out of pending,
    // with a start, and the frame leaves it alone.
    trans_open(&t, page, 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_drive(&t, true, false, 0, 0, 1);
    flow_css_transition_t r = trans_record(&t, 0);
    expect("transitions: driven: held at 0 is running, with a start",
           r.state == FLOW_TRANSITION_RUNNING && r.started && r.paused && r.hold_ms == 0, NULL);
    expect_int("transitions: driven: a held one owes no frame", (long)(flow_timeline_transitions_due(t.m.tl, 20) ==
                                                                       FLOW_NEVER), 1);
    trans_frame(&t, 100);
    r = trans_record(&t, 0);
    expect("transitions: driven: the frame gives a driven one no start", r.paused && r.hold_ms == 0, NULL);
    expect_int("transitions: driven: held, the start value", trans_opacity(&t, "a"), 1000);
    // Its start, from the script's step: it runs from there.
    trans_drive(&t, false, false, 100, 0, 1);
    trans_frame(&t, 600);
    expect_near("transitions: driven: runs from the script's start", trans_opacity(&t, "a"), 500, 1);
    // Paused at 250, shown at once (Chrome g02), and held through a frame.
    trans_drive(&t, true, false, 0, 250, 1);
    expect_near("transitions: driven: a pause shows at once", trans_ticked_opacity(&t, "a", 650), 750, 1);
    trans_frame(&t, 800);
    expect_near("transitions: driven: held through a frame", trans_opacity(&t, "a"), 750, 1);
    // A seek (Chrome g03).
    trans_drive(&t, true, false, 0, 900, 1);
    expect_near("transitions: driven: a seek shows at once", trans_ticked_opacity(&t, "a", 810), 100, 1);
    // At rate 2 from 900 at 800: its end at 850 (Chrome g07).
    trans_drive(&t, false, false, 350, 0, 2);
    expect_int("transitions: driven: a rate moves its end", (long)flow_timeline_transitions_due(t.m.tl, 800), 850);
    trans_frame(&t, 850);
    r = trans_record(&t, 0);
    expect("transitions: driven: finished at its end, settled", r.reported && trans_counts(&t).finished == 1, NULL);
    close_trans(&t);

    // A script's cancel short of the end (Chrome g05): CANCELLED where it
    // had reached, applying nothing from then on; later drives change
    // nothing.
    trans_open(&t, page, 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, false, true, 400, 300, 0);
    r = trans_record(&t, 0);
    expect("transitions: driven: a cancel at 400, where it had reached",
           r.state == FLOW_TRANSITION_CANCELLED && r.started && !r.paused && r.cancel_ms == 400 &&
               r.start_ms == 100 && r.rate == 1,
           NULL);
    // A style change event at once, the tree on screen still showing the
    // value it had reached (a script's read after its cancel): the
    // element's before-change value is its own, and nothing starts.
    trans_layout(&t, 400, true);
    expect("transitions: driven: a restyle at the cancel starts nothing",
           trans_counts(&t).started == 1 && trans_opacity(&t, "a") == 0, NULL);
    expect_int("transitions: driven: cancelled, its element's value at once", trans_ticked_opacity(&t, "a", 410), 0);
    trans_drive(&t, false, false, 400, 0, 1);
    expect("transitions: driven: a cancelled one stays so", trans_record(&t, 0).state == FLOW_TRANSITION_CANCELLED,
           NULL);
    trans_layout(&t, 420, true);
    expect("transitions: driven: carried, cancelled, through a layout",
           trans_record(&t, 0).state == FLOW_TRANSITION_CANCELLED && trans_opacity(&t, "a") == 0 &&
               trans_counts(&t).started == 1,
           NULL);
    trans_frame(&t, 450);
    expect_int("transitions: driven: counted cancelled at the frame", (long)trans_counts(&t).cancelled, 1);
    close_trans(&t);

    // The reset idiom after a cancel (Chrome t13 r08): the value moved
    // with no transition, a frame, the transition named again. The
    // layout after the cancel took the element's own value, so the
    // record lays nothing from then on and nothing starts.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}#a.half{opacity:.5}"
                            "#a.none{transition:none}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, false, true, 400, 300, 0);
    trans_set(&t, "a", "class", "half none", 410);
    expect("transitions: driven: a change with no transition after the cancel takes its value",
           trans_counts(&t).started == 1 && trans_opacity(&t, "a") == 500, NULL);
    trans_frame(&t, 420);
    trans_set(&t, "a", "class", "half", 430);
    expect("transitions: driven: the transition named again starts nothing",
           trans_counts(&t).started == 1 && trans_opacity(&t, "a") == 500, NULL);
    close_trans(&t);

    // A retarget starts from what is drawn, read by the same clock: held
    // at local 500 running back, where its delay ends, is in its delay
    // (the boundary is the phase a clock moves into), so steps(1, start)
    // draws the start value, and the new transition starts from it.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s steps(1,start) .5s}#a.off{opacity:0}#a.half{opacity:.5}"
                            "</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, true, false, 0, 500, -1);
    expect_int("transitions: driven: run back to its delay's end, the start value drawn",
               trans_ticked_opacity(&t, "a", 110), 1000);
    trans_set(&t, "a", "class", "half", 120);
    expect("transitions: driven: a retarget there starts from the value drawn",
           trans_counts(&t).started == 2 && trans_opacity(&t, "a") == 1000, NULL);
    close_trans(&t);

    // And mid-run on a clock running back: at local 600 the value drawn
    // is the retarget's start.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}#a.half{opacity:.5}"
                            "</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, false, false, 1000, 0, -1);
    expect_near("transitions: driven: running back, drawn at local 600", trans_ticked_opacity(&t, "a", 400), 400, 1);
    trans_set(&t, "a", "class", "half", 400);
    expect("transitions: driven: a retarget running back starts from the value drawn",
           trans_counts(&t).started == 2 && trans_opacity(&t, "a") >= 399 && trans_opacity(&t, "a") <= 401, NULL);
    close_trans(&t);

    // Run back past its end (Chrome t15 s02): sought to local 1100 at rate
    // -1, it is heading back into its interval, so it is not over: a
    // frame's update leaves it, it stays listed drawing its end, and once
    // its clock is back inside it is drawn there.
    trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}</style><div id=a></div>", 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, false, false, 1600, 0, -1);
    trans_frame(&t, 516);
    expect("transitions: driven: run back past its end, a frame leaves it running",
           trans_counts(&t).finished == 0 && trans_record(&t, 0).state == FLOW_TRANSITION_RUNNING &&
               trans_opacity(&t, "a") == 0,
           NULL);
    trans_frame(&t, 800);
    expect("transitions: driven: back inside, it is drawn there", trans_counts(&t).finished == 0, NULL);
    expect_near("transitions: driven: run back to local 800", trans_opacity(&t, "a"), 200, 1);
    close_trans(&t);

    // A newer record of the longhand speaks over a cancelled one: back to
    // the start value after the cancel (a second record, from the
    // cancelled one's end), a script's seek of it to its middle before any
    // frame, and the change back reverses it from there.
    trans_open(&t, page, 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, false, true, 400, 300, 0);
    trans_set(&t, "a", "class", "", 450);
    expect_int("transitions: driven: a change after the cancel starts one", (long)trans_counts(&t).started, 2);
    flow_css_clock_t seek = {.paused = true, .hold_ms = 500, .rate = 1};
    expect("transitions: driven: the second is driven",
           flow_timeline_drive(t.m.tl, trans_record(&t, 1).id, &seek), NULL);
    expect_near("transitions: driven: the second at its middle", trans_ticked_opacity(&t, "a", 455), 500, 1);
    trans_set(&t, "a", "class", "off", 460);
    expect("transitions: driven: the change back reverses it from its middle",
           trans_counts(&t).started == 3 && trans_opacity(&t, "a") == 500, NULL);
    close_trans(&t);

    // An older record of the longhand does not speak over a newer one a
    // script cancelled: a retarget leaves the first cancelled beside the
    // second, layouts meet the element before any frame (each carry
    // reverses the element's chain, so one and two of them put the older
    // record after the newer and before it), the second is cancelled while
    // pending, and the layout after takes its end, the element's own value,
    // so nothing starts. Listed with room for one, the newer is the one
    // kept, in either order.
    for (int carries = 1; carries <= 2; carries++) {
        trans_open(&t, TR_STYLE "#a{transition:opacity 1s linear}#a.off{opacity:0}#a.half{opacity:.5}"
                                "</style><div id=a></div>", 0);
        trans_set(&t, "a", "class", "off", 10);
        trans_frame(&t, 100);
        trans_set(&t, "a", "class", "half", 200);
        for (int i = 0; i < carries; i++)
            trans_layout(&t, 210 + (uint64_t)i, true);
        flow_timeline_t *next = f_timeline_begin(t.m.tl, 212, false);
        FTrOld kept[1];
        int32_t listed = next != NULL ? f_timeline_transitions_of(next, motion_find(t.m.p.doc->document, "a"), 212,
                                                                  kept, 1)
                                      : 0;
        expect("transitions: driven: room for one keeps the newer record",
               listed == 2 && kept[0].state == F_TR_PENDING, NULL);
        flow_timeline_free(next);
        uint64_t second = 0;
        for (int32_t i = 0; i < 2; i++)
            if (trans_record(&t, i).state == FLOW_TRANSITION_PENDING)
                second = trans_record(&t, i).id;
        flow_css_clock_t gone = {.canceled = true, .start_ms = 215};
        expect("transitions: driven: the pending second is cancelled",
               second != 0 && flow_timeline_drive(t.m.tl, second, &gone), NULL);
        trans_layout(&t, 220, true);
        expect("transitions: driven: the cancelled second's end is taken over the first",
               trans_counts(&t).started == 2 && trans_opacity(&t, "a") == 500, NULL);
        close_trans(&t);
    }

    // A script's cancel at or past the end cancels it there, whichever way
    // its clock ran (Chrome t15 s07: finished, then cancelled; s05: run
    // back from 1100, cancelled before it came back), and the element
    // shows its own value; a cancel of one still pending leaves it with
    // no start.
    for (int back = 0; back < 2; back++) {
        trans_open(&t, page, 0);
        trans_set(&t, "a", "class", "off", 10);
        trans_frame(&t, 100);
        trans_drive(&t, false, true, 1200, back ? 1100 : 1000, back ? -1 : 1);
        r = trans_record(&t, 0);
        expect(back ? "transitions: driven: a cancel run back past its end cancels it"
                    : "transitions: driven: a cancel at its end cancels it",
               r.state == FLOW_TRANSITION_CANCELLED && r.cancel_ms == 1200 &&
                   (1200 - r.start_ms) * r.rate == (back ? 1100 : 1000),
               NULL);
        trans_frame(&t, 1216);
        expect(back ? "transitions: driven: run back, counted cancelled, its own value shown"
                    : "transitions: driven: at its end, counted cancelled, its own value shown",
               trans_counts(&t).finished == 0 && trans_counts(&t).cancelled == 1 && trans_opacity(&t, "a") == 0,
               NULL);
        close_trans(&t);
    }
    trans_open(&t, page, 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_drive(&t, false, true, 12, 0, 0);
    r = trans_record(&t, 0);
    expect("transitions: driven: a pending one cancelled has no start",
           r.state == FLOW_TRANSITION_CANCELLED && !r.started && r.cancel_ms == 12, NULL);
    close_trans(&t);

    // The style cancels one a script holds (display: none): its clock is
    // kept as the local time it had reached, from a start at rate 1.
    trans_open(&t, page, 0);
    trans_set(&t, "a", "class", "off", 10);
    trans_frame(&t, 100);
    trans_drive(&t, true, false, 0, 250, 1);
    trans_set(&t, "a", "class", "off gone", 700);
    r = trans_record(&t, 0);
    expect("transitions: driven: the style cancels a held one where it held",
           r.state == FLOW_TRANSITION_CANCELLED && r.started && !r.paused && r.rate == 1 && r.start_ms == 450 &&
               r.cancel_ms == 700,
           NULL);
    close_trans(&t);
}

static void transition_cases(void)
{
    size_t held = live;
    transition_start_cases();
    transition_change_cases();
    transition_life_cases();
    transition_listing_cases();
    transition_driven_cases();
    transition_inherit_cases();
    transition_effect_cases();
    transition_end_cases();
    transition_frame_cases();
    expect("transitions: nothing left", live == held, NULL);
}
