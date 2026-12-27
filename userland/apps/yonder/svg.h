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
// THE GLYPH OUTLINE CACHE: a page's SVG text glyphs, each glyph's contours
// at the reference size (yonder_svg_text_t), kept for the paints after the
// one that made them, so a repaint names its glyphs and outlines none. At
// most YONDER_SVG_GLYPH_BYTES of contours and YONDER_SVG_GLYPH_ENTRIES
// glyphs, charged to `memory` (the Page's SVG ledger); past either the
// least lately used glyph goes, never one the paint being prepared has
// named. When every glyph is named by that paint, the glyph it still needs
// is outlined for that paint alone. A hit allocates nothing.
// Window-serialized, as the raster cache.
#define YONDER_SVG_GLYPH_BYTES ((size_t)2 << 20)
#define YONDER_SVG_GLYPH_ENTRIES 2048
typedef struct yonder_svg_glyphs yonder_svg_glyphs_t;
typedef struct {
    // Outlines made (kept or not), lookups answered from the cache, glyphs
    // evicted, and outlines made for one paint because the cache was full.
    uint64_t made, hits, evictions, unkept;
    // Glyphs kept and their contours' bytes; owned_bytes is all the cache
    // holds on its ledger (itself, its table and the contours).
    size_t entries, bytes, owned_bytes;
} yonder_svg_glyphs_stats_t;
yonder_svg_glyphs_t *yonder_svg_glyphs_create(const os64_geometry_memory_t *);
void yonder_svg_glyphs_free(yonder_svg_glyphs_t *);
// The ledger the glyphs are charged to from now on, the same ledger at a
// new address (its owner moved); what is charged stays charged.
void yonder_svg_glyphs_ledger(yonder_svg_glyphs_t *, const os64_geometry_memory_t *);
// Every glyph no paint is using freed, for the shared allocator; a no-op
// while the cache is changing.
void yonder_svg_glyphs_trim(yonder_svg_glyphs_t *);
yonder_svg_glyphs_stats_t yonder_svg_glyphs_stats(const yonder_svg_glyphs_t *);

// SVG TEXT's fonts. Every face is opened at one reference size,
// YONDER_SVG_TEXT_PX, unhinted, and the layout is scaled by font-size /
// YONDER_SVG_TEXT_PX into user units. HTML text opens its faces at its
// size, hinted, which rounds each advance to a whole pixel at that size;
// that is right for text drawn at its size and wrong here, because a
// viewBox scales user units, so a size in user units is not a size in
// pixels (font-size 1 under a 20x viewBox would be a 1 px face). Unhinted,
// the reference size holds the face's design units exactly, and a text
// reads the same at every size, zoom and transform.
// `fonts` answers a family list at a pixel size and a hinting, as the
// page's resolver does for HTML text (an inline SVG passes the page's, an
// SVG image the system's); its list is lent until its next call. `glyphs`
// is optional: without it each paint outlines its own glyphs. Without this
// struct, or without `fonts` or `text`, every text is omitted.
#define YONDER_SVG_TEXT_PX 64
typedef struct {
    os64_font_status_t (*fonts)(void *context, const flow_family_list_t *, bool bold, bool italic,
                                uint32_t px, os64_font_hint_t, os64_text_font_t *const **list,
                                size_t *count, os64_font_face_info_t *primary);
    void *context;
    os64_text_context_t *text;
    yonder_svg_glyphs_t *glyphs;
} yonder_svg_text_t;

svg_status_t yonder_svg_render(const os64_html_document_t *, const garb_cascade_t *,
                               const flow_box_t *, os64_gui_rect_t content, os64_gui_rect_t clip,
                               uint32_t zoom, uint32_t initial_color,
                               const os64_geometry_memory_t *, const os64_geometry_backend_t *,
                               yonder_svg_cache_t *, const yonder_svg_text_t *,
                               yonder_svg_pixels_t *);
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
    // Optional: the system's fonts, never a page's (an image's text names
    // no page face); NULL omits its text.
    const yonder_svg_text_t *text;
} yonder_svg_image_view_t;
/* Internal document adapter entry; the standalone owner constructs the isolated
 * cascade. It uses IMAGE mode and never invokes flow or a resource resolver;
 * its text's fonts are the view's. */
svg_status_t yonder_svg_render_image_tree(const os64_html_document_t *, const garb_cascade_t *,
                                         const yonder_svg_image_view_t *,
                                         const os64_geometry_memory_t *,
                                         const os64_geometry_backend_t *, yonder_svg_pixels_t *);
void yonder_svg_pixels_free(const os64_geometry_memory_t *, yonder_svg_pixels_t *);
bool yonder_svg_natural_size(const os64_html_node_t *, const garb_cascade_t *, int32_t *, int32_t *);
bool yonder_svg_size(const os64_html_node_t *, int32_t *, int32_t *);
// THE MEASURE SCENES (getBBox, getComputedTextLength, the per-character
// members): a table of boxes, of texts' lengths and of their characters,
// per laid-out svg root, made from the scene its
// drawing is made from at the first measuring read and kept while its key
// holds: the document's version, the layout tree and the generation the
// caller names for it (its count among the trees given; 0 keeps no
// table), the zoom and the root's content box. A face that arrives lays
// the page out again, which is a new tree. A read the table answers lays
// nothing out and allocates nothing. At most YONDER_SVG_MEASURE_SCENES
// tables and YONDER_SVG_MEASURE_BYTES of them, charged to `memory` (the
// Page's SVG ledger): a table past either goes least recently read first,
// a stale one at the next read, and a table that does not fit with every
// other gone refuses the read (SVG_LIMIT). A table holds a row for each
// element the scene visits, which the visit limit bounds, and one for
// each tspan and link of its texts and a record for each of their
// characters, which the visit limit does not: the work budget their
// layout spends and the byte cap bound those. Rows and records are one
// allocation, refused or made whole.
// Window-serialized, as the raster cache.
#define YONDER_SVG_MEASURE_SCENES 8
#define YONDER_SVG_MEASURE_BYTES ((size_t)16 << 20)
typedef struct yonder_svg_measures yonder_svg_measures_t;
typedef struct {
    // Tables made, and reads the tables answered (made or kept).
    uint64_t made, reads;
    size_t bytes; // What the tables hold on the ledger.
    // The kept geometry (yonder_svg_geometry): paths read, outlines
    // stroked, and what is kept holds on the ledger.
    uint64_t paths, outlines;
    size_t kept_bytes;
} yonder_svg_measures_stats_t;
yonder_svg_measures_t *yonder_svg_measures_create(const os64_geometry_memory_t *);
void yonder_svg_measures_free(yonder_svg_measures_t *);
yonder_svg_measures_stats_t yonder_svg_measures_stats(const yonder_svg_measures_t *);
// The ledger the tables and the kept geometry are charged to from now on,
// the same ledger at a new address (its owner moved); what is charged stays
// charged.
void yonder_svg_measures_ledger(yonder_svg_measures_t *, const os64_geometry_memory_t *);
// Every table and the kept geometry freed, for the shared allocator; a no-op
// while a read is answering from one.
void yonder_svg_measures_trim(yonder_svg_measures_t *);
// `node`'s box in its own user space, stroke excluded, into box[4]: the
// drawn scene's answer for an element it holds; a path's, shape's or
// text's own geometry for one it leaves out (under an element the drawing
// takes as no group, defs and a among them) whose chain has no display:
// none; zeros for anything else (not rendered, detached). A text, tspan or
// link inside a text is laid out with `text`'s fonts as the drawing lays
// it out, places no glyph and touches no glyph cache; its box spans its
// glyphs' cells and its pen's travel, from its faces' ascent to their
// descent, and `*length` (NULL: not asked) is getComputedTextLength's,
// each run's advance with letter-spacing and without positions, a run
// that goes back counting 0. Zeros for a text the layout omits and for
// every text when `text` is NULL or has no fonts, and a length of 0 for
// everything that is not a text, tspan or link.
// Paint is never computed for a box. Geometry the measure cannot resolve
// refuses its element (SVG_UNSUPPORTED), with the containers under it and
// the use whose instance holds it, and the boxes around it leave it out; a
// root viewBox it cannot read refuses every element of the root, and a
// limit, memory or cancellation refuses the read.
// `scratch` is the preparation's memory; a table is `measures`' own.
svg_status_t yonder_svg_bbox(yonder_svg_measures_t *, const os64_html_document_t *,
    const garb_cascade_t *, const flow_tree_t *, uint64_t generation, uint32_t zoom,
    const os64_html_node_t *, const os64_geometry_memory_t *scratch,
    const yonder_svg_text_t *text, bool (*cancelled)(void *), void *, double box[4],
    double *length);
// The per-character members' (SVG 2 § 11.10.2): `node`'s characters, the
// UTF-16 units of what its text's white space leaves, from the layout
// yonder_svg_bbox measures with and the same tables, which carry each
// laid-out text's characters beside its rows. A tspan or link counts the
// characters under it, in its text's user space. A character hidden by
// visibility is laid out, so it is counted and placed, painted or not (as
// Chrome answers it). Every unit of a cluster (a surrogate pair, a letter
// and its combining mark) answers the cluster's start, end and extent.
// Count 0 for what is not a text, tspan or link, not rendered, a text the
// layout omits, and no fonts (a text at font-size 0 keeps its characters,
// each at the pen with no extent). Refusals as yonder_svg_bbox's.
typedef enum {
    YONDER_SVG_COUNT,     // the count alone
    YONDER_SVG_CHAR,      // character `index`
    YONDER_SVG_SUBSTRING, // `count` characters from `index`
    YONDER_SVG_AT,        // the character whose extent holds (x, y)
} yonder_svg_ask_t;
typedef struct {
    yonder_svg_ask_t ask;
    size_t index, count;
    double x, y;
} yonder_svg_chars_query_t;
typedef struct {
    size_t count;
    // CHAR and SUBSTRING: `index` is at or past `count`, and nothing else
    // is answered.
    bool none;
    // CHAR: where the pen was before it and after its advance (letter-
    // spacing in), and its extent (x, y, width, height): from its start
    // across its advance, from its faces' ascent to their descent at its
    // baseline. An advance that goes back puts the extent's x at the end.
    double start[2], end[2], extent[4];
    // SUBSTRING: the advances of the clusters among `count` characters
    // from `index` (clamped at the end), a cluster counted once whichever
    // of its units are named and one that goes back counting 0. (`length`,
    // getComputedTextLength's, counts 0 for a whole piece that goes back,
    // so the two differ for a piece whose clusters go both ways.)
    double length;
    // AT: the first character, in order, whose extent holds the point (its
    // left and top edges in, its right and bottom out); -1 for none.
    ptrdiff_t at;
} yonder_svg_chars_t;
svg_status_t yonder_svg_chars(yonder_svg_measures_t *, const os64_html_document_t *,
    const garb_cascade_t *, const flow_tree_t *, uint64_t generation, uint32_t zoom,
    const os64_html_node_t *, const os64_geometry_memory_t *scratch,
    const yonder_svg_text_t *text, bool (*cancelled)(void *), void *,
    const yonder_svg_chars_query_t *, yonder_svg_chars_t *);
// getCTM's (SVG 2 § 5.4.1), as Chrome composes it: `ctm`, the transforms
// from `node`'s own up to its nearest svg above, which counts its own
// placement (its transform, its x and y, and its viewBox mapping), the
// outermost svg counting only its viewBox mapping, or up to a symbol not
// instanced, which makes no viewport and counts nothing; a mask, marker
// or pattern counts no transform of its own, a clipPath does; and
// `chain`, the same product taken
// past every viewport element to the root's content box, in CSS pixels
// with the zoom divided out, which getScreenCTM places on the page from
// `root`. An svg's own viewport counts in both of its own, and a use's x
// and y in neither (they are its instance's); a tspan or link inside a
// text answers its text's. From the same tables and the transforms the
// drawing composes for an element the scene holds, and composed from its
// chain for one it leaves out (in defs, a clipPath, a symbol not
// instanced, display: none or under it), where an element Chrome does not
// lay out (display: none, which a g and a marker are laid out through, or
// under an element not laid out) counts no transform or viewBox of its
// own, an svg so placed still counting its x and y. Identity, with `root`
// NULL, for what is not rendered: under no svg root with a box (one that
// is display: none among them), detached. Refusals as yonder_svg_bbox's,
// and two of its own: a child of a switch Chrome lays out, and what a
// foreignObject holds.
typedef struct {
    double ctm[6], chain[6];
    const os64_html_node_t *root;
} yonder_svg_ctm_t;
svg_status_t yonder_svg_ctm(yonder_svg_measures_t *, const os64_html_document_t *,
    const garb_cascade_t *, const flow_tree_t *, uint64_t generation, uint32_t zoom,
    const os64_html_node_t *, const os64_geometry_memory_t *scratch,
    const yonder_svg_text_t *text, bool (*cancelled)(void *), void *, yonder_svg_ctm_t *);
// getTotalLength's, getPointAtLength's and isPointInStroke's (SVG 2's
// SVGGeometryElement), for a path or a basic shape, as Chrome answers them.
//
// A path's LENGTH and POINT_AT are its `d`'s and nothing else's: they answer
// a path in any state, detached among them, and read neither `cascade` nor
// `tree`, which may be NULL. A basic shape's resolve its numbers from the
// cascade, so a detached one is refused, as is one with a size in a unit
// this does not resolve (both SVG_UNSUPPORTED); a percentage in an svg with
// no box, or with no svg above, is of nothing. A rect or ellipse with one
// zero extent is measured along the sides it has left, though it draws
// nothing.
//
// STROKE tests (x, y), the element's own user space, against its stroke's
// outline, the edge in: the outline the painter strokes, whatever paints it.
// Dashes are scaled by the path's length over pathLength (none at 0, no
// scale below it; svg_stroke_options_t), and a non-scaling stroke is
// stroked, and the point taken, in the outermost svg's space. False for an
// element in the document that is not laid out: it or an svg above it
// display: none, or no outermost svg with a box. A detached one is
// SVG_UNSUPPORTED. The document's own transforms do not count, nor the zoom.
//
// One element's geometry is kept between reads (§ THE KEPT GEOMETRY), at
// most YONDER_SVG_KEPT_BYTES. A path or a stroke past that, past the work
// limit (YONDER_SVG_KEPT_WORK) or past the geometry engine's limits is
// SVG_LIMIT. SVG_UNSUPPORTED is also a stroke's own width, dash or offset in
// a unit this does not resolve, a join the engine has not, and under a
// non-scaling stroke what a `switch` holds; SVG_MALFORMED an unreadable
// viewBox or preserveAspectRatio on that stroke's way out.
#define YONDER_SVG_KEPT_BYTES ((size_t)16 << 20)
#define YONDER_SVG_KEPT_WORK ((uint64_t)16 << 20)
typedef enum { YONDER_SVG_LENGTH, YONDER_SVG_POINT_AT, YONDER_SVG_IN_STROKE } yonder_svg_geometry_ask_t;
typedef struct {
    yonder_svg_geometry_ask_t ask;
    double x, y; // IN_STROKE's point; POINT_AT's distance is `x`
} yonder_svg_geometry_query_t;
typedef struct {
    double length;   // LENGTH and POINT_AT
    double point[2]; // POINT_AT
    bool empty;      // POINT_AT: the path has no command, so no point
    bool inside;     // IN_STROKE
} yonder_svg_geometry_t;
svg_status_t yonder_svg_geometry(yonder_svg_measures_t *, const os64_html_document_t *,
    const garb_cascade_t *, const flow_tree_t *, uint32_t zoom, const os64_html_node_t *,
    const os64_geometry_memory_t *scratch, const os64_geometry_backend_t *, bool (*cancelled)(void *),
    void *, const yonder_svg_geometry_query_t *, yonder_svg_geometry_t *);
// Local geometry only; resolves the live cascade without rendering a scene.
svg_status_t yonder_svg_contains(const os64_html_document_t *, const garb_cascade_t *,
    const flow_tree_t *, const os64_html_node_t *, uint32_t zoom,
    const os64_geometry_memory_t *, bool (*cancelled)(void *), void *,
    double x, double y, bool *inside);
#endif
