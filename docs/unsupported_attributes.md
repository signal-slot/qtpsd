# Unsupported-attribute report

## Policy

Owner decision, 2026-12-23: what an export target cannot express natively
stays unsupported. Exporters never rasterize (bake to an image) a layer, text,
path, fill, gradient, stroke, effect, blend or the whole screen to imitate
Photoshop. They keep the element, omit only the unsupported attribute and
report it with the layer name and the attribute. Nothing is dropped silently.

Images an exporter may still write:

- image layers and linked images
- pattern fill images
- LUT/weight images that feed adjustment shaders
- the merged image of a PSD without layers
- layers a person marked for image export with an export hint

Anything else that becomes an image is a bug. See also
[export_policy.md](export_policy.md) and
[export_unsupported_inventory.md](export_unsupported_inventory.md).

## API

Declared in `src/psdexporter/qpsdexporterplugin.h`, implemented in
`src/psdexporter/qpsdexporterplugin.cpp`, all on `QPsdExporterPlugin`:

```cpp
struct UnsupportedAttribute { QString layerName; QString attribute; };

void reportUnsupported(const QPsdAbstractLayerItem *item, const QString &attribute) const;
void reportUnsupported(const QString &layerName, const QString &attribute) const;
QList<UnsupportedAttribute> unsupportedAttributes() const;
static QString unsupportedReportFileName();
void beginUnsupportedReport(const QString &reportDir) const;   // protected
```

`reportUnsupported()` does three things:

1. Emits a warning:
   `<exporter name> exporter: layer '<layer name>': <attribute> is not supported and was omitted`
2. Records the (layer, attribute) pair once; repeats are ignored.
   `unsupportedAttributes()` returns them in report order, without
   duplicates, for the last export.
3. Appends one line to the report file in the export root.

`unsupportedReportFileName()` returns `unsupported_attributes.txt`. Each line
is the layer name, a tab, the attribute and a newline:

```
<layer name>\t<attribute>\n
```

`beginUnsupportedReport()` clears the list and removes a stale report file.
`initializeExport()` calls it with its `to` directory. With an empty
directory (file exporters) the report stays in memory only.

The shared `saveLayerImage()` path reports `satin effect`,
`inner glow effect` and `gradient overlay effect` when it leaves them out
(`LayerImageEffects::OmitEffects`, the default). `BakeEffects` is only for
images a person asked for by export hint.

## Where people see it

- The file `unsupported_attributes.txt` in the export directory.
- The psdexporter GUI lists the entries after an export. The lines are built
  by `unsupportedAttributeLines()` in `src/apps/psdexporter/unsupportedlines.h`
  as `"<layer>: <attribute>"` and shown from `src/apps/psdexporter/psdwidget.cpp`.

## Writing a new exporter

- Call `initializeExport()` (or `beginUnsupportedReport()`) at the start of
  the export so the list and file are reset.
- When the target cannot express an attribute, keep the element, leave out the
  attribute and call `reportUnsupported(item, ...)`. Never drop the whole
  layer and never write an image to imitate the look.
- Build the attribute string with `QPsdUnsupportedNames`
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
- Call `saveLayerImage()` with the default `OmitEffects` unless the layer is
  an export-hint image.
- Add a test that the element is kept, the attribute is reported and no
  generated image appears.

## Effect on similarity scores

Omitted attributes lower the similarity score against Photoshop's merged
composite. This is expected under the policy. See
[updating_similarity_report.md](updating_similarity_report.md).
