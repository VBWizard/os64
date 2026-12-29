# Variable web fonts in Yonder

**S9c · design for review · 2026-12-29 · integration-1211 `1e6f67e7b`**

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
It has 7,885 glyphs, TrueType outlines, one axis named `FILL` with
minimum and default 0 and maximum 1, and an identity `avar` mapping.
We have evidence for the downloaded file. The signed-in frame's effective
CSS axis values still need to be measured on hardware.

There are three separate decisions in this file.

1. The worker rejects `fvar` in the WOFF2 directory. The face opener
   separately refuses it in the reconstructed SFNT. Both decisions matter.
2. FreeType can interpolate the outline at the requested coordinate.
   A scratch build with GX enabled and a coordinate set before sizing
   still produced eight placements for `settings`. The current GSUB reader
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
  Keep the existing ligature bounds. Give single substitutions a separate
  allowance. The Google ligatures already consume 65,328 of 65,536 inputs.
- **Ship web selection last.** Build the backend, text path and CSS plumbing
  in independently testable steps. Keep variable sources on today's
  fallback path until all three work together.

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
  and `5178bda` rows and review later applicable upstream fixes, including
  code reached at face creation. Record applicability or backports, patch
  provenance and manifest verification. Keep bytecode, embedded bitmaps
  and colour disabled. Verify native and hosted builds use the same list.
- Keep Brotli and reconstruction on the worker with S9b's size, expansion
  and engine limits. Change the local directory policy for both explicit
  and indexed `fvar` tags. Preserve early CFF2 and collection refusals.
  Successful reconstruction promises an SFNT. The page still has to open it.
- GX can inspect variation data during `FT_New_Memory_Face`. Before that
  call, use a checked SFNT directory scan common to **both** face entry
  points. Enforce the file limit, at most 4,095 entries, complete directory,
  in-bounds table extents and unambiguous tags. Reject unsupported containers,
  CFF2, VARC and mixed outline formats before driver dispatch. Preserve
  existing status distinctions for static fixtures and malformed inputs.
  Reject orphan variation data such as `gvar` without `fvar`. Keep the
  post-open scalable, single-face and Unicode checks.
- Proposed profile limits are 16 axes and 256 named records in `fvar`.
  Validate version 1.0, record sizes, offsets, count products, unique
  printable tags and ordered signed 16.16 minima/defaults/maxima. Check
  `gvar` header axis and glyph counts against `fvar` and `maxp`. Support
  `avar` v1, reject unsupported versions. Bound the segment arrays and
  verify the ordered mappings and required anchors. Leave tuple unpacking,
  interpolation and metric deltas to FreeType. Test HVAR and MVAR with
  independent reference values. Where the pin tolerates bad optional
  data, specify and test the resulting behavior before enabling that path.
  A declined instance must never reappear as a successful default open.

### Proposed v1 tail and text API

Keep the required v1 prefix, `os64_font_face_options_t`, `face_info`,
and the static semantics of `face_open` unchanged. Append a single
optional function after `unwrap_woff2`. Check both field extent and pointer.
The following names describe the proposed C interface.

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

## S9c.3 · Select substitutions for the instance

Use the [OpenType common tables](https://learn.microsoft.com/en-us/typography/opentype/spec/chapter2#featurevariations-table),
[normalization rules](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview#coordinate-normalization)
and [GSUB](https://learn.microsoft.com/en-us/typography/opentype/spec/gsub).
Do this lazily on first use of a variable handle. Do no coordinate
conversion per character.

1. Use FreeType's final normalized blend coordinates after `avar`.
   Convert signed 16.16 to F2DOT14 as floor((value + 2) / 4), including
   negative values. Test a nonlinear mapping and both sides of a
   half-step. Use the original axis index order, never tag sort order.
2. In GSUB 1.1 walk FeatureVariations 1.0 records in order. A null
   condition offset or empty set matches universally. AND the format 1
   ranges, inclusive. An unknown condition format or invalid axis index
   makes that record ineligible. A null substitution offset selects the
   base tables and stops. Skip unsupported substitution versions. Use the
   first matching supported record, or base tables if none match.
   Validate all accessed bounds relative to the containing table,
   including the 32-bit offsets. Check feature indices and sorted order.
   For each reachable feature index use its first matching alternate
   **in place of** the original, even if the alternate is empty.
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

Keep the 1 MiB GSUB bound, 16 selected lookups, 256 subtables, 8,192
ligature rules, 65,536 ligature inputs, depth 64 and 65,536 index visits.
Allow up to 4,096 expanded single mappings **in addition**, charging
duplicates and repeated references. Cap variation records at 256,
conditions per set at 16 and substitution records per selected table at
256. Charge condition and feature probes to the visit limit, including
repeated offsets. Size the second walk from validated counts. Unsupported
selected lookups, malformed offsets or structural limits disable the
plan as a unit and record the reason for that key. A bad high-fill plan
must leave the default plan usable. Propagate allocation and context
failures without caching them. Test eviction under alternating requests.

## S9c.4 · From CSS to a design vector

Follow [CSS Fonts 4 precedence](https://www.w3.org/TR/css-fonts-4/#feature-precedence)
and [face descriptors](https://www.w3.org/TR/css-fonts-4/#font-prop-desc).
Keep low-level variation values separate from integer feature switches.

- Parse `font-variation-settings` on elements and in `@font-face`.
  Accept `normal` or a comma list of quoted four-character printable
  ASCII tags and finite unitless numbers, including negatives and
  fractions. Preserve order, duplicates, case and unknown tags in
  computed CSS. Limit each list to 32 entries. Reject an invalid or
  oversized value as a whole. The inherited property participates in
  CSS-wide keywords, custom property substitution and the reset from
  `font`. Remove the undrawn-property entry when supported. Cover
  CSSOM, shorthand serialization, style copies, motion snapshots,
  equality and layout invalidation. No borrowed list survives its arena.
- Replace the boolean weight at the libflow resolver boundary with a
  request carrying the existing computed integer weight (1–1000),
  italic choice and a borrowed variation list. Keep the current integer
  precision for high-level weight. Explicit axis values retain fractions.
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
  then face settings, then the element's computed settings. Within one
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

## S9c.6 · Acceptance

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
and the text layout API. Count successful variable opens and substitutions
so an early refusal cannot masquerade as coverage. Keep leak detection
enabled. Use real compressed fixtures separately.

Keep each implementation change reviewable. Update the corresponding
child and PR on the board as it lands. The parent stays open through
hardware acceptance.
