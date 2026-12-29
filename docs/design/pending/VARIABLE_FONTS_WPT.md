# S9c WPT expectations

Pin `a699fb16767be39ba3e61a8e8b6bef60383f08ee`. The sparse checkout
omits these directories. The design review used a separate export of
the three variation parsing pages, the variations subtree including
resources, the variation interpolation page and both conditional pages.
Use an isolated checkout including the support files, resources and
manifest for the implementation runs. Keep fonts in that checkout.

These are design targets. Transcribe actual testharness subtest names
into `tools/wpt/expected/<directory>.txt` in the combined S9c.4–5 PR.
Use `[required]` for new gated tests, `[excluded]` with reasons for
unrunnable pages and generate `[passing]` from the runner. Do not count
reftests as testharness passes. Record the default and Modern Web off
runs separately. Preserve existing passes even outside these targets.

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
