// SVG text MEASURED (svg.h § THE MEASURE SCENES, yonder_svg_bbox): a text's
// box and getComputedTextLength's length, read through the measure tables
// with the same DejaVu faces the paint cases draw with. Every expected
// number is a formula in yonder's own advance of "H" at 20 user units,
// measured from ink as the pen-back cases measure it, never a capture's
// value: Chrome's are named beside the rows they echo.

// The measure of `id` in a 200x100 user-unit picture at `zoom`, through a
// table made for this read alone.
typedef struct {
    svg_status_t status;
    double box[4], length;
} TextMeasure;
static TextMeasure text_measure_in(const char *svg_style, const char *body, const char *id, int zoom)
{
    char html[8192];
    snprintf(html, sizeof(html),
             "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 "
             "viewBox='0 0 200 100' style='display:block;%s'>%s</svg>",
             svg_style, body);
    Fixture f = fixture_make(html);
    if (zoom != 1000)
        layout_fixture(&f, 256, zoom, true);
    SvgLedger tables = {.cap = 64 << 20}, scratch = {.cap = 64 << 20};
    os64_geometry_memory_t tm = {&tables, svg_alloc_test, svg_free_test};
    os64_geometry_memory_t sm = {&scratch, svg_alloc_test, svg_free_test};
    yonder_svg_measures_t *m = yonder_svg_measures_create(&tm);
    assert(m);
    yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, NULL};
    os64_html_node_t *node = named(f.doc->document, id);
    assert(node);
    TextMeasure out;
    out.status = yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, (uint32_t)f.env.zoom, node, &sm, &text, NULL,
                                 NULL, out.box, &out.length);
    assert(!scratch.live);
    yonder_svg_measures_free(m);
    assert(!tables.live);
    fixture_free(&f);
    return out;
}
static TextMeasure text_measure_at(const char *body, const char *id, int zoom)
{
    return text_measure_in("", body, id, zoom);
}
static TextMeasure text_measure(const char *body, const char *id)
{
    return text_measure_at(body, id, 1000);
}
// The advance of "H" at 20 user units, from ink: ten H's against one.
static double text_advance_h(void)
{
    Ink one = text_one("<text x=5 y=50 font-size=20>H</text>", NULL, NULL, NULL);
    Ink ten = text_one("<text x=5 y=50 font-size=20>HHHHHHHHHH</text>", NULL, NULL, NULL);
    double a = (ten.x1 - one.x1) / 9.0;
    assert(a > 10 && a < 20);
    return a;
}
static void text_measure_length_cases(double a)
{
    // Each row: the text's attributes and content, the id measured, and its
    // length as la * A + lb. Chrome 159's lengths for the same rows (the
    // kit's svgt_codex2.html) are beside them.
    static const struct {
        const char *attributes, *content, *id;
        double la, lb;
    } rows[] = {
        {"", "HHH", "t", 3, 0},
        {"letter-spacing=10", "HHH", "t", 3, 30},     // Chrome 75.13 at end
        {"letter-spacing=-5", "HHH", "t", 3, -15},    // Chrome 30.13 at end
        {"letter-spacing=-10", "HHH", "t", 3, -30},   // Chrome 15.13
        {"letter-spacing=-14 text-anchor=end", "HHH", "t", 3, -42}, // Chrome 3.13
        {"letter-spacing=-20", "HHH", "t", 0, 0},     // Chrome 0: a run that goes back
        {"letter-spacing=-20", "H", "t", 0, 0},       // Chrome 0
        {"dx='0 -30 0'", "HHH", "t", 3, 0},           // Chrome 45.14: positions not counted
        {"text-anchor=middle", "HHH", "t", 3, 0},
        // A tspan's run that goes back counts 0, and its text the rest.
        {"", "H<tspan id=s letter-spacing=-20>HH</tspan>H", "t", 2, 0}, // Chrome 30.09
        {"", "H<tspan id=s letter-spacing=-20>HH</tspan>H", "s", 0, 0},
        {"", "H<tspan id=s letter-spacing=3>HH</tspan>H", "t", 4, 6},
        {"", "H<tspan id=s letter-spacing=3>HH</tspan>H", "s", 2, 6},
        // A link inside a text is a tspan; nested, each its own.
        {"", "H<a id=s><tspan id=n>H</tspan>H</a>", "s", 2, 0},
        {"", "H<a id=s><tspan id=n>H</tspan>H</a>", "n", 1, 0},
        {"", "<a id=s><tspan id=n letter-spacing=2>HH</tspan></a>", "t", 2, 4},
        // A display:none tspan places nothing and has no length.
        {"", "H<tspan id=s style='display:none'>HH</tspan>H", "t", 2, 0},
        {"", "H<tspan id=s style='display:none'>HH</tspan>H", "s", 0, 0},
        // What the layout omits answers zeros.
        {"rotate=30", "HHH", "t", 0, 0},
        {"", "H<textPath id=s>HH</textPath>", "t", 0, 0},
        {"style='display:none'", "HHH", "t", 0, 0},
        // Paint never computed: a text the painter omits for an effect is
        // measured as 1a measures a shape with one.
        {"filter='url(#f)'", "HHH", "t", 3, 0},
        {"paint-order=stroke stroke=red", "HHH", "t", 3, 0},
        {"", "H<tspan id=s mask='url(#f)'>HH</tspan>", "t", 3, 0},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        char body[512];
        snprintf(body, sizeof(body),
                 "<defs><filter id=f><feGaussianBlur stdDeviation=1 /></filter></defs>"
                 "<text id=t x=100 y=50 font-size=20 %s>%s</text>",
                 rows[i].attributes, rows[i].content);
        TextMeasure got = text_measure(body, rows[i].id);
        double want = rows[i].la * a + rows[i].lb;
        // A from ink is good to a pixel over nine advances; three of them
        // carry a third of a pixel.
        if (got.status != SVG_OK || !near(got.length, want, 0.4)) {
            fprintf(stderr, "measure length row %zu: status %d length %.3f, want %.3f (A %.3f)\n", i,
                    got.status, got.length, want, a);
            assert(false);
        }
    }
}
// THE SAME PEN: a text's measured length is how far the painter's pen
// travels over it. The picture draws a red H after the measured text; its
// ink starts that far from the text's first black ink, since each H's ink
// sits the same way on its pen.
static void text_measure_same_pen_cases(void)
{
    // The anchor point leaves the whole line inside the picture.
    static const struct {
        const char *attributes, *measured;
    } rows[] = {
        {"x=20 letter-spacing=7", "HHH"},
        {"x=20 letter-spacing=-5", "HHH"},
        {"x=20", "H<tspan letter-spacing=3>HH</tspan>"},
        {"x=20", "H<tspan letter-spacing=-4>HH</tspan>"},
        {"x=20 letter-spacing=4", "HHH"},
        {"x=100 letter-spacing=4 text-anchor=middle", "HHH"},
        {"x=190 letter-spacing=4 text-anchor=end", "HHH"},
        {"x=20 xml:space=preserve", "H  H"},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        char measured[512], drawn[512];
        snprintf(measured, sizeof(measured), "<text id=t y=50 font-size=20 %s>%s</text>", rows[i].attributes,
                 rows[i].measured);
        snprintf(drawn, sizeof(drawn), "<text y=50 font-size=20 %s>%s<tspan fill='#ff0000'>H</tspan></text>",
                 rows[i].attributes, rows[i].measured);
        TextMeasure got = text_measure(measured, "t");
        char html[8192];
        snprintf(html, sizeof(html),
                 "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 "
                 "viewBox='0 0 200 100' style='display:block'>%s</svg>",
                 drawn);
        Fixture f = fixture_make(html);
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
        Ink black = text_ink(&p, 0x000000), red = text_ink(&p, 0xff0000);
        pixels_free(&l, &p);
        fixture_free(&f);
        double travel = red.x0 - black.x0;
        if (got.status != SVG_OK || !near(got.length, travel, 1.2)) {
            fprintf(stderr, "same pen row %zu: length %.3f, pen travel %.0f\n", i, got.length, travel);
            assert(false);
        }
    }
}
static void text_measure_box_cases(double a)
{
    // A text's box runs from its pen's start to its end, and from its
    // face's ascent to its descent: the reference layout's 76/64 em.
    const double h = 20 * 76.0 / 64;
    TextMeasure t = text_measure("<text id=t x=100 y=50 font-size=20>HHH</text>", "t");
    assert(t.status == SVG_OK && near(t.box[0], 100, 0.01) && near(t.box[2], t.length, 0.01) &&
           near(t.box[3], h, 0.01) && t.box[1] < 50 && t.box[1] + t.box[3] > 50);
    // Anchored: the box moves by the extent, and its length stays.
    TextMeasure mid = text_measure("<text id=t x=100 y=50 font-size=20 text-anchor=middle>HHH</text>", "t");
    TextMeasure end = text_measure("<text id=t x=100 y=50 font-size=20 text-anchor=end>HHH</text>", "t");
    assert(near(mid.box[0], 100 - t.box[2] / 2, 0.01) && near(end.box[0], 100 - t.box[2], 0.01) &&
           near(mid.length, t.length, 1e-9) && near(end.length, t.length, 1e-9));
    // A tspan's box is its own characters'; dy moves it with them.
    TextMeasure s = text_measure("<text id=t x=10 y=50 font-size=20>H<tspan id=s dy=-10>HH</tspan></text>", "s");
    assert(s.status == SVG_OK && near(s.box[0], 10 + a, 0.4) && near(s.box[2], 2 * a, 0.4) &&
           near(s.box[1], t.box[1] - 10, 0.01));
    TextMeasure whole = text_measure("<text id=t x=10 y=50 font-size=20>H<tspan id=s dy=-10>HH</tspan></text>", "t");
    assert(near(whole.box[1], s.box[1], 0.01) && near(whole.box[3], h + 10, 0.01));
    // Spacing that goes back: one run's box covers where its pen went.
    TextMeasure back = text_measure("<text id=t x=100 y=50 font-size=20 letter-spacing=-20>HHH</text>", "t");
    assert(back.status == SVG_OK && back.length == 0 && back.box[2] > 0);
    // One character going back: its cell and the pen's travel back (Chrome
    // 159 answers its ink's cell, x 301 width 13: DEBTS.md § SVG text).
    TextMeasure one_back = text_measure("<text id=t x=100 y=50 font-size=20 letter-spacing=-20>H</text>", "t");
    assert(one_back.status == SVG_OK && one_back.length == 0 && near(one_back.box[0], 100 - (20 - a), 0.2) &&
           near(one_back.box[2], 20, 1e-6));
    // In defs, laid out on its own with the same pen; a tspan there too.
    TextMeasure defs = text_measure("<defs><text id=t x=10 y=50 font-size=20 letter-spacing=2>HHH<tspan "
                                    "id=s>H</tspan></text></defs>",
                                    "t");
    assert(defs.status == SVG_OK && near(defs.box[0], 10, 0.01) && near(defs.length, 4 * a + 8, 0.5));
    TextMeasure defs_s = text_measure("<defs><text id=t x=10 y=50 font-size=20 letter-spacing=2>HHH<tspan "
                                      "id=s>H</tspan></text></defs>",
                                      "s");
    assert(defs_s.status == SVG_OK && near(defs_s.length, a + 2, 0.2) && near(defs_s.box[0], 10 + 3 * a + 6, 0.5));
    // A use of it is measured by its instance's box, its text's.
    TextMeasure use = text_measure("<defs><text id=d x=10 y=50 font-size=20>HHH</text></defs>"
                                   "<use id=u href='#d' x=5 />",
                                   "u");
    assert(use.status == SVG_OK && near(use.box[0], 15, 0.01) && near(use.box[2], 3 * a, 0.4));
    // The group and the root take the text's box among their shapes'.
    TextMeasure g = text_measure("<g id=g><rect x=0 y=0 width=5 height=5 /><text x=100 y=50 font-size=20>HHH"
                                 "</text></g>",
                                 "g");
    assert(g.status == SVG_OK && near(g.box[0], 0, 0.01) && near(g.box[2], 100 + t.box[2], 0.01) &&
           near(g.box[3], t.box[1] + h, 0.01));
    // The root's font size and spacing are flow's, computed for the svg in
    // the page's units and taken back to the drawing's at any zoom: a text
    // inheriting them measures as one naming them, drawn and in defs.
    TextMeasure named24 = text_measure("<text id=t x=10 y=50 font-size=24 letter-spacing=3>HH</text>", "t");
    assert(named24.status == SVG_OK && named24.length > 0);
    static const char *const inheriting[] = {
        "<text id=t x=10 y=50>HH</text>",
        "<defs><text id=t x=10 y=50>HH</text></defs>",
    };
    for (size_t i = 0; i < 2; ++i)
        for (int zoom = 1000; zoom <= 1500; zoom += 500) {
            TextMeasure inherited = text_measure_in("font-size:24px;letter-spacing:3px", inheriting[i], "t", zoom);
            if (inherited.status != SVG_OK || !near(inherited.length, named24.length, 1e-6) ||
                !near(inherited.box[3], named24.box[3], 1e-6)) {
                fprintf(stderr, "root font row %zu at %d: length %.3f, want %.3f\n", i, zoom, inherited.length,
                        named24.length);
                assert(false);
            }
        }
    // White space: collapsed and kept, as the drawing places them.
    TextMeasure tight = text_measure("<text id=t x=10 y=50 font-size=20>H  H</text>", "t");
    TextMeasure kept = text_measure("<text id=t x=10 y=50 font-size=20 xml:space=preserve>H  H</text>", "t");
    TextMeasure one = text_measure("<text id=t x=10 y=50 font-size=20>H H</text>", "t");
    assert(near(tight.length, one.length, 1e-9) && kept.length > tight.length + 4);
    // Zoom changes no user-unit answer.
    TextMeasure zoomed = text_measure_at("<text id=t x=100 y=50 font-size=20>HHH</text>", "t", 1500);
    assert(zoomed.status == SVG_OK && near(zoomed.length, t.length, 1e-6) &&
           near(zoomed.box[0], t.box[0], 1e-6) && near(zoomed.box[3], t.box[3], 1e-6));
    // Without fonts no text is drawn, and none is measured.
    Fixture f = fixture_make("<!doctype html><svg id=art width=200 height=100><text id=t x=10 y=50>HH</text>"
                             "</svg>");
    SvgLedger tables = {.cap = 64 << 20}, scratch = {.cap = 64 << 20};
    os64_geometry_memory_t tm = {&tables, svg_alloc_test, svg_free_test};
    os64_geometry_memory_t sm = {&scratch, svg_alloc_test, svg_free_test};
    yonder_svg_measures_t *m = yonder_svg_measures_create(&tm);
    double box[4], length = 9;
    assert(yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, 1000, named(f.doc->document, "t"), &sm, NULL, NULL,
                           NULL, box, &length) == SVG_OK &&
           !box[0] && !box[2] && !length);
    yonder_svg_measures_free(m);
    assert(!tables.live && !scratch.live);
    fixture_free(&f);
}
// A length asked again with nothing changed is a table hit: no layout, no
// font asked for, no allocation; and a measure touches no glyph cache.
static void text_measure_cost_cases(void)
{
    static char body[16384];
    body[0] = 0;
    for (int i = 0; i < 200; ++i) {
        char one[96];
        snprintf(one, sizeof(one), "<text id=l%d x=10 y=%d font-size=11>label %d</text>", i, 10 + i % 80, i);
        strncat(body, one, sizeof(body) - strlen(body) - 1);
    }
    static char html[20480];
    snprintf(html, sizeof(html),
             "<!doctype html><body style='margin:0'><svg id=art width=200 height=100>%s</svg>", body);
    Fixture f = fixture_make(html);
    SvgLedger tables = {.cap = 64 << 20}, scratch = {.cap = 64 << 20}, cache = {.cap = 64 << 20};
    os64_geometry_memory_t tm = {&tables, svg_alloc_test, svg_free_test};
    os64_geometry_memory_t sm = {&scratch, svg_alloc_test, svg_free_test};
    os64_geometry_memory_t cm = {&cache, svg_alloc_test, svg_free_test};
    yonder_svg_measures_t *m = yonder_svg_measures_create(&tm);
    yonder_svg_glyphs_t *glyphs = yonder_svg_glyphs_create(&cm);
    yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, glyphs};
    double box[4], length, first[200];
    for (int i = 0; i < 200; ++i) {
        char id[8];
        snprintf(id, sizeof(id), "l%d", i);
        assert(yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, 1000, named(f.doc->document, id), &sm, &text, NULL,
                               NULL, box, &first[i]) == SVG_OK &&
               first[i] > 0);
        if (i == 0) {
            yonder_svg_measures_stats_t s = yonder_svg_measures_stats(m);
            // The table and the measures' own record are all its ledger holds.
            assert(s.made == 1 && s.reads == 1 && s.bytes > 0 && s.bytes < tables.live);
        }
    }
    size_t calls = tables.calls + scratch.calls, asks = s_text_asks.calls;
    for (int round = 0; round < 3; ++round)
        for (int i = 0; i < 200; ++i) {
            char id[8];
            snprintf(id, sizeof(id), "l%d", i);
            assert(yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, 1000, named(f.doc->document, id), &sm, &text,
                                   NULL, NULL, box, &length) == SVG_OK &&
                   length == first[i]);
        }
    yonder_svg_measures_stats_t s = yonder_svg_measures_stats(m);
    assert(s.made == 1 && s.reads == 800);
    assert(tables.calls + scratch.calls == calls && s_text_asks.calls == asks);
    yonder_svg_glyphs_stats_t gs = yonder_svg_glyphs_stats(glyphs);
    assert(gs.made == 0 && gs.hits == 0 && gs.entries == 0 && gs.unkept == 0);
    yonder_svg_glyphs_free(glyphs);
    yonder_svg_measures_free(m);
    assert(!tables.live && !scratch.live && !cache.live);
    fixture_free(&f);
}
// A face that arrives is no part of a table's key: yonder lays the page out
// again for it (shown_layout_owed, frame_owes), and the tree it gives then
// comes with a new count (page_tree_given), even when it is the same tree
// kept in place (page_show) or a new one at a freed one's address. The
// table made before the face, which measured without it, answers no read
// made with the new count; the next table measures with the face.
static void text_measure_face_arrival_cases(void)
{
    Fixture f = fixture_make("<!doctype html><svg id=art width=200 height=100><text id=t x=10 y=50 "
                             "font-size=20>HH</text></svg>");
    SvgLedger tables = {.cap = 64 << 20}, scratch = {.cap = 64 << 20};
    os64_geometry_memory_t tm = {&tables, svg_alloc_test, svg_free_test};
    os64_geometry_memory_t sm = {&scratch, svg_alloc_test, svg_free_test};
    yonder_svg_measures_t *m = yonder_svg_measures_create(&tm);
    yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, NULL};
    double box[4], before = 9, kept = 0, laid = 0;
    // Before the face: the drawing has no fonts, and the text answers zeros.
    assert(yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, 1000, named(f.doc->document, "t"), &sm, NULL, NULL,
                           NULL, box, &before) == SVG_OK &&
           before == 0 && yonder_svg_measures_stats(m).made == 1);
    // The face arrives and the same tree is given again, as the second.
    assert(yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 2, 1000, named(f.doc->document, "t"), &sm, &text, NULL,
                           NULL, box, &kept) == SVG_OK &&
           kept > 0 && box[2] > 0 && yonder_svg_measures_stats(m).made == 2);
    // Or it is laid out again, given as the third.
    layout_fixture(&f, 256, 1000, true);
    assert(yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 3, 1000, named(f.doc->document, "t"), &sm, &text, NULL,
                           NULL, box, &laid) == SVG_OK &&
           laid == kept);
    // Three tables; two reads answered from one, since the text with no
    // fonts had no row and was laid out on its own (local_text).
    yonder_svg_measures_stats_t s = yonder_svg_measures_stats(m);
    assert(s.made == 3 && s.reads == 2);
    yonder_svg_measures_free(m);
    assert(!tables.live && !scratch.live);
    fixture_free(&f);
}
// Every allocation the text measure makes, refused in turn, from either
// ledger: a refusal is the read's, and nothing is left held.
static void text_measure_allocation_cases(void)
{
    Fixture f = fixture_make("<!doctype html><body style='margin:0'><svg id=art width=200 height=100>"
                             "<text id=t x='10 20' y=50 dx='0 0 4' font-size=20 text-anchor=middle>Hi "
                             "<tspan id=s fill=red>there</tspan></text>"
                             "<defs><text id=d x=5 y=5>in defs<tspan id=ds>!</tspan></text></defs></svg>");
    static const char *const ids[] = {"t", "s", "d", "ds"};
    for (size_t k = 0; k < sizeof(ids) / sizeof(ids[0]); ++k)
        for (int which = 0; which < 2; ++which)
            for (size_t fail = 1;; ++fail) {
                SvgLedger tables = {.cap = 64 << 20, .fail = which ? fail : 0, .admission = fail % 2};
                SvgLedger scratch = {.cap = 64 << 20, .fail = which ? 0 : fail, .admission = fail % 2};
                os64_geometry_memory_t tm = {&tables, svg_alloc_test, svg_free_test};
                os64_geometry_memory_t sm = {&scratch, svg_alloc_test, svg_free_test};
                yonder_svg_measures_t *m = yonder_svg_measures_create(&tm);
                if (!m) {
                    assert(which && fail == 1);
                    continue;
                }
                yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, NULL};
                double box[4], length;
                svg_status_t status = yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, 1000,
                                                      named(f.doc->document, ids[k]), &sm, &text, NULL, NULL,
                                                      box, &length);
                bool reached = (which ? tables.calls : scratch.calls) >= fail;
                assert(status == SVG_OK || status == SVG_NO_MEMORY || status == SVG_LIMIT);
                assert(!scratch.live);
                yonder_svg_measures_free(m);
                assert(!tables.live);
                if (!reached) {
                    assert(status == SVG_OK && length > 0);
                    break;
                }
            }
    fixture_free(&f);
}
static void text_measure_cases(void)
{
    double a = text_advance_h();
    text_measure_length_cases(a);
    text_measure_same_pen_cases();
    text_measure_box_cases(a);
    text_measure_cost_cases();
    text_measure_face_arrival_cases();
    text_measure_allocation_cases();
}
