// What is drawn of a dash under pathLength, and what isPointInStroke says of
// the same points, for every case of tools/svg_captures/svg_dash_draw.html.
// A row of the capture holds Chrome 159's picture, Chrome's answers and the
// case's own markup, which is drawn and asked about here.
#define DASH_DRAW_WIDTH 120
static const int kDashDrawRows[] = {10, 20, 30};
// More dashes than a geometry holds: no stroke at all, in the picture and in
// the answer, where Chrome shades them by how much of a pixel they cover.
static const char *const kDashDrawOver[] = {
    "pl.1e5",       "pl.1e7",       "manydots.2000", "many.5000", "manydots.5000", "many.1e4",
    "manydots.1e4", "manylong.1e4", "many.5e4",      "manydots.5e4", "manylong.5e4"};
// A zero-length subpath beside longer ones: its dot is drawn, as Firefox does
// and as Chrome does without dashes, over the pixels 15 to 24.
static const char *const kDashDrawDots[] = {"dotmix", "dotmix.plain"};
// A shape under a transform: the scale its points are asked through.
static const struct {
    const char *name;
    double x, y;
} kDashDrawScaled[] = {{"scaled", 2, 2}, {"skewed", 2, 1}, {"tiny.scaled", 4, 4}};

static void dash_draw_cases(void)
{
    char *capture = geometry_file("svg_dash_draw_headless159.txt");
    unsigned rows = 0, over = 0, wrong = 0, asked = 0;
    for (char *line = strtok(capture, "\n"); line; line = strtok(NULL, "\n")) {
        char *name = line, *chrome[7];
        for (int i = 0; i < 7; ++i) {
            chrome[i] = strchr(i ? chrome[i - 1] : name, '|');
            assert(chrome[i]);
            *chrome[i]++ = 0;
        }
        bool none = false;
        for (size_t i = 0; i < sizeof(kDashDrawOver) / sizeof(kDashDrawOver[0]); ++i)
            none = none || !strcmp(name, kDashDrawOver[i]);
        for (size_t i = 0; i < sizeof(kDashDrawDots) / sizeof(kDashDrawDots[0]); ++i)
            if (!strcmp(name, kDashDrawDots[i])) {
                // The middle row is the one the dot is centred on.
                assert(chrome[1][15] == '.' && chrome[4][15] == '.');
                memset(chrome[1] + 15, '#', 10);
                memset(chrome[4] + 15, '#', 10);
            }
        double sx = 1, sy = 1;
        for (size_t i = 0; i < sizeof(kDashDrawScaled) / sizeof(kDashDrawScaled[0]); ++i)
            if (!strcmp(name, kDashDrawScaled[i].name))
                sx = kDashDrawScaled[i].x, sy = kDashDrawScaled[i].y;
        char html[1024];
        snprintf(html, sizeof(html), "<!doctype html><svg id=art width=120 height=40 viewBox='0 0 120 40'>%s</svg>",
                 chrome[6]);
        GeometryRead r = {.f = fixture_make(html), .backend = os64_freetype_geometry_v1()};
        r.tables.cap = r.scratch.cap = 64 << 20;
        r.m = yonder_svg_measures_create(&(os64_geometry_memory_t){&r.tables, svg_alloc_test, svg_free_test});
        assert(r.m);
        SvgLedger l = {.cap = 32u << 20};
        yonder_svg_pixels_t p;
        svg_status_t status = draw_fixture(&r.f, &l, &p, r.f.box->rect);
        if (status != SVG_OK) {
            fprintf(stderr, "dash draw %s: status %d\n", name, status);
            ++wrong;
        }
        unsigned picture = 0, answer = 0, apart = 0, ink = 0;
        for (int row = 0; status == SVG_OK && row < 3; ++row)
            for (int x = 0; x < DASH_DRAW_WIDTH; ++x) {
                int y = kDashDrawRows[row];
                uint32_t alpha = pixel(&p, x, y) >> 24;
                char drawn = alpha >= 192 ? '#' : alpha <= 63 ? '.' : '?';
                ink += drawn != '.';
                picture += !none && chrome[row][x] != '?' && drawn != '?' && drawn != chrome[row][x];
                char in = geometry_hit(&r, "t", (x + .5) / sx, (y + .5) / sy) ? '#' : '.';
                // A pixel an edge halves is the grids' to judge.
                answer += !none && chrome[row][x] != '?' && in != chrome[3 + row][x];
                apart += drawn != '?' && drawn != in;
                ++asked;
            }
        if (picture || answer || apart || (none && ink)) {
            fprintf(stderr, "dash draw %s: %u of the picture, %u of the answers, %u between the two, ink %u\n", name,
                    picture, answer, apart, ink);
            ++wrong;
        }
        ++rows, over += none;
        if (status == SVG_OK)
            pixels_free(&l, &p);
        geometry_close(&r);
    }
    free(capture);
    assert(!wrong && rows == 101 && over == sizeof(kDashDrawOver) / sizeof(kDashDrawOver[0]));
    printf("SVG dashes under pathLength: %u captured cases, %u points asked and drawn alike, %u past the limit\n", rows,
           asked, over);
}
