# Exporter rasterization fallbacks: inventory

This is the inventory for plan #584. It lists every place where a qtpsd exporter
turns something the target cannot express into a generated image, and says
what is to happen to each place.

**Policy (owner, 2026-12-23).** What a target cannot express natively stays
unsupported. Never rasterize (bake to an image) a layer, text, path, fill,
gradient, stroke, effect, blend or the whole screen to make the output look
like Photoshop. Keep the element and leave out only the unsupported attribute.
Never drop a whole layer. Report every omission as *layer name + attribute*. A
lower similarity score that results from this is correct. Ground truth stays
Photoshop's merged composite only.

**Allowed images (not fallbacks):**
- image layers themselves
- linked images
- pattern and texture fill images
- LUT and weight images that feed adjustment shaders
- the merged image of a PSD with no layers
- layers a person marked for image export with an export hint

**How this was made.** The code of `main` at `d06ddacc` was read, not just
grepped. The reading covered every function that creates or saves a `QImage`:
`imageStore.save`, `saveLayerImage`, `QPsdLayerBake::save`, `QImage::save`,
`saveImageAsset` and `imageToBase64`. Line numbers are approximate (±10).
Tests are directories under `tests/auto/psdexporter/`. "Regression goldens"
means `tests/auto/psdexporter/regression/data/{simple,blend_mode}/*.expects/<Exporter>/`.

**Status values:**
- **remove**: planned removal. The element stays and the named attribute is
  reported.
- **kept**: one of the allowed exceptions; the reason is given.
- **question**: the code cannot settle it. Three such places were found.
  No owner answer arrived in time, so each was decided by judgement; see
  [Decisions taken without an owner answer](#decisions-taken-without-an-owner-answer).
  The owner may override them.

## Attribute names

Every **remove** entry names the attribute to report. Use these forms (lower
case, Photoshop terms) so that reports from all exporters read alike:

| Kind | Form | Example |
|---|---|---|
| layer blend | `blend mode <Name>` | `blend mode Multiply`, `blend mode Dissolve` |
| group blend | `group blend mode <Name>` | `group blend mode Overlay` |
| adjustment layer | `adjustment layer <Kind>` | `adjustment layer Curves`, `adjustment layer Grain` |
| clipping | `clipping mask` | |
| masks | `layer mask`, `vector mask`, `vector mask feather`, `vector mask density` | |
| layer effects | `<effect> effect` | `drop shadow effect`, `inner shadow effect`, `outer glow effect`, `inner glow effect`, `bevel and emboss effect`, `satin effect`, `color overlay effect`, `gradient overlay effect`, `pattern overlay effect`, `stroke effect`, `gradient stroke effect`, `pattern stroke effect` |
| fills | `<kind> gradient fill`, `pattern fill`, `fill` | `diamond gradient fill`, `angle gradient fill` |
| vector strokes | `gradient stroke`, `diamond gradient stroke`, `pattern stroke` | |
| geometry | `path geometry`, `ellipse geometry` | |
| text | `text warp`, `vertical text`, `text transform`, `faux bold`, `faux italic`, `small caps`, `glyph scale`, `baseline shift`, `list marker`, `color emoji glyphs`, `font family <F>`, `font size <n>`, `underline`, `strikethrough`, `tracking`, `mixed run styles`, `anti-aliasing <mode>` | |

`QPsdLayerBake::Decision::why` (`src/psdexporter/qpsdlayerbake.cpp:656-713`)
already builds most of these strings: `blend mode X`, `group blend mode X`,
`adjustment layer`, `clipped to the layer below`, `layer mask`, `vector mask`
and `effect <name>`. It has two gaps:
- `blendName()` (:234) returns the 4-character PSD key (`mul `, `over`), not
  the readable name.
- It says `clipped to the layer below` where this inventory says
  `clipping mask`.

Items that reuse the `decide()` logic for reporting should map both to the
forms above.

---

## 1. Shared code (`src/psdexporter`)

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| B1 | `qpsdexporterplugin.cpp`: `applyInnerEffects` :364-376, called by both `saveLayerImage` overloads :401, :421, :450 | Satin and inner glow painted into the saved layer image | Every `saveLayerImage` call on a layer with an enabled satin or inner glow | effects_raster, qtquick_inner_effects, qtquick_effects_guard, lvgl_text_effect, render, shared_layerimage | **removed** (shared-layerimage): `saveLayerImage` saves the layer's own pixels without satin and inner glow and reports each with `reportUnsupported`. Kept only for the hint path (D-1): a layer that a Native Button names as `imageSource` (`isMergedSourceLayer`) is baked automatically, and a caller may opt in with `LayerImageEffects::BakeEffects` for another allowed exception; the default is `OmitEffects` | `satin effect`, `inner glow effect` | other (shared) |
| B2 | `qpsdexporterplugin.cpp`: `saveLayerImage` :402, :422, :451 → `QPsdAbstractLayerItem::applyGradient` (`src/psdgui/qpsdabstractlayeritem.cpp:1187`) | Gradient overlay effect painted into the saved image. For a non-image layer with `gradient()`, its gradient fill as well | Layer has a gradient overlay (`hasGradientOverlay()`) or a `gradient()` | qtquick_effects_guard, flutter_guard_effects, lvgl_bake, lvgl_bake_caps, shared_layerimage | **removed** (shared-layerimage): `applyGradient` is no longer called for non-exempt layers; the omission is reported. The "fill case" is the same effect: `QPsdAbstractLayerItem::gradient()` is built only from the lfx2 `GrFl` gradient overlay (`qpsdabstractlayeritem.cpp` :317-445), not from a `GdFl` fill, so both cases are reported as `gradient overlay effect`. Hint path kept as in B1 (D-1) | `gradient overlay effect` | other (shared) |
| B3 | `qpsdexporterplugin.cpp`: `saveLayerImage` :393-400, :413-420, :442-449 | Fill opacity (only when the layer has effects) and the raster layer mask applied to the layer's own pixels | Layer has effects and fill opacity < 1; layer has a raster mask | effects_raster, qtquick_transparency_shapes | kept for image layers: these change the alpha of the image layer's own pixels and add no rendered content | — | — |
| B4 | `qpsdexporterplugin.cpp`: `saveLayerImage(const QPsdAbstractLayerItem *)` :429-453 | The Photoshop raster of a **text or shape** layer | Whatever the caller decides. The call sites are the fallbacks listed per exporter below (Q7, S4, S6, S7, L2, L5, F2, F3, F4) or the export-hint path (Q22, S12, F10) | see callers | follows its caller | — | per caller |
| B5 | `qpsdlayerbake.{h,cpp}`: `QPsdLayerBake::decide` :656, `bake` :717, `save` :814 | The layer's coverage cut out of the Photoshop merged composite and saved as `<name>_baked.png`. A baked folder replaces its whole subtree | Layer has an adjustment, a blend mode, clipping, a layer mask, a vector mask or an effect that the caller's `Capabilities` lack | bake (all rows), plus every user test listed under S1, S3, L1, L4, F1, R1, R2 | remove: delete once S1, S3, L1, L4, F1, R1 and R2 are gone | (from `Decision::why`, mapped as above) | remove-layerbake |
| B6 | `qpsdimagestore.cpp` :117 | Nothing. Only encodes the images other code hands it | — | — | not a fallback | — | — |

`src/psdexporter/qpsdexportertreeitemmodel.cpp` creates no images.

## 2. QML base, QtQuick and Qt for MCUs

Files:
- `src/psdexporter/qpsdqmlexporterplugin.cpp` (QML below)
- `src/plugins/psdexporter/qtquick/qtquick.cpp`
- `src/plugins/psdexporter/qtformcu/qtformcu.cpp`

**Effect modes.** The base defaults to `NoGPU` (`qpsdqmlexporterplugin.h:57`).
QtQuick defaults to `EffectMaker` and can be set to `NoGPU` or `Qt5Effects`
(`qtquick.cpp:27, 63`).

Qt for MCUs does not override `effectMode()`, so it always runs as **NoGPU**
and reaches every NoGPU path. It overrides only these:
- `applyBlendModes`, which strips `blendMode` (`qtformcu.cpp:337`)
- `applyAdjustmentLayer`, a no-op (:343)
- the `supports*` and `buttonHighlightedSupported` flags
- `adjustComponentRoot`

It does not override `exportTo`, `traverseTree`, `outputText`, `outputShape` or
`outputImage`. Every entry below therefore applies to Qt for MCUs unless it says
otherwise.

`qtquick.cpp` creates no images itself.

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| Q1 | QML `exportTo` :192-215 (`needsMergedFallback`) → `appendMergedImage` :173-190 | **The whole screen** becomes `merged.png`, the Photoshop composite; no layer is exported | `effectMode() == NoGPU` (always for Qt for MCUs; QtQuick only when set), a merged image exists, and any layer anywhere has a blend mode other than Normal/PassThrough/Invalid | No test exercises it. No test sets NoGPU, and the `blend_mode` regression goldens hold only Flutter. Regression goldens `simple/*.expects/QtForMCU` have no blend modes | remove: export the layer tree. Each such layer stays Normal | `blend mode <Name>` on each layer | qml-merged-fallback |
| Q2 | QML `exportTo` :226-228 | `merged.png` | No element was produced (`window.children.isEmpty()`) | regression goldens | kept (merged image of a PSD with no layers). Caveat: it also fires when layers exist but every one is skipped, hidden or empty | — | qml-merged-fallback (check only; may tighten the condition to "no layers") |
| Q3 | QML `traverseTree`, Embed, clipping branch :4693-4730 | The clipped layer's raster (any type: **text, shape** or image) cut by the base layer's alpha, saved as `<name>.png` and emitted as `Image` | Layer is clipped (`clippingMaskIndex` valid) and is not an adjustment. All modes. A clipped layer with a null image (e.g. a folder) is dropped silently | qtquick_misc, qtquick_mask_guard, qtquick_guard_adjust_blend (`*_clipped` rows), qtquick_effects | remove: emit the native element and leave out the clip (or use a native MultiEffect mask in GPU modes) | `clipping mask` | qml-effects |
| Q4 | QML `traverseTree` :4785-4800 | Layer mask written as an alpha PNG `<name>_mask.png`, used as the MultiEffect `maskSource` | Layer has a raster mask | qtquick_mask_guard, qtquick_groupmask_guard, qtquick_group_guard, qtquick_vectormask | kept: mask data feeding a native effect, like the LUT and weight images | — | — |
| Q5 | QML `outputFolder` :851-888 | A pattern fill layer (PtFl folder without children) tiled into a layer-size PNG | Folder with `PtFl` and no children | qtquick_pattern, qtquick_fills | kept (pattern fill image) | — | — |
| Q6 | QML `applyAdjustmentLayer` :1384 (curves LUT), :1472 (gradient map LUT), :1515 (weight) | 256×1 LUT PNGs and the weight-mask PNG, read by the adjustment ShaderEffect at run time | Adjustment `curv` / `grdm`; masked or clipped adjustments. Not on Qt for MCUs (no-op there) | qtquick_guard_adjust_blend, qtquick_misc | kept (LUT/weight images for adjustment shaders) | — | — |
| Q7 | QML `outputText` :1784-1795 | The whole text layer through `saveLayerImage(textLayer)`, emitted as `Image` | `text->isWarped() \|\| hasEmoji(text)` | qtquick_text_emoji (accepts Text or Image), qtquick_text_transform, qtquick_misc (text_warp) | remove: emit `Text` | `text warp`, `color emoji glyphs` | qml-effects |
| Q8 | QML `outputShapeItem` (PathInfo::None, gradient `default:`) :3444-3454 | The whole shape layer through `saveLayerImage(shape)` | Fill layer whose `effectiveGradient` is not Linear/Radial/Conical (practically dead: Diamond arrives as a texture, see Q9) | none | remove | `<kind> gradient fill` | qml-fills |
| Q9 | QML `outputShapeItem` (PathInfo::None) :3498-3518 | Diamond gradient texture painted into a layer-size PNG | Fill layer without a path whose brush is `Qt::TexturePattern` (only the Diamond gradient makes one, `src/psdgui/qpsdshapelayeritem.cpp:316-349`) | qtquick_diamond, qtquick_fills | remove | `diamond gradient fill` | qml-fills |
| Q10 | QML `outputShapeItem` (Rectangle) :3843-3861 | `brush().textureImage()` saved and emitted as `Image`. The comment "composited fill" is stale; only Diamond reaches it | Rectangle path with a TexturePattern brush | qtquick_diamond, qtquick_fills | remove | `diamond gradient fill` | qml-fills |
| Q11 | QML `outputShapeItem` (RoundedRectangle) :4219-4236 | Same as Q10, as an Image clipped by a Rectangle | Rounded-rectangle path with a TexturePattern brush | qtquick_diamond, qtquick_fills | remove | `diamond gradient fill` | qml-fills |
| Q12 | QML `outputShapeItem` (PathInfo::None, pattern) :3456-3497 | Pattern tiled into a layer-size PNG | Fill layer without a path that has a pattern fill (`patternFill()` / vscg pattern) | qtquick_pattern, qtquick_fills | kept (pattern fill image) | — | — |
| Q13a | QML `outputShape` :3153-3164 → `outputBakedShape` :2896-2958 → `compositeLayerEffects` :2786 | The shape layer raster with every effect composited into one Image: stroke effects (`QPsdStrokeRasterizer`), pattern overlay, Normal color overlay (:2918-2936), satin, inner glow, gradient overlay and fill opacity | `hasStrokeEffect(shape)` (any enabled stroke effect, **including solid**), or a pattern overlay on a vector shape (`shape->patternFill()` with a path) | qtquick_effects, qtquick_effects_guard, qtquick_transparency_shapes, qtquick_guard_shape_layer | remove: emit the native shape | `stroke effect` / `gradient stroke effect` / `pattern stroke effect`, `pattern overlay effect`, plus any of `satin effect`, `inner glow effect`, `gradient overlay effect`, `color overlay effect` the shape has | qml-effects |
| Q13b | Same path, triggered by `hasPatternStroke(shape)` (commit d06ddacc) | Same: the whole shape raster | Vector stroke whose content is a pattern | qtquick_stroke_pattern | remove: emit the shape with its fill and leave out the stroke paint | `pattern stroke` | qml-fills |
| Q13c | Same path, triggered by `hasPatternPathFill(shape)`; the pattern is painted inside the path by `renderPatternPathFill` :2850 | Pattern fill clipped to a vector path, together with the rest of the shape | Shape with a path and a pattern fill | qtquick_shape_pattern | remove (D-2): emit the native shape; draw the pattern as a pattern tile image clipped to the path if the target can, otherwise leave it out | `pattern fill` (only when left out) | qml-fills |
| Q14 | QML `outputBrushStroke` :3099-3128 | The stroke outline painted with its brush into `<name>_stroke.png` | Gradient vector stroke whose brush has no Qt Quick gradient, i.e. a diamond texture stroke (linear, radial and conical strokes stay native ShapePaths) | qtquick_stroke_gradient | remove | `diamond gradient stroke` | qml-fills |
| Q15 | QML `outputImage` :4386 → `saveLayerImage(image)` | Image layer pixels, plus B1/B2 (satin, inner glow, gradient overlay) and B3 | Every image layer | effects_raster, qtquick_effects_guard, qtquick_transparency_shapes | image: kept. B1/B2 part: remove, see B1/B2 | `satin effect`, `inner glow effect`, `gradient overlay effect` | other (shared, B1/B2) |
| Q16 | QML `outputImage` :4390-4444 | Color overlay (SoFi, any blend mode) painted into the layer PNG in place (`img.save(path)`). `outputBase` :491-497 then skips the native colorization for image layers | Image layer with a color overlay | qtquick_effects | remove: native MultiEffect colorization in GPU modes (already used for non-image layers); omit in NoGPU | `color overlay effect` | qml-effects |
| Q17 | QML `outputImage` :4447-4462 | Inner shadow painted into `<name>_inner_shadow.png` | Inner shadow present and `!imageScaling` | qtquick_inner_effects, qtquick_effects_guard | remove | `inner shadow effect` | qml-effects |
| Q18 | QML `outputImage` :4464-4488 | Gradient and pattern stroke effects composited into the image, which grows by the stroke | Enabled stroke effect with a non-solid fill type and `!imageScaling` (a solid stroke stays a native border) | qtquick_effects, qtquick_effects_guard | remove | `gradient stroke effect` / `pattern stroke effect` | qml-effects |
| Q19 | QML `outputImage` :4490-4517 | Normal-mode outer glow painted under the layer pixels into `<name>_outer_glow.png` | Outer glow with Normal blend, `!imageScaling` | qtquick_inner_effects | remove | `outer glow effect` | qml-effects |
| Q20 | QML `outputImage` :4518-4541 (+ `m_pendingGlows`, `traverseTree` :4759, :4891) | Non-Normal outer glow rendered as its own PNG and emitted with `blendMode` | Outer glow not Normal and mode ≠ NoGPU. In NoGPU it is dropped **silently** | qtquick_inner_effects | remove; also report the NoGPU drop | `outer glow effect` | qml-effects |
| Q21 | QML `outputImage` :4544-4562, `isDissolveBaked` :91-95, `traverseTree` :4870 | Dissolve dither baked into `<name>_dissolve.png`; the layer is then emitted Normal at full opacity | Image layer with blend mode Dissolve | qtquick_dissolve | remove: keep the image with its normal opacity | `blend mode Dissolve` | qml-effects |
| Q22 | QML `traverseTree`, Native Button :4962-4966 | `saveLayerImage(i)` of the image **or shape** layer named by `imageSource`, used as `icon.source` | Layer hint Native + Button/Button_Highlighted with `imageSource` | regression goldens only | kept (export hint: a person marked the layer as the button image). B1/B2 inside it stay (D-1) | — | — |

## 3. Slint (`src/plugins/psdexporter/slint/slint.cpp`)

Bake capabilities `slintBakeCapabilities()` (:46):
- layer masks and vector masks: yes
- effects: all except satin and inner glow
- blend modes: Normal only
- adjustments and clipping: no

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| S1 | `traverseTree` Embed :226-235 → `outputBaked` :1230-1250 (B5) | The layer's region of the merged composite as `<name>_baked.png`; a baked folder replaces its subtree | `QPsdLayerBake::decide(slintBakeCapabilities()).bake`: non-Normal layer or group blend, adjustment layer, clipping, satin or inner glow | slint_bake, similarity, render | remove | `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`, `clipping mask`, `satin effect`, `inner glow effect` | slint |
| S2 | `traverseTree` adjustment fallback :285-296 | `saveLayerImage(item)` of the adjustment layer's own raster as an `Image` | Adjustment layer when S1 produced no bake (no canvas-size merged image, or empty coverage) | slint_bake (indirectly) | remove: emit nothing for the adjustment and report it | `adjustment layer <Kind>` | slint |
| S3 | `outputText` :605-613 → `outputBaked` with `caps.effects = NoEffect` | Text plus its effects cut from the merged composite | (`isWarped()` or `slintCannotExpressText`: rotation/skew/non-uniform scale, faux bold/italic, small caps, glyph scale, baseline shift, list items, emoji) **and** the text has any layer effect | slint_text_effects | remove: emit `Text` | trigger attribute(s) (`text warp`, `text transform`, `faux bold`, `faux italic`, `small caps`, `glyph scale`, `baseline shift`, `list marker`, `color emoji glyphs`) + `<effect> effect` | slint |
| S4 | `outputText` :615-623 | `saveLayerImage(text)`, the text raster as an `Image` (the `@tr` hint is lost) | Same trigger as S3, text without effects | slint_text, slint_list_text, slint_caps | remove: emit `Text`, leave out the unsupported run attribute | as S3 | slint |
| S5 | `outputShape` :800-830 (texture branch) | `shape->brush()` painted into a new QImage and saved | No gradient fill, brush `Qt::TexturePattern` (only the Diamond gradient makes one) and no layer mask | slint_native (gradientDiamond) | remove | `diamond gradient fill` | slint |
| S6 | `outputShape` :832 | `saveLayerImage(shape)`: the shape raster, fill and stroke | Unsupported gradient type, or a layer mask on the shape, or a pen painted with a gradient/texture; and the raster is not null | slint_native (multipleMasks), slint_stroke_gradient | remove | `<kind> gradient fill`, `layer mask`, `gradient stroke` / `pattern stroke` | slint |
| S7 | `outputShape` filled-rect path :1103-1116 | `saveLayerImage(shape)` (comment: "pattern fill — fall back to image") | Rectangle with no gradient and `NoBrush`. That is either a pattern fill (`vscgPatternId` set, see `qpsdshapelayeritem.cpp:666-678`) or no fill at all | none specific | remove (D-2). Pattern fill: emit the rectangle with a pattern tile image if Slint can show it, otherwise leave the fill out. No fill: emit the empty rectangle | `pattern fill` (only when left out) | slint |
| S8 | `outputImage` :1135-1161 | Normal color overlay painted into the saved image PNG (`img.save` :1160) | Image layer with a Normal color overlay | none Slint-specific | remove; the image itself is kept | `color overlay effect` | slint |
| S9 | `outputSoftVectorMask` :1325-1449 (save :1432), used from :278/:282 | The shape fill, or the image layer's pixels, multiplied by a blurred/density mask into a new PNG | Vector mask with density < 255 or feather > 0, no effects, border or layer mask. For a shape: no pen and a fill brush/gradient | slint_vector_mask | remove: keep the hard native clip/shape | `vector mask feather`, `vector mask density` | slint |
| S10 | `exportTo` :128-141 | `merged.png` | `window.children.isEmpty()` | slint_bake | kept (merged image of a PSD with no layers), with the same caveat as Q2 | — | — |
| S11 | `outputImage` :1131 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens (`embed_link_images`) | kept; B1/B2 part: see B1/B2 | — | other (shared) |
| S12 | `traverseTree` Native Button :388-416 | `saveLayerImage(i)` of an Image/Shape `imageSource` layer | Native Button with `imageSource` | — | kept (export hint) | — | — |

## 4. LVGL (`src/plugins/psdexporter/lvgl/lvgl.cpp`)

Bake capabilities `lvglBakeCapabilities()` (:43):
- blend modes: Multiply, LinearDodge, Subtract, Difference
- layer masks: yes
- effects: color overlay and gradient overlay only. They count as "native"
  only because L3 and B2 bake them.
- adjustments, clipping, group blends, and vector masks on non-shape layers: no

Text capabilities `lvglTextBakeCapabilities()` (:951) add satin and inner glow.

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| L1 | `outputBaked` :972-1000 (B5), called from `traverseTree` Embed :348 **and** Native/Component :433 | `<name>_baked.png` cut from the merged composite; a baked folder replaces its subtree | `decide(...).bake && result.exact` (when not exact, it warns and goes native). Triggers: other blend modes, group blend, adjustment, clipping, vector mask on a non-shape layer, and drop/inner shadow, outer/inner glow, bevel, satin, pattern overlay or stroke effects (for text, every effect except color/gradient overlay, satin and inner glow) | lvgl_bake, lvgl_bake_caps, lvgl_depth16, lvgl_text_effect, bake | remove | `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`, `clipping mask`, `vector mask`, `<effect> effect` | lvgl-bake |
| L2 | `outputText` :730-743 | `saveLayerImage(text)`, the text raster as `lv_image` | (`isWarped` or `lvglCannotExpressText`: any effect or drop shadow, anti-aliasing None/Strong, non-Montserrat font, unsupported size, underline/strikethrough, tracking, mixed run size/colour, bold/italic/faux, small caps, glyph scale, baseline shift, emoji, size above the largest Montserrat) and the raster is not null | lvgl_text, lvgl_text_raster, lvgl_text_decor, lvgl_text_effect, lvgl_canvas, lvgl_canvas_font, lvgl_caps; regression goldens `simple/{single_text,text_param,dot_text,newline,text_and_rect_group,nested_layes,text_canvas_300dpi}.expects/LVGL/images/*.png` | remove: emit `lv_label` | `text warp`, `font family <F>`, `font size <n>`, `underline`, `strikethrough`, `tracking`, `mixed run styles`, `faux bold`/`faux italic`, `small caps`, `glyph scale`, `baseline shift`, `color emoji glyphs`, `anti-aliasing <mode>`, `<effect> effect` | lvgl-bake |
| L3 | `bakeColorOverlay` :1037-1065 (`img.save` :1064), called from `outputImage` :1022 and from the text image :734 | Normal color overlay painted into the saved PNG | Layer with a Normal color overlay | lvgl_bake, lvgl_bake_caps | remove (for text it disappears with L2; for image layers the overlay is left out). Drop `ColorOverlay` from the caps | `color overlay effect` | lvgl-bake |
| L4 | `matchTextGamma` :1084-1161 (`img.save` :1160), uses `QPsdLayerBake::bake` :1101 | The alpha of the text raster rewritten to match the merged composite | Text as image, no effects, opacity 1, Normal blend, exact bake, no image scaling | lvgl_text_raster, lvgl_canvas, lvgl_canvas_font | remove (goes with L2) | — (no separate attribute) | lvgl-bake |
| L5a | `outputShape` :855 → `outputShapeImage` :926 (`saveLayerImage(shape)`) | The shape raster | Layer mask on the shape | lvgl_native | remove | `layer mask` | lvgl-paths |
| L5b | `outputShape` :860 → same | Same | Pen painted with a gradient or texture (commit 9bb2d09b) | lvgl_stroke_gradient | remove: keep the shape, leave out the stroke paint | `gradient stroke` / `pattern stroke` | lvgl-paths |
| L5c | `outputShape` :868 → same | Same | Brush that is neither solid nor a gradient (Diamond texture, hatch) | lvgl_diamond | remove | `diamond gradient fill` / `fill` | lvgl-paths |
| L5d | `outputShape` :884 (PathInfo::None) → same | Same | No gradient and `NoBrush`: either a pattern fill (`vscgPatternId`) or no fill | none specific | remove (D-2). Pattern fill: native `lv_obj` with a pattern tile image if LVGL can show it, otherwise leave the fill out. No fill: emit the empty `lv_obj` | `pattern fill` (only when left out) | lvgl-paths |
| L5e | `outputShape` :892 → same | Same | Non-square ellipse (rounded rect with radius ≥ half the smaller side) | lvgl_shapes (ellipsesUseRaster) | remove: emit `lv_obj` with the nearest radius | `ellipse geometry` | lvgl-paths |
| L5f | `outputShape` :919 (PathInfo::Path / default) → same | Same | Any custom vector path | regression goldens `simple/path_with_border`, `simple/path_without_border` `.expects/LVGL/images` | remove: emit the bounding `lv_obj` (or a native path widget if one exists) | `path geometry` | lvgl-paths |
| L6 | `outputSoftVectorMask` :526-652 (save :637), from Embed :364/:368 and Native/Component :443/:447 | Shape fill or image pixels multiplied by a feathered/density mask (commit 20f3a0e3) | Vector mask with density < 255 or feather > 0 (plus the conditions in the code, as in S9) | lvgl_vector_mask, lvgl_native (masksAreBaked) | remove | `vector mask feather`, `vector mask density` | lvgl-paths |
| L7 | `exportTo` :180-195 | `merged.png` | `view.children.isEmpty()` | lvgl_bake, lvgl_bake_caps, lvgl_depth16 | kept (merged image of a PSD with no layers), with the same caveat as Q2 | — | — |
| L8 | `exportTo` :197-215 (`img.save` :213) | Already-exported 16-bit PNGs re-saved as 8-bit | Every PNG with 16-bit depth | lvgl_png_depth, lvgl_depth16 | kept: format conversion, not a fallback | — | — |
| L9 | `outputImage` :1018 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens | kept; B1/B2 part: see B1/B2. Drop `GradientOverlay` from the caps when B2 goes | — | other (shared) |

`wrapBorder` (:1165) is a native `lv_obj`, not an image.

## 5. Flutter (`src/plugins/psdexporter/flutter/flutter.cpp`)

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| F1 | `outputGrain` :734-786 (B5, all capabilities), called from `traverseTree` :2066 | A Grain adjustment layer (`grnA`) cut from the merged composite as `<name>_baked.png` in a `Positioned` `Image.asset` | Visible Grain layer, canvas-size merged image, exact bake. Otherwise it is already left out with a warning | flutter_grain, flutter_guard_adjust_blend, similarity | remove | `adjustment layer Grain` | flutter |
| F2 | `outputText` :1023-1034 | `saveLayerImage(text)`, the text raster as `Image.asset` | `text->isWarped()` | flutter_text_guard, flutter_guard_misc | remove: emit `Text` | `text warp` | flutter |
| F3 | `outputShapeMasks` :1367-1400 | `saveLayerImage(shape)`: the whole shape (fill and stroke) as an image | Shape with a raster layer mask and a raster | flutter_shape_masks | remove | `layer mask` | flutter |
| F4 | `outputShape` :1479-1501 | `saveLayerImage(shape)`: the shape drawn as its layer raster | The shape has a raster and one of: (a) pattern fill (`vscgPatternId`); (b) no brush at all (stroke-only shape); (c) brush style not solid/linear/radial/conical; (d) a pattern stroke or pattern overlay (even when the fill is expressible) | flutter_fills, flutter_guard_fills, flutter_pattern, flutter_diamond | (a) remove (D-2): native shape with the pattern tile image (as F6 does), or leave the fill out; (b) remove: draw the stroke natively, no attribute needed; (c) remove; (d) remove | (a) `pattern fill`; (c) `<kind> gradient fill`; (d) `pattern stroke` / `pattern overlay effect` | flutter |
| F5 | `outputShape` :1502-1521 | The brush painted into a QImage of the shape rect, `imageStore.save(<name>.png)` | Brush `Qt::TexturePattern` (Diamond gradient) and the shape has no raster | flutter_diamond, flutter_fills, flutter_guard_fills | remove | `diamond gradient fill` | flutter |
| F6 | `outputPatternOverlay` :1752-1827 | The pattern overlay's pattern tiled over the layer rect (scale, angle, phase) as `<name>_pattern.png`, composited at run time with `PsdNativeBlend`, the effect's opacity and its blend | Layer with a pattern overlay that reaches this path (not F4(d)) | flutter_pattern | kept (pattern image; the pattern is the only content, and blending happens at run time) | — | — |
| F7 | `traverseTree` adjustment branch :2059-2112, `psd_adjustment.dart`, `psd_adjustment.frag` | `<name>_lut.png` (:2091) and `<name>_weight.png` (:2098). The adjustment wraps the previously emitted **native** siblings in `PsdAdjustment(child: Stack(...))` | Visible adjustment layer with shader params | flutter_guard_adjust_blend, similarity | **kept: run-time process**. `psd_adjustment.dart` captures the children while the app runs (`_PsdSamplerLayer`, `toImageSync` :249) and runs `psd_adjustment.frag` on them. Nothing from Photoshop's composite is baked at export time. The LUT and weight PNGs are the allowed adjustment-shader inputs | — | — |
| F8 | `traverseTree` `shaderMode >= 0` :2215-2236 (`psd_blend.frag`, including Dissolve, mode 25) | No image; native siblings blended at run time | Non-native blend modes | flutter_blend, flutter_dissolve, flutter_overlay_blend | kept (run-time blending, not a bake). Listed so later items do not mistake it for one | — | — |
| F9 | `outputImage` :1642-1698 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens, effects_raster | kept; B1/B2 part: see B1/B2. `outputRasterEffects` :1829-2015 (color overlay, drop shadow; comment near :110) is native `ColorFiltered`/`ImageFiltered`, not an image | — | other (shared) |
| F10 | `traverseTree` Native Button :2309-2329 | `saveLayerImage(i)` of an Image/Shape `imageSource` layer as the button's `Image.asset` | Native Button with `imageSource` | none | kept (export hint) | — | — |
| F11 | `exportTo` :2540-2553 | `merged.png` | `container.children.isEmpty()` | similarity, flutter_empty_assets | kept (merged image of a PSD with no layers), with the same caveat as Q2 | — | — |

## 6. React Native (`src/plugins/psdexporter/reactnative/reactnative.cpp`)

Bake capabilities `reactNativeBakeCapabilities()` (:34-43): layer masks and
vector masks only.

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| R1 | `needsRasterFallback` :637-659, `outputRasterFallback` :668-699, used in `traverseTree` :723 (B5) | The layer's region of the merged composite as `<name>_baked.png` in `<Image resizeMode='stretch'>`; a baked folder replaces its subtree | `decide().bake`: a layer blend other than Normal/PassThrough, a group blend, an adjustment layer, clipping, or any enabled layer effect | reactnative_fallback (adjustment/*, blend_mode/screen\|color, group/blend_multiply\|passthrough, mask/clipping_chain, effect/color_overlay\|multiple_effects, text/with_effect: they assert a `*_baked.png`), reactnative_text, bake, similarity | remove | `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`, `clipping mask`, `<effect> effect` | reactnative |
| R2 | Same path, text branch :642-658 via `reactNativeCannotExpressText` :174-207 | The whole text layer baked from the composite | Visible, non-Merged text that is warped, vertical, transformed, faux bold/italic, glyph-scaled, mixed baseline shift, a list item or has emoji | reactnative_text (bold, italic, vertical, emoji, vertical_scale, text_warp/*) | remove: emit `<Text>` | `text warp`, `vertical text`, `text transform`, `faux bold`, `faux italic`, `glyph scale`, `baseline shift`, `list marker`, `color emoji glyphs` | reactnative |
| R3 | `outputImage` :608-631 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens | kept; B1/B2 part: see B1/B2 | — | other (shared) |
| R4 | `traverseTree` Native Button :796-824 | Image sources go through `outputImage` (R3); shape sources are emitted natively | Native Button with `imageSource` | — | kept (export hint) | — | — |
| R5 | `exportTo` :1177-1190 | `merged.png` | `root.children.isEmpty()` | reactnative_fallback (`document/flattened`) | kept (merged image of a PSD with no layers), with the same caveat as Q2 | — | — |

## 7. SwiftUI, Figma, Images, JSON, tmpl

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| W1 | `swiftui.cpp` `outputImage` :1006-1076 (`saveImageAsset` :445) | Image layer pixels (linked or raw), with fill opacity (when effects exist) | Every image layer | regression goldens `simple/*.expects/SwiftUI`, swiftui_kept, swiftui_policy | kept (image layer) | — | — |
| W2 | `swiftui.cpp` `outputImage` :1016-1018 (`applyGradient` is no longer called) | Was: gradient overlay painted into the image asset. Now the asset holds the plain layer pixels; `reportOmissions` skips the overlay on image layers (:1129-1132), so :1018 is the only report | Image layer with a gradient overlay (`hasGradientOverlay()`) | swiftui_policy | done: reported | `gradient overlay effect` | swiftui-gradient |
| W3 | `swiftui.cpp` `outputText` / `outputShape` | Nothing: text and shapes are native views. No image fallback | — | swiftui_kept | not a fallback | — | — |
| WB | `swiftui.cpp` `traverseTree` Native Button :1307-1352 | The button's `textSource` as `Text` (`outputText`), `imageSource` as an `Image` asset (`outputImage`, W1) or a native shape (`outputShape`), in one `ZStack` label; no `saveLayerImage` | Native Button with a source | swiftui_export_hint | kept (export hint) | — | swiftui-button |
| W4 | `swiftui.cpp` `outputGradient` :770 (default case) | Gradient fill of a QGradient type with no SwiftUI form: no `.fill` | Shape with such a gradient | swiftui_unsupported | reported | `gradient fill` | swiftui-audit |
| W5 | `swiftui.cpp` `outputShapeFill` :841 | Diamond gradient fill (qtpsd gives a radial approximation) | Shape with a Dmnd gradient fill | swiftui_unsupported | reported | `diamond gradient fill` | swiftui-audit |
| W6 | `swiftui.cpp` `outputShapeFill` :849, :856 | Gradient drawn as a texture, or a noise gradient (no colour stops): no fill | Shape with such a fill | swiftui_unsupported | reported | `<kind> gradient fill` (`gradient fill` when the kind is unknown) | swiftui-audit |
| W7 | `swiftui.cpp` `outputShapeFill` :854 | Pattern fill: no fill | Shape with a vscg pattern fill | swiftui_unsupported | reported | `pattern fill` | swiftui-audit |
| W8 | `swiftui.cpp` `outputShapeStroke` :871, :875, :880 | Pattern, gradient and diamond gradient stroke: no stroke | Shape with such a stroke | swiftui_unsupported | reported | `pattern stroke`, `gradient stroke`, `diamond gradient stroke` | swiftui-audit |
| W9 | `swiftui.cpp` `outputShapeStroke` :886 | Dashed stroke drawn solid | Shape with a non-solid pen | swiftui_unsupported | reported | `stroke dash` | swiftui-audit |
| W10 | `swiftui.cpp` `outputShapeStroke` :889, :891, :895, :897 | Round and square caps (paths only) and round and bevel joins (not rounded rectangles) drawn as butt/miter | Shape stroke with such a cap or join | swiftui_unsupported | reported | `stroke cap Round`, `stroke cap Square`, `stroke join Round`, `stroke join Bevel` | swiftui-audit |
| W11 | `swiftui.cpp` `outputShapeStroke` :906, :908, :919 | Inside or outside stroke alignment drawn centred (a path has no inset form; outside has no SwiftUI form) | Shape stroke with such an alignment | swiftui_unsupported | reported | `stroke alignment Inside`, `stroke alignment Outside` | swiftui-audit |
| W12 | `swiftui.cpp` `reportOmissions` :1094 | Adjustment layer: no view | Adjustment layer | swiftui_unsupported | reported | `adjustment layer <Kind>` | swiftui-audit |
| W13 | `swiftui.cpp` `reportOmissions` :1101 | Group blend mode: a SwiftUI Group hands its modifiers to each child, so every non-pass-through group blend is left out | Group with a blend other than Normal/Pass Through | swiftui_unsupported | reported | `group blend mode <Name>` | swiftui-audit |
| W14 | `swiftui.cpp` `reportOmissions` :1105 (mapping `swiftUIBlendMode` :240) | Blend modes with no SwiftUI `BlendMode`: Dissolve, Darker Color, Lighter Color, Vivid Light, Linear Light, Pin Light, Hard Mix, Subtract, Divide | Layer with such a blend | swiftui_unsupported | reported | `blend mode <Name>` | swiftui-audit |
| W15 | `swiftui.cpp` `reportOmissions` :1111 | Clipping mask: the layer is drawn unclipped | Clipped layer with a base layer below in the same group | swiftui_unsupported | reported | `clipping mask` | swiftui-audit |
| W16 | `swiftui.cpp` `reportOmissions` :1115 | Raster layer mask not applied | Layer with a layer mask | swiftui_unsupported | reported | `layer mask` | swiftui-audit |
| W17 | `swiftui.cpp` `reportOmissions` :1119, :1121, :1123 | Vector mask feather and density of a shape; the vector mask of a non-shape layer | Layer with such a vector mask | swiftui_unsupported | reported | `vector mask feather`, `vector mask density`, `vector mask` | swiftui-audit |
| W18 | `swiftui.cpp` `reportOmissions` :1150-1157 | Stroke effects other than the one solid stroke `outputImage` draws as a border | Layer with more or other stroke effects | swiftui_unsupported | reported | `gradient stroke effect`, `pattern stroke effect`, `stroke effect` | swiftui-audit |
| W19 | `swiftui.cpp` `reportOmissions` :1162 (names :52-61) | Drop shadow, inner shadow, outer glow, inner glow, bevel and emboss, satin, color overlay, pattern overlay; gradient overlay of a shape that does not draw it as the fill (never on images: W2) | Layer with such an effect | swiftui_unsupported | reported | `<effect> effect` | swiftui-audit |
| W20 | `swiftui.cpp` `reportOmissions` :1165 | Layer blur | Layer with a blur | swiftui_unsupported | reported | `layer blur` | swiftui-audit |
| W21 | `swiftui.cpp` `reportOmissions` :1171 | Fill opacity of a shape or text with effects (the view uses the layer opacity only) | Shape or text with effects and fill opacity < 1 | swiftui_unsupported | reported | `fill opacity` | swiftui-audit |
| W22 | `swiftui.cpp` `reportTextOmissions` :1182-1199 | Text warp, text on path, vertical text, text transform (and rotation), anti-aliasing None and Strong | Text with such a feature | swiftui_unsupported | reported | `text warp`, `text on path`, `vertical text`, `text transform`, `text transform rotation`, `anti-aliasing None`, `anti-aliasing Strong` | swiftui-audit |
| W23 | `swiftui.cpp` `reportTextOmissions` :1208-1220 | Glyph scale, baseline shift, leading, list marker; justification and alignment of multi-run text | Text with such a run attribute | swiftui_unsupported | reported | `glyph scale`, `baseline shift`, `leading`, `list marker`, `text justification`, `text alignment` | swiftui-audit |
| G1 | `figma.cpp` `buildNode` :1010-1020 → `imageToBase64` :598 | Image layer pixels (linked image if available) embedded as base64 PNG | Every image layer | regression goldens `*.expects/figma`, figma_export_kept | kept (image layer / linked image) | — | — |
| G2 | `figma.cpp` `reportOmissions` :1048 | Adjustment layer: no node | Adjustment layer | figma_export_report | reported | `adjustment layer <Kind>` (`adjustment layer` when unknown) | figma-audit |
| G3 | `figma.cpp` `reportOmissions` :1053 | Layer of any other type: no node | Layer that is not text, shape, image, folder or adjustment | figma_export_report | reported | `layer` | figma-audit |
| G4 | `figma.cpp` `reportOmissions` :1060 (mapping `figmaBlendMode` :113) | Blend modes Figma has no `blendMode` for: Dissolve, Darker Color, Lighter Color, Vivid Light, Linear Light, Pin Light, Hard Mix, Subtract, Divide | Layer or group with such a blend | figma_export_report | reported | `blend mode <Name>`, `group blend mode <Name>` | figma-audit |
| G5 | `figma.cpp` `reportOmissions` :1070 | Clipping mask: the layer is drawn unclipped | Clipped layer with a base layer | figma_export_report | reported | `clipping mask` | figma-audit |
| G6 | `figma.cpp` `reportOmissions` :1075 | Raster layer mask not applied (also not to the embedded image) | Layer with a layer mask | figma_export_report | reported | `layer mask` | figma-audit |
| G7 | `figma.cpp` `reportOmissions` :1081 | Vector mask of a non-shape layer (a group's rectangle mask is a clipping FRAME and is not reported) | Layer with such a vector mask | figma_export_report | reported | `vector mask` | figma-audit |
| G8 | `figma.cpp` `reportOmissions` :1095, :1097 | Drop or inner shadow that cannot be parsed; shadows beyond the first | Layer with such shadows | figma_export_report | reported | `drop shadow effect`, `inner shadow effect`, `multiple drop shadow effects`, `multiple inner shadow effects` | figma-audit |
| G9 | `figma.cpp` `reportOmissions` :1102 | Outer glow, inner glow, bevel and emboss, satin, color overlay, pattern overlay, stroke effect; gradient overlay except on a shape (where it is the fill) | Layer with such an effect | figma_export_report | reported | `<effect> effect` | figma-audit |
| G10 | `figma.cpp` `reportOmissions` :1110 | Fill opacity of a text or image layer with effects | Text or image with effects and fill opacity < 1 | figma_export_report | reported | `fill opacity` | figma-audit |
| G11 | `figma.cpp` `figmaTextOmissions` :331-370, reported at :1114 | Text warp, vertical text, text on path, text transform, faux bold/italic, glyph scale, baseline shift, all caps, small caps, list marker | Text with such a feature | figma_export_report | reported | `text warp`, `vertical text`, `text on path`, `text transform`, `faux bold`, `faux italic`, `glyph scale`, `baseline shift`, `all caps`, `small caps`, `list marker` | figma-audit |
| G12 | `figma.cpp` `buildShapeNode` :752 | Diamond gradient overlay effect (a radial approximation would draw a circle); the layer's own fill is kept | Shape with a Dmnd gradient overlay | figma_export_report | reported | `diamond gradient overlay effect` | figma-audit |
| G13 | `figma.cpp` `buildShapeNode` :760, :774 | Diamond gradient fill (as QGradient or texture): empty fills | Shape with a diamond gradient fill | figma_export_report | reported | `diamond gradient fill` | figma-audit |
| G14 | `figma.cpp` `buildShapeNode` :767, :783 | Gradient of an unknown type, or a noise gradient: empty fills | Shape with such a gradient | figma_export_report | reported | `gradient fill`, `noise gradient fill` | figma-audit |
| G15 | `figma.cpp` `buildShapeNode` :774, :781 | Pattern fill: empty fills | Shape with a pattern fill | figma_export_report | reported | `pattern fill` | figma-audit |
| G16 | `figma.cpp` `buildShapeNode` :791, :793 | Pattern or gradient stroke: no stroke paint | Shape with such a stroke | figma_export_report | reported | `pattern stroke`, `gradient stroke` | figma-audit |
| G17 | `figma.cpp` `buildShapeNode` :804 | Dash offset (Figma has no offset) | Shape stroke with a dash offset | figma_export_report | reported | `dash offset` | figma-audit |
| I1 | `images.cpp` `exportTo` :29-105 | Image layers written as files (raw linked data, linked image or raster). Text and shapes are not written | Every image layer | regression goldens `*.expects/images`, images_kept | kept: image layers and linked images are this exporter's purpose | — | — |
| I2 | `images.cpp` `exportTo` :49-51 (`applyGradient` is no longer called) | Was: gradient overlay (and `gradient()`) painted into the written image, and the raw linked file replaced by a PNG. Now the raw linked data or the plain image is written (D-3) | Image layer with a gradient overlay or `gradient()` | images_policy | done: reported | `gradient overlay effect` | images-gradient |
| W2 | `swiftui.cpp` `outputImage` :613, :626 (`applyGradient`) | Gradient overlay painted into the image asset | Image layer with a gradient overlay | none | removed: `applyGradient` call dropped, the asset is the plain image; reported through the effect list | `gradient overlay effect` | swiftui-images |
| I2 | `images.cpp` :56, :65, :70-77, :88 (`applyGradient`) | Gradient overlay (and `gradient()`) painted into the written image. When the layer has `gradient()`, the raw linked file is replaced by a PNG | Image layer with a gradient overlay or `gradient()` | none | removed: writes the raw image or raw linked data; reported with reportUnsupported | `gradient overlay effect` / `gradient fill` | swiftui-images |
| J1 | `json.cpp` | No images | — | regression goldens `*.expects/json` | not a fallback | — | — |
| T1 | `tmpl/tmpl.cpp` | Writes image layers. It is a template that `src/plugins/psdexporter/CMakeLists.txt` does not build | — | — | not built; no change | — | — |

---

## Export hint: how a person marks a layer for image export

The hint types are `Embed`, `Merged`, `Component`, `Native` and `Skip`
(`src/psdexporter/qpsdexportertreeitemmodel.h:34-40`). **There is no
"export as image" type.** The only way a person makes the exporter emit a layer
as an image is this:
1. Set a **Native Button** (`baseElement` Button or Button_Highlighted) on a
   layer.
2. Choose its **`imageSource`**: an image or shape layer among the siblings,
   nieces or nephews, or the button's own children/grandchildren. The source
   can also be a `textSource`.

The app UI is `src/apps/psdexporter/psdwidget.cpp:876-923`. It sets the source
layer's own hint to `Merged`. The `imageSource` combo offers only Image and
Shape layers (:998-1004).

Shared resolution: `QPsdExporterPlugin::Private::generateIndexMap`
(`src/psdexporter/qpsdexporterplugin.cpp:94-124`) fills `indexMergeMap`
(button → source) and `mergedSourceIndices`. `isMergedSource()` (:251) lets
exporters skip the source at its own position. `adjustRectForMerge()`
(:477-488) re-bases a Merged layer's position. `QPsdLayerBake::decide`
never bakes a Merged-hint layer (`qpsdlayerbake.cpp:666`) and skips Skip-hinted
or hidden layers (:361).

| Exporter | Source skipped at its own position | Button emits the image | Merged/Skip emit nothing | Notes |
|---|---|---|---|---|
| QML base (QtQuick, Qt for MCUs) | `traverseTree` :4647 | :4933-4970: text → `text`; Image/Shape → `saveLayerImage(i)` → `icon.source` (Q22) | :5090-5092 | Position: `artboardChildOffset` :298, `outputBase` :336 |
| Slint | `traverseTree` :214 | :388-416 `saveLayerImage(i)` for Image/Shape (S12) | :554-556 | Only Embed bakes (S1); Native/Component never call `outputBaked` |
| LVGL | `traverseTree` :337 | **not implemented**: no `indexMergeMap` use in `lvgl.cpp`. The source is skipped and never emitted (an existing silent drop, not a fallback) | :463-465 | Native/Component share the Embed-like branch :428-462, which **does** call `outputBaked` (L1) and `outputSoftVectorMask` (L6) |
| Flutter | `traverseTree` :2029 | :2309-2329 `saveLayerImage(i)` for Image/Shape (F10) | :2471-2473 | Merged position: :566, :635 |
| React Native | `traverseTree` :713 | :796-824: Image via `outputImage`, Shape natively (R4) | :891-893 | Merged position: :425. `needsRasterFallback` skips Merged text :645 |
| SwiftUI | `traverseTree` :1236 | :1307-1352 (WB): text → `Text` (`outputText`), Image → `Image` asset (`outputImage`), Shape → native shape (`outputShape`), as one `ZStack` label child of the `Button` (`traverseElement` :1437-1447), positions made relative to the button | :1406-1408 | Frame and `.position` of the button from its own rect :1309-1316. A source skipped by :1236 is not passed to `reportOmissions`, so omissions of the source layer are not reported |
| Figma | — (no merge handling) | — | Skip only: `buildNode` :996 (and :183) | Merged layers are exported in place |
| JSON | — | — | Skip only: :93 | |
| Images | — | — | none (writes every image layer) | |

**No unit test covers the export-hint image path in any exporter.** No test
under `tests/auto/psdexporter/` sets a hint with `imageSource`; the
regression goldens use no hints either. `policy-tests` should add one.

**Rule for later items:** the `saveLayerImage` calls in Q22, S12 and F10, and
`outputImage` in R4, are the export-hint path and **must stay**. When B1/B2
are removed from `saveLayerImage`, keep the effects on this path (D-1),
for example with a parameter or a separate function for the hint path.

---

## Decisions taken without an owner answer

Three places could not be settled from the code. The owner was asked
(2026-12-23). No answer arrived in time, so each was decided by judgement
against the policy. The owner may override any of them; the entries name the
affected places.

- **D-1. Effects on images exported by hint: keep them.** A layer a person
  marks as a button image (Q22, S12, F10, R4) goes through `saveLayerImage`,
  which bakes satin, inner glow and gradient overlay into it (B1/B2).
  - Decision: on this path the image keeps those effects. B1/B2 are removed
    everywhere else.
  - Why: the policy keeps "layers a person marked for image export"; the
    person asked for the layer as an image, and Photoshop's look of that
    layer includes its effects.
- **D-2. Pattern-filled shapes drawn from their layer raster: remove.** Q13c,
  S7, L5d and F4(a) emit the whole Photoshop raster of a pattern-filled shape
  (fill, geometry and stroke) as one image.
  - Decision: keep the native shape. Where the target can show an image
    inside the shape, use only the pattern tile image (the allowed "pattern
    fill image", as Q5, Q12 and F6 already do). Otherwise leave the fill out
    and report `pattern fill`.
  - Why: the allowed exception is the pattern image, not the shape's geometry
    and stroke baked together with it.
- **D-3. Gradient overlay in the Images exporter: remove.** The Images
  exporter applies the layer's gradient overlay to the image it writes and,
  when the layer has `gradient()`, replaces the raw linked file with a PNG
  (I2).
  - Decision: write the raw image or raw linked data and report
    `gradient overlay effect`.
  - Why: the policy names effects explicitly, the exporter's purpose is the
    image layers themselves, and this matches B2 and W2.

The Flutter run-time adjustment shader (F7) is **not** a question: the code
shows that it processes the native layers below while the app runs.

## Silent omissions found while reading (not rasterization)

The reporting items should report these as well. They are not fallbacks and
need no removal:
- Qt for MCUs: `applyAdjustmentLayer` drops every adjustment layer silently
  (`qtformcu.cpp:343`). `applyBlendModes` strips `blendMode` silently (:337).
- QML base:
  - an unknown adjustment key is dropped silently (:1500)
  - in NoGPU, every effect handled in `outputBase` :491 is dropped silently
    (drop shadow, color overlay on non-image layers, …)
  - a non-Normal outer glow is dropped silently in NoGPU (Q20)
  - a diamond fill on a custom path (PathInfo::Path, :4258+) gets no fill
  - a clipped layer without an image (e.g. a folder) is dropped in the Q3
    branch
- Flutter: color overlay blend modes without a Flutter equivalent (~:1905) and
  drop shadow blend modes (~:1994) are left out with a `qWarning` that does not
  name the layer.
- React Native: `outputShape` :509-590 draws a gradient as its first stop
  colour (`gradient fill`).
- LVGL: a Native Button's `imageSource`/`textSource` content is never emitted
  (see the table above). SwiftUI now emits it (WB), and reports every attribute
  it leaves out (W4-W23, section 7). Figma and the JSON exporter report theirs
  too (G2-G17).
- Q2, S10, L7, F11, R5: the "no layers" merged fallback also fires when layers
  exist but none produced output (all hidden or skipped).

## Planned items

| Item | Entries |
|---|---|
| qml-merged-fallback | Q1 (remove); Q2 (check that it stays limited to documents without layers) |
| qml-fills | Q8, Q9, Q10, Q11, Q13b, Q13c, Q14 (remove) |
| qml-effects | Q3, Q7, Q13a, Q16, Q17, Q18, Q19, Q20, Q21 (remove) |
| slint | S1, S2, S3, S4, S5, S6, S8, S9 (remove); S7 (remove, D-2) |
| lvgl-bake | L1, L2, L3, L4 (remove); then drop ColorOverlay (and, with B2, GradientOverlay) from `lvglBakeCapabilities` |
| lvgl-paths | L5a, L5b, L5c, L5e, L5f, L6 (remove); L5d (remove, D-2) |
| flutter | F1, F2, F3, F4 (all cases; (a) per D-2), F5 (remove) |
| reactnative | R1, R2 (remove) |
| remove-layerbake | B5 (after S1, S3, L1, L4, F1, R1 and R2 are gone) |
| other | B1, B2 (shared `saveLayerImage`: remove, keeping the hint path per D-1; affects Q15, S11, L9, F9, R3); W2 (SwiftUI gradient overlay: done); I2 (Images gradient overlay: done, D-3) |

Kept and never to be removed: B3, Q2, Q4, Q5, Q6, Q12, Q22, S10, S11 (image),
S12, L7, L8, L9 (image), F6, F7, F8, F9 (image), F10, F11, R3 (image), R4, R5,
W1, G1, I1.
