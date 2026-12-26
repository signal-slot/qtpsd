# React Native exporter, round 2 baseline (psd-zoo)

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
