// scale.c — a picture into its box (scale.h).

#include "scale.h"

#include "os64/mem.h"
#include "os64/str.h"

static int64_t max64(int64_t a, int64_t b)
{
    return a > b ? a : b;
}

static int64_t min64(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

// One channel of `s` over `d` at alpha `a` (0..255), rounded.
static uint32_t over(uint32_t s, uint32_t d, uint32_t a)
{
    return (s * a + d * (255 - a) + 127) / 255;
}

// One source pixel onto one destination pixel, by its alpha.
static void put(uint32_t *out, uint32_t p, bool premultiplied)
{
    uint32_t a = p >> 24;
    if (a == 0)
        return;
    if (a == 255) {
        *out = p;
        return;
    }
    uint32_t d = *out;
    if (premultiplied) {
        *out = 0xff000000u |
            ((((p >> 16) & 255) + (((d >> 16) & 255) * (255-a) + 127) / 255) << 16) |
            ((((p >> 8) & 255) + (((d >> 8) & 255) * (255-a) + 127) / 255) << 8) |
            ((p & 255) + ((d & 255) * (255-a) + 127) / 255);
        return;
    }
    *out = 0xff000000u | over((p >> 16) & 0xff, (d >> 16) & 0xff, a) << 16 |
           over((p >> 8) & 0xff, (d >> 8) & 0xff, a) << 8 | over(p & 0xff, d & 0xff, a);
}

// `v` modulo `m` for m > 0, never negative.
static uint32_t wrap(int64_t v, uint32_t m)
{
    int64_t r = v % (int64_t)m;
    return (uint32_t)(r < 0 ? r + m : r);
}

// Which of `n` source pixels lands at `u` of a copy `size` across: the one
// whose span covers u's middle, floor((u + 1/2) * n / size).
static uint32_t source_at(uint32_t u, uint32_t n, int32_t size)
{
    return (uint32_t)(((int64_t)u * 2 + 1) * n / ((int64_t)size * 2));
}

// Where `u` of a copy `size` across falls among `n` source pixels, between
// pixel *i and the next at *f of 256: (u + 1/2) * n / size - 1/2, each end
// held to the picture's edge pixel.
static void between(uint32_t u, uint32_t n, int32_t size, uint32_t *i, uint32_t *f)
{
    double s = ((double)u + 0.5) * n / size - 0.5;
    if (s <= 0) {
        *i = 0;
        *f = 0;
    } else if (s >= n - 1) {
        *i = n - 1;
        *f = 0;
    } else {
        *i = (uint32_t)s;
        *f = (uint32_t)((s - *i) * 256 + 0.5);
        if (*f == 256) {
            (*i)++;
            *f = 0;
        }
    }
}

// THE COLUMNS AND THE ROWS. Where a copy's column falls in the source
// depends on the column alone, and a row's on the row alone, so a walk
// works each out once — a column for every row, a row for every column of
// a run — and mixes from them at every pixel: the same pixels as asking at
// each, without two divisions a pixel. The columns are worked SCALE_COLUMNS
// at a time, every row taken across them before the next run; each pixel
// is its own, so the order changes none.
#define SCALE_COLUMNS 256

// A smoothed copy's column or row: the source pixel before it, the one after
// (the edge pixel again past the last), and the weight of the one after,
// of 256 (between).
typedef struct {
    uint32_t i, next, f;
} Tap;

static Tap tap_at(uint32_t u, uint32_t n, int32_t size)
{
    Tap t;
    between(u, n, size, &t.i, &t.f);
    t.next = t.i + 1 < n ? t.i + 1 : t.i;
    return t;
}

// Each horizontal weight sums with its complement to 256, so the red and
// blue sums fit in separate 16-bit halves. Keep that precision through
// the vertical mix and round once to match the four-weight sum.
static uint32_t mix_opaque(const uint32_t p[4], uint32_t fx, uint32_t fy)
{
    uint32_t left = 256 - fx, top = 256 - fy;
    uint32_t upper = (p[0] & 0xff00ff) * left + (p[1] & 0xff00ff) * fx;
    uint32_t lower = (p[2] & 0xff00ff) * left + (p[3] & 0xff00ff) * fx;
    uint32_t red = (upper >> 16) * top + (lower >> 16) * fy;
    uint32_t blue = (upper & 65535) * top + (lower & 65535) * fy;
    uint32_t upper_g = ((p[0] >> 8) & 255) * left + ((p[1] >> 8) & 255) * fx;
    uint32_t lower_g = ((p[2] >> 8) & 255) * left + ((p[3] >> 8) & 255) * fx;
    uint32_t green = upper_g * top + lower_g * fy;
    return 0xff000000u | ((red + 32768) & 0xff0000) |
           (((green + 32768) >> 16) << 8) | ((blue + 32768) >> 16);
}

static uint32_t mix_alpha(const uint32_t p[4], uint32_t fx, uint32_t fy, bool premultiplied)
{
    const uint32_t w[4] = {(256 - fx) * (256 - fy), fx * (256 - fy), (256 - fx) * fy, fx * fy};
    if (premultiplied) {
        // Two channels to a word, each in a 32-bit half: a weight is at
        // most 65536 and a channel 255, so four weighted channels sum
        // below 2^26 and neither half carries into the other — the same
        // sums as one channel at a time, in half the multiplies.
        uint64_t ar = 0, gb = 0;
        for (int k = 0; k < 4; k++) {
            uint64_t x = p[k];
            ar += ((x >> 24) << 32 | ((x >> 16) & 0xff)) * w[k];
            gb += (((x >> 8) & 0xff) << 32 | (x & 0xff)) * w[k];
        }
        uint32_t a = (uint32_t)(ar >> 32);
        if (a == 0)
            return 0;
        return ((a + 32768) >> 16) << 24 | (((uint32_t)ar + 32768) >> 16) << 16 |
               (((uint32_t)(gb >> 32) + 32768) >> 16) << 8 | (((uint32_t)gb + 32768) >> 16);
    }
    // A straight source's colours are weighed by their alphas, and the sum
    // divided by the alphas' again.
    uint64_t a = 0, red = 0, g = 0, b = 0;
    for (int k = 0; k < 4; k++) {
        uint64_t wa = (uint64_t)w[k] * (p[k] >> 24);
        a += wa;
        red += wa * ((p[k] >> 16) & 0xff);
        g += wa * ((p[k] >> 8) & 0xff);
        b += wa * (p[k] & 0xff);
    }
    if (a == 0)
        return 0;
    return (uint32_t)((a + 32768) >> 16) << 24 | (uint32_t)((red + a / 2) / a) << 16 |
           (uint32_t)((g + a / 2) / a) << 8 | (uint32_t)((b + a / 2) / a);
}

// Mix the two source rows at column `c` with vertical weight `fy`.
// The four colours are weighed by their alphas for
// a straight source, or directly for a premultiplied source. The result
// retains the source alpha convention.
static inline uint32_t mix(const uint32_t *top, const uint32_t *bottom, Tap c, uint32_t fy, bool premultiplied)
{
    const uint32_t p[4] = {top[c.i], top[c.next], bottom[c.i], bottom[c.next]};
    // The four weights sum to 65536. A constant neighborhood reproduces
    // its pixel exactly, with zero alpha yielding transparent black.
    if (p[0] == p[1] && p[0] == p[2] && p[0] == p[3])
        return p[0] >> 24 ? p[0] : 0;
    if (((p[0] & p[1] & p[2] & p[3]) >> 24) == 255)
        return mix_opaque(p, c.f, fy);
    return mix_alpha(p, c.f, fy, premultiplied);
}

void yonder_tile_picture(uint32_t *dst, uint32_t pitch, os64_gui_rect_t clip, os64_gui_rect_t area,
                         os64_gui_rect_t tile, bool repeat_x, bool repeat_y, bool smooth,
                         const uint32_t *src, uint32_t sw, uint32_t sh)
{
    if (area.w <= 0 || area.h <= 0 || tile.w <= 0 || tile.h <= 0 || sw == 0 || sh == 0)
        return;
    // Edges add in 64 bits, as yonder_draw_picture's do: a box's area may
    // reach as far as an int32_t says.
    int32_t x0 = (int32_t)max64(area.x, clip.x), y0 = (int32_t)max64(area.y, clip.y);
    int32_t x1 = (int32_t)min64((int64_t)area.x + area.w, (int64_t)clip.x + clip.w);
    int32_t y1 = (int32_t)min64((int64_t)area.y + area.h, (int64_t)clip.y + clip.h);
    // An axis that does not repeat has its one copy, where the tile is.
    if (!repeat_x) {
        x0 = (int32_t)max64(x0, tile.x);
        x1 = (int32_t)min64(x1, (int64_t)tile.x + tile.w);
    }
    if (!repeat_y) {
        y0 = (int32_t)max64(y0, tile.y);
        y1 = (int32_t)min64(y1, (int64_t)tile.y + tile.h);
    }
    // A copy at the picture's own size steps through its row; a scaled one
    // shows the source pixel each column lands on, or, smoothed, what the
    // four round it make — each column worked out once for all the rows.
    bool own = (uint32_t)tile.w == sw;
    smooth = smooth && !(own && (uint32_t)tile.h == sh);
    Tap taps[SCALE_COLUMNS];
    uint32_t at[SCALE_COLUMNS];
    for (int32_t cx = x0; cx < x1; cx += SCALE_COLUMNS) {
        int32_t n = x1 - cx < SCALE_COLUMNS ? x1 - cx : SCALE_COLUMNS;
        uint32_t u = wrap((int64_t)cx - tile.x, (uint32_t)tile.w);
        for (int32_t k = 0; k < n; k++) {
            if (smooth)
                taps[k] = tap_at(u, sw, tile.w);
            else
                at[k] = own ? u : source_at(u, sw, tile.w);
            if (++u == (uint32_t)tile.w)
                u = 0;
        }
        for (int32_t y = y0; y < y1; y++) {
            uint32_t v = wrap((int64_t)y - tile.y, (uint32_t)tile.h);
            uint32_t *out = dst + (uint64_t)y * pitch + cx;
            if (smooth) {
                Tap r = tap_at(v, sh, tile.h);
                const uint32_t *top = src + (uint64_t)r.i * sw;
                const uint32_t *bottom = src + (uint64_t)r.next * sw;
                for (int32_t k = 0; k < n; k++)
                    put(&out[k], mix(top, bottom, taps[k], r.f, false), false);
            } else {
                const uint32_t *row = src + (uint64_t)source_at(v, sh, tile.h) * sw;
                for (int32_t k = 0; k < n; k++)
                    put(&out[k], row[at[k]], false);
            }
        }
    }
}

// A vertically enlarged canvas uses the same source row in several
// destination rows. Keep two horizontally filtered rows for this run of
// columns. Consecutive source rows occupy opposite slots, including when
// the bottom row of one pair becomes the top of the next.
//
// SSE2 is part of the x86-64 target. Use the compiler's vector types and
// builtins because the target lacks the stdlib.h included by <emmintrin.h>.
typedef char ChannelBytes __attribute__((vector_size(16)));
typedef uint16_t Channels __attribute__((vector_size(16)));
typedef short SignedChannels __attribute__((vector_size(16)));
typedef int Sums __attribute__((vector_size(16)));
typedef uint32_t Pixels __attribute__((vector_size(16), aligned(1), may_alias));

typedef struct {
    SignedChannels pairs[SCALE_COLUMNS / 2];
    const uint32_t *source;
} FilteredRow;

static inline Channels expand_pair(uint32_t x, uint32_t y)
{
    ChannelBytes pixels = (ChannelBytes)(Pixels){x, y, 0, 0};
    return (Channels)__builtin_shufflevector(pixels, (ChannelBytes){0},
        0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
}

static const SignedChannels *filter_row(FilteredRow *slot, const uint32_t *src,
                                         const Tap *taps, const Channels *weights, int32_t n)
{
    if (slot->source != src) {
        slot->source = src;
        for (int32_t k = 0; k < n; k += 2) {
            Channels a = expand_pair(src[taps[k].i], src[taps[k + 1].i]);
            Channels b = expand_pair(src[taps[k].next], src[taps[k + 1].next]);
            // Unsigned lanes compute 256*a + fx*(b-a) modulo 65536.
            // The result is in [0,65280]. Center it for signed pmaddwd.
            Channels sum = (a << 8) + (b - a) * weights[k / 2];
            slot->pairs[k / 2] = (SignedChannels)(sum ^ 32768u);
        }
    }
    return slot->pairs;
}

static inline SignedChannels vertical_pair(SignedChannels a, SignedChannels b, SignedChannels weights)
{
    SignedChannels lo = __builtin_shufflevector(a, b, 0, 8, 1, 9, 2, 10, 3, 11);
    SignedChannels hi = __builtin_shufflevector(a, b, 4, 12, 5, 13, 6, 14, 7, 15);
    // Restore the center (32768 * 256) and round the four-tap sum once.
    Sums x = (__builtin_ia32_pmaddwd128(lo, weights) + 0x808000) >> 16;
    Sums y = (__builtin_ia32_pmaddwd128(hi, weights) + 0x808000) >> 16;
    return __builtin_ia32_packssdw128(x, y);
}

// Repeated rows in opaque artwork can reuse the final horizontal
// interpolation. Bound the scan by the output width to avoid excess work
// when a reduction in width steps over much of the source.
static bool same_opaque_row(const uint32_t *a, const uint32_t *b, uint32_t n)
{
    Pixels different = {0};
    Pixels opaque = {~0u, ~0u, ~0u, ~0u};
    uint32_t i = 0;
    for (; i + 4 <= n; i += 4) {
        Pixels p = *(const Pixels *)(a + i);
        different |= p ^ *(const Pixels *)(b + i);
        opaque &= p;
    }
    if (__builtin_ia32_pmovmskb128((ChannelBytes)((different | (~opaque >> 24)) == 0)) != 0xffff)
        return false;
    for (; i < n; ++i)
        if (a[i] != b[i] || (a[i] >> 24) != 255)
            return false;
    return true;
}

// Keep the two rows and their weights off the native-size copy's stack.
static __attribute__((noinline)) void enlarge_canvas(
    uint32_t *dst, uint32_t pitch, int32_t n, int32_t height, const uint32_t *src,
    size_t stride, uint32_t sh, int32_t bh, uint32_t first_y, const Tap *taps)
{
    FilteredRow rows[2];
    rows[0].source = rows[1].source = NULL;
    int32_t full = n - n % 4;
    Channels weights[SCALE_COLUMNS / 2];
    for (int32_t k = 0; k < full; k += 2) {
        uint16_t a = taps[k].f, b = taps[k + 1].f;
        weights[k / 2] = (Channels){a, a, a, a, b, b, b, b};
    }
    uint32_t first = taps[0].i, width = taps[n - 1].next - first + 1;
    const uint32_t *last_top = NULL, *last_bottom = NULL;
    bool repeat = false;
    for (int32_t y = 0; y < height; ++y) {
        Tap r = tap_at(first_y + y, sh, bh);
        const uint32_t *top = src + (size_t)r.i * stride;
        const uint32_t *bottom = src + (size_t)r.next * stride;
        uint32_t *out = dst + (size_t)y * pitch;
        // Two equal opaque rows make the vertical weight irrelevant.
        // Reuse the preceding output when both pairs have that property
        // and share a row. Translucency could expose a different backdrop.
        bool reuse = repeat && (last_top == top || last_bottom == top);
        if (top != last_top) {
            repeat = width <= (uint32_t)n && same_opaque_row(top + first, bottom + first, width);
            last_top = top;
            last_bottom = bottom;
        }
        if (repeat && reuse) {
            const uint32_t *prev = out - pitch;
            for (int32_t k = 0; k < full; k += 4)
                *(Pixels *)(out + k) = *(const Pixels *)(prev + k);
            for (int32_t k = full; k < n; ++k)
                out[k] = prev[k];
            continue;
        }
        const SignedChannels *a = filter_row(&rows[r.i & 1], top, taps, weights, full);
        const SignedChannels *b = filter_row(&rows[r.next & 1], bottom, taps, weights, full);
        short fy = r.f, inv = 256 - fy;
        SignedChannels wy = {inv, fy, inv, fy, inv, fy, inv, fy};
        for (int32_t k = 0; k < full; k += 4) {
            SignedChannels lo = vertical_pair(a[k / 2], b[k / 2], wy);
            SignedChannels hi = vertical_pair(a[k / 2 + 1], b[k / 2 + 1], wy);
            Pixels p = (Pixels)__builtin_ia32_packuswb128(lo, hi);
            // Store four opaque pixels directly. For the rest put()
            // skips rounded zero alpha even with stray colour channels.
            if (__builtin_ia32_pmovmskb128((ChannelBytes)((p >> 24) == 255)) == 0xffff)
                *(Pixels *)(out + k) = p;
            else {
                put(out + k, p[0], true);
                put(out + k + 1, p[1], true);
                put(out + k + 2, p[2], true);
                put(out + k + 3, p[3], true);
            }
        }
        for (int32_t k = full; k < n; ++k)
            put(out + k, mix(top, bottom, taps[k], r.f, true), true);
    }
}

bool yonder_draw_surface(uint32_t *dst, uint32_t pitch, os64_gui_rect_t clip, os64_gui_rect_t box,
                          bool smooth, const draw2d_surface_t *source)
{
    if (!source || (source->format != DRAW2D_ARGB8_PREMULTIPLIED && source->format != DRAW2D_ARGB8_STRAIGHT) ||
        draw2d_surface_validate(source) != DRAW2D_OK) return false;
    const uint32_t *src = source->pixels;
    uint32_t sw = source->width, sh = source->height;
    size_t stride = source->stride / sizeof(uint32_t);
    bool premultiplied = source->format == DRAW2D_ARGB8_PREMULTIPLIED;
    if (box.w <= 0 || box.h <= 0 || sw == 0 || sh == 0)
        return true;
    bool own = (uint32_t)box.w == sw && (uint32_t)box.h == sh;
    smooth = smooth && !own;
    // Edges are added in 64 bits: a picture may be as wide as an int32_t
    // says (a width of 1000000% three tables deep), and its box need not
    // start at zero. What is walked is cut to `clip`, a real surface's.
    int32_t x0 = (int32_t)max64(box.x, clip.x), y0 = (int32_t)max64(box.y, clip.y);
    int32_t x1 = (int32_t)min64((int64_t)box.x + box.w, (int64_t)clip.x + clip.w);
    int32_t y1 = (int32_t)min64((int64_t)box.y + box.h, (int64_t)clip.y + clip.h);
    // At native size the pixel centers coincide: each row is walked
    // directly, with nothing to work out.
    if (own) {
        for (int32_t y = y0; y < y1; y++) {
            const uint32_t *row = src + (uint64_t)((int64_t)y - box.y) * stride;
            uint32_t *out = dst + (uint64_t)y * pitch;
            for (int32_t x = x0; x < x1; x++)
                put(&out[x], row[(size_t)((int64_t)x - box.x)], premultiplied);
        }
        return true;
    }
    Tap taps[SCALE_COLUMNS];
    uint32_t at[SCALE_COLUMNS];
    for (int32_t cx = x0; cx < x1; cx += SCALE_COLUMNS) {
        int32_t n = x1 - cx < SCALE_COLUMNS ? x1 - cx : SCALE_COLUMNS;
        for (int32_t k = 0; k < n; k++) {
            uint32_t u = (uint32_t)((int64_t)cx + k - box.x);
            if (smooth)
                taps[k] = tap_at(u, sw, box.w);
            else    // the source column whose span covers this one's middle
                at[k] = (uint32_t)(((int64_t)u * 2 + 1) * sw / ((int64_t)box.w * 2));
        }
        if (smooth && premultiplied && (uint32_t)box.h > sh && n >= 4 && y1 > y0) {
            enlarge_canvas(dst + (size_t)y0 * pitch + cx, pitch, n, y1 - y0, src, stride, sh, box.h,
                           (uint32_t)((int64_t)y0 - box.y), taps);
            continue;
        }
        for (int32_t y = y0; y < y1; y++) {
            uint32_t v = (uint32_t)((int64_t)y - box.y);
            uint32_t *out = dst + (uint64_t)y * pitch + cx;
            if (smooth) {
                Tap r = tap_at(v, sh, box.h);
                const uint32_t *top = src + (uint64_t)r.i * stride;
                const uint32_t *bottom = src + (uint64_t)r.next * stride;
                for (int32_t k = 0; k < n; k++)
                    put(&out[k], mix(top, bottom, taps[k], r.f, premultiplied), premultiplied);
            } else {
                // The source row whose span covers the middle of this one:
                // floor((v + 1/2) * sh / box.h), in integers.
                const uint32_t *row = src + (uint64_t)(((int64_t)v * 2 + 1) * sh / ((int64_t)box.h * 2)) * stride;
                for (int32_t k = 0; k < n; k++)
                    put(&out[k], row[at[k]], premultiplied);
            }
        }
    }
    return true;
}

bool yonder_scale_part(uint32_t *out, uint32_t pitch, os64_gui_rect_t part, int32_t bw, int32_t bh,
                       const draw2d_surface_t *source)
{
    if (!source || (source->format != DRAW2D_ARGB8_PREMULTIPLIED && source->format != DRAW2D_ARGB8_STRAIGHT) ||
        draw2d_surface_validate(source) != DRAW2D_OK || bw <= 0 || bh <= 0 || source->width == 0 ||
        source->height == 0 || part.x < 0 || part.y < 0 || part.w < 0 || part.h < 0 ||
        (int64_t)part.x + part.w > bw || (int64_t)part.y + part.h > bh)
        return false;
    const uint32_t *src = source->pixels;
    uint32_t sw = source->width, sh = source->height;
    size_t stride = source->stride / sizeof(uint32_t);
    bool premultiplied = source->format == DRAW2D_ARGB8_PREMULTIPLIED;
    Tap taps[SCALE_COLUMNS];
    for (int32_t cx = 0; cx < part.w; cx += SCALE_COLUMNS) {
        int32_t n = part.w - cx < SCALE_COLUMNS ? part.w - cx : SCALE_COLUMNS;
        for (int32_t k = 0; k < n; k++)
            taps[k] = tap_at((uint32_t)(part.x + cx + k), sw, bw);
        for (int32_t y = 0; y < part.h; y++) {
            Tap r = tap_at((uint32_t)(part.y + y), sh, bh);
            const uint32_t *top = src + (uint64_t)r.i * stride;
            const uint32_t *bottom = src + (uint64_t)r.next * stride;
            uint32_t *row = out + (uint64_t)y * pitch + cx;
            for (int32_t k = 0; k < n; k++)
                row[k] = mix(top, bottom, taps[k], r.f, premultiplied);
        }
    }
    return true;
}

void yonder_lay_scaled(uint32_t *dst, const uint32_t *px, int32_t n, bool premultiplied)
{
    for (int32_t k = 0; k < n; k++)
        put(&dst[k], px[k], premultiplied);
}

void yonder_draw_picture(uint32_t *dst, uint32_t pitch, os64_gui_rect_t clip, os64_gui_rect_t box,
                         bool smooth, const uint32_t *src, uint32_t sw, uint32_t sh)
{
    if ((uint64_t)sw * sh > SIZE_MAX / sizeof(uint32_t)) return;
    draw2d_surface_t source = {(void *)src, sw, sh, (size_t)sw * 4, (size_t)sw * sh * 4,
                                DRAW2D_ARGB8_STRAIGHT};
    (void)yonder_draw_surface(dst, pitch, clip, box, smooth, &source);
}

void yonder_picture_kept_size(uint32_t nw, uint32_t nh, uint32_t dw, uint32_t dh, uint32_t *kw,
                              uint32_t *kh)
{
    if (nw == 0 || nh == 0 || dw == 0 || dh == 0) {
        *kw = nw;
        *kh = nh;
        return;
    }
    uint64_t w, h;
    if ((uint64_t)dw * nh >= (uint64_t)dh * nw) {
        w = dw;
        h = ((uint64_t)nh * dw + nw - 1) / nw;
    } else {
        h = dh;
        w = ((uint64_t)nw * dh + nh - 1) / nh;
    }
    *kw = w < nw ? (uint32_t)w : nw;
    *kh = h < nh ? (uint32_t)h : nh;
}

bool yonder_reduce_picture(const uint32_t *src, uint32_t sw, uint32_t sh, uint32_t *dst,
                           uint32_t dw, uint32_t dh)
{
    if (sw == 0 || sh == 0 || dw == 0 || dh == 0 || dw > sw || dh > sh)
        return false;
    // Measured in 1/dw of a source column and 1/dh of a source row, source
    // pixel i spans [i * dw, (i + 1) * dw) and output pixel o spans
    // [o * sw, (o + 1) * sw): every overlap is a whole number, and every
    // output pixel's weights add to sw * sh. A row's sums: weight times
    // alpha, then that times each colour, which stay within 64 bits for
    // any picture of fewer than 2^28 pixels.
    uint64_t *sum = os64_calloc((size_t)dw * 4, sizeof(*sum));
    if (sum == NULL)
        return false;
    uint64_t total = (uint64_t)sw * sh;
    for (uint32_t oy = 0; oy < dh; oy++) {
        os64_memset(sum, 0, (size_t)dw * 4 * sizeof(*sum));
        uint64_t y0 = (uint64_t)oy * sh, y1 = y0 + sh;
        for (uint64_t sy = y0 / dh; sy * dh < y1; sy++) {
            uint64_t top = sy * dh > y0 ? sy * dh : y0;
            uint64_t bottom = (sy + 1) * dh < y1 ? (sy + 1) * dh : y1;
            uint64_t wy = bottom - top;
            const uint32_t *row = src + sy * sw;
            for (uint32_t ox = 0; ox < dw; ox++) {
                uint64_t x0 = (uint64_t)ox * sw, x1 = x0 + sw;
                uint64_t *s = sum + (size_t)ox * 4;
                for (uint64_t sx = x0 / dw; sx * dw < x1; sx++) {
                    uint64_t left = sx * dw > x0 ? sx * dw : x0;
                    uint64_t right = (sx + 1) * dw < x1 ? (sx + 1) * dw : x1;
                    uint32_t p = row[sx];
                    uint64_t wa = (right - left) * wy * (p >> 24);
                    s[0] += wa;
                    s[1] += wa * ((p >> 16) & 0xff);
                    s[2] += wa * ((p >> 8) & 0xff);
                    s[3] += wa * (p & 0xff);
                }
            }
        }
        uint32_t *out = dst + (uint64_t)oy * dw;
        for (uint32_t ox = 0; ox < dw; ox++) {
            const uint64_t *s = sum + (size_t)ox * 4;
            uint64_t a = s[0];
            out[ox] = a == 0 ? 0
                             : (uint32_t)((a + total / 2) / total) << 24 |
                                   (uint32_t)((s[1] + a / 2) / a) << 16 |
                                   (uint32_t)((s[2] + a / 2) / a) << 8 | (uint32_t)((s[3] + a / 2) / a);
        }
    }
    os64_free(sum);
    return true;
}
