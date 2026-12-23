# Export policy: no rasterization fallbacks

Decision of the owner, 2026-12-23, for **every** qtpsd exporter (QtQuick/QML
including NoGPU and Qt for MCUs, Slint, LVGL, Flutter, React Native, and any
later target):

> 「エクスポートの結果だけど、ネイティブで対応できないものはできないままにして。ラスタライズして同じ見た目に近づけましたっていうのは基本的には無駄だと思う。」
>
> (About the export results: what a target cannot support natively should stay
> unsupported. Rasterizing to approximate the same look is basically useless.)

## Policy

- What a target cannot express natively **stays unsupported** in the export.
- An exporter never rasterizes (bakes to an image) a layer, text, path, fill,
  gradient, stroke, effect, blend mode or the whole screen to imitate how
  Photoshop renders it.
- The exporter keeps the element and omits **only the unsupported attribute**
  (for example the shape stays, its unsupported fill is not drawn). It never
  drops a whole layer because one attribute is unsupported.
- Nothing is omitted silently. Every omission is reported (see below).
- A lower similarity score that results from this is correct, not a failure.
  Baking raised scores without making the exporters better.

## Reporting omissions

Every omitted attribute is reported in two places. Both come from
`QPsdExporterPlugin::reportUnsupported`, the single shared API all exporters use.

1. A `qWarning` of the form

   ```
   <Exporter> exporter: layer '<name>': <attribute> is not supported and was omitted
   ```

2. A line `<layer name>\t<attribute>` (tab-separated) in
   `unsupported_attributes.txt` at the export root. The file is written only
   when something was omitted; an export with no omissions has no such file.

## Images that are still allowed

These are not fallbacks and are kept:

- Image layers themselves (pixel layers).
- Linked images.
- Pattern / texture fill images.
- LUT and weight images that feed adjustment shaders.
- The merged image of a PSD that has no layers.
- Layers a person marked for image export with an export hint
  (`QPsdExporterTreeItemModel::ExportHint`, type `Merged`). In the exporter GUI
  the hint is edited in the layer's export-hint panel; a layer used as the
  image source of another element (e.g. the image source of a Button native
  component) is set to `Merged` automatically and exported as an image.

## Ground truth

Photoshop is the only ground truth: the merged composite stored inside a
Photoshop-authored PSD and Photoshop renders (`docs/images/psd2png/`). Third-party
PSD readers or writers (psd-tools, ag-psd, …) and anything they produced must
not be used to verify, calibrate or pick expected values.
