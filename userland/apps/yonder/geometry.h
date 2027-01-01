#ifndef YONDER_GEOMETRY_H
#define YONDER_GEOMETRY_H
#include <dom/dom.h>
#include <flow/flow.h>

/* Read an already-current layout. Tree/model/document outlive the call; no
 * boxes are retained in the returned numeric snapshot. `out->need` is read
 * (what is asked for: the layer origin is found for NEED_LAYER alone) and
 * kept; everything else in `out` is written. A partial parser tree uses the
 * same door after its host builds layout at the current view size. */
bool yonder_geometry_snapshot(const os64_html_document_t *document,
    const flow_tree_t *tree, const os64_html_node_t *node, int32_t width,
    int32_t height, uint32_t zoom, flow_point_t scroll, os64_dom_geometry_t *out);

/* An element's border-box fragments in tree order, the boxes the snapshot
 * unites for getBoundingClientRect: every box naming the element, and a
 * table's caption as the table's, but no text, marker or line box and none
 * a pseudo-element made. `principal` is flow_box_for's answer. The tree
 * outlives the walk and does not change during it. */
typedef struct {
    const os64_html_node_t *node;
    const flow_box_t *principal, *at;
} yonder_fragments_t;
void yonder_fragments_begin(yonder_fragments_t *walk, const flow_tree_t *tree, const os64_html_node_t *node);
const flow_box_t *yonder_fragments_next(yonder_fragments_t *walk);

/* A range's text rects (os64_dom_text_rects_provider_t) read off an
 * already-current layout laid out at `zoom` and shown at `scroll`: each
 * TEXT box `node` laid out whose processed bytes meet bytes [from, to) of
 * its data (flow_text_processed), measured with the box's run's carets (a
 * selected cluster whole) and taken out through the box's transforms, in
 * viewport CSS pixels as a snapshot's rect is; a justified line's gap
 * between two of its word boxes where the selection reaches into it; `from == to` answers the one
 * zero-width rect at that point. The count there is; up to `cap` written. */
size_t yonder_text_rects(const os64_html_document_t *document, const flow_tree_t *tree,
    const os64_html_node_t *node, size_t from, size_t to, uint32_t zoom, flow_point_t scroll,
    double *out, size_t cap);

/* The intersection observations' batch (os64_dom_intersections_provider_t)
 * answered from an already-current layout, laid out at `zoom` and shown at
 * `scroll`: one walk of the boxes for every asked element's bounds, then
 * each target's clip chain (flow_clip_parent) up to its root. False when
 * the layout is incomplete or there is no memory to answer. */
bool yonder_intersections(const os64_html_document_t *document, const flow_tree_t *tree,
    os64_dom_intersection_t *items, size_t count, uint32_t zoom, flow_point_t scroll);

/* The resize observations' batch (os64_dom_resizes_provider_t) answered
 * from a current layout laid out at `zoom`: each target's border box,
 * content box and padding offset in CSS pixels, its content box in device
 * pixels, read off its own box. False when the layout is incomplete. */
bool yonder_resizes(const os64_html_document_t *document, const flow_tree_t *tree, os64_dom_resize_t *items,
                    size_t count, uint32_t zoom);

/* Resolve an image-map region in unscaled CSS image-content coordinates. */
const os64_html_node_t *yonder_image_map_hit(const os64_html_document_t *document,
    const os64_html_node_t *image, double x, double y);
#endif
