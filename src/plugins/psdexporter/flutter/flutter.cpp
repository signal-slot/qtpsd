// Copyright (C) 2024 Signal Slot Inc.
// SPDX-License-Identifier: LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only

#include <QtPsdExporter/qpsdexporterplugin.h>
#include <QtPsdExporter/qpsdimagestore.h>

#include <QtCore/QCborMap>
#include <QtCore/QDir>
#include <QtCore/QtEndian>
#include <QtCore/QQueue>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>

#include <QtGui/QBrush>
#include <QtGui/QFontMetrics>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtGui/QRawFont>

#include <QtPsdCore/QPsdBevlEffect>
#include <QtPsdCore/QPsdOglwEffect>
#include <QtPsdCore/QPsdSectionDividerSetting>
#include <QtPsdCore/QPsdSofiEffect>
#include <QtPsdCore/qpsddescriptor.h>
#include <QtPsdCore/qpsdenum.h>
#include <QtPsdCore/qpsdunitfloat.h>
#include <QtPsdGui/QPsdAdjustmentLayerItem>
#include <QtPsdGui/QPsdBorder>
#include <QtPsdGui/QPsdGuiLayerTreeItemModel>
#include <QtPsdGui/qpsdfontfeatures.h>
#include <QtPsdGui/QPsdPatternFill>
#include <QtPsdGui/qpsdlistmarker.h>
#include <QtPsdGui/qpsdadjustments.h>
#include <QtPsdGui/qpsdcolorlookup.h>
#include <QtPsdGui/qpsdgradientsampler.h>
#include <QtPsdGui/private/qpsddescriptorcolor_p.h>

QT_BEGIN_NAMESPACE

namespace {
QString flutterBlendName(QPsdBlend::Mode mode);
}

class QPsdExporterFlutterPlugin : public QPsdExporterPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QPsdExporterFactoryInterface" FILE "flutter.json")
public:
    int priority() const override { return 50; }
    QIcon icon() const override {
        return QIcon(":/flutter/flutter.png");
    }
    QString name() const override {
        return tr("&Flutter");
    }
    ExportType exportType() const override { return QPsdExporterPlugin::Directory; }

    bool exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const override;

    struct Element {
        QString type;
        QString id;
        QVariantHash properties;
        QList<Element> children;
        QVariant noNamedParam = QVariant(QMetaType(QMetaType::Void));
        // The layer raster with what is drawn into it natively (inner glow,
        // satin): wrapLayerImage() and findLayerImage() take it as a whole,
        // like a plain Image.asset
        bool layerImage = false;
    };

private:
    struct PropertyInfo {
        QString type;
        QString format;
        QString objname;
        QString defValue = {};

        QString name() const {
            return toLowerCamelCase(format.arg(objname));
        }

        QString defaultValue() const {
            const QHash<QString, QString> defaultValueHash {
                { "bool"_L1, "false"_L1 },
            };

            if (defValue.isEmpty()) {
                return defaultValueHash.value(type);
            } else {
                return defValue;
            }
        }
    };

    using ImportData = QSet<QString>;
    using ExportData = QHash<QString, PropertyInfo>;

    static QByteArray indentString(int level);
    static QString valueAsText(QVariant value);
    static QString imagePath(const QString &name);
    static QString colorValue(const QColor &color);
    bool saveStaticFile(const QString &name) const;

    bool traverseVariant(QTextStream &out, const QVariant &value, int level, bool skipFirstIndent) const;
    bool traverseElement(QTextStream &out, const Element *element, int level, bool skipFirstIndent) const;
    bool saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const;

    bool outputRectProp(const QRectF &rect, Element *element, bool skipEmpty = false, bool outputPos = false) const;
    bool outputPositioned(const QModelIndex &index, Element *element) const;
    bool outputPositionedTextBounds(const QModelIndex &index, Element *element) const;
    bool outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const;
    Element textStyle(const QPsdTextLayerItem::Run &run, const QPsdTextLayerItem *text = nullptr) const;
    bool outputTextElement(const QPsdTextLayerItem::Run run, const QString &text, Element *element, const QPsdTextLayerItem *item = nullptr) const;
    bool outputText(const QModelIndex &textIndex, Element *element) const;
    static QString dartString(const QString &text);
    static qreal firstBaselineOffset(const QPsdTextLayerItem *text);
    Element withDecorationLines(const Element &textElement, const QPsdTextLayerItem::Run &run, Qt::Alignment alignment) const;
    static qreal textTopShift(const QPsdTextLayerItem *text);
    // The column of vertical text in document pixels: the box the
    // RotatedBox of outputText() turns the horizontal line into
    static QRectF verticalTextBox(const QPsdTextLayerItem *text);
    bool outputGradient(const QGradient *gradient, const QRectF &rect, Element *element) const;
    bool outputPathProp(const QPainterPath &path, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, ExportData *exports) const;
    void outputGradientStroke(const QPsdShapeLayerItem *shape, Element *element, ImportData *imports, ExportData *exports) const;
    bool outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const;
    // Satin and inner glow of a raster layer, drawn natively over the
    // layer's image asset (masks of the content alpha, blurred, coloured
    // and blended inside the content); what Flutter cannot draw is reported
    void outputInnerEffects(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const;
    // Inner shadows of a raster layer, drawn the same way above the other
    // effects on the layer's pixels
    void outputInnerShadow(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const;
    // One such effect over content (a widget of the layer's size): mask, laid
    // out in a box pad wider on every side, coloured and blended inside the
    // alpha of raw
    Element innerEffectElement(const QPsdAbstractLayerItem *item, const Element &content, const Element &raw,
                               const Element &mask, qreal pad, const QString &name,
                               const QColor &color, qreal opacity, QPsdBlend::Mode mode) const;
    // Gradient overlay of a raster layer, drawn natively: a Flutter gradient
    // over the layer element, kept inside its alpha; what Flutter cannot
    // draw is reported
    void outputGradientOverlay(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const;
    // Color overlay and drop shadow of a raster layer, drawn natively over
    // the layer's image asset
    void outputRasterEffects(const QModelIndex &index, Element *element, ImportData *imports) const;
    // Outer glow of a raster or shape layer, drawn natively: the alpha of
    // source (a widget of the layer's size) grown, blurred and coloured,
    // under *element, or over it outside the layer's alpha when overElement;
    // what Flutter cannot draw is reported
    void outputOuterGlow(const QModelIndex &index, const Element &source, bool overElement,
                         Element *element, ImportData *imports) const;
    // Bevel and Emboss of a raster or shape layer, drawn natively by PsdBevel
    // (psd_bevel.dart and its fragment shader) around *element; what is not
    // drawn is reported
    void outputBevel(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const;
    // Whether the exporter composites the layer apart from the layers below
    // it, where Photoshop blends its effects with them
    bool isApartFromBackdrop(const QModelIndex &index) const;
    // Whether a PsdClipGroup will hold the layer with layers clipped to it
    bool isClippingBase(const QModelIndex &index) const;
    // Pattern Overlay effect (lfx2 patternFill) over the layer raster
    // element: the pattern tiled over the layer rect as an asset,
    // composited inside the layer's alpha
    void outputPatternOverlay(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const;
    // The pattern image of the item's Pattern Overlay, null without one
    QImage patternOverlayImage(const QPsdAbstractLayerItem *item) const;
    // A pattern painted natively by QtPsdPattern (qtpsd_pattern.dart): only
    // the pattern tile is saved as an asset, and an ImageShader repeats it
    // with the pattern scale, angle and phase, anchored at the document
    // origin. outline (layer coordinates) is the area filled, or stroked
    // when strokeWidth > 0; empty fills the layer box. Nullopt when the
    // pattern is unknown.
    std::optional<Element> patternElement(const QPsdAbstractLayerItem *item, const QString &patternId,
                                          qreal scale, qreal angle, const QPointF &phase,
                                          const QPainterPath &outline, qreal strokeWidth, int strokePosition,
                                          qreal opacity, ImportData *imports, ExportData *exports) const;
    // The pattern fill, pattern stroke and Pattern Overlay of a shape layer,
    // drawn natively with patternElement() around the element outputShape()
    // produced. below goes under all of them: the drop shadow of a pattern
    // fill
    void outputShapePatterns(const QPsdShapeLayerItem *shape, bool fill, bool stroke, Element *element,
                             ImportData *imports, ExportData *exports, const std::optional<Element> &below) const;
    // The diamond gradient fill (GdFl Type Dmnd) of a shape layer, drawn
    // natively by PsdDiamondGradient (psd_diamond.dart and its fragment
    // shader) inside the shape's outline with the geometry qtpsd decodes;
    // only the gradient's colour ramp is written, as a 1-D lookup image.
    // Nullopt when the fill has no decoded diamond geometry.
    std::optional<Element> diamondFillElement(const QPsdShapeLayerItem *shape, ImportData *imports, ExportData *exports) const;
    // Stroke layer effects (FrFX) drawn natively above the layer element:
    // a Border.all with the stroke's strokeAlign on rectangles and opaque
    // rectangular rasters, a QtPsdPathBorder stroke on other shapes. What
    // Flutter cannot draw natively is reported and left out.
    void outputStrokeEffect(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports, ExportData *exports) const;

    // Layer mask and vector mask density of a shape layer, applied to the
    // element outputShape() produced
    bool outputShapeMasks(const QModelIndex &shapeIndex, Element *element, ImportData *imports, ExportData *exports) const;
    // Raster (user) layer mask of a shape, text or group layer: the mask
    // channel of the file as an alpha image asset, composited over the
    // element with BlendMode.dstIn (PsdMaskGroup / PsdMaskApply). positioned
    // is the Positioned the element goes in, or null when it has none.
    void outputLayerMask(const QModelIndex &index, Element *element, const Element *positioned, ImportData *imports) const;

    // Reports the attributes of the layer at index that no output function
    // draws (reportUnsupported); the element itself stays. component: the
    // layer has the Component hint, whose branch of traverseTree() draws less
    // than the Embed one
    void reportOmissions(const QModelIndex &index, bool component = false) const;

    // reportUnsupported() for a layer that gets no element, unless hidden
    void reportNoElement(const QModelIndex &index, const QString &attribute) const;
    bool traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload = std::nullopt) const;

    // Photoshop blend modes Flutter's BlendMode covers natively
    static QString flutterBlendMode(QPsdBlend::Mode mode);
    static QList<QPsdBlend::Mode> nativeBlendModes();
    // psd_blend.frag mode id (0..24) for Photoshop blend modes Flutter's
    // BlendMode has no counterpart for, -1 otherwise
    static int shaderBlendMode(QPsdBlend::Mode mode);
    mutable bool m_needsBlendWidget = false;
    // PsdLayerEffect: a saveLayer with blend mode, opacity, colour filter and
    // image filter in its Paint. saveTo() adds the imports the widget needs
    mutable bool m_needsLayerEffectWidget = false;
    // Clipping groups: the last base layer emitted and the base whose clipped
    // layers the trailing PsdClipGroup of the parent holds
    mutable bool m_needsClipWidget = false;
    mutable QPersistentModelIndex m_clipLastLayer;
    mutable QPersistentModelIndex m_clipGroupBase;
    mutable bool m_needsBlendShaderWidget = false;
    mutable bool m_needsAdjustmentWidget = false;
    mutable bool m_needsMaskWidget = false;
    // A Camera Raw (clrd) adjustment emitted a PsdCameraRaw widget
    mutable bool m_needsCameraRawWidget = false;
    // A diamond gradient fill emitted a PsdDiamondGradient widget
    mutable bool m_needsDiamondWidget = false;
    // A Bevel and Emboss effect emitted a PsdBevel widget
    mutable bool m_needsBevelWidget = false;
};

Q_DECLARE_METATYPE(QPsdExporterFlutterPlugin::Element)

QByteArray QPsdExporterFlutterPlugin::indentString(int level)
{
    return QByteArray(level * 2, ' ');
}

QString QPsdExporterFlutterPlugin::flutterBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Mode::Darken: return "BlendMode.darken"_L1;
    case QPsdBlend::Mode::Multiply: return "BlendMode.multiply"_L1;
    case QPsdBlend::Mode::ColorBurn: return "BlendMode.colorBurn"_L1;
    case QPsdBlend::Mode::Lighten: return "BlendMode.lighten"_L1;
    case QPsdBlend::Mode::Screen: return "BlendMode.screen"_L1;
    case QPsdBlend::Mode::ColorDodge: return "BlendMode.colorDodge"_L1;
    case QPsdBlend::Mode::LinearDodge: return "BlendMode.plus"_L1;
    case QPsdBlend::Mode::Overlay: return "BlendMode.overlay"_L1;
    case QPsdBlend::Mode::SoftLight: return "BlendMode.softLight"_L1;
    case QPsdBlend::Mode::HardLight: return "BlendMode.hardLight"_L1;
    case QPsdBlend::Mode::Difference: return "BlendMode.difference"_L1;
    case QPsdBlend::Mode::Exclusion: return "BlendMode.exclusion"_L1;
    case QPsdBlend::Mode::Hue: return "BlendMode.hue"_L1;
    case QPsdBlend::Mode::Saturation: return "BlendMode.saturation"_L1;
    case QPsdBlend::Mode::Color: return "BlendMode.color"_L1;
    case QPsdBlend::Mode::Luminosity: return "BlendMode.luminosity"_L1;
    default: return QString();
    }
}

int QPsdExporterFlutterPlugin::shaderBlendMode(QPsdBlend::Mode mode)
{
    switch (mode) {
    case QPsdBlend::Mode::LinearBurn: return 11;
    case QPsdBlend::Mode::VividLight: return 13;
    case QPsdBlend::Mode::LinearLight: return 14;
    case QPsdBlend::Mode::PinLight: return 15;
    case QPsdBlend::Mode::HardMix: return 16;
    case QPsdBlend::Mode::Subtract: return 17;
    case QPsdBlend::Mode::Divide: return 18;
    case QPsdBlend::Mode::DarkerColor: return 19;
    case QPsdBlend::Mode::LighterColor: return 20;
    case QPsdBlend::Mode::Dissolve: return 25;
    default: return -1;
    }
}

QList<QPsdBlend::Mode> QPsdExporterFlutterPlugin::nativeBlendModes()
{
    return { QPsdBlend::Mode::Darken, QPsdBlend::Mode::Multiply, QPsdBlend::Mode::ColorBurn,
             QPsdBlend::Mode::Lighten, QPsdBlend::Mode::Screen, QPsdBlend::Mode::ColorDodge,
             QPsdBlend::Mode::LinearDodge, QPsdBlend::Mode::Overlay, QPsdBlend::Mode::SoftLight,
             QPsdBlend::Mode::HardLight, QPsdBlend::Mode::Difference, QPsdBlend::Mode::Exclusion,
             QPsdBlend::Mode::Hue, QPsdBlend::Mode::Saturation, QPsdBlend::Mode::Color,
             QPsdBlend::Mode::Luminosity };
}

QString QPsdExporterFlutterPlugin::valueAsText(QVariant value)
{
    QString valueAsText;
    switch (value.typeId()) {
    case QMetaType::QString:
        valueAsText = value.toString();
        break;
    case QMetaType::Int:
        valueAsText = QString::number(value.toInt());
        break;
    case QMetaType::Float:
        valueAsText = QString::number(value.toFloat());
        break;
    case QMetaType::Double:
        valueAsText = QString::number(value.toDouble());
        break;
    case QMetaType::Bool:
        valueAsText = value.toBool() ? "true" : "false";
        break;
    default:
        qFatal() << value.typeName() << "is not supported";
    }
    return valueAsText;
}

QString QPsdExporterFlutterPlugin::imagePath(const QString &name)
{
    return "assets/images/" + name;
}

QString QPsdExporterFlutterPlugin::colorValue(const QColor &color)
{
    return u"Color.fromARGB(%1, %2, %3, %4)"_s.arg(color.alpha()).arg(color.red()).arg(color.green()).arg(color.blue());
}

bool QPsdExporterFlutterPlugin::saveStaticFile(const QString &name) const
{
    QFile src(":/flutter/%1"_L1.arg(name));
    return src.copy(dir.absoluteFilePath(name));
}

bool QPsdExporterFlutterPlugin::traverseVariant(QTextStream &out, const QVariant &value, int level, bool skipFirstIndent) const
{
    if (!skipFirstIndent) {
        out << indentString(level);
    }

    switch (value.typeId()) {
    case QMetaType::QString:
        out << value.toString();
        break;
    case QMetaType::Int:
        out << QString::number(value.toInt());
        break;
    case QMetaType::Float:
        out << QString::number(value.toFloat());
        break;
    case QMetaType::Double:
        out << QString::number(value.toDouble());
        break;
    case QMetaType::Bool:
        out << (value.toBool() ? "true" : "false");
        break;
    case QMetaType::QStringList: {
        bool first = true;
        for (const auto &l : value.value<QStringList>()) {
            if (first) {
                first = false;
            } else {
                out << Qt::endl << indentString(level);
            }
            out << l;
        }
        break; }
    case QMetaType::QVariantList:
        out << "[\n";
        for (const auto &item : value.value<QVariantList>()) {
            traverseVariant(out, item, level + 1, false);
            out << ",\n";
        }
        out << indentString(level) << "]";
        break;
    default:
        if (value.typeId() == qMetaTypeId<Element>()) {
            Element elem = value.value<Element>();
            traverseElement(out, &elem, level, true);
            break;
        }
        qFatal() << value.typeName() << "is not supported";
    }

    return true;
}

bool QPsdExporterFlutterPlugin::traverseElement(QTextStream &out, const Element *element, int level, bool skipFirstIndent) const
{
    if (!skipFirstIndent) {
        out << indentString(level);
    }

    out << element->type << "(\n";
    level++;

    if (element->noNamedParam.typeId() == qMetaTypeId<Element>()) {
        // e.g. the TextSpan of Text.rich
        const Element param = element->noNamedParam.value<Element>();
        out << indentString(level);
        traverseElement(out, &param, level, true);
        out << ",\n";
    } else if (element->noNamedParam.isValid() && element->noNamedParam.typeId() != QMetaType::Void) {
        out << indentString(level) << valueAsText(element->noNamedParam) << ", \n";
    }

    auto keys = element->properties.keys();
    QList<QString> elementKeys;
    std::sort(keys.begin(), keys.end(), std::less<QString>());
    keys.removeAll("child"_L1);
    keys.removeAll("children"_L1);
    for (const auto &key : keys) {
        const auto value = element->properties.value(key);

        if (value.typeId() == qMetaTypeId<Element>()) {
            elementKeys.append(key);
        } else {
            out << indentString(level) << key << ": ";
            traverseVariant(out, value, level, true);
            out << ",\n";
        }
    }

    for (const auto &key : elementKeys) {
        const auto value = element->properties.value(key);

        Element elem = value.value<Element>();
        out << indentString(level) << key << ": ";

        traverseElement(out, &elem, level, true);
        out << ",\n";
    }

    if (element->properties.contains("child")) {
        out << indentString(level) << "child: ";

        const auto value = element->properties.value("child");
        Element elem = value.value<Element>();

        traverseElement(out, &elem, level, true);
        out << ",\n";
    }

    if (!element->children.isEmpty()) {
        out << indentString(level) << "children: [\n";

        for (auto &child : element->children) {
            traverseElement(out, &child, level + 1, false);
            out << ",\n";
        }

        out << indentString(level) << "],\n";
    }

    level--;
    out << indentString(level) << ")";
    return true;
}

bool QPsdExporterFlutterPlugin::saveTo(const QString &baseName, Element *element, const ImportData &imports, const ExportData &exports) const
{
    QFile file(dir.absoluteFilePath(toSnakeCase(baseName) + ".dart"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream out(&file);

    writeLicenseHeader(out);

    auto importValues = imports.values();
    if (m_needsLayerEffectWidget) {
        for (const auto &needed : { "package:flutter/rendering.dart"_L1, "dart:ui as ui"_L1 }) {
            if (!imports.contains(needed))
                importValues.append(needed);
        }
    }
    std::sort(importValues.begin(), importValues.end(), std::less<QString>());
    for (const auto &import : importValues) {
        // "<uri> <clause>", e.g. "dart:ui as ui", keeps its clause outside the quotes
        const qsizetype space = import.indexOf(u' ');
        if (space > 0)
            out << "import '" << import.left(space) << "'" << import.mid(space) << ";\n";
        else
            out << "import '" << import << "';\n";
    }

    auto exportKeys = exports.keys();
    std::sort(exportKeys.begin(), exportKeys.end(), std::less<QString>());
    out << "\n";
    out << "class " << element->type << " extends StatelessWidget {\n";
    out << indentString(1);
    if (exportKeys.size() == 0) {
        out << "const ";
    }
    out << element->type << "({super.key";

    QString properties;
    QTextStream propStream(&properties);
    for (const auto &key : exportKeys) {
        const PropertyInfo &prop = exports.value(key);
        const auto defValue = prop.defaultValue();
        if (defValue.isEmpty()) {
            out << ", required this." << key;
        } else {
            out << ", this." << key << " = " << defValue;
        }
        propStream << indentString(1) << prop.type << " " << key << ";\n";
    }

    out << "});\n";
    out << "\n";

    if (exportKeys.size() > 0) {
        out << properties;
        out << "\n";
    }

    out << indentString(1) << "@override\n";
    out << indentString(1) << "Widget build(BuildContext context) {\n";
    out << indentString(2) << "return ";

    auto child = element->properties.value("child");
    auto typeId = qMetaTypeId<Element>();
    if (child.typeId() == typeId) {
        Element elem = child.value<Element>();
        traverseElement(out, &elem, 2, true);
    }
    out << ";\n";
    out << indentString(1) << "}\n";
    out << "}\n";

    if (m_needsBlendWidget) {
        out << R"(
// Composites its child against the backdrop with a Photoshop blend mode. The
// saveLayer has no bounds: they would crop what the child paints outside its
// box, e.g. a drop shadow
class PsdNativeBlend extends SingleChildRenderObjectWidget {
  const PsdNativeBlend({super.key, required this.blendMode, this.opacity = 1.0, super.child});

  final BlendMode blendMode;
  final double opacity;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdNativeBlendRender(blendMode, opacity);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdNativeBlendRender renderObject) {
    renderObject.blendMode = blendMode;
    renderObject.opacity = opacity;
  }
}

class _PsdNativeBlendRender extends RenderProxyBox {
  _PsdNativeBlendRender(this._blendMode, this._opacity);

  double _opacity;
  set opacity(double value) {
    if (value == _opacity) return;
    _opacity = value;
    markNeedsPaint();
  }

  BlendMode _blendMode;
  set blendMode(BlendMode value) {
    if (value == _blendMode) return;
    _blendMode = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    context.canvas
        .saveLayer(null, Paint()
          ..blendMode = _blendMode
          ..color = Color.fromRGBO(0, 0, 0, _opacity));
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
)";
    }

    if (m_needsLayerEffectWidget) {
        out << R"(
// Paints its child in a layer of its own, composited against the backdrop
// with the Paint's blend mode, opacity, colour filter and image filter. All
// of them act in the one saveLayer, so the child must paint on the canvas
// (no ColorFiltered, ImageFiltered or Opacity inside: their compositing
// layers would escape the saveLayer). Only a colour filter bounds the layer,
// since it can also paint where the child is transparent; otherwise what the
// child paints outside its box (a blur, a drop shadow) stays visible
class PsdLayerEffect extends SingleChildRenderObjectWidget {
  const PsdLayerEffect({super.key, this.blendMode = BlendMode.srcOver, this.opacity = 1.0,
      this.colorFilter, this.imageFilter, super.child});

  final BlendMode blendMode;
  final double opacity;
  final ColorFilter? colorFilter;
  final ui.ImageFilter? imageFilter;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdLayerEffectRender(blendMode, opacity, colorFilter, imageFilter);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdLayerEffectRender renderObject) {
    renderObject
      ..blendMode = blendMode
      ..opacity = opacity
      ..colorFilter = colorFilter
      ..imageFilter = imageFilter
      ..markNeedsPaint();
  }
}

class _PsdLayerEffectRender extends RenderProxyBox {
  _PsdLayerEffectRender(this.blendMode, this.opacity, this.colorFilter, this.imageFilter);

  BlendMode blendMode;
  double opacity;
  ColorFilter? colorFilter;
  ui.ImageFilter? imageFilter;

  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    final paint = Paint()
      ..blendMode = blendMode
      ..color = Color.fromRGBO(0, 0, 0, opacity);
    if (colorFilter != null) paint.colorFilter = colorFilter;
    if (imageFilter != null) paint.imageFilter = imageFilter;
    context.canvas.saveLayer(colorFilter != null ? offset & size : null, paint);
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
)";
    }

    if (m_needsClipWidget) {
        out << R"(
// A clipping group: the base layer and the layers clipped to it are painted
// in an isolated layer so the clipped content can only land on the base
class PsdClipGroup extends SingleChildRenderObjectWidget {
  const PsdClipGroup({super.key, super.child});

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdClipLayerRender(BlendMode.srcOver);
}

// Paints its child only where the backdrop (the base layer) has alpha. The
// clipped layer's opacity is applied here: an Opacity widget would composite
// outside this saveLayer and escape the clip
class PsdClipped extends SingleChildRenderObjectWidget {
  const PsdClipped({super.key, this.opacity = 1.0, super.child});

  final double opacity;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdClipLayerRender(BlendMode.srcATop, opacity);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdClipLayerRender renderObject) {
    renderObject.opacity = opacity;
  }
}

class _PsdClipLayerRender extends RenderProxyBox {
  _PsdClipLayerRender(this._blendMode, [this._opacity = 1.0]);

  final BlendMode _blendMode;

  double _opacity;
  set opacity(double value) {
    if (value == _opacity) return;
    _opacity = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    context.canvas
        .saveLayer(null, Paint()
          ..blendMode = _blendMode
          ..color = Color.fromRGBO(0, 0, 0, _opacity));
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}
)";
    }

    if (m_needsMaskWidget) {
        out << R"(
// A layer with a raster layer mask: its content and the PsdMaskApply that
// carries the mask are painted in an isolated layer, so the mask only cuts
// this layer and never the backdrop
class PsdMaskGroup extends SingleChildRenderObjectWidget {
  const PsdMaskGroup({super.key, super.child});

  @override
  RenderObject createRenderObject(BuildContext context) => _PsdMaskGroupRender();
}

class _PsdMaskGroupRender extends RenderProxyBox {
  @override
  void paint(PaintingContext context, Offset offset) {
    if (child == null) return;
    context.canvas.saveLayer(null, Paint());
    context.paintChild(child!, offset);
    context.canvas.restore();
  }
}

// The layer mask: keeps what is painted before it in the PsdMaskGroup by the
// alpha of its child (the mask image, laid out on the mask's rect) and by
// `outside` (the mask's default colour) everywhere else
class PsdMaskApply extends SingleChildRenderObjectWidget {
  const PsdMaskApply({super.key, this.outside = 0.0, super.child});

  final double outside;

  @override
  RenderObject createRenderObject(BuildContext context) =>
      _PsdMaskApplyRender(outside);

  @override
  void updateRenderObject(
      BuildContext context, covariant _PsdMaskApplyRender renderObject) {
    renderObject.outside = outside;
  }
}

class _PsdMaskApplyRender extends RenderProxyBox {
  _PsdMaskApplyRender(this._outside);

  double _outside;
  set outside(double value) {
    if (value == _outside) return;
    _outside = value;
    markNeedsPaint();
  }

  @override
  void paint(PaintingContext context, Offset offset) {
    final canvas = context.canvas;
    canvas.saveLayer(null, Paint()..blendMode = BlendMode.dstIn);
    if (_outside > 0) {
      canvas.drawPaint(Paint()..color = Color.fromRGBO(0, 0, 0, _outside));
      canvas.drawRect(offset & size, Paint()..blendMode = BlendMode.clear);
    }
    if (child != null) context.paintChild(child!, offset);
    canvas.restore();
  }
}
)";
    }
    return true;
}

bool QPsdExporterFlutterPlugin::outputRectProp(const QRectF &rect, Element *element, bool skipEmpty, bool outputPos) const
{
    if (outputPos) {
        element->properties.insert("left", rect.x() * horizontalScale);
        element->properties.insert("top", rect.y() * verticalScale);
    }
    if (rect.isEmpty() && skipEmpty)
        return true;
    element->properties.insert("width", rect.width() * horizontalScale);
    element->properties.insert("height", rect.height() * verticalScale);
    return true;
}

bool QPsdExporterFlutterPlugin::outputPositioned(const QModelIndex &index, Element *element) const
{
    const auto *item = model()->layerItem(index);
    QRect rect = item->rect();
    if (makeCompact) {
        rect = indexRectMap.value(index);
    }
    if (model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        auto parentIndex = indexMergeMap.key(index);
        while (parentIndex.isValid()) {
            const auto *parent = model()->layerItem(parentIndex);
            rect.translate(-parent->rect().topLeft());
            parentIndex = model()->parent(parentIndex);
        }
    }
    if (rect.isEmpty()) {
        return false;
    } else {
        element->type = "Positioned";
        outputRectProp(rect, element, false, true);
    }

    //TODO QPsdSofiEffect support

    //TODO vectorMask support

    //TODO dropShadow support

    return true;
}

namespace {
bool isRotatedText(const QPsdTextLayerItem *text)
{
    return qAbs(text->rotationAngle()) > 0.01;
}

int rotatedFirstAlignment(const QPsdTextLayerItem *text)
{
    const auto runs = text->runs();
    return runs.isEmpty() ? int(Qt::AlignLeft) : int(runs.first().alignment & Qt::AlignHorizontal_Mask);
}

// Vertical point text (Photoshop's vertical type tool). Vertical paragraph
// (box) text is not handled yet.
bool isVerticalText(const QPsdTextLayerItem *text)
{
    return text->orientation() == Qt::Vertical
        && text->textType() != QPsdTextLayerItem::TextType::ParagraphText;
}

// Half the cap height of `font` at `pixelSize`: Photoshop centres the cap
// height of vertical Latin text on the column's centre line, the text
// origin's x (as QPsdTextItem draws psd-zoo text/vertical)
qreal halfCapHeight(const QFont &font, qreal pixelSize)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (pixelSize <= 0 || !raw.isValid() || raw.unitsPerEm() <= 0)
        return 0;
    const QByteArray os2 = raw.fontTable("OS/2");
    if (os2.size() >= 90 && qFromBigEndian<quint16>(os2.constData()) >= 2) {
        const qint16 capHeight = qFromBigEndian<qint16>(os2.constData() + 88);
        if (capHeight > 0)
            return capHeight * pixelSize / raw.unitsPerEm() / 2;
    }
    raw.setPixelSize(pixelSize);
    return raw.capHeight() / 2;
}
} // namespace

// Photoshop's Faux Bold also widens every glyph advance by this fraction of
// the font size (FauxBoldAdvanceFactor in src/psdwidget/qpsdtextitem.cpp,
// measured from the Photoshop pixels of text/faux_bold.psd)
static constexpr qreal fauxBoldAdvanceRatio = 0.0267;

// Letter spacing of a run in document pixels: its tracking (snapped to 1/1000
// em, as Photoshop stores it) plus the wider advances of faux bold
static qreal runLetterSpacing(const QPsdTextLayerItem::Run &run)
{
    const qreal fontSize = run.font.pointSizeF();
    qreal ls = 0;
    if (run.font.letterSpacingType() == QFont::AbsoluteSpacing) {
        ls = run.font.letterSpacing();
        if (fontSize > 0)
            ls = std::round(ls / fontSize * 1000.0) * fontSize / 1000.0;
        if (qAbs(ls) <= 0.01)
            ls = 0;
    }
    if (run.fauxBold && fontSize > 0)
        ls += fauxBoldAdvanceRatio * fontSize;
    return ls;
}

bool QPsdExporterFlutterPlugin::outputPositionedTextBounds(const QModelIndex &index, Element *element) const
{
    const auto *item = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(index));
    // Warped text is laid out unwarped (outputText reports the warp)
    QRectF rect = computeTextBounds(item);
    // Place the first baseline where Photoshop has it
    rect.translate(0, textTopShift(item));
    // Baseline shift (positive = up) when every run has the same
    {
        const auto runs = item->runs();
        if (!runs.isEmpty()) {
            const qreal shift = runs.first().baselineShift;
            const bool same = std::all_of(runs.cbegin(), runs.cend(), [shift](const QPsdTextLayerItem::Run &run) {
                return qFuzzyCompare(run.baselineShift + 1, shift + 1);
            });
            if (same)
                rect.translate(0, -shift);
        }
    }
    // Rotated text: place the unrotated text frame so the text origin (the
    // start of the first baseline) is where Photoshop has it; the Text is
    // rotated about that point (see outputText)
    if (isRotatedText(item)) {
        const qreal originX = item->textOrigin().x();
        switch (static_cast<Qt::Alignment>(rotatedFirstAlignment(item))) {
        case Qt::AlignHCenter: rect.moveLeft(originX - rect.width() / 2.0); break;
        case Qt::AlignRight: rect.moveLeft(originX - rect.width()); break;
        default: rect.moveLeft(originX); break;
        }
    }
    // SkParagraph puts half of the letter spacing before each glyph, so
    // tracked text starts letterSpacing / 2 to the right of its frame
    if (const auto runs = item->runs(); !runs.isEmpty()) {
        const qreal ls = runLetterSpacing(runs.first());
        if (ls != 0)
            rect.translate(-ls / 2.0, 0);
    }
    // Vertical text: the box of the column, with the horizontal line
    // turned into it by a RotatedBox (see outputText)
    if (isVerticalText(item))
        rect = verticalTextBox(item);
    if (model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Merged) {
        auto parentIndex = indexMergeMap.key(index);
        while (parentIndex.isValid()) {
            const auto *parent = model()->layerItem(parentIndex);
            rect.translate(-parent->rect().topLeft());
            parentIndex = model()->parent(parentIndex);
        }
    }
    if (rect.isEmpty()) {
        return false;
    } else {
        element->type = "Positioned";
        outputRectProp(rect, element, false, true);
    }

    return true;
}

bool QPsdExporterFlutterPlugin::outputFolder(const QModelIndex &folderIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *folder = dynamic_cast<const QPsdFolderLayerItem *>(model()->layerItem(folderIndex));
    element->type = "Container";

    //TODO don't need Stack widget if chidlen.size() == 1
    Element stackElement;
    stackElement.type = "Stack";
    for (int i = model()->rowCount(folderIndex) - 1; i >= 0; i--) {
        QModelIndex childIndex = model()->index(i, 0, folderIndex);
        if (!traverseTree(childIndex, &stackElement, imports, exports, std::nullopt))
            return false;
    }

    const QRect artboard = folder->artboardRect();
    if (artboard.isEmpty()) {
        element->properties.insert("child", QVariant::fromValue(stackElement));
        return true;
    }

    // An artboard is a rectangle of the canvas: Photoshop paints its
    // background there, under its contents, and clips the contents to it
    // (as QPsdFolderItem/QPsdScene do). The children stay in canvas
    // coordinates, so the artboard box draws a canvas-sized Stack shifted
    // back by the artboard's position:
    //   Container > Stack > Positioned(artboard) > ClipRect
    //     > Container(background) > Transform.translate(-artboard origin)
    //     > OverflowBox(canvas) > Stack(children)
    // The folder element itself stays a non-positioned Container so the
    // Opacity/Visibility wrappers of traverseTree() can enclose it.
    const QSize canvas = canvasSize();
    stackElement.properties.insert("clipBehavior"_L1, "Clip.none"_L1);

    Element overflow;
    overflow.type = "OverflowBox"_L1;
    overflow.properties.insert("alignment"_L1, "Alignment.topLeft"_L1);
    overflow.properties.insert("minWidth"_L1, canvas.width() * horizontalScale);
    overflow.properties.insert("maxWidth"_L1, canvas.width() * horizontalScale);
    overflow.properties.insert("minHeight"_L1, canvas.height() * verticalScale);
    overflow.properties.insert("maxHeight"_L1, canvas.height() * verticalScale);
    overflow.properties.insert("child"_L1, QVariant::fromValue(stackElement));

    Element translate;
    translate.type = "Transform.translate"_L1;
    translate.properties.insert("offset"_L1, u"Offset(%1, %2)"_s
                                                .arg(-artboard.x() * horizontalScale)
                                                .arg(-artboard.y() * verticalScale));
    translate.properties.insert("child"_L1, QVariant::fromValue(overflow));

    Element background;
    background.type = "Container"_L1;
    if (folder->artboardBackground().isValid() && folder->artboardBackground().alpha() > 0)
        background.properties.insert("color"_L1, colorValue(folder->artboardBackground()));
    background.properties.insert("child"_L1, QVariant::fromValue(translate));

    Element clip;
    clip.type = "ClipRect"_L1;
    clip.properties.insert("child"_L1, QVariant::fromValue(background));

    Element positioned;
    positioned.type = "Positioned"_L1;
    outputRectProp(artboard, &positioned, false, true);
    positioned.properties.insert("child"_L1, QVariant::fromValue(clip));

    Element board;
    board.type = "Stack"_L1;
    board.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    board.children.append(positioned);
    element->properties.insert("child", QVariant::fromValue(board));

    return true;
}

QString QPsdExporterFlutterPlugin::dartString(const QString &text)
{
    QString escaped;
    escaped.reserve(text.size() + 2);
    escaped += u'"';
    for (const QChar c : text) {
        switch (c.unicode()) {
        case u'\\': escaped += "\\\\"_L1; break;
        case u'"': escaped += "\\\""_L1; break;
        case u'$': escaped += "\\$"_L1; break;
        case u'\n': escaped += "\\n"_L1; break;
        case u'\r': escaped += "\\r"_L1; break;
        case u'\t': escaped += "\\t"_L1; break;
        default:
            if (c.unicode() < 0x20)
                escaped += u"\\u{%1}"_s.arg(uint(c.unicode()), 0, 16);
            else
                escaped += c;
        }
    }
    escaped += u'"';
    return escaped;
}

namespace {
// Units per em from the head table: QRawFont::unitsPerEm() reports the strike
// size for bitmap fonts (109 for Noto Color Emoji, whose head table says 2048)
qreal headUnitsPerEm(const QRawFont &raw)
{
    const QByteArray head = raw.fontTable("head");
    if (head.size() >= 20) {
        const quint16 units = qFromBigEndian<quint16>(head.constData() + 18);
        if (units > 0)
            return units;
    }
    return raw.unitsPerEm();
}

// Ascent Flutter lays the first line out with. Skia takes it from the hhea
// table (FreeType's face ascender) unless the OS/2 table sets
// USE_TYPO_METRICS, while Qt may use the OS/2 values, which differ by more
// than 10% of the font size for fonts like Roboto.
qreal flutterAscent(const QFont &font, qreal pixelSize)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (pixelSize <= 0 || !raw.isValid() || raw.unitsPerEm() <= 0)
        return -1;
    const qreal scale = pixelSize / headUnitsPerEm(raw);
    auto int16At = [](const QByteArray &table, int offset) -> std::optional<qint16> {
        if (table.size() < offset + 2)
            return std::nullopt;
        return qFromBigEndian<qint16>(table.constData() + offset);
    };
    const QByteArray os2 = raw.fontTable("OS/2");
    const auto fsSelection = int16At(os2, 62);
    const auto typoAscender = int16At(os2, 68);
    if (fsSelection && typoAscender && (quint16(*fsSelection) & 0x80))
        return *typoAscender * scale;
    const auto hheaAscender = int16At(raw.fontTable("hhea"), 4);
    if (hheaAscender && *hheaAscender != 0)
        return *hheaAscender * scale;
    if (typoAscender && *typoAscender != 0)
        return *typoAscender * scale;
    raw.setPixelSize(pixelSize);
    return raw.ascent();
}

// Height of the ascenders (the "d" glyph, or the cap height without one),
// measured at one unit per pixel so grid fitting does not round it
qreal ascenderHeight(const QFont &font, qreal pixelSize)
{
    QRawFont raw = QRawFont::fromFont(font);
    if (pixelSize <= 0 || !raw.isValid() || raw.unitsPerEm() <= 0)
        return -1;
    const qreal units = headUnitsPerEm(raw);
    raw.setPixelSize(units);
    const qreal scale = pixelSize / units;
    const QList<quint32> glyphs = raw.glyphIndexesForString(u"d"_s);
    qreal height = -1;
    if (glyphs.size() == 1 && glyphs.first() != 0)
        height = -raw.boundingRect(glyphs.first()).top() * scale;
    if (height <= 0)
        height = raw.capHeight() * scale;
    return height;
}

// Largest Flutter ascent and ascender height of the runs on the first line
std::pair<qreal, qreal> firstLineMetrics(const QPsdTextLayerItem *text)
{
    qreal ascent = -1;
    qreal ascender = -1;
    bool started = false;
    for (const auto &run : text->runs()) {
        const QString runText = started ? run.text : run.text.trimmed();
        if (runText.isEmpty() && !started)
            continue;
        started = true;
        const qreal size = run.font.pointSizeF();
        ascent = std::max(ascent, flutterAscent(run.font, size));
        ascender = std::max(ascender, ascenderHeight(run.font, size));
        if (runText.contains(u'\n'))
            break;
    }
    return { ascent, ascender };
}
} // namespace

qreal QPsdExporterFlutterPlugin::firstBaselineOffset(const QPsdTextLayerItem *text)
{
    return firstLineMetrics(text).first;
}

qreal QPsdExporterFlutterPlugin::textTopShift(const QPsdTextLayerItem *text)
{
    // Flutter puts the first baseline one ascent below the top of the Text
    const auto [ascent, ascender] = firstLineMetrics(text);
    if (ascent <= 0)
        return 0;
    // Photoshop puts that of paragraph (box) text one ascender height below
    // the box top: ascenders touch the top edge
    if (text->textType() == QPsdTextLayerItem::TextType::ParagraphText)
        return ascender > 0 ? ascender - ascent : 0;
    // and that of point text at the text origin
    return text->textOrigin().y() - ascent - computeTextBounds(text).y();
}

QRectF QPsdExporterFlutterPlugin::verticalTextBox(const QPsdTextLayerItem *text)
{
    // Photoshop sets each line as a column running down from the text
    // origin, the Latin glyphs turned 90 degrees clockwise (their tops face
    // right), the cap height centred on the origin's x. Further lines are
    // further columns to the left, one leading apart. Left, centre and
    // right alignment of the line are top, centre and bottom alignment of
    // the column, about the origin's y.
    const auto runs = text->runs();
    QString fullText;
    const QPsdTextLayerItem::Run *first = nullptr;
    for (const auto &run : runs) {
        fullText += run.text;
        if (!first && !run.text.trimmed().isEmpty())
            first = &run;
    }
    if (!first && !runs.isEmpty())
        first = &runs.first();
    if (!first)
        return text->bounds();
    const qreal size = first->font.pointSizeF();
    const qreal ascent = std::max(0.0, firstBaselineOffset(text));
    const int lineCount = fullText.trimmed().count(u'\n') + 1;
    qreal leading = first->lineHeight;
    if (leading <= 0)
        leading = (first->autoLeading > 0 ? first->autoLeading : 1.2) * size;

    // Baseline shift (positive = up, which is right in a column) when every
    // run has the same
    qreal shift = first->baselineShift;
    for (const auto &run : runs) {
        if (!qFuzzyCompare(run.baselineShift + 1, shift + 1))
            shift = 0;
    }
    const QPointF origin = text->textOrigin();
    const qreal baselineX = origin.x() - halfCapHeight(first->font, size) + shift;

    // Along the column: Photoshop's extent of the text, the long side of
    // its bounds
    const QRectF bounds = text->bounds();
    const qreal length = std::max(bounds.width(), bounds.height());
    qreal top = origin.y();
    switch (static_cast<Qt::Alignment>(first->alignment & Qt::AlignHorizontal_Mask)) {
    case Qt::AlignHCenter: top -= length / 2.0; break;
    case Qt::AlignRight: top -= length; break;
    default: break;
    }
    // Across it: from the last column's baseline to the first column's
    // ascent line. The descenders of the last column fall outside the box
    // (the Text overflows it, as it does horizontally)
    const qreal left = baselineX - (lineCount - 1) * leading;
    return QRectF(left, top, baselineX + ascent - left, length);
}

// Text with a horizontal or vertical scale is set at the larger scale times
// the font size, and shrunk along the other axis by a Transform (see
// outputText): Flutter rounds glyph advances to whole pixels, which a
// Transform on text at the nominal size would magnify. 1 when the runs
// differ in scale or none is set.
static qreal textScaleFont(const QPsdTextLayerItem *text)
{
    if (!text)
        return 1;
    const auto runs = text->runs();
    if (runs.isEmpty())
        return 1;
    const qreal sx = runs.first().horizontalScale;
    const qreal sy = runs.first().verticalScale;
    for (const auto &run : runs) {
        if (!qFuzzyCompare(run.horizontalScale, sx) || !qFuzzyCompare(run.verticalScale, sy))
            return 1;
    }
    if (sx <= 0 || sy <= 0)
        return 1;
    return std::max(sx, sy);
}

// Extra stem width of Photoshop's Faux Bold, as a fraction of the font size
// (fitted to the Image Data of text/faux_bold.psd)
static constexpr qreal fauxBoldStemRatio = 0.017;

QPsdExporterFlutterPlugin::Element QPsdExporterFlutterPlugin::textStyle(const QPsdTextLayerItem::Run &run, const QPsdTextLayerItem *text) const
{
    Element style;
    style.type = "TextStyle";
    const qreal fontSize = run.font.pointSizeF();
    const qreal scaleFont = textScaleFont(text);
    style.properties.insert("fontFamily", dartString(run.font.family()));
    style.properties.insert("fontSize", fontSize * fontScaleFactor * scaleFont);
    // Emoji code points have no glyph in the text's own family
    for (const char32_t c : run.text.toUcs4()) {
        if ((c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF)) {
            style.properties.insert("fontFamilyFallback", "['Noto Color Emoji']"_L1);
            break;
        }
    }

    // QFont weights are CSS weights (100-900) as are Flutter's. Photoshop's
    // Faux Bold only thickens the regular face, which is drawn below with
    // same-colour shadow copies rather than by asking for the Bold face.
    int weight = run.font.weight();
    if (weight <= 0)
        weight = QFont::Normal;
    weight = std::clamp((weight + 50) / 100 * 100, 100, 900);
    style.properties.insert("fontWeight", u"FontWeight.w%1"_s.arg(weight));
    style.properties.insert("fontVariations", u"[FontVariation.weight(%1)]"_s.arg(weight));
    // Flutter slants the face when the family has no italic
    if (run.font.italic() || run.fauxItalic)
        style.properties.insert("fontStyle", "FontStyle.italic"_L1);
    // Fonts without small capitals get them synthesised in outputText()
    // All Caps: Photoshop also turns on the font's capital spacing (cpsp),
    // a positioning feature that fonts without it ignore
    QStringList fontFeatures;
    if (run.fontCaps == 1 && QtPsdGui::fontFeatureSubstitutesGlyphs(run.font, run.text, "smcp"))
        fontFeatures << u"FontFeature.enable('smcp')"_s;
    if (run.fontCaps == 2)
        fontFeatures << u"FontFeature.enable('cpsp')"_s;
    if (!fontFeatures.isEmpty())
        style.properties.insert("fontFeatures", u"[%1]"_s.arg(fontFeatures.join(u", "_s)));

    QColor textColor = run.color;
    if (text) {
        // Photoshop's Color Overlay (normal blend) recolours the glyphs
        for (const auto &effect : text->effects()) {
            if (!effect.canConvert<QPsdSofiEffect>())
                continue;
            const auto sofi = effect.value<QPsdSofiEffect>();
            if (sofi.blendMode() != QPsdBlend::Mode::Normal)
                continue;
            const QColor overlay(sofi.nativeColor());
            const qreal a = sofi.opacity() / 255.0;
            textColor = QColor::fromRgbF(overlay.redF() * a + textColor.redF() * (1 - a),
                                         overlay.greenF() * a + textColor.greenF() * (1 - a),
                                         overlay.blueF() * a + textColor.blueF() * (1 - a),
                                         textColor.alphaF());
        }
        // Photoshop's Drop Shadow
        if (const auto shadow = parseDropShadow(text->dropShadow())) {
            const QPointF offset = dropShadowOffset(*shadow, true);
            Element s;
            s.type = "Shadow";
            s.properties.insert("color", colorValue(shadow->color));
            s.properties.insert("offset", u"Offset(%1, %2)"_s
                .arg(offset.x() * horizontalScale).arg(offset.y() * verticalScale));
            s.properties.insert("blurRadius", shadow->blur * horizontalScale);
            style.properties.insert("shadows", QVariantList { QVariant::fromValue(s) });
        }
    }
    style.properties.insert("color", colorValue(textColor));
    if (run.fauxBold) {
        // Synthetic emboldening: copies of the glyphs shifted sideways and
        // up/down thicken stems and horizontal strokes alike, by fauxBoldStemRatio of the font size
        const qreal d = fontSize * fontScaleFactor * scaleFont * fauxBoldStemRatio / 2;
        QVariantList shadows = style.properties.value("shadows").toList();
        for (const QPointF o : { QPointF(-d, 0), QPointF(d, 0), QPointF(0, -d), QPointF(0, d), QPointF(-d, -d), QPointF(d, -d), QPointF(-d, d), QPointF(d, d) }) {
            Element s;
            s.type = "Shadow";
            s.properties.insert("color", colorValue(textColor));
            s.properties.insert("offset", u"Offset(%1, %2)"_s.arg(o.x()).arg(o.y()));
            s.properties.insert("blurRadius", 0);
            shadows.prepend(QVariant::fromValue(s));
        }
        style.properties.insert("shadows", shadows);
    }
    if (run.underline && run.strikethrough)
        style.properties.insert("decoration", "TextDecoration.combine([TextDecoration.underline, TextDecoration.lineThrough])"_L1);
    else if (run.underline)
        style.properties.insert("decoration", "TextDecoration.underline"_L1);
    else if (run.strikethrough)
        style.properties.insert("decoration", "TextDecoration.lineThrough"_L1);

    // Same reading of the font's letter spacing as the Slint exporter
    if (run.font.letterSpacingType() == QFont::PercentageSpacing) {
        const qreal ls = run.font.letterSpacing();
        qreal spacing = 0;
        if (ls > 0.01 && qAbs(ls - 100.0) > 0.01)
            spacing = (ls - 100.0) / 100.0 * fontSize;
        if (run.fauxBold)
            spacing += fauxBoldAdvanceRatio * fontSize;
        if (spacing != 0)
            style.properties.insert("letterSpacing", spacing * fontScaleFactor * scaleFont);
    } else if (const qreal ls = runLetterSpacing(run); ls != 0) {
        style.properties.insert("letterSpacing", ls * fontScaleFactor * scaleFont);
    }

    // Line advance: the leading set in Photoshop, or the paragraph's auto
    // leading ratio times the font size. Without a height, Flutter would
    // use the font's own line height.
    if (fontSize > 0) {
        if (run.lineHeight > 0)
            style.properties.insert("height", run.lineHeight / fontSize);
        else if (run.autoLeading > 0)
            style.properties.insert("height", run.autoLeading);
    }
    return style;
}

bool QPsdExporterFlutterPlugin::outputTextElement(const QPsdTextLayerItem::Run run, const QString &text, Element *element, const QPsdTextLayerItem *item) const
{
    element->type = "Text";
    element->noNamedParam = dartString(text);
    element->properties.insert("style", QVariant::fromValue(textStyle(run, item)));
    return true;
}

namespace {
// The marker font of a list item run, at the whole pixel size the marker is
// drawn at
QFont listMarkerPixelFont(const QPsdTextLayerItem::Run &run)
{
    QFont font = run.listMarkerFont;
    font.setPixelSize(std::max(1, qRound(run.listMarkerFont.pointSizeF())));
    return font;
}

// Width of the marker of a list item run. Photoshop draws bullets about as
// wide as "\u2022" whatever the glyph (QPsdTextLayerItem::Run::listBullet).
qreal listMarkerAdvance(const QPsdTextLayerItem::Run &run)
{
    const QFontMetricsF fm(listMarkerPixelFont(run));
    const qreal advance = fm.horizontalAdvance(run.listMarker);
    if (run.listBullet) {
        const qreal bullet = fm.horizontalAdvance(QChar(0x2022));
        if (advance > bullet && bullet > 0)
            return bullet;
    }
    return advance;
}

// Where the marker and the text of the items of each list of a text layer
// start, as offsets from the paragraph start, in Photoshop's way: the item
// text starts at the widest marker of the list plus the list gap; the
// marker of a top-level list sits at the paragraph start. A nested list's
// marker sits where the enclosing list's text starts for bullets, one gap
// further than the enclosing marker for numbered lists. Keyed by listId.
struct ListGeometry
{
    qreal widest = 0;
    qreal markerX = 0;
    qreal textX = 0;
    bool bullet = false;
    bool placed = false;
};

QHash<int, ListGeometry> listGeometries(const QList<QPsdTextLayerItem::Run> &runs)
{
    QHash<int, ListGeometry> geometries;
    for (const auto &run : runs) {
        if (run.listId < 0)
            continue;
        auto &g = geometries[run.listId];
        g.bullet = run.listBullet;
        if (!run.listMarker.isEmpty())
            g.widest = std::max(g.widest, listMarkerAdvance(run));
    }
    for (const auto &run : runs) {
        if (run.listId < 0 || geometries[run.listId].placed)
            continue;
        auto &g = geometries[run.listId];
        const auto parent = geometries.constFind(run.listParentId);
        if (parent != geometries.constEnd() && parent->placed)
            g.markerX = parent->markerX + run.listGap + (parent->bullet ? parent->widest : 0);
        g.textX = g.markerX + g.widest + run.listGap;
        g.placed = true;
    }
    return geometries;
}
} // namespace

// Photoshop's underline and strikethrough, as fractions of the font size
// measured against the Photoshop composite of text/underline.psd (Roboto
// 36 px) and text/strikethrough.psd (Roboto 30 px): the underline starts
// 0.15 em below the baseline and is 1.6 px thick at 36 px, the
// strikethrough is centred 0.5 em above the baseline and 0.04 em thick
// (1.2 px at 30 px).
static constexpr qreal underlineTopRatio = 0.15;
static constexpr qreal underlineThicknessRatio = 1.6 / 36;
static constexpr qreal strikeCentreRatio = 0.5;
static constexpr qreal strikeThicknessRatio = 0.04;

QPsdExporterFlutterPlugin::Element QPsdExporterFlutterPlugin::withDecorationLines(const Element &textElement, const QPsdTextLayerItem::Run &run, Qt::Alignment alignment) const
{
    Element text = textElement;
    Element style = text.properties.value("style").value<Element>();
    const QVariant color = style.properties.value("color");
    style.properties.remove("decoration");
    text.properties.insert("style", QVariant::fromValue(style));

    const qreal fontSize = run.font.pointSizeF() * fontScaleFactor;
    const qreal ascent = flutterAscent(run.font, run.font.pointSizeF()) * fontScaleFactor;
    if (ascent <= 0 || fontSize <= 0) {
        // Without the font's metrics fall back to the native decoration
        style.properties.insert("decoration", run.underline && run.strikethrough
            ? "TextDecoration.combine([TextDecoration.underline, TextDecoration.lineThrough])"_L1
            : run.underline ? "TextDecoration.underline"_L1 : "TextDecoration.lineThrough"_L1);
        text.properties.insert("style", QVariant::fromValue(style));
        return text;
    }

    auto line = [&](qreal top, qreal height) {
        Element box;
        box.type = "ColoredBox";
        box.properties.insert("color", color);
        Element positioned;
        positioned.type = "Positioned";
        positioned.properties.insert("left", 0);
        positioned.properties.insert("right", 0);
        positioned.properties.insert("top", top);
        positioned.properties.insert("height", height);
        positioned.properties.insert("child", QVariant::fromValue(box));
        return positioned;
    };

    Element stack;
    stack.type = "Stack";
    stack.properties.insert("clipBehavior", "Clip.none"_L1);
    stack.children.append(text);
    if (run.underline) {
        stack.children.append(line(ascent + underlineTopRatio * fontSize,
                                   underlineThicknessRatio * fontSize));
    }
    if (run.strikethrough) {
        const qreal thickness = strikeThicknessRatio * fontSize;
        stack.children.append(line(ascent - strikeCentreRatio * fontSize - thickness / 2, thickness));
    }

    // The Stack is as wide as the text, placed in the box like the text is
    Element align;
    align.type = "Align";
    align.properties.insert("alignment", alignment & Qt::AlignHCenter ? "Alignment.topCenter"_L1
                                           : alignment & Qt::AlignRight ? "Alignment.topRight"_L1
                                                                        : "Alignment.topLeft"_L1);
    align.properties.insert("widthFactor", 1);
    align.properties.insert("heightFactor", 1);
    align.properties.insert("child", QVariant::fromValue(stack));
    return align;
}

bool QPsdExporterFlutterPlugin::outputText(const QModelIndex &textIndex, Element *element) const
{
    const auto *text = dynamic_cast<const QPsdTextLayerItem *>(model()->layerItem(textIndex));

    // Warped text: run-based Text widgets cannot bend the baseline; the
    // text is exported unwarped
    if (text->isWarped())
        reportUnsupported(text, u"text warp"_s);

    const bool isParagraph = text->textType() == QPsdTextLayerItem::TextType::ParagraphText;
    const auto runs = text->runs();

    // The text of each run, with the whitespace around the whole text
    // trimmed (but not the spaces between runs)
    struct Span {
        QPsdTextLayerItem::Run run;
        QString text;
    };
    QList<Span> spans;
    for (const auto &run : runs) {
        QString runText = run.text;
        if (run.fontCaps == 2) {
            runText = runText.toUpper();
        } else if (run.fontCaps == 1
                   && !QtPsdGui::fontFeatureSubstitutesGlyphs(run.font, run.text, "smcp")) {
            // The font has no small capitals: lowercase letters become
            // capitals at Photoshop's Small Cap Size (80%)
            constexpr qreal smallCapScale = 0.8;
            qsizetype i = 0;
            while (i < runText.size()) {
                const bool lower = runText.at(i).isLower();
                qsizetype j = i + 1;
                while (j < runText.size() && runText.at(j).isLower() == lower)
                    j++;
                Span span { run, runText.mid(i, j - i) };
                span.run.fontCaps = 0;
                if (lower) {
                    span.text = span.text.toUpper();
                    span.run.font.setPointSizeF(run.font.pointSizeF() * smallCapScale);
                    span.run.lineHeight *= smallCapScale;
                }
                spans.append(span);
                i = j;
            }
            continue;
        }
        spans.append({ run, runText });
    }
    while (!spans.isEmpty()) {
        QString &first = spans.first().text;
        qsizetype i = 0;
        while (i < first.size() && first.at(i).isSpace())
            i++;
        first.remove(0, i);
        if (!first.isEmpty())
            break;
        if (spans.size() == 1)
            break;
        spans.removeFirst();
    }
    while (!spans.isEmpty()) {
        QString &last = spans.last().text;
        qsizetype i = last.size();
        while (i > 0 && last.at(i - 1).isSpace())
            i--;
        last.truncate(i);
        if (!last.isEmpty())
            break;
        if (spans.size() == 1)
            break;
        spans.removeLast();
    }

    // Flutter aligns a whole Text, Photoshop each paragraph: paragraphs
    // with another alignment than the one before start a new Text
    struct Group {
        Qt::Alignment alignment;
        QList<Span> spans;
    };
    // List items get a Text each: the marker and the indent are those of
    // the paragraph. In a paragraph box the lines of an item wrap in the
    // width left of the indent.
    const bool listed = std::any_of(runs.cbegin(), runs.cend(), [](const auto &run) { return run.listId >= 0; });
    const QHash<int, ListGeometry> geometries = listed ? listGeometries(runs) : QHash<int, ListGeometry>();
    QList<Group> groups;
    bool paragraphStart = true;
    for (const auto &span : std::as_const(spans)) {
        qsizetype from = 0;
        while (from < span.text.size() || (from == 0 && span.text.isEmpty())) {
            qsizetype to = span.text.indexOf(u'\n', from);
            to = to < 0 ? span.text.size() : to + 1;
            const QString piece = span.text.mid(from, to - from);
            const Qt::Alignment alignment = span.run.alignment & Qt::AlignHorizontal_Mask;
            if (groups.isEmpty() || (paragraphStart && (listed || alignment != groups.last().alignment)))
                groups.append(Group { alignment, {} });
            auto &groupSpans = groups.last().spans;
            // Runs that only differ in what Flutter cannot express share a span
            if (!groupSpans.isEmpty()
                && textStyle(groupSpans.last().run, text).properties == textStyle(span.run, text).properties) {
                groupSpans.last().text += piece;
            } else {
                groupSpans.append({ span.run, piece });
            }
            paragraphStart = piece.endsWith(u'\n');
            from = to;
            if (span.text.isEmpty())
                break;
        }
    }
    for (auto &group : groups) {
        // The line break before the next group ends this Text
        if (groups.size() > 1 && group.spans.last().text.endsWith(u'\n')) {
            group.spans.last().text.chop(1);
            if (group.spans.last().text.isEmpty() && group.spans.size() > 1)
                group.spans.removeLast();
        }
        // Empty runs (e.g. a trailing one in another font) add nothing
        if (group.spans.size() > 1)
            group.spans.removeIf([](const Span &span) { return span.text.isEmpty(); });
    }

    // A list item: the marker on the first baseline, the text (every line of
    // it) indented to where the item text starts
    auto wrapListItem = [&](const QPsdTextLayerItem::Run &run, const QHash<int, ListGeometry> &geo,
                            bool hasHeight, bool first, bool last, Element *textElement) {
        if (run.listId < 0)
            return;
        const ListGeometry g = geo.value(run.listId);
        Element row;
        row.type = "Row";
        row.properties.insert("crossAxisAlignment"_L1, "CrossAxisAlignment.baseline"_L1);
        row.properties.insert("textBaseline"_L1, "TextBaseline.alphabetic"_L1);
        QList<Element> children;
        QtPsdGui::BulletShape shape;
        if (run.listBullet && !run.listMarker.isEmpty()) {
            const bool bold = run.fauxBold || run.font.bold()
                || run.originalFontName.contains("Bold"_L1, Qt::CaseInsensitive);
            shape = QtPsdGui::bulletShape(run.listMarker.at(0), run.listMarkerFont.pointSizeF(), bold);
        }
        if (shape.kind != QtPsdGui::BulletShapeKind::None) {
            // Photoshop's bullet shapes, centred in the marker column at a
            // fixed height over the baseline. They are the zero-size child
            // of a baseline-aligned WidgetSpan of an otherwise empty Text,
            // so the Row aligns it with the first baseline of the text and
            // the shape's top is relative to that baseline.
            const qreal bulletAdvance = QFontMetricsF(listMarkerPixelFont(run)).horizontalAdvance(QChar(0x2022));
            const qreal size = shape.size * fontScaleFactor;
            const QString color = colorValue(run.color);
            Element decoration;
            decoration.type = "BoxDecoration";
            if (shape.kind != QtPsdGui::BulletShapeKind::Square)
                decoration.properties.insert("shape"_L1, "BoxShape.circle"_L1);
            if (shape.kind == QtPsdGui::BulletShapeKind::Ring) {
                decoration.properties.insert("border"_L1, u"Border.all(color: %1, width: %2)"_s
                    .arg(color).arg(shape.stroke * fontScaleFactor));
            } else {
                decoration.properties.insert("color"_L1, color);
            }
            Element dot;
            dot.type = "Container";
            dot.properties.insert("width"_L1, size);
            dot.properties.insert("height"_L1, size);
            dot.properties.insert("decoration"_L1, QVariant::fromValue(decoration));
            Element positioned;
            positioned.type = "Positioned";
            positioned.properties.insert("left"_L1,
                (g.markerX + bulletAdvance / 2 + shape.dx) * horizontalScale - size / 2);
            positioned.properties.insert("top"_L1, shape.dy * verticalScale - size / 2);
            positioned.properties.insert("child"_L1, QVariant::fromValue(dot));
            Element stack;
            stack.type = "Stack";
            stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
            stack.children.append(positioned);
            Element zero;
            zero.type = "SizedBox";
            zero.properties.insert("width"_L1, 0);
            zero.properties.insert("height"_L1, 0);
            zero.properties.insert("child"_L1, QVariant::fromValue(stack));
            Element widgetSpan;
            widgetSpan.type = "WidgetSpan";
            widgetSpan.properties.insert("alignment"_L1, "PlaceholderAlignment.baseline"_L1);
            widgetSpan.properties.insert("baseline"_L1, "TextBaseline.alphabetic"_L1);
            widgetSpan.properties.insert("child"_L1, QVariant::fromValue(zero));
            QPsdTextLayerItem::Run markerRun = run;
            markerRun.font = listMarkerPixelFont(run);
            markerRun.font.setPointSizeF(markerRun.font.pixelSize());
            markerRun.fontCaps = 0;
            markerRun.fauxBold = false;
            markerRun.underline = false;
            markerRun.strikethrough = false;
            markerRun.baselineShift = 0;
            markerRun.text = QString();
            Element span;
            span.type = "TextSpan";
            span.properties.insert("style"_L1, QVariant::fromValue(textStyle(markerRun, text)));
            span.children.append(widgetSpan);
            Element marker;
            marker.type = "Text.rich";
            marker.noNamedParam = QVariant::fromValue(span);
            marker.properties.insert("softWrap"_L1, false);
            marker.properties.insert("overflow"_L1, "TextOverflow.visible"_L1);
            marker.properties.insert("textScaler"_L1, "TextScaler.linear(1)"_L1);
            Element box;
            box.type = "SizedBox";
            box.properties.insert("width"_L1, g.textX * horizontalScale);
            box.properties.insert("child"_L1, QVariant::fromValue(marker));
            children.append(box);
        } else if (!run.listMarker.isEmpty()) {
            QPsdTextLayerItem::Run markerRun = run;
            markerRun.font = listMarkerPixelFont(run);
            markerRun.font.setPointSizeF(markerRun.font.pixelSize());
            markerRun.fontCaps = 0;
            markerRun.underline = false;
            markerRun.strikethrough = false;
            markerRun.baselineShift = 0;
            if (run.listBullet) {
                // A bullet glyph wider than the bullet is drawn smaller
                const QFontMetricsF mfm(markerRun.font);
                const qreal advance = mfm.horizontalAdvance(run.listMarker);
                const qreal bullet = mfm.horizontalAdvance(QChar(0x2022));
                if (advance > bullet && bullet > 0)
                    markerRun.font.setPointSizeF(markerRun.font.pixelSize() * bullet / advance);
            }
            markerRun.text = run.listMarker;
            Element marker;
            marker.type = "Text";
            // Single-quoted: the marker is not text of the layer
            marker.noNamedParam = QString(u'\'' + QString(run.listMarker).replace(u'\\', "\\\\"_L1)
                .replace(u'\'', "\\'"_L1).replace(u'$', "\\$"_L1) + u'\'');
            marker.properties.insert("style", QVariant::fromValue(textStyle(markerRun, text)));
            marker.properties.insert("softWrap"_L1, false);
            marker.properties.insert("overflow"_L1, "TextOverflow.visible"_L1);
            marker.properties.insert("textScaler"_L1, "TextScaler.linear(1)"_L1);
            if (hasHeight)
                marker.properties.insert("textHeightBehavior"_L1,
                    u"TextHeightBehavior(applyHeightToFirstAscent: %1, applyHeightToLastDescent: %2)"_s
                        .arg(first ? "false"_L1 : "true"_L1, last ? "false"_L1 : "true"_L1));
            Element padding;
            padding.type = "Padding";
            padding.properties.insert("padding"_L1, u"EdgeInsets.only(left: %1)"_s.arg(g.markerX * horizontalScale));
            padding.properties.insert("child"_L1, QVariant::fromValue(marker));
            Element box;
            box.type = "SizedBox";
            box.properties.insert("width"_L1, g.textX * horizontalScale);
            box.properties.insert("child"_L1, QVariant::fromValue(padding));
            children.append(box);
        } else if (g.textX > 0) {
            Element box;
            box.type = "SizedBox";
            box.properties.insert("width"_L1, g.textX * horizontalScale);
            children.append(box);
        }
        Element expanded;
        expanded.type = "Expanded";
        expanded.properties.insert("child"_L1, QVariant::fromValue(*textElement));
        children.append(expanded);
        row.children = children;
        *textElement = row;
    };

    QList<Element> texts;
    for (qsizetype i = 0; i < groups.size(); i++) {
        const auto &group = groups.at(i);
        Element textElement;
        bool hasHeight = false;
        if (group.spans.size() == 1) {
            outputTextElement(group.spans.first().run, group.spans.first().text, &textElement, text);
            hasHeight = textElement.properties.value("style").value<Element>().properties.contains("height");
        } else {
            // One paragraph layout for all runs, so they share baselines,
            // lines and wrapping
            Element rootSpan;
            rootSpan.type = "TextSpan";
            for (const auto &span : group.spans) {
                Element child;
                child.type = "TextSpan";
                child.properties.insert("text", dartString(span.text));
                const Element style = textStyle(span.run, text);
                hasHeight = hasHeight || style.properties.contains("height");
                child.properties.insert("style", QVariant::fromValue(style));
                rootSpan.children.append(child);
            }
            textElement.type = "Text.rich";
            textElement.noNamedParam = QVariant::fromValue(rootSpan);
        }
        textElement.properties.insert("textAlign"_L1,
            horizontalAlignmentString(group.alignment, {"TextAlign.left"_L1, "TextAlign.right"_L1, "TextAlign.center"_L1, "TextAlign.justify"_L1}));
        textElement.properties.insert("textScaler"_L1, "TextScaler.linear(1)"_L1);
        // Point text never wraps; paragraph text wraps in its box
        if (!isParagraph)
            textElement.properties.insert("softWrap"_L1, false);
        // The box is a layout hint, not a clip: Flutter's metrics differ
        // slightly from Photoshop's
        textElement.properties.insert("overflow"_L1, "TextOverflow.visible"_L1);
        if (hasHeight) {
            // The line height sets the advance between baselines only: the
            // first baseline stays one ascent below the top, as the box
            // is computed
            const bool first = i == 0;
            const bool last = i == groups.size() - 1;
            textElement.properties.insert("textHeightBehavior"_L1,
                u"TextHeightBehavior(applyHeightToFirstAscent: %1, applyHeightToLastDescent: %2)"_s
                    .arg(first ? "false"_L1 : "true"_L1, last ? "false"_L1 : "true"_L1));
        }
        if (listed)
            wrapListItem(group.spans.first().run, geometries, hasHeight, i == 0, i == groups.size() - 1, &textElement);
        // Photoshop's underline and strikethrough lines sit at fixed
        // fractions of the font size, which TextDecoration cannot place
        // (Skia takes the positions from the font): draw them as boxes
        // behind the baseline of a single-line point text instead
        if (groups.size() == 1 && group.spans.size() == 1 && !isParagraph && !isVerticalText(text)
            && !group.spans.first().text.contains(u'\n')) {
            const auto &run = group.spans.first().run;
            if ((run.underline || run.strikethrough) && !group.spans.first().text.isEmpty())
                textElement = withDecorationLines(textElement, run, group.alignment);
        }
        texts.append(textElement);
    }

    if (texts.isEmpty()) {
        element->type = "Text";
        element->noNamedParam = dartString(QString());
        return true;
    }
    if (texts.size() == 1) {
        *element = texts.first();
    } else {
        Element column;
        column.type = "Column";
        column.properties.insert("crossAxisAlignment", "CrossAxisAlignment.stretch"_L1);
        column.properties.insert("mainAxisSize", "MainAxisSize.min"_L1);
        column.children = texts;
        // Lets the paragraphs overflow the box like a single Text does
        element->type = "OverflowBox";
        element->properties.insert("alignment", "Alignment.topCenter"_L1);
        element->properties.insert("minHeight", 0);
        element->properties.insert("maxHeight", "double.infinity"_L1);
        element->properties.insert("child", QVariant::fromValue(column));
    }

    // Horizontal and vertical scale of the characters, when every run has
    // the same: Photoshop scales the glyphs from the line's alignment edge
    // and the baseline; the box already has the scaled size
    if (!spans.isEmpty()) {
        const auto &firstRun = spans.first().run;
        const bool sameScale = std::all_of(spans.cbegin(), spans.cend(), [&](const Span &span) {
            return qFuzzyCompare(span.run.horizontalScale, firstRun.horizontalScale)
                && qFuzzyCompare(span.run.verticalScale, firstRun.verticalScale);
        });
        const qreal scaleFont = textScaleFont(text);
        const qreal scaleX = firstRun.horizontalScale / scaleFont;
        const qreal scaleY = firstRun.verticalScale / scaleFont;
        if (sameScale && firstRun.horizontalScale > 0 && firstRun.verticalScale > 0
            && (!qFuzzyCompare(firstRun.horizontalScale, 1.0) || !qFuzzyCompare(firstRun.verticalScale, 1.0))) {
            const QRect bounds = computeTextBounds(text);
            qreal originX = 0;
            switch (static_cast<Qt::Alignment>(groups.first().alignment)) {
            case Qt::AlignHCenter: originX = bounds.width() / 2.0; break;
            case Qt::AlignRight: originX = bounds.width(); break;
            default: break;
            }
            // The text is set at scaleFont times the size, so its first
            // baseline is scaleFont times the nominal one below the top
            // (the Text's top is the origin of the shrinking Transform);
            // it ends up at verticalScale times that, and is moved back
            // to where Photoshop has it
            const qreal baseline = std::max(0.0, firstBaselineOffset(text));
            Element transform;
            transform.type = "Transform.scale";
            transform.properties.insert("alignment", "Alignment.topLeft"_L1);
            transform.properties.insert("origin", u"Offset(%1, 0)"_s.arg(originX * horizontalScale));
            transform.properties.insert("scaleX", scaleX);
            transform.properties.insert("scaleY", scaleY);
            transform.properties.insert("child", QVariant::fromValue(*element));
            *element = transform;
            const qreal dy = baseline * (1 - firstRun.verticalScale) * verticalScale;
            if (qAbs(dy) > 1e-6) {
                Element translate;
                translate.type = "Transform.translate";
                translate.properties.insert("offset", u"Offset(0, %1)"_s.arg(dy));
                translate.properties.insert("child", QVariant::fromValue(*element));
                *element = translate;
            }
        }
    }

    if (isVerticalText(text)) {
        // Vertical text: the horizontal line turned 90 degrees clockwise
        // into the column verticalTextBox() placed; the line's top faces
        // right and further lines go to the left, as Photoshop sets Latin
        // text in a column
        Element turn;
        turn.type = "RotatedBox";
        turn.properties.insert("quarterTurns", 1);
        turn.properties.insert("child", QVariant::fromValue(*element));
        *element = turn;
        if (isRotatedText(text))
            reportUnsupported(text, u"vertical text rotation"_s);
        // Photoshop keeps CJK glyphs upright in a column; turned with the
        // line they lie on their side
        const bool upright = std::any_of(spans.cbegin(), spans.cend(), [](const Span &span) {
            return std::any_of(span.text.cbegin(), span.text.cend(), [](QChar c) {
                switch (c.script()) {
                case QChar::Script_Han:
                case QChar::Script_Hiragana:
                case QChar::Script_Katakana:
                case QChar::Script_Hangul:
                case QChar::Script_Bopomofo:
                    return true;
                default:
                    return false;
                }
            });
        });
        // They are turned with the line
        if (upright)
            reportUnsupported(text, u"vertical text upright glyphs"_s);
        return true;
    }

    // Rotation of the text layer (Photoshop's transform, positive clockwise
    // as in Flutter): about the text origin, which is at the first baseline
    // start of the frame outputPositionedTextBounds() placed
    if (isRotatedText(text)) {
        const QRect bounds = computeTextBounds(text);
        qreal originX = 0;
        switch (static_cast<Qt::Alignment>(rotatedFirstAlignment(text))) {
        case Qt::AlignHCenter: originX = bounds.width() / 2.0; break;
        case Qt::AlignRight: originX = bounds.width(); break;
        default: break;
        }
        qreal shift = 0;
        const auto runs = text->runs();
        if (!runs.isEmpty()) {
            shift = runs.first().baselineShift;
            for (const auto &run : runs) {
                if (!qFuzzyCompare(run.baselineShift + 1, shift + 1))
                    shift = 0;
            }
        }
        Element rotate;
        rotate.type = "Transform.rotate";
        rotate.properties.insert("alignment", "Alignment.topLeft"_L1);
        rotate.properties.insert("origin", u"Offset(%1, %2)"_s
            .arg(originX * horizontalScale)
            .arg((std::max(0.0, firstBaselineOffset(text)) + shift) * verticalScale));
        rotate.properties.insert("angle", qDegreesToRadians(text->rotationAngle()));
        rotate.properties.insert("child", QVariant::fromValue(*element));
        *element = rotate;
    }

    return true;
}

bool QPsdExporterFlutterPlugin::outputGradient(const QGradient *gradient, const QRectF &rect, Element *element) const
{
    switch (gradient->type()) {
    case QGradient::LinearGradient: {
        element->type = "LinearGradient";

        const QLinearGradient *linear = reinterpret_cast<const QLinearGradient*>(gradient);

        element->properties.insert("begin", u"Alignment(%1, %2)"_s.arg((linear->start().x() * 2 - rect.width()) / rect.width()).arg((linear->start().y() * 2 - rect.height()) / rect.height()));
        element->properties.insert("end", u"Alignment(%1, %2)"_s.arg((linear->finalStop().x() * 2 - rect.width()) / rect.width()).arg((linear->finalStop().y() * 2 - rect.height()) / rect.height()));

        break;
    }
    case QGradient::RadialGradient: {
        element->type = "RadialGradient";

        const QRadialGradient *radial = reinterpret_cast<const QRadialGradient*>(gradient);

        element->properties.insert("center", u"Alignment(%1, %2)"_s.arg((radial->center().x() * 2 - rect.width()) / rect.width()).arg((radial->center().y() * 2 - rect.height()) / rect.height()));
        element->properties.insert("radius", radial->radius() / std::min(rect.width(), rect.height()));
        if (radial->focalPoint() != radial->center()) {
            element->properties.insert("focal", u"Alignment(%1, %2)"_s.arg((radial->focalPoint().x() * 2 - rect.width()) / rect.width()).arg((radial->focalPoint().y() * 2 - rect.height()) / rect.height()));
        }
        if (radial->focalRadius() > 0) {
            element->properties.insert("focalRadius", radial->focalRadius() / std::min(rect.width(), rect.height()));
        }

        break;
    }
    case QGradient::ConicalGradient: {
        element->type = "SweepGradient";
        const auto conical = reinterpret_cast<const QConicalGradient *>(gradient);
        element->properties.insert("center", u"Alignment(%1, %2)"_s
            .arg((conical->center().x() * 2 - rect.width()) / rect.width())
            .arg((conical->center().y() * 2 - rect.height()) / rect.height()));
        element->properties.insert("startAngle", conical->angle() * M_PI / 180.0);
        element->properties.insert("endAngle", conical->angle() * M_PI / 180.0 + 2 * M_PI);
        // Flutter clamps the directions outside the sweep to an end colour
        element->properties.insert("tileMode", "TileMode.repeated"_L1);
        // Un-reverse stops (Qt CCW → Flutter CW)
        QVariantList stops;
        QVariantList colors;
        const auto qtStops = conical->stops();
        for (int i = qtStops.size() - 1; i >= 0; --i) {
            stops.append(1.0 - qtStops.at(i).first);
            colors.append(colorValue(qtStops.at(i).second));
        }
        element->properties.insert("stops", stops);
        element->properties.insert("colors", colors);
        return true;
    }
    default:
        break;
    }

    QVariantList stops;
    QVariantList colors;
    for (const auto &stop : gradient->stops()) {
        stops.append(stop.first);
        colors.append(colorValue(stop.second));
    }
    element->properties.insert("stops", stops);
    element->properties.insert("colors", colors);

    return true;
}

bool QPsdExporterFlutterPlugin::outputPathProp(const QPainterPath &path, Element *element, ImportData *imports, ExportData *exports) const
{
    saveStaticFile("qtpsd_path.dart"_L1);
    imports->insert(u"./qtpsd_path.dart"_s);

    QStringList list;
    list.append("Path()"_L1);

    switch (path.fillRule()) {
    case Qt::OddEvenFill:
        list.append("..fillType = PathFillType.evenOdd"_L1);
        break;
    case Qt::WindingFill:
        list.append("..fillType = PathFillType.nonZero"_L1);
        break;
    }

    const auto commands = pathToCommands(path, horizontalScale, verticalScale);
    for (const auto &cmd : commands) {
        switch (cmd.type) {
        case PathCommand::MoveTo:
            list.append(u"..moveTo(%1, %2)"_s.arg(cmd.x).arg(cmd.y));
            break;
        case PathCommand::LineTo:
            list.append(u"..lineTo(%1, %2)"_s.arg(cmd.x).arg(cmd.y));
            break;
        case PathCommand::CubicTo:
            list.append(u"..cubicTo(%1, %2, %3, %4, %5, %6)"_s.arg(cmd.c1x).arg(cmd.c1y).arg(cmd.c2x).arg(cmd.c2y).arg(cmd.x).arg(cmd.y));
            break;
        case PathCommand::Close:
            list.append("..close()"_L1);
            break;
        }
    }
    element->properties.insert("path", list);

    return true;
}

bool QPsdExporterFlutterPlugin::outputShapeMasks(const QModelIndex &shapeIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    if (!shape)
        return false;
    const QRect rect = shape->rect();

    // A user (raster) layer mask is applied by outputLayerMask

    // Vector mask density: a shape is its fill clipped by the vector mask.
    // Below full density Photoshop shows the fill outside the vector mask
    // too, at (255 - density) / 255, across the whole canvas.
    const quint8 density = shape->vectorMaskDensity();
    const auto vmask = shape->vectorMask();
    // Vector mask feather: Photoshop blurs the vector mask with a Gaussian
    // of the stored radius (PsdGui decodes it as the sigma in pixels). The
    // shape is its fill clipped to the vector mask, so blurring the shape
    // softens exactly the mask edge. Combined with a density below full the
    // outside fill would be blurred too; that case stays reported.
    const double feather = shape->vectorMaskFeather();
    if (feather > 0 && density >= 255 && vmask.type != QPsdAbstractLayerItem::PathInfo::None) {
        m_needsLayerEffectWidget = true;
        Element filtered;
        filtered.type = "PsdLayerEffect"_L1;
        filtered.properties.insert("imageFilter"_L1,
            u"ui.ImageFilter.blur(sigmaX: %1, sigmaY: %1, tileMode: TileMode.decal)"_s.arg(QString::number(feather, 'g', 6)));
        filtered.properties.insert("child"_L1, QVariant::fromValue(*element));
        *element = filtered;
    }
    if (density >= 255 || vmask.type == QPsdAbstractLayerItem::PathInfo::None)
        return true;
    const QBrush brush = shape->brush();
    if (effectiveGradient(shape) || brush.style() != Qt::SolidPattern) {
        // only solid fills are handled
        reportUnsupported(shape, u"vector mask density"_s);
        return true;
    }
    const qreal outsideOpacity = (255 - density) / 255.0;

    QPainterPath maskPath;
    switch (vmask.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
        maskPath.addRect(vmask.rect);
        break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        maskPath.addRoundedRect(vmask.rect, vmask.radius, vmask.radius);
        break;
    default:
        maskPath = vmask.path;
        break;
    }
    // The mask is in layer coordinates; the outside area in canvas ones
    const QRectF canvas(QPointF(0, 0), QSizeF(canvasSize()));
    QPainterPath canvasPath;
    canvasPath.addRect(canvas);
    const QPainterPath outside = canvasPath.subtracted(maskPath.translated(rect.topLeft()));
    if (outside.isEmpty())
        return true;

    Element border;
    border.type = "QtPsdPathBorder"_L1;
    outputPathProp(outside, &border, imports, exports);
    Element decoration;
    decoration.type = "ShapeDecoration"_L1;
    QColor color = brush.color();
    color.setAlphaF(color.alphaF() * outsideOpacity);
    decoration.properties.insert("color"_L1, colorValue(color));
    decoration.properties.insert("shape"_L1, QVariant::fromValue(border));
    Element outsideFill;
    outsideFill.type = "Container"_L1;
    outsideFill.properties.insert("decoration"_L1, QVariant::fromValue(decoration));

    // Placed at the canvas origin, relative to the layer box
    Element outsidePositioned;
    outsidePositioned.type = "Positioned"_L1;
    outputRectProp(QRectF(-QPointF(rect.topLeft()), canvas.size()), &outsidePositioned, false, true);
    outsidePositioned.properties.insert("child"_L1, QVariant::fromValue(outsideFill));

    Element stack;
    stack.type = "Stack"_L1;
    stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    stack.properties.insert("fit"_L1, "StackFit.expand"_L1);
    stack.children.append(outsidePositioned);
    // Inside, the full fill clipped to the vector mask: the layer box can
    // be larger than the mask (vector_mask_density pads it by 1 px)
    Element maskBorder;
    maskBorder.type = "QtPsdPathBorder"_L1;
    outputPathProp(maskPath, &maskBorder, imports, exports);
    Element inside;
    inside.type = "ClipPath.shape"_L1;
    inside.properties.insert("shape"_L1, QVariant::fromValue(maskBorder));
    inside.properties.insert("child"_L1, QVariant::fromValue(*element));
    stack.children.append(inside);
    *element = stack;
    return true;
}

void QPsdExporterFlutterPlugin::outputLayerMask(const QModelIndex &index, Element *element, const Element *positioned, ImportData *imports) const
{
    const auto *item = model()->layerItem(index);
    // PsdGui leaves a disabled mask (and the rasterized vector mask) null
    const QImage layerMask = item ? item->layerMask().convertToFormat(QImage::Format_Grayscale8) : QImage();
    if (layerMask.isNull())
        return;
    // The mask rect is in canvas coordinates, and so is the Stack the layer
    // is placed in, except for compacted or merged trees
    if (makeCompact || indexMergeMap.key(index).isValid()) {
        reportUnsupported(item, u"layer mask"_s);
        return;
    }

    // Density scales how much the mask hides (as QPsdImageItem does)
    const int density = item->layerMaskDensity();
    const auto coverage = [density](int value) {
        return 255 - density * (255 - value) / 255;
    };
    QImage maskAlpha(layerMask.size(), QImage::Format_ARGB32);
    for (int y = 0; y < maskAlpha.height(); ++y) {
        const uchar *src = layerMask.constScanLine(y);
        auto *dst = reinterpret_cast<QRgb *>(maskAlpha.scanLine(y));
        for (int x = 0; x < maskAlpha.width(); ++x)
            dst[x] = qRgba(0, 0, 0, coverage(src[x]));
    }
    const QString name = imageStore.save(imageFileName(item->name() + "_mask"_L1, "PNG"_L1), maskAlpha, "PNG");
    if (name.isEmpty()) {
        reportUnsupported(item, u"layer mask"_s);
        return;
    }

    // The element's frame: the Positioned it goes in, or the parent Stack
    qreal frameLeft = 0;
    qreal frameTop = 0;
    if (positioned) {
        frameLeft = positioned->properties.value("left"_L1).toDouble();
        frameTop = positioned->properties.value("top"_L1).toDouble();
    }
    const QRect maskRect = item->layerMaskRect();

    Element maskImage;
    maskImage.type = "Image.asset"_L1;
    maskImage.noNamedParam = u"\"%1\""_s.arg(imagePath(name));
    maskImage.properties.insert("fit"_L1, "BoxFit.fill"_L1);

    Element apply;
    apply.type = "PsdMaskApply"_L1;
    apply.properties.insert("outside"_L1, coverage(item->layerMaskDefaultColor()) / 255.0);
    apply.properties.insert("child"_L1, QVariant::fromValue(maskImage));

    Element maskPositioned;
    maskPositioned.type = "Positioned"_L1;
    maskPositioned.properties.insert("left"_L1, maskRect.x() * horizontalScale - frameLeft);
    maskPositioned.properties.insert("top"_L1, maskRect.y() * verticalScale - frameTop);
    maskPositioned.properties.insert("width"_L1, maskAlpha.width() * horizontalScale);
    maskPositioned.properties.insert("height"_L1, maskAlpha.height() * verticalScale);
    maskPositioned.properties.insert("child"_L1, QVariant::fromValue(apply));

    Element stack;
    stack.type = "Stack"_L1;
    stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    if (positioned)
        stack.properties.insert("fit"_L1, "StackFit.expand"_L1);
    stack.children.append(*element);
    stack.children.append(maskPositioned);

    Element group;
    group.type = "PsdMaskGroup"_L1;
    group.properties.insert("child"_L1, QVariant::fromValue(stack));
    *element = group;
    imports->insert("package:flutter/rendering.dart");
    m_needsMaskWidget = true;
}

bool QPsdExporterFlutterPlugin::outputShape(const QModelIndex &shapeIndex, Element *element, ImportData *imports, ExportData *exports) const
{
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(model()->layerItem(shapeIndex));
    const auto hint = model()->layerHint(shapeIndex);
    const auto path = shape->pathInfo();
    const auto id = toLowerCamelCase(hint.id);

    // What Flutter cannot express stays unsupported: the shape keeps its
    // geometry (and whatever else it can draw natively); only the
    // attribute is left out and reported, never drawn from a raster.
    const Qt::BrushStyle brushStyle = shape->brush().style();
    // A pattern fill is drawn by QtPsdPattern (outputShapePatterns())
    const bool patternFill = !effectiveGradient(shape) && !shape->vscgPatternId().isEmpty();
    // A diamond gradient fill is painted by a shader under the shape element
    // (its Border and interaction)
    std::optional<Element> diamondFill;
    if (!effectiveGradient(shape)) {
        if (patternFill) {
            // Reported there when the pattern is unknown
        } else if (brushStyle == Qt::TexturePattern) {
            // The sampled brush PsdGui builds for Photoshop's diamond gradient
            diamondFill = diamondFillElement(shape, imports, exports);
            if (!diamondFill)
                reportUnsupported(shape, u"diamond gradient fill"_s);
        } else if (brushStyle != Qt::NoBrush && brushStyle != Qt::SolidPattern) {
            reportUnsupported(shape, u"fill"_s);
        }
    }
    // A Pattern Overlay is drawn by QtPsdPattern too
    // (outputShapePatterns())

    Element containerElement;
    if (!id.isEmpty()) {
        containerElement.type = "Container"_L1;
    } else {
        containerElement.type = "Container"_L1;        
    }

    Element decorationElement;

    // A Border is one solid colour: a stroke painted with a gradient, a
    // texture or a pattern cannot be expressed. Keep the shape and omit the
    // stroke; never bake it (and never fall back to a black Border).
    QString unsupportedStrokeAttribute;
    // A pattern stroke is drawn by QtPsdPattern over the shape
    // (outputShapePatterns())
    const bool patternStroke = shape->pen().style() != Qt::NoPen && !shape->strokePatternId().isEmpty();
    if (shape->pen().style() != Qt::NoPen) {
        if (patternStroke) {
            // Reported there when the pattern is unknown
        } else if (shape->pen().brush().style() == Qt::TexturePattern)
            unsupportedStrokeAttribute = u"diamond gradient stroke"_s;
    }
    // A gradient stroke is drawn by QtPsdStroke over the shape instead of
    // a Border (see the end of this function)
    const bool gradientStroke = shape->pen().style() != Qt::NoPen
        && shape->strokePatternId().isEmpty() && shape->pen().brush().gradient();
    const bool unsupportedStroke = !unsupportedStrokeAttribute.isEmpty() || gradientStroke || patternStroke;
    if (!unsupportedStrokeAttribute.isEmpty())
        reportUnsupported(shape, unsupportedStrokeAttribute);

    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::Rectangle:
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
        decorationElement.type = "BoxDecoration"_L1;
        if (unsupportedStroke) {
            outputRectProp(path.rect, &containerElement);
        } else if (shape->pen().style() != Qt::NoPen) {
            qreal dw = computeStrokeWidth(shape->pen(), unitScale);
            outputRectProp(adjustRectForStroke(path.rect, shape->strokeAlignment(), dw), &containerElement);
            Element borderElement;
            borderElement.type = "Border.all"_L1;
            borderElement.properties.insert("width"_L1, dw);
            borderElement.properties.insert("color"_L1, colorValue(shape->pen().color()));
            decorationElement.properties.insert("border"_L1, QVariant::fromValue(borderElement));
        }
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
            decorationElement.properties.insert("borderRadius"_L1, u"BorderRadius.circular(%1)"_s.arg(path.radius * unitScale));
        }
        break;
    case QPsdAbstractLayerItem::PathInfo::Path: {
        decorationElement.type = "ShapeDecoration"_L1;
        Element borderElement;
        borderElement.type = "QtPsdPathBorder"_L1;
        if (shape->pen().style() != Qt::NoPen && !unsupportedStroke) {
            qreal dw = computeStrokeWidth(shape->pen(), unitScale);
            borderElement.properties.insert("color"_L1, colorValue(shape->pen().color()));
            borderElement.properties.insert("width"_L1, dw);
        }
        outputPathProp(path.path, &borderElement, imports, exports);
        decorationElement.properties.insert("shape"_L1, QVariant::fromValue(borderElement));
        break; }
    case QPsdAbstractLayerItem::PathInfo::None:
        decorationElement.type = "BoxDecoration"_L1;
        break;
    }

    const auto *g = effectiveGradient(shape);
    if (g) {
        Element gradientElement;
        outputGradient(g, shape->rect(), &gradientElement);
        decorationElement.properties.insert("gradient"_L1, QVariant::fromValue(gradientElement));
    } else if (brushStyle == Qt::SolidPattern) {
        decorationElement.properties.insert("color"_L1, colorValue(shape->brush().color()));
    }

    QVariantList listDropShadow;
    const auto shadow = parseDropShadow(shape->dropShadow());
    const bool freePath = path.type == QPsdAbstractLayerItem::PathInfo::Path;
    // Pixels a path shadow grows by: Photoshop's spread is a fraction of the
    // size, and the rest of the size is the blur
    const qreal choke = shadow && freePath ? std::clamp(shadow->spread, 0.0, 1.0) * shadow->blur : 0.0;
    if (shadow) {
        Element effect;
        effect.type = "BoxShadow"_L1;

        effect.properties.insert("color"_L1, colorValue(shadow->color));
        const auto angle = M_PI - shadow->angleRad;
        const auto distance = shadow->distance * unitScale;
        effect.properties.insert("offset"_L1, u"Offset.fromDirection(%1, %2)"_s.arg(angle).arg(distance));
        // spreadRadius would move a path outline instead of growing it:
        // QtPsdPathBorder grows it (below)
        effect.properties.insert("spreadRadius"_L1, freePath ? 0.0 : shadow->spread * unitScale);
        effect.properties.insert("blurRadius"_L1, (shadow->blur - choke) * unitScale);

        listDropShadow.append(QVariant::fromValue(effect));
    }

    // The shape element is drawn over a diamond or pattern fill, so its shadow
    // goes into an element of its own below the fill. So does a shadow with a
    // grown outline, which the shape's own fill must not use.
    std::optional<Element> fillShadow;
    if ((diamondFill || patternFill || choke > 0) && !listDropShadow.isEmpty()) {
        Element shadowDecoration;
        shadowDecoration.type = decorationElement.type;
        if (decorationElement.type == "ShapeDecoration"_L1) {
            Element outline;
            outline.type = "QtPsdPathBorder"_L1;
            outputPathProp(path.path, &outline, imports, exports);
            if (choke > 0) {
                outline.properties.insert("spread"_L1, choke * unitScale);
                outline.properties.insert("blur"_L1, (shadow->blur - choke) * unitScale);
            }
            shadowDecoration.properties.insert("shape"_L1, QVariant::fromValue(outline));
            shadowDecoration.properties.insert("shadows"_L1, listDropShadow);
        } else {
            if (decorationElement.properties.contains("borderRadius"_L1))
                shadowDecoration.properties.insert("borderRadius"_L1, decorationElement.properties.value("borderRadius"_L1));
            shadowDecoration.properties.insert("boxShadow"_L1, listDropShadow);
        }
        fillShadow.emplace();
        fillShadow->type = "Container"_L1;
        fillShadow->properties.insert("decoration"_L1, QVariant::fromValue(shadowDecoration));
        listDropShadow.clear();
    }

    // A path shape's own decoration casts the shadow of its outline, also
    // when it takes taps. An interactive rectangle has it around the Material.
    if (!listDropShadow.isEmpty() && (freePath || !(!id.isEmpty() && hint.interactive))) {
        // ShapeDecoration and BoxDecoration name the list differently
        decorationElement.properties.insert(decorationElement.type == "ShapeDecoration"_L1
                                                ? "shadows"_L1 : "boxShadow"_L1, listDropShadow);
        listDropShadow.clear();
    }

    if (!id.isEmpty() && hint.interactive) {
        PropertyInfo prop {
            "void Function()?"_L1, "on_%1_Tap"_L1, hint.id
        };
        exports->insert(prop.name(), prop);

        Element inkWell;
        inkWell.type = "InkWell"_L1;
        inkWell.properties.insert("onTap"_L1, prop.name());
        if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle) {
            inkWell.properties.insert("borderRadius"_L1, u"BorderRadius.circular(%1)"_s.arg(path.radius * unitScale));
        }

        containerElement.properties.insert("child"_L1, QVariant::fromValue(inkWell));
        containerElement.properties.insert("decoration"_L1, QVariant::fromValue(decorationElement));

        Element materialElement;
        materialElement.type = "Material"_L1;
        materialElement.properties.insert("type"_L1, "MaterialType.transparency"_L1);
        materialElement.properties.insert("child"_L1, QVariant::fromValue(containerElement));

        if (!listDropShadow.isEmpty()) {
            Element decorationElement;
            decorationElement.type = "BoxDecoration"_L1;

            decorationElement.properties.insert("boxShadow"_L1, listDropShadow);
            element->type = "Container"_L1;
            element->properties.insert("decoration"_L1, QVariant::fromValue(decorationElement));
            element->properties.insert("child"_L1, QVariant::fromValue(materialElement));
        } else {
            *element = materialElement;
        }
    } else {
        containerElement.properties.insert("decoration"_L1, QVariant::fromValue(decorationElement));

        *element = containerElement;
    }

    if (diamondFill || (fillShadow && !patternFill)) {
        Element stack;
        stack.type = "Stack"_L1;
        stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
        const auto append = [&stack](const Element &child) {
            Element positioned;
            positioned.type = "Positioned.fill"_L1;
            positioned.properties.insert("child"_L1, QVariant::fromValue(child));
            stack.children.append(positioned);
        };
        if (fillShadow)
            append(*fillShadow);
        if (diamondFill)
            append(*diamondFill);
        append(*element);
        *element = stack;
    }
    if (gradientStroke)
        outputGradientStroke(shape, element, imports, exports);
    outputShapePatterns(shape, patternFill, patternStroke, element, imports, exports,
                        patternFill ? fillShadow : std::nullopt);

    return true;
}

std::optional<QPsdExporterFlutterPlugin::Element> QPsdExporterFlutterPlugin::diamondFillElement(
    const QPsdShapeLayerItem *shape, ImportData *imports, ExportData *exports) const
{
    const auto fill = shape->fillGradient();
    if (fill.type != "Dmnd" || fill.lut.size() < 2 || fill.extent <= 0)
        return std::nullopt;

    // The ramp with the colour and opacity stops, the interpolation method
    // and reverse applied; the diamond itself is computed by the shader
    QImage lut(int(fill.lut.size()), 1, QImage::Format_ARGB32);
    for (int i = 0; i < lut.width(); ++i)
        lut.setPixel(i, 0, fill.lut.at(i));
    const QString name = imageStore.save(imageFileName(shape->name() + "_diamond_lut"_L1, "PNG"_L1), lut, "PNG");
    if (name.isEmpty())
        return std::nullopt;

    // The outline in layer coordinates; none for a fill layer without a
    // vector mask (the whole box)
    const auto path = shape->pathInfo();
    QPainterPath outline;
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle: outline.addRect(path.rect); break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: outline.addRoundedRect(path.rect, path.radius, path.radius); break;
    case QPsdAbstractLayerItem::PathInfo::Path: outline = path.path; break;
    }

    const auto num = [](qreal v) { return QString::number(v, 'g', 10); };
    Element widget;
    widget.type = "PsdDiamondGradient"_L1;
    widget.properties.insert("lutAsset"_L1, u"\"%1\""_s.arg(imagePath(name)));
    widget.properties.insert("center"_L1, u"const Offset(%1, %2)"_s.arg(num(fill.center.x()), num(fill.center.y())));
    widget.properties.insert("angle"_L1, num(fill.angle));
    widget.properties.insert("extent"_L1, num(fill.extent));
    if (horizontalScale != 1.0 || verticalScale != 1.0)
        widget.properties.insert("scale"_L1, u"const Offset(%1, %2)"_s.arg(num(horizontalScale), num(verticalScale)));
    const auto info = shape->record().additionalLayerInformation();
    if (info.value("GdFl").canConvert<QPsdDescriptor>()
        && info.value("GdFl").value<QPsdDescriptor>().data().value("Dthr").toBool())
        widget.properties.insert("dither"_L1, true);
    if (path.type != QPsdAbstractLayerItem::PathInfo::None)
        outputPathProp(outline, &widget, imports, exports);
    imports->insert(u"./psd_diamond.dart"_s);
    m_needsDiamondWidget = true;
    return widget;
}

// The vector stroke (vstk) painted with a gradient: the outline stroked by
// QtPsdStroke with the Flutter gradient built from the decoded brush (its
// stops already carry the perceptual interpolation), placed over the shape.
void QPsdExporterFlutterPlugin::outputGradientStroke(const QPsdShapeLayerItem *shape, Element *element, ImportData *imports, ExportData *exports) const
{
    const QPen pen = shape->pen();
    const QGradient *g = pen.brush().gradient();
    const QRectF layerRect(QPointF(0, 0), QSizeF(shape->rect().size()));
    const auto path = shape->pathInfo();
    QPainterPath outline;
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: outline.addRect(layerRect); break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle: outline.addRect(path.rect); break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: outline.addRoundedRect(path.rect, path.radius, path.radius); break;
    case QPsdAbstractLayerItem::PathInfo::Path: outline = path.path; break;
    }
    if (!g || outline.isEmpty() || layerRect.isEmpty() || g->stops().isEmpty()) {
        reportUnsupported(shape, u"gradient stroke"_s);
        return;
    }
    if (pen.style() != Qt::SolidLine)
        reportUnsupported(shape, u"gradient stroke dash"_s);

    Element gradient;
    QLinearGradient mapped;
    const QTransform t = pen.brush().transform();
    if (!t.isIdentity() && g->type() == QGradient::LinearGradient) {
        const auto *l = static_cast<const QLinearGradient *>(g);
        mapped = QLinearGradient(t.map(l->start()), t.map(l->finalStop()));
        mapped.setStops(l->stops());
        g = &mapped;
    }
    outputGradient(g, layerRect, &gradient);

    int position = 2;
    switch (shape->strokeAlignment()) {
    case QPsdShapeLayerItem::StrokeOutside: position = 0; break;
    case QPsdShapeLayerItem::StrokeInside: position = 1; break;
    default: break;
    }
    Element widget;
    widget.type = "QtPsdStroke"_L1;
    outputPathProp(outline, &widget, imports, exports);
    widget.properties.insert("width"_L1, computeStrokeWidth(pen, unitScale));
    widget.properties.insert("position"_L1, position);
    widget.properties.insert("gradient"_L1, QVariant::fromValue(gradient));
    widget.properties.insert("gradientRect"_L1, u"Rect.fromLTWH(0, 0, %1, %2)"_s
        .arg(layerRect.width() * horizontalScale).arg(layerRect.height() * verticalScale));
    saveStaticFile("qtpsd_stroke.dart"_L1);
    imports->insert(u"./qtpsd_stroke.dart"_s);

    Element stroke;
    stroke.type = "Positioned.fill"_L1;
    stroke.properties.insert("child"_L1, QVariant::fromValue(widget));
    Element content;
    content.type = "Positioned.fill"_L1;
    content.properties.insert("child"_L1, QVariant::fromValue(*element));
    Element stack;
    stack.type = "Stack"_L1;
    stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    stack.children.append(content);
    stack.children.append(stroke);
    *element = stack;
}

bool QPsdExporterFlutterPlugin::outputImage(const QModelIndex &imageIndex, Element *element, ImportData *imports) const
{
    const auto *image = dynamic_cast<const QPsdImageLayerItem *>(model()->layerItem(imageIndex));

    // Satin and inner glow are drawn by outputInnerEffects(), which reports
    // what it leaves out of them; the image a Native Button names
    // (isMergedSourceLayer()) has them baked by its export hint
    const bool innerEffects = image && (!image->satin().isEmpty() || !image->innerGlow().isEmpty())
        && !isMergedSourceLayer(image);
    // The gradient overlay is drawn, or reported, by outputGradientOverlay()
    const bool gradientOverlay = image && image->hasGradientOverlay() && !isMergedSourceLayer(image);
    LayerImageEffects effects = LayerImageEffects::OmitEffects;
    if (gradientOverlay)
        effects = LayerImageEffects::OmitInnerEffectsAndGradientOverlayDrawnNatively;
    else if (innerEffects)
        effects = LayerImageEffects::OmitInnerEffectsDrawnNatively;
    QString name = saveLayerImage(image, effects);
    // A layer without pixels has no asset; Image.asset("assets/images/")
    // would paint Flutter's error placeholder
    if (name.isEmpty())
        return false;

    element->type = "Image.asset";
    element->noNamedParam = u"\"%1\""_s.arg(imagePath(name));
    outputRectProp(image->rect(), element);
    element->properties.insert("fit", "BoxFit.contain");
    // The stroke layer effect is drawn by outputStrokeEffect()
    if (innerEffects) {
        // Photoshop stacks satin and inner glow above the gradient overlay
        if (gradientOverlay)
            outputGradientOverlay(image, element, imports);
        outputInnerEffects(image, element, imports);
    }

    return true;
}

namespace {
using FlutterElement = QPsdExporterFlutterPlugin::Element;

// Replaces the first Image.asset in the element tree (the layer raster) with
// wrap(it); returns false when there is none
bool wrapLayerImage(FlutterElement *element, const std::function<FlutterElement(const FlutterElement &)> &wrap)
{
    if (element->type == "Image.asset"_L1 || element->layerImage) {
        *element = wrap(*element);
        return true;
    }
    const QVariant child = element->properties.value("child"_L1);
    if (child.typeId() == qMetaTypeId<FlutterElement>()) {
        FlutterElement c = child.value<FlutterElement>();
        if (wrapLayerImage(&c, wrap)) {
            element->properties.insert("child"_L1, QVariant::fromValue(c));
            return true;
        }
    }
    for (auto &c : element->children) {
        if (wrapLayerImage(&c, wrap))
            return true;
    }
    return false;
}

std::optional<FlutterElement> findLayerImage(const FlutterElement &element)
{
    std::optional<FlutterElement> found;
    FlutterElement copy = element;
    wrapLayerImage(&copy, [&](const FlutterElement &image) {
        found = image;
        return image;
    });
    return found;
}

// The Image.asset of the layer raster itself, below the effects around it
// (their first child is always the content)
std::optional<FlutterElement> findLayerAsset(const FlutterElement &element)
{
    if (element.type == "Image.asset"_L1)
        return element;
    const QVariant child = element.properties.value("child"_L1);
    if (child.typeId() == qMetaTypeId<FlutterElement>()) {
        if (const auto found = findLayerAsset(child.value<FlutterElement>()))
            return found;
    }
    for (const auto &c : element.children) {
        if (const auto found = findLayerAsset(c))
            return found;
    }
    return std::nullopt;
}

QString dartDouble(qreal value)
{
    return QString::number(value, 'g', 6);
}

// The widgets of saveTo() that paint their child between canvas.saveLayer()
// and restore(). The child must paint on that same canvas: a widget with a
// compositing layer of its own (Opacity, ColorFiltered, ImageFiltered) ends
// the canvas, so its content would miss the blend, opacity, clip or mask.
// PsdAdjustment, PsdBlend, PsdCameraRaw and PsdBevel belong to them: they
// capture their children in paint(), which a child with a layer of its own
// could not repeat.
bool isSaveLayerWidget(const QString &type)
{
    static const QSet<QString> types = {
        u"PsdNativeBlend"_s, u"PsdLayerEffect"_s, u"PsdClipGroup"_s,
        u"PsdClipped"_s, u"PsdMaskGroup"_s, u"PsdMaskApply"_s,
        u"PsdAdjustment"_s, u"PsdBlend"_s, u"PsdCameraRaw"_s,
        u"PsdBevel"_s,
    };
    return types.contains(type);
}

// Turns every Opacity below a saveLayer widget into a PsdLayerEffect (same
// arguments), which applies the opacity on the canvas. inSaveLayer: element
// itself is below one. Returns whether anything was replaced.
bool keepOpacityInSaveLayer(FlutterElement *element, bool inSaveLayer)
{
    bool changed = false;
    if (inSaveLayer && element->type == "Opacity"_L1) {
        element->type = "PsdLayerEffect"_L1;
        changed = true;
    }
    const bool below = inSaveLayer || isSaveLayerWidget(element->type);
    for (auto it = element->properties.begin(); it != element->properties.end(); ++it) {
        if (it->typeId() != qMetaTypeId<FlutterElement>())
            continue;
        FlutterElement e = it->value<FlutterElement>();
        if (keepOpacityInSaveLayer(&e, below)) {
            *it = QVariant::fromValue(e);
            changed = true;
        }
    }
    for (auto &child : element->children)
        changed |= keepOpacityInSaveLayer(&child, below);
    return changed;
}
} // namespace

QImage QPsdExporterFlutterPlugin::patternOverlayImage(const QPsdAbstractLayerItem *item) const
{
    const QPsdPatternFill *fill = item ? item->patternFill() : nullptr;
    const auto *guiModel = model()->guiLayerTreeItemModel();
    if (!fill || !guiModel || fill->opacity() <= 0)
        return {};
    return guiModel->patternImage(fill->patternID());
}

std::optional<QPsdExporterFlutterPlugin::Element> QPsdExporterFlutterPlugin::patternElement(
    const QPsdAbstractLayerItem *item, const QString &patternId, qreal scale, qreal angle, const QPointF &phase,
    const QPainterPath &outline, qreal strokeWidth, int strokePosition, qreal opacity,
    ImportData *imports, ExportData *exports) const
{
    const auto *guiModel = model()->guiLayerTreeItemModel();
    const QImage tile = guiModel && !patternId.isEmpty() ? guiModel->patternImage(patternId) : QImage();
    if (tile.isNull())
        return std::nullopt;
    // Only the tile: the shader repeats it, nothing is rendered here
    const QString name = imageStore.save(imageFileName(item->name() + "_pattern"_L1, "PNG"_L1), tile, "PNG");
    if (name.isEmpty())
        return std::nullopt;

    // Tile pixels to the widget, as QPsdView paints a pattern: the tile
    // scaled to the rounded size (QImage::scaled), then
    // QPsdPatternFill::brushTransform (document origin, angle, phase), then
    // the export's unit scale
    qreal sx = 1;
    qreal sy = 1;
    if (scale > 0 && scale != 1.0) {
        sx = qMax(1, qRound(tile.width() * scale)) / qreal(tile.width());
        sy = qMax(1, qRound(tile.height() * scale)) / qreal(tile.height());
    }
    const QTransform m = QTransform::fromScale(sx, sy)
        * QPsdPatternFill::brushTransform(angle, phase, -QPointF(item->rect().topLeft()))
        * QTransform::fromScale(horizontalScale, verticalScale);
    const auto num = [](qreal v) { return QString::number(qFuzzyIsNull(v) ? 0.0 : v, 'g', 10); };
    // Column-major Matrix4
    const QStringList matrix = {
        num(m.m11()), num(m.m12()), u"0"_s, u"0"_s,
        num(m.m21()), num(m.m22()), u"0"_s, u"0"_s,
        u"0"_s, u"0"_s, u"1"_s, u"0"_s,
        num(m.dx()), num(m.dy()), u"0"_s, u"1"_s,
    };

    Element widget;
    widget.type = "QtPsdPattern"_L1;
    widget.properties.insert("asset"_L1, u"\"%1\""_s.arg(imagePath(name)));
    widget.properties.insert("matrix"_L1, u"const <double>[%1]"_s.arg(matrix.join(", "_L1)));
    if (!outline.isEmpty())
        outputPathProp(outline, &widget, imports, exports);
    if (strokeWidth > 0) {
        widget.properties.insert("strokeWidth"_L1, strokeWidth);
        widget.properties.insert("strokePosition"_L1, strokePosition);
    }
    if (opacity < 1.0)
        widget.properties.insert("opacity"_L1, std::clamp(opacity, 0.0, 1.0));
    // Pixel for pixel when the tile is only moved by whole pixels; sampled
    // (with mipmaps when it shrinks) otherwise
    const bool pixelExact = m.type() <= QTransform::TxTranslate
        && m.dx() == std::round(m.dx()) && m.dy() == std::round(m.dy());
    widget.properties.insert("filterQuality"_L1, pixelExact ? u"FilterQuality.none"_s
                             : (sx < 1 || sy < 1) ? u"FilterQuality.medium"_s : u"FilterQuality.low"_s);
    saveStaticFile("qtpsd_stroke.dart"_L1);
    saveStaticFile("qtpsd_pattern.dart"_L1);
    imports->insert(u"./qtpsd_pattern.dart"_s);
    return widget;
}

void QPsdExporterFlutterPlugin::outputShapePatterns(const QPsdShapeLayerItem *shape, bool fill, bool stroke, Element *element,
                                                    ImportData *imports, ExportData *exports,
                                                    const std::optional<Element> &below) const
{
    const QPsdPatternFill *overlay = patternOverlayImage(shape).isNull() ? nullptr : shape->patternFill();
    if (!fill && !stroke && !overlay)
        return;

    // The shape's outline in layer coordinates; none for a fill layer
    // without a vector mask (the whole box)
    const auto path = shape->pathInfo();
    QPainterPath outline;
    switch (path.type) {
    case QPsdAbstractLayerItem::PathInfo::None: break;
    case QPsdAbstractLayerItem::PathInfo::Rectangle: outline.addRect(path.rect); break;
    case QPsdAbstractLayerItem::PathInfo::RoundedRectangle: outline.addRoundedRect(path.rect, path.radius, path.radius); break;
    case QPsdAbstractLayerItem::PathInfo::Path: outline = path.path; break;
    }

    const auto filled = [](const Element &child) {
        Element positioned;
        positioned.type = "Positioned.fill"_L1;
        positioned.properties.insert("child"_L1, QVariant::fromValue(child));
        return positioned;
    };
    QList<Element> layers;
    if (below)
        layers.append(filled(*below));
    if (fill) {
        // Under the shape element (its Border and interaction), over its
        // shadow (below)
        const auto widget = patternElement(shape, shape->vscgPatternId(), shape->vscgPatternScale(),
                                           shape->vscgPatternAngle(), QPointF(), outline, 0, 2, 1.0,
                                           imports, exports);
        if (widget)
            layers.append(filled(*widget));
        else
            reportUnsupported(shape, u"pattern fill"_s);
    }
    layers.append(filled(*element));
    if (stroke) {
        const QPen pen = shape->pen();
        QPainterPath strokeOutline = outline;
        if (strokeOutline.isEmpty())
            strokeOutline.addRect(QRectF(QPointF(0, 0), QSizeF(shape->rect().size())));
        int position = 2;
        switch (shape->strokeAlignment()) {
        case QPsdShapeLayerItem::StrokeOutside: position = 0; break;
        case QPsdShapeLayerItem::StrokeInside: position = 1; break;
        default: break;
        }
        // The stroke opacity is in the pen colour's alpha (as QPsdView
        // applies it to the pattern)
        const auto widget = patternElement(shape, shape->strokePatternId(), shape->strokePatternScale(),
                                           shape->strokePatternAngle(), shape->strokePatternPhase(),
                                           strokeOutline, computeStrokeWidth(pen, unitScale), position,
                                           pen.color().alphaF(), imports, exports);
        if (widget) {
            if (pen.style() != Qt::SolidLine)
                reportUnsupported(shape, u"pattern stroke dash"_s);
            layers.append(filled(*widget));
        } else {
            reportUnsupported(shape, u"pattern stroke"_s);
        }
    }
    QString overlayBlend;
    if (overlay) {
        // Over the shape (fill and stroke), inside its outline, at the
        // effect's opacity and blend mode
        const auto widget = patternElement(shape, overlay->patternID(), overlay->scale() / 100.0,
                                           overlay->angle(), overlay->phase(), outline, 0, 2, 1.0,
                                           imports, exports);
        if (widget) {
            const QPsdBlend::Mode mode = overlay->blendMode();
            if (mode != QPsdBlend::Normal && mode != QPsdBlend::Invalid) {
                overlayBlend = flutterBlendMode(mode);
                if (overlayBlend.isEmpty())
                    reportUnsupported(shape, u"pattern overlay effect blend mode %1"_s.arg(flutterBlendName(mode)));  // drawn as normal
            }
            Element blend;
            blend.type = "PsdNativeBlend"_L1;
            blend.properties.insert("blendMode"_L1, overlayBlend.isEmpty() ? u"BlendMode.srcOver"_s : overlayBlend);
            blend.properties.insert("opacity"_L1, std::clamp(overlay->opacity(), 0.0, 1.0));
            blend.properties.insert("child"_L1, QVariant::fromValue(*widget));
            layers.append(filled(blend));
            m_needsBlendWidget = true;
            imports->insert("package:flutter/rendering.dart"_L1);
        } else {
            reportUnsupported(shape, u"pattern overlay effect"_s);
        }
    }
    if (layers.size() == 1)
        return;

    Element stack;
    stack.type = "Stack"_L1;
    stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    stack.children = layers;
    if (!overlayBlend.isEmpty()) {
        // In a layer of its own, so the overlay blends with the shape only
        Element isolated;
        isolated.type = "PsdNativeBlend"_L1;
        isolated.properties.insert("blendMode"_L1, "BlendMode.srcOver"_L1);
        isolated.properties.insert("child"_L1, QVariant::fromValue(stack));
        *element = isolated;
    } else {
        *element = stack;
    }
}

void QPsdExporterFlutterPlugin::outputPatternOverlay(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    QImage pattern = patternOverlayImage(item);
    const QRect rect = item->rect();
    if (pattern.isNull() || rect.isEmpty() || !findLayerImage(*element))
        return;
    const QPsdPatternFill &fill = *item->patternFill();

    // The pattern tiled over the layer rect the way QPsdView paints it:
    // scaled by the fill's scale, anchored at the document origin, turned
    // counterclockwise by the angle and shifted by the phase
    const qreal sc = fill.scale() / 100.0;
    if (sc > 0 && sc != 1.0) {
        pattern = pattern.scaled(qMax(1, qRound(pattern.width() * sc)),
                                 qMax(1, qRound(pattern.height() * sc)),
                                 Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    QBrush brush(pattern);
    brush.setTransform(fill.brushTransform(-QPointF(rect.topLeft())));
    QImage tiled(rect.size(), QImage::Format_ARGB32_Premultiplied);
    if (tiled.isNull())
        return;
    tiled.fill(Qt::transparent);
    {
        QPainter painter(&tiled);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(tiled.rect(), brush);
    }
    const QString name = imageStore.save(imageFileName(item->name() + "_pattern"_L1, "PNG"_L1), tiled, "PNG");
    if (name.isEmpty())
        return;

    const qreal opacity = std::clamp(fill.opacity(), 0.0, 1.0);
    const QPsdBlend::Mode mode = fill.blendMode();
    const QString blend = mode == QPsdBlend::Normal || mode == QPsdBlend::Invalid
        ? QString() : flutterBlendMode(mode);
    if (blend.isEmpty() && mode != QPsdBlend::Normal && mode != QPsdBlend::Invalid)
        reportUnsupported(item, u"pattern overlay effect blend mode %1"_s.arg(flutterBlendName(mode)));  // drawn as normal

    m_needsBlendWidget = true;
    imports->insert("package:flutter/rendering.dart"_L1);
    wrapLayerImage(element, [&](const Element &image) {
        Element overlayImage;
        overlayImage.type = "Image.asset"_L1;
        overlayImage.noNamedParam = u"\"%1\""_s.arg(imagePath(name));
        outputRectProp(rect, &overlayImage);
        overlayImage.properties.insert("fit"_L1, "BoxFit.fill"_L1);

        Element stack;
        stack.type = "Stack"_L1;
        stack.children.append(image);
        // Normal: the pattern at the effect's opacity over the content,
        // inside the content's alpha (srcATop). Other modes: the pattern
        // blended onto the content, then the content's alpha put back with
        // dstIn.
        Element overlay;
        overlay.type = "PsdNativeBlend"_L1;
        overlay.properties.insert("blendMode"_L1, blend.isEmpty() ? u"BlendMode.srcATop"_s : blend);
        overlay.properties.insert("opacity"_L1, opacity);
        overlay.properties.insert("child"_L1, QVariant::fromValue(overlayImage));
        stack.children.append(overlay);
        if (!blend.isEmpty()) {
            Element alpha;
            alpha.type = "PsdNativeBlend"_L1;
            alpha.properties.insert("blendMode"_L1, "BlendMode.dstIn"_L1);
            alpha.properties.insert("child"_L1, QVariant::fromValue(image));
            stack.children.append(alpha);
        }
        // In a layer of its own, so the backdrop stays out of the blend
        Element isolated;
        isolated.type = "PsdNativeBlend"_L1;
        isolated.properties.insert("blendMode"_L1, "BlendMode.srcOver"_L1);
        isolated.properties.insert("child"_L1, QVariant::fromValue(stack));
        return isolated;
    });
}

namespace {
// The enabled IrGl / ChFX descriptor of the layer (lmfx, else lfx2), empty
// when there is none
QHash<QByteArray, QVariant> innerEffectDescriptor(const QPsdAbstractLayerItem *item, const QByteArray &key)
{
    const auto info = item->record().additionalLayerInformation();
    for (const char *block : { "lmfx", "lfx2" }) {
        if (!info.contains(block) || !info.value(block).canConvert<QPsdDescriptor>())
            continue;
        const auto fx = info.value(block).value<QPsdDescriptor>().data();
        const QVariant v = fx.value(key);
        if (v.canConvert<QPsdDescriptor>())
            return v.value<QPsdDescriptor>().data();
    }
    return {};
}

qreal innerEffectNumber(const QHash<QByteArray, QVariant> &data, const QByteArray &key, qreal defaultValue = 0)
{
    const auto it = data.constFind(key);
    if (it == data.constEnd())
        return defaultValue;
    bool ok = true;
    const qreal v = it->metaType() == QMetaType::fromType<QPsdUnitFloat>()
        ? it->value<QPsdUnitFloat>().value() : it->toDouble(&ok);
    return ok && std::isfinite(v) ? v : defaultValue;
}

// A contour (TrnS) other than the linear default
bool innerEffectCurvedContour(const QVariant &contour)
{
    if (!contour.canConvert<QPsdDescriptor>())
        return false;
    const auto points = contour.value<QPsdDescriptor>().data().value("Crv ").toList();
    for (const auto &point : points) {
        const auto p = point.value<QPsdDescriptor>().data();
        if (qAbs(innerEffectNumber(p, "Hrzn") - innerEffectNumber(p, "Vrtc")) > 0.5)
            return true;
    }
    return false;
}

FlutterElement flutterPositioned(qreal left, qreal top, qreal width, qreal height, const FlutterElement &child)
{
    FlutterElement e;
    e.type = "Positioned"_L1;
    e.properties.insert("left"_L1, left);
    e.properties.insert("top"_L1, top);
    e.properties.insert("width"_L1, width);
    e.properties.insert("height"_L1, height);
    e.properties.insert("child"_L1, QVariant::fromValue(child));
    return e;
}

FlutterElement flutterSizedBox(qreal width, qreal height)
{
    FlutterElement e;
    e.type = "SizedBox"_L1;
    e.properties.insert("width"_L1, width);
    e.properties.insert("height"_L1, height);
    return e;
}

// A PsdLayerEffect around child: its filters, blend mode and opacity are
// set by the caller
FlutterElement flutterLayerEffect(const FlutterElement &child)
{
    FlutterElement e;
    e.type = "PsdLayerEffect"_L1;
    e.properties.insert("child"_L1, QVariant::fromValue(child));
    return e;
}

FlutterElement flutterBlend(const QString &mode, const FlutterElement &child, qreal opacity = 1.0)
{
    FlutterElement e = flutterLayerEffect(child);
    if (mode != "BlendMode.srcOver"_L1)
        e.properties.insert("blendMode"_L1, mode);
    if (opacity < 1.0)
        e.properties.insert("opacity"_L1, opacity);
    return e;
}

FlutterElement flutterBlurred(const FlutterElement &child, qreal sigma)
{
    if (sigma <= 0)
        return child;
    FlutterElement e = flutterLayerEffect(child);
    e.properties.insert("imageFilter"_L1,
                        u"ui.ImageFilter.blur(sigmaX: %1, sigmaY: %1, tileMode: TileMode.decal)"_s.arg(dartDouble(sigma)));
    return e;
}

FlutterElement flutterWhiteBox(qreal width, qreal height)
{
    FlutterElement e = flutterSizedBox(width, height);
    e.type = "Container"_L1;
    e.properties.insert("color"_L1, "Colors.white"_L1);
    return e;
}

FlutterElement flutterPositionedFill(const FlutterElement &child)
{
    FlutterElement e;
    e.type = "Positioned.fill"_L1;
    e.properties.insert("child"_L1, QVariant::fromValue(child));
    return e;
}

FlutterElement flutterStack(const QList<FlutterElement> &children, bool clipNone = false)
{
    FlutterElement e;
    e.type = "Stack"_L1;
    if (clipNone)
        e.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    e.children = children;
    return e;
}
} // namespace

QPsdExporterFlutterPlugin::Element QPsdExporterFlutterPlugin::innerEffectElement(
        const QPsdAbstractLayerItem *item, const Element &content, const Element &raw,
        const Element &mask, qreal pad, const QString &name,
        const QColor &color, qreal opacity, QPsdBlend::Mode mode) const
{
    const qreal w = item->rect().width() * horizontalScale;
    const qreal h = item->rect().height() * verticalScale;
    const qreal pw = w + 2 * pad;
    const qreal ph = h + 2 * pad;
    const QString blend = mode == QPsdBlend::Normal ? QString() : flutterBlendMode(mode);
    if (blend.isEmpty() && mode != QPsdBlend::Normal)
        reportUnsupported(item, u"%1 effect blend mode %2"_s.arg(name, flutterBlendName(mode)));  // drawn as normal

    Element colored = flutterLayerEffect(mask);
    colored.properties.insert("colorFilter"_L1,
                              u"ColorFilter.mode(%1, BlendMode.srcIn)"_s.arg(colorValue(color)));

    // Normal: srcATop keeps the effect inside the content's alpha.
    // Other modes blend onto the content and also paint where it is
    // transparent; dstIn puts its alpha back.
    QList<Element> layers = {
        flutterSizedBox(pw, ph),
        flutterPositioned(pad, pad, w, h, content),
        flutterPositionedFill(flutterBlend(blend.isEmpty() ? u"BlendMode.srcATop"_s : blend, colored, opacity)),
    };
    if (!blend.isEmpty())
        layers.append(flutterPositioned(pad, pad, w, h, flutterBlend(u"BlendMode.dstIn"_s, raw)));
    // In a layer of its own, so the backdrop stays out of the blend
    const Element isolated = flutterBlend(u"BlendMode.srcOver"_s, flutterStack(layers));

    Element box = flutterSizedBox(w, h);
    box.properties.insert("child"_L1, QVariant::fromValue(
        flutterStack({ flutterPositioned(-pad, -pad, pw, ph, isolated) }, true)));
    return box;
}

// Satin and inner glow, after QPsdView (QtPsdGui::applyInnerEffects()): a
// mask of the layer's alpha, filled with the effect colour at the effect
// opacity and blended with the effect's mode onto the layer's own pixels,
// inside their alpha. The masks are widgets over the image asset, in a box
// padded by how far the blur and the offset reach; every filter and blend is
// a PsdLayerEffect (one saveLayer whose Paint carries it), since the
// compositing layers of ColorFiltered and ImageFiltered would escape an
// enclosing saveLayer:
//  satin               blur(alpha moved +d xor alpha moved -d), inverted
//                      when "Invert" is on
//  inner glow, edge    blur(1 - alpha), stretched by the range and the choke
//  inner glow, center  blur(alpha)
// Satin is drawn first and the inner glow above it, as QPsdView does.
// What the widgets cannot draw (contour, noise, jitter, a gradient glow, the
// precise technique, a blend mode without a Flutter BlendMode) is left out
// and reported.
void QPsdExporterFlutterPlugin::outputInnerEffects(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    const QRect rect = item->rect();
    const QCborMap satin = item->satin();
    const QCborMap glow = item->innerGlow();
    if (rect.isEmpty() || (element->type != "Image.asset"_L1 && !element->layerImage)) {
        if (!satin.isEmpty())
            reportUnsupported(item, u"satin effect"_s);
        if (!glow.isEmpty())
            reportUnsupported(item, u"inner glow effect"_s);
        return;
    }
    m_needsLayerEffectWidget = true;
    imports->insert("package:flutter/rendering.dart"_L1);
    imports->insert("dart:ui as ui"_L1);

    const Element raw = *element;  // the alpha source of every mask
    const qreal w = rect.width() * horizontalScale;
    const qreal h = rect.height() * verticalScale;

    const auto apply = [&](const Element &content, const Element &mask, qreal pad,
                           const QString &name, const QCborMap &effect, QPsdBlend::Mode defaultMode) {
        QColor color(effect.value("color"_L1).toString());
        if (!color.isValid())
            color = Qt::black;
        const qreal opacity = std::clamp(effect.value("opacity"_L1).toDouble(1.0), 0.0, 1.0);
        QPsdBlend::Mode mode = QPsdBlend::from(effect.value("mode"_L1).toString().toLatin1());
        if (mode == QPsdBlend::Invalid)
            mode = defaultMode;
        Element box = innerEffectElement(item, content, raw, mask, pad, name, color, opacity, mode);
        box.layerImage = true;
        return box;
    };

    Element content = raw;
    if (!satin.isEmpty()) {
        const auto data = innerEffectDescriptor(item, "ChFX");
        if (innerEffectCurvedContour(data.value("MpgS")))
            reportUnsupported(item, u"satin effect contour"_s);
        const qreal size = std::clamp(satin.value("size"_L1).toDouble(), 0.0, 250.0) * unitScale;
        const qreal distance = std::clamp(satin.value("distance"_L1).toDouble(), 0.0, 250.0) * unitScale;
        const qreal angle = qDegreesToRadians(satin.value("angle"_L1).toDouble());
        // QPsdView's two box blurs of radius size / 2, as one Gaussian
        const qreal r = std::round(size / 2);
        const qreal sigma = r >= 1 ? std::sqrt(2 * r * (r + 1) / 3) : 0;
        const qreal pad = std::ceil(3 * sigma + distance + 2);
        const qreal pw = w + 2 * pad;
        const qreal ph = h + 2 * pad;
        const qreal dx = std::cos(angle) * distance;
        const qreal dy = -std::sin(angle) * distance;
        // Where only one of the two moved copies covers
        Element band = flutterStack({
            flutterSizedBox(pw, ph),
            flutterPositioned(pad + dx, pad + dy, w, h, raw),
            flutterPositioned(pad - dx, pad - dy, w, h, flutterBlend(u"BlendMode.xor"_s, raw)),
        });
        Element mask = flutterBlurred(band, sigma);
        if (satin.value("invert"_L1).toBool()) {
            mask = flutterStack({ flutterWhiteBox(pw, ph),
                                  flutterPositionedFill(flutterBlend(u"BlendMode.dstOut"_s, mask)) });
        }
        content = apply(content, mask, pad, u"satin"_s, satin, QPsdBlend::Multiply);
    }
    if (!glow.isEmpty()) {
        const auto data = innerEffectDescriptor(item, "IrGl");
        if (innerEffectCurvedContour(data.value("TrnS")))
            reportUnsupported(item, u"inner glow effect contour"_s);
        if (data.contains("Grad") && !data.contains("Clr "))
            reportUnsupported(item, u"inner glow effect gradient"_s);
        if (innerEffectNumber(data, "Nose") > 0)
            reportUnsupported(item, u"inner glow effect noise"_s);
        if (innerEffectNumber(data, "ShdN") > 0)
            reportUnsupported(item, u"inner glow effect jitter"_s);
        if (data.value("GlwT").value<QPsdEnum>().value() == "PrBL")
            reportUnsupported(item, u"inner glow effect technique precise"_s);
        // Only Photoshop's default range is calibrated (psd-zoo effect/inner_glow)
        if (qAbs(innerEffectNumber(data, "Inpr", 50) - 50) > 0.5)
            reportUnsupported(item, u"inner glow effect range"_s);
        const qreal size = std::clamp(glow.value("size"_L1).toDouble(), 0.0, 250.0) * unitScale;
        const qreal choke = std::clamp(glow.value("choke"_L1).toDouble() / 100, 0.0, 0.99);
        const bool center = glow.value("center"_L1).toBool();
        // Center: QPsdView's triangle blur of half-width size (sigma =
        // size / sqrt(6)); edge: the blurred outside, which the range of 50 %
        // stretches to full strength at the edge. Edge sigma and stretch are
        // fitted to Photoshop's composite of psd-zoo effect/inner_glow.
        const qreal sigma = size * (center ? 0.41 : 0.45);
        const qreal pad = std::ceil(3 * sigma + 2);
        const qreal pw = w + 2 * pad;
        const qreal ph = h + 2 * pad;
        Element mask;
        if (center) {
            mask = flutterBlurred(flutterStack({ flutterSizedBox(pw, ph), flutterPositioned(pad, pad, w, h, raw) }), sigma);
        } else {
            mask = flutterBlurred(flutterStack({ flutterWhiteBox(pw, ph),
                                                 flutterPositioned(pad, pad, w, h, flutterBlend(u"BlendMode.dstOut"_s, raw)) }),
                                  sigma);
            // The range (50 %) doubles the blurred mask, the choke stretches it further
            const qreal k = 2 / (1 - choke);
            if (qAbs(k - 1) > 1e-3) {
                Element stretched = flutterLayerEffect(mask);
                stretched.properties.insert("colorFilter"_L1,
                    u"const ColorFilter.matrix(<double>[1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, %1, 0])"_s
                        .arg(dartDouble(k)));
                mask = stretched;
            }
        }
        content = apply(content, mask, pad, u"inner glow"_s, glow, QPsdBlend::Screen);
    }
    *element = content;
}

namespace {
// The enabled effects of one kind (key, or the list multi) of a layer, in the
// order Photoshop stores them (top one first); empty when the effects are off
QList<QHash<QByteArray, QVariant>> flutterEffectEntries(const QPsdAbstractLayerItem *item,
                                                        const QByteArray &key, const QByteArray &multi)
{
    QList<QHash<QByteArray, QVariant>> ret;
    const auto info = item->record().additionalLayerInformation();
    const QVariant block = info.contains("lmfx") ? info.value("lmfx") : info.value("lfx2");
    if (!block.canConvert<QPsdDescriptor>())
        return ret;
    const auto fx = block.value<QPsdDescriptor>().data();
    if (!fx.value("masterFXSwitch", true).toBool())
        return ret;
    const QVariantList entries = fx.contains(multi) ? fx.value(multi).toList() : QVariantList{ fx.value(key) };
    for (const auto &entry : entries) {
        if (!entry.canConvert<QPsdDescriptor>())
            continue;
        const auto data = entry.value<QPsdDescriptor>().data();
        if (data.value("enab", false).toBool())
            ret.append(data);
    }
    return ret;
}
} // namespace

// Inner Shadow (IrSh), after QPsdView (QPsdAbstractItem::applyEffectsInside()):
//  blur(grow(1 - alpha moved away from the light, by the choke))
// coloured and blended onto the layer inside its alpha, all with widgets as
// in outputInnerEffects(). Several shadows are drawn bottom one first.
// Not drawn and reported: a contour, noise, a blend mode without a Flutter
// BlendMode (the shadow is then drawn as normal), a Fill below 100 %, and the
// whole shadow when the layer's transparency does not shape its effects.
void QPsdExporterFlutterPlugin::outputInnerShadow(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    if (isMergedSourceLayer(item))
        return;
    const auto shadows = flutterEffectEntries(item, "IrSh", "innerShadowMulti");
    if (shadows.isEmpty())
        return;
    const auto asset = findLayerAsset(*element);  // the alpha source of every mask
    if (!asset || item->rect().isEmpty() || !item->transparencyShapesLayer()) {
        reportUnsupported(item, u"inner shadow effect"_s);
        return;
    }
    const qreal w = item->rect().width() * horizontalScale;
    const qreal h = item->rect().height() * verticalScale;

    for (auto it = shadows.crbegin(); it != shadows.crend(); ++it) {
        const auto &data = *it;
        const qreal opacity = std::clamp(innerEffectNumber(data, "Opct", 100) / 100, 0.0, 1.0);
        if (opacity <= 0)
            continue;
        if (innerEffectCurvedContour(data.value("TrnS")))
            reportUnsupported(item, u"inner shadow effect contour"_s);
        if (innerEffectNumber(data, "Nose") > 0)
            reportUnsupported(item, u"inner shadow effect noise"_s);
        // As for the gradient overlay: the Fill is in the asset's alpha or in
        // the opacity of the whole element, so it fades the shadow too
        if (item->fillOpacity() < 1.0)
            reportUnsupported(item, u"inner shadow effect under fill opacity"_s);

        QColor color = QtPsdGui::descriptorColor(data.value("Clr "));
        if (!color.isValid())
            color = Qt::black;
        QPsdBlend::Mode mode = QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value());
        if (mode == QPsdBlend::Invalid)
            mode = QPsdBlend::Multiply;

        const auto *guiModel = model()->guiLayerTreeItemModel();
        const qreal angle = qDegreesToRadians(data.value("uglg").toBool() && guiModel
                                                  ? guiModel->globalLightAngle()
                                                  : innerEffectNumber(data, "lagl", 120));
        const qreal distance = std::clamp(innerEffectNumber(data, "Dstn"), 0.0, 30000.0);
        // Photoshop moves the shadow by whole pixels, a half away from zero;
        // cos(120 deg) comes out a hair short of the half, which the rounding
        // to 2^-20 takes out
        const auto wholePixels = [](qreal v) { return std::round(std::round(v * 1048576) / 1048576); };
        const qreal dx = wholePixels(-std::cos(angle) * distance) * horizontalScale;
        const qreal dy = wholePixels(std::sin(angle) * distance) * verticalScale;

        const qreal size = std::clamp(innerEffectNumber(data, "blur"), 0.0, 250.0) * unitScale;
        const qreal choke = std::clamp(innerEffectNumber(data, "Ckmt") / 100, 0.0, 1.0) * size;
        // Photoshop's soft edge is a box as wide as the size applied twice.
        // The Gaussian closest to it in the composites of psd-zoo
        // effect/inner_shadow and combined_3 has a sigma of 0.42 of the size
        const qreal sigma = (size - choke) * 0.42;
        const qreal pad = std::ceil(3 * sigma + choke + std::max(std::abs(dx), std::abs(dy)) + 2);

        // Everything outside the moved layer
        Element mask = flutterStack({ flutterWhiteBox(w + 2 * pad, h + 2 * pad),
                                      flutterPositioned(pad + dx, pad + dy, w, h,
                                                        flutterBlend(u"BlendMode.dstOut"_s, *asset)) });
        if (choke > 0) {
            Element grown = flutterLayerEffect(mask);
            grown.properties.insert("imageFilter"_L1,
                                    u"ui.ImageFilter.dilate(radiusX: %1, radiusY: %1)"_s.arg(dartDouble(choke)));
            mask = grown;
        }
        *element = innerEffectElement(item, *element, *asset, flutterBlurred(mask, sigma), pad,
                                      u"inner shadow"_s, color, opacity, mode);
        m_needsLayerEffectWidget = true;
        imports->insert("package:flutter/rendering.dart"_L1);
        imports->insert("dart:ui as ui"_L1);
    }
}

// The gradient overlay of a raster layer, with the geometry and the colours
// of QPsdAbstractLayerItem::gradientOverlayImage(): a DecoratedBox with a
// Flutter gradient, evaluated while the app runs, over the layer element.
// Normal draws it with srcATop, which keeps it inside the layer's alpha.
// Other blend modes also paint where the layer is transparent; dstIn puts
// the layer's alpha back. All of it in a layer of its own, so the backdrop
// stays out. Nothing is painted into the layer image.
// Left out and reported: a diamond gradient (Flutter has none), and a blend
// mode without a Flutter BlendMode (the gradient is then drawn as normal).
// Reported too: a Fill below 100 %, which fades the drawn overlay.
void QPsdExporterFlutterPlugin::outputGradientOverlay(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    if (!item->hasGradientOverlay() || isMergedSourceLayer(item))
        return;
    const qreal w = item->rect().width() * horizontalScale;
    const qreal h = item->rect().height() * verticalScale;
    if (w <= 0 || h <= 0)
        return;
    const auto align = [&](const QPointF &p) {
        return u"Alignment(%1, %2)"_s.arg(p.x() * 2 / w - 1).arg(p.y() * 2 / h - 1);
    };

    const Element raw = *element;  // the alpha source
    const auto overlays = flutterEffectEntries(item, "GrFl", "gradientFillMulti");
    // The first overlay of the list is the top one
    for (auto it = overlays.crbegin(); it != overlays.crend(); ++it) {
        const auto &data = *it;
        const qreal opacity = std::clamp(innerEffectNumber(data, "Opct", 100) / 100, 0.0, 1.0);
        if (opacity <= 0)
            continue;
        const auto grad = data.value("Grad").value<QPsdDescriptor>().data();
        auto spec = QtPsdGui::gradientSpecFromDescriptor(data.value("Grad"),
                                                         QString::fromLatin1(data.value("gs99").value<QPsdEnum>().value()),
                                                         data.value("Rvrs").toBool());
        spec.easeWeight = QtPsdGui::gradientEaseWeight(spec.method, innerEffectNumber(grad, "Intr", 4096));
        QGradientStops stops = QtPsdGui::gradientStops(spec);
        const QByteArray type = data.value("Type").value<QPsdEnum>().value();
        if (type == "Dmnd" || stops.isEmpty()) {
            reportUnsupported(item, type == "Dmnd" ? u"diamond gradient overlay effect"_s : u"gradient overlay effect"_s);
            continue;
        }

        // The reference box: the layer, or the canvas when not aligned with it
        QRectF box(0, 0, w, h);
        if (!data.value("Algn", true).toBool() && !canvasSize().isEmpty()) {
            box = QRectF(-item->rect().x() * horizontalScale, -item->rect().y() * verticalScale,
                         canvasSize().width() * horizontalScale, canvasSize().height() * verticalScale);
        }
        const auto offset = data.value("Ofst").value<QPsdDescriptor>().data();
        const QPointF center = box.center()
            + QPointF(innerEffectNumber(offset, "Hrzn") / 100 * box.width(),
                      innerEffectNumber(offset, "Vrtc") / 100 * box.height());
        const qreal angle = qDegreesToRadians(innerEffectNumber(data, "Angl", 90));
        const qreal percent = innerEffectNumber(data, "Scl ", 100);
        const qreal scale = percent > 0 ? percent / 100 : 1.0;
        // The gradient direction (y down) and the extent of the box along it
        const QPointF dir(std::cos(angle), -std::sin(angle));
        const qreal length = std::max<qreal>(1e-6, (std::abs(box.width() * dir.x()) + std::abs(box.height() * dir.y())) * scale);

        Element gradient;
        if (type == "Rdl ") {
            gradient.type = "RadialGradient"_L1;
            gradient.properties.insert("center"_L1, align(center));
            gradient.properties.insert("radius"_L1, length / 2 / std::min(w, h));
        } else if (type == "Angl") {
            // Clockwise from the gradient angle, as Flutter sweeps; repeated,
            // since the directions before startAngle are before the first stop
            qreal start = std::fmod(-angle, 2 * M_PI);
            if (start < 0)
                start += 2 * M_PI;
            gradient.type = "SweepGradient"_L1;
            gradient.properties.insert("center"_L1, align(center));
            gradient.properties.insert("startAngle"_L1, start);
            gradient.properties.insert("endAngle"_L1, start + 2 * M_PI);
            gradient.properties.insert("tileMode"_L1, "TileMode.repeated"_L1);
        } else {
            gradient.type = "LinearGradient"_L1;
            gradient.properties.insert("begin"_L1, align(center - dir * length / 2));
            gradient.properties.insert("end"_L1, align(center + dir * length / 2));
            if (type == "Rflc") {
                // From the centre to both ends
                QGradientStops mirrored;
                for (auto s = stops.crbegin(); s != stops.crend(); ++s)
                    mirrored.append({ 0.5 - s->first / 2, s->second });
                for (const auto &s : std::as_const(stops))
                    mirrored.append({ 0.5 + s.first / 2, s.second });
                stops = mirrored;
            }
        }
        QVariantList positions;
        QVariantList colors;
        for (const auto &s : std::as_const(stops)) {
            positions.append(s.first);
            colors.append(colorValue(s.second));
        }
        gradient.properties.insert("stops"_L1, positions);
        gradient.properties.insert("colors"_L1, colors);

        const QPsdBlend::Mode mode = QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value());
        const bool normal = mode == QPsdBlend::Normal || mode == QPsdBlend::Invalid || mode == QPsdBlend::PassThrough;
        const QString blend = normal ? QString() : flutterBlendMode(mode);
        if (!normal && blend.isEmpty())
            reportUnsupported(item, u"gradient overlay effect blend mode %1"_s.arg(flutterBlendName(mode)));  // drawn as normal
        // Photoshop's Fill fades the pixels and not the effects. Here it is in
        // the asset's alpha or in the opacity of the whole layer element, so
        // it fades the overlay too
        if (item->fillOpacity() < 1.0)
            reportUnsupported(item, u"gradient overlay effect under fill opacity"_s);

        Element decoration;
        decoration.type = "BoxDecoration"_L1;
        decoration.properties.insert("gradient"_L1, QVariant::fromValue(gradient));
        Element painted;
        painted.type = "DecoratedBox"_L1;
        painted.properties.insert("decoration"_L1, QVariant::fromValue(decoration));

        QList<Element> layers = {
            flutterPositionedFill(*element),
            flutterPositionedFill(flutterBlend(blend.isEmpty() ? u"BlendMode.srcATop"_s : blend, painted, opacity)),
        };
        if (!blend.isEmpty())
            layers.append(flutterPositionedFill(flutterBlend(u"BlendMode.dstIn"_s, raw)));
        Element drawn = flutterSizedBox(w, h);
        drawn.properties.insert("child"_L1, QVariant::fromValue(
            flutterBlend(u"BlendMode.srcOver"_s, flutterStack(layers))));
        drawn.layerImage = true;
        *element = drawn;
        m_needsLayerEffectWidget = true;
        imports->insert("package:flutter/rendering.dart"_L1);
        imports->insert("dart:ui as ui"_L1);
    }
}

void QPsdExporterFlutterPlugin::outputStrokeEffect(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports, ExportData *exports) const
{
    if (!item || element->type.isEmpty())
        return;
    // Reported for hidden layers too, as the shared API and the other
    // exporters do
    const auto report = [&](const QString &attribute) { reportUnsupported(item, attribute); };

    QList<Element> strokes;
    for (const QPsdBorder *border : item->borders()) {
        if (!border || !border->isEnable() || border->size() <= 0 || border->opacity() <= 0)
            continue;
        // A Flutter BorderSide or Paint stroke is one solid colour
        if (border->fillType() == QPsdBorder::Gradient && border->gradientType() == "Dmnd") {
            report(u"diamond gradient stroke effect"_s);
            continue;
        }
        // A pattern stroke is drawn by QtPsdPattern (patternElement())

        QColor color = border->color();
        color.setAlphaF(color.alphaF() * std::clamp(border->opacity(), 0.0, 1.0));
        const qreal size = border->size();
        QString strokeAlign;
        switch (border->position()) {
        case QPsdBorder::Outer: strokeAlign = u"BorderSide.strokeAlignOutside"_s; break;
        case QPsdBorder::Center: strokeAlign = u"BorderSide.strokeAlignCenter"_s; break;
        case QPsdBorder::Inner: strokeAlign = u"BorderSide.strokeAlignInside"_s; break;
        }

        // The outline Photoshop strokes is the layer's transparency, in
        // layer coordinates: a rectangle (box, corner radius) or a path
        std::optional<QRectF> box;
        qreal radius = 0;
        QPainterPath outline;
        if (const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item)) {
            const auto path = shape->pathInfo();
            // A vector stroke (vstk) is part of the layer's pixels
            const QPen pen = shape->pen();
            const qreal penWidth = pen.style() == Qt::NoPen ? 0 : qMax<qreal>(1, pen.widthF());
            qreal grow = 0;
            switch (shape->strokeAlignment()) {
            case QPsdShapeLayerItem::StrokeCenter: grow = penWidth / 2; break;
            case QPsdShapeLayerItem::StrokeOutside: grow = penWidth; break;
            default: break;
            }
            switch (path.type) {
            case QPsdAbstractLayerItem::PathInfo::Rectangle:
            case QPsdAbstractLayerItem::PathInfo::RoundedRectangle:
                box = path.rect.adjusted(-grow, -grow, grow, grow);
                if (path.type == QPsdAbstractLayerItem::PathInfo::RoundedRectangle && path.radius > 0)
                    radius = path.radius + grow;
                break;
            case QPsdAbstractLayerItem::PathInfo::Path:
                outline = path.path;
                if (grow > 0) {
                    QPainterPathStroker stroker;
                    stroker.setWidth(grow * 2);
                    stroker.setJoinStyle(pen.joinStyle());
                    stroker.setCapStyle(pen.capStyle());
                    outline = outline.united(stroker.createStroke(path.path)).simplified();
                }
                break;
            case QPsdAbstractLayerItem::PathInfo::None:
                break;
            }
        } else if (item->type() == QPsdAbstractLayerItem::Image) {
            // A raster's outline is its alpha: native only when that is the
            // whole layer rect
            const QImage image = item->image();
            bool opaque = !image.isNull() && item->layerMask().isNull()
                && item->vectorMask().type == QPsdAbstractLayerItem::PathInfo::None;
            if (opaque && image.hasAlphaChannel()) {
                const QImage argb = image.convertToFormat(QImage::Format_ARGB32);
                for (int y = 0; opaque && y < argb.height(); ++y) {
                    const QRgb *line = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
                    for (int x = 0; x < argb.width(); ++x) {
                        if (qAlpha(line[x]) != 255) {
                            opaque = false;
                            break;
                        }
                    }
                }
            }
            if (opaque)
                box = QRectF(QPointF(0, 0), QSizeF(item->rect().size()));
        }

        Element stroke;
        if (border->fillType() == QPsdBorder::Pattern) {
            // The outline stroked by QtPsdStroke with the pattern's
            // ImageShader, tiled from the document origin
            QPainterPath patternOutline = outline;
            if (box) {
                patternOutline = QPainterPath();
                if (radius > 0)
                    patternOutline.addRoundedRect(*box, radius, radius);
                else
                    patternOutline.addRect(*box);
            }
            const QPsdPatternFill *fill = border->patternFill();
            const auto widget = fill && !patternOutline.isEmpty()
                ? patternElement(item, fill->patternID(), fill->scale() / 100.0, fill->angle(), fill->phase(),
                                 patternOutline, size * unitScale,
                                 border->position() == QPsdBorder::Outer ? 0
                                     : border->position() == QPsdBorder::Inner ? 1 : 2,
                                 border->opacity(), imports, exports)
                : std::nullopt;
            if (!widget) {
                report(u"pattern stroke effect"_s);
                continue;
            }
            stroke.type = "Positioned.fill"_L1;
            stroke.properties.insert("child"_L1, QVariant::fromValue(*widget));
        } else if (border->fillType() == QPsdBorder::Gradient) {
            // Drawn by QtPsdStroke: the outline stroked with a Flutter
            // gradient
            QPainterPath gradientOutline = outline;
            if (box) {
                gradientOutline = QPainterPath();
                if (radius > 0)
                    gradientOutline.addRoundedRect(*box, radius, radius);
                else
                    gradientOutline.addRect(*box);
            }
            const QRectF layerRect(QPointF(0, 0), QSizeF(item->rect().size()));
            const auto spec = QtPsdGui::gradientSpecFromDescriptor(border->gradient(), border->gradientMethod(),
                                                                  border->isGradientReversed());
            QGradientStops stops = QtPsdGui::gradientStops(spec);
            if (gradientOutline.isEmpty() || layerRect.isEmpty() || stops.isEmpty()) {
                report(u"gradient stroke effect"_s);
                continue;
            }
            const QByteArray type = border->gradientType();
            // The gradient box of Photoshop: the content bounds grown by
            // the part of the stroke outside of them
            const qreal outset = border->position() == QPsdBorder::Outer ? size
                    : border->position() == QPsdBorder::Center ? size / 2.0 : 0.0;
            const QRectF gbox = layerRect.adjusted(-outset, -outset, outset, outset);
            const auto align = [&](const QPointF &p) {
                return u"Alignment(%1, %2)"_s.arg((p.x() - gbox.left()) * 2 / gbox.width() - 1)
                                              .arg((p.y() - gbox.top()) * 2 / gbox.height() - 1);
            };
            const qreal angle = qDegreesToRadians(border->gradientAngle());
            const qreal scale = border->gradientScale();
            const QPointF dir(std::cos(angle), -std::sin(angle));
            const QPointF c = gbox.center();
            Element gradient;
            if (type == "Rdl ") {
                gradient.type = "RadialGradient"_L1;
                gradient.properties.insert("center"_L1, align(c));
                gradient.properties.insert("radius"_L1, std::hypot(gbox.width() / 2, gbox.height() / 2) * scale
                                                         / std::min(gbox.width(), gbox.height()));
            } else if (type == "Angl") {
                gradient.type = "SweepGradient"_L1;
                gradient.properties.insert("center"_L1, align(c));
                // Counterclockwise from the angle in Photoshop; Flutter
                // sweeps clockwise: start at -angle, stops reversed
                qreal start = std::fmod(-angle, 2 * M_PI);
                if (start < 0)
                    start += 2 * M_PI;
                gradient.properties.insert("startAngle"_L1, start);
                gradient.properties.insert("endAngle"_L1, start + 2 * M_PI);
                gradient.properties.insert("tileMode"_L1, "TileMode.repeated"_L1);
                QGradientStops reversed;
                for (auto s = stops.crbegin(); s != stops.crend(); ++s)
                    reversed.append({ 1.0 - s->first, s->second });
                stops = reversed;
            } else {
                const qreal lin = std::max(1e-6, (std::abs(gbox.width() * dir.x()) + std::abs(gbox.height() * dir.y())) * scale);
                gradient.type = "LinearGradient"_L1;
                gradient.properties.insert("begin"_L1, align(c - dir * lin / 2));
                gradient.properties.insert("end"_L1, align(c + dir * lin / 2));
                if (type == "Rflc") {
                    // Mirrored about the centre
                    QGradientStops mirrored;
                    for (auto s = stops.crbegin(); s != stops.crend(); ++s)
                        mirrored.append({ 0.5 - s->first / 2, s->second });
                    for (const auto &s : std::as_const(stops))
                        mirrored.append({ 0.5 + s.first / 2, s.second });
                    stops = mirrored;
                }
            }
            QVariantList positions;
            QVariantList colors;
            for (const auto &s : std::as_const(stops)) {
                positions.append(s.first);
                colors.append(colorValue(s.second));
            }
            gradient.properties.insert("stops"_L1, positions);
            gradient.properties.insert("colors"_L1, colors);

            Element widget;
            widget.type = "QtPsdStroke"_L1;
            outputPathProp(gradientOutline, &widget, imports, exports);
            widget.properties.insert("width"_L1, size * unitScale);
            widget.properties.insert("position"_L1, border->position() == QPsdBorder::Outer ? 0
                                                        : border->position() == QPsdBorder::Inner ? 1 : 2);
            if (border->opacity() < 1.0)
                widget.properties.insert("opacity"_L1, std::clamp(border->opacity(), 0.0, 1.0));
            widget.properties.insert("gradient"_L1, QVariant::fromValue(gradient));
            widget.properties.insert("gradientRect"_L1, u"Rect.fromLTWH(%1, %2, %3, %4)"_s
                .arg(gbox.x() * horizontalScale).arg(gbox.y() * verticalScale)
                .arg(gbox.width() * horizontalScale).arg(gbox.height() * verticalScale));
            saveStaticFile("qtpsd_stroke.dart"_L1);
            imports->insert(u"./qtpsd_stroke.dart"_s);
            stroke.type = "Positioned.fill"_L1;
            stroke.properties.insert("child"_L1, QVariant::fromValue(widget));
        } else if (box) {
            Element side;
            side.type = "Border.all"_L1;
            side.properties.insert("color"_L1, colorValue(color));
            side.properties.insert("width"_L1, size * unitScale);
            side.properties.insert("strokeAlign"_L1, strokeAlign);
            Element decoration;
            decoration.type = "BoxDecoration"_L1;
            decoration.properties.insert("border"_L1, QVariant::fromValue(side));
            // Photoshop rounds the outer corners of a stroke that reaches
            // out of the outline (radius: the distance). Flutter does the
            // same when a border has a radius (RRect.inflate grows it), so
            // a sharp box gets a negligible one.
            if (radius > 0 || border->position() != QPsdBorder::Inner)
                decoration.properties.insert("borderRadius"_L1, u"BorderRadius.circular(%1)"_s.arg(qMax(radius * unitScale, 0.001)));
            Element container;
            container.type = "Container"_L1;
            container.properties.insert("decoration"_L1, QVariant::fromValue(decoration));
            stroke.type = "Positioned"_L1;
            outputRectProp(*box, &stroke, false, true);
            stroke.properties.insert("child"_L1, QVariant::fromValue(container));
        } else if (!outline.isEmpty()) {
            // A Paint stroke is centred on the path: inside and outside
            // strokes are twice as wide and clipped to the path or to the
            // area around it
            Element pathStroke;
            pathStroke.type = "QtPsdPathBorder"_L1;
            outputPathProp(outline, &pathStroke, imports, exports);
            pathStroke.properties.insert("color"_L1, colorValue(color));
            const bool centred = border->position() == QPsdBorder::Center;
            pathStroke.properties.insert("width"_L1, (centred ? size : size * 2) * unitScale);
            Element decoration;
            decoration.type = "ShapeDecoration"_L1;
            decoration.properties.insert("shape"_L1, QVariant::fromValue(pathStroke));
            Element container;
            container.type = "Container"_L1;
            container.properties.insert("decoration"_L1, QVariant::fromValue(decoration));
            Element content = container;
            if (!centred) {
                QPainterPath clip = outline;
                if (border->position() == QPsdBorder::Outer) {
                    QPainterPath around;
                    around.addRect(outline.boundingRect().adjusted(-size - 1, -size - 1, size + 1, size + 1));
                    clip = around.subtracted(outline);
                }
                Element clipShape;
                clipShape.type = "QtPsdPathBorder"_L1;
                outputPathProp(clip, &clipShape, imports, exports);
                Element clipped;
                clipped.type = "ClipPath.shape"_L1;
                clipped.properties.insert("shape"_L1, QVariant::fromValue(clipShape));
                clipped.properties.insert("child"_L1, QVariant::fromValue(container));
                content = clipped;
            }
            stroke.type = "Positioned.fill"_L1;
            stroke.properties.insert("child"_L1, QVariant::fromValue(content));
        } else {
            report(u"stroke effect"_s);
            continue;
        }

        const QPsdBlend::Mode mode = border->blendMode();
        if (mode != QPsdBlend::Normal && mode != QPsdBlend::Invalid) {
            const QString blend = flutterBlendMode(mode);
            if (blend.isEmpty()) {
                static const char *const names[] = {
                    "Invalid", "Pass Through", "Normal", "Dissolve", "Darken", "Multiply",
                    "Color Burn", "Linear Burn", "Darker Color", "Lighten", "Screen",
                    "Color Dodge", "Linear Dodge", "Lighter Color", "Overlay", "Soft Light",
                    "Hard Light", "Vivid Light", "Linear Light", "Pin Light", "Hard Mix",
                    "Difference", "Exclusion", "Subtract", "Divide", "Hue", "Saturation",
                    "Color", "Luminosity",
                };
                static_assert(std::size(names) == QPsdBlend::Luminosity + 1);
                // Drawn Normal
                report(u"stroke effect blend mode %1"_s.arg(QLatin1StringView(names[mode])));
            } else {
                m_needsBlendWidget = true;
                imports->insert("package:flutter/rendering.dart"_L1);
                Element blended;
                blended.type = "PsdNativeBlend"_L1;
                blended.properties.insert("blendMode"_L1, blend);
                blended.properties.insert("child"_L1, stroke.properties.value("child"_L1));
                stroke.properties.insert("child"_L1, QVariant::fromValue(blended));
            }
        }
        strokes.append(stroke);
    }
    if (strokes.isEmpty())
        return;

    // Photoshop draws the stroke above the layer content and its overlays
    Element content;
    content.type = "Positioned.fill"_L1;
    content.properties.insert("child"_L1, QVariant::fromValue(*element));
    Element stack;
    stack.type = "Stack"_L1;
    stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    stack.children.append(content);
    // The first stroke of lfx2's list is the top one
    for (auto it = strokes.crbegin(); it != strokes.crend(); ++it)
        stack.children.append(*it);
    *element = stack;
}

void QPsdExporterFlutterPlugin::outputRasterEffects(const QModelIndex &index, Element *element, ImportData *imports) const
{
    const auto *item = model()->layerItem(index);
    const auto useBlendWidget = [&]() {
        m_needsBlendWidget = true;
        imports->insert("package:flutter/rendering.dart"_L1);
    };
    // The filters are PsdLayerEffects, which stay inside the saveLayer of the
    // blend, clip or mask around the layer (see isSaveLayerWidget())
    const auto colorFiltered = [&](const QString &filter, const Element &child) {
        m_needsLayerEffectWidget = true;
        Element filtered = flutterLayerEffect(child);
        filtered.properties.insert("colorFilter"_L1, filter);
        return filtered;
    };

    // Color overlay: the overlay colour blended into the layer content with
    // the effect's blend mode and opacity, keeping the content's alpha.
    // Applied in order, like Photoshop stacks them (lfx2 keeps only one).
    for (const auto &effect : item->effects()) {
        if (effect.metaType() != QMetaType::fromType<QPsdSofiEffect>())
            continue;
        const auto sofi = effect.value<QPsdSofiEffect>();
        const QColor color(sofi.nativeColor());
        const qreal opacity = std::clamp(sofi.opacity(), 0.0, 1.0);
        if (!color.isValid() || opacity <= 0)
            continue;
        const qreal r = color.redF();
        const qreal g = color.greenF();
        const qreal b = color.blueF();
        QColor overlay = color;
        overlay.setAlphaF(opacity);
        const QPsdBlend::Mode mode = sofi.blendMode() == QPsdBlend::Invalid ? QPsdBlend::Normal : sofi.blendMode();

        // Modes linear in the content colour D are an exact colour matrix
        // (Flutter's matrix works on unpremultiplied colour and leaves the
        // alpha alone): result = (1 - opacity) * D + opacity * B(D, C)
        auto matrix = [&](const std::array<qreal, 3> &scale, const std::array<qreal, 3> &offset) {
            QStringList m;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 5; ++j) {
                    if (j == i)
                        m << dartDouble(scale[i]);
                    else if (j == 4)
                        m << dartDouble(offset[i] * 255.0);
                    else
                        m << u"0"_s;
                }
            }
            m << u"0"_s << u"0"_s << u"0"_s << u"1"_s << u"0"_s;
            return u"ColorFilter.matrix(<double>[%1])"_s.arg(m.join(", "_L1));
        };

        QString filter;
        switch (mode) {
        case QPsdBlend::Normal:
            // srcATop: the colour at the effect's opacity over the content,
            // inside the content's alpha
            filter = u"ColorFilter.mode(%1, BlendMode.srcATop)"_s.arg(colorValue(overlay));
            break;
        case QPsdBlend::Multiply:
            filter = matrix({ 1 - opacity + opacity * r, 1 - opacity + opacity * g, 1 - opacity + opacity * b },
                            { 0, 0, 0 });
            break;
        case QPsdBlend::Screen:
            filter = matrix({ 1 - opacity * r, 1 - opacity * g, 1 - opacity * b },
                            { opacity * r, opacity * g, opacity * b });
            break;
        default:
            break;
        }

        if (!filter.isEmpty()) {
            wrapLayerImage(element, [&](const Element &image) { return colorFiltered(filter, image); });
            continue;
        }

        const QString blend = flutterBlendMode(mode);
        if (blend.isEmpty()) {
            reportUnsupported(item, u"color overlay effect blend mode %1"_s.arg(flutterBlendName(mode)));
            continue;
        }
        // Other modes: the colour blended onto the content by a mode colour
        // filter (dst = content, as Photoshop's base), which also paints
        // where the content is transparent; the content's alpha is put back
        // with dstIn, in a layer of its own so the backdrop stays out
        useBlendWidget();
        wrapLayerImage(element, [&](const Element &image) {
            const Element colored = colorFiltered(
                u"ColorFilter.mode(%1, %2)"_s.arg(colorValue(overlay), blend), image);
            Element alpha;
            alpha.type = "PsdNativeBlend"_L1;
            alpha.properties.insert("blendMode"_L1, "BlendMode.dstIn"_L1);
            alpha.properties.insert("child"_L1, QVariant::fromValue(image));
            Element stack;
            stack.type = "Stack"_L1;
            stack.children.append(colored);
            stack.children.append(alpha);
            Element isolated;
            isolated.type = "PsdNativeBlend"_L1;
            isolated.properties.insert("blendMode"_L1, "BlendMode.srcOver"_L1);
            isolated.properties.insert("child"_L1, QVariant::fromValue(stack));
            return isolated;
        });
    }

    // Photoshop draws the inner shadow above all overlays
    outputInnerShadow(item, element, imports);
    // Above it, as QPsdView draws it
    outputBevel(item, element, imports);

    // Drop shadow: the content's alpha, choked by the spread, blurred,
    // coloured, offset and blended onto the backdrop behind the layer
    const auto shadow = parseDropShadow(item->dropShadow());
    const auto image = findLayerImage(*element);
    // The outer glow lies between the shadow and the layer
    if (image)
        outputOuterGlow(index, *image, false, element, imports);
    if (!shadow || !image || shadow->color.alpha() == 0)
        return;
    // With "Transparency Shapes Layer" off (tsly 0) the effect shape is not
    // the content's alpha, and Photoshop's composite shows no shadow
    // (psd-zoo layer/transparency_shapes_layer)
    const auto ali = item->record().additionalLayerInformation();
    if (ali.contains("tsly") && ali.value("tsly").value<quint8>() == 0)
        return;
    const QRect rect = item->rect();
    const qreal size = shadow->blur * unitScale;
    const qreal spread = std::clamp(shadow->spread, 0.0, 1.0) * size;
    // Same size-to-sigma reading as QPsdView's drop shadow
    const qreal sigma = (size - spread) / 3.0;
    const QPointF offset = dropShadowOffset(*shadow, true) * unitScale;
    const qreal pad = std::ceil(3 * sigma + spread + 2);

    const Element colored = colorFiltered(
        u"ColorFilter.mode(%1, BlendMode.srcIn)"_s.arg(colorValue(shadow->color)), *image);

    Element padding;
    padding.type = "Padding"_L1;
    padding.properties.insert("padding"_L1, u"EdgeInsets.all(%1)"_s.arg(dartDouble(pad)));
    padding.properties.insert("child"_L1, QVariant::fromValue(colored));

    Element shadowElement = padding;
    QString imageFilter;
    if (sigma > 0)
        imageFilter = u"ui.ImageFilter.blur(sigmaX: %1, sigmaY: %1, tileMode: TileMode.decal)"_s.arg(dartDouble(sigma));
    if (spread > 0) {
        const QString dilate = u"ui.ImageFilter.dilate(radiusX: %1, radiusY: %1)"_s.arg(dartDouble(spread));
        imageFilter = imageFilter.isEmpty() ? dilate
                                            : u"ui.ImageFilter.compose(outer: %1, inner: %2)"_s.arg(imageFilter, dilate);
    }
    if (!imageFilter.isEmpty()) {
        Element filtered = flutterLayerEffect(shadowElement);
        filtered.properties.insert("imageFilter"_L1, imageFilter);
        shadowElement = filtered;
    }

    const QPsdBlend::Mode shadowMode = QPsdBlend::from(item->dropShadow().value("mode"_L1).toString().toLatin1());
    const QString blend = flutterBlendMode(shadowMode);
    if (!blend.isEmpty()) {
        useBlendWidget();
        Element blended;
        blended.type = "PsdNativeBlend"_L1;
        blended.properties.insert("blendMode"_L1, blend);
        blended.properties.insert("child"_L1, QVariant::fromValue(shadowElement));
        shadowElement = blended;
    } else if (shadowMode != QPsdBlend::Normal && shadowMode != QPsdBlend::Invalid) {
        reportUnsupported(item, u"drop shadow effect blend mode %1"_s.arg(flutterBlendName(shadowMode)));  // drawn as normal
    }

    Element shadowPositioned;
    shadowPositioned.type = "Positioned"_L1;
    shadowPositioned.properties.insert("left"_L1, offset.x() - pad);
    shadowPositioned.properties.insert("top"_L1, offset.y() - pad);
    shadowPositioned.properties.insert("width"_L1, rect.width() * horizontalScale + 2 * pad);
    shadowPositioned.properties.insert("height"_L1, rect.height() * verticalScale + 2 * pad);
    shadowPositioned.properties.insert("child"_L1, QVariant::fromValue(shadowElement));

    Element layerPositioned;
    layerPositioned.type = "Positioned.fill"_L1;
    layerPositioned.properties.insert("child"_L1, QVariant::fromValue(*element));

    Element stack;
    stack.type = "Stack"_L1;
    stack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
    stack.children.append(shadowPositioned);
    stack.children.append(layerPositioned);
    *element = stack;
}

namespace {
// Photoshop's name of a blend mode, as in its Layers panel
QString flutterBlendName(QPsdBlend::Mode mode)
{
    static const QHash<int, QString> names = {
        { QPsdBlend::Dissolve, u"Dissolve"_s }, { QPsdBlend::Darken, u"Darken"_s },
        { QPsdBlend::Multiply, u"Multiply"_s }, { QPsdBlend::ColorBurn, u"Color Burn"_s },
        { QPsdBlend::LinearBurn, u"Linear Burn"_s }, { QPsdBlend::DarkerColor, u"Darker Color"_s },
        { QPsdBlend::Lighten, u"Lighten"_s }, { QPsdBlend::Screen, u"Screen"_s },
        { QPsdBlend::ColorDodge, u"Color Dodge"_s }, { QPsdBlend::LinearDodge, u"Linear Dodge"_s },
        { QPsdBlend::LighterColor, u"Lighter Color"_s }, { QPsdBlend::Overlay, u"Overlay"_s },
        { QPsdBlend::SoftLight, u"Soft Light"_s }, { QPsdBlend::HardLight, u"Hard Light"_s },
        { QPsdBlend::VividLight, u"Vivid Light"_s }, { QPsdBlend::LinearLight, u"Linear Light"_s },
        { QPsdBlend::PinLight, u"Pin Light"_s }, { QPsdBlend::HardMix, u"Hard Mix"_s },
        { QPsdBlend::Difference, u"Difference"_s }, { QPsdBlend::Exclusion, u"Exclusion"_s },
        { QPsdBlend::Subtract, u"Subtract"_s }, { QPsdBlend::Divide, u"Divide"_s },
        { QPsdBlend::Hue, u"Hue"_s }, { QPsdBlend::Saturation, u"Saturation"_s },
        { QPsdBlend::Color, u"Color"_s }, { QPsdBlend::Luminosity, u"Luminosity"_s },
    };
    return names.value(int(mode), u"Normal"_s);
}

// Photoshop's name of an adjustment layer kind (additional layer information key)
QString flutterAdjustmentName(const QByteArray &key)
{
    static const QHash<QByteArray, QString> names = {
        { "brit", u"Brightness/Contrast"_s }, { "CgEd", u"Brightness/Contrast"_s },
        { "levl", u"Levels"_s }, { "curv", u"Curves"_s }, { "expA", u"Exposure"_s },
        { "vibA", u"Vibrance"_s }, { "hue ", u"Hue/Saturation"_s }, { "hue2", u"Hue/Saturation"_s },
        { "blnc", u"Color Balance"_s }, { "blwh", u"Black & White"_s }, { "phfl", u"Photo Filter"_s },
        { "mixr", u"Channel Mixer"_s }, { "clrL", u"Color Lookup"_s }, { "nvrt", u"Invert"_s },
        { "post", u"Posterize"_s }, { "thrs", u"Threshold"_s }, { "grdm", u"Gradient Map"_s },
        { "selc", u"Selective Color"_s },
    };
    const auto it = names.constFind(key);
    return it != names.constEnd() ? *it : QString::fromLatin1(key).trimmed();
}

// Whether the adjustment layer provably leaves the layers below as they are,
// so leaving it out loses nothing: a Selective Color with every stored value
// zero, or a Color Lookup with no table selected, in normal blend mode
// (another mode would blend the unchanged colours onto themselves)
bool isIdentityAdjustment(const QPsdAdjustmentLayerItem *adj)
{
    if (!adj || adj->record().blendMode() != QPsdBlend::Normal)
        return false;
    const QByteArray key = adj->adjustmentKey();
    const QVariant value = adj->record().additionalLayerInformation().value(key);
    if (key == "clrL") {
        return QtPsdGui::ColorLookup::fromLayerInformation(value).status()
            == QtPsdGui::ColorLookup::Status::NoTable;
    }
    if (key == "selc") {
        const QVariantMap data = value.toMap();
        for (const auto &range : { "reds", "yellows", "greens", "cyans", "blues",
                                   "magentas", "whites", "neutrals", "blacks" }) {
            const QVariantMap cmyk = data.value(QLatin1StringView(range)).toMap();
            for (const auto &ink : { "c", "m", "y", "k" }) {
                const QVariant v = cmyk.value(QLatin1StringView(ink));
                if (!v.isValid() || v.toInt() != 0)
                    return false;
            }
        }
        return true;
    }
    return false;
}

// One enabled layer effect (lfx2 / lmfx descriptor key) and its attribute name
struct FlutterEffect {
    const char *key;
    const char *multi;
    const char *attribute;
    bool enabledByDefault;
};

const FlutterEffect flutterEffects[] = {
    { "DrSh", "dropShadowMulti", "drop shadow effect", true },
    { "IrSh", "innerShadowMulti", "inner shadow effect", false },
    { "OrGl", nullptr, "outer glow effect", false },
    { "IrGl", nullptr, "inner glow effect", false },
    { "ebbl", nullptr, "bevel and emboss effect", false },
    { "ChFX", nullptr, "satin effect", false },
    { "SoFi", "solidFillMulti", "color overlay effect", false },
    { "GrFl", "gradientFillMulti", "gradient overlay effect", false },
    { "patternFill", nullptr, "pattern overlay effect", false },
    { "FrFX", "frameFXMulti", "stroke effect", false },
};

// The effects of the layer that are enabled, as keys of flutterEffects
QList<const FlutterEffect *> enabledFlutterEffects(const QPsdAbstractLayerItem *item)
{
    QList<const FlutterEffect *> ret;
    const auto info = item->record().additionalLayerInformation();
    const QByteArray block = info.contains("lmfx") ? QByteArray("lmfx") : info.contains("lfx2") ? QByteArray("lfx2") : QByteArray();
    if (block.isEmpty())
        return ret;
    const QVariant v = info.value(block);
    if (!v.canConvert<QPsdDescriptor>())
        return ret;
    const auto fx = v.value<QPsdDescriptor>().data();
    if (!fx.value("masterFXSwitch", true).toBool())
        return ret;
    if (block == "lmfx" && info.contains("lfx2")) {
        const QVariant l = info.value("lfx2");
        if (l.canConvert<QPsdDescriptor>() && !l.value<QPsdDescriptor>().data().value("masterFXSwitch", true).toBool())
            return ret;
    }
    for (const auto &effect : flutterEffects) {
        QList<QHash<QByteArray, QVariant>> descriptors;
        if (effect.multi && fx.contains(effect.multi)) {
            for (const auto &d : fx.value(effect.multi).toList()) {
                if (d.canConvert<QPsdDescriptor>())
                    descriptors.append(d.value<QPsdDescriptor>().data());
            }
        }
        if (descriptors.isEmpty() && fx.contains(effect.key)) {
            const QVariant d = fx.value(effect.key);
            if (d.canConvert<QPsdDescriptor>())
                descriptors.append(d.value<QPsdDescriptor>().data());
        }
        for (const auto &data : descriptors) {
            if (data.value("enab", effect.enabledByDefault).toBool()) {
                ret.append(&effect);
                break;
            }
        }
    }
    return ret;
}

// An outer glow in the lfx2 / lmfx effects
bool hasOuterGlow(const QPsdAbstractLayerItem *item)
{
    const auto effects = enabledFlutterEffects(item);
    return std::any_of(effects.cbegin(), effects.cend(), [](const FlutterEffect *effect) {
        return qstrcmp(effect->key, "OrGl") == 0;
    });
}

// An outer glow stored only in the effects block of Photoshop 5; newer files
// carry a copy of their lfx2 effects there
bool hasLegacyOuterGlow(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    if (info.contains("lfx2") || info.contains("lmfx"))
        return false;
    const auto effects = item->effects();
    return std::any_of(effects.cbegin(), effects.cend(), [](const QVariant &effect) {
        return effect.metaType() == QMetaType::fromType<QPsdOglwEffect>()
            && effect.value<QPsdOglwEffect>().isEnabled();
    });
}

// The enabled ebbl descriptor of the layer's lmfx / lfx2 effects, or empty
QHash<QByteArray, QVariant> bevelDescriptor(const QPsdAbstractLayerItem *item)
{
    const auto effects = enabledFlutterEffects(item);
    const bool enabled = std::any_of(effects.cbegin(), effects.cend(), [](const FlutterEffect *effect) {
        return qstrcmp(effect->key, "ebbl") == 0;
    });
    return enabled ? innerEffectDescriptor(item, "ebbl") : QHash<QByteArray, QVariant>();
}

// A bevel stored only in the effects block of Photoshop 5
bool hasLegacyBevel(const QPsdAbstractLayerItem *item)
{
    const auto info = item->record().additionalLayerInformation();
    if (info.contains("lfx2") || info.contains("lmfx"))
        return false;
    const auto effects = item->effects();
    return std::any_of(effects.cbegin(), effects.cend(), [](const QVariant &effect) {
        return effect.metaType() == QMetaType::fromType<QPsdBevlEffect>()
            && effect.value<QPsdBevlEffect>().isEnabled();
    });
}

bool hasBevel(const QPsdAbstractLayerItem *item)
{
    return !bevelDescriptor(item).isEmpty() || hasLegacyBevel(item);
}

// The mode id of psd_bevel.frag (the numbering of psd_blend.frag), -1 for
// Normal and for the modes it lacks
int bevelBlendIndex(QPsdBlend::Mode mode)
{
    static const QList<QPsdBlend::Mode> modes = {
        QPsdBlend::Multiply, QPsdBlend::Screen, QPsdBlend::Overlay, QPsdBlend::Darken, QPsdBlend::Lighten,
        QPsdBlend::ColorDodge, QPsdBlend::ColorBurn, QPsdBlend::HardLight, QPsdBlend::SoftLight,
        QPsdBlend::Difference, QPsdBlend::Exclusion, QPsdBlend::LinearBurn, QPsdBlend::LinearDodge,
        QPsdBlend::VividLight, QPsdBlend::LinearLight, QPsdBlend::PinLight, QPsdBlend::HardMix,
        QPsdBlend::Subtract, QPsdBlend::Divide, QPsdBlend::DarkerColor, QPsdBlend::LighterColor,
        QPsdBlend::Hue, QPsdBlend::Saturation, QPsdBlend::Color, QPsdBlend::Luminosity,
    };
    return int(modes.indexOf(mode));
}

// A Container with only the first shadowed decoration of the element tree,
// without its fill and border; nullopt when nothing has a shadow
std::optional<FlutterElement> shadowOnly(const FlutterElement &element)
{
    for (const auto &value : element.properties) {
        if (value.typeId() != qMetaTypeId<FlutterElement>())
            continue;
        FlutterElement e = value.value<FlutterElement>();
        if (e.properties.contains("boxShadow"_L1) || e.properties.contains("shadows"_L1)) {
            for (const auto &key : { "color"_L1, "gradient"_L1, "border"_L1 })
                e.properties.remove(key);
            const QVariant shape = e.properties.value("shape"_L1);
            if (shape.typeId() == qMetaTypeId<FlutterElement>()) {
                FlutterElement outline = shape.value<FlutterElement>();
                outline.properties.remove("color"_L1);
                outline.properties.remove("width"_L1);
                e.properties.insert("shape"_L1, QVariant::fromValue(outline));
            }
            FlutterElement container;
            container.type = "Container"_L1;
            container.properties.insert("decoration"_L1, QVariant::fromValue(e));
            return container;
        }
        if (const auto found = shadowOnly(e))
            return found;
    }
    for (const auto &child : element.children) {
        if (const auto found = shadowOnly(child))
            return found;
    }
    return std::nullopt;
}

// Takes the shadows out of every decoration in the element tree; returns
// whether there were any
bool removeBoxShadows(FlutterElement *element)
{
    bool removed = element->properties.remove("boxShadow"_L1);
    removed |= element->properties.remove("shadows"_L1);
    for (auto it = element->properties.begin(); it != element->properties.end(); ++it) {
        if (it->typeId() != qMetaTypeId<FlutterElement>())
            continue;
        FlutterElement e = it->value<FlutterElement>();
        if (removeBoxShadows(&e)) {
            *it = QVariant::fromValue(e);
            removed = true;
        }
    }
    for (auto &child : element->children)
        removed |= removeBoxShadows(&child);
    return removed;
}
} // namespace

// What no output function of this exporter draws, reported with the layer
// name; the element itself stays. Image layers: satin and inner glow are
// drawn by outputInnerEffects(), the inner shadow by outputInnerShadow() and
// the gradient overlay by outputGradientOverlay(), and the layer mask is
// applied to its pixels, so they are not reported here.
// Shape layers: the geometry is the vector mask, and their fill carries the
// gradient overlay and the colour overlay.
void QPsdExporterFlutterPlugin::reportOmissions(const QModelIndex &index, bool component) const
{
    const auto *item = model()->layerItem(index);
    if (!item)
        return;
    const auto type = item->type();
    if (type == QPsdAbstractLayerItem::Adjustment) {
        // The Embed branch draws or reports it; a component stays empty
        const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
        if (component && adj && !isIdentityAdjustment(adj))
            reportUnsupported(item, u"adjustment layer %1"_s.arg(flutterAdjustmentName(adj->adjustmentKey())));
        return;
    }

    const auto effects = enabledFlutterEffects(item);
    for (const FlutterEffect *effect : effects) {
        const QByteArray key = effect->key;
        bool drawn = false;
        if (component && key == "OrGl") {
            drawn = false;
        } else if (component && key == "ebbl") {
            // outputBevel() reports what it leaves out
            drawn = type == QPsdAbstractLayerItem::Image || type == QPsdAbstractLayerItem::Shape;
        } else if (component && key == "SoFi") {
            drawn = type == QPsdAbstractLayerItem::Text;        // no outputRasterEffects()
        } else if (component && (key == "DrSh" || key == "patternFill")) {
            // No outputRasterEffects() or outputPatternOverlay() for images;
            // outputShape() draws both
            drawn = type == QPsdAbstractLayerItem::Shape
                || (key == "DrSh" && type == QPsdAbstractLayerItem::Text);
        } else if (key == "DrSh") {
            drawn = type != QPsdAbstractLayerItem::Folder;
        } else if (key == "OrGl") {
            // outputOuterGlow() reports what it leaves out
            drawn = model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Embed
                && (type == QPsdAbstractLayerItem::Image || type == QPsdAbstractLayerItem::Shape);
        } else if (key == "ebbl") {
            // outputBevel() reports what it leaves out
            drawn = model()->layerHint(index).type == QPsdExporterTreeItemModel::ExportHint::Embed
                && (type == QPsdAbstractLayerItem::Image || type == QPsdAbstractLayerItem::Shape);
        } else if (key == "SoFi") {
            drawn = type != QPsdAbstractLayerItem::Folder;      // text: recoloured; reported where not normal
        } else if (key == "FrFX") {
            drawn = type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Image;
        } else if (key == "patternFill") {
            // shapes: outputShapePatterns(), which reports an unknown pattern
            drawn = type == QPsdAbstractLayerItem::Image || type == QPsdAbstractLayerItem::Shape;
        } else if (key == "GrFl") {
            drawn = type == QPsdAbstractLayerItem::Shape || type == QPsdAbstractLayerItem::Image;
        } else if (key == "ChFX" || key == "IrGl" || key == "IrSh") {
            drawn = type == QPsdAbstractLayerItem::Image;
        }
        if (!drawn)
            reportUnsupported(item, QString::fromLatin1(effect->attribute));
    }
    if (type == QPsdAbstractLayerItem::Text) {
        // Only a Color Overlay in normal mode recolours the glyphs
        for (const auto &effect : item->effects()) {
            if (effect.canConvert<QPsdSofiEffect>()) {
                const auto mode = effect.value<QPsdSofiEffect>().blendMode();
                if (mode != QPsdBlend::Normal && mode != QPsdBlend::Invalid)
                    reportUnsupported(item, u"color overlay effect blend mode %1"_s.arg(flutterBlendName(mode)));
            }
        }
    }
    // Photoshop 5 effects (lrFX without lfx2) are not in the list above
    if (hasLegacyOuterGlow(item))
        reportUnsupported(item, u"outer glow effect"_s);
    // (a component's image or shape gets it from outputBevel())
    const bool bevelled = type == QPsdAbstractLayerItem::Image || type == QPsdAbstractLayerItem::Shape;
    if (hasLegacyBevel(item) && !(component && bevelled))
        reportUnsupported(item, u"bevel and emboss effect"_s);
    const auto info = item->record().additionalLayerInformation();
    if (component && bevelled && !info.contains("lfx2") && !info.contains("lmfx")) {
        // Photoshop 5 colour overlay and drop shadow, see above
        for (const auto &effect : item->effects()) {
            if (effect.canConvert<QPsdSofiEffect>() && effect.value<QPsdSofiEffect>().opacity() > 0)
                reportUnsupported(item, u"color overlay effect"_s);
        }
        if (type == QPsdAbstractLayerItem::Image && parseDropShadow(item->dropShadow()))
            reportUnsupported(item, u"drop shadow effect"_s);
    }
    if (item->layerBlur() > 0)
        reportUnsupported(item, u"layer blur"_s);

    // A raster mask is applied to the pixels of image layers and drawn
    // over shape, text and group layers by outputLayerMask
    // A shape's vector mask is its geometry
    if (type != QPsdAbstractLayerItem::Shape
        && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None)
        reportUnsupported(item, u"vector mask"_s);
    if (type == QPsdAbstractLayerItem::Shape
        && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        && item->vectorMaskFeather() > 0 && (component || item->vectorMaskDensity() < 255))
        reportUnsupported(item, u"vector mask feather"_s);
    if (!component)
        return;

    // What only the Embed branch of traverseTree() wraps around the element
    if (type == QPsdAbstractLayerItem::Shape
        && item->vectorMask().type != QPsdAbstractLayerItem::PathInfo::None
        && item->vectorMaskDensity() < 255)
        reportUnsupported(item, u"vector mask density"_s);
    // An image layer has its raster mask in its pixels
    if (type != QPsdAbstractLayerItem::Image && !item->layerMask().isNull())
        reportUnsupported(item, u"layer mask"_s);
    const QPsdBlend::Mode mode = item->record().blendMode();
    if (mode != QPsdBlend::Normal && mode != QPsdBlend::PassThrough && mode != QPsdBlend::Invalid) {
        reportUnsupported(item, (type == QPsdAbstractLayerItem::Folder ? u"group blend mode %1"_s
                                                                       : u"blend mode %1"_s)
                                    .arg(flutterBlendName(mode)));
    }
    if (model()->guiLayerTreeItemModel()->clippingMaskIndex(model()->mapToSource(index)).isValid())
        reportUnsupported(item, u"clipping mask"_s);
    if (item->opacity() < 1.0)
        reportUnsupported(item, u"opacity"_s);
    // saveLayerImage() applies it to the pixels of an image layer with effects;
    // its condition counts the stroke (border()), computeEffectiveOpacity() does not
    const bool inPixels = type == QPsdAbstractLayerItem::Image
        && (!item->dropShadow().isEmpty() || !item->effects().isEmpty() || item->border());
    if (item->fillOpacity() < 1.0 && !inPixels)
        reportUnsupported(item, u"fill opacity"_s);
}

void QPsdExporterFlutterPlugin::reportNoElement(const QModelIndex &index, const QString &attribute) const
{
    const auto *item = model()->layerItem(index);
    // A hidden layer would not have painted anyway
    if (model()->layerHint(index).visible && item->isVisible())
        reportUnsupported(item, attribute);
}

bool QPsdExporterFlutterPlugin::isApartFromBackdrop(const QModelIndex &index) const
{
    // The layer's Opacity, or the PsdClipped around a clipped layer
    if (displayOpacity(model()->layerItem(index))
        || model()->guiLayerTreeItemModel()->clippingMaskIndex(model()->mapToSource(index)).isValid())
        return true;
    for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        const auto *folder = model()->layerItem(parent);
        const auto info = folder->record().additionalLayerInformation();
        const QByteArray divider = info.contains("lsct") ? "lsct" : "lsdk";
        const auto mode = info.contains(divider)
            ? info.value(divider).value<QPsdSectionDividerSetting>().key() : folder->record().blendMode();
        // Photoshop composites the layers of any other group apart too
        if (mode != QPsdBlend::PassThrough)
            return false;
        if (displayOpacity(folder) || !folder->layerMask().isNull())
            return true;
    }
    return false;
}

bool QPsdExporterFlutterPlugin::isClippingBase(const QModelIndex &index) const
{
    const auto *guiModel = model()->guiLayerTreeItemModel();
    // The layers clipped to it are the ones right above it
    for (int row = index.row() - 1; row >= 0; --row) {
        const QModelIndex above = index.siblingAtRow(row);
        const QModelIndex base = guiModel->clippingMaskIndex(model()->mapToSource(above));
        if (!base.isValid() || model()->mapFromSource(base) != index)
            return false;
        // An adjustment is clipped by its weight image instead
        if (model()->layerItem(above)->type() != QPsdAbstractLayerItem::Adjustment)
            return true;
    }
    return false;
}

// Outer Glow (OrGl): the alpha of the layer grown by the spread, softened over
// the rest of the size, divided by the contour range, coloured, and blended
// with the glow's own mode and opacity onto what lies below the layer. All of
// it with PsdLayerEffect widgets while the app runs.
// The softening is the Gaussian closest to Photoshop's soft edge, a box as
// wide as the size applied twice (sigma = size / sqrt(6)).
// Left out and reported: noise, jitter, a contour other than linear and the
// technique Precise; a blend mode Flutter lacks, or one that cannot reach the
// layers below (the glow is then drawn as normal); a Fill below 100 %, which
// fades the drawn glow. The whole glow is left out where it would be wrong:
// coloured by a gradient, on a layer with a blend mode (which would blend the
// glow too), below clipped layers (which would show on the glow), when the
// layer's transparency does not shape its effects, and on a shape with a layer
// mask (which would cut the glow) or a vector mask density (which fills the
// area around the shape).
void QPsdExporterFlutterPlugin::outputOuterGlow(const QModelIndex &index, const Element &source, bool overElement,
                                                Element *element, ImportData *imports) const
{
    const auto *item = model()->layerItem(index);
    if (!hasOuterGlow(item))
        return;
    const auto data = innerEffectDescriptor(item, "OrGl");
    // The numbers of the file, which may be anything, within Photoshop's ranges
    const auto number = [&data](const QByteArray &key, qreal low, qreal high, qreal defaultValue) {
        const qreal v = innerEffectNumber(data, key, defaultValue);
        return std::isfinite(v) ? std::clamp(v, low, high) : defaultValue;
    };
    const qreal opacity = number("Opct", 0, 100, 100) / 100;
    if (opacity <= 0)
        return;
    const QPsdBlend::Mode layerMode = item->record().blendMode();
    if ((data.contains("Grad") && !data.contains("Clr ")) || item->rect().isEmpty()
        || !flutterBlendMode(layerMode).isEmpty() || shaderBlendMode(layerMode) >= 0
        || isClippingBase(index) || !item->transparencyShapesLayer()
        || (item->type() == QPsdAbstractLayerItem::Shape
            && (!item->layerMask().isNull() || item->vectorMaskDensity() < 255))) {
        reportUnsupported(item, u"outer glow effect"_s);
        return;
    }
    if (innerEffectCurvedContour(data.value("TrnS")))
        reportUnsupported(item, u"outer glow effect contour"_s);
    if (number("Nose", 0, 100, 0) > 0)
        reportUnsupported(item, u"outer glow effect noise"_s);
    if (number("ShdN", 0, 100, 0) > 0)
        reportUnsupported(item, u"outer glow effect jitter"_s);
    if (data.value("GlwT").value<QPsdEnum>().value() == "PrBL")
        reportUnsupported(item, u"outer glow effect technique precise"_s);
    if (item->fillOpacity() < 1.0)
        reportUnsupported(item, u"outer glow effect under fill opacity"_s);

    QPsdBlend::Mode mode = QPsdBlend::from(data.value("Md  ").value<QPsdEnum>().value());
    if (mode == QPsdBlend::Invalid)
        mode = QPsdBlend::Screen;
    const QString blend = flutterBlendMode(mode);
    if (mode != QPsdBlend::Normal && (blend.isEmpty() || isApartFromBackdrop(index)))
        reportUnsupported(item, u"outer glow effect blend mode %1"_s.arg(flutterBlendName(mode)));  // drawn as normal

    QColor color = QtPsdGui::descriptorColor(data.value("Clr "));
    if (!color.isValid())
        color = QColor(255, 255, 190);  // Photoshop's default

    const qreal w = item->rect().width() * horizontalScale;
    const qreal h = item->rect().height() * verticalScale;
    const qreal size = number("blur", 0, 250, 0) * unitScale;
    const qreal spread = number("Ckmt", 0, 100, 0) / 100 * size;
    const qreal range = number("Inpr", 1, 100, 50) / 100;
    const qreal sigma = (size - spread) / std::sqrt(6.0);
    const qreal pad = std::ceil(4 * sigma + spread + 2);
    const qreal pw = w + 2 * pad;
    const qreal ph = h + 2 * pad;

    Element glow = flutterStack({ flutterSizedBox(pw, ph), flutterPositioned(pad, pad, w, h, source) });
    QString filter;
    if (sigma > 0)
        filter = u"ui.ImageFilter.blur(sigmaX: %1, sigmaY: %1, tileMode: TileMode.decal)"_s.arg(dartDouble(sigma));
    if (spread > 0) {
        const QString dilate = u"ui.ImageFilter.dilate(radiusX: %1, radiusY: %1)"_s.arg(dartDouble(spread));
        filter = filter.isEmpty() ? dilate
                                  : u"ui.ImageFilter.compose(outer: %1, inner: %2)"_s.arg(filter, dilate);
    }
    if (!filter.isEmpty()) {
        glow = flutterLayerEffect(glow);
        glow.properties.insert("imageFilter"_L1, filter);
    }
    // The colour of the glow, and the alpha divided by the range
    glow = flutterLayerEffect(glow);
    glow.properties.insert("colorFilter"_L1,
        u"const ColorFilter.matrix(<double>[0, 0, 0, 0, %1, 0, 0, 0, 0, %2, 0, 0, 0, 0, %3, 0, 0, 0, %4, 0])"_s
            .arg(color.red()).arg(color.green()).arg(color.blue()).arg(dartDouble(1 / range)));
    if (overElement) {
        glow = flutterStack({ flutterSizedBox(pw, ph), flutterPositionedFill(glow),
                              flutterPositioned(pad, pad, w, h, flutterBlend(u"BlendMode.dstOut"_s, source)) });
    }
    glow = flutterBlend(blend.isEmpty() ? u"BlendMode.srcOver"_s : blend, glow, opacity);
    // The copies of an interactive shape in the glow must not take its taps
    if (item->type() == QPsdAbstractLayerItem::Shape && model()->layerHint(index).interactive) {
        Element ignore;
        ignore.type = "IgnorePointer"_L1;
        ignore.properties.insert("child"_L1, QVariant::fromValue(glow));
        glow = ignore;
    }

    const Element positioned = flutterPositioned(-pad, -pad, pw, ph, glow);
    const Element layer = flutterPositionedFill(*element);
    *element = flutterStack(overElement ? QList<Element>{ layer, positioned } : QList<Element>{ positioned, layer }, true);
    m_needsLayerEffectWidget = true;
    imports->insert("package:flutter/rendering.dart"_L1);
    imports->insert("dart:ui as ui"_L1);
}

// Bevel and Emboss (ebbl) as a PsdBevel around the layer element, which
// shades it while the app runs: the model of the QtQuick exporter's
// bevel.frag (applyBevel()), fitted to Photoshop's composites of psd-zoo
// bevel/*.psd. Drawn for what those files show: the technique Smooth of the
// styles Inner Bevel, Emboss and Pillow Emboss (of the last two the half
// inside the layer). Reported as a whole: Outer Bevel, Stroke Emboss, the
// Chisel techniques, a size under one pixel, a layer whose transparency does
// not shape its effects, and a shape with a layer mask or a vector mask
// density or feather (they change the alpha after the bevel). Reported as a
// part: the outer half of an Emboss or Pillow Emboss, Soften, a gloss contour
// other than linear, Contour, Texture, the blend mode Dissolve and a Fill
// below 100 %, which fades the drawn bevel.
void QPsdExporterFlutterPlugin::outputBevel(const QPsdAbstractLayerItem *item, Element *element, ImportData *imports) const
{
    const auto data = bevelDescriptor(item);
    if (data.isEmpty()) {
        // Embedded layers have it reported by reportOmissions() as well
        if (hasLegacyBevel(item))
            reportUnsupported(item, u"bevel and emboss effect"_s);
        return;
    }
    const auto number = [&data](const QByteArray &key, qreal low, qreal high, qreal defaultValue) {
        return std::clamp(innerEffectNumber(data, key, defaultValue), low, high);
    };
    const auto enumeration = [&data](const QByteArray &key) { return data.value(key).value<QPsdEnum>().value(); };

    const QByteArray style = enumeration("bvlS");
    const qreal size = number("blur", 0, 250, 0);
    qreal radius = 0;
    if (style == "InrB")
        radius = size;
    else if (style == "Embs" || style == "PlEb")
        radius = std::floor((size + 1) / 2);
    const auto *shape = dynamic_cast<const QPsdShapeLayerItem *>(item);
    if (enumeration("bvlT") != "SfBL" || radius < 1 || item->rect().isEmpty() || element->type.isEmpty()
        || isMergedSourceLayer(item) || !item->transparencyShapesLayer()
        || (shape && (!shape->layerMask().isNull() || shape->vectorMaskDensity() < 255 || shape->vectorMaskFeather() > 0))) {
        reportUnsupported(item, u"bevel and emboss effect"_s);
        return;
    }

    if (style == "Embs")
        reportUnsupported(item, u"bevel and emboss effect emboss outer half"_s);
    else if (style == "PlEb")
        reportUnsupported(item, u"bevel and emboss effect pillow emboss outer half"_s);
    if (innerEffectNumber(data, "Sftn") > 0)
        reportUnsupported(item, u"bevel and emboss effect soften"_s);
    if (innerEffectCurvedContour(data.value("TrnS")))
        reportUnsupported(item, u"bevel and emboss effect gloss contour"_s);
    if (data.value("useShape").toBool())
        reportUnsupported(item, u"bevel and emboss effect contour"_s);
    if (data.value("useTexture").toBool())
        reportUnsupported(item, u"bevel and emboss effect texture"_s);
    if (item->fillOpacity() < 1.0)
        reportUnsupported(item, u"bevel and emboss effect under fill opacity"_s);

    const auto blendMode = [&](const QByteArray &key, QPsdBlend::Mode defaultMode, const QString &what) {
        QPsdBlend::Mode mode = QPsdBlend::from(enumeration(key));
        if (mode == QPsdBlend::Invalid)
            mode = defaultMode;
        const int id = bevelBlendIndex(mode);
        if (id < 0 && mode != QPsdBlend::Normal)    // drawn as normal
            reportUnsupported(item, u"bevel and emboss effect %1 blend mode %2"_s.arg(what, flutterBlendName(mode)));
        return id;
    };
    const auto color = [&](const QByteArray &key, const QColor &defaultColor) {
        const QColor c = QtPsdGui::descriptorColor(data.value(key));
        return colorValue(c.isValid() ? c : defaultColor);
    };
    qreal angle = innerEffectNumber(data, "lagl", 120);
    qreal altitude = innerEffectNumber(data, "Lald", 30);
    if (const auto *guiModel = model()->guiLayerTreeItemModel(); guiModel && data.value("uglg").toBool()) {
        angle = guiModel->globalLightAngle();
        altitude = guiModel->globalLightAltitude();
    }

    Element source = *element;
    // The drop shadow of a shape is part of its decoration: it goes below in
    // an element of its own, so only the shape is bevelled
    const auto shadow = shape ? shadowOnly(*element) : std::nullopt;
    if (shadow)
        removeBoxShadows(&source);

    Element bevel;
    bevel.type = "PsdBevel"_L1;
    bevel.properties.insert("radius"_L1, dartDouble(radius * unitScale));
    bevel.properties.insert("depth"_L1, dartDouble(number("srgR", 1, 1000, 100) / 100 * (enumeration("bvlD") == "Out " ? -1 : 1)));
    bevel.properties.insert("angle"_L1, dartDouble(std::fmod(angle, 360.0)));
    bevel.properties.insert("altitude"_L1, dartDouble(std::clamp(altitude, 0.0, 90.0)));
    bevel.properties.insert("highlightColor"_L1, color("hglC", Qt::white));
    bevel.properties.insert("highlightOpacity"_L1, dartDouble(number("hglO", 0, 100, 75) / 100));
    bevel.properties.insert("highlightMode"_L1, blendMode("hglM", QPsdBlend::Screen, u"highlight"_s));
    bevel.properties.insert("shadowColor"_L1, color("sdwC", Qt::black));
    bevel.properties.insert("shadowOpacity"_L1, dartDouble(number("sdwO", 0, 100, 75) / 100));
    bevel.properties.insert("shadowMode"_L1, blendMode("sdwM", QPsdBlend::Multiply, u"shadow"_s));
    // A stroked path paints beyond the layer box, its mitres up to four times
    // the stroke width
    if (shape && shape->pen().style() != Qt::NoPen)
        bevel.properties.insert("pad"_L1, std::ceil(4 * computeStrokeWidth(shape->pen(), unitScale)) + 1);
    bevel.properties.insert("child"_L1, QVariant::fromValue(source));
    *element = shadow ? flutterStack({ flutterPositionedFill(*shadow), flutterPositionedFill(bevel) }, true) : bevel;
    imports->insert(u"./psd_bevel.dart"_s);
    m_needsBevelWidget = true;
}

bool QPsdExporterFlutterPlugin::traverseTree(const QModelIndex &index, Element *parent, ImportData *imports, ExportData *exports, std::optional<QPsdExporterTreeItemModel::ExportHint::Type> hintOverload) const
{
    const auto *item = model()->layerItem(index);
    const auto hint = model()->layerHint(index);
    const auto id = toLowerCamelCase(hint.id);
    auto type = hint.type;
    if (hintOverload.has_value()) {
        type = *hintOverload;
    }

    // Layer is consumed by a Native Button's textSource/imageSource; the
    // button emits its content, so don't emit this layer standalone.
    if (isMergedSource(index))
        return true;

    if (type == QPsdExporterTreeItemModel::ExportHint::Embed
        || type == QPsdExporterTreeItemModel::ExportHint::Native)
        reportOmissions(index);
    else if (type == QPsdExporterTreeItemModel::ExportHint::Component)
        reportOmissions(index, true);

    switch (type) {
    case QPsdExporterTreeItemModel::ExportHint::Embed: {
        Element element;
        Element positionedElement;
        bool existsPositioned = false;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            outputFolder(index, &element, imports, exports);
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &element);
            existsPositioned = outputPositionedTextBounds(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            outputShape(index, &element, imports, exports);
            outputPatternOverlay(item, &element, imports);
            outputShapeMasks(index, &element, imports, exports);
            {
                // The drop shadow is part of the shape's decoration, so the
                // glow above it goes over the element
                Element source = element;
                const bool shadowed = removeBoxShadows(&source);
                outputBevel(item, &element, imports);
                outputOuterGlow(index, source, shadowed, &element, imports);
            }
            outputStrokeEffect(item, &element, imports, exports);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Image: {
            if (!outputImage(index, &element, imports)) {
                reportNoElement(index, u"layer image"_s);
                return true;
            }
            outputPatternOverlay(item, &element, imports);
            // Above the pattern overlay and below the colour overlay, as
            // Photoshop stacks them; outputImage() has already drawn it
            // when satin or an inner glow goes on top
            if (item->satin().isEmpty() && item->innerGlow().isEmpty())
                outputGradientOverlay(item, &element, imports);
            outputRasterEffects(index, &element, imports);
            outputStrokeEffect(item, &element, imports, exports);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Adjustment: {
            // Adjustment layers modify all layers below them: rasterize the
            // previously emitted siblings through the psd_adjustment.frag
            // fragment shader. Disabled adjustments must not render.
            // (a hidden one is still reported but emits nothing)
            const bool hiddenAdjustment = !hint.visible || !item->isVisible();
            const auto *adj = dynamic_cast<const QPsdAdjustmentLayerItem *>(item);
            // Photoshop's Grain adjustment (grnA: amount, size, seed) adds
            // procedural noise whose generator is not documented, so neither
            // psd_adjustment.frag nor a Flutter widget can reproduce it
            if (adj && adj->adjustmentKey() == "grnA") {
                reportUnsupported(item, u"adjustment layer Grain"_s);
                return true;
            }
            if (adj && adj->adjustmentKey() == "clrd") {
                // Camera Raw Clarity/Dehaze are local-contrast filters (a
                // blurred-neighbourhood unsharp mask and a dark-channel
                // transmission estimate). The PsdCameraRaw widget samples
                // the layers below at run time and runs the passes of
                // shaders/psd_camera_raw.frag over them (QPsdView's model,
                // as the QtQuick cameraraw.frag chain); nothing is baked.
                const auto ali = adj->record().additionalLayerInformation();
                QVariantMap data = ali.value("clrd").toMap();
                if (data.isEmpty() && ali.value("clrd").canConvert<QPsdDescriptor>()) {
                    const auto hash = ali.value("clrd").value<QPsdDescriptor>().data();
                    for (auto it = hash.cbegin(); it != hash.cend(); ++it)
                        data.insert(QString::fromLatin1(it.key()), it.value());
                }
                const double clarity = qBound(-100.0, data.value(u"clarity"_s).toDouble(), 100.0);
                const double dehaze = qBound(-100.0, data.value(u"dehaze"_s).toDouble(), 100.0);
                // Negative clarity has no fitted model (QPsdView leaves it
                // out too), and the shader has no pass for other settings
                if (clarity < 0.0)
                    reportUnsupported(item, u"Camera Raw negative clarity"_s);
                for (auto it = data.cbegin(); it != data.cend(); ++it) {
                    if (it.key() != "clarity"_L1 && it.key() != "dehaze"_L1)
                        reportUnsupported(item, u"Camera Raw %1"_s.arg(it.key()));
                }
                if (hiddenAdjustment || (clarity <= 0.0 && dehaze == 0.0))
                    return true;
                if (parent->children.isEmpty()) {
                    reportUnsupported(item, u"adjustment layer %1"_s.arg(flutterAdjustmentName(adj->adjustmentKey())));
                    return true;
                }

                Element cameraRaw;
                cameraRaw.type = "PsdCameraRaw"_L1;
                cameraRaw.properties.insert("clarity"_L1, QString::number(qMax(0.0, clarity), 'f', 1));
                cameraRaw.properties.insert("dehaze"_L1, QString::number(dehaze, 'f', 1));
                cameraRaw.properties.insert("opacity"_L1, QString::number(adj->opacity(), 'g', 6));
                const auto *guiModel = model()->guiLayerTreeItemModel();
                const QModelIndex clipBaseSourceIndex = guiModel->clippingMaskIndex(model()->mapToSource(index));
                const QPsdAbstractLayerItem *clipBase = clipBaseSourceIndex.isValid()
                    ? guiModel->layerItem(clipBaseSourceIndex) : nullptr;
                const QImage weight = QtPsdGui::adjustmentWeightMask(adj, clipBase, canvasSize());
                if (!weight.isNull()) {
                    const QString weightName = imageStore.save(
                        imageFileName(item->name() + "_weight"_L1, "PNG"_L1), weight, "PNG");
                    if (!weightName.isEmpty())
                        cameraRaw.properties.insert("weightAsset"_L1, u"\"%1\""_s.arg(imagePath(weightName)));
                }
                Element stack;
                stack.type = "Stack"_L1;
                stack.children = parent->children;
                parent->children.clear();
                cameraRaw.properties.insert("child"_L1, QVariant::fromValue(stack));
                parent->children.append(cameraRaw);
                imports->insert(u"./psd_camera_raw.dart"_s);
                m_needsCameraRawWidget = true;
                return true;
            }
            const auto params = QtPsdGui::adjustmentShaderParams(adj);
            if (params.type < 0) {
                if (isIdentityAdjustment(adj))
                    return true;
                reportUnsupported(item, u"adjustment layer %1"_s.arg(flutterAdjustmentName(adj ? adj->adjustmentKey() : QByteArray())));
                return true;
            }
            if (hiddenAdjustment)
                return true;
            // PsdAdjustment filters the siblings below; without one the
            // layer has no element
            if (parent->children.isEmpty()) {
                if (!isIdentityAdjustment(adj))
                    reportUnsupported(item, u"adjustment layer %1"_s.arg(flutterAdjustmentName(adj ? adj->adjustmentKey() : QByteArray())));
                return true;
            }

            const auto *guiModel = model()->guiLayerTreeItemModel();
            const QModelIndex sourceIndex = model()->mapToSource(index);
            const QModelIndex clipBaseSourceIndex = guiModel->clippingMaskIndex(sourceIndex);
            const QPsdAbstractLayerItem *clipBase = clipBaseSourceIndex.isValid()
                ? guiModel->layerItem(clipBaseSourceIndex) : nullptr;

            QString paramText = u"const {'uType': %1.0"_s.arg(params.type);
            for (auto it = params.floats.cbegin(); it != params.floats.cend(); ++it)
                paramText += u", '%1': %2"_s.arg(it.key()).arg(it.value());
            paramText += u"}"_s;

            Element adjustment;
            adjustment.type = "PsdAdjustment"_L1;
            adjustment.properties.insert("params"_L1, paramText);
            if (!params.lut.isNull()) {
                const QString lutName = imageStore.save(
                    imageFileName(item->name() + "_lut"_L1, "PNG"_L1), params.lut, "PNG");
                if (!lutName.isEmpty())
                    adjustment.properties.insert("lutAsset"_L1, u"\"%1\""_s.arg(imagePath(lutName)));
            }
            const QImage weight = QtPsdGui::adjustmentWeightMask(adj, clipBase, canvasSize());
            if (!weight.isNull()) {
                const QString weightName = imageStore.save(
                    imageFileName(item->name() + "_weight"_L1, "PNG"_L1), weight, "PNG");
                if (!weightName.isEmpty())
                    adjustment.properties.insert("weightAsset"_L1, u"\"%1\""_s.arg(imagePath(weightName)));
            }

            Element stack;
            stack.type = "Stack"_L1;
            stack.children = parent->children;
            parent->children.clear();
            adjustment.properties.insert("child"_L1, QVariant::fromValue(stack));
            parent->children.append(adjustment);
            imports->insert(u"./psd_adjustment.dart"_s);
            m_needsAdjustmentWidget = true;
            return true; }
        default:
            break;
        }

        // The raster layer mask cuts the layer's own content (its fill,
        // pattern, stroke and effects), inside its opacity and blend
        // wrappers. Image layers carry it in their pixels.
        if (item->type() != QPsdAbstractLayerItem::Image)
            outputLayerMask(index, &element, existsPositioned ? &positionedElement : nullptr, imports);

        Element *pElement = &element;

        Element materialElement;
        if (!id.isEmpty() && item->type() != QPsdAbstractLayerItem::Shape
            && hint.interactive) {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Tap"_L1, hint.id
            };
            exports->insert(prop.name(), prop);
    
            Element inkWell;
            inkWell.type = "InkWell"_L1;
            inkWell.properties.insert("onTap"_L1, prop.name());
            inkWell.properties.insert("child"_L1, QVariant::fromValue(*pElement));
                    
            materialElement.type = "Material";
            materialElement.properties.insert("type"_L1, "MaterialType.transparency"_L1);
            materialElement.properties.insert("child"_L1, QVariant::fromValue(inkWell));
            pElement = &materialElement;
        }

        Element visibilityElement;
        if (hint.properties.contains("visible")) {
            PropertyInfo prop {
                "bool"_L1, "%1_visibility"_L1, hint.id, hint.visible ? "true"_L1 : "false"_L1
            };
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", prop.name());
            visibilityElement.properties.insert("child", QVariant::fromValue(*pElement));
            exports->insert(prop.name(), prop);
            pElement = &visibilityElement;
        }

        // Clipping mask: a layer clipped to the base below it is painted
        // only where the base has alpha (see below)
        const int shaderMode = shaderBlendMode(item->record().blendMode());
        QModelIndex clipBase;
        {
            const auto *guiModel = static_cast<const QPsdExporterTreeItemModel *>(model())->guiLayerTreeItemModel();
            const auto *exporterModel = static_cast<const QPsdExporterTreeItemModel *>(model());
            const QModelIndex clipBaseSource = guiModel->clippingMaskIndex(exporterModel->mapToSource(index));
            const QModelIndex baseIndex = clipBaseSource.isValid()
                ? exporterModel->mapFromSource(clipBaseSource) : QModelIndex();
            if (baseIndex.isValid() && !parent->children.isEmpty() && shaderMode < 0
                && (baseIndex == m_clipLastLayer || baseIndex == m_clipGroupBase))
                clipBase = baseIndex;
        }

        // A blending layer carries its opacity in the blend's own saveLayer
        // paint: a nested Opacity widget would blend against nothing. A
        // clipped layer carries it in PsdClipped's saveLayer the same way.
        const QString nativeBlend = flutterBlendMode(item->record().blendMode());
        const auto layerOpacity = displayOpacity(item);
        Element opacityElement;
        if (layerOpacity && nativeBlend.isEmpty() && !clipBase.isValid()) {
            const auto opac = layerOpacity;
            opacityElement.type = "Opacity";
            opacityElement.properties.insert("opacity", *opac);
            opacityElement.properties.insert("child", QVariant::fromValue(*pElement));
            pElement = &opacityElement;
        }

        // Photoshop blend mode via a saveLayer-based wrapper; outermost of
        // the content chain so the blend sees the real backdrop
        Element blendElement;
        {
            const QString &fm = nativeBlend;
            if (!fm.isEmpty()) {
                m_needsBlendWidget = true;
                imports->insert("package:flutter/rendering.dart");
                blendElement.type = "PsdNativeBlend";
                blendElement.properties.insert("blendMode", fm);
                if (layerOpacity)
                    blendElement.properties.insert("opacity", *layerOpacity);
                blendElement.properties.insert("child", QVariant::fromValue(*pElement));
                pElement = &blendElement;
            }
        }

        // A layer hidden in Photoshop (eye off) must not paint. It stays in
        // the tree, inside the Positioned so the Stack still lays it out, but
        // wrapped in a non-visible Visibility. Skipped when a Visibility
        // wrapper already exists (an exported visibility property keeps
        // control of it).
        if ((!hint.visible || !item->isVisible()) && visibilityElement.type.isEmpty()) {
            Element hiddenElement;
            hiddenElement.type = "Visibility"_L1;
            hiddenElement.properties.insert("visible"_L1, "false"_L1);
            hiddenElement.properties.insert("child"_L1, QVariant::fromValue(*pElement));
            visibilityElement = hiddenElement;
            pElement = &visibilityElement;
        }

        if (existsPositioned) {
            positionedElement.properties.insert("child"_L1, QVariant::fromValue(*pElement));
            pElement = &positionedElement;
        }

        // Blend modes without a native BlendMode: composite the layer over
        // everything below it in the parent stack with psd_blend.frag. The
        // layer's opacity stays in the foreground so the shader sees it.
        if (shaderMode >= 0 && !parent->children.isEmpty()) {
            Element background;
            background.type = "Stack"_L1;
            background.children = parent->children;
            parent->children.clear();
            Element foreground;
            foreground.type = "Stack"_L1;
            foreground.children.append(*pElement);

            Element blend;
            blend.type = "PsdBlend"_L1;
            blend.properties.insert("mode"_L1, shaderMode);
            blend.properties.insert("background"_L1, QVariant::fromValue(background));
            blend.properties.insert("foreground"_L1, QVariant::fromValue(foreground));
            parent->children.append(blend);
            imports->insert(u"./psd_blend.dart"_s);
            m_needsBlendShaderWidget = true;
            break;
        }

        // The base and its clipped layers become one isolated PsdClipGroup
        // in place of the base.
        {
            if (clipBase.isValid()) {
                imports->insert("package:flutter/rendering.dart");
                m_needsClipWidget = true;

                Element clippedStack;
                clippedStack.type = "Stack"_L1;
                clippedStack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
                clippedStack.properties.insert("fit"_L1, "StackFit.expand"_L1);
                clippedStack.children.append(*pElement);
                Element clipped;
                clipped.type = "PsdClipped"_L1;
                if (layerOpacity && nativeBlend.isEmpty())
                    clipped.properties.insert("opacity"_L1, *layerOpacity);
                clipped.properties.insert("child"_L1, QVariant::fromValue(clippedStack));

                Element &last = parent->children.last();
                if (clipBase == m_clipGroupBase) {
                    // Positioned > PsdClipGroup > Stack: add to its children
                    Element group = last.properties.value("child"_L1).value<Element>();
                    Element groupStack = group.properties.value("child"_L1).value<Element>();
                    groupStack.children.append(clipped);
                    group.properties.insert("child"_L1, QVariant::fromValue(groupStack));
                    last.properties.insert("child"_L1, QVariant::fromValue(group));
                } else {
                    Element groupStack;
                    groupStack.type = "Stack"_L1;
                    groupStack.properties.insert("clipBehavior"_L1, "Clip.none"_L1);
                    groupStack.properties.insert("fit"_L1, "StackFit.expand"_L1);
                    groupStack.children.append(last);
                    groupStack.children.append(clipped);
                    Element group;
                    group.type = "PsdClipGroup"_L1;
                    group.properties.insert("child"_L1, QVariant::fromValue(groupStack));
                    Element fill;
                    fill.type = "Positioned"_L1;
                    for (const char *edge : { "left", "top", "right", "bottom" })
                        fill.properties.insert(QLatin1StringView(edge), 0);
                    fill.properties.insert("child"_L1, QVariant::fromValue(group));
                    last = fill;
                    m_clipGroupBase = clipBase;
                }
                break;
            }
            m_clipLastLayer = index;
            m_clipGroupBase = QPersistentModelIndex();
        }

        parent->children.append(*pElement);
        break; }
    case QPsdExporterTreeItemModel::ExportHint::Native: {
        Element element;
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            element.type = "Container"_L1;
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button:
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted: {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Pressed"_L1, hint.id
            };
            exports->insert(prop.name(), prop);
            if (hint.baseElement == QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button) {
                element.type = "ElevatedButton"_L1;
            } else {
                element.type = "FilledButton"_L1;
            }
            element.properties.insert("onPressed"_L1, prop.name());

            if (indexMergeMap.contains(index)) {
                const auto &mergedLayers = indexMergeMap.values(index);
                for (const auto &mergedIndex : mergedLayers) {
                    const auto *i = model()->layerItem(mergedIndex);
                    if (hasOuterGlow(i) || hasLegacyOuterGlow(i))
                        reportUnsupported(i, u"outer glow effect"_s);
                    if (hasBevel(i))
                        reportUnsupported(i, u"bevel and emboss effect"_s);
                    switch (i->type()) {
                    case QPsdAbstractLayerItem::Text: {
                        Element textElem;
                        outputText(mergedIndex, &textElem);
                        element.properties.insert("child", QVariant::fromValue(textElem));
                        break; }
                    case QPsdAbstractLayerItem::Image:
                    case QPsdAbstractLayerItem::Shape: {
                        const QString name = saveLayerImage(i);
                        if (name.isEmpty()) {
                            reportNoElement(mergedIndex, u"layer image"_s);
                            break;      // empty raster: nothing to paint
                        }
                        Element imageElem;
                        imageElem.type = "Image.asset"_L1;
                        imageElem.noNamedParam = u"\"%1\""_s.arg(imagePath(name));
                        imageElem.properties.insert("fit", "BoxFit.contain");
                        element.properties.insert("child", QVariant::fromValue(imageElem));
                        break; }
                    default:
                        reportUnsupported(i, u"native button content layer"_s);
                    }
                }
            } else {
                element.properties.insert("child", "null");
            }
            break;
        }
        }
        Element visibilityElement;
        Element *pElement = &element;

        if (hint.properties.contains("visible")) {
            PropertyInfo prop {
                "bool"_L1, "%1_visibility"_L1, hint.id, hint.visible ? "true"_L1 : "false"_L1
            };
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", prop.name());
            visibilityElement.properties.insert("child", QVariant::fromValue(element));
            exports->insert(prop.name(), prop);
            pElement = &visibilityElement;
        }

        Element positionedElement;
        if (outputPositioned(index, &positionedElement)) {
            positionedElement.properties.insert("child", QVariant::fromValue(*pElement));
            parent->children.append(positionedElement);
        } else {
            parent->children.append(*pElement);
        }
        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Component: {
        ImportData i;
        i.insert("package:flutter/material.dart");
        ExportData x;

        Element component;
        Element positionedElement;
        bool existsPositioned = false;

        switch (item->type()) {
        case QPsdAbstractLayerItem::Folder: {
            outputFolder(index, &component, &i, &x);
            break; }
        case QPsdAbstractLayerItem::Text: {
            outputText(index, &component);
            existsPositioned = outputPositionedTextBounds(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Shape: {
            outputShape(index, &component, &i, &x);
            outputBevel(item, &component, &i);
            outputStrokeEffect(item, &component, &i, &x);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        case QPsdAbstractLayerItem::Image: {
            if (!outputImage(index, &component, &i)) {
                reportNoElement(index, u"layer image"_s);
                return true;
            }
            // Drawn by outputImage() under satin or an inner glow
            if (item->satin().isEmpty() && item->innerGlow().isEmpty())
                outputGradientOverlay(item, &component, &i);
            outputInnerShadow(item, &component, &i);
            outputBevel(item, &component, &i);
            outputStrokeEffect(item, &component, &i, &x);
            existsPositioned = outputPositioned(index, &positionedElement);
            break; }
        default:
            break;
        }
        Element base;
        bool isMaterial = false;
        switch (hint.baseElement) {
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Container:
            base.type = "Container";
            break;
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button: {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Pressed"_L1, {}
            };
            x.insert(prop.name(), prop);
            base.type = "ElevatedButton";
            base.properties.insert("onPressed", prop.name());
            break;
        }
        case QPsdExporterTreeItemModel::ExportHint::NativeComponent::Button_Highlighted: {
            PropertyInfo prop {
                "void Function()?"_L1, "on_%1_Pressed"_L1, {}
            };
            x.insert(prop.name(), prop);
            base.type = "FilledButton";
            base.properties.insert("onPressed", prop.name());
            break;
        }
        }

        base.properties.insert("child", QVariant::fromValue(component));
        Element *pBase = &base;
        Element materialElement;
        if (isMaterial) {
            materialElement.type = "Material";
            materialElement.properties.insert("child", QVariant::fromValue(base));
            pBase = &materialElement;
        }

        Element classElement;
        classElement.type = hint.componentName;
        if (existsPositioned) {
            positionedElement.properties.insert("child", QVariant::fromValue(*pBase));
            classElement.properties.insert("child", QVariant::fromValue(positionedElement));
        } else {
            classElement.properties.insert("child", QVariant::fromValue(*pBase));
        }

        // Other files place the component, maybe below a saveLayer widget
        if (keepOpacityInSaveLayer(&classElement, true))
            m_needsLayerEffectWidget = true;
        saveTo(hint.componentName, &classElement, i, x);

        imports->insert(u"./%1.dart"_s.arg(toSnakeCase(hint.componentName)));

        Element element;
        element.type = hint.componentName;
        const auto keys = x.keys();
        for (const auto &key : keys) {
            const PropertyInfo &iprop = x.value(key);
            PropertyInfo prop {
                iprop.type,
                iprop.format,
                "%1_%2"_L1.arg(hint.id.isEmpty() ? hint.componentName : hint.id, iprop.objname)
            };
            exports->insert(prop.name(), prop);
            element.properties.insert(iprop.name(), prop.name());
        }

        Element visibilityElement;
        if (hint.properties.contains("visible")) {
            PropertyInfo prop {
                "bool"_L1, "%1_visibility"_L1, hint.componentName, hint.visible ? "true"_L1 : "false"_L1
            };
            visibilityElement.type = "Visibility";
            visibilityElement.properties.insert("visible", prop.name());
            visibilityElement.properties.insert("child", QVariant::fromValue(element));
            exports->insert(prop.name(), prop);
            parent->children.append(visibilityElement);
        } else {
            parent->children.append(element);
        }

        break;
    }
    case QPsdExporterTreeItemModel::ExportHint::Merged:
        // No element names this layer as its source (isMergedSource() above)
        reportNoElement(index, u"merged export hint"_s);
        return true;
    case QPsdExporterTreeItemModel::ExportHint::Skip:
        return true;
    }

    return true;
}

bool QPsdExporterFlutterPlugin::exportTo(const QPsdExporterTreeItemModel *model, const QString &to, const ExportConfig &config) const
{
    if (!initializeExport(model, to, config, "assets/images"_L1)) {
        return false;
    }

    ImportData imports;
    imports.insert("package:flutter/material.dart");
    ExportData exports;

    Element sizedBox;
    sizedBox.type = "SizedBox";
    outputRectProp(QRect { QPoint { 0, 0 }, canvasSize() }, &sizedBox);

    Element container;
    container.type = "Stack";

    m_needsBlendWidget = false;
    m_needsLayerEffectWidget = false;
    m_needsClipWidget = false;
    m_clipLastLayer = QPersistentModelIndex();
    m_clipGroupBase = QPersistentModelIndex();
    m_needsBlendShaderWidget = false;
    m_needsAdjustmentWidget = false;
    m_needsMaskWidget = false;
    m_needsCameraRawWidget = false;
    m_needsDiamondWidget = false;
    m_needsBevelWidget = false;
    for (int i = model->rowCount(QModelIndex {}) - 1; i >= 0; i--) {
        QModelIndex childIndex = model->index(i, 0, QModelIndex {});
        if (!traverseTree(childIndex, &container, &imports, &exports, std::nullopt))
            return false;
    }

    if (m_needsAdjustmentWidget) {
        QFile widgetSrc(":/flutter/psd_adjustment.dart"_L1);
        if (widgetSrc.open(QIODevice::ReadOnly)) {
            QFile widgetDst(dir.absoluteFilePath("psd_adjustment.dart"_L1));
            if (widgetDst.open(QIODevice::WriteOnly))
                widgetDst.write(widgetSrc.readAll());
        }
        dir.mkpath("shaders"_L1);
        QFile shaderSrc(":/flutter/psd_adjustment.frag"_L1);
        if (shaderSrc.open(QIODevice::ReadOnly)) {
            QFile shaderDst(dir.absoluteFilePath("shaders/psd_adjustment.frag"_L1));
            if (shaderDst.open(QIODevice::WriteOnly))
                shaderDst.write(shaderSrc.readAll());
        }
    }

    if (m_needsBlendShaderWidget) {
        QFile widgetSrc(":/flutter/psd_blend.dart"_L1);
        if (widgetSrc.open(QIODevice::ReadOnly)) {
            QFile widgetDst(dir.absoluteFilePath("psd_blend.dart"_L1));
            if (widgetDst.open(QIODevice::WriteOnly))
                widgetDst.write(widgetSrc.readAll());
        }
        dir.mkpath("shaders"_L1);
        QFile shaderSrc(":/flutter/psd_blend.frag"_L1);
        if (shaderSrc.open(QIODevice::ReadOnly)) {
            QFile shaderDst(dir.absoluteFilePath("shaders/psd_blend.frag"_L1));
            if (shaderDst.open(QIODevice::WriteOnly))
                shaderDst.write(shaderSrc.readAll());
        }
    }

    QStringList widgetFiles;
    if (m_needsCameraRawWidget)
        widgetFiles << "psd_camera_raw.dart"_L1 << "shaders/psd_camera_raw.frag"_L1;
    if (m_needsDiamondWidget)
        widgetFiles << "psd_diamond.dart"_L1 << "shaders/psd_diamond.frag"_L1;
    if (m_needsBevelWidget)
        widgetFiles << "psd_bevel.dart"_L1 << "shaders/psd_bevel.frag"_L1;
    for (const auto &file : std::as_const(widgetFiles)) {
        QFile src(":/flutter/"_L1 + QFileInfo(file).fileName());
        if (!src.open(QIODevice::ReadOnly))
            continue;
        dir.mkpath(QFileInfo(dir.absoluteFilePath(file)).absolutePath());
        QFile dst(dir.absoluteFilePath(file));
        if (dst.open(QIODevice::WriteOnly))
            dst.write(src.readAll());
    }

    // Flattened PSD: the merged image stands for the screen only when the
    // document has no layers. Layers that produced nothing leave it empty.
    if (model->rowCount(QModelIndex {}) == 0) {
        const QImage merged = model->guiLayerTreeItemModel()->mergedImage();
        if (!merged.isNull()) {
            imageStore = QPsdImageStore(dir, "assets/images"_L1);
            const QString name = imageStore.save("merged.png"_L1, merged, "PNG");
            Element img;
            img.type = "Image.asset";
            img.noNamedParam = u"\"%1\""_s.arg(imagePath(name));
            outputRectProp(QRect { QPoint { 0, 0 }, canvasSize() }, &img);
            img.properties.insert("fit", "BoxFit.contain");
            container.children.append(img);
        }
    }

    if (keepOpacityInSaveLayer(&container, false))
        m_needsLayerEffectWidget = true;
    sizedBox.properties.insert("child", QVariant::fromValue(container));

    Element window;
    window.type = "MainWindow";
    window.properties.insert("child", QVariant::fromValue(sizedBox));

    return saveTo("MainWindow", &window, imports, exports);
}

QT_END_NAMESPACE

#include "flutter.moc"
