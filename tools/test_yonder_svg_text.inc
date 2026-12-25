// SVG text: real DejaVu faces through the production FreeType port, laid
// out by svg.c, drawn by libsvg and read back as pixels.
static os64_text_context_t *s_svg_text;
static const char *const kTextFiles[] = {"DejaVuSans.ttf",          "DejaVuSans-Bold.ttf",
                                         "DejaVuSerif.ttf",         "DejaVuSansMono.ttf",
                                         "DejaVuSerif-Bold.ttf",    "DejaVuSansMono-Bold.ttf"};
#define TEXT_FILES (sizeof(kTextFiles) / sizeof(kTextFiles[0]))
static os64_text_font_t *s_text_faces[TEXT_FILES];
static struct {
    size_t calls, last_file;
    uint32_t px;
    os64_font_hint_t hint;
    bool refuse;
} s_text_asks;
static uint8_t *text_read_fixture(const char *name, size_t *length)
{
    char path[1024];
    const char *here = __FILE__, *slash = strrchr(here, '/');
    assert(slash);
    snprintf(path, sizeof(path), "%.*s/../userland/libfreetype/fixtures/%s", (int)(slash - here),
             here, name);
    FILE *f = fopen(path, "rb");
    assert(f);
    assert(!fseek(f, 0, SEEK_END));
    long n = ftell(f);
    assert(n > 0 && !fseek(f, 0, SEEK_SET));
    uint8_t *bytes = malloc((size_t)n);
    assert(bytes && fread(bytes, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    *length = (size_t)n;
    return bytes;
}
static bool text_named(const flow_family_list_t *families, const char *name)
{
    for (uint32_t i = 0; i < families->count; ++i)
        if (families->names[i].len == strlen(name) &&
            !strncasecmp(families->names[i].name, name, families->names[i].len))
            return true;
    return false;
}
// The page's resolver as svg.c sees it: a family by name, else the generic.
static os64_font_status_t text_fonts_test(void *context, const flow_family_list_t *families,
                                          bool bold, bool italic, uint32_t px,
                                          os64_font_hint_t hint, os64_text_font_t *const **list,
                                          size_t *count, os64_font_face_info_t *primary)
{
    (void)context;
    (void)italic;
    s_text_asks.calls++;
    s_text_asks.px = px;
    s_text_asks.hint = hint;
    if (s_text_asks.refuse)
        return OS64_FONT_UNSUPPORTED;
    size_t file = text_named(families, "DejaVu Serif")     ? (bold ? 4 : 2)
                  : text_named(families, "DejaVu Sans")    ? (bold ? 1 : 0)
                  : families->generic == FLOW_GENERIC_MONO  ? (bold ? 5 : 3)
                  : families->generic == FLOW_GENERIC_SERIF ? (bold ? 4 : 2)
                  : bold                                    ? 1
                                                            : 0;
    s_text_asks.last_file = file;
    if (!s_text_faces[file]) {
        size_t length;
        uint8_t *bytes = text_read_fixture(kTextFiles[file], &length);
        os64_font_face_options_t options = {px, hint};
        os64_font_status_t status =
            os64_text_font_open(s_svg_text, bytes, length, &options, &s_text_faces[file]);
        free(bytes);
        if (status != OS64_FONT_OK)
            return status;
    }
    *list = &s_text_faces[file];
    *count = 1;
    return os64_text_font_info(s_text_faces[file], primary);
}
static svg_status_t text_draw(Fixture *f, SvgLedger *l, yonder_svg_glyphs_t *glyphs,
                              yonder_svg_pixels_t *p)
{
    os64_geometry_memory_t m = {l, svg_alloc_test, svg_free_test};
    yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, glyphs};
    return yonder_svg_render(f->doc, f->cascade, f->box, f->box->rect, f->box->rect,
                             (uint32_t)f->env.zoom, f->env.ink ^ 0xff000000u, &m,
                             os64_freetype_geometry_v1(), NULL, &text, p);
}
typedef struct {
    int x0, y0, x1, y1; // inclusive; x0 > x1 when nothing matched
    size_t n;
} Ink;
// The pixels at least half covered whose colour, alpha aside, is `rgb`
// (any colour when rgb is UINT32_MAX).
static Ink text_ink(yonder_svg_pixels_t *p, uint32_t rgb)
{
    Ink ink = {INT32_MAX, INT32_MAX, -1, -1, 0};
    for (int y = 0; p->pixels && y < p->rect.h; ++y)
        for (int x = 0; x < p->rect.w; ++x) {
            uint32_t v = p->pixels[y * p->rect.w + x];
            if ((v >> 24) < 128 || (rgb != UINT32_MAX && (v & 0xffffff) != rgb))
                continue;
            ink.n++;
            if (x < ink.x0)
                ink.x0 = x;
            if (y < ink.y0)
                ink.y0 = y;
            if (x > ink.x1)
                ink.x1 = x;
            if (y > ink.y1)
                ink.y1 = y;
        }
    return ink;
}
static bool near(double a, double b, double tolerance)
{
    return fabs(a - b) <= tolerance;
}
// One text drawn in a 200x100 user-unit picture at 1:1; its ink and the
// omitted count back.
static Ink text_one(const char *body, const char *dir, const char *name, size_t *omitted)
{
    char html[8192];
    snprintf(html, sizeof(html),
             "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 "
             "viewBox='0 0 200 100' style='display:block'>%s</svg>",
             body);
    Fixture f = fixture_make(html);
    SvgLedger l = {.cap = 64 << 20};
    yonder_svg_pixels_t p;
    assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
    Ink ink = text_ink(&p, UINT32_MAX);
    if (omitted)
        *omitted = p.omitted_subtrees;
    if (dir && name && p.pixels)
        save_ppm(dir, name, &p);
    pixels_free(&l, &p);
    fixture_free(&f);
    return ink;
}
static void text_paint_cases(const char *dir)
{
    // DejaVu Sans: cap height 0.729 em, x-height 0.547 em, ascent 0.928,
    // descent 0.236. "H" at 20 user units from x=10 on the baseline y=50.
    size_t omitted = 99;
    Ink h = text_one("<text x=10 y=50 font-size=20 font-family='DejaVu Sans'>H</text>", dir,
                     "text-start", &omitted);
    assert(omitted == 0 && h.n > 20);
    assert(s_text_asks.px == YONDER_SVG_TEXT_PX && s_text_asks.hint == OS64_FONT_HINT_NONE);
    assert(near(h.y1, 49, 1) && near(h.y0, 50 - 0.729 * 20, 1.5));
    assert(h.x0 >= 10 && h.x0 <= 13);
    // Twice the size, twice the height, same baseline and start.
    Ink h2 = text_one("<text x=10 y=50 font-size=40 font-family='DejaVu Sans'>H</text>", NULL,
                      NULL, NULL);
    assert(near(h2.y1, 49, 1) && near(50 - h2.y0, 2 * (50 - h.y0), 2.5));
    // A size in a viewBox's user units scales with it: half the units in a
    // picture twice as large draws what 20 units at 1:1 draws.
    {
        Fixture f = fixture_make("<!doctype html><body style='margin:0'><svg id=art width=200 "
                                 "height=100 viewBox='0 0 100 50' style='display:block'><text "
                                 "x=5 y=25 font-size=10 font-family='DejaVu Sans'>H</text></svg>");
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
        Ink v = text_ink(&p, UINT32_MAX);
        assert(near(v.x0, h.x0, 1) && near(v.x1, h.x1, 1) && near(v.y0, h.y0, 1) &&
               near(v.y1, h.y1, 1));
        pixels_free(&l, &p);
        fixture_free(&f);
    }
    // Anchors move the chunk by its whole advance or half of it.
    Ink start = text_one("<text x=100 y=50 font-size=20>HHHH</text>", NULL, NULL, NULL);
    Ink middle = text_one("<text x=100 y=50 font-size=20 text-anchor=middle>HHHH</text>", NULL,
                          NULL, NULL);
    Ink end = text_one("<text x=100 y=50 font-size=20 style='text-anchor:end'>HHHH</text>", dir,
                       "text-end", NULL);
    assert(start.x0 >= 100 && near((middle.x0 + middle.x1) / 2.0, 100, 2) && end.x1 <= 100 &&
           end.x1 >= 96);
    // A tspan's anchor does not move the chunk its text began.
    Ink tspan_anchor = text_one(
        "<text x=100 y=50 font-size=20>HH<tspan text-anchor=end>HH</tspan></text>", NULL, NULL,
        NULL);
    assert(tspan_anchor.x0 == start.x0 && tspan_anchor.x1 == start.x1);
    // Baselines: central puts the em box's middle on y, middle half the
    // x-height above it, so an "x" centres on y.
    Ink central = text_one("<text x=10 y=50 font-size=20 dominant-baseline=central>H</text>",
                           NULL, NULL, NULL);
    assert(near(central.y1 - h.y1, (0.928 - 0.236) / 2 * 20, 1.5));
    Ink x_middle = text_one("<text x=10 y=50 font-size=20 dominant-baseline=middle>x</text>",
                            NULL, NULL, NULL);
    assert(near((x_middle.y0 + x_middle.y1 + 1) / 2.0, 50, 1.5));
    Ink aligned = text_one(
        "<text x=10 y=50 font-size=20>H<tspan alignment-baseline=central>H</tspan></text>", NULL,
        NULL, NULL);
    assert(near(aligned.y1 - h.y1, (0.928 - 0.236) / 2 * 20, 1.5) && aligned.y0 == h.y0);
    // A tspan inside an aligned one keeps its own (auto) alignment, as
    // Chrome draws it (the kit's svgt_nested.html; Firefox reads none).
    {
        Fixture f = fixture_make(
            "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 viewBox='0 0 "
            "200 100'><text x=10 y=50 font-size=20 font-family='DejaVu Sans'>H<tspan "
            "alignment-baseline=central fill='#0000ff'>H<tspan fill='#ff0000'>H</tspan></tspan>"
            "</text></svg>");
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
        Ink blue = text_ink(&p, 0x0000ff), red = text_ink(&p, 0xff0000);
        assert(near(blue.y1 - h.y1, (0.928 - 0.236) / 2 * 20, 1.5));
        assert(red.y0 == h.y0 && red.y1 == h.y1);
        pixels_free(&l, &p);
        fixture_free(&f);
    }
    // White space collapses across the text and its ends are stripped;
    // preserve keeps it.
    Ink tight = text_one("<text x=10 y=50 font-size=20>a b</text>", NULL, NULL, NULL);
    Ink loose = text_one("<text x=10 y=50 font-size=20>  a \n\t <tspan> b</tspan>  </text>",
                         NULL, NULL, NULL);
    assert(tight.x0 == loose.x0 && tight.x1 == loose.x1);
    Ink kept = text_one("<text x=10 y=50 font-size=20 xml:space=preserve>  a b</text>", NULL,
                        NULL, NULL);
    assert(kept.x0 > tight.x0 + 6 && kept.x1 > tight.x1 + 6);
    // Per-character positions: dx opens a gap, a second x a new chunk.
    Ink dx = text_one("<text x=10 y=50 font-size=20 dx='0 40'>ab</text>", NULL, NULL, NULL);
    assert(dx.x1 > tight.x1 + 30);
    Ink chunks = text_one("<text x='10 150' y=50 font-size=20>HH</text>", NULL, NULL, NULL);
    assert(chunks.x0 >= 10 && chunks.x0 <= 13 && chunks.x1 > 150 && chunks.x1 < 170);
    Ink percent = text_one("<text x='50%' y=50 font-size=20>H</text>", NULL, NULL, NULL);
    assert(percent.x0 >= 100 && percent.x0 <= 103);
    // A tspan's fill is its own; a hidden tspan takes no room and draws
    // nothing.
    {
        Fixture f = fixture_make(
            "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 viewBox='0 0 "
            "200 100'><text x=10 y=50 font-size=20 font-family='DejaVu Sans' fill='#0000ff'>HH<tspan "
            "fill='#ff0000'>HH</tspan><tspan display=none>HHHH</tspan></text></svg>");
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
        Ink blue = text_ink(&p, 0x0000ff), red = text_ink(&p, 0xff0000);
        assert(blue.n && red.n && red.x0 > blue.x1 && near(red.x1 - red.x0, blue.x1 - blue.x0, 2));
        assert(red.x1 < 10 + 4 * 0.752 * 20 + 2);
        save_ppm(dir, "text-tspan", &p);
        pixels_free(&l, &p);
        fixture_free(&f);
    }
    // Families: named, generic, and with none the initial serif.
    text_one("<text x=10 y=50 font-family='DejaVu Serif'>H</text>", NULL, NULL, NULL);
    assert(s_text_asks.last_file == 2);
    text_one("<text x=10 y=50 font-family='NoSuch, monospace'>H</text>", NULL, NULL, NULL);
    assert(s_text_asks.last_file == 3);
    text_one("<text x=10 y=50 font-weight=bold font-family='DejaVu Sans'>H</text>", NULL, NULL,
             NULL);
    assert(s_text_asks.last_file == 1);
    text_one("<text x=10 y=50>H</text>", NULL, NULL, NULL);
    assert(s_text_asks.last_file == 2);
    // The inline root's font-size reaches a text with none of its own.
    {
        Fixture f = fixture_make("<!doctype html><body style='margin:0;font-size:40px'><svg id=art "
                                 "width=200 height=100 style='display:block'><text x=10 "
                                 "y=50 font-family='DejaVu Sans'>H</text></svg>");
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
        Ink root = text_ink(&p, UINT32_MAX);
        assert(near(root.y0, h2.y0, 1) && near(root.y1, h2.y1, 1));
        pixels_free(&l, &p);
        fixture_free(&f);
    }
    // So does its letter-spacing, as flow computed it: 0.625rem is 10px
    // against the page's root, a unit this reading does not resolve.
    Ink unspaced = text_one("<text x=10 y=50 font-size=20>HH</text>", NULL, NULL, NULL);
    Ink spaced[2];
    static const char *const spacing[] = {"10px", "0.625rem"};
    for (unsigned k = 0; k < 2; ++k) {
        char html[512];
        snprintf(html, sizeof(html),
                 "<!doctype html><body style='margin:0;letter-spacing:%s'><svg id=art "
                 "width=200 height=100 viewBox='0 0 200 100' style='display:block'><text "
                 "x=10 y=50 font-size=20>HH</text></svg>",
                 spacing[k]);
        Fixture f = fixture_make(html);
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK && p.omitted_subtrees == 0);
        spaced[k] = text_ink(&p, UINT32_MAX);
        pixels_free(&l, &p);
        fixture_free(&f);
    }
    assert(spaced[0].x0 == unspaced.x0 && near(spaced[0].x1, unspaced.x1 + 10, 1.5));
    assert(spaced[1].x0 == spaced[0].x0 && spaced[1].x1 == spaced[0].x1);
    // Glyphs with no contours (a space alone in its segment, a text of
    // spaces) draw nothing and fail nothing.
    Ink ab = text_one("<text x=10 y=50 font-size=20>a<tspan>b</tspan></text>", NULL, NULL, NULL);
    Ink abc = text_one("<text x=10 y=50 font-size=20>a<tspan>b</tspan> <tspan>c</tspan></text>",
                       NULL, NULL, &omitted);
    assert(omitted == 0 && abc.x0 == ab.x0 && abc.x1 > ab.x1 + 10);
    Ink blank = text_one("<text x=10 y=50 xml:space=preserve>   </text>", NULL, NULL, &omitted);
    assert(omitted == 0 && !blank.n);
}
static void text_omission_cases(void)
{
    static const char *const omitted[] = {
        "<text x=10 y=50 rotate=30>H</text>",
        "<text x=10 y=50 textLength=100>H</text>",
        "<text x=10 y=50>H<tspan rotate=10>H</tspan></text>",
        "<defs><path id=p d='M0 0H100'/></defs><text x=10 y=50><textPath href='#p'>H</textPath></text>",
        "<text x=10 y=50 dominant-baseline=hanging>H</text>",
        "<text x=10 y=50><tspan alignment-baseline=mathematical>H</tspan></text>",
        "<text x='10em' y=50>H</text>",
        "<text x=10 y=50 style='font-size:5vw'>H</text>",
        // A size of its own replaces a refused size, never a refused spacing.
        "<text x=10 y=50 style='letter-spacing:5vw'><tspan font-size=20>H</tspan></text>",
        "<text x=10 y=50 style='font-size:5vw;letter-spacing:.1em'><tspan "
        "font-size=20>H</tspan></text>",
    };
    for (size_t i = 0; i < sizeof(omitted) / sizeof(omitted[0]); ++i) {
        size_t n = 0;
        Ink ink = text_one(omitted[i], NULL, NULL, &n);
        assert(n == 1 && !ink.n);
    }
    // A face the resolver refuses omits the text and nothing else.
    s_text_asks.refuse = true;
    size_t n = 0;
    Ink ink = text_one("<rect width='10' height='10'/><text x=10 y=50>H</text>", NULL, NULL, &n);
    s_text_asks.refuse = false;
    assert(n == 1 && ink.n == 100);
    // With no fonts at all text is omitted, as it was before text drew.
    Fixture f = fixture_make("<!doctype html><body style='margin:0'><svg id=art width=200 "
                             "height=100><text x=10 y=50>H</text></svg>");
    SvgLedger l = {.cap = 64 << 20};
    yonder_svg_pixels_t p;
    assert(draw_fixture(&f, &l, &p, f.box->rect) == SVG_OK && p.omitted_subtrees == 1);
    pixels_free(&l, &p);
    fixture_free(&f);
}
// The glyph cache: a repaint outlines nothing; a full cache still draws.
static void text_cache_cases(void)
{
    SvgLedger cache_ledger = {.cap = 64 << 20};
    os64_geometry_memory_t cm = {&cache_ledger, svg_alloc_test, svg_free_test};
    yonder_svg_glyphs_t *glyphs = yonder_svg_glyphs_create(&cm);
    assert(glyphs);
    Fixture f = fixture_make("<!doctype html><body style='margin:0'><svg id=art width=200 "
                             "height=100><text x=10 y=50 font-size=20>Hello, "
                             "Hello</text><text x=10 y=80 font-size=12>Hollow</text></svg>");
    SvgLedger l = {.cap = 64 << 20};
    yonder_svg_pixels_t first, second;
    assert(text_draw(&f, &l, glyphs, &first) == SVG_OK);
    yonder_svg_glyphs_stats_t s1 = yonder_svg_glyphs_stats(glyphs);
    // Eighteen glyphs of seven kinds (H e l o , space w), each outlined once.
    assert(s1.made == 7 && s1.entries == 7 && s1.hits == 18 - 7 && !s1.unkept);
    assert(text_draw(&f, &l, glyphs, &second) == SVG_OK);
    yonder_svg_glyphs_stats_t s2 = yonder_svg_glyphs_stats(glyphs);
    assert(s2.made == s1.made && s2.hits == s1.hits + 18 && s2.entries == 7);
    assert(first.rect.w == second.rect.w &&
           !memcmp(first.pixels, second.pixels, (size_t)first.rect.w * first.rect.h * 4));
    yonder_svg_pixels_free(&(os64_geometry_memory_t){&l, svg_alloc_test, svg_free_test}, &first);
    pixels_free(&l, &second);
    // Trimming between paints frees what no paint is using; the next paint
    // outlines again.
    yonder_svg_glyphs_trim(glyphs);
    assert(yonder_svg_glyphs_stats(glyphs).entries == 0 && yonder_svg_glyphs_stats(glyphs).bytes == 0);
    assert(text_draw(&f, &l, glyphs, &first) == SVG_OK);
    assert(yonder_svg_glyphs_stats(glyphs).made == s1.made + 7);
    pixels_free(&l, &first);
    fixture_free(&f);
    // More glyph outlines than the cache's bytes hold, in one paint: every
    // character the faces draw, in each of six faces. What does not fit is
    // outlined for the paint alone, and all of it draws.
    static const char *const faces[] = {
        "font-family='DejaVu Sans'", "font-family='DejaVu Sans' font-weight=bold",
        "font-family='DejaVu Serif'", "font-family='DejaVu Serif' font-weight=bold",
        "font-family=monospace", "font-family=monospace font-weight=bold"};
    size_t cap = 1 << 16;
    char *body = malloc(cap);
    size_t at = (size_t)snprintf(body, cap,
                                 "<!doctype html><body style='margin:0'><svg id=art width=200 "
                                 "height=100><text x=0 y=50 font-size=8 fill='#ff0000'>");
    for (size_t face = 0; face < sizeof(faces) / sizeof(faces[0]); ++face) {
        at += (size_t)snprintf(body + at, cap - at, "<tspan %s>", faces[face]);
        for (uint32_t c = 0x21; c < 0x900; ++c) {
            if ((c >= 0x7f && c < 0xa1) || c == '<' || c == '&' || c == 0xad)
                continue;
            if (c < 0x80) {
                body[at++] = (char)c;
            } else if (c < 0x800) {
                body[at++] = (char)(0xc0 | c >> 6);
                body[at++] = (char)(0x80 | (c & 63));
            } else {
                body[at++] = (char)(0xe0 | c >> 12);
                body[at++] = (char)(0x80 | ((c >> 6) & 63));
                body[at++] = (char)(0x80 | (c & 63));
            }
            assert(at < cap - 256);
        }
        at += (size_t)snprintf(body + at, cap - at, "</tspan>");
    }
    snprintf(body + at, cap - at, "</text><rect x='190' width='10' height='10' fill='#0000ff'/></svg>");
    f = fixture_make(body);
    free(body);
    yonder_svg_glyphs_stats_t before = yonder_svg_glyphs_stats(glyphs);
    assert(text_draw(&f, &l, glyphs, &first) == SVG_OK);
    yonder_svg_glyphs_stats_t full = yonder_svg_glyphs_stats(glyphs);
    assert(full.unkept > 0 && full.entries <= YONDER_SVG_GLYPH_ENTRIES &&
           full.bytes <= YONDER_SVG_GLYPH_BYTES && 
           full.made - before.made == full.entries - before.entries + full.evictions -
                                          before.evictions + full.unkept - before.unkept);
    assert(text_ink(&first, 0x0000ff).n == 100 && text_ink(&first, 0xff0000).n > 0);
    pixels_free(&l, &first);
    // The next paint evicts the least lately used to keep what it names.
    assert(text_draw(&f, &l, glyphs, &first) == SVG_OK);
    assert(yonder_svg_glyphs_stats(glyphs).evictions > full.evictions);
    pixels_free(&l, &first);
    fixture_free(&f);
    // The owner moves: the same ledger at a new address.
    SvgLedger moved = cache_ledger;
    cache_ledger = (SvgLedger){0};
    yonder_svg_glyphs_ledger(glyphs, &(os64_geometry_memory_t){&moved, svg_alloc_test, svg_free_test});
    yonder_svg_glyphs_free(glyphs);
    assert(!moved.live);
}
// Every allocation a text paint makes refused in turn, in the paint's
// ledger and in the cache's: each refusal is reported and nothing leaks.
static void text_allocation_cases(void)
{
    Fixture f = fixture_make("<!doctype html><body style='margin:0'><svg id=art width=200 "
                             "height=100><text x='10 20' y=50 dx='0 0 4' font-size=20 "
                             "text-anchor=middle>Hi <tspan fill=red dominant-baseline=middle>"
                             "there</tspan></text></svg>");
    for (int which = 0; which < 2; ++which)
        for (size_t fail = 1;; ++fail) {
            SvgLedger cache_ledger = {.cap = 64 << 20, .fail = which ? fail : 0};
            SvgLedger l = {.cap = 64 << 20, .fail = which ? 0 : fail, .admission = fail % 2};
            os64_geometry_memory_t cm = {&cache_ledger, svg_alloc_test, svg_free_test};
            yonder_svg_glyphs_t *glyphs = yonder_svg_glyphs_create(&cm);
            if (!glyphs) {
                assert(which && fail == 1);
                continue;
            }
            yonder_svg_pixels_t p;
            svg_status_t status = text_draw(&f, &l, glyphs, &p);
            bool reached = (which ? cache_ledger.calls : l.calls) >= fail;
            if (status == SVG_OK)
                pixels_free(&l, &p);
            else
                assert(status == SVG_NO_MEMORY || status == SVG_LIMIT);
            assert(!l.live);
            yonder_svg_glyphs_free(glyphs);
            assert(!cache_ledger.live);
            if (!reached) {
                assert(status == SVG_OK);
                break;
            }
        }
    fixture_free(&f);
}
static void text_image_cases(const char *dir)
{
    const char *xml = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 200 100'>"
                      "<text x='100' y='50' font-size='20' text-anchor='middle' "
                      "fill='#0000ff'>HHHH</text></svg>";
    yonder_svg_document_t *d = NULL;
    assert(yonder_svg_document_parse(xml, strlen(xml), NULL, NULL, &d, NULL) == SVG_OK && d);
    yonder_svg_text_t text = {text_fonts_test, NULL, s_svg_text, NULL};
    yonder_svg_image_view_t view = {.width = 200, .height = 100, .text = &text};
    SvgLedger l = {.cap = 64 << 20};
    os64_geometry_memory_t m = {&l, svg_alloc_test, svg_free_test};
    yonder_svg_pixels_t p;
    assert(yonder_svg_document_render(d, &view, &m, os64_freetype_geometry_v1(), &p) == SVG_OK);
    Ink ink = text_ink(&p, 0x0000ff);
    assert(ink.n > 50 && near((ink.x0 + ink.x1) / 2.0, 100, 2) && near(ink.y1, 49, 1));
    save_ppm(dir, "text-image", &p);
    pixels_free(&l, &p);
    // An image with no fonts omits its text.
    view.text = NULL;
    assert(yonder_svg_document_render(d, &view, &m, os64_freetype_geometry_v1(), &p) == SVG_OK);
    assert(!text_ink(&p, 0x0000ff).n && p.omitted_subtrees == 1);
    pixels_free(&l, &p);
    yonder_svg_document_free(d);
}
static void text_cases(const char *dir)
{
    os64_text_options_t o = {.memory = {NULL, text_alloc_cb, text_free_cb},
                             .backend = os64_freetype_backend_v1()};
    assert(os64_text_create(&o, &s_svg_text) == OS64_FONT_OK);
    text_paint_cases(dir);
    text_omission_cases();
    text_cache_cases();
    text_allocation_cases();
    text_image_cases(dir);
    for (size_t i = 0; i < TEXT_FILES; ++i)
        os64_text_font_release(s_text_faces[i]);
    assert(os64_text_destroy(s_svg_text) == OS64_FONT_OK);
    puts("SVG text: placement, anchors, sizes, baselines, white space, positions, families, "
         "omissions, glyph cache, allocation refusals and image road pass");
}
