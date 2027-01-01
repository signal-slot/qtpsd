# React Native exporter, round 2 (psd-zoo)

Round 2 result: **90.18% -> 98.98%** average over all 445 psd-zoo files (FAIL = 0 in
both). 100 files went up, 4 went down (all explained below) and 341 are identical. The
baseline notes come first, the final measurement follows them.

# Round 2 baseline

Measurement note, not a docs/ report. Ground truth is only the Photoshop-merged
composite (Image Data) stored in each psd-zoo file; scores are the project
metric (`compareImages`), FAIL counted as 0. Nothing from psd-tools or ag-psd was used.

- Commit measured: `ee656872` (main; `reactnative.cpp` last changed in `32646aa8`, i.e. unchanged since the round-1 final)
- psd-zoo submodule: `4ac396b1e5d1c7ecfa247e98e66991dcd03a0e9a`
- Setup: `tools/reactnative_capture/prepare.sh` with `CONNECTED_DEPS_DIR` set (toolchain in `$CONNECTED_DEPS_DIR/reactnative_capture`); build `qt-cmake -G Ninja -B build/check -DQT_BUILD_TESTS=ON`
- Command: `QT_QPA_PLATFORM=offscreen scripts/measure_exporter_similarity.sh --exporters reactnative --all --out build/rn_round2`
- Per-file scores: `round2_baseline_psd-zoo.tsv` (relative path TAB score|FAIL, sorted).
- `--compare final_psd-zoo.tsv round2_baseline_psd-zoo.tsv --threshold 0.0001`: **no difference at all**, every one of the 445 scores is identical to the round-1 final (expected: no exporter change since).
- 15 files are "fully baked" (`merged.png`): PSDs without layers, allowed by policy.

## Averages

| Set | Files | Average | FAIL | Under 90% |
|---|---|---|---|---|
| All psd-zoo files | 445 | **90.18%** | 0 | 71 |

| Category | Files | Average |
|---|---|---|
| text_warp | 17 | 68.50% |
| effect | 37 | 72.95% |
| adjustment | 41 | 74.82% |
| blend_mode | 28 | 76.00% |
| fill | 34 | 88.30% |
| text | 67 | 91.92% |
| psb | 19 | 94.20% |
| group | 17 | 97.12% |
| bevel | 8 | 98.40% |
| canvas | 15 | 99.36% |
| document | 34 | 99.72% |
| misc | 3 | 99.93% |
| channel, color_mode, filter, layer, layer_comp, mask, shape, smart | 4/16/9/44/5/18/20/9 | 100.00% |

## Files under 90% by cause (71 files)

"Native?" says whether React Native / react-native-svg can draw the cause
without rasterizing. Attribute names are what the run log reports through
`layer '<name>': <attribute> is not supported and was omitted`.

| # | Cause (omitted attribute) | Native? | Files (score %) |
|---|---|---|---|
| 1 | Text warp (`text warp`) | Partly: react-native-svg `TextPath` along a curve / per-glyph transforms for arc, rise, bulge, flag, wave-like warps. Fisheye, twist, squeeze, inflate stay approximations; anything not expressible stays omitted | text_warp/negative 48.99, rise 59.46, arcupper 60.53, shellupper 60.62, shelllower 63.78, hdistort 63.79, arclower 64.59, inflate 64.80, arc 66.98, vdistort 68.05, bulge 69.09, squeeze 71.80, fisheye 71.92, twist 74.81, flag 77.26, fish 85.35 (text_warp/negative also logs `adjustment layer` omitted) |
| 2 | Text transform and glyph scale (`text transform`, `glyph scale`) | Yes: `transform` rotate/scale/skew on the Text view | text/rotated 63.50, text/horizontal_scale 75.02, text/vertical_scale 76.92 |
| 3 | Text style (`faux bold`, `faux italic`, `list marker`, `color emoji glyphs`; all_caps logs nothing) | Mostly: `fontWeight`, `fontStyle`, bullets/numbers as prefixed Text, `textTransform`/`fontVariant`. Colour emoji depends on the system font (Chromium capture: fontconfig), keep omitted if absent | text/emoji 36.18, all_caps 79.92 (no omission logged; `textTransform: uppercase` already emitted, so the loss is glyph metrics/rendering, to be checked), list_bullet_bold_font 79.94, list_bullet_with_effect 80.13, faux_bold 82.82, list_numbered_mixed_fonts 86.03, faux_italic 86.40, bold 86.49, italic 78.54 |
| 4 | Gradient / pattern / colour overlay effect (`gradient overlay effect`, `pattern overlay effect`, `color overlay effect`) | Yes: SVG `linearGradient`/`radialGradient` clipped to the layer shape, SVG `pattern`, `mixBlendMode`; stripes, angle and reflected styles via vector geometry; multiple effects need stacking | effect/gradient_overlay 0.00, gradient_overlay2 0.00, pattern_overlay_angle 1.36, gradient_overlay_perceptual_radial 25.80, multiple_effects 27.91, gradient_overlay_classic 33.91, gradient_overlay_linear 33.91, gradient_overlay_perceptual 33.91, gradient_overlay_smooth 33.91, gradient_overlay_stripes 33.91, color_overlay_blendmode 55.44 |
| 5 | Inner glow and satin (`inner glow effect`, `satin effect`) | Partly: react-native-svg `Filter` primitives (`feGaussianBlur`, `feComposite`, `feFlood`, `feOffset`) are supported by the web build; native iOS/Android react-native-svg supports the same filter set only in recent versions | effect/satin 12.86, effect/inner_glow_center 15.30 |
| 6 | Angle and diamond gradient fill (`angle gradient fill`, `diamond gradient fill`) | Yes as vector geometry (wedges of SVG paths, four-quadrant linear gradients for diamond); no conic gradient primitive in RN/SVG | fill/gradient_angle 0.00, gradient_diamond 0.00, gradient_interp_perceptual_diamond 0.28, gradient_interp_perceptual_angle 2.03 |
| 7 | Adjustment layers (`adjustment layer <kind>`) | Partly: RN `filter` style has `brightness`, `contrast`, `grayscale`, `invert`, `saturate`, `hueRotate`, `sepia`, `blur`; SVG `feColorMatrix`/`feComponentTransfer` cover levels, posterize, threshold, gradient map, black&white, exposure; clarity/dehaze/grain stay omitted. Applies to the content below, so it needs a group wrapper | adjustment/brightness_legacy 0.00, exposure 0.00, invert 0.00, threshold 0.00, gradient_map_perceptual 0.12, black_white 9.80, clarity_grain_stacked 33.99, levels_perchannel 38.32, posterize 38.32, gradient_map_custom 40.21, clarity_dehaze_max 40.35, brightness 49.02, with_mask 69.47, clipped 84.58, gradient_map 86.45; psb/gradient_and_adjustment 0.01 (alone costs psb about 5 points) |
| 8 | Blend modes React Native cannot express (`blend mode HardMix/LinearDodge/Subtract/LighterColor/VividLight/Divide/LinearLight/PinLight/Dissolve`) | No for most: `mixBlendMode` knows only the CSS modes. LinearDodge/VividLight/LinearLight/PinLight/HardMix could be approximated only with SVG filters on the backdrop, which is not possible per layer; they stay omitted (a lower score is correct). Dissolve is random noise, stays omitted | blend_mode/hardmix 0.00, lineardodge 0.00, subtract 0.00, lightercolor 15.15, vividlight 28.97, divide 38.32, linearlight 38.32, pinlight 38.32, dissolve 68.86 |
| 9 | Group pass-through (no omission logged) | Yes: pass-through groups should emit no isolation; the 51.00 score points at blended children inside a pass-through group not reaching the group's backdrop | group/passthrough 51.00 |

All 71 files are covered: rows 1–9 hold 16 + 3 + 9 + 11 + 2 + 4 + 16 + 9 + 1 = 71 files, each once.

## What the fix items should expect

- Round 2 start point is exactly round 1's final: 90.18%, 0 FAIL.
- Rows 1–9 map onto the plan items rn-text-warp (1), rn-text-transform (2), rn-text-style (3), rn-overlays (4), rn-glow-satin (5), rn-gradients (6), rn-adjustments (7), rn-blend (8, 9).
- Files in rows 4, 6, 7 are 0–40% where nothing is drawn, so they hold the biggest possible gains; row 8 is mostly not fixable natively.

# Round 2 final

Measurement note, not a docs/ report. Ground truth is only the Photoshop-merged
composite (Image Data) stored in each psd-zoo file. Nothing from psd-tools or ag-psd was used.

- Commit measured: `7ee3c3eb` (main, which is also the last `reactnative/` change; it follows `311e9d03`, which draws Black & White adjustments as an SVG filter). It replaces the earlier finals at `6ef0060d` (96.31%) and `9bfea194` (98.77%).
- psd-zoo submodule: `4ac396b1e5d1c7ecfa247e98e66991dcd03a0e9a`
- Setup and command as for the baseline, with the default `--out` (`build/check/similarity/psd-zoo-exporters`)
- Per-file scores: `round2_final_psd-zoo.tsv`
- Compare: `scripts/measure_exporter_similarity.sh --compare tools/reactnative_capture/round2_baseline_psd-zoo.tsv tools/reactnative_capture/round2_final_psd-zoo.tsv`
  (exit status 1: it lists 3 files down by more than the default 0.05; 4 with `--threshold 0.0001`)
- Against the final at `9bfea194`: only `adjustment/black_white.psd` differs (9.80 -> 100.00), **none down** (also at `--threshold 0.0001`), 444 identical.
- Against the earlier final (`6ef0060d`): 30 files up, **none down** (also at `--threshold 0.0001`), 415 identical.

## Averages

| | Files | Average (FAIL = 0) | FAIL | Under 90% |
|---|---|---|---|---|
| baseline | 445 | **90.18%** | 0 | 71 |
| earlier final (`6ef0060d`) | 445 | 96.31% | 0 | 27 |
| final | 445 | **98.98%** | 0 | 3 |

The final average is above both earlier ones and no file FAILs. 15 files are "fully
baked" (`merged.png`: PSDs without layers, allowed by policy), none partially. The
strict score (no 3x3 neighbourhood search) of the final is 93.02%.

## Per category

| Category | Files | Baseline | Earlier final | Final | Change from baseline | Under 90% baseline | final |
|---|---|---|---|---|---|---|---|
| text_warp | 17 | 68.50% | 78.71% | 95.79% | +27.29 | 16 | 1 |
| effect | 37 | 72.95% | 99.91% | 99.91% | +26.95 | 13 | 0 |
| adjustment | 41 | 74.82% | 81.66% | 98.20% | +23.38 | 15 | 1 |
| blend_mode | 28 | 76.00% | 91.12% | 98.89% | +22.89 | 9 | 1 |
| fill | 34 | 88.30% | 99.67% | 99.67% | +11.37 | 4 | 0 |
| text | 67 | 91.92% | 96.47% | 96.47% | +4.55 | 12 | 0 |
| psb | 19 | 94.20% | 99.59% | 99.59% | +5.39 | 1 | 0 |
| group | 17 | 97.12% | 100.00% | 100.00% | +2.88 | 1 | 0 |
| bevel | 8 | 98.40% | 99.90% | 99.90% | +1.50 | 0 | 0 |
| canvas | 15 | 99.36% | 99.36% | 99.36% | 0 | 0 | 0 |
| document | 34 | 99.72% | 99.72% | 99.72% | 0 | 0 | 0 |
| misc | 3 | 99.93% | 99.93% | 99.93% | 0 | 0 | 0 |
| channel, color_mode, filter, layer, layer_comp, mask, shape, smart | 4/16/9/44/5/18/20/9 | 100.00% | 100.00% | 100.00% | 0 | 0 | 0 |

## Drop table (every file that went down from the baseline)

The first three are all that `--compare` lists at its default threshold. The fourth
shows up only with `--threshold 0.0001`. "MAE" is the plain mean absolute error over
the whole image against Image Data (`magick compare -metric MAE`, normalised; lower
is closer). "Strict" is the project metric without its 3x3 neighbourhood search.
"Baseline" values come from a rebuild of the baseline commit `ee656872` made for the
earlier final, which reproduced its four scores exactly; the final values were measured
again on `7ee3c3eb` and equal the earlier finals'.

| File | Score | Omitted (layer: attribute) | Strict | MAE | Cause |
|---|---|---|---|---|---|
| text/align_justify | 97.25 -> 94.48 (-2.77) | none reported | 25.27 -> 44.36 | 0.0175 -> 0.0086 | Metric artefact (see below). Change: box text is now set paragraph by paragraph with letter spacing instead of `textAlign: 'justify'`; both lines reach the box edges as in Photoshop, while the baseline spread only the word gaps of line 1 and left line 2 short (`24414bd4`, `fb0797a7`, `69396c52`). |
| text/justify_all | 97.50 -> 94.37 (-3.13) | none reported | 24.95 -> 49.96 | 0.0176 -> 0.0075 | Metric artefact. Same change: the letter-spaced last line "l i n e  o f ..." now matches Photoshop; the baseline drew it unjustified, about half as wide. |
| text/list_bullet_paragraph_box | 97.39 -> 93.99 (-3.40) | none reported | 21.28 -> 48.42 | 0.0404 -> 0.0133 | Metric artefact. Change: list layers are now rows with native bullets (`a161218b`). The baseline drew no bullets and started the text at the bullet's x; the final has Photoshop's bullets, indent and wrapping. |
| adjustment/clarity_dehaze_max | 40.35 -> 40.33 (-0.02) | 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze (both runs) | 37.31 -> 37.27 | 0.2405 -> 0.2405 (slightly lower) | The only export change is that the circle is now an SVG `<Path>` instead of a `borderRadius` View (`ba7b3398`), which changes its antialiased edge. The low score itself is the omitted adjustment layer. |

**Why the scores fell although the output is closer.** The project metric counts only
non-white pixels and, where a pixel differs, takes the best match within one pixel in
either direction. On small dense black text on white, that lets glyphs that are in the
wrong place still match some neighbouring ink, so the baseline's wrong layouts scored
about 97. Its score without the search is 21-25, against 44-50 for the final. The three
text drops are this effect, not a worse export. Nothing was tuned to hide them; the
metric is unchanged, and no guard floor was lowered.

## Still under 90% (3 files)

Each logs the omission that accounts for it.

| File | Score | Omitted (layer: attribute) | Why it stays |
|---|---|---|---|
| adjustment/clarity_dehaze_max | 40.33 | 'Clarity and dehaze 1': adjustment layer Clarity and Dehaze | Clarity and Dehaze is a local, image-dependent contrast operation with no React Native or react-native-svg equivalent. |
| text_warp/vdistort | 68.05 | 'VDISTORT': text warp | The file uses vertical distortion, which is not drawn: `src/psdgui/qpsdtextwarp.cpp` records that Photoshop's composite fits none of the vertical distortion models tried. |
| blend_mode/dissolve | 68.86 | 'Dissolve Layer': blend mode Dissolve | Dissolve is Photoshop's random noise pattern; React Native has no such blend mode and cannot reproduce the noise natively. |

`adjustment/black_white` (9.80 before) is now drawn by an SVG filter and scores 100.00.
It has one backdrop colour, so it does not tell the exporter's min/mid/max formula apart
from PsdGui's.

The capture is react-native-web in Chromium, so scores show web behaviour. Some native
drawing is platform-limited, and several files that score 100 here report it: the
SVG-filter adjustments, Black & White included, are omitted on iOS (`adjustment layer
<kind> on iOS`), Vivid Light and Divide on iOS and Android, and `filter: invert` /
`contrast` is documented as Android-only. A Black & White tint is not drawn on any
platform (`adjustment layer Black & White tint`); `adjustment/black_white` has no tint.
