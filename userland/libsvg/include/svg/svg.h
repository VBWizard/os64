#ifndef OS64_SVG_H
#define OS64_SVG_H
#include <os64/geometry_backend.h>
#include <draw2d/gradient.h>

/* Native SVG foundation. The scene provider is a source interface, not a
 * stable browser ABI. No DOM, CSS-engine or FreeType private types cross it. */
typedef struct svg_context svg_context_t;
typedef struct svg_path svg_path_t;
typedef struct svg_geometry svg_geometry_t;
typedef struct svg_scene svg_scene_t;
typedef struct svg_raster_key svg_raster_key_t;
typedef struct svg_raster_cache svg_raster_cache_t;
typedef struct svg_measure svg_measure_t;
typedef enum {
    SVG_OK,
    SVG_MALFORMED,
    SVG_UNSUPPORTED,
    SVG_LIMIT,
    SVG_NO_MEMORY,
    SVG_CANCELLED,
    SVG_PENDING,
    SVG_BAD_ARGUMENT,
    SVG_BUSY,
    SVG_PROVIDER_ERROR,
    SVG_ENGINE_ERROR
} svg_status_t;
typedef struct {
    const char *data;
    size_t size;
} svg_string_t;
typedef struct {
    size_t input_bytes, path_commands, geometry_commands, scene_nodes, depth;
    uint64_t work;
} svg_limits_t;
typedef struct {
    /* Same admission callbacks as geometry: the owner charges SVG, geometry,
     * document and destination allocations once in its shared ledger. */
    os64_geometry_memory_t memory;
    void *cancel_context;
    bool (*cancelled)(void *);
    svg_limits_t limits; /* Literal values, including zero. Use defaults explicitly. */
} svg_options_t;
typedef struct {
    size_t live_bytes, peak_bytes, paths, geometries, scenes;
    uint64_t last_work;
    size_t raster_keys, raster_caches, measures;
} svg_stats_t;
typedef enum { SVG_MOVE, SVG_LINE, SVG_QUADRATIC, SVG_CUBIC, SVG_CLOSE, SVG_ARC } svg_verb_t;
typedef struct {
    svg_verb_t verb;
    os64_geometry_point_t p[3]; /* Same point order as the geometry backend. */
    /* ARC uses p[0] as endpoint; radii are nonnegative, rotation in degrees.
     * Endpoint arcs remain exact parameters until transform-specific lowering.
     * In a path made from a basic shape p[1] is the corner of the quarter's
     * box; elsewhere it is unused. */
    double rx, ry, rotation;
    bool large, sweep;
} svg_command_t;
typedef struct {
    svg_status_t status;
    size_t offset; /* Scanner position at failure, or input size on success. */
} svg_parse_result_t;

typedef enum { SVG_MODE_INLINE, SVG_MODE_IMAGE } svg_mode_t;
typedef enum {
    SVG_NODE_GROUP,
    SVG_NODE_PATH,
    SVG_NODE_UNSUPPORTED,
    SVG_NODE_SHAPE,
    SVG_NODE_USE,
    SVG_NODE_GLYPHS
} svg_node_kind_t;
typedef enum {
    SVG_SHAPE_RECT,
    SVG_SHAPE_ELLIPSE,
    SVG_SHAPE_LINE,
    SVG_SHAPE_POLYLINE,
    SVG_SHAPE_POLYGON
} svg_shape_kind_t;
typedef struct {
    svg_shape_kind_t kind;
    /* Resolved user units: x/y is rect origin, ellipse center or line start.
     * Width/height and radii are nonnegative. Auto radii are resolved by the
     * provider; rectangle radii are clamped during path construction.
     * Initialize unused fields to zero. */
    double x, y, width, height, rx, ry, x2, y2;
    svg_string_t points; /* Borrowed coordinate pairs for polyline/polygon. */
    /* A rect or ellipse with exactly one zero extent paints nothing, so its
     * path is empty; its outline can still be measured and stroked. Set, this
     * keeps that outline. */
    bool flat;
} svg_shape_t;
#define SVG_GRADIENT_STOPS_MAX DRAW2D_GRADIENT_STOPS_MAX
#define SVG_SPREAD_PAD DRAW2D_SPREAD_PAD
#define SVG_SPREAD_REPEAT DRAW2D_SPREAD_REPEAT
#define SVG_SPREAD_REFLECT DRAW2D_SPREAD_REFLECT
typedef draw2d_spread_t svg_spread_t;
typedef draw2d_gradient_stop_t svg_gradient_stop_t;
typedef draw2d_linear_gradient_t svg_linear_gradient_t;
typedef draw2d_linear_sampler_t svg_linear_sampler_t;
typedef draw2d_radial_gradient_t svg_radial_gradient_t;
typedef draw2d_radial_sampler_t svg_radial_sampler_t;
typedef enum {
    SVG_PAINT_NONE,
    SVG_PAINT_COLOR,
    SVG_PAINT_UNSUPPORTED,
    SVG_PAINT_LINEAR,
    SVG_PAINT_RADIAL
} svg_paint_kind_t;
typedef struct {
    svg_paint_kind_t kind;
    uint32_t argb; /* Straight-alpha color. */
    const svg_linear_gradient_t *linear; /* Borrowed by providers; scene owns a copy. */
    const svg_radial_gradient_t *radial; /* Same ownership; selected by kind. */
} svg_paint_t;
#define SVG_DASH_MAX 256u
typedef struct {
    const double *values; /* Nonnegative user-unit lengths; borrowed by a provider. */
    size_t count;         /* Zero is solid; odd lists repeat to even length. */
    double offset;        /* Signed user units, reduced modulo the pattern. */
    /* Above zero, how long the page says the path is (pathLength): values and
     * offset are multiplied by the path's own length in user units over it.
     * That length is the one the dashes are cut along, not
     * svg_measure_length's, which is short on a circle: a whole number of
     * periods ends where the path does. In a scene, more of these dashes than
     * a geometry holds, or than the engine strokes in one paint's share of its
     * work, paint no stroke, where a pattern without it is LIMIT.
     * Zero leaves the values as they are; one below zero or not finite is
     * refused. */
    double path_length;
} svg_dash_t;
typedef struct {
    bool active, clip;
    double width, height;                  /* Frame at (0,0), before the content transform. */
    os64_geometry_map_t content_transform; /* Applies to descendants, not the frame. */
} svg_viewport_t;
typedef struct {
    svg_paint_t fill, stroke;
    double fill_opacity, stroke_opacity, opacity;
    os64_geometry_stroke_t stroke_style;
    svg_dash_t dash;
    bool even_odd, display, visible;
    /* Resolved winning CSS/attribute transform, including its resolved origin
     * and node placement such as use x/y. The provider must not multiply a
     * losing transform attribute into it. */
    os64_geometry_map_t transform;
    svg_viewport_t viewport; /* Optional on containers; zero dimensions suppress the subtree. */
} svg_style_t;
typedef struct {
    svg_node_kind_t kind;
    uint64_t first_child, next_sibling; /* Zero means absent; identity is snapshot-local. */
} svg_node_t;
typedef struct {
    bool empty; /* No geometry; distinct from a point or a zero-width/height path. */
    double min_x, min_y, max_x, max_y;
} svg_bounds_t;
/* One glyph's contours in the provider's outline units, painted by the
 * leaf's style as a path's are, but filled nonzero whatever the style's
 * fill rule, as glyphs are filled. Equal identities promise equal commands
 * for the life of the process: a raster key carries the identity, never the
 * commands. Each outline begins a subpath of its own, at its origin when its
 * first command draws; a command after CLOSE continues from the closed
 * subpath's start. */
typedef struct {
    uint64_t identity;
    const os64_geometry_command_t *commands;
    size_t count;
} svg_glyph_outline_t;
typedef struct {
    const svg_glyph_outline_t *outline;
    double x, y; /* Where the outline's origin goes, in user units. */
} svg_glyph_t;
/* A leaf's glyphs paint as one path holding their outlines would, except
 * that a list whose outlines need more than about an eighth of the
 * geometry command limit (each glyph is charged twice its commands and one
 * more against a quarter of it) is painted in batches, whose coverage adds
 * where glyphs of two batches overlap. A glyph with no commands (a space)
 * paints nothing. */
typedef struct {
    const svg_glyph_t *glyphs;
    size_t count;
    double scale; /* Outline units to user units: finite, nonnegative. */
    /* The extent bounds take for the leaf, standing for its glyphs wherever
     * bounds are taken (object bounds, objectBoundingBox units, a group's
     * union): a text's box is its font's cells, not its ink, and a leaf of
     * a text may stand for the whole text, whose box objectBoundingBox
     * units name. What the leaf covers comes from its glyphs alone. */
    svg_bounds_t box;
} svg_glyphs_t;

/* One silhouette in user space or normalized object-box coordinates. The provider
 * retains borrowed strings until the next callback. An active empty path defines
 * an empty clipping region; object-box effects on zero-width/height consumers
 * are ignored. Inactive means no clip. Resource lookup stays with the provider. */
typedef struct {
    bool active, even_odd;
    os64_geometry_map_t transform;
    svg_node_kind_t kind; /* PATH or SHAPE when active. */
    svg_string_t d;
    svg_shape_t shape;
    bool object_bbox;
    /* When object_bbox is true: outer_transform * box-map * transform.
     * The outer map acts in consumer user units; supply identity if absent.
     * Otherwise transform acts directly in consumer user units. */
    os64_geometry_map_t outer_transform;
} svg_clip_source_t;
typedef struct {
    bool active, even_odd;
    os64_geometry_map_t transform;
    const svg_path_t *path; /* Scene owned. */
    bool object_bbox;
    os64_geometry_map_t outer_transform;
} svg_clip_t;
typedef struct {
    uint64_t source, instance, parent_instance;
    const svg_style_t *parent_style; /* Borrowed for the callback; NULL at root. */
    svg_mode_t mode;
} svg_style_request_t;
typedef struct {
    void *context;
    /* Success supplies a nonzero root and a snapshot token (which may be NULL).
     * acquire pins lifetime and establishes a stable tree/style view. The host
     * serializes mutation for preparation; a pin alone does not freeze data.
     * Failure owns no token. release runs once for each successful acquire. */
    svg_status_t (*acquire)(void *, svg_mode_t, void **snapshot, uint64_t *root);
    void (*release)(void *, void *snapshot);
    svg_status_t (*node)(void *, void *snapshot, uint64_t source, svg_node_t *);
    /* Resolve cascade using source AND instance ancestry. Supply d after the
     * cascade; returned bytes survive until this callback is called again.
     * The inherited input is the parent's complete style, not a directive to
     * inherit non-inherited properties such as opacity or transform. Return
     * UNSUPPORTED for active features this profile cannot express: vector
     * effects, unsupported clip combinations, paint order, unsupported paint servers, non-sRGB interpolation or
     * non-normal blending. Dash values survive until the next provider
     * callback; gradient descriptors/stops share that lifetime. Preparation copies
     * them into scene ownership. Providers must
     * honor mode; IMAGE callbacks must not fetch. */
    svg_status_t (*style)(void *, void *snapshot, const svg_style_request_t *, svg_style_t *,
                          svg_string_t *d);
    /* Required for SHAPE nodes. Called after a displayed element's style;
     * returned point bytes survive until the next provider callback. The
     * library copies geometry into its owned path without text serialization. */
    svg_status_t (*shape)(void *, void *snapshot, const svg_style_request_t *, svg_shape_t *);
    /* Required for displayed USE nodes, whose first_child must be zero.
     * Return one source (zero for an empty reference); its next_sibling is
     * excluded from the instance. A loop containing a reference edge suppresses
     * the repeated occurrence, retaining ordinary siblings; child-only loops
     * remain provider errors. Source identity stays shared; style receives
     * fresh instance ancestry.
     * Resolve inside the pinned snapshot and honor the processing mode. */
    svg_status_t (*reference)(void *, void *snapshot, const svg_style_request_t *,
                              uint64_t *source);
    /* Optional. Called after this element's ordinary geometry has been copied.
     * Resolve a single silhouette, including its clip-rule and transforms.
     * Resource styling uses resource ancestry, not the referencing element's
     * inherited paint. Unsupported unions/units must be reported explicitly. */
    svg_status_t (*clip)(void *, void *snapshot, const svg_style_request_t *, svg_clip_source_t *);
    /* Required for displayed GLYPHS nodes, which have no children. Called
     * after the leaf's style; the list survives until the next provider
     * callback and preparation copies it. The OUTLINES it names are not
     * copied: the provider keeps each alive until the scene is released. */
    svg_status_t (*glyphs)(void *, void *snapshot, const svg_style_request_t *, svg_glyphs_t *);
} svg_provider_t;
typedef struct {
    uint64_t source, instance;
    size_t parent; /* SIZE_MAX for root; parent index precedes child. */
    svg_node_kind_t kind;
    svg_style_t style;
    os64_geometry_map_t user_to_viewport;
    const svg_path_t *path; /* Borrowed from scene, never release separately. */
    svg_parse_result_t path_result;
    svg_clip_t clip;
    svg_glyphs_t glyphs; /* GLYPHS only: the list is the scene's, the outlines the provider's. */
} svg_scene_item_t;

typedef struct {
    double origin_x, origin_y; /* Device coordinate of output pixel (0,0). */
    uint32_t width, height;
    size_t stride, capacity; /* Bytes; stride is a multiple of sizeof(uint32_t). */
    uint32_t *pixels;        /* Caller-owned, aligned straight-alpha 0xAARRGGBB words. */
} svg_render_target_t;
typedef struct {
    const os64_geometry_backend_t *geometry; /* Requires the optional bounds tail. */
    os64_geometry_map_t viewport_to_device;
    double arc_error, quantization_error;
    size_t max_pixels;
    uint32_t max_dimension;
    uint64_t max_work, max_raster_work, max_geometry_work;
} svg_render_options_t;
typedef struct {
    uint64_t raster_work, geometry_work;
    size_t painted_paths, peak_layers;
} svg_render_stats_t;
typedef struct {
    size_t bytes, entries;
    uint64_t hits, misses, stores, evictions;
} svg_raster_cache_stats_t;

#pragma GCC visibility push(default)
/* Owned, process-local value keys. Preparation must resolve fresh styles and
 * resources before key creation. Source identities, pointers and struct padding
 * are not serialized (a glyph outline is serialized as its identity, which
 * stands for its commands); signed zero is normalized. The immutable geometry backend
 * is a separate cache domain and must outlive keys and entries made with it.
 * max_bytes bounds key storage, excluding the key descriptor/allocation headers.
 * Target storage is validated but not read. Keys can outlive their scene. */
svg_status_t svg_raster_key_create(svg_context_t *, const svg_scene_t *,
    const svg_render_options_t *, const svg_render_target_t *, size_t max_bytes,
    svg_raster_key_t **);
svg_status_t svg_raster_key_release(svg_context_t *, svg_raster_key_t *);
/* Serialized caller access, like the context. Cache ownership is independent
 * of scene/key ownership: read/store accept keys from another context.
 * max_bytes bounds retained entry allocations including library headers;
 * the cache descriptor and temporary caller-owned keys use the owner's ledger
 * separately. Zero bytes/entries disables storage. No DOM pins are retained. */
svg_status_t svg_raster_cache_create(svg_context_t *, size_t max_bytes, size_t max_entries,
                                    svg_raster_cache_t **);
svg_status_t svg_raster_cache_clear(svg_context_t *, svg_raster_cache_t *);
svg_status_t svg_raster_cache_release(svg_context_t *, svg_raster_cache_t *);
svg_status_t svg_raster_cache_stats(const svg_raster_cache_t *, svg_raster_cache_stats_t *);
/* A miss returns OK with hit=false and leaves the destination untouched.
 * Hits copy owned pixels, preserving row padding; cancellation may leave a
 * partially copied destination, which the caller must discard on failure. */
svg_status_t svg_raster_cache_read(svg_context_t *, svg_raster_cache_t *,
    const svg_raster_key_t *, const svg_render_target_t *, bool *hit);
/* Supply the result of rendering this key's scene/options/extent. A non-OK
 * rendered status is returned without storing. Successful pixels are copied;
 * failed admission/cancellation publishes no entry. Capacity evictions can
 * precede admission failure, bounding peak retained entry storage. */
svg_status_t svg_raster_cache_store(svg_context_t *, svg_raster_cache_t *,
    const svg_raster_key_t *, const svg_render_target_t *, svg_status_t rendered);
/* No markup, cascade or allocator is involved. user_to_sample maps consumer user
 * space to the sampling space. Object-box gradients require geometric bounds;
 * a singular map or zero object extent produces a transparent sampler. */
svg_status_t svg_linear_gradient_prepare(const svg_linear_gradient_t *,
    const os64_geometry_map_t *user_to_sample, const svg_bounds_t *, svg_linear_sampler_t *);
uint32_t svg_linear_gradient_sample(const svg_linear_sampler_t *, double x, double y);
/* SVG radial geometry: circles may be eccentric, tangent, outside or reversed.
 * Negative radii are invalid. Identical circles are empty. SVG's tangent-cone
 * extension uses terminal/average colors. The position query omits that SVG
 * extension so another caller can apply its own spread/interpolation policy. */
svg_status_t svg_radial_gradient_prepare(const svg_radial_gradient_t *,
                                         const os64_geometry_map_t *user_to_sample,
                                         const svg_bounds_t *, svg_radial_sampler_t *);
uint32_t svg_radial_gradient_sample(const svg_radial_sampler_t *, double x, double y);
/* Returns the last nonnegative-radius circle's parameter, before spread or
 * color interpolation. False means outside the cone/empty geometry or an
 * unrepresentable sample. Clears position on failure. */
bool svg_radial_gradient_position(const svg_radial_sampler_t *, double x, double y,
                                  double *position);

svg_limits_t svg_default_limits(void);
svg_style_t svg_initial_style(void);
svg_status_t svg_create(const svg_options_t *, svg_context_t **);
svg_status_t svg_destroy(svg_context_t *); /* BUSY while products live. */
svg_status_t svg_stats(svg_context_t *, svg_stats_t *);
/* Calls require owner serialization. Callbacks must not reenter this context.
 * Products belong to their creating context. Failed output handles are NULL,
 * except MALFORMED parsing: it returns an owned, renderable complete prefix.
 * LIMIT/NOMEM/CANCELLED never publish a prefix. Release does no allocation or
 * cancellation polling. Input strings need not outlive the call. */
svg_status_t svg_path_parse(svg_context_t *, svg_string_t, svg_path_t **, svg_parse_result_t *);
/* Construct the equivalent path of resolved shape geometry. Malformed point
 * lists retain complete coordinate pairs with the same prefix ownership as d. */
svg_status_t svg_path_from_shape(svg_context_t *, const svg_shape_t *, svg_path_t **,
                                 svg_parse_result_t *);
/* An attribute that is one number (pathLength): the path scanner's number with
 * white space around it and one comma after it at most, as the float it is
 * stored as (Chrome 159's reading; Firefox takes no comma). Zero and false for
 * any other text, a unit or a value past a float among them. */
bool svg_number_attribute(svg_string_t, double *out);
const svg_command_t *svg_path_commands(const svg_path_t *, size_t *count);
svg_status_t svg_path_release(svg_context_t *, svg_path_t *);
/* Analytic geometric extrema in the supplied coordinate space, evaluated in
 * binary64. Excludes stroke and raster expansion; moves and zero-length
 * segments contribute points. Empty input yields empty=true. No allocation.
 * Failure leaves out empty. Non-finite arithmetic returns LIMIT, not clamped coordinates. */
svg_status_t svg_path_bounds(svg_context_t *, const svg_path_t *, const os64_geometry_map_t *,
                             svg_bounds_t *out);
/* User-space fill membership, including the boundary and implicit subpath
 * closure. Curves and endpoint arcs are evaluated without rasterization or
 * allocation. Binary64 boundary allowance is 64 epsilons of segment/query
 * magnitude. Work/cancellation limits apply; failure clears out. Nonfinite
 * queries are outside. Paint, transforms and clipping belong to the caller. */
svg_status_t svg_path_contains(svg_context_t *, const svg_path_t *,
    os64_geometry_point_t, bool even_odd, bool *out);
/* The path's length in user units, and what finds a point along it (measure.c
 * has the rule for each kind of curve, and why a circle measures short of its
 * circumference). It copies what it needs: the path may be released. Moves
 * add nothing and a CLOSE adds its segment. A path too long for a double
 * measures infinity. */
svg_status_t svg_measure_create(svg_context_t *, const svg_path_t *, svg_measure_t **);
double svg_measure_length(const svg_measure_t *);
/* The point a distance along: the first MOVE at zero or less, the last drawn
 * point past the end (the first MOVE when nothing is drawn). Where one subpath
 * ends and another begins the answer is the end. A path without a command has
 * no point: empty is set. */
svg_status_t svg_measure_point(svg_context_t *, const svg_measure_t *, double along, bool *empty,
                               os64_geometry_point_t *out);
svg_status_t svg_measure_release(svg_context_t *, svg_measure_t *);
/* The outline the painter would fill for a path's stroke, contours in the
 * space map leads to. Width, dashes and offset are in that space too: a
 * non-scaling stroke is the path's map to the space it does not scale from.
 * The path is first brought to a size of the engine's own grid, so the
 * answer does not depend on how large it is drawn. Nothing drawn (no command,
 * width zero, moves alone) is an outline without commands. LIMIT and
 * UNSUPPORTED are the painter's own refusals, and a geometry table without
 * outline_commands is UNSUPPORTED. The dash's path_length is of the path
 * before map. */
typedef struct {
    const os64_geometry_backend_t *geometry;
    os64_geometry_map_t map;
    os64_geometry_stroke_t stroke;
    svg_dash_t dash;
    uint64_t max_geometry_work;
} svg_stroke_options_t;
svg_status_t svg_stroke_outline(svg_context_t *, const svg_path_t *, const svg_stroke_options_t *,
                                svg_geometry_t **);
/* svg_path_contains's test over geometry commands, by the nonzero rule. */
svg_status_t svg_geometry_contains(svg_context_t *, const svg_geometry_t *, os64_geometry_point_t,
                                   bool *out);
/* Lower arcs to cubic Hermite pieces using a per-axis device-space positional
 * error budget. This is separate from backend quantization, stroke-boundary
 * error and raster coverage. Lowering retains user-space coordinates and adds
 * MOVE after CLOSE when necessary for the backend's command contract. */
svg_status_t svg_path_lower(svg_context_t *, const svg_path_t *, const os64_geometry_map_t *,
                            double arc_error, svg_geometry_t **);
const os64_geometry_command_t *svg_geometry_commands(const svg_geometry_t *, size_t *count);
svg_status_t svg_geometry_release(svg_context_t *, svg_geometry_t *);
/* Prepares groups, paths, basic shapes, glyph leaves and bounded same-document
 * use instances.
 * The provider supplies resolved viewport frames/content maps and reference targets;
 * CSS layout negotiation and resource loading stay outside this API. Painting
 * uses svg_scene_render. Unsupported visible nodes fail explicitly. display:none
 * suppresses a subtree; visibility:hidden retains it for visible descendants.
 * No resolver or I/O callback exists. IMAGE does not authorize resource loads.
 * A successful scene retains the snapshot for source identity lifetime. */
svg_status_t svg_scene_prepare(svg_context_t *, const svg_provider_t *, svg_mode_t,
                               const os64_geometry_map_t *viewport, svg_scene_t **);
const svg_scene_item_t *svg_scene_items(const svg_scene_t *, size_t *count);
svg_status_t svg_scene_release(svg_context_t *, svg_scene_t *);
/* Bounds of retained paths and glyph leaves' boxes in a subtree, in that item's
 * content user space. Includes descendant transforms/viewports; excludes the
 * item's placement and own viewBox map. Paint, visibility, opacity and clips do
 * not change bounds. display:none and zero-sized viewports were omitted at
 * preparation. Empty paths/boxes/containers add nothing. A glyph box under a
 * rotation adds its four corners. This is not the DOM getBBox interface. */
svg_status_t svg_scene_object_bounds(svg_context_t *, const svg_scene_t *, size_t item,
                                     svg_bounds_t *out);
svg_render_options_t svg_render_options_default(const os64_geometry_backend_t *);
/* Paints solid/gradient fills followed by ordinary user-space strokes, using source-over
 * in sRGB and isolated element/group opacity. Replaces the target, including
 * transparent pixels; preserves row padding. RGB is zero when exported alpha
 * is zero. The scene stays reusable and the renderer never frees the target.
 * On failure discard the target; a caller must not publish partial pixels.
 * Options are literal, including zero budgets. Rendering uses max_work instead
 * of the context's preparation work limit, plus separate raster/backend limits.
 * Geometry allocations use the same owner callbacks as SVG, directly (SVG
 * allocation counters exclude that backend subdivision). A conforming injected
 * backend table and its code must remain alive for this call. No callbacks into
 * the document/style provider occur during painting.
 * Viewport and silhouette masks clip isolated element/container layers. Vector effects,
 * unsupported clip combinations, non-default paint order, unsupported paint servers and
 * non-sRGB interpolation/non-normal blending require the provider to report
 * UNSUPPORTED. Unsupported joins and nonzero strokes that collapse below
 * the backend working grid propagate explicitly. Exact zero-length caps are
 * constructed by libsvg. stats is optional, including on failure. */
svg_status_t svg_scene_render(svg_context_t *, const svg_scene_t *, const svg_render_options_t *,
                              const svg_render_target_t *, svg_render_stats_t *stats);
#pragma GCC visibility pop
#endif
