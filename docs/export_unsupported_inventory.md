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

The entries keep the line numbers of `d06ddacc`, which are historical now. The
final reconciliation (regression-final, on `main` at `32646aa8`) set the
status of every entry from the code of that commit; the current image writes
and their lines are in
[Image writes found by the grep](#image-writes-found-by-the-grep-final-reconciliation).

**Status values:**
- **removed**: the image write is gone. The element stays, only the named
  attribute is left out, and it is reported as *layer name + attribute*
  (`QPsdExporterPlugin::reportUnsupported`, written to
  `unsupported_attributes.txt`). The item that removed it is named.
- **kept**: one of the allowed exceptions, or not an image of a layer at all;
  the reason is given.
- **reported**: not an image write; an attribute the exporter leaves out and
  reports (SwiftUI, Figma).
- **not a fallback**: the code writes no image.
- **question**: the code cannot settle it; left unchanged for the owner. None
  is open. Three places were settled by judgement during the plan; see
  [Decisions taken without an owner answer](#decisions-taken-without-an-owner-answer).
  The owner may override them.

No entry is still to be removed: every former **remove** entry is **removed**.

## Attribute names

Every **removed** and **reported** entry names the attribute that is reported.
The tables below list the names the exporters pass to `reportUnsupported`
(React Native: also through `reportOmitted`), in the form the code builds them.
Use these forms (lower case, Photoshop terms) for new reports. An exporter in
the notes is one that reports the name today; no note means several do.

Placeholders:
- `<effect>`: `drop shadow`, `inner shadow`, `outer glow`, `inner glow`,
  `bevel and emboss`, `satin`, `color overlay`, `gradient overlay`,
  `pattern overlay`, `stroke` (`QPsdUnsupportedNames::layerEffectName` and the
  exporters' own effect tables).
- `<Name>`: a Photoshop blend mode. QML, React Native, Figma and JSON write it
  as one word (`ColorBurn`, `LinearDodge`); Slint, LVGL, Flutter, SwiftUI and
  Images with spaces (`Color Burn`, `Linear Dodge`).
- `<Kind>`: the adjustment kind (`Curves`, `Gradient Map`, ...). QML, Slint,
  LVGL, Flutter and SwiftUI write a key they have no name for raw (LVGL and
  SwiftUI: `adjustment layer grnA` for Grain, which Slint writes as
  `adjustment layer Grain`). The Camera Raw key `clrd` is `Camera Raw` in QML,
  `Clarity and Dehaze` in Slint and React Native and raw in LVGL, Flutter and
  SwiftUI.

### Layer, blend, mask and geometry

| Name or pattern | Notes |
|---|---|
| `blend mode <Name>`, `group blend mode <Name>` | `blend mode Dissolve` included |
| `blend mode <Name> on iOS and Android` | React Native |
| `adjustment layer <Kind>`, `adjustment layer` | the bare form: a key without a name in JSON, Figma (both include Camera Raw) and React Native |
| `adjustment layer <Kind> on iOS`, `adjustment layer <Kind> dither`, `adjustment layer <Kind> tint` | React Native, adjustment drawn as an SVG filter |
| `Camera Raw negative clarity`, `Camera Raw <setting>` | QML, Flutter |
| `clipping mask` | |
| `layer mask`, `vector mask`, `vector mask feather`, `vector mask density` | |
| `stroke vector mask feather`, `stroke vector mask density` | React Native |
| `path geometry`, `ellipse geometry` | LVGL |
| `transform`, `image width over <n> px` | LVGL images |
| `image fill transform`, `image fill tile scale` | QML, Slint |
| `fill opacity` | Slint, LVGL, SwiftUI, Figma |
| `fill opacity unsupported with effects, layer opacity only` | React Native |
| `layer blur` | Slint, LVGL, Flutter, SwiftUI, Images |
| `knockout`, `blend-if`, `blend clipped as group`, `blend interior effects as group`, `layer mask hides effects` | React Native (advanced blending) |

### Elements that could not be produced

| Name or pattern | Notes |
|---|---|
| `layer` | Figma: a layer kind with no node |
| `layer image` | Slint, LVGL, Flutter: an image that is empty or could not be written; LVGL: also the pixels of an image layer that is a Native Button with an image source, and the tiles of the `merged image` |
| `text` | LVGL: a text layer with no text runs, or the text of a layer that is a Native Button with an image source |
| `merged export hint` | LVGL, Flutter, React Native, SwiftUI: a `Merged` layer that no button consumes |
| `button text source`, `button image source` | LVGL Native Button: a text source, or a group or adjustment source, that it consumes without an element |
| `button label` | SwiftUI: a group or adjustment layer as a button's source |
| `native button content layer` | Flutter, React Native: a group or adjustment layer as a button's source |
| `instance content (component <name> is not in the document)` | QML |

### Layer effects

| Name or pattern | Notes |
|---|---|
| `<effect> effect` | the whole effect, or a further instance of it |
| `layer effects` | React Native: effects that cannot be read |
| `multiple <effect> effects` | Figma, JSON |
| `multiple gradient overlays`, `gradient overlay blend mode` | QML |
| `gradient stroke effect`, `pattern stroke effect`, `diamond gradient stroke effect` | QML, Slint, SwiftUI (the first two), Flutter (all three) |
| `gradient stroke effect blend mode` | QML |
| `stroke effect blend mode <Name>`, `stroke effect opacity` | Slint (both), Flutter and React Native (blend mode) |
| `diamond gradient overlay effect` | LVGL, Flutter, Figma |
| `<effect> effect blend mode <Name>` | Flutter, React Native |
| `<effect> effect noise`, `<effect> effect contour` | Slint, LVGL, Flutter, React Native |
| `<effect> effect jitter`, `<effect> effect choke`, `<effect> effect range`, `<effect> effect technique Precise`, `<effect> effect technique precise` | glows; `choke` and `Precise` Slint, `precise` Flutter and React Native |
| `<effect> effect gradient`, `<effect> effect spread`, `<effect> effect knockout`, `<effect> effect knockout off` | React Native; `inner glow effect gradient` also Flutter |
| `<effect> effect under fill opacity` | Flutter |
| `<effect> effect exact mix on partly transparent pixels`, `satin effect corners` | Slint |
| `<effect> effect on the stroke` | React Native: an overlay on a shape with a vector stroke |
| `drop shadow blur`, `drop shadow spread` | Slint text (without `effect`) |
| `satin blend mode Dissolve`, `satin contour` | QML (without `effect`) |
| `inner glow blend mode Dissolve`, `inner glow noise`, `inner glow jitter`, `inner glow range`, `inner glow technique Precise`, `inner glow contour`, `inner glow choke` | QML (without `effect`) |
| `inner shadow blend mode Dissolve`, `inner shadow noise`, `inner shadow contour` | QML (without `effect`) |
| `outer glow noise`, `outer glow contour`, `outer glow technique Precise` | QML (without `effect`) |
| `bevel and emboss effect <detail>`, QML, Flutter, React Native | `emboss outer half`, `pillow emboss outer half`, `soften`, `gloss contour`, `contour`, `texture`, `highlight blend mode <Name>`, `shadow blend mode <Name>` (QML: only `Dissolve`) |
| `bevel and emboss effect <detail>`, one exporter | React Native: `approximation`, `depth`, `altitude`, `technique chisel hard`, `technique chisel soft`. Slint: `corners`, `outer half`, `angle`, `altitude`, `depth`. Flutter: `under fill opacity` |

### Fills and vector strokes

| Name or pattern | Notes |
|---|---|
| `fill`, `pattern fill`, `gradient fill` | |
| `<kind> gradient fill` | `<kind>`: `diamond`, `angle`, `reflected` (SwiftUI, JSON), `noise` (React Native, Figma), `linear` and `radial` (SwiftUI) |
| `gradient dither` | React Native |
| `stroke`, `gradient stroke`, `diamond gradient stroke`, `pattern stroke` | vector strokes. Slint draws none of the last three: `outputShapeBorder` and `outputPathStroke` leave the stroke out (a pattern stroke is not drawn in a solid colour instead) and `reportShapeOmissions` reports it |
| `stroke dash`, `dash pattern`, `dash offset`, `gradient stroke dash`, `pattern stroke dash` | Slint, LVGL, SwiftUI; React Native; Figma; the last two Flutter |
| `stroke cap Round`, `stroke cap Square` | SwiftUI |
| `stroke join Round`, `stroke join Bevel` | Slint, React Native, SwiftUI |
| `stroke alignment Inside`, `stroke alignment Outside` | Slint, LVGL, SwiftUI |

### Text

| Name or pattern | Notes |
|---|---|
| `text warp` | |
| `text warp style <Style>`, `text warp vertical orientation`, `text warp vertical distortion`, `text warp without a text box` | QML: the reason `QPsdTextWarp::unsupportedReason` gives |
| `text warp glyph shape` | React Native: warped text drawn glyph by glyph |
| `text on path`, `type on a path` | the second: React Native |
| `vertical text`, `vertical text rotation`, `vertical text upright glyphs`, `vertical glyph forms` | the second and third Flutter, the last React Native |
| `text transform`, `text transform rotation`, `text rotation`, `text transform scale, skew or mirror` | `text rotation` Qt for MCUs, the last QML |
| `font family <F>`, `font size <n>`, `font weight bold`, `font style italic` | LVGL |
| `faux bold`, `faux italic`, `small caps`, `all caps`, `ligatures` | |
| `underline`, `strikethrough` | Slint |
| `glyph scale`, `baseline shift`, `tracking`, `superscript`, `subscript`, `manual kerning`, `kerning mode` | the last four React Native |
| `leading`, `line leading`, `mixed leading` | Slint and SwiftUI; the last two React Native |
| `text justification`, `text alignment`, `mixed paragraph alignment`, `justified last line`, `justification spacing` | the last three React Native |
| `paragraph indent`, `paragraph spacing`, `fractional widths`, `system layout` | the last two React Native |
| `list marker`, `mixed run styles` | |
| `color emoji glyphs`, `emoji glyphs` | Slint and LVGL; the second Qt for MCUs |
| `anti-aliasing None`, `anti-aliasing Strong` | |

(Historical: `QPsdLayerBake` was deleted by remove-layerbake.)
`QPsdLayerBake::Decision::why` (`src/psdexporter/qpsdlayerbake.cpp:656-713`)
already built most of these strings: `blend mode X`, `group blend mode X`,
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
| B4 | `qpsdexporterplugin.cpp`: `saveLayerImage(const QPsdAbstractLayerItem *)` :429-453 | The Photoshop raster of a **text or shape** layer | Whatever the caller decides. The call sites are the fallbacks listed per exporter below (Q7, S4, S6, S7, L2, L5, F2, F3, F4) or the export-hint path (Q22, S12, F10) | see callers | **kept** (image layer; hint-marked layer). Its only callers on `32646aa8` are image layers (Q15, S11, L9, F9, R3) and the export-hint path (Q22, S12, X2, F10, R4); every other caller was removed | — | per caller |
| B5 | `qpsdlayerbake.{h,cpp}`: `QPsdLayerBake::decide` :656, `bake` :717, `save` :814 | The layer's coverage cut out of the Photoshop merged composite and saved as `<name>_baked.png`. A baked folder replaces its whole subtree | Layer has an adjustment, a blend mode, clipping, a layer mask, a vector mask or an effect that the caller's `Capabilities` lack | bake (all rows), plus every user test listed under S1, S3, L1, L4, F1, R1, R2 | **removed** (remove-layerbake): no image is written; the element is kept and the attribute is reported. `qpsdlayerbake.{h,cpp}` deleted; nothing in `src` or `tests` refers to `QPsdLayerBake` | (from `Decision::why`, mapped as above) | remove-layerbake |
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
- `applyBlendModes`, which strips `blendMode` (`qtformcu.cpp:340`)
- `applyAdjustmentLayer`, which reports `adjustment layer <Kind>` and emits nothing (`qtformcu.cpp:349`)
- the `supports*` and `buttonHighlightedSupported` flags
- `adjustComponentRoot`

It does not override `exportTo`, `traverseTree`, `outputText`, `outputShape` or
`outputImage`. Every entry below therefore applies to Qt for MCUs unless it says
otherwise.

`qtquick.cpp` creates no images itself.

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| Q1 | QML `exportTo` :192-215 (`needsMergedFallback`) → `appendMergedImage` :173-190 | **The whole screen** becomes `merged.png`, the Photoshop composite; no layer is exported | `effectMode() == NoGPU` (always for Qt for MCUs; QtQuick only when set), a merged image exists, and any layer anywhere has a blend mode other than Normal/PassThrough/Invalid | No test exercises it. No test sets NoGPU, and the `blend_mode` regression goldens hold only Flutter. Regression goldens `simple/*.expects/QtForMCU` have no blend modes | **removed** (qml-merged-fallback): no image is written; the element is kept and the attribute is reported. `needsMergedFallback` is gone: NoGPU and Qt for MCUs export the layer tree, each such layer stays Normal and `blend mode <Name>` is reported (qtquick_unsupported, policy_merged_fallback) | `blend mode <Name>` on each layer | qml-merged-fallback |
| Q2 | QML `exportTo` :226-228 | `merged.png` | The PSD has no layers (`model->rowCount(QModelIndex {}) == 0`, and the window holds no element) | regression goldens, policy_merged_fallback | kept (merged image of a PSD with no layers). With layers it is not written, even when they all produce nothing | — | qml-merged-fallback (check only) |
| Q3 | QML `traverseTree`, Embed, clipping branch :4693-4730 | The clipped layer's raster (any type: **text, shape** or image) cut by the base layer's alpha, saved as `<name>.png` and emitted as `Image` | Layer is clipped (`clippingMaskIndex` valid) and is not an adjustment. All modes. A clipped layer with a null image (e.g. a folder) is dropped silently | qtquick_misc, qtquick_mask_guard, qtquick_guard_adjust_blend (`*_clipped` rows), qtquick_effects | **removed** (qml-clip-composite): no image is written; the element is kept and the attribute is reported. the clipped-layer composite is gone (commits 11ee0d2b, 1f5af192, 74dd9658): the clipped layer keeps its own native element. QtQuick masks it natively by its base (ShaderEffectSource + MultiEffect); NoGPU, Qt for MCUs, or a base or layer without an element report `clipping mask`. A clipped folder, dropped silently before, is emitted too | `clipping mask` | qml-effects |
| Q4 | QML `traverseTree` :4785-4800 | Layer mask written as an alpha PNG `<name>_mask.png`, used as the MultiEffect `maskSource` | Layer has a raster mask | qtquick_mask_guard, qtquick_groupmask_guard, qtquick_group_guard, qtquick_vectormask | **kept** (layer mask pixels from the PSD (source data, not a baked look)). Checked on `32646aa8` (`traverseTree`, the "Apply raster layer mask via MultiEffect" block): the bitmap is only `item->layerMask()` converted to alpha, each pixel mapped by the stored mask density (`255 - density * (255 - value) / 255`); the default colour outside the mask rect is drawn as native `Rectangle`s, not into the image. No vector mask, effect or other layer is drawn into it. It feeds the native MultiEffect `maskSource` | — | — |
| Q5 | QML `outputFolder` :851-888 | A pattern fill layer (PtFl folder without children) tiled into a layer-size PNG | Folder with `PtFl` and no children | qtquick_pattern, qtquick_fills | kept (pattern fill image) | — | — |
| Q6 | QML `applyAdjustmentLayer` :1384 (curves LUT), :1472 (gradient map LUT), :1515 (weight) | 256×1 LUT PNGs and the weight-mask PNG, read by the adjustment ShaderEffect at run time | Adjustment `curv` / `grdm`; masked or clipped adjustments. Not on Qt for MCUs or NoGPU (see Status) | qtquick_guard_adjust_blend, qtquick_misc | kept (LUT/weight images for adjustment shaders) in QtQuick GPU. **removed** (nogpu-adjustment) for NoGPU: no ShaderEffect, no LUT or weight image; the adjustment is reported | `adjustment layer <Kind>` (NoGPU, Qt for MCUs) | nogpu-adjustment |
| Q7 | QML `outputText` :1784-1795 | The whole text layer through `saveLayerImage(textLayer)`, emitted as `Image` | `text->isWarped() \|\| hasEmoji(text)` | qtquick_text_emoji (accepts Text or Image), qtquick_text_transform, qtquick_misc (text_warp) | **removed** (qml-text-image): no image is written; the element is kept and the attribute is reported. warped and emoji text stay `Text` (commits c1a5a205, 74dd9658); `text warp` is reported in all QML targets and `emoji glyphs` on Qt for MCUs | `text warp`, `color emoji glyphs` | qml-effects |
| Q8 | QML `outputShapeItem` (PathInfo::None, gradient `default:`) :3444-3454 | The whole shape layer through `saveLayerImage(shape)` | Fill layer whose `effectiveGradient` is not Linear/Radial/Conical (practically dead: Diamond arrives as a texture, see Q9) | none | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `<kind> gradient fill` | qml-fills |
| Q9 | QML `outputShapeItem` (PathInfo::None) :3498-3518 | Diamond gradient texture painted into a layer-size PNG | Fill layer without a path whose brush is `Qt::TexturePattern` (only the Diamond gradient makes one, `src/psdgui/qpsdshapelayeritem.cpp:316-349`) | qtquick_diamond, qtquick_fills | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `diamond gradient fill` | qml-fills |
| Q10 | QML `outputShapeItem` (Rectangle) :3843-3861 | `brush().textureImage()` saved and emitted as `Image`. The comment "composited fill" is stale; only Diamond reaches it | Rectangle path with a TexturePattern brush | qtquick_diamond, qtquick_fills | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `diamond gradient fill` | qml-fills |
| Q11 | QML `outputShapeItem` (RoundedRectangle) :4219-4236 | Same as Q10, as an Image clipped by a Rectangle | Rounded-rectangle path with a TexturePattern brush | qtquick_diamond, qtquick_fills | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `diamond gradient fill` | qml-fills |
| Q12 | QML `outputShapeItem` (PathInfo::None, pattern) :3456-3497 | Pattern tiled into a layer-size PNG | Fill layer without a path that has a pattern fill (`patternFill()` / vscg pattern) | qtquick_pattern, qtquick_fills | kept (pattern fill image) | — | — |
| Q13a | QML `outputShape` :3153-3164 → `outputBakedShape` :2896-2958 → `compositeLayerEffects` :2786 | The shape layer raster with every effect composited into one Image: stroke effects (`QPsdStrokeRasterizer`), pattern overlay, Normal color overlay (:2918-2936), satin, inner glow, gradient overlay and fill opacity | `hasStrokeEffect(shape)` (any enabled stroke effect, **including solid**), or a pattern overlay on a vector shape (`shape->patternFill()` with a path) | qtquick_effects, qtquick_effects_guard, qtquick_transparency_shapes, qtquick_guard_shape_layer | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `stroke effect` / `gradient stroke effect` / `pattern stroke effect`, `pattern overlay effect`, plus any of `satin effect`, `inner glow effect`, `gradient overlay effect`, `color overlay effect` the shape has | qml-effects |
| Q13b | Same path, triggered by `hasPatternStroke(shape)` (commit d06ddacc) | Same: the whole shape raster | Vector stroke whose content is a pattern | qtquick_stroke_pattern | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `pattern stroke` | qml-fills |
| Q13c | Same path, triggered by `hasPatternPathFill(shape)`; the pattern is painted inside the path by `renderPatternPathFill` :2850 | Pattern fill clipped to a vector path, together with the rest of the shape | Shape with a path and a pattern fill | qtquick_shape_pattern | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `pattern fill` (only when left out) | qml-fills |
| Q14 | QML `outputBrushStroke` :3099-3128 | The stroke outline painted with its brush into `<name>_stroke.png` | Gradient vector stroke whose brush has no Qt Quick gradient, i.e. a diamond texture stroke (linear, radial and conical strokes stay native ShapePaths) | qtquick_stroke_gradient | **removed** (qml-fills): no image is written; the element is kept and the attribute is reported | `diamond gradient stroke` | qml-fills |
| Q15 | QML `outputImage` :4386 → `saveLayerImage(image)` | Image layer pixels, plus B1/B2 (satin, inner glow, gradient overlay) and B3 | Every image layer | effects_raster, qtquick_effects_guard, qtquick_transparency_shapes | **kept** (image layer). B1/B2 part **removed** (shared-layerimage), see B1/B2 | `satin effect`, `inner glow effect`, `gradient overlay effect` | other (shared, B1/B2) |
| Q16 | QML `outputImage` :4390-4444 | Color overlay (SoFi, any blend mode) painted into the layer PNG in place (`img.save(path)`). `outputBase` :491-497 then skips the native colorization for image layers | Image layer with a color overlay | qtquick_effects | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `color overlay effect` | qml-effects |
| Q17 | QML `outputImage` :4447-4462 | Inner shadow painted into `<name>_inner_shadow.png` | Inner shadow present and `!imageScaling` | qtquick_inner_effects, qtquick_effects_guard | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `inner shadow effect` | qml-effects |
| Q18 | QML `outputImage` :4464-4488 | Gradient and pattern stroke effects composited into the image, which grows by the stroke | Enabled stroke effect with a non-solid fill type and `!imageScaling` (a solid stroke stays a native border) | qtquick_effects, qtquick_effects_guard | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `gradient stroke effect` / `pattern stroke effect` | qml-effects |
| Q19 | QML `outputImage` :4490-4517 | Normal-mode outer glow painted under the layer pixels into `<name>_outer_glow.png` | Outer glow with Normal blend, `!imageScaling` | qtquick_inner_effects | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `outer glow effect` | qml-effects |
| Q20 | QML `outputImage` :4518-4541 (+ `m_pendingGlows`, `traverseTree` :4759, :4891) | Non-Normal outer glow rendered as its own PNG and emitted with `blendMode` | Outer glow not Normal and mode ≠ NoGPU. In NoGPU it is dropped **silently** | qtquick_inner_effects | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `outer glow effect` | qml-effects |
| Q21 | QML `outputImage` :4544-4562, `isDissolveBaked` :91-95, `traverseTree` :4870 | Dissolve dither baked into `<name>_dissolve.png`; the layer is then emitted Normal at full opacity | Image layer with blend mode Dissolve | qtquick_dissolve | **removed** (qml-effects): no image is written; the element is kept and the attribute is reported | `blend mode Dissolve` | qml-effects |
| Q22 | QML `traverseTree`, Native Button :4962-4966 | `saveLayerImage(i)` of the image **or shape** layer named by `imageSource`, used as `icon.source` | Layer hint Native + Button/Button_Highlighted with `imageSource` | regression goldens only | kept (export hint: a person marked the layer as the button image). B1/B2 inside it stay (D-1) | — | — |

## 3. Slint (`src/plugins/psdexporter/slint/slint.cpp`)

Bake capabilities `slintBakeCapabilities()` (:46):
- layer masks and vector masks: yes
- effects: all except satin and inner glow
- blend modes: Normal only
- adjustments and clipping: no

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| S1 | `traverseTree` Embed :226-235 → `outputBaked` :1230-1250 (B5) | The layer's region of the merged composite as `<name>_baked.png`; a baked folder replaces its subtree | `QPsdLayerBake::decide(slintBakeCapabilities()).bake`: non-Normal layer or group blend, adjustment layer, clipping, satin or inner glow | slint_bake, similarity, render | **removed** (slint): no image is written; the element is kept and the attribute is reported | `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`, `clipping mask`, `satin effect`, `inner glow effect` | slint |
| S2 | `traverseTree` adjustment fallback :285-296 | `saveLayerImage(item)` of the adjustment layer's own raster as an `Image` | Adjustment layer when S1 produced no bake (no canvas-size merged image, or empty coverage) | slint_bake (indirectly) | **removed** (slint): no image is written; no image of the adjustment or of adjusted pixels is written. Since native-adjustments (`slintadjust.cpp`) the adjustment is drawn in the colours of the native elements it covers where these are known, otherwise it emits nothing; see [Adjustment layers in Slint](#adjustment-layers-in-slint) for what is reported | `adjustment layer <Kind>` (only when not drawn, or drawn approximately) | slint, native-adjustments |
| S3 | `outputText` :605-613 → `outputBaked` with `caps.effects = NoEffect` | Text plus its effects cut from the merged composite | (`isWarped()` or `slintCannotExpressText`: rotation/skew/non-uniform scale, faux bold/italic, small caps, glyph scale, baseline shift, list items, emoji) **and** the text has any layer effect | slint_text_effects | **removed** (slint): no image is written; the element is kept and the attribute is reported | trigger attribute(s) (`text warp`, `text transform`, `faux bold`, `faux italic`, `small caps`, `glyph scale`, `baseline shift`, `list marker`, `color emoji glyphs`) + `<effect> effect` | slint |
| S4 | `outputText` :615-623 | `saveLayerImage(text)`, the text raster as an `Image` (the `@tr` hint is lost) | Same trigger as S3, text without effects | slint_text, slint_list_text, slint_caps | **removed** (slint): no image is written; the element is kept and the attribute is reported. the text stays `Text` | as S3 | slint |
| S5 | `outputShape` :800-830 (texture branch) | `shape->brush()` painted into a new QImage and saved | No gradient fill, brush `Qt::TexturePattern` (only the Diamond gradient makes one) and no layer mask | slint_native (gradientDiamond) | **removed** (slint): no image is written; the element is kept and the attribute is reported | `diamond gradient fill` | slint |
| S6 | `outputShape` :832 | `saveLayerImage(shape)`: the shape raster, fill and stroke | Unsupported gradient type, or a layer mask on the shape, or a pen painted with a gradient/texture; and the raster is not null | slint_native (multipleMasks), slint_stroke_gradient | **removed** (slint): no image is written; the element is kept and the attribute is reported | `<kind> gradient fill`, `layer mask`, `gradient stroke` / `pattern stroke` | slint |
| S7 | `outputShape` filled-rect path :1103-1116 | `saveLayerImage(shape)` (comment: "pattern fill — fall back to image") | Rectangle with no gradient and `NoBrush`. That is either a pattern fill (`vscgPatternId` set, see `qpsdshapelayeritem.cpp:666-678`) or no fill at all | none specific | **removed** (slint): no image is written; the element is kept and the attribute is reported | `pattern fill` (only when left out) | slint |
| S8 | `outputImage` :1135-1161 | Normal color overlay painted into the saved image PNG (`img.save` :1160) | Image layer with a Normal color overlay | none Slint-specific | **removed** (slint): no image is written; the element is kept and the attribute is reported | `color overlay effect` | slint |
| S9 | `outputSoftVectorMask` :1325-1449 (save :1432), used from :278/:282 | The shape fill, or the image layer's pixels, multiplied by a blurred/density mask into a new PNG | Vector mask with density < 255 or feather > 0, no effects, border or layer mask. For a shape: no pen and a fill brush/gradient | slint_vector_mask | **removed** (slint): no image is written; the element is kept and the attribute is reported | `vector mask feather`, `vector mask density` | slint |
| S10 | `exportTo` :128-141 | `merged.png` | The PSD has no layers (`model->rowCount(QModelIndex {}) == 0`) | slint_bake, policy_slint | kept (merged image of a PSD with no layers). With layers it is not written, even when they all produce nothing | — | — |
| S11 | `outputImage` :1131 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens (`embed_link_images`) | **kept** (image layer). B1/B2 part **removed** (shared-layerimage), see B1/B2 | — | other (shared) |
| S12 | `traverseTree` Native Button :388-416 | `saveLayerImage(i)` of an Image/Shape `imageSource` layer | Native Button with `imageSource` | — | kept (export hint) | — | — |

### Adjustment layers in Slint

Slint has no adjustment layers. `slintadjust.cpp` computes colours only: no
adjusted pixels are written, and the image of a layer is never changed. What
happens to an adjustment layer, and whether it is reported as
`adjustment layer <Kind>`:

| Case | Output | Reported |
|---|---|---|
| Hidden (itself or a group around it), at 0 % opacity, or masked everywhere | nothing | no |
| All parameters neutral, blended Normal: Brightness/Contrast, Levels, Curves, Exposure, Vibrance, Hue/Saturation, Color Balance, Photo Filter at density 0, Selective Color, Channel Mixer where every channel is 100 % of itself, Color Lookup without a table, Clarity and Dehaze both 0 or unset, Grain at amount 0 | nothing | no |
| Invert, legacy Brightness/Contrast, Levels, Curves, Exposure, Posterize, Threshold, Gradient Map, and a Channel Mixer that scales or offsets each channel without mixing, over recolourable layers | the covered elements are written in the adjusted colours (`colorize` for an image of one colour; gradients get more stops) | no |
| Modern Brightness/Contrast, Vibrance, Photo Filter, Black & White without a tint, over recolourable layers | as above, with a formula fitted to one Photoshop sample | yes |
| One of the kinds above through a hard rectangular mask, over one known opaque colour | a `Rectangle` in the adjusted colour over the mask box | as the kind above |
| Dehaze (with or without Clarity) over opaque shapes and images of one colour | the covered gradients get adjusted stops; flat colours and the Clarity part stay | yes |
| Clarity alone, Grain, and non-neutral Hue/Saturation, Color Balance, Selective Color, mixing or monochrome Channel Mixer, Color Lookup with a table, tinted Black & White, a Gradient Map with a noise or translucent gradient | nothing | yes |
| An own blend mode other than Normal, a soft or other than rectangular mask, a fill opacity below 100 %, or a covered layer that is not recolourable | nothing | yes |

*Recolourable* means that every visible layer the adjustment covers is a solid
or gradient fill, a text, or an image of one colour, blended Normal, without
layer effects and without an exported `color` property. Over a photo the
adjustment is always left out. Where a covered layer is translucent, the
adjustment must also be a straight line per channel between the covered
colours (Invert, Levels that do not clip). A clipped adjustment covers its
clipping base and the layers clipped to it beneath the adjustment.

Tests: slint_adjustments (psd-zoo scores and synthetic documents), slint_bake,
slint_silent, policy_slint.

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
| L1 | `outputBaked` :972-1000 (B5), called from `traverseTree` Embed :348 **and** Native/Component :433 | `<name>_baked.png` cut from the merged composite; a baked folder replaces its subtree | `decide(...).bake && result.exact` (when not exact, it warns and goes native). Triggers: other blend modes, group blend, adjustment, clipping, vector mask on a non-shape layer, and drop/inner shadow, outer/inner glow, bevel, satin, pattern overlay or stroke effects (for text, every effect except color/gradient overlay, satin and inner glow) | lvgl_bake, lvgl_bake_caps, lvgl_depth16, lvgl_text_effect, bake | **removed** (lvgl-bake): no image is written; the element is kept and the attribute is reported | `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`, `clipping mask`, `vector mask`, `<effect> effect` | lvgl-bake |
| L2 | `outputText` :730-743 | `saveLayerImage(text)`, the text raster as `lv_image` | (`isWarped` or `lvglCannotExpressText`: any effect or drop shadow, anti-aliasing None/Strong, non-Montserrat font, unsupported size, underline/strikethrough, tracking, mixed run size/colour, bold/italic/faux, small caps, glyph scale, baseline shift, emoji, size above the largest Montserrat) and the raster is not null | lvgl_text, lvgl_text_raster, lvgl_text_decor, lvgl_text_effect, lvgl_canvas, lvgl_canvas_font, lvgl_caps; regression goldens `simple/{single_text,text_param,dot_text,newline,text_and_rect_group,nested_layes,text_canvas_300dpi}.expects/LVGL/images/*.png` | **removed** (lvgl-bake): no image is written; the element is kept and the attribute is reported. the text stays `lv_label` | `text warp`, `font family <F>`, `font size <n>`, `underline`, `strikethrough`, `tracking`, `mixed run styles`, `faux bold`/`faux italic`, `small caps`, `glyph scale`, `baseline shift`, `color emoji glyphs`, `anti-aliasing <mode>`, `<effect> effect` | lvgl-bake |
| L3 | `bakeColorOverlay` :1037-1065 (`img.save` :1064), called from `outputImage` :1022 and from the text image :734 | Normal color overlay painted into the saved PNG | Layer with a Normal color overlay | lvgl_bake, lvgl_bake_caps | **removed** (lvgl-bake): no image is written; the element is kept and the attribute is reported | `color overlay effect` | lvgl-bake |
| L4 | `matchTextGamma` :1084-1161 (`img.save` :1160), uses `QPsdLayerBake::bake` :1101 | The alpha of the text raster rewritten to match the merged composite | Text as image, no effects, opacity 1, Normal blend, exact bake, no image scaling | lvgl_text_raster, lvgl_canvas, lvgl_canvas_font | **removed** (lvgl-bake): no image is written; the element is kept and the attribute is reported. gone with L2 | — (no separate attribute) | lvgl-bake |
| L5a | `outputShape` :855 → `outputShapeImage` :926 (`saveLayerImage(shape)`) | The shape raster | Layer mask on the shape | lvgl_native | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported | `layer mask` | lvgl-paths |
| L5b | `outputShape` :860 → same | Same | Pen painted with a gradient or texture (commit 9bb2d09b) | lvgl_stroke_gradient | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported | `gradient stroke` / `pattern stroke` | lvgl-paths |
| L5c | `outputShape` :868 → same | Same | Brush that is neither solid nor a gradient (Diamond texture, hatch) | lvgl_diamond | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported | `diamond gradient fill` / `fill` | lvgl-paths |
| L5d | `outputShape` :884 (PathInfo::None) → same | Same | No gradient and `NoBrush`: either a pattern fill (`vscgPatternId`) or no fill | none specific | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported | `pattern fill` (only when left out) | lvgl-paths |
| L5e | `outputShape` :892 → same | Same | Non-square ellipse (rounded rect with radius ≥ half the smaller side) | lvgl_shapes (ellipsesUseRaster) | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported. `lv_obj` with the nearest radius | `ellipse geometry` | lvgl-paths |
| L5f | `outputShape` :919 (PathInfo::Path / default) → same | Same | Any custom vector path | regression goldens `simple/path_with_border`, `simple/path_without_border` `.expects/LVGL/images` | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported. the bounding `lv_obj` | `path geometry` | lvgl-paths |
| L6 | `outputSoftVectorMask` :526-652 (save :637), from Embed :364/:368 and Native/Component :443/:447 | Shape fill or image pixels multiplied by a feathered/density mask (commit 20f3a0e3) | Vector mask with density < 255 or feather > 0 (plus the conditions in the code, as in S9) | lvgl_vector_mask, lvgl_native (masksAreBaked) | **removed** (lvgl-paths): no image is written; the element is kept and the attribute is reported. `outputSoftVectorMask` now only reports the density/feather (or `vector mask` on an image layer) and emits the native shape or image | `vector mask feather`, `vector mask density` | lvgl-paths |
| L7 | `exportTo` :180-195 | `merged.png` | The PSD has no layers (`model->rowCount(QModelIndex {}) == 0`) | lvgl_bake, lvgl_bake_caps, lvgl_depth16, lvgl_image_policy | kept (merged image of a PSD with no layers). With layers it is not written, even when they all produce nothing | — | — |
| L8 | `exportTo` :197-215 (`img.save` :213) | Already-exported 16-bit PNGs re-saved as 8-bit | Every PNG with 16-bit depth | lvgl_png_depth, lvgl_depth16 | **kept**: re-encodes, as 8-bit, PNGs this export already wrote under the kept entries (image layers, merged image); it draws nothing | — | — |
| L9 | `outputImage` :1018 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens | **kept** (image layer). B1/B2 part **removed** (shared-layerimage), see B1/B2; the bake capabilities are gone with B5 | — | other (shared) |

`wrapBorder` (:1165) is a native `lv_obj`, not an image.

## 5. Flutter (`src/plugins/psdexporter/flutter/flutter.cpp`)

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| F1 | `outputGrain` :734-786 (B5, all capabilities), called from `traverseTree` :2066 | A Grain adjustment layer (`grnA`) cut from the merged composite as `<name>_baked.png` in a `Positioned` `Image.asset` | Visible Grain layer, canvas-size merged image, exact bake. Otherwise it is already left out with a warning | flutter_grain, flutter_guard_adjust_blend, similarity | **removed** (flutter): no image is written; the element is kept and the attribute is reported | `adjustment layer Grain` | flutter |
| F2 | `outputText` :1023-1034 | `saveLayerImage(text)`, the text raster as `Image.asset` | `text->isWarped()` | flutter_text_guard, flutter_guard_misc | **removed** (flutter): no image is written; the element is kept and the attribute is reported. the text stays `Text` | `text warp` | flutter |
| F3 | `outputShapeMasks` :1367-1400 | `saveLayerImage(shape)`: the whole shape (fill and stroke) as an image | Shape with a raster layer mask and a raster | flutter_shape_masks | **removed** (flutter): no image is written; the element is kept and the attribute is reported | `layer mask` | flutter |
| F4 | `outputShape` :1479-1501 | `saveLayerImage(shape)`: the shape drawn as its layer raster | The shape has a raster and one of: (a) pattern fill (`vscgPatternId`); (b) no brush at all (stroke-only shape); (c) brush style not solid/linear/radial/conical; (d) a pattern stroke or pattern overlay (even when the fill is expressible) | flutter_fills, flutter_guard_fills, flutter_pattern, flutter_diamond | **removed** (flutter): no image is written; the element is kept and the attribute is reported | (a) `pattern fill`; (c) `<kind> gradient fill`; (d) `pattern stroke` / `pattern overlay effect` | flutter |
| F5 | `outputShape` :1502-1521 | The brush painted into a QImage of the shape rect, `imageStore.save(<name>.png)` | Brush `Qt::TexturePattern` (Diamond gradient) and the shape has no raster | flutter_diamond, flutter_fills, flutter_guard_fills | **removed** (flutter): no image is written; the element is kept and the attribute is reported | `diamond gradient fill` | flutter |
| F6 | `outputPatternOverlay` :1752-1827 | The pattern overlay's pattern tiled over the layer rect (scale, angle, phase) as `<name>_pattern.png`, composited at run time with `PsdNativeBlend`, the effect's opacity and its blend | Layer with a pattern overlay that reaches this path (not F4(d)) | flutter_pattern | kept (pattern image; the pattern is the only content, and blending happens at run time) | — | — |
| F7 | `traverseTree` adjustment branch :2059-2112, `psd_adjustment.dart`, `psd_adjustment.frag` | `<name>_lut.png` (:2091) and `<name>_weight.png` (:2098). The adjustment wraps the previously emitted **native** siblings in `PsdAdjustment(child: Stack(...))` | Visible adjustment layer with shader params | flutter_guard_adjust_blend, similarity | **kept** (adjustment LUT/weight images). Run-time process: `psd_adjustment.dart` captures the native children while the app runs (`_PsdSamplerLayer`, `toImageSync`) and runs `psd_adjustment.frag` on them; nothing from Photoshop's composite is baked at export time. The LUT and weight PNGs are the allowed adjustment-shader inputs | — | — |
| F8 | `traverseTree` `shaderMode >= 0` :2215-2236 (`psd_blend.frag`, including Dissolve, mode 25) | No image; native siblings blended at run time | Non-native blend modes | flutter_blend, flutter_dissolve, flutter_overlay_blend | not a fallback: no image is written; native siblings are blended while the app runs. Listed so later items do not mistake it for one | — | — |
| F9 | `outputImage` :1642-1698 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens, effects_raster | **kept** (image layer). B1/B2 part **removed** (shared-layerimage), see B1/B2. `outputRasterEffects` (color overlay, drop shadow) is native `ColorFiltered`/`ImageFiltered`, not an image | — | other (shared) |
| F10 | `traverseTree` Native Button :2309-2329 | `saveLayerImage(i)` of an Image/Shape `imageSource` layer as the button's `Image.asset` | Native Button with `imageSource` | none | kept (export hint) | — | — |
| F11 | `exportTo` :2540-2553 | `merged.png` | The PSD has no layers (`model->rowCount(QModelIndex {}) == 0`) | similarity, flutter_empty_assets, policy_flutter | kept (merged image of a PSD with no layers). With layers it is not written, even when they all produce nothing | — | — |

## 6. React Native (`src/plugins/psdexporter/reactnative/reactnative.cpp`)

Bake capabilities `reactNativeBakeCapabilities()` (:34-43): layer masks and
vector masks only.

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| R1 | `needsRasterFallback` :637-659, `outputRasterFallback` :668-699, used in `traverseTree` :723 (B5) | The layer's region of the merged composite as `<name>_baked.png` in `<Image resizeMode='stretch'>`; a baked folder replaces its subtree | `decide().bake`: a layer blend other than Normal/PassThrough, a group blend, an adjustment layer, clipping, or any enabled layer effect | reactnative_fallback (adjustment/*, blend_mode/screen\|color, group/blend_multiply\|passthrough, mask/clipping_chain, effect/color_overlay\|multiple_effects, text/with_effect: they assert a `*_baked.png`), reactnative_text, bake, similarity | **removed** (reactnative): no image is written; the element is kept and the attribute is reported | `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`, `clipping mask`, `<effect> effect` | reactnative |
| R2 | Same path, text branch :642-658 via `reactNativeCannotExpressText` :174-207 | The whole text layer baked from the composite | Visible, non-Merged text that is warped, vertical, transformed, faux bold/italic, glyph-scaled, mixed baseline shift, a list item or has emoji | reactnative_text (bold, italic, vertical, emoji, vertical_scale, text_warp/*) | **removed** (reactnative): no image is written; the element is kept and the attribute is reported. the text stays `<Text>` | `text warp`, `vertical text`, `text transform`, `faux bold`, `faux italic`, `glyph scale`, `baseline shift`, `list marker`, `color emoji glyphs` | reactnative |
| R3 | `outputImage` :608-631 `saveLayerImage(image)` | Image layer pixels (+ B1/B2/B3) | Every image layer | regression goldens | **kept** (image layer). B1/B2 part **removed** (shared-layerimage), see B1/B2 | — | other (shared) |
| R4 | `traverseTree` Native Button :796-824 | Image sources go through `outputImage` (R3); shape sources are emitted natively | Native Button with `imageSource` | — | kept (export hint) | — | — |
| R5 | `exportTo` :1177-1190 | `merged.png` | The PSD has no layers (`model->rowCount(QModelIndex {}) == 0`) | reactnative_fallback (`document/flattened`), policy_reactnative | kept (merged image of a PSD with no layers). With layers it is not written, even when they all produce nothing | — | — |

## 7. SwiftUI, Figma, Images, JSON, tmpl

| ID | Location | What is rasterized | Condition | Tests | Status | Attribute | Item |
|---|---|---|---|---|---|---|---|
| W1 | `swiftui.cpp` `outputImage` :1006-1076 (`saveImageAsset` :445) | Image layer pixels (linked or raw), with fill opacity (when effects exist) | Every image layer | regression goldens `simple/*.expects/SwiftUI`, swiftui_kept | kept (image layer) | — | — |
| W2 | `swiftui.cpp` `outputImage` :1017-1018 | Gradient overlay (formerly painted into the image asset by `applyGradient`) | Image layer with a gradient overlay | swiftui_policy | **removed** (swiftui-gradient): the asset is the plain image, the overlay is left out and reported | `gradient overlay effect` | swiftui-gradient |
| W3 | `swiftui.cpp` `outputText` / `outputShape` | Nothing: text and shapes are native views. No image fallback | — | — | not a fallback | — | — |
| W4 | `swiftui.cpp` `outputGradient` :770 | A gradient type other than linear, radial or angular (`default` branch) | Shape fill with another gradient type | swiftui_unsupported | reported | `gradient fill` | swiftui-audit |
| W5 | `swiftui.cpp` `outputShapeFill` :841, :849, :856 | Diamond gradient, texture-rendered gradient, and a noise gradient (no colour stops); the fill is left out | Shape with a `Dmnd` / texture / noise gradient fill | swiftui_unsupported | reported | `<kind> gradient fill` or `gradient fill` | swiftui-audit |
| W6 | `swiftui.cpp` `outputShapeFill` :854 | Pattern fill | Shape with a pattern fill (`vscgPatternId`) | swiftui_unsupported | reported | `pattern fill` | swiftui-audit |
| W7 | `swiftui.cpp` `outputShapeStroke` :871, :875, :880 | Pattern, gradient and diamond-gradient strokes | Shape with such a stroke | swiftui_unsupported | reported | `pattern stroke`, `gradient stroke`, `diamond gradient stroke` | swiftui-audit |
| W8 | `swiftui.cpp` `outputShapeStroke` :886 | Dashed stroke (drawn solid) | Stroke style other than solid | swiftui_unsupported | reported | `stroke dash` | swiftui-audit |
| W9 | `swiftui.cpp` `outputShapeStroke` :889, :891 | Round and square line caps | Path shape with such a cap | swiftui_unsupported | reported | `stroke cap Round`, `stroke cap Square` | swiftui-audit |
| W10 | `swiftui.cpp` `outputShapeStroke` :895, :897 | Round and bevel line joins | Non-rounded-rectangle shape with such a join | swiftui_unsupported | reported | `stroke join Round`, `stroke join Bevel` | swiftui-audit |
| W11 | `swiftui.cpp` `outputShapeStroke` :906, :908, :919 | Inside / outside stroke alignment (drawn centred) | Path shape (inside/outside) or outside stroke on another shape | swiftui_unsupported | reported | `stroke alignment Inside`, `stroke alignment Outside` | swiftui-audit |
| W12 | `swiftui.cpp` `reportOmissions` :1094 | Adjustment layer (nothing is emitted) | Adjustment layer | swiftui_unsupported | reported | `adjustment layer <Kind>` | swiftui-audit |
| W13 | `swiftui.cpp` `reportOmissions` :1101, :1105 | Blend modes SwiftUI has no `blendMode` for; the layer is kept as Normal | Layer or group with such a blend mode | swiftui_unsupported | reported | `blend mode <Name>`, `group blend mode <Name>` | swiftui-audit |
| W14 | `swiftui.cpp` `reportOmissions` :1111 | Clipping mask | Clipped layer with a base below it | swiftui_unsupported | reported | `clipping mask` | swiftui-audit |
| W15 | `swiftui.cpp` `reportOmissions` :1115 | Raster layer mask | Layer with a layer mask | swiftui_unsupported | reported | `layer mask` | swiftui-audit |
| W16 | `swiftui.cpp` `reportOmissions` :1119, :1121, :1123 | Vector mask: feather and density of a shape's mask; the mask of other layers | Layer with a vector mask | swiftui_unsupported | reported | `vector mask feather`, `vector mask density`, `vector mask` | swiftui-audit |
| W17 | `swiftui.cpp` `reportOmissions` :1150-1157 | Stroke effects beyond the one solid border an image draws (gradient, pattern, further solid ones) | Layer with such a stroke effect | swiftui_unsupported | reported | `gradient stroke effect`, `pattern stroke effect`, `stroke effect` | swiftui-audit |
| W18 | `swiftui.cpp` `reportOmissions` :1162 | Layer effects SwiftUI cannot draw (shadows with a blend, glows, overlays, bevel, satin and so on, by effect name) | Layer with such an enabled effect | swiftui_unsupported | reported | `<effect> effect` (`swiftUIEffectName`) | swiftui-audit |
| W19 | `swiftui.cpp` `reportOmissions` :1165 | Layer blur | `layerBlur() > 0` | swiftui_unsupported | reported | `layer blur` | swiftui-audit |
| W20 | `swiftui.cpp` `reportOmissions` :1171 | Fill opacity of a shape or text with effects | Effects and fill opacity below 1 | swiftui_unsupported | reported | `fill opacity` | swiftui-audit |
| W21 | `swiftui.cpp` `reportTextOmissions` :1182-1190 | Text warp, text on path, vertical text, text transform (rotation or scale/skew) | Text layer with such an attribute | swiftui_unsupported | reported | `text warp`, `text on path`, `vertical text`, `text transform rotation`, `text transform` | swiftui-audit |
| W22 | `swiftui.cpp` `reportTextOmissions` :1193-1199 | Anti-aliasing None and Strong | Text layer with such a method | swiftui_unsupported | reported | `anti-aliasing None`, `anti-aliasing Strong` | swiftui-audit |
| W23 | `swiftui.cpp` `reportTextOmissions` :1208-1220 | Glyph scale, baseline shift, leading, list marker, justification, alignment of several runs | Text runs with such attributes | swiftui_unsupported | reported | `glyph scale`, `baseline shift`, `leading`, `list marker`, `text justification`, `text alignment` | swiftui-audit |
| W24 | `swiftui.cpp` `exportTo` (`saveImageAsset`) | The merged image, as the `merged` image asset | The PSD has no layers (`model->rowCount(QModelIndex {}) == 0`) | swiftui_kept, policy_swiftui | kept (merged image of a PSD with no layers). With layers it is not written, even when they all produce nothing | — | — |
| G1 | `figma.cpp` `buildNode` :1010-1020 → `imageToBase64` :598 | Image layer pixels (linked image if available) embedded as base64 PNG | Every image layer | regression goldens `*.expects/figma`, figma_export_kept | kept (image layer / linked image) | — | — |
| G2 | `figma.cpp` `reportOmissions` :1048, :1053 | Adjustment layer, or a layer kind with no node (nothing is emitted) | Adjustment layer / unknown layer type | figma_export_report | reported | `adjustment layer <Kind>`, `layer` | figma-audit |
| G3 | `figma.cpp` `reportOmissions` :1060 | Blend modes Figma has no equivalent for (the node is kept) | Layer or group with such a blend mode | figma_export_report | reported | `blend mode <Name>`, `group blend mode <Name>` | figma-audit |
| G4 | `figma.cpp` `reportOmissions` :1070 | Clipping mask (drawn unclipped) | Clipped layer with a base | figma_export_report | reported | `clipping mask` | figma-audit |
| G5 | `figma.cpp` `reportOmissions` :1075, :1081 | Raster layer mask; vector mask of a non-shape layer (a group's rectangle mask is a clipping frame) | Layer with such a mask | figma_export_report | reported | `layer mask`, `vector mask` | figma-audit |
| G6 | `figma.cpp` `reportOmissions` :1095, :1097, :1102 | Layer effects Figma cannot write: unwritable or repeated drop/inner shadows, other effects | Layer with such an enabled effect | figma_export_report | reported | `<effect>`, `multiple <effect>s` | figma-audit |
| G7 | `figma.cpp` `reportOmissions` :1110 | Fill opacity of a text or image node with effects | Effects and fill opacity below 1 | figma_export_report | reported | `fill opacity` | figma-audit |
| G8 | `figma.cpp` `reportOmissions` :1114 (`figmaTextOmissions` :331) | Text attributes Figma cannot express | Text layer with such an attribute | figma_export_report | reported | `text warp`, `vertical text`, `text on path`, `text transform`, `faux bold`, `faux italic`, `glyph scale`, `baseline shift`, `all caps`, `small caps`, `list marker` | figma-audit |
| G9 | `figma.cpp` `buildShapeNode` :752, :760, :774 | Diamond gradient overlay and diamond gradient fill (the layer's own fill is kept or the fill is empty) | Shape with such a gradient | figma_export_report | reported | `diamond gradient overlay effect`, `diamond gradient fill` | figma-audit |
| G10 | `figma.cpp` `buildShapeNode` :767, :774, :781, :783 | Gradient types Figma lacks, pattern fill, noise gradient fill | Shape with such a fill | figma_export_report | reported | `gradient fill`, `pattern fill`, `noise gradient fill` | figma-audit |
| G11 | `figma.cpp` `buildShapeNode` :791, :793 | Pattern and gradient strokes | Shape with such a stroke | figma_export_report | reported | `pattern stroke`, `gradient stroke` | figma-audit |
| G12 | `figma.cpp` `buildShapeNode` :804 | Dash offset of a dashed stroke | Dashed stroke with a non-zero offset | figma_export_report | reported | `dash offset` | figma-audit |
| I1 | `images.cpp` `exportTo` :29-107 | Image layers written as files (raw linked data, linked image or raster). Text and shapes are not written | Every image layer | regression goldens `*.expects/images`, images_kept | kept: image layers and linked images are this exporter's purpose | — | — |
| I2 | `images.cpp` :49-53 | Gradient overlay and `gradient()` (formerly painted into the written image; with `gradient()` the raw linked file was replaced by a PNG) | Image layer with a gradient overlay or `gradient()` | images_policy | **removed** (images-gradient): writes the raw image or raw linked data; the gradient is left out and reported | `gradient overlay effect` / `gradient fill` | images-gradient |
| J1 | `json.cpp` | No images | — | regression goldens `*.expects/json` | not a fallback | — | — |
| T1 | `tmpl/tmpl.cpp` | Writes image layers. It is a template that `src/plugins/psdexporter/CMakeLists.txt` does not build | — | — | kept: template, not built by `src/plugins/psdexporter/CMakeLists.txt`; no change | — | — |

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
| LVGL | `traverseTree` :337 | Implemented by hint-lvgl: `traverseTree` (:681 on `32646aa8`) `saveLayerImage(source)` for the Image/Shape `imageSource` (X2). (On `d06ddacc` it was not implemented and the source was dropped silently) | :463-465 | Native/Component share the Embed-like branch :428-462, which **does** call `outputBaked` (L1) and `outputSoftVectorMask` (L6) |
| Flutter | `traverseTree` :2029 | :2309-2329 `saveLayerImage(i)` for Image/Shape (F10) | :2471-2473 | Merged position: :566, :635 |
| React Native | `traverseTree` :713 | :796-824: Image via `outputImage`, Shape natively (R4) | :891-893 | Merged position: :425. `needsRasterFallback` skips Merged text :645 |
| SwiftUI | `traverseTree` :1236 (`isMergedSource`) | :1298-1352: `indexMergeMap` sources inside a `ZStack`, positioned relative to the button: text → `outputText`, Image → `outputImage` (W1/W2), Shape → `outputShape` (native shape) (swiftui_export_hint) | :1406-1408 | |
| Figma | — (no merge handling) | — | Skip only: `buildNode` :996 (and :183) | Merged layers are exported in place |
| JSON | — | — | Skip only: :93 | |
| Images | — | — | none (writes every image layer) | |

**Tests of the export-hint image path (on `32646aa8`):** export_hint_image,
policy_hint_others (QtQuick, NoGPU, Qt for MCUs, Flutter, LVGL), policy_hint_slint_rn
(Slint, React Native), qtquick_export_hint, flutter_export_hint and
swiftui_export_hint. `tst_psdexporter_policy` (`hintMarkedLayerIsImage`) checks
the exception for all seven exporters. The regression goldens use no hints.
(On `d06ddacc` no test covered it.)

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
- **D-2. Pattern-filled shapes drawn from their layer raster: removed.** Q13c,
  S7, L5d and F4(a) emit the whole Photoshop raster of a pattern-filled shape
  (fill, geometry and stroke) as one image.
  - Decision: keep the native shape. Where the target can show an image
    inside the shape, use only the pattern tile image (the allowed "pattern
    fill image", as Q5, Q12 and F6 already do). Otherwise leave the fill out
    and report `pattern fill`.
  - Why: the allowed exception is the pattern image, not the shape's geometry
    and stroke baked together with it.
- **D-3. Gradient overlay in the Images exporter: removed.** The Images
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

These are not fallbacks and needed no removal. The first ones were found on
`d06ddacc`; the silent-report items (qml-silent-reports, slint-silent-reports,
lvgl-silent-reports, flutter-silent-reports, rn-silent-reports,
figma-json-reports, swiftui-images-reports) made them `reportUnsupported`
lines. The list was checked again on `c4cff71b` by reading the code (no export
was run), and entries that are no longer true were removed. It is what that
reading found, not a proof that nothing else is silent.

No longer silent, for reference:
- Qt for MCUs: `QPsdExporterQtForMCUPlugin::applyAdjustmentLayer`
  (`qtformcu.cpp`) reports `adjustment layer <Kind>`, where `<Kind>` comes from
  `QPsdQmlExporterPlugin::adjustmentKindName` (a key it does not know is
  reported raw, for example `adjustment layer xxxx`). Nothing is emitted for
  the adjustment (no ShaderEffect, no LUT or weight image), so the layers below
  stay unadjusted. `applyBlendModes` only strips the leftover `blendMode`
  annotation; the base class has already drawn the layer as Normal and reported
  the blend mode.
- QtQuick NoGPU does the same in `QPsdQmlExporterPlugin::applyAdjustmentLayer`,
  except for an adjustment that changes nothing (`isIdentityAdjustment`).
- LVGL: a Native Button emits its image or shape source; other sources are
  reported (`button text source`, `button image source`), and so is what the
  button leaves out of its own layer (`reportButtonLayerOmissions`).

Still silent (no line in `unsupported_attributes.txt`):

Export hints, all exporters that read them:
- A **Native** hint puts a control in place of the layer. The content it
  replaces (children, text, pixels, fill, vector stroke) is not reported.
  Exceptions: LVGL draws the layer, or reports the content when a button shows
  an image source (but not the children of a group made such a button); React
  Native's Container draws the children of a group.
- A layer a Native Button takes as its source (`isMergedSource`) skips the
  exporter's own reporting of omissions. Only what the functions that draw the
  button's content report is listed; its blend mode, clipping, vector mask (of
  a layer other than a shape) and most undrawn effects are not.

QML base (`qpsdqmlexporterplugin.cpp`):
- `traverseTree`, **Native** hint: only `outputBase` and `reportOuterGlow` run.
  Outside NoGPU `outputBase` draws the drop shadow, colour overlay, inner glow,
  inner shadow, satin and bevel, and reports the details of the last four it
  leaves out; `reportOuterGlow` reports the outer glow. Not reported:
  - in every mode: the stroke effect, gradient overlay, pattern overlay, blend
    mode, layer mask and clipping, and an adjustment layer with this hint
  - outside NoGPU: a satin or bevel that `drawsSatin` or `drawsBevel` refuses
    (on a text or group layer; for the bevel also Outer Bevel, Stroke Emboss,
    the Chisel techniques, a size under one pixel and a legacy bevel), and a
    colour overlay whose blend mode `outputBase` cannot draw (only a `qWarning`
    that does not name the layer)
  - in NoGPU and Qt for MCUs: every layer effect; only `vector mask` is reported
- `traverseTree`, **Component** hint: the layer mask and clipping of any layer
  and the blend mode of a leaf layer, which only the Embed path handles. Outside
  NoGPU also a group's blend mode: `outputFolder` leaves it as an annotation on
  the component's root, which no `applyBlendModes` call reads.
- `traverseTree`, an instance whose component is written as its own file: only
  `outputBase` runs, so the gaps are those of the Native hint, and the outer
  glow is not reported either.
- `traverseTree`: a **Merged** layer that no button consumes emits nothing.
- `traverseTree`, Native Button: a group or adjustment source only gets a
  `qWarning` that does not name the layer.
- `reportUnsupportedEffects`: a pattern overlay on an image, text or group
  layer (only a vector shape's is drawn or reported).
- `outputImage`: an image layer whose picture is empty or cannot be written has
  no element.
- `applyAdjustmentLayer` (not Qt for MCUs): an adjustment layer with nothing
  below it in its own group returns before any report, also when a pass-through
  group would let it act on layers below the group.
- Text on a path, anti-aliasing None and Strong, and the layer blur are not
  read at all.

Slint:
- `traverseTree`, **Native** hint: `reportOmissions` is not called, so nothing
  of the layer is reported. A base element other than Container and Button
  (`converTo`) gives no element at all.
- `traverseTree`, **Component** hint on a shape: a base element other than
  Container and Button returns without an element or a report.
- `traverseTree`: a **Merged** layer that no button consumes; a group or
  adjustment source of a Native Button only gets a `qWarning`.
- `outputFolder`: the content of an instance whose component is not in the
  document only gets a `qWarning` (QML reports it).

Flutter (`flutter.cpp`):
- `reportOmissions` counts the colour overlay of a shape layer as drawn, but
  `outputShape` does not draw it (only `outputRasterEffects`, for image layers,
  and text do).
- `traverseTree`, **Native** hint: `reportOmissions` runs, but it takes as drawn
  the effects the Embed path draws: on image and shape layers the drop shadow,
  colour, gradient and pattern overlay and stroke, on image layers also the
  satin, inner glow and inner shadow, on text the drop shadow and a Normal
  colour overlay. None of them is drawn here. The layer opacity, blend mode,
  layer mask, clipping, a shape's vector mask density (and its feather alone)
  and an adjustment layer are not reported either.
- `traverseTree`, **Component** hint: `reportOmissions` is not called. Not
  reported: the layer opacity, blend mode, layer mask, clipping, vector mask (of
  a shape: its feather and density), layer blur, an adjustment layer, and
  - group: every effect except outer glow and bevel
  - text: every effect except the drop shadow, a Normal colour overlay, outer
    glow and bevel
  - shape: satin, inner glow, inner shadow and colour overlay
  - image: drop shadow, colour overlay and pattern overlay
- `traverseTree`, Native Button with both a text and an image source: the
  button has one `child`, so the second source replaces the first.
- `outputText`: text on a path and anti-aliasing None and Strong are not read.

React Native:
- `outputImage`: an image layer whose picture is empty or cannot be written has
  no element.
- The layer blur is not read.

SwiftUI:
- `outputImage`: the result of `saveImageAsset` is not checked, so an image
  layer whose picture is empty or cannot be written keeps an `Image` that names
  a missing asset.
- `traverseTree`, **Native** hint: `reportOmissions` takes as drawn the gradient
  overlay of an image or shape layer and the top solid stroke effect of an image
  layer, which are not drawn here.

JSON, Images:
- JSON: the layer blur is neither written nor reported.
- Images: only image layers are written and reported; text, shape and adjustment
  layers and the attributes of groups are not reported.

## Items that did the removals

| Item | Entries (all **removed**) |
|---|---|
| qml-merged-fallback | Q1; Q2 checked (kept) |
| qml-fills | Q8, Q9, Q10, Q11, Q13b, Q13c, Q14 |
| qml-effects | Q13a, Q16, Q17, Q18, Q19, Q20, Q21 |
| qml-text-image (after raster-orphans classified it) | Q7 |
| qml-clip-composite (after raster-orphans classified it) | Q3 |
| slint | S1, S2, S3, S4, S5, S6, S8, S9; S7 (D-2) |
| lvgl-bake | L1, L2, L3, L4 |
| lvgl-paths | L5a, L5b, L5c, L5e, L5f, L6; L5d (D-2) |
| flutter | F1, F2, F3, F4 (all cases; (a) per D-2), F5 |
| reactnative | R1, R2 |
| remove-layerbake | B5 |
| shared-layerimage | B1, B2 (the hint path keeps them, D-1); affects Q15, S11, L9, F9, R3 |
| plan #587 (swiftui-gradient, images-gradient) | W2, I2 (D-3) |

Kept (allowed exceptions or not an image of a layer): B3, B4, Q2, Q4, Q5, Q6,
Q12, Q15 (image), Q22, S10, S11 (image), S12, L7, L8, L9 (image), F6, F7,
F9 (image), F10, F11, R3 (image), R4, R5, W1, W24, G1, I1, T1, X1-X7.

---

## Image writes found by the grep (final reconciliation)

Every hit of

```
grep -rnE "\.save\(|saveLayerImage|QImageWriter|imageStore\.save|toBase64" \
    src/plugins/psdexporter src/psdexporter src/apps
```

on `main` at `32646aa8` (regression-final), matched to an entry. Lines are
those of that commit. Hits in comments and declarations write nothing and are
not listed: `lvgl.cpp` :337, :803; `slint.cpp` :1618, :1733, :1750;
`reactnative.cpp` :2585; `flutter.cpp` :2710; `qpsdexporterplugin.h` :91,
:103, :143, :145; `qpsdexporterplugin.cpp` :420;
`qpsdqmlexporterplugin.cpp` :3197, :3206. The definitions of
`saveLayerImage` (`qpsdexporterplugin.cpp` :468, :518, :522) are covered by
B1-B4. No hit is a **question** and none is still to be removed.

The earlier pass of raster-orphans (on `ed501514`) listed Q7 (warped or emoji
text, `outputText`, then :2105) and Q3 (the clipped-layer composite,
`traverseTree`, then :4618). Both writes are gone on `32646aa8`; they have no
hit below and are **removed** in the QML table (Q7: qml-text-image; Q3:
qml-clip-composite).

| Hit | Entry | Status | Reason |
|---|---|---|---|
| `qpsdexporterplugin.cpp` :494, :512 (`saveLayerImage(image)`: linked file or layer pixels) | B1-B3 | kept | Image layer / linked image: the layer's own pixels with its layer mask; satin, inner glow and gradient overlay are painted only for a hint-marked layer (D-1) |
| `qpsdexporterplugin.cpp` :541 (`saveLayerImage(item)` of a text or shape layer) | B4 | kept | Reached only from the export-hint path (Q22, S12, X2, F10, R4; hint-marked layer) |
| `qpsdimagestore.cpp` :117 | B6 | kept | Only encodes images other code hands it |
| `qpsdqmlexporterplugin.cpp` :198 (`merged.png`) | Q2 | kept | Merged image of a PSD without layers |
| `qpsdqmlexporterplugin.cpp` :927 | Q5 | kept | Pattern fill image: a PtFl fill layer tiled from its pattern image, nothing else drawn |
| `qpsdqmlexporterplugin.cpp` :1481, :1569, :1613, :1855 | Q6 | kept | Adjustment LUT/weight images (curves LUT, gradient map LUT, weight mask, Camera Raw Clarity/Dehaze weight) |
| `qpsdqmlexporterplugin.cpp` :3728 | Q12 | kept | Pattern fill image of a fill layer without a path, tiled from its pattern image |
| `qpsdqmlexporterplugin.cpp` :4580 (`saveLayerImage(image)`) | Q15 | kept | Image layer |
| `qpsdqmlexporterplugin.cpp` :4797 (`<name>_mask.png`) | Q4 | kept | Layer mask pixels from the PSD (source data, not a baked look): `layerMask()` as alpha, scaled by the stored mask density; feeds the native MultiEffect `maskSource` |
| `qpsdqmlexporterplugin.cpp` :5020 (`saveLayerImage(i)`) | Q22 | kept | Hint-marked layer: Native Button `imageSource` |
| `slint.cpp` :590 (`merged.png`) | S10 | kept | Merged image of a PSD without layers |
| `slint.cpp` :905 (`saveLayerImage(i)`) | S12 | kept | Hint-marked layer: Native Button `imageSource` |
| `slint.cpp` :1614 (`saveLayerImage(image)`) | S11 | kept | Image layer |
| `lvgl.cpp` :415 (`merged.png`) | L7 | kept | Merged image of a PSD without layers |
| `lvgl.cpp` :443 (`img.save`) | L8 | kept | Re-encodes already exported 16-bit PNGs as 8-bit; draws nothing |
| `lvgl.cpp` :681 (`saveLayerImage(source)`) | X2 | kept | Hint-marked layer: the image or shape layer a Native Button names as `imageSource` (hint-lvgl) |
| `lvgl.cpp` :1221 (`outputShapeImage`) | X3 | kept | Dead code: `outputShapeImage` has no caller (L5a-L5f removed by lvgl-paths); its comment reserves it for a hint-marked shape. Deleting it is left to an LVGL item |
| `lvgl.cpp` :1241 (`saveLayerImage(image)`) | L9 | kept | Image layer |
| `flutter.cpp` :1985 (`saveLayerImage(image)`) | F9 | kept | Image layer |
| `flutter.cpp` :2080 (`<name>_pattern.png`) | F6 | kept | Pattern image: the pattern overlay's pattern tile, blended at run time |
| `flutter.cpp` :2878, :2885 (`_lut`, `_weight`) | F7 | kept | Adjustment LUT/weight images for the run-time adjustment shader |
| `flutter.cpp` :3108 (`saveLayerImage(i)`) | F10 | kept | Hint-marked layer: Native Button `imageSource` |
| `flutter.cpp` :3334 (`merged.png`) | F11 | kept | Merged image of a PSD without layers |
| `flutter/qtpsd_stroke.dart` :54 (`canvas.save()`) | X1 | kept | Not an image write: Dart `Canvas.save()` pushes the canvas state while the app runs |
| `reactnative.cpp` :1408 (`pattern_<id>.png`, fill) | X4 | kept | Pattern fill image: the pattern tile only, drawn inside the native SVG path as a `<Pattern>` (D-2); without a tile `pattern fill` is reported |
| `reactnative.cpp` :1698 (`pattern_<id>.png`, stroke) | X4 | kept | Pattern fill image used as the `<Pattern>` paint of the native SVG stroke; only the tile, nothing else drawn into it |
| `reactnative.cpp` :2378 (`<name>_mask.png`, `outputLayerMask`) | X7 | kept | Layer mask pixels from the PSD (source data, not a baked look): `layerMask()` as grey, written unchanged; the default colour and the density are native SVG `Rect`s around it inside a react-native-svg `Mask` (rn-masks, commit 32646aa8). When the write fails, `layer mask` is reported |
| `reactnative.cpp` :2449 (`saveLayerImage(image)`) | R3, R4 | kept | Image layer, and the image or shape layer a person marked as a Native Button's `imageSource` (hint-marked layer) |
| `reactnative.cpp` :3194 (`merged.png`) | R5 | kept | Merged image of a PSD without layers |
| `swiftui.cpp` :456 (`saveImageAsset`) | W1, W24 | kept | Image layer / linked image; merged image of a PSD without layers |
| `figma.cpp` :426-427 (`imageToBase64`) | G1 | kept | Image layer pixels or linked image embedded in the Figma file |
| `images.cpp` :166, :169, :174, :187 | I1 | kept | Image layers and linked images (the linked image, its PNG re-encode for unwritable formats, or the layer's own pixels), this exporter's purpose; the gradient overlay is left out and reported (I2) |
| `tmpl/tmpl.cpp` :34 | T1 | kept | Template, not built |
| `src/apps/psdexporter/psdwidget.cpp` :1109 (`d->model.save()`) | X5 | kept | Not an image write: saves the export hints of the tree model |
| `src/apps/figma2png/main.cpp` :110 (`image.save`) | X6 | kept | Not an exporter: the `figma2png` tool's output is a preview render of a Figma file through `QPsdScene` |
