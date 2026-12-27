#include "internal.h"
#include <draw2d/stroke.h>
#include <math.h>
typedef os64_geometry_command_t Command;
svg_geometry_t *svg_new_geometry(Context *c)
{
    svg_geometry_t *g = svg_alloc(c, sizeof(*g));
    if (g) {
        *g = (svg_geometry_t){.owner = c};
        ++c->stats.geometries;
    }
    return g;
}
static size_t command_limit(const Context *c)
{
    size_t limit = c->options.limits.geometry_commands;
    return limit > OS64_GEOMETRY_COMMAND_MAX ? OS64_GEOMETRY_COMMAND_MAX : limit;
}
static bool emit(Context *c, svg_geometry_t *g, Command command)
{
    for (size_t i = 0; i < 3; ++i)
        if (!svg_point_valid(command.p[i])) {
            c->why = SVG_LIMIT;
            return false;
        }
    if (!svg_spend(c, 1))
        return false;
    g->full = g->count >= command_limit(c);
    g->commands = svg_grow(c, g->commands, &g->capacity, g->count, sizeof(*g->commands), command_limit(c));
    if (c->why != SVG_OK)
        return false;
    g->commands[g->count++] = command;
    return true;
}
static bool simple(Context *c, svg_geometry_t *g, os64_geometry_verb_t verb, Point p)
{
    return emit(c, g, (Command){.verb = verb, .p = {p}});
}
/* A square stands along the unit vector `along`, a disc has no direction. */
static bool cap(Context *c, svg_geometry_t *caps, Point p, Point along, const svg_style_t *style,
                const Map *map, double error)
{
    if (style->stroke_style.cap == OS64_GEOMETRY_BUTT)
        return true;
    double radius = style->stroke_style.width * .5;
    if (style->stroke_style.cap == OS64_GEOMETRY_SQUARE) {
        double x = along.x * radius, y = along.y * radius;
        return simple(c, caps, OS64_GEOMETRY_MOVE, (Point){p.x - x + y, p.y - y - x}) &&
               simple(c, caps, OS64_GEOMETRY_LINE, (Point){p.x + x + y, p.y + y - x}) &&
               simple(c, caps, OS64_GEOMETRY_LINE, (Point){p.x + x - y, p.y + y + x}) &&
               simple(c, caps, OS64_GEOMETRY_LINE, (Point){p.x - x - y, p.y - y + x}) &&
               simple(c, caps, OS64_GEOMETRY_CLOSE, (Point){0});
    }
    svg_shape_t shape = {.kind = SVG_SHAPE_ELLIPSE, .x = p.x, .y = p.y, .rx = radius, .ry = radius};
    svg_path_t *path = NULL;
    svg_geometry_t *circle = NULL;
    svg_parse_result_t result;
    Status status = svg_make_shape(c, &shape, &path, &result);
    if (status == SVG_OK)
        status = svg_lower(c, path, map, error, &circle);
    if (status == SVG_OK)
        for (size_t i = 0; i < circle->count; ++i)
            if (!emit(c, caps, circle->commands[i]))
                break;
    svg_free_geometry(c, circle);
    svg_free_path(c, path);
    if (status != SVG_OK && c->why == SVG_OK)
        c->why = status;
    return c->why == SVG_OK;
}

typedef struct { Context *c; svg_geometry_t *center, *caps; const svg_style_t *style;
    const Map *map; double error;
    bool full; /* More dashes than the cutter lists. */
} Cut;
static os64_geometry_status_t status(Context *c)
{
    return c->why==SVG_OK?OS64_GEOMETRY_OK:c->why==SVG_NO_MEMORY?OS64_GEOMETRY_NO_MEMORY:
        c->why==SVG_CANCELLED?OS64_GEOMETRY_CANCELLED:OS64_GEOMETRY_LIMIT;
}
static os64_geometry_status_t cut_spend(void *p,uint64_t n)
{ Cut *a=p; svg_spend(a->c,n);return status(a->c); }
static os64_geometry_status_t cut_grow(void *p,void **v,size_t *capacity,size_t count,size_t size,size_t limit)
{
    Cut *a = p;
    a->full |= count >= limit;
    *v = svg_grow(a->c, *v, capacity, count, size, limit);
    return status(a->c);
}
static void cut_free(void *p,void *v) { Cut *a=p;svg_free(a->c,v); }
static os64_geometry_status_t cut_emit(void *p,bool caps,const Command *v)
{ Cut *a=p;emit(a->c,caps?a->caps:a->center,*v);return status(a->c); }
static os64_geometry_status_t cut_cap(void *p,Point point,Point tangent)
{
    /* A zero-length subpath has no direction, and Chromium stands a zero-length
     * dash's square on the user axes too, whatever the path's direction. */
    (void)tangent;
    Cut *a = p;
    cap(a->c, a->caps, point, (Point){1, 0}, a->style, a->map, a->error);
    return status(a->c);
}
Status svg_stroke_geometry(Context *c, const svg_geometry_t *source, const Map *map, double error,
                           const svg_style_t *style, svg_geometry_t **centerline,
                           svg_geometry_t **cap_geometry)
{
    *centerline=*cap_geometry=NULL;
    svg_dash_t dash = style->dash;
    double *scaled = NULL;
    bool calibrated = dash.count && dash.path_length > 0;
    if (calibrated) {
        double length;
        if (svg_stroke_length(c, source, map, error, &length) != SVG_OK ||
            svg_scaled_dash(c, &style->dash, length / dash.path_length, 1, &dash) != SVG_OK)
            return c->why;
        scaled = (double *)dash.values;
    }
    Cut a={c,svg_new_geometry(c),svg_new_geometry(c),style,map,error,false};
    if (a.center && a.caps) {
        draw2d_stroke_ops_t ops={&a,c->options.limits.geometry_commands,
            cut_spend,cut_grow,cut_free,cut_emit,cut_cap};
        draw2d_stroke_style_t s={{dash.values,dash.count,dash.offset}};
        os64_geometry_status_t result=draw2d_stroke_cut(&ops,source->commands,source->count,map,error,&s);
        if (result!=OS64_GEOMETRY_OK && c->why==SVG_OK) c->why=SVG_LIMIT;
        /* A page that lengthens a dash from nothing, as one filling a ring
         * does, passes through dashes the engine's grid cannot hold. */
        if (calibrated && c->why == SVG_OK) {
            double stretch = fmax(fabs(map->a) + fabs(map->c), fabs(map->b) + fabs(map->d));
            svg_stroke_dots(c, a.center, a.caps, style, map, SVG_DOT_REACH / fmax(1, stretch), error);
        }
        /* A page chooses the number of dashes with one attribute, and too many
         * of them are one element's missing stroke, not a picture refused.
         * Only a list that said it was full, or the two together, is that:
         * memory and work are refused with the same status, and are the
         * picture's (SVG_STROKES.md has the table). */
        bool over = c->why == SVG_OK ? a.caps->count > command_limit(c) - a.center->count
                                     : a.full || a.center->full || a.caps->full;
        if (calibrated && over) {
            c->why = SVG_OK;
            a.center->count = a.caps->count = 0;
        }
    }
    svg_free(c, scaled);
    if(c->why==SVG_OK) { *centerline=a.center;*cap_geometry=a.caps; }
    else { svg_free_geometry(c,a.center);svg_free_geometry(c,a.caps); }
    return c->why;
}
Status svg_stroke_length(Context *c, const svg_geometry_t *source, const Map *map, double error, double *length)
{
    Cut a = {.c = c};
    draw2d_stroke_ops_t ops = {.opaque = &a, .command_limit = c->options.limits.geometry_commands, .spend = cut_spend};
    os64_geometry_status_t result = draw2d_stroke_length(&ops, source->commands, source->count, map, error, length);
    if (result != OS64_GEOMETRY_OK && c->why == SVG_OK)
        c->why = SVG_LIMIT;
    return c->why;
}
Status svg_scaled_dash(Context *c, const svg_dash_t *in, double scale, double unit, svg_dash_t *out)
{
    /* A part in 2^20 over: where whole periods fill the path, sums of rounded
     * dashes come to its end or just past it, and a sliver of one more dash,
     * with its caps, is not drawn beyond the end. */
    scale *= 1 + 0x1p-20;
    double *values = NULL;
    *out = (svg_dash_t){0};
    if (in->count > SIZE_MAX / sizeof(*values))
        return c->why = SVG_LIMIT;
    values = svg_alloc(c, in->count * sizeof(*values));
    if (!values)
        return c->why;
    bool finite = isfinite(in->offset * scale);
    for (size_t i = 0; i < in->count; ++i) {
        values[i] = in->values[i] * scale;
        finite = finite && isfinite(values[i]);
        /* Browsers keep the scaled dash in a float, where this little (half
         * of its least) is 0, and dashes that are all 0 are a solid stroke. */
        if (values[i] <= 0x1p-150 * unit)
            values[i] = 0;
    }
    if (!finite) {
        svg_free(c, values);
        return c->why = SVG_LIMIT;
    }
    *out = (svg_dash_t){.values = values, .count = in->count, .offset = in->offset * scale};
    return SVG_OK;
}
Status svg_stroke_dots(Context *c, svg_geometry_t *centerline, svg_geometry_t *caps, const svg_style_t *style,
                       const Map *map, double near, double error)
{
    if (style->stroke_style.cap == OS64_GEOMETRY_BUTT)
        return c->why;
    size_t kept = 0;
    for (size_t first = 0, finish; first < centerline->count && svg_spend(c, 1); first = finish) {
        const Command *v = centerline->commands;
        Point p = v[first].p[0], along = {0, 0};
        bool dot = true;
        for (finish = first + 1; finish < centerline->count && v[finish].verb != OS64_GEOMETRY_MOVE; ++finish) {
            if (!svg_spend(c, 1))
                return c->why;
            unsigned n = v[finish].verb == OS64_GEOMETRY_CLOSE       ? 0
                         : v[finish].verb == OS64_GEOMETRY_CUBIC     ? 3
                         : v[finish].verb == OS64_GEOMETRY_QUADRATIC ? 2
                                                                     : 1;
            for (unsigned j = 0; j < n; ++j) {
                Point to = {v[finish].p[j].x - p.x, v[finish].p[j].y - p.y};
                dot = dot && fabs(to.x) <= near && fabs(to.y) <= near;
                if (!along.x && !along.y)
                    along = to;
            }
        }
        if (dot) {
            /* However short, a dash points along its path. */
            double length = hypot(along.x, along.y);
            along = length > 0 ? (Point){along.x / length, along.y / length} : (Point){1, 0};
            if (!cap(c, caps, p, along, style, map, error))
                return c->why;
        } else {
            for (size_t i = first; i < finish; ++i)
                centerline->commands[kept++] = v[i];
        }
    }
    centerline->count = kept;
    return c->why;
}
