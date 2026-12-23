#include "paint_internal.h"
#include <math.h>

static size_t pixel_size(draw2d_format_t format)
{
    return format == DRAW2D_ARGB16_PREMULTIPLIED ? sizeof(draw2d_pixel_t) : sizeof(uint32_t);
}
draw2d_status_t draw2d_surface_validate(const draw2d_surface_t *s)
{
    if (!s)
        return DRAW2D_BAD_ARGUMENT;
    if (s->format != DRAW2D_ARGB8_PREMULTIPLIED && s->format != DRAW2D_ARGB16_PREMULTIPLIED &&
        s->format != DRAW2D_ARGB8_STRAIGHT)
        return DRAW2D_UNSUPPORTED;
    if (!s->width || !s->height)
        return DRAW2D_OK;
    size_t unit = pixel_size(s->format);
    size_t alignment = s->format == DRAW2D_ARGB16_PREMULTIPLIED ? _Alignof(draw2d_pixel_t)
                                                             : _Alignof(uint32_t);
    if (!s->pixels || (uintptr_t)s->pixels % alignment || s->stride % alignment)
        return DRAW2D_BAD_ARGUMENT;
    if (s->width > SIZE_MAX / unit)
        return DRAW2D_LIMIT;
    size_t row = (size_t)s->width * unit;
    if (s->stride < row)
        return DRAW2D_BAD_ARGUMENT;
    if (s->height > 1 && s->stride > (SIZE_MAX - row) / (s->height - 1))
        return DRAW2D_LIMIT;
    if ((size_t)(s->height - 1) * s->stride + row > s->capacity)
        return DRAW2D_LIMIT;
    return DRAW2D_OK;
}
static double min(double a, double b) { return a < b ? a : b; }
static double max(double a, double b) { return a > b ? a : b; }

draw2d_status_t draw2d_paint_rect(const draw2d_surface_t *s, double x, double y,
                                 double width, double height, draw2d_solid_t source,
                                 draw2d_composite_t composite, uint64_t max_pixels,
                                 draw2d_damage_t *damage)
{
    if (damage)
        *damage = (draw2d_damage_t){0};
    draw2d_status_t status = draw2d_surface_validate(s);
    if (status != DRAW2D_OK)
        return status;
    if (s->format == DRAW2D_ARGB8_STRAIGHT ||
        (composite.operation != DRAW2D_SOURCE_OVER && composite.operation != DRAW2D_CLEAR))
        return DRAW2D_UNSUPPORTED;
    if (!s->width || !s->height || !isfinite(x) || !isfinite(y) || !isfinite(width) ||
        !isfinite(height) || !width || !height)
        return DRAW2D_OK;
    if (composite.operation == DRAW2D_SOURCE_OVER && (!composite.opacity || !(source.argb >> 24)))
        return DRAW2D_OK;
    /* Finite endpoints may overflow to infinity; clipping precedes integer
     * conversion, so enormous rectangles can still cover a bounded bitmap. */
    double right = x + width, bottom = y + height;
    double left = max(0, min(x, right)), top = max(0, min(y, bottom));
    right = min(s->width, max(x, right));
    bottom = min(s->height, max(y, bottom));
    if (right <= left || bottom <= top)
        return DRAW2D_OK;
    uint32_t x0 = (uint32_t)left, y0 = (uint32_t)top;
    uint32_t x1 = (uint32_t)right, y1 = (uint32_t)bottom;
    if (right > x1) ++x1;
    if (bottom > y1) ++y1;
    if ((uint64_t)(x1 - x0) * (y1 - y0) > max_pixels)
        return DRAW2D_LIMIT;
    /* Interior pixels share full coverage and one premultiplied source color.
     * Clear and opaque source-over also avoid reading the destination. Keep
     * fractional edges on the coverage path to preserve its rounding order. */
    bool replace = composite.operation == DRAW2D_CLEAR ||
        (composite.opacity == 65535 && (source.argb >> 24) == 255);
    uint32_t replacement = composite.operation == DRAW2D_CLEAR ? 0 : source.argb;
    draw2d_pixel_t wide_replacement = draw2d_unpack(replacement);
    draw2d_pixel_t solid = draw2d_color(source.argb, composite.opacity, 65535);
    /* A large 8-bit span has just 256 possible destination values per
     * channel. Tabulate the existing wide blend and pack rounding once;
     * small fills avoid paying for the table. Fractional edges stay below. */
    uint32_t blend[4][256];
    bool tabulated = !replace && s->format == DRAW2D_ARGB8_PREMULTIPLIED &&
        (right - ceil(left)) * (bottom - ceil(top)) >= 1024 &&
        right - ceil(left) >= 1 && bottom - ceil(top) >= 1;
    if (tabulated) {
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t packed = draw2d_pack(draw2d_over(solid, draw2d_unpack(i * 0x01010101u)));
            blend[0][i] = packed & 0xff000000u;
            blend[1][i] = packed & 0x00ff0000u;
            blend[2][i] = packed & 0x0000ff00u;
            blend[3][i] = packed & 0x000000ffu;
        }
    }
    for (uint32_t py = y0; py < y1; ++py) {
        unsigned char *row = (unsigned char *)s->pixels + (size_t)py * s->stride;
        double cy = min(bottom, (double)py + 1) - max(top, py);
        for (uint32_t px = x0; px < x1;) {
            if (cy == 1 && px >= left && (double)px + 1 <= right) {
                uint32_t end = (uint32_t)right;
                if (replace && s->format == DRAW2D_ARGB16_PREMULTIPLIED) {
                    while (px < end) ((draw2d_pixel_t *)row)[px++] = wide_replacement;
                } else if (replace) {
                    while (px < end) ((uint32_t *)row)[px++] = replacement;
                } else if (s->format == DRAW2D_ARGB16_PREMULTIPLIED) {
                    while (px < end) {
                        ((draw2d_pixel_t *)row)[px] = draw2d_over(solid, ((draw2d_pixel_t *)row)[px]);
                        ++px;
                    }
                } else if (tabulated) {
                    while (px < end) {
                        uint32_t dest = ((uint32_t *)row)[px];
                        ((uint32_t *)row)[px++] = blend[0][dest >> 24] |
                            blend[1][(dest >> 16) & 255] |
                            blend[2][(dest >> 8) & 255] | blend[3][dest & 255];
                    }
                } else {
                    while (px < end) {
                        ((uint32_t *)row)[px] = draw2d_pack(draw2d_over(solid, draw2d_unpack(((uint32_t *)row)[px])));
                        ++px;
                    }
                }
                continue;
            }
            double cx = min(right, (double)px + 1) - max(left, px);
            uint16_t coverage = (uint16_t)(cx * cy * 65535 + .5);
            draw2d_pixel_t dest = s->format == DRAW2D_ARGB16_PREMULTIPLIED
                                      ? ((draw2d_pixel_t *)row)[px]
                                      : draw2d_unpack(((uint32_t *)row)[px]);
            draw2d_pixel_t result = composite.operation == DRAW2D_CLEAR
                ? draw2d_scale(dest, 65535 - coverage)
                : draw2d_over(draw2d_color(source.argb, composite.opacity, coverage), dest);
            if (s->format == DRAW2D_ARGB16_PREMULTIPLIED)
                ((draw2d_pixel_t *)row)[px] = result;
            else
                ((uint32_t *)row)[px] = draw2d_pack(result);
            ++px;
        }
    }
    if (damage)
        *damage = (draw2d_damage_t){x0, y0, x1, y1};
    return DRAW2D_OK;
}

static uint16_t add(uint16_t a, uint16_t b)
{ uint32_t n=(uint32_t)a+b; return n>65535?65535:(uint16_t)n; }
static draw2d_pixel_t sum(draw2d_pixel_t a, draw2d_pixel_t b)
{ return (draw2d_pixel_t){add(a.a,b.a),add(a.r,b.r),add(a.g,b.g),add(a.b,b.b)}; }
static draw2d_pixel_t composite_pixel(draw2d_pixel_t s, draw2d_pixel_t d, draw2d_operator_t op)
{
    uint16_t fs=65535,fd=65535;
    switch(op) {
    case DRAW2D_SOURCE_OVER: return draw2d_over(s,d);
    case DRAW2D_DESTINATION_OUT: fs=0;fd=65535-s.a;break;
    case DRAW2D_SOURCE_IN: fs=d.a;fd=0;break;
    case DRAW2D_SOURCE_OUT: fs=65535-d.a;fd=0;break;
    case DRAW2D_SOURCE_ATOP: fs=d.a;fd=65535-s.a;break;
    case DRAW2D_DESTINATION_OVER: fs=65535-d.a;break;
    case DRAW2D_DESTINATION_IN: fs=0;fd=s.a;break;
    case DRAW2D_DESTINATION_ATOP: fs=65535-d.a;fd=s.a;break;
    case DRAW2D_COPY: fd=0;break;
    case DRAW2D_XOR: fs=65535-d.a;fd=65535-s.a;break;
    case DRAW2D_LIGHTER: break;
    default: return d;
    }
    return sum(draw2d_scale(s,fs),draw2d_scale(d,fd));
}
draw2d_pixel_t draw2d_blend_pixel(draw2d_pixel_t s,draw2d_pixel_t d,draw2d_operator_t op,uint16_t clip)
{
    draw2d_pixel_t r=composite_pixel(s,d,op);
    return clip==65535?r:sum(draw2d_scale(r,clip),draw2d_scale(d,65535-clip));
}
static draw2d_pixel_t read_texel(const uint8_t *row, uint32_t x, draw2d_format_t format)
{
    if (format == DRAW2D_ARGB16_PREMULTIPLIED) return ((const draw2d_pixel_t *)row)[x];
    uint32_t p = ((const uint32_t *)row)[x];
    return format == DRAW2D_ARGB8_STRAIGHT ? draw2d_color(p, 65535, 65535) : draw2d_unpack(p);
}
static draw2d_pixel_t image_pixel(const draw2d_surface_t *s, double x, double y)
{
    uint32_t px=x<0?0:x>=s->width?s->width-1:(uint32_t)x;
    uint32_t py=y<0?0:y>=s->height?s->height-1:(uint32_t)y;
    const unsigned char *row=(const unsigned char *)s->pixels+(size_t)py*s->stride;
    return read_texel(row, px, s->format);
}
static draw2d_pixel_t interpolate(draw2d_pixel_t a,draw2d_pixel_t b,double t)
{
    return (draw2d_pixel_t){a.a+(b.a-a.a)*t+.5,a.r+(b.r-a.r)*t+.5,
                            a.g+(b.g-a.g)*t+.5,a.b+(b.b-a.b)*t+.5};
}
static draw2d_pixel_t sample(const draw2d_image_t *image,double x,double y)
{
    const os64_geometry_map_t *m=&image->device_to_source;
    double sx=m->a*x+m->c*y+m->tx,sy=m->b*x+m->d*y+m->ty;
    /* Map admission bounds the complete target, including uncovered pixels. */
    if(!image->smoothing)return image_pixel(&image->surface,floor(sx),floor(sy));
    sx-=.5;sy-=.5;
    double ix=floor(sx),iy=floor(sy);
    draw2d_pixel_t top=interpolate(image_pixel(&image->surface,ix,iy),image_pixel(&image->surface,ix+1,iy),sx-ix);
    draw2d_pixel_t bottom=interpolate(image_pixel(&image->surface,ix,iy+1),image_pixel(&image->surface,ix+1,iy+1),sx-ix);
    return interpolate(top,bottom,sy-iy);
}
typedef struct {
    uint32_t first, second;
    double fraction;
} SampleAxis;

/* Outside the sheet both bilinear taps clamp to the same texel. Clamp
 * before converting so even a large finite translation is representable. */
static SampleAxis sample_axis(double center, uint32_t extent)
{
    double p = center - .5;
    if (p <= 0)
        return (SampleAxis){0, 0, 0};
    uint32_t last = extent - 1;
    if (p >= last)
        return (SampleAxis){last, last, 0};
    uint32_t first = (uint32_t)p;
    return (SampleAxis){first, first + 1, p - first};
}

static draw2d_pixel_t straight_pixel(uint32_t argb)
{
    /* Expanding both bytes by 257 and multiplying over 65535 reduces to
     * round(channel_byte * expanded_alpha / 255). */
    uint32_t alpha = (argb >> 24) * 257;
    return (draw2d_pixel_t){alpha, (((argb >> 16) & 255) * alpha + 127) / 255,
                            (((argb >> 8) & 255) * alpha + 127) / 255,
                            ((argb & 255) * alpha + 127) / 255};
}

/* The source rows are immutable. On a flat horizontal span, the vertical
 * interpolation gives the same color at every destination x in the span. */
static bool flat_rows(const uint32_t *top, const uint32_t *bottom, uint32_t lo, uint32_t hi)
{
    uint32_t upper = top[lo], lower = bottom[lo];
    for (uint32_t i = lo; i < hi; ++i)
        if (top[i + 1] != upper || bottom[i + 1] != lower)
            return false;
    return true;
}

/* Mixed spans retain the horizontal-then-vertical rounding of sample(). */
static void paint_image_span(uint32_t *row, const uint8_t *mask, uint32_t first, uint32_t end,
                             const uint32_t *top, const uint32_t *bottom, const SampleAxis *columns,
                             double fraction_y)
{
    for (uint32_t i = first; i < end; ++i) {
        if (!mask[i]) continue;
        SampleAxis sx = columns[i];
        uint32_t tl = top[sx.first], tr = top[sx.second];
        uint32_t bl = bottom[sx.first], br = bottom[sx.second];
        if (((tl | tr | bl | br) >> 24) == 0)
            continue;
        draw2d_pixel_t color;
        if (tl == tr && tl == bl && tl == br) {
            if (mask[i] == 255 && (tl >> 24) == 255) {
                row[i] = tl;
                continue;
            }
            color = straight_pixel(tl);
        } else if (tl == tr && bl == br) {
            color = interpolate(straight_pixel(tl), straight_pixel(bl), fraction_y);
        } else if (tl == bl && tr == br) {
            color = interpolate(straight_pixel(tl), straight_pixel(tr), sx.fraction);
        } else {
            draw2d_pixel_t upper = interpolate(straight_pixel(tl), straight_pixel(tr), sx.fraction);
            draw2d_pixel_t lower = interpolate(straight_pixel(bl), straight_pixel(br), sx.fraction);
            color = interpolate(upper, lower, fraction_y);
        }
        if (mask[i] != 255)
            color = draw2d_scale(color, (uint16_t)mask[i] * 257);
        if (color.a != 65535)
            color = draw2d_over(color, draw2d_unpack(row[i]));
        row[i] = draw2d_pack(color);
    }
}

static void paint_scaled_over(const draw2d_surface_t *dest, const uint8_t *coverage,
                              const draw2d_image_t *image, uint32_t origin_x, uint32_t origin_y,
                              bool row_coverage, draw2d_damage_t *damage)
{
    enum { SPAN = 32 };
    uint8_t full[SPAN];
    for (unsigned i = 0; i < SPAN; ++i) full[i] = 255;
    const draw2d_surface_t *src = &image->surface;
    const os64_geometry_map_t *map = &image->device_to_source;
    draw2d_damage_t touched = {dest->width, dest->height, 0, 0};
    for (uint32_t x = 0; x < dest->width;) {
        uint32_t count = dest->width - x < SPAN ? dest->width - x : SPAN;
        SampleAxis columns[SPAN];
        for (uint32_t i = 0; i < count; ++i)
            columns[i] = sample_axis(map->a * ((double)origin_x + x + i + .5) + map->tx, src->width);
        /* The axis map is monotone even for a reflection. Limit the probe
         * by destination work when a reduction jumps across a large sheet. */
        uint32_t lo = columns[map->a < 0 ? count - 1 : 0].first;
        uint32_t hi = columns[map->a < 0 ? 0 : count - 1].second;
        for (uint32_t y = 0; y < dest->height; ++y) {
            uint8_t repeated[SPAN];
            const uint8_t *mask;
            uint32_t first = 0, end = count;
            if (row_coverage) {
                uint8_t value = coverage[y];
                if (!value) continue;
                mask = full;
                if (value != 255) {
                    for (unsigned i = 0; i < SPAN; ++i) repeated[i] = value;
                    mask = repeated;
                }
            } else {
                mask = coverage + (size_t)y * dest->width + x;
                while (first < end && !mask[first]) ++first;
                if (first == end) continue;
                while (!mask[end - 1]) --end;
            }
            if (x + first < touched.x0) touched.x0 = x + first;
            if (x + end > touched.x1) touched.x1 = x + end;
            if (y < touched.y0) touched.y0 = y;
            if (y + 1 > touched.y1) touched.y1 = y + 1;

            SampleAxis sy = sample_axis(map->d * ((double)origin_y + y + .5) + map->ty, src->height);
            const uint8_t *base = src->pixels;
            const uint32_t *top = (const uint32_t *)(base + (size_t)sy.first * src->stride);
            const uint32_t *bottom = (const uint32_t *)(base + (size_t)sy.second * src->stride);
            uint32_t *row = (uint32_t *)((uint8_t *)dest->pixels + (size_t)y * dest->stride) + x;
            if (count >= 8 && hi - lo <= 2 * count && flat_rows(top, bottom, lo, hi)) {
                uint32_t upper = top[lo], lower = bottom[lo];
                if (((upper | lower) >> 24) == 0)
                    continue;
                if (((upper & lower) >> 24) == 255) {
                    uint32_t packed = upper == lower ? upper :
                        draw2d_pack(interpolate(draw2d_unpack(upper), draw2d_unpack(lower), sy.fraction));
                    if (mask == full) {
                        for (uint32_t i = 0; i < count; ++i) row[i] = packed;
                        continue;
                    }
                    while (first < end && mask[first] == 255)
                        row[first++] = packed;
                }
            }
            paint_image_span(row, mask, first, end, top, bottom, columns, sy.fraction);
        }
        x += count;
    }
    if (damage && touched.x1)
        *damage = touched;
}
draw2d_image_route_t draw2d_image_route(draw2d_format_t dest, const draw2d_image_t *image,
                                        draw2d_composite_t op, bool clipped)
{
    const os64_geometry_map_t *m = &image->device_to_source;
    if (m->b != 0 || m->c != 0)
        return DRAW2D_IMAGE_GENERAL;
    bool over = !clipped && dest == DRAW2D_ARGB8_PREMULTIPLIED &&
                op.operation == DRAW2D_SOURCE_OVER && op.opacity == 65535;
    /* Within this translation range the device center (two uint32_t
     * coordinates added in double, plus .5) keeps its exact half pixel.
     * Both bilinear fractions are zero, even at the clamped edges. */
    if (!image->smoothing ||
        (m->a == 1 && m->d == 1 && fabs(m->tx) <= 0x1p31 && fabs(m->ty) <= 0x1p31 &&
         floor(m->tx) == m->tx && floor(m->ty) == m->ty)) {
        if (over && image->surface.format != DRAW2D_ARGB16_PREMULTIPLIED)
            return DRAW2D_IMAGE_TEXEL_STORE;
        return DRAW2D_IMAGE_TEXEL_BLEND;
    }
    return over && image->surface.format == DRAW2D_ARGB8_STRAIGHT
        ? DRAW2D_IMAGE_SCALED : DRAW2D_IMAGE_GENERAL;
}

/* Nearest and aligned bilinear sampling agree here. Clamp before the
 * unsigned conversion, which floors the remaining nonnegative centers. */
static uint32_t texel_index(double center, uint32_t extent)
{
    if (center <= 0) return 0;
    if (center >= extent) return extent - 1;
    return (uint32_t)center;
}

static void store_texels(uint32_t *dst, const uint32_t *src, const uint32_t *columns,
                         uint32_t count, bool straight, const uint8_t *mask, uint8_t repeated)
{
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t cv = mask ? mask[i] : repeated;
        if (!cv) continue;
        uint32_t p = src[columns[i]];
        if (cv == 255 && (p >> 24) == 255) {
            dst[i] = p;
            continue;
        }
        /* Premultiplied pixels with stray color at zero alpha still
         * contribute those channels in the general loop. */
        if (!p || (straight && !(p >> 24))) continue;
        draw2d_pixel_t color = straight ? draw2d_color(p, 65535, 65535) : draw2d_unpack(p);
        dst[i] = draw2d_pack(draw2d_over(draw2d_scale(color, cv * 257), draw2d_unpack(dst[i])));
    }
}

static void paint_texels(const draw2d_surface_t *dest, const uint8_t *coverage, const uint8_t *clip,
                         const draw2d_image_t *image, uint32_t origin_x, uint32_t origin_y,
                         draw2d_composite_t op, bool row_coverage, bool store, draw2d_damage_t *damage)
{
    const draw2d_surface_t *src = &image->surface;
    const os64_geometry_map_t *map = &image->device_to_source;
    bool bounded = draw2d_zero_coverage_preserves_destination(op.operation);
    draw2d_damage_t touched = {dest->width, dest->height, 0, 0};
    enum { SPAN = 256 };
    for (uint32_t x = 0; x < dest->width;) {
        uint32_t count = dest->width - x < SPAN ? dest->width - x : SPAN;
        uint32_t columns[SPAN];
        for (uint32_t i = 0; i < count; ++i)
            columns[i] = texel_index(map->a * ((double)origin_x + x + i + .5) + map->tx, src->width);
        for (uint32_t y = 0; y < dest->height; ++y) {
            size_t at = (size_t)y * dest->width + x;
            const uint8_t *mask = row_coverage ? NULL : coverage + at;
            uint8_t repeated = row_coverage ? coverage[y] : 0;
            if (row_coverage && bounded && !repeated) continue;
            uint32_t sy = texel_index(map->d * ((double)origin_y + y + .5) + map->ty, src->height);
            const uint8_t *source = (const uint8_t *)src->pixels + (size_t)sy * src->stride;
            uint8_t *row = (uint8_t *)dest->pixels + (size_t)y * dest->stride;
            uint32_t first = 0, end = count;
            if (store) {
                if (mask) {
                    while (first < end && !mask[first]) ++first;
                    if (first == end) continue;
                    while (!mask[end - 1]) --end;
                }
                store_texels((uint32_t *)row + x + first, (const uint32_t *)source,
                             columns + first, end - first, src->format == DRAW2D_ARGB8_STRAIGHT,
                             mask ? mask + first : NULL, repeated);
            } else {
                first = count;
                end = 0;
                for (uint32_t i = 0; i < count; ++i) {
                    uint16_t cv = (mask ? mask[i] : repeated) * 257;
                    uint16_t cl = clip ? clip[at + i] * 257 : 65535;
                    if (!cl || (bounded && !cv)) continue;
                    if (!end) first = i;
                    end = i + 1;
                    uint32_t px = x + i;
                    bool wide = dest->format == DRAW2D_ARGB16_PREMULTIPLIED;
                    draw2d_pixel_t d = wide ? ((draw2d_pixel_t *)row)[px] : draw2d_unpack(((uint32_t *)row)[px]);
                    draw2d_pixel_t r;
                    if (op.operation == DRAW2D_CLEAR) {
                        r = draw2d_scale(d, 65535 - cv);
                        if (cl != 65535) r = sum(draw2d_scale(r, cl), draw2d_scale(d, 65535 - cl));
                    } else {
                        draw2d_pixel_t p = read_texel(source, columns[i], src->format);
                        r = draw2d_blend_pixel(draw2d_scale(draw2d_scale(p, op.opacity), cv), d, op.operation, cl);
                    }
                    if (wide) ((draw2d_pixel_t *)row)[px] = r;
                    else ((uint32_t *)row)[px] = draw2d_pack(r);
                }
                if (!end) continue;
            }
            /* Damage follows coverage and clip, including transparent skips. */
            if (x + first < touched.x0) touched.x0 = x + first;
            if (x + end > touched.x1) touched.x1 = x + end;
            if (y < touched.y0) touched.y0 = y;
            if (y + 1 > touched.y1) touched.y1 = y + 1;
        }
        x += count;
    }
    if (damage && touched.x1) *damage = touched;
}

draw2d_damage_t draw2d_paint_general(const draw2d_surface_t *s, const uint8_t *coverage,
    const uint8_t *clip, draw2d_solid_t source, draw2d_composite_t op, const draw2d_image_t *image,
    const draw2d_shader_t *shader, uint32_t origin_x, uint32_t origin_y, bool row_coverage)
{
    /* With these operators zero shape coverage preserves the destination.
     * Other operators must still clear pixels outside the shape, within the
     * clip. Avoid both shading and writing the sparse path's empty coverage. */
    bool bounded=draw2d_zero_coverage_preserves_destination(op.operation);
    draw2d_damage_t touched={s->width,s->height,0,0};
    for(uint32_t y=0;y<s->height;++y) {
        unsigned char *row=(unsigned char *)s->pixels+(size_t)y*s->stride;
        for(uint32_t x=0;x<s->width;++x) {
            size_t at=(size_t)y*s->width+x;
            uint16_t cv=(uint16_t)coverage[row_coverage ? y : at]*257,cl=clip?(uint16_t)clip[at]*257:65535;
            if(!cl || (bounded && !cv))continue;
            if(x<touched.x0)touched.x0=x;
            if(y<touched.y0)touched.y0=y;
            if(x+1>touched.x1)touched.x1=x+1;
            if(y+1>touched.y1)touched.y1=y+1;
            draw2d_pixel_t d=s->format==DRAW2D_ARGB16_PREMULTIPLIED?((draw2d_pixel_t *)row)[x]:draw2d_unpack(((uint32_t *)row)[x]);
            draw2d_pixel_t r=op.operation==DRAW2D_CLEAR?draw2d_scale(d,65535-cv):
                composite_pixel(image ? draw2d_scale(draw2d_scale(sample(image,(double)origin_x+x+.5,(double)origin_y+y+.5),op.opacity),cv) :
                    draw2d_color(shader?shader->sample(shader->context,x+.5,y+.5):source.argb,op.opacity,cv),d,op.operation);
            if(cl!=65535)r=sum(draw2d_scale(r,cl),draw2d_scale(d,65535-cl));
            if(s->format==DRAW2D_ARGB16_PREMULTIPLIED)((draw2d_pixel_t *)row)[x]=r;
            else ((uint32_t *)row)[x]=draw2d_pack(r);
        }
    }
    return touched.x1 ? touched : (draw2d_damage_t){0};
}

/* Solid source-over without a clip. The first and last covered samples
 * determine each row's damage, even for transparent paint. Interior holes
 * stay untouched. Partial coverage must precede premultiplication. */
static draw2d_damage_t paint_solid_over(const draw2d_surface_t *s, const uint8_t *coverage,
                                        uint32_t argb, uint16_t opacity)
{
    draw2d_pixel_t solid = draw2d_color(argb, opacity, 65535);
    /* A translucent layer over a flat background, or a horizontal
     * antialiased edge, can repeat both inputs to the same blend. */
    uint8_t last_coverage = 0;
    uint32_t last_dest = 0, last_result = 0;
    draw2d_damage_t touched = {s->width, s->height, 0, 0};
    for (uint32_t y = 0; y < s->height; ++y) {
        const uint8_t *mask = coverage + (size_t)y * s->width;
        uint32_t first = 0, end = s->width;
        while (first < end && !mask[first]) ++first;
        if (first == end) continue;
        while (!mask[end - 1]) --end;
        if (first < touched.x0) touched.x0 = first;
        if (end > touched.x1) touched.x1 = end;
        if (y < touched.y0) touched.y0 = y;
        touched.y1 = y + 1;
        if (!solid.a) continue;
        uint32_t *row = (uint32_t *)((uint8_t *)s->pixels + (size_t)y * s->stride);
        for (uint32_t x = first; x < end; ++x) {
            uint8_t cv = mask[x];
            if (!cv) continue;
            if (cv == 255 && solid.a == 65535) {
                row[x] = argb;
                continue;
            }
            uint32_t dest = row[x];
            if (cv != last_coverage || dest != last_dest) {
                draw2d_pixel_t color = cv == 255 ? solid : draw2d_color(argb, opacity, cv * 257);
                last_result = draw2d_pack(draw2d_over(color, draw2d_unpack(dest)));
                last_dest = dest;
                last_coverage = cv;
            }
            row[x] = last_result;
        }
    }
    return touched.x1 ? touched : (draw2d_damage_t){0};
}

static draw2d_status_t paint_mask(const draw2d_surface_t *s,const uint8_t *coverage,
    const uint8_t *clip,size_t length,draw2d_solid_t source,draw2d_composite_t op,
    uint64_t max_pixels,draw2d_damage_t *damage,const draw2d_image_t *image,const draw2d_shader_t *shader,
    uint32_t origin_x,uint32_t origin_y,bool row_coverage)
{
    if(damage)*damage=(draw2d_damage_t){0};
    draw2d_status_t status=draw2d_surface_validate(s);
    if(status!=DRAW2D_OK)return status;
    if(s->format==DRAW2D_ARGB8_STRAIGHT || op.operation<DRAW2D_SOURCE_OVER || op.operation>DRAW2D_LIGHTER)
        return DRAW2D_UNSUPPORTED;
    uint64_t count=(uint64_t)s->width*s->height;
    uint64_t mask_bytes = row_coverage && count ? s->height : count;
    if(mask_bytes>length || count>max_pixels)return DRAW2D_LIMIT;
    if(count && !coverage)return DRAW2D_BAD_ARGUMENT;
    if (!count) return DRAW2D_OK;
    if (!image && !shader && !clip && op.operation == DRAW2D_SOURCE_OVER &&
        s->format == DRAW2D_ARGB8_PREMULTIPLIED) {
        draw2d_damage_t touched = paint_solid_over(s, coverage, source.argb, op.opacity);
        if (damage) *damage = touched;
        return DRAW2D_OK;
    }
    if (image) {
        draw2d_image_route_t route = draw2d_image_route(s->format, image, op, clip != NULL);
        if (route == DRAW2D_IMAGE_TEXEL_STORE || route == DRAW2D_IMAGE_TEXEL_BLEND) {
            paint_texels(s, coverage, clip, image, origin_x, origin_y, op, row_coverage,
                         route == DRAW2D_IMAGE_TEXEL_STORE, damage);
            return DRAW2D_OK;
        }
        if (route == DRAW2D_IMAGE_SCALED) {
            paint_scaled_over(s, coverage, image, origin_x, origin_y, row_coverage, damage);
            return DRAW2D_OK;
        }
    }
    draw2d_damage_t touched = draw2d_paint_general(s, coverage, clip, source, op, image, shader,
                                                   origin_x, origin_y, row_coverage);
    if (damage) *damage = touched;
    return DRAW2D_OK;
}

draw2d_status_t draw2d_paint_mask(const draw2d_surface_t *s,const uint8_t *coverage,
    const uint8_t *clip,size_t length,draw2d_solid_t source,draw2d_composite_t op,
    uint64_t max_pixels,draw2d_damage_t *damage)
{ return paint_mask(s,coverage,clip,length,source,op,max_pixels,damage,NULL,NULL,0,0,false); }
static draw2d_status_t paint_image_at(const draw2d_surface_t *s,const uint8_t *coverage,
    const uint8_t *clip,size_t length,const draw2d_image_t *image,uint32_t origin_x,uint32_t origin_y,draw2d_composite_t op,
    uint64_t max_pixels,draw2d_damage_t *damage,bool row_coverage)
{
    if(damage)*damage=(draw2d_damage_t){0};
    if(!s||!image)return DRAW2D_BAD_ARGUMENT;
    draw2d_status_t status=draw2d_surface_validate(&image->surface);
    if(status!=DRAW2D_OK)return status;
    if(!image->surface.width||!image->surface.height)return DRAW2D_BAD_ARGUMENT;
    const os64_geometry_map_t *m=&image->device_to_source;
    if(!isfinite(m->a)||!isfinite(m->b)||!isfinite(m->c)||!isfinite(m->d)||
       !isfinite(m->tx)||!isfinite(m->ty))return DRAW2D_BAD_ARGUMENT;
    double bx=fabs(m->a)*((double)origin_x+s->width)+fabs(m->c)*((double)origin_y+s->height)+fabs(m->tx);
    double by=fabs(m->b)*((double)origin_x+s->width)+fabs(m->d)*((double)origin_y+s->height)+fabs(m->ty);
    if(!isfinite(bx)||!isfinite(by))return DRAW2D_LIMIT;
    return paint_mask(s,coverage,clip,length,(draw2d_solid_t){0},op,max_pixels,damage,image,NULL,origin_x,origin_y,row_coverage);
}

draw2d_status_t draw2d_paint_image_at(const draw2d_surface_t *s,const uint8_t *coverage,
    const uint8_t *clip,size_t length,const draw2d_image_t *image,uint32_t origin_x,uint32_t origin_y,draw2d_composite_t op,
    uint64_t max_pixels,draw2d_damage_t *damage)
{
    return paint_image_at(s,coverage,clip,length,image,origin_x,origin_y,op,max_pixels,damage,false);
}
draw2d_status_t draw2d_paint_image_rows_at(const draw2d_surface_t *s,const uint8_t *coverage,
    size_t length,const draw2d_image_t *image,uint32_t origin_x,uint32_t origin_y,draw2d_composite_t op,
    uint64_t max_pixels,draw2d_damage_t *damage)
{
    return paint_image_at(s,coverage,NULL,length,image,origin_x,origin_y,op,max_pixels,damage,true);
}
draw2d_status_t draw2d_paint_image(const draw2d_surface_t *s,const uint8_t *coverage,
    const uint8_t *clip,size_t length,const draw2d_image_t *image,draw2d_composite_t op,
    uint64_t max_pixels,draw2d_damage_t *damage)
{
    return draw2d_paint_image_at(s,coverage,clip,length,image,0,0,op,max_pixels,damage);
}

draw2d_status_t draw2d_paint_shader(const draw2d_surface_t *s,const uint8_t *coverage,const uint8_t *clip,
    size_t length,const draw2d_shader_t *shader,draw2d_composite_t op,uint64_t max_pixels,draw2d_damage_t *damage)
{
    if(damage)*damage=(draw2d_damage_t){0};
    if(!shader||!shader->sample)return DRAW2D_BAD_ARGUMENT;
    return paint_mask(s,coverage,clip,length,(draw2d_solid_t){0},op,max_pixels,damage,NULL,shader,0,0,false);
}
