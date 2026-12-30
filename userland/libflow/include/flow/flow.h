#ifndef OS64_FLOW_H
#define OS64_FLOW_H

// flow.h — a parsed page in, positioned boxes out. LAYOUT.md is the design
// record; this file is the seam it describes.
//
// Below this line libflow decides ALL the geometry of a page and none of
// its meaning: what a link or a control IS comes from libpage, and libflow
// only asks. Above it a face paints, scrolls and hit-tests. Nothing here
// does I/O, blocks, or opens a font file — fonts and the sizes of pictures
// arrive through the callbacks in flow_env_t, which is what lets the whole
// library run on the host against the fake font backend.
//
// THE DOCUMENT, THE CASCADE AND THE TEXT CONTEXT MUST OUTLIVE
// WHATEVER IS BUILT FROM THEM. A style points into the tree, or into the
// cascade's sheets, for the family names a page wrote, and nothing is
// copied that can be pointed at; every text fragment's run lives on
// `env->text`, and freeing the layout releases each run against it.
// A layout retains its model and pins the document's borrowed strings until
// flow_free; the document itself still belongs to its caller.

#include "garb/timing.h"
#include "html/html.h"
#include "page/page.h"
#include "os64/font_backend.h"
#include "os64/gui.h"
#include "os64/text.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#pragma GCC visibility push(default)

// ── Units ───────────────────────────────────────────────────────────────
//
// A length is DEVICE pixels in 26.6 fixed point — CSS pixels times the
// page's zoom (flow_env_t.zoom), the same thing at 100% — and the text
// engine's own unit, so a font size and a margin computed from it never
// cross a conversion. Every length in the tree, and every box coordinate,
// is in it.
// Layout keeps 26.6 until a box coordinate is written, and rounds there
// once (LAYOUT.md § Rounding).
typedef int32_t flow_unit_t;
#define FLOW_UNITS_PER_PX 64

typedef enum {
    FLOW_LENGTH_AUTO = 0,
    FLOW_LENGTH_PX,         // value in flow_unit_t
    FLOW_LENGTH_PERCENT,    // value in 1/64ths of a percent, resolved at layout
    // A width that shrinks to fit (CSS Sizing 3 § 3.2): no smaller than
    // the content's min-content width, no larger than its max-content, the
    // room between. The Rendering chapter's `dialog` is its producer; an
    // author's `fit-content` is still read as `auto` (GARB.md § Booked).
    FLOW_LENGTH_FIT_CONTENT,
    // `flex-basis: content` (Flexbox 1 § 7.2.3): the item's own content
    // size, whatever width or height it was given — and the sizing
    // keywords a basis is read as that (FLEX.md § Booked). Only a basis
    // is ever this.
    FLOW_LENGTH_CONTENT,
} flow_length_kind_t;

typedef struct {
    flow_length_kind_t kind;
    int32_t value;
    // PERCENT: flow_unit_t added once the percentage is resolved — what a
    // `calc(100% - 2em)` computes to. Zero otherwise.
    flow_unit_t offset;
} flow_length_t;

// Box sides, in CSS's own order.
enum { FLOW_TOP = 0, FLOW_RIGHT = 1, FLOW_BOTTOM = 2, FLOW_LEFT = 3 };

// flow_style_t.current_colours: a side's border colour (1 << side), the
// background colour, the text's fill colour, and the outline's.
#define FLOW_CURRENT_BORDER(side) ((uint8_t)(1u << (side)))
#define FLOW_CURRENT_BACKGROUND ((uint8_t)0x10)
#define FLOW_CURRENT_FILL ((uint8_t)0x20)
#define FLOW_CURRENT_OUTLINE ((uint8_t)0x40)

// ── Colours ─────────────────────────────────────────────────────────────
//
// A COLOUR is 0xTTRRGGBB: sRGB, and in the top byte how TRANSPARENT it is —
// 0 opaque, 255 not there at all. Transparency rather than alpha so that
// every plain 0xRRGGBB a face, an attribute or the Rendering chapter writes
// is the opaque colour it always was; and in the colour itself, not beside
// it, so that whatever copies a colour — inheritance, `currentColor`, a
// border or a decoration in its element's colour — copies how translucent
// it is with it (PILE3.md § The blend).
static inline uint8_t flow_alpha(uint32_t colour)
{
    return (uint8_t)(255 - (colour >> 24));
}

// The user agent's placeholder colour (flow_style_t.placeholder_color):
// Chrome's grey for a text control's placeholder, #757575.
#define FLOW_PLACEHOLDER_GREY 0x757575u

// ── The computed style ──────────────────────────────────────────────────
//
// EVERY FIELD IS ONE CSS PROPERTY'S COMPUTED VALUE, in the property's own
// units and with its own initial value, because the page's own sheets
// (libgarb's cascade) are a second producer of this same struct (LAYOUT.md
// § The ruling). A property arrives here with the first producer that can
// set it, and no field changes its meaning when another producer does.

typedef enum {
    FLOW_DISPLAY_INLINE = 0,        // the initial value
    FLOW_DISPLAY_BLOCK,
    FLOW_DISPLAY_LIST_ITEM,
    FLOW_DISPLAY_INLINE_BLOCK,      // an atomic inline: a form control and the like
    FLOW_DISPLAY_TABLE,
    FLOW_DISPLAY_TABLE_CAPTION,
    FLOW_DISPLAY_TABLE_ROW_GROUP,
    FLOW_DISPLAY_TABLE_HEADER_GROUP,
    FLOW_DISPLAY_TABLE_FOOTER_GROUP,
    FLOW_DISPLAY_TABLE_ROW,
    FLOW_DISPLAY_TABLE_CELL,
    FLOW_DISPLAY_TABLE_COLUMN_GROUP,
    FLOW_DISPLAY_TABLE_COLUMN,
    // A flex container (FLEX.md), and a grid container (GRID.md): a block,
    // or an atom, on the outside.
    FLOW_DISPLAY_FLEX,
    FLOW_DISPLAY_INLINE_FLEX,
    FLOW_DISPLAY_GRID,
    FLOW_DISPLAY_INLINE_GRID,
    // The element makes no box and its children are its parent's: `slot`,
    // and foreign content without a face-provided replaced SVG viewport.
    FLOW_DISPLAY_CONTENTS,
    FLOW_DISPLAY_NONE,
} flow_display_t;

typedef enum { FLOW_GENERIC_SERIF = 0, FLOW_GENERIC_SANS, FLOW_GENERIC_MONO } flow_generic_t;

// A family name as the page wrote it: a slice of an attribute value, NOT
// terminated — a comma follows it in the tree.
typedef struct {
    const char *name;
    uint32_t len;
} flow_family_name_t;

// A family as the page wrote it in its list: a name, or a generic keyword
// (`keyword`), a slice of the sheet or the attribute as the names are.
typedef struct {
    const char *name;
    uint32_t len;
    bool keyword;
} flow_family_written_t;

// The names in order, then the generic a resolver falls back to. A
// resolver that matches no name takes the generic. `written` is the list
// as the page declared it, in its order, generic keywords where they were
// written: what the property computes to (computed.c), which the
// resolver's two halves cannot say. NULL and 0 when nothing declared it.
typedef struct {
    const flow_family_name_t *names;
    uint32_t count;
    flow_generic_t generic;
    const flow_family_written_t *written;
    uint32_t nwritten;
} flow_family_list_t;

// A declared `font-family` value as the list above, by the rule an HTML
// element's declaration follows: the names in order, the first generic
// keyword written, else a generic guessed from the first name. `names` and
// `written` each hold `v->nitems` entries; the list points into them and
// into the value. False, and `out` untouched, for a value with no items.
struct garb_val;
bool flow_family_from_value(const struct garb_val *v, flow_family_name_t *names,
                            flow_family_written_t *written, flow_family_list_t *out);

typedef enum {
    FLOW_LIGATURES_NORMAL, FLOW_LIGATURES_NONE, FLOW_LIGATURES_COMMON, FLOW_LIGATURES_NO_COMMON
} flow_ligatures_t;
typedef struct {
    char tag[4];
    uint32_t value;
} flow_font_feature_t;

typedef enum { FLOW_FONT_NORMAL = 0, FLOW_FONT_ITALIC } flow_font_style_t;

typedef enum {
    FLOW_BORDER_NONE = 0,
    FLOW_BORDER_HIDDEN,
    FLOW_BORDER_SOLID,
    FLOW_BORDER_INSET,
    FLOW_BORDER_OUTSET,
    FLOW_BORDER_GROOVE,
    FLOW_BORDER_RIDGE,
    FLOW_BORDER_DOTTED,
    FLOW_BORDER_DASHED,
    FLOW_BORDER_DOUBLE,
} flow_border_style_t;

typedef enum {
    FLOW_ALIGN_LEFT = 0,        // the initial value (start, in a left-to-right page)
    FLOW_ALIGN_RIGHT,
    FLOW_ALIGN_CENTER,
    FLOW_ALIGN_JUSTIFY,
    // The HTML alignments: text aligned as the plain value says, AND the
    // element's block-level descendants aligned with it — `<center>`
    // centres the table inside it, which `text-align: center` alone does
    // not. Inherited like any text-align, so the most deeply nested
    // aligner wins, which is the chapter's rule.
    FLOW_ALIGN_HTML_LEFT,
    FLOW_ALIGN_HTML_RIGHT,
    FLOW_ALIGN_HTML_CENTER,
    // `justify` on a cell, a row or a div: text justified, descendants
    // aligned LEFT, as the chapter says.
    FLOW_ALIGN_HTML_JUSTIFY,
} flow_text_align_t;

typedef enum {
    FLOW_VALIGN_BASELINE = 0,
    FLOW_VALIGN_SUB,
    FLOW_VALIGN_SUPER,
    FLOW_VALIGN_TOP,
    FLOW_VALIGN_TEXT_TOP,
    FLOW_VALIGN_MIDDLE,
    FLOW_VALIGN_BOTTOM,
    // `align=middle` or `align=center` on a picture: its vertical middle on
    // the parent's baseline, which is not CSS `middle` (that one adds half
    // an x-height).
    FLOW_VALIGN_HTML_MIDDLE,
} flow_vertical_align_t;

typedef enum {
    FLOW_WS_NORMAL = 0,
    FLOW_WS_PRE,
    FLOW_WS_NOWRAP,
    FLOW_WS_PRE_WRAP,
    FLOW_WS_PRE_LINE,               // spaces collapse, line breaks are kept
} flow_white_space_t;

// `line-height` as it inherits (CSS 2.1 § 10.8.1): `normal` is the face's
// own; a number is a factor of each element's own font size and inherits
// as the number; a length or a percentage computes to pixels and inherits
// as those.
typedef enum { FLOW_LINE_NORMAL = 0, FLOW_LINE_NUMBER, FLOW_LINE_PX } flow_line_height_kind_t;
typedef struct {
    flow_line_height_kind_t kind;
    int32_t value;                  // NUMBER: thousandths; PX: flow_unit_t
} flow_line_height_t;

typedef enum {
    FLOW_TRANSFORM_NONE = 0,
    FLOW_TRANSFORM_UPPERCASE,
    FLOW_TRANSFORM_LOWERCASE,
    FLOW_TRANSFORM_CAPITALIZE,
} flow_text_transform_t;

// `word-break` (CSS Text 3 § 5.1) and `overflow-wrap` (§ 5.4).
typedef enum {
    FLOW_WORD_BREAK_NORMAL = 0, FLOW_WORD_BREAK_KEEP_ALL, FLOW_WORD_BREAK_BREAK_ALL,
    FLOW_WORD_BREAK_BREAK_WORD,
} flow_word_break_t;
typedef enum {
    FLOW_OVERFLOW_WRAP_NORMAL = 0, FLOW_OVERFLOW_WRAP_BREAK_WORD, FLOW_OVERFLOW_WRAP_ANYWHERE,
} flow_overflow_wrap_t;

typedef enum {
    FLOW_LIST_DISC = 0,
    FLOW_LIST_CIRCLE,
    FLOW_LIST_SQUARE,
    FLOW_LIST_DECIMAL,
    FLOW_LIST_LOWER_ALPHA,
    FLOW_LIST_UPPER_ALPHA,
    FLOW_LIST_LOWER_ROMAN,
    FLOW_LIST_UPPER_ROMAN,
    FLOW_LIST_DISCLOSURE_CLOSED,
    FLOW_LIST_DISCLOSURE_OPEN,
    FLOW_LIST_NONE,
} flow_list_style_type_t;

typedef enum { FLOW_LIST_OUTSIDE = 0, FLOW_LIST_INSIDE } flow_list_style_position_t;

enum {
    FLOW_DECORATION_UNDERLINE = 1u << 0,
    FLOW_DECORATION_LINE_THROUGH = 1u << 1,
};

typedef enum { FLOW_VISIBLE = 0, FLOW_HIDDEN, FLOW_COLLAPSE } flow_visibility_t;

// `cursor`'s shapes (CSS UI 4 § 5.1.1), in its order.
typedef enum {
    FLOW_CURSOR_AUTO = 0, FLOW_CURSOR_DEFAULT, FLOW_CURSOR_NONE, FLOW_CURSOR_CONTEXT_MENU,
    FLOW_CURSOR_HELP, FLOW_CURSOR_POINTER, FLOW_CURSOR_PROGRESS, FLOW_CURSOR_WAIT,
    FLOW_CURSOR_CELL, FLOW_CURSOR_CROSSHAIR, FLOW_CURSOR_TEXT, FLOW_CURSOR_VERTICAL_TEXT,
    FLOW_CURSOR_ALIAS, FLOW_CURSOR_COPY, FLOW_CURSOR_MOVE, FLOW_CURSOR_NO_DROP,
    FLOW_CURSOR_NOT_ALLOWED, FLOW_CURSOR_GRAB, FLOW_CURSOR_GRABBING, FLOW_CURSOR_E_RESIZE,
    FLOW_CURSOR_N_RESIZE, FLOW_CURSOR_NE_RESIZE, FLOW_CURSOR_NW_RESIZE, FLOW_CURSOR_S_RESIZE,
    FLOW_CURSOR_SE_RESIZE, FLOW_CURSOR_SW_RESIZE, FLOW_CURSOR_W_RESIZE, FLOW_CURSOR_EW_RESIZE,
    FLOW_CURSOR_NS_RESIZE, FLOW_CURSOR_NESW_RESIZE, FLOW_CURSOR_NWSE_RESIZE,
    FLOW_CURSOR_COL_RESIZE, FLOW_CURSOR_ROW_RESIZE, FLOW_CURSOR_ALL_SCROLL, FLOW_CURSOR_ZOOM_IN,
    FLOW_CURSOR_ZOOM_OUT,
} flow_cursor_t;

// `text-overflow`, its one-value form (CSS Overflow 4 § 4.1).
typedef enum { FLOW_TEXT_OVERFLOW_CLIP = 0, FLOW_TEXT_OVERFLOW_ELLIPSIS } flow_text_overflow_t;

// `object-fit` (CSS Images 3 § 4.5).
typedef enum {
    FLOW_OBJECT_FILL = 0, FLOW_OBJECT_CONTAIN, FLOW_OBJECT_COVER, FLOW_OBJECT_NONE,
    FLOW_OBJECT_SCALE_DOWN,
} flow_object_fit_t;

// `user-select` (CSS UI 4 § 6.1).
typedef enum {
    FLOW_USER_SELECT_AUTO = 0, FLOW_USER_SELECT_TEXT, FLOW_USER_SELECT_NONE,
    FLOW_USER_SELECT_CONTAIN, FLOW_USER_SELECT_ALL,
} flow_user_select_t;

// `appearance` (CSS UI 4 § 7.2): none, auto, then the compatibility
// keywords, each kept as written and drawn as auto.
typedef enum {
    FLOW_APPEARANCE_NONE = 0, FLOW_APPEARANCE_AUTO, FLOW_APPEARANCE_SEARCHFIELD,
    FLOW_APPEARANCE_TEXTAREA, FLOW_APPEARANCE_CHECKBOX, FLOW_APPEARANCE_RADIO,
    FLOW_APPEARANCE_MENULIST, FLOW_APPEARANCE_LISTBOX, FLOW_APPEARANCE_METER,
    FLOW_APPEARANCE_PROGRESS_BAR, FLOW_APPEARANCE_BUTTON, FLOW_APPEARANCE_TEXTFIELD,
    FLOW_APPEARANCE_MENULIST_BUTTON,
} flow_appearance_t;

// Who draws a text field's box (FORMS_PAINT.md § 6), decided once its
// style is: nobody here (FLOW_FIELD_NONE: not a text field this applies
// to, and the face's widget draws its whole look), the native well
// (FLOW_FIELD_WELL: the painter draws it in place of the box the style
// declares, with that style's background and border colour and its shadows
// and backdrop filter, but its own 1px edge and 2px corners), or the CSS
// box (FLOW_FIELD_BOX: frame() draws it, as any box's). In both of the
// last two the widget paints its content alone.
typedef enum { FLOW_FIELD_NONE = 0, FLOW_FIELD_WELL, FLOW_FIELD_BOX } flow_field_t;

typedef enum { FLOW_SEPARATE = 0, FLOW_COLLAPSE_BORDERS } flow_border_collapse_t;
typedef enum { FLOW_CAPTION_TOP = 0, FLOW_CAPTION_BOTTOM } flow_caption_side_t;
typedef enum { FLOW_TABLE_AUTO = 0, FLOW_TABLE_FIXED } flow_table_layout_t;
typedef enum { FLOW_FLOAT_NONE = 0, FLOW_FLOAT_LEFT, FLOW_FLOAT_RIGHT } flow_float_t;
typedef enum { FLOW_CONTENT_BOX = 0, FLOW_BORDER_BOX } flow_box_sizing_t;
typedef enum { FLOW_REPEAT = 0, FLOW_REPEAT_X, FLOW_REPEAT_Y, FLOW_NO_REPEAT } flow_repeat_t;
// What a background picture is placed against (Backgrounds 3 § 3.5). Kept
// to be read back; every layer is drawn as SCROLL (DEBTS.md).
typedef enum { FLOW_ATTACH_SCROLL = 0, FLOW_ATTACH_FIXED, FLOW_ATTACH_LOCAL } flow_attachment_t;
typedef enum { FLOW_FIT_LENGTHS = 0, FLOW_FIT_COVER, FLOW_FIT_CONTAIN } flow_bg_fit_t;
// A box a layer is placed in or cut to; NO_CLIP is a mask's clip that cuts
// to nothing (Masking 1 § 7.5), never a background's.
typedef enum {
    FLOW_EDGE_BORDER = 0, FLOW_EDGE_PADDING, FLOW_EDGE_CONTENT, FLOW_EDGE_TEXT, FLOW_EDGE_NO_CLIP
} flow_edge_t;
typedef enum {
    FLOW_OVERFLOW_VISIBLE = 0,
    FLOW_OVERFLOW_HIDDEN,
    FLOW_OVERFLOW_CLIP,
    FLOW_OVERFLOW_SCROLL,
    FLOW_OVERFLOW_AUTO,
} flow_overflow_t;
typedef enum { FLOW_CLEAR_NONE = 0, FLOW_CLEAR_LEFT, FLOW_CLEAR_RIGHT, FLOW_CLEAR_BOTH } flow_clear_t;
// Flexbox 1 § 5 (FLEX.md): the main axis, and whether items wrap.
typedef enum {
    FLOW_FLEX_ROW = 0,
    FLOW_FLEX_ROW_REVERSE,
    FLOW_FLEX_COLUMN,
    FLOW_FLEX_COLUMN_REVERSE,
} flow_flex_direction_t;
typedef enum { FLOW_FLEX_NOWRAP = 0, FLOW_FLEX_WRAP, FLOW_FLEX_WRAP_REVERSE } flow_flex_wrap_t;
// Box Alignment 3's values, as `justify-content`, `align-items`,
// `align-self` and `align-content` compute them; each property takes the
// ones its grammar allows. NORMAL is every one's initial value but
// `align-self`'s, which is AUTO: its container's `align-items`.
typedef enum {
    FLOW_PLACE_NORMAL = 0,
    FLOW_PLACE_AUTO,
    FLOW_PLACE_STRETCH,
    FLOW_PLACE_FLEX_START,
    FLOW_PLACE_FLEX_END,
    FLOW_PLACE_CENTER,
    FLOW_PLACE_BASELINE,
    FLOW_PLACE_START,
    FLOW_PLACE_END,
    FLOW_PLACE_SELF_START,
    FLOW_PLACE_SELF_END,
    FLOW_PLACE_LEFT,
    FLOW_PLACE_RIGHT,
    FLOW_PLACE_SPACE_BETWEEN,
    FLOW_PLACE_SPACE_AROUND,
    FLOW_PLACE_SPACE_EVENLY,
} flow_place_t;
// The legacy box's (Compatibility § 3.4.4; flow_style_t.legacy_box), each
// as its property's keywords are listed, the initial value first but for
// `-webkit-box-align`, whose initial value is STRETCH.
typedef enum {
    FLOW_BOX_HORIZONTAL = 0,
    FLOW_BOX_VERTICAL,
    FLOW_BOX_INLINE_AXIS,
    FLOW_BOX_BLOCK_AXIS,
} flow_box_orient_t;
typedef enum { FLOW_BOX_PACK_START = 0, FLOW_BOX_PACK_END, FLOW_BOX_PACK_CENTER, FLOW_BOX_PACK_JUSTIFY } flow_box_pack_t;
typedef enum {
    FLOW_BOX_ALIGN_START = 0,
    FLOW_BOX_ALIGN_END,
    FLOW_BOX_ALIGN_CENTER,
    FLOW_BOX_ALIGN_BASELINE,
    FLOW_BOX_ALIGN_STRETCH,
} flow_box_align_t;
// Grid 2 § 7.2 (GRID.md): a track's sizing function at one end — a length
// or percentage (FIXED, in `len`), a flexible share (FR, `fr` in
// thousandths), or a keyword — and a track: its minimum and maximum, and
// `fit`, for fit-content(len), whose maximum is then `len` held to the
// content's max-content.
typedef enum {
    FLOW_TRACK_FIXED = 0,
    FLOW_TRACK_FR,
    FLOW_TRACK_AUTO,
    FLOW_TRACK_MIN_CONTENT,
    FLOW_TRACK_MAX_CONTENT,
} flow_track_kind_t;
typedef struct {
    flow_track_kind_t kind;
    flow_length_t len;
    int32_t fr;
} flow_breadth_t;
typedef struct {
    flow_breadth_t min, max;
    bool fit;
} flow_track_t;
// A track list, repeat(n) written out, and where its auto-repeated block is
// — `repeat_n` tracks from `repeat_at`, repeated as often as they fit, or
// none when `repeat_n` is 0; `repeat_fit` for auto-fit, which drops the
// repeated tracks no item is placed in. No tracks at all is `none` in a
// template and `auto` in grid-auto-rows and -columns.
typedef struct {
    const flow_track_t *tracks;
    int32_t n, repeat_at, repeat_n;
    bool repeat_fit;
} flow_tracks_t;
// A grid item's line on one axis (§ 8.3): auto, a line number (negative
// from the explicit grid's end), a span of tracks, or an area's name.
typedef enum {
    FLOW_GRID_LINE_AUTO = 0,
    FLOW_GRID_LINE_NUMBER,
    FLOW_GRID_LINE_SPAN,
    FLOW_GRID_LINE_NAME,
} flow_grid_line_kind_t;
typedef struct {
    flow_grid_line_kind_t kind;
    int32_t n;                      // NUMBER, SPAN
    const char *name;               // NAME: not terminated
    uint32_t name_len;
} flow_grid_line_t;
// A named area of grid-template-areas: its rows and columns, from 0 and
// the end not included.
typedef struct {
    const char *name;
    uint32_t name_len;
    int32_t row0, row1, col0, col1;
} flow_grid_area_t;
// A gradient (Images 3 § 3, Images 4 § 3.3 for a conic one), as a page
// wrote it: what it needs to be drawn on a box is the box's size, which a
// face has and the style has not.
typedef enum { FLOW_GRADIENT_LINEAR = 0, FLOW_GRADIENT_RADIAL, FLOW_GRADIENT_CONIC } flow_gradient_kind_t;
// How big a radial gradient's ending shape is: to a side or a corner of
// its box, the nearest or the farthest, or a SIZE written out (`radii`).
typedef enum {
    FLOW_EXTENT_FARTHEST_CORNER = 0,
    FLOW_EXTENT_CLOSEST_SIDE,
    FLOW_EXTENT_FARTHEST_SIDE,
    FLOW_EXTENT_CLOSEST_CORNER,
    FLOW_EXTENT_SIZE,
} flow_extent_t;

// A colour stop at a position along the gradient line (PX, or PERCENT of
// the line; round a conic gradient, PX is degrees and PERCENT is of the
// whole turn), AUTO where the page left it out; or a HINT, where between its
// two neighbours their colours meet half and half, its colour unused.
// `current`: the page wrote currentColor, which is the colour of the box
// the gradient is drawn on — not of the element that wrote it, since a
// child takes the gradient by `inherit` with its own colour (CSS Color 4
// § 4.4). `colour` is then the writer's, for a reader with no box.
typedef struct {
    uint32_t colour;
    flow_length_t at;
    bool hint;
    bool current;
} flow_gradient_stop_t;

typedef struct {
    flow_gradient_kind_t kind;
    bool repeating;
    // LINEAR: the line's angle in thousandths of a degree, clockwise from
    // up (180000 is the initial, down) — or, when `to_x` or `to_y` is not
    // 0, toward that side or corner: -1 left or top, 1 right or bottom,
    // which only the box's shape turns into an angle. CONIC: where its
    // turn starts, in the same thousandths, about `centre`.
    int32_t angle;
    int8_t to_x, to_y;
    // RADIAL: a circle or an ellipse, how big — an extent, or `radii` (a
    // circle's in radii[0]; PX, or for an ellipse PERCENT of its box too)
    // — and its centre, x then y (PX or PERCENT of the box), which a CONIC
    // one has too.
    bool circle;
    flow_extent_t extent;
    flow_length_t radii[2];
    flow_length_t centre[2];
    const flow_gradient_stop_t *stops;
    int32_t nstops;
} flow_gradient_t;

// A shadow (Backgrounds 3 § 7; Text Decoration 3 § 4): its offsets, its
// blur radius (not negative) and its spread in whole pixels, its colour,
// and whether it falls inside a box rather than outside it. A text's has
// no spread and is never inset. `current` as a gradient stop's: the colour
// of the box it is drawn for, since text shadows are inherited.
typedef struct {
    int32_t x, y, blur, spread;
    uint32_t colour;
    bool inset;
    bool current;
} flow_shadow_t;

// One function of a `filter` or `backdrop-filter` list (Filter Effects 1
// § 13; FILTER.md), applied in the list's order. A list holding a URL, an
// SVG filter reference, draws unfiltered (FILTER.md § 2), and is still a
// value other than none.
typedef enum {
    FLOW_FILTER_URL,
    FLOW_FILTER_BLUR,           // a Gaussian whose standard deviation is `amount` px
    // From here to SATURATE, `amount` is the number, a percentage over 100;
    // GRAYSCALE to SEPIA hold it at most 1.
    FLOW_FILTER_BRIGHTNESS,
    FLOW_FILTER_CONTRAST,
    FLOW_FILTER_GRAYSCALE,
    FLOW_FILTER_INVERT,
    FLOW_FILTER_OPACITY,
    FLOW_FILTER_SEPIA,
    FLOW_FILTER_SATURATE,
    FLOW_FILTER_HUE_ROTATE,     // `amount` in degrees
    FLOW_FILTER_DROP_SHADOW,    // `shadow`: its offsets, its blur, its colour
} flow_filter_fn_t;

typedef struct {
    flow_filter_fn_t fn;
    // As computed, an omitted argument's default in its place: 0 for blur
    // and hue-rotate, 1 for the others.
    double amount;
    // DROP_SHADOW's offsets and colour, read as a box shadow's are (no
    // spread, never inset). Its blur and BLUR's are standard deviations
    // (Filter Effects 1 § 13), kept as the box-shadow blur that is twice
    // one, to the nearest pixel, so the painter blurs each as it blurs a
    // box shadow (flow_shadow_blur_reach).
    flow_shadow_t shadow;
    // URL's reference as written, kept where libgarb keeps the value, as a
    // background image's URL is.
    const char *url;
    size_t url_len;
} flow_filter_t;

// A blend mode (Compositing and Blending 1 § 5, 2 for the plus- modes;
// MIX_BLEND.md), in libgarb's spelling's order.
typedef enum {
    FLOW_BLEND_NORMAL = 0,
    FLOW_BLEND_MULTIPLY, FLOW_BLEND_SCREEN, FLOW_BLEND_OVERLAY, FLOW_BLEND_DARKEN,
    FLOW_BLEND_LIGHTEN, FLOW_BLEND_COLOR_DODGE, FLOW_BLEND_COLOR_BURN, FLOW_BLEND_HARD_LIGHT,
    FLOW_BLEND_SOFT_LIGHT, FLOW_BLEND_DIFFERENCE, FLOW_BLEND_EXCLUSION,
    FLOW_BLEND_HUE, FLOW_BLEND_SATURATION, FLOW_BLEND_COLOR, FLOW_BLEND_LUMINOSITY,
    FLOW_BLEND_PLUS_LIGHTER, FLOW_BLEND_PLUS_DARKER,
} flow_blend_t;

// The largest standard deviation a filter's blur is drawn with, in px: a
// larger one is drawn at this one (FILTER.md § 6), and its reach
// (flow_filter_reach) is this one's.
#define FLOW_FILTER_BLUR_MAX 100

// The most farther than its reach that one blur reads round a pixel, in
// px: the painter makes a large blur on a reduced copy (yonder's filter.c
// § A large blur), whose squares reach past three boxes' 3 (blur / 2). A
// filtered group's inside is culled against a view grown by this for each
// blur in its list beside the reach, so a part painted alone is handed
// every box the whole view's painting reads. tools/test_yonder_filter_host.c
// holds the painter's reads under it at every radius.
#define FLOW_FILTER_READS_MORE 24

// One function of a transform (CSS Transforms 1 § 9, 2 § 12). What drawing
// reads: a translation by `x` and `y` — PX, or PERCENT of the border box,
// which waits for the box — then `m`, a 4x4 matrix in column-major order
// (CSS's matrix3d() order) whose lengths are in 26.6, as a box's are. And
// what interpolation reads (PILE3.md § Animations): its PRIMITIVE — the
// function the spellings that pair with each other share (Transforms 1
// § 7.2, 2 § 12.3) — and its arguments as computed, `m` made from them; a
// rotation's angle keeps its whole turns, which its matrix cannot.
typedef enum {
    FLOW_FN_TRANSLATE,      // x, y; a[2] the z in 26.6
    FLOW_FN_SCALE,          // a[0], a[1], a[2]
    FLOW_FN_ROTATE,         // about the axis a[0..2], by the angle a[3]
    FLOW_FN_SKEW,           // skew(): the angles a[0] and a[1]
    FLOW_FN_SKEW_X,         // the angle a[0]
    FLOW_FN_SKEW_Y,         // the angle a[0]
    FLOW_FN_PERSPECTIVE,    // a[0] in 26.6, 0 for none
    FLOW_FN_MATRIX,         // `m` alone: matrix() and matrix3d()
    // Two lists' tails mixed as matrices (Transforms 1 § 9): `blend`. Its
    // lengths wait for the box as a translation's do, so the mix is made
    // where the matrix is (f_transform_matrix).
    FLOW_FN_BLEND,
} flow_fn_t;

// An angle's unit, kept as written: its matrix is worked in it, so a whole
// number of quarter turns in any unit is exact (motion.c's quarters).
typedef enum { FLOW_ANGLE_DEG = 0, FLOW_ANGLE_GRAD, FLOW_ANGLE_RAD, FLOW_ANGLE_TURN } flow_angle_unit_t;

typedef struct flow_transform flow_transform_t;

// FLOW_FN_BLEND's: each list's tail, and how far from one to the other;
// and how deeply blends nest in the tails, itself included — a tail may
// hold the blend an animation underneath made, its value an implicit
// keyframe of this one's mix.
typedef struct {
    const flow_transform_t *from, *to;
    int32_t nfrom, nto;
    double t;
    int32_t depth;
} flow_transform_blend_t;

struct flow_transform {
    flow_fn_t fn;
    // Spelled in 3D (translate3d, translateZ, scale3d, scaleZ, rotateX,
    // rotateY, rotate3d): a pair with one of these mixes as the 3D
    // primitive, and stays 3D.
    bool three_d;
    double a[4];
    flow_angle_unit_t unit;         // ROTATE's and the skews' angles
    const flow_transform_blend_t *blend;
    flow_length_t x, y;
    double m[16];
};

// ── Animations (CSS Animations 1, Easing 1; PILE3.md § Animations) ──────

// The easings, the directions and the fill modes are libgarb's
// (garb/timing.h), where the timing arithmetic both libflow and libdom
// use lives.

// A name as the page wrote it, its bytes not terminated; `text` NULL for
// `none`.
typedef struct {
    const char *text;
    uint32_t len;
} flow_name_t;

// Each `animation-*` longhand's list as computed: names, durations and
// delays in milliseconds (a duration of `auto` is 0), easings, iteration
// counts (INFINITY for `infinite`), and the directions, fill modes and
// play states (true for paused). A list of none is the property's initial
// value, one item long.
typedef struct {
    const flow_name_t *name;
    const double *duration, *delay;
    const garb_easing_t *easing;
    const double *iterations;
    const garb_direction_t *direction;
    const garb_fill_t *fill;
    const bool *paused;
    int32_t nname, nduration, ndelay, neasing, niterations, ndirection, nfill, npaused;
} flow_animations_t;

// Each `transition-*` longhand's list as computed (TRANSITIONS.md): what
// each transition names (`text` NULL for `none`, which is only ever the
// list's one item; `all` and a name libgarb reads in its lowercase
// spelling, any other name as written), durations and delays in
// milliseconds, easings, and whether a discrete property transitions
// (`allow-discrete`). A list whose count is 0 stands for the property's
// initial value, one item long. `runs`: some item's name is not `none`
// (`all`, a known name or an unknown one: it may say yes for a list whose
// names name nothing) and its combined duration (`max(duration, 0) +
// delay`) is above 0, each list repeated to `transition-property`'s
// length. A style without it starts no transition: at a style change an
// element whose new style lacks it and that has no live transition record
// is compared no further, while one with a live record is visited whatever
// its new style says, since that record may be cancelled (TRANSITIONS.md
// § 3, § 5).
typedef struct {
    const flow_name_t *property;
    const double *duration, *delay;
    const garb_easing_t *easing;
    const bool *allow_discrete;
    int32_t nproperty, nduration, ndelay, neasing, nbehavior;
    bool runs;
} flow_transitions_t;

// One animation, the `i`th `animation-name` names: each list repeated to
// that list's length or cut to it (Values 4's coordinated lists).
typedef struct {
    flow_name_t name;
    double duration_ms, delay_ms;
    garb_easing_t easing;
    double iterations;
    garb_direction_t direction;
    garb_fill_t fill;
    bool paused;
} flow_animation_t;


// What `will-change` names that yonder gives an effect (Will Change 1 § 2):
// a value other than the initial one of these makes a stacking context —
// and a transform's, the containing block of absolute and fixed boxes.
#define FLOW_WILL_TRANSFORM ((uint8_t)0x01)
#define FLOW_WILL_OPACITY ((uint8_t)0x02)

// CSS Position 3 § 2 (POSITION.md).
typedef enum {
    FLOW_POSITION_STATIC = 0,
    FLOW_POSITION_RELATIVE,
    FLOW_POSITION_ABSOLUTE,
    FLOW_POSITION_FIXED,
    FLOW_POSITION_STICKY,
} flow_position_t;

// One layer of a box's background (CSS Backgrounds 3 § 3).
typedef struct {
    // A picture from the page's own sheets: its url() as written, not
    // terminated, and the index in the cascade's input of the sheet it was
    // written in (-1 for a `style` attribute), which the face resolves it
    // against and fetches — or a gradient in its place; both NULL for
    // none. A `background` ATTRIBUTE's picture is libpage's list, and a
    // sheet's picture or gradient outranks it.
    const char *image;
    uint32_t image_len;
    int32_t sheet;
    const flow_gradient_t *gradient;
    flow_repeat_t repeat;
    // From the origin box's top-left corner: PX, or PERCENT of the room
    // the picture leaves (a picture at 100% sits against the far edge).
    flow_length_t position[2];
    // How big a copy of the picture is drawn (§ 3.9): the LENGTHS, each
    // AUTO, PX or PERCENT of the origin box — or scaled, keeping its shape,
    // to COVER the origin box or to fit inside it.
    flow_bg_fit_t fit;
    flow_length_t size[2];
    // The box the picture is placed in, and the box it is cut to (§ 3.7,
    // § 3.8). TEXT cuts to the glyphs. The bottom layer's clip cuts the
    // colour too.
    flow_edge_t origin;
    flow_edge_t clip;
} flow_layer_t;

typedef struct {
    const char *url;
    uint32_t len;
    int32_t sheet;
    const flow_gradient_t *gradient;
} flow_bg_image_t;

typedef struct {
    flow_bg_fit_t fit;
    flow_length_t size[2];
} flow_bg_size_t;

// Each background property's list (§ 3.1). The images say how many layers
// there are; a shorter list is repeated to fill them, a longer one cut. A
// mask's lists have no attachment (NULL, 0).
typedef struct {
    const flow_bg_image_t *image;
    const flow_repeat_t *repeat;
    const flow_length_t *x, *y;
    const flow_bg_size_t *size;
    const flow_edge_t *origin, *clip;
    const flow_attachment_t *attachment;
    int32_t nimage, nrepeat, nx, ny, nsize, norigin, nclip, nattachment;
} flow_backgrounds_t;

// How a mask layer is laid onto the layers below it (Masking 1 § 7.8):
// source-over, source-out, source-in and xor.
typedef enum {
    FLOW_COMPOSITE_ADD = 0, FLOW_COMPOSITE_SUBTRACT, FLOW_COMPOSITE_INTERSECT,
    FLOW_COMPOSITE_EXCLUDE
} flow_composite_t;
// What of a mask layer's image is its coverage (§ 7.2): its alpha, or its
// luminance times its alpha. MATCH_SOURCE is alpha for every image libflow
// keeps — a gradient's or a picture's, never an SVG <mask>'s.
typedef enum { FLOW_MASK_ALPHA = 0, FLOW_MASK_LUMINANCE, FLOW_MASK_MATCH_SOURCE } flow_mask_mode_t;

// Each mask property's list (§ 7): the layers placed as a background's
// are, and how each combines and is read. The images say how many layers
// there are, as a background's do.
typedef struct {
    flow_backgrounds_t layers;
    const flow_composite_t *composite;
    const flow_mask_mode_t *mode;
    int32_t ncomposite, nmode;
} flow_masks_t;

// One mask layer (flow_mask_layer).
typedef struct {
    flow_layer_t layer;
    flow_composite_t composite;
    flow_mask_mode_t mode;
} flow_mask_layer_t;

typedef struct {
    flow_display_t display;

    flow_family_list_t family;
    double font_weight;             // CSS weight, 1..1000
    double web_weight;              // sampled endpoint for web faces
    const garb_variation_t *variations;
    uint32_t nvariations;
    flow_font_style_t font_style;
    flow_ligatures_t ligatures;
    uint32_t nfeatures;
    const flow_font_feature_t *features; // font-feature-settings, in declaration order
    flow_unit_t font_size;

    uint32_t color;                 // a colour (above)
    // The colour a glyph is FILLED with (Compatibility § 3.4.6.1,
    // `-webkit-text-fill-color`), a list marker's symbol as much as its
    // text's: `color` unless the page says otherwise, which a gradient
    // headline does to let its background show through. Decorations,
    // shadows' currentColor and everything else still take `color`.
    uint32_t fill;
    // The colour a text control's placeholder is drawn in (its ::placeholder,
    // FORMS_PAINT.md): the user agent's grey unless a rule for it says
    // otherwise. Only an <input> or a <textarea> has one; it is the initial
    // value on every other box, and is not inherited.
    uint32_t placeholder_color;
    bool has_background;            // false = transparent
    uint32_t background;            // a colour
    // An author declaration, a sheet's or the style attribute's, gives the
    // element's background colour or image, a border's style, width or
    // colour, or a corner's radius a value of its own (a `revert` hands it
    // back, and does not count): the page drew its box, which is what
    // keeps a `<button>` from being the face's own button
    // (STYLED_BUTTONS.md § 2). Not inherited.
    bool author_box;
    // `appearance` (flow_appearance_t), not inherited; auto on a form
    // control by the chapter's sheet. What it changes is drawn by `field`.
    uint8_t appearance;
    // Who draws a text field's box (flow_field_t), from the element, its
    // appearance and author_box. Not a property; not inherited.
    uint8_t field;
    // Which of `background`, `border_color` and `fill` the page wrote as
    // currentColor (FLOW_CURRENT_*): resolved against this element's colour
    // above, and kept so that a child taking them by `inherit` — or, for
    // the inherited fill, by inheriting — resolves them against its own
    // (CSS Color 4 § 4.4).
    uint8_t current_colours;
    // The layers over the colour, as CSS computes them: a list per
    // property, each at least one long. flow_background_layer puts a layer
    // together. The style's, and they live as it does.
    flow_backgrounds_t backgrounds;

    flow_length_t margin[4];        // PX, PERCENT or AUTO
    flow_length_t padding[4];       // PX or PERCENT
    // CSS computes a border's width to 0 when its style is none or hidden,
    // so a width here is a width that will be drawn.
    flow_unit_t border_width[4];
    flow_border_style_t border_style[4];
    uint32_t border_color[4];       // colours; `currentColor` resolved (current_colours)
    // Each corner's radii (Backgrounds 3 § 5.1), top-left, top-right,
    // bottom-right, bottom-left, each horizontal then vertical: PX, or
    // PERCENT of the border box's width and height. flow_box_radii is what
    // they come to on a box.
    flow_length_t radius[4][2];
    // The shadows a box casts and its text casts, the first painted on top;
    // NULL and 0 for none. `text_shadows` is inherited. The arrays are the
    // styles', and live as long as they do.
    const flow_shadow_t *box_shadows, *text_shadows;
    int32_t nbox_shadows, ntext_shadows;
    // `filter` and `backdrop-filter` (FILTER.md): each a list, NULL and 0
    // for none, the style's and living as long as it does. Either other
    // than none makes a box a stacking context and the containing block of
    // its absolute and fixed descendants, as a transform does; a `filter`
    // makes it a group (flow_visit_groups), its bounds grown by what the
    // filter spreads (flow_filter_reach) — an inline-block's or an inline
    // picture's too, its atom stacked whole. A plain inline's is neither
    // drawn nor makes anything, as its opacity is painted opaque (FILTER.md
    // § 10).
    const flow_filter_t *filter, *backdrop_filter;
    int32_t nfilter, nbackdrop_filter;
    // `mix-blend-mode` and `isolation: isolate` (MIX_BLEND.md): a mode
    // other than normal makes a box a stacking context and a group laid
    // onto what is under it by that mode; `isolate` makes a stacking
    // context — an atom's (an inline-block, an inline picture) as a
    // block's, the atom whole. Neither does anything on a plain inline, as
    // its opacity does not. Neither inherited.
    flow_blend_t mix_blend;
    bool isolate;
    // The mask (Masking 1 § 7; MASKS.md): a list per property, as the
    // backgrounds' are, each at least one long. A layer with an image makes
    // a box a stacking context and a group whose bounds are cut to its
    // border box unless a layer is cut to no box (flow_masked) — an
    // atom's as a block's, the atom whole; a plain inline's does nothing,
    // as its opacity is painted opaque. Not inherited.
    flow_masks_t masks;
    // How a picture fills its content box (CSS Images 3 § 4.5, § 4.6):
    // stretched to it, scaled to fit inside or to cover it, at its own
    // size, or the smaller of those two, placed by `object_position` — x
    // then y, PX or PERCENT of the room the picture leaves — and cut to
    // the box. Neither inherited.
    flow_object_fit_t object_fit;
    flow_length_t object_position[2];
    // A picture scaled is drawn with its pixels kept square and hard
    // (`image-rendering: pixelated`, `crisp-edges` and their older
    // spellings), not smoothed. Inherited.
    bool pixelated;
    flow_length_t width, height;    // AUTO, PX or PERCENT
    // The limits: PX or PERCENT, AUTO for none (`min-*: auto` is none too,
    // outside flex and grid). A percentage on a height limit, as a
    // percentage height, is of the containing block's height where that
    // is definite, and binds nothing where it is not (CSS 2.1 § 10.7).
    flow_length_t min_width, max_width, min_height, max_height;
    // Whether width, height and their limits measure the content box or
    // the border box (CSS Sizing 3 § 4.1).
    flow_box_sizing_t box_sizing;
    // `aspect-ratio` (CSS Sizing 4 § 4.1), not inherited: the ratio a box
    // keeps between its width and its height when one of them is left to
    // it, width over height, or 0 for none (`auto`, or a ratio of 0 or of
    // nothing). `aspect_natural` says `auto` was written beside it: a
    // replaced box with a ratio of its own keeps that instead, and the
    // ratio is the content box's; without it the ratio is the box
    // box-sizing names.
    double aspect_ratio;
    bool aspect_natural;
    // Computed as CSS Overflow 3 § 3 says: a visible or clip axis beside
    // one that scrolls or hides becomes auto or hidden.
    flow_overflow_t overflow_x, overflow_y;
    // What a line its content overflows ends in (CSS Overflow 4 § 4.1),
    // on a block whose overflow is not visible: cut (clip), or an
    // ellipsis (flow_box_t.ellipsis). Not inherited.
    flow_text_overflow_t text_overflow;

    flow_text_align_t text_align;
    flow_vertical_align_t vertical_align;
    flow_white_space_t white_space;
    flow_line_height_t line_height;
    flow_length_t text_indent;      // PX or PERCENT: the first line's; AUTO reads as 0
    flow_text_transform_t text_transform;
    // Where a line may break inside a word, both inherited (CSS Text 3 §
    // 5.1, § 5.4): `break-all` between any two characters; `anywhere`, and
    // `word-break: break-word`, only where the word would otherwise
    // overflow its line, those breaks counting toward its min-content
    // width; `overflow-wrap: break-word` the same, not counting them.
    // `keep-all` is `normal`: libflow breaks a line only at white space.
    flow_word_break_t word_break;
    flow_overflow_wrap_t overflow_wrap;
    // `letter-spacing` (CSS Text 3 § 7.2), inherited: added after every
    // character of a run of text but its last, so none trails a line; 0
    // is `normal`. Negative narrows, never past a character's own start.
    flow_unit_t letter_spacing;
    // This element's own decorations. CSS draws an ancestor's across its
    // descendants too, each in the colour of the element that drew it,
    // which is a fact libflow derives and not a property of the descendant.
    uint8_t text_decoration;
    flow_visibility_t visibility;

    flow_list_style_type_t list_style_type;
    flow_list_style_position_t list_style_position;

    flow_unit_t border_spacing[2];  // horizontal, vertical
    flow_border_collapse_t border_collapse;
    flow_caption_side_t caption_side;
    // CSS 2.1 § 17.5.2: fixed sizes a table's columns from its width and
    // its first row alone, never from what the cells hold (layout.c,
    // columns_fixed); a table whose width is auto lays out automatically.
    flow_table_layout_t table_layout;

    // FLOATS.md: the side a box floats to, and the floats it clears.
    flow_float_t float_side;
    flow_clear_t clear;
    // `display: flow-root`: laid out as the block it is, and a block
    // formatting context's root (CSS Display 3 § 2.3), which holds its
    // floats and stands beside other floats rather than under them. A bit
    // beside `display` rather than a value of its own, so every rule that
    // reads a block reads it as one.
    bool flow_root;

    // Positioning (POSITION.md). The insets in CSS's side order: AUTO, PX,
    // or PERCENT of the containing block.
    flow_position_t position;
    flow_length_t inset[4];
    // CSS2 clip rect, border-box coordinates in top/right/bottom/left order.
    bool legacy_clip_set;
    flow_length_t legacy_clip[4];
    // `z-index`: an integer when `has_z_index`, else `auto`, the initial.
    bool has_z_index;
    int32_t z_index;
    // In thousandths: 1000 is opaque, the initial value. 0 is not painted,
    // and neither is anything inside it. What is between makes a stacking
    // context that a face composites WHOLE at this opacity — one GROUP,
    // not each thing in it (flow_visit_groups); an atom (an inline-block,
    // an inline picture) is one group, the atom whole. A plain inline box,
    // pieces on lines, is painted opaque (PILE3.md § Booked).
    uint16_t opacity;
    // Transforms (PILE3.md § Transforms): the `transform` list, NULL and 0
    // for none, and the individual `translate`, `rotate` and `scale`, each
    // one function or NULL for none — all the style's, and living as long
    // as it does. They are multiplied in that order, the individual three
    // before the list, about `transform_origin`: x and y PX or PERCENT of
    // the border box, then z.
    const flow_transform_t *transform, *translate, *rotate, *scale;
    int32_t ntransform;
    flow_length_t transform_origin[2];
    flow_unit_t transform_origin_z;
    // Animations (PILE3.md § Animations): the `animation-*` lists, the
    // style's and living as long as it does, and `will-change`'s
    // FLOW_WILL_* bits.
    flow_animations_t animations;
    // Transitions (TRANSITIONS.md): the `transition-*` lists, the style's
    // and living as long as it does.
    flow_transitions_t transitions;
    uint8_t will_change;
    // Not a property: of FLOW_WILL_*, what an animation that is current or
    // in effect animates (Web Animations 1 § 5.6) — which acts as if
    // `will-change` named it, and makes the box a group for as long.
    uint8_t animating;
    // `pointer-events: none` (CSS UI 4 § 6.2), inherited: flow_hit passes
    // through the box to whatever is under it, though a descendant that
    // sets `auto` is still hit. Zero is `auto`, the initial value.
    bool pointer_events_none;
    // `cursor` (CSS UI 4 § 5.1.1), inherited: the shape a pointer over the
    // box takes, the keyword after whatever pictures the page named first.
    // Kept for the face; nothing draws a shape (YONDER_HONEY_DO.md § 7).
    flow_cursor_t cursor;
    // `outline` (CSS UI 4 § 3): drawn outside the border edge, past it by
    // `outline_offset`, `outline_width` wide, last in its stacking context,
    // over everything painted in it (flow_visitor_t.outline), and taking no
    // room (flow_outline_rect). The width is the computed one (CSS UI 4 §
    // 3.2), kept whatever the style, so `inherit` passes it on; a style of
    // none draws nothing, the width ignored (§ 3.3). `auto` keeps the style
    // solid and sets `outline_auto`, which a painter draws as its focus
    // ring, whatever the width. The colour's currentColor, and its `auto`,
    // are the element's colour (current_colours). Not inherited.
    flow_unit_t outline_width, outline_offset;
    flow_border_style_t outline_style;
    bool outline_auto;
    uint32_t outline_color;
    // `user-select` (CSS UI 4 § 6.1), not inherited: kept for the day text
    // selection reads it; nothing selects differently by it.
    flow_user_select_t user_select;
    // A box that leaves the flow — absolute or fixed — has its `display`
    // BLOCKIFIED (CSS 2.1 § 9.7), and this says the display the page gave
    // was inline-level: its static position is where it would have stood
    // on the line, not below it. Not a property: the one fact of the
    // specified display the blockified one loses. A flex item is
    // blockified too (Flexbox 1 § 4), and says the same.
    bool specified_inline;

    // Flexible boxes (FLEX.md). A container's: its main axis, whether its
    // items wrap, and where its free space and its lines go. An item's: its
    // own cross alignment, its flex factors in thousandths, its basis
    // (AUTO, CONTENT, PX or PERCENT of the container's inner main size),
    // and its place among its siblings. A container's gaps between items
    // and between lines: PX or PERCENT, or AUTO for `normal`, which is 0.
    flow_flex_direction_t flex_direction;
    flow_flex_wrap_t flex_wrap;
    flow_place_t justify_content, align_items, align_self, align_content;
    int32_t flex_grow, flex_shrink;
    flow_length_t flex_basis;
    int32_t order;
    flow_length_t row_gap, column_gap;

    // The legacy box (`display: -webkit-box` and `-webkit-inline-box`,
    // Compatibility § 3.4.4-5): laid out as the flex container every engine
    // reads it as. `legacy_box` says the display was one of them, a bit
    // beside `display` as `flow_root` is; once every origin has spoken the
    // box's own properties are written over the flex ones above — its
    // axis, direction, packing and alignment over the container's, and an
    // item's `-webkit-box-flex` and `-webkit-box-ordinal-group` over its
    // flex factors and order, its basis auto and its own alignment its
    // container's — so layout reads one flex container. A
    // vertical one with a `-webkit-line-clamp` is instead the block
    // container engines lay it out as (CSS Overflow 4 § 5.1.1), a
    // formatting context's root, which shows `line_clamp` lines: when
    // content follows the last of them (another line, or an in-flow box
    // with height), the box ends at that line and the line ends in an
    // ellipsis (flow_box_t.line_clamp_end, f_clamp_line). The rest of its content is laid
    // out below that and overflows, as it does in other browsers, so a
    // page that hides it reads its full height as scrollHeight. The box's
    // properties are kept as written, for getComputedStyle, which also
    // names the display `-webkit-box` and answers the flex properties with
    // what was written over them (other browsers keep those as written):
    // box_flex in thousandths, held as the flex factors are; line_clamp 0
    // for none.
    bool legacy_box;
    flow_box_orient_t box_orient;
    bool box_reverse;
    flow_box_pack_t box_pack;
    flow_box_align_t box_align;
    int32_t box_flex, box_ordinal_group;
    int32_t line_clamp;

    // Grids (GRID.md). A container's tracks, explicit and implicit, its
    // named areas — `grid_area_rows` by `grid_area_cols` of them in all —
    // and whether its auto-placement runs down columns, and packs back.
    // An item's four lines, and its place across its area (`justify-self`,
    // AUTO for its container's `justify-items`). The arrays are the
    // styles', and live as long as they do.
    flow_tracks_t grid_template_columns, grid_template_rows;
    flow_tracks_t grid_auto_columns, grid_auto_rows;
    const flow_grid_area_t *grid_areas;
    int32_t ngrid_areas, grid_area_rows, grid_area_cols;
    bool grid_auto_flow_column, grid_dense;
    flow_grid_line_t grid_row_start, grid_row_end, grid_column_start, grid_column_end;
    flow_place_t justify_items, justify_self;
} flow_style_t;

// Both weights use signed 16.16. The resolver borrows the computed
// variation list for the duration of the call.
#define FLOW_FONT_REQUEST 1
typedef struct {
    int32_t weight, web_weight;
    const garb_variation_t *variations;
    uint32_t nvariations;
} flow_font_request_t;

static inline int32_t flow_weight_fixed(double w)
{
    return (int32_t)((w < 1 ? 1 : w > 1000 ? 1000 : w) * 65536 + 0.5);
}

static inline flow_font_request_t flow_font_request(const flow_style_t *s)
{
    return (flow_font_request_t){flow_weight_fixed(s->font_weight), flow_weight_fixed(s->web_weight),
                                 s->variations, s->nvariations};
}

static inline flow_font_request_t flow_legacy_request(bool bold)
{
    int32_t weight = (bold ? 700 : 400) * 65536;
    return (flow_font_request_t){weight, weight, NULL, 0};
}

// ── What the face hands in ──────────────────────────────────────────────

/* Optional measurements of one flow_layout call. Times are microseconds
 * from the caller's monotonic clock, with invalid/backward reads counted.
 * Counts come from stages that returned a result; a stage returning NULL
 * has no count. Times include attempted stages, including refused builds.
 * `reused` is zero for a full rebuild. No clock is read without a sink.
 * Only when a clock is given (the counts cost a comparison an element and a
 * lookup a box), what came out different from a previous tree of the same
 * document, whether or not its styles could be reused: `styles_paint`
 * elements whose style differs only in paint (colours, opacity, shadows, a
 * transform changed while present: no box's placement reads them, though a
 * transform moves a scroller's reach) and `styles_layout` elements whose
 * style differs otherwise or that had none, animated ones left out; and
 * `nodes_moved`, the nodes whose first box has another border box than in
 * that tree, had none there, or has none here. Not counted, `nodes_moved`
 * is -1, and every element is in `styles_layout`. */
typedef struct {
    uint64_t style_us, boxes_us, layout_us, public_us;
    uint64_t elements, boxes, measures, reused, clock_errors;
    uint64_t styles_paint, styles_layout;
    int64_t nodes_moved;
} flow_profile_t;

typedef struct {
    void *ctx;
    // Fonts: the face's resolver; on the host, the fake backend. `families`
    // is a style's list — names as the page wrote them, then a generic.
    // The list it answers is BORROWED until the next call: libflow lays out
    // what it needs with one list before it asks again, and a run laid out
    // with the fonts retains them for as long as the run lives.
    os64_font_status_t (*fonts)(void *ctx, const flow_family_list_t *families,
                                flow_font_request_t request, bool italic, uint32_t px,
                                os64_text_font_t *const **list, size_t *count,
                                os64_font_face_info_t *primary);
    // Replaced sizes: the face's oracle, in CSS pixels (zoomed by libflow,
    // `zoom` below). False = unknown.
    bool (*replaced_size)(void *ctx, const os64_html_node_t *node, int32_t *w, int32_t *h);
    os64_text_context_t *text;      // the page context the runs are laid out on
    uint32_t viewport_font_px;      // `medium`, CSS px; 16 unless the face says otherwise
    flow_generic_t default_generic; // the family a page that names none is drawn in
    uint32_t ink, link_ink, paper;  // opaque colours; the dumps name these, never print them
    // The page's own sheets, cascaded against this document (garb/cascade.h),
    // or NULL for none: their winners are computed after the Rendering
    // chapter and the presentational hints, which they outrank.
    const struct garb_cascade *cascade;
    // What each of the two arenas a page can MULTIPLY may hold, in bytes:
    // the boxes (an inline split round a block reopens every inline open
    // there) and the lines laid out from them, whose budget a table's
    // working memory shares (nested tables hold theirs at once, and
    // columns can be declared by the thousand). 0 is FLOW_ARENA_DEFAULT. The
    // budget is the caller's, as libhtml's max_arena_bytes is; a layout that
    // reaches it stops and says `incomplete`, and what it holds is real.
    size_t max_arena_bytes;
    // The viewport's height in CSS pixels, which is the initial containing
    // block's (CSS 2.1 § 10.1): as tall as the window, not the page, so
    // `position: absolute; bottom: 0` with no positioned ancestor sits at
    // the foot of the first screenful. A cascade (above) must have been
    // judged at this same height, or flow_layout refuses it: one height,
    // so `vh` and the initial containing block can never disagree — whole
    // pixels, so a face cascades at a whole height too. 0 for none known,
    // and the page's own height stands in.
    int32_t viewport_height;
    // How many device pixels a CSS pixel is, in thousandths; 0 is 1000.
    // The tree is laid out in device pixels: a CSS length, the page's
    // `medium`, a replaced element's own size and the viewport height
    // above (all CSS pixels as handed in) are multiplied by it where they
    // enter, so text is shaped at the size it is drawn — up to the font
    // engine's OS64_FONT_PIXEL_MAX (1280 device px: any size a page draws
    // at 100%, at 500%), past which a run is shaped at that and laid out at
    // its own size (PILE3.md § Booked). A face zooms by
    // passing it, the layout width in device pixels, and a cascade judged
    // at the device size divided by it.
    uint32_t zoom;
    // Every box laid out as `static`, whatever the page positioned: the
    // page as it reads in document order, one keypress from the page as it
    // was designed to look (POSITION.md § What positioning costs).
    bool static_only;
    // The document's parsing mode: enabled scripting hides noscript's raw
    // fallback text. Zero keeps the fallback visible for script-free faces.
    bool scripting;
    // The timeline the page shows, which the layout reads to build its own
    // (flow_timeline_commit), or NULL: then no animation runs, and every
    // element has the style its rules give it. `now_ms` is the time the
    // layout is the page at, on the face's clock in milliseconds.
    const struct flow_timeline *timeline;
    uint64_t now_ms;
    // TRANSITIONS.md § 6. A layout is a style change event for the page's
    // CSS transitions when its caller hands it the tree on screen
    // (`transitions_from`), whose styles are each element's before-change
    // style: it starts, reverses and cancels transitions by Transitions 1's
    // rules (§ 5). NULL, and it starts, reverses and cancels none, carrying
    // the running ones as they are. Either way it needs `timeline`.
    // `animations_off` is the face's animations turned off: CSS animations
    // do not run (their records carried on as they are, so they run on
    // from their starts when turned on again), and every transition
    // finishes at once, a new one born finished; the face that turns them
    // off clears `ticks` too. And
    // `transitions_finish` finishes every transition at once, at `now_ms`,
    // one it starts with them (a change of zoom, § 14 Q1; a face that has
    // stopped laying out for its animations, § 10). `ticks_stopped` is a
    // face whose ticks alone have stopped: the transitions of an element
    // whose motion would tick finish the same way, and the rest go on.
    // Which would is judged by the longhands, before their values are
    // known, so an element whose values keep it from ticking (a picture's
    // size, a background cut to its text) finishes too.
    const struct flow_tree *transitions_from;
    bool animations_off, transitions_finish, ticks_stopped;
    // The page's script effects on `node` (garb_effect_t), in composite
    // order (the order their animations were made), as `*out` and how
    // many; NULL, or 0, for none. They are laid over its CSS animations whether or not a
    // `timeline` is given: a script reads its animations' values
    // (getComputedStyle) whatever the face draws. What they point at must
    // outlive every tree laid out with them, which keeps them for its ticks
    // and its paints: the face holds a cancelled effect's keyframes until
    // no such tree is left.
    int32_t (*script_effects)(void *ctx, const os64_html_node_t *node,
                              const garb_effect_t *const **out);
    // The face ticks (flow_motion_tick): an element whose animations change
    // only what is painted moves between layouts, and its values are due
    // for ticks, not layouts. Without it every animation moves by layouts.
    bool ticks;
    // The face renders outer inline SVG viewports as replaced content.
    // False retains foreign-content fallback for text-only consumers.
    bool svg;
    // The face plays the page's sounds: an `audio` with `controls` is a
    // replaced box it draws its player in (replaced_size gives its size),
    // and a `video` is a replaced box, 300 by 150 by default, drawn empty
    // (it plays sound alone). False keeps every audio boxless, as a face
    // with no player needs, and a video its fallback content.
    bool media;
} flow_env_t;

bool flow_svg_root(const os64_html_node_t *node);

#define FLOW_ARENA_DEFAULT ((size_t)64 << 20)

// ── The laid-out tree ───────────────────────────────────────────────────

typedef enum {
    FLOW_BOX_BLOCK = 0,     // a block container (node NULL: anonymous)
    FLOW_BOX_REPLACED,      // a block-level replaced box: a frame, or a picture made a block
    FLOW_BOX_TABLE,         // the table's own box; its captions sit outside it
    FLOW_BOX_CAPTION,
    FLOW_BOX_COLUMN_GROUP,
    FLOW_BOX_COLUMN,
    FLOW_BOX_ROW_GROUP,
    FLOW_BOX_ROW,
    FLOW_BOX_CELL,
    FLOW_BOX_LINE,          // a line box
    FLOW_BOX_SPAN,          // one inline box's piece on one line
    FLOW_BOX_TEXT,          // one run of text
    FLOW_BOX_ATOMIC,        // a replaced inline, or an inline-block
    FLOW_BOX_MARKER,        // a list marker's text
} flow_box_kind_t;

typedef struct flow_box flow_box_t;
// A FRAME: what moves a box away from where the flow put it — a sticky
// box's push, a scroll container's scroll, a transform — and what is needed
// to find where it is (flow_box_doc_offset): opaque, the door's own.
typedef struct flow_frame flow_frame_t;

// A point, or an offset: how far the page is scrolled, x and y.
typedef struct {
    int32_t x, y;
} flow_point_t;

// One box of the laid-out tree, read-only. Everything here is whole
// pixels, rounded once, by the painter's rule, from the layout's 26.6 — in
// DOCUMENT coordinates, x from the page's left and y from its top, but for
// a box in a fixed box's subtree (`fixed`), whose coordinates are the
// VIEWPORT's, since it does not move with the page. A box in a FRAME — a
// sticky box's subtree, a scroll container's content, a transformed box's
// subtree — is where the flow put it, and is drawn moved by however far the
// page's scroll pushes the sticky box, back by however far the container
// is scrolled, or through the transform. flow_box_doc_offset and its
// siblings answer, given the scroll: the one place that rule is written.
struct flow_box {
    flow_box_kind_t kind;
    // NULL for an anonymous box. A box a ::before or ::after made, its
    // text's included, names its ORIGINATING element and says which in
    // `pseudo`, a garb_pseudo_t, 0 (none) for every other box
    // (GENERATED_CONTENT.md § 4): a click on it is the element's, and it is
    // never the element's own box (flow_box_for).
    const os64_html_node_t *node;
    uint8_t pseudo;
    const flow_style_t *style;
    // The border box; a TEXT's or MARKER's content area (its baseline less
    // its ascent, ascent plus descent tall); a SPAN's piece of its line.
    os64_gui_rect_t rect;
    // The rect joined with every descendant's: content may overflow its
    // box (a set height too small, a table that will not squash a word, a
    // word wider than its line), so a walk that prunes on `rect` would
    // miss what is drawn.
    os64_gui_rect_t overflow;
    // How far past `overflow` what it or anything in it paints may reach,
    // in pixels, on each side in CSS's side order: its shadows and its
    // outline (flow_outline_ink, the focus ring's white edge included),
    // which are in no box's overflow, and the glyph ink,
    // decorations and marker shapes the painter draws past it. A group that composites the box
    // must hold it, so this is AT LEAST that far: never less, and more
    // where a shadow paints nothing it is counted for (the bounds
    // contract, PILE3.md § Transforms, the painter, Booked).
    int32_t ink[4];
    // Content box in the same frame coordinates as rect; set for box nodes
    // and for an atomic inline (a replaced element, a control, an
    // inline-block), its border and padding as its line measured them.
    os64_gui_rect_t content;
    int32_t baseline;               // LINE, TEXT, ATOMIC, MARKER: the line's
    // TEXT, MARKER: the fragment's run, owned by the tree, and its bytes.
    const os64_text_run_t *run;
    const char *text;
    uint32_t length;
    // A box holding lines whose `text-overflow` is ellipsis and whose
    // `overflow` is not visible, or holding the line a line clamp ends at
    // (`line_clamp_end`): the ellipsis its lines end in — where their
    // content passes their end, or at that line's end — laid out in its own
    // fonts — U+2026, or three periods where those fonts have no glyph for
    // it — and owned by the tree. Where it goes, and what of each line it
    // hides, is flow_line_cut's and flow_line_cut_keeps', which the painter
    // reads when flow_visit (or flow_visit_text_clip) hands it each of the
    // box's lines, and flow_hit too. NULL otherwise — but a block may keep
    // a clamp's ellipsis after the clamp stops ending on its lines (a
    // layout reuse copies it, and a box measured at another width made
    // it), which flow_line_cut, deciding by the line and the style, never
    // draws.
    const os64_text_run_t *ellipsis;
    // LINE: the last line a line clamp shows when more follow it
    // (flow_style_t.legacy_box), which ends in its block's ellipsis.
    bool line_clamp_end;
    // TEXT: where those bytes are in the node's processed text — what a
    // selection maps a pixel back through — when the node is a TEXT node.
    // Under an ELEMENT they are text the page never wrote there (a `q`'s
    // marks, an `rt`'s parentheses, a picture's alt), and `begin` indexes
    // nothing of the node's.
    uint32_t begin;
    // TEXT from a node: what flow_text_processed replays a source byte
    // through — the source byte its item's processing began at, the
    // processed offset that item starts at (`begin` less the box's place in
    // the item), and whether white space was collapsing there.
    uint32_t source, item_begin;
    bool source_space;
    // What of this box may be drawn: ancestor overflow padding clips and
    // positioned legacy clip rectangles, met on the axes they clip. When
    // `clipped` is false nothing clips it and `clip` means nothing. In a
    // frame `clip` holds only what clips inside the frame — what clips it
    // from outside stays where it is while it moves, a scroll container's
    // own padding box among them — so the whole of it is
    // flow_box_doc_clip's, and `clipped` says either.
    os64_gui_rect_t clip;
    bool clipped;
    uint8_t decoration;             // TEXT: FLOW_DECORATION_* drawn across it
    // TEXT: each drawn decoration's colour, the colour of the element that
    // drew it — an underline and a line-through may differ.
    uint32_t underline_color, line_through_color;
    int32_t link;                   // libpage's link this box is or sits in, or -1
    // libpage's control, or -1: a REPLACED box's, an ATOMIC one's, and the
    // BLOCK box of a block-level button the page draws (STYLED_BUTTONS.md).
    int32_t control;
    // REPLACED always; an ATOMIC that is a replaced element's box, never an
    // inline-block's (or inline-flex, -grid, -table): what the face draws
    // inside, where the layout put no boxes of the element's content.
    bool replaced;
    bool unfinished;                // layout stopped inside it (flow_incomplete)
    // A block-level box whose `position` is not static (a table's row,
    // group or column is laid out static: booked): it stays under its
    // parent, but it is `stacked`, and is in the positioned list
    // (flow_positioned); its tree ancestors' overflow rects leave it out,
    // and its clip is what its containing blocks allow, not its parent
    // (POSITION.md).
    bool positioned;
    // A float (FLOATS.md): the side, FLOW_FLOAT_NONE for every other box.
    // It stays under the box it was written in, and is laid out and
    // painted in its own step of its stacking context's (CSS 2.1 Appendix
    // E, step 5).
    flow_float_t floated;
    // A block moved down to clear floats (CSS 2.1 § 9.5.2): by how much,
    // in whole pixels; 0 when it was not.
    int32_t clearance;
    // A float is in its subtree, below it in the tree and not in a
    // stacked box: flow_visit's float step and flow_hit's walk skip the
    // subtrees that hold none, so a page without floats pays nothing for
    // them.
    bool holds_float;
    // It, or a box below it, draws an outline (flow_outline_rect), or did
    // at a tick of the tree's animations — it only grows, as `ink` does:
    // the outline step of flow_visit_groups walks only the subtrees that
    // hold one, and asks each box there whether it draws one now.
    bool holds_outline;
    // Painted as a layer of its own, in paint order, and never through its
    // tree ancestors: their walks skip it. A positioned box is; so is a
    // transformed one, block-level or an atom on a line, in a frame of its
    // own; and so is one in the flow — block-level, or an atom — below full
    // opacity, filtered, blended, masked or isolated, a stacking context
    // painted whole where CSS 2.1 Appendix E paints a positioned box of
    // z-index 0, which stays in its parent's overflow rect, clip and frame,
    // since it has not left the flow.
    bool stacked;
    // In a `position: fixed` box's subtree, the fixed box included: its
    // rects, clip and baseline are viewport coordinates (above).
    bool fixed;
    // The innermost frame that moves this box, or NULL: the one its
    // containing blocks lead to, so a box in the flow moves with its parent
    // and an absolute one with its containing block, while a fixed box
    // inside a sticky one, the viewport's, does not move with it
    // (POSITION.md, P4). A sticky box's is its own; a scroll container's is
    // the frame it is in, and its content's is its scroll.
    const flow_frame_t *frame;
    // A scroll container's place in the tree's list of them
    // (flow_scroller), or -1: CSS Overflow 3 § 3's, any `overflow` but
    // `visible` and `clip` that is not the viewport's, so `hidden` too,
    // which a script and a fragment link may scroll and a person may not.
    int32_t scroller;
    // What it draws inside its own group changed in place: 0 as laid out,
    // then a stamp of its tree's, later than any before it, each time a
    // tick (flow_motion_tick) changes a value it draws — any but its
    // transform's properties and its opacity, which say only how its group
    // is laid — or anything a box inside it draws or how that box is
    // placed, and each time a scroll container at it or inside it scrolls
    // (flow_scroll_set). A face keeping a group's drawing between paints
    // of one tree (flow_tree_serial) keeps it while this holds still
    // (PILE3.md § Transforms, the painter: Kept drawings).
    uint64_t drawn;
    // `opacity: 0` on it or on an element it is inside, unless that
    // element's opacity is animated (a group then, laid over at its
    // opacity, which may be none), or that element is round the full-screen
    // element it is in (the top layer is painted whatever is round it):
    // flow_visit does not hand it over.
    // flow_hit still finds it, as a browser's pointer does,
    // unless it is `pointer-events: none`. A face drawing live widgets
    // draws a control's whatever its opacity — a control made invisible is
    // nearly always a custom checkbox's real input, whose styled stand-in
    // cannot follow a click here, and hiding the widget too would leave a
    // form nobody can use — unless the pointer cannot reach it
    // (flow_box_covered), as it cannot a hidden dialog's or search
    // overlay's, or it is no field at all (POSITION.md, rulings 6 and 9).
    bool unpainted;
    const flow_box_t *parent, *first, *next;
};

// ── The door ────────────────────────────────────────────────────────────

typedef struct flow_tree flow_tree_t;

// Styles, boxes and lays out the page at `width` DEVICE pixels — the
// window's, whatever the zoom; libflow zooms the CSS lengths, not the width
// (flow_env_t.zoom). NULL when
// memory runs out outside the budget, or when there is no document, no
// environment, no text context or font resolver, the width is negative,
// or the cascade was judged at another viewport height than
// `viewport_height`; otherwise a tree whose `incomplete` says whether it is
// whole — a document libhtml refused partway, or a model libpage could not
// finish, is not, however it lays out. Every call is a whole rebuild
// (LAYOUT.md, ruling 2). The tree pins document strings and retains its
// model until free. Its cascade, fonts and text context outlive it.
flow_tree_t *flow_layout(const os64_html_document_t *doc, const os64_page_t *model,
                         int32_t width, const flow_env_t *env);
// A number no other tree laid out since the program started has, 0 for
// NULL: what a face keying something to one tree's boxes checks, since a
// freed tree's box may share its address with a later tree's.
uint64_t flow_tree_serial(const flow_tree_t *tree);
/* The same layout with an optional output sink and injectable monotonic
 * microsecond clock. Both are borrowed for this call, and the sink is cleared
 * even on refusal. A missing/invalid clock is counted, not treated as timing
 * evidence. The ordinary flow_layout entry reads no profiling clock. */
flow_tree_t *flow_layout_profiled(const os64_html_document_t *doc, const os64_page_t *model,
                                  int32_t width, const flow_env_t *env, flow_profile_t *profile,
                                  int64_t (*clock)(void *), void *clock_ctx);
/* Build a fresh tree, copying unaffected computed styles from `previous`
 * when its cascade generation and styling inputs agree. The previous tree
 * is borrowed for this call; no arena ownership is shared. Boxes and layout
 * are rebuilt. The cascade must have been updated for the current document.
 * A NULL previous is a whole rebuild. Profiling has the contract above. */
flow_tree_t *flow_layout_restyled(const os64_html_document_t *doc, const os64_page_t *model,
                                  int32_t width, const flow_env_t *env, const flow_tree_t *previous,
                                  flow_profile_t *profile, int64_t (*clock)(void *), void *clock_ctx);
/* Resource answers can change without a DOM mutation. The caller serializes
 * layouts and advances revisions before such answers change. Owner identities
 * must be stable across temporary resolver contexts; renew an owner on revision
 * wrap. A NULL resource owner disables snapshot preparation. State owner/version
 * identify the shared form state (both zero when there is none). */
typedef struct {
    const void *resource_owner;
    uint64_t fonts_revision, replaced_revision;
    const void *state_owner;
    uint64_t state_version;
} flow_reuse_inputs_t;

typedef enum {
    FLOW_REUSE_NO_SOURCE = 0,
    FLOW_REUSE_INCOMPLETE,
    FLOW_REUSE_INPUTS_CHANGED,
    FLOW_REUSE_HISTORY_LOST,
    FLOW_REUSE_BUDGET,
    FLOW_REUSE_NO_MEMORY,
    FLOW_REUSE_STRUCTURE,
    FLOW_REUSE_DIRTY,
    FLOW_REUSE_STYLE,
    FLOW_REUSE_MOTION,
    FLOW_REUSE_BOX_ROLE,
    FLOW_REUSE_CALL_INPUTS,
    FLOW_REUSE_FLOATS,
    FLOW_REUSE_MARKER,
    FLOW_REUSE_TRANSLATION,
    FLOW_REUSE_RETAIN,
    FLOW_REUSE_ABSOLUTE_OUTSIDE,    // an out-of-flow box inside, its containing block outside
    FLOW_REUSE_ATOM_FLOATS,         // an atom's content inside made a float query in its line's space
    FLOW_REUSE_NREASONS
} flow_reuse_reason_t;

/* Why a subtree whose boxes are all equal to the previous tree's was
 * refused for its role (FLOW_REUSE_BOX_ROLE, and the two refusals by name
 * after it): the role of its root, or failing that the first role under it
 * that may not stand inside a copy, in this order. An item of a flex or
 * grid container, an absolute child of one included (refused as a root); an
 * absolute or fixed box (refused as a root; under one, only when its
 * containing block is outside: FLOW_REUSE_ABSOLUTE_OUTSIDE); a float; an
 * atomic inline's content (refused as a root; under one, only when it made
 * a float query: FLOW_REUSE_ATOM_FLOATS); a block holding a positioned or
 * split inline's pieces; missing-image alt text; a box that is no block
 * container (a picture, a table and its parts). A flex or grid container, a
 * positioned box in the flow, a transformed box and a containing block for
 * other reasons (a filter, the root) refuse nothing, root or inside
 * (RELAYOUT_GRAFT.md § Roles inside a copy), and are not counted; their
 * names stay for the records kept before. */
typedef enum {
    FLOW_ROLE_ITEM, FLOW_ROLE_FLEX, FLOW_ROLE_GRID, FLOW_ROLE_POSITIONED, FLOW_ROLE_OUT_OF_FLOW,
    FLOW_ROLE_TRANSFORMED, FLOW_ROLE_FLOAT, FLOW_ROLE_ATOMIC, FLOW_ROLE_CONTAINER, FLOW_ROLE_INLINE,
    FLOW_ROLE_ALT_TEXT, FLOW_ROLE_KIND, FLOW_ROLES
} flow_role_t;
const char *flow_role_name(flow_role_t role);

/* Why an equal subtree's intrinsic widths were measured again rather than
 * copied (RELAYOUT_GRAFT.md § Intrinsic widths have a separate memo): a box
 * its measure would measure reads another height than in the source; a box
 * the source measured before it is not measured here with the same widths;
 * a box its measure measured is measured here already with other widths; a
 * table, or a part of one, would be copied. */
typedef enum {
    FLOW_INTRINSIC_HEIGHT, FLOW_INTRINSIC_ORDER, FLOW_INTRINSIC_KNOWN, FLOW_INTRINSIC_TABLE,
    FLOW_INTRINSIC_NREFUSALS
} flow_intrinsic_refusal_t;
const char *flow_intrinsic_refusal_name(flow_intrinsic_refusal_t why);

/* Snapshot diagnostics, separate from geometry's profile.reused. Refusals
 * count failed preparation checks; source and destination preparation may
 * each refuse in one call. Box checks count one refusal per rejected subtree.
 * Equal subtrees/candidates certify structure, not a layout call signature. Dirty counts describe the previous snapshot's
 * cumulative changes, including ancestors in dirty_subtrees. */
typedef struct {
    uint64_t nodes_indexed, dirty_nodes, dirty_subtrees;
    uint64_t boxes_compared, subtrees_equal, geometry_candidates;
    uint64_t intrinsic_hits, marker_measures;
    size_t metadata_bytes, metadata_peak;
    uint64_t refused[FLOW_REUSE_NREASONS];
    // The intrinsic widths copied from the source: `intrinsic_hits` the
    // boxes whose widths were copied, a measure avoided each;
    // `intrinsic_roots` the copies, each of a box asked for its widths and
    // the boxes its measure measured in the source; and the copies refused,
    // by flow_intrinsic_refusal_t. A RECORD ONLY, kept when the layout is
    // profiled with a clock: the copies by their root's own first role
    // (flow_role_t: an item, a flex or grid container, an out-of-flow, a
    // positioned or a transformed box, else what the graft refuses it for),
    // FLOW_ROLES for a root with none.
    uint64_t intrinsic_roots, intrinsic_refused[FLOW_INTRINSIC_NREFUSALS];
    uint64_t intrinsic_role_roots[FLOW_ROLES + 1];
    // A RECORD ONLY, kept when the layout is profiled with a clock: the
    // roots of the equal subtrees refused for their role, each the
    // outermost such subtree that no candidate for a copy above it takes in,
    // by its role (flow_role_t); the boxes in them no candidate under them
    // takes in (a candidate whose copy misses is counted neither way), the
    // roots' own included; the roots whose subtree holds each refusing
    // role anywhere (`role_inside`, a root counted under every one it
    // holds);
    // and the placement time spent inside the roots, every pass through a
    // root's block layout summed, on the profile's clock, whose own reads
    // it includes (a root its table places, a row or a group, takes none),
    // with `role_clock_errors` the reads that failed or went backward.
    uint64_t role_roots[FLOW_ROLES], role_boxes[FLOW_ROLES], role_inside[FLOW_ROLES], role_us[FLOW_ROLES];
    uint64_t role_clock_errors;
    bool source_ready;
} flow_reuse_stats_t;

/* The restyled layout with bounded, independent mutation-history snapshots.
 * Box construction is fresh. Eligible ordinary subtrees copy completed layout
 * results into fresh storage and retain their immutable text runs. Intrinsic
 * width reuse is counted separately. Preparation failure builds normally;
 * failure during copying follows the incomplete-layout contract.
 * A previous snapshot's private dirty set advances cumulatively; the caller
 * must serialize uses of that source and must not mutate/reenter via callbacks.
 * No reference to the previous tree survives the call. Profiling charges
 * preparation to layout_us. Ordinary layout entries register no reader. */
flow_tree_t *flow_layout_incremental(const os64_html_document_t *doc, const os64_page_t *model,
                                    int32_t width, const flow_env_t *env,
                                    const flow_tree_t *previous, const flow_reuse_inputs_t *inputs,
                                    flow_profile_t *profile, int64_t (*clock)(void *), void *clock_ctx);
/* NULL supplies zero statistics. The answer is copied, not borrowed. */
flow_reuse_stats_t flow_reuse_stats(const flow_tree_t *tree);

/* A RESTYLE KEPT IN THE TREE (BRIEF_LAYOUT_NEEDS.md N1): the styles rebuilt
 * for the document as it stands, and, when every element whose style came
 * out different differs only in what the painter reads and moves nothing
 * else, those values written into `tree` in place, with no box built or
 * placed. An element whose insets changed besides is written too when
 * nothing reads them (no box, or a static one), or when it is a positioned
 * block-level box they only move (N4: its size does not follow them, the
 * same side places it, no percentage, and nothing in it is clipped,
 * scrolled, sticky, fixed or transformed but its own transform): what was
 * made of it is made again where it moved to, from the layout's records,
 * which stay as they were, so the next layout places it afresh. The tree must be the one laid out last for this document, at
 * `width`, with the env and inputs of the layout that would follow, the
 * cascade's generation among them (the graft's own source test: the tree's
 * records point into the cascade they were computed in). A kept tree is
 * the same tree: its boxes and their places stand, its styles, transforms'
 * frames, ink and drawn stamps
 * follow the new values, a moved box's place follows its insets, and so,
 * where a transform or a box moved, do the page's
 * extent and the scroll containers' ranges (a scroll past a range that
 * shrank is held within it). Declined, the tree is as it was unless `why` is
 * FLOW_RESTYLE_ROOM, which may have written part of it; either way the
 * caller lays out afresh. The cascade must be current.
 *
 * WHAT IT PAINTED (LAYOUT_NEEDS_N3.md § 3 A): with `marks` not NULL, a
 * written tree hands `marks->mark` what each element whose style it wrote
 * painted before the write and paints after it, in page coordinates at
 * `marks->scroll`, as flow_layout_parts hands its parts: each box's reach
 * (its overflow grown by its ink, so all it holds), a group's bounds, either
 * spread by the filters it is drawn through and taken out through every
 * matrix with what the warp reads past it (flow.c § WHAT A CHANGE PAINTS,
 * WHERE THE PAGE SHOWS IT), and each stacked box drawn outside it that takes
 * from it; an element with no box of its own, the replaced box that draws
 * it (an inline svg's shape), if one does. `parts` (a flow_parts_why_t) is
 * FLOW_PARTS_MARKED when that was all of it, or nothing was written;
 * anything else names why the caller must take the whole view: the canvas
 * may take a written element's background (CANVAS), a transform or a
 * moved box moved a scroller's range or a scroll (MOVED; the page's extent
 * changing alone moves only the host's scrollbars, set from flow_width and
 * flow_height after every layout, and the marks are all of it), what draws a
 * boxless element cannot be bounded (NO_BOX), the walks ran too deep, no
 * memory. A declined restyle hands nothing it can stand by: its `parts` is
 * not MARKED, and its `written` is not 0 only when it wrote the tree before
 * declining, which then holds some of the new styles. */
typedef struct {
    flow_point_t scroll;
    void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r);
    void *ctx;
} flow_restyle_marks_t;
typedef enum {
    FLOW_RESTYLE_DECLINED = 0,
    FLOW_RESTYLE_NOTHING,       /* no style came out different */
    FLOW_RESTYLE_PAINT          /* written: paint only, or a box that only moved */
} flow_restyle_kind_t;
typedef enum {
    FLOW_RESTYLE_NONE = 0,
    FLOW_RESTYLE_NO_TREE,       /* no tree, another document's, incomplete, or its room spent */
    FLOW_RESTYLE_NO_HISTORY,    /* no change history for it, or the history was lost */
    FLOW_RESTYLE_STRUCTURE,     /* in the page: nodes added or removed, a text, adopted sheets, an
                                   attribute boxes read */
    FLOW_RESTYLE_INPUTS,        /* another width, cascade, env or resource */
    FLOW_RESTYLE_STYLES,        /* the styles could not be built whole */
    FLOW_RESTYLE_MEMBERSHIP,    /* an element came to have a style, or lost it */
    FLOW_RESTYLE_GEOMETRY,      /* a style placement reads changed, or what boxes are built from */
    FLOW_RESTYLE_MOTION,        /* an animated element (before or after) whose style or underlying style changed */
    FLOW_RESTYLE_STACKING,      /* a box comes to be a group or a context or ceases to, or a matrix is crossed */
    FLOW_RESTYLE_DECORATION,    /* a decoration, or its colours where a line is drawn, which fragments copy */
    FLOW_RESTYLE_ROOM,          /* the restyle arena's room, or memory */
    FLOW_RESTYLE_NREASONS
} flow_restyle_reason_t;
typedef struct {
    flow_restyle_kind_t kind;
    flow_restyle_reason_t why;  /* when declined */
    uint64_t written;           /* elements and pseudo-elements whose style was written */
    /* When declined, for the record: the element it was declined at, a
     * document's element the tree styled (a pseudo-element's is its host's;
     * NULL for none, as for another width), and what was found there, in
     * words ("text", "attribute title", "derived quotes", "placement byte
     * 212"). */
    const os64_html_node_t *at;
    char detail[48];
    int32_t parts;              /* a flow_parts_why_t: whether `marks` had all of it */
    uint64_t moved;             /* of those written, the boxes that only moved */
} flow_restyle_t;
flow_restyle_t flow_restyle_in_place(flow_tree_t *tree, const os64_html_document_t *doc,
                                     const os64_page_t *model, const flow_env_t *env,
                                     const flow_reuse_inputs_t *inputs, int32_t width,
                                     const flow_restyle_marks_t *marks);
/* Whether a change of `doc`'s log is one a kept restyle declines as
 * structural (FLOW_RESTYLE_STRUCTURE): children or a text changed, a tree's
 * adopted sheets, or an attribute the cascade is not alone in reading (any
 * but class, style, id, data-* and aria-*), at a node in the document. */
bool flow_change_structural(const os64_html_document_t *doc, const os64_html_change_entry_t *entry);
/* Whether the kept tree `a` answers as the whole layout `b` of the same
 * document does (the caller's check, `--geometry-check`): the same boxes in
 * order, each of the same kind, node, border box, content box, baseline, own
 * transform's frame (where it stands and its matrix as drawn), overflow,
 * clip and stacking flags, its style equal in every field, its decoration the same
 * where it draws one, and its ink and outlines covering the whole layout's
 * (a kept tree's only grow); the same paint layers; the same page extent and
 * scroll containers' ranges and scrolls. Hit testing reads what this
 * compares. False names the first difference: the node (an anonymous box's
 * element) when a box is to blame, and what differed. */
bool flow_restyle_check(const flow_tree_t *a, const flow_tree_t *b, const os64_html_node_t **node,
                        const char **what);

/* WHAT IS PENDING since `tree` was made current (BRIEF_LAYOUT_NEEDS.md N2):
 * laid out, or a restyle kept in it. PAINT says every change since then is
 * an inline style write whose changed longhands placement and box
 * generation never read (flow_pending_longhand), on the same side of `none`
 * where the side makes a containing block; so every border box, padding
 * box, offset parent and scroll position the tree holds is the one a
 * layout would give. `transforms`: a longhand of the transform family or its
 * origin is pending, which moves what a transform reaches (scroll ranges,
 * the page's extent, a transformed box's rectangles). NONE says nothing the
 * tree was styled from changed (inline styles may have been written back to
 * what the cascade parsed, or the pointer or the focus moved over elements
 * no rule asks it of, garb_cascade_state_may_read), and RESTYLE anything
 * else, or that it cannot be said: `cascade` must be the page's, at the
 * version the tree is current at. A change log the tree's reader found lost
 * is RESTYLE: everything is owed. The verdict only rises
 * until the tree is made current again. A read answered from the tree is a
 * style change event that did not happen, which CSS transitions would see
 * (pending.inc says what they will owe). */
typedef enum {
    FLOW_PENDING_NONE = 0,
    FLOW_PENDING_PAINT,
    FLOW_PENDING_RESTYLE
} flow_pending_verdict_t;
/* `why` says why the verdict is what it is, for the record: the class and
 * what wrote it ("paint: a style write", "restyle: attribute class",
 * "structural: children", ...; a style write judged RESTYLE names what made
 * it one: "restyle: a style write: width", "...: transform side",
 * "...: animated") at the element `at` (tag#id.class), or the
 * condition that made it RESTYLE unasked ("restyle: the log was lost",
 * "restyle: no reader", ...); empty for NONE. `lost` says this call found
 * the change log lost, which leaves everything owed until the tree is made
 * current again. `style_read` says this call judged a style write RESTYLE
 * because a selector may read that element's style attribute
 * (garb_cascade_style_may_read, N2a), the element `style_read_at`. */
typedef struct {
    flow_pending_verdict_t verdict;
    bool transforms;
    bool lost, style_read;
    char why[64], at[80], style_read_at[80];
} flow_pending_t;
flow_pending_t flow_pending(flow_tree_t *tree, const os64_html_document_t *doc, const struct garb_cascade *cascade);
/* The tree made current at the document's version with nothing laid out,
 * when flow_pending says NONE: the cascade is brought there with nothing
 * restyled (garb_cascade_advance), and the tree's pending reader, which
 * flow_pending has just read to that version, is current there as a layout
 * would leave it. True when the tree is current at the document's version
 * (also when it already was); false when the verdict is not NONE or the
 * cascade refused, which leaves a layout owed (a refused cascade owes a
 * fresh build). `judged`, when not NULL, is given flow_pending's answer.
 * The graft's reader (the next layout's reuse) is not moved: it still sees
 * those writes, which costs that layout a fresh placement of the written
 * elements and never a wrong answer. */
bool flow_pending_advance(flow_tree_t *tree, const os64_html_document_t *doc, struct garb_cascade *cascade,
                          flow_pending_t *judged);
/* How a pending write of libgarb's longhand `prop` (a garb_prop_t) is judged:
 * 0 when placement or boxes may read it, else the kind of judgement
 * (pending.inc). For the table's test. */
int flow_pending_longhand(int prop);
/* WHAT A TREE HOLDS (MEMORY_CENSUS.md § 3): the bytes each of its arenas
 * has reserved — the computed styles, the boxes, the lines and fragments,
 * and the public boxes — and how many boxes it built, anonymous ones
 * included. Arena bytes only: the tree's side tables (its maps and paint
 * lists) are not counted here. NULL answers zeros. Cheap: no walk. */
typedef struct {
    size_t styles_bytes, boxes_bytes, lines_bytes, public_bytes;
    uint64_t boxes;
} flow_tree_stats_t;
flow_tree_stats_t flow_tree_stats(const flow_tree_t *tree);
uint64_t flow_styles_reused(const flow_tree_t *tree);
void flow_free(flow_tree_t *tree);
// Borrowed snapshot whose indices the boxes carry; NULL if built without one.
const os64_page_t *flow_model(const flow_tree_t *tree);

// The page's size in whole pixels: its height, and its width — at least
// the width laid out at, more where a word or a table would not fit —
// each as far as every positioned box reaches, less what a clip on its
// containing-block chain cuts, and nothing above or left of the origin,
// which cannot be scrolled to.
int32_t flow_height(const flow_tree_t *tree);
int32_t flow_width(const flow_tree_t *tree);
bool flow_incomplete(const flow_tree_t *tree);
// The document's elements in the flat tree as the tree laid them out, for a
// record of where a page's elements go: those with a box of their own;
// those without one, by why: `display: none` on themselves, inside an
// element that is, drawn by a replaced box an ancestor makes (an inline
// svg's shapes, a select's options), or none of those (`display: contents`;
// svg another svg may draw by reference — a definition, a symbol, a paint
// server, a clip, a mask, a marker, a filter — or one in an svg that draws
// nothing; and what the tree did not reach). A walk of the document, for a
// record.
typedef struct {
    size_t boxed, none, under_none, drawn, other;
} flow_census_t;
void flow_census(const flow_tree_t *tree, flow_census_t *out);

// ── Animations (PILE3.md § Animations) ──────────────────────────────────
//
// An animation outlives the layouts that compute it, so the face keeps the
// TIMELINE its page shows — made empty for the page's first layout to be
// shown, freed before the document — and hands it to every layout with the
// time (flow_env_t). A layout only reads it: it builds a timeline of its
// own, which starts what its styles newly name, keeps what they still name
// with its start time, and, when the layout is incomplete, carries on as
// it was every animation they no longer name; and its tree carries that
// timeline until the face shows the tree (flow_timeline_commit). A tree
// the face discards, or a layout that fails, takes its timeline with it,
// so the one shown is as it was. Each element a timeline keeps an
// animation for it holds (os64_html_hold), so no node a script removes is
// reused for another while it does. NULL on no memory.
typedef struct flow_timeline flow_timeline_t;
flow_timeline_t *flow_timeline_new(const os64_html_document_t *doc);
void flow_timeline_free(flow_timeline_t *t);
// The face shows `tree` from now on: the timeline its layout built takes
// the place of `*shown`, which is freed, so the tree shown before, which
// points into it, goes first; and `*shown` is kept until `tree`, which
// points into it from then on, is freed. A tree laid out with no timeline
// built none and leaves `*shown` as it is, so animations turned off and on
// again run on from their starts. Allocates nothing.
void flow_timeline_commit(flow_timeline_t **shown, flow_tree_t *tree);
// A CSS animation's clock: while `paused`, the local time it holds;
// else the time on the face's clock its local time was 0 at, and how fast
// it runs (local time = (now - start_ms) * rate). A `canceled` one applies
// nothing.
typedef struct {
    bool paused, canceled;
    double start_ms, hold_ms, rate;
} flow_css_clock_t;
// The timeline's CSS animations of elements, a canceled one included, for a
// script's CSSAnimation objects (WEB_ANIMATIONS.md § 3) — a pseudo-element's
// run and are left out (DEBTS.md): in its order, which is composite
// order — elements as their layout met them, each element's by its
// animation-name list — each with an id the same through every layout it
// lives through, its element, its name (the timeline's bytes, good while
// it is), its place in the list, its clock, animation-play-state as its
// style last gave it, whether a script drives it (flow_timeline_drive),
// and its timing as its style last gave it.
typedef struct {
    uint64_t id;
    const os64_html_node_t *node;
    const char *name;
    uint32_t name_len;
    int32_t place;
    flow_css_clock_t clock;
    bool style_paused, scripted;
    double duration_ms, delay_ms, iterations;
    garb_direction_t direction;
    garb_fill_t fill;
} flow_css_animation_t;
int32_t flow_timeline_size(const flow_timeline_t *t);
bool flow_timeline_at(const flow_timeline_t *t, int32_t i, flow_css_animation_t *out);
// A script's CSSAnimation drives animation `id` from now on: its clock is
// `clock`, written into the timeline the page shows, whose tree reads it at
// once and whose next layouts carry it on, leaving it alone when
// animation-play-state changes — the script answers that itself (CSS
// Animations 2: the change pauses or plays the CSSAnimation). A
// transition's id is driven by its CSSTransition (TRANSITIONS.md § 7, A
// script's CSSTransition): its clock from then on is the script's, a
// pending one has its start, and a canceled clock is a cancel made at
// `start_ms` where its local time had reached `hold_ms` — CANCELLED
// there, wherever that is, applying nothing from then on; one the host
// finished, or one cancelled, stays as it is, and one that ended by its
// own clock is moved. False when no animation has that id.
bool flow_timeline_drive(flow_timeline_t *t, uint64_t id, const flow_css_clock_t *clock);
// CSS transitions on the timeline (TRANSITIONS.md § 7). A transition a
// layout starts is PENDING, at its local time 0, until a frame gives it its
// start: at a frame, before the frame's layout or tick, the face hands the
// timeline the page shows the frame's time, which every pending
// transition takes as its start, written in place (the tree shown reads it
// at once, as flow_timeline_drive's clock). The value at that time is the
// one already shown, so nothing jumps. True when one was pending.
bool flow_timeline_ready(flow_timeline_t *t, uint64_t frame_ms);
// After the frame's update step (the events, TRANSITIONS.md § 8): every
// transition cancelled, or finished by `frame_ms`, is marked seen, and the
// next layout leaves it out; what it counts is counted then.
void flow_timeline_settle(flow_timeline_t *t, uint64_t frame_ms);
// When the timeline's transitions next owe a frame, seen or not: at once
// (`now_ms`) while one is pending, or cancelled or finished and not yet
// settled; else the soonest end of one running (a clock a script holds,
// or runs back, has none ahead); FLOW_NEVER with none.
uint64_t flow_timeline_transitions_due(const flow_timeline_t *t, uint64_t now_ms);
// Whether the timeline holds a transition pending or running, which is
// what the counts' `live` says above 0, found without counting them all.
bool flow_timeline_transitions_live(const flow_timeline_t *t);
// What the timeline's transitions have done since the page's first
// timeline, carried from timeline to timeline as its record ids are:
// started (born finished among them), finished and cancelled, as the
// frames' updates saw them; and how many are pending or running now.
typedef struct {
    uint64_t started, born_finished, finished, cancelled;
    int32_t live;
} flow_transition_counts_t;
void flow_timeline_transition_counts(const flow_timeline_t *t, flow_transition_counts_t *out);
// The timeline's transitions, for their events (TRANSITIONS.md § 8), in
// composite order: elements as the layout met them, which is tree order,
// those it did not meet (each record cancelled with it) after them; each
// element's by the style change event that made it, then by its
// longhand's name. Each with
// its id, the same through every layout it lives through; its element;
// its longhand's name (the timeline's bytes, good while it is); its state
// as recorded, so a running one past its end still says RUNNING and its
// clock tells; whether a frame's update has seen it finished or cancelled
// (flow_timeline_settle); when the style change event that made it was;
// whether that event made it finished (yonder's animations off), when its
// start is the change's time less its delay and duration; whether it has
// a start (a pending one has none, nor one cancelled while pending), and
// its clock on the face's: while `paused` the local time it holds, else
// the time its local time was 0 at and its rate (a script's
// CSSTransition may hold it, seek it or change its rate); its delay, its
// active duration (the reversing factor in it) and its timing function;
// and when it was cancelled.
typedef enum {
    FLOW_TRANSITION_PENDING, FLOW_TRANSITION_RUNNING, FLOW_TRANSITION_FINISHED, FLOW_TRANSITION_CANCELLED
} flow_transition_state_t;
typedef struct {
    uint64_t id;
    const os64_html_node_t *node;
    const char *property;
    uint32_t property_len;
    flow_transition_state_t state;
    bool reported, born_finished, started, paused;
    double made_ms, start_ms, hold_ms, rate, delay_ms, active_ms, cancel_ms;
    garb_easing_t easing;
} flow_css_transition_t;
int32_t flow_timeline_transitions(const flow_timeline_t *t);
bool flow_timeline_transition_at(const flow_timeline_t *t, int32_t i, flow_css_transition_t *out);

#define FLOW_NEVER UINT64_MAX
// When the page next shows another value than the layout at its time
// (flow_env_t.now_ms) drew, as far as the animations say that can show it
// in `view` (page coordinates, at `scroll`): one that only repaints where
// its element draws (a colour, a fade) when that element can be seen — its
// box, or, for one that makes none (`display: contents`), its
// descendants', or any box in it drawn outside it (positioned, fixed,
// moved by a transform) — and any other, which may carry what it draws
// into view from anywhere, wherever its element is: that time itself for
// one in its active phase whose value moves — a step or a discrete flip
// among them — which leaves when the next frame is to the face; the far
// end of an interval whose two ends hold one value; the start of an
// active phase or an end; FLOW_NEVER for none. Of an element that ticks
// (flow_motion_tick_due), only the starts and ends. A time already gone is
// due at once.
uint64_t flow_motion_due(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll);
// When a page laid out for a face that ticks (flow_env_t.ticks) next shows
// another value of an animation that TICKS (PILE3.md § Animations in
// place) than its last tick, or the layout, drew — asked as
// flow_motion_due asks, in `view` at `scroll`. Those values are not
// flow_motion_due's, but their phase edges are, which a tick never
// crosses: one waits for the layout. A time already gone is due at once.
uint64_t flow_motion_tick_due(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll);
// One element the page's animations run on — or its ::before or ::after,
// named by the element and `pseudo` (a garb_pseudo_t, 0 for the element's
// own), as a box names it — for a record that says what keeps a page
// moving (flow_motion_entries): its first box (NULL for none),
// whether it or anything inside it has a box (`drawn`), whether `view`
// shows it, whether its animations repaint only where it draws
// (`in_place`) and tick (`ticks`), whether flow_motion_due asks its own
// times at all (`counted`: not one in place that the view does not show,
// unless it may own the canvas), its first animation's name, and when it
// is next due for a layout and for a tick, each by itself and before that
// question, in flow_motion_due's and flow_motion_tick_due's units and
// rounding (FLOW_NEVER for none). What an element hands down to a box
// drawn outside it that the view shows, which makes flow_motion_due ask an
// element it otherwise passes by, is not said here.
typedef struct {
    const os64_html_node_t *node;
    uint8_t pseudo;
    const flow_box_t *box;
    bool drawn, seen, in_place, ticks, counted;
    flow_name_t name;
    uint64_t layout_due, tick_due;
} flow_motion_entry_t;
// The tree's animated elements, the first `cap` into `out`: how many there
// are.
int32_t flow_motion_entries(const flow_tree_t *tree, os64_gui_rect_t view, flow_point_t scroll,
                            flow_motion_entry_t *out, int32_t cap);
// One animation of the `entry`th element flow_motion_entries lists, the
// `anim`th in composite order, said for a record of what a page started:
// whether it is a script's effect (element.animate and the like), a CSS
// transition or a CSS animation, and its name (a transition's is its
// longhand's, not NUL-terminated); its timing, and whether it is held (paused, or
// a playback rate of 0: a script's effect by its own clock, a CSS animation
// by its record, which a play state and a script's pause() both set) with,
// for a script's effect, its local time at the layout's time, which may be
// negative (NaN for a CSS animation's, whose clock is the timeline's); how
// many longhands it sets and the first of them (a garb_prop_t, -1 for
// none), and that longhand's value at its first and last keyframe as
// getComputedStyle writes one — only for an element that ticks, whose
// keyframes the layout resolved ("" else); and the element's clock: the
// time its style is at and its next phase edge (for an element that does
// not tick, the layout's time and none: INFINITY), and the tree's layout
// time and last tick, all on the page's clock in milliseconds.
typedef struct {
    bool script, transition;
    flow_name_t name;
    flow_animation_t timing;
    bool held;
    double local_ms;
    int32_t nprops, prop, nframes;
    char first[64], last[64];
    double at, edge;
    uint64_t now_ms, tick_ms;
} flow_motion_anim_t;
// False past the element's animations, or the tree's list.
bool flow_motion_describe(const flow_tree_t *tree, const flow_env_t *env, int32_t entry, int32_t anim,
                          flow_motion_anim_t *out);
// The page's ticking animations moved to `now`, which is no earlier than
// the tree's last tick or its layout (PILE3.md § Animations in place, A
// tick): each element's style rewritten, its transform frames remade and
// the ink of its shadows grown. `mark`, when not NULL, is handed what each
// element that changed painted before the tick and what it paints after,
// in page coordinates at `scroll`, with the box that paints it (spread by
// the filters it is drawn through and taken out through every matrix with
// what the warp reads past it: flow.c § WHAT A CHANGE PAINTS, WHERE THE
// PAGE SHOWS IT) — and an
// empty rectangle for the element whose background the canvas may take,
// whatever its boxes reach, since the canvas paints the view wherever its
// box is — and
// `*moved` (when not NULL) says whether a frame changed. False when the
// tick is not taken — its lists found no room in what the layout's budget
// left them, or no memory — and the tree is as the last tick left it: lay
// the page out instead.
bool flow_motion_tick(flow_tree_t *tree, uint64_t now, flow_point_t scroll,
                      void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                      bool *moved);
// What `box` of `tree` paints when what it draws changes and its place does
// not, handed to `mark` in page coordinates at `scroll` as a tick's marks
// are: its overflow grown by its ink and cut to its clip, spread by every
// filter it is drawn through and taken out through every matrix
// (flow.c § WHAT A CHANGE PAINTS, WHERE THE PAGE SHOWS IT). Nothing for a
// box not painted. For a host that draws into a box itself (a text field's
// widget), so its edit marks what the page shows of it.
void flow_box_marks(const flow_tree_t *tree, const flow_box_t *box, flow_point_t scroll,
                    void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx);
// Each element the tree's last taken tick (flow_motion_tick) changed,
// handed to `each` once per longhand its animations set (`prop`, a
// garb_prop_t), with its node and its pseudo-element (a garb_pseudo_t, 0
// for the element itself), each element's longhands together: what a
// record names a tick by, the longhands included, which no mark says.
void flow_motion_ticked(const flow_tree_t *tree,
                        void (*each)(void *ctx, const os64_html_node_t *node, uint8_t pseudo, int32_t prop),
                        void *ctx);
// What a layout made for the page's animations alone changed between the
// tree on screen (`was`) and the one laid out to replace it (`now`), both
// alive (YONDER_PERF.md § perf-4): when the two are the same boxes laid out
// alike, and every value that changed is drawn where its element draws (the
// in-place class and the tick set), `mark` is handed, from each tree in
// turn, what each changed element paints — as flow_motion_tick hands a
// tick's, except that an inline element is marked by the block holding its
// pieces, its text and any block split out of it — and each box drawn
// outside it that takes from it what changed,
// in page coordinates at `scroll`; true. An element no box stands for, nor
// any inside it (a select's options, what is under `display: none`), shows
// nothing of what changed and is passed over. False when they cannot be
// bounded so — then repaint the whole view — and `*said` (when not NULL)
// names why (flow_parts_why_t), with the element and the property that
// refused when one did. Both
// trees must be the page's at one width, zoom and cascade; what else the
// page changed is the caller's to have marked.
typedef enum {
    FLOW_PARTS_MARKED,          // the parts were handed to `mark`, or nothing changed
    FLOW_PARTS_INCOMPLETE,      // a tree's layout stopped short
    FLOW_PARTS_ANIMATED,        // the trees animate other elements
    FLOW_PARTS_LAYERS,          // the boxes are painted in other layers or stacked otherwise
    FLOW_PARTS_SCROLLED,        // a box scrolls to another place
    FLOW_PARTS_MOVED,           // a box is laid out otherwise: placed, sized, cut, added or gone
    FLOW_PARTS_PLACED,          // a value changed that a layout places
    FLOW_PARTS_NO_BOX,          // a changed element makes no box of its own
    FLOW_PARTS_CANVAS,          // the canvas may take a changed element's background
    FLOW_PARTS_DEEP,            // stacked boxes nested so deep that finding which take the
                                // change would cost more than the repaint
    FLOW_PARTS_MEMORY,          // no memory
    FLOW_PARTS_LONG,            // flow_change_parts: trees too big to compare for less than
                                // the repaint
    FLOW_PARTS_COUNT
} flow_parts_why_t;
typedef struct {
    flow_parts_why_t why;
    // What refused. MOVED: the node of the first box laid out otherwise,
    // or of its nearest ancestor that has one (an anonymous box's is the
    // element holding it), which may be a text; SCROLLED: the scroller's;
    // PLACED, NO_BOX, CANVAS: the changed element. NULL for the others,
    // and for MOVED when the trees differ only in how many scrollers they
    // have.
    const os64_html_node_t *node;
    int32_t prop;               // PLACED: the garb_prop_t a layout places; -1 otherwise
} flow_parts_said_t;
bool flow_layout_parts(const flow_tree_t *was, const flow_tree_t *now, flow_point_t scroll,
                       void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                       flow_parts_said_t *said);
// The parts of the view a script's change painted, between the tree that
// was shown (`was`) and the tree laid out after it (`now`), of one
// document at one width, zoom and cascade environment, handed to `mark`
// in page coordinates at `scroll` as flow_layout_parts hands them
// (LAYOUT_NEEDS_N3.md § 3 B). True when they were; false, with why in
// `said`, for the whole view. Over-marking is its error's direction: what
// it cannot account for refuses.
//
// - The trees must paint the same layers, scroll alike, and reach as far:
//   the page's extent and each scroller's range (LAYERS, SCROLLED, MOVED).
// - Walked together, each pair of boxes placed alike in itself is
//   compared by what it draws from the tree: its whole style, its
//   decorations, and a text's or marker's bytes and the glyphs its run
//   places, font by font. One that differs marks its element. What a replaced box draws from the document (a picture,
//   an svg's shapes) is the caller's `touched` to name.
// - A pair whose children differ (another list, one of them empty, or a
//   child placed otherwise) is marked by its own reach in each tree and not
//   gone into, when everything inside both is in its frame, in flow and in
//   no layer of its own; otherwise MOVED.
// - An element with no box in either tree whose style differs marks the
//   replaced box that draws it, if one does; NO_BOX when an svg element is
//   one another svg may draw through a reference, or sits in an svg that
//   draws nothing itself (a sprite sheet's), since what draws it then is
//   not bounded.
// - A walk past its bound is LONG.
// - `touched` (`ntouched` elements) are what the script changed that no
//   style says, the face's to name (an attribute a box draws from): each
//   marks its boxes, or the replaced box that draws it.
// - A changed element the canvas may take a background from is CANVAS.
bool flow_change_parts(const flow_tree_t *was, const flow_tree_t *now, flow_point_t scroll,
                       const os64_html_node_t *const *touched, int32_t ntouched,
                       void (*mark)(void *ctx, const flow_box_t *box, os64_gui_rect_t r), void *ctx,
                       flow_parts_said_t *said);
// Whether an animation of the tree, wherever its element is, still has a
// change to show after the tree's time (flow_env_t.now_ms): one running,
// or waiting out its delay — not one paused, over, or of nothing that can
// show.
bool flow_motion_pending(const flow_tree_t *tree);
// flow_motion_pending of one half, wherever its element is: a change for a
// tick to show (`ticks`; flow_motion_tick_due's) or for a layout
// (flow_motion_due's).
bool flow_motion_pending_in(const flow_tree_t *tree, bool ticks);
// Whether an element of the tree shows a transition short of its end, one
// whose clock has passed it since among them, or with `ticks` one of an
// element whose motion ticks: what a layout that finishes them
// (flow_env_t.transitions_finish, ticks_stopped) leaves none of.
bool flow_transitions_shown(const flow_tree_t *tree, bool ticks);
// Whether the layout that made `tree` ended a transition because its
// flow_env_t said to (animations_off, transitions_finish, ticks_stopped):
// one carried, pending or running, or a new one born finished. With
// `ticks`, one that `ticks_stopped` ends whatever else said so: in a layout
// told of it, a transition of an element whose motion ticks. The answer is
// in the timeline that layout built, so it is asked before the tree is
// shown (flow_timeline_commit), and is false after.
bool flow_transitions_ended(const flow_tree_t *tree, bool ticks);

// The root box: the html element's. NULL for a page with nothing to lay out.
const flow_box_t *flow_root(const flow_tree_t *tree);

// What to add to a box's coordinates to have those it is PAINTED in: the
// scroll, for a box in a fixed subtree, the push of each sticky box it
// moves with at that scroll (CSS Position 3 § 3.4), less the scroll
// position of each scroll container whose content it is in, and each
// translation's move, else nothing — out to the nearest box DRAWN THROUGH
// its matrix (flow_box_through), whose own coordinates everything in it is
// painted in. Outside every such box they are document coordinates.
flow_point_t flow_box_doc_offset(const flow_box_t *box, flow_point_t scroll);
// Its offset with every transform left out — the scroll under a fixed
// box, sticky pushes, scroll positions taken back — as LAYOUT geometry sees
// a box: offsetLeft and offsetTop do not move with a transform (CSSOM
// View), only getBoundingClientRect does.
flow_point_t flow_box_layout_offset(const flow_box_t *box, flow_point_t scroll);
// Where a box IS, in document coordinates: its border box moved by its
// offset, and inside a drawn-through box the bounds of its four corners
// taken out through every matrix (CSSOM View's rect of a transformed box).
os64_gui_rect_t flow_box_doc_rect(const flow_box_t *box, flow_point_t scroll);
// The same for any rect `local` in the box's own coordinates (its rect's):
// its padding box, say, taken out through the same offset and matrices, so
// an inset is the painted one and not the layout's.
os64_gui_rect_t flow_box_doc_rect_of(const flow_box_t *box, os64_gui_rect_t local, flow_point_t scroll);
// The document point (x, y) in `box`'s own coordinates — its rect's — taken
// in through every drawn-through box it is in: false where a matrix cannot
// be undone (a scale of 0).
bool flow_box_point(const flow_box_t *box, flow_point_t scroll, int32_t x, int32_t y,
                    flow_point_t *out);
// The map from `box`'s own coordinates (its rect's) to the document's that
// flow_box_doc_rect_of takes a rect's corners through, as one matrix, x' =
// m[0] x + m[2] y + m[4], y' = m[1] x + m[3] y + m[5]: false where it
// passes a double's range.
bool flow_box_doc_map(const flow_box_t *box, flow_point_t scroll, double m[6]);
// A box DRAWN THROUGH its matrix (PILE3.md § Transforms, the painter): a
// flat transform that does more than translate. Everything it paints is
// painted in its own coordinates and laid onto the coordinates the group
// it sits in is painted in through `m`, x' = m[0] x + m[2] y + m[4], y' =
// m[1] x + m[3] y + m[5]; `clip`, when not NULL, is what clips it from
// outside, in those outer coordinates (when nothing does, the plane as far
// as half a 32-bit coordinate reaches: the numeric contract, PILE3.md §
// Transforms, the painter, Booked),
// and `upright`, when not NULL, where its own coordinates go to draw it
// upright instead, moved — a face that cannot lay it through. False for
// any other box.
bool flow_box_through(const flow_box_t *box, flow_point_t scroll, double m[6],
                      os64_gui_rect_t *clip, flow_point_t *upright);
// How far a shadow's blur reaches past its shape, in pixels: the painter
// blurs a shadow with three box blurs of radius blur / 2, which reach
// 3 (blur / 2) and no further — nothing at all when blur / 2 is 0 — so a
// group's bounds and the painter agree on what a shadow covers.
int32_t flow_shadow_blur_reach(int32_t blur);
// How far past what it paints a box's `filter` draws, on each side in
// CSS's side order, into `out`: each blur's reach, and each drop shadow's
// beyond what came before it, cast by its offsets — what the painter
// spreads, its blurs held at FLOW_FILTER_BLUR_MAX, so a group's bounds and
// the painter agree. All 0 for none, for a list holding a URL, which
// draws unfiltered, and where a filter is not drawn (a plain inline's
// pieces; an atom's is drawn, whatever its display says).
// Mirrored (top for bottom, left for right) it is how far from outside a
// rect what the filter draws in it can come from.
void flow_filter_reach(const flow_box_t *box, int32_t out[4]);
// The same for any list, `n` functions of `list` — a `backdrop-filter`'s —
// whatever box it is on: 0 for a list holding a URL.
void flow_filter_list_reach(const flow_filter_t *list, int32_t n, int32_t out[4]);
// A repaint `r` (page coordinates at `scroll`) joined with all that each
// stacked box with a `backdrop-filter` paints — its overflow and its ink,
// its shadows too — when its border box, grown by its list's reach
// mirrored, meets `r` or anything already joined, until nothing more
// joins: so the box is drawn again whole (FILTER.md § 7), its backdrop
// blurring what lies that far outside any pixel that changed, a box drawn
// again being a change too. `r` itself when none does. The root's is not
// drawn.
os64_gui_rect_t flow_backdrop_damage(const flow_tree_t *tree, os64_gui_rect_t r, flow_point_t scroll);
// Whether an outer box shadow of `box` casts anything: its shape, the
// border box grown by its spread, is not empty. One a negative spread
// collapses is drawn nowhere, however far its blur or offset would reach.
bool flow_shadow_casts(const flow_box_t *box, const flow_shadow_t *sh);
// Whether a list marker of this style is drawn as a shape — a disc, a
// circle, a square — rather than as its text: the painter's choice, and
// what a marker's ink and text shadows follow.
bool flow_marker_is_shape(const flow_style_t *s);
// Where the painter draws a text box's decoration `line`
// (FLOW_DECORATION_UNDERLINE or _LINE_THROUGH): across the box, a
// sixteenth of its font size thick and at least a pixel, the underline
// that far below the baseline, the line-through three tenths of the size
// above it. A small font puts it past the line box, which is why a group's
// bounds ask too.
os64_gui_rect_t flow_decoration_rect(const flow_box_t *box, uint32_t line);
// Where the painter draws a box's outline (CSS UI 4 § 3): its border box
// grown on every side by the outline's offset and then its width, the
// outline the ring between that and the border box grown by the offset
// alone — or, where a negative offset would make it smaller, twice the
// width each way, about the box's middle (§ 3.5). An inline box's piece
// has a ring of its own, round the piece; one ring round all of an inline
// box's pieces is booked (DEBTS). False for a box that draws none: no
// width, a style of none, or a box that paints no frame of its own and is
// no inline box's piece (a text, a line, a marker).
bool flow_outline_rect(const flow_box_t *box, os64_gui_rect_t *out);

// `outline-style: auto` as a painter draws it (FOCUS.md § 6): Chrome's
// focus ring, two tones, a `dark` ring in the outline's colour with a
// `light` ring of white outside it, 2px and 1px at the zoom `tree` was
// laid out at (flow_env_t.zoom, 0 for 100%), in device pixels: the zoom
// the box's ink is measured at, so a painter asking the tree for the ring
// paints it inside that ink whatever zoom its own view has. `at` is the
// dark ring's outer edge: the border box on a text field (a control with a field
// look), the outline's rect (flow_outline_rect) on anything else, pushed
// out to lie wholly outside the border box on a replaced control whose
// widget is drawn over its box. `extent` is `at` grown by the light ring:
// every pixel the ring paints. False for a box with no `auto` outline.
typedef struct {
    os64_gui_rect_t at, extent;
    int32_t dark, light;
} flow_focus_ring_t;
bool flow_focus_ring(const flow_tree_t *tree, const flow_box_t *box, flow_focus_ring_t *out);
// Every pixel `box`'s outline paints in `tree`: the focus ring's extent
// for `auto`, flow_outline_rect's rect for any other style. What a box's
// ink, and a walk for the outlines a view meets, measure; false for a box
// that draws none.
bool flow_outline_ink(const flow_tree_t *tree, const flow_box_t *box, os64_gui_rect_t *out);

// Where a LINE of a block with an ellipsis (flow_box_t.ellipsis) ends in
// it (CSS Overflow 4 § 4.1), in the line's coordinates: off when the
// line's content does not pass the block's end edge — where the block's
// scroll shows it, so content scrolled into view is not ellipsed —
// pre-wrap spaces that hang there not counting, or when the block's
// `text-overflow` does not ask for the ellipsis. On, `limit` is the end
// edge less the ellipsis, and the ellipsis starts at `at`, where what is
// kept ends (flow_line_cut_keeps says what is). The line a line clamp
// ends at (flow_box_t.line_clamp_end) is on whenever it has content: its
// ellipsis follows its content where there is room for it before
// `limit`, and cuts it as any other line's does where there is not. A line that would keep
// nothing keeps its first character or atom, clipped rather than
// ellipsed: `limit` is then where that ends, and `at` follows it. Linear
// in the line's boxes, so a caller asking for many boxes keeps the answer
// (flow_cut_memo_t).
typedef struct {
    bool on;
    int64_t limit, at;
} flow_line_cut_t;
flow_line_cut_t flow_line_cut(const flow_tree_t *tree, const flow_box_t *line);
// THE ONE PLACE THE KEEP RULE IS WRITTEN, read by both doors — yonder's
// painter draws only what is kept, and flow_hit hits only that: whether
// any of `piece`, a box on a line cut as `cut` says, is kept, and up to
// where (`*to`, in the line's coordinates). An atom or a marker is kept
// whole when it ends by `limit` and not at all otherwise; a text keeps its
// characters that end by `limit`; an inline box's piece is kept up to
// `at`; anything ending by `limit` is kept whole. Nothing of a piece is
// kept when `*to` is not past its left edge.
bool flow_line_cut_keeps(const flow_line_cut_t *cut, const flow_box_t *piece, int64_t *to);
// The cuts of lines asked for in one paint or one hit, keyed by the line:
// a table that grows, so each line's cut is worked once however its boxes
// are asked — in tree order or in any order of layers. `worked` counts the
// cuts worked. Out of memory to grow, a cut not kept is worked each time it
// is asked. One for each caller and each paint or hit; opened over the
// tree whose scroll positions the cuts read, and closed after.
typedef struct {
    const flow_box_t *line;
    flow_line_cut_t cut;
} flow_cut_slot_t;
typedef struct {
    const flow_tree_t *tree;
    flow_cut_slot_t *slot, own[16];
    uint32_t cap, n;
    uint64_t worked;
} flow_cut_memo_t;
void flow_cut_memo_open(flow_cut_memo_t *memo, const flow_tree_t *tree);
void flow_cut_memo_close(flow_cut_memo_t *memo);
flow_line_cut_t flow_cut_memo_get(flow_cut_memo_t *memo, const flow_box_t *line);
// Whether `box`, or a box it is inside, is a piece of a cut line of which
// nothing is kept (flow_line_cut_keeps): then nothing of `box` is drawn or
// hit — an atom past the limit with everything in it, and a box positioned
// or stacked out of such a piece. Its depth in lines, each cut once per
// memo.
bool flow_box_cut_away(flow_cut_memo_t *memo, const flow_box_t *box);
// The square a shape marker (flow_marker_is_shape) is drawn in: a third of
// its font size across and at least 3 pixels, centred in the box less a
// quarter of the size at its end, on the height a line-through takes.
os64_gui_rect_t flow_marker_shape_rect(const flow_box_t *box);
// The text a background of `box` clipped to its text (`background-clip:
// text`, Backgrounds 4 § 2.8) is cut to: hands `visit` each TEXT box it
// holds, and each LINE of a block with an ellipsis (flow_box_t.ellipsis),
// whose ellipsis is text it holds too, in tree order. A box's own text and its in-flow and floated
// descendants' — a relatively positioned one's too — but not a marker's,
// nor an absolutely positioned or fixed descendant's, nor a transformed
// one's, nor anything in those (Chrome's answers, PILE3.md § The text
// clip). For a SPAN piece, the text on its own line that its element
// holds (in the flat tree, so `tree` is the one `box` is from). The
// decorations drawn with each are the text's too; where each is drawn is
// the painter's.
void flow_visit_text_clip(const flow_tree_t *tree, const flow_box_t *box,
                          void (*visit)(void *ctx, const flow_box_t *text), void *ctx);
// Such a matrix undone: false when it cannot be — its 2x2 part has no
// inverse, or that inverse is not a finite double. Its determinant, and
// the determinants its translation is worked from, are worked so neither a
// double's range nor cancellation loses them, so a matrix
// huge, tiny, lopsided or nearly singular comes back when its inverse is
// finite: whatever the face lays through a matrix it undoes here, so
// painting, laying and hits agree on what can be undone.
bool flow_affine_invert(const double m[6], double inv[6]);
// A rect sent through such a matrix: the whole pixels holding its four
// corners, a whole pixel within a millionth being that pixel. And taken
// back through it: what of the coordinates inside lands in `r` outside —
// empty when `m` cannot be undone.
os64_gui_rect_t flow_affine_rect(const double m[6], os64_gui_rect_t r);
os64_gui_rect_t flow_affine_rect_back(const double m[6], os64_gui_rect_t r);
// The sheet a group of `bounds` drawn through `m` is laid through when
// `view` is what shows of the page around it: its bounds met with the view
// taken back through the matrix, a pixel wider all round, since a bilinear
// sample at the view's edge mixes the source pixel beyond; nothing when no
// pixel of its bounds shows. The painter asks for this sheet and
// flow_paint_asks bounds it, through this one function.
os64_gui_rect_t flow_through_sheet(os64_gui_rect_t bounds, const double m[6], os64_gui_rect_t view);
// What its corners' radii come to, in whole pixels, in flow_style_t's
// corner order, horizontal then vertical: a percentage of its border box,
// and every one scaled down by one factor when the radii along any side
// would together be longer than it — the radii as written, so a corner
// keeps its shape (Backgrounds 3 § 5.5). All 0 for square corners.
void flow_box_radii(const flow_box_t *box, int32_t radii[4][2]);
// A style's background layers: how many, and layer `i` (0 the top) put
// together from its properties' lists, each repeated to the images' count.
int32_t flow_background_layers(const flow_style_t *s);
flow_layer_t flow_background_layer(const flow_style_t *s, int32_t i);
// Whether any layer has a picture or a gradient from the page's sheets.
bool flow_background_has_image(const flow_style_t *s);
// A style's mask layers, as its background layers: how many, and layer
// `i` (0 the top). A layer with no image is a transparent one (Masking 1
// § 7.1).
int32_t flow_mask_layers(const flow_style_t *s);
flow_mask_layer_t flow_mask_layer(const flow_style_t *s, int32_t i);
// Whether a box's mask is granted: a layer has a picture or a gradient,
// and the box is no plain inline's piece (an atom never is, a picture's
// display `inline` though it is).
bool flow_masked(const flow_box_t *box);
// Its clip, meaningful when `clipped`: its own, met with what clips each
// frame it is in from outside that frame, each where its own frame is — in
// the coordinates it is painted in, out to its drawn-through box, whose own
// clip flow_box_through hands the face.
os64_gui_rect_t flow_box_doc_clip(const flow_box_t *box, flow_point_t scroll);

// ── Scroll containers (CSS Overflow 3 § 2.2; PILE3.md § Scrolling boxes) ─
//
// A scroll container's SCROLL POSITION is the one thing a face may change
// in a laid-out tree: how far its content is scrolled, which every rect
// and clip above, flow_visit and flow_hit answer by. Each starts at 0,0,
// and a new layout starts them all again, so a face that keeps them
// across one sets them again on the new tree, by node.

// The scroll containers, in tree order, each once.
int32_t flow_nscrollers(const flow_tree_t *tree);
const flow_box_t *flow_scroller(const flow_tree_t *tree, int32_t i);
// How far it can be scrolled on each axis: as far as its scrollable
// overflow reaches past its padding box — its content's overflow rects,
// what can be seen of the positioned boxes it moves (cut by the clips
// between them and it, through sticky boxes), and its own end padding past
// what is in its flow — or 0 where nothing reaches past.
flow_point_t flow_scroll_range(const flow_tree_t *tree, int32_t i);
flow_point_t flow_scroll_at(const flow_tree_t *tree, int32_t i);
// Scrolls it to `at`, held to [0, range] on each axis; answers where it
// went.
flow_point_t flow_scroll_set(flow_tree_t *tree, int32_t i, flow_point_t at);
// The scroll container `node` makes, or -1: what a face that keeps a
// position by element finds again in a new layout. Not flow_box_for's
// answer, which for an inline-block is the atom on the line and not the
// container under it. Never a scroller its ::before or ::after made.
int32_t flow_scroller_for(const flow_tree_t *tree, const os64_html_node_t *node);
// Scrolls every scroll container `box` is in so that `box` shows, innermost
// first, each asked to show `box` itself where the containers inside have
// moved it (CSSOM View's scroll-into-view walk), never the container inside
// it: its top at the container's top (a fragment's block start), and across
// as little as shows it (inline nearest), its left edge winning when it is
// wider than the view — as Firefox and Chrome reveal a fragment. Each is
// held to its range; the page's own scroll is the face's.
void flow_scroll_reveal(flow_tree_t *tree, const flow_box_t *box);
// Where an edge of what is revealed goes in what holds it, on one axis
// (CSSOM View's ScrollLogicalPosition; the block axis is y and the inline
// axis x, as libflow lays out horizontal-tb left to right).
typedef enum { FLOW_REVEAL_START, FLOW_REVEAL_CENTER, FLOW_REVEAL_END, FLOW_REVEAL_NEAREST } flow_reveal_align_t;
// The scroll position, on one axis, that shows the span b0..b1 of a
// container's content in its view of `view` from `at`, aligned by `how`
// (CSSOM View's "determine the scroll-into-view position"): START puts b0
// at the view's start, END b1 at its end, CENTER the span's middle at the
// view's; NEAREST leaves a span that shows, or that covers the whole view,
// where it is, and otherwise aligns the edge that is out when the span
// fits and the other edge when it does not. Not held to any range.
int64_t flow_reveal_axis(int64_t at, int64_t view, int64_t b0, int64_t b1, flow_reveal_align_t how);
// flow_scroll_reveal's walk with an alignment on each axis
// (Element.scrollIntoView), showing `within` (a rectangle in `box`'s border
// box, from its top left; NULL for the whole box): every scroll container
// `box` is in, innermost first, each asked to show it where the ones inside
// have moved it, each held to its range; with `nearest`, the innermost
// alone (scrollIntoView's `container: "nearest"`). The page's own scroll
// is the face's, by flow_reveal_axis over where the walk left the box.
void flow_scroll_reveal_aligned(flow_tree_t *tree, const flow_box_t *box, const os64_gui_rect_t *within,
                                flow_reveal_align_t block, flow_reveal_align_t inline_axis, bool nearest);
// The innermost scroll container whose scrolling moves `box`, or -1: its
// containing blocks', which a scroll container's own box is not — asked of
// one, this answers the container it is in. A wheel goes here when it is
// over a box the pointer reaches and that container can move no further.
int32_t flow_box_scroller(const flow_box_t *box);

// Whether the pointer cannot reach `box` at this scroll: a hit at its
// centre answers something that is neither it nor inside it — a box
// painted over it, or nothing, since it is hidden or lets the pointer
// through itself. A box covers only where it draws: the hit passes a box
// that draws nothing of its own at the centre — one of opacity 0
// (`unpainted`), or one whose background is transparent, inside its
// borders and clear of its inset shadows and its outline — unless it is
// `box` or inside it. A face that draws live
// widgets over the page draws a control's exactly when this is false
// (POSITION.md, ruling 9 and its amendment): a text field under a fixed
// header must not draw over the header and take its click, while a
// floating label or an icon in a field's corner, which the pointer passes
// or does not reach at the centre, and an outline laid over the whole
// field, drawn at its edges or not at all, which a page's script answers
// by focusing the field, leave the field usable.
bool flow_box_covered(const flow_tree_t *tree, const flow_box_t *box, flow_point_t scroll);
// The same question at (`x`, `y`) in document coordinates rather than at
// the box's centre, for a widget that covers only part of its box (a
// video's player, the strip along its bottom).
bool flow_box_covered_at(const flow_tree_t *tree, const flow_box_t *box, int32_t x, int32_t y, flow_point_t scroll);
// The same question while only `top` and what is inside it are there (the
// Fullscreen API's top layer, flow_hit_within): a box outside `top` is
// covered, and one inside it is covered only by what is inside it too.
bool flow_box_covered_within(const flow_tree_t *tree, const flow_box_t *box, int32_t x, int32_t y,
                             flow_point_t scroll, const flow_box_t *top);

// Every box that meets `viewport` but the LINE boxes, which paint nothing of
// their own (flow_hit can still answer one) — except a line of a box with
// an ellipsis (flow_box_t.ellipsis), handed over after its pieces, which
// may end in it — and the unpainted ones, in
// painting order (CSS 2.1 Appendix E): each stacking context's own
// background, then its members of negative z-index, then its own content —
// the block-level boxes, their backgrounds and borders, then the inline
// content, spans before the text they sit behind, an atom's own content
// where the atom is, its stacked boxes skipped — then its members of
// z-index auto or 0 in tree order, then the positive ones, lowest first;
// a member that is a context painted whole in its turn, and one that is
// not painted by the same two walks over its own subtree. The root is the
// first context. A scroll container's content is walked where its scroll
// moves it. Pruned on OVERFLOW rects: a subtree off the
// viewport costs one test, and a box that meets it costs a test for each
// of its children, lines included. `viewport` is in document coordinates
// and `scroll` is where the page is scrolled to: the rect a face paints is
// often only the view's dirty part, from which the scroll cannot be told,
// and a fixed box meets it wherever the scroll puts it.
void flow_visit(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                void (*visit)(void *ctx, const flow_box_t *box), void *ctx);

// The same walk, told where each GROUP is: a stacking context painted below
// full opacity (flow_style_t.opacity), drawn through its matrix
// (flow_box_through), filtered (flow_style_t.filter), masked
// (flow_masked), or blended by a mode other than normal
// (flow_style_t.mix_blend), the root's included — one group when it is
// more than one.
// `open` comes before the group's first box and `close` after its last,
// groups nesting; `bounds` holds at least everything the group paints
// (the bounds contract, PILE3.md § Transforms, the painter, Booked), in the coordinates it is painted in at
// this scroll — its own boxes' overflow rects and its members', each
// where its frame puts it, grown by its `ink` and cut to its clip, a
// drawn-through group inside counted through its matrix and cut to its
// clip, and all of it grown by what the group's filter spreads
// (flow_filter_reach) and, when it is masked, cut to its border box unless
// a mask layer is cut to no box (Masking 1 § 7.5) — so a face
// can composite it whole: everything inside painted as usual, then the
// group laid over what was under it at its opacity (CSS Color 4 § 3.2),
// through its matrix. Inside a drawn-through group the walk culls against
// the viewport taken back through the matrices, and where the face would
// draw it upright instead, so a face that refuses to lay it loses nothing;
// inside a filtered one, against the view grown by how far from outside
// it what the filter draws in it can come — flow_filter_reach mirrored —
// so a box whose blur or shadow reaches into the view is painted.
// A face that blends nothing
// may leave `open` and `close` NULL, which is flow_visit.
// `outline`, when not NULL, is handed each box that draws an outline
// (flow_outline_rect) and meets the viewport, LAST in its stacking context
// — after every box painted in it, before the context's group closes
// (CSS 2.1 Appendix E, step 10) — once there and never through `visit`:
// an outline is painted over everything of its context, its own content
// included.
// `inside`, when not NULL, is asked of each drawn-through group right
// after its `open`, how the walk culls inside it, to the depth the walk
// keeps views (past it nothing is culled): against the view taken back
// as above; not at all, for a face that paints the whole group to keep
// it between paints; or wholly, for one laying what it kept or painting
// nothing of the group — the opens and closes of the groups inside still
// come, and nothing else.
// `scratch`, when not NULL, is where a walk with an `open` works out every
// group's bounds; when NULL, busy with a walk this one runs inside, or
// unable to grow, the walk allocates storage of its own and frees it at
// its end.
typedef enum {
    FLOW_INSIDE_VIEW = 0,
    FLOW_INSIDE_ALL,
    FLOW_INSIDE_NONE,
} flow_inside_t;
// Storage a group walk keeps between walks (flow_visitor_t.scratch), so
// that a face painting one document many times allocates for its groups'
// bounds only when the document's layers outgrow it. Zeroed is empty;
// flow_walk_scratch_release frees what it holds. A face keeps one per
// document it paints, since one document's walk may run inside another's
// (a frame's, from its parent's paint); a walk handed a scratch another
// walk is using finds it `busy` and allocates its own.
typedef struct {
    void *bounds;                   // a rect for each layer
    void *open;                     // the stack of open groups, a slot for each layer
    int32_t cap;                    // layers each holds
    bool busy;                      // a walk is using it
} flow_walk_scratch_t;
void flow_walk_scratch_release(flow_walk_scratch_t *s);
typedef struct {
    void (*visit)(void *ctx, const flow_box_t *box);
    void (*open)(void *ctx, const flow_box_t *box, os64_gui_rect_t bounds);
    void (*close)(void *ctx, const flow_box_t *box);
    void *ctx;
    void (*outline)(void *ctx, const flow_box_t *box);
    flow_inside_t (*inside)(void *ctx, const flow_box_t *box);
    flow_walk_scratch_t *scratch;
} flow_visitor_t;

void flow_visit_groups(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                       const flow_visitor_t *visitor);

// The same walk for a face that will draw `from` over everything before it
// (a cover, VIDEO.md § 5, The paint beneath the picture): nothing emitted
// before `from` itself is handed over. Every part of the paint order
// before the one that paints `from` (flow_paint_path) is culled as a part
// outside the view is; a group's open and close come exactly when they
// span that part — the groups `from` is handed over inside, when it is —
// with the open's bounds the group's whole, and every other group before
// it is culled whole, its opens, closes and boxes alike; inside the part
// that paints it, no box is handed over until `from` is. From there the
// walk is flow_visit_groups'. Whether `from` was handed over is written to
// `*found` (when not NULL): a face told false has drawn only what came
// after a box it never saw, the spanning groups' opens and closes among
// it.
void flow_visit_groups_from(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                            const flow_visitor_t *visitor, const flow_box_t *from, bool *found);

// The groups that hold `box` in the paint order — those whose open comes
// before the part that paints it and whose close after — outermost first,
// at most `cap` of them written to `out`; the count, or -1 when no part
// paints it (no tree, or a box of none). The part that paints a box is of
// its nearest stacked ancestor, or of itself when it is stacked, or of the
// root: that box's whole walk, or, where members of negative z-index split
// it, its own background and borders for the box itself and the rest of it
// for a box inside.
int32_t flow_paint_path(const flow_tree_t *tree, const flow_box_t *box, const flow_box_t **out, int32_t cap);

// What a paint of `viewport` at `scroll`, or of a part of it, can ask of a
// face at most, worked through the views the walk keeps (which hold the
// painter's at every depth): each layer grows the view inside it by what
// its filter spreads, and a group drawn through a matrix takes in the view
// taken back through it, so a group under a filtered one is counted with
// the grown view. Each view only grows with the viewport, so the
// viewport's answer bounds a part's. Inside a group drawn through a matrix
// a group counts its bounds whole.
//
// flow_layer_area_bound: at least as many pixels as any such paint can
// charge the budget for layers and backdrops — each group that may take a
// layer (a filter, a mask, a blend other than normal), what shows of its
// bounds met with the view inside it, once and once a mask layer; each box
// with a backdrop filter, its part in the view. A face whose budget holds
// it refuses no layer in any such paint.
//
// flow_sheets_fit: whether every sheet such a paint could ask for keeps
// within its limits — the sheet a group drawn through a matrix is laid
// through (its bounds met with the view taken back through the matrix, a
// pixel wider), at most `through_side` a side and `through_pixels` in all; each layer, and
// each backdrop filter's part grown by its list's reach, at most
// `layer_side` and `layer_pixels`.
//
// flow_paint_asks: both in one walk against `limits`, true when the
// charge is within `budget` and every sheet within its limit; `out` says
// the charge, whether the sheets fit, and the first limit passed in paint
// order with the box that passed it (what of it was counted, its own
// charge for the budget, and whether it was counted inside a matrix), for
// a caller that says why it would not split or cover a paint.
//
// Together they are what lets a paint split into parts, or culled beneath a
// cover, decide every layer and sheet as the whole paint would (VIDEO.md
// § 5, The paint beneath the picture). Groups nested past 64 deep ask for
// more than any budget and fit no limit.
typedef struct {
    int64_t budget;                         // layers' and backdrops' pixels in all
    int32_t through_side;                   // a sheet a group is laid through: a side,
    int64_t through_pixels;                 // and in all
    int32_t layer_side;                     // a layer's sheet, or a backdrop's
    int64_t layer_pixels;
} flow_paint_limits_t;

typedef enum {
    FLOW_ASKS_WITHIN = 0,                   // no limit passed
    FLOW_ASKS_BUDGET,                       // the charge passed the budget at `box`
    FLOW_ASKS_THROUGH_SHEET,                // `box`'s sheet through its matrix
    FLOW_ASKS_LAYER_SHEET,                  // `box`'s layer
    FLOW_ASKS_BACKDROP_SHEET,               // `box`'s backdrop, grown by its reach
    FLOW_ASKS_DEEP,                         // `box` nested past the walk's depth
} flow_asks_over_t;

typedef struct {
    int64_t charge;
    bool sheets_fit;
    flow_asks_over_t over;
    const flow_box_t *box;
    os64_gui_rect_t rect;                   // the sheet, or the part charged
    int64_t box_charge;                     // its own charge, for the budget
    bool inside;                            // counted inside a matrix: its bounds whole
} flow_paint_asks_t;

int64_t flow_layer_area_bound(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll);
bool flow_sheets_fit(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll, int32_t through_side,
                     int64_t through_pixels, int32_t layer_side, int64_t layer_pixels);
bool flow_paint_asks(const flow_tree_t *tree, os64_gui_rect_t viewport, flow_point_t scroll,
                     const flow_paint_limits_t *limits, flow_paint_asks_t *out);

// The deepest box whose OWN rect holds (x, y), the last painted winning —
// the stacked boxes backwards, then the ordinary tree — whose clip holds
// the point, and that is drawn (`visibility: visible`) and not
// `pointer-events: none`; NULL for none. A scroll container's content is
// where its scroll moves it, and is not there outside its padding box.
// On a line cut by its block's ellipsis, what flow_line_cut_keeps does not
// keep is not there — the hidden tail of a kept piece either, and no box
// stacked out of a piece cut away (flow_box_cut_away); past the
// ellipsis's start the point is the block's, the ellipsis standing in no
// inline box. (x, y) is in document coordinates, the page scrolled to
// `scroll`. The face asks libpage what its node means, and a TEXT's run
// where in the text the pointer is (os64_text_hit).
// THE BOUND: a hit works the cut of a line at most once (a memo keyed by
// the line), and only of a line that holds the point or that a layer box
// holding the point is inside; each cut is linear in its line's boxes.
// flow_hit_counted answers the same and says, in `*cuts`, how many cuts
// it worked.
const flow_box_t *flow_hit(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll);
// The same, with only `top` and the boxes inside it there: a top layer's
// hit (the Fullscreen API's, VIDEO.md § 9), where nothing of the page
// outside the element takes the pointer, whatever it is stacked over.
// `top` is a stacked box (a fixed one is), so the walk keeps the stacked
// boxes inside it and leaves the rest out.
const flow_box_t *flow_hit_within(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll,
                                  const flow_box_t *top);
// The processed offset (`begin`'s units) of source byte `source` of a TEXT
// box's node's data, as white-space processing made it (RANGE.md § 7): the
// box's item's collapse replayed from where it began, under the box's own
// white-space mode; a byte before the item is the item's start. False for
// a box that is no TEXT box of a Text node (generated text indexes no
// node's data). The answer may fall outside the box: the caller clips it.
bool flow_text_processed(const flow_box_t *box, size_t source, uint32_t *processed);
const flow_box_t *flow_hit_counted(const flow_tree_t *tree, int32_t x, int32_t y, flow_point_t scroll,
                                   uint64_t *cuts);

// The box under (x, y), in document coordinates, among everything in the
// flow — relative boxes included, out-of-flow ones not — whatever is drawn
// over it, and whatever its `pointer-events`: a place, not a target. What a
// scroll position is a property of: a face that keeps a node in place
// across a new layout anchors on this, or it follows an overlay wherever
// the new layout puts it. It walks the whole in-flow tree: once per
// layout, not per pointer move.
const flow_box_t *flow_hit_in_flow(const flow_tree_t *tree, int32_t x, int32_t y);

// The positioned boxes (flow_box_t.positioned), each once, in the order
// their content is painted (flow_visit's).
int32_t flow_npositioned(const flow_tree_t *tree);
const flow_box_t *flow_positioned(const flow_tree_t *tree, int32_t i);

// A node's first box — where a fragment link scrolls to, where a control's
// widget goes; its own, never one its ::before or ::after made. NULL for a
// node with none (hidden, display none, or past where an incomplete layout
// stopped).
const flow_box_t *flow_box_for(const flow_tree_t *tree, const os64_html_node_t *node);
// The style pass 1 gave `element` in `tree`: what a reader of the style
// alone wants, with no box position (innerText's facts, yonder's
// script_text_style). NULL for a node with none: not an element, inside a
// `display: none` subtree (which pass 1 does not descend into), or not
// reached by the layout.
const flow_style_t *flow_style_for(const flow_tree_t *tree, const os64_html_node_t *element);
// The element whose box clips `node`'s box (POSITION.md: clips follow
// containing blocks): in the flow, its parent element; an absolute box's
// containing block, the nearest element that can contain one (a position
// other than static, a transform, a filter); a fixed box's, the nearest
// transformed or filtered one; the fullscreen element's, the viewport. NULL
// for the viewport, and for an element the layout styled nothing for. Walked to the top it is the chain
// Intersection Observer calls the containing block chain; a parent that
// is inline, or makes no box, is on it and clips nothing.
const os64_html_node_t *flow_clip_parent(const flow_tree_t *tree, const os64_html_node_t *node);
// Whether `box` cuts its content to its padding box on the x axis (else
// the y): an element's box whose `overflow` there is not visible, and not
// the viewport's — the root's, or the body's when the root's is visible
// (CSS Overflow 3 § 3.3). Never an inline's piece of a line, a text, or a
// box its ::before or ::after made.
bool flow_box_clips(const flow_box_t *box, bool x_axis);

// The pictures and the controls that have a box, in tree order, each once:
// PLACEMENT — where a picture that arrived is drawn (its box, or its alt
// text's first run when it is laid out as text), where a control's widget
// goes. A picture that takes no space (a missing one with `alt=""`) has no
// box and is not here, so what to FETCH is libpage's list
// (os64_page_image), which names every picture the page does.
int32_t flow_nimages(const flow_tree_t *tree);
const flow_box_t *flow_image(const flow_tree_t *tree, int32_t i);

// Whether a replaced box is sized by the page alone, so that what the
// oracle answers (flow_env_t.replaced_size) cannot change it: its style
// gives a width and a height in pixels, or one of them and an
// aspect-ratio of its own (not `auto <ratio>`, which a picture's ratio
// replaces); and, a flex item, its main size is given, its basis is not
// `content` and its main minimum is a length — else the flex algorithm
// reads the picture's own size. The rule the layout sizes by, for a face
// deciding whether an arrival needs a new layout: ask it of the element's
// box (flow_box_for), not of its attributes, which say what the page
// wrote and not what parsed. False for NULL.
bool flow_replaced_fixed(const flow_box_t *box);
int32_t flow_ncontrols(const flow_tree_t *tree);
const flow_box_t *flow_control(const flow_tree_t *tree, int32_t i);

// The laid-out tree as text, for the harness and a probe in the guest.
// Like snprintf: answers the length the whole dump needs, writes what fits.
int64_t flow_dump(const flow_tree_t *tree, char *out, size_t cap);

// ── Computed values (CSSOM § getComputedStyle) ──────────────────────────
//
// AN ELEMENT'S STYLE AS A SCRIPT READS IT: each of libgarb's properties
// (garb_prop_t, `prop` below) as its RESOLVED value — the computed value,
// but the used one for the properties CSSOM names when the element has a
// box (width and height, margins and padding, a positioned box's insets, a
// line height that is not `normal`, transform and transform-origin) — in
// CSS pixels, as the browsers serialise it (garb_css_number's numbers,
// rgb() and rgba() colours, keywords in lower case). An element pass 1 did
// not reach, one inside a `display: none` element, is styled for the
// asking with `env`, which must be the environment `tree` was laid out
// with, its cascade alive. A property libflow does not model is what the
// page's sheets declared for it, as libgarb writes a value, whole at any
// length: on the element, or on the ancestors its value comes from — an
// inherited property's nearest declaring one, and any property's parent
// through `inherit`, or `unset` (`revert`, `revert-layer`) on an inherited
// property — or its initial value, which is the property's own word or
// nothing. `url` resolves a url() a sheet wrote as the face fetches it; a
// url it leaves (NULL, or false) is written as the sheet wrote it.
typedef struct flow_computed flow_computed_t;
typedef struct {
    bool (*url)(void *ctx, const char *written, uint32_t len, int32_t sheet, char *out, size_t cap);
    void *ctx;
} flow_computed_options_t;
// NULL on no memory. The tree, the element and env's cascade outlive it;
// `options` is copied.
flow_computed_t *flow_computed_new(const flow_tree_t *tree, const flow_env_t *env,
                                   const os64_html_node_t *element,
                                   const flow_computed_options_t *options);
// Whether the element has a computed style: false for a node that is no
// element, or one not in the document's tree (detached, a template's).
bool flow_computed_styled(const flow_computed_t *c);
// Property `prop`'s resolved value, like snprintf: the length the whole
// text needs, what fits written. "" for an element with no style or a
// `prop` past the table.
size_t flow_computed_text(const flow_computed_t *c, int32_t prop, char *out, size_t cap);
void flow_computed_free(flow_computed_t *c);
// An easing as the computed style writes it (a keyword when it was one,
// else the function), like snprintf: the length the whole text needs,
// what fits written.
size_t flow_easing_text(const garb_easing_t *e, char *out, size_t cap);

#pragma GCC visibility pop

#endif
