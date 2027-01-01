# S9c browser and coordinate references

Captured 2026-12-29 before implementing web selection. These are reference
measurements for [the design](VARIABLE_FONTS.md), independent of Yonder.

## Weight and CSS

Headless Chrome for Testing 159.0.8154.59 and Firefox 161.0 on Linux,
fresh profiles, same loopback page. Use WPT
`a699fb16767be39ba3e61a8e8b6bef60383f08ee`,
`css/css-fonts/variations/resources/Inter.var.subset.ttf`, SHA-256
`e4c84cd1770b9f44e8b7b73c0d2607170de497d2b5d1c32d248a874b40131f30`.
Repackage in temporary storage with FontTools 4.69.1 by setting
`TTFont.flavor` to `woff2` before saving. No font is distributed here.

Use a distinct family per descriptor with the same URL. Unless specified,
omit the format hint. Render ten lowercase n characters in a max-content
block at 100 CSS px with synthesis and kerning off. Force layout, await
`document.fonts.ready`, verify each face loaded, and read the bounding
rectangle width. Both browsers loaded all seven families. Widths below
are CSS px rounded to three decimals. Match against each browser's
controls, since the engines quantize advances differently.

| Weight descriptor | Requested weight | Extra setting or source hint | Chrome | Firefox |
|---|---:|---|---:|---:|
| 100 900 | 400 | default | 585.234 | 585.167 |
| 100 900 | 700 | default | 621.813 | 621.833 |
| omitted | 700 | default | 621.813 | 621.833 |
| auto | 700 | default | 621.813 | 621.833 |
| normal | 700 | default | 585.234 | 585.167 |
| 300 600 | 700 | default | 609.734 | 609.667 |
| 300 600 | 700 | `"wght" 720.5` | 624.297 | 624.333 |
| 100 900 | 410.5 | default | 586.656 | 586.667 |
| 100 900 | 700 | `format("woff2-variations")` | 621.813 | 621.833 |
| 100 900 | 700 | `format(woff2) tech(variations)` | 621.813 | 621.833 |

Omitted and auto reach the 700 control. Explicit normal reaches the 400
control. A low-level override can go beyond the descriptor. Both engines
return `410.5` for computed weight. At that weight, the following input
and readings agree in both engines.

| Read | Value |
|---|---|
| Input | `'wght' 100, 'wdth' 200, 'wght' 300, 'FILL' 1, 'wdth' 400` |
| Inline style | `"wght" 100, "wdth" 200, "wght" 300, "FILL" 1, "wdth" 400` |
| Computed | `"FILL" 1, "wdth" 400, "wght" 300` |

For `'wght' 700, 'XHGT' 0.7` both computed `"XHGT" 0.7, "wght" 700`.
Unknown axes survive computation. Tag order uses case-sensitive byte order.

## Capability answers

Compare `CSS.supports(condition)` against an `@supports` block setting a
unique custom property on the body. Both methods agreed in both browsers.
The two-argument property query for `normal` and presence of
`fontVariationSettings` on the style object also returned true.

| Condition | Answer |
|---|---|
| `(font-variation-settings: normal)`, `(font-variation-settings: "FILL" 1)` | true |
| `font-tech(variations)` | true |
| `font-format(woff2)`, `font-format(woff)`, `font-format(truetype)`, `font-format(opentype)` | true |
| `font-format("woff2")`, `font-format("woff2-variations")`, `font-format(woff2-variations)` | false |

The quoted legacy source loaded even though the corresponding support
query returned false. Keep those grammars distinct.

## Coordinate order

[OpenType normalization steps 2–5](https://learn.microsoft.com/en-us/typography/opentype/spec/otvaroverview#coordinate-normalization)
prescribe 16.16 through `avar` before conversion to 2.14. The GX-enabled
scratch build of the pinned FreeType 2.14.3 follows that order in
`ft_var_to_normalized` using `FT_DivFix` then `FT_MulDiv`. Independently
compare `FT_Get_Var_Blend_Coordinates` after setting design coordinates
with `hb_ot_var_normalize_coords` in HarfBuzz 8.3.0.

In a temporary copy of the Inter SFNT above, set the first axis to
−1 / 0 / +1, drop named instances, add a v1 map through (−1,−1), (0,0),
(0.5,0.75), (1,1) and keep the second axis at zero with an identity map.
Sweep all 131,073 integer inputs x from −65,536 through 65,536.
FreeType matched the following independent integer calculation at every
point, with ASan, UBSan and leak detection enabled.

- For x ≤ 0 take x.
- For 0 < x < 32,768 take floor((3x + 1) / 2).
- Otherwise take 49,152 + floor((x − 32,768 + 1) / 2).

After converting the result v to floor((v + 2) / 4), the two engines
agreed on all 32,769 inputs on the 2.14 grid. At finer input precision
they differed at 20,480 points. The following are raw fixed-point integers.

| Design 16.16 | FreeType blend 16.16 | S9c selection 2.14 | HarfBuzz 2.14 |
|---:|---:|---:|---:|
| −2 | −2 | 0 | 0 |
| 1 | 2 | 1 | 0 |
| 32,767 | 49,151 | 12,288 | 12,288 |
| 32,769 | 49,153 | 12,288 | 12,288 |
| 32,770 | 49,153 | 12,288 | 12,289 |

Use the integer reference for boundary tests. HarfBuzz remains the
glyph oracle for the five measured Google coordinates. Agreement on
the full grid above applies to this specific map.
