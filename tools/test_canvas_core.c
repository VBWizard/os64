#include <canvas/canvas.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define OK(x) CHECK((x) == CANVAS_OK)
typedef union { max_align_t align; size_t bytes; } Block;
typedef struct {
    size_t live, peak, calls, fail_at, budget;
    bool limit;
    canvas_context_t *reenter;
} Owner;
static os64_geometry_status_t alloc(void *arg, size_t bytes, void **out)
{
    Owner *o = arg;
    *out = NULL;
    if (o->reenter) CHECK(canvas_destroy(o->reenter) == CANVAS_BUSY);
    if (++o->calls == o->fail_at)
        return o->limit ? OS64_GEOMETRY_LIMIT : OS64_GEOMETRY_NO_MEMORY;
    if (o->budget && bytes > o->budget - o->live) return OS64_GEOMETRY_LIMIT;
    Block *p = malloc(sizeof(*p) + bytes);
    if (!p) return OS64_GEOMETRY_NO_MEMORY;
    p->bytes = bytes;
    o->live += bytes;
    if (o->peak < o->live) o->peak = o->live;
    *out = p + 1;
    return OS64_GEOMETRY_OK;
}
static void release(void *arg, void *p, size_t bytes)
{
    Owner *o = arg;
    if (o->reenter) CHECK(canvas_set_fill(o->reenter, 0) == CANVAS_BUSY);
    Block *b = (Block *)p - 1;
    CHECK(b->bytes == bytes && o->live >= bytes);
    o->live -= bytes;
    free(b);
}
static canvas_options_t options(Owner *o)
{ return canvas_options_default((os64_geometry_memory_t){o, alloc, release}); }
static canvas_bitmap_t bitmap(canvas_context_t *c)
{ canvas_bitmap_t v; OK(canvas_bitmap(c, &v)); return v; }
static canvas_state_t state(canvas_context_t *c)
{ canvas_state_t s; OK(canvas_state(c, &s)); return s; }
static void pixel(canvas_context_t *c, unsigned x, unsigned y, uint32_t expected)
{
    canvas_bitmap_t v = bitmap(c);
    CHECK(x < v.width && y < v.height);
    CHECK(v.pixels[y * (v.stride / 4) + x] == expected);
}
static void basics(void)
{
    Owner o = {0}; canvas_options_t opts = options(&o); canvas_context_t *c;
    OK(canvas_create(&opts, 4, 3, &c));
    CHECK(state(c).fill_argb == 0xff000000 && state(c).global_alpha == 1);
    for (unsigned i = 0; i < 12; ++i) CHECK(bitmap(c).pixels[i] == 0);
    OK(canvas_set_fill_rgb_alpha(c, 0xffffff, .5));
    CHECK(state(c).fill_alpha == .5 && state(c).fill_argb == 0x80ffffff);
    OK(canvas_save(c)); OK(canvas_set_fill(c, 0xff000000)); OK(canvas_restore(c));
    CHECK(state(c).fill_alpha == .5);
    CHECK(canvas_set_fill_rgb_alpha(c, 0, NAN) == CANVAS_BAD_ARGUMENT && state(c).fill_alpha == .5);
    OK(canvas_ack_damage(c));
    OK(canvas_set_fill(c, 0xffff0000));
    OK(canvas_fill_rect(c, 3, 2, -2, -1));
    pixel(c, 1, 1, 0xffff0000); pixel(c, 2, 1, 0xffff0000); pixel(c, 3, 1, 0);
    draw2d_damage_t d;
    OK(canvas_damage(c, &d)); CHECK(d.x0 == 1 && d.y0 == 1 && d.x1 == 3 && d.y1 == 2);
    OK(canvas_save(c)); OK(canvas_set_fill(c, 0xff0000ff)); OK(canvas_set_alpha(c, .5));
    OK(canvas_fill_rect(c, 1, 1, 1, 1)); pixel(c, 1, 1, 0xff7f0080);
    OK(canvas_restore(c)); CHECK(state(c).fill_argb == 0xffff0000 && state(c).global_alpha == 1);
    pixel(c, 1, 1, 0xff7f0080); /* Restoring state does not restore pixels. */
    OK(canvas_restore(c)); CHECK(state(c).fill_argb == 0xffff0000);
    OK(canvas_set_alpha(c, .25));
    const double invalid[] = {-1, 2, NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i) {
        OK(canvas_set_alpha(c, invalid[i])); CHECK(state(c).global_alpha == .25);
        OK(canvas_fill_rect(c, invalid[i], 0, 0, 1));
    }
    OK(canvas_set_alpha(c, 0)); OK(canvas_clear_rect(c, 1, 1, 1, 1)); pixel(c, 1, 1, 0);
    OK(canvas_save(c));
    const uint32_t *old = bitmap(c).pixels;
    size_t calls = o.calls;
    OK(canvas_reset(c, 4, 3)); CHECK(bitmap(c).pixels == old && o.calls == calls);
    CHECK(state(c).fill_argb == 0xff000000 && state(c).global_alpha == 1);
    OK(canvas_restore(c)); CHECK(state(c).global_alpha == 1);
    for (unsigned i = 0; i < 12; ++i) CHECK(bitmap(c).pixels[i] == 0);
    OK(canvas_damage(c, &d)); CHECK(d.x0 == 0 && d.y0 == 0 && d.x1 == 4 && d.y1 == 3);
    OK(canvas_reset(c, 0, 8)); CHECK(!bitmap(c).pixels && bitmap(c).height == 8);
    OK(canvas_fill_rect(c, -DBL_MAX, -DBL_MAX, DBL_MAX, DBL_MAX));
    OK(canvas_reset(c, 2, 2));
    OK(canvas_fill_rect(c, -1, -1, DBL_MAX, DBL_MAX));
    for (unsigned i = 0; i < 4; ++i) CHECK(bitmap(c).pixels[i] == 0xff000000);
    OK(canvas_reset(c, 2, 2));
    OK(canvas_set_fill(c, 0xffffffff)); OK(canvas_fill_rect(c, .5, .5, 1, 1));
    for (unsigned i = 0; i < 4; ++i) CHECK(bitmap(c).pixels[i] == 0x40404040);
    OK(canvas_clear_rect(c, 0, 0, .5, 1)); pixel(c, 0, 0, 0x20202020);
    OK(canvas_ack_damage(c));
    OK(canvas_fill_rect(c, NAN, 0, 1, 1)); OK(canvas_fill_rect(c, 0, 0, INFINITY, 1));
    OK(canvas_damage(c, &d)); CHECK(d.x1 == 0);
    OK(canvas_destroy(c)); CHECK(o.live == 0);
}
static void surfaces(void)
{
    uint32_t pixels[10];
    for (unsigned i = 0; i < 10; ++i) pixels[i] = 0x12345678;
    pixels[0] = pixels[1] = pixels[4] = pixels[5] = 0;
    draw2d_surface_t s = {pixels, 2, 2, 16, 24, DRAW2D_ARGB8_PREMULTIPLIED};
    draw2d_solid_t red = {0xffff0000}; draw2d_composite_t over = {DRAW2D_SOURCE_OVER, 65535};
    draw2d_damage_t d;
    CHECK(draw2d_surface_validate(&s) == DRAW2D_OK);
    CHECK(draw2d_paint_rect(&s, -1, -1, 4, 4, red, over, 3, &d) == DRAW2D_LIMIT);
    CHECK(pixels[0] == 0 && pixels[5] == 0 && d.x1 == 0);
    CHECK(draw2d_paint_rect(&s, -1, -1, 4, 4, red, over, 4, &d) == DRAW2D_OK);
    for (unsigned i = 0; i < 10; ++i)
        CHECK(pixels[i] == (i == 0 || i == 1 || i == 4 || i == 5 ? 0xffff0000 : 0x12345678));
    s.capacity = 23; CHECK(draw2d_surface_validate(&s) == DRAW2D_LIMIT);
    s.capacity = SIZE_MAX; s.stride = SIZE_MAX - 3; s.height = 3;
    CHECK(draw2d_surface_validate(&s) == DRAW2D_LIMIT);
    s.stride = 4; CHECK(draw2d_surface_validate(&s) == DRAW2D_BAD_ARGUMENT);
    s.stride = 16; s.height = 2; s.pixels = (char *)pixels + 1;
    CHECK(draw2d_surface_validate(&s) == DRAW2D_BAD_ARGUMENT);
    s.pixels = pixels; s.format = (draw2d_format_t)99;
    CHECK(draw2d_surface_validate(&s) == DRAW2D_UNSUPPORTED);
    s.format = DRAW2D_ARGB8_STRAIGHT;
    CHECK(draw2d_paint_rect(&s, 0, 0, 1, 1, red, over, 4, &d) == DRAW2D_UNSUPPORTED);
    s.width = 0; s.pixels = NULL; CHECK(draw2d_surface_validate(&s) == DRAW2D_OK);
    draw2d_pixel_t wide[2] = {{0}, {0}};
    s = (draw2d_surface_t){wide, 2, 1, sizeof(wide), sizeof(wide), DRAW2D_ARGB16_PREMULTIPLIED};
    CHECK(draw2d_paint_rect(&s, 0, 0, 2, 1, red, over, 2, &d) == DRAW2D_OK);
    CHECK(wide[0].a == 65535 && wide[1].r == 65535 && wide[1].b == 0);
    /* Exhaustive alpha products against a floating rational reference. */
    for (unsigned a = 0; a < 256; ++a)
        for (unsigned b = 0; b < 256; ++b) {
            unsigned ref = (unsigned)((double)(a * 257u) * (b * 257u) / 65535.0 + .5);
            CHECK(draw2d_multiply(a * 257u, b * 257u) == ref);
        }
}
static void repeated_blends(void)
{
    Owner o = {0}; canvas_options_t opts = options(&o); canvas_context_t *c;
    OK(canvas_create(&opts, 1, 1, &c));
    /* Independent straight-source equations, rounding retained channels each
     * draw. Vary both source color and alpha, including transparent ink. */
    uint32_t seed = 19;
    unsigned dest[4] = {0};
    for (unsigned step = 0; step < 10000; ++step) {
        seed = seed * 1664525u + 1013904223u;
        OK(canvas_set_fill(c, seed)); OK(canvas_fill_rect(c, 0, 0, 1, 1));
        double a = (seed >> 24) / 255.0;
        unsigned src[4] = {seed >> 24, (seed >> 16) & 255, (seed >> 8) & 255, seed & 255};
        uint32_t actual = bitmap(c).pixels[0];
        for (unsigned channel = 0; channel < 4; ++channel) {
            double value = (channel ? src[channel] * a : src[channel]) + dest[channel] * (1 - a);
            unsigned ref = (unsigned)(value + .5);
            unsigned got = (actual >> ((3-channel)*8)) & 255;
            CHECK(got + 1 >= ref && ref + 1 >= got);
            dest[channel] = got;
        }
        CHECK(((actual >> 16) & 255) <= (actual >> 24));
        CHECK(((actual >> 8) & 255) <= (actual >> 24));
        CHECK((actual & 255) <= (actual >> 24));
    }
    OK(canvas_destroy(c)); CHECK(!o.live);
}
static void failures(void)
{
    for (unsigned limit = 0; limit < 2; ++limit) {
        for (size_t fail = 1; fail <= 7; ++fail) {
            Owner o = {.fail_at = fail, .limit = limit};
            canvas_options_t opts = options(&o); canvas_context_t *c = NULL;
            canvas_status_t refused = limit ? CANVAS_LIMIT : CANVAS_NO_MEMORY;
            canvas_status_t result = canvas_create(&opts, 2, 2, &c);
            if (fail <= 2) { CHECK(result == refused && !c && !o.live); continue; }
            OK(result); o.reenter = c;
            OK(canvas_set_fill(c, 0xff00ff00)); OK(canvas_fill_rect(c, 0, 0, 2, 2));
            for (unsigned i = 0; i < 3; ++i) {
                result = canvas_save(c);
                CHECK(result == (o.calls == fail ? refused : CANVAS_OK));
            }
            canvas_bitmap_t before = bitmap(c);
            canvas_state_t old = state(c);
            result = canvas_reset(c, 3, 3);
            if (o.calls == fail) {
                CHECK(result == refused && bitmap(c).pixels == before.pixels && bitmap(c).width == 2);
                CHECK(state(c).fill_argb == old.fill_argb); pixel(c, 0, 0, 0xff00ff00);
            } else OK(result);
            canvas_stats_t stats; OK(canvas_stats(c, &stats));
            CHECK(stats.live_bytes == o.live && stats.peak_bytes == o.peak);
            OK(canvas_destroy(c)); o.reenter = NULL; CHECK(!o.live);
        }
    }
    Owner o = {0}; canvas_options_t opts = options(&o); canvas_context_t *c;
    opts.max_saved_states = 1; opts.max_draw_pixels = 1;
    OK(canvas_create(&opts, 2, 2, &c)); OK(canvas_ack_damage(c));
    OK(canvas_save(c)); CHECK(canvas_save(c) == CANVAS_LIMIT);
    CHECK(canvas_fill_rect(c, 0, 0, 2, 2) == CANVAS_LIMIT); pixel(c, 0, 0, 0);
    draw2d_damage_t d; OK(canvas_damage(c, &d)); CHECK(!d.x1);
    CHECK(canvas_reset(c, UINT32_MAX, 1) == CANVAS_LIMIT); CHECK(bitmap(c).width == 2);
    OK(canvas_destroy(c)); CHECK(!o.live);
    opts = options(&o); opts.max_bytes = 0;
    CHECK(canvas_create(&opts, 1, 1, &c) == CANVAS_LIMIT && !c);
    opts = options(&o); opts.max_dimension = UINT32_MAX; opts.max_pixels = UINT64_MAX;
    CHECK(canvas_create(&opts, UINT32_MAX, UINT32_MAX, &c) == CANVAS_LIMIT && !c);
    opts = options(&o); OK(canvas_create(&opts, 0, 0, &c));
    canvas_stats_t stats; OK(canvas_stats(c, &stats)); OK(canvas_destroy(c));
    opts.max_bytes = stats.live_bytes + 16;
    OK(canvas_create(&opts, 2, 2, &c));
    CHECK(canvas_reset(c, 3, 3) == CANVAS_LIMIT); CHECK(bitmap(c).width == 2);
    OK(canvas_reset(c, 2, 2)); OK(canvas_destroy(c)); CHECK(!o.live);
    CHECK(canvas_create(NULL, 1, 1, &c) == CANVAS_BAD_ARGUMENT);
    CHECK(canvas_save(NULL) == CANVAS_BAD_ARGUMENT); OK(canvas_destroy(NULL));
}
static void shared_owner(void)
{
    Owner o = {0}; canvas_options_t opts = options(&o);
    canvas_context_t *a, *b;
    OK(canvas_create(&opts, 2, 2, &a));
    size_t one = o.live;
    o.budget = 2 * one;
    OK(canvas_create(&opts, 2, 2, &b));
    OK(canvas_set_fill(a, 0xffabcdef)); OK(canvas_fill_rect(a, 0, 0, 2, 2));
    OK(canvas_ack_damage(a));
    CHECK(canvas_save(a) == CANVAS_LIMIT);
    CHECK(canvas_reset(a, 3, 3) == CANVAS_LIMIT);
    pixel(a, 0, 0, 0xffabcdef); pixel(b, 0, 0, 0);
    draw2d_damage_t d; OK(canvas_damage(a, &d)); CHECK(!d.x1);
    OK(canvas_destroy(b));
    OK(canvas_save(a));
    OK(canvas_reset(a, 1, 4)); /* Same allocation size, different dimensions. */
    CHECK(bitmap(a).width == 1 && bitmap(a).height == 4);
    pixel(a, 0, 3, 0); CHECK(state(a).fill_argb == 0xff000000);
    canvas_stats_t stats; OK(canvas_stats(a, &stats)); CHECK(!stats.saved_states);
    OK(canvas_destroy(a)); CHECK(!o.live);
}
static void pixels(void)
{
    Owner o = {0}; canvas_options_t opts = options(&o); canvas_context_t *c;
    OK(canvas_create(&opts, 3, 2, &c));
    uint8_t source[] = {255, 0, 0, 255, 0, 255, 0, 128, 255, 255, 255, 0,
                         1, 2, 3, 4, 0, 0, 255, 255, 0, 255, 255, 255};
    canvas_rgba8_t src = {source, 3, 2, 12, sizeof(source)};
    OK(canvas_set_alpha(c, 0)); OK(canvas_set_fill(c, 0));
    OK(canvas_put_pixels(c, &src, 0, 0, NULL));
    pixel(c, 0, 0, 0xffff0000); pixel(c, 1, 0, 0x80008000); pixel(c, 2, 0, 0);
    pixel(c, 1, 1, 0xff0000ff);
    uint8_t read[40]; memset(read, 0xa5, sizeof(read));
    canvas_rgba8_t dst = {read, 4, 2, 20, 36};
    OK(canvas_ack_damage(c)); OK(canvas_read_pixels(c, -1, 0, &dst));
    const uint8_t first[] = {0, 0, 0, 0, 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 0, 0};
    CHECK(!memcmp(read, first, sizeof(first)));
    for (unsigned i = 16; i < 20; ++i) CHECK(read[i] == 0xa5 && read[i+20] == 0xa5);
    draw2d_damage_t d; OK(canvas_damage(c, &d)); CHECK(!d.x1);
    OK(canvas_read_pixels(c, INT64_MIN, INT64_MAX, &dst));
    for (unsigned y = 0; y < 2; ++y)
        for (unsigned x = 0; x < 16; ++x) CHECK(!read[y * 20 + x]);
    dst.capacity = 35; memset(read, 0xa5, sizeof(read));
    CHECK(canvas_read_pixels(c, 0, 0, &dst) == CANVAS_LIMIT);
    for (unsigned i = 0; i < sizeof(read); ++i) CHECK(read[i] == 0xa5);
    canvas_bitmap_t v = bitmap(c);
    canvas_rgba8_t alias = {(uint8_t *)v.pixels, v.width, v.height, v.stride, v.capacity};
    CHECK(canvas_read_pixels(c, 0, 0, &alias) == CANVAS_BAD_ARGUMENT);
    CHECK(canvas_put_pixels(c, &alias, 0, 0, NULL) == CANVAS_BAD_ARGUMENT);
    OK(canvas_reset(c, 3, 2)); OK(canvas_ack_damage(c));
    draw2d_damage_t dirty = {1, 0, 3, 1};
    OK(canvas_put_pixels(c, &src, -1, 1, &dirty));
    pixel(c, 0, 1, 0x80008000); pixel(c, 1, 1, 0); pixel(c, 2, 1, 0);
    OK(canvas_damage(c, &d)); CHECK(d.x0 == 0 && d.y0 == 1 && d.x1 == 2 && d.y1 == 2);
    OK(canvas_ack_damage(c));
    OK(canvas_put_pixels(c, &src, INT64_MIN, INT64_MAX, NULL));
    dirty = (draw2d_damage_t){UINT32_MAX, 0, UINT32_MAX, UINT32_MAX};
    OK(canvas_put_pixels(c, &src, 0, 0, &dirty));
    OK(canvas_damage(c, &d)); CHECK(!d.x1);
    OK(canvas_destroy(c)); CHECK(!o.live);
    opts.max_draw_pixels = 1;
    OK(canvas_create(&opts, 3, 2, &c));
    CHECK(canvas_put_pixels(c, &src, 0, 0, NULL) == CANVAS_LIMIT); pixel(c, 0, 0, 0);
    dirty = (draw2d_damage_t){0, 0, 1, 1};
    OK(canvas_put_pixels(c, &src, 0, 0, &dirty)); pixel(c, 0, 0, 0xffff0000);
    dst.capacity = sizeof(read);
    CHECK(canvas_read_pixels(c, 0, 0, &dst) == CANVAS_LIMIT);
    OK(canvas_destroy(c)); CHECK(!o.live);
}
/* Sparse paths must not shade or dirty uncovered pixels when transparent
 * source leaves the destination alone. COPY and the other clearing operators
 * still process the clip outside the path. */
static uint32_t counted_paint(void *opaque, double x, double y)
{
    size_t *calls = opaque;
    CHECK(x >= 0 && x < 4 && y >= 0 && y < 3);
    ++*calls;
    return 0xff804020;
}
static void sparse_paint(void)
{
    for (unsigned op = DRAW2D_SOURCE_OVER; op <= DRAW2D_LIGHTER; ++op)
        for (unsigned wide = 0; wide < 2; ++wide) {
            bool clears = op == DRAW2D_SOURCE_IN || op == DRAW2D_SOURCE_OUT ||
                op == DRAW2D_DESTINATION_IN || op == DRAW2D_DESTINATION_ATOP || op == DRAW2D_COPY;
            uint32_t narrow[12]; draw2d_pixel_t pixels[12];
            uint8_t coverage[12] = {0}, clip[12];
            coverage[6] = 255;
            for (size_t i = 0; i < 12; ++i) {
                narrow[i] = 0x80402010; pixels[i] = draw2d_unpack(narrow[i]); clip[i] = 255;
            }
            clip[0] = 0;
            draw2d_surface_t surface = {wide ? (void *)pixels : (void *)narrow, 4, 3,
                wide ? 4 * sizeof(*pixels) : 4 * sizeof(*narrow),
                wide ? sizeof(pixels) : sizeof(narrow),
                wide ? DRAW2D_ARGB16_PREMULTIPLIED : DRAW2D_ARGB8_PREMULTIPLIED};
            size_t calls = 0;
            draw2d_shader_t shader = {&calls, counted_paint};
            draw2d_damage_t damage;
            CHECK(draw2d_paint_shader(&surface, coverage, clip, 12, &shader,
                (draw2d_composite_t){op, 65535}, 12, &damage) == DRAW2D_OK);
            CHECK(calls == (op == DRAW2D_CLEAR ? 0 : clears ? 11 : 1));
            for (size_t i = 0; i < 12; ++i) if (i != 6) {
                uint32_t expected = clears && i != 0 ? 0 : 0x80402010;
                if (wide) {
                    draw2d_pixel_t want = draw2d_unpack(expected);
                    CHECK(!memcmp(&pixels[i], &want, sizeof(want)));
                } else CHECK(narrow[i] == expected);
            }
            CHECK(damage.x0 == (clears ? 0u : 2u) && damage.y0 == (clears ? 0u : 1u));
            CHECK(damage.x1 == (clears ? 4u : 3u) && damage.y1 == (clears ? 3u : 2u));
            memset(clip, 0, sizeof(clip)); calls = 0;
            CHECK(draw2d_paint_shader(&surface, coverage, clip, 12, &shader,
                (draw2d_composite_t){op, 65535}, 12, &damage) == DRAW2D_OK);
            CHECK(!calls && !damage.x1 && !damage.y1);
        }
}
#include "test_draw2d_texels.inc"
/* Exercise flat runs and changes of just one blend input, plus holes,
 * partial edges, padding and empty rows. Damage follows the mask even
 * when zero source alpha or global opacity leaves the pixels unchanged. */
static void solid_mask_oracle(void)
{
    enum { W = 263, H = 8, STRIDE = W + 3, N = STRIDE * H };
    uint32_t fast[N], reference[N];
    uint8_t coverage[W*H] = {0}, clip[W*H];
    for (unsigned x = 0; x < 256; ++x) {
        coverage[W + 2 + x] = x;
        coverage[2*W + 2 + x] = 255;
        coverage[3*W + 5 + x] = x % 11 ? 127 : 0;
        coverage[4*W + 1 + x] = 1 + (x / 16) * 16;
        coverage[5*W + 3 + x] = x % 2 ? 255 : 73;
    }
    coverage[6*W + W-1] = 254;
    for (unsigned i = 0; i < W*H; ++i) clip[i] = i * 13;
    draw2d_surface_t d = {fast,W,H,STRIDE*4,sizeof(fast),DRAW2D_ARGB8_PREMULTIPLIED};
    draw2d_surface_t ref = d;
    ref.pixels = reference;
    uint16_t opacity[] = {0, 1, 18341, 32768, 65534, 65535};
    for (unsigned a = 0; a < 256; ++a)
    for (unsigned k = 0; k < sizeof(opacity)/sizeof(*opacity); ++k)
    for (unsigned form = 0; form < 3; ++form) {
        draw2d_solid_t solid = {(a << 24) | 0x23baf1u};
        draw2d_composite_t op = {form == 2 ? DRAW2D_COPY : DRAW2D_SOURCE_OVER, opacity[k]};
        const uint8_t *cl = form == 1 ? clip : NULL;
        for (unsigned i = 0; i < N; ++i) {
            unsigned y = i / STRIDE;
            fast[i] = y == 1 || y == 4 ? 0x7f501020u :
                      y == 5 ? (i % 256) * 0x01010101u :
                      y == 3 ? 0xff056000u + i / 9 : 0xff000000u | (i * 7919u & 0xffffff);
        }
        memcpy(reference, fast, sizeof(fast));
        draw2d_damage_t got;
        CHECK(draw2d_paint_mask(&d, coverage, cl, W*H, solid, op, W*H, &got) == DRAW2D_OK);
        draw2d_damage_t want = draw2d_paint_general(&ref, coverage, cl, solid, op, NULL, NULL, 0, 0, false);
        CHECK(!memcmp(fast, reference, sizeof(fast)));
        CHECK(got.x0 == want.x0 && got.y0 == want.y0 && got.x1 == want.x1 && got.y1 == want.y1);
    }
    draw2d_damage_t damage;
    draw2d_solid_t solid = {0xff334455};
    draw2d_composite_t over = {DRAW2D_SOURCE_OVER, 65535};
    CHECK(draw2d_paint_mask(&d, coverage, NULL, W*H-1, solid, over, W*H, &damage) == DRAW2D_LIMIT);
    CHECK(draw2d_paint_mask(&d, coverage, NULL, W*H, solid, over, W*H-1, NULL) == DRAW2D_LIMIT);
    memset(coverage, 0, sizeof(coverage));
    CHECK(draw2d_paint_mask(&d, coverage, NULL, W*H, solid, over, W*H, &damage) == DRAW2D_OK);
    CHECK(!damage.x0 && !damage.x1 && !damage.y0 && !damage.y1);
    CHECK(!memcmp(fast, reference, sizeof(fast)));
    /* The 8-bit shortcut must leave wide destinations and shader calls
     * to the general loop, even with no clip. */
    draw2d_pixel_t wide[2] = {{0}};
    d = (draw2d_surface_t){wide,2,1,sizeof(wide),sizeof(wide),DRAW2D_ARGB16_PREMULTIPLIED};
    coverage[0] = 255; coverage[1] = 115;
    CHECK(draw2d_paint_mask(&d, coverage, NULL, 2, solid, over, 2, NULL) == DRAW2D_OK);
    draw2d_pixel_t partial = draw2d_color(solid.argb,65535,115*257);
    CHECK(draw2d_pack(wide[0]) == solid.argb && !memcmp(&wide[1],&partial,sizeof(partial)));
    d = (draw2d_surface_t){fast,2,1,8,8,DRAW2D_ARGB8_PREMULTIPLIED};
    size_t calls = 0;
    draw2d_shader_t shader = {&calls, counted_paint};
    CHECK(draw2d_paint_shader(&d, coverage, NULL, 2, &shader, over, 2, NULL) == DRAW2D_OK);
    CHECK(calls == 2 && fast[0] == 0xff804020);
}

/* Compare pixels, row padding and damage against the general sampler. */
static void scaled_image_oracle(void)
{
    enum { W = 101, H = 15, STRIDE = W + 3, SHEET_W = 90 };
    uint32_t sheet[9][SHEET_W + 2], fast[H][STRIDE], reference[H][STRIDE];
    uint8_t coverage[H * W];
    uint32_t seed = 311;
    for (unsigned y = 0; y < 9; y++) {
        for (unsigned x = 0; x < SHEET_W + 2; x++) {
            seed = seed * 1664525u + 1013904223u;
            uint32_t pixel = seed;
            if (x < 2) pixel = 0xff197bc4u;
            else if (x < 4) pixel = 0x8735451fu;
            else if (x < 7) pixel &= 0xffffffu;
            else if (x >= 32 && x < 64) pixel = 0xff123400u + y * 529u;
            else if (x >= 64 && x != 79) pixel = 0x00342312u;
            sheet[y][x] = pixel;
        }
    }
    static const struct { os64_geometry_map_t map; uint32_t ox, oy; } cases[] = {
        {{1,0,0,1,0,0},0,0}, {{.375,0,0,.6,-1.125,-.125},3,2},
        {{-.5,0,0,-.875,15.25,14.75},2,4}, {{3.75,0,0,.25,-12,2},0,0},
        {{1,0,0,.5,0,.25},0,0}, {{-1,0,0,.5,96,.25},0,0},
        {{0,0,0,0,7.875,3.125},9,8}, {{1,0,0,1,1e150,-1e150},0,0},
        {{1,0,0,1,-4294967289.25,-4294967293.75},UINT32_MAX,UINT32_MAX},
    };
    for (unsigned size = 0; size < 3; size++) {
        draw2d_image_t image = {.surface={sheet,size == 1 ? 1 : SHEET_W,size == 2 ? 1 : 9,
            sizeof(sheet[0]),sizeof(sheet),DRAW2D_ARGB8_STRAIGHT},.smoothing=true};
        for (size_t k = 0; k < sizeof(cases)/sizeof(cases[0]); k++) {
            image.device_to_source = cases[k].map;
            for (unsigned mask = 0; mask < 4; mask++) {
                for (unsigned y = 0; y < H; y++) {
                    for (unsigned x = 0; x < STRIDE; x++)
                        fast[y][x] = 0xc0317220u + x + y;
                    for (unsigned x = 0; x < W; x++) {
                        uint8_t value = 0;
                        if (mask == 1) value = 255;
                        if (mask == 2 && x > 1 && y > 0 && x < W-1 && y < H-2)
                            value = (uint8_t)(x*47+y*19);
                        if (mask == 3 && x % 17 != 0)
                            value = x % 23 == 0 ? 128 : 255;
                        coverage[y*W+x] = value;
                    }
                }
                memcpy(reference, fast, sizeof(fast));
                draw2d_surface_t dest = {fast,W,H,sizeof(fast[0]),sizeof(fast),DRAW2D_ARGB8_PREMULTIPLIED};
                draw2d_composite_t over = {DRAW2D_SOURCE_OVER,65535};
                draw2d_damage_t got, want;
                CHECK(draw2d_paint_image_at(&dest,coverage,NULL,sizeof(coverage),&image,
                    cases[k].ox,cases[k].oy,over,W*H,&got)==DRAW2D_OK);
                dest.pixels = reference;
                want = draw2d_paint_general(&dest,coverage,NULL,(draw2d_solid_t){0},over,&image,
                                             NULL,cases[k].ox,cases[k].oy,false);
                CHECK(!memcmp(fast,reference,sizeof(fast)));
                CHECK(got.x0==want.x0 && got.x1==want.x1 && got.y0==want.y0 && got.y1==want.y1);
            }
        }
    }
}
#include "test_draw2d_blur.inc"
#include "test_draw2d_rect.inc"
// canvas_bitmap_t.revision: a value no canvas has had before at every
// reset and every draw that changes a pixel — the kept canvas pictures'
// key (yonder's canvas_keep.h) — and the same value while nothing is drawn.
// What the path renderer draws (fills, strokes, images, shadows, another
// composite operator) is held to it in test_canvas_paths.c.
static void revisions(void)
{
    Owner o = {0}; canvas_options_t opts = options(&o); canvas_context_t *c, *d;
    OK(canvas_create(&opts, 8, 8, &c));
    uint64_t seen[16]; int n = 0;
    seen[n++] = bitmap(c).revision;
    CHECK(seen[0] != 0);
#define CHANGED() do { uint64_t r = bitmap(c).revision; for (int i = 0; i < n; ++i) CHECK(r != seen[i]); seen[n++] = r; } while (0)
    OK(canvas_set_fill_rgb_alpha(c, 0xff0000, 1)); OK(canvas_fill_rect(c, 1, 1, 3, 3)); CHANGED();
    OK(canvas_clear_rect(c, 0, 0, 2, 2)); CHANGED();
    uint8_t source[] = {9, 8, 7, 255, 1, 2, 3, 255};
    canvas_rgba8_t src = {source, 2, 1, 8, sizeof(source)};
    OK(canvas_put_pixels(c, &src, 5, 5, NULL)); CHANGED();
    OK(canvas_reset(c, 8, 8)); CHANGED();
    // Nothing drawn: a rectangle of no area, a state change, a read.
    uint64_t still = bitmap(c).revision;
    OK(canvas_fill_rect(c, 3, 3, 0, 0)); OK(canvas_set_fill_rgb_alpha(c, 0x123456, 1)); OK(canvas_ack_damage(c));
    CHECK(bitmap(c).revision == still);
    // Another canvas never shares one.
    OK(canvas_create(&opts, 8, 8, &d));
    uint64_t other = bitmap(d).revision;
    for (int i = 0; i < n; ++i) CHECK(other != seen[i]);
#undef CHANGED
    OK(canvas_destroy(d)); OK(canvas_destroy(c));
}

int main(void)
{
    basics(); surfaces(); repeated_blends(); failures(); shared_owner(); pixels(); sparse_paint(); solid_mask_oracle(); scaled_image_oracle(); texel_oracle(); shared_blur(); rectangle_spans(); rectangle_blend_table(); revisions();
    printf("Canvas core: %zu assertions passed (pixels, rounding, bounds, state, reset, refusal, ownership)\n", checks);
    return 0;
}
