// SVG text MEASURED (svg.h § THE MEASURE SCENES, yonder_svg_bbox and
// yonder_svg_chars): a text's box, getComputedTextLength's length and its
// characters, read through the measure tables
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
    // A tspan's box is the union of all it holds: text, a tspan inside it,
    // and text after, so it starts where its first character does.
    TextMeasure o = text_measure("<text id=t x=10 y=50 font-size=20>H<tspan id=o>H<tspan id=i>HH</tspan>H</tspan>"
                                 "</text>",
                                 "o");
    assert(o.status == SVG_OK && near(o.box[0], 10 + a, 0.4) && near(o.box[2], 4 * a, 0.5));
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
        for (int which = 0; which < 4; ++which)
            for (size_t fail = 1;; ++fail) {
                // Odd: the tables' ledger refuses; from 2: a character read.
                bool tabled = which % 2, chars = which >= 2;
                SvgLedger tables = {.cap = 64 << 20, .fail = tabled ? fail : 0, .admission = fail % 2};
                SvgLedger scratch = {.cap = 64 << 20, .fail = tabled ? 0 : fail, .admission = fail % 2};
                os64_geometry_memory_t tm = {&tables, svg_alloc_test, svg_free_test};
                os64_geometry_memory_t sm = {&scratch, svg_alloc_test, svg_free_test};
                yonder_svg_measures_t *m = yonder_svg_measures_create(&tm);
                if (!m) {
                    assert(tabled && fail == 1);
                    continue;
                }
                yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, NULL};
                double box[4], length;
                yonder_svg_chars_query_t q = {YONDER_SVG_CHAR, 0, 0, 0, 0};
                yonder_svg_chars_t answer;
                const os64_html_node_t *node = named(f.doc->document, ids[k]);
                svg_status_t status =
                    chars ? yonder_svg_chars(m, f.doc, f.cascade, f.tree, 1, 1000, node, &sm, &text, NULL, NULL, &q,
                                             &answer)
                          : yonder_svg_bbox(m, f.doc, f.cascade, f.tree, 1, 1000, node, &sm, &text, NULL, NULL, box,
                                            &length);
                bool reached = (tabled ? tables.calls : scratch.calls) >= fail;
                assert(status == SVG_OK || status == SVG_NO_MEMORY || status == SVG_LIMIT);
                assert(!scratch.live);
                yonder_svg_measures_free(m);
                assert(!tables.live);
                if (!reached) {
                    assert(status == SVG_OK && (chars ? !answer.none && answer.extent[2] > 0 : length > 0));
                    break;
                }
            }
    fixture_free(&f);
}
// THE CHARACTERS (yonder_svg_chars): a picture's texts' characters read
// through one table, as a script's loop over them reads.
typedef struct {
    Fixture f;
    SvgLedger tables, scratch;
    os64_geometry_memory_t tm, sm;
    yonder_svg_measures_t *m;
    yonder_svg_text_t text;
} CharsRead;
static void chars_open_at(CharsRead *r, const char *body, int zoom)
{
    static char html[32768];
    int wrote = snprintf(html, sizeof(html),
             "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 "
             "viewBox='0 0 200 100' style='display:block'>%s</svg>",
             body);
    assert(wrote > 0 && (size_t)wrote < sizeof(html)); // the whole page, or the case is not the one written
    r->f = fixture_make(html);
    if (zoom != 1000)
        layout_fixture(&r->f, 256, zoom, true);
    r->tables = (SvgLedger){.cap = 64 << 20};
    r->scratch = (SvgLedger){.cap = 64 << 20};
    r->tm = (os64_geometry_memory_t){&r->tables, svg_alloc_test, svg_free_test};
    r->sm = (os64_geometry_memory_t){&r->scratch, svg_alloc_test, svg_free_test};
    r->m = yonder_svg_measures_create(&r->tm);
    assert(r->m);
    r->text = (yonder_svg_text_t){text_fonts_test, NULL, s_svg_text, NULL};
}
static void chars_open(CharsRead *r, const char *body)
{
    chars_open_at(r, body, 1000);
}
static yonder_svg_chars_t chars_ask(CharsRead *r, const char *id, yonder_svg_ask_t ask, size_t index, size_t count,
                                    double x, double y)
{
    os64_html_node_t *node = named(r->f.doc->document, id);
    assert(node);
    yonder_svg_chars_query_t q = {ask, index, count, x, y};
    yonder_svg_chars_t out;
    svg_status_t status = yonder_svg_chars(r->m, r->f.doc, r->f.cascade, r->f.tree, 1, (uint32_t)r->f.env.zoom,
                                           node, &r->sm, &r->text, NULL, NULL, &q, &out);
    assert(status == SVG_OK && !r->scratch.live);
    return out;
}
static size_t chars_count(CharsRead *r, const char *id)
{
    return chars_ask(r, id, YONDER_SVG_COUNT, 0, 0, 0, 0).count;
}
static yonder_svg_chars_t chars_at(CharsRead *r, const char *id, size_t index)
{
    return chars_ask(r, id, YONDER_SVG_CHAR, index, 0, 0, 0);
}
static double chars_sub(CharsRead *r, const char *id, size_t index, size_t count)
{
    yonder_svg_chars_t c = chars_ask(r, id, YONDER_SVG_SUBSTRING, index, count, 0, 0);
    assert(!c.none);
    return c.length;
}
static ptrdiff_t chars_hit(CharsRead *r, const char *id, double x, double y)
{
    return chars_ask(r, id, YONDER_SVG_AT, 0, 0, x, y).at;
}
static TextMeasure chars_box(CharsRead *r, const char *id)
{
    TextMeasure out;
    out.status = yonder_svg_bbox(r->m, r->f.doc, r->f.cascade, r->f.tree, 1, (uint32_t)r->f.env.zoom,
                                 named(r->f.doc->document, id), &r->sm, &r->text, NULL, NULL, out.box, &out.length);
    return out;
}
static void chars_close(CharsRead *r)
{
    yonder_svg_measures_free(r->m);
    assert(!r->tables.live && !r->scratch.live);
    fixture_free(&r->f);
}
static void text_chars_cases(double a)
{
    // Each character where the pen was, its advance to the next, and the
    // text's cell: the box's top and height (Chrome 159's plain row: start
    // 100 115.03 127.34..., extent y 21 height 24 at y 40).
    CharsRead r;
    chars_open(&r, "<text id=t x=100 y=50 font-size=20>HHH</text>");
    TextMeasure box = chars_box(&r, "t");
    assert(chars_count(&r, "t") == 3);
    for (size_t i = 0; i < 3; ++i) {
        yonder_svg_chars_t c = chars_at(&r, "t", i);
        assert(!c.none && c.count == 3 && near(c.start[0], 100 + i * a, 0.4) && c.start[1] == 50 &&
               c.end[1] == 50 && near(c.end[0] - c.start[0], a, 0.4));
        assert(c.extent[0] == c.start[0] && c.extent[2] == c.end[0] - c.start[0] && near(c.extent[1], box.box[1], 1e-9) &&
               near(c.extent[3], box.box[3], 1e-9));
        if (i)
            assert(near(c.start[0], chars_at(&r, "t", i - 1).end[0], 1e-9));
    }
    yonder_svg_chars_t past = chars_at(&r, "t", 3);
    assert(past.none && past.count == 3);
    assert(chars_ask(&r, "t", YONDER_SVG_SUBSTRING, 3, 0, 0, 0).none);
    assert(near(chars_sub(&r, "t", 0, 3), box.length, 1e-9) && near(chars_sub(&r, "t", 0, SIZE_MAX), box.length, 1e-9));
    assert(near(chars_sub(&r, "t", 1, 2), chars_at(&r, "t", 2).end[0] - chars_at(&r, "t", 1).start[0], 1e-9) &&
           chars_sub(&r, "t", 2, 0) == 0);
    // A hit: each character's middle; the left and top edges in, the right
    // and bottom out (Chrome: x 100 is 0, 99 is -1).
    for (size_t i = 0; i < 3; ++i) {
        yonder_svg_chars_t c = chars_at(&r, "t", i);
        assert(chars_hit(&r, "t", c.extent[0] + c.extent[2] / 2, c.extent[1] + c.extent[3] / 2) == (ptrdiff_t)i);
    }
    yonder_svg_chars_t c0 = chars_at(&r, "t", 0);
    assert(chars_hit(&r, "t", 100, 50) == 0 && chars_hit(&r, "t", 99.9, 50) == -1 &&
           chars_hit(&r, "t", 100, c0.extent[1]) == 0 && chars_hit(&r, "t", 100, c0.extent[1] - 0.01) == -1 &&
           chars_hit(&r, "t", 100, c0.extent[1] + c0.extent[3]) == -1 && chars_hit(&r, "t", NAN, 50) == -1 &&
           chars_hit(&r, "t", chars_at(&r, "t", 2).end[0], 50) == -1);
    chars_close(&r);
    // Spacing, positions and anchors (Chrome's ls, dx, xl, mid and end rows).
    chars_open(&r, "<text id=ls x=100 y=20 font-size=20 letter-spacing=5>HHH</text>"
                   "<text id=dx x=10 y=40 font-size=20 dx='0 10 -30'>HHH</text>"
                   "<text id=xl x='100 150 120' y=60 font-size=20>HHH</text>"
                   "<text id=mid x=100 y=80 font-size=20 text-anchor=middle>HHH</text>"
                   "<text id=end x=100 y=95 font-size=20 text-anchor=end>HHH</text>");
    assert(near(chars_at(&r, "ls", 0).extent[2], a + 5, 0.4) && near(chars_sub(&r, "ls", 0, 3), 3 * a + 15, 0.4) &&
           near(chars_at(&r, "ls", 1).start[0], 100 + a + 5, 0.4));
    assert(near(chars_at(&r, "dx", 1).start[0], chars_at(&r, "dx", 0).end[0] + 10, 1e-9) &&
           near(chars_at(&r, "dx", 2).start[0], chars_at(&r, "dx", 1).end[0] - 30, 1e-9) &&
           near(chars_sub(&r, "dx", 0, 3), chars_box(&r, "dx").length, 1e-9));
    assert(chars_at(&r, "xl", 0).start[0] == 100 && chars_at(&r, "xl", 1).start[0] == 150 &&
           chars_at(&r, "xl", 2).start[0] == 120);
    double length = chars_box(&r, "mid").length;
    assert(near(chars_at(&r, "mid", 0).start[0], 100 - length / 2, 1e-9) &&
           near(chars_at(&r, "end", 2).end[0], 100, 1e-9) && near(chars_at(&r, "end", 0).start[0], 100 - length, 1e-9));
    chars_close(&r);
    // tspans count their own characters, placed in the text's space; a
    // display:none one has none, a hidden one has its own, answered though
    // nothing is drawn (Chrome's tsp1, none, hid1).
    chars_open(&r, "<text id=t x=10 y=50 font-size=20>H<tspan id=s dy=-10>HH</tspan></text>"
                   "<text id=n x=10 y=70 font-size=20>H<tspan id=ns style='display:none'>HH</tspan>H</text>"
                   "<text id=h x=10 y=90 font-size=20>H<tspan id=hs visibility=hidden>HH</tspan>H</text>"
                   "<text id=l x=100 y=20 font-size=20>H<a id=a>HH</a></text>");
    assert(chars_count(&r, "t") == 3 && chars_count(&r, "s") == 2);
    assert(chars_at(&r, "s", 0).start[0] == chars_at(&r, "t", 1).start[0] && chars_at(&r, "s", 0).start[1] == 40 &&
           near(chars_at(&r, "s", 1).end[0], chars_at(&r, "t", 2).end[0], 1e-9) && chars_at(&r, "s", 2).none);
    assert(near(chars_sub(&r, "s", 0, 9), 2 * a, 0.4));
    assert(chars_count(&r, "n") == 2 && chars_count(&r, "ns") == 0 && chars_at(&r, "ns", 0).none);
    assert(chars_count(&r, "h") == 4 && chars_count(&r, "hs") == 2 && near(chars_at(&r, "hs", 1).extent[2], a, 0.4) &&
           near(chars_at(&r, "hs", 0).start[0], chars_at(&r, "h", 1).start[0], 1e-9));
    assert(chars_count(&r, "a") == 2 && chars_at(&r, "a", 0).start[0] == chars_at(&r, "l", 1).start[0]);
    chars_close(&r);
    // A tspan's characters begin at its first, wherever its children's are;
    // a text at size 0 keeps its characters, each at the pen with nothing
    // to its cell.
    chars_open(&r, "<text id=t x=10 y=50 font-size=20>H<tspan id=o>H<tspan id=i>HH</tspan>H</tspan></text>"
                   "<text id=z x=30 y=80 font-size=0>HH</text>");
    assert(chars_count(&r, "o") == 4 && chars_count(&r, "i") == 2 &&
           chars_at(&r, "o", 0).start[0] == chars_at(&r, "t", 1).start[0] &&
           chars_at(&r, "i", 0).start[0] == chars_at(&r, "t", 2).start[0] &&
           chars_at(&r, "o", 3).start[0] == chars_at(&r, "t", 4).start[0]);
    yonder_svg_chars_t zero = chars_at(&r, "z", 1);
    assert(chars_count(&r, "z") == 2 && zero.start[0] == 30 && zero.extent[2] == 0 && zero.extent[3] == 0 &&
           chars_hit(&r, "z", 30, 80) == -1);
    chars_close(&r);
    // A cluster's units answer the cluster: a surrogate pair is two units
    // with one place, a hit on it finds the first, and a substring counts
    // it once whichever unit it names (Chrome's sur row).
    chars_open(&r, "<text id=t x=10 y=50 font-size=20>H\xF0\x9F\x98\x80H</text>");
    assert(chars_count(&r, "t") == 4);
    yonder_svg_chars_t u1 = chars_at(&r, "t", 1), u2 = chars_at(&r, "t", 2);
    assert(u1.start[0] == u2.start[0] && u1.end[0] == u2.end[0] && u1.extent[2] == u2.extent[2] &&
           near(chars_at(&r, "t", 3).start[0], u1.end[0], 1e-9));
    double pair = u1.end[0] - u1.start[0];
    assert(chars_hit(&r, "t", u1.extent[0] + u1.extent[2] / 2, 50) == 1);
    assert(near(chars_sub(&r, "t", 1, 2), pair, 1e-9) && near(chars_sub(&r, "t", 2, 1), pair, 1e-9) &&
           near(chars_sub(&r, "t", 1, 1), pair, 1e-9) && near(chars_sub(&r, "t", 0, 4), chars_box(&r, "t").length, 1e-9));
    chars_close(&r);
    // A combining mark is its base's cluster (Chrome's comb row: "e" and
    // U+0301 share one start and one extent).
    chars_open(&r, "<text id=t x=10 y=50 font-size=20>e\xCC\x81H</text>");
    yonder_svg_chars_t e = chars_at(&r, "t", 0), mark = chars_at(&r, "t", 1);
    assert(chars_count(&r, "t") == 3 && e.start[0] == mark.start[0] && e.extent[2] == mark.extent[2] &&
           near(chars_at(&r, "t", 2).start[0], e.end[0], 1e-9) && near(chars_sub(&r, "t", 0, 2), e.extent[2], 1e-9));
    chars_close(&r);
    // No ligature: each of "fifl" is its own cluster, found at its middle
    // (Chrome's lig row answers 0 0 2 2; DEBTS.md § SVG text).
    chars_open(&r, "<text id=t x=10 y=50 font-size=20>fifl</text>");
    assert(chars_count(&r, "t") == 4);
    for (size_t i = 0; i < 4; ++i) {
        yonder_svg_chars_t c = chars_at(&r, "t", i);
        assert(c.extent[2] > 0 && chars_hit(&r, "t", c.extent[0] + c.extent[2] / 2, 45) == (ptrdiff_t)i);
    }
    chars_close(&r);
    // White space is what the drawing lays out: collapsed, kept, or none
    // at all (Chrome's ws, pre, empty and spaces rows).
    chars_open(&r, "<text id=c x=10 y=20 font-size=20>  H \t  H\n </text>"
                   "<text id=k x=10 y=40 font-size=20 xml:space=preserve>H  H</text>"
                   "<text id=e x=10 y=60 font-size=20></text><text id=s x=10 y=80 font-size=20>   </text>");
    assert(chars_count(&r, "c") == 3 && chars_count(&r, "k") == 4 && chars_count(&r, "e") == 0 &&
           chars_count(&r, "s") == 0 && chars_at(&r, "e", 0).none && chars_hit(&r, "e", 10, 20) == -1);
    chars_close(&r);
    // What the layout omits has no characters (DEBTS.md § SVG text: Chrome
    // lays a rotated text out); neither has a text not rendered.
    chars_open(&r, "<text id=r x=10 y=20 font-size=20 rotate=30>HHH</text>"
                   "<text id=p x=10 y=40 font-size=20>H<textPath id=tp>HH</textPath></text>"
                   "<g style='display:none'><text id=n x=10 y=60>HHH</text></g>");
    assert(chars_count(&r, "r") == 0 && chars_at(&r, "r", 0).none && chars_count(&r, "p") == 0 &&
           chars_count(&r, "tp") == 0 && chars_count(&r, "n") == 0);
    chars_close(&r);
    // A text in defs is laid out where it stands, alone, at each read
    // (Chrome's def row); a transformed one answers in its own space, and a
    // moved baseline moves the cell, not the start (Chrome's tr, bl rows).
    chars_open(&r, "<defs><text id=d x=10 y=10 font-size=20>HH<tspan id=ds>H</tspan></text></defs>"
                   "<text id=tr transform='translate(30 5)' x=100 y=50 font-size=20>HH</text>"
                   "<text id=p x=10 y=50 font-size=20>HH</text>"
                   "<text id=b x=10 y=80 font-size=20 dominant-baseline=middle>HH</text>");
    assert(chars_count(&r, "d") == 3 && chars_at(&r, "d", 0).start[0] == 10 && chars_at(&r, "d", 0).start[1] == 10 &&
           chars_count(&r, "ds") == 1 && near(chars_at(&r, "ds", 0).start[0], 10 + 2 * a, 0.4));
    assert(chars_at(&r, "tr", 0).start[0] == 100 && chars_at(&r, "tr", 0).start[1] == 50);
    yonder_svg_chars_t plain = chars_at(&r, "p", 0), moved = chars_at(&r, "b", 0);
    assert(moved.start[1] == 80 && near(moved.extent[3], plain.extent[3], 1e-9) &&
           moved.extent[1] - 80 > plain.extent[1] - 50 + 1);
    chars_close(&r);
    // A pen that goes back: each character's extent spans its travel, from
    // where the pen ended, and counts 0 in a substring (DEBTS.md § SVG text;
    // Chrome 159 answers its own numbers).
    chars_open(&r, "<text id=t x=100 y=50 font-size=20 letter-spacing=-20>HHH</text>");
    yonder_svg_chars_t back = chars_at(&r, "t", 1);
    // (`a` is a measured advance; the characters' come from the run's carets.)
    assert(near(back.end[0] - back.start[0], a - 20, 0.01) && back.extent[0] == back.end[0] &&
           near(back.extent[2], back.start[0] - back.end[0], 1e-9) && chars_sub(&r, "t", 0, 3) == 0);
    chars_close(&r);
    // Zoom changes no user-unit answer.
    chars_open(&r, "<text id=t x=100 y=50 font-size=20>HHH</text>");
    yonder_svg_chars_t at1000 = chars_at(&r, "t", 2);
    chars_close(&r);
    chars_open_at(&r, "<text id=t x=100 y=50 font-size=20>HHH</text>", 1500);
    yonder_svg_chars_t at1500 = chars_at(&r, "t", 2);
    assert(near(at1500.start[0], at1000.start[0], 1e-6) && near(at1500.extent[3], at1000.extent[3], 1e-6));
    chars_close(&r);
}
// A character read the table answers is a hit, as a length is: a loop over
// 200 labels' characters makes one table and nothing more.
static void text_chars_cost_cases(void)
{
    static char body[16384];
    body[0] = 0;
    for (int i = 0; i < 200; ++i) {
        char one[96];
        snprintf(one, sizeof(one), "<text id=l%d x=10 y=%d font-size=11>label %d</text>", i, 10 + i % 80, i);
        strncat(body, one, sizeof(body) - strlen(body) - 1);
    }
    CharsRead r;
    chars_open(&r, body);
    assert(chars_count(&r, "l0") == 7);
    yonder_svg_measures_stats_t s = yonder_svg_measures_stats(r.m);
    // Each label's characters are on the table: 48 bytes each.
    size_t want = 0;
    for (int i = 0; i < 200; ++i)
        want += 7 + (i > 9) + (i > 99); // "label 0", "label 10", "label 100"
    assert(s.made == 1 && s.bytes >= want * 48);
    size_t calls = r.tables.calls + r.scratch.calls, asks = s_text_asks.calls;
    for (int i = 0; i < 200; ++i) {
        char id[8];
        snprintf(id, sizeof(id), "l%d", i);
        size_t n = chars_count(&r, id);
        assert(n == 7 + (size_t)(i > 9) + (i > 99));
        for (size_t k = 0; k < n; ++k)
            assert(!chars_at(&r, id, k).none);
        assert(chars_hit(&r, id, 10.5, 10 + i % 80) == 0);
    }
    assert(r.tables.calls + r.scratch.calls == calls && s_text_asks.calls == asks &&
           yonder_svg_measures_stats(r.m).made == 1);
    chars_close(&r);
}
// The table's one allocation refused: the read is refused, nothing is held
// and nothing published, and the next read builds the table whole.
static void text_chars_refusal_cases(void)
{
    for (int admission = 0; admission < 2; ++admission) {
        CharsRead r;
        chars_open(&r, "<text id=t x=10 y=50 font-size=20>H<tspan id=s>HH</tspan></text>");
        // The measures' own record was the ledger's first; the table is next.
        r.tables.fail = r.tables.calls + 1;
        r.tables.admission = admission;
        yonder_svg_chars_query_t q = {YONDER_SVG_COUNT, 0, 0, 0, 0};
        yonder_svg_chars_t out;
        svg_status_t status = yonder_svg_chars(r.m, r.f.doc, r.f.cascade, r.f.tree, 1, 1000,
                                               named(r.f.doc->document, "s"), &r.sm, &r.text, NULL, NULL, &q, &out);
        assert((status == SVG_NO_MEMORY || status == SVG_LIMIT) && out.count == 0 && !r.scratch.live);
        assert(yonder_svg_measures_stats(r.m).made == 0 && yonder_svg_measures_stats(r.m).bytes == 0);
        r.tables.fail = 0;
        assert(chars_count(&r, "s") == 2 && chars_count(&r, "t") == 3 && yonder_svg_measures_stats(r.m).made == 1);
        chars_close(&r);
    }
}
// getCTM of a laid-out text and of the tspan and link inside it: theirs is
// the text's, their own transforms left out (Chrome 159, chrome_slice3.txt
// ctm.t1 and ctm.ts1, at this page's identity viewBox), from rows the
// layout made.
static void text_ctm_cases(void)
{
    CharsRead r;
    chars_open(&r, "<g transform='translate(5 6)'><text id=t x=10 y=50 font-size=20 transform='translate(1 2)'>"
                   "H<tspan id=s transform='scale(9)'>H<a id=l transform='scale(7)'>H</a></tspan></text></g>");
    assert(chars_count(&r, "t") == 3); // laid out with faces: the tspan's rows are the layout's
    static const char *const ids[] = {"t", "s", "l"};
    for (size_t i = 0; i < sizeof(ids) / sizeof(*ids); ++i) {
        yonder_svg_ctm_t m;
        svg_status_t status = yonder_svg_ctm(r.m, r.f.doc, r.f.cascade, r.f.tree, 1, (uint32_t)r.f.env.zoom,
                                             named(r.f.doc->document, ids[i]), &r.sm, &r.text, NULL, NULL, &m);
        assert(status == SVG_OK && !r.scratch.live);
        assert(m.ctm[0] == 1 && m.ctm[1] == 0 && m.ctm[2] == 0 && m.ctm[3] == 1 && m.ctm[4] == 6 && m.ctm[5] == 8);
        assert(memcmp(m.ctm, m.chain, sizeof(m.ctm)) == 0 && m.root == named(r.f.doc->document, "art"));
    }
    chars_close(&r);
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
    text_chars_cases(a);
    text_chars_cost_cases();
    text_chars_refusal_cases();
    text_ctm_cases();
}
