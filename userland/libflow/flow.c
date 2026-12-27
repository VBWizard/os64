// flow.c — the door: a document, its model and a width in, a laid-out
// tree out (LAYOUT.md § The one door).
//
// Pass 3 works in 26.6 on its own records; what a face reads is built here
// once from them — every rectangle rounded ONCE by the painter's rule, to
// nearest with ties up, and a size as round(end) - round(start) so boxes
// that meet in the layout meet on the glass — with each box's overflow
// rect, a node's first box, and the lists of pictures, controls and
// positioned boxes.
//
// A POSITIONED box (POSITION.md) stays under its parent, so the pre-order
// is still the document's, but it is STACKED — reached from the layers
// and never through its tree ancestors, whose walks skip it — and their
// overflow rects leave it out, and its clip is what its containing blocks
// allow. A box in the flow below full opacity — block-level, or an atom on
// a line, the atom whole — is stacked too (PILE3.md § The blend), and keeps
// its parent's overflow, clip and frame, as one filtered, blended, masked
// or isolated is; so is a transformed one, in a frame of its own.
// A STICKY box is where the flow put it, and the door works out, at each
// scroll, how far to draw it moved (flow_box_doc_offset). So is a SCROLL
// CONTAINER's content, drawn moved back by the container's scroll position,
// which is the one thing a face may change here (flow_scroll_set). So is
// a TRANSFORMED box, with everything in it, drawn through its matrix
// (PILE3.md § Transforms). All three are FRAMES (flow_frame_t): every box
// carries the innermost one that moves it.

#include <math.h>

#include "internal.h"
#include "garb/cascade.h"
#include "os64/fmt.h"

// The public kinds of the block-level boxes are pass 2's, in pass 2's order.
_Static_assert(FLOW_BOX_BLOCK == (int)FB_BLOCK && FLOW_BOX_REPLACED == (int)FB_REPLACED &&
               FLOW_BOX_TABLE == (int)FB_TABLE && FLOW_BOX_CAPTION == (int)FB_CAPTION &&
               FLOW_BOX_COLUMN_GROUP == (int)FB_COLUMN_GROUP &&
               FLOW_BOX_COLUMN == (int)FB_COLUMN && FLOW_BOX_ROW_GROUP == (int)FB_ROW_GROUP &&
               FLOW_BOX_ROW == (int)FB_ROW && FLOW_BOX_CELL == (int)FB_CELL,
               "flow_box_kind_t and f_box_kind_t disagree");

// One step of painting (CSS 2.1 Appendix E): a box's WHOLE two-phase walk,
// or, for a stacking context with members under it, its SELF — its own
// background and borders — and its BODY — everything else of its own —
// with the members of negative z-index between the two. A GROUP — a
// stacking context below full opacity — is bracketed by an OPEN and a
// CLOSE around everything it paints, which a face composites whole. Last
// in each context its OUTLINES: those of every box painted in it
// (Appendix E, step 10).
typedef enum { PART_WHOLE = 0, PART_SELF, PART_BODY, PART_OPEN, PART_CLOSE,
               PART_OUTLINES } LayerPart;

typedef struct {
    const flow_box_t *box;
    LayerPart part;
} Layer;

// A group still open in group_bounds_into's walk: the layer of its OPEN and
// the bounds of what it holds so far.
typedef struct {
    int32_t layer;
    os64_gui_rect_t r;
    bool any;
} FGroupOpen;

// An element whose animations tick (FMotion.ticks; PILE3.md § Animations in
// place): its styles, its boxes, the layer of its group's OPEN or -1 when
// it is no group, and what a tick works before it writes — its style, the
// time it is at, each animation's holds and dropped lists as they were,
// for a tick that is not taken, and whether the tick changed it.
typedef struct {
    FStyled *st;
    flow_box_t **boxes;
    int32_t nboxes;
    int32_t open;
    flow_style_t worked;
    double at;
    FProps *saved;
    bool changed;
} FTick;

typedef struct FReuseSnapshot FReuseSnapshot;

struct flow_tree {
    const os64_html_document_t *doc;
    os64_html_pin_t pin;
    FReuseSnapshot *reuse;
    flow_reuse_stats_t reuse_stats;
    const os64_page_t *model;
    FStyles *styles;
    FBoxes *boxes;
    FLayout *layout;
    FArena arena;           // the public boxes
    flow_box_t *root;
    FMap first;             // node -> its first public box; a pseudo-element's node -> its first box
    const flow_box_t **images, **controls, **positioned, **stacked;
    int32_t nimages, ncontrols, npositioned, nstacked;
    int32_t cap_images, cap_controls, cap_positioned, cap_stacked;
    // The paint order: the root's layers and every stacked box's, as the
    // stacking contexts sort them (stack_build). `stacked` is left in the
    // same order, and `positioned`, the stacked boxes that are positioned,
    // too.
    Layer *layers;
    int32_t nlayers;
    // The stacked boxes an animated element is above (motion_stacked), by
    // their place in `stacked`, in its order: the only ones motion_due's
    // walk of the stacked boxes can find anything due through. Made once
    // with the paint order, since what animates is fixed for a tree's life
    // (a restyle kept in it declines a change of it, FLOW_RESTYLE_MOTION).
    // NULL with `due_all` when there was no memory for it: every stacked
    // box is walked.
    int32_t *due_stacked;
    int32_t ndue_stacked;
    bool due_all;
    // Each scroll container's frame, in tree order: what flow_scroll_set
    // changes, and where a box's `scroller` points.
    flow_frame_t **scrollers;
    int32_t nscrollers, cap_scrollers;
    bool incomplete;
    // The time the page was laid out at (flow_env_t.now_ms): what its
    // animated values are, and what flow_motion_due counts from.
    uint64_t now_ms;
    // The zoom it was laid out at (flow_env_t.zoom): the one the focus
    // ring's widths are measured in (focus_ring), for its ink and for the
    // painter alike, which asks flow_focus_ring of the tree.
    uint32_t zoom;
    // The elements whose animations tick, in document order; the two arenas
    // a tick's lists come from in turn, `live` the one the styles point into
    // (-1 for none: the styles' own); what of the lists' budget a tick may
    // spend — what the layout's left, and what its ticking elements' mixes
    // spent; and the time of the last tick, or the layout's.
    FTick *ticking;
    int32_t nticking;
    // Every group's bounds for a tick's marks and the walk's stack
    // (tick_group_bounds): `tick_bounds_cap` layers each, made at the first
    // tick that marks a group and kept for the rest, so a steady tick
    // allocates nothing for them.
    os64_gui_rect_t *tick_bounds;
    FGroupOpen *tick_open;
    int32_t tick_bounds_cap;
    FArena tick_lists[2];
    int live;
    size_t tick_room;
    uint64_t tick_ms;
    // flow_tree_serial's number, and the last stamp handed a box's `drawn`.
    uint64_t serial, drawn;
    // The lists the restyles kept in this tree have copied (restyle.inc),
    // at most F_RESTYLE_ROOM, and whether that room ran out, after which
    // none is kept and the next layout makes the tree afresh.
    FArena restyle;
    bool restyle_spent;
    // The boxes a kept restyle moved since the layout (move_box):
    // node -> FMoved, in the restyle arena, the offset summed over its
    // moves; their records still say where the layout put them.
    FMap moved;
    int32_t nmoved;
    // The page's extent and each scroll container's range as placement
    // left them, before the stacked and transformed boxes reached past them
    // (reach_stacked, which only grows them): what a restyle kept in place
    // starts from to reach again when a transform moved. NULL ranges with
    // scrollers: none could be kept, and no transform is restyled in place.
    int64_t reach_base_w, reach_base_h;
    flow_point_t *reach_base_ranges;
    // What is pending since the tree was made current (pending.inc,
    // flow_pending): a change-log reader of its own that reads from that
    // version, the version, the verdict so far, and whether a longhand of the
    // transform family is among those pending. NULL reader: nothing can be
    // said, and the verdict is RESTYLE.
    os64_html_reader_t *pending_reader;
    uint64_t pending_version;
    uint8_t pending_verdict;
    bool pending_transforms;
    // Why the verdict is what it is, and the element whose change made it
    // so (flow_pending_t's `why` and `at`), kept with it.
    char pending_why[64], pending_at[80];
};
#define F_RESTYLE_ROOM ((size_t)1 << 20)
// The tree made current at the document's version now (pending.inc).
static void pending_open(flow_tree_t *tree);

// The serials handed out so far: trees are laid out on more than one
// thread.
static uint64_t s_tree_serials;

uint64_t flow_tree_serial(const flow_tree_t *tree)
{
    return tree != NULL ? tree->serial : 0;
}

// What `b` draws inside its own group changed (`own`), and so, wherever
// it is, did what every box it is inside draws: each stamped `stamp`.
// One already stamped with it had its ancestors stamped too.
static void drawn_changed(const flow_box_t *b, bool own, uint64_t stamp)
{
    if (own)
        ((flow_box_t *)b)->drawn = stamp;
    for (const flow_box_t *a = b->parent; a != NULL && a->drawn != stamp; a = a->parent)
        ((flow_box_t *)a)->drawn = stamp;
}

// The document a tree's boxes were built from, whose flat tree
// (internal.h) its walks follow.
static const os64_html_document_t *tree_doc(const flow_tree_t *t)
{
    return t != NULL ? t->doc : NULL;
}

// The node after `c` in a pre-order walk of the flat tree inside `n`,
// going into `c` when `down`; NULL past the last.
static const os64_html_node_t *flat_after(const os64_html_document_t *doc, const os64_html_node_t *n,
                                          const os64_html_node_t *c, bool down)
{
    const os64_html_node_t *k = down ? os64_html_flat_first_child(doc, c) : NULL;
    if (k != NULL)
        return k;
    // Each sibling asked for once: an answer is kept, not asked again.
    for (; c != NULL && c != n; c = f_flat_parent(doc, c)) {
        const os64_html_node_t *next = os64_html_flat_next_sibling(doc, c);
        if (next != NULL)
            return next;
    }
    return NULL;
}

#include "reuse_snapshot.inc"
#include "reuse_match.inc"

typedef struct {
    flow_tree_t *t;
    bool failed;
    // The viewport a sticky box sticks to when no scroll container is
    // nearer: the width laid out at, and the initial containing block's
    // height.
    int32_t view_w, view_h;
    // Each containing block's entry (FPos) to the frame its boxes move
    // with, when there is one; and each scroll container's public box to
    // its own, which its padding box is read from.
    FMap frames, ports;
    // The line the nearest line clamp round the box being built ends at
    // (f_clamp_line), or NULL: public_box marks it.
    const FLine *clamp_end;
    // RELOCATING (a box that only moved, move_box): the public
    // boxes are not made but met again, in the pre-order they were made in,
    // `relocate_next` the first one met; only their geometry is written,
    // and no list, map, clip or frame is made. `ox`, `oy`: what every
    // position is moved by before it is rounded, in 26.6, which is zero for
    // a layout's own build and grows inside a moved box by what it moved
    // since the layout (public_box).
    bool relocate;
    flow_box_t *relocate_next;
    int64_t ox, oy;
} Build;

static int64_t round_px(int64_t v)
{
    int64_t q = (v + 32) / 64;
    return (v + 32) % 64 < 0 ? q - 1 : q;
}

// A face reads whole pixels in int32_t, and a page can reach past that
// (flow_height holds it to INT32_MAX): an edge is held to the range, and a
// size between two edges to INT32_MAX, so what lies past the last pixel
// sits on it rather than wrapping round to the top of the page.
static int32_t edge32(int64_t px)
{
    return px > INT32_MAX ? INT32_MAX : px < INT32_MIN ? INT32_MIN : (int32_t)px;
}

static os64_gui_rect_t rect_from(int64_t x0, int64_t y0, int64_t x1, int64_t y1)
{
    int64_t w = (int64_t)edge32(x1) - edge32(x0), h = (int64_t)edge32(y1) - edge32(y0);
    return (os64_gui_rect_t){edge32(x0), edge32(y0), (int32_t)(w > INT32_MAX ? INT32_MAX : w),
                             (int32_t)(h > INT32_MAX ? INT32_MAX : h)};
}

// A rect from edges, as a bounds' rect is held: each edge to what a
// 32-bit coordinate can say, so a rect that fits — a group 1.5e9 down —
// is where it is; and one too wide for a 32-bit width (a scale that
// reaches past both ends) held to the middle of the range, where any
// view is, rather than cut down to its first edge.
static os64_gui_rect_t held_rect(int64_t x0, int64_t y0, int64_t x1, int64_t y1)
{
    if (x1 - x0 > INT32_MAX) {
        x0 = x0 > INT32_MIN / 2 ? x0 : INT32_MIN / 2;
        x1 = x1 < INT32_MAX / 2 ? x1 : INT32_MAX / 2;
    }
    if (y1 - y0 > INT32_MAX) {
        y0 = y0 > INT32_MIN / 2 ? y0 : INT32_MIN / 2;
        y1 = y1 < INT32_MAX / 2 ? y1 : INT32_MAX / 2;
    }
    return rect_from(x0, y0, x1, y1);
}

// A rect from edges worked in doubles (a matrix's), as rect_from holds
// int64 ones: a whole pixel within a millionth is that pixel, so a sine's
// last bit never grows a rect by one; an extent the caller says is there
// (`wide`, `tall`) is at least the pixel it is in, however thin; and the
// rect is held as held_rect holds one.
static os64_gui_rect_t snapped_rect(double x0, double y0, double x1, double y1, bool wide,
                                    bool tall)
{
    const double snap = 1e-6, lo = INT32_MIN, hi = INT32_MAX;
    x0 = fmax(lo, fmin(hi, floor(x0 + snap)));
    y0 = fmax(lo, fmin(hi, floor(y0 + snap)));
    x1 = fmax(lo, fmin(hi, ceil(x1 - snap)));
    y1 = fmax(lo, fmin(hi, ceil(y1 - snap)));
    if (wide && x1 <= x0)
        x1 = x0 + 1;
    if (tall && y1 <= y0)
        y1 = y0 + 1;
    return held_rect((int64_t)x0, (int64_t)y0, (int64_t)x1, (int64_t)y1);
}

static os64_gui_rect_t rect_of(int64_t x, int64_t y, int64_t w, int64_t h)
{
    return rect_from(round_px(x), round_px(y), round_px(x + w), round_px(y + h));
}

static os64_gui_rect_t join(os64_gui_rect_t a, os64_gui_rect_t b)
{
    int64_t x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
    int64_t x1 = (int64_t)a.x + a.w > (int64_t)b.x + b.w ? (int64_t)a.x + a.w : (int64_t)b.x + b.w;
    int64_t y1 = (int64_t)a.y + a.h > (int64_t)b.y + b.h ? (int64_t)a.y + a.h : (int64_t)b.y + b.h;
    return rect_from(x0, y0, x1, y1);
}

static bool push_list(Build *bd, const flow_box_t ***v, int32_t *n, int32_t *cap,
                      const flow_box_t *box)
{
    if (bd->relocate)
        return true;
    if (*n == *cap) {
        int32_t cap2 = *cap != 0 ? *cap * 2 : 16;
        const flow_box_t **grown = os64_realloc(*v, (size_t)cap2 * sizeof(*grown));
        if (grown == NULL) {
            bd->failed = true;
            return false;
        }
        *v = grown;
        *cap = cap2;
    }
    (*v)[(*n)++] = box;
    return true;
}

static bool is_picture(const os64_html_node_t *n)
{
    if (n == NULL || n->kind != OS64_HTML_ELEMENT || n->ns != OS64_HTML_NS_HTML)
        return false;
    if (n->tag == OS64_HTML_TAG_IMG)
        return true;
    const os64_html_attr_t *type = os64_html_attr(n, "type");
    return n->tag == OS64_HTML_TAG_INPUT && type != NULL && f_eq_nocase(type->value, "image");
}

// A new public box, attached under `parent` after `*last`, and recorded as
// its node's first box — and as a picture or a control — when it is one.
static flow_box_t *add(Build *bd, flow_box_t *parent, flow_box_t **last, flow_box_kind_t kind,
                       const os64_html_node_t *node, const flow_style_t *style)
{
    if (bd->failed)
        return NULL;
    if (bd->relocate) {
        // The box met again where it was made: one of another kind there is
        // a tree that is not the one these records built, and no move.
        flow_box_t *b = bd->relocate_next != NULL ? bd->relocate_next
                      : parent == NULL ? NULL
                      : (flow_box_t *)(*last != NULL ? (*last)->next : parent->first);
        bd->relocate_next = NULL;
        if (b == NULL || b->kind != kind) {
            bd->failed = true;
            return NULL;
        }
        if (parent != NULL)
            *last = b;
        return b;
    }
    flow_box_t *b = f_arena_alloc(&bd->t->arena, sizeof(*b));
    if (b == NULL) {
        bd->failed = true;
        return NULL;
    }
    // A pseudo-element's synthetic node never leaves libflow: its box names
    // the element it is made for, and its style is still its own.
    const os64_html_node_t *styled_by = node;
    garb_pseudo_t pseudo = f_pseudo_of(node);
    if (pseudo != GARB_PSEUDO_NONE)
        node = f_pseudo_origin(node);
    b->kind = kind;
    b->node = node;
    b->pseudo = (uint8_t)pseudo;
    b->style = style;
    b->link = b->control = b->scroller = -1;
    b->parent = parent;
    // Transparent: its element's opacity, or an ancestor's, is 0; a box
    // with no element of its own is as its parent is.
    const os64_html_node_t *e = styled_by;
    while (e != NULL && e->kind != OS64_HTML_ELEMENT)
        e = f_flat_parent(tree_doc(bd->t), e);
    const FStyled *st = e != NULL ? f_style_of(bd->t->styles, e) : NULL;
    b->unpainted = st != NULL ? st->transparent : parent != NULL && parent->unpainted;
    b->fixed = parent != NULL && parent->fixed;
    // A scroll container's content is in its scroll; everything else is in
    // the frame its parent is in.
    b->frame = parent == NULL ? NULL
             : parent->scroller >= 0 ? bd->t->scrollers[parent->scroller] : parent->frame;
    if (parent != NULL) {
        if (*last != NULL)
            (*last)->next = b;
        else
            parent->first = b;
        *last = b;
    }
    if (node != NULL && pseudo == GARB_PSEUDO_NONE && f_map_get(&bd->t->first, node) == NULL) {
        if (!f_map_put(&bd->t->first, node, b)) {
            bd->failed = true;
            return b;
        }
        if (is_picture(node))
            push_list(bd, &bd->t->images, &bd->t->nimages, &bd->t->cap_images, b);
    }
    // A pseudo-element's own node is the key to its first box, which the
    // motion asks after when the pseudo-element animates (motion_seen); no
    // node from outside libflow can name it.
    const os64_html_node_t *own = styled_by != NULL && styled_by->kind == OS64_HTML_TEXT ? styled_by->parent
                                                                                       : styled_by;
    if (pseudo != GARB_PSEUDO_NONE && f_map_get(&bd->t->first, own) == NULL &&
        !f_map_put(&bd->t->first, own, b))
        bd->failed = true;
    return b;
}

// ── Clipping (CSS Overflow 3) ───────────────────────────────────────────

// What a box's ancestors let it draw: on each axis either everything, or
// the span where their clipping padding boxes meet.
typedef struct {
    os64_gui_rect_t r;
    bool x, y;          // clipped on that axis
} Clip;

static const Clip kNoClip = {{0, 0, 0, 0}, false, false};

// A clip as a rectangle: an axis nothing clips is as wide as a rectangle
// can say.
static os64_gui_rect_t clip_rect(Clip c)
{
    os64_gui_rect_t r = c.r;
    if (!c.x) {
        r.x = INT32_MIN / 2;
        r.w = INT32_MAX;
    }
    if (!c.y) {
        r.y = INT32_MIN / 2;
        r.h = INT32_MAX;
    }
    return r;
}

// A box's clip: what `c` says, and, in a frame, clipped as well when
// something outside the frame clips (flow_frame_t.clip), which
// flow_box_doc_clip meets with this one.
static void set_clip(flow_box_t *b, Clip c)
{
    b->clipped = c.x || c.y || (b->frame != NULL && b->frame->clipped);
    if (b->clipped)
        b->clip = clip_rect(c);
}

// A box's clip as a build writes it: a box met again in a move keeps its
// own, since nothing in a moved box clips (move_blocked) and its
// containing blocks, which clip it from outside, did not move.
static void build_clip(const Build *bd, flow_box_t *b, Clip c)
{
    if (!bd->relocate)
        set_clip(b, c);
}

static void meet_axis(int32_t *at, int32_t *len, int32_t other_at, int32_t other_len)
{
    int64_t a0 = *at > other_at ? *at : other_at;
    int64_t a1 = (int64_t)*at + *len < (int64_t)other_at + other_len ? (int64_t)*at + *len
                                                                    : (int64_t)other_at + other_len;
    *at = (int32_t)a0;
    *len = (int32_t)(a1 > a0 ? a1 - a0 : 0);
}

static Clip inner_clip(const FBox *src, Clip c);
static Clip content_clip(const FBox *b);

static bool is_sticky(const FBox *b)
{
    return b->positioned && !b->out_of_flow && b->style->position == FLOW_POSITION_STICKY;
}

// What a box may draw into, walked up rather than handed down: the clip
// its tree parent hands its content, or, out of flow, what its containing
// block hands its — an inline's being its home's, since an inline clips
// nothing. Only an out-of-flow box asks: every other box is handed its
// parent's by the build, which is the same answer.
static Clip outer_clip(const FBox *b)
{
    if (b->out_of_flow) {
        const FPos *cb = b->pos != NULL ? b->pos->cb : NULL;
        if (cb == NULL)
            return kNoClip;
        return content_clip(cb->kind == FP_BOX ? cb->box : cb->home);
    }
    return b->parent != NULL ? content_clip(b->parent) : kNoClip;
}

// What clips a frame from outside does not move with it, so it is the
// frame's (flow_frame_t.clip): what a sticky or transformed box hands its
// content is only what clips inside it, and a scroll container hands its
// content nothing.
static Clip content_clip(const FBox *b)
{
    if (f_box_scrolls(b))
        return kNoClip;
    return inner_clip(b, is_sticky(b) || b->transformed ? kNoClip : outer_clip(b));
}

// An absolute/fixed rectangle clips its own painting and descendants,
// intersecting the clip inherited through its containing-block chain.
static Clip legacy_clip(const FBox *src, Clip c)
{
    if (!src->out_of_flow || !src->style->legacy_clip_set) return c;
    const flow_length_t *sides = src->style->legacy_clip;
    int64_t top = sides[FLOW_TOP].kind == FLOW_LENGTH_AUTO ? 0 : sides[FLOW_TOP].value;
    int64_t left = sides[FLOW_LEFT].kind == FLOW_LENGTH_AUTO ? 0 : sides[FLOW_LEFT].value;
    int64_t right = sides[FLOW_RIGHT].kind == FLOW_LENGTH_AUTO ? src->w : sides[FLOW_RIGHT].value;
    int64_t bottom = sides[FLOW_BOTTOM].kind == FLOW_LENGTH_AUTO ? src->h : sides[FLOW_BOTTOM].value;
    os64_gui_rect_t rect = rect_of(src->x+left,src->y+top,right > left ? right-left : 0,bottom > top ? bottom-top : 0);
    if (c.x) meet_axis(&c.r.x,&c.r.w,rect.x,rect.w);
    else { c.r.x = rect.x;c.r.w = rect.w; }
    if (c.y) meet_axis(&c.r.y,&c.r.h,rect.y,rect.h);
    else { c.r.y = rect.y;c.r.h = rect.h; }
    c.x = c.y = true;
    return c;
}

static Clip inner_clip(const FBox *src, Clip c)
{
    c = legacy_clip(src,c);
    bool x = f_box_clips(src, true), y = f_box_clips(src, false);
    if (!x && !y)
        return c;
    os64_gui_rect_t pad = rect_of(src->x + src->border[FLOW_LEFT], src->y + src->border[FLOW_TOP],
                                  src->w - src->border[FLOW_LEFT] - src->border[FLOW_RIGHT],
                                  src->h - src->border[FLOW_TOP] - src->border[FLOW_BOTTOM]);
    if (x) {
        if (c.x)
            meet_axis(&c.r.x, &c.r.w, pad.x, pad.w);
        else
            c.r.x = pad.x, c.r.w = pad.w;
        c.x = true;
    }
    if (y) {
        if (c.y)
            meet_axis(&c.r.y, &c.r.h, pad.y, pad.h);
        else
            c.r.y = pad.y, c.r.h = pad.h;
        c.y = true;
    }
    return c;
}

// ── Sticky boxes (CSS Position 3 § 3.4) ─────────────────────────────────

static bool map_put(Build *bd, FMap *map, const void *key, void *val)
{
    if (bd->relocate)
        return true;
    if (!f_map_put(map, key, val))
        bd->failed = true;
    return !bd->failed;
}

// A box's padding box, in its own coordinates.
static os64_gui_rect_t padding_box(const FBox *src)
{
    return rect_of(src->x + src->border[FLOW_LEFT], src->y + src->border[FLOW_TOP],
                   src->w - src->border[FLOW_LEFT] - src->border[FLOW_RIGHT],
                   src->h - src->border[FLOW_TOP] - src->border[FLOW_BOTTOM]);
}

// How far a box whose edges are [b0, b1] along an axis may move and stay
// inside [c0, c1] with its margins m0 and m1 outside it: [lo, hi], each
// held to 0 on the side the box already reaches past.
static void room(int64_t b0, int64_t b1, int64_t m0, int64_t m1, int64_t c0, int64_t c1,
                 int32_t *lo, int32_t *hi)
{
    int64_t l = round_px(c0 - (b0 - m0)), h = round_px(c1 - (b1 + m1));
    *lo = l > 0 ? 0 : edge32(l);
    *hi = h < 0 ? 0 : edge32(h);
}

// The frames that move and that `s`'s frame is worked from, added to
// `seen[0..n)` once each; F_FRAME_DEPS + 1 once there are more than that.
static int32_t reach(const flow_frame_t *s, const flow_frame_t **seen, int32_t n)
{
    for (s = s != NULL ? s->mover : NULL; s != NULL && n <= F_FRAME_DEPS;
         s = s->outer != NULL ? s->outer->mover : NULL) {
        for (int32_t i = 0; i < n; i++)
            if (seen[i] == s)
                return n;       // it is here, and so is everything it needs
        seen[n++] = s;
        if (s->port != NULL)
            n = reach(s->port->frame, seen, n);
    }
    return n;
}

// The frame a sticky box is drawn moved by. Its scrollport is the nearest
// scroll container above it, found along the public parents, which go on
// past an inline-block's edge where the box tree's stop. Its containing
// block is its parent's content box — a cell's, its table's — reaching as
// far down as the content does when the parent scrolls
// (sticky_reach_scrolled); a block-level box fills its containing block
// across, margins and all, so only a cell can move sideways.
static const flow_frame_t *sticky_new(Build *bd, const FBox *src, const flow_box_t *b, Clip clip)
{
    flow_frame_t *st = f_arena_alloc(&bd->t->arena, sizeof(*st));
    if (st == NULL) {
        bd->failed = true;
        return NULL;
    }
    st->kind = F_FRAME_STICKY;
    st->box = b;
    st->outer = b->frame;
    st->clips = clip.x || clip.y;
    st->clip = clip_rect(clip);
    st->clipped = st->clips || (st->outer != NULL && st->outer->clipped);
    st->view_w = bd->view_w;
    st->view_h = bd->view_h;
    for (const flow_box_t *a = b->parent; a != NULL && st->port == NULL; a = a->parent) {
        const FBox *port = f_map_get(&bd->ports, a);
        if (port != NULL) {
            st->port = a;
            st->port_rect = padding_box(port);
        }
    }
    const flow_frame_t *seen[F_FRAME_DEPS + 1];
    int32_t n = reach(st->outer, seen, 0);
    if (st->port != NULL)
        n = reach(st->port->frame, seen, n);
    st->moves = n < F_FRAME_DEPS;
    st->mover = st->moves ? st : st->outer != NULL ? st->outer->mover : NULL;
    if (!st->moves)
        return st;
    int64_t pw = st->port != NULL ? st->port_rect.w : st->view_w;
    int64_t ph = st->port != NULL ? st->port_rect.h : st->view_h;
    const flow_style_t *s = src->style;
    for (int k = 0; k < 4; k++) {
        st->has[k] = s->inset[k].kind != FLOW_LENGTH_AUTO;
        int64_t base = (k == FLOW_TOP || k == FLOW_BOTTOM ? ph : pw) * 64;
        st->inset[k] = st->has[k] ? edge32(round_px(f_len(s->inset[k], base))) : 0;
    }
    const FBox *cb = src->parent;
    while (src->kind == FB_CELL && cb != NULL && cb->kind != FB_TABLE)
        cb = cb->parent;
    if (cb == NULL)
        return st;      // the root: nothing to stay inside, so it stays
    int64_t cx0 = cb->x + cb->border[FLOW_LEFT] + cb->padding[FLOW_LEFT];
    int64_t cx1 = cb->x + cb->w - cb->border[FLOW_RIGHT] - cb->padding[FLOW_RIGHT];
    int64_t cy0 = cb->y + cb->border[FLOW_TOP] + cb->padding[FLOW_TOP];
    int64_t cy1 = cb->y + cb->h - cb->border[FLOW_BOTTOM] - cb->padding[FLOW_BOTTOM];
    int64_t mt = 0, mb = 0;
    if (src->kind == FB_CELL) {
        room(src->x, src->x + src->w, 0, 0, cx0, cx1, &st->lo[0], &st->hi[0]);
    } else {
        // A vertical margin's `auto` is 0; a percentage is of the width.
        mt = f_len(s->margin[FLOW_TOP], cx1 - cx0);
        mb = f_len(s->margin[FLOW_BOTTOM], cx1 - cx0);
    }
    room(src->y, src->y + src->h, mt, mb, cy0, cy1, &st->lo[1], &st->hi[1]);
    if (src->kind != FB_CELL && f_box_scrolls(cb)) {
        st->cb_scrolls = true;
        st->room_down = edge32(round_px(cy1 - (src->y + src->h + mb)));
    }
    return st;
}

// A sticky box whose containing block is a scroll container may move as
// far down as that container's content reaches, which is its foot plus
// how far it scrolls: known once every box is built. A box also
// transformed has its sticky frame outside its transform one.
static void sticky_reach_scrolled(flow_tree_t *t)
{
    for (int32_t i = 0; i < t->npositioned; i++) {
        const flow_box_t *p = t->positioned[i];
        flow_frame_t *st = (flow_frame_t *)p->frame;
        if (st != NULL && st->kind == F_FRAME_TRANSFORM && st->box == p)
            st = (flow_frame_t *)st->outer;
        if (st == NULL || st->kind != F_FRAME_STICKY || st->box != p || !st->cb_scrolls ||
            st->outer == NULL || st->outer->kind != F_FRAME_SCROLL)
            continue;
        int64_t h = (int64_t)st->room_down + st->outer->range.y;
        st->hi[1] = h < 0 ? 0 : edge32(h);
    }
}

// ── Transforms (CSS Transforms 1 § 3, 2 § 6) ─────────────────────────────

static long double power_of_two(int e);

// A transform list is composed in long double. A matrix entry's magnitude
// is the PRODUCT of its factors', so a list's way can leave a double —
// 21 scale(1e15) are 1e315 — and dividing the whole matrix down cannot
// save it: what one column grows by, the next does not, and the spread
// underflows instead. Held to the domain (values.h), each function grows
// an entry at most 1e31-fold — four of its largest entry, 1e15px at the
// largest zoom in 26.6, with a move of up to 2^32 — so a list's 64, the
// individual three and the origin's moves stay under 1e2100, where a long
// double holds them (to 1e4932). The domain bounds how large a number is,
// not how small: tiny ones may multiply past a long double's smallest, to
// 0, and a w lost so leaves the box upright (the narrowing, below). Each
// product and sum rounds to 64 bits, which is past a browser's doubles and
// is the numeric contract (PILE3.md § Transforms, the painter, Booked).

// a · b, column-major.
static void mat_mul(long double out[16], const long double a[16], const double b[16])
{
    long double r[16];
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 4; k++) {
            long double s = 0;
            for (int i = 0; i < 4; i++)
                s += a[i * 4 + k] * b[c * 4 + i];
            r[c * 4 + k] = s;
        }
    os64_memcpy(out, r, sizeof(r));
}

// m · T(x, y, z): a translation applied before m.
static void mat_translate(long double m[16], double x, double y, double z)
{
    double v[3] = {x, y, z};
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < 3; i++)
            m[12 + k] += m[i * 4 + k] * v[i];
}

// A tail of an animation's mix (FLOW_FN_BLEND) multiplied out, each
// function T(x, y) · its matrix, the translations' percentages of the box
// `w` by `h` — or, for a blend the tail holds, an animation underneath
// having made it, that blend's own matrix (f_blend_matrix), worked out as
// the painter works it: in doubles, the arithmetic of the mix it goes into
// (f_matrix_mix).
void f_tail_matrix(const flow_transform_t *f, int32_t n, int64_t w, int64_t h, double out[16])
{
    os64_memset(out, 0, 16 * sizeof(double));
    out[0] = out[5] = out[10] = out[15] = 1;
    for (int32_t i = 0; i < n; i++) {
        double one[16], r[16];
        if (f[i].fn == FLOW_FN_BLEND && f[i].blend != NULL) {
            f_blend_matrix(&f[i], w, h, one);
        } else {
            os64_memcpy(one, f[i].m, sizeof(one));
            double tx = (double)f_len(f[i].x, w), ty = (double)f_len(f[i].y, h);
            for (int k = 0; k < 4; k++)
                one[12 + k] += tx * one[k] + ty * one[4 + k];
        }
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++) {
                double s = 0;
                for (int j = 0; j < 4; j++)
                    s += out[j * 4 + k] * one[c * 4 + j];
                r[c * 4 + k] = s;
            }
        os64_memcpy(out, r, sizeof(r));
    }
}

void f_blend_matrix(const flow_transform_t *f, int64_t w, int64_t h, double out[16])
{
    double a[16], b[16];
    f_tail_matrix(f->blend->from, f->blend->nfrom, w, h, a);
    f_tail_matrix(f->blend->to, f->blend->nto, w, h, b);
    if (!f_matrix_mix(a, b, f->blend->t, out))
        os64_memcpy(out, f->blend->t < 0.5 ? a : b, 16 * sizeof(double));
}

// m · T(the function's x, y) · its matrix, a percentage of the border box
// `w` by `h` — or, for an animation's mix of two tails, the mix's matrix
// (f_blend_matrix).
static void mat_fn(long double m[16], const flow_transform_t *f, int64_t w, int64_t h)
{
    if (f->fn == FLOW_FN_BLEND && f->blend != NULL) {
        double mix[16];
        f_blend_matrix(f, w, h, mix);
        mat_mul(m, m, mix);
        return;
    }
    mat_translate(m, (double)f_len(f->x, w), (double)f_len(f->y, h), 0);
    mat_mul(m, m, f->m);
}

void f_transform_matrix(const flow_style_t *s, int64_t x, int64_t y, int64_t w, int64_t h,
                        double out[16])
{
    // Composed in long double, narrowed once, so how far outside a double
    // the way goes does not matter: 21 scaleX(1e15) before 21
    // scaleX(1e-15) is the identity.
    long double m[16] = {0};
    m[0] = m[5] = m[10] = m[15] = 1;
    double ox = (double)(x + f_len(s->transform_origin[0], w));
    double oy = (double)(y + f_len(s->transform_origin[1], h));
    double oz = s->transform_origin_z;
    mat_translate(m, ox, oy, oz);
    if (s->translate != NULL)
        mat_fn(m, s->translate, w, h);
    if (s->rotate != NULL)
        mat_fn(m, s->rotate, w, h);
    if (s->scale != NULL)
        mat_fn(m, s->scale, w, h);
    for (int32_t i = 0; i < s->ntransform; i++)
        mat_fn(m, &s->transform[i], w, h);
    mat_translate(m, -ox, -oy, -oz);
    // Narrowed as it is where a double holds it, so an ordinary matrix
    // keeps w = 1 to the bit; otherwise divided by its largest entry's
    // power of two first, which every reader allows — the matrix is
    // homogeneous, and each divides by w. An entry too small for a double
    // beside the largest is lost, to 0: a w lost so is no longer flat, and
    // the box is drawn upright (the numeric contract, above).
    // Only a finite entry sets the power of two: an animation's tail,
    // multiplied out in doubles (f_tail_matrix), may hand in an infinity,
    // which stays one, and a matrix holding one is never drawn through.
    long double big = 0;
    for (int i = 0; i < 16; i++) {
        long double a = m[i] < 0 ? -m[i] : m[i];
        big = a - a == 0 && a > big ? a : big;
    }
    int shift = 0;
    if (big >= 0x1p+1001L || (big != 0 && big < 0x1p-1000L)) {
        // The power of two at or below `big`.
        while (big >= 0x1p+64L) { big *= 0x1p-64L; shift += 64; }
        while (big < 1) { big *= 0x1p+64L; shift -= 64; }
        while (big >= 2) { big *= 0.5L; shift++; }
    }
    // In two halves: a subnormal long double's shift is past -16383, whose
    // power of two no long double holds, where each half's is.
    long double by = power_of_two(-shift / 2), by2 = power_of_two(-shift + shift / 2);
    for (int i = 0; i < 16; i++)
        out[i] = (double)(m[i] * by * by2);
}

// A move in 26.6 as whole pixels, held to what a point says; one that is
// not a number — a matrix an animation's tail multiplied out past a double
// (f_transform_matrix) — moves nothing.
static int32_t move_px(double d)
{
    if (!(d == d))
        return 0;
    return edge32(round_px((int64_t)fmax(fmin(d, 4e18), -4e18)));
}

// What a transform frame draws, from its style `s` and the border box it
// keeps: its matrix, and what it is drawn as. Drawn flat, the point (x, y)
// goes where the matrix sends (x, y, 0), over w (Transforms 2 § 4); `by` is
// how far that moves the transform-origin. A layout fills it, and so does a
// tick (flow_motion_tick), which is how the two agree to the bit.
static void transform_fill(flow_frame_t *f, const flow_style_t *s)
{
    int64_t x = f->box_x, y = f->box_y, w = f->box_w, h = f->box_h;
    double *m = f->matrix;
    f_transform_matrix(s, x, y, w, h, m);
    double ox = (double)(x + f_len(s->transform_origin[0], w));
    double oy = (double)(y + f_len(s->transform_origin[1], h));
    double tx = m[0] * ox + m[4] * oy + m[12], ty = m[1] * ox + m[5] * oy + m[13];
    double tw = m[3] * ox + m[7] * oy + m[15];
    // Behind the eye a point is not drawn at all, nor moved.
    double dx = tw > 0 ? tx / tw - ox : 0, dy = tw > 0 ? ty / tw - oy : 0;
    f->by = (flow_point_t){move_px(dx), move_px(dy)};
    // FLAT, as a flat drawing shows it: x' = (m0 x + m4 y + m12) / w, w =
    // m3 x + m7 y + m15, divides everywhere by the same w > 0 when m3 = m7
    // = 0 — an affine map, in pixels with the 26.6 translation taken down.
    // Exactly 0: every function but perspective() and matrix3d() keeps the
    // w row (0, 0, 0, 1), and so does their product, its 0s to the bit. A
    // TRANSLATION besides when what it does to x and y, w divided out, is
    // exactly the identity — every turn by whole quarters, rotate(0),
    // scale(1) and skew(0) are exact (motion.c's quarters), so nothing is
    // taken for one that is not: a deliberate 9e-10 shear is drawn.
    bool flat = m[3] == 0 && m[7] == 0 && m[15] > 0 && isfinite(m[15]);
    bool moves = flat && m[0] / m[15] == 1 && m[5] / m[15] == 1 && m[1] == 0 && m[4] == 0;
    f->upright = !flat;
    f->through = flat && !moves;
    os64_memset(f->affine, 0, sizeof(f->affine));
    if (f->through) {
        double w = m[15];
        double a[6] = {m[0] / w, m[1] / w, m[4] / w, m[5] / w, m[12] / w / 64, m[13] / w / 64};
        for (int i = 0; i < 6; i++)
            f->through = f->through && isfinite(a[i]);
        os64_memcpy(f->affine, a, sizeof(a));
        if (!f->through)
            f->upright = true;          // what cannot be worked out is drawn upright
    }
}

// A transformed box's frame, its border box at (x, y), `w` by `h` in 26.6:
// it and everything in it are drawn through its matrix (transform_fill),
// and `clip`, what clips it from outside, stays where it is.
static const flow_frame_t *transform_new(Build *bd, const flow_style_t *s, int64_t x, int64_t y,
                                         int64_t w, int64_t h, const flow_box_t *b, Clip clip)
{
    flow_frame_t *f = f_arena_alloc(&bd->t->arena, sizeof(*f));
    if (f == NULL) {
        bd->failed = true;
        return NULL;
    }
    f->kind = F_FRAME_TRANSFORM;
    f->box = b;
    f->moves = true;
    f->mover = f;
    f->outer = b->frame;
    f->clips = clip.x || clip.y;
    f->clip = clip_rect(clip);
    f->clipped = f->clips || (f->outer != NULL && f->outer->clipped);
    f->box_x = x;
    f->box_y = y;
    f->box_w = w;
    f->box_h = h;
    transform_fill(f, s);
    return f;
}

// Whether a box moves in a transform frame of its own: its element is
// transformed (FBox.transformed), and it is not an inline-block's content,
// which its atom's moves.
static bool own_transform(const FBox *src, const flow_box_t *b)
{
    return src->transformed && (b->parent == NULL || b->parent->kind != FLOW_BOX_ATOMIC);
}

// What a box's own frame is: an out-of-flow box moves with its containing
// block, every other with its parent (add), and a sticky or transformed
// box with itself, `clip` being what clips it from outside — a box both
// sticky and transformed, its transform frame inside its sticky one; a
// scroll container is remembered for the sticky boxes inside it. False on
// no memory.
static bool frame_box(Build *bd, const FBox *src, flow_box_t *b, Clip clip)
{
    // A moved box keeps its frames; its own transform's border box moves
    // with it, and the matrix is worked again from there.
    if (bd->relocate) {
        flow_frame_t *f = (flow_frame_t *)b->frame;
        if (own_transform(src, b) && f != NULL && f->box == b && f->kind == F_FRAME_TRANSFORM) {
            f->box_x = bd->ox + src->x;
            f->box_y = bd->oy + src->y;
            transform_fill(f, src->style);
        }
        return true;
    }
    if (src->out_of_flow) {
        const FPos *cb = src->pos != NULL ? src->pos->cb : NULL;
        b->frame = cb != NULL ? f_map_get(&bd->frames, cb) : NULL;
    }
    if (is_sticky(src)) {
        b->frame = sticky_new(bd, src, b, clip);
        if (b->frame == NULL)
            return false;
        clip = kNoClip;
    }
    if (own_transform(src, b)) {
        b->frame = transform_new(bd, src->style, bd->ox + src->x, bd->oy + src->y, src->w, src->h, b, clip);
        if (b->frame == NULL)
            return false;
    }
    if (f_box_scrolls(src))
        return map_put(bd, &bd->ports, b, (void *)src);
    return true;
}

// A scroll container's frame: its content is drawn moved back by `at`,
// starting at 0,0, and `in` — the clip it hands its content — is what
// clips that content from outside. Its `range` grows as its content is
// built (scroll_reach).
static flow_frame_t *scroll_new(Build *bd, const FBox *src, flow_box_t *b, Clip in)
{
    flow_frame_t *f = f_arena_alloc(&bd->t->arena, sizeof(*f));
    flow_tree_t *t = bd->t;
    if (f != NULL && t->nscrollers == t->cap_scrollers) {
        int32_t cap2 = t->cap_scrollers != 0 ? t->cap_scrollers * 2 : 16;
        flow_frame_t **grown = os64_realloc(t->scrollers, (size_t)cap2 * sizeof(*grown));
        if (grown == NULL)
            f = NULL;
        else
            t->scrollers = grown, t->cap_scrollers = cap2;
    }
    if (f == NULL) {
        bd->failed = true;
        return NULL;
    }
    f->kind = F_FRAME_SCROLL;
    f->box = b;
    f->moves = true;
    f->mover = f;
    f->outer = b->frame;
    f->clips = in.x || in.y;
    f->clip = clip_rect(in);
    f->clipped = f->clips || (f->outer != NULL && f->outer->clipped);
    f->pad = padding_box(src);
    f->index = t->nscrollers;
    t->scrollers[t->nscrollers++] = f;
    b->scroller = f->index;
    return f;
}

// A scroll container's range grown to reach `right` and `bottom`: its
// scrollable overflow (CSS Overflow 3 § 2.2) is everything of its content,
// and how far that reaches past its padding box is how far it can scroll.
// What is left of or above the padding box cannot be scrolled to.
static void scroll_reach(flow_frame_t *f, int64_t right, int64_t bottom)
{
    int64_t dx = right - ((int64_t)f->pad.x + f->pad.w);
    int64_t dy = bottom - ((int64_t)f->pad.y + f->pad.h);
    if (dx > f->range.x)
        f->range.x = edge32(dx);
    if (dy > f->range.y)
        f->range.y = edge32(dy);
}

// `r` met with `c` on the axes `c` holds; empty when they do not meet.
static os64_gui_rect_t cut_to(os64_gui_rect_t r, os64_gui_rect_t c)
{
    meet_axis(&r.x, &r.w, c.x, c.w);
    meet_axis(&r.y, &r.h, c.y, c.h);
    return r;
}

static os64_gui_rect_t moved(os64_gui_rect_t r, int64_t dx, int64_t dy);
static os64_gui_rect_t meet(os64_gui_rect_t a, os64_gui_rect_t b);
static os64_gui_rect_t affine_bounds(const double m[6], os64_gui_rect_t r);

// The page's extent grown to reach (right, bottom), in pixels.
static void page_reach(flow_tree_t *t, int64_t right, int64_t bottom)
{
    if (right * 64 > t->layout->width)
        t->layout->width = right * 64;
    if (bottom * 64 > t->layout->height)
        t->layout->height = bottom * 64;
}

// The positioned boxes a scroll container's content holds, which its own
// walk leaves out — a relative box in its flow, a box its content is the
// containing block of, and either inside a sticky or transformed box in it
// — reach as far as what of them can be SEEN: their overflow rects, cut by
// every clip between them and the container — their own, and each sticky
// or transform frame's on the way out — but not the container's, which is
// what scrolling reaches past. Sticky boxes are counted where the flow put
// them, as the content is; a transformed box where its frame draws it,
// moved or through its matrix — the bounds of its corners there (Transforms
// 1 § 3). So a stacked box a transform moves reaches
// too, and outside every scroll container it reaches the page's extent
// (flow_width, flow_height) — unless it is fixed to the viewport, which the
// page is never scrolled to reach.
static void reach_stacked(flow_tree_t *t)
{
    for (int32_t i = 0; i < t->nstacked; i++) {
        const flow_box_t *p = t->stacked[i];
        os64_gui_rect_t r = p->clipped ? cut_to(p->overflow, p->clip) : p->overflow;
        bool transformed = false;
        const flow_frame_t *f = p->frame;
        for (; f != NULL && f->kind != F_FRAME_SCROLL; f = f->outer) {
            if (f->kind == F_FRAME_TRANSFORM) {
                r = f->through ? affine_bounds(f->affine, r) : moved(r, f->by.x, f->by.y);
                transformed = true;
            }
            if (f->clips)
                r = cut_to(r, f->clip);
        }
        if ((!p->positioned && !transformed) || r.w <= 0 || r.h <= 0)
            continue;
        int64_t right = (int64_t)r.x + r.w, bottom = (int64_t)r.y + r.h;
        if (f != NULL) {
            scroll_reach(t->scrollers[f->index], right, bottom);
        } else if (transformed && !p->fixed) {
            page_reach(t, right, bottom);
        }
    }
    // The root is no stacked box, being the first context already, but
    // its transform moves the whole page: what it holds reaches the page's
    // extent moved as well as where layout counted it. (It is never fixed:
    // `position` on the root is laid out in the flow, POSITION.md § Booked.)
    const flow_box_t *root = t->root;
    if (root != NULL && root->frame != NULL && root->frame->box == root &&
        root->frame->kind == F_FRAME_TRANSFORM) {
        const flow_frame_t *f = root->frame;
        os64_gui_rect_t r = f->through ? affine_bounds(f->affine, root->overflow)
                                       : moved(root->overflow, f->by.x, f->by.y);
        if (r.w > 0 && r.h > 0)
            page_reach(t, (int64_t)r.x + r.w, (int64_t)r.y + r.h);
    }
}

int32_t flow_shadow_blur_reach(int32_t blur)
{
    int64_t r = 3 * (int64_t)(blur > 0 ? blur / 2 : 0);
    return (int32_t)(r < INT32_MAX ? r : INT32_MAX);
}

static bool meets(os64_gui_rect_t a, os64_gui_rect_t b);
static os64_gui_rect_t grown(os64_gui_rect_t r, const int32_t d[4]);

void flow_filter_list_reach(const flow_filter_t *list, int32_t n, int32_t out[4])
{
    int64_t reach[4] = {0, 0, 0, 0};
    for (int32_t i = 0; i < n; i++)
        if (list[i].fn == FLOW_FILTER_URL)
            n = 0;
    for (int32_t i = 0; i < n; i++) {
        const flow_filter_t *f = &list[i];
        if (f->fn != FLOW_FILTER_BLUR && f->fn != FLOW_FILTER_DROP_SHADOW)
            continue;
        int32_t most = 2 * FLOW_FILTER_BLUR_MAX;
        int32_t grow = flow_shadow_blur_reach(f->shadow.blur < most ? f->shadow.blur : most);
        if (f->fn == FLOW_FILTER_BLUR) {
            for (int k = 0; k < 4; k++)
                reach[k] += grow;
            continue;
        }
        // What came before, cast by the offsets and blurred, under it: a
        // side grows only where the shadow passes it.
        int64_t x = f->shadow.x, y = f->shadow.y;
        int64_t side[4] = {grow - y, grow + x, grow + y, grow - x};
        for (int k = 0; k < 4; k++)
            reach[k] += side[k] > 0 ? side[k] : 0;
    }
    for (int k = 0; k < 4; k++)
        out[k] = (int32_t)(reach[k] < INT32_MAX / 4 ? reach[k] : INT32_MAX / 4);
}

void flow_filter_reach(const flow_box_t *box, int32_t out[4])
{
    const flow_style_t *s = box->style;
    flow_filter_list_reach(s->filter, f_group_filter(s, f_atom(box)) ? s->nfilter : 0, out);
}

os64_gui_rect_t flow_backdrop_damage(const flow_tree_t *tree, os64_gui_rect_t r, flow_point_t scroll)
{
    if (tree == NULL || r.w <= 0 || r.h <= 0)
        return r;
    // Until nothing more joins: a box drawn again changes what a backdrop
    // beside it reads, so each is tested against all that is joined so far.
    // Each pass joins one box at least or ends, so it ends.
    os64_gui_rect_t out = r;
    for (bool grew = true; grew;) {
        grew = false;
        for (int32_t i = 0; i < tree->nstacked; i++) {
            const flow_box_t *b = tree->stacked[i];
            if (b->style->nbackdrop_filter <= 0 || !f_filtered(b->style, f_atom(b)) || b->unpainted)
                continue;
            int32_t d[4];
            flow_filter_list_reach(b->style->backdrop_filter, b->style->nbackdrop_filter, d);
            // Mirrored: the box draws what lies that far outside it the
            // other way.
            const int32_t in[4] = {d[FLOW_BOTTOM], d[FLOW_LEFT], d[FLOW_TOP], d[FLOW_RIGHT]};
            if (!meets(grown(flow_box_doc_rect(b, scroll), in), out))
                continue;
            // All it paints, its shadows too, which lie in the margin its
            // backdrop reads from the window.
            flow_point_t o = flow_box_doc_offset(b, scroll);
            os64_gui_rect_t all = grown(moved(b->overflow, o.x, o.y), b->ink);
            os64_gui_rect_t was = out;
            out = join(out, all);
            grew |= out.x != was.x || out.y != was.y || out.w != was.w || out.h != was.h;
        }
    }
    return out;
}

bool flow_shadow_casts(const flow_box_t *box, const flow_shadow_t *sh)
{
    return (int64_t)box->rect.w + 2 * (int64_t)sh->spread > 0 &&
           (int64_t)box->rect.h + 2 * (int64_t)sh->spread > 0;
}

// How far past its shape one outer shadow that casts (flow_shadow_casts)
// is drawn on each side, in CSS's side order: its spread (which may shrink
// it), less its offset toward that side's opposite, and its blur's reach
// as the painter blurs it (flow_shadow_blur_reach) — never less than 0. A
// shadow cast right reaches right, not left. A `text` shadow is drawn
// sharp (the painter draws its run offset, unblurred) and has no spread:
// it reaches by its offset alone.
static void shadow_reach(const flow_shadow_t *sh, bool text, int64_t out[4])
{
    int64_t grow = text ? 0 : sh->spread + flow_shadow_blur_reach(sh->blur);
    int64_t side[4] = {grow - sh->y, grow + sh->x, grow + sh->y, grow - sh->x};
    for (int k = 0; k < 4; k++)
        out[k] = side[k] > 0 ? side[k] : 0;
}

// Every box's `ink` (flow_box_t): at least how far, on each side, what it
// paints — a shadow it or its text casts (an inset one falls inside), its
// glyphs, decorations and marker shape — or anything a box inside it
// paints, reaches past its overflow rect — its own worked as the walk goes
// down, from its border box, each child's handed up as the walk climbs
// past it (ink_up). Without recursion, the tree being as deep as the page.
bool flow_marker_is_shape(const flow_style_t *s)
{
    return s->list_style_type == FLOW_LIST_DISC || s->list_style_type == FLOW_LIST_CIRCLE ||
           s->list_style_type == FLOW_LIST_SQUARE;
}

// ── The text clip (PILE3.md § The text clip) ───────────────────────────

// Whether `d` takes itself and everything in it out of the text an
// enclosing background clipped to its text is cut to: a box out of the
// flow, and a transformed box — Chrome's table in PILE3.md. A marker is
// out of it too, by being no TEXT box: only those are handed over.
static bool leaves_text_clip(const flow_box_t *d)
{
    if (d->positioned && (d->style->position == FLOW_POSITION_ABSOLUTE ||
                          d->style->position == FLOW_POSITION_FIXED))
        return true;
    return d->frame != NULL && d->frame->kind == F_FRAME_TRANSFORM && d->frame->box == d;
}

// Each TEXT box under `top` that a text clip holds, and each LINE of a
// block with an ellipsis, whose ellipsis is text the clip holds too, in
// tree order, without recursion — the tree is as deep as the page.
static void visit_clip_subtree(const flow_box_t *top, void (*visit)(void *, const flow_box_t *),
                               void *ctx)
{
    const flow_box_t *b = top->first;
    while (b != NULL) {
        bool enter = !leaves_text_clip(b);
        if (enter && (b->kind == FLOW_BOX_TEXT ||
                      (b->kind == FLOW_BOX_LINE && b->parent != NULL && b->parent->ellipsis != NULL)))
            visit(ctx, b);
        if (enter && b->first != NULL) {
            b = b->first;
            continue;
        }
        while (b != top && b->next == NULL)
            b = b->parent;
        if (b == top)
            return;
        b = b->next;
    }
}

// Whether `n` is `element` or inside it in the flat tree, which is where
// its box was built.
static bool node_within(const os64_html_document_t *doc, const os64_html_node_t *n,
                        const os64_html_node_t *element)
{
    for (; n != NULL; n = f_flat_parent(doc, n))
        if (n == element)
            return true;
    return false;
}

void flow_visit_text_clip(const flow_tree_t *tree, const flow_box_t *box,
                          void (*visit)(void *ctx, const flow_box_t *text), void *ctx)
{
    if (box == NULL || visit == NULL)
        return;
    if (box->kind != FLOW_BOX_SPAN) {
        visit_clip_subtree(box, visit, ctx);
        return;
    }
    // A piece is its text's sibling on the line: what is the span's on
    // this line is what its element holds. A pseudo-element's span names
    // its originating element (flow_box_t.pseudo), and holds only what it
    // generated.
    if (box->parent == NULL || box->node == NULL)
        return;
    const os64_html_document_t *doc = tree_doc(tree);
    for (const flow_box_t *c = box->parent->first; c != NULL; c = c->next) {
        if (!node_within(doc, c->node, box->node) || (box->pseudo != 0 && c->pseudo != box->pseudo) ||
            leaves_text_clip(c))
            continue;
        if (c->kind == FLOW_BOX_TEXT)
            visit(ctx, c);
        else if (c->kind == FLOW_BOX_ATOMIC)
            visit_clip_subtree(c, visit, ctx);
    }
}

// Whether the painter draws `b`'s frame — background, borders and box
// shadows (yonder's paint_box): not a text, a marker, a line or an inline
// box's piece, and not an inline-block's content box, whose atom paints
// the element's frame where the line is.
static bool paints_frame(const flow_box_t *b)
{
    switch (b->kind) {
    case FLOW_BOX_TEXT: case FLOW_BOX_MARKER: case FLOW_BOX_LINE: case FLOW_BOX_SPAN:
        return false;
    default:
        return !(b->parent != NULL && b->parent->kind == FLOW_BOX_ATOMIC &&
                 b->parent->node == b->node);
    }
}

// A font size in whole pixels, rounded as the painter rounds a length.
static int64_t size_px(flow_unit_t u)
{
    return ((int64_t)u + FLOW_UNITS_PER_PX / 2) / FLOW_UNITS_PER_PX;
}

os64_gui_rect_t flow_decoration_rect(const flow_box_t *box, uint32_t line)
{
    int64_t size = size_px(box->style->font_size);
    int64_t thick = size / 16 > 1 ? size / 16 : 1;
    int64_t y = line == FLOW_DECORATION_UNDERLINE ? (int64_t)box->baseline + thick
                                                  : (int64_t)box->baseline - size * 3 / 10;
    return held_rect(box->rect.x, y, (int64_t)box->rect.x + box->rect.w, y + thick);
}

bool flow_outline_rect(const flow_box_t *box, os64_gui_rect_t *out)
{
    const flow_style_t *s = box->style;
    int64_t w = size_px(s->outline_width);
    // An inline box's piece has its own ring: CSS UI 4 § 3 lets a ring
    // follow each fragment, and one round all of them is booked (DEBTS).
    if (w <= 0 || s->outline_style == FLOW_BORDER_NONE || (!paints_frame(box) && box->kind != FLOW_BOX_SPAN))
        return false;
    // The offset may be negative and take the ring inside the border box;
    // its outside is then held to twice its width at least, each way on
    // its own, about the box's middle (CSS UI 4 § 3.5), so a ring is
    // always drawn.
    int64_t off = s->outline_offset;
    int64_t grow = (off >= 0 ? (off + 32) / 64 : -((32 - off) / 64)) + w;
    int64_t x0 = (int64_t)box->rect.x - grow, x1 = (int64_t)box->rect.x + box->rect.w + grow;
    int64_t y0 = (int64_t)box->rect.y - grow, y1 = (int64_t)box->rect.y + box->rect.h + grow;
    if (x1 - x0 < 2 * w) {
        x0 = (int64_t)box->rect.x + ((int64_t)box->rect.w - 2 * w) / 2;
        x1 = x0 + 2 * w;
    }
    if (y1 - y0 < 2 * w) {
        y0 = (int64_t)box->rect.y + ((int64_t)box->rect.h - 2 * w) / 2;
        y1 = y0 + 2 * w;
    }
    *out = held_rect(x0, y0, x1, y1);
    return out->w > 0 && out->h > 0;
}

// `n` CSS pixels at `zoom` in whole device pixels, rounded to the unit and
// then to the pixel, as a painter rounds a length it is handed.
static int32_t ring_px(int64_t n, uint32_t zoom)
{
    flow_env_t env = {.zoom = zoom};
    return (int32_t)((f_css_units(&env, n) + FLOW_UNITS_PER_PX / 2) / FLOW_UNITS_PER_PX);
}

// flow_focus_ring at `zoom`, which is the zoom of the tree `box` is in
// (flow_tree_t.zoom): the ring's ink is measured at the zoom it is painted
// at only because both are that one number.
static bool focus_ring(const flow_box_t *box, uint32_t zoom, flow_focus_ring_t *out)
{
    os64_gui_rect_t ring;
    if (!box->style->outline_auto || !flow_outline_rect(box, &ring))
        return false;
    int32_t dark = ring_px(2, zoom), light = ring_px(1, zoom);
    bool field = box->control >= 0 && box->style->field != FLOW_FIELD_NONE;
    os64_gui_rect_t at = field ? box->rect : ring;
    if (!field && box->replaced && box->control >= 0 && at.x > box->rect.x - dark)
        at = held_rect((int64_t)box->rect.x - dark, (int64_t)box->rect.y - dark,
                       (int64_t)box->rect.x + box->rect.w + dark, (int64_t)box->rect.y + box->rect.h + dark);
    out->at = at;
    out->extent = held_rect((int64_t)at.x - light, (int64_t)at.y - light, (int64_t)at.x + at.w + light,
                            (int64_t)at.y + at.h + light);
    out->dark = dark;
    out->light = light;
    return true;
}

bool flow_focus_ring(const flow_tree_t *tree, const flow_box_t *box, flow_focus_ring_t *out)
{
    return focus_ring(box, tree->zoom, out);
}

// flow_outline_ink at `zoom`, the tree's, as focus_ring's is.
static bool outline_ink(const flow_box_t *box, uint32_t zoom, os64_gui_rect_t *out)
{
    flow_focus_ring_t ring;
    if (focus_ring(box, zoom, &ring)) {
        *out = ring.extent;
        return true;
    }
    return flow_outline_rect(box, out);
}

bool flow_outline_ink(const flow_tree_t *tree, const flow_box_t *box, os64_gui_rect_t *out)
{
    return outline_ink(box, tree->zoom, out);
}

// ── Where a line ends in its ellipsis (CSS Overflow 4 § 4.1) ────────────
//
// One rule, read by the painter and by flow_hit alike: on a cut line, what
// flow_line_cut_keeps does not keep is not there — not drawn and not hit —
// and the ellipsis drawn after what is kept is its block's.

static int64_t cut_max(int64_t a, int64_t b)
{
    return a > b ? a : b;
}

// How much of a text box is kept before `limit`, in whole pixels from its
// left: up to the last character boundary that does not pass it; 0 for a
// box that is no text.
static int64_t text_kept(const flow_box_t *text, int64_t limit)
{
    size_t byte;
    os64_text_caret_t c;
    int64_t room = limit - text->rect.x;
    if (text->kind != FLOW_BOX_TEXT || text->run == NULL || room <= 0 ||
        os64_text_fit(text->run, (os64_font_pos_t)(room * 64 < INT32_MAX ? room * 64 : INT32_MAX),
                      &byte) != OS64_FONT_OK ||
        os64_text_caret(text->run, byte, OS64_TEXT_BEFORE, &c) != OS64_FONT_OK)
        return 0;
    return c.x / 64;
}

static bool line_content(const flow_box_t *k)
{
    return k->kind == FLOW_BOX_TEXT || k->kind == FLOW_BOX_ATOMIC || k->kind == FLOW_BOX_MARKER;
}

// Where a box's content on its line ends: its right edge, but for a text
// whose white space is preserved and wraps, whose spaces at its end hang
// (CSS Text 3 § 4.1.3) and take no room on the line.
static int64_t content_end(const flow_box_t *k)
{
    int64_t right = (int64_t)k->rect.x + k->rect.w;
    if (k->kind != FLOW_BOX_TEXT || k->style->white_space != FLOW_WS_PRE_WRAP || k->run == NULL)
        return right;
    uint32_t n = k->length;
    while (n > 0 && k->text[n - 1] == ' ')
        n--;
    os64_text_caret_t c;
    if (n == k->length || os64_text_caret(k->run, n, OS64_TEXT_BEFORE, &c) != OS64_FONT_OK)
        return right;
    return (int64_t)k->rect.x + (c.x + 63) / 64;
}

flow_line_cut_t flow_line_cut(const flow_tree_t *tree, const flow_box_t *line)
{
    flow_line_cut_t c = {false, 0, 0};
    const flow_box_t *block = line != NULL ? line->parent : NULL;
    if (line == NULL || line->kind != FLOW_BOX_LINE || block == NULL || block->ellipsis == NULL)
        return c;
    // The line a clamp ends at ends in the ellipsis wherever its content
    // ends; any other only where its content passes its end, and only in a
    // block whose `text-overflow` asks (a block may hold an ellipsis for
    // its clamp alone).
    bool clamp_end = line->line_clamp_end;
    if (!clamp_end && !f_text_ellipsis(block->style))
        return c;
    // The block clips, so where it scrolls its end edge is where the scroll
    // shows it: content scrolled into view is drawn and not ellipsed, and a
    // line scrolled to its end has no ellipsis.
    int64_t sx = block->scroller >= 0 ? flow_scroll_at(tree, block->scroller).x : 0;
    int64_t edge = (int64_t)line->rect.x + line->rect.w + sx, reach = INT64_MIN;
    for (const flow_box_t *k = line->first; k != NULL; k = k->next)
        if (line_content(k))
            reach = cut_max(reach, content_end(k));
    os64_text_run_view_t v;
    if (reach == INT64_MIN || (reach <= edge && !clamp_end) ||
        os64_text_run_view(block->ellipsis, &v) != OS64_FONT_OK)
        return c;
    c.limit = edge - ((int64_t)v.advance_x + 63) / 64;
    // A clamp's last line with room for the ellipsis after its content
    // keeps it all, and the ellipsis follows it.
    if (clamp_end && reach <= c.limit) {
        c.on = true;
        c.at = reach;
        return c;
    }
    int64_t at = INT64_MIN;
    for (const flow_box_t *k = line->first; k != NULL; k = k->next) {
        if (!line_content(k))
            continue;
        int64_t right = (int64_t)k->rect.x + k->rect.w;
        if (right <= c.limit)
            at = cut_max(at, right);
        else if (k->kind == FLOW_BOX_TEXT && k->rect.x < c.limit && text_kept(k, c.limit) > 0)
            at = cut_max(at, (int64_t)k->rect.x + text_kept(k, c.limit));
    }
    // Nothing fits before the limit: the line's first character or atom
    // is kept and clipped rather than ellipsed, and the ellipsis follows
    // it, clipped by the box with it.
    if (at == INT64_MIN) {
        const flow_box_t *first = NULL;
        for (const flow_box_t *k = line->first; k != NULL; k = k->next)
            if (line_content(k) && (first == NULL || k->rect.x < first->rect.x))
                first = k;
        os64_text_caret_t one;
        if (first == NULL)
            return c;
        if (first->kind == FLOW_BOX_TEXT && first->run != NULL &&
            os64_text_run_view(first->run, &v) == OS64_FONT_OK && v.glyph_count > 0 &&
            os64_text_caret(first->run, v.glyphs[0].byte_end, OS64_TEXT_BEFORE, &one) ==
                OS64_FONT_OK) {
            c.limit = (int64_t)first->rect.x + ((int64_t)one.x + 63) / 64;
            at = (int64_t)first->rect.x + text_kept(first, c.limit);
        } else {
            c.limit = at = (int64_t)first->rect.x + first->rect.w;
        }
    }
    c.on = true;
    c.at = at;
    return c;
}

bool flow_line_cut_keeps(const flow_line_cut_t *cut, const flow_box_t *piece, int64_t *to)
{
    int64_t x = piece->rect.x, right = x + piece->rect.w;
    *to = right;
    if (cut == NULL || !cut->on || right <= cut->limit)
        return true;
    switch (piece->kind) {
    case FLOW_BOX_TEXT:
        *to = x + text_kept(piece, cut->limit);
        break;
    case FLOW_BOX_SPAN:
        *to = cut->at < right ? cut->at : right;
        break;
    default:
        // An atom, a marker or anything else on the line: whole or not at
        // all.
        *to = x;
        break;
    }
    return *to > x;
}

void flow_cut_memo_open(flow_cut_memo_t *memo, const flow_tree_t *tree)
{
    os64_memset(memo, 0, sizeof(*memo));
    memo->tree = tree;
    memo->slot = memo->own;
    memo->cap = sizeof(memo->own) / sizeof(memo->own[0]);
}

void flow_cut_memo_close(flow_cut_memo_t *memo)
{
    if (memo->slot != memo->own)
        os64_free(memo->slot);
    memo->slot = memo->own;
    memo->cap = memo->n = 0;
}

static uint32_t cut_slot_of(const flow_box_t *line, uint32_t cap)
{
    uint64_t h = ((uint64_t)(uintptr_t)line >> 4) * 0x9e3779b97f4a7c15ull;
    return (uint32_t)(h >> 32) & (cap - 1);
}

// Twice the room, every kept cut moved across; false, and the table as it
// was, without the memory.
static bool cut_memo_grow(flow_cut_memo_t *memo)
{
    uint32_t cap = memo->cap * 2;
    flow_cut_slot_t *slot = cap > memo->cap ? os64_calloc(cap, sizeof(*slot)) : NULL;
    if (slot == NULL)
        return false;
    for (uint32_t i = 0; i < memo->cap; i++) {
        if (memo->slot[i].line == NULL)
            continue;
        uint32_t k = cut_slot_of(memo->slot[i].line, cap);
        while (slot[k].line != NULL)
            k = (k + 1) & (cap - 1);
        slot[k] = memo->slot[i];
    }
    if (memo->slot != memo->own)
        os64_free(memo->slot);
    memo->slot = slot;
    memo->cap = cap;
    return true;
}

flow_line_cut_t flow_cut_memo_get(flow_cut_memo_t *memo, const flow_box_t *line)
{
    const flow_box_t *block = line != NULL ? line->parent : NULL;
    if (line == NULL || line->kind != FLOW_BOX_LINE || block == NULL || block->ellipsis == NULL)
        return (flow_line_cut_t){false, 0, 0};
    uint32_t k = cut_slot_of(line, memo->cap);
    while (memo->slot[k].line != NULL) {
        if (memo->slot[k].line == line)
            return memo->slot[k].cut;
        k = (k + 1) & (memo->cap - 1);
    }
    flow_line_cut_t c = flow_line_cut(memo->tree, line);
    memo->worked++;
    // Kept while the table stays at most half full.
    if (2 * (memo->n + 1) > memo->cap) {
        if (!cut_memo_grow(memo))
            return c;
        k = cut_slot_of(line, memo->cap);
        while (memo->slot[k].line != NULL)
            k = (k + 1) & (memo->cap - 1);
    }
    memo->slot[k] = (flow_cut_slot_t){line, c};
    memo->n++;
    return c;
}

bool flow_box_cut_away(flow_cut_memo_t *memo, const flow_box_t *box)
{
    for (const flow_box_t *a = box; a != NULL && a->parent != NULL; a = a->parent) {
        const flow_box_t *line = a->parent;
        if (line->kind != FLOW_BOX_LINE || line->parent == NULL || line->parent->ellipsis == NULL)
            continue;
        flow_line_cut_t cut = flow_cut_memo_get(memo, line);
        int64_t to;
        if (cut.on && !flow_line_cut_keeps(&cut, a, &to))
            return true;
    }
    return false;
}

os64_gui_rect_t flow_marker_shape_rect(const flow_box_t *box)
{
    int64_t size = size_px(box->style->font_size);
    int64_t d = size / 3 > 3 ? size / 3 : 3;
    int64_t room = ((int64_t)box->rect.w - size / 4 - d) / 2;
    int64_t x = (int64_t)box->rect.x + (room > 0 ? room : 0);
    int64_t y = (int64_t)box->baseline - size * 3 / 10 - d / 2;
    return held_rect(x, y, x + d, y + d);
}

// How far the rect [x0, x1) by [y0, y1) reaches past `b`'s border box on
// each side, in CSS's side order, raised into `most`; that much is also
// left in `out` when it is not NULL.
static void past_box(const flow_box_t *b, int64_t x0, int64_t y0, int64_t x1, int64_t y1,
                     int64_t most[4], int64_t out[4])
{
    int64_t over[4] = {(int64_t)b->rect.y - y0, x1 - ((int64_t)b->rect.x + b->rect.w),
                       y1 - ((int64_t)b->rect.y + b->rect.h), (int64_t)b->rect.x - x0};
    for (int k = 0; k < 4; k++) {
        int64_t v = over[k] > 0 ? over[k] : 0;
        if (out != NULL)
            out[k] = v;
        if (v > most[k])
            most[k] = v;
    }
}

static void own_ink(flow_box_t *b, uint32_t zoom)
{
    const flow_style_t *s = b->style;
    int64_t most[4] = {0, 0, 0, 0}, one[4];
    // Every box's style holds the element's shadows, but each is painted
    // by the boxes that draw it: box shadows by a frame, text shadows by
    // the boxes that draw text.
    bool draws_text = b->kind == FLOW_BOX_TEXT ||
                      (b->kind == FLOW_BOX_MARKER && !flow_marker_is_shape(s));
    int32_t nbox = paints_frame(b) ? s->nbox_shadows : 0;
    int32_t ntext = draws_text ? s->ntext_shadows : 0;
    // A glyph's ink may overhang the run's advance and its line — an
    // italic's bearing: what the run records it paints past the content
    // area, from its origin at (x, baseline).
    os64_text_run_view_t view;
    int64_t glyph[4] = {0, 0, 0, 0};
    if (draws_text && b->run != NULL && os64_text_run_view(b->run, &view) == OS64_FONT_OK &&
        view.ink.x1 > view.ink.x0 && view.ink.y1 > view.ink.y0) {
        int64_t ix0 = (int64_t)b->rect.x + (view.ink.x0 >> 6);
        int64_t ix1 = (int64_t)b->rect.x + ((view.ink.x1 + 63) >> 6);
        int64_t iy0 = (int64_t)b->baseline + (view.ink.y0 >> 6);
        int64_t iy1 = (int64_t)b->baseline + ((view.ink.y1 + 63) >> 6);
        past_box(b, ix0, iy0, ix1, iy1, most, glyph);
    }
    // A decoration is drawn where the painter puts it, which a small font
    // puts past the line box; a shape marker's square may pass its box.
    static const uint32_t kLines[] = {FLOW_DECORATION_UNDERLINE, FLOW_DECORATION_LINE_THROUGH};
    for (int k = 0; draws_text && k < 2; k++)
        if (b->decoration & kLines[k]) {
            os64_gui_rect_t r = flow_decoration_rect(b, kLines[k]);
            past_box(b, r.x, r.y, (int64_t)r.x + r.w, (int64_t)r.y + r.h, most, NULL);
        }
    if (b->kind == FLOW_BOX_MARKER && flow_marker_is_shape(s)) {
        os64_gui_rect_t r = flow_marker_shape_rect(b);
        past_box(b, r.x, r.y, (int64_t)r.x + r.w, (int64_t)r.y + r.h, most, NULL);
    }
    // An outline is drawn past the border box and in no box's overflow,
    // as far as its painter reaches (outline_ink: the focus ring's white
    // edge included). Whether one is held only grows, as the ink does: a
    // tick that measures a box again (ink_grown) keeps what its
    // descendants handed up.
    os64_gui_rect_t ring;
    bool ringed = outline_ink(b, zoom, &ring);
    b->holds_outline |= ringed;
    if (ringed)
        past_box(b, ring.x, ring.y, (int64_t)ring.x + ring.w, (int64_t)ring.y + ring.h, most, NULL);
    for (int32_t i = 0; i < nbox + ntext; i++) {
        bool text = i >= nbox;
        const flow_shadow_t *sh = text ? &s->text_shadows[i - nbox] : &s->box_shadows[i];
        if (sh->inset || (!text && !flow_shadow_casts(b, sh)))
            continue;
        shadow_reach(sh, text, one);
        // A text shadow is the glyphs drawn moved: their overhang, and more.
        for (int k = 0; k < 4; k++)
            if (one[k] + (text ? glyph[k] : 0) > most[k])
                most[k] = one[k] + (text ? glyph[k] : 0);
    }
    // From the border box out, measured past the overflow rect around it.
    os64_gui_rect_t r = b->rect, o = b->overflow;
    int64_t past[4] = {
        most[FLOW_TOP] - ((int64_t)r.y - o.y),
        most[FLOW_RIGHT] - (((int64_t)o.x + o.w) - ((int64_t)r.x + r.w)),
        most[FLOW_BOTTOM] - (((int64_t)o.y + o.h) - ((int64_t)r.y + r.h)),
        most[FLOW_LEFT] - ((int64_t)r.x - o.x),
    };
    for (int k = 0; k < 4; k++)
        b->ink[k] = (int32_t)(past[k] <= 0 ? 0 : past[k] < INT32_MAX / 4 ? past[k] : INT32_MAX / 4);
}

// A child's ink handed to its parent as where it reaches, not how far:
// the child's overflow edge pushed out by its ink and cut to its clip,
// measured past the parent's overflow edge on the same side — a shadow
// well inside the parent, or clipped inside it, reaches nothing past it.
// A stacked child is a layer of its own, holding its own ink, and hands
// none up.
static void ink_up(const flow_box_t *b)
{
    flow_box_t *up = (flow_box_t *)b->parent;
    // An outline below is its context's to paint, whichever layer it is in
    // (visit_outlines walks into stacked boxes that are not contexts).
    up->holds_outline |= b->holds_outline;
    if (b->stacked)
        return;
    os64_gui_rect_t c = b->overflow, p = up->overflow;
    // Its edges pushed out by its ink, then cut where the painter cuts it:
    // to its clip (an overflow: hidden or clip box between them).
    int64_t e[4] = {(int64_t)c.y - b->ink[FLOW_TOP], (int64_t)c.x + c.w + b->ink[FLOW_RIGHT],
                    (int64_t)c.y + c.h + b->ink[FLOW_BOTTOM], (int64_t)c.x - b->ink[FLOW_LEFT]};
    if (b->clipped) {
        os64_gui_rect_t k = b->clip;
        e[FLOW_TOP] = e[FLOW_TOP] > k.y ? e[FLOW_TOP] : k.y;
        e[FLOW_RIGHT] = e[FLOW_RIGHT] < (int64_t)k.x + k.w ? e[FLOW_RIGHT] : (int64_t)k.x + k.w;
        e[FLOW_BOTTOM] = e[FLOW_BOTTOM] < (int64_t)k.y + k.h ? e[FLOW_BOTTOM] : (int64_t)k.y + k.h;
        e[FLOW_LEFT] = e[FLOW_LEFT] > k.x ? e[FLOW_LEFT] : k.x;
    }
    int64_t past[4] = {
        (int64_t)p.y - e[FLOW_TOP],
        e[FLOW_RIGHT] - ((int64_t)p.x + p.w),
        e[FLOW_BOTTOM] - ((int64_t)p.y + p.h),
        (int64_t)p.x - e[FLOW_LEFT],
    };
    for (int k = 0; k < 4; k++)
        if (past[k] > up->ink[k])
            up->ink[k] = (int32_t)(past[k] < INT32_MAX / 4 ? past[k] : INT32_MAX / 4);
}

static void ink_reach(flow_box_t *root, uint32_t zoom)
{
    if (root == NULL)
        return;
    flow_box_t *b = root;
    own_ink(b, zoom);
    for (;;) {
        if (b->first != NULL) {
            b = (flow_box_t *)b->first;
            own_ink(b, zoom);
            continue;
        }
        // Climb past every box with no next sibling, handing its ink up.
        while (b != root && b->next == NULL) {
            ink_up(b);
            b = (flow_box_t *)b->parent;
        }
        if (b == root)
            return;
        ink_up(b);
        b = (flow_box_t *)b->next;
        own_ink(b, zoom);
    }
}

// A piece of a scroll container's own content, `r`, reached, and the
// container's end padding past it; nothing when `f` is NULL.
static void content_reach(flow_frame_t *f, const FBox *src, os64_gui_rect_t r)
{
    if (f != NULL)
        scroll_reach(f, (int64_t)r.x + r.w + round_px(src->padding[FLOW_RIGHT]),
                     (int64_t)r.y + r.h + round_px(src->padding[FLOW_BOTTOM]));
}

// What a box lends the boxes whose containing block it is, and those of the
// inline containing blocks its lines hold: the frame its content is in.
static bool lend_frame(Build *bd, const FBox *src, const flow_box_t *b)
{
    const flow_frame_t *f = b->scroller >= 0 ? bd->t->scrollers[b->scroller] : b->frame;
    if (f == NULL)
        return true;
    if (src->pos != NULL && !map_put(bd, &bd->frames, src->pos, (void *)f))
        return false;
    for (const FPos *p = src->homed; p != NULL; p = p->home_next)
        if (!map_put(bd, &bd->frames, p, (void *)f))
            return false;
    return true;
}

static flow_box_t *public_box(Build *bd, const FBox *src, flow_box_t *parent, flow_box_t **last,
                              Clip clip);

static void public_frag(Build *bd, const FFrag *fr, flow_box_t *parent, flow_box_t **last,
                        Clip clip)
{
    flow_box_kind_t kind = fr->kind == FF_TEXT ? FLOW_BOX_TEXT
                         : fr->kind == FF_ATOMIC ? FLOW_BOX_ATOMIC : FLOW_BOX_MARKER;
    flow_box_t *b = add(bd, parent, last, kind, fr->node, fr->style);
    if (b == NULL)
        return;
    // A transformed atom — a replaced box or an inline-block — is a
    // stacking context, painted whole with its content, in a frame of its
    // own; and one below full opacity, filtered, blended, masked or
    // isolated is a stacking context painted whole, as a block-level box
    // so styled is (public_box) — the group its effect is drawn through
    // when it is one (flow_visit_groups).
    const flow_style_t *s = fr->style;
    bool atom = fr->kind == FF_ATOMIC, moved = atom && f_transforms(s);
    if (moved || (atom && (f_opacity_context(s) || f_filtered(s, true) || f_blended(s, true) ||
                           f_masked(s, true) || f_isolated(s, true)))) {
        b->stacked = true;
        if (!push_list(bd, &bd->t->stacked, &bd->t->nstacked, &bd->t->cap_stacked, b))
            return;
    }
    if (moved) {
        b->frame = transform_new(bd, fr->style, bd->ox + fr->x, bd->oy + fr->y, fr->w, fr->h, b, clip);
        if (b->frame == NULL)
            return;
        clip = kNoClip;         // its frame's, where it stays as the atom moves
    }
    build_clip(bd, b, clip);
    b->rect = rect_of(bd->ox + fr->x, bd->oy + fr->y, fr->w, fr->h);
    b->overflow = b->rect;
    if (fr->kind == FF_ATOMIC)
        b->content = rect_of(bd->ox + fr->x + fr->frame_l, bd->oy + fr->y + fr->frame_t,
                             fr->w - fr->frame_w, fr->h - fr->frame_h);
    b->baseline = edge32(round_px(bd->oy + fr->baseline));
    b->link = fr->link;
    b->decoration = fr->decoration;
    b->underline_color = fr->decoration_colors.underline;
    b->line_through_color = fr->decoration_colors.line_through;
    if (fr->kind != FF_ATOMIC) {
        b->run = fr->run;
        b->text = fr->text + fr->begin;
        b->length = fr->end - fr->begin;
        b->begin = (fr->item != NULL ? fr->item->offset : 0) + fr->begin;
        b->item_begin = fr->item != NULL ? fr->item->offset : 0;
        b->source = fr->item != NULL ? fr->item->source : 0;
        b->source_space = fr->item != NULL && fr->item->source_space;
    } else {
        b->control = fr->item->control;
        b->replaced = fr->item->replaced;
        if (b->control >= 0)
            push_list(bd, &bd->t->controls, &bd->t->ncontrols, &bd->t->cap_controls, b);
        if (fr->item->content != NULL && fr->item->content->placed) {
            flow_box_t *inner_last = NULL;
            flow_box_t *inner = public_box(bd, fr->item->content, b, &inner_last, clip);
            if (inner != NULL)
                b->overflow = join(b->overflow, inner->overflow);
        }
    }
}

// A laid-out box and everything under it: its lines (each line's spans,
// then its fragments), its child boxes, then an outside marker — the
// order a partial layout grows in, so a tree cut short is a prefix of the
// whole one.
static flow_box_t *public_box_body(Build *bd, const FBox *src, flow_box_t *parent,
                                   flow_box_t **last, Clip clip)
{
    flow_box_t *b = add(bd, parent, last, (flow_box_kind_t)src->kind, src->node, src->style);
    if (b == NULL)
        return NULL;
    // In the list at its place in the pre-order, which is tree order: the
    // paint order until z-index sorts it.
    b->control = src->control;
    b->replaced = src->kind == FB_REPLACED;
    b->ellipsis = src->ellipsis;
    if (b->control >= 0 &&
        !push_list(bd, &bd->t->controls, &bd->t->ncontrols, &bd->t->cap_controls, b))
        return b;
    b->positioned = src->positioned;
    b->floated = src->floated;
    b->clearance = (int32_t)round_px(src->clearance);
    // Fixed to the viewport, unless a transformed or filtered box round it
    // is its containing block, which it scrolls with.
    b->fixed |= src->out_of_flow && src->style->position == FLOW_POSITION_FIXED &&
                src->pos != NULL && src->pos->cb == NULL;
    if (src->positioned &&
        !push_list(bd, &bd->t->positioned, &bd->t->npositioned, &bd->t->cap_positioned, b))
        return b;
    // Below full opacity (f_opacity_context), filtered (f_filtered),
    // blended (f_blended), masked (f_masked) or isolated (f_isolated), a box its block-level
    // parent's walks would reach is a stacking context of its own, painted
    // whole; and so is one transformed. The root is the first context
    // already. An atom on a line is stacked as itself (public_frag), and the
    // box inside it, its element's again, never a second time: its parent
    // is the atom.
    b->stacked = src->positioned || (parent != NULL && own_transform(src, b)) ||
                 ((f_opacity_context(src->style) || f_filtered(src->style, false) ||
                   f_blended(src->style, false) || f_masked(src->style, false) ||
                   f_isolated(src->style, false)) &&
                  parent != NULL && parent->kind <= FLOW_BOX_CELL);
    if (b->stacked &&
        !push_list(bd, &bd->t->stacked, &bd->t->nstacked, &bd->t->cap_stacked, b))
        return b;
    b->rect = rect_of(bd->ox + src->x, bd->oy + src->y, src->w, src->h);
    b->overflow = b->rect;
    b->link = src->link;
    b->unfinished = src->unfinished;
    if (!frame_box(bd, src, b, clip))
        return b;
    if (is_sticky(src) || own_transform(src, b))
        clip = kNoClip;         // its frame's, where it stays as the box moves
    b->content = rect_of(bd->ox + src->x + src->border[FLOW_LEFT] + src->padding[FLOW_LEFT],
        bd->oy + src->y + src->border[FLOW_TOP] + src->padding[FLOW_TOP],
        src->w - src->border[FLOW_LEFT] - src->border[FLOW_RIGHT] - src->padding[FLOW_LEFT] - src->padding[FLOW_RIGHT],
        src->h - src->border[FLOW_TOP] - src->border[FLOW_BOTTOM] - src->padding[FLOW_TOP] - src->padding[FLOW_BOTTOM]);
    build_clip(bd, b, legacy_clip(src,clip));
    Clip in = inner_clip(src, clip);
    flow_frame_t *scroll = NULL;
    if (f_box_scrolls(src)) {
        scroll = scroll_new(bd, src, b, in);
        if (scroll == NULL)
            return b;
        in = kNoClip;           // its frame's, where it stays as the content moves
    }
    if (!lend_frame(bd, src, b))
        return b;
    // A scroll container's range is what its content reaches, piece by
    // piece: its own overflow rect also holds its border box, which would
    // hold the range at 0.
    flow_box_t *kids = NULL;
    for (const FLine *ln = src->lines; ln != NULL && !bd->failed; ln = ln->next) {
        flow_box_t *line = add(bd, b, &kids, FLOW_BOX_LINE, NULL, src->style);
        if (line == NULL)
            break;
        build_clip(bd, line, in);
        line->rect = rect_of(bd->ox + ln->x, bd->oy + ln->y, ln->w, ln->h);
        line->overflow = line->rect;
        line->baseline = edge32(round_px(bd->oy + ln->baseline));
        line->unfinished = ln->unfinished;
        // A clamp's line is its flow's, which a moved box's may belong to
        // (a relative block's lines are its parent's flow): kept as made.
        if (!bd->relocate)
            line->line_clamp_end = ln == bd->clamp_end;
        flow_box_t *pieces = NULL;
        for (const FSpan *sp = ln->spans; sp != NULL && !bd->failed; sp = sp->next) {
            flow_box_t *span = add(bd, line, &pieces, FLOW_BOX_SPAN, sp->inl->node, sp->inl->style);
            if (span == NULL)
                break;
            build_clip(bd, span, in);
            span->rect = rect_of(bd->ox + sp->x0, bd->oy + sp->top, sp->x1 - sp->x0, sp->bottom - sp->top);
            span->overflow = span->rect;
            span->baseline = line->baseline;
            span->link = sp->inl->link;
            line->overflow = join(line->overflow, span->overflow);
        }
        for (const FFrag *fr = ln->frags; fr != NULL && !bd->failed; fr = fr->next) {
            // A placeholder is only where a static position was read.
            if (fr->kind == FF_PLACEHOLDER)
                continue;
            public_frag(bd, fr, line, &pieces, in);
            // A transformed atom reaches where it is drawn (reach_stacked);
            // any other, stacked or not, where its line is.
            if (pieces != NULL && !(fr->kind == FF_ATOMIC && f_transforms(fr->style)))
                line->overflow = join(line->overflow, pieces->overflow);
        }
        b->overflow = join(b->overflow, line->overflow);
        content_reach(scroll, src, line->overflow);
    }
    for (const FBox *c = src->first; c != NULL && !bd->failed; c = c->next) {
        if (!c->placed)
            continue;
        flow_box_t *child = public_box(bd, c, b, &kids, c->out_of_flow ? outer_clip(c) : in);
        // A positioned or transformed child reaches by itself (reach_stacked).
        if (child != NULL && !c->positioned && !c->transformed) {
            b->overflow = join(b->overflow, child->overflow);
            content_reach(scroll, src, child->overflow);
        }
        if (child != NULL && !child->stacked)
            b->holds_float |= child->floated != FLOW_FLOAT_NONE || child->holds_float;
    }
    // A marker comes after the box's content, so an unfinished box, whose
    // content stopped short, has not reached it.
    if (src->marker_frag != NULL && !src->unfinished && !bd->failed) {
        public_frag(bd, src->marker_frag, b, &kids, in);
        if (kids != NULL) {
            b->overflow = join(b->overflow, kids->overflow);
            content_reach(scroll, src, kids->overflow);
        }
    }
    // What it clips does not reach past its border box on that axis.
    if (f_box_clips(src, true)) {
        b->overflow.x = b->rect.x;
        b->overflow.w = b->rect.w;
    }
    if (f_box_clips(src, false)) {
        b->overflow.y = b->rect.y;
        b->overflow.h = b->rect.h;
    }
    if (src->out_of_flow && src->style->legacy_clip_set)
        b->overflow = cut_to(b->overflow,b->clip);
    return b;
}

// public_box_body, inside the line clamp the box makes when it makes one
// (Build.clamp_end). A clamp counts only its own flow's lines, never those
// inside a nested formatting context, so the clamp round a nested one
// still has its line to mark once the nested one is built.
static flow_box_t *public_box(Build *bd, const FBox *src, flow_box_t *parent, flow_box_t **last,
                              Clip clip)
{
    const FLine *outer = bd->clamp_end;
    if (f_clamps_lines(src->style))
        bd->clamp_end = f_clamp_line(src, NULL);
    // A box a kept restyle moved since the layout (move_box) is
    // where its records put it plus what it moved, and so is all in it.
    int64_t ox = bd->ox, oy = bd->oy;
    const FMoved *moved = bd->t->nmoved > 0 && src->positioned ? f_map_get(&bd->t->moved, src->node) : NULL;
    if (moved != NULL) {
        bd->ox += moved->dx;
        bd->oy += moved->dy;
    }
    flow_box_t *b = public_box_body(bd, src, parent, last, clip);
    bd->ox = ox;
    bd->oy = oy;
    bd->clamp_end = outer;
    return b;
}

void flow_free(flow_tree_t *tree)
{
    if (tree == NULL)
        return;
    reuse_snapshot_free(tree->reuse);
    f_layout_free(tree->layout);
    f_boxes_free(tree->boxes);
    f_style_free(tree->styles);
    f_map_free(&tree->first);
    f_map_free(&tree->moved);
    f_arena_free(&tree->arena);
    f_arena_free(&tree->tick_lists[0]);
    f_arena_free(&tree->tick_lists[1]);
    os64_free(tree->tick_bounds);
    os64_free(tree->tick_open);
    f_arena_free(&tree->restyle);
    os64_free(tree->reach_base_ranges);
    os64_html_reader_free(tree->pending_reader);
    os64_free(tree->images);
    os64_free(tree->controls);
    os64_free(tree->positioned);
    os64_free(tree->stacked);
    os64_free(tree->due_stacked);
    os64_free(tree->layers);
    os64_free(tree->scrollers);
    os64_page_free((os64_page_t *)tree->model);
    if (tree->pin != 0)
        os64_html_unpin(tree->doc, tree->pin);
    os64_free(tree);
}

void flow_timeline_commit(flow_timeline_t **shown, flow_tree_t *tree)
{
    if (tree == NULL || tree->styles == NULL || tree->styles->timeline == NULL)
        return;
    flow_timeline_free(*shown);
    *shown = tree->styles->timeline;
    tree->styles->timeline = NULL;
}

const os64_page_t *flow_model(const flow_tree_t *tree)
{
    return tree != NULL ? tree->model : NULL;
}

const FStyles *f_tree_styles(const flow_tree_t *tree)
{
    return tree != NULL ? tree->styles : NULL;
}

const flow_style_t *flow_style_for(const flow_tree_t *tree, const os64_html_node_t *element)
{
    const FStyled *styled = tree != NULL && element != NULL ? f_style_of(tree->styles, element) : NULL;
    return styled != NULL ? &styled->style : NULL;
}

// ── Stacking (CSS 2.1 Appendix E, § 9.9.1) ───────────────────────────────
//
// A STACKING CONTEXT is the root, a positioned box with a z-index, a fixed
// or sticky one, or any box painted at less than full opacity or
// transformed (CSS Position 3, Color 4, Transforms 1 § 3) — which is why
// such a box is stacked even in the flow, where it paints as a positioned
// box of z-index 0 would. Each
// stacked box belongs to the nearest one that is its ancestor; within a
// context its members paint after the context's own background — those of
// negative z-index first, then the context's own content, then the rest by
// z-index, auto and 0 in tree order, the positive lowest first — and a
// member that is a context paints whole, its own members with it. A
// positioned box that is not a context lends its descendants to the
// context it is in. A context below full opacity is a GROUP: everything it
// paints is bracketed by an OPEN and a CLOSE.

static bool makes_context(const flow_box_t *b)
{
    const flow_style_t *s = b->style;
    return s->has_z_index || s->position == FLOW_POSITION_FIXED ||
           s->position == FLOW_POSITION_STICKY || f_opacity_context(s) ||
           f_filtered(s, f_atom(b)) || f_blended(s, f_atom(b)) || f_masked(s, f_atom(b)) ||
           f_isolated(s, f_atom(b)) ||
           (b->frame != NULL && b->frame->box == b && b->frame->kind == F_FRAME_TRANSFORM);
}

// z-index applies to a positioned box; a box stacked in the flow is 0.
static int32_t z_of(const flow_box_t *b)
{
    return b->positioned && b->style->has_z_index ? b->style->z_index : 0;
}

// Drawn through its own matrix (flow_box_through).
static bool own_through(const flow_box_t *b)
{
    return b->frame != NULL && b->frame->box == b && b->frame->kind == F_FRAME_TRANSFORM &&
           b->frame->through;
}

// Composited whole: below full opacity, drawn through its matrix,
// filtered (`filter`, not `backdrop-filter`, which needs no layer),
// masked, or blended by a mode other than normal — but plus-darker, drawn
// as normal, and the root's, which has nothing behind it (`isolation`
// needs no layer); and painted at all — and for the life of an animation of its
// opacity or its
// transform, whatever their values, so a frame that fades or turns it is
// painted as one (PILE3.md § Animations).
static bool is_group(const flow_box_t *b)
{
    return (b->style->opacity < 1000 || own_through(b) || b->style->animating != 0 ||
            f_group_filter(b->style, f_atom(b)) || f_masked(b->style, f_atom(b)) ||
            (f_blended(b->style, f_atom(b)) && b->style->mix_blend != FLOW_BLEND_PLUS_DARKER && b->parent != NULL)) &&
           !b->unpainted;
}

typedef struct {
    flow_tree_t *t;
    const flow_box_t **entry;   // the stacked boxes, in tree order
    bool *context;              // each entry's makes_context
    int32_t *order;             // every context's members, grouped, each group sorted
    int32_t *first, *count;     // a context's group in `order`: [first, first + count); -1 is the root
    Layer *layers;
    const flow_box_t **painted; // the entries again, in paint order
    int32_t nlayers, npainted;
} Stack;

// A stable sort of a group by z-index: a merge through `tmp`, so members
// of one z-index keep their tree order.
static void sort_by_z(const Stack *st, int32_t *v, int32_t *tmp, int32_t n)
{
    if (n < 2)
        return;
    int32_t h = n / 2;
    sort_by_z(st, v, tmp, h);
    sort_by_z(st, v + h, tmp, n - h);
    int32_t i = 0, j = h, k = 0;
    while (i < h && j < n)
        tmp[k++] = z_of(st->entry[v[j]]) < z_of(st->entry[v[i]]) ? v[j++] : v[i++];
    while (i < h)
        tmp[k++] = v[i++];
    while (j < n)
        tmp[k++] = v[j++];
    os64_memcpy(v, tmp, (size_t)n * sizeof(*v));
}

static void layer(Stack *st, const flow_box_t *box, LayerPart part)
{
    st->layers[st->nlayers++] = (Layer){box, part};
    if ((part == PART_WHOLE || part == PART_BODY) && box->stacked)
        st->painted[st->npainted++] = box;
}

// Context `c` (-1 for the root) and everything painted within it.
static void emit_context(Stack *st, int32_t c)
{
    const flow_box_t *box = c < 0 ? st->t->root : st->entry[c];
    const int32_t *m = st->order + st->first[c + 1];
    int32_t n = st->count[c + 1], neg = 0;
    if (is_group(box))
        layer(st, box, PART_OPEN);
    while (neg < n && z_of(st->entry[m[neg]]) < 0)
        neg++;
    if (neg == 0) {
        layer(st, box, PART_WHOLE);
    } else {
        layer(st, box, PART_SELF);
        for (int32_t k = 0; k < neg; k++)
            emit_context(st, m[k]);     // a negative z-index is always a context
        layer(st, box, PART_BODY);
    }
    for (int32_t k = neg; k < n; k++) {
        if (st->context[m[k]])
            emit_context(st, m[k]);
        else
            layer(st, st->entry[m[k]], PART_WHOLE);
    }
    layer(st, box, PART_OUTLINES);
    if (is_group(box))
        layer(st, box, PART_CLOSE);
}

// Whether an element above stacked box `b` animates: the elements
// stacked_from visits, from the same first one, are the only ones it can
// hand motion_due anything through.
static bool stacked_under_motion(const flow_tree_t *t, const flow_box_t *b)
{
    if (b->node == NULL)
        return false;
    const os64_html_node_t *up = b->pseudo != GARB_PSEUDO_NONE ? b->node : f_flat_parent(tree_doc(t), b->node);
    for (const os64_html_node_t *a = up; a != NULL; a = f_flat_parent(tree_doc(t), a)) {
        const FStyled *st = a->kind == OS64_HTML_ELEMENT ? f_style_of(t->styles, a) : NULL;
        if (st != NULL && st->motion != NULL)
            return true;
    }
    return false;
}

// The tree's `due_stacked`, made after its paint order (stack_build).
static void motion_stacked(flow_tree_t *t)
{
    t->due_stacked = NULL;
    t->ndue_stacked = 0;
    t->due_all = false;
    if (t->styles == NULL || t->styles->nanimated == 0 || t->nstacked == 0)
        return;
    t->due_stacked = os64_malloc((size_t)t->nstacked * sizeof(*t->due_stacked));
    if (t->due_stacked == NULL) {
        t->due_all = true;
        return;
    }
    for (int32_t i = 0; i < t->nstacked; i++)
        if (stacked_under_motion(t, t->stacked[i]))
            t->due_stacked[t->ndue_stacked++] = i;
}

// The paint order, once per tree. False on no memory.
static bool stack_build(flow_tree_t *t)
{
    int32_t n = t->nstacked;
    Stack st = {.t = t, .entry = t->stacked};
    FMap index = {0};
    int32_t *ctx = os64_calloc((size_t)n + 1, sizeof(int32_t));
    int32_t *tmp = os64_calloc((size_t)n + 1, sizeof(int32_t));
    st.context = os64_calloc((size_t)n + 1, sizeof(bool));
    st.order = os64_calloc((size_t)n + 1, sizeof(int32_t));
    st.first = os64_calloc((size_t)n + 2, sizeof(int32_t));
    st.count = os64_calloc((size_t)n + 2, sizeof(int32_t));
    // Each context two layers at most, its outlines, and an open and a close.
    st.layers = os64_calloc((size_t)n * 5 + 5, sizeof(Layer));
    st.painted = os64_calloc((size_t)n + 1, sizeof(*st.painted));
    bool ok = ctx != NULL && tmp != NULL && st.context != NULL && st.order != NULL &&
              st.first != NULL && st.count != NULL && st.layers != NULL && st.painted != NULL;
    for (int32_t i = 0; ok && i < n; i++) {
        st.context[i] = makes_context(st.entry[i]);
        ok = f_map_put(&index, st.entry[i], (void *)(intptr_t)(i + 1));
    }
    // Each entry's context: the nearest ancestor entry that is one. An
    // ancestor comes before in tree order, so it is indexed already.
    for (int32_t i = 0; ok && i < n; i++) {
        ctx[i] = -1;
        for (const flow_box_t *p = st.entry[i]->parent; p != NULL; p = p->parent) {
            intptr_t j = p->stacked ? (intptr_t)f_map_get(&index, p) - 1 : -1;
            if (j >= 0 && st.context[j]) {
                ctx[i] = (int32_t)j;
                break;
            }
        }
        st.count[ctx[i] + 1]++;
    }
    for (int32_t c = 1; ok && c <= n; c++)
        st.first[c] = st.first[c - 1] + st.count[c - 1];
    if (ok) {
        int32_t *fill = tmp;            // how many of each group are placed
        os64_memset(fill, 0, ((size_t)n + 1) * sizeof(int32_t));
        for (int32_t i = 0; i < n; i++)
            st.order[st.first[ctx[i] + 1] + fill[ctx[i] + 1]++] = i;
        for (int32_t c = 0; c <= n; c++)
            sort_by_z(&st, st.order + st.first[c], tmp, st.count[c]);
        emit_context(&st, -1);
        os64_memcpy(t->stacked, st.painted, (size_t)n * sizeof(*st.painted));
        int32_t k = 0;
        for (int32_t i = 0; i < n; i++)
            if (st.painted[i]->positioned)
                t->positioned[k++] = st.painted[i];
        t->layers = st.layers;
        t->nlayers = st.nlayers;
        st.layers = NULL;
    }
    f_map_free(&index);
    os64_free(ctx);
    os64_free(tmp);
    os64_free(st.context);
    os64_free(st.order);
    os64_free(st.first);
    os64_free(st.count);
    os64_free(st.layers);
    os64_free(st.painted);
    return ok;
}

// The node whose style box `b` draws: its element's, or, for a box a
// pseudo-element made, the pseudo-element's node (FStyled.pseudo), which an
// animation of the pseudo-element is listed by.
static const os64_html_node_t *box_styled_node(const FStyles *st, const flow_box_t *b)
{
    if (b->node == NULL || b->pseudo == GARB_PSEUDO_NONE)
        return b->node;
    const FStyled *of = f_style_of(st, b->node);
    return of != NULL ? of->pseudo[b->pseudo == GARB_PSEUDO_BEFORE ? 0 : 1] : NULL;
}

// The tree's ticking elements and pseudo-elements (FTick), each with every
// box it makes, found in one walk of the tree, and its group's OPEN in one
// of the layers. False on no memory.
static bool ticking_build(flow_tree_t *t)
{
    FStyles *st = t->styles;
    int32_t n = 0;
    for (int32_t i = 0; i < st->nanimated; i++) {
        const FStyled *s = f_style_of(st, st->animated[i]);
        n += s != NULL && s->motion != NULL && s->motion->ticks;
    }
    if (n == 0)
        return true;
    t->ticking = f_arena_alloc(&t->arena, (size_t)n * sizeof(*t->ticking));
    if (t->ticking == NULL)
        return false;
    FMap of = {0};
    bool ok = true;
    t->tick_room = st->lists_left;
    for (int32_t i = 0; ok && i < st->nanimated; i++) {
        FStyled *s = (FStyled *)f_style_of(st, st->animated[i]);
        if (s == NULL || s->motion == NULL || !s->motion->ticks)
            continue;
        FTick *e = &t->ticking[t->nticking++];
        e->st = s;
        e->open = -1;
        e->saved = f_arena_alloc(&t->arena, (size_t)(2 * s->motion->nanims) * sizeof(*e->saved));
        t->tick_room += s->motion->mixed;
        ok = e->saved != NULL && f_map_put(&of, st->animated[i], e);
    }
    // Twice down the tree: counting each element's boxes, then listing them.
    for (int pass = 0; ok && pass < 2 && t->root != NULL; pass++) {
        flow_box_t *b = t->root;
        while (b != NULL) {
            const os64_html_node_t *by = box_styled_node(st, b);
            FTick *e = by != NULL ? f_map_get(&of, by) : NULL;
            if (e != NULL && pass == 0)
                e->nboxes++;
            else if (e != NULL)
                e->boxes[e->nboxes++] = b;
            if (b->first != NULL) {
                b = (flow_box_t *)b->first;
                continue;
            }
            while (b != NULL && b->next == NULL)
                b = (flow_box_t *)b->parent;
            b = b != NULL ? (flow_box_t *)b->next : NULL;
        }
        for (int32_t i = 0; pass == 0 && ok && i < t->nticking; i++) {
            FTick *e = &t->ticking[i];
            e->boxes = e->nboxes > 0 ? f_arena_alloc(&t->arena, (size_t)e->nboxes * sizeof(*e->boxes))
                                     : NULL;
            ok = e->nboxes == 0 || e->boxes != NULL;
            e->nboxes = 0;
        }
    }
    for (int32_t k = 0; ok && k < t->nlayers; k++) {
        const Layer *l = &t->layers[k];
        // A group a pseudo-element's box opens names its originating element
        // (flow_box_t.pseudo) and is the pseudo-element's, not that element's.
        const os64_html_node_t *by = l->part == PART_OPEN ? box_styled_node(st, l->box) : NULL;
        FTick *e = by != NULL ? f_map_get(&of, by) : NULL;
        if (e != NULL && e->open < 0)
            e->open = k;
    }
    f_map_free(&of);
    return ok;
}

typedef struct {
    flow_profile_t *out;
    int64_t (*clock)(void *);
    void *ctx;
} Profile;
static int64_t profile_clock(const Profile *p)
{
    return p->out && p->clock ? p->clock(p->ctx) : -1;
}
static void profile_elapsed(const Profile *p, int64_t from, uint64_t *total)
{
    int64_t to = profile_clock(p);
    if (from < 0 || to < from) ++p->out->clock_errors;
    else *total += (uint64_t)(to - from);
}

flow_tree_t *flow_layout(const os64_html_document_t *doc, const os64_page_t *model,
                         int32_t width, const flow_env_t *env)
{
    return flow_layout_profiled(doc, model, width, env, NULL, NULL, NULL);
}
flow_tree_t *flow_layout_profiled(const os64_html_document_t *doc, const os64_page_t *model,
                                  int32_t width, const flow_env_t *env, flow_profile_t *profile,
                                  int64_t (*clock)(void *), void *clock_ctx)
{
    return flow_layout_restyled(doc, model, width, env, NULL, profile, clock, clock_ctx);
}
// The next box after `b` in tree order.
static const flow_box_t *box_after(const flow_box_t *b)
{
    if (b->first != NULL) return b->first;
    while (b != NULL && b->next == NULL) b = b->parent;
    return b != NULL ? b->next : NULL;
}
// Each pseudo-element's first box in `tree`, by its node (box_styled_node):
// a pseudo-element's node is made anew by every layout, so across two trees
// it is matched by its originating element and which it is. False on no
// memory.
static bool pseudo_firsts(const flow_tree_t *tree, FMap *out)
{
    for (const flow_box_t *b = tree->root; b != NULL; b = box_after(b)) {
        const os64_html_node_t *gen = b->pseudo != GARB_PSEUDO_NONE ? box_styled_node(tree->styles, b) : NULL;
        if (gen != NULL && f_map_get(out, gen) == NULL && !f_map_put(out, gen, (void *)b))
            return false;
    }
    return true;
}
// The nodes and pseudo-elements of `of` whose first box has no box in
// `other`, or (`rects`) another border box than its first box there.
static int64_t nodes_unmatched(const flow_tree_t *of, const FMap *of_pseudo, const flow_tree_t *other,
                               const FMap *other_pseudo, bool rects)
{
    int64_t n = 0;
    for (const flow_box_t *b = of->root; b != NULL; b = box_after(b)) {
        if (b->node == NULL)
            continue;
        const flow_box_t *was;
        if (b->pseudo == GARB_PSEUDO_NONE) {
            if (flow_box_for(of, b->node) != b) continue;
            was = flow_box_for(other, b->node);
        } else {
            const os64_html_node_t *gen = box_styled_node(of->styles, b);
            if (gen == NULL || f_map_get(of_pseudo, gen) != b) continue;
            const os64_html_node_t *there = box_styled_node(other->styles, b);
            was = there != NULL ? f_map_get(other_pseudo, there) : NULL;
        }
        if (was == NULL || (rects && (was->rect.x != b->rect.x || was->rect.y != b->rect.y ||
                                      was->rect.w != b->rect.w || was->rect.h != b->rect.h)))
            n++;
    }
    return n;
}
// The nodes and pseudo-elements whose boxes moved, came or went
// (flow_profile_t.nodes_moved); -1 on no memory.
static int64_t nodes_moved(const flow_tree_t *tree, const flow_tree_t *previous)
{
    FMap now = {0}, was = {0};
    int64_t n = -1;
    if (pseudo_firsts(tree, &now) && pseudo_firsts(previous, &was))
        n = nodes_unmatched(tree, &now, previous, &was, true) + nodes_unmatched(previous, &was, tree, &now, false);
    f_map_free(&now);
    f_map_free(&was);
    return n;
}
uint64_t flow_styles_reused(const flow_tree_t *tree)
{
    return tree && tree->styles ? tree->styles->reused : 0;
}
flow_tree_t *flow_layout_restyled(const os64_html_document_t *doc, const os64_page_t *model,
                                  int32_t width, const flow_env_t *env, const flow_tree_t *previous,
                                  flow_profile_t *profile, int64_t (*clock)(void *), void *clock_ctx)
{
    return flow_layout_incremental(doc, model, width, env, previous, NULL, profile, clock, clock_ctx);
}
flow_tree_stats_t flow_tree_stats(const flow_tree_t *tree)
{
    flow_tree_stats_t out = {0};
    if (tree == NULL) return out;
    if (tree->styles != NULL) out.styles_bytes = tree->styles->arena.reserved;
    if (tree->boxes != NULL) {
        out.boxes_bytes = tree->boxes->arena.reserved;
        out.boxes = tree->boxes->count;
    }
    if (tree->layout != NULL) out.lines_bytes = tree->layout->arena.reserved;
    out.public_bytes = tree->arena.reserved;
    return out;
}

flow_reuse_stats_t flow_reuse_stats(const flow_tree_t *tree)
{
    return tree ? tree->reuse_stats : (flow_reuse_stats_t){0};
}
const char *flow_role_name(flow_role_t role)
{
    static const char *const kNames[FLOW_ROLES] = {
        [FLOW_ROLE_ITEM] = "item", [FLOW_ROLE_FLEX] = "flex", [FLOW_ROLE_GRID] = "grid",
        [FLOW_ROLE_POSITIONED] = "positioned", [FLOW_ROLE_OUT_OF_FLOW] = "absolute",
        [FLOW_ROLE_TRANSFORMED] = "transformed", [FLOW_ROLE_FLOAT] = "float", [FLOW_ROLE_ATOMIC] = "atomic",
        [FLOW_ROLE_CONTAINER] = "containing block", [FLOW_ROLE_INLINE] = "positioned inline",
        [FLOW_ROLE_ALT_TEXT] = "alt text", [FLOW_ROLE_KIND] = "not a block",
    };
    return role < FLOW_ROLES ? kNames[role] : "?";
}
const char *flow_intrinsic_refusal_name(flow_intrinsic_refusal_t why)
{
    static const char *const kNames[FLOW_INTRINSIC_NREFUSALS] = {
        [FLOW_INTRINSIC_HEIGHT] = "another height", [FLOW_INTRINSIC_ORDER] = "measured before it",
        [FLOW_INTRINSIC_KNOWN] = "other widths here", [FLOW_INTRINSIC_TABLE] = "a table",
    };
    return why < FLOW_INTRINSIC_NREFUSALS ? kNames[why] : "?";
}
flow_tree_t *flow_layout_incremental(const os64_html_document_t *doc, const os64_page_t *model,
                                    int32_t width, const flow_env_t *env,
                                    const flow_tree_t *previous, const flow_reuse_inputs_t *inputs,
                                    flow_profile_t *profile, int64_t (*clock)(void *), void *clock_ctx)
{
    Profile timing = {profile, clock, clock_ctx};
    if (profile) os64_memset(profile, 0, sizeof(*profile));
    if (doc == NULL || env == NULL || env->text == NULL || env->fonts == NULL || width < 0)
        return NULL;
    // One viewport height for the cascade's `vh` and the initial containing
    // block, or none.
    if (env->cascade != NULL && garb_cascade_env(env->cascade).height != env->viewport_height)
        return NULL;
    flow_tree_t *tree = os64_calloc(1, sizeof(*tree));
    if (tree == NULL)
        return NULL;
    tree->serial = __atomic_add_fetch(&s_tree_serials, 1, __ATOMIC_RELAXED);
    tree->doc = doc;
    tree->pin = os64_html_pin(doc);
    if (tree->pin == 0 || (model != NULL && !os64_page_retain(model))) {
        flow_free(tree);
        return NULL;
    }
    tree->model = model;
    // The public boxes mirror what pass 3 placed, one for each box and
    // fragment, so the budgeted arenas already bound them: no cap of their
    // own, which would turn a page the budget cut short into no page.
    tree->arena.cap = SIZE_MAX;
    tree->restyle.cap = F_RESTYLE_ROOM;
    tree->now_ms = env->now_ms;
    tree->zoom = env->zoom;
    tree->tick_ms = env->now_ms;
    tree->live = -1;
    int64_t began = profile_clock(&timing);
    if (inputs) {
        reuse_source_prepare(tree, previous, width, env, inputs);
        if (profile) profile_elapsed(&timing, began, &profile->layout_us);
        began = profile_clock(&timing);
    }
    tree->styles = f_style_build_reusing(doc, model, env, previous ? previous->styles : NULL,
                                         profile != NULL && clock != NULL);
    if (profile) {
        profile_elapsed(&timing, began, &profile->style_us);
        profile->elements = tree->styles ? tree->styles->map.count : 0;
    }
    if (tree->styles) {
        began = profile_clock(&timing);
        tree->boxes = f_boxes_build(doc, model, tree->styles, env);
        if (profile) {
            profile_elapsed(&timing, began, &profile->boxes_us);
            profile->boxes = tree->boxes ? tree->boxes->count : 0;
        }
    }
    if (tree->boxes) {
        began = profile_clock(&timing);
        FReuseMatch *match = NULL;
        if (inputs) {
            tree->reuse = reuse_snapshot_new(tree, width, env, inputs);
            // The role counter is the profile's: it counts only when a
            // profiled layout gave a clock.
            match = reuse_match_new(tree, previous, env, profile ? clock : NULL, clock_ctx);
        }
        tree->layout = f_layout_reusing(tree->boxes, doc, model, env, width, match,
                                         inputs ? &tree->reuse_stats : NULL);
        os64_free(match);
        if (profile) {
            profile_elapsed(&timing, began, &profile->layout_us);
            profile->measures = tree->layout ? tree->layout->measures : 0;
            profile->reused = tree->layout ? tree->layout->reused : 0;
        }
    }
    if (tree->layout == NULL) {
        flow_free(tree);
        return NULL;
    }
    began = profile_clock(&timing);
    tree->incomplete = tree->layout->incomplete;
    const FBox *root = tree->boxes->root;
    if (root != NULL && root->placed) {
        Build bd = {.t = tree, .view_w = width,
                    .view_h = (int32_t)((f_css_units(env, env->viewport_height) + 32) / 64)};
        if (bd.view_h <= 0)
            bd.view_h = flow_height(tree);
        flow_box_t *none = NULL;
        tree->root = public_box(&bd, root, NULL, &none, kNoClip);
        f_map_free(&bd.frames);
        f_map_free(&bd.ports);
        // Out of memory for the public boxes is out of memory for the
        // page: nothing half-built is handed over.
        if (bd.failed || !stack_build(tree)) {
            if (profile) profile_elapsed(&timing, began, &profile->public_us);
            flow_free(tree);
            return NULL;
        }
        motion_stacked(tree);
        tree->reach_base_w = tree->layout->width;
        tree->reach_base_h = tree->layout->height;
        tree->reach_base_ranges = tree->nscrollers > 0
            ? os64_malloc((size_t)tree->nscrollers * sizeof(*tree->reach_base_ranges)) : NULL;
        for (int32_t i = 0; tree->reach_base_ranges != NULL && i < tree->nscrollers; i++)
            tree->reach_base_ranges[i] = tree->scrollers[i]->range;
        reach_stacked(tree);
        sticky_reach_scrolled(tree);
        ink_reach(tree->root, tree->zoom);
    }
    if (!ticking_build(tree) || !f_timeline_end(tree->styles->timeline, !tree->incomplete)) {
        if (profile) profile_elapsed(&timing, began, &profile->public_us);
        flow_free(tree);
        return NULL;
    }
    if (profile) profile_elapsed(&timing, began, &profile->public_us);
    if (inputs) {
        began = profile_clock(&timing);
        reuse_snapshot_finish(tree);
        if (!tree->incomplete)
            pending_open(tree);
        if (profile) profile_elapsed(&timing, began, &profile->layout_us);
    }
    if (profile) {
        bool compared = tree->styles->compared;
        profile->styles_paint = compared ? tree->styles->changed_paint : 0;
        profile->styles_layout = compared ? tree->styles->changed_layout : tree->styles->map.count;
        profile->nodes_moved = clock != NULL && compared ? nodes_moved(tree, previous) : -1;
    }
    return tree;
}

static bool meets(os64_gui_rect_t a, os64_gui_rect_t b);
static bool block_level(flow_box_kind_t k);
static os64_gui_rect_t doc_rect_of(const flow_box_t *box, os64_gui_rect_t local, flow_point_t scroll);
static os64_gui_rect_t space_rect(const flow_frame_t *f, os64_gui_rect_t r, flow_point_t scroll);

// Whether a box can be seen in `view`: all it paints — its overflow and
// what its ink reaches past it (a shadow, a glyph's overhang, the like
// from a box inside it), and what its own filter and every filtered
// ancestor's spread all of that (flow_filter_reach, summed: a bound) —
// where the page paints it, through any transform,
// and `reach` px past that on every side, for a text shadow a frame may
// cast farther than the ink holds (FMotion.text_reach). The ink already
// holds the shadow on show, so the reach counts it twice: a bound, which
// is all the question needs. A background the canvas takes is the
// canvas's to paint (may_own_canvas). A reach of a quarter of what a
// coordinate can say or more is taken as seen from anywhere: a rect grown
// that far is past what one can hold, and taking it as seen can cost a
// layout, never miss one.
static bool box_seen(const flow_box_t *b, os64_gui_rect_t view, flow_point_t scroll, int32_t reach)
{
    if (reach >= INT32_MAX / 4)
        return true;
    os64_gui_rect_t o = b->overflow;
    int64_t f[4] = {0, 0, 0, 0};
    for (const flow_box_t *a = b; a != NULL; a = a->parent) {
        int32_t one[4];
        flow_filter_reach(a, one);
        for (int k = 0; k < 4; k++)
            f[k] = f[k] + one[k] < INT32_MAX / 4 ? f[k] + one[k] : INT32_MAX / 4;
    }
    os64_gui_rect_t inked =
        rect_from((int64_t)o.x - b->ink[FLOW_LEFT] - f[FLOW_LEFT] - reach,
                  (int64_t)o.y - b->ink[FLOW_TOP] - f[FLOW_TOP] - reach,
                  (int64_t)o.x + o.w + b->ink[FLOW_RIGHT] + f[FLOW_RIGHT] + reach,
                  (int64_t)o.y + o.h + b->ink[FLOW_BOTTOM] + f[FLOW_BOTTOM] + reach);
    return meets(doc_rect_of(b, inked, scroll), view);
}

// The box that stands for what an element's box `b` draws. An inline
// element's box is its piece on one line, and it may have pieces on many,
// in several anonymous blocks when it is split round a block inside it;
// its text and that block sit beside its pieces, not in them. The nearest
// block with an element of its own holds every piece, the text and the
// split blocks, so its box stands for them, more than the element draws. A
// positioned box inside it may be drawn outside that block; such a box is
// stacked, and the stacked boxes have a rule of their own. Any other box
// stands for itself.
static const flow_box_t *pieces_holder(const flow_box_t *b)
{
    if (b->kind == FLOW_BOX_SPAN)
        while (b->parent != NULL && !(block_level(b->kind) && b->node != NULL))
            b = b->parent;
    return b;
}

// Whether what an element draws, its first box `b`, can be seen, by the box
// that stands for it (pieces_holder) — which can cost a layout the element
// did not need and never one it did.
static bool pieces_seen(const flow_box_t *b, os64_gui_rect_t view, flow_point_t scroll, int32_t reach)
{
    return box_seen(pieces_holder(b), view, scroll, reach);
}

// Whether what element `n` animates in place can be seen, `reach` past
// its ink (box_seen): its own boxes, or, for an element that makes none
// (`display: contents`), whose inherited values its descendants draw, the
// nearest boxes inside it — each one's overflow standing for what is
// inside it.
static bool motion_seen(const flow_tree_t *tree, const os64_html_node_t *n, os64_gui_rect_t view,
                        flow_point_t scroll, int32_t reach)
{
    const flow_box_t *b = f_map_get(&tree->first, n);
    if (b != NULL)
        return pieces_seen(b, view, scroll, reach);
    const os64_html_document_t *doc = tree_doc(tree);
    for (const os64_html_node_t *c = os64_html_flat_first_child(doc, n); c != NULL;) {
        b = f_map_get(&tree->first, c);
        if (b != NULL && pieces_seen(b, view, scroll, reach))
            return true;
        c = flat_after(doc, n, c, b == NULL);
    }
    return false;
}

// Whether `n` may be the element whose background the canvas takes and
// paints over the whole view, wherever its box is: the root, or the body
// its child, the canvas's when the root has none (Backgrounds 3 § 2.11).
// Which one does depends on the painter's pictures as well as the styles,
// so both count as seen: a layout early, at most, for the one whose
// background the canvas does not take, and never late.
static bool may_own_canvas(const flow_tree_t *tree, const os64_html_node_t *n)
{
    const os64_html_node_t *root = tree->root != NULL ? tree->root->node : NULL;
    return root != NULL &&
           (n == root || (n->parent == root && n->kind == OS64_HTML_ELEMENT && n->tag == OS64_HTML_TAG_BODY));
}

// Whether a background of `s` is cut to the text inside its box: drawn
// through that text, a box drawn outside the element among it
// (flow_visit_text_clip).
static bool clips_to_text(const flow_style_t *s)
{
    for (int32_t i = 0; i < flow_background_layers(s); i++)
        if (flow_background_layer(s, i).clip == FLOW_EDGE_TEXT)
            return true;
    return false;
}

bool flow_motion_pending(const flow_tree_t *tree)
{
    if (tree == NULL || tree->styles == NULL)
        return false;
    for (int32_t i = 0; i < tree->styles->nanimated; i++) {
        const FStyled *st = f_style_of(tree->styles, tree->styles->animated[i]);
        // An element that ticks is asked at the time its holds are of.
        if (st != NULL && st->motion != NULL &&
            f_motion_next(st->motion, st->motion->ticks ? st->motion->at : (double)tree->now_ms, NULL) <
                INFINITY)
            return true;
    }
    return false;
}

// What one animated element makes due, of the properties `only` names
// (NULL for all): for a layout (`ticks` false), every change of an element
// that does not tick and a ticking one's phase edges, from the layout's
// time; for a tick, a ticking element's other changes, from the time its
// style is at — none once the tree's ticks have reached its next edge,
// which is the layout's to show, and none at or past it.
static double element_due(const flow_tree_t *tree, const FMotion *m, const FProps *only, bool ticks)
{
    if (!m->ticks)
        return ticks ? INFINITY : f_motion_next(m, (double)tree->now_ms, only);
    if (!ticks)
        return f_motion_next_of(m, (double)tree->now_ms, only, F_NEXT_EDGES);
    if ((double)tree->tick_ms >= m->edge)
        return INFINITY;
    double next = f_motion_next_of(m, m->at, only, F_NEXT_VALUES);
    return next < m->edge ? next : INFINITY;
}

// Each element above stacked box `b` that has a style, nearest first, with
// what reaches `b` from it: `ask`, what it hands down to every box inside
// it (the inherited properties, and a fade) and what `b` and every element
// between them took from it by keyword (FStyled.taken; an element with no
// style of its own is taken to take everything; `inherit` takes a
// background too); and `through`, when the element's background is cut to
// its text and that clip holds `b` (neither `b` nor a box between them
// leaves it, flow_visit_text_clip), so that everything about the element
// is drawn through `b`. `visit` answers whether to go on up. The one rule
// for what an element's values reach in a box drawn outside it, which is
// both when the element is due where `b` is seen (motion_due) and what a
// changed element repaints there (flow_layout_parts).
static void stacked_from(const flow_tree_t *tree, const flow_box_t *b,
                         bool (*visit)(void *ctx, const os64_html_node_t *a, const FStyled *st,
                                       const FProps *ask, bool through),
                         void *ctx)
{
    FProps handed = {{0}};
    for (int p = 0; p < GARB_NPROPS; p++)
        if (garb_prop_inherited((garb_prop_t)p) || p == GARB_OPACITY)
            f_props_add(&handed, (garb_prop_t)p);
    const FStyled *own = f_style_of(tree->styles, b->node);
    const os64_html_node_t *up = f_flat_parent(tree_doc(tree), b->node);
    // A pseudo-element's box names its originating element
    // (flow_box_t.pseudo): what it takes is its own record's, and the
    // first element it takes from is that one.
    if (b->pseudo != GARB_PSEUDO_NONE) {
        const os64_html_node_t *gen = own != NULL ? own->pseudo[b->pseudo == GARB_PSEUDO_BEFORE ? 0 : 1] : NULL;
        own = gen != NULL ? f_style_of(tree->styles, gen) : NULL;
        up = b->node;
    }
    FProps took;
    for (int w = 0; w < F_PROP_WORDS; w++)
        took.w[w] = own != NULL ? own->taken.w[w] : ~(uint64_t)0;
    bool in_clip = !leaves_text_clip(b);
    for (const os64_html_node_t *a = up; a != NULL; a = f_flat_parent(tree_doc(tree), a)) {
        const FStyled *st = a->kind == OS64_HTML_ELEMENT ? f_style_of(tree->styles, a) : NULL;
        if (st != NULL) {
            FProps ask;
            for (int w = 0; w < F_PROP_WORDS; w++)
                ask.w[w] = handed.w[w] | took.w[w];
            if (!visit(ctx, a, st, &ask, in_clip && clips_to_text(&st->style)))
                return;
            for (int w = 0; w < F_PROP_WORDS; w++)
                took.w[w] &= st->taken.w[w];
        }
        const flow_box_t *ab = f_map_get(&tree->first, a);
        if (ab != NULL && leaves_text_clip(ab))
            in_clip = false;
    }
}

// motion_due's walk of the stacked boxes (stacked_from): stacked box `b`,
// `seen` in the view by its own ink, makes each animated element it takes
// from due by what reaches it, judged by that element's text reach.
typedef struct {
    const flow_tree_t *tree;
    const flow_box_t *b;
    os64_gui_rect_t view;
    flow_point_t scroll;
    bool seen, ticks;
    double now, next;
} DueAt;

static bool due_from(void *ctx, const os64_html_node_t *a, const FStyled *st, const FProps *ask,
                     bool through)
{
    DueAt *d = ctx;
    (void)a;
    if (st->motion != NULL && (d->seen || box_seen(d->b, d->view, d->scroll, st->motion->text_reach)))
        d->next = fmin(d->next, element_due(d->tree, st->motion, through ? NULL : ask, d->ticks));
    return d->next > d->now;
}

// flow_motion_due and flow_motion_tick_due: the layouts' half, or the
// ticks' (element_due), counted from the tree's time for that half.
static uint64_t motion_due(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll, bool ticks)
{
    if (tree == NULL || tree->styles == NULL || tree->styles->nanimated == 0 ||
        (ticks && tree->nticking == 0))
        return FLOW_NEVER;
    uint64_t at = ticks ? tree->tick_ms : tree->now_ms;
    double now = (double)at, next = INFINITY;
    int32_t most_reach = 0;         // the farthest any element's text shadow reaches
    for (int32_t i = 0; i < tree->styles->nanimated && next > now; i++) {
        const os64_html_node_t *n = tree->styles->animated[i];
        const FStyled *st = f_style_of(tree->styles, n);
        if (st != NULL && st->motion != NULL && st->motion->text_reach > most_reach)
            most_reach = st->motion->text_reach;
        if (st == NULL || st->motion == NULL ||
            (st->motion->in_place && !may_own_canvas(tree, n) &&
             !motion_seen(tree, n, view, scroll, st->motion->text_reach)))
            continue;
        next = fmin(next, element_due(tree, st->motion, NULL, ticks));
    }
    // What draws outside the boxes it is inside — a positioned box, a
    // fixed one, one a transform moves, none of them in their ancestors'
    // overflow: each that can be seen makes the animated elements it is
    // inside due as well, for what they hand down to it: the inherited
    // properties (a colour, visibility), the group effect (a fade), and
    // whatever the author took by keyword at every element between them
    // (FStyled.taken) — an `inherit` hands down a background too — and, for
    // an element whose background is cut to the text the box holds,
    // everything, since that background is drawn through that text,
    // wherever it is. What an element repaints of its own box alone is not
    // drawn there.
    // A text shadow is handed down too, so a box is judged by the reach of
    // the element it would take one from; one that cannot be seen even at
    // the farthest reach of any is passed by.
    // Only through a stacked box an animated element is above can that
    // element be made due (due_stacked); a page of many positioned boxes
    // and one animation walks the few, at each of the loop's turns.
    DueAt d = {tree, NULL, view, scroll, false, ticks, now, next};
    int32_t walked = tree->due_all ? tree->nstacked : tree->ndue_stacked;
    for (int32_t k = 0; k < walked && d.next > now; k++) {
        d.b = tree->stacked[tree->due_all ? k : tree->due_stacked[k]];
        if (d.b->node == NULL || !box_seen(d.b, view, scroll, most_reach))
            continue;
        d.seen = box_seen(d.b, view, scroll, 0);
        stacked_from(tree, d.b, due_from, &d);
    }
    next = d.next;
    if (!(next < INFINITY))
        return FLOW_NEVER;
    if (next <= now)
        return at;
    double up = ceil(next);
    return up >= (double)UINT64_MAX ? FLOW_NEVER : (uint64_t)up;
}

uint64_t flow_motion_due(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll)
{
    return motion_due(tree, view, scroll, false);
}

bool flow_motion_pending_in(const flow_tree_t *tree, bool ticks)
{
    if (tree == NULL || tree->styles == NULL)
        return false;
    for (int32_t i = 0; i < tree->styles->nanimated; i++) {
        const FStyled *st = f_style_of(tree->styles, tree->styles->animated[i]);
        if (st != NULL && st->motion != NULL && element_due(tree, st->motion, NULL, ticks) < INFINITY)
            return true;
    }
    return false;
}

bool flow_transitions_shown(const flow_tree_t *tree, bool ticks)
{
    if (tree == NULL || tree->styles == NULL)
        return false;
    for (int32_t i = 0; i < tree->styles->nanimated; i++) {
        const FStyled *st = f_style_of(tree->styles, tree->styles->animated[i]);
        if (st != NULL && st->motion != NULL && st->motion->ntr > 0 && (!ticks || st->motion->ticks))
            return true;
    }
    return false;
}

bool flow_transitions_ended(const flow_tree_t *tree, bool ticks)
{
    return tree != NULL && tree->styles != NULL && f_timeline_transitions_ended(tree->styles->timeline, ticks);
}

// Whether `n` or anything inside it has a box: what no box stands for
// draws nothing, wherever the view is.
static bool motion_drawn(const flow_tree_t *tree, const os64_html_node_t *n)
{
    if (f_map_get(&tree->first, n) != NULL)
        return true;
    const os64_html_document_t *doc = tree_doc(tree);
    for (const os64_html_node_t *c = os64_html_flat_first_child(doc, n); c != NULL; c = flat_after(doc, n, c, true))
        if (f_map_get(&tree->first, c) != NULL)
            return true;
    return false;
}

// A due time as motion_due answers it: `at` for one already gone.
static uint64_t due_ms(double next, uint64_t at)
{
    if (!(next < INFINITY))
        return FLOW_NEVER;
    if (next <= (double)at)
        return at;
    double up = ceil(next);
    return up >= (double)UINT64_MAX ? FLOW_NEVER : (uint64_t)up;
}

int32_t flow_motion_entries(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll,
                            flow_motion_entry_t *out, int32_t cap)
{
    if (tree == NULL || tree->styles == NULL)
        return 0;
    const FStyles *styles = tree->styles;
    for (int32_t i = 0; i < styles->nanimated && i < cap; i++) {
        const os64_html_node_t *n = styles->animated[i];
        const FStyled *st = f_style_of(styles, n);
        garb_pseudo_t pseudo = f_pseudo_of(n);
        flow_motion_entry_t e = {.node = pseudo != GARB_PSEUDO_NONE ? f_pseudo_origin(n) : n,
                                 .pseudo = (uint8_t)pseudo, .box = f_map_get(&tree->first, n),
                                 .layout_due = FLOW_NEVER,
                                 .tick_due = FLOW_NEVER};
        e.drawn = motion_drawn(tree, n);
        if (st != NULL && st->motion != NULL) {
            const FMotion *m = st->motion;
            e.in_place = m->in_place;
            e.ticks = m->ticks;
            e.seen = motion_seen(tree, n, view, scroll, m->text_reach);
            e.counted = !m->in_place || may_own_canvas(tree, n) || e.seen;
            if (st->style.animations.nname > 0)
                e.name = st->style.animations.name[0];
            e.layout_due = due_ms(element_due(tree, m, NULL, false), tree->now_ms);
            e.tick_due = due_ms(element_due(tree, m, NULL, true), tree->tick_ms);
        }
        out[i] = e;
    }
    return styles->nanimated;
}

bool flow_motion_describe(const flow_tree_t *tree, const flow_env_t *env, int32_t entry, int32_t anim,
                          flow_motion_anim_t *out)
{
    *out = (flow_motion_anim_t){.prop = -1};
    if (tree == NULL || tree->styles == NULL || entry < 0 || entry >= tree->styles->nanimated || anim < 0)
        return false;
    const os64_html_node_t *n = tree->styles->animated[entry];
    const FStyled *st = f_style_of(tree->styles, n);
    if (st == NULL || st->motion == NULL || anim >= st->motion->nanims)
        return false;
    const FMotion *m = st->motion;
    const FAnimation *a = &m->anims[anim];
    out->script = a->script != NULL;
    out->transition = anim < m->ntr;
    out->timing = a->timing;
    out->held = f_motion_held(a);
    out->local_ms = a->script == NULL ? NAN
                    : a->script->held ? a->script->hold_ms
                                      : ((double)tree->now_ms - a->script->start_ms) * a->script->rate;
    out->name = a->timing.name;
    out->nframes = a->nframes;
    for (int32_t p = 0; p < GARB_NPROPS; p++)
        if (f_props_has(&a->props, (garb_prop_t)p) && out->nprops++ == 0)
            out->prop = p;
    // Only an element that ticks keeps its own clock; one that changes
    // only at layouts is at the layout's time, with no edge of its own.
    out->at = m->ticks ? m->at : (double)tree->now_ms;
    out->edge = m->ticks ? m->edge : INFINITY;
    out->now_ms = tree->now_ms;
    out->tick_ms = tree->tick_ms;
    // A keyframe resolved against the animations' values (`over`), else
    // against its own: the layout resolves an element's that ticks.
    for (int32_t end = 0; m->ticks && m->resolved != NULL && env != NULL && out->prop >= 0 && end < 2; end++) {
        int32_t j = end == 0 ? 0 : a->nframes - 1;
        const FResolved *r = j >= 0 ? m->resolved[2 * (m->first[anim] + j) + 1] : NULL;
        if (r == NULL && j >= 0)
            r = m->resolved[2 * (m->first[anim] + j)];
        if (r != NULL)
            (void)f_computed_text_of(tree, env, n, &r->style, out->prop, end == 0 ? out->first : out->last,
                                     sizeof(out->first));
    }
    return true;
}

uint64_t flow_motion_tick_due(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll)
{
    return motion_due(tree, view, scroll, true);
}

static bool drawn_by(const flow_tree_t *tree, const os64_html_node_t *n, const os64_html_node_t **out);

void flow_census(const flow_tree_t *tree, flow_census_t *out)
{
    *out = (flow_census_t){0};
    if (tree == NULL || tree->styles == NULL)
        return;
    const os64_html_document_t *doc = tree_doc(tree);
    const os64_html_node_t *top = os64_html_document_element(doc);
    for (const os64_html_node_t *n = top; n != NULL;) {
        if (n->kind != OS64_HTML_ELEMENT) {
            n = flat_after(doc, top, n, true);
            continue;
        }
        if (f_map_get(&tree->first, n) != NULL) {
            out->boxed++;
            n = flat_after(doc, top, n, true);
            continue;
        }
        const FStyled *st = f_style_of(tree->styles, n);
        if (st != NULL && st->style.display == FLOW_DISPLAY_NONE) {
            out->none++;
            for (const os64_html_node_t *k = os64_html_flat_first_child(doc, n); k != NULL; k = flat_after(doc, n, k, true))
                out->under_none += k->kind == OS64_HTML_ELEMENT;
            n = flat_after(doc, top, n, false);
            continue;
        }
        const os64_html_node_t *by;
        if (drawn_by(tree, n, &by) && by != NULL)
            out->drawn++;
        else
            out->other++;
        n = flat_after(doc, top, n, true);
    }
}

bool flow_incomplete(const flow_tree_t *tree)
{
    return tree != NULL && tree->incomplete;
}

// Whole pixels, rounded up, held to what an int32_t can say: a page may be
// taller than that in 26.6 (thousands of height=1000000 cells).
static int32_t whole_px(int64_t u)
{
    int64_t px = (u + 63) / 64;
    return px > INT32_MAX ? INT32_MAX : px < 0 ? 0 : (int32_t)px;
}

int32_t flow_height(const flow_tree_t *tree)
{
    return tree != NULL ? whole_px(tree->layout->height) : 0;
}

int32_t flow_width(const flow_tree_t *tree)
{
    return tree != NULL ? whole_px(tree->layout->width) : 0;
}

const flow_box_t *flow_root(const flow_tree_t *tree)
{
    return tree != NULL ? tree->root : NULL;
}

static bool meets(os64_gui_rect_t a, os64_gui_rect_t b)
{
    return (int64_t)a.x < (int64_t)b.x + b.w && (int64_t)b.x < (int64_t)a.x + a.w &&
           (int64_t)a.y < (int64_t)b.y + b.h && (int64_t)b.y < (int64_t)a.y + a.h;
}

static bool holds(os64_gui_rect_t r, int32_t x, int32_t y)
{
    return x >= r.x && (int64_t)x < (int64_t)r.x + r.w && y >= r.y && (int64_t)y < (int64_t)r.y + r.h;
}

static bool block_level(flow_box_kind_t k)
{
    return k <= FLOW_BOX_CELL;
}

// A child the tree's own walks go into: not one reached from the list.
static bool in_tree(const flow_box_t *c)
{
    return block_level(c->kind) && !c->stacked;
}

typedef struct {
    const flow_tree_t *t;
    os64_gui_rect_t view;   // in the coordinates of the boxes being walked
    void (*visit)(void *ctx, const flow_box_t *box);
    void *ctx;
} Visit;

// A rect moved by an offset, its edges held to what an int32_t says.
static os64_gui_rect_t moved(os64_gui_rect_t r, int64_t dx, int64_t dy)
{
    return rect_from((int64_t)r.x + dx, (int64_t)r.y + dy, (int64_t)r.x + r.w + dx,
                     (int64_t)r.y + r.h + dy);
}

// The frames already worked out in one lookup, each once: a sticky box's
// push is worked from its outer one's frame and its scrollport's, which are
// often the same, so without this a nest of them costs twice as much per
// level. The build bounds how many a sticky box's lookup meets
// (F_FRAME_DEPS); past that a lookup is remembered no further, which costs
// a chain of scroll containers nothing, since each is worked from one.
// `untransformed`: every transform left out, as layout geometry sees a box
// (flow_box_layout_offset).
typedef struct {
    const flow_frame_t *s[F_FRAME_DEPS];
    flow_point_t at[F_FRAME_DEPS];
    int32_t n;
    bool untransformed;
} Frames;

static flow_point_t frame_of(Frames *m, const flow_frame_t *s, bool fixed, flow_point_t scroll);

// How far a sticky box is pushed along one axis (CSS Position 3 § 3.4).
// The view is the scrollport's [v0, v1] less the insets that are set, and
// no smaller than the box: where it is, its end edge gives way (possibly
// past the scrollport), so a box taller than its view shows its start.
// The end edge is pushed back inside the view, then the start edge, which
// wins where both cannot hold — top over bottom, left over right — and the
// push is held to the room its containing block leaves.
static int64_t push(int64_t b0, int64_t b1, int64_t v0, int64_t v1, const flow_frame_t *s,
                    int start, int end, int axis)
{
    int64_t lo = v0 + (s->has[start] ? s->inset[start] : 0);
    int64_t hi = v1 - (s->has[end] ? s->inset[end] : 0);
    if (hi - lo < b1 - b0)
        hi = lo + (b1 - b0);
    int64_t d = 0;
    if (s->has[end] && b1 > hi)
        d = hi - b1;
    if (s->has[start] && b0 + d < lo)
        d = lo - b0;
    return d < s->lo[axis] ? s->lo[axis] : d > s->hi[axis] ? s->hi[axis] : d;
}

// Where a sticky box's scrollport is, in the coordinates of the frame it is
// in — the frame being moved by `at` — and how far that pushes the box.
static flow_point_t shift(Frames *m, const flow_frame_t *s, flow_point_t at, flow_point_t scroll)
{
    int64_t vx = scroll.x, vy = scroll.y, vw = s->view_w, vh = s->view_h;
    if (s->port != NULL) {
        flow_point_t o = frame_of(m, s->port->frame, s->port->fixed, scroll);
        vx = (int64_t)s->port_rect.x + o.x;
        vy = (int64_t)s->port_rect.y + o.y;
        vw = s->port_rect.w;
        vh = s->port_rect.h;
    }
    vx -= at.x;
    vy -= at.y;
    os64_gui_rect_t r = s->box->rect;
    int64_t dx = push(r.x, (int64_t)r.x + r.w, vx, vx + vw, s, FLOW_LEFT, FLOW_RIGHT, 0);
    int64_t dy = push(r.y, (int64_t)r.y + r.h, vy, vy + vh, s, FLOW_TOP, FLOW_BOTTOM, 1);
    return (flow_point_t){edge32(dx), edge32(dy)};
}

// A frame's offset in the coordinates it is PAINTED in: the scroll under a
// fixed box, then each frame's move, outermost first, each worked in the
// frame the one outside it moved — a sticky box's push, a scroll
// container's scroll position taken back, a translation's `by`. A sticky
// box that does not move is where the frame it is in puts it. A frame
// drawn THROUGH its matrix is where those coordinates begin: inside it,
// everything is painted in its own, and nothing outside moves it
// (to_space and from_space cross it).
static flow_point_t frame_of(Frames *m, const flow_frame_t *s, bool fixed, flow_point_t scroll)
{
    s = s != NULL ? s->mover : NULL;
    if (s != NULL && s->kind == F_FRAME_TRANSFORM && s->through && !m->untransformed)
        return (flow_point_t){0, 0};
    if (s == NULL)
        return fixed ? scroll : (flow_point_t){0, 0};
    for (int32_t i = 0; i < m->n; i++)
        if (m->s[i] == s)
            return m->at[i];
    flow_point_t at = frame_of(m, s->outer, fixed, scroll);
    flow_point_t d = s->kind == F_FRAME_SCROLL      ? (flow_point_t){-s->at.x, -s->at.y}
                   : s->kind != F_FRAME_TRANSFORM ? shift(m, s, at, scroll)
                   : m->untransformed || s->through ? (flow_point_t){0, 0}
                                                  : s->by;
    flow_point_t here = {edge32((int64_t)at.x + d.x), edge32((int64_t)at.y + d.y)};
    if (m->n < F_FRAME_DEPS) {
        m->s[m->n] = s;
        m->at[m->n++] = here;
    }
    return here;
}

flow_point_t flow_box_doc_offset(const flow_box_t *box, flow_point_t scroll)
{
    Frames m = {.n = 0};
    return box != NULL ? frame_of(&m, box->frame, box->fixed, scroll) : (flow_point_t){0, 0};
}

flow_point_t flow_box_layout_offset(const flow_box_t *box, flow_point_t scroll)
{
    Frames m = {.n = 0, .untransformed = true};
    return box != NULL ? frame_of(&m, box->frame, box->fixed, scroll) : (flow_point_t){0, 0};
}

// The innermost frame drawn through its matrix along `f` and those outside
// it, or NULL: whose coordinates a box in `f` is painted in.
static const flow_frame_t *inner_through(const flow_frame_t *f)
{
    for (; f != NULL; f = f->outer)
        if (f->kind == F_FRAME_TRANSFORM && f->through)
            return f;
    return NULL;
}

// A point painted in the coordinates of frame `f`'s drawn-through frame
// taken out to the page's: through each drawn-through frame's matrix and
// then the offset of the frame outside it, innermost first. In long double
// the whole way, narrowed only by the caller: scale(1e308) inside
// scale(1e-308) passes 1e310 between them, and a double would lose it.
static void from_space(const flow_frame_t *f, flow_point_t scroll, long double *x,
                       long double *y)
{
    Frames m = {.n = 0};
    for (const flow_frame_t *t = inner_through(f); t != NULL; t = inner_through(t->outer)) {
        const double *a = t->affine;
        long double px = *x, py = *y;
        flow_point_t o = frame_of(&m, t->outer, t->box->fixed, scroll);
        *x = a[0] * px + a[2] * py + a[4] + o.x;
        *y = a[1] * px + a[3] * py + a[5] + o.y;
    }
}

// x * y as p + e exactly, Dekker's two-product: each split into halves of
// 26 and 27 bits (Veltkamp), whose products a double holds exactly. Valid
// while the split's 2^27 cannot overflow and no partial underflows.
static void two_product(double x, double y, double *p, double *e)
{
    const double split = 134217729.0;   // 2^27 + 1
    double t = split * x, xh = t - (t - x), xl = x - xh;
    t = split * y;
    double yh = t - (t - y), yl = y - yh;
    *p = x * y;
    *e = ((xh * yh - *p) + xh * yl + xl * yh) + xl * yl;
}

// `x` as m 2^e, m in [1, 2) or 0, by powers of two — exact for any finite
// double, a subnormal's included.
static double unit_part(double x, int *e)
{
    *e = 0;
    if (x == 0 || !isfinite(x))
        return x;
    double m = fabs(x);
    while (m >= 0x1p+64) { m *= 0x1p-64; *e += 64; }
    while (m < 0x1p-64) { m *= 0x1p+64; *e -= 64; }
    while (m >= 2) { m *= 0.5; *e += 1; }
    while (m < 1) { m *= 2; *e -= 1; }
    return x < 0 ? -m : m;
}

// 2^e in long double, whose exponent holds any product of two doubles.
static long double power_of_two(int e)
{
    long double r = 1, step = e < 0 ? 0x1p-64L : 0x1p+64L;
    int n = e < 0 ? -e : e;
    for (; n >= 64; n -= 64)
        r *= step;
    for (; n > 0; n--)
        r *= e < 0 ? 0.5L : 2.0L;
    return r;
}

// x y exactly, as hi + lo in long double: each factor's unit part
// multiplied as an exact pair (two_product, which they cannot over- or
// underflow), its powers of two put back in long double — exactly, since
// each half is a double's 53 bits and the scale a power of two.
static void exact_product(double x, double y, long double *hi, long double *lo)
{
    int ex, ey;
    double mx = unit_part(x, &ex), my = unit_part(y, &ey);
    double p, e;
    two_product(mx, my, &p, &e);
    long double s = power_of_two(ex + ey);
    *hi = (long double)p * s;
    *lo = (long double)e * s;
}

// The 2x2 determinant a d - b c, for any finite doubles, without losing it
// to range or to cancellation: each product exact as a pair
// (exact_product), the heads' difference exact where they are close
// (Sterbenz, each head a double's 53 bits), the tails added after.
static long double determinant(double a, double b, double c, double d)
{
    long double h1, l1, h2, l2;
    exact_product(a, d, &h1, &l1);
    exact_product(b, c, &h2, &l2);
    return (h1 - h2) + (l1 - l2);
}

bool flow_affine_invert(const double m[6], double inv[6])
{
    // The determinant exact for any finite entries (determinant()), and so
    // are the translation's numerators, c f - d e and b e - a f, which are
    // 2x2 determinants too (from the inverse's rounded rows a cancellation
    // would leave nothing: {2^-52, 0, 1 - 2^-52, 1, 1, 1 + 2^-52} gave -0
    // for -2^-52); each divided once, in long double. A matrix however
    // huge, tiny, lopsided or nearly singular — matrix(2^52, 2^52 - 1,
    // 2^52 + 1, 2^52, 0, 0), determinant 1, at any scale and with its
    // entries spread across a double's range — comes back whenever its
    // inverse is finite, each entry within a few long-double roundings.
    long double a = m[0], b = m[1], c = m[2], d = m[3];
    long double det = determinant(m[0], m[1], m[2], m[3]);
    if (det == 0)
        return false;
    long double r[6] = {d / det, -b / det, -c / det, a / det,
                        determinant(m[2], m[3], m[4], m[5]) / det,
                        determinant(m[1], m[0], m[5], m[4]) / det};
    for (int i = 0; i < 6; i++) {
        inv[i] = (double)r[i];
        if (!isfinite(inv[i]))
            return false;
    }
    return true;
}

// The page's point (x, y) taken in to the coordinates frame `f`'s
// drawn-through frame paints in: outermost first, each frame's outside
// offset taken off and its matrix undone. False where a matrix cannot be
// undone — a scale of 0, which draws nothing to point at. In long double
// the whole way, as from_space.
static bool to_space(const flow_frame_t *f, flow_point_t scroll, long double *x,
                     long double *y)
{
    const flow_frame_t *t = inner_through(f);
    if (t == NULL)
        return true;
    if (!to_space(t->outer, scroll, x, y))
        return false;
    Frames m = {.n = 0};
    flow_point_t o = frame_of(&m, t->outer, t->box->fixed, scroll);
    double inv[6];
    if (!flow_affine_invert(t->affine, inv))
        return false;
    long double px = *x - o.x, py = *y - o.y;
    *x = inv[0] * px + inv[2] * py + inv[4];
    *y = inv[1] * px + inv[3] * py + inv[5];
    return isfinite(*x) && isfinite(*y);
}

// The pixel a point taken through a matrix falls in, a whole pixel within
// a millionth being that pixel (affine_bounds' rule).
static double pixel_of(double v)
{
    return floor(v + 1e-6);
}

bool flow_box_point(const flow_box_t *box, flow_point_t scroll, int32_t x, int32_t y,
                    flow_point_t *out)
{
    if (box == NULL)
        return false;
    long double lx = x, ly = y;
    if (!to_space(box->frame, scroll, &lx, &ly))
        return false;
    flow_point_t o = flow_box_doc_offset(box, scroll);
    double px = pixel_of((double)lx) - o.x, py = pixel_of((double)ly) - o.y;
    if (!(px >= INT32_MIN && px <= INT32_MAX && py >= INT32_MIN && py <= INT32_MAX))
        return false;
    *out = (flow_point_t){(int32_t)px, (int32_t)py};
    return true;
}

bool flow_box_through(const flow_box_t *box, flow_point_t scroll, double m[6],
                      os64_gui_rect_t *clip, flow_point_t *upright)
{
    const flow_frame_t *t = box != NULL ? box->frame : NULL;
    if (t == NULL || t->box != box || t->kind != F_FRAME_TRANSFORM || !t->through)
        return false;
    Frames fm = {.n = 0};
    flow_point_t o = frame_of(&fm, t->outer, box->fixed, scroll);
    os64_memcpy(m, t->affine, 6 * sizeof(double));
    m[4] += o.x;
    m[5] += o.y;
    // What clips it from outside is every frame's clip out to the group it
    // is laid in, as flow_box_doc_clip meets them: a scroll container's
    // is its own frame's, which hands its content none.
    if (clip != NULL) {
        *clip = t->clips ? moved(t->clip, o.x, o.y) : clip_rect(kNoClip);
        const flow_frame_t *end = inner_through(t->outer);
        for (const flow_frame_t *s = t->outer; s != NULL && s != end; s = s->outer)
            if (s->clips) {
                flow_point_t at = frame_of(&fm, s->outer, s->box->fixed, scroll);
                *clip = meet(*clip, moved(s->clip, at.x, at.y));
            }
    }
    if (upright != NULL)
        *upright = (flow_point_t){edge32((int64_t)o.x + t->by.x), edge32((int64_t)o.y + t->by.y)};
    return true;
}

bool flow_box_doc_map(const flow_box_t *box, flow_point_t scroll, double m[6])
{
    if (box == NULL)
        return false;
    // from_space's walk as one matrix: the box's offset, then each
    // drawn-through frame's matrix and the offset outside it, innermost
    // first.
    flow_point_t o = flow_box_doc_offset(box, scroll);
    long double r[6] = {1, 0, 0, 1, o.x, o.y};
    Frames fm = {.n = 0};
    for (const flow_frame_t *t = inner_through(box->frame); t != NULL; t = inner_through(t->outer)) {
        const double *a = t->affine;
        flow_point_t at = frame_of(&fm, t->outer, t->box->fixed, scroll);
        long double q[6] = {a[0] * r[0] + a[2] * r[1], a[1] * r[0] + a[3] * r[1],
                            a[0] * r[2] + a[2] * r[3], a[1] * r[2] + a[3] * r[3],
                            a[0] * r[4] + a[2] * r[5] + a[4] + at.x, a[1] * r[4] + a[3] * r[5] + a[5] + at.y};
        os64_memcpy(r, q, sizeof(r));
    }
    for (int i = 0; i < 6; i++) {
        m[i] = (double)r[i];
        if (!isfinite(m[i]))
            return false;
    }
    return true;
}

int32_t flow_background_layers(const flow_style_t *s)
{
    return s->backgrounds.nimage;
}

// Layer `i` of a list of layers, each list repeated to the images' count.
static flow_layer_t layer_of(const flow_backgrounds_t *b, int32_t i)
{
    const flow_bg_image_t *im = &b->image[i % b->nimage];
    const flow_bg_size_t *sz = &b->size[i % b->nsize];
    return (flow_layer_t){im->url,
                          im->len,
                          im->sheet,
                          im->gradient,
                          b->repeat[i % b->nrepeat],
                          {b->x[i % b->nx], b->y[i % b->ny]},
                          sz->fit,
                          {sz->size[0], sz->size[1]},
                          b->origin[i % b->norigin],
                          b->clip[i % b->nclip]};
}

flow_layer_t flow_background_layer(const flow_style_t *s, int32_t i)
{
    return layer_of(&s->backgrounds, i);
}

int32_t flow_mask_layers(const flow_style_t *s)
{
    return s->masks.layers.nimage;
}

flow_mask_layer_t flow_mask_layer(const flow_style_t *s, int32_t i)
{
    const flow_masks_t *m = &s->masks;
    return (flow_mask_layer_t){layer_of(&m->layers, i), m->composite[i % m->ncomposite],
                               m->mode[i % m->nmode]};
}

bool flow_masked(const flow_box_t *box)
{
    return f_masked(box->style, f_atom(box));
}

bool flow_background_has_image(const flow_style_t *s)
{
    for (int32_t i = 0; i < s->backgrounds.nimage; i++)
        if (s->backgrounds.image[i].url != NULL || s->backgrounds.image[i].gradient != NULL)
            return true;
    return false;
}

void flow_box_radii(const flow_box_t *box, int32_t radii[4][2])
{
    // Each radius as written, never capped on its own: a cap would change
    // the corner's shape before the common reduction below, which must
    // scale the radii a page wrote (§ 5.5's overlapping-curves rule).
    int64_t r[4][2], size[2] = {box != NULL ? box->rect.w : 0, box != NULL ? box->rect.h : 0};
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 2; k++) {
            int64_t v = box != NULL ? round_px(f_len(box->style->radius[c][k], size[k] * 64)) : 0;
            r[c][k] = v < 0 ? 0 : v;
        }
    // Along each side, the two radii that meet it: top (TL, TR across),
    // right (TR, BR down), bottom (BR, BL across), left (BL, TL down). The
    // smallest side over its sum, when below 1, scales every radius.
    static const int kSide[4][3] = {{0, 1, 0}, {1, 2, 1}, {2, 3, 0}, {3, 0, 1}};
    int64_t num = 1, den = 1;
    for (int s = 0; s < 4; s++) {
        int axis = kSide[s][2];
        int64_t sum = r[kSide[s][0]][axis] + r[kSide[s][1]][axis];
        // f_len holds a length to LEN_MAX, so a radius is at most ~2^31
        // pixels, a side's sum 2^32 and a side 2^31: each product is under
        // 2^63, and unsigned 64 bits hold it — no 128-bit arithmetic, whose
        // division is a libgcc helper the freestanding link has not got.
        if (sum > 0 && (uint64_t)size[axis] * (uint64_t)den < (uint64_t)sum * (uint64_t)num) {
            num = size[axis];
            den = sum;
        }
    }
    // Scaled, a radius is no longer than its side, so it fits an int32_t
    // as the box does — and one written longer than its side, with no other
    // along it, is scaled to the side (a 100px corner of a 50px box is 50).
    // r * num is under 2^62.
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 2; k++)
            radii[c][k] = (int32_t)(r[c][k] * num / den);
}

// Where it is: in a drawn-through frame, the bounds of its four corners
// taken out through every matrix (CSSOM View's rect of a transformed box),
// whole pixels holding all of them.
os64_gui_rect_t flow_box_doc_rect(const flow_box_t *box, flow_point_t scroll)
{
    if (box == NULL)
        return (os64_gui_rect_t){0, 0, 0, 0};
    return doc_rect_of(box, box->rect, scroll);
}

os64_gui_rect_t flow_box_doc_rect_of(const flow_box_t *box, os64_gui_rect_t local, flow_point_t scroll)
{
    if (box == NULL)
        return (os64_gui_rect_t){0, 0, 0, 0};
    return doc_rect_of(box, local, scroll);
}

// A rect in box `box`'s coordinates where the page paints it: moved by the
// frames it is in, and through each drawn-through transform, the bounds
// of its corners.
static os64_gui_rect_t doc_rect_of(const flow_box_t *box, os64_gui_rect_t local, flow_point_t scroll)
{
    flow_point_t o = flow_box_doc_offset(box, scroll);
    return space_rect(box->frame, moved(local, o.x, o.y), scroll);
}

// A rect painted in the coordinates of frame `f`'s drawn-through frame
// (from_space) where the page paints it: the bounds of its corners taken
// out through every matrix.
static os64_gui_rect_t space_rect(const flow_frame_t *f, os64_gui_rect_t r, flow_point_t scroll)
{
    if (inner_through(f) == NULL)
        return r;
    double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    for (int k = 0; k < 4; k++) {
        long double lx = (long double)r.x + (k & 1 ? r.w : 0);
        long double ly = (long double)r.y + (k & 2 ? r.h : 0);
        from_space(f, scroll, &lx, &ly);
        double x = (double)lx, y = (double)ly;
        x0 = fmin(x0, x);
        y0 = fmin(y0, y);
        x1 = fmax(x1, x);
        y1 = fmax(y1, y);
    }
    // An extent that is there, however thin (scaleX(1e-12)), is at least
    // the pixel it is in.
    return snapped_rect(x0, y0, x1, y1, x1 > x0, y1 > y0);
}

static os64_gui_rect_t meet(os64_gui_rect_t a, os64_gui_rect_t b)
{
    meet_axis(&a.x, &a.w, b.x, b.w);
    meet_axis(&a.y, &a.h, b.y, b.h);
    return a;
}

// Its own clip where its frame puts it, met with what clips each frame it
// is inside from outside that frame, where the frame outside puts it — in
// the coordinates it is painted in, so out to its drawn-through frame,
// whose own clip the face lays the frame through (flow_box_through).
os64_gui_rect_t flow_box_doc_clip(const flow_box_t *box, flow_point_t scroll)
{
    if (box == NULL)
        return (os64_gui_rect_t){0, 0, 0, 0};
    Frames m = {.n = 0};
    flow_point_t o = frame_of(&m, box->frame, box->fixed, scroll);
    os64_gui_rect_t r = moved(box->clip, o.x, o.y);
    const flow_frame_t *end = inner_through(box->frame);
    for (const flow_frame_t *s = box->frame; s != NULL && s != end; s = s->outer)
        if (s->clips) {
            flow_point_t at = frame_of(&m, s->outer, s->box->fixed, scroll);
            r = meet(r, moved(s->clip, at.x, at.y));
        }
    return r;
}

// Whether what clips the frames `b` is inside, from outside each, holds
// the document point (x, y) at this scroll: a box in one is drawn, and
// hit, only there. Each clip is asked in the coordinates it is painted in,
// the point taken in through the drawn-through frames outside it.
static bool outside_clips_hold(const flow_box_t *b, int64_t x, int64_t y, flow_point_t scroll)
{
    Frames m = {.n = 0};
    for (const flow_frame_t *s = b->frame; s != NULL && s->clipped; s = s->outer)
        if (s->clips) {
            long double lx = x, ly = y;
            if (!to_space(s->outer, scroll, &lx, &ly))
                return false;
            double px = pixel_of((double)lx), py = pixel_of((double)ly);
            flow_point_t at = frame_of(&m, s->outer, s->box->fixed, scroll);
            if (!(px >= INT32_MIN && px <= INT32_MAX && py >= INT32_MIN && py <= INT32_MAX) ||
                !holds(moved(s->clip, at.x, at.y), (int32_t)px, (int32_t)py))
                return false;
        }
    return true;
}

static void visit_inline(const Visit *v, const flow_box_t *b);

// Whether what box `b` and everything in it paint meets `view`: its
// overflow grown by its ink (its shadows, its outline, glyphs and markers
// drawn past it, and the same of everything in it). A walk that prunes on
// the overflow alone leaves out a shadow reaching into a view its box does
// not, which a paint of part of the window then draws without.
static bool paints_into(const flow_box_t *b, os64_gui_rect_t view)
{
    return meets(grown(b->overflow, b->ink), view);
}

// The walk of a box's content: a scroll container's is in its scroll, so
// the view is where the content stands, `*in` filled; any other box's is
// the box's own, `v`.
static const Visit *content_view(const Visit *v, const flow_box_t *b, Visit *in)
{
    if (b->scroller < 0)
        return v;
    flow_point_t at = v->t->scrollers[b->scroller]->at;
    *in = *v;
    in->view = moved(v->view, at.x, at.y);
    return in;
}

// Appendix E's step 4: the block-level boxes, in tree order, floats left
// for step 5. Nothing of an unpainted box is painted, and nothing inside
// it either.
static void visit_blocks(const Visit *v, const flow_box_t *b)
{
    if (b->unpainted || !paints_into(b, v->view))
        return;
    v->visit(v->ctx, b);
    Visit scrolled;
    const Visit *cv = content_view(v, b, &scrolled);
    for (const flow_box_t *c = b->first; c != NULL; c = c->next)
        if (in_tree(c) && c->floated == FLOW_FLOAT_NONE)
            visit_blocks(cv, c);
}

static void visit_floats(const Visit *v, const flow_box_t *b);

// A box painted whole, as if it were a stacking context of its own (Appendix
// E, steps 4, 5 and 7): its blocks, its floats, its inline content. A
// float is painted so, and an inline-block's content is.
static void visit_whole(const Visit *v, const flow_box_t *b)
{
    visit_blocks(v, b);
    visit_floats(v, b);
    visit_inline(v, b);
}

// Step 5: the floats below a box, in tree order, each painted whole; the
// walk does not go into a float it has painted, nor into a subtree that
// holds none (flow_box_t.holds_float). A float inside an overflow-hidden
// box is painted here with the rest: the step is the stacking context's,
// not the formatting context's.
static void visit_floats(const Visit *v, const flow_box_t *b)
{
    if (!b->holds_float || b->unpainted || !paints_into(b, v->view))
        return;
    Visit scrolled;
    const Visit *cv = content_view(v, b, &scrolled);
    for (const flow_box_t *c = b->first; c != NULL; c = c->next) {
        if (!in_tree(c))
            continue;
        if (c->floated != FLOW_FLOAT_NONE)
            visit_whole(cv, c);
        else
            visit_floats(cv, c);
    }
}

// A piece of a line, and an atom's own content painted where the atom is,
// whole.
static void visit_piece(const Visit *v, const flow_box_t *f)
{
    v->visit(v->ctx, f);
    for (const flow_box_t *inner = f->first; inner != NULL; inner = inner->next)
        visit_whole(v, inner);
}

// Step 7: the inline content — each line's spans and fragments, but for a
// stacked atom, which is a layer of its own — and the markers.
static void visit_inline(const Visit *outer, const flow_box_t *b)
{
    if (b->unpainted || !paints_into(b, outer->view))
        return;
    Visit scrolled;
    const Visit *v = content_view(outer, b, &scrolled);
    for (const flow_box_t *c = b->first; c != NULL; c = c->next) {
        if (c->kind == FLOW_BOX_LINE) {
            if (!paints_into(c, v->view))
                continue;
            for (const flow_box_t *f = c->first; f != NULL; f = f->next)
                if (!f->stacked && !f->unpainted && paints_into(f, v->view))
                    visit_piece(v, f);
            // A line that may end in its block's ellipsis, after its
            // pieces, for the painter to draw the ellipsis over them.
            if (b->ellipsis != NULL)
                v->visit(v->ctx, c);
        } else if (c->kind == FLOW_BOX_MARKER) {
            if (!c->unpainted && paints_into(c, v->view))
                v->visit(v->ctx, c);
        } else if (in_tree(c) && c->floated == FLOW_FLOAT_NONE) {
            visit_inline(v, c);
        }
    }
}

// How deep the walk keeps the view of nested drawn-through groups, and
// the view past that: all of the plane a rect can say.
#define F_VIEWS 64
static const os64_gui_rect_t kWholePlane = {INT32_MIN / 4, INT32_MIN / 4, INT32_MAX / 2,
                                            INT32_MAX / 2};

// The bounds of `r` sent through the affine map `m` (flow_box_through),
// whole pixels holding the four corners.
static os64_gui_rect_t affine_bounds(const double m[6], os64_gui_rect_t r)
{
    double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    for (int k = 0; k < 4; k++) {
        // In long double, where a finite matrix times a coordinate cannot
        // overflow: a corner is a number, never inf - inf.
        long double x = (long double)r.x + (k & 1 ? r.w : 0);
        long double y = (long double)r.y + (k & 2 ? r.h : 0);
        double tx = (double)(m[0] * x + m[2] * y + m[4]);
        double ty = (double)(m[1] * x + m[3] * y + m[5]);
        x0 = fmin(x0, tx);
        y0 = fmin(y0, ty);
        x1 = fmax(x1, tx);
        y1 = fmax(y1, ty);
    }
    if (!(x0 <= x1 && y0 <= y1))
        return (os64_gui_rect_t){0, 0, 0, 0};
    // Whether an extent is empty is the matrix's to say, not the rounded
    // corners': the view taken back through scale(1e200) is far less than
    // a pixel — 50 plus 4e-198 is 50 — and still the pixel it is in.
    bool wide = r.w > 0 && fabs(m[0]) * r.w + fabs(m[2]) * r.h > 0;
    bool tall = r.h > 0 && fabs(m[1]) * r.w + fabs(m[3]) * r.h > 0;
    return snapped_rect(x0, y0, x1, y1, wide, tall);
}

// The bounds of `r` taken back through `m`: what of a group's own
// coordinates lands in `r` outside it. Empty when `m` cannot be undone.
static os64_gui_rect_t affine_back(const double m[6], os64_gui_rect_t r)
{
    double inv[6];
    if (!flow_affine_invert(m, inv))
        return (os64_gui_rect_t){0, 0, 0, 0};
    return affine_bounds(inv, r);
}

os64_gui_rect_t flow_affine_rect(const double m[6], os64_gui_rect_t r)
{
    return affine_bounds(m, r);
}

os64_gui_rect_t flow_affine_rect_back(const double m[6], os64_gui_rect_t r)
{
    return affine_back(m, r);
}

static os64_gui_rect_t grown(os64_gui_rect_t r, const int32_t d[4]);

os64_gui_rect_t flow_through_sheet(os64_gui_rect_t bounds, const double m[6], os64_gui_rect_t view)
{
    os64_gui_rect_t back = affine_back(m, view), shows = meet(bounds, back);
    if (shows.w <= 0 || shows.h <= 0)
        return (os64_gui_rect_t){0, 0, 0, 0};
    return meet(bounds, grown(back, (const int32_t[4]){1, 1, 1, 1}));
}

// `r` grown by `d` on each side, in CSS's side order, held as held_rect
// holds one.
static os64_gui_rect_t grown(os64_gui_rect_t r, const int32_t d[4])
{
    return held_rect((int64_t)r.x - d[FLOW_LEFT], (int64_t)r.y - d[FLOW_TOP],
                     (int64_t)r.x + r.w + d[FLOW_RIGHT], (int64_t)r.y + r.h + d[FLOW_BOTTOM]);
}

// What a group paints, from its OPEN at layer `i` to its CLOSE, whose
// layer `*close` is set to: every box's overflow rect where its frame puts
// it at `scroll`, grown by how far its shadows reach (flow_box_t.ink) and
// cut to its clip, in the coordinates the group is painted in — a group
// drawn through its matrix inside it counted as its own bounds sent
// through that matrix, cut to what clips it from outside — and all of it
// grown by what the group's filter spreads (filter_grown) and cut to what
// its mask leaves (mask_cut).
// What one box's layer adds to its group: its overflow rect where its
// frame puts it, grown by its ink and cut to its clip; false for nothing.
static bool layer_reach(const Layer *l, flow_point_t scroll, os64_gui_rect_t *at)
{
    flow_point_t o = flow_box_doc_offset(l->box, scroll);
    *at = moved(l->box->overflow, o.x, o.y);
    *at = grown(*at, l->box->ink);      // what it paints past it
    if (l->box->clipped)
        *at = meet(*at, flow_box_doc_clip(l->box, scroll));
    return at->w > 0 && at->h > 0;      // clipped away: nothing of it to hold
}

// How far past the pixels matrix `m` carries a rect to the face's warp
// reaches when it lays a group drawn through `m`, across (`d[FLOW_LEFT]`,
// `d[FLOW_RIGHT]`) and down (`d[FLOW_TOP]`, `d[FLOW_BOTTOM]`): it samples
// between the sheet's pixels (yonder's warp.c, bilinear), so a changed
// sheet pixel moves every pixel whose sample point lies within a pixel of
// it, and a pixel's square carried through `m` reaches half its row's
// absolute sum each way — both source axes feed one destination axis under
// a shear — a pixel at least, unless the matrix carries pixels onto pixels:
// whole-pixel moves, with any turn by a quarter or flip, which sample no
// pixel between two. False for those, `d` all 0.
static bool warp_reads(const double m[6], int32_t d[4])
{
    d[0] = d[1] = d[2] = d[3] = 0;
    bool unit = true;
    for (int k = 0; k < 4; k++)
        unit = unit && (m[k] == 0 || m[k] == 1 || m[k] == -1);
    if (unit && (m[0] != 0) != (m[2] != 0) && (m[1] != 0) != (m[3] != 0) && (m[0] != 0) != (m[1] != 0) &&
        m[4] == floor(m[4]) && m[5] == floor(m[5]))
        return false;
    double across = ceil((fabs(m[0]) + fabs(m[2])) / 2), down = ceil((fabs(m[1]) + fabs(m[3])) / 2);
    int32_t x = across < 1 ? 1 : across > INT32_MAX / 8 ? INT32_MAX / 8 : (int32_t)across;
    int32_t y = down < 1 ? 1 : down > INT32_MAX / 8 ? INT32_MAX / 8 : (int32_t)down;
    d[FLOW_LEFT] = d[FLOW_RIGHT] = x;
    d[FLOW_TOP] = d[FLOW_BOTTOM] = y;
    return true;
}

// What a group nested in another adds to it: its bounds `r`, taken through
// its matrix, with what the warp reads past that (warp_reads), and cut to
// its clip, when it is drawn through; false for nothing.
static bool nested_reach(const flow_box_t *box, os64_gui_rect_t r, flow_point_t scroll,
                         os64_gui_rect_t *at)
{
    double m[6];
    os64_gui_rect_t clip;
    *at = r;
    if (flow_box_through(box, scroll, m, &clip, NULL)) {
        os64_gui_rect_t carried = affine_bounds(m, r);
        int32_t reads[4];
        if (carried.w > 0 && carried.h > 0 && warp_reads(m, reads))
            carried = grown(carried, reads);
        *at = meet(carried, clip);
    }
    return at->w > 0 && at->h > 0;
}

// A group's bounds `r` grown by what its box's filter spreads
// (flow_filter_reach): all it paints, filtered, before its matrix. A group
// that paints nothing spreads nothing.
static os64_gui_rect_t filter_grown(const flow_box_t *box, os64_gui_rect_t r)
{
    int32_t d[4];
    flow_filter_reach(box, d);
    if (r.w <= 0 || r.h <= 0 || (d[0] | d[1] | d[2] | d[3]) == 0)
        return r;
    return grown(r, d);
}

// A group's bounds `r`, filtered, cut to what its mask leaves (Masking 1
// § 7.5): nothing of a masked box shows outside its border box — the
// largest of the boxes a layer is cut to — unless a layer cuts to no box.
// Before the matrix, in the coordinates the group is painted in. A
// filtered group is not cut: the bounds are also what its layer holds, and
// the filter reads what is outside the border box — a blur draws a child
// beyond it into the box — before the mask cuts the result, which its
// coverage, none outside, does.
static os64_gui_rect_t mask_cut(const flow_box_t *box, os64_gui_rect_t r, flow_point_t scroll)
{
    if (!f_masked(box->style, f_atom(box)) || f_group_filter(box->style, f_atom(box)))
        return r;
    for (int32_t i = 0; i < flow_mask_layers(box->style); i++)
        if (flow_mask_layer(box->style, i).layer.clip == FLOW_EDGE_NO_CLIP)
            return r;
    flow_point_t o = flow_box_doc_offset(box, scroll);
    return meet(r, moved(box->rect, o.x, o.y));
}

// A view `r` grown by how far from outside it what lands in it can come
// through a box's filter: flow_filter_reach mirrored, since a shadow cast
// down shows below a source above `r`, and what the painter's blurs read
// past that.
static os64_gui_rect_t filter_sources(const flow_box_t *box, os64_gui_rect_t r)
{
    int32_t d[4];
    flow_filter_reach(box, d);
    if (r.w <= 0 || r.h <= 0 || (d[0] | d[1] | d[2] | d[3]) == 0)
        return r;
    // And what a blur made on a reduced copy reads past the reach
    // (FLOW_FILTER_READS_MORE), each blur of the list; a list that reaches
    // nothing — none, or one holding a URL — reads nothing past it.
    const flow_style_t *s = box->style;
    int64_t more = 0;
    for (int32_t i = 0; f_group_filter(s, f_atom(box)) && i < s->nfilter; i++)
        if (s->filter[i].fn == FLOW_FILTER_BLUR || s->filter[i].fn == FLOW_FILTER_DROP_SHADOW)
            more += FLOW_FILTER_READS_MORE;
    int32_t in[4] = {d[FLOW_BOTTOM], d[FLOW_LEFT], d[FLOW_TOP], d[FLOW_RIGHT]};
    for (int k = 0; k < 4; k++)
        in[k] = (int32_t)((int64_t)in[k] + more < INT32_MAX / 4 ? (int64_t)in[k] + more : INT32_MAX / 4);
    return grown(r, in);
}

static os64_gui_rect_t group_bounds(const flow_tree_t *tree, int32_t i, flow_point_t scroll,
                                    int32_t *close)
{
    os64_gui_rect_t r = {0, 0, 0, 0};
    bool any = false;
    *close = tree->nlayers;
    for (int32_t k = i + 1; k < tree->nlayers; k++) {
        const Layer *l = &tree->layers[k];
        if (l->part == PART_CLOSE) {
            *close = k;
            break;
        }
        os64_gui_rect_t at;
        if (l->part == PART_OPEN) {
            int32_t end;
            bool some = nested_reach(l->box, group_bounds(tree, k, scroll, &end), scroll, &at);
            k = end;
            if (!some)
                continue;
        } else if (!layer_reach(l, scroll, &at)) {
            continue;
        }
        r = any ? join(r, at) : at;
        any = true;
    }
    return mask_cut(tree->layers[i].box, filter_grown(tree->layers[i].box, r), scroll);
}

// Every group's bounds at once, by the layer of its OPEN, bottom up: each
// group's layers joined as the walk passes them, and at its CLOSE handed,
// through its matrix, to the group it is in — so a page of N nested
// groups costs one pass, not N. `out` and `stack` hold a layer count each.
static void group_bounds_into(const flow_tree_t *tree, flow_point_t scroll, os64_gui_rect_t *out,
                              FGroupOpen *stack)
{
    int32_t n = tree->nlayers;
    int32_t depth = 0;
    for (int32_t k = 0; k <= n; k++) {
        const Layer *l = k < n ? &tree->layers[k] : NULL;
        if (l != NULL && l->part == PART_OPEN) {
            stack[depth++] = (FGroupOpen){k, {0, 0, 0, 0}, false};
            continue;
        }
        // A CLOSE finishes the innermost group; past the last layer, every
        // group still open is finished, as group_bounds would end it.
        int32_t finish = l == NULL ? depth : l->part == PART_CLOSE ? 1 : 0;
        os64_gui_rect_t at;
        if (finish == 0 && depth > 0 && layer_reach(l, scroll, &at)) {
            FGroupOpen *top = &stack[depth - 1];
            top->r = top->any ? join(top->r, at) : at;
            top->any = true;
        }
        for (; finish > 0 && depth > 0; finish--) {
            FGroupOpen done = stack[--depth];
            done.r = mask_cut(tree->layers[done.layer].box,
                              filter_grown(tree->layers[done.layer].box, done.r), scroll);
            out[done.layer] = done.r;
            if (depth > 0 && nested_reach(tree->layers[done.layer].box, done.r, scroll, &at)) {
                FGroupOpen *top = &stack[depth - 1];
                top->r = top->any ? join(top->r, at) : at;
                top->any = true;
            }
        }
    }
}

// group_bounds_into in storage of its own, which the caller frees: NULL
// when there is no memory, and each group is then worked alone
// (group_bounds).
static os64_gui_rect_t *all_group_bounds(const flow_tree_t *tree, flow_point_t scroll)
{
    size_t n = (size_t)(tree->nlayers > 0 ? tree->nlayers : 1);
    os64_gui_rect_t *out = os64_malloc(n * sizeof(*out));
    FGroupOpen *stack = os64_malloc(n * sizeof(*stack));
    if (out != NULL && stack != NULL)
        group_bounds_into(tree, scroll, out, stack);
    else {
        os64_free(out);
        out = NULL;
    }
    os64_free(stack);
    return out;
}

void flow_walk_scratch_release(flow_walk_scratch_t *s)
{
    if (s == NULL)
        return;
    os64_free(s->bounds);
    os64_free(s->open);
    *s = (flow_walk_scratch_t){0};
}

// group_bounds_into in a walk's scratch (flow_walk_scratch_t), grown when
// the layer count passes what it holds and kept for the next walk, and
// marked busy, which the walk clears at its end: NULL when there is none,
// when another walk is using it, or when it cannot grow, and the walk then
// uses all_group_bounds.
static os64_gui_rect_t *scratch_group_bounds(const flow_tree_t *tree, flow_point_t scroll,
                                             flow_walk_scratch_t *s)
{
    if (s == NULL || s->busy)
        return NULL;
    int32_t n = tree->nlayers > 0 ? tree->nlayers : 1;
    if (n > s->cap) {
        os64_gui_rect_t *out = os64_malloc((size_t)n * sizeof(*out));
        FGroupOpen *stack = os64_malloc((size_t)n * sizeof(*stack));
        if (out == NULL || stack == NULL) {
            os64_free(out);
            os64_free(stack);
            return NULL;
        }
        flow_walk_scratch_release(s);
        s->bounds = out;
        s->open = stack;
        s->cap = n;
    }
    group_bounds_into(tree, scroll, s->bounds, s->open);
    s->busy = true;
    return s->bounds;
}

// group_bounds_into in the tree's own storage for a tick's marks
// (`tick_bounds`), grown when the layer count passes what it holds and
// kept for the next tick: NULL when it cannot grow, as all_group_bounds.
static const os64_gui_rect_t *tick_group_bounds(flow_tree_t *tree, flow_point_t scroll)
{
    int32_t n = tree->nlayers > 0 ? tree->nlayers : 1;
    if (n > tree->tick_bounds_cap) {
        os64_gui_rect_t *out = os64_malloc((size_t)n * sizeof(*out));
        FGroupOpen *stack = os64_malloc((size_t)n * sizeof(*stack));
        if (out == NULL || stack == NULL) {
            os64_free(out);
            os64_free(stack);
            return NULL;
        }
        os64_free(tree->tick_bounds);
        os64_free(tree->tick_open);
        tree->tick_bounds = out;
        tree->tick_open = stack;
        tree->tick_bounds_cap = n;
    }
    group_bounds_into(tree, scroll, tree->tick_bounds, tree->tick_open);
    return tree->tick_bounds;
}

// Step 10 of a context `b`: the outlines of every box painted in it — its
// own and its descendants', a positioned one's that is no context of its
// own too, but none of a context inside it, which paints its own — each
// whose painted ring (outline_ink, at the tree's zoom) meets `view`,
// a rect in document coordinates. Only the subtrees that hold an outline
// are walked.
static void visit_outlines(const flow_box_t *b, bool top, os64_gui_rect_t view, flow_point_t scroll,
                           uint32_t zoom, const flow_visitor_t *visitor)
{
    if (!b->holds_outline || b->unpainted || (!top && b->stacked && makes_context(b)))
        return;
    os64_gui_rect_t ring;
    if (outline_ink(b, zoom, &ring)) {
        flow_point_t o = flow_box_doc_offset(b, scroll);
        if (meets(moved(ring, o.x, o.y), view))
            visitor->outline(visitor->ctx, b);
    }
    for (const flow_box_t *c = b->first; c != NULL; c = c->next)
        visit_outlines(c, false, view, scroll, zoom, visitor);
}

// The layers in paint order (stack_build), each against the viewport in
// its box's own coordinates: a fixed box's are the viewport's. A WHOLE box
// is its two-phase walk; a SELF, the box alone; a BODY, the rest of that
// walk — its block-level descendants, then its inline content; an OPEN and
// a CLOSE, the face's to hear.
void flow_visit(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                void (*visit)(void *ctx, const flow_box_t *box), void *ctx)
{
    flow_visitor_t v = {visit, NULL, NULL, ctx, NULL, NULL, NULL};
    flow_visit_groups(tree, viewport, scroll, &v);
}

// The layer that paints `box` (flow_paint_path), of its nearest stacked
// ancestor, or of itself when it is stacked, or of the root: that box's
// WHOLE, or, where members of negative z-index split it, its SELF for the
// box itself (its own background and borders) and its BODY for a box
// inside it; -1 for none.
static int32_t paint_part_of(const flow_tree_t *tree, const flow_box_t *box)
{
    if (tree == NULL || box == NULL)
        return -1;
    const flow_box_t *e = box;
    while (e != NULL && !e->stacked && e != tree->root)
        e = e->parent;
    if (e == NULL)
        return -1;
    LayerPart split = e == box ? PART_SELF : PART_BODY;
    for (int32_t i = 0; i < tree->nlayers; i++)
        if (tree->layers[i].box == e && (tree->layers[i].part == PART_WHOLE || tree->layers[i].part == split))
            return i;
    return -1;
}

int32_t flow_paint_path(const flow_tree_t *tree, const flow_box_t *box, const flow_box_t **out, int32_t cap)
{
    int32_t k = paint_part_of(tree, box);
    if (k < 0)
        return -1;
    // The opens not yet closed when the walk comes to `k`, outermost first:
    // a close always ends the innermost open.
    int32_t depth = 0;
    for (int32_t i = 0; i < k; i++) {
        if (tree->layers[i].part == PART_OPEN) {
            if (depth < cap && out != NULL)
                out[depth] = tree->layers[i].box;
            depth++;
        } else if (tree->layers[i].part == PART_CLOSE && depth > 0) {
            depth--;
        }
    }
    return depth;
}

// What a group drawn through matrix `m` takes in of the view outside it, in
// its own pixels: that view taken back through the matrix, grown a pixel
// each way, as the painter grows the sheet it fills (a bilinear sample at
// the view's edge mixes the source pixel beyond), joined with the view
// moved back to where an upright drawing puts the group (`up`) — the face
// may refuse to lay it through (flow_box_through's `upright`), and the
// walk is not told which it did.
static os64_gui_rect_t taken_in(os64_gui_rect_t view, const double m[6], flow_point_t up)
{
    os64_gui_rect_t back = affine_back(m, view);
    if (back.w > 0 && back.h > 0)
        back = grown(back, (const int32_t[4]){1, 1, 1, 1});
    os64_gui_rect_t upright = moved(view, -(int64_t)up.x, -(int64_t)up.y);
    return back.w > 0 && back.h > 0 ? join(back, upright) : upright;
}

// The view a group's inside is culled against, the view outside it being
// `view` (flow_visit_groups): none inside none, or for a group the visitor
// asked for none of; the whole plane inside it, or for a group asked for
// whole; else what a group drawn through a matrix takes in (taken_in) or
// the view itself, grown by how far from outside it what its filter draws
// there can come (filter_sources). The sheet and budget bounds keep the
// same views (flow_paint_asks).
static os64_gui_rect_t inside_view(const flow_box_t *b, os64_gui_rect_t view, bool through, const double m[6],
                                   flow_point_t up, flow_inside_t asked)
{
    if (view.w <= 0 || view.h <= 0 || asked == FLOW_INSIDE_NONE)
        return (os64_gui_rect_t){0, 0, 0, 0};
    if (view.w == kWholePlane.w || asked == FLOW_INSIDE_ALL)
        return kWholePlane;
    return filter_sources(b, through ? taken_in(view, m, up) : view);
}

static int64_t area_of(os64_gui_rect_t r)
{
    return r.w > 0 && r.h > 0 ? (int64_t)r.w * r.h : 0;
}

// Whether a box is drawn through an ancestor's matrix (own_through), so
// that what it charges is counted in that ancestor's own pixels.
static bool under_through(const flow_box_t *b)
{
    for (const flow_box_t *p = b != NULL ? b->parent : NULL; p != NULL; p = p->parent)
        if (own_through(p))
            return true;
    return false;
}

static bool sheet_within(os64_gui_rect_t r, int32_t side, int64_t pixels)
{
    return r.w <= 0 || r.h <= 0 || (r.w <= side && r.h <= side && (int64_t)r.w * r.h <= pixels);
}

// The first limit a paint passes, in paint order, and what passed it
// (flow_paint_asks); a later pass leaves the first standing.
static void asks_over(flow_paint_asks_t *out, flow_asks_over_t over, const flow_box_t *b, os64_gui_rect_t rect,
                      int64_t charge, bool inside)
{
    if (out->over != FLOW_ASKS_WITHIN)
        return;
    out->over = over;
    out->box = b;
    out->rect = rect;
    out->box_charge = charge;
    out->inside = inside;
}

// It follows the views the walk keeps (inside_view), which hold the
// painter's at every depth — the walk may not cull what the painter draws —
// and grow with every view the painter grows: a filtered group's layer by
// what its filter spreads, a group drawn through a matrix by the view taken
// back through it. Each of those only grows with the viewport, so the
// viewport's answer bounds a part's. Inside a group drawn through a matrix
// the painter's view may be the group's whole bounds (a kept drawing is
// made whole, paint.h), so there a group counts its bounds whole.
// A group drawn through a matrix asks for a sheet of its bounds met with
// the view taken back through the matrix, a pixel wider (the upright place
// the walk also takes in is not asked for), and what shows of it is that;
// a group that may take a layer (a filter, a mask,
// a blend other than normal) asks for a layer of its bounds met with the
// view inside it, and is charged what of that shows, once and once a mask
// layer; a box with a backdrop filter is charged its part in the view, and
// asks for that part grown by its list's reach. Groups nested past the
// stack's depth ask for more than any budget.
bool flow_paint_asks(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                     const flow_paint_limits_t *limits, flow_paint_asks_t *out)
{
    const int64_t unbounded = INT64_MAX / 4;
    *out = (flow_paint_asks_t){.sheets_fit = true};
    if (tree == NULL || tree->root == NULL || viewport.w <= 0 || viewport.h <= 0)
        return true;
    enum { DEEP = 64 };
    struct {
        os64_gui_rect_t view, shown;
        bool inside;
    } outer[DEEP];
    os64_gui_rect_t *bounds = all_group_bounds(tree, scroll);
    os64_gui_rect_t view = viewport, shown = viewport;
    bool inside = false;
    int32_t depth = 0;
    for (int32_t i = 0; i < tree->nlayers && out->charge < unbounded; i++) {
        const Layer *l = &tree->layers[i];
        const flow_box_t *b = l->box;
        if (l->part == PART_CLOSE) {
            if (depth > 0) {
                depth--;
                view = outer[depth].view;
                shown = outer[depth].shown;
                inside = outer[depth].inside;
            }
            continue;
        }
        if (l->part != PART_OPEN) {
            // A backdrop filter's box makes a context of its own, painted
            // in its whole part or its self part.
            if ((l->part != PART_WHOLE && l->part != PART_SELF) || b->style == NULL || b->style->nbackdrop_filter <= 0)
                continue;
            os64_gui_rect_t part = inside ? b->rect : meet(flow_box_doc_rect(b, scroll), view);
            int32_t d[4];
            flow_filter_list_reach(b->style->backdrop_filter, b->style->nbackdrop_filter, d);
            out->charge += area_of(part);
            if (out->charge > limits->budget)
                asks_over(out, FLOW_ASKS_BUDGET, b, part, area_of(part), inside);
            if (part.w > 0 && part.h > 0 && !sheet_within(grown(part, d), limits->layer_side, limits->layer_pixels)) {
                out->sheets_fit = false;
                asks_over(out, FLOW_ASKS_BACKDROP_SHEET, b, grown(part, d), 0, inside);
            }
            continue;
        }
        if (depth >= DEEP) {
            out->charge = unbounded;
            out->sheets_fit = false;
            asks_over(out, FLOW_ASKS_DEEP, b, (os64_gui_rect_t){0, 0, 0, 0}, 0, inside);
            break;
        }
        outer[depth].view = view;
        outer[depth].shown = shown;
        outer[depth].inside = inside;
        depth++;
        int32_t end;
        os64_gui_rect_t bd = bounds != NULL ? bounds[i] : group_bounds(tree, i, scroll, &end);
        double m[6];
        flow_point_t up;
        bool through = flow_box_through(b, scroll, m, NULL, &up);
        os64_gui_rect_t from = inside ? kWholePlane : view;
        os64_gui_rect_t in = inside_view(b, from, through, m, up, FLOW_INSIDE_VIEW);
        if (through) {
            // The sheet the painter asks for, by the function it asks with
            // (flow_through_sheet), of a view that holds the painter's. The
            // upright place the walk also takes in is for a face that
            // refuses the sheet, and is no part of it.
            os64_gui_rect_t sheet = from.w == kWholePlane.w ? bd : flow_through_sheet(bd, m, from);
            if (!sheet_within(sheet, limits->through_side, limits->through_pixels)) {
                out->sheets_fit = false;
                asks_over(out, FLOW_ASKS_THROUGH_SHEET, b, sheet, 0, inside);
            }
            shown = sheet;
        }
        if (f_group_filter(b->style, f_atom(b)) || flow_masked(b) || b->style->mix_blend != FLOW_BLEND_NORMAL) {
            os64_gui_rect_t layer = meet(bd, in);
            if (!sheet_within(layer, limits->layer_side, limits->layer_pixels)) {
                out->sheets_fit = false;
                asks_over(out, FLOW_ASKS_LAYER_SHEET, b, layer, 0, inside);
            }
            int64_t a = area_of(meet(layer, shown));
            int64_t layers = flow_masked(b) ? 1 + flow_mask_layers(b->style) : 1;
            out->charge = a >= (unbounded - out->charge) / layers ? unbounded : out->charge + a * layers;
            if (out->charge > limits->budget)
                asks_over(out, FLOW_ASKS_BUDGET, b, meet(layer, shown), a >= unbounded / layers ? unbounded : a * layers,
                          inside);
        }
        if (through || f_group_filter(b->style, f_atom(b)))
            view = in;
        inside = inside || through;
    }
    // A backdrop filter on a box that makes no context of its own (not
    // granted one) is charged its whole rect, whatever view it is painted in.
    for (const flow_box_t *b = tree->root; b != NULL && out->charge < unbounded; b = box_after(b)) {
        if (b->style == NULL || b->style->nbackdrop_filter <= 0 || makes_context(b))
            continue;
        bool under = under_through(b);
        os64_gui_rect_t part = under ? b->rect : flow_box_doc_rect(b, scroll);
        int32_t d[4];
        flow_filter_list_reach(b->style->backdrop_filter, b->style->nbackdrop_filter, d);
        out->charge += area_of(part);
        if (out->charge > limits->budget)
            asks_over(out, FLOW_ASKS_BUDGET, b, part, area_of(part), under);
        if (part.w > 0 && part.h > 0 && !sheet_within(grown(part, d), limits->layer_side, limits->layer_pixels)) {
            out->sheets_fit = false;
            asks_over(out, FLOW_ASKS_BACKDROP_SHEET, b, grown(part, d), 0, under);
        }
    }
    os64_free(bounds);
    if (out->charge > unbounded)
        out->charge = unbounded;
    return out->over == FLOW_ASKS_WITHIN;
}

int64_t flow_layer_area_bound(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll)
{
    const flow_paint_limits_t none = {INT64_MAX, INT32_MAX, INT64_MAX, INT32_MAX, INT64_MAX};
    flow_paint_asks_t asks;
    (void)flow_paint_asks(tree, viewport, scroll, &none, &asks);
    return asks.charge;
}

bool flow_sheets_fit(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll, int32_t through_side,
                     int64_t through_pixels, int32_t layer_side, int64_t layer_pixels)
{
    const flow_paint_limits_t limits = {INT64_MAX, through_side, through_pixels, layer_side, layer_pixels};
    flow_paint_asks_t asks;
    (void)flow_paint_asks(tree, viewport, scroll, &limits, &asks);
    return asks.sheets_fit;
}

// The layer index of the close of the group opened at `i`.
static int32_t close_of(const flow_tree_t *tree, int32_t i)
{
    int32_t depth = 0;
    for (int32_t k = i + 1; k < tree->nlayers; k++) {
        if (tree->layers[k].part == PART_OPEN)
            depth++;
        else if (tree->layers[k].part == PART_CLOSE && depth-- == 0)
            return k;
    }
    return tree->nlayers;
}

// The part that paints the cover (flow_visit_groups_from's `from`), walked
// with each box passed through this gate: none handed over until the
// cover is.
typedef struct {
    void (*visit)(void *ctx, const flow_box_t *box);
    void *ctx;
    const flow_box_t *from;
    bool found;
} FromGate;

static void from_gate(void *ctx, const flow_box_t *box)
{
    FromGate *g = ctx;
    if (!g->found) {
        if (box != g->from)
            return;
        g->found = true;
    }
    g->visit(g->ctx, box);
}

void flow_visit_groups(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                       const flow_visitor_t *visitor)
{
    flow_visit_groups_from(tree, viewport, scroll, visitor, NULL, NULL);
}

void flow_visit_groups_from(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                            const flow_visitor_t *visitor, const flow_box_t *from, bool *found)
{
    if (found != NULL)
        *found = false;
    if (tree == NULL || tree->root == NULL || visitor == NULL || visitor->visit == NULL)
        return;
    void (*visit)(void *, const flow_box_t *) = visitor->visit;
    void *ctx = visitor->ctx;
    // The cover: the part that paints it, and the gate its own part's boxes
    // pass through.
    int32_t from_part = from != NULL ? paint_part_of(tree, from) : -1;
    FromGate gate = {visit, ctx, from, false};
    // Every group's bounds, in the visitor's scratch when it has one free
    // (scratch_group_bounds), else in storage of the walk's own.
    flow_walk_scratch_t *kept = NULL;
    os64_gui_rect_t *bounds = NULL;
    if (visitor->open != NULL) {
        bounds = scratch_group_bounds(tree, scroll, visitor->scratch);
        if (bounds != NULL)
            kept = visitor->scratch;
        else
            bounds = all_group_bounds(tree, scroll);
    }
    // The view in the coordinates each open group drawn through its matrix
    // is painted in: the one outside taken back through the matrix and
    // grown a pixel all round, as the painter grows the sheet it fills (a
    // bilinear sample at the view's edge mixes the source pixel beyond),
    // joined with it moved back to where an upright drawing puts the group
    // — the face may refuse to lay it through (flow_box_through's
    // `upright`), and the walk is not told which it did. A filtered
    // group's view is grown by how far from outside it what its filter
    // draws there can come (filter_sources), in the group's own coordinates
    // (taken back through its matrix first, when it has one): a box that
    // far outside it blurs or casts into it. Past the deepest
    // kept, the whole plane, which culls nothing and so loses nothing.
    // A drawn-through group the visitor asks to have whole (`inside`) is
    // the whole plane too, and one it asks to have none of is no view at
    // all, which every group inside it keeps.
    os64_gui_rect_t views[F_VIEWS];
    int32_t depth = 0;
    for (int32_t i = 0; i < tree->nlayers; i++) {
        const flow_box_t *b = tree->layers[i].box;
        // Before the cover's part: a group that closes before it is culled
        // whole, and every part is culled; the open of a group that holds
        // it comes as ever.
        if (i < from_part && tree->layers[i].part != PART_CLOSE) {
            if (tree->layers[i].part != PART_OPEN)
                continue;
            int32_t end = close_of(tree, i);
            if (end < from_part) {
                i = end;
                continue;
            }
        }
        os64_gui_rect_t view = depth == 0 ? viewport : depth <= F_VIEWS ? views[depth - 1]
                                                                        : kWholePlane;
        if (tree->layers[i].part == PART_OPEN) {
            // Bounds are only worked for a visitor that asks: all at once,
            // or, with no memory for that, this group's alone.
            if (visitor->open != NULL) {
                int32_t end;
                visitor->open(ctx, b, bounds != NULL ? bounds[i]
                                                     : group_bounds(tree, i, scroll, &end));
            }
            double m[6];
            flow_point_t up;
            bool through = flow_box_through(b, scroll, m, NULL, &up);
            if (through || f_group_filter(b->style, f_atom(b))) {
                if (depth < F_VIEWS) {
                    flow_inside_t asked = through && visitor->inside != NULL
                                              ? visitor->inside(ctx, b) : FLOW_INSIDE_VIEW;
                    views[depth] = inside_view(b, view, through, m, up, asked);
                }
                depth++;
            }
            continue;
        }
        if (tree->layers[i].part == PART_CLOSE) {
            if ((own_through(b) || f_group_filter(b->style, f_atom(b))) && depth > 0)
                depth--;
            if (visitor->close != NULL)
                visitor->close(ctx, b);
            continue;
        }
        flow_point_t o = flow_box_doc_offset(b, scroll);
        Visit v = {tree, moved(view, -(int64_t)o.x, -(int64_t)o.y), visit, ctx};
        if (i == from_part) {
            v.visit = from_gate;
            v.ctx = &gate;
        }
        switch (tree->layers[i].part) {
        case PART_WHOLE:
            if (b->kind != FLOW_BOX_ATOMIC)
                visit_whole(&v, b);
            else if (!b->unpainted && paints_into(b, v.view))
                visit_piece(&v, b);
            break;
        case PART_SELF:
            if (!b->unpainted && paints_into(b, v.view))
                v.visit(v.ctx, b);
            break;
        case PART_BODY: {
            if (b->unpainted || !paints_into(b, v.view))
                break;
            Visit scrolled;
            const Visit *cv = content_view(&v, b, &scrolled);
            for (const flow_box_t *c = b->first; c != NULL; c = c->next)
                if (in_tree(c) && c->floated == FLOW_FLOAT_NONE)
                    visit_blocks(cv, c);
            for (const flow_box_t *c = b->first; c != NULL; c = c->next)
                if (in_tree(c) && c->floated != FLOW_FLOAT_NONE)
                    visit_whole(cv, c);
                else if (in_tree(c))
                    visit_floats(cv, c);
            visit_inline(&v, b);
            break;
        }
        case PART_OUTLINES:
            if (visitor->outline != NULL)
                visit_outlines(b, true, view, scroll, tree->zoom, visitor);
            break;
        case PART_OPEN: case PART_CLOSE: break;     // heard above
        }
    }
    if (found != NULL)
        *found = from != NULL && gate.found;
    if (kept != NULL)
        kept->busy = false;
    else
        os64_free(bounds);
}

// One hit's walk: the tree, and the cuts of its lines that end in an
// ellipsis, each worked once a hit (flow_cut_memo_t). `painted`, when it
// is not NULL, asks what is DRAWN over that box rather than what the
// pointer finds (flow_box_covered): a box that draws nothing at the point
// (draws_at) answers for itself only when it is that box or inside it.
typedef struct {
    const flow_tree_t *tree;
    flow_cut_memo_t *cuts;
    const flow_box_t *painted;
} HitWalk;

static bool within(const flow_box_t *b, const flow_box_t *of)
{
    while (b != NULL && b != of)
        b = b->parent;
    return b != NULL;
}

// Whether a box draws anything of its own at (x, y), a point in its rect:
// nothing when it is of opacity 0 (`unpainted`); else text, a list
// marker, a picture and a replaced control draw what they hold (a button
// the page draws is laid out, and answers as any box); and any other box
// draws only its background, a colour or a picture, its borders, its inset
// shadows and its outline (an outer shadow is drawn outside its border
// box), so inside its borders a transparent one draws nothing but where an
// inset shadow or an outline falls — its content is its children's, which
// answer for themselves. An inline-block's atom is such a box: a replaced
// one has nothing inside it. `zoom` is the tree's, which the focus ring's
// widths are measured at (focus_ring).
static bool draws_at(const flow_box_t *b, int32_t x, int32_t y, uint32_t zoom)
{
    if (b->unpainted)
        return false;
    if (b->kind == FLOW_BOX_TEXT || b->kind == FLOW_BOX_MARKER || b->kind == FLOW_BOX_REPLACED ||
        (b->control >= 0 && b->replaced) || (b->kind == FLOW_BOX_ATOMIC && b->first == NULL))
        return true;
    const flow_style_t *s = b->style;
    if (s->has_background || flow_background_has_image(s))
        return true;
    // Each border as wide as the painter draws it: its width rounded.
    int64_t top = round_px(s->border_width[0]), right = round_px(s->border_width[1]);
    int64_t bottom = round_px(s->border_width[2]), left = round_px(s->border_width[3]);
    int64_t x0 = (int64_t)b->rect.x + left, y0 = (int64_t)b->rect.y + top;
    int64_t x1 = (int64_t)b->rect.x + b->rect.w - right, y1 = (int64_t)b->rect.y + b->rect.h - bottom;
    if (x < x0 || y < y0 || x >= x1 || y >= y1)
        return true;
    // An inset shadow paints the padding box but its hole: the padding box
    // moved by the shadow's offset and drawn in by its spread, the blur
    // reaching in as far again as the painter blurs it
    // (flow_shadow_blur_reach).
    for (int32_t i = 0; i < s->nbox_shadows; i++) {
        const flow_shadow_t *sh = &s->box_shadows[i];
        if (!sh->inset)
            continue;
        int64_t in = (int64_t)sh->spread + flow_shadow_blur_reach(sh->blur);
        if (x < x0 + sh->x + in || y < y0 + sh->y + in || x >= x1 + sh->x - in || y >= y1 + sh->y - in)
            return true;
    }
    // An outline paints its ring (flow_outline_rect, the rect less the
    // outline's width), which a negative offset brings inside the box; the
    // focus ring paints its extent less what lies inside its dark ring
    // (focus_ring), which a text field's lies inside its border box.
    os64_gui_rect_t ring;
    int64_t w = size_px(s->outline_width);
    flow_focus_ring_t focus;
    if (focus_ring(b, zoom, &focus)) {
        ring = focus.extent;
        w = (int64_t)focus.at.x - focus.extent.x + focus.dark;
    } else if (!flow_outline_rect(b, &ring))
        return false;
    return holds(ring, x, y) && (x < (int64_t)ring.x + w || y < (int64_t)ring.y + w ||
                                 x >= (int64_t)ring.x + ring.w - w || y >= (int64_t)ring.y + ring.h - w);
}

// What is clipped away is not there to be pointed at, and neither is a box
// that lets the pointer through or is not drawn at all — asked of each
// box, since both are inherited and a descendant may undo them.
static const flow_box_t *hit_self(const HitWalk *t, const flow_box_t *b, int32_t x, int32_t y)
{
    if (t->painted != NULL && !within(b, t->painted) && holds(b->rect, x, y) && !draws_at(b, x, y, t->tree->zoom))
        return NULL;
    return holds(b->rect, x, y) && (!b->clipped || holds(b->clip, x, y)) &&
                   !b->style->pointer_events_none && b->style->visibility == FLOW_VISIBLE
               ? b : NULL;
}

static const flow_box_t *hit(HitWalk *t, const flow_box_t *b, int32_t x, int32_t y);

// What a hit is painted with (Appendix E): a block's background (step 4),
// under a float (step 5), under inline content (step 7). A higher rank is
// on top whatever the tree order, so the paragraph written after a float,
// whose border box runs under it, does not take a click on the float.
enum { RANK_BLOCK = 1, RANK_FLOAT, RANK_INLINE };

static const flow_box_t *hit_kids_ranked(HitWalk *t, const flow_box_t *b, int32_t x,
                                         int32_t y, int *rank);

// A child's hit, and its rank: anything on a line is inline content; a
// float, and whatever in it is hit, is the float's; a block is whatever
// was hit inside it, or its own background.
static const flow_box_t *hit_ranked(HitWalk *t, const flow_box_t *c, int32_t x,
                                    int32_t y, int *rank)
{
    if (!block_level(c->kind)) {
        *rank = RANK_INLINE;
        return hit(t, c, x, y);
    }
    if (c->floated != FLOW_FLOAT_NONE) {
        *rank = RANK_FLOAT;
        return hit(t, c, x, y);
    }
    const flow_box_t *h = hit_kids_ranked(t, c, x, y, rank);
    if (h != NULL)
        return h;
    *rank = RANK_BLOCK;
    return hit_self(t, c, x, y);
}

// The deepest of a box's descendants the tree reaches (its stacked ones
// are layers of their own) holding the point, the last painted winning:
// the highest rank, and among those the last in tree order.
// Pruned on the overflow rect alone, and each box's clip asked of its own
// rect: a clip is a box's own, so no box is pruned by its parent's — a
// positioned one may have a wider clip than its tree parent. A scroll
// container's content is a frame inside the one being walked: what clips
// it from outside is asked here, where the container stands, and the point
// is then taken to where the content stands.
static const flow_box_t *hit_kids_ranked(HitWalk *t, const flow_box_t *b, int32_t x,
                                         int32_t y, int *rank)
{
    *rank = 0;
    if (!holds(b->overflow, x, y))
        return NULL;
    if (b->scroller >= 0) {
        const flow_frame_t *f = t->tree->scrollers[b->scroller];
        int64_t cx = (int64_t)x + f->at.x, cy = (int64_t)y + f->at.y;
        if ((f->clips && !holds(f->clip, x, y)) || cx > INT32_MAX || cy > INT32_MAX)
            return NULL;
        x = (int32_t)cx;
        y = (int32_t)cy;
    }
    // A line cut by its block's ellipsis: a piece is there only as far as
    // it is kept (flow_line_cut_keeps), so the hidden tail of a kept text
    // or inline box's piece is no more hit than an atom left out.
    flow_line_cut_t cut = {false, 0, 0};
    if (b->kind == FLOW_BOX_LINE && b->parent != NULL && b->parent->ellipsis != NULL)
        cut = flow_cut_memo_get(t->cuts, b);
    const flow_box_t *found = NULL;
    for (const flow_box_t *c = b->first; c != NULL; c = c->next) {
        if (c->stacked)
            continue;
        int64_t to;
        if (cut.on && (!flow_line_cut_keeps(&cut, c, &to) || x >= to))
            continue;
        int r = 0;
        const flow_box_t *h = hit_ranked(t, c, x, y, &r);
        if (h != NULL && r >= *rank) {
            found = h;
            *rank = r;
        }
    }
    return found;
}

static const flow_box_t *hit_kids(HitWalk *t, const flow_box_t *b, int32_t x, int32_t y)
{
    int rank;
    return hit_kids_ranked(t, b, x, y, &rank);
}

static const flow_box_t *hit(HitWalk *t, const flow_box_t *b, int32_t x, int32_t y)
{
    // On a line cut by its block's ellipsis, nothing past what is kept is
    // there to be pointed at — the line included past the ellipsis's start,
    // so the point is its block's, the ellipsis standing in no inline box
    // (hit_kids_ranked asks each piece). Worked only for a line that holds
    // the point, once a hit (the walk's memo).
    if (b->kind == FLOW_BOX_LINE && b->parent != NULL && b->parent->ellipsis != NULL &&
        holds(b->overflow, x, y)) {
        flow_line_cut_t cut = flow_cut_memo_get(t->cuts, b);
        if (cut.on && x >= cut.at)
            return NULL;
    }
    const flow_box_t *h = hit_kids(t, b, x, y);
    return h != NULL ? h : hit_self(t, b, x, y);
}

// What is painted last is on top: the layers backwards, each asked in its
// own coordinates. What clips the frames a layer's box is in from outside
// is asked once, of the layer; the scroll containers inside it, as the
// walk enters each (hit_kids). `painted` is HitWalk's.
static const flow_box_t *hit_at(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll,
                                uint64_t *cuts, const flow_box_t *painted, const flow_box_t *top)
{
    if (cuts != NULL)
        *cuts = 0;
    if (tree == NULL || tree->root == NULL)
        return NULL;
    flow_cut_memo_t memo;
    flow_cut_memo_open(&memo, tree);
    HitWalk walk = {tree, &memo, painted};
    const flow_box_t *found = NULL;
    for (int32_t i = tree->nlayers; i > 0 && found == NULL; i--) {
        const flow_box_t *b = tree->layers[i - 1].box;
        // A top layer (flow_hit_within): only its own layers are there.
        if (top != NULL && !within(b, top))
            continue;
        if (!outside_clips_hold(b, x, y, scroll))
            continue;
        flow_point_t at;
        if (!flow_box_point(b, scroll, x, y, &at))
            continue;
        int64_t px = at.x, py = at.y;
        // A layer whose box is cut away by an ellipsis on a line it is
        // inside is not there (flow_box_cut_away): asked only of a box that
        // holds the point, so a hit works the cuts of the lines under it.
        if (!holds(b->overflow, (int32_t)px, (int32_t)py) && !holds(b->rect, (int32_t)px, (int32_t)py))
            continue;
        if (flow_box_cut_away(&memo, b))
            continue;
        switch (tree->layers[i - 1].part) {
        case PART_WHOLE: found = hit(&walk, b, (int32_t)px, (int32_t)py); break;
        case PART_SELF: found = hit_self(&walk, b, (int32_t)px, (int32_t)py); break;
        case PART_BODY: found = hit_kids(&walk, b, (int32_t)px, (int32_t)py); break;
        case PART_OPEN: case PART_CLOSE: case PART_OUTLINES: break;     // no box's own
        }
    }
    if (cuts != NULL)
        *cuts = memo.worked;
    flow_cut_memo_close(&memo);
    return found;
}

const flow_box_t *flow_hit_counted(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll,
                                   uint64_t *cuts)
{
    return hit_at(tree, x, y, scroll, cuts, NULL, NULL);
}

const flow_box_t *flow_hit(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll)
{
    return flow_hit_counted(tree, x, y, scroll, NULL);
}

const flow_box_t *flow_hit_within(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll,
                                  const flow_box_t *top)
{
    return hit_at(tree, x, y, scroll, NULL, NULL, top);
}

bool flow_text_processed(const flow_box_t *b, size_t source, uint32_t *processed)
{
    if (b == NULL || processed == NULL || b->kind != FLOW_BOX_TEXT || b->node == NULL ||
        b->node->kind != OS64_HTML_TEXT || b->style == NULL)
        return false;
    const os64_html_node_t *n = b->node;
    if (source > n->text_len)
        source = n->text_len;
    if (source <= b->source) {
        *processed = b->item_begin;
        return true;
    }
    // Preserved white space keeps every byte: the processed text is the
    // source from where the item began. Collapsing white space is
    // f_collapse_white over the source from there, counted.
    if (!f_ws_collapses(b->style->white_space)) {
        size_t moved = source - b->source;
        *processed = b->item_begin + (uint32_t)(moved < UINT32_MAX - b->item_begin ? moved : UINT32_MAX - b->item_begin);
        return true;
    }
    uint32_t count = 0;
    bool space = b->source_space;
    for (size_t i = b->source; i < source; i++) {
        char c = n->text[i];
        bool white = c == ' ' || c == '\t' || c == '\n' || c == '\r';
        if (!white || !space)
            count++;
        space = white;
    }
    *processed = b->item_begin + count;
    return true;
}

bool flow_box_covered_within(const flow_tree_t *tree, const flow_box_t *box, int32_t x, int32_t y,
                             flow_point_t scroll, const flow_box_t *top)
{
    if (tree == NULL || box == NULL)
        return false;
    if (top != NULL && !within(box, top))
        return true;
    const flow_box_t *h = hit_at(tree, x, y, scroll, NULL, box, top);
    while (h != NULL && h != box)
        h = h->parent;
    return h == NULL;
}

bool flow_box_covered_at(const flow_tree_t *tree, const flow_box_t *box, int32_t x, int32_t y, flow_point_t scroll)
{
    return flow_box_covered_within(tree, box, x, y, scroll, NULL);
}

bool flow_box_covered(const flow_tree_t *tree, const flow_box_t *box, flow_point_t scroll)
{
    if (tree == NULL || box == NULL)
        return false;
    os64_gui_rect_t r = flow_box_doc_rect(box, scroll);
    return flow_box_covered_at(tree, box, (int32_t)((int64_t)r.x + r.w / 2), (int32_t)((int64_t)r.y + r.h / 2),
                               scroll);
}

// Everything in the flow — a relative box is, an out-of-flow one is not — the
// last painted winning. Not pruned on overflow rects, which leave every
// positioned box out: a relative one is in the flow all the same, and it
// may sit anywhere its tree parent's rect does not reach. A walk of the
// in-flow tree, once per layout, for a face that anchors on it.
static const flow_box_t *hit_in_flow(const flow_box_t *b, int32_t x, int32_t y)
{
    const flow_box_t *found = NULL;
    for (const flow_box_t *c = b->first; c != NULL; c = c->next) {
        if (c->positioned && f_out_of_flow(c->style))
            continue;
        const flow_box_t *h = hit_in_flow(c, x, y);
        if (h != NULL)
            found = h;
    }
    if (found != NULL)
        return found;
    // What the pointer passes through is still where it is: an anchor is a
    // place, not a target, so pointer-events is not asked here. Places are
    // where the flow put them, sticky boxes unpushed and scroll containers
    // unscrolled, so what clips a frame from outside is asked where it
    // stands.
    if (!holds(b->rect, x, y) || (b->clipped && !holds(b->clip, x, y)))
        return NULL;
    for (const flow_frame_t *s = b->frame; s != NULL && s->clipped; s = s->outer)
        if (s->clips && !holds(s->clip, x, y))
            return NULL;
    return b;
}

const flow_box_t *flow_hit_in_flow(const flow_tree_t *tree, int32_t x, int32_t y)
{
    return tree != NULL && tree->root != NULL ? hit_in_flow(tree->root, x, y) : NULL;
}

int32_t flow_npositioned(const flow_tree_t *tree)
{
    return tree != NULL ? tree->npositioned : 0;
}

const flow_box_t *flow_positioned(const flow_tree_t *tree, int32_t i)
{
    return tree != NULL && i >= 0 && i < tree->npositioned ? tree->positioned[i] : NULL;
}

const flow_box_t *flow_box_for(const flow_tree_t *tree, const os64_html_node_t *node)
{
    return tree != NULL ? f_map_get(&tree->first, node) : NULL;
}

const os64_html_node_t *flow_clip_parent(const flow_tree_t *tree, const os64_html_node_t *node)
{
    if (tree == NULL || node == NULL || node->kind != OS64_HTML_ELEMENT)
        return NULL;
    const FStyled *st = f_style_of(tree->styles, node);
    const os64_html_node_t *parent = f_flat_parent(tree_doc(tree), node);
    while (parent != NULL && parent->kind != OS64_HTML_ELEMENT)
        parent = parent->kind == OS64_HTML_DOCUMENT ? NULL : f_flat_parent(tree_doc(tree), parent);
    if (st == NULL || parent == NULL)
        return NULL;
    flow_position_t position = st->style.position;
    if (position != FLOW_POSITION_ABSOLUTE && position != FLOW_POSITION_FIXED)
        return parent;
    // An absolute or fixed box's containing block is its parent's anchor
    // (FStyled.anchor, fixed_anchor): the nearest element that can be one;
    // the top layer's is the viewport (f_top_layer).
    if (f_top_layer(node))
        return NULL;
    const FStyled *of = f_style_of(tree->styles, parent);
    if (of == NULL)
        return NULL;
    return position == FLOW_POSITION_FIXED ? of->fixed_anchor : of->anchor;
}

bool flow_box_clips(const flow_box_t *box, bool x_axis)
{
    if (box == NULL || box->node == NULL || box->style == NULL || box->pseudo != 0 || box->parent == NULL)
        return false;
    if (box->kind == FLOW_BOX_SPAN || box->kind == FLOW_BOX_TEXT || box->kind == FLOW_BOX_LINE ||
        box->kind == FLOW_BOX_MARKER)
        return false;
    // The root's overflow, and the body's when the root's is visible, is
    // the viewport's (f_viewport_overflow): the box itself cuts nothing.
    const flow_box_t *root = box->parent->parent == NULL ? box->parent : NULL;
    if (root != NULL && box->node->kind == OS64_HTML_ELEMENT && box->node->tag == OS64_HTML_TAG_BODY &&
        root->style != NULL && root->style->overflow_x == FLOW_OVERFLOW_VISIBLE &&
        root->style->overflow_y == FLOW_OVERFLOW_VISIBLE)
        return false;
    return f_overflow_clips(x_axis ? box->style->overflow_x : box->style->overflow_y);
}

int32_t flow_nscrollers(const flow_tree_t *tree)
{
    return tree != NULL ? tree->nscrollers : 0;
}

static const flow_frame_t *scroller_at(const flow_tree_t *tree, int32_t i)
{
    return tree != NULL && i >= 0 && i < tree->nscrollers ? tree->scrollers[i] : NULL;
}

const flow_box_t *flow_scroller(const flow_tree_t *tree, int32_t i)
{
    const flow_frame_t *f = scroller_at(tree, i);
    return f != NULL ? f->box : NULL;
}

flow_point_t flow_scroll_range(const flow_tree_t *tree, int32_t i)
{
    const flow_frame_t *f = scroller_at(tree, i);
    return f != NULL ? f->range : (flow_point_t){0, 0};
}

flow_point_t flow_scroll_at(const flow_tree_t *tree, int32_t i)
{
    const flow_frame_t *f = scroller_at(tree, i);
    return f != NULL ? f->at : (flow_point_t){0, 0};
}

static int32_t held(int32_t v, int32_t most)
{
    return v < 0 ? 0 : v > most ? most : v;
}

flow_point_t flow_scroll_set(flow_tree_t *tree, int32_t i, flow_point_t at)
{
    if (scroller_at(tree, i) == NULL)
        return (flow_point_t){0, 0};
    flow_frame_t *f = tree->scrollers[i];
    flow_point_t was = f->at;
    f->at = (flow_point_t){held(at.x, f->range.x), held(at.y, f->range.y)};
    if (f->at.x != was.x || f->at.y != was.y)
        drawn_changed(f->box, true, ++tree->drawn);
    return f->at;
}

int32_t flow_box_scroller(const flow_box_t *box)
{
    for (const flow_frame_t *f = box != NULL ? box->frame : NULL; f != NULL; f = f->outer)
        if (f->kind == F_FRAME_SCROLL)
            return f->index;
    return -1;
}

int32_t flow_scroller_for(const flow_tree_t *tree, const os64_html_node_t *node)
{
    // The element's own scroller, never one its ::before or ::after made.
    for (int32_t i = 0; node != NULL && i < flow_nscrollers(tree); i++)
        if (tree->scrollers[i]->box->node == node && tree->scrollers[i]->box->pseudo == 0)
            return i;
    return -1;
}

// Where along one axis a container's view [at, at + view) must start to
// show [b0, b1), both in its content's coordinates from its padding edge:
// the start edge at the view's start (`start`), or the least move that
// shows it (nearest), the start edge winning when it does not fit.
static int64_t reveal_axis(int64_t at, int64_t view, int64_t b0, int64_t b1, bool start)
{
    if (start || b0 < at || b1 - b0 > view)
        return b0;
    return b1 > at + view ? b1 - view : at;
}

// NEAREST's four cases (flow.h): an edge before the view and none after
// it goes to the start when the span fits and the end when it does not;
// an edge after it and none before, the other way about.
int64_t flow_reveal_axis(int64_t at, int64_t view, int64_t b0, int64_t b1, flow_reveal_align_t how)
{
    int64_t w = b1 - b0;
    switch (how) {
    case FLOW_REVEAL_START: return b0;
    case FLOW_REVEAL_END: return b1 - view;
    case FLOW_REVEAL_CENTER: return b0 + (w - view) / 2;
    default: break;
    }
    bool before = b0 < at, after = b1 > at + view;
    if (before == after)
        return at;
    return before == (w <= view) ? b0 : b1 - view;
}

// Each container is asked to show the TARGET, never the container inside
// it (CSSOM View's walk): the target's rect (`within` it) taken into the
// container's content coordinates as it stands now, after the containers
// inside have moved — its own frame offset less the one the container's
// content is drawn moved by, at the page unscrolled — then measured from
// the padding edge. `aligned` false is a fragment's rule (reveal_axis),
// true scrollIntoView's (flow_reveal_axis); `nearest` stops after the
// first container. The bounds aligned are the box's untransformed ones, so
// a scaled or rotated target can be left partly outside (DEBTS.md).
static void reveal_walk(flow_tree_t *tree, const flow_box_t *box, os64_gui_rect_t within, bool aligned,
                        flow_reveal_align_t block, flow_reveal_align_t inline_axis, bool nearest)
{
    flow_point_t still = {0, 0};
    for (int32_t i = flow_box_scroller(box); scroller_at(tree, i) != NULL;
         i = nearest ? -1 : flow_box_scroller(tree->scrollers[i]->box)) {
        flow_frame_t *f = tree->scrollers[i];
        Frames m = {.n = 0}, mc = {.n = 0};
        flow_point_t ot = frame_of(&m, box->frame, box->fixed, still);
        flow_point_t oc = frame_of(&mc, f, box->fixed, still);
        int64_t x0 = (int64_t)box->rect.x + within.x + ot.x - oc.x - f->pad.x;
        int64_t y0 = (int64_t)box->rect.y + within.y + ot.y - oc.y - f->pad.y;
        int64_t x = aligned ? flow_reveal_axis(f->at.x, f->pad.w, x0, x0 + within.w, inline_axis)
                            : reveal_axis(f->at.x, f->pad.w, x0, x0 + within.w, false);
        int64_t y = aligned ? flow_reveal_axis(f->at.y, f->pad.h, y0, y0 + within.h, block)
                            : reveal_axis(f->at.y, f->pad.h, y0, y0 + within.h, true);
        flow_scroll_set(tree, i, (flow_point_t){edge32(x), edge32(y)});
    }
}

void flow_scroll_reveal(flow_tree_t *tree, const flow_box_t *box)
{
    if (box != NULL)
        reveal_walk(tree, box, (os64_gui_rect_t){0, 0, box->rect.w, box->rect.h}, false, FLOW_REVEAL_START,
                    FLOW_REVEAL_NEAREST, false);
}

void flow_scroll_reveal_aligned(flow_tree_t *tree, const flow_box_t *box, const os64_gui_rect_t *within,
                                flow_reveal_align_t block, flow_reveal_align_t inline_axis, bool nearest)
{
    if (box != NULL)
        reveal_walk(tree, box, within != NULL ? *within : (os64_gui_rect_t){0, 0, box->rect.w, box->rect.h},
                    true, block, inline_axis, nearest);
}

int32_t flow_nimages(const flow_tree_t *tree)
{
    return tree != NULL ? tree->nimages : 0;
}

const flow_box_t *flow_image(const flow_tree_t *tree, int32_t i)
{
    return tree != NULL && i >= 0 && i < tree->nimages ? tree->images[i] : NULL;
}

int32_t flow_ncontrols(const flow_tree_t *tree)
{
    return tree != NULL ? tree->ncontrols : 0;
}

const flow_box_t *flow_control(const flow_tree_t *tree, int32_t i)
{
    return tree != NULL && i >= 0 && i < tree->ncontrols ? tree->controls[i] : NULL;
}

int64_t flow_dump(const flow_tree_t *tree, char *out, size_t cap)
{
    if (tree == NULL) {
        if (cap > 0)
            out[0] = '\0';
        return 0;
    }
    return f_tree_dump(tree->root, (const flow_frame_t *const *)tree->scrollers, flow_width(tree),
                       flow_height(tree), tree->incomplete, out,
                       cap);
}

// ── Ticks (PILE3.md § Animations in place) ─────────────────────────────

// What a tick's values are made with (f_motion_style): the arena its lists
// come from, within what is left of the room the layout left them
// (flow_tree.tick_room); and the element's keyframes, every one resolved
// by the layout (FMotion.resolved).
typedef struct {
    FArena *arena;
    size_t left;
    const FMotion *m;
} Ticking;

static void *tick_alloc(void *ctx, size_t bytes)
{
    Ticking *k = ctx;
    if (bytes > k->left)
        return NULL;
    void *p = f_arena_alloc(k->arena, bytes);
    if (p != NULL)
        k->left -= bytes;
    return p;
}

static const FResolved *tick_resolved(void *ctx, int32_t a, int32_t frame, const flow_style_t *over)
{
    const FMotion *m = ((Ticking *)ctx)->m;
    return m->resolved[2 * (m->first[a] + frame) + (over != NULL)];
}

// A box's ink with its shadows as they are now, MERGED into what it was —
// a box's ink only grows while its tree lives — and handed up as ink_reach
// hands it: the ink to the stacked box that holds it, and whether an
// outline is held past it too, to every ancestor, as ink_up hands that
// (visit_outlines walks into stacked boxes that are not contexts).
static void ink_grown(flow_box_t *b, uint32_t zoom)
{
    int32_t was[4];
    os64_memcpy(was, b->ink, sizeof(was));
    own_ink(b, zoom);
    for (int k = 0; k < 4; k++)
        b->ink[k] = b->ink[k] > was[k] ? b->ink[k] : was[k];
    const flow_box_t *c = b;
    for (; c->parent != NULL && !c->stacked; c = c->parent)
        ink_up(c);
    for (; c->holds_outline && c->parent != NULL && !c->parent->holds_outline; c = c->parent)
        ((flow_box_t *)c->parent)->holds_outline = true;
}

// WHAT A CHANGE PAINTS, WHERE THE PAGE SHOWS IT: what the changed box
// paints, at each box from it out to the root, spread by that box's filter
// when it is a filtered group (flow_filter_reach, which holds a drop
// shadow's offset, and the farther a blur made on a reduced copy reads,
// FLOW_FILTER_READS_MORE) and cut to that group's bounds, then taken
// through that box's matrix, with what the warp reads past it, and cut to
// its clip, when it is drawn through one (nested_reach) — a filter is
// spread before its own box's matrix, as group_bounds spreads it — so
// nested filters, a filter inside a matrix and a matrix inside a filter
// each spread it in the coordinates that filter is drawn in, and every
// mark a tick or a layout's parts make takes the same walk. Every
// function yonder draws is local — the colour functions touch one pixel, a
// blur or a shadow no farther than its reach — and a list holding a URL is
// drawn unfiltered (FILTER.md § 2); a function filter_local does not name,
// one added later, repaints its group's whole bounds until it is. The
// spread is cut to a group's bounds only where they are known: a group
// with no OPEN (a tree built short of memory) is spread uncut, or, for a
// function not named, without bound. `MarkMemo` keeps the OPEN layers and
// bounds of the last few filtered groups looked up, so the boxes of one
// changed subtree work each group out once, and the last rect marked, so a
// rect marked again straight after is not marked twice.
#define MARK_MEMO 4
static bool same_rect(os64_gui_rect_t a, os64_gui_rect_t b);
typedef struct {
    const flow_box_t *box[MARK_MEMO];
    int32_t open[MARK_MEMO];
    os64_gui_rect_t whole[MARK_MEMO];   // the group's bounds, when `open` is one
    int32_t next;
    bool marked;
    os64_gui_rect_t last;
} MarkMemo;

// Whether `a` is a filtered group: a filtered box that is a context, and so
// a group (makes_context, is_group).
static bool filtered_group(const flow_box_t *a)
{
    return f_group_filter(a->style, f_atom(a)) && !a->unpainted && (a->stacked || a->parent == NULL);
}

// The layer of filtered group `a`'s OPEN, or -1, and with one its bounds
// in `*whole`: `bounds`' when every group's were worked out, else worked
// out once for the memo.
static int32_t open_of(const flow_tree_t *t, const flow_box_t *a, flow_point_t scroll, MarkMemo *memo,
                       const os64_gui_rect_t *bounds, os64_gui_rect_t *whole)
{
    for (int32_t i = 0; i < MARK_MEMO; i++)
        if (memo->box[i] == a) {
            *whole = memo->whole[i];
            return memo->open[i];
        }
    int32_t open = -1, end;
    for (int32_t k = 0; k < t->nlayers && open < 0; k++)
        if (t->layers[k].box == a && t->layers[k].part == PART_OPEN)
            open = k;
    *whole = open < 0 ? (os64_gui_rect_t){0, 0, 0, 0} : bounds != NULL ? bounds[open] : group_bounds(t, open, scroll, &end);
    int32_t slot = memo->next;
    memo->next = (memo->next + 1) % MARK_MEMO;
    memo->box[slot] = a;
    memo->open[slot] = open;
    memo->whole[slot] = *whole;
    return open;
}

// Whether every function of `a`'s filter list spreads a pixel no farther
// than flow_filter_reach says it does; a function not named here is taken
// as one that may not.
static bool filter_local(const flow_box_t *a)
{
    for (int32_t i = 0; i < a->style->nfilter; i++)
        switch (a->style->filter[i].fn) {
        case FLOW_FILTER_URL:
        case FLOW_FILTER_BLUR:
        case FLOW_FILTER_BRIGHTNESS:
        case FLOW_FILTER_CONTRAST:
        case FLOW_FILTER_GRAYSCALE:
        case FLOW_FILTER_INVERT:
        case FLOW_FILTER_OPACITY:
        case FLOW_FILTER_SEPIA:
        case FLOW_FILTER_SATURATE:
        case FLOW_FILTER_HUE_ROTATE:
        case FLOW_FILTER_DROP_SHADOW:
            break;
        default:
            return false;
        }
    return true;
}

// `r` spread by `a`'s filter: its reach, and what its blurs read past it.
static os64_gui_rect_t filter_spread(const flow_box_t *a, os64_gui_rect_t r)
{
    int32_t d[4];
    flow_filter_reach(a, d);
    int64_t more = 0;
    for (int32_t i = 0; i < a->style->nfilter; i++)
        if (a->style->filter[i].fn == FLOW_FILTER_BLUR || a->style->filter[i].fn == FLOW_FILTER_DROP_SHADOW)
            more += FLOW_FILTER_READS_MORE;
    if ((d[0] | d[1] | d[2] | d[3]) == 0)
        return r;
    for (int k = 0; k < 4; k++)
        d[k] = (int32_t)((int64_t)d[k] + more < INT32_MAX / 4 ? (int64_t)d[k] + more : INT32_MAX / 4);
    return grown(r, d);
}

// `r`, what `b` paints in the coordinates it is painted in — its own
// filter already spread into it when `spread` is false, as a group's
// bounds have it — spread, cut and taken out at each box from `b` as above,
// handed to `mark` in page coordinates at `scroll` with `b`, unless a clip
// leaves nothing of it or it is the rect last marked.
static void mark_reach(const flow_tree_t *t, const flow_box_t *b, os64_gui_rect_t r, bool spread,
                       flow_point_t scroll, MarkMemo *memo, const os64_gui_rect_t *bounds,
                       void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx)
{
    for (const flow_box_t *a = b; a != NULL && r.w > 0 && r.h > 0; a = a->parent) {
        if ((a != b || spread) && filtered_group(a)) {
            os64_gui_rect_t whole;
            if (open_of(t, a, scroll, memo, bounds, &whole) >= 0) {
                r = meet(filter_local(a) ? filter_spread(a, r) : whole, whole);
            } else {
                int32_t all[4] = {INT32_MAX / 4, INT32_MAX / 4, INT32_MAX / 4, INT32_MAX / 4};
                r = filter_local(a) ? filter_spread(a, r) : grown(r, all);
            }
        }
        if (!nested_reach(a, r, scroll, &r))
            return;
    }
    if (r.w <= 0 || r.h <= 0 || (memo->marked && same_rect(r, memo->last)))
        return;
    memo->marked = true;
    memo->last = r;
    mark(ctx, b, r);
}

// What each element a tick changes paints, handed to `mark` in page
// coordinates at `scroll` (and the canvas's possible owner whatever it
// reaches, below): a group's bounds (group_bounds) taken out
// through every matrix; any other element's boxes' overflow rects grown by
// their ink and cut to their clips, as a group holds them (layer_reach);
// either spread by the filters it is drawn through and taken out through
// every matrix (mark_reach). Every group's bounds are worked in the tree's
// own storage (tick_group_bounds) when a changed element is a group.
static void tick_marks(flow_tree_t *t, flow_point_t scroll,
                       void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx)
{
    bool groups = false;
    for (int32_t i = 0; i < t->nticking; i++)
        groups |= t->ticking[i].changed && t->ticking[i].open >= 0;
    const os64_gui_rect_t *bounds = groups ? tick_group_bounds(t, scroll) : NULL;
    MarkMemo memo = {.marked = false};
    for (int32_t i = 0; i < t->nticking; i++) {
        const FTick *e = &t->ticking[i];
        if (!e->changed)
            continue;
        // The element whose background the canvas may take paints the
        // whole view wherever its box is, whatever its box or its group
        // reaches — nothing, for a body whose content is all positioned
        // out of it: it is handed over with an empty rectangle too, and
        // the painter says whether it paints the view (may_own_canvas).
        if (e->nboxes > 0 && !e->boxes[0]->unpainted && may_own_canvas(t, e->boxes[0]->node))
            mark(ctx, e->boxes[0], (os64_gui_rect_t){0, 0, 0, 0});
        if (e->open >= 0) {
            const flow_box_t *g = t->layers[e->open].box;
            int32_t end;
            os64_gui_rect_t own = bounds != NULL ? bounds[e->open] : group_bounds(t, e->open, scroll, &end);
            mark_reach(t, g, own, false, scroll, &memo, bounds, mark, ctx);
            continue;
        }
        for (int32_t j = 0; j < e->nboxes; j++) {
            const flow_box_t *b = e->boxes[j];
            os64_gui_rect_t r;
            if (!b->unpainted && layer_reach(&(Layer){b, PART_WHOLE}, scroll, &r))
                mark_reach(t, b, r, true, scroll, &memo, bounds, mark, ctx);
        }
    }
}

void flow_box_marks(const flow_tree_t *tree, const flow_box_t *box, flow_point_t scroll,
                    void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx)
{
    os64_gui_rect_t r;
    MarkMemo memo = {.marked = false};
    if (tree != NULL && box != NULL && !box->unpainted && layer_reach(&(Layer){box, PART_WHOLE}, scroll, &r))
        mark_reach(tree, box, r, true, scroll, &memo, NULL, mark, ctx);
}

bool flow_motion_tick(flow_tree_t *tree, uint64_t now, flow_point_t scroll,
                      void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                      bool *moved)
{
    if (moved != NULL)
        *moved = false;
    if (tree == NULL || tree->nticking == 0)
        return true;
    // The lists come from the arena the styles do not point into, so the
    // one they do is left whole for a tick that is not taken.
    int to = tree->live == 0 ? 1 : 0;
    FArena *lists = &tree->tick_lists[to];
    f_arena_free(lists);
    lists->cap = SIZE_MAX;
    Ticking k = {lists, tree->tick_room, NULL};
    for (int32_t i = 0; i < tree->nticking; i++) {
        const FMotion *m = tree->ticking[i].st->motion;
        for (int32_t a = 0; a < m->nanims; a++) {
            tree->ticking[i].saved[2 * a] = m->anims[a].holds;
            tree->ticking[i].saved[2 * a + 1] = m->anims[a].dropped;
        }
    }
    // Every element worked before any is written. One past its next phase
    // edge stays at the time it is at, which the layout moves it on from;
    // its lists are made again all the same, in the arena the styles will
    // point into.
    bool ok = true;
    for (int32_t i = 0; ok && i < tree->nticking; i++) {
        FTick *e = &tree->ticking[i];
        const FMotion *m = e->st->motion;
        e->at = (double)now < m->edge ? (double)now : m->at;
        e->worked = m->base;
        k.m = m;
        ok = f_motion_style(m, e->at, &e->worked, tick_alloc, tick_resolved, &k, NULL, true);
    }
    if (!ok) {
        for (int32_t i = 0; i < tree->nticking; i++) {
            const FMotion *m = tree->ticking[i].st->motion;
            for (int32_t a = 0; a < m->nanims; a++) {
                m->anims[a].holds = tree->ticking[i].saved[2 * a];
                m->anims[a].dropped = tree->ticking[i].saved[2 * a + 1];
            }
        }
        f_arena_free(lists);
        return false;
    }
    // Each element that changed stamps its boxes' `drawn` (drawn_changed):
    // its own only when a value it draws changed, not only how its group
    // is laid.
    uint64_t stamp = 0;
    for (int32_t i = 0; i < tree->nticking; i++) {
        FTick *e = &tree->ticking[i];
        FProps props = {{0}};
        e->changed = f_motion_changed_props(e->st->motion, &e->st->style, &e->worked, &props);
        if (!e->changed)
            continue;
        f_props_remove(&props, GARB_TRANSFORM);
        f_props_remove(&props, GARB_TRANSLATE);
        f_props_remove(&props, GARB_ROTATE);
        f_props_remove(&props, GARB_SCALE);
        f_props_remove(&props, GARB_TRANSFORM_ORIGIN);
        f_props_remove(&props, GARB_OPACITY);
        bool own = false;
        for (int32_t w = 0; w < F_PROP_WORDS; w++)
            own = own || props.w[w] != 0;
        if (stamp == 0)
            stamp = ++tree->drawn;
        for (int32_t j = 0; j < e->nboxes; j++)
            drawn_changed(e->boxes[j], own, stamp);
    }
    if (mark != NULL)
        tick_marks(tree, scroll, mark, ctx);
    for (int32_t i = 0; i < tree->nticking; i++) {
        FTick *e = &tree->ticking[i];
        f_motion_take(e->st->motion, &e->st->style, &e->worked);
        e->st->motion->at = e->at;
        for (int32_t j = 0; e->changed && j < e->nboxes; j++) {
            flow_box_t *b = e->boxes[j];
            flow_frame_t *f = (flow_frame_t *)b->frame;
            if (f != NULL && f->box == b && f->kind == F_FRAME_TRANSFORM) {
                flow_frame_t was = *f;
                transform_fill(f, b->style);
                if (moved != NULL && os64_memcmp(&was, f, sizeof(was)) != 0)
                    *moved = true;
            }
            ink_grown(b, tree->zoom);
        }
    }
    if (mark != NULL)
        tick_marks(tree, scroll, mark, ctx);
    tree->live = to;
    tree->tick_ms = now;
    return true;
}

void flow_motion_ticked(const flow_tree_t *tree,
                        void (*each)(void *ctx, const os64_html_node_t *node, uint8_t pseudo, int32_t prop),
                        void *ctx)
{
    for (int32_t i = 0; tree != NULL && i < tree->nticking; i++) {
        const FTick *e = &tree->ticking[i];
        if (!e->changed || e->nboxes == 0)
            continue;
        FProps set = {{0}};
        const FMotion *m = e->st->motion;
        for (int32_t a = 0; a < m->nanims; a++)
            for (int32_t w = 0; w < F_PROP_WORDS; w++)
                set.w[w] |= m->anims[a].props.w[w];
        for (int32_t p = 0; p < GARB_NPROPS; p++)
            if (f_props_has(&set, (garb_prop_t)p))
                each(ctx, e->boxes[0]->node, e->boxes[0]->pseudo, p);
    }
}

// ── What a layout for the animations changed (YONDER_PERF.md § perf-4) ──

static bool same_rect(os64_gui_rect_t a, os64_gui_rect_t b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

// Whether two boxes are laid out alike: everything a layout decides about a
// box's place, size, cut and order. A box's ink is left out on purpose: a
// shadow changes a box's ink and nothing a layout places, and comparing it
// would refuse every frame of a text shadow, which is what the parts are for.
static bool same_box(const flow_box_t *a, const flow_box_t *b)
{
    return a->kind == b->kind && a->node == b->node && same_rect(a->rect, b->rect) &&
           same_rect(a->overflow, b->overflow) && same_rect(a->content, b->content) &&
           a->baseline == b->baseline && a->begin == b->begin && a->length == b->length &&
           a->clipped == b->clipped && (!a->clipped || same_rect(a->clip, b->clip)) &&
           a->positioned == b->positioned && a->floated == b->floated && a->stacked == b->stacked &&
           a->fixed == b->fixed && a->scroller == b->scroller && a->unpainted == b->unpainted;
}

// The node a box stands for, or its nearest ancestor's when it stands for
// none (an anonymous box), so that a difference can be named.
static const os64_html_node_t *box_named(const flow_box_t *b)
{
    while (b != NULL && b->node == NULL)
        b = b->parent;
    return b != NULL ? b->node : NULL;
}

// Whether two trees are the same boxes laid out alike (same_box), in the same
// order, painted in the same layers, scrolled alike: FLOW_PARTS_MARKED when
// they are, else what differs first, with the box's node at `*node` for a
// box scrolled or laid out otherwise.
static flow_parts_why_t boxes_differ(const flow_tree_t *a, const flow_tree_t *b, const os64_html_node_t **node)
{
    *node = NULL;
    if (a->nstacked != b->nstacked || a->nlayers != b->nlayers)
        return FLOW_PARTS_LAYERS;
    if (a->nscrollers != b->nscrollers)
        return FLOW_PARTS_MOVED;
    for (int32_t k = 0; k < a->nlayers; k++)
        if (a->layers[k].part != b->layers[k].part || a->layers[k].box->node != b->layers[k].box->node)
            return FLOW_PARTS_LAYERS;
    for (int32_t k = 0; k < a->nscrollers; k++) {
        flow_point_t pa = flow_scroll_at(a, k), pb = flow_scroll_at(b, k);
        if (pa.x != pb.x || pa.y != pb.y) {
            *node = box_named(flow_scroller(b, k));
            return FLOW_PARTS_SCROLLED;
        }
    }
    const flow_box_t *x = a->root, *y = b->root;
    while (x != NULL && y != NULL) {
        if (!same_box(x, y) || (x->first == NULL) != (y->first == NULL)) {
            *node = box_named(y);
            return FLOW_PARTS_MOVED;
        }
        if (x->first != NULL) {
            x = x->first;
            y = y->first;
            continue;
        }
        while (x != NULL && x->next == NULL) {
            if (y->next != NULL) {
                *node = box_named(y->next);
                return FLOW_PARTS_MOVED;
            }
            x = x->parent;
            y = y->parent;
        }
        if (x == NULL)
            break;
        if (y->next == NULL) {
            *node = box_named(x->next);
            return FLOW_PARTS_MOVED;
        }
        x = x->next;
        y = y->next;
    }
    if (x != NULL || y != NULL) {
        *node = box_named(x != NULL ? x : y);
        return FLOW_PARTS_MOVED;
    }
    return FLOW_PARTS_MARKED;
}

// The parts of one tree: each changed element (`changed`, node -> what of it
// changed) handed to `mark` — a group's bounds, else the reach of each box
// that stands for its boxes (pieces_holder, the rule motion_due's view asks),
// either spread by the filters it is drawn through and taken out through
// every matrix (mark_reach) — and each stacked box drawn outside one that
// takes from it what changed
// (stacked_from, the rule motion_due asks).
typedef struct {
    const flow_tree_t *t;
    const FMap *changed;
    flow_point_t scroll;
    void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r);
    void *ctx;
    const flow_box_t *b;        // the stacked box stacked_from walks up from
    int32_t visits;             // elements the walks have visited, against PARTS_WALK_MAX
    const os64_gui_rect_t *bounds;  // all_group_bounds', or NULL
    MarkMemo memo;
} Parts;

// What the stacked boxes' walks may visit in one tree before the parts are
// refused, checked between walks, so one walk's depth past it at most.
// Each stacked box walks its ancestors, so stacked boxes nested deep inside
// a changed element cost the square of the depth; past this a whole-view
// repaint is the cheaper answer, and a page of ordinary depth stays far
// below it.
#define PARTS_WALK_MAX 16384

static void part_box(Parts *pp, const flow_box_t *b)
{
    os64_gui_rect_t r;
    b = pieces_holder(b);
    if (!b->unpainted && layer_reach(&(Layer){b, PART_WHOLE}, pp->scroll, &r))
        mark_reach(pp->t, b, r, true, pp->scroll, &pp->memo, pp->bounds, pp->mark, pp->ctx);
}

static bool part_from(void *ctx, const os64_html_node_t *a, const FStyled *st, const FProps *ask,
                      bool through)
{
    Parts *pp = ctx;
    (void)st;
    pp->visits++;
    const FProps *ch = f_map_get(pp->changed, a);
    if (ch == NULL)
        return true;
    bool takes = through;
    for (int w = 0; w < F_PROP_WORDS && !takes; w++)
        takes = (ask->w[w] & ch->w[w]) != 0;
    if (!takes)
        return true;
    part_box(pp, pp->b);
    return false;
}

// Whether element `n` draws nothing in `tree`: no box stands for it or for
// anything inside it — what a replaced element holds (a select's options,
// which its widget draws instead) and what is under a `display: none`.
static bool draws_none(const flow_tree_t *tree, const os64_html_node_t *n)
{
    if (f_map_get(&tree->first, n) != NULL)
        return false;
    const os64_html_document_t *doc = tree_doc(tree);
    for (const os64_html_node_t *c = os64_html_flat_first_child(doc, n); c != NULL; c = flat_after(doc, n, c, true))
        if (f_map_get(&tree->first, c) != NULL)
            return false;
    return true;
}

// FLOW_PARTS_MARKED, else why not: the walks past PARTS_WALK_MAX, or no
// memory. `boxes` (`nboxes` of them, of tree `t`) are marked too, each by
// its own reach (part_box) whatever its node: what flow_change_parts found
// moved inside them.
static flow_parts_why_t parts_in(const flow_tree_t *t, const FMap *changed, flow_point_t scroll,
                                 void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                                 const flow_box_t *const *boxes, int32_t nboxes)
{
    Parts pp = {t, changed, scroll, mark, ctx, NULL, 0, NULL, {.marked = false}};
    FMap grouped = {0};
    bool ok = true;
    // Every group's bounds in one pass (all_group_bounds) when any changed
    // element opens one, so nested changing groups cost one walk, not one
    // each; group_bounds alone when there is no memory for it.
    bool groups = false;
    for (int32_t k = 0; !groups && k < t->nlayers; k++)
        groups = t->layers[k].part == PART_OPEN && t->layers[k].box->node != NULL &&
                 t->layers[k].box->pseudo == GARB_PSEUDO_NONE && f_map_get(changed, t->layers[k].box->node) != NULL;
    os64_gui_rect_t *bounds = groups ? all_group_bounds(t, scroll) : NULL;
    pp.bounds = bounds;
    for (int32_t k = 0; ok && k < t->nlayers; k++) {
        const Layer *l = &t->layers[k];
        if (l->part != PART_OPEN || l->box->node == NULL || l->box->pseudo != GARB_PSEUDO_NONE ||
            f_map_get(changed, l->box->node) == NULL || f_map_get(&grouped, l->box->node) != NULL)
            continue;
        int32_t end;
        os64_gui_rect_t in = bounds != NULL ? bounds[k] : group_bounds(t, k, scroll, &end);
        mark_reach(t, l->box, in, false, scroll, &pp.memo, bounds, mark, ctx);
        ok = f_map_put(&grouped, l->box->node, (void *)l);
    }
    for (const flow_box_t *b = t->root; ok && b != NULL;) {
        if (b->node != NULL && f_map_get(changed, b->node) != NULL && f_map_get(&grouped, b->node) == NULL)
            part_box(&pp, b);
        if (b->first != NULL) {
            b = b->first;
            continue;
        }
        while (b != NULL && b->next == NULL)
            b = b->parent;
        b = b != NULL ? b->next : NULL;
    }
    for (int32_t i = 0; ok && i < nboxes; i++)
        part_box(&pp, boxes[i]);
    flow_parts_why_t why = ok ? FLOW_PARTS_MARKED : FLOW_PARTS_MEMORY;
    for (int32_t i = 0; why == FLOW_PARTS_MARKED && i < t->nstacked; i++) {
        pp.b = t->stacked[i];
        if (pp.b->node != NULL)
            stacked_from(t, pp.b, part_from, &pp);
        if (pp.visits > PARTS_WALK_MAX)
            why = FLOW_PARTS_DEEP;
    }
    f_map_free(&grouped);
    os64_free(bounds);
    return why;
}

bool flow_layout_parts(const flow_tree_t *was, const flow_tree_t *now, flow_point_t scroll,
                       void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                       flow_parts_said_t *said)
{
    flow_parts_said_t none;
    if (said == NULL)
        said = &none;
    *said = (flow_parts_said_t){FLOW_PARTS_MARKED, NULL, -1};
    if (was == NULL || now == NULL || was->styles == NULL || now->styles == NULL || was->incomplete ||
        now->incomplete) {
        said->why = FLOW_PARTS_INCOMPLETE;
        return false;
    }
    if (was->styles->nanimated != now->styles->nanimated) {
        said->why = FLOW_PARTS_ANIMATED;
        return false;
    }
    said->why = boxes_differ(was, now, &said->node);
    if (said->why != FLOW_PARTS_MARKED)
        return false;
    int32_t n = now->styles->nanimated;
    FProps *changes = os64_calloc(n > 0 ? (size_t)n : 1, sizeof(*changes));
    if (changes == NULL) {
        said->why = FLOW_PARTS_MEMORY;
        return false;
    }
    FMap changed = {0};
    bool any = false;
    for (int32_t i = 0; said->why == FLOW_PARTS_MARKED && i < n; i++) {
        const os64_html_node_t *node = now->styles->animated[i];
        const FStyled *a = f_style_of(was->styles, node), *b = f_style_of(now->styles, node);
        if (was->styles->animated[i] != node || a == NULL || b == NULL) {
            said->why = FLOW_PARTS_ANIMATED;
            break;
        }
        bool moved = false;
        if (a->motion != NULL)
            moved |= f_motion_changed_props(a->motion, &a->style, &b->style, &changes[i]);
        if (b->motion != NULL)
            moved |= f_motion_changed_props(b->motion, &a->style, &b->style, &changes[i]);
        // An element drawn by no box, its own or one inside it, shows
        // nothing of what changed: there is nothing to mark. The trees'
        // boxes stand for the same nodes (boxes_differ), so asking one tree
        // is asking both.
        if (!moved || draws_none(now, node))
            continue;
        // What changed must be drawn where the element draws, by boxes of
        // its own: an element that makes none (`display: contents`) is
        // drawn by its descendants', and the canvas may take its background
        // across the whole view (may_own_canvas).
        said->prop = f_props_placed(&changes[i]);
        said->why = said->prop >= 0                         ? FLOW_PARTS_PLACED
                    : f_map_get(&now->first, node) == NULL  ? FLOW_PARTS_NO_BOX
                    : may_own_canvas(now, node)             ? FLOW_PARTS_CANVAS
                    : !f_map_put(&changed, node, &changes[i]) ? FLOW_PARTS_MEMORY
                                                            : FLOW_PARTS_MARKED;
        if (said->why != FLOW_PARTS_MARKED && said->why != FLOW_PARTS_MEMORY)
            said->node = node;
        any = true;
    }
    if (said->why == FLOW_PARTS_MARKED && any) {
        said->why = parts_in(was, &changed, scroll, mark, ctx, NULL, 0);
        if (said->why == FLOW_PARTS_MARKED)
            said->why = parts_in(now, &changed, scroll, mark, ctx, NULL, 0);
    }
    f_map_free(&changed);
    os64_free(changes);
    return said->why == FLOW_PARTS_MARKED;
}

// ── What a script's change painted (LAYOUT_NEEDS_N3.md § 3 B) ───────────

// Whether two boxes are the same box placed alike in itself: what
// same_box asks less the overflow, which follows what is inside the box
// (a move inside it is the walk's to find among its children), and less
// the link and control a box stands in, numbers a page renumbers whenever
// one is added before it: what a link or a control paints is its style's,
// compared by same_drawn, or the face's widget's.
static bool same_own(const flow_box_t *a, const flow_box_t *b)
{
    return a->kind == b->kind && a->node == b->node && a->pseudo == b->pseudo && same_rect(a->rect, b->rect) &&
           same_rect(a->content, b->content) && a->baseline == b->baseline && a->begin == b->begin &&
           a->length == b->length && a->clipped == b->clipped && (!a->clipped || same_rect(a->clip, b->clip)) &&
           a->positioned == b->positioned && a->floated == b->floated && a->stacked == b->stacked &&
           a->fixed == b->fixed && a->scroller == b->scroller && a->unpainted == b->unpainted;
}

// Whether two text runs place the same glyphs from the same fonts at the
// same places: a face swapped behind one family name for another of the
// same metrics (an @font-face rule changed to a file already loaded)
// leaves the style, the bytes and the boxes alike and draws other glyphs.
// One run is alike itself; a run that cannot be read is not alike.
static bool runs_alike(const os64_text_run_t *a, const os64_text_run_t *b)
{
    if (a == b)
        return true;
    os64_text_run_view_t x, y;
    if (a == NULL || b == NULL || os64_text_run_view(a, &x) != OS64_FONT_OK ||
        os64_text_run_view(b, &y) != OS64_FONT_OK || x.glyph_count != y.glyph_count)
        return false;
    for (size_t i = 0; i < x.glyph_count; i++) {
        const os64_text_placement_t *p = &x.glyphs[i], *q = &y.glyphs[i];
        if (p->font_identity != q->font_identity || p->glyph_index != q->glyph_index || p->x != q->x ||
            p->y != q->y)
            return false;
    }
    return true;
}

// Whether two boxes placed alike draw alike: their whole styles (every
// field, as the trees hold them: the old one's as its last tick left them,
// the new one's sampled now), what a fragment holds of its decorations and
// the ellipsis it ends in, and a text's or marker's bytes, and the glyphs
// its run and its ellipsis place, which is where a script's text,
// generated content, a renumbered counter and a face changed behind its
// name show.
static bool same_drawn(const flow_box_t *a, const flow_box_t *b)
{
    if ((a->style == NULL) != (b->style == NULL) || (a->style != NULL && !f_style_equal(a->style, b->style)))
        return false;
    if (a->decoration != b->decoration || a->underline_color != b->underline_color ||
        a->line_through_color != b->line_through_color || (a->ellipsis == NULL) != (b->ellipsis == NULL) ||
        a->line_clamp_end != b->line_clamp_end || (a->ellipsis != NULL && !runs_alike(a->ellipsis, b->ellipsis)))
        return false;
    if (a->kind == FLOW_BOX_TEXT || a->kind == FLOW_BOX_MARKER)
        return (a->length == 0 || (a->text != NULL && b->text != NULL && os64_memcmp(a->text, b->text, a->length) == 0)) &&
               runs_alike(a->run, b->run);
    return true;
}

// The child of `root`, tree `t`'s root box, whose element may own the
// canvas (the body), or NULL.
static const flow_box_t *canvas_child(const flow_tree_t *t, const flow_box_t *root)
{
    for (const flow_box_t *b = root->first; b != NULL; b = b->next)
        if (b->node != NULL && b->pseudo == GARB_PSEUDO_NONE && may_own_canvas(t, b->node))
            return b;
    return NULL;
}

// Whether two boxes' children are the same boxes placed alike in
// themselves, in the same order.
static bool children_alike(const flow_box_t *x, const flow_box_t *y)
{
    const flow_box_t *a = x->first, *b = y->first;
    for (; a != NULL && b != NULL; a = a->next, b = b->next)
        if (!same_own(a, b))
            return false;
    return a == NULL && b == NULL;
}

// The box after `d` in a pre-order walk of the boxes inside `p`, NULL past
// the last.
static const flow_box_t *box_after_in(const flow_box_t *p, const flow_box_t *d)
{
    if (d->first != NULL)
        return d->first;
    while (d != p && d->next == NULL)
        d = d->parent;
    return d == p ? NULL : d->next;
}

// What the walks of one comparison may visit before it is refused, as
// PARTS_WALK_MAX bounds the stacked boxes' walks: past it a whole-view
// repaint is the cheaper answer.
#define CHANGE_WALK_MAX (1 << 20)

// Whether what is inside `p` is held by its reach (layer_reach: its
// overflow grown by its ink, in its own frame): every box inside it in its
// frame, in flow, with no layer of its own. A positioned or stacked box,
// or one a scroll or a transform moves, may paint outside it.
static bool moved_within(const flow_box_t *p, int32_t *visits)
{
    for (const flow_box_t *d = p->first; d != NULL; d = box_after_in(p, d)) {
        if (++*visits > CHANGE_WALK_MAX || d->frame != p->frame || d->positioned || d->fixed || d->stacked)
            return false;
    }
    return true;
}

// Whether svg element `n`, or one it is in, is what another svg may draw
// through a reference (`<use href>`, `url(#id)`): a definition, a symbol,
// a paint server, a clip, a mask, a marker or a filter. libsvg finds a
// reference's target anywhere in the document, other svg roots included.
static bool svg_referable(const os64_html_document_t *doc, const os64_html_node_t *n)
{
    static const char *const kReferable[] = {"defs",    "symbol",   "linearGradient", "radialGradient", "pattern",
                                             "clipPath", "mask",    "marker",         "filter"};
    for (const os64_html_node_t *a = n; a != NULL && a->ns == OS64_HTML_NS_SVG; a = f_flat_parent(doc, a))
        for (size_t i = 0; a->name != NULL && i < sizeof(kReferable) / sizeof(kReferable[0]); i++)
            if (os64_streq(a->name, kReferable[i]))
                return true;
    return false;
}

// The box that draws element `n` in `tree` when it has none of its own: a
// replaced box it is inside (an inline svg's root, a select's widget),
// which draws what is in it from the document and the styles, into `*out`
// (true). Any other box draws nothing of a boxless element (`display:
// none` under it, or `display: contents`, whose children have boxes of
// their own): NULL, true. False when what draws it cannot be bounded: an
// svg element another svg may draw through a reference, or one in an svg
// that draws nothing itself (a sprite sheet's).
static bool drawn_by(const flow_tree_t *tree, const os64_html_node_t *n, const os64_html_node_t **out)
{
    const os64_html_document_t *doc = tree_doc(tree);
    *out = NULL;
    if (n->ns == OS64_HTML_NS_SVG && svg_referable(doc, n))
        return false;
    for (const os64_html_node_t *a = f_flat_parent(doc, n); a != NULL; a = f_flat_parent(doc, a)) {
        const flow_box_t *b = f_map_get(&tree->first, a);
        if (b == NULL)
            continue;
        if (b->kind == FLOW_BOX_REPLACED || (b->kind == FLOW_BOX_ATOMIC && b->first == NULL))
            *out = a;
        break;
    }
    return *out != NULL || n->ns != OS64_HTML_NS_SVG;
}

typedef struct {
    FMap changed;
    const FProps *all;
    const os64_html_node_t **nodes;
    int32_t nnodes, cap_nodes;
    const flow_box_t **was_boxes, **now_boxes;
    int32_t nmoved, cap_moved;
    const flow_tree_t *now;
    flow_parts_said_t *said;
} Change;

// Element `n` changed what it paints: its boxes are marked in both trees,
// unless the canvas may take its background (the whole view, CANVAS).
static bool change_node(Change *c, const os64_html_node_t *n)
{
    if (n == NULL) {
        c->said->why = FLOW_PARTS_NO_BOX;
        return false;
    }
    if (f_map_get(&c->changed, n) != NULL)
        return true;
    if (may_own_canvas(c->now, n)) {
        c->said->why = FLOW_PARTS_CANVAS;
        c->said->node = n;
        return false;
    }
    if (c->nnodes == c->cap_nodes) {
        int32_t cap = c->cap_nodes ? c->cap_nodes * 2 : 32;
        const os64_html_node_t **grown = os64_realloc(c->nodes, (size_t)cap * sizeof(*grown));
        if (grown == NULL) {
            c->said->why = FLOW_PARTS_MEMORY;
            return false;
        }
        c->nodes = grown;
        c->cap_nodes = cap;
    }
    if (!f_map_put(&c->changed, n, (void *)c->all)) {
        c->said->why = FLOW_PARTS_MEMORY;
        return false;
    }
    c->nodes[c->nnodes++] = n;
    return true;
}

// The pair `x` (the old tree's) and `y` (the new one's) hold a move: each
// is marked by its own reach.
static bool change_moved(Change *c, const flow_box_t *x, const flow_box_t *y)
{
    if (c->nmoved == c->cap_moved) {
        int32_t cap = c->cap_moved ? c->cap_moved * 2 : 16;
        const flow_box_t **a = os64_realloc(c->was_boxes, (size_t)cap * sizeof(*a));
        if (a != NULL)
            c->was_boxes = a;
        const flow_box_t **b = a != NULL ? os64_realloc(c->now_boxes, (size_t)cap * sizeof(*b)) : NULL;
        if (b == NULL) {
            c->said->why = FLOW_PARTS_MEMORY;
            return false;
        }
        c->now_boxes = b;
        c->cap_moved = cap;
    }
    c->was_boxes[c->nmoved] = x;
    c->now_boxes[c->nmoved++] = y;
    return true;
}

// Element `n`, which a script's change reached, marked where it is drawn:
// by its own boxes in either tree, else by the replaced box either tree
// draws it in (drawn_by), else nowhere; NO_BOX when what draws it cannot
// be bounded.
static bool change_drawn(Change *c, const flow_tree_t *was, const os64_html_node_t *n)
{
    if (f_map_get(&was->first, n) != NULL || f_map_get(&c->now->first, n) != NULL)
        return change_node(c, n);
    const os64_html_node_t *a, *b;
    if (!drawn_by(was, n, &a) || !drawn_by(c->now, n, &b)) {
        c->said->why = FLOW_PARTS_NO_BOX;
        c->said->node = n;
        return false;
    }
    return (a == NULL || change_node(c, a)) && (b == NULL || change_node(c, b));
}

bool flow_change_parts(const flow_tree_t *was, const flow_tree_t *now, flow_point_t scroll,
                       const os64_html_node_t *const *touched, int32_t ntouched,
                       void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                       flow_parts_said_t *said)
{
    flow_parts_said_t none;
    if (said == NULL)
        said = &none;
    *said = (flow_parts_said_t){FLOW_PARTS_MARKED, NULL, -1};
    if (was == NULL || now == NULL || was->styles == NULL || now->styles == NULL || was->incomplete ||
        now->incomplete || was->doc != now->doc || was->root == NULL || now->root == NULL) {
        said->why = FLOW_PARTS_INCOMPLETE;
        return false;
    }
    // The same layers, the same scrollers scrolled alike, the page as far
    // and each scroller's range alike: none of these is held by a box.
    if (was->nstacked != now->nstacked || was->nlayers != now->nlayers) {
        said->why = FLOW_PARTS_LAYERS;
        return false;
    }
    for (int32_t k = 0; k < was->nlayers; k++)
        if (was->layers[k].part != now->layers[k].part || was->layers[k].box->node != now->layers[k].box->node) {
            said->why = FLOW_PARTS_LAYERS;
            said->node = now->layers[k].box->node;
            return false;
        }
    if (was->nscrollers != now->nscrollers || was->layout->width != now->layout->width ||
        was->layout->height != now->layout->height) {
        said->why = FLOW_PARTS_MOVED;
        return false;
    }
    for (int32_t k = 0; k < was->nscrollers; k++) {
        flow_point_t pa = flow_scroll_at(was, k), pb = flow_scroll_at(now, k);
        const flow_frame_t *fa = was->scrollers[k], *fb = now->scrollers[k];
        if (pa.x != pb.x || pa.y != pb.y || fa->range.x != fb->range.x || fa->range.y != fb->range.y) {
            said->why = pa.x != pb.x || pa.y != pb.y ? FLOW_PARTS_SCROLLED : FLOW_PARTS_MOVED;
            said->node = box_named(flow_scroller(now, k));
            return false;
        }
    }
    FProps all;
    os64_memset(&all, 0xff, sizeof(all));
    Change c = {.all = &all, .now = now, .said = said};
    int32_t visits = 0;
    const flow_box_t *x = was->root, *y = now->root;
    if (!same_own(x, y)) {
        said->why = FLOW_PARTS_MOVED;
        said->node = box_named(y);
    }
    // The two trees walked together, each pair placed alike in itself:
    // one that draws otherwise is its element's change; one whose children
    // differ is marked by its reach, old and new, and not gone into.
    while (said->why == FLOW_PARTS_MARKED && x != NULL) {
        if (++visits > CHANGE_WALK_MAX) {
            said->why = FLOW_PARTS_LONG;
            break;
        }
        if (!same_drawn(x, y) && !change_node(&c, box_named(y)))
            break;
        bool down = x->first != NULL || y->first != NULL;
        if (down && !children_alike(x, y)) {
            if (!moved_within(x, &visits) || !moved_within(y, &visits)) {
                said->why = visits > CHANGE_WALK_MAX ? FLOW_PARTS_LONG : FLOW_PARTS_MOVED;
                said->node = box_named(y);
                break;
            }
            // A move inside the root is not gone into, which would leave
            // the body's style uncompared, whose background the canvas
            // may take across the whole view.
            const flow_box_t *bx = x == was->root ? canvas_child(was, x) : NULL;
            const flow_box_t *by = x == was->root ? canvas_child(now, y) : NULL;
            if ((bx == NULL) != (by == NULL) || (bx != NULL && !same_drawn(bx, by))) {
                said->why = FLOW_PARTS_CANVAS;
                said->node = box_named(by != NULL ? by : y);
                break;
            }
            if (!change_moved(&c, x, y))
                break;
            down = false;
        }
        if (down) {
            x = x->first;
            y = y->first;
            continue;
        }
        while (x != NULL && x->next == NULL) {
            x = x->parent;
            y = y->parent;
        }
        if (x != NULL) {
            x = x->next;
            y = y->next;
        }
    }
    // An element both trees styled that has no box in either is compared
    // by its style too: a replaced box may draw it from the styles (an
    // inline svg's shapes).
    const os64_html_document_t *doc = now->doc;
    const os64_html_node_t *top = os64_html_document_element(doc);
    for (const os64_html_node_t *n = top; said->why == FLOW_PARTS_MARKED && n != NULL;
         n = flat_after(doc, top, n, true)) {
        if (++visits > CHANGE_WALK_MAX) {
            said->why = FLOW_PARTS_LONG;
            break;
        }
        if (n->kind != OS64_HTML_ELEMENT || f_map_get(&was->first, n) != NULL || f_map_get(&now->first, n) != NULL)
            continue;
        const FStyled *a = f_style_of(was->styles, n), *b = f_style_of(now->styles, n);
        if ((a == NULL) == (b == NULL) && (a == NULL || f_style_equal(&a->style, &b->style)))
            continue;
        if (!change_drawn(&c, was, n))
            break;
    }
    // What the script changed that no style says: the caller's elements,
    // marked where they are drawn.
    for (int32_t i = 0; said->why == FLOW_PARTS_MARKED && i < ntouched; i++)
        if (touched[i] != NULL && !change_drawn(&c, was, touched[i]))
            break;
    if (said->why == FLOW_PARTS_MARKED && (c.nnodes > 0 || c.nmoved > 0)) {
        said->why = parts_in(was, &c.changed, scroll, mark, ctx, c.was_boxes, c.nmoved);
        if (said->why == FLOW_PARTS_MARKED)
            said->why = parts_in(now, &c.changed, scroll, mark, ctx, c.now_boxes, c.nmoved);
    }
    f_map_free(&c.changed);
    os64_free(c.nodes);
    os64_free(c.was_boxes);
    os64_free(c.now_boxes);
    return said->why == FLOW_PARTS_MARKED;
}

// ── A box that only moves (restyle.inc's keep_move) ──────────────────────

// The record of `node`'s positioned block-level box under `b`, met in the
// pre-order the public tree was made in, an inline-block's content
// included; NULL when there is none.
static const FBox *box_record_in(const FBox *b, const os64_html_node_t *node)
{
    if (b == NULL || !b->placed)
        return NULL;
    if (b->node == node && b->positioned)
        return b;
    for (const FLine *ln = b->lines; ln != NULL; ln = ln->next)
        for (const FFrag *fr = ln->frags; fr != NULL; fr = fr->next) {
            const FBox *in = fr->kind == FF_ATOMIC && fr->item != NULL ? box_record_in(fr->item->content, node) : NULL;
            if (in != NULL)
                return in;
        }
    for (const FBox *c = b->first; c != NULL; c = c->next) {
        const FBox *in = box_record_in(c, node);
        if (in != NULL)
            return in;
    }
    return NULL;
}

static const FBox *box_record(const flow_tree_t *t, const os64_html_node_t *node)
{
    return t != NULL && t->boxes != NULL ? box_record_in(t->boxes->root, node) : NULL;
}

// Why the public boxes made of `b` cannot be moved by being made again at
// an offset (public_box's relocation), NULL when they can: in the moved
// box, or anywhere in it, something whose place or clip is worked against
// what does not move with it, or which a relocation does not make again.
// A clip (its rectangle is the box's own, and a legacy `clip` rectangle
// too), a scroll container's frame, a sticky box's, a fixed box (its
// containing block is outside), and a transform's frame below the moved
// box (`root` is the moved box, whose own transform moves with it).
static const char *move_blocked(const FBox *b, bool root)
{
    if (!b->placed)
        return NULL;
    if (f_box_scrolls(b))
        return root ? "a scroll container" : "a scroll container inside";
    if (f_box_clips(b, true) || f_box_clips(b, false) || b->style->legacy_clip_set)
        return root ? "a clip" : "a clip inside";
    if (is_sticky(b))
        return "a sticky box inside";
    if (!root && b->out_of_flow && b->style->position == FLOW_POSITION_FIXED)
        return "a fixed box inside";
    if (!root && b->transformed)
        return "a transform inside";
    for (const FLine *ln = b->lines; ln != NULL; ln = ln->next)
        for (const FFrag *fr = ln->frags; fr != NULL; fr = fr->next) {
            if (fr->kind != FF_ATOMIC || fr->item == NULL)
                continue;
            if (f_transforms(fr->style))
                return "a transform inside";
            const char *in = fr->item->content != NULL ? move_blocked(fr->item->content, false) : NULL;
            if (in != NULL)
                return in;
        }
    for (const FBox *c = b->first; c != NULL; c = c->next) {
        const char *in = move_blocked(c, false);
        if (in != NULL)
            return in;
    }
    return NULL;
}

// WHAT A CHANGE OF REACH MOVES (BRIEF_LAYOUT_NEEDS N4, and the scrollbars'
// own slice after it): whether what is painted moved when the page's extent
// or a scroll container's reach was worked again, `was` holding each
// scroller's range and scroll before (two points each). The page's extent
// changing alone moves no pixel of the page: what it moves is the page's
// scrollbars, which are the host's, set from the extent after every layout
// (flow_width, flow_height), and a view scrolled past an extent that shrank
// is the host's to hold, which moves everything. A scroll container's range
// or scroll that changed moves what is in it: its scroll is held within the
// range, and a sticky box is held to the range.
static bool reach_moved_painted(const flow_tree_t *t, const flow_point_t *was)
{
    for (int32_t i = 0; i < t->nscrollers; i++) {
        const flow_frame_t *f = t->scrollers[i];
        if (was == NULL || f->range.x != was[2 * i].x || f->range.y != was[2 * i].y ||
            f->at.x != was[2 * i + 1].x || f->at.y != was[2 * i + 1].y)
            return true;
    }
    return false;
}

static const FMoved *tree_moved_of(void *ctx, const os64_html_node_t *node)
{
    return f_map_get(&((flow_tree_t *)ctx)->moved, node);
}

// A positioned block-level box moved by (dx, dy), in 26.6, since a kept
// restyle wrote its insets (restyle.inc's keep_move): its offset since the
// layout summed on the tree, and what was made of it made again from its
// records, which stay where the layout left them, at that offset plus what
// the moved boxes round it moved (public_box's relocation); its ink reached
// again; every box in it stamped `stamp`, since everything it draws is
// somewhere else. False when
// the room or the records ran out, which leaves part of it moved: the
// caller declines, and the layout that follows makes the tree afresh.
static bool move_box(flow_tree_t *t, const os64_html_node_t *node, int64_t dx, int64_t dy, uint64_t stamp)
{
    const FBox *src = box_record(t, node);
    flow_box_t *box = (flow_box_t *)flow_box_for(t, node);
    if (src == NULL || box == NULL)
        return false;
    FMoved *m = f_map_get(&t->moved, node);
    if (m == NULL) {
        m = f_arena_alloc(&t->restyle, sizeof(*m));
        if (m == NULL || !f_map_put(&t->moved, node, m))
            return false;
        m->dx = m->dy = 0;
        t->nmoved++;
    }
    m->dx += dx;
    m->dy += dy;
    // Its records still say where the layout put it, and its style now says
    // where it is, so a layout that grafts from this tree must place it
    // afresh: changed in the snapshot, its ancestors dirty from the next
    // read. The change log names it only when a script wrote it itself, and
    // not when a class on an ancestor or a sibling moved it.
    if (t->reuse != NULL)
        reuse_mark(t->reuse, node);
    int64_t ox = 0, oy = 0;
    for (const flow_box_t *p = box->parent; p != NULL; p = p->parent) {
        const FMoved *pm = p->positioned && p->node != NULL && flow_box_for(t, p->node) == p
                               ? f_map_get(&t->moved, p->node) : NULL;
        if (pm != NULL) {
            ox += pm->dx;
            oy += pm->dy;
        }
    }
    Build bd = {.t = t, .relocate = true, .relocate_next = box, .ox = ox, .oy = oy};
    flow_box_t *last = NULL;
    public_box(&bd, src, (flow_box_t *)box->parent, &last, kNoClip);
    if (bd.failed)
        return false;
    // What the boxes in it draw past their own boxes is cut where a clip
    // outside it cuts it, and that clip did not move: their ink is reached
    // again from their own. The moved box is stacked, so it hands none up.
    ink_reach(box, t->zoom);
    for (const flow_box_t *b = box; b != NULL; b = box_after_in(box, b))
        drawn_changed(b, true, stamp);
    return true;
}

#include "restyle.inc"

#include "pending.inc"
