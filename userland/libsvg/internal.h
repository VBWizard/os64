#ifndef SVG_INTERNAL_H
#define SVG_INTERNAL_H
#include <float.h>
#include <math.h>
#include <svg/svg.h>

typedef svg_context_t Context;
typedef svg_status_t Status;
typedef os64_geometry_point_t Point;
typedef os64_geometry_map_t Map;
struct svg_context {
    svg_options_t options;
    svg_stats_t stats;
    Status why;
    bool busy;
    uint64_t work_limit;
};
struct svg_path {
    Context *owner;
    svg_command_t *commands;
    size_t count, capacity;
    bool in_scene;
    /* The path was built from a basic shape: its arcs are quarter turns
     * about an axis-aligned box, each command's p[1] that box's corner. */
    bool quarters;
};
struct svg_geometry {
    Context *owner;
    os64_geometry_command_t *commands;
    size_t count, capacity;
    /* A stroke's geometry was at the command limit and turned a command away:
     * the one SVG_LIMIT that is neither memory's nor work's. */
    bool full;
};
struct svg_scene {
    Context *owner;
    svg_provider_t provider;
    void *snapshot;
    svg_scene_item_t *items;
    size_t count, capacity;
    bool pinned;
    svg_mode_t mode;
};
struct svg_raster_key {
    Context *owner;
    const os64_geometry_backend_t *backend;
    size_t size;
    uint64_t digest;
    double origin_x, origin_y;
    uint32_t width, height;
    unsigned char data[];
};
size_t svg_allocation_cost(size_t);
Status svg_render_validate(const svg_render_options_t *, const svg_render_target_t *);
bool svg_spend(Context *, uint64_t);
/* What a geometry engine's answer means here. The context's own refusal is
 * the reason when it has one: the engine allocates and polls through it. */
Status svg_engine_status(const Context *, os64_geometry_status_t);
/* The engine's `cancelled`: it stops when the context's budget does. */
bool svg_engine_cancelled(void *context);
Status svg_enter(Context *);
Status svg_leave(Context *, Status);
void *svg_alloc(Context *, size_t);
void svg_free(Context *, void *);
/* Returns the original allocation on failure, with context->why set. On
 * success it transfers ownership to the returned allocation and updates capacity. */
void *svg_grow(Context *, void *, size_t *, size_t count, size_t size, size_t limit);
bool svg_map_valid(const Map *);
bool svg_point_valid(Point);
Status svg_parse(Context *, svg_string_t, svg_path_t **, svg_parse_result_t *);
Status svg_make_shape(Context *, const svg_shape_t *, svg_path_t **, svg_parse_result_t *);
void svg_free_path(Context *, svg_path_t *);
typedef struct {
    Point center, u, v;
    double angle, sweep, numerical_error;
} SvgArc;
bool svg_arc_center(Context *, Point, const svg_command_t *, SvgArc *);
unsigned svg_bezier_extrema(const Point *, unsigned degree, unsigned axis, double roots[2]);
Status svg_geometric_bounds(Context *, const svg_path_t *, const Map *, svg_bounds_t *);
Status svg_object_bounds(Context *, const svg_scene_t *, size_t, svg_bounds_t *);
Status svg_lower(Context *, const svg_path_t *, const Map *, double, svg_geometry_t **);
Status svg_glyph_lower(Context *, const svg_glyphs_t *, size_t first, size_t budget, size_t *next,
                       svg_geometry_t **);
/* An empty geometry, counted; NULL with context->why set. */
svg_geometry_t *svg_new_geometry(Context *);
void svg_free_geometry(Context *, svg_geometry_t *);
Status svg_stroke_geometry(Context *, const svg_geometry_t *, const Map *, double,
                           const svg_style_t *, svg_geometry_t **centerline, svg_geometry_t **caps);
/* The geometry's length as svg_stroke_geometry measures it to place dashes
 * under the same map and error. */
Status svg_stroke_length(Context *, const svg_geometry_t *, const Map *, double error, double *length);
/* `in`, which has dashes, times `scale` (a part in 2^20 over), its path_length
 * spent. `unit` is what a user unit measures in the result: a dash that is 0 in
 * a browser's float is 0 here. The values are the caller's to svg_free, NULL on
 * a refusal; a number that is not finite is SVG_LIMIT. */
Status svg_scaled_dash(Context *, const svg_dash_t *in, double scale, double unit, svg_dash_t *out);
/* Under round and square caps, each centreline contour that stays within
 * `near` of its first point moves to `caps` as a dot, a square one standing
 * along the contour: an engine whose grid cannot hold the contour refuses the
 * whole stroke. The dots are lowered under map and error, as
 * svg_stroke_geometry's are. */
Status svg_stroke_dots(Context *, svg_geometry_t *centerline, svg_geometry_t *caps, const svg_style_t *,
                       const Map *, double near, double error);
/* `near` for an engine whose grid is 1/256 of a unit, or of a device pixel
 * where that is finer: four steps of it. */
#define SVG_DOT_REACH (1.0 / 64)
#endif
