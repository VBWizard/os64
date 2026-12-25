#ifndef YONDER_SVG_H
#define YONDER_SVG_H
#include "flow/flow.h"
#include "garb/cascade.h"
#include "svg/svg.h"

typedef struct yonder_svg_cache yonder_svg_cache_t;
typedef struct {
    svg_raster_cache_stats_t raster;
    size_t owned_bytes; // Includes the wrapper, context and retained entry allocations.
    uint64_t rasterizations, bypasses;
} yonder_svg_cache_stats_t;
// Window-serialized optional storage. Allocation failure leaves rendering usable
// with a NULL cache. The memory owner and backend descriptors must outlive it.
yonder_svg_cache_t *yonder_svg_cache_create(const os64_geometry_memory_t *, size_t bytes,
                                            size_t entries, size_t key_bytes);
void yonder_svg_cache_free(yonder_svg_cache_t *);
yonder_svg_cache_stats_t yonder_svg_cache_stats(const yonder_svg_cache_t *);
// Reclaim entries for the shared allocator. During a cache operation this is a
// no-op, avoiding allocator callback reentry into the owning libsvg context.
void yonder_svg_cache_trim(yonder_svg_cache_t *);

// Synchronous document adapter. The window serializes mutation through the
// call; a scene pins document lifetime while preparing and rendering. No I/O.
// SVG, backend and destination allocations share the supplied owner ledger.
// initial_color is the face's initial ink in straight ARGB.
// Output pixels are straight ARGB8. A successful output belongs to that
// ledger and is released with yonder_svg_pixels_free.
typedef struct {
    uint32_t *pixels;
    size_t bytes;
    os64_gui_rect_t rect;
    // Displayed unsupported drawing subtrees omitted from this successful
    // render, counted per occurrence (including use instances), not per paint.
    // Zero on failure; resources and deliberately inert content do not count.
    uint32_t omitted_subtrees;
} yonder_svg_pixels_t;
svg_status_t yonder_svg_render(const os64_html_document_t *, const garb_cascade_t *,
                               const flow_box_t *, os64_gui_rect_t content, os64_gui_rect_t clip,
                               uint32_t zoom, uint32_t initial_color,
                               const os64_geometry_memory_t *, const os64_geometry_backend_t *,
                               yonder_svg_cache_t *, yonder_svg_pixels_t *);
/* Image viewport dimensions are caller-resolved CSS pixels at resolution 1.
 * Root presentation is independent of a host page's box/style. */
typedef struct {
    double width, height;
    // Both zero: one output pixel per CSS pixel. Otherwise the raster extent;
    // zoom changes these, not the CSS viewport or media-query environment.
    uint32_t pixel_width, pixel_height;
    bool dark, reduced_motion;
    void *cancel_context;
    bool (*cancelled)(void *);
    yonder_svg_cache_t *cache; // Optional; stores resolved pixels, not document/cascade pointers.
} yonder_svg_image_view_t;
/* Internal document adapter entry; the standalone owner constructs the isolated
 * cascade. It uses IMAGE mode and never invokes flow or a resource resolver. */
svg_status_t yonder_svg_render_image_tree(const os64_html_document_t *, const garb_cascade_t *,
                                         const yonder_svg_image_view_t *,
                                         const os64_geometry_memory_t *,
                                         const os64_geometry_backend_t *, yonder_svg_pixels_t *);
void yonder_svg_pixels_free(const os64_geometry_memory_t *, yonder_svg_pixels_t *);
bool yonder_svg_natural_size(const os64_html_node_t *, const garb_cascade_t *, int32_t *, int32_t *);
bool yonder_svg_size(const os64_html_node_t *, int32_t *, int32_t *);
// THE MEASURE SCENES (getBBox): a table of boxes per laid-out svg root,
// made from the scene its drawing is made from at the first measuring
// read and kept while its key holds: the document's version, the layout
// tree and the generation the caller names for it (its count among the
// trees given; 0 keeps no table), the zoom and the root's content box. At
// most YONDER_SVG_MEASURE_SCENES tables and YONDER_SVG_MEASURE_BYTES of
// them, charged to `memory` (the Page's SVG ledger): a table past either
// goes least recently read first, a stale one at the next read. The byte
// cap is a backstop: a table holds at most one entry an element the
// scene visits, so the visit limit binds first (eight full tables come to
// about 1.6 MB), and the cap is there for the day that limit is raised.
// Window-serialized, as the raster cache.
#define YONDER_SVG_MEASURE_SCENES 8
#define YONDER_SVG_MEASURE_BYTES ((size_t)16 << 20)
typedef struct yonder_svg_measures yonder_svg_measures_t;
yonder_svg_measures_t *yonder_svg_measures_create(const os64_geometry_memory_t *);
void yonder_svg_measures_free(yonder_svg_measures_t *);
// The ledger the tables are charged to from now on, the same ledger at a
// new address (its owner moved); what is charged stays charged.
void yonder_svg_measures_ledger(yonder_svg_measures_t *, const os64_geometry_memory_t *);
// Every table freed, for the shared allocator; a no-op while a read is
// answering from one.
void yonder_svg_measures_trim(yonder_svg_measures_t *);
// `node`'s box in its own user space, stroke excluded, into box[4]: the
// drawn scene's answer for an element it holds; a path's or shape's own
// geometry for one it leaves out (under an element the drawing takes as no
// group, defs and a among them) whose chain has
// no display: none; zeros for anything else (not rendered, text, detached).
// Paint is never computed for a box. Geometry the measure cannot resolve
// refuses its element (SVG_UNSUPPORTED), with the containers under it and
// the use whose instance holds it, and the boxes around it leave it out; a
// root viewBox it cannot read refuses every element of the root, and a
// limit, memory or cancellation refuses the read.
// `scratch` is the preparation's memory; a table is `measures`' own.
svg_status_t yonder_svg_bbox(yonder_svg_measures_t *, const os64_html_document_t *,
    const garb_cascade_t *, const flow_tree_t *, uint64_t generation, uint32_t zoom,
    const os64_html_node_t *, const os64_geometry_memory_t *scratch,
    bool (*cancelled)(void *), void *, double box[4]);
// Local geometry only; resolves the live cascade without rendering a scene.
svg_status_t yonder_svg_contains(const os64_html_document_t *, const garb_cascade_t *,
    const flow_tree_t *, const os64_html_node_t *, uint32_t zoom,
    const os64_geometry_memory_t *, bool (*cancelled)(void *), void *,
    double x, double y, bool *inside);
#endif
