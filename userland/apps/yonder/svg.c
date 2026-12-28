#include "svg.h"
#include <math.h>
#include <os64/mem.h>
#include <os64/str.h>

#define SVG_ATTR_MAX 4096
#define SVG_DEPTH_MAX 128
#define SVG_VISITS_MAX 4096
#define SVG_ADAPTER_WORK 4000000
#define PI 3.14159265358979323846

typedef os64_geometry_map_t Map;
typedef struct {
    svg_style_t s;
    // Borrowed from the live cascade; evaluate when SVG paints these values.
    const garb_val_t *transform_css, *opacity_css, *dash_css, *dashoffset_css, *clip_css;
    const garb_val_t *fill_css, *stroke_css;
    uint32_t color;
    bool current_fill, current_stroke, vector, unscaled_stroke, linear, clip_even_odd;
    int overflow[2]; // visible, hidden, scroll, auto, clip
    // Text (§ Text). The family list as declared, borrowed from the cascade,
    // or the inline root's as flow computed it; the size and the spacing in
    // user units. `size_refused` and `spacing_refused`: a size or a spacing
    // this reading cannot resolve, which omits a text that takes it. Two
    // flags, since each inherits and is replaced on its own.
    const garb_val_t *family_css;
    const flow_family_list_t *family_box;
    double font_size, letter_spacing;
    uint16_t font_weight;
    bool italic, preserve, size_refused, spacing_refused;
    uint8_t anchor, dominant, alignment; // TEXT_ANCHOR_*, TEXT_BASELINE_*
    // The product of the opacities of the shown tspans and links between a
    // character and its text, which its glyph leaf draws with.
    double text_opacity;
} Computed;
enum { TEXT_ANCHOR_START, TEXT_ANCHOR_MIDDLE, TEXT_ANCHOR_END };
// A baseline value. AUTO is alphabetic as a dominant-baseline and "take the
// dominant-baseline" as an alignment-baseline; ALPHABETIC is an alignment
// that names it, so a shifted dominant does not move it; MIDDLE and CENTRAL
// move the text down by half the x-height and by half of ascent less
// descent; OTHER is a value the layout does not draw. AUTO_UNRESOLVED is a
// dominant-baseline of auto until compute knows the element it is on.
enum {
    TEXT_BASELINE_AUTO,
    TEXT_BASELINE_ALPHABETIC,
    TEXT_BASELINE_MIDDLE,
    TEXT_BASELINE_CENTRAL,
    TEXT_BASELINE_OTHER,
    TEXT_BASELINE_AUTO_UNRESOLVED
};
// font-size's initial value, `medium`, in user units.
#define TEXT_MEDIUM 16.0
typedef struct {
    const os64_html_node_t *source;
    uint64_t parent;
    bool instanced;
    uint8_t refused; // A measure's: MEASURE_REFUSED_ITEM or MEASURE_REFUSED_OMITTED.
    const garb_val_t *clip_css;
    double width, height; // Descendant percentage basis in viewport user units.
} Instance;
// How a measure refused an element (measure_refuses): it keeps an item that
// holds no geometry, or it is left out of the scene with its subtree.
enum { MEASURE_REFUSED_ITEM = 1, MEASURE_REFUSED_OMITTED = 2 };
// One text element's layout for one instance (§ Text): its character-data
// nodes in tree order, each the glyphs it places, the box they cover and
// their length, the glyph list they share, and the text's box and length,
// the union and the sum of the shown nodes'. `shown` is false for a node
// under a display:none tspan. A length is getComputedTextLength's: each
// piece's advance (text_piece), letter-spacing in and positions out, a
// piece that goes back counting 0 (text_place). A measure places no glyphs;
// it places characters instead (TextChar), one for each UTF-16 unit the
// white space left, as a script counts them: a segment's are [char0,
// char0 + nchars) of its layout's.
typedef struct {
    const os64_html_node_t *node;
    bool shown;
    size_t first, count, char0, nchars;
    double scale, length;
    svg_bounds_t box;
} TextSegment;
// One character a measure placed (the per-character members, SVG 2
// § 11.10.2): where the pen was before it (x, y: y with any dy in, before
// a baseline moves the glyphs), how far its cluster moves the pen,
// letter-spacing in, and its cluster's cell, from its faces' ascent at the
// moved baseline down `height`. Every unit of a cluster (a surrogate pair,
// a letter and its combining mark) carries the cluster's values, and
// `lead` marks the cluster's first, which a substring counts and a hit
// answers.
typedef struct {
    double x, y, advance, top, height;
    bool lead;
} TextChar;
typedef struct {
    uint64_t instance;
    bool omitted;
    TextSegment *segments;
    size_t nsegments, segments_capacity, cursor;
    svg_glyph_t *glyphs;
    size_t nglyphs, glyphs_capacity;
    TextChar *chars;
    size_t nchars, chars_capacity;
    // A measure table's: where its characters start in the table, and its
    // text's row there before the rows are sorted (SIZE_MAX: none).
    size_t base, row;
    svg_bounds_t box;
    double length;
} TextLayout;
// An outline made for one paint, freed with its adapter (§ The glyph cache).
typedef struct Unkept {
    struct Unkept *next;
    svg_glyph_outline_t outline;
    size_t bytes;
} Unkept;
typedef struct {
    const os64_html_document_t *doc;
    const garb_cascade_t *cascade;
    const os64_html_node_t *root;
    uint64_t pin, work;
    double width, height;
    double dash_values[SVG_DASH_MAX];
    svg_linear_gradient_t gradients[2];
    svg_radial_gradient_t radial_gradients[2];
    svg_gradient_stop_t gradient_stops[2][SVG_GRADIENT_STOPS_MAX];
    uint32_t root_color, initial_color, omitted_subtrees;
    os64_geometry_memory_t memory;
    Instance *instances;
    size_t capacity;
    bool base_checked, clip_geometry, clip_style;
    // A measure scene's (yonder_svg_bbox): paint, opacity, overflow, dash,
    // markers, masks and filters are never computed, so none of their
    // values can refuse; geometry the drawing refuses refuses its element
    // (measure_refuses). Text is laid out with the drawing's pen and places
    // no glyph, so the glyph cache is never asked.
    bool measuring;
    // isPointInStroke's reading, beside `measuring`: of an element's style
    // what shapes its stroke and nothing else, so no paint can refuse it.
    bool stroking;
    svg_mode_t mode;
    svg_viewport_t image_viewport;
    svg_status_t stopped;
    void *cancel_context;
    bool (*cancelled)(void *);
    // Text (§ Text): the fonts, the inline root's style as flow computed it
    // (its font is the subtree's inheritance boundary, as its color is),
    // the layouts made this preparation, the outlines made for it alone,
    // and the outline collector's buffer. `serial` names this preparation
    // to the glyph cache.
    const yonder_svg_text_t *text;
    const flow_style_t *root_style;
    double root_font_px, root_spacing_px;
    TextLayout *layouts;
    size_t nlayouts, layouts_capacity;
    Unkept *unkept;
    os64_geometry_command_t *outline_buffer;
    size_t outline_capacity, outline_count;
    uint64_t serial;
} Adapter;
typedef struct {
    const char *p;
    size_t left;
} Scanner;
static const Map identity = {1, 0, 0, 1, 0, 0};
static bool adapter_spend(Adapter *a, uint64_t amount)
{
    if (a->stopped != SVG_OK)
        return false;
    if (a->cancelled && a->cancelled(a->cancel_context))
        a->stopped = SVG_CANCELLED;
    else if (amount > SVG_ADAPTER_WORK - a->work)
        a->stopped = SVG_LIMIT;
    else
        a->work += amount;
    return a->stopped == SVG_OK;
}
static bool same_word(const char *a, const char *b)
{
    return a && os64_streq(a, b);
}
static const char *attr(const os64_html_node_t *n, const char *name)
{
    const os64_html_attr_t *a = os64_html_attr(n, name);
    return a && a->value ? a->value : "";
}
static bool space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
static void ws(Scanner *s)
{
    while (s->left && space(*s->p)) {
        ++s->p;
        --s->left;
    }
}
static bool scanner(const char *text, Scanner *s)
{
    size_t len = 0;
    while (text[len] && len <= SVG_ATTR_MAX)
        ++len;
    *s = (Scanner){text, len};
    return len <= SVG_ATTR_MAX;
}
// Past `word`, if the text goes on with it.
static bool take(Scanner *s, const char *word)
{
    size_t n = os64_strlen(word);
    if (s->left < n || os64_memcmp(s->p, word, n))
        return false;
    s->p += n;
    s->left -= n;
    return true;
}
static bool digit(char c)
{
    return c >= '0' && c <= '9';
}
// Bounded decimal conversion for viewport/transform attributes. SVG paths use
// libsvg's scanner. Range loss is refused before a matrix can reach the backend.
static bool number(Scanner *s, double *out)
{
    ws(s);
    bool neg = false;
    if (s->left && (*s->p == '+' || *s->p == '-')) {
        neg = *s->p == '-';
        ++s->p;
        --s->left;
    }
    double mant = 0;
    int exp = 0, kept = 0;
    bool any = false, dot = false, significant = false;
    while (s->left && (digit(*s->p) || (!dot && *s->p == '.'))) {
        char ch = *s->p++;
        --s->left;
        if (ch == '.') {
            dot = true;
            continue;
        }
        any = true;
        if (ch != '0')
            significant = true;
        if (significant && kept < 19) {
            mant = mant * 10 + ch - '0';
            ++kept;
            if (dot)
                --exp;
        } else if (significant) {
            if (!dot)
                ++exp;
        } else if (dot)
            --exp;
    }
    if (!any)
        return false;
    if (s->left && (*s->p == 'e' || *s->p == 'E')) {
        ++s->p;
        --s->left;
        bool minus = false;
        if (s->left && (*s->p == '+' || *s->p == '-')) {
            minus = *s->p == '-';
            ++s->p;
            --s->left;
        }
        if (!s->left || !digit(*s->p))
            return false;
        int e = 0;
        while (s->left && digit(*s->p)) {
            if (e < 10000)
                e = e * 10 + *s->p - '0';
            ++s->p;
            --s->left;
        }
        exp += minus ? -e : e;
    }
    if (!mant) {
        *out = 0;
        return true;
    }
    if (exp < -323 || exp > 308)
        return false;
    double v = mant * pow(10, exp);
    if (!isfinite(v) || !v)
        return false;
    *out = neg ? -v : v;
    return true;
}
static bool sep(Scanner *s)
{
    size_t before = s->left;
    ws(s);
    if (s->left && *s->p == ',') {
        ++s->p;
        --s->left;
        ws(s);
        return s->left != 0;
    }
    return before != s->left;
}
static bool numbers(const char *text, double *v, size_t n)
{
    Scanner s;
    if (!scanner(text, &s))
        return false;
    for (size_t i = 0; i < n; ++i)
        if ((i && !sep(&s)) || !number(&s, &v[i]))
            return false;
    ws(&s);
    return !s.left;
}
static Map multiply(Map a, Map b)
{
    return (Map){a.a * b.a + a.c * b.b,          a.b * b.a + a.d * b.b,
                 a.a * b.c + a.c * b.d,          a.b * b.c + a.d * b.d,
                 a.a * b.tx + a.c * b.ty + a.tx, a.b * b.tx + a.d * b.ty + a.ty};
}
static bool finite_map(Map m)
{
    return isfinite(m.a) && isfinite(m.b) && isfinite(m.c) && isfinite(m.d) && isfinite(m.tx) &&
           isfinite(m.ty);
}
static bool function(const char *name, const double *v, size_t n, Map *m)
{
    *m = identity;
    if (same_word(name, "matrix") && n == 6) {
        *m = (Map){v[0], v[1], v[2], v[3], v[4], v[5]};
        return true;
    }
    if (same_word(name, "translate") && (n == 1 || n == 2)) {
        m->tx = v[0];
        m->ty = n == 2 ? v[1] : 0;
        return true;
    }
    if (same_word(name, "scale") && (n == 1 || n == 2)) {
        m->a = v[0];
        m->d = n == 2 ? v[1] : v[0];
        return true;
    }
    if (same_word(name, "rotate") && (n == 1 || n == 3)) {
        double r = v[0] * PI / 180;
        m->a = m->d = cos(r);
        m->b = sin(r);
        m->c = -m->b;
        if (n == 3) {
            m->tx = v[1] - m->a * v[1] - m->c * v[2];
            m->ty = v[2] - m->b * v[1] - m->d * v[2];
        }
        return finite_map(*m);
    }
    if ((same_word(name, "skewX") || same_word(name, "skewx")) && n == 1) {
        m->c = tan(v[0] * PI / 180);
        return isfinite(m->c);
    }
    if ((same_word(name, "skewY") || same_word(name, "skewy")) && n == 1) {
        m->b = tan(v[0] * PI / 180);
        return isfinite(m->b);
    }
    return false;
}
static bool transform_attribute(const char *text, Map *out)
{
    Scanner s;
    if (!scanner(text, &s))
        return false;
    *out = identity;
    ws(&s);
    size_t count = 0;
    while (s.left) {
        if (++count > 64)
            return false;
        char name[16];
        size_t len = 0;
        while (s.left && ((*s.p >= 'a' && *s.p <= 'z') || (*s.p >= 'A' && *s.p <= 'Z'))) {
            if (len == sizeof(name) - 1)
                return false;
            name[len++] = *s.p++;
            --s.left;
        }
        name[len] = 0;
        ws(&s);
        if (!s.left || *s.p != '(')
            return false;
        ++s.p;
        --s.left;
        double v[6];
        size_t n = 0;
        ws(&s);
        while (s.left && *s.p != ')') {
            if (n == 6 || !number(&s, &v[n++]))
                return false;
            size_t before = s.left;
            ws(&s);
            if (s.left && *s.p == ')')
                break;
            bool separated = before != s.left;
            if (s.left && *s.p == ',') {
                ++s.p;
                --s.left;
                ws(&s);
                separated = true;
                if (s.left && *s.p == ')')
                    return false;
            }
            if (!separated)
                return false;
        }
        if (!s.left || *s.p != ')')
            return false;
        ++s.p;
        --s.left;
        Map m;
        if (!function(name, v, n, &m))
            return false;
        *out = multiply(*out, m);
        if (!finite_map(*out))
            return false;
        ws(&s);
        if (s.left && *s.p == ',') {
            ++s.p;
            --s.left;
            ws(&s);
            if (!s.left)
                return false;
        }
    }
    return true;
}
// False for no viewBox and for one that cannot be read, which browsers treat
// alike. Its numbers are read as floats, so one past a float's range cannot
// be read and one too small for it is 0, and none ends at its point.
static bool viewbox(const os64_html_node_t *node, double v[4])
{
    const char *text = attr(node, "viewBox");
    if (!numbers(text, v, 4))
        return false;
    for (const char *c = text; *c; ++c)
        if (*c == '.' && !digit(c[1]))
            return false;
    for (int i = 0; i < 4; ++i) {
        float read = (float)v[i];
        if (!isfinite(read))
            return false;
        if (!read)
            v[i] = 0;
    }
    return v[2] >= 0 && v[3] >= 0;
}
static bool dimension(const char *text, double *out)
{
    Scanner s;
    double parsed;
    if (!scanner(text, &s) || !number(&s, &parsed) || parsed < 0)
        return false;
    if (s.left >= 2 && s.p[0] == 'p' && s.p[1] == 'x') {
        s.p += 2;
        s.left -= 2;
    }
    ws(&s);
    if (s.left)
        return false;
    *out = parsed;
    return true;
}
static bool natural_size(const os64_html_node_t *n, double width, double height,
                         bool wb, bool hb, int32_t *w, int32_t *h)
{
    double v[4];
    if (!wb) width = 300;
    if (!hb) height = 150;
    if (viewbox(n, v) && v[2] > 0 && v[3] > 0) {
        double ratio = v[2] / v[3];
        if (wb && !hb)
            height = width / ratio;
        else if (hb && !wb)
            width = height * ratio;
        else if (!wb && !hb) {
            if (ratio > 2)
                height = 300 / ratio;
            else
                width = 150 * ratio;
        }
    }
    if (!isfinite(width) || !isfinite(height) || width > 1000000 || height > 1000000)
        return false;
    *w = (int32_t)(width + .5);
    *h = (int32_t)(height + .5);
    return true;
}
bool yonder_svg_size(const os64_html_node_t *n, int32_t *w, int32_t *h)
{
    if (!flow_svg_root(n))
        return false;
    double width = 300, height = 150;
    bool wb = dimension(attr(n, "width"), &width), hb = dimension(attr(n, "height"), &height);
    return natural_size(n, width, height, wb, hb, w, h);
}
// `node`'s mapping from its viewBox to a w by h viewport, and the size its
// percentages take. A viewBox that cannot be read is none, and a
// preserveAspectRatio that cannot be read is its default. SVG_PENDING for a
// viewBox with a zero side, which draws nothing: the answer left is then the
// one without a viewBox, for a caller that measures.
static svg_status_t viewport_map(const os64_html_node_t *node, double w, double h,
                                 double *user_width, double *user_height, Map *m)
{
    double v[4];
    *m = identity;
    *user_width = w;
    *user_height = h;
    if (!viewbox(node, v))
        return SVG_OK;
    if (!v[2] || !v[3])
        return SVG_PENDING;
    *user_width = v[2];
    *user_height = v[3];
    double sx = w / v[2], sy = h / v[3];
    Scanner s;
    if (!scanner(attr(node, "preserveAspectRatio"), &s))
        return SVG_LIMIT;
    static const char *const xs[] = {"xMin", "xMid", "xMax"}, *const ys[] = {"YMin", "YMid", "YMax"};
    int ax = -1, ay = -1;
    ws(&s);
    bool stretch = take(&s, "none");
    for (int i = 0; i < 3 && !stretch && ax < 0; ++i)
        ax = take(&s, xs[i]) ? i : -1;
    for (int i = 0; i < 3 && ax >= 0 && ay < 0; ++i)
        ay = take(&s, ys[i]) ? i : -1;
    ws(&s); // Chrome wants no space before the second word; Firefox does.
    bool slice = take(&s, "slice");
    if (!slice)
        take(&s, "meet");
    ws(&s);
    if (s.left || (!stretch && ay < 0)) {
        ax = ay = 1;
        stretch = slice = false;
    }
    if (stretch) {
        *m = (Map){sx, 0, 0, sy, -v[0] * sx, -v[1] * sy};
        return finite_map(*m) ? SVG_OK : SVG_LIMIT;
    }
    double scale = slice ? fmax(sx, sy) : fmin(sx, sy);
    *m = (Map){scale,
               0,
               0,
               scale,
               -v[0] * scale + (w - v[2] * scale) * ax / 2,
               -v[1] * scale + (h - v[3] * scale) * ay / 2};
    return finite_map(*m) ? SVG_OK : SVG_LIMIT;
}
static svg_status_t viewport(Adapter *a, int32_t w, int32_t h, uint32_t zoom, Map *m)
{
    svg_status_t status =
        viewport_map(a->root, w * 1000.0 / zoom, h * 1000.0 / zoom, &a->width, &a->height, m);
    if (status == SVG_OK)
        *m = multiply((Map){zoom / 1000.0, 0, 0, zoom / 1000.0, 0, 0}, *m);
    return status;
}
static const garb_val_t *winner(const garb_cascade_t *c, const os64_html_node_t *n,
                                garb_prop_t prop)
{
    garb_style_t s = garb_style_for(c, n);
    for (int32_t i = 0; i < s.n; ++i)
        if (s.sets[i].prop == prop)
            return &s.sets[i].value;
    return NULL;
}
static bool keyword(const garb_val_t *v, const char *word)
{
    return v && v->kind == GARB_V_KEYWORD && same_word(v->keyword, word);
}
static bool value(const garb_val_t *v, double percent, double *out)
{
    if (v->kind == GARB_V_NUMBER || v->kind == GARB_V_ANGLE)
        *out = v->number;
    else if (v->kind == GARB_V_PERCENTAGE)
        *out = v->number * percent / 100;
    else if (v->kind == GARB_V_LENGTH && v->unit == GARB_U_PX)
        *out = v->number;
    else
        return false;
    return isfinite(*out);
}
static bool natural_dimension(const garb_val_t *v, double *out)
{
    if (!v || v->kind != GARB_V_LENGTH || v->number < 0)
        return false;
    double factor;
    switch (v->unit) {
    case GARB_U_PX: factor = 1; break;
    case GARB_U_IN: factor = 96; break;
    case GARB_U_CM: factor = 96 / 2.54; break;
    case GARB_U_MM: factor = 96 / 25.4; break;
    case GARB_U_Q: factor = 96 / 101.6; break;
    case GARB_U_PT: factor = 96 / 72.0; break;
    case GARB_U_PC: factor = 16; break;
    default: return false;
    }
    *out = v->number * factor;
    return isfinite(*out);
}
bool yonder_svg_natural_size(const os64_html_node_t *n, const garb_cascade_t *c,
                              int32_t *w, int32_t *h)
{
    if (!flow_svg_root(n) || !c || garb_cascade_incomplete(c))
        return false;
    double width = 300, height = 150;
    bool wb = natural_dimension(winner(c, n, GARB_WIDTH), &width);
    bool hb = natural_dimension(winner(c, n, GARB_HEIGHT), &height);
    return natural_size(n, width, height, wb, hb, w, h);
}
static uint32_t color(garb_color_t c, uint32_t current)
{
    if (c.current)
        return current;
    return ((uint32_t)(fmin(1, fmax(0, c.a)) * 255 + .5) << 24) |
           ((uint32_t)(fmin(255, fmax(0, c.r)) + .5) << 16) |
           ((uint32_t)(fmin(255, fmax(0, c.g)) + .5) << 8) |
           (uint32_t)(fmin(255, fmax(0, c.b)) + .5);
}
static Computed initial(uint32_t ink)
{
    return (Computed){.s = svg_initial_style(), .color = ink, .font_size = TEXT_MEDIUM,
                      .font_weight = 400, .text_opacity = 1};
}
static void copy_property(Computed *d, const Computed *s, garb_prop_t p)
{
    switch (p) {
    case GARB_OVERFLOW_X:
    case GARB_OVERFLOW_Y:
        d->overflow[p == GARB_OVERFLOW_Y] = s->overflow[p == GARB_OVERFLOW_Y];
        break;
    case GARB_COLOR:
        d->color = s->color;
        break;
    case GARB_FILL:
        d->s.fill = s->s.fill;
        d->current_fill = s->current_fill;
        d->fill_css = s->fill_css;
        break;
    case GARB_STROKE:
        d->s.stroke = s->s.stroke;
        d->current_stroke = s->current_stroke;
        d->stroke_css = s->stroke_css;
        break;
    case GARB_FILL_OPACITY:
        d->s.fill_opacity = s->s.fill_opacity;
        break;
    case GARB_STROKE_OPACITY:
        d->s.stroke_opacity = s->s.stroke_opacity;
        break;
    case GARB_OPACITY:
        d->s.opacity = s->s.opacity;
        d->opacity_css = s->opacity_css;
        break;
    case GARB_VISIBILITY:
        d->s.visible = s->s.visible;
        break;
    case GARB_DISPLAY:
        d->s.display = s->s.display;
        break;
    case GARB_CLIP_PATH:
        d->clip_css = s->clip_css;
        break;
    case GARB_CLIP_RULE:
        d->clip_even_odd = s->clip_even_odd;
        break;
    case GARB_FILL_RULE:
        d->s.even_odd = s->s.even_odd;
        break;
    case GARB_STROKE_WIDTH:
        d->s.stroke_style.width = s->s.stroke_style.width;
        break;
    case GARB_STROKE_MITERLIMIT:
        d->s.stroke_style.miter_limit = s->s.stroke_style.miter_limit;
        break;
    case GARB_STROKE_LINECAP:
        d->s.stroke_style.cap = s->s.stroke_style.cap;
        break;
    case GARB_STROKE_LINEJOIN:
        d->s.stroke_style.join = s->s.stroke_style.join;
        break;
    case GARB_STROKE_DASHARRAY:
        d->dash_css = s->dash_css;
        break;
    case GARB_STROKE_DASHOFFSET:
        d->dashoffset_css = s->dashoffset_css;
        break;
    case GARB_VECTOR_EFFECT:
        d->vector = s->vector;
        d->unscaled_stroke = s->unscaled_stroke;
        break;
    case GARB_COLOR_INTERPOLATION:
        d->linear = s->linear;
        break;
    case GARB_TRANSFORM:
        d->s.transform = s->s.transform;
        d->transform_css = s->transform_css;
        break;
    case GARB_FONT_FAMILY:
        d->family_css = s->family_css;
        d->family_box = s->family_box;
        break;
    case GARB_FONT_SIZE:
        d->font_size = s->font_size;
        d->size_refused = s->size_refused;
        break;
    case GARB_FONT_WEIGHT:
        d->font_weight = s->font_weight;
        break;
    case GARB_FONT_STYLE:
        d->italic = s->italic;
        break;
    case GARB_LETTER_SPACING:
        d->letter_spacing = s->letter_spacing;
        d->spacing_refused = s->spacing_refused;
        break;
    case GARB_WHITE_SPACE:
        d->preserve = s->preserve;
        break;
    case GARB_TEXT_ANCHOR:
        d->anchor = s->anchor;
        break;
    case GARB_DOMINANT_BASELINE:
        d->dominant = s->dominant;
        break;
    case GARB_ALIGNMENT_BASELINE:
        d->alignment = s->alignment;
        break;
    default:
        break;
    }
}
// A length in user units for the text properties: px (a unitless number
// is px in an attribute), an absolute unit, or an em of `em`. Anything
// else (rem, ex, ch, the viewport units, calc()) this reading does not
// resolve.
static bool text_length(const garb_val_t *v, double em, double *out)
{
    if (v->kind == GARB_V_NUMBER) {
        *out = v->number;
        return isfinite(*out);
    }
    if (v->kind != GARB_V_LENGTH)
        return false;
    double factor;
    switch (v->unit) {
    case GARB_U_PX: factor = 1; break;
    case GARB_U_EM: factor = em; break;
    case GARB_U_IN: factor = 96; break;
    case GARB_U_CM: factor = 96 / 2.54; break;
    case GARB_U_MM: factor = 96 / 25.4; break;
    case GARB_U_Q: factor = 96 / 101.6; break;
    case GARB_U_PT: factor = 96 / 72.0; break;
    case GARB_U_PC: factor = 16; break;
    default: return false;
    }
    *out = v->number * factor;
    return isfinite(*out);
}
// font-size in user units. SVG's sizes are user units, never whole CSS
// pixels, so 0.5 stays 0.5: HTML text's computed size is a whole number of
// pixels, which is why this is not libflow's reading.
static void text_font_size(Computed *c, const Computed *parent, const garb_val_t *v)
{
    static const char *const words[] = {"xx-small", "x-small", "small", "medium",
                                        "large", "x-large", "xx-large", "xxx-large"};
    static const double ratio[] = {3 / 5.0, 3 / 4.0, 8 / 9.0, 1, 6 / 5.0, 3 / 2.0, 2, 3};
    double base = parent->font_size, n;
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
        if (keyword(v, words[i])) {
            c->font_size = TEXT_MEDIUM * ratio[i];
            c->size_refused = false;
            return;
        }
    // CSS Fonts' suggested ratio between neighbouring sizes.
    if (keyword(v, "larger") || keyword(v, "smaller")) {
        c->font_size = keyword(v, "larger") ? base * 6 / 5 : base * 5 / 6;
        return;
    }
    if (v->kind == GARB_V_PERCENTAGE) {
        c->font_size = base * v->number / 100;
        return;
    }
    bool relative = v->kind == GARB_V_LENGTH && v->unit == GARB_U_EM;
    if (text_length(v, base, &n) && n >= 0) {
        c->font_size = n;
        if (!relative)
            c->size_refused = false;
        return;
    }
    c->size_refused = true;
}
static svg_status_t css_transform(const garb_val_t *v, Map *out)
{
    *out = identity;
    if (keyword(v, "none"))
        return SVG_OK;
    if (v->kind != GARB_V_FUNCTIONS)
        return SVG_UNSUPPORTED;
    for (int32_t i = 0; i < v->nitems; ++i) {
        const garb_val_t *f = &v->items[i];
        double args[6];
        if (f->nitems > 6)
            return SVG_UNSUPPORTED;
        for (int32_t j = 0; j < f->nitems; ++j) {
            const garb_val_t *a = &f->items[j];
            if (a->kind == GARB_V_PERCENTAGE || !value(a, 1, &args[j]))
                return SVG_UNSUPPORTED;
            if (a->kind == GARB_V_ANGLE) {
                if (a->unit == GARB_U_RAD)
                    args[j] *= 180 / PI;
                else if (a->unit == GARB_U_GRAD)
                    args[j] *= .9;
                else if (a->unit == GARB_U_TURN)
                    args[j] *= 360;
            }
        }
        Map m;
        if (!function(f->keyword, args, (size_t)f->nitems, &m))
            return SVG_UNSUPPORTED;
        *out = multiply(*out, m);
        if (!finite_map(*out))
            return SVG_LIMIT;
    }
    return SVG_OK;
}
static svg_status_t resource_transform(Adapter *a, const os64_html_node_t *node,
                                       const char *fallback, Map *out)
{
    *out = identity;
    size_t depth = 0;
    while (node && node->kind == OS64_HTML_ELEMENT) {
        if (++depth > SVG_DEPTH_MAX)
            return SVG_LIMIT;
        if (!adapter_spend(a, 1))
            return a->stopped;
        const garb_val_t *v = winner(a->cascade, node, GARB_TRANSFORM);
        if (v) {
            if (v->kind != GARB_V_WIDE)
                return css_transform(v, out);
            // Transform is not inherited by default. Explicit inherit follows
            // the source's flat parent, as every inheritance does (its parent
            // where it is in no flat tree), not href templates or composed
            // ancestor maps.
            if (!same_word(v->keyword, "inherit"))
                return SVG_OK;
            const os64_html_node_t *up = os64_html_flat_parent(a->doc, node);
            node = up != NULL ? up : node->parent;
            fallback = NULL;
            continue;
        }
        const char *text = fallback;
        if (!text) {
            const char *name =
                same_word(node->name, "linearGradient") || same_word(node->name, "radialGradient")
                    ? "gradientTransform"
                : same_word(node->name, "pattern") ? "patternTransform"
                                                   : "transform";
            text = node->ns == OS64_HTML_NS_SVG ? attr(node, name) : "";
        }
        Scanner scan;
        if (!scanner(text, &scan))
            return SVG_LIMIT;
        if (!adapter_spend(a, scan.left))
            return a->stopped;
        return transform_attribute(scan.p, out) ? SVG_OK : SVG_MALFORMED;
    }
    return SVG_OK;
}
// The properties the text layout reads, beside font-size (compute's own).
static bool text_property(garb_prop_t prop)
{
    return prop == GARB_FONT_FAMILY || prop == GARB_FONT_WEIGHT || prop == GARB_FONT_STYLE ||
           prop == GARB_LETTER_SPACING || prop == GARB_WHITE_SPACE || prop == GARB_TEXT_ANCHOR ||
           prop == GARB_DOMINANT_BASELINE || prop == GARB_ALIGNMENT_BASELINE;
}
// The properties that shape a stroke.
static bool stroke_property(garb_prop_t prop)
{
    return prop == GARB_STROKE_WIDTH || prop == GARB_STROKE_MITERLIMIT || prop == GARB_STROKE_LINECAP ||
           prop == GARB_STROKE_LINEJOIN || prop == GARB_STROKE_DASHARRAY ||
           prop == GARB_STROKE_DASHOFFSET || prop == GARB_VECTOR_EFFECT;
}
static svg_status_t apply(Adapter *a, Computed *c, const Computed *parent, garb_prop_t prop,
                          const garb_val_t *v)
{
    Computed defaults = initial(a->initial_color);
    if (v->kind == GARB_V_WIDE) {
        bool inherit = same_word(v->keyword, "inherit") ||
                       (!same_word(v->keyword, "initial") && garb_prop_inherited(prop));
        copy_property(c, inherit ? parent : &defaults, prop);
        // dominant-baseline's initial value is auto, which depends on the
        // element as a written auto does.
        if (prop == GARB_DOMINANT_BASELINE && !inherit)
            c->dominant = TEXT_BASELINE_AUTO_UNRESOLVED;
        return SVG_OK;
    }
    double n = 0;
    switch (prop) {
    case GARB_CLIP_PATH:
        c->clip_css = v;
        break;
    case GARB_CLIP_RULE:
        c->clip_even_odd = keyword(v, "evenodd");
        break;
    case GARB_OVERFLOW_X:
    case GARB_OVERFLOW_Y:
        c->overflow[prop == GARB_OVERFLOW_Y] = keyword(v, "hidden")   ? 1
                                               : keyword(v, "scroll") ? 2
                                               : keyword(v, "auto")   ? 3
                                               : keyword(v, "clip")   ? 4
                                                                      : 0;
        break;
    case GARB_COLOR:
        c->color = color(v->color, parent->color);
        break;
    case GARB_FILL:
    case GARB_STROKE: {
        svg_paint_t *p = prop == GARB_FILL ? &c->s.fill : &c->s.stroke;
        bool *current = prop == GARB_FILL ? &c->current_fill : &c->current_stroke;
        *current = v->kind == GARB_V_COLOR && v->color.current;
        if (prop == GARB_FILL)
            c->fill_css = v;
        else
            c->stroke_css = v;
        *p = keyword(v, "none") ? (svg_paint_t){.kind = SVG_PAINT_NONE}
             : v->kind == GARB_V_COLOR
                 ? (svg_paint_t){.kind = SVG_PAINT_COLOR, .argb = color(v->color, c->color)}
                 : (svg_paint_t){.kind = SVG_PAINT_UNSUPPORTED};
        break;
    }
    case GARB_OPACITY:
        c->opacity_css = v;
        break;
    case GARB_FILL_OPACITY:
    case GARB_STROKE_OPACITY:
        if (!value(v, 1, &n))
            return SVG_UNSUPPORTED;
        n = fmax(0, fmin(1, n));
        if (prop == GARB_FILL_OPACITY)
            c->s.fill_opacity = n;
        else
            c->s.stroke_opacity = n;
        break;
    case GARB_DISPLAY:
        c->s.display = !keyword(v, "none");
        break;
    case GARB_VISIBILITY:
        c->s.visible = keyword(v, "visible");
        break;
    case GARB_FILL_RULE:
        c->s.even_odd = keyword(v, "evenodd");
        break;
    case GARB_STROKE_WIDTH:
        if (!value(v, hypot(a->width, a->height) / sqrt(2), &n))
            return SVG_UNSUPPORTED;
        c->s.stroke_style.width = fmax(0, n);
        break;
    case GARB_STROKE_MITERLIMIT:
        if (!value(v, 1, &n))
            return SVG_UNSUPPORTED;
        c->s.stroke_style.miter_limit = fmax(1, n);
        break;
    case GARB_STROKE_LINECAP:
        c->s.stroke_style.cap = keyword(v, "round")    ? OS64_GEOMETRY_ROUND_CAP
                                : keyword(v, "square") ? OS64_GEOMETRY_SQUARE
                                                       : OS64_GEOMETRY_BUTT;
        break;
    case GARB_STROKE_LINEJOIN:
        c->s.stroke_style.join = keyword(v, "round")        ? OS64_GEOMETRY_ROUND_JOIN
                                 : keyword(v, "bevel")      ? OS64_GEOMETRY_BEVEL
                                 : keyword(v, "arcs")       ? OS64_GEOMETRY_ARCS
                                 : keyword(v, "miter-clip") ? OS64_GEOMETRY_MITER_CLIP
                                                            : OS64_GEOMETRY_MITER;
        break;
    case GARB_STROKE_DASHARRAY:
        c->dash_css = v;
        break;
    case GARB_STROKE_DASHOFFSET:
        c->dashoffset_css = v;
        break;
    case GARB_VECTOR_EFFECT:
        c->vector = !keyword(v, "none");
        c->unscaled_stroke = keyword(v, "non-scaling-stroke");
        break;
    case GARB_COLOR_INTERPOLATION:
        c->linear = keyword(v, "linearrgb");
        break;
    case GARB_TRANSFORM:
        c->transform_css = v;
        break;
    case GARB_FONT_FAMILY:
        if (v->nitems > 0) {
            c->family_css = v;
            c->family_box = NULL;
        }
        break;
    case GARB_FONT_SIZE:
        text_font_size(c, parent, v);
        break;
    case GARB_FONT_WEIGHT: {
        // Fonts 4 § 2.2: bolder and lighter step from the parent's weight.
        uint16_t up = parent->font_weight;
        if (keyword(v, "normal"))
            c->font_weight = 400;
        else if (keyword(v, "bold"))
            c->font_weight = 700;
        else if (keyword(v, "bolder"))
            c->font_weight = up < 350 ? 400 : up < 550 ? 700 : up < 900 ? 900 : up;
        else if (keyword(v, "lighter"))
            c->font_weight = up < 100 ? up : up < 550 ? 100 : up < 750 ? 400 : 700;
        else if (v->kind == GARB_V_NUMBER && isfinite(v->number))
            c->font_weight = (uint16_t)fmin(1000, fmax(1, v->number + .5));
        break;
    }
    case GARB_FONT_STYLE:
        c->italic = keyword(v, "italic") || keyword(v, "oblique");
        break;
    case GARB_LETTER_SPACING:
        // Its em is the element's own font size, which compute applies
        // first; a refused size refuses an em spacing resolved against it.
        // The computed length inherits, so an element's own spacing
        // replaces whatever it inherited, refused or not.
        if (keyword(v, "normal")) {
            c->letter_spacing = 0;
            c->spacing_refused = false;
        } else if (text_length(v, c->font_size, &c->letter_spacing))
            c->spacing_refused = c->size_refused && v->kind == GARB_V_LENGTH && v->unit == GARB_U_EM;
        else
            c->spacing_refused = true;
        break;
    case GARB_WHITE_SPACE:
        c->preserve = keyword(v, "pre") || keyword(v, "pre-wrap") || keyword(v, "break-spaces");
        break;
    case GARB_TEXT_ANCHOR:
        c->anchor = keyword(v, "middle") ? TEXT_ANCHOR_MIDDLE
                    : keyword(v, "end")  ? TEXT_ANCHOR_END
                                         : TEXT_ANCHOR_START;
        break;
    // Chrome's reading of each word (SVG_TEXT.md § 5). A dominant-baseline
    // of no-change or reset-size keeps the parent's, and use-script is
    // alphabetic for the scripts the layout shapes. An alignment-baseline of
    // baseline takes the dominant-baseline as auto does, where alphabetic
    // names the alphabetic baseline whatever the dominant one is.
    case GARB_DOMINANT_BASELINE:
        if (keyword(v, "auto"))
            c->dominant = TEXT_BASELINE_AUTO_UNRESOLVED;
        else if (keyword(v, "no-change") || keyword(v, "reset-size"))
            c->dominant = parent->dominant;
        else
            c->dominant = keyword(v, "alphabetic") || keyword(v, "use-script")
                              ? TEXT_BASELINE_AUTO
                          : keyword(v, "middle")  ? TEXT_BASELINE_MIDDLE
                          : keyword(v, "central") ? TEXT_BASELINE_CENTRAL
                                                  : TEXT_BASELINE_OTHER;
        break;
    case GARB_ALIGNMENT_BASELINE:
        c->alignment = keyword(v, "auto") || keyword(v, "baseline") ? TEXT_BASELINE_AUTO
                       : keyword(v, "alphabetic")                   ? TEXT_BASELINE_ALPHABETIC
                       : keyword(v, "middle")                       ? TEXT_BASELINE_MIDDLE
                       : keyword(v, "central")                      ? TEXT_BASELINE_CENTRAL
                                                                    : TEXT_BASELINE_OTHER;
        break;
    default:
        break;
    }
    return SVG_OK;
}
static bool image_inert(const Adapter *a, const os64_html_node_t *n)
{
    return a->mode == SVG_MODE_IMAGE && n->ns == OS64_HTML_NS_SVG &&
           (same_word(n->name, "script") || same_word(n->name, "animate") ||
            same_word(n->name, "animateMotion") || same_word(n->name, "animateTransform") ||
            same_word(n->name, "set") || same_word(n->name, "discard"));
}
static bool ignored(const os64_html_node_t *n)
{
    // Foreign-namespace data stays in the DOM but contributes no SVG
    // artwork, including SVG descendants nested beneath that data.
    return n->ns != OS64_HTML_NS_SVG ||
           (same_word(n->name, "defs") || same_word(n->name, "title") ||
            same_word(n->name, "desc") || same_word(n->name, "metadata") ||
            same_word(n->name, "style") || same_word(n->name, "script") ||
            same_word(n->name, "pattern") || same_word(n->name, "mask") ||
            same_word(n->name, "filter") || same_word(n->name, "marker") ||
            same_word(n->name, "clipPath") ||
            same_word(n->name, "linearGradient") || same_word(n->name, "radialGradient") ||
            same_word(n->name, "stop"));
}
// Instance IDs come from libsvg's bounded visit sequence. Records preserve
// inheritance without cloning the DOM or retaining pointers into a growable array.
static svg_status_t remember(Adapter *a, const svg_style_request_t *r)
{
    if (!r->instance || r->instance > SVG_VISITS_MAX || r->parent_instance >= r->instance)
        return SVG_PROVIDER_ERROR;
    if (r->instance >= a->capacity) {
        size_t capacity = a->capacity ? a->capacity * 2 : 16;
        while (capacity <= r->instance)
            capacity *= 2;
        if (capacity > SVG_VISITS_MAX + 1)
            capacity = SVG_VISITS_MAX + 1;
        void *p = NULL;
        os64_geometry_status_t status =
            a->memory.alloc(a->memory.context, capacity * sizeof(Instance), &p);
        if (status != OS64_GEOMETRY_OK || !p)
            return status == OS64_GEOMETRY_LIMIT ? SVG_LIMIT : SVG_NO_MEMORY;
        os64_memset(p, 0, capacity * sizeof(Instance));
        if (a->instances) {
            os64_memcpy(p, a->instances, a->capacity * sizeof(Instance));
            a->memory.free(a->memory.context, a->instances, a->capacity * sizeof(Instance));
        }
        a->instances = p;
        a->capacity = capacity;
    }
    Instance parent = a->instances[r->parent_instance];
    if (r->parent_instance && !parent.source)
        return SVG_PROVIDER_ERROR;
    a->instances[r->instance] = (Instance){
        .source = (const void *)(uintptr_t)r->source,
        .parent = r->parent_instance,
        .width = parent.source ? parent.width : a->width,
        .height = parent.source ? parent.height : a->height,
        .instanced = parent.instanced || (parent.source && parent.source->ns == OS64_HTML_NS_SVG &&
                                          same_word(parent.source->name, "use"))};
    return SVG_OK;
}
static bool svg_named(const os64_html_node_t *n, const char *name)
{
    return n && n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_SVG && same_word(n->name, name);
}
// The style of `below`, a text's character data, under the text's instance
// (§ Text): its parent elements up to the text (tspans and links, which the
// scene has no instance for) and from there the instance chain. A tspan's
// display:none hides what is under it however deep, so those elements
// keep a hidden parent hidden, as the scene's groups do for their subtrees,
// and their opacities multiply into `text_opacity`.
static svg_status_t compute_below(Adapter *a, const os64_html_node_t *below, uint64_t instance,
                                  Computed *c)
{
    const os64_html_node_t *chain[SVG_DEPTH_MAX];
    size_t depth = 0, nbelow = 0;
    const os64_html_node_t *p = NULL;
    const os64_html_node_t *top = instance ? a->instances[instance].source : NULL;
    for (p = below ? below->parent : NULL; p && p != top && p->kind == OS64_HTML_ELEMENT;
         p = p->parent) {
        if (depth == SVG_DEPTH_MAX)
            return SVG_LIMIT;
        if (instance && a->instances[instance].instanced &&
            garb_style_needs_substitution(a->cascade, p))
            return SVG_UNSUPPORTED;
        chain[depth++] = p;
    }
    nbelow = depth;
    while (instance) {
        Instance record = a->instances[instance];
        p = record.source;
        if (depth == SVG_DEPTH_MAX)
            return SVG_LIMIT;
        // Source-selector matching is reusable, DOM-resolved custom properties
        // are not. Instance substitution is outside this profile (SVG_INSTANCES.md).
        if (record.instanced && garb_style_needs_substitution(a->cascade, p))
            return SVG_UNSUPPORTED;
        chain[depth++] = p;
        instance = record.parent;
    }
    for (p = p ? p->parent : NULL; p && p->kind == OS64_HTML_ELEMENT; p = p->parent) {
        if (depth == SVG_DEPTH_MAX)
            return SVG_LIMIT;
        chain[depth++] = p;
    }
    *c = initial(a->initial_color);
    while (depth) {
        if (!adapter_spend(a, 1))
            return a->stopped;
        const os64_html_node_t *p = chain[--depth];
        Computed parent = *c;
        c->s.opacity = 1;
        c->opacity_css = NULL;
        c->clip_css = NULL;
        c->s.transform = identity;
        c->transform_css = NULL;
        c->s.display = true;
        c->vector = c->unscaled_stroke = false;
        c->alignment = TEXT_BASELINE_AUTO;
        // SVG's UA rule clips nested svg and symbol viewports by default.
        c->overflow[0] = c->overflow[1] =
            p->ns == OS64_HTML_NS_SVG && (same_word(p->name, "svg") || same_word(p->name, "symbol"))
                ? 1
                : 0;
        garb_style_t style = garb_style_for(a->cascade, p);
        // Resolve color first. An inherited currentColor paint stays symbolic
        // until the descendant's own color has been computed.
        const garb_val_t *cv = a->measuring ? NULL : winner(a->cascade, p, GARB_COLOR);
        if (cv) {
            svg_status_t s = apply(a, c, &parent, GARB_COLOR, cv);
            if (s != SVG_OK)
                return s;
        }
        // The font size next: letter-spacing's em is the element's own size.
        const garb_val_t *fs = a->clip_style ? NULL : winner(a->cascade, p, GARB_FONT_SIZE);
        if (fs)
            (void)apply(a, c, &parent, GARB_FONT_SIZE, fs);
        for (int32_t j = 0; j < style.n; ++j) {
            if (!adapter_spend(a, 1))
                return a->stopped;
            garb_prop_t prop = style.sets[j].prop;
            if (prop == GARB_COLOR || prop == GARB_FONT_SIZE)
                continue;
            // Clip silhouettes have no fill, stroke, opacity or color-space
            // paint semantics; even unsupported paint values cannot alter them.
            if (a->clip_style && prop != GARB_DISPLAY && prop != GARB_VISIBILITY &&
                prop != GARB_TRANSFORM && prop != GARB_CLIP_PATH && prop != GARB_CLIP_RULE)
                continue;
            // A box is geometry alone: paint is never computed for one, so
            // no value the painter refuses can refuse a measure, and the
            // paint checks occurrence makes find nothing to refuse. Overflow
            // clips the drawing and never a box, so it is not read either.
            // Text's own properties place its characters, so a box reads
            // them; a value of one the layout cannot take omits the text in
            // the drawing and the measure alike.
            if (a->stroking ? !stroke_property(prop)
                            : a->measuring && prop != GARB_DISPLAY && prop != GARB_VISIBILITY &&
                                  prop != GARB_TRANSFORM && !text_property(prop))
                continue;
            // HTML ancestors contribute inherited paint/color, not their box
            // transforms. The outer SVG's CSS transform is painted by flow.
            if (prop == GARB_TRANSFORM && p->ns != OS64_HTML_NS_SVG)
                continue;
            svg_status_t s = apply(a, c, &parent, prop, &style.sets[j].value);
            if (s != SVG_OK)
                return s;
        }
        // The outer CSS box includes HTML presentation hints and the face
        // ink; its resolved color is the SVG subtree's inheritance boundary.
        // Its font and letter-spacing are the boundary too, as flow computed
        // them (an em spacing against flow's size, not this reading's).
        if (p == a->root && a->mode == SVG_MODE_INLINE) {
            c->color = a->root_color;
            if (a->root_style) {
                c->font_size = a->root_font_px;
                c->size_refused = false;
                c->letter_spacing = a->root_spacing_px;
                c->spacing_refused = false;
                c->family_box = &a->root_style->family;
                c->family_css = NULL;
                c->font_weight = a->root_style->font_weight;
                c->italic = a->root_style->font_style == FLOW_FONT_ITALIC;
            }
        }
        // White space as Chrome's UA sheet gives it where no author rule
        // sets white-space: xml:space on a text, tspan or textPath is pre
        // (preserve) or nowrap (default), a text is otherwise nowrap and so
        // inherits nothing, and a tspan, textPath or link inherits.
        if (below && depth <= nbelow && !winner(a->cascade, p, GARB_WHITE_SPACE)) {
            bool own = depth == nbelow || svg_named(p, "tspan") || svg_named(p, "textPath");
            const char *space = own ? attr(p, "xml:space") : "";
            if (same_word(space, "preserve"))
                c->preserve = true;
            else if (same_word(space, "default") || depth == nbelow)
                c->preserve = false;
        }
        // A dominant-baseline of auto keeps the parent's on a tspan or link
        // inside a text and is alphabetic on any other element, as Chrome
        // draws it.
        if (c->dominant == TEXT_BASELINE_AUTO_UNRESOLVED)
            c->dominant = depth < nbelow ? parent.dominant : TEXT_BASELINE_AUTO;
        if (depth < nbelow)
            c->s.display = c->s.display && parent.s.display;
        if (depth < nbelow && c->s.display && c->opacity_css) {
            double opacity;
            if (!value(c->opacity_css, 1, &opacity))
                return SVG_UNSUPPORTED;
            c->text_opacity *= fmax(0, fmin(1, opacity));
        }
        // Chrome applies no transform of a tspan or link, written or styled.
        if (p->ns == OS64_HTML_NS_SVG && depth >= nbelow &&
            !winner(a->cascade, p, GARB_TRANSFORM)) {
            Scanner scan;
            if (!scanner(attr(p, "transform"), &scan))
                return SVG_LIMIT;
            if (!adapter_spend(a, scan.left))
                return a->stopped;
            // Other browsers measure an element whose transform they cannot
            // read as if it had none; the painter refuses to draw it.
            if (!transform_attribute(scan.p, &c->s.transform)) {
                if (!a->measuring)
                    return SVG_MALFORMED;
                c->s.transform = identity;
            }
        }
    }
    if (c->current_fill)
        c->s.fill.argb = c->color;
    if (c->current_stroke)
        c->s.stroke.argb = c->color;
    return SVG_OK;
}
static svg_status_t compute(Adapter *a, uint64_t instance, Computed *c)
{
    const os64_html_node_t *n = instance ? a->instances[instance].source : NULL;
    if (n && n->kind != OS64_HTML_ELEMENT)
        return compute_below(a, n, a->instances[instance].parent, c);
    return compute_below(a, NULL, instance, c);
}
static svg_status_t acquire(void *ctx, svg_mode_t mode, void **snapshot, uint64_t *root)
{
    Adapter *a = ctx;
    if (mode != a->mode)
        return SVG_UNSUPPORTED;
    a->pin = os64_html_pin(a->doc);
    if (!a->pin)
        return SVG_LIMIT;
    *snapshot = a;
    *root = (uintptr_t)a->root;
    return SVG_OK;
}
static void release(void *ctx, void *snapshot)
{
    Adapter *a = ctx;
    (void)snapshot;
    os64_html_unpin(a->doc, a->pin);
    a->pin = 0;
    if (a->instances)
        a->memory.free(a->memory.context, a->instances, a->capacity * sizeof(Instance));
    a->instances = NULL;
    a->capacity = 0;
}
static const os64_html_node_t *element(Adapter *a, const os64_html_node_t *n)
{
    while (n && n->kind != OS64_HTML_ELEMENT) {
        if (!adapter_spend(a, 1))
            return NULL;
        n = n->next;
    }
    return n;
}
static bool basic_shape(const os64_html_node_t *n)
{
    return n->ns == OS64_HTML_NS_SVG &&
           (same_word(n->name, "rect") || same_word(n->name, "circle") ||
            same_word(n->name, "ellipse") || same_word(n->name, "line") ||
            same_word(n->name, "polyline") || same_word(n->name, "polygon"));
}
// Geometry is non-inherited. Follow ancestry only for an explicit inherit,
// keeping percentages symbolic until the consuming shape's viewport is known.
static svg_status_t geometry_value(Adapter *a, uint64_t instance, garb_prop_t prop, double percent,
                                   double initial_value, double *out)
{
    *out = initial_value;
    const os64_html_node_t *n = a->instances[instance].source;
    size_t depth = 0;
    while (n && n->kind == OS64_HTML_ELEMENT) {
        if (++depth > SVG_DEPTH_MAX)
            return SVG_LIMIT;
        if (!adapter_spend(a, 1))
            return a->stopped;
        const garb_val_t *v = winner(a->cascade, n, prop);
        if (!v || keyword(v, "auto"))
            return SVG_OK;
        if (v->kind == GARB_V_WIDE) {
            if (!same_word(v->keyword, "inherit"))
                return SVG_OK;
            uint64_t parent = instance ? a->instances[instance].parent : 0;
            n = parent ? a->instances[parent].source : n->parent;
            instance = parent;
            continue;
        }
        if (a->clip_geometry && v->kind == GARB_V_PERCENTAGE)
            return SVG_UNSUPPORTED; // No resolved local percentage basis.
        return value(v, percent, out) ? SVG_OK : SVG_UNSUPPORTED;
    }
    return SVG_OK;
}
static svg_status_t nested_viewport(Adapter *a, const svg_style_request_t *r, const Computed *c,
                                    svg_style_t *out)
{
    const os64_html_node_t *n = (const void *)(uintptr_t)r->source;
    uint64_t parent = r->parent_instance;
    const os64_html_node_t *host = parent ? a->instances[parent].source : NULL;
    bool referenced = host && host->ns == OS64_HTML_NS_SVG && same_word(host->name, "use");
    if (same_word(n->name, "symbol") && (*attr(n, "refX") || *attr(n, "refY")))
        return SVG_UNSUPPORTED;
    double w = NAN, h = NAN, x, y;
    svg_status_t status = SVG_OK;
    if (referenced) {
        status = geometry_value(a, parent, GARB_WIDTH, a->width, NAN, &w);
        if (status == SVG_OK)
            status = geometry_value(a, parent, GARB_HEIGHT, a->height, NAN, &h);
    }
    if (status == SVG_OK && isnan(w))
        status = geometry_value(a, r->instance, GARB_WIDTH, a->width, a->width, &w);
    if (status == SVG_OK && isnan(h))
        status = geometry_value(a, r->instance, GARB_HEIGHT, a->height, a->height, &h);
    if (status == SVG_OK)
        status = geometry_value(a, r->instance, GARB_X, a->width, 0, &x);
    if (status == SVG_OK)
        status = geometry_value(a, r->instance, GARB_Y, a->height, 0, &y);
    if (status != SVG_OK)
        return status;
    if (w <= 0 || h <= 0) {
        // A zero-sized viewport draws nothing. A measure still places what
        // it holds by its x and y, and by no viewBox mapping, as Chrome
        // places it.
        out->display = false;
        if (!a->measuring)
            return SVG_OK;
        out->transform = multiply(out->transform, (Map){1, 0, 0, 1, x, y});
        a->instances[r->instance].width = fmax(w, 0);
        a->instances[r->instance].height = fmax(h, 0);
        return finite_map(out->transform) ? SVG_OK : SVG_LIMIT;
    }
    Map content;
    double uw, uh;
    status = viewport_map(n, w, h, &uw, &uh, &content);
    if (status == SVG_PENDING && !a->measuring) {
        out->display = false; // A zero viewBox draws nothing.
        return SVG_OK;
    }
    if (status == SVG_PENDING)
        status = SVG_OK; // A measure reads it as no viewBox, as Chrome does.
    if (status != SVG_OK)
        return status;
    // Scroll/auto require a scrolling or visibility policy beyond this static profile.
    if (c->overflow[0] == 2 || c->overflow[0] == 3 || c->overflow[1] == 2 || c->overflow[1] == 3)
        return SVG_UNSUPPORTED;
    int overflow[2] = {c->overflow[0], c->overflow[1]};
    for (int i = 0; i < 2; ++i)
        if (c->overflow[1 - i] != 0 && c->overflow[1 - i] != 4) {
            if (overflow[i] == 0)
                overflow[i] = 3;
            if (overflow[i] == 4)
                overflow[i] = 1;
        }
    if ((overflow[0] != 0) != (overflow[1] != 0))
        return SVG_UNSUPPORTED; // One-axis clip/visible needs an unbounded strip mask.
    out->viewport = (svg_viewport_t){true, overflow[0] != 0, w, h, content};
    out->transform = multiply(out->transform, (Map){1, 0, 0, 1, x, y});
    if (!finite_map(out->transform))
        return SVG_LIMIT;
    a->instances[r->instance].width = uw;
    a->instances[r->instance].height = uh;
    return SVG_OK;
}
static svg_status_t line_coordinate(Adapter *a, const os64_html_node_t *n, const char *name,
                                    double percent, double *out)
{
    Scanner s;
    *out = 0;
    if (!scanner(attr(n, name), &s))
        return SVG_LIMIT;
    if (!adapter_spend(a, s.left))
        return a->stopped;
    double parsed;
    if (!number(&s, &parsed))
        return SVG_OK; // Invalid coordinates use the attribute's initial zero.
    if (s.left && *s.p == '%') {
        if (a->clip_geometry)
            return SVG_UNSUPPORTED;
        parsed *= percent / 100;
        ++s.p;
        --s.left;
    } else if (s.left >= 2 && s.p[0] == 'p' && s.p[1] == 'x') {
        s.p += 2;
        s.left -= 2;
    }
    ws(&s);
    if (s.left)
        return SVG_UNSUPPORTED;
    if (!isfinite(parsed))
        return SVG_LIMIT;
    *out = parsed;
    return SVG_OK;
}
// In a measure, geometry it cannot resolve (a unit or calc() in a length, a
// CSS transform it cannot resolve, a reference
// it cannot follow) refuses the element it belongs to: the element is
// marked, a read of its own box is refused, and the boxes around it leave
// it out, as they leave out a kind yonder does not draw. Its subtree's
// groups refuse with it; a path or shape in it answers its own geometry
// where that resolves without it. Inside a use's instance the use refuses
// too (instances have no rows of their own), and the boxes around the use
// count what of it did resolve. A limit, memory or cancellation still ends
// the whole measure.
static bool measure_refuses(Adapter *a, uint64_t instance, svg_status_t status, uint8_t how)
{
    if (!a->measuring || (status != SVG_UNSUPPORTED && status != SVG_MALFORMED))
        return false;
    a->instances[instance].refused = how;
    // The use outermost in the instance chain is drawn, so it has an item.
    uint64_t host = instance;
    while (host && a->instances[host].instanced)
        host = a->instances[host].parent;
    if (host != instance && host && !a->instances[host].refused)
        a->instances[host].refused = MEASURE_REFUSED_ITEM;
    return true;
}
static svg_status_t shape_of(Adapter *a, const svg_style_request_t *r, svg_shape_t *out)
{
    const os64_html_node_t *n = (const void *)(uintptr_t)r->source;
    *out = (svg_shape_t){0};
    if (same_word(n->name, "polyline") || same_word(n->name, "polygon")) {
        out->kind = same_word(n->name, "polygon") ? SVG_SHAPE_POLYGON : SVG_SHAPE_POLYLINE;
        const char *points = attr(n, "points");
        size_t len = 0;
        while (len <= 1048576 && points[len])
            ++len;
        if (len > 1048576)
            return SVG_LIMIT;
        out->points = (svg_string_t){points, len};
        return SVG_OK;
    }
    if (same_word(n->name, "line")) {
        out->kind = SVG_SHAPE_LINE;
        const char *names[] = {"x1", "y1", "x2", "y2"};
        double *coords[] = {&out->x, &out->y, &out->x2, &out->y2};
        for (size_t i = 0; i < 4; ++i) {
            svg_status_t status =
                line_coordinate(a, n, names[i], i % 2 ? a->height : a->width, coords[i]);
            if (status != SVG_OK)
                return status;
        }
        return SVG_OK;
    }
    bool rect = same_word(n->name, "rect"), circle = same_word(n->name, "circle");
    out->kind = rect ? SVG_SHAPE_RECT : SVG_SHAPE_ELLIPSE;
    const garb_prop_t props[] = {rect ? GARB_X : GARB_CX,
                                 rect ? GARB_Y : GARB_CY,
                                 GARB_WIDTH,
                                 GARB_HEIGHT,
                                 GARB_RX,
                                 GARB_RY,
                                 GARB_R};
    double *coords[] = {&out->x, &out->y, &out->width, &out->height, &out->rx, &out->ry, &out->rx};
    for (size_t i = 0; i < 7; ++i) {
        if ((!rect && (i == 2 || i == 3)) || (circle && (i == 4 || i == 5)) || (!circle && i == 6))
            continue;
        double percent = i == 6  ? hypot(a->width, a->height) / sqrt(2)
                         : i % 2 ? a->height
                                 : a->width;
        svg_status_t status =
            geometry_value(a, r->instance, props[i], percent, i == 4 || i == 5 ? -1 : 0, coords[i]);
        if (status != SVG_OK)
            return status;
    }
    if (circle)
        out->ry = out->rx;
    // SVG2 auto copies the other used radius. Both auto gives zero.
    if (out->rx < 0)
        out->rx = fmax(0, out->ry);
    if (out->ry < 0)
        out->ry = out->rx;
    return SVG_OK;
}
static svg_status_t shape(void *ctx, void *snapshot, const svg_style_request_t *r, svg_shape_t *out)
{
    Adapter *a = ctx;
    (void)snapshot;
    svg_status_t status = shape_of(a, r, out);
    // A refused shape keeps its item with no points, which adds nothing to
    // any box around it.
    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_ITEM)) {
        *out = (svg_shape_t){.kind = SVG_SHAPE_POLYLINE, .points = {"", 0}};
        return SVG_OK;
    }
    return status;
}
// What a text draws: its character data, and its tspans' and links' (a
// link styles and places its characters as a tspan does). Every other
// child is skipped with its subtree, as Chrome and Firefox skip it
// (SVG_TEXT.md § 1).
static bool text_container(const os64_html_node_t *n)
{
    return svg_named(n, "tspan") || svg_named(n, "a");
}
// The character data after `from` (NULL: the first) in `text`'s tree
// order, through its tspans and links.
static const os64_html_node_t *text_next(Adapter *a, const os64_html_node_t *text,
                                         const os64_html_node_t *from)
{
    const os64_html_node_t *n = from ? from : text;
    bool down = from == NULL;
    for (;;) {
        if (!adapter_spend(a, 1))
            return NULL;
        if (down && n->first_child && (n == text || text_container(n)))
            n = n->first_child;
        else {
            while (n != text && !n->next)
                n = n->parent;
            if (n == text)
                return NULL;
            n = n->next;
        }
        down = true;
        if (n->kind == OS64_HTML_TEXT)
            return n;
    }
}
// The text element a character-data node is drawn under.
static const os64_html_node_t *text_of(const os64_html_node_t *n)
{
    for (n = n->parent; n && !svg_named(n, "text"); n = n->parent)
        if (!text_container(n))
            return NULL;
    return n;
}
// Text is drawn, and measured, when the adapter has fonts.
static bool text_drawn(const Adapter *a)
{
    return a->text && a->text->fonts && a->text->text;
}
static svg_node_kind_t node_kind(const os64_html_node_t *n)
{
    if (n->ns != OS64_HTML_NS_SVG)
        return SVG_NODE_UNSUPPORTED;
    if (same_word(n->name, "g") || same_word(n->name, "svg") || same_word(n->name, "symbol"))
        return SVG_NODE_GROUP;
    if (same_word(n->name, "path"))
        return SVG_NODE_PATH;
    if (same_word(n->name, "use"))
        return SVG_NODE_USE;
    return basic_shape(n) ? SVG_NODE_SHAPE : SVG_NODE_UNSUPPORTED;
}
static svg_status_t node(void *ctx, void *snapshot, uint64_t source, svg_node_t *out)
{
    Adapter *a = ctx;
    (void)snapshot;
    const os64_html_node_t *n = (const void *)(uintptr_t)source;
    if (n->kind != OS64_HTML_ELEMENT) {
        // A text's character data: a glyph leaf, its siblings the text's
        // next character data.
        out->kind = SVG_NODE_GLYPHS;
        out->first_child = 0;
        const os64_html_node_t *text = text_of(n);
        out->next_sibling = text ? (uintptr_t)text_next(a, text, n) : 0;
        return a->stopped;
    }
    bool text = svg_named(n, "text") && text_drawn(a);
    out->kind = text ? SVG_NODE_GROUP : node_kind(n);
    out->first_child = text                        ? (uintptr_t)text_next(a, n, NULL)
                       : out->kind == SVG_NODE_GROUP ? (uintptr_t)element(a, n->first_child)
                                                     : 0;
    out->next_sibling = (uintptr_t)element(a, n->next);
    return a->stopped;
}
static svg_status_t gradient_paint(Adapter *, const garb_val_t *, uint32_t, unsigned,
                                   svg_paint_t *);
// Where an element is placed, into `out`, whose transform holds its
// attribute's: a CSS transform in its place (none for an inline root or a
// glyph leaf, whose `c` has none), the standalone root's origin, a use's x
// and y, and a nested svg's or an instanced symbol's viewport. What the
// drawing composes, and what getCTM composes for an element it leaves out,
// so both refuse what places an element and has no resolver here: a
// transform-origin, or a translate, rotate or scale property, on an
// element that is shown or measured (an inline root's are flow's).
static svg_status_t placement(Adapter *a, const svg_style_request_t *r, bool symbol, const Computed *c,
                              svg_style_t *out)
{
    const os64_html_node_t *n = (const void *)(uintptr_t)r->source;
    bool inline_root = n == a->root && a->mode == SVG_MODE_INLINE;
    svg_status_t status = SVG_OK;
    if (!inline_root && c->transform_css) {
        status = css_transform(c->transform_css, &out->transform);
        if (status != SVG_OK)
            return status;
    }
    if (n == a->root && a->mode == SVG_MODE_IMAGE) {
        // The standalone root's default transform origin is its viewport
        // center, outside viewBox. Explicit origins require a separate resolver.
        double x = a->image_viewport.width / 2, y = a->image_viewport.height / 2;
        out->transform = multiply((Map){1, 0, 0, 1, x, y},
                                  multiply(out->transform, (Map){1, 0, 0, 1, -x, -y}));
        out->viewport = a->image_viewport;
    }
    if (n->ns == OS64_HTML_NS_SVG && same_word(n->name, "use")) {
        double x, y;
        status = geometry_value(a, r->instance, GARB_X, a->width, 0, &x);
        if (status == SVG_OK)
            status = geometry_value(a, r->instance, GARB_Y, a->height, 0, &y);
        if (status != SVG_OK)
            return status;
        out->transform = multiply(out->transform, (Map){1, 0, 0, 1, x, y});
        if (!finite_map(out->transform))
            return SVG_LIMIT;
    }
    if (n != a->root && n->ns == OS64_HTML_NS_SVG && (symbol || same_word(n->name, "svg")))
        status = nested_viewport(a, r, c, out);
    if (status != SVG_OK || inline_root || (!out->display && !a->measuring))
        return status;
    const garb_prop_t refused[] = {GARB_TRANSFORM_ORIGIN, GARB_TRANSLATE, GARB_ROTATE, GARB_SCALE};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i)
        if (winner(a->cascade, n, refused[i]))
            return SVG_UNSUPPORTED;
    return SVG_OK;
}
// An element's dashes in user units, their values in the adapter: none for a
// pattern with nothing above zero.
static svg_status_t dash_pattern(Adapter *a, const Computed *c, svg_dash_t *out)
{
    *out = (svg_dash_t){0};
    if (!c->dash_css || keyword(c->dash_css, "none"))
        return SVG_OK;
    if (c->dash_css->nitems <= 0 || c->dash_css->nitems > (int32_t)SVG_DASH_MAX)
        return SVG_UNSUPPORTED;
    double percent = hypot(a->width, a->height) / sqrt(2);
    bool nonzero = false;
    for (int32_t i = 0; i < c->dash_css->nitems; ++i) {
        if (!value(&c->dash_css->items[i], percent, &a->dash_values[i]))
            return SVG_UNSUPPORTED;
        nonzero |= a->dash_values[i] > 0;
    }
    if (!nonzero)
        return SVG_OK;
    out->values = a->dash_values;
    out->count = (size_t)c->dash_css->nitems;
    return !c->dashoffset_css || value(c->dashoffset_css, percent, &out->offset) ? SVG_OK
                                                                                  : SVG_UNSUPPORTED;
}
// How long `node` says its path is, for its dashes: 0 for nothing said and for
// a number below 0, which is ignored. False is a solid stroke: the attribute
// is there and is 0, as an empty one and a text that is no number are, which
// is how pathLength.baseVal reads them.
static bool dash_path_length(const os64_html_node_t *node, double *out)
{
    *out = 0;
    const os64_html_attr_t *written = os64_html_attr(node, "pathLength");
    if (!written)
        return true;
    const char *text = written->value ? written->value : "";
    double length = 0;
    svg_number_attribute((svg_string_t){text, os64_strlen(text)}, &length);
    *out = length > 0 ? length : 0;
    return length != 0;
}
// The style of an element the scene draws, once its instance is remembered.
static svg_status_t occurrence(Adapter *a, const svg_style_request_t *r, bool symbol, svg_style_t *out,
                               svg_string_t *d)
{
    const os64_html_node_t *n = (const void *)(uintptr_t)r->source;
    a->width = a->instances[r->instance].width;
    a->height = a->instances[r->instance].height;
    Computed c;
    svg_status_t status = compute(a, r->instance, &c);
    if (status != SVG_OK)
        return status;
    *out = c.s;
    // Inline roots leave their outer box effects to flow. Image roots own
    // these effects, including opacity of the complete image contents.
    bool inline_root = n == a->root && a->mode == SVG_MODE_INLINE;
    // A glyph leaf's transform and clip are its text's, which its group
    // already applies. Its opacity is its tspans' and links' product: the
    // leaf composites its own glyphs as one group, where Chrome composites
    // each tspan as one (DEBTS § SVG text).
    bool glyphs = n->kind != OS64_HTML_ELEMENT;
    if (inline_root || glyphs) {
        out->opacity = glyphs ? c.text_opacity : 1;
        out->transform = identity;
    }
    if (glyphs)
        c.opacity_css = c.transform_css = c.clip_css = NULL;
    if (!out->display)
        return SVG_OK;
    if (!inline_root && c.opacity_css) {
        double opacity;
        if (!value(c.opacity_css, 1, &opacity))
            return SVG_UNSUPPORTED;
        out->opacity = fmax(0, fmin(1, opacity));
    }
    status = placement(a, r, symbol, &c, out);
    if (status != SVG_OK || !out->display)
        return status;
    a->instances[r->instance].clip_css = c.clip_css;
    bool path = n->ns == OS64_HTML_NS_SVG && same_word(n->name, "path");
    bool geometry = path || basic_shape(n) || glyphs;
    if (geometry && out->visible && out->stroke.kind != SVG_PAINT_NONE) {
        if (c.vector)
            return SVG_UNSUPPORTED;
        status = dash_pattern(a, &c, &out->dash);
        if (status != SVG_OK)
            return status;
        // Glyphs are a text node's, which has no attribute to say a length.
        if (out->dash.count && !dash_path_length(n, &out->dash.path_length))
            out->dash = (svg_dash_t){0};
    }
    if (geometry && out->visible) {
        status = gradient_paint(a, c.fill_css, c.color, 0, &out->fill);
        if (status == SVG_OK)
            status = gradient_paint(a, c.stroke_css, c.color, 1, &out->stroke);
        if (status != SVG_OK)
            return status;
    }
    if (c.linear)
        return SVG_UNSUPPORTED;
    // Features absent from the prepared-scene profile must not masquerade as
    // ordinary solid artwork. CSS declarations not read by garb are also
    // recorded by the page's existing skipped-style diagnostics.
    const char *unsupported[] = {"mask",       "filter",     "marker-start",
                                 "marker-mid", "marker-end", "paint-order"};
    for (size_t i = 0; i < sizeof(unsupported) / sizeof(unsupported[0]) && !a->measuring; ++i) {
        const char *v = attr(n, unsupported[i]);
        if (*v && !same_word(v, "none") && !same_word(v, "normal"))
            return SVG_UNSUPPORTED;
    }
    // Hidden shapes still supply geometry for bounds, but their unresolved
    // paint URLs must not reach the scene's supported-paint validation.
    if (!geometry || !out->visible) {
        out->fill.kind = SVG_PAINT_NONE;
        out->stroke.kind = SVG_PAINT_NONE;
    }
    if (basic_shape(n) && same_word(n->name, "line"))
        out->fill.kind = SVG_PAINT_NONE;
    const char *data = path ? attr(n, "d") : "";
    size_t len = 0;
    while (len <= 1048576 && data[len])
        ++len;
    if (len > 1048576)
        return SVG_LIMIT;
    *d = (svg_string_t){data, len};
    return SVG_OK;
}
// ── Text ────────────────────────────────────────────────────────────────
//
// A text element is a GROUP; its children are its character-data nodes in
// tree order, through its tspans and links, each a GLYPHS leaf whose style
// is its parent elements' (compute_below). The text is laid out once per
// instance when the scene first meets it (text_layout), at the reference
// size svg.h describes, and each leaf answers its own glyphs and the
// text's box from that layout. What the layout does not draw (textPath,
// rotate, textLength, a baseline word it does not place, a tspan's
// clip-path, mask or filter, a size or a spacing it cannot resolve, a
// position list it cannot read, a face that will not open) omits the
// whole text, which is counted as any omitted element is; under a
// display:none tspan none of these is consulted.

static svg_status_t text_alloc(const os64_geometry_memory_t *m, size_t bytes, void **out)
{
    *out = NULL;
    os64_geometry_status_t status = m->alloc(m->context, bytes, out);
    if (status == OS64_GEOMETRY_OK && *out)
        return SVG_OK;
    *out = NULL;
    return status == OS64_GEOMETRY_LIMIT ? SVG_LIMIT : SVG_NO_MEMORY;
}
static void text_release(const os64_geometry_memory_t *m, void *p, size_t bytes)
{
    if (p)
        m->free(m->context, p, bytes);
}
// `*array` of `*capacity` entries grown to hold `need`, doubling.
static svg_status_t text_grow(const os64_geometry_memory_t *m, void **array, size_t *capacity,
                              size_t need, size_t size)
{
    if (need <= *capacity)
        return SVG_OK;
    size_t capacity_now = *capacity ? *capacity : 8;
    while (capacity_now < need) {
        if (capacity_now > SIZE_MAX / 2 / size)
            return SVG_LIMIT;
        capacity_now *= 2;
    }
    void *p;
    svg_status_t status = text_alloc(m, capacity_now * size, &p);
    if (status != SVG_OK)
        return status;
    if (*array) {
        os64_memcpy(p, *array, *capacity * size);
        m->free(m->context, *array, *capacity * size);
    }
    *array = p;
    *capacity = capacity_now;
    return SVG_OK;
}
static svg_status_t text_font_status(os64_font_status_t status)
{
    return status == OS64_FONT_NO_MEMORY ? SVG_NO_MEMORY
           : status == OS64_FONT_LIMIT   ? SVG_LIMIT
                                         : SVG_UNSUPPORTED;
}

// ── The glyph cache (svg.h) ──
//
// Entries never move, so an outline's address holds while it is cached: a
// scene keeps pointers to the outlines it names. A glyph is keyed by the
// font identity the text context gave the face it came from (unique within
// the context, and yonder has one) and its index; the text engine's
// missing-glyph cell, which is the same cell whatever the face, is font 0.
// `pin` is the serial of the preparation under way; an entry it has named
// is never evicted while it runs.
typedef struct {
    uint64_t font, used, pin;
    uint32_t glyph;
    bool live;
    svg_glyph_outline_t outline;
    size_t bytes;
} GlyphEntry;
#define GLYPH_SLOTS (2 * YONDER_SVG_GLYPH_ENTRIES)
struct yonder_svg_glyphs {
    os64_geometry_memory_t memory;
    // One block, made at the first glyph kept: the entries, the hash table
    // (an entry's index + 1, 0 empty, linear probing) and the free entries.
    GlyphEntry *entries;
    uint32_t *slots, *free_entries;
    size_t nfree, count, bytes;
    uint64_t clock, pin;
    bool busy;
    yonder_svg_glyphs_stats_t stats;
};
#define GLYPH_BLOCK                                                                   \
    ((size_t)YONDER_SVG_GLYPH_ENTRIES * (sizeof(GlyphEntry) + sizeof(uint32_t)) + \
     (size_t)GLYPH_SLOTS * sizeof(uint32_t))
// Outline identities: one a made outline, never reused in the process, so
// a raster key naming one names exactly those contours.
static uint64_t s_glyph_identity;
// Preparations that lay text out, so the cache can tell this one's glyphs.
static uint64_t s_text_serial;

yonder_svg_glyphs_t *yonder_svg_glyphs_create(const os64_geometry_memory_t *memory)
{
    if (!memory || !memory->alloc || !memory->free)
        return NULL;
    void *p;
    if (text_alloc(memory, sizeof(yonder_svg_glyphs_t), &p) != SVG_OK)
        return NULL;
    yonder_svg_glyphs_t *c = p;
    *c = (yonder_svg_glyphs_t){.memory = *memory};
    return c;
}
static size_t glyph_home(uint64_t font, uint32_t glyph)
{
    uint64_t h = (font * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)glyph * 0xC2B2AE3D27D4EB4Full);
    h ^= h >> 31;
    return (size_t)(h % GLYPH_SLOTS);
}
static int64_t glyph_find(const yonder_svg_glyphs_t *c, uint64_t font, uint32_t glyph)
{
    for (size_t i = glyph_home(font, glyph);; i = (i + 1) % GLYPH_SLOTS) {
        uint32_t v = c->slots[i];
        if (!v)
            return -1;
        const GlyphEntry *e = &c->entries[v - 1];
        if (e->font == font && e->glyph == glyph)
            return v - 1;
    }
}
// Entry `at` off the table, closing the gap behind it so every probe
// still reaches its entry.
static void glyph_unslot(yonder_svg_glyphs_t *c, size_t at)
{
    size_t hole = glyph_home(c->entries[at].font, c->entries[at].glyph);
    while (c->slots[hole] != at + 1)
        hole = (hole + 1) % GLYPH_SLOTS;
    for (size_t j = (hole + 1) % GLYPH_SLOTS; c->slots[j]; j = (j + 1) % GLYPH_SLOTS) {
        const GlyphEntry *e = &c->entries[c->slots[j] - 1];
        size_t home = glyph_home(e->font, e->glyph);
        bool stays = hole <= j ? home > hole && home <= j : home > hole || home <= j;
        if (!stays) {
            c->slots[hole] = c->slots[j];
            hole = j;
        }
    }
    c->slots[hole] = 0;
}
static void glyph_evict(yonder_svg_glyphs_t *c, size_t at)
{
    GlyphEntry *e = &c->entries[at];
    glyph_unslot(c, at);
    text_release(&c->memory, (void *)e->outline.commands, e->bytes);
    c->bytes -= e->bytes;
    c->count--;
    *e = (GlyphEntry){0};
    c->free_entries[c->nfree++] = (uint32_t)at;
    c->stats.evictions++;
}
void yonder_svg_glyphs_trim(yonder_svg_glyphs_t *c)
{
    if (!c || c->busy || !c->entries)
        return;
    for (size_t i = 0; i < YONDER_SVG_GLYPH_ENTRIES; ++i)
        if (c->entries[i].live && (!c->pin || c->entries[i].pin != c->pin))
            glyph_evict(c, i);
}
void yonder_svg_glyphs_free(yonder_svg_glyphs_t *c)
{
    if (!c)
        return;
    if (c->entries) {
        for (size_t i = 0; i < YONDER_SVG_GLYPH_ENTRIES; ++i)
            if (c->entries[i].live)
                text_release(&c->memory, (void *)c->entries[i].outline.commands, c->entries[i].bytes);
        text_release(&c->memory, c->entries, GLYPH_BLOCK);
    }
    os64_geometry_memory_t memory = c->memory;
    text_release(&memory, c, sizeof(*c));
}
void yonder_svg_glyphs_ledger(yonder_svg_glyphs_t *c, const os64_geometry_memory_t *memory)
{
    if (c && memory)
        c->memory = *memory;
}
yonder_svg_glyphs_stats_t yonder_svg_glyphs_stats(const yonder_svg_glyphs_t *c)
{
    if (!c)
        return (yonder_svg_glyphs_stats_t){0};
    yonder_svg_glyphs_stats_t s = c->stats;
    s.entries = c->count;
    s.bytes = c->bytes;
    s.owned_bytes = sizeof(*c) + (c->entries ? GLYPH_BLOCK : 0) + c->bytes;
    return s;
}
// Room for `bytes` more: the least lately used glyph this preparation has
// not named goes, until the caps allow it. False when they cannot.
static bool glyph_room(yonder_svg_glyphs_t *c, size_t bytes)
{
    if (bytes > YONDER_SVG_GLYPH_BYTES)
        return false;
    while (c->count == YONDER_SVG_GLYPH_ENTRIES || bytes > YONDER_SVG_GLYPH_BYTES - c->bytes) {
        size_t lru = SIZE_MAX;
        for (size_t i = 0; i < YONDER_SVG_GLYPH_ENTRIES; ++i) {
            const GlyphEntry *e = &c->entries[i];
            if (e->live && e->pin != c->pin && (lru == SIZE_MAX || e->used < c->entries[lru].used))
                lru = i;
        }
        if (lru == SIZE_MAX)
            return false;
        glyph_evict(c, lru);
    }
    return true;
}
// The collected outline kept in the cache: `*out` is its entry's, or NULL
// when the caps leave no room this preparation may take.
static svg_status_t glyph_keep(yonder_svg_glyphs_t *c, const Adapter *a, uint64_t font,
                               uint32_t glyph, const svg_glyph_outline_t **out)
{
    *out = NULL;
    size_t bytes = a->outline_count * sizeof(os64_geometry_command_t);
    if (!c->entries) {
        void *block;
        svg_status_t status = text_alloc(&c->memory, GLYPH_BLOCK, &block);
        if (status != SVG_OK)
            return status;
        os64_memset(block, 0, GLYPH_BLOCK);
        c->entries = block;
        c->slots = (uint32_t *)(c->entries + YONDER_SVG_GLYPH_ENTRIES);
        c->free_entries = c->slots + GLYPH_SLOTS;
        for (size_t i = 0; i < YONDER_SVG_GLYPH_ENTRIES; ++i)
            c->free_entries[i] = (uint32_t)(YONDER_SVG_GLYPH_ENTRIES - 1 - i);
        c->nfree = YONDER_SVG_GLYPH_ENTRIES;
    }
    if (!glyph_room(c, bytes)) {
        c->stats.unkept++;
        return SVG_OK;
    }
    void *commands = NULL;
    if (bytes) {
        svg_status_t status = text_alloc(&c->memory, bytes, &commands);
        if (status != SVG_OK)
            return status;
        os64_memcpy(commands, a->outline_buffer, bytes);
    }
    size_t at = c->free_entries[--c->nfree];
    GlyphEntry *e = &c->entries[at];
    *e = (GlyphEntry){.font = font, .glyph = glyph, .live = true, .used = ++c->clock, .pin = c->pin,
                      .outline = {++s_glyph_identity, commands, a->outline_count}, .bytes = bytes};
    size_t i = glyph_home(font, glyph);
    while (c->slots[i])
        i = (i + 1) % GLYPH_SLOTS;
    c->slots[i] = (uint32_t)at + 1;
    c->count++;
    c->bytes += bytes;
    *out = &e->outline;
    return SVG_OK;
}
static os64_font_status_t glyph_collect(void *ctx, const os64_geometry_command_t *command)
{
    Adapter *a = ctx;
    svg_status_t status = text_grow(&a->memory, (void **)&a->outline_buffer, &a->outline_capacity,
                                    a->outline_count + 1, sizeof(*command));
    if (status != SVG_OK)
        return status == SVG_LIMIT ? OS64_FONT_LIMIT : OS64_FONT_NO_MEMORY;
    a->outline_buffer[a->outline_count++] = *command;
    return OS64_FONT_OK;
}
// Glyph `i` of `run`'s outline at its own origin: the cache's when it holds
// it or can keep it (a hit allocates nothing), else made for this
// preparation alone.
static svg_status_t glyph_outline(Adapter *a, const os64_text_run_t *run, size_t i,
                                  const os64_text_placement_t *g, const svg_glyph_outline_t **out)
{
    yonder_svg_glyphs_t *c = a->text->glyphs;
    uint64_t font = g->font_identity;
    uint32_t glyph = font ? g->glyph_index : 0;
    if (c && c->entries) {
        int64_t at = glyph_find(c, font, glyph);
        if (at >= 0) {
            GlyphEntry *e = &c->entries[at];
            e->used = ++c->clock;
            e->pin = c->pin;
            c->stats.hits++;
            *out = &e->outline;
            return SVG_OK;
        }
    }
    a->outline_count = 0;
    os64_geometry_bounds_t bounds;
    os64_font_status_t made =
        os64_text_glyph_outline(run, i, OS64_GEOMETRY_COMMAND_MAX, glyph_collect, a, &bounds);
    if (made != OS64_FONT_OK)
        return text_font_status(made);
    if (c) {
        c->stats.made++;
        c->busy = true;
        svg_status_t status = glyph_keep(c, a, font, glyph, out);
        c->busy = false;
        if (status != SVG_OK || *out)
            return status;
    }
    size_t bytes = a->outline_count * sizeof(os64_geometry_command_t);
    void *p;
    svg_status_t status = text_alloc(&a->memory, sizeof(Unkept) + bytes, &p);
    if (status != SVG_OK)
        return status;
    Unkept *u = p;
    os64_memcpy(u + 1, a->outline_buffer, bytes);
    *u = (Unkept){a->unkept, {++s_glyph_identity, (const os64_geometry_command_t *)(u + 1), a->outline_count},
                  bytes};
    a->unkept = u;
    *out = &u->outline;
    return SVG_OK;
}

// ── The layout ──

// A segment as the layout works on it: its node, its style, and its
// characters after white space, as bytes and as a count of characters.
typedef struct {
    const os64_html_node_t *node;
    Computed style;
    size_t byte0, nbytes, char0, nchars;
} TextWorkSegment;
// A run of one segment's characters laid out from one pen position, and
// the box it covers. `start` is that pen position, `reach` where the run
// ends for its chunk's anchor (text_chunk_end) and `advance` how far it
// moves the pen.
typedef struct {
    size_t segment;
    double x0, x1, y0, y1, start, reach, advance;
} TextPiece;
typedef struct {
    Adapter *a;
    uint64_t instance;
    TextWorkSegment *segs;
    size_t nsegs, segs_capacity;
    char *bytes;
    size_t nbytes, bytes_capacity;
    double *pos; // per character: x, y, dx, dy; NAN where none is given
    size_t nchars;
    TextPiece *pieces;
    size_t npieces, pieces_capacity;
    bool omitted;
} TextWork;
#define TEXT_BYTES_MAX ((size_t)1 << 20)
static bool text_refuses(const os64_html_node_t *e)
{
    return *attr(e, "rotate") || *attr(e, "textLength");
}
// A tspan's or link's effects that Chrome applies to its characters and the
// layout does not: a clip-path, a mask, a filter. Its opacity is drawn
// (compute_below), and its transform is not one Chrome applies.
static bool text_effect_refused(Adapter *a, const os64_html_node_t *e)
{
    const garb_prop_t props[] = {GARB_CLIP_PATH, GARB_FILTER, GARB_MASK_IMAGE};
    for (size_t i = 0; i < sizeof(props) / sizeof(props[0]); ++i) {
        const garb_val_t *v = winner(a->cascade, e, props[i]);
        if (v && v->kind != GARB_V_WIDE && !keyword(v, "none"))
            return true;
    }
    // The presentation attributes, which the cascade may not carry.
    const char *names[] = {"mask", "filter"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const char *v = attr(e, names[i]);
        if (*v && !same_word(v, "none"))
            return true;
    }
    return false;
}
static bool text_display_none(Adapter *a, const os64_html_node_t *e)
{
    const garb_val_t *v = winner(a->cascade, e, GARB_DISPLAY);
    return v && v->kind != GARB_V_WIDE && keyword(v, "none");
}
// The text's character data in tree order, each a segment with its style,
// and whether anything in it omits the text. Nothing under a display:none
// element is laid out, so nothing there can omit the text: its character
// data is a hidden segment whose style is never computed. Hidden by
// visibility, a character is still laid out, and omits as a shown one does.
static svg_status_t text_collect(TextWork *w, const os64_html_node_t *e, bool hidden,
                                 size_t depth)
{
    if (depth > SVG_DEPTH_MAX)
        return SVG_LIMIT;
    for (const os64_html_node_t *n = e->first_child; n && !w->omitted; n = n->next) {
        if (!adapter_spend(w->a, 1))
            return w->a->stopped;
        if (n->kind == OS64_HTML_TEXT) {
            svg_status_t status = text_grow(&w->a->memory, (void **)&w->segs, &w->segs_capacity,
                                            w->nsegs + 1, sizeof(*w->segs));
            if (status != SVG_OK)
                return status;
            TextWorkSegment *s = &w->segs[w->nsegs++];
            *s = (TextWorkSegment){.node = n};
            if (hidden)
                continue;
            status = compute_below(w->a, n, w->instance, &s->style);
            if (status == SVG_UNSUPPORTED || status == SVG_MALFORMED)
                w->omitted = true;
            else if (status != SVG_OK)
                return status;
            const Computed *c = &s->style;
            if (c->s.display &&
                (c->size_refused || c->spacing_refused || c->dominant == TEXT_BASELINE_OTHER ||
                 c->alignment == TEXT_BASELINE_OTHER))
                w->omitted = true;
        } else if (svg_named(n, "textPath") || text_container(n)) {
            // An effect places no character, so a measure, which reads no
            // effect, lays the text out whatever its tspans' effects are.
            bool none = hidden || text_display_none(w->a, n);
            if (!none && (svg_named(n, "textPath") || text_refuses(n) ||
                          (!w->a->measuring && text_effect_refused(w->a, n))))
                w->omitted = true;
            else if (text_container(n)) {
                svg_status_t status = text_collect(w, n, none, depth + 1);
                if (status != SVG_OK)
                    return status;
            }
        }
    }
    return SVG_OK;
}
// SVG's white space: a newline or a tab is a space; by default runs of
// spaces collapse to one across the whole text, whatever divides it, and
// the text's ends are stripped; a character whose white-space is pre,
// pre-wrap or break-spaces (xml:space="preserve" among the ways to say
// pre, compute_below) keeps every space.
static svg_status_t text_spaces(TextWork *w)
{
    bool last_space = true;
    for (size_t k = 0; k < w->nsegs; ++k) {
        TextWorkSegment *s = &w->segs[k];
        s->byte0 = w->nbytes;
        s->char0 = w->nchars;
        if (!s->style.s.display)
            continue;
        bool preserve = s->style.preserve;
        size_t len = s->node->text ? s->node->text_len : 0;
        if (len > TEXT_BYTES_MAX - w->nbytes)
            return SVG_LIMIT;
        if (!adapter_spend(w->a, len))
            return w->a->stopped;
        svg_status_t status = text_grow(&w->a->memory, (void **)&w->bytes, &w->bytes_capacity,
                                        w->nbytes + len + 1, 1);
        if (status != SVG_OK)
            return status;
        for (size_t i = 0; i < len; ++i) {
            char b = s->node->text[i];
            if (b == '\n' || b == '\r' || b == '\t')
                b = ' ';
            if (b == ' ' && last_space && !preserve)
                continue;
            w->bytes[w->nbytes++] = b;
            last_space = b == ' ';
        }
        s->nbytes = w->nbytes - s->byte0;
        s->style.preserve = preserve;
    }
    // The end of the text: trailing collapsible spaces go.
    for (size_t k = w->nsegs; k-- > 0;) {
        TextWorkSegment *s = &w->segs[k];
        if (!s->nbytes)
            continue;
        if (s->style.preserve)
            break;
        while (s->nbytes && w->bytes[s->byte0 + s->nbytes - 1] == ' ')
            --s->nbytes, --w->nbytes;
        if (s->nbytes)
            break;
    }
    w->nchars = 0;
    for (size_t k = 0; k < w->nsegs; ++k) {
        TextWorkSegment *s = &w->segs[k];
        s->char0 = w->nchars;
        for (size_t i = 0; i < s->nbytes; ++i)
            w->nchars += ((unsigned char)w->bytes[s->byte0 + i] & 0xC0) != 0x80;
        s->nchars = w->nchars - s->char0;
    }
    return SVG_OK;
}
// One position list (x, y, dx or dy) of `e` onto its characters [start,
// end): a value for each character in order, where no element inside `e`
// gave one, since those are read first. Lengths are user units, a bare
// number or px, or a percentage of the viewport's width (x, dx) or height
// (y, dy); a list this reading cannot take, past the last character too,
// omits the text. The whole list is read, spent against the work budget
// byte by byte as every attribute is; a budget spent ends with `stopped`.
static void text_list(TextWork *w, const os64_html_node_t *e, size_t which, size_t start,
                      size_t end)
{
    static const char *const names[] = {"x", "y", "dx", "dy"};
    const char *text = attr(e, names[which]);
    if (!*text)
        return;
    Scanner s;
    if (!scanner(text, &s)) {
        w->omitted = true;
        return;
    }
    if (!adapter_spend(w->a, s.left))
        return;
    double basis = which % 2 ? w->a->height : w->a->width;
    // Values are parted by white space, a comma or both: the unit check
    // below refuses anything else after a value.
    for (size_t i = 0;; ++i) {
        ws(&s);
        if (!s.left)
            return;
        if (i && *s.p == ',') {
            ++s.p;
            --s.left;
            ws(&s);
        }
        double v;
        if (!number(&s, &v)) {
            w->omitted = true;
            return;
        }
        if (s.left >= 2 && s.p[0] == 'p' && s.p[1] == 'x') {
            s.p += 2;
            s.left -= 2;
        } else if (s.left && *s.p == '%') {
            v = v * basis / 100;
            ++s.p;
            --s.left;
        } else if (s.left && !space(*s.p) && *s.p != ',') {
            w->omitted = true;
            return;
        }
        double *at = start + i < end ? &w->pos[(start + i) * 4 + which] : NULL;
        if (at && isnan(*at))
            *at = v;
    }
}
static svg_status_t text_positions(TextWork *w, const os64_html_node_t *e, size_t *seg,
                                   size_t depth)
{
    if (depth > SVG_DEPTH_MAX)
        return SVG_LIMIT;
    size_t start = *seg < w->nsegs ? w->segs[*seg].char0 : w->nchars;
    for (const os64_html_node_t *n = e->first_child; n; n = n->next) {
        if (!adapter_spend(w->a, 1))
            return w->a->stopped;
        if (n->kind == OS64_HTML_TEXT)
            ++*seg;
        else if (text_container(n)) {
            svg_status_t status = text_positions(w, n, seg, depth + 1);
            if (status != SVG_OK)
                return status;
        }
    }
    size_t end = *seg < w->nsegs ? w->segs[*seg].char0 : w->nchars;
    for (size_t which = 0; which < 4 && start < end; ++which)
        text_list(w, e, which, start, end);
    return w->a->stopped;
}
static void text_work_free(TextWork *w)
{
    const os64_geometry_memory_t *m = &w->a->memory;
    text_release(m, w->segs, w->segs_capacity * sizeof(*w->segs));
    text_release(m, w->bytes, w->bytes_capacity);
    text_release(m, w->pos, w->nchars * 4 * sizeof(double));
    text_release(m, w->pieces, w->pieces_capacity * sizeof(*w->pieces));
}
static void text_layout_free(Adapter *a, TextLayout *l)
{
    text_release(&a->memory, l->segments, l->segments_capacity * sizeof(*l->segments));
    text_release(&a->memory, l->glyphs, l->glyphs_capacity * sizeof(*l->glyphs));
    text_release(&a->memory, l->chars, l->chars_capacity * sizeof(*l->chars));
    *l = (TextLayout){0};
}
// A chunk ends: its glyphs, characters and pieces move by its anchor, the one of its
// first character, which puts the chunk's extent at its first character's
// position x0: its left end for start, its middle for middle, its right
// end for end. The extent runs from the leftmost piece's start to the
// furthest piece's reach, as Chrome measures a chunk whose pen goes back
// (SVG_TEXT.md § 5): a piece's reach is its start plus its advance, or
// for a piece of more than one cluster whose advance is negative, its
// start.
static void text_chunk_end(TextWork *w, TextLayout *l, uint8_t anchor, double x0, size_t glyph0,
                           size_t piece0, size_t char0)
{
    double lo = INFINITY, hi = -INFINITY;
    for (size_t i = piece0; i < w->npieces; ++i) {
        lo = fmin(lo, w->pieces[i].start);
        hi = fmax(hi, w->pieces[i].reach);
    }
    if (piece0 == w->npieces)
        return;
    double shift = anchor == TEXT_ANCHOR_MIDDLE ? x0 - (lo + hi) / 2
                   : anchor == TEXT_ANCHOR_END  ? x0 - hi
                                                : x0 - lo;
    if (!shift)
        return;
    for (size_t i = glyph0; i < l->nglyphs; ++i)
        l->glyphs[i].x += shift;
    for (size_t i = char0; i < l->nchars; ++i)
        l->chars[i].x += shift;
    for (size_t i = piece0; i < w->npieces; ++i) {
        w->pieces[i].x0 += shift;
        w->pieces[i].x1 += shift;
    }
}
// The family list a style names: its declared value, the inline root's
// from flow, or with neither the initial family, serif (as flow's
// default_generic is for HTML).
static svg_status_t text_fonts(Adapter *a, const Computed *c, os64_text_font_t *const **list,
                               size_t *count, os64_font_face_info_t *primary)
{
    flow_family_list_t families = {NULL, 0, FLOW_GENERIC_SERIF, NULL, 0};
    flow_family_name_t small_names[16];
    flow_family_written_t small_written[16];
    flow_family_name_t *names = small_names;
    flow_family_written_t *written = small_written;
    size_t n = c->family_css ? (size_t)c->family_css->nitems : 0, bytes = 0;
    if (n > 16) {
        bytes = n * (sizeof(*names) + sizeof(*written));
        void *p;
        svg_status_t status = text_alloc(&a->memory, bytes, &p);
        if (status != SVG_OK)
            return status;
        names = p;
        written = (flow_family_written_t *)(names + n);
    }
    if (c->family_css)
        flow_family_from_value(c->family_css, names, written, &families);
    else if (c->family_box)
        families = *c->family_box;
    os64_font_status_t status =
        a->text->fonts(a->text->context, &families, c->font_weight >= 600, c->italic,
                       YONDER_SVG_TEXT_PX, OS64_FONT_HINT_NONE, list, count, primary);
    if (bytes)
        text_release(&a->memory, names, bytes);
    return status == OS64_FONT_OK ? SVG_OK : text_font_status(status);
}
// How far a segment's baseline moves down from the alphabetic one, in
// reference pixels: half the x-height (the top of the unhinted "x") for
// middle, half of ascent less descent for central.
static svg_status_t text_baseline(Adapter *a, const Computed *c, os64_text_font_t *const *fonts,
                                  size_t nfonts, const os64_font_face_info_t *primary,
                                  double *shift)
{
    uint8_t b = c->alignment != TEXT_BASELINE_AUTO ? c->alignment : c->dominant;
    *shift = 0;
    if (b == TEXT_BASELINE_CENTRAL)
        *shift = (primary->ascent - primary->descent) / 64.0 / 2;
    if (b != TEXT_BASELINE_MIDDLE)
        return SVG_OK;
    os64_text_layout_t o = {.encoding = OS64_TEXT_UTF8_WESTERN_V1, .fonts = fonts,
                            .font_count = nfonts, .tab_interval = 64};
    os64_text_run_t *run = NULL;
    os64_font_status_t status = os64_text_layout(a->text->text, (const uint8_t *)"x", 1, &o, &run);
    os64_geometry_bounds_t bounds = {.empty = true};
    if (status == OS64_FONT_OK)
        status = os64_text_run_outline(run, OS64_GEOMETRY_COMMAND_MAX, NULL, NULL, &bounds);
    os64_text_run_release(run);
    if (status != OS64_FONT_OK)
        return text_font_status(status);
    if (!bounds.empty)
        *shift = -bounds.y_min / 2;
    return SVG_OK;
}
// The characters of a piece a measure places, `w->bytes[b0, b1)` laid out
// as run `v` from the pen (TextChar): each cluster's start and advance from
// the run's carets, letter-spacing added after each as text_piece adds it,
// and the run's cell, `top` down `height`, given to every UTF-16 unit of
// the cluster's bytes. A cluster begins at a scalar's lead byte, since a
// document's text is valid UTF-8 (libhtml refuses any other, and the
// binding gives it a lone surrogate as U+FFFD). With no run (a piece at no
// size) each character sits at the pen with nothing to its cell or its
// advance.
static svg_status_t text_chars(TextWork *w, TextLayout *l, size_t b0, size_t b1, const os64_text_run_view_t *v,
                               double scale, double spacing, double pen_x, double pen_y, double top,
                               double height)
{
    size_t units = 0;
    for (size_t b = b0; b < b1; ++b) {
        unsigned char c = (unsigned char)w->bytes[b];
        // A scalar of four bytes is past the BMP: two units, a surrogate pair.
        units += (c & 0xC0) == 0x80 ? 0 : 1 + ((c & 0xF8) == 0xF0);
    }
    svg_status_t status = text_grow(&w->a->memory, (void **)&l->chars, &l->chars_capacity, l->nchars + units,
                                    sizeof(*l->chars));
    if (status != SVG_OK)
        return status;
    size_t cluster = 0, end = b0;
    double x = pen_x, advance = 0;
    for (size_t b = b0; b < b1; ++b) {
        unsigned char c = (unsigned char)w->bytes[b];
        if ((c & 0xC0) == 0x80)
            continue;
        bool lead = b >= end;
        if (lead && v && cluster + 1 < v->caret_count) {
            const os64_text_caret_t *at = &v->carets[cluster];
            x = pen_x + at[0].x / 64.0 * scale + spacing * cluster;
            advance = (at[1].x - at[0].x) / 64.0 * scale + spacing;
            end = b0 + at[1].byte_offset;
            ++cluster;
        } else if (lead) {
            x = pen_x, advance = 0, top = pen_y, height = 0;
            end = b + 1;
        }
        for (int unit = 0; unit < 1 + ((c & 0xF8) == 0xF0); ++unit)
            l->chars[l->nchars++] = (TextChar){x, pen_y, advance, top, height, lead && !unit};
    }
    return SVG_OK;
}
// One piece: `w->bytes[b0, b1)` of segment `k` laid out at the pen, its
// glyphs appended, its box recorded and the pen advanced. The text engine
// lays the run out without letter-spacing, whose caret never goes back;
// the spacing is added here, after each cluster, so a negative spacing
// moves the pen back as SVG's does. A measure reads the box, the advance
// and the characters (text_chars), so it appends no glyph and outlines
// none of the run's.
static svg_status_t text_piece(TextWork *w, TextLayout *l, size_t k, size_t b0, size_t b1,
                               os64_text_font_t *const *fonts, size_t nfonts, double scale,
                               double shift, double *pen_x, double pen_y)
{
    Adapter *a = w->a;
    const Computed *c = &w->segs[k].style;
    double advance = 0, ascent = 0, descent = 0, spacing = c->letter_spacing;
    double x0 = *pen_x, x1 = *pen_x;
    size_t clusters = 0;
    if (!(fabs(spacing) < 1e9))
        return SVG_LIMIT;
    if (scale > 0) {
        os64_text_layout_t o = {.encoding = OS64_TEXT_UTF8_WESTERN_V1, .fonts = fonts,
                                .font_count = nfonts, .tab_interval = 64};
        os64_text_run_t *run = NULL;
        os64_font_status_t made =
            os64_text_layout(a->text->text, (const uint8_t *)w->bytes + b0, b1 - b0, &o, &run);
        os64_text_run_view_t v;
        if (made == OS64_FONT_OK)
            made = os64_text_run_view(run, &v);
        if (made != OS64_FONT_OK) {
            os64_text_run_release(run);
            return text_font_status(made);
        }
        svg_status_t status = a->measuring ? SVG_OK
                                           : text_grow(&a->memory, (void **)&l->glyphs, &l->glyphs_capacity,
                                                       l->nglyphs + v.glyph_count, sizeof(*l->glyphs));
        for (size_t i = 0; i < v.glyph_count && status == SVG_OK; ++i) {
            if (!adapter_spend(a, 1)) {
                status = a->stopped;
                break;
            }
            // A glyph starting a new cluster has every earlier cluster's
            // spacing behind it.
            if (i && v.glyphs[i].byte_begin != v.glyphs[i - 1].byte_begin)
                ++clusters;
            const svg_glyph_outline_t *outline;
            double gx = *pen_x + v.glyphs[i].x / 64.0 * scale + spacing * clusters;
            if (!a->measuring)
                status = glyph_outline(a, run, i, &v.glyphs[i], &outline);
            if (status == SVG_OK && !a->measuring)
                l->glyphs[l->nglyphs++] =
                    (svg_glyph_t){outline, gx, pen_y + (shift + v.glyphs[i].y / 64.0) * scale};
            x0 = fmin(x0, gx);
            x1 = fmax(x1, gx + v.glyphs[i].advance_x / 64.0 * scale);
        }
        clusters += v.glyph_count > 0;
        advance = v.advance_x / 64.0 * scale + spacing * clusters;
        ascent = v.ascent / 64.0 * scale;
        descent = v.descent / 64.0 * scale;
        if (status == SVG_OK && a->measuring)
            status = text_chars(w, l, b0, b1, &v, scale, spacing, *pen_x, pen_y,
                                pen_y + shift * scale - ascent, ascent + descent);
        os64_text_run_release(run);
        if (status != SVG_OK)
            return status;
    } else if (a->measuring) {
        svg_status_t status = text_chars(w, l, b0, b1, NULL, scale, spacing, *pen_x, pen_y, pen_y, 0);
        if (status != SVG_OK)
            return status;
    }
    svg_status_t status = text_grow(&a->memory, (void **)&w->pieces, &w->pieces_capacity,
                                    w->npieces + 1, sizeof(*w->pieces));
    if (status != SVG_OK)
        return status;
    // The box spans the glyphs' cells and the pen's travel; the reach is
    // text_chunk_end's.
    double y = pen_y + shift * scale;
    x0 = fmin(x0, *pen_x + advance);
    x1 = fmax(x1, *pen_x + advance);
    double reach = clusters > 1 && advance < 0 ? *pen_x : *pen_x + advance;
    w->pieces[w->npieces++] = (TextPiece){k, x0, x1, y - ascent, y + descent, *pen_x, reach, advance};
    *pen_x += advance;
    return SVG_OK;
}
// The text's characters placed: each segment's faces asked for once, its
// characters split into pieces wherever a character has a position of its
// own, chunks begun at an absolute x or y and moved by their anchor.
static svg_status_t text_place(TextWork *w, TextLayout *l)
{
    double pen_x = 0, pen_y = 0, chunk_x0 = NAN;
    bool chunk = false;
    uint8_t anchor = TEXT_ANCHOR_START;
    size_t glyph0 = 0, piece0 = 0, char0 = 0;
    for (size_t k = 0; k < w->nsegs; ++k) {
        TextWorkSegment *s = &w->segs[k];
        l->segments[k].first = l->nglyphs;
        l->segments[k].char0 = l->nchars;
        if (!s->nchars)
            continue;
        os64_text_font_t *const *fonts;
        size_t nfonts;
        os64_font_face_info_t primary;
        svg_status_t status = text_fonts(w->a, &s->style, &fonts, &nfonts, &primary);
        double scale = s->style.font_size / YONDER_SVG_TEXT_PX, shift = 0;
        if (!isfinite(scale) || scale < 0)
            status = SVG_UNSUPPORTED;
        if (status == SVG_OK && scale > 0)
            status = text_baseline(w->a, &s->style, fonts, nfonts, &primary, &shift);
        if (status == SVG_UNSUPPORTED) {
            w->omitted = true;
            return SVG_OK;
        }
        if (status != SVG_OK)
            return status;
        l->segments[k].scale = scale;
        size_t b = s->byte0, end = s->byte0 + s->nbytes, piece = b, ci = s->char0;
        for (; b <= end; ++b) {
            bool at_char = b < end && ((unsigned char)w->bytes[b] & 0xC0) != 0x80;
            const double *p = at_char ? &w->pos[ci * 4] : NULL;
            bool positioned = p && (!isnan(p[0]) || !isnan(p[1]) || !isnan(p[2]) || !isnan(p[3]));
            bool opens = at_char && (b == s->byte0 || positioned);
            if ((opens || b == end) && b > piece) {
                status = text_piece(w, l, k, piece, b, fonts, nfonts, scale, shift, &pen_x, pen_y);
                if (status != SVG_OK)
                    return status;
                piece = b;
            }
            if (opens) {
                if (!chunk || !isnan(p[0]) || !isnan(p[1])) {
                    if (chunk)
                        text_chunk_end(w, l, anchor, chunk_x0, glyph0, piece0, char0);
                    pen_x = isnan(p[0]) ? pen_x : p[0];
                    pen_y = isnan(p[1]) ? pen_y : p[1];
                    chunk = true;
                    anchor = s->style.anchor;
                    glyph0 = l->nglyphs;
                    piece0 = w->npieces;
                    char0 = l->nchars;
                    chunk_x0 = NAN;
                }
                pen_x += isnan(p[2]) ? 0 : p[2];
                pen_y += isnan(p[3]) ? 0 : p[3];
                if (isnan(chunk_x0))
                    chunk_x0 = pen_x;
            }
            ci += at_char;
        }
        l->segments[k].count = l->nglyphs - l->segments[k].first;
        l->segments[k].nchars = l->nchars - l->segments[k].char0;
    }
    if (chunk)
        text_chunk_end(w, l, anchor, chunk_x0, glyph0, piece0, char0);
    for (size_t i = 0; i < w->npieces; ++i) {
        const TextPiece *p = &w->pieces[i];
        // A piece that goes back counts nothing, as Chrome counts a
        // fragment whose width is negative.
        l->segments[p->segment].length += fmax(0, p->advance);
        l->length += fmax(0, p->advance);
        svg_bounds_t *boxes[] = {&l->segments[p->segment].box, &l->box};
        for (size_t b = 0; b < 2; ++b) {
            svg_bounds_t *box = boxes[b];
            if (box->empty)
                *box = (svg_bounds_t){false, p->x0, p->y0, p->x1, p->y1};
            else
                *box = (svg_bounds_t){false, fmin(box->min_x, p->x0), fmin(box->min_y, p->y0),
                                      fmax(box->max_x, p->x1), fmax(box->max_y, p->y1)};
        }
    }
    return SVG_OK;
}
// `instance`'s text laid out and kept for this preparation, or `*omitted`.
static svg_status_t text_layout(Adapter *a, uint64_t instance, bool *omitted)
{
    *omitted = false;
    const os64_html_node_t *text = a->instances[instance].source;
    a->width = a->instances[instance].width;
    a->height = a->instances[instance].height;
    TextWork w = {.a = a, .instance = instance, .omitted = text_refuses(text)};
    TextLayout l = {.instance = instance, .box = {.empty = true}};
    svg_status_t status = w.omitted ? SVG_OK : text_collect(&w, text, false, 0);
    if (status == SVG_OK && !w.omitted)
        status = text_spaces(&w);
    if (status == SVG_OK && !w.omitted && w.nchars) {
        if (w.nchars > SIZE_MAX / 4 / sizeof(double))
            status = SVG_LIMIT;
        else
            status = text_alloc(&a->memory, w.nchars * 4 * sizeof(double), (void **)&w.pos);
        for (size_t i = 0; status == SVG_OK && i < w.nchars * 4; ++i)
            w.pos[i] = NAN;
        size_t seg = 0;
        if (status == SVG_OK)
            status = text_positions(&w, text, &seg, 0);
    }
    if (status == SVG_OK && !w.omitted && w.nsegs) {
        status = text_alloc(&a->memory, w.nsegs * sizeof(*l.segments), (void **)&l.segments);
        if (status == SVG_OK) {
            l.segments_capacity = l.nsegments = w.nsegs;
            for (size_t k = 0; k < w.nsegs; ++k)
                l.segments[k] = (TextSegment){.node = w.segs[k].node, .shown = w.segs[k].style.s.display,
                                              .box = {.empty = true}};
            status = text_place(&w, &l);
        }
    }
    if (status == SVG_OK && !w.omitted)
        status = text_grow(&a->memory, (void **)&a->layouts, &a->layouts_capacity, a->nlayouts + 1,
                           sizeof(*a->layouts));
    if (status != SVG_OK || w.omitted)
        text_layout_free(a, &l);
    else
        a->layouts[a->nlayouts++] = l;
    // A position list that could not be read omits the text however far
    // the work had gone.
    *omitted = status == SVG_OK && w.omitted;
    text_work_free(&w);
    return status;
}
// The segment of `node` in `instance`'s layout, and the layout.
static const TextSegment *text_segment(Adapter *a, uint64_t instance, const os64_html_node_t *node,
                                       const TextLayout **layout)
{
    for (size_t i = a->nlayouts; i-- > 0;) {
        TextLayout *l = &a->layouts[i];
        if (l->instance != instance)
            continue;
        *layout = l;
        // The style call meets a segment, then the glyphs call the same one.
        if (l->cursor < l->nsegments && l->segments[l->cursor].node == node)
            return &l->segments[l->cursor++];
        if (l->cursor && l->segments[l->cursor - 1].node == node)
            return &l->segments[l->cursor - 1];
        for (size_t k = 0; k < l->nsegments; ++k)
            if (l->segments[k].node == node) {
                l->cursor = k + 1;
                return &l->segments[k];
            }
        return NULL;
    }
    return NULL;
}
static svg_status_t glyph_style(Adapter *a, const svg_style_request_t *r, svg_style_t *out,
                                svg_string_t *d)
{
    const os64_html_node_t *n = (const void *)(uintptr_t)r->source;
    const TextLayout *l;
    const TextSegment *seg = text_segment(a, r->parent_instance, n, &l);
    if (!seg)
        return SVG_PROVIDER_ERROR;
    if (!seg->shown) {
        *out = svg_initial_style();
        out->display = false;
        return SVG_OK;
    }
    svg_status_t status = remember(a, r);
    if (status == SVG_OK)
        status = occurrence(a, r, false, out, d);
    // A paint the scene does not draw leaves this segment out, as an
    // element is left out, rather than refusing the whole drawing. The
    // layout has placed the text by now, so the rest of it draws around a
    // gap (DEBTS.md § SVG text).
    if (status == SVG_UNSUPPORTED || status == SVG_MALFORMED) {
        ++a->omitted_subtrees;
        *out = svg_initial_style();
        out->display = false;
        return SVG_OK;
    }
    return status;
}
static svg_status_t glyphs(void *ctx, void *snapshot, const svg_style_request_t *r,
                           svg_glyphs_t *out)
{
    Adapter *a = ctx;
    (void)snapshot;
    const TextLayout *l;
    const TextSegment *seg = text_segment(a, r->parent_instance, (const void *)(uintptr_t)r->source, &l);
    if (!seg)
        return SVG_PROVIDER_ERROR;
    // Every leaf stands for the whole text where bounds are taken: an
    // objectBoundingBox paint resolves against the text element's box, as
    // Chrome resolves it for a paint set on the text or on a tspan, and the
    // text's own box, the union of its leaves', is the same box.
    // An empty segment (every segment of a measure, which places no glyph)
    // takes no offset into a list that may be NULL.
    *out = (svg_glyphs_t){seg->count ? l->glyphs + seg->first : NULL, seg->count, seg->scale, l->box};
    return SVG_OK;
}
// The text's preparation begins: a serial the glyph cache pins by. Taken
// atomically: a drawing on a worker (a page's icon) and one on the window's
// thread must not be given the same.
static void text_begin(Adapter *a)
{
    a->serial = __atomic_add_fetch(&s_text_serial, 1, __ATOMIC_RELAXED);
    if (a->text && a->text->glyphs)
        a->text->glyphs->pin = a->serial;
}
// And ends: its layouts, its own outlines and the collector go, and the
// cache's glyphs are no longer pinned by it.
static void text_end(Adapter *a)
{
    for (size_t i = 0; i < a->nlayouts; ++i)
        text_layout_free(a, &a->layouts[i]);
    text_release(&a->memory, a->layouts, a->layouts_capacity * sizeof(*a->layouts));
    a->layouts = NULL;
    a->nlayouts = a->layouts_capacity = 0;
    while (a->unkept) {
        Unkept *u = a->unkept;
        a->unkept = u->next;
        text_release(&a->memory, u, sizeof(*u) + u->bytes);
    }
    text_release(&a->memory, a->outline_buffer, a->outline_capacity * sizeof(*a->outline_buffer));
    a->outline_buffer = NULL;
    a->outline_capacity = a->outline_count = 0;
    if (a->text && a->text->glyphs && a->text->glyphs->pin == a->serial)
        a->text->glyphs->pin = 0;
}
static svg_status_t style(void *ctx, void *snapshot, const svg_style_request_t *r, svg_style_t *out,
                          svg_string_t *d)
{
    Adapter *a = ctx;
    (void)snapshot;
    const os64_html_node_t *n = (const void *)(uintptr_t)r->source;
    const os64_html_node_t *parent =
        r->parent_instance ? a->instances[r->parent_instance].source : NULL;
    if (n->kind != OS64_HTML_ELEMENT)
        return glyph_style(a, r, out, d);
    bool symbol = n->ns == OS64_HTML_NS_SVG && same_word(n->name, "symbol");
    if (image_inert(a, n) || ignored(n) ||
        (symbol && !(parent && parent->ns == OS64_HTML_NS_SVG && same_word(parent->name, "use")))) {
        *out = svg_initial_style();
        out->display = false;
        return SVG_OK;
    }
    bool text = svg_named(n, "text") && text_drawn(a);
    if (!text && node_kind(n) == SVG_NODE_UNSUPPORTED) {
        // This is a drawing occurrence, not clip/paint resource resolution.
        // Omit it before reading its paints, transforms or descendants. Keep
        // libsvg's unsupported-style refusal for artwork we actually render.
        if (!adapter_spend(a, 1))
            return a->stopped;
        const garb_val_t *display = winner(a->cascade, n, GARB_DISPLAY);
        bool instanced = parent && (a->instances[r->parent_instance].instanced ||
                         (parent->ns == OS64_HTML_NS_SVG && same_word(parent->name, "use")));
        // DOM-resolved variables are not a use-instance display oracle. In
        // that case report the omission even if the source was display:none.
        if (!keyword(display, "none") ||
            (instanced && garb_style_needs_substitution(a->cascade, n)))
            ++a->omitted_subtrees;
        *out = svg_initial_style();
        out->display = false;
        return SVG_OK;
    }
    svg_status_t status = remember(a, r);
    if (status != SVG_OK)
        return status;
    status = occurrence(a, r, symbol, out, d);
    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_OMITTED)) {
        *out = svg_initial_style();
        out->display = false;
        return SVG_OK;
    }
    // A text is laid out when the scene first meets it, before its glyph
    // leaves; one it does not draw is omitted as an unsupported element is.
    if (text && (status == SVG_UNSUPPORTED || status == SVG_MALFORMED)) {
        ++a->omitted_subtrees;
        *out = svg_initial_style();
        out->display = false;
        return SVG_OK;
    }
    if (status == SVG_OK && text && out->display) {
        bool omitted = false;
        status = text_layout(a, r->instance, &omitted);
        if (status == SVG_OK && omitted) {
            ++a->omitted_subtrees;
            *out = svg_initial_style();
            out->display = false;
        }
    }
    return status;
}
static int hex(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
static svg_status_t fragment_target(Adapter *a, const char *text, uint64_t *source)
{
    Scanner scan;
    *source = 0;
    if (!scanner(text ? text : "", &scan))
        return SVG_LIMIT;
    ws(&scan);
    while (scan.left && space(scan.p[scan.left - 1]))
        --scan.left;
    if (!scan.left)
        return SVG_OK;
    if (*scan.p != '#')
        // Image mode treats blocked external references as failed resources.
        // Embedded data SVG targets are outside this profile too; no resolver.
        return a->mode == SVG_MODE_IMAGE ? SVG_OK : SVG_UNSUPPORTED;
    char id[SVG_ATTR_MAX + 1];
    size_t len = 0;
    for (size_t i = 1; i < scan.left; ++i) {
        char c = scan.p[i];
        if (c == '%' && i + 2 < scan.left && hex(scan.p[i + 1]) >= 0 && hex(scan.p[i + 2]) >= 0) {
            c = (char)(hex(scan.p[i + 1]) * 16 + hex(scan.p[i + 2]));
            i += 2;
        }
        if (!c)
            return SVG_OK;
        id[len++] = c;
    }
    id[len] = 0;
    if (!len)
        return SVG_OK;
    // Search document order, including other SVG roots. Template contents are
    // separate trees. The first ID wins even when it names a non-SVG element.
    const os64_html_node_t *n = a->doc->document, *target = NULL;
    while (n) {
        if (!adapter_spend(a, 1))
            return a->stopped;
        if (n->kind == OS64_HTML_ELEMENT) {
            // Fragment-only lookup requires a document-local base. A URL
            // resolver is needed before base-changing documents can use it.
            if (!a->base_checked &&
                ((n->ns == OS64_HTML_NS_HTML && same_word(n->name, "base") && *attr(n, "href")) ||
                 *attr(n, "xml:base")))
                return SVG_UNSUPPORTED;
            const char *candidate = attr(n, "id");
            size_t i = 0;
            while (i < len && candidate[i] && candidate[i] == id[i])
                ++i;
            if (!adapter_spend(a, i))
                return a->stopped;
            if (!target && i == len && !candidate[i]) {
                target = n;
                if (a->base_checked)
                    break;
            }
        }
        if (n->first_child)
            n = n->first_child;
        else {
            while (n && !n->next) {
                if (!adapter_spend(a, 1))
                    return a->stopped;
                n = n->parent;
            }
            if (n)
                n = n->next;
        }
    }
    a->base_checked = true;
    if (!target || target->ns != OS64_HTML_NS_SVG)
        return SVG_OK;
    *source = (uintptr_t)target;
    return SVG_OK;
}
static svg_status_t href_target(Adapter *a, const os64_html_node_t *use, uint64_t *source)
{
    const os64_html_attr_t *href = os64_html_attr(use, "href");
    // An unqualified href, including an empty one, precedes XLink href.
    if (!href) {
        for (const os64_html_attr_t *v = use->attrs; v; v = v->next) {
            if (!adapter_spend(a, 1))
                return a->stopped;
            if (!same_word(v->ns, "http://www.w3.org/1999/xlink"))
                continue;
            const char *local = v->name;
            for (const char *p = v->name; *p; ++p)
                if (*p == ':')
                    local = p + 1;
            if (same_word(local, "href")) {
                href = v;
                break;
            }
        }
    }
    return fragment_target(a, href ? href->value : "", source);
}
static svg_status_t reference(void *ctx, void *snapshot, const svg_style_request_t *r,
                              uint64_t *source)
{
    Adapter *a = ctx;
    (void)snapshot;
    const os64_html_node_t *use = (const void *)(uintptr_t)r->source;
    svg_status_t status = href_target(a, use, source);
    // A reference a measure cannot follow refuses the use alone, which then
    // holds nothing.
    if (measure_refuses(a, r->instance, status, MEASURE_REFUSED_ITEM)) {
        *source = 0;
        return SVG_OK;
    }
    if (status != SVG_OK || !*source)
        return status;
    size_t depth = 0;
    for (const os64_html_node_t *p = use; p; p = p->parent) {
        if (++depth > SVG_DEPTH_MAX)
            return SVG_LIMIT;
        if (!adapter_spend(a, 1))
            return a->stopped;
        if ((uintptr_t)p == *source) {
            *source = 0;
            break;
        }
    }
    return SVG_OK;
}
typedef struct {
    uint32_t color, stop;
    double opacity;
    bool current, linear;
} StopStyle;
static svg_status_t stop_style_step(Adapter *a, const os64_html_node_t *node,
                                    const StopStyle *parent, StopStyle *out)
{
    *out = (StopStyle){
        .color = parent->color, .stop = 0xff000000, .opacity = 1, .linear = parent->linear};
    const garb_prop_t props[] = {GARB_COLOR, GARB_STOP_COLOR, GARB_STOP_OPACITY,
                                 GARB_COLOR_INTERPOLATION};
    for (size_t i = 0; i < sizeof(props) / sizeof(props[0]); ++i) {
        if (!adapter_spend(a, 1))
            return a->stopped;
        const garb_val_t *v = winner(a->cascade, node, props[i]);
        if (!v)
            continue;
        bool inherit =
            v->kind == GARB_V_WIDE &&
            (same_word(v->keyword, "inherit") ||
             (!same_word(v->keyword, "initial") && garb_prop_inherited(props[i])));
        if (v->kind == GARB_V_WIDE) {
            if (props[i] == GARB_COLOR)
                out->color = inherit ? parent->color : a->initial_color;
            if (props[i] == GARB_STOP_COLOR && inherit) {
                out->stop = parent->stop;
                out->current = parent->current;
            }
            if (props[i] == GARB_STOP_OPACITY && inherit)
                out->opacity = parent->opacity;
            if (props[i] == GARB_COLOR_INTERPOLATION)
                out->linear = inherit && parent->linear;
        } else if (props[i] == GARB_COLOR)
            out->color = color(v->color, parent->color);
        else if (props[i] == GARB_STOP_COLOR) {
            out->stop = color(v->color, out->color);
            out->current = v->color.current;
        } else if (props[i] == GARB_STOP_OPACITY) {
            if (!value(v, 1, &out->opacity))
                return SVG_UNSUPPORTED;
            out->opacity = fmin(1, fmax(0, out->opacity));
        } else
            out->linear = keyword(v, "linearrgb");
    }
    return SVG_OK;
}
static svg_status_t gradient_style(Adapter *a, const os64_html_node_t *node, StopStyle *out)
{
    const os64_html_node_t *chain[SVG_DEPTH_MAX];
    size_t depth = 0;
    for (; node && node->kind == OS64_HTML_ELEMENT; node = node->parent) {
        if (depth == SVG_DEPTH_MAX)
            return SVG_LIMIT;
        chain[depth++] = node;
    }
    *out = (StopStyle){.color = a->initial_color, .stop = 0xff000000, .opacity = 1};
    while (depth) {
        StopStyle parent = *out;
        svg_status_t st = stop_style_step(a, chain[--depth], &parent, out);
        if (st != SVG_OK)
            return st;
    }
    return SVG_OK;
}
static svg_status_t gradient_number(Adapter *a, const char *text, double percent, bool offset,
                                    double *out)
{
    Scanner s;
    if (!scanner(text, &s))
        return SVG_LIMIT;
    if (!adapter_spend(a, s.left))
        return a->stopped;
    double n;
    if (!number(&s, &n))
        return SVG_MALFORMED;
    double factor = 1;
    if (s.left && *s.p == '%') {
        factor = percent / 100;
        ++s.p;
        --s.left;
    } else if (!offset && s.left && !space(*s.p)) {
        const struct {
            const char *unit;
            double factor;
        } units[] = {{"px", 1},         {"in", 96},        {"cm", 96 / 2.54}, {"mm", 96 / 25.4},
                     {"Q", 96 / 101.6}, {"pt", 96 / 72.0}, {"pc", 16}};
        bool matched = false;
        for (size_t i = 0; i < sizeof(units) / sizeof(units[0]); ++i) {
            size_t len = os64_strlen(units[i].unit);
            if (s.left >= len && !os64_memcmp(s.p, units[i].unit, len)) {
                factor = units[i].factor;
                s.p += len;
                s.left -= len;
                matched = true;
                break;
            }
        }
        if (!matched)
            return SVG_UNSUPPORTED;
    }
    ws(&s);
    if (s.left)
        return SVG_MALFORMED;
    *out = n * factor;
    return isfinite(*out) ? SVG_OK : SVG_LIMIT;
}
static svg_status_t gradient_paint(Adapter *a, const garb_val_t *paint, uint32_t ink, unsigned part,
                                   svg_paint_t *out)
{
    if (!paint || paint->kind != GARB_V_URL)
        return SVG_OK;
    *out = (svg_paint_t){.kind = SVG_PAINT_NONE};
    if (paint->nitems && paint->items[0].kind == GARB_V_COLOR)
        *out = (svg_paint_t){.kind = SVG_PAINT_COLOR, .argb = color(paint->items[0].color, ink)};
    if (paint->len > SVG_ATTR_MAX)
        return SVG_LIMIT;
    char url[SVG_ATTR_MAX + 1];
    os64_memcpy(url, paint->text, paint->len);
    url[paint->len] = 0;
    uint64_t target = 0;
    svg_status_t status = fragment_target(a, url, &target);
    if (status != SVG_OK || !target)
        return status;
    const os64_html_node_t *resource = (const void *)(uintptr_t)target;
    if (same_word(resource->name, "pattern"))
        return SVG_UNSUPPORTED;
    bool radial = same_word(resource->name, "radialGradient");
    if (!radial && !same_word(resource->name, "linearGradient"))
        return SVG_OK;
    const char *names[] = {"gradientUnits",
                           "spreadMethod",
                           "gradientTransform",
                           "x1",
                           "y1",
                           "x2",
                           "y2",
                           "cx",
                           "cy",
                           "r",
                           "fx",
                           "fy",
                           "fr"};
    const char *attrs[13] = {0};
    const os64_html_node_t *seen[SVG_DEPTH_MAX], *stops = NULL, *node = resource;
    size_t depth = 0;
    while (node) {
        if (!adapter_spend(a, 1))
            return a->stopped;
        if (depth == SVG_DEPTH_MAX)
            return SVG_LIMIT;
        if (!adapter_spend(a, depth))
            return a->stopped;
        for (size_t i = 0; i < depth; ++i)
            if (seen[i] == node)
                return SVG_OK;
        seen[depth++] = node;
        bool template_radial = same_word(node->name, "radialGradient");
        for (size_t i = 0; i < 13; ++i) {
            // Different gradient types share stop content and common attributes,
            // but geometric attributes belong to their own element type.
            if (i >= 3 && (i >= 7) != template_radial)
                continue;
            const os64_html_attr_t *v = os64_html_attr(node, names[i]);
            if (!attrs[i] && v && !v->ns)
                attrs[i] = v->value;
        }
        if (!stops) {
            for (const os64_html_node_t *child = node->first_child; child; child = child->next) {
                if (!adapter_spend(a, 1))
                    return a->stopped;
                if (child->kind != OS64_HTML_ELEMENT)
                    continue;
                if (child->ns == OS64_HTML_NS_SVG && same_word(child->name, "stop")) {
                    stops = node;
                    break;
                }
                if (!image_inert(a, child) && !ignored(child))
                    return SVG_UNSUPPORTED;
            }
        }
        uint64_t next = 0;
        status = href_target(a, node, &next);
        if (status != SVG_OK)
            return status;
        node = (const void *)(uintptr_t)next;
        if (node && !same_word(node->name, "linearGradient") &&
            !same_word(node->name, "radialGradient"))
            node = NULL;
    }
    svg_linear_gradient_t *g = &a->gradients[part];
    *g = (svg_linear_gradient_t){
        .x2 = 1, .transform = identity, .object_bbox = true, .stops = a->gradient_stops[part]};
    if (attrs[0]) {
        if (same_word(attrs[0], "userSpaceOnUse"))
            g->object_bbox = false;
        else if (!same_word(attrs[0], "objectBoundingBox"))
            return SVG_UNSUPPORTED;
    }
    if (attrs[1]) {
        if (same_word(attrs[1], "repeat"))
            g->spread = SVG_SPREAD_REPEAT;
        else if (same_word(attrs[1], "reflect"))
            g->spread = SVG_SPREAD_REFLECT;
        else if (!same_word(attrs[1], "pad"))
            return SVG_UNSUPPORTED;
    }
    svg_radial_gradient_t *rg = &a->radial_gradients[part];
    *rg = (svg_radial_gradient_t){0};
    double *coords[] = {&g->x1,  &g->y1, &g->x2,  &g->y2,  &rg->cx,
                        &rg->cy, &rg->r, &rg->fx, &rg->fy, &rg->fr};
    const char *defaults[] = {"0%", "0%", "100%", "0%", "50%", "50%", "50%", NULL, NULL, "0%"};
    for (size_t i = radial ? 4 : 0; i < (radial ? 10 : 4); ++i) {
        const char *text = attrs[i + 3] ? attrs[i + 3] : defaults[i];
        if (!text) {
            *coords[i] = i == 7 ? rg->cx : rg->cy;
            continue;
        }
        bool radius = i == 6 || i == 9;
        bool vertical = i == 1 || i == 3 || i == 5 || i == 8;
        double percent = g->object_bbox ? 1
                         : radius       ? hypot(a->width, a->height) / sqrt(2)
                         : vertical     ? a->height
                                        : a->width;
        status = gradient_number(a, text, percent, false, coords[i]);
        if (status != SVG_OK)
            return status;
        if (radius && *coords[i] < 0)
            return SVG_MALFORMED;
    }
    status = resource_transform(a, resource, attrs[2], &g->transform);
    if (status != SVG_OK)
        return status;
    const garb_prop_t extra[] = {GARB_TRANSFORM_ORIGIN, GARB_TRANSLATE, GARB_ROTATE, GARB_SCALE};
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]); ++i)
        if (winner(a->cascade, resource, extra[i]))
            return SVG_UNSUPPORTED;
    StopStyle host;
    status = gradient_style(a, resource, &host);
    if (status != SVG_OK)
        return status;
    if (host.linear)
        return SVG_UNSUPPORTED;
    if (stops)
        for (const os64_html_node_t *child = stops->first_child; child; child = child->next) {
            if (!adapter_spend(a, 1))
                return a->stopped;
            if (child->kind != OS64_HTML_ELEMENT)
                continue;
            if (child->ns != OS64_HTML_NS_SVG || !same_word(child->name, "stop")) {
                if (image_inert(a, child) || ignored(child))
                    continue;
                return SVG_UNSUPPORTED;
            }
            if (g->count == SVG_GRADIENT_STOPS_MAX)
                return SVG_LIMIT;
            if (stops != resource && garb_style_needs_substitution(a->cascade, child))
                return SVG_UNSUPPORTED;
            StopStyle stop;
            status = stop_style_step(a, child, &host, &stop);
            if (status != SVG_OK)
                return status;
            double offset = 0;
            const char *text = attr(child, "offset");
            if (*text)
                status = gradient_number(a, text, 1, true, &offset);
            if (status != SVG_OK)
                return status;
            offset = fmin(1, fmax(g->count ? g->stops[g->count - 1].offset : 0, offset));
            uint32_t rgba = stop.current ? stop.color : stop.stop;
            rgba = (rgba & 0xffffff) | (uint32_t)((rgba >> 24) * stop.opacity + .5) << 24;
            a->gradient_stops[part][g->count++] = (svg_gradient_stop_t){offset, rgba};
        }
    if (radial) {
        rg->transform = g->transform;
        rg->object_bbox = g->object_bbox;
        rg->spread = g->spread;
        rg->stops = g->stops;
        rg->count = g->count;
        *out = (svg_paint_t){.kind = SVG_PAINT_RADIAL, .radial = rg};
    } else
        *out = (svg_paint_t){.kind = SVG_PAINT_LINEAR, .linear = g};
    return SVG_OK;
}
// A clip source inherits through its own DOM ancestors. Temporarily using the
// consumer's record avoids a second ancestry mechanism; restore it on every exit.
static svg_status_t clip_computed(Adapter *a, uint64_t instance, const os64_html_node_t *n,
                                  Computed *out)
{
    Instance saved = a->instances[instance];
    a->instances[instance] = (Instance){.source = n};
    a->clip_style = true;
    svg_status_t status = compute(a, instance, out);
    a->clip_style = false;
    a->instances[instance] = saved;
    if (status == SVG_OK && out->transform_css)
        status = css_transform(out->transform_css, &out->s.transform);
    if (status != SVG_OK)
        return status;
    if (out->clip_css && !keyword(out->clip_css, "none"))
        return SVG_UNSUPPORTED;
    const garb_prop_t transforms[] = {GARB_TRANSFORM_ORIGIN, GARB_TRANSLATE, GARB_ROTATE,
                                      GARB_SCALE};
    for (size_t i = 0; i < sizeof(transforms) / sizeof(transforms[0]); ++i)
        if (winner(a->cascade, n, transforms[i]))
            return SVG_UNSUPPORTED;
    return SVG_OK;
}
static svg_status_t clip_source(void *ctx, void *snapshot, const svg_style_request_t *r,
                                svg_clip_source_t *out)
{
    Adapter *a = ctx;
    (void)snapshot;
    *out = (svg_clip_source_t){0};
    a->width = a->instances[r->instance].width;
    a->height = a->instances[r->instance].height;
    svg_status_t status;
    const garb_val_t *v = a->instances[r->instance].clip_css;
    if (!v || keyword(v, "none"))
        return SVG_OK;
    if (v->kind != GARB_V_URL)
        return SVG_UNSUPPORTED;
    if (v->len > SVG_ATTR_MAX)
        return SVG_LIMIT;
    char url[SVG_ATTR_MAX + 1];
    for (size_t i = 0; i < v->len; ++i)
        url[i] = v->text[i];
    url[v->len] = 0;
    uint64_t source;
    status = fragment_target(a, url, &source);
    if (status != SVG_OK || !source)
        return status;
    const os64_html_node_t *resource = (const void *)(uintptr_t)source;
    if (!same_word(resource->name, "clipPath"))
        return SVG_OK;
    const char *units = attr(resource, "clipPathUnits");
    bool object_bbox = same_word(units, "objectBoundingBox");
    if (*units && !same_word(units, "userSpaceOnUse") && !object_bbox)
        return SVG_UNSUPPORTED;
    Computed container;
    status = clip_computed(a, r->instance, resource, &container);
    if (status != SVG_OK)
        return status;
    *out = (svg_clip_source_t){.active = true, .kind = SVG_NODE_PATH,
                               .transform = identity, .object_bbox = object_bbox,
                               .outer_transform = container.s.transform};
    bool found = false;
    for (const os64_html_node_t *n = resource->first_child; n; n = n->next) {
        if (!adapter_spend(a, 1))
            return a->stopped;
        if (n->kind != OS64_HTML_ELEMENT)
            continue;
        if (n->ns != OS64_HTML_NS_SVG)
            continue;
        // Scripts and animation do not contribute clip silhouettes in image mode.
        if (image_inert(a, n) || same_word(n->name, "title") || same_word(n->name, "desc") ||
            same_word(n->name, "metadata") || same_word(n->name, "style"))
            continue;
        Computed child;
        status = clip_computed(a, r->instance, n, &child);
        if (status != SVG_OK)
            return status;
        if (!child.s.display || !child.s.visible)
            continue;
        if (found)
            return SVG_UNSUPPORTED; // Multiple silhouettes need a geometric union.
        bool path = same_word(n->name, "path");
        if (!path && !basic_shape(n))
            return SVG_UNSUPPORTED;
        found = true;
        out->even_odd = child.clip_even_odd;
        out->transform = object_bbox ? child.s.transform
                                     : multiply(container.s.transform, child.s.transform);
        if (!finite_map(out->transform))
            return SVG_LIMIT;
        if (path) {
            const char *d = attr(n, "d");
            size_t len = 0;
            while (len <= 1048576 && d[len])
                ++len;
            if (len > 1048576)
                return SVG_LIMIT;
            out->d = (svg_string_t){d, len};
        } else {
            out->kind = SVG_NODE_SHAPE;
            Instance saved = a->instances[r->instance];
            a->instances[r->instance] = (Instance){.source = n};
            svg_style_request_t req = *r;
            req.source = (uintptr_t)n;
            a->clip_geometry = true;
            status = shape(a, snapshot, &req, &out->shape);
            a->clip_geometry = false;
            a->instances[r->instance] = saved;
            if (status != SVG_OK)
                return status;
        }
    }
    if (a->mode == SVG_MODE_IMAGE && r->source == (uintptr_t)a->root) {
        // The outer image root has a CSS viewport box. Its clip uses that box
        // and viewport units, outside viewBox; the scene consumes content units.
        Map content = a->image_viewport.content_transform;
        if (!content.a || !content.d)
            return SVG_LIMIT;
        Map inverse = {1 / content.a, 0, 0, 1 / content.d,
                       -content.tx / content.a, -content.ty / content.d};
        Map clip = out->transform;
        if (object_bbox) {
            Map box = {a->image_viewport.width, 0, 0, a->image_viewport.height, 0, 0};
            clip = multiply(out->outer_transform, multiply(box, clip));
        }
        out->transform = multiply(inverse, clip);
        out->outer_transform = identity;
        out->object_bbox = false;
        if (!finite_map(out->transform))
            return SVG_LIMIT;
    }
    return SVG_OK;
}
struct yonder_svg_cache {
    os64_geometry_memory_t memory;
    svg_context_t *context;
    svg_raster_cache_t *raster;
    size_t owned_bytes, key_bytes;
    uint64_t rasterizations, bypasses;
    bool active;
    void *cancel_context;
    bool (*cancelled)(void *);
};
static os64_geometry_status_t cache_allocate(void *ctx, size_t bytes, void **out)
{
    yonder_svg_cache_t *cache = ctx;
    os64_geometry_status_t status = cache->memory.alloc(cache->memory.context, bytes, out);
    if (status == OS64_GEOMETRY_OK && *out)
        cache->owned_bytes += bytes;
    return status;
}
static void cache_free(void *ctx, void *p, size_t bytes)
{
    yonder_svg_cache_t *cache = ctx;
    cache->memory.free(cache->memory.context, p, bytes);
    cache->owned_bytes -= bytes;
}
static bool cache_cancelled(void *ctx)
{
    yonder_svg_cache_t *cache = ctx;
    return cache->cancelled && cache->cancelled(cache->cancel_context);
}
yonder_svg_cache_t *yonder_svg_cache_create(const os64_geometry_memory_t *memory, size_t bytes,
                                            size_t entries, size_t key_bytes)
{
    if (!memory || !memory->alloc || !memory->free || !bytes || !entries || !key_bytes)
        return NULL;
    void *storage = NULL;
    if (memory->alloc(memory->context, sizeof(yonder_svg_cache_t), &storage) != OS64_GEOMETRY_OK ||
        !storage)
        return NULL;
    yonder_svg_cache_t *cache = storage;
    *cache = (yonder_svg_cache_t){
        .memory = *memory, .owned_bytes = sizeof(*cache), .key_bytes = key_bytes};
    svg_options_t options = {.memory = {cache, cache_allocate, cache_free},
                             .limits = svg_default_limits(),
                             .cancel_context = cache,
                             .cancelled = cache_cancelled};
    // Entry admission charges allocation plus copying; cover an 8 MiB entry
    // while retaining a finite comparison/copy budget independent of raster work.
    options.limits.work = 64u << 20;
    if (svg_create(&options, &cache->context) != SVG_OK ||
        svg_raster_cache_create(cache->context, bytes, entries, &cache->raster) != SVG_OK) {
        yonder_svg_cache_free(cache);
        return NULL;
    }
    return cache;
}
void yonder_svg_cache_free(yonder_svg_cache_t *cache)
{
    if (!cache)
        return;
    if (cache->raster)
        svg_raster_cache_release(cache->context, cache->raster);
    if (cache->context)
        svg_destroy(cache->context);
    cache->memory.free(cache->memory.context, cache, sizeof(*cache));
}
void yonder_svg_cache_trim(yonder_svg_cache_t *cache)
{
    if (cache && !cache->active)
        svg_raster_cache_clear(cache->context, cache->raster);
}
yonder_svg_cache_stats_t yonder_svg_cache_stats(const yonder_svg_cache_t *cache)
{
    yonder_svg_cache_stats_t stats = {0};
    if (cache) {
        svg_raster_cache_stats(cache->raster, &stats.raster);
        stats.owned_bytes = cache->owned_bytes;
        stats.rasterizations = cache->rasterizations;
        stats.bypasses = cache->bypasses;
    }
    return stats;
}
static svg_status_t render_cached(Adapter *a, svg_context_t *context, const svg_scene_t *scene,
                                  const svg_render_options_t *options,
                                  const svg_render_target_t *target, yonder_svg_cache_t *cache)
{
    if (!cache)
        return svg_scene_render(context, scene, options, target, NULL);
    svg_raster_key_t *key = NULL;
    bool hit = false;
    svg_status_t status =
        svg_raster_key_create(context, scene, options, target, cache->key_bytes, &key);
    if (status == SVG_CANCELLED)
        return status;
    if (status != SVG_OK)
        ++cache->bypasses;
    if (key) {
        cache->active = true;
        cache->cancel_context = a->cancel_context;
        cache->cancelled = a->cancelled;
        status = svg_raster_cache_read(cache->context, cache->raster, key, target, &hit);
        cache->active = false;
        cache->cancel_context = NULL;
        cache->cancelled = NULL;
        if (status != SVG_OK && status != SVG_CANCELLED)
            ++cache->bypasses;
    }
    if (status != SVG_CANCELLED && !hit) {
        ++cache->rasterizations;
        status = svg_scene_render(context, scene, options, target, NULL);
        if (key && (status == SVG_LIMIT || status == SVG_NO_MEMORY)) {
            // The optional key competes with raster scratch in the owner ledger.
            // Retry without it; the renderer replaces the whole destination.
            svg_raster_key_release(context, key);
            key = NULL;
            ++cache->bypasses;
            ++cache->rasterizations;
            status = svg_scene_render(context, scene, options, target, NULL);
        }
        if (status == SVG_OK && key) {
            cache->active = true;
            cache->cancel_context = a->cancel_context;
            cache->cancelled = a->cancelled;
            svg_status_t stored =
                svg_raster_cache_store(cache->context, cache->raster, key, target, status);
            cache->active = false;
            cache->cancel_context = NULL;
            cache->cancelled = NULL;
            if (stored == SVG_CANCELLED)
                status = stored;
            else if (stored != SVG_OK)
                ++cache->bypasses;
        }
    }
    if (key)
        svg_raster_key_release(context, key);
    return status;
}
void yonder_svg_pixels_free(const os64_geometry_memory_t *m, yonder_svg_pixels_t *out)
{
    if (out->pixels)
        m->free(m->context, out->pixels, out->bytes);
    *out = (yonder_svg_pixels_t){0};
}
static svg_status_t render_adapter(Adapter *a, const Map *map, os64_gui_rect_t content,
                                    int64_t x, int64_t y, uint64_t width, uint64_t height,
                                    const os64_geometry_backend_t *backend,
                                    yonder_svg_cache_t *cache, yonder_svg_pixels_t *out)
{
    svg_context_t *c = NULL;
    svg_scene_t *scene = NULL;
    svg_options_t options = {.memory = a->memory, .cancel_context = a->cancel_context,
                             .cancelled = a->cancelled, .limits = svg_default_limits()};
    options.limits.scene_nodes = SVG_VISITS_MAX;
    svg_status_t status = svg_create(&options, &c);
    if (status != SVG_OK)
        return status;
    svg_provider_t provider = {a, acquire, release, node, style, shape, reference, clip_source, glyphs};
    text_begin(a);
    status = svg_scene_prepare(c, &provider, a->mode, map, &scene);
    if (status == SVG_OK) {
        out->bytes = (size_t)(width * height * 4);
        void *pixels = NULL;
        os64_geometry_status_t allocation = a->memory.alloc(a->memory.context, out->bytes, &pixels);
        if (allocation != OS64_GEOMETRY_OK || !pixels)
            status = allocation == OS64_GEOMETRY_LIMIT ? SVG_LIMIT : SVG_NO_MEMORY;
        else {
            out->pixels = pixels;
            out->rect = (os64_gui_rect_t){(int32_t)x, (int32_t)y, (int32_t)width, (int32_t)height};
            svg_render_target_t target = {.origin_x = (double)(x - content.x),
                                          .origin_y = (double)(y - content.y),
                                          .width = (uint32_t)width,
                                          .height = (uint32_t)height,
                                          .stride = (size_t)width * 4,
                                          .capacity = out->bytes,
                                          .pixels = out->pixels};
            svg_render_options_t render = svg_render_options_default(backend);
            status = render_cached(a, c, scene, &render, &target, cache);
        }
    }
    if (scene)
        svg_scene_release(c, scene);
    svg_destroy(c);
    text_end(a);
    if (status != SVG_OK)
        yonder_svg_pixels_free(&a->memory, out);
    else
        out->omitted_subtrees = a->omitted_subtrees;
    return status;
}
svg_status_t yonder_svg_render(const os64_html_document_t *doc, const garb_cascade_t *cascade,
                               const flow_box_t *box, os64_gui_rect_t content, os64_gui_rect_t clip,
                               uint32_t zoom, uint32_t initial_color,
                               const os64_geometry_memory_t *memory,
                               const os64_geometry_backend_t *backend, yonder_svg_cache_t *cache,
                               const yonder_svg_text_t *text, yonder_svg_pixels_t *out)
{
    if (!out)
        return SVG_BAD_ARGUMENT;
    *out = (yonder_svg_pixels_t){0};
    if (!doc || !cascade || !box || !flow_svg_root(box->node) || !memory || !memory->alloc ||
        !memory->free || !zoom)
        return SVG_BAD_ARGUMENT;
    if (garb_cascade_env(cascade).modern_off)
        return SVG_UNSUPPORTED;
    if (garb_cascade_incomplete(cascade))
        return SVG_LIMIT;
    int64_t x = fmax(content.x, clip.x), y = fmax(content.y, clip.y);
    int64_t x1 = fmin((int64_t)content.x + content.w, (int64_t)clip.x + clip.w);
    int64_t y1 = fmin((int64_t)content.y + content.h, (int64_t)clip.y + clip.h);
    if (content.w <= 0 || content.h <= 0 || x1 <= x || y1 <= y)
        return SVG_OK;
    uint64_t width = (uint64_t)(x1 - x), height = (uint64_t)(y1 - y);
    if (width > 16384 || height > 16384 || width * height > 8388608)
        return SVG_LIMIT;
    Adapter a = {.doc = doc,
                 .cascade = cascade,
                 .root = box->node,
                 .root_color = box->style->color ^ 0xff000000u,
                 .initial_color = initial_color,
                 .memory = *memory,
                 .text = text,
                 .root_style = box->style,
                 // flow's sizes are the zoomed page's; user units are not.
                 .root_font_px = box->style->font_size / (double)FLOW_UNITS_PER_PX * 1000 / zoom,
                 .root_spacing_px =
                     box->style->letter_spacing / (double)FLOW_UNITS_PER_PX * 1000 / zoom};
    Map map;
    svg_status_t status = viewport(&a, content.w, content.h, zoom, &map);
    if (status == SVG_PENDING)
        return SVG_OK;
    if (status != SVG_OK)
        return status;
    if (!winner(cascade, box->node, GARB_TRANSFORM)) {
        Map root_transform;
        if (!transform_attribute(attr(box->node, "transform"), &root_transform))
            return SVG_MALFORMED;
        // The root transform sits outside viewBox, in CSS user units.
        // Convert its translation to the zoomed box coordinate system.
        root_transform.tx *= zoom / 1000.0;
        root_transform.ty *= zoom / 1000.0;
        map = multiply(root_transform, map);
        if (!finite_map(map))
            return SVG_LIMIT;
    }
    return render_adapter(&a, &map, content, x, y, width, height, backend, cache, out);
}

svg_status_t yonder_svg_render_image_tree(const os64_html_document_t *doc,
                                         const garb_cascade_t *cascade,
                                         const yonder_svg_image_view_t *view,
                                         const os64_geometry_memory_t *memory,
                                         const os64_geometry_backend_t *backend,
                                         yonder_svg_pixels_t *out)
{
    if (!out)
        return SVG_BAD_ARGUMENT;
    *out = (yonder_svg_pixels_t){0};
    if (!doc || !doc->is_xml || !cascade || !view || !memory || !memory->alloc || !memory->free)
        return SVG_BAD_ARGUMENT;
    const os64_html_node_t *root = os64_html_document_element(doc);
    if (!root || root->ns != OS64_HTML_NS_SVG || !same_word(root->name, "svg"))
        return SVG_UNSUPPORTED;
    if (garb_cascade_incomplete(cascade))
        return SVG_LIMIT;
    if ((!view->pixel_width) != (!view->pixel_height))
        return SVG_BAD_ARGUMENT;
    if (!isfinite(view->width) || !isfinite(view->height) ||
        view->width < 0 || view->height < 0 || view->width > 16384 || view->height > 16384)
        return SVG_LIMIT;
    uint32_t pw = view->pixel_width ? view->pixel_width : (uint32_t)ceil(view->width);
    uint32_t ph = view->pixel_height ? view->pixel_height : (uint32_t)ceil(view->height);
    if (pw > 16384 || ph > 16384 ||
        (uint64_t)pw * ph > 8388608)
        return SVG_LIMIT;
    if (!view->width || !view->height)
        return SVG_OK;
    Adapter a = {.doc = doc, .cascade = cascade, .root = root, .initial_color = 0xff000000,
                 .memory = *memory, .mode = SVG_MODE_IMAGE,
                 .cancel_context = view->cancel_context, .cancelled = view->cancelled,
                 .text = view->text};
    double width = view->width, height = view->height;
    double view_box[4];
    if (!viewbox(root, view_box)) {
        // Without viewBox, fixed root dimensions define the image's drawing
        // space. Scale that space into the host's object rectangle per axis;
        // using the smaller host dimensions here would crop the artwork.
        // The cascade still uses the host viewport for media queries.
        double fixed;
        if (natural_dimension(winner(cascade, root, GARB_WIDTH), &fixed) && fixed > 0)
            width = fixed;
        if (natural_dimension(winner(cascade, root, GARB_HEIGHT), &fixed) && fixed > 0)
            height = fixed;
        if (width > 1000000 || height > 1000000)
            return SVG_LIMIT;
    }
    Map content_map;
    svg_status_t status = viewport_map(root, width, height, &a.width, &a.height, &content_map);
    if (status == SVG_PENDING)
        return SVG_OK;
    if (status != SVG_OK)
        return status;
    // Root transforms and root clipping remain in the host viewport's
    // coordinates; only the content mapping scales the fixed drawing space.
    content_map = multiply((Map){view->width / width, 0, 0, view->height / height, 0, 0},
                           content_map);
    if (!finite_map(content_map))
        return SVG_LIMIT;
    a.image_viewport = (svg_viewport_t){.active = true, .width = view->width,
                                       .height = view->height, .content_transform = content_map};
    Map output = {(double)pw / view->width, 0, 0, (double)ph / view->height, 0, 0};
    return render_adapter(&a, &output, (os64_gui_rect_t){0, 0, pw, ph},
                          0, 0, pw, ph, backend, view->cache, out);
}

/* ONE ELEMENT'S OWN GEOMETRY, in its user space, resolved through its
 * chain's cascade and viewports without preparing a scene: the fill
 * query's, and the measure's for a path, shape or text the drawn scene
 * leaves out (inside defs, a symbol, a clipPath). The path and the context
 * are the caller's to release with local_free, which also takes the
 * adapter's instances and a text's layouts; a basic shape's resolved
 * values ride along, since an empty shape's box is still where it was
 * resolved. getCTM's chain for an element the drawn scene leaves out is
 * composed from the same chain (local_ctm), from the root's viewBox
 * mapping, which `root_map` keeps when the chain's viewports are resolved.
 */
typedef struct {
    Adapter a;
    svg_context_t *ctx;
    svg_path_t *path;
    svg_shape_t shape;
    Map root_map;
    bool shaped, even_odd;
} Local;
static void local_free(Local *l, const os64_geometry_memory_t *memory)
{
    if(l->path)svg_path_release(l->ctx,l->path);
    if(l->ctx)svg_destroy(l->ctx);
    text_end(&l->a);
    if(l->a.instances)memory->free(memory->context,l->a.instances,l->a.capacity*sizeof(Instance));
    l->path=NULL;l->ctx=NULL;l->a.instances=NULL;
}
// The chain's half: the adapter's instances for `node` and its ancestors,
// `node` the last (`*last`), with the viewports `sizes` asks for resolved:
// none (a path's own geometry needs none), the root's alone (getCTM
// resolves a nested svg's where Chrome lays it out), or every svg's.
typedef enum { LOCAL_SIZES_NONE, LOCAL_SIZES_ROOT, LOCAL_SIZES_ALL } LocalSizes;
static svg_status_t local_chain(const os64_html_document_t *doc,const garb_cascade_t *cascade,
    const flow_tree_t *tree,const os64_html_node_t *node,uint32_t zoom,
    const os64_geometry_memory_t *memory,bool (*cancelled)(void *),void *cancel_context,LocalSizes sizes,
    Local *l,uint64_t *last)
{
    *l=(Local){0};
    *last=0;
    if(garb_cascade_incomplete(cascade))return SVG_LIMIT;
    /* No viewport until an svg makes one: with none, a percentage is of 0. */
    l->a=(Adapter){.doc=doc,.cascade=cascade,.memory=*memory,
        .cancelled=cancelled,.cancel_context=cancel_context};
    Adapter *a=&l->a;
    const os64_html_node_t *chain[SVG_DEPTH_MAX];size_t count=0;
    /* The chain climbs from a shadow tree's top element to its host, so an
     * svg inside a shadow tree inherits through the host and reaches the
     * document. A slotted svg's chain is its tree's, not the flat tree's
     * through its slot (SHADOW_DOM.md A.3, D3's). */
    for(const os64_html_node_t *n=node;n&&n->kind==OS64_HTML_ELEMENT;) {
        if(count==SVG_DEPTH_MAX)return SVG_LIMIT;
        chain[count++]=n;
        const os64_html_node_t *host=n->parent?os64_html_shadow_host(n->parent):NULL;
        n=host?host:n->parent;
    }
    /* The cascade contains connected document nodes. A detached node has no
     * resolved style here; absence of a winner cannot mean an initial value. */
    if(!count || chain[count-1]->parent!=doc->document)return SVG_UNSUPPORTED;
    svg_status_t status=SVG_OK;Computed computed=initial(0xff000000);
    uint64_t instance=0;bool boxless=false;
    while(count && status==SVG_OK) {
        const os64_html_node_t *n=chain[--count];
        svg_style_request_t request={.source=(uintptr_t)n,.instance=instance+1,.parent_instance=instance};
        status=remember(a,&request);if(status!=SVG_OK)break;
        instance++;
        const garb_val_t *rule=winner(cascade,n,GARB_FILL_RULE);
        if(rule) {Computed parent=computed;status=apply(a,&computed,&parent,GARB_FILL_RULE,rule);}
        /* Only viewport dimensions affect geometry. Display, paint, clipping,
         * opacity and transforms must not alter a local fill membership query. */
        if(status==SVG_OK && n->ns==OS64_HTML_NS_SVG && same_word(n->name,"svg") &&
           (sizes==LOCAL_SIZES_ALL || (sizes==LOCAL_SIZES_ROOT && !a->root))) {
            double w=a->width,h=a->height;
            const flow_box_t *box=tree?flow_box_for(tree,n):NULL;
            /* An svg with no box, an outermost one flow gave none or a nested
             * one that is display: none, is no viewport, nor is any svg in
             * it: a percentage inside is of nothing, whatever sizes or
             * viewBox it has written (svg_no_box_headless159.txt). */
            boxless=boxless||(a->root?keyword(winner(cascade,n,GARB_DISPLAY),"none"):!box);
            if(boxless) {
                if(!a->root) {a->root=n;l->root_map=identity;}
                a->width=a->height=0;
                a->instances[instance].width=a->instances[instance].height=0;
                continue;
            }
            if(!a->root && box) {
                w=(double)box->content.w*1000/zoom;h=(double)box->content.h*1000/zoom;
            } else {
                status=geometry_value(a,instance,GARB_WIDTH,a->width,a->width,&w);
                if(status==SVG_OK)status=geometry_value(a,instance,GARB_HEIGHT,a->height,a->height,&h);
            }
            bool root=!a->root;
            if(root)a->root=n;
            Map map;
            if(status==SVG_OK)status=viewport_map(n,w,h,&a->width,&a->height,&map);
            /* A zero viewBox reads as none here (Chrome's geometry and
             * matrices), and that is the answer viewport_map has left. */
            if(status==SVG_PENDING)status=SVG_OK;
            if(status==SVG_OK && root)l->root_map=map;
            a->instances[instance].width=a->width;a->instances[instance].height=a->height;
        }
    }
    l->even_odd=computed.s.even_odd;
    *last=instance;
    return status;
}
static svg_status_t local_geometry(const os64_html_document_t *doc,const garb_cascade_t *cascade,
    const flow_tree_t *tree,const os64_html_node_t *node,uint32_t zoom,
    const os64_geometry_memory_t *memory,bool (*cancelled)(void *),void *cancel_context,Local *l)
{
    uint64_t instance;
    svg_status_t status=local_chain(doc,cascade,tree,node,zoom,memory,cancelled,cancel_context,
                                    node_kind(node)!=SVG_NODE_PATH?LOCAL_SIZES_ALL:LOCAL_SIZES_NONE,l,&instance);
    Adapter *a=&l->a;
    svg_options_t options={.memory=*memory,.cancelled=cancelled,.cancel_context=cancel_context,
                           .limits=svg_default_limits()};
    svg_parse_result_t parsed;
    if(status==SVG_OK)status=svg_create(&options,&l->ctx);
    if(status==SVG_OK && node_kind(node)==SVG_NODE_PATH) {
        const char *d=attr(node,"d");size_t len=0;
        while(len<=options.limits.input_bytes && d[len])len++;
        if(len>options.limits.input_bytes)status=SVG_LIMIT;
        else status=svg_path_parse(l->ctx,(svg_string_t){d,len},&l->path,&parsed);
    } else if(status==SVG_OK) {
        svg_style_request_t request={.source=(uintptr_t)node,.instance=instance};
        status=shape(a,NULL,&request,&l->shape);
        l->shaped=status==SVG_OK;
        if(status==SVG_OK)status=svg_path_from_shape(l->ctx,&l->shape,&l->path,&parsed);
    }
    if(status==SVG_MALFORMED && l->path)status=SVG_OK;
    return status;
}

svg_status_t yonder_svg_contains(const os64_html_document_t *doc,const garb_cascade_t *cascade,
    const flow_tree_t *tree,const os64_html_node_t *node,uint32_t zoom,
    const os64_geometry_memory_t *memory,bool (*cancelled)(void *),void *cancel_context,
    double x,double y,bool *inside)
{
    if(!inside)return SVG_BAD_ARGUMENT;
    *inside=false;
    if(!doc||!cascade||!node||!memory||!memory->alloc||!memory->free||!zoom||
       !os64_html_owns_node(doc,node))return SVG_BAD_ARGUMENT;
    if(node_kind(node)!=SVG_NODE_PATH && !basic_shape(node))return SVG_BAD_ARGUMENT;
    Local l;
    svg_status_t status=local_geometry(doc,cascade,tree,node,zoom,memory,cancelled,cancel_context,&l);
    if(status==SVG_OK)status=svg_path_contains(l.ctx,l.path,(os64_geometry_point_t){x,y},l.even_odd,inside);
    local_free(&l,memory);
    return status;
}

/* THE MEASURE SCENES. A table is the boxes of every element the drawn
 * scene holds outside use instances, sorted by node so a read bisects it.
 * It is made by preparing the root's scene as the painter does, measuring
 * (geometry alone), reading each item's box, and letting the scene go: the
 * table is what is kept, and the scene's own memory is the preparation's
 * scratch. An element whose geometry the measure refused (measure_refuses)
 * is in the table too, marked, so a read of it is refused. A text's row
 * carries its length (getComputedTextLength) beside its box, and the tspans
 * and links inside it, no items of the scene, have rows made from its
 * layout (text_spans). The table's characters follow its rows in its one
 * allocation, each laid-out text's in turn (TextChar), and a text's row
 * and its tspans' and links' name theirs, [first, first + nchars). A row
 * carries its element's getCTM and chain (yonder_svg_ctm_t), products
 * made forward from the scene's transforms (item_ctm), so no answer goes
 * through an inverse. */
typedef struct {
    const os64_html_node_t *node;
    double box[4], length;
    double ctm[6], chain[6];
    size_t first, nchars;
    bool refused;
} MeasureEntry;
typedef struct {
    const os64_html_node_t *root; // NULL: a free slot
    const flow_tree_t *tree;
    uint64_t version, generation, read;
    uint32_t zoom;
    int32_t width, height;
    MeasureEntry *entries;
    size_t count;
    TextChar *chars; // after the entries, in their allocation
    size_t nchars;
} MeasureScene;
static size_t measure_bytes(const MeasureScene *s)
{
    return s->count * sizeof(MeasureEntry) + s->nchars * sizeof(TextChar);
}
/* THE KEPT GEOMETRY: the path getTotalLength, getPointAtLength and
 * isPointInStroke last answered for, with its measure and its stroke's
 * outline, each made at the first read that wants it. A page asks one
 * element many times over (a point for each step of an animation, a hit for
 * each move of a pointer), and between two such reads nothing it was made
 * from has changed.
 *
 * It is kept while what it was made from is equal, compared by value at every
 * read: a path's `d`, a basic shape's resolved numbers and `points`, and for
 * the outline every value of the stroke. Neither the element's address nor
 * its document's version could say it: a style moves the numbers with no
 * change to the document, and an element freed and another made at its
 * address moves no version. A read that is refused leaves nothing kept.
 *
 * Its context, and all it holds, are charged to the ledger through
 * kept_allocate, which holds them to YONDER_SVG_KEPT_BYTES. */
typedef struct {
    Map map;
    os64_geometry_stroke_t stroke;
    double dash[SVG_DASH_MAX], offset;
    size_t dashes;
    double path_length; // dash_path_length's, 0 without dashes
} StrokeValues;
typedef struct {
    bool shaped;       // from a basic shape, whose numbers are `shape`
    svg_shape_t shape; // its `points` compared in `text`
    char *text;        // a copy of `d` or `points`, `size` bytes, NULL for none
    size_t size;
    svg_context_t *context; // NULL: nothing kept
    svg_path_t *path;
    svg_measure_t *measure;  // NULL until asked for
    svg_geometry_t *outline; // NULL until asked for
    StrokeValues stroke;     // what `outline` was made from
    size_t bytes;            // what the context has on the ledger
} KeptGeometry;
struct yonder_svg_measures {
    os64_geometry_memory_t memory;
    MeasureScene scenes[YONDER_SVG_MEASURE_SCENES];
    size_t bytes;
    uint64_t clock, made, reads;
    KeptGeometry kept;
    uint64_t paths, outlines;
    bool active;
    // The read under way, for the kept geometry's context.
    bool (*cancelled)(void *);
    void *cancel_context;
    uint32_t polls;
};
yonder_svg_measures_t *yonder_svg_measures_create(const os64_geometry_memory_t *memory)
{
    if (!memory || !memory->alloc || !memory->free)
        return NULL;
    void *storage = NULL;
    if (memory->alloc(memory->context, sizeof(yonder_svg_measures_t), &storage) != OS64_GEOMETRY_OK || !storage)
        return NULL;
    yonder_svg_measures_t *m = storage;
    *m = (yonder_svg_measures_t){.memory = *memory};
    return m;
}
static void measure_drop(yonder_svg_measures_t *m, MeasureScene *s)
{
    if (s->entries)
        m->memory.free(m->memory.context, s->entries, measure_bytes(s));
    m->bytes -= measure_bytes(s);
    *s = (MeasureScene){0};
}
static os64_geometry_status_t kept_allocate(void *ctx, size_t bytes, void **out)
{
    yonder_svg_measures_t *m = ctx;
    *out = NULL;
    if (bytes > YONDER_SVG_KEPT_BYTES - m->kept.bytes)
        return OS64_GEOMETRY_LIMIT;
    os64_geometry_status_t status = m->memory.alloc(m->memory.context, bytes, out);
    if (status == OS64_GEOMETRY_OK && *out)
        m->kept.bytes += bytes;
    return status;
}
static void kept_release(void *ctx, void *p, size_t bytes)
{
    yonder_svg_measures_t *m = ctx;
    m->memory.free(m->memory.context, p, bytes);
    m->kept.bytes -= bytes;
}
/* libsvg asks at every unit of its work, tens of nanoseconds each, and the
 * page's budget answers from the clock, a system call that costs several
 * times that: one question in KEPT_POLL reaches it, the first of each read
 * among them. */
#define KEPT_POLL 256
static bool kept_cancelled(void *ctx)
{
    yonder_svg_measures_t *m = ctx;
    return m->cancelled && m->polls++ % KEPT_POLL == 0 && m->cancelled(m->cancel_context);
}
static void kept_drop(yonder_svg_measures_t *m)
{
    KeptGeometry *k = &m->kept;
    if (k->outline)
        svg_geometry_release(k->context, k->outline);
    if (k->measure)
        svg_measure_release(k->context, k->measure);
    if (k->path)
        svg_path_release(k->context, k->path);
    if (k->context)
        svg_destroy(k->context);
    if (k->text)
        kept_release(m, k->text, k->size);
    *k = (KeptGeometry){0};
}
void yonder_svg_measures_trim(yonder_svg_measures_t *m)
{
    if (!m || m->active)
        return;
    kept_drop(m);
    for (size_t i = 0; i < YONDER_SVG_MEASURE_SCENES; ++i)
        measure_drop(m, &m->scenes[i]);
}
void yonder_svg_measures_ledger(yonder_svg_measures_t *m, const os64_geometry_memory_t *memory)
{
    if (m && memory && memory->alloc && memory->free)
        m->memory = *memory;
}
void yonder_svg_measures_free(yonder_svg_measures_t *m)
{
    if (!m)
        return;
    m->active = false;
    yonder_svg_measures_trim(m);
    m->memory.free(m->memory.context, m, sizeof(*m));
}
yonder_svg_measures_stats_t yonder_svg_measures_stats(const yonder_svg_measures_t *m)
{
    return m ? (yonder_svg_measures_stats_t){m->made, m->reads, m->bytes, m->paths, m->outlines, m->kept.bytes}
             : (yonder_svg_measures_stats_t){0};
}
static void sift(MeasureEntry *e, size_t at, size_t n)
{
    for (size_t child; (child = 2 * at + 1) < n; at = child) {
        if (child + 1 < n && (uintptr_t)e[child + 1].node > (uintptr_t)e[child].node)
            ++child;
        if ((uintptr_t)e[at].node >= (uintptr_t)e[child].node)
            return;
        MeasureEntry t = e[at];
        e[at] = e[child];
        e[child] = t;
    }
}
static void sort_entries(MeasureEntry *e, size_t n)
{
    for (size_t i = n / 2; i-- > 0;)
        sift(e, i, n);
    for (size_t end = n; end-- > 1;) {
        MeasureEntry t = e[0];
        e[0] = e[end];
        e[end] = t;
        sift(e, 0, end);
    }
}
static void bounds_box(const svg_bounds_t *b, double box[4])
{
    box[0] = b->min_x;
    box[1] = b->min_y;
    box[2] = b->max_x - b->min_x;
    box[3] = b->max_y - b->min_y;
}
// A basic shape whose path is empty (a rectangle or ellipse with a zero
// extent) is still placed where it was resolved, as other browsers place it.
static void shape_box(const svg_shape_t *s, double box[4])
{
    if (s->kind == SVG_SHAPE_RECT) {
        box[0] = s->x, box[1] = s->y, box[2] = s->width, box[3] = s->height;
    } else if (s->kind == SVG_SHAPE_ELLIPSE) {
        box[0] = s->x - s->rx, box[1] = s->y - s->ry, box[2] = 2 * s->rx, box[3] = 2 * s->ry;
    }
}
// One item's box: a path's or shape's own geometry; a container's subtree
// in its content user space (descendants' transforms and viewports in, its
// own placement and viewBox out), a use's moved by its x and y alone, which
// getBBox counts and its transform it does not.
static svg_status_t item_box(Adapter *a, svg_context_t *c, const svg_scene_t *scene, size_t i,
                             const svg_scene_item_t *item, double box[4])
{
    svg_bounds_t b = {.empty = true};
    svg_status_t status = SVG_OK;
    if (item->kind == SVG_NODE_PATH || item->kind == SVG_NODE_SHAPE) {
        if (item->path)
            status = svg_path_bounds(c, item->path, &identity, &b);
    } else {
        status = svg_scene_object_bounds(c, scene, i, &b);
    }
    if (status != SVG_OK)
        return status;
    if (!b.empty)
        bounds_box(&b, box);
    a->width = a->instances[item->instance].width;
    a->height = a->instances[item->instance].height;
    if (b.empty && item->kind == SVG_NODE_SHAPE) {
        svg_style_request_t request = {.source = item->source, .instance = item->instance};
        svg_shape_t resolved;
        status = shape(a, NULL, &request, &resolved);
        if (status == SVG_OK)
            shape_box(&resolved, box);
    } else if (!b.empty && item->kind == SVG_NODE_USE) {
        double x, y;
        status = geometry_value(a, item->instance, GARB_X, a->width, 0, &x);
        if (status == SVG_OK)
            status = geometry_value(a, item->instance, GARB_Y, a->height, 0, &y);
        if (status == SVG_OK)
            box[0] += x, box[1] += y;
    }
    return status;
}
static void map_store(Map m, double out[6])
{
    out[0] = m.a, out[1] = m.b, out[2] = m.c, out[3] = m.d, out[4] = m.tx, out[5] = m.ty;
}
// Whether `n` is the viewport its descendants' getCTM starts from.
static bool viewport_element(const os64_html_node_t *n)
{
    return svg_named(n, "svg") || svg_named(n, "symbol");
}
// What an element's own transform and viewport place it by: its style's
// transform, then its viewport's mapping when it makes one.
static Map placed_by(const svg_style_t *s)
{
    return s->viewport.active ? multiply(s->transform, s->viewport.content_transform) : s->transform;
}
// The translation by a use's x and y, taken back out of what places it:
// they place its instance, which getCTM does not count.
static svg_status_t use_unplaced(Adapter *a, uint64_t instance, Map *out)
{
    double x, y;
    svg_status_t status = geometry_value(a, instance, GARB_X, a->width, 0, &x);
    if (status == SVG_OK)
        status = geometry_value(a, instance, GARB_Y, a->height, 0, &y);
    if (status == SVG_OK)
        *out = (Map){1, 0, 0, 1, -x, -y};
    return status;
}
// `items[i]`'s getCTM and chain (yonder_svg_ctm_t) from the transforms the
// scene composed: getCTM its own placement and those of its ancestors up
// to the nearest viewport element, which counts its own alone, the root
// counting its viewBox mapping (the scene's viewport, the zoom divided
// out); the chain the scene's own composition down to it.
static svg_status_t item_ctm(Adapter *a, const svg_scene_item_t *items, size_t i, uint32_t zoom, double ctm[6],
                             double chain[6])
{
    const svg_scene_item_t *item = &items[i];
    Map unzoom = {1000.0 / zoom, 0, 0, 1000.0 / zoom, 0, 0};
    Map along = multiply(unzoom, multiply(item->user_to_viewport, item->style.viewport.active
                                                                     ? item->style.viewport.content_transform
                                                                     : identity));
    Map own = item->parent == SIZE_MAX ? along : placed_by(&item->style);
    for (size_t p = item->parent; item->parent != SIZE_MAX && p != SIZE_MAX; p = items[p].parent) {
        const svg_scene_item_t *up = &items[p];
        if (up->parent == SIZE_MAX) {
            own = multiply(multiply(unzoom, up->user_to_viewport), own);
            break;
        }
        own = multiply(placed_by(&up->style), own);
        if (viewport_element((const void *)(uintptr_t)up->source))
            break;
    }
    if (svg_named((const void *)(uintptr_t)item->source, "use")) {
        a->width = a->instances[item->instance].width;
        a->height = a->instances[item->instance].height;
        Map back;
        svg_status_t status = use_unplaced(a, item->instance, &back);
        if (status != SVG_OK)
            return status;
        own = multiply(own, back);
        along = multiply(along, back);
    }
    if (!finite_map(own) || !finite_map(along))
        return SVG_LIMIT;
    map_store(own, ctm);
    map_store(along, chain);
    return SVG_OK;
}
// The layout of `instance`'s text, if the scene laid it out.
static TextLayout *text_laid(Adapter *a, uint64_t instance)
{
    for (size_t i = 0; i < a->nlayouts; ++i)
        if (a->layouts[i].instance == instance)
            return &a->layouts[i];
    return NULL;
}
// The elements inside text element `e` that hold its characters, tspans
// and links, which are no items of the scene: each an entry made from its
// character data's segments, the union of their boxes and the sum of their
// lengths, and its characters, which follow one another in tree order
// (`base` is where the layout's are in the table), into `out` (NULL counts
// them). `*k` walks the layout's segments in the order text_collect made
// them; `box`, `length` and the range [*first, *first + *nchars) of the
// layout's characters gather `e`'s.
static size_t text_spans(const TextLayout *l, const os64_html_node_t *e, size_t *k, size_t base,
                         MeasureEntry *out, svg_bounds_t *box, double *length, size_t *first, size_t *nchars)
{
    size_t made = 0;
    for (const os64_html_node_t *n = e->first_child; n; n = n->next) {
        svg_bounds_t inner = {.empty = true};
        double inner_length = 0;
        size_t inner_first = 0, inner_chars = 0;
        if (n->kind == OS64_HTML_TEXT) {
            if (*k < l->nsegments && l->segments[*k].node == n) {
                inner = l->segments[*k].box;
                inner_length = l->segments[*k].length;
                inner_first = l->segments[*k].char0;
                inner_chars = l->segments[*k].nchars;
            }
            ++*k;
        } else if (text_container(n)) {
            size_t below = text_spans(l, n, k, base, out ? out + made : NULL, &inner, &inner_length, &inner_first,
                                      &inner_chars);
            made += below;
            if (out) {
                out[made] = (MeasureEntry){.node = n, .length = inner_length, .first = base + inner_first,
                                           .nchars = inner_chars};
                if (!inner.empty)
                    bounds_box(&inner, out[made].box);
            }
            ++made;
        } else {
            continue;
        }
        if (inner_chars && !*nchars)
            *first = inner_first;
        *nchars += inner_chars;
        *length += inner_length;
        if (!inner.empty)
            *box = box->empty ? inner
                              : (svg_bounds_t){false, fmin(box->min_x, inner.min_x), fmin(box->min_y, inner.min_y),
                                               fmax(box->max_x, inner.max_x), fmax(box->max_y, inner.max_y)};
    }
    return made;
}
static svg_status_t measure_build(yonder_svg_measures_t *m, MeasureScene *s, const os64_html_document_t *doc,
                                  const garb_cascade_t *cascade, const flow_box_t *box, uint32_t zoom,
                                  const os64_geometry_memory_t *scratch, const yonder_svg_text_t *text,
                                  bool (*cancelled)(void *), void *cctx)
{
    // A measure places no glyph, so it is given no glyph cache: it pins,
    // evicts and charges nothing there.
    yonder_svg_text_t fonts = text ? *text : (yonder_svg_text_t){0};
    fonts.glyphs = NULL;
    Adapter a = {.doc = doc,
                 .cascade = cascade,
                 .root = box->node,
                 .root_color = box->style->color ^ 0xff000000u,
                 .initial_color = 0xff000000u,
                 .memory = *scratch,
                 .measuring = true,
                 .cancel_context = cctx,
                 .cancelled = cancelled,
                 .text = text ? &fonts : NULL,
                 .root_style = box->style,
                 // The drawing's own: flow's sizes are the zoomed page's.
                 .root_font_px = box->style->font_size / (double)FLOW_UNITS_PER_PX * 1000 / zoom,
                 .root_spacing_px = box->style->letter_spacing / (double)FLOW_UNITS_PER_PX * 1000 / zoom};
    Map map;
    svg_status_t status = viewport(&a, box->content.w, box->content.h, zoom, &map);
    if (status == SVG_PENDING) {
        // A zero viewBox draws nothing, and a measure reads it as no
        // viewBox (Chrome's boxes and matrices): the viewport's own size
        // and no mapping.
        map = (Map){zoom / 1000.0, 0, 0, zoom / 1000.0, 0, 0};
        status = SVG_OK;
    }
    if (status != SVG_OK)
        return status;
    svg_context_t *c = NULL;
    svg_scene_t *scene = NULL;
    svg_options_t options = {.memory = *scratch, .cancel_context = cctx, .cancelled = cancelled,
                             .limits = svg_default_limits()};
    options.limits.scene_nodes = SVG_VISITS_MAX;
    status = svg_create(&options, &c);
    if (status != SVG_OK)
        return status;
    // No clip callback: a box is the geometry's, whatever clips it.
    svg_provider_t provider = {&a, acquire, release, node, style, shape, reference, NULL, glyphs};
    text_begin(&a);
    status = svg_scene_prepare(c, &provider, a.mode, &map, &scene);
    size_t count = 0, kept = 0;
    const svg_scene_item_t *items = status == SVG_OK ? svg_scene_items(scene, &count) : NULL;
    // Character data has no box of its own to read: its leaves are no rows.
    for (size_t i = 0; i < count; ++i)
        kept += !a.instances[items[i].instance].instanced && items[i].kind != SVG_NODE_GLYPHS;
    // The elements refused and left out of the scene have no item.
    for (size_t i = 1; status == SVG_OK && i < a.capacity; ++i)
        kept += a.instances[i].refused == MEASURE_REFUSED_OMITTED && !a.instances[i].instanced;
    // Nor have a text's tspans and links: their rows come from its layout,
    // and its characters follow the rows.
    size_t nchars = 0;
    for (size_t i = 0; status == SVG_OK && i < a.nlayouts; ++i) {
        TextLayout *l = &a.layouts[i];
        svg_bounds_t ignored = {.empty = true};
        double length = 0;
        size_t k = 0, first = 0, chars = 0;
        if (a.instances[l->instance].instanced)
            continue;
        kept += text_spans(l, a.instances[l->instance].source, &k, 0, NULL, &ignored, &length, &first, &chars);
        l->base = nchars;
        l->row = SIZE_MAX;
        nchars += l->nchars;
    }
    size_t bytes = kept * sizeof(MeasureEntry) + nchars * sizeof(TextChar);
    // Room for it, the least recently read tables going first.
    while (status == SVG_OK && bytes && m->bytes + bytes > YONDER_SVG_MEASURE_BYTES) {
        MeasureScene *oldest = NULL;
        for (size_t i = 0; i < YONDER_SVG_MEASURE_SCENES; ++i)
            if (m->scenes[i].root && &m->scenes[i] != s && (!oldest || m->scenes[i].read < oldest->read))
                oldest = &m->scenes[i];
        if (!oldest)
            status = SVG_LIMIT;
        else
            measure_drop(m, oldest);
    }
    void *storage = NULL;
    if (status == SVG_OK && bytes) {
        os64_geometry_status_t got = m->memory.alloc(m->memory.context, bytes, &storage);
        if (got != OS64_GEOMETRY_OK || !storage)
            status = got == OS64_GEOMETRY_LIMIT ? SVG_LIMIT : SVG_NO_MEMORY;
    }
    MeasureEntry *entries = storage;
    TextChar *chars = nchars && storage ? (TextChar *)(entries + kept) : NULL;
    size_t made = 0;
    for (size_t i = 0; i < count && status == SVG_OK; ++i) {
        if (a.instances[items[i].instance].instanced || items[i].kind == SVG_NODE_GLYPHS)
            continue;
        bool refused = a.instances[items[i].instance].refused != 0;
        entries[made] = (MeasureEntry){.node = (const void *)(uintptr_t)items[i].source, .refused = refused};
        if (!refused)
            status = item_box(&a, c, scene, i, &items[i], entries[made].box);
        if (!refused && status == SVG_OK)
            status = item_ctm(&a, items, i, zoom, entries[made].ctm, entries[made].chain);
        // A text's length and characters are its layout's; one left unlaid
        // (omitted, not displayed) has none.
        TextLayout *l = text_laid(&a, items[i].instance);
        if (l)
            l->row = made;
        if (l && !refused) {
            entries[made].length = l->length;
            entries[made].first = l->base;
            entries[made].nchars = l->nchars;
        }
        ++made;
    }
    for (size_t i = 1; status == SVG_OK && i < a.capacity; ++i)
        if (a.instances[i].refused == MEASURE_REFUSED_OMITTED && !a.instances[i].instanced)
            entries[made++] = (MeasureEntry){.node = a.instances[i].source, .refused = true};
    for (size_t i = 0; status == SVG_OK && i < a.nlayouts; ++i) {
        const TextLayout *l = &a.layouts[i];
        svg_bounds_t ignored = {.empty = true};
        double length = 0;
        size_t k = 0, first = 0, count = 0;
        if (a.instances[l->instance].instanced)
            continue;
        size_t spans = text_spans(l, a.instances[l->instance].source, &k, l->base, entries + made, &ignored,
                                  &length, &first, &count);
        // A tspan's and a link's transforms are not applied (Chrome's
        // rule): each answers its text's matrices.
        for (size_t j = made; l->row != SIZE_MAX && j < made + spans; ++j) {
            os64_memcpy(entries[j].ctm, entries[l->row].ctm, sizeof(entries[j].ctm));
            os64_memcpy(entries[j].chain, entries[l->row].chain, sizeof(entries[j].chain));
        }
        made += spans;
        if (l->nchars)
            os64_memcpy(chars + l->base, l->chars, l->nchars * sizeof(*chars));
    }
    if (status == SVG_OK) {
        sort_entries(entries, made);
        s->entries = entries;
        s->count = made;
        s->chars = chars;
        s->nchars = nchars;
        m->bytes += bytes;
    } else if (storage) {
        m->memory.free(m->memory.context, storage, bytes);
    }
    if (scene)
        svg_scene_release(c, scene);
    svg_destroy(c);
    text_end(&a);
    return status;
}
// The answer to `q` from an element's characters, `chars[0, count)`
// (yonder_svg_chars_t says what each ask answers), all of `*out` written.
static void chars_answer(const TextChar *chars, size_t count, const yonder_svg_chars_query_t *q,
                         yonder_svg_chars_t *out)
{
    *out = (yonder_svg_chars_t){.count = count, .at = -1};
    if ((q->ask == YONDER_SVG_CHAR || q->ask == YONDER_SVG_SUBSTRING) && q->index >= count) {
        out->none = true;
        return;
    }
    if (q->ask == YONDER_SVG_CHAR) {
        const TextChar *c = &chars[q->index];
        out->start[0] = c->x, out->start[1] = c->y;
        out->end[0] = c->x + c->advance, out->end[1] = c->y;
        out->extent[0] = fmin(c->x, c->x + c->advance), out->extent[1] = c->top;
        out->extent[2] = fabs(c->advance), out->extent[3] = c->height;
    } else if (q->ask == YONDER_SVG_SUBSTRING) {
        size_t end = q->index + (q->count < count - q->index ? q->count : count - q->index);
        for (size_t i = q->index; i < end; ++i)
            if (chars[i].lead || i == q->index)
                out->length += fmax(0, chars[i].advance);
    } else if (q->ask == YONDER_SVG_AT) {
        for (size_t i = 0; i < count; ++i) {
            const TextChar *c = &chars[i];
            double x0 = fmin(c->x, c->x + c->advance);
            if (q->x >= x0 && q->x < x0 + fabs(c->advance) && q->y >= c->top && q->y < c->top + c->height) {
                out->at = (ptrdiff_t)i;
                return;
            }
        }
    }
}
static const MeasureEntry *measure_find(const MeasureScene *s, const os64_html_node_t *n)
{
    size_t low = 0, high = s->count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (s->entries[mid].node == n)
            return &s->entries[mid];
        if ((uintptr_t)s->entries[mid].node < (uintptr_t)n)
            low = mid + 1;
        else
            high = mid;
    }
    return NULL;
}
// A text the drawn scene leaves out, laid out on its own with the drawing's
// pen (measure_build's), or a tspan or link inside one: `node`'s box and
// length, or with a query `q` its characters' answer. One the layout omits
// answers zeros, and no characters.
static svg_status_t local_text(const os64_html_document_t *doc, const garb_cascade_t *cascade,
                               const flow_tree_t *tree, const os64_html_node_t *node, uint32_t zoom,
                               const os64_geometry_memory_t *scratch, const yonder_svg_text_t *text,
                               bool (*cancelled)(void *), void *cctx, double box[4], double *length,
                               const yonder_svg_chars_query_t *q, yonder_svg_chars_t *chars)
{
    const os64_html_node_t *t = node;
    while (t && !svg_named(t, "text"))
        t = text_container(t) ? t->parent : NULL;
    if (!t || !text || !text->fonts || !text->text)
        return SVG_OK;
    Local l;
    uint64_t instance;
    svg_status_t status =
        local_chain(doc, cascade, tree, t, zoom, scratch, cancelled, cctx, LOCAL_SIZES_ALL, &l, &instance);
    yonder_svg_text_t fonts = *text;
    fonts.glyphs = NULL;
    Adapter *a = &l.a;
    const flow_box_t *rb = a->root && tree ? flow_box_for(tree, a->root) : NULL;
    a->measuring = true;
    a->text = &fonts;
    if (rb) {
        a->root_style = rb->style;
        a->root_font_px = rb->style->font_size / (double)FLOW_UNITS_PER_PX * 1000 / zoom;
        a->root_spacing_px = rb->style->letter_spacing / (double)FLOW_UNITS_PER_PX * 1000 / zoom;
    }
    bool omitted = false;
    if (status == SVG_OK) {
        text_begin(a);
        status = text_layout(a, instance, &omitted);
    }
    const TextLayout *laid = status == SVG_OK && !omitted ? text_laid(a, instance) : NULL;
    if (laid && node == t) {
        if (!laid->box.empty)
            bounds_box(&laid->box, box);
        if (length)
            *length = laid->length;
        if (q)
            chars_answer(laid->chars, laid->nchars, q, chars);
    } else if (laid) {
        // The tspans' rows, as measure_build makes them, and `node`'s.
        svg_bounds_t ignored = {.empty = true};
        double all = 0;
        size_t k = 0, first = 0, nchars = 0;
        size_t count = text_spans(laid, t, &k, 0, NULL, &ignored, &all, &first, &nchars);
        MeasureEntry *rows = NULL;
        if (count)
            status = text_alloc(scratch, count * sizeof(*rows), (void **)&rows);
        if (rows) {
            k = 0;
            all = 0;
            nchars = 0;
            text_spans(laid, t, &k, 0, rows, &ignored, &all, &first, &nchars);
            for (size_t i = 0; i < count; ++i)
                if (rows[i].node == node) {
                    os64_memcpy(box, rows[i].box, sizeof(rows[i].box));
                    if (length)
                        *length = rows[i].length;
                    if (q)
                        chars_answer(rows[i].nchars ? laid->chars + rows[i].first : NULL, rows[i].nchars, q,
                                     chars);
                }
            text_release(scratch, rows, count * sizeof(*rows));
        }
    }
    l.a.text = NULL;
    local_free(&l, scratch);
    return status;
}
// A path, shape or text the drawn scene leaves out is measured by its own
// geometry, and a text's characters (`q`) by its own layout, unless it or
// an element above it inside the root is display: none, which renders
// nothing.
static svg_status_t left_out(const os64_html_document_t *doc, const garb_cascade_t *cascade,
                             const flow_tree_t *tree, const os64_html_node_t *node, const os64_html_node_t *root,
                             uint32_t zoom, const os64_geometry_memory_t *scratch, const yonder_svg_text_t *text,
                             bool (*cancelled)(void *), void *cctx, double box[4], double *length,
                             const yonder_svg_chars_query_t *q, yonder_svg_chars_t *chars)
{
    bool texty = svg_named(node, "text") || text_container(node);
    // Characters are a text's alone.
    if ((node_kind(node) != SVG_NODE_PATH && !basic_shape(node) && !texty) || (q && !texty))
        return SVG_OK;
    for (const os64_html_node_t *n = node; n; n = n == root ? NULL : n->parent)
        if (keyword(winner(cascade, n, GARB_DISPLAY), "none"))
            return SVG_OK;
    if (texty)
        return local_text(doc, cascade, tree, node, zoom, scratch, text, cancelled, cctx, box, length, q,
                          chars);
    Local l;
    svg_status_t status = local_geometry(doc, cascade, tree, node, zoom, scratch, cancelled, cctx, &l);
    svg_bounds_t b = {.empty = true};
    if (status == SVG_OK)
        status = svg_path_bounds(l.ctx, l.path, &identity, &b);
    if (status == SVG_OK && !b.empty)
        bounds_box(&b, box);
    else if (status == SVG_OK && l.shaped)
        shape_box(&l.shape, box);
    local_free(&l, scratch);
    return status;
}
// Whether `n` places nothing it holds: a container whose transform Chrome
// leaves out of what it holds (a clipPath's transform counts, as it does
// in the drawing).
static bool unplacing(const os64_html_node_t *n)
{
    return svg_named(n, "mask") || svg_named(n, "marker") || svg_named(n, "pattern");
}
// Whether `n` holds what is drawn only where something else refers to it.
static bool hidden_container(const os64_html_node_t *n)
{
    return unplacing(n) || svg_named(n, "defs") || svg_named(n, "symbol") || svg_named(n, "clipPath");
}
// Whether Chrome lays out `n`, whose parent it lays out, when `n` is
// display: none: a g and a marker it lays out all the same (their
// contents stay to be referenced), and nothing else.
static bool laid_out_when_none(const os64_html_node_t *n)
{
    return svg_named(n, "g") || svg_named(n, "marker");
}
// getCTM and its chain for an element the drawn scene leaves out, composed
// down its chain (yonder_svg_ctm_t says what each state answers), from the
// root's viewBox mapping, with the drawing's placement of each element
// Chrome lays out (placement, its refusals with it): Chrome counts a
// transform or a viewBox only where it lays the element out, so one it
// does not (display: none, or under one not laid out) places nothing, but
// an svg, which is still placed by its x and y. A symbol not instanced makes
// no viewport, and starts its descendants' getCTM at identity. Refused
// where yonder cannot say what Chrome lays out: a child of a switch that is
// laid out (which child is the conditional attributes' choice), and what a
// foreignObject holds (CSS boxes).
// `stroke`, when asked, is the map a non-scaling stroke of `node` is drawn
// through: the chain without the transform of a container that is not drawn,
// which Chrome leaves out of it (hidden_container).
static svg_status_t local_ctm(const os64_html_document_t *doc, const garb_cascade_t *cascade,
                              const flow_tree_t *tree, const os64_html_node_t *node, uint32_t zoom,
                              const os64_geometry_memory_t *scratch, bool (*cancelled)(void *), void *cctx,
                              yonder_svg_ctm_t *out, Map *stroke)
{
    const os64_html_node_t *t = node;
    for (const os64_html_node_t *up = node; text_container(up); up = up->parent)
        if (svg_named(up->parent, "text")) {
            t = up->parent;
            break;
        }
    Local l;
    uint64_t last;
    svg_status_t status =
        local_chain(doc, cascade, tree, t, zoom, scratch, cancelled, cctx, LOCAL_SIZES_ROOT, &l, &last);
    Adapter *a = &l.a;
    a->measuring = true; // A measure's reading: paint and overflow are not read.
    Map base = identity, along = identity, own = identity, drawn = identity;
    bool below = false, laid = true;
    for (uint64_t i = 1; status == SVG_OK && i <= last; ++i) {
        const os64_html_node_t *n = a->instances[i].source;
        if (n == a->root) {
            below = true;
            base = along = own = drawn = l.root_map;
            continue;
        }
        if (!below)
            continue;
        const os64_html_node_t *up = a->instances[i - 1].source;
        if (svg_named(up, "foreignObject") || (laid && svg_named(up, "switch"))) {
            status = SVG_UNSUPPORTED;
            break;
        }
        a->width = a->instances[i].width = a->instances[i - 1].width;
        a->height = a->instances[i].height = a->instances[i - 1].height;
        Computed c = {0};
        if (laid) {
            status = compute(a, i, &c);
            if (status != SVG_OK)
                break;
            laid = c.s.display || laid_out_when_none(n);
        }
        Map placed = identity;
        if (!laid && svg_named(n, "svg")) {
            double x, y;
            status = geometry_value(a, i, GARB_X, a->width, 0, &x);
            if (status == SVG_OK)
                status = geometry_value(a, i, GARB_Y, a->height, 0, &y);
            if (status != SVG_OK)
                break;
            placed = (Map){1, 0, 0, 1, x, y};
        } else if (laid && !unplacing(n) && !svg_named(n, "symbol")) {
            svg_style_t s = c.s;
            svg_style_request_t r = {.source = (uintptr_t)n, .instance = i, .parent_instance = i - 1};
            status = placement(a, &r, false, &c, &s);
            Map back = identity;
            if (status == SVG_OK && i == last && svg_named(n, "use"))
                status = use_unplaced(a, i, &back);
            if (status != SVG_OK)
                break;
            placed = multiply(placed_by(&s), back);
        }
        own = multiply(base, placed);
        along = multiply(along, placed);
        if (!hidden_container(n) && !(svg_named(n, "g") && !c.s.display))
            drawn = multiply(drawn, placed);
        base = viewport_element(n) ? placed : own;
    }
    if (status == SVG_OK && (!finite_map(own) || !finite_map(along) || !finite_map(drawn)))
        status = SVG_LIMIT;
    if (status == SVG_OK && stroke)
        *stroke = drawn;
    if (status == SVG_OK && below) {
        map_store(own, out->ctm);
        map_store(along, out->chain);
    } else if (status == SVG_OK) {
        out->root = NULL;
    }
    local_free(&l, scratch);
    return status;
}
// A measuring read: `node`'s box and length, or with a query `q` its
// characters' answer, or with `ctm` its matrices, from its root's table,
// made first when it has none.
static svg_status_t measure_read(yonder_svg_measures_t *m, const os64_html_document_t *doc,
                                 const garb_cascade_t *cascade, const flow_tree_t *tree, uint64_t generation,
                                 uint32_t zoom, const os64_html_node_t *node, const os64_geometry_memory_t *scratch,
                                 const yonder_svg_text_t *text, bool (*cancelled)(void *), void *cctx,
                                 double box[4], double *length, const yonder_svg_chars_query_t *q,
                                 yonder_svg_chars_t *chars, yonder_svg_ctm_t *ctm)
{
    if (!m || !doc || !cascade || !node || !scratch || !scratch->alloc || !scratch->free || !zoom ||
        !os64_html_owns_node(doc, node))
        return SVG_BAD_ARGUMENT;
    // An svg the painter does not draw has nothing to measure.
    if (garb_cascade_env(cascade).modern_off || node->kind != OS64_HTML_ELEMENT || node->ns != OS64_HTML_NS_SVG)
        return SVG_OK;
    if (garb_cascade_incomplete(cascade))
        return SVG_LIMIT;
    const os64_html_node_t *root = node;
    while (!flow_svg_root(root)) {
        const os64_html_node_t *up = root->parent;
        if (!up || up->kind != OS64_HTML_ELEMENT || up->ns != OS64_HTML_NS_SVG)
            return SVG_OK; // Under no svg root: not rendered.
        root = up;
    }
    const flow_box_t *rb = tree ? flow_box_for(tree, root) : NULL;
    if (!rb)
        return SVG_OK; // A root with no box draws nothing.
    uint64_t version = os64_html_version(doc);
    MeasureScene *s = NULL, *free_slot = NULL, *oldest = NULL;
    for (size_t i = 0; i < YONDER_SVG_MEASURE_SCENES; ++i) {
        MeasureScene *t = &m->scenes[i];
        if (t->root && (!generation || t->version != version || t->generation != generation || t->zoom != zoom ||
                        t->tree != tree ||
                        (t->root == root && (t->width != rb->content.w || t->height != rb->content.h))))
            measure_drop(m, t); // Stale.
        if (t->root == root)
            s = t;
        else if (!t->root && !free_slot)
            free_slot = t;
        else if (t->root && (!oldest || t->read < oldest->read))
            oldest = t;
    }
    m->active = true;
    svg_status_t status = SVG_OK;
    if (!s) {
        s = free_slot;
        if (!s) {
            measure_drop(m, oldest);
            s = oldest;
        }
        status = measure_build(m, s, doc, cascade, rb, zoom, scratch, text, cancelled, cctx);
        m->made += status == SVG_OK;
        if (status == SVG_OK)
            *s = (MeasureScene){root, tree, version, generation, 0, zoom, rb->content.w, rb->content.h,
                                s->entries, s->count, s->chars, s->nchars};
    }
    if (status == SVG_OK) {
        s->read = ++m->clock;
        const MeasureEntry *e = measure_find(s, node);
        // A container under a refused element is out of the scene with it,
        // and its box depends on what it holds: it refuses too.
        for (const os64_html_node_t *up = node->parent;
             !e && up && node_kind(node) != SVG_NODE_PATH && !basic_shape(node); up = up == root ? NULL : up->parent) {
            const MeasureEntry *held = measure_find(s, up);
            if (held && held->refused) {
                e = held;
                break;
            }
        }
        m->reads += e != NULL;
        if (e && e->refused)
            status = SVG_UNSUPPORTED;
        else if (e) {
            os64_memcpy(box, e->box, sizeof(e->box));
            if (length)
                *length = e->length;
            if (q)
                chars_answer(e->nchars ? s->chars + e->first : NULL, e->nchars, q, chars);
            if (ctm) {
                os64_memcpy(ctm->ctm, e->ctm, sizeof(e->ctm));
                os64_memcpy(ctm->chain, e->chain, sizeof(e->chain));
                ctm->root = root;
            }
        } else if (ctm) {
            ctm->root = root;
            status = local_ctm(doc, cascade, tree, node, zoom, scratch, cancelled, cctx, ctm, NULL);
        } else {
            status = left_out(doc, cascade, tree, node, root, zoom, scratch, text, cancelled, cctx, box, length,
                              q, chars);
        }
        if (!generation)
            measure_drop(m, s); // A tree with no generation keys nothing.
    }
    m->active = false;
    return status;
}
svg_status_t yonder_svg_bbox(yonder_svg_measures_t *m, const os64_html_document_t *doc,
                             const garb_cascade_t *cascade, const flow_tree_t *tree, uint64_t generation,
                             uint32_t zoom, const os64_html_node_t *node, const os64_geometry_memory_t *scratch,
                             const yonder_svg_text_t *text, bool (*cancelled)(void *), void *cctx, double box[4],
                             double *length)
{
    box[0] = box[1] = box[2] = box[3] = 0;
    if (length)
        *length = 0;
    return measure_read(m, doc, cascade, tree, generation, zoom, node, scratch, text, cancelled, cctx, box, length,
                        NULL, NULL, NULL);
}
svg_status_t yonder_svg_chars(yonder_svg_measures_t *m, const os64_html_document_t *doc,
                              const garb_cascade_t *cascade, const flow_tree_t *tree, uint64_t generation,
                              uint32_t zoom, const os64_html_node_t *node, const os64_geometry_memory_t *scratch,
                              const yonder_svg_text_t *text, bool (*cancelled)(void *), void *cctx,
                              const yonder_svg_chars_query_t *q, yonder_svg_chars_t *out)
{
    if (out)
        *out = (yonder_svg_chars_t){.at = -1};
    if (!q || !out)
        return SVG_BAD_ARGUMENT;
    // An element whose read finds no characters answers as one with none.
    chars_answer(NULL, 0, q, out);
    double box[4] = {0, 0, 0, 0};
    return measure_read(m, doc, cascade, tree, generation, zoom, node, scratch, text, cancelled, cctx, box, NULL, q,
                        out, NULL);
}
svg_status_t yonder_svg_ctm(yonder_svg_measures_t *m, const os64_html_document_t *doc,
                            const garb_cascade_t *cascade, const flow_tree_t *tree, uint64_t generation,
                            uint32_t zoom, const os64_html_node_t *node, const os64_geometry_memory_t *scratch,
                            const yonder_svg_text_t *text, bool (*cancelled)(void *), void *cctx,
                            yonder_svg_ctm_t *out)
{
    if (!out)
        return SVG_BAD_ARGUMENT;
    *out = (yonder_svg_ctm_t){{1, 0, 0, 1, 0, 0}, {1, 0, 0, 1, 0, 0}, NULL};
    double box[4] = {0, 0, 0, 0};
    return measure_read(m, doc, cascade, tree, generation, zoom, node, scratch, text, cancelled, cctx, box, NULL,
                        NULL, NULL, out);
}
static bool shape_same(const svg_shape_t *a, const svg_shape_t *b)
{
    return a->kind == b->kind && a->x == b->x && a->y == b->y && a->width == b->width && a->height == b->height &&
           a->rx == b->rx && a->ry == b->ry && a->x2 == b->x2 && a->y2 == b->y2 && a->flat == b->flat;
}
static bool stroke_same(const StrokeValues *a, const StrokeValues *b)
{
    bool same = a->map.a == b->map.a && a->map.b == b->map.b && a->map.c == b->map.c && a->map.d == b->map.d &&
                a->map.tx == b->map.tx && a->map.ty == b->map.ty && a->stroke.width == b->stroke.width &&
                a->stroke.miter_limit == b->stroke.miter_limit && a->stroke.cap == b->stroke.cap &&
                a->stroke.join == b->stroke.join && a->offset == b->offset && a->dashes == b->dashes &&
                a->path_length == b->path_length;
    for (size_t i = 0; same && i < a->dashes; ++i)
        same = a->dash[i] == b->dash[i];
    return same;
}
// `node`'s path into m->kept, there already when it is the one kept.
// `shape` is a basic shape's resolved values, NULL for a path.
static svg_status_t kept_path(yonder_svg_measures_t *m, const os64_html_node_t *node, const svg_shape_t *shape)
{
    KeptGeometry *k = &m->kept;
    svg_string_t text = shape ? shape->points : (svg_string_t){attr(node, "d"), 0};
    svg_options_t options = {.memory = {m, kept_allocate, kept_release},
                             .limits = svg_default_limits(),
                             .cancel_context = m,
                             .cancelled = kept_cancelled};
    options.limits.work = YONDER_SVG_KEPT_WORK;
    while (!shape && text.size <= options.limits.input_bytes && text.data[text.size])
        ++text.size;
    if (k->context && k->shaped == (shape != NULL) && k->size == text.size &&
        (!shape || shape_same(&k->shape, shape)) && (!text.size || !os64_memcmp(k->text, text.data, text.size)))
        return SVG_OK;
    kept_drop(m);
    if (text.size > options.limits.input_bytes)
        return SVG_LIMIT;
    svg_status_t status = svg_create(&options, &k->context);
    void *copy = NULL;
    if (status == SVG_OK && text.size) {
        os64_geometry_status_t got = kept_allocate(m, text.size, &copy);
        if (got != OS64_GEOMETRY_OK || !copy)
            return got == OS64_GEOMETRY_LIMIT ? SVG_LIMIT : SVG_NO_MEMORY;
        os64_memcpy(copy, text.data, text.size);
        k->text = copy;
        k->size = text.size;
    }
    svg_parse_result_t parsed;
    if (status == SVG_OK)
        status = shape ? svg_path_from_shape(k->context, shape, &k->path, &parsed)
                       : svg_path_parse(k->context, text, &k->path, &parsed);
    if (status == SVG_MALFORMED && k->path)
        status = SVG_OK; // What came before the error is the path.
    if (status != SVG_OK)
        return status;
    ++m->paths;
    k->shaped = shape != NULL;
    if (shape)
        k->shape = *shape;
    return SVG_OK;
}
// What `node`'s stroke is made from, into `out`, from its chain in `l` (its
// instance `last`), the map and pathLength left for the caller.
static svg_status_t stroke_values(Local *l, uint64_t last, bool *unscaled, StrokeValues *out)
{
    Adapter *a = &l->a;
    Computed c;
    a->measuring = a->stroking = true;
    svg_status_t status = compute(a, last, &c);
    a->measuring = a->stroking = false;
    svg_dash_t dash = {0};
    if (status == SVG_OK)
        status = dash_pattern(a, &c, &dash);
    if (status != SVG_OK)
        return status;
    *unscaled = c.unscaled_stroke;
    *out = (StrokeValues){.map = identity, .stroke = c.s.stroke_style, .offset = dash.offset, .dashes = dash.count};
    for (size_t i = 0; i < dash.count; ++i)
        out->dash[i] = dash.values[i];
    return SVG_OK;
}
// Whether Chrome lays the element at the end of `l`'s chain out: under an
// outermost svg with a box, with no svg above it, nor itself, display: none.
static bool stroke_laid_out(const Local *l, uint64_t last, const flow_tree_t *tree)
{
    const Adapter *a = &l->a;
    if (!a->root || !tree || !flow_box_for(tree, a->root) || garb_cascade_env(a->cascade).modern_off)
        return false;
    for (uint64_t i = 1; i <= last; ++i) {
        const os64_html_node_t *n = a->instances[i].source;
        if ((i == last || svg_named(n, "svg")) && keyword(winner(a->cascade, n, GARB_DISPLAY), "none"))
            return false;
    }
    return true;
}
static svg_status_t kept_answer(yonder_svg_measures_t *m, const os64_html_node_t *node, StrokeValues *s,
                                const os64_geometry_backend_t *backend, const yonder_svg_geometry_query_t *q,
                                yonder_svg_geometry_t *out)
{
    KeptGeometry *k = &m->kept;
    svg_status_t status = SVG_OK;
    if (!s) {
        if (!k->measure)
            status = svg_measure_create(k->context, k->path, &k->measure);
        if (status != SVG_OK)
            return status;
        os64_geometry_point_t p = {0, 0};
        if (q->ask == YONDER_SVG_POINT_AT)
            status = svg_measure_point(k->context, k->measure, q->x, &out->empty, &p);
        *out = (yonder_svg_geometry_t){svg_measure_length(k->measure), {p.x, p.y}, out->empty, false};
        return status;
    }
    if (s->dashes && !dash_path_length(node, &s->path_length))
        s->dashes = 0;
    if (!s->dashes)
        s->offset = 0;
    if (k->outline && !stroke_same(&k->stroke, s)) {
        svg_geometry_release(k->context, k->outline);
        k->outline = NULL;
    }
    if (!k->outline) {
        svg_stroke_options_t o = {.geometry = backend,
                                  .map = s->map,
                                  .stroke = s->stroke,
                                  .dash = {s->dash, s->dashes, s->offset, s->path_length},
                                  .max_geometry_work = OS64_GEOMETRY_WORK_DEFAULT};
        status = svg_stroke_outline(k->context, k->path, &o, &k->outline);
        if (status != SVG_OK)
            return status;
        k->stroke = *s;
        ++m->outlines;
    }
    os64_geometry_point_t p = {s->map.a * q->x + s->map.c * q->y + s->map.tx,
                               s->map.b * q->x + s->map.d * q->y + s->map.ty};
    return svg_geometry_contains(k->context, k->outline, p, &out->inside);
}
svg_status_t yonder_svg_geometry(yonder_svg_measures_t *m, const os64_html_document_t *doc,
                                 const garb_cascade_t *cascade, const flow_tree_t *tree, uint32_t zoom,
                                 const os64_html_node_t *node, const os64_geometry_memory_t *scratch,
                                 const os64_geometry_backend_t *backend, bool (*cancelled)(void *), void *cctx,
                                 const yonder_svg_geometry_query_t *q, yonder_svg_geometry_t *out)
{
    if (out)
        *out = (yonder_svg_geometry_t){0};
    if (!m || !doc || !node || !q || !out || !os64_html_owns_node(doc, node) || node->kind != OS64_HTML_ELEMENT ||
        (node_kind(node) != SVG_NODE_PATH && !basic_shape(node)))
        return SVG_BAD_ARGUMENT;
    bool path = node_kind(node) == SVG_NODE_PATH, stroke = q->ask == YONDER_SVG_IN_STROKE, unscaled = false;
    svg_shape_t shape;
    StrokeValues values;
    svg_status_t status = SVG_OK;
    if (!path || stroke) {
        if (!cascade || !zoom || !scratch || !scratch->alloc || !scratch->free || (stroke && !backend))
            return SVG_BAD_ARGUMENT;
        Local l;
        uint64_t last;
        status = local_chain(doc, cascade, tree, node, zoom, scratch, cancelled, cctx, LOCAL_SIZES_ALL, &l, &last);
        bool outside = status == SVG_OK && stroke && !stroke_laid_out(&l, last, tree);
        if (status == SVG_OK && !outside && !path) {
            svg_style_request_t request = {.source = (uintptr_t)node, .instance = last};
            status = shape_of(&l.a, &request, &shape);
            shape.flat = true;
        }
        if (status == SVG_OK && !outside && stroke)
            status = stroke_values(&l, last, &unscaled, &values);
        local_free(&l, scratch);
        if (outside)
            return SVG_OK;
    }
    if (status == SVG_OK && unscaled) {
        yonder_svg_ctm_t ignored;
        status = local_ctm(doc, cascade, tree, node, zoom, scratch, cancelled, cctx, &ignored, &values.map);
    }
    if (status != SVG_OK)
        return status;
    m->active = true;
    m->cancelled = cancelled;
    m->cancel_context = cctx;
    m->polls = 0;
    status = kept_path(m, node, path ? NULL : &shape);
    if (status == SVG_OK)
        status = kept_answer(m, node, stroke ? &values : NULL, backend, q, out);
    if (status != SVG_OK) {
        kept_drop(m);
        *out = (yonder_svg_geometry_t){0};
    }
    m->cancelled = NULL;
    m->cancel_context = NULL;
    m->active = false;
    return status;
}
