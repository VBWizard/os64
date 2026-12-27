/* Lengths, points along and stroke outlines, against what Chrome answered
 * for the same shapes (tools/svg_captures: svg_curve, svg_path_ends and
 * svg_stroke, each page beside its capture). */
#include "test_svg_stroke_grid.inc"
typedef struct {
    const char *id, *d;
    svg_shape_t shape;
} Measured;
static svg_path_t *measured_path(svg_context_t *c, const Measured *m)
{
    if (m->d) {
        svg_path_t *p = NULL;
        svg_parse_result_t r;
        svg_status_t s = svg_path_parse(c, (svg_string_t){m->d, strlen(m->d)}, &p, &r);
        CHECK(s == SVG_OK || s == SVG_MALFORMED);
        return p;
    }
    svg_path_t *p = NULL;
    svg_parse_result_t r;
    svg_shape_t shape = m->shape;
    shape.flat = true;
    CHECK(svg_path_from_shape(c, &shape, &p, &r) == SVG_OK);
    return p;
}
static svg_measure_t *measured(svg_context_t *c, const Measured *m)
{
    svg_path_t *p = measured_path(c, m);
    svg_measure_t *out = NULL;
    CHECK(svg_measure_create(c, p, &out) == SVG_OK && out);
    /* The measure stands on its own: the path goes first. */
    CHECK(svg_path_release(c, p) == SVG_OK);
    return out;
}
static const Measured curves[] = {
    {"pq", "M0 0 Q50 100 100 0", {0}},
    {"pc", "M0 0 C0 100 100 100 100 0", {0}},
    {"pa", "M0 0 A50 50 0 0 1 100 0", {0}},
    {"pcirc", "M0 0 A50 50 0 1 1 0 0.001", {0}},
    {"rrx", NULL, {.kind = SVG_SHAPE_RECT, .width = 30, .height = 40, .rx = 5, .ry = 5}},
    {"cc", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 10, .ry = 10}},
    {"ee", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 20, .ry = 10}},
    {"q2", "M0 0 Q10 30 40 5", {0}},
    {"q3", "M0 0 Q300 0 300 300", {0}},
    {"q4", "M0 0 Q1 2 3 0", {0}},
    {"c2", "M0 0 C30 -40 60 80 100 10", {0}},
    {"c3", "M0 0 C200 0 0 200 200 200", {0}},
    {"c4", "M0 0 C1 3 2 -3 3 0", {0}},
    {"a2", "M0 0 A5 5 0 0 1 10 0", {0}},
    {"a3", "M0 0 A100 100 0 0 1 200 0", {0}},
    {"a4", "M0 0 A30 10 0 0 1 60 0", {0}},
    {"a5", "M0 0 A20 20 0 0 0 20 20", {0}},
    {"a6", "M0 0 A50 50 0 0 1 50 50", {0}},
    {"a7", "M0 0 A50 50 30 1 0 40 10", {0}},
    {"c1", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 1, .ry = 1}},
    {"c5", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 5, .ry = 5}},
    {"c50", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 50, .ry = 50}},
    {"c100", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 100, .ry = 100}},
    {"e2", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 100, .ry = 30}},
    {"e3", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 3, .ry = 8}},
    {"r2", NULL, {.kind = SVG_SHAPE_RECT, .width = 100, .height = 60, .rx = 20, .ry = 20}},
    {"r3", NULL, {.kind = SVG_SHAPE_RECT, .width = 10, .height = 10, .rx = 5, .ry = 5}},
    {"r4", NULL, {.kind = SVG_SHAPE_RECT, .width = 200, .height = 100, .rx = 50, .ry = 20}},
    {"mix", "M0 0 Q20 40 40 0 T80 0 S120 -40 140 0 A10 10 0 0 0 160 0", {0}},
};
/* A conic's length is Chrome's own sum, held to the rounding Chrome's float
 * sum has. The other curves are measured nearer their true length than
 * that sum is, and are held to a part in a million. */
static void curve_lengths(void)
{
    Ledger l = {0};
    svg_context_t *c = context(&l);
    FILE *f = fopen(SVG_CAPTURES "/svg_curve_headless159.txt", "r");
    CHECK(f);
    char line[4096];
    size_t lengths = 0, points = 0;
    while (fgets(line, sizeof(line), f)) {
        char *bar = strchr(line, '|');
        bool length = !strncmp(line, "len.", 4);
        if (!bar || (!length && strncmp(line, "at.", 3)))
            continue;
        *bar = 0;
        const char *id = line + (length ? 4 : 3);
        const Measured *m = NULL;
        for (size_t i = 0; i < sizeof(curves) / sizeof(curves[0]); ++i)
            if (!strcmp(id, curves[i].id))
                m = &curves[i];
        CHECK(m);
        svg_measure_t *measure = measured(c, m);
        if (length) {
            double want = strtod(bar + 1, NULL), got = svg_measure_length(measure);
            double bound = (m->d ? 1e-6 : 2e-7) * want;
            if (fabs(got - want) > bound)
                fprintf(stderr, "%s: length %.9g, Chrome %.9g\n", id, got, want);
            CHECK(fabs(got - want) <= bound);
            ++lengths;
        } else {
            double along, x, y;
            int used;
            for (const char *at = bar + 1; sscanf(at, " %lf:%lf,%lf%n", &along, &x, &y, &used) == 3;
                 at += used) {
                os64_geometry_point_t p;
                bool empty;
                CHECK(svg_measure_point(c, measure, along, &empty, &p) == SVG_OK && !empty);
                double off = hypot(p.x - x, p.y - y);
                if (off > (m->d ? 5e-4 : 1e-4))
                    fprintf(stderr, "%s at %g: %.7g,%.7g, Chrome %.7g,%.7g\n", id, along, p.x, p.y,
                            x, y);
                CHECK(off <= (m->d ? 5e-4 : 1e-4));
                ++points;
            }
        }
        CHECK(svg_measure_release(c, measure) == SVG_OK);
    }
    fclose(f);
    CHECK(lengths == 29 && points == 377);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
#define RECT_AT(...) NULL, {.kind = SVG_SHAPE_RECT, .x = 3, .y = 4, __VA_ARGS__}
static const Measured ends[] = {
    {"lead", "M5 5 M10 10 h10", {0}},
    {"trail", "M0 0 h10 M50 50", {0}},
    {"mid", "M0 0 h10 M50 50 M70 70 h10", {0}},
    {"zeroline", "M5 5 L5 5", {0}},
    {"closealone", "M5 5 Z", {0}},
    {"zmid", "M0 0 h10 v10 Z h5", {0}},
    {"zz", "M0 0 h10 Z Z", {0}},
    {"zclosed", "M0 0 h10 v10 L0 0 Z", {0}},
    {"zerothen", "M0 0 L0 0 h10", {0}},
    {"curve0", "M5 5 C5 5 5 5 5 5", {0}},
    {"cubicline", "M0 0 C0 0 30 0 30 0", {0}},
    {"cuspback", "M0 0 C40 0 -10 0 30 0", {0}},
    {"tail0", "M0 0 h10 l0 0", {0}},
    {"frac", "M0 0 h0.1 h0.2", {0}},
    {"huge", "M0 0 h1e38 h1e38", {0}},
    {"errfirst", "L5 5", {0}},
    {"ellx", NULL, {.kind = SVG_SHAPE_ELLIPSE, .x = 20, .y = 20, .rx = 10}},
    {"elly", NULL, {.kind = SVG_SHAPE_ELLIPSE, .x = 20, .y = 20, .ry = 10}},
    {"circ0", NULL, {.kind = SVG_SHAPE_ELLIPSE, .x = 20, .y = 20}},
    {"rect0h", RECT_AT(.width = 30)},
    {"rect0w", RECT_AT(.height = 30)},
    {"rect0wr", RECT_AT(.height = 30, .rx = 5, .ry = 5)},
    {"rect00", RECT_AT(.width = 0)},
    {"rrect", RECT_AT(.width = 30, .height = 20, .rx = 5, .ry = 5)},
    {"rrx", RECT_AT(.width = 30, .height = 20, .rx = 5)},
    {"pill", NULL, {.kind = SVG_SHAPE_RECT, .width = 30, .height = 20, .rx = 15, .ry = 10}},
    {"circ", NULL, {.kind = SVG_SHAPE_ELLIPSE, .x = 20, .y = 20, .rx = 10, .ry = 10}},
    {"line0", NULL, {.kind = SVG_SHAPE_LINE, .x = 3, .y = 4, .x2 = 3, .y2 = 4}},
    {"poly1", NULL, {.kind = SVG_SHAPE_POLYGON, .points = {"3,4", 3}}},
    {"pline0", NULL, {.kind = SVG_SHAPE_POLYLINE, .points = {"", 0}}},
    {"pline1", NULL, {.kind = SVG_SHAPE_POLYLINE, .points = {"3,4", 3}}},
    {"gon2", NULL, {.kind = SVG_SHAPE_POLYGON, .points = {"0,0 10,0", 8}}},
};
/* The distances svg_path_ends.html asks each shape for. */
static const struct {
    const char *id;
    double along[5];
    unsigned count;
} asked[] = {
    {"lead", {0, 1, 10, 20}, 4},   {"trail", {0, 10, 11, 99}, 4},
    {"mid", {10, 10.00001, 10.5, 20}, 4},
    {"zeroline", {0, 1}, 2},       {"closealone", {0, 1}, 2},
    {"zmid", {20, 34.14, 34.2, 39.2}, 4},
    {"zz", {20, 25}, 2},           {"zclosed", {34.14, 35}, 2},
    {"zerothen", {0, 5}, 2},       {"curve0", {0, 1}, 2},
    {"cubicline", {0, 3, 15, 30}, 4},
    {"cuspback", {0, 10, 20, 40}, 4},
    {"tail0", {10, 11}, 2},        {"frac", {0.1, 0.3, 0.05}, 3},
    {"huge", {0, 1e38}, 2},        {"errfirst", {0}, 1},
    {"ellx", {0, 5}, 2},           {"elly", {0, 5}, 2},
    {"circ0", {0}, 1},             {"rect0h", {0, 10, 40}, 3},
    {"rect0w", {0, 10, 40}, 3},    {"rect0wr", {0, 10, 40}, 3},
    {"rect00", {0}, 1},            {"rrect", {0, 1, 20, 21, 1e9}, 5},
    {"rrx", {0, 1}, 2},            {"pill", {0, 1}, 2},
    {"circ", {0, 1, 1e9}, 3},      {"line0", {0, 3}, 2},
    {"poly1", {0}, 1},             {"pline0", {0}, 1},
    {"pline1", {0}, 1},            {"gon2", {5, 15, 20}, 3},
};
static void path_ends(void)
{
    Ledger l = {0};
    svg_context_t *c = context(&l);
    FILE *f = fopen(SVG_CAPTURES "/svg_path_ends_headless159.txt", "r");
    CHECK(f);
    char line[1024];
    size_t seen = 0;
    while (fgets(line, sizeof(line), f)) {
        size_t n = strcspn(line, "|"), i = 0;
        while (i < sizeof(ends) / sizeof(ends[0]) &&
               (strlen(ends[i].id) != n || strncmp(line, ends[i].id, n)))
            ++i;
        if (i == sizeof(ends) / sizeof(ends[0]) || !line[n])
            continue;
        CHECK(!strcmp(ends[i].id, asked[i].id));
        svg_measure_t *m = measured(c, &ends[i]);
        char *at;
        double want = strtod(line + n + 1, &at), got = svg_measure_length(m);
        double unit = fmax(1, want) * 1e-6;
        if (fabs(got - want) > unit)
            fprintf(stderr, "%s: length %.9g, Chrome %.9g\n", ends[i].id, got, want);
        CHECK(fabs(got - want) <= unit);
        ++at;
        for (unsigned j = 0; j < asked[i].count; ++j) {
            os64_geometry_point_t p;
            bool empty;
            CHECK(svg_measure_point(c, m, (float)asked[i].along[j], &empty, &p) == SVG_OK);
            if (empty) {
                CHECK(!strncmp(at, "T:InvalidStateError", 19) && got == 0);
                continue;
            }
            double x, y;
            int used;
            CHECK(sscanf(at, " %lf,%lf%n", &x, &y, &used) == 2);
            at += used;
            /* Chrome's own rounding at a corner is what the bound is for:
             * zmid answers 0.0015 where 34.14 of 34.142 is 0.0015. */
            if (hypot(p.x - x, p.y - y) > 5e-4 * fmax(1, fabs(x) / 1e6))
                fprintf(stderr, "%s at %g: %.7g,%.7g, Chrome %.7g,%.7g\n", ends[i].id,
                        asked[i].along[j], p.x, p.y, x, y);
            CHECK(hypot(p.x - x, p.y - y) <= 5e-4 * fmax(1, fabs(x) / 1e6));
        }
        CHECK(svg_measure_release(c, m) == SVG_OK);
        ++seen;
    }
    fclose(f);
    CHECK(seen == sizeof(ends) / sizeof(ends[0]));
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
/* What the captures do not hold: sizes past any page's. */
static void measure_limits(void)
{
    Ledger l = {0};
    svg_context_t *c = context(&l);
    /* A quarter too large to settle in the depth allowed is still within a
     * float of its true length. */
    Measured vast = {"", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 1e9, .ry = 1e9}};
    svg_measure_t *m = measured(c, &vast);
    CHECK(fabs(svg_measure_length(m) / (2 * PI * 1e9) - 1) < 1e-7);
    CHECK(svg_measure_release(c, m) == SVG_OK);
    /* Past a double there is no length and every distance is at the start. */
    Measured past = {"", "M-1e308 0 L1.7e308 0 L-1.7e308 0", {0}};
    m = measured(c, &past);
    os64_geometry_point_t p;
    bool empty;
    CHECK(isinf(svg_measure_length(m)));
    CHECK(svg_measure_point(c, m, 1e9, &empty, &p) == SVG_OK && !empty && p.x == -1e308);
    CHECK(svg_measure_point(c, m, NAN, &empty, &p) == SVG_BAD_ARGUMENT);
    CHECK(svg_measure_release(c, m) == SVG_OK);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
/* Points per shape where our outline and Chrome's answer differ. `tiny` is a
 * stroke 0.01 wide: by exact distance 353 points are inside, both browsers
 * say 96 and ours is wrong at 2. Everywhere else a point that differs lies
 * within GRID_NEAR of a point whose answer is Chrome's. */
#define GRID_NEAR 0.23
static const struct {
    const char *id;
    size_t most;
} differ[] = {{"tiny", 423},  {"cubic", 3}, {"loop", 5}, {"cusp", 3}, {"fat", 3},
              {"tight", 1},   {"arc", 4},   {"disc", 9}, {"dash", 8}, {"dashoff", 5}};
static svg_geometry_t *grid_outline(svg_context_t *c, const StrokeGrid *g)
{
    svg_path_t *p = parse(c, g->d, SVG_OK);
    svg_stroke_options_t o = grid_options(g);
    svg_geometry_t *out = NULL;
    svg_status_t s = svg_stroke_outline(c, p, &o, &out);
    if (s != SVG_OK)
        fprintf(stderr, "%s: outline status %d\n", g->id, s);
    CHECK(s == SVG_OK && out);
    CHECK(svg_path_release(c, p) == SVG_OK);
    return out;
}
static bool grid_flips(svg_context_t *c, const svg_geometry_t *g, os64_geometry_point_t p, bool to)
{
    for (int ring = 1; ring <= 24; ++ring)
        for (int turn = 0; turn < 16; ++turn) {
            double r = GRID_NEAR * ring / 24, a = PI * turn / 8;
            bool inside = false;
            CHECK(svg_geometry_contains(
                      c, g, (os64_geometry_point_t){p.x + r * cos(a), p.y + r * sin(a)},
                      &inside) == SVG_OK);
            if (inside == to)
                return true;
        }
    return false;
}
static void stroke_grids(void)
{
    Ledger l = {0};
    svg_context_t *c = context(&l);
    FILE *f = fopen(SVG_CAPTURES "/svg_stroke_headless159.txt", "r");
    CHECK(f);
    StrokeGrid grid;
    size_t shapes = 0, total = 0;
    while (grid_next(f, &grid)) {
        svg_geometry_t *outline = grid_outline(c, &grid);
        size_t wrong = 0, allowed = 0;
        for (size_t i = 0; i < sizeof(differ) / sizeof(differ[0]); ++i)
            if (!strcmp(differ[i].id, grid.id))
                allowed = differ[i].most;
        for (int y = 0; y < GRID_Y; ++y)
            for (int x = 0; x < GRID_X; ++x) {
                os64_geometry_point_t p = grid_point(&grid, x, y);
                bool inside = false;
                CHECK(svg_geometry_contains(c, outline, p, &inside) == SVG_OK);
                if (inside == grid.inside[y][x])
                    continue;
                ++wrong;
                CHECK(!strcmp(grid.id, "tiny") ||
                      grid_flips(c, outline, p, grid.inside[y][x]));
            }
        if (wrong > allowed)
            fprintf(stderr, "%s: %zu points differ from Chrome, %zu allowed\n", grid.id, wrong,
                    allowed);
        CHECK(wrong <= allowed);
        total += wrong;
        CHECK(svg_geometry_release(c, outline) == SVG_OK);
        ++shapes;
    }
    fclose(f);
    CHECK(shapes == 30);
    printf("Stroke grids: %zu of %zu points differ from Chrome\n", total, shapes * GRID_X * GRID_Y);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
/* Chrome's answers on an edge and beside it, where a grid never lands. */
static void stroke_edges(void)
{
    static const struct {
        const char *d;
        double width;
        os64_geometry_cap_t cap;
        os64_geometry_join_t join;
        double dash, x, y;
        bool inside;
    } rows[] = {
        {"M0 0h100", 10, 0, 0, 0, 50, 4, true},     {"M0 0h100", 10, 0, 0, 0, 50, 5, true},
        {"M0 0h100", 10, 0, 0, 0, 50, 6, false},    {"M0 0h100", 10, 0, 0, 0, 50, -5, true},
        {"M0 0h100", 10, 0, 0, 0, 101, 0, false},   {"M0 0h100", 10, 0, 0, 0, -1, 0, false},
        {"M0 0h100", 10, 2, 0, 0, 103, 0, true},    {"M0 0h100", 10, 2, 0, 0, 104, 4, true},
        {"M0 0h100", 10, 2, 0, 0, 106, 0, false},   {"M0 0h100", 10, 1, 0, 0, 103, 2, true},
        {"M0 0h100", 10, 1, 0, 0, 104, 4, false},   {"M0 0h100", 10, 1, 0, 0, -3, 3, true},
        {"M0 0h100", 1, 0, 0, 0, 50, .4, true},     {"M0 0h100", 1, 0, 0, 0, 50, .6, false},
        {"M0 0h50v50", 10, 0, 0, 0, 54, -4, true},  {"M0 0h50v50", 10, 0, 0, 0, 53, -3, true},
        {"M0 0h50v50", 10, 0, 0, 0, 55, 0, true},   {"M0 0h50v50", 10, 0, 3, 0, 54, -4, false},
        {"M0 0h50v50", 10, 0, 3, 0, 53, -3, false}, {"M0 0h50v50", 10, 0, 3, 0, 52, -2, true},
        {"M0 0h100", 10, 0, 0, 10, 5, 0, true},     {"M0 0h100", 10, 0, 0, 10, 15, 0, false},
        {"M0 0h100", 10, 0, 0, 10, 25, 0, true},
        /* Drawn from nothing, but with the cap's own ink. */
        {"M5 5L5 5", 4, 0, 0, 0, 5, 5, false},      {"M5 5L5 5", 4, 1, 0, 0, 6, 6, true},
        {"M5 5L5 5", 4, 1, 0, 0, 7.5, 5, false},    {"M5 5h0", 4, 2, 0, 0, 6.5, 6.5, true},
        {"M5 5Z", 4, 1, 0, 0, 6, 6, true},          {"M5 5", 4, 1, 0, 0, 5, 5, false},
        {"", 4, 1, 0, 0, 0, 0, false},              {"M0 0h100", 0, 0, 0, 0, 50, 0, false},
    };
    Ledger l = {0};
    svg_context_t *c = context(&l);
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        svg_path_t *p = parse(c, rows[i].d, SVG_OK);
        double dash[] = {rows[i].dash, rows[i].dash};
        svg_stroke_options_t o = {.geometry = os64_freetype_geometry_v1(),
                                  .map = identity,
                                  .stroke = {rows[i].width, 4, rows[i].cap, rows[i].join},
                                  .dash = {rows[i].dash ? dash : NULL, rows[i].dash ? 2 : 0, 0},
                                  .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
        svg_geometry_t *g = NULL;
        bool inside = !rows[i].inside;
        CHECK(svg_stroke_outline(c, p, &o, &g) == SVG_OK && g);
        CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){rows[i].x, rows[i].y},
                                    &inside) == SVG_OK);
        if (inside != rows[i].inside)
            fprintf(stderr, "stroke edge row %zu\n", i);
        CHECK(inside == rows[i].inside);
        CHECK(svg_geometry_release(c, g) == SVG_OK);
        CHECK(svg_path_release(c, p) == SVG_OK);
    }
    /* The map is the space the pen is round in: a line drawn at twice its
     * size under a pen of ten reaches five from it there. */
    svg_path_t *p = parse(c, "M0 0h100", SVG_OK);
    svg_stroke_options_t o = {.geometry = os64_freetype_geometry_v1(),
                              .map = {2, 0, 0, 2, 1000, 0},
                              .stroke = {10, 4, OS64_GEOMETRY_BUTT, OS64_GEOMETRY_MITER},
                              .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
    svg_geometry_t *g = NULL;
    bool inside = false;
    CHECK(svg_stroke_outline(c, p, &o, &g) == SVG_OK);
    CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){1190, 5}, &inside) == SVG_OK && inside);
    CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){1190, 5.1}, &inside) == SVG_OK && !inside);
    CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){NAN, 0}, &inside) == SVG_OK && !inside);
    CHECK(svg_geometry_release(c, g) == SVG_OK);
    CHECK(svg_path_release(c, p) == SVG_OK);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
/* Dashes scaled by the length the page gives, where they end, and dashes and
 * subpaths too short to have a direction: a dot under a round or square cap
 * (svg_loose_ends and svg_ring_dashes, beside their captures). */
static void stroke_periods(void)
{
    enum { BUTT, ROUND, SQUARE };
#define RING "M10 0A10 10 0 0 1 -10 0A10 10 0 0 1 10 0"
    static const struct {
        const char *d;
        double width;
        int cap;
        double length, dash[2], x, y;
        bool inside;
    } rows[] = {
        /* The last of five dashes ends at 9.9 with its cap, and no sixth
         * begins at 11. */
        {"M0 0H11", 2, ROUND, 1, {.1, .1}, .5, 0, true},
        {"M0 0H11", 2, ROUND, 1, {.1, .1}, 10.8, 0, true},
        {"M0 0H11", 2, ROUND, 1, {.1, .1}, 11.5, 0, false},
        {"M0 0H11", 2, SQUARE, 1, {.1, .1}, 10.8, .9, true},
        {"M0 0H11", 2, SQUARE, 1, {.1, .1}, 11.5, 0, false},
        {"M0 0H11", .4, BUTT, 1, {.1, .1}, .5, 0, true},
        {"M0 0H11", .4, BUTT, 1, {.1, .1}, 1.6, 0, false},
        {"M0 0H11", .4, ROUND, 1, {0, .1}, 9.9, 0, true},
        {"M0 0H11", .4, ROUND, 1, {0, .1}, 11, 0, false},
        {"M0 0c10 20 30 -20 41 0", 2, ROUND, 1, {.1, .1}, 1, .7, true},
        {"M0 0c10 20 30 -20 41 0", 2, ROUND, 1, {.1, .1}, 41, 0, false},
        /* A ring's own length, not the shorter one it measures. */
        {RING, .2, BUTT, 100, {25, 75}, 9.9985, .1745, true},
        {RING, .2, BUTT, 100, {25, 75}, 9.9985, -.1745, false},
        {RING, .2, BUTT, 100, {50, 50}, -9.9985, .1745, true},
        {RING, .2, BUTT, 100, {50, 50}, -9.9985, -.1745, false},
        /* Given in user units, whatever the map. */
        {"M0 0H4000", 10, BUTT, 4, {1, 1}, 900, 0, true},
        {"M0 0H4000", 10, BUTT, 4, {1, 1}, 1100, 0, false},
        /* Dots. */
        {"M0 0h100", 4, ROUND, 0, {1e-7, 10}, 51, 1, true},
        {"M0 0h100", 4, ROUND, 0, {1e-7, 10}, 51.6, 1.6, false},
        {"M0 0h100", 4, SQUARE, 0, {1e-7, 10}, 51.6, 1.6, true},
        {"M0 0h100", 4, ROUND, 0, {1e-7, 10}, 55, 0, false},
        {"M0 0h100", 4, BUTT, 0, {1e-7, 10}, 50, 0, false},
        {"M0 0h100M50 20h1e-7M50 40h40", 4, ROUND, 0, {0}, 51, 21, true},
        {"M0 0h100M50 20h1e-7M50 40h40", 4, ROUND, 0, {0}, 51.6, 21.6, false},
        {"M0 0h100M50 20h1e-7M50 40h40", 4, SQUARE, 0, {0}, 51.6, 21.6, true},
        {"M0 0h100M50 20h1e-7M50 40h40", 4, ROUND, 0, {0}, 80, 41, true},
        {"M0 0h100M50 20h1e-7M50 40h40", 4, ROUND, 0, {0}, 80, 1, true},
        {"M0 0h100M50 20v1e-5h1e-5z", 4, ROUND, 0, {0}, 51, 21, true},
    };
#undef RING
    Ledger l = {0};
    svg_context_t *c = context(&l);
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        svg_path_t *p = parse(c, rows[i].d, SVG_OK);
        svg_stroke_options_t o = {.geometry = os64_freetype_geometry_v1(),
                                  .map = identity,
                                  .stroke = {rows[i].width, 4,
                                             rows[i].cap == ROUND    ? OS64_GEOMETRY_ROUND_CAP
                                             : rows[i].cap == SQUARE ? OS64_GEOMETRY_SQUARE
                                                                     : OS64_GEOMETRY_BUTT,
                                             OS64_GEOMETRY_MITER},
                                  .dash = {rows[i].dash, rows[i].dash[1] > 0 ? 2 : 0, 0, rows[i].length},
                                  .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
        svg_geometry_t *g = NULL;
        bool inside = !rows[i].inside;
        CHECK(svg_stroke_outline(c, p, &o, &g) == SVG_OK && g);
        CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){rows[i].x, rows[i].y}, &inside) == SVG_OK);
        if (inside != rows[i].inside)
            fprintf(stderr, "stroke period row %zu\n", i);
        CHECK(inside == rows[i].inside);
        CHECK(svg_geometry_release(c, g) == SVG_OK);
        CHECK(svg_path_release(c, p) == SVG_OK);
    }
    /* Under a map of two the dashes are still parts of the 100 the path is,
     * laid along the 200 it is drawn as. */
    svg_path_t *p = parse(c, "M0 0h100", SVG_OK);
    svg_stroke_options_t o = {.geometry = os64_freetype_geometry_v1(),
                              .map = {2, 0, 0, 2, 0, 0},
                              .stroke = {10, 4, OS64_GEOMETRY_BUTT, OS64_GEOMETRY_MITER},
                              .dash = {(const double[]){1, 1}, 2, 0, 10},
                              .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
    svg_geometry_t *g = NULL;
    bool first = false, second = true;
    CHECK(svg_stroke_outline(c, p, &o, &g) == SVG_OK);
    CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){9, 0}, &first) == SVG_OK && first);
    CHECK(svg_geometry_contains(c, g, (os64_geometry_point_t){11, 0}, &second) == SVG_OK && !second);
    CHECK(svg_geometry_release(c, g) == SVG_OK);
    CHECK(svg_path_release(c, p) == SVG_OK);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
static svg_status_t outline_of(svg_context_t *c, const char *d, const svg_stroke_options_t *o,
                               svg_geometry_t **g)
{
    svg_path_t *p = parse(c, d, SVG_OK);
    svg_status_t s = svg_stroke_outline(c, p, o, g);
    CHECK((s == SVG_OK) == (*g != NULL));
    CHECK(svg_path_release(c, p) == SVG_OK);
    return s;
}
static void stroke_refusals(void)
{
    Ledger l = {0};
    svg_context_t *c = context(&l);
    const svg_stroke_options_t good = {.geometry = os64_freetype_geometry_v1(),
                                       .map = identity,
                                       .stroke = {10, 4, OS64_GEOMETRY_ROUND_CAP,
                                                  OS64_GEOMETRY_ROUND_JOIN},
                                       .dash = {(const double[]){12, 14, 3}, 3, 5, 170},
                                       .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
    const char *d = "M10 80C10 0 90 0 90 80M50 60h1e-7";
    svg_geometry_t *g = NULL;
    /* A geometry table from before outline_commands, by its size or by an
     * empty member, answers UNSUPPORTED and is not read past its end. */
    os64_geometry_backend_t table = *good.geometry;
    svg_stroke_options_t o = good;
    o.geometry = &table;
    table.struct_size = offsetof(os64_geometry_backend_t, outline_commands);
    CHECK(outline_of(c, d, &o, &g) == SVG_UNSUPPORTED);
    table.struct_size = sizeof(table);
    table.outline_commands = NULL;
    CHECK(outline_of(c, d, &o, &g) == SVG_UNSUPPORTED);
    o = good;
    o.stroke.join = OS64_GEOMETRY_ARCS;
    CHECK(outline_of(c, d, &o, &g) == SVG_UNSUPPORTED);
    o = good;
    o.stroke.width = NAN;
    CHECK(outline_of(c, d, &o, &g) == SVG_BAD_ARGUMENT);
    o = good;
    o.stroke.miter_limit = .5;
    CHECK(outline_of(c, d, &o, &g) == SVG_BAD_ARGUMENT);
    o = good;
    o.max_geometry_work = 100;
    CHECK(outline_of(c, d, &o, &g) == SVG_LIMIT);
    o = good;
    o.map.a = INFINITY;
    CHECK(outline_of(c, d, &o, &g) == SVG_BAD_ARGUMENT);
    o.map.a = 1e300;
    CHECK(outline_of(c, "M0 0L1e300 0", &o, &g) == SVG_LIMIT);
    /* A length so short that the dashes it scales are no numbers. */
    o = good;
    o.dash.path_length = 1e-310;
    CHECK(outline_of(c, d, &o, &g) == SVG_LIMIT);
    o.dash.offset = 1e300;
    o.dash.values = (const double[]){0, 0, 0};
    CHECK(outline_of(c, d, &o, &g) == SVG_LIMIT);
    o.dash.path_length = -1;
    CHECK(outline_of(c, d, &o, &g) == SVG_BAD_ARGUMENT);
    o.dash.path_length = NAN;
    CHECK(outline_of(c, d, &o, &g) == SVG_BAD_ARGUMENT);
    /* More dashes than the engine takes commands, by their size or by what
     * they are calibrated to. */
    o = good;
    o.dash = (svg_dash_t){(const double[]){.01, .01}, 2, 0, 0};
    CHECK(outline_of(c, d, &o, &g) == SVG_LIMIT);
    o.dash = (svg_dash_t){(const double[]){1, 1}, 2, 0, 1e6};
    CHECK(outline_of(c, d, &o, &g) == SVG_LIMIT);
    /* A path of more segments than it takes. */
    char *big = malloc(OS64_GEOMETRY_COMMAND_MAX * 2 + 8), *at = big;
    CHECK(big);
    at += sprintf(at, "M0 0");
    for (unsigned i = 0; i < OS64_GEOMETRY_COMMAND_MAX; ++i)
        at += sprintf(at, "%c1", i % 2 ? 'h' : 'v');
    o = good;
    o.dash = (svg_dash_t){0};
    CHECK(outline_of(c, big, &o, &g) == SVG_LIMIT);
    free(big);
    /* Every allocation refused and every poll cancelled gives everything
     * back, for the measure and for the outline. */
    const Measured shapes[] = {{"", "M0 0Q50 100 100 0A30 10 0 0 1 60 0", {0}},
                               {"", NULL, {.kind = SVG_SHAPE_ELLIPSE, .rx = 90, .ry = 40}}};
    for (unsigned i = 0; i < 2; ++i) {
        svg_path_t *p = measured_path(c, &shapes[i]);
        svg_measure_t *m = NULL;
        size_t before = l.live, allocations = l.allocations, polls = l.polls;
        CHECK(svg_measure_create(c, p, &m) == SVG_OK);
        CHECK(svg_measure_release(c, m) == SVG_OK && l.live == before);
        allocations = l.allocations - allocations;
        polls = l.polls - polls;
        for (size_t j = 1; j <= allocations; ++j)
            for (int admission = 0; admission < 2; ++admission) {
                l.fail = l.allocations + j;
                l.admission = admission;
                CHECK(svg_measure_create(c, p, &m) == (admission ? SVG_LIMIT : SVG_NO_MEMORY));
                CHECK(!m && l.live == before);
            }
        l.fail = 0;
        for (size_t j = 1; j <= polls; ++j) {
            l.cancel = l.polls + j;
            CHECK(svg_measure_create(c, p, &m) == SVG_CANCELLED && !m && l.live == before);
        }
        l.cancel = 0;
        CHECK(svg_measure_create(c, p, &m) == SVG_OK);
        os64_geometry_point_t q;
        bool empty;
        polls = l.polls;
        CHECK(svg_measure_point(c, m, 40, &empty, &q) == SVG_OK);
        polls = l.polls - polls;
        for (size_t j = 1; j <= polls; ++j) {
            l.cancel = l.polls + j;
            CHECK(svg_measure_point(c, m, 40, &empty, &q) == SVG_CANCELLED);
        }
        l.cancel = 0;
        CHECK(svg_path_release(c, p) == SVG_OK);
        CHECK(svg_destroy(c) == SVG_BUSY); /* A measure is a product. */
        CHECK(svg_measure_release(c, m) == SVG_OK);
    }
    svg_path_t *p = parse(c, d, SVG_OK);
    size_t before = l.live, allocations = l.allocations, polls = l.polls;
    CHECK(svg_stroke_outline(c, p, &good, &g) == SVG_OK);
    size_t count;
    CHECK(svg_geometry_commands(g, &count) && count);
    CHECK(svg_geometry_release(c, g) == SVG_OK && l.live == before);
    allocations = l.allocations - allocations;
    polls = l.polls - polls;
    for (size_t j = 1; j <= allocations; ++j)
        for (int admission = 0; admission < 2; ++admission) {
            l.fail = l.allocations + j;
            l.admission = admission;
            svg_status_t s = svg_stroke_outline(c, p, &good, &g);
            CHECK(s == (admission ? SVG_LIMIT : SVG_NO_MEMORY));
            CHECK(!g && l.live == before);
        }
    l.fail = 0;
    for (size_t j = 1; j <= polls; j += j < 64 ? 1 : polls / 97 + 1) {
        l.cancel = l.polls + j;
        CHECK(svg_stroke_outline(c, p, &good, &g) == SVG_CANCELLED && !g && l.live == before);
    }
    l.cancel = 0;
    /* Dashes past the limit are refused here, and no memory is told apart
     * from that at every allocation on the way. */
    o = good;
    o.dash = (svg_dash_t){(const double[]){1, 1}, 2, 0, 5000};
    allocations = l.allocations;
    CHECK(svg_stroke_outline(c, p, &o, &g) == SVG_LIMIT && !g && l.live == before);
    allocations = l.allocations - allocations;
    l.admission = false;
    for (size_t j = 1; j <= allocations; ++j) {
        l.fail = l.allocations + j;
        CHECK(svg_stroke_outline(c, p, &o, &g) == SVG_NO_MEMORY && !g && l.live == before);
    }
    l.fail = 0;
    CHECK(svg_path_release(c, p) == SVG_OK);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
/* pathLength's text, as Chrome read it back (svg_number_text, beside its
 * capture). */
static void number_attributes(void)
{
    static const struct {
        const char *text;
        bool good;
        double value;
    } rows[] = {{"10", true, 10},   {"0", true, 0},    {"-10", true, -10}, {"abc", false, 0},
                {"10px", false, 0}, {"", false, 0},    {" 10 ", true, 10}, {"1e1", true, 10},
                {"1e40", false, 0}, {"0.5", true, .5}, {"50%", false, 0},  {"0.1", true, 0.1f},
                {"10 10", false, 0}, {"1e999", false, 0}, {"5.", false, 0}, {"-5. ", false, 0},
                {"5.e1", false, 0}, {".5", true, .5}, {"+.5", true, .5},   {"1e1.", false, 0},
                {"10,", true, 10},  {"10 , ", true, 10}, {"10,,", false, 0}, {",10", false, 0},
                {"10,5", false, 0}, {"5.,", false, 0}, {"-10,", true, -10}, {",", false, 0}};
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        double v = 7;
        CHECK(svg_number_attribute((svg_string_t){rows[i].text, strlen(rows[i].text)}, &v) ==
              rows[i].good);
        CHECK(v == rows[i].value);
    }
}
static void measures(void)
{
    number_attributes();
    curve_lengths();
    path_ends();
    measure_limits();
    stroke_grids();
    stroke_edges();
    stroke_periods();
    stroke_refusals();
}
