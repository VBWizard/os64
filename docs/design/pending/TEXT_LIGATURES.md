# OpenType ligatures in Os64 text and Yonder

**Proposed design against userland `3f08cc95b`.** The product test is the
Google profile menu. The engineering test is that a font can turn a sequence
of glyphs into one, with the same result in measurement, drawing and hit
testing. The page keeps its original text. No icon names, class names,
family names or site checks belong in the renderer.

## What fails and what we measured

At 24 px the word `settings` in Google's static Material Icons font takes
192 px in the current Os64 text engine and paints **zero** pixels. Supply
the font's replacement glyph ID to the same Os64 rasterizer and it paints
a gear with a 24 px advance. A fallback face can instead show the literal word.
These symptoms call for different checks.

| UTF-8 input | Os64 placements | Advance in px | Reference glyph ID | Its Os64 advance in px | Nonzero mask pixels |
|---|---:|---:|---:|---:|---:|
| `menu` | 4 | 96 | 687 | 24 | 144 |
| `settings` | 8 | 192 | 908 | 24 | 272 |
| `account_circle` | 14 | 336 | 809 | 24 | 290 |
| `logout` | 6 | 144 | 1126 | 24 | 140 |
| `manage_accounts` | 15 | 360 | 1660 | 24 | 209 |

Reproduction inputs and method

- [Static v145 TTF](https://fonts.gstatic.com/s/materialicons/v145/flUhRq6tzZclQEJ-Vdg-IuiaDsNZ.ttf)
  from the [Google Fonts stylesheet](https://fonts.googleapis.com/icon?family=Material+Icons)
  and [MaterialIcons-Regular.ttf](https://github.com/google/material-design-icons/blob/master/font/MaterialIcons-Regular.ttf)
  matched at 356,840 bytes, SHA-256
  `ef149f08bdd2ff09a4e2c8573476b7b0f3fbb15b623954ade59899e7175bedda`.
  Match the digest before comparing IDs. The URLs can change.
- Use the hosted Os64 FreeType port built by `tools/test_text_host.py --real`,
  normal hinting, one face, UTF-8 Western v1, no tracking. Read the layout
  view and count nonzero coverage bytes of the pinned images. Independently
  pass the reference ID to `text_image_get` on that face and unpin it.
  These measurements exercise rendering by ID. Os64 did not perform
  the substitution.
- HarfBuzz 8.3.0, default OpenType functions, scale 1536 on each axis,
  guessed segment properties. For `settings`, `liga=0` still gives 908.
  `rlig=0` gives 32 18 33 33 22 27 20 32. The font uses **required**
  ligatures. In contrast, the repository's DejaVuSans.ttf uses standard
  `liga` for Latin `ffi` (5044, or 73 73 76 with `liga=0`).
- The icon font has a 61,380-byte GSUB 1.0 table. Latin default language
  selects `rlig`, lookup 0, type 4, flags 0, Coverage format 2. Expand
  the 34 sets in file order, mapping input IDs back through the ASCII
  character map. The 2,235 rules contain 26,110 components. The longest
  name, `signal_wifi_statusbar_connected_no_internet_4`, has 45.
  Of 2,234 distinct names, 807 have another name as a proper prefix.
  The spelling `flourescent` occurs twice, first 1627 then 2212.
  Keeping the first rule per identical input and shaping each distinct
  name separately with HarfBuzz gave 2,234 agreements. A last-write-wins
  dictionary gets that duplicate wrong.

**Check the actual menu separately.** These public font samples do not
identify the profile frame's font. Start with the owning document's
[font diagnostics](YONDER_DIAGNOSTICS.md) under “The page’s fonts”.
Record a sanitized sample of the text, the computed family, spacing and
feature settings, the selected source format, and the face that supplied
the input glyphs. A listed face does not prove which glyphs won. Use a scoped host
trace at resolution if needed. Keep account data and private URLs out of
fixtures. If the menu uses a different table profile, revisit these bounds
before committing to the implementation.

Yonder's `webfont.c` accepts plain SFNT and unwraps WOFF 1.
`yonder.c` skips advertised WOFF2 and `make_sfnt` rejects a sniffed WOFF2.
The FreeType port rejects collections, `fvar` and CFF2. If the page has
no usable source, record that as a separate loading dependency
([PILE3 web fonts](PILE3.md#web-fonts-slice-s9)). A CSS range excluding
the name's letters, or a face needed solely by generated content that
escaped the character census, can also prevent selection. Substitution
cannot repair any of those cases.

## Boundary and lifetime

Put the substitution step in `userland/libos64`, between character lookup
and final placement. Keep layout, kerning and rasterization in their
present owners. Use HarfBuzz as the independent host reference. A full
shaper port would need a target build, an allocation contract and decisions
on scripts, direction and positioning beyond the two features exercised
here. Reconsider it before adding contextual substitution, mark handling,
GPOS or complex scripts to this small implementation.

Add a separate `os64_text_layout_features` entry taking the existing
layout arguments plus a checked feature mask (`LIGA`, `RLIG`). Keep
`os64_text_layout` equivalent to mask zero. Do not extend the caller-sized,
unversioned `os64_text_layout_t` or change the backend v1 table. Reject
unknown bits and nonzero features outside proportional UTF-8 Western v1.
Existing terminal cells, native editors, controls and Canvas calls keep
their current behavior. Consumers opting in get the same immutable run,
mask drawing and outline APIs. Deploy an opting-in libflow with the
matching libos64.

Compile a read-only plan lazily on the context's `text_file`
(`text_internal.h`, `text_cache.c`). This object already owns the
immutable SFNT bytes and is shared across sizes. The supported backend
opens one static face per file. Verify the glyph count against the opened
face before using a plan. Keep face identity, CSS ranges, size, masks,
enabled features and per-run scratch out of the shared index. Initialize
the new state in `file_take`, release it in `file_release`. No global
cache or page pointers. The caller already serializes the context.

## Reading and applying the rules

Follow the [OpenType common tables](https://learn.microsoft.com/en-us/typography/opentype/spec/chapter2),
[GSUB type 4 and extension type 7](https://learn.microsoft.com/en-us/typography/opentype/spec/gsub)
and [standard ligature feature](https://learn.microsoft.com/en-us/typography/opentype/spec/features_ko#tag-liga).

1. Read big-endian fields from bounded slices of the owned SFNT. Locate
   one unambiguous GSUB table. Check offsets against the correct parent,
   array counts against remaining bytes before multiplication, and each
   index before dereference. Accept GSUB 1.0 and 1.1 with null feature
   variations. Absence is ordinary. Ignore unrelated tables.
2. For this Latin profile use `latn`, falling back to `DFLT` if the script
   is absent. Take the default LangSys. Eligible input is U+0021–007E
   (including digits and underscore) or a decoded W1 Latin letter
   (`os64_w1_latin`). Split at other scripts and whitespace. No cross-language
   search for a feature tag. Read the listed indices and include the
   required feature index when it differs from 0xFFFF. A required feature outside the
   supported set makes this profile inapplicable. An indexed required
   feature stays active when the optional feature is off.
3. Select reachable `rlig` and `liga` lookups by tag and mask, deduplicate
   shared indices, and run them in LookupList order in one stage. Preserve
   subtable order and LigatureSet order. Support zero flags, type 4
   format 1 and type 7 format 1 wrapping type 4 at one level. Validate
   Coverage 1 sorted IDs or Coverage 2 sorted disjoint ranges with
   consecutive coverage indices, matching set count, component count
   at least two and nonzero in-range glyph IDs. Reject unsupported
   selected behavior as a unit. Do not approximate lookup flags.
   Unselected scripts and features do not veto a Latin lookup.
4. Index each lookup by a prefix tree over glyph IDs. Store original
   subtable and rule priority at terminals. At each position choose the
   earliest matching rule, even if a later one is longer. Keep the first
   duplicate. Advance past the replacement in this pass. A subsequent
   lookup can consume it. Compact left to right with read/write cursors,
   without repeatedly moving the suffix. Use sorted edges and bounded
   search, including during construction (sort bounded rule references
   with their original priorities, then build from common prefixes).

Proposed initial ceilings per file are 1 MiB of GSUB, 4,095 SFNT entries,
16 active lookups, 256 selected subtables, 8,192 rules, 65,536 total
components and 64 components per rule. Charge repeated references and
expanded ranges as work. Bound directory, language, feature and lookup
index visits together to 65,536. Cap plan plus builder scratch at 2 MiB
per file within the context budget. Bound run matching by active passes
times input count times maximum depth, with at most 64 original clusters
in a merged span. Treat an overlong candidate as ineligible, preserving
the shorter matches and the rest of the run. No recursion. Measure the
high end before increasing caps. The measured icon font has 13,847 distinct nonempty prefixes.

Cache deterministic absence, invalid data and structural refusals with
distinct internal reasons. Discard a partial plan and use ordinary layout
for that face and feature mask. Store validated lookups once with their
feature membership and keep a status per mask. An unsupported optional
lookup must leave a required-only request usable. Charge allocations to `text_alloc`
and free scratch on all exits. Propagate actual memory or context-limit
failures through the existing retry and failure contract. Do not cache
transient refusals or let cache pressure silently change the measured width.

## From input bytes to a retained run

- Keep the existing byte and placement limits, W1 decoding, composition
  and source byte boundaries. Count before substitution. Use the existing
  worst-case placement storage for provisional IDs and spans. Avoid a
  second million-entry run buffer.
- Split `text.c:resolve` so `covers` and backend character lookup choose
  the first eligible face **before** calling `text_image_get`. Match
  contiguous input IDs of the same opened outline face. Respect each
  source character's `unicode-range`. A replacement ID needs no Unicode
  mapping. A glyph with no ink or zero advance can be a valid component.
  Face priority takes precedence over ligature formation. Bitmap
  fallback, missing input, tabs, controls, extra markers and text item
  boundaries stop matching.
- For unchanged spans preserve the existing resolution path, including
  render-time fallback and the zero-advance marker. For a match render
  the final ID directly in the chosen face. A missing, unsupported or
  nonpositive-advance result replays that original span once through
  ordinary layout without substitution. Preserve hard errors. Work one
  eligible face span at a time. Slide its compacted records to the right
  edge of that span's reserved slots, then emit forward. Read the next
  record into a local before writing. Each unread record still has at
  least one reserved slot even if the current record expands back to
  its original length. Track pinned images by emitted count. Release temporary pins on failure.
- Apply pair adjustment to final adjacent IDs in the same face. Retain
  the existing monotonicity guard, wide arithmetic, ink union, tab stops
  and font metrics. A merged placement owns the half-open byte span
  from the first component through the last. Keep the original byte copy.
  Apply tracking once at its trailing edge. One mask and one outline
  refer to the same replacement.

**First release treats a ligature as one display cluster.** For
`settings` at 24 px the run has one placement `[0,8)`, and carets
`(0,0)` and `(8,1536)` in 26.6 units. A hit at 12 px chooses byte 8.
A width of 23 px fits zero bytes. Interior byte queries snap by bias.
The existing selection API requires legal endpoints. Yonder's
`geometry.c` rounds a nonempty range outward and a point backward.
DOM offsets, copying and search keep the source characters. This trades
away interior caret positions and emergency breaks even for `fi`.
Keep native editing off this path. Finer caret geometry and reshaping
across emergency breaks belong together in a later change.

## CSS and line layout

Implement the two controls in `libgarb` and `libflow` before enabling
optional ligatures by default. Follow [CSS Fonts 4](https://www.w3.org/TR/css-fonts-4/#feature-precedence)
and [CSS Text 3](https://www.w3.org/TR/css-text-3/#letter-spacing-property).

- Inherit the two properties independently. Start with both features
  on. Support `font-variant-ligatures` normal, none, common-ligatures
  and no-common-ligatures for the standard feature. Nonzero letter
  spacing suppresses optional ligatures. Apply `font-feature-settings`
  last, including explicit re-enabling. Parse normal or a comma list
  of quoted four-character printable ASCII tags with omitted value,
  on, off or nonnegative integer. Last occurrence wins. Validate the
  whole declaration before publication. Preserve valid unknown tags
  for computed style without acting on them. Honor explicit low-level
  `"rlig" 0` in this profile unless required by the LangSys index.
  Neither variant none nor tracking turns off `rlig`.
- Cover CSS-wide keywords, `font` resets, `font-variant` shorthand,
  inheritance through pseudo-elements, declaration replacement, style
  copies and computed serialization. Keep the effective features in
  layout equality and reuse decisions. Check the property tables,
  shared structure consumers and host source lists when adding fields.
- Pass one policy through `libflow/layout.c` measuring (`run_try`) and
  final placement (`run_of`) for the same text. Keep auxiliary calls
  such as tab-stop measurement explicit. Preserve measurement window
  boundaries in segments so regrouping cannot create a match across
  a byte cap or a width-driven split. Do not match across spaces or
  tabs that the breaker may trim or redistribute. `word_pieces`,
  `trailing_spacing`, intrinsic sizes, `flow_line_cut`, first-glyph
  protection, paint and hit tests must agree on the final cluster.
  A ligature wider than the line overflows intact in this profile.
  Recompute geometry on font arrival and feature changes, including
  frame documents and retained layouts.

## Delivery and acceptance

These are proposed implementation slices. No implementation status or
hardware pass is implied.

| Slice | Evidence required to close it |
|---|---|
| 1. Rule reader and plan | Synthetic tables exercise both coverages, duplicate inputs, shorter-first priority, scripts, required indices, shared and chained lookups, extensions, malformed fields, each cap and cleanup. Compare the pinned icon corpus and DejaVu against HarfBuzz. |
| 2. Opt-in text layout | Extend `tools/test_text_host.py --real` and fake vectors. Cover zero-width components, range holes, split faces, failed replacement, pair adjustment, spacing, UTF-8 offsets, masks, outlines, retention, eviction and allocation failure. Existing vectors and grid behavior stay green. |
| 3. CSS and Yonder | Test cascade and toggling in libgarb and libflow, both layout passes, prefix names, wrapping, ellipsis, DOM ranges, click bounds, late font swap, iframe and geometry reuse. Run webfont, libflow and scripted Yonder host tests plus native builds. |
| 4. Product proof | Exercise a local static SFNT and WOFF fixture at multiple zooms in QEMU and on hardware. Compare normal prose and an icon row with a reference browser. Verify the actual profile menu's selected face, glyphs, spacing and actions separately. Keep this row open if loading or another dependency blocks it. |

Use small original fixtures in the normal offline suite. Keep public font
comparisons reproducible by digest outside that suite. Run ASan, UBSan
and LeakSanitizer including failure paths. Record cold plan cost, retained
bytes across sizes, repeated layout time and ordinary prose cost against
the same build without shaping. Exercise a long repeated-prefix input and
a no-GSUB face. A timing regression needs measurement before widening
default use.
