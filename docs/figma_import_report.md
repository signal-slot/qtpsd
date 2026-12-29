# Figma import and export fix report

Plan #585: a Figma document imported by the Figma importer and exported to Slint
and QtQuick came out broken when no export hints were set. This report records
the evidence for the fixes. It was re-verified on the tip `50e297f1`; the base is
`dcf388ae` (293 commits between them, from this plan and from other plans).

Only the synthetic fixtures `tests/auto/shared/figma_synthetic/*.json`
(`document`, `masks`, `vector`, `style`, `strokes`, `pills`, `alpha`) were used.
No customer file or content is in the repository (see
[Customer-content search](#customer-content-search)). Photoshop is the only
ground truth for PSD output: the Photoshop composite inside the PSD files and
`docs/images/psd2png/`. No psd-tools or ag-psd output was used to judge anything.

## c6 / psd-zoo before-after export diff (Slint, QtQuick)

### Method

- Two builds, both Debug: base `dcf388ae` (git worktree, `build/base`) and the tip
  (`build/check`).
- `scripts/psd_output_manifest.sh` ran over **all 445** `.psd`/`.psb` files of
  `tests/auto/3rdparty/psd-zoo` (a full list was passed; the default list has only
  106 files) for Slint and QtQuick, with `--resolution original`. Every output file
  is hashed. No export failed in either run (no `<export-failed>` line).
- The base manifest has 2690 entries and the tip manifest 2803. Two runs of the same
  build give identical manifests.
- Net difference base to tip: **Slint 540 entries** (160 changed, 231 added,
  149 removed) and **QtQuick 181 entries** (70 changed, 71 added, 40 removed). Added
  and removed entries are mostly `unsupported_attributes.txt` reports, shader `.qsb`
  files and baked PNG files.
- Attribution: the same manifest was taken at checkpoints along the (linear) history
  and every pair of neighbours was compared. 31 checkpoints cover all commits that
  can change Slint or QtQuick output (`src/plugins/psdexporter/slint`,
  `src/plugins/psdexporter/qtquick`, `src/psdexporter`, `src/psdcore`). A commit
  that sits between two checkpoints is named in the table. The sum over all
  intervals accounts for every entry of the net difference.
- The four Slint commits that changed PSD output because of this plan were built
  together with their parents (`9c60bae0`, `fe3daa2f`, `be9eef15`, `b5b48c61`) and
  their Slint manifests compared one by one (see below).

### Slint

| Commit | Files | Change and explanation |
|---|---|---|
| `8674c85d` (CMYK shape fills through the ICC profile; other plan) | `psb/cmyk` (1) | `background: #3ebfed` becomes `#1a96cc`. The colour now goes through the document profile like Photoshop; the commit has its own test against the Photoshop composite. |
| `cfa76641` (stop baking layers, text, fills, masks, overlays; other plan) | 507 entries: adjustment 121, blend_mode 111, text 87, text_warp 51, effect 38, mask 25, psb 17, fill 21, group 16, shape 7, bevel 8, document 3, layer 1, layer_comp 1 | The `*_baked.png` images and baked text/fill/mask/overlay images are no longer written. The element stays (a `Text`, a `Rectangle` with gradient, a clipped group) or the omission is reported in `unsupported_attributes.txt`. This follows the project rule of 2026-12-23 (no rasterization). Not a score change. `abb62192` (this plan, rounded whole-folder clip) lies just before it and changes no psd-zoo file. |
| `23e7f995` (stop baking satin, inner glow, gradient overlay in `saveLayerImage`; other plan) | 12: `blend_mode/blend_interior_effects`, `effect/gradient_overlay`, `gradient_overlay2`, `inner_glow`, `inner_glow_center`, `satin` (image and report each) | The layer image no longer contains the effect; the effect is reported. Lies between `ae1edcd1` and `89835bb0`; `7de87095` (JSON exporter) is in the same interval and does not touch Slint. |
| `89835bb0` (report every attribute left out; other plan) | 13 report files: `effect/stroke_gradient`, `psb/text_and_effects`, `text/align_justify`, `anti_alias_none`, `anti_alias_strong`, `drop_shadow`, `justify_all`, `leading`, `strikethrough`, `underline`, `vertical`, `with_effect`, `list_bullet_with_effect` | Only `unsupported_attributes.txt` changes; no `.slint` output changes. |
| `22ee42fd` (this plan) | `shape/ellipse_tall`, `shape/ellipse_wide` | Path coordinates with up to 3 decimals: control points such as `203` become `202.797`, `79` becomes `78.614`, `23` becomes `23.386`. A true ellipse Bezier needs the fraction; integer rounding bent the curve by up to 0.4 px. Closer to Photoshop (or equal where the value was already whole). |
| `b6506cdc` (this plan, `slint-fractional-lengths`) | `effect/stroke_center`, `shape/no_fill`, `shape/vector_stroke`, `psb/tall_40000`, `psb/wide_40000` | Fractional x/y/width/height and stroke widths. Inner Rectangle x/y `1px` becomes `1.5px` for a centred 3 px stroke (`shape/no_fill`, `shape/vector_stroke`); `effect/stroke_center` goes `-3px` to `-2.5px` (outer) and `3px` to `2.5px` (inner); `psb/tall_40000` height `1000px` becomes `999.999px` and y `1px` becomes `1.001px` (`wide_40000`: width and x the same way). A centred 3 px stroke has its edge at half the stroke width, so 1.5 and 2.5 are the Photoshop geometry; the rounded values were up to 0.5 px off. |
| `28c1932d` (this plan, `slint-pill`) | `document/artboard_bg_black`, `_custom_color`, `_transparent`, `_white` | A stretched elliptic `Path` of about 102 px becomes an exact 100 px `Rectangle` with `border-radius: 50px`. A Slint `Path` without a viewbox scales its commands to its whole-pixel width/height, which made the old circle 2 px too big (102 instead of 100). Closer to Photoshop. |
| `294f487e` (this plan) | `shape/ellipse_tall`, `shape/ellipse_wide`, `shape/multiple_on_layer` | The lines `stroke: transparent;` and `stroke-width: 1px;` are removed from fill-only Paths, because FemtoVG shrinks the Path viewbox by the stroke width. Equal or closer to Photoshop (the shape is no longer shrunk). |

Per-commit check of the four plan commits (parent against commit, Slint, all 445
files): `22ee42fd` changes exactly 2 files, `b6506cdc` 5, `28c1932d` 4 and
`294f487e` 3 (`ellipse_tall` and `ellipse_wide` are in two of the commits). Nothing
else changes in those steps. In the checkpoint chain the interval that contains all
four commits holds exactly these 12 distinct files and nothing else; the Slint
commits `d6785598`, `abb62192`, `c1383d0d`, `52808371`, `95cfc701`, `5f1ffbcb`,
`66413461`, `fc5bea32`, `66f4b765`, `6c714f32`, `cb2f3d6a`, `944cd950` change no
psd-zoo Slint file. `docs/images/psd2png/` holds no render of these files, so the
"closer to Photoshop" statements come from the geometry the PSD stores (shape
bounds, stroke width and alignment), not from a pixel comparison.

This plan changed Slint PSD output only through the four commits above, each
explained as closer to Photoshop (or equal), as the plan's person-set rules allow.
Other Slint differences come from other plans' commits listed in the table.

### QtQuick

| Commit | Files | Change and explanation |
|---|---|---|
| `8674c85d` (CMYK) | `psb/cmyk` | `color: "#ff3ebfed"` becomes `"#ff1a96cc"`, same as Slint. |
| `ace714e9` (list markers of centred and right-aligned point text) | `text/list_bullet_centered` | The marker is now exported. |
| `da196874` (stop baking layer effects and Dissolve) | 40: `blend_mode/dissolve`, `effect/color_overlay`, `color_overlay_blendmode`, `combined_3`, `inner_shadow`, `multiple_effects`, `outer_glow`, `outer_glow_spread`, `pattern_overlay_angle`, `stroke_gradient`, `stroke_gradient_smooth`, `stroke_gradient_stripes`, `stroke_pattern_angle` | Baked effect images (and `blend.frag.qsb`) are removed; the omission is reported. |
| `4765df32` (Camera Raw Clarity and Dehaze shader chain) | 18: `adjustment/clarity_*`, `dehaze_*`, `psb/clarity_and_grain` | `cameraraw.frag.qsb` and a weight image are written; the layer is drawn natively. `clarity_negative` gets a report. Lies after `1f771884`, `0637bfaf` and `abb62192`, which change no psd-zoo QtQuick file. |
| `23e7f995` (stop baking satin, inner glow, gradient overlay in `saveLayerImage`) | 12: `blend_mode/blend_interior_effects`, `effect/gradient_overlay`, `gradient_overlay2`, `inner_glow`, `inner_glow_center`, `satin` | Layer image without the effect, plus a report. |
| `59470cae` (stop baking gradients and pattern fills) | 12: `fill/gradient_diamond`, `fill/gradient_interp_perceptual_diamond`, `shape/pattern_fill_angle`, `shape/stroke_pattern_angle` | Baked images removed, reported. |
| `e24c2aa2` (report attributes dropped silently) | 21 reports: grain, selective colour, colour lookup, bevel and emboss files | Reports only. `f6c921f5` (NoGPU reports adjustment layers) changes no psd-zoo file. |
| `c1a5a205` (keep warped and emoji text as Text) | 53: `text_warp/*` (17), `text/emoji` | Baked text images become `Text` elements; the warp is reported. |
| `11ee0d2b` (keep clipped layers as elements, mask natively) | 8: `mask/clipping_chain`, `clipping_mask`, `clipping_mask_chain` | Clipped layers are elements, not baked. `1f5af192` and `74dd9658` change no psd-zoo file. |
| `1e7aa1fa` (clip hard rectangular layer masks natively) | 7: `mask/mask`, `multiple_layer_masks`, `multiple_masks` | Baked mask images removed. |
| `db8ce8d7` (inner glow shader) | 9: `effect/inner_glow`, `inner_glow_center`, `blend_mode/blend_interior_effects` | `innerglow.frag.qsb` written; report removed. |
| `0b1832a8` (gradient overlay of raster layers) | 2: `effect/gradient_overlay`, `gradient_overlay2` | Native gradient. |
| `835dba58` (tile pattern fills natively) | 12: `effect/pattern_overlay_angle`, `stroke_pattern_angle`, `shape/pattern_fill_angle`, `stroke_pattern_angle` | Pattern tile image, report removed. |
| `e16f2fa8` (diamond gradient shader) | 8: `fill/gradient_diamond`, `gradient_interp_perceptual_diamond` | `diamond.frag.qsb` and a lookup image. |
| `0a33b158` (Normal colour overlay as colour replacement) | 4: `effect/color_overlay`, `multiple_effects` | `coloroverlay.frag.qsb`. |
| `3060b8f3` (gradient stroke effect natively) | 6: `effect/stroke_gradient`, `stroke_gradient_smooth`, `stroke_gradient_stripes` | Native stroke, report removed. |
| `50e297f1` (satin shader chain; tip) | 3: `effect/satin` | `satin.frag.qsb`, report removed. |

Commits `0a33b158`, `e16f2fa8`, `3060b8f3` and `50e297f1` are newer than the list of
known commits given to this item; each one is isolated by its own checkpoint, so
they are attributed, not unexplained.

**This plan's QtQuick commits changed no psd-zoo output.** The checkpoints at
`1f771884`, `aeb4ddd1`, `353b265d`, `0e6219c7`, `b5b48c61` and `d331f345` each show
0 QtQuick entries against their neighbours.

### Unexplained differences

UNEXPLAINED: none.

### Gate

`ctest --test-dir build/check --output-on-failure --timeout 900 -E tst_psdexporter_similarity -j4`
on the tip (Debug, `-DQT_BUILD_TESTS=ON`): **100% tests passed, 0 tests failed out of
382** (about 827 s). The similarity test is excluded as required.

## Notes of slint-fractional-lengths (c11)

- Fractional x, y, width, height and stroke widths are written through
  `slintLength` and `slintStrokeWidth` in `slint.cpp`; stroke widths are no longer
  rounded (commit `b6506cdc`). The regression golden
  `tests/auto/psdexporter/regression/data/simple/path_with_border.expects/Slint`
  has `stroke-width: 17.25px`.
- Synthetic test: the thin-bar row `styleBars` (`style.json`) in
  `tests/auto/psdexporter/figma_slint` checks the fractional lengths.
- psd-zoo changes of `b6506cdc` (five files) are explained in the Slint table above:
  `effect/stroke_center`, `shape/no_fill`, `shape/vector_stroke`, `psb/tall_40000`,
  `psb/wide_40000`.
- `Path` `stroke-line-cap` and `stroke-line-join` are emitted natively. A
  `Rectangle` border has no join property in Slint, so a Round or Bevel join on a
  rectangle border is still reported (`unsupported_attributes.txt`).

## Notes of slint-pill and qtquick-pill (c14)

- Slint: the ellipse detection was removed for `RoundedRectangle`. In `pills.json`,
  `Pill Wide`, `Pill Wide Over` and `Pill Tall` are stadium `Rectangle`s with radius
  `min(cornerRadius, min(w,h)/2)`: 15.5, 20 and 15 (sizes 31, 40 and 30 px;
  `Pill Wide Over` has cornerRadius 100). `Ellipse Control` stays an elliptic `Path`.
  Commit `28c1932d`; its four psd-zoo changes (`document/artboard_bg_*`) are
  explained above.
- QtQuick: no fault. The importer clamps the radius, and QtQuick's detection fires
  only above half the shorter side + 0.1. Test commit `926ceac4`
  (`tests/auto/psdexporter/figma_qtquick_pill`, the commit was `31019e60` on its
  branch before it was merged). The earlier item recorded that the QtQuick psd-zoo
  manifest is identical with and without the dormant detection; that comparison was
  not repeated here (the dormant detection cannot be switched off without changing
  code). No image is written for pills.

## Notes of figma-stroke-outline (c15)

- Cause: the `figma.cpp` VECTOR/STAR/POLYGON/BOOLEAN_OPERATION branch used
  `strokeGeometry` (already the outline of the stroke) but kept the pen, so the
  outline was stroked again and looked twice as thick.
- Fix `cebafe85`: path = outline, brush = stroke paint, no pen, alignment Center,
  fill rule from `windingRule`, the node rectangle holds the outline. Nodes with fill
  and stroke are unchanged.
- The change is importer-only, so psd-zoo output is unchanged. In the diff above the
  interval that contains `cebafe85` shows only the 7 Slint entries of `28c1932d`
  (4) and `294f487e` (3) and 0 QtQuick entries.
- Tests: `tst_psdimporter_figma_strokes`, `tst_psdexporter_figma_slint_strokes`,
  `tst_psdexporter_figma_qtquick_strokes` (fixture `strokes.json`).
- The earlier judgement that a thick line icon was the renderer's fault was wrong;
  the importer was the cause.

## figma-report (c7): final report (a)-(d)

### (a) Cause, fix, place

| Symptom | Cause and fix | Place / commit |
|---|---|---|
| Frame content at 0,0 on top of each other (Slint) | `traverseTree` flattened a folder with an empty id and dropped the folder offset. The offset of a folder with a real rect is now kept. | `slint.cpp`, `d6785598` |
| Rounded frame does not clip; vector mask | Rounded folder clip and rounded-rectangle vector masks are written as `border-radius` + `clip: true`. QtQuick: rounded artboard clips. | Slint `abb62192`, `52808371`; QtQuick `1f771884` |
| Frame fill (`#000000`) stays white | Already emitted at the base; now guarded by tests `frameFill` and `roundedClip`. The original cause was not separable. | tests in `figma_slint`, `figma_qtquick` |
| Rotated rectangle becomes a thick vertical bar | Importer builds the rectangle from node size and `relativeTransform` as a Path. | `figma.cpp`, `d22820c4` |
| Rotated text lost | Native `transform-rotation` (Slint) and `rotation` (QtQuick); text transform setter and geometry helpers. | `c1383d0d`, `aeb4ddd1`, `321ff9ac`, `4e5c11ba`, `7966715f` |
| `arcData` ellipse not drawn | Non-full arcs come from `fillGeometry` and are drawn as native paths. | `202b7159`, `c1383d0d`, `aeb4ddd1` |
| `visible=false` inside an instance | Instance content exported, hidden overrides honoured (Slint, QtQuick inline). | `95cfc701`, `353b265d`, `fc5bea32` |
| Frame strokes | Imported as a top-most synthetic stroke shape. | `06ffe553` |
| Stroke-only outline twice as thick | See c15. | `cebafe85` |
| No Figma credentials on task machines | Offline Figma REST JSON input and synthetic fixtures. | `62643fc7` |
| Missing pictures silently skipped | Reported as layer name + attribute. | `01869e00`, `96092efb` |
| Fractional rectangle and ellipse geometry lost | Importer keeps fractions. | `6931b1f3` |
| Image `scaleMode` ignored | Slint `image-fit`, QtQuick `fillMode`. | `ee58e3c0`, `5f1ffbcb`, `0e6219c7` |
| Slint font weight | Numeric weight emitted unless 400. | `66413461` |
| Slint path precision, lengths, caps, joins, pills, fill-only Paths | 3 decimals; fractional lengths and stroke widths, native caps and joins; stadium rectangles; no stroke on fill-only Paths. | `22ee42fd`, `b6506cdc`, `28c1932d`, `294f487e` |
| Slint alpha, page background, stale report | Alpha of Path and Rectangle colours; page colour as window background; stale stroke-opacity report dropped. | `66f4b765`, `6c714f32`, `944cd950`, `cb2f3d6a` |
| QtQuick page background, tile and stretch | Root background; dropped image tile scale and stretch are reported. | `d331f345`, `b5b48c61` |
| Test coverage | Tests at 480 and 800 frame sizes; xvfb Slint capture. | `e13335d6`, `537e44b1` |

### (b) Inputs and rendering

- Inputs: the synthetic fixtures `document`, `masks`, `vector`, `style`, `strokes`,
  `pills` and `alpha` (`tests/auto/shared/figma_synthetic/*.json`), at frame sizes
  480 and 800 (`figmasynthetic.h`: `frameSizes()`), with no export hints and with
  ids.
- Slint: `tst_psdexporter_figma_slint_xvfb` renders with `slint-viewer`
  (FemtoVG, version 1.19.1 found on this machine) under `xvfb-run` through
  `scripts/slint2png.sh`, with the pixel probes `rotationArcsPixels`,
  `maskClipsPixels` and `vectorPixels`. The other Slint tests check the `.slint`
  text.
- QtQuick: QQuickView with the offscreen software scene graph, plus the `_rhi`
  variants (`QSG_RHI_BACKEND=opengl`, xcb, software GL).
- Importer: model tests (`tst_psdimporter_figma*`).
- All of these pass in the gate above (382/382).

### (c) Not reproduced or unsupported

- The real Figma file was not available and was not rendered; a person checks it.
- The original cause of the frame fill staying white was not reproduced (it was
  already emitted at the base).
- FemtoVG draws thin filled bars fatter; that is renderer antialiasing, not the
  exporter.
- A `Path` with whole-pixel bounds and 3-decimal commands is scaled, not clipped,
  when it has no viewbox, so the exporter writes a viewbox.
- What a target cannot express is omitted and reported as layer name + attribute via
  `reportUnsupported`; nothing is rasterized.
- Windows and macOS are covered only by GitHub CI.
- Digit spacing next to weighted digits: the code now emits the font weight
  (`66413461`); a separate digit-spacing fault was not reproduced here.

### (d) Commits

`git rev-list --count dcf388ae..HEAD` is **293** (this plan's and other plans'
commits, linear history). The plan's commits named in (a): `d6785598`, `abb62192`,
`52808371`, `1f771884`, `d22820c4`, `c1383d0d`, `aeb4ddd1`, `321ff9ac`, `4e5c11ba`,
`7966715f`, `202b7159`, `95cfc701`, `353b265d`, `fc5bea32`, `06ffe553`, `cebafe85`,
`62643fc7`, `01869e00`, `96092efb`, `6931b1f3`, `ee58e3c0`, `5f1ffbcb`, `0e6219c7`,
`66413461`, `22ee42fd`, `b6506cdc`, `28c1932d`, `294f487e`, `66f4b765`, `6c714f32`,
`944cd950`, `cb2f3d6a`, `d331f345`, `b5b48c61`, `e13335d6`, `537e44b1`, plus the
pill test `926ceac4`. Every hash was checked with `git log -1` on the tip.

## Customer-content search

- `git grep -nIi customer` (tests/auto/3rdparty excluded): one hit, a comment in
  `tests/auto/psdexporter/figma_qtquick_alpha` saying the document is synthetic and
  has no customer data.
- `git grep -nIi figma.com`: the importer's own API endpoints and the placeholder in
  `figma.cpp`, and the source link of the public Figma community sample (see
  below). No other URL or file key was added by `dcf388ae..HEAD` (checked on the
  added lines of the diff).
- `.fig` references: the importer's local `.fig` file support (code and comments)
  and one commit message about missing images on the `.fig` path; no `.fig` file in
  the repository changes.
- `git log --format=%B dcf388ae..HEAD` for customer, Figma URLs, `.fig` and file
  keys: only that `.fig` support remark.
- `tests/auto/psdimporter/figma/data/primitives` (commit `5a29ba1f`, another plan)
  is a snapshot of a public Figma community sample; its source link is in its README
  and is not repeated here.
- Result: no customer content, name, image or file key.
