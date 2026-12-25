# React Native exporter baseline (psd-zoo)

Measurement note, not a docs/ report. Ground truth is only the Photoshop-merged
composite (Image Data) stored in each psd-zoo file; scores are the project
metric (`tst_psdexporter_similarity`, `compareImages`), FAIL counted as 0.

- Commit measured: `c44be008` (tip of main when measured; reactnative.cpp unchanged since the harness)
- psd-zoo submodule: `4ac396b1e5d1c7ecfa247e98e66991dcd03a0e9a`
- Command: `tools/reactnative_capture/prepare.sh`, then
  `scripts/measure_exporter_similarity.sh --exporters reactnative --all --out <fresh dir>`
- Per-file scores: `baseline_psd-zoo.tsv` (relative path TAB score|FAIL, sorted).
  Compare later runs with `scripts/measure_exporter_similarity.sh --compare`.
- No bake (`merged.png`/`*_baked.*`) is produced yet: partial 0, full 0.

## Averages

| Set | Files | Average | FAIL |
|---|---|---|---|
| All psd-zoo files | 445 | **69.30%** | 55 |
| The 337 files of the original docs report (commit `a725872d`) | 337 | **73.52%** | 33 |

(The current docs/similarity_report_psd-zoo.md already lists all 445, so the 337
set is taken from `a725872d`, the last revision with 337 rows.) 390 files were
scored, 143 are under 90%.

## Per category directory

| Category | Files | Average | FAIL |
|---|---|---|---|
| adjustment | 41 | 0.00% | 41 |
| blend_mode | 28 | 26.22% | 0 |
| fill | 34 | 47.56% | 0 |
| text_warp | 17 | 63.57% | 0 |
| color_mode | 16 | 68.75% | 2 |
| canvas | 15 | 74.00% | 3 |
| psb | 19 | 75.67% | 2 |
| effect | 37 | 77.19% | 0 |
| shape | 20 | 79.81% | 0 |
| mask | 18 | 79.91% | 2 |
| document | 34 | 83.09% | 1 |
| group | 17 | 87.28% | 0 |
| text | 67 | 87.91% | 0 |
| layer | 44 | 88.63% | 4 |
| bevel | 8 | 96.71% | 0 |
| misc | 3 | 99.05% | 0 |
| channel | 4 | 100.00% | 0 |
| filter | 9 | 100.00% | 0 |
| layer_comp | 5 | 100.00% | 0 |
| smart | 9 | 100.00% | 0 |

## FAILs (55) and causes

No FAIL comes from the harness; all are exporter output (or a missing reference).

| # | Cause | Files |
|---|---|---|
| 44 | `MainScreen.tsx` is invalid: an adjustment layer is emitted as an empty fragment `< />` inside `<View>` ("Unexpected closing fragment tag"). Only the adjustment-layer cases fail; every adjustment/* file (41) plus `document/artboard_with_text_and_adjustment`, `psb/clarity_and_grain`, `psb/gradient_and_adjustment`. | all of `adjustment/` |
| 10 | `require('../assets/images/')` with an empty file name (a layer whose image is empty/unwritten) – esbuild "Could not resolve". | `canvas/purple_bg`, `canvas/transparent`, `canvas/transparent_background`, `color_mode/depth_16bit`, `layer/50`, `layer/empty`, `layer/empty_layer`, `layer/raster_transparency`, `mask/clipping_mask`, `mask/clipping_mask_chain` |
| 1 | No Image Data reference exists for the file (`depth_32bit.noref`), so the script counts FAIL. The export itself captures fine. Not fixable by the exporter. | `color_mode/depth_32bit` |

Fixing the first two removes 54 of the 55 FAILs; the 44 `< />` files then score only as well as the exporter draws them (they need the raster fallback to score high).

## Ranked gaps per feature family

Loss = sum over the family's files of (100 − score), FAIL = 0. Families overlap
only where noted. Rankings are by loss, then file list worst first. Observations
compare the capture with Image Data (`build/.../images/{imagedata,reactnative}/`).

| Rank | Family | Files | Avg | Loss |
|---|---|---|---|---|
| 1 | adjustment layers (fallback; fragment bug) | 41 | 0.0% | 4100 |
| 2 | blend modes (`blend_mode/*`, `group/blend*`) | 32 | 31.0% | 2208 |
| 3 | fills and gradients (`fill/*`, `shape/gradient_fill*`, `shape/pattern_fill*`, `psb/pattern_fill`) | 39 | 46.7% | 2079 |
| 4 | text (`text/*`, `text_warp/*`) | 84 | 83.0% | 1429 |
| 5 | strokes and effects (`effect/*`, `shape/stroke_*`, `text/with_effect`, `psb/text_and_effects`) | 42 | 75.4% | 1035 |
| 6 | groups (`group/*`, artboards) | 28 | 83.2% | 471 |
| 7 | masks and clipping (`mask/*`, `psb/layer_mask`) | 19 | 76.8% | 440 |
| 8 | shapes and vector masks (`shape/*` rest) | 20 | 79.8% | 404 |
| – | opacity | see below | | |

Other losses outside the families: `canvas/layer/color_mode` empty-require FAILs
(above), `document/*` resolution/size (`high_resolution`, `resolution_600dpi`,
`resolution_150dpi`, `dpi_300`, 45–74%), `color_mode/indexed_color`,
`multichannel_mode`, `depth_32bit_layers` (0%), `document/flattened`,
`flattened_bg` (0%), `canvas/large|portrait|landscape` (62–75%).

### 1. Blend modes (28 files in blend_mode + group blends)
RN ignores `blendMode`: every layer is drawn as Normal with its own colour, so
the result is the plain layer over the background, while Photoshop shows the
blended result (e.g. `blend_mode/color`, `screen`: Image Data white, RN solid
blue).
0%: `color`, `colorburn`, `colordodge`, `difference`, `exclusion`, `hardlight`,
`hardmix`, `hue`, `lighten`, `lineardodge`, `luminosity`, `overlay`, `saturation`,
`screen`, `subtract`, `opacity_fill_blend_combined`, `group/blend_multiply`.
Then `softlight` 6.2, `lightercolor` 15.2, `vividlight` 29.0, `divide`/`linearlight`/`pinlight` 38.3,
`group/blend_mode` 57.9, `dissolve` 68.9, `group/nested_groups_blend` 74.8, `group/passthrough` 51.0
(group colour comes out un-blended: orange instead of brown).
Already 100%: `darken`, `darkercolor`, `linearburn`, `multiply`.
Fix idea: composite-region fallback for any non-normal blend (RN-web mix-blend-mode is not in RN).

### 2. Fills and gradients
Gradients are drawn as a single flat colour: `fill/gradient_linear` is solid black
(Image Data white→black), `gradient_radial` solid red (blue→red radial),
`shape/gradient_fill` solid red (red→blue diagonal). Diamond gradients and pattern
fills are not drawn at all (0%): `fill/gradient_diamond`,
`fill/gradient_interp_perceptual_diamond`, `fill/pattern`.
Worst: `fill/pattern` 0, `gradient_diamond` 0, `gradient_interp_perceptual_diamond` 0,
`gradient_interp_stripes_radial` 8.1, `shape/gradient_fill_perceptual` 14.1,
`gradient_interp_perceptual_radial` 18.4, `shape/gradient_fill` 20.0,
`fill/gradient_linear` 23.7, `gradient_interp_smooth` 26.0, `gradient_three_stops` 26.6,
`gradient_radial` 28.7, `gradient_interp_perceptual` 29.1, `gradient_reflected` 32.5,
`shape/stroke_pattern_angle` 32.3, `pattern_angle_negative_scale_200` 36.7,
`gradient_angle` 40.7, `pattern_angle_0` 42.2, `gradient_opacity_stops` 44.9,
`shape/gradient_fill_stripes` 52.0, `psb/pattern_fill` 58.5, `shape/pattern_fill_angle` 59.9.

### 3. Strokes and effects
Effects are mostly dropped or flat: `effect/color_overlay` 0 (RN draws grey
instead of the pink overlay), `pattern_overlay_angle` 2.8, `multiple_effects` 22.7
(drop shadow missing, fill/overlay colour wrong, yellow stroke kept),
all `gradient_overlay_*` ~35.8 (27.5 radial; overlay drawn without gradient),
`color_overlay_blendmode` 55.4, `stroke_gradient_stripes` 60.9, `stroke_gradient_smooth` 76.3,
`stroke_outside` 88.4, `drop_shadow*`/`inner_shadow`/`combined_3`/`scaled` 91–95.
`shape/stroke_pattern_angle` 32.3: RN draws a solid black rounded stroke where Photoshop
has a red/blue pattern ring; `shape/stroke_gradient_perceptual` 59.8, `shape/stroke_gradient` 82.5.
`text/with_effect` 58.5, `psb/text_and_effects` 75.9.

### 4. Text
Overall close (avg 83%) but systematic: glyph baseline/position is offset a few
px up (`text/bold`, `large_font`), tracking/horizontal scale/italic/faux bold
off (65.9 bold, 72.7 tracking, 72.7 horizontal_scale, 73.2 faux_bold, 74.0 italic),
rotated text not rotated enough/positioned (`text/rotated` 62.9), emoji stacked
vertically instead of on one line (`text/emoji` 49.4: narrow text box wraps),
and **all text warps are drawn flat and unwarped** (`text_warp/*`, 47–64%:
`negative` 47.0, `rise` 54.5, `shelllower` 56.8, `arclower` 57.1, `inflate` 57.4,
`shellupper` 59.3, `fisheye` 62.7, `arcupper` 63.2, `twist` 63.4, `squeeze` 63.8).
Warped text can only be matched by the composite-region fallback.

### 5. Groups
Mostly fine (13/17 group files at 100%); losses come from group blend/opacity
(see blend modes: `group/blend_multiply` 0, `passthrough` 51.0, `blend_mode` 57.9,
`nested_groups_blend` 74.8). Artboards are the other gap: `document/artboards_grid_four`
28.7 (only 2 of 5 squares on the visible area: artboards at offsets are not
placed/clipped to the document), `document/artboards_two` 58.3, `psb/artboards` 58.3,
`document/artboard_with_text_and_adjustment` FAIL.

### 6. Opacity
Few files fail on plain opacity (`fill/opacity`, `fill/opacity_1`, `fill/vs_opacity`,
`group/opacity` are 100%). Opacity-related losses: `blend_mode/opacity_fill_blend_combined` 0,
`fill/gradient_opacity_stops` 44.9 (gradient stop alpha ignored), and visibility:
**`layer/hidden` 0%** — the hidden layer is drawn (solid blue; Image Data white).
Fill-vs-layer opacity on shapes should be re-checked after the family fixes.

### 7. Masks and clipping
`mask/clipping_mask`, `clipping_mask_chain` FAIL (empty require); `mask/clipping_chain`
37.2 (RN draws the whole blue and red boxes full-canvas, no clipping to the base
layer's shape), `mask/multiple_masks` 42.1, `psb/layer_mask` 21.7,
`mask/vector_mask_density` 66.7, `vector_mask_feather` 92.4. Plain raster layer masks
(`density`, `disabled`, `feather`) are 100%.

### 8. Shapes and vector masks
Smallest loss. Beyond the gradient/pattern/stroke items above only `shape/no_fill` 81.7 and `shape/vector_stroke` 93.9 lose points; the other shape files are 100%.

## Notes for the fix items
- Empty-`require` and `< />` fixes are exporter-only and cheap; the `< />` one
  makes 44 files render (they then need the raster fallback to score).
- Capture is deterministic; the harness needed no change.
- Use a fresh `--out`: `--filter` on an existing `--out` lists files never measured as FAIL.

## Final re-measurement (rn-final)

Measured on `main` with every React Native fix item merged (rn-fallback, rn-unbake,
rn-groups, rn-opacity, rn-fills, rn-shapes, rn-masks, rn-blend, rn-effects, rn-effects2,
rn-text). Command: `scripts/measure_exporter_similarity.sh --exporters reactnative`
over all 445 psd-zoo files (fresh `--out`); scores in `final_psd-zoo.tsv`; ground truth is
only the psd-zoo Image Data. Compare with
`scripts/measure_exporter_similarity.sh --compare tools/reactnative_capture/baseline_psd-zoo.tsv tools/reactnative_capture/final_psd-zoo.tsv`.

| | files | FAIL | average (FAIL = 0) |
|---|---|---|---|
| baseline (`baseline_psd-zoo.tsv`) | 445 | 55 | 69.30 |
| final (`final_psd-zoo.tsv`) | 445 | 0 | 90.18 |

71 files remain under 90. 15 files are the merged image of a PSD without layers
(the one kept raster case); no layer is baked any more.

### Per-file drops larger than 0.05 (38 files)

The omitted attribute is the one the exporter reports as
`layer '<name>': <attribute> is not supported and was omitted` (checked in the run logs).
Many of these drops come from the shared `saveLayerImage` no longer baking effects (see
below) under the owner's no-baking rule; the baseline predates rn-fallback (no composite
bake existed then), so none of these scores came from the composite fallback.

| file | baseline -> final | reason |
|---|---|---|
| effect/gradient_overlay | 100.00 -> 0.00 | layer 'Gradient Overlay Target': gradient overlay effect omitted (no native overlay; the baseline layer image had it painted in by `saveLayerImage`, removed by 23e7f995) |
| effect/gradient_overlay2 | 100.00 -> 0.00 | layer 'GradOverlay': gradient overlay effect omitted |
| effect/gradient_overlay_classic, _linear, _perceptual, _smooth, _stripes | 35.76 -> 33.91 (-1.85) | layer 'Rectangle 1': gradient overlay effect omitted |
| effect/gradient_overlay_perceptual_radial | 27.53 -> 25.80 | layer 'Ellipse 1': gradient overlay effect omitted |
| effect/inner_glow | 100.00 -> 93.40 | layer 'Inner Glow Layer': inner glow effect omitted |
| effect/inner_glow_center | 100.00 -> 15.30 | layer 'Inner Glow Center': inner glow effect omitted |
| effect/satin | 99.95 -> 12.86 | layer 'Satin': satin effect omitted |
| effect/pattern_overlay_angle | 2.80 -> 1.36 | layer 'Rectangle 1': pattern overlay effect omitted |
| fill/gradient_angle | 40.68 -> 0.00 | layer 'Angle Gradient': angle gradient fill omitted |
| fill/gradient_interp_perceptual_angle | 33.67 -> 2.03 | layer 'Gradient Fill 1': angle gradient fill omitted |
| text/emoji | 49.37 -> 36.18 | layer '😀🚀❤': colour emoji glyphs omitted (text kept, glyphs not drawn) |
| text/vertical | 91.97 -> 91.52 | layer 'Vertical': vertical text omitted (drawn horizontally) |
| psb/text_list, text/list_numbered, list_alpha_upper, list_bullet, list_mixed_with_plain, list_numbered_long, list_numbered_nested_alpha | -0.09 .. -0.81 | list marker omitted (text kept, markers not drawn) |
| text/align_justify, align_left, hyphenation, indent_lr, justify_all, long_content, paragraph_box, paragraph_indent, paragraph_spacing, single_text_layer, small_font | -0.16 .. -2.55 | no omission is reported. Text is native in both runs; the baseline predates rn-text, and the later native baseline/line-height model (rn-text) shifts lines of multi-line paragraph text a little. Not investigated further per line. |
| text_warp/arc, arcupper, hdistort, vdistort | -0.58 .. -2.68 | warped text drawn as plain native text (warp not expressible); same small placement shifts as above. Other text_warp files gained. |

Each effect/fill drop of more than 80 points is a file whose only visible content was the
omitted attribute. For gradient_overlay, gradient_overlay2, inner_glow, inner_glow_center
and satin (and the small gradient_overlay_* drops) the baseline value came from the shared
`saveLayerImage` painting satin, inner glow and the gradient overlay into the layer image;
commit 23e7f995 stopped that under the no-baking rule, so the effect is now omitted and
reported. The angle-gradient fill rows came from the old single-colour approximation in
`effectiveGradient` of the baseline exporter.

### Notes for the planner

- Biggest remaining gaps are exactly the omitted attributes above: gradient overlay
  effects, inner glow and satin, angle gradient fills, pattern overlay.
- `group/passthrough.psd` and others were not re-investigated here (rn-blend's note).
