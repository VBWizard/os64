# SVG text: drawn

yonder draws an SVG's `<text>` and `<tspan>` in inline SVG, in SVG
images, and in a canvas's `drawImage` of an SVG image. This is slice (a).
Slice (b) is the measure: `getBBox` on text and tspan, and
`getComputedTextLength`, read from the same layout the painter draws.
The per-character members, `textLength` and `rotate` come after (b).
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
| SVG's white space: newlines and tabs are spaces, runs collapse across the whole text and its ends are stripped; `xml:space="preserve"` and `white-space: pre`, `pre-wrap` and `break-spaces` keep every space | drawn |
| `display: none` on a tspan | its characters leave the layout |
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
| laid | `text_layout`: white space, faces, positions, pieces, anchors | per segment: its glyph references, scale and box | the adapter's end (`text_end`) |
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
  advance, with letter-spacing after every character. The letter-spacing
  inherited across the inline root is flow's computed length, as its size
  is.
- A chunk's anchor shifts the whole chunk by its advance total A: -A/2
  for middle, -A for end.
- A segment's box: x spans its pieces, y = baseline - ascent, and height =
  ascent + descent, from the face's metrics rather than the ink. A text's
  box (its leaves' boxes, which libsvg unites) stands for its glyphs
  wherever bounds are taken.
- Each segment's baseline is its `alignment-baseline` unless that is auto
  or baseline, else its inherited `dominant-baseline`. `middle` moves the
  segment down by half the x-height, read from the top of the unhinted
  "x" outline. `central` moves it down by (ascent - descent) / 2. Chrome
  honours both on a tspan as well as on a text, and yonder does the same.
  alignment-baseline is not inherited: a tspan inside an aligned one keeps
  its own, auto, as Chrome draws it (the kit's `svgt_nested.html`).
  Firefox ignores alignment-baseline.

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
  positions, families, every omission, the cache (a repaint makes no
  outline, eviction, a full cache, trim, a ledger move), every allocation
  refused on both ledgers, and the image road.
- `tools/test_svg_glyphs.inc` (`--paint`): a glyph leaf paints exactly the
  pixels a path holding its outlines paints, in one batch and in several,
  filled and stroked, with every allocation refused.
- `tools/pages/svg-text.html` is the page to judge by eye.
