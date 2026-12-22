# Forms paint: a text control in the page's paint order

A text field (`FW_TEXT`, every text-like input and `<textarea>`, and
`FW_PASSWORD`) is painted where its element falls in the page's paint
order, as other browsers paint it, and a press reaches it by the page's own
hit. The other kinds (check, button, select, file) and the media players
are still libui widgets painted over the page after it; they are the arc's
later slices (§ 5).

The kit's capture pages are `fp1` (rows A to I: a label over a focused
field, a translucent box over one, an ancestor's `overflow: hidden`, the
placeholder, disabled, readonly, the author's border, an opaque box over
part of one, a textarea), `fp2` (fp1's rows in an iframe) and the
transitions kit's `t12` (floating labels) and `t10` (fifteen styled fields),
each captured in Chrome 159.

## 1. Why a field is not a widget over the page

A libui widget is painted after the whole view (`paint_recursive` paints
`g.view`, then its siblings, the page's widgets among them), over its
whole rectangle, and takes every press inside it. A field drawn that way
lies over every box the page paints later (a floating label, an overlay),
is never cut by an ancestor's `overflow`, never fades with an opacity
group and is never blurred by a filter. The only lever the old design had
was to HIDE the widget when the hit at its centre found something else
(`page_covered`), all or nothing, which showed an empty well in place of a
covered field and its value, and left a field whose centre was free over
the box covering the rest of it, taking that box's clicks.

## 2. What other browsers do

A text control's border, background, text, placeholder, selection and
caret are part of the element's own painting (CSS 2.1 Appendix E):
- a later box that overlaps it paints over it, whatever its
  `pointer-events` (t12 rows 1 to 3; fp1 A, over a FOCUSED field, the label
  lying over the selection and the text; fp1 H);
- a translucent box blends over the field's text (fp1 B);
- ancestor clips cut it (fp1 C);
- the placeholder takes `::placeholder`'s colour (D), disabled is a pale
  field with grey text (E), readonly looks like any field (F), and the
  author's border, radius and background are used (G).

The pointer is a separate question: a press goes to whatever the hit test
finds at the point, the box over H's field, and the field under A's
`pointer-events: none` label.

## 3. The design: the widget painted in the page's order

**The paint.** The page's walk reaches the field's box in paint order and
calls the `control` hook (`pane_control`, then `glass_control`) with a
`Glass` per target. `glass_control` paints the field's widget into that
target at the box's border box, moved by the target's `dx`/`dy` and cut to
`glass_cut(gl, clip)`, through libui's `os64_ui_paint_widget_at`. Every
group verb works by changing those targets, so one rule covers each case:

| What the walk is inside | What the field does |
|---|---|
| a translation (a sliding card) | drawn upright at the field's place at this frame, with no wait for the widget's placement |
| a flat matrix (scale, rotate, skew) | painted upright on the group's two sheets and warped with the group, as the page's own text in it is; the widget's bounds are the warped corners' bounding box, so a click's caret and the text's scroll width are approximate until the group rests (DEBTS) |
| perspective or `matrix3d` | drawn upright, where the page draws everything in that group |
| `opacity` between 0 and 1 | painted between the group's open and close, so it fades with it |
| `opacity: 0` | not walked, not painted; the widget keeps its focus and keys, and a press still focuses it, as in Chrome |
| `visibility` not visible | the hook is called, and nothing is painted; the page's hit skips the box, and the field takes no focus (§ 4) |
| `filter`, `mask`, `mix-blend-mode` | painted on the layer's sheets, so blurred, masked or blended with its group |
| a kept group | a group holding a control is never kept (`paint_box` spoils it), so its inside is painted every time |

Inside a through-group or a layer the field is painted twice, once on each
sheet; `field_paint` is deterministic.

**The plane path** (a page with a video, VIDEO_PLANE.md § 5): a field later
than the video in page order is painted by the hook in both of
`plane_layer_paint`'s paints, opaque but for the well's round corners (§ 6),
where the picture shows as it does round any rounded box, and
`plane_note_over` records what it
drew, so the kernel's overlay rectangles hold it over the picture. A field
earlier than the video is not walked there, which is right: it is under
the picture. `os64_ui_paint_after` holds nothing of a field, whose clip is
empty.

**The ghost.** The libui widget keeps its place in the root's children, so
it keeps Tab's order, the focus and the keys, but its clip is empty: libui
paints none of it and its hit test never finds it (`control_ghost`,
`control_place`). It is never hidden for being covered or off the view, so
a focused field scrolled off the view keeps the focus, as in Chrome. It is
hidden, which takes it out of Tab's order and refuses it the focus and the
keys, when its control has no box and when its element would take no focus
in other browsers (`ghost_focusable`): its box is not drawn for its
`visibility`, or it is in a frame that is not drawn at all (§ 4). Its bounds are still the field's rect on the
window, written by the placements that always wrote them (the root's
scroll, an inner box's scroll, a script's scroll, a layout, a motion tick,
a frame's climb), because they place a click's caret (`ev.x - bounds.x`),
give the width the text scrolls by, and say where the field's own marks
damage the view. A ghost is never hovered.

**Damage.** A field's mark (a key, the caret, the selection) puts the
ghost's bounds on libui's damage list; `paint_recursive` paints `g.view`
over that rect, which is the walk, which paints the field through the
hook. A ghost that moves marks nothing: the scroll, layout or motion that
moved it damages the view there itself, and nothing calls
`os64_ui_set_hidden` (which marks the whole window) when a field crosses
the view's edge. A filter the field's box is drawn through spreads what the
field draws past its box (a blur's halo), so before each render every ghost
the owed parts meet (a key, the caret coming or going with the focus, a
drag's selection, a value set from the page) also marks its box as a box
whose drawing changed is marked
(`ghosts_spread`, `ghost_spread`, libflow's `flow_box_marks`, the walk a
tick's marks take), and up the frames as a frame's change is
(`frames_mark`). The filter may be in the field's own document or round a
frame it is in, in the frame's parent; through one round a frame,
`frames_mark` repaints the whole view, as it does for any change of a
frame drawn through a group (DEBTS). A field with no filter on the way up
is asked nothing more than a walk of its boxes' and its frames' boxes'
ancestors. Nothing on the path allocates per paint: the entry works
on the stack, the hook draws through `glass_cut`, the field's text run is
cached on the widget and laid out again once per edit.
`--damage-check` compares a field's pixels with the rest of the page's,
since they are the page's.

**The pointer.** Every native event and every replay passes through
`ui_dispatch`. A left press, with no grab held, where libui would give it
to the view, runs the page's own hit at the point (`page_hit_deep`, through
the frames, as a frame's input is hit); when the nearest control holding
the element hit is a ghost, the press goes to that widget
(`os64_ui_press_widget`), which takes libui's grab as `hit_test`'s path
would, so the release and the moves of a drag follow it outside its box.
Any other press goes to libui as before. A press on a bar the paint draws
there, a frame's or a scrolled box's, at any level of the hit, is the bar's
and presses no field under it (`hit_on_bar`, judged by the geometry the
bars are drawn with, the clip they are drawn within included:
`frame_bars_shown`, `box_bar_tracks`). A part of a box's track an
ancestor's overflow cuts away is not drawn, so it is no bar, and a field
under it takes the press. The page's hit honours
`pointer-events` and nothing else, so a press through a label that takes no
pointer reaches the field, and a press on a box over the field is the
box's. Under the Modern Web a press reaches `ui_dispatch` only as the
replay of a mousedown whose default the page allowed (`pointer_default`),
so a press the page prevented presses no field: no focus, no caret, no
grab, as in Chrome.

| Gesture | What happens |
|---|---|
| press | routed by the page's hit, as above |
| release, move while pressed | the grab's, from the press entry |
| double and triple click | separate presses; the field selects no word or line (DEBTS, with the selection work) |
| wheel over a field | the ghost is not hit, so the wheel reaches the view and scrolls the page or the box under it |
| right press | classic: the view's menu; Modern Web: the page's at the point (Chrome's edit menu is not built) |

**The libui entries** (`os64/ui.h`, so `/lib/libos64.so` changes):
- `os64_ui_paint_widget_at(ui, w, surf, at, clip)` paints `w` alone as if
  its bounds were `at`, cut to `clip`, onto `surf`, whatever its own clip,
  hidden flag or place in the tree, with the theme a paint of the tree
  would give it (the disabled theme for a disabled widget). It paints
  through a sub-surface whose corner is the corner of
  `at ∩ clip ∩ surf`, so the primitives' own clip to the canvas is the
  cut, with a draw context of its own for the call, so the tree's context
  is never written and a headless ui needs none. `w`'s bounds and ui, the
  ui's context and its whole damage state (the dirty rect, the list, its
  count and flag) are put back, so a mark the widget's paint makes is
  dropped: it runs inside `view_paint`, which is inside `paint_self` of the
  view, and the mark would be in the sub-surface's coordinates. A widget
  not in the ui's tree is not painted.
- `os64_ui_press_widget(ui, w, ev)` gives `w` a left press the caller's own
  hit found, taking the grab when `w` takes it, and refuses a widget that is
  not enabled or not the ui's, and refuses while a grab is held, as
  `hit_test`'s path would.
- `os64_ui_widget_at(ui, x, y)` answers the widget libui's hit test would
  give a press at the point.

A yonder built with these running against an older `libos64.so` fails when
it first touches a page whose relocations name a new entry, which can be
arbitrarily late (the kernel binds per page, shared_object.c), so the
library and yonder are installed together (`os64get -a`), and a program
already running keeps its copy until restarted.

## 4. Who draws what, in each state

The focus column is fp3's capture in Chrome, by Tab and by a script's
`focus()`: an element takes the focus when its box is drawn for its
`visibility`, whatever covers it, moves it out of view or takes the pointer
from it.

| State | Drawn | Takes the focus and keys |
|---|---|---|
| unfocused, empty | at the field's place in paint order, the field's box (§ 6) and the widget's placeholder, if the element has one its type takes, in its `::placeholder` colour. Later boxes paint over it | yes |
| unfocused, with text | the widget at its place draws the value and no placeholder; later boxes, translucent or not, paint over it | yes |
| focused, empty | the widget at its place draws the placeholder and the caret | yes |
| focused, with text | the widget draws the value, selection and caret at its place; a later label paints over them (fp1 A) | yes |
| disabled | Chrome's disabled box (§ 6) at its place, the text in its computed colour (§ 6's inks); a press on it is swallowed, as libui swallows one on a disabled widget it hits | no |
| readonly | Chrome's enabled box, the widget in libui's disabled mode as before P1, its value in its computed colour (§ 6's inks). P3c makes it a normal field, focusable and selectable, not editable | no (P3c: yes) |
| covered by a later box, or `pointer-events: none` | painted at its place, under what covers it; a press is the covering box's, or passes through the box that takes no pointer | yes |
| in an `opacity: 0` subtree | not painted, where the page paints nothing; a press still focuses it | yes |
| `visibility: hidden` or `collapse`, its own or inherited | not painted; the page's hit skips the box | no: out of Tab's order, a script's `focus()` refused |
| `display: none`, its own or an ancestor's | no box, nothing painted | no |
| off the view, or cut by overflow | cut by the walk's clip (fp1 C) | yes; a focused field scrolled away keeps the focus |
| in a frame | painted by the frame's own walk through the same hook, at its place in the frame's order, cut by the frame's clips; presses routed by the deep hit, and a press on the frame's bar is the bar's | as the rows above, in its frame |
| in a frame that is not drawn (its own box not visible, or past the frames' paint depth) | not painted | no: the frame's climb is not taken (Chrome's `focus()` focuses into an iframe that is `visibility: hidden`, while Tab skips it: DEBTS) |

## 5. The slices

- **P1, the text field in paint order** (this document's § 3): the libui
  entries, `glass_control` painting the widget, the ghost, its marks as the
  view's damage, press routing by the page's hit. Acceptance: t12 rows 1 to
  4 and fp1 A, B, C and H beside Chrome's shots, and fp2.
- **P2, the placeholder**, drawn by the field's painter while the value is
  empty, focused or not, in `::placeholder`'s colour, else the UA's grey.
  Acceptance: t12 row 5 and fp1 D.
  *As built:* libflow lays each element's `::placeholder` rules over the
  UA grey (`FLOW_PLACEHOLDER_GREY`, Chrome's #757575) into
  `flow_style_t.placeholder_color`; libgarb files every `::placeholder`
  rule, `::-webkit-input-placeholder`'s among them (Chrome's alias),
  computes its winners for an `input` or a `textarea`, and matches no
  `:placeholder-shown`. yonder hands a
  ghost its placeholder at each placement (`field_placeholder`): the
  attribute for a `<textarea>` and the text-like input types it applies
  to, its line breaks taken out, cut at a character's start to the
  511 bytes its `FormWidget` keeps for the field to read, and its colour
  with how translucent it is; the widget is
  told only when the text or the colour changed. libui's field
  (`os64_ui_textfield_placeholder`) draws it from its start while the
  value is empty, in the run slot the value's would use, its colour laid
  over the background that paint fills the field with (a disabled
  field's too; a bare field's, P3a, at its alpha over the pixels already
  there), and stages it at a font change, so a paint of an empty
  field lays nothing out. Its font, a textarea's lines and an unknown
  `::-webkit-` pseudo-element in a list are DEBTS rows.
- **P3, the field's look from its CSS**, in three slices, each leaving a
  field that looks whole:
  - **P3a, the box** (§ 6): the user agent's declarations for a text
    field, its size from `size`, `cols` and `rows`, the native well or the
    CSS box, `appearance`, disabled as Chrome draws it, the focus ring, and
    a widget that paints its content box alone. Acceptance: fp1 E and G,
    `ua.html`'s rows, t10 at rest, t12 again (a floating label where it sat
    against the field), fp2 in a frame, and a field over a gradient with
    typed text, each beside Chrome's and read for position as well as look.
  - **P3b, the text**: the computed family, size and weight (the colour
    came in P3a, § 6's inks), the caret and the selection drawn in
    Chrome's colours, and a password field's characters drawn as Chrome's
    bullets.
  - **P3c, readonly and the start**: readonly focusable, selectable and not
    editable; an unfocused field showing its value's start (DEBTS). Two
    captures come before its code: whether a focused readonly field shows
    a caret, and what Tab into a field with a value selects beside a click.
- **Then the other kinds** (check, button, select) in one slice. An open
  dropdown's list stays on libui's layer above the page, as a popup does in
  other browsers.

The multi-line `<textarea>` (fp1 I) is the first thing after P3, a slice
of its own: libui's many-line field, its rows, wrapping and a caret that
moves by line (a textarea whose value holds a line break draws nothing
until then: DEBTS). Not in this arc: the media strips' `page_covered`,
which stays: a strip is a plane.

## 6. P3a: the field's box

The captures are Chrome 159's, headless, on this machine, where its Arial
is drawn with DejaVu Sans, so its numbers are on yonder's face.

**The declarations.** A text field's user-agent rules enter where every
other user-agent default does, libflow's `sheet()` (the Rendering chapter
compiled), before the presentational hints and the author's winners, so
any author rule beats them and `revert` returns to them:

| Element | Declarations |
|---|---|
| `input` of a text-like type (none, text, search, url, tel, email, password, number) | border 2px inset #767676; padding 1px 2px; background white; colour black; font 13.333px sans-serif, line-height normal; margin 0 |
| `input type=search` | also `box-sizing: border-box` |
| `textarea` | border 1px solid #767676; padding 2px; background white; colour black; font 13.333px monospace |
| either, disabled (`garb_element_disabled`, the matcher's own `:disabled`) | border colour rgba(118,118,118,.3); background rgba(239,239,239,.3); colour rgb(84,84,84) |

**The size.** The content box is `size` (20 by default) average characters
wide plus the face's widest extent less one average, Blink's formula:
`size × avg + (max − avg)`, where `avg` is the face's OS/2 average advance
ROUNDED to a whole pixel and `max` its bounding box's width; a face with
no average of its own (the average then the advance of its '0') adds no
`max − avg`, as Blink adds it only for a face with one. One line tall
(a textarea's `rows` lines), the height ROUNDED to a whole pixel as the
average is: a fractional height is snapped where the box lands, so equal
fields down a form would differ by a pixel by their place. Chrome's
height is a fraction (15.5px), which asks for no direction, only the line
as near as a whole pixel comes: within half a pixel of the text the field
holds. DejaVu's normal line at
the default size is 17.44px (FreeType's whole-pixel ascent and descent at
13px, scaled), so a field is 17px tall against Chrome's 15.5, a DEBTS
row. A textarea is `cols × avg` of its monospace face plus 15px
(Chrome reserves its scrollbar's width) by `rows` lines. An author width
or height wins, `box-sizing` honoured, and the size, a default or the
author's, is held by `min-` and `max-width` and `-height` as CSS 2.1
§ 10.4 holds a replaced box, each side alone. The average is rounded because its
error then has one direction: exact at the default size and never wider
than Chrome's at any size measured, so a field never overflows a container
Chrome's fits (exact `avg` is wider at 14px). At `size=20`:

| font px | Chrome | rounded `avg` (taken) | exact `avg` |
|---|---|---|---|
| 10 | 125 | 123.1 | 124.4 |
| 12 | 150 | 147.8 | 149.3 |
| 13.333 (the default) | 171 (170.5 at 2x) | 170.5 | 165.9 |
| 14 | 174 | 172.4 | 174.2 |
| 16 | 200 | 197.0 | 199.1 |
| 20 | 249 | 246.3 | 248.9 |
| 24 | 300 | 295.5 | 298.7 |

The 2 to 4.5px short at the other sizes is a DEBTS row; Chrome's own
snapping of the average is not guessed from these points.

On the face yonder ships, the formula holds: at `size=50` and the default
font size, Chrome 159's content box is 381px (389 with its border and padding),
in its own sans, and yonder's with DejaVu Sans is 380.5 (an average of
1038/2048 em, 6.758px, rounded to 7; a widest extent of 5763/2048 em,
37.52px).

**Who draws what.** libflow lays out every row (`flow_style_t.field` says
which box: `FLOW_FIELD_WELL` or `FLOW_FIELD_BOX`). The widget's bounds stay
the field's border box, so the damage of a focus change covers the ring,
and the widget is BARE (`os64_ui_textfield_bare`, inset to the content
box): it paints content only, text, placeholder, caret and selection, with
no panel, well or border. Its glyphs are blended over the pixels the page
painted there (`os64_ui_draw_run_over`, `os64_text_draw_alpha` beneath it,
as the page's own text), so a field over a gradient or an image has no
halo, and a translucent placeholder lies at its alpha over what is under
it; the selection keeps its fill. Before P3a libui's text draw filled each
run's box with the field's paper and blended the glyphs onto that. The
well is drawn by the painter where `frame()` would draw the box, and the
ring right after the widget, both at the box's place in the paint, so what
the page paints later (a floating label) stays on top. A text-like input
libflow does not call a text field (date, month, week, time and local
date and time, whose box in Chrome is not a text field's: monospace, a
padding of 0 0 0 1px, a picker's width) keeps libui's whole widget until
the other kinds' slice.

| State | Fill and border | Well | Ring, focused (the UA's `:focus-visible` outline, unless the page's outline wins) | Value and placeholder colour |
|---|---|---|---|---|
| plain, enabled | none: the declared box is not drawn | 1px #767676, about 2px radius, white | yes | the box's text fill (black) and `::placeholder` colour |
| plain, disabled | none | the disabled fill and border colours above | never: it takes no focus | as enabled: the disabled declarations give #545454 |
| plain, readonly | none | as enabled (Chrome's look) | P3c, when it takes the focus | as enabled (the widget stays in libui's disabled mode until P3c) |
| author box, enabled | `frame()`: the author's over the user agent's | none | yes | as plain, the author's `color` where it set one |
| author box, disabled | `frame()`: the disabled declarations where the author left them | none | never | as plain |
| author box, readonly | `frame()`, as enabled | none | P3c | as plain |
| `appearance: none`, each state | `frame()`: the user agent's box (2px inset, white; pale when disabled) | none | as author box | as author box |

**The inks.** Whoever paints the paper decides the ink. The painter lays
the field's paper, so it hands the bare widget its value's and its
placeholder's colours at each paint (paint.h's `control` verb, a
`yonder_field_ink_t`): the box's text fill, as a text run of the page is
filled, and its `::placeholder` colour, each through the same dark-page
treatment as the page's own text, so with dark pages a field's white
paper goes dark and its black value light, as a paragraph's does. The
caret and the selection keep libui's colours, which carry their own
contrast (the caret its outline, the selection its fill), and the ring,
drawn as a border colour, is relit as every border is.

The well is drawn for a text field whose `appearance` is not `none`
(`-webkit-appearance` is its alias; a compatibility keyword computes as
written and draws as `auto`; the classic reading knows neither name)
and whose author gave it no box of its own (`flow_style_t.author_box`: a
background, border or radius). An author border drops the native look and
`appearance: auto` does not bring it back (Chrome draws the two alike).
The appearance that decides is the one drawn, an animation's value
included: libflow settles `field` wherever an animated appearance is taken
(`f_field_settle`), so an animation to `none` takes the well away at its
flip and one to `auto` brings it back. An animation is no author box: in
Chrome 159 a field animating its background or border colour keeps the
well, its animated colour not drawn, while the same colour declared draws
the box. yonder keeps the well too, but draws it in the animated colour
(DEBTS).

**The ring** is the outline, as in Chrome: the user-agent sheet gives a
`:focus-visible` element `outline: auto 1px #101010` (libflow `sheet()`,
FOCUS.md § 6), and the painter draws `auto` as Chrome's ring, 2px #101010
with 1px of white outside it, corners about 2px, on a field INSIDE the
border box from its edge, over the border's outer 2px (paint.c
`outline_auto`), the well or the page's own box alike: Chrome 159 puts it
there on a field with its own background, a 1px or a 4px border, a
radius, and `appearance: none` (the kit's m11 capture). A field takes
typing, so a press on it shows the ring as Tab does. It is a style, so
the page's rules decide it as they decide any outline: `outline: none`
takes it away (with or without a `:focus` rule of the page's own), an
author outline of another style is drawn instead of it, focused or not,
and a `:focus` border or background draws the CSS box in place of the
well (m4's capture). A focus move restyles the elements whose state bits
a rule reads, kept in the laid-out tree when only paint changes (FOCUS.md
§ 6).

**Installing it.** `os64_font_face_info_t` grew two fields at its end,
`avg_advance` and `max_extent`, and nothing checks its size: it crosses
libraries at the size each side was compiled with, and it is embedded BY
VALUE in `os64_font_role_view_t` (`os64/font_provider.h`), whose later
fields therefore moved. So everything built against
`os64/font_backend.h` (where the struct is), `os64/text.h` or
`os64/font_provider.h` is rebuilt and installed together with libos64,
which `os64get -a` does. Neither struct carries a size or revision a
reader could check, and the backend table's `OS64_FONT_BACKEND_REVISION`
is not raised for it: a stale libfreetype would then be refused with every
outline face it serves, where installing together keeps the two from
meeting at all. A program already running across the install is safe: it
keeps the libraries it was loaded with until it exits (CLAUDE.md § Shared
libraries, retirement).
