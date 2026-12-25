/* GLYPHS leaves (svg.h svg_glyphs_t): a leaf of glyph references paints the
 * pixels a path holding the same contours paints, bounds by its box rather
 * than its ink, keys rasters by outline identity, and refuses a bad list. */
static svg_status_t glyph_source(void *opaque, void *snapshot, const svg_style_request_t *r,
                                 svg_glyphs_t *out)
{
    Document *d = opaque;
    CHECK(snapshot == d && r->source && r->source <= d->count);
    *out = *d->nodes[r->source - 1].glyphs;
    return SVG_OK;
}
static svg_status_t prepare_glyphs(svg_context_t *c, Document *d, svg_scene_t **scene)
{
    svg_provider_t p = {d, acquire, unpin, node, style, NULL, NULL, clip_source, glyph_source};
    os64_geometry_map_t map = {1, 0, 0, 1, 0, 0};
    *scene = NULL;
    return svg_scene_prepare(c, &p, SVG_MODE_INLINE, &map, scene);
}
/* A square in outline units, y up as a font's is, and a contour whose first
 * command draws (it starts at the origin) and whose second subpath follows a
 * CLOSE with a LINE (it continues from the closed subpath's start). */
static const os64_geometry_command_t kSquare[] = {
    {OS64_GEOMETRY_MOVE, {{0, 0}}},   {OS64_GEOMETRY_LINE, {{4, 0}}},
    {OS64_GEOMETRY_LINE, {{4, -4}}},  {OS64_GEOMETRY_LINE, {{0, -4}}},
    {OS64_GEOMETRY_CLOSE, {{0, 0}}}};
static const os64_geometry_command_t kBent[] = {
    {OS64_GEOMETRY_LINE, {{6, 0}}},
    {OS64_GEOMETRY_QUADRATIC, {{6, -6}, {0, -6}}},
    {OS64_GEOMETRY_CLOSE, {{0, 0}}},
    {OS64_GEOMETRY_LINE, {{-2, 2}}},
    {OS64_GEOMETRY_CUBIC, {{-2, 3}, {1, 3}, {1, 2}}},
    {OS64_GEOMETRY_CLOSE, {{0, 0}}},
    {OS64_GEOMETRY_CLOSE, {{0, 0}}}};
static void glyph_pixels(Document *d, uint32_t *pixels)
{
    Ledger l = {0};
    svg_context_t *c = create(&l);
    svg_scene_t *s = NULL;
    CHECK(prepare_glyphs(c, d, &s) == SVG_OK && s);
    svg_render_target_t t = target(pixels);
    svg_render_options_t o = svg_render_options_default(os64_freetype_geometry_v1());
    sentinel(pixels);
    CHECK(svg_scene_render(c, s, &o, &t, NULL) == SVG_OK);
    padding(pixels);
    CHECK(svg_scene_release(c, s) == SVG_OK && !d->pins);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
static void glyph_paint_contracts(void)
{
    svg_glyph_outline_t square = {1, kSquare, 5}, bent = {2, kBent, 7};
    svg_glyph_t list[] = {{&square, 8, 40}, {&bent, 30, 40}, {&square, 44.5, 20.25}};
    svg_glyphs_t glyphs = {list, 3, 2, {false, 0, 0, 60, 50}};
    uint32_t a[68 * 64], b[68 * 64];
    for (int stroked = 0; stroked < 2; ++stroked) {
        Document leaf = {0}, path = {0};
        add(&leaf, SIZE_MAX, NULL, 0);
        add(&leaf, 0, NULL, 0xff2060c0);
        leaf.nodes[1].glyphs = &glyphs;
        leaf.nodes[1].style.transform = (os64_geometry_map_t){1, 0, .25, 1, -3, 1};
        add(&path, SIZE_MAX, NULL, 0);
        add(&path, 0,
            "M8 40L16 40L16 32L8 32Z"
            "M30 40L42 40Q42 28 30 28ZM30 40L26 44C26 46 32 46 32 44Z"
            "M44.5 20.25L52.5 20.25L52.5 12.25L44.5 12.25Z",
            0xff2060c0);
        path.nodes[1].style.transform = leaf.nodes[1].style.transform;
        if (stroked) {
            stroke(&leaf.nodes[1], 0xc0e03010, 1.5);
            stroke(&path.nodes[1], 0xc0e03010, 1.5);
        }
        glyph_pixels(&leaf, a);
        glyph_pixels(&path, b);
        size_t inked = 0;
        for (size_t i = 0; i < 68 * 64; ++i) {
            CHECK(a[i] == b[i]);
            inked += (a[i] >> 24) && a[i] != 0xdeadbeef;
        }
        CHECK(inked > 100);
    }
    /* Scale zero, an empty list and glyphs with no contours (spaces) paint
     * nothing and are no failure. */
    svg_glyph_outline_t space = {3, NULL, 0};
    svg_glyph_t spaces[] = {{&space, 8, 40}, {&space, 20, 40}};
    svg_glyphs_t none = {list, 3, 0, {.empty = true}}, empty = {NULL, 0, 1, {.empty = true}},
                 blank = {spaces, 2, 2, {false, 8, 30, 30, 40}};
    const svg_glyphs_t *quiet[] = {&none, &empty, &blank};
    for (unsigned k = 0; k < 3; ++k) {
        Document d = {0};
        add(&d, SIZE_MAX, NULL, 0);
        add(&d, 0, NULL, 0xff000000);
        d.nodes[1].glyphs = quiet[k];
        glyph_pixels(&d, a);
        for (size_t y = 0; y < 64; ++y)
            for (size_t x = 0; x < 64; ++x)
                CHECK(a[y * 68 + x] == 0);
    }
}
static void glyph_bounds_contracts(void)
{
    Ledger l = {0};
    svg_context_t *c = create(&l);
    svg_glyph_outline_t square = {1, kSquare, 5};
    svg_glyph_t list[] = {{&square, 8, 40}};
    /* The box stands for the ink: it is wider than the one square, and
     * the bounds are the box's. */
    svg_glyphs_t glyphs = {list, 1, 2, {false, 5, 20, 50, 45}};
    svg_glyphs_t boxless = {list, 1, 2, {.empty = true}};
    Document d = {0};
    add(&d, SIZE_MAX, NULL, 0);
    add(&d, 0, NULL, 0);
    d.nodes[1].style.transform = (os64_geometry_map_t){0, 1, -1, 0, 100, 0};
    add(&d, 1, NULL, 0xff000000);
    d.nodes[2].glyphs = &glyphs;
    add(&d, 1, NULL, 0xff000000);
    d.nodes[3].glyphs = &boxless;
    svg_scene_t *s = NULL;
    CHECK(prepare_glyphs(c, &d, &s) == SVG_OK);
    size_t count = 0;
    const svg_scene_item_t *items = svg_scene_items(s, &count);
    CHECK(count == 4 && items[2].kind == SVG_NODE_GLYPHS && items[2].glyphs.count == 1);
    CHECK(items[2].glyphs.glyphs != list && items[2].glyphs.glyphs[0].outline == &square);
    svg_bounds_t b;
    CHECK(svg_scene_object_bounds(c, s, 2, &b) == SVG_OK && !b.empty);
    CHECK(b.min_x == 5 && b.min_y == 20 && b.max_x == 50 && b.max_y == 45);
    CHECK(svg_scene_object_bounds(c, s, 3, &b) == SVG_OK && b.empty);
    /* Under the group's quarter turn the box's four corners: x' = 100 - y,
     * y' = x. The boxless leaf adds nothing. */
    CHECK(svg_scene_object_bounds(c, s, 0, &b) == SVG_OK && !b.empty);
    CHECK(b.min_x == 55 && b.min_y == 5 && b.max_x == 80 && b.max_y == 50);
    CHECK(svg_scene_release(c, s) == SVG_OK && !d.pins);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
static void glyph_key_contracts(void)
{
    Ledger l = {0};
    svg_context_t *c = create(&l);
    svg_glyph_outline_t square = {1, kSquare, 5}, renamed = {9, kSquare, 5};
    svg_glyph_t list[] = {{&square, 8, 40}, {&square, 20, 40}};
    svg_glyphs_t glyphs = {list, 2, 2, {false, 5, 20, 50, 45}};
    Document d = {0};
    add(&d, SIZE_MAX, NULL, 0);
    add(&d, 0, NULL, 0xff000000);
    d.nodes[1].glyphs = &glyphs;
    svg_scene_t *s = NULL, *again = NULL;
    CHECK(prepare_glyphs(c, &d, &s) == SVG_OK && prepare_glyphs(c, &d, &again) == SVG_OK);
    uint32_t pixels[68 * 64];
    svg_render_target_t t = target(pixels);
    svg_render_options_t o = svg_render_options_default(os64_freetype_geometry_v1());
    svg_raster_key_t *base = cache_key(c, s, &o, &t), *key = cache_key(c, again, &o, &t);
    CHECK(key_equal(base, key));
    CHECK(svg_raster_key_release(c, key) == SVG_OK);
    svg_glyph_t *copy = (svg_glyph_t *)s->items[1].glyphs.glyphs;
    svg_glyphs_t *kept = &s->items[1].glyphs;
#define DIFFERENT(field, value)                                                                    \
    do {                                                                                           \
        __typeof__(field) saved = (field);                                                         \
        (field) = (value);                                                                         \
        key = cache_key(c, s, &o, &t);                                                             \
        CHECK(!key_equal(base, key));                                                              \
        CHECK(svg_raster_key_release(c, key) == SVG_OK);                                           \
        (field) = saved;                                                                           \
    } while (0)
    DIFFERENT(copy[1].outline, &renamed);
    DIFFERENT(copy[1].x, 20.5);
    DIFFERENT(copy[0].y, 41);
    DIFFERENT(kept->scale, 2.5);
    DIFFERENT(kept->count, 1);
    DIFFERENT(kept->box.empty, true);
    DIFFERENT(kept->box.min_x, 4);
    DIFFERENT(kept->box.min_y, 19);
    DIFFERENT(kept->box.max_x, 51);
    DIFFERENT(kept->box.max_y, 46);
#undef DIFFERENT
    /* The commands themselves are not in the key: the identity stands for them. */
    svg_glyph_outline_t same = {1, kBent, 7};
    copy[1].outline = &same;
    key = cache_key(c, s, &o, &t);
    CHECK(key_equal(base, key));
    CHECK(svg_raster_key_release(c, key) == SVG_OK);
    copy[1].outline = &square;
    CHECK(svg_raster_key_release(c, base) == SVG_OK);
    CHECK(svg_scene_release(c, again) == SVG_OK && svg_scene_release(c, s) == SVG_OK && !d.pins);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
static void glyph_refusals(void)
{
    Ledger l = {0};
    svg_context_t *c = create(&l);
    size_t baseline = l.live;
    svg_glyph_outline_t square = {1, kSquare, 5}, hollow = {3, NULL, 2};
    os64_geometry_command_t wrong[] = {{OS64_GEOMETRY_MOVE, {{0, 0}}}, {(os64_geometry_verb_t)9, {{1, 1}}}};
    svg_glyph_outline_t bad_verb = {4, wrong, 2};
    svg_glyph_t good[] = {{&square, 1, 2}}, null_outline[] = {{NULL, 1, 2}},
                inf_x[] = {{&square, INFINITY, 2}}, nan_y[] = {{&square, 1, NAN}},
                no_commands[] = {{&hollow, 1, 2}}, verb[] = {{&bad_verb, 1, 2}};
    struct {
        svg_glyphs_t glyphs;
        svg_status_t prepared;
    } cases[] = {
        {{good, 1, -1, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{good, 1, NAN, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{good, 1, INFINITY, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{NULL, 1, 1, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{null_outline, 1, 1, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{inf_x, 1, 1, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{nan_y, 1, 1, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{no_commands, 1, 1, {.empty = true}}, SVG_PROVIDER_ERROR},
        {{good, 1, 1, {false, 2, 0, 1, 1}}, SVG_PROVIDER_ERROR},
        {{good, 1, 1, {false, 0, 2, 1, 1}}, SVG_PROVIDER_ERROR},
        {{good, 1, 1, {false, 0, 0, INFINITY, 1}}, SVG_PROVIDER_ERROR},
        {{good, 1, 1, {false, 0, 0, 1, 1}}, SVG_OK},
        {{verb, 1, 1, {.empty = true}}, SVG_OK},
    };
    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); ++k) {
        Document d = {0};
        add(&d, SIZE_MAX, NULL, 0);
        add(&d, 0, NULL, 0xff000000);
        d.nodes[1].glyphs = &cases[k].glyphs;
        svg_scene_t *s = NULL;
        CHECK(prepare_glyphs(c, &d, &s) == cases[k].prepared);
        CHECK((s != NULL) == (cases[k].prepared == SVG_OK) && l.live >= baseline);
        if (s && cases[k].glyphs.glyphs == verb) {
            /* A verb the geometry seam does not have fails the paint. */
            uint32_t pixels[68 * 64];
            svg_render_target_t t = target(pixels);
            svg_render_options_t o = svg_render_options_default(os64_freetype_geometry_v1());
            CHECK(svg_scene_render(c, s, &o, &t, NULL) == SVG_PROVIDER_ERROR);
        }
        if (s)
            CHECK(svg_scene_release(c, s) == SVG_OK);
        CHECK(!d.pins && l.live == baseline);
    }
    /* More glyphs than a path may hold commands is LIMIT. */
    svg_options_t small = {.memory = {&l, allocate, release}, .limits = svg_default_limits()};
    small.limits.path_commands = 2;
    svg_context_t *tight = NULL;
    CHECK(svg_create(&small, &tight) == SVG_OK);
    svg_glyph_t three[] = {{&square, 0, 0}, {&square, 5, 0}, {&square, 10, 0}};
    svg_glyphs_t many = {three, 3, 1, {.empty = true}}, two = {three, 2, 1, {.empty = true}};
    Document d = {0};
    add(&d, SIZE_MAX, NULL, 0);
    add(&d, 0, NULL, 0xff000000);
    d.nodes[1].glyphs = &many;
    svg_scene_t *s = NULL;
    CHECK(prepare_glyphs(tight, &d, &s) == SVG_LIMIT && !s && !d.pins);
    d.nodes[1].glyphs = &two;
    CHECK(prepare_glyphs(tight, &d, &s) == SVG_OK && s);
    CHECK(svg_scene_release(tight, s) == SVG_OK && svg_destroy(tight) == SVG_OK);
    /* No glyphs callback, and a glyph leaf with a child. */
    d.nodes[1].glyphs = &two;
    svg_provider_t p = {&d, acquire, unpin, node, style, NULL, NULL, clip_source, NULL};
    os64_geometry_map_t map = {1, 0, 0, 1, 0, 0};
    CHECK(svg_scene_prepare(c, &p, SVG_MODE_INLINE, &map, &s) == SVG_PROVIDER_ERROR && !s);
    add(&d, 1, "M0 0L1 1", 0xff000000);
    CHECK(prepare_glyphs(c, &d, &s) == SVG_UNSUPPORTED && !s && !d.pins);
    CHECK(l.live == baseline);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
static void glyph_failure_sweeps(void)
{
    Ledger l = {0};
    svg_context_t *c = create(&l);
    svg_glyph_outline_t square = {1, kSquare, 5}, bent = {2, kBent, 7};
    svg_glyph_t list[] = {{&square, 8, 40}, {&bent, 30, 40}};
    svg_glyphs_t glyphs = {list, 2, 2, {false, 0, 0, 60, 50}};
    Document d = {0};
    add(&d, SIZE_MAX, NULL, 0);
    add(&d, 0, NULL, 0xff000000);
    d.nodes[1].glyphs = &glyphs;
    stroke(&d.nodes[1], 0xff2091de, 2);
    size_t baseline = l.live, start = l.allocations;
    svg_scene_t *s = NULL;
    CHECK(prepare_glyphs(c, &d, &s) == SVG_OK);
    size_t prepared = l.allocations - start;
    CHECK(svg_scene_release(c, s) == SVG_OK && l.live == baseline);
    for (size_t i = 1; i <= prepared; ++i) {
        l.fail = l.allocations + i;
        CHECK(prepare_glyphs(c, &d, &s) == SVG_NO_MEMORY && !s && !d.pins);
        CHECK(l.live == baseline);
        l.fail = 0;
    }
    CHECK(prepare_glyphs(c, &d, &s) == SVG_OK);
    uint32_t pixels[68 * 64];
    svg_render_target_t t = target(pixels);
    svg_render_options_t o = svg_render_options_default(os64_freetype_geometry_v1());
    size_t kept = l.live;
    start = l.allocations;
    CHECK(svg_scene_render(c, s, &o, &t, NULL) == SVG_OK);
    size_t rendered = l.allocations - start;
    for (size_t i = 1; i <= rendered; ++i) {
        l.fail = l.allocations + i;
        CHECK(svg_scene_render(c, s, &o, &t, NULL) == SVG_NO_MEMORY);
        CHECK(l.live == kept);
        l.fail = 0;
    }
    printf("Glyph failure sweeps: %zu preparation and %zu paint allocation positions\n", prepared,
           rendered);
    CHECK(svg_scene_release(c, s) == SVG_OK && !d.pins);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
/* A leaf of more glyphs than one batch holds (paint.c glyph_outlines) paints
 * what one path holding them paints, filled and stroked, and refuses each
 * allocation of its paint without a leak. */
static void glyph_batch_contracts(void)
{
    svg_glyph_outline_t square = {1, kSquare, 5};
    svg_glyph_t list[256];
    char d_text[256 * 48];
    size_t at = 0;
    for (size_t i = 0; i < 256; ++i) {
        double x = 1 + (double)(i % 16) * 4, y = 3 + (double)(i / 16) * 4;
        list[i] = (svg_glyph_t){&square, x, y};
        at += (size_t)snprintf(d_text + at, sizeof(d_text) - at, "M%g %gL%g %gL%g %gL%g %gZ", x,
                               y, x + 2, y, x + 2, y - 2, x, y - 2);
    }
    // Each square charged eleven (twice its five commands and one) against
    // a batch's quarter of the geometry limit: three batches.
    CHECK(256 * 11 > 2 * (OS64_GEOMETRY_COMMAND_MAX / 4));
    svg_glyphs_t glyphs = {list, 256, .5, {false, 0, 0, 64, 64}};
    uint32_t a[68 * 64], b[68 * 64];
    for (int stroked = 0; stroked < 2; ++stroked) {
        Document leaf = {0}, path = {0};
        add(&leaf, SIZE_MAX, NULL, 0);
        add(&leaf, 0, NULL, 0xff2060c0);
        leaf.nodes[1].glyphs = &glyphs;
        add(&path, SIZE_MAX, NULL, 0);
        add(&path, 0, d_text, 0xff2060c0);
        if (stroked) {
            stroke(&leaf.nodes[1], 0xc0e03010, .5);
            stroke(&path.nodes[1], 0xc0e03010, .5);
        }
        glyph_pixels(&leaf, a);
        glyph_pixels(&path, b);
        size_t inked = 0;
        for (size_t i = 0; i < 68 * 64; ++i) {
            CHECK(a[i] == b[i]);
            inked += (a[i] >> 24) && a[i] != 0xdeadbeef;
        }
        CHECK(inked >= 256 * 4);
    }
    /* A batch of spaces alone (each charged one, so a batch is that many)
     * paints nothing, and the square after it paints as its path does. */
    static svg_glyph_t lead[OS64_GEOMETRY_COMMAND_MAX / 4 + 1];
    svg_glyph_outline_t space = {3, NULL, 0};
    size_t nlead = sizeof(lead) / sizeof(lead[0]);
    for (size_t i = 0; i + 1 < nlead; ++i)
        lead[i] = (svg_glyph_t){&space, 4, 40};
    lead[nlead - 1] = (svg_glyph_t){&square, 8, 40};
    svg_glyphs_t led = {lead, nlead, 2, {false, 4, 32, 16, 40}};
    {
        Document leaf = {0}, path = {0};
        add(&leaf, SIZE_MAX, NULL, 0);
        add(&leaf, 0, NULL, 0xff2060c0);
        leaf.nodes[1].glyphs = &led;
        add(&path, SIZE_MAX, NULL, 0);
        add(&path, 0, "M8 40L16 40L16 32L8 32Z", 0xff2060c0);
        glyph_pixels(&leaf, a);
        glyph_pixels(&path, b);
        size_t inked = 0;
        for (size_t i = 0; i < 68 * 64; ++i) {
            CHECK(a[i] == b[i]);
            inked += (a[i] >> 24) && a[i] != 0xdeadbeef;
        }
        CHECK(inked >= 64);
    }
    Ledger l = {0};
    svg_context_t *c = create(&l);
    Document d = {0};
    add(&d, SIZE_MAX, NULL, 0);
    add(&d, 0, NULL, 0xff000000);
    d.nodes[1].glyphs = &glyphs;
    stroke(&d.nodes[1], 0xff2091de, .5);
    svg_scene_t *s = NULL;
    CHECK(prepare_glyphs(c, &d, &s) == SVG_OK);
    svg_render_target_t t = target(a);
    svg_render_options_t o = svg_render_options_default(os64_freetype_geometry_v1());
    size_t kept = l.live, start = l.allocations;
    CHECK(svg_scene_render(c, s, &o, &t, NULL) == SVG_OK);
    size_t rendered = l.allocations - start;
    for (size_t i = 1; i <= rendered; ++i) {
        l.fail = l.allocations + i;
        CHECK(svg_scene_render(c, s, &o, &t, NULL) == SVG_NO_MEMORY);
        CHECK(l.live == kept);
        l.fail = 0;
    }
    printf("Glyph batches: %zu paint allocation positions\n", rendered);
    CHECK(svg_scene_release(c, s) == SVG_OK && !d.pins);
    CHECK(svg_destroy(c) == SVG_OK && !l.live);
}
static void glyph_contracts(void)
{
    glyph_paint_contracts();
    glyph_batch_contracts();
    glyph_bounds_contracts();
    glyph_key_contracts();
    glyph_refusals();
    glyph_failure_sweeps();
}
