// getTotalLength, getPointAtLength and isPointInStroke on a laid out page
// (svg.h § yonder_svg_geometry). The markup is each capture page's own, read
// from tools/svg_captures, and the expected answer Chrome 159's in the file
// beside it; a row answered otherwise is named here with its answer.
typedef struct {
    Fixture f;
    SvgLedger tables, scratch;
    yonder_svg_measures_t *m;
    const os64_geometry_backend_t *backend;
} GeometryRead;
static char *geometry_file(const char *name)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", SVG_CAPTURES, name);
    FILE *in = fopen(path, "rb");
    assert(in);
    fseek(in, 0, SEEK_END);
    long size = ftell(in);
    rewind(in);
    char *s = malloc((size_t)size + 1);
    assert(s && fread(s, 1, (size_t)size, in) == (size_t)size);
    s[size] = 0;
    fclose(in);
    return s;
}
static void geometry_open(GeometryRead *r, const char *body)
{
    size_t n = strlen(body) + 256;
    char *html = malloc(n);
    snprintf(html, n, "%s<svg id=art width=1 height=1></svg>", body);
    *r = (GeometryRead){.f = fixture_make(html), .backend = os64_freetype_geometry_v1()};
    free(html);
    r->tables.cap = r->scratch.cap = 64 << 20;
    r->m = yonder_svg_measures_create(&(os64_geometry_memory_t){&r->tables, svg_alloc_test, svg_free_test});
    assert(r->m);
}
static void geometry_close(GeometryRead *r)
{
    yonder_svg_measures_free(r->m);
    assert(!r->tables.live && !r->scratch.live);
    fixture_free(&r->f);
}
static svg_status_t geometry_ask(GeometryRead *r, const char *id, yonder_svg_geometry_ask_t ask, double x, double y,
                                 yonder_svg_geometry_t *out)
{
    const os64_html_node_t *node = named(r->f.doc->document, id);
    assert(node);
    os64_geometry_memory_t scratch = {&r->scratch, svg_alloc_test, svg_free_test};
    yonder_svg_geometry_query_t q = {ask, x, y};
    svg_status_t status = yonder_svg_geometry(r->m, r->f.doc, r->f.cascade, r->f.tree, (uint32_t)r->f.env.zoom, node,
                                              &scratch, r->backend, NULL, NULL, &q, out);
    assert(!r->scratch.live);
    return status;
}
static double geometry_length(GeometryRead *r, const char *id)
{
    yonder_svg_geometry_t g;
    assert(geometry_ask(r, id, YONDER_SVG_LENGTH, 0, 0, &g) == SVG_OK);
    return g.length;
}
// As the binding answers it: a refusal is outside.
static bool geometry_hit(GeometryRead *r, const char *id, double x, double y)
{
    yonder_svg_geometry_t g;
    return geometry_ask(r, id, YONDER_SVG_IN_STROKE, x, y, &g) == SVG_OK && g.inside;
}
static bool geometry_fill(GeometryRead *r, const char *id, double x, double y)
{
    os64_geometry_memory_t scratch = {&r->scratch, svg_alloc_test, svg_free_test};
    bool inside = true;
    svg_status_t status = yonder_svg_contains(r->f.doc, r->f.cascade, r->f.tree, named(r->f.doc->document, id),
                                              (uint32_t)r->f.env.zoom, &scratch, NULL, NULL, x, y, &inside);
    assert(status == SVG_OK && !r->scratch.live);
    return inside;
}
// How far from (x, y) the stroke reaches along (dx, dy), as the pages find
// it: -1 for a point outside, 65 past 64.
static double geometry_edge(GeometryRead *r, const char *id, double x, double y, double dx, double dy)
{
    if (!geometry_hit(r, id, x, y))
        return -1;
    double in = 0, out = 64;
    if (geometry_hit(r, id, x + dx * out, y + dy * out))
        return 65;
    for (int i = 0; i < 40; ++i) {
        double mid = (in + out) / 2;
        if (geometry_hit(r, id, x + dx * mid, y + dy * mid))
            in = mid;
        else
            out = mid;
    }
    return in;
}
static double geometry_edge_read(const char **s)
{
    while (**s == ' ')
        ++*s;
    if (!strncmp(*s, "out", 3)) {
        *s += 3;
        return -1;
    }
    if (!strncmp(*s, ">64", 3)) {
        *s += 3;
        return 65;
    }
    char *end;
    double v = strtod(*s, &end);
    assert(end != *s);
    *s = end;
    return v;
}
// The value of `key` in a capture of `key|value` lines, NULL for none.
static const char *geometry_row(const char *capture, const char *key)
{
    size_t n = strlen(key);
    for (const char *line = capture; line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
        if (!strncmp(line, key, n) && line[n] == '|')
            return line + n + 1;
    return NULL;
}
static bool geometry_says(const char *value, const char *want)
{
    size_t n = strlen(want);
    return value && !strncmp(value, want, n) && (value[n] == '\n' || value[n] == '|' || !value[n]);
}

// Every state a length, a point and a stroke are asked in.
static unsigned geometry_state_cases(void)
{
    char *page = geometry_file("svg_measure_states.html"), *want = geometry_file("svg_measure_states_headless159.txt");
    *strstr(page, "<script>") = 0;
    GeometryRead r;
    geometry_open(&r, page);
    static const char *const ids[] = {"vis", "gdn",  "dfp", "syp", "cpp", "hp",   "pp", "pdn", "gdnr", "dfr",
                                      "syr", "cpr2", "hr",  "hpct", "pr", "pc", "pr2", "r0",  "pe",   "pm"};
    static const double at[] = {0, 10, 25};
    static const double points[][2] = {{15, 20}, {15, 0}, {0, 0}, {30, 2}};
    unsigned rows = 0, wrong = 0;
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i) {
        char key[32], got[256] = "";
        snprintf(key, sizeof(key), "len.%s", ids[i]);
        snprintf(got, sizeof(got), "%.10g", geometry_length(&r, ids[i]));
        if (!geometry_says(geometry_row(want, key), got))
            fprintf(stderr, "%s: %s\n", key, got), ++wrong;
        size_t n = 0;
        for (size_t k = 0; k < 3; ++k) {
            yonder_svg_geometry_t g;
            assert(geometry_ask(&r, ids[i], YONDER_SVG_POINT_AT, at[k], 0, &g) == SVG_OK);
            n += (size_t)(g.empty ? snprintf(got + n, sizeof(got) - n, "%sT:InvalidStateError", k ? " " : "")
                                  : snprintf(got + n, sizeof(got) - n, "%s%.10g,%.10g", k ? " " : "",
                                             round(g.point[0] * 1e4) / 1e4, round(g.point[1] * 1e4) / 1e4));
        }
        snprintf(key, sizeof(key), "at.%s", ids[i]);
        if (!geometry_says(geometry_row(want, key), got))
            fprintf(stderr, "%s: %s\n", key, got), ++wrong;
        n = 0;
        for (size_t k = 0; k < 4; ++k)
            n += (size_t)snprintf(got + n, sizeof(got) - n, "%s%s", k ? " " : "",
                                  geometry_hit(&r, ids[i], points[k][0], points[k][1]) ? "true" : "false");
        snprintf(key, sizeof(key), "stroke.%s", ids[i]);
        if (!geometry_says(geometry_row(want, key), got))
            fprintf(stderr, "%s: %s\n", key, got), ++wrong;
        rows += 3;
    }
    assert(!wrong);
    geometry_close(&r);
    free(page);
    free(want);
    return rows;
}
// A non-scaling stroke, by the edges found from a point on its line.
static unsigned geometry_unscaled_cases(void)
{
    char *page = geometry_file("svg_unscaled_stroke.html"),
         *want = geometry_file("svg_unscaled_stroke_headless159.txt");
    *strstr(page, "<script>") = 0;
    GeometryRead r;
    geometry_open(&r, page);
    static const struct {
        const char *id;
        double x, y;
    } rows[] = {{"plain", 50, 30},  {"html2", 50, 30},  {"htmlscale", 50, 30}, {"htmlzoom", 50, 30}, {"svgcss", 50, 30},
                {"viewbox", 25, 15}, {"aniso", 25, 30}, {"anisov", 25, 30},    {"rot", 50, 30},      {"skew", 50, 30},
                {"zero", 50, 30},   {"flat", 50, 30},   {"nested", 12, 7},     {"defs", 50, 30},     {"gnone", 50, 30}};
    static const double way[][2] = {{0, -1}, {0, 1}, {1, 0}};
    unsigned wrong = 0, count = 0;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        const char *row = geometry_row(want, rows[i].id);
        assert(row);
        for (size_t k = 0; k < 3; ++k, ++count) {
            double expect = geometry_edge_read(&row);
            double got = geometry_edge(&r, rows[i].id, rows[i].x, rows[i].y, way[k][0], way[k][1]);
            if (!near(got, expect, 0.002))
                fprintf(stderr, "unscaled %s way %zu: %.4f, want %.4f\n", rows[i].id, k, got, expect), ++wrong;
        }
    }
    static const char *const dashed[] = {"nsdash", "nsdashpl"};
    for (size_t i = 0; i < 2; ++i, ++count) {
        char got[41] = "";
        for (int x = 0; x < 40; ++x)
            got[x] = geometry_hit(&r, dashed[i], x + .5, 10.1) ? '#' : '.';
        if (!geometry_says(geometry_row(want, dashed[i]), got))
            fprintf(stderr, "unscaled %s: %s\n", dashed[i], got), ++wrong;
    }
    assert(!wrong);
    geometry_close(&r);
    free(page);
    free(want);
    return count;
}
// Which containers' own transforms a non-scaling stroke counts: each row the
// markup svg_unscaled_chain.html's script builds for it.
static unsigned geometry_chain_cases(void)
{
#define NSE(id) "<path id=" id " d='M1 5 h6' stroke-width=12 vector-effect=non-scaling-stroke />"
#define UNDER(open, close) open "<g transform='scale(5)'>" NSE("t") "</g>" close
#define UNDER_OWN(open, close)                                                                    \
    open "<g transform='scale(5)'><path id=t d='M1 5 h6' stroke-width=12 transform='scale(3)' "    \
         "vector-effect=non-scaling-stroke /></g>" close
    static const struct {
        const char *key, *body;
        double other; // where not Chrome's (DEBTS.md), its answer here
    } rows[] = {
        {"nse.chain",
         "<g transform='scale(3)'><svg x=10 y=10 width=100 height=100 viewBox='0 0 25 25'>" NSE("t") "</svg></g>", 0},
        {"g.in.defs", UNDER("<defs>", "</defs>"), 0},
        {"g.in.defs own", UNDER_OWN("<defs>", "</defs>"), 0},
        {"g.in.defs.scaled", UNDER("<defs transform='scale(2)'>", "</defs>"), 0},
        {"g.in.defs.scaled own", UNDER_OWN("<defs transform='scale(2)'>", "</defs>"), 0},
        {"g.in.gnone", UNDER("<g style='display:none' transform='scale(2)'>", "</g>"), 0},
        {"g.in.gnone own", UNDER_OWN("<g style='display:none' transform='scale(2)'>", "</g>"), 0},
        {"g.in.symbol", UNDER("<symbol viewBox='0 0 10 10'>", "</symbol>"), 0},
        {"g.in.clip", UNDER("<clipPath transform='scale(2)'>", "</clipPath>"), 0},
        {"g.in.mask", UNDER("<mask>", "</mask>"), 0},
        {"g.in.marker", UNDER("<marker viewBox='0 0 10 10'>", "</marker>"), 0.6},
        {"g.in.pattern", UNDER("<pattern patternTransform='scale(2)' viewBox='0 0 10 10'>", "</pattern>"), 0},
        {"svgnone.in", "<svg style='display:none' viewBox='0 0 10 10' width=50 height=50>" NSE("t") "</svg>", 0},
        {"gvis", UNDER("<g visibility=hidden transform='scale(2)'>", "</g>"), 0},
        {"defs.in.g", "<g transform='scale(2)'><defs>" NSE("t") "</defs></g>", 0},
        {"gnone.in.g", "<g transform='scale(2)'><g style='display:none'>" NSE("t") "</g></g>", 0},
        {"defs.in.svg", "<svg width=100 height=100 viewBox='0 0 25 25'><defs>" NSE("t") "</defs></svg>", 0},
        {"a", UNDER("<a transform='scale(2)'>", "</a>"), 0},
    };
#undef NSE
#undef UNDER
#undef UNDER_OWN
    char *want = geometry_file("svg_unscaled_chain_headless159.txt");
    unsigned wrong = 0;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        char body[1024], key[32];
        snprintf(body, sizeof(body), "<!doctype html><body><svg width=400 height=300 viewBox='0 0 200 150'>%s</svg>",
                 rows[i].body);
        snprintf(key, sizeof(key), "%s", rows[i].key);
        char *own = strstr(key, " own");
        if (own)
            *own = 0;
        const char *row = geometry_row(want, key);
        assert(row);
        if (own)
            row = strstr(row, " own ") + 5;
        double expect = geometry_edge_read(&row);
        if (rows[i].other) {
            assert(!near(rows[i].other, expect, 1e-3));
            expect = rows[i].other;
        }
        GeometryRead r;
        geometry_open(&r, body);
        double got = geometry_edge(&r, "t", 3, 5, 0, 1);
        if (!near(got, expect, 0.001))
            fprintf(stderr, "chain %s: %.4f, want %.4f\n", rows[i].key, got, expect), ++wrong;
        geometry_close(&r);
    }
    assert(!wrong);
    free(want);
    return (unsigned)(sizeof(rows) / sizeof(rows[0]));
}
// Percentages where an svg has no box, and a stroke's style: the markup is
// read out of svg_no_box.html's script.
static unsigned geometry_no_box_cases(void)
{
    char *page = geometry_file("svg_no_box.html"), *want = geometry_file("svg_no_box_headless159.txt");
    static const char rect[] = "<rect id=\"t\" width=\"10%\" height=\"10%\"/>";
    char body[2048];
    unsigned rows = 0, wrong = 0;
    for (const char *at = strstr(page, "var S={"); (at = strchr(at, '\n')) != NULL && at[1] == ' ';) {
        ++at;
        char name[32], key[48], got[64];
        assert(sscanf(at, " %31[a-zA-Z0-9]:'", name) == 1);
        const char *s = strchr(at, '\'') + 1;
        size_t n = (size_t)snprintf(body, sizeof(body), "<!doctype html><body><div id=host>");
        for (;; ++s) {
            if (!strncmp(s, "'+R+'", 5)) {
                n += (size_t)snprintf(body + n, sizeof(body) - n, "%s", rect);
                s += 4;
            } else if (*s == '\'') {
                break;
            } else {
                body[n++] = *s;
            }
        }
        body[n] = 0;
        GeometryRead r;
        geometry_open(&r, body);
        // A fill is asked where an svg above is display: none (`abs`,
        // DEBTS.md), and a stroke as other browsers ask it.
        bool abs = !strcmp(name, "abs");
        bool a = geometry_fill(&r, "t", 1, 1), b = geometry_fill(&r, "t", 5, 2), c = geometry_fill(&r, "t", 9, 4.5);
        assert(!abs || (a && b && c));
        snprintf(got, sizeof(got), "%.10g|%d%d%d|%d", geometry_length(&r, "t"), a && !abs, b && !abs, c && !abs,
                 geometry_hit(&r, "t", 0, 0));
        snprintf(key, sizeof(key), "box.%s", name);
        if (!geometry_says(geometry_row(want, key), got))
            fprintf(stderr, "%s: %s\n", key, got), ++wrong;
        geometry_close(&r);
        ++rows;
    }
    assert(rows == 22);
    static const char *const lengths[] = {"10",  "0",  "-10",  "abc", "10px", "",
                                          " 10 ", "1e1", "1e40", "0.5", "50%"};
    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i, ++rows) {
        snprintf(body, sizeof(body),
                 "<!doctype html><body><svg width=200 height=50><path id=t d='M0 20h100' stroke=black "
                 "stroke-width=10 stroke-dasharray='1 1' pathLength='%s'/></svg>",
                 lengths[i]);
        GeometryRead r;
        geometry_open(&r, body);
        char key[32], got[51] = "";
        for (int k = 0; k < 50; ++k)
            got[k] = geometry_hit(&r, "t", 1 + 2 * k + .25, 20) ? '#' : '.';
        snprintf(key, sizeof(key), "pl.%s", lengths[i]);
        const char *row = geometry_row(want, key);
        assert(row);
        if (!geometry_says(strchr(row, '|') + 1, got))
            fprintf(stderr, "%s: %s\n", key, got), ++wrong;
        geometry_close(&r);
    }
    // The offset is scaled with the dashes: half a dash of ten, then a gap.
    GeometryRead offset;
    geometry_open(&offset, "<!doctype html><body><svg width=200 height=50><path id=t d='M0 20h100' stroke-width=10 "
                           "stroke-dasharray='1 1' stroke-dashoffset='0.5' pathLength=10 /></svg>");
    assert(geometry_hit(&offset, "t", 4.5, 20) && !geometry_hit(&offset, "t", 5.5, 20) &&
           !geometry_hit(&offset, "t", 14.5, 20) && geometry_hit(&offset, "t", 15.5, 20));
    geometry_close(&offset);
    static const char *const effects[] = {"non-scaling-stroke", "non-scaling-size", "non-rotation", "fixed-position",
                                          "none"};
    for (size_t i = 0; i < sizeof(effects) / sizeof(effects[0]); ++i, ++rows) {
        snprintf(body, sizeof(body),
                 "<!doctype html><body><svg width=200 height=50 viewBox='0 0 400 100'><path id=t d='M0 20h100' "
                 "stroke-width=10 vector-effect=%s /></svg>",
                 effects[i]);
        GeometryRead r;
        geometry_open(&r, body);
        char key[64], got[8];
        snprintf(key, sizeof(key), "ve.%s", effects[i]);
        snprintf(got, sizeof(got), "%d%d%d%d", geometry_hit(&r, "t", 50, 24), geometry_hit(&r, "t", 50, 26),
                 geometry_hit(&r, "t", 50, 29), geometry_hit(&r, "t", 50, 31));
        if (!geometry_says(geometry_row(want, key), got))
            fprintf(stderr, "%s: %s\n", key, got), ++wrong;
        geometry_close(&r);
    }
    // `none`: the element's stroke is refused here (DEBTS.md), so no point
    // is in it. `corner`: the join's corner differs alone.
    static const struct {
        const char *key, *style;
        bool none, corner;
    } styles[] = {{"w", "stroke-width:-3", false, false},
                  {"wp", "stroke-width:10%", false, false},
                  {"wem", "stroke-width:1em;font-size:8px", true, false},
                  {"wcalc", "stroke-width:calc(2px + 4px)", true, false},
                  {"dp", "stroke-dasharray:10%;stroke-width:10", false, false},
                  {"d00", "stroke-dasharray:0 0;stroke-width:10", false, false},
                  {"d00r", "stroke-dasharray:0 0;stroke-width:10;stroke-linecap:round", false, false},
                  {"dneg", "stroke-dasharray:-5 5;stroke-width:10", false, false},
                  {"arcs", "stroke-linejoin:arcs;stroke-width:10", true, false},
                  {"mclip", "stroke-linejoin:miter-clip;stroke-width:10", false, false},
                  {"ml", "stroke-miterlimit:0.5;stroke-width:10", false, true}};
    static const double up[] = {1, 2, 3, 4, 5, 6, 8, 11, 13, 15};
    for (size_t i = 0; i < sizeof(styles) / sizeof(styles[0]); ++i, ++rows) {
        snprintf(body, sizeof(body),
                 "<!doctype html><body><svg width=200 height=50 viewBox='0 0 400 100'><path id=t "
                 "d='M0 20h100v60' style='%s'/></svg>",
                 styles[i].style);
        GeometryRead r;
        geometry_open(&r, body);
        char key[16], got[64] = "";
        size_t n = 0;
        for (double x = 1; x < 112; x += 3)
            got[n++] = geometry_hit(&r, "t", x + .25, 20) ? '#' : '.';
        got[n++] = '|';
        for (size_t k = 0; k < sizeof(up) / sizeof(up[0]); ++k)
            got[n++] = geometry_hit(&r, "t", 50, 20 - up[k]) ? '1' : '0';
        got[n++] = '|';
        got[n++] = geometry_hit(&r, "t", 104, 16) ? '1' : '0';
        snprintf(key, sizeof(key), "st.%s", styles[i].key);
        const char *row = geometry_row(want, key);
        assert(row);
        char expect[64];
        snprintf(expect, sizeof(expect), "%.*s", (int)n, row);
        for (size_t k = 0; styles[i].none && k < n; ++k)
            expect[k] = expect[k] == '#' ? '.' : expect[k] == '1' ? '0' : expect[k];
        if (styles[i].corner)
            expect[n - 1] ^= 1;
        if (strcmp(got, expect))
            fprintf(stderr, "%s: %s, want %s\n", key, got, expect), ++wrong;
        geometry_close(&r);
    }
    assert(!wrong);
    free(page);
    free(want);
    return rows;
}

// What is kept, and when it is made again: `paths` counts paths read and
// `outlines` strokes outlined.
static void geometry_kept_cases(void)
{
    GeometryRead r;
    geometry_open(&r, "<!doctype html><style>#c{stroke-width:4px}</style><body><svg width=200 height=100>"
                      "<path id=a d='M0 0h100' stroke-width=4 stroke-dasharray='10 10'/>"
                      "<path id=b d='M0 0h50' stroke-width=4 />"
                      "<rect id=c width=30 height=40 /><polyline id=p points='0,0 10,0' />"
                      "<polyline id=q points='0,0 20,0' /><path id=e /></svg>");
    os64_html_document_t *doc = r.f.doc;
    os64_html_node_t *a = named(doc->document, "a"), *c = named(doc->document, "c"), *b = named(doc->document, "b");
    yonder_svg_measures_stats_t s;
#define MADE(p, o) (s = yonder_svg_measures_stats(r.m), s.paths == (p) && s.outlines == (o))
    // A length and points along share one path, a hit adds its outline, and
    // more hits add nothing.
    assert(geometry_length(&r, "a") == 100 && MADE(1, 0));
    yonder_svg_geometry_t g;
    for (int i = 0; i < 20; ++i)
        assert(geometry_ask(&r, "a", YONDER_SVG_POINT_AT, i, 0, &g) == SVG_OK && near(g.point[0], i, 1e-9) &&
               g.length == 100);
    assert(MADE(1, 0));
    for (int i = 0; i < 100; ++i)
        assert(geometry_hit(&r, "a", i + .5, 1) == (i / 10 % 2 == 0));
    assert(MADE(1, 1) && s.kept_bytes && s.kept_bytes <= r.tables.live);
    size_t calls = r.tables.calls;
    assert(geometry_hit(&r, "a", 5, 1) && !geometry_hit(&r, "a", 15, 1) && r.tables.calls == calls);
    // An attribute written: the next read is the new one's. One of another
    // element's leaves what is kept.
    assert(os64_html_set_attr(doc, a, "d", "M0 0h200", strlen("M0 0h200")) == OS64_HTML_OK);
    assert(geometry_length(&r, "a") == 200 && MADE(2, 1));
    assert(os64_html_set_attr(doc, b, "d", "M0 0h51", strlen("M0 0h51")) == OS64_HTML_OK);
    assert(geometry_length(&r, "a") == 200 && MADE(2, 1));
    // pathLength is read at each read: the dashes, and so the outline, move
    // and the path does not.
    layout_fixture(&r.f, 256, 1000, true);
    assert(geometry_hit(&r, "a", 5, 1) && !geometry_hit(&r, "a", 15, 1) && MADE(2, 2));
    assert(os64_html_set_attr(doc, a, "pathLength", "100", strlen("100")) == OS64_HTML_OK);
    assert(geometry_hit(&r, "a", 15, 1) && !geometry_hit(&r, "a", 25, 1) && MADE(2, 3));
    // Two shapes with the same numbers and other points.
    assert(geometry_length(&r, "p") == 10 && geometry_length(&r, "q") == 20 && geometry_length(&r, "p") == 10 &&
           MADE(5, 3));
    // Every value the cascade gives a shape is compared, the document's
    // version standing still: another sheet widens the stroke and the rect.
    assert(geometry_length(&r, "c") == 140 && geometry_hit(&r, "c", -1.5, 5) && !geometry_hit(&r, "c", -4, 5) &&
           MADE(6, 4));
    uint64_t version = os64_html_version(doc);
    static const char wider[] = "#c{stroke-width:10px;width:35px}";
    garb_free(&r.f.sheets[0]);
    assert(garb_parse_sheet_text(wider, sizeof(wider) - 1, &r.f.sheets[0]) == GARB_OK);
    layout_fixture(&r.f, 256, 1000, true);
    assert(os64_html_version(doc) == version);
    assert(geometry_hit(&r, "c", -4, 5) && geometry_length(&r, "c") == 150 && MADE(7, 5));
    assert(geometry_hit(&r, "c", -4.5, -4.5));
    static const char round[] = "#c{stroke-width:10px;width:35px;stroke-linejoin:round}";
    garb_free(&r.f.sheets[0]);
    assert(garb_parse_sheet_text(round, sizeof(round) - 1, &r.f.sheets[0]) == GARB_OK);
    layout_fixture(&r.f, 256, 1000, true);
    assert(!geometry_hit(&r, "c", -4.5, -4.5) && MADE(7, 6));
    // A path with no `d` after one: nothing of the other is left.
    assert(geometry_length(&r, "a") == 200 && geometry_length(&r, "e") == 0);
    assert(geometry_ask(&r, "e", YONDER_SVG_POINT_AT, 0, 0, &g) == SVG_OK && g.empty);
    // An element freed and another made where it was: the document's version
    // stands still, and the answer is the new one's.
    int64_t why;
    os64_html_node_t *one = os64_html_create_element(doc, OS64_HTML_NS_SVG, "path", &why);
    assert(one && os64_html_set_attr(doc, one, "d", "M0 0h7", 6) == OS64_HTML_OK);
    os64_geometry_memory_t scratch = {&r.scratch, svg_alloc_test, svg_free_test};
    yonder_svg_geometry_query_t length = {YONDER_SVG_LENGTH, 0, 0};
    // A detached path answers with no cascade and no tree; a detached shape
    // is refused, and a detached path's stroke.
    assert(yonder_svg_geometry(r.m, doc, NULL, NULL, 0, one, NULL, NULL, NULL, NULL, &length, &g) == SVG_OK &&
           g.length == 7);
    yonder_svg_geometry_query_t hit = {YONDER_SVG_IN_STROKE, 3, 0};
    assert(yonder_svg_geometry(r.m, doc, r.f.cascade, r.f.tree, 1000, one, &scratch, r.backend, NULL, NULL, &hit,
                               &g) == SVG_UNSUPPORTED &&
           !g.inside);
    os64_html_node_t *shape = os64_html_create_element(doc, OS64_HTML_NS_SVG, "circle", &why);
    assert(shape && yonder_svg_geometry(r.m, doc, r.f.cascade, r.f.tree, 1000, shape, &scratch, r.backend, NULL,
                                        NULL, &length, &g) == SVG_UNSUPPORTED);
    assert(yonder_svg_geometry(r.m, doc, NULL, NULL, 0, c, NULL, NULL, NULL, NULL, &length, &g) == SVG_BAD_ARGUMENT);
    // A trim frees it, and the next read makes it again.
    assert(geometry_hit(&r, "b", 5, 1));
    yonder_svg_measures_trim(r.m);
    s = yonder_svg_measures_stats(r.m);
    uint64_t paths = s.paths;
    assert(!s.kept_bytes && geometry_hit(&r, "b", 5, 1));
    s = yonder_svg_measures_stats(r.m);
    assert(s.paths == paths + 1 && s.kept_bytes);
#undef MADE
    geometry_close(&r);
}
// A ledger that asks for a trim while an answer is being made, as the page's
// does when it is short: what the answer is made in stays.
typedef struct {
    SvgLedger ledger;
    yonder_svg_measures_t *m;
} TrimmingLedger;
static os64_geometry_status_t geometry_trimming_alloc(void *ctx, size_t bytes, void **out)
{
    TrimmingLedger *l = ctx;
    if (l->m)
        yonder_svg_measures_trim(l->m);
    return svg_alloc_test(&l->ledger, bytes, out);
}
static void geometry_trimming_free(void *ctx, void *p, size_t bytes)
{
    svg_free_test(&((TrimmingLedger *)ctx)->ledger, p, bytes);
}
static unsigned s_geometry_cancel;
static bool geometry_cancelled(void *ctx)
{
    (void)ctx;
    return s_geometry_cancel && --s_geometry_cancel == 0;
}
static void geometry_refusal_cases(void)
{
    GeometryRead r;
    geometry_open(&r, "<!doctype html><body><svg width=200 height=100 viewBox='0 0 100 50'>"
                      "<path id=a d='M0 0C10 40 50 40 60 0' stroke-width=4 stroke-dasharray='5 3' pathLength=40 "
                      "vector-effect=non-scaling-stroke />"
                      "<polygon id=s points='0,0 30,0 15,25' stroke-width=4 /></svg>");
    TrimmingLedger trimming = {.ledger = {.cap = 64 << 20}};
    trimming.m = NULL;
    yonder_svg_measures_t *m = yonder_svg_measures_create(
        &(os64_geometry_memory_t){&trimming, geometry_trimming_alloc, geometry_trimming_free});
    assert(m);
    trimming.m = m;
    yonder_svg_measures_t *plain = r.m;
    r.m = m;
    assert(geometry_hit(&r, "a", .5, 1) && geometry_length(&r, "s") > 80);
    yonder_svg_measures_free(m);
    assert(!trimming.ledger.live);
    r.m = plain;
    // Every allocation refused in turn, and the polls cancelled: an answer
    // is refused whole, nothing is left behind, and the next is right.
    static const char *const ids[] = {"a", "s"};
    unsigned cuts = 0, cancels = 0;
    for (size_t i = 0; i < 2; ++i)
        for (int ask = YONDER_SVG_LENGTH; ask <= YONDER_SVG_IN_STROKE; ++ask) {
            yonder_svg_geometry_t right, g;
            assert(geometry_ask(&r, ids[i], (yonder_svg_geometry_ask_t)ask, .5, 1, &right) == SVG_OK);
            for (int which = 0; which < 3; ++which)
                // A poll is asked for each piece of work, far more often than
                // memory: every early one, then one in eight of what is left.
                for (size_t fail = 1;; fail += which == 2 ? 1 + fail / 8 : 1) {
                    yonder_svg_measures_trim(r.m);
                    SvgLedger *l = which ? &r.scratch : &r.tables;
                    size_t before = l->calls;
                    svg_status_t status;
                    bool reached;
                    if (which == 2) {
                        s_geometry_cancel = (unsigned)fail;
                        os64_geometry_memory_t scratch = {&r.scratch, svg_alloc_test, svg_free_test};
                        yonder_svg_geometry_query_t q = {(yonder_svg_geometry_ask_t)ask, .5, 1};
                        status = yonder_svg_geometry(r.m, r.f.doc, r.f.cascade, r.f.tree, 1000,
                                                     named(r.f.doc->document, ids[i]), &scratch, r.backend,
                                                     geometry_cancelled, NULL, &q, &g);
                        reached = !s_geometry_cancel;
                        s_geometry_cancel = 0;
                        cancels += reached;
                        assert(!reached || status == SVG_CANCELLED);
                    } else {
                        l->fail = before + fail;
                        l->admission = fail % 2;
                        status = geometry_ask(&r, ids[i], (yonder_svg_geometry_ask_t)ask, .5, 1, &g);
                        reached = l->calls >= l->fail;
                        l->fail = 0;
                        cuts += reached;
                        assert(!reached || status == (l->admission ? SVG_LIMIT : SVG_NO_MEMORY));
                    }
                    assert(!r.scratch.live);
                    if (reached) {
                        yonder_svg_measures_stats_t s = yonder_svg_measures_stats(r.m);
                        assert(!s.kept_bytes && !g.length && !g.inside && !g.point[0]);
                        continue;
                    }
                    assert(status == SVG_OK && g.length == right.length && g.inside == right.inside &&
                           g.point[0] == right.point[0] && g.point[1] == right.point[1]);
                    break;
                }
        }
    // A backend with no way to hand its outline out answers no stroke, and
    // every length.
    os64_geometry_backend_t shorter = *r.backend;
    shorter.struct_size = offsetof(os64_geometry_backend_t, outline_commands);
    r.backend = &shorter;
    yonder_svg_geometry_t g;
    assert(geometry_ask(&r, "a", YONDER_SVG_IN_STROKE, .5, 1, &g) == SVG_UNSUPPORTED && !g.inside);
    assert(geometry_length(&r, "s") > 80);
    geometry_close(&r);
    printf("SVG path measures: %u allocation cuts, %u cancellation cuts, a trim inside an answer pass\n", cuts,
           cancels);
}
static void geometry_cases(void)
{
    unsigned rows = geometry_state_cases() + geometry_unscaled_cases() + geometry_chain_cases() +
                    geometry_no_box_cases();
    geometry_kept_cases();
    geometry_refusal_cases();
    printf("SVG lengths, points along and stroke hits: %u captured rows pass\n", rows);
}
