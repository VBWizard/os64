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
        // Every baseline word the layout does not draw, on each property.
        "<text x=10 y=50 dominant-baseline=hanging>H</text>",
        "<text x=10 y=50 dominant-baseline=ideographic>H</text>",
        "<text x=10 y=50 dominant-baseline=mathematical>H</text>",
        "<text x=10 y=50 dominant-baseline=text-before-edge>H</text>",
        "<text x=10 y=50 dominant-baseline=text-after-edge>H</text>",
        "<text x=10 y=50><tspan alignment-baseline=mathematical>H</tspan></text>",
        "<text x=10 y=50><tspan alignment-baseline=ideographic>H</tspan></text>",
        "<text x=10 y=50><tspan alignment-baseline=hanging>H</tspan></text>",
        "<text x=10 y=50><tspan alignment-baseline=before-edge>H</tspan></text>",
        "<text x=10 y=50><tspan alignment-baseline=after-edge>H</tspan></text>",
        "<text x=10 y=50><tspan alignment-baseline=text-before-edge>H</tspan></text>",
        "<text x=10 y=50><tspan alignment-baseline=text-after-edge>H</tspan></text>",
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
// One text's 200x100 picture at 1:1, kept for comparing pixels.
typedef struct {
    uint32_t *pixels;
    int w, h;
    size_t omitted;
} TextPicture;
static TextPicture text_picture(const char *body)
{
    char html[8192];
    snprintf(html, sizeof(html),
             "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 "
             "viewBox='0 0 200 100' style='display:block'><defs><linearGradient id=g x1=0 x2=1 "
             "y1=0 y2=0><stop offset=0 stop-color='#ff0000'/><stop offset=1 "
             "stop-color='#0000ff'/></linearGradient><pattern id=pat width=8 height=8 "
             "patternUnits=userSpaceOnUse><rect width=8 height=8 fill='#00ff00'/></pattern>"
             "<clipPath id=tiny><rect width=1 height=1/></clipPath><mask id=hide><rect "
             "width=200 height=100/></mask><filter id=flood><feFlood flood-color='#ff0000'/>"
             "</filter></defs>%s</svg>",
             body);
    Fixture f = fixture_make(html);
    SvgLedger l = {.cap = 64 << 20};
    yonder_svg_pixels_t p;
    assert(text_draw(&f, &l, NULL, &p) == SVG_OK);
    TextPicture out = {NULL, p.rect.w, p.rect.h, p.omitted_subtrees};
    size_t bytes = (size_t)p.rect.w * (size_t)p.rect.h * sizeof(uint32_t);
    out.pixels = calloc(1, bytes ? bytes : 1);
    assert(out.pixels);
    if (p.pixels)
        memcpy(out.pixels, p.pixels, bytes);
    pixels_free(&l, &p);
    fixture_free(&f);
    return out;
}
static bool text_same_picture(const char *a, const char *b)
{
    TextPicture pa = text_picture(a), pb = text_picture(b);
    bool same = pa.w == pb.w && pa.h == pb.h && pa.omitted == pb.omitted &&
                !memcmp(pa.pixels, pb.pixels, (size_t)pa.w * (size_t)pa.h * sizeof(uint32_t));
    free(pa.pixels);
    free(pb.pixels);
    return same;
}
static uint32_t text_pixel(const char *body, int x, int y, size_t *omitted)
{
    TextPicture p = text_picture(body);
    uint32_t v = p.pixels[y * p.w + x];
    if (omitted)
        *omitted = p.omitted;
    free(p.pixels);
    return v;
}
// What a tspan or link carries that is not inherited (the kit's
// svgt_codex1.html, as Chrome 159 draws it): opacity multiplies down to the
// glyphs, a clip-path, mask or filter omits the text, a transform is not
// applied. U+2588, the full block, at 40 units from x=10 covers 10 to 40.
#define BLOCK "\xe2\x96\x88"
static void text_tspan_effect_cases(const char *dir)
{
    size_t omitted = 99;
    Ink one = text_one("<text x=10 y=50 font-size=20>H</text>", NULL, NULL, NULL);
    Ink hidden = text_one("<text x=10 y=50 font-size=20>H<tspan opacity=0>H</tspan></text>", NULL,
                          NULL, &omitted);
    assert(omitted == 0 && hidden.x1 == one.x1 && hidden.n == one.n);
    uint32_t v = text_pixel("<text x=10 y=50 font-size=40 fill='#0000ff'><tspan opacity=.5><tspan "
                            "opacity=.5>" BLOCK "</tspan></tspan></text>",
                            25, 40, &omitted);
    assert(omitted == 0 && near(v >> 24, 64, 3) && (v & 0xffffff) == 0x0000ff);
    v = text_pixel("<text x=10 y=50 font-size=40><a opacity=.5>" BLOCK "</a></text>", 25, 40, NULL);
    assert(near(v >> 24, 128, 3));
    v = text_pixel("<text x=10 y=50 font-size=40><tspan opacity=.5><tspan opacity=0>" BLOCK
                   "</tspan>" BLOCK "</tspan></text>",
                   25, 40, NULL);
    assert((v >> 24) == 0);
    // One character-data node composites its overlapping glyphs as one
    // group, as Chrome composites the tspan. Two nodes under one translucent
    // tspan composite twice where they overlap, where Chrome's group does
    // not (DEBTS.md § SVG text, with Chrome's picture).
    const char *one_node = "<text x=10 y=50 font-size=40 fill='#0000ff'><tspan opacity=.5 "
                           "letter-spacing=-12>" BLOCK BLOCK "</tspan></text>";
    const char *two_nodes = "<text x=10 y=50 font-size=40 fill='#0000ff'><tspan opacity=.5>" BLOCK
                            "<tspan dx=-12>" BLOCK "</tspan></tspan></text>";
    assert(near(text_pixel(one_node, 35, 40, NULL) >> 24, 128, 3));
    assert(near(text_pixel(two_nodes, 20, 40, NULL) >> 24, 128, 3));
    assert(near(text_pixel(two_nodes, 35, 40, NULL) >> 24, 191, 4));
    text_one(two_nodes, dir, "text-tspan-overlap", NULL);
    // A tspan's transform, written or styled, and one that does not read,
    // move nothing and omit nothing.
    const char *flat = "<text x=10 y=50 font-size=20>HH</text>";
    assert(text_same_picture(
        flat, "<text x=10 y=50 font-size=20>H<tspan transform='translate(0,30)'>H</tspan></text>"));
    assert(text_same_picture(flat, "<text x=10 y=50 font-size=20>H<tspan "
                                   "style='transform:translate(0px,30px)'>H</tspan></text>"));
    assert(text_same_picture(
        flat, "<text x=10 y=50 font-size=20>H<tspan transform='bogus('>H</tspan></text>"));
    // Text has no pathLength: its dashes are the lengths written.
    assert(text_same_picture("<text x=10 y=50 font-size=40 fill=none stroke=red stroke-width=3 "
                             "stroke-dasharray='6 4' pathLength=1>HI</text>",
                             "<text x=10 y=50 font-size=40 fill=none stroke=red stroke-width=3 "
                             "stroke-dasharray='6 4'>HI</text>"));
    static const char *const effects[] = {"clip-path='url(#tiny)'", "style='clip-path:url(#tiny)'",
                                          "mask='url(#hide)'", "style='mask:url(#hide)'",
                                          "filter='url(#flood)'",
                                          "style='filter:url(#flood)'"};
    for (size_t i = 0; i < sizeof(effects) / sizeof(effects[0]); ++i) {
        char body[256];
        snprintf(body, sizeof(body), "<text x=10 y=50 font-size=20>H<a %s>H</a></text>",
                 effects[i]);
        TextPicture p = text_picture(body);
        assert(p.omitted == 1 && !text_ink(&(yonder_svg_pixels_t){.pixels = p.pixels,
                                                                  .rect = {0, 0, p.w, p.h}},
                                           UINT32_MAX)
                                     .n);
        free(p.pixels);
        snprintf(body, sizeof(body),
                 "<text x=10 y=50 font-size=20>H<tspan display=none %s>H</tspan>H</text>",
                 effects[i]);
        assert(text_same_picture(flat, body));
    }
}
// Each baseline word as Chrome 159 reads it (the kit's svgt_codex1.html
// and svgt_codex1b.html): auto and baseline take the dominant baseline as
// an alignment-baseline, alphabetic names its own; a dominant-baseline of
// auto keeps the parent's on a tspan and is alphabetic elsewhere,
// no-change and reset-size keep the parent's, use-script is alphabetic;
// text-top and text-bottom are refused, so the text draws as if unset.
static void text_baseline_word_cases(void)
{
    Ink h = text_one("<text x=10 y=50 font-size=20>H</text>", NULL, NULL, NULL);
    Ink mid = text_one("<text x=10 y=50 font-size=20 dominant-baseline=middle>H</text>", NULL,
                       NULL, NULL);
    double shift = mid.y1 - h.y1;
    assert(shift > 3);
    static const struct {
        const char *text, *tspan;
        bool moved;
    } rows[] = {
        {"dominant-baseline=middle", "alignment-baseline=alphabetic", false},
        {"dominant-baseline=middle", "alignment-baseline=baseline", true},
        {"dominant-baseline=middle", "alignment-baseline=auto", true},
        {"dominant-baseline=middle", "dominant-baseline=auto", true},
        {"dominant-baseline=middle", "dominant-baseline=no-change", true},
        {"dominant-baseline=middle", "dominant-baseline=reset-size", true},
        {"dominant-baseline=middle", "dominant-baseline=use-script", false},
        {"dominant-baseline=middle", "dominant-baseline=alphabetic", false},
        {"", "dominant-baseline=middle", true},
        {"", "alignment-baseline=middle", true},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        char html[512];
        snprintf(html, sizeof(html),
                 "<!doctype html><body style='margin:0'><svg id=art width=200 height=100 "
                 "viewBox='0 0 200 100'><text x=10 y=50 font-size=20 %s>H<tspan %s "
                 "fill='#ff0000'>H</tspan></text></svg>",
                 rows[i].text, rows[i].tspan);
        Fixture f = fixture_make(html);
        SvgLedger l = {.cap = 64 << 20};
        yonder_svg_pixels_t p;
        assert(text_draw(&f, &l, NULL, &p) == SVG_OK && p.omitted_subtrees == 0);
        Ink red = text_ink(&p, 0xff0000);
        assert(near(red.y1, rows[i].moved ? h.y1 + shift : h.y1, 1));
        pixels_free(&l, &p);
        fixture_free(&f);
    }
    // Outside a text a dominant-baseline of auto is alphabetic, and
    // no-change keeps the parent's.
    Ink g_auto = text_one("<g dominant-baseline=middle><g dominant-baseline=auto><text x=10 y=50 "
                          "font-size=20>H</text></g></g>",
                          NULL, NULL, NULL);
    Ink g_keep = text_one("<g dominant-baseline=middle><g dominant-baseline=no-change><text "
                          "x=10 y=50 font-size=20>H</text></g></g>",
                          NULL, NULL, NULL);
    assert(g_auto.y1 == h.y1 && g_keep.y1 == mid.y1);
    size_t omitted = 99;
    static const char *const refused[] = {
        "<text x=10 y=50 font-size=20 dominant-baseline=text-top>H</text>",
        "<text x=10 y=50 font-size=20 dominant-baseline=text-bottom>H</text>",
        "<text x=10 y=50 font-size=20><tspan alignment-baseline=text-top>H</tspan></text>",
        "<text x=10 y=50 font-size=20><tspan alignment-baseline=text-bottom>H</tspan></text>",
    };
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        Ink ink = text_one(refused[i], NULL, NULL, &omitted);
        assert(omitted == 0 && ink.y1 == h.y1 && ink.y0 == h.y0);
    }
}
// Nothing under a display:none tspan is laid out, so nothing there omits
// the text; under visibility:hidden it is laid out, and omits.
static void text_hidden_trigger_cases(void)
{
    const char *flat = "<text x=10 y=50 font-size=20>HH</text>";
    static const char *const inside[] = {
        "rotate=30",
        "textLength=100",
        "alignment-baseline=hanging",
        "dominant-baseline=ideographic",
        "style='font-size:5vw'",
        "style='letter-spacing:5vw'",
        "x='10em'",
        "style='opacity:var(--o)'",
    };
    for (size_t i = 0; i < sizeof(inside) / sizeof(inside[0]); ++i) {
        char body[256];
        snprintf(body, sizeof(body),
                 "<text x=10 y=50 font-size=20>H<tspan display=none %s>HH</tspan>H</text>",
                 inside[i]);
        assert(text_same_picture(flat, body));
        snprintf(body, sizeof(body),
                 "<text x=10 y=50 font-size=20>H<tspan display=none><tspan %s>HH</tspan></tspan>"
                 "H</text>",
                 inside[i]);
        assert(text_same_picture(flat, body));
    }
    assert(text_same_picture(flat, "<defs><path id=p d='M0 0H100'/></defs><text x=10 y=50 "
                                   "font-size=20>H<tspan display=none><textPath href='#p'>H"
                                   "</textPath></tspan>H</text>"));
    assert(text_same_picture(flat, "<defs><path id=p d='M0 0H100'/></defs><text x=10 y=50 "
                                   "font-size=20>H<textPath display=none href='#p'>H</textPath>"
                                   "H</text>"));
    size_t omitted = 0;
    Ink ink = text_one("<text x=10 y=50 font-size=20>H<tspan visibility=hidden "
                       "rotate=30>H</tspan>H</text>",
                       NULL, NULL, &omitted);
    assert(omitted == 1 && !ink.n);
    ink = text_one("<text x=10 y=50 font-size=20>H<tspan visibility=hidden "
                   "alignment-baseline=hanging>H</tspan>H</text>",
                   NULL, NULL, &omitted);
    assert(omitted == 1 && !ink.n);
}
// Every leaf of a text stands for the whole text where an object bounding
// box is taken: an objectBoundingBox gradient on the text spans all of it
// however its character data is divided, and one on a tspan spans the
// text, not the tspan (the kit's svgt_codex1.html).
static void text_object_box_cases(void)
{
    assert(text_same_picture("<text x=10 y=50 font-size=20 fill='url(#g)'>HH</text>",
                             "<text x=10 y=50 font-size=20 fill='url(#g)'>H<tspan></tspan>H</text>"));
    assert(text_same_picture(
        "<text x=10 y=50 font-size=20 fill='url(#g)'>HHHH</text>",
        "<text x=10 y=50 font-size=20 fill='url(#g)'>H<tspan>H</tspan>H<tspan fill='url(#g)'>H"
        "</tspan></text>"));
    TextPicture p = text_picture("<text x=10 y=50 font-size=40 fill='#000000'>" BLOCK BLOCK
                                 "<tspan fill='url(#g)'>" BLOCK BLOCK "</tspan></text>");
    yonder_svg_pixels_t view = {.pixels = p.pixels, .rect = {0, 0, p.w, p.h}};
    Ink black = text_ink(&view, 0x000000);
    uint32_t first = p.pixels[40 * p.w + black.x1 + 3];
    assert(p.omitted == 0 && black.n && ((first >> 16) & 0xff) > 90 &&
           ((first >> 16) & 0xff) < 170 && (first & 0xff) > 90);
    free(p.pixels);
    // An objectBoundingBox clip on the text is the group's, over the text's
    // box: the same picture however its character data is divided.
    assert(text_same_picture(
        "<clipPath id=half clipPathUnits=objectBoundingBox><rect width=.5 height=1/></clipPath>"
        "<text x=10 y=50 font-size=20 clip-path='url(#half)'>HHHH</text>",
        "<clipPath id=half clipPathUnits=objectBoundingBox><rect width=.5 height=1/></clipPath>"
        "<text x=10 y=50 font-size=20 clip-path='url(#half)'>HH<tspan>HH</tspan></text>"));
    // A pattern paint is not drawn: its character data is left out.
    TextPicture pat = text_picture(
        "<text x=10 y=50 font-size=20>H<tspan fill='url(#pat)'>H</tspan></text>");
    assert(pat.omitted == 1);
    free(pat.pixels);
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
// A pen that goes back, as Chrome 159 places it (the kit's svgt_codex2.html
// and svgt_codex2b.html): letter-spacing and dx move it either way, and a
// chunk's anchor puts its extent, from the lowest piece start to the
// highest piece end, at the chunk's x; a piece of two or more characters
// with a negative advance ends at its start. Each text is in the initial
// family at 20 units, and its H's advance A is measured; a row expects the
// least H origin at 100 + la*A + lb and the greatest at 100 + ha*A + hb,
// read off the ink against one H's (Chrome's own numbers are these with
// its A of 15.03; each formula holds for an A between 10 and 20).
static void text_pen_back_cases(void)
{
    Ink one = text_one("<text x=100 y=50 font-size=20>H</text>", NULL, NULL, NULL);
    Ink near_one = text_one("<text x=5 y=50 font-size=20>H</text>", NULL, NULL, NULL);
    Ink ten = text_one("<text x=5 y=50 font-size=20>HHHHHHHHHH</text>", NULL, NULL, NULL);
    double a = (ten.x1 - near_one.x1) / 9.0;
    assert(a > 10 && a < 20);
    static const struct {
        const char *attributes, *content;
        double la, lb, ha, hb;
    } rows[] = {
        // One piece stepping left: no anchor moves it.
        {"x=100 letter-spacing=-20", "HHH", 2, -40, 0, 0},
        {"x=100 letter-spacing=-20 text-anchor=middle", "HHH", 2, -40, 0, 0},
        {"x=100 letter-spacing=-20 text-anchor=end", "HHH", 2, -40, 0, 0},
        {"x=100 style='letter-spacing:-20px' text-anchor=end", "HHH", 2, -40, 0, 0},
        // A piece per character: its starts are the extent's left end, its
        // ends its right.
        {"x=100 letter-spacing=-20 dx='0 0 0'", "HHH", 0, 0, -2, 40},
        {"x=100 letter-spacing=-20 dx='0 0 0' text-anchor=middle", "HHH", 0.5, -10, -1.5, 30},
        {"x=100 letter-spacing=-20 dx='0 0 0' text-anchor=end", "HHH", 1, -20, -1, 20},
        // One character's negative advance is its end.
        {"x=100 letter-spacing=-20", "H", 0, 0, 0, 0},
        {"x=100 letter-spacing=-20 text-anchor=end", "H", -1, 20, -1, 20},
        // dx leftwards, at the start and at the end.
        {"x=100 dx='0 -30 0'", "HHH", 0, 0, 1, 0},
        {"x=100 dx='0 -30 -30' text-anchor=end", "HHH", 1, -60, -1, 0},
        {"x=100 dx='0 0 -60'", "HHH", 0, 0, -1, 60},
        // A tspan's piece that goes back ends where it starts.
        {"x=100 text-anchor=end", "H<tspan letter-spacing=-40>HH</tspan>H", 2, -80, 0, 0},
        {"x=100 text-anchor=middle", "H<tspan letter-spacing=-40>HH</tspan>H", 1, -40, -1, 40},
        // An x list going left is a chunk per character.
        {"x='150 100 50' text-anchor=end", "HHH", -1, -50, -1, 50},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        char body[512];
        snprintf(body, sizeof(body), "<text y=50 font-size=20 %s>%s</text>", rows[i].attributes,
                 rows[i].content);
        size_t omitted = 1;
        Ink ink = text_one(body, NULL, NULL, &omitted);
        double lo = rows[i].la * a + rows[i].lb, hi = rows[i].ha * a + rows[i].hb;
        if (omitted || !near(ink.x0 - one.x0, lo, 1.2) || !near(ink.x1 - one.x1, hi, 1.2)) {
            fprintf(stderr, "pen back row %zu: ink %d..%d, H %d..%d, A %.2f, omitted %zu\n", i,
                    ink.x0, ink.x1, one.x0, one.x1, a, omitted);
            assert(false);
        }
    }
}
// White space against xml:space, as Chrome 159 resolves them (the kit's
// svgt_codex2.html and svgt_codex2c.html): where no author rule sets
// white-space, xml:space on a text or tspan is pre or nowrap and a text is
// otherwise nowrap, inheriting nothing; any author white-space wins.
static void text_white_space_cases(void)
{
    Ink tight = text_one("<text x=10 y=50 font-size=20>a b</text>", NULL, NULL, NULL);
    Ink kept = text_one("<text x=10 y=50 font-size=20 xml:space=preserve>a  b</text>", NULL,
                        NULL, NULL);
    assert(kept.x0 == tight.x0 && kept.x1 > tight.x1 + 4);
    static const struct {
        const char *body;
        bool keeps;
    } rows[] = {
        {"<text x=10 y=50 font-size=20 xml:space=preserve style='white-space:normal'>a  b</text>",
         false},
        {"<text x=10 y=50 font-size=20 xml:space=preserve style='white-space:initial'>a  b"
         "</text>",
         false},
        {"<g xml:space=preserve><text x=10 y=50 font-size=20>a  b</text></g>", false},
        {"<g style='white-space:pre'><text x=10 y=50 font-size=20>a  b</text></g>", false},
        {"<g style='white-space:pre'><text x=10 y=50 font-size=20 style='white-space:inherit'>"
         "a  b</text></g>",
         true},
        {"<g style='white-space:normal'><text x=10 y=50 font-size=20 xml:space=preserve>a  b"
         "</text></g>",
         true},
        {"<text x=10 y=50 font-size=20 style='white-space:pre'>a  b</text>", true},
        {"<text x=10 y=50 font-size=20 style='white-space:pre'><tspan>a  b</tspan></text>", true},
        {"<text x=10 y=50 font-size=20 xml:space=preserve>a<tspan style='white-space:normal'>"
         "  </tspan>b</text>",
         false},
        {"<text x=10 y=50 font-size=20 xml:space=preserve>a<tspan xml:space=default>  </tspan>b"
         "</text>",
         false},
        {"<text x=10 y=50 font-size=20 style='white-space:normal'>a<tspan xml:space=preserve>"
         "  </tspan>b</text>",
         true},
        {"<text x=10 y=50 font-size=20>a<a xml:space=preserve>  </a>b</text>", false},
        {"<text x=10 y=50 font-size=20 style='white-space:pre'>a<a>  </a>b</text>", true},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        Ink ink = text_one(rows[i].body, NULL, NULL, NULL);
        Ink want = rows[i].keeps ? kept : tight;
        if (ink.x0 != want.x0 || ink.x1 != want.x1) {
            fprintf(stderr, "white space row %zu: ink %d..%d, want %d..%d\n", i, ink.x0, ink.x1,
                    want.x0, want.x1);
            assert(false);
        }
    }
}
// What a path's properties do to glyphs, as Chrome 159 draws them (the
// kit's svgt_codex2.html part B): a glyph fills nonzero whatever fill-rule
// it inherits, so overlapping glyphs never cancel; Chrome's paint-order is
// one the scene does not draw.
static void text_glyph_rule_cases(void)
{
    static const char *const ruled[] = {
        "<text x=10 y=50 font-size=40 letter-spacing=-14 fill-rule=evenodd>HH</text>",
        "<g fill-rule=evenodd><text x=10 y=50 font-size=40 letter-spacing=-14>HH</text></g>",
        "<text x=10 y=50 font-size=40 letter-spacing=-14><tspan fill-rule=evenodd>HH</tspan>"
        "</text>",
    };
    const char *plain = "<text x=10 y=50 font-size=40 letter-spacing=-14>HH</text>";
    for (size_t i = 0; i < sizeof(ruled) / sizeof(ruled[0]); ++i)
        assert(text_same_picture(ruled[i], plain));
    // A paint order the scene does not draw omits a text that names it; a
    // tspan's is not read.
    size_t omitted = 0;
    text_one("<text x=10 y=50 font-size=40 stroke=red paint-order=stroke>H</text>", NULL, NULL,
             &omitted);
    assert(omitted == 1);
    text_one("<text x=10 y=50 font-size=40 stroke=red><tspan paint-order=stroke>H</tspan></text>",
             NULL, NULL, &omitted);
    assert(omitted == 0);
    // The fixture's own control: a path with the same rule does cancel.
    assert(!text_same_picture("<path d='M10 10h40v40h-40zM30 10h40v40h-40z' fill-rule=evenodd />",
                              "<path d='M10 10h40v40h-40zM30 10h40v40h-40z'/>"));
}
#include "test_yonder_svg_text_measure.inc"
static void text_cases(const char *dir)
{
    os64_text_options_t o = {.memory = {NULL, text_alloc_cb, text_free_cb},
                             .backend = os64_freetype_backend_v1()};
    assert(os64_text_create(&o, &s_svg_text) == OS64_FONT_OK);
    text_paint_cases(dir);
    text_omission_cases();
    text_tspan_effect_cases(dir);
    text_baseline_word_cases();
    text_hidden_trigger_cases();
    text_object_box_cases();
    text_pen_back_cases();
    text_white_space_cases();
    text_glyph_rule_cases();
    text_measure_cases();
    text_cache_cases();
    text_allocation_cases();
    text_image_cases(dir);
    for (size_t i = 0; i < TEXT_FILES; ++i)
        os64_text_font_release(s_text_faces[i]);
    assert(os64_text_destroy(s_svg_text) == OS64_FONT_OK);
    puts("SVG text: placement, anchors, sizes, baselines, white space, positions, families, "
         "omissions, tspan effects, baseline words, hidden triggers, object boxes, a pen that "
         "goes back, white space against xml:space, glyph fill rules, measured boxes and "
         "lengths, glyph cache, "
         "allocation refusals and image road pass");
}
