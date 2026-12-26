# SVG text: drawn

yonder draws an SVG's `<text>` and `<tspan>` in inline SVG, in SVG
images, and in a canvas's `drawImage` of an SVG image: slice (a). It
measures them for a script, `getBBox` on a text, tspan or link and
`getComputedTextLength`, from the layout the painter draws with: slice
(b), § 9; and SVGTextContentElement's per-character members from the
same layout: slice (c), § 10.
DEBTS.md § SVG text lists what is still absent.

The numbers here come from our own probe pages, drawn by Chrome 159 and
Firefox 161 on the development host. Probe 2 is the second probe page.

## 1. What draws

| Feature | yonder |
|---|---|
| `<text>`, nested `<tspan>`, `<a>` inside a text (styled and placed as a tspan) | drawn |
| `x`, `y`, `dx`, `dy`, single values and per-character lists, in numbers, px or percentages of the viewport | drawn |
| `text-anchor` start / middle / end, per chunk; a chunk starts at a character with an absolute x or y and takes the anchor of its first character | drawn |
| font-family, font-size, font-weight, font-style, letter-spacing | drawn (§ 3, § 4) |
| fill, stroke, their opacities, opacity, transforms, `use` of a text, text in a symbol | drawn: a text is a group of glyph leaves, and the scene's painting applies to them |
| SVG's white space: newlines and tabs are spaces, runs collapse across the whole text and its ends are stripped; a character whose white-space is `pre`, `pre-wrap` or `break-spaces` keeps every space, and xml:space says pre or nowrap as Chrome's built-in style does (§ 5) | drawn |
| negative letter-spacing, dx that goes left, an x list that goes left | drawn: the pen goes back, and an anchor measures the chunk as Chrome does (§ 5) |
| word-spacing | not read: libgarb has no such property, for page text either. Chrome reads it, and a negative one moves the pen back (the kit's `svgt_codex2.html`). DEBTS.md § SVG text |
| fill-rule on a text, an ancestor or a tspan | glyphs fill nonzero whatever the rule, as Chrome fills them: overlapping glyphs never cancel (the kit's `svgt_codex2.html`, part B) |
| stroke-linejoin, stroke-miterlimit, stroke-dasharray, stroke-linecap | drawn on a glyph's stroke as on a path's, as Chrome draws them (part B) |
| `display: none` on a tspan | its characters leave the layout, and nothing under it is consulted: a rotate, textLength, textPath, baseline, size or spacing there omits nothing (§ 5). Under `visibility: hidden` the characters are still laid out, so those omit the text there as anywhere |
| a tspan's or link's opacity | drawn: the opacities between a character and its text multiply onto its glyph leaf, which composites its own glyphs as one group (§ 5) |
| a tspan's or link's `transform`, written or styled | not applied, as Chrome applies none; one that does not read is not read |
| a tspan's or link's clip-path, mask or filter | the whole text is OMITTED: Chrome applies each to the tspan's characters, the layout none |
| dominant-baseline and alignment-baseline `middle` and `central` | drawn (§ 5) |
| `<title>`, `<desc>`, unknown elements, shapes, `<g>`, `<switch>`, a nested `<text>` inside a text | skipped with their subtree, as Chrome and Firefox both do; the characters on either side stay one run |
| `textPath`, `rotate`, `textLength`, any other baseline, a length in a unit the adapter does not resolve, a face that will not open | the whole text is OMITTED and counted in `omitted_subtrees`. Nothing is drawn wrong to look present, and the rest of the drawing still draws |
| a paint the scene does not draw (`vector-effect`, a dash it cannot read, a pattern, …) | the characters it falls on are left out, as an element with that paint is left out, each segment counted in `omitted_subtrees`: the others draw where the layout put them, with a gap where the left-out characters would be (the paint is only met when the scene styles each segment, after the layout) |

## 2. The lifecycle

The adapter (`userland/apps/yonder/svg.c` § Text) treats a text element as
a GROUP. Its children are its character-data nodes in tree order, through
its tspans and links. Each child is a `GLYPHS` leaf, and its style is
computed through its parent elements up to the text, then through the
text's instance chain (`compute_below`). A text inherits a different size
in each `use` instance, so a layout belongs to an instance, never to a
node alone.

| State | Entered by | Holds | Left by |
|---|---|---|---|
| unlaid | the scene's first visit to the text | nothing | the first leaf's style call |
| laid | `text_layout`: white space, faces, positions, pieces, anchors | per segment: its glyph references, scale and box; the text's box | the adapter's end (`text_end`) |
| omitted | the layout meets anything § 1 omits | nothing | the adapter's end |
| failed | NO_MEMORY or LIMIT in the layout | nothing (partial work freed) | the status ends the preparation |

Only the GLYPH OUTLINE CACHE outlives a preparation (§ 6).

## 3. Fonts

The adapter is given a resolver: the page's (`page_fonts_hinted`) for
inline SVG, and the system's for an SVG drawn as an image or into a
canvas. An image never uses the embedding page's `@font-face` names; in
probe 2 neither Chrome nor Firefox let one. The family list is the
declared value read by libflow's own code (`flow_family_from_value`), or
the inline root's computed family. With neither, the family is the initial
one, serif, which is what flow uses for HTML. A named family nobody has
falls to the generic libflow guesses from its name. That makes NoSuchFace
and Arial sans-serif, as yonder's HTML text does. Weight 600 or more opens
the bold face.

## 4. Every size: laid out at 64 px unhinted, then scaled

HTML text opens its faces at its own size, hinted, which rounds each
advance to a whole pixel at that size. That is wrong for SVG: a viewBox
scales user units, so font-size 1 under a 20x viewBox would be a 1 px face
blown up. Every SVG face is therefore opened at `YONDER_SVG_TEXT_PX` (64)
with `OS64_FONT_HINT_NONE`. Each layout is then scaled by
font-size / 64 into user units.

Unhinted at 64 px, a 2048-unit em lands every design unit exactly, so a
text reads the same at every size, zoom and transform. The outlines are
vectors rasterized through the text's whole transform, so no small raster
is ever enlarged. FreeType rounds the face's ascent and descent at 64 px
up to whole pixels: DejaVu Sans's box is 76/64 em, 23.75 at 20 px, where
Chrome says 24. The difference stays under a quarter pixel. Canvas text
has the hinted-size fault; it is a DEBTS row.

## 5. Placement and baselines

- A segment's characters are split into pieces at every character with a
  position of its own. Each piece is one `os64_text_layout` run, so
  kerning does not cross a piece or a tspan.
- The pen starts at the first x and y. `dx` and `dy` add to the pen, and
  dy persists for the characters after it. The pen advances by each run's
  advance, with letter-spacing after every character. The text engine
  lays each run out without the spacing, because its caret never goes
  back; `text_piece` adds the spacing to each cluster's origin itself, so
  a negative spacing larger than a glyph's advance steps the pen left, as
  Chrome steps it (`letter-spacing="-20"` on `HHH` at 20 px: 300, 295,
  290). libos64's rule for page text is unchanged. The letter-spacing
  inherited across the inline root is flow's computed length, as its size
  is.
- A chunk's anchor puts its extent at the chunk's x (its first
  character's position): the extent's left end for start, its middle for
  middle, its right end for end. The extent is Chrome 159's, fitted to
  the kit's `svgt_codex2.html` and `svgt_codex2b.html` (48 rows; the
  model agrees within 0.05 px with the character positions Chrome
  reports, and within a pixel with its ink): it runs from the least
  piece START to the greatest piece END. A piece's end is its start plus
  its advance, except that a piece of two or more characters whose
  advance is negative ends at its start. The
  anchoring step of SVG 2's text layout algorithm takes the least and the
  greatest of each character's position and position plus advance; Chrome
  departs from it twice, and yonder follows Chrome: the left end is the
  least piece start, never a position plus a negative advance, and a
  one-character piece's right end is its position plus its advance even
  where that lies left of the position.

  | Row (20 px, H advance 15.03) | spec's shift for start / end | Chrome's | which departure |
  |---|---|---|---|
  | `letter-spacing=-20`, `HHH`, any anchor | +14.91 / 0 | 0 / 0 | the left end: one piece, starting at 300, ending there |
  | the same with `dx="0 0 0"` (a piece per character) | +14.91 / 0 | +9.94 / +4.97 | both |
  | `letter-spacing=-20`, `H`, end | 0 | +4.97 | the right end |

  With every advance positive, as almost all text has, the model and the
  spec agree: start does not move the chunk, end moves it by its advance
  total, middle by half.
- A segment's box: x spans its pieces, y = baseline - ascent, and height =
  ascent + descent, from the face's metrics rather than the ink. The
  text's box is the union of its shown segments' boxes, and every glyph
  leaf gives libsvg the TEXT's box, not its segment's: an
  objectBoundingBox paint resolves against the text element's box, as
  Chrome resolves it for a paint set on the text or on a tspan (the kit's
  `svgt_codex1.html`: `HH` and `H<tspan></tspan>H` paint the same pixels,
  and a gradient on the second half's tspan starts at the text's middle
  colour). The text's own box, the union of its leaves', is the same.
- Each segment's baseline is its `alignment-baseline` unless that is auto
  or baseline, else its `dominant-baseline`. `middle` moves the segment
  down by half the x-height, read from the top of the unhinted "x"
  outline. `central` moves it down by (ascent - descent) / 2. Chrome
  honours both on a tspan as well as on a text, and yonder does the same.
  alignment-baseline is not inherited: a tspan inside an aligned one keeps
  its own, auto, as Chrome draws it (the kit's `svgt_nested.html`).
  Firefox ignores alignment-baseline. Every word, as Chrome 159 reads it
  (the kit's `svgt_codex1.html` and `svgt_codex1b.html`, font-size 20,
  the box's top against y; alphabetic is -19):

  | Word | dominant-baseline | alignment-baseline | Chrome's top | yonder |
  |---|---|---|---|---|
  | auto | alphabetic on a text or any element outside one; the parent's on a tspan or link | the dominant-baseline | -19, or the parent's | drawn |
  | baseline | refused | the dominant-baseline | -19, or the dominant's | drawn |
  | alphabetic | alphabetic | alphabetic, whatever the dominant one is | -19 | drawn |
  | use-script | alphabetic (the scripts the layout shapes) | refused | -19 | drawn |
  | no-change, reset-size | the parent's | refused | the parent's | drawn |
  | middle | middle | middle | -13.5 | drawn |
  | central | central | central | -12 | drawn |
  | ideographic, text-after-edge | taken | taken | -24 | omitted |
  | after-edge | refused | taken | -24 | omitted |
  | mathematical | taken | taken | -9.5 | omitted |
  | hanging | taken | taken | -3.8 | omitted |
  | text-before-edge | taken | taken | 0 | omitted |
  | before-edge | refused | taken | 0 | omitted |
  | text-top, text-bottom | refused | refused | as if unset | as if unset |

  A refused word is dropped by the cascade, so the property keeps its
  inherited or initial value, as Chrome's computed style reads.
- A tspan's or link's opacity is not inherited, so it reaches its
  characters only through `text_opacity`: compute_below multiplies the
  opacities of the shown tspans and links between a character and its
  text, and its glyph leaf draws with the product. A leaf composites its
  own glyphs as one group, as Chrome composites the tspan; two
  character-data nodes under one translucent tspan composite once each,
  so where their glyphs overlap they are darker than Chrome's one group
  (DEBTS.md § SVG text). Chrome applies a tspan's clip-path, mask and
  filter, and the layout none of them, so each omits the text; it applies
  no transform of a tspan, and neither does yonder.
- White space follows Chrome 159's built-in style (the kit's
  `svgt_codex2.html` and `svgt_codex2c.html`, 36 rows). Where no author
  rule sets white-space on it, an element's xml:space decides: on a text,
  tspan or textPath, `preserve` is pre and `default` is nowrap; a text with
  neither is nowrap, so it inherits nothing from a g or svg above it
  (`xml:space` or `white-space: pre` on a g collapses the text's spaces);
  a tspan or link with neither inherits. Any author white-space wins over
  xml:space on the same element, `initial` and `unset` among them, and the
  cascade's winner says whether one was set (compute_below). A character
  keeps its spaces when its own white-space is pre, pre-wrap or
  break-spaces; pre-line, nowrap and normal collapse. `white-space-collapse`
  is not a property libgarb reads; Chrome's `preserve` and `break-spaces`
  keep spaces and its `preserve-breaks` collapses them.
- A glyph fills nonzero whatever fill-rule it inherits (libsvg's glyph
  leaf), so overlapping glyphs, and a glyph's own overlapping contours,
  never cancel, as Chrome fills them from a text, an ancestor g or a
  tspan. Chrome's clip-rule `evenodd` on a text inside a clipPath does not
  cancel overlapping glyphs either; a text inside a clipPath is not a
  silhouette yonder's clip takes, so the element it clips is left out
  (DEBTS.md § SVG text). The stroke's join,
  miter limit, dashes and caps apply to a glyph's stroke as to a path's.
  Chrome honours `paint-order="stroke"` (the fill over the stroke); the
  scene draws no paint order but the normal one, so the attribute on a
  text omits the text as it omits any element, while on a tspan, or in
  CSS, which libgarb does not read, it is not read and the glyphs paint in
  the normal order (DEBTS.md § SVG text).

## 6. libsvg's glyph leaf, and the glyph outline cache

`SVG_NODE_GLYPHS` (`svg.h` `svg_glyphs_t`) is a leaf whose geometry is a
list of glyph references: each points at an outline (its commands at the
reference size, and an identity) and gives where the outline's origin
goes. Its box replaces the path's bounds wherever bounds are taken. The
scene copies the list, never the commands; the provider keeps every
outline a scene names alive until the scene is released.

Painting lowers the glyphs in BATCHES (`paint.c` `glyph_outlines`): each
glyph is charged twice its commands and one more against a quarter of the
geometry command limit, so a batch holds about an eighth of the limit in
commands. A batch whose glyphs have no contours (spaces) is skipped, since
the backend refuses a path of no commands. A long text would otherwise
outgrow the limit one path is held to, and its allocations would spend the
render's work budget. One geometry and one raster scratch serve every
batch. The batches' coverage adds where their glyphs overlap (a DEBTS row).

The GLYPH OUTLINE CACHE (`svg.h`, `svg.c` § The glyph cache) is the
page's. It holds at most 2 MiB of contours and 2048 glyphs, charged to
the page's SVG ledger, and evicts the least lately used glyph that the
preparation under way has not named. When every glyph is named by that
preparation, the glyph it still needs is outlined for that preparation
alone and freed at its end: a full cache still draws. A hit allocates
nothing, so an unchanged repaint outlines no glyph. The cache is made at
the page's first SVG paint and freed at `page_clear`, `stream_drop` and a
frame's discard. `page_move` and `stream_finish` re-point its ledger, and
the shared allocator's trim frees every glyph no paint is using.

## 7. Caps

- A text's characters: 1 MiB of character data, more is LIMIT.
- Glyphs and outlines are allocated from the adapter's ledger and counted
  in its work budget, so a scene of a million glyphs ends as a scene of a
  million shapes does. Painting spends the geometry work budget for each
  batch, so a single text of some twenty thousand glyphs or more fails the
  whole picture, as any drawing past that budget does.
- Position lists are read whole, each spent against the work budget as
  every attribute is; a value past the last character that this reading
  cannot take still omits the text.
- Out of memory anywhere in a layout frees its partial work and ends the
  preparation with NO_MEMORY. No half-laid text is ever drawn.

## 8. How it is proved

- `tools/test_yonder_svg_text.inc` (in `tools/test_svg_core.py --yonder`)
  draws through real FreeType and the DejaVu faces. It checks placement,
  anchors, sizes, a viewBox's equivalence, baselines, white space,
  positions, families, every omission, a pen that goes back (fifteen rows
  of § 5's anchoring model, its formulas in the font's measured advance),
  white space against xml:space (thirteen of Chrome's rows), glyphs under
  an inherited fill-rule, the cache (a repaint makes no
  outline, eviction, a full cache, trim, a ledger move), every allocation
  refused on both ledgers, and the image road.
- `tools/test_svg_glyphs.inc` (`--paint`): a glyph leaf paints exactly the
  pixels a nonzero path holding its outlines paints, in one batch and in several,
  filled and stroked, with every allocation refused.
- `tools/test_yonder_svg_text_measure.inc` (in the same suite) measures:
  lengths and boxes as formulas in the face's measured advance, each
  anchor, spacing both ways, tspans and links, a text in defs and through
  a `use`, zoom, every omission's zeros, THE SAME PEN (a line's measured
  length is the painter's pen travel over it, read from its pixels, for
  positive and negative spacing, a tspan and each anchor), the cost of a
  repeated read, and every allocation refused on both ledgers.
- `tools/pages/svg-text.html` is the page to judge by eye; its measure
  card draws each text's `getBBox` and a rule of its
  `getComputedTextLength`.

## 9. The measure

`getBBox` and `getComputedTextLength` (SVG 2 § 11.10.2) are answered by
the page's measure tables (`svg.h` § THE MEASURE SCENES): a read builds
the table of every element of one `<svg>` once, from the scene the page's
drawing is made from, and later reads find their row. Text joins it so:

- The table's adapter lays text out with the drawing's fonts and pen
  (spacing, anchors, white space, positions, baselines) and appends no
  glyph: a measure reads a piece's box and advance alone, so it outlines
  no glyph (the `middle` baseline's "x", outlined to find its height, is
  the drawing's reading too) and never asks the glyph cache, which nothing
  measured pins, evicts or charges. A paint effect the painter omits a text for (a
  filter, mask or clip on a tspan, `paint-order`) is not consulted, as a
  shape's paint is not: the text is measured where it would be drawn.
- A text's row is its box and its length; a tspan's or link's row (one
  per element inside a text) is the union of its segments' boxes and the
  sum of their lengths. A glyph leaf has no row.
- A text with no row is laid out on its own at each read, with the same
  pen, its viewports found by walking its parents as a left-out shape's
  are (`local_chain`). That is a text the drawn scene leaves out (in
  `<defs>`, a `<symbol>`, an instanced subtree, under an element the
  drawing takes as no group, such as a link outside a text), and a drawn
  text the layout omits, which answers zeros: such a read is not a table
  hit (DEBTS.md § SVG text).
- What the layout omits (§ 1's omitted row) answers zeros, and so does
  every text in a drawing with no fonts.
- The length is getComputedTextLength's as Chrome 159 answers it: the sum
  over the text's pieces of each piece's advance, letter-spacing
  included, where a piece that goes back counts 0; positions (`x`, `dx`)
  are not counted. A box is the union of the pieces' extents: each spans
  its glyphs' cells and its pen's travel, from the ascent to the descent
  of its faces at its size.
- A read the table answers lays nothing out and allocates nothing, so a
  script reading the length of hundreds of labels in a loop pays one
  layout of the drawing (`yonder_svg_measures_stats`: `made` counts the
  tables built, `reads` the answers they gave). A face that arrives lays
  the page out again, a new tree, so no table outlives the fonts it
  measured with.

| Chrome 159, the kit's `svgt_codex2.html` | Chrome | yonder |
|---|---|---|
| `letter-spacing=-10` over "HHH" | 15.13 | 3A - 30 |
| `letter-spacing=-20` over "HHH", or over "H" | 0 | 0 |
| a tspan going back inside "H..H" | 30.09 | 2A |
| `dx='0 -30 0'` | 45.14 | 3A |
| the box of `letter-spacing=-20` over one "H" at x 300 | x 301, width 13 | x 300 - (20 - A), width 20: the cell and the pen's travel back (DEBTS.md § SVG text) |

A is yonder's advance of "H" at 20 user units in DejaVu Sans; the
Chrome column is Chrome's own faces, so the two agree in form, not in
digits.

## 10. The characters

SVGTextContentElement's per-character members (SVG 2 § 11.10.2) are
answered from the same tables (`svg.h` § `yonder_svg_chars`):

- The table that holds a text's rows holds its characters beside them,
  one record each (48 bytes: where the pen was, the advance, the cell's
  top and height, and whether it begins a cluster), counted in the pass
  that counts the rows and made in the same allocation, so a table is
  refused or made whole. A row names its first record and how many it
  has: a tspan's or link's are the characters under it.
- A character is a UTF-16 unit of what the text's white space leaves.
  Each cluster of the run the drawing lays out (a letter, a surrogate
  pair, a letter and its combining mark) takes its place from the run's
  carets, and each of its units answers the cluster's start, end and
  extent; a substring counts the cluster once.
- `getNumberOfChars` is the count; `getStartPositionOfChar` and
  `getEndPositionOfChar` the pen before and after the character's
  advance (letter-spacing in); `getExtentOfChar` the advance across the
  cell, from the faces' ascent to their descent at the baseline;
  `getSubStringLength` the advances of its clusters, a cluster going back
  counting 0 (`getComputedTextLength` counts 0 for a whole piece going
  back, so the two differ for a piece whose clusters go both ways);
  `getCharNumAtPosition` the
  first character whose extent holds the point, its left and top edges in;
  `getRotationOfChar` 0, since nothing yonder places is rotated.
- An index at or past the count throws IndexSizeError (libdom, from the
  provider's answer: one provider call a read). A text the layout omits
  has no characters, so every index into it throws (DEBTS.md § SVG text).
- A character hidden by `visibility` is laid out, so it is counted and
  placed though nothing is painted, as Chrome 159 answers it.
- `selectSubString` checks its arguments as Chrome does and selects
  nothing; `SVGSVGElement.createSVGPoint` makes an SVGPoint of zeros,
  which `matrixTransform` carries through an SVGMatrix (§ 11).

| Chrome 159, the kit's `svgt_chars.html` (DejaVu Sans, 20 px) | Chrome | yonder |
|---|---|---|
| "Hello" at x 100: the first two starts | 100, 115.03 | 100, 100 + A |
| its extents' top and height at y 40 | 21, 24 | the text box's, from the faces' ascent and descent |
| a surrogate pair in "a😀b": its two units | one start, one extent | one start, one extent |
| "e" and U+0301 in "e&#x301;x" | one start, one extent | one start, one extent |
| "fifl": at-position over each character | 0 0 2 2 (a ligature) | 0 1 2 3 (no ligatures; DEBTS.md) |
| `rotate="10 20"` over "Hey" | 3 characters, rotations 10 20 20 | 0 characters (omitted; DEBTS.md) |
| `letter-spacing=-20` over "HHH": `getSubStringLength(0, 3)`, at-position | 0; -1 for each | 0; each character found (DEBTS.md) |

A is yonder's advance of "H" at 20 user units.

## 11. The matrices

**SVGMatrix and SVGTransform** (libdom `svg_geometry.c`) are Chrome 159's
(the kit's `svg_text/chrome_slice3.txt`, rows `kind.`, `m.`, `tf.`, `pt.`
and `prec.`): SVGMatrix is an interface of its own, no DOMMatrix, whose
six members are writable doubles and whose methods take floats and answer
a new matrix; SVGTransform keeps its type, angle and six doubles, and its
`matrix` is a TEAR-OFF, the same object at every read, that reads and
writes the transform's doubles (a write makes the transform a matrix
transform, angle 0). `createSVGMatrix`, `createSVGTransform` and
`createSVGTransformFromMatrix` (which copies) make them, and
`SVGPoint.matrixTransform` takes an SVGMatrix and nothing else.

| Object | Owns | Freed |
|---|---|---|
| an SVGMatrix of its own (a factory's, a method's answer, getCTM's) | six doubles | its finalizer |
| an SVGTransform | type, angle, six doubles, and its tear-off once read | its finalizer |
| a tear-off SVGMatrix | nothing: it holds its transform | its finalizer |

The tear-off and its transform hold each other, and each class marks the
other, so QuickJS's cycle collector frees a pair neither half of which is
held. Nothing here reaches the document, so a retired window changes
nothing for them.

**getCTM and getScreenCTM** (SVG 2 § 5.4.1) are answered from the measure
tables (`svg.h` § `yonder_svg_ctm`), as Chrome composes them:

- getCTM is the product of the transforms from the element's own up to
  its nearest svg, which counts its own placement (its transform, its x
  and y, and its viewBox mapping); the outermost svg counts its viewBox
  mapping alone, and a symbol not instanced makes no viewport, so its
  contents start at identity. A clipPath's transform counts for what it
  holds, a mask's, a marker's or a pattern's does not. A use's x and y
  place its instance and count in neither matrix. A tspan or link inside
  a text answers its text's matrices (Chrome applies no transform of
  theirs).
- A row of the table carries its element's getCTM and its CHAIN, the
  product down to it from the root's content box, made forward from the
  transforms the scene composed (`item_ctm`), so no answer goes through an
  inverse: 96 bytes a row on the same ledger and under the same cap. An
  element the drawn scene leaves out (in `<defs>`, a `<clipPath>`, a
  symbol not instanced, `display: none` or under it) is composed down its
  chain (`local_ctm`) with the placement the drawing makes (`placement`,
  which the scene's elements are placed by too, refusals and all), for
  each element Chrome LAYS OUT. Chrome counts a transform or a viewBox
  only where it lays the element out, so one it does not counts neither: one
  `display: none` (computed, so `inherit` counts), but a `g` and a
  `marker`, which it lays out all the same, and everything under one not
  laid out. An svg not laid out is still placed by its x and y. A nested
  svg of zero width or height is laid out and draws nothing: its
  transform, x and y count, and its viewBox maps nothing. The outermost
  svg `display: none` (it has no box) makes both matrices identity, and
  so does being detached. The second table below is every way.
- getScreenCTM is the chain placed at the root's content box where the
  page paints it, through the root's own CSS transform and every
  transform drawn on its HTML ancestors, and moved by every scroll
  (libflow's `flow_box_doc_map`, one matrix for the rect's corners
  `flow_box_doc_rect_of` takes through), in
  CSS pixels of the document's viewport: a frame's is its own viewport. It
  is read at each read, since a scroll makes no new table.
- What the measure refuses, getCTM refuses (DEBTS.md, the getBBox refusal
  row): a CSS `transform-origin` or `translate`, `rotate` or `scale`
  property on an element laid out, a viewBox yonder cannot read on an svg
  laid out. And two of its own, where yonder cannot say what Chrome lays
  out: a child of a `switch` laid out (which child is the conditional
  attributes' choice), and what a `foreignObject` holds.
- A viewBox of zero width or height draws nothing, and a measure (getBBox,
  the matrices, the fill query) reads it as no viewBox, as Chrome does.

| Chrome 159, the kit's `svgt_slice3.html` and `svgt_ctm4.html` | Chrome | yonder |
|---|---|---|
| a rect inside a nested svg, getCTM | 5,0,0,5,75,10: the nested svg's | the same |
| inside a symbol not instanced, translate(1 1) | 1,0,0,1,1,1 | the same |
| `display: none` on itself, translate(3 4) | 2,0,0,2,0,0 | the same |
| the view scrolled to 100 | f 50 → -50 | the same |
| a fixed svg, the view scrolled | unmoved | the same |
| CSS `rotate(90deg)` with `transform-origin: center` | 0,2,-2,0,260,160 | InvalidStateError (DEBTS.md) |
| a root viewBox of negative width | 1,0,0,1,0,0 | InvalidStateError (DEBTS.md) |
| a rect translate(1 1) in a clipPath translate(5 6) | 2,0,0,2,12,14 | the same |
| a nested svg x 1 y 2, scale(2), viewBox 0 0 10 10 at 20, under translate(7 8) | 8,0,0,8,18,24 | the same |
| a rect translate(2 3) under a root viewBox of zero width (`svgt_zero.html`) | 1,0,0,1,2,3 | the same |
| an HTML ancestor with CSS `zoom: 2` | 2,0,0,2,1700,1400 | the page without zoom, a property yonder does not know |

Every way an element is out of the drawn scene, getCTM (getScreenCTM
where it says more), from the kit's `svgt_out.html`, `svgt_out2.html` and
`svgt_out3.html` (answers in `chrome_out*.txt` and `firefox_out*.txt`,
the ids in brackets): a root of viewBox scale 2 at (10, 20), the element
`translate(1 2)` inside a `g` `translate(5 6)` unless the row says
otherwise. The scripted host asks every row both ways
(`svg_out_cases`).

| the way | Chrome 159 | Firefox | yonder |
|---|---|---|---|
| in `defs` (`defs1`) | 2,0,0,2,12,16 | the same | the same |
| a `use`'s original, in `defs` with no `g` (`uorig`) | 2,0,0,2,2,4 | the same | the same |
| in a symbol not instanced, with a viewBox or none (`sym1`, `sym2`) | 1,0,0,1,1,2 (2,0,0,2,12,24) | 2,0,0,2,2,4; 4,0,0,4,4,8 | as Chrome |
| in a `clipPath` `translate(5 6)` (`cp1`) | 2,0,0,2,12,16: the clipPath's counts | the same | the same |
| in a `mask`, `marker` or `pattern` `translate(5 6)` (`mk1`, `mr1`, `pt1`) | 2,0,0,2,2,4: theirs does not | the same | the same |
| `display: none` on itself: a shape, text, image, use or link (`dnl`, `Arect` to `Aa`) | 2,0,0,2,10,12: its own transform left out | the same | the same |
| `display: inherit` under a `g` `display: none` (`dni`, `Brect` to `Ba`) | 2,0,0,2,10,12 | 2,0,0,2,0,0 | as Chrome |
| a `g` `display: none` on itself or by inheritance (`Ag`, `Bg`, `gg`) | 2,0,0,2,12,16: laid out all the same | its own transform left out (2,0,0,2,10,12) | as Chrome |
| under a `g` `display: none` (`dna`, `Crect` to `Cac`, `hsvr`, `tg`) | 2,0,0,2,12,16: all counted | nothing from the hidden `g` down counted, an svg's x and y aside (2,0,0,2,0,0) | as Chrome |
| under a link, svg, text or switch `display: none` (`Aac`, `ag`, `sg`, `swn`) | nothing below it counted, an svg's x and y aside | the same | the same |
| a nested svg `display: none` at x 10 y 10, `translate(3 4)`, viewBox `0 0 10 10` at 20 (`dnsv`, `dnsvr`) | 2,0,0,2,20,20; inside 1,0,0,1,10,10 (2,0,0,2,30,40): its x and y alone | 2,0,0,2,0,0; inside 2,0,0,2,10,10 | as Chrome |
| the same svg under a `g` `display: none` (`hsv`, `hsvr`) | 4,0,0,4,26,28; inside 2,0,0,2,15,18: all counted | 2,0,0,2,0,0 | as Chrome |
| a `clipPath`, `mask`, `pattern`, `symbol` or `defs` `display: none` (`cpnr`, `mknr`, `ptnr`, `synr`, `dfnr`) | 2,0,0,2,0,0 (the symbol's 1,0,0,1,0,0): what it holds is not laid out | the same, but the symbol's 2,0,0,2,0,0 | as Chrome |
| a `marker` `display: none` (`mrnr`) | 2,0,0,2,2,4: laid out all the same | 2,0,0,2,0,0 | as Chrome |
| a `switch` child, chosen or not (`sw1` to `sw3`, `swc`) | the chosen counted (2,0,0,2,12,16), the others not (2,0,0,2,10,12) | all counted | InvalidStateError: yonder evaluates no conditional attribute (DEBTS.md) |
| inside a `foreignObject` (`fosvg`, `fo1`) | 1,0,0,1,1,2 (4,0,0,4,104,144) | 1,0,0,1,1,2 (2,0,0,2,42,56) | InvalidStateError: yonder lays none of it out (DEBTS.md) |
| a `foreignObject` itself, x 3 y 4 (`fon`) | 2,0,0,2,12,16: its x and y not counted | the same | the same |
| a nested svg of zero width or height at x 10 y 20, `translate(3 4)`, a viewBox or none (`zw`, `zh`, `zwv`) | 2,0,0,2,26,48; inside 1,0,0,1,14,26 | 2,0,0,2,6,8; inside 1,0,0,1,4,6 | as Chrome |
| a nested svg's unreadable viewBox, laid out (`mvb`, `mvbh`) | read as none: inside 1,0,0,1,11,22 | the svg itself 2,0,0,2,0,0; inside the same, but 1,0,0,1,10,20 under the `g` | InvalidStateError (DEBTS.md) |
| the same svg `display: none` (`mvbn`) | 2,0,0,2,20,40; inside 1,0,0,1,10,20 | the svg itself 2,0,0,2,0,0; inside the same | as Chrome: its viewBox is never read |
| a nested svg's viewBox of zero width, laid out (`zvb`, `zvbh`) | read as none: inside 1,0,0,1,11,22 | the svg itself 2,0,0,2,0,0; inside 1,0,0,1,1,2, under the `g` 1,0,0,1,0,0 | as Chrome |
| `visibility: hidden`, `opacity: 0` (`Drect` to `Dac`, `vh`, `op0`) | in the scene: all counted | the same, but a nested svg's own leaves its x and y out | as Chrome |
| `translate`, `rotate`, `scale` or `transform-origin`, in `defs` or shown (`dtp1` to `dtp4`, `tp1` to `tp4`) | counted (2,0,0,2,18,24 for translate 3px 4px) | the same | InvalidStateError (DEBTS.md) |
| the outermost svg `display: none` (`hr1`), detached, in a document with no browsing context | identity | the same | the same |
