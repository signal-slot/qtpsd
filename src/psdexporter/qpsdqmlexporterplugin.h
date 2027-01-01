// Copyright (C) 2026 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#ifndef QPSDQMLEXPORTERPLUGIN_H
#define QPSDQMLEXPORTERPLUGIN_H

#include <QtPsdExporter/qpsdexporterglobal.h>
#include <QtPsdExporter/qpsdexporterplugin.h>

#include <QtPsdCore/qpsdblend.h>
#include <QtPsdGui/qpsdabstractlayeritem.h>

#include <QtCore/QAbstractItemModel>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QVariantHash>

QT_BEGIN_NAMESPACE

// Shared implementation for exporter plugins that emit QML-like syntax. Both
// the Qt Quick plugin (full effects palette) and the Qt for MCUs plugin
// (NoGPU subset) inherit from this and customise behaviour via virtual hooks.
class Q_PSDEXPORTER_EXPORT QPsdQmlExporterPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
public:
    // Visual effect dispatch. NoGPU produces CPU-friendly output that runs on
    // any QML runtime (including Qt for MCUs). Qt5Effects uses
    // Qt5Compat.GraphicalEffects items; EffectMaker uses bundled custom
    // ShaderEffect blend / adjustment shaders.
    enum EffectMode { NoGPU, Qt5Effects, EffectMaker };
    Q_ENUM(EffectMode)

    // In-memory representation of a single QML element. `children` are nested
    // items; `layers` are layer.effect chains promoted to children at the
    // serialise step (see saveTo()).
    struct Element {
        QString type;
        QString id;
        QString name;
        QVariantHash properties;
        QList<Element> children;
        QList<Element> layers;
    };

    explicit QPsdQmlExporterPlugin(QObject *parent = nullptr);
    ~QPsdQmlExporterPlugin() override;

protected:
    using ImportData = QSet<QString>;
    using ExportData = QSet<QString>;

    // ---------- Customisation hooks ----------------------------------------

    // Active effect mode. Default = NoGPU. The Qt Quick plugin overrides this
    // to return its property-backed mode; Qt for MCUs keeps the default.
    virtual EffectMode effectMode() const { return NoGPU; }

    // Called once at the start / end of exportTo(), respectively. Lets
    // subclasses copy auxiliary files (shaders, fonts) and generate companion
    // project files (.qmlproject) without re-implementing exportTo().
    virtual void onBeforeExport(const ExportConfig &config) const;
    virtual void onAfterExport(const ExportConfig &config) const;

    // Target-capability probes. Concrete targets advertise which optional
    // QML constructs they can render so the generator can skip them at the
    // emission site (cleaner and cheaper than post-processing the tree).
    // Defaults reflect Qt Quick's full capability surface; the Qt for MCUs
    // override returns false where its qmltocpp / runtime is more restrictive.
    virtual bool supportsRectangleBorder() const { return true; }
    virtual bool supportsFontFamily() const { return true; }
    virtual bool buttonHighlightedSupported() const { return true; }
    // FlexboxLayout (QtQuick.Layouts) is Qt 6.9+; MCU runtime lacks it.
    virtual bool supportsFlexbox() const { return true; }

    // Called from traverseTree() in the Component case after the inner
    // component element is built and x/y are stripped. Default = no-op.
    // Qt for MCUs strips anchors and forces an explicit width/height because
    // its qmltocpp rejects `anchors.fill: parent` on a component root.
    virtual void adjustComponentRoot(Element &component, const QModelIndex &index) const;

    // ---------- Template method --------------------------------------------

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

    // ---------- Output / traversal -----------------------------------------

    bool outputBase(const QModelIndex &index, Element *element, ImportData *imports, QRect rectBounds = {}) const;
    // Shift that turns the position computed for a direct child of a
    // top-level artboard into a position relative to the artboard element.
    QPoint artboardChildOffset(const QModelIndex &index) const;
    bool outputRect(const QRectF &rect, Element *element, bool skipEmpty = false) const;
    bool outputPath(const QPainterPath &path, Element *element) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports, QPsdBlend::Mode groupBlendMode = QPsdBlend::PassThrough) const;
    bool outputText(const QModelIndex &textIndex, Element *element, ImportData *imports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    // The shape layer's items without a gradient vector stroke, and that
    // stroke as a gradient-filled outline drawn over them
    bool outputShapeItem(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    void outputVectorMaskDensity(const QPsdShapeLayerItem *shape, Element *element) const;
    void outputVectorMaskFeather(const QPsdShapeLayerItem *shape, Element *element, ImportData *imports) const;
    void outputGradientStrokeEffects(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const;
    bool outputBrushStroke(const QPsdShapeLayerItem *shape, Element *element, ImportData *imports) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    void outputRasterGradientOverlay(const QPsdAbstractLayerItem *item, const QString &source,
                                     Element *element, ImportData *imports) const;
    // Reports the fills and vector strokes of a shape layer that Qt Quick
    // items do not draw (pattern fill on a path, pattern or diamond gradient
    // stroke, diamond gradient fill); they are left out
    void reportUnsupportedFills(const QPsdShapeLayerItem *shape) const;
    // Diamond gradient fill (GdFl Type Dmnd) drawn natively by a ShaderEffect
    // running diamond.frag.qsb with the gradient's ramp as a 1-D LUT image.
    // drawsDiamondFill() tells whether it is drawn (then it is not reported
    // as left out); diamondFillEffect() makes the ShaderEffect, and
    // outputDiamondPathFill() the fill-only Shape clipped to the layer's path
    // that carries it as its layer.effect.
    bool drawsDiamondFill(const QPsdShapeLayerItem *shape) const;
    bool diamondFillEffect(const QPsdShapeLayerItem *shape, const QSizeF &docSize, bool clipToSource,
                           Element *effect) const;
    void outputDiamondPathFill(const QModelIndex &shapeIndex, Element *element, ImportData *imports) const;
    mutable bool m_needsDiamondShader = false;

    // Photoshop's Warp Text drawn natively outside NoGPU: the text element
    // keeps its live Text and gets a ShaderEffect as its first layer.effect
    // whose vertex stage (textwarp.vert.qsb, on a GridMesh) bends the layer
    // texture along the patch of QPsdTextWarp. itemRect is the element's
    // rectangle in the document. Returns false, with the reason reported,
    // when the warp is left out.
    bool applyTextWarp(const QPsdTextLayerItem *text, Element *element, const QRectF &itemRect) const;
    mutable bool m_needsTextWarpShader = false;
    mutable int m_diamondCounter = 0;
    // Reports the layer effects of an image or shape layer that Qt Quick
    // items do not draw in the current effect mode (they are left out).
    // Without contentDrawn (a Native hint) only outputBase() draws effects.
    void reportUnsupportedEffects(const QPsdAbstractLayerItem *item, bool contentDrawn = true) const;

    bool traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt, QPsdBlend::Mode groupBlendMode = QPsdBlend::PassThrough) const;

    // Virtual so the MCU plugin can degrade these to no-ops (it cannot render
    // GPU-based blend modes or adjustment shaders).
    virtual void applyBlendModes(Element *element, ImportData *imports) const;
    virtual void applyAdjustmentLayer(const QPsdAbstractLayerItem *item, Element *parent, ImportData *imports, const QPsdAbstractLayerItem *clipBase = nullptr) const;

    // Map a Photoshop blend mode to its Qt5Compat.GraphicalEffects.Blend.mode
    // string. Returns empty for modes with no direct mapping (PassThrough,
    // Invalid). Subclasses that don't honour blend modes simply ignore it.
    static QString blendModeString(QPsdBlend::Mode mode);
    // The blend mode as named in unsupported-attribute reports ("Multiply",
    // "ColorBurn", ...).
    static QString blendModeName(QPsdBlend::Mode mode);

    // The kind of an adjustment layer as named in unsupported-attribute
    // reports ("adjustment layer <Kind>": "Levels", "Curves", ...), from its
    // additional layer information key.
    static QString adjustmentKindName(const QByteArray &key);

    // Resolve a layer-property colour to either a `Theme.<token>` identifier
    // (when the layer carries a Variables binding for `propertyKey`, e.g.
    // "fill" or "stroke") or the literal `"#aarrggbb"` form. Callers append
    // the result verbatim — the string is already syntactically correct for
    // a QML property assignment.
    QString colorOrBinding(const QPsdAbstractLayerItem *item,
                           const QString &propertyKey,
                           const QColor &fallback,
                           ImportData *imports = nullptr) const;

    // Per-gradient-stop variant of colorOrBinding: the binding key is
    // composed as "<prefix>.stop<index>" so importers can record one token
    // per stop. `prefix` is typically "fill" or "stroke".
    QString gradientStopColor(const QPsdAbstractLayerItem *item,
                              const QString &prefix,
                              int stopIndex,
                              const QColor &fallback,
                              ImportData *imports = nullptr) const;

    // Recursively clear element.layers (the layer.effect chain) so a previously
    // accumulated effect tree won't be serialised. Called when an element is
    // re-wrapped into a different container. The bevel and emboss effect is
    // kept: it is drawn inside the container too.
    static void stripLayerEffects(Element &element);

    // Satin layer effect (ChFX): drawn natively as a layer.effect chain of
    // four ShaderEffect passes running satin.frag.qsb (see satinEffect() in
    // the .cpp) on image and shape layers outside NoGPU; reported otherwise.
    bool drawsSatin(const QPsdAbstractLayerItem *item) const;
    Element satinEffect(const QPsdAbstractLayerItem *item) const;
    mutable bool m_needsSatinShader = false;
    mutable int m_satinCounter = 0;

    // Bevel and Emboss (ebbl): the technique Smooth of Inner Bevel, Emboss
    // and Pillow Emboss is drawn natively on image and shape layers outside
    // NoGPU as two ShaderEffect passes running bevel.frag.qsb (see
    // applyBevel() in the .cpp); reported otherwise.
    bool drawsBevel(const QPsdAbstractLayerItem *item) const;
    void applyBevel(const QPsdAbstractLayerItem *item, Element *element) const;
    mutable bool m_needsBevelShader = false;
    mutable int m_bevelCounter = 0;

    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;

    // Camera Raw filter adjustment (clrd: Clarity and Dehaze), a chain of
    // ShaderEffect passes running cameraraw.frag.qsb over the layers below.
    // Called by applyAdjustmentLayer() with the decoded descriptor.
    void applyCameraRawAdjustment(const QPsdAbstractLayerItem *item, const QVariantMap &data, Element *parent, const QPsdAbstractLayerItem *clipBase) const;
    mutable bool m_needsCameraRawShader = false;

    // Inner Glow (IrGl) drawn natively: two ShaderEffect passes running
    // innerglow.frag.qsb as the first layer.effect of the layer's element.
    // drawsInnerGlowNatively() tells whether applyInnerGlow() draws the
    // layer's inner glow (then it is not reported as left out).
    bool drawsInnerGlowNatively(const QPsdAbstractLayerItem *item) const;
    void applyInnerGlow(const QPsdAbstractLayerItem *item, Element *element) const;
    // A Normal colour overlay replaces the layer's colour with a ShaderEffect
    // running coloroverlay.frag.qsb (MultiEffect colorization would tint by luminance)
    mutable bool m_needsColorOverlayShader = false;

    mutable bool m_needsInnerGlowShader = false;
    mutable int m_innerGlowCounter = 0;

    // Inner Shadow (IrSh) drawn natively outside NoGPU: ShaderEffect passes
    // running innershadow.frag.qsb, one layer.effect per shadow, above the
    // other inner effects of the layer.
    void applyInnerShadows(const QPsdAbstractLayerItem *item, Element *element) const;
    mutable bool m_needsInnerShadowShader = false;
    mutable int m_innerShadowCounter = 0;

    // Outer Glow (OrGl) drawn natively outside NoGPU: ShaderEffect passes
    // running outerglow.frag.qsb in an element of its own right behind the
    // layer, blended with what lies below by applyBlendModes().
    // appendWithOuterGlow() appends a layer's element, and its glow, to
    // `parent`; without `drawable`, or when the glow cannot be expressed, the
    // glow is reported as left out. With `textInMaskItem` the element is the
    // Item of a raster mask and the layer's Text its last child.
    void appendWithOuterGlow(const QPsdAbstractLayerItem *item, Element element, bool drawable,
                             bool textInMaskItem, Element *parent) const;
    void reportOuterGlow(const QPsdAbstractLayerItem *item) const;
    // Blends the glows among the children of the Item of `folder` (invalid:
    // the document) with the children below them, or leaves them out where
    // that Item does not hold the backdrop
    void resolveOuterGlows(const QModelIndex &folder, Element *element, ImportData *imports) const;
    // applyBlendModes() for a glow: `accumulated` is what lies below it
    void blendOuterGlow(const Element &glow, QList<Element> *accumulated) const;
    struct OuterGlowBlend { const QPsdAbstractLayerItem *item; int mode; };
    mutable QHash<QString, OuterGlowBlend> m_outerGlowBlends; // by element id
    mutable bool m_needsOuterGlowShader = false;
    mutable int m_outerGlowCounter = 0;

    // ---------- Shared mutable state ---------------------------------------

    mutable int m_blendCounter = 0;
    mutable int m_maskCounter = 0;
    // A raster layer mask multiplies a shape, text or group layer in a
    // ShaderEffect running layermask.frag.qsb
    mutable bool m_needsLayerMaskShader = false;
    mutable int m_adjustmentCounter = 0;
    // Clipping base layer (source model index) -> id of its element, for
    // the masks of the layers clipped to it
    mutable QHash<QPersistentModelIndex, QString> m_clipBaseIds;
    // Inside the master content drawn inline in a component instance
    // (outputFolder): the content is a second copy of the master's layers,
    // so their export ids are left out
    mutable int m_inlinedInstanceDepth = 0;
    mutable bool m_needsBlendShader = false;
    mutable bool m_needsAdjustmentShader = false;
    // Dissolve blend mode drawn natively: a ShaderEffect running
    // dissolve.frag.qsb as the last layer.effect of the layer's element.
    // drawsDissolve() tells whether applyDissolve() draws it (then it is
    // not reported as left out).
    bool drawsDissolve(const QPsdAbstractLayerItem *item, const Element &element) const;
    void applyDissolve(const QPsdAbstractLayerItem *item, Element *element) const;
    mutable bool m_needsDissolveShader = false;
    // True once any saved QML file imports QtQuick.Controls. Lets the Qt for
    // MCUs subclass emit `MCU.qulModules: ["Controls"]` only when needed.
    mutable bool m_usedControls = false;
};

QT_END_NAMESPACE

#endif // QPSDQMLEXPORTERPLUGIN_H
