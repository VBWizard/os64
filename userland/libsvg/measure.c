#include "internal.h"

/* A path's length, and the point a distance along it.
 *
 * The numbers are the ones a page gets from Chrome, so there are two rules
 * for a curve, by its kind (tools/svg_captures/svg_curve_headless159.txt
 * holds the lengths and points both were matched to):
 *
 * - A CIRCLE, AN ELLIPSE AND A ROUNDED CORNER are quarter conics, a rational
 *   quadratic of weight 1/sqrt(2). Each is halved at its parameter's midpoint
 *   until the curve's midpoint is within 0.5 of its chord's, the larger of
 *   the two axes' distances counting, and the chords are summed. That is
 *   coarse on purpose: a circle of radius 10 measures 62.427, not 20 pi, and
 *   the same circle under a scale measures the same.
 * - EVERY OTHER CURVE, an arc command among them, is measured close to its
 *   true length: an arc as cubics of at most a quarter turn each, and each
 *   Bezier by Gauss-Legendre quadrature over pieces halved until they agree.
 *
 * A measure keeps the segments and the length summed through the end of each
 * piece, so a point costs one search and one piece's work, not the path's. */
#define PI 3.14159265358979323846264338327950288
#define CONIC_WEIGHT 0.70710678118654752440
#define CONIC_DISTANCE 0.5
/* A conic halved this often is within a float's resolution of its limit, so
 * nothing is refused for being larger. */
#define CONIC_DEPTH 12
#define CURVE_DEPTH 16
/* The disagreement a Bezier piece may have with its two halves, as a part of
 * the curve's control polygon. */
#define CURVE_AGREEMENT 1e-8
#define PARAMETER_STEPS 48

typedef struct {
    Point p[4];
    unsigned char degree; /* 1 to 3; a conic is of degree 2. */
    bool conic;
} Segment;
typedef struct {
    double t0, t1, end; /* The length from the path's start to t1. */
    size_t segment;
} Piece;
struct svg_measure {
    Context *owner;
    Segment *segments;
    Piece *pieces;
    size_t segment_count, segment_capacity, piece_count, piece_capacity;
    double length;
    Point first, last;
    bool empty; /* No command at all: not even a place to stand. */
};

static Point segment_at(const Segment *s, double t)
{
    double u = 1 - t;
    Point a = s->p[0], b = s->p[1], c = s->p[2], d = s->p[3];
    if (s->degree == 1)
        return (Point){u * a.x + t * b.x, u * a.y + t * b.y};
    if (s->degree == 3) {
        double w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
        return (Point){w0 * a.x + w1 * b.x + w2 * c.x + w3 * d.x,
                       w0 * a.y + w1 * b.y + w2 * c.y + w3 * d.y};
    }
    double w0 = u * u, w1 = 2 * u * t * (s->conic ? CONIC_WEIGHT : 1), w2 = t * t;
    double sum = w0 + w1 + w2;
    return (Point){(w0 * a.x + w1 * b.x + w2 * c.x) / sum, (w0 * a.y + w1 * b.y + w2 * c.y) / sum};
}
/* A sum past a double's range is a length without end, never a NaN: a point
 * asked of such a path is then found at its beginning. */
static double distance(double x, double y)
{
    double d = hypot(x, y);
    return isnan(d) ? INFINITY : d;
}
static double speed(const Segment *s, double t)
{
    double u = 1 - t, x, y;
    const Point *p = s->p;
    if (s->degree == 2) {
        x = 2 * (u * (p[1].x - p[0].x) + t * (p[2].x - p[1].x));
        y = 2 * (u * (p[1].y - p[0].y) + t * (p[2].y - p[1].y));
    } else {
        double a = 3 * u * u, b = 6 * u * t, c = 3 * t * t;
        x = a * (p[1].x - p[0].x) + b * (p[2].x - p[1].x) + c * (p[3].x - p[2].x);
        y = a * (p[1].y - p[0].y) + b * (p[2].y - p[1].y) + c * (p[3].y - p[2].y);
    }
    return distance(x, y);
}
/* A Bezier's length between two parameters, by eight-point Gauss-Legendre. */
static double quadrature(const Segment *s, double t0, double t1)
{
    static const double node[] = {0.1834346424956498, 0.5255324099163290, 0.7966664774136267,
                                  0.9602898564975363};
    static const double weight[] = {0.3626837833783620, 0.3137066458778873, 0.2223810344533745,
                                    0.1012285362903763};
    double middle = (t0 + t1) / 2, half = (t1 - t0) / 2, sum = 0;
    for (unsigned i = 0; i < 4; ++i)
        sum += weight[i] * (speed(s, middle - half * node[i]) + speed(s, middle + half * node[i]));
    return sum * half;
}
static bool add_piece(Context *c, svg_measure_t *m, double t0, double t1, double length)
{
    if (!svg_spend(c, 1))
        return false;
    m->pieces = svg_grow(c, m->pieces, &m->piece_capacity, m->piece_count, sizeof(*m->pieces),
                         SIZE_MAX / sizeof(*m->pieces));
    if (c->why != SVG_OK)
        return false;
    m->length += length;
    m->pieces[m->piece_count++] = (Piece){t0, t1, m->length, m->segment_count - 1};
    return true;
}
static bool conic_pieces(Context *c, svg_measure_t *m, const Segment *s, double t0, Point a,
                         double t1, Point b, unsigned depth)
{
    double middle = (t0 + t1) / 2;
    Point p = segment_at(s, middle);
    if (!svg_spend(c, 1))
        return false;
    if (depth < CONIC_DEPTH && fmax(fabs(p.x - (a.x / 2 + b.x / 2)),
                                    fabs(p.y - (a.y / 2 + b.y / 2))) > CONIC_DISTANCE)
        return conic_pieces(c, m, s, t0, a, middle, p, depth + 1) &&
               conic_pieces(c, m, s, middle, p, t1, b, depth + 1);
    return add_piece(c, m, t0, t1, distance(b.x - a.x, b.y - a.y));
}
static bool curve_pieces(Context *c, svg_measure_t *m, const Segment *s, double t0, double t1,
                         double whole, double allowed, unsigned depth)
{
    double middle = (t0 + t1) / 2;
    if (!svg_spend(c, 16))
        return false;
    double left = quadrature(s, t0, middle), right = quadrature(s, middle, t1);
    if (depth < CURVE_DEPTH && fabs(left + right - whole) > allowed)
        return curve_pieces(c, m, s, t0, middle, left, allowed, depth + 1) &&
               curve_pieces(c, m, s, middle, t1, right, allowed, depth + 1);
    return add_piece(c, m, t0, t1, left + right);
}
static bool add_segment(Context *c, svg_measure_t *m, Segment segment)
{
    m->segments = svg_grow(c, m->segments, &m->segment_capacity, m->segment_count,
                           sizeof(*m->segments), SIZE_MAX / sizeof(*m->segments));
    if (c->why != SVG_OK)
        return false;
    m->segments[m->segment_count++] = segment;
    const Segment *s = &segment;
    m->last = s->p[s->degree];
    if (s->degree == 1)
        return add_piece(c, m, 0, 1, distance(s->p[1].x - s->p[0].x, s->p[1].y - s->p[0].y));
    if (s->conic)
        return conic_pieces(c, m, s, 0, s->p[0], 1, s->p[2], 0);
    double polygon = 0;
    for (unsigned i = 0; i < s->degree; ++i)
        polygon += distance(s->p[i + 1].x - s->p[i].x, s->p[i + 1].y - s->p[i].y);
    return svg_spend(c, 8) &&
           curve_pieces(c, m, s, 0, 1, quadrature(s, 0, 1), polygon * CURVE_AGREEMENT, 0);
}
/* An endpoint arc as cubics of at most a quarter turn, their arms the
 * published 4/3 tan(angle/4) of the radius. A quarter that rounding made a
 * hair longer stays one cubic. */
static bool add_arc(Context *c, svg_measure_t *m, Point from, const svg_command_t *cmd)
{
    SvgArc arc;
    if (!svg_arc_center(c, from, cmd, &arc))
        return false;
    unsigned count = (unsigned)ceil(fabs(arc.sweep) / (PI / 2 + 0.001));
    if (!count)
        count = 1;
    double step = arc.sweep / count, arm = 4.0 / 3.0 * tan(step / 4);
    for (unsigned i = 0; i < count; ++i) {
        double t0 = arc.angle + step * i, t1 = t0 + step;
        double c0 = cos(t0), s0 = sin(t0), c1 = cos(t1), s1 = sin(t1);
        Point end = i + 1 == count ? cmd->p[0]
                                   : (Point){arc.center.x + arc.u.x * c1 + arc.v.x * s1,
                                             arc.center.y + arc.u.y * c1 + arc.v.y * s1};
        double ax = c0 - arm * s0, ay = s0 + arm * c0, bx = c1 + arm * s1, by = s1 - arm * c1;
        Segment s = {.p = {from,
                           {arc.center.x + arc.u.x * ax + arc.v.x * ay,
                            arc.center.y + arc.u.y * ax + arc.v.y * ay},
                           {arc.center.x + arc.u.x * bx + arc.v.x * by,
                            arc.center.y + arc.u.y * bx + arc.v.y * by},
                           end},
                     .degree = 3};
        if (!add_segment(c, m, s))
            return false;
        from = end;
    }
    return true;
}
static void walk(Context *c, svg_measure_t *m, const svg_path_t *path)
{
    Point current = {0}, start = {0};
    bool moved = false;
    for (size_t i = 0; i < path->count && svg_spend(c, 1); ++i) {
        const svg_command_t *cmd = &path->commands[i];
        if (cmd->verb == SVG_MOVE) {
            current = start = cmd->p[0];
            if (!moved)
                m->first = m->last = start;
            moved = true;
            continue;
        }
        Segment s = {.p = {current}, .degree = 1};
        switch (cmd->verb) {
        case SVG_CLOSE:
            s.p[1] = start;
            break;
        case SVG_CUBIC:
            s.degree = 3;
            s.p[1] = cmd->p[0];
            s.p[2] = cmd->p[1];
            s.p[3] = cmd->p[2];
            break;
        case SVG_QUADRATIC:
            s.degree = 2;
            s.p[1] = cmd->p[0];
            s.p[2] = cmd->p[1];
            break;
        case SVG_ARC:
            if (path->quarters) {
                s.degree = 2;
                s.conic = true;
                s.p[1] = cmd->p[1];
                s.p[2] = cmd->p[0];
                break;
            }
            /* The grammar's own rules: an arc to where it began is left out,
             * and one without a radius is a line. */
            if (cmd->p[0].x == current.x && cmd->p[0].y == current.y)
                continue;
            if (cmd->rx && cmd->ry) {
                if (!add_arc(c, m, current, cmd))
                    return;
                current = cmd->p[0];
                continue;
            }
            s.p[1] = cmd->p[0];
            break;
        default:
            s.p[1] = cmd->p[0];
        }
        if (!add_segment(c, m, s))
            return;
        current = s.p[s.degree];
    }
}
static void free_measure(Context *c, svg_measure_t *m)
{
    svg_free(c, m->segments);
    svg_free(c, m->pieces);
    svg_free(c, m);
    --c->stats.measures;
}
Status svg_measure_create(Context *c, const svg_path_t *path, svg_measure_t **out)
{
    if (!out)
        return SVG_BAD_ARGUMENT;
    *out = NULL;
    if (!c || !path || path->owner != c)
        return SVG_BAD_ARGUMENT;
    Status status = svg_enter(c);
    if (status != SVG_OK)
        return status;
    svg_measure_t *m = svg_alloc(c, sizeof(*m));
    if (!m)
        return svg_leave(c, c->why);
    ++c->stats.measures;
    *m = (svg_measure_t){.owner = c, .empty = !path->count};
    if (path->count) {
        /* A path of lines fits these exactly; curves may grow the pieces. */
        m->segments = svg_alloc(c, path->count * sizeof(*m->segments));
        m->segment_capacity = m->segments ? path->count : 0;
        if (m->segments)
            m->pieces = svg_alloc(c, path->count * sizeof(*m->pieces));
        m->piece_capacity = m->pieces ? path->count : 0;
        if (c->why == SVG_OK)
            walk(c, m, path);
    }
    if (c->why == SVG_OK)
        *out = m;
    else
        free_measure(c, m);
    return svg_leave(c, c->why);
}
Status svg_measure_release(Context *c, svg_measure_t *m)
{
    if (!c || !m || m->owner != c)
        return SVG_BAD_ARGUMENT;
    if (c->busy)
        return SVG_BUSY;
    c->busy = true;
    free_measure(c, m);
    return svg_leave(c, SVG_OK);
}
double svg_measure_length(const svg_measure_t *m)
{
    return m ? m->length : 0;
}
Status svg_measure_point(Context *c, const svg_measure_t *m, double along, bool *empty, Point *out)
{
    if (!c || !m || m->owner != c || !empty || !out || isnan(along))
        return SVG_BAD_ARGUMENT;
    *out = m->first;
    *empty = m->empty;
    if (m->empty || along <= 0)
        return SVG_OK;
    Status status = svg_enter(c);
    if (status != SVG_OK)
        return status;
    /* The first piece whose end is at or past the distance: at the join of
     * two subpaths the point is the end of the one before. */
    size_t low = 0, high = m->piece_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (m->pieces[middle].end < along)
            low = middle + 1;
        else
            high = middle;
    }
    if (low == m->piece_count) {
        *out = m->last;
        return svg_leave(c, SVG_OK);
    }
    const Piece *piece = &m->pieces[low];
    const Segment *s = &m->segments[piece->segment];
    double begin = low ? m->pieces[low - 1].end : 0;
    double t = piece->t1;
    if (along < piece->end && (s->degree == 1 || s->conic)) {
        t = piece->t0 + (piece->t1 - piece->t0) * ((along - begin) / (piece->end - begin));
    } else if (along < piece->end) {
        double t0 = piece->t0;
        for (unsigned i = 0; i < PARAMETER_STEPS; ++i) {
            double middle = (t0 + t) / 2, half = quadrature(s, t0, middle);
            if (!svg_spend(c, 8))
                return svg_leave(c, c->why);
            if (begin + half < along) {
                begin += half;
                t0 = middle;
            } else {
                t = middle;
            }
        }
    }
    *out = segment_at(s, t);
    if (!svg_point_valid(*out))
        c->why = SVG_LIMIT;
    return svg_leave(c, c->why);
}

/* The stroked outline of a path: what the painter fills, as contours.
 *
 * It is worked out at 1024 to 2048 units across, on an engine whose grid is
 * 1/256 of one. A dash may begin and end DASH_ERROR from its place, which is
 * a sixteenth of what a dash cut to the grid would cost on a curve. A
 * contour that stays within DOT_REACH, four steps of the grid, is a dot. */
#define DASH_ERROR 0.25
#define DOT_REACH (1.0 / 64)
static Point mapped(const Map *m, Point p)
{
    return (Point){m->a * p.x + m->c * p.y + m->tx, m->b * p.x + m->d * p.y + m->ty};
}
/* How far the mapped path reaches from its first point: every control point,
 * and the box of each arc's whole ellipse. */
static double reach(Context *c, const svg_path_t *path, const Map *map)
{
    Point origin = mapped(map, path->commands[0].p[0]), current = {0}, start = {0};
    double far = 0;
    for (size_t i = 0; i < path->count && svg_spend(c, 1); ++i) {
        const svg_command_t *cmd = &path->commands[i];
        if (cmd->verb == SVG_CLOSE) {
            current = start;
            continue;
        }
        unsigned count = cmd->verb == SVG_CUBIC ? 3 : cmd->verb == SVG_QUADRATIC ? 2 : 1;
        for (unsigned j = 0; j < count; ++j) {
            Point p = mapped(map, cmd->p[j]);
            far = fmax(far, fmax(fabs(p.x - origin.x), fabs(p.y - origin.y)));
        }
        Point end = cmd->p[count - 1];
        SvgArc arc;
        if (cmd->verb == SVG_ARC && cmd->rx && cmd->ry && (end.x != current.x || end.y != current.y)) {
            if (!svg_arc_center(c, current, cmd, &arc))
                break;
            Point p = mapped(map, arc.center);
            double wide = hypot(map->a * arc.u.x + map->c * arc.u.y, map->a * arc.v.x + map->c * arc.v.y);
            double high = hypot(map->b * arc.u.x + map->d * arc.u.y, map->b * arc.v.x + map->d * arc.v.y);
            far = fmax(far, fmax(fabs(p.x - origin.x) + wide, fabs(p.y - origin.y) + high));
        }
        current = end;
        if (cmd->verb == SVG_MOVE)
            start = end;
    }
    return far;
}
static svg_geometry_t *read_outline(Context *c, const os64_geometry_backend_t *backend,
                                    os64_geometry_context_t *engine,
                                    const os64_geometry_outline_t *outline)
{
    size_t count = 0;
    c->why = svg_engine_status(c, backend->outline_commands(engine, outline, NULL, 0, &count));
    svg_geometry_t *g = c->why == SVG_OK ? svg_new_geometry(c) : NULL;
    if (!g || !count)
        return g;
    if (count <= SIZE_MAX / sizeof(*g->commands))
        g->commands = svg_alloc(c, count * sizeof(*g->commands));
    else
        c->why = SVG_LIMIT;
    if (g->commands) {
        g->count = g->capacity = count;
        c->why = svg_engine_status(
            c, backend->outline_commands(engine, outline, g->commands, count, &count));
    }
    if (c->why == SVG_OK)
        return g;
    svg_free_geometry(c, g);
    return NULL;
}
static void stroke_outline(Context *c, const svg_path_t *path, const svg_stroke_options_t *o,
                           svg_geometry_t **out)
{
    static const Map identity = {1, 0, 0, 1, 0, 0};
    const os64_geometry_backend_t *backend = o->geometry;
    svg_style_t style = svg_initial_style();
    style.stroke_style = o->stroke;
    /* The backend bounds a stroke by its miter limit whatever the join is. */
    if (style.stroke_style.join != OS64_GEOMETRY_MITER &&
        style.stroke_style.join != OS64_GEOMETRY_MITER_CLIP)
        style.stroke_style.miter_limit = 1;
    style.stroke_style.miter_limit = fmin(style.stroke_style.miter_limit, 1024);
    /* The backend rounds to a grid of 1/256 and holds an outline to 4096 of
     * its units. A power of two puts this one at 1024 to 2048, which leaves
     * room for a dash to begin at the far end, so neither a large path nor a
     * small one meets a limit the page can see. */
    double extent = reach(c, path, &o->map) +
                    style.stroke_style.width * .5 * (style.stroke_style.miter_limit + 2);
    if (c->why != SVG_OK)
        return;
    double scale = 1;
    while (extent * scale >= 2048 && scale > 0)
        scale /= 2;
    while (extent * scale < 1024 && isfinite(scale))
        scale *= 2;
    if (!isfinite(extent) || !isfinite(scale) || !(scale > 0)) {
        c->why = SVG_LIMIT;
        return;
    }
    Map map = o->map;
    Point origin = mapped(&map, path->commands[0].p[0]);
    /* The first point goes to zero, so a path far from the origin keeps its
     * precision. */
    map = (Map){map.a * scale,
                map.b * scale,
                map.c * scale,
                map.d * scale,
                (map.tx - origin.x) * scale,
                (map.ty - origin.y) * scale};
    svg_geometry_t *path_geometry = NULL, *center = NULL, *caps = NULL;
    double *dashes = NULL;
    os64_geometry_context_t *engine = NULL;
    os64_geometry_outline_t *outline = NULL;
    /* The centre of an arc near a half turn is ill-conditioned: at this size
     * the error svg_arc_center allows it reaches a hundredth of a unit, and
     * an arc held closer than its own allowance is refused. */
    if (svg_lower(c, path, &map, 1.0 / 32, &path_geometry) != SVG_OK)
        return;
    /* A part in 2^20 over: where whole periods fill the path, sums of rounded
     * dashes come to its end or just past it, and a sliver of one more dash,
     * with its caps, is not drawn beyond the end. */
    double dash_scale = scale * (1 + 0x1p-20);
    if (o->dash.count && o->path_length > 0) {
        double length, error = DASH_ERROR / fmin(1, scale); /* No finer than the cut, or the two lengths differ. */
        if (svg_stroke_length(c, path_geometry, &map, error, &length) == SVG_OK)
            dash_scale *= length / o->path_length;
    }
    for (size_t i = 0; i < path_geometry->count && svg_spend(c, 1); ++i)
        for (unsigned j = 0; j < 3; ++j)
            path_geometry->commands[i].p[j] = mapped(&map, path_geometry->commands[i].p[j]);
    if (c->why == SVG_OK && o->dash.count) {
        if (o->dash.count <= SIZE_MAX / sizeof(*dashes))
            dashes = svg_alloc(c, o->dash.count * sizeof(*dashes));
        else
            c->why = SVG_LIMIT;
        style.dash = (svg_dash_t){dashes, o->dash.count, o->dash.offset * dash_scale};
        bool finite = isfinite(style.dash.offset);
        for (size_t i = 0; dashes && i < o->dash.count; ++i) {
            dashes[i] = o->dash.values[i] * dash_scale;
            finite = finite && isfinite(dashes[i]);
        }
        if (c->why == SVG_OK && !finite)
            c->why = SVG_LIMIT;
    }
    style.stroke_style.width *= scale;
    if (c->why == SVG_OK)
        svg_stroke_geometry(c, path_geometry, &identity, DASH_ERROR, &style, &center, &caps);
    if (c->why == SVG_OK)
        svg_stroke_dots(c, center, caps, &style, DOT_REACH, DASH_ERROR);
    if (c->why == SVG_OK && (center->count || caps->count)) {
        os64_geometry_options_t options = {c->options.memory, o->max_geometry_work, c,
                                           svg_engine_cancelled};
        os64_geometry_status_t result = backend->create(&options, &engine);
        if (result == OS64_GEOMETRY_OK)
            result = backend->stroke_with_caps(engine, center->commands, center->count,
                                               caps->commands, caps->count, &identity, 1.0 / 64,
                                               &style.stroke_style, &outline);
        c->why = svg_engine_status(c, result);
        if (c->why == SVG_OK)
            *out = read_outline(c, backend, engine, outline);
        for (size_t i = 0; *out && i < (*out)->count; ++i)
            for (unsigned j = 0; j < 3; ++j) {
                Point *p = &(*out)->commands[i].p[j];
                *p = (Point){p->x / scale + origin.x, p->y / scale + origin.y};
            }
        if (outline)
            backend->release(engine, outline);
        if (engine)
            backend->destroy(engine);
    } else if (c->why == SVG_OK) {
        *out = svg_new_geometry(c);
    }
    svg_free(c, dashes);
    svg_free_geometry(c, path_geometry);
    svg_free_geometry(c, center);
    svg_free_geometry(c, caps);
}
Status svg_stroke_outline(Context *c, const svg_path_t *path, const svg_stroke_options_t *o,
                          svg_geometry_t **out)
{
    if (!out)
        return SVG_BAD_ARGUMENT;
    *out = NULL;
    if (!c || !path || path->owner != c || !o || !o->geometry || !svg_map_valid(&o->map) ||
        !isfinite(o->stroke.width) || o->stroke.width < 0 || !isfinite(o->stroke.miter_limit) ||
        o->stroke.miter_limit < 1 || (o->dash.count && !o->dash.values))
        return SVG_BAD_ARGUMENT;
    if (o->geometry->revision != OS64_GEOMETRY_BACKEND_REVISION ||
        !OS64_GEOMETRY_HAS(o->geometry, outline_commands) || !o->geometry->stroke_with_caps)
        return SVG_UNSUPPORTED;
    Status status = svg_enter(c);
    if (status != SVG_OK)
        return status;
    if (path->count && o->stroke.width > 0)
        stroke_outline(c, path, o, out);
    else
        *out = svg_new_geometry(c);
    return svg_leave(c, c->why);
}
