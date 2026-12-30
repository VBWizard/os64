# OpenType ligatures in Os64 text and Yonder

**Implementation based on integration-1211 `097b57572`.** The product test is the
Google profile menu. The engineering test is that a font can turn a sequence
of glyphs into one, with the same result in measurement, drawing and hit
testing. The page keeps its original text. The renderer uses the selected
font's rules independently of the site, class, family name or icon spelling.

## What fails and what we measured

At 24 px the word `settings` in Google's static Material Icons font takes
192 px on the unshaped path and paints **zero** pixels. Supply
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
  These measurements exercise rendering by ID. The baseline ran with substitution disabled.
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
before widening the supported profile.

**Live menu, 2026-12-29, build `02799663c`.** The profile frame declared
86 faces and held zero font files. Its first reported source was face 76,
`Google Symbols`, skipped for `format(woff2)`. The next 23 source lines
covered other faces, so the report had room to show a second source for
that rule. A retained run requested `Google Symbols` and drew in
`DejaVu Sans`. That fallback explains the visible names. The format check
runs before fetch, so the skipped source produces no fetch error.

### Live menu with WOFF2

On 2026-12-29, build `9c27f9eef` fetched a 574,820-byte Google Symbols
WOFF2. The profile frame recorded a failed source and a retained run
using DejaVu Sans. The matching public Google Symbols v478 file
(SHA-256 `2008387b34a0db5c53209bffd978121a6aa6cf3ea7d4ff059aa5fddd0fb5ef6c`)
has a `FILL` axis from 0 to 1. The [S9b](PILE3.md#web-fonts-slice-s9)
reader returned UNSUPPORTED for that file on the host.

For a separate host check, FontTools instantiated the default `FILL=0`
and repackaged the result as static WOFF2. At 24 px the production
decoder and text engine produced one visible glyph with the expected ID
for each of 5,143 required ligatures. The type 7 lookup wraps five
type 4 subtables. Together they use 65,328 of the 131,072 input components
allowed per plan. Recheck that margin when testing another font version.
The signed-in menu still needs verification of the selected face,
spacing and actions on hardware.

Yonder's font worker accepts plain SFNT and unwraps WOFF 1 and
WOFF2. The [variable resolver](VARIABLE_FONTS.md) accepts the quoted
`woff2-variations` hint and `tech(variations)`. Its base opener accepts
TrueType variable outlines. The static API rejects `fvar`. Both exclude
collections and CFF2. If the page has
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
layout arguments plus a checked feature mask (`LIGA`, `RLIG`, and
`RCLT` on variable faces). Keep
`os64_text_layout` equivalent to mask zero. Do not extend the caller-sized,
unversioned `os64_text_layout_t` or change the backend v1 table. Reject
unknown bits and nonzero features outside proportional UTF-8 Western v1.
Existing terminal cells, native editors, controls and Canvas calls keep
their current behavior. Consumers opting in get the same immutable run,
mask drawing and outline APIs. Deploy an opting-in libflow with the
matching libos64. The property inventory and `flow_style_t` also change.
Rebuild libgarb, libflow, libdom and Yonder together.

Compile a read-only plan lazily on the context's `text_file`
(`text_internal.h`, `text_cache.c`). This object already owns the
immutable SFNT bytes and is shared across sizes. Static plans use three mask slots.
[Variable plans](VARIABLE_FONTS.md#s9c3--select-substitutions-for-the-instance)
also depend on the selected feature substitution table. Verify the glyph count against the opened
face before using a plan. Keep face identity, CSS ranges, size, raster masks and per-run scratch
out of the shared index. Cache each nonzero feature mask independently. Initialize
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
   variations on static faces. Variable instances select the first
   matching supported record. Absence is ordinary. Ignore unrelated tables.
2. For this Latin profile use `latn`, falling back to `DFLT` if the script
   is absent. Take the default LangSys. Eligible input is U+0021–007E
   (including digits and underscore) or a decoded W1 Latin letter
   (`os64_w1_latin`). Split at other scripts and whitespace. No cross-language
   search for a feature tag. Read the listed indices and include the
   required feature index when it differs from 0xFFFF. A required feature
   outside the supported set makes this profile inapplicable. For a nonzero
   mask an indexed required feature stays active even when its tag is off.
   A zero mask bypasses GSUB entirely.
3. Select reachable `rlig` and `liga` lookups by tag and mask, deduplicate
   shared indices, and run them in LookupList order in one stage. Preserve
   subtable order and LigatureSet order. Variable faces can also
   request `rclt`. Support zero flags, type 1 formats 1 and 2, type 4
   format 1 and type 7 format 1 wrapping either at one level. Validate
   Coverage 1 sorted IDs or Coverage 2 sorted disjoint ranges with
   consecutive coverage indices and nonzero in-range glyph IDs.
   Require matching array counts and at least two components per
   ligature. An unsupported lookup exclusive to optional `rclt` allows
   one retry without that bit. Otherwise reject unsupported selected
   behavior as a unit. Do not approximate lookup flags.
   Unselected scripts and features do not veto a Latin lookup.
4. Sort each lookup's rule references by glyph sequence with a heap
   sort. Each prefix occupies a contiguous range narrowed by two binary
   searches per component. Store original subtable and rule priority.
   A 256-bit filter skips lookahead for IDs that cannot begin a rule.
   Collisions pass through to the full search. At each position choose the
   earliest matching rule, even if a later one is longer. Keep the first
   duplicate. Advance past the replacement in this pass. A subsequent
   lookup can consume it. Compact left to right with read/write cursors,
   without repeatedly moving the suffix.

Ceilings per plan are 1 MiB of GSUB, 4,095 SFNT entries,
16 active lookups, 256 selected subtables, 16,384 ligatures,
8,192 single mappings, 131,072 total ligature components and 64
components per rule. Charge repeated references and
expanded ranges as work. Bound directory, language, feature and lookup
index visits together to 65,536. Cap plan plus builder scratch at 2 MiB
per file within the context budget. Bound run matching by active passes
times input count times maximum depth, with at most 64 original clusters
in a merged span. Treat an overlong candidate as ineligible, preserving
the shorter matches and the rest of the run. No recursion. Measure the
high end before increasing caps. The measured icon font has 13,847 distinct nonempty prefixes.

Cache deterministic absence, invalid data and structural refusals with
distinct internal reasons. Discard a partial plan and use ordinary layout
for that face and feature mask. Each mask has a status and one reference
per rule borrowing the validated component bytes. The same lookup can
occur in more than one mask. This keeps allocation and cleanup local to
one request. An unsupported optional lookup must leave a required-only
request usable. Charge allocations to `text_alloc`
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
  whole declaration before publication. The list limit is 64 tags. Preserve valid unknown tags
  for computed style without acting on them. Honor explicit low-level
  `"rlig" 0` subject to the mask and required-index rules above.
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

The implementation board separates local evidence from hardware acceptance.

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

## Verification on integration-1211

The hosted FreeType path agreed with HarfBuzz on all 2,234 distinct names
in the pinned static font. At 24 px each returned one placement, a 24 px
advance, the original bytes and two caret stops. The gear (908) painted
272 nonzero pixels. The offline tests use synthetic tables and the
repository's DejaVu Sans. Run `python3 -I tools/test_text_host.py --real`,
`bash tools/test_garb_host.sh`, `bash tools/test_libflow_host.sh`,
`bash tools/test_webfont_host.sh`, `bash tools/test_dom_host.sh --members`,
`bash tools/test_dom_host.sh --canvas` and `bash tools/test_yonder_scripts_host.sh`.
Set `YONDER_GRAFT_FONTS_ONLY=1` for the focused Yonder font cases.

### Layout cost

The same driver on both revisions timed fresh `flow_layout` calls against
the Wikipedia HTML corpus (797,390 bytes) at 800 × 600, using the hosted
Os64 FreeType port and a single DejaVu Sans regular face at each requested
size. The document and cascade were prepared once per process. The timer
counts process CPU time and excludes teardown, painting, scripts and I/O.
Six pairs of launches alternated order on one CPU. Each discarded three
warmups and kept six samples. Both builds produced 7,098 text runs.

| Host build | Median ms (36) | Middle 50% ms | Glyphs | Joined Latin f sequences |
|---|---:|---:|---:|---:|
| `097b57572` | 54.59 | 54.33–55.52 | 81,953 | 0 |
| With ligatures | 53.61 | 52.88–54.12 | 81,751 | 197 |

The observed difference was −1.8%. This includes the W1 fast path for
ASCII punctuation and spaces. Host load varied between trials. Treat
this as a check for layout regressions on this page. A full browser load
includes work outside this measurement. A control with the GSUB
directory tag masked in a temporary copy of the same face returned
81,953 glyphs on both builds (medians 56.12 and 53.55 ms).

A separate optimized host probe built and released the two-feature plan
1,000 times from resident bytes using the font's glyph count from
`maxp`. Material Icons averaged 326 µs per build and release and retained
35,896 charged bytes while live. DejaVu Sans used 0.23 µs and 216 bytes.
The hosted text test checks reuse across sizes and a 4,096-character
repeated prefix at the 64-component and 131,072-total-component limits.

From the implementation tree, choose an available CPU for `taskset`.

```sh
work=$(mktemp -d)
mkdir "$work/base"
git archive 097b57572 userland tools abi shared | tar -xC "$work/base"
python3 -I tools/bench_ligatures.py "$work/base" "$work/before"
python3 -I tools/bench_ligatures.py . "$work/after"
for order in 'before after' 'after before' 'before after' 'after before' 'before after' 'after before'
do
    for build in $order
    do
        taskset -c 6 "$work/$build" tools/html_corpus/wikipedia-html.html \
            userland/libfreetype/fixtures/DejaVuSans.ttf 6 >>"$work/$build.ms"
    done
done
python3 -c 'import statistics as s, sys
for f in sys.argv[1:]:
    print(f, s.quantiles(list(map(float, open(f))), n=4))' "$work/"*.ms
```

### Guest page

Put `tools/pages/ligatures.html`, the digest-checked TTF as `ligatures.ttf`
and its two WOFF copies in the same directory. Generate the second
copy with FontTools 4.69.1 and Brotli 1.2.1.

```sh
python3 -I tools/pages/sfnt_to_woff.py ligatures.ttf ligatures.woff
python3 -c 'from fontTools.ttLib.woff2 import compress; compress("ligatures.ttf", "ligatures.woff2")'
```

The WOFF2 copy is 128,380 bytes, SHA-256
`edced02982f08040235c666a023485b13b846ba954211fb3f25aa169e553aeb6`.
In QEMU at 100%, the three rows showed the same icons. With the gallery
inside an iframe, the record showed `SymbolsW2: open WOFF2 (128380 bytes)`
and `SymbolsW2 -> Material Icons (joined ASCII)`.

Keep the [upstream license](https://github.com/google/material-design-icons/blob/master/LICENSE)
with redistributed copies. The offline host suites need neither download.

In the SFNT and WOFF 1 check the two rows matched at 90%, 100% and 125%. Chrome 159 at
830 px wide showed the same icon order and spacing, 32 px gear and
256 px blank control as the guest at 100%. The prose was readable in
both, with small differences in text metrics. Turning off common
ligatures left the required gear visible. Explicitly disabling `rlig`
left eight blank advances. Clicking the first gear navigated to `#hit`.
This checks a local link, leaving signed-in account actions to the
separate live test.

For a frame check, put `tools/pages/testframe.html` beside the guest
page and open it with frames and diagnostics enabled. In QEMU both rows
rendered as icons. After closing the window the record still paired
`SymbolsTT` and `SymbolsW` with `Material Icons (joined ASCII)` in frame
1 and reported open SFNT and WOFF files. The local page exercises known
fonts. The live menu uses a different family, as the frame capture above
shows.

The scripted browser fixture uses a synthetic face whose `fi` replacement
is wider than its source. It checks arrival, emergency wrapping and
CSS overrides. A live DOM range over the first letter measures 12 px
when joined, 4 px after copying another element's computed `font-variant`
of `none`, and 12 px after resetting it to `normal`. Switching off the
ligature longhand and overriding it with `"liga" on` repeats the change
without changing the source characters.

The DOM view tests cover both computed shorthand accessors for the eight
supported caps and ligature pairs. They compare against Chrome 159 and
reapply each nonempty result to a fresh style. `normal` and `none` stand
alone. A combined value puts ligatures before caps. With `small-caps`
and `none`, the shorthand is empty because no value represents both.

The local sanitizer runs included leak checks. The real text suite passed
20,340 checks, web fonts passed 396, and libflow passed 2,057,523.
The CSS declaration suite passed 862 cases. Both target and sanitized
JavaScript engines passed 1,937 DOM member and 653 Canvas checks each.
The scripted Yonder suite at `51a419f0c` passed 37,061 checks with frames
off and 78,306 with frames on. With frame font reporting, the focused
frame font suite passed 12 checks with frames off and 156 with frames on.
The native build and guest used a matched set of libraries from the
same worktree.

### Independent live check

Open [Ligature Symbols](https://kudakurage.com/ligature_symbols/) and
compare the Symbol and Ligature columns. The first four names should
produce a grid, two sheets, scissors and a backspace key. Their names
should remain readable in the next column. This exercises standard
`liga` with a type 4 lookup, complementing the local `rlig` example.

On 2026-12-29 Yonder build `02799663c` in QEMU rendered those icons
over HTTPS. The page record showed one open font, `LigatureSymbols-2.11.woff`
(62,636 bytes), and a separate HTTP picture refused as mixed content.
The WOFF SHA-256 was
`ab5a938f65700707f296114aa7c3ac2cee482099ddb4b208097b368c6067273b`.
For a separate host check, shape the text of each nonempty Symbol cell at
24 px with both ligature features enabled. Compare its single visible
glyph with the same face's character map entry for the hexadecimal
Unicode column. All 239 rows matched in both the unpacked WOFF and the
site's TrueType alternative. With features off, the first four names
gave 5, 4, 3 and 9 placements respectively. On hardware, the independent
visual check of the live page passed for every symbol. Google Symbols
acceptance remains open for the signed-in menu.

## Implementation board

| Slice and tasks | Status | PR |
|---|---|---|
| L1 Rule reader and plan | Verified locally | #1089 |
| L1.1 Validate the SFNT, default language, features and coverage | Implemented | #1089 |
| L1.2 Index ordered substitutions and bound allocation and work | Implemented | #1089 |
| L1.3 Exercise synthetic tables and the reference corpus | Verified locally | #1089 |
| L2 Opt-in text layout | Verified locally | #1089 |
| L2.1 Resolve eligible spans and place replacements | Implemented | #1089 |
| L2.2 Verify fallback, carets, masks, outlines and lifetime | Verified locally | #1089 |
| L3 CSS and Yonder | Verified locally | #1089 |
| L3.1 Parse, cascade and serialize feature controls | Implemented | #1089 |
| L3.2 Shape measured and retained fragments consistently | Implemented | #1089 |
| L3.3 Test host integration and build native binaries | Verified locally | #1089 |
| L3.4 Round-trip computed `font-variant`. ADDED 2026-12-29 after review found an invalid shorthand could drop a ligature opt-out | Verified on host and in QEMU | #1089 |
| L4 Product proof | In progress | #1089 |
| L4.1 Exercise static SFNT and WOFF fixtures in the guest | Passed in QEMU | #1089 |
| L4.2 Check hardware and the live menu separately | Local hardware page passed, signed-in menu pending hardware | #1089 |
| L4.3 Measure full layout before and after with real fonts. ADDED 2026-12-29 for review of heavy-page cost | Verified locally | #1089 |
| L4.4 Inspect frame font sources and the faces in retained runs. ADDED 2026-12-29 because the live icon labels persist and the root record omits frame fonts | Verified on hardware, WOFF2 skipped and DejaVu Sans used | #1089 |
| L4.5 Verify the frame report against hosted frame tests and a native build. ADDED 2026-12-29 to check isolation and fallback reporting | Passed on host and in QEMU | #1089 |
| L4.6 Prioritize sources for sampled families across frames. ADDED 2026-12-29 because 73 faces in an earlier frame exhausted the source report before the menu | Passed on host and in QEMU | #1089 |
| L4.7 Check an independent live icon font. ADDED 2026-12-29 to verify standard ligatures while the profile menu awaits WOFF2 | Passed on hardware, in QEMU and on host | #1089 |
| L4.8 Identify the remaining menu dependency. ADDED 2026-12-29 because the frame fetched WOFF2 and still fell back | Variable face confirmed on host, static instance passed | #1091 |
