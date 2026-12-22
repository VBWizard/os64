#ifndef YONDER_PAINT_H
#define YONDER_PAINT_H

// The page view's painter (YONDER.md § The page view): a laid-out tree and
// a viewport in, drawing out — through its verbs, never straight to a
// surface, so the host harness can record what a page paints and check it
// by hand the way libflow's dumps are checked.

#include "flow/flow.h"
#include "scratch.h"

// What a kept drawing of a group drawn through its matrix was made from
// (the `keep` verb, below): the tree (flow_tree_serial) and its box, what
// the box's `drawn` said, the group's bounds in its own coordinates, and
// where the page was scrolled. A face adds what it alone knows changed.
typedef struct yonder_keep_key {
    uint64_t tree;
    const flow_box_t *box;
    uint64_t drawn;
    os64_gui_rect_t bounds;
    flow_point_t scroll;
} yonder_keep_key_t;
enum { YONDER_KEEP_NO = 0, YONDER_KEEP_MAKE, YONDER_KEEP_HAVE };

// A text field's inks (the `control` verb, below), flow colours with their
// transparency: its value's, its text's fill as a page's text run is
// filled, and its placeholder's (flow_style_t.placeholder_color).
typedef struct {
    uint32_t text, placeholder;
} yonder_field_ink_t;

// Everything is in PAGE coordinates — a box in a fixed subtree moved there
// by the scroll, which the painter does for every verb — and the executor
// moves it onto the glass; between a through_open and its close, in that
// group's own coordinates instead. `clip` is the viewport, handed to every verb
// because a text run and a picture are drawn whole and must be cut by
// whoever draws them.
// A colour is flow's (flow.h): its top byte how transparent it is, which a
// verb blends by.
typedef struct {
    void *ctx;
    void (*fill)(void *ctx, os64_gui_rect_t rect, uint32_t colour);
    // A TEXT or MARKER box: its run with its origin at (x, baseline), which
    // is the box's rect.x and baseline in page coordinates.
    void (*text)(void *ctx, const flow_box_t *box, int32_t x, int32_t baseline,
                 os64_gui_rect_t clip, uint32_t colour);
    // A fetched picture or an outer inline SVG viewport, and a form control, at the content rectangle.
    void (*image)(void *ctx, const flow_box_t *box, os64_gui_rect_t content, os64_gui_rect_t clip);
    // A text field the painter draws the box of (flow_style_t.field) is
    // handed its INKS, `ink` non-NULL: what is written on the paper the
    // painter laid is in colours the painter decides, as the page's own
    // text is (dark pages relight them alike). NULL for any other control.
    void (*control)(void *ctx, const flow_box_t *box, os64_gui_rect_t content,
                    os64_gui_rect_t clip, const yonder_field_ink_t *ink);
    // A picture BEHIND a box (YONDER.md § Y5b). With `area` NULL, only
    // asks: true when a sheet or an attribute puts one there. Otherwise
    // sheet layer `layer`'s picture — or, at -1, the `background`
    // attribute's — is tiled across `area` (the layer's clip box or a part
    // of it, as a rounded box's is drawn, or the view for the canvas's): a
    // layer's as its size and position place it
    // in `origin` (yonder_background_tile), an attribute's from (ox, oy);
    // drawn if it has arrived, nothing yet if not. `origin` is the
    // painter's answer to which box: the layer's origin box of the box, or
    // for the canvas the ROOT's, whichever element the picture came from
    // (Backgrounds 3 § 2.11.2). A `layer` with YONDER_MASK_LAYER set names
    // that layer of the box's MASK (flow_mask_layer), drawn the same way,
    // into the capture its coverage is taken from (layer_take).
    bool (*backdrop)(void *ctx, const flow_box_t *box, int32_t layer, const os64_gui_rect_t *area,
                     os64_gui_rect_t origin, int32_t ox, int32_t oy, os64_gui_rect_t clip);
    // A GROUP below full opacity (flow_visit_groups) and not laid through
    // its matrix (through_open, below): everything painted between an open
    // and its close is laid over what was under it at `alpha` of 255 (CSS
    // Color 4 § 3.2). `bounds` holds all of it, cut to the view — empty
    // when none of it shows — in the coordinates being painted. Groups
    // nest. Either NULL: groups are painted opaque.
    void (*group_open)(void *ctx, os64_gui_rect_t bounds);
    void (*group_close)(void *ctx, uint8_t alpha);
    // A SHADOW's pixels: `colour`'s RGB laid over each pixel of `rect`
    // (page coordinates, already cut to the viewport) at its own `alpha`,
    // `rect.w` a row, alpha 0 leaving the pixel as it is.
    void (*mask)(void *ctx, os64_gui_rect_t rect, const uint8_t *alpha, uint32_t colour);
    // A picture the painter made — a GRADIENT's pixels: `rect` (page
    // coordinates, already cut to the viewport) of 0xAARRGGBB, straight
    // alpha, `rect.w` a row, each laid over what is there.
    void (*pixels)(void *ctx, os64_gui_rect_t rect, const uint32_t *argb);
    // A STAND-IN for what the face cannot draw in a box, in `ink`, across
    // `content`. A FRAME (an `iframe` or a `frame`) whose document the face
    // does not draw (`frame` NULL, or false for it), on `paper`: the box
    // says where its document is, and a click there follows it (libpage
    // makes the frame a link). A CANVAS's replaced box
    // (flow_box_t.replaced; a canvas laid
    // out otherwise is its fallback, drawn as content): nothing draws what
    // its script draws, so the box says so, with no paper, since a canvas
    // is transparent until drawn and what is under it must show. NULL: the
    // box is drawn empty.
    void (*stand_in)(void *ctx, const flow_box_t *box, os64_gui_rect_t content, os64_gui_rect_t clip,
                     uint32_t ink, uint32_t paper);
    // A group DRAWN THROUGH its matrix (flow_box_through; PILE3.md §
    // Transforms, the painter): everything painted until its close is in
    // the group's own coordinates, inside `bounds` there, and is then laid
    // through `m` — x' = m[0] x + m[2] y + m[4], y' = m[1] x + m[3] y +
    // m[5] — onto the coordinates painted before the open, inside `clip`
    // there, at `alpha` of 255. False when it cannot be laid (no memory,
    // too large): the painter then draws the group upright, and every verb
    // it calls is in the coordinates painted before. Either NULL: no group
    // is laid through.
    // KEPT DRAWINGS (PILE3.md § Transforms, the painter: Kept drawings): a
    // face that can keep what a group drawn through its matrix painted, to
    // lay it again through a later frame's matrix, answers `keep` for it
    // before it opens, `key` saying what that drawing is made from:
    // YONDER_KEEP_NO, and it is opened with `keep` NO and painted as
    // above; YONDER_KEEP_MAKE, and it is opened with MAKE and all of
    // `key->bounds` (not cut to what shows), painted whole, and at its
    // close `keep` says whether what was painted may be kept — not when
    // something inside it can change while the box's `drawn` holds still
    // (a picture, a control, a canvas, a stand-in) or was drawn otherwise
    // than the face would draw it again (a layer, sheets or a clip
    // refused), and the face may still decline what its own verbs drew
    // short of memory; or YONDER_KEEP_HAVE, and it is opened with HAVE and
    // `key->bounds`, nothing is painted inside it, and its close lays what
    // was kept. An open with MAKE or HAVE that is refused is made again
    // with NO.
    // The open (or the two) that follow a `keep` are the group it was
    // asked for, with no verb between. NULL: nothing is kept, every open
    // is NO and every close's `keep` false.
    int (*keep)(void *ctx, const yonder_keep_key_t *key);
    bool (*through_open)(void *ctx, os64_gui_rect_t bounds, const double m[6],
                         os64_gui_rect_t clip, int keep);
    void (*through_close)(void *ctx, uint8_t alpha, bool keep);
    // A TEXT CLIP (PILE3.md § The text clip): a group whose opacity is per
    // pixel. After clip_open, what is painted is the MASK — the clip's text
    // in white, nothing else, and its coverage is the white; after
    // clip_fill, what is painted is the group; at clip_close the group is
    // laid over what was under it at each pixel's coverage. `bounds` holds
    // all of both, in the coordinates being painted. False when it cannot
    // be made (no memory, too large, one already open): the painter draws
    // the text in one colour instead, and paints nothing between. Any
    // NULL: no clip is made.
    bool (*clip_open)(void *ctx, os64_gui_rect_t bounds);
    void (*clip_fill)(void *ctx);
    void (*clip_close)(void *ctx);
    // Optional retained pixels: a <canvas>'s drawing, or a <video>'s
    // latest picture (the face tells them by the box's node). Absent, a
    // canvas takes the stand-in route and a video draws nothing.
    void (*canvas)(void *ctx, const flow_box_t *box, os64_gui_rect_t content, os64_gui_rect_t clip);
    // A LAYER: a filtered, masked or blended group (flow_style_t.filter,
    // .masks, .mix_blend; FILTER.md, MASKS.md, MIX_BLEND.md). Everything
    // painted until its close goes into a layer, `bounds` of the
    // coordinates being painted, which do not change; at the close the
    // list `filter` (n functions, none a URL; 0 for none) is run over it
    // (filter.h), the result multiplied by the coverage `cover` gives each
    // of its pixels (bounds.w a row; NULL for all of it), and laid onto
    // what was under it at `alpha` of 255 by `mode`, `current` the colour
    // of a drop shadow in currentColor, `grid` where bounds' corner lies
    // from the group's own (yonder_filter_run's, which a large blur's
    // reduction is counted from). A face that cannot
    // blend there — what is under the layer is a group's sheets, not the
    // page — lays it normal and counts it (yonder_paint_layers_refused).
    // False when it cannot be made (no memory, too large): the painter
    // paints the group plain. Either NULL: no layer is drawn.
    bool (*layer_open)(void *ctx, os64_gui_rect_t bounds);
    void (*layer_close)(void *ctx, const flow_filter_t *filter, int32_t n, uint32_t current,
                        uint8_t alpha, flow_blend_t mode, const uint8_t *cover, flow_point_t grid);
    // A BACKDROP (flow_style_t.backdrop_filter; FILTER.md § 7): what is
    // painted under `rect` (a border box cut to the view, in the
    // coordinates being painted) — read with the list's reach round it —
    // filtered by `filter` (n functions, none a URL; `current` a drop
    // shadow's currentColor; `grid` where rect's corner lies from the
    // border box's own, as layer_close's) and laid back inside `rect`, at
    // the coverage `cover` gives each of its pixels (rect.w a row; NULL for
    // all of it).
    // False, and nothing changed, when it cannot be drawn: no memory, a
    // layer past the face's limits, or nothing behind it that is the page
    // (inside a group's sheets). NULL: no backdrop is filtered.
    bool (*backdrop_filter)(void *ctx, os64_gui_rect_t rect, const uint8_t *cover,
                            const flow_filter_t *filter, int32_t n, uint32_t current,
                            flow_point_t grid);
    // A CAPTURE closed (MASKS.md § 3): a layer opened with layer_open, its
    // painting not laid anywhere but taken back as COVERAGE into `out` (its
    // bounds.w by bounds.h, a row bounds.w) — each pixel's alpha, or with
    // `luminance` its colour's luminance times its alpha (Masking 1
    // § 7.2) — and discarded. NULL: no mask is drawn, and the painter
    // never opens a layer for one.
    void (*layer_take)(void *ctx, uint8_t *out, bool luminance);
    // A FRAME's document (an `iframe` or a `frame`), drawn in `content`,
    // cut to `clip`, after the box's own background and border, in the
    // painter's order, so the groups and layers open round the box compose
    // over it as over a picture. True when the face draws the frame's
    // document there, or nothing (one not yet laid out); false, and nothing
    // drawn, for a frame it has no document for, which the painter then
    // gives the stand-in. NULL: every frame is a stand-in.
    bool (*frame)(void *ctx, const flow_box_t *box, os64_gui_rect_t content, os64_gui_rect_t clip);
    // Whether a TEXT FIELD's box (flow_style_t.field) holds the focus, which
    // draws its focus ring (FORMS_PAINT.md § 6). NULL: no ring is drawn.
    bool (*focused)(void *ctx, const flow_box_t *box);
    // The page's zoom in thousandths (flow_env_t.zoom), for what the painter
    // draws in CSS pixels of its own: a text field's well and its ring. 0
    // is 1000.
    uint32_t zoom;
} yonder_verbs_t;

// Set in a `layer` handed to `backdrop`: the index is of a mask layer.
#define YONDER_MASK_LAYER ((int32_t)0x40000000)

// Whose background is the CANVAS's (CSS 2.1 § 14.2): the root's when it has
// one, colour or picture, else the body's when it has one, else none. The
// painter's own rule, for a face that must know it apart from painting —
// the canvas is behind the whole view wherever its owner's box has gone.
// `verbs->backdrop` is asked with no area, which only asks.
const flow_box_t *yonder_canvas_owner(const flow_tree_t *tree, const yonder_verbs_t *verbs);

// The alpha, in 255ths, a group (a stacking context below full opacity) is
// laid at: its opacity rounded. At 0 the painter paints nothing of the
// group, its open and close included, so nothing inside it is drawn — a
// face that must know what cannot show asks the same rule.
uint8_t yonder_group_alpha(const flow_box_t *box);

// DARK PAGES (yonder.conf's `appearance = dark`): every colour the page
// paints is drawn at its brightness moved, hue and saturation kept
// (paint.c's relight). A background or a gradient is PAPER, and goes dark
// if it looks brighter than mid grey; text, a decoration, a bullet or a
// border is INK, and goes light if it looks darker, so a moved ink on a
// moved paper is always far apart. Each other colour, and every picture,
// is the page's. A page with a dark design of its own (it was told, by
// `prefers-color-scheme`) has nothing to move. `paper` is the canvas of a
// page that set none.
typedef struct {
    uint32_t paper;
} yonder_dark_t;

// THE PAINT CACHE (YONDER_PERF.md § perf-2): a gradient's tile, a blurred
// shadow's mask and a canvas's smoothed picture (canvas_keep.h), kept
// between paints in 128-pixel blocks and found by the values that make
// them, so a paint copies its part out instead of working it out again. What a paint draws from it is what it draws
// without it, pixel for pixel. One window's, on its one thread: no lock.
typedef struct yonder_paint_cache yonder_paint_cache_t;
// THE BUDGET IS THE SCREEN'S (yonder_paint_cache_budget): what the cache
// keeps is the view's share of each picture, so the most it can want grows
// with the largest the view can be, which is the screen, and the screen is
// asked once, when the cache is made. Never the window's size: that changes
// at every drag, and a budget that shrank with it would evict mid-gesture
// what the next frame wants back. SCREENS of them, because a box can stack
// a view's share of several gradients and shadows (Scratch 2000's panel
// lays four), never more than a SHARE of the machine's installed memory (a
// big panel on a small machine), never less than the FLOOR, and never more
// than the CEILING (a 5K panel is about 450 MiB of it). Installed, not
// free: the budget is set once, and what was free at the first paint says
// nothing a minute later; a make the heap refuses below the budget lets
// go of older entries instead (paint_cache_make).
#define YONDER_PAINT_CACHE_FLOOR   ((size_t)32 << 20)
#define YONDER_PAINT_CACHE_CEILING ((size_t)1 << 30)
#define YONDER_PAINT_CACHE_SCREENS 8
#define YONDER_PAINT_CACHE_SHARE   16   // at most 1/16 of installed memory
// The budget for a screen of `width` x `height` pixels on a machine with
// `memory` bytes installed (0 x 0, or 0 bytes, when not known: the floor).
size_t yonder_paint_cache_budget(uint32_t width, uint32_t height, uint64_t memory);
// An empty cache holding at most `budget` bytes, or NULL for no memory.
yonder_paint_cache_t *yonder_paint_cache_new(size_t budget);
// Every entry let go (another page is shown); the counts kept. NULL: nothing.
void yonder_paint_cache_empty(yonder_paint_cache_t *c);
void yonder_paint_cache_free(yonder_paint_cache_t *c);
// Since the counts last restarted: blocks found (`hits`) and made, blocks
// let go for room, and pictures worked out without the cache because their
// blocks did not fit (what the last two paints used is not let go) or
// found no memory. And what is held now, in bytes and blocks, against the
// budget. All zero for NULL.
typedef struct {
    uint64_t hits, made, evicted, no_room, no_memory;
    uint64_t bytes, entries, budget;
} yonder_paint_cache_counts_t;
yonder_paint_cache_counts_t yonder_paint_cache_counts(const yonder_paint_cache_t *c);
void yonder_paint_cache_counts_restart(yonder_paint_cache_t *c);

// Paints every box that meets `viewport`, canvas first, the page scrolled
// to `scroll` (flow_visit's). `whole` is all of the view `viewport` is a
// part of (equal to it for a whole repaint): the layers' budget is
// measured by its pixels, so a repaint of a part gives a group its layer
// whenever a repaint of the whole would (yonder_paint_layers_refused). `paper` is the canvas when neither the root
// nor the body has a background, colour or picture; `dark`, when not NULL,
// paints the page dark (above) and its paper is the canvas instead. A
// TRANSPARENT paper (flow_alpha 0, a frame's) stays transparent, dark or
// not: its fills draw nothing, so where the page paints nothing what is
// under the paint shows.
// `cache`, when not NULL, keeps what the painter works out between paints
// (above); NULL paints the same pixels, working everything out. `scratch`
// (scratch.h) lends the painter its working buffers; NULL takes each from
// the heap and frees it, the same pixels again.
// The painter's own work a caller may time: building and blurring a
// shadow's mask, and computing a gradient's pixels, or copying either out
// of the cache — the verbs it calls are the caller's to time. When set
// (yonder's paint counts, YONDER_PERF.md) it is told each one's start
// (`begin`) and end; NULL, nothing is told.
typedef enum { YONDER_PAINT_SHADOW, YONDER_PAINT_GRADIENT } yonder_paint_stage_t;
extern void (*yonder_paint_stage)(yonder_paint_stage_t stage, bool begin);
// How many line cuts (flow_line_cut) the painter has worked, since the
// program started: a count the harness holds to the lines painted, not the
// pieces on them.
extern uint64_t yonder_paint_cuts;
// How many boxes the walk has handed the painter, since the program
// started: the record's measure of the walk's own part of a paint.
extern uint64_t yonder_paint_boxes;
// How many filtered, masked or blended groups and backdrops the last
// yonder_paint drew plain: past its budget for layers —
// YONDER_FILTER_AREA_VIEWS times the WHOLE view's pixels, each layer (and
// a mask's captures) charged the pixels it shows in the part painted,
// FILTER.md § 6 — or a layer the verbs refused or found no memory to
// filter. The caller's to name in the record; the verbs count
// what they refuse at the close themselves.
extern uint32_t yonder_paint_layers_refused;
#define YONDER_FILTER_AREA_VIEWS 4

void yonder_paint(const flow_tree_t *tree, os64_gui_rect_t viewport, os64_gui_rect_t whole,
                  flow_point_t scroll,
                  uint32_t paper, const yonder_dark_t *dark, yonder_paint_cache_t *cache,
                  yonder_scratch_t *scratch, const yonder_verbs_t *verbs);

// The same paint of a `viewport` that `cover` draws over (VIDEO.md § 5, The
// paint beneath the picture): nothing before the cover is drawn — not the
// canvas, not the root's backgrounds, nothing the walk emits before it
// (flow_visit_groups_from) — and from the cover on, all as yonder_paint
// draws it. The caller's to have found a cover whose pixels fill the
// viewport. False when the walk never handed the cover over: the viewport
// then holds only what came after it, and the caller paints it again with
// yonder_paint.
bool yonder_paint_from(const flow_tree_t *tree, os64_gui_rect_t viewport, os64_gui_rect_t whole,
                       flow_point_t scroll, uint32_t paper, const yonder_dark_t *dark,
                       yonder_paint_cache_t *cache, yonder_scratch_t *scratch, const yonder_verbs_t *verbs,
                       const flow_box_t *cover);

// THE TOP LAYER (the Fullscreen API's, VIDEO.md § 9): while `element` is
// the fullscreen element, every paint of a tree of its document — a view,
// a part, a tile, a plane's paints over black and over white — paints the
// black backdrop and then that element's boxes alone, in their own order,
// with nothing before or after them in the page's: over everything, and
// neither dimmed nor culled by any of its ancestors' groups (a matrix that
// moves an ancestor off the view moves none of the element's boxes). A
// paint from a cover inside the element starts at the cover; one whose
// cover is outside it is the backdrop alone, and answers false. An element with no box (display none)
// leaves the backdrop. NULL clears it; another document's tree is painted
// as ever. The element is read at every paint, so the caller keeps it
// alive while it is named (yonder holds it: fs_name).
void yonder_paint_set_top(const os64_html_node_t *element);

// How many groups the painter has open now: read by a verb as it draws, so
// a check can hold it to the groups the walk opens round the box it is
// drawing (flow_paint_path's, less those round the top layer's element,
// whose walk does not lay them).
extern int32_t yonder_paint_groups_open;

// One of `box`'s boxes — its border box `rect` (in any coordinates), or
// the padding or content box inside it: the content box layout placed, or
// for a span's piece the style's border and px padding, a percentage
// padding counting as none; TEXT is the border box.
os64_gui_rect_t yonder_box_edge(const flow_box_t *box, os64_gui_rect_t rect, flow_edge_t edge);

// Whether `box`'s visibility lets the painter draw it at all: visible, or
// an SVG root, whose children may be visible inside a hidden one. The
// painter asks it of every box; what is drawn inside a box (a frame's
// document) is drawn only where the box is.
bool yonder_box_visible(const flow_box_t *box);

// A sheet's background layer, one copy of it: where it is and how big, and
// on which axes it repeats (CSS Backgrounds 3 § 3.4–§ 3.9), from layer `l`
// and its ORIGIN box `area`. `iw` x `ih` is the picture's own size, 0 x 0
// for one with none (a gradient), which is then the origin box's. A
// percentage position is of the room the copy leaves, so 100% puts it
// against the far edge and 50% in the middle. False when the copy is
// empty, and nothing is drawn.
typedef struct {
    os64_gui_rect_t at;
    bool repeat_x, repeat_y;
} yonder_tile_t;
bool yonder_background_tile(const flow_layer_t *l, os64_gui_rect_t area, uint32_t iw, uint32_t ih,
                            yonder_tile_t *out);

// The replaced-content painting rectangle, before document/frame offsets.
os64_gui_rect_t yonder_content_rect(const flow_box_t *);

// Where a picture `iw` x `ih` is drawn in its CONTENT box `box`, as its
// style's object-fit and object-position say (CSS Images 3 § 4.5, § 4.6):
// the box itself for fill, or a picture without a size on both axes; its
// own ratio scaled to fit inside the box (contain) or to cover it (cover);
// its own size (none); none if that fits inside the box, else contain
// (scale-down) — placed by the position, a percentage of the room it
// leaves, which is negative where it is bigger than the box. What is
// drawn of it is cut to the box: that is the caller's.
os64_gui_rect_t yonder_object_rect(const flow_style_t *s, os64_gui_rect_t box, uint32_t iw,
                                   uint32_t ih);

// The two tones a bevelled border is drawn in, from its colour.
uint32_t yonder_lighter(uint32_t colour);
uint32_t yonder_darker(uint32_t colour);

#endif
