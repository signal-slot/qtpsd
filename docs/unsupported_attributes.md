# Unsupported attributes in exports

Policy (owner, 2026-12-23; details in [export_policy.md](export_policy.md), per-exporter list in [export_unsupported_inventory.md](export_unsupported_inventory.md)):
what a target cannot express natively stays unsupported. Exporters never
rasterize (bake to an image) a layer, text, path, fill, gradient, stroke,
effect, blend mode or the whole screen to imitate Photoshop. They keep the
element, omit only the unsupported attribute, and report it.

Images an exporter may still write:

- image layers and linked images
- pattern fill images
- LUT/weight images that feed adjustment shaders
- the merged image of a PSD without layers
- layers a person marked for image export with an export hint

Because nothing is baked to match Photoshop, similarity scores are lower than
they used to be. See [updating_similarity_report.md](updating_similarity_report.md).

## API for exporters

Declared in `src/psdexporter/qpsdexporterplugin.h`, implemented in
`src/psdexporter/qpsdexporterplugin.cpp`:

```cpp
void reportUnsupported(const QPsdAbstractLayerItem *item, const QString &attribute) const;
void reportUnsupported(const QString &layerName, const QString &attribute) const;
QList<UnsupportedAttribute> unsupportedAttributes() const;
static QString unsupportedReportFileName();   // "unsupported_attributes.txt"
void beginUnsupportedReport(const QString &reportDir) const;  // protected
```

`QPsdExporterPlugin::UnsupportedAttribute` has the members `layerName` and
`attribute`.

`reportUnsupported()`:

- emits `qWarning` with the text
  `<exporter name> exporter: layer '<layer name>': <attribute> is not supported and was omitted`
  on every call;
- records the (layer name, attribute) pair once; repeats are not added again;
- appends one line to `unsupported_attributes.txt` in the export root, for a
  pair recorded for the first time.

`unsupportedAttributes()` returns what the last export reported, in report
order, without duplicates.

### Writing a new exporter

1. Call `initializeExport()`, which calls `beginUnsupportedReport(to)`. This
   clears the list and removes a stale `unsupported_attributes.txt` from the
   export root. A file-type exporter with no export root (Figma, JSON) calls
   `beginUnsupportedReport({})` itself: the report then stays in memory and
   no file is written.
2. When the target cannot express an attribute of a layer, keep the element,
   leave the attribute out and call `reportUnsupported(item, u"<attribute>"_s)`.
   Use the attribute names the other exporters already use (for example
   `gradient fill`, `stroke`, `outer glow effect`, `satin effect`).
3. Add a test that the element is kept, the attribute is reported and no
   generated image appears.
4. Do not bake the attribute into an image. `saveLayerImage()` takes a
   `LayerImageEffects` argument: with the default `OmitEffects` it saves the
   layer's own pixels and reports satin, inner glow and gradient overlay;
   `BakeEffects` is only for an image a person asked for by export hint.
5. Build the attribute string with `QPsdUnsupportedNames`
   (`src/psdexporter/qpsdunsupportednames.h`) instead of writing it by hand, so
   the report reads the same across targets. It defines:
   - `LayerEffect`: `DropShadow`, `InnerShadow`, `OuterGlow`, `InnerGlow`,
     `BevelEmboss`, `Satin`, `ColorOverlay`, `GradientOverlay`, `PatternOverlay`,
     `Stroke` (and `LayerEffectCount`).
   - `LayerEffects`: the enabled effects with their instance counts and the
     gradient overlay type.
   - `layerEffectName(effect)`: the attribute name of an effect kind, for
     example "drop shadow effect".
   - `enabledLayerEffects(item)`: the layer's enabled effects.
   - `effectiveBlendMode(item)`: the blend mode a layer composites with.
   - `blendModeName(mode)`: "Multiply", "Overlay", ...
   - `adjustmentKindName(key)`: the Photoshop name of an adjustment kind.
   - `adjustmentLayerAttribute(item)`: "adjustment layer" or
     "adjustment layer Curves".
6. Report an adjustment layer only when its look is missing or approximate. One
   that is hidden or has only neutral parameters changes nothing and is not
   reported. Slint also draws some adjustments in the colours of the native
   elements they cover: compared with Photoshop, they are not reported; fitted
   to a single sample, they are drawn and still reported. The cases are listed
   under [Adjustment layers in Slint](export_unsupported_inventory.md#adjustment-layers-in-slint).

## Attribute names

The full list of the names the exporters report, with their exporters, is in
[export_unsupported_inventory.md](export_unsupported_inventory.md#attribute-names).
The common ones are:

- `<effect> effect`, also followed by the detail that is left out
  (`<effect> effect noise`, `<effect> effect contour`,
  `<effect> effect blend mode <Name>`); QML writes the details of satin, glows
  and inner shadow without the word `effect` (`inner glow noise`)
- `blend mode <Name>`, `group blend mode <Name>`, `adjustment layer <Kind>`
- `clipping mask`, `layer mask`, `vector mask`, `vector mask feather`,
  `vector mask density`, `fill opacity`, `layer blur`
- `fill`, `pattern fill`, `<kind> gradient fill`, `stroke`, `gradient stroke`,
  `pattern stroke`, `stroke dash`
- `text warp`, `text on path`, `vertical text`, `text transform`, `glyph scale`,
  `baseline shift`, `list marker`, `anti-aliasing None`, `anti-aliasing Strong`
- for content that got no element: `layer`, `layer image`, `text`,
  `merged export hint`, `button text source`, `button image source`,
  `button label`, `native button content layer`

Omissions that are still not reported are in
[Silent omissions](export_unsupported_inventory.md#silent-omissions-found-while-reading-not-rasterization).

## Report file format

`unsupported_attributes.txt` is UTF-8, one entry per line:

```
<layer name>\t<attribute>\n
```

A tab separates the two fields. Entries are in report order and each pair
appears once. The file exists only when at least one attribute was reported;
a new export removes the file of the previous one. Example (from
`tests/auto/psdexporter/unsupported_report`):

```
A	stroke
B	stroke
A	outer glow
```

## GUI

`src/apps/psdexporter/psdwidget.cpp` reads `unsupportedAttributes()` after a
successful export and turns each entry into a line `<layer name>: <attribute>`
with `unsupportedAttributeLines()` (`src/apps/psdexporter/unsupportedlines.h`).

- File-type exporters: the "Export Complete" box gets the informative text
  "%n attribute(s) are not supported by this target and were left out." and
  the lines as detailed text.
- Other exporters, when something was omitted: a non-modal, dismissable
  warning box "Exported to %1. %n attribute(s) are not supported by this
  target and were left out (also listed in unsupported_attributes.txt)." with
  the lines as detailed text.
- Nothing omitted: no extra text and no box.

## Tests

`tests/auto/psdexporter/unsupported_report` tests the API: warning text, file
content, de-duplication and stale file removal. The in-memory mode (no export
root) is covered by `tests/auto/psdexporter/figma_export_report` and
`tests/auto/psdexporter/figma_json_report`.

## Effect on similarity scores

Omitted attributes lower the similarity score against Photoshop's merged
composite. This is expected under the policy. See
[updating_similarity_report.md](updating_similarity_report.md).
