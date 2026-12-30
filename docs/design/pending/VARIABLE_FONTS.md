# Variable web fonts in Yonder

**S9c · reviewed design · 2026-12-29 · integration-1211 `1e6f67e7b`**

Review evidence is in the [browser and coordinate captures](VARIABLE_FONTS_CAPTURES.md)
and [WPT expectations](VARIABLE_FONTS_WPT.md). The implementation gates
below cover the nine review questions raised against `b849186f7`.

Give each open TrueType variable instance its own immutable face. Let two spans
use the same downloaded file at the same size with different axis values.
Measurement, glyph selection, painting and hit testing must agree for each
span, including while both old and new layouts are alive.

The [S9c task list](PILE3.md#s9c-variable-web-fonts) follows S9b. This
proposal extends the [font contracts](../completed/FONT_CONTRACTS.md) and
[Western ligature profile](TEXT_LIGATURES.md). The shipped contracts stay
in force until their implementing changes land.

## What the profile menu needs

The [public face used for the host check](TEXT_LIGATURES.md#live-menu-with-woff2) is
Google Symbols v478, 574,820 bytes, SHA-256
`2008387b34a0db5c53209bffd978121a6aa6cf3ea7d4ff059aa5fddd0fb5ef6c`.
The GSUB table occupies 164,470 of 1,048,576 bytes (15.7%).
It has 7,885 glyphs, TrueType outlines, one axis named `FILL` with
minimum and default 0 and maximum 1, and an identity `avar` mapping.
We have evidence for the downloaded file. The signed-in frame's effective
CSS axis values still need to be measured on hardware.

There are three separate decisions in this file.

1. At the S9b baseline the worker rejected `fvar` in the WOFF2 directory.
   The worker passes it through to Yonder’s instance-aware base opener.
2. FreeType can interpolate the outline at the requested coordinate.
   A scratch build with GX enabled and a coordinate set before sizing
   still produced eight placements for `settings`. The S9b GSUB reader
   declines a nonzero FeatureVariations offset.
3. Both `latn` and `DFLT` list `rlig` and `rclt`. Lookup 0 forms the icon
   from its name. Near full fill, a condition switches `rclt` to lookups
   1 and 2, which substitute single glyphs. A later unconditional record
   selects an empty lookup list for `rclt`. Taking just the base feature
   would apply lookup 2 even at zero.

| FILL | HarfBuzz ID for `settings` | IDs differing from FILL 0 across 5,143 names |
|---|---:|---:|
| 0 | 6743 | 0 |
| 0.5 | 6743 | 0 |
| 0.98993 | 6743 | 0 |
| 16220 / 16384 = 0.989990234375 | 6744 | 3,347 |
| 1 | 6744 | 3,347 |

Host reference, 2026-12-29. Decode the digest-matched WOFF2 to SFNT
without instancing. Enumerate the 5,143 spellings from lookup 0's five
extension subtables using the Unicode cmap. Shape each spelling in its
own fresh HarfBuzz 8.3.0 buffer, guessed segment properties, OpenType
functions, scale 1536 and the indicated design coordinate. An independent
FontTools walk applying the selected lookups in order agreed with HarfBuzz
on all 25,715 cases. Lookup 1 maps 3,054 glyphs and lookup 2 maps one. Multiple names share an output. A scratch build using
`rlig` alone had visible ink for all 5,143 names at 1 yet missed 3,347
IDs. These are reference and feasibility results. Production acceptance
requires running the original variable file through Os64.

## Decisions for review

- **Real axes in the first release.** Support explicit four-byte axes
  including custom axes, numeric CSS weight and per-face defaults.
  Both a default instance and an interpolated instance pass through the
  same API. No queries by site, family, tag spelling of a custom axis, or
  icon name. A default-only implementation would miss the switch above.
- **One immutable handle per instance.** Share the bytes and compatible
  substitution plans. Never move an existing face to a new coordinate.
  A retained run can need that face again for outlines after another span
  has been measured.
- **One bounded shaping extension.** Support axis-conditioned feature
  tables and single substitutions in the existing Western span engine.
  Use the same growth allowance for static and variable ligatures.
  Count single mappings separately and retain the per-file memory ceiling.
- **Ship web selection last.** Build the backend, text path and CSS plumbing
  in independently testable steps. Keep variable sources on today's
  fallback path until all three work together. **S9c.4 and S9c.5 are one
  integration change.** Keep the libgarb property, the Chrome style member
  change from inert to functional, both forms of `CSS.supports`, stylesheet
  `@supports`, `font-tech`, `font-format`, and source hints together.
  In the scripted host, start with a static family and override it inside
  a variation query with a legacy variable source. Before the change the
  query must stay false and the static family must draw. After it the
  query must succeed and the variable family must draw in root and frame.
  Check the [exact answers](VARIABLE_FONTS_CAPTURES.md#capability-answers)
  including negative quoted format queries. Test the pre-change behavior
  on the S9c.3 head.

The first profile covers single-face `glyf`/`loca` variable fonts with
`fvar` and `gvar`, whether delivered as plain SFNT, WOFF 1 or WOFF2.
Static TrueType and CFF retain their existing contracts. CFF2, collections,
VARC, named instance selection, system font configuration, axis animation,
automatic optical sizing, automatic width and slant mapping, general
contextual shaping and variation-dependent GPOS adjustments remain out of
scope. Explicit `opsz`, `wdth`, `ital` and `slnt` still work by tag.
Keep the [existing pair-positioning subset](../completed/FONT_CONTRACTS.md#backend-semantics-and-bounds).
Canvas and native callers gain no new CSS surface.

## S9c.2 · Reconstruction and immutable instances

### Close S9b.6 first

Use a small generated font whose `numberOfHMetrics` is strictly between
zero and the glyph count. Include distinct advances, negative bearings,
an empty glyph and a trailing glyph that repeats the last advance.
For each [WOFF2 horizontal metrics transform](https://www.w3.org/TR/WOFF2/#hmtx_table_format),
compare the reconstructed `hmtx` bytes against an independent SFNT
reference for every glyph. Bit 0 omits the first bearing array, bit 1
the trailing array. Flags 1, 2 and 3 reconstruct omitted bearings from
`xMin` (zero for an empty glyph). Make stored bearings differ from
`xMin` where possible. Reject flags 0, reserved bits and truncated arrays
with cleared outputs, no leak and a subsequent successful decode. Repack
valid outer streams so malformed cases exercise the inner reader. Record
the result and implementing PR on S9b.6.

### Build and input boundary

- Revisit [the FreeType pin review](../../../userland/libfreetype/UPSTREAM_REVIEW.md)
  before enabling `TT_CONFIG_OPTION_GX_VAR_SUPPORT` and adding `ftmm.c`
  to the common source list. Resolve the skipped `0d45c7f`, `6d9fc45`
  and `5178bdc` rows and review later applicable upstream fixes, including
  code reached at face creation. Record applicability or backports, patch
  provenance and manifest verification. Keep embedded bitmaps and colour
  disabled. The bytecode interpreter runs (UPSTREAM_REVIEW.md § Which
  hinter runs), so `cvar` reaches a hinted variable font's control values.
  Verify native and hosted builds use the same list.
- Keep Brotli and reconstruction on the worker with S9b's size, expansion
  and engine limits. Change the local directory policy for both explicit
  and indexed `fvar` tags. Preserve early CFF2 and collection refusals.
  Successful reconstruction promises an SFNT. The page still has to open it.
- GX can inspect variation data during `FT_New_Memory_Face`. Before that
  call, classify the directory at **both** entry points. Keep today's
  early size and collection checks. Scan within the available directory
  bytes using checked offsets. Refuse CFF2 and VARC. A present `fvar` tag,
  including a broken one, requires the variable path or an explicit
  refusal. Never downgrade a broken variable directory to static.
  On that path require at most 4,095 complete entries, in-bounds extents,
  unique tags and an unambiguous TrueType outline set. Preserve existing
  static admission rules, including FreeType's directory tolerance.
  Without `fvar`, ignore orphan `gvar`, `avar`, `cvar`, `HVAR`, `VVAR` and
  `MVAR` for classification. `STAT` describes static faces too. Keep
  the scalable, single-face and Unicode checks. Verify the enabled driver
  stays off the variation path for those orphans. Compare old and new
  status on the full S9 census, by digest and container.
  Record unavailable bytes as missing evidence. Require zero changed static
  outcomes and synthetic cases for each orphan and a static `STAT` face.
- Profile limits are 16 axes and 256 named records in `fvar`.
  Validate version 1.0, record sizes, offsets, count products, unique
  printable tags and ordered signed 16.16 minima/defaults/maxima. Check
  `gvar` header axis and glyph counts against `fvar` and `maxp`. A missing
  `gvar` is unsupported and an empty one is malformed. Support
  `avar` v1, reject unsupported versions. Bound the segment arrays and
  verify the ordered mappings and required anchors for nonempty maps.
  [An axis with zero pairs](https://learn.microsoft.com/en-us/typography/opentype/spec/avar)
  retains default normalization. Leave tuple unpacking,
  interpolation and metric deltas to FreeType. Test HVAR and MVAR with
  independent reference values. Where the pin tolerates bad optional
  data, specify and test the resulting behavior before enabling that path.
  A declined instance must never reappear as a successful default open.

### Optional v1 tail and text API

Keep the required v1 prefix, `os64_font_face_options_t`, `face_info`,
and the static semantics of `face_open` unchanged. Append a single
optional function after `unwrap_woff2`. Check both field extent and pointer.
The following names describe the C interface.

```c
typedef struct {
    uint32_t tag;
    int32_t minimum, def, maximum, value, normalized;
} os64_font_axis_t;

typedef struct {
    uint32_t count;
    os64_font_axis_t axes[16];
} os64_font_instance_t;

typedef struct { uint32_t tag; int32_t value; } os64_font_setting_t;

os64_font_status_t (*face_open_instance)(
    os64_font_engine_t *, const uint8_t *, size_t,
    const os64_font_face_options_t *,
    const os64_font_setting_t *, size_t,
    os64_font_instance_t *, os64_font_face_t **);
```

Tags pack the four case-sensitive ASCII bytes most significant first.
Values are signed 16.16, including normalized values. Input is borrowed
for the call, unique by tag, at most 16 entries, NULL allowed with zero
count. Bad pointers, duplicate or malformed request tags are BAD_ARGUMENT.
A structural ceiling is LIMIT, unsupported profiles UNSUPPORTED and corrupt
required data MALFORMED. Clear both provided outputs on failure. Preserve
the existing distinction between engine cap and allocator failure.

An empty request opens the default instance. A static face reports zero
axes. Resolve supported settings against the face, ignore absent tags,
clamp once to the font range and return every axis in **fvar order**.
Compare FreeType's axis metadata with the preflight before using it.
With the [FreeType variation API](https://freetype.org/freetype2/docs/reference/ft2-multiple_masters.html),
release every `FT_MM_Var` with `FT_Done_MM_Var`, set the full design
vector before `FT_Set_Pixel_Sizes` and all metrics, read back design
and blend coordinates, and verify the applied design vector. Reject
unexpected counts, mismatches or failed calls. Use the same face for
line metrics, widths, advances, pair queries, masks and outline export.
Exercise the average-width fallback and unhinted path at both extremes.

Add opt-in text opens for the web base and a ranged instance from an
existing base, plus read-only instance queries for a font and a retained
glyph. The base gives Yonder immutable metadata without a per-layout
FreeType probe. Store a copy of instance data on variable text handles
under the context cap. An ordinary `open_like` of an instance preserves
its coordinates. The explicit ranged open takes a complete new request
relative to file defaults. A backend lacking the tail uses the old path
for an empty request,
which preserves its static-only contract. A nonempty request without
the tail returns UNSUPPORTED.
Keep shared bytes in `text_file`, release the face before its file, and
use the existing monotonically assigned font identity for glyph images.
Update FONT_CONTRACTS, configuration comments, fixtures and ABI tests
with this step.

### S9c.2 host evidence · 2026-12-29

The [generated fixtures](../../../userland/libfreetype/fixtures/FIXTURES.md#generated-inputs)
cover the three transformed bearing modes and plain glyph offsets.
Before patch 0015 all three short arrays and an extra byte were accepted.
The hosted tests compare the complete metric bytes and check recovery
after refusal. The [GX review](../../../userland/libfreetype/UPSTREAM_REVIEW.md#s9c2-truetype-variations)
records the backports. The [contract](../completed/FONT_CONTRACTS.md#immutable-instances)
covers optional metric fallback and the old backend table.

The combined review build passed 19,926 FreeType and 20,814 real-font
text checks with leak detection. The two new cases for an unmapped axis
and an absent `gvar` failed before the fix and passed afterwards. The
four restored range mutations failed their expected assertions. Both DOM
profiles and Yonder with frames off and on passed. The manifest matched
334 files and 34 patches. Yonder, fonttest and texttest cross-built.

A separate host comparison pinned the generated face with fontTools
at weights 100, 400, 650 and 900, with LIFT 1 except at the default.
At 100 px, in both hint modes, advances, ascent, descent, mask origins
and dimensions agreed. At 650, the interpolated triangle is 387.5
units wide and the pinned outline rounds to 388. The right edge
differed by 3/64 px. Maximum coverage differences were 12/255
unhinted and 2/255 hinted at 650, and 1/255 at the other weights.

The original Google file opened through the opt-in API. At 24 px
with normal hinting, the reference glyphs 6743, 6743 and 6744 gave
262, 254 and 288 nonzero pixels at FILL 0, 0.5 and 1. These IDs were
supplied directly. See S9c.3 below for automatic selection. The static
FILL 0 WOFF2 produced one visible glyph of the expected ID for all
5,143 spellings with the increased static limits.

The original S9 census bytes were unavailable. A smaller comparison
against `1e6f67e7b` covered 91 SHA-256-distinct files (18 original
fixtures, four external WOFF2s and 69 installed files). The ordinary
opener agreed on 83 successes and eight variable refusals. At 24 px,
render status, advance and coverage checksums of glyph IDs 1–4 agreed
for the accepted files. This leaves the full census comparison open.

The [layout benchmark](TEXT_LIGATURES.md#layout-cost) on CPU 6 used six
alternating pairs of six measured layouts after three warmups per
process. Both builds produced 7,098 runs, 81,751 glyphs and 197 Latin
f ligatures. This measures warm static layout on the Wikipedia input.

| Build | Median ms (36) | Middle 50% ms |
|---|---:|---:|
| `1e6f67e7b` | 52.40 | 52.06–52.88 |
| S9c.2 | 50.88 | 50.47–51.57 |

## S9c.3 · Select substitutions for the instance

Use the [OpenType common tables](https://learn.microsoft.com/en-us/typography/opentype/spec/chapter2#featurevariations-table),
[normalization rules](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview#coordinate-normalization)
and [GSUB](https://learn.microsoft.com/en-us/typography/opentype/spec/gsub).
Do this lazily on first use of a variable handle. Do no coordinate
conversion per character.

1. Use FreeType's final normalized blend coordinates after `avar`.
   Convert signed 16.16 to F2DOT14 as floor((value + 2) / 4), including
   negative values. A tie goes toward positive infinity. Do not use C
   division truncating toward zero. The [measured order](VARIABLE_FONTS_CAPTURES.md#coordinate-order)
   matches OpenType steps 2–5. Keep the full 16.16 blend for outlines
   and metrics. Compare the selection result against an independent
   fixed-point reference over the full 2.14 domain on each fixture axis
   and probe adjacent 16.16 steps at boundaries, including negative ties.
   Record HarfBuzz differences separately. Use original axis index order.
2. In GSUB 1.1 walk FeatureVariations 1.0 records in order. A null
   condition offset or empty set matches universally. AND the format 1
   ranges, inclusive. An unknown condition format or invalid axis index
   makes that record ineligible. A null substitution offset selects the
   base tables and stops. For unsupported substitution versions continue
   to later records per OpenType, even where HarfBuzz drops the table.
   Use the first matching supported record, or base tables if none match.
   Validate all accessed bounds relative to the containing table,
   including the 32-bit offsets. Check feature indices and sorted order.
   Within that one chosen record, replace each reachable feature with
   its first matching alternate, even if empty. Keep unmatched features
   unchanged. Never search later records for another feature.
3. Keep default LangSys selection, required-feature handling and lookup
   ordering from [the ligature reader](TEXT_LIGATURES.md#reading-and-applying-the-rules).
   Add a checked `OS64_TEXT_RCLT` bit for web layouts on variable faces.
   Request it independently of `liga` and `rlig`, including when both are
   off. [Required contextual alternates](https://learn.microsoft.com/en-us/typography/opentype/spec/features_pt#tag-rclt)
   in this profile support single replacements. The bit does not enable
   general contextual lookup types. Strip it for static faces before
   indexing their three slots. A resulting zero mask bypasses GSUB
   on that face. Keep later variable faces eligible in the same run.
   Existing zero-mask APIs still perform ordinary layout.
4. Add SingleSubst formats 1 and 2, also through one type 7 extension.
   Check Coverage, corresponding counts and glyph IDs. Apply the signed
   delta modulo 65,536 before checking the result. Honor the first
   matching subtable and apply a lookup once at each position. Preserve
   zero lookup flags, ordered passes, the original span and cluster count.
   A single substitution can feed a ligature or consume its result.
   Include single inputs in the starter filter and run applicable passes
   for a one-glyph span. Preserve original-byte replay on failed rendering.
   The same final IDs feed pair adjustment, images, outlines and carets.

**Bounds and sharing.** Preserve the static path and its three slots.
For variable files use a separate cache of at most eight entries keyed
by effective mask and selected FeatureTableSubstitution offset within
this GSUB, with a distinct base sentinel. Store the selection or its
deterministic failure on each immutable handle. The lookup program
depends on that selection, while masks and metrics still depend on the
full instance. Reuse plans across sizes and coordinates selecting the
same program. Never store a borrowed plan pointer in a handle or run.
Use the plan synchronously in `prepare_span` before another selection.
Evict least recently used entries before a build to keep total plans
and scratch within 2 MiB per file and the text context budget.
Release remaining entries with the file.

**Work and retained size.** Static and variable files both
get twice the original proposed counts, rounded to powers of two. That
leaves roughly another font's worth of growth at the current density.
A table byte cap alone cannot bound repeated offsets or expanded coverage.

| Resource | Google v478 | Plan limit | Cost at the limit |
|---|---:|---:|---|
| GSUB bytes | 164,470 | 1,048,576 | Borrowed once from the file |
| Ligature rules | 5,143 | 16,384 | 256 KiB at 16 bytes per rule, in-place heap sort |
| Ligature inputs | 65,328 | 131,072 | Borrowed tails, up to 131,072 components per validation or fill walk |
| Single mappings | 3,055 | 8,192 | 128 KiB using the same 16-byte records, charge each expanded input |

Assert the record size and a 16-bit priority fit for 24,576 records.
At most 384 KiB of records per plan plus header. Count headers, cache
entries and scratch against 2 MiB. Eight is a slot ceiling, so a sixth
maximum plan requires eviction. Each walk also bounds index visits at
65,536, selected lookups at 16, subtables at 256 and depth at 64.
At most 256 variation records, 16 conditions per set and 256 replacements
in the selected table. Charge repeated references. Sorting N records
costs O(N log N) comparisons of up to 64 IDs. A run of L eligible
clusters costs at most 16 passes of L starts with 64 prefix steps each
and two binary searches per step. Measure cold and warm costs for
the real face, a growing generated face and the ceilings before merging.
Test each limit and one beyond it on both paths where applicable.

**Failure isolation.** Record the feature origins of selected lookups.
If an unsupported lookup is reached exclusively via the extra `rclt` bit,
retry once with that bit removed, using the same variation record and
the ordinary reduced-mask cache key. Cache the reason and a retry marker
for the original key. Do not retain a pointer to an evictable entry.
Never drop a LangSys required feature or a lookup shared with a retained
feature. If no active bits remain use ordinary layout. A retry that fails
uses the existing whole-plan rule. Do not retry malformed data, structural
limits or allocation failures this way. Cache deterministic refusals per
key, propagate transient failures uncached. Test base and alternate type 6
`rclt` beside a working `fi` ligature, a shared unsupported lookup, a
required index, and a successful Google single substitution.

### S9c.3 host evidence · 2026-12-29

The original Google Symbols v478 WOFF2 above passed through the Os64
decoder, base and instance openers and `os64_text_layout_features`
at 24 px with normal hinting and all three features. A separate host
run regenerated the five HarfBuzz reference lists. Each of the 25,715
runs had one visible glyph, the expected ID, the full input byte span
and two caret endpoints. The two plans selected by the five handles
were shared across the coordinates on each side of the switch.

| FILL (16.16) | 0 | 32768 | 64876 | 64880 | 65536 |
|---|---:|---:|---:|---:|---:|
| `settings` glyph ID | 6743 | 6743 | 6743 | 6744 | 6744 |
| Nonzero pixels | 262 | 254 | 288 | 288 | 288 |

A host probe compared rounding and record selection for each signed
16.16 step from −65536 through 65536 on each axis of the synthetic
two-axis table. Its reference rounded the magnitude with a bias of
one for negative inputs and two for nonnegative inputs. The inclusive
interval [−8192,8192] in 2.14 selected the first record. No differences.
The [generated switch faces](../../../userland/libfreetype/fixtures/FIXTURES.md#generated-inputs)
exercise real nonalphabetical axes, the nonlinear map, two conditions,
single glyphs and outline replay in SFNT, WOFF and WOFF2. Run
`python3 tools/test_text_host.py --real` to include them.

A separate optimized ASan/UBSan probe on CPU 6 measured CPU time
with leak checks enabled. Google WOFF2 decoding took 63.92 ms and
base opening 1.80 ms. The table shows one cold build per key and
the mean of 5,000 warm layouts including run release. Plan bytes
include the plan header and records. The context also charges the
cache and allocation headers. Generated cases expand a single range
and repeat an eight-component ligature in a 1:2 ratio. Their input
is eight letters i. The Google input is `settings`.

| Case | Records | Plan bytes | Cold ms | Warm µs |
|---|---:|---:|---:|---:|
| Generated | 1,536 | 24,680 | 1.50 | 4.32 |
| Generated | 3,072 | 49,256 | 3.13 | 3.92 |
| Generated | 6,144 | 98,408 | 6.79 | 3.95 |
| Generated | 12,288 | 196,712 | 13.89 | 4.04 |
| Generated at both limits | 24,576 | 393,320 | 29.54 | 4.70 |
| Google FILL 0 | 5,143 | 82,392 | 3.01 | 4.45 |
| Google FILL 1 | 8,198 | 131,272 | 3.84 | 4.55 |

Alternating FILL 0 and 1 for 20,000 warm layouts averaged 4.44 µs.
Five maximum plans shared one file under the byte cap. The next
evicted the least recently used entry. The static layout benchmark
above repeated with identical counts. Median and middle 50% were
52.74 ms (52.36–53.19) for `1e6f67e7b` and 52.02 ms (50.68–52.72)
for S9c.3.

The scripted frame font suite verifies the pre-integration behavior.
Both CSS.supports forms for the variation property and the technology
query return false. Root and child draw the declared static face after
the fallback. The variation override uses a legacy format hint.

The text harness passed 17,672 checks with the contract backend and
23,743 with real fonts. Libflow passed 2,057,523 checks. The scripted
Yonder runs passed 37,493 checks with frames off and 78,712 with
frames on. The additional root and frame checks ran in the focused
163-check frame font suite. Leak detection was enabled.

The native image passed `/tests/fonttest` and `/tests/texttest` on
a QEMU text boot. With both handles released, the generated WOFF2
runs retained glyphs 1 and 3 and the expected normalized axis pairs.
The GUI boot mounted the gallery fixtures on ext2. The three rows
in `ligatures.html` showed the same four icons. In `pile3-fonts.html`
the WOFF2 rows matched their controls and the deliberate missing.ttf
case accounted for the fetch failure. Yonder and sync both exited
zero after each page. These galleries exercise static selection.
The effective face and axes in the signed-in menu still need a retained run on hardware.

## S9c.4 · From CSS to a design vector

Follow [CSS Fonts 4 precedence](https://www.w3.org/TR/css-fonts-4/#feature-precedence)
and [face descriptors](https://www.w3.org/TR/css-fonts-4/#font-prop-desc).
Keep low-level variation values separate from integer feature switches.

- Parse `font-variation-settings` on elements and in `@font-face`.
  Accept `normal` or a comma list of quoted four-character printable
  ASCII tags and finite unitless numbers, including negatives, fractions
  and numeric calc expressions. Keep order and duplicates in
  specified CSS, serialize tags double quoted. For computed CSS keep the
  rightmost occurrence of each case-sensitive tag, sort by tag bytes and
  retain unknown axes. Match the [captured values](VARIABLE_FONTS_CAPTURES.md).
  The 32-entry limit before deduplication is local to Yonder. Reject an invalid
  or oversized value as a whole. The inherited property participates in
  CSS-wide keywords, custom property substitution and the reset from
  `font`. Remove the undrawn-property entry when supported. Cover
  CSSOM, shorthand serialization, style copies, motion snapshots,
  equality and layout invalidation. No borrowed list survives its arena.
- Replace the boolean weight at the libflow resolver boundary with a
  request carrying computed and web selection weights (signed 16.16,
  1–1000), italic choice and a borrowed variation list. Both weights
  agree outside the motion case below. Retain fractions through style, inheritance,
  motion, rule ranking, diagnostics and serialization. Use wide arithmetic
  for relative weights, accumulation and comparisons. Check 410.5 and
  distinct values on either side of a descriptor boundary.
  Update `fonts_for`, every resolver and test double, public-tree replay,
  frame diagnostics, synthetic content and measurement callers. Translate
  older bold-only callers into 400/700 with an empty list. System family
  selection keeps its existing 600 threshold. Rebuild libgarb, libflow,
  libdom, Yonder and the matching font and text libraries together.
- Match web rules by style and actual requested weight using the existing
  directional ranking, including static rules. `auto` and an omitted
  weight descriptor match as normal but leave the implied axis unclamped
  by the descriptor. Preserve that distinction from explicit `normal`
  in garb, rule fingerprints and resolver tests. An explicit weight range
  constrains the implied `wght` value. Low-level settings do not reselect
  the rule.
- Start with the file defaults. Apply the implied weight if present,
  then face settings, reserve the automatic optical sizing step here
  (inactive in this profile), then apply element settings. Within one
  list the last occurrence wins. `normal` contributes no overrides at
  that step. Ignore unavailable tags for rendering. Clamp to actual axis
  limits before conversion to signed 16.16, rounding nearest with ties
  toward positive infinity. Build a bounded vector in file order from
  the base metadata. Use exact tag and fixed-point comparisons. No
  floating-point hashing, global current axes or parsing on glyph lookup.

For a file spanning 100–900 and a rule spanning 300–600, a weight
request of 700 implies 600. A face setting of 450 overrides that.
An element setting of 720.5 wins and yields 720.5. An explicit 1100
yields 900. With an omitted descriptor and no overrides the same request
yields 700. Verify each step with two competing rules as well as one.

### Motion and deferred mappings

Keep the existing numeric `font-weight` interpolation for computed style
and the system provider. For web rule selection and axis requests carry
a separate sampled endpoint weight through inheritance, copies and reuse.
For an active interpolation take the start below 0.5 eased segment
progress and the end from 0.5. Apply the same endpoint rule to animated
variation lists. A new discrete-only property with no eligible CSS
transition changes immediately under the existing transition policy.
Hold the endpoint through measurement and paint. Never derive it from
the rounded intermediate weight. For a linear 300 ms 400→700 transition
on one ranged web face, check 0, 149, 150 and 300 ms and sample each
frame. Require two distinct instance opens at most, excluding the base,
with the switch at 150 ms. Check the computed midpoint still reads 550.
Check reverse direction, explicit list keyframes and inherited `bolder` text too.
Automatic `opsz`, width and slant remain deferred in [DEBTS](../../../DEBTS.md#browser-layout)
alongside continuous axis motion and static `rclt`. Keep `font-stretch`
and `font-optical-sizing` in the undrawn table.

## S9c.5 · Source selection, lifetime and diagnostics

Keep the URL fetch, worker result and shared SFNT independent of axes.
Accept ordinary hints and unhinted bytes, the legacy quoted variation
format strings for the supported containers, and `tech(variations)`
alone or following a valid format. Preserve source order. Skip entries
with additional unsupported technologies or invalid syntax. Test a
later static fallback. Keep capability checks consistent with source
selection. A failed base open follows the existing next-source path.

Open a 16 px unrestricted base through the new API in `webfonts_open`.
For each selected rule use its ranges and resolved vector to find or
open a handle. Update `webfonts_handle`, `webfonts_size_key`, refusal
tracking, `font_request_equal`, `webfonts_public`, face fingerprints and
frame samples together. Include file, size, hint, ranges and the entire
canonical vector in handle and room-retry identity. A hash can narrow
the search. Compare actual values before reuse, retaining range identity
safely across cascade replacement. A static file has an empty vector.
Keep the 64-handle limit and bounded retries. A failure specific to an
instance leaves other instances of that file usable. On permanent
instance failure continue through eligible fallback faces. Structural LIMIT
refusals must not cause unbounded relayout. On memory
pressure retry under the existing layout policy. Do not silently render
the default in place of a failed request.

Changing an axis can change advance and wrapping. Include it in style
copy/equality, measurement and layout reuse decisions, including frames.
Keep borrowed lists valid through the resolver contract and retained
handles valid through run release, eviction, restyle and navigation.
For root and frame reports distinguish requested family, actual retained
face, applied tags and values, joined ASCII and plan refusal reason.
Bound output and omit page text, account information and private URLs.
Update the unsupported-font message and the S9, diagnostics and ligature
documents with the implemented scope.

## S9c.4 and S9c.5 local evidence · 2026-12-29

The grammar, capability answers and browser opener form one change.
The scripted web font test uses two competing weights (410.5 and
410.75), a range, explicit normal, auto, ordered descriptor settings,
an element override and clamping. An axis-only change moves the measured
advance from 8 to 12 px. Two letters in a 20 px block then wrap. A run
retained across eviction and restyle keeps its original applied values.

The motion test checks both directions at each millisecond of a 300 ms
linear animation, including inherited bold text, the shorthand reset
and a discrete list. A separate resolver check supplies all 301 weight
requests on one ranged face. Two handles cover those requests. The
midpoint is 550 for computed style and 700 for web selection, clamped
to 600 by that rule. If allocating an owned key fails, the layout has
one shared retry for key storage. A successful layout without refusals
or a change of geometry renews the retry allowance.

A temporary guest page replayed 33 assertions from the [pinned WPT
sources](VARIABLE_FONTS_WPT.md) for `font-variation-settings`. All seven
valid, 18 invalid and eight computed cases matched using inline style,
CSS.supports and getComputedStyle. A second replay also passed the
17 support and nine computed checks for continuous weights and two
inheritance assertions (61/61 together). The [CSS Fonts runner
results](VARIABLE_FONTS_WPT.md) distinguish the automated checks from
the guest comparisons and record the outstanding matching assertion.

### Repeating the guest comparison

Run `make stage-pages` for the flat `userland/bin/pages` lot. Keep
`switch.ttf`, `switch.woff` and `switch.woff2` beside both HTML documents.
The disk image uses the same layout. For a network refresh, check the
active `os64get.conf`, including any override in `/home`. The shipped
`@pages/* = /tests/pages` rule outranks `*.ttf = /etc/fonts`. An ordinary
`@pages` rule loses to the suffix rule, leaving just the TrueType column
showing fallback letters. Check that all three files reached `/tests/pages`.

For a preview from `tools/pages`,
run `bash tools/pages/fonts.sh`. Enable `modern = on` and `frames = on` in
`yonder.conf`. Open `/tests/pages/variable-fonts.html` and check the
three triangle rows against the frame. A fallback face shows letters.
With diagnostics enabled the [samples](YONDER_DIAGNOSTICS.md#retained-font-samples)
should name Axis Test with each of these pairs in file order.

| Weight | Lift | Shape |
|---:|---:|---|
| 400 | 0 | Narrow |
| 650 | 0.5 | Intermediate |
| 900 | 1 | Wide and tall |

QEMU showed matching rows for SFNT, WOFF and WOFF2. The root recorded
nine matching samples and the frame recorded three.

The hardware gallery passed on 2026-12-29. After the TrueType fixture
was copied beside the page, one reload in the running browser showed
matching triangles across all three formats. The first two rows were
green and the largest was red. The WOFF2 frame repeated the same three
sizes and colors from left to right.

In a separate local page using the original v478 file, the names for
settings, home, search, favorite and account_circle rendered as icons.
The retained root samples reported Google Symbols 24pt, joined ASCII,
FILL 0 and 1. The frame reported the same face with FILL 1. Keep that
file outside the tree.

The signed-in Google profile menu passed visual inspection on hardware.
The visible rows showed distinct icons aligned beside their labels,
including the history clock, the bookmarks and the settings gear.
No icon names appeared as text. On 2026-12-30 the variable gallery
and signed-in menu passed a second hardware visual check at `10aa1e092`
after the frame accounting and DOM changes. A retained run is still needed
to confirm the live face and axis values. Menu actions and reopening remain
to be checked.

A guest with networking and the project’s Mozilla roots loaded
LigatureSymbols-2.11.woff (62,636 bytes). Yonder and sync exited with
code 0. The guest font and text probes passed in a text boot.
The static [layout benchmark](TEXT_LIGATURES.md#layout-cost) used CPU 6,
six alternating pairs of six warm layouts per build, with other test
suites active. The baseline median was 77.88 ms (72.23–81.76 ms middle
half) and the web integration median was 77.49 ms (70.85–80.81 ms).
Both produced 7,098 runs, 81,751 glyphs and 197 joined Latin f sequences.

### Hosted checks

The scripted Yonder suite passed 37,540 checks with frames off and
78,767 with frames on. The painter passed 2,921 and matched six corpus
pages. The standalone Canvas paths gallery matched eight before/after
buffers from the parent branch and released its process-wide caches.
The paints gallery passed with the real text backend.

The DOM checks passed 653,619 target and 1,169,077 sanitized assertions
across 173 parts per profile. After the parallel driver stopped, the
seven unfinished sanitized parts and the target members check ran on
the same binaries. The members expectation now reflects support for
`fontVariationSettings`. The text tests passed 17,672 fake-backend and
23,743 real-backend assertions. Leak detection stayed enabled.

### Review follow-up · 2026-12-30

The root counts owned frame font keys and their copied ranges from
allocation to disposal. Moving a refusal to the retry list retains one
charge. The frame tests independently recount the keys on reuse, failure,
retry, eviction and teardown. The scripted suite passed 37,540 checks
with frames off and 78,777 with frames on. Six substitution mutations
and four cache key mutations were caught. The focused web font tests
also caught four retry mutations after the source matches changed. Include `--with kernel` when
running the Yonder cases through `tools/mutants_parallel.py`.

The FreeType import matched 334 files and 34 patches. The backend passed
19,926 checks. The text runs passed 17,672 fake and 24,559 real backend
checks with leak detection enabled. The real suite replays two rejected
axis counts and two optional metric version fallbacks on the decoded
two-axis WOFF2, checking default and heavy glyphs and retained outlines.
The broader generated input run below remains open.

The CSS Fonts run with Modern Web off also reproduced an event listener
failure on the parent. The scheduling and sampling paths now check that
the CSS animation or transition event interface exists. Six affected DOM
parts passed 2,947 target and 3,358 sanitized checks. See the [WPT
results](VARIABLE_FONTS_WPT.md) for the remaining differences. The native
build passed. The guest displayed the static, variable and ligature
galleries and returned to the shell after exit and sync.

## S9c.6 · Acceptance

Use the [pinned WPT targets and exclusions](VARIABLE_FONTS_WPT.md).
Before adding licensed fixture bytes obtain project approval and add the
licence and provenance to THIRD_PARTY.md. Prefer generated fixtures.
Give the GX backend and GSUB changes individual code reviews.

| Check | Evidence required before closing |
|---|---|
| Offline fixtures | Reproducible licensed or generated faces, including two axes in nonalphabetical order, a nonlinear `avar`, changing widths and an axis-conditioned single substitution. Compare plain, WOFF 1 and WOFF2 instances. Keep the Google file outside the tree. |
| Backend | Compare metadata, hinted and unhinted advances, bounds, masks and outlines against independently instantiated references at defaults, intermediate, clamped and extreme values. Test old and short backend tables, malformed directories and axis tables, unavailable profiles, allocation failures, cleanup and successful reopen. |
| Text | Test null and empty conditions, precedence, unsupported versions, out-of-range axes, empty alternates, delta and array singles, extension lookups, limits at and above each bound, one glyph, chained passes, disabled ligatures, byte spans, fallback, carets and hit tests. Verify the Google reference matrix above with one visible glyph per spelling and the expected ID. |
| CSS and reuse | Check computed values, inheritance, invalid declarations, shorthand reset, descriptor precedence, matching and fallback. Alternate two sizes and two coordinate vectors on one file. Retain the first run, evict its handle, change CSS and redraw both. Assert correct images, line breaks, measurements and outline positions in root and frame. |
| Cost | Repeat the [alternating layout benchmark](TEXT_LIGATURES.md#layout-cost) against `1e6f67e7b` on the same CPU. Report medians, quartiles and counts for six pairs of six warm layouts. Separately report decode, cold open, plan construction, charged peak bytes and warm variable runs while alternating settings. Investigate a repeatable slowdown before merge. |
| Integration | Run affected hosted suites with ASan, UBSan and leak checks, verify vendor manifests and native build, then guest fonttest, texttest, static galleries and a local axis comparison page in root and iframe. Recheck the WOFF 1 page exit and sync observation in S9b. |
| Product | On hardware compare the local defaults, intermediate and filled rows. In the signed-in menu verify the effective face and axes from a retained run, icon spacing, no exposed names, and working actions after close and reopen. Recheck the font digest and plan bounds if the live version changes. |

For the review rerun, reuse the S9b harness that repacks transformed
tables into stored Brotli blocks. Its current checks reach reconstruction,
static face opening, rendering and allocator balance. Keep its transformed
`hmtx` mode alongside the exact S9b.6 comparisons. Add a variable seed
and exercise the opt-in instance opener at default and nondefault values
and the text layout API. Exercise shared tuples, tuple headers, packed
points and deltas in `gvar`, plus `avar`, HVAR and MVAR. Include inputs
passing preflight and load glyphs at nondefault coordinates to reach lazy
variation work. Count successful variable opens, glyphs and substitutions
so an early refusal cannot masquerade as coverage. Keep leak detection
enabled. Use real compressed fixtures separately.

Keep each implementation change reviewable. Update the corresponding
child and PR on the board as it lands. The parent stays open through
hardware acceptance.
