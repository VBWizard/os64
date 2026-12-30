# S9c WPT expectations

Pin `a699fb16767be39ba3e61a8e8b6bef60383f08ee`.

Run `bash tools/wpt_fetch.sh` to stage the pinned CSS Fonts tree, then
run `bash tools/test_yonder_wpt_host.sh css/css-fonts` and repeat with
`--modern-off`. The [expectations](../../../tools/wpt/expected/css/css-fonts.txt)
gate the recorded passes and the 32 selected checks that depend on Modern
Web. The off run requires those 32 to stay off. Checks shared with classic
mode, including invalid declarations rejected in both modes, belong in
`[passing]` when they pass. The two exclusions need a FontFace constructor
or actual font downloads. Keep the reference pages separate.

### Local results · 2026-12-30

The runner self-test passed. Both runs covered 170 pages at the same pin.

| Modern Web | Pass | Fail | Timeout | Not run | Required passing |
|---|---:|---:|---:|---:|---:|
| On | 2,892 | 4,478 | 2 | 118 | 32/32 |
| Off | 1,208 | 2,820 | 1 | 127 | 0/32 |

The six parsing pages passed 112/115 checks, including all 33 variation
settings checks. Two weight cases use `sign(20cqw - 10px)`. One serializes
`calc(100 + 100)` as written where the test expects `calc(200)`.
Inheritance and weight parsing passed 29/29, serialization and custom
property substitution 3/3.

Compared with `4a522d842`, 223 checks gained a pass and one lost it.
In `animations/font-weight-composition.html` the Web Animations case
with underlying 200, additive 600, replacement 500 and progress -0.3
expects 889.75. The parent rounded the reference to 890. Preserving
fractional weights exposes the difference between the reference and
the sample of 890. A separate local replay returned 890 in Firefox 161
and 889.75 in Chrome 159. Keep this case visible when reviewing weight
composition. It remains a failure in the runner.

### Scope

| Directory below `css/` | Required scope | Outside the gate |
|---|---|---|
| `css-fonts/parsing` | `font-variation-settings-{valid,invalid,computed}.html` including duplicate removal, sorting, quoting, finite numeric calc and bad units. Cover fractional numeric weights in `font-weight-{valid,invalid,computed}.html`. | Unrelated font longhands and general math functions. |
| `css-fonts/variations` | `font-variation-settings-inherit.html` and numeric, fractional and range cases of `font-weight-parsing.html`. Exercise the supported weight matching cases of `font-weight-matching.html` with fonts loaded. | Installed families, collections, automatic slant, stretch, optical sizing, avar v2, variable GPOS and `font-weight-interpolation.html`. |
| `css-fonts` | Compare `font-variation-settings-serialization-001.html`, `-002.html`, `variable-in-font-variation-settings.html` and legacy hints in `format-specifiers-variations.html` to the supported CSS and source grammar. | Font Loading API assertions require separate support. |
| `css-conditional` | Mirror the supported format and technology cases from `at-supports-font-format-001.html` and `at-supports-font-tech-001.html` in the scripted host alongside the [capture matrix](VARIABLE_FONTS_CAPTURES.md#capability-answers). | Unsupported colour and other technologies. |
| `css-fonts/animations` | Preserve existing passes and count instance opens in the local motion test. | `font-variation-settings-{composition,interpolation}.html` and continuous variable weight composition. |

Compare `css/css-fonts/font-face-weight-{auto,default}-variable.html`,
`font-variation-settings-descriptor-0{1,2,3,4}.html` and
`variations/font-weight-metrics.html` with their reference pages in a
guest after font settlement. Record unsupported prerequisites separately.
`variations/variable-gsub.html` uses `rvrn`, outside the selected feature
set. It cannot certify `rclt`. The local axis page and the Google glyph
matrix exercise that path.

In QEMU, the visible content rectangles of those seven settled pages
matched their respective references pixel for pixel. Content below the
viewport was outside the comparison.

A guest replay using the seven downloaded weight faces and 14 requests
from `variations/font-weight-matching.html` showed the expected face in
each case. At the test's 48 pt the pairs all measured 180 px instead of
90 ± 2 px. Each matching pair has a -2,883 unit adjustment, cancelling
the nominal 2,883 unit first advance. At 64 px per em the adjustment
exceeds the hinted 90 px advance. The [caret contract](../completed/FONT_CONTRACTS.md)
suppresses a pair adjustment that erases or reverses a caret interval.
This exercises face selection but leaves the width assertion failing.
